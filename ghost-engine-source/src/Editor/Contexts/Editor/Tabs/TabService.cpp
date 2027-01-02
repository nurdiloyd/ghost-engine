// httplib first: on Windows it brings winsock2.h, which must come before
// anything that brings windows.h.
#include "Plugins/httplib.h"

#include "Contexts/Editor/Tabs/TabService.h"
#include "Infrastructure/BootTrace.h"

#include "Contexts/Contexts.h"
#include "Contexts/Editor/Builder/ExportRunner.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/ScreenRecorder.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/FileLock.h"
#include "Infrastructure/Process.h"
#include "Infrastructure/SaveFiles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>

namespace
{
    namespace fs = std::filesystem;

    // A tab whose heartbeat is older than this while its process runs is
    // "not responding" (M5).
    constexpr double kNotRespondingSeconds = 5.0;
    // A tab that finds no shell alive for this long closes itself, in order:
    // there is no window left to show it.
    constexpr double kShellLostSeconds = 3.0;
    // How long an editor still counts as working after an agent's last
    // change (D8): what it set moving is drawn as it goes, and the next one
    // of an agent at work finds the editor awake.
    constexpr double kAgentWorkSeconds = 5.0;
    // And after its last read, which the frame it woke has answered: a
    // moment, so one that asks again at once is answered at the display's
    // pace, and for as long as a picture asked for is not drawn yet. A read
    // every few seconds, which is how an agent waits for something, once held
    // an editor at full pace for as long as it waited.
    constexpr double kAgentReadSeconds = 0.1;
    // How long after its last request an agent is still said to be at a tab,
    // in the strip and to a window that closes.
    constexpr double kAgentAtTabSeconds = 3.0;

    std::string Environment(const char* name)
    {
        const char* value = std::getenv(name);
        return value != nullptr ? std::string(value) : std::string();
    }

    // What this process is to its window, settled before the contexts are
    // made (TabService::PrepareWindow), and the agent port its launch asked
    // for: the shell's own (D10), handed on to the editor started alone in
    // its place on a machine whose driver cannot share textures.
    enum class StartRole
    {
        Alone,
        Shell,
        Tab
    };
    StartRole g_startRole = StartRole::Alone;
    std::string g_launchAgentPort;

    // A record written beside itself and renamed over, without SaveFiles'
    // flush to the disk: read whole or not at all, and cheap enough for a
    // heartbeat a second (D8).
    void WriteLightly(const std::string& path, const std::string& bytes, long processId)
    {
        std::string temporary = path + ".writing-" + std::to_string(processId);
        {
            std::ofstream out(fs::u8path(temporary), std::ios::binary | std::ios::trunc);
            out << bytes;
        }
        std::error_code renameError;
        for (int attempt = 0; attempt < 5; attempt++)
        {
            renameError.clear();
            fs::rename(fs::u8path(temporary), fs::u8path(path), renameError);
            if (!renameError)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        // Only this user reads it: it carries the channel's token.
        std::error_code permissionError;
        fs::permissions(fs::u8path(path), fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace,
                        permissionError);
    }

    long long NowMilliseconds()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    // What a process or the whole window takes of the machine, as get_state
    // and list_tabs say it: null until it is known.
    nlohmann::json UsageState(const ProcessUsage::Usage& usage)
    {
        if (!usage.isKnown)
        {
            return nlohmann::json();
        }
        return {{"cpuPercent", std::round(usage.cpuPercent * 10.0) / 10.0}, {"memoryBytes", usage.memoryBytes}};
    }

    std::string RandomToken()
    {
        std::random_device device;
        std::uniform_int_distribution<int> digit(0, 15);
        const char* digits = "0123456789abcdef";
        std::string text;
        for (int index = 0; index < 32; index++)
        {
            text += digits[digit(device)];
        }
        return text;
    }

    // The folder every editor on this machine keeps its open projects' records
    // in, beside the agents' endpoint files (D6).
    fs::path OpenProjectsDirectory()
    {
        return fs::u8path(Constants::AgentEndpointsDir()).parent_path() / "open-projects";
    }

    // A path spelled one way whatever way it was given: absolute, with its
    // separators forward and, on Windows, in lower case.
    std::string PathKey(const std::string& directory)
    {
        std::error_code error;
        fs::path absolute = fs::weakly_canonical(fs::u8path(directory), error);
        if (error)
        {
            absolute = fs::absolute(fs::u8path(directory), error);
        }
        std::string key = absolute.generic_u8string();
        while (key.size() > 1 && key.back() == '/')
        {
            key.pop_back();
        }
#ifdef _WIN32
        std::transform(key.begin(), key.end(), key.begin(), [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        });
#endif
        return key;
    }

    std::string Fnv1aHex(const std::string& text)
    {
        unsigned long long hash = 1469598103934665603ULL;
        for (unsigned char character : text)
        {
            hash ^= character;
            hash *= 1099511628211ULL;
        }
        char hex[17];
        std::snprintf(hex, sizeof(hex), "%016llx", hash);
        return hex;
    }

    // The window lock of a group's folder: one for the process, used by its
    // main thread only (FileLock's rule).
    FileLock& WindowLock()
    {
        static FileLock windowLock((fs::u8path(Constants::WorkDir()) / "tabs" / "window.lock").u8string());
        return windowLock;
    }
}

void TabService::ChannelRequest::Answer(int answerStatus, const std::string& text)
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (isAnswered)
        {
            return;
        }
        isAnswered = true;
        status = answerStatus;
        answer = text;
    }
    done.notify_all();
}

// --- Before the contexts ---

void TabService::PrepareWindow()
{
    if (Environment("GHOST_TABS") == "off")
    {
        g_startRole = StartRole::Alone;
        return;
    }
    if (Environment("GHOST_TAB_CHILD") == "1")
    {
        // A tab: its own window is never shown; the shell's is what is seen.
        g_startRole = StartRole::Tab;
        WindowService::OpenHidden();
        return;
    }
    // The shell, whose window the user sees. Its agent server takes the
    // port this launch was given: Home is the shell's (D10), and a project
    // opened there is a tab of its own on any port.
    g_startRole = StartRole::Shell;
    g_launchAgentPort = Environment("GHOST_AGENT_PORT");
}

bool TabService::HandOffToRunningGroup()
{
    if (Environment("GHOST_TABS") == "off" || Environment("GHOST_TAB_CHILD") == "1")
    {
        return false;
    }
    std::string bytes;
    if (!SaveFiles::Read((fs::u8path(Constants::WorkDir()) / "tabs" / "shell.json").u8string(), bytes))
    {
        return false;
    }
    nlohmann::json shell = nlohmann::json::parse(bytes, nullptr, false);
    if (!shell.is_object() || shell.value("channelPort", 0) <= 0)
    {
        return false;
    }
    long shellProcess = shell.value("pid", 0L);
    if (shellProcess <= 0 || !IsProcessAlive(shellProcess))
    {
        return false;
    }
    // A process that reused an ended shell's id is not that shell.
    long long startedAt = TabWindow::ProcessStartMilliseconds(shellProcess);
    long long recorded = shell.value("startedAt", 0LL);
    if (startedAt != 0 && recorded != 0 && std::llabs(startedAt - recorded) >= 2000)
    {
        return false;
    }
    httplib::Client client("127.0.0.1", shell.value("channelPort", 0));
    client.set_connection_timeout(1, 0);
    client.set_read_timeout(3, 0);
    httplib::Headers headers = {{"X-Ghost-Tab-Token", shell.value("token", std::string())}};
    httplib::Result answer = client.Post("/new-tab", headers, "{}", "application/json");
    return answer && answer->status == 200;
}

// --- The service ---

TabService::TabService() = default;

TabService::~TabService() = default;

void TabService::Bind()
{
    ownProcessId = ProcessId();
    ownStartedAt = TabWindow::ProcessStartMilliseconds(ownProcessId);
    startedAtClock = std::chrono::steady_clock::now();
    role = g_startRole == StartRole::Shell ? Role::Shell : (g_startRole == StartRole::Tab ? Role::Tab : Role::Alone);
    isEnabled = role != Role::Alone;
    RegisterCommands();
    WindowService* windowService = Contexts::Get<WindowService>();
    if (!isEnabled)
    {
        LogService::Log("[Tabs] Off (GHOST_TABS=off): this editor is a window of its own.");
        // The frame's detour by itself, to hold picture against picture
        // (editor-tabs-shell.md M1).
        if (Environment("GHOST_OFFSCREEN_FRAME") == "1")
        {
            std::string frameError;
            if (tabFrame.BeginMirror(windowService->GetNativeWindow(), frameError))
            {
                windowService->UseRemoteWindow(&tabFrame);
                isFrameInUse = true;
                LogService::Log("[Tabs] GHOST_OFFSCREEN_FRAME: the frame is drawn into a framebuffer of its own and "
                                "copied to the window.");
            }
            else
            {
                LogService::Log("[Tabs] GHOST_OFFSCREEN_FRAME: " + frameError + ".");
            }
        }
        return;
    }

    // A window with tabs needs a tab's picture to reach the shell's process.
    std::string reason;
    bool isSurfaceAvailable = SharedSurface::IsAvailable(reason);
    BootTrace::Note("Tabs: asked whether textures can be shared");
    if (!isSurfaceAvailable)
    {
        LogService::Log("[Tabs] No tabs on this machine: " + reason + ".");
        if (role == Role::Shell)
        {
            // The editor alone, in a window of its own, on the port this
            // launch was given: started in this one's place.
            Process::Command command;
            fs::path executable = ExecutablePath();
            command.arguments = {executable.u8string()};
            command.workingDirectory = executable.parent_path().u8string();
            command.environmentOverrides = {{"GHOST_TABS", "off"}, {"GHOST_AGENT_PORT", g_launchAgentPort}};
            Process::StartFree(command);
        }
        role = Role::Alone;
        isEnabled = false;
        windowService->GetBridge()->RequestClose();
        return;
    }

    std::error_code error;
    fs::create_directories(fs::u8path(TabsDirectory()), error);
    token = RandomToken();

    worker = std::thread([this]()
    {
        RunWorker();
    });
    StartChannel();
    BootTrace::Note("Tabs: the channel listens");

    std::vector<Record> found = ReadRecords();
    if (role == Role::Shell)
    {
        // A group begins with its shell: the records the last session left
        // are dropped (restoring them is Later, Q4). A tab still alive is one
        // whose shell ended, and is closing itself.
        std::vector<long> live;
        for (const Record& record : found)
        {
            if (IsLive(record))
            {
                live.push_back(record.processId);
            }
            else
            {
                fs::remove(fs::u8path(RecordPath(record.processId)), error);
            }
        }
        ChangeWindow([&live](WindowRecord& changed)
        {
            changed.order.erase(std::remove_if(changed.order.begin(), changed.order.end(),
                                               [&live](long processId)
                                               {
                                                   return std::find(live.begin(), live.end(), processId) == live.end();
                                               }),
                                changed.order.end());
            if (std::find(live.begin(), live.end(), changed.front) == live.end())
            {
                changed.front = 0;
            }
        });
        shellView = std::make_unique<ShellView>();
        shellView->SetWakeWindow(windowService->GetSystemWindowHandle());
        WriteShellRecord();
        LogService::Log(std::string("[Tabs] The shell of the group in ") + TabsDirectory() +
                        ": the window is this process's, and its channel listens on 127.0.0.1:" +
                        std::to_string(channelPort.load()) + ".");
        if (live.empty())
        {
            AddHomeTab(0, 0, true);
        }
        return;
    }

    // A tab: its frame goes to the shell and its window is the shell's.
    std::string frameError;
    if (!tabFrame.Begin(ownProcessId, token, windowService->GetNativeWindow(), frameError))
    {
        LogService::Log("[Tabs] This tab cannot be shown: " + frameError + ".");
        windowService->GetBridge()->RequestClose();
    }
    else
    {
        windowService->UseRemoteWindow(&tabFrame);
        tabFrame.SetWakeWindow(windowService->GetSystemWindowHandle());
        isFrameInUse = true;
    }
    BootTrace::Note("Tabs: the frame and its link made");
    // Shown, this process's own window would be a black one on the desktop:
    // nothing draws into it, and the window the user sees is the shell's.
    windowService->KeepOwnWindowHidden(
        "This editor is a tab: its picture is shown in the shell's window, and its own window, which nothing draws "
        "into, is never shown or moved. Ask the shell (work/tabs/shell.json's agentPort) for the window.");
    long after = std::atol(Environment("GHOST_TAB_AFTER").c_str());
    long replacing = std::atol(Environment("GHOST_TAB_REPLACES").c_str());
    bool takesFront = Environment("GHOST_TAB_FRONT") == "1";
    ChangeWindow([this, after, replacing, takesFront](WindowRecord& changed)
    {
        changed.order.erase(std::remove(changed.order.begin(), changed.order.end(), ownProcessId), changed.order.end());
        // Started from a tab on Home, it takes that tab's place, in front if
        // that one was (D10); a tab on Home closed meanwhile leaves it after.
        auto replaced = replacing != 0 ? std::find(changed.order.begin(), changed.order.end(), replacing)
                                       : changed.order.end();
        if (replaced != changed.order.end())
        {
            *replaced = ownProcessId;
            if (changed.front == replacing)
            {
                changed.front = ownProcessId;
            }
        }
        else
        {
            auto parent = std::find(changed.order.begin(), changed.order.end(), after);
            changed.order.insert(parent == changed.order.end() ? changed.order.end() : parent + 1, ownProcessId);
        }
        if (takesFront || changed.front == 0)
        {
            changed.front = ownProcessId;
        }
    });
    WriteOwnRecord();
    TellOthersChanged();
    LogService::Log(std::string("[Tabs] A tab of the group in ") + TabsDirectory() +
                    "; its channel listens on 127.0.0.1:" + std::to_string(channelPort.load()) + ".");
}

