#include "Contexts/Editor/Services/UpdateService.h"

#include "Contexts/Services/LogService.h"

#import <Foundation/Foundation.h>
#import <Sparkle/Sparkle.h>

namespace
{
    std::string InfoString(NSString* key)
    {
        id value = [[NSBundle mainBundle] objectForInfoDictionaryKey:key];
        if (![value isKindOfClass:[NSString class]])
        {
            return std::string();
        }
        return std::string([(NSString*)value UTF8String]);
    }
}

void UpdateService::Bind()
{
    @autoreleasepool
    {
        // export.sh writes both or neither (auto-update.md D2).
        feedUrl = InfoString(@"SUFeedURL");
        if (feedUrl.empty() || InfoString(@"SUPublicEDKey").empty())
        {
            feedUrl.clear();
            unavailability = "This is not an exported build: its Info.plist names no update feed.";
            LogService::Log("[Updates] Off: " + unavailability);
            return;
        }

        // Started at once: Sparkle schedules its own checks from here, and
        // asks on the second launch whether to make them automatic (D5).
        SPUStandardUpdaterController* controller =
            [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES updaterDelegate:nil userDriverDelegate:nil];
        updaterController = (void*)controller;
        unavailability.clear();
        LogService::Log("[Updates] Sparkle reads " + feedUrl);
    }
}

void UpdateService::Shutdown()
{
    if (updaterController != nullptr)
    {
        [(SPUStandardUpdaterController*)updaterController release];
        updaterController = nullptr;
    }
}

bool UpdateService::CheckNow(std::string& outReason)
{
    if (updaterController == nullptr)
    {
        outReason = unavailability;
        return false;
    }

    SPUStandardUpdaterController* controller = (SPUStandardUpdaterController*)updaterController;
    if (![[controller updater] canCheckForUpdates])
    {
        outReason = "A check is already running.";
        return false;
    }

    [controller checkForUpdates:nil];
    LogService::Log("[Updates] Checking " + feedUrl);
    return true;
}
