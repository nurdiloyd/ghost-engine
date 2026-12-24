#include "ApplicationContextController.h"
#include "Contexts/Editor/Builder/ExportRunner.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Services/AgentServer.h"
#include "Infrastructure/BootTrace.h"
#include "Infrastructure/CpuCheck.h"

#include <csignal>

#ifdef _WIN32
// A laptop with two graphics cards starts a program on the weak one unless it
// says otherwise, and these two words, read from the executable itself by
// NVIDIA's driver and by AMD's, are how it does: the editor's as a shipped
// player's (ModulePlayerGame.cpp). Every tab is this executable too.
extern "C"
{
    __declspec(dllexport) unsigned long NvOptimusEnablement = 1;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace
{
    // SIGTERM — run-debug.sh's pkill, the system's logout — still ends the
    // editor at once, as it always has. First it takes along what would
    // outlive it: the player of a run_export, asked to quit, and its own
    // endpoint file (drive-exports.md M2). Async-signal-safe calls only.
    void EndOnTerminate(int signalNumber)
    {
        ExportRunner::EndRunFromSignalHandler();
        AgentServer::RemoveEndpointFileFromSignalHandler();
        std::signal(signalNumber, SIG_DFL);
        std::raise(signalNumber);
    }
}

int main()
{
    BootTrace::NoteMain();
    // Before anything of the runtime's runs (jolt-physics.md D3).
    if (!CpuCheck::AllowsStart(L"Ghost Engine"))
    {
        return 1;
    }

    std::signal(SIGTERM, EndOnTerminate);

    // A second launch on a data folder whose window is open becomes a new tab
    // of that window, and this process ends (editor-tabs.md D9). A tab another
    // tab started opens hidden, until it is shown.
    if (TabService::HandOffToRunningGroup())
    {
        return 0;
    }
    TabService::PrepareWindow();

    ApplicationContextController applicationContextController;
    applicationContextController.Run();
    
    return 0;
}
