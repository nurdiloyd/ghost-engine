#pragma once

#include "Contexts/Game/GameHost.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

// What the game host answers through the command registry, in every
// application that runs a game (editor-commands.md): `list_objects`, and the
// `game` part of get_state. Kept apart from GameHost.cpp, which has enough to
// do, and out of GameHost.h, so a game that includes it does not compile
// nlohmann along with it.

// Called from GameHost::Bind, once the registry exists.
void RegisterGameHostCommands(GameHost& gameHost);

// The active game's own commands (IGame::ListCommands), each registered as
// `game_<name>` and run through IGame::RunCommand on whichever game is active
// when it is called. One the game lists that is not well formed is logged and
// left out. Answers the names it registered, for UnregisterGameCommands.
// Called by GameHost once a game has loaded.
std::vector<std::string> RegisterGameCommands(GameHost& gameHost);

// Drops what RegisterGameCommands registered. Called by GameHost before a game
// goes, so no command ever reaches a game on its way out.
void UnregisterGameCommands(const std::vector<std::string>& registeredNames);

// Every object the active game lists, read through the same IGame calls the
// inspector uses: {"running":bool,"objects":[{"name","position","rotation",
// "scale"}]}. What GET /objects answers, and list_objects. Main thread only.
nlohmann::json DescribeGameObjects(GameHost& gameHost);

// The names a command and get_state give the view and the gizmo's mode, the
// same both ways: "scene", "game"; "move", "rotate", "scale".
std::string GameViewName(GameView view);
bool GameViewFromName(const std::string& name, GameView& outView);
std::string GizmoModeName(GizmoMode mode);
bool GizmoModeFromName(const std::string& name, GizmoMode& outMode);
