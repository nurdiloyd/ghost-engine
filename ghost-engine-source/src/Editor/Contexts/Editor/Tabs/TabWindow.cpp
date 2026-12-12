#include "Contexts/Editor/Tabs/TabWindow.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

namespace TabWindow
{
#ifdef _WIN32
    long long ProcessStartMilliseconds(long processId)
    {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(processId));
        if (process == nullptr)
        {
            return 0;
        }
        FILETIME creation;
        FILETIME exited;
        FILETIME kernel;
        FILETIME user;
        DWORD exitCode = 0;
        long long milliseconds = 0;
        if (GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE &&
            GetProcessTimes(process, &creation, &exited, &kernel, &user))
        {
            ULARGE_INTEGER created;
            created.LowPart = creation.dwLowDateTime;
            created.HighPart = creation.dwHighDateTime;
            // FILETIME counts 100 ns from 1601.
            milliseconds = static_cast<long long>(created.QuadPart / 10000ULL);
        }
        CloseHandle(process);
        return milliseconds;
    }
#else
    long long ProcessStartMilliseconds(long processId)
    {
        int name[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(processId)};
        struct kinfo_proc information = {};
        size_t size = sizeof(information);
        if (sysctl(name, 4, &information, &size, nullptr, 0) != 0 || size == 0)
        {
            return 0;
        }
        const struct timeval& started = information.kp_proc.p_starttime;
        return static_cast<long long>(started.tv_sec) * 1000 + started.tv_usec / 1000;
    }
#endif
}
