#pragma once
#include <memory>
#include "Infrastructure/Bridges/IGLBridge.h"

class ApplicationContextController
{
public:
    ApplicationContextController();
    ~ApplicationContextController();
    void Run();
    // False when a frame was already being drawn (a redraw the system asked
    // for from inside one), so nothing was drawn to show.
    bool RenderFrame();

private:
    // How long the main loop waits for an event before its next frame: 0
    // when the next comes at once (editor-performance.md M4 (2)).
    double SecondsToWait() const;
};
