#include "Infrastructure/CrashReports.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <dbghelp.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#endif

namespace
{
    // What a report's own run's log is kept as, beside it.
    const char* const kKeptLogEnding = ".log.txt";
    // What the report of a hang the game came out of is named at its end.
    const char* const kWentOnEnding = "-went-on";

    std::string& LastRunsReport()
    {
        static std::string path;
        return path;
    }

    bool IsReportText(const std::filesystem::path& path)
    {
        const std::string name = path.filename().string();
        return (name.rfind("crash-", 0) == 0 || name.rfind("hang-", 0) == 0) && path.extension() == ".txt" &&
               name.find(kKeptLogEnding) == std::string::npos;
    }

#ifdef _WIN32
    // Everything the handler needs, made when it is installed: a handler
    // that runs in a process already broken allocates nothing, takes no
    // lock and calls nothing but the system.
    constexpr size_t kPathLength = 1024;
    constexpr size_t kWordsLength = 512;
    wchar_t s_folder[kPathLength] = {};
    char s_application[kWordsLength] = {};
    char s_version[kWordsLength] = {};
    char s_logPath[kPathLength] = {};
    // NoteFact's lines, "name: value" each.
    constexpr int kMostFacts = 16;
    char s_factNames[kMostFacts][64] = {};
    char s_facts[kMostFacts][kWordsLength] = {};
    // Room left on the stack for the filter when what ended the process was
    // the stack's end.
    constexpr ULONG kStackForReport = 64 * 1024;
    // One report a process: a second fault while the first is written (in
    // another thread, or in the handler) goes straight to the system.
    volatile LONG s_isWriting = 0;

    // The code the handlers below raise for what is not an exception of the
    // processor's: an abort, a pure call, an invalid parameter.
    constexpr DWORD kAbortCode = 0xE0000001;
    constexpr DWORD kPureCallCode = 0xE0000002;
    constexpr DWORD kInvalidParameterCode = 0xE0000003;

    const char* NameOf(DWORD code)
    {
        switch (code)
        {
            case EXCEPTION_ACCESS_VIOLATION:
                return "access violation";
            case EXCEPTION_STACK_OVERFLOW:
                return "stack overflow";
            case EXCEPTION_ILLEGAL_INSTRUCTION:
                return "illegal instruction";
            case EXCEPTION_INT_DIVIDE_BY_ZERO:
                return "integer division by zero";
            case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
                return "array bounds exceeded";
            case EXCEPTION_IN_PAGE_ERROR:
                return "in-page error";
            case 0xE06D7363:
                return "C++ exception nothing caught";
            case kAbortCode:
                return "abort";
            case kPureCallCode:
                return "pure virtual call";
            case kInvalidParameterCode:
                return "invalid parameter to the C runtime";
            default:
                break;
        }
        return "exception";
    }

