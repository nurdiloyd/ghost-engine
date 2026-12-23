#pragma once

#include "Contexts/Game/GameHost.h"
#include "Contexts/Game/IGame.h"

#include <glm/glm.hpp>

#include <chrono>
#include <string>

// The game's picture as a viewport last showed it, kept to be shown again
// while nothing in it can have changed. A world that stands still was drawn
// anew with every frame of the interface, the whole of it for a pointer passing
// over a panel: most of what such a frame cost, on the GPU nearly all.
//
// What is kept is the window's own pixels where the viewport lies, once the
// game, the editor's overlay and the game's UI layer are in them, so showing
// it is one copy on the GPU.
//
// It is shown only for the look it was kept of, and for a quarter of a second:
// whoever draws says when the picture is moving (EditorUIProjectScene::
// IsGamePictureMoving), and what that misses is on screen that much later
// while frames come, or with an idle editor's next frame, two seconds off at
// most, as it always was there.
//
// MAIN THREAD ONLY, as every GL call is.
class StillPicture
{
public:
    // What a picture is of, as far as it is known without drawing it.
    struct Look
    {
        const IGame* game = nullptr;
        unsigned long long objectsVersion = 0;
        GameView view = GameView::Scene;
        std::string selection;
        GizmoMode gizmoMode = GizmoMode::Move;
        glm::vec3 cameraEye = glm::vec3(0.0f);
        glm::vec3 cameraFocus = glm::vec3(0.0f);
        glm::vec3 cameraUp = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec4 background = glm::vec4(0.0f);
        // Where it lies in the bound framebuffer, in pixels.
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
    };

    // Copies the look's rectangle out of the framebuffer bound to draw into.
    // Nothing is kept of a multisampled one, which cannot be copied back.
    void Keep(const Look& look);
    // Copies it back where it was; false, and nothing drawn, when what is
    // kept is another look's or too old. Leaves the state GameHost::
    // RenderActiveGame leaves.
    bool Show(const Look& look);
    // Forgets the picture and gives its GL objects back.
    void Release();

    // How many pictures were drawn and how many shown again: get_state's
    // editor.gamePicture.
    long long drawn = 0;
    long long shownAgain = 0;

private:
    bool IsOf(const Look& look) const;

    Look keptLook;
    bool isKept = false;
    std::chrono::steady_clock::time_point keptAt;
    unsigned int texture = 0;
    unsigned int framebuffer = 0;
    int textureWidth = 0;
    int textureHeight = 0;
};
