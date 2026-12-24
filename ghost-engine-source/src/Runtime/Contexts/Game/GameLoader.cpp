#include "Contexts/Game/GameLoader.h"

#include "Contexts/Game/GameModule.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/ExecutablePath.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>

namespace
{
    namespace fs = std::filesystem;

    const char* const kReloadedDirectory = "reloaded";

    // The three things the loader asks of the system, and the only code here
    // that differs between platforms (windows-port.md D6): open a library,
    // find a symbol in it, and say which file an address was loaded from.
#if defined(_WIN32)
    std::wstring WideFromUtf8(const std::string& text)
    {
        if (text.empty())
        {
            return std::wstring();
        }
        int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
        return wide;
    }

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

    // The system's own sentence for an error code, without its line break.
    std::string SystemMessage(DWORD errorCode)
    {
        wchar_t* message = nullptr;
        DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                          FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr, errorCode, 0, reinterpret_cast<wchar_t*>(&message), 0, nullptr);
        std::wstring text = (length > 0 && message != nullptr) ? std::wstring(message, length) : std::wstring();
        LocalFree(message);
        while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' '))
        {
            text.pop_back();
        }
        return Utf8FromWide(text) + " (" + std::to_string(errorCode) + ")";
    }

    // LOAD_WITH_ALTERED_SEARCH_PATH is defined for an absolute path only; with
    // it the module's own imports are looked for beside it first. The runtime
    // DLL it imports binds by name to the one the process already has.
    void* OpenLibrary(const std::string& path, std::string& outReason)
    {
        std::wstring widePath = fs::absolute(fs::path(WideFromUtf8(path))).wstring();
        HMODULE library = LoadLibraryExW(widePath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (library == nullptr)
        {
            outReason = SystemMessage(GetLastError());
        }
        return reinterpret_cast<void*>(library);
    }

    void* FindSymbol(void* library, const char* name)
    {
        return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(library), name));
    }

    std::string LibraryPathOf(const void* address)
    {
        HMODULE library = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                reinterpret_cast<LPCWSTR>(address), &library))
        {
            return "";
        }
        std::wstring buffer(MAX_PATH, L'\0');
        while (buffer.size() <= 32768)
        {
            DWORD length = GetModuleFileNameW(library, buffer.data(), static_cast<DWORD>(buffer.size()));
            if (length == 0)
            {
                return "";
            }
            if (length < buffer.size())
            {
                buffer.resize(length);
                return Utf8FromWide(buffer);
            }
            buffer.resize(buffer.size() * 2);
        }
        return "";
    }
#else
    void* OpenLibrary(const std::string& path, std::string& outReason)
    {
        (void)outReason;
        return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    }

    void* FindSymbol(void* library, const char* name)
    {
        return dlsym(library, name);
    }

    std::string LibraryPathOf(const void* address)
    {
        Dl_info info;
        if (dladdr(address, &info) == 0 || info.dli_fname == nullptr)
        {
            return "";
        }
        return info.dli_fname;
    }
#endif

    // What GhostModuleDirectory answers for each module that was handed a
    // directory other than its own, by the path it was loaded from.
    std::unordered_map<std::string, std::string>& ModuleDirectories()
    {
        static std::unordered_map<std::string, std::string> directories;
        return directories;
    }

    // The same file, however the path to it is spelled: what dlopen was given
    // and what dladdr hands back need not match character for character. On
    // Windows case does not tell two files apart either, so it is folded.
    std::string CanonicalPath(const std::string& path)
    {
        std::error_code error;
        fs::path canonical = fs::weakly_canonical(path, error);
        if (error)
        {
            return path;
        }
#if defined(_WIN32)
        std::wstring folded = canonical.wstring();
        for (wchar_t& character : folded)
        {
            character = static_cast<wchar_t>(std::towlower(character));
        }
        return fs::path(folded).string();
#else
        return canonical.string();
#endif
    }
}

