#pragma once

#include "Contexts/IAppContextUnit.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Runs the open project's export beside the editor, for an agent to drive
// (drive-exports.md M2): run_export and stop_export. The player is started as
// a child of the editor, with a data folder of its own under
// <WorkDir>/export-runs/<project>/ (GHOST_DATA_DIR) so a test never plays
// on the saves a player of the game keeps, a port the system picks
// (GHOST_AGENT_PORT=0), and, when asked, held from its first step
// (GHOST_START_PAUSED). It is found listening by its endpoint file, the one
// named for the pid it was started with (AgentServer, M1) and written since:
// a player ended by force leaves its file behind, and that file is never
// taken for the new run's. The runner removes the file of its own player.
//
// One run at a time. The player is a program of its own: it is asked to quit
// as the system asks (SIGTERM, which a player takes as its Quit; on Windows
// its `quit` command, through curl, asked again until the player takes it),
// and ended outright when it has not
// within ForceAfterSeconds. The editor going ends it too.
//
// Threading: Start, RequestStop, Update and ReadStatus are the main thread's.
// The run's worker only runs the program and drains what it prints; it never
// logs, it queues (the threading contract), and Update writes its lines.
class ExportRunner : public IAppContextUnit
{
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // Where a run stands. `run` counts the runs since the editor started, so
    // a command waits on its own.
    struct Status
    {
        int run = 0;
        bool isRunning = false;
        // Its agent server listens: its endpoint file was found.
        bool isListening = false;
        bool hasExited = false;
        // The program's exit code once it has exited; -1 when it was ended
        // by a signal, crashed, or could not start.
        int exitCode = 0;
        long processId = 0;
        int port = 0;
        // What its server asks of every request, from its endpoint file
        // (drive-exports.md M3); empty where it asks none.
        std::string token;
        bool isStartedHeld = false;
        bool isStopAsked = false;
        bool wasForced = false;
        std::string application;
        std::string dataDirectory;
        // Why it could not start, when it could not.
        std::string startFailure;
    };

    // Starts the player of `application` (an export for this machine) with a
    // data folder named for `projectKey`, emptied first when `freshData`.
    // `windowMode` is the window's mode for the run alone (GHOST_WINDOW_MODE:
    // borderless, fullscreen or windowed), empty for what the run's display
    // settings say. False, with why, when one is running already or there is
    // no such program.
    bool Start(const std::filesystem::path& application, const std::filesystem::path& executable,
               const std::string& projectKey, bool startHeld, bool freshData, const std::string& windowMode,
               std::string& outError);

    // Asks the running player to quit. False, with why, when none runs.
    bool RequestStop(std::string& outError);

    Status ReadStatus() const;

    // The run's log file, and its last `count` lines, for an answer.
    static std::string LogFileOf(const std::string& dataDirectory);
    static std::vector<std::string> LastLogLines(const std::string& dataDirectory, size_t count);
    // How many files the run's game saved.
    static int CountSaves(const std::string& dataDirectory);

    // Asks the running player to quit from inside a signal handler: the
    // editor dies on SIGTERM without shutting down (run-debug.sh ends it that
    // way), and its player must not outlive it. Async-signal-safe: a kill on
    // a pid kept in a lock-free atomic. Nothing on Windows, where a job ends
    // the player with the editor.
    static void EndRunFromSignalHandler();

    // How long a player has to quit before it is ended outright.
    static constexpr double ForceAfterSeconds = 15.0;

private:
    // Looks for the run's endpoint file. Main thread, from Update.
    void FindEndpoint();
    // Ends the run's player outright. False when it has exited already, or
    // the system refused. Never reaches another process: see endableProcessId.
    bool ForcePlayerToEnd();
    // Windows: posts the player's `quit` command until it is taken, the
    // player has gone or the force is due. The ask thread's.
    void AskToQuitByCommand();
    // Waits for the run's threads, which must be over or ending.
    void JoinThreads();
    void QueueLog(const std::string& line);

    mutable std::mutex statusMutex;
    Status status;
    // The player's pid while the system cannot have given it to another
    // process: from its start until it has exited, 0 otherwise. What is sent
    // to the player by pid is sent to this one, with statusMutex held.
    long endableProcessId = 0;

    std::thread runThread;
    // Windows: the quit command sent through curl, which may take a moment.
    std::thread askThread;
    std::chrono::steady_clock::time_point stopAskedAt;
    std::chrono::steady_clock::time_point lastEndpointLook;
    // When the run began, by the clock a file's time is told in: an endpoint
    // file older than this is of an earlier process with the same pid.
    std::filesystem::file_time_type runBeganAt;
    // The force was due and was tried, whatever came of it.
    bool isForceTried = false;

    std::mutex logMutex;
    std::vector<std::string> queuedLogLines;
};
