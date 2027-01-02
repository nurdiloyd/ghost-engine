#pragma once

#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Editor/Tabs/ProcessUsage.h"
#include "Contexts/Editor/Tabs/ShellView.h"
#include "Contexts/Editor/Tabs/TabFrame.h"
#include "Contexts/Editor/Tabs/TabWindow.h"
#include "Contexts/IAppContextUnit.h"
#include "Contexts/Services/CommandRegistry.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace httplib
{
    class Server;
}

// THE EDITOR'S TABS (.claude/plans/editor-tabs.md, and for the window
// editor-tabs-shell.md). A tab is a whole editor process (D1); the user sees
// one window (D2), and a tab behind it works in full (D3). The window is the
// SHELL's, the first process of a group, which opens no project: it draws the
// tab strip and, under it, the picture of the tab in front, which that tab's
// process drew into textures the two share (ShellView, TabFrame). A tab's own
// window is never shown, and switching tabs is the shell drawing another
// tab's texture: no window is shown or hidden by it. A group is the editors
// of one data folder (D5).
//
// What the processes share is files in work/tabs/: one record a tab,
// "<pid>.json" (its title, project, channel, what it is busy with, a
// heartbeat), the shell's, "shell.json" (its channel, and the tab whose
// picture it shows), and "window.json" (the tab in front and the tabs'
// order), the last changed under the folder's lock (work/tabs/window.lock)
// by whoever changes it, a tab or the shell. What one asks of another goes
// over the tab channel (D7): a loopback HTTP server of each one's own, in
// every build, each request carrying the token its record holds. A tab takes
// /close and /changed, the shell /changed, /new-tab (a second launch's
// hand-off) and /close-window. What passes every frame, the window's size,
// the pointer, the keys and the frames, goes through memory the two map
// (TabLink), never the channel.
//
// A project is open in one editor at a time (D6), as a record kept beside
// the agents' endpoint files: open-projects/<hash of its path>.json, believed
// while its process lives.
//
// A TAB ON HOME IS NO PROCESS (editor-tabs-shell.md D10): it is the shell's,
// an id below zero in window.json's order, and its picture is the shell's
// own Home, drawn under the strip. Opening or making a project there starts
// that tab's process in its place, which opens it; going Home from a project
// ends the tab's process and puts a tab on Home in its place. The port a
// launch is given is the shell's, which answers for Home.
//
// Main thread, but for the channel's server thread, which only queues what it
// is asked and waits for the main thread's answer, and the worker that sends
// this process's own requests to the others, which touches nothing of the
// editor's and hands its results back through a queue.
class TabService : public IAppContextUnit
{
public:
    // Out of line: the channel's server is a type this header only names.
    TabService();
    ~TabService() override;

    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // Before the contexts are made, from main(). A launch that finds its data
    // folder's shell running asks it for a new tab and answers true: main()
    // then ends at once (D9). PrepareWindow settles what this process is: a
    // tab (GHOST_TAB_CHILD), whose window is never shown; alone
    // (GHOST_TABS=off); or the shell, whose agent server takes the port the
    // launch was given, since Home is the shell's (D10).
    static bool HandOffToRunningGroup();
    static void PrepareWindow();

    // Whether this process is part of a window with tabs, its shell or one of
    // its tabs: false only when it was started with GHOST_TABS=off, which
    // keeps an editor that shares a data folder to itself
    // (shared-folder-test.py).
    bool IsEnabled() const { return isEnabled; }
    // The shell owns the window and draws the strip; a tab draws what is
    // under it.
    bool IsShell() const { return role == Role::Shell; }
    bool IsTab() const { return role == Role::Tab; }
    // The shell's hold on its tabs' pictures and input: null but in the shell.
    ShellView* Shell() { return shellView.get(); }
    // A tab's: the cursor its frame asked for, shown by the shell over its
    // picture (0 an arrow, 1 a hand, 2 an I-beam).
    void TellCursorShape(int shape);

