#include "Contexts/Services/CommandRegistry.h"

#include "Contexts/Contexts.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/TimeService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Bridges/NativeWindow.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/QualityJson.h"
#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>

namespace
{
    bool IsValidCommandName(const std::string& name)
    {
        if (name.empty() || name.size() > 64 || name[0] < 'a' || name[0] > 'z')
        {
            return false;
        }
        for (char character : name)
        {
            bool isAllowed = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
                             character == '_';
            if (!isAllowed)
            {
                return false;
            }
        }
        return true;
    }

    // Whether a value is of a JSON Schema type. An integer is a number with no
    // fraction, however it was written, since "2.0" and "2" mean the same.
    bool IsOfSchemaType(const nlohmann::json& value, const std::string& type)
    {
        if (type == "string")
        {
            return value.is_string();
        }
        if (type == "number")
        {
            return value.is_number();
        }
        if (type == "integer")
        {
            if (value.is_number_integer())
            {
                return true;
            }
            return value.is_number_float() && std::floor(value.get<double>()) == value.get<double>();
        }
        if (type == "boolean")
        {
            return value.is_boolean();
        }
        if (type == "array")
        {
            return value.is_array();
        }
        if (type == "object")
        {
            return value.is_object();
        }
        if (type == "null")
        {
            return value.is_null();
        }
        return true;
    }

    size_t EditDistance(const std::string& first, const std::string& second)
    {
        std::vector<size_t> previousRow(second.size() + 1);
        std::vector<size_t> currentRow(second.size() + 1);
        for (size_t column = 0; column <= second.size(); ++column)
        {
            previousRow[column] = column;
        }
        for (size_t row = 1; row <= first.size(); ++row)
        {
            currentRow[0] = row;
            for (size_t column = 1; column <= second.size(); ++column)
            {
                size_t substitution = previousRow[column - 1] + (first[row - 1] == second[column - 1] ? 0 : 1);
                currentRow[column] = std::min({previousRow[column] + 1, currentRow[column - 1] + 1, substitution});
            }
            std::swap(previousRow, currentRow);
        }
        return previousRow[second.size()];
    }
}

CommandReply::CommandReply() : state(std::make_shared<State>())
{
}

void CommandReply::Succeed(const std::string& message, const nlohmann::json& data)
{
    Give(true, message, data);
}

void CommandReply::Fail(const std::string& message, const nlohmann::json& data)
{
    Give(false, message, data);
}

void CommandReply::Give(bool succeeded, const std::string& message, const nlohmann::json& data)
{
    std::function<void(bool, const std::string&)> onDone;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        // Given once: a handler that answers twice keeps its first answer, the
        // one a waiting agent may already have read.
        if (state->isDone)
        {
            return;
        }
        state->isDone = true;
        state->succeeded = succeeded;
        state->message = message;
        state->data = data;
        onDone = state->onDone;
    }
    state->doneChanged.notify_all();

    // Outside the lock: whatever it does may ask this reply what it says.
    if (onDone)
    {
        onDone(succeeded, message);
    }
}

bool CommandReply::IsDone() const
{
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->isDone;
}

bool CommandReply::WaitFor(double seconds) const
{
    std::unique_lock<std::mutex> lock(state->mutex);
    return state->doneChanged.wait_for(lock, std::chrono::duration<double>(seconds), [this]()
    {
        return state->isDone;
    });
}

bool CommandReply::Succeeded() const
{
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->succeeded;
}

std::string CommandReply::Message() const
{
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->message;
}

nlohmann::json CommandReply::Data() const
{
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->data;
}

void CommandReply::SetOnDone(std::function<void(bool succeeded, const std::string& message)> onDone)
{
    bool isDone = false;
    bool succeeded = false;
    std::string message;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->onDone = onDone;
        isDone = state->isDone;
        succeeded = state->succeeded;
        message = state->message;
    }

    // Set after the answer was given: it is still told, once.
    if (isDone && onDone)
    {
        onDone(succeeded, message);
    }
}