void TabService::Shutdown()
{
    RemoveOpenProjectRecord();
    if (isFrameInUse)
    {
        Contexts::Get<WindowService>()->UseRemoteWindow(nullptr);
        tabFrame.End();
        isFrameInUse = false;
    }
    if (!isEnabled)
    {
        return;
    }
    std::error_code error;
    if (role == Role::Shell)
    {
        shellView.reset();
        fs::remove(fs::u8path(ShellPath()), error);
    }
    else
    {
        // An orderly end is a closed tab: it leaves the strip. A crash never
        // gets here, and its tab stays, marked as ended (M5).
        ChangeWindow([this](WindowRecord& changed)
        {
            changed.order.erase(std::remove(changed.order.begin(), changed.order.end(), ownProcessId),
                                changed.order.end());
            if (changed.front == ownProcessId)
            {
                changed.front = 0;
            }
        });
        fs::remove(fs::u8path(RecordPath(ownProcessId)), error);
        if (!isClosingWindow)
        {
            TellOthersChanged();
        }
    }

    if (channelServer)
    {
        channelServer->stop();
    }
    if (channelThread.joinable())
    {
        channelThread.join();
    }
    {
        std::lock_guard<std::mutex> lock(requestMutex);
        for (const std::shared_ptr<ChannelRequest>& request : channelRequests)
        {
            request->Answer(503, "closing");
        }
        channelRequests.clear();
    }
    // What was asked of the others is sent before the worker stops: a window
    // that closes tells every tab to close.
    {
        std::lock_guard<std::mutex> lock(workMutex);
        isWorkerStopping = true;
    }
    workChanged.notify_all();
    if (worker.joinable())
    {
        worker.join();
    }
}

void TabService::Update()
{
    Process::ReapFreeProcesses();
    UpdateOpenProjectRecord();
    MeasureUsage();
    if (!isEnabled)
    {
        return;
    }
    framesSinceBind++;
    WindowService* windowService = Contexts::Get<WindowService>();

    // What the worker finished: answers from the others.
    std::vector<std::function<void()>> finished;
    {
        std::lock_guard<std::mutex> lock(workMutex);
        finished.swap(finishedWork);
    }
    for (const std::function<void()>& callback : finished)
    {
        callback();
    }

    ServeChannelRequests();

    if (role == Role::Tab)
    {
        // A tab started to open a project opens it once the editor is up.
        if (!isOpenRequestRun && framesSinceBind >= 2)
        {
            isOpenRequestRun = true;
            std::string toOpen = Environment("GHOST_TAB_OPEN");
            if (!toOpen.empty())
            {
                CommandRegistry::Run run = Contexts::Get<CommandRegistry>()->Execute("open_project", {{"path", toOpen}}, "tab");
                if (run.outcome == CommandRegistry::Run::Outcome::Ran)
                {
                    openRequestReply = run.reply;
                    isOpenRequestWaiting = true;
                }
                else
                {
                    openedMark = {{"project", toOpen}, {"ok", false}, {"message", "open_project could not run: " + run.problem}};
                    WriteOwnRecord();
                }
            }
        }
        // What it answered, told in its record: the shell's open_project
        // answers with it (D10).
        if (isOpenRequestWaiting && openRequestReply.IsDone())
        {
            isOpenRequestWaiting = false;
            openedMark = {{"project", Environment("GHOST_TAB_OPEN")},
                          {"ok", openRequestReply.Succeeded()},
                          {"message", openRequestReply.Message()}};
            // Code waiting on trust is told too, so the shell's answer says
            // it as the tab's own open_project does (trust_code on the tab).
            nlohmann::json openedData = openRequestReply.Data();
            if (openedData.is_object() && openedData.value("trustPending", false))
            {
                openedMark["trustPending"] = true;
            }
            WriteOwnRecord();
        }
        // The tab the window is to show hands its frames over at once,
        // before the shell has told it so.
        tabFrame.SetWanted(window.front == ownProcessId);
        FollowFront();
    }

    // The window's own close (Alt+F4, a WM_CLOSE from outside; its button asks
    // first, close_window): every tab of the window ends (D9).
    IGLBridge* bridge = windowService->GetBridge();
    if (role == Role::Shell && bridge->ShouldClose() && !isQuitting && !isClosingWindow)
    {
        isClosingWindow = true;
        for (const Record& record : ReadRecords())
        {
            if (IsLive(record))
            {
                Send(record.processId, "/close", {{"window", true}});
            }
        }
    }

    // Once a second, and at once when an agent comes to the tab or leaves it:
    // a read wakes a tab for a frame or two, and the next may be two seconds
    // off, by when a window that closes has not asked about its agent.
    auto now = std::chrono::steady_clock::now();
    bool isAgentHere = IsAgentAtTab();
    if (now - heartbeatAt >= std::chrono::seconds(1) || isAgentHere != wasAgentHere)
    {
        heartbeatAt = now;
        wasAgentHere = isAgentHere;
        if (role == Role::Shell)
        {
            WriteShellRecord();
        }
        else
        {
            WriteOwnRecord();
        }
        WatchGroup();
    }
    // The strip is read twice a second by the shell, which draws it; a tab
    // reads it when list_tabs asks.
    if (role == Role::Shell && now - stripReadAt >= std::chrono::milliseconds(500))
    {
        RefreshStrip();
    }
    if (role == Role::Shell)
    {
        SyncShell();
    }
    PublishEndpointDetails();

    for (size_t index = 0; index < pendingReplies.size();)
    {
        PendingReply& pending = pendingReplies[index];
        if (pending.isDone(pending.reply))
        {
            pendingReplies.erase(pendingReplies.begin() + index);
        }
        else if (now > pending.deadline)
        {
            pending.reply.Fail(pending.timeoutMessage, ReadState());
            pendingReplies.erase(pendingReplies.begin() + index);
        }
        else
        {
            index++;
        }
    }
}

const char* TabService::WorkingReason() const
{
    const char* reason = WorkBesideTheRun();
    if (reason != nullptr)
    {
        return reason;
    }
    // A held run stands still until it is stepped or let go: it is drawn
    // like a stopped game, when something is touched.
    GameHost* gameHost = Contexts::Get<GameHost>();
    return (gameHost->IsRunning() && gameHost->WillUpdateGame()) ? "run" : nullptr;
}

bool TabService::IsUnseen() const
{
    bool isOutOfSight = IsBehind() || Contexts::Get<WindowService>()->IsWindowMinimized();
    return isOutOfSight && WorkBesideTheRun() == nullptr;
}

const char* TabService::WorkBesideTheRun() const
{
    if (isQuitting)
    {
        return "quitting";
    }
    if (!pendingReplies.empty())
    {
        return "tab reply";
    }
    if (!homeOpenings.empty())
    {
        return "tab opening";
    }
    if (std::chrono::steady_clock::now() - startedAtClock < std::chrono::seconds(5))
    {
        return "starting";
    }
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    if (agentServer->SecondsSinceLastChange() < kAgentWorkSeconds || agentServer->IsLocked())
    {
        return "agent";
    }
    if (agentServer->SecondsSinceLastRequest() < kAgentReadSeconds || agentServer->IsPictureAsked())
    {
        return "agent read";
    }
    // Asked for its load's next piece once a frame (IGame::ContinueLoading):
    // an idle frame in two seconds would make a load of seconds a minute's.
    if (Contexts::Get<GameHost>()->IsGameLoading())
    {
        return "game loading";
    }
    if (Contexts::Get<ProjectBuilder>()->IsBusy())
    {
        return "build";
    }
    if (Contexts::Get<ExportRunner>()->ReadStatus().isRunning)
    {
        return "export";
    }
    if (Contexts::Get<ScreenRecorder>()->IsRecording())
    {
        return "recording";
    }
    if (Contexts::Get<CommandRegistry>()->WaitingCount() > 0)
    {
        return "command waiting";
    }
    AssetService* assetService = Contexts::Get<AssetService>();
    if (assetService->MeshesLoading() > 0 || assetService->TexturesLoading() > 0)
    {
        return "assets loading";
    }
    std::lock_guard<std::mutex> lock(requestMutex);
    return channelRequests.empty() ? nullptr : "tab request";
}

bool TabService::IsWorking() const
{
    return WorkingReason() != nullptr;
}

void TabService::NotePace(const char* reason)
{
    framesByPace[reason]++;
}

bool TabService::IsBehind() const
{
    // Never the shell, which draws the window, nor the tab the window is to
    // show, whether the shell has told it so yet or not.
    return role == Role::Tab && !tabFrame.IsFront() && window.front != ownProcessId;
}

bool TabService::IsIdleHidden() const
{
    return IsBehind() && !IsWorking();
}

// --- Files ---

std::string TabService::TabsDirectory() const
{
    return (fs::u8path(Constants::WorkDir()) / "tabs").u8string();
}

std::string TabService::RecordPath(long processId) const
{
    return (fs::u8path(TabsDirectory()) / (std::to_string(processId) + ".json")).u8string();
}

std::string TabService::WindowPath() const
{
    return (fs::u8path(TabsDirectory()) / "window.json").u8string();
}

bool TabService::ReadRecord(long processId, Record& outRecord) const
{
    std::string bytes;
    if (!SaveFiles::Read(RecordPath(processId), bytes))
    {
        return false;
    }
    nlohmann::json json = nlohmann::json::parse(bytes, nullptr, false);
    if (!json.is_object())
    {
        return false;
    }
    outRecord.processId = json.value("pid", 0L);
    outRecord.startedAt = json.value("startedAt", 0LL);
    outRecord.channelPort = json.value("channelPort", 0);
    outRecord.token = json.value("token", std::string());
    outRecord.agentPort = json.value("agentPort", 0);
    outRecord.title = json.value("title", std::string());
    outRecord.project = json.value("project", std::string());
    outRecord.heartbeat = json.value("heartbeat", 0LL);
    outRecord.isShown = json.value("shown", false);
    outRecord.marks = json.contains("marks") ? json["marks"] : nlohmann::json::object();
    return outRecord.processId == processId;
}

std::vector<TabService::Record> TabService::ReadRecords() const
{
    std::vector<Record> found;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(fs::u8path(TabsDirectory()), error))
    {
        std::string stem = entry.path().stem().u8string();
        if (entry.path().extension() != ".json" || stem.empty() ||
            stem.find_first_not_of("0123456789") != std::string::npos)
        {
            continue;
        }
        Record record;
        if (ReadRecord(std::atol(stem.c_str()), record))
        {
            found.push_back(record);
        }
    }
    return found;
}

std::string TabService::ShellPath() const
{
    return (fs::u8path(TabsDirectory()) / "shell.json").u8string();
}

