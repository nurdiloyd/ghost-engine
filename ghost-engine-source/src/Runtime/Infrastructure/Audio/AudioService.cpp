#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Audio/AudioCapture.h"
#include "Infrastructure/Audio/MiniaudioConfig.h"
#include "Contexts/Services/LogService.h"

#include <algorithm>
#include <cmath>

// A voice: a sound playing a clip through a reference to its samples, which
// each sound needs of its own because it carries its own cursor; or music
// streamed from a file.
struct AudioService::Voice
{
    ma_audio_buffer_ref source;
    ma_sound sound;
    bool isUsed = false;
    bool isLooping = false;
    bool isStream = false;
    bool isPlaced = false;
    unsigned int generation = 0;
    ClipId clip = InvalidClip;
};

struct AudioService::EngineHolder
{
    ma_engine engine;
    ma_sound_group buses[static_cast<int>(AudioBus::Count)];
    Voice voices[VoiceCount];
};

namespace
{
    // Fades the output toward silence while it is muted, and back, a frame at
    // a time; frames already at full gain are left as they are.
    void ApplyMute(AudioService::Meter* meter, float* frames, ma_uint64 frameCount)
    {
        float target = meter->isMuted.load(std::memory_order_relaxed) ? 0.0f : 1.0f;
        if (meter->muteGain == 1.0f && target == 1.0f)
        {
            return;
        }
        const float step = 1.0f / static_cast<float>(AudioService::MuteFadeFrames);
        for (ma_uint64 frame = 0; frame < frameCount; frame++)
        {
            if (meter->muteGain < target)
            {
                meter->muteGain = std::min(target, meter->muteGain + step);
            }
            else if (meter->muteGain > target)
            {
                meter->muteGain = std::max(target, meter->muteGain - step);
            }
            frames[frame * 2] *= meter->muteGain;
            frames[frame * 2 + 1] *= meter->muteGain;
        }
    }

    // The output measured as it is made: its peak and RMS over a second's
    // frames, published when the second is full, handed to a recording that
    // is catching it (AudioCapture), and then muted if it is. On the audio
    // thread.
    void MeasureOutput(void* userData, float* frames, ma_uint64 frameCount)
    {
        AudioService::Meter* meter = static_cast<AudioService::Meter*>(userData);
        for (ma_uint64 index = 0; index < frameCount * 2; index++)
        {
            float value = std::fabs(frames[index]);
            meter->windowPeak = std::max(meter->windowPeak, value);
            meter->windowSquares += static_cast<double>(value) * value;
        }
        AudioCapture::Write(frames, frameCount);
        ApplyMute(meter, frames, frameCount);
        meter->windowFrames += frameCount;
        if (meter->windowFrames >= AudioService::SampleRate)
        {
            meter->peak.store(meter->windowPeak, std::memory_order_relaxed);
            meter->rms.store(static_cast<float>(std::sqrt(meter->windowSquares / (2.0 * meter->windowFrames))),
                             std::memory_order_relaxed);
            meter->windowPeak = 0.0f;
            meter->windowSquares = 0.0;
            meter->windowFrames = 0;
        }
    }
}

AudioService::AudioService() = default;

AudioService::~AudioService() = default;

void AudioService::Bind()
{
    engineHolder = std::make_unique<EngineHolder>();

    ma_engine_config config = ma_engine_config_init();
    config.channels = 2;
    config.sampleRate = SampleRate;
    config.onProcess = &MeasureOutput;
    config.pProcessUserData = &meter;
    if (ma_engine_init(&config, &engineHolder->engine) != MA_SUCCESS)
    {
        LogService::Error("[AudioService] Could not open an audio device; the app runs silent.");
        engineHolder.reset();
        return;
    }
    for (int bus = 0; bus < static_cast<int>(AudioBus::Count); bus++)
    {
        ma_sound_group_init(&engineHolder->engine, 0, nullptr, &engineHolder->buses[bus]);
    }
    ma_engine_listener_set_world_up(&engineHolder->engine, 0, 0.0f, 1.0f, 0.0f);

    isRunning = true;
    LogService::Log("[AudioService] Engine started at " + std::to_string(SampleRate) + " Hz, " +
                    std::to_string(VoiceCount) + " voices.");
}

