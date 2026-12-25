#include "Contexts.h"

AppContext* Contexts::_APP;
GameContext* Contexts::_GAME;

void Contexts::CreateContexts()
{
    _APP = new AppContext();
    _GAME = new GameContext();
}

AppContext* Contexts::App()
{
    return _APP;
}

GameContext* Contexts::Game()
{
    return _GAME;
}

ServiceLocator& Contexts::AppServices()
{
    return _APP->contextLocator;
}

void Contexts::ActivateContexts()
{
    _APP->Activate();
    _GAME->Activate();
}

void Contexts::MasterUpdate() {
    _APP->Update();
    _GAME->Update();
}

void Contexts::DeactivateContexts() {
    // The game's first: what it holds on the GPU is let go of while the
    // window, which is the application's, still has its context.
    _GAME->Deactivate();
    _APP->Deactivate();
    delete _GAME;
    delete _APP;
}
