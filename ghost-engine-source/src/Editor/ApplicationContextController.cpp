#include "ApplicationContextController.h"
#include <iostream>
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/TimeService.h"
#include "Contexts/Editor/Builder/ExportRunner.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/Services/UpdateService.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Game/GameHost.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/BootTrace.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/Time.h"
#include "BendGUI.h"

#include <cmath>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
    // The thread that draws goes a step before the others. It works a
    // millisecond or two of a frame's eight, and a project's build runs a
    // compiler on every core but one: beside fifteen of them it waited up to
    // 60 ms for its turn, and a step ahead no more than 3, the build taking
    // no longer. (The compilers put behind instead kept the frame as well,
    // and left the user's build behind every other session's.) On a Mac the
    // system does it for an application's main thread itself.
    void DrawAheadOfOthers()
    {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
#endif
    }

    // How long after the user last touched the window its frames still come
    // at full pace, for what the touch set moving to settle: a hover, a
    // scroll, a camera gliding to where it was sent, a panel opening.
    constexpr double kInputSettleSeconds = 1.0;
    // How long an editor sleeps between frames while nothing works in it and
    // nothing moves: what anything that changes with no event to wake the
    // loop waits at most to be drawn. The same for one no one can see (a tab
    // behind another, a window minimised, editor-tabs.md D8), and well under
    // the five seconds after which a tab whose heartbeat stopped is "not
    // responding". The shell draws its tab's frames as they come, and the
    // strip on the same beat.
    constexpr double kIdleFrameSeconds = 2.0;
    // While a text field has the caret in a window with the keyboard, the
    // caret's beat: half a second (BendGUI's is on for the first half of each
    // second), the frame just past it, which a wait that ends a little early
    // would otherwise draw on the wrong side of.
    constexpr double kCaretBeatSeconds = 0.5;
    constexpr double kPastTheBeatSeconds = 0.02;
}

ApplicationContextController::ApplicationContextController()
{
    Contexts::CreateContexts();

    // The runtime registered the window, the clock, the platform, the log and
    // the audio device. These six are the editor's own, and a player built
    // from a game project registers none of them — a player has no compiler,
    // ships the module and behaviours its editor built, and is updated by
    // exporting it again.
    ServiceLocator& appServices = Contexts::AppServices();
    appServices.AddService<UIService>();
    appServices.AddService<ProjectService>();
    appServices.AddService<ProjectBuilder>();
    appServices.AddService<ExportRunner>();
    appServices.AddService<UpdateService>();
    // Last: it reads what the others report (a build, a run) to tell
    // the other tabs of its window what this one is busy with.
    appServices.AddService<TabService>();

    Contexts::ActivateContexts();
    BootTrace::Note("Every service bound");

    // The editor opens muted: a game played in it makes no sound until the top
    // bar's speaker, set_audio_muted or Cmd+Shift+M turns it on. A player opens
    // with its sound, since the runtime's own default is unmuted.
    Contexts::Get<AudioService>()->SetMuted(true);

    // The programs the last editor of this data folder linked, compiled on
    // a thread of their own from now on, while Home is up and a project is
    // built (GLProgram.h): a scene's first frame then links what the driver
    // already has. A window's shell draws no scene, and warms nothing.
    WindowService* windowService = Contexts::Get<WindowService>();
    if (windowService->HasWindow() && !Contexts::Get<TabService>()->IsShell())
    {
        GLProgram::BeginWarmUp(Constants::WorkDir() + "/gl-programs", windowService->GetBridge());
        // And the compiler found and the SDK hashed, which the first project's
        // build would otherwise do first while its module is looked up.
        Contexts::Get<ProjectBuilder>()->WarmUp();
    }
    BootTrace::Note("The warm-ups started; the first frame next");
}

void ApplicationContextController::Run()
{
    WindowService* winSvc = Contexts::Get<WindowService>();
    if (!winSvc->HasWindow())
    {
        return;
    }

    DrawAheadOfOthers();
    IGLBridge* bridge = winSvc->GetBridge();
    
    bridge->SetRefreshCallback([this, bridge]() 
    {
        if (this->RenderFrame())
        {
            bridge->SwapBuffers();
        }
    });

    while (!bridge->ShouldClose()) 
    {
        RenderFrame();
        BootTrace::Note("A frame drawn, to be swapped");
        bridge->SwapBuffers();
        // An editor with nothing changing sleeps between frames
        // (SecondsToWait), woken at once by the user's hand, the agent server,
        // the shell or a tab; every other frame polls, paced by the swap as
        // always.
        // The next frame's first section (FrameTiming): the window's events.
        FrameTiming::Section eventsSection("events");
        double waitSeconds = SecondsToWait();
        if (waitSeconds > 0.0)
        {
            winSvc->WaitForEvents(waitSeconds);
        }
        else
        {
            bridge->PollEvents();
        }
    }
}

double ApplicationContextController::SecondsToWait() const
{
    // Taken every frame, so a frame asked for is the next one only.
    bool isFrameAsked = WindowService::TakeKeepDrawing();
    TabService* tabService = Contexts::Get<TabService>();
    const char* workingReason = tabService->WorkingReason();
    if (workingReason != nullptr)
    {
        // A run no one can see is told apart: its frames step the game and
        // leave its picture out (EditorUIProjectScene::DrawGamePanel).
        tabService->NotePace(tabService->IsUnseen() ? "run unseen" : workingReason);
        return 0.0;
    }
    WindowService* windowService = Contexts::Get<WindowService>();
    if (tabService->IsBehind() || windowService->IsWindowMinimized())
    {
        tabService->NotePace("unseen");
        return kIdleFrameSeconds;
    }
    IGLBridge* bridge = windowService->GetBridge();
    bool isButtonDown = bridge->IsLeftMouseButtonDown() || bridge->IsMiddleMouseButtonDown() ||
                        bridge->IsRightMouseButtonDown();
    if (isFrameAsked || isButtonDown || WindowService::SecondsSinceUserInput() < kInputSettleSeconds)
    {
        tabService->NotePace(isFrameAsked ? "moving" : (isButtonDown ? "button held" : "touch"));
        return 0.0;
    }
    if (bridge->IsWindowFocused() && BendGUI::IsAnyInputActive())
    {
        tabService->NotePace("caret");
        return kCaretBeatSeconds - std::fmod(bridge->GetTime(), kCaretBeatSeconds) + kPastTheBeatSeconds;
    }
    tabService->NotePace("idle");
    return kIdleFrameSeconds;
}

bool ApplicationContextController::RenderFrame() 
{
    // Thread safety against OS modal resize injections
    static std::mutex renderMutex;
    // Prevent concurrent jitter overlap
    if (renderMutex.try_lock()) 
    {
        // Update the high-level contexts
        Contexts::MasterUpdate();
        renderMutex.unlock();   
        return true;
    }
    return false;
}

ApplicationContextController::~ApplicationContextController()
{
    // The game goes first, while the window it drew into is still here.
    // DeactivateContexts shuts the app's services down before the game's, and
    // the window is one of them, so a game left for GameHost's own shutdown
    // releases its GL objects against a context that is already gone. A player
    // clears its game here for the same reason.
    //
    // This is also the quit that matches Stop: Clear ends the run, so quitting
    // mid-run saves the world as it was authored rather than as it was played,
    // the same as going Home.
    Contexts::Get<GameHost>()->Clear();
    // Its context is a window of the bridge's, which goes with the contexts.
    GLProgram::EndWarmUp();
    Contexts::DeactivateContexts();
}