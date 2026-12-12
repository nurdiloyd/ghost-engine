#pragma once

// What the tabs ask of the system that the engine has no call for. It used to
// hold the window's handover from one tab's process to the next
// (editor-tabs.md M3: place, show in front, hide); a tab has no window to
// show now, the shell draws its picture (editor-tabs-shell.md), and what is
// left is telling one process from another.
namespace TabWindow
{
    // When a process was started, in milliseconds of the system's clock, or
    // 0 when it is not running or cannot be asked: what tells a record's
    // process from a later one that reused its id.
    long long ProcessStartMilliseconds(long processId);
}
