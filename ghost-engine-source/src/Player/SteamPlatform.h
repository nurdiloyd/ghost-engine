#pragma once

#include <cstdint>

#include <nlohmann/json.hpp>

// Steam, for a game whose manifest names its Steam app (sands-engine.md E12):
//
//     "steamAppId": 4835480
//
// The player then opens Steam's own library, steam_api64.dll, which an export
// puts beside it (copied from the Steamworks SDK by the engine's build), and
// asks no header of the SDK's: the four functions it calls are Steam's flat C
// ones, found by name. A game that names no app, an export without the
// library, a machine without Steam: the player runs as it always has, and the
// log says why Steam is not there. The achievements' four functions are asked
// for apart: a library without them leaves the achievements out and nothing
// else. The language the user chose for the game in Steam is asked once, as it
// starts, and told to the runtime (PlatformService::SetStoreLanguage). An
// achievement is one published for the app in Steamworks under the id
// the game says; one that is not is named in the log once. The rooms a game
// opens to its player's friends (StoreRooms) are SteamRooms', by another few
// dozen, with the same care.
//
// A shipping player started outside Steam asks Steam to start it instead and
// ends (RestartThroughSteamIfNeeded), as Valve asks of a game sold on Steam. A
// development player never does: run_export and the editor start it
// themselves, and it tells Steam its app by the environment, as a
// steam_appid.txt beside it would. One that Steam started, as a team's own app
// (a Playtest), stays the app Steam says it is.
//
// Every call is the main thread's. Windows only; elsewhere each does nothing.
namespace SteamPlatform
{
    // The app the manifest names, or 0 where it names none or names it badly.
    uint32_t ReadAppId(const nlohmann::json& manifest);

    // True when Steam is starting this game itself, so this process ends
    // now. Asked once, before the window is shown. False for a development
    // runtime, without the library, or where GHOST_STEAM_RESTART=0.
    bool RestartThroughSteamIfNeeded(uint32_t appId);

    // Connects to the Steam client. False, with the reason logged, where it
    // cannot: no library, no Steam running, the user not owning the app.
    bool Start(uint32_t appId);

    // Steam's callbacks, the rooms' among them, and what keeps its overlay and
    // presence up to date; and the achievements the game gave since (StoreAchievements), each set
    // on the user's stats where they have it not and stored together: once a
    // frame. Nothing before Start or after Shutdown.
    void RunCallbacks();

    // Lets go of Steam, after the game has saved. Safe when never started.
    void Shutdown();

    bool IsRunning();

    // The number of the account that plays (Steam's AccountID, the low half of
    // its SteamID), or 0 where Steam is not running or does not say. It tells
    // who somebody is: never logged.
    uint32_t AccountId();
}
