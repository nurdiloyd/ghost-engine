#include "Contexts/Contexts.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Infrastructure/Audio/MiniaudioConfig.h"
#include "Infrastructure/Voice/VoiceCleaner.h"
#include "Infrastructure/Voice/VoicePackets.h"
#include "Infrastructure/Voice/VoiceReceiver.h"
#include "Infrastructure/Voice/VoiceService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// What a voice is tried by with nobody speaking: get_state's voice, voice_try,
// which puts a file's sound in the microphone's place, and voice_selftest, which
// takes speech through the cleaning, a line that loses, delays and shuffles, and
// the receiver, and measures what comes out.

using namespace VoicePackets;

namespace
{
#ifdef GHOST_DEBUG_HOOKS
    // The same numbers every time.
    struct Chance
    {
        std::uint32_t state = 0x9E3779B9u;
        float Next()
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return static_cast<float>(state >> 8) / 16777216.0f;
        }
    };

    float LoudnessOf(const float* samples, size_t count)
    {
        double squares = 0.0;
        for (size_t index = 0; index < count; index++)
        {
            squares += static_cast<double>(samples[index]) * samples[index];
        }
        return static_cast<float>(std::sqrt(squares / static_cast<double>(std::max<size_t>(count, 1))));
    }

    bool ReadSound(const std::string& path, std::vector<float>& outSamples)
    {
        ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, SampleRate);
        ma_uint64 frameCount = 0;
        void* frames = nullptr;
        if (path.empty() || ma_decode_file(path.c_str(), &config, &frameCount, &frames) != MA_SUCCESS)
        {
            return false;
        }
        outSamples.assign(static_cast<const float*>(frames), static_cast<const float*>(frames) + frameCount);
        ma_free(frames, nullptr);
        return outSamples.size() >= static_cast<size_t>(SampleRate);
    }

    // The sound sent: each packet and the step it was made at.
    struct Sent
    {
        std::vector<std::pair<int, std::string>> packets;
        int steps = 0;
        int stepsSpeaking = 0;
        float gain = 1.0f;
        float echo = 0.0f;
        float SpeakingShare() const { return static_cast<float>(stepsSpeaking) / static_cast<float>(std::max(steps, 1)); }
    };

    Sent SendThrough(VoiceCleaner& cleaner, const std::vector<float>& sound, const std::vector<float>* friendsLoudness)
    {
        Sent sent;
        std::vector<std::string> made;
        for (size_t at = 0; at + StepSamples <= sound.size(); at += StepSamples)
        {
            made.clear();
            const float friends = (friendsLoudness != nullptr)
                                      ? (*friendsLoudness)[std::min(friendsLoudness->size() - 1, at / StepSamples)]
                                      : 0.0f;
            cleaner.Step(sound.data() + at, friends, VoiceCleaner::Gate::ByVoice, false, made);
            for (std::string& packet : made)
            {
                sent.packets.push_back({sent.steps, std::move(packet)});
            }
            sent.stepsSpeaking += cleaner.Now().isSpeaking ? 1 : 0;
            sent.steps++;
        }
        sent.gain = cleaner.Now().gain;
        sent.echo = cleaner.Now().echo;
        return sent;
    }

    // What a receiver plays of it over a line that loses this share and is late
    // by up to this many steps, each packet by its own.
    std::vector<float> HearThrough(VoiceReceiver& receiver, const Sent& sent, float loss, int mostLate, Chance& chance)
    {
        std::multimap<int, const std::string*> line;
        for (const std::pair<int, std::string>& packet : sent.packets)
        {
            if (chance.Next() >= loss)
            {
                line.insert({packet.first + static_cast<int>(chance.Next() * static_cast<float>(mostLate + 1)),
                             &packet.second});
            }
        }
        std::vector<float> heard;
        heard.resize(static_cast<size_t>(sent.steps + 60) * StepSamples);
        auto coming = line.begin();
        for (int step = 0; step < sent.steps + 60; step++)
        {
            for (; coming != line.end() && coming->first <= step; ++coming)
            {
                receiver.Take(*coming->second);
            }
            receiver.Read(heard.data() + static_cast<size_t>(step) * StepSamples, StepSamples);
        }
        return heard;
    }

    // How alike two sounds' loudness runs, 10 ms by 10 ms, at the delay that
    // suits them best: 1 where one is the other, a little later.
    float Likeness(const std::vector<float>& said, const std::vector<float>& heard, int& outLateSteps)
    {
        std::vector<float> first;
        std::vector<float> second;
        for (size_t at = 0; at + StepSamples <= said.size(); at += StepSamples)
        {
            first.push_back(LoudnessOf(said.data() + at, StepSamples));
        }
        for (size_t at = 0; at + StepSamples <= heard.size(); at += StepSamples)
        {
            second.push_back(LoudnessOf(heard.data() + at, StepSamples));
        }
        float best = 0.0f;
        for (int late = 0; late < 50; late++)
        {
            double product = 0.0;
            double firstSquares = 0.0;
            double secondSquares = 0.0;
            for (size_t index = 0; index < first.size() && index + static_cast<size_t>(late) < second.size(); index++)
            {
                const double one = first[index];
                const double other = second[index + static_cast<size_t>(late)];
                product += one * other;
                firstSquares += one * one;
                secondSquares += other * other;
            }
            const float likeness = static_cast<float>(product / std::sqrt(std::max(firstSquares * secondSquares, 1e-12)));
            if (likeness > best)
            {
                best = likeness;
                outLateSteps = late;
            }
        }
        return best;
    }

    nlohmann::json StatsOf(const VoiceReceiver& receiver)
    {
        const VoiceReceiver::Stats stats = receiver.ReadStats();
        return {{"arrived", stats.arrived}, {"repaired", stats.repaired}, {"guessed", stats.guessed},
                {"late", stats.late},       {"squeezed", stats.squeezed}, {"kept", stats.kept},
                {"waiting", stats.waiting}};
    }

    nlohmann::json TestVoice(const std::vector<float>& speech, const std::vector<float>& other)
    {
        nlohmann::json answer;
        Chance chance;

        // Speech over good and bad lines.
        VoiceCleaner cleaner;
        const Sent sent = SendThrough(cleaner, speech, nullptr);
        size_t bytes = 0;
        for (const std::pair<int, std::string>& packet : sent.packets)
        {
            bytes += packet.second.size();
        }
        answer["speech"] = {{"seconds", static_cast<double>(speech.size()) / SampleRate},
                            {"sentShare", sent.SpeakingShare()},
                            {"packets", sent.packets.size()},
                            {"bytesAPacket", static_cast<double>(bytes) / static_cast<double>(std::max<size_t>(sent.packets.size(), 1))},
                            {"gain", sent.gain},
                            {"loudness", LoudnessOf(speech.data(), speech.size())}};
        struct LineTried
        {
            const char* name;
            float loss;
            int mostLate;
        };
        const LineTried lines[] = {{"good", 0.0f, 0},
                                   {"losing", 0.1f, 2},
                                   {"shaking", 0.02f, 12}};
        for (const LineTried& line : lines)
        {
            VoiceReceiver receiver;
            const std::vector<float> heard = HearThrough(receiver, sent, line.loss, line.mostLate, chance);
            int lateSteps = 0;
            const float likeness = Likeness(speech, heard, lateSteps);
            float peak = 0.0f;
            for (float sample : heard)
            {
                peak = std::max(peak, std::fabs(sample));
            }
            answer["lines"][line.name] = {{"likeness", likeness},
                                          {"lateMilliseconds", lateSteps * 10},
                                          {"loudness", LoudnessOf(heard.data(), heard.size())},
                                          {"peak", peak},
                                          {"receiver", StatsOf(receiver)}};
        }

        // The same speech by other microphones, far off and far too loud: each
        // is to come out as loud as the good line's, from its first words on.
        const std::pair<const char*, float> microphones[] = {{"far", 0.05f}, {"loud", 4.0f}};
        for (const std::pair<const char*, float>& microphone : microphones)
        {
            std::vector<float> taken = speech;
            for (float& sample : taken)
            {
                sample = std::clamp(sample * microphone.second, -1.0f, 1.0f);
            }
            VoiceCleaner evened;
            const Sent fromIt = SendThrough(evened, taken, nullptr);
            VoiceReceiver receiver;
            const std::vector<float> heard = HearThrough(receiver, fromIt, 0.0f, 0, chance);
            answer["microphones"][microphone.first] = {
                {"loudness", LoudnessOf(heard.data(), heard.size())},
                {"loudnessAtFirst", LoudnessOf(heard.data(), std::min<size_t>(heard.size(), 3 * SampleRate))},
                {"gain", fromIt.gain},
                {"sentShare", fromIt.SpeakingShare()}};
        }

        // A room with nobody speaking: a fan, and keys struck six a second.
        std::vector<float> room(static_cast<size_t>(SampleRate) * 10);
        float fan = 0.0f;
        for (size_t index = 0; index < room.size(); index++)
        {
            fan += (chance.Next() * 2.0f - 1.0f - fan) * 0.05f;
            const size_t sinceKey = index % (SampleRate / 6);
            const float key = std::exp(-static_cast<float>(sinceKey) / 300.0f) * 0.3f;
            room[index] = 0.08f * fan + key * (chance.Next() * 2.0f - 1.0f);
        }
        VoiceCleaner roomCleaner;
        const Sent fromRoom = SendThrough(roomCleaner, room, nullptr);
        answer["room"] = {{"loudness", LoudnessOf(room.data(), room.size())}, {"sentShare", fromRoom.SpeakingShare()}};

        // A friend on the speakers, 90 ms late and a third as loud, first with
        // nobody else speaking and then with this player over them; and the
        // same with headphones, where nothing comes back.
        // How loud the friend is played is what a receiver says of it.
        std::vector<float> loudness;
        VoiceReceiver played;
        std::vector<float> friendly;
        {
            size_t next = 0;
            for (int step = 0; step < sent.steps; step++)
            {
                for (; next < sent.packets.size() && sent.packets[next].first <= step; next++)
                {
                    played.Take(sent.packets[next].second);
                }
                friendly.resize(friendly.size() + StepSamples);
                played.Read(friendly.data() + friendly.size() - StepSamples, StepSamples);
                loudness.push_back(played.LoudnessNow());
            }
        }
        auto mixed = [&friendly, &other](float echo, float own)
        {
            const size_t late = static_cast<size_t>(SampleRate) * 90 / 1000;
            std::vector<float> sound(friendly.size());
            for (size_t index = 0; index < sound.size(); index++)
            {
                sound[index] = ((index >= late) ? friendly[index - late] * echo : 0.0f) +
                               own * (other.empty() ? 0.0f : other[index % other.size()]);
            }
            return sound;
        };
        const std::vector<float> echoes[] = {mixed(0.33f, 0.0f), mixed(0.9f, 0.0f), mixed(0.33f, 1.0f), mixed(0.0f, 1.0f)};
        const char* const names[] = {"echoAlone", "loudEchoAlone", "overEcho", "withHeadphones"};
        for (int index = 0; index < 4; index++)
        {
            VoiceCleaner echoCleaner;
            const Sent fromSpeakers = SendThrough(echoCleaner, echoes[index], &loudness);
            answer["echo"][names[index]] = {{"sentShare", fromSpeakers.SpeakingShare()}, {"echoLearnt", fromSpeakers.echo}};
        }
        VoiceCleaner alone;
        answer["echo"]["ownSpeechAlone"] = {{"sentShare", SendThrough(alone, mixed(0.0f, 1.0f), nullptr).SpeakingShare()}};

        // What no VoiceCleaner made, and what one did with a byte changed: heard
        // as anything, never louder than whole, and over when it stops coming.
        VoiceReceiver fuzzed;
        float loudest = 0.0f;
        bool isWhole = true;
        float samples[StepSamples];
        for (int turn = 0; turn < 20000; turn++)
        {
            std::string packet;
            if (!sent.packets.empty() && chance.Next() < 0.5f)
            {
                packet = sent.packets[static_cast<size_t>(chance.Next() * static_cast<float>(sent.packets.size()))].second;
                packet[static_cast<size_t>(chance.Next() * static_cast<float>(packet.size()))] =
                    static_cast<char>(chance.Next() * 256.0f);
            }
            else
            {
                packet.resize(static_cast<size_t>(chance.Next() * 450.0f));
                for (char& byte : packet)
                {
                    byte = static_cast<char>(chance.Next() * 256.0f);
                }
            }
            fuzzed.Take(packet);
            fuzzed.Read(samples, StepSamples);
            for (float sample : samples)
            {
                isWhole = isWhole && std::isfinite(sample);
                loudest = std::max(loudest, std::fabs(sample));
            }
        }
        for (int turn = 0; turn < 400; turn++)
        {
            fuzzed.Read(samples, StepSamples);
        }
        answer["fuzzed"] = {{"finite", isWhole},
                            {"peak", loudest},
                            {"silentAfter", LoudnessOf(samples, StepSamples) == 0.0f && !fuzzed.IsSpeaking()}};
        return answer;
    }
