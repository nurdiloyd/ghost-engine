#include "Contexts/Editor/UI/EditorUI.h"
#include "BendGUI.h"
#include <iostream>
#include <fstream>
#include <string>
#include <mutex>
#include <chrono>
#include "Contexts/Editor/UI/Theme.h"
#include <cmath>
#include "Contexts/Services/LogService.h"
#include <cctype>
#include "Contexts/Contexts.h"
#include "Contexts/Services/WindowService.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "Contexts/Editor/Tabs/ShellView.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Game/GameHost.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/GamepadMotors.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/PointerCapture.h"
#include "Contexts/Services/ScreenRecorder.h"
#include "Infrastructure/Time.h"
#include <algorithm>
#include <map>

namespace
{
    // The scene drawn, as a section of the frame (FrameTiming).
    const char* SceneSectionName(EditorScene scene)
    {
        switch (scene)
        {
            case EditorScene::Home:
                return "editor: scene home";
            case EditorScene::Project:
                return "editor: scene project";
            case EditorScene::Export:
                return "editor: scene export";
            case EditorScene::Shell:
                return "editor: scene shell";
        }
        return "editor: scene";
    }
}

namespace
{
    // The user's pointer as the test hook moves it (AgentServer::
    // SetUserInputHandler), in place of the real one for a few seconds after
    // its last event; never set outside a Debug build's tests.
    struct SimulatedUserPointer
    {
        bool isActive = false;
        double x = 0.0;
        double y = 0.0;
        bool isLeftDown = false;
        std::chrono::steady_clock::time_point lastEvent;
    };
    SimulatedUserPointer s_simulatedUserPointer;

    // The user's chord key, as their own key events leave it.
#ifdef __APPLE__
    const int kLeftChordKey = 343;
    const int kRightChordKey = 347;
#else
    const int kLeftChordKey = 341;
    const int kRightChordKey = 345;
#endif
    const int kEscapeKey = 256;
    bool s_isUserChordDown[2] = {false, false};

    // Mouse look (sands-engine.md E1a): the user's Escape since the last frame,
    // which gives the pointer back to the editor; whether the user has handed
    // the pointer to the game with a click on the Game view since it was last
    // given back; the user's button last frame, to tell that click; and the
    // cursor held for the game.
    bool s_wasLookEscapePressed = false;
    // What the game asked when it was last stepped: a held run's game is not,
    // and keeps it.
    bool s_wasLookRequested = false;
    bool s_isLookHandedOver = false;
    bool s_wasUserLeftDownForLook = false;
    PointerCapture s_pointerCapture;

    // The chord key held, and the user's own Escape, which gives the pointer
    // back from the game (mouse look).
    void ReadUserKeys(int key, int action)
    {
        if (key == kLeftChordKey || key == kRightChordKey)
        {
            s_isUserChordDown[key == kLeftChordKey ? 0 : 1] = (action != 0);
            return;
        }
        // A press, not a repeat.
        if (action != 1)
        {
            return;
        }
        bool isChordDown = s_isUserChordDown[0] || s_isUserChordDown[1];
        if (key == kEscapeKey && !isChordDown)
        {
            s_wasLookEscapePressed = true;
        }
    }

    // The user's own keys, characters and wheel. While an agent is driving
    // the app (IsAnAgentDriving) none of them is taken — not by the editor or
    // the game (agent-input-blocking.md D1) — but a double Escape, which takes
    // the app over from the agent (TakeOverFromAgents) and makes it the user's
    // again from the next key. The agent's own input arrives through
    // AgentServer::ProcessEvents. A key RELEASE still reaches the game: a key
    // the user was holding when the lock was taken must not stay down for the
    // rest of it.
    AgentServer::DoubleEscape s_doubleEscape;

    // Whether an agent drives this editor: it holds the lock, or sent
    // anything a moment ago, a command included, and the user has not taken
    // it over.
    bool IsAnAgentDriving()
    {
        return Contexts::Get<AgentServer>()->IsDriving();
    }

    // The user's double Escape: the lock is the user's.
    void TakeOverFromAgents()
    {
        Contexts::Get<AgentServer>()->TakeOver();
    }
    // The keys the shell keeps for its strip while the chord key is held: T,
    // W, Tab and 1 to 9 (kTabKeys). Every other key is the tab in front's.
    bool IsStripKey(int key)
    {
        return key == 84 || key == 87 || key == 258 || (key >= 49 && key <= 57);
    }

    // The shell's window is where the user's keys land, and the tab in front
    // is whom they are for (editor-tabs-shell.md D5): handed on through the
    // link, but for the strip's own, and for all of them while the window
    // asks its question.
    ShellView* TabsToForwardTo()
    {
        TabService* tabService = Contexts::Get<TabService>();
        if (!tabService->IsShell() || !tabService->CloseQuestion().empty())
        {
            return nullptr;
        }
        return tabService->Shell();
    }

    void HandleUserChar(unsigned int codepoint)
    {
        if (IsAnAgentDriving())
        {
            return;
        }
        Contexts::Get<AgentServer>()->KeepUserHold();
        // Home, which the shell draws itself (editor-tabs-shell.md D10), types
        // as any screen of its own does.
        if (Contexts::Get<TabService>()->IsShell() && !Contexts::Get<TabService>()->IsHomeShown())
        {
            ShellView* tabs = TabsToForwardTo();
            if (tabs != nullptr)
            {
                tabs->ForwardCharacter(codepoint);
            }
            return;
        }
        BendGUI::ProcessChar(codepoint);
    }

    // A key of the user's while an agent drives: refused but for a double
    // Escape, and a release, which still lets go of what was held. In the
    // shell, a release goes on to the tab in front as well, for the same
    // reason; a tab the shell does not drive itself counts its own Escapes.
    void RefuseUserKey(int key, int action)
    {
        if (key == kLeftChordKey || key == kRightChordKey)
        {
            s_isUserChordDown[key == kLeftChordKey ? 0 : 1] = (action != 0);
        }
        if (s_doubleEscape.IsDoublePress(key, action))
        {
            TakeOverFromAgents();
            return;
        }
        if (action != 0 /* GLFW_RELEASE */)
        {
            return;
        }
        BendGUI::ProcessKey(key, action);
        if (Contexts::Get<TabService>()->IsShell())
        {
            ShellView* tabs = TabsToForwardTo();
            if (tabs != nullptr)
            {
                tabs->ForwardKey(key, 0, action, 0);
            }
        }
        Input::RecordKey(key, action);
    }

    void HandleUserKey(int key, int action)
    {
        if (IsAnAgentDriving())
        {
            RefuseUserKey(key, action);
            return;
        }
        Contexts::Get<AgentServer>()->KeepUserHold();
        ReadUserKeys(key, action);
        if (Contexts::Get<TabService>()->IsShell())
        {
            // The strip's keys are read off the editor's key state, as they
            // were in every tab.
            BendGUI::ProcessKey(key, action);
            Input::RecordKey(key, action);
            ShellView* tabs = TabsToForwardTo();
            bool isChordDown = s_isUserChordDown[0] || s_isUserChordDown[1];
            if (tabs != nullptr && !(isChordDown && IsStripKey(key)))
            {
                tabs->ForwardKey(key, 0, action, 0);
            }
            return;
        }
        BendGUI::ProcessKey(key, action);
        // Record raw keyboard state for the game. Always recorded, even while a
        // text field is focused — game input is gated at read time
        // (Input::IsGameInputAllowed), so a key held across a focus change never
        // gets stuck.
        Input::RecordKey(key, action);
    }

    void HandleUserScroll(double xoffset, double yoffset)
    {
        if (IsAnAgentDriving())
        {
            return;
        }
        Contexts::Get<AgentServer>()->KeepUserHold();
        if (Contexts::Get<TabService>()->IsShell() && !Contexts::Get<TabService>()->IsHomeShown())
        {
            // Over a tab's picture the wheel is that tab's.
            ShellView* tabs = TabsToForwardTo();
            if (tabs != nullptr && Contexts::Get<UIService>()->currentMouseY >= EditorUIShellScene::ContentTop())
            {
                tabs->ForwardScroll(xoffset, yoffset);
            }
            return;
        }
        BendGUI::ProcessScroll(xoffset, yoffset);
        // The Scene viewport zooms off the same wheel events. Both consumers are
        // hover-gated, so only one of them ever reacts to a given notch.
        Contexts::Get<UIService>()->frameScrollDelta += yoffset;
    }
}