void CommandRegistry::Bind()
{
    // The one command every application has: what the state sections say,
    // whoever registered them.
    CommandSpec getState;
    getState.name = "get_state";
    getState.description = "Read the application's state: what is open, what is selected, the view, the Scene "
                           "camera, whether a game is running, the build and the edit history. Changes nothing.";
    getState.category = "state";
    getState.readsOnly = true;
    Register(getState, [this](const nlohmann::json&, CommandReply reply)
    {
        reply.Succeed("The application's state.", ReadState());
    });

    // A size a measurement or a screenshot can state, and be taken at again:
    // the editor's and a player's alike.
    CommandSpec setWindowSize;
    setWindowSize.name = "set_window_size";
    setWindowSize.description = "Resize the window to `points`, [width, height] in the points /input takes, 1 to "
                                "16384 each, so a measurement or a screenshot is taken at a size it can state and "
                                "come back to. macOS does not hold a size asked for this way to the window's "
                                "minimum (the editor's is 840 by 600), so ask for one at least that large. In a "
                                "player it makes the window a framed one of that size for this session, whatever "
                                "its display mode, without writing it to the game's display settings "
                                "(set_display does). Answers with the size asked for; get_state's window has the "
                                "size it became, a frame later.";
    setWindowSize.category = "editor";
    setWindowSize.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"points", {{"type", "array"}, {"description", "The window's width and height, in points."}}}}},
        {"required", {"points"}}};
    Register(setWindowSize, [](const nlohmann::json& args, CommandReply reply)
    {
        // Past this a window is no window any display shows, and an int it is
        // rounded into would overflow.
        constexpr double kLargestSide = 16384.0;
        const nlohmann::json& points = args["points"];
        if (points.size() != 2 || !points[0].is_number() || !points[1].is_number() || points[0].get<double>() < 1.0 ||
            points[1].get<double>() < 1.0 || points[0].get<double>() > kLargestSide ||
            points[1].get<double>() > kLargestSide)
        {
            reply.Fail("points is [width, height], each 1 to 16384.");
            return;
        }
        WindowService* windowService = Contexts::Get<WindowService>();
        if (!windowService->HasWindow())
        {
            reply.Fail("There is no window.");
            return;
        }
        IGLBridge* bridge = windowService->GetBridge();
        int width = static_cast<int>(std::lround(points[0].get<double>()));
        int height = static_cast<int>(std::lround(points[1].get<double>()));
        if (windowService->IsWindowTheGame())
        {
            // A measurement's window, framed and kept for the session only.
            DisplaySettings session = windowService->Display();
            session.mode = DisplayMode::Windowed;
            session.windowWidth = std::clamp(width, DisplaySettings::MinimumWindowSide, DisplaySettings::MaximumWindowSide);
            session.windowHeight =
                std::clamp(height, DisplaySettings::MinimumWindowSide, DisplaySettings::MaximumWindowSide);
            std::string error;
            if (!windowService->ApplyDisplay(session, false, error))
            {
                reply.Fail(error);
                return;
            }
            reply.Succeed("Asked for a " + std::to_string(width) + " by " + std::to_string(height) +
                              " point window, framed, for this session.",
                          {{"points", {width, height}}});
            return;
        }
        // GLFW counts a window in points on macOS and in pixels elsewhere; the
        // bridge reads it back in points either way (GLBridge::GetWindowSize).
        double scale = 1.0;
#ifndef __APPLE__
        scale = bridge->GetContentScale();
#endif
        glfwSetWindowSize(static_cast<GLFWwindow*>(bridge->GetNativeWindow()),
                          static_cast<int>(std::lround(width * scale)), static_cast<int>(std::lround(height * scale)));
        reply.Succeed("Asked for a " + std::to_string(width) + " by " + std::to_string(height) + " point window.",
                      {{"points", {width, height}}});
    });