    void WriteText(HANDLE file, const char* text)
    {
        DWORD written = 0;
        WriteFile(file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
    }

    // Asked through a pointer the compiler cannot see through: called by name
    // it is a C function, which the compiler takes to throw nothing, and the
    // catch below would be left out.
    using RaiseFunction = void(WINAPI*)(DWORD, DWORD, DWORD, const ULONG_PTR*);
    RaiseFunction volatile s_raise = RaiseException;

    // What a C++ exception nothing caught says of itself: raised again as it
    // came, and caught here.
    void WordsOfException(const EXCEPTION_RECORD& record, char* outWords, size_t length)
    {
        try
        {
            s_raise(record.ExceptionCode, record.ExceptionFlags, record.NumberParameters, record.ExceptionInformation);
        }
        catch (const std::exception& thrown)
        {
            _snprintf_s(outWords, length, _TRUNCATE, "it says: %s\r\n", thrown.what());
        }
        catch (...)
        {
            _snprintf_s(outWords, length, _TRUNCATE, "it is no std::exception, and says nothing\r\n");
        }
    }

    // The report's beginning: whose it is, and when.
    void WriteHeading(HANDLE text, const SYSTEMTIME& now, DWORD thread)
    {
        char line[kPathLength + 128];
        _snprintf_s(line, sizeof(line), _TRUNCATE, "%s %s\r\n", s_application, s_version);
        WriteText(text, line);
        _snprintf_s(line, sizeof(line), _TRUNCATE, "%04u-%02u-%02u %02u:%02u:%02u UTC, process %lu, thread %lu\r\n",
                    now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(), thread);
        WriteText(text, line);
    }

    // The module an address is in, and how far into it: with the build's map
    // or .pdb that is a function and a line.
    void WriteModule(HANDLE text, void* address)
    {
        HMODULE module = nullptr;
        if (address != nullptr &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCWSTR>(address), &module) &&
            module != nullptr)
        {
            char line[kPathLength + 128];
            char moduleName[kPathLength] = {};
            GetModuleFileNameA(module, moduleName, static_cast<DWORD>(sizeof(moduleName) - 1));
            _snprintf_s(line, sizeof(line), _TRUNCATE, "in %s + 0x%llX\r\n", moduleName,
                        static_cast<unsigned long long>(static_cast<char*>(address) - reinterpret_cast<char*>(module)));
            WriteText(text, line);
        }
    }

