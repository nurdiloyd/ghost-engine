// A player: the engine runtime, one game, and nothing else.
//
// This is the whole difference between running a game in the editor and
// shipping it. There is no project browser, no chat, no AI and no viewport
// panel — the game gets the window. A game project links this alongside its own
// sources; `GhostCreateGame` is the function GHOST_GAME_MODULE defined for it,
// resolved here at link time rather than through dlopen, because a player has
// exactly one game and knows which.
//
// The frame mirrors the editor's, minus the editor: input is published once,
// the game draws its picture (its screens are objects in it, game-ui.md D1)
// over the window's background, and the contexts are updated afterwards so the
// game steps on the input the frame just resolved. A player links no GUI: its
// own opening and the agent's overlay are drawn by the runtime's painter
// (WindowPainter, game-ui.md D8).
#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/FrameInterpolation.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GameRenderTarget.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/PictureCompleteness.h"
#include "Contexts/Services/AgentOverlay.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/PlatformService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/CpuCheck.h"
#include "Infrastructure/CrashReports.h"
#include "Infrastructure/GraphicsCards.h"
#include "Infrastructure/ReportSender.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/GamepadMotors.h"
#include "Infrastructure/HexColor.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/PointerCapture.h"
#include "Infrastructure/SystemDialog.h"
#include "Infrastructure/Time.h"
#include "Infrastructure/WindowPainter.h"
#include "AccountSaves.h"
#include "PlayerSplash.h"
#include "PlayerSystem.h"
#include "SteamPlatform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

extern "C" IGame* GhostCreateGame();

namespace
{
    // The wheel this frame, from the real mouse. The agent's notches are added
    // to it when the frame publishes them.
    double g_wheelDelta = 0.0;

    // Set by SIGTERM, which is how the system — and the editor's stop_export —
    // asks a program to quit (drive-exports.md M2). The main loop takes it as
    // the game's own Quit, so the game is saved on the way out rather than
    // cut off. All a handler may touch is a flag of this type.
    volatile std::sig_atomic_t g_isQuitAsked = 0;

    void AskToQuit(int)
    {
        g_isQuitAsked = 1;
    }

    // Where this game's reports of its failures go: the address its manifest
    // names, "crashReportsTo", for a dev build unasked. A run with a data
    // folder of its own is somebody's test and sends none.
    // GHOST_CRASH_REPORTS_TO names another address, for a test of the sending
    // itself, and GHOST_CRASH_REPORTS_ASK=1 has a dev build ask as a prod one
    // does, which an agent can then drive.
    void UseReportDestination(const nlohmann::json& manifest, const std::string& title, bool isDevelopmentExport)
    {
        ReportSender::Destination destination;
        const char* given = std::getenv("GHOST_CRASH_REPORTS_TO");
        if (given != nullptr)
        {
            destination.address = given;
        }
        else if (!Constants::IsDataDirectoryGiven() && manifest.contains("crashReportsTo") &&
                 manifest["crashReportsTo"].is_string())
        {
            destination.address = manifest["crashReportsTo"].get<std::string>();
        }
        destination.application = Constants::GameFolderName(title, false);
        const nlohmann::json version = manifest.value("version", nlohmann::json());
        destination.version = version.is_null()     ? std::string("unknown")
                              : version.is_string() ? version.get<std::string>()
                                                    : version.dump();
        destination.environment = isDevelopmentExport ? "dev" : "prod";
        const char* asks = std::getenv("GHOST_CRASH_REPORTS_ASK");
        destination.isUnasked = isDevelopmentExport && (asks == nullptr || asks[0] != '1');
        ReportSender::UseDestination(destination);
    }

    // What earlier runs left, before this one does anything that may end it
    // too: a dev build's reports go by themselves, every one that has not
    // arrived. A player is asked here only about a run that died starting,
    // since this one may as well; about any other the game asks on its title.
    // The sending is waited for in that case alone.
    void SendWhatWasLeft(const std::string& crashFolder)
    {
        const std::string last = CrashReports::ReportOfLastRun();
        const bool hasDiedStarting = !last.empty() && CrashReports::DiedStarting(last);
        if (!ReportSender::IsThere())
        {
            return;
        }
        if (ReportSender::IsUnasked())
        {
            for (const std::string& report : CrashReports::List(crashFolder))
            {
                ReportSender::Send(report);
            }
        }
        else if (hasDiedStarting && !ReportSender::WasSent(last) &&
                 SystemDialog::Ask(SystemDialog::Title() + " stopped while it was starting the last time.\n\nSend the "
                                   "report of it to the game's makers, so that they can mend it? It holds what the "
                                   "game was doing, its log, and which Windows, processor and graphics card this "
                                   "computer has."))
        {
            ReportSender::Send(last);
        }
        constexpr int kStartWaitMilliseconds = 15000;
        if (hasDiedStarting)
        {
            ReportSender::WaitUntilSent(kStartWaitMilliseconds);
        }
    }

    // Lets go of the sending wherever main ends.
    struct ReportSenderEnd
    {
        ~ReportSenderEnd()
        {
            constexpr int kEndWaitMilliseconds = 5000;
            ReportSender::Shutdown(kEndWaitMilliseconds);
        }
    };

    // The player's own commands beyond the runtime's: `quit`, the Quit an
    // agent attached to it presses. The editor never registers one.
    void RegisterPlayerCommands()
    {
        CommandSpec quit;
        quit.name = "quit";
        quit.description = "Quit the game as its own Quit does (drive-exports.md M2): the run ends, the game saves "
                           "and the player closes at the end of this frame, its endpoint file gone. Answers at once; "
                           "nothing answers after it.";
        quit.category = "run";
        Contexts::Get<CommandRegistry>()->Register(quit, [](const nlohmann::json&, CommandReply reply)
        {
            if (!Contexts::Get<WindowService>()->RequestQuit())
            {
                reply.Fail("This player has no window of the game's to close.");
                return;
            }
            reply.Succeed("Quitting: the game saves and the player closes.", nlohmann::json::object());
        });
    }

    // The program's path and, where its export carries any, its skills'
    // folder: <the export's folder>/.claude/skills, beside the executable on
    // Windows (project-skills.md D5). Only a runtime with an agent server
    // writes an endpoint file at all, so a shipping export says nothing.
    void PublishEndpointDetails()
    {
        std::filesystem::path executable = ExecutablePath();
        nlohmann::json details = {{"executable", executable.string()}};
        std::filesystem::path skills = executable.parent_path() / ".claude" / "skills";
        std::error_code error;
        if (std::filesystem::is_directory(skills, error))
        {
            details["skills"] = {{"directory", skills.string()}};
        }
        Contexts::Get<AgentServer>()->SetEndpointDetails(details.dump());
    }

    // A frame made between each two the game draws, when its scene asks for
    // it (photoreal.md M7b), and what the last frame drew the window with, so
    // the frame between gets the same background and HUD.
    std::unique_ptr<FrameInterpolation> g_interpolation;
    struct DrawnWindow
    {
        int windowWidth = 0;
        int windowHeight = 0;
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        GameViewport viewport;
    };
    DrawnWindow g_drawnWindow;

    // The glow and the agent's pointer, drawn over each frame the window
    // shows while an agent drives the game (drive-exports.md M4), as the
    // editor draws them: a person watching can tell, and their own input is
    // refused then (RenderFrame, the callbacks in main).
    AgentOverlay g_agentOverlay;

