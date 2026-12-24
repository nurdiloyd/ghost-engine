#pragma once
#include "Contexts/IAppContextUnit.h"

#include <array>

class TimeService : public IAppContextUnit {
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    void CalculateDeltaTime();

    float GetDeltaTime() const { return deltaTime; }
    float GetTime() const { return static_cast<float>(time); }
    unsigned int GetFrameCount() const { return frameCount; }

    // Every frame's delta exactly `seconds` for the next `frames` frames, this
    // one's too (a command runs after the frame's Update), whatever the wall
    // clock says: capture_frames' fixed step, so a captured run is the same
    // run every time. 0 frames lets go.
    void HoldFixedStep(float seconds, unsigned int frames);

    // A frame's own work and its whole interval, in milliseconds, which the
    // window's swap notes: the work runs from the last swap's end to this
    // one's call (the CPU's time, with whatever it waited for the GPU, but
    // not the wait for the display), the interval to this one's end. Kept by
    // the swap's index — what NextSwap gives while the frame is drawn, in the
    // editor's loop and the player's alike, whichever order they update
    // TimeService and draw in — and read back for the last kNotedFrames
    // swaps; false for one not noted (path-tracing.md M4: the budget covers
    // the whole frame).
    void NoteSwap(double workMilliseconds, double intervalMilliseconds);
    unsigned int NextSwap() const { return swapCount; }
    bool ReadFrame(unsigned int swap, double& outWorkMilliseconds, double& outIntervalMilliseconds) const;

private:
    double lastTime = 0.0;
    float deltaTime = 0.0f;
    double time = 0.0;
    unsigned int frameCount = 0;
    // After the members a game module's inline accessors read, so their
    // places do not move.
    float fixedStepSeconds = 0.0f;
    unsigned int fixedStepFramesLeft = 0;
    struct NotedFrame
    {
        unsigned int frame = 0;
        bool isNoted = false;
        double workMilliseconds = 0.0;
        double intervalMilliseconds = 0.0;
    };
    static constexpr unsigned int kNotedFrames = 64;
    std::array<NotedFrame, kNotedFrames> notedFrames = {};
    unsigned int swapCount = 0;
};
