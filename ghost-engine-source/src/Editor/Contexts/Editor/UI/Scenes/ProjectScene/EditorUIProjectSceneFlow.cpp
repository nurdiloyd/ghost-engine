// The project as a flow (project-flow.md, M1 b). Four nodes on the
// project's map (Modelling, the Architect, the Game, Export) and four on the
// Game's own (D16, D17: Assets and Codes into Build, Build into the Scene,
// the Game summing them up),
// and the edges between them, worked out from what the editor already knows (D10): the
// builder, the game host, the modelling panel's list of objects and the
// commands changing one, the Architect's turn and the chat, the export's
// outcome and the manifest's version. Each node is ready, waiting (on the
// user), working or failed, with a few words and its facts; an edge runs
// while what it carries is on its way. The map is drawn from it
// (EditorUIProjectSceneFlowMap.cpp), and get_state's `flow` reads it as the
// map shows it. Here too: what opening a node does, the map a project opens
// on, and D9, the map giving way to a command that acts on the game.

#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/AI/AIService.h"
#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Contexts/Editor/Services/ProjectNodes.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Editor/UI/Scenes/ExportScene/EditorUIExportScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/Process.h"
#include "Infrastructure/SaveFiles.h"
#include <glad/glad.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace
{
    const auto VersionReadEvery = std::chrono::seconds(5);
    const size_t MessageFactLength = 160;
    const size_t BuildLinesKept = 4;

    std::string TextOf(const nlohmann::json& object, const char* key)
    {
        if (!object.is_object() || !object.contains(key) || !object[key].is_string())
        {
            return std::string();
        }
        return object[key].get<std::string>();
    }

    // "1 object", "3 objects".
    std::string Counted(size_t count, const std::string& one, const std::string& many)
    {
        return std::to_string(count) + " " + (count == 1 ? one : many);
    }

    // How long ago a Unix millisecond was, as a card says it.
    std::string TimeAgo(long long milliseconds)
    {
        long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
        long long seconds = std::max(0LL, (now - milliseconds) / 1000);
        if (seconds < 60)
        {
            return "just now";
        }
        if (seconds < 3600)
        {
            return Counted((size_t)(seconds / 60), "minute", "minutes") + " ago";
        }
        if (seconds < 86400)
        {
            return Counted((size_t)(seconds / 3600), "hour", "hours") + " ago";
        }
        if (seconds < 2 * 86400)
        {
            return "yesterday";
        }
        return std::to_string(seconds / 86400) + " days ago";
    }

    // "412 MB", "3.1 GB".
    std::string SizeText(unsigned long long bytes)
    {
        char text[32];
        double megabytes = (double)bytes / (1024.0 * 1024.0);
        if (megabytes >= 1024.0)
        {
            std::snprintf(text, sizeof(text), "%.1f GB", megabytes / 1024.0);
        }
        else if (megabytes >= 1.0)
        {
            std::snprintf(text, sizeof(text), "%.0f MB", megabytes);
        }
        else
        {
            std::snprintf(text, sizeof(text), "%.0f KB", (double)bytes / 1024.0);
        }
        return text;
    }

    // An export of the history (M4 a) as the Export node says it: its
    // version, or its number in the history when the manifest had none; its
    // platform and kind; how long ago, and how large.
    nlohmann::json PastExport(const nlohmann::json& entry, size_t number)
    {
        int version = entry.value("version", 0);
        std::string platform = entry.value("platform", std::string()) == "windows" ? "Windows" : "macOS";
        return {{"label", version > 0 ? std::to_string(version) : "#" + std::to_string(number)},
                {"version", version},
                {"kind", platform + (entry.value("development", false) ? " \xC2\xB7 Dev" : "")},
                {"ago", TimeAgo(entry.value("finishedAt", 0LL))},
                {"size", SizeText(entry.value("bytes", 0ULL))},
                {"finishedAt", entry.value("finishedAt", 0LL)},
                {"path", entry.value("path", std::string())}};
    }

    // The project's assets/ folder counted by kind (M4 b): models, textures
    // and fonts by the extensions AssetService reads them by, sounds, and
    // the rest; each kind's files and bytes, the kinds it has in that order.
    // Hidden files are not assets. Off the main thread: a game's folder is
    // hundreds of files, each one stat'ed.
    nlohmann::json CountAssets(const std::string& projectDirectory)
    {
        static const std::vector<std::pair<std::string, std::vector<std::string>>> kinds = {
            {"models", {".obj", ".gltf", ".glb"}},
            {"textures", {".png", ".jpg", ".jpeg"}},
            {"fonts", {".ttf", ".otf"}},
            {"sounds", {".wav", ".ogg", ".mp3", ".flac"}}};
        std::vector<unsigned long long> counts(kinds.size() + 1, 0);
        std::vector<unsigned long long> sizes(kinds.size() + 1, 0);
        std::filesystem::path folder = std::filesystem::path(projectDirectory) / "assets";
        std::error_code error;
        bool hasFolder = !projectDirectory.empty() && std::filesystem::is_directory(folder, error);
        if (hasFolder)
        {
            std::filesystem::recursive_directory_iterator walk(
                folder, std::filesystem::directory_options::skip_permission_denied, error);
            for (; !error && walk != std::filesystem::recursive_directory_iterator(); walk.increment(error))
            {
                std::string name = walk->path().filename().string();
                if (!name.empty() && name[0] == '.')
                {
                    if (walk->is_directory(error))
                    {
                        walk.disable_recursion_pending();
                    }
                    continue;
                }
                if (!walk->is_regular_file(error))
                {
                    continue;
                }
                std::string extension = walk->path().extension().string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
                size_t kind = kinds.size();
                for (size_t index = 0; index < kinds.size(); index++)
                {
                    const std::vector<std::string>& extensions = kinds[index].second;
                    if (std::find(extensions.begin(), extensions.end(), extension) != extensions.end())
                    {
                        kind = index;
                    }
                }
                std::error_code sizeError;
                unsigned long long bytes = walk->file_size(sizeError);
                counts[kind]++;
                sizes[kind] += sizeError ? 0 : bytes;
            }
        }
        nlohmann::json listed = nlohmann::json::array();
        unsigned long long files = 0;
        unsigned long long bytes = 0;
        for (size_t index = 0; index < counts.size(); index++)
        {
            files += counts[index];
            bytes += sizes[index];
            if (counts[index] > 0)
            {
                static const std::vector<std::string> ones = {"model", "texture", "font", "sound", "other"};
                std::string kind = index < kinds.size() ? kinds[index].first : std::string("others");
                listed.push_back({{"kind", kind}, {"one", ones[index]}, {"count", counts[index]},
                                  {"bytes", sizes[index]}, {"size", SizeText(sizes[index])}});
            }
        }
        return {{"folder", hasFolder}, {"files", files}, {"bytes", bytes}, {"size", SizeText(bytes)},
                {"kinds", listed}};
    }

    // The project's src/ folder counted (D17): its sources and headers by
    // their files, lines and bytes, the rest as others, the behaviours under
    // src/behaviours/, and the file written last with when (milliseconds
    // since the epoch, the main thread saying how long ago). Hidden files
    // and folders are left out, as in CountAssets. Off the main thread with
    // the assets: each file is read whole to count its lines.
    nlohmann::json CountCode(const std::string& projectDirectory)
    {
        static const std::vector<std::pair<std::string, std::vector<std::string>>> kinds = {
            {"sources", {".cpp", ".cc", ".cxx", ".c", ".mm", ".m"}},
            {"headers", {".h", ".hpp", ".hh", ".inl"}}};
        std::vector<unsigned long long> counts(kinds.size() + 1, 0);
        std::vector<unsigned long long> lineCounts(kinds.size() + 1, 0);
        std::vector<unsigned long long> sizes(kinds.size() + 1, 0);
        unsigned long long behaviours = 0;
        long long newestAt = 0;
        std::string newestFile;
        std::filesystem::path folder = std::filesystem::path(projectDirectory) / "src";
        std::error_code error;
        bool hasFolder = !projectDirectory.empty() && std::filesystem::is_directory(folder, error);
        if (hasFolder)
        {
            std::filesystem::recursive_directory_iterator walk(
                folder, std::filesystem::directory_options::skip_permission_denied, error);
            for (; !error && walk != std::filesystem::recursive_directory_iterator(); walk.increment(error))
            {
                std::string name = walk->path().filename().string();
                if (!name.empty() && name[0] == '.')
                {
                    if (walk->is_directory(error))
                    {
                        walk.disable_recursion_pending();
                    }
                    continue;
                }
                if (!walk->is_regular_file(error))
                {
                    continue;
                }
                std::string extension = walk->path().extension().string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
                size_t kind = kinds.size();
                for (size_t index = 0; index < kinds.size(); index++)
                {
                    const std::vector<std::string>& extensions = kinds[index].second;
                    if (std::find(extensions.begin(), extensions.end(), extension) != extensions.end())
                    {
                        kind = index;
                    }
                }
                std::error_code sizeError;
                unsigned long long bytes = walk->file_size(sizeError);
                counts[kind]++;
                sizes[kind] += sizeError ? 0 : bytes;
                std::string relative = walk->path().lexically_relative(folder).generic_string();
                if (kind < kinds.size())
                {
                    std::ifstream file(walk->path(), std::ios::binary);
                    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
                    unsigned long long lines = (unsigned long long)std::count(content.begin(), content.end(), '\n');
                    if (!content.empty() && content.back() != '\n')
                    {
                        lines++;
                    }
                    lineCounts[kind] += lines;
                    if (kind == 0 && relative.rfind("behaviours/", 0) == 0)
                    {
                        behaviours++;
                    }
                }
                std::error_code timeError;
                std::filesystem::file_time_type written = walk->last_write_time(timeError);
                if (!timeError)
                {
                    // The file clock carried to the system's by their two
                    // nows: within a millisecond, and on every platform.
                    auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                        written - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
                    long long at =
                        std::chrono::duration_cast<std::chrono::milliseconds>(systemTime.time_since_epoch()).count();
                    if (at > newestAt)
                    {
                        newestAt = at;
                        newestFile = relative;
                    }
                }
            }
        }
        nlohmann::json listed = nlohmann::json::array();
        unsigned long long files = 0;
        unsigned long long lines = 0;
        unsigned long long bytes = 0;
        for (size_t index = 0; index < counts.size(); index++)
        {
            files += counts[index];
            lines += lineCounts[index];
            bytes += sizes[index];
            if (counts[index] > 0)
            {
                static const std::vector<std::string> ones = {"source", "header", "other"};
                std::string kind = index < kinds.size() ? kinds[index].first : std::string("others");
                listed.push_back({{"kind", kind}, {"one", ones[index]}, {"count", counts[index]},
                                  {"lines", lineCounts[index]}, {"bytes", sizes[index]},
                                  {"size", SizeText(sizes[index])}});
            }
        }
        nlohmann::json counted = {{"folder", hasFolder}, {"files", files},     {"lines", lines},
                                  {"bytes", bytes},       {"size", SizeText(bytes)}, {"behaviours", behaviours},
                                  {"kinds", listed}};
        if (!newestFile.empty())
        {
            counted["newest"] = {{"file", newestFile}, {"at", newestAt}};
        }
        return counted;
    }

    // How long a run was, as a card says it: "42 s", "6 min", "1 h 12 min".
    std::string RunLength(double seconds)
    {
        long long whole = (long long)std::llround(std::max(0.0, seconds));
        if (whole < 60)
        {
            return std::to_string(whole) + " s";
        }
        if (whole < 3600)
        {
            return std::to_string(whole / 60) + " min";
        }
        return std::to_string(whole / 3600) + " h " + std::to_string((whole % 3600) / 60) + " min";
    }

    // The last run of each project (M4 c), in the editor's own data, not the
    // project's: how a run went on this machine is no part of the game.
    const size_t RunsKept = 50;

    std::string RunsFile()
    {
        return Constants::WorkDir() + "/runs.json";
    }

    nlohmann::json ReadRuns()
    {
        std::ifstream file(std::filesystem::u8path(RunsFile()));
        nlohmann::json runs = nlohmann::json::parse(file, nullptr, false);
        if (!runs.is_object() || !runs.contains("runs") || !runs["runs"].is_array())
        {
            return nlohmann::json::array();
        }
        return runs["runs"];
    }

    nlohmann::json ReadLastRun(const std::string& projectDirectory)
    {
        nlohmann::json found;
        for (const nlohmann::json& run : ReadRuns())
        {
            if (run.is_object() && run.value("project", std::string()) == projectDirectory)
            {
                found = run;
            }
        }
        return found;
    }

    // The project's line replaced by this run's, the projects run longest
    // ago let go past RunsKept.
    void KeepLastRun(const nlohmann::json& run)
    {
        nlohmann::json kept = nlohmann::json::array();
        for (const nlohmann::json& other : ReadRuns())
        {
            if (other.is_object() && other.value("project", std::string()) != run.value("project", std::string()))
            {
                kept.push_back(other);
            }
        }
        kept.push_back(run);
        while (kept.size() > RunsKept)
        {
            kept.erase(kept.begin());
        }
        std::string error;
        if (!SaveFiles::WriteAtomically(RunsFile(), nlohmann::json({{"runs", kept}}).dump(2) + "\n", 0, error))
        {
            LogService::Log("[Flow] Could not keep the run: " + error);
        }
    }

    // Each project's own nodes' last results (M4 d), in the editor's own
    // data as the runs are: project, node, when, how long, and how it ended.
    const size_t NodeRunsKept = 200;

    std::string NodeRunsFile()
    {
        return Constants::WorkDir() + "/node-runs.json";
    }

    nlohmann::json ReadNodeRuns()
    {
        std::ifstream file(std::filesystem::u8path(NodeRunsFile()));
        nlohmann::json runs = nlohmann::json::parse(file, nullptr, false);
        if (!runs.is_object() || !runs.contains("runs") || !runs["runs"].is_array())
        {
            return nlohmann::json::array();
        }
        return runs["runs"];
    }

    void KeepNodeRun(const nlohmann::json& run)
    {
        nlohmann::json kept = nlohmann::json::array();
        for (const nlohmann::json& other : ReadNodeRuns())
        {
            bool isSame = other.is_object() && other.value("project", std::string()) == run.value("project", std::string()) &&
                          other.value("node", std::string()) == run.value("node", std::string());
            if (other.is_object() && !isSame)
            {
                kept.push_back(other);
            }
        }
        kept.push_back(run);
        while (kept.size() > NodeRunsKept)
        {
            kept.erase(kept.begin());
        }
        std::string error;
        if (!SaveFiles::WriteAtomically(NodeRunsFile(), nlohmann::json({{"runs", kept}}).dump(2) + "\n", 0, error))
        {
            LogService::Log("[Flow] Could not keep the node's run: " + error);
        }
    }

    std::string Joined(const std::vector<std::string>& words)
    {
        std::string text;
        for (const std::string& word : words)
        {
            bool isQuoted = word.find(' ') != std::string::npos;
            text += (text.empty() ? "" : " ") + (isQuoted ? "\"" + word + "\"" : word);
        }
        return text;
    }

    std::string Shortened(const std::string& text, size_t length)
    {
        if (text.size() <= length)
        {
            return text;
        }
        // Not inside a UTF-8 character: back off to the start of one.
        size_t cut = length;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
        {
            cut--;
        }
        return text.substr(0, cut) + "...";
    }

    // An object of the modelling list waits on the user when its next step
    // is one the user passes and its outputs are written: a brief to agree
    // to, ideas drawn and none picked, a sheet drawn and not approved, a
    // model placed and not looked at. One not made yet is the agent's to
    // make, and a rejected one the agent's to mend.
    bool WaitsOnUser(const nlohmann::json& object)
    {
        std::string next = TextOf(object, "next");
        if (next.empty() || !object.contains("steps"))
        {
            return false;
        }
        for (const nlohmann::json& step : object["steps"])
        {
            if (TextOf(step, "step") != next)
            {
                continue;
            }
            return TextOf(step, "gate") == "user" && TextOf(step, "condition") == "pending" &&
                   step.value("made", false);
        }
        return false;
    }

    bool HasFailedStep(const nlohmann::json& object)
    {
        for (const nlohmann::json& step : object.value("steps", nlohmann::json::array()))
        {
            if (TextOf(step, "condition") == "failed")
            {
                return true;
            }
        }
        return false;
    }

    bool HasPassed(const nlohmann::json& object, const std::string& name)
    {
        for (const nlohmann::json& step : object.value("steps", nlohmann::json::array()))
        {
            if (TextOf(step, "step") == name)
            {
                return TextOf(step, "condition") == "passed";
            }
        }
        return false;
    }

    // Where a compiler's error line says it is, and what it says: MSVC's
    // "C:\p\src\a.cpp(7): error C2065: ..." and clang's "/p/src/a.cpp:7:9:
    // error: ...". The file by its place in the project, with forward
    // slashes; empty when the line names none.
    struct FailurePlace
    {
        std::string file;
        int line = 0;
        std::string said;
    };

    FailurePlace PlaceOfFailure(const std::string& failure, const std::string& projectDirectory)
    {
        FailurePlace place;
        size_t errorAt = failure.find(": error");
        if (errorAt == std::string::npos)
        {
            errorAt = failure.find(": fatal error");
        }
        if (errorAt == std::string::npos || errorAt == 0)
        {
            return place;
        }
        std::string where = failure.substr(0, errorAt);
        std::string rest = failure.substr(errorAt + 2);
        size_t saidAt = rest.find(": ");
        place.said = saidAt == std::string::npos ? rest : rest.substr(saidAt + 2);
        // The line: "(7)" or "(7,9)" at its end (MSVC), or ":7:9" or ":7".
        auto digitsAt = [&where](size_t start) { return std::atoi(where.c_str() + start); };
        if (!where.empty() && where.back() == ')' && where.rfind('(') != std::string::npos)
        {
            size_t open = where.rfind('(');
            place.line = digitsAt(open + 1);
            where = where.substr(0, open);
        }
        else
        {
            for (int part = 0; part < 2; part++)
            {
                size_t colon = where.rfind(':');
                if (colon == std::string::npos || colon + 1 >= where.size() ||
                    !std::isdigit(static_cast<unsigned char>(where[colon + 1])))
                {
                    break;
                }
                place.line = digitsAt(colon + 1);
                where = where.substr(0, colon);
            }
        }
        std::replace(where.begin(), where.end(), '\\', '/');
        std::string root = projectDirectory;
        std::replace(root.begin(), root.end(), '\\', '/');
        if (!root.empty() && root.back() != '/')
        {
            root += '/';
        }
        auto lowered = [](std::string text)
        {
            std::transform(text.begin(), text.end(), text.begin(),
                           [](unsigned char character) { return (char)std::tolower(character); });
            return text;
        };
        if (!root.empty() && lowered(where).rfind(lowered(root), 0) == 0)
        {
            where = where.substr(root.size());
        }
        place.file = where;
        return place;
    }

    std::string ReadManifestVersion(const std::string& projectDirectory)
    {
        std::ifstream file(std::filesystem::path(projectDirectory) / "project.json");
        if (!file)
        {
            return std::string();
        }
        nlohmann::json manifest = nlohmann::json::parse(file, nullptr, false);
        if (manifest.is_discarded() || !manifest.is_object() || !manifest.contains("version"))
        {
            return std::string();
        }
        const nlohmann::json& version = manifest["version"];
        return version.is_string() ? version.get<std::string>() : version.dump();
    }
}