void AudioService::Update()
{
    if (!isRunning)
    {
        return;
    }
    // One-shots at their end give their voice back.
    for (Voice& voice : engineHolder->voices)
    {
        if (voice.isUsed && !voice.isLooping && !voice.isStream && ma_sound_at_end(&voice.sound))
        {
            FreeVoice(voice);
        }
    }
    // A released clip nothing plays any more is freed.
    for (int clip = 0; clip < static_cast<int>(clips.size()); clip++)
    {
        Clip& stored = clips[static_cast<size_t>(clip)];
        if (!stored.isReleased || stored.samples.empty())
        {
            continue;
        }
        bool isPlayed = false;
        for (const Voice& voice : engineHolder->voices)
        {
            isPlayed = isPlayed || (voice.isUsed && voice.clip == clip);
        }
        if (!isPlayed)
        {
            std::vector<float>().swap(stored.samples);
        }
    }
}

void AudioService::Shutdown()
{
    if (isRunning)
    {
        StopAll();
        for (int bus = 0; bus < static_cast<int>(AudioBus::Count); bus++)
        {
            ma_sound_group_uninit(&engineHolder->buses[bus]);
        }
        // The device stops here, so the clips below are read no more.
        ma_engine_uninit(&engineHolder->engine);
    }
    isRunning = false;
    engineHolder.reset();
    clips.clear();
    LogService::Log("[AudioService] Shutting down.");
}

AudioService::ClipId AudioService::CreateClip(std::vector<float> monoSamples, unsigned int sampleRate)
{
    if (monoSamples.empty() || sampleRate == 0)
    {
        return InvalidClip;
    }
    Clip clip;
    clip.samples = std::move(monoSamples);
    clip.sampleRate = sampleRate;
    clips.push_back(std::move(clip));
    return static_cast<ClipId>(clips.size() - 1);
}

AudioService::ClipId AudioService::LoadClip(const std::string& path)
{
    ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 1, SampleRate);

    ma_uint64 frameCount = 0;
    void* decodedFrames = nullptr;
    if (ma_decode_file(path.c_str(), &decoderConfig, &frameCount, &decodedFrames) != MA_SUCCESS)
    {
        LogService::Error("[AudioService] Failed to decode: " + path);
        return InvalidClip;
    }

    const float* samples = static_cast<const float*>(decodedFrames);
    std::vector<float> monoSamples(samples, samples + frameCount);
    ma_free(decodedFrames, nullptr);

    return CreateClip(std::move(monoSamples));
}

void AudioService::ReleaseClip(ClipId clip)
{
    if (clip >= 0 && clip < static_cast<ClipId>(clips.size()))
    {
        clips[static_cast<size_t>(clip)].isReleased = true;
    }
}

AudioService::Voice* AudioService::StartVoice(ClipId clip, AudioBus bus, float volume, float pitch, bool isLooping)
{
    if (!isRunning || clip < 0 || clip >= static_cast<ClipId>(clips.size()))
    {
        return nullptr;
    }
    const Clip& stored = clips[static_cast<size_t>(clip)];
    if (stored.isReleased || stored.samples.empty())
    {
        return nullptr;
    }
    for (Voice& voice : engineHolder->voices)
    {
        if (voice.isUsed)
        {
            continue;
        }
        if (ma_audio_buffer_ref_init(ma_format_f32, 1, stored.samples.data(), stored.samples.size(), &voice.source) !=
            MA_SUCCESS)
        {
            return nullptr;
        }
        voice.source.sampleRate = stored.sampleRate;
        // A loop's volume is set again and again while it plays (a brush, a
        // motor, a slide), each change a step at a block's edge that an ear
        // can catch as a click: a loop glides to it over 10 ms instead
        // (sands-engine.md E26). Its first volume is applied at once, so one
        // started silent is silent from its first frame. A one-shot keeps
        // its volume, so its first frame is as loud as it was asked to be.
        ma_sound_config config = ma_sound_config_init_2(&engineHolder->engine);
        config.pDataSource = &voice.source;
        config.pInitialAttachment = &engineHolder->buses[static_cast<int>(bus)];
        config.volumeSmoothTimeInPCMFrames = isLooping ? ma_engine_get_sample_rate(&engineHolder->engine) / 100 : 0;
        if (ma_sound_init_ex(&engineHolder->engine, &config, &voice.sound) != MA_SUCCESS)
        {
            ma_audio_buffer_ref_uninit(&voice.source);
            return nullptr;
        }
        voice.isUsed = true;
        voice.isLooping = isLooping;
        voice.isStream = false;
        voice.isPlaced = false;
        voice.clip = clip;
        voice.generation++;
        ma_sound_set_spatialization_enabled(&voice.sound, MA_FALSE);
        ma_sound_set_attenuation_model(&voice.sound, ma_attenuation_model_inverse);
        ma_sound_set_min_distance(&voice.sound, NearMetres);
        ma_sound_set_max_distance(&voice.sound, FarMetres);
        ma_sound_set_looping(&voice.sound, isLooping ? MA_TRUE : MA_FALSE);
        ma_sound_set_volume(&voice.sound, std::max(0.0f, volume));
        ma_sound_set_pitch(&voice.sound, std::max(0.01f, pitch));
        return &voice;
    }
    // Every voice busy. Dropping the newest is the kinder failure: cutting one
    // already sounding would be audible, and this is not.
    return nullptr;
}

