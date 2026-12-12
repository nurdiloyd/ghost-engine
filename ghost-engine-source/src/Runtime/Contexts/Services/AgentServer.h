#pragma once

#include "Contexts/IAppContextUnit.h"
#include "Infrastructure/Input.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace httplib {
    class Server;
    struct Request;
    struct Response;
}

// The agent protocol: a loopback HTTP server that lets a program drive the
// application and see what it drew. It listens on 127.0.0.1 at the port
// GHOST_AGENT_PORT names, else the one its workspace names
// (Constants::AgentPortFile), else its kind's default: 9090 for an editor, so
// an editor built in each git worktree can run beside the others, and 0 for a
// player, which the system picks (drive-exports.md D4). A named port is never
// moved off: an agent must know which editor it is talking to, so a port that
// is taken is logged and left, and that application runs without a server.
//
// Once it listens it says so in Constants::AgentEndpointsDir()/<pid>.json —
// its kind, name, pid, port and data folder — and removes the file when it
// stops (drive-exports.md M1). That is how an agent finds a player whose
// port the system chose, and tells an editor from a game.
//
// It lives in the runtime rather than in the editor because a player needs it
// just as much — a game with no editor around it is exactly the thing that
// cannot otherwise be looked at. Which application is running decides what the
// routes reach; the routes themselves are the same.
//
//   GET  /screenshot  the framebuffer as a PNG, in PIXELS: the content scale
//                     times the window points (2 on Retina, the display scale
//                     on Windows, IGLBridge::GetContentScale). Blocks until
//                     the frame loop serves it, which is what makes it a picture
//                     of a finished frame rather than of a frame in progress.
//                     It is the application's frame alone: what the editor
//                     draws over it for the user (the activity glow, the
//                     agent's cursor, the status dot) comes after, so it never
//                     moves a pixel an agent measures.
//   GET  /screenshot?overlay=1
//                     the same frame with that overlay on it, as the user sees
//                     the window: for checking the overlay itself, with no
//                     screen capture and no window brought to the front. Not
//                     counted as activity, so the request does not light the
//                     glow it is taking a picture of.
//   GET  /screenshot?view=game|scene
//                     the viewport's picture alone, as GameHost resolved it
//                     (GameHost::CaptureGameImage): the game and its UI
//                     layer, none of the editor's panels, cards or rounded
//                     corners, at the game target's own pixels. 409 when the
//                     editor shows the other view (set_view first; a read
//                     never changes it), 404 when no game has been drawn.
//                     Its X-Ghost-View header names the view it is of.
//   POST /input      {"type":"mouse","x":..,"y":..,"action":0|1|2,"button":0|1|2}
//                     in window POINTS, or {"type":"key"|"char"|"scroll",...}, or
//                     {"type":"look","dx":..,"dy":..}: mouse look, in window points; or
//                     {"type":"gamepad","buttons":{"a":true,..},"axes":{"leftX":0.5,..}}:
//                     a gamepad's buttons held down or let go and its axes
//                     set, each staying as given until given again or until
//                     "release": true lets everything go (sands-engine.md E1b).
//   GET  /commands    {"commands":[{name, description, category, shortcut,
//                     readsOnly, available, unavailableReason, inputSchema}]}:
//                     everything the application can be asked to do
//                     (CommandRegistry, editor-commands.md).
//   POST /command     {"name":..,"args":{..},"timeoutSeconds":60} runs one at
//                     the start of the next frame, in order with /input's
//                     events, and answers 200 {"ok","message","data"} once it
//                     is done — ok false when it could not do it now, which is
//                     an answer, not an error. 202 {"status":"running","id"}
//                     when it is still running at the timeout (a build, an AI
//                     turn); 400 a bad argument, named; 404 no such command,
//                     with the nearest names; 423 one that changes anything
//                     while another agent holds the lock.
//   GET  /command?id=7&timeoutSeconds=60
//                     waits on a command that answered 202, and answers as
//                     /command would have: 200 once it is done, 202 again if
//                     not, 404 for an id that was never given or already read.
//   GET  /state       what the get_state command answers.
//   POST /exec        a prompt for the running application, if it takes any.
//                     The editor sends it to the AI; a player has no use for it.
//   GET  /objects     {"running":bool,"objects":[{"name":..,"position":[x,y,z],
//                     "rotation":{x,y,z,w},"scale":[x,y,z]}]} — the
//                     list_objects command's data: every object the running
//                     game lists, read through the same IGame calls the
//                     inspector uses. Scale is a half-extent.
//   POST /release     gives the lock back (below). Only its holder can.
//
// Every route that reads the application waits for the next frame to answer
// it, because what it reads is main thread only.
//
// Every request names the agent sending it in an X-Ghost-Agent header, and one
// that does not is refused (400): loopback requests all look alike, and the
// lock needs to know whose they are. It may say what kind of client it is in
// X-Ghost-Client: ghost-mcp.py sends "mcp" and the name of the MCP client that
// started it ("mcp claude-code/2.0"), and asks /commands every few seconds
// while it runs, which is how the application can tell that a Claude session
// is connected (RecentAgents, the `agentServer` part of get_state, and the
// editor's status dot). And it may say which Claude Code chat it serves in
// X-Ghost-Chat, which the editor writes beside that dot while the chat uses
// it (ActiveChat).
//
// THE LOCK. The agent that drives the application — sends /input or /exec —
// takes it, and holds it until it sends /release or goes LockLeaseSeconds
// without a request of any kind. While it is held, another agent's /input and
// /exec are refused (423, naming the holder) and it may only read
// (/screenshot, /objects, /state, a command that only reads), and the
// application refuses the user's own input too. The holder's requests keep it
// alive; nobody else's do. A /command never takes it (editor-commands.md D1):
// a command is done within its frame and moves no pointer, so an agent that
// drives the application by commands alone never shuts another agent out. The
// user is shut out all the same while it does (IsDriving): an /input, an
// /exec or a command that does not only read keeps the user's input refused
// for DrivingSeconds after it. A read (/screenshot, /state, /objects, /frame,
// a command that only reads) shuts nobody out: every Claude session's MCP
// server reads the editor it is pointed at, and while they did the user's
// keys and characters were dropped for 1.5 s after each read.
//
// THE USER TAKES OVER (agent-input-blocking.md D1, D2). While an agent drives,
// none of the user's input is taken — no key, character, wheel, click, hover
// or gamepad, the chat's layer included — but a double Escape (two presses
// within DoubleEscapeSeconds), which hands the lock to the user (TakeOver):
// its holder becomes UserHolder, an agent's /input, /exec and every command
// that changes something are refused (423, holder "user") as they are while
// another agent holds it, reads still work and count as no driving, and the
// user's own input keeps it (KeepUserHold) until UserHoldSeconds pass
// without any.
//
// Bound to loopback, with no authentication but in a development export's
// runtime (GHOST_AGENT_TOKEN: every request carries the token its endpoint file
// holds, X-Ghost-Token, or is refused with 401, and no web page may read an
// answer), and only in a build that asked for it (GHOST_AGENT_SERVER). Everything else about this class exists whether or
// not that define was set, so nothing else has to care.
class AgentServer : public IAppContextUnit
{
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // What this application is, for its endpoint file and get_state: "editor"
    // unless told otherwise, or "player" with its game's title and project
    // id. Called before the contexts are made, since Bind reads it for the
    // default port.
    static void UseIdentity(const std::string& kind, const std::string& name, const std::string& projectId);

