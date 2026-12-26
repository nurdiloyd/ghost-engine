#include "Contexts/Editor/UI/Scenes/ExportScene/EditorUIExportScene.h"

// Before BendGUI.h, whose #undef of DrawText and LoadIcon only helps a file
// that has <windows.h> already.
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#endif

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/Builder/DevRibbon.h"
#include "Contexts/Editor/Builder/DeveloperTools.h"
#include "Contexts/Editor/Builder/ExecutableResources.h"
#include "Contexts/Editor/Builder/ExportSettings.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Builder/TextureBake.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GroundProgram.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/Process.h"
#include "Infrastructure/SaveFiles.h"
#include "Infrastructure/TextureCompression.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <functional>
#include <iterator>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>


std::atomic<bool> g_isExporting(false);
std::atomic<float> g_exportProgress(0.0f);
std::string g_exportStatus = "Preparing...";
std::mutex g_exportMutex;

namespace
{
    // How the latest export ended, and whether Cancel was pressed on it;
    // guarded by g_exportMutex and atomic, as the status line is.
    EditorUIExportScene::Outcome g_exportOutcome;
    int g_exportRunCount = 0;
    std::atomic<bool> g_exportCancelled(false);

    // What the export running began as, for its line in the project's
    // history once it succeeds (project-flow.md M4 a); guarded by
    // g_exportMutex. No directory while none is to be written.
    struct ExportStart
    {
        std::string directory;
        int version = 0;
        std::string platform;
        bool isDevelopment = false;
        long long startedAt = 0;
        std::string manifestKey;
    };
    ExportStart g_exportStart;
    const size_t HistoryKept = 50;

    // The game's programs for the export under way (GatherPrograms), and
    // whether they are still waited for; guarded by g_exportMutex.
    bool g_areProgramsAwaited = false;
    std::vector<GLProgram::ProgramFile> g_exportPrograms;
    // How long the game is drawn for them: a scene's programs and its first
    // picture, compiled from nothing by a new build of the editor.
    constexpr std::chrono::seconds kProgramsWait(60);