#ifdef GHOST_DEBUG_HOOKS
    // editor-tabs.md M0's levers: whether a window that is not shown still
    // draws and serves, and whether two can change places unseen.
    CommandSpec setWindowVisible;
    setWindowVisible.name = "set_window_visible";
    setWindowVisible.description =
        "Show or hide the window (`visible`), as a tab that hands its place to another would: hidden is never "
        "minimized, so the window keeps its size and goes on drawing frames nobody sees. Showing it logs how many "
        "milliseconds passed from the request to its first frame swapped ('[Window] First frame shown'). Refused "
        "in a tab of a window, whose own window nothing draws into (it would be a black one on the desktop): the "
        "window seen is its shell's. A test hook. Answers whether it is visible now; get_state's window says so "
        "too, with its frame.";
    setWindowVisible.category = "editor";
    setWindowVisible.inputSchema = {
        {"type", "object"},
        {"properties", {{"visible", {{"type", "boolean"}, {"description", "true to show it, false to hide it."}}}}},
        {"required", {"visible"}}};
    Register(setWindowVisible, [](const nlohmann::json& args, CommandReply reply)
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        if (!windowService->HasWindow())
        {
            reply.Fail("There is no window.");
            return;
        }
        bool isVisible = args["visible"].get<bool>();
        if (isVisible && windowService->IsOwnWindowKeptHidden())
        {
            reply.Fail(windowService->WhyWindowIsKeptHidden());
            return;
        }
        windowService->SetWindowVisible(isVisible);
        bool isVisibleNow = windowService->IsWindowVisible();
        reply.Succeed(isVisibleNow ? "The window is shown." : "The window is hidden.", {{"visible", isVisibleNow}});
    });

    CommandSpec setWindowFrame;
    setWindowFrame.name = "set_window_frame";
    setWindowFrame.description =
        "Place and size the window: `frame` is [x, y, width, height] in window points, its top-left corner on the "
        "desktop and its size, as get_state's window.frame reads it, so one window's frame can be set on another "
        "(the handover of editor-tabs.md). On Windows it is the window's whole rectangle, its invisible resize "
        "edges included, which is larger than `points`. Works shown or hidden, and never brings the window to the "
        "front. Refused in a tab of a window, whose own window is never seen: the window is its shell's. Debug "
        "only. Answers the frame it became.";
    setWindowFrame.category = "editor";
    setWindowFrame.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"frame", {{"type", "array"}, {"description", "[x, y, width, height], in window points."}}}}},
        {"required", {"frame"}}};
    Register(setWindowFrame, [](const nlohmann::json& args, CommandReply reply)
    {
        constexpr double kLargestSide = 16384.0;
        const nlohmann::json& frame = args["frame"];
        bool isWellFormed = frame.size() == 4;
        for (size_t index = 0; isWellFormed && index < frame.size(); index++)
        {
            isWellFormed = frame[index].is_number() && std::abs(frame[index].get<double>()) <= kLargestSide;
        }
        if (!isWellFormed || frame[2].get<double>() < 1.0 || frame[3].get<double>() < 1.0)
        {
            reply.Fail("frame is [x, y, width, height]: the size 1 to 16384 each way, the corner within 16384.");
            return;
        }
        WindowService* windowService = Contexts::Get<WindowService>();
        if (!windowService->HasWindow())
        {
            reply.Fail("There is no window.");
            return;
        }
        if (windowService->IsOwnWindowKeptHidden())
        {
            reply.Fail(windowService->WhyWindowIsKeptHidden());
            return;
        }
        windowService->SetWindowFrame(static_cast<int>(std::lround(frame[0].get<double>())),
                                      static_cast<int>(std::lround(frame[1].get<double>())),
                                      static_cast<int>(std::lround(frame[2].get<double>())),
                                      static_cast<int>(std::lround(frame[3].get<double>())));
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        windowService->ReadWindowFrame(&x, &y, &width, &height);
        reply.Succeed("The window stands at " + std::to_string(x) + ", " + std::to_string(y) + ", " +
                          std::to_string(width) + " by " + std::to_string(height) + " points.",
                      {{"frame", {x, y, width, height}}});
    });
