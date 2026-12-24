#include "TimeService.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/WindowService.h"
void TimeService::Bind()
{
    LogService::Log("[TimeService] Initialized.");
    lastTime = Contexts::Get<WindowService>()->GetBridge()->GetTime();
}

void TimeService::Update()
{
    // In double: a float's seconds step by a sixteenth of a millisecond after
    // a quarter of an hour and by a millisecond after three, which an evening's
    // play would feel as a stutter.
    const double currentTime = Contexts::Get<WindowService>()->GetBridge()->GetTime();
    deltaTime = static_cast<float>(currentTime - lastTime);
    lastTime = currentTime;

    if (deltaTime > 0.1f)
    {
        deltaTime = 0.016f;
    }
    if (fixedStepFramesLeft > 0)
    {
        deltaTime = fixedStepSeconds;
        --fixedStepFramesLeft;
    }
    
    time += deltaTime;
    frameCount++;
}

void TimeService::HoldFixedStep(float seconds, unsigned int frames)
{
    fixedStepSeconds = seconds;
    fixedStepFramesLeft = frames;
    if (frames > 0)
    {
        deltaTime = seconds;
    }
}

void TimeService::NoteSwap(double workMilliseconds, double intervalMilliseconds)
{
    NotedFrame& noted = notedFrames[swapCount % kNotedFrames];
    noted.frame = swapCount;
    noted.isNoted = true;
    noted.workMilliseconds = workMilliseconds;
    noted.intervalMilliseconds = intervalMilliseconds;
    ++swapCount;
}

bool TimeService::ReadFrame(unsigned int swap, double& outWorkMilliseconds, double& outIntervalMilliseconds) const
{
    const NotedFrame& noted = notedFrames[swap % kNotedFrames];
    if (!noted.isNoted || noted.frame != swap)
    {
        return false;
    }
    outWorkMilliseconds = noted.workMilliseconds;
    outIntervalMilliseconds = noted.intervalMilliseconds;
    return true;
}

void TimeService::Shutdown()
{
    LogService::Log("[TimeService] Shutting down.");
}
