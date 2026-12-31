#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Audio/AudioCapture.h"
#include "Infrastructure/Audio/AudioStream.h"
#include "Infrastructure/Audio/MiniaudioConfig.h"
#include "Contexts/Services/LogService.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace
{
    // An AudioStream as miniaudio reads one: with no length and no end.
    struct StreamSource
    {
        ma_data_source_base base;
        AudioStream* stream = nullptr;
    };

    ma_result ReadStream(ma_data_source* source, void* outFrames, ma_uint64 frameCount, ma_uint64* outRead)
    {
        if (outFrames != nullptr)
        {
            static_cast<StreamSource*>(source)->stream->Read(static_cast<float*>(outFrames), static_cast<int>(frameCount));
        }
        if (outRead != nullptr)
        {
            *outRead = frameCount;
        }
        return MA_SUCCESS;
    }

    ma_result SeekStream(ma_data_source* source, ma_uint64 frame)
    {
        (void)source;
        (void)frame;
        return MA_NOT_IMPLEMENTED;
    }

    ma_result FormatOfStream(ma_data_source* source, ma_format* outFormat, ma_uint32* outChannels, ma_uint32* outRate,
                             ma_channel* outMap, size_t mapSize)
    {
        (void)source;
        if (outFormat != nullptr)
        {
            *outFormat = ma_format_f32;
        }
        if (outChannels != nullptr)
        {
            *outChannels = 1;
        }
        if (outRate != nullptr)
        {
            *outRate = AudioStream::SampleRate;
        }
        if (outMap != nullptr)
        {
            ma_channel_map_init_standard(ma_standard_channel_map_default, outMap, mapSize, 1);
        }
        return MA_SUCCESS;
    }

    ma_data_source_vtable s_streamFunctions = {&ReadStream, &SeekStream, &FormatOfStream, nullptr, nullptr, nullptr, 0};
}

// A voice: a sound playing a clip through a reference to its samples, which
// each sound needs of its own because it carries its own cursor; music
// streamed from a file; or a stream made as it is heard.
struct AudioService::Voice
{
    ma_audio_buffer_ref source;
    StreamSource streamSource;
    // What streamSource reads, kept for as long as it may.
    std::shared_ptr<AudioStream> stream;
    ma_sound sound;
    bool isUsed = false;
    bool isLooping = false;
    // Its handle is a caller's (StartLoop, StartOnce).
    bool isKept = false;
    bool isStream = false;
    bool isPlaced = false;
    unsigned int generation = 0;
    ClipId clip = InvalidClip;
};

struct AudioService::EngineHolder
{
    // The mixer, which has no device of its own.
    ma_engine engine;
    ma_sound_group buses[static_cast<int>(AudioBus::Count)];
    Voice voices[VoiceCount];
    // What asks it for frames: the system's sound device, or miniaudio's null
    // one, which plays to nobody at the pace of one that does.
    ma_device device;
    bool isDeviceOpen = false;
    bool IsHeard() const
    {
        return isDeviceOpen && device.pContext->backend != ma_backend_null;
    }
};

namespace
{
    constexpr std::chrono::seconds kDeviceLookEvery(2);

    // GHOST_SOUND_DEVICE: "late" starts with no device and finds the
    // computer's after kTrialSeconds, "lost" has it stop then, as one pulled
    // out does: the two ways a player loses his sound, tried unattended.
    constexpr std::chrono::seconds kTrialSeconds(6);
    enum class DeviceTrial
    {
        None,
        Late,
        Lost
    };
    DeviceTrial AskedTrial()
    {
        const char* asked = std::getenv("GHOST_SOUND_DEVICE");
        const std::string name = (asked != nullptr) ? asked : "";
        return (name == "late") ? DeviceTrial::Late : (name == "lost") ? DeviceTrial::Lost : DeviceTrial::None;
    }
    DeviceTrial s_trial = DeviceTrial::None;
    std::chrono::steady_clock::time_point s_startedAt;