std::string GhostResolveModuleDirectory(const void* addressInModule)
{
    std::string libraryPath = LibraryPathOf(addressInModule);
    if (libraryPath.empty())
    {
        return "";
    }

    std::unordered_map<std::string, std::string>& directories = ModuleDirectories();
    auto declared = directories.find(CanonicalPath(libraryPath));
    if (declared != directories.end())
    {
        return declared->second;
    }

    return fs::path(libraryPath).parent_path().string();
}

namespace
{
    // The file at a path as it was when it was opened, to tell a rebuilt one
    // from the same one asked for again.
    struct FileStamp
    {
        bool exists = false;
        std::uintmax_t size = 0;
        fs::file_time_type writeTime;

        bool operator==(const FileStamp& other) const
        {
            return exists == other.exists && size == other.size && writeTime == other.writeTime;
        }
    };

    FileStamp StampOf(const std::string& path)
    {
        FileStamp stamp;
        std::error_code error;
        stamp.exists = fs::is_regular_file(path, error);
        if (!stamp.exists)
        {
            return stamp;
        }
        stamp.size = fs::file_size(path, error);
        stamp.writeTime = fs::last_write_time(path, error);
        return stamp;
    }

    // One module, as it was found.
    struct LoadedModule
    {
        const char* (*displayName)() = nullptr;
        IGame* (*createGame)() = nullptr;
        // The file at the asked-for path when this was opened, and where it was
        // opened from: that path, or the copy a rebuild was opened from.
        FileStamp stamp;
        std::string loadPath;
        // Whether the system has a library loaded from the asked-for path
        // itself, which is what decides that a rebuild must be opened from a
        // copy: asking it for that path again hands back the old one.
        bool holdsPath = false;
    };

    // Opened once per path and never closed. A failed open is remembered too, so
    // a project with a missing game does not re-report it every frame Home draws.
    std::unordered_map<std::string, LoadedModule>& OpenedModules()
    {
        static std::unordered_map<std::string, LoadedModule> modules;
        return modules;
    }

    // The process that made a copy, from its name: "<stem>-<pid>-<count>".
    // Zero when the name is not one of those.
    long CopyOwner(const fs::path& copy)
    {
        std::string stem = copy.stem().string();
        size_t countSeparator = stem.rfind('-');
        if (countSeparator == std::string::npos || countSeparator == 0)
        {
            return 0;
        }
        size_t pidSeparator = stem.rfind('-', countSeparator - 1);
        if (pidSeparator == std::string::npos)
        {
            return 0;
        }
        std::string processText = stem.substr(pidSeparator + 1, countSeparator - pidSeparator - 1);
        if (processText.empty() || processText.find_first_not_of("0123456789") != std::string::npos)
        {
            return 0;
        }
        return std::stol(processText);
    }

    // Deletes the copies whose process has ended, once per process before it
    // makes its first: the copies an exited editor or player left behind would
    // otherwise pile up, one per launch. A copy of a process still running is
    // left, and so is one that cannot be deleted (a live process maps it).
    void SweepDeadCopies(const fs::path& copyDirectory)
    {
        static bool swept = false;
        if (swept)
        {
            return;
        }
        swept = true;

        std::error_code error;
        long ownProcess = ProcessId();
        for (const fs::directory_entry& entry : fs::directory_iterator(copyDirectory, error))
        {
            long owner = CopyOwner(entry.path());
            if (owner == 0 || owner == ownProcess || IsProcessAlive(owner))
            {
                continue;
            }
            std::error_code removeError;
            fs::remove(entry.path(), removeError);
        }
    }

    // GameLoader::OpenModulesInPlace.
    bool& IsOpeningInPlace()
    {
        static bool isInPlace = false;
        return isInPlace;
    }