#endif

    const char* NameOf(VoiceService::State state)
    {
        switch (state)
        {
            case VoiceService::State::Closed:
                return "closed";
            case VoiceService::State::Opening:
                return "opening";
            case VoiceService::State::Open:
                return "open";
            case VoiceService::State::NoMicrophone:
                return "no microphone";
            case VoiceService::State::Refused:
                return "refused";
        }
        return "";
    }
}

void VoiceService::RegisterCommands()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    registry->AddStateSection("voice", [this]()
    {
        const Stats stats = ReadStats();
        nlohmann::json microphones = nlohmann::json::array();
        for (const Microphone& microphone : Microphones())
        {
            microphones.push_back({{"name", microphone.name}, {"isDefault", microphone.isDefault}});
        }
        return nlohmann::json{{"microphone", NameOf(stats.state)},
                              {"named", stats.microphone},
                              {"speaking", stats.isSpeaking},
                              {"speech", stats.speech},
                              {"loudness", stats.loudness},
                              {"gain", stats.gain},
                              {"echo", stats.echo},
                              {"friendsLoudness", stats.friendsLoudness},
                              {"packets", stats.packets},
                              {"dropped", stats.dropped},
                              {"microphones", microphones}};
    });

#ifdef GHOST_AGENT_SERVER
    CommandSpec voiceTry;
    voiceTry.name = "voice_try";
    voiceTry.description =
        "Put a file's sound (wav, flac, mp3), over and over, in the microphone's place, to try a game's voice chat "
        "with nobody speaking; with no `path` the microphone is itself again. Heard only while a game has the "
        "microphone open. GHOST_MICROPHONE names a file from the start. Answers with get_state's voice.";
    voiceTry.category = "state";
    voiceTry.inputSchema = {{"type", "object"},
                            {"properties", {{"path", {{"type", "string"}, {"description", "The sound file's whole path."}}}}}};
    registry->Register(voiceTry, [this, registry](const nlohmann::json& args, CommandReply reply)
    {
        const std::string path = args.value("path", std::string());
        if (!SetTestSound(path))
        {
            reply.Fail("No sound was read from " + path + ".");
            return;
        }
        reply.Succeed(path.empty() ? "The microphone is itself again." : "The file is heard in the microphone's place.",
                      registry->ReadState()["voice"]);
    });