    // Removes this application's endpoint file from inside a signal handler,
    // for an application that dies on SIGTERM without shutting down (the
    // editor, which run-debug.sh ends that way): only async-signal-safe calls,
    // on a path kept for it when the file was written. Nothing on Windows.
    static void RemoveEndpointFileFromSignalHandler();

    // Once per frame, before anything reads input: applies the keys, characters
    // and wheel notches the agent injected since the last frame, and answers a
    // waiting /objects from the world the previous frame left.
    void ProcessEvents();

    // Answers a waiting /screenshot: once a frame after the frame is drawn
    // (afterOverlay false, the plain picture), and again after the overlay is
    // drawn over it (true, ?overlay=1). An application with no overlay calls
    // both at the same moment. The plain call also answers ?view=, from the
    // game's target. Reads GL, so it is main thread only.
    void ServePendingScreenshot(bool afterOverlay = false);

    // The pointer the agent is driving, as ProcessEvents has applied /input's
    // mouse events to it: queued with the keys and applied in order, and never
    // a button's press and its release in one frame, so a click sent as two
    // requests back to back is seen pressed for a frame and then let go
    // (agent-tools.md M3). Whoever publishes Input::PublishMouseState reads
    // these instead of the real cursor while the agent holds the lock — the
    // game must not be able to tell the difference.
    std::atomic<bool> remoteInputActive{false};
    std::atomic<double> remoteMouseX{0.0};
    std::atomic<double> remoteMouseY{0.0};
    std::atomic<bool> remoteMouseLeft{false};
    // The other two buttons exist because a game needs them: Cities' road tool
    // finishes a road on right-click, and no game can be driven from here
    // without one.
    std::atomic<bool> remoteMouseMiddle{false};
    std::atomic<bool> remoteMouseRight{false};

