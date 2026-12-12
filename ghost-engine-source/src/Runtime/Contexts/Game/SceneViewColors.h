#pragma once

#include <glm/glm.hpp>

// The colours the Scene view's authoring overlay is drawn in: GameHost's
// gizmo and its selection, collider and camera outlines, and EditorOverlay's
// grid. They are the editor's, from its theme, which it hands to GameHost
// every frame (GameHost::UseSceneViewColors), so a colour changed from Home's
// settings popup is drawn so from the next frame; the runtime keeps no theme
// of its own (game-ui.md M5). Until one is handed over they are the dark
// palette's.
struct SceneViewColors
{
    // The world's X and Z axes where they cross the grid, and the grid's
    // lines: the finest level that shows, and the level above it.
    glm::vec4 axisX = glm::vec4(0.83f, 0.33f, 0.33f, 1.0f);
    glm::vec4 axisZ = glm::vec4(0.33f, 0.50f, 0.85f, 1.0f);
    glm::vec4 gridMinor = glm::vec4(0.42f, 0.42f, 0.45f, 1.0f);
    glm::vec4 gridMajor = glm::vec4(0.58f, 0.58f, 0.62f, 1.0f);

    // The move, rotate and scale handles, one an axis, and the one being
    // dragged, so the axis says it is the one answering.
    glm::vec4 gizmoX = glm::vec4(0.90f, 0.32f, 0.36f, 1.0f);
    glm::vec4 gizmoY = glm::vec4(0.48f, 0.82f, 0.38f, 1.0f);
    glm::vec4 gizmoZ = glm::vec4(0.36f, 0.56f, 0.95f, 1.0f);
    glm::vec4 gizmoHeld = glm::vec4(1.0f, 0.86f, 0.42f, 1.0f);

    glm::vec4 selection = glm::vec4(1.0f, 0.624f, 0.290f, 1.0f);
    glm::vec4 colliderOutline = glm::vec4(0.878f, 0.439f, 1.0f, 1.0f);

    // A camera object's frame: the one the Game view is drawn through, and
    // every other.
    glm::vec4 cameraOutline = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f);
    glm::vec4 cameraOutlineIdle = glm::vec4(0.5f, 0.5f, 0.5f, 1.0f);
};
