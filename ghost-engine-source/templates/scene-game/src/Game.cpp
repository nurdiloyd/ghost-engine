// This project's game: the engine's world (SceneGame), loaded from scene.json
// beside project.json, with each object's behaviour taken from the files in
// src/behaviours/. The editor builds every .cpp under src/ into this project's
// module, so a game that wants more than SceneGame does adds it here.
#include "Contexts/Game/SceneGame.h"

class Game : public SceneGame
{
};

GHOST_SCENE_GAME_MODULE(Game, "Game")
