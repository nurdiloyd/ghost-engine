#include "Infrastructure/StoreAchievements.h"

#include <algorithm>

namespace
{
    std::vector<std::string>& Given()
    {
        static std::vector<std::string> given;
        return given;
    }
}

void StoreAchievements::Give(const std::string& id)
{
    std::vector<std::string>& given = Given();
    if (!id.empty() && std::find(given.begin(), given.end(), id) == given.end())
    {
        given.push_back(id);
    }
}

std::vector<std::string> StoreAchievements::TakeGiven()
{
    std::vector<std::string> taken;
    taken.swap(Given());
    return taken;
}
