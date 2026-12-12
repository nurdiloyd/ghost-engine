#include "Contexts/Services/AgentServer.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/GameHostCommands.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/ScreenRecorder.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/SaveFiles.h"
#include "Infrastructure/ShrunkPng.h"
#include "Text/TextLayout.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace
{
    long long SteadyNowNanoseconds()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    long long LockLeaseNanoseconds()
    {
        return static_cast<long long>(AgentServer::LockLeaseSeconds * 1.0e9);
    }

    long long UserHoldNanoseconds()
    {
        return static_cast<long long>(AgentServer::UserHoldSeconds * 1.0e9);
    }

    // What a refusal says of whoever holds the lock (a 423's hint).
    std::string LockedHint(const std::string& holder)
    {
        if (holder == AgentServer::UserHolder)
        {
            return "the user took the app over with a double Escape and is using it; it is free again " +
                   std::to_string(static_cast<int>(AgentServer::UserHoldSeconds)) +
                   " s after the user's last input";
        }
        return "another agent is driving the app";
    }

    // The longest agent name taken. A name is only ever compared and echoed.
    const size_t MaximumAgentNameLength = 64;

    // The longest chat title kept, in bytes of UTF-8 (X-Ghost-Chat). A title is
    // only ever shown.
    const size_t MaximumChatLength = 120;

    // X-Ghost-Chat's value as the title it carries: percent-encoded UTF-8
    // decoded, control characters dropped, and cut to MaximumChatLength
    // where a character begins, so no character is cut in half.
    std::string DecodeChatHeader(const std::string& encoded)
    {
        auto hexValue = [](char digit) -> int
        {
            if (digit >= '0' && digit <= '9')
            {
                return digit - '0';
            }
            if (digit >= 'a' && digit <= 'f')
            {
                return digit - 'a' + 10;
            }
            if (digit >= 'A' && digit <= 'F')
            {
                return digit - 'A' + 10;
            }
            return -1;
        };
        std::string decoded;
        for (size_t index = 0; index < encoded.size(); ++index)
        {
            unsigned char byte = static_cast<unsigned char>(encoded[index]);
            if (encoded[index] == '%' && index + 2 < encoded.size() &&
                hexValue(encoded[index + 1]) >= 0 && hexValue(encoded[index + 2]) >= 0)
            {
                byte = static_cast<unsigned char>(hexValue(encoded[index + 1]) * 16 + hexValue(encoded[index + 2]));
                index += 2;
            }
            if (byte >= 0x20 && byte != 0x7F)
            {
                decoded.push_back(static_cast<char>(byte));
            }
        }
        if (decoded.size() > MaximumChatLength)
        {
            size_t cut = MaximumChatLength;
            while (cut > 0 && (static_cast<unsigned char>(decoded[cut]) & 0xC0) == 0x80)
            {
                --cut;
            }
            decoded.resize(cut);
        }
        return decoded;
    }

    // How long /command waits for a command to be done, unless it says, and
    // the longest it may ask for (editor-commands.md D2).
    const double DefaultCommandTimeoutSeconds = 60.0;
    const double MaximumCommandTimeoutSeconds = 600.0;

    // What AgentServer::UseIdentity said this application is.
    struct ApplicationIdentity
    {
        std::string kind = "editor";
        std::string name = "Ghost Engine";
        std::string projectId;
    };

    ApplicationIdentity& CurrentIdentity()
    {
        static ApplicationIdentity identity;
        return identity;
    }

    // The endpoint file's path as a signal handler may read it: set once,
    // before the flag, and never freed.
    char g_endpointPathForSignal[4096] = {0};
    volatile std::sig_atomic_t g_isEndpointPathForSignalSet = 0;

    // Now, in UTC, as ISO 8601: when an endpoint file says its server started.
    std::string UtcTimestamp()
    {
        std::time_t now = std::time(nullptr);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &now);
#else
        gmtime_r(&now, &utc);
#endif
        char text[32];
        std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc);
        return text;
    }
}

void AgentServer::RemoveEndpointFileFromSignalHandler()
{
#ifndef _WIN32
    if (g_isEndpointPathForSignalSet != 0)
    {
        unlink(g_endpointPathForSignal);
    }
#endif
}

void AgentServer::UseIdentity(const std::string& kind, const std::string& name, const std::string& projectId)
{
    ApplicationIdentity& identity = CurrentIdentity();
    identity.kind = kind;
    identity.name = name;
    identity.projectId = projectId;
}

struct AgentServer::FrameRequest
{
    enum class Kind
    {
        ListCommands,
        RunCommand,
        ReadState
    };
    Kind kind = Kind::RunCommand;

    // For RunCommand: which, with what, for whom, and who else holds the lock
    // (empty when nobody else does).
    std::string name;
    nlohmann::json arguments;
    std::string agentName;
    std::string otherLockHolder;

    // The frame's answer, under frameRequestMutex. Either the whole answer
    // (`status`, `body`), or — for a command that ran — its reply, which the
    // asking thread then waits on.
    bool isAnswered = false;
    int status = 200;
    nlohmann::json body;
    bool hasReply = false;
    CommandReply reply;
};

#ifdef GHOST_AGENT_SERVER
#include "Plugins/httplib.h"
#include <nlohmann/json.hpp>
#include <random>

namespace
{
    // Any web page may read an answer, which the editor's Debug server has
    // always allowed. A development export's server, which wants a token, lets
    // no page read it (drive-exports.md M3): no browser client exists, and a
    // page must not reach a game on a player's machine.
    void AllowAnyOrigin(httplib::Response& res)
    {
#ifdef GHOST_AGENT_TOKEN
        (void)res;
#else
        res.set_header("Access-Control-Allow-Origin", "*");
#endif
    }

    // 32 random bytes as hex, made once per start.
    std::string MakeToken()
    {
        std::random_device source;
        static const char* digits = "0123456789abcdef";
        std::string token;
        for (int index = 0; index < 32; ++index)
        {
            unsigned int value = source() & 0xFF;
            token += digits[value >> 4];
            token += digits[value & 0x0F];
        }
        return token;
    }

    // Compared in time that does not depend on where they first differ.
    bool IsSameToken(const std::string& given, const std::string& expected)
    {
        if (given.size() != expected.size())
        {
            return false;
        }
        unsigned char difference = 0;
        for (size_t index = 0; index < given.size(); ++index)
        {
            difference |= static_cast<unsigned char>(given[index] ^ expected[index]);
        }
        return difference == 0;
    }
}
#endif

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "Plugins/stb_image_write.h"

