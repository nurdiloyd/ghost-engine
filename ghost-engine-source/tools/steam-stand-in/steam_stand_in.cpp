// A stand-in for Steam's library, steam_api64.dll, to try a game's rooms of
// friends (src/Player/SteamRooms.cpp) with two players on one machine and no
// Steam: the functions the player asks for, answered the way Steam answers
// them, by files in a folder the players share and a socket between them. It
// is for trying and is never shipped.
//
// Build it (build.py), put it in the place of steam_api64.dll beside a copy of
// an exported development player, and start two of them, each with a data
// folder of its own (GHOST_GAME_DATA) and:
//
//     GHOST_STAND_IN_FOLDER  a folder both share, empty at first
//     GHOST_STAND_IN_USER    who it is: "1:Ada" for one, "2:Bora" for another
//     GHOST_STAND_IN_ACCEPTS 1 where a friend's invitation is said yes to
//     GHOST_STAND_IN_RATE    bytes a second a connection carries at most
//     GHOST_STAND_IN_LOSS    how many in a hundred of the messages sent with no
//                            promise that they arrive do not (0)
//     GHOST_STAND_IN_ANSWERS milliseconds an answer to a call takes (30)
//     GHOST_STAND_IN_NO_FRIENDS 1 where nobody at the door is a friend
//     GHOST_STAND_IN_LANGUAGE the language chosen for the game, in Steam's
//                            names ("koreana"); English when it is not set
//     GHOST_STAND_IN_LAUNCH  what Steam says the game was started with
//
// Asking friends in asks every other user of the folder. A lobby's files
// deleted while it is open are Steam losing its host. Where the SDK's comments
// leave no doubt it is as hard as they say: a listen socket closed takes the
// connections it accepted with it and tells nobody.
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "SteamShapes.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#define STAND_IN extern "C" __declspec(dllexport)

namespace
{
    using namespace SteamShapes;
    namespace files = std::filesystem;
    using Clock = std::chrono::steady_clock;

    constexpr uint64_t kFirstUser = 76561197960265728ull;
    constexpr uint32_t kLoose = 0x80000000u;

    struct Said
    {
        int32_t callback;
        std::vector<unsigned char> bytes;
    };
    struct Answer
    {
        int32_t callback;
        std::vector<unsigned char> bytes;
    };
    struct Connection
    {
        SOCKET socket = INVALID_SOCKET;
        uint64_t other = 0;
        uint32_t listenSocket = 0;
        int32_t state = 0;
        bool hasGreeted = false;
        // Closed here and still flushing what waits.
        bool isLingering = false;
        std::string incoming;
        std::string outgoing;
        int rate = 256 * 1024;
        double allowance = 0.0;
        Clock::time_point allowedAt = Clock::now();
    };

    files::path g_folder;
    uint64_t g_user = 0;
    std::string g_name;
    std::deque<Said> g_said;
    std::vector<unsigned char> g_lastSaid;
    std::map<uint64_t, Answer> g_answers;
    // Answers on their way, each said once its time has come.
    std::deque<std::pair<Clock::time_point, Said>> g_coming;
    uint64_t g_lastCall = 100;
    std::map<uint32_t, Connection> g_connections;
    uint32_t g_lastConnection = 1000;
    SOCKET g_listening = INVALID_SOCKET;
    uint32_t g_listenSocket = 0;
    int g_sendBuffer = 512 * 1024;
    int g_rate = 256 * 1024;
    std::string g_text;
    int g_interface = 0;

    // As UTF-8, which is how Steam gives a name.
    std::string Setting(const char* name, const char* otherwise)
    {
        const std::wstring wideName(name, name + std::strlen(name));
        wchar_t value[512] = {};
        char text[2048] = {};
        const DWORD length = GetEnvironmentVariableW(wideName.c_str(), value, 512);
        const int size = (length > 0 && length < 512)
                             ? WideCharToMultiByte(CP_UTF8, 0, value, int(length), text, int(sizeof(text)) - 1, nullptr, nullptr)
                             : 0;
        return (size > 0) ? std::string(text, size_t(size)) : std::string(otherwise);
    }
    std::string ReadText(const files::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        return text.str();
    }
    void WriteText(const files::path& path, const std::string& text)
    {
        std::ofstream(path, std::ios::binary) << text;
    }
    files::path LobbyFile(uint64_t lobby, const std::string& what)
    {
        return g_folder / ("lobby-" + std::to_string(lobby) + "-" + what);
    }
    std::vector<uint64_t> Members(uint64_t lobby)
    {
        std::vector<uint64_t> members;
        const std::string start = "lobby-" + std::to_string(lobby) + "-member-";
        std::error_code error;
        for (const files::directory_entry& entry : files::directory_iterator(g_folder, error))
        {
            const std::string name = entry.path().filename().string();
            if (name.rfind(start, 0) == 0)
            {
                members.push_back(std::strtoull(name.c_str() + start.size(), nullptr, 10));
            }
        }
        return members;
    }