    // Wheel notches injected since the last call, and cleared by it. The frame
    // adds them to whatever it accumulates from the real wheel.
    double TakeScrollDelta();

    // Mouse look injected since the last call (/input "look", in window
    // points), and cleared by it: the motion a host hands the game while the
    // pointer is the game's and an agent holds the lock (PointerCapture).
    void TakeLookDelta(double& outLookDeltaX, double& outLookDeltaY);

    // The frame's gamepad (sands-engine.md E1b): `device` is the pad the host
    // read, at rest when there is none or the window is not in front, and
    // what is published to Input is that with what an agent holds down by
    // /input "gamepad" laid over it while the lock is held: a button down on
    // either is down, and an axis the agent set off its rest is the agent's.
    // The device's is the user's, so it is at rest while an agent drives
    // (IsDriving).
    // Once the lock is gone, what the agent held is let go. Main thread, once
    // a frame, before the game phase.
    void PublishGamepad(const GamepadState& device);

    // A TEST HOOK, Debug builds only (input-layers.md): an /input event sent with
    // the header X-Ghost-As-User: 1 stands for the USER's own hand, not an
    // agent's — it takes
    // no lock, counts as no agent activity, and is handed to this handler,
    // which feeds it to the application the way its real keyboard and mouse
    // are. It is how the chat layer, which takes the user's input while an
    // agent drives, can be tested without a real key.
    struct UserInputEvent
    {
        std::string type;
        int key = 0;
        int action = 0;
        unsigned int codepoint = 0;
        double x = 0.0;
        double y = 0.0;
        int button = 0;
        double scrollY = 0.0;
    };
    void SetUserInputHandler(std::function<void(const UserInputEvent&)> handler);

    // AN AGENT'S KEYS ON THE APPLICATION'S OWN INTERFACE (game-ui.md D8):
    // every key, character and wheel an agent's /input sends, handed over in
    // order as it is fed to Input. The runtime draws no interface of its own,
    // so it passes them on: the editor gives them to its GUI's base layer
    // (input-layers.md), and a player, whose game reads only Input, sets
    // none. The pointer is not among them: an application reads it with the
    // rest of the agent's mouse (remoteMouseX and the buttons). Set on the
    // main thread before the first frame, and called on it.
    struct InterfaceInputEvent
    {
        // "key", "char" or "scroll".
        std::string type;
        int key = 0;
        // GLFW's: 1 press, 0 release, 2 repeat.
        int action = 0;
        unsigned int codepoint = 0;
        double scrollX = 0.0;
        double scrollY = 0.0;
    };
    void SetInterfaceInputHandler(std::function<void(const InterfaceInputEvent&)> handler);

