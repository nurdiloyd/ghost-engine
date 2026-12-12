#include "Infrastructure/Bridges/NativeWindow.h"

// NativeWindow where the system has no full screen of its own and no menu bar
// to hide: a borderless window over the display is the whole of it there
// (sands-engine.md E10).

namespace NativeWindow
{
    bool HasSystemFullscreen()
    {
        return false;
    }

    bool IsInSystemFullscreen(GLFWwindow*)
    {
        return false;
    }

    void SetSystemFullscreen(GLFWwindow*, bool)
    {
    }

    void HideMenuBarAndDock(bool)
    {
    }

    bool IsMenuBarHidden()
    {
        return false;
    }

    float CornerRadius(GLFWwindow*)
    {
        // Windows 11 rounds a framed window's corners by a few pixels, which
        // nothing asks of it: the glow along the edges stays square, as it
        // always has there.
        return 0.0f;
    }
}
