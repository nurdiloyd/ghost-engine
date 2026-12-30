#pragma once

#include <cstddef>
#include <cstdint>

// What a voice is on a line: a packet for each 20 ms of it, made by
// VoiceCleaner, read by VoiceReceiver and bytes to everyone between. Two are
// its number, counted on from talk to talk, the low byte first, one its flags,
// and the rest Opus's.
namespace VoicePackets
{
    // Everything here is worked at Opus's and RNNoise's own rate.
    constexpr int SampleRate = 48000;
    // What the cleaning takes at once, 10 ms, and what a packet holds, 20.
    constexpr int StepSamples = 480;
    constexpr int PacketSamples = 960;
    constexpr int PacketMilliseconds = 20;

    constexpr std::size_t HeadBytes = 3;
    // A talk's first packet and its last: what comes after a silence is
    // another talk, and begins from nothing.
    constexpr std::uint8_t First = 1;
    constexpr std::uint8_t Last = 2;
    // The longest one made or taken; one of speech is about sixty.
    constexpr std::size_t MostBytes = 400;
}
