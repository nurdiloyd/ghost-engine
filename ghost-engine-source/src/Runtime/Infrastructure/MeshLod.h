#pragma once

#include <string>

// A coarser mesh an object is drawn with from a distance on, as a Unity LOD
// Group's levels are (scene-objects.md M3): named as the MeshRenderer names
// its mesh — a file of the project's or the library's, or a mesh its game
// shares among objects (SharedMeshPrefix, GeneratedMesh.h). The object casts
// the shadow of the mesh it is drawn with. A traced frame draws the nearest
// mesh at every distance.
struct MeshLod
{
    std::string mesh;
    // From this far from the camera on, in metres.
    float fromDistance = 0.0f;
};

// The most coarser meshes a MeshRenderer keeps, nearest first.
constexpr int MaximumMeshLods = 4;
