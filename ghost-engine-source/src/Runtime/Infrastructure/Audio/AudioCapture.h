#pragma once

#include <cstdint>
#include <vector>

// THE MIX, CAUGHT FOR A RECORDING (screen-recording.md M3): what the audio
// engine sends to the device, taken on the audio thread as it is made, after
// it is measured and before the mute fades it (AudioService's MeasureOutput),
// so a recording has the game's sound whether or not the editor is muted.
//
// One producer and one consumer, and no lock between them: the audio thread
// writes blocks into a ring of fixed size, which never allocates or waits, and
// the recorder's encoder thread reads them. A block the ring has no room for
// is dropped and counted, never waited for, and the frames after it keep their
// place in time, so a gap is a gap and not a shift.
//
// A capture is a SESSION: Begin starts one and End stops it, on the main
// thread. A block carries its session, so one written by a callback that was
// already running when a session ended is not read by the next.
//
// Stereo float frames at AudioService::SampleRate. A file-level state rather
// than a member of AudioService, whose header game modules compile against.
class AudioCapture
{
public:
    static constexpr int Channels = 2;

    // Starts a session from the next block the engine mixes; its id, never 0.
    // Main thread.
    static uint32_t Begin();
    // Stops it: no block after this one is written. Main thread.
    static void End();

    // The mix's next `frameCount` frames, interleaved. Audio thread only.
    static void Write(const float* frames, uint64_t frameCount);

    // The next block of `session`, oldest first: its first frame's place in
    // the session (0 is the first frame mixed after Begin) and its frames,
    // interleaved, into `outSamples`. False when there is none yet. Blocks of
    // another session are passed over. One consumer thread.
    static bool Read(uint32_t session, uint64_t& outStartFrame, std::vector<float>& outSamples);

    // Frames of the current session dropped because the ring was full.
    static uint64_t DroppedFrames();
};
