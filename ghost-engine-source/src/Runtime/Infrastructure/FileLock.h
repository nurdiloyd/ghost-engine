#pragma once

#include "Infrastructure/GhostApi.h"

#include <string>

// A lock several processes take in turn, held on a file (editor-tabs.md M1):
// what a std::mutex is to one process's threads, for the editors that share
// a data folder. The file itself holds nothing and stays where it is; the
// lock is the system's (LockFileEx on Windows, flock elsewhere), so it goes
// with the process that held it however that process ends, and a crashed
// editor never leaves its siblings locked out.
//
// Two FileLocks on one path are two holders even within one process, so a
// thread waits on another's as it would on a sibling's. One FileLock is used
// by one thread at a time.
class GHOST_API FileLock
{
public:
    // The lock on `path`, not yet taken. Its folder is made when it is.
    explicit FileLock(const std::string& path);
    ~FileLock();

    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

    // Takes it, waiting for whoever holds it for up to `timeoutMilliseconds`
    // (negative: as long as it takes). False when it was not taken in time or
    // the file cannot be opened: the caller goes on as it would have without
    // a lock, or refuses, as it says.
    bool Lock(int timeoutMilliseconds = 5000);
    // Takes it only if nobody holds it now.
    bool TryLock();
    void Unlock();
    bool IsHeld() const { return isHeld; }

    const std::string& Path() const { return path; }

private:
    bool Open();
    bool Take(bool isWaiting);

    std::string path;
    bool isHeld = false;
#ifdef _WIN32
    void* handle = nullptr;
#else
    int descriptor = -1;
#endif
};

// A FileLock taken for a scope, as std::lock_guard takes a mutex.
class FileLockGuard
{
public:
    explicit FileLockGuard(FileLock& lock, int timeoutMilliseconds = 5000) : lock(lock)
    {
        isHeld = lock.Lock(timeoutMilliseconds);
    }
    ~FileLockGuard()
    {
        if (isHeld)
        {
            lock.Unlock();
        }
    }
    FileLockGuard(const FileLockGuard&) = delete;
    FileLockGuard& operator=(const FileLockGuard&) = delete;
    bool IsHeld() const { return isHeld; }

private:
    FileLock& lock;
    bool isHeld = false;
};
