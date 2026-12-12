#pragma once

#include "Contexts/Game/IGame.h"
#include "Contexts/Game/WorldConstants.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

// Where a new scene's Main Camera stands (camera-object.md): looking at the
// middle of a stage CameraFrameRadius around, from along (0.32, 0.42, 1) — a
// 3/4 view from the front and a little above — as far back as the stage needs
// to fit the 16:9 Game view both ways.
//
// Two readers. The parser puts a new project's Main Camera here
// (SceneParser::NewScene), so the first thing made in it is in the picture;
// the renderer centres the Game view's shadow as far ahead of any camera as
// this one stands from its stage.
struct DefaultCamera
{
    glm::vec3 eyePosition = glm::vec3(0.0f);
    glm::vec3 focusPoint = glm::vec3(0.0f);
    // From the eye to the focus point.
    float distance = 0.0f;
};

inline DefaultCamera DefaultCameraPose()
{
    float halfVertical = glm::radians(World::CameraFovDegrees) * 0.5f;
    float aspect = GameViewAspectWidth / GameViewAspectHeight;
    float halfHorizontal = std::atan(std::tan(halfVertical) * aspect);
    float distanceVertical = World::CameraFrameRadius / std::sin(halfVertical);
    float distanceHorizontal = World::CameraFrameRadius / std::sin(halfHorizontal);

    DefaultCamera camera;
    camera.distance = std::max(distanceVertical, distanceHorizontal) * 1.15f;
    camera.focusPoint = glm::vec3(0.0f, World::CameraFrameCenterY, 0.0f);
    camera.eyePosition = camera.focusPoint + glm::normalize(glm::vec3(0.32f, 0.42f, 1.0f)) * camera.distance;
    return camera;
}
