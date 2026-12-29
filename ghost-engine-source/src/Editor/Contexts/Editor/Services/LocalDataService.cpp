#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/SaveFiles.h"
#include <nlohmann/json.hpp>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <set>
#include <sstream>
#include <ctime>

namespace fs = std::filesystem;

namespace
{
    // The manifest is what makes a directory a project: it carries the identity
    // the directory name alone cannot: its title, and the game that runs it.
    //
    // It is required. A directory without one is not a project, however much it
    // otherwise looks like one, which is what keeps a half-finished save and a
    // directory opened by mistake off the Home screen.
    const char* kManifestFileName = "project.json";

    // The key a per-platform manifest entry is read under.
#if defined(_WIN32)
    const char* kPlatformKey = "windows";
#elif defined(__APPLE__)
    const char* kPlatformKey = "macos";
#else
    const char* kPlatformKey = "linux";
#endif

    // A module name with a library's extension on it is from before manifests
    // named stems (windows-port.md D4): "cities.dylib" is "cities". Said once
    // per directory, since Home reads every project each time it lists them.
    std::string ModuleStem(const fs::path& projectDir, const std::string& module)
    {
        std::string stem = Constants::ModuleStemOf(module);
        if (stem != module)
        {
            static std::mutex reportedMutex;
            static std::set<std::string> reported;
            std::lock_guard<std::mutex> lock(reportedMutex);
            if (reported.insert(projectDir.string()).second)
            {
                LogService::Log("[LocalDataService] Converted module name " + module + " -> " + stem + " (" +
                                projectDir.filename().string() + ")");
            }
        }
        return stem;
    }

    void ReadArgv(const nlohmann::json& argv, std::vector<std::string>& outBuild)
    {
        if (!argv.is_array())
        {
            return;
        }
        for (const nlohmann::json& argument : argv)
        {
            if (argument.is_string())
            {
                outBuild.push_back(argument.get<std::string>());
            }
        }
    }

    // What the manifest carries, or false when there is no readable manifest. A
    // malformed one reads as no manifest at all, so the directory it sits in
    // stops being a project rather than opening with half of its identity
    // guessed from the files beside it.
    bool ReadManifest(const fs::path& projectDir, std::string& outTitle, std::string& outModule,
                      std::vector<std::string>& outBuild, std::string& outProduct, std::string& outOptimization)
    {
        std::ifstream manifestIn(projectDir / kManifestFileName);
        if (!manifestIn.is_open())
        {
            return false;
        }

        nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
        if (manifest.is_discarded() || !manifest.is_object())
        {
            return false;
        }

        outTitle = manifest.value("title", std::string());
        // Every project names its module: a manifest naming none is no
        // project's.
        outModule = ModuleStem(projectDir, manifest.value("module", std::string()));
        if (outModule.empty())
        {
            return false;
        }
        outProduct = manifest.value("product", std::string());
        outOptimization.clear();
        if (manifest.contains("optimization") && manifest["optimization"].is_string())
        {
            outOptimization = manifest["optimization"].get<std::string>();
        }

        // The argv, or the running platform's entry of a per-platform object:
        // an argv, or an object with its own build and product.
        outBuild.clear();
        if (manifest.contains("build") && manifest["build"].is_array())
        {
            ReadArgv(manifest["build"], outBuild);
        }
        else if (manifest.contains("build") && manifest["build"].is_object() &&
                 manifest["build"].contains(kPlatformKey))
        {
            const nlohmann::json& platformBuild = manifest["build"][kPlatformKey];
            if (platformBuild.is_array())
            {
                ReadArgv(platformBuild, outBuild);
            }
            else if (platformBuild.is_object())
            {
                if (platformBuild.contains("build"))
                {
                    ReadArgv(platformBuild["build"], outBuild);
                }
                if (platformBuild.contains("product") && platformBuild["product"].is_string())
                {
                    outProduct = platformBuild["product"].get<std::string>();
                }
            }
        }
        return true;
    }
}

