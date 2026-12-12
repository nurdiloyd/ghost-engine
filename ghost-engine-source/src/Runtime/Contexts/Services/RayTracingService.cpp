#include "Contexts/Services/RayTracingService.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>

namespace
{
    // Set to "off" in the environment, a path-traced scene is drawn raster: the
    // fallback, on a machine that could trace.
    const char* kTurnOffVariable = "GHOST_RAY_TRACING";

    double NowSeconds()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    const char* KernelStateName(RayTracingService::KernelState state)
    {
        switch (state)
        {
            case RayTracingService::KernelState::Unavailable:
                return "unavailable";
            case RayTracingService::KernelState::Compiling:
                return "compiling";
            case RayTracingService::KernelState::Ready:
                return "ready";
            case RayTracingService::KernelState::Failed:
                return "failed";
        }
        return "unavailable";
    }

    std::string DescribeForLog(const RayTracingService::Capabilities& capabilities)
    {
        std::string described = "[RayTracing] ";
        if (capabilities.backend == "none")
        {
            described += "No tracer";
        }
        else
        {
            described += "Metal on " + capabilities.device;
            if (!capabilities.gpuFamily.empty())
            {
                described += " (" + capabilities.gpuFamily;
                described += capabilities.hardwareRayTracing ? ", ray-tracing hardware)" : ", rays on the shader cores)";
            }
        }

        if (capabilities.available)
        {
            return described + ": a path-traced scene is traced once its kernels are compiled.";
        }
        return described + ": a path-traced scene is drawn raster, because " + capabilities.reason + ".";
    }

    nlohmann::json Property(const std::string& type, const std::string& description)
    {
        return {{"type", type}, {"description", description}};
    }
}

RayTracingService::RayTracingService() = default;

RayTracingService::~RayTracingService() = default;

void RayTracingService::Bind()
{
    device = OpenDevice(capabilities);
    ReadRefreshPeriod();

    const char* turnedOff = std::getenv(kTurnOffVariable);
    if (capabilities.available && turnedOff != nullptr && std::string(turnedOff) == "off")
    {
        capabilities.available = false;
        capabilities.reason = std::string("it is turned off by ") + kTurnOffVariable + "=off";
    }

    LogService::Log(DescribeForLog(capabilities));

    // Compiled once for the process, off the main thread: a path-traced scene
    // drawn before the kernels are in is drawn raster.
    if (capabilities.available && device != nullptr)
    {
        compileStartSeconds = NowSeconds();
        StartCompile(*device);
        reportedKernelState = KernelState::Compiling;
    }

    Contexts::Get<CommandRegistry>()->AddStateSection("rayTracing", [this]()
    {
        nlohmann::json state;
        state["state"] = KernelStateName(GetKernelState());
        state["available"] = capabilities.available;
        // Why it cannot trace on this machine, or why it stopped.
        std::string reason = !capabilities.available ? capabilities.reason : turnedOffReason;
        state["reason"] = reason.empty() ? nlohmann::json() : nlohmann::json(reason);
        state["turnedOff"] = !turnedOffReason.empty();
        state["backend"] = capabilities.backend;
        state["device"] = capabilities.device;
        state["gpuFamily"] = capabilities.gpuFamily.empty() ? nlohmann::json() : nlohmann::json(capabilities.gpuFamily);
        state["supportsRayTracing"] = capabilities.supportsRayTracing;
        state["supportsRayTracingFromRender"] = capabilities.supportsRayTracingFromRender;
        state["hardwareRayTracing"] = capabilities.hardwareRayTracing;
        state["svgf"] = capabilities.svgf;
        state["temporalScaler"] = capabilities.temporalScaler;
        state["denoisedScaler"] = capabilities.denoisedScaler;
        state["kernelCompileMs"] = (compileMilliseconds > 0.0) ? nlohmann::json(compileMilliseconds) : nlohmann::json();
        state["enabled"] = isEnabled;
        state["quality"] = {{"bounces", qualitySettings.bounces},
                            {"resolutionScale", qualitySettings.resolutionScale},
                            {"budgetMs", qualitySettings.budgetMs},
                            {"frameBudgetMs", FrameBudgetMilliseconds()},
                            {"targetPeriodMs", TargetPeriodMilliseconds()},
                            {"refreshPeriodMs", refreshPeriodMilliseconds},
                            {"samplesWhenStill", qualitySettings.samplesWhenStill},
                            {"seed", qualitySettings.seed}};
        state["renderRequest"] = renderRequest.isPending
            ? nlohmann::json({{"count", renderRequest.count},
                              {"seed", renderRequest.seed},
                              {"taken", renderRequest.owner != nullptr}})
            : nlohmann::json();
        state["debug"] = {{"testPattern", debugSettings.testPattern},
                          {"busyIterations", debugSettings.busyIterations},
                          {"skipScheduledWait", debugSettings.skipScheduledWait},
                          {"failOnce", debugSettings.failOnce},
                          {"testDepthMeters", debugSettings.testDepthMeters},
                          {"buildBudgetMs", debugSettings.buildBudgetMilliseconds}};
        state["tracer"] = tracerReport ? tracerReport() : nlohmann::json();
        return state;
    });

    RegisterCommands();
}

