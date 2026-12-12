// UpdateService where there is no updater: Windows, for now (auto-update.md,
// "Not in this plan"). It never starts, and says so.

#include "Contexts/Editor/Services/UpdateService.h"

void UpdateService::Bind()
{
    unavailability = "Updates are not built for this platform yet.";
}

void UpdateService::Shutdown()
{
}

bool UpdateService::CheckNow(std::string& outReason)
{
    outReason = unavailability;
    return false;
}
