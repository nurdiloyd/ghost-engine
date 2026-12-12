#pragma once

#include "Contexts/Game/IGame.h"

// What the viewport holds for a project whose module is not built yet: the
// first build of a project the editor builds itself takes a moment, and one
// that fails, or that waits on the user to trust its code, has no game at all.
//
// GameHost always holds a game while a project is open, and this is that game
// until the real one exists — so nothing in the editor asks whether one does.
// It draws nothing and lists nothing. Why the viewport is empty, and the
// button that does something about it, is the editor's to say over it, in
// either view (EditorUIProjectScene::DrawUnbuiltNotice): a game's HUD is not drawn
// in the Scene view, which is where a project opens.
class UnbuiltGame : public IGame
{
public:
    const char* Name() const override
    {
        return "Unbuilt";
    }
};
