#include "SteamPlatform.h"

#include "SteamRooms.h"
#include "SteamShapes.h"

#include "Contexts/Services/LogService.h"
#include "Contexts/Services/PlatformService.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/StoreAchievements.h"

#include <cstdlib>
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
#ifdef _WIN32
    // Steam's flat C functions (steam_api.h, steam_api_common.h), by the
    // shapes the SDK declares: SteamAPI_InitFlat writes its reason into a
    // SteamErrMsg, 1,024 characters, and answers an ESteamAPIInitResult, 0
    // for OK.
    using InitFlatFunction = int (*)(char* errorMessage);
    using RestartAppIfNecessaryFunction = bool (*)(uint32_t appId);
    using RunCallbacksFunction = void (*)();
    using ShutdownFunction = void (*)();
    // The user's stats (isteamuserstats.h): the interface, then what is asked
    // of it, its pointer first.
    using UserStatsFunction = void* (*)();
    using GetAchievementFunction = bool (*)(void* userStats, const char* name, bool* outIsAchieved);
    using SetAchievementFunction = bool (*)(void* userStats, const char* name);
    using StoreStatsFunction = bool (*)(void* userStats);
    // The app itself (isteamapps.h).
    using AppsFunction = void* (*)();
    using GameLanguageFunction = const char* (*)(void* apps);

    constexpr size_t SteamErrorMessageLength = 1024;

    HMODULE g_library = nullptr;
    bool g_isLibraryTried = false;
    InitFlatFunction g_initFlat = nullptr;
    RestartAppIfNecessaryFunction g_restartAppIfNecessary = nullptr;
    RunCallbacksFunction g_runCallbacks = nullptr;
    ShutdownFunction g_shutdown = nullptr;
    UserStatsFunction g_userStats = nullptr;
    GetAchievementFunction g_getAchievement = nullptr;
    SetAchievementFunction g_setAchievement = nullptr;
    StoreStatsFunction g_storeStats = nullptr;
    AppsFunction g_apps = nullptr;
    GameLanguageFunction g_gameLanguage = nullptr;
    SteamShapes::InterfaceFunction g_user = nullptr;
    SteamShapes::GetSteamIdFunction g_getSteamId = nullptr;

    // What Steam has to say taken one by one (steam_api.h's "manual
    // dispatch"), in place of SteamAPI_RunCallbacks, which hands it to the
    // SDK's own C++ classes: the rooms need it. Taken so only while they run.
    SteamShapes::PipeFunction g_pipe = nullptr;
    SteamShapes::DispatchInitFunction g_dispatchInit = nullptr;
    SteamShapes::RunFrameFunction g_runFrame = nullptr;
    SteamShapes::NextCallbackFunction g_nextCallback = nullptr;
    SteamShapes::FreeLastCallbackFunction g_freeLastCallback = nullptr;
    SteamShapes::CallResultFunction g_callResult = nullptr;
    bool g_isDispatchedHere = false;
#endif
    bool g_isRunning = false;

