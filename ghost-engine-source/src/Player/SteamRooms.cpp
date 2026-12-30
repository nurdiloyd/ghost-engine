#include "SteamRooms.h"

#include "SteamShapes.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/StoreRooms.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
    using namespace SteamShapes;
    using Clock = std::chrono::steady_clock;

    // What is put on a connection at once, well under Steam's most.
    constexpr size_t kPieceBytes = 128 * 1024;
    static_assert(kPieceBytes < static_cast<size_t>(MostMessageBytes), "A piece is one of Steam's messages.");
    // The longest message taken: what a damaged length cannot pass. A host
    // tells a world; what it is told is short, whoever tells it.
    constexpr uint32_t kLongestMessageBytes = 512u * 1024u * 1024u;
    constexpr uint32_t kLongestToldAHost = 1024u * 1024u;
    // How much may wait for one peer: far past the largest world, a peer that
    // does not keep up, or asks for more than anyone needs.
    constexpr size_t kMostWaitingBytes = size_t(256) * 1024 * 1024;
    // How much waits inside Steam before it asks for no more.
    constexpr int kSendBufferBytes = 1024 * 1024;
    // How fast a connection sends, in bytes a second: where it begins (Steam's
    // own is a half of it, two minutes for a world of thirty megabytes), and
    // how far it is moved by how much of what it sends arrives: a share of it
    // under the first is more than the line bears, over the second more might
    // be.
    constexpr int kFirstRate = 512 * 1024;
    constexpr int kLeastRate = 96 * 1024;
    constexpr int kMostRate = 4 * 1024 * 1024;
    constexpr std::chrono::milliseconds kRateEvery(500);
    constexpr double kTooFastShare = 0.7;
    constexpr double kAllArrivesShare = 0.9;
    // How long a host waits to see in its lobby who is at its door, and how
    // long who joins waits for the host.
    constexpr std::chrono::seconds kMemberWait(6);
    constexpr std::chrono::seconds kHostWait(20);
    // How long after a lobby was lost and another not made it is asked for
    // again: Steam is away.
    constexpr std::chrono::seconds kAskAgainAfter(10);
    // The lobby's word for who listens: its owner changes when it leaves.
    const char* const kHostKey = "host";

    struct Functions
    {
        InterfaceFunction user = nullptr;
        InterfaceFunction friends = nullptr;
        InterfaceFunction utils = nullptr;
        InterfaceFunction matchmaking = nullptr;
        InterfaceFunction sockets = nullptr;
        InterfaceFunction networkingUtils = nullptr;
        InterfaceFunction apps = nullptr;
        LaunchCommandLineFunction launchCommandLine = nullptr;
        HasFriendFunction hasFriend = nullptr;
        GetSteamIdFunction getSteamId = nullptr;
        PersonaNameFunction personaName = nullptr;
        FriendNameFunction friendName = nullptr;
        InviteDialogFunction inviteDialog = nullptr;
        IsOverlayEnabledFunction isOverlayEnabled = nullptr;
        CreateLobbyFunction createLobby = nullptr;
        JoinLobbyFunction joinLobby = nullptr;
        LeaveLobbyFunction leaveLobby = nullptr;
        SetLobbyDataFunction setLobbyData = nullptr;
        GetLobbyDataFunction getLobbyData = nullptr;
        SetLobbyJoinableFunction setLobbyJoinable = nullptr;
        GetLobbyOwnerFunction getLobbyOwner = nullptr;
        LobbyMemberCountFunction lobbyMemberCount = nullptr;
        LobbyMemberFunction lobbyMember = nullptr;
        ListenP2PFunction listen = nullptr;
        ConnectP2PFunction connect = nullptr;
        AcceptFunction accept = nullptr;
        CloseConnectionFunction closeConnection = nullptr;
        CloseListenFunction closeListen = nullptr;
        SendFunction send = nullptr;
        ReceiveFunction receive = nullptr;
        ConnectionStatusFunction connectionStatus = nullptr;
        InitRelayFunction initRelay = nullptr;
        SetGlobalConfigFunction setGlobalConfig = nullptr;
        SetConnectionConfigFunction setConnectionConfig = nullptr;
        ReleaseMessageFunction releaseMessage = nullptr;
        SetIdentityFunction setIdentity = nullptr;
    };

    // Each by its name in the library; the first that is missing is said.
    bool FindFunctions(void* (*find)(const char* name), Functions& outFunctions, std::string& outMissing)
    {
        auto take = [&](const char* name, auto& outFunction)
        {
            outFunction = reinterpret_cast<std::decay_t<decltype(outFunction)>>(find(name));
            if (outFunction == nullptr && outMissing.empty())
            {
                outMissing = name;
            }
        };
        take("SteamAPI_SteamUser_v023", outFunctions.user);
        take("SteamAPI_SteamFriends_v018", outFunctions.friends);
        take("SteamAPI_SteamUtils_v011", outFunctions.utils);
        take("SteamAPI_SteamMatchmaking_v009", outFunctions.matchmaking);
        take("SteamAPI_SteamNetworkingSockets_SteamAPI_v013", outFunctions.sockets);
        take("SteamAPI_SteamNetworkingUtils_SteamAPI_v004", outFunctions.networkingUtils);
        take("SteamAPI_SteamApps_v009", outFunctions.apps);
        take("SteamAPI_ISteamApps_GetLaunchCommandLine", outFunctions.launchCommandLine);
        take("SteamAPI_ISteamFriends_HasFriend", outFunctions.hasFriend);
        take("SteamAPI_ISteamUser_GetSteamID", outFunctions.getSteamId);
        take("SteamAPI_ISteamFriends_GetPersonaName", outFunctions.personaName);
        take("SteamAPI_ISteamFriends_GetFriendPersonaName", outFunctions.friendName);
        take("SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog", outFunctions.inviteDialog);
        take("SteamAPI_ISteamUtils_IsOverlayEnabled", outFunctions.isOverlayEnabled);
        take("SteamAPI_ISteamMatchmaking_CreateLobby", outFunctions.createLobby);
        take("SteamAPI_ISteamMatchmaking_JoinLobby", outFunctions.joinLobby);
        take("SteamAPI_ISteamMatchmaking_LeaveLobby", outFunctions.leaveLobby);
        take("SteamAPI_ISteamMatchmaking_SetLobbyData", outFunctions.setLobbyData);
        take("SteamAPI_ISteamMatchmaking_GetLobbyData", outFunctions.getLobbyData);
        take("SteamAPI_ISteamMatchmaking_SetLobbyJoinable", outFunctions.setLobbyJoinable);
        take("SteamAPI_ISteamMatchmaking_GetLobbyOwner", outFunctions.getLobbyOwner);
        take("SteamAPI_ISteamMatchmaking_GetNumLobbyMembers", outFunctions.lobbyMemberCount);
        take("SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex", outFunctions.lobbyMember);
        take("SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P", outFunctions.listen);
        take("SteamAPI_ISteamNetworkingSockets_ConnectP2P", outFunctions.connect);
        take("SteamAPI_ISteamNetworkingSockets_AcceptConnection", outFunctions.accept);
        take("SteamAPI_ISteamNetworkingSockets_CloseConnection", outFunctions.closeConnection);
        take("SteamAPI_ISteamNetworkingSockets_CloseListenSocket", outFunctions.closeListen);
        take("SteamAPI_ISteamNetworkingSockets_SendMessageToConnection", outFunctions.send);
        take("SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection", outFunctions.receive);
        take("SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus", outFunctions.connectionStatus);
        take("SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess", outFunctions.initRelay);
        take("SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32", outFunctions.setGlobalConfig);
        take("SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueInt32", outFunctions.setConnectionConfig);
        take("SteamAPI_SteamNetworkingMessage_t_Release", outFunctions.releaseMessage);
        take("SteamAPI_SteamNetworkingIdentity_SetSteamID64", outFunctions.setIdentity);
        return outMissing.empty();
    }

    uint64_t RoomNamedIn(const char* line)
    {
        const char* const kWord = "+connect_lobby";
        const char* found = (line != nullptr) ? std::strstr(line, kWord) : nullptr;
        return (found != nullptr) ? std::strtoull(found + std::strlen(kWord), nullptr, 10) : 0;
    }

    // The room this game was started for: its user said yes to a friend's with
    // the game not running. Steam puts "+connect_lobby <id>" on the command
    // line, or, for an app set so in Steamworks, says it only when asked.
    uint64_t RoomStartedFor(const Functions& functions)
    {
        void* apps = functions.apps();
        char line[1024] = {};
        if (apps != nullptr && functions.launchCommandLine(apps, line, static_cast<int>(sizeof(line)) - 1) > 0)
        {
            const uint64_t room = RoomNamedIn(line);
            if (room != 0)
            {
                return room;
            }
        }
#ifdef _WIN32
        return RoomNamedIn(GetCommandLineA());
#else
        return 0;
#endif
    }

    class Rooms final : public StoreRooms::Platform
    {
    public:
        explicit Rooms(const Functions& found) : functions(found)
        {
            friends = functions.friends();
            utils = functions.utils();
            matchmaking = functions.matchmaking();
            sockets = functions.sockets();
            networkingUtils = functions.networkingUtils();
            void* user = functions.user();
            if (IsWhole())
            {
                ownId = (user != nullptr) ? functions.getSteamId(user) : 0;
                functions.setGlobalConfig(networkingUtils, ConfigSendBufferSize, kSendBufferBytes);
                functions.setGlobalConfig(networkingUtils, ConfigSendRateMin, kFirstRate);
                functions.setGlobalConfig(networkingUtils, ConfigSendRateMax, kFirstRate);
                functions.setGlobalConfig(networkingUtils, ConfigTimeoutInitial,
                                          static_cast<int32_t>(std::chrono::milliseconds(kHostWait).count()));
                // Finding the relays takes a few seconds, which a first room
                // would wait: asked for now, as Steam advises.
                functions.initRelay(networkingUtils);
                askedInto = RoomStartedFor(functions);
            }
        }

        // Whether Steam gave every part of itself this asks.
        bool IsWhole() const
        {
            return friends != nullptr && utils != nullptr && matchmaking != nullptr && sockets != nullptr &&
                   networkingUtils != nullptr;
        }

        std::string OwnName() override
        {
            const char* name = functions.personaName(friends);
            return (name != nullptr) ? std::string(name) : std::string();
        }

        std::string NameOf(int peer) override
        {
            const Peer* known = PeerAt(peer);
            const char* name = (known != nullptr && known->steamId != 0) ? functions.friendName(friends, known->steamId)
                                                                         : nullptr;
            return (name != nullptr && std::strcmp(name, "[unknown]") != 0) ? std::string(name) : std::string();
        }

        void Host(int mostFriends) override
        {
            Leave();
            // The host is one of the lobby's members.
            mostMembers = mostFriends + 1;
            AskForALobby();
        }

        StoreRooms::Hosting HostingState() override
        {
            return hosting;
        }

        bool AskFriendsIn() override
        {
            if (lobby == 0 || !functions.isOverlayEnabled(utils))
            {
                return false;
            }
            functions.inviteDialog(friends, lobby);
            return true;
        }

        std::uint64_t TakeAskedInto() override
        {
            const std::uint64_t asked = askedInto;
            askedInto = 0;
            return asked;
        }

        void Join(std::uint64_t room) override
        {
            Leave();
            joiningRoom = room;
            Peer host;
            host.comesBy = Clock::now() + kHostWait;
            peers.push_back(host);
            waitedCall = functions.joinLobby(matchmaking, room);
            if (waitedCall == 0)
            {
                Lose(0, "the lobby was not asked for");
            }
        }

        void Leave() override
        {
            // Not lingered over: each is told at once that the line is closed,
            // before the listening ends and takes them with it unsaid. The
            // last frame of a room that ends is nothing to anyone.
            for (Peer& peer : peers)
            {
                LetGo(peer, false);
            }
            peers.clear();
            for (const AtTheDoor& waiting : door)
            {
                functions.closeConnection(sockets, waiting.connection, EndedByTheGame, "the room closed", false);
            }
            door.clear();
            if (listenSocket != 0)
            {
                functions.closeListen(sockets, listenSocket);
                listenSocket = 0;
            }
            if (lobby != 0)
            {
                if (hosting == StoreRooms::Hosting::Open)
                {
                    functions.setLobbyJoinable(matchmaking, lobby, false);
                }
                functions.leaveLobby(matchmaking, lobby);
                lobby = 0;
            }
            hosting = StoreRooms::Hosting::None;
            waitedCall = 0;
            joiningRoom = 0;
            events.clear();
        }

        void Send(int peer, const std::string& bytes) override
        {
            Peer* to = PeerAt(peer);
            if (to == nullptr || to->isGone)
            {
                return;
            }
            const uint32_t length = static_cast<uint32_t>(bytes.size());
            for (int shift = 0; shift < 32; shift += 8)
            {
                to->outgoing.push_back(static_cast<char>((length >> shift) & 0xFFu));
            }
            to->outgoing += bytes;
            Flush(*to);
            if (to->outgoing.size() - to->sentTo > kMostWaitingBytes)
            {
                Lose(peer, "it did not keep up with what it was sent");
            }
        }

        // A message of Steam's own, beside the stream of the rest, and told
        // from it by how it was sent.
        void SendLoose(int peer, const std::string& bytes) override
        {
            Peer* to = PeerAt(peer);
            if (to != nullptr && !to->isGone && to->isOnTheLine)
            {
                functions.send(sockets, to->connection, bytes.data(), static_cast<uint32_t>(bytes.size()),
                               SendUnreliableNoDelay, nullptr);
            }
        }

        void Drop(int peer) override
        {
            Peer* gone = PeerAt(peer);
            if (gone != nullptr && !gone->isGone)
            {
                // What was said to it last goes first: why it is let go of.
                Flush(*gone);
                LetGo(*gone, true);
            }
        }

        int PeerCount() override
        {
            return static_cast<int>(std::count_if(peers.begin(), peers.end(),
                                                  [](const Peer& peer) { return !peer.isGone; }));
        }

        void Poll(std::vector<StoreRooms::Event>& outEvents) override
        {
            const Clock::time_point now = Clock::now();
            KeepTheLobby(now);
            LetMembersIn();
            for (int number = 0; number < static_cast<int>(peers.size()); number++)
            {
                Peer& peer = peers[static_cast<size_t>(number)];
                if (peer.isOnTheLine)
                {
                    Receive(number);
                    Flush(peer);
                    MoveRate(peer, now);
                }
                else if (!peer.isGone && now > peer.comesBy)
                {
                    Lose(number, "it did not answer");
                }
            }
            std::move(events.begin(), events.end(), std::back_inserter(outEvents));
            events.clear();
        }

        void TakeCallback(int32_t callback, const void* parameter, int32_t size)
        {
            if (callback == LobbyJoinRequested::Id && size >= static_cast<int32_t>(sizeof(LobbyJoinRequested)))
            {
                LobbyJoinRequested requested;
                std::memcpy(&requested, parameter, sizeof(requested));
                // One this machine is in already, or on its way into (a second
                // press), is not gone into again.
                const bool isHere = requested.lobby == lobby || requested.lobby == joiningRoom;
                askedInto = isHere ? askedInto : requested.lobby;
            }
            else if (callback == ConnectionStatusChanged::Id &&
                     size >= static_cast<int32_t>(sizeof(ConnectionStatusChanged)))
            {
                ConnectionStatusChanged changed;
                std::memcpy(&changed, parameter, sizeof(changed));
                TakeStatus(changed);
            }
        }

        void TakeAnswer(uint64_t call, int32_t callback, const void* parameter, int32_t size, bool isFailed)
        {
            const bool isWaited = waitedCall != 0 && call == waitedCall;
            if (isWaited)
            {
                waitedCall = 0;
            }
            if (callback == LobbyCreated::Id && size >= static_cast<int32_t>(sizeof(LobbyCreated)))
            {
                LobbyCreated created;
                std::memcpy(&created, parameter, sizeof(created));
                const bool isThere = !isFailed && created.result == ResultOk && created.lobby != 0;
                if (isWaited && isThere)
                {
                    OpenLobby(created.lobby);
                }
                else if (isWaited)
                {
                    NoLobby("Steam made no lobby (" + std::to_string(created.result) + ")");
                }
                else if (isThere)
                {
                    // The room was closed before its lobby was there.
                    functions.leaveLobby(matchmaking, created.lobby);
                }
            }
            else if (callback == LobbyEntered::Id && size >= static_cast<int32_t>(sizeof(LobbyEntered)))
            {
                LobbyEntered entered;
                std::memcpy(&entered, parameter, sizeof(entered));
                const bool isIn = !isFailed && entered.response == static_cast<uint32_t>(EnteredLobby);
                if (isWaited && isIn)
                {
                    ConnectToHost(entered.lobby);
                }
                else if (isWaited)
                {
                    Lose(0, "Steam did not let it into the lobby (" + std::to_string(entered.response) + ")");
                }
                else if (isIn && entered.lobby != lobby && entered.lobby != joiningRoom)
                {
                    functions.leaveLobby(matchmaking, entered.lobby);
                }
            }
        }

    private:
        struct Peer
        {
            uint32_t connection = 0;
            uint64_t steamId = 0;
            bool isOnTheLine = false;
            bool isGone = false;
            // When it is given up as one that never came.
            Clock::time_point comesBy;
            std::string incoming;
            // What waits to be put on the connection, from `sentTo` on.
            std::string outgoing;
            size_t sentTo = 0;
            // What Steam was handed, and how much of it had arrived when that
            // was last looked at, with more waiting than went.
            int64_t handed = 0;
            int64_t arrived = 0;
            bool wasFull = false;
            Clock::time_point lookedAt;
            Clock::time_point lookAgainAt;
            int rate = kFirstRate;
            // The most the line was found to bear; none yet.
            int bears = 0;
        };

        // A connection asked for, not taken yet: who asks is not seen in the
        // lobby at once.
        struct AtTheDoor
        {
            uint32_t connection = 0;
            uint64_t steamId = 0;
            Clock::time_point until;
        };

        Peer* PeerAt(int number)
        {
            return (number >= 0 && number < static_cast<int>(peers.size())) ? &peers[static_cast<size_t>(number)]
                                                                            : nullptr;
        }

        int PeerOf(uint32_t connection) const
        {
            for (size_t number = 0; number < peers.size(); number++)
            {
                if (!peers[number].isGone && peers[number].connection == connection)
                {
                    return static_cast<int>(number);
                }
            }
            return -1;
        }

        void AskForALobby()
        {
            hosting = StoreRooms::Hosting::Opening;
            waitedCall = functions.createLobby(matchmaking, LobbyFriendsOnly, mostMembers);
            if (waitedCall == 0)
            {
                NoLobby("the lobby was not asked for");
            }
        }

        // A room that was open stays so for those in it, and its lobby is asked
        // for again; one that never was is not opened.
        void NoLobby(const std::string& why)
        {
            LogService::Log("[Steam] No room is open to friends: " + why + ".");
            hosting = (listenSocket != 0) ? StoreRooms::Hosting::Opening : StoreRooms::Hosting::Failed;
            askAgainAt = Clock::now() + kAskAgainAfter;
        }

        // Steam takes its user out of the lobby when it loses them for a
        // moment: the room said it was open and nobody could come in.
        void KeepTheLobby(const Clock::time_point& now)
        {
            if (hosting == StoreRooms::Hosting::Open && functions.lobbyMemberCount(matchmaking, lobby) == 0)
            {
                LogService::Log("[Steam] The room's lobby is gone, and another is asked for.");
                lobby = 0;
                AskForALobby();
            }
            else if (hosting == StoreRooms::Hosting::Opening && waitedCall == 0 && now >= askAgainAt)
            {
                AskForALobby();
            }
        }

        void OpenLobby(uint64_t made)
        {
            lobby = made;
            listenSocket = (listenSocket != 0) ? listenSocket : functions.listen(sockets, 0, 0, nullptr);
            if (listenSocket == 0)
            {
                functions.leaveLobby(matchmaking, lobby);
                lobby = 0;
                NoLobby("Steam opened no line to listen on");
                return;
            }
            functions.setLobbyData(matchmaking, lobby, kHostKey, std::to_string(ownId).c_str());
            functions.setLobbyJoinable(matchmaking, lobby, true);
            hosting = StoreRooms::Hosting::Open;
            LogService::Log("[Steam] A room is open to friends.");
        }

        void ConnectToHost(uint64_t entered)
        {
            lobby = entered;
            Peer* host = PeerAt(0);
            if (host == nullptr || host->isGone)
            {
                Leave();
                return;
            }
            const char* said = functions.getLobbyData(matchmaking, lobby, kHostKey);
            const uint64_t named = (said != nullptr) ? std::strtoull(said, nullptr, 10) : 0;
            host->steamId = (named != 0) ? named : functions.getLobbyOwner(matchmaking, lobby);
            Identity identity;
            std::memset(&identity, 0, sizeof(identity));
            functions.setIdentity(&identity, host->steamId);
            host->connection = (host->steamId != ownId) ? functions.connect(sockets, &identity, 0, 0, nullptr) : 0;
            host->comesBy = Clock::now() + kHostWait;
            if (host->connection == 0)
            {
                Lose(0, "nobody hosts the room any more");
            }
        }

        bool IsInTheLobby(uint64_t steamId) const
        {
            const int count = functions.lobbyMemberCount(matchmaking, lobby);
            for (int member = 0; member < count; member++)
            {
                if (functions.lobbyMember(matchmaking, lobby, member) == steamId)
                {
                    return true;
                }
            }
            return false;
        }

        // Who stands at the door is taken once they are seen in the lobby, or
        // when they are a friend (come by a lobby Steam has lost since), and
        // turned away when they are neither for a while.
        void LetMembersIn()
        {
            const Clock::time_point now = Clock::now();
            for (size_t index = 0; index < door.size();)
            {
                const AtTheDoor waiting = door[index];
                const bool isMember = IsInTheLobby(waiting.steamId) ||
                                      functions.hasFriend(friends, waiting.steamId, RegularFriend);
                if (!isMember && now < waiting.until)
                {
                    index++;
                    continue;
                }
                door.erase(door.begin() + static_cast<std::ptrdiff_t>(index));
                if (!isMember || functions.accept(sockets, waiting.connection) != ResultOk)
                {
                    functions.closeConnection(sockets, waiting.connection, EndedByTheGame, "not in the room", false);
                    LogService::Log("[Steam] A machine that is not in the room was turned away.");
                    continue;
                }
                Peer peer;
                peer.connection = waiting.connection;
                peer.steamId = waiting.steamId;
                peer.comesBy = now + kHostWait;
                peers.push_back(peer);
            }
        }

        void TakeStatus(const ConnectionStatusChanged& changed)
        {
            const int number = PeerOf(changed.connection);
            const int32_t state = changed.info.state;
            if (state == StateConnecting)
            {
                if (listenSocket != 0 && changed.info.listenSocket == listenSocket && number < 0)
                {
                    door.push_back({changed.connection, changed.info.remote.steamId, Clock::now() + kMemberWait});
                }
            }
            else if (state == StateConnected)
            {
                if (number >= 0 && !peers[static_cast<size_t>(number)].isOnTheLine)
                {
                    peers[static_cast<size_t>(number)].isOnTheLine = true;
                    StoreRooms::Event joined;
                    joined.kind = StoreRooms::Event::Kind::Joined;
                    joined.peer = number;
                    events.push_back(joined);
                    Flush(peers[static_cast<size_t>(number)]);
                }
            }
            else if (state == StateClosedByPeer || state == StateProblemHere)
            {
                door.erase(std::remove_if(door.begin(), door.end(),
                                          [&changed](const AtTheDoor& waiting)
                                          { return waiting.connection == changed.connection; }),
                           door.end());
                if (number >= 0)
                {
                    // What it said last is still there to be read.
                    Receive(number);
                    Lose(number, (state == StateClosedByPeer) ? "it left" : "the line was lost (" +
                                                                                std::to_string(changed.info.endReason) + ")");
                }
                else
                {
                    functions.closeConnection(sockets, changed.connection, 0, nullptr, false);
                }
            }
        }

        // The connection given back to Steam, what waits in it sent first when
        // it is lingered over.
        void LetGo(Peer& peer, bool isLingering)
        {
            if (peer.connection != 0)
            {
                functions.closeConnection(sockets, peer.connection, EndedByTheGame, "let go", isLingering);
                peer.connection = 0;
            }
            peer.isGone = true;
            peer.isOnTheLine = false;
        }

        void Lose(int number, const std::string& why)
        {
            Peer* peer = PeerAt(number);
            if (peer == nullptr || peer->isGone)
            {
                return;
            }
            LetGo(*peer, false);
            StoreRooms::Event left;
            left.kind = StoreRooms::Event::Kind::Left;
            left.peer = number;
            left.bytes = why;
            events.push_back(left);
            LogService::Log("[Steam] A machine is off the room's line: " + why + ".");
        }

        void Receive(int number)
        {
            Peer& peer = peers[static_cast<size_t>(number)];
            if (peer.connection == 0)
            {
                return;
            }
            Message* taken[32] = {};
            constexpr int kMost = static_cast<int>(sizeof(taken) / sizeof(taken[0]));
            int count = kMost;
            while (count == kMost)
            {
                count = functions.receive(sockets, peer.connection, taken, kMost);
                for (int index = 0; index < count; index++)
                {
                    const char* const data = static_cast<const char*>(taken[index]->data);
                    const size_t size = static_cast<size_t>(std::max(taken[index]->size, 0));
                    if ((taken[index]->flags & SendReliable) != 0)
                    {
                        peer.incoming.append(data, size);
                    }
                    else if (size <= StoreRooms::MostLooseBytes)
                    {
                        StoreRooms::Event loose;
                        loose.kind = StoreRooms::Event::Kind::Message;
                        loose.peer = number;
                        loose.bytes.assign(data, size);
                        events.push_back(std::move(loose));
                    }
                    functions.releaseMessage(taken[index]);
                }
            }
            // The whole messages among what has arrived.
            size_t at = 0;
            while (peer.incoming.size() - at >= 4)
            {
                uint32_t length = 0;
                for (int index = 0; index < 4; index++)
                {
                    length |= static_cast<uint32_t>(static_cast<unsigned char>(peer.incoming[at + static_cast<size_t>(index)]))
                              << (8 * index);
                }
                if (length > ((listenSocket != 0) ? kLongestToldAHost : kLongestMessageBytes))
                {
                    Lose(number, "what it said could not be read");
                    return;
                }
                if (peer.incoming.size() - at - 4 < length)
                {
                    break;
                }
                StoreRooms::Event message;
                message.kind = StoreRooms::Event::Kind::Message;
                message.peer = number;
                message.bytes = peer.incoming.substr(at + 4, length);
                events.push_back(std::move(message));
                at += 4 + static_cast<size_t>(length);
            }
            peer.incoming.erase(0, at);
        }

        void Flush(Peer& peer)
        {
            while (peer.isOnTheLine && peer.sentTo < peer.outgoing.size())
            {
                const size_t piece = std::min(peer.outgoing.size() - peer.sentTo, kPieceBytes);
                const int32_t result = functions.send(sockets, peer.connection, peer.outgoing.data() + peer.sentTo,
                                                      static_cast<uint32_t>(piece), SendReliableAtOnce, nullptr);
                if (result != ResultOk)
                {
                    // Steam holds as much as it takes; or the line is gone,
                    // which its status says.
                    break;
                }
                peer.sentTo += piece;
                peer.handed += static_cast<int64_t>(piece);
            }
            if (peer.sentTo >= peer.outgoing.size())
            {
                peer.outgoing.clear();
                peer.sentTo = 0;
            }
            else if (peer.sentTo > (size_t(8) << 20))
            {
                peer.outgoing.erase(0, peer.sentTo);
                peer.sentTo = 0;
            }
        }

        // Faster while more waits than goes and it arrives as fast as it goes,
        // slower, to what does arrive, when it does not: Steam sends at the rate
        // it is given and finds none itself. Told by what the other end has
        // acknowledged, over half a second in which there was always more to
        // send; the quality Steam names is that of what comes from there.
        void MoveRate(Peer& peer, const Clock::time_point& now)
        {
            if (!peer.isOnTheLine || now < peer.lookAgainAt)
            {
                return;
            }
            ConnectionStatus status;
            std::memset(&status, 0, sizeof(status));
            if (functions.connectionStatus(sockets, peer.connection, &status, 0, nullptr) != ResultOk)
            {
                return;
            }
            const int64_t arrived = peer.handed - status.pendingReliable - status.sentUnacknowledged;
            const int64_t arrivedSince = arrived - peer.arrived;
            const double seconds = std::chrono::duration<double>(now - peer.lookedAt).count();
            const bool isFull = status.pendingReliable > peer.rate / 8;
            const bool isTold = peer.wasFull && isFull;
            peer.arrived = arrived;
            peer.lookedAt = now;
            peer.lookAgainAt = now + kRateEvery;
            peer.wasFull = isFull;
            if (!isTold)
            {
                return;
            }
            const double arrives = static_cast<double>(std::max<int64_t>(arrivedSince, 0)) / std::max(seconds, 0.001);
            const double share = arrives / static_cast<double>(peer.rate);
            int rate = peer.rate;
            if (share < kTooFastShare)
            {
                rate = std::clamp(static_cast<int>(arrives), kLeastRate, peer.rate);
                peer.bears = rate;
            }
            else if (share > kAllArrivesShare)
            {
                // By steps of a half until the line was once found full, and by
                // small ones from there.
                const bool isNearFull = peer.bears != 0 && peer.rate / 2 * 3 > peer.bears;
                rate = std::min(isNearFull ? peer.rate / 100 * 108 : peer.rate / 2 * 3, kMostRate);
            }
            if (rate != peer.rate)
            {
                peer.rate = rate;
                functions.setConnectionConfig(networkingUtils, peer.connection, ConfigSendRateMin, rate);
                functions.setConnectionConfig(networkingUtils, peer.connection, ConfigSendRateMax, rate);
                // What is on its way went at the rate before.
                peer.wasFull = false;
                peer.lookAgainAt = now + std::chrono::milliseconds(std::clamp(2 * status.ping, 50, 1000));
            }
        }

        Functions functions;
        void* friends = nullptr;
        void* utils = nullptr;
        void* matchmaking = nullptr;
        void* sockets = nullptr;
        void* networkingUtils = nullptr;
        uint64_t ownId = 0;
        uint64_t askedInto = 0;
        StoreRooms::Hosting hosting = StoreRooms::Hosting::None;
        // What Steam was asked last, a lobby made or entered.
        uint64_t waitedCall = 0;
        uint64_t lobby = 0;
        // The room gone into, from the asking on.
        uint64_t joiningRoom = 0;
        int mostMembers = 0;
        Clock::time_point askAgainAt;
        uint32_t listenSocket = 0;
        std::vector<Peer> peers;
        std::vector<AtTheDoor> door;
        std::vector<StoreRooms::Event> events;
    };

    std::unique_ptr<Rooms> g_rooms;
}

