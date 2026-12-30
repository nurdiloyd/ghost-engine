#include "Contexts/Editor/Builder/ExportRunner.h"

#include "Contexts/Contexts.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/Process.h"
#include "Infrastructure/SaveFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <deque>
#include <fstream>

#ifndef _WIN32
#include <signal.h>
#endif

namespace
{
    // How often Update looks for the run's endpoint file while it waits.
    const double EndpointLookSeconds = 0.25;

    // The running player's pid for a signal handler, 0 when none runs.
    std::atomic<long> g_runningProcessId{0};

    double SecondsSince(std::chrono::steady_clock::time_point then)
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - then).count();
    }

    // The endpoint file a process writes while its agent server listens.
    std::filesystem::path EndpointFileOf(long processId)
    {
        return std::filesystem::u8path(Constants::AgentEndpointsDir()) / (std::to_string(processId) + ".json");
    }
}

void ExportRunner::EndRunFromSignalHandler()
{
#ifndef _WIN32
    long processId = g_runningProcessId.load();
    if (processId > 0)
    {
        kill(static_cast<pid_t>(processId), SIGTERM);
    }
#endif
}

void ExportRunner::Bind()
{
    Contexts::Get<CommandRegistry>()->AddStateSection("exportRun", [this]()
    {
        Status current = ReadStatus();
        return nlohmann::json{{"run", current.run},
                              {"running", current.isRunning},
                              {"listening", current.isListening},
                              {"exited", current.hasExited},
                              {"exitCode", current.exitCode},
                              {"pid", current.processId},
                              {"port", current.port},
                              {"startedHeld", current.isStartedHeld},
                              {"application", current.application},
                              {"dataDirectory", current.dataDirectory}};
    });
}

void ExportRunner::Update()
{
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lock(logMutex);
        lines.swap(queuedLogLines);
    }
    for (const std::string& line : lines)
    {
        LogService::Log(line);
    }

    Status current = ReadStatus();
    if (current.isRunning && !current.isListening && SecondsSince(lastEndpointLook) >= EndpointLookSeconds)
    {
        lastEndpointLook = std::chrono::steady_clock::now();
        FindEndpoint();
    }

    // Asked and not gone: a player that is hung, or one an agent holds the
    // lock of on Windows, where the ask is a command. Ended outright.
    if (current.isRunning && current.isStopAsked && !isForceTried && current.processId > 0 &&
        SecondsSince(stopAskedAt) >= ForceAfterSeconds)
    {
        isForceTried = true;
        std::string late = "[Export run] The player did not quit within " +
                           std::to_string(static_cast<int>(ForceAfterSeconds)) + " s; ";
        if (ForcePlayerToEnd())
        {
            LogService::Log(late + "it was ended.");
        }
        else
        {
            LogService::Log(late + "it could not be ended (pid " + std::to_string(current.processId) +
                            "), or was exiting by itself.");
        }
    }
}

void ExportRunner::Shutdown()
{
    Contexts::Get<CommandRegistry>()->RemoveStateSection("exportRun");

    // The editor going ends its run: asked first, so the game saves, then
    // ended if it has not gone within a few seconds.
    std::string ignored;
    if (RequestStop(ignored))
    {
        std::chrono::steady_clock::time_point asked = std::chrono::steady_clock::now();
        while (!ReadStatus().hasExited && SecondsSince(asked) < 5.0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        ForcePlayerToEnd();
    }
    JoinThreads();
}

namespace
{
    // The process of another application whose endpoint file says it keeps
    // its data in `dataDirectory` and that still runs: a player another
    // editor sharing this data folder started with run_export
    // (editor-tabs.md M1). 0 for none.
    long LivePlayerOf(const std::filesystem::path& dataDirectory)
    {
        std::error_code error;
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(std::filesystem::u8path(Constants::AgentEndpointsDir()), error))
        {
            if (entry.path().extension() != ".json")
            {
                continue;
            }
            std::string bytes;
            if (!SaveFiles::Read(entry.path().u8string(), bytes))
            {
                continue;
            }
            nlohmann::json endpoint = nlohmann::json::parse(bytes, nullptr, false);
            if (!endpoint.is_object() || !endpoint.contains("dataDirectory") || !endpoint["dataDirectory"].is_string() ||
                !endpoint.contains("pid") || !endpoint["pid"].is_number_integer())
            {
                continue;
            }
            long owner = endpoint["pid"].get<long>();
            std::error_code sameError;
            if (owner != ProcessId() && IsProcessAlive(owner) &&
                std::filesystem::equivalent(std::filesystem::u8path(endpoint["dataDirectory"].get<std::string>()),
                                            dataDirectory, sameError))
            {
                return owner;
            }
        }
        return 0;
    }
}

