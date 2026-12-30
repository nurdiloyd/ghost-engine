#include "AccountSaves.h"

#include "Contexts/Services/LogService.h"

#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
    // Steam's own mark in every folder its Cloud looks into.
    constexpr const char* SteamCloudMark = "steam_autocloud.vdf";

    // The files right inside a folder, but for Steam's mark. An unreadable
    // folder is not an empty one: false then.
    bool ListFiles(const std::filesystem::path& folder, std::vector<std::filesystem::path>& outFiles)
    {
        std::error_code error;
        std::filesystem::directory_iterator entry(folder, error);
        for (const std::filesystem::directory_iterator end; !error && entry != end; entry.increment(error))
        {
            std::error_code kindError;
            if (entry->is_regular_file(kindError) && entry->path().filename() != SteamCloudMark)
            {
                outFiles.push_back(entry->path());
            }
        }
        return !error;
    }

    // The only folder in saves/ named by a number and holding files, or an
    // empty path where there is none or more than one.
    std::filesystem::path OnlyAccountIn(const std::filesystem::path& saves)
    {
        std::filesystem::path only;
        std::error_code error;
        std::filesystem::directory_iterator entry(saves, error);
        for (const std::filesystem::directory_iterator end; !error && entry != end; entry.increment(error))
        {
            const std::string name = entry->path().filename().u8string();
            std::error_code kindError;
            std::vector<std::filesystem::path> files;
            if (!entry->is_directory(kindError) || name.find_first_not_of("0123456789") != std::string::npos ||
                !ListFiles(entry->path(), files) || files.empty())
            {
                continue;
            }
            if (!only.empty())
            {
                return std::filesystem::path();
            }
            only = entry->path();
        }
        return only;
    }

    // Every file, or none: those already moved go back where one will not.
    bool MoveAll(const std::vector<std::filesystem::path>& files, const std::filesystem::path& folder)
    {
        std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moved;
        for (const std::filesystem::path& file : files)
        {
            const std::filesystem::path target = folder / file.filename();
            std::error_code error;
            std::filesystem::rename(file, target, error);
            if (error)
            {
                for (const auto& [from, to] : moved)
                {
                    std::error_code backError;
                    std::filesystem::rename(to, from, backError);
                }
                return false;
            }
            moved.push_back({file, target});
        }
        return true;
    }
}

std::string AccountSaves::Folder(const std::string& savesDirectory, uint32_t accountId)
{
    const std::filesystem::path saves = std::filesystem::u8path(savesDirectory);
    if (accountId == 0)
    {
        std::vector<std::filesystem::path> common;
        const std::filesystem::path only =
            ListFiles(saves, common) && common.empty() ? OnlyAccountIn(saves) : std::filesystem::path();
        if (only.empty())
        {
            return savesDirectory;
        }
        LogService::Log("[Player] No Steam account is known: the saves are those of the only one there.");
        return only.u8string();
    }

    const std::filesystem::path folder = saves / std::to_string(accountId);
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::vector<std::filesystem::path> own;
    if (error || !ListFiles(folder, own))
    {
        LogService::Log("[Player] The Steam account's own saves folder could not be made or read (" + error.message() +
                        "): the saves stay in the one for everybody.");
        return savesDirectory;
    }
    std::vector<std::filesystem::path> common;
    if (own.empty() && ListFiles(saves, common) && !common.empty())
    {
        if (!MoveAll(common, folder))
        {
            LogService::Log("[Player] The saves could not be moved into the Steam account's own folder: they stay in "
                            "the one for everybody, and the next start tries again.");
            return savesDirectory;
        }
        LogService::Log("[Player] " + std::to_string(common.size()) +
                        " file(s) of saves moved into the Steam account's own folder.");
    }
    return folder.u8string();
}
