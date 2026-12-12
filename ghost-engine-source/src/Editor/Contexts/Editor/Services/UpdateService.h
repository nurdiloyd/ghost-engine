#pragma once

#include "Contexts/IAppContextUnit.h"

#include <string>

// The editor finding a newer build of itself (auto-update.md): Sparkle on macOS
// reads the feed, asks, downloads, checks the archive against the developer's
// key, replaces the app and starts it again. It starts only in a bundle whose
// Info.plist names a feed (SUFeedURL) and that key (SUPublicEDKey), which
// export.sh writes (D2): a Debug bundle has neither, so it never replaces itself
// with a release. On Windows it never starts (UpdateServiceNone.cpp).
//
// Main thread only: Sparkle's windows are AppKit's, and its timers fire while
// GLFW polls events. Quitting for an update is GLFW's: Sparkle asks the
// application to terminate, GLFW turns that into a window close, and the main
// loop ends as it does when the user quits.
class UpdateService : public IAppContextUnit
{
public:
    void Bind() override;
    void Shutdown() override;

    // Why this build cannot check for updates, or "" when it can.
    const std::string& Unavailability() const { return unavailability; }

    // What Check for Updates in Home's settings and the check_for_updates
    // command do: Sparkle's own check now, in its own window. False, with the
    // reason, when this build cannot check or a check is already running.
    bool CheckNow(std::string& outReason);

    // The feed this build reads, or "" when it reads none.
    const std::string& FeedUrl() const { return feedUrl; }

private:
    // SPUStandardUpdaterController, retained while the service lives; void here
    // so that no C++ file sees Objective-C.
    void* updaterController = nullptr;
    std::string unavailability = "Updates have not started.";
    std::string feedUrl;
};
