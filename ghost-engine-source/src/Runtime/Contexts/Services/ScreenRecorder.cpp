#include "Contexts/Services/ScreenRecorder.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/TimeService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/NativeWindow.h"
#include "Infrastructure/Audio/AudioCapture.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/VideoEncoder.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>

namespace
{
    nlohmann::json Property(const std::string& type, const std::string& description)
    {
        return {{"type", type}, {"description", description}};
    }

    // How long a recording waits for its first frame: a game recording
    // started on Home, or with the Scene view in front of a game, has none.
    constexpr double kFirstFrameWaitSeconds = 5.0;
    // The largest frame H.264's level 5.1 takes, which every encoder
    // Windows offers does: a larger source is scaled down to fit.
    constexpr int kLargestWidth = 4096;
    constexpr int kLargestHeight = 2304;
    // What the frames waiting for the encoder may hold at most, so a slow
    // encoder drops frames rather than fill the memory.
    constexpr size_t kLargestQueueBytes = 256u * 1024u * 1024u;
    // Bits a pixel a frame: 12.4 Mbit/s at 1920 x 1080 and 60 frames.
    constexpr double kBitsPerPixel = 0.1;
    // How often the encoder's thread drains the mix when no frame wakes it.
    constexpr auto kAudioDrainInterval = std::chrono::milliseconds(20);

    // The indicator's frame: its line, and how far inside the window's edge
    // a window recording's is, clear of its rounded corner.
    constexpr float kIndicatorStroke = 2.0f;
    constexpr float kIndicatorWindowInset = 2.0f;
    // The label in the frame's bottom-right corner: a dark pill holding a dot
    // and "REC m:ss", in points.
    constexpr float kLabelMargin = 10.0f;
    constexpr float kLabelHeight = 22.0f;
    constexpr float kLabelPadding = 8.0f;
    constexpr float kLabelDot = 8.0f;
    constexpr float kLabelGap = 6.0f;
    constexpr float kLabelTextSize = 13.0f;
    const glm::vec4 kLabelBackground(0.0f, 0.0f, 0.0f, 0.6f);
    const glm::vec4 kLabelText(1.0f, 1.0f, 1.0f, 0.95f);

    std::string MinutesAndSeconds(double seconds)
    {
        int whole = static_cast<int>(seconds);
        char text[16];
        std::snprintf(text, sizeof(text), "%d:%02d", whole / 60, whole % 60);
        return text;
    }


    std::string DefaultPath()
    {
        std::time_t now = std::time(nullptr);
        std::tm local = {};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        char name[64];
        std::strftime(name, sizeof(name), "recording-%Y%m%d-%H%M%S.mp4", &local);
        return (std::filesystem::path(Constants::WorkDir()) / "recordings" / name).string();
    }

    const char* SourceName(ScreenRecorder::Source source)
    {
        if (source == ScreenRecorder::Source::Game)
        {
            return "game";
        }
        return source == ScreenRecorder::Source::Scene ? "scene" : "window";
    }

    int Even(int value)
    {
        return std::max(2, value - (value % 2));
    }
}

void ScreenRecorder::Bind()
{
    RegisterCommands();
    Contexts::Get<CommandRegistry>()->AddStateSection("recording", [this]()
    {
        return Summary();
    });
}

void ScreenRecorder::Shutdown()
{
    if (isRecording)
    {
        StopRecording("the application is closing", nullptr);
    }
    if (encoder != nullptr)
    {
        {
            std::lock_guard<std::mutex> lock(encoder->mutex);
            encoder->isClosing = true;
        }
        encoder->changed.notify_all();
        if (encoder->thread.joinable())
        {
            encoder->thread.join();
        }
        FinishEncoder();
    }
    ReleaseGlObjects();
    painter.Release();
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    registry->RemoveStateSection("recording");
    registry->Unregister("start_recording");
    registry->Unregister("stop_recording");
    registry->Unregister("toggle_recording");
}

bool ScreenRecorder::IsRecording() const
{
    return isRecording;
}

