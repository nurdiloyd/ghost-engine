#include "Infrastructure/FileLock.h"

#include <chrono>
#include <filesystem>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace
{
#ifdef _WIN32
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
#endif
}

FileLock::FileLock(const std::string& path) : path(path)
{
}

FileLock::~FileLock()
{
    Unlock();
#ifdef _WIN32
    if (handle != nullptr)
    {
        CloseHandle(static_cast<HANDLE>(handle));
        handle = nullptr;
    }
#else
    if (descriptor >= 0)
    {
        close(descriptor);
        descriptor = -1;
    }
#endif
}

bool FileLock::Open()
{
#ifdef _WIN32
    if (handle != nullptr)
    {
        return true;
    }
#else
    if (descriptor >= 0)
    {
        return true;
    }
#endif
    std::error_code error;
    std::filesystem::path lockPath = std::filesystem::u8path(path);
    if (lockPath.has_parent_path())
    {
        std::filesystem::create_directories(lockPath.parent_path(), error);
    }
#ifdef _WIN32
    // Shared every way: the lock is LockFileEx's, never the open's, so a
    // sibling can always open the file to wait on it.
    HANDLE opened = CreateFileW(WideFromUtf8(path).c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (opened == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    handle = opened;
    return true;
#else
    descriptor = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    return descriptor >= 0;
#endif
}

bool FileLock::Take(bool isWaiting)
{
#ifdef _WIN32
    OVERLAPPED overlapped = {};
    DWORD flags = LOCKFILE_EXCLUSIVE_LOCK | (isWaiting ? 0 : LOCKFILE_FAIL_IMMEDIATELY);
    return LockFileEx(static_cast<HANDLE>(handle), flags, 0, 1, 0, &overlapped) != 0;
#else
    int operation = LOCK_EX | (isWaiting ? 0 : LOCK_NB);
    while (flock(descriptor, operation) != 0)
    {
        if (errno != EINTR)
        {
            return false;
        }
    }
    return true;
#endif
}

bool FileLock::Lock(int timeoutMilliseconds)
{
    if (isHeld)
    {
        return true;
    }
    if (!Open())
    {
        return false;
    }
    if (timeoutMilliseconds < 0)
    {
        isHeld = Take(true);
        return isHeld;
    }
    // Asked again and again rather than waited on: a wait the system gives
    // cannot be given up after a time, and a sibling that hangs holding the
    // lock must not hang this process too.
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
    while (true)
    {
        if (Take(false))
        {
            isHeld = true;
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

bool FileLock::TryLock()
{
    if (isHeld)
    {
        return true;
    }
    if (!Open())
    {
        return false;
    }
    isHeld = Take(false);
    return isHeld;
}

void FileLock::Unlock()
{
    if (!isHeld)
    {
        return;
    }
#ifdef _WIN32
    OVERLAPPED overlapped = {};
    UnlockFileEx(static_cast<HANDLE>(handle), 0, 1, 0, &overlapped);
#else
    flock(descriptor, LOCK_UN);
#endif
    isHeld = false;
}