#endif

    // The window, in the points /input takes and the pixels /screenshot gives:
    // what an agent needs to turn one into the other. With whether it is
    // shown, where it stands, and how many frames it has swapped, which two
    // readings turn into frames a second (editor-tabs.md M0).
    AddStateSection("window", []()
    {
        nlohmann::json window = nlohmann::json::object();
        WindowService* windowService = Contexts::Get<WindowService>();
        if (!windowService->HasWindow())
        {
            return window;
        }
        int width = 0;
        int height = 0;
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        windowService->GetBridge()->GetWindowSize(&width, &height);
        windowService->GetBridge()->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        window["points"] = {width, height};
        window["pixels"] = {framebufferWidth, framebufferHeight};
        window["contentScale"] = (width > 0) ? static_cast<double>(framebufferWidth) / width : 1.0;
        int x = 0;
        int y = 0;
        int frameWidth = 0;
        int frameHeight = 0;
        windowService->ReadWindowFrame(&x, &y, &frameWidth, &frameHeight);
        window["frame"] = {x, y, frameWidth, frameHeight};
        window["visible"] = windowService->IsWindowVisible();
        window["focused"] = windowService->GetBridge()->IsWindowFocused();
        window["foreground"] = windowService->IsWindowForeground();
        window["swaps"] = Contexts::Get<TimeService>()->NextSwap();
        window["clockSeconds"] = windowService->GetBridge()->GetTime();
        // The user's touches by where they came from, since the start, and
        // how long since the last: what wakes an editor that waits between
        // frames (editor-performance.md M4 (2)).
        nlohmann::json touches = nlohmann::json::object();
        for (int index = 0; index < static_cast<int>(WindowService::Touch::Count); index++)
        {
            WindowService::Touch touch = static_cast<WindowService::Touch>(index);
            touches[WindowService::TouchName(touch)] = WindowService::TouchCount(touch);
        }
        window["touches"] = touches;
        double sinceTouch = WindowService::SecondsSinceUserInput();
        window["secondsSinceTouch"] = std::isfinite(sinceTouch) ? nlohmann::json(sinceTouch) : nlohmann::json(nullptr);
        return window;
    });

    // A shipped game's display (sands-engine.md E10): the mode, vsync and the
    // render scale, as its settings menu sets them through WindowService.
    CommandSpec setDisplay;
    setDisplay.name = "set_display";
    setDisplay.description =
        "Set how a player's window is shown, as the game's settings menu does, and keep it in the game's display "
        "settings (display.json in its data folder), so the game opens that way next time: `mode` borderless (a "
        "window with no frame over the whole display, the menu bar and Dock hidden while it is in front: the "
        "default), fullscreen (macOS's own, a Space of its own) or windowed; `windowSize` [width, height] in points "
        "for windowed, 320 to 16384 each; `vsync`; `frameLimit`, the most frames a second, 20 to 1000, or 0 for "
        "none; `renderScale` 0.5 to 1, how many of the window's pixels the "
        "game's 3D is drawn at before it is stretched to them, or 0 for auto (no more pixels than 1920 by 1080, or than quality's autoLines have). "
        "What is left out stays. In the editor they are kept and change nothing, since the editor's window is its "
        "own. Answers with get_state's display.";
    setDisplay.category = "state";
    setDisplay.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"mode", {{"type", "string"}, {"enum", {"borderless", "fullscreen", "windowed"}}}},
          {"windowSize", {{"type", "array"}, {"description", "The windowed window's [width, height], in points."}}},
          {"vsync", {{"type", "boolean"}}},
          {"frameLimit", {{"type", "integer"}, {"minimum", 0}, {"maximum", 1000}}},
          {"renderScale",
           {{"type", "number"}, {"minimum", 0}, {"maximum", 1}, {"description", "0.5 to 1, or 0 for auto."}}},
          {"quality",
           {{"type", "object"},
            {"description",
             "What the picture is drawn with, each key optional: textureLargestSide (0 as authored, or 256 to 8192 "
             "texels), shadowMapSize (0 the engine's, or 1024 to 8192), samples (1, 2 or 4), ambientOcclusion, "
             "contactShadows, softShadows (booleans), lampShadows (how many lamps that cast shadows do, the "
             "nearest first, 0 to 16), groundDetail (a boolean: a ground layer's grains, stones, speckle and "
             "glitter), autoLines (540 to 2160, the lines of a sixteen to nine picture that a render scale of auto "
             "keeps to), sharpness (0 to 1, for a render scale under 1). These apply in the editor too."}}}}}};
    Register(setDisplay, [this](const nlohmann::json& args, CommandReply reply)
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        DisplaySettings wanted = windowService->Display();
        if (args.contains("mode"))
        {
            DisplayModeFromName(args["mode"].get<std::string>(), wanted.mode);
        }
        if (args.contains("windowSize"))
        {
            const nlohmann::json& size = args["windowSize"];
            if (size.size() != 2 || !size[0].is_number_integer() || !size[1].is_number_integer())
            {
                reply.Fail("windowSize is [width, height], whole points.");
                return;
            }
            wanted.windowWidth = size[0].get<int>();
            wanted.windowHeight = size[1].get<int>();
        }
        if (args.contains("vsync"))
        {
            wanted.isVsyncOn = args["vsync"].get<bool>();
        }
        if (args.contains("frameLimit"))
        {
            wanted.frameLimit = args["frameLimit"].get<int>();
        }
        if (args.contains("renderScale"))
        {
            wanted.renderScale = args["renderScale"].get<float>();
        }
        if (args.contains("quality"))
        {
            ReadQualityJson(args["quality"], wanted.quality);
        }
        std::string error;
        if (!windowService->ApplyDisplay(wanted, true, error))
        {
            reply.Fail(error, ReadState()["display"]);
            return;
        }
        reply.Succeed(windowService->IsWindowTheGame()
                          ? "The window is shown so, and it is kept."
                          : "Kept; the editor's window is its own, so only the quality is drawn so.",
                      ReadState()["display"]);
    });

    AddStateSection("display", []()
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        const DisplaySettings& settings = windowService->Display();
        nlohmann::json display = {{"windowIsTheGame", windowService->IsWindowTheGame()},
                                  {"mode", DisplayModeName(settings.mode)},
                                  {"windowSize", {settings.windowWidth, settings.windowHeight}},
                                  {"vsync", settings.isVsyncOn},
                                  {"frameLimit", settings.frameLimit},
                                  {"quality", QualityJson(settings.quality)},
                                  {"settingsFile", windowService->SettingsPath()}};
        if (settings.renderScale > 0.0f)
        {
            display["renderScale"] = settings.renderScale;
        }
        else
        {
            display["renderScale"] = "auto";
        }
        if (!windowService->HasWindow())
        {
            return display;
        }
        IGLBridge* bridge = windowService->GetBridge();
        display["modeNow"] = DisplayModeName(bridge->CurrentDisplayMode());
        GLFWwindow* window = static_cast<GLFWwindow*>(bridge->GetNativeWindow());
        display["systemFullscreen"] = NativeWindow::IsInSystemFullscreen(window);
        display["menuBarHidden"] = NativeWindow::IsMenuBarHidden();
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        float scale = windowService->RenderScaleFor(framebufferWidth, framebufferHeight);
        display["renderScaleNow"] = scale;
        display["targetPixels"] = {std::max(1, static_cast<int>(std::lround(framebufferWidth * scale))),
                                   std::max(1, static_cast<int>(std::lround(framebufferHeight * scale)))};
        DisplayInfo info = windowService->CurrentDisplay();
        display["screen"] = {{"name", info.name},
                             {"points", {info.pointWidth, info.pointHeight}},
                             {"pixels", {info.pixelWidth, info.pixelHeight}},
                             {"refreshRate", info.refreshRate}};
        return display;
    });

    // The mixer (sands-engine.md E8): what plays, each bus's volume, and how
    // loud the output was over the last second, for an agent to check a sound
    // by numbers rather than by ear.
    AddStateSection("audio", []()
    {
        AudioService* audio = Contexts::Get<AudioService>();
        AudioService::Stats stats = audio->ReadStats();
        nlohmann::json buses = nlohmann::json::object();
        for (int bus = 0; bus < static_cast<int>(AudioBus::Count); bus++)
        {
            buses[AudioService::BusName(static_cast<AudioBus>(bus))] = audio->BusVolume(static_cast<AudioBus>(bus));
        }
        return nlohmann::json{{"running", stats.isRunning},
                              {"heard", stats.isHeard},
                              {"playing", stats.playing},
                              {"loops", stats.loops},
                              {"placed", stats.placed},
                              {"master", audio->MasterVolume()},
                              {"muted", audio->IsMuted()},
                              {"gameCovered", audio->IsGameCovered()},
                              {"buses", buses},
                              {"peak", stats.peak},
                              {"rms", stats.rms}};
    });

    CommandSpec setAudioVolume;
    setAudioVolume.name = "set_audio_volume";
    setAudioVolume.description =
        "Set the mixer's volumes, 0 to 1: `master`, and a bus's (`effects`, `music`, `interface`, `voices`), as a game's "
        "settings menu does; what is left out stays. For an agent that must make sound while the user is near, "
        "a low master keeps get_state's audio peak and RMS measurable. Answers with get_state's audio.";
    setAudioVolume.category = "state";
    setAudioVolume.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"master", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
          {"effects", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
          {"music", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
          {"interface", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}},
          {"voices", {{"type", "number"}, {"minimum", 0}, {"maximum", 1}}}}}};
    Register(setAudioVolume, [this](const nlohmann::json& args, CommandReply reply)
    {
        AudioService* audio = Contexts::Get<AudioService>();
        if (args.contains("master"))
        {
            audio->SetMasterVolume(args["master"].get<float>());
        }
        for (int bus = 0; bus < static_cast<int>(AudioBus::Count); bus++)
        {
            const char* name = AudioService::BusName(static_cast<AudioBus>(bus));
            if (args.contains(name))
            {
                audio->SetBusVolume(static_cast<AudioBus>(bus), args[name].get<float>());
            }
        }
        reply.Succeed("Volumes set.", ReadState()["audio"]);
    });

    // The speakers' mute, the editor's top-bar button: nothing is heard, and
    // every volume and the meter stay as they were (AudioService::SetMuted).
    CommandSpec setAudioMuted;
    setAudioMuted.name = "set_audio_muted";
    setAudioMuted.description =
        "Mute or unmute the game's sound, as the speaker button beside Play does: `muted` true or false, or left "
        "out to flip it. Only the speakers fall silent — the master and bus volumes a game sets stay its own, and "
        "get_state's audio peak and RMS still measure what it plays. The editor opens muted, a player unmuted; "
        "either lasts until it is changed or the app quits. Answers with get_state's audio.";
    setAudioMuted.category = "state";
    setAudioMuted.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"muted",
           {{"type", "boolean"}, {"description", "True silences the sound, false brings it back; left out, flips it."}}}}}};
    Register(setAudioMuted, [this](const nlohmann::json& args, CommandReply reply)
    {
        AudioService* audio = Contexts::Get<AudioService>();
        bool isMuted = args.contains("muted") ? args["muted"].get<bool>() : !audio->IsMuted();
        audio->SetMuted(isMuted);
        reply.Succeed(isMuted ? "Sound muted." : "Sound unmuted.", ReadState()["audio"]);
    });

    // The log, every application's (agent-tools.md M1): what an agent reads
    // to learn what its own action caused, without the file and without
    // guessing which of its lines are new.
    CommandSpec readLog;
    readLog.name = "read_log";
    readLog.description = "Read the log (engine_execution.log): numbered lines, as the file numbers them. With "
                          "sinceLine, the first lines after it — note get_state's log.lastLine, act, then read from "
                          "it to see exactly what followed; without, the last lines. contains keeps only the lines "
                          "with that text. The last 4000 lines are kept. Changes nothing.";
    readLog.category = "state";
    readLog.readsOnly = true;
    readLog.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"sinceLine",
           {{"type", "integer"},
            {"minimum", 0},
            {"description", "Only lines numbered above this one, from the first of them; left out, the last ones."}}},
          {"lines",
           {{"type", "integer"},
            {"minimum", 1},
            {"maximum", 2000},
            {"description", "How many lines at most; 200 when left out."}}},
          {"contains",
           {{"type", "string"}, {"description", "Only lines with this text in them, e.g. \"[Build]\"."}}}}}};
    Register(readLog, [](const nlohmann::json& args, CommandReply reply)
    {
        bool hasSince = args.contains("sinceLine");
        uint64_t sinceLine = hasSince ? args["sinceLine"].get<uint64_t>() : 0;
        size_t count = args.contains("lines") ? args["lines"].get<size_t>() : 200;
        std::string contains = args.value("contains", std::string());

        bool more = false;
        std::vector<LogService::Line> lines = LogService::ReadLines(sinceLine, count, contains, !hasSince, more);
        uint64_t firstKept = LogService::FirstKeptLineNumber();

        nlohmann::json data;
        data["lines"] = nlohmann::json::array();
        for (const LogService::Line& line : lines)
        {
            data["lines"].push_back({{"number", line.number}, {"text", line.text}});
        }
        data["last"] = LogService::LastLineNumber();
        data["firstKept"] = firstKept;
        data["more"] = more;

        std::string message = lines.empty() ? std::string("No lines.")
                                            : std::to_string(lines.size()) + (lines.size() == 1 ? " line, " : " lines, ") +
                                                  std::to_string(lines.front().number) + " to " +
                                                  std::to_string(lines.back().number) + ".";
        if (more)
        {
            message += hasSince ? " More follow: read again from " + std::to_string(lines.back().number) + "."
                                : " Earlier lines match too.";
        }
        // Asked from a line the memory no longer holds: say what is gone
        // rather than answer as if nothing had been written.
        if (hasSince && sinceLine + 1 < firstKept)
        {
            data["missed"] = firstKept - sinceLine - 1;
            message += " Lines " + std::to_string(sinceLine + 1) + " to " + std::to_string(firstKept - 1) +
                       " are no longer kept.";
        }
        reply.Succeed(message, data);
    });

    // Where the log stands: the number to read from after acting.
    AddStateSection("log", []()
    {
        return nlohmann::json{{"lastLine", LogService::LastLineNumber()},
                              {"firstKept", LogService::FirstKeptLineNumber()},
                              {"file", LogService::FilePath()}};
    });
}

