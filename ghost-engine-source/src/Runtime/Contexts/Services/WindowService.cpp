#include "Contexts/Services/WindowService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Bridges/GLBridge.h"
#include "Infrastructure/QualityJson.h"
#include "Infrastructure/SaveFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace
{
    bool g_isOpeningHidden = false;

    // The settings as display.json has them: {"mode": "borderless",
    // "windowSize": [1280, 720], "vsync": true, "frameLimit": 0,
    // "renderScale": "auto" or a number, "quality": {...}}.
    nlohmann::json SettingsJson(const DisplaySettings& settings)
    {
        nlohmann::json json = {{"mode", DisplayModeName(settings.mode)},
                               {"windowSize", {settings.windowWidth, settings.windowHeight}},
                               {"vsync", settings.isVsyncOn},
                               {"frameLimit", settings.frameLimit},
                               {"quality", QualityJson(settings.quality)}};
        if (settings.renderScale > 0.0f)
        {
            json["renderScale"] = settings.renderScale;
        }
        else
        {
            json["renderScale"] = "auto";
        }
        return json;
    }

    // What of `json` reads, over `settings`; the rest is left as it was.
    void ReadSettingsJson(const nlohmann::json& json, DisplaySettings& settings)
    {
        if (!json.is_object())
        {
            return;
        }
        if (json.contains("quality"))
        {
            ReadQualityJson(json["quality"], settings.quality);
        }
        DisplayMode mode = settings.mode;
        if (json.contains("mode") && json["mode"].is_string() && DisplayModeFromName(json["mode"].get<std::string>(), mode))
        {
            settings.mode = mode;
        }
        if (json.contains("windowSize") && json["windowSize"].is_array() && json["windowSize"].size() == 2 &&
            json["windowSize"][0].is_number_integer() && json["windowSize"][1].is_number_integer())
        {
            settings.windowWidth = json["windowSize"][0].get<int>();
            settings.windowHeight = json["windowSize"][1].get<int>();
        }
        if (json.contains("vsync") && json["vsync"].is_boolean())
        {
            settings.isVsyncOn = json["vsync"].get<bool>();
        }
        if (json.contains("frameLimit") && json["frameLimit"].is_number_integer())
        {
            settings.frameLimit = json["frameLimit"].get<int>();
        }
        if (json.contains("renderScale"))
        {
            if (json["renderScale"].is_number())
            {
                settings.renderScale = json["renderScale"].get<float>();
            }
            else if (json["renderScale"] == "auto")
            {
                settings.renderScale = 0.0f;
            }
        }
    }

    // Why `settings` cannot be shown, or empty when they can.
    std::string RefusalOf(const DisplaySettings& settings)
    {
        if (settings.windowWidth < DisplaySettings::MinimumWindowSide ||
            settings.windowHeight < DisplaySettings::MinimumWindowSide ||
            settings.windowWidth > DisplaySettings::MaximumWindowSide ||
            settings.windowHeight > DisplaySettings::MaximumWindowSide)
        {
            return "A window is " + std::to_string(DisplaySettings::MinimumWindowSide) + " to " +
                   std::to_string(DisplaySettings::MaximumWindowSide) + " points each way.";
        }
        if (settings.renderScale != 0.0f && (settings.renderScale < DisplaySettings::MinimumRenderScale ||
                                             settings.renderScale > DisplaySettings::MaximumRenderScale))
        {
            return "The render scale is 0 for auto, or 0.5 to 1.";
        }
        if (settings.frameLimit != 0 && (settings.frameLimit < DisplaySettings::MinimumFrameLimit ||
                                         settings.frameLimit > DisplaySettings::MaximumFrameLimit))
        {
            return "The frame limit is 0 for none, or " + std::to_string(DisplaySettings::MinimumFrameLimit) + " to " +
                   std::to_string(DisplaySettings::MaximumFrameLimit) + ".";
        }
        const QualitySettings& quality = settings.quality;
        if (quality.textureLargestSide != 0 && (quality.textureLargestSide < QualitySettings::MinimumTextureSide ||
                                                quality.textureLargestSide > QualitySettings::MaximumTextureSide))
        {
            return "quality.textureLargestSide is 0 for as authored, or 256 to 8192.";
        }
        if (quality.shadowMapSize != 0 && (quality.shadowMapSize < QualitySettings::MinimumShadowMapSize ||
                                           quality.shadowMapSize > QualitySettings::MaximumShadowMapSize))
        {
            return "quality.shadowMapSize is 0 for the engine's own, or 1024 to 8192.";
        }
        if (quality.samples != 1 && quality.samples != 2 && quality.samples != 4)
        {
            return "quality.samples is 1, 2 or 4.";
        }
        if (!(quality.sharpness >= 0.0f && quality.sharpness <= 1.0f))
        {
            return "quality.sharpness is 0 to 1.";
        }
        if (quality.lampShadows < 0 || quality.lampShadows > QualitySettings::MostLampShadows)
        {
            return "quality.lampShadows is 0 to " + std::to_string(QualitySettings::MostLampShadows) + ".";
        }
        if (quality.autoLines < QualitySettings::MinimumAutoLines || quality.autoLines > QualitySettings::MaximumAutoLines)
        {
            return "quality.autoLines is " + std::to_string(QualitySettings::MinimumAutoLines) + " to " +
                   std::to_string(QualitySettings::MaximumAutoLines) + ".";
        }
        return std::string();
    }
}

