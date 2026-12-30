// The Windows half of Process (windows-port.md D5). Compiled on Windows only;
// the engine's CMakeLists picks it in place of ProcessPosix.cpp.
//
// The argv becomes one command line by the MSVCRT rule every C and C++ program
// parses it back with, and goes to CreateProcessW with the program resolved
// beforehand, so no shell ever reads it. What is load-bearing, each for a reason
// found the hard way:
//
// - The program is resolved here, not by CreateProcessW: a bare name is looked
//   up on the PATH the child will have (SearchPathW given that PATH, which never
//   consults the current directory), and a relative path is taken against the
//   child's working directory. A script is refused: cmd.exe would parse the
//   line again, %, ! and newlines inside quotes included.
// - Only the pipe's write end and the NUL device are inherited, listed one by
//   one (PROC_THREAD_ATTRIBUTE_HANDLE_LIST). Two threads start programs at once —
//   the builder's worker and the main thread — and a child that inherited
//   the other's pipe would keep that pipe open past its own program's end.
// - The child runs in a Job Object made before it is resumed, so stopping it
//   ends everything it started (cl's link.exe too) and the pipe reaches its end;
//   ending the child alone would leave a grandchild holding the pipe open.
// - The parent closes its copy of the write end as soon as the child has it, or
//   reading would never see the end.

#include "Infrastructure/ProcessPlatform.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <vector>

struct ProcessPlatform::Running
{
    HANDLE process = nullptr;
    HANDLE readEnd = nullptr;
    HANDLE job = nullptr;
};

namespace
{
    namespace fs = std::filesystem;

    // CreateProcessW's own limit is 32,767 characters, the terminator included.
    const size_t kLongestCommandLine = 32000;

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

    std::wstring Folded(std::wstring text)
    {
        for (wchar_t& character : text)
        {
            character = static_cast<wchar_t>(std::towlower(character));
        }
        return text;
    }

    bool EndsWith(const std::wstring& text, const std::wstring& ending)
    {
        return text.size() >= ending.size() && text.compare(text.size() - ending.size(), ending.size(), ending) == 0;
    }

    // One argument as the MSVCRT parser reads it back: bare when it holds
    // nothing that would split or quote it, otherwise quoted, with the
    // backslashes before a quote — and before the closing quote — doubled.
    void AppendArgument(std::wstring& commandLine, const std::wstring& argument)
    {
        if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        {
            commandLine += argument;
            return;
        }

        commandLine += L'"';
        size_t backslashes = 0;
        for (wchar_t character : argument)
        {
            if (character == L'\\')
            {
                ++backslashes;
                continue;
            }
            if (character == L'"')
            {
                commandLine.append(backslashes * 2 + 1, L'\\');
            }
            else
            {
                commandLine.append(backslashes, L'\\');
            }
            backslashes = 0;
            commandLine += character;
        }
        commandLine.append(backslashes * 2, L'\\');
        commandLine += L'"';
    }

    // The environment the child gets: this process's, with the overrides laid
    // over it, names compared without case and the block sorted the way
    // CreateProcessW expects. Also the PATH the program is looked up on.
    std::wstring EnvironmentBlock(const Process::Command& command, std::wstring& outPath)
    {
        std::vector<std::wstring> variables;
        wchar_t* inherited = GetEnvironmentStringsW();
        for (const wchar_t* entry = inherited; entry != nullptr && *entry != L'\0'; entry += wcslen(entry) + 1)
        {
            variables.push_back(entry);
        }
        FreeEnvironmentStringsW(inherited);

        // "=C:=C:\..." entries name a drive's current directory; their name
        // starts after the first '='.
        auto nameOf = [](const std::wstring& variable)
        {
            size_t separator = variable.find(L'=', 1);
            return Folded(variable.substr(0, separator));
        };

        for (const auto& replacement : command.environmentOverrides)
        {
            std::wstring name = WideFromUtf8(replacement.first);
            std::wstring foldedName = Folded(name);
            variables.erase(std::remove_if(variables.begin(), variables.end(),
                                           [&](const std::wstring& variable)
                                           {
                                               return nameOf(variable) == foldedName;
                                           }),
                            variables.end());
            if (!replacement.second.empty())
            {
                variables.push_back(name + L"=" + WideFromUtf8(replacement.second));
            }
        }

        std::sort(variables.begin(), variables.end(),
                  [&](const std::wstring& first, const std::wstring& second)
                  {
                      return nameOf(first) < nameOf(second);
                  });

        std::wstring block;
        for (const std::wstring& variable : variables)
        {
            if (nameOf(variable) == L"path")
            {
                outPath = variable.substr(variable.find(L'=', 1) + 1);
            }
            block += variable;
            block += L'\0';
        }
        block += L'\0';
        return block;
    }