const std::vector<std::string>& EditorUIProjectScene::FlowNodeIds()
{
    static const std::vector<std::string> ids = {"modelling", "assets", "codes",  "architect",
                                                 "build",     "game",   "scene",  "export"};
    return ids;
}

void EditorUIProjectScene::MeasureGameRun()
{
    // A run measured by the frames the editor draws while it plays: a frame
    // is the time since the last one, counted only while the game was not
    // held, so a pause is neither time played nor a slow frame. The first
    // frame (the run starting) is counted as played but not as the slowest.
    ProjectFlow::RunMeasure& run = flow.run;
    GameHost* gameHost = Contexts::Get<GameHost>();
    bool isRunning = gameHost->IsRunning();
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (isRunning && !run.isMeasuring)
    {
        run = ProjectFlow::RunMeasure();
        run.isMeasuring = true;
        run.startedAt = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
        run.startedSteady = now;
        run.lastFrame = now;
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        run.project = projectService->activeProjectDirectory;
        return;
    }
    if (isRunning)
    {
        double frameSeconds = std::chrono::duration<double>(now - run.lastFrame).count();
        run.lastFrame = now;
        if (!gameHost->IsPaused())
        {
            run.playedSeconds += frameSeconds;
            if (run.frames > 0)
            {
                run.slowestMilliseconds = std::max(run.slowestMilliseconds, frameSeconds * 1000.0);
            }
            run.frames++;
        }
        return;
    }
    if (!run.isMeasuring)
    {
        return;
    }
    // It ended: its line kept for the project it ran in.
    run.isMeasuring = false;
    std::string projectDirectory = run.project;
    if (projectDirectory.empty())
    {
        return;
    }
    // It ended at the last frame it was seen running: a run stopped by going
    // Home is seen ended only when a project is drawn again.
    long long endedAt = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count() -
                        std::chrono::duration_cast<std::chrono::milliseconds>(now - run.lastFrame).count();
    nlohmann::json line = {{"project", projectDirectory},
                           {"startedAt", run.startedAt},
                           {"endedAt", endedAt},
                           {"seconds", std::chrono::duration<double>(run.lastFrame - run.startedSteady).count()},
                           {"playedSeconds", run.playedSeconds},
                           {"frames", run.frames},
                           {"fps", run.playedSeconds > 0.0 ? (double)run.frames / run.playedSeconds : 0.0},
                           {"slowestMs", run.slowestMilliseconds}};
    KeepLastRun(line);
    flow.lastRun = line;
    flow.lastRunProject = projectDirectory;
    LogService::Log("[Flow] The run lasted " + RunLength(line["seconds"].get<double>()) + ", " +
                    std::to_string((int)std::lround(line["fps"].get<double>())) + " fps");
}

