#pragma once

#include "Infrastructure/TextureLoader.h"
#include "Infrastructure/WindowPainter.h"

#include <glm/glm.hpp>

// What an application draws over its finished frame for the user while an
// agent drives it (drive-exports.md M4): the glow along the window's edges and
// the agent's pointer. The editor and a player draw the same one, so a person
// watching an exported game can tell it is being driven as they can in the
// editor; the editor adds its status dot between the two.
//
// Drawn over the finished frame, after a waiting /screenshot has read it, so
// an agent never sees in its own pictures the glow its own requests turned on,
// and the pixels it measures are the application's alone
// (/screenshot?overlay=1 asks for them). Drawn by the runtime's own painter
// (WindowPainter, game-ui.md D8), each part over the whole window by itself,
// so whatever the application draws between them is its own. The
// application's chrome: never in the SDK. Main thread only.
class AgentOverlay
{
public:
    // The colours it is drawn in. The editor hands its theme's over every
    // frame, so they follow its appearance; a player keeps these, the dark
    // palette's (Theme's AppSign, TextLightGray and PointerShadow).
    struct Colors
    {
        // The glow, and the pointer's dot that trails the agent's pointer.
        glm::vec4 sign = glm::vec4(0.247f, 0.612f, 0.698f, 1.0f);
        // The small centre exactly where the agent's pointer is.
        glm::vec4 pointerCentre = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
        glm::vec4 pointerShadow = glm::vec4(0.0f, 0.0f, 0.0f, 0.3f);
    };
    void UseColors(const Colors& colors);

    // Once a frame, before drawing: whether the application is at work for
    // someone other than the user — an agent driving it
    // (AgentServer::IsDriving: it holds the lock, or changed something a
    // moment ago, exactly when the user's input is refused) or the editor's own AI
    // writing a reply — which fades the glow in, or out after; and the agent
    // pointer's trailing dot.
    void Advance(bool isAtWork);

    // The glow: the whole window glowing inwards from its edges, over
    // everything, so it is seen wherever the user is looking. It breathes
    // slowly and fades rather than snaps. Its corners follow the window's own
    // rounded ones (NativeWindow::CornerRadius), and go square with them in
    // full screen.
    void DrawGlow();

    // The agent's pointer, while it holds the lock and has moved one: a white
    // centre exactly where the agent put it, and a teal dot easing after it
    // with its shadow, both shrinking while a button is down.
    void DrawCursor();

    // Frees what it drew with on the GPU, while the window's GL context is
    // still current: before the application lets its window go.
    void Release();

private:
    // The window's size in points and in pixels, as the painter draws over it.
    void BeginPainting();

    Colors colors;

    float activityTime = 0.0f;
    float activityFade = 0.0f;

    // Where the teal dot has got to, and whether it is trailing the pointer
    // (started on it whenever the cursor comes back, so it never flies in
    // from where it was last seen).
    bool isTrailing = false;
    float dotX = 0.0f;
    float dotY = 0.0f;

    WindowPainter painter;
    bool hasCursorImages = false;
    TextureLoader::Texture cursorImage;
    TextureLoader::Texture shadowImage;
};