void ScreenRecorder::RegisterCommands()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();

    CommandSpec start;
    start.name = "start_recording";
    start.description =
        "Start recording a video, H.264 in an MP4, of what the application draws, in real time "
        "(screen-recording.md): `view` \"window\" (the default) is the whole window as a screenshot shows it, "
        "\"game\" the game's picture alone as GameHost resolved it, as /screenshot?view=game shows it, taken "
        "only while the Game view is on show, and \"scene\" the same of the Scene view. Frames "
        "are taken at `framesPerSecond` (default 60) by the wall clock, and one the encoder cannot keep up with "
        "is dropped and counted, never waited for: the game runs at its own pace, unlike capture_frames, which "
        "steps it. `overlay` true has a window recording show the agent's glow and pointer. The game's sound is "
        "recorded beside it as AAC, the mix as the game sets it whether or not the editor is muted, unless "
        "`audio` is false. The video's size is "
        "the source's at its first frame, made even, scaled down to `maxWidth` and to 4096 x 2304 at most; a "
        "source that changes size later is letterboxed into it. Written to `path` (an absolute .mp4), or to "
        "work/recordings/recording-<date>-<time>.mp4 in the data folder. Ends with stop_recording, after "
        "`maxSeconds` (default 600), or as the application closes. Answers once the encoder is open, with the "
        "path and the size; one whose view is not drawn within 5 s fails, and a view put away later leaves a "
        "gap in the video. On Windows and macOS.";
    start.category = "state";
    start.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"view", {{"type", "string"},
                    {"enum", {"window", "game", "scene"}},
                    {"description", "What is recorded: the whole window (the default), or the game's picture "
                                    "while the Game view, or the Scene view, is on show."}}},
          {"path", Property("string", "Where the video goes, an absolute path ending in .mp4; its folder is made. "
                                      "Default: work/recordings/recording-<date>-<time>.mp4.")},
          {"framesPerSecond", {{"type", "integer"},
                               {"minimum", 1},
                               {"maximum", 120},
                               {"description", "Frames a second, 1 to 120 (default 60)."}}},
          {"maxWidth", {{"type", "integer"},
                        {"minimum", 16},
                        {"maximum", kLargestWidth},
                        {"description", "The widest the video may be, in pixels; a wider source is scaled down."}}},
          {"maxSeconds", {{"type", "number"},
                          {"minimum", 1},
                          {"maximum", 3600},
                          {"description", "Seconds after which it stops by itself, 1 to 3600 (default 600)."}}},
          {"overlay", Property("boolean", "A window recording shows the agent's glow and pointer too, as "
                                          "/screenshot?overlay=1 does (default false).")},
          {"audio", Property("boolean", "Record the game's sound beside the picture (default true): the mix "
                                        "before the editor's mute.")}}}};
    registry->Register(start, [this](const nlohmann::json& args, CommandReply reply)
    {
        StartRecording(args, reply);
    }, [this]()
    {
        std::string unavailability = VideoEncoder::Unavailability();
        if (!unavailability.empty())
        {
            return unavailability;
        }
        if (isRecording)
        {
            return std::string("A recording is already running: stop_recording ends it.");
        }
        return std::string();
    });

    CommandSpec stop;
    stop.name = "stop_recording";
    stop.description =
        "Stop the recording start_recording began and finish its file (screen-recording.md). Answers once the "
        "video is written and plays: its path, size in bytes, width and height, seconds, the frames written and "
        "the frames dropped because the encoder fell behind, and whether it has sound and how many seconds.";
    stop.category = "state";
    stop.inputSchema = {{"type", "object"}, {"properties", nlohmann::json::object()}};
    registry->Register(stop, [this](const nlohmann::json& args, CommandReply reply)
    {
        StopRecording("it was asked to stop", &reply);
    }, [this]()
    {
        if (!isRecording)
        {
            return std::string("Nothing is being recorded.");
        }
        if (isFinishing)
        {
            return std::string("The recording is already finishing its file.");
        }
        return std::string();
    });

    // The editor's key (Cmd+Shift+R, Ctrl+Shift+R on Windows) and the
    // palette's one entry for it: there is no button (screen-recording.md M4).
    CommandSpec toggle;
    toggle.name = "toggle_recording";
    toggle.description =
        "Start recording the window, as start_recording does with its defaults (the whole window, 60 frames a "
        "second, with sound, into work/recordings/), or stop the recording that runs and finish its file, as "
        "stop_recording does (screen-recording.md M4). Answers as the one it ran answers: the path once the "
        "encoder is open, or the finished video's path, size and frames.";
    toggle.category = "state";
    toggle.inputSchema = {{"type", "object"}, {"properties", nlohmann::json::object()}};
    registry->Register(toggle, [this](const nlohmann::json& args, CommandReply reply)
    {
        if (isRecording)
        {
            StopRecording("it was asked to stop", &reply);
            return;
        }
        StartRecording(nlohmann::json::object(), reply);
    }, [this]()
    {
        if (isFinishing)
        {
            return std::string("The recording is finishing its file.");
        }
        if (!isRecording)
        {
            return VideoEncoder::Unavailability();
        }
        return std::string();
    });
}

