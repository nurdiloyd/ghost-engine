#include "Contexts/Editor/Tabs/ShellView.h"

#include "Contexts/Services/LogService.h"

#include <algorithm>

namespace
{
    // How long the shell waits for a tab just chosen to hand over a frame
    // drawn since, before it shows the last one that tab has: a tab that hangs
    // is still switched to, with what it drew last.
    constexpr double kFreshFrameWaitSeconds = 0.5;

    long long NowMilliseconds()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }
}

ShellView::Slot* ShellView::Find(long processId)
{
    for (const std::unique_ptr<Slot>& slot : slots)
    {
        if (slot->processId == processId)
        {
            return slot.get();
        }
    }
    return nullptr;
}

const ShellView::Slot* ShellView::Find(long processId) const
{
    for (const std::unique_ptr<Slot>& slot : slots)
    {
        if (slot->processId == processId)
        {
            return slot.get();
        }
    }
    return nullptr;
}

void ShellView::Sync(const std::vector<Tab>& tabs, long wantedFront)
{
    for (const std::unique_ptr<Slot>& slot : slots)
    {
        slot->isAlive = false;
    }
    for (const Tab& tab : tabs)
    {
        Slot* slot = Find(tab.processId);
        if (slot == nullptr)
        {
            slots.push_back(std::make_unique<Slot>());
            slot = slots.back().get();
            slot->processId = tab.processId;
            slot->token = tab.token;
        }
        slot->isAlive = true;
        // A tab makes its link as it starts: tried again until it is there.
        if (!slot->link.IsOpen() && slot->link.Open(TabLink::NameFor(tab.processId, tab.token)))
        {
            slot->link.SetWakeWindow(wakeWindow);
        }
    }
    // A tab that is gone keeps its slot only while its picture is the one
    // drawn, so the window has something to show until another's is ready.
    slots.erase(std::remove_if(slots.begin(), slots.end(),
                               [this](const std::unique_ptr<Slot>& slot)
                               {
                                   return !slot->isAlive && slot->processId != shownProcessId;
                               }),
                slots.end());

    if (wantedFront != frontProcessId)
    {
        // The tab that steps back lets every button go by itself.
        toldButtons = 0;
        frontProcessId = wantedFront;
        frontChosenAt = std::chrono::steady_clock::now();
        Slot* front = Find(frontProcessId);
        TabFrameState state;
        frontChosenAtFrame = (front != nullptr && front->link.ReadFrame(state)) ? state.frameCounter : 0;
    }
}

void ShellView::TellWindow(int pointWidth, int pointHeight, int pixelWidth, int pixelHeight, float contentScale,
                           bool isFocused, bool isMinimized, const Pointer& pointer)
{
    long long heartbeat = NowMilliseconds();
    for (const std::unique_ptr<Slot>& slot : slots)
    {
        if (!slot->isAlive || !slot->link.IsOpen())
        {
            continue;
        }
        bool isFront = slot->processId == frontProcessId;
        TabWindowState state;
        state.pointWidth = pointWidth;
        state.pointHeight = pointHeight;
        state.pixelWidth = pixelWidth;
        state.pixelHeight = pixelHeight;
        state.contentScale = contentScale;
        state.isFront = isFront;
        state.isFocused = isFocused;
        state.isMinimized = isMinimized;
        state.buttons = isFront ? pointer.buttons : 0;
        state.pointerX = isFront ? pointer.x : -1.0;
        state.pointerY = isFront ? pointer.y : -1.0;
        state.shellHeartbeat = heartbeat;
        slot->link.WriteWindow(state);
        const TabWindowState& told = slot->told;
        bool isChanged = !slot->hasBeenTold || state.pointWidth != told.pointWidth ||
                         state.pointHeight != told.pointHeight || state.pixelWidth != told.pixelWidth ||
                         state.pixelHeight != told.pixelHeight || state.contentScale != told.contentScale ||
                         state.isFront != told.isFront || state.isFocused != told.isFocused ||
                         state.isMinimized != told.isMinimized || state.buttons != told.buttons ||
                         state.pointerX != told.pointerX || state.pointerY != told.pointerY;
        slot->told = state;
        slot->hasBeenTold = true;
        if (isFront && pointer.buttons != toldButtons)
        {
            // A button that changed, as an event where the pointer was: the
            // tab sees every press and release, each in a frame of its own.
            for (int button = 0; button < 3; button++)
            {
                int bit = 1 << button;
                if ((pointer.buttons & bit) != (toldButtons & bit))
                {
                    TabLinkBlock::Event event = {};
                    event.type = 3;
                    event.key = button;
                    event.action = (pointer.buttons & bit) != 0 ? 1 : 0;
                    event.x = pointer.x;
                    event.y = pointer.y;
                    slot->link.PushEvent(event);
                }
            }
            toldButtons = pointer.buttons;
            isChanged = true;
        }
        if (isChanged)
        {
            slot->link.WakeOtherSide();
        }
    }
}