EditorUI::EditorUI()
    : projectScene(*this), homeScene(*this), exportScene(*this), shellScene(*this)
{
    WindowService* winSvc = Contexts::Get<WindowService>();
    window = winSvc->GetNativeWindow();
    uiSvc = Contexts::Get<UIService>();
    
    LogService::Log("[EditorUI] Starting Editor Initialization...");

    LogService::Log("[EditorUI] Initializing BendGUI...");
    // 5. Initialize Custom GUI System with GoogleSans Font (64.0f for Retina 2x Oversampling)
    BendGUI::Init("bend-gui-source/assets/fonts/GoogleSansFlex_9pt-Regular.ttf", 64.0f);
    // The corner every radius the editor passes to BendGUI is drawn in
    // (BendGUI::Corner): the Smooth one, a circular arc eased into the edges,
    // as the window's own corners and its edge glow are
    // (BendGUI::GetWindowCorner). Its smoothing is the theme's, handed over
    // again every frame in Render once the theme has loaded.
    BendGUI::SetDefaultCorner(BendGUI::Corner::Profile::Smooth, Theme::CornerSmoothing);
    // The colours and widths changed from Home's settings popup, before anything is drawn
    // in them (the native window's background below included). The system's
    // appearance first, so a theme set to follow it opens in it.
    FollowSystemAppearance();
    Theme::LoadTheme(Constants::ThemeFile());
    // Guard layout boundaries: at 840 wide Play, centred, starts clear of the
    // Scene view's shading buttons, which end 389 points in on macOS.
    BendGUI::SetWindowSizeLimits(window, 840, 600);
    // A drag of the window's edge settles where the Game view's frame fills
    // its column, when it passes near there (EditorUIProjectScene::SnapWindowSize).
    // Home and the other screens have no frame to fit.
    BendGUI::SetWindowResizeSnap(window, [this](float& width, float& height, bool widthMoved, bool heightMoved)
    {
        if (activeSceneType == EditorScene::Project)
        {
            projectScene.SnapWindowSize(width, height, widthMoved, heightMoved);
        }
    });

    // The macOS toolbar, or on Windows the frame coloured the editor's own
    // background through DWM (BendGUINative.cpp, windows-port.md D7) and its
    // title bar taken off: the top bar is the window's, as on macOS, and its
    // empty part is what the system drags the window by.
    LogService::Log("[EditorUI] Binding the native window...");
    std::vector<BendGUI::NativeToolbarItem> toolbarItems;
    BendGUI::InitNativeMacOSWindow(window, toolbarItems, Theme::Background);
    // A tab's own window is never shown: the title bar is the shell's.
    if (!Contexts::Get<TabService>()->IsTab())
    {
        BendGUI::UseOwnTitleBar(window, [this](float x, float y) { return IsWindowCaption(x, y); });
    }
    // The window's own buttons sit on the line the top bar's buttons do.
    SyncWindowButtons();
    SyncNativeWindowColors();

    LogService::Log("[EditorUI] Setting GLFW Input Callbacks...");
    // These are the user's own keys and wheel. While an agent is driving the
    // app (IsAnAgentDriving) none of them is taken but a double Escape, which
    // takes the app over (agent-input-blocking.md); the agent's own input
    // arrives through AgentServer::ProcessEvents. A key RELEASE still reaches the game: a key the user was
    // holding when the lock was taken must not stay down for the rest of it.
    winSvc->GetBridge()->SetCharCallback([](unsigned int codepoint) { HandleUserChar(codepoint); });
    winSvc->GetBridge()->SetKeyCallback([](int key, int /*scancode*/, int action, int /*mods*/) { HandleUserKey(key, action); });
    winSvc->GetBridge()->SetScrollCallback([](double xoffset, double yoffset) { HandleUserScroll(xoffset, yoffset); });
    // The test hook: an /input sent as the user (X-Ghost-As-User: 1) stands for the user's hand and
    // takes the user's path from here (AgentServer::SetUserInputHandler).
    Contexts::Get<AgentServer>()->SetUserInputHandler([](const AgentServer::UserInputEvent& event)
    {
        // Counted as the hand's own are, by the window's callbacks.
        if (event.type == "key")
        {
            WindowService::NoteUserInput(WindowService::Touch::Key);
            HandleUserKey(event.key, event.action);
        }
        else if (event.type == "char")
        {
            WindowService::NoteUserInput(WindowService::Touch::Character);
            HandleUserChar(event.codepoint);
        }
        else if (event.type == "scroll")
        {
            WindowService::NoteUserInput(WindowService::Touch::Wheel);
            HandleUserScroll(0.0, event.scrollY);
        }
        else if (event.type == "mouse")
        {
            WindowService::NoteUserInput(event.action == 1 || event.action == 2 ? WindowService::Touch::Button
                                                                                : WindowService::Touch::Pointer);
            s_simulatedUserPointer.x = event.x;
            s_simulatedUserPointer.y = event.y;
            if (event.action == 1 || event.action == 2)
            {
                s_simulatedUserPointer.isLeftDown = (event.action == 1);
            }
            s_simulatedUserPointer.lastEvent = std::chrono::steady_clock::now();
            s_simulatedUserPointer.isActive = true;
        }
    });
    // An agent's own keys, characters and wheel, which the runtime feeds to
    // Input and hands to the application for its interface (game-ui.md D8).
    Contexts::Get<AgentServer>()->SetInterfaceInputHandler([](const AgentServer::InterfaceInputEvent& event)
    {
        // An agent that drives the shell drives the window: what it types is
        // the front tab's, as the user's is, but for the strip's own keys.
        ShellView* tabs = TabsToForwardTo();
        if (tabs != nullptr)
        {
            if (event.type == "key" && !(Input::Editor::IsCommandKeyDown() && IsStripKey(event.key)))
            {
                tabs->ForwardKey(event.key, 0, event.action, 0);
            }
            else if (event.type == "char")
            {
                tabs->ForwardCharacter(event.codepoint);
            }
            else if (event.type == "scroll" &&
                     Contexts::Get<UIService>()->currentMouseY >= EditorUIShellScene::ContentTop())
            {
                tabs->ForwardScroll(event.scrollX, event.scrollY);
            }
        }
        if (event.type == "key")
        {
            BendGUI::ProcessKey(event.key, event.action, BendGUI::BaseInputSource);
        }
        else if (event.type == "char")
        {
            BendGUI::ProcessChar(event.codepoint, BendGUI::BaseInputSource);
        }
        else if (event.type == "scroll")
        {
            BendGUI::ProcessScroll(event.scrollX, event.scrollY, BendGUI::BaseInputSource);
        }
    });

    // The window's shell opens on its own screen and stays on it.
    SetScene(Contexts::Get<TabService>()->IsShell() ? EditorScene::Shell : activeSceneType);

    LogService::Log("[EditorUI] Editor Initialization Complete.");
}

void EditorUI::FollowSystemAppearance()
{
    Theme::SetSystemAppearance(BendGUI::IsSystemDark() ? Theme::Appearance::Dark : Theme::Appearance::Light);
}

void EditorUI::SyncWindowButtons()
{
    float centre = EditorUIProjectScene::WindowButtonsCentre();
    if (centre == windowButtonsCentre)
    {
        if (BendGUI::KeepWindowButtonsPlaced(window))
        {
            LogService::Log("[EditorUI] A window button had moved without notice; put it back.");
        }
        return;
    }
    windowButtonsCentre = centre;
    BendGUI::SetWindowButtonsCentre(window, centre);
}

void EditorUI::SyncNativeWindowColors()
{
    bool isDark = Theme::CurrentAppearance() == Theme::Appearance::Dark;
    std::string colors = Theme::ToHex(Theme::Background) + Theme::AppearanceName(Theme::CurrentAppearance());
    if (colors == nativeWindowColors)
    {
        return;
    }
    nativeWindowColors = colors;
    BendGUI::SetNativeWindowColors(window, Theme::Background, isDark);
}

bool EditorUI::IsWindowCaption(float x, float y) const
{
    int windowWidth = 0;
    int windowHeight = 0;
    Contexts::Get<WindowService>()->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    if (x < 0.0f || y < 0.0f || x > (float)windowWidth)
    {
        return false;
    }
    // Nor is the window the user's to drag while an agent drives it
    // (agent-input-blocking.md D1).
    if (IsAnAgentDriving())
    {
        return false;
    }
    // The shell's window is held by its strip alone: below it is a tab.
    if (activeSceneType == EditorScene::Shell)
    {
        return y <= EditorUIShellScene::ContentTop() && !BendGUI::IsOverWidget(x, y);
    }
    // Around the bar's card is the window's edge, which a maximised window is
    // dragged down from; on the card, whatever the screen says is held.
    bool isAboveBar = y <= EditorUIProjectScene::TopBarCardBottom();
    bool isOnBar = activeScene->IsOverWindowDragArea(x, y, windowWidth, EditorUIProjectScene::TopPanelHeight());
    return (isAboveBar || isOnBar) && !BendGUI::IsOverWidget(x, y);
}

namespace
{
    // The title bar's glyphs as Windows draws them (BendGUI::LoadSystemIconGlyph):
    // ChromeMinimize, ChromeMaximize, ChromeRestore and ChromeClose of Segoe
    // Fluent Icons, at 10 points an em, made again when the display's scale
    // changes so each is drawn a texel a pixel.
    struct WindowControlGlyphs
    {
        static constexpr unsigned int kCodepoints[4] = {0xE921, 0xE922, 0xE923, 0xE8BB};
        int pixelSize = -1;
        unsigned int textures[4] = {0, 0, 0, 0};
        int widths[4] = {0, 0, 0, 0};
        int heights[4] = {0, 0, 0, 0};

        void Prepare(int wantedPixelSize)
        {
            if (wantedPixelSize == pixelSize)
            {
                return;
            }
            pixelSize = wantedPixelSize;
            for (int index = 0; index < 4; ++index)
            {
                if (textures[index] != 0)
                {
                    GLuint handle = textures[index];
                    glDeleteTextures(1, &handle);
                }
                textures[index] = BendGUI::LoadSystemIconGlyph(kCodepoints[index], pixelSize, widths[index], heights[index]);
            }
        }
    };
    WindowControlGlyphs s_windowControlGlyphs;
}

