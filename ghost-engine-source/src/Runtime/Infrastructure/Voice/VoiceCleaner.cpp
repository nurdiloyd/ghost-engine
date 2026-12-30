#include "Infrastructure/Voice/VoiceCleaner.h"
#include "Infrastructure/Voice/VoicePackets.h"

#include <opus.h>
#include <rnnoise.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

using namespace VoicePackets;

namespace
{
    // How a voice is sent: clear speech, some 3 KB a second, each packet with a
    // rough copy of the one before it for a line that loses some.
    constexpr int kBitsASecond = 24000;
    constexpr int kEffort = 5;
    constexpr int kLossExpectedPercent = 10;

    // The gate by voice: open once this many steps running are this surely
    // speech and louder than the room, shut once none was even likely for this
    // long.
    constexpr float kSurelySpeech = 0.75f;
    constexpr float kLikelySpeech = 0.4f;
    constexpr int kStepsToOpen = 3;
    constexpr int kStepsToShut = 40;
    constexpr float kQuietest = 0.0018f;
    // The key let go of a little early keeps the last word's end.
    constexpr int kStepsAfterKey = 15;
    // How many packets from before it opened go with it.
    constexpr int kPacketsBefore = 3;

    // The level speech is brought to, how far it is moved for it, and how fast,
    // a step: up over seconds, down at once a voice is too loud.
    constexpr float kSpeechLoudness = 0.1f;
    constexpr float kLeastGain = 0.25f;
    constexpr float kMostGain = 10.0f;
    constexpr float kGainUp = 1.006f;
    constexpr float kGainDown = 0.97f;
    // Where the loudest of it is bent rather than cut.
    constexpr float kBendFrom = 0.7f;

    // The echo: played louder than this it may be heard, at first taken to be
    // as loud as this beside it, and a voice goes through this many times over
    // it. The loudest of the last while beside the loudest played, since one
    // comes later than the other, and only once friends have been played for
    // longer than it can be late. Learnt down in half a second, up over one
    // from what is not over it, and hardly at all from what is: that is the
    // player speaking over a friend, or an echo far louder than was thought.
    constexpr float kFriendsHeardFrom = 0.004f;
    constexpr int kStepsLate = 30;
    constexpr int kStepsHeld = 20;
    constexpr float kHeldFade = 0.887f;
    constexpr float kEchoAtFirst = 0.5f;
    constexpr float kEchoLearntDown = 0.02f;
    constexpr float kEchoLearntUp = 0.008f;
    constexpr float kEchoLearntOver = 0.0004f;
    constexpr float kMostEcho = 2.0f;
    constexpr float kOverEcho = 2.0f;

    float LoudnessOf(const float* samples, int count)
    {
        double squares = 0.0;
        for (int index = 0; index < count; index++)
        {
            squares += static_cast<double>(samples[index]) * samples[index];
        }
        return static_cast<float>(std::sqrt(squares / std::max(count, 1)));
    }

    float Bent(float sample)
    {
        const float size = std::fabs(sample);
        if (size <= kBendFrom)
        {
            return sample;
        }
        const float room = 1.0f - kBendFrom;
        return std::copysign(kBendFrom + room * std::tanh((size - kBendFrom) / room), sample);
    }
}

struct VoiceCleaner::State
{
    DenoiseState* denoiser = nullptr;
    OpusEncoder* encoder = nullptr;
    Reading reading;

    // The packet being filled, and those before it, oldest first, for a gate
    // that opens on a word already begun.
    std::array<float, PacketSamples> filling = {};
    int filled = 0;
    std::vector<std::array<float, PacketSamples>> before;

    bool isOpen = false;
    bool isFirst = false;
    int surely = 0;
    int stepsSince = 0;
    std::uint16_t number = 0;
    // The loudest lately, how long it has been held, and for how long friends
    // have been played without a pause.
    float loudest = 0.0f;
    int loudestSince = 0;
    int friendsFor = 0;

    State()
    {
        denoiser = rnnoise_create(nullptr);
        int error = OPUS_OK;
        encoder = opus_encoder_create(SampleRate, 1, OPUS_APPLICATION_VOIP, &error);
        if (encoder != nullptr)
        {
            opus_encoder_ctl(encoder, OPUS_SET_BITRATE(kBitsASecond));
            opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(kEffort));
            opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
            opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1));
            opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(kLossExpectedPercent));
        }
        reading.echo = kEchoAtFirst;
    }

    ~State()
    {
        if (encoder != nullptr)
        {
            opus_encoder_destroy(encoder);
        }
        if (denoiser != nullptr)
        {
            rnnoise_destroy(denoiser);
        }
    }

    void Send(const std::array<float, PacketSamples>& samples, bool isLast, std::vector<std::string>& outPackets)
    {
        if (encoder == nullptr)
        {
            return;
        }
        if (isFirst)
        {
            opus_encoder_ctl(encoder, OPUS_RESET_STATE);
        }
        unsigned char coded[MostBytes - HeadBytes];
        const int size = opus_encode_float(encoder, samples.data(), PacketSamples, coded, static_cast<int>(sizeof(coded)));
        if (size <= 0)
        {
            return;
        }
        std::string packet;
        packet.reserve(HeadBytes + static_cast<size_t>(size));
        packet.push_back(static_cast<char>(number & 0xFFu));
        packet.push_back(static_cast<char>(number >> 8));
        packet.push_back(static_cast<char>((isFirst ? First : 0) | (isLast ? Last : 0)));
        packet.append(reinterpret_cast<const char*>(coded), static_cast<size_t>(size));
        outPackets.push_back(std::move(packet));
        number++;
        isFirst = false;
    }

    void Open(std::vector<std::string>& outPackets)
    {
        isOpen = true;
        isFirst = true;
        for (const std::array<float, PacketSamples>& packet : before)
        {
            Send(packet, false, outPackets);
        }
        before.clear();
    }
};

