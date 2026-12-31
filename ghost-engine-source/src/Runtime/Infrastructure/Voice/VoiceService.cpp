#include "Infrastructure/Voice/VoiceService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Audio/MiniaudioConfig.h"
#include "Infrastructure/Voice/VoiceCleaner.h"
#include "Infrastructure/Voice/VoicePackets.h"
#include "Infrastructure/Voice/VoiceReceiver.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>

using namespace VoicePackets;

namespace
{
    using Clock = std::chrono::steady_clock;

    constexpr std::chrono::seconds kTryAgainEvery(2);
    // miniaudio stops a device for a moment itself, on a thread of its own, as
    // it goes over to the system's new choice: one is gone that stays stopped.
    constexpr std::chrono::seconds kStoppedFor(1);
    // The worker looks at the ring this often: under what a packet lasts.
    constexpr std::chrono::milliseconds kWorkEvery(5);
    // So many packets nobody takes are the oldest thrown away: a game that
    // stands still does not say it all at once after.
    constexpr size_t kMostPacketsWaiting = 25;

    // Every backend but the null one, which hears silence for ever.
    std::vector<ma_backend> HearingBackends()
    {
        std::vector<ma_backend> backends;
        for (int backend = 0; backend < static_cast<int>(ma_backend_null); backend++)
        {
            backends.push_back(static_cast<ma_backend>(backend));
        }
        return backends;
    }

    // The device's samples, from its thread to the worker's: one writes, one
    // reads, and neither waits.
    struct SampleRing
    {
        static constexpr std::uint32_t Samples = 1u << 15;
        std::array<float, Samples> samples = {};
        std::atomic<std::uint32_t> written{0};
        std::atomic<std::uint32_t> taken{0};
        std::atomic<std::uint64_t> dropped{0};

        void Write(const float* from, std::uint32_t count)
        {
            const std::uint32_t at = written.load(std::memory_order_relaxed);
            const std::uint32_t room = Samples - (at - taken.load(std::memory_order_acquire));
            const std::uint32_t fits = std::min(count, room);
            for (std::uint32_t index = 0; index < fits; index++)
            {
                samples[(at + index) % Samples] = from[index];
            }
            dropped.fetch_add(count - fits, std::memory_order_relaxed);
            written.store(at + fits, std::memory_order_release);
        }

        bool Read(float* to, std::uint32_t count)
        {
            const std::uint32_t at = taken.load(std::memory_order_relaxed);
            if (written.load(std::memory_order_acquire) - at < count)
            {
                return false;
            }
            for (std::uint32_t index = 0; index < count; index++)
            {
                to[index] = samples[(at + index) % Samples];
            }
            taken.store(at + count, std::memory_order_release);
            return true;
        }

        void Empty()
        {
            taken.store(written.load(std::memory_order_acquire), std::memory_order_release);
        }
    };

    void TakeSound(ma_device* device, void* output, const void* input, ma_uint32 frameCount)
    {
        (void)output;
        if (input != nullptr)
        {
            static_cast<SampleRing*>(device->pUserData)->Write(static_cast<const float*>(input), frameCount);
        }
    }
}

struct VoiceService::Worker
{
    // What the main thread asks for and is answered, under the mutex.
    mutable std::mutex mutex;
    std::condition_variable wake;
    bool isStopping = false;
    bool isAsked = false;
    std::string askedName;
    bool isLookAsked = false;
    Gate gate = Gate::ByVoice;
    bool isHeld = false;
    std::shared_ptr<const std::vector<float>> testSound;
    std::vector<std::string> packets;
    std::vector<Microphone> microphones;
    std::vector<std::weak_ptr<VoiceReceiver>> receivers;
    Stats stats;
    std::vector<std::string> log;

    // The worker's own.
    SampleRing ring;
    VoiceCleaner cleaner;
    ma_context context;
    bool hasContext = false;
    ma_device device;
    bool isDeviceOpen = false;
    std::string openName;
    Clock::time_point triedAt;
    Clock::time_point runningAt;
    bool isTestPlayed = false;
    size_t testAt = 0;
    Clock::time_point testBegan;
    std::uint64_t testSteps = 0;

    std::thread thread;

    Worker() : thread(&Worker::Work, this)
    {
    }