void AgentServer::Bind()
{
    // What get_state says of the server: whether it listens, where, who holds
    // the lock, and who has asked anything in the last minute — an MCP client
    // among them is a Claude session connected through ghost-mcp.py.
    Contexts::Get<CommandRegistry>()->AddStateSection("agentServer", [this]()
    {
        static const char* stateNames[] = {"notBuilt", "starting", "listening", "failed"};
        nlohmann::json agents = nlohmann::json::array();
        for (const AgentPresence& agent : RecentAgents(60.0))
        {
            agents.push_back({{"name", agent.name},
                              {"client", agent.client},
                              {"chat", agent.chat},
                              {"secondsAgo", agent.secondsSinceLastRequest}});
        }
        nlohmann::json state;
        state["state"] = stateNames[listenState.load()];
        state["port"] = port.load();
        state["identity"] = {{"kind", CurrentIdentity().kind},
                             {"name", CurrentIdentity().name},
                             {"projectId", CurrentIdentity().projectId},
                             {"pid", ProcessId()},
                             {"tokenRequired", !token.empty()},
                             {"endpointFile", isEndpointWritten.load() ? endpointPath : std::string()}};
        state["lockHolder"] = LockHolder();
        state["mcpConnected"] = !ConnectedMcpClients().empty();
        AgentPresence active = ActiveAgent();
        state["activeAgent"] = active.name;
        state["activeChat"] = active.chat;
        state["agents"] = agents;
        return state;
    });

#ifdef GHOST_AGENT_SERVER
    if (server != nullptr)
    {
        return;
    }

    LogService::Log("[AgentServer] Initializing Agent Server...");

    // Built and routed on the main thread, so the pointer is fully published
    // before the worker thread touches it. The worker runs only the blocking
    // listen(), which is what removed an old race between Shutdown() and a
    // server that had not been constructed yet.
    server = new httplib::Server();
    // httplib's listen loop asks the socket for a connection with a timeout
    // and looks for stop() between asks: a millisecond on Windows by default,
    // a thousand wakings a second, which with the tabs' channel was most of
    // an untouched editor's CPU (editor-performance.md M5). A connection
    // still wakes it at once; only stop() waits for the timeout.
    server->set_idle_interval(0, 100000);

    // httplib's default socket option is SO_REUSEPORT, and on macOS that lets a
    // second editor bind a port the first is already listening on. Both then
    // answer, and whichever the kernel hands a request to is the editor an agent
    // is driving. SO_REUSEADDR alone still lets a restarted editor take its port
    // back at once, while the old socket lingers, but refuses a second live
    // listener, so an editor whose port is taken is told so (see listen below).
    //
    // On Windows SO_REUSEADDR means the opposite: it ALLOWS a second listener
    // on a port in use. SO_EXCLUSIVEADDRUSE is what refuses one there, and
    // httplib's helper takes care of winsock's const char* option argument
    // (windows-port.md D10).
    server->set_socket_options([](socket_t socket)
    {
#ifdef _WIN32
        httplib::detail::set_socket_opt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
        int enable = 1;
        setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
#endif
    });

    // Every request passes through here before its route: it must name its
    // agent, it is stamped, and it is decided against the lock (AgentServer.h).
    // A request refused here never reaches its route, so a refused /input
    // queues nothing.
#ifdef GHOST_AGENT_TOKEN
    token = MakeToken();
#endif
    server->set_pre_routing_handler([this](const httplib::Request& req, httplib::Response& res)
    {
        // A tab behind the window may be asleep between frames (editor-tabs.md
        // D8): every request wakes it, so it answers at once.
        WindowService::WakeMainLoop();
        // A development export's server answers only who read its token from
        // the endpoint file, which only this user can (drive-exports.md M3).
        if (!token.empty() && !IsSameToken(req.get_header_value("X-Ghost-Token"), token))
        {
            res.status = 401;
            nlohmann::json refusal = {
                {"error", "no token, or the wrong one"},
                {"hint", "send this application's token, from its endpoint file in " +
                             Constants::AgentEndpointsDir() + ", in an X-Ghost-Token header"}
            };
            res.set_content(refusal.dump(), "application/json");
            return httplib::Server::HandlerResponse::Handled;
        }

        std::string agentName = req.get_header_value("X-Ghost-Agent");
        if (agentName.empty() || agentName.size() > MaximumAgentNameLength || agentName == ArchitectDriver ||
            agentName == UserHolder)
        {
            AllowAnyOrigin(res);
            res.status = 400;
            nlohmann::json refusal = {
                {"error", "no agent name"},
                {"hint", "name this agent in an X-Ghost-Agent header, at most 64 characters, not \"architect\" or \"user\""}
            };
            res.set_content(refusal.dump(), "application/json");
            return httplib::Server::HandlerResponse::Handled;
        }

        long long now = SteadyNowNanoseconds();
        // The user's hand, sent through the test hook, is nobody's driving:
        // no activity, no lock (SetUserInputHandler). Said in a header, since
        // the body is not read yet when this runs.
#ifdef GHOST_DEBUG_HOOKS
        if (req.path == "/input" && req.get_header_value("X-Ghost-As-User") == "1")
        {
            return httplib::Server::HandlerResponse::Unhandled;
        }
#endif
        // Listing what could be done is not doing it: an MCP server lists the
        // commands every few seconds for as long as its session lives, and
        // counted as activity that made the window's glow blink with every
        // poll. It still counts as presence, below.
        bool isListing = (req.method == "GET" && req.path == "/commands");
        // Nor is a picture of the overlay: counted, it would light the very
        // glow it is a picture of.
        bool isOverlayPicture = (req.path == "/screenshot" && req.has_param("overlay") &&
                                 req.get_param_value("overlay") != "0");
        if (!isListing && !isOverlayPicture)
        {
            lastRequestNanoseconds.store(now);
        }

        {
            std::lock_guard<std::mutex> presenceLock(presenceMutex);
            PresenceRecord& record = presence[agentName];
            std::string client = req.get_header_value("X-Ghost-Client");
            record.client = client.substr(0, MaximumAgentNameLength);
            record.chat = DecodeChatHeader(req.get_header_value("X-Ghost-Chat"));
            record.lastRequestNanoseconds = now;
            if (!isListing && !isOverlayPicture)
            {
                record.lastActiveNanoseconds = now;
            }
            const long long anHour = 3600LL * 1000000000LL;
            for (auto entry = presence.begin(); entry != presence.end();)
            {
                entry = (now - entry->second.lastRequestNanoseconds > anHour) ? presence.erase(entry) : std::next(entry);
            }
        }

        bool drives = (req.path == "/input" || req.path == "/exec");
        // Driving is changing something: input, a prompt, or a command that
        // does not only read (stamped by the frame that runs it,
        // AnswerFrameRequest). A read — a picture, the state, the objects —
        // shuts the user out of nothing (IsDriving).
        if (drives)
        {
            lastDrivingNanoseconds.store(now);
        }
        std::lock_guard<std::mutex> lock(lockMutex);
        bool isHeld = IsLeaseLive(now);
        if (!lockHolder.empty() && !isHeld)
        {
            LogLapse();
            lockHolder.clear();
        }

        if (isHeld && lockHolder != agentName)
        {
            if (!drives)
            {
                return httplib::Server::HandlerResponse::Unhandled;
            }
            bool isUsers = (lockHolder == UserHolder);
            double leaseSeconds = isUsers ? UserHoldSeconds : LockLeaseSeconds;
            double releasesInSeconds = leaseSeconds - static_cast<double>(now - lockHolderLastRequestNanoseconds) / 1.0e9;
            AllowAnyOrigin(res);
            res.status = 423;
            nlohmann::json refusal = {
                {"error", "locked"},
                {"holder", lockHolder},
                {"releasesInSeconds", releasesInSeconds},
                {"hint", LockedHint(lockHolder) + "; reads (/screenshot, /objects) still work"}
            };
            res.set_content(refusal.dump(), "application/json");
            return httplib::Server::HandlerResponse::Handled;
        }

        // The holder's requests, all of them, keep its lease alive; a
        // /command never takes the lock (D1), which `drives` leaves out.
        if (isHeld)
        {
            lockHolderLastRequestNanoseconds = now;
        }
        else if (drives)
        {
            lockHolder = agentName;
            lockHolderLastRequestNanoseconds = now;
            LogService::Log("[AgentServer] Lock taken by " + agentName);
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    server->Post("/release", [this](const httplib::Request& req, httplib::Response& res)
    {
        AllowAnyOrigin(res);
        std::string agentName = req.get_header_value("X-Ghost-Agent");
        std::lock_guard<std::mutex> lock(lockMutex);
        if (!IsLeaseLive(SteadyNowNanoseconds()))
        {
            lockHolder.clear();
            res.set_content("{\"status\":\"not held\"}", "application/json");
            return;
        }
        if (lockHolder != agentName)
        {
            res.status = 423;
            nlohmann::json refusal = {{"error", "locked"}, {"holder", lockHolder}};
            res.set_content(refusal.dump(), "application/json");
            return;
        }
        LogService::Log("[AgentServer] Lock released by " + agentName);
        lockHolder.clear();
        res.set_content("{\"status\":\"released\"}", "application/json");
    });

    server->Get("/frame", [this](const httplib::Request& req, httplib::Response& res)
    {
        AnswerFrame(req, res);
    });

    server->Get("/screenshot", [this](const httplib::Request& req, httplib::Response& res)
    {
        if (req.has_param("view"))
        {
            AnswerViewScreenshot(req.get_param_value("view"), res);
            return;
        }

        bool withOverlay = req.has_param("overlay") && req.get_param_value("overlay") != "0";
        std::atomic<bool>& requested = withOverlay ? overlayScreenshotRequested : screenshotRequested;
        const std::vector<unsigned char>& buffer = withOverlay ? overlayScreenshotBuffer : screenshotBuffer;
        {
            std::lock_guard<std::mutex> lock(screenshotMutex);
            requested.store(true);
        }

        std::unique_lock<std::mutex> waitLock(screenshotMutex);
        screenshotCV.wait(waitLock, [this, &requested]()
        {
            return !requested.load() || stopping.load();
        });

        AllowAnyOrigin(res);
        if (requested.load())
        {
            res.status = 503;
            return;
        }
        res.set_content(reinterpret_cast<const char*>(buffer.data()), buffer.size(), "image/png");
    });

    server->Get("/objects", [this](const httplib::Request&, httplib::Response& res)
    {
        AllowAnyOrigin(res);

        // Asked of the frame rather than answered here: the game's world is main
        // thread only, and this is the server's thread.
        std::unique_lock<std::mutex> waitLock(objectsMutex);
        objectsRequested = true;
        objectsCV.wait(waitLock, [this]()
        {
            return !objectsRequested || stopping.load();
        });

        if (objectsRequested)
        {
            res.status = 503;
            return;
        }
        res.set_content(objectsJson, "application/json");
    });

    server->Post("/input", [this](const httplib::Request& req, httplib::Response& res)
    {
        AllowAnyOrigin(res);
        AgentEvent event;
        if (!ParseInputEvent(req.body, event))
        {
            res.status = 400;
            return;
        }
#ifdef GHOST_DEBUG_HOOKS
        event.isAsUser = (req.get_header_value("X-Ghost-As-User") == "1");
#endif
        {
            std::lock_guard<std::mutex> lock(eventsMutex);
            events.push_back(event);
        }
        res.set_content("{\"status\":\"ok\"}", "application/json");
    });

    server->Post("/exec", [this](const httplib::Request& req, httplib::Response& res)
    {
        AllowAnyOrigin(res);

        {
            std::lock_guard<std::mutex> lock(promptMutex);
            if (!promptHandler)
            {
                res.status = 501;
                res.set_content("{\"status\":\"no prompt handler\"}", "application/json");
                return;
            }
        }

        try
        {
            AgentEvent event;
            event.type = "exec";
            event.text = nlohmann::json::parse(req.body).value("cmd", "");

            std::lock_guard<std::mutex> lock(eventsMutex);
            events.push_back(event);

            res.set_content("{\"status\":\"queued\"}", "application/json");
        }
        catch (...)
        {
            res.status = 400;
        }
    });

    server->Get("/commands", [this](const httplib::Request&, httplib::Response& res)
    {
        AllowAnyOrigin(res);
        auto request = std::make_shared<FrameRequest>();
        request->kind = FrameRequest::Kind::ListCommands;
        if (!AskFrame(request))
        {
            res.status = 503;
            return;
        }
        res.set_content(request->body.dump(), "application/json");
    });

    server->Get("/state", [this](const httplib::Request&, httplib::Response& res)
    {
        AllowAnyOrigin(res);
        auto request = std::make_shared<FrameRequest>();
        request->kind = FrameRequest::Kind::ReadState;
        if (!AskFrame(request))
        {
            res.status = 503;
            return;
        }
        res.set_content(request->body.dump(), "application/json");
    });

    // A command's answer once it is done, waiting up to the timeout; past it,
    // 202 and an id that GET /command waits on again (editor-commands.md D2).
    // In slices, so a shutdown is noticed while a long one runs.
    auto answerWhenDone = [this](const std::shared_ptr<FrameRequest>& request, double timeoutSeconds,
                                 httplib::Response& res)
    {
        double waitedSeconds = 0.0;
        const double sliceSeconds = 0.1;
        while (!request->reply.IsDone() && waitedSeconds < timeoutSeconds && !stopping.load())
        {
            double slice = std::min(sliceSeconds, timeoutSeconds - waitedSeconds);
            request->reply.WaitFor(slice);
            waitedSeconds += slice;
        }

        if (stopping.load() && !request->reply.IsDone())
        {
            res.status = 503;
            return;
        }

        if (!request->reply.IsDone())
        {
            int id = 0;
            {
                std::lock_guard<std::mutex> lock(runningCommandsMutex);
                id = nextRunningCommandId++;
                runningCommands[id] = request;
                while (runningCommands.size() > MaximumRunningCommands)
                {
                    runningCommands.erase(runningCommands.begin());
                }
            }
            res.status = 202;
            nlohmann::json running = {{"status", "running"},
                                      {"id", id},
                                      {"name", request->name},
                                      {"hint", "GET /command?id=" + std::to_string(id) +
                                                   " waits for its answer; get_state says how it is going"}};
            res.set_content(running.dump(), "application/json");
            return;
        }

        nlohmann::json answer = {{"ok", request->reply.Succeeded()},
                                 {"message", request->reply.Message()},
                                 {"data", request->reply.Data()}};
        res.set_content(answer.dump(), "application/json");
    };

    server->Post("/command", [this, answerWhenDone](const httplib::Request& req, httplib::Response& res)
    {
        AllowAnyOrigin(res);

        auto request = std::make_shared<FrameRequest>();
        request->kind = FrameRequest::Kind::RunCommand;
        request->agentName = req.get_header_value("X-Ghost-Agent");
        double timeoutSeconds = DefaultCommandTimeoutSeconds;
        try
        {
            nlohmann::json body = nlohmann::json::parse(req.body);
            request->name = body.value("name", "");
            request->arguments = body.contains("args") ? body["args"] : nlohmann::json::object();
            timeoutSeconds = body.value("timeoutSeconds", DefaultCommandTimeoutSeconds);
        }
        catch (...)
        {
            res.status = 400;
            nlohmann::json refusal = {{"error", "bad request"},
                                      {"hint", "send {\"name\": \"<command>\", \"args\": {...}}; GET /commands lists them"}};
            res.set_content(refusal.dump(), "application/json");
            return;
        }
        if (request->name.empty())
        {
            res.status = 400;
            nlohmann::json refusal = {{"error", "no command named"},
                                      {"hint", "send {\"name\": \"<command>\", \"args\": {...}}; GET /commands lists them"}};
            res.set_content(refusal.dump(), "application/json");
            return;
        }
        timeoutSeconds = std::clamp(timeoutSeconds, 0.0, MaximumCommandTimeoutSeconds);

        // Decided now, as the request arrives, like /input's refusal: whether
        // it runs is the frame's to say, since only the registry knows which
        // commands only read.
        {
            std::lock_guard<std::mutex> lock(lockMutex);
            if (IsLeaseLive(SteadyNowNanoseconds()) && lockHolder != request->agentName)
            {
                request->otherLockHolder = lockHolder;
            }
        }

        if (!AskFrame(request))
        {
            res.status = 503;
            return;
        }

        if (!request->hasReply)
        {
            res.status = request->status;
            res.set_content(request->body.dump(), "application/json");
            return;
        }

        answerWhenDone(request, timeoutSeconds, res);
    });

    server->Get("/command", [this, answerWhenDone](const httplib::Request& req, httplib::Response& res)
    {
        AllowAnyOrigin(res);
        int id = 0;
        double timeoutSeconds = DefaultCommandTimeoutSeconds;
        try
        {
            id = std::stoi(req.get_param_value("id"));
            if (req.has_param("timeoutSeconds"))
            {
                timeoutSeconds = std::stod(req.get_param_value("timeoutSeconds"));
            }
        }
        catch (...)
        {
            res.status = 400;
            nlohmann::json refusal = {{"error", "bad request"},
                                      {"hint", "GET /command?id=<the id a 202 gave>&timeoutSeconds=60"}};
            res.set_content(refusal.dump(), "application/json");
            return;
        }
        timeoutSeconds = std::clamp(timeoutSeconds, 0.0, MaximumCommandTimeoutSeconds);

        std::shared_ptr<FrameRequest> request;
        {
            std::lock_guard<std::mutex> lock(runningCommandsMutex);
            auto found = runningCommands.find(id);
            if (found != runningCommands.end())
            {
                request = found->second;
                runningCommands.erase(found);
            }
        }
        if (request == nullptr)
        {
            res.status = 404;
            nlohmann::json refusal = {{"error", "no running command has this id"},
                                      {"id", id},
                                      {"hint", "an id is given by a 202 and read once"}};
            res.set_content(refusal.dump(), "application/json");
            return;
        }
        answerWhenDone(request, timeoutSeconds, res);
    });

    port.store(ReadConfiguredPort());
    endpointPath = (std::filesystem::path(Constants::AgentEndpointsDir()) / (std::to_string(ProcessId()) + ".json"))
                       .string();
    listenState.store(static_cast<int>(ListenState::Starting));
    serverThread = std::thread([this]()
    {
        // Loopback only: these routes carry no authentication at all, so they
        // must never be reachable from another machine. Bound before the
        // banner, so the banner is only ever printed by an application that
        // has the port. A failed bind leaves the server decommissioned, which
        // is what lets Shutdown's wait_until_ready return. Port 0 is any: the
        // system picks one, and the endpoint file says which.
        int askedPort = port.load();
        int boundPort = (askedPort == 0) ? server->bind_to_any_port("127.0.0.1")
                                         : (server->bind_to_port("127.0.0.1", askedPort) ? askedPort : -1);
        if (boundPort <= 0 && askedPort != 0)
        {
            // Another editor of the same data folder has the folder's port
            // (editor-tabs.md M1), or another application does: this one
            // takes a port the system gives, and its endpoint file says which
            // (list_targets, attach). httplib marks a server whose bind failed
            // as given up, which its stop() takes back while it is not
            // listening.
            server->stop();
            boundPort = server->bind_to_any_port("127.0.0.1");
            if (boundPort > 0)
            {
                LogService::Log("[AgentServer] 127.0.0.1:" + std::to_string(askedPort) +
                                " is taken, by another editor of this data folder or another application; this one "
                                "listens on " + std::to_string(boundPort) + " instead, as its endpoint file in " +
                                Constants::AgentEndpointsDir() + " says.");
            }
        }
        if (boundPort <= 0)
        {
            listenState.store(static_cast<int>(ListenState::Failed));
            LogService::Log("[AgentServer] Could not listen on 127.0.0.1:" + std::to_string(askedPort) +
                            " nor on any other port. This one runs without an agent server.");
            return;
        }
        port.store(boundPort);
        WriteEndpointFile();
        listenState.store(static_cast<int>(ListenState::Listening));
        LogService::Log("=================================================\n"
                        " Ghost Agent Protocol Listening on 127.0.0.1:" + std::to_string(boundPort) +
                        (token.empty() ? std::string(" \n") : std::string(" (token required) \n")) +
                        "=================================================");
        server->listen_after_bind();
    });
#endif
}

void AgentServer::Update()
{
}

int AgentServer::ReadConfiguredPort()
{
    // The environment first: whoever started this process knows best, and
    // "0" there asks for any port.
    const char* environmentPort = std::getenv("GHOST_AGENT_PORT");
    if (environmentPort != nullptr && environmentPort[0] != '\0')
    {
        char* end = nullptr;
        long asked = std::strtol(environmentPort, &end, 10);
        if (end != nullptr && *end == '\0' && (asked == 0 || (asked >= 1024 && asked <= 65535)))
        {
            return static_cast<int>(asked);
        }
    }

    std::ifstream portFile(std::filesystem::path(Constants::AgentPortFile()), std::ios::in);
    int configuredPort = 0;
    if (portFile >> configuredPort && configuredPort >= 1024 && configuredPort <= 65535)
    {
        return configuredPort;
    }

    // A player has no workspace to share a port with an editor through, and
    // must never take the editor's: the system picks one (D4).
    return (CurrentIdentity().kind == "player") ? 0 : DefaultEditorPort;
}

void AgentServer::SetEndpointDetails(const std::string& detailsJson)
{
    {
        std::lock_guard<std::mutex> lock(endpointMutex);
        endpointDetails = detailsJson;
    }
    if (isEndpointWritten.load())
    {
        WriteEndpointFile();
    }
}

void AgentServer::WriteEndpointFile()
{
    const ApplicationIdentity& identity = CurrentIdentity();
    // When it began to listen, the same however often the file is written.
    static const std::string startedAt = UtcTimestamp();
    nlohmann::json endpoint = {{"kind", identity.kind},
                               {"name", identity.name},
                               {"projectId", identity.projectId},
                               {"pid", ProcessId()},
                               {"port", port.load()},
                               {"dataDirectory", Constants::UserDataDir()},
                               {"startedAt", startedAt}};
    {
        std::lock_guard<std::mutex> lock(endpointMutex);
        nlohmann::json details = nlohmann::json::parse(endpointDetails.empty() ? "{}" : endpointDetails, nullptr, false);
        if (details.is_object())
        {
            for (const auto& [key, value] : details.items())
            {
                endpoint[key] = value;
            }
        }
    }
    if (!token.empty())
    {
        endpoint["token"] = token;
    }
    std::string error;
    if (!SaveFiles::WriteAtomically(endpointPath, endpoint.dump(2) + "\n", 0, error))
    {
        LogService::Log("[AgentServer] Could not write " + endpointPath + ": " + error +
                        ". Agents can still reach this one by its port.");
        return;
    }
    // Only this user reads it: it will carry a token (drive-exports.md M3).
    std::error_code permissionError;
    std::filesystem::permissions(endpointPath,
                                 std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, permissionError);
    isEndpointWritten.store(true);
    if (endpointPath.size() < sizeof(g_endpointPathForSignal))
    {
        std::memcpy(g_endpointPathForSignal, endpointPath.c_str(), endpointPath.size() + 1);
        g_isEndpointPathForSignalSet = 1;
    }
}

void AgentServer::Shutdown()
{
    // Release every route waiting on a frame BEFORE stopping the server. No
    // frame will answer them now, and listen() joins httplib's workers before
    // it returns, so one still blocked in a handler would hang the join of
    // serverThread below. Notified under each lock so a handler between its
    // check and its wait cannot miss it.
    stopping.store(true);
    {
        std::lock_guard<std::mutex> lock(screenshotMutex);
        screenshotCV.notify_all();
    }
    {
        std::lock_guard<std::mutex> lock(objectsMutex);
        objectsCV.notify_all();
    }
    {
        std::lock_guard<std::mutex> lock(frameRequestMutex);
        frameRequestAnswered.notify_all();
    }

#ifdef GHOST_AGENT_SERVER
    if (server != nullptr)
    {
        // Wait for listen() to be up before stopping it: stopping a server that
        // has not started yet leaves the worker blocked forever.
        server->wait_until_ready();
        server->stop();
    }

    if (serverThread.joinable())
    {
        serverThread.join();
    }

    delete server;
    server = nullptr;

    if (isEndpointWritten.exchange(false))
    {
        g_isEndpointPathForSignalSet = 0;
        std::error_code removeError;
        std::filesystem::remove(endpointPath, removeError);
    }
#endif
}

void AgentServer::ProcessEvents()
{
    // Taken whole and applied outside the lock: a command may take a while,
    // and an /input arriving meanwhile must not wait on it. What arrives now
    // is the next frame's, after these, so the order holds.
    std::vector<AgentEvent> drained;
    {
        std::lock_guard<std::mutex> lock(eventsMutex);
        drained.swap(events);
    }

    {
        // Which buttons this frame has already pressed or let go of. A second
        // change to one waits for the next frame, and everything queued after it
        // waits with it, so the order holds: the editor's GUI clicks on the
        // release of a press it has seen, and a game reads a press only from a
        // frame that had one.
        bool changedButtons[3] = {false, false, false};
        // A gamepad's second change waits for the next frame as a button's
        // does: a press and its release sent back to back are a frame each.
        bool hasChangedGamepad = false;
        for (size_t index = 0; index < drained.size(); ++index)
        {
            const AgentEvent& event = drained[index];
            if (event.isAsUser)
            {
                std::function<void(const UserInputEvent&)> handler;
                {
                    std::lock_guard<std::mutex> promptLock(promptMutex);
                    handler = userInputHandler;
                }
                if (handler)
                {
                    UserInputEvent userEvent;
                    userEvent.type = event.type;
                    userEvent.key = event.key;
                    userEvent.action = event.action;
                    userEvent.codepoint = event.codepoint;
                    userEvent.x = event.mouseX;
                    userEvent.y = event.mouseY;
                    userEvent.button = event.button;
                    userEvent.scrollY = event.scrollY;
                    handler(userEvent);
                }
                continue;
            }
            if (event.type == "mouse")
            {
                int button = (event.button == 1 || event.button == 2) ? event.button : 0;
                bool changesButton = (event.action == 1 || event.action == 2);
                if (changesButton && changedButtons[button])
                {
                    std::lock_guard<std::mutex> lock(eventsMutex);
                    events.insert(events.begin(), drained.begin() + static_cast<std::ptrdiff_t>(index),
                                  drained.end());
                    break;
                }

                remoteInputActive = true;
                if (event.hasMouseX)
                {
                    remoteMouseX = event.mouseX;
                }
                if (event.hasMouseY)
                {
                    remoteMouseY = event.mouseY;
                }
                if (changesButton)
                {
                    bool isDown = (event.action == 1);
                    if (button == 2)
                    {
                        remoteMouseRight = isDown;
                    }
                    else if (button == 1)
                    {
                        remoteMouseMiddle = isDown;
                    }
                    else
                    {
                        remoteMouseLeft = isDown;
                    }
                    changedButtons[button] = true;
                }
            }
            else if (event.type == "key")
            {
                // To the application's interface (the editor's base layer: an
                // agent never types into the chat layer, input-layers.md), and
                // into the input facade as well, recorded rather than polled: a
                // key nobody pressed on a real keyboard is what lets an agent
                // play the game it just authored.
                HandToInterface(event);
                Input::RecordKey(event.key, event.action);
            }
            else if (event.type == "char")
            {
                HandToInterface(event);
            }
            else if (event.type == "scroll")
            {
                HandToInterface(event);
                std::lock_guard<std::mutex> lock(eventsMutex);
                pendingScrollDelta += event.scrollY;
            }
            else if (event.type == "look")
            {
                // Summed like the wheel, and handed to the game as mouse look by
                // whoever hosts it (TakeLookDelta).
                std::lock_guard<std::mutex> lock(eventsMutex);
                pendingLookDeltaX += event.lookX;
                pendingLookDeltaY += event.lookY;
            }
            else if (event.type == "gamepad")
            {
                if (hasChangedGamepad)
                {
                    std::lock_guard<std::mutex> lock(eventsMutex);
                    events.insert(events.begin(), drained.begin() + static_cast<std::ptrdiff_t>(index),
                                  drained.end());
                    break;
                }
                hasChangedGamepad = true;
                if (event.isPadReleased)
                {
                    agentGamepad = GamepadState();
                }
                // Held as given until given again: a pad an agent holds is
                // connected for as long as the lock is its (PublishGamepad).
                agentGamepad.isConnected = true;
                for (const std::pair<int, bool>& button : event.padButtons)
                {
                    agentGamepad.buttons[button.first] = button.second;
                }
                for (const std::pair<int, float>& axis : event.padAxes)
                {
                    agentGamepad.axes[axis.first] = axis.second;
                }
            }
            else if (event.type == "exec")
            {
                std::function<void(const std::string&)> handler;
                {
                    std::lock_guard<std::mutex> promptLock(promptMutex);
                    handler = promptHandler;
                }
                if (handler)
                {
                    handler(event.text);
                }
            }
            else if (event.type == "frame" && event.request != nullptr)
            {
                AnswerFrameRequest(*event.request);
            }
        }
    }

    // Outside the events lock: reading the world has nothing to do with the
    // queue, and a slow read must not hold up the next /input.
    ServePendingObjects();
}

void AgentServer::ServePendingObjects()
{
#ifdef GHOST_AGENT_SERVER
    {
        std::lock_guard<std::mutex> lock(objectsMutex);
        if (!objectsRequested)
        {
            return;
        }
    }

    nlohmann::json reply = DescribeGameObjects(*Contexts::Get<GameHost>());

    {
        std::lock_guard<std::mutex> lock(objectsMutex);
        objectsJson = reply.dump();
        objectsRequested = false;
        objectsCV.notify_all();
    }
#endif
}

double AgentServer::TakeScrollDelta()
{
    std::lock_guard<std::mutex> lock(eventsMutex);
    double delta = pendingScrollDelta;
    pendingScrollDelta = 0.0;
    return delta;
}

void AgentServer::PublishGamepad(const GamepadState& device)
{
    // The pad in the user's hands is refused while an agent drives, as the
    // user's keys and pointer are: published at rest, still connected.
    GamepadState merged = device;
    if (IsDriving())
    {
        merged = GamepadState();
        merged.isConnected = device.isConnected;
    }
    if (!IsLocked())
    {
        agentGamepad = GamepadState();
    }
    else if (agentGamepad.isConnected)
    {
        merged.isConnected = true;
        for (int button = 0; button < static_cast<int>(GamepadButton::Count); ++button)
        {
            merged.buttons[button] = merged.buttons[button] || agentGamepad.buttons[button];
        }
        for (int axis = 0; axis < static_cast<int>(GamepadAxis::Count); ++axis)
        {
            if (agentGamepad.axes[axis] != 0.0f)
            {
                merged.axes[axis] = agentGamepad.axes[axis];
            }
        }
    }
    Input::PublishGamepadState(merged);
}

void AgentServer::TakeLookDelta(double& outLookDeltaX, double& outLookDeltaY)
{
    std::lock_guard<std::mutex> lock(eventsMutex);
    outLookDeltaX = pendingLookDeltaX;
    outLookDeltaY = pendingLookDeltaY;
    pendingLookDeltaX = 0.0;
    pendingLookDeltaY = 0.0;
}

double AgentServer::SecondsSinceLastRequest() const
{
    long long lastRequest = lastRequestNanoseconds.load();
    if (lastRequest == 0)
    {
        return std::numeric_limits<double>::infinity();
    }
    return static_cast<double>(SteadyNowNanoseconds() - lastRequest) / 1.0e9;
}

std::vector<AgentServer::AgentPresence> AgentServer::RecentAgents(double withinSeconds) const
{
    long long now = SteadyNowNanoseconds();
    std::vector<AgentPresence> recent;
    std::lock_guard<std::mutex> lock(presenceMutex);
    for (const auto& [name, record] : presence)
    {
        double secondsAgo = static_cast<double>(now - record.lastRequestNanoseconds) / 1.0e9;
        if (secondsAgo <= withinSeconds)
        {
            recent.push_back({name, record.client, record.chat, secondsAgo});
        }
    }
    return recent;
}

AgentServer::AgentPresence AgentServer::ActiveAgent() const
{
    // Read apart, never one lock inside the other. The user, holding it, is
    // no agent: the one using the app is then the latest agent still around.
    std::string holder = LockHolder();
    if (holder == UserHolder)
    {
        holder.clear();
    }
    long long now = SteadyNowNanoseconds();
    std::lock_guard<std::mutex> lock(presenceMutex);
    AgentPresence active;
    if (!holder.empty())
    {
        active.name = holder;
        auto held = presence.find(holder);
        if (held != presence.end())
        {
            active.client = held->second.client;
            active.chat = held->second.chat;
            active.secondsSinceLastRequest = static_cast<double>(now - held->second.lastRequestNanoseconds) / 1.0e9;
        }
        return active;
    }

    const std::string* latestName = nullptr;
    const PresenceRecord* latest = nullptr;
    for (const auto& [name, record] : presence)
    {
        if (record.lastActiveNanoseconds > 0 &&
            (latest == nullptr || record.lastActiveNanoseconds > latest->lastActiveNanoseconds))
        {
            latestName = &name;
            latest = &record;
        }
    }
    if (latest == nullptr)
    {
        return active;
    }
    double secondsSinceActive = static_cast<double>(now - latest->lastActiveNanoseconds) / 1.0e9;
    double secondsSinceHeard = static_cast<double>(now - latest->lastRequestNanoseconds) / 1.0e9;
    bool isStillAround = (secondsSinceActive <= LockLeaseSeconds || secondsSinceHeard <= McpPresenceSeconds);
    if (isStillAround)
    {
        active.name = *latestName;
        active.client = latest->client;
        active.chat = latest->chat;
        active.secondsSinceLastRequest = secondsSinceHeard;
    }
    return active;
}

std::vector<AgentServer::AgentPresence> AgentServer::ConnectedMcpClients() const
{
    std::vector<AgentPresence> connected;
    for (const AgentPresence& agent : RecentAgents(McpPresenceSeconds))
    {
        // A ghost-mcp.py from before X-Ghost-Client says nothing of itself,
        // but names itself "mcp-<pid>" and asks just as often.
        bool saysMcp = (agent.client.rfind("mcp", 0) == 0);
        bool isNamedMcp = agent.client.empty() && agent.name.rfind("mcp-", 0) == 0;
        if (saysMcp || isNamedMcp)
        {
            connected.push_back(agent);
        }
    }
    return connected;
}

bool AgentServer::IsLeaseLive(long long now) const
{
    if (lockHolder.empty())
    {
        return false;
    }
    long long lease = (lockHolder == UserHolder) ? UserHoldNanoseconds() : LockLeaseNanoseconds();
    return (now - lockHolderLastRequestNanoseconds) < lease;
}

void AgentServer::LogLapse() const
{
    if (lockHolder == UserHolder)
    {
        LogService::Log("[AgentServer] The user's hold lapsed: no input of the user's for " +
                        std::to_string(static_cast<int>(UserHoldSeconds)) + " s");
        return;
    }
    LogService::Log("[AgentServer] Lock lapsed: " + lockHolder + " sent nothing for " +
                    std::to_string(static_cast<int>(LockLeaseSeconds)) + " s");
}

bool AgentServer::IsLocked() const
{
    std::lock_guard<std::mutex> lock(lockMutex);
    return IsLeaseLive(SteadyNowNanoseconds()) && lockHolder != UserHolder;
}

std::string AgentServer::LockHolder() const
{
    std::lock_guard<std::mutex> lock(lockMutex);
    return IsLeaseLive(SteadyNowNanoseconds()) ? lockHolder : std::string();
}

bool AgentServer::IsUserHolding() const
{
    std::lock_guard<std::mutex> lock(lockMutex);
    return IsLeaseLive(SteadyNowNanoseconds()) && lockHolder == UserHolder;
}

bool AgentServer::IsDriving() const
{
    if (IsUserHolding())
    {
        return false;
    }
    if (IsLocked())
    {
        return true;
    }
    long long lastDriving = lastDrivingNanoseconds.load();
    return lastDriving != 0 &&
           static_cast<double>(SteadyNowNanoseconds() - lastDriving) / 1.0e9 < DrivingSeconds;
}

void AgentServer::TakeOver()
{
    std::lock_guard<std::mutex> lock(lockMutex);
    long long now = SteadyNowNanoseconds();
    std::string from = IsLeaseLive(now) ? lockHolder : std::string();
    if (from == UserHolder)
    {
        lockHolderLastRequestNanoseconds = now;
        return;
    }
    lockHolder = UserHolder;
    lockHolderLastRequestNanoseconds = now;
    LogService::Log("[AgentServer] The user took over with a double Escape" +
                    (from.empty() ? std::string(" from an agent driving by commands") : " from " + from) +
                    "; agents may only read for " + std::to_string(static_cast<int>(UserHoldSeconds)) +
                    " s after the user's last input");
}

void AgentServer::KeepUserHold()
{
    std::lock_guard<std::mutex> lock(lockMutex);
    long long now = SteadyNowNanoseconds();
    if (IsLeaseLive(now) && lockHolder == UserHolder)
    {
        lockHolderLastRequestNanoseconds = now;
    }
}

bool AgentServer::DoubleEscape::IsDoublePress(int key, int action)
{
    // A press, not a repeat: an Escape held down is one press.
    if (key != EscapeKey || action != 1)
    {
        return false;
    }
    long long now = SteadyNowNanoseconds();
    long long window = static_cast<long long>(DoubleEscapeSeconds * 1.0e9);
    if (lastEscapeNanoseconds != 0 && now - lastEscapeNanoseconds <= window)
    {
        lastEscapeNanoseconds = 0;
        return true;
    }
    lastEscapeNanoseconds = now;
    return false;
}

void AgentServer::SetUserInputHandler(std::function<void(const UserInputEvent&)> handler)
{
    std::lock_guard<std::mutex> lock(promptMutex);
    userInputHandler = std::move(handler);
}

void AgentServer::SetInterfaceInputHandler(std::function<void(const InterfaceInputEvent&)> handler)
{
    interfaceInputHandler = std::move(handler);
}

void AgentServer::HandToInterface(const AgentEvent& event)
{
    if (!interfaceInputHandler)
    {
        return;
    }
    InterfaceInputEvent interfaceEvent;
    interfaceEvent.type = event.type;
    interfaceEvent.key = event.key;
    interfaceEvent.action = event.action;
    interfaceEvent.codepoint = event.codepoint;
    interfaceEvent.scrollX = event.scrollX;
    interfaceEvent.scrollY = event.scrollY;
    interfaceInputHandler(interfaceEvent);
}

void AgentServer::SetPromptHandler(std::function<void(const std::string&)> handler)
{
    std::lock_guard<std::mutex> lock(promptMutex);
    promptHandler = std::move(handler);
}

bool AgentServer::ParseInputEvent(const std::string& body, AgentEvent& outEvent)
{
    nlohmann::json inputData = nlohmann::json::parse(body, nullptr, false);
    if (!inputData.is_object())
    {
        return false;
    }

    std::string type = inputData.value("type", "");
    outEvent.type = type;
    if (type == "mouse")
    {
        // Queued, not written into the pointer here: applied by the frame in
        // order with the keys, a press and its release in frames of their own
        // (ProcessEvents).
        outEvent.hasMouseX = inputData.contains("x");
        outEvent.hasMouseY = inputData.contains("y");
        outEvent.mouseX = inputData.value("x", 0.0);
        outEvent.mouseY = inputData.value("y", 0.0);
        outEvent.action = inputData.value("action", 0); // 0 = Move, 1 = Down, 2 = Up
        outEvent.button = inputData.value("button", 0); // 0 = Left, 1 = Middle, 2 = Right
    }
    else if (type == "key")
    {
        outEvent.key = inputData.value("key", 0);
        outEvent.action = inputData.value("action", 1);
    }
    else if (type == "char")
    {
        std::string character = inputData.value("char", "");
        if (!character.empty())
        {
            // The first character, not its first byte: "ş" is two.
            outEvent.codepoint = static_cast<unsigned int>(GhostText::TextLayout::DecodeUtf8(character).front());
        }
    }
    else if (type == "scroll")
    {
        outEvent.scrollX = inputData.value("xoffset", 0.0);
        outEvent.scrollY = inputData.value("yoffset", 0.0);
    }
    else if (type == "look")
    {
        outEvent.lookX = inputData.value("dx", 0.0);
        outEvent.lookY = inputData.value("dy", 0.0);
    }
    else if (type == "gamepad")
    {
        // By the names Input gives them; a name it has none for is refused
        // whole, so that a misspelt button is not a press that never comes.
        outEvent.isPadReleased = inputData.value("release", false);
        if (inputData.contains("buttons"))
        {
            if (!inputData["buttons"].is_object())
            {
                return false;
            }
            for (auto entry = inputData["buttons"].begin(); entry != inputData["buttons"].end(); ++entry)
            {
                int found = -1;
                for (int button = 0; button < static_cast<int>(GamepadButton::Count); ++button)
                {
                    if (entry.key() == Input::GamepadButtonName(static_cast<GamepadButton>(button)))
                    {
                        found = button;
                    }
                }
                if (found < 0 || !entry.value().is_boolean())
                {
                    return false;
                }
                outEvent.padButtons.emplace_back(found, entry.value().get<bool>());
            }
        }
        if (inputData.contains("axes"))
        {
            if (!inputData["axes"].is_object())
            {
                return false;
            }
            for (auto entry = inputData["axes"].begin(); entry != inputData["axes"].end(); ++entry)
            {
                int found = -1;
                for (int axis = 0; axis < static_cast<int>(GamepadAxis::Count); ++axis)
                {
                    if (entry.key() == Input::GamepadAxisName(static_cast<GamepadAxis>(axis)))
                    {
                        found = axis;
                    }
                }
                if (found < 0 || !entry.value().is_number())
                {
                    return false;
                }
                // A stick from -1 to 1, a trigger from 0 to 1.
                bool isTrigger = found >= static_cast<int>(GamepadAxis::LeftTrigger);
                float value = entry.value().get<float>();
                outEvent.padAxes.emplace_back(found, std::clamp(value, isTrigger ? 0.0f : -1.0f, 1.0f));
            }
        }
    }
    return true;
}

bool AgentServer::InjectInput(const std::string& driver, const std::string& eventJson, std::string& outHolder)
{
    AgentEvent event;
    if (!ParseInputEvent(eventJson, event))
    {
        return false;
    }

    long long now = SteadyNowNanoseconds();
    {
        // What the pre-routing handler decides for an /input, for a driver
        // with no request to decide it on.
        std::lock_guard<std::mutex> lock(lockMutex);
        if (IsLeaseLive(now) && lockHolder != driver)
        {
            outHolder = lockHolder;
            return false;
        }
        if (lockHolder != driver)
        {
            LogService::Log("[AgentServer] Lock taken by " + driver);
        }
        lockHolder = driver;
        lockHolderLastRequestNanoseconds = now;
    }
    lastRequestNanoseconds.store(now);
    lastDrivingNanoseconds.store(now);
    {
        std::lock_guard<std::mutex> presenceLock(presenceMutex);
        PresenceRecord& record = presence[driver];
        record.client = "in-app";
        record.lastRequestNanoseconds = now;
    }

    std::lock_guard<std::mutex> lock(eventsMutex);
    events.push_back(event);
    return true;
}

void AgentServer::ReleaseLock(const std::string& driver)
{
    std::lock_guard<std::mutex> lock(lockMutex);
    if (lockHolder == driver)
    {
        if (IsLeaseLive(SteadyNowNanoseconds()))
        {
            LogService::Log("[AgentServer] Lock released by " + driver);
        }
        lockHolder.clear();
    }
}

void AgentServer::RequestWindowImage(int maxWidth)
{
    windowImageMaxWidth = std::max(1, maxWidth);
    isWindowImageReady = false;
}

bool AgentServer::TakeWindowImage(std::vector<unsigned char>& outPng, int& outWidth, int& outHeight)
{
    if (!isWindowImageReady)
    {
        return false;
    }
    outPng = std::move(windowImagePng);
    outWidth = windowImageWidth;
    outHeight = windowImageHeight;
    windowImagePng.clear();
    isWindowImageReady = false;
    return true;
}

bool AgentServer::AskFrame(const std::shared_ptr<FrameRequest>& request)
{
    {
        std::lock_guard<std::mutex> lock(eventsMutex);
        AgentEvent event;
        event.type = "frame";
        event.request = request;
        events.push_back(event);
    }

    std::unique_lock<std::mutex> waitLock(frameRequestMutex);
    frameRequestAnswered.wait(waitLock, [this, &request]()
    {
        return request->isAnswered || stopping.load();
    });
    return request->isAnswered;
}

void AgentServer::AnswerFrameRequest(FrameRequest& request)
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();

    int status = 200;
    nlohmann::json body;
    bool hasReply = false;
    CommandReply reply;

    if (request.kind == FrameRequest::Kind::ListCommands)
    {
        body = {{"commands", registry->Describe()}};
    }
    else if (request.kind == FrameRequest::Kind::ReadState)
    {
        body = registry->ReadState();
    }
    else
    {
        const CommandSpec* spec = registry->Find(request.name);
        if (spec == nullptr)
        {
            status = 404;
            body = {{"error", "no such command"},
                    {"name", request.name},
                    {"didYouMean", registry->NearestNames(request.name)},
                    {"hint", "GET /commands lists them"}};
        }
        else if (!request.otherLockHolder.empty() && !spec->readsOnly)
        {
            status = 423;
            body = {{"error", "locked"},
                    {"holder", request.otherLockHolder},
                    {"hint", LockedHint(request.otherLockHolder) + "; commands that only read still run"}};
        }
        else
        {
            if (!spec->readsOnly)
            {
                lastDrivingNanoseconds.store(SteadyNowNanoseconds());
            }
            nlohmann::json schema = spec->inputSchema;
            CommandRegistry::Run run = registry->Execute(request.name, request.arguments, "agent " + request.agentName);
            if (run.outcome == CommandRegistry::Run::Outcome::BadArguments)
            {
                status = 400;
                body = {{"error", "bad arguments"}, {"problem", run.problem}, {"inputSchema", schema}};
            }
            else
            {
                hasReply = true;
                reply = run.reply;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(frameRequestMutex);
        request.status = status;
        request.body = body;
        request.hasReply = hasReply;
        request.reply = reply;
        request.isAnswered = true;
    }
    frameRequestAnswered.notify_all();
}

void AgentServer::ServePendingScreenshot(bool afterOverlay)
{
    if (!afterOverlay && windowImageMaxWidth > 0)
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        int width = 0;
        int height = 0;
        if (windowService->HasWindow())
        {
            windowService->GetFramebufferSize(&width, &height);
        }
        if (width > 0 && height > 0)
        {
            std::vector<unsigned char> pixels(static_cast<size_t>(width) * height * 3);
            windowService->GetBridge()->ReadPixels(width, height, pixels.data());
            EncodeShrunkPng(pixels, width, height, windowImageMaxWidth, windowImagePng, windowImageWidth,
                            windowImageHeight);
        }
        isWindowImageReady = true;
        windowImageMaxWidth = 0;
    }

    if (!afterOverlay && viewScreenshotRequested.load())
    {
        CaptureViewScreenshot();
        viewScreenshotRequested.store(false);
        screenshotCV.notify_all();
    }

    if (!afterOverlay && frameRequested.load())
    {
        CaptureFrame();
        frameRequested.store(false);
        screenshotCV.notify_all();
    }

    // A recording of the window takes its frame where a screenshot does,
    // before the overlay or after it as it asked (screen-recording.md). Then,
    // over the overlay, the frame round what is recorded (M5): after every
    // frame a recording takes, so no video has it, and before the overlay
    // screenshot, which is the window as the user sees it.
    ScreenRecorder* recorder = Contexts::Get<ScreenRecorder>();
    recorder->AfterWindowDrawn(afterOverlay);
    if (afterOverlay)
    {
        recorder->DrawIndicator();
    }

    std::atomic<bool>& requested = afterOverlay ? overlayScreenshotRequested : screenshotRequested;
    if (!requested.load())
    {
        return;
    }

    CaptureScreenshot(afterOverlay ? overlayScreenshotBuffer : screenshotBuffer);

    requested.store(false);
    screenshotCV.notify_all();
}

void AgentServer::CaptureScreenshot(std::vector<unsigned char>& outBuffer)
{
    WindowService* windowService = Contexts::Get<WindowService>();
    if (!windowService->HasWindow())
    {
        return;
    }

    int width = 0;
    int height = 0;
    windowService->GetFramebufferSize(&width, &height);
    if (width <= 0 || height <= 0)
    {
        return;
    }

    std::vector<unsigned char> pixels(static_cast<size_t>(width) * height * 3);
    windowService->GetBridge()->ReadPixels(width, height, pixels.data());

    stbi_flip_vertically_on_write(1);

    std::vector<unsigned char> pngData;
    stbi_write_png_to_func(
        [](void* context, void* data, int size)
        {
            auto* buffer = static_cast<std::vector<unsigned char>*>(context);
            auto* bytes = static_cast<unsigned char*>(data);
            buffer->insert(buffer->end(), bytes, bytes + size);
        },
        &pngData, width, height, 3, pixels.data(), width * 3);

    std::lock_guard<std::mutex> lock(screenshotMutex);
    outBuffer = std::move(pngData);
}

#ifdef GHOST_AGENT_SERVER
void AgentServer::AnswerViewScreenshot(const std::string& wantedView, httplib::Response& res)
{
    AllowAnyOrigin(res);
    if (wantedView != "game" && wantedView != "scene")
    {
        res.status = 400;
        nlohmann::json refusal = {{"error", "view is \"game\" or \"scene\", not \"" + wantedView + "\""}};
        res.set_content(refusal.dump(), "application/json");
        return;
    }

    {
        std::lock_guard<std::mutex> lock(screenshotMutex);
        viewScreenshotRequested.store(true);
    }
    std::unique_lock<std::mutex> waitLock(screenshotMutex);
    screenshotCV.wait(waitLock, [this]()
    {
        return !viewScreenshotRequested.load() || stopping.load();
    });
    if (viewScreenshotRequested.load())
    {
        res.status = 503;
        return;
    }

    if (viewScreenshotView.empty() || viewScreenshotBuffer.empty())
    {
        res.status = 404;
        nlohmann::json refusal = {{"error", "No game has been drawn: open a project first."}};
        res.set_content(refusal.dump(), "application/json");
        return;
    }
    res.set_header("X-Ghost-View", viewScreenshotView);
    if (viewScreenshotView != wantedView)
    {
        // A read never changes what the user is looking at.
        res.status = 409;
        nlohmann::json refusal = {
            {"error", "The " + viewScreenshotView + " view is on show, not the " + wantedView + " view."},
            {"view", viewScreenshotView},
            {"hint", "run set_view {\"view\": \"" + wantedView + "\"} first"}
        };
        res.set_content(refusal.dump(), "application/json");
        return;
    }
    res.set_content(reinterpret_cast<const char*>(viewScreenshotBuffer.data()), viewScreenshotBuffer.size(),
                    "image/png");
}
#endif

#ifdef GHOST_AGENT_SERVER
void AgentServer::AnswerFrame(const httplib::Request& req, httplib::Response& res)
{
    AllowAnyOrigin(res);
    std::string wantedView = req.has_param("view") ? req.get_param_value("view") : "scene";
    int maxWidth = 960;
    int quality = 80;
    try
    {
        if (req.has_param("width"))
        {
            maxWidth = std::stoi(req.get_param_value("width"));
        }
        if (req.has_param("quality"))
        {
            quality = std::stoi(req.get_param_value("quality"));
        }
    }
    catch (const std::exception&)
    {
        maxWidth = -1;
    }
    if ((wantedView != "game" && wantedView != "scene") || maxWidth < 64 || maxWidth > 4096 || quality < 10 ||
        quality > 100)
    {
        res.status = 400;
        nlohmann::json refusal = {{"error", "view is game or scene, width 64 to 4096, quality 10 to 100"}};
        res.set_content(refusal.dump(), "application/json");
        return;
    }

    // One frame at a time: the pixels are one buffer.
    std::lock_guard<std::mutex> oneAtATime(frameMutex);
    {
        std::lock_guard<std::mutex> lock(screenshotMutex);
        frameRequested.store(true);
    }
    std::vector<unsigned char> rgb;
    int width = 0;
    int height = 0;
    std::string view;
    {
        std::unique_lock<std::mutex> waitLock(screenshotMutex);
        screenshotCV.wait(waitLock, [this]()
        {
            return !frameRequested.load() || stopping.load();
        });
        if (frameRequested.load())
        {
            res.status = 503;
            return;
        }
        rgb.swap(frameRgb);
        width = frameWidth;
        height = frameHeight;
        view = frameView;
    }

    if (view.empty() || rgb.empty())
    {
        res.status = 404;
        nlohmann::json refusal = {{"error", "No game has been drawn: open a project first."}};
        res.set_content(refusal.dump(), "application/json");
        return;
    }
    res.set_header("X-Ghost-View", view);
    if (view != wantedView)
    {
        res.status = 409;
        nlohmann::json refusal = {{"error", "The " + view + " view is on show, not the " + wantedView + " view."},
                                  {"view", view},
                                  {"hint", "run set_view {\"view\": \"" + wantedView + "\"} first"}};
        res.set_content(refusal.dump(), "application/json");
        return;
    }
    std::vector<unsigned char> jpeg;
    int outWidth = 0;
    int outHeight = 0;
    if (!EncodeShrunkJpeg(rgb, width, height, maxWidth, quality, jpeg, outWidth, outHeight))
    {
        res.status = 500;
        return;
    }
    res.set_header("X-Ghost-Frame-Size", std::to_string(outWidth) + "x" + std::to_string(outHeight));
    res.set_header("Cache-Control", "no-store");
    res.set_content(reinterpret_cast<const char*>(jpeg.data()), jpeg.size(), "image/jpeg");
}
#endif

void AgentServer::CaptureFrame()
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    std::vector<unsigned char> rgb;
    std::string view;
    int width = 0;
    int height = 0;
    if (gameHost->ActiveGame() != nullptr && gameHost->ReadGameRgb(rgb, width, height))
    {
        view = GameViewName(gameHost->ActiveView());
    }
    std::lock_guard<std::mutex> lock(screenshotMutex);
    frameRgb = std::move(rgb);
    frameWidth = width;
    frameHeight = height;
    frameView = view;
}

void AgentServer::CaptureViewScreenshot()
{
    GameHost* gameHost = Contexts::Get<GameHost>();
    std::vector<unsigned char> pngData;
    std::string view;
    int width = 0;
    int height = 0;
    // Wider than any target, so it is never shrunk; not INT_MAX, which the
    // shrink's rounding up would overflow.
    const int unshrunkWidth = 1 << 16;
    // The target outlives the game it drew (Home keeps its last picture), so
    // the game is asked for first.
    if (gameHost->ActiveGame() != nullptr && gameHost->CaptureGameImage(unshrunkWidth, pngData, width, height))
    {
        view = GameViewName(gameHost->ActiveView());
    }

    std::lock_guard<std::mutex> lock(screenshotMutex);
    viewScreenshotBuffer = std::move(pngData);
    viewScreenshotView = view;
}
