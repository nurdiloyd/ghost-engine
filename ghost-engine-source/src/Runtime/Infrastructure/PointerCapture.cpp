#include "Infrastructure/PointerCapture.h"

#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Input.h"

void PointerCapture::Update(IGLBridge& bridge, bool holdCursor, bool isGameCaptured, double extraLookX,
                            double extraLookY)
{
    if (holdCursor != isHoldingCursor)
    {
        bridge.SetCursorCaptured(holdCursor);
        isHoldingCursor = holdCursor;
        // Counted from where it is held, so taking it is not itself a motion.
        if (holdCursor)
        {
            bridge.GetCursorPos(&lastCursorX, &lastCursorY);
        }
    }

    double lookDeltaX = extraLookX;
    double lookDeltaY = extraLookY;
    if (isHoldingCursor)
    {
        double cursorX = 0.0;
        double cursorY = 0.0;
        bridge.GetCursorPos(&cursorX, &cursorY);
        lookDeltaX += cursorX - lastCursorX;
        lookDeltaY += cursorY - lastCursorY;
        lastCursorX = cursorX;
        lastCursorY = cursorY;
    }

    Input::PublishPointerCapture(isGameCaptured, lookDeltaX, lookDeltaY);
}

void PointerCapture::Release(IGLBridge& bridge)
{
    if (isHoldingCursor)
    {
        bridge.SetCursorCaptured(false);
        isHoldingCursor = false;
    }
    Input::PublishPointerCapture(false, 0.0, 0.0);
}
