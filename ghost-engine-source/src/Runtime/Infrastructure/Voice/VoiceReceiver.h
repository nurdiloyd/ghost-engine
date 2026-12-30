#pragma once
#include "Infrastructure/Audio/AudioStream.h"

#include <cstdint>
#include <memory>
#include <string>

// One friend's voice as it comes off a line, made into sound: packets
// (VoicePackets) taken as they arrive, late, twice, out of order or not at all,
// and played one after another at the pace they were spoken.
//
// It keeps a few before it begins, 60 ms, and more on a line that comes in
// heaps. One that was lost is made from the copy of it the next one carries, or
// guessed from what was heard before; one that is only late is waited for, a
// little, and from then on one more is kept. What piles up is caught up with by
// laying two packets into one.
//
// Between near and far it is two sounds: the voice itself, and the same through
// a radio: narrow, a little torn, with a hiss under it and a click as it is let
// go (SetRadio).
//
// THREADING. Take, SetLoudness, SetRadio and the readings are the main
// thread's; Read, the audio thread's, decodes there, so that a frame that takes
// its time is not heard. Between them is a ring no side waits at.
class VoiceReceiver : public AudioStream
{
public:
    struct Stats
    {
        // Packets that arrived, played from the copy in the next one, guessed,
        // come too late to be played, and laid two into one.
        std::uint32_t arrived = 0;
        std::uint32_t repaired = 0;
        std::uint32_t guessed = 0;
        std::uint32_t late = 0;
        std::uint32_t squeezed = 0;
        // How many wait to be played, and how many are kept waiting before a
        // talk begins.
        int waiting = 0;
        int kept = 0;
    };

    VoiceReceiver();
    ~VoiceReceiver() override;

    // A packet as VoiceService made it on its speaker's machine. False for one
    // that is none.
    bool Take(const std::string& packet);

    // How loud it is heard, 0 to 4, and how much of it is by radio, 0 to 1:
    // each glides to it.
    void SetLoudness(float loudness);
    void SetRadio(float share);

    // Whether it is speaking, from its first packet played to its last, and how
    // loud it has been played just now: what may come back into a microphone
    // (VoiceCleaner).
    bool IsSpeaking() const;
    float LoudnessNow() const;
    Stats ReadStats() const;

    void Read(float* samples, int frameCount) override;

private:
    struct State;
    std::unique_ptr<State> state;
};
