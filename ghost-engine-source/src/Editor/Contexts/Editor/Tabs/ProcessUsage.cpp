#include "Contexts/Editor/Tabs/ProcessUsage.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <libproc.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#include <thread>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    // The processor time a process has taken since it started, over every
    // thread, and the memory it holds now. False when it is not running or
    // cannot be asked.
#ifdef _WIN32
    bool ReadProcess(long processId, double& outCpuMilliseconds, unsigned long long& outMemoryBytes)
    {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(processId));
        if (process == nullptr)
        {
            return false;
        }
        FILETIME creation;
        FILETIME exited;
        FILETIME kernel;
        FILETIME user;
        DWORD exitCode = 0;
        bool isRead = GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE &&
                      GetProcessTimes(process, &creation, &exited, &kernel, &user);
        if (isRead)
        {
            ULARGE_INTEGER kernelTime;
            kernelTime.LowPart = kernel.dwLowDateTime;
            kernelTime.HighPart = kernel.dwHighDateTime;
            ULARGE_INTEGER userTime;
            userTime.LowPart = user.dwLowDateTime;
            userTime.HighPart = user.dwHighDateTime;
            // FILETIME counts 100 ns.
            outCpuMilliseconds = static_cast<double>(kernelTime.QuadPart + userTime.QuadPart) / 10000.0;
        }
        // The private working set, which Task Manager shows. Windows before
        // 10 22H2 does not tell it: there it is the private bytes, which are
        // more, some of them not in RAM.
        unsigned long long memoryBytes = 0;
#if defined(NTDDI_WIN10_CU) && (NTDDI_VERSION >= NTDDI_WIN10_CU)
        PROCESS_MEMORY_COUNTERS_EX2 counters = {};
        if (isRead && GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
        {
            memoryBytes = counters.PrivateWorkingSetSize;
        }
#endif
        PROCESS_MEMORY_COUNTERS_EX privateCounters = {};
        if (isRead && memoryBytes == 0 &&
            GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&privateCounters), sizeof(privateCounters)))
        {
            memoryBytes = privateCounters.PrivateUsage;
        }
        CloseHandle(process);
        outMemoryBytes = memoryBytes;
        return isRead && memoryBytes > 0;
    }

    int ProcessorCount()
    {
        return static_cast<int>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    }
#else
    bool ReadProcess(long processId, double& outCpuMilliseconds, unsigned long long& outMemoryBytes)
    {
        struct rusage_info_v2 usage = {};
        if (proc_pid_rusage(static_cast<int>(processId), RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&usage)) != 0)
        {
            return false;
        }
        // In the machine's own ticks, which are nanoseconds on Intel alone.
        static mach_timebase_info_data_t timebase = {};
        if (timebase.denom == 0)
        {
            mach_timebase_info(&timebase);
        }
        double ticks = static_cast<double>(usage.ri_user_time + usage.ri_system_time);
        outCpuMilliseconds = ticks * timebase.numer / timebase.denom / 1000000.0;
        // The footprint, which Activity Monitor shows as Memory.
        outMemoryBytes = usage.ri_phys_footprint;
        return true;
    }

    int ProcessorCount()
    {
        return static_cast<int>(std::thread::hardware_concurrency());
    }
#endif

    std::string DescribePercent(double percent)
    {
        char text[32];
        // Rounded before it is asked how many digits it has: 9.97 is 10.
        bool hasDecimal = std::round(percent * 10.0) < 100.0;
        std::snprintf(text, sizeof(text), hasDecimal ? "%.1f%%" : "%.0f%%", percent);
        return text;
    }

    std::string DescribeBytes(unsigned long long bytes)
    {
        constexpr double kBytesPerMegabyte = 1024.0 * 1024.0;
        double megabytes = static_cast<double>(bytes) / kBytesPerMegabyte;
        char text[32];
        if (std::round(megabytes) < 1024.0)
        {
            std::snprintf(text, sizeof(text), "%.0f MB", megabytes);
        }
        else
        {
            std::snprintf(text, sizeof(text), "%.1f GB", megabytes / 1024.0);
        }
        return text;
    }

    constexpr const char* kBetween = " \xC2\xB7 ";
}

void ProcessUsage::Measure(const std::vector<long>& processIds)
{
    static const int processorCount = std::max(ProcessorCount(), 1);
    std::map<long, Reading> newReadings;
    std::map<long, Usage> newUsages;
    for (long processId : processIds)
    {
        Reading reading;
        Usage usage;
        if (!ReadProcess(processId, reading.cpuMilliseconds, usage.memoryBytes))
        {
            continue;
        }
        reading.readAt = std::chrono::steady_clock::now();
        auto before = readings.find(processId);
        // Less time than before is another process, which took the id.
        if (before != readings.end() && reading.cpuMilliseconds >= before->second.cpuMilliseconds)
        {
            double elapsed = std::chrono::duration<double, std::milli>(reading.readAt - before->second.readAt).count();
            if (elapsed > 0.0)
            {
                double share = (reading.cpuMilliseconds - before->second.cpuMilliseconds) / elapsed / processorCount;
                usage.cpuPercent = std::clamp(share * 100.0, 0.0, 100.0);
                usage.isKnown = true;
            }
        }
        newReadings[processId] = reading;
        newUsages[processId] = usage;
    }
    readings = newReadings;
    usages = newUsages;
}

ProcessUsage::Usage ProcessUsage::Of(long processId) const
{
    auto found = usages.find(processId);
    return found == usages.end() ? Usage() : found->second;
}

ProcessUsage::Usage ProcessUsage::Total() const
{
    Usage total;
    for (const auto& [processId, usage] : usages)
    {
        // A process just started has its memory told before its processor time.
        total.isKnown = total.isKnown || usage.isKnown;
        total.cpuPercent += usage.cpuPercent;
        total.memoryBytes += usage.memoryBytes;
    }
    total.cpuPercent = std::min(total.cpuPercent, 100.0);
    return total;
}

nlohmann::json ProcessUsage::ToJson() const
{
    nlohmann::json processes = nlohmann::json::array();
    for (const auto& [processId, usage] : usages)
    {
        processes.push_back({{"pid", processId},
                             {"known", usage.isKnown},
                             {"cpuPercent", usage.cpuPercent},
                             {"memoryBytes", usage.memoryBytes}});
    }
    return processes;
}

void ProcessUsage::FromJson(const nlohmann::json& json)
{
    usages.clear();
    if (!json.is_array())
    {
        return;
    }
    for (const nlohmann::json& process : json)
    {
        if (!process.is_object())
        {
            continue;
        }
        Usage usage;
        usage.isKnown = process.value("known", false);
        usage.cpuPercent = process.value("cpuPercent", 0.0);
        usage.memoryBytes = process.value("memoryBytes", 0ULL);
        usages[process.value("pid", 0L)] = usage;
    }
}

std::string ProcessUsage::Describe(const Usage& usage)
{
    return "CPU " + DescribePercent(usage.cpuPercent) + kBetween + "RAM " + DescribeBytes(usage.memoryBytes);
}

std::string ProcessUsage::DescribeShortly(const Usage& usage)
{
    return DescribePercent(usage.cpuPercent) + kBetween + DescribeBytes(usage.memoryBytes);
}
