#pragma once

struct GLFWwindow;

// What GLFW cannot do with a window, asked of the system (sands-engine.md
// E10): its own full screen, the menu bar and Dock hidden while the app is
// in front, and how round its corners are. One half a platform: NativeWindowMacOS.mm, and
// NativeWindowNone.cpp where the system has neither.
namespace NativeWindow
{
    // Whether the system has a full screen of its own (macOS's Spaces).
    bool HasSystemFullscreen();
    // Whether the window is in it, or on its way in or out.
    bool IsInSystemFullscreen(GLFWwindow* window);
    // Asks the window into the system's full screen or out of it. The change
    // is animated and is over a few frames later.
    void SetSystemFullscreen(GLFWwindow* window, bool isWanted);
    // The menu bar and Dock hidden while this app is in front, or shown as
    // usual. The system shows them again whenever another app is in front.
    void HideMenuBarAndDock(bool isHidden);
    // Whether the menu bar is hidden now, by this app or by a full screen:
    // what an agent checks the two above by.
    bool IsMenuBarHidden();
    // How round the window's corners are, in points: what a glow along its
    // edges follows (AgentOverlay). 0 where the system draws them square, and
    // in a full screen.
    float CornerRadius(GLFWwindow* window);
}