bool TabService::ReadShell(Record& outRecord, long& outShown) const
{
    outShown = 0;
    std::string bytes;
    if (!SaveFiles::Read(ShellPath(), bytes))
    {
        return false;
    }
    nlohmann::json json = nlohmann::json::parse(bytes, nullptr, false);
    if (!json.is_object())
    {
        return false;
    }
    outRecord.processId = json.value("pid", 0L);
    outRecord.startedAt = json.value("startedAt", 0LL);
    outRecord.channelPort = json.value("channelPort", 0);
    outRecord.token = json.value("token", std::string());
    outRecord.agentPort = json.value("agentPort", 0);
    outRecord.heartbeat = json.value("heartbeat", 0LL);
    outRecord.usage = json.contains("usage") ? json["usage"] : nlohmann::json::array();
    outShown = json.value("shown", 0L);
    return outRecord.processId != 0;
}

void TabService::WriteShellRecord()
{
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    int agentPort = agentServer->GetListenState() == AgentServer::ListenState::Listening ? agentServer->Port() : 0;
    long shown = shellView ? shellView->ShownProcessId() : 0;
    nlohmann::json json = {{"pid", ownProcessId},
                           {"startedAt", ownStartedAt},
                           {"channelPort", channelPort.load()},
                           {"token", token},
                           {"agentPort", agentPort},
                           {"shown", shown},
                           {"usage", usage.ToJson()},
                           {"heartbeat", NowMilliseconds()}};
    WriteLightly(ShellPath(), json.dump(2) + "\n", ownProcessId);
    shownWritten = shown;
}

void TabService::MeasureUsage()
{
    auto now = std::chrono::steady_clock::now();
    if (role == Role::Tab || now - usageMeasuredAt < std::chrono::seconds(1))
    {
        return;
    }
    usageMeasuredAt = now;
    std::vector<long> processIds = {ownProcessId};
    // The tabs as the strip last read them, and those started that have not
    // written a record yet.
    for (const ShellView::Tab& tab : liveTabs)
    {
        processIds.push_back(tab.processId);
    }
    for (long processId : startingTabs)
    {
        processIds.push_back(processId);
    }
    usage.Measure(processIds);
}

TabService::WindowRecord TabService::ReadWindow() const
{
    WindowRecord read;
    std::string bytes;
    if (!SaveFiles::Read(WindowPath(), bytes))
    {
        return read;
    }
    nlohmann::json json = nlohmann::json::parse(bytes, nullptr, false);
    if (!json.is_object())
    {
        return read;
    }
    read.front = json.value("front", 0L);
    if (json.contains("order") && json["order"].is_array())
    {
        for (const nlohmann::json& entry : json["order"])
        {
            if (entry.is_number_integer())
            {
                read.order.push_back(entry.get<long>());
            }
        }
    }
    return read;
}

void TabService::WriteWindow(const WindowRecord& written) const
{
    nlohmann::json json = {{"front", written.front}, {"order", written.order}};
    // Rewritten at every switch and dropped at the next launch: written
    // whole, without the flush to the disk a switch would wait on.
    WriteLightly(WindowPath(), json.dump(2) + "\n", ownProcessId);
}

void TabService::ChangeWindow(const std::function<void(WindowRecord&)>& change)
{
    FileLockGuard lock(WindowLock(), 2000);
    WindowRecord changed = ReadWindow();
    change(changed);
    WriteWindow(changed);
    window = changed;
}

bool TabService::IsLive(const Record& record) const
{
    if (record.processId == ownProcessId)
    {
        return true;
    }
    if (!IsProcessAlive(record.processId))
    {
        return false;
    }
    // A process that reused an ended tab's id is not that tab.
    long long startedAt = TabWindow::ProcessStartMilliseconds(record.processId);
    return startedAt == 0 || record.startedAt == 0 || std::llabs(startedAt - record.startedAt) < 2000;
}

std::string TabService::OwnTitle() const
{
    ProjectService* projectService = Contexts::Get<ProjectService>();
    std::lock_guard<std::mutex> lock(projectService->projectMutex);
    if (projectService->activeProjectDirectory.empty())
    {
        return "Home";
    }
    return projectService->activeProjectTitle.empty() ? std::string("Project") : projectService->activeProjectTitle;
}

bool TabService::IsAgentAtTab() const
{
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    return agentServer->IsLocked() || agentServer->SecondsSinceLastRequest() < kAgentAtTabSeconds;
}

nlohmann::json TabService::OwnMarks() const
{
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    // Who is at the tab: its chat's title, else the agent's own name (the
    // lock holder, or whoever asked something a moment ago).
    std::string agent;
    if (IsAgentAtTab())
    {
        AgentServer::AgentPresence active = agentServer->ActiveAgent();
        if (!active.chat.empty())
        {
            agent = active.chat;
        }
        else if (!active.name.empty())
        {
            agent = active.name;
        }
        else
        {
            agent = "agent";
        }
    }
    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    nlohmann::json marks = {{"building", builder->IsBusy()},
                            {"buildFailed", !builder->LastFailure().empty()},
                            {"playing", Contexts::Get<GameHost>()->IsRunning()},
                            {"agent", agent}};
    // The map's sum, only of the project open now (M3 b).
    std::string project = Contexts::Get<ProjectService>()->ActiveProjectDirectory();
    if (!project.empty() && project == flowProject)
    {
        marks["flow"] = flowMark;
    }
    // What the project it was started to open answered (D10).
    if (!openedMark.is_null())
    {
        marks["opened"] = openedMark;
    }
    return marks;
}

void TabService::TellFlow(const std::string& projectDirectory, const nlohmann::json& mark)
{
    flowProject = projectDirectory;
    flowMark = mark;
}

nlohmann::json TabService::FlowOfProject(const std::string& directory)
{
    if (!isEnabled || directory.empty())
    {
        return nlohmann::json::object();
    }
    auto now = std::chrono::steady_clock::now();
    if (!hasReadProjectFlows || now - projectFlowsReadAt >= std::chrono::milliseconds(500))
    {
        hasReadProjectFlows = true;
        projectFlowsReadAt = now;
        projectFlows.clear();
        for (const Record& record : ReadRecords())
        {
            nlohmann::json marks = record.processId == ownProcessId ? OwnMarks() : record.marks;
            if (record.project.empty() || !IsLive(record) || !marks.contains("flow"))
            {
                continue;
            }
            nlohmann::json flow = marks["flow"];
            flow["pid"] = record.processId;
            if (directoryKeys.find(record.project) == directoryKeys.end())
            {
                directoryKeys[record.project] = PathKey(record.project);
            }
            projectFlows[directoryKeys[record.project]] = flow;
        }
    }
    if (directoryKeys.find(directory) == directoryKeys.end())
    {
        directoryKeys[directory] = PathKey(directory);
    }
    auto found = projectFlows.find(directoryKeys[directory]);
    return found == projectFlows.end() ? nlohmann::json::object() : found->second;
}

void TabService::WriteOwnRecord()
{
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    int agentPort = agentServer->GetListenState() == AgentServer::ListenState::Listening ? agentServer->Port() : 0;
    nlohmann::json json = {{"pid", ownProcessId},
                           {"startedAt", ownStartedAt},
                           {"channelPort", channelPort.load()},
                           {"token", token},
                           {"agentPort", agentPort},
                           {"title", OwnTitle()},
                           {"project", Contexts::Get<ProjectService>()->ActiveProjectDirectory()},
                           {"shown", tabFrame.IsFront()},
                           {"marks", OwnMarks()},
                           {"heartbeat", NowMilliseconds()}};
    // Unchanged but for its heartbeat most seconds, and read whole or not at
    // all: written without SaveFiles' flush to the disk, which a heartbeat a
    // second does not need and an idle tab behind the window would pay for
    // every second (D8).
    WriteLightly(RecordPath(ownProcessId), json.dump(2) + "\n", ownProcessId);
}

// --- The channel ---

void TabService::StartChannel()
{
    channelServer = std::make_unique<httplib::Server>();
    // Its listen loop asks for a connection every 100 ms, not httplib's
    // Windows default of every millisecond (AgentServer::Bind has why).
    channelServer->set_idle_interval(0, 100000);
    auto handle = [this](const std::string& path)
    {
        return [this, path](const httplib::Request& request, httplib::Response& response)
        {
            if (request.get_header_value("X-Ghost-Tab-Token") != token)
            {
                response.status = 401;
                response.set_content("{\"error\":\"no token, or the wrong one\"}", "application/json");
                return;
            }
            auto queued = std::make_shared<ChannelRequest>();
            queued->path = path;
            queued->body = nlohmann::json::parse(request.body.empty() ? "{}" : request.body, nullptr, false);
            {
                std::lock_guard<std::mutex> lock(requestMutex);
                channelRequests.push_back(queued);
            }
            WindowService::WakeMainLoop();
            std::unique_lock<std::mutex> lock(queued->mutex);
            bool isAnswered = queued->done.wait_for(lock, std::chrono::seconds(3), [&queued]()
            {
                return queued->isAnswered;
            });
            response.status = isAnswered ? queued->status : 504;
            response.set_content(isAnswered ? queued->answer : std::string("{\"error\":\"no answer\"}"),
                                 "application/json");
        };
    };
    for (const char* path : {"/close", "/changed", "/new-tab", "/close-window", "/choose-folder",
                             "/stop-choosing-folder", "/folder-chosen", "/go-home", "/show-settings", "/home-in-place"})
    {
        channelServer->Post(path, handle(path));
    }
    int port = channelServer->bind_to_any_port("127.0.0.1");
    if (port <= 0)
    {
        LogService::Log("[Tabs] The tab channel could not listen; nothing can be asked of this process by another.");
        return;
    }
    channelPort.store(port);
    channelThread = std::thread([this]()
    {
        channelServer->listen_after_bind();
    });
}

void TabService::ServeChannelRequests()
{
    std::vector<std::shared_ptr<ChannelRequest>> requests;
    {
        std::lock_guard<std::mutex> lock(requestMutex);
        requests.swap(channelRequests);
    }
    for (const std::shared_ptr<ChannelRequest>& request : requests)
    {
        HandleChannelRequest(request);
    }
}