void AudioService::FreeVoice(Voice& voice)
{
    if (!voice.isUsed)
    {
        return;
    }
    ma_sound_uninit(&voice.sound);
    if (!voice.isStream)
    {
        ma_audio_buffer_ref_uninit(&voice.source);
    }
    voice.isUsed = false;
    voice.isLooping = false;
    voice.isStream = false;
    voice.isPlaced = false;
    voice.clip = InvalidClip;
}

AudioService::Voice* AudioService::VoiceOf(SoundHandle sound) const
{
    if (!isRunning || sound.index < 0 || sound.index >= VoiceCount)
    {
        return nullptr;
    }
    Voice& voice = engineHolder->voices[sound.index];
    return (voice.isUsed && voice.generation == sound.generation) ? &voice : nullptr;
}

bool AudioService::Play(ClipId clip, float volume)
{
    return Play(clip, AudioBus::Effects, volume, 1.0f);
}

bool AudioService::Play(ClipId clip, AudioBus bus, float volume, float pitch)
{
    Voice* voice = StartVoice(clip, bus, volume, pitch, false);
    if (voice == nullptr)
    {
        return false;
    }
    ma_sound_start(&voice->sound);
    return true;
}

bool AudioService::PlayAt(ClipId clip, AudioBus bus, const glm::vec3& position, float volume, float pitch)
{
    Voice* voice = StartVoice(clip, bus, volume, pitch, false);
    if (voice == nullptr)
    {
        return false;
    }
    voice->isPlaced = true;
    ma_sound_set_spatialization_enabled(&voice->sound, MA_TRUE);
    ma_sound_set_position(&voice->sound, position.x, position.y, position.z);
    ma_sound_start(&voice->sound);
    return true;
}

AudioService::SoundHandle AudioService::StartLoop(ClipId clip, AudioBus bus, float volume, float pitch)
{
    Voice* voice = StartVoice(clip, bus, volume, pitch, true);
    if (voice == nullptr)
    {
        return SoundHandle();
    }
    ma_sound_start(&voice->sound);
    SoundHandle handle;
    handle.index = static_cast<int>(voice - engineHolder->voices);
    handle.generation = voice->generation;
    return handle;
}

void AudioService::SetVolume(SoundHandle sound, float volume)
{
    if (Voice* voice = VoiceOf(sound))
    {
        ma_sound_set_volume(&voice->sound, std::max(0.0f, volume));
    }
}

void AudioService::SetPitch(SoundHandle sound, float pitch)
{
    if (Voice* voice = VoiceOf(sound))
    {
        ma_sound_set_pitch(&voice->sound, std::max(0.01f, pitch));
    }
}

void AudioService::SetPosition(SoundHandle sound, const glm::vec3& position, bool isPlaced)
{
    if (Voice* voice = VoiceOf(sound))
    {
        voice->isPlaced = isPlaced;
        ma_sound_set_spatialization_enabled(&voice->sound, isPlaced ? MA_TRUE : MA_FALSE);
        ma_sound_set_position(&voice->sound, position.x, position.y, position.z);
    }
}