    template <typename Type>
    std::vector<unsigned char> BytesOf(const Type& value)
    {
        const unsigned char* first = reinterpret_cast<const unsigned char*>(&value);
        return std::vector<unsigned char>(first, first + sizeof(Type));
    }
    template <typename Type>
    uint64_t AnswerWith(const Type& value)
    {
        const uint64_t call = ++g_lastCall;
        g_answers[call] = {Type::Id, BytesOf(value)};
        CallCompleted completed = {};
        completed.call = call;
        completed.callback = Type::Id;
        completed.parameterSize = sizeof(Type);
        const int delay = std::atoi(Setting("GHOST_STAND_IN_ANSWERS", "30").c_str());
        g_coming.push_back({Clock::now() + std::chrono::milliseconds(delay), {CallCompleted::Id, BytesOf(completed)}});
        return call;
    }
    void SayState(uint32_t handle, int32_t state, int32_t reason)
    {
        Connection& connection = g_connections[handle];
        ConnectionStatusChanged changed = {};
        changed.connection = handle;
        changed.info.remote.type = Identity::SteamIdType;
        changed.info.remote.size = 8;
        changed.info.remote.steamId = connection.other;
        changed.info.listenSocket = connection.listenSocket;
        changed.info.state = state;
        changed.info.endReason = reason;
        changed.oldState = connection.state;
        connection.state = state;
        g_said.push_back({ConnectionStatusChanged::Id, BytesOf(changed)});
    }
    void Unblock(SOCKET socket)
    {
        u_long on = 1;
        ioctlsocket(socket, FIONBIO, &on);
        int now = 1;
        setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&now), sizeof(now));
    }

    void Drain(Connection& connection, bool isAll)
    {
        const Clock::time_point now = Clock::now();
        const double seconds = std::chrono::duration<double>(now - connection.allowedAt).count();
        connection.allowedAt = now;
        const double rate = std::min(double(connection.rate), std::atof(Setting("GHOST_STAND_IN_RATE", "1e12").c_str()));
        connection.allowance = std::min(connection.allowance + rate * seconds, rate * 0.25);
        while (!connection.outgoing.empty() && (isAll || connection.allowance >= 1.0) &&
               connection.state != StateConnecting)
        {
            const size_t most = isAll ? connection.outgoing.size()
                                      : std::min(connection.outgoing.size(), size_t(connection.allowance));
            const int sent = send(connection.socket, connection.outgoing.data(), int(std::min(most, size_t(1) << 20)), 0);
            if (sent <= 0)
            {
                if (!isAll)
                {
                    return;
                }
                Sleep(1);
                if (WSAGetLastError() != WSAEWOULDBLOCK)
                {
                    return;
                }
                continue;
            }
            connection.outgoing.erase(0, size_t(sent));
            connection.allowance -= sent;
        }
    }

    // What came for a connection, and whether its other end still is there.
    void Take(uint32_t handle)
    {
        Connection& connection = g_connections[handle];
        char buffer[65536];
        for (;;)
        {
            const int taken = recv(connection.socket, buffer, sizeof(buffer), 0);
            if (taken > 0)
            {
                connection.incoming.append(buffer, size_t(taken));
                continue;
            }
            const bool isWaiting = taken < 0 && WSAGetLastError() == WSAEWOULDBLOCK;
            if (!isWaiting && connection.state != StateClosedByPeer && connection.state != StateProblemHere)
            {
                SayState(handle, (taken == 0) ? StateClosedByPeer : StateProblemHere, (taken == 0) ? EndedByTheGame : 5003);
            }
            break;
        }
        // The guest says who it is; the host answers a letter once it takes it.
        if (!connection.hasGreeted && connection.listenSocket != 0 && connection.incoming.size() >= 8)
        {
            std::memcpy(&connection.other, connection.incoming.data(), 8);
            connection.incoming.erase(0, 8);
            connection.hasGreeted = true;
            SayState(handle, StateConnecting, 0);
        }
        else if (!connection.hasGreeted && connection.listenSocket == 0 && !connection.incoming.empty())
        {
            connection.incoming.erase(0, 1);
            connection.hasGreeted = true;
            SayState(handle, StateFindingRoute, 0);
            SayState(handle, StateConnected, 0);
        }
    }

    void Step()
    {
        while (!g_coming.empty() && Clock::now() >= g_coming.front().first)
        {
            g_said.push_back(g_coming.front().second);
            g_coming.pop_front();
        }
        while (g_listening != INVALID_SOCKET)
        {
            const SOCKET accepted = accept(g_listening, nullptr, nullptr);
            if (accepted == INVALID_SOCKET)
            {
                break;
            }
            Unblock(accepted);
            Connection connection;
            connection.socket = accepted;
            connection.listenSocket = g_listenSocket;
            connection.rate = g_rate;
            g_connections[++g_lastConnection] = connection;
        }
        std::vector<uint32_t> handles;
        for (const auto& each : g_connections)
        {
            handles.push_back(each.first);
        }
        for (uint32_t handle : handles)
        {
            Connection& connection = g_connections[handle];
            if (!connection.isLingering)
            {
                Take(handle);
            }
            Drain(connection, false);
            if (connection.isLingering && connection.outgoing.empty())
            {
                shutdown(connection.socket, SD_SEND);
                closesocket(connection.socket);
                g_connections.erase(handle);
            }
        }
        static Clock::time_point lookedAt;
        if (Clock::now() - lookedAt > std::chrono::milliseconds(250))
        {
            lookedAt = Clock::now();
            const files::path asked = g_folder / ("invite-" + std::to_string(g_user));
            std::error_code error;
            if (Setting("GHOST_STAND_IN_ACCEPTS", "0") == "1" && files::exists(asked, error))
            {
                std::stringstream text(ReadText(asked));
                LobbyJoinRequested requested = {};
                text >> requested.lobby >> requested.friendAsking;
                if (requested.lobby != 0)
                {
                    files::remove(asked, error);
                    g_said.push_back({LobbyJoinRequested::Id, BytesOf(requested)});
                }
            }
        }
    }

    void FreeMessage(Message* message)
    {
        delete[] static_cast<char*>(message->data);
        delete message;
    }
}