void ScreenRecorder::StartRecording(const nlohmann::json& args, CommandReply reply)
{
    std::string wantedPath = args.contains("path") ? args["path"].get<std::string>() : DefaultPath();
    // Written the system's way (backslashes on Windows), whichever way it
    // was asked for, so the answer names one path.
    std::filesystem::path filePath = std::filesystem::u8path(wantedPath).lexically_normal().make_preferred();
    if (!filePath.is_absolute())
    {
        reply.Fail("path is an absolute path.");
        return;
    }
    std::string extension = filePath.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character)
    {
        return static_cast<char>(std::tolower(character));
    });
    if (extension != ".mp4")
    {
        reply.Fail("path ends in .mp4.");
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(filePath.parent_path(), error);
    if (!std::filesystem::is_directory(filePath.parent_path(), error))
    {
        reply.Fail("The folder " + filePath.parent_path().u8string() + " cannot be made.");
        return;
    }

    std::string view = args.contains("view") ? args["view"].get<std::string>() : std::string("window");
    source = view == "game" ? Source::Game : (view == "scene" ? Source::Scene : Source::Window);
    withOverlay = args.contains("overlay") && args["overlay"].get<bool>();
    wantsAudio = !args.contains("audio") || args["audio"].get<bool>();
    path = filePath.u8string();
    framesPerSecond = args.contains("framesPerSecond") ? args["framesPerSecond"].get<int>() : 60;
    maxWidth = args.contains("maxWidth") ? args["maxWidth"].get<int>() : 0;
    maxSeconds = args.contains("maxSeconds") ? args["maxSeconds"].get<double>() : 600.0;

    isRecording = true;
    isFinishing = false;
    hasStarted = false;
    hasSourcePresented = false;
    width = 0;
    height = 0;
    sourceWidth = 0;
    sourceHeight = 0;
    nextFrameSeconds = 0.0;
    recordedSeconds = 0.0;
    framesTaken = 0;
    framesDropped = 0;
    endedBecause.clear();
    requestedAt = std::chrono::steady_clock::now();
    hasStartReply = true;
    startReply = reply;
    stopReplies.clear();
    LogService::Log(std::string("[ScreenRecorder] Recording the ") + SourceName(source) + " into " +
                    path);
}

void ScreenRecorder::StopRecording(const std::string& why, CommandReply* reply)
{
    if (!isRecording)
    {
        if (reply != nullptr)
        {
            reply->Fail("Nothing is being recorded.", lastRecording);
        }
        return;
    }
    if (reply != nullptr)
    {
        stopReplies.push_back(*reply);
    }
    if (isFinishing)
    {
        return;
    }
    isFinishing = true;
    endedBecause = why;
    LogService::Log("[ScreenRecorder] Stopping, because " + why + ".");

    if (encoder == nullptr)
    {
        // No frame was taken, so there is no file.
        FinishEncoder();
        return;
    }
    CollectReads(true);
    ReleaseGlObjects();
    // No more of the mix: the thread drains what was caught and finishes.
    AudioCapture::End();
    {
        std::lock_guard<std::mutex> lock(encoder->mutex);
        encoder->isClosing = true;
    }
    encoder->changed.notify_all();
}

void ScreenRecorder::Update()
{
    if (!isRecording)
    {
        return;
    }
    if (encoder == nullptr)
    {
        double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - requestedAt).count();
        if (!isFinishing && waited > kFirstFrameWaitSeconds)
        {
            StopRecording(std::string("no frame of the ") + SourceName(source) +
                              " was drawn in 5 seconds" +
                              (source == Source::Window ? "" : " (is a game open, with that view on show?)"),
                          nullptr);
        }
        return;
    }

    bool hasOpened = false;
    bool hasEnded = false;
    std::string failure;
    {
        std::lock_guard<std::mutex> lock(encoder->mutex);
        hasOpened = encoder->hasOpened;
        hasEnded = encoder->hasEnded;
        failure = encoder->failure;
    }
    if (hasStartReply && hasOpened)
    {
        hasStartReply = false;
        startReply.Succeed("Recording the " + std::string(SourceName(source)) + " into " + path +
                               ", " + std::to_string(width) + " x " + std::to_string(height) + " at " +
                               std::to_string(framesPerSecond) + " frames a second.",
                           Summary());
    }
    if (!isFinishing && !failure.empty())
    {
        StopRecording("the encoder stopped: " + failure, nullptr);
    }
    if (hasEnded)
    {
        FinishEncoder();
    }
}

