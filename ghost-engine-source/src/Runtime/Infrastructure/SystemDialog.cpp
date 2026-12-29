#include "Infrastructure/SystemDialog.h"

#include "Contexts/Services/LogService.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#endif

namespace
{
    std::string& DialogTitle()
    {
        static std::string title = "Ghost Engine";
        return title;
    }

    bool g_isSilent = false;

#ifdef _WIN32
    std::wstring Wide(const std::string& text)
    {
        const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
        if (length <= 1)
        {
            return std::wstring();
        }
        std::wstring wide(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), length);
        wide.resize(static_cast<size_t>(length) - 1);
        return wide;
    }

    int Show(const std::string& text, UINT style)
    {
        return MessageBoxW(nullptr, Wide(text).c_str(), Wide(DialogTitle()).c_str(),
                           style | MB_SETFOREGROUND | MB_TASKMODAL);
    }
#endif
}

void SystemDialog::UseTitle(const std::string& title)
{
    if (!title.empty())
    {
        DialogTitle() = title;
    }
}

const std::string& SystemDialog::Title()
{
    return DialogTitle();
}

void SystemDialog::SayNothing()
{
    g_isSilent = true;
}

void SystemDialog::Tell(const std::string& text)
{
    LogService::Error("[SystemDialog] " + text);
#ifdef _WIN32
    if (!g_isSilent)
    {
        Show(text, MB_OK | MB_ICONERROR);
    }
#endif
}

void SystemDialog::Inform(const std::string& text)
{
    LogService::Log("[SystemDialog] " + text);
#ifdef _WIN32
    if (!g_isSilent)
    {
        Show(text, MB_OK | MB_ICONINFORMATION);
    }
#endif
}

bool SystemDialog::Ask(const std::string& text)
{
    LogService::Error("[SystemDialog] " + text);
#ifdef _WIN32
    return !g_isSilent && Show(text, MB_YESNO | MB_ICONERROR) == IDYES;
#else
    return false;
#endif
}

bool SystemDialog::AskToRetry(const std::string& text)
{
    LogService::Error("[SystemDialog] " + text);
#ifdef _WIN32
    return !g_isSilent && Show(text, MB_RETRYCANCEL | MB_ICONWARNING) == IDRETRY;
#else
    return false;
#endif
}

bool SystemDialog::OpenFolder(const std::string& folder)
{
    LogService::Log("[SystemDialog] Opening " + folder);
#ifdef _WIN32
    // An answer over 32 is a success, as ShellExecute's always was.
    return !g_isSilent && reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", Wide(folder).c_str(), nullptr, nullptr,
                                                                  SW_SHOWNORMAL)) > 32;
#else
    return false;
#endif
}