bool SteamRooms::Start(void* (*find)(const char* name))
{
    Functions found;
    std::string missing;
    if (!FindFunctions(find, found, missing))
    {
        LogService::Log("[Steam] steam_api64.dll has no " + missing + ": friends' rooms do not go over Steam.");
        return false;
    }
    std::unique_ptr<Rooms> rooms = std::make_unique<Rooms>(found);
    if (!rooms->IsWhole())
    {
        LogService::Log("[Steam] Steam gave no friends, lobbies or lines: friends' rooms do not go over it.");
        return false;
    }
    g_rooms = std::move(rooms);
    StoreRooms::SetPlatform(g_rooms.get());
    return true;
}

void SteamRooms::Stop()
{
    if (g_rooms != nullptr)
    {
        g_rooms->Leave();
        StoreRooms::SetPlatform(nullptr);
        g_rooms.reset();
    }
}

void SteamRooms::TakeCallback(int32_t callback, const void* parameter, int32_t size)
{
    if (g_rooms != nullptr)
    {
        g_rooms->TakeCallback(callback, parameter, size);
    }
}

void SteamRooms::TakeAnswer(uint64_t call, int32_t callback, const void* parameter, int32_t size, bool isFailed)
{
    if (g_rooms != nullptr)
    {
        g_rooms->TakeAnswer(call, callback, parameter, size, isFailed);
    }
}