void ScreenRecorder::AfterWindowDrawn(bool afterOverlay)
{
    if (!isRecording || isFinishing || source != Source::Window || afterOverlay != withOverlay)
    {
        return;
    }
    WindowService* windowService = Contexts::Get<WindowService>();
    if (!windowService->HasWindow())
    {
        return;
    }
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    windowService->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    if (framebufferWidth <= 0 || framebufferHeight <= 0)
    {
        return;
    }
    // The frame was just drawn into the window's framebuffer — the default
    // one, or a tab's own (TabFrame) — and that is what is bound for drawing.
    GLint windowFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &windowFramebuffer);
    TakeFrame(static_cast<GLuint>(windowFramebuffer), framebufferWidth, framebufferHeight);
}

void ScreenRecorder::AfterGamePresent(GLuint resolvedFramebuffer, int presentedWidth, int presentedHeight,
                                      bool isGameView)
{
    Source presented = isGameView ? Source::Game : Source::Scene;
    if (!isRecording || isFinishing || source != presented || presentedWidth <= 0 || presentedHeight <= 0)
    {
        return;
    }
    lastSourcePresentedFrame = Contexts::Get<TimeService>()->GetFrameCount();
    hasSourcePresented = true;
    TakeFrame(resolvedFramebuffer, presentedWidth, presentedHeight);
}

void ScreenRecorder::UseIndicatorColor(const glm::vec4& color)
{
    indicatorColor = color;
}

void ScreenRecorder::NoteGamePanelCornerRadius(float cornerRadius)
{
    gamePanelCornerRadius = cornerRadius;
}

void ScreenRecorder::DrawIndicator()
{
    if (!isRecording || isFinishing)
    {
        return;
    }
    WindowService* windowService = Contexts::Get<WindowService>();
    if (!windowService->HasWindow())
    {
        return;
    }
    int windowWidth = 0;
    int windowHeight = 0;
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    windowService->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    windowService->GetBridge()->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    if (windowWidth <= 0 || windowHeight <= 0 || framebufferWidth <= 0 || framebufferHeight <= 0)
    {
        return;
    }
    float windowCornerRadius =
        NativeWindow::CornerRadius(static_cast<GLFWwindow*>(windowService->GetNativeWindow()));

    float frameX = 0.0f;
    float frameY = 0.0f;
    float frameWidth = 0.0f;
    float frameHeight = 0.0f;
    float cornerRadius = 0.0f;
    if (source == Source::Window)
    {
        frameX = kIndicatorWindowInset;
        frameY = kIndicatorWindowInset;
        frameWidth = windowWidth - 2.0f * kIndicatorWindowInset;
        frameHeight = windowHeight - 2.0f * kIndicatorWindowInset;
        cornerRadius = std::max(windowCornerRadius - kIndicatorWindowInset, 0.0f);
    }
    else
    {
        // Round the game's panel only while the view recorded is on show: its
        // last frame presented this frame or the one before (a player's game
        // phase counts the frame on between its draw and this).
        unsigned int frame = Contexts::Get<TimeService>()->GetFrameCount();
        if (!hasSourcePresented || lastSourcePresentedFrame + 1 < frame)
        {
            return;
        }
        const GameViewport& viewport = Contexts::Get<GameHost>()->LastViewport();
        frameX = viewport.panelX;
        frameY = viewport.panelY;
        frameWidth = viewport.panelWidth;
        frameHeight = viewport.panelHeight;
        bool fillsWindow = frameX <= 0.5f && frameY <= 0.5f && frameWidth >= windowWidth - 0.5f &&
                           frameHeight >= windowHeight - 0.5f;
        cornerRadius = fillsWindow ? windowCornerRadius : gamePanelCornerRadius;
    }
    if (frameWidth <= 0.0f || frameHeight <= 0.0f)
    {
        return;
    }

    painter.Begin(windowWidth, windowHeight, framebufferWidth, framebufferHeight);
    painter.StrokeRect(frameX, frameY, frameWidth, frameHeight, indicatorColor, kIndicatorStroke, cornerRadius);

    if (indicatorFont == -2)
    {
        indicatorFont = painter.LoadFont(Constants::WorldFont);
    }
    double seconds = hasStarted
                         ? std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count()
                         : 0.0;
    std::string label = "REC " + MinutesAndSeconds(seconds);
    float textWidth = indicatorFont >= 0 ? painter.TextWidth(indicatorFont, label, kLabelTextSize) : 0.0f;
    float labelWidth = kLabelPadding + kLabelDot + (textWidth > 0.0f ? kLabelGap + textWidth : 0.0f) + kLabelPadding;
    float labelX = frameX + frameWidth - kLabelMargin - labelWidth;
    float labelY = frameY + frameHeight - kLabelMargin - kLabelHeight;
    if (labelX > frameX && labelY > frameY)
    {
        painter.FillRect(labelX, labelY, labelWidth, kLabelHeight, kLabelBackground, kLabelHeight * 0.5f);
        float dotX = labelX + kLabelPadding;
        float dotY = labelY + (kLabelHeight - kLabelDot) * 0.5f;
        painter.FillRect(dotX, dotY, kLabelDot, kLabelDot, indicatorColor, kLabelDot * 0.5f);
        if (textWidth > 0.0f)
        {
            // The line's ascent to descent is its size, centred on the pill;
            // the baseline sits a little below the middle.
            float baseline = labelY + kLabelHeight * 0.5f + kLabelTextSize * 0.32f;
            painter.DrawTextLine(indicatorFont, label, dotX + kLabelDot + kLabelGap, baseline, kLabelTextSize,
                                 kLabelText);
        }
    }
    painter.End();
}

