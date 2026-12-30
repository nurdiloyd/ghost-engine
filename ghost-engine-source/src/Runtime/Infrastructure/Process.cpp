#include "Infrastructure/Process.h"

#include "Infrastructure/ProcessPlatform.h"

namespace
{
    // Per thread: the builder's worker and the main thread may run commands
    // at the same time, and each asks about its own.
    thread_local std::string lastStartFailure;

    void TrimLineEnding(std::string& line)
    {
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
        {
            line.pop_back();
        }
    }
}

int Process::RunStreaming(const Command& command, const std::function<bool(const std::string& line)>& onLine)
{
    lastStartFailure.clear();
    ProcessPlatform::Running* running = ProcessPlatform::Start(command, lastStartFailure);
    if (running == nullptr)
    {
        return -1;
    }

    bool keepGoing = true;
    std::string pending;
    auto deliver = [&](std::string line)
    {
        TrimLineEnding(line);
        if (keepGoing && !onLine(line))
        {
            keepGoing = false;
            ProcessPlatform::Stop(*running);
        }
    };

    ProcessPlatform::ReadToEnd(*running, [&](const char* bytes, size_t count)
    {
        pending.append(bytes, count);
        size_t lineEnd = pending.find('\n');
        while (lineEnd != std::string::npos)
        {
            deliver(pending.substr(0, lineEnd));
            pending.erase(0, lineEnd + 1);
            lineEnd = pending.find('\n');
        }
    });

    // A last line with no newline after it is still a line.
    if (!pending.empty())
    {
        deliver(pending);
    }

    if (command.onExited)
    {
        ProcessPlatform::WaitForExit(*running);
        command.onExited();
    }
    int exitCode = ProcessPlatform::Finish(running);
    return keepGoing ? exitCode : -1;
}

long Process::StartFree(const Command& command)
{
    lastStartFailure.clear();
    return ProcessPlatform::StartFree(command, lastStartFailure);
}

void Process::ReapFreeProcesses()
{
    ProcessPlatform::ReapFreeProcesses();
}

bool Process::RunCapture(const Command& command, std::string& outOutput, int& outExitCode)
{
    outOutput.clear();
    outExitCode = -1;

    lastStartFailure.clear();
    ProcessPlatform::Running* running = ProcessPlatform::Start(command, lastStartFailure);
    if (running == nullptr)
    {
        return false;
    }

    ProcessPlatform::ReadToEnd(*running, [&](const char* bytes, size_t count)
    {
        outOutput.append(bytes, count);
    });

    outExitCode = ProcessPlatform::Finish(running);
    return true;
}

std::string Process::LastStartFailure()
{
    return lastStartFailure;
}