void CommandRegistry::Shutdown()
{
    // Whatever a handler holds goes with its owner, which may already be gone.
    commands.clear();
    stateSections.clear();
}

void CommandRegistry::Register(const CommandSpec& spec, Handler handler, Availability availability)
{
    if (!IsValidCommandName(spec.name))
    {
        LogService::Log("[Command] Refused to register \"" + spec.name +
                        "\": a name is lower case letters, digits and _, starting with a letter, at most 64.");
        assert(false && "invalid command name");
        return;
    }

    Entry entry;
    entry.spec = spec;
    if (entry.spec.inputSchema.is_null())
    {
        entry.spec.inputSchema = {{"type", "object"}, {"properties", nlohmann::json::object()}};
    }
    entry.handler = std::move(handler);
    entry.availability = std::move(availability);

    // A replaced command keeps the keys that run it.
    auto existing = commands.find(spec.name);
    if (existing != commands.end())
    {
        entry.shortcut = existing->second.shortcut;
    }
    commands[spec.name] = std::move(entry);
}

void CommandRegistry::Unregister(const std::string& name)
{
    commands.erase(name);
}

void CommandRegistry::SetShortcut(const std::string& name, const std::string& label)
{
    auto found = commands.find(name);
    if (found != commands.end())
    {
        found->second.shortcut = label;
    }
}

