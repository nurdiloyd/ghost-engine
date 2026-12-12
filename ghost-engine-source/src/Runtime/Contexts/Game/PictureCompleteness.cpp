#include "Contexts/Game/PictureCompleteness.h"

namespace
{
    bool isDrawingWhole = true;
    bool wasLastWhole = false;
    unsigned long long framesDrawn = 0;
}

void PictureCompleteness::BeginFrame()
{
    isDrawingWhole = true;
}

void PictureCompleteness::NoteMissing()
{
    isDrawingWhole = false;
}

void PictureCompleteness::EndFrame()
{
    wasLastWhole = isDrawingWhole;
    ++framesDrawn;
}

bool PictureCompleteness::WasLastFrameWhole()
{
    return wasLastWhole;
}

unsigned long long PictureCompleteness::FramesDrawn()
{
    return framesDrawn;
}