    // THE ARCHITECT'S HANDS on the editor (input-layers.md M2): an event of
    // the shape /input takes, sent from inside the application by `driver`,
    // which takes and keeps the lock the way an /input does — the window
    // glows, its pointer is drawn, another agent's input is refused and the
    // user keeps only the chat layer — and is applied, like any agent's, to
    // the base layer alone. False, naming the holder, while another agent
    // holds the lock. In every build, server or not. Any thread.
    bool InjectInput(const std::string& driver, const std::string& eventJson, std::string& outHolder);
    // Gives the lock back, if `driver` holds it. Any thread.
    void ReleaseLock(const std::string& driver);
    // The name the Architect drives under, which no request may give itself.
    static constexpr const char* ArchitectDriver = "architect";

    // The holder the lock has once the user took it over, which no request
    // may give itself either.
    static constexpr const char* UserHolder = "user";

    // THE USER TAKES OVER: the lock becomes the user's, from whichever agent
    // held it or drove by commands, and IsDriving is false from now on while
    // the user keeps it. Called by the application on the user's double
    // Escape (DoubleEscape). Any thread.
    void TakeOver();
    // Whether the user holds the lock (TakeOver, and not lapsed). Any thread.
    bool IsUserHolding() const;
    // The user's own input, while the user holds the lock, keeps it: an
    // application calls this for each key, character, wheel notch and click
    // of the user's, and for the pointer moving. Nothing otherwise. Any thread.
    void KeepUserHold();
    // How long the user's hold outlives the user's last input.
    static constexpr double UserHoldSeconds = 60.0;

    // Follows the user's Escape presses while an agent drives: true for the
    // second press within DoubleEscapeSeconds of the first, and the next
    // press starts counting again. Each application keeps one, fed only with
    // the user's own key presses (never a repeat, never an agent's key).
    class DoubleEscape
    {
    public:
        bool IsDoublePress(int key, int action);

    private:
        long long lastEscapeNanoseconds = 0;
    };
    static constexpr double DoubleEscapeSeconds = 0.5;
    static constexpr int EscapeKey = 256;

    // A picture of the whole window as the frame leaves it, before the overlay
    // (the Architect's look at the editor): asked for, then taken once a frame
    // has drawn it, at most `maxWidth` pixels across. Main thread only.
    void RequestWindowImage(int maxWidth);
    bool TakeWindowImage(std::vector<unsigned char>& outPng, int& outWidth, int& outHeight);

    // What /exec does with its prompt. The runtime has no answer of its own,
    // so an application that takes prompts sets one; without it the route
    // says so.
    void SetPromptHandler(std::function<void(const std::string&)> handler);

    // How long ago an agent last asked anything of the application, by any
    // route but GET /commands: a click, a key, a command, a screenshot, an
    // object read. It is how the application can show that something other
    // than the user is driving it; listing the commands is what an idle MCP
    // server does every few seconds, so it does not count. Infinite until the first request, and always infinite in a build
    // without the server. Any thread.
    double SecondsSinceLastRequest() const;

    // Whether an AGENT holds the lock: false while the user does
    // (IsUserHolding), since the pointer and the keys are then the user's.
    // Any thread.
    bool IsLocked() const;
    // Who holds the lock: an agent's name, UserHolder once the user took it
    // over, empty when nobody does. Any thread.
    std::string LockHolder() const;

