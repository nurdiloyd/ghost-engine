#include "Infrastructure/Voice/VoiceReceiver.h"
#include "Infrastructure/Voice/VoicePackets.h"

#include <opus.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

using namespace VoicePackets;

namespace
{
    // How many packets are kept before a talk begins, at the least and the
    // most, and after how many played with none missed one fewer is.
    constexpr int kFewestKept = 3;
    constexpr int kMostKept = 12;
    constexpr int kCalmPackets = 500;
    // So many over what is kept are too many.
    constexpr int kPileOver = 4;
    // A packet that does not come is waited for this long, guessed at
    // meanwhile; the talk is over then.
    constexpr int kMostGuessed = 10;
    // The first packets of a talk that will never be as many as are kept, a
    // word cut short on the line, are played after this many packets' time.
    constexpr int kLongestHeld = 15;

    constexpr float kMostLoudness = 4.0f;
    // How far loudness goes toward what it was set to, a sample.
    constexpr float kGlide = 1.0f / (0.02f * SampleRate);
    constexpr float kBendFrom = 0.75f;
    // How long what was played may still come back into a microphone: the
    // loudest of this long and of as long before it, then fading by this much a
    // second.
    constexpr float kEchoHeldSeconds = 0.15f;
    constexpr float kEchoFadeASecond = 12.0f;

    struct Packet
    {
        std::uint16_t number = 0;
        std::uint8_t flags = 0;
        std::uint16_t size = 0;
        unsigned char bytes[MostBytes] = {};
    };

    // How far one number is past another, over the turn from 65535 to 0.
    int Past(std::uint16_t number, std::uint16_t other)
    {
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(number - other));
    }
}

struct VoiceReceiver::State
{
    // From the main thread to the audio thread: written at `written`, read at
    // `taken`, one side each.
    static constexpr std::uint32_t RingPackets = 64;
    std::array<Packet, RingPackets> ring;
    std::atomic<std::uint32_t> written{0};
    std::atomic<std::uint32_t> taken{0};

    std::atomic<float> loudnessAsked{1.0f};
    std::atomic<bool> isSpeaking{false};
    std::atomic<float> loudnessNow{0.0f};
    std::atomic<std::uint32_t> arrived{0};
    std::atomic<std::uint32_t> repaired{0};
    std::atomic<std::uint32_t> guessed{0};
    std::atomic<std::uint32_t> late{0};
    std::atomic<std::uint32_t> squeezed{0};
    std::atomic<int> waiting{0};
    std::atomic<int> kept{kFewestKept};

    // The audio thread's own from here. The packets to be played, each in the
    // place its number has.
    static constexpr int Places = 64;
    std::array<Packet, Places> places;
    std::array<bool, Places> isThere = {};
    OpusDecoder* decoder = nullptr;
    bool isPlaying = false;
    std::uint16_t next = 0;
    // The talk's end, once its last packet is here.
    bool isEndKnown = false;
    std::uint16_t end = 0;
    int heldFor = 0;
    int guessedRunning = 0;
    int calm = 0;

    std::array<float, PacketSamples> sound = {};
    int soundAt = PacketSamples;
    float loudness = 1.0f;
    float echo = 0.0f;
    float echoLoudest = 0.0f;
    float echoLoudestBefore = 0.0f;
    float echoFor = 0.0f;

    State()
    {
        int error = OPUS_OK;
        decoder = opus_decoder_create(SampleRate, 1, &error);
    }

    ~State()
    {
        if (decoder != nullptr)
        {
            opus_decoder_destroy(decoder);
        }
    }

    size_t PlaceOf(std::uint16_t number) const
    {
        return number % static_cast<std::uint16_t>(Places);
    }

    bool Has(std::uint16_t number) const
    {
        return isThere[PlaceOf(number)] && places[PlaceOf(number)].number == number;
    }

    int CountWaiting() const
    {
        return static_cast<int>(std::count(isThere.begin(), isThere.end(), true));
    }

    void Clear()
    {
        isThere.fill(false);
        isEndKnown = false;
        heldFor = 0;
        guessedRunning = 0;
    }