bool ScreenRecorder::TakesFrameAt(double secondsSinceStart)
{
    if (secondsSinceStart + 1e-4 < nextFrameSeconds)
    {
        return false;
    }
    double frameSeconds = 1.0 / static_cast<double>(framesPerSecond);
    nextFrameSeconds += frameSeconds;
    // A frame late by more than one interval (a hitch, a frame rate below
    // the video's) does not owe the ones it missed: the video shows the gap.
    if (nextFrameSeconds < secondsSinceStart)
    {
        nextFrameSeconds = secondsSinceStart + frameSeconds;
    }
    return true;
}

bool ScreenRecorder::BeginWithSize(int firstSourceWidth, int firstSourceHeight)
{
    double scale = 1.0;
    if (maxWidth > 0 && firstSourceWidth > maxWidth)
    {
        scale = static_cast<double>(maxWidth) / firstSourceWidth;
    }
    scale = std::min(scale, static_cast<double>(kLargestWidth) / firstSourceWidth);
    scale = std::min(scale, static_cast<double>(kLargestHeight) / firstSourceHeight);
    sourceWidth = firstSourceWidth;
    sourceHeight = firstSourceHeight;
    width = Even(static_cast<int>(std::lround(firstSourceWidth * scale)));
    height = Even(static_cast<int>(std::lround(firstSourceHeight * scale)));

    GLint previousReadFramebuffer = 0;
    GLint previousDrawFramebuffer = 0;
    GLint previousRenderbuffer = 0;
    GLint previousPackBuffer = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDrawFramebuffer);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &previousRenderbuffer);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previousPackBuffer);

    glGenRenderbuffers(1, &scaleColor);
    glBindRenderbuffer(GL_RENDERBUFFER, scaleColor);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glGenFramebuffers(1, &scaleFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, scaleFramebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, scaleColor);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    size_t frameBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    for (PackSlot& slot : packSlots)
    {
        glGenBuffers(1, &slot.buffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, slot.buffer);
        glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(frameBytes), nullptr, GL_STREAM_READ);
        slot.fence = nullptr;
    }

    glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previousPackBuffer));
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(previousRenderbuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousReadFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDrawFramebuffer));

    if (!isComplete)
    {
        ReleaseGlObjects();
        StopRecording("its " + std::to_string(width) + " x " + std::to_string(height) +
                          " framebuffer could not be made",
                      nullptr);
        return false;
    }

    int bitsPerSecond = static_cast<int>(std::clamp(
        static_cast<double>(width) * height * framesPerSecond * kBitsPerPixel, 2.0e6, 80.0e6));
    int64_t frameMicroseconds = std::llround(1.0e6 / framesPerSecond);
    encoder = std::make_unique<Encoder>();
    // The mix from now on, which is the video's start: its first frame is
    // taken this frame.
    int audioSampleRate = 0;
    if (wantsAudio && Contexts::Get<AudioService>()->ReadStats().isRunning)
    {
        encoder->audioSession = AudioCapture::Begin();
        audioSampleRate = static_cast<int>(AudioService::SampleRate);
    }
    else if (wantsAudio)
    {
        encoder->audioWhy = "the application has no audio device";
    }
    encoder->thread = std::thread(EncoderLoop, encoder.get(), path, width, height, framesPerSecond, bitsPerSecond,
                                  frameMicroseconds, audioSampleRate);
    startedAt = std::chrono::steady_clock::now();
    hasStarted = true;
    nextFrameSeconds = 0.0;
    return true;
}