    void DrawAgentOverlay()
    {
        g_agentOverlay.DrawGlow();
        g_agentOverlay.DrawCursor();
    }

    // The window behind the game: what shows beside a framed screen that does
    // not fill it, the editor's dark background (its Theme's Background), as
    // the editor's game panel shows it. The 3D pass clears its target to the
    // same colour, so above whatever horizon the game draws it is the same
    // surface again.
    const glm::vec4 WindowBackground(0.157f, 0.149f, 0.145f, 1.0f);
    WindowPainter g_windowPainter;

    // The window's background, then the picture `drawPicture` puts in it, in
    // the state the editor's GUI frame drew the game in: blended, with no depth
    // test.
    template <typename DrawPicture>
    void DrawWindow(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight,
                    DrawPicture drawPicture)
    {
        g_windowPainter.Begin(windowWidth, windowHeight, framebufferWidth, framebufferHeight);
        g_windowPainter.FillRect(0.0f, 0.0f, (float)windowWidth, (float)windowHeight, WindowBackground);
        drawPicture();
        g_windowPainter.End();
    }
    // The splash (PlayerSplash), while its intro plays; null after, and in a
    // player started held for an agent (main).
    std::unique_ptr<PlayerSplash> g_splash;

    std::chrono::steady_clock::time_point g_lastTaken;
    bool g_hasLastTaken = false;
    // set_frame_interpolation's switch: off shows the game as it draws
    // whatever its scene asks, for measuring the two against each other.
    bool g_isInterpolationAllowed = true;

    // The cursor held for a game that turns its camera with the mouse
    // (sands-engine.md E1a).
    PointerCapture g_pointerCapture;
    // What the game asked when it was last stepped: a held run's game is not,
    // and keeps it.
    bool g_wasLookRequested = false;

    // The manifest this player carries; an empty object where there is none.
    nlohmann::json BundledManifest()
    {
        std::filesystem::path resources = Constants::BundleResourcesPath();
        std::ifstream manifestFile(resources / Constants::BundledProjectDir / "project.json");
        nlohmann::json manifest = nlohmann::json::parse(manifestFile, nullptr, false);
        if (manifest.is_discarded() || !manifest.is_object())
        {
            return nlohmann::json::object();
        }
        return manifest;
    }

    // The project directory the player hands its game. A game's saves go to
    // its own saves folder (Constants::PlayerSavesDir, E7), not here; a player
    // that carries no project gets one under its data folder rather than
    // inside the bundle, which a shipped application may not write to.
    std::string PlayerProjectDirectory()
    {
        // A bundle that carries a project IS that project: this is what an
        // exported scene is, a copy of this player with a scene written into it.
        // Nothing writes back — a bundle may not be writable — which costs a
        // game whose state is authored elsewhere nothing, and a game that saves
        // ships no project here and keeps its own below.
        std::error_code bundledError;
        if (std::filesystem::is_directory(Constants::BundledProjectDir, bundledError))
        {
            return std::filesystem::absolute(Constants::BundledProjectDir).string();
        }

        std::string directory = Constants::UserDataDir() + "/project";
        std::error_code createError;
        std::filesystem::create_directories(directory, createError);
        return directory;
    }

    // Where this player's game keeps its saves: saves/ in its data folder, and
    // of a game that names its Steam app the folder there of the account that
    // plays (AccountSaves).
    std::string PlayerSaves(uint32_t steamAppId)
    {
        const std::string saves = Constants::PlayerSavesDir();
        return steamAppId != 0 ? AccountSaves::Folder(saves, SteamPlatform::AccountId()) : saves;
    }

    // The whole window, at whatever aspect it is (sands-engine.md D12): a
    // shipped game is shown from edge to edge, and its camera takes the
    // window's aspect. IGame::Shape is the editor's question.
    GameViewport WindowViewport(IGLBridge* bridge)
    {
        int windowWidth = 0;
        int windowHeight = 0;
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        bridge->GetWindowSize(&windowWidth, &windowHeight);
        bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);

        float panelX = 0.0f;
        float panelY = 0.0f;
        float panelWidth = (float)windowWidth;
        float panelHeight = (float)windowHeight;

        // The framebuffer rectangle is the same one in pixels. Derived from the
        // window's own ratio rather than assumed to be two, because a window
        // dragged between displays changes it.
        float pixelsPerPoint = (windowWidth > 0) ? (float)framebufferWidth / (float)windowWidth : 1.0f;

