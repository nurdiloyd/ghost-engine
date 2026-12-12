#pragma once

#include "Contexts/IAppContextUnit.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Infrastructure/WindowPainter.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class VideoEncoder;

// SCREEN RECORDING (screen-recording.md): a video of the window or of the
// game's picture, as the application draws it, in real time, into an MP4,
// with the game's sound beside it (AudioCapture, M3) unless asked not to.
// `start_recording` and `stop_recording` are its commands, and `get_state`'s
// `recording` says how it goes, in the editor and in a player alike.
//
// Unlike capture_frames (FrameCapture), which steps the game by exactly 1/60
// s a frame so that a capture repeats, a recording holds nothing: the game
// runs at the wall clock's pace, frames are taken at the rate asked for, and
// one the encoder cannot keep up with is dropped and counted, never waited
// for.
//
// A frame is taken where a screenshot is (AgentServer::ServePendingScreenshot,
// before the overlay or after it) or where capture_frames reads the game's
// picture (GameHost, after it presents), scaled into a framebuffer of the
// video's size (letterboxed, should the source change size), read into a
// pixel-pack buffer with a fence, and copied out a frame or two later, once
// the GPU has it, so no frame waits for its own. An encoder thread hands the
// copies to the system's encoder (VideoEncoder) and finishes the file; it
// also drains the mix AudioCapture caught on the audio thread, every 20 ms,
// its place in time counted in the mix's own frames from the video's first.
//
// While it records, a red frame is drawn round what is recorded, with a
// "REC" and the time in its bottom-right corner (M5): along the window's
// edges, or round the game's panel while the view recorded is on show. It is
// drawn after every frame a recording takes, overlay ones included, so no
// video has it, and before /screenshot?overlay=1 reads the window, which shows
// it as the user sees it; a plain screenshot does not.
//
// MAIN THREAD ONLY, but for the encoder thread, which touches only the frames
// it is handed and the encoder it opened. Joinable: Stop and Shutdown join it.
class ScreenRecorder : public IAppContextUnit
{
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // After the window's frame is drawn: before the overlay
    // (`afterOverlay` false) and after it. A window recording takes its frame
    // from whichever of the two it asked for.
    void AfterWindowDrawn(bool afterOverlay);
    // After GameHost presented the game's picture from `resolvedFramebuffer`,
    // of this size, for the Game view (`isGameView`) or the Scene view: a
    // recording of that view takes its frame from it.
    void AfterGamePresent(GLuint resolvedFramebuffer, int width, int height, bool isGameView);

    bool IsRecording() const;

    // The frame round what is recorded, and its label, over everything:
    // drawn once a frame by AgentServer::ServePendingScreenshot(true), after
    // the overlay recording's frame and before the overlay screenshot.
    void DrawIndicator();
    // The indicator's red: the editor hands its theme's every frame; a
    // player keeps the default.
    void UseIndicatorColor(const glm::vec4& color);
    // How round the game's panel's corners are, in points, as the editor drew
    // it this frame (0 where it fills its column); a player's game fills its
    // window, whose own corners are used.
    void NoteGamePanelCornerRadius(float cornerRadius);

    // What a recording is of.
    enum class Source
    {
        Window,
        Game,
        Scene
    };

private:
    // A frame on its way to the encoder: BGRA, top row first.
    struct EncodedFrame
    {
        std::vector<unsigned char> pixels;
        int64_t timeMicroseconds = 0;
    };

    // The encoder's thread and what it is handed. It opens the encoder
    // itself, so every call into it is made from one thread.
    struct Encoder
    {
        std::thread thread;
        std::mutex mutex;
        std::condition_variable changed;
        std::deque<EncodedFrame> queue;
        bool isClosing = false;
        // The AudioCapture session the thread drains, 0 for none.
        uint32_t audioSession = 0;
        // Set once by the thread: the encoder is open, or could not be.
        bool hasOpened = false;
        // Set by the thread as it opens: whether the file has sound, and if
        // it was asked for and has none, why.
        bool hasAudio = false;
        std::string audioWhy;
        int64_t audioFramesWritten = 0;
        bool openFailed = false;
        // Set once by the thread, as it ends: the file is finished or not.
        bool hasEnded = false;
        unsigned int framesWritten = 0;
        int64_t lastTimeMicroseconds = 0;
        std::string failure;
    };

