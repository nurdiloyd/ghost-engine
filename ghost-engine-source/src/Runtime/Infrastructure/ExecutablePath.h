#pragma once

#include "Infrastructure/GhostApi.h"

#include <filesystem>
#include <string>

// What the running process knows about itself, asked of the system the one way
// each platform has (windows-port.md D11). Constants, PlatformService and
// GameLoader all read these here rather than each asking the system its own way.
// The system headers stay in ExecutablePath.cpp: this header is part of the SDK
// a module is compiled against.

// The running executable's own path: _NSGetExecutablePath on macOS,
// GetModuleFileNameW on Windows. Empty when the system does not say.
GHOST_API std::filesystem::path ExecutablePath();

// This process's id, as the system numbers it.
GHOST_API long ProcessId();

// Whether a process with this id is running. One that exists but is not ours
// to inspect counts as running: what this guards is deleting a file a live
// process may hold.
GHOST_API bool IsProcessAlive(long processId);

// Asks a process to end the way the system asks a program to quit: SIGTERM on
// macOS, which a player takes as its Quit (drive-exports.md M2). Windows has no
// such signal for a program with a window: false there, and the caller asks
// another way. False too when there is no such process.
GHOST_API bool AskProcessToEnd(long processId);

// Ends a process at once, with no say of its own: SIGKILL, TerminateProcess.
// For one that did not end when asked.
GHOST_API bool ForceProcessToEnd(long processId);

// Windows only: the user's local application data folder (%LOCALAPPDATA%),
// where everything but the development build keeps its data. Empty elsewhere,
// and when the system does not say.
GHOST_API std::filesystem::path LocalApplicationDataDirectory();

// The folder a shipped game keeps what it writes in, named for its title
// (sands-engine.md E7, E7a; Constants::UseGameDataFolder), empty in the editor.
// One for the whole process, kept in the runtime: a static inside an inline
// function in a header is one per image on Windows, so the name the player's
// executable gave was not the one its runtime's log asked for.
GHOST_API std::string& ProcessDataFolderName();

// Whether this runtime is a development one, with the agent server
// (GHOST_AGENT_SERVER): the Debug editor's, and the one a dev export whose
// project asks for the agent server carries (drive-exports.md M3,
// ExportSettings). A shipping runtime is not. Asked of the runtime rather than
// of a header, since a player is one executable that an export hands either
// runtime.
GHOST_API bool IsDevelopmentRuntime();
