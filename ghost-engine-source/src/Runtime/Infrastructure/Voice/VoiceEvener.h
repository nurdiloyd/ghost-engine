#pragma once

#include <memory>

// Every voice made as loud as the others and of a like tone, whatever
// microphone it came by (VoiceCleaner, after the noise is out of it):
//
//   its tone, what is under a voice taken off, and a microphone that is far too
//   boomy, thin, dull or sharp brought some of the way to how speech is on the
//   whole. A voice that is only its own is left as it is;
//   its level, one for all, found in the first words and followed since;
//   and inside a sentence a shout brought down toward the rest.
//
// All of it is learnt from what is surely the player's speech.
class VoiceEvener
{
public:
    struct Reading
    {
        // What brings it to the level, and how far its low and its high end
        // are moved, in decibels.
        float gain = 1.0f;
        float lowDecibels = 0.0f;
        float highDecibels = 0.0f;
    };

    VoiceEvener();
    ~VoiceEvener();
    VoiceEvener(const VoiceEvener&) = delete;
    VoiceEvener& operator=(const VoiceEvener&) = delete;

    // The next 10 ms (VoicePackets::StepSamples), evened in place; `isSpeech`
    // when it is surely the player's own voice.
    void Step(float* samples, bool isSpeech);

    const Reading& Now() const;

private:
    struct State;
    std::unique_ptr<State> state;
};
