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
    _APP->Deactivate();
    _GAME->Deactivate();
    delete _APP;
    delete _GAME;
}