nlohmann::json QualityJson(const QualitySettings& quality)
{
    return {{"textureLargestSide", quality.textureLargestSide},
            {"shadowMapSize", quality.shadowMapSize},
            {"samples", quality.samples},
            {"ambientOcclusion", quality.ambientOcclusion},
            {"contactShadows", quality.contactShadows},
            {"softShadows", quality.softShadows},
            {"lampShadows", quality.lampShadows},
            {"groundDetail", quality.groundDetail},
            {"autoLines", quality.autoLines},
            {"sharpness", quality.sharpness}};
}

void ReadQualityJson(const nlohmann::json& json, QualitySettings& quality)
{
    if (!json.is_object())
    {
        return;
    }
    auto readInt = [&json](const char* key, int& value)
    {
        if (json.contains(key) && json[key].is_number_integer())
        {
            value = json[key].get<int>();
        }
    };
    auto readBool = [&json](const char* key, bool& value)
    {
        if (json.contains(key) && json[key].is_boolean())
        {
            value = json[key].get<bool>();
        }
    };
    readInt("textureLargestSide", quality.textureLargestSide);
    readInt("shadowMapSize", quality.shadowMapSize);
    readInt("samples", quality.samples);
    readBool("ambientOcclusion", quality.ambientOcclusion);
    readBool("contactShadows", quality.contactShadows);
    readBool("softShadows", quality.softShadows);
    readInt("lampShadows", quality.lampShadows);
    readBool("groundDetail", quality.groundDetail);
    readInt("autoLines", quality.autoLines);
    if (json.contains("sharpness") && json["sharpness"].is_number())
    {
        quality.sharpness = json["sharpness"].get<float>();
    }
}

const char* DisplayModeName(DisplayMode mode)
{
    switch (mode)
    {
        case DisplayMode::Borderless:
            return "borderless";
        case DisplayMode::Fullscreen:
            return "fullscreen";
        case DisplayMode::Windowed:
            return "windowed";
    }
    return "borderless";
}

bool DisplayModeFromName(const std::string& name, DisplayMode& outMode)
{
    for (DisplayMode mode : {DisplayMode::Borderless, DisplayMode::Fullscreen, DisplayMode::Windowed})
    {
        if (name == DisplayModeName(mode))
        {
            outMode = mode;
            return true;
        }
    }
    return false;
}

void WindowService::OpenHidden()
{
    g_isOpeningHidden = true;
}

void WindowService::Bind()
{
    LogService::Log("[WindowService] Initializing Bridge system...");
    m_bridge = std::make_unique<GLBridge>();
    if (!m_bridge->Initialize(1280, 720, "Ghost Engine", !g_isOpeningHidden))
    {
        LogService::Error("Failed to initialize Window Bridge");
        exit(-1);
    }
}

void WindowService::Update()
{
    if (m_bridge)
    {
        m_bridge->UpdateDisplayMode();
    }
}

void WindowService::Shutdown()
{
    // A window the player resized is opened at that size next time, unless
    // its size was a session's (set_window_size).
    if (m_bridge && isWindowTheGame && !isSessionOnly && settings.mode == DisplayMode::Windowed &&
        m_bridge->CurrentDisplayMode() == DisplayMode::Windowed)
    {
        int width = 0;
        int height = 0;
        m_bridge->GetWindowSize(&width, &height);
        if ((width != settings.windowWidth || height != settings.windowHeight) &&
            width >= DisplaySettings::MinimumWindowSide && height >= DisplaySettings::MinimumWindowSide)
        {
            settings.windowWidth = width;
            settings.windowHeight = height;
            std::string error;
            Save(error);
        }
    }
    if (m_bridge) {
        m_bridge->Shutdown();
        m_bridge.reset();
    }
}

IGLBridge* WindowService::GetBridge() const
{
    return m_bridge.get();
}

