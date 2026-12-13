#pragma once

#include "Infrastructure/GhostApi.h"

#include <string>

// THE START'S TRACE (editor-tabs-shell.md, Log 2026-12-13: what a tab costs). With
// GHOST_BOOT_TRACE=1, every line logged before the first frame is swapped
// begins with the milliseconds since the process was created, and each
// service's Bind is logged as it ends, so the log reads as the start's
// timeline. Off, it costs a flag read a line. Main thread, but Log's prefix,
// which only reads the clock.
namespace BootTrace
{
    GHOST_API bool IsOn();
    // Milliseconds since this process was created (Windows), or since the
    // first call (elsewhere).
    GHOST_API double MillisecondsSinceStart();
    // main()'s first line: when it was reached, logged once the log is up.
    GHOST_API void NoteMain();
    // A service's Bind ended (ServiceLocator::BindAll).
    GHOST_API void NoteBound(const char* serviceName);
    // A step that logs nothing of its own.
    GHOST_API void Note(const std::string& step);
    // The first frame was swapped: the trace ends.
    GHOST_API void Finish();
    // The prefix Log gives a line while the trace runs, else empty.
    GHOST_API std::string Prefix();
}
