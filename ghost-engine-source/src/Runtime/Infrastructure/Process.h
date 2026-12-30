#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

// Starting another program, with no shell anywhere in between.
//
// Every argument is handed to the system's process API as it is given — an
// argv vector to posix_spawnp on macOS, and on Windows one command line built
// from that vector by the MSVCRT quoting rule for CreateProcessW — so nothing
// inside one — an API key, a request body, a command out of a project's
// manifest, a path to a compiler — can ever be read as shell syntax. This is
// what replaced popen() and curl, which ran "/bin/sh -c" over an interpolated
// API key. The editor starts three kinds of program, and all three come
// through here: curl for the AI, a project's own build command, and the
// compiler for behaviours.
//
// On Windows a program that is a script (.bat, .cmd, .ps1, .sh) is refused:
// those run through an interpreter that parses the line again, which is the
// shell this file exists to keep out. Naming cmd.exe itself is the author
// asking for a shell, and is passed on as asked (windows-port.md D5).
//
// The bodies are per platform (ProcessPosix.cpp, ProcessWin32.cpp); this
// header and Process.cpp, which splits the output into lines, are shared.
namespace Process
{
    struct Command
    {
        // argv, program first. The program is looked up on PATH unless it is
        // given as a path; on Windows a relative path is taken against
        // workingDirectory, and a name without an extension gets ".exe".
        std::vector<std::string> arguments;

        // Where it runs; empty for this process's own working directory.
        std::string workingDirectory;

        // Whether what it prints to stderr is read too, into the same stream as
        // stdout. Off for curl, whose stdout is a response body that one stray
        // line would stop parsing; stderr is then the editor's own.
        bool readsStandardError = true;

        // Variables set for the program on top of this process's environment,
        // name then value; an empty value removes the variable. Empty, the
        // program inherits the environment as it is.
        std::vector<std::pair<std::string, std::string>> environmentOverrides;

        // Told the program's process id once it has started, on the thread
        // that runs it, before its first line: what a caller that may have to
        // end it from elsewhere keeps (ExportRunner, drive-exports.md M2).
        std::function<void(long processId)> onStarted;

        // Told once the program has exited and before the system may give its
        // id to another, on the thread that runs it: from here on nothing may
        // be sent to that id. Never called for one that could not start.
        // RunStreaming alone calls it.
        std::function<void()> onExited;
    };

    // Runs the command to its end and hands back each line it prints as the
    // line arrives, without its line ending. The callback returns false to stop
    // it: the program — and on Windows every process it started — is ended
    // (SIGTERM; TerminateJobObject) and the rest of what it prints is read and
    // dropped. Returns the exit code, or -1 when it could not be started, was
    // stopped, or did not exit on its own (a signal, a crash).
    int RunStreaming(const Command& command, const std::function<bool(const std::string& line)>& onLine);

    // Runs the command to its end and hands back everything it printed, whole.
    // False only when it could not be started. outExitCode is -1 when it did
    // not exit on its own.
    bool RunCapture(const Command& command, std::string& outOutput, int& outExitCode);

    // Starts the command and leaves it to run on its own (editor-tabs.md D9):
    // nothing read from it (its output goes to the null device), never in a
    // job of this process's, so it outlives this process and this process's
    // death takes nothing of it, and not waited for. Answers its process id,
    // or 0 when it could not be started (LastStartFailure says why). On macOS
    // it starts a session of its own; whoever starts one there reaps it
    // (ReapFreeProcesses).
    long StartFree(const Command& command);
    // Collects the exit of every free process that has ended, so none is left
    // a zombie (macOS); nothing on Windows. Main thread, now and then.
    void ReapFreeProcesses();
    // Why the last command this thread ran could not be started — "build.sh
    // is a script", "cl.exe was not found on PATH" — or empty when it started.
    std::string LastStartFailure();
}