void RayTracingService::Update()
{
    constexpr double kRefreshReadSeconds = 2.0;
    if (NowSeconds() - refreshReadSeconds > kRefreshReadSeconds)
    {
        ReadRefreshPeriod();
    }

    // A render_frames no traced frame has served for a while is waiting for
    // a path-traced scene that is not being drawn.
    constexpr double kRenderRequestPatienceSeconds = 3.0;
    if (renderRequest.isPending)
    {
        double now = NowSeconds();
        if (renderRequest.owner == nullptr && now - renderRequest.askedSeconds > kRenderRequestPatienceSeconds)
        {
            std::string whyNot = WhyNotTraced();
            if (whyNot == "nothing stops it")
            {
                whyNot = "no path-traced scene is on show (the Game view, or the Scene view with its preview)";
            }
            CommandReply reply = renderRequest.reply;
            renderRequest = RenderRequest();
            reply.Fail("No frames were rendered, because " + whyNot + ".");
        }
        else if (renderRequest.owner != nullptr &&
                 now - renderRequest.lastProgressSeconds > kRenderRequestPatienceSeconds)
        {
            CommandReply reply = renderRequest.reply;
            renderRequest = RenderRequest();
            reply.Fail("The tracer added no sample for " + std::to_string(static_cast<int>(kRenderRequestPatienceSeconds)) +
                       " s, so the picture was not rendered.");
        }
    }

    if (reportedKernelState != KernelState::Compiling || device == nullptr)
    {
        return;
    }

    std::string error;
    KernelState state = ReadKernelState(*device, error);
    if (state == KernelState::Compiling)
    {
        return;
    }

    reportedKernelState = state;
    compileMilliseconds = (NowSeconds() - compileStartSeconds) * 1000.0;
    if (state == KernelState::Ready)
    {
        LogService::Log("[RayTracing] Kernels ready in " + std::to_string(static_cast<int>(compileMilliseconds)) + " ms.");
    }
    else
    {
        LogService::Log("[RayTracing] The kernels did not compile, so a path-traced scene is drawn raster: " + error);
    }
}

void RayTracingService::Shutdown()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    registry->RemoveStateSection("rayTracing");
    registry->Unregister("set_path_tracing_quality");
    registry->Unregister("set_path_tracing_debug");
    registry->Unregister("render_frames");
    if (renderRequest.isPending)
    {
        CommandReply reply = renderRequest.reply;
        renderRequest = RenderRequest();
        reply.Fail("The application is closing.");
    }
    tracerReportOwner = nullptr;
    tracerReport = nullptr;

    // The compiler's answer, if it is still to come, before the device goes.
    if (device != nullptr)
    {
        WaitForCompile(*device);
    }
    device.reset();
}

RayTracingService::KernelState RayTracingService::GetKernelState() const
{
    if (!capabilities.available || device == nullptr)
    {
        return KernelState::Unavailable;
    }
    std::string error;
    return ReadKernelState(*device, error);
}

