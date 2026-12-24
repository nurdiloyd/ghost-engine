#include "Contexts/Game/PictureCompleteness.h"
#include "Infrastructure/GLProgram.h"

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

bool PictureSettling::HasSettled()
{
    wholeInARow = PictureCompleteness::WasLastFrameWhole() ? wholeInARow + 1 : 0;
    // One frame more once a program is in, which links it.
    const bool isCompiling = GLProgram::IsCompilingAhead();
    const bool isProgramAwaited = isCompiling || wasCompiling;
    wasCompiling = isCompiling;
    return wholeInARow >= kWholeFrames && !isProgramAwaited;
}