    // Every way miniaudio has of reaching a sound device, in its order; the
    // null one, the last, is not among them.
    std::vector<ma_backend> HeardBackends()
    {
        std::vector<ma_backend> backends;
        for (int backend = 0; backend < static_cast<int>(ma_backend_null); backend++)
        {
            backends.push_back(static_cast<ma_backend>(backend));
        }
        return backends;
    }

    // The mixer's frames, as the device asks for them. On the audio thread.
    void PlayMixer(ma_device* device, void* output, const void* input, ma_uint32 frameCount)
    {
        (void)input;
        ma_engine_read_pcm_frames(static_cast<ma_engine*>(device->pUserData), output, frameCount, nullptr);
    }

    bool OpenDevice(ma_engine& engine, const std::vector<ma_backend>& backends, ma_device& device)
    {
        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.playback.format = ma_format_f32;
        config.playback.channels = ma_engine_get_channels(&engine);
        config.sampleRate = ma_engine_get_sample_rate(&engine);
        config.dataCallback = &PlayMixer;
        config.pUserData = &engine;
        // As miniaudio opens one for an engine of its own: the mixer writes
        // every frame and clips them itself.
        config.noPreSilencedOutputBuffer = MA_TRUE;
        config.noClip = MA_TRUE;
        if (ma_device_init_ex(backends.data(), static_cast<ma_uint32>(backends.size()), nullptr, &config, &device) !=
            MA_SUCCESS)
        {
            return false;
        }
        if (ma_device_start(&device) != MA_SUCCESS)
        {
            ma_device_uninit(&device);
            return false;
        }
        return true;
    }

    bool HasSoundDevice()
    {
        if (s_trial == DeviceTrial::Late && std::chrono::steady_clock::now() - s_startedAt < kTrialSeconds)
        {
            return false;
        }
        const std::vector<ma_backend> backends = HeardBackends();
        ma_context context;
        if (ma_context_init(backends.data(), static_cast<ma_uint32>(backends.size()), nullptr, &context) != MA_SUCCESS)
        {
            return false;
        }
        ma_device_info* devices = nullptr;
        ma_uint32 deviceCount = 0;
        const bool isThere =
            ma_context_get_devices(&context, &devices, &deviceCount, nullptr, nullptr) == MA_SUCCESS && deviceCount > 0;
        ma_context_uninit(&context);
        return isThere;
    }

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

// Looks for a sound device while there is none, on a thread of its own: the
// system takes longer to list them than a frame may last.
struct AudioService::DeviceWatch
{
    std::atomic<bool> isThere{false};
    std::mutex mutex;
    std::condition_variable wake;
    bool isStopping = false;
    std::thread thread;

    DeviceWatch() : thread(&DeviceWatch::Look, this)
    {
    }

    ~DeviceWatch()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            isStopping = true;
        }
        wake.notify_all();
        thread.join();
    }

    void Look()
    {
        std::unique_lock<std::mutex> lock(mutex);
        while (!wake.wait_for(lock, kDeviceLookEvery, [this]() { return isStopping; }))
        {
            lock.unlock();
            if (HasSoundDevice())
            {
                isThere.store(true, std::memory_order_relaxed);
            }
            lock.lock();
        }
    }
};

AudioService::AudioService() = default;

AudioService::~AudioService() = default;

