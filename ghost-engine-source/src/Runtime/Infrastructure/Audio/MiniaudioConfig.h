#pragma once

// The one place miniaudio is configured, so that every translation unit that
// touches it — the implementation and AudioService — agrees on which half of
// the library exists. Mismatched feature macros across TUs are a link-time
// mystery nobody should have to solve twice.
//
// What is kept: the playback device, the decoders (wav, flac, mp3, vorbis) and
// the high-level half — the engine, its node graph and its resource manager —
// which mixes, spatialises and streams (sands-engine.md E8). What is cut is
// what no game here does: encoding, and miniaudio's own waveform generators
// (a game synthesises its clips itself).
//
// On Windows nothing is linked for it (miniaudio loads its backends itself),
// MA_NO_RUNTIME_LINKING is never defined (it would turn every backend off), and
// opening the device at AudioService::Bind makes the MAIN thread a
// multi-threaded COM apartment (windows-port.md D8). So a shell call made on
// the main thread uses an API that needs no COM (SHFileOperationW for the
// Recycle Bin), and a worker that needs COM makes a single-threaded apartment
// of its own and leaves it (the export's reveal).
#define MA_NO_ENCODING
#define MA_NO_GENERATION

#include <miniaudio.h>