        GameViewport viewport;
        // The framebuffer's origin is its bottom-left corner, the panel's the
        // window's top-left, hence the flip.
        float panelBottom = (float)windowHeight - (panelY + panelHeight);
        viewport.framebufferX = (int)(panelX * pixelsPerPoint);
        viewport.framebufferY = (int)(panelBottom * pixelsPerPoint);
        viewport.framebufferWidth = (int)(panelWidth * pixelsPerPoint);
        viewport.framebufferHeight = (int)(panelHeight * pixelsPerPoint);
        viewport.panelX = panelX;
        viewport.panelY = panelY;
        viewport.panelWidth = panelWidth;
        viewport.panelHeight = panelHeight;
        return viewport;
    }

    void RenderFrame()
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        IGLBridge* bridge = windowService->GetBridge();
        AgentServer* agentServer = Contexts::Get<AgentServer>();
        GameHost* gameHost = Contexts::Get<GameHost>();

        // Steam's callbacks, once a frame, the splash's and the load's
        // included (SteamPlatform; nothing where Steam is not running).
        SteamPlatform::RunCallbacks();

        // Whatever an agent injected since the last frame, before anything reads
        // input — the same order the editor uses.
        agentServer->ProcessEvents();

        double pointerX = 0.0;
        double pointerY = 0.0;
        bool leftDown = false;
        bool middleDown = false;
        bool rightDown = false;
        // The pointer is the agent's while it holds the lock, and refused
        // while it drives by commands alone: parked off the window with its
        // buttons up, as the editor parks the user's (drive-exports.md M4).
        // It used to follow remoteInputActive, which one agent click sets for
        // good, and took the user's mouse away until the game was restarted.
        if (agentServer->IsLocked())
        {
            pointerX = agentServer->remoteMouseX.load();
            pointerY = agentServer->remoteMouseY.load();
            leftDown = agentServer->remoteMouseLeft.load();
            middleDown = agentServer->remoteMouseMiddle.load();
            rightDown = agentServer->remoteMouseRight.load();
        }
        else if (agentServer->IsDriving())
        {
            pointerX = -1.0;
            pointerY = -1.0;
        }
        else
        {
            bridge->GetCursorPos(&pointerX, &pointerY);
            leftDown = bridge->IsLeftMouseButtonDown();
            middleDown = bridge->IsMiddleMouseButtonDown();
            rightDown = bridge->IsRightMouseButtonDown();
            // Once the user has taken the game over, its pointer keeps the
            // user's hold (AgentServer::KeepUserHold): over this window while
            // it is in front, since the cursor is read wherever it is.
            static double s_lastPointerX = 0.0;
            static double s_lastPointerY = 0.0;
            int pointerWindowWidth = 0;
            int pointerWindowHeight = 0;
            bridge->GetWindowSize(&pointerWindowWidth, &pointerWindowHeight);
            bool isOverWindow = pointerX >= 0.0 && pointerY >= 0.0 && pointerX < pointerWindowWidth &&
                                pointerY < pointerWindowHeight;
            bool hasMoved = pointerX != s_lastPointerX || pointerY != s_lastPointerY;
            if (isOverWindow && bridge->IsWindowFocused() && (leftDown || middleDown || rightDown || hasMoved))
            {
                agentServer->KeepUserHold();
            }
            s_lastPointerX = pointerX;
            s_lastPointerY = pointerY;
        }

        double wheelDelta = g_wheelDelta + agentServer->TakeScrollDelta();
        g_wheelDelta = 0.0;

        // Mouse look (sands-engine.md E1a). The whole window is the game's, so
        // the pointer is whenever the game asks, nothing is typed into and the
        // window is in front; Escape is the game's own to read. An agent
        // holding the lock has the pointer without the user's cursor, and
        // moves it by /input "look".
        // A held run's game is not stepped, so it cannot ask again: until it
        // is, it keeps what it asked last.
        bool isLookRequested =
            gameHost->DidUpdateGameLastFrame() ? Input::TakePointerCaptureRequest() : g_wasLookRequested;
        g_wasLookRequested = isLookRequested;
        bool isAgentLocked = agentServer->IsLocked();
        // The user's own mouse look is refused too while an agent drives by
        // commands alone (agent-input-blocking.md D1).
        bool holdCursor = isLookRequested && !agentServer->IsDriving() && bridge->IsWindowFocused();
        bool isAgentLooking = isLookRequested && isAgentLocked;
        // An agent's look waits for the frame whose step will read it.
        double agentLookX = 0.0;
        double agentLookY = 0.0;
        if (gameHost->WillUpdateGame())
        {
            agentServer->TakeLookDelta(agentLookX, agentLookY);
        }
        bool isLookCaptured = holdCursor || isAgentLooking;
        g_pointerCapture.Update(*bridge, holdCursor, isLookCaptured, isAgentLooking ? agentLookX : 0.0,
                                isAgentLooking ? agentLookY : 0.0);
        if (isLookCaptured)
        {
            // The game's pointer points where a crosshair is.
            const GameViewport& lastViewport = gameHost->LastViewport();
            pointerX = lastViewport.panelX + lastViewport.panelWidth * 0.5;
            pointerY = lastViewport.panelY + lastViewport.panelHeight * 0.5;
        }
        Input::PublishMouseState(pointerX, pointerY, leftDown, middleDown, rightDown, wheelDelta);
        // The gamepad (sands-engine.md E1b): the pad itself while the window
        // is in front, with what an agent holds laid over it.
        {
            GamepadState deviceGamepad;
            if (bridge->IsWindowFocused())
            {
                bridge->ReadGamepad(deviceGamepad);
            }
            agentServer->PublishGamepad(deviceGamepad);
        }
        // The only view a player has is the game's, and it has been playing since
        // boot, so the facade hands the game everything from the first frame it
        // is seen in: behind the splash it draws its title already, and what is
        // pressed then is pressed at the splash.
        Input::PublishGameViewActive(gameHost->ActiveView() == GameView::Game && g_splash == nullptr);

        int windowWidth = 0;
        int windowHeight = 0;
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        bridge->GetWindowSize(&windowWidth, &windowHeight);
        bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        bridge->Viewport(0, 0, framebufferWidth, framebufferHeight);

        GameViewport viewport = WindowViewport(bridge);

        g_drawnWindow = {windowWidth, windowHeight, framebufferWidth, framebufferHeight, viewport};
        DrawWindow(windowWidth, windowHeight, framebufferWidth, framebufferHeight,
                   [gameHost, &viewport]() { gameHost->RenderActiveGame(viewport, WindowBackground); });

        // The game phase, after the frame it is about to be drawn from.
        Input::PublishWindowFocus(bridge->IsWindowFocused());
        Contexts::MasterUpdate();
        // What the game asked the pad's motors for in it: felt by who holds
        // the pad, with the window in front and no agent playing.
        float rumbleLow = 0.0f;
        float rumbleHigh = 0.0f;
        Input::TakeGamepadRumble(rumbleLow, rumbleHigh);
        const bool isRumbleFelt = bridge->IsWindowFocused() && !agentServer->IsDriving();
        GamepadMotors::Turn(isRumbleFelt ? rumbleLow : 0.0f, isRumbleFelt ? rumbleHigh : 0.0f);

        // A finished frame is what a screenshot should be a picture of; the
        // overlay comes after it, in no agent's picture but one that asks.
        agentServer->ServePendingScreenshot();
        g_agentOverlay.Advance(agentServer->IsDriving());
        DrawAgentOverlay();
        agentServer->ServePendingScreenshot(true);
    }

    // The window drawn again around a picture `drawPicture` puts in the game's
    // place: its background, then the picture, as RenderFrame draws them.
    template <typename DrawPicture>
    void DrawWindowAround(DrawPicture drawPicture)
    {
        const DrawnWindow& drawn = g_drawnWindow;
        DrawWindow(drawn.windowWidth, drawn.windowHeight, drawn.framebufferWidth, drawn.framebufferHeight, drawPicture);
        DrawAgentOverlay();
    }

    // For a scene that asks (photoreal.md M7b): the frame between the game's
    // last picture and this one, shown before this one, and this one drawn
    // again into the buffer that swap leaves. False, and nothing shown, when
    // there is none to show.
    bool ShowFrameBetween(IGLBridge* bridge)
    {
        GameHost* gameHost = Contexts::Get<GameHost>();
        IGame* activeGame = gameHost->ActiveGame();
        const GameRenderTarget* target = gameHost->GameTarget();
        glm::mat4 view(1.0f);
        glm::mat4 projection(1.0f);
        // Made at the window's own pixels only: a render scale's target is
        // stretched as it is shown, and a frame made between is not.
        bool isTargetScaled = target != nullptr && (target->Width() != g_drawnWindow.viewport.framebufferWidth ||
                                                    target->Height() != g_drawnWindow.viewport.framebufferHeight);
        if (!g_isInterpolationAllowed || activeGame == nullptr || target == nullptr || isTargetScaled ||
            gameHost->ActiveView() != GameView::Game || !activeGame->ReadInterpolatedCamera(view, projection))
        {
            g_interpolation->Reset();
            g_hasLastTaken = false;
            return false;
        }
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        double seconds = g_hasLastTaken ? std::chrono::duration<double>(now - g_lastTaken).count() : 1.0 / 60.0;
        g_lastTaken = now;
        g_hasLastTaken = true;
        if (!g_interpolation->TakeFrame(*target, view, projection, seconds))
        {
            return false;
        }
        int destinationX = g_drawnWindow.viewport.framebufferX;
        int destinationY = g_drawnWindow.viewport.framebufferY;
        DrawWindowAround([destinationX, destinationY]() { g_interpolation->PresentBetween(destinationX, destinationY); });
        bridge->SwapBuffers();
        DrawWindowAround([target, destinationX, destinationY]() { target->CopyResolved(destinationX, destinationY); });
        return true;
    }

    // The display settings' frame limit: a frame is not begun before its share
    // of the second is over. One that took longer than that owes nothing, so
    // the next is not hurried after it.
    void KeepFrameLimit(int framesPerSecond)
    {
        using Clock = std::chrono::steady_clock;
        static Clock::time_point s_due;
        if (framesPerSecond <= 0)
        {
            return;
        }
        s_due = std::max(s_due + std::chrono::duration_cast<Clock::duration>(
                                     std::chrono::duration<double>(1.0 / static_cast<double>(framesPerSecond))),
                         Clock::now());
        PlayerSystem::WaitUntil(s_due);
    }

    // The pictures in a folder that are named by a number alone, by it.
    std::vector<PlayerSplash::StudioCard::Frame> StudioFrames(const std::filesystem::path& directory)
    {
        std::vector<PlayerSplash::StudioCard::Frame> frames;
        std::error_code readError;
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory, readError))
        {
            const std::string name = entry.path().stem().string();
            const bool isNumber = !name.empty() && name.size() <= 6 &&
                                  name.find_first_not_of("0123456789") == std::string::npos;
            if (isNumber && entry.path().extension() == ".png")
            {
                frames.push_back({std::stoi(name), entry.path().string()});
            }
        }
        std::sort(frames.begin(), frames.end(),
                  [](const PlayerSplash::StudioCard::Frame& first, const PlayerSplash::StudioCard::Frame& second)
                  {
                      return first.number < second.number;
                  });
        return frames;
    }

    // The studio's card the manifest names, played after the engine's:
    // "studioSplash": {"logo": a PNG's path in the project, "background":
    // "#RRGGBB", black where it names none, "sound": a WAV's path in the
    // project, none where it names none, "soundDelay": the seconds it waits
    // once the card has come, "frames": a folder in the project of the
    // pictures the logo moves through before it stands, PNGs of its own size
    // named for the sixtieth of a second each comes in at (000.png, 015.png)}.
    // A logo that is not there is logged, and no card is played; a sound that
    // is not there is logged, and the card is silent; frames that are not
    // there are logged, and the logo stands from the first.
    void UseStudioCard(PlayerSplash& splash, const nlohmann::json& manifest)
    {
        if (!manifest.contains("studioSplash") || !manifest["studioSplash"].is_object())
        {
            return;
        }
        const nlohmann::json& card = manifest["studioSplash"];
        PlayerSplash::StudioCard studioCard;
        std::string logo = card.value("logo", std::string());
        std::filesystem::path logoPath = std::filesystem::path(PlayerProjectDirectory()) / logo;
        std::error_code existsError;
        if (logo.empty() || !std::filesystem::is_regular_file(logoPath, existsError))
        {
            LogService::Log("[Player] The manifest's studioSplash names no logo the project carries: " + logo);
            return;
        }
        studioCard.logoPath = logoPath.string();
        Vector4 background(0.0f, 0.0f, 0.0f, 1.0f);
        std::string backgroundText = card.value("background", std::string());
        if (!backgroundText.empty() && !HexColor::TryParse(backgroundText, background))
        {
            LogService::Log("[Player] The manifest's studioSplash background is not #RRGGBB: " + backgroundText);
        }
        studioCard.background = background;
        std::string sound = card.value("sound", std::string());
        if (!sound.empty())
        {
            std::filesystem::path projectSoundPath = std::filesystem::path(PlayerProjectDirectory()) / sound;
            if (std::filesystem::is_regular_file(projectSoundPath, existsError))
            {
                studioCard.soundPath = projectSoundPath.string();
            }
            else
            {
                LogService::Log("[Player] The manifest's studioSplash names a sound the project does not carry: " +
                                sound);
            }
        }
        studioCard.soundDelay = std::max(card.value("soundDelay", 0.0f), 0.0f);
        std::string frames = card.value("frames", std::string());
        if (!frames.empty())
        {
            studioCard.frames = StudioFrames(std::filesystem::path(PlayerProjectDirectory()) / frames);
            if (studioCard.frames.empty())
            {
                LogService::Log("[Player] The manifest's studioSplash names frames the project does not carry: " +
                                frames);
            }
        }
        splash.UseStudioCard(studioCard);
    }

    // The splash's last card while the game is read behind it. On a computer
    // whose driver has seen none of the game's programs they are compiled
    // for seconds on threads of their own (GLProgram::BeginWarmUp), and one
    // the export did not carry is linked in the frame that first draws with
    // it: the window is painted meanwhile, and again between two of those,
    // and once the wait is long it says why it is.
    struct Loading
    {
        bool isShown = false;
        bool isPainting = false;
        std::string note;
        std::chrono::steady_clock::time_point begunAt;
        std::chrono::steady_clock::time_point paintedAt;
        // What linking has taken so far: a start whose programs the driver
        // already has takes a few milliseconds each, and says nothing.
        double linkingMilliseconds = 0.0;
        std::chrono::steady_clock::time_point noteSince;
        bool hasNote = false;
        // When the window last answered, and the longest it did not: what
        // the main thread was at then, for the log (NoteAnswered).
        std::chrono::steady_clock::time_point answeredAt;
        double longestSilenceMilliseconds = 0.0;
        std::string silentAt;
    };
    Loading g_loading;
    // How long a frame behind the splash waits for the game's files before the
    // splash is painted again and the window answers.
    constexpr double kLoadingShareMilliseconds = 40.0;
    constexpr double kLinkingIsLongMilliseconds = 700.0;
    constexpr float kNoteAfterSeconds = 1.5f;

    // What the game's manifest says of a long first start, in the system's
    // language where it has it: "studioSplash": {"firstStart": {"en": "...",
    // "tr": "..."}}, or one string for every language.
    std::string FirstStartNote(const nlohmann::json& manifest)
    {
        const std::string fallback = "Preparing graphics. The first start on a computer takes the longest.";
        if (!manifest.contains("studioSplash") || !manifest["studioSplash"].is_object() ||
            !manifest["studioSplash"].contains("firstStart"))
        {
            return fallback;
        }
        const nlohmann::json& said = manifest["studioSplash"]["firstStart"];
        if (said.is_string())
        {
            return said.get<std::string>();
        }
        if (!said.is_object())
        {
            return fallback;
        }
        const std::string language = PlatformService::PreferredLanguage().substr(0, 2);
        for (const std::string& code : {language, std::string("en")})
        {
            if (said.contains(code) && said[code].is_string())
            {
                return said[code].get<std::string>();
            }
        }
        return fallback;
    }

    // Said after each long piece of the load, `doing` what it was: the system
    // counts the window as answering from here on again.
    void NoteAnswered(const char* doing)
    {
        PlayerSystem::NoteResponsive();
        if (!g_loading.isShown)
        {
            return;
        }
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        const double silence = std::chrono::duration<double, std::milli>(now - g_loading.answeredAt).count();
        g_loading.answeredAt = now;
        if (silence > g_loading.longestSilenceMilliseconds)
        {
            g_loading.longestSilenceMilliseconds = silence;
            g_loading.silentAt = doing;
        }
    }

    // Paints it when it is time to, whatever the frame under way has bound,
    // and puts that back.
    void PaintLoading(IGLBridge* bridge)
    {
        if (!g_loading.isShown || g_loading.isPainting || g_splash == nullptr)
        {
            return;
        }
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (now - g_loading.paintedAt < std::chrono::milliseconds(33))
        {
            return;
        }
        g_loading.isPainting = true;
        g_loading.paintedAt = now;
        const float seconds = std::chrono::duration<float>(now - g_loading.begunAt).count();
        const bool isLong = g_loading.linkingMilliseconds > kLinkingIsLongMilliseconds || GLProgram::IsWarmingUp();
        if (isLong && seconds > kNoteAfterSeconds && !g_loading.hasNote)
        {
            g_loading.hasNote = true;
            g_loading.noteSince = now;
        }
        const float noteShare =
            g_loading.hasNote
                ? std::min(std::chrono::duration<float>(now - g_loading.noteSince).count() / 0.4f + 0.2f, 1.0f)
                : 0.0f;

        GLint drawFramebuffer = 0;
        GLint readFramebuffer = 0;
        GLint viewport[4] = {};
        GLint program = 0;
        GLint vertexArray = 0;
        GLint arrayBuffer = 0;
        GLint activeTexture = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
        glActiveTexture(GL_TEXTURE0);
        GLint firstTexture = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &firstTexture);
        const GLboolean isBlending = glIsEnabled(GL_BLEND);
        const GLboolean isDepthTested = glIsEnabled(GL_DEPTH_TEST);
        const GLboolean isScissored = glIsEnabled(GL_SCISSOR_TEST);
        const GLboolean isCulled = glIsEnabled(GL_CULL_FACE);

        int windowWidth = 0;
        int windowHeight = 0;
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        bridge->GetWindowSize(&windowWidth, &windowHeight);
        bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_CULL_FACE);
        g_splash->DrawLoading(windowWidth, windowHeight, framebufferWidth, framebufferHeight, seconds,
                              g_loading.hasNote ? g_loading.note : std::string(), noteShare);
        bridge->SwapBuffers();
        NoteAnswered("the splash's own picture");

        auto put = [](GLenum what, GLboolean isOn)
        {
            if (isOn != GL_FALSE)
            {
                glEnable(what);
            }
            else
            {
                glDisable(what);
            }
        };
        put(GL_BLEND, isBlending);
        put(GL_DEPTH_TEST, isDepthTested);
        put(GL_SCISSOR_TEST, isScissored);
        put(GL_CULL_FACE, isCulled);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(firstTexture));
        glActiveTexture(static_cast<GLenum>(activeTexture));
        glBindVertexArray(static_cast<GLuint>(vertexArray));
        glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(arrayBuffer));
        glUseProgram(static_cast<GLuint>(program));
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        g_loading.isPainting = false;
    }

    void BeginLoading(IGLBridge* bridge, const nlohmann::json& manifest)
    {
        g_loading.isShown = true;
        Contexts::Get<GameHost>()->SetCovered(true);
        g_loading.begunAt = std::chrono::steady_clock::now();
        g_loading.answeredAt = g_loading.begunAt;
        g_loading.note = FirstStartNote(manifest);
        int windowWidth = 0;
        int windowHeight = 0;
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        bridge->GetWindowSize(&windowWidth, &windowHeight);
        bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        g_splash->BeginLoading(Contexts::Get<WindowService>()->GetSystemWindowHandle(), windowWidth, windowHeight,
                               framebufferHeight);
        // GHOST_SLOW_LINKS_MS=<ms>: each program takes that much longer, for
        // seeing a first start on a machine whose driver has them all.
        const char* slowed = std::getenv("GHOST_SLOW_LINKS_MS");
        const int slowMilliseconds = (slowed != nullptr) ? std::clamp(std::atoi(slowed), 0, 5000) : 0;
        GLProgram::SetLinkListener([bridge, slowMilliseconds](double milliseconds)
        {
            if (slowMilliseconds > 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(slowMilliseconds));
            }
            g_loading.linkingMilliseconds += milliseconds + slowMilliseconds;
            NoteAnswered("a program's link");
            PaintLoading(bridge);
        });
    }

    void EndLoading()
    {
        GLProgram::SetLinkListener(nullptr);
        g_loading.isShown = false;
        Contexts::Get<GameHost>()->SetCovered(false);
        g_splash.reset();
    }

    // The splash's intro, played before the game is loaded: frames of its
    // own, with no game to draw yet, until it has played or a click skips it
    // (a key does, in the key callback). An agent's requests are answered as
    // in any frame, a screenshot showing the splash. False when the player
    // was asked to quit meanwhile.
    bool PlaySplashIntro(WindowService* windowService, IGLBridge* bridge)
    {
        AgentServer* agentServer = Contexts::Get<AgentServer>();
        bool wasLeftDown = bridge->IsLeftMouseButtonDown();
        // How long it played and how long a frame of what moves was held, for
        // the log.
        const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point lastFrame = begun;
        double longestFrame = 0.0;
        while (!g_splash->IsIntroOver())
        {
            const std::chrono::steady_clock::time_point frame = std::chrono::steady_clock::now();
            const double sinceLast = std::chrono::duration<double, std::milli>(frame - lastFrame).count();
            const bool isStill = g_splash->IsStill();
            longestFrame = isStill ? longestFrame : std::max(longestFrame, sinceLast);
            lastFrame = frame;
            if (g_isQuitAsked != 0)
            {
                g_isQuitAsked = 0;
                LogService::Log("[Player] Asked to quit by the system (SIGTERM).");
                windowService->RequestQuit();
            }
            if (bridge->ShouldClose())
            {
                return false;
            }
            agentServer->ProcessEvents();

            bool isLeftDown = bridge->IsLeftMouseButtonDown();
            if (isLeftDown && !wasLeftDown && !agentServer->IsDriving())
            {
                g_splash->Skip();
            }
            wasLeftDown = isLeftDown;

            int windowWidth = 0;
            int windowHeight = 0;
            int framebufferWidth = 0;
            int framebufferHeight = 0;
            bridge->GetWindowSize(&windowWidth, &windowHeight);
            bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
            bridge->Viewport(0, 0, framebufferWidth, framebufferHeight);
            g_drawnWindow.windowWidth = windowWidth;
            g_drawnWindow.windowHeight = windowHeight;

            // By the clock once it stands still: Time holds a long frame's
            // step down, and the driver holds some for a second or two.
            g_splash->Advance(isStill ? static_cast<float>(sinceLast / 1000.0) : Time::DeltaTime());
            g_splash->Draw(windowWidth, windowHeight, framebufferWidth, framebufferHeight);
            Contexts::MasterUpdate();

            agentServer->ServePendingScreenshot();
            g_agentOverlay.Advance(agentServer->IsDriving());
            DrawAgentOverlay();
            agentServer->ServePendingScreenshot(true);
            bridge->SwapBuffers();
            bridge->PollEvents();
        }
        LogService::Log("[Player] The opening played in " +
                        std::to_string(static_cast<int>(
                            std::chrono::duration<double, std::milli>(lastFrame - begun).count())) +
                        " ms, the longest frame of what moves in it " +
                        std::to_string(static_cast<int>(longestFrame)) + " ms.");
        return true;
    }

    void RegisterFrameInterpolationCommands()
    {
        CommandRegistry* registry = Contexts::Get<CommandRegistry>();
        registry->AddStateSection("frameInterpolation", []() { return g_interpolation->Describe(); });

        CommandSpec allow;
        allow.name = "set_frame_interpolation";
        allow.description = "Let the player make frames between the game's where its scene asks for it, the "
                            "default, or not (`enabled` false: the game shown as it draws), for measuring the two "
                            "against each other (photoreal.md M7b). Answers with what get_state's "
                            "frameInterpolation says.";
        allow.category = "state";
        allow.inputSchema = {{"type", "object"},
                             {"properties", {{"enabled", {{"type", "boolean"}, {"description", "Make frames between."}}}}},
                             {"required", {"enabled"}}};
        registry->Register(allow, [](const nlohmann::json& args, CommandReply reply)
        {
            g_isInterpolationAllowed = args["enabled"].get<bool>();
            reply.Succeed(g_isInterpolationAllowed ? "Frames between are made where the scene asks."
                                                   : "The game is shown as it draws.",
                          g_interpolation->Describe());
        });

        CommandSpec capture;
        capture.name = "capture_frame_interpolation";
        capture.description = "Write the next frame interpolation's three pictures — the game's picture before, the "
                              "frame MetalFX made between, the game's picture after — as before.png, between.png "
                              "and after.png into `directory` (photoreal.md M7b), for a scene whose camera asks for "
                              "frameInterpolation. Answers at once; the log says when they are written.";
        capture.category = "state";
        capture.inputSchema = {{"type", "object"},
                               {"properties", {{"directory", {{"type", "string"}, {"description", "Where to write."}}}}},
                               {"required", {"directory"}}};
        registry->Register(capture, [](const nlohmann::json& args, CommandReply reply)
        {
            std::string directory = args["directory"].get<std::string>();
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            if (!g_interpolation->CaptureNext(directory))
            {
                reply.Fail("This player has no frame interpolation.");
                return;
            }
            reply.Succeed("The next frame between is written into " + directory + ".", {{"directory", directory}});
        });
    }
}

