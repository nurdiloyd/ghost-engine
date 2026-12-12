#pragma once

#include "Contexts/Editor/Tabs/SharedSurface.h"
#include "Contexts/Editor/Tabs/TabLink.h"
#include "Infrastructure/Bridges/IRemoteWindow.h"

#include <string>

// A TAB'S WINDOW, WHICH IS THE SHELL'S (.claude/plans/editor-tabs-shell.md).
// The editor in a tab draws its whole frame, the UI and the game's picture in
// it, into a framebuffer of this class's instead of its own hidden window,
// and is told the window's size, its pointer and its keys from the link the
// shell writes (TabLink). When a frame is finished it is copied into the next
// of the textures the two share (SharedSurface) and the shell is told which.
// GLBridge asks it everything it would have asked its window (IRemoteWindow).
//
// It also stands alone, with no shell and no link (BeginMirror): the frame is
// drawn into the same framebuffer and copied to the process's own window,
// whose size and input stay its own. That is how the frame's detour is
// checked by itself, picture against picture (GHOST_OFFSCREEN_FRAME, M1).
//
// Main thread only.
class TabFrame : public IRemoteWindow
{
public:
    TabFrame() = default;
    ~TabFrame() override;

    // A tab's: makes the link the shell will open and the frame's
    // framebuffer, at the size of the process's own (hidden) window until the
    // shell says the real one. False with why, and nothing is left made.
    bool Begin(long processId, const std::string& token, void* glfwWindow, std::string& outError);
    // Alone: the frame copied to the process's own window.
    bool BeginMirror(void* glfwWindow, std::string& outError);
    void End();

    // Whether the shell shows this tab now, and whether a shell has written
    // to the link at all.
    bool IsFront() const { return window.isFront; }
    // The window's record names this tab as the one to show, which a tab
    // learns before the shell tells it: its frames are handed over from then.
    void SetWanted(bool isWantedNow) { isWanted = isWantedNow; }
    bool HasShell() const { return hasShell; }
    // The cursor the tab's own frame asked for, for the shell to show over
    // its picture: 0 an arrow, 1 a hand, 2 an I-beam.
    void AskCursorShape(int shape) { link.AskCursorShape(shape); }
    // This process's own window, by which the shell wakes this tab
    // (TabLink::SetWakeWindow).
    void SetWakeWindow(void* systemWindowHandle) { link.SetWakeWindow(systemWindowHandle); }
    // When the shell last wrote, by its own clock's milliseconds.
    long long ShellHeartbeat() const { return window.shellHeartbeat; }
    long long FramesPublished() const { return framesPublished; }
    int FrameWidth() const { return frameWidth; }
    int FrameHeight() const { return frameHeight; }

    bool GetWindowSize(int* width, int* height) const override;
    bool GetFramebufferSize(int* width, int* height) const override;
    bool GetContentScale(float* scale) const override;
    bool GetCursorPos(double* x, double* y) const override;
    bool IsMouseButtonDown(int button, bool* isDown) const override;
    bool IsWindowFocused(bool* isFocused) const override;
    bool IsWindowMinimized(bool* isMinimized) const override;
    bool SetCursorCaptured(bool isCaptured) override;
    bool TakeEvent(Event& outEvent) override;
    void FollowWindow() override;
    void BindFrame() override;
    void PresentFrame() override;

private:
    bool MakeFrame(int width, int height, std::string& outError);
    void ReleaseFrame();
    void ReadLink();

    void* glfwWindow = nullptr;
    bool isMirror = false;
    bool isWanted = false;
    bool isBegun = false;
    TabLink link;
    SharedSurface::Producer producer;
    TabWindowState window;
    bool hasShell = false;
    unsigned int framebuffer = 0;
    unsigned int colorTexture = 0;
    unsigned int depthStencil = 0;
    int frameWidth = 0;
    int frameHeight = 0;
    long long framesPublished = 0;
    bool hasLoggedFailure = false;
    // The buttons as the events have them, which one changed since the frame
    // began, and where the pointer was when one did.
    int buttons = 0;
    bool hasButtonChanged[3] = {false, false, false};
    bool hasPressPlace = false;
    double pressX = 0.0;
    double pressY = 0.0;
};