std::string EditorUIProjectScene::ProjectFlowKey() const
{
    std::string key;
    auto add = [&key](const std::string& part)
    {
        key += part;
        key += '|';
    };
    auto number = [&add](long long value)
    {
        add(std::to_string(value));
    };
    {
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        add(projectService->activeProjectDirectory);
        number((long long)projectService->chatHistory.size());
        number(projectService->chatHistory.empty() ? 0 : (long long)projectService->chatHistory.back().text.size());
    }
    add(flow.workspace);
    add(flow.card);
    add(flow.overlay);
    number(flow.isShown ? 1 : 0);
    // Modelling: the node shown, its list and what is pressed.
    add(modelling.node);
    add(modelling.project);
    number(modelling.hasList ? 1 : 0);
    number(modelling.listReadAt.time_since_epoch().count());
    add(modelling.listProblem);
    size_t pressesWaiting = 0;
    for (const ModellingPanel::Press& press : modelling.presses)
    {
        pressesWaiting += press.reply.IsDone() ? 0 : 1;
    }
    number((long long)modelling.presses.size());
    number((long long)pressesWaiting);
    number((long long)ModellingChangesCount());
    // The workers' readings, landed or not.
    if (flow.assetsReading)
    {
        std::lock_guard<std::mutex> lock(flow.assetsReading->mutex);
        number(flow.assetsReading->isDone ? 2 : 1);
    }
    else
    {
        number(0);
    }
    if (flow.changeReading)
    {
        std::lock_guard<std::mutex> lock(flow.changeReading->mutex);
        number(flow.changeReading->isDone ? 2 : 1);
    }
    else
    {
        number(0);
    }
    // The Architect, the builder, the game, the export.
    number(Contexts::Get<AIService>()->isAIGenerating.load() ? 1 : 0);
    ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
    number(builder->IsBusy() ? 1 : 0);
    number(builder->PendingTrust().has_value() ? 1 : 0);
    number(builder->WasDeclined() ? 1 : 0);
    add(builder->LastFailure());
    number((long long)builder->LastDiagnostics().size());
    GameHost* gameHost = Contexts::Get<GameHost>();
    number(gameHost->IsRunning() ? 1 : 0);
    number(gameHost->IsRunning() && gameHost->IsPaused() ? 1 : 0);
    number(gameHost->ActiveView() == GameView::Scene ? 1 : 0);
    number((long long)(uintptr_t)gameHost->ActiveGame());
    number(flow.run.isMeasuring ? 1 : 0);
    number(g_isExporting.load() ? 1 : 0);
    EditorUIExportScene::Outcome outcome = EditorUIExportScene::ReadOutcome();
    number(outcome.run);
    number(outcome.isOver ? 1 : 0);
    return key;
}