void TabService::HandleChannelRequest(const std::shared_ptr<ChannelRequest>& request)
{
    if (request->path == "/changed")
    {
        request->Answer(200, "{\"ok\":true}");
        if (request->body.is_object() && request->body.value("projects", false))
        {
            Contexts::Get<ProjectService>()->ReloadProjects();
        }
        WatchGroup();
        RefreshStrip();
        return;
    }
    if (request->path == "/close" && role == Role::Tab)
    {
        request->Answer(200, "{\"ok\":true}");
        if (request->body.is_object() && request->body.value("window", false))
        {
            isClosingWindow = true;
            QuitSelf();
            return;
        }
        std::string error;
        CloseTab(ownProcessId, false, error);
        return;
    }
    if (request->path == "/new-tab")
    {
        // A second launch of the app on this folder (D9), or a tab's own
        // new_tab: a tab on Home, in front, as "+" makes, unless the body
        // says otherwise.
        std::string project = request->body.is_object() ? request->body.value("project", std::string()) : std::string();
        bool isBackground = request->body.is_object() && request->body.value("background", false);
        long after = request->body.is_object() ? request->body.value("after", 0L) : 0L;
        std::string error;
        long started = 0;
        if (project.empty() && role == Role::Shell)
        {
            // A tab on Home, the shell's own (D10): after the tab that asked,
            // or the one in front.
            started = AddHomeTab(after != 0 ? after : ReadWindow().front, 0, !isBackground);
        }
        else
        {
            started = NewTab(project, isBackground, error);
        }
        request->Answer(started != 0 ? 200 : 500, nlohmann::json({{"pid", started}, {"error", error}}).dump());
        return;
    }
    if (request->path == "/home-in-place" && role == Role::Shell)
    {
        // A tab that went Home ends: a tab on Home takes its place, in front
        // if it was (D10).
        long leaving = request->body.is_object() ? request->body.value("pid", 0L) : 0L;
        long home = AddHomeTab(0, leaving, false);
        request->Answer(200, nlohmann::json({{"home", home}}).dump());
        return;
    }
    if (request->path == "/go-home" && role == Role::Tab)
    {
        // The strip's Home button, which is the shell's: this tab's own
        // go_home, with whatever it answers.
        CommandRegistry::Run run =
            Contexts::Get<CommandRegistry>()->Execute("go_home", nlohmann::json::object(), "the tab strip");
        bool isHome = run.outcome == CommandRegistry::Run::Outcome::Ran && run.reply.IsDone() && run.reply.Succeeded();
        request->Answer(isHome ? 200 : 409, nlohmann::json({{"message", run.reply.Message()}}).dump());
        return;
    }
    if (request->path == "/show-settings" && role == Role::Tab)
    {
        // The strip's Settings button, which is the shell's: this tab's own
        // show_home_settings, with whatever it answers.
        CommandRegistry::Run run =
            Contexts::Get<CommandRegistry>()->Execute("show_home_settings", nlohmann::json::object(), "the tab strip");
        bool isShown = run.outcome == CommandRegistry::Run::Outcome::Ran && run.reply.IsDone() && run.reply.Succeeded();
        request->Answer(isShown ? 200 : 409, nlohmann::json({{"message", run.reply.Message()}}).dump());
        return;
    }
    if (request->path == "/close-window" && role == Role::Shell)
    {
        CloseWindow(request->body.is_object() && request->body.value("force", false));
        request->Answer(200, nlohmann::json({{"asked", closeQuestion}}).dump());
        return;
    }
    if (request->path == "/choose-folder" && role == Role::Shell)
    {
        // A tab's folder picker, shown over the window, which is this
        // process's (D7).
        std::string reason;
        if (folderAsker != 0 || LocalDataService::IsChoosingFolder())
        {
            request->Answer(409, "{\"error\":\"the folder picker is already open\"}");
            return;
        }
        std::string prompt = request->body.is_object() ? request->body.value("prompt", std::string()) : std::string();
        const bool isIconFile = request->body.is_object() && request->body.value("iconFile", false);
        if (!LocalDataService::BeginChoosingFolder(prompt, reason,
                                                   isIconFile ? LocalDataService::Choosing::IconFile
                                                              : LocalDataService::Choosing::Folder))
        {
            request->Answer(500, nlohmann::json({{"error", reason}}).dump());
            return;
        }
        folderAsker = request->body.is_object() ? request->body.value("pid", 0L) : 0L;
        request->Answer(200, "{\"ok\":true}");
        return;
    }
    if (request->path == "/stop-choosing-folder" && role == Role::Shell)
    {
        LocalDataService::StopChoosingFolder();
        folderAsker = 0;
        request->Answer(200, "{\"ok\":true}");
        return;
    }
    if (request->path == "/folder-chosen" && role == Role::Tab)
    {
        std::string folder = request->body.is_object() ? request->body.value("folder", std::string()) : std::string();
        if (isChoosingInShell)
        {
            isChoosingInShell = false;
            shellFolder = folder;
            shellFolderChoice = folder.empty() ? LocalDataService::FolderChoice::Cancelled
                                               : LocalDataService::FolderChoice::Chosen;
        }
        request->Answer(200, "{\"ok\":true}");
        return;
    }
    request->Answer(404, "{\"error\":\"no such request\"}");
}

void TabService::Send(long processId, const std::string& path, const nlohmann::json& body,
                      std::function<void(int status, const std::string& answer)> onAnswer, int timeoutMilliseconds)
{
    Record target;
    if (!ReadRecord(processId, target))
    {
        if (onAnswer)
        {
            onAnswer(0, "");
        }
        return;
    }
    SendTo(target, path, body, onAnswer, timeoutMilliseconds);
}

void TabService::SendToShell(const std::string& path, const nlohmann::json& body,
                             std::function<void(int status, const std::string& answer)> onAnswer,
                             int timeoutMilliseconds)
{
    Record shell;
    long shown = 0;
    if (!ReadShell(shell, shown))
    {
        if (onAnswer)
        {
            onAnswer(0, "");
        }
        return;
    }
    SendTo(shell, path, body, onAnswer, timeoutMilliseconds);
}

void TabService::SendTo(const Record& target, const std::string& path, const nlohmann::json& body,
                        std::function<void(int status, const std::string& answer)> onAnswer, int timeoutMilliseconds)
{
    if (target.channelPort <= 0)
    {
        if (onAnswer)
        {
            onAnswer(0, "");
        }
        return;
    }
    std::string bodyText = body.dump();
    std::lock_guard<std::mutex> lock(workMutex);
    work.push_back([this, target, path, bodyText, onAnswer, timeoutMilliseconds]()
    {
        httplib::Client client("127.0.0.1", target.channelPort);
        client.set_connection_timeout(0, 500000);
        client.set_read_timeout(timeoutMilliseconds / 1000, (timeoutMilliseconds % 1000) * 1000);
        httplib::Headers headers = {{"X-Ghost-Tab-Token", target.token}};
        httplib::Result result = client.Post(path, headers, bodyText, "application/json");
        int status = result ? result->status : 0;
        std::string answer = result ? result->body : std::string();
        if (onAnswer)
        {
            std::lock_guard<std::mutex> finishedLock(workMutex);
            finishedWork.push_back([onAnswer, status, answer]()
            {
                onAnswer(status, answer);
            });
        }
    });
    workChanged.notify_all();
}

void TabService::RunWorker()
{
    while (true)
    {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(workMutex);
            workChanged.wait(lock, [this]()
            {
                return isWorkerStopping || !work.empty();
            });
            if (work.empty())
            {
                return;
            }
            job = std::move(work.front());
            work.pop_front();
        }
        job();
        WindowService::WakeMainLoop();
    }
}

void TabService::TellOthersChanged(long first)
{
    // The tab a switch waits on first, then the shell, which shows what
    // changed, then the rest: they are told one after another.
    if (first != 0 && first != ownProcessId)
    {
        Send(first, "/changed", nlohmann::json::object(), nullptr, 1000);
    }
    if (role == Role::Tab)
    {
        SendToShell("/changed", nlohmann::json::object(), nullptr, 1000);
    }
    for (const Record& record : ReadRecords())
    {
        if (record.processId != ownProcessId && record.processId != first && IsLive(record))
        {
            Send(record.processId, "/changed", nlohmann::json::object(), nullptr, 1000);
        }
    }
}

// --- The window ---

void TabService::TellCursorShape(int shape)
{
    if (role == Role::Tab)
    {
        tabFrame.AskCursorShape(shape);
    }
}

void TabService::TellProjectRenamed()
{
    if (role != Role::Tab)
    {
        return;
    }
    WriteOwnRecord();
    SendToShell("/changed", {{"projects", true}}, nullptr, 1000);
}

bool TabService::BeginChoosingFolder(const std::string& prompt, std::string& outReason,
                                     LocalDataService::Choosing choosing)
{
    if (role != Role::Tab)
    {
        return LocalDataService::BeginChoosingFolder(prompt, outReason, choosing);
    }
    if (isChoosingInShell)
    {
        outReason = "the folder picker is already open";
        return false;
    }
    isChoosingInShell = true;
    shellFolderChoice = LocalDataService::FolderChoice::None;
    shellFolder.clear();
    SendToShell("/choose-folder",
                {{"prompt", prompt},
                 {"pid", ownProcessId},
                 {"iconFile", choosing == LocalDataService::Choosing::IconFile}},
                [this](int status, const std::string&)
                {
                    // Not shown: as if it had been cancelled.
                    if (status != 200 && isChoosingInShell)
                    {
                        isChoosingInShell = false;
                        shellFolderChoice = LocalDataService::FolderChoice::Cancelled;
                    }
                });
    return true;
}

bool TabService::IsChoosingFolder() const
{
    return role == Role::Tab ? isChoosingInShell : LocalDataService::IsChoosingFolder();
}

LocalDataService::FolderChoice TabService::TakeFolderChoice(std::string& outFolder)
{
    if (role != Role::Tab)
    {
        return LocalDataService::TakeFolderChoice(outFolder);
    }
    if (isChoosingInShell)
    {
        return LocalDataService::FolderChoice::None;
    }
    LocalDataService::FolderChoice choice = shellFolderChoice;
    shellFolderChoice = LocalDataService::FolderChoice::None;
    if (choice == LocalDataService::FolderChoice::Chosen)
    {
        outFolder = shellFolder;
    }
    return choice;
}

void TabService::StopChoosingFolder()
{
    if (role != Role::Tab)
    {
        LocalDataService::StopChoosingFolder();
        return;
    }
    if (isChoosingInShell)
    {
        SendToShell("/stop-choosing-folder", nlohmann::json::object());
    }
    isChoosingInShell = false;
    shellFolderChoice = LocalDataService::FolderChoice::None;
}

void TabService::FollowFront()
{
    bool isFront = tabFrame.IsFront();
    AudioService* audio = Contexts::Get<AudioService>();
    if (isFront && isHidden)
    {
        // The sound it had is its again.
        audio->SetMuted(wasMutedBeforeHiding);
        isHidden = false;
        WriteOwnRecord();
        LogService::Log("[Tabs] In front.");
    }
    else if (!isFront && !isHidden)
    {
        wasMutedBeforeHiding = audio->IsMuted();
        audio->SetMuted(true);
        isHidden = true;
        WriteOwnRecord();
        LogService::Log("[Tabs] Behind.");
    }
}

void TabService::SyncShell()
{
    // Whether the tab in front still runs, looked at ten times a second: one
    // that ended is replaced without waiting for the second's look.
    auto now = std::chrono::steady_clock::now();
    if (window.front != 0 && now - frontLookedAt >= std::chrono::milliseconds(100))
    {
        frontLookedAt = now;
        if (!IsProcessAlive(window.front))
        {
            WatchGroup();
            RefreshStrip();
        }
    }
    // A tab's folder picker, answered: told to the tab that asked.
    if (folderAsker != 0)
    {
        std::string folder;
        LocalDataService::FolderChoice choice = LocalDataService::TakeFolderChoice(folder);
        if (choice != LocalDataService::FolderChoice::None)
        {
            Send(folderAsker, "/folder-chosen",
                 {{"folder", choice == LocalDataService::FolderChoice::Chosen ? folder : std::string()}});
            folderAsker = 0;
        }
        else if (!IsProcessAlive(folderAsker))
        {
            LocalDataService::StopChoosingFolder();
            folderAsker = 0;
        }
    }
    shellView->Sync(liveTabs, window.front);
    // What the window shows changed: said at once, for whoever waits on it
    // (select_tab).
    if (shellView->ShownProcessId() != shownWritten)
    {
        WriteShellRecord();
    }
}

void TabService::QuitSelf()
{
    if (isQuitting)
    {
        return;
    }
    isQuitting = true;
    LogService::Log("[Tabs] Closing this tab.");
    Contexts::Get<WindowService>()->GetBridge()->RequestClose();
    WindowService::WakeMainLoop();
}

long TabService::NextTabAfterClosing(long processId) const
{
    std::vector<long> liveOrder;
    for (long candidate : window.order)
    {
        auto record = std::find_if(records.begin(), records.end(), [candidate](const Record& found)
        {
            return found.processId == candidate;
        });
        if (candidate == processId || ShellView::IsHomeTab(candidate) || (record != records.end() && IsLive(*record)))
        {
            liveOrder.push_back(candidate);
        }
    }
    auto at = std::find(liveOrder.begin(), liveOrder.end(), processId);
    if (at == liveOrder.end() || liveOrder.size() < 2)
    {
        return 0;
    }
    // The tab to its right, or to its left when it was the last, as a
    // browser does.
    return (at + 1 != liveOrder.end()) ? *(at + 1) : *(at - 1);
}

