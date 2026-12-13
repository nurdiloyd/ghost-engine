#pragma once
#include "Contexts/IAppContextUnit.h"
#include "Contexts/Services/CommandRegistry.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <string>

// The GPU's ray tracing, for a scene that asks to be path traced
// (`"environment": {"lighting": "pathTraced"}`, path-tracing.md). Metal on
// macOS; on Windows nothing yet, so a path-traced scene is drawn by the raster
// renderer there (D2).
//
// An application service, not a game's: it lives as long as the process, so
// what is slow to make and the same for every game — the device, its queue and
// the kernels, compiled once when the service binds — survives the reload
// after every rebuild, and so do the settings an agent or the editor gives the
// tracer: whether it is on, the Scene view's preview (D6), the test levers. A
// game's own half (its surfaces, its composite) is the PathTracer its renderer
// owns, which dies with the game and tells this service it is there, so
// `/state` can report what it drew.
//
// The platform's half — RayTracingServiceMacOS.mm, or RayTracingServiceNone.cpp
// where there is no tracer — opens the device, compiles the kernels and says
// what it can do; this file is the rest. Its `/state` section is `rayTracing`.
//
// MAIN THREAD ONLY, like the GL context: Metal objects are made and used on
// the main thread. The kernels are compiled on Metal's own queue, and what
// that makes is published to the main thread through an atomic.
class RayTracingService : public IAppContextUnit
{
public:
    // What the GPU offers, as the device reported it when the service bound.
    struct Capabilities
    {
        // Whether a path-traced scene is drawn by the tracer. False when there
        // is no tracer in this build, the GPU is not Apple silicon (an Intel
        // Mac may say it can trace, on a GPU nothing here was measured on), the
        // device cannot trace rays, or GHOST_RAY_TRACING=off is in the
        // environment; `reason` says which.
        bool available = false;
        std::string reason;

        // "metal", or "none" where there is no tracer.
        std::string backend = "none";
        // The device's own name, "Apple M2 Pro".
        std::string device;
        // The newest Apple GPU family the device is in, "apple8"; empty when it
        // is in none.
        std::string gpuFamily;

        bool supportsRayTracing = false;
        bool supportsRayTracingFromRender = false;
        // Ray-tracing hardware, as the family implies it (no Metal call says
        // so): Apple9 and later (M3, A17 Pro). Below that the same Metal
        // intersector runs on the shader cores.
        bool hardwareRayTracing = false;

        // The denoiser and upscalers the real-time tracer can use (M4).
        bool svgf = false;
        bool temporalScaler = false;
        // Reported, not relied on: Apple's tables list denoised upscaling from
        // Apple9, while the device may still say it supports it.
        bool denoisedScaler = false;
    };

    // Where the kernels are: not to be had (no tracer), being compiled, ready
    // to dispatch, or refused by the compiler (the log has why).
    enum class KernelState
    {
        Unavailable,
        Compiling,
        Ready,
        Failed
    };