#ifdef _WIN32
    // steam_api64.dll beside the player's executable, and nowhere else: a
    // copy elsewhere on the PATH is not the one this game shipped.
    bool LoadLibraryOnce()
    {
        if (g_isLibraryTried)
        {
            return g_library != nullptr;
        }
        g_isLibraryTried = true;

        wchar_t executablePath[MAX_PATH];
        DWORD length = GetModuleFileNameW(nullptr, executablePath, MAX_PATH);
        if (length == 0 || length >= MAX_PATH)
        {
            LogService::Log("[Steam] Could not read the player's own path; Steam is not used.");
            return false;
        }
        std::wstring libraryPath(executablePath, length);
        size_t lastSeparator = libraryPath.find_last_of(L"\\/");
        libraryPath = libraryPath.substr(0, lastSeparator + 1) + L"steam_api64.dll";

        g_library = LoadLibraryExW(libraryPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (g_library == nullptr)
        {
            LogService::Log("[Steam] No steam_api64.dll beside the player (error " + std::to_string(GetLastError()) +
                            "); Steam is not used.");
            return false;
        }
        g_initFlat = reinterpret_cast<InitFlatFunction>(GetProcAddress(g_library, "SteamAPI_InitFlat"));
        g_restartAppIfNecessary =
            reinterpret_cast<RestartAppIfNecessaryFunction>(GetProcAddress(g_library, "SteamAPI_RestartAppIfNecessary"));
        g_runCallbacks = reinterpret_cast<RunCallbacksFunction>(GetProcAddress(g_library, "SteamAPI_RunCallbacks"));
        g_shutdown = reinterpret_cast<ShutdownFunction>(GetProcAddress(g_library, "SteamAPI_Shutdown"));
        if (g_initFlat == nullptr || g_restartAppIfNecessary == nullptr || g_runCallbacks == nullptr ||
            g_shutdown == nullptr)
        {
            LogService::Log("[Steam] steam_api64.dll lacks a function this player calls (an SDK older than 1.59?); "
                            "Steam is not used.");
            FreeLibrary(g_library);
            g_library = nullptr;
            return false;
        }
        g_userStats = reinterpret_cast<UserStatsFunction>(GetProcAddress(g_library, "SteamAPI_SteamUserStats_v013"));
        g_getAchievement = reinterpret_cast<GetAchievementFunction>(
            GetProcAddress(g_library, "SteamAPI_ISteamUserStats_GetAchievement"));
        g_setAchievement = reinterpret_cast<SetAchievementFunction>(
            GetProcAddress(g_library, "SteamAPI_ISteamUserStats_SetAchievement"));
        g_storeStats =
            reinterpret_cast<StoreStatsFunction>(GetProcAddress(g_library, "SteamAPI_ISteamUserStats_StoreStats"));
        if (g_userStats == nullptr || g_getAchievement == nullptr || g_setAchievement == nullptr ||
            g_storeStats == nullptr)
        {
            LogService::Log("[Steam] steam_api64.dll has no user stats of the kind this player asks for: no "
                            "achievement is given on Steam.");
            g_userStats = nullptr;
        }
        g_apps = reinterpret_cast<AppsFunction>(GetProcAddress(g_library, "SteamAPI_SteamApps_v009"));
        g_gameLanguage = reinterpret_cast<GameLanguageFunction>(
            GetProcAddress(g_library, "SteamAPI_ISteamApps_GetCurrentGameLanguage"));
        g_user = reinterpret_cast<SteamShapes::InterfaceFunction>(GetProcAddress(g_library, "SteamAPI_SteamUser_v023"));
        g_getSteamId = reinterpret_cast<SteamShapes::GetSteamIdFunction>(
            GetProcAddress(g_library, "SteamAPI_ISteamUser_GetSteamID"));
        return true;
    }

    // The language the user chose for this game in Steam, or Steam's own
    // where they chose none, told to the runtime as the tag it is known by
    // elsewhere: Steam has names of its own ("koreana", "brazilian"). One not
    // named here is left to the system.
    void TellLanguage()
    {
        struct NamedLanguage
        {
            const char* steamName;
            const char* tag;
        };
        static const NamedLanguage kLanguages[] = {
            {"english", "en"},      {"arabic", "ar"},      {"bulgarian", "bg"},  {"schinese", "zh-CN"},
            {"tchinese", "zh-TW"},  {"czech", "cs"},       {"danish", "da"},     {"dutch", "nl"},
            {"finnish", "fi"},      {"french", "fr"},      {"german", "de"},     {"greek", "el"},
            {"hungarian", "hu"},    {"indonesian", "id"},  {"italian", "it"},    {"japanese", "ja"},
            {"koreana", "ko"},      {"norwegian", "no"},   {"polish", "pl"},     {"portuguese", "pt-PT"},
            {"brazilian", "pt-BR"}, {"romanian", "ro"},    {"russian", "ru"},    {"spanish", "es-ES"},
            {"latam", "es-419"},    {"swedish", "sv"},     {"thai", "th"},       {"turkish", "tr"},
            {"ukrainian", "uk"},    {"vietnamese", "vi"}};
        void* apps = (g_apps != nullptr) ? g_apps() : nullptr;
        const char* said = (apps != nullptr && g_gameLanguage != nullptr) ? g_gameLanguage(apps) : nullptr;
        const std::string name = (said != nullptr) ? said : "";
        for (const NamedLanguage& language : kLanguages)
        {
            if (name == language.steamName)
            {
                PlatformService::SetStoreLanguage(language.tag);
                LogService::Log("[Steam] The game's language there: " + name + " (" + language.tag + ").");
                return;
            }
        }
        LogService::Log("[Steam] No language of the game's known there (\"" + name + "\"): the system's is used.");
    }

    // Each achievement the game gave, set where the user has it not yet, and
    // all of them stored at once: the store is what shows it and keeps it.
    void GiveAchievements()
    {
        void* userStats = (g_userStats != nullptr) ? g_userStats() : nullptr;
        if (userStats == nullptr)
        {
            return;
        }
        bool isAnySet = false;
        for (const std::string& id : StoreAchievements::TakeGiven())
        {
            bool isAchieved = false;
            if (!g_getAchievement(userStats, id.c_str(), &isAchieved))
            {
                LogService::Log("[Steam] The app has no achievement published as " + id + ".");
                continue;
            }
            if (!isAchieved)
            {
                isAnySet = g_setAchievement(userStats, id.c_str()) || isAnySet;
                LogService::Log("[Steam] Achievement " + id + " given.");
            }
        }
        if (isAnySet && !g_storeStats(userStats))
        {
            LogService::Log("[Steam] The achievements could not be stored; they are given again at the next start.");
        }
    }

    void* FindInLibrary(const char* name)
    {
        return reinterpret_cast<void*>(GetProcAddress(g_library, name));
    }

    // The rooms, where the library has all they ask; else the callbacks go on
    // being run as they were.
    void StartRooms()
    {
        g_pipe = reinterpret_cast<SteamShapes::PipeFunction>(FindInLibrary("SteamAPI_GetHSteamPipe"));
        g_dispatchInit =
            reinterpret_cast<SteamShapes::DispatchInitFunction>(FindInLibrary("SteamAPI_ManualDispatch_Init"));
        g_runFrame = reinterpret_cast<SteamShapes::RunFrameFunction>(FindInLibrary("SteamAPI_ManualDispatch_RunFrame"));
        g_nextCallback = reinterpret_cast<SteamShapes::NextCallbackFunction>(
            FindInLibrary("SteamAPI_ManualDispatch_GetNextCallback"));
        g_freeLastCallback = reinterpret_cast<SteamShapes::FreeLastCallbackFunction>(
            FindInLibrary("SteamAPI_ManualDispatch_FreeLastCallback"));
        g_callResult = reinterpret_cast<SteamShapes::CallResultFunction>(
            FindInLibrary("SteamAPI_ManualDispatch_GetAPICallResult"));
        if (g_pipe == nullptr || g_dispatchInit == nullptr || g_runFrame == nullptr || g_nextCallback == nullptr ||
            g_freeLastCallback == nullptr || g_callResult == nullptr || !SteamRooms::Start(&FindInLibrary))
        {
            return;
        }
        g_dispatchInit();
        g_isDispatchedHere = true;
    }

    void DispatchCallbacks()
    {
        const int32_t pipe = g_pipe();
        g_runFrame(pipe);
        SteamShapes::CallbackMessage message = {};
        while (g_nextCallback(pipe, &message))
        {
            if (message.callback == SteamShapes::CallCompleted::Id)
            {
                const SteamShapes::CallCompleted completed =
                    *reinterpret_cast<const SteamShapes::CallCompleted*>(message.parameter);
                // Whole eights, so that what is written there lies as it must.
                std::vector<uint64_t> answer(completed.parameterSize / sizeof(uint64_t) + 1);
                bool isFailed = false;
                if (g_callResult(pipe, completed.call, answer.data(), static_cast<int>(completed.parameterSize),
                                 completed.callback, &isFailed))
                {
                    SteamRooms::TakeAnswer(completed.call, completed.callback, answer.data(),
                                           static_cast<int32_t>(completed.parameterSize), isFailed);
                }
            }
            else
            {
                SteamRooms::TakeCallback(message.callback, message.parameter, message.parameterSize);
            }
            g_freeLastCallback(pipe);
        }
    }

    std::string InitResultName(int result)
    {
        switch (result)
        {
        case 1:
            return "failed";
        case 2:
            return "no Steam client running";
        case 3:
            return "the Steam client is out of date";
        default:
            return "result " + std::to_string(result);
        }
    }
#endif
}

