#include "Contexts/Editor/Builder/DeveloperTools.h"

#include "Infrastructure/Process.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace
{
    std::string Trimmed(const std::string& text)
    {
        size_t first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
        {
            return "";
        }
        size_t last = text.find_last_not_of(" \t\r\n");
        return text.substr(first, last - first + 1);
    }

    std::string FirstLine(const std::string& text)
    {
        return Trimmed(text.substr(0, text.find('\n')));
    }
}

#ifdef _WIN32
namespace
{
    // What every Windows problem begins with, read after "The game needs a
    // compiler to build, and ".
    const char* kInstallBuildTools =
        "this PC has none: install the Build Tools for Visual Studio 2022 with the C++ workload, the "
        "Windows 11 SDK and the C++ CMake tools (BUILD.md, \"Windows\"), then restart Ghost Engine";

    std::string Utf8FromWide(const std::wstring& wide)
    {
        if (wide.empty())
        {
            return std::string();
        }
        int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                         nullptr, nullptr);
        std::string text(static_cast<size_t>(length), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), length, nullptr,
                            nullptr);
        return text;
    }

    // A string value under HKEY_LOCAL_MACHINE, in the 32-bit view the SDK
    // installer writes to, then the 64-bit one; empty when neither has it.
    std::string ReadMachineString(const wchar_t* subKey, const wchar_t* name)
    {
        for (DWORD view : {static_cast<DWORD>(RRF_SUBKEY_WOW6432KEY), static_cast<DWORD>(RRF_SUBKEY_WOW6464KEY)})
        {
            wchar_t value[1024];
            DWORD size = sizeof(value);
            if (RegGetValueW(HKEY_LOCAL_MACHINE, subKey, name, RRF_RT_REG_SZ | view, nullptr, value, &size) ==
                ERROR_SUCCESS)
            {
                return Utf8FromWide(value);
            }
        }
        return "";
    }

    // The newest SDK version under a Windows Kits root that has all four files
    // a build needs, or empty. A root is trusted only so: this machine's
    // KitsRoot10 once named an empty directory.
    std::string ValidatedSdkVersion(const fs::path& root, const std::string& architecture)
    {
        std::error_code error;
        std::vector<std::string> versions;
        for (const fs::directory_entry& entry : fs::directory_iterator(root / "Include", error))
        {
            std::string name = entry.path().filename().string();
            if (entry.is_directory(error) && !name.empty() && std::isdigit(static_cast<unsigned char>(name[0])))
            {
                versions.push_back(name);
            }
        }
        auto numbers = [](const std::string& version)
        {
            std::vector<int> parts;
            std::stringstream stream(version);
            for (std::string part; std::getline(stream, part, '.');)
            {
                parts.push_back(std::atoi(part.c_str()));
            }
            return parts;
        };
        std::sort(versions.begin(), versions.end(),
                  [&numbers](const std::string& first, const std::string& second)
                  {
                      return numbers(first) > numbers(second);
                  });
        for (const std::string& version : versions)
        {
            bool complete = fs::is_regular_file(root / "Include" / version / "um" / "windows.h", error) &&
                            fs::is_regular_file(root / "Include" / version / "ucrt" / "stdio.h", error) &&
                            fs::is_regular_file(root / "Lib" / version / "um" / architecture / "kernel32.lib", error) &&
                            fs::is_regular_file(root / "Lib" / version / "ucrt" / architecture / "ucrt.lib", error);
            if (complete)
            {
                return version;
            }
        }
        return "";
    }

    DeveloperTools FindWindows()
    {
        DeveloperTools found;
        std::error_code error;
        const std::string& architecture = DeveloperTools::Architecture();

        // The installation: the developer's override, or what vswhere names.
        std::string installation;
        if (const char* overrideDirectory = std::getenv("GHOST_VC_INSTALL_DIR"))
        {
            installation = overrideDirectory;
        }
        else
        {
            const char* programFiles = std::getenv("ProgramFiles(x86)");
            fs::path vswhere = fs::path(programFiles != nullptr ? programFiles : "C:\\Program Files (x86)") /
                               "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
            if (!fs::is_regular_file(vswhere, error))
            {
                found.problem = std::string(kInstallBuildTools) + " (there is no " + vswhere.string() + ").";
                return found;
            }
            std::string output;
            int exitCode = 0;
            Process::RunCapture({{vswhere.string(), "-latest", "-products", "*", "-requires",
                                  "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property",
                                  "installationPath", "-utf8"},
                                 "", false},
                                output, exitCode);
            installation = FirstLine(output);
            if (installation.empty())
            {
                found.problem = std::string(kInstallBuildTools) +
                                " (Visual Studio is there, but no installation has the C++ toolset).";
                return found;
            }
        }

        // The toolset it defaults to, and its compiler for this process's own
        // architecture: the cross-compiling directories lack the PDB writer.
        std::ifstream versionFile(fs::path(installation) / "VC" / "Auxiliary" / "Build" /
                                  "Microsoft.VCToolsVersion.default.txt");
        std::string toolsetVersion;
        std::getline(versionFile, toolsetVersion);
        toolsetVersion = Trimmed(toolsetVersion);
        fs::path toolset = fs::path(installation) / "VC" / "Tools" / "MSVC" / toolsetVersion;
        fs::path binDirectory = toolset / "bin" / ("Host" + architecture) / architecture;
        for (const char* neighbour : {"cl.exe", "c1xx.dll", "c2.dll", "mspdbcore.dll", "link.exe"})
        {
            if (toolsetVersion.empty() || !fs::is_regular_file(binDirectory / neighbour, error))
            {
                found.problem = std::string(kInstallBuildTools) + " (" + installation + " has no complete " +
                                architecture + " C++ toolset: " + (binDirectory / neighbour).string() +
                                " is missing).";
                return found;
            }
        }

        // The Windows SDK: its own record of where it is first, then the
        // Windows Kits root; whichever holds a whole version.
        std::string sdkRoot;
        std::string sdkVersion;
        for (const std::string& candidate :
             {ReadMachineString(L"SOFTWARE\\Microsoft\\Microsoft SDKs\\Windows\\v10.0", L"InstallationFolder"),
              ReadMachineString(L"SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots", L"KitsRoot10")})
        {
            if (candidate.empty())
            {
                continue;
            }
            sdkVersion = ValidatedSdkVersion(candidate, architecture);
            if (!sdkVersion.empty())
            {
                sdkRoot = candidate;
                break;
            }
        }
        if (sdkRoot.empty())
        {
            found.problem = std::string(kInstallBuildTools) + " (no Windows SDK with windows.h, stdio.h, "
                            "kernel32.lib and ucrt.lib was found).";
            return found;
        }

        fs::path sdk(sdkRoot);
        found.includeDirectories = {(toolset / "include").string(),
                                    (sdk / "Include" / sdkVersion / "ucrt").string(),
                                    (sdk / "Include" / sdkVersion / "shared").string(),
                                    (sdk / "Include" / sdkVersion / "um").string(),
                                    (sdk / "Include" / sdkVersion / "winrt").string()};
        found.libraryDirectories = {(toolset / "lib" / architecture).string(),
                                    (sdk / "Lib" / sdkVersion / "ucrt" / architecture).string(),
                                    (sdk / "Lib" / sdkVersion / "um" / architecture).string()};
        found.compilerPath = (binDirectory / "cl.exe").string();
        found.binDirectory = binDirectory.string();
        found.toolchainIdentity = "msvc " + toolsetVersion + " sdk " + sdkVersion + " " + architecture;

        // Run bare, the way it is never parsed: cl has no --version, prints its
        // banner to stderr and says how to use it, and its exit code then is
        // not documented. It counts as running when it exits on its own.
        std::string output;
        int exitCode = 0;
        bool started = Process::RunCapture({{found.compilerPath}, "", true,
                                            {{"PATH", found.binDirectory}, {"VSLANG", "1033"}, {"INCLUDE", ""},
                                             {"LIB", ""}}},
                                           output, exitCode);
        if (!started || exitCode == -1)
        {
            found.problem = std::string(kInstallBuildTools) + " (" + found.compilerPath + " would not run: " +
                            FirstLine(output) + ").";
            return found;
        }
        found.compilerVersion = Trimmed(output);
        found.isAvailable = true;
        return found;
    }
}
#endif