STAND_IN int SteamAPI_InitFlat(char*)
{
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    g_folder = Setting("GHOST_STAND_IN_FOLDER", (files::temp_directory_path() / "steam-stand-in").string().c_str());
    std::error_code error;
    files::create_directories(g_folder, error);
    const std::string user = Setting("GHOST_STAND_IN_USER", "1:Player");
    g_user = kFirstUser + std::strtoull(user.c_str(), nullptr, 10);
    g_name = user.substr(std::min(user.find(':') + 1, user.size()));
    WriteText(g_folder / ("user-" + std::to_string(g_user)), g_name);
    return 0;
}
STAND_IN bool SteamAPI_RestartAppIfNecessary(uint32_t) { return false; }
STAND_IN void SteamAPI_RunCallbacks() {}
STAND_IN void SteamAPI_Shutdown() {}
STAND_IN int32_t SteamAPI_GetHSteamPipe() { return 1; }
STAND_IN void SteamAPI_ManualDispatch_Init() {}
STAND_IN void SteamAPI_ManualDispatch_RunFrame(int32_t) { Step(); }
STAND_IN bool SteamAPI_ManualDispatch_GetNextCallback(int32_t, CallbackMessage* outMessage)
{
    if (g_said.empty())
    {
        return false;
    }
    g_lastSaid = g_said.front().bytes;
    outMessage->user = 1;
    outMessage->callback = g_said.front().callback;
    outMessage->parameter = g_lastSaid.data();
    outMessage->parameterSize = int32_t(g_lastSaid.size());
    return true;
}
STAND_IN void SteamAPI_ManualDispatch_FreeLastCallback(int32_t) { g_said.pop_front(); }
STAND_IN bool SteamAPI_ManualDispatch_GetAPICallResult(int32_t, uint64_t call, void* outResult, int size, int expected,
                                                       bool* outIsFailed)
{
    const auto found = g_answers.find(call);
    if (found == g_answers.end() || found->second.callback != expected || size < int(found->second.bytes.size()))
    {
        return false;
    }
    std::memcpy(outResult, found->second.bytes.data(), found->second.bytes.size());
    *outIsFailed = false;
    g_answers.erase(found);
    return true;
}