    ~Worker()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            isStopping = true;
        }
        wake.notify_all();
        thread.join();
    }

    void Say(const std::string& line)
    {
        std::lock_guard<std::mutex> lock(mutex);
        log.push_back("[VoiceService] " + line);
    }

    void SetState(State state, const std::string& name)
    {
        std::lock_guard<std::mutex> lock(mutex);
        stats.state = state;
        stats.microphone = name;
    }

    bool MakeContext()
    {
        if (!hasContext)
        {
            const std::vector<ma_backend> backends = HearingBackends();
            hasContext = ma_context_init(backends.data(), static_cast<ma_uint32>(backends.size()), nullptr, &context) ==
                         MA_SUCCESS;
        }
        return hasContext;
    }

    // The microphones there are, told to the main thread; and, when `name` is
    // one of them, where it is.
    bool Look(const std::string& name, ma_device_id& outId, bool& outHasAny)
    {
        std::vector<Microphone> found;
        bool isFound = false;
        ma_device_info* devices = nullptr;
        ma_uint32 count = 0;
        if (MakeContext() && ma_context_get_devices(&context, nullptr, nullptr, &devices, &count) == MA_SUCCESS)
        {
            for (ma_uint32 index = 0; index < count; index++)
            {
                found.push_back({devices[index].name, devices[index].isDefault == MA_TRUE});
                if (!isFound && !name.empty() && name == devices[index].name)
                {
                    outId = devices[index].id;
                    isFound = true;
                }
            }
        }
        outHasAny = !found.empty();
        std::lock_guard<std::mutex> lock(mutex);
        microphones = std::move(found);
        return isFound;
    }

    void Open(const std::string& name)
    {
        triedAt = Clock::now();
        openName = name;
        SetState(State::Opening, name);
#ifdef __APPLE__
        // A Mac ends a program that asks for the microphone with no word in its
        // Info.plist of what for, and no bundle here has one yet.
        SetState(State::NoMicrophone, name);
#else
        ma_device_id id = {};
        bool hasAny = false;
        const bool isNamed = Look(name, id, hasAny);
        if (!hasAny)
        {
            SetState(State::NoMicrophone, name);
            return;
        }
        ma_device_config config = ma_device_config_init(ma_device_type_capture);
        // One that is not there now is not waited for: the default is heard.
        config.capture.pDeviceID = isNamed ? &id : nullptr;
        config.capture.format = ma_format_f32;
        config.capture.channels = 1;
        config.sampleRate = SampleRate;
        config.periodSizeInMilliseconds = 10;
        config.dataCallback = &TakeSound;
        config.pUserData = &ring;
        ring.Empty();
        ma_result result = ma_device_init(&context, &config, &device);
        if (result == MA_SUCCESS)
        {
            result = ma_device_start(&device);
            if (result != MA_SUCCESS)
            {
                ma_device_uninit(&device);
            }
        }
        if (result != MA_SUCCESS)
        {
            const bool isNone = result == MA_NO_DEVICE || result == MA_DOES_NOT_EXIST;
            SetState(isNone ? State::NoMicrophone : State::Refused, name);
            Say(std::string("The microphone was not opened: ") + ma_result_description(result) + ".");
            return;
        }
        isDeviceOpen = true;
        runningAt = Clock::now();
        SetState(State::Open, name);
        Say("The microphone is open.");
#endif
    }

    void Close()
    {
        if (isDeviceOpen)
        {
            ma_device_uninit(&device);
            isDeviceOpen = false;
            Say("The microphone is closed.");
        }
        ring.Empty();
        std::vector<std::string> last;
        cleaner.Finish(last);
        std::lock_guard<std::mutex> lock(mutex);
        packets.insert(packets.end(), last.begin(), last.end());
        stats.isSpeaking = false;
    }

    // Ten milliseconds of sound worked on.
    void Clean(const float* samples)
    {
        Gate gateNow = Gate::ByVoice;
        bool isHeldNow = false;
        double squares = 0.0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            gateNow = gate;
            isHeldNow = isHeld;
            for (size_t index = 0; index < receivers.size();)
            {
                const std::shared_ptr<VoiceReceiver> receiver = receivers[index].lock();
                if (receiver == nullptr)
                {
                    receivers.erase(receivers.begin() + static_cast<std::ptrdiff_t>(index));
                    continue;
                }
                squares += static_cast<double>(receiver->LoudnessNow()) * receiver->LoudnessNow();
                index++;
            }
        }
        const float friendsLoudness = static_cast<float>(std::sqrt(squares));
        std::vector<std::string> made;
        cleaner.Step(samples, friendsLoudness,
                     (gateNow == Gate::Held) ? VoiceCleaner::Gate::Held : VoiceCleaner::Gate::ByVoice, isHeldNow, made);
        const VoiceCleaner::Reading& reading = cleaner.Now();
        std::lock_guard<std::mutex> lock(mutex);
        stats.isSpeaking = reading.isSpeaking;
        stats.speech = reading.speech;
        stats.loudness = reading.loudness;
        stats.gain = reading.gain;
        stats.echo = reading.echo;
        stats.friendsLoudness = friendsLoudness;
        stats.packets += made.size();
        stats.dropped = ring.dropped.load(std::memory_order_relaxed);
        packets.insert(packets.end(), made.begin(), made.end());
        if (packets.size() > kMostPacketsWaiting)
        {
            packets.erase(packets.begin(), packets.end() - static_cast<std::ptrdiff_t>(kMostPacketsWaiting));
        }
    }

    // The file's sound at the pace a microphone would give it.
    void PlayTest(const std::vector<float>& sound)
    {
        const Clock::time_point now = Clock::now();
        if (!isTestPlayed)
        {
            isTestPlayed = true;
            testBegan = now;
            testSteps = 0;
            testAt = 0;
            SetState(State::Open, "a file");
        }
        const std::uint64_t owed =
            static_cast<std::uint64_t>(std::chrono::duration<double>(now - testBegan).count() * SampleRate / StepSamples);
        // One that stood still does not say it all at once.
        testSteps = std::max(testSteps, (owed > 20) ? owed - 20 : 0);
        for (; testSteps < owed; testSteps++)
        {
            float samples[StepSamples];
            for (float& sample : samples)
            {
                sample = sound[testAt];
                testAt = (testAt + 1) % sound.size();
            }
            Clean(samples);
        }
    }

    void Work()
    {
        std::unique_lock<std::mutex> lock(mutex);
        while (!isStopping)
        {
            const bool isWanted = isAsked;
            const std::string name = askedName;
            const bool isLooking = isLookAsked;
            isLookAsked = false;
            const std::shared_ptr<const std::vector<float>> sound = testSound;
            lock.unlock();

            if (isLooking)
            {
                ma_device_id id = {};
                bool hasAny = false;
                Look(std::string(), id, hasAny);
            }
            const bool isTest = sound != nullptr;
            if ((isDeviceOpen && (!isWanted || isTest || name != openName)) || (isTestPlayed && (!isWanted || !isTest)))
            {
                isTestPlayed = false;
                Close();
                triedAt = Clock::time_point();
            }
            if (!isWanted)
            {
                SetState(State::Closed, std::string());
                triedAt = Clock::time_point();
            }
            else if (isTest)
            {
                PlayTest(*sound);
            }
            else if (isDeviceOpen)
            {
                const Clock::time_point now = Clock::now();
                if (ma_device_get_state(&device) != ma_device_state_stopped)
                {
                    runningAt = now;
                }
                else if (now - runningAt >= kStoppedFor)
                {
                    // Pulled out, and the system has no other to go over to.
                    Close();
                    SetState(State::NoMicrophone, name);
                    triedAt = now;
                }
            }
            else if (name != openName || Clock::now() - triedAt >= kTryAgainEvery)
            {
                Open(name);
            }
            float samples[StepSamples];
            while (isDeviceOpen && ring.Read(samples, StepSamples))
            {
                Clean(samples);
            }

            lock.lock();
            if (isWanted)
            {
                wake.wait_for(lock, kWorkEvery, [this]() { return isStopping; });
            }
            else
            {
                wake.wait(lock, [this]() { return isStopping || isAsked || isLookAsked; });
            }
        }
        lock.unlock();
        if (isDeviceOpen)
        {
            ma_device_uninit(&device);
            isDeviceOpen = false;
        }
        if (hasContext)
        {
            ma_context_uninit(&context);
            hasContext = false;
        }
    }
};

