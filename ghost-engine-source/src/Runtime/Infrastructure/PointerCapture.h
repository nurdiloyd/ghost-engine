#pragma once

class IGLBridge;

// The host's half of mouse look (Input::RequestPointerCapture, sands-engine.md
// E1a): it holds the window's cursor while the pointer is the game's and turns
// the cursor's travel into the motion Input hands the game. The editor and a
// player each own one. Each decides for itself, every frame and before the game
// phase, whether the pointer is the game's and whether the real cursor is to be
// held for it, and hands both here.
//
// The two are apart because an agent can have the pointer without the user's
// cursor: while an agent holds the lock, the game's pointer is the agent's and
// moves only by /input "look", and the user's cursor is left alone.
class PointerCapture
{
public:
    // Once per frame. `holdCursor`: hide and hold the real cursor and count its
    // travel. `isGameCaptured`: the pointer is the game's this frame, held or
    // not. `extraLookX/Y`: motion from elsewhere this frame (an agent's look),
    // added to the cursor's. Publishes the outcome to Input.
    void Update(IGLBridge& bridge, bool holdCursor, bool isGameCaptured, double extraLookX, double extraLookY);

    // Whether the real cursor is held now.
    bool IsHoldingCursor() const { return isHoldingCursor; }

    // Give the cursor back at once, as the host goes away.
    void Release(IGLBridge& bridge);

private:
    bool isHoldingCursor = false;
    // Where the held cursor was counted from last frame.
    double lastCursorX = 0.0;
    double lastCursorY = 0.0;
};