void ScreenRecorder::TakeFrame(GLuint sourceFramebuffer, int frameSourceWidth, int frameSourceHeight)
{
    CollectReads(false);
    if (!hasStarted && !BeginWithSize(frameSourceWidth, frameSourceHeight))
    {
        return;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count();
    if (seconds >= maxSeconds)
    {
        StopRecording("it reached its " + std::to_string(static_cast<int>(maxSeconds)) + " seconds", nullptr);
        return;
    }
    if (!TakesFrameAt(seconds))
    {
        return;
    }
    int slotIndex = -1;
    for (int index = 0; index < static_cast<int>(packSlots.size()); ++index)
    {
        if (packSlots[index].fence == nullptr)
        {
            slotIndex = index;
            break;
        }
    }
    if (slotIndex < 0)
    {
        // Every buffer still waits on the GPU.
        ++framesDropped;
        return;
    }

    GLint previousReadFramebuffer = 0;
    GLint previousDrawFramebuffer = 0;
    GLint previousPackBuffer = 0;
    GLint previousPackAlignment = 4;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDrawFramebuffer);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previousPackBuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previousPackAlignment);
    GLboolean wasScissored = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);

    // The source, letterboxed into the video's frame and turned upside down,
    // so the rows read back come top row first, as the encoder takes them.
    double scale = std::min(static_cast<double>(width) / frameSourceWidth,
                            static_cast<double>(height) / frameSourceHeight);
    int fittedWidth = static_cast<int>(std::lround(frameSourceWidth * scale));
    int fittedHeight = static_cast<int>(std::lround(frameSourceHeight * scale));
    int left = (width - fittedWidth) / 2;
    int bottom = (height - fittedHeight) / 2;
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sourceFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, scaleFramebuffer);
    if (fittedWidth != width || fittedHeight != height)
    {
        const GLfloat black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        glClearBufferfv(GL_COLOR, 0, black);
    }
    bool isSameSize = fittedWidth == frameSourceWidth && fittedHeight == frameSourceHeight;
    glBlitFramebuffer(0, 0, frameSourceWidth, frameSourceHeight, left, bottom + fittedHeight, left + fittedWidth,
                      bottom, GL_COLOR_BUFFER_BIT, isSameSize ? GL_NEAREST : GL_LINEAR);

    PackSlot& slot = packSlots[slotIndex];
    glBindFramebuffer(GL_READ_FRAMEBUFFER, scaleFramebuffer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, slot.buffer);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    slot.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    slot.timeMicroseconds = std::llround(seconds * 1.0e6);
    pendingSlots.push_back(slotIndex);

    glPixelStorei(GL_PACK_ALIGNMENT, previousPackAlignment);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previousPackBuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousReadFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDrawFramebuffer));
    glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    if (wasScissored == GL_TRUE)
    {
        glEnable(GL_SCISSOR_TEST);
    }

    ++framesTaken;
    recordedSeconds = seconds;
    sourceWidth = frameSourceWidth;
    sourceHeight = frameSourceHeight;
}

void ScreenRecorder::CollectReads(bool waits)
{
    if (encoder == nullptr)
    {
        return;
    }
    size_t frameBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    size_t largestQueue = std::max<size_t>(2, kLargestQueueBytes / std::max<size_t>(frameBytes, 1));
    while (!pendingSlots.empty())
    {
        PackSlot& slot = packSlots[pendingSlots.front()];
        GLenum status = glClientWaitSync(slot.fence, waits ? GL_SYNC_FLUSH_COMMANDS_BIT : 0,
                                         waits ? 1000000000ull : 0ull);
        if (status == GL_TIMEOUT_EXPIRED && !waits)
        {
            // The oldest is not done, so none after it is.
            break;
        }
        glDeleteSync(slot.fence);
        slot.fence = nullptr;
        pendingSlots.pop_front();
        if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED)
        {
            ++framesDropped;
            continue;
        }

        EncodedFrame frame;
        frame.timeMicroseconds = slot.timeMicroseconds;
        frame.pixels.resize(frameBytes);
        GLint previousPackBuffer = 0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previousPackBuffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, slot.buffer);
        void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(frameBytes),
                                        GL_MAP_READ_BIT);
        bool wasMapped = mapped != nullptr;
        if (wasMapped)
        {
            std::memcpy(frame.pixels.data(), mapped, frameBytes);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previousPackBuffer));
        if (!wasMapped)
        {
            ++framesDropped;
            continue;
        }

        bool isQueued = false;
        {
            std::lock_guard<std::mutex> lock(encoder->mutex);
            if (encoder->queue.size() < largestQueue && encoder->failure.empty())
            {
                encoder->queue.push_back(std::move(frame));
                isQueued = true;
            }
        }
        if (isQueued)
        {
            encoder->changed.notify_all();
        }
        else
        {
            ++framesDropped;
        }
    }
}

