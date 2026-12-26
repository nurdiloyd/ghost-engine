#include "Contexts/Editor/Builder/ExportSettings.h"

#include <algorithm>
#include <fstream>

#include "Infrastructure/Constants.h"

namespace
{
    // The two exports' keys in "exports", and in the player's manifest.
    const char* const kDevelopmentKey = "dev";
    const char* const kShippingKey = "prod";

    // The project's manifest; discarded when there is none or it is no JSON.
    nlohmann::json ReadProjectManifest(const std::filesystem::path& projectDirectory)
    {
        std::ifstream manifestIn(projectDirectory / "project.json");
        if (!manifestIn.is_open())
        {
            return nlohmann::json(nlohmann::json::value_t::discarded);
        }
        return nlohmann::json::parse(manifestIn, nullptr, false);
    }

    // A path that is absolute or climbs out of the project is not the
    // project's.
    bool IsInProject(const std::filesystem::path& relative)
    {
        return !relative.empty() && !relative.is_absolute() && !relative.has_root_name() &&
               !relative.has_root_directory() && *relative.begin() != "..";
    }

    bool IsSteamAppId(const nlohmann::json& value)
    {
        if (value.is_string())
        {
            const std::string text = value.get<std::string>();
            return !text.empty() && text.find_first_not_of("0123456789") == std::string::npos;
        }
        return value.is_number_integer() && value.get<long long>() > 0;
    }

    // One export's own block, `where` its place in the manifest as a problem
    // names it ("exports.dev"). Empty when it was read whole, else why not.
    std::string ReadOwn(const nlohmann::json& own, const std::string& where, bool isDevelopment,
                        ExportSettings& settings)
    {
        if (!own.is_object())
        {
            return where + " is not an object.";
        }
        for (const auto& [key, value] : own.items())
        {
            const std::string name = where + "." + key;
            if (key == "developerCode" || key == "agentServer")
            {
                if (!value.is_boolean())
                {
                    return name + " is true or false.";
                }
                if (key == "developerCode")
                {
                    settings.compilesDeveloperCode = value.get<bool>();
                }
                else if (value.get<bool>() && !isDevelopment)
                {
                    return name + " is not possible: a prod export is what players are handed, and a player's game "
                                  "never listens to an agent. Only the dev export carries the agent server.";
                }
                else
                {
                    settings.carriesAgentServer = value.get<bool>();
                }
            }
            else if (key == "icon")
            {
                if (!value.is_string() && !value.is_null())
                {
                    return name + " is the path of an .ico in the project, or null.";
                }
                settings.icon = value.is_null() ? std::string() : value.get<std::string>();
                settings.isOwnIcon = true;
            }
            else if (key == "steamAppId")
            {
                if (!value.is_null() && !IsSteamAppId(value))
                {
                    return name + " is a Steam app's number, or null.";
                }
                settings.steamAppId = value;
            }
            else if (key == "leavesOut")
            {
                if (!value.is_array())
                {
                    return name + " is a list of paths in the project.";
                }
                for (const nlohmann::json& entry : value)
                {
                    const std::filesystem::path relative =
                        entry.is_string() ? std::filesystem::u8path(entry.get<std::string>()).lexically_normal()
                                          : std::filesystem::path();
                    if (!IsInProject(relative))
                    {
                        return name + " names " + entry.dump() + ", which is no path in the project.";
                    }
                    settings.leavesOut.push_back(relative);
                    settings.ownLeavesOut.push_back(relative);
                }
            }
            else
            {
                return name + " is nothing an export knows (developerCode, agentServer, icon, steamAppId, leavesOut).";
            }
        }
        return std::string();
    }
}