DeveloperTools DeveloperTools::Find()
{
    DeveloperTools found;
#ifdef _WIN32
    return FindWindows();
#endif
    std::string output;
    int exitCode = 0;
    std::error_code error;

    // Asked first, before anything runs through xcrun: on a machine with
    // neither Xcode nor the Command Line Tools, /usr/bin/xcrun and the compiler
    // shims open Apple's "install the developer tools" dialog, which the editor
    // must never do on its own. xcode-select only says there is nothing.
    if (!Process::RunCapture({{"/usr/bin/xcode-select", "-p"}, "", true}, output, exitCode) || exitCode != 0 ||
        !fs::is_directory(Trimmed(output), error))
    {
        found.problem = "no developer tools are installed. Install Xcode, or the Command Line Tools with "
                        "`xcode-select --install`, then restart Ghost Engine.";
        return found;
    }
    std::string developerDirectory = Trimmed(output);

    if (!Process::RunCapture({{"/usr/bin/xcrun", "--find", "clang++"}, "", false}, output, exitCode) ||
        exitCode != 0 || !fs::exists(Trimmed(output), error))
    {
        found.problem = "the developer tools at " + developerDirectory + " have no clang++. Reinstall them with "
                        "`xcode-select --install`.";
        return found;
    }
    found.compilerPath = Trimmed(output);

    // The SDK the way macos-sdk.sh finds it: Xcode's own first, because xcrun
    // can hand back the Command Line Tools' SDK while Xcode is selected, and
    // that SDK can be newer than Xcode's linker understands. With the Command
    // Line Tools selected xcodebuild refuses outright, and xcrun's answer is
    // then the right one.
    if (Process::RunCapture({{"/usr/bin/xcodebuild", "-version", "-sdk", "macosx", "Path"}, "", false}, output,
                            exitCode) &&
        exitCode == 0 && fs::is_directory(Trimmed(output), error))
    {
        found.sdkPath = Trimmed(output);
    }
    else if (Process::RunCapture({{"/usr/bin/xcrun", "--show-sdk-path"}, "", false}, output, exitCode) &&
             exitCode == 0 && fs::is_directory(Trimmed(output), error))
    {
        found.sdkPath = Trimmed(output);
    }
    else
    {
        found.problem = "the developer tools at " + developerDirectory + " have no macOS SDK.";
        return found;
    }

    // A compiler that will not run is no compiler: an Xcode whose licence has
    // not been accepted refuses every command until it is.
    if (!Process::RunCapture({{found.compilerPath, "--version"}, "", true}, output, exitCode) || exitCode != 0)
    {
        found.problem = "clang++ would not run (" + FirstLine(output) + ").";
        return found;
    }
    found.compilerVersion = FirstLine(output);

    found.isAvailable = true;
    return found;
}

