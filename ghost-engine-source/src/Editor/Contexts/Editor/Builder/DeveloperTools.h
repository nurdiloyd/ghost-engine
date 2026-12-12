#pragma once

#include <string>
#include <vector>

// The compiler and SDK the editor builds a project's module with
// (ProjectBuilder).
//
// Found by asking the system, never by assuming a path, and never in a way
// that opens Apple's "install the developer tools" dialog on a machine that
// has none: the editor says what is missing instead. Finding them takes a
// noticeable fraction of a second, so it is done once, on a worker thread.
//
// On macOS that is clang++ and the macOS SDK through xcode-select, xcrun and
// xcodebuild. On Windows it is MSVC from the Visual Studio Build Tools
// (windows-port.md D1): the installation vswhere names (or
// GHOST_VC_INSTALL_DIR), the cl.exe of the toolset it defaults to, for this
// process's own architecture, and the Windows SDK — every include and library
// directory spelled out, because the editor never runs vcvarsall.
struct DeveloperTools
{
    bool isAvailable = false;
    // An absolute compiler: clang++, or cl.exe.
    std::string compilerPath;
    // macOS: the SDK clang is handed with -isysroot.
    std::string sdkPath;
    // What the compiler says about itself — the first line of `clang++
    // --version`, or what a bare cl.exe prints — part of every build's hash, so
    // a compiler upgrade rebuilds what the old one built. Never parsed.
    std::string compilerVersion;
    // Windows: the directory cl.exe is in, which is the PATH its link.exe and
    // mspdbsrv.exe are found on; the toolset's and the SDK's include and
    // library directories; and the toolset, SDK and architecture in one line,
    // for the hash. A Windows build made on a Mac (FindWindowsCross) has the
    // SDK's directories here too.
    std::string binDirectory;
    std::vector<std::string> includeDirectories;
    std::vector<std::string> libraryDirectories;
    std::string toolchainIdentity;
    // A Windows build made on a Mac: lld-link, which links what clang-cl
    // compiled.
    std::string linkerPath;
    // What is missing, and what to install, when it is not available. Read
    // after "The game needs a compiler to build, and ".
    std::string problem;

    // Looks for them. Blocks for as long as the system's tools take; call it
    // off the main thread.
    static DeveloperTools Find();

    // On a Mac, what builds a module for 64-bit Windows instead
    // (sands-engine.md E11a): clang-cl and lld-link (GHOST_LLVM_DIR and
    // GHOST_LLD_DIR, else Homebrew's llvm and lld), and Microsoft's C runtime
    // and Windows SDK as windows-sdk.sh lays them out with xwin
    // (GHOST_WINDOWS_SDK_DIR, else WindowsSdkDirectory()). Never available on
    // Windows, which builds its own with Find. Blocks while clang-cl says its
    // version.
    static DeveloperTools FindWindowsCross();
    // FindWindowsCross without running anything: where the tools and the SDK
    // are, or the `problem` of what is missing, for a question asked on the
    // main thread (the Export popup's Windows choice). Never isAvailable: only
    // FindWindowsCross knows that clang-cl runs.
    static DeveloperTools LocateWindowsCross();

    // Where windows-sdk.sh puts Microsoft's C runtime and Windows SDK when
    // GHOST_WINDOWS_SDK_DIR names nowhere else: one folder for the machine,
    // shared by every checkout and by a released editor.
    static std::string WindowsSdkDirectory();

    // The oldest macOS an exported player says it runs on (export.sh). Code the
    // editor builds is shipped inside one, so it must not ask for newer.
    static const std::string& DeploymentTarget();

    // The architecture of this process, which is the one the code it loads
    // has to be built for.
    static const std::string& Architecture();
};