void EditorUI::DrawWindowControls(int windowWidth)
{
    if (EditorUIProjectScene::WindowControlsWidth() <= 0.0f || BendGUI::HasSystemWindowButtons(window))
    {
        return;
    }

    // The system's own buttons, as Windows 11 draws them: square, flush with
    // the window's top and right edges, no fill until the pointer is on one —
    // a faint wash of the text colour then, fainter while pressed — and the
    // close button red under the pointer with its glyph white. Their glyphs
    // dim while the window is not the active one.
    const float buttonWidth = EditorUIProjectScene::kWindowControlWidth;
    const float buttonHeight = EditorUIProjectScene::WindowControlsHeight();
    const float firstX = (float)windowWidth - EditorUIProjectScene::WindowControlsWidth();
    const bool isDark = Theme::CurrentAppearance() == Theme::Appearance::Dark;
    const glm::vec4 ink = isDark ? glm::vec4(1.0f, 1.0f, 1.0f, 1.0f) : glm::vec4(0.0f, 0.0f, 0.0f, 0.894f);
    const glm::vec4 inactiveInk = isDark ? glm::vec4(1.0f, 1.0f, 1.0f, 0.365f) : glm::vec4(0.0f, 0.0f, 0.0f, 0.361f);
    const glm::vec4 hoverWash = isDark ? glm::vec4(1.0f, 1.0f, 1.0f, 0.059f) : glm::vec4(0.0f, 0.0f, 0.0f, 0.035f);
    const glm::vec4 pressWash = isDark ? glm::vec4(1.0f, 1.0f, 1.0f, 0.039f) : glm::vec4(0.0f, 0.0f, 0.0f, 0.024f);
    const glm::vec4 closeHover(0.769f, 0.169f, 0.110f, 1.0f);
    const glm::vec4 closePress(0.769f, 0.169f, 0.110f, 0.9f);
    const glm::vec4 clearColor(0.0f);

    IGLBridge* bridge = Contexts::Get<WindowService>()->GetBridge();
    bool isActive = bridge->IsWindowFocused();
    bool isMaximized = BendGUI::IsWindowMaximized(window);
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    Contexts::Get<WindowService>()->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    float scale = (windowWidth > 0 && framebufferWidth > 0) ? (float)framebufferWidth / (float)windowWidth : 1.0f;
    s_windowControlGlyphs.Prepare((int)std::lround(10.0f * scale));

    BendGUI::BeginLayer("window.controls");
    BendGUI::OccupyRect(firstX, 0.0f, EditorUIProjectScene::WindowControlsWidth(), buttonHeight);
    // The caption's colour under them, whatever the screen draws there.
    BendGUI::DrawPanel(firstX, 0.0f, EditorUIProjectScene::WindowControlsWidth(), buttonHeight, Theme::Background);
    for (int buttonIndex = 0; buttonIndex < 3; ++buttonIndex)
    {
        float buttonX = firstX + buttonWidth * (float)buttonIndex;
        bool isClose = (buttonIndex == 2);
        bool isHovered = false;
        bool isClicked = BendGUI::DrawButton(buttonX, 0.0f, buttonWidth, buttonHeight, clearColor, clearColor, 0.0f, 0.0f,
                                             clearColor, &isHovered);
        bool isPressed = isHovered && BendGUI::IsLeftMouseDown();
        if (isHovered)
        {
            glm::vec4 wash = isClose ? (isPressed ? closePress : closeHover) : (isPressed ? pressWash : hoverWash);
            BendGUI::DrawPanel(buttonX, 0.0f, buttonWidth, buttonHeight, wash);
        }
        glm::vec4 glyphColor = (isClose && isHovered) ? glm::vec4(1.0f) : (isActive ? ink : inactiveInk);

        int glyphIndex = isClose ? 3 : (buttonIndex == 1 && isMaximized ? 2 : buttonIndex);
        unsigned int texture = s_windowControlGlyphs.textures[glyphIndex];
        float glyphWidth = (float)s_windowControlGlyphs.widths[glyphIndex] / scale;
        float glyphHeight = (float)s_windowControlGlyphs.heights[glyphIndex] / scale;
        if (texture != 0)
        {
            // On whole pixels, so its one-pixel strokes stay one pixel.
            float glyphX = std::floor((buttonX + (buttonWidth - glyphWidth) / 2.0f) * scale) / scale;
            float glyphY = std::floor(((buttonHeight - glyphHeight) / 2.0f) * scale) / scale;
            BendGUI::DrawIconUnsnapped(texture, glyphX, glyphY, glyphWidth, glyphHeight, glyphColor);
        }
        else
        {
            // No system icon font: the glyphs' shapes, drawn.
            const float glyphSize = 10.0f;
            float glyphX = buttonX + (buttonWidth - glyphSize) / 2.0f;
            float glyphY = (buttonHeight - glyphSize) / 2.0f;
            if (buttonIndex == 0)
            {
                BendGUI::DrawPanel(glyphX, buttonHeight / 2.0f, glyphSize, 1.0f, glyphColor);
            }
            else if (buttonIndex == 1)
            {
                BendGUI::DrawPanel(glyphX, glyphY, glyphSize, glyphSize, clearColor, 0.0f, 1.0f, glyphColor);
            }
            else
            {
                const std::string cross = "\xC3\x97";
                float crossScale = 0.84f;
                float crossX = buttonX + (buttonWidth - BendGUI::GetTextWidth(cross, crossScale)) / 2.0f;
                BendGUI::DrawText(cross, crossX, BendGUI::GetCenteredTextBaseline(buttonHeight / 2.0f, crossScale),
                                  crossScale, glyphColor);
            }
        }

        if (isClicked)
        {
            if (buttonIndex == 0)
            {
                BendGUI::MinimizeWindow(window);
            }
            else if (buttonIndex == 1)
            {
                BendGUI::ToggleMaximizeWindow(window);
            }
            else
            {
                LogService::Log("[EditorUI] The window's close button was clicked");
                if (Contexts::Get<TabService>()->IsEnabled())
                {
                    // Every tab of the window ends, asked about first while
                    // one is busy (editor-tabs.md Q3).
                    Contexts::Get<CommandRegistry>()->Execute("close_window", nlohmann::json::object(),
                                                              "the window's close button");
                }
                else
                {
                    BendGUI::CloseWindow(window);
                }
            }
        }
    }
    BendGUI::EndLayer();
}

namespace
{
    // A key that runs a tab command: the chord key with it, and Shift held,
    // not held, or either.
    struct TabKey
    {
        int key;
        int shift;
        const char* command;
        const char* argumentsJson;
        const char* label;
    };
    constexpr int kShiftEither = 0;
    constexpr int kShiftHeld = 1;
    constexpr int kShiftNotHeld = 2;
    const TabKey kTabKeys[] = {
        {84, kShiftEither, "new_tab", "{}", "T"},
        {87, kShiftEither, "close_tab", "{}", "W"},
        {258, kShiftNotHeld, "select_tab", "{\"offset\":1}", "Tab"},
        {258, kShiftHeld, "select_tab", "{\"offset\":-1}", "Shift+Tab"},
        {49, kShiftEither, "select_tab", "{\"index\":0}", "1"},
        {50, kShiftEither, "select_tab", "{\"index\":1}", "2"},
        {51, kShiftEither, "select_tab", "{\"index\":2}", "3"},
        {52, kShiftEither, "select_tab", "{\"index\":3}", "4"},
        {53, kShiftEither, "select_tab", "{\"index\":4}", "5"},
        {54, kShiftEither, "select_tab", "{\"index\":5}", "6"},
        {55, kShiftEither, "select_tab", "{\"index\":6}", "7"},
        {56, kShiftEither, "select_tab", "{\"index\":7}", "8"},
        {57, kShiftEither, "select_tab", "{\"index\":-1}", "9"},
    };

    std::string ChordLabel()
    {
#ifdef __APPLE__
        return "Cmd+";
#else
        return "Ctrl+";
#endif
    }

    // A title cut to fit `width` at `scale`, three dots at its end: the font's
    // atlas has no ellipsis of its own, which was drawn as nothing.
    std::string FittedTitle(const std::string& title, float width, float scale)
    {
        if (BendGUI::GetTextWidth(title, scale) <= width)
        {
            return title;
        }
        std::string cut = title;
        while (!cut.empty() && BendGUI::GetTextWidth(cut + "...", scale) > width)
        {
            // Back to the start of the last character, never inside one.
            do
            {
                cut.pop_back();
            } while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80);
            if (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0xC0)
            {
                cut.pop_back();
            }
        }
        return cut + "...";
    }
}

void EditorUI::LabelTabKeys()
{
    static bool isLabelled = false;
    if (isLabelled)
    {
        return;
    }
    isLabelled = true;
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    std::map<std::string, std::string> labels;
    for (const TabKey& tabKey : kTabKeys)
    {
        std::string& label = labels[tabKey.command];
        label += (label.empty() ? "" : ", ") + ChordLabel() + tabKey.label;
    }
    for (const auto& [command, label] : labels)
    {
        registry->SetShortcut(command, label);
    }
}

void EditorUI::TellTabsTheWindow(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight,
                                 bool leftDown, bool middleDown, bool rightDown)
{
    TabService* tabService = Contexts::Get<TabService>();
    ShellView* tabs = tabService->Shell();
    if (tabs == nullptr)
    {
        return;
    }
    IGLBridge* bridge = Contexts::Get<WindowService>()->GetBridge();
    float scale = (windowWidth > 0 && framebufferWidth > 0) ? (float)framebufferWidth / (float)windowWidth : 1.0f;
    float contentTop = EditorUIShellScene::ContentTop();
    int contentTopPixels = (int)std::lround(contentTop * scale);
    int pointHeight = std::max((int)std::lround((float)windowHeight - contentTop), 1);
    int pixelHeight = std::max(framebufferHeight - contentTopPixels, 1);
    // The switch first, so the frame knows whose picture it draws: a tab's,
    // or Home, which is the shell's own (editor-tabs-shell.md D10).
    tabs->Advance(framebufferWidth, pixelHeight);
    bool isHomeShown = tabService->IsHomeShown();

    // The cursor held for the front tab's game (mouse look), and given back
    // the moment that tab no longer asks, or the window loses the keyboard.
    bool wantsCapture = tabs->FrontWantsPointerCapture() && bridge->IsWindowFocused() &&
                        tabService->CloseQuestion().empty();
    if (wantsCapture != isCursorCapturedForTab)
    {
        isCursorCapturedForTab = wantsCapture;
        bridge->SetCursorCaptured(wantsCapture);
    }

    // The pointer the shell itself was given this frame, the user's or an
    // agent's, is the tab's while it is over the tab's picture; a press
    // belongs to whichever it began on until it is let go.
    double pointerX = uiSvc->currentMouseX;
    double pointerY = uiSvc->currentMouseY;
    if (isCursorCapturedForTab)
    {
        // Held, the cursor is nowhere: its travel is what the tab reads.
        bridge->GetCursorPos(&pointerX, &pointerY);
    }
    bool isAnyButtonDown = leftDown || middleDown || rightDown;
    bool isOverContent = !isHomeShown && pointerX >= 0.0 && pointerY >= contentTop && pointerX <= (double)windowWidth &&
                         pointerY <= (double)windowHeight && tabService->CloseQuestion().empty();
    if (isAnyButtonDown && !wasAnyButtonDown)
    {
        isPressTheTabs = isOverContent;
    }
    wasAnyButtonDown = isAnyButtonDown;
    bool isPointerTheTabs = isCursorCapturedForTab || (isAnyButtonDown ? isPressTheTabs : isOverContent);

    ShellView::Pointer pointer;
    if (isPointerTheTabs)
    {
        pointer.x = pointerX;
        pointer.y = pointerY - contentTop;
        pointer.buttons = (leftDown ? 1 : 0) | (middleDown ? 2 : 0) | (rightDown ? 4 : 0);
    }
    tabs->TellWindow(windowWidth, pointHeight, framebufferWidth, pixelHeight, scale, bridge->IsWindowFocused(),
                     Contexts::Get<WindowService>()->IsWindowMinimized(), pointer);
    // Over the tab's picture the cursor is the one that tab's frame asked for.
    int shape = isPointerTheTabs ? tabs->FrontCursorShape() : 0;
    BendGUI::SetCursorShapeElsewhere(shape == 2 ? BendGUI::CursorShape::IBeam
                                                : (shape == 1 ? BendGUI::CursorShape::Hand : BendGUI::CursorShape::Arrow));
}

