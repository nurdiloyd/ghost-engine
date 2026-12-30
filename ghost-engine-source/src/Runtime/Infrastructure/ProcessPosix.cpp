// The POSIX half of Process: posix_spawnp, a pipe, waitpid and SIGTERM.
// Compiled on every platform but Windows, which builds ProcessWin32.cpp
// instead; the engine's CMakeLists picks one (windows-port.md D5 and D11).

#include "Infrastructure/ProcessPlatform.h"
#include <algorithm>
#include <mutex>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <vector>

extern char** environ;

struct ProcessPlatform::Running
{
    pid_t child = 0;
    int readDescriptor = -1;
};

namespace
{
    // This process's environment with the command's overrides laid over it,
    // as "NAME=value" strings. Only built when there are overrides.
    std::vector<std::string> EnvironmentWithOverrides(const Process::Command& command)
    {
        std::vector<std::string> variables;
        for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry)
        {
            std::string variable(*entry);
            std::string name = variable.substr(0, variable.find('='));
            bool overridden = false;
            for (const auto& replacement : command.environmentOverrides)
            {
                if (replacement.first == name)
                {
                    overridden = true;
                    break;
                }
            }
            if (!overridden)
            {
                variables.push_back(variable);
            }
        }
        for (const auto& replacement : command.environmentOverrides)
        {
            if (!replacement.second.empty())
            {
                variables.push_back(replacement.first + "=" + replacement.second);
            }
        }
        return variables;
    }
}

// Starts the command with its output on a pipe. On success the child's pid
// and the pipe's read end, which the caller reads to the end and closes.
ProcessPlatform::Running* ProcessPlatform::Start(const Process::Command& command, std::string& outFailure)
{
    if (command.arguments.empty())
    {
        outFailure = "no program was named";
        return nullptr;
    }

    int pipeDescriptors[2];
    if (pipe(pipeDescriptors) != 0)
    {
        outFailure = std::string("could not open a pipe: ") + std::strerror(errno);
        return nullptr;
    }

    posix_spawn_file_actions_t fileActions;
    posix_spawn_file_actions_init(&fileActions);
    if (!command.workingDirectory.empty())
    {
        // macOS 26's spelling, which every build runs on (photoreal.md D9);
        // the _np one it replaced is deprecated there.
        posix_spawn_file_actions_addchdir(&fileActions, command.workingDirectory.c_str());
    }
    posix_spawn_file_actions_adddup2(&fileActions, pipeDescriptors[1], STDOUT_FILENO);
    if (command.readsStandardError)
    {
        posix_spawn_file_actions_adddup2(&fileActions, pipeDescriptors[1], STDERR_FILENO);
    }
    posix_spawn_file_actions_addclose(&fileActions, pipeDescriptors[0]);
    posix_spawn_file_actions_addclose(&fileActions, pipeDescriptors[1]);
    posix_spawn_file_actions_addopen(&fileActions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);

    // The child gets the descriptors named above and no other. Without this
    // it inherits every one the editor has open, among them the write end of
    // another child's pipe when two threads start programs at once (the
    // project builder's compiles, parallel-project-builds.md M1): that pipe
    // then reaches its end only when both children have exited, and its
    // reader waits for a program it never started.
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif

    std::vector<char*> argv;
    argv.reserve(command.arguments.size() + 1);
    for (const std::string& argument : command.arguments)
    {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);

    // The environment as it is, unless the command lays variables over it.
    std::vector<std::string> variables;
    std::vector<char*> environment;
    char** environmentToPass = environ;
    if (!command.environmentOverrides.empty())
    {
        variables = EnvironmentWithOverrides(command);
        for (std::string& variable : variables)
        {
            environment.push_back(const_cast<char*>(variable.c_str()));
        }
        environment.push_back(nullptr);
        environmentToPass = environment.data();
    }

    pid_t child = 0;
    int spawnResult = posix_spawnp(&child, argv[0], &fileActions, &attributes, argv.data(), environmentToPass);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&fileActions);

    // The parent never writes. Its copy of the write end has to go now, or
    // reading would never see the end of the output.
    close(pipeDescriptors[1]);

    if (spawnResult != 0)
    {
        close(pipeDescriptors[0]);
        outFailure = command.arguments[0] + ": " + std::strerror(spawnResult);
        return nullptr;
    }

    Running* running = new Running();
    running->child = child;
    running->readDescriptor = pipeDescriptors[0];
    if (command.onStarted)
    {
        command.onStarted(static_cast<long>(child));
    }
    return running;
}