uint32_t SteamPlatform::ReadAppId(const nlohmann::json& manifest)
{
    if (!manifest.is_object() || !manifest.contains("steamAppId"))
    {
        return 0;
    }
    const nlohmann::json& value = manifest["steamAppId"];
    if (value.is_number_unsigned() || (value.is_number_integer() && value.get<int64_t>() > 0))
    {
        int64_t appId = value.get<int64_t>();
        return appId > 0 && appId <= 0xFFFFFFFFLL ? static_cast<uint32_t>(appId) : 0;
    }
    if (value.is_string())
    {
        const std::string text = value.get<std::string>();
        if (!text.empty() && text.find_first_not_of("0123456789") == std::string::npos && text.size() <= 10)
        {
            unsigned long long appId = std::stoull(text);
            return appId > 0 && appId <= 0xFFFFFFFFULL ? static_cast<uint32_t>(appId) : 0;
        }
    }
    LogService::Log("[Steam] The manifest's steamAppId is not a whole number; Steam is not used.");
    return 0;
}

bool SteamPlatform::RestartThroughSteamIfNeeded(uint32_t appId)
{
#ifdef _WIN32
    if (appId == 0 || IsDevelopmentRuntime())
    {
        return false;
    }
    const char* restart = std::getenv("GHOST_STEAM_RESTART");
    if (restart != nullptr && std::string(restart) == "0")
    {
        LogService::Log("[Steam] GHOST_STEAM_RESTART=0: not asking Steam to start this game.");
        return false;
    }
    if (!LoadLibraryOnce())
    {
        return false;
    }
    if (g_restartAppIfNecessary(appId))
    {
        LogService::Log("[Steam] Started outside Steam: Steam starts app " + std::to_string(appId) +
                        " itself, and this process ends.");
        return true;
    }
    return false;
#else
    (void)appId;
    return false;
#endif
}

