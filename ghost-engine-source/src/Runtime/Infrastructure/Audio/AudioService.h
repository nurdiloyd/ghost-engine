#pragma once
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/IAppContextUnit.h"

#include <glm/vec3.hpp>

#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <string>
#include <vector>

// Where a sound is mixed: each bus has a volume of its own under the master's,
// which is what a settings menu offers (sands-engine.md E8).
enum class AudioBus
{
    Effects,
    Music,
    Interface,
    // The players' own, off a line (VoiceService).
    Voices,
    // A player's opening, the one bus heard while it lies over the game
    // (SetGameCovered). Not a game's to play on.
    Splash,
    Count
};

class AudioStream;

// The process's one audio device, on miniaudio's engine (sands-engine.md E8).
//
// A game makes clips once — samples it made in code, or a file decoded — and
// plays them as one-shots, fired and forgotten, or as loops it keeps a handle
// to and changes while they play. A sound given a place in the world is heard
// from there by the listener the game puts where its camera is: panned, and
// quieter with distance. Every sound is mixed on a bus. Music read from disk
// as it plays is streamed.
//
// Clips are created once and played many times. A road tool ticks a sound per
// unit bar crossed, dozens per second of drawing, and re-decoding or re-copying
// a buffer for each one would be the only expensive thing in the frame.
//
// The device is apart from the mixer, which goes on without one: a computer
// with no speakers yet, headphones pulled out or a sleep in the middle of a
// game cost it no sound but what was made meanwhile (LookAfterDevice).
//
// THREADING. Every call is the main thread's. miniaudio mixes on its own
// audio thread and keeps its node graph safe across the two itself. A clip's
// samples live in a deque, never moved, and are freed only once no sound
// reads them; a game's sounds are all stopped before its module goes
// (StopAll, from GameHost::Clear).
class AudioService : public IAppContextUnit
{
public:
    // A handle into the clip store. Invalid() is what a failed load returns, and
    // playing it is a no-op, so a missing sound never needs a call-site guard.
    using ClipId = int;
    static constexpr ClipId InvalidClip = -1;

    // A sound kept to be changed while it plays: a loop, or music. The default
    // one is no sound, and every call on it does nothing.
    struct SoundHandle
    {
        int index = -1;
        unsigned int generation = 0;
        bool IsValid() const { return index >= 0; }
    };

    // What the mixer is doing, for an agent to check by numbers.
    struct Stats
    {
        bool isRunning = false;
        // Whether a device plays it.
        bool isHeard = false;
        int playing = 0;
        int loops = 0;
        int placed = 0;
        // The output's highest sample and its RMS over about the last second.
        float peak = 0.0f;
        float rms = 0.0f;
    };

    AudioService();
    // Declared, and defined in the .cpp, because EngineHolder is only complete
    // there: the implicit destructor would have to see it wherever the service
    // is constructed, which is the whole point of hiding it.
    ~AudioService() override;

    void Bind() override;
    // Frees what has finished: one-shots at their end, released clips nothing
    // plays; and takes a sound device up again.
    void Update() override;
    void Shutdown() override;

    // Takes mono samples at `sampleRate`, the device's when left out. This is
    // what a synthesiser hands over: the Unity ClipFactory builds its ticks and
    // strikes as a float array exactly like this. A clip at another rate is
    // resampled as it plays.
    ClipId CreateClip(std::vector<float> monoSamples, unsigned int sampleRate = SampleRate);
    // The same in stereo, each frame's left sample and then its right: music.
    // Placed in the world it is heard as one point, as any sound is.
    ClipId CreateStereoClip(std::vector<float> interleavedSamples, unsigned int sampleRate = SampleRate);

    // Decodes a file (wav, flac, mp3, vorbis) to the same shape. Paths are
    // relative to the bundle's Resources directory, as Constants explains.
    ClipId LoadClip(const std::string& path);

    // Frees a clip's samples once nothing plays it. A game frees its clips
    // when it is unloaded, so building it again does not keep the old ones.
    void ReleaseClip(ClipId clip);

    // Fire and forget, on the effects bus, as it always was. False when every
    // voice is busy, which is a dropped sound and not an error: the
    // alternative is cutting one that is already audible.
    bool Play(ClipId clip, float volume = 1.0f);
    // On a bus, at a pitch (1 as made, 2 an octave up).
    bool Play(ClipId clip, AudioBus bus, float volume, float pitch = 1.0f);
    // From a place in the world.
    bool PlayAt(ClipId clip, AudioBus bus, const glm::vec3& position, float volume, float pitch = 1.0f);

    // A loop, playing until stopped; an invalid handle when every voice is busy.
    SoundHandle StartLoop(ClipId clip, AudioBus bus, float volume = 1.0f, float pitch = 1.0f);
    // Heard once through and kept meanwhile, as a loop is, to be turned down
    // or stopped: a piece of music. Once it has ended IsPlaying says so.
    SoundHandle StartOnce(ClipId clip, AudioBus bus, float volume = 1.0f, float pitch = 1.0f);
    void SetVolume(SoundHandle sound, float volume);
    void SetPitch(SoundHandle sound, float pitch);
    // Heard from there from now on, or, with `isPlaced` false, from nowhere
    // in particular, as a 2D sound is.
    void SetPosition(SoundHandle sound, const glm::vec3& position, bool isPlaced = true);
    void Stop(SoundHandle sound);
    bool IsPlaying(SoundHandle sound) const;

