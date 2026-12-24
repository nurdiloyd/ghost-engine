#include "LogService.h"
#include "Infrastructure/BootTrace.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/FileLock.h"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
    // The file this process writes its log to, chosen once at Bind.
    std::string& ChosenLogFile()
    {
        static std::string chosenLogFile;
        return chosenLogFile;
    }

    // What a sibling's log is called: "engine_execution-<pid>.log", beside the
    // first editor's own.
    const std::string kSiblingLogPrefix = "engine_execution-";

    // The log file for this process (editor-tabs.md M1). Several editors may
    // share one data folder: the first takes Constants::LogFile() and holds
    // its lock for as long as it runs, and every one that finds it held
    // writes a log of its own named for its process, so none truncates
    // another's. The logs of ended processes are removed on the way.
    std::string ChooseLogFile()
    {
        std::string sharedLog = Constants::LogFile();
        static FileLock sharedLogLock(sharedLog + ".lock");
        std::filesystem::path logDirectory = std::filesystem::path(sharedLog).parent_path();
        std::error_code error;
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(logDirectory, error))
        {
            std::string name = entry.path().filename().string();
            if (name.compare(0, kSiblingLogPrefix.size(), kSiblingLogPrefix) != 0 ||
                entry.path().extension() != ".log")
            {
                continue;
            }
            std::string processText = entry.path().stem().string().substr(kSiblingLogPrefix.size());
            if (processText.empty() || processText.size() > 9 ||
                processText.find_first_not_of("0123456789") != std::string::npos)
            {
                continue;
            }
            long owner = std::stol(processText);
            if (owner != ProcessId() && !IsProcessAlive(owner))
            {
                std::error_code removeError;
                std::filesystem::remove(entry.path(), removeError);
            }
        }
        if (sharedLogLock.TryLock())
        {
            return sharedLog;
        }
        return (logDirectory / (kSiblingLogPrefix + std::to_string(ProcessId()) + ".log")).string();
    }

    std::mutex& LineMutex()
    {
        static std::mutex lineMutex;
        return lineMutex;
    }

    // A line longer than this is kept cut short (the file has it whole): one
    // stray dump of a scene must not hold megabytes in memory.
    const size_t KeptLineLength = 4000;

    // The kept lines and the number of the last one. Its own lock rather than
    // LineMutex: what writes to std::cout and std::cerr directly never takes
    // that one.
    struct LineMemory
    {
        std::mutex mutex;
        std::deque<LogService::Line> lines;
        uint64_t lastNumber = 0;
    };

    LineMemory& Memory()
    {
        static LineMemory memory;
        return memory;
    }

    bool Matches(const LogService::Line& line, uint64_t afterLine, const std::string& contains)
    {
        return line.number > afterLine && (contains.empty() || line.text.find(contains) != std::string::npos);
    }
}

// One per stream (std::cout, std::cerr): what it is handed, gathered into
// whole lines and kept in the memory, each numbered as it ends. Its partial
// line is the stream's own, as unguarded as the stream's buffer is: two
// threads writing raw to one stream at once mix their characters in the file
// too, and LogService::Log never does.
class LogLineCollector : public std::streambuf
{
protected:
    int overflow(int character) override
    {
        if (character == EOF)
        {
            return 0;
        }
        if (character == '\n')
        {
            Keep();
        }
        else if (character != '\r' && partialLine.size() < KeptLineLength)
        {
            partialLine += static_cast<char>(character);
        }
        return character;
    }

private:
    void Keep()
    {
        LineMemory& memory = Memory();
        std::lock_guard<std::mutex> lock(memory.mutex);
        ++memory.lastNumber;
        memory.lines.push_back({memory.lastNumber, partialLine});
        while (memory.lines.size() > LogService::KeptLineCount)
        {
            memory.lines.pop_front();
        }
        partialLine.clear();
    }

    std::string partialLine;
};

uint64_t LogService::LastLineNumber()
{
    LineMemory& memory = Memory();
    std::lock_guard<std::mutex> lock(memory.mutex);
    return memory.lastNumber;
}

uint64_t LogService::FirstKeptLineNumber()
{
    LineMemory& memory = Memory();
    std::lock_guard<std::mutex> lock(memory.mutex);
    return memory.lines.empty() ? memory.lastNumber + 1 : memory.lines.front().number;
}