    // Levers for checking the tracer, not for drawing with it
    // (path-tracing.md M1b, M3): a busy loop that makes the test kernel and the
    // tracer take longer (the tracer's frame then dispatched whole, in one
    // command buffer, so it can be made long enough for the GPU to stop it),
    // and leaving out the wait that orders Metal's writes before GL's reads
    // (and sending GL's reads at once) — what the stale-frame count must
    // catch.
    struct DebugSettings
    {
        // Whether a path-traced scene shows the test pattern instead of the
        // tracer's picture.
        bool testPattern = false;
        int busyIterations = 0;
        bool skipScheduledWait = false;
        // Whether the next traced frame is taken as one the GPU stopped, once
        // the GPU is done with it, for checking what a stopped frame does: a
        // real stop does not come on demand (this GPU drops a write or a read
        // through nothing without a fault, and lets a 10 s dispatch finish
        // more often than not). Taken by the tracer that traces it
        // (TakeFailureInjection), so it happens once.
        bool failOnce = false;
        // Whether the next traced frame, after its own work, measures what
        // rays and denoisers cost this GPU (photoreal.md M0), which get_state
        // then gives as rayTracing.tracer.backend.probe. Taken by the tracer
        // that traces it (TakeProbeRequest), so it runs once.
        bool probe = false;
        // How far ahead of the camera the test picture stands, in metres: what
        // the depth it writes means, so a sprite nearer than this is drawn
        // over it and one farther is hidden behind it.
        float testDepthMeters = 5.0f;
        // The GPU milliseconds of mesh structures a frame builds, in place of
        // the tracer's own (0): a small one has a road's new structure wait,
        // its old one standing in, and a city load be raster for longer.
        float buildBudgetMilliseconds = 0.0f;
        // Whether a real-time traced picture has the screen's texture put
        // back (photoreal.md M4a); off, it is the traced size's alone, as it
        // was before, for comparing the two.
        bool screenDetail = true;
        // Whether a mirror-like surface guides the denoiser by its mirror
        // image, and whether a sharp reflection is kept apart from the
        // denoiser (photoreal.md M4b); off, as before, for comparing.
        bool mirrorImages = true;
        bool specularApart = true;
        // Whether a real-time frame's paths read and fill the radiance cache
        // (photoreal.md M5a); off, as before, for comparing.
        bool radianceCache = true;
        // Whether a real-time frame's first points take the glows' light from
        // reservoirs (photoreal.md M5b).
        bool reservoirs = true;
        // Whether they take in last frame's (M5b).
        bool reservoirReuse = true;
        // Whether the tracer's meshes and images are made resident by its
        // residency set (photoreal.md M7a) rather than declared each frame.
        bool residencySet = true;
    };

    // How the tracer samples a scene (set_path_tracing_quality, D7): the pins
    // on what the frame budget otherwise chooses for a moving picture — how
    // many times a path bounces (1 to 3; 0, the parity mode, lights a hit as
    // raster does; -1 when the budget chooses, and a still picture then takes
    // 2), the traced size's scale against the target (0 when the budget
    // chooses), and the budget itself in milliseconds of the whole frame,
    // the tracer's work and the rest of the frame's (0 for 85 % of
    // TargetPeriodMilliseconds); how many samples a still picture
    // gathers before the tracer stops; and the seed its random numbers start
    // from.
    struct QualitySettings
    {
        int bounces = -1;
        float resolutionScale = 0.0f;
        float budgetMs = 0.0f;
        unsigned int samplesWhenStill = 256;
        unsigned int seed = 0;
    };

    // The platform's device, defined in its half (RayTracingServiceMetal.h on
    // macOS). Opaque here; the Metal halves of the tracer reach into it.
    struct Device;

    RayTracingService();
    ~RayTracingService() override;

    void Bind() override;
    void Update() override;
    void Shutdown() override;

    const Capabilities& GetCapabilities() const { return capabilities; }
    KernelState GetKernelState() const;

    // Whether a path-traced scene is traced this frame: the kernels are
    // ready and nothing has turned the tracer off.
    bool CanTrace() const;
    // The tracer off until the process ends, because the GPU stopped one of
    // its frames (`why`, a clause): macOS takes the GPU from a process whose
    // work it keeps stopping, and the editor draws with that GPU too. Logged
    // once, and `/state`'s rayTracing.reason says why.
    void TurnOffForSession(const std::string& why);
    // Why a path-traced scene is drawn raster, as a clause ("the kernels are
    // still compiling", or why the tracer turned itself off), for a command's
    // answer; "nothing stops it" when it is not.
    std::string WhyNotTraced() const;
    // Null where there is no device.
    Device* GetDevice() const { return device.get(); }

    // The time a traced frame may take, the whole frame's and not only the
    // tracer's (D7, decided again 2026-10-22): the pinned budget, or 85 % of
    // the target period.
    double FrameBudgetMilliseconds() const;
    // The period frames are aimed at: the refresh period of the display the
    // window is on, as GLFW reports it, but never shorter than 60 Hz's.
    double TargetPeriodMilliseconds() const;
    bool IsBudgetPinned() const { return qualitySettings.budgetMs > 0.0f; }
    double RefreshPeriodMilliseconds() const { return refreshPeriodMilliseconds; }