const CommandSpec* CommandRegistry::Find(const std::string& name) const
{
    auto found = commands.find(name);
    return (found != commands.end()) ? &found->second.spec : nullptr;
}

std::string CommandRegistry::Unavailability(const std::string& name) const
{
    auto found = commands.find(name);
    if (found == commands.end() || !found->second.availability)
    {
        return "";
    }
    return found->second.availability();
}

nlohmann::json CommandRegistry::Describe() const
{
    nlohmann::json described = nlohmann::json::array();
    for (const auto& [name, entry] : commands)
    {
        std::string unavailableReason = entry.availability ? entry.availability() : "";
        nlohmann::json command;
        command["name"] = name;
        command["description"] = entry.spec.description;
        command["category"] = entry.spec.category;
        command["shortcut"] = entry.shortcut;
        command["readsOnly"] = entry.spec.readsOnly;
        command["available"] = unavailableReason.empty();
        command["unavailableReason"] = unavailableReason;
        command["inputSchema"] = entry.spec.inputSchema;
        described.push_back(command);
    }
    return described;
}

std::vector<std::string> CommandRegistry::NearestNames(const std::string& name) const
{
    // Close in spelling, or holding what was typed (or held in it): "focus"
    // finds focus_selection, "focus_selecton" finds it too.
    std::vector<std::pair<size_t, std::string>> candidates;
    size_t allowedDistance = std::max<size_t>(2, name.size() / 3);
    for (const auto& [registeredName, entry] : commands)
    {
        size_t distance = EditDistance(name, registeredName);
        bool contains = !name.empty() && (registeredName.find(name) != std::string::npos ||
                                          name.find(registeredName) != std::string::npos);
        if (distance <= allowedDistance || contains)
        {
            candidates.push_back({contains ? 0 : distance, registeredName});
        }
    }

    std::sort(candidates.begin(), candidates.end());
    std::vector<std::string> nearest;
    for (size_t index = 0; index < candidates.size() && index < 3; ++index)
    {
        nearest.push_back(candidates[index].second);
    }
    return nearest;
}