void EditorUIProjectScene::UpdateProjectFlow(bool isForced)
{
    flow.factsAsked++;
    ProjectFlow::Node assetsNode{"assets", "Assets"};
    ProjectFlow::Node architectNode{"architect", "Architect"};
    ProjectFlow::Node buildNode{"build", "Build"};
    ProjectFlow::Node gameNode{"game", "Game"};
    ProjectFlow::Node sceneNode{"scene", "Scene"};
    ProjectFlow::Node exportNode{"export", "Export"};
    ProjectFlow::Node codesNode{"codes", "Codes"};
    // Assets, Codes, Build and the Scene are the Game's own (D16, D17).
    assetsNode.in = "game";
    codesNode.in = "game";
    buildNode.in = "game";
    sceneNode.in = "game";
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    int waitingOnUser = 0;

    // What is in front follows what the editor shows: the modelling panel
    // opened or shut by its own button, an export popup or the chat closed.
    if (!flow.isShown)
    {
        if (modelling.isOpen)
        {
            flow.workspace = "modelling";
        }
        else if (flow.workspace == "modelling")
        {
            flow.workspace = "game";
        }
    }
    // A small node's card is in front while it is open; Export stays in
    // front while the popup its card opened is, the Architect while the chat
    // is shown.
    bool isOverlayGone = flow.overlay == "architect" ? !isChatCardShown
                         : flow.overlay == "export"  ? flow.card != "export" && !isExportPopupOpen
                                                     : flow.card != flow.overlay;
    if (!flow.overlay.empty() && isOverlayGone)
    {
        flow.overlay.clear();
    }
    if (!flow.card.empty() && flow.card != flow.overlay)
    {
        flow.card.clear();
    }

    // Worked out again only when due (M4 (3)): asked for by a command,
    // something they are read from changed, or they are old: a second, or
    // while a node works, every frame the map is drawn and a quarter of a
    // second while it is not.
    std::string factsKey = ProjectFlowKey();
    double keptSeconds = !flow.isAnyNodeBusy ? ProjectFlow::FactsKeptSeconds
                         : IsFlowShown()     ? 0.0
                                             : ProjectFlow::FactsKeptWorkingSeconds;
    bool isDue = isForced || !flow.hasFacts || factsKey != flow.factsKey ||
                 std::chrono::duration<double>(now - flow.factsBuiltAt).count() >= keptSeconds;
    if (!isDue)
    {
        return;
    }
    flow.factsKey = factsKey;
    flow.factsBuiltAt = now;
    flow.hasFacts = true;
    flow.factsBuilt++;

    std::string projectDirectory;
    size_t messageCount = 0;
    std::string lastSender;
    std::string lastMessage;
    {
        // The reply worker writes these under projectMutex.
        ProjectService* projectService = Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService->projectMutex);
        projectDirectory = projectService->activeProjectDirectory;
        messageCount = projectService->chatHistory.size();
        if (!projectService->chatHistory.empty())
        {
            lastSender = projectService->chatHistory.back().sender;
            lastMessage = projectService->chatHistory.back().text;
        }
    }

    // --- Modelling: each of its nodes (D18), by the panel's list for the
    // one the workspace shows and the flow's worker's reading for the
    // others, and the commands changing an object ---
    std::vector<ProjectFlow::Node> modellingNodes;
    {
        bool isNodesOfThisProject = flow.modellingNodes.is_object() && flow.assetsProject == projectDirectory;
        // The worker's list read in place, not copied: only a list without
        // the first node is, to put it in front.
        static const nlohmann::json noNodes = nlohmann::json::array();
        const nlohmann::json& readNodes =
            isNodesOfThisProject && flow.modellingNodes.contains("nodes") && flow.modellingNodes["nodes"].is_array()
                ? flow.modellingNodes["nodes"]
                : noNodes;
        bool hasFirst = false;
        for (const nlohmann::json& entry : readNodes)
        {
            hasFirst = hasFirst || TextOf(entry, "node").empty();
        }
        nlohmann::json withFirst;
        if (!hasFirst)
        {
            withFirst = readNodes;
            withFirst.insert(withFirst.begin(), nlohmann::json({{"node", ""}, {"name", "Modelling"}}));
        }
        const nlohmann::json& listed = hasFirst ? readNodes : withFirst;
        std::string nodesProblem = isNodesOfThisProject ? TextOf(flow.modellingNodes, "problem") : std::string();
        size_t placedEverywhere = 0;
        bool isAnyRead = false;
        nlohmann::json placedModels = nlohmann::json::array();
        for (const nlohmann::json& entry : listed)
        {
            std::string nodeId = TextOf(entry, "node");
            bool isShownNode = nodeId == modelling.node;
            ProjectFlow::Node modellingNode{nodeId.empty() ? "modelling" : "modelling:" + nodeId,
                                            nodeId.empty() ? "Modelling" : TextOf(entry, "name")};
            std::vector<std::string> changing = ModellingObjectsBeingChanged(nodeId);
            if (isShownNode)
            {
                for (const ModellingPanel::Press& press : modelling.presses)
                {
                    if (!press.reply.IsDone() &&
                        std::find(changing.begin(), changing.end(), press.object) == changing.end())
                    {
                        changing.push_back(press.object);
                    }
                }
            }
            // The panel's list is the freshest of the node it shows; the
            // worker's has every node's.
            bool isPanelList = isShownNode && modelling.hasList && modelling.project == projectDirectory;
            bool isListRead = isPanelList || entry.contains("objects");
            std::string problem = isShownNode ? modelling.listProblem : nodesProblem;
            const nlohmann::json emptyList = nlohmann::json::array();
            const nlohmann::json& objects = isPanelList ? modelling.objects
                                            : entry.contains("objects") ? entry["objects"]
                                                                        : emptyList;
            nlohmann::json facts = {{"node", nodeId},
                                    {"read", isListRead},
                                    {"problem", problem},
                                    {"folders", entry.value("folders", nlohmann::json::object())},
                                    {"shown", isShownNode}};
            if (isPanelList)
            {
                facts["ageSeconds"] = std::chrono::duration<double>(now - modelling.listReadAt).count();
            }
            size_t count = 0;
            size_t placed = 0;
            size_t waiting = 0;
            size_t failed = 0;
            nlohmann::json rows = nlohmann::json::array();
            for (const nlohmann::json& object : objects)
            {
                count++;
                std::string name = TextOf(object, "name");
                bool isChanging = std::find(changing.begin(), changing.end(), name) != changing.end();
                bool hasFailed = HasFailedStep(object);
                bool waits = WaitsOnUser(object);
                if (HasPassed(object, "place"))
                {
                    placed++;
                    placedModels.push_back({{"name", name}, {"title", TextOf(object, "title")}, {"node", nodeId}});
                }
                std::string state = hasFailed ? "failed" : (waits ? "waiting" : (isChanging ? "working" : ""));
                if (state.empty())
                {
                    continue;
                }
                failed += hasFailed ? 1 : 0;
                waiting += waits ? 1 : 0;
                nlohmann::json conditions = nlohmann::json::array();
                for (const nlohmann::json& step : object.value("steps", nlohmann::json::array()))
                {
                    conditions.push_back(TextOf(step, "condition"));
                }
                rows.push_back({{"name", name},
                                {"title", TextOf(object, "title")},
                                {"next", object.contains("next") ? object["next"] : nlohmann::json()},
                                {"state", state},
                                {"changing", isChanging},
                                {"conditions", conditions}});
            }
            // Being changed, whether or not the list has it yet (a new object).
            facts["changing"] = changing;
            facts["objects"] = count;
            facts["placed"] = placed;
            facts["underWay"] = rows;
            facts["others"] = count - rows.size();
            facts["waiting"] = waiting;
            if (failed > 0)
            {
                modellingNode.state = "failed";
                modellingNode.word = Counted(failed, "step failed", "steps failed");
            }
            else if (waiting > 0)
            {
                modellingNode.state = "waiting";
                modellingNode.word = Counted(waiting, "waits for you", "wait for you");
            }
            else if (!changing.empty())
            {
                modellingNode.state = "working";
                modellingNode.word = "changing " + changing.front();
            }
            else if (isListRead)
            {
                modellingNode.word = Counted(count, "object", "objects");
            }
            else
            {
                modellingNode.word = problem.empty() ? "not read yet" : "not read";
            }
            waitingOnUser += (int)waiting;
            placedEverywhere += placed;
            isAnyRead = isAnyRead || isListRead;
            modellingNode.isBusy = !changing.empty();
            modellingNode.facts = facts;
            modellingNodes.push_back(modellingNode);
        }

        // --- Assets: what the lists say of the models placed (D10), every
        // node's, since every node's models go to the project's one folder ---
        assetsNode.facts = {{"read", isAnyRead}, {"modelsPlaced", placedEverywhere}, {"models", placedModels}};
    }

    // --- Assets: the assets/ folder counted by kind (M4 b) ---
    {
        if (flow.assetsProject != projectDirectory)
        {
            flow.assetsProject = projectDirectory;
            flow.assetCounts = nlohmann::json();
            flow.codeCounts = nlohmann::json();
            flow.modellingNodes = nlohmann::json();
            flow.isNamingModelling = false;
            flow.modellingName.clear();
            flow.modellingNameProblem.clear();
            flow.assetsReadAt = std::chrono::steady_clock::time_point();
        }
        if (flow.assetsReading)
        {
            // As the change reading: let go only once its lock is given back,
            // and what was counted for another project is no count of this.
            bool isDone = false;
            {
                std::lock_guard<std::mutex> lock(flow.assetsReading->mutex);
                isDone = flow.assetsReading->isDone;
                if (isDone && flow.assetsReadingProject == projectDirectory)
                {
                    flow.assetCounts = flow.assetsReading->counts;
                    flow.codeCounts = flow.assetsReading->codeCounts;
                    flow.modellingNodes = flow.assetsReading->modellingNodes;
                }
            }
            if (isDone)
            {
                flow.assetsReading.reset();
            }
        }
        bool isDue = flow.assetsReadAt == std::chrono::steady_clock::time_point() ||
                     std::chrono::duration<double>(now - flow.assetsReadAt).count() >= ProjectFlow::AssetsReadEvery;
        if (!flow.assetsReading && isDue && !projectDirectory.empty())
        {
            flow.assetsReadAt = now;
            flow.assetsReadingProject = projectDirectory;
            auto reading = std::make_shared<ProjectFlow::AssetsReading>();
            flow.assetsReading = reading;
            std::thread([reading, projectDirectory]()
            {
                // Nothing thrown leaves the thread; the next reading tries again.
                nlohmann::json counts;
                nlohmann::json codeCounts;
                nlohmann::json modellingNodes;
                try
                {
                    counts = CountAssets(projectDirectory);
                    codeCounts = CountCode(projectDirectory);
                    modellingNodes = ReadModellingNodes(projectDirectory);
                }
                catch (const std::exception&)
                {
                    counts = nlohmann::json();
                    codeCounts = nlohmann::json();
                    modellingNodes = nlohmann::json();
                }
                std::lock_guard<std::mutex> lock(reading->mutex);
                reading->counts = counts;
                reading->codeCounts = codeCounts;
                reading->modellingNodes = modellingNodes;
                reading->isDone = true;
            }).detach();
        }
        const nlohmann::json& counts = flow.assetCounts;
        bool isCounted = counts.is_object();
        assetsNode.facts["counted"] = isCounted;
        if (isCounted)
        {
            size_t files = counts.value("files", (size_t)0);
            assetsNode.facts["folder"] = counts.value("folder", false);
            assetsNode.facts["files"] = files;
            assetsNode.facts["bytes"] = counts.value("bytes", 0ULL);
            assetsNode.facts["size"] = TextOf(counts, "size");
            assetsNode.facts["kinds"] = counts.value("kinds", nlohmann::json::array());
            assetsNode.word = files > 0 ? Counted(files, "file", "files")
                            : counts.value("folder", false) ? "empty" : "no assets";
        }
    }

    // --- Codes: the src/ folder counted, with the assets (D17) ---
    {
        const nlohmann::json& counts = flow.codeCounts;
        bool isCounted = counts.is_object();
        codesNode.facts = {{"counted", isCounted}};
        codesNode.word = "counting";
        if (isCounted)
        {
            size_t files = counts.value("files", (size_t)0);
            codesNode.facts["folder"] = counts.value("folder", false);
            codesNode.facts["files"] = files;
            codesNode.facts["lines"] = counts.value("lines", 0ULL);
            codesNode.facts["bytes"] = counts.value("bytes", 0ULL);
            codesNode.facts["size"] = TextOf(counts, "size");
            codesNode.facts["behaviours"] = counts.value("behaviours", 0ULL);
            codesNode.facts["kinds"] = counts.value("kinds", nlohmann::json::array());
            if (counts.contains("newest"))
            {
                const nlohmann::json& newest = counts["newest"];
                codesNode.facts["newest"] = {{"file", TextOf(newest, "file")},
                                             {"at", newest.value("at", 0LL)},
                                             {"ago", TimeAgo(newest.value("at", 0LL))}};
            }
            codesNode.word = files > 0 ? Counted(files, "file", "files")
                           : counts.value("folder", false) ? "empty" : "no code";
        }
    }

    // --- Architect: its turn, and the chat's last word ---
    {
        AIService* aiService = Contexts::Get<AIService>();
        AIService::TurnProgress turn = aiService->ReadTurnProgress();
        bool isWriting = aiService->isAIGenerating.load();
        architectNode.facts = {{"writing", isWriting},
                               {"stopping", turn.isStopping},
                               {"requests", turn.requests},
                               {"steps", turn.steps.size()},
                               {"messages", messageCount},
                               {"lastSender", lastSender},
                               {"lastMessage", Shortened(lastMessage, MessageFactLength)}};
        architectNode.isBusy = isWriting;
        if (isWriting)
        {
            architectNode.state = "working";
            architectNode.word = turn.isStopping ? "stopping" : (turn.steps.empty() ? "writing" : turn.steps.back());
        }
        else
        {
            architectNode.word = messageCount == 0 ? "no messages" : Counted(messageCount, "message", "messages");
        }
    }

    // --- Build: the builder's newest request ---
    {
        ProjectBuilder* builder = Contexts::Get<ProjectBuilder>();
        GameHost* gameHost = Contexts::Get<GameHost>();
        bool isBusy = builder->IsBusy();
        bool isTrustPending = builder->PendingTrust().has_value();
        const std::string& failure = builder->LastFailure();
        bool hasModule = gameHost->ActiveGame() != nullptr;
        FailurePlace failedPlace = PlaceOfFailure(failure, projectDirectory);
        // The failure's last few lines, for the Build card.
        nlohmann::json lastLines = nlohmann::json::array();
        {
            std::vector<std::string> lines;
            std::string line;
            for (char character : builder->LastDiagnostics())
            {
                if (character == '\n')
                {
                    if (!line.empty())
                    {
                        lines.push_back(line);
                    }
                    line.clear();
                }
                else if (character != '\r')
                {
                    line += character;
                }
            }
            if (!line.empty())
            {
                lines.push_back(line);
            }
            for (size_t index = lines.size() > BuildLinesKept ? lines.size() - BuildLinesKept : 0; index < lines.size();
                 index++)
            {
                lastLines.push_back(Shortened(lines[index], MessageFactLength));
            }
        }
        nlohmann::json facts = {{"busy", isBusy},
                                {"trustPending", isTrustPending},
                                {"declined", builder->WasDeclined()},
                                {"failure", failure},
                                {"lastLines", lastLines},
                                {"failedFile", failedPlace.file},
                                {"failedLine", failedPlace.line},
                                {"failedSaid", failedPlace.said},
                                {"module", ProjectBuilder::ActiveProject().module},
                                {"moduleLoaded", hasModule}};
        size_t finished = 0;
        size_t needed = 0;
        bool isCompiling = builder->CompileProgress(finished, needed);
        if (isCompiling)
        {
            facts["compiled"] = finished;
            facts["needed"] = needed;
        }
        // A build held for the user's trust is not running.
        buildNode.isBusy = isBusy && !isTrustPending;
        if (isTrustPending)
        {
            buildNode.state = "waiting";
            buildNode.word = "code to trust";
            waitingOnUser++;
        }
        else if (isBusy)
        {
            buildNode.state = "working";
            buildNode.word = isCompiling && finished < needed
                                 ? "compiling " + std::to_string(finished) + " of " + std::to_string(needed)
                                 : "building";
        }
        else if (!failure.empty())
        {
            buildNode.state = "failed";
            // Its file, by name (M3 a).
            std::string fileName = failedPlace.file.substr(failedPlace.file.find_last_of('/') + 1);
            buildNode.word = fileName.empty() ? "failed" : "failed in " + fileName;
        }
        else if (builder->WasDeclined())
        {
            buildNode.word = "code declined";
        }
        else
        {
            buildNode.word = hasModule ? "built" : "not built";
        }
        buildNode.facts = facts;
    }

    // --- The Scene: the run, and the last one that ended (M4 c) ---
    {
        GameHost* gameHost = Contexts::Get<GameHost>();
        bool isRunning = gameHost->IsRunning();
        bool isPaused = isRunning && gameHost->IsPaused();
        sceneNode.facts = {{"running", isRunning},
                           {"paused", isPaused},
                           {"view", gameHost->ActiveView() == GameView::Scene ? "scene" : "game"}};
        if (flow.lastRunProject != projectDirectory)
        {
            flow.lastRunProject = projectDirectory;
            flow.lastRun = projectDirectory.empty() ? nlohmann::json() : ReadLastRun(projectDirectory);
        }
        if (flow.lastRun.is_object())
        {
            nlohmann::json last = flow.lastRun;
            last["length"] = RunLength(last.value("seconds", 0.0));
            last["ago"] = TimeAgo(last.value("endedAt", 0LL));
            sceneNode.facts["lastRun"] = last;
        }
        if (flow.run.isMeasuring)
        {
            const ProjectFlow::RunMeasure& run = flow.run;
            double seconds = std::chrono::duration<double>(now - run.startedSteady).count();
            sceneNode.facts["run"] = {{"seconds", seconds},
                                      {"length", RunLength(seconds)},
                                      {"playedSeconds", run.playedSeconds},
                                      {"frames", run.frames},
                                      {"fps", run.playedSeconds > 0.0 ? (double)run.frames / run.playedSeconds : 0.0},
                                      {"slowestMs", run.slowestMilliseconds}};
        }
        sceneNode.isBusy = isRunning && !isPaused;
        if (isRunning)
        {
            sceneNode.state = "working";
            sceneNode.word = isPaused ? "paused" : "playing";
        }
        else
        {
            sceneNode.word = "stopped";
        }
    }

    // --- The Game: what is inside it, summed up (D16) ---
    {
        // Its picture and its run are the Scene's; its state is Build's
        // while Build waits, failed or works, else the Scene's, so the
        // project's map still says what waits inside it.
        gameNode.facts = sceneNode.facts;
        gameNode.facts["build"] = {{"state", buildNode.state}, {"word", buildNode.word}};
        gameNode.facts["assets"] = {{"state", assetsNode.state}, {"word", assetsNode.word}};
        gameNode.facts["codes"] = {{"state", codesNode.state}, {"word", codesNode.word}};
        bool isBuildInFront = buildNode.state != "ready";
        const ProjectFlow::Node& shown = isBuildInFront ? buildNode : sceneNode;
        gameNode.facts["stateOf"] = shown.id;
        gameNode.state = shown.state;
        gameNode.word = isBuildInFront && buildNode.state == "failed" ? std::string("build failed") : shown.word;
        gameNode.isBusy = buildNode.isBusy || sceneNode.isBusy || assetsNode.isBusy || codesNode.isBusy;
    }

    // --- Export: the one running, or the last one's outcome ---
    {
        if (flow.versionProject != projectDirectory ||
            flow.versionReadAt == std::chrono::steady_clock::time_point() || now - flow.versionReadAt > VersionReadEvery)
        {
            if (flow.versionProject != projectDirectory)
            {
                flow.isChangeKnown = false;
                flow.changeSince = 0;
                flow.changeReadAt = std::chrono::steady_clock::time_point();
            }
            flow.versionProject = projectDirectory;
            flow.version = projectDirectory.empty() ? std::string() : ReadManifestVersion(projectDirectory);
            flow.exportHistory = EditorUIExportScene::ReadHistory(projectDirectory);
            flow.versionReadAt = now;
        }
        EditorUIExportScene::Outcome outcome = EditorUIExportScene::ReadOutcome();
        bool isExporting = g_isExporting.load();
        // The history read again as soon as an export ends, not seconds after.
        static int historyReadForRun = 0;
        if (outcome.run != historyReadForRun && outcome.isOver)
        {
            historyReadForRun = outcome.run;
            flow.exportHistory = EditorUIExportScene::ReadHistory(projectDirectory);
        }
        nlohmann::json facts = {{"exporting", isExporting}, {"version", flow.version}};

        // The past exports, newest first (M4 a), and what changed since the
        // last began: a worker walks the project every ChangeReadEvery
        // seconds, and at once when there is a newer export to compare with.
        nlohmann::json past = nlohmann::json::array();
        size_t exportCount = flow.exportHistory.size();
        for (size_t index = exportCount; index > 0 && past.size() < 3; index--)
        {
            past.push_back(PastExport(flow.exportHistory[index - 1], index));
        }
        facts["exports"] = exportCount;
        facts["history"] = past;
        if (exportCount > 0)
        {
            const nlohmann::json& latest = flow.exportHistory[exportCount - 1];
            long long since = latest.value("startedAt", 0LL);
            // A newer export: what was found is about the one before it.
            if (since != flow.changeSince && !flow.changeReading)
            {
                flow.isChangeKnown = false;
                flow.changedFile.clear();
            }
            if (flow.changeReading)
            {
                // Let go of the reading only once its lock is given back: its
                // mutex goes with it.
                bool isDone = false;
                {
                    std::lock_guard<std::mutex> lock(flow.changeReading->mutex);
                    isDone = flow.changeReading->isDone;
                    if (isDone)
                    {
                        flow.changedFile = flow.changeReading->file;
                        flow.isChangeKnown = true;
                    }
                }
                if (isDone)
                {
                    flow.changeReading.reset();
                }
            }
            bool isDue = flow.changeReadAt == std::chrono::steady_clock::time_point() ||
                         std::chrono::duration<double>(now - flow.changeReadAt).count() >=
                             ProjectFlow::ChangeReadEvery ||
                         since != flow.changeSince;
            if (!flow.changeReading && isDue && !isExporting)
            {
                if (since != flow.changeSince)
                {
                    flow.isChangeKnown = false;
                }
                flow.changeSince = since;
                flow.changeReadAt = now;
                auto reading = std::make_shared<ProjectFlow::ChangeReading>();
                flow.changeReading = reading;
                std::string key = latest.value("manifestKey", std::string());
                std::thread([reading, projectDirectory, since, key]()
                {
                    // Nothing thrown may leave a thread of its own: it would
                    // end the editor. A walk that could not finish says no
                    // change, and the next tries again.
                    std::string file;
                    try
                    {
                        file = EditorUIExportScene::FindChangeSince(projectDirectory, since, key);
                    }
                    catch (const std::exception&)
                    {
                        file.clear();
                    }
                    std::lock_guard<std::mutex> lock(reading->mutex);
                    reading->file = file;
                    reading->isDone = true;
                }).detach();
            }
            facts["changeKnown"] = flow.isChangeKnown;
            facts["changed"] = flow.isChangeKnown && !flow.changedFile.empty();
            facts["changedFile"] = flow.changedFile;
        }
        if (outcome.run > 0)
        {
            facts["last"] = {{"run", outcome.run},
                             {"over", outcome.isOver},
                             {"succeeded", outcome.succeeded},
                             {"cancelled", outcome.wasCancelled},
                             {"message", outcome.message},
                             {"path", outcome.path}};
        }
        exportNode.isBusy = isExporting;
        if (isExporting)
        {
            float progress = g_exportProgress.load();
            facts["progress"] = progress;
            exportNode.state = "working";
            exportNode.word = "exporting " + std::to_string((int)std::lround(progress * 100.0f)) + "%";
        }
        else if (outcome.run > 0 && outcome.isOver && !outcome.succeeded && !outcome.wasCancelled)
        {
            exportNode.state = "failed";
            exportNode.word = "failed";
        }
        else if (exportCount > 0)
        {
            // Not a ring (M4 a): a project worked on is changed most of the
            // time, and a ring that never goes is one nobody reads.
            std::string label = past[0].value("label", std::string());
            exportNode.word = facts.value("changed", false) ? "changed since " + label : label + " is current";
        }
        else if (outcome.run > 0 && outcome.succeeded)
        {
            exportNode.word = "exported";
        }
        else
        {
            exportNode.word = "not exported";
        }
        exportNode.facts = facts;
    }

    // The project's map's first, then the Game's own.
    flow.nodes = modellingNodes;
    for (const ProjectFlow::Node& node :
         {architectNode, gameNode, exportNode, assetsNode, codesNode, buildNode, sceneNode})
    {
        flow.nodes.push_back(node);
    }

    // --- The project's own nodes (M4 d, D12): read from its manifest, each
    // run node's run taken in when it is over ---
    {
        bool isNewProject = flow.ownNodesProject != projectDirectory;
        if (isNewProject || flow.ownNodesReadAt == std::chrono::steady_clock::time_point() ||
            now - flow.ownNodesReadAt > VersionReadEvery)
        {
            flow.ownNodesReadAt = now;
            flow.ownProblems.clear();
            flow.ownNodes = projectDirectory.empty() ? std::vector<ProjectNodes::Node>()
                                                     : ProjectNodes::Read(projectDirectory, flow.ownProblems);
        }
        if (isNewProject)
        {
            // Another project's runs go on to their end on their own; their
            // results are not this project's.
            flow.ownNodesProject = projectDirectory;
            flow.ownStates.clear();
            for (const nlohmann::json& run : ReadNodeRuns())
            {
                if (run.is_object() && run.value("project", std::string()) == projectDirectory)
                {
                    flow.ownStates[run.value("node", std::string())].last = run;
                }
            }
        }
        for (const ProjectNodes::Node& own : flow.ownNodes)
        {
            ProjectFlow::OwnNodeState& ownState = flow.ownStates[own.id];
            if (ownState.running)
            {
                bool isDone = false;
                nlohmann::json last;
                {
                    std::lock_guard<std::mutex> lock(ownState.running->mutex);
                    isDone = ownState.running->isDone;
                    if (isDone)
                    {
                        const ProjectFlow::OwnRun& run = *ownState.running;
                        long long endedAt = std::chrono::duration_cast<std::chrono::milliseconds>(
                                                std::chrono::system_clock::now().time_since_epoch())
                                                .count();
                        bool isStopped = run.isStopAsked.load();
                        last = {{"project", projectDirectory},
                                {"node", own.id},
                                {"startedAt", ownState.startedAt},
                                {"endedAt", endedAt},
                                {"seconds", std::chrono::duration<double>(now - ownState.startedSteady).count()},
                                {"exitCode", run.exitCode},
                                {"refused", run.refused},
                                {"stopped", isStopped},
                                {"passed", run.refused.empty() && !isStopped && run.exitCode == 0},
                                {"lines", run.lines},
                                {"lineCount", run.lineCount}};
                    }
                }
                if (isDone)
                {
                    ownState.running.reset();
                    ownState.last = last;
                    KeepNodeRun(last);
                    LogService::Log("[Flow] " + own.name + " " +
                                    (last["passed"].get<bool>() ? std::string("passed")
                                     : !last["refused"].get<std::string>().empty() ? "was refused: " + last["refused"].get<std::string>()
                                     : last["stopped"].get<bool>() ? std::string("was stopped")
                                                                   : "failed, exit code " + std::to_string(last["exitCode"].get<int>())));
                }
            }

            ProjectFlow::Node node{own.id, own.name};
            nlohmann::json facts = {{"own", true}, {"kind", own.run.empty() ? "open" : "run"}};
            if (own.run.empty())
            {
                bool isAddress = own.open.rfind("http", 0) == 0;
                facts["open"] = own.open;
                node.word = isAddress ? "a page" : "a file";
            }
            else
            {
                facts["command"] = Joined(own.run);
                facts["running"] = ownState.running != nullptr;
                if (ownState.running)
                {
                    double seconds = std::chrono::duration<double>(now - ownState.startedSteady).count();
                    facts["seconds"] = seconds;
                    node.state = "working";
                    node.isBusy = true;
                    node.word = "running " + RunLength(seconds);
                }
                else if (ownState.last.is_object())
                {
                    nlohmann::json last = ownState.last;
                    last["ago"] = TimeAgo(last.value("endedAt", 0LL));
                    last["took"] = RunLength(last.value("seconds", 0.0));
                    facts["last"] = last;
                    if (last.value("passed", false))
                    {
                        node.word = "passed";
                    }
                    else if (!last.value("refused", std::string()).empty())
                    {
                        node.state = "waiting";
                        node.word = "not trusted";
                        waitingOnUser++;
                    }
                    else if (last.value("stopped", false))
                    {
                        node.word = "stopped";
                    }
                    else
                    {
                        node.state = "failed";
                        node.word = "failed";
                    }
                }
                else
                {
                    node.word = "not run";
                }
            }
            node.facts = facts;
            flow.nodes.push_back(node);
        }
    }

    // An edge runs while its source is busy, and takes the colour of its
    // source when that waits or failed (D5).
    auto edgeFrom = [](const ProjectFlow::Node& source, const std::string& to, const std::string& label)
    {
        ProjectFlow::Edge edge;
        edge.from = source.id;
        edge.to = to;
        edge.label = label;
        edge.runs = source.isBusy;
        edge.state = source.state == "waiting" || source.state == "failed" ? source.state : "ready";
        return edge;
    };
    // The project's map: Modelling's models and the Architect's code and
    // scene go into the Game, and the Game to Export.
    ProjectFlow::Edge gameToExport = edgeFrom(gameNode, "export", "");
    // The game's run, or a build waiting inside it, carries nothing to the
    // export; an export running does.
    gameToExport.state = "ready";
    gameToExport.runs = exportNode.isBusy;
    ProjectFlow::Edge architectToGame = edgeFrom(architectNode, "game", "code, scene");
    // The Game's map (D17, the user, 2026-12-09: "Assets ve Codes, Build
    // node'una bağlansa, ve Build node'u da tek başına game node'una
    // bağlansa"): the assets and the code go into Build, and Build alone
    // into the Scene, with the module that runs it.
    ProjectFlow::Edge assetsToBuild = edgeFrom(assetsNode, "build", "assets");
    ProjectFlow::Edge codesToBuild = edgeFrom(codesNode, "build", "code");
    ProjectFlow::Edge buildToScene = edgeFrom(buildNode, "scene", "module");
    assetsToBuild.in = "game";
    codesToBuild.in = "game";
    buildToScene.in = "game";
    // Every Modelling node's models go into the Game (D18).
    flow.edges.clear();
    for (const ProjectFlow::Node& modellingNode : modellingNodes)
    {
        flow.edges.push_back(edgeFrom(modellingNode, "game", "models"));
    }
    for (const ProjectFlow::Edge& edge : {architectToGame, gameToExport, assetsToBuild, codesToBuild, buildToScene})
    {
        flow.edges.push_back(edge);
    }

    // The map's heading: what waits on the user, else what failed, else what
    // works. Over the project's map's nodes, the Game by the one inside it
    // whose state it shows (Build failed, the Game working).
    flow.waiting = waitingOnUser;
    flow.failed = 0;
    std::vector<std::string> failedNames;
    std::vector<std::string> workingNames;
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (!node.in.empty())
        {
            continue;
        }
        std::string name = node.id == "game" && TextOf(node.facts, "stateOf") == "build" ? buildNode.name : node.name;
        if (node.state == "failed")
        {
            flow.failed++;
            failedNames.push_back(name);
        }
        else if (node.state == "working")
        {
            workingNames.push_back(name);
        }
    }
    auto joined = [](const std::vector<std::string>& names)
    {
        std::string text;
        for (size_t index = 0; index < names.size(); index++)
        {
            text += (index == 0 ? "" : (index + 1 == names.size() ? " and " : ", ")) + names[index];
        }
        return text;
    };
    if (flow.waiting > 0)
    {
        flow.summary = flow.waiting == 1 ? "1 thing waits for you" : std::to_string(flow.waiting) + " things wait for you";
        if (!failedNames.empty())
        {
            flow.summary += "; " + joined(failedNames) + " failed";
        }
    }
    else if (!failedNames.empty())
    {
        flow.summary = joined(failedNames) + " failed";
    }
    else if (!workingNames.empty())
    {
        flow.summary = joined(workingNames) + (workingNames.size() == 1 ? " is working" : " are working");
    }
    else
    {
        flow.summary = "Nothing waits for you";
    }

    // The Game's map's heading (D16), over its own three: Build's trust, a
    // failed build, then what works, the game's run by what it does.
    {
        flow.gameWaiting = buildNode.state == "waiting" ? 1 : 0;
        flow.gameFailed = 0;
        std::vector<std::string> gameFailedNames;
        std::vector<std::string> gameWorking;
        for (const ProjectFlow::Node* node : {&assetsNode, &codesNode, &buildNode, &sceneNode})
        {
            if (node->state == "failed")
            {
                flow.gameFailed++;
                gameFailedNames.push_back(node->name);
            }
            else if (node->state == "working")
            {
                gameWorking.push_back(node->id == "scene" ? "the game is " + node->word : node->name + " is working");
            }
        }
        std::string line;
        if (flow.gameWaiting > 0)
        {
            line = "1 thing waits for you";
            if (!gameFailedNames.empty())
            {
                line += "; " + joined(gameFailedNames) + " failed";
            }
        }
        else if (!gameFailedNames.empty())
        {
            line = joined(gameFailedNames) + " failed";
        }
        else if (!gameWorking.empty())
        {
            line = joined(gameWorking);
        }
        else
        {
            line = "Nothing waits for you";
        }
        if (!line.empty())
        {
            line[0] = (char)std::toupper((unsigned char)line[0]);
        }
        flow.gameSummary = line;
    }

    // The map's sum for the tab strip and Home's rows (M3 b): the ring's
    // colour, failed over waiting, and the heading's line.
    flow.isAnyNodeBusy = flow.run.isMeasuring;
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        flow.isAnyNodeBusy = flow.isAnyNodeBusy || node.isBusy || node.state == "working";
    }
    std::string ring = flow.failed > 0 ? "failed" : (flow.waiting > 0 ? "waiting" : "");
    Contexts::Get<TabService>()->TellFlow(projectDirectory, {{"ring", ring},
                                                             {"summary", flow.summary},
                                                             {"waiting", flow.waiting},
                                                             {"failed", flow.failed}});
}