STAND_IN void* SteamAPI_SteamUserStats_v013() { return &g_interface; }
STAND_IN const char* SteamAPI_ISteamApps_GetCurrentGameLanguage(void*)
{
    const char* language = std::getenv("GHOST_STAND_IN_LANGUAGE");
    return (language != nullptr) ? language : "english";
}
STAND_IN bool SteamAPI_ISteamUserStats_GetAchievement(void*, const char* name, bool* outIsAchieved)
{
    std::error_code error;
    *outIsAchieved = files::exists(g_folder / ("achieved-" + std::to_string(g_user) + "-" + name), error);
    return true;
}
STAND_IN bool SteamAPI_ISteamUserStats_SetAchievement(void*, const char* name)
{
    WriteText(g_folder / ("achieved-" + std::to_string(g_user) + "-" + name), "1");
    return true;
}
STAND_IN bool SteamAPI_ISteamUserStats_StoreStats(void*) { return true; }

STAND_IN void* SteamAPI_SteamUser_v023() { return &g_interface; }
STAND_IN uint64_t SteamAPI_ISteamUser_GetSteamID(void*) { return g_user; }
STAND_IN void* SteamAPI_SteamUtils_v011() { return &g_interface; }
STAND_IN bool SteamAPI_ISteamUtils_IsOverlayEnabled(void*) { return true; }
STAND_IN void* SteamAPI_SteamFriends_v018() { return &g_interface; }
STAND_IN const char* SteamAPI_ISteamFriends_GetPersonaName(void*) { return g_name.c_str(); }
STAND_IN const char* SteamAPI_ISteamFriends_GetFriendPersonaName(void*, uint64_t user)
{
    g_text = ReadText(g_folder / ("user-" + std::to_string(user)));
    g_text = g_text.empty() ? "[unknown]" : g_text;
    return g_text.c_str();
}
STAND_IN bool SteamAPI_ISteamFriends_HasFriend(void*, uint64_t, int)
{
    return Setting("GHOST_STAND_IN_NO_FRIENDS", "0") != "1";
}
STAND_IN void* SteamAPI_SteamApps_v009() { return &g_interface; }
STAND_IN int SteamAPI_ISteamApps_GetLaunchCommandLine(void*, char* outLine, int size)
{
    const std::string line = Setting("GHOST_STAND_IN_LAUNCH", "");
    const int length = std::min(int(line.size()), size - 1);
    std::memcpy(outLine, line.data(), size_t(length));
    outLine[length] = '\0';
    return length;
}
STAND_IN void SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(void*, uint64_t lobby)
{
    std::error_code error;
    std::vector<std::string> others;
    for (const files::directory_entry& entry : files::directory_iterator(g_folder, error))
    {
        const std::string name = entry.path().filename().string();
        if (name.rfind("user-", 0) == 0 && name.substr(5) != std::to_string(g_user))
        {
            others.push_back(name.substr(5));
        }
    }
    for (const std::string& other : others)
    {
        WriteText(g_folder / ("invite-" + other), std::to_string(lobby) + " " + std::to_string(g_user));
    }
}