void EditorUI::ReadTabKeys()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    LabelTabKeys();
    size_t count = sizeof(kTabKeys) / sizeof(kTabKeys[0]);
    wasTabKeyDown.resize(count, false);
    // While a field has focus the keys are the field's, as the editor's own
    // shortcuts are (EditorUIProjectScene::ReadEditorShortcuts).
    bool isFieldActive =
        BendGUI::IsAnyInputActive(Contexts::Get<AgentServer>()->IsDriving() ? BendGUI::BaseInputSource : -1);
    bool chordHeld = Input::Editor::IsCommandKeyDown();
    bool shiftHeld = Input::Editor::IsKeyDown(340) || Input::Editor::IsKeyDown(344);
    for (size_t index = 0; index < count; ++index)
    {
        const TabKey& tabKey = kTabKeys[index];
        bool shiftMatches = tabKey.shift == kShiftEither || (tabKey.shift == kShiftHeld && shiftHeld) ||
                            (tabKey.shift == kShiftNotHeld && !shiftHeld);
        bool isDown = chordHeld && shiftMatches && Input::Editor::IsKeyDown(tabKey.key);
        if (isDown && !wasTabKeyDown[index] && !isFieldActive && !activeScene->IsModalOpen())
        {
            registry->Execute(tabKey.command, nlohmann::json::parse(tabKey.argumentsJson),
                              "key " + ChordLabel() + tabKey.label);
        }
        wasTabKeyDown[index] = isDown;
    }
}

void EditorUI::DrawTabStrip(int windowWidth)
{
    TabService* tabService = Contexts::Get<TabService>();
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    const std::vector<TabService::StripTab>& tabs = tabService->StripTabs();

    const float stripTop = EditorUIProjectScene::TabStripTop();
    const float stripHeight = EditorUIProjectScene::TabStripHeight();
    // A tab is a button's height, Theme::WindowPadding() below the strip's
    // top; what is left under it is Theme::CardPadding(), a panel's gap and
    // the strip's bottom edge (EditorUIProjectScene::ShellTabStripHeight).
    const float tabTop = stripTop + Theme::WindowPadding();
    const float tabHeight = Theme::HeightButton;
    const float textScale = EditorUIProjectScene::kTopBarTextScale;
    // The traffic lights' room on a Mac, at the strip's left end.
#ifdef __APPLE__
    const float leftEnd = 78.0f;
#else
    const float leftEnd = Theme::WindowPadding();
#endif
    const float plusWidth = tabHeight;
    const float rightEnd = (float)windowWidth - EditorUIProjectScene::WindowControlsWidth() - Theme::WindowPadding();
    const float gap = Theme::PanelGap;
    // Home stands first, where a tab's bar had it before the strip was the
    // shell's, and the tabs after it.
    const float homeWidth = 40.0f;
    const float tabsLeft = leftEnd + homeWidth + gap;
    // Settings stands last, at the strip's right end, where Home had it
    // under the window's buttons before the strip was the shell's.
    const float settingsWidth = homeWidth;
    const float settingsX = rightEnd - settingsWidth;
    float available = settingsX - gap - tabsLeft - plusWidth - gap;
    int count = (int)tabs.size();
    float tabWidth = count > 0 ? std::clamp((available - gap * (count - 1)) / (float)count, 72.0f, 220.0f) : 0.0f;

    BendGUI::BeginLayer("window.tabs");
    BendGUI::OccupyRect(0.0f, stripTop, (float)windowWidth - EditorUIProjectScene::WindowControlsWidth(), stripHeight);
    BendGUI::DrawPanel(0.0f, 0.0f, (float)windowWidth, stripTop + stripHeight, Theme::Background);

    // Home: the tab in front taken back to Home (send_tab_home, which is
    // go_home in that tab). Always there, and dimmed while that tab is on
    // Home already: a strip that rearranges itself is one nobody learns.
    bool hasProjectInFront = false;
    bool isHomeInFront = false;
    for (const TabService::StripTab& tab : tabs)
    {
        hasProjectInFront = hasProjectInFront || (tab.isFront && !tab.isEnded && !tab.project.empty());
        isHomeInFront = isHomeInFront || (tab.isFront && !tab.isEnded && tab.project.empty());
    }
    static unsigned int homeIcon = 0;
    if (homeIcon == 0)
    {
        homeIcon = BendGUI::LoadIcon(Constants::IconHome);
    }
    bool isHomeClicked = hasProjectInFront &&
                         BendGUI::DrawButton(leftEnd, tabTop, homeWidth, tabHeight, glm::vec4(0.0f),
                                             glm::vec4(Theme::ButtonHover), Theme::RadiusButton);
    const float homeIconSize = 14.0f;
    glm::vec4 homeIconColor = Theme::TextLightGray;
    if (!hasProjectInFront)
    {
        homeIconColor = Theme::TextGray;
        homeIconColor.a *= 0.5f;
    }
    BendGUI::DrawIcon(homeIcon, leftEnd + (homeWidth - homeIconSize) / 2.0f,
                      tabTop + (tabHeight - homeIconSize) / 2.0f, homeIconSize, homeIconSize, homeIconColor);
    if (isHomeClicked)
    {
        registry->Execute("send_tab_home", nlohmann::json::object(), "the tab strip");
    }

    // Settings: Home's settings popup opened in the tab in front
    // (show_tab_settings, which is show_home_settings in that tab). Always
    // there, as Home is, and dimmed while that tab has a project open: the
    // popup is Home's.
    static unsigned int settingsIcon = 0;
    if (settingsIcon == 0)
    {
        settingsIcon = BendGUI::LoadIcon(Constants::IconSettings);
    }
    bool isSettingsClicked = isHomeInFront &&
                             BendGUI::DrawButton(settingsX, tabTop, settingsWidth, tabHeight, glm::vec4(0.0f),
                                                 glm::vec4(Theme::ButtonHover), Theme::RadiusButton);
    const float settingsIconSize = 14.0f;
    glm::vec4 settingsIconColor = Theme::TextLightGray;
    if (!isHomeInFront)
    {
        settingsIconColor = Theme::TextGray;
        settingsIconColor.a *= 0.5f;
    }
    BendGUI::DrawIcon(settingsIcon, settingsX + (settingsWidth - settingsIconSize) / 2.0f,
                      tabTop + (tabHeight - settingsIconSize) / 2.0f, settingsIconSize, settingsIconSize,
                      settingsIconColor);
    if (isSettingsClicked)
    {
        registry->Execute("show_tab_settings", nlohmann::json::object(), "the tab strip");
    }

    double pointerX = BendGUI::PointerX();
    // A tab's close: a square Theme::PanelGap inside the tab's top, bottom
    // and right end. Any smaller and its cross is cut to an ellipsis.
    const float closeInset = Theme::PanelGap;
    const float closeSize = tabHeight - closeInset * 2.0f;
    // What each tab's process takes of the machine, at the tab's right end
    // before its close: a column as wide as the longest it can say, so a title
    // beside it stands still while the numbers change. Left out of every tab
    // once they are too narrow to leave a title beside it.
    const float usageScale = EditorUI::kCornerTextScale;
    const float usageWidth = BendGUI::GetTextWidth("100% \xC2\xB7 0000 MB", usageScale);
    const float narrowestTabWithUsage = 190.0f;
    const bool hasUsageColumn = tabWidth >= narrowestTabWithUsage;
    long pressedTab = 0;
    for (int index = 0; index < count; ++index)
    {
        const TabService::StripTab& tab = tabs[index];
        float tabX = tabsLeft + (tabWidth + gap) * (float)index;
        bool isHovered = BendGUI::IsPointerOver(tabX, tabTop, tabWidth, tabHeight);
        glm::vec4 fill = tab.isFront ? glm::vec4(Theme::Button) : (isHovered ? glm::vec4(Theme::ButtonHover) : glm::vec4(0.0f));
        // A tab an agent drives is outlined in the app's sign, the colour the
        // window's edges glow in while one does.
        glm::vec4 border = !tab.agent.empty() ? glm::vec4(Theme::AppSign)
                                              : (tab.isFront ? glm::vec4(Theme::Border) : glm::vec4(0.0f));
        BendGUI::DrawPanel(tabX, tabTop, tabWidth, tabHeight, fill, Theme::RadiusButton, Theme::StrokeRegular, border);

        // Its marks, as dots at its left, in the map's colours (project-flow.md
        // D5, M3 b): red the tab ended, does not answer or its build failed;
        // the app's sign, pulsing, a build running. What its project's map
        // sums up, a step
        // failed or something waiting for the user, is the map's own and no
        // mark of the tab's (the user, 2026-12-13: "bu iki boncuğu artık
        // göstermeyelim").
        float contentX = tabX + 10.0f;
        float centreY = tabTop + tabHeight / 2.0f;
        std::vector<glm::vec4> dots;
        if (tab.isEnded || tab.isNotResponding || tab.isBuildFailed)
        {
            dots.push_back(Theme::StatusDown);
        }
        if (tab.isBuilding)
        {
            float pulse = 0.55f + 0.45f * std::sin((float)Time::TotalTime() * 5.0f);
            glm::vec4 working = Theme::AppSign;
            working.a *= pulse;
            dots.push_back(working);
        }
        for (const glm::vec4& dot : dots)
        {
            BendGUI::DrawPanel(contentX, centreY - 3.0f, 6.0f, 6.0f, dot, 3.0f);
            contentX += 10.0f;
        }
        if (tab.isPlaying)
        {
            BendGUI::DrawText("\xE2\x96\xB6", contentX, BendGUI::GetCenteredTextBaseline(centreY, textScale * 0.8f),
                              textScale * 0.8f, Theme::TextGray);
            contentX += BendGUI::GetTextWidth("\xE2\x96\xB6", textScale * 0.8f) + 4.0f;
        }

        std::string title = tab.title.empty() ? std::string("Home") : tab.title;
        if (tab.isEnded)
        {
            title += " (ended)";
        }
        else if (tab.isNotResponding)
        {
            title += " (not responding)";
        }
        else if (!tab.agent.empty())
        {
            title += " \xC2\xB7 " + tab.agent;
        }
        float closeX = tabX + tabWidth - closeSize - closeInset;
        float titleRight = closeX - 4.0f;
        if (hasUsageColumn && tab.usage.isKnown)
        {
            std::string usageText = ProcessUsage::DescribeShortly(tab.usage);
            BendGUI::DrawText(usageText, titleRight - BendGUI::GetTextWidth(usageText, usageScale),
                              BendGUI::GetCenteredTextBaseline(centreY, usageScale), usageScale, Theme::TextGray);
            titleRight -= usageWidth + 8.0f;
        }
        float titleWidth = titleRight - contentX;
        glm::vec4 textColor = (tab.isFront || isHovered) ? glm::vec4(Theme::TextLightGray) : glm::vec4(Theme::TextGray);
        BendGUI::DrawText(FittedTitle(title, titleWidth, textScale), contentX,
                          BendGUI::GetCenteredTextBaseline(centreY, textScale), textScale, textColor);

        // The tab itself, a button under its close.
        bool isClicked = BendGUI::DrawButton(tabX, tabTop, closeX - tabX, tabHeight, glm::vec4(0.0f), glm::vec4(0.0f));
        if (isHovered && BendGUI::WasLeftMousePressed() && pointerX < closeX)
        {
            pressedTab = tab.processId;
        }
        bool isCloseHovered = false;
        bool isCloseClicked = BendGUI::DrawButtonWithText(
            closeX, tabTop + (tabHeight - closeSize) / 2.0f, closeSize, closeSize, "\xC3\x97", glm::vec4(0.0f),
            glm::vec4(Theme::ButtonHover), Theme::TextGray, textScale, Theme::RadiusButton, 0.0f, glm::vec4(0.0f),
            &isCloseHovered);
        if (isCloseClicked)
        {
            registry->Execute("close_tab", {{"pid", tab.processId}, {"force", tab.isNotResponding}}, "the tab strip");
        }
        else if (isClicked && !isTabDragging && !tab.isFront)
        {
            registry->Execute("select_tab", {{"pid", tab.processId}}, "the tab strip");
        }
    }

    // Dragging a tab along the strip moves it, as in a browser.
    if (pressedTab != 0)
    {
        tabDragProcess = pressedTab;
        tabDragStartX = (float)pointerX;
        isTabDragging = false;
    }
    if (tabDragProcess != 0)
    {
        if (BendGUI::IsLeftMouseDown())
        {
            isTabDragging = isTabDragging || std::fabs((float)pointerX - tabDragStartX) > 8.0f;
        }
        else
        {
            if (isTabDragging && tabWidth > 0.0f)
            {
                int index = (int)std::floor(((float)pointerX - tabsLeft) / (tabWidth + gap));
                registry->Execute("move_tab", {{"pid", tabDragProcess}, {"index", std::clamp(index, 0, std::max(count - 1, 0))}},
                                  "the tab strip");
            }
            tabDragProcess = 0;
            isTabDragging = false;
        }
    }

    float plusX = tabsLeft + (tabWidth + gap) * (float)count;
    if (BendGUI::DrawButtonWithText(plusX, tabTop, plusWidth, tabHeight, "+", glm::vec4(0.0f),
                                    glm::vec4(Theme::ButtonHover), Theme::TextLightGray, textScale * 1.3f,
                                    Theme::RadiusButton))
    {
        registry->Execute("new_tab", nlohmann::json::object(), "the tab strip");
    }
    BendGUI::EndLayer();
}

