#include "Infrastructure/ExecutablePath.h"

#if defined(_WIN32)
#include <windows.h>
#include <shlobj.h>
#else
#include <cerrno>
#include <signal.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <string>

std::filesystem::path ExecutablePath()
{
#if defined(_WIN32)
    // GetModuleFileNameW truncates silently to the buffer it is given, and says
    // so only by filling it: grow until the name fits, up to the longest path
    // Windows has.
    const size_t longestPath = 32768;
    std::wstring buffer(MAX_PATH, L'\0');
    while (buffer.size() <= longestPath)
    {
        DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0)
        {
            return {};
        }
        if (length < buffer.size())
        {
            buffer.resize(length);
            return std::filesystem::path(buffer);
        }
        buffer.resize(buffer.size() * 2);
    }
    return {};
#elif defined(__APPLE__)
    char executablePath[4096];
    uint32_t executablePathSize = sizeof(executablePath);
    if (_NSGetExecutablePath(executablePath, &executablePathSize) != 0)
    {
        return {};
    }
    return std::filesystem::path(executablePath);
#else
    std::error_code error;
    std::filesystem::path executablePath = std::filesystem::read_symlink("/proc/self/exe", error);
    if (error)
    {
        return {};
    }
    return executablePath;
#endif
}

long ProcessId()
{
#if defined(_WIN32)
    return static_cast<long>(GetCurrentProcessId());
#else
    return static_cast<long>(getpid());
#endif
}

bool IsProcessAlive(long processId)
{
#if defined(_WIN32)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(processId));
    if (process == nullptr)
    {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    DWORD exitCode = 0;
    bool alive = GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
#else
    if (kill(static_cast<pid_t>(processId), 0) == 0)
    {
        return true;
    }
    return errno == EPERM;
#endif
}

bool AskProcessToEnd(long processId)
{
#if defined(_WIN32)
    (void)processId;
    return false;
#else
    return kill(static_cast<pid_t>(processId), SIGTERM) == 0;
#endif
}

bool ForceProcessToEnd(long processId)
{
#if defined(_WIN32)
    HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(processId));
    if (process == nullptr)
    {
        return false;
    }
    bool ended = TerminateProcess(process, 1) != 0;
    CloseHandle(process);
    return ended;
#else
    return kill(static_cast<pid_t>(processId), SIGKILL) == 0;
#endif
}

std::filesystem::path LocalApplicationDataDirectory()
{
#if defined(_WIN32)
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &folder)))
    {
        CoTaskMemFree(folder);
        return {};
    }
    std::filesystem::path directory(folder);
    CoTaskMemFree(folder);
    return directory;
#else
    return {};
#endif
}

std::string& ProcessDataFolderName()
{
    static std::string name;
    return name;
}

bool IsDevelopmentRuntime()
{
#ifdef GHOST_AGENT_SERVER
    return true;
#else
    return false;
#endif
}