    // THE FOLDER PICKER, wherever the window is (editor-tabs-shell.md D7):
    // LocalDataService's own, but in a tab, whose window is not the one the
    // user sees. There it is the shell that shows it, over its window, asked
    // through the channel, and the answer comes back the same way. Called as
    // LocalDataService's are, and with their answers.
    bool BeginChoosingFolder(const std::string& prompt, std::string& outReason,
                             LocalDataService::Choosing choosing = LocalDataService::Choosing::Folder);
    bool IsChoosingFolder() const;
    LocalDataService::FolderChoice TakeFolderChoice(std::string& outFolder);
    void StopChoosingFolder();

    // The open project was given another title: its tab is named so at once,
    // and Home, which the shell draws from its own list, lists it so.
    void TellProjectRenamed();

    // What the tab strip draws, in order (EditorUI::DrawTabStrip).
    struct StripTab
    {
        // A tab on Home's id is below zero: no process (D10).
        long processId = 0;
        bool isHome = false;
        std::string title;
        std::string project;
        bool isSelf = false;
        bool isFront = false;
        // Its process has ended: the tab stays, marked, until it is closed or
        // clicked, which opens its project again (M5).
        bool isEnded = false;
        // Its heartbeat stopped for kNotRespondingSeconds while it runs.
        bool isNotResponding = false;
        bool isBuilding = false;
        bool isBuildFailed = false;
        bool isPlaying = false;
        // An agent drives it, and which chat, when it said.
        std::string agent;
        // Its project's map summed up (project-flow.md M3 b): "ring" (failed,
        // waiting or ""), "summary", "waiting", "failed"; empty on Home.
        nlohmann::json flow = nlohmann::json::object();
        // What its process takes of the machine; unknown for a tab on Home,
        // which is the shell's process, and for an ended one.
        ProcessUsage::Usage usage;
    };
    const std::vector<StripTab>& StripTabs() const { return stripTabs; }

    // What this whole window takes of the machine, the shell's process and
    // every tab's together (ProcessUsage): measured by the shell once a
    // second, and read from its record by a tab. This editor's own alone when
    // it has no tabs.
    ProcessUsage::Usage WindowUsage() const { return usage.Total(); }

    // THE MAP ELSEWHERE (project-flow.md M3 b). The project scene tells, each
    // frame it works its map out, what that map sums up to, for this tab's
    // record: its strip's dot and Home's rows read it there. Kept only while
    // that project is the one open.
    void TellFlow(const std::string& projectDirectory, const nlohmann::json& mark);
    // The map's sum of the project in that directory as a live tab of this
    // window last wrote it, with that tab's "pid"; an empty object when no
    // tab has it open. The records are read at most twice a second.
    nlohmann::json FlowOfProject(const std::string& directory);

    // The actions, each what its command and its button or key call.
    // A new tab on Home, or opening `project`; shown in front unless
    // `isBackground`. Answers its id: a tab on Home's, below zero, or the
    // process opening the project; 0 with `outError` when it could not be
    // made. A tab asks the shell for a tab on Home, and answers 0 with no
    // error: the shell makes it.
    long NewTab(const std::string& project, bool isBackground, std::string& outError);

