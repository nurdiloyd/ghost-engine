#pragma once
// Objective-C++, for the Metal halves only (RayTracingServiceMacOS.mm,
// PathTracerMetal.mm), which compile with ARC: what RayTracingService::Device
// holds on macOS.
#include "Contexts/Services/RayTracingService.h"

#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <tuple>

// The kernels, as the compiler hands them over on its own queue. `state` is
// written last, with release ordering, so the main thread that reads it with
// acquire ordering sees the pipelines and the error it published.
struct RayTracingKernels
{
    std::atomic<int> state{static_cast<int>(RayTracingService::KernelState::Compiling)};
    std::string error;
    // path-tracing.md M1b's stand-in for the tracer: a picture whose every
    // number is known, and the frame's stamp written after it.
    id<MTLComputePipelineState> testPattern = nil;
    id<MTLComputePipelineState> stampFrame = nil;
    // The tracer: a sample of a band of the picture's rows, accumulated, and
    // the picture written from the sums; the depth and the front layer a new
    // picture starts with.
    id<MTLComputePipelineState> trace = nil;
    id<MTLComputePipelineState> resolve = nil;
    id<MTLComputePipelineState> primary = nil;
    // The real-time picture (M4): a sample at the traced size, recombined
    // once its indirect light is denoised; and the stage boundaries timed.
    id<MTLComputePipelineState> traceRealTime = nil;
    id<MTLComputePipelineState> recombine = nil;
    id<MTLComputePipelineState> marker = nil;
    // The radiance cache's frame (photoreal.md M5a).
    id<MTLComputePipelineState> resolveRadianceCache = nil;
    // The ray probe of a Debug build's set_path_tracing_debug (photoreal.md
    // M0); the tracer runs without it.
    id<MTLComputePipelineState> probeRays = nil;
};

// The real-time picture's upscalers (M4), one for each traced size and target
// size asked for: a fixed scaler at each of the quality steps is sharper than
// one scaler for all of them (M4's research), and each takes 80 ms to 1 s to
// make, so they are made on a serial queue of their own, across reloads, for
// the target size last asked for only: those for another are let go, and one
// queued for another is not made.
struct RayTracingScalers
{
    // inputWidth, inputHeight, outputWidth, outputHeight, and what it scales
    // (RayTracingScalerFor's `role`).
    using Key = std::tuple<int, int, int, int, int>;
    std::mutex mutex;
    std::map<Key, id<MTLFXTemporalScaler>> ready;
    std::set<Key> pending;
    // Those that could not be made; not asked for again.
    std::set<Key> failed;
    // The target size last asked for.
    int wantedOutputWidth = 0;
    int wantedOutputHeight = 0;
    dispatch_queue_t queue = nil;
    // Left when a scaler's making has finished, so Shutdown can wait for it.
    dispatch_group_t group = nil;
};

struct RayTracingService::Device
{
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    // Shared with the compiler's completion handler, which may answer after
    // anything else here has gone.
    std::shared_ptr<RayTracingKernels> kernels;
    // Left when the compiler has answered, so Shutdown can wait for it.
    dispatch_group_t compileGroup = nil;
    // Shared with the queue that makes them, for the same reason.
    std::shared_ptr<RayTracingScalers> scalers;
};

// The scaler from a traced size to a target size, made already; nil while it
// is being made (asking again is free), and nil for good when it cannot be.
// Each `role` is a scaler of its own, since each holds the history of what
// it scales: 0 the real-time picture, 1 its albedo (photoreal.md M4a).
// Main thread.
id<MTLFXTemporalScaler> RayTracingScalerFor(RayTracingService::Device& device, int inputWidth, int inputHeight,
                                             int outputWidth, int outputHeight, int role = 0);