VoiceService::VoiceService() = default;

VoiceService::~VoiceService() = default;

VoiceService::Worker& VoiceService::Working()
{
    if (worker == nullptr)
    {
        worker = std::make_unique<Worker>();
    }
    return *worker;
}

void VoiceService::Bind()
{
    RegisterCommands();
#ifdef GHOST_AGENT_SERVER
    const char* named = std::getenv("GHOST_MICROPHONE");
    if (named != nullptr && named[0] != '\0')
    {
        SetTestSound(named);
    }
#endif
}

void VoiceService::Update()
{
    if (worker == nullptr)
    {
        return;
    }
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lock(worker->mutex);
        lines.swap(worker->log);
    }
    for (const std::string& line : lines)
    {
        LogService::Log(line);
    }
}

void VoiceService::Shutdown()
{
    worker.reset();
}

void VoiceService::OpenMicrophone(const std::string& name)
{
    Worker& working = Working();
    {
        std::lock_guard<std::mutex> lock(working.mutex);
        if (working.isAsked && working.askedName == name)
        {
            return;
        }
        working.isAsked = true;
        working.askedName = name;
        working.stats.state = State::Opening;
    }
    working.wake.notify_all();
}

void VoiceService::CloseMicrophone()
{
    if (worker == nullptr)
    {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(worker->mutex);
        worker->isAsked = false;
        worker->isHeld = false;
    }
    worker->wake.notify_all();
}