    // THE SHELL'S HOME (D10). The tab on Home whose picture the window shows,
    // 0 when it shows a tab's own picture: the shell then draws Home.
    long HomeTabShown() const;
    bool IsHomeShown() const { return HomeTabShown() != 0; }
    // Opens a project in the tab on Home the window shows, as a row of Home
    // does: that tab's process is started in its place, opening it. `title`
    // makes a new project first (Home's New Project) and `project` is then
    // left empty. False with why; true and the process's id once started.
    bool OpenFromHome(const std::string& project, const std::string& title, long& outProcess, std::string& outError);
    // The project the tab on Home the window shows is opening, by its title,
    // until that tab's process is up; "" when it opens none.
    std::string HomeOpeningTitle() const;
    // open_project and new_project asked of the shell: the project opened
    // in the tab on Home in front, answered once that tab's process has
    // opened it (its record's "opened" mark), with its pid and agent port,
    // and trustPending when its code waits on trust there.
    void OpenFromHomeCommand(const std::string& project, const std::string& title, CommandReply reply);
    // A tab's go_home: this tab's process ends, and a tab on Home takes its
    // place (asked of the shell). The shell's agent port, to which an agent
    // that drove this tab turns, or 0 when there is no shell to ask; false
    // in an editor with no tabs, where go_home stays in the process.
    bool LeaveForHome(int& outShellAgentPort);
    // Shows that tab in this window: the handover, or a tab on Home, which
    // the shell draws at once. False with why.
    bool SelectTab(long processId, std::string& outError);
    // Ends that tab (this one when 0): a front tab hands the window over
    // first, an ended one leaves the strip, and `isForced` ends a process
    // that does not answer.
    bool CloseTab(long processId, bool isForced, std::string& outError);
    bool MoveTab(long processId, int index, std::string& outError);
    // Takes that tab back to Home: its process ends and a tab on Home takes
    // its place (D10). The tab in front when 0 is asked of the shell, this
    // one when asked of a tab. The strip's Home button. False with why, a tab
    // on Home already among them.
    bool SendTabHome(long processId, std::string& outError);
    // Opens Home's settings popup in that tab, as show_home_settings does in
    // it: the tab in front when 0 is asked of the shell, this one when asked
    // of a tab. The strip's Settings button. `onAnswer` hears, on the main
    // thread, once that tab has answered: shown, or not, with what it said.
    // False at once, with why, when there is nobody to ask: a tab with a
    // project open among them, since the popup is Home's.
    bool ShowTabSettings(long processId, std::string& outError,
                         std::function<void(bool isShown, const std::string& message)> onAnswer);
    // The window's close: every tab ends. A tab busy with something (a turn,
    // a build, an agent, a run) asks first unless `isForced` (Q3).
    void CloseWindow(bool isForced);
    // The question CloseWindow asks: the busy tabs' names, empty while none
    // is asked. Answered by ConfirmCloseWindow.
    const std::vector<std::string>& CloseQuestion() const { return closeQuestion; }
    void AnswerCloseQuestion(bool isClosing);
    // A notice for the front tab to show for a while: a tab that ended.
    const std::string& Notice() const { return notice; }
    void ShowNotice(const std::string& text);
    double NoticeSecondsLeft() const;

    // A project open in another editor (D6): its process, the port its agent
    // server listens on, and whether that editor is a tab of this group. 0
    // when it is open in none but this one.
    long ProjectOpenElsewhere(const std::string& directory, int& outAgentPort, bool& outIsInGroup) const;

    // Whether something works in this editor that is drawn as it goes, so
    // its main loop draws every frame whatever the user does
    // (editor-performance.md M4 (2)): its first seconds, an agent at work
    // (a change of its in the last few seconds, a read in the last moment,
    // or the lock), a run that is stepped (a held one stands still), a
    // build, an export, a recording, a mesh or a texture still loading, a
    // command waiting on a later frame, a reply or a request of the tabs'.
    bool IsWorking() const;
    // Why, in a word, or null when nothing works. A run is said only when
    // nothing else works.
    const char* WorkingReason() const;
    // Whether no one can see this frame and nothing in it asks for the
    // game's picture: a tab behind another or a window minimised, with
    // nothing at work but a run. The run is stepped
    // all the same; its picture is left out (EditorUIProjectScene::DrawGamePanel).
    bool IsUnseen() const;
    // Why each frame came when it did (ApplicationContextController's pace),
    // counted since the start: get_state's tabs.framesByPace.
    void NotePace(const char* reason);
    // A tab that is not the one the window shows, nor about to be.
    bool IsBehind() const;
    // Whether the main loop may sleep long: this tab is behind and nothing
    // works in it (D8). It then waits for events up to a moment, woken at
    // once by a request to the agent server or the channel.
    bool IsIdleHidden() const;

private:
    // Whether an agent holds this editor's lock or asked it something a
    // moment ago: who it is, is in its marks (OwnMarks).
    bool IsAgentAtTab() const;
    // WorkingReason but for a run.
    const char* WorkBesideTheRun() const;

