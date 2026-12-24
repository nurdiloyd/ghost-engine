#pragma once

#include <memory>
#include <string>

class IGame;

// What runs a project.
//
// There are no kinds of project. A project is a directory whose manifest names
// the game module that runs it — a project the editor builds names its own,
// `game` (game.dylib on macOS, game.dll on Windows) — and this opens that module and
// runs what it makes. That is the whole rule, and it is why nothing here is a
// catalog: there is nothing to choose from, only a path to follow.
//
// Modules are opened once per path and kept for the life of the process. A
// game's objects, its GL resources and its vtables all live in the library that
// made them, and closing it while any of that is alive is a crash nobody can read.
//
// A module rebuilt at a path already opened is a new module all the same: the
// system would hand back the one it already has for that path, so the new file
// is copied under a name of its own in Constants::ModuleCacheDir() and that
// copy is opened beside the old one. What the copy's GhostModuleDirectory()
// answers is still the directory of the path it was asked for, so a game that
// finds its files beside its module finds them after a rebuild too.
//
// On Windows every module is opened from such a copy, the first time as well
// (windows-port.md D6): a DLL the process has mapped cannot be overwritten or
// deleted, and the asked-for file must stay free for a relink in place, the
// builder's cache and Home's delete. The copies are named after the process
// that made them, and each process deletes, before it makes its first, those
// whose process has ended. A player opens its own where it lies
// (OpenModulesInPlace).
class GameLoader
{
public:
    // The game the module at `modulePath` makes. Null when it could not be
    // opened, with the reason in the log. `moduleDirectory`, when given, is what
    // the module's GhostModuleDirectory() answers instead of the directory it
    // was loaded from: a module the editor built is kept in its cache, and the
    // directory its game belongs to is the project's.
    static std::unique_ptr<IGame> CreateGame(const std::string& modulePath, const std::string& moduleDirectory = "");

    // Whether a module can be opened at all — asked before a project is offered,
    // so a project whose game is missing says so instead of failing on the way in.
    static bool CanOpen(const std::string& modulePath);

    // From here on a module is opened from the file asked for and not from a
    // copy: a player's, whose module nobody rebuilds under it. Before the
    // first is opened.
    static void OpenModulesInPlace();

    // What the module at this path calls itself, for the log and for anywhere the
    // editor names the running game. Empty when it could not be opened.
    static std::string DisplayName(const std::string& modulePath);

    // Whether a module this process opened was loaded from a file inside
    // `directory`, which therefore must not be deleted: what the module cache's
    // pruning asks before it removes a directory.
    static bool IsOpen(const std::string& directory);

    // What the module of the module cache (<cache>/<hash>/<module>) this
    // process has in use leaves beside itself, followed by the process's id:
    // "loaded-<pid>". Another editor sharing the data folder spares that
    // directory while the process lives (editor-tabs.md M1;
    // ProjectBuilder::PruneCache). One a process: marking another takes the
    // process's mark off the one before, so a long session protects only the
    // module it has now. A module outside the cache (a player's, a
    // manifest's own build) is never marked.
    static constexpr const char* LoadedMarkPrefix = "loaded-";
    // Marks it so. The builder calls it the moment a module is placed or
    // found in the cache, before it is opened, and Open again when it opens
    // one; any thread.
    static void MarkInUse(const std::string& modulePath);
};
