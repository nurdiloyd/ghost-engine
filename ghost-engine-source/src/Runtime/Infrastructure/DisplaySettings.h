#pragma once

#include <string>

// How a shipped game's window is shown (sands-engine.md E10, D12, D17): what
// its settings menu offers and what a player keeps in its data folder. The
// editor's window is its own, and these never change it (WindowService).

// The window's three ways of being shown.
enum class DisplayMode
{
    // A window with no frame over the whole display it is on, at the
    // display's own resolution, the menu bar and Dock hidden while the game
    // is in front (D17). An ordinary window otherwise: another app comes in
    // front of it at once.
    Borderless,
    // The system's own full screen: on macOS a Space of its own. Where there
    // is none, the same as Borderless.
    Fullscreen,
    // A framed window of windowWidth by windowHeight points, which the player
    // may resize.
    Windowed
};

// What the picture is drawn with (graphics-quality.md M2): what a game's
// settings menu offers a player on a weaker machine, kept in display.json
// with the window's settings. The defaults draw the picture as authored.
// Unlike the window's settings these apply in the editor too, so a setting
// is seen where it is chosen (set_display).
struct QualitySettings
{
    // The longest side a project's texture is drawn at, in texels, 256 to
    // 8192: a larger one is drawn from the mip level that fits, and the
    // levels above it are never uploaded. 0, as authored.
    int textureLargestSide = 0;
    // The texels across each of the sun's shadow maps, 1024 to 8192; 0, the
    // engine's own (SunShadowMap::DefaultMapSize).
    int shadowMapSize = 0;
    // The samples a pixel of the game's picture has: 1, 2 or 4.
    int samples = 4;
    // The scene's ambient occlusion, its contact shadows and its sun's soft
    // shadows, each drawn only where the scene asks for it; off, never. The
    // sun's shafts (EnvironmentSpec::hasSunShafts) go with the last.
    bool ambientOcclusion = true;
    bool contactShadows = true;
    bool softShadows = true;
    // How many lamps that cast shadows do, the nearest the camera first
    // (graphics-quality.md M4), 0 to 16.
    int lampShadows = 8;
    // The smallest things on a ground layer, seen from a few metres: its
    // grains, stones, pebbles, crumbs, speckle and glitter. Near the eye they
    // are a third of what the ground costs, and the ground is half a picture
    // that has little else drawn; off, none of them is.
    bool groundDetail = true;
    // What "auto" keeps the picture to (DisplaySettings::renderScale 0): the
    // pixels of a sixteen to nine picture this many lines tall, 540 to 2160.
    int autoLines = 1080;
    // How much a picture drawn at a render scale under 1 is sharpened as it
    // is stretched to the window, 0 to 1 (an edge-following upscale, FSR 1's
    // two passes: SceneUpscale).
    float sharpness = 0.25f;

    static constexpr int MinimumTextureSide = 256;
    static constexpr int MaximumTextureSide = 8192;
    static constexpr int MinimumShadowMapSize = 1024;
    static constexpr int MaximumShadowMapSize = 8192;
    static constexpr int MostLampShadows = 16;
    static constexpr int MinimumAutoLines = 540;
    static constexpr int MaximumAutoLines = 2160;
};

struct DisplaySettings
{
    DisplayMode mode = DisplayMode::Borderless;
    // The Windowed window's size, in points.
    int windowWidth = 1280;
    int windowHeight = 720;
    bool isVsyncOn = true;
    // The most frames a second, over or under the display's own: 0 is none.
    int frameLimit = 0;
    // How many of the window's pixels the game's 3D is drawn at, across and
    // down, before it is stretched to the window: 0.5 to 1. Zero is "auto":
    // the target kept to no more pixels than its quality's autoLines have.
    float renderScale = 0.0f;
    QualitySettings quality;

    static constexpr float MinimumRenderScale = 0.5f;
    static constexpr float MaximumRenderScale = 1.0f;
    // The pixels down the editor's Game view is drawn at, whatever the
    // panel's size: 1920 x 1080 in a panel of sixteen to nine.
    static constexpr int EditorGameViewHeight = 1080;
    static constexpr int MinimumFrameLimit = 20;
    static constexpr int MaximumFrameLimit = 1000;
    static constexpr int MinimumWindowSide = 320;
    static constexpr int MaximumWindowSide = 16384;
};

// The display a window is on, for a settings menu to show and choose from.
struct DisplayInfo
{
    // Its size in points, and in pixels (points times its content scale).
    int pointWidth = 0;
    int pointHeight = 0;
    int pixelWidth = 0;
    int pixelHeight = 0;
    int refreshRate = 0;
    std::string name;
};

// "borderless", "fullscreen", "windowed"; and back, false for any other word.
const char* DisplayModeName(DisplayMode mode);
bool DisplayModeFromName(const std::string& name, DisplayMode& outMode);