void EditorUI::DrawTabStripEdge(int windowWidth)
{
    // The bottom side of a panel as large as the strip, with no fill, whose
    // other three sides stand outside the window: so the edge is the stroke
    // a card's edge is, in whole pixels as BendGUI draws every stroke, and
    // lies in the strip's last row, over none of the tab's picture below.
    const float outside = 8.0f;
    const float stripBottom = EditorUIProjectScene::TabStripTop() + EditorUIProjectScene::TabStripHeight();
    BendGUI::DrawPanel(-outside, -outside, (float)windowWidth + outside * 2.0f, stripBottom + outside, glm::vec4(0.0f),
                       0.0f, Theme::StrokeRegular, Theme::Border);
}

void EditorUI::DrawTabQuestion(int windowWidth, int windowHeight)
{
    TabService* tabService = Contexts::Get<TabService>();
    const float textScale = EditorUIProjectScene::kTopBarTextScale;
    if (tabService->NoticeSecondsLeft() > 0.0)
    {
        const std::string& notice = tabService->Notice();
        float width = BendGUI::GetTextWidth(notice, textScale) + 32.0f;
        float x = ((float)windowWidth - width) / 2.0f;
        float y = EditorUIProjectScene::TopPanelHeight() + 8.0f;
        BendGUI::BeginLayer("window.tabNotice");
        BendGUI::OccupyRect(x, y, width, 34.0f);
        BendGUI::DrawPanel(x, y, width, 34.0f, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular, Theme::Border);
        BendGUI::DrawText(notice, x + 16.0f, BendGUI::GetCenteredTextBaseline(y + 17.0f, textScale), textScale,
                          Theme::TextLightGray);
        BendGUI::EndLayer();
    }

    const std::vector<std::string>& busy = tabService->CloseQuestion();
    if (busy.empty())
    {
        return;
    }
    BendGUI::BeginLayer("window.closeQuestion");
    BendGUI::OccupyRect(0.0f, 0.0f, (float)windowWidth, (float)windowHeight);
    BendGUI::DrawPanel(0.0f, 0.0f, (float)windowWidth, (float)windowHeight, Theme::Dim);
    float lineHeight = 22.0f;
    float width = 420.0f;
    float height = 70.0f + lineHeight * (float)busy.size() + 52.0f;
    float x = ((float)windowWidth - width) / 2.0f;
    float y = ((float)windowHeight - height) / 2.0f;
    BendGUI::DrawPanel(x, y, width, height, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular, Theme::Border);
    BendGUI::DrawText("Close the window and every tab?", x + 20.0f, y + 32.0f, textScale * 1.1f, Theme::TextLightGray);
    BendGUI::DrawText("These tabs are busy:", x + 20.0f, y + 56.0f, textScale, Theme::TextGray);
    float lineY = y + 56.0f + lineHeight;
    for (const std::string& line : busy)
    {
        BendGUI::DrawText(FittedTitle(line, width - 40.0f, textScale), x + 28.0f, lineY, textScale,
                          Theme::TextLightGray);
        lineY += lineHeight;
    }
    float buttonWidth = 110.0f;
    float buttonHeight = Theme::HeightButtonSmall;
    float buttonY = y + height - buttonHeight - 16.0f;
    if (BendGUI::DrawButtonWithText(x + width - buttonWidth * 2.0f - 28.0f, buttonY, buttonWidth, buttonHeight, "Cancel",
                                    Theme::Button, Theme::ButtonHover, Theme::TextLightGray, textScale, Theme::RadiusButton))
    {
        tabService->AnswerCloseQuestion(false);
    }
    if (BendGUI::DrawButtonWithText(x + width - buttonWidth - 20.0f, buttonY, buttonWidth, buttonHeight, "Close all",
                                    Theme::StatusDown, Theme::StatusDown, glm::vec4(1.0f), textScale, Theme::RadiusButton))
    {
        tabService->AnswerCloseQuestion(true);
    }
    BendGUI::EndLayer();
}

