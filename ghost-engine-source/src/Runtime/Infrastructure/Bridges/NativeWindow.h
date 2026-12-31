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
    // How far the mouse has gone since this was last asked, in its own counts,
    // taken from the system's queue all at once, for a cursor GLFW holds with
    // raw motion; the counts added to `ioX` and `ioY`. A mouse that reports
    // 8,000 times a second leaves over a hundred reports a frame, and GLFW
    // takes them one message at a time, each with calls into the system and
    // through whatever has hooked the window (a store's overlay). False where
    // the system has no such queue, or nothing was in it: what is left in it
    // GLFW still takes itself.
    bool TakeRawMouseMotion(double* ioX, double* ioY);
}