    // Music read from a file as it plays, looped, on the music bus.
    SoundHandle StartMusic(const std::string& path, float volume = 1.0f);

    // A sound made as it is heard (AudioStream), until it is stopped: a
    // friend's voice off a line. Kept here while it plays, and read on the
    // audio thread; placed, turned up and stopped as a loop is.
    SoundHandle StartStream(std::shared_ptr<AudioStream> stream, AudioBus bus, float volume = 1.0f);

    // Every sound, loops and music included.
    void StopAll();

    // Where the sounds placed in the world are heard from, and which way it
    // faces; up is the world's +Y.
    void SetListener(const glm::vec3& position, const glm::vec3& forward);

    void SetBusVolume(AudioBus bus, float volume);
    float BusVolume(AudioBus bus) const;
    // While a player's splash lies over the game, which runs behind it
    // already, no bus of the game's is heard, whatever is played on it: the
    // loading screen has its own sound and no other (GameHost::SetCovered).
    // The volumes stay as they are set. Once it is gone the effects swell in,
    // since a loop is in its middle by then (a wind), and the rest are heard
    // at once, so a piece of music begun then has its first note whole.
    void SetGameCovered(bool isCovered);
    bool IsGameCovered() const;
    void SetMasterVolume(float volume);
    float MasterVolume() const;
    static const char* BusName(AudioBus bus);

    // Silences the speakers without touching a volume: the editor's mute
    // button and set_audio_muted. Applied to the output after it is measured,
    // so the master and bus volumes a game's settings menu sets stay its own,
    // and get_state's audio peak and RMS still say what the game plays while
    // nothing is heard. Faded over MuteFadeFrames, so it does not click.
    void SetMuted(bool isMuted);
    bool IsMuted() const;

    Stats ReadStats() const;

    // The device's rate, which a synthesiser makes its clips at by default.
    static constexpr unsigned int SampleRate = 44100;

    // How many sounds can play at once. Beyond this, Play() drops.
    static constexpr int VoiceCount = 64;

    // How near a placed sound is heard whole, and how far it fades to.
    static constexpr float NearMetres = 3.0f;
    static constexpr float FarMetres = 150.0f;

    // How many frames muting or unmuting fades over: 10 ms at the device's rate.
    static constexpr int MuteFadeFrames = SampleRate / 100;

    // How long the effects take to come in once a player's splash is gone.
    static constexpr int EffectsSwellMilliseconds = 600;

    // The output measured on the audio thread, read on the main one, and
    // silenced there after it is measured while the main thread asks for it.
    struct Meter
    {
        std::atomic<float> peak{0.0f};
        std::atomic<float> rms{0.0f};
        std::atomic<bool> isMuted{false};
        float windowPeak = 0.0f;
        double windowSquares = 0.0;
        unsigned long long windowFrames = 0;
        // The audio thread's own: what the output is multiplied by, moved
        // toward 0 or 1 a frame at a time.
        float muteGain = 1.0f;
    };

private:
    struct Clip
    {
        std::vector<float> samples;
        unsigned int sampleRate = SampleRate;
        // 1, or 2 with each frame's samples side by side.
        unsigned int channels = 1;
        bool isReleased = false;
    };
    struct Voice;
    Voice* VoiceOf(SoundHandle sound) const;
    // A free voice set up to play `clip` on `bus`, or null; `isKept` for one
    // whose handle is handed out, so its volume glides when it is set.
    Voice* StartVoice(ClipId clip, AudioBus bus, float volume, float pitch, bool isLooping, bool isKept);
    SoundHandle HandleOf(const Voice& voice) const;
    void FreeVoice(Voice& voice);
    // What every kept sound on the mixer begins as.
    void SetUpVoice(Voice& voice, float volume, float pitch);

    // Once a few seconds: a device that stopped is started again, one that is
    // gone is looked for, and one that has come is opened.
    void LookAfterDevice();
    // The one-shots asked for while no device took the mixer's frames, which
    // would all be heard at once.
    void DropStaleSounds();
    struct DeviceWatch;
    std::unique_ptr<DeviceWatch> deviceWatch;
    std::chrono::steady_clock::time_point deviceLookedAt;
    int looksStopped = 0;

    // miniaudio's types are kept out of this header; the engine lives behind a
    // pointer so nothing that plays a sound has to compile the library.
    struct EngineHolder;
    std::unique_ptr<EngineHolder> engineHolder;

    // A deque, not a vector: the audio thread reads these buffers and a vector
    // would move them all on its next growth.
    std::deque<Clip> clips;
    float busVolumes[static_cast<int>(AudioBus::Count)] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    bool isGameCovered = false;
    // The effects coming in (SetGameCovered), and when their fade is taken
    // off them again.
    bool isSwelling = false;
    std::chrono::steady_clock::time_point swellEndsAt;
    float masterVolume = 1.0f;
    Meter meter;
    bool isRunning = false;
};