STAND_IN void* SteamAPI_SteamMatchmaking_v009() { return &g_interface; }
STAND_IN uint64_t SteamAPI_ISteamMatchmaking_CreateLobby(void*, int32_t, int most)
{
    LobbyCreated created = {};
    created.result = ResultOk;
    created.lobby = 109775240000000000ull + (g_user - kFirstUser) * 1000000ull + (GetTickCount64() % 1000000ull);
    WriteText(LobbyFile(created.lobby, "owner"), std::to_string(g_user));
    WriteText(LobbyFile(created.lobby, "most"), std::to_string(most));
    WriteText(LobbyFile(created.lobby, "member-" + std::to_string(g_user)), "1");
    return AnswerWith(created);
}
STAND_IN uint64_t SteamAPI_ISteamMatchmaking_JoinLobby(void*, uint64_t lobby)
{
    LobbyEntered entered = {};
    entered.lobby = lobby;
    const std::string most = ReadText(LobbyFile(lobby, "most"));
    entered.response = most.empty() ? 2u : (int(Members(lobby).size()) >= std::atoi(most.c_str())) ? 4u : 1u;
    if (entered.response == 1u)
    {
        WriteText(LobbyFile(lobby, "member-" + std::to_string(g_user)), "1");
    }
    return AnswerWith(entered);
}
STAND_IN void SteamAPI_ISteamMatchmaking_LeaveLobby(void*, uint64_t lobby)
{
    std::error_code error;
    files::remove(LobbyFile(lobby, "member-" + std::to_string(g_user)), error);
    if (Members(lobby).empty())
    {
        files::remove(LobbyFile(lobby, "most"), error);
    }
}
STAND_IN bool SteamAPI_ISteamMatchmaking_SetLobbyData(void*, uint64_t lobby, const char* key, const char* value)
{
    WriteText(LobbyFile(lobby, std::string("data-") + key), value);
    return true;
}
STAND_IN const char* SteamAPI_ISteamMatchmaking_GetLobbyData(void*, uint64_t lobby, const char* key)
{
    g_text = ReadText(LobbyFile(lobby, std::string("data-") + key));
    return g_text.c_str();
}
STAND_IN bool SteamAPI_ISteamMatchmaking_SetLobbyJoinable(void*, uint64_t, bool) { return true; }
STAND_IN uint64_t SteamAPI_ISteamMatchmaking_GetLobbyOwner(void*, uint64_t lobby)
{
    return std::strtoull(ReadText(LobbyFile(lobby, "owner")).c_str(), nullptr, 10);
}
STAND_IN int SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(void*, uint64_t lobby) { return int(Members(lobby).size()); }
STAND_IN uint64_t SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(void*, uint64_t lobby, int member)
{
    const std::vector<uint64_t> members = Members(lobby);
    return (member >= 0 && member < int(members.size())) ? members[size_t(member)] : 0;
}

STAND_IN void* SteamAPI_SteamNetworkingUtils_SteamAPI_v004() { return &g_interface; }
STAND_IN void SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(void*) {}
STAND_IN bool SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32(void*, int32_t value, int32_t number)
{
    g_sendBuffer = (value == ConfigSendBufferSize) ? number : g_sendBuffer;
    g_rate = (value == ConfigSendRateMax) ? number : g_rate;
    return true;
}
STAND_IN bool SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueInt32(void*, uint32_t handle, int32_t value,
                                                                           int32_t number)
{
    if (value == ConfigSendRateMax && g_connections.count(handle) != 0)
    {
        g_connections[handle].rate = number;
        // Kept, to see how the rate was found.
        std::ofstream(g_folder / ("rates-" + std::to_string(g_user)), std::ios::app) << number / 1024 << " ";
    }
    return true;
}
STAND_IN void SteamAPI_SteamNetworkingIdentity_SetSteamID64(Identity* identity, uint64_t user)
{
    identity->type = Identity::SteamIdType;
    identity->size = 8;
    identity->steamId = user;
}

