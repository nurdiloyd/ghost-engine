#pragma once
#include "Infrastructure/MeshImport.h"
#include "Infrastructure/MeshVertex.h"

#include <glm/glm.hpp>

#include <cstring>
#include <string>
#include <vector>

// A mesh a game makes for one of its objects rather than loading from a file:
// a road solved from its points, a building stacked from boxes. An object whose
// MeshRenderer names the mesh `GeneratedMeshName` is drawn, shadowed and picked
// by what its game last handed SceneService for it (SetGeneratedMesh), in the
// object's own space — its Transform moves, turns and scales it, a scale of 1
// being the mesh as made — and by nothing until the game hands one over.
//
// It is derived, not authored: the scene file names "generated" and nothing
// more, and the game makes the mesh again from its own data when it loads.
//
// Each section is a run of the indices drawn in one colour, as a Unity mesh's
// submeshes are each drawn with a material: a road's asphalt and its paint, a
// building's storeys. The colour is a "#RRGGBB"'s channels, 0 to 1, and is
// multiplied with the MeshRenderer's, so a white MeshRenderer draws each
// section as made. A mesh with no sections is one white section of every
// index.
//
// A section may instead name one of the mesh's `materials` (photoreal.md
// M6b): it is then drawn and traced in it as a mesh file's part is — its base
// colour times its textures, its own roughness, metal, normal map and glass,
// which the MeshRenderer tints, dims and adds its glow to — and its colour is
// not read. Its images are the project's assets by name, laid on across the
// section's UVs by the MeshRenderer's tiling and stochastic, so a road's
// asphalt is in the game's material and repeats as its object says.
struct GeneratedMeshSection
{
    unsigned int firstIndex = 0;
    unsigned int indexCount = 0;
    glm::vec3 color = glm::vec3(1.0f);
    // Which of the mesh's materials; -1 for none, the colour above.
    int materialIndex = -1;
};

struct GeneratedMesh
{
    std::vector<MeshVertex> vertices;
    std::vector<unsigned int> indices;
    std::vector<GeneratedMeshSection> sections;
    std::vector<MeshMaterial> materials;
};

// What a MeshRenderer's mesh is called for an object whose game makes it.
constexpr const char* GeneratedMeshName = "generated";

// What a MeshRenderer's mesh, or one of its lods (MeshLod.h), starts with to
// name a mesh its game made once and shares among many objects, as Unity's
// objects share one Mesh: "generated:robot-far" (SceneService::SetSharedMesh,
// scene-objects.md M3). Nothing is drawn by the name until the game hands
// the mesh over. Objects that share a mesh and a material are drawn together,
// in one instanced call a pass.
constexpr const char* SharedMeshPrefix = "generated:";
constexpr size_t SharedMeshPrefixLength = 10;

inline bool IsSharedMeshName(const std::string& name)
{
    return name.size() > SharedMeshPrefixLength &&
           std::strncmp(name.c_str(), SharedMeshPrefix, SharedMeshPrefixLength) == 0;
}

// A mesh a game made, the object's own or a shared one, rather than a file.
inline bool IsMadeMeshName(const std::string& name)
{
    return name == GeneratedMeshName || IsSharedMeshName(name);
}
