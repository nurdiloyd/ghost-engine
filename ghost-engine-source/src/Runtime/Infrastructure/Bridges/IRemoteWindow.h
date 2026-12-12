#pragma once

// A WINDOW THAT IS SOMEONE ELSE'S (.claude/plans/editor-tabs-shell.md). An
// editor that is a tab of a shell's window has a window of its own that is
// never shown: it is there for the OpenGL context and for the pace of its
// swap. What the user sees and touches is the shell's window, in another
// process. GLBridge asks one of these, when it has been given one
// (GLBridge::UseRemoteWindow), wherever it would have asked its own window:
// how large the frame is, where the pointer stands, which keys came, and
// where a finished frame goes. Everything above IGLBridge is none the wiser.
//
// A question it answers false is left to the bridge's own window, so one that
// only moves the frame elsewhere answers nothing else.
//
// Main thread only, as the bridge is.
class IRemoteWindow
{
public:
    virtual ~IRemoteWindow() = default;

    // The window's size in points, its frame's in pixels, and the pixels a
    // point of it.
    virtual bool GetWindowSize(int* width, int* height) const = 0;
    virtual bool GetFramebufferSize(int* width, int* height) const = 0;
    virtual bool GetContentScale(float* scale) const = 0;
    // The pointer, in window points, and its buttons: 0 the left, 1 the
    // middle, 2 the right.
    virtual bool GetCursorPos(double* x, double* y) const = 0;
    virtual bool IsMouseButtonDown(int button, bool* isDown) const = 0;
    virtual bool IsWindowFocused(bool* isFocused) const = 0;
    // Whether the window is minimised, so nothing drawn for it is seen.
    virtual bool IsWindowMinimized(bool* isMinimized) const = 0;
    // The cursor hidden and held for mouse look, or given back.
    virtual bool SetCursorCaptured(bool isCaptured) = 0;

    // What arrived since the last call, in order: a key, a character or a
    // wheel notch, as GLFW's callbacks would have said it.
    struct Event
    {
        enum class Type
        {
            Key,
            Character,
            Scroll
        };
        Type type = Type::Key;
        int key = 0;
        int scancode = 0;
        int action = 0;
        int modifiers = 0;
        unsigned int codepoint = 0;
        double x = 0.0;
        double y = 0.0;
    };
    virtual bool TakeEvent(Event& outEvent) = 0;
    // The window read again as the frame about to be drawn is to know it, its
    // size above all: called once the loop has taken its events or waited
    // for one, so a loop that slept draws its next frame for the window as
    // it is now, not as it was before the sleep.
    virtual void FollowWindow() = 0;

    // The framebuffer a frame is drawn into, bound for drawing and reading:
    // called before a frame begins and before its pixels are read.
    virtual void BindFrame() = 0;
    // Where the window's own swap would be: the frame drawn is handed to
    // whoever shows it.
    virtual void PresentFrame() = 0;
};