std::string LocalDataService::MakeProjectDirectory(const std::string& title)
{
    std::time_t now = std::time(nullptr);
    std::tm localTime = {};
#ifdef _WIN32
    localtime_s(&localTime, &now);
#else
    localtime_r(&now, &localTime);
#endif
    char timeText[64];
    std::strftime(timeText, sizeof(timeText), "%Y-%m-%d_%H-%M-%S", &localTime);

    // The title as a file name: anything but letters, digits and spaces is
    // replaced, so no title can climb out of the projects directory.
    std::string safeTitle = title;
    for (char& character : safeTitle)
    {
        if (!isalnum((unsigned char)character) && character != ' ')
        {
            character = '_';
        }
    }

    // Two projects made within the same second would otherwise share a name,
    // and so would two made at once by two editors sharing this data folder
    // (editor-tabs.md M1): the name is the first whose directory THIS call
    // made, which the system answers for one caller only.
    fs::path projectsDirectory(Constants::ProjectsDir());
    std::string baseName = safeTitle + "_" + timeText;
    std::error_code error;
    fs::create_directories(projectsDirectory, error);
    for (int suffix = 1; suffix < 1000; ++suffix)
    {
        fs::path projectDirectory =
            projectsDirectory / (suffix == 1 ? baseName : baseName + "_" + std::to_string(suffix));
        error.clear();
        if (fs::create_directory(projectDirectory, error))
        {
            return projectDirectory.string();
        }
        if (error)
        {
            return "";
        }
    }
    return "";
}

LocalDataService::GameDetails LocalDataService::ReadGameDetails(const std::string& projectDirectory)
{
    GameDetails details;
    std::ifstream manifestIn(fs::path(projectDirectory) / kManifestFileName);
    if (!manifestIn.is_open())
    {
        return details;
    }
    const nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
    if (!manifest.is_object())
    {
        return details;
    }
    if (manifest.contains("version") && manifest["version"].is_number_integer())
    {
        const long long version = manifest["version"].get<long long>();
        details.version = version >= 1 && version <= (std::numeric_limits<int>::max)() ? static_cast<int>(version) : 0;
    }
    if (manifest.contains("company") && manifest["company"].is_string())
    {
        details.company = manifest["company"].get<std::string>();
    }
    if (manifest.contains("icon") && manifest["icon"].is_string())
    {
        details.icon = manifest["icon"].get<std::string>();
    }
    return details;
}

bool LocalDataService::SaveProjectToDisk(const SavedProject& project)
{
    std::string reason;
    return SaveProjectToDisk(project, nullptr, reason);
}

