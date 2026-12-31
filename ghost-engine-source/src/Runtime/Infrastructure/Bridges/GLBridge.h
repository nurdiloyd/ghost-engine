#pragma once
#include "IGLBridge.h"
#include "IRemoteWindow.h"
#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <chrono>

class GLBridge : public IGLBridge 
{
public:
    GLBridge();
    ~GLBridge() override;

    bool Initialize(int width, int height, const char* title, bool isVisible) override;
    void Show() override;
    void SetTitle(const std::string& title) override;
    void SwapBuffers() override;
    void PollEvents() override;
    bool ShouldClose() const override;
    void RequestClose() override;
    void Shutdown() override;
    void GetFramebufferSize(int* width, int* height) const override;
    void* GetNativeWindow() const override;
    void* CreateBackgroundContext() override;
    void MakeBackgroundContextCurrent(void* context) override;
    void DestroyBackgroundContext(void* context) override;
    void Viewport(int x, int y, int width, int height) const override;
    void EnableScissor(int x, int y, int width, int height) const override;
    void DisableScissor() const override;
    void ReadPixels(int width, int height, void* pixels) const override;

    void GetWindowSize(int* width, int* height) const override;
    void GetCursorPos(double* xpos, double* ypos) const override;
    float GetContentScale() const override;
    bool IsLeftMouseButtonDown() const override;
    bool IsMiddleMouseButtonDown() const override;
    bool IsRightMouseButtonDown() const override;
    void SetCursorCaptured(bool captured) override;
    bool IsWindowFocused() const override;
    bool ReadGamepad(GamepadState& outState) const override;
    void SetClipboardString(const char* str) const override;
    std::string GetClipboardString() const override;
    double GetTime() const override;

    void SetDisplayMode(DisplayMode mode, int windowWidth, int windowHeight) override;
    void UpdateDisplayMode() override;
    DisplayMode CurrentDisplayMode() const override;
    void SetVsync(bool isOn) override;
    DisplayInfo GetDisplayInfo() const override;

    void SetRefreshCallback(std::function<void()> callback) override;
    void SetCharCallback(std::function<void(unsigned int)> callback) override;
    void SetKeyCallback(std::function<void(int, int, int, int)> callback) override;
    void SetScrollCallback(std::function<void(double, double)> callback) override;

    // The window shown or hidden, never minimized: a minimized window has a
    // framebuffer of 0 by 0 and draws nothing (editor-tabs.md M0). Showing
    // it notes when it was asked for, and the first swap after it logs how
    // many milliseconds that took. Not on IGLBridge, which a game's module
    // sees: WindowService, which makes this bridge, is the only caller.
    void SetVisible(bool isVisible);
    bool IsVisible() const;
    // Whether the system has put this window in front of every other.
    bool IsForeground() const;
    // Whether the window the user sees is minimised (a remote window's, when
    // there is one), and the system's handle of this process's own window:
    // an HWND on Windows, null elsewhere (WindowService).
    bool IsMinimized() const;
    void* SystemWindowHandle() const;
    // Where the window stands and how large it is, in window points: its
    // top-left corner on the desktop and its size.
    void SetFrame(int x, int y, int width, int height);
    void GetFrame(int* x, int* y, int* width, int* height) const;
    // Waits for the next event up to `seconds` (glfwWaitEventsTimeout), and
    // ends that wait from any thread (glfwPostEmptyEvent), while GLFW is up.
    // A remote window's keys, characters and wheel that woke it are handed on
    // as PollEvents hands them, before the next frame.
    void WaitEvents(double seconds);
    static void Wake();
    // The window the user sees is another process's (IRemoteWindow): from
    // here on its size, its pointer, its keys and where a frame goes are that
    // one's, and this bridge's own window stays hidden, kept for its context
    // and the pace of its swap. Null puts the bridge's own window back.
    void UseRemoteWindow(IRemoteWindow* remoteWindow);

private:
    // The remote window's keys, characters and wheel, to the callbacks.
    void TakeRemoteEvents();
    // The monitor most of the window covers, the primary one when none does.
    GLFWmonitor* MonitorOfWindow() const;
    // The mode carried out now, the system's full screen being over.
    void ApplyDisplayMode(DisplayMode mode, int windowWidth, int windowHeight);

    GLFWwindow* m_window;
    IRemoteWindow* m_remoteWindow = nullptr;
    DisplayMode m_displayMode = DisplayMode::Windowed;
    // A mode asked for while the window was in the system's full screen.
    bool m_hasPendingMode = false;
    DisplayMode m_pendingMode = DisplayMode::Windowed;
    int m_pendingWidth = 0;
    int m_pendingHeight = 0;
    std::function<void()> m_refreshCallback;
    std::function<void(unsigned int)> m_charCallback;
    std::function<void(int, int, int, int)> m_keyCallback;
    std::function<void(double, double)> m_scrollCallback;
    // Where the pointer was last told to be, to tell a move from a repeat.
    double m_lastPointerX = -1.0;
    double m_lastPointerY = -1.0;
    // The cursor is held with raw motion, and how far the mouse has gone since
    // it was, besides what GLFW's own cursor has counted.
    bool m_isRawMotionHeld = false;
    double m_rawTravelX = 0.0;
    double m_rawTravelY = 0.0;
    // When the last swap returned, which a frame's work is counted from.
    std::chrono::steady_clock::time_point m_lastSwapEnd;
    bool m_hasSwapped = false;
    // A show asked for whose first frame has not been swapped yet.
    bool m_isAwaitingShownFrame = false;
    std::chrono::steady_clock::time_point m_showRequestedAt;

    static void WindowRefreshCallback(GLFWwindow* window);
    static void CharCallback(GLFWwindow* window, unsigned int codepoint);
    static void KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods);
    static void ScrollCallback(GLFWwindow* window, double xoffset, double yoffset);
    // The window's events that only note the user's touch (WindowService's
    // pace): the pointer, a button, focus, minimising, size.
    static void CursorPositionCallback(GLFWwindow* window, double x, double y);
    static void MouseButtonCallback(GLFWwindow* window, int button, int action, int mods);
    static void CursorEnterCallback(GLFWwindow* window, int entered);
    static void FocusCallback(GLFWwindow* window, int focused);
    static void IconifyCallback(GLFWwindow* window, int iconified);
    static void FramebufferSizeCallback(GLFWwindow* window, int width, int height);
};