void WindowService::UseWindowForGame(const std::string& title, const std::string& path)
{
    isWindowTheGame = true;
    settingsPath = path;
    std::string bytes;
    if (!settingsPath.empty() && SaveFiles::Read(settingsPath, bytes))
    {
        DisplaySettings read = settings;
        ReadSettingsJson(nlohmann::json::parse(bytes, nullptr, false), read);
        if (RefusalOf(read).empty())
        {
            settings = read;
        }
        else
        {
            LogService::Log("[WindowService] " + settingsPath + " is out of range; the defaults are used.");
        }
    }
    // GHOST_WINDOW_MODE, the way an agent's run asks to be shown (an
    // export's ghost-agent.exe, the editor's run_export): a window rather
    // than the whole display, so the machine stays usable beside it. It is
    // this session's only: what the settings say is never changed by it,
    // and a resized window's size is not kept.
    const char* wantedMode = std::getenv("GHOST_WINDOW_MODE");
    DisplayMode sessionMode = DisplayMode::Windowed;
    if (wantedMode != nullptr && *wantedMode != '\0')
    {
        if (DisplayModeFromName(wantedMode, sessionMode))
        {
            settings.mode = sessionMode;
            isSessionOnly = true;
            LogService::Log(std::string("[WindowService] GHOST_WINDOW_MODE asks for ") + wantedMode +
                            " for this session.");
        }
        else
        {
            LogService::Log(std::string("[WindowService] GHOST_WINDOW_MODE \"") + wantedMode +
                            "\" is not borderless, fullscreen or windowed; left out.");
        }
    }
    if (!m_bridge)
    {
        return;
    }
    m_bridge->SetTitle(title);
    // Its mode first and then shown, so it never flashes up at another size;
    // the system's full screen is the one exception, which only a window on
    // the screen can go into.
    if (settings.mode != DisplayMode::Fullscreen)
    {
        ApplyToWindow();
        m_bridge->Show();
    }
    else
    {
        m_bridge->Show();
        ApplyToWindow();
    }
    LogService::Log(std::string("[WindowService] The window is the game's: ") + DisplayModeName(settings.mode) +
                    ", vsync " + (settings.isVsyncOn ? "on" : "off") + ".");
}

bool WindowService::ApplyDisplay(const DisplaySettings& newSettings, bool isKept, std::string& outError)
{
    outError = RefusalOf(newSettings);
    if (!outError.empty())
    {
        return false;
    }
    settings = newSettings;
    isSessionOnly = !isKept;
    if (!isWindowTheGame)
    {
        return true;
    }
    ApplyToWindow();
    return !isKept || Save(outError);
}

void WindowService::ApplyToWindow()
{
    if (!m_bridge)
    {
        return;
    }
    m_bridge->SetDisplayMode(settings.mode, settings.windowWidth, settings.windowHeight);
    m_bridge->SetVsync(settings.isVsyncOn);
}

bool WindowService::Save(std::string& outError) const
{
    if (settingsPath.empty())
    {
        return true;
    }
    return SaveFiles::WriteAtomically(settingsPath, SettingsJson(settings).dump(2) + "\n", 0, outError);
}

DisplayInfo WindowService::CurrentDisplay() const
{
    return m_bridge ? m_bridge->GetDisplayInfo() : DisplayInfo();
}

float WindowService::RenderScaleFor(int pixelWidth, int pixelHeight) const
{
    if (!isWindowTheGame || pixelWidth <= 0 || pixelHeight <= 0)
    {
        return 1.0f;
    }
    if (settings.renderScale > 0.0f)
    {
        return settings.renderScale;
    }
    double pixels = static_cast<double>(pixelWidth) * static_cast<double>(pixelHeight);
    const double lines = static_cast<double>(settings.quality.autoLines);
    double scale = std::sqrt(lines * lines * 16.0 / 9.0 / pixels);
    return static_cast<float>(std::clamp(scale, static_cast<double>(DisplaySettings::MinimumRenderScale),
                                         static_cast<double>(DisplaySettings::MaximumRenderScale)));
}

// The bridge is the GLBridge Bind made, so it is cast back to reach what
// IGLBridge, which a game's module sees, does not carry.
void WindowService::SetWindowVisible(bool isVisible)
{
    if (!m_bridge)
    {
        return;
    }
    if (isVisible && IsOwnWindowKeptHidden())
    {
        LogService::Log("[Window] Not shown: " + whyWindowIsKeptHidden);
        return;
    }
    static_cast<GLBridge*>(m_bridge.get())->SetVisible(isVisible);
}

void WindowService::KeepOwnWindowHidden(const std::string& why)
{
    whyWindowIsKeptHidden = why;
}

bool WindowService::IsWindowVisible() const
{
    return m_bridge && static_cast<GLBridge*>(m_bridge.get())->IsVisible();
}