    // What has arrived, put in its place.
    void TakeIn()
    {
        const std::uint32_t upTo = written.load(std::memory_order_acquire);
        std::uint32_t at = taken.load(std::memory_order_relaxed);
        for (; at != upTo; at++)
        {
            const Packet& packet = ring[at % RingPackets];
            const bool isNewTalk = (packet.flags & First) != 0;
            if (isPlaying && !isNewTalk && Past(packet.number, next) < 0)
            {
                late.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            // Past what there are places for, or counted from the start again:
            // whatever was before it is long gone.
            if (isPlaying && (std::abs(Past(packet.number, next)) >= Places || Past(packet.number, next) < 0))
            {
                isPlaying = false;
                Clear();
            }
            const size_t place = PlaceOf(packet.number);
            places[place] = packet;
            isThere[place] = true;
            if ((packet.flags & Last) != 0)
            {
                isEndKnown = true;
                end = packet.number;
            }
        }
        taken.store(at, std::memory_order_release);
    }

    // The earliest of what waits.
    bool FindFirst(std::uint16_t& outNumber) const
    {
        bool isFound = false;
        for (size_t place = 0; place < places.size(); place++)
        {
            if (isThere[place] && (!isFound || Past(places[place].number, outNumber) < 0))
            {
                outNumber = places[place].number;
                isFound = true;
            }
        }
        return isFound;
    }

    int Decode(const Packet* packet, bool isCopy, float* outSamples)
    {
        if (decoder == nullptr)
        {
            return 0;
        }
        return opus_decode_float(decoder, (packet != nullptr) ? packet->bytes : nullptr,
                                 (packet != nullptr) ? packet->size : 0, outSamples, PacketSamples, isCopy ? 1 : 0);
    }

    // The next packet's sound into `outSamples`; false once the talk is over.
    bool Play(float* outSamples)
    {
        int samples = 0;
        if (Has(next))
        {
            Packet& packet = places[PlaceOf(next)];
            samples = Decode(&packet, false, outSamples);
            isThere[PlaceOf(next)] = false;
            const bool isLast = isEndKnown && next == end;
            next++;
            guessedRunning = 0;
            if (isLast)
            {
                isEndKnown = false;
                isPlaying = false;
            }
        }
        else if (isEndKnown && Past(end, next) < 0)
        {
            isEndKnown = false;
            isPlaying = false;
        }
        else if (CountWaiting() > 0)
        {
            // Lost: others from after it are here.
            const std::uint16_t after = static_cast<std::uint16_t>(next + 1);
            const bool hasCopy = Has(after);
            samples = Decode(hasCopy ? &places[PlaceOf(after)] : nullptr, hasCopy, outSamples);
            (hasCopy ? repaired : guessed).fetch_add(1, std::memory_order_relaxed);
            next++;
            // Nothing for this long: from the earliest that is here, anew.
            guessedRunning = hasCopy ? 0 : guessedRunning + 1;
            isPlaying = guessedRunning <= kMostGuessed;
        }
        else
        {
            // Late: guessed at while it is waited for, and one more is kept
            // from here on.
            if (guessedRunning == 0)
            {
                kept.store(std::min(kept.load(std::memory_order_relaxed) + 1, kMostKept), std::memory_order_relaxed);
                calm = 0;
            }
            guessedRunning++;
            if (guessedRunning > kMostGuessed)
            {
                isPlaying = false;
            }
            else
            {
                samples = Decode(nullptr, false, outSamples);
                guessed.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (samples < PacketSamples)
        {
            std::fill(outSamples + std::max(samples, 0), outSamples + PacketSamples, 0.0f);
        }
        return isPlaying;
    }

    // Another 20 ms into `sound`.
    void Advance()
    {
        TakeIn();
        soundAt = 0;
        if (!isPlaying)
        {
            std::uint16_t first = 0;
            const int count = CountWaiting();
            const bool isBegun = FindFirst(first);
            heldFor = isBegun ? heldFor + 1 : 0;
            if (!isBegun || (count < kept.load(std::memory_order_relaxed) && !isEndKnown && heldFor < kLongestHeld))
            {
                sound.fill(0.0f);
                waiting.store(count, std::memory_order_relaxed);
                return;
            }
            heldFor = 0;
            next = first;
            guessedRunning = 0;
            isPlaying = true;
            if (decoder != nullptr)
            {
                opus_decoder_ctl(decoder, OPUS_RESET_STATE);
            }
        }
        bool isOn = Play(sound.data());
        if (isOn && ++calm >= kCalmPackets)
        {
            kept.store(std::max(kept.load(std::memory_order_relaxed) - 1, kFewestKept), std::memory_order_relaxed);
            calm = 0;
        }
        // Too many wait: the next one laid into this one, the first going as
        // it comes.
        if (isOn && CountWaiting() > kept.load(std::memory_order_relaxed) + kPileOver)
        {
            std::array<float, PacketSamples> following;
            isOn = Play(following.data());
            for (int index = 0; index < PacketSamples; index++)
            {
                const float share = static_cast<float>(index) / PacketSamples;
                sound[static_cast<size_t>(index)] +=
                    (following[static_cast<size_t>(index)] - sound[static_cast<size_t>(index)]) * share;
            }
            squeezed.fetch_add(1, std::memory_order_relaxed);
        }
        isSpeaking.store(isOn, std::memory_order_relaxed);
        waiting.store(CountWaiting(), std::memory_order_relaxed);
    }
};

VoiceReceiver::VoiceReceiver() : state(std::make_unique<State>())
{
}

VoiceReceiver::~VoiceReceiver() = default;

bool VoiceReceiver::Take(const std::string& bytes)
{
    if (bytes.size() <= HeadBytes || bytes.size() > MostBytes)
    {
        return false;
    }
    const std::uint32_t at = state->written.load(std::memory_order_relaxed);
    if (at - state->taken.load(std::memory_order_acquire) >= State::RingPackets)
    {
        // Nobody plays it: what is missed is made up for as if it were lost.
        return true;
    }
    Packet& packet = state->ring[at % State::RingPackets];
    packet.number = static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[0]) |
                                               (static_cast<unsigned char>(bytes[1]) << 8));
    packet.flags = static_cast<std::uint8_t>(bytes[2]);
    packet.size = static_cast<std::uint16_t>(bytes.size() - HeadBytes);
    std::memcpy(packet.bytes, bytes.data() + HeadBytes, packet.size);
    state->written.store(at + 1, std::memory_order_release);
    state->arrived.fetch_add(1, std::memory_order_relaxed);
    return true;
}

void VoiceReceiver::SetLoudness(float loudness)
{
    state->loudnessAsked.store(std::clamp(loudness, 0.0f, kMostLoudness), std::memory_order_relaxed);
}

bool VoiceReceiver::IsSpeaking() const
{
    return state->isSpeaking.load(std::memory_order_relaxed);
}

float VoiceReceiver::LoudnessNow() const
{
    return state->loudnessNow.load(std::memory_order_relaxed);
}

VoiceReceiver::Stats VoiceReceiver::ReadStats() const
{
    Stats stats;
    stats.arrived = state->arrived.load(std::memory_order_relaxed);
    stats.repaired = state->repaired.load(std::memory_order_relaxed);
    stats.guessed = state->guessed.load(std::memory_order_relaxed);
    stats.late = state->late.load(std::memory_order_relaxed);
    stats.squeezed = state->squeezed.load(std::memory_order_relaxed);
    stats.waiting = state->waiting.load(std::memory_order_relaxed);
    stats.kept = state->kept.load(std::memory_order_relaxed);
    return stats;
}

void VoiceReceiver::Read(float* samples, int frameCount)
{
    const float loudnessAsked = state->loudnessAsked.load(std::memory_order_relaxed);
    double squares = 0.0;
    for (int index = 0; index < frameCount; index++)
    {
        if (state->soundAt >= PacketSamples)
        {
            state->Advance();
        }
        const float voice = state->sound[static_cast<size_t>(state->soundAt)];
        state->soundAt++;
        state->loudness += std::clamp(loudnessAsked - state->loudness, -kGlide, kGlide);
        float heard = voice * state->loudness;
        const float size = std::fabs(heard);
        if (size > kBendFrom)
        {
            const float room = 1.0f - kBendFrom;
            heard = std::copysign(kBendFrom + room * std::tanh((size - kBendFrom) / room), heard);
        }
        samples[index] = heard;
        squares += static_cast<double>(heard) * heard;
    }
    // Held a while, since what the speakers play is in the microphone late.
    const float seconds = static_cast<float>(frameCount) / SampleRate;
    const float loudnessOfThis = static_cast<float>(std::sqrt(squares / std::max(frameCount, 1)));
    state->echoFor += seconds;
    if (state->echoFor > kEchoHeldSeconds)
    {
        state->echoFor = 0.0f;
        state->echoLoudestBefore = state->echoLoudest;
        state->echoLoudest = 0.0f;
    }
    state->echoLoudest = std::max(state->echoLoudest, loudnessOfThis);
    state->echo = std::max({state->echoLoudest, state->echoLoudestBefore,
                            state->echo * std::exp(-kEchoFadeASecond * seconds)});
    state->loudnessNow.store(state->echo, std::memory_order_relaxed);
}