void CommandRegistry::AddStateSection(const std::string& name, std::function<nlohmann::json()> read)
{
    stateSections[name] = std::move(read);
}

void CommandRegistry::RemoveStateSection(const std::string& name)
{
    stateSections.erase(name);
}

nlohmann::json CommandRegistry::ReadState() const
{
    nlohmann::json state = nlohmann::json::object();
    for (const auto& [name, read] : stateSections)
    {
        state[name] = read();
    }
    return state;
}

std::string CommandRegistry::CheckArguments(const nlohmann::json& schema, const nlohmann::json& args)
{
    if (!args.is_null() && !args.is_object())
    {
        return "args must be an object of named arguments";
    }

    const nlohmann::json emptyObject = nlohmann::json::object();
    const nlohmann::json& properties = schema.contains("properties") ? schema["properties"] : emptyObject;
    const nlohmann::json& given = args.is_null() ? emptyObject : args;

    for (const auto& [argumentName, value] : given.items())
    {
        // Refused rather than ignored: an argument with a typo in its name
        // would otherwise run the command as if it had not been given.
        if (!properties.contains(argumentName))
        {
            std::string known;
            for (const auto& [propertyName, property] : properties.items())
            {
                known += (known.empty() ? "" : ", ") + propertyName;
            }
            return "no argument is named \"" + argumentName + "\"" +
                   (known.empty() ? std::string(": it takes none") : " (it takes " + known + ")");
        }

        const nlohmann::json& property = properties[argumentName];
        if (property.contains("type") && property["type"].is_string() &&
            !IsOfSchemaType(value, property["type"].get<std::string>()))
        {
            return "\"" + argumentName + "\" must be a " + property["type"].get<std::string>() + ", not " +
                   value.dump();
        }
        // A bound the schema states is held here, so a handler reads a count
        // without checking it, as it reads a type.
        if (value.is_number() && property.contains("minimum") && property["minimum"].is_number() &&
            value.get<double>() < property["minimum"].get<double>())
        {
            return "\"" + argumentName + "\" must be at least " + property["minimum"].dump() + ", not " +
                   value.dump();
        }
        if (value.is_number() && property.contains("maximum") && property["maximum"].is_number() &&
            value.get<double>() > property["maximum"].get<double>())
        {
            return "\"" + argumentName + "\" must be at most " + property["maximum"].dump() + ", not " +
                   value.dump();
        }
        if (property.contains("enum") && property["enum"].is_array())
        {
            const nlohmann::json& choices = property["enum"];
            if (std::find(choices.begin(), choices.end(), value) == choices.end())
            {
                return "\"" + argumentName + "\" must be one of " + choices.dump() + ", not " + value.dump();
            }
        }
    }

    // After the names given: "objekt" is better told as a typo than as a
    // missing "object".
    if (schema.contains("required"))
    {
        for (const nlohmann::json& required : schema["required"])
        {
            std::string requiredName = required.get<std::string>();
            if (!given.contains(requiredName))
            {
                return "missing the argument \"" + requiredName + "\"";
            }
        }
    }

    return "";
}