void AudioService::Bind()
{
    engineHolder = std::make_unique<EngineHolder>();

    ma_engine_config config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.channels = 2;
    config.sampleRate = SampleRate;
    config.onProcess = &MeasureOutput;
    config.pProcessUserData = &meter;
    if (ma_engine_init(&config, &engineHolder->engine) != MA_SUCCESS)
    {
        LogService::Error("[AudioService] The mixer could not be made; the app runs silent.");
        engineHolder.reset();
        return;
    }
    for (int bus = 0; bus < static_cast<int>(AudioBus::Count); bus++)
    {
        ma_sound_group_init(&engineHolder->engine, 0, nullptr, &engineHolder->buses[bus]);
    }
    ma_engine_listener_set_world_up(&engineHolder->engine, 0, 0.0f, 1.0f, 0.0f);

    s_trial = AskedTrial();
    s_startedAt = std::chrono::steady_clock::now();
    deviceLookedAt = s_startedAt;
    engineHolder->isDeviceOpen =
        s_trial != DeviceTrial::Late && OpenDevice(engineHolder->engine, HeardBackends(), engineHolder->device);
    if (!engineHolder->isDeviceOpen)
    {
        LogService::Log("[AudioService] No sound device: the mixer plays to nobody until there is one.");
        engineHolder->isDeviceOpen = OpenDevice(engineHolder->engine, {ma_backend_null}, engineHolder->device);
    }

    isRunning = true;
    LogService::Log("[AudioService] Engine started at " + std::to_string(SampleRate) + " Hz, " +
                    std::to_string(VoiceCount) + " voices.");
}

void AudioService::LookAfterDevice()
{
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (now - deviceLookedAt < kDeviceLookEvery)
    {
        return;
    }
    deviceLookedAt = now;
    if (s_trial == DeviceTrial::Lost && engineHolder->isDeviceOpen && now - s_startedAt > kTrialSeconds)
    {
        s_trial = DeviceTrial::None;
        ma_device_stop(&engineHolder->device);
    }

    if (engineHolder->IsHeard())
    {
        if (ma_device_get_state(&engineHolder->device) != ma_device_state_stopped)
        {
            looksStopped = 0;
            deviceWatch.reset();
            return;
        }
        // Twice in a row: miniaudio stops a device for a moment itself, on a
        // thread of its own, as it goes over to the system's new choice.
        looksStopped++;
        if (looksStopped < 2)
        {
            return;
        }
        if (looksStopped == 2 && ma_device_start(&engineHolder->device) == MA_SUCCESS)
        {
            DropStaleSounds();
            LogService::Log("[AudioService] The sound device had stopped, and plays again.");
            return;
        }
    }

    // None, or one that will not start: looked for until there is one.
    if (deviceWatch == nullptr)
    {
        LogService::Log("[AudioService] Looking for a sound device.");
        deviceWatch = std::make_unique<DeviceWatch>();
        return;
    }
    if (!deviceWatch->isThere.exchange(false, std::memory_order_relaxed))
    {
        return;
    }
    if (engineHolder->isDeviceOpen)
    {
        ma_device_uninit(&engineHolder->device);
    }
    engineHolder->isDeviceOpen = OpenDevice(engineHolder->engine, HeardBackends(), engineHolder->device);
    if (engineHolder->isDeviceOpen)
    {
        deviceWatch.reset();
        looksStopped = 0;
        DropStaleSounds();
        LogService::Log("[AudioService] A sound device is there, and is played to.");
        return;
    }
    engineHolder->isDeviceOpen = OpenDevice(engineHolder->engine, {ma_backend_null}, engineHolder->device);
}

void AudioService::DropStaleSounds()
{
    for (Voice& voice : engineHolder->voices)
    {
        if (voice.isUsed && !voice.isLooping && !voice.isKept)
        {
            FreeVoice(voice);
        }
    }
}

namespace
{
    // A fade that has ended is still the mixer's to apply, and it holds the
    // bus to whole scale from then on, where a crowd of effects goes over it
    // under a lower master: one from 1 to 1 is none.
    void TakeFadeOff(ma_sound_group* group)
    {
        ma_sound_group_set_fade_in_milliseconds(group, 1.0f, 1.0f, 0);
    }
}