void TabService::WatchGroup()
{
    window = ReadWindow();
    auto now = std::chrono::steady_clock::now();

    if (role == Role::Tab)
    {
        // No shell, no window: a tab left without one closes itself, in
        // order, once it is sure.
        Record shell;
        long shown = 0;
        bool isShellAlive = ReadShell(shell, shown) && IsLive(shell);
        if (isShellAlive)
        {
            isShellLost = false;
            usage.FromJson(shell.usage);
            return;
        }
        if (!isShellLost)
        {
            isShellLost = true;
            shellLostAt = now;
        }
        if (!isQuitting && std::chrono::duration<double>(now - shellLostAt).count() > kShellLostSeconds)
        {
            LogService::Log("[Tabs] The window's shell is gone; this tab closes.");
            isClosingWindow = true;
            QuitSelf();
        }
        return;
    }
    if (role != Role::Shell || isQuitting || isClosingWindow)
    {
        return;
    }
    // Every tab's record is the shell's to read each second; a tab reads
    // them when it is asked (list_tabs) or acts on them, so one that idles
    // behind the window reads two files a second and no more (D8).
    records = ReadRecords();

    // The tabs it started are tabs once they have written a record.
    startingTabs.erase(std::remove_if(startingTabs.begin(), startingTabs.end(),
                                      [this](long processId)
                                      {
                                          Record record;
                                          return ReadRecord(processId, record) || !IsProcessAlive(processId);
                                      }),
                       startingTabs.end());
    // A tab on Home opening a project is done once that tab's process is up,
    // or has ended (D10).
    for (auto opening = homeOpenings.begin(); opening != homeOpenings.end();)
    {
        Record record;
        bool isUp = ReadRecord(opening->second.process, record);
        if (isUp || !IsProcessAlive(opening->second.process))
        {
            if (!isUp)
            {
                ShowNotice("\"" + opening->second.title + "\" could not be opened: its tab ended as it started.");
            }
            opening = homeOpenings.erase(opening);
        }
        else
        {
            ++opening;
        }
    }
    leavingTabs.erase(std::remove_if(leavingTabs.begin(), leavingTabs.end(),
                                     [](long processId)
                                     {
                                         return !IsProcessAlive(processId);
                                     }),
                      leavingTabs.end());

    long firstLive = 0;
    int liveCount = 0;
    int homeCount = 0;
    for (long candidate : window.order)
    {
        auto record = std::find_if(records.begin(), records.end(), [candidate](const Record& found)
        {
            return found.processId == candidate;
        });
        bool isHome = ShellView::IsHomeTab(candidate);
        homeCount += isHome ? 1 : 0;
        if (isHome || (record != records.end() && IsLive(*record)))
        {
            liveCount++;
            firstLive = firstLive == 0 ? candidate : firstLive;
        }
    }
    hasHadTab = hasHadTab || liveCount > 0;

    // The last tab closed closes the window (D9). A tab that ended by itself
    // stays in the strip, and so keeps the window, as a tab on Home does.
    if (hasHadTab && records.empty() && startingTabs.empty() && homeCount == 0)
    {
        LogService::Log("[Tabs] The last tab closed; the window closes.");
        isClosingWindow = true;
        QuitSelf();
        return;
    }

    // The tab in front is gone: the first tab in order that is alive takes
    // its place (M5), and the window says which one went.
    auto front = std::find_if(records.begin(), records.end(), [this](const Record& record)
    {
        return record.processId == window.front;
    });
    bool isFrontAlive = IsHomeTabInOrder(window.front) || (front != records.end() && IsLive(*front));
    if (isFrontAlive || firstLive == 0)
    {
        return;
    }
    std::string ended = (front != records.end()) ? front->title : std::string();
    long endedProcess = window.front;
    ChangeWindow([endedProcess, firstLive](WindowRecord& changed)
    {
        if (changed.front == endedProcess)
        {
            changed.front = firstLive;
        }
    });
    if (!ended.empty())
    {
        notice = "The tab \"" + ended + "\" ended unexpectedly.";
        noticeUntil = now + std::chrono::seconds(8);
        LogService::Log("[Tabs] The tab in front (pid " + std::to_string(endedProcess) + ") ended; the next one takes "
                        "its place.");
    }
    TellOthersChanged();
}

void TabService::ShowNotice(const std::string& text)
{
    notice = text;
    noticeUntil = std::chrono::steady_clock::now() + std::chrono::seconds(6);
}

double TabService::NoticeSecondsLeft() const
{
    if (notice.empty())
    {
        return 0.0;
    }
    return std::max(0.0, std::chrono::duration<double>(noticeUntil - std::chrono::steady_clock::now()).count());
}

void TabService::RefreshStrip()
{
    stripReadAt = std::chrono::steady_clock::now();
    window = ReadWindow();
    records = ReadRecords();
    long long now = NowMilliseconds();
    std::vector<StripTab> tabs;
    std::vector<long> order = window.order;
    // Any tab with a record that the order lacks comes at the end, but for
    // one a tab on Home has taken the place of, which is ending (D10).
    for (const Record& record : records)
    {
        if (std::find(order.begin(), order.end(), record.processId) == order.end() &&
            std::find(leavingTabs.begin(), leavingTabs.end(), record.processId) == leavingTabs.end())
        {
            order.push_back(record.processId);
        }
    }
    for (long processId : order)
    {
        if (ShellView::IsHomeTab(processId))
        {
            // A tab on Home, the shell's: "Opening <title>..." while the
            // project it opens starts in its place.
            StripTab home;
            home.processId = processId;
            home.isHome = true;
            home.isFront = processId == window.front;
            auto opening = homeOpenings.find(processId);
            home.title = opening == homeOpenings.end() ? std::string("Home")
                                                       : "Opening " + opening->second.title + "\xE2\x80\xA6";
            tabs.push_back(home);
            continue;
        }
        auto record = std::find_if(records.begin(), records.end(), [processId](const Record& found)
        {
            return found.processId == processId;
        });
        if (record == records.end())
        {
            continue;
        }
        StripTab tab;
        tab.processId = processId;
        tab.isSelf = processId == ownProcessId;
        tab.title = tab.isSelf ? OwnTitle() : record->title;
        tab.project = record->project;
        tab.isFront = processId == window.front;
        tab.isEnded = !IsLive(*record);
        tab.isNotResponding = !tab.isEnded && !tab.isSelf &&
                              (now - record->heartbeat) > static_cast<long long>(kNotRespondingSeconds * 1000.0);
        nlohmann::json marks = tab.isSelf ? OwnMarks() : record->marks;
        tab.isBuilding = marks.value("building", false);
        tab.isBuildFailed = marks.value("buildFailed", false);
        tab.isPlaying = marks.value("playing", false);
        tab.agent = marks.value("agent", std::string());
        if (marks.contains("flow") && marks["flow"].is_object() && !tab.isEnded)
        {
            tab.flow = marks["flow"];
        }
        if (!tab.isEnded)
        {
            tab.usage = usage.Of(processId);
        }
        tabs.push_back(tab);
    }
    stripTabs = tabs;
    liveTabs.clear();
    for (const Record& record : records)
    {
        if (IsLive(record))
        {
            ShellView::Tab live;
            live.processId = record.processId;
            live.token = record.token;
            liveTabs.push_back(live);
        }
    }
}

void TabService::PublishEndpointDetails()
{
    nlohmann::json details = {
        {"project", {{"title", OwnTitle()}, {"directory", Contexts::Get<ProjectService>()->ActiveProjectDirectory()}}}};
    if (role == Role::Tab)
    {
        details["tab"] = {{"group", Constants::UserDataDir()},
                          {"front", window.front == ownProcessId},
                          {"channelPort", channelPort.load()}};
    }
    else if (role == Role::Shell)
    {
        // The window's shell: no project is ever open in it, and it draws
        // Home, "front" while a tab on Home is the one shown (D10).
        details["shell"] = {{"group", Constants::UserDataDir()},
                            {"channelPort", channelPort.load()},
                            {"front", IsHomeShown()}};
    }
    std::string text = details.dump();
    if (text != publishedDetails)
    {
        publishedDetails = text;
        Contexts::Get<AgentServer>()->SetEndpointDetails(text);
    }
}

// --- The open-project record (D6) ---

std::string TabService::OpenProjectRecordPath(const std::string& directory) const
{
    return (OpenProjectsDirectory() / (Fnv1aHex(PathKey(directory)) + ".json")).u8string();
}

void TabService::UpdateOpenProjectRecord()
{
    std::string directory = Contexts::Get<ProjectService>()->ActiveProjectDirectory();
    if (directory == openProjectDirectory)
    {
        return;
    }
    RemoveOpenProjectRecord();
    openProjectDirectory = directory;
    if (directory.empty())
    {
        return;
    }
    AgentServer* agentServer = Contexts::Get<AgentServer>();
    nlohmann::json json = {{"pid", ownProcessId},
                           {"startedAt", ownStartedAt},
                           {"directory", PathKey(directory)},
                           {"dataDirectory", Constants::UserDataDir()},
                           {"agentPort", agentServer->GetListenState() == AgentServer::ListenState::Listening
                                             ? agentServer->Port()
                                             : 0}};
    std::string error;
    SaveFiles::WriteAtomically(OpenProjectRecordPath(directory), json.dump(2) + "\n", 0, error);
}

void TabService::RemoveOpenProjectRecord()
{
    if (openProjectDirectory.empty())
    {
        return;
    }
    // Only this process's own: another may have taken the project since.
    std::string path = OpenProjectRecordPath(openProjectDirectory);
    std::string bytes;
    if (SaveFiles::Read(path, bytes))
    {
        nlohmann::json json = nlohmann::json::parse(bytes, nullptr, false);
        if (json.is_object() && json.value("pid", 0L) == ownProcessId)
        {
            std::error_code error;
            fs::remove(fs::u8path(path), error);
        }
    }
    openProjectDirectory.clear();
}

long TabService::ProjectOpenElsewhere(const std::string& directory, int& outAgentPort, bool& outIsInGroup) const
{
    outAgentPort = 0;
    outIsInGroup = false;
    std::string bytes;
    if (directory.empty() || !SaveFiles::Read(OpenProjectRecordPath(directory), bytes))
    {
        return 0;
    }
    nlohmann::json json = nlohmann::json::parse(bytes, nullptr, false);
    if (!json.is_object())
    {
        return 0;
    }
    long holder = json.value("pid", 0L);
    if (holder == 0 || holder == ownProcessId || !IsProcessAlive(holder))
    {
        return 0;
    }
    long long startedAt = TabWindow::ProcessStartMilliseconds(holder);
    long long recorded = json.value("startedAt", 0LL);
    if (startedAt != 0 && recorded != 0 && std::llabs(startedAt - recorded) >= 2000)
    {
        return 0;
    }
    outAgentPort = json.value("agentPort", 0);
    outIsInGroup = isEnabled && json.value("dataDirectory", std::string()) == Constants::UserDataDir();
    return holder;
}

// --- The actions ---

long TabService::NewTab(const std::string& projectAsGiven, bool isBackground, std::string& outError)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off).";
        return 0;
    }
    long after = role == Role::Shell ? ReadWindow().front : ownProcessId;
    if (projectAsGiven.empty())
    {
        // A tab on Home is the shell's (D10): a tab asks it for one.
        if (role == Role::Tab)
        {
            SendToShell("/new-tab", {{"background", isBackground}, {"after", ownProcessId}});
            return 0;
        }
        return AddHomeTab(after, 0, !isBackground);
    }
    return StartTab(projectAsGiven, isBackground, after, 0, outError);
}

long TabService::AddHomeTab(long after, long replacing, bool isFront)
{
    long home = nextHomeTab--;
    bool isReplacingProcess = replacing > 0;
    ChangeWindow([home, after, replacing, isFront](WindowRecord& changed)
    {
        auto replaced = replacing != 0 ? std::find(changed.order.begin(), changed.order.end(), replacing)
                                       : changed.order.end();
        if (replaced != changed.order.end())
        {
            *replaced = home;
            if (changed.front == replacing)
            {
                changed.front = home;
            }
        }
        else
        {
            auto parent = std::find(changed.order.begin(), changed.order.end(), after);
            changed.order.insert(parent == changed.order.end() ? changed.order.end() : parent + 1, home);
        }
        if (isFront || changed.front == 0)
        {
            changed.front = home;
        }
    });
    if (isReplacingProcess)
    {
        // Out of the strip at once, though its record lasts until it has
        // saved and ended.
        leavingTabs.push_back(replacing);
    }
    LogService::Log("[Tabs] A tab on Home (" + std::to_string(home) + ")" +
                    (isReplacingProcess ? " in the place of the tab (pid " + std::to_string(replacing) + "), which ends."
                                        : (isFront ? ", in front." : ", behind.")));
    RefreshStrip();
    ShowFrontHomeAtOnce();
    TellOthersChanged();
    return home;
}

bool TabService::IsHomeTabInOrder(long tabId) const
{
    return ShellView::IsHomeTab(tabId) && std::find(window.order.begin(), window.order.end(), tabId) != window.order.end();
}

void TabService::ShowFrontHomeAtOnce()
{
    // Home is the shell's own picture: shown the moment it is in front, so
    // the answer that put it there already finds it shown.
    if (role == Role::Shell && shellView && ShellView::IsHomeTab(window.front))
    {
        shellView->Sync(liveTabs, window.front);
        shellView->Advance(0, 0);
    }
}

