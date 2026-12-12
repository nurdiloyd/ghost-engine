#pragma once

#include <atomic>

// Whether the game in the viewport is running, whichever game that is.
//
// This is a PUBLICATION, not a control. GameHost owns the run and is its only
// writer; anything that wants to start or stop one calls GameHost, and anything
// that wants to know asks GameHost::IsRunning(). It used to be the control
// itself, which is how a Stop could be written here and never reach the restore
// it was supposed to mean.
//
// It survives as a flag for exactly one reader: Input's gate, which runs on
// every read of every key and deliberately includes no game header, so it can
// neither afford nor reach a service lookup. Defined in GameHost.cpp, with the
// run it reports.
extern std::atomic<bool> g_isPlaying;
