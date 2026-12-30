#pragma once

#include <cstddef>
#include <cstdint>

// What the player hands Steam's library and takes from it for a room of
// friends (SteamRooms), in the shapes the Steamworks SDK 1.65 declares: its
// structures as they lie in memory, its numbers, and its flat C functions with
// every interface a plain pointer. Written out here since the SDK is not in
// the repository (Valve's agreement) and the player is built without it;
// tools/steam-stand-in/check-shapes.cpp compares each with the SDK's headers.
namespace SteamShapes
{
#pragma pack(push, 8)
    // CallbackMsg_t: one thing Steam has to say (steam_api_internal.h).
    struct CallbackMessage
    {
        int32_t user;
        int32_t callback;
        unsigned char* parameter;
        int32_t parameterSize;
    };

    // SteamAPICallCompleted_t: something asked for has its answer.
    struct CallCompleted
    {
        static constexpr int32_t Id = 703;
        uint64_t call;
        int32_t callback;
        uint32_t parameterSize;
    };

    // LobbyCreated_t, an answer.
    struct LobbyCreated
    {
        static constexpr int32_t Id = 513;
        int32_t result;
        uint64_t lobby;
    };

    // LobbyEnter_t, an answer.
    struct LobbyEntered
    {
        static constexpr int32_t Id = 504;
        uint64_t lobby;
        uint32_t permissions;
        bool isLocked;
        uint32_t response;
    };
#pragma pack(pop)

#pragma pack(push, 1)
    // GameLobbyJoinRequested_t: this user said yes to a friend's room.
    struct LobbyJoinRequested
    {
        static constexpr int32_t Id = 333;
        uint64_t lobby;
        uint64_t friendAsking;
    };

    // SteamNetworkingIdentity: who is at the other end.
    struct Identity
    {
        static constexpr int32_t SteamIdType = 16;
        int32_t type;
        int32_t size;
        union
        {
            uint64_t steamId;
            uint32_t reserved[32];
        };
    };

    // SteamNetworkingIPAddr.
    struct IpAddress
    {
        unsigned char address[16];
        uint16_t port;
    };
#pragma pack(pop)

#pragma pack(push, 8)
    // SteamNetConnectionInfo_t.
    struct ConnectionInfo
    {
        Identity remote;
        int64_t userData;
        uint32_t listenSocket;
        IpAddress remoteAddress;
        uint16_t padding;
        uint32_t remoteDataCentre;
        uint32_t relay;
        int32_t state;
        int32_t endReason;
        char endDebug[128];
        char description[128];
        int32_t flags;
        uint32_t reserved[63];
    };

    // SteamNetConnectionStatusChangedCallback_t.
    struct ConnectionStatusChanged
    {
        static constexpr int32_t Id = 1221;
        uint32_t connection;
        ConnectionInfo info;
        int32_t oldState;
    };

    // SteamNetConnectionRealTimeStatus_t.
    struct ConnectionStatus
    {
        int32_t state;
        int32_t ping;
        float qualityHere;
        float qualityThere;
        float packetsOut;
        float bytesOut;
        float packetsIn;
        float bytesIn;
        int32_t sendRate;
        int32_t pendingUnreliable;
        int32_t pendingReliable;
        int32_t sentUnacknowledged;
        int64_t queueMicroseconds;
        int32_t mostJitter;
        uint32_t reserved[15];
    };

    // SteamNetworkingMessage_t, as far as it is read here.
    struct Message
    {
        void* data;
        int32_t size;
        uint32_t connection;
        Identity peer;
        int64_t connectionUserData;
        int64_t receivedMicroseconds;
        int64_t number;
        void (*freeData)(Message* message);
        void (*release)(Message* message);
        int32_t channel;
        int32_t flags;
        int64_t userData;
        uint16_t lane;
        uint16_t padding;
    };
#pragma pack(pop)