void AudioService::Stop(SoundHandle sound)
{
    if (Voice* voice = VoiceOf(sound))
    {
        FreeVoice(*voice);
    }
}

bool AudioService::IsPlaying(SoundHandle sound) const
{
    Voice* voice = VoiceOf(sound);
    return voice != nullptr && ma_sound_is_playing(&voice->sound);
}

AudioService::SoundHandle AudioService::StartMusic(const std::string& path, float volume)
{
    if (!isRunning)
    {
        return SoundHandle();
    }
    for (Voice& voice : engineHolder->voices)
    {
        if (voice.isUsed)
        {
            continue;
        }
        if (ma_sound_init_from_file(&engineHolder->engine, path.c_str(),
                                    MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_NO_SPATIALIZATION,
                                    &engineHolder->buses[static_cast<int>(AudioBus::Music)], nullptr,
                                    &voice.sound) != MA_SUCCESS)
        {
            LogService::Error("[AudioService] Could not stream: " + path);
            return SoundHandle();
        }
        voice.isUsed = true;
        voice.isLooping = true;
        voice.isStream = true;
        voice.isPlaced = false;
        voice.clip = InvalidClip;
        voice.generation++;
        ma_sound_set_looping(&voice.sound, MA_TRUE);
        ma_sound_set_volume(&voice.sound, std::max(0.0f, volume));
        ma_sound_start(&voice.sound);
        SoundHandle handle;
        handle.index = static_cast<int>(&voice - engineHolder->voices);
        handle.generation = voice.generation;
        return handle;
    }
    return SoundHandle();
}

void AudioService::StopAll()
{
    if (!isRunning)
    {
        return;
    }
    for (Voice& voice : engineHolder->voices)
    {
        FreeVoice(voice);
    }
}

void AudioService::SetListener(const glm::vec3& position, const glm::vec3& forward)
{
    if (!isRunning)
    {
        return;
    }
    ma_engine_listener_set_position(&engineHolder->engine, 0, position.x, position.y, position.z);
    ma_engine_listener_set_direction(&engineHolder->engine, 0, forward.x, forward.y, forward.z);
}

void AudioService::SetBusVolume(AudioBus bus, float volume)
{
    int index = static_cast<int>(bus);
    if (index < 0 || index >= static_cast<int>(AudioBus::Count))
    {
        return;
    }
    busVolumes[index] = std::clamp(volume, 0.0f, 1.0f);
    if (isRunning)
    {
        ma_sound_group_set_volume(&engineHolder->buses[index], busVolumes[index]);
    }
}

float AudioService::BusVolume(AudioBus bus) const
{
    int index = static_cast<int>(bus);
    return (index >= 0 && index < static_cast<int>(AudioBus::Count)) ? busVolumes[index] : 0.0f;
}

void AudioService::SetMasterVolume(float volume)
{
    masterVolume = std::clamp(volume, 0.0f, 1.0f);
    if (isRunning)
    {
        ma_engine_set_volume(&engineHolder->engine, masterVolume);
    }
}

float AudioService::MasterVolume() const
{
    return masterVolume;
}

void AudioService::SetMuted(bool isMuted)
{
    meter.isMuted.store(isMuted, std::memory_order_relaxed);
}

bool AudioService::IsMuted() const
{
    return meter.isMuted.load(std::memory_order_relaxed);
}

const char* AudioService::BusName(AudioBus bus)
{
    switch (bus)
    {
        case AudioBus::Effects:
            return "effects";
        case AudioBus::Music:
            return "music";
        case AudioBus::Interface:
            return "interface";
        case AudioBus::Count:
            break;
    }
    return "";
}

AudioService::Stats AudioService::ReadStats() const
{
    Stats stats;
    stats.isRunning = isRunning;
    if (!isRunning)
    {
        return stats;
    }
    for (const Voice& voice : engineHolder->voices)
    {
        if (!voice.isUsed)
        {
            continue;
        }
        stats.playing++;
        stats.loops += voice.isLooping ? 1 : 0;
        stats.placed += voice.isPlaced ? 1 : 0;
    }
    stats.peak = meter.peak.load(std::memory_order_relaxed);
    stats.rms = meter.rms.load(std::memory_order_relaxed);
    return stats;
}