void AudioService::Update()
{
    if (!isRunning)
    {
        return;
    }
    LookAfterDevice();
    if (isSwelling && std::chrono::steady_clock::now() >= swellEndsAt)
    {
        isSwelling = false;
        TakeFadeOff(&engineHolder->buses[static_cast<int>(AudioBus::Effects)]);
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
    deviceWatch.reset();
    if (isRunning)
    {
        StopAll();
        // The device stops here, so what it plays is read no more.
        if (engineHolder->isDeviceOpen)
        {
            ma_device_uninit(&engineHolder->device);
        }
        for (int bus = 0; bus < static_cast<int>(AudioBus::Count); bus++)
        {
            ma_sound_group_uninit(&engineHolder->buses[bus]);
        }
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

AudioService::ClipId AudioService::CreateStereoClip(std::vector<float> interleavedSamples, unsigned int sampleRate)
{
    // A last frame with one side alone is no frame.
    interleavedSamples.resize(interleavedSamples.size() / 2 * 2);
    const ClipId clip = CreateClip(std::move(interleavedSamples), sampleRate);
    if (clip != InvalidClip)
    {
        clips.back().channels = 2;
    }
    return clip;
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

AudioService::Voice* AudioService::StartVoice(ClipId clip, AudioBus bus, float volume, float pitch, bool isLooping,
                                              bool isKept)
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
        if (ma_audio_buffer_ref_init(ma_format_f32, stored.channels, stored.samples.data(),
                                     stored.samples.size() / stored.channels, &voice.source) != MA_SUCCESS)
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
        config.volumeSmoothTimeInPCMFrames = isKept ? ma_engine_get_sample_rate(&engineHolder->engine) / 100 : 0;
        if (ma_sound_init_ex(&engineHolder->engine, &config, &voice.sound) != MA_SUCCESS)
        {
            ma_audio_buffer_ref_uninit(&voice.source);
            return nullptr;
        }
        voice.isLooping = isLooping;
        voice.isKept = isKept;
        voice.isStream = false;
        voice.clip = clip;
        SetUpVoice(voice, volume, pitch);
        ma_sound_set_looping(&voice.sound, isLooping ? MA_TRUE : MA_FALSE);
        return &voice;
    }
    // Every voice busy. Dropping the newest is the kinder failure: cutting one
    // already sounding would be audible, and this is not.
    return nullptr;
}

void AudioService::SetUpVoice(Voice& voice, float volume, float pitch)
{
    voice.isUsed = true;
    voice.isPlaced = false;
    voice.generation++;
    ma_sound_set_spatialization_enabled(&voice.sound, MA_FALSE);
    ma_sound_set_attenuation_model(&voice.sound, ma_attenuation_model_inverse);
    ma_sound_set_min_distance(&voice.sound, NearMetres);
    ma_sound_set_max_distance(&voice.sound, FarMetres);
    ma_sound_set_volume(&voice.sound, std::max(0.0f, volume));
    ma_sound_set_pitch(&voice.sound, std::max(0.01f, pitch));
}

AudioService::SoundHandle AudioService::StartStream(std::shared_ptr<AudioStream> stream, AudioBus bus, float volume)
{
    if (!isRunning || stream == nullptr)
    {
        return SoundHandle();
    }
    for (Voice& voice : engineHolder->voices)
    {
        if (voice.isUsed)
        {
            continue;
        }
        voice.streamSource = StreamSource();
        voice.streamSource.stream = stream.get();
        ma_data_source_config sourceConfig = ma_data_source_config_init();
        sourceConfig.vtable = &s_streamFunctions;
        if (ma_data_source_init(&sourceConfig, &voice.streamSource.base) != MA_SUCCESS)
        {
            return SoundHandle();
        }
        ma_sound_config config = ma_sound_config_init_2(&engineHolder->engine);
        config.pDataSource = &voice.streamSource;
        config.pInitialAttachment = &engineHolder->buses[static_cast<int>(bus)];
        config.volumeSmoothTimeInPCMFrames = ma_engine_get_sample_rate(&engineHolder->engine) / 100;
        if (ma_sound_init_ex(&engineHolder->engine, &config, &voice.sound) != MA_SUCCESS)
        {
            ma_data_source_uninit(&voice.streamSource.base);
            return SoundHandle();
        }
        voice.stream = std::move(stream);
        // It has no end, as a loop has none.
        voice.isLooping = true;
        voice.isKept = true;
        voice.isStream = false;
        voice.clip = InvalidClip;
        SetUpVoice(voice, volume, 1.0f);
        ma_sound_start(&voice.sound);
        return HandleOf(voice);
    }
    return SoundHandle();
}

void AudioService::FreeVoice(Voice& voice)
{
    if (!voice.isUsed)
    {
        return;
    }
    ma_sound_uninit(&voice.sound);
    // The audio thread is out of it from here, so what it read can go.
    if (voice.stream != nullptr)
    {
        ma_data_source_uninit(&voice.streamSource.base);
        voice.stream.reset();
    }
    else if (!voice.isStream)
    {
        ma_audio_buffer_ref_uninit(&voice.source);
    }
    voice.isUsed = false;
    voice.isLooping = false;
    voice.isKept = false;
    voice.isStream = false;
    voice.isPlaced = false;
    voice.clip = InvalidClip;
}

AudioService::SoundHandle AudioService::HandleOf(const Voice& voice) const
{
    SoundHandle handle;
    handle.index = static_cast<int>(&voice - engineHolder->voices);
    handle.generation = voice.generation;
    return handle;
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
    Voice* voice = StartVoice(clip, bus, volume, pitch, false, false);
    if (voice == nullptr)
    {
        return false;
    }
    ma_sound_start(&voice->sound);
    return true;
}

bool AudioService::PlayAt(ClipId clip, AudioBus bus, const glm::vec3& position, float volume, float pitch)
{
    Voice* voice = StartVoice(clip, bus, volume, pitch, false, false);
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
    Voice* voice = StartVoice(clip, bus, volume, pitch, true, true);
    if (voice == nullptr)
    {
        return SoundHandle();
    }
    ma_sound_start(&voice->sound);
    return HandleOf(*voice);
}

AudioService::SoundHandle AudioService::StartOnce(ClipId clip, AudioBus bus, float volume, float pitch)
{
    Voice* voice = StartVoice(clip, bus, volume, pitch, false, true);
    if (voice == nullptr)
    {
        return SoundHandle();
    }
    ma_sound_start(&voice->sound);
    return HandleOf(*voice);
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
        voice.isKept = true;
        voice.isStream = true;
        voice.isPlaced = false;
        voice.clip = InvalidClip;
        voice.generation++;
        ma_sound_set_looping(&voice.sound, MA_TRUE);
        ma_sound_set_volume(&voice.sound, std::max(0.0f, volume));
        ma_sound_start(&voice.sound);
        return HandleOf(voice);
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

void AudioService::SetGameCovered(bool isCovered)
{
    isGameCovered = isCovered;
    isSwelling = false;
    if (!isRunning)
    {
        return;
    }
    for (int index = 0; index < static_cast<int>(AudioBus::Count); index++)
    {
        const AudioBus bus = static_cast<AudioBus>(index);
        if (bus == AudioBus::Splash)
        {
            continue;
        }
        ma_sound_group* group = &engineHolder->buses[index];
        if (isCovered)
        {
            ma_sound_group_set_fade_in_milliseconds(group, 0.0f, 0.0f, 0);
        }
        else if (bus == AudioBus::Effects)
        {
            ma_sound_group_set_fade_in_milliseconds(group, 0.0f, 1.0f, EffectsSwellMilliseconds);
            isSwelling = true;
            swellEndsAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(2 * EffectsSwellMilliseconds);
        }
        else
        {
            TakeFadeOff(group);
        }
    }
}

bool AudioService::IsGameCovered() const
{
    return isGameCovered;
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
        case AudioBus::Voices:
            return "voices";
        case AudioBus::Splash:
            return "splash";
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
    stats.isHeard = engineHolder->IsHeard() && ma_device_is_started(&engineHolder->device) == MA_TRUE;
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
