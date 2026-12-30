// Compares src/Player/SteamShapes.h, which the player is built with, with the
// Steamworks SDK's own headers: every size, place, number and function. It
// compiles or it does not; build.py compiles it when the SDK is there.
#include "SteamShapes.h"

#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"

#include <cstddef>
#include <type_traits>

namespace shapes = SteamShapes;

#define SAME_SIZE(mine, theirs) static_assert(sizeof(shapes::mine) == sizeof(theirs), #mine " is as large as " #theirs)
#define SAME_PLACE(mine, myField, theirs, theirField)                                                                  \
    static_assert(offsetof(shapes::mine, myField) == offsetof(theirs, theirField), #mine "'s " #myField " lies where " #theirs "'s does")

SAME_SIZE(CallbackMessage, CallbackMsg_t);
SAME_PLACE(CallbackMessage, callback, CallbackMsg_t, m_iCallback);
SAME_PLACE(CallbackMessage, parameter, CallbackMsg_t, m_pubParam);
SAME_PLACE(CallbackMessage, parameterSize, CallbackMsg_t, m_cubParam);

SAME_SIZE(CallCompleted, SteamAPICallCompleted_t);
SAME_PLACE(CallCompleted, call, SteamAPICallCompleted_t, m_hAsyncCall);
SAME_PLACE(CallCompleted, callback, SteamAPICallCompleted_t, m_iCallback);
SAME_PLACE(CallCompleted, parameterSize, SteamAPICallCompleted_t, m_cubParam);
static_assert(shapes::CallCompleted::Id == SteamAPICallCompleted_t::k_iCallback);

SAME_SIZE(LobbyCreated, LobbyCreated_t);
SAME_PLACE(LobbyCreated, result, LobbyCreated_t, m_eResult);
SAME_PLACE(LobbyCreated, lobby, LobbyCreated_t, m_ulSteamIDLobby);
static_assert(shapes::LobbyCreated::Id == LobbyCreated_t::k_iCallback);

SAME_SIZE(LobbyEntered, LobbyEnter_t);
SAME_PLACE(LobbyEntered, lobby, LobbyEnter_t, m_ulSteamIDLobby);
SAME_PLACE(LobbyEntered, response, LobbyEnter_t, m_EChatRoomEnterResponse);
static_assert(shapes::LobbyEntered::Id == LobbyEnter_t::k_iCallback);

SAME_SIZE(LobbyJoinRequested, GameLobbyJoinRequested_t);
SAME_PLACE(LobbyJoinRequested, lobby, GameLobbyJoinRequested_t, m_steamIDLobby);
SAME_PLACE(LobbyJoinRequested, friendAsking, GameLobbyJoinRequested_t, m_steamIDFriend);
static_assert(shapes::LobbyJoinRequested::Id == GameLobbyJoinRequested_t::k_iCallback);

SAME_SIZE(Identity, SteamNetworkingIdentity);
SAME_PLACE(Identity, type, SteamNetworkingIdentity, m_eType);
SAME_PLACE(Identity, size, SteamNetworkingIdentity, m_cbSize);
SAME_PLACE(Identity, steamId, SteamNetworkingIdentity, m_steamID64);
static_assert(shapes::Identity::SteamIdType == k_ESteamNetworkingIdentityType_SteamID);
SAME_SIZE(IpAddress, SteamNetworkingIPAddr);

SAME_SIZE(ConnectionInfo, SteamNetConnectionInfo_t);
SAME_PLACE(ConnectionInfo, remote, SteamNetConnectionInfo_t, m_identityRemote);
SAME_PLACE(ConnectionInfo, listenSocket, SteamNetConnectionInfo_t, m_hListenSocket);
SAME_PLACE(ConnectionInfo, state, SteamNetConnectionInfo_t, m_eState);
SAME_PLACE(ConnectionInfo, endReason, SteamNetConnectionInfo_t, m_eEndReason);
SAME_PLACE(ConnectionInfo, endDebug, SteamNetConnectionInfo_t, m_szEndDebug);

SAME_SIZE(ConnectionStatusChanged, SteamNetConnectionStatusChangedCallback_t);
SAME_PLACE(ConnectionStatusChanged, connection, SteamNetConnectionStatusChangedCallback_t, m_hConn);
SAME_PLACE(ConnectionStatusChanged, info, SteamNetConnectionStatusChangedCallback_t, m_info);
SAME_PLACE(ConnectionStatusChanged, oldState, SteamNetConnectionStatusChangedCallback_t, m_eOldState);
static_assert(shapes::ConnectionStatusChanged::Id == SteamNetConnectionStatusChangedCallback_t::k_iCallback);

SAME_SIZE(ConnectionStatus, SteamNetConnectionRealTimeStatus_t);
SAME_PLACE(ConnectionStatus, qualityHere, SteamNetConnectionRealTimeStatus_t, m_flConnectionQualityLocal);
SAME_PLACE(ConnectionStatus, ping, SteamNetConnectionRealTimeStatus_t, m_nPing);
SAME_PLACE(ConnectionStatus, pendingReliable, SteamNetConnectionRealTimeStatus_t, m_cbPendingReliable);
SAME_PLACE(ConnectionStatus, sentUnacknowledged, SteamNetConnectionRealTimeStatus_t, m_cbSentUnackedReliable);

// Its destructor is its own, so it is read through one that has none.
struct OpenMessage : SteamNetworkingMessage_t
{
};
SAME_SIZE(Message, OpenMessage);
SAME_PLACE(Message, data, SteamNetworkingMessage_t, m_pData);
SAME_PLACE(Message, size, SteamNetworkingMessage_t, m_cbSize);
SAME_PLACE(Message, connection, SteamNetworkingMessage_t, m_conn);
SAME_PLACE(Message, release, SteamNetworkingMessage_t, m_pfnRelease);

static_assert(shapes::ResultOk == k_EResultOK && shapes::ResultLimitExceeded == k_EResultLimitExceeded);
static_assert(shapes::LobbyFriendsOnly == k_ELobbyTypeFriendsOnly);
static_assert(shapes::EnteredLobby == k_EChatRoomEnterResponseSuccess);
static_assert(shapes::RegularFriend == k_EFriendFlagImmediate);
static_assert(shapes::StateConnecting == k_ESteamNetworkingConnectionState_Connecting);
static_assert(shapes::StateFindingRoute == k_ESteamNetworkingConnectionState_FindingRoute);
static_assert(shapes::StateConnected == k_ESteamNetworkingConnectionState_Connected);
static_assert(shapes::StateClosedByPeer == k_ESteamNetworkingConnectionState_ClosedByPeer);
static_assert(shapes::StateProblemHere == k_ESteamNetworkingConnectionState_ProblemDetectedLocally);
static_assert(shapes::SendReliableAtOnce == k_nSteamNetworkingSend_ReliableNoNagle);
static_assert(shapes::SendReliable == k_nSteamNetworkingSend_Reliable);
static_assert(shapes::SendUnreliableNoDelay == k_nSteamNetworkingSend_UnreliableNoDelay);
static_assert(shapes::EndedByTheGame == k_ESteamNetConnectionEnd_App_Generic);
static_assert(shapes::ConfigSendBufferSize == k_ESteamNetworkingConfig_SendBufferSize);
static_assert(shapes::ConfigSendRateMin == k_ESteamNetworkingConfig_SendRateMin);
static_assert(shapes::ConfigSendRateMax == k_ESteamNetworkingConfig_SendRateMax);
static_assert(shapes::ConfigTimeoutInitial == k_ESteamNetworkingConfig_TimeoutInitial);
static_assert(shapes::MostMessageBytes == k_cbMaxSteamNetworkingSocketsMessageSizeSend);

// A function's type with every pointer and reference one pointer, every
// enumeration its number and every handle its size: what a call passes.
template <typename Type, bool IsEnum = std::is_enum_v<Type>>
struct Passed
{
    using type = Type;
};
template <typename Type>
struct Passed<Type, true>
{
    using type = std::underlying_type_t<Type>;
};
template <typename Type>
struct Passed<Type*, false>
{
    using type = void*;
};
template <typename Type>
struct Passed<Type&, false>
{
    using type = void*;
};
template <size_t Size, bool IsSigned>
struct Number;
template <> struct Number<1, true> { using type = signed char; };
template <> struct Number<1, false> { using type = unsigned char; };
template <> struct Number<2, true> { using type = short; };
template <> struct Number<2, false> { using type = unsigned short; };
template <> struct Number<4, true> { using type = int; };
template <> struct Number<4, false> { using type = unsigned int; };
template <> struct Number<8, true> { using type = long long; };
template <> struct Number<8, false> { using type = unsigned long long; };
template <typename Type>
constexpr auto AsPassed()
{
    using Plain = typename Passed<std::remove_cv_t<Type>>::type;
    if constexpr (std::is_void_v<Plain> || std::is_pointer_v<Plain> || std::is_same_v<Plain, bool>)
    {
        return std::type_identity<Plain>();
    }
    else
    {
        return std::type_identity<typename Number<sizeof(Plain), std::is_signed_v<Plain>>::type>();
    }
}
template <typename Type>
using PassedAs = typename decltype(AsPassed<Type>())::type;
template <typename Function>
struct Call;
template <typename Result, typename... Arguments>
struct Call<Result (*)(Arguments...)>
{
    using type = PassedAs<Result> (*)(PassedAs<Arguments>...);
};
#define SAME_CALL(mine, theirs)                                                                                        \
    static_assert(std::is_same_v<typename Call<shapes::mine>::type, typename Call<decltype(&theirs)>::type>,           \
                  #mine " calls " #theirs)

SAME_CALL(InterfaceFunction, SteamAPI_SteamUser_v023);
SAME_CALL(InterfaceFunction, SteamAPI_SteamFriends_v018);
SAME_CALL(InterfaceFunction, SteamAPI_SteamUtils_v011);
SAME_CALL(InterfaceFunction, SteamAPI_SteamMatchmaking_v009);
SAME_CALL(InterfaceFunction, SteamAPI_SteamNetworkingSockets_SteamAPI_v013);
SAME_CALL(InterfaceFunction, SteamAPI_SteamNetworkingUtils_SteamAPI_v004);
SAME_CALL(PipeFunction, SteamAPI_GetHSteamPipe);
SAME_CALL(DispatchInitFunction, SteamAPI_ManualDispatch_Init);
SAME_CALL(RunFrameFunction, SteamAPI_ManualDispatch_RunFrame);
SAME_CALL(NextCallbackFunction, SteamAPI_ManualDispatch_GetNextCallback);
SAME_CALL(FreeLastCallbackFunction, SteamAPI_ManualDispatch_FreeLastCallback);
SAME_CALL(CallResultFunction, SteamAPI_ManualDispatch_GetAPICallResult);
SAME_CALL(GetSteamIdFunction, SteamAPI_ISteamUser_GetSteamID);
SAME_CALL(PersonaNameFunction, SteamAPI_ISteamFriends_GetPersonaName);
SAME_CALL(FriendNameFunction, SteamAPI_ISteamFriends_GetFriendPersonaName);
SAME_CALL(HasFriendFunction, SteamAPI_ISteamFriends_HasFriend);
SAME_CALL(InviteDialogFunction, SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog);
SAME_CALL(IsOverlayEnabledFunction, SteamAPI_ISteamUtils_IsOverlayEnabled);
SAME_CALL(InterfaceFunction, SteamAPI_SteamApps_v009);
SAME_CALL(LaunchCommandLineFunction, SteamAPI_ISteamApps_GetLaunchCommandLine);
SAME_CALL(CreateLobbyFunction, SteamAPI_ISteamMatchmaking_CreateLobby);
SAME_CALL(JoinLobbyFunction, SteamAPI_ISteamMatchmaking_JoinLobby);
SAME_CALL(LeaveLobbyFunction, SteamAPI_ISteamMatchmaking_LeaveLobby);
SAME_CALL(SetLobbyDataFunction, SteamAPI_ISteamMatchmaking_SetLobbyData);
SAME_CALL(GetLobbyDataFunction, SteamAPI_ISteamMatchmaking_GetLobbyData);
SAME_CALL(SetLobbyJoinableFunction, SteamAPI_ISteamMatchmaking_SetLobbyJoinable);
SAME_CALL(GetLobbyOwnerFunction, SteamAPI_ISteamMatchmaking_GetLobbyOwner);
SAME_CALL(LobbyMemberCountFunction, SteamAPI_ISteamMatchmaking_GetNumLobbyMembers);
SAME_CALL(LobbyMemberFunction, SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex);
SAME_CALL(ListenP2PFunction, SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P);
SAME_CALL(ConnectP2PFunction, SteamAPI_ISteamNetworkingSockets_ConnectP2P);
SAME_CALL(AcceptFunction, SteamAPI_ISteamNetworkingSockets_AcceptConnection);
SAME_CALL(CloseConnectionFunction, SteamAPI_ISteamNetworkingSockets_CloseConnection);
SAME_CALL(CloseListenFunction, SteamAPI_ISteamNetworkingSockets_CloseListenSocket);
SAME_CALL(SendFunction, SteamAPI_ISteamNetworkingSockets_SendMessageToConnection);
SAME_CALL(ReceiveFunction, SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection);
SAME_CALL(ConnectionStatusFunction, SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus);
SAME_CALL(InitRelayFunction, SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess);
SAME_CALL(SetGlobalConfigFunction, SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32);
SAME_CALL(SetConnectionConfigFunction, SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueInt32);
SAME_CALL(ReleaseMessageFunction, SteamAPI_SteamNetworkingMessage_t_Release);
SAME_CALL(SetIdentityFunction, SteamAPI_SteamNetworkingIdentity_SetSteamID64);
