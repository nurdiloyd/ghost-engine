#pragma once
#include <glm/glm.hpp>

// The one vertex format every mesh in the process uses: position, normal, UV.
// The UV is carried even by meshes that have nothing to sample, so that one
// vertex layout serves every renderer and a mesh never has to be re-uploaded
// because the program drawing it changed.
//
// This header deliberately knows nothing about GL. Geometry is generated far
// from the graphics device — a road network is solved from a graph, and a test
// can check the triangles it produces without a context to upload them to — so
// the shape of a vertex must be available without dragging the loader in.
struct MeshVertex
{
    glm::vec3 position = glm::vec3(0.0f);
    glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec2 uv = glm::vec2(0.0f);
};
