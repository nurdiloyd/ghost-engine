#pragma once
#include "Infrastructure/GhostApi.h"

// A sound made as it is heard, which AudioService plays (StartStream): asked on
// the audio thread for each stretch of it, with no end of its own. Somebody's
// voice off a line is one (VoiceReceiver). Mono, at AudioStream::SampleRate.
//
// Read never waits, allocates or logs: a frame it is late for is a gap everyone
// hears, in every sound.
class GHOST_API AudioStream
{
public:
    static constexpr unsigned int SampleRate = 48000;

    virtual ~AudioStream() = default;

    // The next `frameCount` samples, every one written, silence included.
    // Audio thread only.
    virtual void Read(float* samples, int frameCount) = 0;
};