long TabService::HomeTabShown() const
{
    if (role != Role::Shell || !shellView)
    {
        return 0;
    }
    long shown = shellView->ShownProcessId();
    return ShellView::IsHomeTab(shown) ? shown : 0;
}

std::string TabService::HomeOpeningTitle() const
{
    auto opening = homeOpenings.find(HomeTabShown());
    return opening == homeOpenings.end() ? std::string() : opening->second.title;
}

bool TabService::OpenFromHome(const std::string& projectAsGiven, const std::string& title, long& outProcess,
                              std::string& outError)
{
    outProcess = 0;
    long home = HomeTabShown();
    if (home == 0)
    {
        outError = "No tab on Home is shown: open_project opens a project from Home.";
        return false;
    }
    if (homeOpenings.find(home) != homeOpenings.end())
    {
        outError = "This tab on Home is opening " + homeOpenings[home].title + " already.";
        return false;
    }
    std::string project = projectAsGiven;
    if (!title.empty())
    {
        project = Contexts::Get<ProjectService>()->MakeProject(title);
        if (project.empty())
        {
            outError = "The new project's directory could not be made in " + Constants::ProjectsDir() + ".";
            return false;
        }
    }
    // A project another tab of the window has open is shown there instead
    // (D6), as Home's rows do.
    int holderPort = 0;
    bool isHolderInWindow = false;
    long holder = ProjectOpenElsewhere(project, holderPort, isHolderInWindow);
    if (holder != 0)
    {
        outError = "That project is open in another editor (pid " + std::to_string(holder) + ", agent port " +
                   std::to_string(holderPort) + ")" + (isHolderInWindow ? ", a tab of this window: select_tab shows it." : ".");
        return false;
    }
    long started = StartTab(project, window.front != home, home, home, outError);
    if (started == 0)
    {
        return false;
    }
    HomeOpening opening;
    opening.process = started;
    opening.title = title.empty() ? fs::u8path(project).filename().u8string() : title;
    // Its title as the project list has it.
    ProjectService* projectService = Contexts::Get<ProjectService>();
    {
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        for (const ProjectService::SavedProject& saved : projectService->savedProjects)
        {
            if (LocalDataService::SamePath(saved.directory, project) && !saved.title.empty())
            {
                opening.title = saved.title;
            }
        }
    }
    homeOpenings[home] = opening;
    outProcess = started;
    RefreshStrip();
    return true;
}

void TabService::OpenFromHomeCommand(const std::string& project, const std::string& title, CommandReply reply)
{
    long started = 0;
    std::string error;
    if (!OpenFromHome(project, title, started, error))
    {
        reply.Fail(error, ReadState());
        return;
    }
    PendingReply pending;
    pending.reply = reply;
    // A first build of a big project takes minutes, as open_project's own
    // answer in that tab waits for.
    pending.deadline = std::chrono::steady_clock::now() + std::chrono::minutes(15);
    pending.timeoutMessage = "The tab (pid " + std::to_string(started) + ") had not opened its project within 15 minutes.";
    pending.isDone = [this, started](CommandReply& waiting)
    {
        Record record;
        bool hasRecord = ReadRecord(started, record);
        if (!IsProcessAlive(started))
        {
            waiting.Fail("The tab (pid " + std::to_string(started) + ") ended before it had opened its project.");
            return true;
        }
        if (!hasRecord || !record.marks.contains("opened") || !record.marks["opened"].is_object())
        {
            return false;
        }
        const nlohmann::json& opened = record.marks["opened"];
        // The answer is the tab's own open_project's, and the tab is the one
        // to drive from here: an agent turns to its port (followAgentPort).
        nlohmann::json data = {{"pid", started},
                               {"agentPort", record.agentPort},
                               {"followAgentPort", record.agentPort},
                               {"project", opened.value("project", std::string())}};
        if (opened.value("trustPending", false))
        {
            data["trustPending"] = true;
        }
        std::string message = opened.value("message", std::string());
        std::string where = " (in its own tab, pid " + std::to_string(started) + ", agent port " +
                            std::to_string(record.agentPort) + ": attach it to drive the project)";
        if (opened.value("ok", false))
        {
            waiting.Succeed(message + where, data);
        }
        else
        {
            waiting.Fail(message + where, data);
        }
        return true;
    };
    pendingReplies.push_back(pending);
}

bool TabService::LeaveForHome(int& outShellAgentPort)
{
    outShellAgentPort = 0;
    if (role != Role::Tab)
    {
        return false;
    }
    Record shell;
    long shown = 0;
    if (ReadShell(shell, shown))
    {
        outShellAgentPort = shell.agentPort;
    }
    LogService::Log("[Tabs] Gone Home: this tab ends, and a tab on Home takes its place.");
    SendToShell("/home-in-place", {{"pid", ownProcessId}}, [this](int status, const std::string&)
    {
        // Ended only once its place is a tab on Home: a shell that did not
        // answer leaves it on Home in its own process.
        if (status == 200)
        {
            QuitSelf();
            return;
        }
        LogService::Log("[Tabs] The window's shell did not answer; this tab stays on Home.");
    });
    return true;
}

long TabService::StartTab(const std::string& projectAsGiven, bool isBackground, long after, long replacing,
                          std::string& outError)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off).";
        return 0;
    }
    // Absolute, since the tab runs in another working directory.
    std::string project = projectAsGiven;
    if (!project.empty())
    {
        std::error_code absoluteError;
        project = fs::absolute(fs::u8path(projectAsGiven), absoluteError).u8string();
        if (!fs::exists(fs::u8path(project) / "project.json", absoluteError))
        {
            outError = "No project is at " + projectAsGiven + ": a project is a directory holding project.json.";
            return 0;
        }
    }
    if (!project.empty() && LocalDataService::SamePath(project, Contexts::Get<ProjectService>()->ActiveProjectDirectory()))
    {
        outError = "That project is open in this tab already.";
        return 0;
    }
    if (!project.empty())
    {
        int agentPort = 0;
        bool isInGroup = false;
        long holder = ProjectOpenElsewhere(project, agentPort, isInGroup);
        if (holder != 0)
        {
            outError = "That project is open in another editor already (pid " + std::to_string(holder) +
                       ", agent port " + std::to_string(agentPort) + ")" +
                       (isInGroup ? ": select_tab shows it." : ".");
            return 0;
        }
    }
    Process::Command command;
    fs::path executable = ExecutablePath();
    command.arguments = {executable.u8string()};
    command.workingDirectory = executable.parent_path().u8string();
    // A tab of this group: its own window never shown, its agent server on
    // any port, what it is to open, the tab it comes after in the strip and
    // the tab on Home whose place it takes (D10).
    command.environmentOverrides = {{"GHOST_TAB_CHILD", "1"},
                                    {"GHOST_TAB_FRONT", isBackground ? "" : "1"},
                                    {"GHOST_TAB_OPEN", project},
                                    {"GHOST_TAB_AFTER", std::to_string(after)},
                                    {"GHOST_TAB_REPLACES", replacing != 0 ? std::to_string(replacing) : std::string()},
                                    {"GHOST_AGENT_PORT", "0"}};
    long started = Process::StartFree(command);
    if (started == 0)
    {
        outError = "The new tab could not be started: " + Process::LastStartFailure();
        return 0;
    }
    startingTabs.push_back(started);
    LogService::Log("[Tabs] Started a tab (pid " + std::to_string(started) + ")" +
                    (project.empty() ? std::string(" on Home") : " opening " + project) +
                    (isBackground ? ", behind." : ", in front."));
    return started;
}

bool TabService::SelectTab(long processId, std::string& outError)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off).";
        return false;
    }
    records = ReadRecords();
    window = ReadWindow();
    if (ShellView::IsHomeTab(processId))
    {
        // A tab on Home: the shell draws it the moment it is in front (D10).
        if (!IsHomeTabInOrder(processId))
        {
            outError = "No tab of this window has id " + std::to_string(processId) + ".";
            return false;
        }
        if (window.front != processId)
        {
            ChangeWindow([processId](WindowRecord& changed)
            {
                changed.front = processId;
            });
            RefreshStrip();
            ShowFrontHomeAtOnce();
            TellOthersChanged();
        }
        return true;
    }
    auto target = std::find_if(records.begin(), records.end(), [processId](const Record& record)
    {
        return record.processId == processId;
    });
    if (target == records.end())
    {
        outError = "No tab of this window has pid " + std::to_string(processId) + ".";
        return false;
    }
    if (!IsLive(*target))
    {
        // An ended tab opens its project again, in its place (M5).
        std::string project = target->project;
        std::error_code error;
        fs::remove(fs::u8path(RecordPath(processId)), error);
        ChangeWindow([processId](WindowRecord& changed)
        {
            changed.order.erase(std::remove(changed.order.begin(), changed.order.end(), processId), changed.order.end());
        });
        RefreshStrip();
        return NewTab(project, false, outError) != 0;
    }
    // The whole of a switch: the window's record names another tab, and the
    // shell draws that tab's picture once it has drawn one.
    if (window.front != processId)
    {
        ChangeWindow([processId](WindowRecord& changed)
        {
            changed.front = processId;
        });
        RefreshStrip();
        TellOthersChanged(processId);
    }
    return true;
}

bool TabService::CloseTab(long processId, bool isForced, std::string& outError)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off).";
        return false;
    }
    records = ReadRecords();
    window = ReadWindow();
    if (processId == 0)
    {
        // "This tab": the shell's is the one in front.
        processId = role == Role::Shell ? window.front : ownProcessId;
    }
    if (ShellView::IsHomeTab(processId))
    {
        // A tab on Home has no process: it leaves the strip, and its
        // neighbour comes in front if it was (D10). The last tab closed
        // closes the window, which the shell sees.
        if (!IsHomeTabInOrder(processId))
        {
            outError = "No tab of this window has id " + std::to_string(processId) + ".";
            return false;
        }
        bool wasFront = window.front == processId;
        long next = NextTabAfterClosing(processId);
        ChangeWindow([processId, next, wasFront](WindowRecord& changed)
        {
            changed.order.erase(std::remove(changed.order.begin(), changed.order.end(), processId), changed.order.end());
            if (wasFront)
            {
                changed.front = next;
            }
        });
        homeOpenings.erase(processId);
        RefreshStrip();
        ShowFrontHomeAtOnce();
        TellOthersChanged(next);
        if (role == Role::Shell)
        {
            WatchGroup();
        }
        return true;
    }
    auto target = std::find_if(records.begin(), records.end(), [processId](const Record& record)
    {
        return record.processId == processId;
    });
    if (target == records.end())
    {
        outError = "No tab of this window has pid " + std::to_string(processId) + ".";
        return false;
    }
    if (!IsLive(*target) || (isForced && processId != ownProcessId))
    {
        if (IsLive(*target))
        {
            ForceProcessToEnd(processId);
            LogService::Log("[Tabs] Ended the tab (pid " + std::to_string(processId) + ") outright.");
        }
        bool wasFront = window.front == processId;
        long next = NextTabAfterClosing(processId);
        std::error_code error;
        fs::remove(fs::u8path(RecordPath(processId)), error);
        ChangeWindow([processId](WindowRecord& changed)
        {
            changed.order.erase(std::remove(changed.order.begin(), changed.order.end(), processId), changed.order.end());
        });
        if (wasFront && next != 0)
        {
            SelectTab(next, outError);
        }
        RefreshStrip();
        TellOthersChanged();
        return true;
    }
    if (processId != ownProcessId)
    {
        Send(processId, "/close", nlohmann::json::object());
        return true;
    }
    // This tab: in front, it names its neighbour first, and ends at once. The
    // shell goes on drawing this tab's last picture until that one has drawn.
    long next = NextTabAfterClosing(ownProcessId);
    if (window.front == ownProcessId && next != 0)
    {
        SelectTab(next, outError);
    }
    QuitSelf();
    return true;
}

bool TabService::MoveTab(long processId, int index, std::string& outError)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off).";
        return false;
    }
    bool isFound = false;
    ChangeWindow([processId, index, &isFound](WindowRecord& changed)
    {
        auto at = std::find(changed.order.begin(), changed.order.end(), processId);
        if (at == changed.order.end())
        {
            return;
        }
        isFound = true;
        changed.order.erase(at);
        int clamped = std::clamp(index, 0, static_cast<int>(changed.order.size()));
        changed.order.insert(changed.order.begin() + clamped, processId);
    });
    if (!isFound)
    {
        outError = "No tab of this window has pid " + std::to_string(processId) + ".";
        return false;
    }
    RefreshStrip();
    TellOthersChanged();
    return true;
}

