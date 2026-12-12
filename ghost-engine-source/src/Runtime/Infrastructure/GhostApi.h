#pragma once

// What crosses the runtime's image boundary on Windows (windows-port.md D2).
//
// On macOS a dylib exports every symbol and dyld binds a module's references to
// the runtime the host already loaded, so none of this does anything there. A
// Windows DLL exports nothing unless told. The runtime is linked with
// WINDOWS_EXPORT_ALL_SYMBOLS, which exports every FUNCTION; what that cannot
// reach — a class whose vtable and inline members another image uses, data —
// is marked here.
//
//   GHOST_API            on a runtime class or function another image derives
//                        from or calls: dllexport while the runtime is built
//                        (GHOST_RUNTIME_EXPORTS), dllimport everywhere else.
//   GHOST_MODULE_EXPORT  on the extern "C" entry points a game module defines
//                        for GameLoader to find by name.
//
// This header is part of the SDK a module is compiled against, so it includes
// nothing, and never the Windows headers.

#if defined(_WIN32)
    #if defined(GHOST_RUNTIME_EXPORTS)
        #define GHOST_API __declspec(dllexport)
    #else
        #define GHOST_API __declspec(dllimport)
    #endif
    #define GHOST_MODULE_EXPORT __declspec(dllexport)
#else
    #define GHOST_API
    #define GHOST_MODULE_EXPORT __attribute__((visibility("default")))
#endif

#if defined(_MSC_VER)
    // C4251: a GHOST_API class holds a standard-library member (std::string,
    // std::unordered_map) that is not itself exported. Every image is built by
    // the same compiler with the same CRT (the toolchain stamp in GameModule.h
    // refuses any other), so the layouts agree. C4275: a GHOST_API class derives
    // from one that is not marked, for the same reason harmless.
    #pragma warning(disable: 4251 4275)
#endif
