#pragma once
#include "Infrastructure/DisplaySettings.h"

#include <functional>
#include <string>

struct GamepadState;

class IGLBridge 
{
public:
    virtual ~IGLBridge() = default;

    // A window of `width` by `height` points, shown at once or, with
    // `isVisible` false, only when Show() is called (a player sets its mode
    // first, so it never flashes up at another size).
    virtual bool Initialize(int width, int height, const char* title, bool isVisible) = 0;
    virtual void Show() = 0;
    virtual void SetTitle(const std::string& title) = 0;
    virtual void SwapBuffers() = 0;
    virtual void PollEvents() = 0;
    virtual bool ShouldClose() const = 0;
    // Asks the main loop to end, as the window's close button does.
    virtual void RequestClose() = 0;
    virtual void Shutdown() = 0;

    virtual void GetFramebufferSize(int* width, int* height) const = 0;
    virtual void* GetNativeWindow() const = 0;

    // A second OpenGL context of the window's kind, on a hidden window of
    // its own and sharing nothing with the window's, for a thread that only
    // compiles (GLProgram's warm-up). Made and destroyed on the main thread,
    // after Initialize and before Shutdown; made current, and let go of with
    // nullptr, on the thread that uses it. Null when it cannot be made.
    virtual void* CreateBackgroundContext() = 0;
    virtual void MakeBackgroundContextCurrent(void* context) = 0;
    virtual void DestroyBackgroundContext(void* context) = 0;

    virtual void Viewport(int x, int y, int width, int height) const = 0;
    // Scissor test, in framebuffer pixels (bottom-left origin). Used by the 3D
    // scene pass to confine its depth clear + draw to the game panel.
    virtual void EnableScissor(int x, int y, int width, int height) const = 0;
    virtual void DisableScissor() const = 0;
    virtual void ReadPixels(int width, int height, void* pixels) const = 0;

    // Both in window POINTS on every platform: the framebuffer is the content
    // scale times these (2 on a Retina display, the display scale on Windows).
    virtual void GetWindowSize(int* width, int* height) const = 0;
    virtual void GetCursorPos(double* xpos, double* ypos) const = 0;
    // Pixels per point of the window's monitor.
    virtual float GetContentScale() const = 0;
    virtual bool IsLeftMouseButtonDown() const = 0;
    // The other two buttons exist for viewport navigation, which needs to tell a
    // drag that orbits from one that pans. Nothing else in the editor reads them.
    virtual bool IsMiddleMouseButtonDown() const = 0;
    virtual bool IsRightMouseButtonDown() const = 0;
    // Hide the cursor and hold it in place, so that GetCursorPos counts the
    // mouse's travel past the window's edges rather than where it points (mouse
    // look, PointerCapture), or give it back as it was. The motion is raw,
    // without the system's acceleration, where the platform offers that.
    virtual void SetCursorCaptured(bool captured) = 0;
    // Whether the window has the keyboard's focus.
    virtual bool IsWindowFocused() const = 0;
    // The first connected gamepad with a standard mapping, as it is now
    // (sands-engine.md E1b). False, and the state at rest, with none.
    virtual bool ReadGamepad(GamepadState& outState) const = 0;
    virtual void SetClipboardString(const char* str) const = 0;
    // The clipboard's text, empty where it holds none.
    virtual std::string GetClipboardString() const = 0;
    virtual double GetTime() const = 0;

    // How the window is shown (sands-engine.md E10): over the whole display
    // it is on without a frame, in the system's own full screen, or framed at
    // `windowWidth` by `windowHeight` points, centred on its display. Leaving
    // the system's full screen is animated: the bridge asks for it, and the
    // mode asked for lands once it is over (UpdateDisplayMode).
    virtual void SetDisplayMode(DisplayMode mode, int windowWidth, int windowHeight) = 0;
    // A mode still waiting on the system's full screen to end, carried out
    // once it has. Called each frame.
    virtual void UpdateDisplayMode() = 0;
    // The mode the window is in now, which may still be on its way.
    virtual DisplayMode CurrentDisplayMode() const = 0;
    virtual void SetVsync(bool isOn) = 0;
    // The display the window is on: the one most of it covers.
    virtual DisplayInfo GetDisplayInfo() const = 0;

    // Sets a callback that will be called when the window needs a refresh (e.g., resizing)
    virtual void SetRefreshCallback(std::function<void()> callback) = 0;

    // Input Callbacks
    virtual void SetCharCallback(std::function<void(unsigned int)> callback) = 0;
    virtual void SetKeyCallback(std::function<void(int, int, int, int)> callback) = 0;
    virtual void SetScrollCallback(std::function<void(double, double)> callback) = 0;
};