namespace
{
    CommandRegistry::BeforeRun beforeRun;
    // The replies of commands still waiting on a later frame, until each is
    // given (WaitingCount).
    std::vector<CommandReply> waitingReplies;
}

size_t CommandRegistry::WaitingCount() const
{
    waitingReplies.erase(std::remove_if(waitingReplies.begin(), waitingReplies.end(),
                                        [](const CommandReply& reply)
                                        {
                                            return reply.IsDone();
                                        }),
                         waitingReplies.end());
    return waitingReplies.size();
}

void CommandRegistry::SetBeforeRun(BeforeRun hook)
{
    beforeRun = std::move(hook);
}

CommandRegistry::Run CommandRegistry::Execute(const std::string& name, const nlohmann::json& args,
                                              const std::string& source)
{
    Run run;
    auto found = commands.find(name);
    if (found == commands.end())
    {
        run.outcome = Run::Outcome::NoSuchCommand;
        return run;
    }

    // Copied: a handler may register or unregister commands, this one among
    // them, and the entry must not go from under the call.
    Entry entry = found->second;

    run.problem = CheckArguments(entry.spec.inputSchema, args);
    if (!run.problem.empty())
    {
        run.outcome = Run::Outcome::BadArguments;
        LogService::Log("[Command] " + name + " (" + source + ") refused: " + run.problem);
        return run;
    }

    run.outcome = Run::Outcome::Ran;
    // What changed something is logged; a read is not, since an agent waiting
    // on a build asks get_state over and over and would bury the rest.
    if (!entry.spec.readsOnly)
    {
        run.reply.SetOnDone([name, source](bool succeeded, const std::string& message)
        {
            LogService::Log("[Command] " + name + " (" + source + ")" + (succeeded ? ": " : " did nothing: ") +
                            message);
        });
    }

    std::string unavailableReason = entry.availability ? entry.availability() : "";
    if (!unavailableReason.empty())
    {
        run.reply.Fail(unavailableReason);
        return run;
    }

    // What the editor shows for a command about to run, once it can.
    if (beforeRun)
    {
        beforeRun(entry.spec, args.is_null() ? nlohmann::json::object() : args);
    }

    entry.handler(args.is_null() ? nlohmann::json::object() : args, run.reply);
    if (!run.reply.IsDone())
    {
        waitingReplies.push_back(run.reply);
    }
    return run;
}