bool SteamPlatform::Start(uint32_t appId)
{
#ifdef _WIN32
    if (appId == 0 || g_isRunning)
    {
        return g_isRunning;
    }
    if (!LoadLibraryOnce())
    {
        return false;
    }
    // Steam tells a player it starts its app, by the environment. A
    // development player the editor or an agent started has not been told: it
    // says the manifest's itself, as a steam_appid.txt would, so it can be
    // tried against the Steam client running on this machine. One that Steam
    // started keeps the app Steam gave it, which need not be the manifest's: a
    // team's development build may be an app of its own (a Playtest).
    const char* appIdFromSteam = std::getenv("SteamAppId");
    const bool isToldByEnvironment = appIdFromSteam != nullptr && appIdFromSteam[0] != '\0';
    if (IsDevelopmentRuntime() && isToldByEnvironment)
    {
        const unsigned long toldAppId = std::strtoul(appIdFromSteam, nullptr, 10);
        if (toldAppId != 0)
        {
            appId = static_cast<uint32_t>(toldAppId);
        }
    }
    else if (IsDevelopmentRuntime())
    {
        const std::string appIdText = std::to_string(appId);
        SetEnvironmentVariableA("SteamAppId", appIdText.c_str());
        SetEnvironmentVariableA("SteamGameId", appIdText.c_str());
    }
    char errorMessage[SteamErrorMessageLength] = {};
    int result = g_initFlat(errorMessage);
    if (result != 0)
    {
        std::string reason = errorMessage[0] != '\0' ? std::string(errorMessage) : InitResultName(result);
        while (!reason.empty() && (reason.back() == '.' || reason.back() == ' '))
        {
            reason.pop_back();
        }
        LogService::Log("[Steam] Could not connect to Steam for app " + std::to_string(appId) + ": " + reason +
                        ". The game runs without it.");
        return false;
    }
    g_isRunning = true;
    LogService::Log("[Steam] Connected to Steam for app " + std::to_string(appId) + ".");
    TellLanguage();
    StartRooms();
    return true;
#else
    (void)appId;
    return false;
#endif
}

void SteamPlatform::RunCallbacks()
{
#ifdef _WIN32
    if (g_isRunning)
    {
        if (g_isDispatchedHere)
        {
            DispatchCallbacks();
        }
        else
        {
            g_runCallbacks();
        }
        GiveAchievements();
    }
#endif
}

void SteamPlatform::Shutdown()
{
#ifdef _WIN32
    if (g_isRunning)
    {
        SteamRooms::Stop();
        g_isDispatchedHere = false;
        g_shutdown();
        g_isRunning = false;
        LogService::Log("[Steam] Let go of Steam.");
    }
#endif
}

bool SteamPlatform::IsRunning()
{
    return g_isRunning;
}

uint32_t SteamPlatform::AccountId()
{
#ifdef _WIN32
    if (g_isRunning && g_user != nullptr && g_getSteamId != nullptr)
    {
        void* user = g_user();
        return user != nullptr ? static_cast<uint32_t>(g_getSteamId(user) & 0xFFFFFFFFull) : 0;
    }
#endif
    return 0;
}