double RayTracingService::FrameBudgetMilliseconds() const
{
    if (qualitySettings.budgetMs > 0.0f)
    {
        return qualitySettings.budgetMs;
    }
    return 0.85 * TargetPeriodMilliseconds();
}

double RayTracingService::TargetPeriodMilliseconds() const
{
    // Never faster than 60 Hz (decided 2026-10-22): on a faster display the
    // tracer would otherwise trade all its quality for frames this GPU
    // cannot give.
    return std::max(refreshPeriodMilliseconds, 1000.0 / 60.0);
}

void RayTracingService::ReadRefreshPeriod()
{
    refreshReadSeconds = NowSeconds();
    // The display the window's centre is on, which is the one its frames are
    // shown at; the main display when there is no window yet, or its centre
    // is on none.
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    GLFWwindow* window = static_cast<GLFWwindow*>(Contexts::Get<WindowService>()->GetNativeWindow());
    if (window != nullptr)
    {
        int windowX = 0;
        int windowY = 0;
        int windowWidth = 0;
        int windowHeight = 0;
        glfwGetWindowPos(window, &windowX, &windowY);
        glfwGetWindowSize(window, &windowWidth, &windowHeight);
        int centreX = windowX + windowWidth / 2;
        int centreY = windowY + windowHeight / 2;
        int monitorCount = 0;
        GLFWmonitor** monitors = glfwGetMonitors(&monitorCount);
        for (int index = 0; index < monitorCount; ++index)
        {
            int monitorX = 0;
            int monitorY = 0;
            glfwGetMonitorPos(monitors[index], &monitorX, &monitorY);
            const GLFWvidmode* candidate = glfwGetVideoMode(monitors[index]);
            if (candidate != nullptr && centreX >= monitorX && centreX < monitorX + candidate->width &&
                centreY >= monitorY && centreY < monitorY + candidate->height)
            {
                monitor = monitors[index];
                break;
            }
        }
    }
    const GLFWvidmode* mode = (monitor != nullptr) ? glfwGetVideoMode(monitor) : nullptr;
    if (mode != nullptr && mode->refreshRate > 0)
    {
        refreshPeriodMilliseconds = 1000.0 / static_cast<double>(mode->refreshRate);
    }
}

bool RayTracingService::CanTrace() const
{
    return isEnabled && turnedOffReason.empty() && GetKernelState() == KernelState::Ready;
}

void RayTracingService::TurnOffForSession(const std::string& why)
{
    if (!turnedOffReason.empty())
    {
        return;
    }
    turnedOffReason = why;
    LogService::Log("[RayTracing] The tracer is off until the application restarts, because " + why +
                    ": path-traced scenes are drawn raster.");
}

std::string RayTracingService::WhyNotTraced() const
{
    if (!capabilities.available)
    {
        return capabilities.reason;
    }
    if (!turnedOffReason.empty())
    {
        return turnedOffReason + ", so the tracer is off until the application restarts";
    }
    if (!isEnabled)
    {
        return "set_path_tracing_quality turned the tracer off";
    }
    switch (GetKernelState())
    {
        case KernelState::Compiling:
            return "the kernels are still compiling";
        case KernelState::Failed:
            return "the kernels did not compile (the log says why)";
        default:
            break;
    }
    return "nothing stops it";
}

bool RayTracingService::TakeFailureInjection()
{
    bool fails = debugSettings.failOnce;
    debugSettings.failOnce = false;
    return fails;
}

bool RayTracingService::TakeProbeRequest()
{
    bool probes = debugSettings.probe;
    debugSettings.probe = false;
    return probes;
}

bool RayTracingService::TakeRenderRequest(const void* owner, unsigned int& outCount, unsigned int& outSeed)
{
    if (!renderRequest.isPending || renderRequest.owner != nullptr)
    {
        return false;
    }
    renderRequest.owner = owner;
    renderRequest.lastProgressSeconds = NowSeconds();
    outCount = renderRequest.count;
    outSeed = renderRequest.seed;
    return true;
}