std::vector<LogService::Line> LogService::ReadLines(uint64_t afterLine, size_t count, const std::string& contains,
                                                    bool fromEnd, bool& outMore)
{
    LineMemory& memory = Memory();
    std::lock_guard<std::mutex> lock(memory.mutex);

    std::vector<Line> taken;
    outMore = false;
    if (fromEnd)
    {
        for (auto line = memory.lines.rbegin(); line != memory.lines.rend() && line->number > afterLine; ++line)
        {
            if (!Matches(*line, afterLine, contains))
            {
                continue;
            }
            if (taken.size() == count)
            {
                outMore = true;
                break;
            }
            taken.push_back(*line);
        }
        std::reverse(taken.begin(), taken.end());
        return taken;
    }

    for (const Line& line : memory.lines)
    {
        if (!Matches(line, afterLine, contains))
        {
            continue;
        }
        if (taken.size() == count)
        {
            outMore = true;
            break;
        }
        taken.push_back(line);
    }
    return taken;
}

void LogService::Log(const std::string& message)
{
    std::lock_guard<std::mutex> lock(LineMutex());
    std::cout << BootTrace::Prefix() << message << std::endl;
}

void LogService::Error(const std::string& message)
{
    std::lock_guard<std::mutex> lock(LineMutex());
    std::cerr << message << std::endl;
}

std::string LogService::FilePath()
{
    return ChosenLogFile();
}

std::string LogService::PreviousFilePath()
{
    std::filesystem::path previous = std::filesystem::u8path(ChosenLogFile());
    previous.replace_extension(".previous.txt");
    return previous.u8string();
}

void LogService::Bind() {
    ChosenLogFile() = ChooseLogFile();
    // The run's before this one, kept under another name: a crash report names
    // the log, and the start after the crash used to write over it.
    {
        std::error_code keepError;
        const std::filesystem::path log = std::filesystem::u8path(ChosenLogFile());
        if (std::filesystem::is_regular_file(log, keepError))
        {
            std::filesystem::rename(log, std::filesystem::u8path(PreviousFilePath()), keepError);
        }
    }
    logFile.open(std::filesystem::u8path(ChosenLogFile()), std::ios::out | std::ios::trunc);
    if (logFile.is_open()) {
        // The collector first and the file second: TeeBuffer goes by its
        // second buffer, so the file still decides whether a write worked.
        lineCollector = new LogLineCollector();
        fileTeeBuf = new TeeBuffer(lineCollector, logFile.rdbuf());
        teeBuf = new TeeBuffer(std::cout.rdbuf(), fileTeeBuf);
        oldCoutBuf = std::cout.rdbuf(teeBuf);
        // Errors too: LogService::Error, and whatever writes to std::cerr
        // directly (the editor's GUI, which knows nothing of the engine's log).
        errorLineCollector = new LogLineCollector();
        errorFileTeeBuf = new TeeBuffer(errorLineCollector, logFile.rdbuf());
        errorTeeBuf = new TeeBuffer(std::cerr.rdbuf(), errorFileTeeBuf);
        oldCerrBuf = std::cerr.rdbuf(errorTeeBuf);
        
        LogService::Log("========================================");
        LogService::Log(" Ghost Engine Pipeline MVP Booted ");
        LogService::Log(" Ghost Engine Booted. Waiting for AI Network Injection...");
        LogService::Log("========================================");
        
        LogService::Log("[LogService] Logging pipeline initiated.");
#ifdef _WIN32
        // 65001 when the executable's manifest made the process UTF-8; any
        // other value means narrow paths cannot hold every character a user's
        // name or a project's may have (windows-port.md D10).
        LogService::Log("[LogService] GetACP " + std::to_string(GetACP()));
#endif
    } else {
        std::cerr << "[LogService] Failed to open engine_execution.log for writing!\n";
    }
}

void LogService::Update() {
    // Logging is strictly event/stream based, no per-frame updates needed.
}

void LogService::Shutdown() {
    LogService::Log("[LogService] Shutting down logging pipeline...");
    if (oldCoutBuf) {
        std::cout.rdbuf(oldCoutBuf); // Restore standard output
    }
    if (oldCerrBuf) {
        std::cerr.rdbuf(oldCerrBuf);
    }
    if (teeBuf) {
        delete teeBuf;
        teeBuf = nullptr;
    }
    if (errorTeeBuf) {
        delete errorTeeBuf;
        errorTeeBuf = nullptr;
    }
    // What the tees wrote through, once nothing writes to them any more. The
    // kept lines stay: they are the memory's, not the collectors'.
    delete fileTeeBuf;
    fileTeeBuf = nullptr;
    delete errorFileTeeBuf;
    errorFileTeeBuf = nullptr;
    delete lineCollector;
    lineCollector = nullptr;
    delete errorLineCollector;
    errorLineCollector = nullptr;
    if (logFile.is_open()) {
        logFile.close();
    }
}