void EditorUI::Render() 
{
    int win_w, win_h;
    int fb_w, fb_h;
    bool leftDown;
    static bool wasLeftDown = false;

    // What the agent injected since the last frame, applied before anything
    // reads input.
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    {
        FrameTiming::Section agentSection("editor: agent events");
        agentServer->ProcessEvents();
        Contexts::Get<UIService>()->frameScrollDelta += agentServer->TakeScrollDelta();
    }

    // What the frame reads of the input, the window and the theme before the
    // scene is drawn.
    FrameTiming::BeginSection("editor: input and window");

    // The theme another editor sharing this data folder changed, looked at
    // once a second (editor-tabs.md M1).
    static std::chrono::steady_clock::time_point themeLookedAt;
    std::chrono::steady_clock::time_point frameStart = std::chrono::steady_clock::now();
    if (frameStart - themeLookedAt >= std::chrono::seconds(1))
    {
        themeLookedAt = frameStart;
        if (Theme::ReloadThemeIfChanged(Constants::ThemeFile()))
        {
            LogService::Log("[EditorUI] The theme was changed by another editor; read again.");
        }
    }

    // Publish text-field focus once per frame so the game's input reads can gate
    // game input at read time. Done AFTER the agent's events so that an
    // agent-sent key that dropped focus this frame (e.g. Enter leaving a
    // field) is reflected before the game phase reads it. A popup holds the
    // keys the same way a focused field does, so a game being played behind it
    // is handed none.
    bool isModalOpen = activeScene->IsModalOpen();
    bool isAgentDriving = agentServer->IsDriving();
    bool isFieldActive = BendGUI::IsAnyInputActive();
    Input::PublishTextInputFocus(isFieldActive || isModalOpen);

    // The pointer is the agent's while it holds the lock and the user's
    // otherwise. It used to follow remoteInputActive, which is set by the
    // first injected click and never cleared, so one agent click took the
    // user's mouse away until the app was restarted. An agent driving by
    // commands alone holds no lock and moves no pointer, but the user's is
    // refused all the same: parked off the window with its buttons up, so
    // nothing lights under it, no click lands and no tooltip opens while the
    // agent works and looks.
    bool middleDown = false;
    bool rightDown = false;
    // The user's own pointer.
    double userMouseX = 0.0;
    double userMouseY = 0.0;
    Contexts::Get<WindowService>()->GetBridge()->GetCursorPos(&userMouseX, &userMouseY);
    bool isUserLeftDown = Contexts::Get<WindowService>()->GetBridge()->IsLeftMouseButtonDown();
    if (s_simulatedUserPointer.isActive &&
        std::chrono::steady_clock::now() - s_simulatedUserPointer.lastEvent < std::chrono::seconds(5))
    {
        userMouseX = s_simulatedUserPointer.x;
        userMouseY = s_simulatedUserPointer.y;
        isUserLeftDown = s_simulatedUserPointer.isLeftDown;
    }
    // While an agent drives, the user's pointer reaches nothing: parked off
    // the window with its button up (agent-input-
    // blocking.md D1). Once the user has taken over, its moving and clicking
    // keep the user's hold.
    if (IsAnAgentDriving())
    {
        userMouseX = -1.0;
        userMouseY = -1.0;
        isUserLeftDown = false;
    }
    else
    {
        // Only a pointer over this window while it is in front: the cursor
        // is read wherever it is, and one moving over another application
        // is not the user using this one.
        static double s_lastUserMouseX = 0.0;
        static double s_lastUserMouseY = 0.0;
        IGLBridge* pointerBridge = Contexts::Get<WindowService>()->GetBridge();
        int pointerWindowWidth = 0;
        int pointerWindowHeight = 0;
        pointerBridge->GetWindowSize(&pointerWindowWidth, &pointerWindowHeight);
        bool isOverWindow = userMouseX >= 0.0 && userMouseY >= 0.0 && userMouseX < pointerWindowWidth &&
                            userMouseY < pointerWindowHeight;
        bool hasMoved = userMouseX != s_lastUserMouseX || userMouseY != s_lastUserMouseY;
        if (isOverWindow && pointerBridge->IsWindowFocused() && (isUserLeftDown || hasMoved))
        {
            agentServer->KeepUserHold();
        }
        s_lastUserMouseX = userMouseX;
        s_lastUserMouseY = userMouseY;
    }
    if (agentServer->IsLocked())
    {
        uiSvc->currentMouseX = agentServer->remoteMouseX.load();
        uiSvc->currentMouseY = agentServer->remoteMouseY.load();
        leftDown = agentServer->remoteMouseLeft.load();
        middleDown = agentServer->remoteMouseMiddle.load();
        rightDown = agentServer->remoteMouseRight.load();
    }
    else if (agentServer->IsDriving())
    {
        uiSvc->currentMouseX = -1.0;
        uiSvc->currentMouseY = -1.0;
        leftDown = false;
    }
    else
    {
        uiSvc->currentMouseX = userMouseX;
        uiSvc->currentMouseY = userMouseY;
        leftDown = isUserLeftDown;
        // Parked above while an agent drives: none of its buttons either.
        bool isUserPointer = userMouseX >= 0.0;
        middleDown = isUserPointer && Contexts::Get<WindowService>()->GetBridge()->IsMiddleMouseButtonDown();
        rightDown = isUserPointer && Contexts::Get<WindowService>()->GetBridge()->IsRightMouseButtonDown();
    }

    // Mouse look (sands-engine.md E1a). The game asked during the last frame's
    // game phase. The pointer becomes the game's only while it is being played
    // here: the Game view, Play, no popup, no text field. The user hands the real cursor over with a
    // click on the Game view, and takes it back with Escape, by moving to
    // another window, or by anything here ending; an agent holding the lock has
    // the pointer without the user's cursor and moves it by /input "look".
    GameHost* gameHost = Contexts::Get<GameHost>();
    IGLBridge* windowBridge = Contexts::Get<WindowService>()->GetBridge();
    // A held run's game is not stepped, so it cannot ask again: until it is,
    // it keeps what it asked last.
    bool isLookRequested =
        gameHost->DidUpdateGameLastFrame() ? Input::TakePointerCaptureRequest() : s_wasLookRequested;
    s_wasLookRequested = isLookRequested;
    // The project's map (project-flow.md M1 c) hides the viewports: the game
    // is drawn into its card now and then, and is not played there.
    bool isFlowShown = activeSceneType == EditorScene::Project && projectScene.IsFlowShown();
    bool isGamePlayedHere = activeSceneType == EditorScene::Project && gameHost->IsRunning() &&
                            gameHost->ActiveView() == GameView::Game && !isModalOpen && !isFieldActive &&
                            !isFlowShown;
    bool canLook = isLookRequested && isGamePlayedHere;
    const GameViewport& gameViewport = gameHost->LastViewport();
    bool isUserOverGame = userMouseX >= gameViewport.panelX && userMouseY >= gameViewport.panelY &&
                          userMouseX < gameViewport.panelX + gameViewport.panelWidth &&
                          userMouseY < gameViewport.panelY + gameViewport.panelHeight;
    bool isUserClickOnGame = isUserLeftDown && !s_wasUserLeftDownForLook && isUserOverGame;
    s_wasUserLeftDownForLook = isUserLeftDown;
    bool wasLookEscapePressed = s_wasLookEscapePressed;
    s_wasLookEscapePressed = false;
    // A held run (Pause, or a viewport left, project-flow.md D27, D28) is not
    // stepped, so the user's cursor is not handed to it: held, it would look
    // at nothing while the game's screens said it could. An agent's look
    // stays, spent only on the frames step_frames hands the game.
    bool isRunHeld = gameHost->IsPaused();
    if (!canLook || isRunHeld || isAgentDriving || wasLookEscapePressed || !windowBridge->IsWindowFocused())
    {
        s_isLookHandedOver = false;
    }
    else if (isUserClickOnGame)
    {
        s_isLookHandedOver = true;
    }
    bool isAgentLooking = canLook && agentServer->IsLocked();
    // An agent's look waits in the server for the frame whose step will read
    // it (step_frames), rather than being spent on one the game never sees.
    double agentLookX = 0.0;
    double agentLookY = 0.0;
    if (gameHost->WillUpdateGame())
    {
        agentServer->TakeLookDelta(agentLookX, agentLookY);
    }
    bool isLookCaptured = s_isLookHandedOver || isAgentLooking;
    s_pointerCapture.Update(*windowBridge, s_isLookHandedOver, isLookCaptured, isAgentLooking ? agentLookX : 0.0,
                            isAgentLooking ? agentLookY : 0.0);

    // The gamepad (sands-engine.md E1b), once per frame as the pointer is: the
    // pad itself while this window is in front and no popup is up, with what
    // an agent holds laid over it. Input hands it to a game only while it is
    // being played, as it does the keys.
    {
        GamepadState deviceGamepad;
        if (!isModalOpen && windowBridge->IsWindowFocused())
        {
            windowBridge->ReadGamepad(deviceGamepad);
        }
        agentServer->PublishGamepad(deviceGamepad);
        Input::PublishWindowFocus(windowBridge->IsWindowFocused());
        // What the game asked its motors for in the last game phase.
        float rumbleLow = 0.0f;
        float rumbleHigh = 0.0f;
        Input::TakeGamepadRumble(rumbleLow, rumbleHigh);
        const bool isRumbleFelt = !isModalOpen && windowBridge->IsWindowFocused() && !isAgentDriving;
        GamepadMotors::Turn(isRumbleFelt ? rumbleLow : 0.0f, isRumbleFelt ? rumbleHigh : 0.0f);
    }

    // Publish the resolved pointer once per frame, before anything consumes it.
    // A hosted game must not have to know whether it is being driven by a hand
    // or by the agent server, and button edges are computed off this one call.
    // While a popup is up the pointer is published parked off the window, idle:
    // the Scene view's navigation and picking read it, and a click on the popup
    // must not also select, orbit or dolly the viewport behind it. BendGUI is
    // still handed the real one below, since the popup is drawn with it.
    if (isModalOpen || isFlowShown)
    {
        // The map, as a popup, is over the viewports that read this pointer.
        Input::PublishMouseState(-1.0, -1.0, false, false, false, 0.0);
    }
    else if (isLookCaptured)
    {
        // The pointer is the game's: it points where a crosshair is, the
        // middle of the Game view, and its buttons are still the mouse's.
        Input::PublishMouseState(gameViewport.panelX + gameViewport.panelWidth * 0.5,
                                 gameViewport.panelY + gameViewport.panelHeight * 0.5,
                                 leftDown, middleDown, rightDown, uiSvc->frameScrollDelta);
    }
    else
    {
        Input::PublishMouseState(uiSvc->currentMouseX, uiSvc->currentMouseY,
                                 leftDown, middleDown, rightDown, uiSvc->frameScrollDelta);
    }
    // Nothing of the game's reads input unless it is being played, which takes
    // the Game view AND Play: the Scene view is the editor's own, a camera to
    // look at the world from while working on it, and a stopped game in the
    // Game view is on show, not in charge. Play is what the facade reads
    // itself; the view is published here.
    Input::PublishGameViewActive(gameHost->ActiveView() == GameView::Game && !isFlowShown);

    // Nothing of the editor's is hovered or clicked while the game has the
    // pointer: the held cursor is nowhere, and a click under it is the game's.
    if (isLookCaptured)
    {
        uiSvc->currentMouseX = -1.0;
        uiSvc->currentMouseY = -1.0;
        leftDown = false;
        userMouseX = -1.0;
        userMouseY = -1.0;
        isUserLeftDown = false;
    }

    Contexts::Get<WindowService>()->GetBridge()->GetWindowSize(&win_w, &win_h);
    Contexts::Get<WindowService>()->GetFramebufferSize(&fb_w, &fb_h);
    Contexts::Get<WindowService>()->GetBridge()->Viewport(0, 0, fb_w, fb_h);
    
    OperateDrag(win_w, leftDown, wasLeftDown);

    TabService* tabService = Contexts::Get<TabService>();
    if (tabService->IsShell())
    {
        TellTabsTheWindow(win_w, win_h, fb_w, fb_h, leftDown, middleDown, rightDown);
        // The shell draws Home itself while a tab on Home is shown, and a
        // tab's picture otherwise (editor-tabs-shell.md D10).
        EditorScene shellScreen = tabService->IsHomeShown() ? EditorScene::Home : EditorScene::Shell;
        if (activeSceneType != shellScreen)
        {
            SetScene(shellScreen);
        }
    }

    // BendGUI includes no engine header, so it is handed the theme's text
    // inset each frame, as Home's settings popup may have changed it.
    BendGUI::SetInputTextInsetLeft(Theme::TextInset);
    // And the corners' smoothing, for the same reason.
    BendGUI::SetDefaultCorner(BendGUI::Corner::Profile::Smooth, Theme::CornerSmoothing);
    // The runtime keeps no theme: the Scene view's overlay is drawn in the
    // colours handed to it here, every frame for the same reason.
    Contexts::Get<GameHost>()->UseSceneViewColors(Theme::CurrentSceneViewColors());
    FrameTiming::EndSection();
    BendGUI::BeginFrame(win_w, win_h, fb_w, fb_h, uiSvc->currentMouseX, uiSvc->currentMouseY, leftDown);
    // Every frame, as every other colour is read: BendGUI keeps its own copy.
    BendGUI::SetTextSelectionColor(Theme::TextSelection);
    FollowSystemAppearance();
    SyncNativeWindowColors();
    // What the system's border covers of the window's top, which the top
    // bar stands below: none once the window is maximised.
    // A tab's window is the shell's: the strip, the window's edge and its
    // buttons are drawn there, and a tab's own picture begins under them.
    EditorUIProjectScene::UseUnderStrip(tabService->IsTab());
    EditorUIProjectScene::UseWindowTopBorder(tabService->IsTab() ? 0.0f : BendGUI::WindowTopBorderHeight(window));
    float tabStripHeight = 0.0f;
    if (tabService->IsShell())
    {
        // The strip ends on a whole pixel, since the tab's picture begins
        // where it ends and is whole pixels itself. Its padding under the
        // tabs carries a stroke's width in points, half a point by default,
        // and the stroke is drawn a whole pixel: so at 100 % the 3.5 points
        // under a tab come to the 3 of a panel's gap and the 1 of the edge.
        float pixelsPerPoint = win_h > 0 ? (float)fb_h / (float)win_h : 1.0f;
        float stripTop = BendGUI::WindowTopBorderHeight(window);
        float stripBottom = stripTop + EditorUIProjectScene::ShellTabStripHeight();
        tabStripHeight = std::round(stripBottom * pixelsPerPoint) / pixelsPerPoint - stripTop;
    }
    EditorUIProjectScene::UseTabStrip(tabStripHeight);
    // Every frame too: Theme::WindowPadding(), which the top bar's line
    // follows, can be changed from Home's settings popup.
    SyncWindowButtons();
    // Asked before the scene draws: a click outside a popup closes it while the
    // scene draws, and the dot's button, drawn after, would take the same
    // release for a click of its own and open the palette again at once.
    bool wasModalOpen = activeScene->IsModalOpen();
    {
        FrameTiming::Section sceneSection(SceneSectionName(activeSceneType));
        activeScene->DrawScene(win_w, win_h);
    }
    FrameTiming::BeginSection("editor: window chrome");
    if (tabService->IsShell())
    {
        DrawTabStrip(win_w);
        ReadTabKeys();
    }
    else if (tabService->IsTab())
    {
        LabelTabKeys();
    }
    if (!tabService->IsTab())
    {
        DrawWindowControls(win_w);
    }
    if (tabService->IsShell())
    {
        DrawTabStripEdge(win_w);
        DrawTabQuestion(win_w, win_h);
    }
    DrawAgentStatusButton(win_w, win_h, wasModalOpen);

    // Whatever screen is up: a command opening a project, or waiting on a
    // build the user sent Home from, is answered from here.
    FrameTiming::EndSection();
    {
        FrameTiming::Section pendingSection("editor: pending commands");
        projectScene.UpdatePendingCommands();
    }
    {
        FrameTiming::Section endFrameSection("editor: BendGUI end of frame");
        BendGUI::EndFrame();
    }
    // What BendGUI drew this frame, which the runtime's GL counts cannot
    // tell apart (editor-performance.md M0 c).
    const BendGUI::FrameStats& guiStats = BendGUI::LastFrameStats();
    FrameTiming::AddCount("bendgui.panels", guiStats.panels);
    FrameTiming::AddCount("bendgui.texts", guiStats.texts);
    FrameTiming::AddCount("bendgui.textCharacters", guiStats.textCharacters);
    FrameTiming::AddCount("bendgui.charactersMeasured", guiStats.charactersMeasured);
    FrameTiming::AddCount("bendgui.wrapTexts", guiStats.wrapTexts);
    FrameTiming::AddCount("bendgui.wrappedLines", guiStats.wrappedLines);
    FrameTiming::AddCount("bendgui.icons", guiStats.icons);
    FrameTiming::AddCount("bendgui.curves", guiStats.curves);
    FrameTiming::AddCount("bendgui.layers", guiStats.layers);
    FrameTiming::AddCount("bendgui.culledPanels", guiStats.culledPanels);
    if (tabService->IsTab())
    {
        BendGUI::CursorShape shape = BendGUI::GetCursorShape();
        tabService->TellCursorShape(shape == BendGUI::CursorShape::IBeam ? 2
                                                                         : (shape == BendGUI::CursorShape::Hand ? 1 : 0));
    }

    // Cleared here rather than where it is read: on the screens that have no
    // viewport, nothing consumes it, and a running total would make the Scene
    // view jump the moment it is opened.
    uiSvc->frameScrollDelta = 0.0;
}