    // Whether an agent is driving the application now: it holds the lock, or
    // sent input, a prompt or a command that does not only read in the last
    // DrivingSeconds (lastDrivingNanoseconds; a read is not driving), and the
    // user has not taken it over (TakeOver). For as
    // long as it is, the application refuses every input of the user's —
    // keys, characters, wheel, clicks, the pointer's hover and the gamepad —
    // but the double Escape that takes it over, so what the agent sees is
    // what it did. Long enough to cover an agent between one request and the
    // next while it clicks and looks. Any thread.
    bool IsDriving() const;
    static constexpr double DrivingSeconds = 1.5;

    // Whether the server is up: not in this build at all, binding, listening
    // on its port, or refused it (another editor of the checkout has it).
    enum class ListenState
    {
        NotBuilt,
        Starting,
        Listening,
        Failed
    };
    ListenState GetListenState() const { return static_cast<ListenState>(listenState.load()); }
    int Port() const { return port.load(); }

    // More for this application's endpoint file, as a JSON object whose keys
    // are laid over its own: the editor's open project and its tab
    // (editor-tabs.md M2), which list_targets shows. Rewrites the file when it
    // is already written. Main thread.
    void SetEndpointDetails(const std::string& detailsJson);

    // Who has asked anything lately: each agent by its name, the client it
    // said it is (X-Ghost-Client, empty when it said nothing), the chat it
    // said it serves (X-Ghost-Chat, below) and how long ago its latest
    // request was. Any thread.
    struct AgentPresence
    {
        std::string name;
        std::string client;
        std::string chat;
        double secondsSinceLastRequest = 0.0;
    };
    std::vector<AgentPresence> RecentAgents(double withinSeconds) const;

    // The agent using the application now, which the editor writes beside
    // its status dot: the lock holder, else the agent whose latest request
    // did something (not a listing, not a picture of the overlay), while that
    // agent is still around: it did so within LockLeaseSeconds, or was heard
    // from within McpPresenceSeconds. Its name is its X-Ghost-Agent, its chat
    // the title an agent run from a Claude Code chat — ghost-mcp.py, dev.py —
    // names in X-Ghost-Chat, percent-encoded UTF-8 (the chat's "name" in
    // ~/.claude/sessions/<pid>.json), empty when it named none; an agent of
    // curl or a script of its own names no chat, and is known by its name.
    // Name and chat both empty when nobody is. Any thread.
    AgentPresence ActiveAgent() const;

    // ActiveAgent's chat alone.
    std::string ActiveChat() const { return ActiveAgent().chat; }

    // The MCP clients among them: an MCP server asks every WatchSeconds (5)
    // while its session lives, so one not heard from in this long has gone.
    std::vector<AgentPresence> ConnectedMcpClients() const;
    static constexpr double McpPresenceSeconds = 15.0;

    // How long the lock outlives its holder's last request. Long enough that
    // an agent can stop to think mid-task without losing it.
    static constexpr double LockLeaseSeconds = 120.0;

private:
    // A question for the frame — list the commands, run one, read the state —
    // and its answer. Defined in the .cpp, which is all that reads one.
    struct FrameRequest;

    // One injected event that has to be applied on the main thread.
    struct AgentEvent
    {
        std::string type;
        double scrollX = 0.0;
        double scrollY = 0.0;
        // For a "look" event: the mouse's motion, in window points.
        double lookX = 0.0;
        double lookY = 0.0;
        // For a "gamepad" event: the buttons and axes it names, and whether
        // it lets everything go first.
        std::vector<std::pair<int, bool>> padButtons;
        std::vector<std::pair<int, float>> padAxes;
        bool isPadReleased = false;
        int action = 0;
        int key = 0;
        unsigned int codepoint = 0;
        // For a "mouse" event: where to (only what was given), and which
        // button `action` presses (1) or lets go of (2); action 0 only moves.
        bool hasMouseX = false;
        bool hasMouseY = false;
        double mouseX = 0.0;
        double mouseY = 0.0;
        int button = 0;
        // Sent as the user (the test hook above): the user's hand, not the agent's.
        bool isAsUser = false;
        std::string text;
        // For a "frame" event: what the frame is asked.
        std::shared_ptr<FrameRequest> request;
    };

