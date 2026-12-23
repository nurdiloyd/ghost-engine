#include "Infrastructure/SaveFiles.h"
#include "Infrastructure/ExecutablePath.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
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
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace
{
    namespace fs = std::filesystem;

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

    std::string LastError(const char* what)
    {
        return std::string(what) + " failed (error " + std::to_string(GetLastError()) + ")";
    }

    // The bytes into a new file, flushed to the disk before it is closed.
    bool WriteFlushed(const std::string& path, const std::string& bytes, std::string& outError)
    {
        HANDLE file = CreateFileW(WideFromUtf8(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            outError = LastError("CreateFileW");
            return false;
        }
        size_t written = 0;
        while (written < bytes.size())
        {
            DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - written, 1u << 30));
            DWORD done = 0;
            if (!WriteFile(file, bytes.data() + written, chunk, &done, nullptr) || done == 0)
            {
                outError = LastError("WriteFile");
                CloseHandle(file);
                return false;
            }
            written += done;
        }
        if (!FlushFileBuffers(file))
        {
            outError = LastError("FlushFileBuffers");
            CloseHandle(file);
            return false;
        }
        CloseHandle(file);
        return true;
    }

    // A file another process has open without FILE_SHARE_DELETE (a reader
    // that is not SaveFiles::Read, Windows Defender scanning it) cannot be
    // replaced until it lets go, which is a moment: so the rename is tried
    // for up to a second before it counts as failed (editor-tabs.md M1). A
    // file marked read-only is refused with the same error and stays so: that
    // one is not waited for.
    bool Replace(const std::string& from, const std::string& to, std::string& outError)
    {
        std::wstring fromWide = WideFromUtf8(from);
        std::wstring toWide = WideFromUtf8(to);
        for (int attempt = 0; attempt < 50; attempt++)
        {
            if (MoveFileExW(fromWide.c_str(), toWide.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                return true;
            }
            DWORD failure = GetLastError();
            DWORD attributes = GetFileAttributesW(toWide.c_str());
            bool isReadOnly = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;
            if ((failure != ERROR_ACCESS_DENIED && failure != ERROR_SHARING_VIOLATION) || isReadOnly)
            {
                SetLastError(failure);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        outError = LastError("MoveFileExW");
        return false;
    }

    // Read with every share, deleting included, so a reader never stands in
    // the way of a writer's rename over the file.
    bool ReadShared(const std::string& path, std::string& outBytes)
    {
        HANDLE file = CreateFileW(WideFromUtf8(path).c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        outBytes.clear();
        char buffer[65536];
        DWORD done = 0;
        bool isRead = true;
        while (true)
        {
            if (!ReadFile(file, buffer, sizeof(buffer), &done, nullptr))
            {
                isRead = false;
                break;
            }
            if (done == 0)
            {
                break;
            }
            outBytes.append(buffer, done);
        }
        CloseHandle(file);
        return isRead;
    }

    // `path` kept as `backup` too, without moving it: a hard link, or a copy
    // where the disk has none.
    bool KeepAs(const std::string& path, const std::string& backup)
    {
        DeleteFileW(WideFromUtf8(backup).c_str());
        if (CreateHardLinkW(WideFromUtf8(backup).c_str(), WideFromUtf8(path).c_str(), nullptr))
        {
            return true;
        }
        return CopyFileW(WideFromUtf8(path).c_str(), WideFromUtf8(backup).c_str(), FALSE) != 0;
    }

    void FlushFolder(const std::string&)
    {
        // MOVEFILE_WRITE_THROUGH has the rename on the disk when it returns.
    }
#else
    std::string LastError(const char* what)
    {
        return std::string(what) + " failed: " + std::strerror(errno);
    }

    // Flushed through the drive's own cache where the system can (Apple's
    // F_FULLFSYNC), else as far as fsync goes.
    bool FlushDescriptor(int descriptor)
    {
#ifdef F_FULLFSYNC
        if (fcntl(descriptor, F_FULLFSYNC) == 0)
        {
            return true;
        }
#endif
        return fsync(descriptor) == 0;
    }

    // The bytes into a new file, flushed to the disk before it is closed.
    bool WriteFlushed(const std::string& path, const std::string& bytes, std::string& outError)
    {
        int descriptor = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (descriptor < 0)
        {
            outError = LastError("open");
            return false;
        }
        size_t written = 0;
        while (written < bytes.size())
        {
            ssize_t done = write(descriptor, bytes.data() + written, bytes.size() - written);
            if (done < 0 && errno == EINTR)
            {
                continue;
            }
            if (done <= 0)
            {
                outError = LastError("write");
                close(descriptor);
                return false;
            }
            written += static_cast<size_t>(done);
        }
        if (!FlushDescriptor(descriptor))
        {
            outError = LastError("fsync");
            close(descriptor);
            return false;
        }
        if (close(descriptor) != 0)
        {
            outError = LastError("close");
            return false;
        }
        return true;
    }

    bool Replace(const std::string& from, const std::string& to, std::string& outError)
    {
        if (rename(from.c_str(), to.c_str()) != 0)
        {
            outError = LastError("rename");
            return false;
        }
        return true;
    }

    // `path` kept as `backup` too, without moving it: a hard link, or a copy
    // where the disk has none.
    bool KeepAs(const std::string& path, const std::string& backup)
    {
        unlink(backup.c_str());
        if (link(path.c_str(), backup.c_str()) == 0)
        {
            return true;
        }
        std::error_code error;
        return fs::copy_file(path, backup, fs::copy_options::overwrite_existing, error);
    }

    // A rename is on the disk once its folder is.
    void FlushFolder(const std::string& folder)
    {
        int descriptor = open(folder.c_str(), O_RDONLY | O_CLOEXEC);
        if (descriptor >= 0)
        {
            FlushDescriptor(descriptor);
            close(descriptor);
        }
    }
#endif
}

namespace SaveFiles
{
    std::string BackupPath(const std::string& path, int index)
    {
        return path + "." + std::to_string(index);
    }

    bool Read(const std::string& path, std::string& outBytes)
    {
#ifdef _WIN32
        return ReadShared(path, outBytes);
#else
        std::ifstream file(fs::u8path(path), std::ios::binary);
        if (!file)
        {
            return false;
        }
        outBytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        return !file.bad();
#endif
    }

    bool WriteAtomically(const std::string& path, const std::string& bytes, int backups, std::string& outError)
    {
        fs::path target = fs::u8path(path);
        std::string folder = target.parent_path().u8string();
        std::error_code error;
        if (!folder.empty())
        {
            fs::create_directories(target.parent_path(), error);
            if (error)
            {
                outError = "Could not make " + folder + ": " + error.message();
                return false;
            }
        }

        // Whole and on the disk, and read back as written, before anything
        // the reader could see changes.
        // A name of this writer's own, so two processes (or two threads)
        // writing one path never write into each other's temporary.
        static std::atomic<unsigned> writeCount{0};
        const std::string writing =
            path + ".writing-" + std::to_string(ProcessId()) + "-" + std::to_string(writeCount.fetch_add(1));
        if (!WriteFlushed(writing, bytes, outError))
        {
            fs::remove(fs::u8path(writing), error);
            return false;
        }
        std::string readBack;
        if (!Read(writing, readBack) || readBack != bytes)
        {
            outError = "What was written to " + writing + " did not read back the same.";
            fs::remove(fs::u8path(writing), error);
            return false;
        }

        // The backups each one older, then the file as it is now kept as the
        // newest of them; the file itself is never missing on the way.
        if (backups > 0 && fs::exists(target, error))
        {
            for (int index = backups - 1; index >= 1; index--)
            {
                std::string older = BackupPath(path, index);
                if (fs::exists(fs::u8path(older), error))
                {
                    std::string ignored;
                    Replace(older, BackupPath(path, index + 1), ignored);
                }
            }
            KeepAs(path, BackupPath(path, 1));
        }

        if (!Replace(writing, path, outError))
        {
            fs::remove(fs::u8path(writing), error);
            return false;
        }
        FlushFolder(folder.empty() ? std::string(".") : folder);
        return true;
    }

    int ReadNewestValid(const std::string& path, int backups, const std::function<bool(const std::string&)>& isValid,
                        std::string& outBytes)
    {
        for (int index = 0; index <= backups; index++)
        {
            std::string candidate = (index == 0) ? path : BackupPath(path, index);
            std::string bytes;
            if (Read(candidate, bytes) && (!isValid || isValid(bytes)))
            {
                outBytes = std::move(bytes);
                return index;
            }
        }
        outBytes.clear();
        return -1;
    }
}
