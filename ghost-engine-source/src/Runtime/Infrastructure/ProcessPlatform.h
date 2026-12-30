#pragma once

#include "Infrastructure/Process.h"

#include <cstddef>
#include <functional>
#include <string>

// What Process.cpp asks of the platform: start a program with its output on a
// pipe, read that pipe to its end, end the program, and wait for it. One
// definition per platform, ProcessPosix.cpp or ProcessWin32.cpp, picked by the
// engine's CMakeLists (windows-port.md D5 and D11). Not for use anywhere else.
namespace ProcessPlatform
{
    // A started program, as the platform tracks it.
    struct Running;

    // Null when the program could not be started, with the reason.
    Running* Start(const Process::Command& command, std::string& outFailure);

    // Every byte the program prints on the pipe, in chunks, until it closes.
    void ReadToEnd(Running& running, const std::function<void(const char* bytes, size_t count)>& onBytes);

    // Ends the program, and on Windows every process it started.
    void Stop(Running& running);

    // Waits for the program to exit and keeps what tracks it, its id with it:
    // the system gives that id to no other program until Finish.
    void WaitForExit(Running& running);

    // Waits for the program to exit and frees what tracked it. The exit code,
    // or -1 when it did not exit on its own.
    int Finish(Running* running);

    long StartFree(const Process::Command& command, std::string& outFailure);
    void ReapFreeProcesses();
}
