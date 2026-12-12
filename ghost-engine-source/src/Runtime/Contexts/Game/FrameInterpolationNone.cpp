#include "Contexts/Game/FrameInterpolation.h"

// The half for a build with no Metal (Windows, and a Mac configured with the
// ray-tracing backend "none"): a game is shown as it draws.
struct FrameInterpolation::Backend
{
};

FrameInterpolation::FrameInterpolation() = default;

FrameInterpolation::~FrameInterpolation() = default;

bool FrameInterpolation::TakeFrame(const GameRenderTarget&, const glm::mat4&, const glm::mat4&, double)
{
    return false;
}

void FrameInterpolation::PresentBetween(int, int)
{
}

void FrameInterpolation::Reset()
{
}

void FrameInterpolation::Release()
{
}

void FrameInterpolation::NoteHeldMilliseconds(double)
{
}

nlohmann::json FrameInterpolation::Describe() const
{
    return {{"available", false}};
}

bool FrameInterpolation::CaptureNext(const std::string&)
{
    return false;
}