bool WindowService::IsWindowForeground() const
{
    return m_bridge && static_cast<GLBridge*>(m_bridge.get())->IsForeground();
}

void WindowService::UseRemoteWindow(IRemoteWindow* remoteWindow)
{
    if (m_bridge)
    {
        static_cast<GLBridge*>(m_bridge.get())->UseRemoteWindow(remoteWindow);
    }
}

void WindowService::WaitForEvents(double seconds)
{
    if (m_bridge)
    {
        static_cast<GLBridge*>(m_bridge.get())->WaitEvents(seconds);
    }
}

void WindowService::WakeMainLoop()
{
    GLBridge::Wake();
}

namespace
{
    // When the user last touched the window, by the steady clock's
    // nanoseconds; 0 never.
    std::atomic<long long> g_lastUserInputNanoseconds{0};
    // The same of a touch that was more than the pointer moving.
    std::atomic<long long> g_lastUserActNanoseconds{0};
    // A frame asked for by something drawn that moves, main thread only.
    bool g_isKeepDrawingAsked = false;
    bool g_isKeepDrawingFrame = false;
    std::atomic<long long> g_touchCounts[static_cast<int>(WindowService::Touch::Count)] = {};

    long long SteadyNanosecondsNow()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    double SecondsSinceNanoseconds(long long last)
    {
        if (last == 0)
        {
            return std::numeric_limits<double>::infinity();
        }
        return static_cast<double>(SteadyNanosecondsNow() - last) / 1e9;
    }
}

void WindowService::NoteUserInput(Touch touch)
{
    long long now = SteadyNanosecondsNow();
    g_lastUserInputNanoseconds.store(now, std::memory_order_relaxed);
    if (touch != Touch::Pointer && touch != Touch::PointerEnter && touch != Touch::LinkPointer)
    {
        g_lastUserActNanoseconds.store(now, std::memory_order_relaxed);
    }
    g_touchCounts[static_cast<int>(touch)].fetch_add(1, std::memory_order_relaxed);
}

long long WindowService::TouchCount(Touch touch)
{
    return g_touchCounts[static_cast<int>(touch)].load(std::memory_order_relaxed);
}

const char* WindowService::TouchName(Touch touch)
{
    switch (touch)
    {
        case Touch::Pointer:
            return "pointer";
        case Touch::Button:
            return "button";
        case Touch::PointerEnter:
            return "pointerEnter";
        case Touch::Key:
            return "key";
        case Touch::Character:
            return "character";
        case Touch::Wheel:
            return "wheel";
        case Touch::Focus:
            return "focus";
        case Touch::Minimise:
            return "minimise";
        case Touch::Size:
            return "size";
        case Touch::LinkEvent:
            return "linkEvent";
        case Touch::LinkWindow:
            return "linkWindow";
        case Touch::LinkPointer:
            return "linkPointer";
        default:
            return "";
    }
}

double WindowService::SecondsSinceUserInput()
{
    return SecondsSinceNanoseconds(g_lastUserInputNanoseconds.load(std::memory_order_relaxed));
}

double WindowService::SecondsSinceUserActed()
{
    return SecondsSinceNanoseconds(g_lastUserActNanoseconds.load(std::memory_order_relaxed));
}

void WindowService::KeepDrawing()
{
    g_isKeepDrawingAsked = true;
}

bool WindowService::TakeKeepDrawing()
{
    g_isKeepDrawingFrame = g_isKeepDrawingAsked;
    g_isKeepDrawingAsked = false;
    return g_isKeepDrawingFrame;
}

bool WindowService::IsKeepDrawingFrame()
{
    return g_isKeepDrawingFrame;
}

bool WindowService::IsWindowMinimized() const
{
    return m_bridge && static_cast<GLBridge*>(m_bridge.get())->IsMinimized();
}

void* WindowService::GetSystemWindowHandle() const
{
    return m_bridge ? static_cast<GLBridge*>(m_bridge.get())->SystemWindowHandle() : nullptr;
}

void WindowService::SetWindowFrame(int x, int y, int width, int height)
{
    if (m_bridge && !IsOwnWindowKeptHidden())
    {
        static_cast<GLBridge*>(m_bridge.get())->SetFrame(x, y, width, height);
    }
}

void WindowService::ReadWindowFrame(int* x, int* y, int* width, int* height) const
{
    if (m_bridge)
    {
        static_cast<GLBridge*>(m_bridge.get())->GetFrame(x, y, width, height);
    }
}

bool WindowService::RequestQuit()
{
    if (!isWindowTheGame || !m_bridge)
    {
        return false;
    }
    LogService::Log("[WindowService] The game asked to quit.");
    m_bridge->RequestClose();
    return true;
}