    // What the machine is, and where the log and the dump are.
    void WriteFacts(HANDLE text)
    {
        char line[kPathLength + 128];
        for (int fact = 0; fact < kMostFacts; fact++)
        {
            if (s_factNames[fact][0] != '\0')
            {
                _snprintf_s(line, sizeof(line), _TRUNCATE, "%s: %s\r\n", s_factNames[fact], s_facts[fact]);
                WriteText(text, line);
            }
        }
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "The log: %s (kept beside this file as .log.txt once the game has started again)\r\n"
                    "The dump is beside this file (.dmp).\r\n",
                    s_logPath);
        WriteText(text, line);
    }

    void WriteDump(const wchar_t* stem, MINIDUMP_EXCEPTION_INFORMATION* information)
    {
        wchar_t path[kPathLength];
        _snwprintf_s(path, kPathLength, _TRUNCATE, L"%s.dmp", stem);
        HANDLE dump = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (dump != INVALID_HANDLE_VALUE)
        {
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump,
                              static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo |
                                                         MiniDumpWithIndirectlyReferencedMemory),
                              information, nullptr, nullptr);
            FlushFileBuffers(dump);
            CloseHandle(dump);
        }
    }

    void StemOf(const wchar_t* kind, const SYSTEMTIME& now, wchar_t* outStem)
    {
        _snwprintf_s(outStem, kPathLength, _TRUNCATE, L"%s\\%s-%04u%02u%02u-%02u%02u%02u-%lu", s_folder, kind, now.wYear,
                     now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
    }

    LONG WINAPI WriteReport(EXCEPTION_POINTERS* exception)
    {
        if (InterlockedExchange(&s_isWriting, 1) != 0)
        {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        SYSTEMTIME now;
        GetSystemTime(&now);
        wchar_t stem[kPathLength];
        StemOf(L"crash", now, stem);
        wchar_t path[kPathLength];

        // The words first: they are written whatever becomes of the dump.
        const DWORD code = (exception != nullptr && exception->ExceptionRecord != nullptr)
                               ? exception->ExceptionRecord->ExceptionCode
                               : 0;
        void* address = (exception != nullptr && exception->ExceptionRecord != nullptr)
                            ? exception->ExceptionRecord->ExceptionAddress
                            : nullptr;
        _snwprintf_s(path, kPathLength, _TRUNCATE, L"%s.txt", stem);
        HANDLE text = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (text != INVALID_HANDLE_VALUE)
        {
            char line[kPathLength + 128];
            WriteHeading(text, now, GetCurrentThreadId());
            _snprintf_s(line, sizeof(line), _TRUNCATE, "%s (0x%08lX) at %p\r\n", NameOf(code), code, address);
            WriteText(text, line);
            WriteModule(text, address);
            if (code == EXCEPTION_ACCESS_VIOLATION && exception->ExceptionRecord->NumberParameters >= 2)
            {
                _snprintf_s(line, sizeof(line), _TRUNCATE, "%s address 0x%llX\r\n",
                            exception->ExceptionRecord->ExceptionInformation[0] == 0 ? "reading" : "writing",
                            static_cast<unsigned long long>(exception->ExceptionRecord->ExceptionInformation[1]));
                WriteText(text, line);
            }
            WriteFacts(text);
            FlushFileBuffers(text);
            // Last, since it runs the exception's own code: whatever becomes
            // of it, the words above are written.
            if (code == 0xE06D7363)
            {
                char words[kWordsLength] = {};
                WordsOfException(*exception->ExceptionRecord, words, sizeof(words));
                WriteText(text, words);
                FlushFileBuffers(text);
            }
            CloseHandle(text);
        }

        MINIDUMP_EXCEPTION_INFORMATION information;
        information.ThreadId = GetCurrentThreadId();
        information.ExceptionPointers = exception;
        information.ClientPointers = FALSE;
        WriteDump(stem, exception != nullptr ? &information : nullptr);
        // On to whatever would have happened: the system's own handling,
        // which ends the process.
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // The watcher of the frames, and what the main thread tells it.
    constexpr int kMostHangReports = 2;
    constexpr DWORD kLookEveryMilliseconds = 500;
    std::thread s_watcher;
    HANDLE s_stopWatching = nullptr;
    HANDLE s_watchedThread = nullptr;
    DWORD s_watchedThreadId = 0;
    HWND s_watchedWindow = nullptr;
    int s_hangSeconds = 0;
    std::atomic<unsigned long long> s_frames{0};
    std::vector<std::wstring> s_hangStems;

    // Where the main thread stands, as a crash's report says where it fell.
    void WriteHangReport()
    {
        SYSTEMTIME now;
        GetSystemTime(&now);
        wchar_t stem[kPathLength];
        StemOf(L"hang", now, stem);
        void* address = nullptr;
        if (SuspendThread(s_watchedThread) != static_cast<DWORD>(-1))
        {
            CONTEXT context = {};
            context.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(s_watchedThread, &context))
            {
#if defined(_M_X64)
                address = reinterpret_cast<void*>(context.Rip);
#endif
            }
            ResumeThread(s_watchedThread);
        }
        wchar_t path[kPathLength];
        _snwprintf_s(path, kPathLength, _TRUNCATE, L"%s.txt", stem);
        HANDLE text = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (text != INVALID_HANDLE_VALUE)
        {
            WriteHeading(text, now, s_watchedThreadId);
            char line[256];
            _snprintf_s(line, sizeof(line), _TRUNCATE, "no frame drawn for %d seconds; the main thread is at %p\r\n",
                        s_hangSeconds, address);
            WriteText(text, line);
            WriteModule(text, address);
            WriteFacts(text);
            FlushFileBuffers(text);
            CloseHandle(text);
        }
        WriteDump(stem, nullptr);
        s_hangStems.push_back(stem);
    }

    void WatchTheFrames()
    {
        unsigned long long seen = 0;
        int looksStill = 0;
        bool isWritten = false;
        while (WaitForSingleObject(s_stopWatching, kLookEveryMilliseconds) == WAIT_TIMEOUT)
        {
            const unsigned long long frames = s_frames.load(std::memory_order_relaxed);
            if (frames != seen || frames == 0)
            {
                seen = frames;
                looksStill = 0;
                isWritten = false;
                continue;
            }
            // Looks of its own counted, not the clock: a machine that slept is
            // not a game that hung.
            looksStill++;
            const bool isLong = looksStill * static_cast<int>(kLookEveryMilliseconds) >= s_hangSeconds * 1000;
            if (!isLong || isWritten || static_cast<int>(s_hangStems.size()) >= kMostHangReports || IsDebuggerPresent())
            {
                continue;
            }
            DWORD_PTR answer = 0;
            if (s_watchedWindow != nullptr &&
                SendMessageTimeoutW(s_watchedWindow, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &answer) != 0)
            {
                looksStill = 0;
                continue;
            }
            WriteHangReport();
            isWritten = true;
        }
    }

    // What is not an exception is made one, so that the filter above writes
    // its report with the stack that led here.
    void RaiseFor(DWORD code)
    {
        __try
        {
            RaiseException(code, EXCEPTION_NONCONTINUABLE, 0, nullptr);
        }
        __except (WriteReport(GetExceptionInformation()), EXCEPTION_EXECUTE_HANDLER)
        {
        }
        TerminateProcess(GetCurrentProcess(), 3);
    }

    void OnAbort(int)
    {
        RaiseFor(kAbortCode);
    }

    void OnPureCall()
    {
        RaiseFor(kPureCallCode);
    }

    void OnInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t)
    {
        RaiseFor(kInvalidParameterCode);
    }
#endif
}