nlohmann::json EditorUIProjectScene::ProjectFlowState() const
{
    nlohmann::json nodes = nlohmann::json::array();
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        nlohmann::json entry = {{"id", node.id},     {"name", node.name},     {"state", node.state},
                                {"word", node.word}, {"busy", node.isBusy}, {"facts", node.facts}};
        if (!node.in.empty())
        {
            entry["in"] = node.in;
        }
        nodes.push_back(entry);
    }
    nlohmann::json edges = nlohmann::json::array();
    for (const ProjectFlow::Edge& edge : flow.edges)
    {
        nlohmann::json entry = {{"from", edge.from},
                                {"to", edge.to},
                                {"label", edge.label},
                                {"runs", edge.runs},
                                {"state", edge.state}};
        if (!edge.in.empty())
        {
            entry["in"] = edge.in;
        }
        edges.push_back(entry);
    }
    std::string inFront = FlowNodeInFront();
    auto rectOf = [](const glm::vec4& rect) { return nlohmann::json::array({rect.x, rect.y, rect.z, rect.w}); };
    nlohmann::json barButtons = nlohmann::json::object();
    for (const auto& [id, rect] : flow.barButtons)
    {
        barButtons[id] = {rect.x, rect.y, rect.z, rect.w};
    }
    nlohmann::json cards = nlohmann::json::object();
    for (const auto& [id, rect] : flow.cards)
    {
        cards[id] = {rect.x, rect.y, rect.z, rect.w};
    }
    // The last workspace's opening or closing, frame by frame (M2 c).
    nlohmann::json transitionFrames = nlohmann::json::array();
    for (const ProjectFlow::Transition::Frame& frame : flow.transition.frames)
    {
        transitionFrames.push_back({{"seconds", frame.seconds},
                                    {"progress", frame.progress},
                                    {"eased", frame.eased},
                                    {"from", rectOf(frame.from)},
                                    {"to", rectOf(frame.to)},
                                    {"rect", rectOf(frame.rect)}});
    }
    nlohmann::json transition = {{"run", flow.transition.run},
                                 {"node", flow.transition.node},
                                 {"map", flow.transition.map},
                                 {"picture", flow.transition.hasPicture},
                                 {"opening", flow.transition.isOpening},
                                 {"running", flow.transition.isRunning},
                                 {"seconds", Theme::WorkspaceOpeningSeconds},
                                 {"curve", "ease out, 1 - (1 - t)^3"},
                                 {"mapFramesAtEnd", flow.transition.mapFramesAtEnd},
                                 {"mapFrames", flow.drawnFrames},
                                 {"frames", transitionFrames}};
    nlohmann::json picture = {{"takes", flow.pictureTakes},
                              {"milliseconds", flow.pictureMilliseconds},
                              {"width", flow.pictureWidth},
                              {"height", flow.pictureHeight},
                              {"everySecondsPlaying", ProjectFlow::PictureEveryPlaying},
                              {"everySecondsStopped", ProjectFlow::PictureEveryStopped}};
    if (flow.pictureTakes > 0)
    {
        picture["ageSeconds"] =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - flow.pictureTakenAt).count();
    }
    // The Game's own map (D16), as it was last drawn.
    nlohmann::json gameCards = nlohmann::json::object();
    for (const auto& [id, rect] : flow.gameCards)
    {
        gameCards[id] = rectOf(rect);
    }
    bool isGameMapShown = IsGameMapShown();
    nlohmann::json gameMap = {{"shown", isGameMapShown},
                              {"drawn", isGameMapShown && flow.gameDrawnFrames > 0},
                              {"summary", flow.gameSummary},
                              {"waiting", flow.gameWaiting},
                              {"failed", flow.gameFailed},
                              {"rect", rectOf(flow.gameMapRect)},
                              {"cards", gameCards},
                              {"rings", flow.gameDrawnRings},
                              {"edges", flow.gameDrawnEdges},
                              {"shortenedTexts", flow.gameShortenedTexts},
                              {"framesDrawn", flow.gameDrawnFrames}};
    return {{"shown", flow.isShown},
            {"drawn", flow.isShown && flow.drawnFrames > 0},
            {"inFront", inFront.empty() ? nlohmann::json() : nlohmann::json(inFront)},
            {"workspace", flow.workspace},
            {"level", flow.gameLevel},
            {"gameMap", gameMap},
            {"overlay", flow.overlay.empty() ? nlohmann::json() : nlohmann::json(flow.overlay)},
            {"waiting", flow.waiting},
            {"failed", flow.failed},
            {"summary", flow.summary},
            {"nodes", nodes},
            {"ownProblems", flow.ownProblems},
            {"edges", edges},
            // How often the facts were worked out and asked for since the
            // editor started (M4 (3)): asked every frame, worked out when due.
            {"facts", {{"built", flow.factsBuilt}, {"asked", flow.factsAsked}}},
            {"layout", {{"cards", cards},
                        {"rings", flow.drawnRings},
                        {"edges", flow.drawnEdges},
                        {"overlappingCards", flow.overlappingCards},
                        {"shortenedTexts", flow.shortenedTexts},
                        {"framesDrawn", flow.drawnFrames}}},
            {"picture", picture},
            {"bar", {{"name", flow.barName}, {"buttons", barButtons}}},
            {"card", flow.card.empty() ? nlohmann::json()
                                       : nlohmann::json({{"node", flow.card},
                                                         {"rect", rectOf(flow.cardRect)},
                                                         {"action", flow.cardActionLabel},
                                                         {"actionRect", rectOf(flow.cardAction)}})},
            {"architectField", {{"rect", rectOf(flow.architectField)}, {"words", flow.architectWords}}},
            {"newModelling", {{"rect", rectOf(flow.newModellingRect)},
                              {"naming", flow.isNamingModelling},
                              {"making", flow.isMakingModelling},
                              {"field", rectOf(flow.newModellingField)},
                              {"name", flow.modellingName},
                              {"problem", flow.modellingNameProblem}}},
            {"transition", transition}};
}