void ScreenRecorder::ReleaseGlObjects()
{
    for (PackSlot& slot : packSlots)
    {
        if (slot.fence != nullptr)
        {
            glDeleteSync(slot.fence);
            slot.fence = nullptr;
        }
        if (slot.buffer != 0)
        {
            glDeleteBuffers(1, &slot.buffer);
            slot.buffer = 0;
        }
    }
    pendingSlots.clear();
    if (scaleFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &scaleFramebuffer);
        scaleFramebuffer = 0;
    }
    if (scaleColor != 0)
    {
        glDeleteRenderbuffers(1, &scaleColor);
        scaleColor = 0;
    }
}

void ScreenRecorder::FinishEncoder()
{
    std::string failure;
    bool openFailed = false;
    unsigned int framesWritten = 0;
    int64_t lastTimeMicroseconds = 0;
    bool hasAudio = false;
    std::string audioWhy;
    int64_t audioFramesWritten = 0;
    // A recording that ended by itself (its encoder failed) has not ended
    // the capture yet.
    AudioCapture::End();
    uint64_t audioFramesDropped = AudioCapture::DroppedFrames();
    if (encoder != nullptr)
    {
        if (encoder->thread.joinable())
        {
            encoder->thread.join();
        }
        failure = encoder->failure;
        openFailed = encoder->openFailed;
        framesWritten = encoder->framesWritten;
        lastTimeMicroseconds = encoder->lastTimeMicroseconds;
        hasAudio = encoder->hasAudio;
        audioWhy = encoder->audioWhy;
        audioFramesWritten = encoder->audioFramesWritten;
        encoder.reset();
    }
    ReleaseGlObjects();

    if (endedBecause.empty())
    {
        endedBecause = openFailed ? "the encoder could not open" : "the encoder stopped";
    }
    std::error_code error;
    std::filesystem::path filePath = std::filesystem::u8path(path);
    bool hasFile = framesWritten > 0 && std::filesystem::exists(filePath, error);
    uintmax_t bytes = hasFile ? std::filesystem::file_size(filePath, error) : 0;
    double seconds = framesWritten > 0 ? lastTimeMicroseconds / 1.0e6 + 1.0 / framesPerSecond : 0.0;
    lastRecording = {{"path", hasFile ? nlohmann::json(path) : nlohmann::json()},
                     {"view", SourceName(source)},
                     {"bytes", bytes},
                     {"width", width},
                     {"height", height},
                     {"framesPerSecond", framesPerSecond},
                     {"seconds", seconds},
                     {"framesWritten", framesWritten},
                     {"framesDropped", framesDropped},
                     {"audio", hasAudio},
                     {"audioSeconds", static_cast<double>(audioFramesWritten) / AudioService::SampleRate},
                     {"audioFramesDropped", hasAudio ? audioFramesDropped : 0},
                     {"audioUnavailable", audioWhy.empty() ? nlohmann::json() : nlohmann::json(audioWhy)},
                     {"endedBecause", endedBecause},
                     {"failure", failure.empty() ? nlohmann::json() : nlohmann::json(failure)}};

    bool succeeded = failure.empty() && hasFile;
    std::string message;
    if (succeeded)
    {
        char secondsText[32];
        std::snprintf(secondsText, sizeof(secondsText), "%.1f", seconds);
        message = "Recorded " + std::string(secondsText) + " s (" + std::to_string(framesWritten) + " frames, " +
                  std::to_string(framesDropped) + " dropped) into " + path + ".";
    }
    else if (!failure.empty())
    {
        message = "The recording failed: " + failure + ".";
    }
    else
    {
        message = "The recording ended with no frame written, because " + endedBecause + ".";
    }
    LogService::Log("[ScreenRecorder] " + message);

    isRecording = false;
    isFinishing = false;
    if (hasStartReply)
    {
        hasStartReply = false;
        startReply.Fail(message, lastRecording);
    }
    std::vector<CommandReply> replies = std::move(stopReplies);
    stopReplies.clear();
    for (CommandReply& reply : replies)
    {
        if (succeeded)
        {
            reply.Succeed(message, lastRecording);
        }
        else
        {
            reply.Fail(message, lastRecording);
        }
    }
}

