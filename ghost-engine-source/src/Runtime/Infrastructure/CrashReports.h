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
// and the process then ends as it would have. One that stands still is not
// dead: while no frame is drawn for a while a watcher writes the same two files
// as hang-<...>, and the process goes on if it can. Nothing here sends them: the
// files stay on the player's disk until ReportSender is asked to. Elsewhere this
// does nothing: macOS writes its own report of a crashed application.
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
    // Every one noted so far, "name: value" each, for what a game writes of a
    // machine itself.
    std::vector<std::string> Facts();

    // At a start: the log of the run that left the newest report, kept beside
    // it as "<report>.log.txt", so the report and what led to it go together.
    // `previousLogPath` is that run's log (Constants::LogFile until LogService
    // is bound, LogService::PreviousFilePath after); one
    // whose last line is far from the report's time is another run's and is
    // left. True when it was kept.
    bool KeepLogOfLast(const std::string& folder, const std::string& previousLogPath);

    // Watches the main thread from one of its own: when it has said NoteFrame
    // and then not again for `seconds`, and its window answers nobody either
    // (one being dragged draws no frame, and answers), where it stands is
    // written, a report as a crash's. Twice a run at the most. `window` is the
    // system's handle of it, or null.
    void WatchFrames(void* window, int seconds);
    // The main thread's, each frame drawn.
    void NoteFrame();
    // At the end of a run that ended as it should: the watcher joined, and the
    // reports it wrote marked as of a game that went on.
    void StopWatching();

    // Whether the run that left the report died before it had a picture of the
    // game's to show, by the "Stage" fact the player notes: such a game may
    // never reach the title it would be asked on.
    bool DiedStarting(const std::string& reportPath);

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