int main()
{
    // Before anything of the runtime's runs (jolt-physics.md D3). Under no
    // title of the game's: reading the manifest is the runtime's already.
    if (!CpuCheck::AllowsStart(L"Ghost Engine"))
    {
        return 1;
    }

#ifndef _WIN32
    // Started by run_export, its stdout is a pipe to the editor; should the
    // editor go first, a line written there must not end the game
    // (drive-exports.md M2). Before anything writes one.
    std::signal(SIGPIPE, SIG_IGN);
#endif
    // A shipped game keeps what it writes in a folder named for it
    // (sands-engine.md E7): its title, read from the manifest it carries,
    // before anything, the log first, asks where that is — "desert-sweepers"
    // for a prod export, and for a dev one, whose manifest says so,
    // "desert-sweepers-dev" (E7a). A player with the agent server is a dev one,
    // marked or not: a Mac's Debug editor's own.
    // The title is empty where the manifest names none, which names the
    // folder "ghost-engine-game".
    nlohmann::json manifest = BundledManifest();
    std::string title = manifest.value("title", std::string());
    const bool isDevelopmentExport =
        IsDevelopmentRuntime() ||
        manifest.value(Constants::ExportKindKey, nlohmann::json()) == Constants::DevelopmentExportKind;
    Constants::UseGameDataFolder(title, isDevelopmentExport);
    // What its agent server says it is, and so the port it takes: any the
    // system picks, never the editor's (drive-exports.md M1).
    AgentServer::UseIdentity("player", title.empty() ? std::string("Ghost Engine Game") : title,
                             manifest.value("id", std::string()));
    // What the window and the taskbar call it, and what a box of the system's is
    // headed, should the start fail: a dev export's says so, since it is run
    // beside the prod one.
    const std::string shownTitle =
        (title.empty() ? std::string("Ghost Engine Game") : title) + (isDevelopmentExport ? " Dev" : "");
    SystemDialog::UseTitle(shownTitle);

    // A fault from here on leaves a report in the game's data folder
    // (sands-engine.md E11): before the window and the services are made,
    // which is where a computer unlike the developer's fails.
    const std::string crashFolder = Constants::UserDataDir() + "/crashes";
    std::string crashVersion;
    {
        std::string version;
        if (manifest.contains("version"))
        {
            version = manifest["version"].is_string() ? manifest["version"].get<std::string>()
                                                      : manifest["version"].dump();
        }
        // Which engine build and which runtime made it, beside the game's own
        // number: the build's symbols are kept by that number, and a
        // development runtime's are not a shipping one's. "58 (Ghost Engine
        // 1323, shipping)"; the engine's number is the one the export wrote
        // into the game's resources (Constants::BuildVersion), left out where
        // there is none.
        const std::string engineBuild = Constants::BuildVersion();
        const std::string runtimeKind = IsDevelopmentRuntime() ? "development" : "shipping";
        version += (version.empty() ? "(" : " (") +
                   (engineBuild.empty() ? std::string() : "Ghost Engine " + engineBuild + ", ") + runtimeKind + ")";
        crashVersion = version;
        CrashReports::Install(crashFolder, title.empty() ? std::string("Ghost Engine Game") : title, version,
                              Constants::LogFile());
        CrashReports::NoteFact("System", PlayerSystem::SystemVersion());
        CrashReports::NoteFact("Processor", PlayerSystem::Processor());
        CrashReports::NoteFact("Memory", PlayerSystem::Memory());
        // Until the driver itself answers: one that ends the game before it
        // does is named too.
        CrashReports::NoteFact("Graphics", GraphicsCards::InWords(GraphicsCards::Read()));
        // CrashReports::DiedStarting reads it.
        CrashReports::NoteFact("Stage", "starting");
    }

    // Steam, where the manifest names the game's app (sands-engine.md E12): a
    // shipping player started outside Steam is started again by Steam and
    // ends here. Before the log is opened and the window made: the run Steam
    // starts is the one that finds the last run's log, and its crash.
    const uint32_t steamAppId = SteamPlatform::ReadAppId(manifest);
    if (SteamPlatform::RestartThroughSteamIfNeeded(steamAppId))
    {
        return 0;
    }

    // The last run's log is still where that run wrote it: LogService takes it
    // aside once it is bound.
    CrashReports::KeepLogOfLast(crashFolder, Constants::LogFile());
    UseReportDestination(manifest, title, isDevelopmentExport);
    ReportSenderEnd reportSenderEnd;
    SendWhatWasLeft(crashFolder);

    // The window is the game's (sands-engine.md E10): hidden until it is
    // shown the way the game's display settings say.
    PlayerSystem::KeepWindowUncovered();
    WindowService::OpenHidden();
    Contexts::CreateContexts();
    Contexts::ActivateContexts();

    // Now that the log is open and there is a graphics card to name.
    {
        CrashReports::Install(crashFolder, title.empty() ? std::string("Ghost Engine Game") : title, crashVersion,
                              LogService::FilePath());
        if (!CrashReports::ReportOfLastRun().empty())
        {
            LogService::Log("[Player] The last run ended in a crash: its log is kept beside its report.");
        }
        if (Contexts::Get<WindowService>()->HasWindow())
        {
            auto said = [](GLenum name)
            {
                const GLubyte* words = glGetString(name);
                return words != nullptr ? std::string(reinterpret_cast<const char*>(words)) : std::string();
            };
            CrashReports::NoteFact("Graphics", said(GL_RENDERER) + ", " + said(GL_VERSION));
        }
        const size_t reports = CrashReports::List(crashFolder).size();
        if (reports > 0)
        {
            LogService::Log("[Player] " + std::to_string(reports) + " crash report(s) from earlier runs in " +
                            crashFolder + ".");
        }
    }

    // A player that cannot connect runs without Steam.
    SteamPlatform::Start(steamAppId);

    WindowService* windowService = Contexts::Get<WindowService>();
    if (!windowService->HasWindow())
    {
        SteamPlatform::Shutdown();
        return 1;
    }
    // GHOST_MUTED=1: a run nobody listens to, from its first sound on (the
    // splash's), as set_audio_muted mutes one that listens to an agent.
    const char* muted = std::getenv("GHOST_MUTED");
    if (muted != nullptr && std::string(muted) == "1")
    {
        Contexts::Get<AudioService>()->SetMuted(true);
    }
    // The programs the game came with and those its last run linked,
    // compiled on threads of their own behind the splash, which waits for the
    // world (GLProgram.h). While the window is hidden: each thread's context
    // is made here, on the main thread, and a driver that is busy takes
    // seconds over one, in which a window on the screen would answer nobody.
    std::error_code shippedProgramsError;
    GLProgram::BeginWarmUp(Constants::UserDataDir() + "/gl-programs", windowService->GetBridge(),
                           std::filesystem::absolute(Constants::BundledGlProgramsDir, shippedProgramsError).string());

    IGLBridge* bridge = windowService->GetBridge();
    // The user's own keys and wheel, refused while an agent drives the game
    // (AgentServer::IsDriving), as the editor refuses them (drive-exports.md
    // M4): what the agent sees is what it did. A key's release still goes
    // through, so a key held when the agent began does not stay down, and a
    // double Escape takes the game over from the agent (agent-input-
    // blocking.md D1), which is the game's from the next key on. Nothing is
    // typed into: the game reads its keys from Input.
    bridge->SetKeyCallback([](int key, int scancode, int action, int mods)
    {
        static AgentServer::DoubleEscape s_doubleEscape;
        AgentServer* agentServer = Contexts::Get<AgentServer>();
        if (agentServer->IsDriving())
        {
            if (s_doubleEscape.IsDoublePress(key, action))
            {
                agentServer->TakeOver();
                return;
            }
            if (action == 0 /* GLFW_RELEASE */)
            {
                Input::RecordKey(key, action);
            }
            return;
        }
        agentServer->KeepUserHold();
        // A key pressed at the splash is not the game's: during its intro it
        // skips it, and after that the game is still being read.
        if (action == 1 /* GLFW_PRESS */ && g_splash != nullptr)
        {
            if (!g_splash->IsIntroOver())
            {
                g_splash->Skip();
            }
            return;
        }
        Input::RecordKey(key, action);
    });
    bridge->SetScrollCallback([](double, double yoffset)
    {
        if (Contexts::Get<AgentServer>()->IsDriving())
        {
            return;
        }
        Contexts::Get<AgentServer>()->KeepUserHold();
        g_wheelDelta += yoffset;
    });

    // A shipped game's files are what it shipped with: nothing to watch.
    Contexts::Get<AssetService>()->SetWatching(false);

    std::signal(SIGTERM, AskToQuit);

    // `quit` before the splash and the load, since the agent server answers
    // from here on: stop_export asks with it as soon as the player listens,
    // and on Windows, with no SIGTERM, it is the only ask there is. One that
    // came while the splash played found no such command and was lost; now
    // it closes the window, which the splash's loop takes as a quit with no
    // game to save, and one that waits out the load quits the game it loaded.
    RegisterPlayerCommands();

    // Where an agent finds this player's program and the skills a
    // development export carries beside it (project-skills.md M2): the
    // export's bridge, ghost-agent, knows its player by the program's path,
    // and ghost-mcp.py reads the skills from the folder named here.
    PublishEndpointDetails();

    // GHOST_START_PAUSED=1 starts the run held, as the editor's pause before
    // play does, so an agent steps it from its very first step
    // (drive-exports.md M2).
    const char* startPaused = std::getenv("GHOST_START_PAUSED");
    bool isStartedPaused = startPaused != nullptr && std::string(startPaused) == "1";

    // The splash (PlayerSplash), the engine's card and the studio's the
    // manifest names, played before the game is loaded, its last frame held on screen while it loads, so the load is
    // behind it and the game's first frame replaces it at once. Not for a
    // player started held, whose agent wants the game at once, nor where
    // GHOST_SKIP_SPLASH=1.
    const char* skipSplash = std::getenv("GHOST_SKIP_SPLASH");
    bool isSplashSkipped = skipSplash != nullptr && std::string(skipSplash) == "1";
    bool isSplashShown = !isStartedPaused && !isSplashSkipped;
    if (isSplashShown)
    {
        g_splash = std::make_unique<PlayerSplash>();
        UseStudioCard(*g_splash, manifest);
        g_splash->Begin();
    }
    // Shown only now that what comes next is its first frame: until events
    // are taken a window is one that does not answer, and a click on it was
    // met by Windows' "Not Responding" (2026-12-31, a start in which the
    // contexts above took thirty seconds behind a black window).
    windowService->UseWindowForGame(shownTitle, Constants::UserDataDir() + "/display.json");
    bridge->PollEvents();
    if (isSplashShown)
    {
        if (!PlaySplashIntro(windowService, bridge))
        {
            // Asked to quit before there was a game: nothing to save.
            g_splash.reset();
            g_agentOverlay.Release();
            g_windowPainter.Release();
            // Gone from the screen at once: a first start's compilers are
            // waited for, each to the end of the program it is on, and what
            // they have compiled the next start has.
            windowService->SetWindowVisible(false);
            GLProgram::EndWarmUp();
            SteamPlatform::Shutdown();
            Contexts::DeactivateContexts();
            return 0;
        }
        BeginLoading(bridge, manifest);
    }

    GameHost* gameHost = Contexts::Get<GameHost>();
    std::unique_ptr<IGame> createdGame(GhostCreateGame());
    if (createdGame == nullptr)
    {
        // Said, and over: a window that stayed open and blank told a player
        // nothing.
        EndLoading();
        ReportSender::TellOfRefusal(
            "game-files",
            SystemDialog::Title() +
                " could not open its own files. Have the store verify them (on Steam: right click the game, "
                "Properties, Installed Files, Verify integrity), or install it again. A virus guard that "
                "holds the game's folder can do this too.\n\nThe log: " +
                LogService::FilePath());
        g_agentOverlay.Release();
        g_windowPainter.Release();
        GLProgram::EndWarmUp();
        SteamPlatform::Shutdown();
        Contexts::DeactivateContexts();
        return 1;
    }
    gameHost->Activate(std::move(createdGame), PlayerProjectDirectory(), PlayerSaves(steamAppId));
    NoteAnswered("the game's Load");

    // The host opens in the Scene view because that is what an editor wants.
    // There is no editor here and no toggle to leave it with, so the player says
    // once which of the two views it is: the game's own.
    gameHost->SetActiveView(GameView::Game);

    // Then it triggers the game's runtime, because a game is two halves and only
    // one of them starts on its own. What Load built is the fixed half and it
    // just sits there; the loop over it is what a Play button starts in the
    // editor. There is no Play button here, so the player is the thing that
    // presses it — without this a shipped game opens permanently stopped, its
    // physics held, its traffic parked and its input refused.
    //
    // A plain run, not the editor's rehearsal: nothing is kept to go back to,
    // because no Stop is coming and what the player builds is what Clear saves
    // on the way out. It is also what makes that true however the program ends,
    // since a stop with nothing kept has nothing to undo.
    //
    // Held for an agent, where GHOST_START_PAUSED says (above).
    if (isStartedPaused)
    {
        gameHost->Pause();
        LogService::Log("[Player] Started held (GHOST_START_PAUSED): step_frames steps it, resume lets it go.");
    }
    // A game that loads over frames is given them here, the splash painted
    // and the window answering between: StartRun would ask for the rest of
    // the load in one go, 2 s of it for Sands, and longer beside the
    // compilers of a first start.
    while (isSplashShown && gameHost->IsGameLoading() && !bridge->ShouldClose())
    {
        RenderFrame();
        NoteAnswered("a piece of the game's load");
        Contexts::Get<AssetService>()->LoadRequestedAssetsFor(kLoadingShareMilliseconds);
        NoteAnswered("the game's files");
        PaintLoading(bridge);
        bridge->PollEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    gameHost->StartRun();
    NoteAnswered("the run's start");

    // Behind the splash's last frame, still on screen: frames drawn and not
    // shown ask for the meshes, textures and sky the game's first frames
    // draw, and every one is in before a frame is shown, so the splash gives
    // way to the game as it looks rather than to its world arriving piece by
    // piece (AssetService reads them off the main thread, and the first sky
    // is built on a thread of its own). After the run has started, since a
    // game makes some of what it shows as it runs (Sands' title menu); and
    // until two frames in a row are whole (PictureCompleteness), since a
    // frame asks for the textures of the meshes the one before brought in
    // and draws nothing until the sky is in — for half a minute at most.
    // With no splash there is nothing to hold, and they arrive as the
    // editor's do. And until the ground's own program is compiled
    // (GroundProgram.h): the picture is whole without it, but the driver
    // compiles under a lock the window's swap waits on, so what a machine
    // compiles once is behind the splash too. The half minute begins once the
    // warm-up is over, which has a limit of its own (GLProgram::IsWarmingUp):
    // no world is drawn before, and a slow machine's first start would show
    // an empty window instead.
    if (isSplashShown)
    {
        AssetService* assets = Contexts::Get<AssetService>();
        std::chrono::steady_clock::time_point holdStart = std::chrono::steady_clock::now();
        PictureSettling settling;
        while (!bridge->ShouldClose())
        {
            RenderFrame();
            NoteAnswered("a frame not shown yet");
            const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
            const bool isWarmingUp = GLProgram::IsWarmingUp();
            if (isWarmingUp)
            {
                holdStart = now;
            }
            if (settling.HasSettled() || now - holdStart > std::chrono::seconds(30))
            {
                break;
            }
            if (isWarmingUp || settling.IsOnlyCompiling())
            {
                // Nothing left to read: only the compiler is waited for.
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            assets->LoadRequestedAssetsFor(kLoadingShareMilliseconds);
            NoteAnswered("the game's files");
            PaintLoading(bridge);
            bridge->PollEvents();
        }
        LogService::Log("[Player] The game's first picture is in, " +
                        std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                           std::chrono::steady_clock::now() - g_loading.begunAt)
                                           .count()) +
                        " ms after the opening; the longest the window did not answer " +
                        std::to_string(static_cast<int>(g_loading.longestSilenceMilliseconds)) + " ms, at " +
                        g_loading.silentAt + ".");
        EndLoading();
    }

    g_interpolation = std::make_unique<FrameInterpolation>();
    RegisterFrameInterpolationCommands();

    bridge->SetRefreshCallback([bridge]()
    {
        RenderFrame();
        bridge->SwapBuffers();
        CrashReports::NoteFrame();
    });

    // A fault made on purpose after so many frames (GHOST_CRASH_TEST), for
    // checking that a crash leaves its report (CrashReports): "300" writes
    // through a null pointer, "300 throw" throws what nothing catches, and
    // "300 hang" stands still for half a minute and goes on.
    int framesUntilFault = 0;
    bool isFaultThrown = false;
    bool isFaultAHang = false;
    if (const char* asked = std::getenv("GHOST_CRASH_TEST"))
    {
        framesUntilFault = std::max(1, std::atoi(asked));
        isFaultThrown = std::string(asked).find("throw") != std::string::npos;
        isFaultAHang = std::string(asked).find("hang") != std::string::npos;
    }

    // The computer shut down with the game open, or its user signed out: the
    // game is written as going Home writes it, before the process ends.
    PlayerSystem::WatchSessionEnd(bridge->GetNativeWindow(), [gameHost]()
    {
        SystemDialog::SayNothing();
        gameHost->SaveActiveGame();
    });

    CrashReports::NoteFact("Stage", "running");

    // A game that stands still leaves a report of where, as one that crashes.
    constexpr int kHangSeconds = 15;
    CrashReports::WatchFrames(windowService->GetSystemWindowHandle(), kHangSeconds);

    while (!bridge->ShouldClose())
    {
        if (g_isQuitAsked != 0)
        {
            g_isQuitAsked = 0;
            LogService::Log("[Player] Asked to quit by the system (SIGTERM).");
            windowService->RequestQuit();
        }
        // Minimised, there is nothing to show: the world goes on (a room's
        // other players are in it) at thirty frames a second, and not as fast
        // as the machine can turn over with no display to wait for.
        int shownWidth = 0;
        int shownHeight = 0;
        bridge->GetFramebufferSize(&shownWidth, &shownHeight);
        if (shownWidth <= 0 || shownHeight <= 0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }
        PlayerSystem::KeepDisplayAwake(shownWidth > 0 && bridge->IsWindowFocused());
        RenderFrame();
        if (framesUntilFault > 0 && --framesUntilFault == 0)
        {
            LogService::Log("[Player] Faulting on purpose (GHOST_CRASH_TEST).");
            if (isFaultAHang)
            {
                std::this_thread::sleep_for(std::chrono::seconds(30));
                continue;
            }
            if (isFaultThrown)
            {
                throw std::runtime_error("Thrown on purpose (GHOST_CRASH_TEST).");
            }
            CrashReports::FaultForTest();
        }
        // How long the frame between holds this one back: from when it was
        // drawn to when it is handed to the display.
        std::chrono::steady_clock::time_point drawn = std::chrono::steady_clock::now();
        if (ShowFrameBetween(bridge))
        {
            g_interpolation->NoteHeldMilliseconds(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawn).count());
        }
        bridge->SwapBuffers();
        // Before the keys are read, so that what is drawn next is as new as
        // it can be.
        KeepFrameLimit(windowService->Display().frameLimit);
        bridge->PollEvents();
        CrashReports::NoteFrame();
        ReportSender::LogWhatCame();
    }
    CrashReports::StopWatching();
    GamepadMotors::Turn(0.0f, 0.0f);

    // Saves the game before anything is torn down, the same way going Home does
    // in the editor — and while the GL context is still current, which the
    // service shutdown below has already taken the window away from by the time
    // GameHost's own shutdown would run.
    PlayerSystem::WatchSessionEnd(nullptr, nullptr);
    PlayerSystem::KeepDisplayAwake(false);
    g_interpolation->Release();
    gameHost->Clear();
    // After the game has saved: Steam Cloud, once there is one, takes the
    // saves as Steam is let go of.
    SteamPlatform::Shutdown();
    g_agentOverlay.Release();
    g_windowPainter.Release();
    // As above, for a game closed while its first start still compiled.
    windowService->SetWindowVisible(false);
    GLProgram::EndWarmUp();
    Contexts::DeactivateContexts();
    return 0;
}