std::string EditorUIProjectScene::FlowNodeInFront() const
{
    if (!flow.overlay.empty())
    {
        return flow.overlay;
    }
    if (flow.isShown)
    {
        return std::string();
    }
    // The Game's viewport is its Scene node's (D16), the Modelling
    // workspace the node it shows (D18).
    if (flow.workspace == "modelling")
    {
        return ModellingFlowNode();
    }
    return flow.workspace == "game" && flow.gameLevel == "view" ? "scene" : flow.workspace;
}

bool EditorUIProjectScene::IsModellingFlowNode(const std::string& id)
{
    return id == "modelling" || id.rfind("modelling:", 0) == 0;
}

std::string EditorUIProjectScene::ModellingNodeOf(const std::string& id)
{
    return id.rfind("modelling:", 0) == 0 ? id.substr(std::string("modelling:").size()) : std::string();
}

std::string EditorUIProjectScene::ModellingFlowNode() const
{
    return modelling.node.empty() ? std::string("modelling") : "modelling:" + modelling.node;
}

void EditorUIProjectScene::OpenFlowNode(const std::string& node)
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    bool isModelling = IsModellingFlowNode(node);
    if (node == "game" || node == "scene" || isModelling)
    {
        // A workspace: the map gives way first, so what follows runs with
        // nothing to open (OpenWorkspaceFor). Opened from the map, it grows
        // out of its node (M2 c): the Game's map out of the Game's card, the
        // viewport out of the Game's card or the Scene's, its picture
        // growing into it (D16).
        bool isViewport = node == "scene";
        bool isGameMapShown = IsGameMapShown();
        if (flow.isShown && flow.cards.count(node == "scene" ? "game" : node) > 0)
        {
            StartFlowTransition(node == "scene" ? "game" : node, true, "project", isViewport);
        }
        else if (isViewport && isGameMapShown && flow.gameCards.count("scene") > 0)
        {
            StartFlowTransition("scene", true, "game", true);
        }
        else if (node == "game" && !flow.isShown && flow.workspace == "game" && flow.gameLevel == "view" &&
                 !modelling.isOpen && flow.gameCards.count("scene") > 0)
        {
            // From the viewport back to the Game's map: into the Scene node.
            StartFlowTransition("scene", false, "game", true);
        }
        flow.isShown = false;
        flow.overlay.clear();
        flow.card.clear();
        flow.workspace = isModelling ? "modelling" : "game";
        if (!isModelling)
        {
            flow.gameLevel = isViewport ? "view" : "map";
            flow.isPictureWanted = true;
        }
        if (!isModelling && modelling.isOpen)
        {
            registry->Execute("show_modelling_panel", {{"show", false}}, "map");
        }
        if (isModelling)
        {
            // Each Modelling node's own objects (D18).
            ShowModellingNode(ModellingNodeOf(node));
            if (!modelling.isOpen)
            {
                registry->Execute("show_modelling_panel", {{"show", true}}, "map");
            }
            // The panel is the Scene view's column.
            if (Contexts::Get<GameHost>()->ActiveView() != GameView::Scene)
            {
                registry->Execute("set_view", {{"view", "scene"}}, "map");
            }
        }
        return;
    }
    // Assets, Codes and Build stand on the Game's map (D16, D17): opened
    // from the project's, they open it with their card beside them.
    if ((node == "assets" || node == "codes" || node == "build") && flow.isShown)
    {
        OpenFlowNode("game");
    }
    // A small node opens over whatever is shown (D6): the Architect the
    // chat, the others a card of their own beside the node (M2 b).
    flow.overlay = node;
    if (node == "architect")
    {
        flow.card.clear();
        if (!isChatCardShown)
        {
            registry->Execute("toggle_chat", {{"show", true}}, "map");
        }
        return;
    }
    if (flow.card != node)
    {
        // Another node's card is not this one's: none drawn until the next
        // frame draws it.
        flow.cardRect = glm::vec4(0.0f);
        flow.cardAction = glm::vec4(0.0f);
        flow.cardActionLabel.clear();
    }
    flow.card = node;
}