    // An /input body as the event it asks for. False when it is not JSON.
    static bool ParseInputEvent(const std::string& body, AgentEvent& outEvent);
    // A key, character or wheel event to the application's interface, when it
    // has asked for them (SetInterfaceInputHandler).
    void HandToInterface(const AgentEvent& event);

    // Queues a question for the frame, in order with the other events, and
    // waits until the frame has answered it or shutdown begins. False when it
    // never will be.
    bool AskFrame(const std::shared_ptr<FrameRequest>& request);
    // The frame's half: answers it. Main thread only.
    void AnswerFrameRequest(FrameRequest& request);

    // The framebuffer as a PNG, into `outBuffer` under screenshotMutex.
    void CaptureScreenshot(std::vector<unsigned char>& outBuffer);

    // /screenshot?view=: the server thread's half, which asks the frame for the
    // viewport's picture and waits, and the frame's, which takes it from the
    // game's target with the view it shows. Main thread only, the second.
    void AnswerViewScreenshot(const std::string& wantedView, httplib::Response& res);
    void CaptureViewScreenshot();
    // /frame (modelling-pipeline.md M3): the viewport's picture as a small JPEG
    // for a live view. The frame only copies the game's pixels (CaptureFrame,
    // main thread); the server thread shrinks and encodes them.
    void AnswerFrame(const httplib::Request& req, httplib::Response& res);
    void CaptureFrame();

    // Answers a waiting /objects. Main thread only: it reads the active game.
    void ServePendingObjects();

    // The port GHOST_AGENT_PORT or the workspace names, or the kind's default
    // (DefaultEditorPort, or 0 for a player: any). Read once, at Bind.
    static int ReadConfiguredPort();
    static constexpr int DefaultEditorPort = 9090;

    // Writes this application's endpoint file, once it listens. The server's
    // thread; it touches nothing but the file.
    void WriteEndpointFile();

    std::thread serverThread;
    httplib::Server* server = nullptr;
    // The port asked for until the bind, then the one listened on: 0 becomes
    // the port the system chose. Written by the server's thread.
    std::atomic<int> port{DefaultEditorPort};

    // Constants::AgentEndpointsDir()/<pid>.json, named at Bind, and whether
    // the server's thread wrote it, so Shutdown removes only its own.
    std::string endpointPath;
    std::atomic<bool> isEndpointWritten{false};
    // SetEndpointDetails', and the lock over it: the server's thread writes
    // the file first, the main thread after.
    std::mutex endpointMutex;
    std::string endpointDetails;

    // What every request must carry in X-Ghost-Token, made at Bind in a
    // development export's runtime (GHOST_AGENT_TOKEN, drive-exports.md M3)
    // and written to the endpoint file; empty, and asked of nobody, anywhere
    // else. Not changed after Bind.
    std::string token;

    // Set once Shutdown begins. A route that waits on the frame loop gives up
    // when it sees this, because once shutdown starts no frame will ever
    // answer it — and a handler that never returns keeps listen() from
    // joining httplib's worker pool, which would hang Shutdown's join.
    std::atomic<bool> stopping{false};

    // steady_clock time of the latest request, in nanoseconds; 0 until the
    // first. Stamped by the server's threads as a request arrives, before its
    // route runs, so a /screenshot that waits for the frame counts from when it
    // was asked.
    std::atomic<long long> lastRequestNanoseconds{0};

    // steady_clock time of the latest request that DROVE — an /input, an
    // /exec, a command that does not only read — in nanoseconds; 0 until the
    // first. What IsDriving counts from: a read stamps only the one above.
    std::atomic<long long> lastDrivingNanoseconds{0};

