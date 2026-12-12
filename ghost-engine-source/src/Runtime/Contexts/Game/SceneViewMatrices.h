#pragma once
#include <glm/glm.hpp>

// The camera a SceneGame's world was last drawn through, for a game that draws
// more of its own over it in the same target (a tool's preview, a marker) or
// turns the pointer into a ray against what is on screen. The view of the frame
// before is what an Update has: Update runs before Render.
struct SceneViewMatrices
{
    glm::mat4 view = glm::mat4(1.0f);
    glm::mat4 projection = glm::mat4(1.0f);
    glm::vec3 eyePosition = glm::vec3(0.0f);
    // False until the world has been drawn once, and while no camera draws it
    // (a Game view with no Camera object).
    bool isValid = false;
};