bool EditorUIProjectScene::CloseFlowNode(const std::string& node)
{
    if (node == "game" || node == "scene" || IsModellingFlowNode(node))
    {
        return false;
    }
    if (node == "architect" && isChatCardShown)
    {
        Contexts::Get<CommandRegistry>()->Execute("toggle_chat", {{"show", false}}, "map");
    }
    if (flow.card == node)
    {
        flow.card.clear();
    }
    if (flow.overlay == node && !(node == "export" && isExportPopupOpen))
    {
        flow.overlay.clear();
    }
    return true;
}

void EditorUIProjectScene::ResetProjectFlow()
{
    flow.isShown = true;
    flow.workspace = "game";
    flow.gameLevel = "map";
    flow.overlay.clear();
    flow.card.clear();
    flow.transition.isRunning = false;
    flow.gameCards.clear();
    flow.gameDrawnFrames = 0;
    flow.architectWords.clear();
    flow.drawnFrames = 0;
    // Another project's picture is not this one's.
    for (unsigned int* texture : {&flow.pictureTexture, &flow.resolveTexture})
    {
        if (*texture != 0)
        {
            GLuint name = *texture;
            glDeleteTextures(1, &name);
            *texture = 0;
        }
    }
    for (unsigned int* framebuffer : {&flow.pictureFramebuffer, &flow.resolveFramebuffer})
    {
        if (*framebuffer != 0)
        {
            GLuint name = *framebuffer;
            glDeleteFramebuffers(1, &name);
            *framebuffer = 0;
        }
    }
    flow.pictureWidth = 0;
    flow.pictureHeight = 0;
    flow.pictureTakes = 0;
    flow.isPictureWanted = true;
}

