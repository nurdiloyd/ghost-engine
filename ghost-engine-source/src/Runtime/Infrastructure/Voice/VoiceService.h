#pragma once
#include "Contexts/IAppContextUnit.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class VoiceReceiver;

// Voices between the players of a game: this machine's microphone made into
// packets (VoiceCleaner), and a friend's packets into a sound
// (MakeReceiver, VoiceReceiver, which AudioService plays by StartStream). How
// the packets get from one machine to the other is the game's: it takes them
// (TakePackets) and sends them as it sends all else, loosely where its line can
// (StoreRooms::SendLoose), since a voice that is late is no use.
//
// THE MICROPHONE IS OPEN ONLY WHILE A GAME ASKS FOR IT: OpenMicrophone to
// CloseMicrophone, and closed when the game goes (GameHost). Nothing said is
// kept: 60 ms wait in memory for the gate to open, and are gone if it does not.
//
// THREADING. Every call is the main thread's. The device hands its sound to a
// ring on a thread of its own; a worker here opens and closes the device, since
// that takes longer than a frame may last, cleans and codes what is in the ring,
// and leaves packets under a mutex. The worker lives from the first call that
// needs it to Shutdown.
class VoiceService : public IAppContextUnit
{
public:
    enum class State
    {
        Closed,
        Opening,
        Open,
        // This computer has none, or the one that was open was pulled out:
        // looked for every two seconds.
        NoMicrophone,
        // Windows does not let the game have it (its privacy settings), or
        // another program holds it alone; tried again as above.
        Refused
    };

    enum class Gate
    {
        // Heard while somebody speaks; or while SetHeld says so, and then
        // whatever the microphone hears.
        ByVoice,
        Held
    };

    struct Microphone
    {
        std::string name;
        bool isDefault = false;
    };

    struct Stats
    {
        State state = State::Closed;
        std::string microphone;
        bool isSpeaking = false;
        // The last 10 ms (VoiceCleaner::Reading).
        float speech = 0.0f;
        float loudness = 0.0f;
        float gain = 1.0f;
        float echo = 0.0f;
        float friendsLoudness = 0.0f;
        std::uint64_t packets = 0;
        // Samples the worker came too late for.
        std::uint64_t dropped = 0;
    };

    VoiceService();
    ~VoiceService() override;

    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // Opens a microphone by its name, or with none the one the system calls
    // its default, and goes on asking for it until CloseMicrophone. One that is
    // open is left as it is; one of another name is changed to.
    void OpenMicrophone(const std::string& name = std::string());
    void CloseMicrophone();
    State MicrophoneState() const;

    void SetGate(Gate gate);
    void SetHeld(bool isHeld);
    // Whether this player is being heard, for a light to say so.
    bool IsSpeaking() const;

    // The packets made since the last call, oldest first.
    void TakePackets(std::vector<std::string>& outPackets);

    // The microphones as they were last looked for, and a look for them, whose
    // answer is there a moment later.
    void LookForMicrophones();
    std::vector<Microphone> Microphones() const;

    // A friend's voice, for AudioService::StartStream; what it plays is known
    // here as what may come back into the microphone.
    std::shared_ptr<VoiceReceiver> MakeReceiver();

    Stats ReadStats() const;

    // In the microphone's place, a file's sound over and over (wav, flac, mp3),
    // for trying a voice with nobody at the computer; an empty path gives the
    // microphone back. GHOST_MICROPHONE names one from the start. Where there is
    // an agent server only: a game that ships has none of it.
    bool SetTestSound(const std::string& path);

private:
    // get_state's voice, and what tries one: voice_try and voice_selftest
    // (VoiceSelfTest.cpp).
    void RegisterCommands();
    struct Worker;
    Worker& Working();
    std::unique_ptr<Worker> worker;
};