void EditorUI::DrawOverlay()
{
    // The shell draws none: the glow, the dot and an agent's pointer are each
    // tab's own, in its picture.
    if (activeSceneType == EditorScene::Shell)
    {
        return;
    }
    int windowWidth = 0;
    int windowHeight = 0;
    Contexts::Get<WindowService>()->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    // The glow and the agent's pointer are the runtime's, which a player
    // draws too (drive-exports.md M4), and the status dot goes between them.
    AgentOverlay::Colors overlayColors;
    overlayColors.sign = Theme::AppSign;
    overlayColors.pointerCentre = Theme::TextLightGray;
    overlayColors.pointerShadow = Theme::PointerShadow;
    agentOverlay.UseColors(overlayColors);
    // The recording indicator, drawn after this (UIService), in the theme's
    // red.
    Contexts::Get<ScreenRecorder>()->UseIndicatorColor(Theme::StatusDown);
    agentOverlay.Advance(Contexts::Get<AgentServer>()->IsDriving());
    // Each part over the whole window by itself: the glow and the pointer by
    // the runtime's painter, the dot by BendGUI.
    agentOverlay.DrawGlow();
    BendGUI::BeginOverlay();
    DrawAgentStatus(windowWidth, windowHeight);
    DrawUsage(windowWidth, windowHeight);
    BendGUI::EndOverlay();
    agentOverlay.DrawCursor();
}

float EditorUI::UsageTextWidth()
{
    ProcessUsage::Usage usage = Contexts::Get<TabService>()->WindowUsage();
    if (!usage.isKnown)
    {
        return 0.0f;
    }
    std::string widest = ProcessUsage::Describe(usage);
    for (char& character : widest)
    {
        if (character >= '0' && character <= '9')
        {
            character = '0';
        }
    }
    const float gapToTheNext = 16.0f;
    return BendGUI::GetTextWidth(widest, kCornerTextScale) + gapToTheNext;
}

void EditorUI::DrawUsage(int windowWidth, int windowHeight)
{
    ProcessUsage::Usage usage = Contexts::Get<TabService>()->WindowUsage();
    if (!usage.isKnown)
    {
        return;
    }
    // In the corner, its right edge as far in as the dot's left edge is, or
    // beside the cards a project's screen has there.
    float right = (float)windowWidth - Theme::WindowPadding();
    if (activeSceneType == EditorScene::Project)
    {
        right = projectScene.CornerRight((float)windowWidth);
    }
    glm::vec4 textColor = Theme::TextGray;
    // Under a popup it is dimmed as the dot is (DrawAgentStatus).
    if (activeScene->IsModalOpen())
    {
        textColor = glm::vec4(glm::vec3(textColor) * (1.0f - Theme::Dim.a), textColor.a);
    }
    std::string text = ProcessUsage::Describe(usage);
    float centreY = (float)windowHeight - AgentStatusDotCentre();
    BendGUI::DrawText(text, right - BendGUI::GetTextWidth(text, kCornerTextScale),
                      BendGUI::GetCenteredTextBaseline(centreY, kCornerTextScale), kCornerTextScale, textColor);
}

void EditorUI::DrawAgentStatusButton(int windowWidth, int windowHeight, bool wasModalOpen)
{
    bool hasPalette = (activeSceneType == EditorScene::Home || activeSceneType == EditorScene::Project);
    if (!hasPalette || wasModalOpen || activeScene->IsModalOpen() ||
        Contexts::Get<AgentServer>()->GetListenState() == AgentServer::ListenState::NotBuilt)
    {
        return;
    }

    float buttonSize = AgentStatusSize();
    float buttonY = (float)windowHeight - buttonSize;
    // A layer of its own over the screens, which covers the dot's square: what
    // is drawn under the dot — a Home row, the Inspector — is neither hovered
    // nor clicked through it, and anything in a layer above it still is.
    BendGUI::BeginLayer("editor.agent-status");
    BendGUI::OccupyRect(0.0f, buttonY, buttonSize, buttonSize);
    glm::vec4 none = glm::vec4(0.0f);
    bool clicked = BendGUI::DrawButton(0.0f, buttonY, buttonSize, buttonSize, none, none);
    BendGUI::EndLayer();
    if (clicked)
    {
        // What show_command_palette and Cmd+K do.
        commandPalette.Open();
    }
}

