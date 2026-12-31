#pragma once

#include <memory>
#include <string>
#include <vector>

// A microphone's sound made into packets of a voice (VoicePackets), and into
// nothing while nobody speaks: what is no voice taken out of it (RNNoise), the
// friends' own voices coming back off the speakers held back, every
// voice made like the others in level and tone (VoiceEvener), and what is left put into Opus.
//
// A gate decides what goes. By voice it opens where speech is surely heard and
// stays open over the pauses inside a sentence; what was said just before it
// opened goes too, so that a word keeps its first letter. Held, it is open
// while the player's key is, and speech is not asked about.
//
// THE ECHO. A player with speakers and an open microphone would send their
// friends back to themselves. Taking an echo out of a voice asks how late and
// how changed it comes, on every machine another; here it is only held back:
// how loud the friends come back beside how loud they are played is learnt
// while they speak, and while they do, the gate asks for a voice well over it.
// With headphones nothing comes back, that is learnt too, and both may speak at
// once.
//
// No thread and no device of its own: VoiceService feeds it on its worker, and
// voice_selftest from numbers.
class VoiceCleaner
{
public:
    enum class Gate
    {
        ByVoice,
        Held
    };

    struct Reading
    {
        // Whether it goes to the others now.
        bool isSpeaking = false;
        // How surely the last 10 ms were speech, 0 to 1.
        float speech = 0.0f;
        // How loud they were with the noise taken out, before they were
        // made like the others, and what makes them so (VoiceEvener).
        float loudness = 0.0f;
        float gain = 1.0f;
        float lowDecibels = 0.0f;
        float highDecibels = 0.0f;
        // How much of what the friends are played at comes back.
        float echo = 0.0f;
    };

    VoiceCleaner();
    ~VoiceCleaner();
    VoiceCleaner(const VoiceCleaner&) = delete;
    VoiceCleaner& operator=(const VoiceCleaner&) = delete;

    // The next 10 ms (VoicePackets::StepSamples, -1 to 1), with how loud the
    // friends have been played just now and whether the key is held. The packets
    // it makes are added to `outPackets`.
    void Step(const float* samples, float friendsLoudness, Gate gate, bool isHeld, std::vector<std::string>& outPackets);

    // The microphone is shut: a talk that was going on is over.
    void Finish(std::vector<std::string>& outPackets);

    const Reading& Now() const;

private:
    struct State;
    std::unique_ptr<State> state;
};
