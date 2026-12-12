#pragma once
#include "Contexts/Contexts.h"
#include "Contexts/Services/TimeService.h"

class Time {
public:
    // C++ doesn't have native static generic properties like C#, 
    // so we use static methods. This achieves exactly what you wrote: 
    // retrieving the value via the Context Locator!
    
    static float DeltaTime() {
        return Contexts::Get<TimeService>()->GetDeltaTime();
    }

    static float TotalTime() {
        return Contexts::Get<TimeService>()->GetTime();
    }

    static unsigned int FrameCount() {
        return Contexts::Get<TimeService>()->GetFrameCount();
    }
};
