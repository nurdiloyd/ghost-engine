#include "PlayerSystem.h"

#include "Contexts/Services/LogService.h"

#include <cstdio>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#endif

namespace
{
    std::function<void()> g_onSessionEnding;

#ifdef _WIN32
    WNDPROC g_windowProcedure = nullptr;

    // GLFW's own, after the one message it lets by. WM_ENDSESSION with a true
    // word is the last this process hears; what it does before it answers is
    // done.
    LRESULT CALLBACK WatchedProcedure(HWND window, UINT message, WPARAM word, LPARAM data)
    {
        if (message == WM_ENDSESSION && word != 0 && g_onSessionEnding)
        {
            LogService::Log("[Player] The session is ending: the game is saved.");
            std::function<void()> onSessionEnding = std::move(g_onSessionEnding);
            g_onSessionEnding = nullptr;
            onSessionEnding();
            return 0;
        }
        return CallWindowProcW(g_windowProcedure, window, message, word, data);
    }

    // A text value of the registry's local machine, empty where it is not
    // there.
    std::string RegistryText(const wchar_t* key, const wchar_t* name)
    {
        wchar_t value[256] = {};
        DWORD bytes = sizeof(value) - sizeof(wchar_t);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS)
        {
            return std::string();
        }
        char narrow[512] = {};
        WideCharToMultiByte(CP_UTF8, 0, value, -1, narrow, static_cast<int>(sizeof(narrow)) - 1, nullptr, nullptr);
        return narrow;
    }
#endif
}

void PlayerSystem::KeepWindowUncovered()
{
#ifdef _WIN32
    DisableProcessWindowsGhosting();
#endif
}

void PlayerSystem::NoteResponsive()
{
#ifdef _WIN32
    // A look at the queue that takes nothing from it is what the system goes
    // by (IsHungAppWindow).
    MSG message;
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
#endif
}

void PlayerSystem::WatchSessionEnd(void* nativeWindow, std::function<void()> onSessionEnding)
{
    g_onSessionEnding = std::move(onSessionEnding);
#ifdef _WIN32
    HWND window = (nativeWindow != nullptr) ? glfwGetWin32Window(static_cast<GLFWwindow*>(nativeWindow)) : nullptr;
    if (window != nullptr && g_windowProcedure == nullptr)
    {
        g_windowProcedure = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WatchedProcedure)));
    }
#else
    (void)nativeWindow;
#endif
}

void PlayerSystem::WaitUntil(std::chrono::steady_clock::time_point when)
{
    using Clock = std::chrono::steady_clock;
    const Clock::duration asleep = when - Clock::now() - std::chrono::microseconds(500);
    if (asleep > Clock::duration::zero())
    {
#ifdef _WIN32
        // An ordinary sleep of Windows' may last fifteen milliseconds longer
        // than it was asked for.
        static const HANDLE s_timer =
            CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        LARGE_INTEGER due;
        due.QuadPart = -std::chrono::duration_cast<std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>>(asleep).count();
        if (s_timer != nullptr && SetWaitableTimerEx(s_timer, &due, 0, nullptr, nullptr, nullptr, 0) != 0)
        {
            WaitForSingleObject(s_timer, 200);
        }
#else
        std::this_thread::sleep_for(asleep);
#endif
    }
    while (Clock::now() < when)
    {
        std::this_thread::yield();
    }
}

void PlayerSystem::KeepDisplayAwake(bool isAwake)
{
#ifdef _WIN32
    static bool s_isAwake = false;
    if (isAwake == s_isAwake)
    {
        return;
    }
    s_isAwake = isAwake;
    SetThreadExecutionState(isAwake ? (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
#else
    (void)isAwake;
#endif
}

std::string PlayerSystem::SystemVersion()
{
#ifdef _WIN32
    const wchar_t* const key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::string version = RegistryText(key, L"ProductName");
    const std::string build = RegistryText(key, L"CurrentBuildNumber");
    // Windows 11 still calls itself 10 there; its builds begin at 22000.
    const size_t ten = version.find("Windows 10");
    if (ten != std::string::npos && build.size() == 5 && build >= "22000")
    {
        version.replace(ten, 10, "Windows 11");
    }
    return version + (build.empty() ? std::string() : ", build " + build);
#else
    return std::string();
#endif
}

std::string PlayerSystem::Processor()
{
#ifdef _WIN32
    return RegistryText(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString") + ", " +
           std::to_string(std::thread::hardware_concurrency()) + " threads";
#else
    return std::string();
#endif
}

std::string PlayerSystem::Memory()
{
#ifdef _WIN32
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) == 0)
    {
        return std::string();
    }
    char words[64] = {};
    std::snprintf(words, sizeof(words), "%.1f GB, %.1f free at the start",
                  static_cast<double>(status.ullTotalPhys) / 1073741824.0,
                  static_cast<double>(status.ullAvailPhys) / 1073741824.0);
    return words;
#else
    return std::string();
#endif
}