void EditorUI::DrawAgentStatus(int windowWidth, int windowHeight)
{
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    AgentServer::ListenState listenState = agentServer->GetListenState();
    if (listenState == AgentServer::ListenState::NotBuilt)
    {
        return;
    }

    std::vector<AgentServer::AgentPresence> mcpClients = agentServer->ConnectedMcpClients();
    // Who is using it now, whether through MCP or not: an agent of curl or a
    // script of its own is no MCP client, and left the dot amber and its
    // label bare while it drove the editor.
    AgentServer::AgentPresence activeAgent = agentServer->ActiveAgent();
    bool isConnected = (!mcpClients.empty() || !activeAgent.name.empty());
    std::string address = "127.0.0.1:" + std::to_string(agentServer->Port());
    glm::vec4 dotColor = Theme::StatusWaiting;
    std::string headline;
    std::string detail;
    if (listenState == AgentServer::ListenState::Failed)
    {
        dotColor = Theme::StatusDown;
        headline = "Agent server is not running";
        // A taken port is no failure: the server listens on another then.
        detail = "Could not listen on any port of 127.0.0.1";
    }
    else if (listenState == AgentServer::ListenState::Starting)
    {
        headline = "Agent server is starting";
        detail = address;
    }
    else if (!mcpClients.empty())
    {
        dotColor = Theme::StatusConnected;
        headline = (mcpClients.size() == 1) ? "Claude is connected through MCP"
                                            : std::to_string(mcpClients.size()) + " Claude sessions are connected through MCP";
        // One: what it said it is ("claude-code/2.0.14", from "mcp
        // claude-code/2.0.14") and its name. More: their names.
        if (mcpClients.size() == 1)
        {
            std::string client = mcpClients.front().client;
            detail = (client.size() > 4 ? client.substr(4) + " as " : std::string()) + mcpClients.front().name;
        }
        else
        {
            const size_t namesShown = 3;
            for (size_t index = 0; index < mcpClients.size() && index < namesShown; ++index)
            {
                detail += (index == 0 ? "" : ", ") + mcpClients[index].name;
            }
            if (mcpClients.size() > namesShown)
            {
                detail += " and " + std::to_string(mcpClients.size() - namesShown) + " more";
            }
        }
    }
    else if (!activeAgent.name.empty())
    {
        dotColor = Theme::StatusConnected;
        headline = "An agent is using the editor, not through MCP";
        detail = activeAgent.name + (activeAgent.chat.empty() ? std::string() : " for " + activeAgent.chat) +
                 " on " + address;
    }
    else
    {
        headline = "No MCP client is connected";
        detail = "Agent server on " + address;
    }

    // The dot alone, in the square that is its button
    // (DrawAgentStatusButton) and where the pointer reads it from, near the
    // window's corner (AgentStatusDotCentre).
    float chipSize = AgentStatusSize();
    float chipX = 0.0f;
    float chipY = (float)windowHeight - chipSize;
    // A disc: the agent cursor's own icon, tinted, the same disc the agent's
    // pointer is drawn with.
    static unsigned int discIcon = 0;
    if (discIcon == 0)
    {
        discIcon = BendGUI::LoadIcon(Constants::IconAgentCursor);
    }
    // While a popup is up the dot is not a button (DrawAgentStatusButton), and
    // looks it: drawn as if under the popup's dim (black at 65 %), where the
    // overlay would otherwise leave it lit above everything dimmed around it.
    bool isUnderPopup = activeScene->IsModalOpen();
    if (isUnderPopup)
    {
        const float popupDimAlpha = Theme::Dim.a;
        dotColor = glm::vec4(glm::vec3(dotColor) * (1.0f - popupDimAlpha), dotColor.a);
    }
    float dotSize = kAgentStatusDotSize;
    float dotCentreX = chipX + AgentStatusDotCentre();
    float dotCentreY = chipY + chipSize - AgentStatusDotCentre();
    // While connected the dot sends out a signal: a disc of its own colour
    // that grows out from under it and fades as it goes, once a period, the
    // way a live link pings. Not under a popup, where the dot is dimmed. Drawn
    // unsnapped: it grows by less than a pixel a frame for most of the
    // period, which snapped to whole pixels stepped instead of growing.
    if (isConnected && listenState == AgentServer::ListenState::Listening && !isUnderPopup)
    {
        const float signalPeriodSeconds = 1.6f;
        const float signalReach = 2.4f;
        float phase = std::fmod(Time::TotalTime(), signalPeriodSeconds) / signalPeriodSeconds;
        float easedPhase = 1.0f - (1.0f - phase) * (1.0f - phase);
        float signalSize = dotSize * (1.0f + (signalReach - 1.0f) * easedPhase);
        glm::vec4 signalColor = dotColor;
        signalColor.a = dotColor.a * 0.55f * (1.0f - phase) * (1.0f - phase);
        BendGUI::DrawIconUnsnapped(discIcon, dotCentreX - signalSize / 2.0f, dotCentreY - signalSize / 2.0f,
                                   signalSize, signalSize, signalColor);
    }
    BendGUI::DrawIcon(discIcon, dotCentreX - dotSize / 2.0f, dotCentreY - dotSize / 2.0f, dotSize, dotSize, dotColor);

    // Every editor says which branch it was made from, to the dot's
    // right, so two editors of two checkouts side by side are told apart at a
    // glance (read once: the bundle does not change under a running editor),
    // and after it the title of the Claude chat using it now
    // (AgentServer::ActiveAgent), else the name of the agent using it when it
    // named no chat, so two windows of one build are told apart by who is at
    // each.
    static const std::string buildBranch = Constants::BuildBranch();
    if (!buildBranch.empty())
    {
        const float labelScale = kCornerTextScale;
        std::string buildLabel = buildBranch;
        std::string activeChat = activeAgent.chat.empty() ? activeAgent.name : activeAgent.chat;
        if (!activeChat.empty())
        {
            // Kept clear of the Hierarchy and Inspector's column: a long
            // title is cut where a character begins, and "..." put after it.
            const float widestChat = 320.0f;
            if (BendGUI::GetTextWidth(activeChat, labelScale) > widestChat)
            {
                while (!activeChat.empty() && BendGUI::GetTextWidth(activeChat + "...", labelScale) > widestChat)
                {
                    // The last character whole: its continuation bytes, then
                    // the byte that begins it.
                    while (!activeChat.empty() && (static_cast<unsigned char>(activeChat.back()) & 0xC0) == 0x80)
                    {
                        activeChat.pop_back();
                    }
                    if (!activeChat.empty())
                    {
                        activeChat.pop_back();
                    }
                }
                activeChat += "...";
            }
            buildLabel += " \xC2\xB7 " + activeChat;
        }
        glm::vec4 labelColor = Theme::TextGray;
        if (isUnderPopup)
        {
            labelColor = glm::vec4(glm::vec3(labelColor) * (1.0f - Theme::Dim.a), labelColor.a);
        }
        // As far right of the dot's centre as it always was.
        const float labelFromDotCentre = 14.0f;
        BendGUI::DrawText(buildLabel, dotCentreX + labelFromDotCentre,
                          BendGUI::GetCenteredTextBaseline(dotCentreY, labelScale), labelScale, labelColor);
    }

    // What it means, above it while the pointer is on it, and — since nothing
    // shows that it is a button — what a click on it does. Not while a popup is
    // up: then it is neither.
    bool isHovered = (uiSvc->currentMouseX >= chipX && uiSvc->currentMouseX <= chipX + chipSize &&
                      uiSvc->currentMouseY >= chipY && uiSvc->currentMouseY <= chipY + chipSize);
    if (!isHovered || isUnderPopup)
    {
        return;
    }
#ifdef __APPLE__
    const std::string clickHint = "Click for commands (Cmd+K)";
#else
    const std::string clickHint = "Click for commands (Ctrl+K)";
#endif
    bool hasPalette = (activeSceneType == EditorScene::Home || activeSceneType == EditorScene::Project);
    std::vector<std::pair<std::string, float>> lines = {{headline, 0.42f}, {detail, 0.36f}};
    if (hasPalette)
    {
        lines.push_back({clickHint, 0.36f});
    }

    float padding = 12.0f;
    float lineHeight = 18.0f;
    float labelWidth = 0.0f;
    for (const auto& [text, scale] : lines)
    {
        labelWidth = std::max(labelWidth, BendGUI::GetTextWidth(text, scale));
    }
    float labelHeight = padding * 2.0f + lineHeight * (float)lines.size() - 2.0f;
    // Its left edge on the dot's, as far in as the editor's cards.
    float labelX = Theme::WindowPadding();
    float labelY = chipY - 8.0f - labelHeight;
    float labelBoxWidth = std::min(labelWidth + padding * 2.0f, (float)windowWidth - Theme::WindowPadding() * 2.0f);
    BendGUI::DrawPanel(labelX, labelY, labelBoxWidth, labelHeight, Theme::Background, 16.0f, Theme::StrokeRegular, Theme::Border);
    for (size_t index = 0; index < lines.size(); ++index)
    {
        float lineCentre = labelY + padding + 8.0f + lineHeight * (float)index;
        BendGUI::DrawText(lines[index].first, labelX + padding,
                          BendGUI::GetCenteredTextBaseline(lineCentre, lines[index].second), lines[index].second,
                          index == 0 ? Theme::TextLightGray : Theme::TextGray);
    }
}

// Where the agent's pointer is, while it drives the app. The app reads that
// pointer instead of the user's for as long as the lock is held, but nothing
// showed where it was, so the user watched clicks land from nowhere. A small
// white centre on the point the agent names, and a teal dot in the glow's
// colour that trails it (the icon is a filled disc, its hotspot its middle),
// with a soft drop shadow fixed to the dot and a little bigger than it
// (icon-cursor-2-shadow, the same disc blurred), so the shadow still shows as
// a rim once it has moved under the dot. While one of the agent's buttons is down the dot shrinks and its shadow
// moves in under it, the way a pressed button sinks onto what it sits on, so a
// click can be seen. Only once the agent has sent a pointer at all: before
// that the pointer sits at the window's corner and means nothing.
void EditorUI::OperateDrag(int win_w, bool& leftDown, bool& wasLeftDown)
{
#ifndef __APPLE__
    // Only the macOS window is frameless and dragged by the editor's own bar;
    // elsewhere the system's title bar does it, and a press on the bar is a
    // press on whatever is drawn there (windows-port.md D7).
    wasLeftDown = leftDown;
    return;
#endif
    bool isPressed = leftDown && !wasLeftDown;
    wasLeftDown = leftDown;

    // The second frame of a press handed on as a click: its release.
    if (barClickFramesLeft > 0)
    {
        barClickFramesLeft--;
        leftDown = false;
        return;
    }

    if (!leftDown)
    {
        isWindowDragHeld = false;
    }

    if (isBarPressUndecided)
    {
        if (!leftDown)
        {
            // Let go of before it moved or was held: a click, handed on from
            // where it was let go, so the popup's dim takes it and closes.
            // Not if the popup has gone meanwhile (a build that ended), or
            // the click would land on the bar's button under it.
            isBarPressUndecided = false;
            if (activeScene->IsModalOpen())
            {
                leftDown = true;
                barClickFramesLeft = 1;
            }
            return;
        }

        barPressHeldSeconds += Time::DeltaTime();
        double movedX = uiSvc->currentMouseX - barPressX;
        double movedY = uiSvc->currentMouseY - barPressY;
        bool hasMoved = std::sqrt(movedX * movedX + movedY * movedY) >= kBarDragDistance;
        if (!hasMoved && barPressHeldSeconds < kBarDragHoldSeconds)
        {
            leftDown = false;
            return;
        }

        isBarPressUndecided = false;
        BendGUI::StartWindowDrag(window);
        isWindowDragHeld = true;
    }

    bool canDrag = activeScene->CanDragWindow(win_w);
    bool isOverDragArea = activeScene->IsOverWindowDragArea(uiSvc->currentMouseX, uiSvc->currentMouseY, win_w,
                                                              EditorUIProjectScene::TopPanelHeight());
    if (isPressed && isOverDragArea && canDrag)
    {
        // With no popup up, what is under the strip is the bar itself, which a
        // click does nothing on, so the drag starts at once. With one, the
        // press may be a click meant to close it, and waits to tell.
        if (activeScene->IsModalOpen())
        {
            isBarPressUndecided = true;
            barPressX = uiSvc->currentMouseX;
            barPressY = uiSvc->currentMouseY;
            barPressHeldSeconds = 0.0f;
            leftDown = false;
            return;
        }

        // The second press of a double click zooms the window, as the
        // system's own title bar does; its first has started a drag already,
        // which a press let go of where it was moves nothing.
        if (BendGUI::GetLeftPressClickCount() == 2)
        {
            BendGUI::ActOnTitleBarDoubleClick(window);
            isWindowDragHeld = true;
            leftDown = false;
            return;
        }

        BendGUI::StartWindowDrag(window);
        isWindowDragHeld = true;
    }

    if (isWindowDragHeld)
    {
        leftDown = false;
    }
}

EditorUI::~EditorUI()
{
    // Home's folder picker, if it is still up: closed, and on Windows its
    // thread joined, before the window it belongs to goes.
    LocalDataService::StopChoosingFolder();
    BendGUI::SetWindowResizeSnap(window, nullptr);
    agentOverlay.Release();
    BendGUI::Shutdown();
}