    // The SDK's numbers.
    constexpr int32_t ResultOk = 1;
    constexpr int32_t ResultLimitExceeded = 25;
    constexpr int32_t LobbyFriendsOnly = 1;
    constexpr int32_t EnteredLobby = 1;
    constexpr int32_t RegularFriend = 0x04;
    constexpr int32_t StateConnecting = 1;
    constexpr int32_t StateFindingRoute = 2;
    constexpr int32_t StateConnected = 3;
    constexpr int32_t StateClosedByPeer = 4;
    constexpr int32_t StateProblemHere = 5;
    constexpr int32_t SendReliable = 8;
    constexpr int32_t SendReliableAtOnce = 9;
    constexpr int32_t SendUnreliableNoDelay = 5;
    constexpr int32_t EndedByTheGame = 1000;
    constexpr int32_t ConfigSendBufferSize = 9;
    constexpr int32_t ConfigSendRateMin = 10;
    constexpr int32_t ConfigSendRateMax = 11;
    constexpr int32_t ConfigTimeoutInitial = 24;
    constexpr int32_t MostMessageBytes = 512 * 1024;

    // The flat functions, by what steam_api_flat.h and steam_api.h declare.
    using InterfaceFunction = void* (*)();
    using PipeFunction = int32_t (*)();
    using DispatchInitFunction = void (*)();
    using RunFrameFunction = void (*)(int32_t pipe);
    using NextCallbackFunction = bool (*)(int32_t pipe, CallbackMessage* outMessage);
    using FreeLastCallbackFunction = void (*)(int32_t pipe);
    using CallResultFunction = bool (*)(int32_t pipe, uint64_t call, void* outResult, int size, int expected,
                                        bool* outIsFailed);

    using GetSteamIdFunction = uint64_t (*)(void* user);
    using PersonaNameFunction = const char* (*)(void* friends);
    using FriendNameFunction = const char* (*)(void* friends, uint64_t steamId);
    using HasFriendFunction = bool (*)(void* friends, uint64_t steamId, int flags);
    using InviteDialogFunction = void (*)(void* friends, uint64_t lobby);
    using IsOverlayEnabledFunction = bool (*)(void* utils);
    using LaunchCommandLineFunction = int (*)(void* apps, char* outLine, int size);

    using CreateLobbyFunction = uint64_t (*)(void* matchmaking, int32_t type, int mostMembers);
    using JoinLobbyFunction = uint64_t (*)(void* matchmaking, uint64_t lobby);
    using LeaveLobbyFunction = void (*)(void* matchmaking, uint64_t lobby);
    using SetLobbyDataFunction = bool (*)(void* matchmaking, uint64_t lobby, const char* key, const char* value);
    using GetLobbyDataFunction = const char* (*)(void* matchmaking, uint64_t lobby, const char* key);
    using SetLobbyJoinableFunction = bool (*)(void* matchmaking, uint64_t lobby, bool isJoinable);
    using GetLobbyOwnerFunction = uint64_t (*)(void* matchmaking, uint64_t lobby);
    using LobbyMemberCountFunction = int (*)(void* matchmaking, uint64_t lobby);
    using LobbyMemberFunction = uint64_t (*)(void* matchmaking, uint64_t lobby, int member);

    // An identity and the options are pointers here: a reference is passed as
    // one.
    using ListenP2PFunction = uint32_t (*)(void* sockets, int virtualPort, int optionCount, const void* options);
    using ConnectP2PFunction = uint32_t (*)(void* sockets, const Identity* remote, int virtualPort, int optionCount,
                                            const void* options);
    using AcceptFunction = int32_t (*)(void* sockets, uint32_t connection);
    using CloseConnectionFunction = bool (*)(void* sockets, uint32_t connection, int reason, const char* debug,
                                             bool isLingering);
    using CloseListenFunction = bool (*)(void* sockets, uint32_t listenSocket);
    using SendFunction = int32_t (*)(void* sockets, uint32_t connection, const void* data, uint32_t size, int flags,
                                     int64_t* outNumber);
    using ReceiveFunction = int (*)(void* sockets, uint32_t connection, Message** outMessages, int most);
    using ConnectionStatusFunction = int32_t (*)(void* sockets, uint32_t connection, ConnectionStatus* outStatus,
                                                 int laneCount, void* outLanes);

    using InitRelayFunction = void (*)(void* networkingUtils);
    using SetGlobalConfigFunction = bool (*)(void* networkingUtils, int32_t value, int32_t number);
    using SetConnectionConfigFunction = bool (*)(void* networkingUtils, uint32_t connection, int32_t value,
                                                 int32_t number);
    using ReleaseMessageFunction = void (*)(Message* message);
    using SetIdentityFunction = void (*)(Identity* identity, uint64_t steamId);
}