nlohmann::json ScreenRecorder::Summary() const
{
    nlohmann::json summary = {{"recording", isRecording},
                              {"available", VideoEncoder::Unavailability().empty()},
                              {"last", lastRecording.is_null() ? nlohmann::json() : lastRecording}};
    if (isRecording)
    {
        unsigned int framesWritten = 0;
        bool hasAudio = false;
        int64_t audioFramesWritten = 0;
        if (encoder != nullptr)
        {
            std::lock_guard<std::mutex> lock(encoder->mutex);
            framesWritten = encoder->framesWritten;
            hasAudio = encoder->hasAudio;
            audioFramesWritten = encoder->audioFramesWritten;
        }
        summary["view"] = SourceName(source);
        summary["overlay"] = withOverlay;
        summary["path"] = path;
        summary["width"] = width;
        summary["height"] = height;
        summary["sourceWidth"] = sourceWidth;
        summary["sourceHeight"] = sourceHeight;
        summary["framesPerSecond"] = framesPerSecond;
        summary["maxSeconds"] = maxSeconds;
        summary["seconds"] = recordedSeconds;
        summary["framesTaken"] = framesTaken;
        summary["framesWritten"] = framesWritten;
        summary["framesDropped"] = framesDropped;
        summary["audio"] = hasAudio;
        summary["audioSeconds"] = static_cast<double>(audioFramesWritten) / AudioService::SampleRate;
        summary["audioFramesDropped"] = hasAudio ? AudioCapture::DroppedFrames() : 0;
        summary["finishing"] = isFinishing;
    }
    return summary;
}

void ScreenRecorder::EncoderLoop(Encoder* encoder, std::string path, int width, int height, int framesPerSecond,
                                 int bitsPerSecond, int64_t frameMicroseconds, int audioSampleRate)
{
    std::string why;
    int audioChannels = audioSampleRate > 0 ? AudioCapture::Channels : 0;
    std::unique_ptr<VideoEncoder> video = VideoEncoder::Open(path, width, height, framesPerSecond, bitsPerSecond,
                                                             audioSampleRate, audioChannels, why);
    uint32_t audioSession = 0;
    {
        std::lock_guard<std::mutex> lock(encoder->mutex);
        if (video == nullptr)
        {
            encoder->openFailed = true;
            encoder->failure = why;
            encoder->queue.clear();
            encoder->hasEnded = true;
            encoder->changed.notify_all();
            return;
        }
        encoder->hasOpened = true;
        encoder->hasAudio = video->HasAudio();
        if (audioSampleRate > 0 && !video->HasAudio())
        {
            encoder->audioWhy = video->AudioUnavailability();
        }
        audioSession = encoder->audioSession;
    }

    // The mix caught so far, written while the file takes it; drained, and
    // let go, when it does not, so the ring is never left full.
    std::vector<float> audioSamples;
    bool writesAudio = video->HasAudio();
    auto drainAudio = [&]()
    {
        if (audioSession == 0)
        {
            return;
        }
        uint64_t startFrame = 0;
        while (AudioCapture::Read(audioSession, startFrame, audioSamples))
        {
            if (!writesAudio)
            {
                continue;
            }
            int64_t frameCount = static_cast<int64_t>(audioSamples.size()) / AudioCapture::Channels;
            std::string audioFailure;
            if (!video->WriteAudio(audioSamples.data(), frameCount, static_cast<int64_t>(startFrame), audioFailure))
            {
                // The picture goes on without the sound.
                writesAudio = false;
                std::lock_guard<std::mutex> lock(encoder->mutex);
                encoder->hasAudio = false;
                encoder->audioWhy = audioFailure;
                continue;
            }
            std::lock_guard<std::mutex> lock(encoder->mutex);
            encoder->audioFramesWritten = static_cast<int64_t>(startFrame) + frameCount;
        }
    };

    int64_t lastTime = -1;
    while (true)
    {
        drainAudio();
        EncodedFrame frame;
        {
            std::unique_lock<std::mutex> lock(encoder->mutex);
            encoder->changed.wait_for(lock, kAudioDrainInterval, [encoder]()
            {
                return encoder->isClosing || !encoder->queue.empty();
            });
            if (encoder->queue.empty())
            {
                if (encoder->isClosing)
                {
                    break;
                }
                continue;
            }
            frame = std::move(encoder->queue.front());
            encoder->queue.pop_front();
        }
        // Times only ever grow, a microsecond at least.
        int64_t time = std::max(frame.timeMicroseconds, lastTime + 1);
        std::string frameWhy;
        if (!video->WriteFrame(frame.pixels.data(), time, frameMicroseconds, frameWhy))
        {
            std::lock_guard<std::mutex> lock(encoder->mutex);
            encoder->failure = frameWhy;
            encoder->queue.clear();
            continue;
        }
        lastTime = time;
        std::lock_guard<std::mutex> lock(encoder->mutex);
        ++encoder->framesWritten;
        encoder->lastTimeMicroseconds = time;
    }
    // What the mix caught before the capture ended.
    drainAudio();

    std::string finishWhy;
    bool finished = video->Finish(finishWhy);
    // Released here, on the thread that opened it.
    video.reset();
    std::lock_guard<std::mutex> lock(encoder->mutex);
    if (!finished && encoder->failure.empty())
    {
        encoder->failure = finishWhy;
    }
    encoder->hasEnded = true;
    encoder->changed.notify_all();
}