bool RayTracingService::IsServingRenderRequest(const void* owner) const
{
    return renderRequest.isPending && owner != nullptr && renderRequest.owner == owner;
}

void RayTracingService::NoteRenderProgress(const void* owner)
{
    if (IsServingRenderRequest(owner))
    {
        renderRequest.lastProgressSeconds = NowSeconds();
    }
}

void RayTracingService::AnswerRenderRequest(const void* owner, const nlohmann::json& data)
{
    if (!IsServingRenderRequest(owner))
    {
        return;
    }
    CommandReply reply = renderRequest.reply;
    unsigned int count = renderRequest.count;
    renderRequest = RenderRequest();
    reply.Succeed("Rendered " + std::to_string(count) + " sample(s).", data);
}

void RayTracingService::FailRenderRequest(const void* owner, const std::string& why)
{
    if (!IsServingRenderRequest(owner))
    {
        return;
    }
    CommandReply reply = renderRequest.reply;
    renderRequest = RenderRequest();
    reply.Fail("No frames were rendered, because " + why + ".");
}

void RayTracingService::SetTracerReport(const void* owner, std::function<nlohmann::json()> report)
{
    tracerReportOwner = owner;
    tracerReport = std::move(report);
}

void RayTracingService::ClearTracerReport(const void* owner)
{
    if (owner == tracerReportOwner)
    {
        tracerReportOwner = nullptr;
        tracerReport = nullptr;
    }
    // A request its tracer took and never answered (a reload came) goes back
    // for the next game's tracer, which starts the picture again.
    if (IsServingRenderRequest(owner))
    {
        renderRequest.owner = nullptr;
        renderRequest.askedSeconds = NowSeconds();
    }
}

