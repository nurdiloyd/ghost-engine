#include "Infrastructure/Voice/VoiceEvener.h"
#include "Infrastructure/Voice/VoicePackets.h"

#include <algorithm>
#include <cmath>

using namespace VoicePackets;

namespace
{
    constexpr float kPi = 3.14159265f;
    constexpr float kNothing = 1.0e-10f;

    // Under a voice there is only the desk, the breath and the hum.
    constexpr float kVoiceFromHertz = 80.0f;

    // The tone: three bands of a voice, and how loud the lower and the upper
    // are beside the middle in speech on the whole. This far off is a voice's
    // own; of what is past it so much is taken back, and no more than the most.
    constexpr float kLowToHertz = 400.0f;
    constexpr float kMiddleToHertz = 2000.0f;
    constexpr float kHighFromHertz = 2500.0f;
    constexpr float kHighToHertz = 7000.0f;
    constexpr float kLowBesideMiddle = 3.5f;
    constexpr float kHighBesideMiddle = -12.0f;
    constexpr float kOwnDecibels = 2.5f;
    constexpr float kTakenBack = 0.9f;
    constexpr float kMostDecibels = 9.0f;
    constexpr float kLowShelfHertz = 420.0f;
    constexpr float kHighShelfHertz = 2300.0f;
    // Over so many steps of speech, and moved by so much a step.
    constexpr int kToneAfter = 100;
    constexpr float kToneOver = 500.0f;
    constexpr float kToneStep = 0.05f;

    // The level: as an ear has it, to which the upper end is louder. A guess
    // after a fifth of a second of speech, sure over the first one, and
    // followed from then on.
    constexpr float kEarShelfHertz = 1700.0f;
    constexpr float kEarShelfDecibels = 4.0f;
    constexpr float kSpeechLoudness = 0.15f;
    constexpr int kLevelAfter = 20;
    constexpr float kLevelOver = 90.0f;
    constexpr float kLeastGain = 0.1f;
    constexpr float kMostGain = 25.0f;
    constexpr float kGainGlide = 0.08f;

    // The shout: what is this much over the level is brought down to a third of
    // what it is over it, at once, and let go of slowly.
    constexpr float kShoutFrom = 1.1f;
    constexpr float kShoutPower = -2.0f / 3.0f;
    constexpr float kShoutTakenSeconds = 0.006f;
    constexpr float kShoutLeftSeconds = 0.18f;

    float DecibelsOf(float energy)
    {
        return 10.0f * std::log10(std::max(energy, kNothing));
    }

    // A second-order filter (the audio cookbook's).
    struct Filter
    {
        enum class Kind
        {
            LowPass,
            HighPass,
            LowShelf,
            HighShelf
        };

        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float first = 0.0f, second = 0.0f;

        Filter(Kind kind, float hertz, float decibels = 0.0f)
        {
            Set(kind, hertz, decibels);
        }

        void Set(Kind kind, float hertz, float decibels)
        {
            const float turn = 2.0f * kPi * hertz / static_cast<float>(SampleRate);
            const float cosine = std::cos(turn);
            const float alpha = std::sin(turn) / (2.0f * 0.7071f);
            if (kind == Kind::LowPass || kind == Kind::HighPass)
            {
                const bool isLow = kind == Kind::LowPass;
                const float whole = 1.0f + alpha;
                const float edge = isLow ? (1.0f - cosine) : (1.0f + cosine);
                b0 = 0.5f * edge / whole;
                b1 = (isLow ? edge : -edge) / whole;
                b2 = b0;
                a1 = -2.0f * cosine / whole;
                a2 = (1.0f - alpha) / whole;
                return;
            }
            // The high shelf is the low one with its cosine turned over.
            const float side = (kind == Kind::LowShelf) ? 1.0f : -1.0f;
            const float size = std::pow(10.0f, decibels / 40.0f);
            const float bent = 2.0f * std::sqrt(size) * alpha;
            const float turned = side * cosine;
            const float whole = (size + 1.0f) + (size - 1.0f) * turned + bent;
            b0 = size * ((size + 1.0f) - (size - 1.0f) * turned + bent) / whole;
            b1 = side * 2.0f * size * ((size - 1.0f) - (size + 1.0f) * turned) / whole;
            b2 = size * ((size + 1.0f) - (size - 1.0f) * turned - bent) / whole;
            a1 = side * -2.0f * ((size - 1.0f) + (size + 1.0f) * turned) / whole;
            a2 = ((size + 1.0f) + (size - 1.0f) * turned - bent) / whole;
        }

        float Through(float sample)
        {
            const float out = b0 * sample + first;
            first = b1 * sample - a1 * out + second;
            second = b2 * sample - a2 * out;
            return out;
        }
    };

    // The mean of what it is given: of all of it at first, of the last `over`
    // or so after.
    struct Mean
    {
        float value = 0.0f;
        int count = 0;