void CrashReports::Install(const std::string& folder, const std::string& application, const std::string& version,
                           const std::string& logPath)
{
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::u8path(folder), error);
    // The newest few are kept; a game that crashes at every start must not
    // fill a disk.
    std::vector<std::string> reports = List(folder);
    for (size_t index = static_cast<size_t>(KeptReports); index < reports.size(); index++)
    {
        std::filesystem::path text = std::filesystem::u8path(reports[index]);
        std::filesystem::path dump = text;
        dump.replace_extension(".dmp");
        std::filesystem::path log = text;
        log.replace_extension(kKeptLogEnding);
        // ReportSender's mark of one that arrived.
        std::filesystem::path sent = text;
        sent.replace_extension(".sent");
        std::filesystem::remove(sent, error);
        std::filesystem::remove(text, error);
        std::filesystem::remove(dump, error);
        std::filesystem::remove(log, error);
    }
#ifdef _WIN32
    const std::wstring wideFolder = std::filesystem::u8path(folder).wstring();
    wcsncpy_s(s_folder, kPathLength, wideFolder.c_str(), _TRUNCATE);
    strncpy_s(s_application, kWordsLength, application.c_str(), _TRUNCATE);
    strncpy_s(s_version, kWordsLength, version.c_str(), _TRUNCATE);
    strncpy_s(s_logPath, kPathLength, logPath.c_str(), _TRUNCATE);
    ULONG stackForReport = kStackForReport;
    SetThreadStackGuarantee(&stackForReport);
    SetUnhandledExceptionFilter(WriteReport);
    // An abort (an uncaught C++ exception ends in one), a pure call and an
    // invalid parameter end the process without an exception: each raises
    // one. The abort's own message box and report are not asked for.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    std::signal(SIGABRT, OnAbort);
    _set_purecall_handler(OnPureCall);
    _set_invalid_parameter_handler(OnInvalidParameter);
#else
    (void)application;
    (void)version;
    (void)logPath;
#endif
}

void CrashReports::NoteFact(const std::string& name, const std::string& value)
{
#ifdef _WIN32
    for (int fact = 0; fact < kMostFacts; fact++)
    {
        if (s_factNames[fact][0] == '\0' || name == s_factNames[fact])
        {
            strncpy_s(s_facts[fact], kWordsLength, value.c_str(), _TRUNCATE);
            strncpy_s(s_factNames[fact], sizeof(s_factNames[fact]), name.c_str(), _TRUNCATE);
            return;
        }
    }
#else
    (void)name;
    (void)value;
#endif
}

std::vector<std::string> CrashReports::Facts()
{
    std::vector<std::string> facts;
#ifdef _WIN32
    for (int fact = 0; fact < kMostFacts && s_factNames[fact][0] != '\0'; fact++)
    {
        facts.push_back(std::string(s_factNames[fact]) + ": " + s_facts[fact]);
    }
#endif
    return facts;
}

