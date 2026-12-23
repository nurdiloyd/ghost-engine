#pragma once

#include <string>
#include <vector>

// What a game leaves behind when it dies of a fault (sands-engine.md E11):
// a report in a folder of its data, for the player to send and the developer
// to open. On Windows an exception nothing handled, an abort, a pure call
// and the C runtime's invalid parameter each write two files there,
//
//     crash-<UTC date>-<time>-<pid>.dmp   a minidump: every thread's stack
//                                         and the modules, no heap, a few
//                                         hundred kilobytes, opened by
//                                         Visual Studio or WinDbg beside the
//                                         build's .pdb files;
//     crash-<UTC date>-<time>-<pid>.txt   what it was in words: the
//                                         application and its version, the
//                                         exception's code and address (a C++
//                                         exception's own words), the module
//                                         it was in and how far into it, the
//                                         machine (NoteFact), and where the
//                                         log is;
//
// and the process then ends as it would have. Nothing is sent anywhere: the
// files stay on the player's disk. Elsewhere this does nothing: macOS writes
// its own report of a crashed application.
namespace CrashReports
{
    // Takes the process's last-chance handlers. `folder` is made if it is
    // not there and keeps its newest `KeptReports` reports; `application`
    // and `version` go into a report's words, with `logPath`, the file the
    // log is written to. Once, early, from the main thread.
    void Install(const std::string& folder, const std::string& application, const std::string& version,
                 const std::string& logPath);

    // A line about the machine or the run that a report should have ("GPU",
    // "NVIDIA GeForce RTX 5080, driver 610.42"), written into every report from
    // here on; said again under the same name it is written over. Kept in room
    // made beforehand, so that writing it takes nothing from a broken process.
    void NoteFact(const std::string& name, const std::string& value);

    // At a start: the log of the run that left the newest report, kept beside
    // it as "<report>.log.txt", so the report and what led to it go together.
    // `previousLogPath` is that run's log (LogService::PreviousFilePath); one
    // whose last line is far from the report's time is another run's and is
    // left. True when it was kept.
    bool KeepLogOfLast(const std::string& folder, const std::string& previousLogPath);

    // The report the run before this one left, its .txt's path, once
    // KeepLogOfLast has found it to be that run's: what a game can say on its
    // title. Empty where that run ended as it should.
    const std::string& ReportOfLastRun();

    // The reports' .txt files in `folder`, the newest first.
    std::vector<std::string> List(const std::string& folder);

    // A fault made on purpose, for checking that a report is written: a
    // write through a null pointer. Does not return.
    [[noreturn]] void FaultForTest();

    constexpr int KeptReports = 10;
}