    // What GatherPrograms gave, once it has, or nothing after the wait: a
    // minimised editor draws no frame, and the export goes on without them.
    std::vector<GLProgram::ProgramFile> WaitForPrograms()
    {
        const std::chrono::steady_clock::time_point asked = std::chrono::steady_clock::now();
        while (true)
        {
            {
                std::lock_guard<std::mutex> lock(g_exportMutex);
                if (!g_areProgramsAwaited)
                {
                    return std::move(g_exportPrograms);
                }
                if (g_exportCancelled.load() ||
                    std::chrono::steady_clock::now() - asked > kProgramsWait + std::chrono::seconds(5))
                {
                    g_areProgramsAwaited = false;
                    return {};
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    // The programs written into an export, a file each, which its player's
    // first start compiles behind its splash.
    void ShipPrograms(const std::filesystem::path& directory)
    {
        const std::vector<GLProgram::ProgramFile> programs = WaitForPrograms();
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        size_t bytes = 0;
        bool hasGround = false;
        for (const GLProgram::ProgramFile& program : programs)
        {
            std::ofstream out(directory / program.name, std::ios::binary | std::ios::trunc);
            out << program.bytes;
            bytes += program.bytes.size();
            hasGround = hasGround || program.debugLabel == GroundProgram::Label;
        }
        LogService::Log("[Build] The export carries " + std::to_string(programs.size()) + " of the game's programs (" +
                        std::to_string(bytes / 1024) + " KB), " +
                        (hasGround ? "its ground's own among them" : "none of them a ground's own") +
                        ": its first start on a machine compiles them behind its splash" +
                        (programs.empty() ? ", and with none it compiles each where it is first drawn." : "."));
    }

    long long NowMilliseconds()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    // The export that just succeeded, added to its project's history.
    void AppendToHistory(const ExportStart& start, const std::string& path, uintmax_t bytes)
    {
        nlohmann::json history = EditorUIExportScene::ReadHistory(start.directory);
        history.push_back({{"version", start.version},
                           {"platform", start.platform},
                           {"development", start.isDevelopment},
                           {"startedAt", start.startedAt},
                           {"finishedAt", NowMilliseconds()},
                           {"bytes", bytes},
                           {"path", path},
                           {"manifestKey", start.manifestKey}});
        while (history.size() > HistoryKept)
        {
            history.erase(history.begin());
        }
        std::filesystem::path file = EditorUIExportScene::HistoryPath(start.directory);
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        std::string writeError;
        if (!SaveFiles::WriteAtomically(file.u8string(), nlohmann::json({{"exports", history}}).dump(2) + "\n", 0,
                                        writeError))
        {
            LogService::Log("[Build] Could not write the exports' history: " + writeError);
        }
    }

    // What a dev export's name says after the game's (drive-exports.md M3), so
    // one never takes a prod export's place.
    const char* const kDevelopmentSuffix = " - Dev";

    // Why a platform cannot be exported for, said by PlatformUnavailability
    // before an export and by the export itself if it is asked anyway.
#ifdef _WIN32
    const char* const kNoWindowsPlayer = "This editor carries no Windows player to export with: it was built "
                                         "without the Build Tools' redistributable C++ runtime (BUILD.md, "
                                         "\"Windows\").";
#else
    const char* const kNoWindowsPlayer = "This editor carries no Windows player: it was built on a Mac without "
                                         "clang-cl, lld-link and the Windows SDK (BUILD.md, \"Windows exports from a "
                                         "Mac\").";
#endif
    const char* const kOwnBuildIsHostOnly = "This project is built by its own command, which builds for this machine "
                                            "only.";

    // Whether this editor carries the Release Windows player a Windows export
    // ships (Constants::WindowsPlayerDir, sands-engine.md E11a): a Mac's
    // cross-built one, or a Windows Debug editor's, built beside it with the
    // C++ runtime a player may carry.
    bool CarriesWindowsPlayer()
    {
        std::error_code error;
        return std::filesystem::is_directory(std::filesystem::absolute(Constants::WindowsPlayerDir, error), error);
    }

    void SetStatus(const std::string& status)
    {
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportStatus = status;
    }

    // A new export: its number, and an outcome that is not over yet.
    int BeginOutcome()
    {
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportOutcome = EditorUIExportScene::Outcome();
        g_exportOutcome.run = ++g_exportRunCount;
        g_exportOutcome.isOver = false;
        g_exportCancelled.store(false);
        g_exportStart = ExportStart();
        return g_exportOutcome.run;
    }

    // Said once, as the export ends, before the screen lingers on its last
    // line: a command waiting on it answers at once.
    void FinishOutcome(bool succeeded, const std::string& message, const std::string& path = std::string(),
                       bool isSignatureVerified = false, const std::string& archivePath = std::string())
    {
        uintmax_t bytes = 0;
        std::error_code error;
        if (succeeded && !path.empty())
        {
            if (std::filesystem::is_directory(path, error))
            {
                for (std::filesystem::recursive_directory_iterator iterator(path, error), end;
                     !error && iterator != end; iterator.increment(error))
                {
                    if (iterator->is_regular_file(error))
                    {
                        bytes += iterator->file_size(error);
                    }
                }
            }
            else
            {
                bytes = std::filesystem::file_size(path, error);
            }
        }

        // Its line in the project's history first, so whoever is told it is
        // over finds it there (project-flow.md M4 a).
        ExportStart start;
        {
            std::lock_guard<std::mutex> lock(g_exportMutex);
            start = g_exportStart;
            g_exportStart = ExportStart();
        }
        if (succeeded && !start.directory.empty())
        {
            AppendToHistory(start, path, bytes);
        }

        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportOutcome.isOver = true;
        g_exportOutcome.succeeded = succeeded;
        g_exportOutcome.wasCancelled = !succeeded && g_exportCancelled.load();
        g_exportOutcome.message = g_exportOutcome.wasCancelled ? std::string("Cancelled; nothing was left behind.")
                                                               : message;
        g_exportOutcome.path = succeeded ? path : std::string();
        g_exportOutcome.bytes = bytes;
        g_exportOutcome.isSignatureVerified = isSignatureVerified;
        g_exportOutcome.archivePath = succeeded ? archivePath : std::string();
        g_exportOutcome.archiveBytes = (succeeded && !archivePath.empty())
                                           ? std::filesystem::file_size(archivePath, error)
                                           : 0;
    }

    // Shows the path selected in the system's file browser. On Windows the
    // shell call wants a single-threaded COM apartment, which this — always a
    // worker thread of the export — makes for itself and leaves: the main
    // thread is multi-threaded COM from miniaudio and must not ask
    // (windows-port.md D8).
    void Reveal(const std::string& path)
    {
#ifdef _WIN32
        HRESULT initialised = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        PIDLIST_ABSOLUTE item = ILCreateFromPathW(std::filesystem::path(path).wstring().c_str());
        if (item != nullptr)
        {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
            LogService::Log("[Build] Revealed " + path);
        }
        if (SUCCEEDED(initialised))
        {
            CoUninitialize();
        }
#else
        std::string output;
        int exitCode = 0;
        Process::RunCapture({{"open", "-R", path}, "", true}, output, exitCode);
#endif
    }

    // The export's folder or bundle name, from the project's title. For macOS
    // only the two characters a path cannot hold are replaced: the rest of a
    // title is the user's business. Windows refuses more (windows-port.md D8):
    // \ / : * ? " < > |, control characters, a trailing dot or space, and the
    // names it keeps for devices, which get a leading underscore. A Windows
    // export made on a Mac is named by Windows' rules, where it will be run.
    std::string ExportName(const std::string& title, bool isForWindows)
    {
        std::string name = title.empty() ? "Game" : title;
        if (!isForWindows)
        {
            for (char& character : name)
            {
                if (character == '/' || character == ':')
                {
                    character = '_';
                }
            }
            return name;
        }
        for (char& character : name)
        {
            if (std::string("\\/:*?\"<>|").find(character) != std::string::npos ||
                static_cast<unsigned char>(character) < 32)
            {
                character = '_';
            }
        }
        while (!name.empty() && (name.back() == '.' || name.back() == ' '))
        {
            name.pop_back();
        }
        if (name.empty())
        {
            name = "Game";
        }
        std::string stem = name.substr(0, name.find('.'));
        for (char& character : stem)
        {
            character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
        }
        bool isDevice = stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
                        (stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) &&
                         stem[3] >= '1' && stem[3] <= '9');
        if (isDevice)
        {
            name = "_" + name;
        }
        return name;
    }

    // Whether a file the system has loaded — a running player's executable,
    // its runtime, its module — is under `directory`. Such a file cannot be
    // deleted on Windows, so a previous export holding one is left whole rather
    // than half deleted. Never on macOS, where a running bundle can be replaced.
    bool HoldsRunningProgram(const std::filesystem::path& directory)
    {
#ifdef _WIN32
        std::error_code error;
        for (std::filesystem::recursive_directory_iterator iterator(directory, error), end;
             !error && iterator != end; iterator.increment(error))
        {
            std::string extension = iterator->path().extension().string();
            for (char& character : extension)
            {
                character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
            }
            if (extension != ".exe" && extension != ".dll")
            {
                continue;
            }
            HANDLE file = CreateFileW(iterator->path().wstring().c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
            {
                if (GetLastError() == ERROR_SHARING_VIOLATION)
                {
                    return true;
                }
                continue;
            }
            CloseHandle(file);
        }
#else
        (void)directory;
#endif
        return false;
    }

    bool IsHiddenEntry(const std::filesystem::path& path)
    {
        std::string name = path.filename().string();
        if (!name.empty() && name[0] == '.')
        {
            return true;
        }
#ifdef _WIN32
        DWORD attributes = GetFileAttributesW(path.wstring().c_str());
        return attributes != INVALID_FILE_ATTRIBUTES &&
               (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
#else
        return false;
#endif
    }

    // Whether an export encodes the project's models' images into itself
    // (sands-engine.md E87): it does, unless the manifest's
    // "exportEncodesTextures" is false, for a project that would rather its
    // export stay small and its player encode them on its first start.
    bool ExportEncodesTextures(const std::filesystem::path& projectDirectory)
    {
        std::ifstream manifestIn(projectDirectory / "project.json");
        if (!manifestIn.is_open())
        {
            return true;
        }
        nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
        if (!manifest.is_object() || !manifest.contains("exportEncodesTextures") ||
            !manifest["exportEncodesTextures"].is_boolean())
        {
            return true;
        }
        return manifest["exportEncodesTextures"].get<bool>();
    }

    // Whether an export's models keep the images it encoded (sands-engine.md
    // E118 b): they do not, unless the manifest's "exportKeepsModelImages"
    // is true, for a project whose game reads a model's images itself. A
    // player reads an image's bytes only to find its encoded levels by
    // them, and a model then carries that key alone.
    bool ExportKeepsModelImages(const std::filesystem::path& projectDirectory)
    {
        std::ifstream manifestIn(projectDirectory / "project.json");
        if (!manifestIn.is_open())
        {
            return false;
        }
        nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
        if (!manifest.is_object() || !manifest.contains("exportKeepsModelImages") ||
            !manifest["exportKeepsModelImages"].is_boolean())
        {
            return false;
        }
        return manifest["exportKeepsModelImages"].get<bool>();
    }

    // What a Windows export with the agent server carries for an agent beside
    // its player (project-skills.md M2, D3 to D5): the bridge an agent's client
    // runs, relative to the Resources the editor runs in, like every path in
    // Constants.
    const char* const kWindowsAgentBridgeFile = "windows-x64/development-tools/ghost-agent.exe";

    std::string Trimmed(const std::string& text)
    {
        size_t first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
        {
            return std::string();
        }
        size_t last = text.find_last_not_of(" \t\r\n");
        return text.substr(first, last - first + 1);
    }

    std::string Unquoted(const std::string& text)
    {
        std::string value = Trimmed(text);
        if (value.size() >= 2 && value.front() == value.back() && (value.front() == '"' || value.front() == '\''))
        {
            return value.substr(1, value.size() - 2);
        }
        return value;
    }

    // Whether a skill's SKILL.md names the player in its frontmatter's
    // `ghost-targets` (D4): `ghost-targets: [editor, player]`, one word, or
    // `- player` lines under the key, as ghost-mcp.py and ghost-agent read it.
    bool IsSkillForPlayer(const std::filesystem::path& skillFile)
    {
        std::ifstream file(skillFile, std::ios::binary);
        std::string line;
        if (!std::getline(file, line) || Trimmed(line) != "---")
        {
            return false;
        }
        bool isUnderTargets = false;
        while (std::getline(file, line))
        {
            std::string stripped = Trimmed(line);
            if (stripped == "---")
            {
                break;
            }
            std::vector<std::string> targets;
            if (isUnderTargets && stripped.rfind("- ", 0) == 0)
            {
                targets.push_back(Unquoted(stripped.substr(2)));
            }
            else
            {
                isUnderTargets = false;
                size_t colon = line.find(':');
                if (colon == std::string::npos || line[0] == ' ' || line[0] == '\t' ||
                    Trimmed(line.substr(0, colon)) != "ghost-targets")
                {
                    continue;
                }
                std::string value = Trimmed(line.substr(colon + 1));
                isUnderTargets = value.empty();
                if (value.size() >= 2 && value.front() == '[' && value.back() == ']')
                {
                    value = value.substr(1, value.size() - 2);
                }
                size_t start = 0;
                while (start <= value.size() && !value.empty())
                {
                    size_t comma = value.find(',', start);
                    targets.push_back(Unquoted(value.substr(start, comma == std::string::npos ? std::string::npos
                                                                                                 : comma - start)));
                    if (comma == std::string::npos)
                    {
                        break;
                    }
                    start = comma + 1;
                }
            }
            for (std::string target : targets)
            {
                std::transform(target.begin(), target.end(), target.begin(),
                               [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
                if (target == "player")
                {
                    return true;
                }
            }
        }
        return false;
    }

    // The skills of the project's own .claude/skills/ that are meant for a
    // player, copied whole into the export's .claude/skills/ (D1: the
    // project's repository is where they are made; the export is a copy).
    // A file of one that names a path climbing out of its folder ("../") is
    // said in the log, since that path is not in the export. The names of
    // those copied.
    std::vector<std::string> CopyPlayerSkills(const std::filesystem::path& projectDirectory,
                                              const std::filesystem::path& skillsDestination, std::string& failure)
    {
        std::vector<std::string> copied;
        std::filesystem::path skillsSource = projectDirectory / ".claude" / "skills";
        std::error_code error;
        std::vector<std::filesystem::path> folders;
        for (std::filesystem::directory_iterator iterator(skillsSource, error), end; !error && iterator != end;
             iterator.increment(error))
        {
            if (iterator->is_directory() && std::filesystem::is_regular_file(iterator->path() / "SKILL.md"))
            {
                folders.push_back(iterator->path());
            }
        }
        std::sort(folders.begin(), folders.end());
        for (const std::filesystem::path& folder : folders)
        {
            if (!IsSkillForPlayer(folder / "SKILL.md"))
            {
                continue;
            }
            std::string name = folder.filename().u8string();
            std::filesystem::create_directories(skillsDestination, error);
            std::error_code copyError;
            std::filesystem::copy(folder, skillsDestination / folder.filename(),
                                  std::filesystem::copy_options::recursive, copyError);
            if (copyError)
            {
                failure = "Could not copy the skill " + name + " into the export: " + copyError.message();
                return copied;
            }
            for (std::filesystem::recursive_directory_iterator iterator(folder, error), end;
                 !error && iterator != end; iterator.increment(error))
            {
                if (!iterator->is_regular_file())
                {
                    continue;
                }
                std::ifstream file(iterator->path(), std::ios::binary);
                std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
                if (contents.find("../") != std::string::npos || contents.find("..\\") != std::string::npos)
                {
                    LogService::Log("[Build] The skill " + name + "'s " +
                                    std::filesystem::relative(iterator->path(), folder).generic_u8string() +
                                    " names a path out of its folder (\"../\"), which the export does not carry.");
                }
            }
            copied.push_back(name);
        }
        return copied;
    }

    // Lays what an agent needs into the folder of a Windows export with the
    // agent server (D5): the bridge in .claude/ with .claude/ghost-agent.json, which tells
    // it the player and the game, the skills meant for a player in
    // .claude/skills/, .mcp.json naming the bridge for a Claude Code session
    // opened in the folder, and a CLAUDE.md saying what the folder is. A
    // missing bridge (an editor built before it carried one) is said and is
    // no failure: the skills still go. Empty when it went well, else why not.
    std::string CarryAgentKit(const std::filesystem::path& destination, const std::filesystem::path& projectDirectory,
                              const std::string& title, const std::string& playerFile)
    {
        std::filesystem::path agentFolder = destination / ".claude";
        std::error_code error;
        std::filesystem::create_directories(agentFolder, error);
        if (error)
        {
            return "Could not make the export's .claude folder: " + error.message();
        }

        std::string failure;
        std::vector<std::string> skills = CopyPlayerSkills(projectDirectory, agentFolder / "skills", failure);
        if (!failure.empty())
        {
            return failure;
        }

        std::filesystem::path bridge = std::filesystem::absolute(kWindowsAgentBridgeFile, error);
        bool hasBridge = std::filesystem::is_regular_file(bridge, error);
        if (hasBridge)
        {
            std::filesystem::copy_file(bridge, agentFolder / "ghost-agent.exe",
                                       std::filesystem::copy_options::overwrite_existing, error);
            if (error)
            {
                return "Could not put the agent bridge in: " + error.message();
            }
        }
        else
        {
            LogService::Log("[Build] This editor carries no agent bridge (" + std::string(kWindowsAgentBridgeFile) +
                            "): the export has its skills but no tools for an agent to drive it with.");
        }

        std::string projectId;
        {
            std::ifstream manifestIn(projectDirectory / "project.json");
            nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
            if (manifest.is_object())
            {
                projectId = manifest.value("id", std::string());
            }
        }
        nlohmann::json facts = {{"player", playerFile}, {"title", title}, {"projectId", projectId}};
        nlohmann::json servers = nlohmann::json::object();
        if (hasBridge)
        {
            servers["ghost-game"] = {{"command", ".claude/ghost-agent.exe"}, {"args", nlohmann::json::array()}};
        }
        nlohmann::json mcp = {{"mcpServers", servers}};

        std::string skillList;
        for (const std::string& skill : skills)
        {
            skillList += "- `" + skill + "` (`.claude/skills/" + skill + "/SKILL.md`)\n";
        }
        std::string guide =
            "# " + title + " (dev export)\n\n"
            "This folder is a dev export of " + title + ", a game made with Ghost Engine: " + playerFile +
            " is the game. It is meant for testing, by people and by agents, and is not the game as it is sold.\n\n" +
            (hasBridge
                 ? "## Driving the game\n\n"
                   "`.mcp.json` names `.claude/ghost-agent.exe`, an MCP server (`ghost-game`) that starts the game "
                   "(`start_game`, with saves, settings and achievements of the agent's own, apart from those of "
                   "whoever plays it here), plays it (`press_keys`, `click`, `type_text`, `scroll`, `look`, `gamepad`, then "
                   "`release`), looks at it (`screenshot`), runs its commands (`get_state`, `pause`, `step_frames`, "
                   "`read_log` and the game's own) and stops it (`stop_game`). Approve the server when Claude Code "
                   "asks.\n\n"
                 : std::string()) +
            "## Skills\n\n" +
            (skills.empty() ? std::string("This export carries no skills.\n")
                            : "These are the game's own skills for an agent, made in its repository and copied here "
                              "when the export was made. Do not edit them here: a change is made in the game's "
                              "repository and comes with the next export.\n\n" +
                                  skillList);

        auto writeText = [](const std::filesystem::path& path, const std::string& text, std::string& writeFailure)
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file << text;
            if (!file.good())
            {
                writeFailure = "Could not write " + path.filename().u8string() + " into the export.";
            }
        };
        writeText(agentFolder / "ghost-agent.json", facts.dump(2) + "\n", failure);
        if (failure.empty() && hasBridge)
        {
            writeText(destination / ".mcp.json", mcp.dump(2) + "\n", failure);
        }
        if (failure.empty())
        {
            writeText(destination / "CLAUDE.md", guide, failure);
        }
        if (failure.empty())
        {
            LogService::Log("[Build] The export carries " + std::to_string(skills.size()) +
                            " skill(s) for an agent" + (hasBridge ? " and the agent bridge." : "."));
        }
        return failure;
    }

    // The manifest's "version": the project's own number for what it hands
    // out, a whole number from 1, which the project raises itself before an
    // export. Anything else, or none, is no version (0).
    int ReadProjectVersion(const std::filesystem::path& projectDirectory)
    {
        return LocalDataService::ReadGameDetails(projectDirectory.string()).version;
    }

    // An export's name before " - Dev" and the bundle's extension: the title
    // as ExportName makes it, then the project's version, if it has one
    // ("Desert Sweepers 12"), so each version's export is a folder of its own.
    // The player inside keeps the title alone (<title>.exe).
    std::string VersionedExportName(const std::string& title, int version, bool isForWindows)
    {
        std::string name = ExportName(title, isForWindows);
        if (version > 0)
        {
            name += " " + std::to_string(version);
        }
        return name;
    }
}

EditorUIExportScene::EditorUIExportScene(EditorUI& in_ui) : AEditorUIScene(in_ui)
{
}

void EditorUIExportScene::GatherPrograms(int windowWidth, int windowHeight)
{
    {
        std::lock_guard<std::mutex> lock(g_exportMutex);
        if (!g_areProgramsAwaited)
        {
            return;
        }
    }
    GameHost* gameHost = Contexts::Get<GameHost>();
    bool isOver = gameHost->ActiveGame() == nullptr ||
                  std::chrono::steady_clock::now() - programsAskedAt > kProgramsWait;
    if (!isOver)
    {
        int framebufferWidth = 0;
        int framebufferHeight = 0;
        Contexts::Get<WindowService>()->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
        GameViewport viewport;
        viewport.framebufferWidth = framebufferWidth;
        viewport.framebufferHeight = framebufferHeight;
        viewport.panelWidth = static_cast<float>(windowWidth);
        viewport.panelHeight = static_cast<float>(windowHeight);
        const GameView view = gameHost->ActiveView();
        gameHost->SetActiveView(GameView::Game);
        gameHost->RenderProjectGame(viewport, Theme::Background);
        gameHost->SetActiveView(view);
        Contexts::Get<AssetService>()->LoadRequestedAssetsNow();
        isOver = !gameHost->IsGameLoading() && !GLProgram::IsWarmingUp() && programsSettling.HasSettled();
    }
    if (isOver)
    {
        std::vector<GLProgram::ProgramFile> programs = GLProgram::FilesOfProgramsInUse();
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportPrograms = std::move(programs);
        g_areProgramsAwaited = false;
    }
}

void EditorUIExportScene::DrawScene(int win_w, int win_h)
{
    if (g_isExporting.load()) 
    {
        // Under the backdrop, which covers it.
        GatherPrograms(win_w, win_h);
        BendGUI::DrawPanel(0, 0, win_w, win_h, Theme::Background); // Backdrop
        
        float panelW = 400.0f;
        float panelH = 150.0f;
        float panelX = (win_w - panelW) / 2.0f;
        float panelY = (win_h - panelH) / 2.0f;

        BendGUI::DrawText("Building...", panelX + 30.0f, panelY + 40.0f, 0.6f, Theme::TextLightGray);

        float barW = panelW - 60.0f;
        // A hairline track and a fill of the same thickness.
        float barH = 0.5f;
        float barX = panelX + 30.0f;
        float barY = panelY + 65.0f;
        float barRadius = barH / 2.0f;

        BendGUI::DrawPanel(barX, barY, barW, barH, Theme::Border, barRadius); // Track
        float fillW = barW * g_exportProgress.load();
        if (fillW >= barH)
        {
            BendGUI::DrawPanel(barX, barY, fillW, barH, Theme::AppSign, barRadius); // Fill
        }

        std::string statusText;
        {
            std::lock_guard<std::mutex> lock(g_exportMutex);
            statusText = g_exportStatus;
        }
        if (statusText.length() > 40)
        {
            statusText = statusText.substr(0, 37) + "...";
        }
        BendGUI::DrawText(statusText, barX, barY + 30.0f, 0.4f, Theme::TextGray);
        
        float btnW = 90.0f;
        float btnH = Theme::HeightButton;
        float btnX = panelX + panelW - 30.0f - btnW;
        float btnY = barY + 35.0f;

        bool cancelClicked = BendGUI::DrawButtonWithText(btnX, btnY, btnW, btnH, "Cancel", Theme::Button, Theme::ButtonHover,
                                                         Theme::TextLightGray, 0.5f, Theme::RadiusButton, Theme::StrokeRegular,
                                                         Theme::Border);
        
        if (cancelClicked)
        {
            CancelExport();
        }
    }
    else
    {
        ui.SetScene(EditorScene::Project);
    }
}

EditorUIExportScene::Outcome EditorUIExportScene::ReadOutcome()
{
    std::lock_guard<std::mutex> lock(g_exportMutex);
    return g_exportOutcome;
}

std::filesystem::path EditorUIExportScene::HistoryPath(const std::string& projectDirectory)
{
    return std::filesystem::u8path(projectDirectory) / "export" / "history.json";
}

nlohmann::json EditorUIExportScene::ReadHistory(const std::string& projectDirectory)
{
    std::string bytes;
    if (projectDirectory.empty() || !SaveFiles::Read(HistoryPath(projectDirectory).u8string(), bytes))
    {
        return nlohmann::json::array();
    }
    nlohmann::json history = nlohmann::json::parse(bytes, nullptr, false);
    if (!history.is_object() || !history.contains("exports") || !history["exports"].is_array())
    {
        return nlohmann::json::array();
    }
    return history["exports"];
}

std::string EditorUIExportScene::ManifestKey(const std::string& projectDirectory)
{
    std::ifstream manifestIn(std::filesystem::u8path(projectDirectory) / "project.json");
    if (!manifestIn.is_open())
    {
        return std::string();
    }
    nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
    if (!manifest.is_object())
    {
        return std::string();
    }
    manifest.erase("version");
    char key[17];
    std::snprintf(key, sizeof(key), "%016llx", (unsigned long long)std::hash<std::string>()(manifest.dump()));
    return key;
}

std::string EditorUIExportScene::FindChangeSince(const std::string& projectDirectory, long long sinceMilliseconds,
                                                 const std::string& manifestKey)
{
    namespace fs = std::filesystem;
    if (projectDirectory.empty())
    {
        return std::string();
    }
    if (!manifestKey.empty() && ManifestKey(projectDirectory) != manifestKey)
    {
        return "project.json";
    }
    // What the export copies (StartModuleExport), its code too: the module
    // is built from it. The manifest is the key's.
    const std::vector<std::string> notCarried = {"export", "build", "cache", "project_log.txt", "project.json"};
    fs::path root = fs::u8path(projectDirectory);
    // What neither export carries; a path one of them alone leaves out is in
    // the other.
    std::vector<fs::path> leavesOut;
    {
        const std::vector<fs::path> shippingLeavesOut = ExportSettings::Read(root, false).leavesOut;
        for (const fs::path& path : ExportSettings::Read(root, true).leavesOut)
        {
            if (std::find(shippingLeavesOut.begin(), shippingLeavesOut.end(), path) != shippingLeavesOut.end())
            {
                leavesOut.push_back(path);
            }
        }
    }
    auto isUnder = [](const fs::path& relative, const fs::path& folder)
    {
        return std::mismatch(folder.begin(), folder.end(), relative.begin(), relative.end()).first == folder.end();
    };
    // A file's time as the system's clock tells it.
    auto fileNow = fs::file_time_type::clock::now();
    auto systemNow = std::chrono::system_clock::now();
    auto milliseconds = [&](fs::file_time_type written)
    {
        auto system = systemNow + std::chrono::duration_cast<std::chrono::system_clock::duration>(written - fileNow);
        return std::chrono::duration_cast<std::chrono::milliseconds>(system.time_since_epoch()).count();
    };
    std::error_code error;
    for (fs::recursive_directory_iterator iterator(root, fs::directory_options::skip_permission_denied, error), end;
         !error && iterator != end; iterator.increment(error))
    {
        fs::path relative = iterator->path().lexically_relative(root);
        bool isFolder = iterator->is_directory(error);
        bool isPassedOver = false;
        if (iterator.depth() == 0)
        {
            std::string name = iterator->path().filename().u8string();
            isPassedOver = IsHiddenEntry(iterator->path()) || Constants::IsModuleArtefact(iterator->path()) ||
                           std::find(notCarried.begin(), notCarried.end(), name) != notCarried.end();
        }
        isPassedOver = isPassedOver || std::any_of(leavesOut.begin(), leavesOut.end(), [&](const fs::path& folder)
        {
            return isUnder(relative, folder);
        });
        if (isPassedOver)
        {
            if (isFolder)
            {
                iterator.disable_recursion_pending();
            }
            continue;
        }
        // A folder's time changes when a file in it comes or goes.
        std::error_code timeError;
        fs::file_time_type written = iterator->last_write_time(timeError);
        if (!timeError && milliseconds(written) > sinceMilliseconds)
        {
            return relative.generic_u8string();
        }
    }
    return std::string();
}

std::filesystem::path EditorUIExportScene::HostExportPath(const std::string& projectDirectory,
                                                          const std::string& title, bool development)
{
    return std::filesystem::path(projectDirectory) / "export" /
           ExportFileName(title, ReadProjectVersion(projectDirectory), HostPlatform(), development);
}

std::string EditorUIExportScene::ExportFileName(const std::string& title, int version, const std::string& platform,
                                                bool development)
{
    const bool isForWindows = platform == "windows";
    return VersionedExportName(title, version, isForWindows) + (development ? kDevelopmentSuffix : "") +
           (isForWindows ? "" : ".app");
}

std::filesystem::path EditorUIExportScene::HostExportExecutable(const std::filesystem::path& application,
                                                                const std::string& title)
{
#ifdef _WIN32
    // Named after the game, as the export names it, whatever the folder is.
    return application / (ExportName(title, true) + ".exe");
#else
    (void)title;
    // The player's executable keeps its own name inside the renamed bundle.
    return application / "Contents" / "MacOS" / "GhostPlayer";
#endif
}

bool EditorUIExportScene::IsDevelopmentDefault()
{
    // Only where a prod export cannot be made: a development editor's own
    // player carries the server (a Mac's Debug one). A Windows editor that
    // carries the server-free Windows player exports a prod game by default,
    // the development editor as the shipping one does (the user's word,
    // 2026-12-13, drive-exports.md D5); a dev export is asked for
    // (export_project {"kind": "dev"}).
#if defined(GHOST_AGENT_SERVER) && defined(GHOST_DEVELOPMENT_EDITOR)
#ifdef _WIN32
    return !CarriesWindowsPlayer();
#else
    return true;
#endif
#else
    return false;
#endif
}

bool EditorUIExportScene::CarriesAgentServer(const std::string& projectDirectory, const std::string& platform)
{
#ifdef _WIN32
    bool shipsCarriedPlayer = platform == "windows" && CarriesWindowsPlayer();
#else
    bool shipsCarriedPlayer = platform == "windows";
#endif
    // The editor's own player has the server in it whatever the project says.
    return (!shipsCarriedPlayer && IsDevelopmentDefault()) ||
           ExportSettings::Read(std::filesystem::path(projectDirectory), true).carriesAgentServer;
}

std::string EditorUIExportScene::KindUnavailability(const std::string& platform, bool development)
{
    ProjectService& projectService = *Contexts::Get<ProjectService>();
    std::string directory = projectService.ActiveProjectDirectory();
    {
        // A build of its own makes what it makes, whichever kind is asked for.
        std::lock_guard<std::mutex> lock(projectService.projectMutex);
        if (!projectService.activeProjectBuild.empty())
        {
            return "";
        }
    }
    if (directory.empty())
    {
        // StartProjectBuild says why nothing is exported.
        return "";
    }
    const ExportSettings settings = ExportSettings::Read(std::filesystem::path(directory), development);
    if (!settings.problem.empty())
    {
        return settings.problem;
    }

    std::error_code error;
#ifdef _WIN32
    bool shipsCarriedPlayer = platform == "windows" && CarriesWindowsPlayer();
#else
    bool shipsCarriedPlayer = platform == "windows";
#endif
    if (shipsCarriedPlayer)
    {
        // The player an editor carries for Windows is a shipping one; the
        // agent server is in the runtime carried beside it.
        if (settings.carriesAgentServer &&
            !std::filesystem::is_regular_file(std::filesystem::absolute(Constants::WindowsDevelopmentRuntimeFile,
                                                                        error),
                                              error))
        {
            return "This editor carries no development runtime for Windows (" +
                   Constants::WindowsDevelopmentRuntimeFile + "): build it again.";
        }
        return "";
    }
    if (IsDevelopmentDefault())
    {
        return development ? std::string()
                           : std::string("A Debug editor's player carries the agent server, so all its exports are "
                                         "dev ones: a prod export is made by a Release editor.");
    }
#ifdef _WIN32
    return settings.carriesAgentServer
               ? std::string("This Windows editor carries no development runtime, which the project's dev export asks "
                             "for (\"agentServer\"): it is made by a Debug editor, or by a Mac.")
               : std::string();
#else
    if (settings.carriesAgentServer &&
        !std::filesystem::is_regular_file(std::filesystem::absolute(Constants::DevelopmentRuntimeFile, error), error))
    {
        return "This editor carries no development runtime (" + Constants::DevelopmentRuntimeFile + ").";
    }
    return "";
#endif
}

bool EditorUIExportScene::CancelExport()
{
    if (!g_isExporting.load())
    {
        return false;
    }
    // The worker sees it at its next step and takes away what it made; the
    // screen goes at once, as it always has.
    g_exportCancelled.store(true);
    SetStatus("Cancelling...");
    g_isExporting.store(false);
    LogService::Log("[Build] Export cancelled.");
    return true;
}

int EditorUIExportScene::StartProjectBuild(bool revealWhenDone, ProjectBuilder::Target target, bool development)
{
    if (g_isExporting.load())
    {
        return 0;
    }

    ProjectService& projectService = *Contexts::Get<ProjectService>();

    // The directory through the accessor, not the field: a project the editor
    // made carries none, because its id and the projects directory are where it
    // lives. Outside the lock below, because the accessor takes it itself.
    std::string directory = projectService.ActiveProjectDirectory();

    std::string title;
    std::string module;
    std::vector<std::string> command;
    std::string product;
    std::string optimization;
    {
        std::lock_guard<std::mutex> lock(projectService.projectMutex);
        title = projectService.activeProjectTitle;
        module = projectService.activeProjectModule;
        command = projectService.activeProjectBuild;
        product = projectService.activeProjectProduct;
        optimization = projectService.activeProjectOptimization;
    }

    if (buildThread.joinable())
    {
        buildThread.join();
    }
    int run = BeginOutcome();
    {
        // Known before anything can refuse it, so one refused says which it was.
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportOutcome.isDevelopment = development;
    }
    if (!directory.empty())
    {
        ExportStart start;
        start.directory = directory;
        start.version = ReadProjectVersion(directory);
        start.platform = target == ProjectBuilder::Target::WindowsX64 ? "windows" : HostPlatform();
        start.isDevelopment = development;
        start.startedAt = NowMilliseconds();
        start.manifestKey = ManifestKey(directory);
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportStart = start;
    }

    if (directory.empty())
    {
        // A project the editor made and nothing has been said to yet. It has no
        // directory because there has been nothing to put in one.
        FailExport("Nothing to export yet: this project has not been saved.");
        return run;
    }

    if (command.empty())
    {
        // As the editor built it, so the module it tested is the one shipped.
        ProjectBuilder::Project project{directory, module, command, optimization};
        if (!ProjectBuilder::IsBuiltByEditor(project))
        {
            // Neither a build of its own nor a src/ the editor could build.
            FailExport("This project has nothing to build: no build command and no src/.");
            return run;
        }

        StartModuleExport(project, title, revealWhenDone, development, target);
        return run;
    }

#ifdef _WIN32
    // A build of its own makes its own program, for this machine: the
    // carried player is only for a module the editor builds.
    target = ProjectBuilder::Target::Host;
#endif
    if (target != ProjectBuilder::Target::Host)
    {
        FailExport(kOwnBuildIsHostOnly);
        return run;
    }

    LogService::Log("[Build] " + command[0] + " in " + directory);
    g_isExporting.store(true);
    g_exportProgress.store(0.0f);
    SetStatus("Starting " + command[0] + "...");

    buildThread = std::thread([directory, command, product, revealWhenDone]()
    {
        auto startTime = std::chrono::steady_clock::now();
        float progress = 0.0f;

        // The arguments come out of the project's manifest, and a manifest is a
        // file the editor was pointed at, not a command line it wrote: they go
        // to the program as they are, never through a shell.
        int status = Process::RunStreaming({command, directory, true}, [&](const std::string& line)
        {
            if (!g_isExporting.load())
            {
                SetStatus("Cancelling...");
                return false;
            }

            if (!line.empty())
            {
                SetStatus(line);
            }

            // A guess, and honest about it: a build's line count is not a
            // fraction of anything, so the bar creeps and stops short of full
            // until the process actually exits.
            progress = std::min(progress + 0.02f, 0.95f);
            g_exportProgress.store(progress);
            return true;
        });

        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - startTime).count();

        if (!g_isExporting.load())
        {
            FinishOutcome(false, "Cancelled.");
            return;
        }

        if (status != 0)
        {
            FinishOutcome(false, "The build failed (exit " + std::to_string(status) + "); the log has its output.");
            SetStatus("Build failed. See the line above.");
            LogService::Log("[Build] Failed after " + std::to_string(elapsed) + "s.");
            g_exportProgress.store(1.0f);
            std::this_thread::sleep_for(std::chrono::seconds(3));
            g_isExporting.store(false);
            return;
        }

        std::string builtPath = product.empty()
            ? directory
            : (std::filesystem::path(directory) / product).string();

        SetStatus("Built " + std::filesystem::path(builtPath).filename().string());
        LogService::Log("[Build] Done in " + std::to_string(elapsed) + "s: " + builtPath);
        g_exportProgress.store(1.0f);
        FinishOutcome(true, "Built " + builtPath + ".", builtPath);

        if (revealWhenDone && std::filesystem::exists(builtPath))
        {
            Reveal(builtPath);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        g_isExporting.store(false);
    });
    return run;
}

const char* EditorUIExportScene::HostPlatform()
{
#ifdef _WIN32
    return "windows";
#else
    return "macos";
#endif
}

ProjectBuilder::Target EditorUIExportScene::PlatformTarget(const std::string& platform)
{
#ifdef _WIN32
    // The carried Release player, where there is one: the editor's own is a
    // Debug one, whose C runtime only the Build Tools install.
    (void)platform;
    return CarriesWindowsPlayer() ? ProjectBuilder::Target::WindowsX64 : ProjectBuilder::Target::Host;
#else
    return (platform == "windows") ? ProjectBuilder::Target::WindowsX64 : ProjectBuilder::Target::Host;
#endif
}

std::string EditorUIExportScene::PlatformUnavailability(const std::string& platform)
{
    if (platform == HostPlatform())
    {
        return "";
    }
#ifdef _WIN32
    return "A Mac export is made on a Mac: this editor runs on Windows.";
#else
    // The project before the editor: a build of its own is the same whichever
    // tools this Mac has.
    {
        ProjectService& projectService = *Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService.projectMutex);
        if (!projectService.activeProjectBuild.empty())
        {
            return kOwnBuildIsHostOnly;
        }
    }
    if (!CarriesWindowsPlayer())
    {
        return kNoWindowsPlayer;
    }
    // Said after "The game needs a compiler to build, and " elsewhere, so it
    // starts in lower case.
    std::string problem = DeveloperTools::LocateWindowsCross().problem;
    if (!problem.empty())
    {
        problem[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(problem[0])));
    }
    return problem;
#endif
}

EditorUIExportScene::~EditorUIExportScene()
{
    // Stop a build that is still running, then wait for it: the status line it
    // writes to belongs to this object.
    g_isExporting.store(false);
    if (buildThread.joinable())
    {
        buildThread.join();
    }
}

void EditorUIExportScene::StartModuleExport(const ProjectBuilder::Project& project, const std::string& title,
                                            bool revealWhenDone, bool development, ProjectBuilder::Target target)
{
    // A Windows export ships the Release Windows player the editor carries
    // (sands-engine.md E11a), with the C++ runtime's DLLs beside it: one made
    // on a Mac, laid out as an export made on Windows is, and one made by a
    // Windows Debug editor, whose own player imports the Debug C runtime.
    bool shipsCarriedPlayer = target == ProjectBuilder::Target::WindowsX64;
#ifdef _WIN32
    bool isForWindows = true;
    bool isWindowsCross = false;
#else
    bool isForWindows = shipsCarriedPlayer;
    bool isWindowsCross = shipsCarriedPlayer;
#endif

    // The player sits in our own bundle, and the working directory is that
    // bundle's Resources (PlatformService::SetupWorkingDirectory), which is what
    // the relative path in Constants is relative to.
    std::filesystem::path playerSource =
        std::filesystem::absolute(shipsCarriedPlayer ? Constants::WindowsPlayerDir : Constants::PlayerApp);
    if (!std::filesystem::is_directory(playerSource))
    {
        FailExport(shipsCarriedPlayer ? kNoWindowsPlayer : "The player is missing from this build.");
        return;
    }

    // A player runs what it ships with without asking: an export of code the
    // project was never trusted with would be the one way round the question
    // the editor asks before building it (every-project-native.md D8).
    if (!ProjectService::IsCodeTrusted(project.directory, {ProjectBuilder::SourceTreeHash(project)}))
    {
        FailExport("This project's code is not trusted yet: open it and choose Build it first.");
        return;
    }

    // The bundle is named after the project, so what lands in Finder or
    // Explorer is what the user called it (ExportName). For Windows it is a
    // folder, the player inside it named <title>.exe; one made on a Mac sits
    // beside the <title>.app a Mac export makes, which the .app tells apart.
    // The project's version, if its manifest has one, follows the title
    // (VersionedExportName); the player keeps the title alone.
    std::string bundleName = ExportName(title, isForWindows);
    std::string kindName = VersionedExportName(title, ReadProjectVersion(project.directory), isForWindows) +
                           (development ? kDevelopmentSuffix : "");
    std::string destinationName = shipsCarriedPlayer ? kindName : kindName + Constants::ExportedPlayerSuffix;

    // What the project puts into this one of its two exports.
    std::string kindWhyNot = KindUnavailability(isForWindows ? "windows" : "macos", development);
    if (!kindWhyNot.empty())
    {
        FailExport(kindWhyNot);
        return;
    }
    const ExportSettings settings = ExportSettings::Read(std::filesystem::path(project.directory), development);
    for (const std::filesystem::path& relative : settings.ownLeavesOut)
    {
        std::error_code missingError;
        if (!std::filesystem::exists(std::filesystem::path(project.directory) / relative, missingError))
        {
            LogService::Log("[Build] project.json's exports." + std::string(development ? "dev" : "prod") +
                            ".leavesOut names " + relative.generic_u8string() + ", which the project does not have.");
        }
    }

    // One with the agent server (drive-exports.md M3): the player's runtime
    // replaced by the one with the server and its token, where the player
    // does not carry it already (a Debug Mac editor's does, in every export).
    const bool isServerInPlayer = !shipsCarriedPlayer && IsDevelopmentDefault();
    const bool carriesAgentServer = settings.carriesAgentServer || isServerInPlayer;
    if (isServerInPlayer && !settings.carriesAgentServer)
    {
        LogService::Log("[Build] This editor's own player carries the agent server, so the export does too, though "
                        "the project does not ask for it.");
    }
    std::filesystem::path developmentRuntime;
    std::string playerRuntimeSubpath;
    if (settings.carriesAgentServer && !isServerInPlayer)
    {
        developmentRuntime = std::filesystem::absolute(shipsCarriedPlayer ? Constants::WindowsDevelopmentRuntimeFile
                                                                          : Constants::DevelopmentRuntimeFile);
        playerRuntimeSubpath = shipsCarriedPlayer ? Constants::WindowsPlayerRuntimeSubpath
                                                  : Constants::PlayerRuntimeSubpath;
    }
    {
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_exportOutcome.hasAgentServer = carriesAgentServer;
    }
    std::filesystem::path destination = std::filesystem::path(project.directory) / "export" / destinationName;
    std::string modulesSubdir = shipsCarriedPlayer ? Constants::WindowsPlayerModulesSubdir
                                                   : Constants::PlayerModulesSubdir;
    std::string resourcesSubdir = shipsCarriedPlayer ? Constants::WindowsPlayerResourcesSubdir
                                                     : Constants::PlayerResourcesSubdir;
    std::string moduleFile = shipsCarriedPlayer ? project.module + ".dll" : Constants::ModuleFileName(project.module);

    LogService::Log("[Build] Exporting the project to " + destination.string());
    // Not for Windows from a Mac, whose programs are another platform's.
    const bool shipsPrograms = !isWindowsCross;
    programsSettling = PictureSettling();
    programsAskedAt = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(g_exportMutex);
        g_areProgramsAwaited = shipsPrograms;
        g_exportPrograms.clear();
    }
    g_isExporting.store(true);
    g_exportProgress.store(0.0f);
    SetStatus(isWindowsCross ? "Building the game for Windows..." : "Building the game...");

    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    buildThread = std::thread([playerSource, destination, bundleName, modulesSubdir, resourcesSubdir, moduleFile,
                               project, builder, revealWhenDone, target, shipsCarriedPlayer, isWindowsCross,
                               isForWindows, developmentRuntime, playerRuntimeSubpath, development, settings,
                               carriesAgentServer, title, shipsPrograms]()
    {
        // Whatever fails, no half-made application is left where a whole one
        // is expected — except one still running, which is not touched.
        // Cancel is a failure too, said as one, with no screen to linger on.
        auto fail = [destination](const std::string& status)
        {
            std::error_code removeError;
            if (!HoldsRunningProgram(destination))
            {
                std::filesystem::remove_all(destination, removeError);
            }
            FinishOutcome(false, status);
            if (g_exportCancelled.load())
            {
                LogService::Log("[Build] The export stopped; " + destination.string() + " was taken away.");
                return;
            }
            SetStatus(status);
            LogService::Log("[Build] " + status);
            g_exportProgress.store(1.0f);
            std::this_thread::sleep_for(std::chrono::seconds(3));
            g_isExporting.store(false);
        };
        // Asked between the steps: Cancel stops the export at the next one.
        auto isCancelled = [&fail]()
        {
            if (!g_exportCancelled.load())
            {
                return false;
            }
            fail("Cancelled.");
            return true;
        };

        // The module first, from the cache or a fresh build: the kind the
        // editor runs where the project asks for its developers' code, and
        // one with that code left out of the compile everywhere else
        // (ProjectBuilder::Kind) — for Windows from a Mac, the same code
        // cross-built. A project that does not build is not shipped, and
        // finding that out first means nothing has been copied yet.
        ProjectBuilder::Result built =
            builder->BuildNow(project, target,
                              settings.compilesDeveloperCode ? ProjectBuilder::Kind::Development
                                                             : ProjectBuilder::Kind::Shipping);
        if (!built.Succeeded())
        {
            LogService::Log("[Build] The game did not build:\n" + built.diagnostics);
            fail(isWindowsCross ? "The game does not build for Windows; nothing was exported. The log says why."
                                : "The game does not build; nothing was exported.");
            return;
        }

        if (isCancelled())
        {
            return;
        }
        g_exportProgress.store(0.3f);
        SetStatus("Copying the player...");

        std::error_code error;
        if (HoldsRunningProgram(destination))
        {
            fail("Close the running game first: the previous export of it is still open (stop_export, if "
                 "run_export started it), or an agent's session still runs its .claude/ghost-agent.exe.");
            return;
        }
        std::filesystem::remove_all(destination, error);
        if (std::filesystem::exists(destination, error))
        {
            fail("Close the running game first: the previous export could not be replaced.");
            return;
        }
        std::filesystem::create_directories(destination.parent_path(), error);
        std::filesystem::copy(playerSource, destination,
                              std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::copy_symlinks, error);
        if (error)
        {
            fail("Could not copy the player: " + error.message());
            return;
        }
        if (!developmentRuntime.empty())
        {
            std::filesystem::copy_file(developmentRuntime, destination / playerRuntimeSubpath,
                                       std::filesystem::copy_options::overwrite_existing, error);
            if (error)
            {
                fail("Could not put the development runtime in: " + error.message());
                return;
            }
        }
        std::filesystem::path playerExecutable = destination / (bundleName + ".exe");
        if (isForWindows && shipsCarriedPlayer)
        {
            // Steam's library, which the player carries when the editor was
            // built with the Steamworks SDK (sands-engine.md E12): kept for a
            // game on Steam, which cannot be exported without it, and dropped
            // from any other, which has no business with Steam.
            const std::filesystem::path steamLibrary = destination / "steam_api64.dll";
            if (!settings.steamAppId.is_null())
            {
                if (!std::filesystem::is_regular_file(steamLibrary, error))
                {
                    fail("The project names a Steam app, but this editor's player has no steam_api64.dll: "
                         "build the editor with the Steamworks SDK (BUILD.md, \"Steam\").");
                    return;
                }
            }
            else
            {
                std::filesystem::remove(steamLibrary, error);
                error.clear();
            }

            // The debug information of what this export ships, in a folder
            // beside it (sands-engine.md E11): the player's, the runtime's it
            // carries and the module's. A crash's minidump names a module and
            // an address, and these turn them into a function and a line, so
            // they are kept with each version handed out and never inside
            // it. One that is missing (a kit built before it kept any) is
            // said and is no failure.
            std::filesystem::path symbols = destination;
            symbols += "-symbols";
            std::filesystem::remove_all(symbols, error);
            std::filesystem::create_directories(symbols, error);
            std::filesystem::path runtimeSymbols =
                developmentRuntime.empty()
                    ? std::filesystem::absolute(Constants::WindowsSymbolsDir) / "ghost-engine-runtime.pdb"
                    : std::filesystem::path(developmentRuntime).replace_extension(".pdb");
            std::filesystem::path moduleSymbols = std::filesystem::path(built.modulePath).replace_extension(".pdb");
            int kept = 0;
            for (const std::filesystem::path& source :
                 {destination / "GhostPlayer.pdb", runtimeSymbols, moduleSymbols})
            {
                std::error_code copyError;
                std::filesystem::copy_file(source, symbols / source.filename(),
                                           std::filesystem::copy_options::overwrite_existing, copyError);
                if (copyError)
                {
                    LogService::Log("[Build] No debug information kept for " + source.filename().string() + ": " +
                                    copyError.message());
                }
                else
                {
                    kept++;
                }
            }
            LogService::Log("[Build] Debug information of " + std::to_string(kept) + " of 3 images kept in " +
                            symbols.string());
        }
        if (isForWindows)
        {
            // The carried player is a copy of a build directory: its debug
            // symbols and incremental-link files are the developer's, not the
            // game's.
            std::vector<std::filesystem::path> developerFiles;
            for (std::filesystem::recursive_directory_iterator iterator(destination, error), end;
                 !error && iterator != end; iterator.increment(error))
            {
                std::string extension = iterator->path().extension().string();
                if (extension == ".pdb" || extension == ".ilk" || extension == ".lib" || extension == ".exp")
                {
                    developerFiles.push_back(iterator->path());
                }
            }
            for (const std::filesystem::path& developerFile : developerFiles)
            {
                std::filesystem::remove(developerFile, error);
            }
            // Named after the game, which is what a player looks for in the
            // folder; nothing in the player reads its own file name.
            std::filesystem::rename(destination / "GhostPlayer.exe", playerExecutable, error);
            if (error)
            {
                fail("Could not name the player " + playerExecutable.filename().string() + ": " + error.message());
                return;
            }
        }

        // What Windows calls the program and shows for it: the game's own in
        // place of the engine's. The icon is read from the project and not
        // from the export, so it may sit among what "exportLeavesOut" names:
        // nothing reads it once the executable carries it. One that is named
        // and cannot be used stops the export, since a game handed out under
        // the engine's icon is not noticed until a player sees it.
        const LocalDataService::GameDetails details = LocalDataService::ReadGameDetails(project.directory);
        const std::string& iconName = settings.icon;
#ifdef _WIN32
        std::string detailsProblem;
        if (!ExecutableResources::SetDetails(playerExecutable,
                                             {(title.empty() ? bundleName : title) + (development ? " Dev" : ""),
                                              details.version,
                                              playerExecutable.filename().u8string(), details.company},
                                             detailsProblem))
        {
            fail("Could not write the game's name into " + playerExecutable.filename().string() + ": " +
                 detailsProblem + ".");
            return;
        }
        std::vector<uint8_t> icon;
        if (!iconName.empty())
        {
            const std::filesystem::path iconPath = std::filesystem::u8path(iconName).lexically_normal();
            std::string problem = "it is not in the project";
            const bool isInProject = !iconPath.is_absolute() && !iconPath.has_root_name() &&
                                     !iconPath.has_root_directory() && *iconPath.begin() != "..";
            std::string bytes;
            bool isRead = false;
            if (isInProject)
            {
                problem = "the file is not there";
                isRead = SaveFiles::Read((std::filesystem::path(project.directory) / iconPath).u8string(), bytes);
                icon.assign(bytes.begin(), bytes.end());
            }
            if (!isRead || !ExecutableResources::SetIcon(playerExecutable, icon, problem))
            {
                fail("The game's icon, " + iconName + ", could not be used: " + problem + ".");
                return;
            }
            LogService::Log("[Build] " + playerExecutable.filename().string() + " wears the game's icon, " +
                            iconName + ".");
        }
        // The engine marks a dev export's icon, so the two are told apart on
        // the desktop and in the taskbar; one the project drew for its dev
        // export goes in as it is. A mark that cannot be made is no reason to
        // hand over nothing: the game has its icon by now.
        if (development && !settings.isOwnIcon)
        {
            std::string problem;
            std::string bytes;
            if (icon.empty() && SaveFiles::Read(DevRibbon::EngineIconFile, bytes))
            {
                icon.assign(bytes.begin(), bytes.end());
            }
            std::vector<uint8_t> marked;
            if (DevRibbon::MarkIcon(icon, marked, problem) &&
                ExecutableResources::SetIcon(playerExecutable, marked, problem))
            {
                LogService::Log("[Build] The dev export's icon has the DEV ribbon.");
            }
            else
            {
                LogService::Log("[Build] The dev export's icon is without the DEV ribbon: " + problem + ".");
            }
        }
#else
        // Windows alone writes a program's resources (UpdateResource).
        if (isForWindows)
        {
            LogService::Log("[Build] An export made on a Mac: " + playerExecutable.filename().string() +
                            " is called Ghost Player in Windows' lists and wears the engine's icon.");
        }
        else if (!iconName.empty())
        {
            LogService::Log("[Build] The game's icon, " + iconName +
                            ", goes only into an export made on Windows; this one is without it.");
        }
#endif

        if (isCancelled())
        {
            return;
        }
        g_exportProgress.store(0.5f);
        SetStatus("Copying the game...");

        std::filesystem::path modulesInBundle = destination / modulesSubdir;
        std::filesystem::create_directories(modulesInBundle, error);
        std::filesystem::path moduleInBundle = modulesInBundle / moduleFile;
        std::filesystem::copy_file(built.modulePath, moduleInBundle, std::filesystem::copy_options::overwrite_existing,
                                   error);
        if (error)
        {
            fail("Could not copy the game's module: " + error.message());
            return;
        }

        // The project, as its game reads it: the manifest, which names the
        // module the player opens, and every file beside it the game may load
        // — its scene, its assets. Not its code, which is in the module, nor
        // the chat, an earlier export, anything hidden, or what its manifest
        // leaves out of both exports or of this one (ExportSettings).
        if (isCancelled())
        {
            return;
        }
        g_exportProgress.store(0.7f);
        SetStatus("Copying the project...");

        std::filesystem::path projectInBundle = destination / resourcesSubdir / Constants::BundledProjectDir;
        std::filesystem::create_directories(projectInBundle, error);
        const std::vector<std::string> leftOut = {"src", "export", "build", "cache", "project_log.txt"};
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(project.directory, error))
        {
            std::string name = entry.path().filename().string();
            if (IsHiddenEntry(entry.path()) || Constants::IsModuleArtefact(entry.path()) ||
                std::find(leftOut.begin(), leftOut.end(), name) != leftOut.end())
            {
                continue;
            }

            std::error_code copyError;
            std::filesystem::copy(entry.path(), projectInBundle / name,
                                  std::filesystem::copy_options::recursive, copyError);
            if (copyError)
            {
                fail("Could not copy " + name + " into the application: " + copyError.message());
                return;
            }
        }
        for (const std::filesystem::path& relative : settings.leavesOut)
        {
            std::error_code removeError;
            std::filesystem::remove_all(projectInBundle / relative, removeError);
        }
        // Its manifest says this export's own icon and Steam app, and nothing
        // of the other's.
        std::string manifestProblem;
        if (!settings.WriteManifest(project.directory, projectInBundle / "project.json", development, manifestProblem))
        {
            fail("Could not write the export's project.json: " + manifestProblem + ".");
            return;
        }

        // The engine build whose player and runtime this export carries,
        // where the player reads it (Constants::BuildVersion) to write it
        // into a crash report beside the game's own number: the runtime's
        // symbols are kept by it. Left out when this editor knows none.
        const std::string engineBuild = Constants::BuildVersion();
        if (!engineBuild.empty())
        {
            std::ofstream buildVersionFile(destination / resourcesSubdir / "build-version.txt", std::ios::trunc);
            buildVersionFile << engineBuild << "\n";
        }

        // The images of the project as it was copied, encoded here, so the
        // player's first start encodes none (E87).
        if (ExportEncodesTextures(project.directory))
        {
            if (isCancelled())
            {
                return;
            }
            g_exportProgress.store(0.72f);
            SetStatus("Encoding the textures...");
            std::filesystem::path textureCache = destination / resourcesSubdir / Constants::BundledTextureCacheDir;
            std::filesystem::create_directories(textureCache, error);
            // Whether the player's driver takes BC7 (sands-engine.md E118
            // a): a Windows player asks for GL 4.6, of which it is a part
            // (GLBridge); a Mac's, what this Mac's driver says.
            const bool playerTakesBc7 = isForWindows || TextureCompression::DriverTakesBc7();
            const bool leavesImagesOut = !ExportKeepsModelImages(project.directory);
            TextureBake::Report baked = TextureBake::Bake(
                projectInBundle, textureCache, Constants::TextureCacheDir(), playerTakesBc7, leavesImagesOut,
                []() { return g_exportCancelled.load(); },
                [](float share) { g_exportProgress.store(0.72f + 0.16f * share); });
            LogService::Log("[Build] Encoded " + std::to_string(baked.images) + " image(s) of " +
                            std::to_string(baked.meshFiles) + " mesh file(s) into the export: " +
                            std::to_string(baked.taken) + " as kept, " + std::to_string(baked.encoded) +
                            " encoded now, " + std::to_string(baked.unreadable) + " left to the player, " +
                            std::to_string(baked.bc7) + " BC7 (" + (playerTakesBc7 ? "taken" : "not taken") +
                            " by the player); " + std::to_string(baked.bytes / (1024 * 1024)) + " MB.");
            if (leavesImagesOut)
            {
                LogService::Log("[Build] Left " + std::to_string(baked.leftOut) +
                                " encoded image(s) out of the models, which carry their keys alone: " +
                                std::to_string(baked.modelBytesBefore / (1024 * 1024)) + " MB of .glb files, now " +
                                std::to_string(baked.modelBytesAfter / (1024 * 1024)) + " MB.");
                for (const std::string& notRewritten : baked.notRewritten)
                {
                    LogService::Log("[Build] Kept the images of " + notRewritten);
                }
            }
            if (isCancelled())
            {
                return;
            }
        }

        // The programs the game is drawn with, so the player's first start
        // on a machine compiles them from its first second and not where
        // each is first drawn (GLProgram::BeginWarmUp).
        if (shipsPrograms)
        {
            if (isCancelled())
            {
                return;
            }
            SetStatus("Gathering the shaders...");
            ShipPrograms(destination / resourcesSubdir / Constants::BundledGlProgramsDir);
            if (isCancelled())
            {
                return;
            }
        }

        // What an agent needs, in a Windows export with the agent server
        // (project-skills.md D2, D5): nothing answers it in another.
        if (isForWindows && carriesAgentServer)
        {
            SetStatus("Adding the agent's kit...");
            std::string kitFailure =
                CarryAgentKit(destination, project.directory, title, playerExecutable.filename().u8string());
            if (!kitFailure.empty())
            {
                fail(kitFailure);
                return;
            }
        }

        if (isForWindows)
        {
            // Windows needs no signature for a program to load, and a folder
            // copied here carries no Mark-of-the-Web; what is checked is that
            // everything the player opens is there — with the carried player,
            // the C++ runtime's DLLs too, which a PC without the Build Tools
            // has nowhere else. A copy that arrives by download is marked,
            // and Windows asks before running it (windows-port.md D8).
            g_exportProgress.store(0.9f);
            SetStatus("Checking the application...");

            std::vector<std::filesystem::path> required = {
                playerExecutable, destination / "ghost-engine-runtime.dll", moduleInBundle,
                projectInBundle / "project.json"};
            if (shipsCarriedPlayer)
            {
                for (const char* library : {"vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll"})
                {
                    required.push_back(destination / library);
                }
            }
            for (const std::filesystem::path& file : required)
            {
                if (!std::filesystem::is_regular_file(file, error))
                {
                    fail("The exported application has no " + file.filename().string() + ".");
                    return;
                }
            }
#ifdef _WIN32
            // The player copied out of a downloaded editor would carry its mark.
            DeleteFileW(playerExecutable.wstring().append(L":Zone.Identifier").c_str());
#endif

            // From a Mac, the folder zipped beside it: what is carried to a
            // Windows PC, as one file, keeping every name as it is.
            std::filesystem::path archive;
            if (isWindowsCross)
            {
                if (isCancelled())
                {
                    return;
                }
                SetStatus("Zipping it for Windows...");
                archive = destination.parent_path() / (destination.filename().string() + ".zip");
                std::filesystem::remove(archive, error);
                std::string output;
                int exitCode = 0;
                if (!Process::RunCapture({{"/usr/bin/ditto", "-c", "-k", "--norsrc", "--keepParent",
                                           destination.string(), archive.string()},
                                          "", true},
                                         output, exitCode) ||
                    exitCode != 0)
                {
                    LogService::Log("[Build] ditto said: " + output);
                    fail("Could not zip the Windows export.");
                    return;
                }
            }

#ifdef _DEBUG
            // A Debug Windows editor's own player uses the Debug C runtime,
            // which only the Build Tools install (windows-port.md Q5), and is
            // shipped only where it carries no Release one; the carried player
            // is a release build, with the runtime beside it.
            std::string ending = shipsCarriedPlayer ? "" : " (Debug: runs where the Build Tools are)";
#else
            std::string ending;
#endif
            SetStatus("Exported " + destination.filename().string() + ending);
            LogService::Log("[Build] Exported " + destination.filename().string() + " to " + destination.string() +
                            (archive.empty() ? std::string() : " and zipped it as " + archive.string()));
            FinishOutcome(true,
                          "Exported " + destination.string() +
                              (archive.empty() ? std::string(".") : ", zipped as " + archive.string() + "."),
                          destination.string(), false, archive.string());
        }
#ifdef __APPLE__
        else
        {
            // Sealed again, whole: the player was copied out of a bundle whose
            // seal covers none of what was just written into it, and the
            // carried player is only linker-signed to begin with. Extended
            // attributes that came along with the copies make codesign refuse
            // the bundle, as export.sh found for the editor. Ad hoc, and
            // without the hardened runtime, so library validation does not
            // refuse the ad hoc module.
            if (isCancelled())
            {
                return;
            }
            g_exportProgress.store(0.9f);
            SetStatus("Signing the application...");

            std::string output;
            int exitCode = 0;
            Process::RunCapture({{"/usr/bin/xattr", "-cr", destination.string()}, "", true}, output, exitCode);
            if (!Process::RunCapture({{"/usr/bin/codesign", "--force", "--deep", "--sign", "-",
                                       destination.string()},
                                      "", true},
                                     output, exitCode) ||
                exitCode != 0)
            {
                LogService::Log("[Build] codesign said: " + output);
                fail("Could not sign the application.");
                return;
            }
            if (!Process::RunCapture({{"/usr/bin/codesign", "--verify", "--deep", "--strict", destination.string()},
                                      "", true},
                                     output, exitCode) ||
                exitCode != 0)
            {
                LogService::Log("[Build] codesign --verify said: " + output);
                fail("The signed application does not verify.");
                return;
            }

            if (isCancelled())
            {
                return;
            }
            SetStatus("Exported " + destination.filename().string());
            LogService::Log("[Build] Exported and signed " + destination.string());
            FinishOutcome(true, "Exported and signed " + destination.string() + ".", destination.string(), true);
        }
#endif
        g_exportProgress.store(1.0f);
        if (revealWhenDone)
        {
            Reveal(destination.string());
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        g_isExporting.store(false);
    });
}

void EditorUIExportScene::FailExport(const std::string& message)
{
    FinishOutcome(false, message);
    LogService::Log("[Build] " + message);
    g_isExporting.store(true);
    g_exportProgress.store(1.0f);
    SetStatus(message);

    buildThread = std::thread([]()
    {
        std::this_thread::sleep_for(std::chrono::seconds(3));
        g_isExporting.store(false);
    });
}