    // A copy of a module under a name no loaded library has, or empty when it
    // could not be made. On Windows its debug symbols go beside it.
    std::string CopyForLoading(const std::string& modulePath)
    {
        static unsigned copyCount = 0;
        std::error_code error;
        fs::path copyDirectory = fs::path(Constants::ModuleCacheDir()) / kReloadedDirectory;
        fs::create_directories(copyDirectory, error);
        SweepDeadCopies(copyDirectory);

        fs::path original(modulePath);
        fs::path copyPath = copyDirectory / (original.stem().string() + "-" + std::to_string(ProcessId()) + "-" +
                                             std::to_string(++copyCount) + original.extension().string());
        fs::copy_file(original, copyPath, fs::copy_options::overwrite_existing, error);
        if (error)
        {
            return "";
        }
#if defined(_WIN32)
        fs::path originalSymbols = fs::path(original).replace_extension(".pdb");
        if (fs::is_regular_file(originalSymbols, error))
        {
            std::error_code symbolsError;
            fs::copy_file(originalSymbols, fs::path(copyPath).replace_extension(".pdb"),
                          fs::copy_options::overwrite_existing, symbolsError);
        }
#endif
        return copyPath.string();
    }

    const LoadedModule* Open(const std::string& modulePath, const std::string& moduleDirectory)
    {
        std::unordered_map<std::string, LoadedModule>& modules = OpenedModules();
        FileStamp stamp = StampOf(modulePath);
        bool holdsPath = false;
        bool openedBefore = false;
        auto existing = modules.find(modulePath);
        if (existing != modules.end())
        {
            if (existing->second.stamp == stamp)
            {
                if (!moduleDirectory.empty() && !existing->second.loadPath.empty())
                {
                    ModuleDirectories()[CanonicalPath(existing->second.loadPath)] = moduleDirectory;
                }
                return existing->second.createGame != nullptr ? &existing->second : nullptr;
            }
            holdsPath = existing->second.holdsPath;
            openedBefore = true;
        }

        LoadedModule loaded;
        loaded.stamp = stamp;
        loaded.holdsPath = holdsPath;
        std::string name = fs::path(modulePath).filename().string();

        // On Windows EVERY module is opened from a copy, the first time too: a
        // mapped DLL can be renamed but not overwritten or deleted, so the
        // asked-for file stays free for a relink in place, for the builder's
        // cache to replace and for Home's delete to move.
        // Not in a player (OpenModulesInPlace), whose module nobody builds: a
        // copy into the user's data was one more thing to fail at a start, on a
        // full disk or under a virus guard that holds new libraries.
#if defined(_WIN32)
        const bool openFromCopy = !IsOpeningInPlace();
#else
        const bool openFromCopy = holdsPath;
#endif
        std::string loadPath = modulePath;
        if (openFromCopy)
        {
            loadPath = CopyForLoading(modulePath);
            if (loadPath.empty())
            {
                LogService::Log("[GameLoader] Could not copy the rebuilt module to open it: " + name);
                modules[modulePath] = loaded;
                return nullptr;
            }
        }

        std::string openFailure;
        void* handle = OpenLibrary(loadPath, openFailure);
        if (handle == nullptr)
        {
            LogService::Log("[GameLoader] Not a loadable module: " + name +
                            (openFailure.empty() ? "" : " (" + openFailure + ")"));
            modules[modulePath] = loaded;
            return nullptr;
        }
        loaded.loadPath = loadPath;
        if (loadPath == modulePath)
        {
            loaded.holdsPath = true;
        }

        // Every module is told where its game belongs: the directory it was
        // asked for under, which a copy's own is not.
        std::string declaredDirectory =
            moduleDirectory.empty() ? fs::path(modulePath).parent_path().string() : moduleDirectory;
        ModuleDirectories()[CanonicalPath(loadPath)] = declaredDirectory;

        auto abiVersion = (int (*)())FindSymbol(handle, "GhostModuleAbiVersion");
        loaded.displayName = (const char* (*)())FindSymbol(handle, "GhostModuleDisplayName");
        loaded.createGame = (IGame * (*)())FindSymbol(handle, "GhostCreateGame");
        auto toolchain = (const char* (*)())FindSymbol(handle, "GhostModuleToolchain");

        if (abiVersion == nullptr || loaded.displayName == nullptr || loaded.createGame == nullptr)
        {
            LogService::Log("[GameLoader] Missing module entry points: " + name);
            loaded.createGame = nullptr;
            modules[modulePath] = loaded;
            return nullptr;
        }

        if (abiVersion() != GHOST_MODULE_ABI_VERSION)
        {
            LogService::Log("[GameLoader] Module was built against engine ABI " +
                            std::to_string(abiVersion()) + ", this engine is " +
                            std::to_string(GHOST_MODULE_ABI_VERSION) + ": " + name);
            loaded.createGame = nullptr;
            modules[modulePath] = loaded;
            return nullptr;
        }

        // A module compiled with another C runtime or standard library loads
        // without a word from the system and crashes at the first block freed
        // across the boundary, so the stamps are compared first (GameModule.h).
        std::string moduleToolchain = toolchain != nullptr ? toolchain() : "";
        std::string engineToolchain = GHOST_MODULE_TOOLCHAIN;
        if (!moduleToolchain.empty() && !engineToolchain.empty() && moduleToolchain != engineToolchain)
        {
            LogService::Log("[GameLoader] Module was built with toolchain " + moduleToolchain +
                            ", this engine with " + engineToolchain + ": " + name);
            loaded.createGame = nullptr;
            modules[modulePath] = loaded;
            return nullptr;
        }

#if defined(_WIN32)
        bool rebuilt = openedBefore;
#else
        (void)openedBefore;
        bool rebuilt = loadPath != modulePath;
#endif
        LogService::Log(std::string("[GameLoader] Opened game module: ") + loaded.displayName() + " (" + name + ")" +
                        (rebuilt ? ", rebuilt" : ""));
        GameLoader::MarkInUse(modulePath);
        modules[modulePath] = loaded;
        return &modules[modulePath];
    }