VoiceCleaner::VoiceCleaner() : state(std::make_unique<State>())
{
}

VoiceCleaner::~VoiceCleaner() = default;

const VoiceCleaner::Reading& VoiceCleaner::Now() const
{
    return state->reading;
}

void VoiceCleaner::Step(const float* samples, float friendsLoudness, Gate gate, bool isHeld,
                        std::vector<std::string>& outPackets)
{
    Reading& reading = state->reading;

    // RNNoise speaks of samples as 16-bit ones are, in floats.
    float clean[StepSamples];
    for (int index = 0; index < StepSamples; index++)
    {
        clean[index] = std::clamp(samples[index], -1.0f, 1.0f) * 32767.0f;
    }
    reading.speech = (state->denoiser != nullptr) ? rnnoise_process_frame(state->denoiser, clean, clean) : 1.0f;
    for (float& sample : clean)
    {
        sample /= 32767.0f;
    }
    reading.loudness = LoudnessOf(clean, StepSamples);

    // How much of the friends comes back, learnt while they are played.
    if (reading.loudness >= state->loudest)
    {
        state->loudest = reading.loudness;
        state->loudestSince = 0;
    }
    else if (++state->loudestSince > kStepsHeld)
    {
        state->loudest = std::max(reading.loudness, state->loudest * kHeldFade);
    }
    const bool areFriendsPlayed = friendsLoudness > kFriendsHeardFrom;
    const float echoAllowed = kOverEcho * reading.echo * friendsLoudness;
    const bool isOverEcho = !areFriendsPlayed || reading.loudness > echoAllowed;
    state->friendsFor = areFriendsPlayed ? state->friendsFor + 1 : 0;
    if (state->friendsFor > kStepsLate)
    {
        const float back = std::min(state->loudest / friendsLoudness, kMostEcho);
        const float learnt = (back < reading.echo)           ? kEchoLearntDown
                             : (state->loudest > echoAllowed) ? kEchoLearntOver
                                                              : kEchoLearntUp;
        reading.echo += (back - reading.echo) * learnt;
    }

    // The gate.
    bool isWanted = false;
    if (gate == Gate::Held)
    {
        state->stepsSince = isHeld ? 0 : state->stepsSince + 1;
        isWanted = isHeld || (state->isOpen && state->stepsSince <= kStepsAfterKey);
        state->surely = 0;
    }
    else
    {
        const bool isLoud = reading.loudness > kQuietest && isOverEcho;
        state->surely = (isLoud && reading.speech > kSurelySpeech) ? state->surely + 1 : 0;
        state->stepsSince = (isLoud && reading.speech > kLikelySpeech) ? 0 : state->stepsSince + 1;
        isWanted = state->isOpen ? state->stepsSince <= kStepsToShut : state->surely >= kStepsToOpen;
    }

    // One level for every voice, moved only by what is surely one.
    if (reading.speech > kSurelySpeech && reading.loudness > kQuietest && isOverEcho)
    {
        const float levelled = reading.loudness * reading.gain;
        reading.gain *= (levelled > 1.5f * kSpeechLoudness) ? kGainDown : (levelled < 0.7f * kSpeechLoudness) ? kGainUp : 1.0f;
        reading.gain = std::clamp(reading.gain, kLeastGain, kMostGain);
    }

    for (int index = 0; index < StepSamples; index++)
    {
        state->filling[static_cast<size_t>(state->filled + index)] = Bent(clean[index] * reading.gain);
    }
    state->filled += StepSamples;
    if (isWanted && !state->isOpen)
    {
        state->Open(outPackets);
    }
    if (state->filled >= PacketSamples)
    {
        state->filled = 0;
        if (state->isOpen)
        {
            state->Send(state->filling, !isWanted, outPackets);
            state->isOpen = isWanted;
        }
        else
        {
            state->before.push_back(state->filling);
            if (state->before.size() > static_cast<size_t>((gate == Gate::Held) ? 0 : kPacketsBefore))
            {
                state->before.erase(state->before.begin());
            }
        }
    }
    reading.isSpeaking = state->isOpen;
}

void VoiceCleaner::Finish(std::vector<std::string>& outPackets)
{
    if (state->isOpen)
    {
        std::fill(state->filling.begin() + state->filled, state->filling.end(), 0.0f);
        state->Send(state->filling, true, outPackets);
    }
    state->isOpen = false;
    state->filled = 0;
    state->surely = 0;
    state->before.clear();
    state->reading.isSpeaking = false;
}
