#pragma once
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/IAppContextUnit.h"
#include <cstdint>
#include <fstream>
#include <streambuf>
#include <iostream>
#include <ostream>
#include <string>
#include <vector>

// Writes every character to two buffers: the console's and the log file's.
// The file decides whether a write worked. A GUI-subsystem process — every
// Windows build, and a macOS app opened with `open` — has no console to write
// to, and a stream whose buffer reports one failure stops writing for good, so
// the console half failing must not take the log down with it.
class TeeBuffer : public std::streambuf {
public:
    TeeBuffer(std::streambuf* sb1, std::streambuf* sb2)
        : sb1(sb1), sb2(sb2) {}

protected:
    virtual int overflow(int c) override {
        if (c == EOF) {
            return !EOF;
        } else {
            int const r1 = sb1->sputc(c);
            int const r2 = sb2->sputc(c);
            if (c == '\n') {
                sb1->pubsync();
                sb2->pubsync();
            }
            (void)r1;
            return r2 == EOF ? EOF : c;
        }
    }
    // As overflow, the second buffer decides: a first one that cannot be
    // written any more (stdout piped to an editor that has gone,
    // drive-exports.md M2) must not mark the stream bad and stop the file.
    virtual int sync() override {
        int const r1 = sb1->pubsync();
        int const r2 = sb2->pubsync();
        (void)r1;
        return r2 == 0 ? 0 : -1;
    }
private:
    std::streambuf* sb1;
    std::streambuf* sb2;
};

// Collects what is written into whole lines for the log's memory
// (LogService::ReadLines); defined beside it.
class LogLineCollector;

class LogService : public IAppContextUnit {
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // A whole line at a time, from any thread: the agent server's and the
    // export's threads log beside the main one. Out of line, so there is one
    // lock in the runtime rather than one per image that includes this.
    static void Log(const std::string& message);
    // To std::cerr, which Bind tees into the log file as it does std::cout, so
    // an error reaches engine_execution.log like any other line.
    static void Error(const std::string& message);

    // The log's last lines are kept in memory as well as written, numbered as
    // engine_execution.log numbers them (the first line since Bind is 1), so
    // an agent can note where the log stands, act, and read what followed
    // (read_log, agent-tools.md M1). Everything written to std::cout and
    // std::cerr counts, not only what goes through Log and Error.
    struct Line
    {
        uint64_t number = 0;
        std::string text;
    };

    // How many lines are kept; older ones are let go.
    static constexpr size_t KeptLineCount = 4000;

    // The number of the last whole line written; 0 before the first.
    static uint64_t LastLineNumber();
    // The lowest number still kept; LastLineNumber() + 1 when none is.
    static uint64_t FirstKeptLineNumber();

    // Kept lines numbered above `afterLine` that contain `contains` (all when
    // it is empty): with `fromEnd`, the last `count` of them, otherwise the
    // first. `outMore` says whether more matched than were taken. Any thread.
    static std::vector<Line> ReadLines(uint64_t afterLine, size_t count, const std::string& contains, bool fromEnd,
                                       bool& outMore);

    // The file this process's log is written to: Constants::LogFile(), or,
    // when another process sharing the data folder writes that one,
    // "engine_execution-<pid>.log" beside it (editor-tabs.md M1). Empty
    // before Bind.
    static std::string FilePath();
    // The log of the run before this one, which Bind keeps under this name.
    static std::string PreviousFilePath();
private:
    std::ofstream logFile;
    TeeBuffer* teeBuf = nullptr;
    TeeBuffer* errorTeeBuf = nullptr;
    // Between each tee and the file: the line collector, then the file, so the
    // file still decides whether a write worked.
    TeeBuffer* fileTeeBuf = nullptr;
    TeeBuffer* errorFileTeeBuf = nullptr;
    LogLineCollector* lineCollector = nullptr;
    LogLineCollector* errorLineCollector = nullptr;
    std::streambuf* oldCoutBuf = nullptr;
    std::streambuf* oldCerrBuf = nullptr;
};
