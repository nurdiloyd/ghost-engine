// GHOST-AGENT: A DEVELOPMENT EXPORT'S OWN MCP SERVER (project-skills.md M3, D3).
//
// A development export is sent to machines with no engine checkout, no Python
// and no game repository, and an agent there must still drive its game and use
// the skills the game's repository made for it. This program is what the
// export's `.mcp.json` names: it speaks MCP over stdio (JSON-RPC 2.0, one
// message per line), finds the export's running player by the endpoint file
// every listening application writes (Constants::AgentEndpointsDir, its port
// and token), starts it when none runs, and hands the agent:
//
//   start_game, stop_game     the export's player, started and asked to quit
//   screenshot                the player's frame as an image
//   list_commands, run_command, wait_for_command, and each of the player's
//                             commands as a tool of its own
//   press_keys, click, type_text, scroll, look, gamepad, release
//                             input, as ghost-mcp.py sends it (agent-tools.md M3)
//   list_project_skills, read_project_skill
//                             the skills the export carries in .claude/skills/
//
// It is ghost-mcp.py's player half in C++, the one a checkout keeps; what each
// tool does and answers is said the same way there. It sits in the export at
// .claude/ghost-agent.exe, beside .claude/ghost-agent.json, which the export
// writes: the player's file name, the game's title and id.
//
// Threading: the main thread reads stdin; each request is answered on a thread
// of its own (a command can wait minutes), every one joined before the program
// ends, and a watcher thread tells the client its tools changed when the
// player comes or goes or offers other commands. Output is one line at a time
// under a mutex. Nothing here is the engine's: it links no runtime.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "httplib.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
    using Json = nlohmann::json;

    const char* const ServerName = "ghost-agent";
    const char* const ServerVersion = "1.0.0";
    const std::vector<std::string> ProtocolVersions = {"2025-06-18", "2025-03-26", "2024-11-05"};

    // How long one /command request waits before it answers 202, and how long
    // a tool call waits in all before it hands back the id to wait on.
    const int CommandRequestSeconds = 50;
    const int CommandCallSeconds = 15 * 60;
    // How often the watcher looks for the player coming or going.
    const int WatchSeconds = 5;
    // How long start_game waits for the player to listen.
    const int StartSeconds = 90;
    // How long stop_game waits for the player to close after `quit`.
    const int StopSeconds = 20;

    const char* const Instructions =
        "These tools drive a development export of a game made with Ghost Engine: the game's own player, its "
        "window, through the agent server it carries. start_game starts it when it is not running (stop_game asks "
        "it to quit); every other tool talks to the running one. Its commands are tools of their own (get_state, "
        "pause, step_frames, read_log, the game's game_*), and run_command runs one by name. To play: press_keys, "
        "click (0-1 across and down the game's window), type_text, scroll, look and gamepad; they hold the agent "
        "lock, which shuts the user's mouse and keys out, so call release when done. screenshot shows the frame. "
        "The game's own skills for an agent, made in its repository and carried by this export, are "
        "list_project_skills and read_project_skill: read one whole before doing what it is for, and follow it.";

    // --- Where this program and its export are ---

    std::filesystem::path OwnPath()
    {
        std::vector<wchar_t> buffer(32768);
        DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0 || length >= buffer.size())
        {
            return std::filesystem::path();
        }
        return std::filesystem::path(std::wstring(buffer.data(), length));
    }

    // The export's folder: this program sits in its .claude/.
    std::filesystem::path ExportRoot()
    {
        return OwnPath().parent_path().parent_path();
    }

    std::filesystem::path SkillsDirectory()
    {
        return ExportRoot() / ".claude" / "skills";
    }

    // What the export says of itself in .claude/ghost-agent.json: the
    // player's file name, the game's title and id. Empty fields where there
    // is none.
    struct ExportFacts
    {
        std::string playerFile;
        std::string title;
        std::string projectId;
    };

    ExportFacts ReadExportFacts()
    {
        ExportFacts facts;
        std::ifstream file(ExportRoot() / ".claude" / "ghost-agent.json", std::ios::binary);
        Json parsed = Json::parse(file, nullptr, false);
        if (!parsed.is_discarded() && parsed.is_object())
        {
            facts.playerFile = parsed.value("player", std::string());
            facts.title = parsed.value("title", std::string());
            facts.projectId = parsed.value("projectId", std::string());
        }
        return facts;
    }

    std::filesystem::path PlayerPath()
    {
        ExportFacts facts = ReadExportFacts();
        if (facts.playerFile.empty())
        {
            return std::filesystem::path();
        }
        return ExportRoot() / std::filesystem::u8path(facts.playerFile);
    }

    // UTF-8, which is what MCP's JSON carries (C++17: a std::string).
    std::string PathText(const std::filesystem::path& path)
    {
        return path.u8string();
    }

    std::string EnvironmentText(const char* name)
    {
        const char* value = std::getenv(name);
        return value == nullptr ? std::string() : std::string(value);
    }

    // Every listening application's endpoint file is here
    // (Constants::AgentEndpointsDir, ApplicationSupportDirectory on Windows).
    std::filesystem::path EndpointsDirectory()
    {
        const wchar_t* localAppData = _wgetenv(L"LOCALAPPDATA");
        if (localAppData == nullptr)
        {
            return std::filesystem::path();
        }
        return std::filesystem::path(localAppData) / "Ghost Engine" / "agents";
    }

    bool IsProcessRunning(long processId)
    {
        if (processId <= 0)
        {
            return false;
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(processId));
        if (process == nullptr)
        {
            // One that exists but is not ours to look at is denied, not gone.
            return GetLastError() == ERROR_ACCESS_DENIED;
        }
        DWORD exitCode = 0;
        bool isRunning = GetExitCodeProcess(process, &exitCode) && exitCode == STILL_ACTIVE;
        CloseHandle(process);
        return isRunning;
    }

    bool IsSameFile(const std::filesystem::path& first, const std::filesystem::path& second)
    {
        std::error_code error;
        bool isSame = std::filesystem::equivalent(first, second, error);
        return !error && isSame;
    }

    // The endpoint of this export's running player: one whose program is the
    // export's own, or, from a player that does not say its program, one of
    // the same game's id and title. The newest when there are several.
    // Empty (null) when none runs.
    Json FindPlayerEndpoint()
    {
        std::filesystem::path playerPath = PlayerPath();
        ExportFacts facts = ReadExportFacts();
        Json found;
        std::string foundStartedAt;
        std::error_code error;
        for (std::filesystem::directory_iterator iterator(EndpointsDirectory(), error), end;
             !error && iterator != end; iterator.increment(error))
        {
            if (iterator->path().extension() != ".json")
            {
                continue;
            }
            std::ifstream file(iterator->path(), std::ios::binary);
            Json endpoint = Json::parse(file, nullptr, false);
            if (endpoint.is_discarded() || !endpoint.is_object() || endpoint.value("kind", std::string()) != "player")
            {
                continue;
            }
            if (!IsProcessRunning(endpoint.value("pid", 0L)))
            {
                continue;
            }
            bool isOurs = false;
            std::string executable = endpoint.value("executable", std::string());
            if (!executable.empty())
            {
                isOurs = !playerPath.empty() && IsSameFile(std::filesystem::u8path(executable), playerPath);
            }
            else
            {
                isOurs = !facts.projectId.empty() && endpoint.value("projectId", std::string()) == facts.projectId &&
                         endpoint.value("name", std::string()) == facts.title;
            }
            if (!isOurs)
            {
                continue;
            }
            std::string startedAt = endpoint.value("startedAt", std::string());
            if (found.is_null() || startedAt > foundStartedAt)
            {
                found = endpoint;
                foundStartedAt = startedAt;
            }
        }
        return found;
    }

    // --- HTTP to the player's agent server ---

    std::mutex g_clientMutex;
    // Whether an answer has shown this bridge holding the input lock, so it
    // lets the lock go when its session ends rather than keeping the user out
    // for the server's two minutes.
    std::atomic<bool> g_mayHoldInputLock{false};
    std::string g_clientDescription = "mcp";

    std::string AgentName()
    {
        std::string name = EnvironmentText("GHOST_AGENT");
        if (name.empty())
        {
            name = "ghost-agent-" + std::to_string(GetCurrentProcessId());
        }
        return name.substr(0, 64);
    }

    std::string ClientDescription()
    {
        std::lock_guard<std::mutex> lock(g_clientMutex);
        return g_clientDescription;
    }

    // Raised when no player answers, with the sentence to give the agent.
    struct NoPlayer
    {
        std::string sentence;
    };

    // Raised for input the player refused or that cannot be sent.
    struct InputRefused
    {
        std::string sentence;
    };

    std::string NoPlayerSentence()
    {
        std::filesystem::path playerPath = PlayerPath();
        return "The game is not running" +
               (playerPath.empty() ? std::string() : " (" + PathText(playerPath.filename()) + ")") +
               ": start_game starts it.";
    }

    struct Response
    {
        int status = 0;
        std::string body;
    };

    // One request to the running player: GET when body is null, else POST of
    // it as JSON. Throws NoPlayer when none runs or none answers.
    Response PlayerRequest(const std::string& path, const Json& body, int timeoutSeconds)
    {
        Json endpoint = FindPlayerEndpoint();
        if (endpoint.is_null())
        {
            throw NoPlayer{NoPlayerSentence()};
        }
        httplib::Client client("127.0.0.1", endpoint.value("port", 0));
        client.set_connection_timeout(3, 0);
        client.set_read_timeout(timeoutSeconds, 0);
        client.set_write_timeout(10, 0);
        httplib::Headers headers = {{"X-Ghost-Agent", AgentName()}, {"X-Ghost-Client", ClientDescription()}};
        std::string token = endpoint.value("token", std::string());
        if (!token.empty())
        {
            headers.emplace("X-Ghost-Token", token);
        }
        httplib::Result result = body.is_null() ? client.Get(path, headers)
                                                : client.Post(path, headers, body.dump(), "application/json");
        if (!result)
        {
            throw NoPlayer{"The game (pid " + std::to_string(endpoint.value("pid", 0L)) + ") did not answer on port " +
                           std::to_string(endpoint.value("port", 0)) + ": " + httplib::to_string(result.error()) +
                           ". It may still be starting, or have stopped; start_game starts it."};
        }
        return Response{result->status, result->body};
    }

    struct JsonResponse
    {
        int status = 0;
        Json body;
    };

    JsonResponse PlayerJson(const std::string& path, const Json& body, int timeoutSeconds)
    {
        Response response = PlayerRequest(path, body, timeoutSeconds);
        Json parsed = Json::parse(response.body.empty() ? std::string("{}") : response.body, nullptr, false);
        if (parsed.is_discarded())
        {
            parsed = {{"error", "the game answered something that is not JSON"},
                      {"text", response.body.substr(0, 200)}};
        }
        return JsonResponse{response.status, parsed};
    }

    // --- Results ---

    Json TextResult(const std::string& text, bool isError = false, const Json& structured = Json())
    {
        Json result = {{"content", Json::array({{{"type", "text"}, {"text", text}}})}, {"isError", isError}};
        if (!structured.is_null())
        {
            result["structuredContent"] = structured;
        }
        return result;
    }

    std::string Base64(const std::string& bytes)
    {
        static const char* const alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string encoded;
        encoded.reserve((bytes.size() + 2) / 3 * 4);
        size_t index = 0;
        while (index + 2 < bytes.size())
        {
            unsigned int triple = (static_cast<unsigned char>(bytes[index]) << 16) |
                                  (static_cast<unsigned char>(bytes[index + 1]) << 8) |
                                  static_cast<unsigned char>(bytes[index + 2]);
            encoded += alphabet[(triple >> 18) & 63];
            encoded += alphabet[(triple >> 12) & 63];
            encoded += alphabet[(triple >> 6) & 63];
            encoded += alphabet[triple & 63];
            index += 3;
        }
        size_t remaining = bytes.size() - index;
        if (remaining == 1)
        {
            unsigned int single = static_cast<unsigned char>(bytes[index]) << 16;
            encoded += alphabet[(single >> 18) & 63];
            encoded += alphabet[(single >> 12) & 63];
            encoded += "==";
        }
        else if (remaining == 2)
        {
            unsigned int pair = (static_cast<unsigned char>(bytes[index]) << 16) |
                                (static_cast<unsigned char>(bytes[index + 1]) << 8);
            encoded += alphabet[(pair >> 18) & 63];
            encoded += alphabet[(pair >> 12) & 63];
            encoded += alphabet[(pair >> 6) & 63];
            encoded += '=';
        }
        return encoded;
    }

    // --- The skills the export carries (project-skills.md D4, D5) ---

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

    // The `key: value` lines between a SKILL.md's opening `---` lines, a list
    // given as [a, b] or as `- a` lines under its key, as ghost-mcp.py reads
    // them: each value a string or an array of strings.
    Json Frontmatter(const std::string& text)
    {
        Json fields = Json::object();
        std::istringstream lines(text);
        std::string line;
        if (!std::getline(lines, line) || Trimmed(line) != "---")
        {
            return fields;
        }
        std::string lastKey;
        while (std::getline(lines, line))
        {
            std::string stripped = Trimmed(line);
            if (stripped == "---")
            {
                break;
            }
            if (stripped.rfind("- ", 0) == 0 && !lastKey.empty())
            {
                if (!fields[lastKey].is_array())
                {
                    fields[lastKey] = Json::array();
                }
                fields[lastKey].push_back(Unquoted(stripped.substr(2)));
                continue;
            }
            size_t colon = line.find(':');
            if (colon == std::string::npos || line.empty() || line[0] == ' ' || line[0] == '\t')
            {
                continue;
            }
            std::string key = Trimmed(line.substr(0, colon));
            std::string value = Trimmed(line.substr(colon + 1));
            lastKey = key;
            if (value.size() >= 2 && value.front() == '[' && value.back() == ']')
            {
                Json items = Json::array();
                std::istringstream parts(value.substr(1, value.size() - 2));
                std::string part;
                while (std::getline(parts, part, ','))
                {
                    if (!Trimmed(part).empty())
                    {
                        items.push_back(Unquoted(part));
                    }
                }
                fields[key] = items;
            }
            else
            {
                fields[key] = Unquoted(value);
            }
        }
        return fields;
    }

    std::string ReadWholeFile(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        std::ostringstream contents;
        contents << file.rdbuf();
        return contents.str();
    }

    // The skills for a player: those whose ghost-targets name it. The export
    // copies no other, but a hand-made folder may hold some.
    Json PlayerSkills()
    {
        Json skills = Json::array();
        std::error_code error;
        std::vector<std::filesystem::path> folders;
        for (std::filesystem::directory_iterator iterator(SkillsDirectory(), error), end;
             !error && iterator != end; iterator.increment(error))
        {
            if (iterator->is_directory())
            {
                folders.push_back(iterator->path());
            }
        }
        std::sort(folders.begin(), folders.end());
        for (const std::filesystem::path& folder : folders)
        {
            std::filesystem::path skillFile = folder / "SKILL.md";
            if (!std::filesystem::is_regular_file(skillFile, error))
            {
                continue;
            }
            Json fields = Frontmatter(ReadWholeFile(skillFile));
            Json targets = Json::array();
            if (fields.contains("ghost-targets") && fields["ghost-targets"].is_array())
            {
                targets = fields["ghost-targets"];
            }
            else if (fields.contains("ghost-targets") && fields["ghost-targets"].is_string())
            {
                targets.push_back(fields["ghost-targets"]);
            }
            bool isForPlayer = false;
            for (const Json& target : targets)
            {
                std::string name = Trimmed(target.get<std::string>());
                std::transform(name.begin(), name.end(), name.begin(),
                               [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
                isForPlayer = isForPlayer || name == "player";
            }
            if (!isForPlayer)
            {
                continue;
            }
            std::string name = fields.value("name", std::string());
            skills.push_back({{"name", name.empty() ? PathText(folder.filename()) : name},
                              {"description", fields.value("description", std::string())},
                              {"folder", PathText(folder)}});
        }
        return skills;
    }

    const char* const ReadSkillDescription =
        "Read one of the game's skills whole (SKILL.md) with the files beside it, and follow it as a skill of your "
        "own: its paths are relative to its folder, which the answer names.";

    std::string ReadSkillToolDescription(const Json& skills)
    {
        std::string description = ReadSkillDescription;
        if (skills.empty())
        {
            return description;
        }
        description += " The game's skills:";
        for (const Json& skill : skills)
        {
            description += "\n- " + skill.value("name", std::string()) + ": " +
                           skill.value("description", std::string());
        }
        return description;
    }

    Json CallListProjectSkills()
    {
        Json skills = PlayerSkills();
        if (skills.empty())
        {
            return TextResult("This export carries no skills for an agent (" + PathText(SkillsDirectory()) +
                                  " holds none marked ghost-targets: player).",
                              false, {{"skills", skills}, {"folder", PathText(SkillsDirectory())}});
        }
        std::string text;
        for (const Json& skill : skills)
        {
            text += skill.value("name", std::string()) + ": " + skill.value("description", std::string()) + "\n";
        }
        text += "read_project_skill gives one whole. They are in " + PathText(SkillsDirectory()) + ".";
        return TextResult(text, false, {{"skills", skills}, {"folder", PathText(SkillsDirectory())}});
    }

    Json CallReadProjectSkill(const Json& arguments)
    {
        std::string asked = Trimmed(arguments.value("name", std::string()));
        Json skills = PlayerSkills();
        for (const Json& skill : skills)
        {
            std::filesystem::path folder = std::filesystem::u8path(skill.value("folder", std::string()));
            if (skill.value("name", std::string()) != asked && PathText(folder.filename()) != asked)
            {
                continue;
            }
            std::vector<std::string> files;
            std::error_code error;
            for (std::filesystem::recursive_directory_iterator iterator(folder, error), end;
                 !error && iterator != end; iterator.increment(error))
            {
                if (!iterator->is_regular_file())
                {
                    continue;
                }
                std::string relative = std::filesystem::relative(iterator->path(), folder).generic_u8string();
                if (relative != "SKILL.md")
                {
                    files.push_back(relative);
                }
            }
            std::sort(files.begin(), files.end());
            std::string note = "The skill " + skill.value("name", std::string()) + ", in " + PathText(folder);
            if (files.empty())
            {
                note += "; nothing beside it";
            }
            else
            {
                note += "; beside it: ";
                for (size_t index = 0; index < files.size(); index++)
                {
                    note += (index == 0 ? "" : ", ") + files[index];
                }
            }
            return TextResult(note + ".\n\n" + ReadWholeFile(folder / "SKILL.md"), false,
                              {{"name", skill["name"]}, {"folder", skill["folder"]}, {"files", files}});
        }
        std::string offered;
        for (const Json& skill : skills)
        {
            offered += (offered.empty() ? "" : ", ") + skill.value("name", std::string());
        }
        return TextResult("No skill named \"" + asked + "\". Offered: " + (offered.empty() ? "none" : offered) + ".",
                          true);
    }

    // --- Starting and stopping the export's player ---

    std::mutex g_startMutex;

    // The data folder an agent's run of the game keeps (project-skills.md
    // M3): its own, apart from the one the game keeps for whoever plays it on
    // this machine, so a test touches none of their saves, settings or
    // achievements. %LOCALAPPDATA%\Ghost Engine\agent-runs\<the game's id>,
    // given to the player as GHOST_DATA_DIR, as run_export gives its own.
    std::filesystem::path AgentRunDataDirectory()
    {
        ExportFacts facts = ReadExportFacts();
        std::string name = facts.projectId.empty() ? facts.title : facts.projectId;
        std::string legal;
        for (char character : name)
        {
            bool isAllowed = std::isalnum(static_cast<unsigned char>(character)) || character == '-' ||
                             character == '_' || character == '.' || character == ' ';
            legal += isAllowed ? character : '_';
        }
        if (Trimmed(legal).empty())
        {
            legal = "game";
        }
        return EndpointsDirectory().parent_path() / "agent-runs" / std::filesystem::u8path(Trimmed(legal));
    }

    Json CallStartGame(const Json& arguments)
    {
        std::lock_guard<std::mutex> lock(g_startMutex);
        Json running = FindPlayerEndpoint();
        if (!running.is_null())
        {
            return TextResult("The game is already running (pid " + std::to_string(running.value("pid", 0L)) +
                                  ", port " + std::to_string(running.value("port", 0)) + ").",
                              false, {{"pid", running["pid"]}, {"port", running["port"]}});
        }
        std::filesystem::path playerPath = PlayerPath();
        std::error_code error;
        if (playerPath.empty() || !std::filesystem::is_regular_file(playerPath, error))
        {
            return TextResult("This export's player is missing: .claude/ghost-agent.json names " +
                                  (playerPath.empty() ? std::string("none") : PathText(playerPath)) + ".",
                              true);
        }

        // GHOST_START_PAUSED and GHOST_SKIP_SPLASH are the player's own
        // (PlayerMain), set in this process's environment for the child to
        // inherit and cleared again, under the lock above.
        bool isPaused = arguments.value("paused", false);
        bool skipsSplash = arguments.value("skipSplash", true);
        std::string dataChoice = arguments.value("data", std::string("agent"));
        if (dataChoice != "agent" && dataChoice != "fresh" && dataChoice != "player")
        {
            return TextResult("data is \"agent\" (the agent's own folder, kept between runs), \"fresh\" (that "
                              "folder emptied first) or \"player\" (the folder the game keeps for whoever plays "
                              "it here: their saves).",
                              true);
        }
        // GHOST_WINDOW_MODE is the player's too (WindowService), for this
        // run only: a window unless the agent asks for the whole display.
        std::string windowChoice = arguments.value("window", std::string("windowed"));
        if (windowChoice != "windowed" && windowChoice != "borderless" && windowChoice != "fullscreen" &&
            windowChoice != "saved")
        {
            return TextResult("window is \"windowed\" (the default), \"borderless\", \"fullscreen\" or \"saved\" "
                              "(as the game's display settings say).",
                              true);
        }
        std::wstring windowMode = windowChoice == "saved" ? std::wstring()
                                                           : std::wstring(windowChoice.begin(), windowChoice.end());
        std::filesystem::path dataDirectory;
        if (dataChoice != "player")
        {
            dataDirectory = AgentRunDataDirectory();
            if (dataChoice == "fresh" && dataDirectory.parent_path().filename() == "agent-runs")
            {
                std::filesystem::remove_all(dataDirectory, error);
            }
            std::filesystem::create_directories(dataDirectory, error);
        }
        SetEnvironmentVariableW(L"GHOST_START_PAUSED", isPaused ? L"1" : nullptr);
        SetEnvironmentVariableW(L"GHOST_SKIP_SPLASH", skipsSplash ? L"1" : nullptr);
        SetEnvironmentVariableW(L"GHOST_DATA_DIR", dataDirectory.empty() ? nullptr : dataDirectory.wstring().c_str());
        SetEnvironmentVariableW(L"GHOST_WINDOW_MODE", windowMode.empty() ? nullptr : windowMode.c_str());

        std::wstring commandLine = L"\"" + playerPath.wstring() + L"\"";
        std::wstring workingDirectory = playerPath.parent_path().wstring();
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process = {};
        // No handles inherited: the player must not hold this program's stdio
        // pipes, or the client would wait on it after this program ends.
        BOOL started = CreateProcessW(playerPath.wstring().c_str(), commandLine.data(), nullptr, nullptr, FALSE,
                                      DETACHED_PROCESS, nullptr, workingDirectory.c_str(), &startup, &process);
        DWORD startError = GetLastError();
        SetEnvironmentVariableW(L"GHOST_START_PAUSED", nullptr);
        SetEnvironmentVariableW(L"GHOST_SKIP_SPLASH", nullptr);
        SetEnvironmentVariableW(L"GHOST_DATA_DIR", nullptr);
        SetEnvironmentVariableW(L"GHOST_WINDOW_MODE", nullptr);
        if (!started)
        {
            return TextResult("Could not start " + PathText(playerPath) + " (Windows error " +
                                  std::to_string(startError) + ").",
                              true);
        }
        long processId = static_cast<long>(process.dwProcessId);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);

        auto started_at = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - started_at < std::chrono::seconds(StartSeconds))
        {
            if (!IsProcessRunning(processId))
            {
                return TextResult("The game started and closed again before it listened (pid " +
                                      std::to_string(processId) + "): its log, in its data folder, says why.",
                                  true);
            }
            Json endpoint = FindPlayerEndpoint();
            if (!endpoint.is_null() && endpoint.value("pid", 0L) == processId)
            {
                try
                {
                    JsonResponse state = PlayerJson("/state", Json(), 15);
                    if (state.status == 200)
                    {
                        std::string dataNote =
                            dataDirectory.empty()
                                ? " It keeps the data of whoever plays it here: their saves, settings and "
                                  "achievements."
                                : " Its saves, settings and log are the agent's own, in " + PathText(dataDirectory) +
                                      (dataChoice == "fresh" ? ", emptied first." : ".");
                        std::string windowNote =
                            windowChoice == "saved"
                                ? " Its window is as its display settings say."
                                : " Its window is " + windowChoice + " for this run (its display settings unchanged).";
                        return TextResult("Started the game (pid " + std::to_string(processId) + ", port " +
                                              std::to_string(endpoint.value("port", 0)) + ")" +
                                              (isPaused ? ", held from its first step: step_frames steps it, "
                                                          "resume lets it go."
                                                        : ".") +
                                              dataNote + windowNote,
                                          false,
                                          {{"pid", processId},
                                           {"port", endpoint["port"]},
                                           {"window", windowChoice},
                                           {"dataDirectory", dataDirectory.empty() ? Json() : Json(PathText(dataDirectory))}});
                    }
                }
                catch (const NoPlayer&)
                {
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        return TextResult("The game (pid " + std::to_string(processId) + ") did not listen within " +
                              std::to_string(StartSeconds) + " s. It may still be loading: call start_game again.",
                          true);
    }

    Json CallStopGame()
    {
        // A game that quits takes its lock with it.
        g_mayHoldInputLock.store(false);
        Json endpoint = FindPlayerEndpoint();
        if (endpoint.is_null())
        {
            return TextResult("The game is not running.");
        }
        long processId = endpoint.value("pid", 0L);
        try
        {
            PlayerJson("/command", {{"name", "quit"}, {"args", Json::object()}}, 15);
        }
        catch (const NoPlayer&)
        {
        }
        auto askedAt = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - askedAt < std::chrono::seconds(StopSeconds))
        {
            if (!IsProcessRunning(processId))
            {
                return TextResult("The game saved and closed (pid " + std::to_string(processId) + ").");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(processId));
        if (process != nullptr)
        {
            TerminateProcess(process, 1);
            CloseHandle(process);
        }
        return TextResult("The game did not close within " + std::to_string(StopSeconds) +
                              " s of quit, so it was ended (pid " + std::to_string(processId) + ").",
                          true);
    }

    // --- The player's commands ---

    // The commands as /commands lists them; null when no player answers.
    Json PlayerCommands()
    {
        try
        {
            JsonResponse answer = PlayerJson("/commands", Json(), 5);
            if (answer.status != 200)
            {
                return Json();
            }
            return answer.body.value("commands", Json::array());
        }
        catch (const NoPlayer&)
        {
            return Json();
        }
    }

    Json AnswerResult(int status, const Json& answer)
    {
        if (status == 202)
        {
            return TextResult("Still running as command id " + answer.value("id", Json()).dump() +
                                  "; wait_for_command with that id gives its answer.",
                              false, answer);
        }
        if (status != 200)
        {
            return TextResult(answer.dump(1), true, answer);
        }
        std::string text = answer.value("message", std::string());
        if (answer.contains("data") && !answer["data"].is_null() && !answer["data"].empty())
        {
            text += "\n" + answer["data"].dump(1);
        }
        return TextResult(text, !answer.value("ok", false), answer);
    }

    Json FollowRunning(int status, Json answer, std::chrono::steady_clock::time_point startedAt, int totalSeconds)
    {
        while (status == 202)
        {
            int passedSeconds = static_cast<int>(
                std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - startedAt)
                    .count());
            if (passedSeconds >= totalSeconds)
            {
                break;
            }
            int waitSeconds = std::max(1, std::min(CommandRequestSeconds, totalSeconds - passedSeconds));
            JsonResponse next = PlayerJson("/command?id=" + answer.value("id", Json()).dump() +
                                               "&timeoutSeconds=" + std::to_string(waitSeconds),
                                           Json(), waitSeconds + 15);
            status = next.status;
            answer = next.body;
        }
        return AnswerResult(status, answer);
    }

    Json RunPlayerCommand(const std::string& name, const Json& arguments)
    {
        auto startedAt = std::chrono::steady_clock::now();
        JsonResponse answer = PlayerJson("/command",
                                         {{"name", name},
                                          {"args", arguments.is_object() ? arguments : Json::object()},
                                          {"timeoutSeconds", CommandRequestSeconds}},
                                         CommandRequestSeconds + 15);
        return FollowRunning(answer.status, answer.body, startedAt, CommandCallSeconds);
    }

    Json CallListCommands()
    {
        Json commands = PlayerCommands();
        if (commands.is_null())
        {
            return TextResult(NoPlayerSentence(), true);
        }
        std::string text;
        for (const Json& command : commands)
        {
            std::string arguments;
            if (command.contains("inputSchema") && command["inputSchema"].contains("properties"))
            {
                for (const auto& [key, value] : command["inputSchema"]["properties"].items())
                {
                    arguments += (arguments.empty() ? "" : ", ") + key;
                }
            }
            text += command.value("name", std::string()) + "(" + arguments + ")";
            if (!command.value("available", true))
            {
                text += "  (" + command.value("unavailableReason", std::string()) + ")";
            }
            text += "\n";
        }
        return TextResult(text, false, {{"commands", commands}});
    }

    // The game's frame as the model is shown it: a JPEG shrunk to `width`
    // pixels across (/frame?view=game, the runtime's own encoder), since a
    // window's whole frame is megabytes of PNG, more than a client takes in
    // one image. `path` also saves the whole frame there, as the PNG
    // /screenshot gives.
    Json CallScreenshot(const Json& arguments)
    {
        int width = std::max(64, std::min(4096, arguments.value("width", 1568)));
        int quality = std::max(10, std::min(100, arguments.value("quality", 80)));
        Response frame = PlayerRequest("/frame?view=game&width=" + std::to_string(width) +
                                           "&quality=" + std::to_string(quality),
                                       Json(), 20);
        if (frame.status != 200 || frame.body.size() < 4 || static_cast<unsigned char>(frame.body[0]) != 0xFF ||
            static_cast<unsigned char>(frame.body[1]) != 0xD8)
        {
            return TextResult("The game did not answer with a frame (HTTP " + std::to_string(frame.status) + "): " +
                                  frame.body.substr(0, 200),
                              true);
        }
        std::string note = "The game's frame, at most " + std::to_string(width) + " pixels across (" +
                           std::to_string(frame.body.size() / 1024) + " KB of JPEG)";
        try
        {
            JsonResponse state = PlayerJson("/state", Json(), 10);
            if (state.status == 200 && state.body.contains("window") && state.body["window"].contains("points"))
            {
                const Json& points = state.body["window"]["points"];
                note += "; the window is " + points[0].dump() + "x" + points[1].dump() +
                        " points, which click's space \"window\" takes";
            }
        }
        catch (const NoPlayer&)
        {
        }
        std::string savePath = arguments.value("path", std::string());
        if (!savePath.empty())
        {
            Response whole = PlayerRequest("/screenshot", Json(), 20);
            const std::string signature = "\x89PNG\r\n\x1a\n";
            if (whole.status == 200 && whole.body.compare(0, signature.size(), signature) == 0)
            {
                std::filesystem::path path = std::filesystem::absolute(std::filesystem::u8path(savePath));
                std::error_code error;
                std::filesystem::create_directories(path.parent_path(), error);
                std::ofstream file(path, std::ios::binary);
                file.write(whole.body.data(), static_cast<std::streamsize>(whole.body.size()));
                note += "; the whole frame's PNG is at " + PathText(path);
            }
            else
            {
                note += "; the whole frame could not be saved (HTTP " + std::to_string(whole.status) + ")";
            }
        }
        return Json{{"content", Json::array({{{"type", "image"}, {"data", Base64(frame.body)},
                                              {"mimeType", "image/jpeg"}},
                                             {{"type", "text"}, {"text", note + "."}}})},
                    {"isError", false}};
    }

    // --- Input (agent-tools.md M3), as ghost-mcp.py sends it ---

    // GLFW's key codes by the names ghost::Key uses; Cmd is Control here.
    const std::map<std::string, int>& KeyCodes()
    {
        static const std::map<std::string, int> codes = []()
        {
            std::map<std::string, int> table = {
                {"space", 32}, {"apostrophe", 39}, {"comma", 44}, {"minus", 45}, {"period", 46}, {"slash", 47},
                {"semicolon", 59}, {"equal", 61}, {"leftbracket", 91}, {"backslash", 92}, {"rightbracket", 93},
                {"escape", 256}, {"enter", 257}, {"tab", 258}, {"backspace", 259}, {"insert", 260},
                {"delete", 261}, {"right", 262}, {"left", 263}, {"down", 264}, {"up", 265}, {"pageup", 266},
                {"pagedown", 267}, {"home", 268}, {"end", 269}, {"shift", 340}, {"leftshift", 340},
                {"control", 341}, {"ctrl", 341}, {"leftcontrol", 341}, {"alt", 342}, {"option", 342},
                {"leftalt", 342}, {"super", 343}, {"leftsuper", 343}, {"cmd", 341}, {"command", 341}};
            for (char letter = 'a'; letter <= 'z'; letter++)
            {
                table[std::string(1, letter)] = 'A' + (letter - 'a');
            }
            for (int digit = 0; digit < 10; digit++)
            {
                table["digit" + std::to_string(digit)] = 48 + digit;
                table[std::to_string(digit)] = 48 + digit;
            }
            for (int number = 1; number <= 12; number++)
            {
                table["f" + std::to_string(number)] = 289 + number;
            }
            return table;
        }();
        return codes;
    }

    std::vector<int> ChordCodes(const std::string& chord)
    {
        std::vector<int> codes;
        std::istringstream parts(chord);
        std::string part;
        while (std::getline(parts, part, '+'))
        {
            std::string name = Trimmed(part);
            std::string folded = name;
            std::transform(folded.begin(), folded.end(), folded.begin(),
                           [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
            auto found = KeyCodes().find(folded);
            if (found == KeyCodes().end())
            {
                throw InputRefused{"No key is named \"" + name +
                                   "\". Names: Space, Enter, Escape, Tab, Backspace, Delete, Left, Right, Up, Down, "
                                   "A-Z, Digit0-Digit9, F1-F12, Shift, Control, Alt, Cmd."};
            }
            codes.push_back(found->second);
        }
        return codes;
    }

    void SendInput(const Json& event)
    {
        JsonResponse answer = PlayerJson("/input", event, 10);
        if (answer.status == 423)
        {
            // The user takes the game over with a double Escape
            // (agent-input-blocking.md D2): the lock is then theirs.
            if (answer.body.value("holder", std::string()) == "user")
            {
                throw InputRefused{"The user took the game over with a double Escape and is playing it: wait "
                                   "until they leave it (" + answer.body.value("hint", std::string()) + ")."};
            }
            throw InputRefused{"Another agent holds the input lock (" + answer.body.value("holder", std::string("?")) +
                               "): wait, or ask it to release."};
        }
        if (answer.status != 200)
        {
            throw InputRefused{"The game refused the input (HTTP " + std::to_string(answer.status) +
                               "): " + answer.body.dump()};
        }
    }

    // Returns once `count` more frames have taken what was sent: each /state
    // is answered by a frame, in order with /input's events.
    Json WaitFrames(int count)
    {
        Json state;
        for (int frame = 0; frame < count; frame++)
        {
            state = PlayerJson("/state", Json(), 15).body;
        }
        return state;
    }

    Json InputAnswer(const std::string& sentence, const Json& state, Json extra = Json::object())
    {
        Json game = state.is_object() ? state.value("game", Json::object()) : Json::object();
        std::string lockHolder;
        if (state.is_object() && state.contains("agentServer"))
        {
            lockHolder = state["agentServer"].value("lockHolder", std::string());
        }
        std::string hearing = !game.value("running", false) ? "The game ignored it: its run is not going."
                              : game.value("paused", false) ? "The game is held: it reads this at its next step "
                                                              "(step_frames)."
                                                            : "The game heard it.";
        std::string lockNote = lockHolder.empty()
                                   ? "No agent holds the input lock."
                               : lockHolder == "user"
                                   ? "The user took the game over with a double Escape: input is refused until "
                                     "they leave it."
                                   : "This agent (" + lockHolder + ") holds the input lock: the user's mouse and "
                                     "keys are ignored until release, or 120 s without a request of this agent's.";
        extra["game"] = {{"running", game.value("running", Json())}, {"paused", game.value("paused", Json())}};
        extra["lockHolder"] = lockHolder;
        if (lockHolder == AgentName())
        {
            g_mayHoldInputLock.store(true);
        }
        return TextResult(sentence + " " + hearing + " " + lockNote, false, extra);
    }

    std::pair<double, double> WindowPoint(const Json& arguments)
    {
        double x = arguments.value("x", 0.0);
        double y = arguments.value("y", 0.0);
        if (arguments.value("space", std::string("game")) == "window")
        {
            return {x, y};
        }
        if (x < 0.0 || x > 1.0 || y < 0.0 || y > 1.0)
        {
            throw InputRefused{"With space \"game\", x and y are 0 to 1 across and down the game's window; give "
                               "space \"window\" for window points."};
        }
        JsonResponse state = PlayerJson("/state", Json(), 15);
        Json viewport = state.body.value("game", Json::object()).value("viewport", Json::object());
        if (state.status != 200 || viewport.value("width", 0.0) <= 0.0)
        {
            throw InputRefused{"The game draws nothing yet, so there is nowhere to click: wait for it to load."};
        }
        return {viewport.value("x", 0.0) + x * viewport.value("width", 0.0),
                viewport.value("y", 0.0) + y * viewport.value("height", 0.0)};
    }

    Json CallPressKeys(const Json& arguments)
    {
        int holdFrames = std::max(1, std::min(600, arguments.value("holdFrames", 1)));
        std::vector<std::vector<int>> chords;
        std::string names;
        for (const Json& chord : arguments.value("keys", Json::array()))
        {
            std::string text = chord.is_string() ? chord.get<std::string>() : chord.dump();
            chords.push_back(ChordCodes(text));
            names += (names.empty() ? "" : ", ") + text;
        }
        if (chords.empty())
        {
            throw InputRefused{"keys names no key."};
        }
        Json before = PlayerJson("/state", Json(), 15).body;
        for (const std::vector<int>& codes : chords)
        {
            for (int code : codes)
            {
                SendInput({{"type", "key"}, {"key", code}, {"action", 1}});
            }
            WaitFrames(holdFrames);
            for (auto code = codes.rbegin(); code != codes.rend(); ++code)
            {
                SendInput({{"type", "key"}, {"key", *code}, {"action", 0}});
            }
            WaitFrames(1);
        }
        Json state = WaitFrames(1);
        double gameSeconds = state.value("game", Json::object()).value("simulatedSeconds", 0.0) -
                             before.value("game", Json::object()).value("simulatedSeconds", 0.0);
        char seconds[32];
        std::snprintf(seconds, sizeof(seconds), "%.4f", gameSeconds);
        return InputAnswer("Pressed " + names + ", each held " + std::to_string(holdFrames) + " frame(s); " + seconds +
                               " s of game time passed.",
                           state, {{"gameSeconds", gameSeconds}});
    }

    std::string PointText(double x, double y)
    {
        char text[64];
        std::snprintf(text, sizeof(text), "(%.1f, %.1f)", x, y);
        return text;
    }

    Json CallClick(const Json& arguments)
    {
        auto [x, y] = WindowPoint(arguments);
        std::string buttonName = arguments.value("button", std::string("left"));
        int button = buttonName == "right" ? 2 : buttonName == "middle" ? 1 : 0;
        SendInput({{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 0}});
        // A frame over the point before the press, as a hand gives one.
        WaitFrames(1);
        SendInput({{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 1}, {"button", button}});
        SendInput({{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 2}, {"button", button}});
        Json state = WaitFrames(2);
        return InputAnswer("Clicked " + buttonName + " at window point " + PointText(x, y) + ".", state,
                           {{"windowPoint", {x, y}}});
    }

    Json CallTypeText(const Json& arguments)
    {
        std::string text = arguments.value("text", std::string());
        // One character a frame, each a whole UTF-8 sequence.
        int count = 0;
        size_t index = 0;
        while (index < text.size())
        {
            unsigned char lead = static_cast<unsigned char>(text[index]);
            size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : 4;
            SendInput({{"type", "char"}, {"char", text.substr(index, length)}});
            WaitFrames(1);
            index += length;
            count++;
        }
        Json state = WaitFrames(1);
        return InputAnswer("Typed " + std::to_string(count) + " character(s).", state);
    }

    Json CallScroll(const Json& arguments)
    {
        auto [x, y] = WindowPoint(arguments);
        double notches = arguments.value("yoffset", 0.0);
        SendInput({{"type", "mouse"}, {"x", x}, {"y", y}, {"action", 0}});
        SendInput({{"type", "scroll"}, {"xoffset", 0}, {"yoffset", notches}});
        Json state = WaitFrames(2);
        return InputAnswer("Scrolled " + Json(notches).dump() + " notch(es) at window point " + PointText(x, y) + ".",
                           state, {{"windowPoint", {x, y}}});
    }

    Json CallLook(const Json& arguments)
    {
        double dx = arguments.value("dx", 0.0);
        double dy = arguments.value("dy", 0.0);
        SendInput({{"type", "look"}, {"dx", dx}, {"dy", dy}});
        Json state = WaitFrames(2);
        bool isCaptured = state.value("game", Json::object()).value("pointerCaptured", false);
        std::string motion = "(" + Json(dx).dump() + ", " + Json(dy).dump() + ")";
        return InputAnswer(isCaptured ? "Looked by " + motion + " window points."
                                      : "Sent a look of " + motion + ", but the game did not have the pointer (it "
                                        "did not ask for it), so it moved nothing.",
                           state, {{"pointerCaptured", isCaptured}});
    }

    Json CallGamepad(const Json& arguments)
    {
        Json buttons = arguments.value("buttons", Json::object());
        Json axes = arguments.value("axes", Json::object());
        Json event = {{"type", "gamepad"}, {"buttons", buttons}, {"axes", axes}};
        if (arguments.value("release", false))
        {
            event["release"] = true;
        }
        SendInput(event);
        std::string held;
        Json state;
        if (arguments.contains("holdFrames"))
        {
            int holdFrames = std::max(1, std::min(600, arguments.value("holdFrames", 1)));
            state = WaitFrames(holdFrames);
            Json letGo = {{"type", "gamepad"}, {"buttons", Json::object()}, {"axes", Json::object()}};
            for (const auto& [name, value] : buttons.items())
            {
                letGo["buttons"][name] = false;
            }
            for (const auto& [name, value] : axes.items())
            {
                letGo["axes"][name] = 0.0;
            }
            SendInput(letGo);
            WaitFrames(2);
            held = " for " + std::to_string(holdFrames) + " frame(s)";
        }
        else
        {
            state = WaitFrames(2);
        }
        Json pad = state.value("game", Json::object()).value("gamepad", Json::object());
        std::string down;
        for (const Json& name : pad.value("down", Json::array()))
        {
            down += (down.empty() ? "" : ", ") + name.get<std::string>();
        }
        return InputAnswer("Held the gamepad" + held + ": " + (down.empty() ? std::string("nothing") : down) +
                               " down, axes " + pad.value("axes", Json::object()).dump() + ".",
                           state, {{"gamepad", pad}});
    }

    Json CallRelease()
    {
        JsonResponse answer = PlayerJson("/release", Json::object(), 10);
        if (answer.status != 423)
        {
            g_mayHoldInputLock.store(false);
        }
        if (answer.status == 423 && answer.body.value("holder", std::string()) == "user")
        {
            return TextResult("The user holds the lock: they took the game over with a double Escape.", true,
                              answer.body);
        }
        if (answer.status == 423)
        {
            return TextResult("Another agent holds the lock (" + answer.body.value("holder", std::string()) +
                                  "); only it can release it.",
                              true, answer.body);
        }
        if (answer.body.value("status", std::string()) == "released")
        {
            return TextResult("Released: the user's mouse and keys work again.", false, answer.body);
        }
        return TextResult("No lock was held.", false, answer.body);
    }

    // --- The tools ---

    Json Tool(const std::string& name, const std::string& title, const std::string& description,
              const Json& properties, const Json& required = Json::array(), bool readsOnly = false)
    {
        Json schema = {{"type", "object"}, {"properties", properties}};
        if (!required.empty())
        {
            schema["required"] = required;
        }
        Json annotations = {{"title", title}};
        if (readsOnly)
        {
            annotations["readOnlyHint"] = true;
        }
        return {{"name", name}, {"description", description}, {"inputSchema", schema}, {"annotations", annotations}};
    }

    Json FixedTools(const Json& skills)
    {
        Json pointProperties = {
            {"x", {{"type", "number"}, {"description", "Across: 0 to 1 of the game's window, or window points."}}},
            {"y", {{"type", "number"}, {"description", "Down: 0 to 1 of the game's window, or window points."}}},
            {"space", {{"type", "string"}, {"enum", {"game", "window"}},
                       {"description", "\"game\" (the default) or \"window\"."}}}};
        Json clickProperties = pointProperties;
        clickProperties["button"] = {{"type", "string"}, {"enum", {"left", "middle", "right"}},
                                     {"description", "Which button; left when left out."}};
        Json scrollProperties = pointProperties;
        scrollProperties["yoffset"] = {{"type", "number"}, {"description", "Notches; positive is up."}};
        const std::string lockNote = " Takes the input lock and keeps it: call release when done.";
        return Json::array({
            Tool("start_game", "Start game",
                 "Start this export's game when it is not running, and wait for it to listen. paused starts its run "
                 "held (step_frames steps it, resume lets it go); the studio's splash is skipped unless skipSplash "
                 "is false. data says where the run keeps its saves, settings, achievements and log: \"agent\" "
                 "(the default) a folder of the agent's own, kept between runs, \"fresh\" that folder emptied "
                 "first, and \"player\" the folder of whoever plays the game on this machine, their saves, only "
                 "when they ask for it. window says how it is shown, for this run only: \"windowed\" (the default) "
                 "a framed window, so the machine stays usable beside it; \"borderless\" or \"fullscreen\" over "
                 "the whole display, only when the test needs it (a full-screen look, the display's own "
                 "resolution); \"saved\" as the game's display settings say.",
                 {{"paused", {{"type", "boolean"}, {"description", "Hold the run from its first step."}}},
                  {"skipSplash", {{"type", "boolean"}, {"description", "Skip the splash (the default)."}}},
                  {"data", {{"type", "string"}, {"enum", {"agent", "fresh", "player"}},
                            {"description", "The run's data folder; \"agent\" when left out."}}},
                  {"window", {{"type", "string"}, {"enum", {"windowed", "borderless", "fullscreen", "saved"}},
                              {"description", "How the game's window is shown; \"windowed\" when left out."}}}}),
            Tool("stop_game", "Stop game",
                 "Ask the game to quit as its own Quit does (it saves), and end it if it has not closed in 20 s.",
                 Json::object()),
            Tool("screenshot", "Screenshot",
                 "The game's current frame as an image: a JPEG at most width pixels across (1568 when left out). "
                 "path also saves the whole frame there as a PNG, at the window's own pixels.",
                 {{"width", {{"type", "integer"}, {"minimum", 64}, {"maximum", 4096},
                             {"description", "Pixels across, at most; 1568 when left out."}}},
                  {"quality", {{"type", "integer"}, {"minimum", 10}, {"maximum", 100},
                               {"description", "The JPEG's quality; 80 when left out."}}},
                  {"path", {{"type", "string"}, {"description", "Also save the whole frame's PNG at this path."}}}},
                 Json::array(), true),
            Tool("list_commands", "List commands",
                 "Every command the running game offers, with its arguments and whether it can run now (and why "
                 "not). Each is also a tool of its own.",
                 Json::object(), Json::array(), true),
            Tool("run_command", "Run command",
                 "Run one of the game's commands by its name, with its arguments: for one the tools did not list.",
                 {{"name", {{"type", "string"}, {"description", "The command's name."}}},
                  {"args", {{"type", "object"}, {"description", "Its arguments, as list_commands gives them."}}}},
                 {"name"}),
            Tool("wait_for_command", "Wait for command",
                 "Wait for the answer of a command that was still running when its call came back (it gave an id).",
                 {{"id", {{"type", "integer"}, {"description", "The id the command's call gave."}}},
                  {"timeoutSeconds", {{"type", "number"}, {"description", "How long to wait, up to 900 (600)."}}}},
                 {"id"}, true),
            Tool("press_keys", "Press keys",
                 "Press keys, one after another, as a hand would: each held for holdFrames frames, then let go. A key "
                 "is a name - Space, Enter, Escape, Tab, Backspace, Delete, Left, Right, Up, Down, A to Z, Digit0 to "
                 "Digit9, F1 to F12, Shift, Control, Alt, Cmd (Control here) - and a chord joins them with +." +
                     lockNote,
                 {{"keys", {{"type", "array"}, {"items", {{"type", "string"}}}, {"minItems", 1},
                            {"description", "The keys or chords, in order, e.g. [\"Space\"] or [\"W\", \"Shift+E\"]."}}},
                  {"holdFrames", {{"type", "integer"}, {"minimum", 1}, {"maximum", 600},
                                  {"description", "How many frames each is held; 1 when left out. The answer gives "
                                                  "the game time that passed (gameSeconds)."}}}},
                 {"keys"}),
            Tool("click", "Click",
                 "Click at a point: with space \"game\" (the default) x and y are 0 to 1 across and down the game's "
                 "window, and with \"window\" they are window points. The press and the release land in frames of "
                 "their own." + lockNote,
                 clickProperties, {"x", "y"}),
            Tool("type_text", "Type text",
                 "Type characters into whatever has the keyboard, one a frame. Enter or Backspace are press_keys'." +
                     lockNote,
                 {{"text", {{"type", "string"}, {"description", "What to type."}}}}, {"text"}),
            Tool("scroll", "Scroll", "Turn the wheel over a point, as click places one: positive yoffset is up." +
                                         lockNote,
                 scrollProperties, {"yoffset", "x", "y"}),
            Tool("look", "Look",
                 "Move the mouse as a game with mouse look reads it: dx and dy in window points, right and down "
                 "positive, handed to the game as one frame's motion while it asks for the pointer." + lockNote,
                 {{"dx", {{"type", "number"}, {"description", "Window points to the right (negative: left)."}}},
                  {"dy", {{"type", "number"}, {"description", "Window points down (negative: up)."}}}},
                 {"dx", "dy"}),
            Tool("gamepad", "Gamepad",
                 "Hold a gamepad as the game reads one: buttons names those pressed (true) or let go (false) - a, b, "
                 "x, y, leftBumper, rightBumper, back, start, guide, leftThumb, rightThumb, dpadUp, dpadRight, "
                 "dpadDown, dpadLeft - and axes sets leftX, leftY, rightX, rightY (-1 to 1) and leftTrigger, "
                 "rightTrigger (0 to 1). What is given stays so until given again; release true lets everything go "
                 "first; with holdFrames what this call set is let go after that many frames." + lockNote,
                 {{"buttons", {{"type", "object"}, {"additionalProperties", {{"type", "boolean"}}}}},
                  {"axes", {{"type", "object"}, {"additionalProperties", {{"type", "number"}}}}},
                  {"release", {{"type", "boolean"}}},
                  {"holdFrames", {{"type", "integer"}, {"minimum", 1}, {"maximum", 600}}}}),
            Tool("release", "Release input",
                 "Give the input lock back, so the user's mouse and keys work again at once. Call it when done with "
                 "press_keys, click, type_text, scroll, look and gamepad.",
                 Json::object()),
            Tool("list_project_skills", "List the game's skills",
                 "The game's own skills for an agent, made in its repository and carried by this export in "
                 ".claude/skills/: each with its name, description and folder. read_project_skill gives one whole.",
                 Json::object(), Json::array(), true),
            Tool("read_project_skill", "Read a skill", ReadSkillToolDescription(skills),
                 {{"name", {{"type", "string"}, {"description", "The skill's name."}}}}, {"name"}, true),
        });
    }

    Json CommandTool(const Json& command)
    {
        std::string name = command.value("name", std::string());
        std::string title = name;
        std::replace(title.begin(), title.end(), '_', ' ');
        if (!title.empty())
        {
            title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
        }
        Json annotations = {{"title", title}};
        if (command.value("readsOnly", false))
        {
            annotations["readOnlyHint"] = true;
        }
        Json schema = command.value("inputSchema", Json());
        if (!schema.is_object())
        {
            schema = {{"type", "object"}, {"properties", Json::object()}};
        }
        return {{"name", name},
                {"description", command.value("description", std::string())},
                {"inputSchema", schema},
                {"annotations", annotations}};
    }

    // The tools, and what they were made from, for the watcher to compare.
    struct ToolList
    {
        Json tools;
        std::string signature;
    };

    ToolList MakeToolList()
    {
        Json skills = PlayerSkills();
        Json tools = FixedTools(skills);
        std::vector<std::string> fixedNames;
        for (const Json& tool : tools)
        {
            fixedNames.push_back(tool["name"].get<std::string>());
        }
        Json commands = PlayerCommands();
        std::string signature = skills.dump() + "|";
        if (!commands.is_null())
        {
            for (const Json& command : commands)
            {
                std::string name = command.value("name", std::string());
                signature += name + ",";
                if (std::find(fixedNames.begin(), fixedNames.end(), name) == fixedNames.end())
                {
                    tools.push_back(CommandTool(command));
                }
            }
        }
        else
        {
            signature += "(no game)";
        }
        return ToolList{tools, signature};
    }

    Json CallTool(const std::string& name, const Json& arguments)
    {
        try
        {
            try
            {
                if (name == "start_game")
                {
                    return CallStartGame(arguments);
                }
                if (name == "stop_game")
                {
                    return CallStopGame();
                }
                if (name == "list_project_skills")
                {
                    return CallListProjectSkills();
                }
                if (name == "read_project_skill")
                {
                    return CallReadProjectSkill(arguments);
                }
                if (name == "screenshot")
                {
                    return CallScreenshot(arguments);
                }
                if (name == "list_commands")
                {
                    return CallListCommands();
                }
                if (name == "press_keys")
                {
                    return CallPressKeys(arguments);
                }
                if (name == "click")
                {
                    return CallClick(arguments);
                }
                if (name == "type_text")
                {
                    return CallTypeText(arguments);
                }
                if (name == "scroll")
                {
                    return CallScroll(arguments);
                }
                if (name == "look")
                {
                    return CallLook(arguments);
                }
                if (name == "gamepad")
                {
                    return CallGamepad(arguments);
                }
                if (name == "release")
                {
                    return CallRelease();
                }
                if (name == "run_command")
                {
                    return RunPlayerCommand(arguments.value("name", std::string()),
                                            arguments.value("args", Json::object()));
                }
                if (name == "wait_for_command")
                {
                    int totalSeconds = std::min(900, static_cast<int>(arguments.value("timeoutSeconds", 600.0)));
                    return FollowRunning(202, {{"id", arguments.value("id", Json())}},
                                         std::chrono::steady_clock::now(), totalSeconds);
                }
                return RunPlayerCommand(name, arguments);
            }
            catch (const InputRefused& refusal)
            {
                return TextResult(refusal.sentence, true);
            }
        }
        catch (const NoPlayer& absence)
        {
            return TextResult(absence.sentence, true);
        }
        catch (const std::exception& problem)
        {
            return TextResult(std::string("The call failed: ") + problem.what(), true);
        }
    }

    // --- JSON-RPC over stdio ---

    class McpServer
    {
    public:
        void Serve()
        {
            std::thread watcher([this]() { Watch(); });
            std::string line;
            while (std::getline(std::cin, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                if (Trimmed(line).empty())
                {
                    continue;
                }
                Json message = Json::parse(line, nullptr, false);
                if (message.is_discarded())
                {
                    Send({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32700}, {"message", "Not JSON"}}}});
                    continue;
                }
                std::vector<Json> messages;
                if (message.is_array())
                {
                    messages.assign(message.begin(), message.end());
                }
                else
                {
                    messages.push_back(message);
                }
                for (Json& each : messages)
                {
                    // A tool call can wait minutes on a command; the rest of
                    // the conversation does not wait with it.
                    std::lock_guard<std::mutex> lock(workersMutex);
                    JoinFinishedWorkers();
                    std::shared_ptr<std::atomic<bool>> isDone = std::make_shared<std::atomic<bool>>(false);
                    std::thread thread([this, each, isDone]()
                    {
                        HandleSafely(each);
                        isDone->store(true);
                    });
                    workers.push_back(Worker{std::move(thread), isDone});
                }
            }
            {
                std::lock_guard<std::mutex> lock(watchMutex);
                isEnding = true;
            }
            watchCondition.notify_all();
            watcher.join();
            std::lock_guard<std::mutex> lock(workersMutex);
            for (Worker& worker : workers)
            {
                worker.thread.join();
            }
            // Best effort: the game may be gone, and nothing raised here may
            // end the process with an abort.
            if (g_mayHoldInputLock.load())
            {
                try
                {
                    CallRelease();
                }
                catch (...)
                {
                }
            }
        }

    private:
        // A request's thread and whether it has answered, so a finished one is
        // joined when the next request comes rather than kept to the end.
        struct Worker
        {
            std::thread thread;
            std::shared_ptr<std::atomic<bool>> isDone;
        };

        // Under workersMutex.
        void JoinFinishedWorkers()
        {
            for (auto worker = workers.begin(); worker != workers.end();)
            {
                if (worker->isDone->load())
                {
                    worker->thread.join();
                    worker = workers.erase(worker);
                }
                else
                {
                    ++worker;
                }
            }
        }

        void Send(const Json& message)
        {
            std::string line = message.dump(-1, ' ', false, Json::error_handler_t::replace);
            std::lock_guard<std::mutex> lock(outputMutex);
            std::fwrite(line.data(), 1, line.size(), stdout);
            std::fputc('\n', stdout);
            std::fflush(stdout);
        }

        void Respond(const Json& requestId, const Json& result)
        {
            Send({{"jsonrpc", "2.0"}, {"id", requestId}, {"result", result}});
        }

        void RespondError(const Json& requestId, int code, const std::string& text)
        {
            Send({{"jsonrpc", "2.0"}, {"id", requestId}, {"error", {{"code", code}, {"message", text}}}});
        }

        void Handle(const Json& message)
        {
            std::string method = message.value("method", std::string());
            Json parameters = message.value("params", Json::object());
            if (!message.contains("id") || message["id"].is_null())
            {
                if (method == "notifications/initialized")
                {
                    isInitialized.store(true);
                }
                return;
            }
            const Json& requestId = message["id"];
            if (method == "initialize")
            {
                Json clientInfo = parameters.value("clientInfo", Json::object());
                if (!clientInfo.value("name", std::string()).empty())
                {
                    std::lock_guard<std::mutex> lock(g_clientMutex);
                    g_clientDescription = ("mcp " + clientInfo.value("name", std::string()) + "/" +
                                           clientInfo.value("version", std::string("?")))
                                              .substr(0, 64);
                }
                std::string requested = parameters.value("protocolVersion", std::string());
                bool isKnown = std::find(ProtocolVersions.begin(), ProtocolVersions.end(), requested) !=
                               ProtocolVersions.end();
                ExportFacts facts = ReadExportFacts();
                std::string instructions = Instructions;
                if (!facts.title.empty())
                {
                    instructions = "The game is " + facts.title + ". " + instructions;
                }
                Respond(requestId, {{"protocolVersion", isKnown ? requested : ProtocolVersions.front()},
                                    {"capabilities", {{"tools", {{"listChanged", true}}}}},
                                    {"serverInfo", {{"name", ServerName}, {"version", ServerVersion}}},
                                    {"instructions", instructions}});
            }
            else if (method == "ping")
            {
                Respond(requestId, Json::object());
            }
            else if (method == "tools/list")
            {
                ToolList list = MakeToolList();
                {
                    std::lock_guard<std::mutex> lock(watchMutex);
                    listedSignature = list.signature;
                }
                Respond(requestId, {{"tools", list.tools}});
            }
            else if (method == "tools/call")
            {
                Respond(requestId, CallTool(parameters.value("name", std::string()),
                                            parameters.value("arguments", Json::object())));
            }
            else
            {
                RespondError(requestId, -32601, "No method named " + method);
            }
        }

        void HandleSafely(const Json& message)
        {
            try
            {
                Handle(message);
            }
            catch (const std::exception& problem)
            {
                if (message.contains("id") && !message["id"].is_null())
                {
                    RespondError(message["id"], -32603, problem.what());
                }
            }
        }

        // Tells the client its tools changed when the game came or went, or
        // offers other commands or skills than the ones it was given.
        void Watch()
        {
            std::unique_lock<std::mutex> lock(watchMutex);
            while (!watchCondition.wait_for(lock, std::chrono::seconds(WatchSeconds), [this]() { return isEnding; }))
            {
                lock.unlock();
                std::string signature = MakeToolList().signature;
                lock.lock();
                if (isInitialized.load() && signature != listedSignature)
                {
                    listedSignature = signature;
                    lock.unlock();
                    Send({{"jsonrpc", "2.0"}, {"method", "notifications/tools/list_changed"}});
                    lock.lock();
                }
            }
        }

        std::mutex outputMutex;
        std::mutex workersMutex;
        std::vector<Worker> workers;
        std::mutex watchMutex;
        std::condition_variable watchCondition;
        bool isEnding = false;
        std::string listedSignature;
        std::atomic<bool> isInitialized{false};
    };
}

int main()
{
    // MCP's messages are UTF-8 lines; the console's code page and its CRLF
    // translation must not touch them.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::ios::sync_with_stdio(false);
    McpServer server;
    server.Serve();
    return 0;
}