    struct Record
    {
        long processId = 0;
        long long startedAt = 0;
        int channelPort = 0;
        std::string token;
        int agentPort = 0;
        std::string title;
        std::string project;
        long long heartbeat = 0;
        bool isShown = false;
        nlohmann::json marks;
        // The shell's record alone: what it measured (ProcessUsage::ToJson).
        nlohmann::json usage;
    };
    struct WindowRecord
    {
        long front = 0;
        std::vector<long> order;
    };
    // A request the channel's server thread hands the main thread, and the
    // answer it waits for.
    struct ChannelRequest
    {
        std::string path;
        nlohmann::json body;
        std::mutex mutex;
        std::condition_variable done;
        bool isAnswered = false;
        int status = 200;
        std::string answer;
        void Answer(int answerStatus, const std::string& text);
    };
    // A command that answers later: when `isDone` says so, or with
    // `timeoutMessage` when the deadline passes.
    struct PendingReply
    {
        CommandReply reply;
        std::function<bool(CommandReply&)> isDone;
        std::chrono::steady_clock::time_point deadline;
        std::string timeoutMessage;
    };

    enum class Role
    {
        Alone,
        Shell,
        Tab
    };

    void RegisterCommands();
    nlohmann::json ReadState();

    // Files.
    std::string TabsDirectory() const;
    std::string RecordPath(long processId) const;
    std::string WindowPath() const;
    bool ReadRecord(long processId, Record& outRecord) const;
    std::vector<Record> ReadRecords() const;
    // The shell's own record, shell.json: its channel, and the tab whose
    // picture it shows (`outShown`). False when none is there to read.
    std::string ShellPath() const;
    bool ReadShell(Record& outRecord, long& outShown) const;
    // The shell's, and an editor's without tabs: what the window's processes
    // take, measured again once a second (WindowUsage).
    void MeasureUsage();
    void WriteShellRecord();
    WindowRecord ReadWindow() const;
    void WriteWindow(const WindowRecord& window) const;
    // Reads window.json, lets `change` alter it, and writes it back, under the
    // group's lock.
    void ChangeWindow(const std::function<void(WindowRecord&)>& change);
    void WriteOwnRecord();
    bool IsLive(const Record& record) const;

    // The channel.
    void StartChannel();
    void ServeChannelRequests();
    void HandleChannelRequest(const std::shared_ptr<ChannelRequest>& request);
    // Sends to another tab, on the worker; `onAnswer` is run on the main
    // thread with the status (0 when nothing answered) and the body.
    void Send(long processId, const std::string& path, const nlohmann::json& body,
              std::function<void(int status, const std::string& answer)> onAnswer = nullptr, int timeoutMilliseconds = 2000);
    void SendTo(const Record& target, const std::string& path, const nlohmann::json& body,
                std::function<void(int status, const std::string& answer)> onAnswer, int timeoutMilliseconds);
    void SendToShell(const std::string& path, const nlohmann::json& body,
                     std::function<void(int status, const std::string& answer)> onAnswer = nullptr,
                     int timeoutMilliseconds = 2000);
    void RunWorker();
    // Every other process of the group told to read the records again, the
    // one named first: the tab a switch is waiting on.
    void TellOthersChanged(long first = 0);

    // The window.
    // A tab's: what follows from being the tab in front, or behind it.
    void FollowFront();
    // The shell's: its tabs' links and pictures kept to the records.
    void SyncShell();
    // Starts a tab's process: NewTab's and OpenFromHome's. It comes after
    // the tab `after` in the strip, and takes `replacing`'s place, a tab on
    // Home, when that is still there (D10).
    long StartTab(const std::string& project, bool isBackground, long after, long replacing, std::string& outError);
    // The shell's: a tab on Home after `after` (at the end when it is not
    // there), or in `replacing`'s place when that is in the strip; in front
    // when `isFront`, or when it replaces the tab in front. Its id.
    long AddHomeTab(long after, long replacing, bool isFront);
    // Whether that id is a tab on Home in the window's order as last read.
    bool IsHomeTabInOrder(long tabId) const;
    // The shell's: a tab on Home put in front is shown at once.
    void ShowFrontHomeAtOnce();
    void RefreshStrip();
    void WatchGroup();
    void UpdateOpenProjectRecord();
    void RemoveOpenProjectRecord();
    std::string OpenProjectRecordPath(const std::string& directory) const;
    void PublishEndpointDetails();
    nlohmann::json OwnMarks() const;
    std::string OwnTitle() const;
    long NextTabAfterClosing(long processId) const;
    bool IsBusy(const Record& record) const;
    std::string BusyReason(const Record& record) const;
    void QuitSelf();