// Reads the pipe to its end, a chunk at a time.
namespace
{
    std::mutex& FreeProcessMutex()
    {
        static std::mutex freeProcessMutex;
        return freeProcessMutex;
    }

    std::vector<pid_t>& FreeProcesses()
    {
        static std::vector<pid_t> freeProcesses;
        return freeProcesses;
    }
}

long ProcessPlatform::StartFree(const Process::Command& command, std::string& outFailure)
{
    if (command.arguments.empty())
    {
        outFailure = "no program was named";
        return 0;
    }
    posix_spawn_file_actions_t fileActions;
    posix_spawn_file_actions_init(&fileActions);
    if (!command.workingDirectory.empty())
    {
        posix_spawn_file_actions_addchdir(&fileActions, command.workingDirectory.c_str());
    }
    posix_spawn_file_actions_addopen(&fileActions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fileActions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fileActions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    short spawnFlags = POSIX_SPAWN_CLOEXEC_DEFAULT;
#ifdef POSIX_SPAWN_SETSID
    spawnFlags |= POSIX_SPAWN_SETSID;
#endif
    posix_spawnattr_setflags(&attributes, spawnFlags);

    std::vector<char*> argv;
    for (const std::string& argument : command.arguments)
    {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);

    std::vector<std::string> variables;
    std::vector<char*> environment;
    char** environmentToPass = environ;
    if (!command.environmentOverrides.empty())
    {
        variables = EnvironmentWithOverrides(command);
        for (const std::string& variable : variables)
        {
            environment.push_back(const_cast<char*>(variable.c_str()));
        }
        environment.push_back(nullptr);
        environmentToPass = environment.data();
    }

    pid_t child = 0;
    int spawnResult = posix_spawnp(&child, argv[0], &fileActions, &attributes, argv.data(), environmentToPass);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&fileActions);
    if (spawnResult != 0)
    {
        outFailure = command.arguments[0] + " could not be started: " + std::strerror(spawnResult);
        return 0;
    }
    std::lock_guard<std::mutex> lock(FreeProcessMutex());
    FreeProcesses().push_back(child);
    return static_cast<long>(child);
}

void ProcessPlatform::ReapFreeProcesses()
{
    std::lock_guard<std::mutex> lock(FreeProcessMutex());
    std::vector<pid_t>& processes = FreeProcesses();
    processes.erase(std::remove_if(processes.begin(), processes.end(),
                                   [](pid_t process)
                                   {
                                       int status = 0;
                                       return waitpid(process, &status, WNOHANG) == process;
                                   }),
                    processes.end());
}

void ProcessPlatform::ReadToEnd(Running& running, const std::function<void(const char* bytes, size_t count)>& onBytes)
{
    char buffer[4096];
    while (true)
    {
        ssize_t bytesRead = read(running.readDescriptor, buffer, sizeof(buffer));
        if (bytesRead < 0 && errno == EINTR)
        {
            continue;
        }
        if (bytesRead <= 0)
        {
            break;
        }
        onBytes(buffer, static_cast<size_t>(bytesRead));
    }
    close(running.readDescriptor);
    running.readDescriptor = -1;
}

void ProcessPlatform::Stop(Running& running)
{
    kill(running.child, SIGTERM);
}

void ProcessPlatform::WaitForExit(Running& running)
{
    // WNOWAIT leaves it a zombie, which keeps its id until Finish reaps it.
    siginfo_t information = {};
    while (waitid(P_PID, static_cast<id_t>(running.child), &information, WEXITED | WNOWAIT) < 0 && errno == EINTR)
    {
    }
}

int ProcessPlatform::Finish(Running* running)
{
    pid_t child = running->child;
    if (running->readDescriptor >= 0)
    {
        close(running->readDescriptor);
    }
    delete running;

    int status = 0;
    while (waitpid(child, &status, 0) < 0)
    {
        if (errno != EINTR)
        {
            return -1;
        }
    }

    if (WIFEXITED(status))
    {
        return WEXITSTATUS(status);
    }
    return -1;
}
