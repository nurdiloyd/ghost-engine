#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <filesystem>

// The box a GLB file's model fills, in its own metres, read from the file
// alone before it is loaded: the extents each position accessor declares,
// carried by the nodes of its default scene. For the model stage, which
// stands a model on its floor and puts the camera by its real size.
struct ModelFileBox
{
    glm::vec3 lowest = glm::vec3(0.0f);
    glm::vec3 highest = glm::vec3(0.0f);

    glm::vec3 Center() const { return (lowest + highest) * 0.5f; }
    glm::vec3 Size() const { return highest - lowest; }

    // How far up a model goes for its lowest point to stand on the floor: 0
    // for one that stands on it or over it. A hand tool's is by how it is
    // held, its grip at the origin and its head below it.
    float LiftOntoFloor() const { return std::max(0.0f, -lowest.y); }
};

// False for a file that cannot be read, holds no mesh, or is skinned: a
// skin's vertices stand where its joints put them, not where the file's
// extents say.
bool ReadModelFileBox(const std::filesystem::path& file, ModelFileBox& outBox);