    // Who holds the lock, and the time of their latest request (steady_clock,
    // nanoseconds). Empty when nobody does. A lapsed lease is noticed when it
    // is next looked at; nothing has to wake up to end it.
    mutable std::mutex lockMutex;
    std::string lockHolder;
    long long lockHolderLastRequestNanoseconds = 0;

    // Whether someone holds the lock and their lease has not lapsed at `now`:
    // LockLeaseSeconds for an agent, UserHoldSeconds for the user. Called
    // with lockMutex held.
    bool IsLeaseLive(long long now) const;
    // Logs that the lease of whoever holds the lock lapsed. Called with
    // lockMutex held, before it is cleared.
    void LogLapse() const;

    // GetListenState's value, as an int so it can be atomic.
    std::atomic<int> listenState{static_cast<int>(ListenState::NotBuilt)};

    // Each agent's client, chat, latest request and latest request that did
    // something (steady_clock, nanoseconds; 0 for none yet), by name, written
    // as requests arrive. Entries older than an hour go.
    struct PresenceRecord
    {
        std::string client;
        std::string chat;
        long long lastRequestNanoseconds = 0;
        long long lastActiveNanoseconds = 0;
    };
    mutable std::mutex presenceMutex;
    std::map<std::string, PresenceRecord> presence;

    std::mutex eventsMutex;
    std::vector<AgentEvent> events;
    double pendingScrollDelta = 0.0;
    double pendingLookDeltaX = 0.0;
    double pendingLookDeltaY = 0.0;
    // What an agent holds of a gamepad (ProcessEvents, PublishGamepad): main
    // thread only.
    GamepadState agentGamepad;

    std::mutex promptMutex;
    std::function<void(const std::string&)> promptHandler;
    std::function<void(const UserInputEvent&)> userInputHandler;
    std::function<void(const InterfaceInputEvent&)> interfaceInputHandler;

    // Guards every FrameRequest's answer, and is waited on for one.
    std::mutex frameRequestMutex;
    std::condition_variable frameRequestAnswered;

    // Commands that were still running when /command stopped waiting, by the
    // id its 202 gave, until GET /command?id= reads their answer. The oldest
    // goes past MaximumRunningCommands: an agent that never asks again must
    // not keep them for good.
    std::mutex runningCommandsMutex;
    std::map<int, std::shared_ptr<FrameRequest>> runningCommands;
    int nextRunningCommandId = 1;
    static constexpr size_t MaximumRunningCommands = 64;

    std::mutex screenshotMutex;
    std::condition_variable screenshotCV;
    std::atomic<bool> screenshotRequested{false};
    std::vector<unsigned char> screenshotBuffer;
    // The same for a picture with the overlay on it (?overlay=1).
    std::atomic<bool> overlayScreenshotRequested{false};
    std::vector<unsigned char> overlayScreenshotBuffer;
    // The same for the viewport's picture alone (?view=), and the view it was
    // of ("game" or "scene"; empty when no game has been drawn).
    std::atomic<bool> viewScreenshotRequested{false};
    std::vector<unsigned char> viewScreenshotBuffer;
    std::string viewScreenshotView;
    // The same for /frame: the pixels unencoded, bottom-up RGB, their size and view.
    std::atomic<bool> frameRequested{false};
    std::vector<unsigned char> frameRgb;
    int frameWidth = 0;
    int frameHeight = 0;
    std::string frameView;
    // One /frame at a time reads frameRgb: a second waits for the first.
    std::mutex frameMutex;

    // RequestWindowImage's: how wide, and the picture once a frame drew it.
    int windowImageMaxWidth = 0;
    bool isWindowImageReady = false;
    std::vector<unsigned char> windowImagePng;
    int windowImageWidth = 0;
    int windowImageHeight = 0;

    std::mutex objectsMutex;
    std::condition_variable objectsCV;
    bool objectsRequested = false;
    std::string objectsJson;
};
