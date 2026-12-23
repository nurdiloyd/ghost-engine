#include "Infrastructure/CrashReports.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <system_error>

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

    std::string& LastRunsReport()
    {
        static std::string path;
        return path;
    }

    bool IsReportText(const std::filesystem::path& path)
    {
        const std::string name = path.filename().string();
        return name.rfind("crash-", 0) == 0 && path.extension() == ".txt" &&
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

    LONG WINAPI WriteReport(EXCEPTION_POINTERS* exception)
    {
        if (InterlockedExchange(&s_isWriting, 1) != 0)
        {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        SYSTEMTIME now;
        GetSystemTime(&now);
        wchar_t stem[kPathLength];
        _snwprintf_s(stem, kPathLength, _TRUNCATE, L"%s\\crash-%04u%02u%02u-%02u%02u%02u-%lu", s_folder, now.wYear,
                     now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());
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
            _snprintf_s(line, sizeof(line), _TRUNCATE, "%s %s\r\n", s_application, s_version);
            WriteText(text, line);
            _snprintf_s(line, sizeof(line), _TRUNCATE, "%04u-%02u-%02u %02u:%02u:%02u UTC, process %lu, thread %lu\r\n",
                        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(),
                        GetCurrentThreadId());
            WriteText(text, line);
            _snprintf_s(line, sizeof(line), _TRUNCATE, "%s (0x%08lX) at %p\r\n", NameOf(code), code, address);
            WriteText(text, line);
            // The module the address is in, and how far into it: with the
            // build's map or .pdb that is a function and a line.
            HMODULE module = nullptr;
            if (address != nullptr &&
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   static_cast<LPCWSTR>(address), &module) &&
                module != nullptr)
            {
                char moduleName[kPathLength] = {};
                GetModuleFileNameA(module, moduleName, static_cast<DWORD>(sizeof(moduleName) - 1));
                _snprintf_s(line, sizeof(line), _TRUNCATE, "in %s + 0x%llX\r\n", moduleName,
                            static_cast<unsigned long long>(static_cast<char*>(address) -
                                                            reinterpret_cast<char*>(module)));
                WriteText(text, line);
            }
            if (code == EXCEPTION_ACCESS_VIOLATION && exception->ExceptionRecord->NumberParameters >= 2)
            {
                _snprintf_s(line, sizeof(line), _TRUNCATE, "%s address 0x%llX\r\n",
                            exception->ExceptionRecord->ExceptionInformation[0] == 0 ? "reading" : "writing",
                            static_cast<unsigned long long>(exception->ExceptionRecord->ExceptionInformation[1]));
                WriteText(text, line);
            }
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

        _snwprintf_s(path, kPathLength, _TRUNCATE, L"%s.dmp", stem);
        HANDLE dump = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (dump != INVALID_HANDLE_VALUE)
        {
            MINIDUMP_EXCEPTION_INFORMATION information;
            information.ThreadId = GetCurrentThreadId();
            information.ExceptionPointers = exception;
            information.ClientPointers = FALSE;
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump,
                              static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo |
                                                         MiniDumpWithIndirectlyReferencedMemory),
                              exception != nullptr ? &information : nullptr, nullptr, nullptr);
            FlushFileBuffers(dump);
            CloseHandle(dump);
        }
        // On to whatever would have happened: the system's own handling,
        // which ends the process.
        return EXCEPTION_CONTINUE_SEARCH;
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

bool CrashReports::KeepLogOfLast(const std::string& folder, const std::string& previousLogPath)
{
    const std::vector<std::string> reports = List(folder);
    if (reports.empty())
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
    // The name holds the date and the time, so the names in order are the
    // reports in order.
    std::sort(reports.begin(), reports.end(), [](const std::string& first, const std::string& second)
    {
        return first > second;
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