void ShellView::ForwardKey(int key, int scancode, int action, int modifiers)
{
    Slot* front = Find(frontProcessId);
    if (front == nullptr || !front->isAlive)
    {
        return;
    }
    TabLinkBlock::Event event = {};
    event.type = 0;
    event.key = key;
    event.scancode = scancode;
    event.action = action;
    event.modifiers = modifiers;
    front->link.PushEvent(event);
    front->link.WakeOtherSide();
}

void ShellView::ForwardCharacter(unsigned int codepoint)
{
    Slot* front = Find(frontProcessId);
    if (front == nullptr || !front->isAlive)
    {
        return;
    }
    TabLinkBlock::Event event = {};
    event.type = 1;
    event.codepoint = codepoint;
    front->link.PushEvent(event);
    front->link.WakeOtherSide();
}

void ShellView::ForwardScroll(double x, double y)
{
    Slot* front = Find(frontProcessId);
    if (front == nullptr || !front->isAlive)
    {
        return;
    }
    TabLinkBlock::Event event = {};
    event.type = 2;
    event.x = x;
    event.y = y;
    front->link.PushEvent(event);
    front->link.WakeOtherSide();
}

bool ShellView::Refresh(Slot& slot)
{
    TabFrameState state;
    if (slot.isAlive && slot.link.ReadFrame(state) && state.latest >= 0)
    {
        if (state.generation != slot.openedGeneration)
        {
            if (slot.consumer.Open(state.textureHandles, state.width, state.height))
            {
                slot.openedGeneration = state.generation;
            }
            else
            {
                // Its textures were made anew between the read and the open:
                // the next frame reads them again.
                return slot.consumer.IsOpen();
            }
        }
        slot.frame = state;
    }
    return slot.consumer.IsOpen() && slot.frame.latest >= 0;
}

void ShellView::Advance(int width, int height)
{
    if (frontProcessId == shownProcessId)
    {
        return;
    }
    // Home is the shell's own picture, always ready.
    if (IsHomeTab(frontProcessId))
    {
        shownProcessId = frontProcessId;
        switches++;
        lastShownFrame = 0;
        return;
    }
    Slot* front = Find(frontProcessId);
    if (front == nullptr || !Refresh(*front))
    {
        return;
    }
    double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - frontChosenAt).count();
    // Drawn since it was chosen, and at the window's size: a tab new to
    // the window draws its first frames before it knows that size.
    bool hasFreshFrame = front->frame.frameCounter > frontChosenAtFrame && front->frame.width == width &&
                         front->frame.height == height;
    // Nothing shown yet is replaced by whatever there is; Home, which is
    // always there to draw, only by a fresh frame.
    bool isShownGone = shownProcessId == 0 || (!IsHomeTab(shownProcessId) && Find(shownProcessId) == nullptr);
    if (hasFreshFrame || waited > kFreshFrameWaitSeconds || isShownGone)
    {
        shownProcessId = frontProcessId;
        switches++;
        lastShownFrame = 0;
        // The one before it, if it has gone, goes with the next Sync.
    }
}

bool ShellView::Draw(int x, int y, int width, int height)
{
    Advance(width, height);
    if (IsHomeTab(shownProcessId))
    {
        return false;
    }
    Slot* shown = Find(shownProcessId);
    if (shown == nullptr || !Refresh(*shown))
    {
        return false;
    }
    if (shown->frame.frameCounter != lastShownFrame)
    {
        lastShownFrame = shown->frame.frameCounter;
        lastNewFrameAt = std::chrono::steady_clock::now();
        framesShown++;
    }
    // Its top-left corner at the rectangle's, a texel a pixel.
    int drawWidth = std::min(width, shown->consumer.Width());
    int drawHeight = std::min(height, shown->consumer.Height());
    int sourceY = shown->consumer.Height() - drawHeight;
    int targetY = y + height - drawHeight;
    shown->consumer.Draw(shown->frame.latest, 0, sourceY, drawWidth, drawHeight, x, targetY);
    return true;
}

int ShellView::FrontCursorShape() const
{
    const Slot* front = Find(frontProcessId);
    return (front != nullptr && front->isAlive) ? front->link.CursorShape() : 0;
}

bool ShellView::FrontWantsPointerCapture() const
{
    const Slot* front = Find(frontProcessId);
    // Only a tab that is shown and still drawing: one that hangs must not
    // keep the user's cursor.
    bool isDrawing = shownProcessId == frontProcessId &&
                     std::chrono::steady_clock::now() - lastNewFrameAt < std::chrono::seconds(1);
    return front != nullptr && front->isAlive && isDrawing && front->link.WantsPointerCapture();
}