    // The file the program names, as CreateProcessW is to run it, or empty
    // with the reason.
    std::wstring ResolveProgram(const Process::Command& command, const std::wstring& path, std::string& outFailure)
    {
        std::wstring program = WideFromUtf8(command.arguments[0]);
        fs::path programPath(program);
        std::wstring resolved;

        if (programPath.has_parent_path() || programPath.has_root_name())
        {
            // A path: relative to where the child runs, not to where the
            // editor does.
            if (!programPath.is_absolute())
            {
                std::error_code error;
                fs::path base = command.workingDirectory.empty()
                                    ? fs::current_path(error)
                                    : fs::path(WideFromUtf8(command.workingDirectory));
                programPath = base / programPath;
            }
            if (!programPath.has_extension())
            {
                programPath += L".exe";
            }
            resolved = programPath.lexically_normal().wstring();
            std::error_code error;
            if (!fs::is_regular_file(resolved, error))
            {
                outFailure = command.arguments[0] + " was not found";
                return std::wstring();
            }
        }
        else
        {
            // A bare name: on the child's PATH only. With a null path
            // SearchPathW would look in the current directory first.
            if (path.empty())
            {
                outFailure = command.arguments[0] + " was not found: there is no PATH";
                return std::wstring();
            }
            std::wstring buffer(MAX_PATH, L'\0');
            DWORD length = SearchPathW(path.c_str(), program.c_str(), L".exe", static_cast<DWORD>(buffer.size()),
                                       buffer.data(), nullptr);
            if (length > buffer.size())
            {
                buffer.resize(length);
                length = SearchPathW(path.c_str(), program.c_str(), L".exe", static_cast<DWORD>(buffer.size()),
                                     buffer.data(), nullptr);
            }
            if (length == 0 || length > buffer.size())
            {
                outFailure = command.arguments[0] + " was not found on PATH";
                return std::wstring();
            }
            buffer.resize(length);
            resolved = buffer;
        }

        // What the system would run it with decides, whatever the trailing
        // dots and spaces Windows ignores in a name.
        std::wstring decisive = Folded(resolved);
        while (!decisive.empty() && (decisive.back() == L'.' || decisive.back() == L' '))
        {
            decisive.pop_back();
        }
        for (const wchar_t* script : {L".bat", L".cmd", L".ps1", L".sh"})
        {
            if (EndsWith(decisive, script))
            {
                outFailure = command.arguments[0] + " is a script; on Windows name an executable";
                return std::wstring();
            }
        }
        return resolved;
    }

    HANDLE OpenNullDevice(SECURITY_ATTRIBUTES& inheritable)
    {
        return CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
}

ProcessPlatform::Running* ProcessPlatform::Start(const Process::Command& command, std::string& outFailure)
{
    if (command.arguments.empty())
    {
        outFailure = "no program was named";
        return nullptr;
    }

    std::wstring path;
    std::wstring environment = EnvironmentBlock(command, path);
    std::wstring program = ResolveProgram(command, path, outFailure);
    if (program.empty())
    {
        return nullptr;
    }

    // argv[0] is quoted and never escaped, as the parser reads it; the rest
    // by the rule.
    std::wstring commandLine = L"\"" + program + L"\"";
    for (size_t argumentIndex = 1; argumentIndex < command.arguments.size(); ++argumentIndex)
    {
        commandLine += L' ';
        AppendArgument(commandLine, WideFromUtf8(command.arguments[argumentIndex]));
    }
    if (commandLine.size() > kLongestCommandLine)
    {
        outFailure = command.arguments[0] + ": the command line is longer than Windows accepts";
        return nullptr;
    }

    SECURITY_ATTRIBUTES inheritable = {};
    inheritable.nLength = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;

    HANDLE readEnd = nullptr;
    HANDLE writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &inheritable, 0))
    {
        outFailure = "could not open a pipe";
        return nullptr;
    }
    // Only the write end goes to the child.
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);

    HANDLE nullDevice = OpenNullDevice(inheritable);
    if (nullDevice == INVALID_HANDLE_VALUE)
    {
        CloseHandle(readEnd);
        CloseHandle(writeEnd);
        outFailure = "could not open NUL";
        return nullptr;
    }

    // Exactly these handles are inherited, each listed once.
    HANDLE inheritedHandles[2] = {writeEnd, nullDevice};
    SIZE_T attributeListSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeListSize);
    std::vector<unsigned char> attributeListStorage(attributeListSize);
    auto attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeListStorage.data());
    bool attributesReady = InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeListSize) &&
                           UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                     inheritedHandles, sizeof(inheritedHandles), nullptr, nullptr);
    if (!attributesReady)
    {
        CloseHandle(readEnd);
        CloseHandle(writeEnd);
        CloseHandle(nullDevice);
        outFailure = "could not restrict the handles a child inherits";
        return nullptr;
    }

    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = nullDevice;
    startup.StartupInfo.hStdOutput = writeEnd;
    startup.StartupInfo.hStdError = command.readsStandardError ? writeEnd : nullDevice;
    startup.lpAttributeList = attributeList;

    std::wstring workingDirectory = WideFromUtf8(command.workingDirectory);
    PROCESS_INFORMATION processInformation = {};
    BOOL started = CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT |
                                      CREATE_UNICODE_ENVIRONMENT,
                                  environment.data(), workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
                                  &startup.StartupInfo, &processInformation);
    DWORD startError = GetLastError();
    DeleteProcThreadAttributeList(attributeList);

    // The child has its copies now; the parent's must go, or the pipe never ends.
    CloseHandle(writeEnd);
    CloseHandle(nullDevice);

    if (!started)
    {
        CloseHandle(readEnd);
        outFailure = command.arguments[0] + " could not be started (error " + std::to_string(startError) + ")";
        return nullptr;
    }

    // Into a job before it runs a single instruction, so everything it starts
    // is in it too. Should the system refuse (an old one, a job that forbids
    // nesting), the child still runs, and is stopped on its own.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        if (!AssignProcessToJobObject(job, processInformation.hProcess))
        {
            CloseHandle(job);
            job = nullptr;
        }
    }
    ResumeThread(processInformation.hThread);
    CloseHandle(processInformation.hThread);

    Running* running = new Running();
    running->process = processInformation.hProcess;
    running->readEnd = readEnd;
    running->job = job;
    if (command.onStarted)
    {
        command.onStarted(static_cast<long>(processInformation.dwProcessId));
    }
    return running;
}