bool TabService::SendTabHome(long processId, std::string& outError)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off): go_home takes it Home.";
        return false;
    }
    records = ReadRecords();
    window = ReadWindow();
    if (processId == 0)
    {
        processId = role == Role::Shell ? window.front : ownProcessId;
    }
    if (ShellView::IsHomeTab(processId))
    {
        outError = "That tab is on Home already.";
        return false;
    }
    if (processId == ownProcessId && role == Role::Tab)
    {
        // go_home in this tab, which leaves its place to a tab on Home.
        CommandRegistry::Run run =
            Contexts::Get<CommandRegistry>()->Execute("go_home", nlohmann::json::object(), "send_tab_home");
        if (run.outcome != CommandRegistry::Run::Outcome::Ran || !run.reply.IsDone() || !run.reply.Succeeded())
        {
            outError = run.reply.Message().empty() ? std::string("This tab cannot go Home now.") : run.reply.Message();
            return false;
        }
        return true;
    }
    auto target = std::find_if(records.begin(), records.end(), [processId](const Record& record)
    {
        return record.processId == processId;
    });
    if (target == records.end() || !IsLive(*target))
    {
        outError = "No tab of this window that runs has pid " + std::to_string(processId) + ".";
        return false;
    }
    if (role != Role::Shell)
    {
        // The window's tabs on Home are the shell's to make.
        Send(processId, "/go-home", nlohmann::json::object());
        return true;
    }
    // Home is the shell's (D10): a tab on Home takes that tab's place at
    // once, and the tab saves its game and ends, as close_tab does.
    AddHomeTab(0, processId, false);
    Send(processId, "/close", nlohmann::json::object());
    return true;
}

bool TabService::ShowTabSettings(long processId, std::string& outError,
                                 std::function<void(bool isShown, const std::string& message)> onAnswer)
{
    if (!isEnabled)
    {
        outError = "This editor runs without tabs (GHOST_TABS=off): show_home_settings opens them.";
        return false;
    }
    records = ReadRecords();
    window = ReadWindow();
    if (processId == 0)
    {
        processId = role == Role::Shell ? window.front : ownProcessId;
    }
    if (ShellView::IsHomeTab(processId))
    {
        // A tab on Home is the shell's Home: its popup is the shell's (D10).
        if (role != Role::Shell)
        {
            outError = "A tab on Home is the shell's: ask the shell (work/tabs/shell.json's agentPort).";
            return false;
        }
        if (!IsHomeTabInOrder(processId))
        {
            outError = "No tab of this window has id " + std::to_string(processId) + ".";
            return false;
        }
        if (window.front != processId && !SelectTab(processId, outError))
        {
            return false;
        }
        Contexts::Get<UIService>()->GetEditorUI()->GetHomeScene().OpenSettings();
        onAnswer(true, "Home's settings popup is open.");
        return true;
    }
    if (processId == ownProcessId && role == Role::Tab)
    {
        CommandRegistry::Run run =
            Contexts::Get<CommandRegistry>()->Execute("show_home_settings", nlohmann::json::object(), "show_tab_settings");
        if (run.outcome != CommandRegistry::Run::Outcome::Ran || !run.reply.IsDone() || !run.reply.Succeeded())
        {
            outError = run.reply.Message().empty() ? std::string("This tab cannot show Home's settings now.")
                                                   : run.reply.Message();
            return false;
        }
        onAnswer(true, run.reply.Message());
        return true;
    }
    auto target = std::find_if(records.begin(), records.end(), [processId](const Record& record)
    {
        return record.processId == processId;
    });
    if (target == records.end() || !IsLive(*target))
    {
        outError = "No tab of this window that runs has pid " + std::to_string(processId) + ".";
        return false;
    }
    if (!target->project.empty())
    {
        outError = "That tab has a project open, and Home's settings are on Home: send_tab_home first.";
        return false;
    }
    Send(processId, "/show-settings", nlohmann::json::object(), [onAnswer](int status, const std::string& answer)
    {
        nlohmann::json body = nlohmann::json::parse(answer, nullptr, false);
        std::string message = body.is_object() ? body.value("message", std::string()) : std::string();
        if (status == 0)
        {
            message = "The tab did not answer.";
        }
        onAnswer(status == 200, message);
    });
    return true;
}

bool TabService::IsBusy(const Record& record) const
{
    return !BusyReason(record).empty();
}

std::string TabService::BusyReason(const Record& record) const
{
    nlohmann::json marks = record.processId == ownProcessId ? OwnMarks() : record.marks;
    if (marks.value("building", false))
    {
        return "building";
    }
    if (!marks.value("agent", std::string()).empty())
    {
        return "driven by " + marks.value("agent", std::string());
    }
    return std::string();
}

void TabService::CloseWindow(bool isForced)
{
    if (role == Role::Tab)
    {
        // The window is the shell's to close, and to ask about.
        SendToShell("/close-window", {{"force", isForced}});
        return;
    }
    records = ReadRecords();
    if (!isForced)
    {
        std::vector<std::string> busy;
        for (const Record& record : records)
        {
            if (IsLive(record) && IsBusy(record))
            {
                std::string title = record.processId == ownProcessId ? OwnTitle() : record.title;
                busy.push_back(title + " (" + BusyReason(record) + ")");
            }
        }
        if (!busy.empty())
        {
            closeQuestion = busy;
            return;
        }
    }
    closeQuestion.clear();
    isClosingWindow = true;
    for (const Record& record : records)
    {
        if (record.processId != ownProcessId && IsLive(record))
        {
            Send(record.processId, "/close", {{"window", true}});
        }
    }
    LogService::Log("[Tabs] Closing the window and every tab in it.");
    QuitSelf();
}

void TabService::AnswerCloseQuestion(bool isClosing)
{
    closeQuestion.clear();
    if (isClosing)
    {
        CloseWindow(true);
    }
}

// --- Commands ---

nlohmann::json TabService::ReadState()
{
    nlohmann::json tabs = nlohmann::json::array();
    if (isEnabled)
    {
        RefreshStrip();
    }
    // The tab whose picture the window shows, as the shell says it.
    Record shell;
    long shown = 0;
    if (role == Role::Shell)
    {
        shown = shellView->ShownProcessId();
    }
    else if (role == Role::Tab)
    {
        if (ReadShell(shell, shown))
        {
            usage.FromJson(shell.usage);
        }
    }
    // A tab on Home is answered for by the shell, on its agent port (D10).
    int shellAgentPort = 0;
    if (role == Role::Shell)
    {
        AgentServer* agentServer = Contexts::Get<AgentServer>();
        shellAgentPort = agentServer->GetListenState() == AgentServer::ListenState::Listening ? agentServer->Port() : 0;
    }
    else if (role == Role::Tab)
    {
        shellAgentPort = shell.agentPort;
    }
    for (const StripTab& tab : stripTabs)
    {
        Record record;
        if (tab.isHome)
        {
            record.agentPort = shellAgentPort;
        }
        else
        {
            ReadRecord(tab.processId, record);
        }
        tabs.push_back({{"pid", tab.processId},
                        {"home", tab.isHome},
                        {"title", tab.title},
                        {"project", tab.project},
                        {"self", tab.isSelf},
                        {"front", tab.isFront},
                        {"shown", tab.processId == shown},
                        {"ended", tab.isEnded},
                        {"notResponding", tab.isNotResponding},
                        {"agentPort", record.agentPort},
                        {"building", tab.isBuilding},
                        {"buildFailed", tab.isBuildFailed},
                        {"playing", tab.isPlaying},
                        {"agent", tab.agent},
                        {"usage", UsageState(tab.usage)},
                        {"flow", tab.flow}});
    }
    nlohmann::json state = {{"enabled", isEnabled},
                            {"role", role == Role::Shell ? "shell" : (role == Role::Tab ? "tab" : "alone")},
                            {"self", ownProcessId},
                            {"front", window.front},
                            {"shown", shown},
                            {"tabs", tabs},
                            {"usage", UsageState(usage.Total())},
                            {"idleHidden", IsIdleHidden()},
                            {"framesByPace", framesByPace}};
    if (role == Role::Shell)
    {
        state["framesShown"] = shellView->FramesShown();
        state["switches"] = shellView->Switches();
        // What the tab in front asks of the window: the cursor over its
        // picture (0 an arrow, 1 a hand, 2 an I-beam) and the cursor held.
        state["frontCursorShape"] = shellView->FrontCursorShape();
        state["frontWantsPointer"] = shellView->FrontWantsPointerCapture();
    }
    else if (role == Role::Tab)
    {
        state["shell"] = shell.processId;
        state["framesPublished"] = tabFrame.FramesPublished();
        state["frame"] = {tabFrame.FrameWidth(), tabFrame.FrameHeight()};
    }
    if (!closeQuestion.empty())
    {
        state["closeQuestion"] = closeQuestion;
    }
    return state;
}