ExportSettings ExportSettings::Read(const std::filesystem::path& projectDirectory, bool isDevelopment)
{
    ExportSettings settings;
    const nlohmann::json manifest = ReadProjectManifest(projectDirectory);
    if (!manifest.is_object())
    {
        settings.problem = "The project's project.json could not be read.";
        return settings;
    }

    if (manifest.contains("shippingLeavesOut"))
    {
        settings.problem = "project.json's \"shippingLeavesOut\" is now \"exports\": {\"prod\": {\"leavesOut\": [...]}}, "
                           "and what a dev export carries of its own is asked for in \"exports\": {\"dev\": {...}} "
                           "(BUILD.md, \"Dev and prod\"). Move it there first.";
        return settings;
    }

    // Both exports'.
    if (manifest.contains("icon") && manifest["icon"].is_string())
    {
        settings.icon = manifest["icon"].get<std::string>();
    }
    if (manifest.contains("steamAppId"))
    {
        settings.steamAppId = manifest["steamAppId"];
    }
    if (manifest.contains("exportLeavesOut") && manifest["exportLeavesOut"].is_array())
    {
        for (const nlohmann::json& entry : manifest["exportLeavesOut"])
        {
            const std::filesystem::path relative =
                entry.is_string() ? std::filesystem::u8path(entry.get<std::string>()).lexically_normal()
                                  : std::filesystem::path();
            if (IsInProject(relative))
            {
                settings.leavesOut.push_back(relative);
            }
        }
    }

    if (!manifest.contains("exports"))
    {
        return settings;
    }
    const nlohmann::json& exports = manifest["exports"];
    std::string problem;
    if (!exports.is_object())
    {
        problem = "exports is not an object.";
    }
    else
    {
        // The other one's block too: a manifest that is wrong is wrong
        // whichever export is asked for, and said the first time.
        for (const auto& [key, value] : exports.items())
        {
            if (key != kDevelopmentKey && key != kShippingKey)
            {
                problem = "exports." + key + " is neither of the two exports (dev, prod).";
                break;
            }
            const bool isOwnDevelopment = key == kDevelopmentKey;
            ExportSettings others = settings;
            problem = ReadOwn(value, "exports." + key, isOwnDevelopment,
                              isOwnDevelopment == isDevelopment ? settings : others);
            if (!problem.empty())
            {
                break;
            }
        }
    }
    if (!problem.empty())
    {
        settings.problem = "project.json's " + problem;
    }
    return settings;
}

std::vector<std::string> ExportSettings::Describe() const
{
    std::vector<std::string> parts;
    if (compilesDeveloperCode)
    {
        parts.push_back("Developer code");
    }
    if (carriesAgentServer)
    {
        parts.push_back("Agent server");
    }
    if (!steamAppId.is_null())
    {
        parts.push_back("Steam app " +
                        (steamAppId.is_string() ? steamAppId.get<std::string>() : steamAppId.dump()));
    }
    if (isOwnIcon)
    {
        parts.push_back(icon.empty() ? std::string("The engine's icon") : "Icon " + icon);
    }
    for (const std::filesystem::path& path : ownLeavesOut)
    {
        parts.push_back("Without " + path.generic_u8string());
    }
    return parts;
}

bool ExportSettings::WriteManifest(const std::filesystem::path& projectDirectory,
                                   const std::filesystem::path& manifestPath, bool isDevelopment,
                                   std::string& outReason) const
{
    nlohmann::json manifest = ReadProjectManifest(projectDirectory);
    if (!manifest.is_object())
    {
        outReason = "the project's could not be read";
        return false;
    }
    manifest.erase("exports");
    manifest.erase("exportKind");
    manifest.erase("icon");
    manifest.erase("steamAppId");
    if (!icon.empty())
    {
        manifest["icon"] = icon;
    }
    if (!steamAppId.is_null())
    {
        manifest["steamAppId"] = steamAppId;
    }
    if (isDevelopment)
    {
        manifest[Constants::ExportKindKey] = Constants::DevelopmentExportKind;
    }

    std::ofstream manifestOut(manifestPath, std::ios::binary | std::ios::trunc);
    manifestOut << manifest.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
    manifestOut.close();
    if (!manifestOut.good())
    {
        outReason = "the file could not be written";
        return false;
    }
    return true;
}