std::string DeveloperTools::WindowsSdkDirectory()
{
    const char* named = std::getenv("GHOST_WINDOWS_SDK_DIR");
    if (named != nullptr && named[0] != '\0')
    {
        return named;
    }
    const char* home = std::getenv("HOME");
    if (home == nullptr)
    {
        return "";
    }
    return (fs::path(home) / "Library" / "Application Support" / "Ghost Engine" / "toolchains" / "windows-sdk")
        .string();
}

DeveloperTools DeveloperTools::LocateWindowsCross()
{
    DeveloperTools found;
#ifdef _WIN32
    found.problem = "a Windows editor builds for Windows with its own compiler.";
    return found;
#else
    std::error_code error;
    // The first directory of each list that holds the tool.
    auto firstWith = [&error](const char* variable, std::vector<std::string> directories, const std::string& tool)
    {
        const char* named = std::getenv(variable);
        if (named != nullptr && named[0] != '\0')
        {
            directories.insert(directories.begin(), named);
        }
        for (const std::string& directory : directories)
        {
            fs::path candidate = fs::path(directory) / tool;
            if (fs::is_regular_file(candidate, error))
            {
                return candidate.string();
            }
        }
        return std::string();
    };
    found.compilerPath = firstWith("GHOST_LLVM_DIR", {"/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"},
                                   "clang-cl");
    found.linkerPath = firstWith("GHOST_LLD_DIR",
                                 {"/opt/homebrew/opt/lld/bin", "/usr/local/opt/lld/bin",
                                  "/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"},
                                 "lld-link");
    if (found.compilerPath.empty() || found.linkerPath.empty())
    {
        found.problem = "this Mac has no clang-cl and lld-link to build for Windows with: install them with "
                        "`brew install llvm lld` (BUILD.md, \"Windows exports from a Mac\").";
        return found;
    }

    fs::path sdk = WindowsSdkDirectory();
    for (const char* directory : {"crt/include", "sdk/include/ucrt", "sdk/include/um", "sdk/include/shared",
                                  "sdk/include/winrt"})
    {
        found.includeDirectories.push_back((sdk / directory).string());
    }
    for (const char* directory : {"crt/lib/x86_64", "sdk/lib/um/x86_64", "sdk/lib/ucrt/x86_64"})
    {
        found.libraryDirectories.push_back((sdk / directory).string());
    }
    for (const std::string& directory : found.includeDirectories)
    {
        if (!fs::is_directory(directory, error))
        {
            found.problem = "this Mac has no Windows SDK at " + sdk.string() + ": fetch it with "
                            "ghost-engine-source/windows-sdk.sh (BUILD.md, \"Windows exports from a Mac\").";
            return found;
        }
    }
    return found;
#endif
}