void EditorUIProjectScene::OpenWorkspaceFor(const CommandSpec& spec, const nlohmann::json& args)
{
    // A read changes nothing to be seen, and the map's own commands are the
    // map's. The Game's own map (D16) gives way as the project's does.
    bool isGameMapShown = IsGameMapShown();
    if ((!flow.isShown && !isGameMapShown) || spec.readsOnly || spec.name == "show_flow" ||
        spec.name == "open_node")
    {
        return;
    }
    // The modelling panel opened, or a model shown on its stage: the
    // Modelling workspace, in the Scene view the panel is drawn in.
    bool opensPanel = spec.name == "show_modelling_panel" &&
                      (args.contains("show") ? args["show"].get<bool>() : !modelling.isOpen);
    if (opensPanel || spec.name == "view_model")
    {
        flow.isShown = false;
        flow.overlay.clear();
        flow.card.clear();
        flow.workspace = "modelling";
        if (Contexts::Get<GameHost>()->ActiveView() != GameView::Scene)
        {
            Contexts::Get<CommandRegistry>()->Execute("set_view", {{"view", "scene"}}, "map");
        }
        return;
    }
    // What acts on the game's world, its run or its views: the map gives way
    // to the workspace behind it, as it stood (D9: nothing that drives the
    // editor today changes, the modelling panel included).
    static const std::set<std::string> gameCategories = {"authoring", "camera", "run", "selection", "game",
                                                         "history"};
    static const std::set<std::string> gameViewCommands = {"save_game_screenshot", "capture_frames",
                                                           "render_frames", "start_recording", "toggle_recording"};
    if (gameCategories.count(spec.category) > 0 || gameViewCommands.count(spec.name) > 0)
    {
        flow.isShown = false;
        flow.overlay.clear();
        flow.card.clear();
        // The Game's viewport, not its map (D16).
        if (flow.workspace == "game")
        {
            flow.gameLevel = "view";
        }
    }
}

bool EditorUIProjectScene::IsFlowNode(const std::string& id) const
{
    for (const ProjectFlow::Node& node : flow.nodes)
    {
        if (node.id == id)
        {
            return true;
        }
    }
    const std::vector<std::string>& builtIn = FlowNodeIds();
    return std::find(builtIn.begin(), builtIn.end(), id) != builtIn.end();
}

bool EditorUIProjectScene::UseOwnNode(const std::string& id, bool isStop, std::string& outSaid)
{
    const ProjectNodes::Node* found = nullptr;
    for (const ProjectNodes::Node& own : flow.ownNodes)
    {
        if (own.id == id)
        {
            found = &own;
        }
    }
    if (found == nullptr)
    {
        outSaid = "The project has no node of its own named \"" + id + "\".";
        return false;
    }
    const ProjectNodes::Node& own = *found;
    std::string projectDirectory = flow.ownNodesProject;
    if (!own.run.empty() || isStop)
    {
        ProjectFlow::OwnNodeState& ownState = flow.ownStates[own.id];
        if (isStop)
        {
            if (!ownState.running)
            {
                outSaid = own.name + " is not running.";
                return false;
            }
            ownState.running->isStopAsked = true;
            outSaid = own.name + " is asked to stop.";
            return true;
        }
        if (ownState.running)
        {
            outSaid = own.name + " is running already.";
            return false;
        }
        auto run = std::make_shared<ProjectFlow::OwnRun>();
        ownState.running = run;
        ownState.startedAt = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
        ownState.startedSteady = std::chrono::steady_clock::now();
        ProjectBuilder::Project project = ProjectBuilder::ActiveProject();
        std::vector<std::string> arguments = own.run;
        std::string name = own.name;
        LogService::Log("[Flow] Running " + name + ": " + Joined(arguments));
        std::thread([run, project, arguments]()
        {
            // The command is the project's code (its hash takes it in): run
            // only while that code is trusted. Nothing thrown leaves here.
            int exitCode = -1;
            std::string refused;
            std::vector<std::string> lines;
            size_t lineCount = 0;
            try
            {
                std::string hash = ProjectBuilder::SourceTreeHash(project);
                if (!ProjectService::IsCodeTrusted(project.directory, {hash}))
                {
                    refused = "its code is not trusted: Build asks about it first";
                }
                else
                {
                    exitCode = Process::RunStreaming({arguments, project.directory, true},
                                                     [&](const std::string& line)
                                                     {
                                                         lineCount++;
                                                         if (line.find_first_not_of(" \t\r") != std::string::npos)
                                                         {
                                                             lines.push_back(line);
                                                             if (lines.size() > ProjectFlow::OwnLinesKept)
                                                             {
                                                                 lines.erase(lines.begin());
                                                             }
                                                         }
                                                         return !run->isStopAsked.load();
                                                     });
                    if (exitCode == -1 && lineCount == 0 && !run->isStopAsked.load())
                    {
                        refused = "it could not be started";
                    }
                }
            }
            catch (const std::exception& error)
            {
                refused = std::string("it could not be run: ") + error.what();
            }
            std::lock_guard<std::mutex> lock(run->mutex);
            run->exitCode = exitCode;
            run->refused = refused;
            run->lines = lines;
            run->lineCount = lineCount;
            run->isDone = true;
        }).detach();
        outSaid = name + " is running: " + Joined(arguments) + ".";
        return true;
    }
    std::string reason;
    std::string target = ProjectNodes::OpenTarget(projectDirectory, own, reason);
    if (target.empty())
    {
        outSaid = own.name + " opens nothing: " + reason + ".";
        return false;
    }
    if (!LocalDataService::OpenWithSystem(target, reason))
    {
        outSaid = "The system would not open " + target + ": " + reason + ".";
        return false;
    }
    LogService::Log("[Flow] Opened " + target);
    outSaid = own.name + " is open: " + target + ".";
    return true;
}

// The words above, for the Modelling workspace's list and map (M5 a).
bool EditorUIProjectScene::ModellingWaitsOnUser(const nlohmann::json& object)
{
    return WaitsOnUser(object);
}

bool EditorUIProjectScene::ModellingHasFailedStep(const nlohmann::json& object)
{
    return HasFailedStep(object);
}

bool EditorUIProjectScene::ModellingHasPassed(const nlohmann::json& object, const std::string& name)
{
    return HasPassed(object, name);
}