    bool isEnabled = false;
    Role role = Role::Alone;
    // A tab's frame and its link to the shell; alone, the frame's detour by
    // itself (GHOST_OFFSCREEN_FRAME).
    TabFrame tabFrame;
    bool isFrameInUse = false;
    std::unique_ptr<ShellView> shellView;
    // The shell's: the tabs alive as the strip last read them, the tabs it
    // started that have not written a record yet, whether it has had a tab
    // at all (the last one closed closes the window), and what its record
    // last said it shows.
    std::vector<ShellView::Tab> liveTabs;
    std::vector<long> startingTabs;
    bool hasHadTab = false;
    long shownWritten = -1;
    // The folder picker: a tab's, asked of the shell and not answered yet,
    // and the answer once it is; the shell's, the tab that asked.
    bool isChoosingInShell = false;
    LocalDataService::FolderChoice shellFolderChoice = LocalDataService::FolderChoice::None;
    std::string shellFolder;
    long folderAsker = 0;
    // The shell's: when it last looked whether the tab in front still runs.
    std::chrono::steady_clock::time_point frontLookedAt;
    // The shell's: the next tab on Home's id, counted down from -1, and the
    // tabs on Home opening a project, each with the process started for it
    // and the project's title, until that process is up.
    long nextHomeTab = -1;
    struct HomeOpening
    {
        long process = 0;
        std::string title;
    };
    std::map<long, HomeOpening> homeOpenings;
    // The shell's: tabs a tab on Home has taken the place of, out of the
    // strip while they save and end.
    std::vector<long> leavingTabs;
    // A tab's: the open request it was started with (GHOST_TAB_OPEN), until
    // it has answered, and what it answered, for its record (the shell's
    // open_project waits on it).
    bool isOpenRequestWaiting = false;
    CommandReply openRequestReply;
    nlohmann::json openedMark;
    // A tab's: when it first found no shell alive.
    bool isShellLost = false;
    std::chrono::steady_clock::time_point shellLostAt;
    bool isQuitting = false;
    bool isClosingWindow = false;
    long ownProcessId = 0;
    long long ownStartedAt = 0;
    std::string token;
    std::atomic<int> channelPort{0};
    std::unique_ptr<httplib::Server> channelServer;
    std::thread channelThread;

    mutable std::mutex requestMutex;
    std::vector<std::shared_ptr<ChannelRequest>> channelRequests;
    std::mutex workMutex;
    std::condition_variable workChanged;
    std::deque<std::function<void()>> work;
    std::vector<std::function<void()>> finishedWork;
    bool isWorkerStopping = false;
    std::thread worker;

    std::vector<PendingReply> pendingReplies;
    std::vector<StripTab> stripTabs;
    std::vector<Record> records;
    WindowRecord window;
    std::chrono::steady_clock::time_point startedAtClock;
    std::chrono::steady_clock::time_point heartbeatAt;
    // Whether an agent was at the tab as its record was written last.
    bool wasAgentHere = false;
    std::map<std::string, long long> framesByPace;
    std::chrono::steady_clock::time_point stripReadAt;
    ProcessUsage usage;
    std::chrono::steady_clock::time_point usageMeasuredAt;
    int framesSinceBind = 0;
    bool isOpenRequestRun = false;
    std::string openProjectDirectory;
    std::string publishedDetails;
    // A tab is behind until the shell says it is the one in front, and
    // silent while it is: the sound it had is given back in front.
    bool wasMutedBeforeHiding = true;
    bool isHidden = true;
    std::string lastWrittenRecord;
    std::vector<std::string> closeQuestion;
    std::string notice;
    std::chrono::steady_clock::time_point noticeUntil;
    std::vector<long> reportedEnded;
    // TellFlow's: the project it was told of and its map's sum.
    std::string flowProject;
    nlohmann::json flowMark = nlohmann::json::object();
    // FlowOfProject's: each open project's sum by its path's key, when it was
    // last read, and the keys of the directories asked about.
    std::map<std::string, nlohmann::json> projectFlows;
    std::chrono::steady_clock::time_point projectFlowsReadAt;
    bool hasReadProjectFlows = false;
    std::map<std::string, std::string> directoryKeys;
};