long ProcessPlatform::StartFree(const Process::Command& command, std::string& outFailure)
{
    if (command.arguments.empty())
    {
        outFailure = "no program was named";
        return 0;
    }

    std::wstring path;
    std::wstring environment = EnvironmentBlock(command, path);
    std::wstring program = ResolveProgram(command, path, outFailure);
    if (program.empty())
    {
        return 0;
    }
    std::wstring commandLine = L"\"" + program + L"\"";
    for (size_t argumentIndex = 1; argumentIndex < command.arguments.size(); ++argumentIndex)
    {
        commandLine += L' ';
        AppendArgument(commandLine, WideFromUtf8(command.arguments[argumentIndex]));
    }
    if (commandLine.size() > kLongestCommandLine)
    {
        outFailure = command.arguments[0] + ": the command line is longer than Windows accepts";
        return 0;
    }

    // No handle of this process's goes with it, and out of whatever job this
    // process is in where that job lets it go, so that closing this one (or
    // the job of whoever started this one) does not end it. Where the job
    // forbids it, it is started in that job all the same.
    std::wstring workingDirectory = WideFromUtf8(command.workingDirectory);
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION processInformation = {};
    DWORD flags = CREATE_UNICODE_ENVIRONMENT | CREATE_NEW_PROCESS_GROUP;
    BOOL started = CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                  flags | CREATE_BREAKAWAY_FROM_JOB, environment.data(),
                                  workingDirectory.empty() ? nullptr : workingDirectory.c_str(), &startup,
                                  &processInformation);
    if (!started && GetLastError() == ERROR_ACCESS_DENIED)
    {
        started = CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, flags,
                                 environment.data(), workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
                                 &startup, &processInformation);
    }
    if (!started)
    {
        outFailure = command.arguments[0] + " could not be started (error " + std::to_string(GetLastError()) + ")";
        return 0;
    }
    CloseHandle(processInformation.hThread);
    CloseHandle(processInformation.hProcess);
    return static_cast<long>(processInformation.dwProcessId);
}

void ProcessPlatform::ReapFreeProcesses()
{
}

void ProcessPlatform::ReadToEnd(Running& running, const std::function<void(const char* bytes, size_t count)>& onBytes)
{
    char buffer[4096];
    while (true)
    {
        DWORD bytesRead = 0;
        if (!ReadFile(running.readEnd, buffer, sizeof(buffer), &bytesRead, nullptr) || bytesRead == 0)
        {
            break;
        }
        onBytes(buffer, static_cast<size_t>(bytesRead));
    }
    CloseHandle(running.readEnd);
    running.readEnd = nullptr;
}

void ProcessPlatform::Stop(Running& running)
{
    if (running.job != nullptr)
    {
        TerminateJobObject(running.job, 1);
    }
    else
    {
        TerminateProcess(running.process, 1);
    }
}

void ProcessPlatform::WaitForExit(Running& running)
{
    // The open handle is what keeps the id from being given again.
    WaitForSingleObject(running.process, INFINITE);
}

int ProcessPlatform::Finish(Running* running)
{
    WaitForSingleObject(running->process, INFINITE);
    DWORD exitCode = 0;
    bool known = GetExitCodeProcess(running->process, &exitCode) != 0;
    CloseHandle(running->process);
    if (running->readEnd != nullptr)
    {
        CloseHandle(running->readEnd);
    }
    // Closing the job ends whatever the program left running behind it.
    if (running->job != nullptr)
    {
        CloseHandle(running->job);
    }
    delete running;

    // An NTSTATUS such as 0xC0000005 is a crash, not an exit.
    if (!known || exitCode >= 0xC0000000)
    {
        return -1;
    }
    return static_cast<int>(exitCode);
}
