#include "Contexts/Services/RayTracingService.h"

// The half with no tracer (path-tracing.md D2): what Windows builds, and a Mac
// built with GHOST_RAY_TRACING_BACKEND=none. A path-traced scene is drawn by
// the raster renderer, and this half only says so.

struct RayTracingService::Device
{
};

void RayTracingService::DeviceDeleter::operator()(Device* device) const
{
    delete device;
}

std::unique_ptr<RayTracingService::Device, RayTracingService::DeviceDeleter>
RayTracingService::OpenDevice(Capabilities& capabilities)
{
    capabilities.reason = "this build has no tracer";
    return nullptr;
}

void RayTracingService::StartCompile(Device& device)
{
}

RayTracingService::KernelState RayTracingService::ReadKernelState(const Device& device, std::string& outError)
{
    return KernelState::Unavailable;
}

void RayTracingService::WaitForCompile(Device& device)
{
}
