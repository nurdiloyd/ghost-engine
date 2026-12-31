#pragma once

#include <chrono>
#include <functional>
#include <string>

// What a shipped game asks of the system it runs on, besides its window:
// Windows' own, each doing nothing elsewhere. Main thread only.
namespace PlayerSystem
{
    // Once, before the window is made. Over a window whose thread has taken no
    // event for five seconds Windows lays one of its own, at the latest when
    // it is clicked, greyed and called "Not Responding", and offers to close
    // the game. Behind the splash a single GL call may wait longer than that
    // for the driver, which compiles a first start's programs under a lock of
    // its own, and nothing said between two calls helps there
    // (NoteResponsive): this process's window is never covered. It holds for
    // the whole run, since Windows has no way back: a game that stands still
    // for good is closed from the taskbar or the Task Manager, and leaves its
    // report (CrashReports::WatchFrames).
    void KeepWindowUncovered();

    // Said while the main thread is long at something and takes no events (a
    // first start's programs): the system counts the window as answering from
    // here on again. No event is taken or handed on.
    void NoteResponsive();

    // Called when the session ends under the game (the computer shut down or
    // restarted, the user signed out), before the system ends the process: the
    // last chance to write the game. `nativeWindow` is the bridge's.
    void WatchSessionEnd(void* nativeWindow, std::function<void()> onSessionEnding);

    // Waits until then, to a tenth of a millisecond or so, the processor at
    // rest for all but the last half of one.
    void WaitUntil(std::chrono::steady_clock::time_point when);

    // Keeps the display from sleeping while a game is played on a pad, which
    // the system does not count as the user being there. Said each frame; it
    // asks the system only when the answer changes.
    void KeepDisplayAwake(bool isAwake);

    // The machine in words, for a crash report: the system's version, the
    // processor and its threads, the memory.
    std::string SystemVersion();
    std::string Processor();
    std::string Memory();
}
