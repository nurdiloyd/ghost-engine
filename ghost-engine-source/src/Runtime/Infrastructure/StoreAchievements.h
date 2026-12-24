#pragma once

#include <string>
#include <vector>

// The achievements a game gives its player, on their way to the store it was
// bought from. A game says each by the id it was published under there; the
// player's own platform (SteamPlatform) takes them once a frame and gives them
// on the store's service, where one runs. With none, the editor's Play and a
// player outside a store, they stay here and nothing comes of them: what the
// game itself keeps and shows is its own.
//
// Given again is no matter: a store answers one already had with nothing, so a
// game says every one its player has each time it starts, and one earned with
// no store reached is made up for the next time there is one. Main thread
// only.
namespace StoreAchievements
{
    void Give(const std::string& id);

    // What was given since this was last asked, for the platform.
    std::vector<std::string> TakeGiven();
}