void CrashReports::WatchFrames(void* window, int seconds)
{
#ifdef _WIN32
    if (s_watcher.joinable() || s_folder[0] == L'\0')
    {
        return;
    }
    s_watchedWindow = static_cast<HWND>(window);
    s_hangSeconds = seconds;
    s_watchedThreadId = GetCurrentThreadId();
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_watchedThread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    s_stopWatching = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    s_frames.store(0, std::memory_order_relaxed);
    s_watcher = std::thread(WatchTheFrames);
#else
    (void)window;
    (void)seconds;
#endif
}

void CrashReports::NoteFrame()
{
#ifdef _WIN32
    s_frames.fetch_add(1, std::memory_order_relaxed);
#endif
}

void CrashReports::StopWatching()
{
#ifdef _WIN32
    if (!s_watcher.joinable())
    {
        return;
    }
    SetEvent(s_stopWatching);
    s_watcher.join();
    CloseHandle(s_stopWatching);
    CloseHandle(s_watchedThread);
    s_stopWatching = nullptr;
    s_watchedThread = nullptr;
    for (const std::wstring& stem : s_hangStems)
    {
        const std::wstring wentOn = stem + std::filesystem::u8path(kWentOnEnding).wstring();
        std::error_code error;
        std::filesystem::rename(stem + L".txt", wentOn + L".txt", error);
        std::filesystem::rename(stem + L".dmp", wentOn + L".dmp", error);
    }
    s_hangStems.clear();
#endif
}

bool CrashReports::KeepLogOfLast(const std::string& folder, const std::string& previousLogPath)
{
    const std::vector<std::string> reports = List(folder);
    if (reports.empty() || reports.front().find(kWentOnEnding) != std::string::npos)
    {
        return false;
    }
    std::error_code error;
    const std::filesystem::path report = std::filesystem::u8path(reports.front());
    std::filesystem::path kept = report;
    kept.replace_extension(kKeptLogEnding);
    const std::filesystem::path log = std::filesystem::u8path(previousLogPath);
    if (std::filesystem::exists(kept, error) || !std::filesystem::is_regular_file(log, error))
    {
        return false;
    }
    const std::filesystem::file_time_type reportTime = std::filesystem::last_write_time(report, error);
    if (error)
    {
        return false;
    }
    const std::filesystem::file_time_type logTime = std::filesystem::last_write_time(log, error);
    if (error)
    {
        return false;
    }
    const auto apart = (reportTime > logTime) ? reportTime - logTime : logTime - reportTime;
    if (apart > std::chrono::minutes(10))
    {
        return false;
    }
    LastRunsReport() = reports.front();
    return std::filesystem::copy_file(log, kept, std::filesystem::copy_options::overwrite_existing, error) && !error;
}

bool CrashReports::DiedStarting(const std::string& reportPath)
{
    std::ifstream report(std::filesystem::u8path(reportPath));
    for (std::string line; std::getline(report, line);)
    {
        if (line.compare(0, 15, "Stage: starting") == 0)
        {
            return true;
        }
    }
    return false;
}

const std::string& CrashReports::ReportOfLastRun()
{
    return LastRunsReport();
}

std::vector<std::string> CrashReports::List(const std::string& folder)
{
    std::vector<std::string> reports;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(std::filesystem::u8path(folder), error), end; !error && entry != end;
         entry.increment(error))
    {
        if (entry->is_regular_file(error) && IsReportText(entry->path()))
        {
            reports.push_back(entry->path().u8string());
        }
    }
    // The name holds the date and the time after its kind, so the names in
    // order of those are the reports in order.
    auto when = [](const std::string& report)
    {
        const std::string name = std::filesystem::u8path(report).filename().u8string();
        return name.substr(name.find('-'));
    };
    std::sort(reports.begin(), reports.end(), [&when](const std::string& first, const std::string& second)
    {
        return when(first) > when(second);
    });
    return reports;
}

void CrashReports::FaultForTest()
{
    volatile int* nowhere = nullptr;
    *nowhere = 1;
    // Not reached: the write above faults.
    std::abort();
}
