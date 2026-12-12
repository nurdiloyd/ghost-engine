#include "Contexts/Game/PathTracer.h"

// The half with no tracer (path-tracing.md D2): what Windows builds, and a Mac
// built with GHOST_RAY_TRACING_BACKEND=none. There is never a backend, so a
// path-traced scene is drawn by the raster renderer.

struct PathTracer::Backend
{
};

void PathTracer::BackendDeleter::operator()(Backend* backend) const
{
    delete backend;
}

std::unique_ptr<PathTracer::Backend, PathTracer::BackendDeleter> PathTracer::CreateBackend()
{
    return nullptr;
}

bool PathTracer::Trace(Backend& backend, const TraceRequest& request, GLuint& outColor, GLuint& outDepth,
                       GLuint& outFront, GLuint& outRealTime, GLuint& outAlbedo)
{
    return false;
}

bool PathTracer::CanScale(Backend& backend, int tracedWidth, int tracedHeight, int targetWidth, int targetHeight)
{
    return false;
}

std::vector<PathTracer::StageTimes> PathTracer::TakeStageTimes(Backend& backend)
{
    return {};
}

std::string PathTracer::TakeFailure(Backend& backend)
{
    return "";
}

double PathTracer::MillisecondsPerPixel(const Backend& backend)
{
    return 0.0;
}

unsigned long long PathTracer::IncompleteFrames(const Backend& backend)
{
    return 0;
}

bool PathTracer::HadStandIns(const Backend& backend)
{
    return false;
}

bool PathTracer::IsWaitingForStructures(const Backend& backend)
{
    return false;
}

std::string PathTracer::FinishBackend(Backend& backend)
{
    return "";
}

unsigned long long PathTracer::CommandBuffersCommitted(const Backend& backend)
{
    return 0;
}

unsigned long long PathTracer::CommandBuffersRetired(const Backend& backend)
{
    return 0;
}

nlohmann::json PathTracer::DescribeBackend(const Backend& backend)
{
    return nlohmann::json();
}
