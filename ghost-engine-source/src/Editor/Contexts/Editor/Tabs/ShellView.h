#pragma once

#include "Contexts/Editor/Tabs/SharedSurface.h"
#include "Contexts/Editor/Tabs/TabLink.h"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

// THE SHELL'S HOLD ON ITS TABS (.claude/plans/editor-tabs-shell.md). The
// shell owns the window; under its tab strip it draws the picture of the tab
// in front, which that tab's process drew into textures the two share
// (SharedSurface), and it tells every tab the window as that tab is to know
// it and hands the front one the user's input (TabLink).
//
// A switch is this class drawing another tab's texture. It does so only once
// that tab has handed over a frame drawn since it was chosen, and goes on
// drawing the one before it until then, so the window never shows a tab that
// has not drawn: no window is shown or hidden by a switch, ever. A tab that
// has ended leaves its last picture until another takes its place.
//
// A tab on Home is no process (editor-tabs-shell.md D10): its id is below
// zero, and its picture is the shell's own Home, drawn by the shell itself,
// so it is shown the moment it is chosen. A tab that leaves Home for a
// project keeps Home drawn until that project's process has drawn.
//
// Main thread only, with the OpenGL context current.
class ShellView
{
public:
    // A tab as the shell's records name it: its process, and its channel's
    // token, which names its link.
    struct Tab
    {
        long processId = 0;
        std::string token;
    };

    // What the user's hand is doing over the tab's part of the window, in
    // that part's own points.
    struct Pointer
    {
        double x = -1.0;
        double y = -1.0;
        // Bit 0 the left button, 1 the middle, 2 the right.
        int buttons = 0;
    };

    // The tabs alive now and the one that is to be in front: links are
    // opened for those new, and let go for those gone.
    void Sync(const std::vector<Tab>& tabs, long frontProcessId);
    // The shell's own window, which every tab's link is given to wake it by
    // when it hands over a frame (TabLink::SetWakeWindow).
    void SetWakeWindow(void* systemWindowHandle) { wakeWindow = systemWindowHandle; }

    // Every tab told the window: the part of it that is a tab's, in points
    // and in pixels, the pixels a point, whether the window has the keyboard,
    // and for the tab in front the pointer. A tab is woken when what it is
    // told changed (but for the heartbeat), since it may be asleep between
    // frames (editor-performance.md M4 (2)).
    void TellWindow(int pointWidth, int pointHeight, int pixelWidth, int pixelHeight, float contentScale,
                    bool isFocused, bool isMinimized, const Pointer& pointer);

    // A key, a character or a wheel notch of the user's, for the tab in front.
    void ForwardKey(int key, int scancode, int action, int modifiers);
    void ForwardCharacter(unsigned int codepoint);
    void ForwardScroll(double x, double y);

    // Whether an id is a tab on Home, which has no process.
    static bool IsHomeTab(long tabId) { return tabId < 0; }

    // The switch, if one is due: the tab in front becomes the shown one once
    // it has a picture of the window's size (`width` by `height` pixels, the
    // tab's part of the window), at once when it is a tab on Home. Called
    // every frame before anything is drawn, so what the frame draws is known.
    void Advance(int width, int height);

    // Draws the shown tab's latest frame into the rectangle of the bound
    // framebuffer that is a tab's, in pixels from its bottom-left corner: its
    // top-left corner at the rectangle's, a texel a pixel, so a window being
    // resized shows the frame it has unstretched. False when there is no
    // picture to draw yet, and for a tab on Home, which the shell draws.
    bool Draw(int x, int y, int width, int height);

    // The tab whose picture is drawn, which trails the one in front by the
    // frame it takes that one to draw.
    long ShownProcessId() const { return shownProcessId; }
    long FrontProcessId() const { return frontProcessId; }
    // What the tab in front asks of the window.
    int FrontCursorShape() const;
    bool FrontWantsPointerCapture() const;
    // How many frames of the tab in front were drawn anew, and how many times
    // the picture was changed from one tab to another: for get_state.
    long long FramesShown() const { return framesShown; }
    long long Switches() const { return switches; }

private:
    struct Slot
    {
        long processId = 0;
        std::string token;
        TabLink link;
        SharedSurface::Consumer consumer;
        int openedGeneration = 0;
        TabFrameState frame;
        bool isAlive = true;
        // What the tab was told last, to wake it only for a change.
        TabWindowState told;
        bool hasBeenTold = false;
    };

    Slot* Find(long processId);
    const Slot* Find(long processId) const;
    // Reads a slot's latest frame and opens its textures when they are new.
    // Whether there is a picture of it to draw.
    bool Refresh(Slot& slot);

    std::vector<std::unique_ptr<Slot>> slots;
    void* wakeWindow = nullptr;
    long frontProcessId = 0;
    long shownProcessId = 0;
    // The front tab's frame count when it was chosen: a frame past it was
    // drawn knowing it is in front.
    long long frontChosenAtFrame = 0;
    std::chrono::steady_clock::time_point frontChosenAt;
    long long lastShownFrame = 0;
    // When the picture drawn last changed: a tab that has stopped drawing is
    // asked nothing of the window, and holds no cursor.
    std::chrono::steady_clock::time_point lastNewFrameAt;
    // The buttons the front tab has been told are down, as events.
    int toldButtons = 0;
    long long framesShown = 0;
    long long switches = 0;
};