bool ExportRunner::Start(const std::filesystem::path& application, const std::filesystem::path& executable,
                         const std::string& projectKey, bool startHeld, bool freshData,
                         const std::string& windowMode, std::string& outError)
{
    if (ReadStatus().isRunning)
    {
        outError = "A run of an export is going already: stop_export first.";
        return false;
    }
    JoinThreads();

    std::error_code error;
    if (!std::filesystem::exists(executable, error))
    {
        outError = "There is no dev export to run at " + application.string() +
                   ": export_project with kind \"dev\" first.";
        return false;
    }

    std::filesystem::path dataDirectory = std::filesystem::path(Constants::WorkDir()) / "export-runs" /
                                          Constants::LegalFolderName(projectKey);
    // Another editor of this data folder may be running this export already:
    // its player's folder is neither emptied under it nor shared with a
    // second player.
    long otherPlayer = LivePlayerOf(dataDirectory);
    if (otherPlayer != 0)
    {
        outError = "A run of this export started by another editor of this data folder is going (pid " +
                   std::to_string(otherPlayer) + ") and keeps its data in " + dataDirectory.string() +
                   ": it is stopped there first.";
        return false;
    }
    if (freshData)
    {
        std::filesystem::remove_all(dataDirectory, error);
    }
    std::filesystem::create_directories(dataDirectory, error);

    {
        std::lock_guard<std::mutex> lock(statusMutex);
        Status started;
        started.run = status.run + 1;
        started.isRunning = true;
        started.isStartedHeld = startHeld;
        started.application = application.string();
        started.dataDirectory = dataDirectory.string();
        status = started;
    }
    lastEndpointLook = std::chrono::steady_clock::time_point();
    runBeganAt = std::filesystem::file_time_type::clock::now();
    isForceTried = false;

    Process::Command command;
    command.arguments = {executable.string()};
    // Its own data folder, any port (never the editor's, whatever this
    // editor's own environment says), held if asked, and its window's mode
    // for this run if one is asked; an empty value takes the variable away.
    command.environmentOverrides = {{"GHOST_DATA_DIR", dataDirectory.string()},
                                    {"GHOST_AGENT_PORT", "0"},
                                    {"GHOST_START_PAUSED", startHeld ? "1" : ""},
                                    {"GHOST_WINDOW_MODE", windowMode}};
    command.onStarted = [this](long processId)
    {
        g_runningProcessId.store(processId);
        std::lock_guard<std::mutex> lock(statusMutex);
        status.processId = processId;
        endableProcessId = processId;
    };
    command.onExited = [this]()
    {
        g_runningProcessId.store(0);
        std::lock_guard<std::mutex> lock(statusMutex);
        // A player that quits removes its endpoint file itself; one that
        // crashed or was ended, by this editor or by anyone, left it.
        std::error_code removeError;
        std::filesystem::remove(EndpointFileOf(endableProcessId), removeError);
        endableProcessId = 0;
    };

    LogService::Log("[Export run] Starting " + executable.string() + (startHeld ? ", held," : "") +
                    " with its data in " + dataDirectory.string());
    runThread = std::thread([this, command]()
    {
        // Drained to the end, so the player never blocks on a full pipe; its
        // own log file is what is read back. Never stopped from here: Process
        // would count that as no exit of its own, and RequestStop asks the
        // player itself, by the pid onStarted gave.
        int exitCode = Process::RunStreaming(command, [](const std::string&)
        {
            return true;
        });
        std::string failure = Process::LastStartFailure();
        {
            std::lock_guard<std::mutex> lock(statusMutex);
            status.isRunning = false;
            status.hasExited = true;
            status.exitCode = exitCode;
            status.startFailure = failure;
        }
        QueueLog(failure.empty() ? "[Export run] The player exited with " + std::to_string(exitCode) + "."
                                 : "[Export run] The player could not start: " + failure);
    });
    return true;
}

bool ExportRunner::RequestStop(std::string& outError)
{
    Status current = ReadStatus();
    if (!current.isRunning)
    {
        outError = "No run of an export is going.";
        return false;
    }
    if (current.isStopAsked)
    {
        return true;
    }

    stopAskedAt = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(statusMutex);
        status.isStopAsked = true;
    }
    LogService::Log("[Export run] Asking the player to quit.");

    {
        std::lock_guard<std::mutex> lock(statusMutex);
        if (endableProcessId > 0 && AskProcessToEnd(endableProcessId))
        {
            return true;
        }
    }

    // Windows, where a program with a window has no SIGTERM: its own quit
    // command, on a thread, since curl may take a moment.
    if (askThread.joinable())
    {
        askThread.join();
    }
    askThread = std::thread([this]()
    {
        AskToQuitByCommand();
    });
    return true;
}