    // set_path_tracing_quality's "enabled": off, a path-traced scene is drawn
    // raster on a machine that could trace it.
    bool IsEnabled() const { return isEnabled; }
    void SetEnabled(bool enabled) { isEnabled = enabled; }

    // Whether a render_frames still is being rendered: its picture must be
    // whole, so a texture it asks for is loaded before it is drawn
    // (AssetService::TextureForName).
    bool IsRenderingStill() const { return renderRequest.isPending; }

    const DebugSettings& GetDebugSettings() const { return debugSettings; }
    // Whether the next traced frame is to be taken as stopped
    // (DebugSettings::failOnce); asking clears it.
    bool TakeFailureInjection();
    // Whether the next traced frame runs the probe (DebugSettings::probe);
    // asking clears it.
    bool TakeProbeRequest();
    const QualitySettings& GetQualitySettings() const { return qualitySettings; }

    // render_frames: a request for a picture of exactly `count` samples from
    // `seed`, which a game's tracer (`owner`) takes when it next draws a
    // path-traced scene, starting the picture again, and answers once those
    // samples are composited. Take is false when there is none to take. The
    // tracer says when it adds a sample, and fails the request when it cannot
    // be served; a request nobody takes, or whose tracer adds nothing, for a
    // few seconds is refused (Update), and one whose tracer goes before it is
    // answered is handed to the next (ClearTracerReport).
    bool TakeRenderRequest(const void* owner, unsigned int& outCount, unsigned int& outSeed);
    bool IsServingRenderRequest(const void* owner) const;
    void NoteRenderProgress(const void* owner);
    void AnswerRenderRequest(const void* owner, const nlohmann::json& data);
    void FailRenderRequest(const void* owner, const std::string& why);

    // The game's tracer says it is there, with what to report of it in
    // `/state`, and that it has gone. `owner` is the tracer: a reload makes the
    // new game's before the old game's goes, and the old one's going must not
    // take the new one's report with it.
    void SetTracerReport(const void* owner, std::function<nlohmann::json()> report);
    void ClearTracerReport(const void* owner);

private:
    struct DeviceDeleter
    {
        void operator()(Device* device) const;
    };

    // The platform's half. OpenDevice opens the device and fills in what it can
    // do (null, with `reason` set, when there is none); StartCompile hands the
    // kernels' source to the compiler, which answers on its own queue;
    // ReadKernelState asks where that is, setting `outError` on a refusal;
    // WaitForCompile blocks until the compiler has answered, for Shutdown.
    static std::unique_ptr<Device, DeviceDeleter> OpenDevice(Capabilities& capabilities);
    static void StartCompile(Device& device);
    static KernelState ReadKernelState(const Device& device, std::string& outError);
    static void WaitForCompile(Device& device);

    void RegisterCommands();

    std::unique_ptr<Device, DeviceDeleter> device;
    Capabilities capabilities;
    // What the last Update saw, so a change is logged once.
    KernelState reportedKernelState = KernelState::Unavailable;
    double compileStartSeconds = 0.0;
    double compileMilliseconds = 0.0;

    bool isEnabled = true;
    // Set once, by TurnOffForSession.
    std::string turnedOffReason;
    // The display's refresh period, read again every few seconds (a window
    // moves to another display), and when it was last read.
    double refreshPeriodMilliseconds = 1000.0 / 60.0;
    double refreshReadSeconds = 0.0;
    void ReadRefreshPeriod();
    DebugSettings debugSettings;
    QualitySettings qualitySettings;

    struct RenderRequest
    {
        bool isPending = false;
        const void* owner = nullptr;
        unsigned int count = 0;
        unsigned int seed = 0;
        double askedSeconds = 0.0;
        double lastProgressSeconds = 0.0;
        CommandReply reply;
    };
    RenderRequest renderRequest;
    const void* tracerReportOwner = nullptr;
    std::function<nlohmann::json()> tracerReport;
};
