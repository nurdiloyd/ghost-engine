#pragma once

#include <atomic>
#include <cstdint>
#include <string>

// THE LINK BETWEEN A TAB AND THE SHELL (.claude/plans/editor-tabs-shell.md,
// D5). The shell owns the one window the user sees; a tab is a whole editor
// whose own window is never shown. What passes between the two every frame
// goes through a block of memory both map, never through the tab channel's
// HTTP: the shell writes the window as the tab is to know it (its size, the
// pointer, the buttons, whether it is the tab in front) and queues the keys,
// characters and wheel notches the user made; the tab writes which of its
// shared textures holds its latest frame, and what it asks of the window.
//
// The tab makes the block, named for its process and its channel's token
// (which only this user can read, in its record), and the shell opens it by
// that name. Each half has one writer: a half is read whole or read again
// (its sequence is odd while it changes), and the events are a ring with one
// hand writing and one reading.
//
// Neither side draws while nothing changes (editor-performance.md M4 (2)), so
// each writes the system's handle of its own window into its half, and the
// other wakes it there when it has written something it must see: the shell a
// tab when the window or the events changed, a tab the shell when it handed
// over a frame (WakeOtherSide).
struct TabLinkBlock
{
    static constexpr uint32_t kMagic = 0x4B4C4754;
    static constexpr uint32_t kVersion = 2;
    static constexpr int kTextureCount = 3;
    static constexpr uint32_t kEventCapacity = 256;

    uint32_t magic;
    uint32_t version;

    // The shell's half. The buttons here are what the shell holds now; a tab
    // takes them from the events instead (type 3: `key` the button, `action`
    // 1 down or 0 up, where the pointer was), so that a press and its release
    // within one of its frames are both seen, a frame apart.
    std::atomic<uint32_t> windowSequence;
    int32_t pointWidth;
    int32_t pointHeight;
    int32_t pixelWidth;
    int32_t pixelHeight;
    float contentScale;
    int32_t isFront;
    int32_t isFocused;
    int32_t isMinimized;
    int32_t buttons;
    double pointerX;
    double pointerY;
    int64_t shellHeartbeat;
    // The shell's window, which a tab wakes (an HWND on Windows).
    std::atomic<int64_t> shellWakeWindow;

    struct Event
    {
        int32_t type;
        int32_t key;
        int32_t scancode;
        int32_t action;
        int32_t modifiers;
        uint32_t codepoint;
        double x;
        double y;
    };
    std::atomic<uint32_t> eventsWritten;
    std::atomic<uint32_t> eventsRead;
    Event events[kEventCapacity];

    // The tab's half.
    std::atomic<uint32_t> frameSequence;
    int32_t generation;
    int32_t frameWidth;
    int32_t frameHeight;
    int32_t latest;
    int64_t frameCounter;
    int64_t textureHandles[kTextureCount];
    // What the tab asks of the window: the cursor's shape (0 an arrow, 1 a
    // hand, 2 an I-beam) and the cursor held for mouse look.
    std::atomic<int32_t> cursorShape;
    std::atomic<int32_t> wantsPointerCapture;
    // The tab's own (hidden) window, which the shell wakes.
    std::atomic<int64_t> tabWakeWindow;
};

// The window as a tab is told it.
struct TabWindowState
{
    int pointWidth = 0;
    int pointHeight = 0;
    int pixelWidth = 0;
    int pixelHeight = 0;
    float contentScale = 1.0f;
    bool isFront = false;
    bool isFocused = false;
    bool isMinimized = false;
    // Bit 0 the left button, 1 the middle, 2 the right.
    int buttons = 0;
    double pointerX = -1.0;
    double pointerY = -1.0;
    long long shellHeartbeat = 0;
};

// A tab's latest frame as the shell is told it.
struct TabFrameState
{
    int generation = 0;
    int width = 0;
    int height = 0;
    int latest = -1;
    long long frameCounter = 0;
    long long textureHandles[TabLinkBlock::kTextureCount] = {0, 0, 0};
};

class TabLink
{
public:
    TabLink() = default;
    ~TabLink();
    TabLink(const TabLink&) = delete;
    TabLink& operator=(const TabLink&) = delete;

    // The block's name for a tab's process and its channel's token.
    static std::string NameFor(long processId, const std::string& token);

    // The tab's: makes the block, zeroed. The shell's: opens one a tab made.
    bool Create(const std::string& name);
    bool Open(const std::string& name);
    void Close();
    bool IsOpen() const { return block != nullptr; }

    // The shell's.
    void WriteWindow(const TabWindowState& state);
    // False when the tab has not read what was queued and there is no room.
    bool PushEvent(const TabLinkBlock::Event& event);
    bool ReadFrame(TabFrameState& outState) const;
    int CursorShape() const;
    bool WantsPointerCapture() const;

    // The tab's.
    bool ReadWindow(TabWindowState& outState) const;
    // The next event, left where it is, and the same one taken: a reader that
    // may leave an event for its next frame looks first.
    bool PeekEvent(TabLinkBlock::Event& outEvent) const;
    void AdvanceEvent();
    bool PopEvent(TabLinkBlock::Event& outEvent);
    void WriteFrame(const TabFrameState& state);
    void AskCursorShape(int shape);
    void AskPointerCapture(bool isCaptured);

    // Either side's: its own window's system handle written into its half
    // (an HWND on Windows; nothing elsewhere), and the other side woken at
    // its own, if it gave one, so a loop asleep between frames
    // (WindowService::WaitForEvents) takes what was written at once.
    void SetWakeWindow(void* systemWindowHandle);
    void WakeOtherSide() const;

private:
    TabLinkBlock* block = nullptr;
    void* mapping = nullptr;
    std::string mappedName;
    bool isOwner = false;
};
