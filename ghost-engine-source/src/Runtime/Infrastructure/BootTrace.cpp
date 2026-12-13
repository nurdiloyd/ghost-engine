#include "Infrastructure/BootTrace.h"

#include "Contexts/Services/LogService.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
    std::atomic<bool> g_isFinished{false};
    double g_mainAt = -1.0;

    bool ReadIsOn()
    {
        const char* value = std::getenv("GHOST_BOOT_TRACE");
        return value != nullptr && std::string(value) == "1";
    }
}

bool BootTrace::IsOn()
{
    static const bool isOn = ReadIsOn();
    return isOn;
}

double BootTrace::MillisecondsSinceStart()
{
#ifdef _WIN32
    FILETIME creation;
    FILETIME exit;
    FILETIME kernel;
    FILETIME user;
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
    {
        FILETIME now;
        GetSystemTimePreciseAsFileTime(&now);
        ULARGE_INTEGER created;
        created.LowPart = creation.dwLowDateTime;
        created.HighPart = creation.dwHighDateTime;
        ULARGE_INTEGER current;
        current.LowPart = now.dwLowDateTime;
        current.HighPart = now.dwHighDateTime;
        // FILETIME counts 100 ns.
        return static_cast<double>(current.QuadPart - created.QuadPart) / 10000.0;
    }
#endif
    static const std::chrono::steady_clock::time_point first = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - first).count();
}

void BootTrace::NoteMain()
{
    if (IsOn())
    {
        g_mainAt = MillisecondsSinceStart();
    }
}

void BootTrace::NoteBound(const char* serviceName)
{
    if (IsOn() && !g_isFinished)
    {
        LogService::Log(std::string("[Boot] Bound ") + serviceName + ".");
    }
}

void BootTrace::Note(const std::string& step)
{
    if (IsOn() && !g_isFinished)
    {
        LogService::Log("[Boot] " + step + ".");
    }
}

void BootTrace::Finish()
{
    if (!IsOn() || g_isFinished)
    {
        return;
    }
    if (g_mainAt >= 0.0)
    {
        char text[96];
        std::snprintf(text, sizeof(text), "[Boot] main() began %.1f ms after the process was created.", g_mainAt);
        LogService::Log(text);
    }
    g_isFinished = true;
}

std::string BootTrace::Prefix()
{
    if (!IsOn() || g_isFinished)
    {
        return std::string();
    }
    char text[24];
    std::snprintf(text, sizeof(text), "%7.1f ms  ", MillisecondsSinceStart());
    return text;
}