    // A pixel-pack buffer, filled by a read the GPU has yet to finish.
    struct PackSlot
    {
        GLuint buffer = 0;
        GLsync fence = nullptr;
        int64_t timeMicroseconds = 0;
    };

    void RegisterCommands();
    void StartRecording(const nlohmann::json& args, CommandReply reply);
    // Stops taking frames and lets the encoder finish what it was handed;
    // `reply`, when given, is answered once the file is finished. `why` is
    // what ended it, for the log and the answer.
    void StopRecording(const std::string& why, CommandReply* reply);

    // Whether a frame is due this many seconds after the first, moving the
    // next one on when it is.
    bool TakesFrameAt(double secondsSinceStart);
    // The source's picture, scaled into the video's frame and read.
    void TakeFrame(GLuint sourceFramebuffer, int frameSourceWidth, int frameSourceHeight);
    // The first source frame: the video's size, the GL objects and the
    // encoder's thread.
    bool BeginWithSize(int firstSourceWidth, int firstSourceHeight);
    // Every read the GPU has finished, oldest first, handed to the encoder;
    // with `waits`, every read at all.
    void CollectReads(bool waits);
    void ReleaseGlObjects();
    // The encoder's thread is over: joined, the answer given, the state's
    // last recording written.
    void FinishEncoder();
    nlohmann::json Summary() const;

    static void EncoderLoop(Encoder* encoder, std::string path, int width, int height, int framesPerSecond,
                            int bitsPerSecond, int64_t frameMicroseconds, int audioSampleRate);

    bool isRecording = false;
    // Frames are no longer taken; the encoder is finishing the file.
    bool isFinishing = false;
    Source source = Source::Window;
    bool withOverlay = false;
    bool wantsAudio = true;
    std::string path;
    int framesPerSecond = 60;
    int maxWidth = 0;
    double maxSeconds = 0.0;
    int width = 0;
    int height = 0;
    int sourceWidth = 0;
    int sourceHeight = 0;
    std::chrono::steady_clock::time_point requestedAt;
    std::chrono::steady_clock::time_point startedAt;
    bool hasStarted = false;
    double nextFrameSeconds = 0.0;
    double recordedSeconds = 0.0;
    unsigned int framesTaken = 0;
    unsigned int framesDropped = 0;
    std::string endedBecause;

    GLuint scaleFramebuffer = 0;
    GLuint scaleColor = 0;
    std::array<PackSlot, 3> packSlots;
    // Reads in flight, oldest first, as indices into packSlots.
    std::deque<int> pendingSlots;

    std::unique_ptr<Encoder> encoder;
    // start_recording is answered once the encoder opened; stop_recording
    // once the file is finished.
    bool hasStartReply = false;
    CommandReply startReply;
    std::vector<CommandReply> stopReplies;
    // The last recording that ended, for get_state.
    nlohmann::json lastRecording;

    // The indicator (M5).
    WindowPainter painter;
    glm::vec4 indicatorColor = glm::vec4(0.875f, 0.255f, 0.255f, 1.0f);
    float gamePanelCornerRadius = 0.0f;
    // The application's frame (TimeService's count) the recorded view was
    // last presented in: the indicator is drawn round the game's panel only
    // while that view is on show.
    unsigned int lastSourcePresentedFrame = 0;
    bool hasSourcePresented = false;
    // The label's font: -2 before it is asked for, -1 when it did not read.
    int indicatorFont = -2;
};