        void Add(float next, float over)
        {
            count++;
            value += (next - value) / std::min(static_cast<float>(count), over);
        }
    };
}

struct VoiceEvener::State
{
    Reading reading;

    Filter underVoice{Filter::Kind::HighPass, kVoiceFromHertz};
    Filter lowTo{Filter::Kind::LowPass, kLowToHertz};
    Filter middleFrom{Filter::Kind::HighPass, kLowToHertz};
    Filter middleTo{Filter::Kind::LowPass, kMiddleToHertz};
    Filter highFrom{Filter::Kind::HighPass, kHighFromHertz};
    Filter highTo{Filter::Kind::LowPass, kHighToHertz};
    Filter lowShelf{Filter::Kind::LowShelf, kLowShelfHertz};
    Filter highShelf{Filter::Kind::HighShelf, kHighShelfHertz};
    Filter ear{Filter::Kind::HighShelf, kEarShelfHertz, kEarShelfDecibels};
    Filter shoutEar{Filter::Kind::HighShelf, kEarShelfHertz, kEarShelfDecibels};

    Mean low;
    Mean middle;
    Mean high;
    Mean level;
    float shout = 0.0f;

    // Toward how far a band is to be moved.
    static void Follow(float& decibels, const Mean& band, const Mean& middle, float besideMiddle)
    {
        const float off = DecibelsOf(band.value) - DecibelsOf(middle.value) - besideMiddle;
        const float past = std::copysign(std::max(std::fabs(off) - kOwnDecibels, 0.0f), off);
        const float wanted = std::clamp(-kTakenBack * past, -kMostDecibels, kMostDecibels);
        decibels += std::clamp(wanted - decibels, -kToneStep, kToneStep);
    }
};

VoiceEvener::VoiceEvener() : state(std::make_unique<State>())
{
}

VoiceEvener::~VoiceEvener() = default;

const VoiceEvener::Reading& VoiceEvener::Now() const
{
    return state->reading;
}

void VoiceEvener::Step(float* samples, bool isSpeech)
{
    Reading& reading = state->reading;
    float lowSquares = 0.0f;
    float middleSquares = 0.0f;
    float highSquares = 0.0f;
    float squares = 0.0f;
    for (int index = 0; index < StepSamples; index++)
    {
        float& sample = samples[index];
        sample = state->underVoice.Through(sample);
        const float low = state->lowTo.Through(sample);
        const float middle = state->middleTo.Through(state->middleFrom.Through(sample));
        const float high = state->highTo.Through(state->highFrom.Through(sample));
        lowSquares += low * low;
        middleSquares += middle * middle;
        highSquares += high * high;
        sample = state->highShelf.Through(state->lowShelf.Through(sample));
        const float heard = state->ear.Through(sample);
        squares += heard * heard;
    }

    float gainTo = reading.gain;
    if (isSpeech)
    {
        state->low.Add(lowSquares / StepSamples, kToneOver);
        state->middle.Add(middleSquares / StepSamples, kToneOver);
        state->high.Add(highSquares / StepSamples, kToneOver);
        if (state->middle.count > kToneAfter)
        {
            State::Follow(reading.lowDecibels, state->low, state->middle, kLowBesideMiddle);
            State::Follow(reading.highDecibels, state->high, state->middle, kHighBesideMiddle);
            state->lowShelf.Set(Filter::Kind::LowShelf, kLowShelfHertz, reading.lowDecibels);
            state->highShelf.Set(Filter::Kind::HighShelf, kHighShelfHertz, reading.highDecibels);
        }
        state->level.Add(squares / StepSamples, kLevelOver);
        if (state->level.count >= kLevelAfter)
        {
            const float wanted =
                std::clamp(kSpeechLoudness / std::sqrt(std::max(state->level.value, kNothing)), kLeastGain, kMostGain);
            gainTo *= std::pow(wanted / reading.gain, kGainGlide);
        }
    }

    const float taken = 1.0f - std::exp(-1.0f / (kShoutTakenSeconds * SampleRate));
    const float left = 1.0f - std::exp(-1.0f / (kShoutLeftSeconds * SampleRate));
    const float shoutFrom = kShoutFrom * kSpeechLoudness;
    for (int index = 0; index < StepSamples; index++)
    {
        const float share = static_cast<float>(index + 1) / StepSamples;
        const float levelled = samples[index] * (reading.gain + (gainTo - reading.gain) * share);
        const float heard = state->shoutEar.Through(levelled);
        const float square = heard * heard;
        state->shout += (square - state->shout) * ((square > state->shout) ? taken : left);
        const float over = std::sqrt(state->shout) / shoutFrom;
        samples[index] = levelled * ((over > 1.0f) ? std::pow(over, kShoutPower) : 1.0f);
    }
    reading.gain = gainTo;
}
