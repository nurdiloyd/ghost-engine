#include "Infrastructure/Bridges/NativeWindow.h"

#ifdef _WIN32
#include <windows.h>

#include <vector>
#endif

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

#ifdef _WIN32
    bool TakeRawMouseMotion(double* ioX, double* ioY)
    {
        // A mouse is the only raw device the process asks for (GLFW's, while
        // it holds the cursor), so nothing else's report is taken with them.
        constexpr UINT kReportsAtOnce = 256;
        static std::vector<RAWINPUT> reports(kReportsAtOnce);
        // Where a mouse that says where it is and not how far it went (a
        // remote desktop's, a virtual machine's) was last, in pixels.
        static bool s_hasPlace = false;
        static LONG s_placeX = 0;
        static LONG s_placeY = 0;
        bool hasMoved = false;
        while (true)
        {
            UINT size = static_cast<UINT>(reports.size() * sizeof(RAWINPUT));
            const UINT count = GetRawInputBuffer(reports.data(), &size, sizeof(RAWINPUTHEADER));
            if (count == 0 || count == static_cast<UINT>(-1))
            {
                return hasMoved;
            }
            const RAWINPUT* report = reports.data();
            for (UINT index = 0; index < count; index++)
            {
                if (report->header.dwType == RIM_TYPEMOUSE)
                {
                    const RAWMOUSE& mouse = report->data.mouse;
                    LONG wentX = mouse.lLastX;
                    LONG wentY = mouse.lLastY;
                    const bool isPlace = (mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0;
                    if (isPlace)
                    {
                        const bool isWholeDesktop = (mouse.usFlags & MOUSE_VIRTUAL_DESKTOP) != 0;
                        const LONG placeX =
                            MulDiv(mouse.lLastX, GetSystemMetrics(isWholeDesktop ? SM_CXVIRTUALSCREEN : SM_CXSCREEN), 65535);
                        const LONG placeY =
                            MulDiv(mouse.lLastY, GetSystemMetrics(isWholeDesktop ? SM_CYVIRTUALSCREEN : SM_CYSCREEN), 65535);
                        wentX = s_hasPlace ? placeX - s_placeX : 0;
                        wentY = s_hasPlace ? placeY - s_placeY : 0;
                        s_placeX = placeX;
                        s_placeY = placeY;
                    }
                    s_hasPlace = isPlace;
                    *ioX += wentX;
                    *ioY += wentY;
                    hasMoved = hasMoved || wentX != 0 || wentY != 0;
                }
                // The next one, eight bytes aligned (NEXTRAWINPUTBLOCK, which
                // needs a type no header of the system's has).
                const ULONG_PTR next = reinterpret_cast<ULONG_PTR>(report) + report->header.dwSize;
                report = reinterpret_cast<const RAWINPUT*>((next + 7) & ~static_cast<ULONG_PTR>(7));
            }
        }
    }
#else
    bool TakeRawMouseMotion(double*, double*)
    {
        return false;
    }
#endif
}