VoiceService::State VoiceService::MicrophoneState() const
{
    return ReadStats().state;
}

void VoiceService::SetGate(Gate gate)
{
    Worker& working = Working();
    std::lock_guard<std::mutex> lock(working.mutex);
    working.gate = gate;
}

void VoiceService::SetHeld(bool isHeld)
{
    Worker& working = Working();
    std::lock_guard<std::mutex> lock(working.mutex);
    working.isHeld = isHeld;
}

bool VoiceService::IsSpeaking() const
{
    return ReadStats().isSpeaking;
}

void VoiceService::TakePackets(std::vector<std::string>& outPackets)
{
    if (worker == nullptr)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(worker->mutex);
    outPackets.insert(outPackets.end(), worker->packets.begin(), worker->packets.end());
    worker->packets.clear();
}

void VoiceService::LookForMicrophones()
{
    Worker& working = Working();
    {
        std::lock_guard<std::mutex> lock(working.mutex);
        working.isLookAsked = true;
    }
    working.wake.notify_all();
}

std::vector<VoiceService::Microphone> VoiceService::Microphones() const
{
    if (worker == nullptr)
    {
        return {};
    }
    std::lock_guard<std::mutex> lock(worker->mutex);
    return worker->microphones;
}

std::shared_ptr<VoiceReceiver> VoiceService::MakeReceiver()
{
    std::shared_ptr<VoiceReceiver> receiver = std::make_shared<VoiceReceiver>();
    Worker& working = Working();
    std::lock_guard<std::mutex> lock(working.mutex);
    working.receivers.push_back(receiver);
    return receiver;
}

VoiceService::Stats VoiceService::ReadStats() const
{
    if (worker == nullptr)
    {
        return Stats();
    }
    std::lock_guard<std::mutex> lock(worker->mutex);
    return worker->stats;
}

bool VoiceService::SetTestSound(const std::string& path)
{
#ifdef GHOST_AGENT_SERVER
    std::shared_ptr<const std::vector<float>> sound;
    if (!path.empty())
    {
        ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, SampleRate);
        ma_uint64 frameCount = 0;
        void* frames = nullptr;
        if (ma_decode_file(path.c_str(), &config, &frameCount, &frames) != MA_SUCCESS || frameCount == 0)
        {
            LogService::Error("[VoiceService] No sound to try with in " + path);
            return false;
        }
        sound = std::make_shared<const std::vector<float>>(static_cast<const float*>(frames),
                                                           static_cast<const float*>(frames) + frameCount);
        ma_free(frames, nullptr);
        LogService::Log("[VoiceService] " + path + " is heard in the microphone's place.");
    }
    Worker& working = Working();
    std::lock_guard<std::mutex> lock(working.mutex);
    working.testSound = sound;
    return true;
#else
    (void)path;
    return false;
#endif
}