void RayTracingService::RegisterCommands()
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();

    CommandSpec setQuality;
    setQuality.name = "set_path_tracing_quality";
    setQuality.description = "Set how the path tracer draws a scene that asks to be path traced "
                             "(path-tracing.md D7): `enabled` false draws it raster on this machine, true lets it "
                             "be traced again where this machine can. A moving picture is traced at a size and "
                             "bounce count the frame budget chooses, and these pin them: `bounces` (1 to 8, or 0 "
                             "to light every hit as raster does — no bounced light, the fill unoccluded; -1 lets "
                             "the budget choose again, between 1 and 3; past 3 is for a reference still picture, "
                             "a room's light from every bounce it gives), `resolutionScale` (the traced size against the target, 1/3 "
                             "to 1; 0 lets the budget choose) and `budgetMs` (the time a whole frame may take, "
                             "the tracer's work and the rest of the frame's; 0 is 85 % of the display's refresh "
                             "period, but never of less than 60 Hz's). `samplesWhenStill` is how many samples a "
                             "still picture gathers before the tracer stops. In the editor and in a player alike, "
                             "and it outlasts a reload. Answers with the settings as they now are and whether such "
                             "a scene is traced now (`tracing`), with why not.";
    setQuality.category = "editor";
    setQuality.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"enabled", Property("boolean", "Whether a path-traced scene is traced (default true).")},
          {"bounces", Property("integer", "Bounces a path takes, 0 to 8, pinned; 0 lights a hit as raster does; -1 "
                                          "lets the frame budget choose (the default; a still picture then takes 2).")},
          {"resolutionScale", Property("number", "The traced size against the target, 1/3 to 1, pinned to the nearest "
                                                 "step; 0 lets the frame budget choose (the default).")},
          {"budgetMs", Property("number", "The milliseconds a whole traced frame may take; 0 for 85 % of the "
                                          "display's refresh period, never of less than 60 Hz's (the default).")},
          {"samplesWhenStill", Property("integer", "Samples a still picture gathers, 1 to 16384 (default 256).")}}}};
    registry->Register(setQuality, [this](const nlohmann::json& args, CommandReply reply)
    {
        // Every value checked before any is set, so a refused call changes
        // nothing.
        if (args.contains("bounces") && (args["bounces"].get<int>() < -1 || args["bounces"].get<int>() > 8))
        {
            reply.Fail("bounces is 0 to 8, or -1 for the frame budget to choose.");
            return;
        }
        if (args.contains("resolutionScale"))
        {
            float scale = args["resolutionScale"].get<float>();
            if (!(scale == 0.0f || (scale >= 1.0f / 3.0f - 1e-4f && scale <= 1.0f)))
            {
                reply.Fail("resolutionScale is 1/3 to 1, or 0 for the frame budget to choose.");
                return;
            }
        }
        if (args.contains("budgetMs") && !(args["budgetMs"].get<float>() >= 0.0f && args["budgetMs"].get<float>() <= 1000.0f))
        {
            reply.Fail("budgetMs is 0 to 1000; 0 is 85 % of the display's refresh period, at least 60 Hz's.");
            return;
        }
        if (args.contains("samplesWhenStill") &&
            (args["samplesWhenStill"].get<int>() < 1 || args["samplesWhenStill"].get<int>() > 16384))
        {
            reply.Fail("samplesWhenStill is 1 to 16384.");
            return;
        }
        if (args.contains("bounces"))
        {
            qualitySettings.bounces = args["bounces"].get<int>();
        }
        if (args.contains("resolutionScale"))
        {
            qualitySettings.resolutionScale = args["resolutionScale"].get<float>();
        }
        if (args.contains("budgetMs"))
        {
            qualitySettings.budgetMs = args["budgetMs"].get<float>();
        }
        if (args.contains("samplesWhenStill"))
        {
            qualitySettings.samplesWhenStill = static_cast<unsigned int>(args["samplesWhenStill"].get<int>());
        }
        if (args.contains("enabled"))
        {
            isEnabled = args["enabled"].get<bool>();
        }
        bool tracing = CanTrace();
        std::string message = tracing ? "Path-traced scenes are traced." : "Path-traced scenes are drawn raster";
        if (!tracing)
        {
            message += ", because " + WhyNotTraced() + ".";
        }
        reply.Succeed(message, {{"enabled", isEnabled},
                                {"tracing", tracing},
                                {"bounces", qualitySettings.bounces},
                                {"resolutionScale", qualitySettings.resolutionScale},
                                {"budgetMs", qualitySettings.budgetMs},
                                {"frameBudgetMs", FrameBudgetMilliseconds()},
                                {"samplesWhenStill", qualitySettings.samplesWhenStill}});
    });

    CommandSpec renderFrames;
    renderFrames.name = "render_frames";
    renderFrames.description = "Render the path-traced scene on show as a still picture of exactly `count` samples "
                               "from `seed` (default 0), starting it again, and answer once they are on screen: the "
                               "picture then stays at those samples until something in it changes, so a "
                               "screenshot after the answer is that picture and the same request makes the same "
                               "pixels. The first sample is traced in one frame and each later one a band of rows "
                               "a frame (what the rest of the frame leaves of the budget), so a large picture's "
                               "sample takes several "
                               "frames; the answer waits until the GPU has finished the last, and a frame it "
                               "stopped refuses the request. Refused when no path-traced scene is being traced.";
    renderFrames.category = "editor";
    renderFrames.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"count", Property("integer", "Samples, 1 to 16384.")},
          {"seed", Property("integer", "Where the random numbers start, 0 to 4294967295 (default 0).")}}},
        {"required", {"count"}}};
    registry->Register(renderFrames, [this](const nlohmann::json& args, CommandReply reply)
    {
        int count = args["count"].get<int>();
        long long seed = args.value("seed", 0LL);
        if (count < 1 || count > 16384 || seed < 0 || seed > 0xFFFFFFFFLL)
        {
            reply.Fail("count is 1 to 16384, and seed 0 to 4294967295.");
            return;
        }
        if (debugSettings.testPattern)
        {
            reply.Fail("The test pattern is on (set_path_tracing_debug), and it has no samples to render.");
            return;
        }
        if (renderRequest.isPending)
        {
            reply.Fail("A render_frames is already running.");
            return;
        }
        renderRequest = RenderRequest();
        renderRequest.isPending = true;
        renderRequest.count = static_cast<unsigned int>(count);
        renderRequest.seed = static_cast<unsigned int>(seed);
        renderRequest.askedSeconds = NowSeconds();
        renderRequest.reply = reply;
        qualitySettings.seed = renderRequest.seed;
    });

