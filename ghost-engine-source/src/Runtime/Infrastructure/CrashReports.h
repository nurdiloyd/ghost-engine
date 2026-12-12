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
//                                         exception's code and address, the
//                                         module it was in and how far into
//                                         it, and where the log is;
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

    // The reports' .txt files in `folder`, the newest first.
    std::vector<std::string> List(const std::string& folder);

    // A fault made on purpose, for checking that a report is written: a
    // write through a null pointer. Does not return.
    [[noreturn]] void FaultForTest();

    constexpr int KeptReports = 10;
}
