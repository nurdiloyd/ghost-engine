#pragma once
#include <string>
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/IAppContextUnit.h"
#include <thread>
#include <mutex>
#include <vector>
#include <atomic>
#include <memory>
#include <nlohmann/json.hpp>

class AIService : public IAppContextUnit {
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;
    bool ValidateApiKey(const std::string& key, std::string& outErrorMessage);
    std::atomic<bool> isAIGenerating{false};
    void ExecuteAIPrompt(const std::string& text);

    // Collects what the reply worker finished, on the main thread: its log
    // lines, and a rebuild of the project whose files a turn changed.
    void ProcessRequests();

    // A turn as it goes, for the chat card and get_state (architect-agent.md
    // M2): one line per step — a tool it ran, a note it wrote between them, a
    // retry — and the answer as it streams in. Kept after the turn ends, until
    // the next begins. Any thread.
    struct TurnProgress
    {
        std::vector<std::string> steps;
        std::string answer;
        int requests = 0;
        bool isStopping = false;
    };
    TurnProgress ReadTurnProgress() const;

    // Stop and stop_architect: the turn ends at once — the request in flight
    // is dropped, no further tool runs — and what it wrote is kept and built.
    // False when no turn is running.
    bool RequestStop();

    // The editor, asked from the reply worker (architect-agent.md M4): a turn's
    // tools that look at or drive the editor go through here, since the editor
    // is the main thread's. `kind` "command" runs a registered command by name
    // with its arguments, as a key or the agent server does, and answers
    // {ok, message, data} once it is done (a build: once the game is loaded);
    // "look" answers {ok, png (base64), width, height} — the game's last frame
    // in the view `args.view` names, switched to for a frame if need be. Any
    // call for a project other than the open one is refused. Waits; answers
    // {ok: false, "Stopped."} at once when the turn is stopped, unless
    // `waitsThroughStop` (the turn's own clean-up after a Stop). Worker only.
    nlohmann::json CallEditor(const std::string& projectDirectory, const std::string& kind, const std::string& name,
                              const nlohmann::json& args, bool waitsThroughStop = false);

    // The Architect's hands (architect-agent.md M5, D3 b): from its first key or
    // click until its turn ends, the game takes input from it alone. The
    // editor publishes this pointer to the game in place of the user's, and
    // the user's keys reach the editor's fields but not the game; the editor's
    // own cards — the chat, Stop, the top bar — stay the user's. Main thread.
    struct GamePointer
    {
        double x = -1.0;
        double y = -1.0;
        bool isLeftDown = false;
        bool isMiddleDown = false;
        bool isRightDown = false;
    };
    // Undo a turn (architect-agent.md M6, D4 a): before a turn writes, the
    // project's scene.json and src/ are kept aside, with the length of the
    // session's transcript and whether its code was trusted; a turn that
    // changed nothing keeps nothing. The latest kept turn of a project, and
    // whether its files changed since it ended (an edit of the developer's
    // that undoing would throw away). Main thread.
    struct UndoableTurn
    {
        bool exists = false;
        bool isChangedSince = false;
        std::string prompt;
    };
    UndoableTurn ReadUndoableTurn(const std::string& projectDirectory) const;
    // Puts the project's files back as they were before its latest turn —
    // files it added go, files it deleted return — cuts the turn off the
    // transcript, trusts the code as it was trusted, and says so in the chat.
    // Refused, with why, while a turn runs, with nothing to undo, or when the
    // files changed since unless `evenIfChanged`. The caller rebuilds.
    bool UndoLastTurn(const std::string& projectDirectory, bool evenIfChanged, std::string& outMessage);

    bool IsDrivingGame() const
    {
        return isDrivingGame;
    }
    const GamePointer& ReadGamePointer() const
    {
        return gamePointer;
    }
    // The user took the editor over with a double Escape
    // (agent-input-blocking.md D2): the Architect lets go of the game now,
    // and its input is refused for as long as the user holds the lock. Main
    // thread.
    void YieldGameToUser();

private:
    bool isDrivingGame = false;
    GamePointer gamePointer;
    std::vector<int> heldKeys;
    // Lets go of every key and button the Architect holds and hands the game
    // back to the user. Main thread; at the end of every turn.
    void EndGameDrive();

    // One call from the worker, served by ServeEditorCalls on the main
    // thread, perhaps over several frames. Defined in the .cpp.
    struct EditorCall;
    std::mutex editorCallsMutex;
    std::vector<std::shared_ptr<EditorCall>> editorCalls;
    // Called from ProcessRequests, at the start of a frame.
    void ServeEditorCalls();

    void AddStep(const std::string& step);
    void SetLiveAnswer(const std::string& answer);

    mutable std::mutex progressMutex;
    TurnProgress progress;
    std::atomic<bool> stopRequested{false};

    // A line for the log from the reply worker: queued, and written by
    // ProcessRequests on the main thread, because the log's tee buffer is not
    // safe to write from two threads at once.
    void QueueLog(const std::string& line);

    // The AI reply runs on this worker thread. It is a joinable member (not
    // detached) so Shutdown() can join it before any context is freed: the
    // worker dereferences Contexts::Get<ProjectService>() on the main
    // objects, and a late reply after delete _EDITOR would be a use-after-free.
    std::thread replyThread;
    // The projects whose files a turn changed, by directory, drained on the
    // main thread in ProcessRequests(). Guarded because the worker pushes here
    // while the main thread reads.
    std::mutex pendingMutex;
    std::vector<std::string> pendingBuilds;
    // Guarded by pendingMutex too; see QueueLog.
    std::vector<std::string> pendingLogLines;
};
