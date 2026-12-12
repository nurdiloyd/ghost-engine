#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/SaveFiles.h"
#include <nlohmann/json.hpp>
#include <cwctype>
#include <filesystem>
#include <fstream>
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
    const char* kLogFileName = "project_log.txt";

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

    // The conversation, as the log stores it: a "[User]:" or "[AI]:" line, then
    // the message until the next such line.
    void ReadChatLog(const fs::path& logPath, std::vector<LocalDataService::ChatMessage>& outHistory)
    {
        std::ifstream in(logPath, std::ios::binary);
        if (!in.is_open())
        {
            return;
        }

        std::string line;
        std::string currentSender = "";
        std::string currentText = "";

        while (std::getline(in, line))
        {
            // A log written with CRLF line ends — by an editor on Windows
            // before the log was written in binary, or by hand — reads the same.
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line == "[User]:" || line == "[AI]:")
            {
                if (!currentSender.empty())
                {
                    while (!currentText.empty() && (currentText.back() == '\n' || currentText.back() == '\r'))
                    {
                        currentText.pop_back();
                    }
                    outHistory.push_back({currentSender, currentText});
                }
                currentSender = (line == "[User]:") ? "User" : "AI";
                currentText = "";
            }
            else if (!currentSender.empty())
            {
                currentText += line + "\n";
            }
        }

        if (!currentSender.empty())
        {
            while (!currentText.empty() && (currentText.back() == '\n' || currentText.back() == '\r'))
            {
                currentText.pop_back();
            }
            outHistory.push_back({currentSender, currentText});
        }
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

void LocalDataService::SaveProjectToDisk(const SavedProject& project)
{
    if (project.directory.empty())
    {
        return;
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
    // Kept as the project wrote them: only an export reads the first and the
    // fourth (the project's own number, which names its export), only its
    // player the third, and only the project's map the second (its own nodes,
    // project-flow.md M4 d).
    for (const char* key : {"exportLeavesOut", "nodes", "studioSplash", "version"})
    {
        if (existing.is_object() && existing.contains(key))
        {
            manifest[key] = existing[key];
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
    // Not logged: the AI's reply worker saves through here too, and it never
    // logs (CLAUDE.md, "Threading contract"). A failed write leaves the file
    // as it was, which is what the stream it replaced did.
    std::string writeError;
    SaveFiles::WriteAtomically((projectDir / kManifestFileName).u8string(), manifestText, 0, writeError);

    // Only a project with a conversation has a log. An empty one would be a file
    // that says a project is an AI scene with nothing in it, which is exactly
    // what the manifest is for now.
    fs::path logFile = projectDir / kLogFileName;
    if (!project.history.empty())
    {
        // "\n" stays "\n" on Windows, so the log reads the same on a Mac.
        std::string chatText;
        for (const auto& msg : project.history)
        {
            chatText += "[" + msg.sender + "]:\n" + msg.text + "\n\n";
        }
        std::string chatError;
        SaveFiles::WriteAtomically(logFile.u8string(), chatText, 0, chatError);
    }
    else if (fs::exists(logFile))
    {
        fs::remove(logFile);
    }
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

    // The chat log is optional: a project nobody has talked to has none.
    fs::path logPath = directory / kLogFileName;
    if (fs::exists(logPath))
    {
        ReadChatLog(logPath, project.history);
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