#ifdef GHOST_DEBUG_HOOKS
    // A Debug build's checking levers, never a game's settings.
    CommandSpec setDebug;
    setDebug.name = "set_path_tracing_debug";
    setDebug.description = "Levers for checking the path tracer, in Debug builds (path-tracing.md M1b): "
                           "`testPattern` draws a path-traced scene as the tracer's test pattern instead; "
                           "`busyIterations` makes the test kernel and the tracer spin that many steps a pixel, "
                           "so a frame takes milliseconds, or so long the GPU stops it (which turns the tracer "
                           "off until the application restarts); `skipScheduledWait` leaves out the wait that orders Metal's writes "
                           "before GL reads them, which the stale-frame count in get_state's rayTracing.tracer "
                           "must then catch; `failOnce` has the next traced frame taken as one the GPU stopped, "
                           "once the GPU is done with it (which turns the tracer off until the application "
                           "restarts, as a real stop does); `testDepthMeters` is how far ahead of the camera the "
                           "test picture stands; `buildBudgetMs` is the GPU time of mesh structures a frame builds "
                           "(0 for the tracer's own 4 ms), which a small one makes a changed mesh wait, its last "
                           "structure standing in, and a new one leave the frame to raster (path-tracing.md M5). "
                           "`probe` has the next frame that traces (a converged still picture traces nothing: "
                           "raise samplesWhenStill, or move the view), after its own work, time rays of three kinds — a "
                           "primary ray a pixel, a shadow ray toward the sun from its hit, a bounce in a random "
                           "direction — at the traced size, and MPSSVGF with the temporal upscaler and MetalFX's "
                           "denoised upscaler from 1/2 and 1/3 of the target to it (photoreal.md M0); the frame "
                           "stalls while their upscalers are made, and get_state's "
                           "rayTracing.tracer.backend.probe has the times once the GPU is done (its `runs` counts "
                           "the probes finished). `screenDetail` false shows a real-time traced picture without "
                           "the screen's albedo putting back the texture the traced size cannot hold "
                           "(photoreal.md M4a), for comparing the two; `mirrorImages` false guides the denoiser by "
                           "a mirror or smooth glass itself rather than by what is seen in it, and `specularApart` "
                           "false denoises a sharp reflection with the rest (photoreal.md M4b); `radianceCache` "
                           "false leaves a real-time frame's paths without the radiance cache (photoreal.md M5a), and "
                           "`reservoirs` false lights its first points by one glow sample, not ReSTIR's, and "
                           "`reservoirReuse` false keeps ReSTIR's from last frame's reservoirs (M5b). "
                           "Answers with the levers as they now are.";
    setDebug.category = "editor";
    setDebug.inputSchema = {
        {"type", "object"},
        {"properties",
         {{"testPattern", Property("boolean", "Draw a path-traced scene as the test pattern (default false).")},
          {"busyIterations", Property("integer", "Steps of busy work per pixel, 0 to 10000000 (default 0).")},
          {"skipScheduledWait", Property("boolean", "Skip the scheduled wait before GL reads (default false).")},
          {"failOnce", Property("boolean", "Take the next traced frame as one the GPU stopped, once (default false).")},
          {"testDepthMeters", Property("number", "How far ahead the test picture stands, in metres (default 5).")},
          {"buildBudgetMs", Property("number", "GPU milliseconds of mesh structures a frame builds, 0 to 1000; 0 is "
                                               "the tracer's own (default 0).")},
          {"probe", Property("boolean", "Time rays and denoisers on the next traced frame, once (default false).")},
          {"screenDetail", Property("boolean", "Put the screen's texture back into a real-time traced picture "
                                               "(default true).")},
          {"mirrorImages", Property("boolean", "Guide the denoiser by what a mirror shows (default true).")},
          {"specularApart", Property("boolean", "Keep sharp reflections from the denoiser (default true).")},
          {"radianceCache", Property("boolean", "Use the radiance cache in real-time frames (default true).")},
          {"reservoirs", Property("boolean", "Light real-time first points by ReSTIR (default true).")},
          {"reservoirReuse", Property("boolean", "Let ReSTIR reuse last frame's reservoirs (default true).")},
          {"residencySet", Property("boolean", "Keep the tracer's meshes and images resident by a residency set "
                                               "rather than declaring them each frame (default true).")}}}};
    registry->Register(setDebug, [this](const nlohmann::json& args, CommandReply reply)
    {
        // Every value checked before any is set, so a refused call changes
        // nothing.
        if (args.contains("busyIterations"))
        {
            int iterations = args["busyIterations"].get<int>();
            if (iterations < 0 || iterations > 10000000)
            {
                reply.Fail("busyIterations is 0 to 10000000.");
                return;
            }
        }
        if (args.contains("testDepthMeters") && !(args["testDepthMeters"].get<float>() > 0.0f))
        {
            reply.Fail("testDepthMeters is a distance ahead of the camera, above 0.");
            return;
        }
        if (args.contains("buildBudgetMs") &&
            !(args["buildBudgetMs"].get<float>() >= 0.0f && args["buildBudgetMs"].get<float>() <= 1000.0f))
        {
            reply.Fail("buildBudgetMs is 0 to 1000; 0 is the tracer's own.");
            return;
        }
        if (args.contains("testPattern"))
        {
            debugSettings.testPattern = args["testPattern"].get<bool>();
        }
        if (args.contains("busyIterations"))
        {
            debugSettings.busyIterations = args["busyIterations"].get<int>();
        }
        if (args.contains("skipScheduledWait"))
        {
            debugSettings.skipScheduledWait = args["skipScheduledWait"].get<bool>();
        }
        if (args.contains("failOnce"))
        {
            debugSettings.failOnce = args["failOnce"].get<bool>();
        }
        if (args.contains("testDepthMeters"))
        {
            debugSettings.testDepthMeters = args["testDepthMeters"].get<float>();
        }
        if (args.contains("buildBudgetMs"))
        {
            debugSettings.buildBudgetMilliseconds = args["buildBudgetMs"].get<float>();
        }
        if (args.contains("probe"))
        {
            debugSettings.probe = args["probe"].get<bool>();
        }
        if (args.contains("screenDetail"))
        {
            debugSettings.screenDetail = args["screenDetail"].get<bool>();
        }
        if (args.contains("mirrorImages"))
        {
            debugSettings.mirrorImages = args["mirrorImages"].get<bool>();
        }
        if (args.contains("specularApart"))
        {
            debugSettings.specularApart = args["specularApart"].get<bool>();
        }
        if (args.contains("radianceCache"))
        {
            debugSettings.radianceCache = args["radianceCache"].get<bool>();
        }
        if (args.contains("reservoirs"))
        {
            debugSettings.reservoirs = args["reservoirs"].get<bool>();
        }
        if (args.contains("reservoirReuse"))
        {
            debugSettings.reservoirReuse = args["reservoirReuse"].get<bool>();
        }
        if (args.contains("residencySet"))
        {
            debugSettings.residencySet = args["residencySet"].get<bool>();
        }
        reply.Succeed("The tracer's checking levers are set.",
                      {{"testPattern", debugSettings.testPattern},
                       {"busyIterations", debugSettings.busyIterations},
                       {"skipScheduledWait", debugSettings.skipScheduledWait},
                       {"failOnce", debugSettings.failOnce},
                       {"testDepthMeters", debugSettings.testDepthMeters},
                       {"buildBudgetMs", debugSettings.buildBudgetMilliseconds},
                       {"probe", debugSettings.probe},
                       {"screenDetail", debugSettings.screenDetail},
                       {"mirrorImages", debugSettings.mirrorImages},
                       {"specularApart", debugSettings.specularApart},
                       {"radianceCache", debugSettings.radianceCache},
                       {"reservoirs", debugSettings.reservoirs},
                       {"reservoirReuse", debugSettings.reservoirReuse},
                       {"residencySet", debugSettings.residencySet}});
    });
#endif
}