void ExportRunner::AskToQuitByCommand()
{
    // Asked again until the player says it quits, it has gone, or the force
    // is due: a request may come before the player has the command, while it
    // loads (the answer then waits for its first frame, which the timeout
    // allows for), or while an agent holds its lock. curl exits 0 on any
    // answer, a 404 included, so the answer itself is read.
    std::string lastAnswer;
    while (true)
    {
        Status current = ReadStatus();
        double remainingSeconds = ForceAfterSeconds - SecondsSince(stopAskedAt);
        if (current.hasExited || remainingSeconds <= 0.0)
        {
            break;
        }
        // The port is known once Update has found the endpoint file.
        if (current.port > 0)
        {
            std::string output;
            int exitCode = 0;
            Process::Command quit;
            int waitSeconds = std::max(1, static_cast<int>(remainingSeconds));
            quit.arguments = {"curl", "-s", "--max-time", std::to_string(waitSeconds),
                              "-H", "X-Ghost-Agent: export-runner", "-H", "X-Ghost-Token: " + current.token, "-H",
                              "Content-Type: application/json", "-d", "{\"name\":\"quit\",\"args\":{}}",
                              "http://127.0.0.1:" + std::to_string(current.port) + "/command"};
            quit.readsStandardError = false;
            bool hasRun = Process::RunCapture(quit, output, exitCode);
            nlohmann::json answer = nlohmann::json::parse(output, nullptr, false);
            if (hasRun && exitCode == 0 && answer.is_object() && answer.value("ok", false))
            {
                return;
            }
            lastAnswer = !hasRun         ? "curl could not run: " + Process::LastStartFailure()
                         : exitCode != 0 ? "curl exited with " + std::to_string(exitCode)
                                         : output;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    if (!ReadStatus().hasExited && !lastAnswer.empty())
    {
        QueueLog("[Export run] The player never took its quit command; its last answer: " + lastAnswer);
    }
}

ExportRunner::Status ExportRunner::ReadStatus() const
{
    std::lock_guard<std::mutex> lock(statusMutex);
    return status;
}

std::string ExportRunner::LogFileOf(const std::string& dataDirectory)
{
    return (std::filesystem::path(dataDirectory) / "logs" / "engine_execution.log").string();
}

std::vector<std::string> ExportRunner::LastLogLines(const std::string& dataDirectory, size_t count)
{
    std::deque<std::string> kept;
    std::ifstream logFile(std::filesystem::path(LogFileOf(dataDirectory)));
    std::string line;
    while (std::getline(logFile, line))
    {
        kept.push_back(line);
        if (kept.size() > count)
        {
            kept.pop_front();
        }
    }
    return std::vector<std::string>(kept.begin(), kept.end());
}

int ExportRunner::CountSaves(const std::string& dataDirectory)
{
    int count = 0;
    std::error_code error;
    std::filesystem::path saves = std::filesystem::path(dataDirectory) / "saves";
    for (std::filesystem::recursive_directory_iterator iterator(saves, error), end; !error && iterator != end;
         iterator.increment(error))
    {
        if (iterator->is_regular_file(error))
        {
            ++count;
        }
    }
    return count;
}

void ExportRunner::FindEndpoint()
{
    // Known a moment after the start, from onStarted, and from nowhere else:
    // the file is looked for by the pid, never the pid by a file.
    long processId = ReadStatus().processId;
    if (processId <= 0)
    {
        return;
    }
    std::filesystem::path endpointPath = EndpointFileOf(processId);
    std::error_code error;
    std::filesystem::file_time_type writtenAt = std::filesystem::last_write_time(endpointPath, error);
    if (error || writtenAt < runBeganAt)
    {
        return;
    }
    std::ifstream endpointFile(endpointPath);
    nlohmann::json endpoint = nlohmann::json::parse(endpointFile, nullptr, false);
    if (!endpoint.is_object() || endpoint.value("kind", std::string()) != "player" ||
        endpoint.value("pid", 0L) != processId)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(statusMutex);
    status.port = endpoint.value("port", 0);
    status.token = endpoint.value("token", std::string());
    status.isListening = true;
}

bool ExportRunner::ForcePlayerToEnd()
{
    // Under the lock, which onExited takes before the pid can be anyone else's.
    std::lock_guard<std::mutex> lock(statusMutex);
    if (endableProcessId <= 0 || !ForceProcessToEnd(endableProcessId))
    {
        return false;
    }
    status.wasForced = true;
    return true;
}

void ExportRunner::JoinThreads()
{
    if (runThread.joinable())
    {
        runThread.join();
    }
    if (askThread.joinable())
    {
        askThread.join();
    }
}

void ExportRunner::QueueLog(const std::string& line)
{
    std::lock_guard<std::mutex> lock(logMutex);
    queuedLogLines.push_back(line);
}