bool LocalDataService::SaveProjectToDisk(const SavedProject& project, const GameDetails* details,
                                         std::string& outReason)
{
    if (project.directory.empty())
    {
        outReason = "the project has no folder";
        return false;
    }

    fs::path projectDir(project.directory);
    if (!fs::exists(projectDir))
    {
        fs::create_directories(projectDir);
    }

    // The manifest goes first: it is what discovery looks for, so a save that
    // dies halfway leaves a directory that still opens rather than one that
    // holds data nothing will list.
    nlohmann::json existing;
    {
        std::ifstream existingIn(projectDir / kManifestFileName);
        if (existingIn.is_open())
        {
            existing = nlohmann::json::parse(existingIn, nullptr, false);
        }
    }

    // The id a manifest already holds is the project's own and is written
    // back as it was. The editor names an open project by its folder
    // (LoadProject), which is what keeps a git worktree's saves and export
    // runs apart from its main checkout's, but writing that name into the
    // manifest changed a tracked file of the project's repository every time
    // a worktree was opened. Only a manifest without one is given the
    // folder's name: a project New Project just made.
    bool manifestHasId = existing.is_object() && existing.contains("id") && existing["id"].is_string() &&
                         !existing["id"].get<std::string>().empty();
    nlohmann::json manifest;
    manifest["id"] = manifestHasId ? existing["id"] : nlohmann::json(project.id);
    manifest["title"] = project.title;
    manifest["module"] = project.module;

    // A build given per platform is the manifest's own, and the editor never
    // changes a build: the manifest's entries are written back as they were,
    // the other platforms' included, rather than this platform's flattened.
    bool buildPerPlatform = existing.is_object() && existing.contains("build") && existing["build"].is_object();
    if (buildPerPlatform)
    {
        manifest["build"] = existing["build"];
        if (existing.contains("product"))
        {
            manifest["product"] = existing["product"];
        }
    }
    else
    {
        if (!project.build.empty())
        {
            manifest["build"] = project.build;
        }
        if (!project.product.empty())
        {
            manifest["product"] = project.product;
        }
    }
    if (!project.optimization.empty())
    {
        manifest["optimization"] = project.optimization;
    }
    // Kept as the project wrote them, a line each for who reads them: what an
    // export leaves out and holds of its own (ExportSettings) and whether it
    // encodes the models' images and keeps them (EditorUIExportScene); its
    // number, whose game it is and its icon (GameDetails); its Steam app,
    // its opening and where its crashes are told of, its player's; and the
    // project's map's own nodes. The last
    // is what "exports" took the place of, kept until the project moves it,
    // which its next export asks for. A key read anywhere else in the engine
    // goes here too, or the next save drops it.
    for (const char* key :
         {"exportLeavesOut", "exports", "exportEncodesTextures", "exportKeepsModelImages",
          "version", "company", "icon",
          "steamAppId", "studioSplash", "crashReportsTo",
          "nodes",
          "shippingLeavesOut"})
    {
        if (existing.is_object() && existing.contains(key))
        {
            manifest[key] = existing[key];
        }
    }

    if (details != nullptr)
    {
        // One without a value has no key, as a manifest never given one.
        manifest.erase("version");
        manifest.erase("company");
        manifest.erase("icon");
        if (details->version > 0)
        {
            manifest["version"] = details->version;
        }
        if (!details->company.empty())
        {
            manifest["company"] = details->company;
        }
        if (!details->icon.empty())
        {
            manifest["icon"] = details->icon;
        }
    }

    // Whole or not at all, since another editor sharing this data folder may
    // be reading it (editor-tabs.md M1). With the line ends the text stream it
    // was written with gave: CRLF on Windows, so a project's repository sees
    // no change but the one made.
    std::string manifestText = manifest.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
#ifdef _WIN32
    std::string crlfText;
    crlfText.reserve(manifestText.size() + manifestText.size() / 16);
    for (char character : manifestText)
    {
        if (character == '\n')
        {
            crlfText += '\r';
        }
        crlfText += character;
    }
    manifestText = crlfText;
#endif
    // Not logged: a worker may save through here, and a worker never logs
    // (CLAUDE.md, "Threading contract"). A failed write leaves the file
    // as it was, which is what the stream it replaced did.
    return SaveFiles::WriteAtomically((projectDir / kManifestFileName).u8string(), manifestText, 0, outReason);
}

bool LocalDataService::LoadProject(const std::string& projectDirectory, SavedProject& outProject)
{
    fs::path directory(projectDirectory);
    if (!fs::is_directory(directory))
    {
        return false;
    }

    SavedProject project;
    project.id = directory.filename().string();
    project.title = "New Project";
    project.directory = NormalisedDirectory(directory.string());

    std::string manifestTitle;
    if (!ReadManifest(directory, manifestTitle, project.module, project.build, project.product,
                      project.optimization))
    {
        return false;
    }

    if (!manifestTitle.empty())
    {
        project.title = manifestTitle;
    }

    outProject = std::move(project);
    return true;
}

std::string LocalDataService::NormalisedDirectory(const std::string& directory)
{
    std::error_code error;
    fs::path normalised = fs::weakly_canonical(fs::path(directory), error);
    if (error)
    {
        normalised = fs::absolute(fs::path(directory), error);
    }
    return normalised.lexically_normal().string();
}

bool LocalDataService::SamePath(const std::string& first, const std::string& second)
{
    if (first == second)
    {
        return true;
    }
    std::string normalisedFirst = NormalisedDirectory(first);
    std::string normalisedSecond = NormalisedDirectory(second);
#ifdef _WIN32
    std::wstring foldedFirst = fs::path(normalisedFirst).wstring();
    std::wstring foldedSecond = fs::path(normalisedSecond).wstring();
    for (wchar_t& character : foldedFirst)
    {
        character = static_cast<wchar_t>(std::towlower(character));
    }
    for (wchar_t& character : foldedSecond)
    {
        character = static_cast<wchar_t>(std::towlower(character));
    }
    return foldedFirst == foldedSecond;
#else
    return normalisedFirst == normalisedSecond;
#endif
}
