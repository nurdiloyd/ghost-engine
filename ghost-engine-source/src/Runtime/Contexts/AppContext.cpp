#include "AppContext.h"
#include <iostream>
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/PlatformService.h"
#include "Contexts/Services/RayTracingService.h"
#include "Contexts/Services/ScreenRecorder.h"
#include "Contexts/Services/TimeService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Audio/AudioService.h"
#include "Infrastructure/Voice/VoiceService.h"

AppContext::AppContext()
{
    // The log goes first, so what the window says as it comes up — the GL
    // version, a refusal — reaches engine_execution.log rather than a console
    // a GUI application does not have; it needs nothing bound before it, and
    // being first it is shut down last. Then the window: everything after it
    // either draws into it or reads from it. The services the running
    // application adds are appended to these.
    contextLocator.AddService<LogService>();
    contextLocator.AddService<WindowService>();
    contextLocator.AddService<TimeService>();
    contextLocator.AddService<PlatformService>();
    contextLocator.AddService<AudioService>();
    // What the application can be asked to do, by a key or an agent. Before
    // the agent server, which runs them, and empty until whoever is running
    // registers its own (editor-commands.md).
    contextLocator.AddService<CommandRegistry>();
    // The players' voices: after the registry, which its commands go into, and
    // so shut down before the mixer that plays them.
    contextLocator.AddService<VoiceService>();
    // The GPU's ray tracing, for a scene that asks to be path traced: here
    // rather than in a game, so the device outlives every reload. After the
    // registry, which its state section goes into.
    contextLocator.AddService<RayTracingService>();
    // Screen recording (screen-recording.md): after the registry, which its
    // commands go into, and before the agent server, which takes its frames
    // where it takes a screenshot's.
    contextLocator.AddService<ScreenRecorder>();
    // Last of the runtime's own: it answers questions about a running
    // application, so everything it can be asked about exists first.
    contextLocator.AddService<AgentServer>();
}

void AppContext::Activate() {
    std::cout << "[AppContext] Initializing local services..." << std::endl;
    contextLocator.BindAll();
}

void AppContext::Update() {
    contextLocator.UpdateAll();
}

void AppContext::Deactivate() {
    contextLocator.ShutdownAll();
    std::cout << "[AppContext] Shutting down." << std::endl;
}