STAND_IN void* SteamAPI_SteamNetworkingSockets_SteamAPI_v013() { return &g_interface; }
STAND_IN uint32_t SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P(void*, int, int, const void*)
{
    g_listening = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(address);
    if (bind(g_listening, reinterpret_cast<sockaddr*>(&address), length) != 0 || listen(g_listening, 16) != 0 ||
        getsockname(g_listening, reinterpret_cast<sockaddr*>(&address), &length) != 0)
    {
        return 0;
    }
    Unblock(g_listening);
    WriteText(g_folder / ("listens-" + std::to_string(g_user)), std::to_string(ntohs(address.sin_port)));
    g_listenSocket = ++g_lastConnection;
    return g_listenSocket;
}
STAND_IN uint32_t SteamAPI_ISteamNetworkingSockets_ConnectP2P(void*, const Identity* remote, int, int, const void*)
{
    const int port = std::atoi(ReadText(g_folder / ("listens-" + std::to_string(remote->steamId))).c_str());
    Connection connection;
    connection.other = remote->steamId;
    connection.rate = g_rate;
    connection.state = StateConnecting;
    connection.socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<unsigned short>(port));
    const uint32_t handle = ++g_lastConnection;
    const bool isThere = port != 0 && connect(connection.socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    if (isThere)
    {
        send(connection.socket, reinterpret_cast<const char*>(&g_user), 8, 0);
        Unblock(connection.socket);
    }
    g_connections[handle] = connection;
    if (!isThere)
    {
        SayState(handle, StateProblemHere, 5003);
    }
    return handle;
}
STAND_IN int32_t SteamAPI_ISteamNetworkingSockets_AcceptConnection(void*, uint32_t handle)
{
    if (g_connections.count(handle) == 0)
    {
        return 8;
    }
    send(g_connections[handle].socket, "a", 1, 0);
    SayState(handle, StateFindingRoute, 0);
    SayState(handle, StateConnected, 0);
    return ResultOk;
}
STAND_IN bool SteamAPI_ISteamNetworkingSockets_CloseConnection(void*, uint32_t handle, int, const char*, bool isLingering)
{
    const auto found = g_connections.find(handle);
    if (found == g_connections.end())
    {
        return false;
    }
    if (isLingering)
    {
        // Flushed in its own time, and the other end told only after: it is
        // left here until then, and goes with its listen socket meanwhile.
        found->second.isLingering = true;
        return true;
    }
    shutdown(found->second.socket, SD_SEND);
    closesocket(found->second.socket);
    g_connections.erase(found);
    return true;
}
STAND_IN bool SteamAPI_ISteamNetworkingSockets_CloseListenSocket(void*, uint32_t listenSocket)
{
    // Those it accepted go with it, unsaid: their sockets are kept, so that
    // the other end is told nothing and has to find out by itself.
    for (auto each = g_connections.begin(); each != g_connections.end();)
    {
        each = (each->second.listenSocket == listenSocket) ? g_connections.erase(each) : std::next(each);
    }
    closesocket(g_listening);
    g_listening = INVALID_SOCKET;
    std::error_code error;
    files::remove(g_folder / ("listens-" + std::to_string(g_user)), error);
    return true;
}
STAND_IN int32_t SteamAPI_ISteamNetworkingSockets_SendMessageToConnection(void*, uint32_t handle, const void* data,
                                                                          uint32_t size, int flags, int64_t*)
{
    static const int s_loss = std::atoi(Setting("GHOST_STAND_IN_LOSS", "0").c_str());
    const bool isReliable = (flags & SendReliable) != 0;
    const auto found = g_connections.find(handle);
    if (found == g_connections.end() || found->second.state != StateConnected || found->second.isLingering)
    {
        return 3;
    }
    if (size > uint32_t(MostMessageBytes))
    {
        return 8;
    }
    if (found->second.outgoing.size() + size > size_t(g_sendBuffer))
    {
        return ResultLimitExceeded;
    }
    if (!isReliable && std::rand() % 100 < s_loss)
    {
        return ResultOk;
    }
    // Its length's highest bit says how it was sent.
    const uint32_t head = size | (isReliable ? 0u : kLoose);
    found->second.outgoing.append(reinterpret_cast<const char*>(&head), 4);
    found->second.outgoing.append(static_cast<const char*>(data), size);
    Drain(found->second, false);
    return ResultOk;
}
STAND_IN int SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection(void*, uint32_t handle, Message** outMessages,
                                                                          int most)
{
    const auto found = g_connections.find(handle);
    if (found == g_connections.end())
    {
        return -1;
    }
    Connection& connection = found->second;
    Take(handle);
    Drain(connection, false);
    int count = 0;
    size_t at = 0;
    while (connection.hasGreeted && count < most && connection.incoming.size() - at >= 4)
    {
        uint32_t size = 0;
        std::memcpy(&size, connection.incoming.data() + at, 4);
        const bool isReliable = (size & kLoose) == 0;
        size &= ~kLoose;
        if (connection.incoming.size() - at - 4 < size)
        {
            break;
        }
        Message* message = new Message();
        message->data = new char[size + 1];
        std::memcpy(message->data, connection.incoming.data() + at + 4, size);
        message->size = int32_t(size);
        message->flags = isReliable ? SendReliable : 0;
        message->connection = handle;
        message->release = &FreeMessage;
        outMessages[count++] = message;
        at += 4 + size_t(size);
    }
    connection.incoming.erase(0, at);
    return count;
}
STAND_IN int32_t SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus(void*, uint32_t handle,
                                                                              ConnectionStatus* outStatus, int, void*)
{
    const auto found = g_connections.find(handle);
    if (found == g_connections.end())
    {
        return 11;
    }
    std::memset(outStatus, 0, sizeof(*outStatus));
    outStatus->state = found->second.state;
    outStatus->ping = 1;
    // Of what comes from there, whatever becomes of what goes: 1 always.
    outStatus->qualityHere = 1.0f;
    outStatus->qualityThere = -1.0f;
    outStatus->sendRate = found->second.rate;
    outStatus->pendingReliable = int32_t(found->second.outgoing.size());
    return ResultOk;
}
STAND_IN void SteamAPI_SteamNetworkingMessage_t_Release(Message* message) { message->release(message); }
