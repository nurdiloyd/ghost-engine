#pragma once

#include "Contexts/Game/IGame.h"
#include "Infrastructure/GhostApi.h"

#include <string>

// The contract between the engine and a game built against it.
//
// A game project builds a dynamic library that defines these functions and names
// it in its project.json; the editor opens that path, checks the module was built
// against this version of the engine, and runs what it makes. Nothing in the
// engine names a game, and nothing sorts projects into kinds of game.
//
// A game writes one line to satisfy all of this:
//
//     GHOST_GAME_MODULE(CitiesGame, "Cities")
//
// The functions are `extern "C"` because a name is all a module loader has to go
// on, and C++ mangling is not a name anyone can look up. What crosses the
// boundary either way is still C++ — an IGame with its vtable — which is why the
// two sides must be built by the same compiler against the same headers, and why
// the ABI version below exists to say so when they are not.
//
// They carry GHOST_MODULE_EXPORT on the declarations here and on the
// definitions the macros below write: a DLL exports only what it is told to,
// and MSVC refuses dllexport added on a later declaration only.
#define GHOST_MODULE_ABI_VERSION 220

// What a module was compiled with, on Windows: the compiler family, the
// standard library's version, the C runtime (MD, MDd, MT or MTd), the
// iterator-debug level and the architecture. A module and the runtime that
// loads it must agree on all of them, because strings, vectors and heap blocks
// cross between them, and the loader refuses a module whose stamp differs
// rather than let it crash at the first free. The loader itself cannot tell: a
// module built with another C runtime loads that runtime beside the editor's
// without a word. Empty elsewhere, where one toolchain builds every image.
//
// Formed here, below <string>: _MSVC_STL_VERSION and _ITERATOR_DEBUG_LEVEL are
// defined by the standard library's own headers, not by the compiler.
#if defined(_WIN32)
    #if !defined(_MSVC_STL_VERSION) || !defined(_ITERATOR_DEBUG_LEVEL)
        #error "GameModule.h: a Windows module is built with the MSVC standard library (cl.exe or clang-cl)"
    #endif
    #define GHOST_MODULE_STRINGIZE_VALUE(value) #value
    #define GHOST_MODULE_STRINGIZE(value) GHOST_MODULE_STRINGIZE_VALUE(value)
    #if defined(_DLL) && defined(_DEBUG)
        #define GHOST_MODULE_CRT "MDd"
    #elif defined(_DLL)
        #define GHOST_MODULE_CRT "MD"
    #elif defined(_DEBUG)
        #define GHOST_MODULE_CRT "MTd"
    #else
        #define GHOST_MODULE_CRT "MT"
    #endif
    #if defined(_M_X64)
        #define GHOST_MODULE_ARCHITECTURE "x64"
    #elif defined(_M_ARM64)
        #define GHOST_MODULE_ARCHITECTURE "arm64"
    #else
        #error "GameModule.h: a Windows module is built for x64 or arm64"
    #endif
    #define GHOST_MODULE_TOOLCHAIN \
        "msvc-stl" GHOST_MODULE_STRINGIZE(_MSVC_STL_VERSION) "-" GHOST_MODULE_CRT \
        "-idl" GHOST_MODULE_STRINGIZE(_ITERATOR_DEBUG_LEVEL) "-" GHOST_MODULE_ARCHITECTURE
#else
    #define GHOST_MODULE_TOOLCHAIN ""
#endif

extern "C"
{
    // GHOST_MODULE_ABI_VERSION as it was when the module was compiled. A module
    // that disagrees with the engine loading it is refused rather than run.
    GHOST_MODULE_EXPORT int GhostModuleAbiVersion();

    // What this game is called, wherever the editor names the running one.
    GHOST_MODULE_EXPORT const char* GhostModuleDisplayName();

    // A fresh game. Ownership passes to the caller, which is GameHost.
    GHOST_MODULE_EXPORT IGame* GhostCreateGame();

    // Where this module was loaded from. A game's own files — its assets, its
    // data tables — sit beside it there, which is not where its projects are:
    // IGame::Load is handed a project directory, and the same game opens many.
    GHOST_MODULE_EXPORT const char* GhostModuleDirectory();

    // GHOST_MODULE_TOOLCHAIN as it was when the module was compiled; "" off
    // Windows. Compared by the loader before GhostCreateGame is called.
    GHOST_MODULE_EXPORT const char* GhostModuleToolchain();
}

// Answers GhostModuleDirectory, from any address inside the module. Implemented
// by the runtime because asking the loader where an address came from is the
// runtime's kind of question; the macro below is what calls it.
GHOST_API std::string GhostResolveModuleDirectory(const void* addressInModule);

// Defines all of them, with the game made by `makeGame`, a function of the
// module's own returning a new IGame.
#define GHOST_GAME_MODULE_MADE_BY(makeGame, displayNameText) \
    extern "C" GHOST_MODULE_EXPORT int GhostModuleAbiVersion() { return GHOST_MODULE_ABI_VERSION; } \
    extern "C" GHOST_MODULE_EXPORT const char* GhostModuleDisplayName() { return displayNameText; } \
    extern "C" GHOST_MODULE_EXPORT IGame* GhostCreateGame() { return makeGame(); } \
    extern "C" GHOST_MODULE_EXPORT const char* GhostModuleToolchain() { return GHOST_MODULE_TOOLCHAIN; } \
    extern "C" GHOST_MODULE_EXPORT const char* GhostModuleDirectory() \
    { \
        static const std::string directory = GhostResolveModuleDirectory((const void*)&GhostCreateGame); \
        return directory.c_str(); \
    }

// Defines all of them for a game whose IGame is default-constructible.
#define GHOST_GAME_MODULE(GameType, displayNameText) \
    namespace \
    { \
        IGame* GhostMakeGame() \
        { \
            return new GameType(); \
        } \
    } \
    GHOST_GAME_MODULE_MADE_BY(GhostMakeGame, displayNameText)