#endif

#ifdef GHOST_DEBUG_HOOKS
    CommandSpec selfTest;
    selfTest.name = "voice_selftest";
    selfTest.description =
        "Take a file of speech (`speech`, a wav of a few seconds) through the voice chat with no microphone, line or "
        "speaker (a test hook): how much of it is sent and how large; how alike what is heard is to what was said "
        "(`likeness`, 1 the same, by loudness every 10 ms) and how late, over a good line, one that loses a tenth, "
        "one that shakes by 120 ms; how loud the same is by a microphone far off and one far too loud (as the good "
        "line's); how much of a room with a fan and a keyboard is sent (none should "
        "be); how much of a friend's voice coming back off the speakers is (little), and of another's speech "
        "(`other`) spoken over it; and what 20,000 packets of nonsense do. It holds the frame while it works.";
    selfTest.category = "state";
    selfTest.readsOnly = true;
    selfTest.inputSchema = {{"type", "object"},
                            {"properties",
                             {{"speech", {{"type", "string"}, {"description", "A file of speech, a second or longer."}}},
                              {"other", {{"type", "string"}, {"description", "Another's, spoken over the first."}}}}},
                            {"required", {"speech"}}};
    registry->Register(selfTest, [](const nlohmann::json& args, CommandReply reply)
    {
        std::vector<float> speech;
        std::vector<float> other;
        if (!ReadSound(args.value("speech", std::string()), speech))
        {
            reply.Fail("`speech` must be a sound file a second or longer.");
            return;
        }
        if (args.contains("other") && !ReadSound(args["other"].get<std::string>(), other))
        {
            reply.Fail("`other` must be a sound file a second or longer.");
            return;
        }
        reply.Succeed("The voice was tried.", TestVoice(speech, other));
    });
#endif
}