    // Whether a path lies inside a directory, by their canonical spellings.
    bool IsInside(const std::string& path, const std::string& directory)
    {
        std::string canonicalPath = CanonicalPath(path);
        std::string canonicalDirectory = CanonicalPath(directory);
        if (canonicalPath.size() <= canonicalDirectory.size() ||
            canonicalPath.compare(0, canonicalDirectory.size(), canonicalDirectory) != 0)
        {
            return false;
        }
        char separator = canonicalPath[canonicalDirectory.size()];
        return separator == '/' || separator == '\\';
    }
}

std::unique_ptr<IGame> GameLoader::CreateGame(const std::string& modulePath, const std::string& moduleDirectory)
{
    const LoadedModule* module = Open(modulePath, moduleDirectory);
    if (module == nullptr)
    {
        return nullptr;
    }

    return std::unique_ptr<IGame>(module->createGame());
}

void GameLoader::OpenModulesInPlace()
{
    IsOpeningInPlace() = true;
}

bool GameLoader::CanOpen(const std::string& modulePath)
{
    return Open(modulePath, "") != nullptr;
}

std::string GameLoader::DisplayName(const std::string& modulePath)
{
    const LoadedModule* module = Open(modulePath, "");
    return module != nullptr ? module->displayName() : "";
}

void GameLoader::MarkInUse(const std::string& modulePath)
{
    // The worker that builds and the main thread that opens both mark.
    static std::mutex markMutex;
    static fs::path markedDirectory;
    std::lock_guard<std::mutex> lock(markMutex);

    std::error_code error;
    fs::path moduleDirectory = fs::path(modulePath).parent_path();
    if (!fs::equivalent(moduleDirectory.parent_path(), fs::path(Constants::ModuleCacheDir()), error) || error)
    {
        return;
    }
    std::string markName = std::string(LoadedMarkPrefix) + std::to_string(ProcessId());
    if (!markedDirectory.empty() && !fs::equivalent(markedDirectory, moduleDirectory, error))
    {
        std::error_code removeError;
        fs::remove(markedDirectory / markName, removeError);
    }
    std::ofstream mark(moduleDirectory / markName, std::ios::binary);
    markedDirectory = moduleDirectory;
}

bool GameLoader::IsOpen(const std::string& directory)
{
    for (const auto& opened : OpenedModules())
    {
        if (opened.second.loadPath.empty())
        {
            continue;
        }
        if (IsInside(opened.second.loadPath, directory))
        {
            return true;
        }
    }
    return false;
}