void TabService::RegisterCommands()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    auto availability = [this]()
    {
        return isEnabled ? std::string() : std::string("This editor runs without tabs (GHOST_TABS=off).");
    };
    registry->AddStateSection("tabs", [this]()
    {
        return ReadState();
    });

    CommandSpec listTabs;
    listTabs.name = "list_tabs";
    listTabs.description = "List this window's tabs, as its tab strip shows them, in order: each one's pid, title, "
                           "project, whether it is this tab, the one in front, shown, ended or not responding, "
                           "its agent server's port (attach it to drive that tab), what it is busy with, and its "
                           "process's usage (cpuPercent of the whole machine, memoryBytes). The window's own usage "
                           "is all of its processes together. A tab "
                           "on Home (home true) is no process: its pid is below zero and its port the shell's, "
                           "which draws Home. Changes nothing.";
    listTabs.category = "editor";
    listTabs.readsOnly = true;
    registry->Register(listTabs, [this](const nlohmann::json&, CommandReply reply)
    {
        nlohmann::json state = ReadState();
        reply.Succeed(std::to_string(state["tabs"].size()) + " tab(s).", state);
    }, availability);

    CommandSpec newTab;
    newTab.name = "new_tab";
    newTab.description =
        "Open a new tab in this window, as the tab strip's + and Ctrl+T (Cmd+T on a Mac) do: a tab on Home, which "
        "is the shell's and no process (its id below zero; open_project on the shell opens a project in it), or a "
        "whole editor of its own opening `project` (a directory) or a new project titled `newProject`, shown in "
        "front unless `background` is true, which keeps it behind: an agent's way to a tab of its own in the user's "
        "window. A project's tab answers once it runs, with its pid and its agent server's port (attach it). A "
        "project open in another editor is refused, naming it.";
    newTab.category = "editor";
    newTab.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"project", {{"type", "string"}, {"description", "A project's directory to open in it; Home when left out."}}},
          {"newProject", {{"type", "string"}, {"description", "A new project to make with this title and open in it."}}},
          {"background", {{"type", "boolean"}, {"description", "Keep it behind the tab in front. Default false."}}}}}};
    registry->Register(newTab, [this](const nlohmann::json& args, CommandReply reply)
    {
        std::string error;
        std::string project = args.value("project", std::string());
        std::string newTitle = args.value("newProject", std::string());
        bool isBackground = args.value("background", false);
        if (!newTitle.empty())
        {
            project = Contexts::Get<ProjectService>()->MakeProject(newTitle);
            if (project.empty())
            {
                reply.Fail("The new project's directory could not be made in " + Constants::ProjectsDir() + ".", ReadState());
                return;
            }
        }
        if (project.empty() && role == Role::Tab)
        {
            // A tab on Home is the shell's to make.
            auto answered = std::make_shared<std::pair<int, std::string>>(-1, std::string());
            SendToShell("/new-tab", {{"background", isBackground}, {"after", ownProcessId}},
                        [answered](int status, const std::string& answer)
                        {
                            answered->first = status;
                            answered->second = answer;
                        });
            PendingReply pending;
            pending.reply = reply;
            pending.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            pending.timeoutMessage = "The window's shell did not answer.";
            pending.isDone = [this, answered](CommandReply& waiting)
            {
                if (answered->first < 0)
                {
                    return false;
                }
                nlohmann::json body = nlohmann::json::parse(answered->second, nullptr, false);
                long home = body.is_object() ? body.value("pid", 0L) : 0L;
                if (answered->first != 200 || home == 0)
                {
                    waiting.Fail("The window's shell made no tab on Home.", ReadState());
                    return true;
                }
                waiting.Succeed("A tab on Home (" + std::to_string(home) + "), the shell's.", {{"pid", home}, {"home", true}});
                return true;
            };
            pendingReplies.push_back(pending);
            return;
        }
        long started = NewTab(project, isBackground, error);
        if (started == 0)
        {
            reply.Fail(error, ReadState());
            return;
        }
        if (ShellView::IsHomeTab(started))
        {
            reply.Succeed("A tab on Home (" + std::to_string(started) + "): the shell's, drawn by it; open_project "
                          "here opens a project in it while it is in front.",
                          {{"pid", started}, {"home", true}});
            return;
        }
        PendingReply pending;
        pending.reply = reply;
        pending.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        pending.timeoutMessage = "The tab (pid " + std::to_string(started) + ") did not come up within 30 s.";
        pending.isDone = [this, started](CommandReply& waiting)
        {
            Record record;
            if (!ReadRecord(started, record) || record.channelPort == 0 || record.agentPort == 0)
            {
                if (!IsProcessAlive(started))
                {
                    waiting.Fail("The tab (pid " + std::to_string(started) + ") ended as it started.");
                    return true;
                }
                return false;
            }
            waiting.Succeed("A tab runs (pid " + std::to_string(started) + ", agent port " +
                                std::to_string(record.agentPort) + ").",
                            {{"pid", started}, {"agentPort", record.agentPort}});
            return true;
        };
        pendingReplies.push_back(pending);
    }, availability);

    CommandSpec selectTab;
    selectTab.name = "select_tab";
    selectTab.description =
        "Show a tab of this window, as a click on it in the tab strip does: by `pid`, by `index` in the strip (0 "
        "first, -1 last; Ctrl+1 to Ctrl+9), or by `offset` from the tab in front (1 next, -1 before; Ctrl+Tab and "
        "Ctrl+Shift+Tab). The tab is shown where the window stands and the one in front then hides. An ended tab "
        "opens its project again in its place. Answers once it is in front.";
    selectTab.category = "editor";
    selectTab.inputSchema = {{"type", "object"},
                             {"properties",
                              {{"pid", {{"type", "integer"}}},
                               {"index", {{"type", "integer"}}},
                               {"offset", {{"type", "integer"}}}}}};
    registry->Register(selectTab, [this](const nlohmann::json& args, CommandReply reply)
    {
        RefreshStrip();
        long target = 0;
        if (args.contains("pid"))
        {
            target = args["pid"].get<long>();
        }
        else if (!stripTabs.empty())
        {
            int count = static_cast<int>(stripTabs.size());
            int index = 0;
            if (args.contains("index"))
            {
                index = args["index"].get<int>();
                index = index < 0 ? count + index : index;
            }
            else
            {
                int frontIndex = 0;
                for (int at = 0; at < count; at++)
                {
                    if (stripTabs[at].isFront)
                    {
                        frontIndex = at;
                    }
                }
                index = ((frontIndex + args.value("offset", 1)) % count + count) % count;
            }
            if (index < 0 || index >= count)
            {
                reply.Fail("This window has " + std::to_string(count) + " tab(s).", ReadState());
                return;
            }
            target = stripTabs[index].processId;
        }
        std::string error;
        bool wasEnded = false;
        for (const StripTab& tab : stripTabs)
        {
            wasEnded = wasEnded || (tab.processId == target && tab.isEnded);
        }
        if (!SelectTab(target, error))
        {
            reply.Fail(error, ReadState());
            return;
        }
        if (wasEnded)
        {
            reply.Succeed("The ended tab's project opens again in a new tab.", ReadState());
            return;
        }
        PendingReply pending;
        pending.reply = reply;
        pending.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        pending.timeoutMessage = "The tab (pid " + std::to_string(target) + ") is the one in front, and the "
                                 "window had not drawn its picture within 3 s.";
        pending.isDone = [this, target](CommandReply& waiting)
        {
            // In front once the window shows it, which the shell says.
            long shown = 0;
            if (role == Role::Shell)
            {
                shown = shellView->ShownProcessId();
            }
            else
            {
                Record shell;
                ReadShell(shell, shown);
            }
            if (shown != target)
            {
                return false;
            }
            waiting.Succeed("The tab (pid " + std::to_string(target) + ") is in front.", ReadState());
            return true;
        };
        pendingReplies.push_back(pending);
    }, availability);

    CommandSpec closeTab;
    closeTab.name = "close_tab";
    closeTab.description =
        "Close a tab, as its × in the tab strip and Ctrl+W (Cmd+W) do: this one when `pid` is left out. Its game is "
        "saved and unloaded as leaving a project does; a tab in front hands the window to its neighbour first; an "
        "ended tab leaves the strip. `force` ends a tab that does not answer outright (End tab). The last tab "
        "closed closes the window. Answers once that process has ended.";
    closeTab.category = "editor";
    closeTab.inputSchema = {{"type", "object"},
                            {"properties", {{"pid", {{"type", "integer"}}}, {"force", {{"type", "boolean"}}}}}};
    registry->Register(closeTab, [this](const nlohmann::json& args, CommandReply reply)
    {
        long target = args.value("pid", 0L);
        if (target == 0)
        {
            // This tab; asked of the shell, the tab in front.
            target = role == Role::Shell ? ReadWindow().front : ownProcessId;
        }
        std::string error;
        if (!CloseTab(target, args.value("force", false), error))
        {
            reply.Fail(error, ReadState());
            return;
        }
        if (target == ownProcessId)
        {
            reply.Succeed("This tab closes.");
            return;
        }
        PendingReply pending;
        pending.reply = reply;
        pending.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        pending.timeoutMessage = "The tab (pid " + std::to_string(target) + ") has not ended within 20 s; force "
                                 "ends it.";
        pending.isDone = [this, target](CommandReply& waiting)
        {
            if (IsProcessAlive(target))
            {
                return false;
            }
            waiting.Succeed("The tab (pid " + std::to_string(target) + ") has closed.", ReadState());
            return true;
        };
        pendingReplies.push_back(pending);
    }, availability);

    CommandSpec sendTabHome;
    sendTabHome.name = "send_tab_home";
    sendTabHome.description =
        "Take a tab back to Home, as the Home button at the tab strip's left end does: the tab in front when `pid` "
        "is left out and the shell is asked, this tab when a tab is asked. A tab on Home takes its place at once "
        "(the shell's, no process), and the tab's process ends as close_tab ends it: a run stopped, the game saved "
        "and unloaded, a build of it given up. A tab on Home already is refused. Answers once that process has "
        "ended.";
    sendTabHome.category = "editor";
    sendTabHome.inputSchema = {{"type", "object"}, {"properties", {{"pid", {{"type", "integer"}}}}}};
    registry->Register(sendTabHome, [this](const nlohmann::json& args, CommandReply reply)
    {
        long target = args.value("pid", 0L);
        if (target == 0)
        {
            target = role == Role::Shell ? ReadWindow().front : ownProcessId;
        }
        std::string error;
        if (!SendTabHome(target, error))
        {
            reply.Fail(error, ReadState());
            return;
        }
        if (target == ownProcessId)
        {
            reply.Succeed("Home.", ReadState());
            return;
        }
        PendingReply pending;
        pending.reply = reply;
        pending.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        pending.timeoutMessage = "The tab (pid " + std::to_string(target) + ") has not ended within 10 s.";
        pending.isDone = [this, target](CommandReply& waiting)
        {
            // Home is the tab on Home that took its place; done once the
            // process has saved and ended.
            if (IsProcessAlive(target))
            {
                return false;
            }
            waiting.Succeed("The tab (pid " + std::to_string(target) + ") has ended, and a tab on Home is in its place.",
                            ReadState());
            return true;
        };
        pendingReplies.push_back(pending);
    }, availability);

    CommandSpec showTabSettings;
    showTabSettings.name = "show_tab_settings";
    showTabSettings.description =
        "Open Home's settings popup in a tab, as the Settings button at the tab strip's right end does: the tab in "
        "front when `pid` is left out and the shell is asked, this tab when a tab is asked. It is show_home_settings "
        "run in that tab, so a tab with a project open is refused: the popup is Home's (send_tab_home first). "
        "Answers once that tab has opened it.";
    showTabSettings.category = "editor";
    showTabSettings.inputSchema = {{"type", "object"}, {"properties", {{"pid", {{"type", "integer"}}}}}};
    registry->Register(showTabSettings, [this](const nlohmann::json& args, CommandReply reply)
    {
        long target = args.value("pid", 0L);
        if (target == 0)
        {
            target = role == Role::Shell ? ReadWindow().front : ownProcessId;
        }
        std::string error;
        bool isAsked = ShowTabSettings(target, error, [this, reply, target](bool isShown, const std::string& message) mutable
        {
            if (isShown)
            {
                reply.Succeed("Home's settings popup is open in the tab (pid " + std::to_string(target) + ").", ReadState());
                return;
            }
            reply.Fail(message.empty() ? std::string("The tab could not show Home's settings.") : message, ReadState());
        });
        if (!isAsked)
        {
            reply.Fail(error, ReadState());
        }
    }, availability);

    CommandSpec moveTab;
    moveTab.name = "move_tab";
    moveTab.description = "Move a tab to `index` in the strip (0 first), as dragging it does: this one when `pid` "
                          "is left out.";
    moveTab.category = "editor";
    moveTab.inputSchema = {{"type", "object"},
                           {"properties", {{"pid", {{"type", "integer"}}}, {"index", {{"type", "integer"}}}}},
                           {"required", {"index"}}};
    registry->Register(moveTab, [this](const nlohmann::json& args, CommandReply reply)
    {
        long target = args.value("pid", 0L);
        if (target == 0)
        {
            target = role == Role::Shell ? ReadWindow().front : ownProcessId;
        }
        std::string error;
        if (!MoveTab(target, args["index"].get<int>(), error))
        {
            reply.Fail(error, ReadState());
            return;
        }
        reply.Succeed("Moved.", ReadState());
    }, availability);

    CommandSpec closeWindow;
    closeWindow.name = "close_window";
    closeWindow.description =
        "Close the window and every tab in it, as its close button does: each tab's game is saved as leaving a "
        "project does. While a tab is busy (a build, an agent driving it) the window asks "
        "first, naming them, unless `force` is true; the answer then says so and get_state's tabs.closeQuestion "
        "has the names.";
    closeWindow.category = "editor";
    closeWindow.inputSchema = {{"type", "object"}, {"properties", {{"force", {{"type", "boolean"}}}}}};
    registry->Register(closeWindow, [this](const nlohmann::json& args, CommandReply reply)
    {
        if (role == Role::Tab)
        {
            // The shell's to do and to ask about: its answer is this one's.
            auto answered = std::make_shared<std::pair<int, std::string>>(-1, std::string());
            SendToShell("/close-window", {{"force", args.value("force", false)}},
                        [answered](int status, const std::string& answer)
                        {
                            answered->first = status;
                            answered->second = answer;
                        });
            PendingReply pending;
            pending.reply = reply;
            pending.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            pending.timeoutMessage = "The window's shell did not answer.";
            pending.isDone = [answered](CommandReply& waiting)
            {
                if (answered->first < 0)
                {
                    return false;
                }
                nlohmann::json body = nlohmann::json::parse(answered->second, nullptr, false);
                if (answered->first != 200 || !body.is_object())
                {
                    waiting.Fail("The window's shell did not answer.");
                    return true;
                }
                if (body.contains("asked") && !body["asked"].empty())
                {
                    waiting.Fail("Asked first: these tabs are busy.", {{"closeQuestion", body["asked"]}});
                    return true;
                }
                waiting.Succeed("The window closes.");
                return true;
            };
            pendingReplies.push_back(pending);
            return;
        }
        CloseWindow(args.value("force", false));
        if (!closeQuestion.empty())
        {
            reply.Fail("Asked first: these tabs are busy.", {{"closeQuestion", closeQuestion}});
            return;
        }
        reply.Succeed("The window closes.");
    });
}
