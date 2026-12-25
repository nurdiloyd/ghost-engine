#include "PlatformService.h"
#include "Infrastructure/ExecutablePath.h"
#include <string>
#include <filesystem>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace
{
    std::string g_storeLanguage;
}

PlatformService::PlatformService() {
    SetupWorkingDirectory();
}

PlatformService::~PlatformService() {
}

void PlatformService::Bind() {
}

void PlatformService::Update() {
}

void PlatformService::Shutdown() {
}

void PlatformService::SetupWorkingDirectory() {
#ifdef __APPLE__
    // Fix working directory using runtime executable path instead of compile-time __FILE__
    std::filesystem::path executablePath = ExecutablePath();
    if (!executablePath.empty()) {
        // path is: .../GhostEngine.app/Contents/MacOS/GhostEngine
        // We need to resolve to the directory containing the .app bundle
        std::string exeStr = executablePath.string();
        size_t appPos = exeStr.find(".app/Contents/MacOS");
        if (appPos != std::string::npos) {
            std::string resDir = exeStr.substr(0, appPos) + ".app/Contents/Resources";
            // Ensure Resources directory exists
            std::filesystem::create_directories(resDir);
            chdir(resDir.c_str());
        }
    }
#elif defined(_WIN32)
    // The application is a folder: the executable at its top and what the
    // macOS bundle keeps in Contents/Resources in Resources/ beside it
    // (windows-port.md D3). Every relative asset path, and
    // Constants::BundleModulesDir's ../PlugIns, is read from there.
    std::filesystem::path executablePath = ExecutablePath();
    if (!executablePath.empty())
    {
        std::filesystem::path resourcesDirectory = executablePath.parent_path() / "Resources";
        std::error_code error;
        std::filesystem::create_directories(resourcesDirectory, error);
        std::filesystem::current_path(resourcesDirectory, error);
    }
#endif
}

void PlatformService::SetStoreLanguage(const std::string& language)
{
    g_storeLanguage = language;
}

std::string PlatformService::PreferredLanguage()
{
    if (!g_storeLanguage.empty())
    {
        return g_storeLanguage;
    }
#ifdef __APPLE__
    // The first of the languages in System Settings' order.
    std::string language;
    CFArrayRef languages = CFLocaleCopyPreferredLanguages();
    if (languages != nullptr)
    {
        if (CFArrayGetCount(languages) > 0)
        {
            CFStringRef first = static_cast<CFStringRef>(CFArrayGetValueAtIndex(languages, 0));
            char text[64] = {};
            if (CFStringGetCString(first, text, sizeof(text), kCFStringEncodingUTF8))
            {
                language = text;
            }
        }
        CFRelease(languages);
    }
    return language.empty() ? std::string("en") : language;
#elif defined(_WIN32)
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) == 0)
    {
        return "en";
    }
    std::string language;
    for (const wchar_t* character = name; *character != 0; character++)
    {
        language += (*character < 128) ? static_cast<char>(*character) : '?';
    }
    return language;
#else
    return "en";
#endif
}
