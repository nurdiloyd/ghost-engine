#include "GameContext.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/GameHost.h"
#include <iostream>

GameContext::GameContext()
{
    // The host, and the project's files it opens for whichever game it runs.
    // A game's world is its own (a SceneGame owns its SceneService and
    // SceneRenderer), so there is nothing else here.
    contextLocator.AddService<GameHost>();
    contextLocator.AddService<AssetService>();
}

void GameContext::Activate() {
    std::cout << "[GameContext] Initialized." << std::endl;
    contextLocator.BindAll();
}

void GameContext::Update() {
    contextLocator.UpdateAll();
}

void GameContext::Deactivate() {
    contextLocator.ShutdownAll();
    std::cout << "[GameContext] Shutting down." << std::endl;
}