DeveloperTools DeveloperTools::FindWindowsCross()
{
    DeveloperTools found = LocateWindowsCross();
#ifdef _WIN32
    return found;
#else
    if (!found.problem.empty())
    {
        return found;
    }

    fs::path sdk = WindowsSdkDirectory();
    std::string output;
    int exitCode = 0;
    if (!Process::RunCapture({{found.compilerPath, "--version"}, "", true}, output, exitCode) || exitCode != 0)
    {
        found.problem = "clang-cl would not run (" + FirstLine(output) + ").";
        return found;
    }
    found.compilerVersion = FirstLine(output);
    // What the SDK is, for the hash: windows-sdk.sh writes the versions it
    // fetched beside it.
    std::ifstream versions(sdk / "versions.txt");
    std::string versionsText((std::istreambuf_iterator<char>(versions)), std::istreambuf_iterator<char>());
    found.toolchainIdentity = "windows x64 " + found.linkerPath + " " + Trimmed(versionsText);
    found.isAvailable = true;
    return found;
#endif
}

const std::string& DeveloperTools::DeploymentTarget()
{
    static const std::string deploymentTarget = "26.0";
    return deploymentTarget;
}

const std::string& DeveloperTools::Architecture()
{
#if defined(__arm64__) || defined(__aarch64__)
    static const std::string architecture = "arm64";
#elif defined(_M_ARM64)
    static const std::string architecture = "arm64";
#elif defined(_M_X64)
    static const std::string architecture = "x64";
#else
    static const std::string architecture = "x86_64";
#endif
    return architecture;
}
