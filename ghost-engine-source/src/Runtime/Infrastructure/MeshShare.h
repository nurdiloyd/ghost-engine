#pragma once
#include "Infrastructure/MeshRig.h"
#include "Infrastructure/MeshVertex.h"

#include <vector>

// A mesh's equal vertices shared (graphics-quality.md M2). A mesh is read as
// three vertices a triangle, each corner its own, and drawn so a vertex was
// worked out once for every triangle it is a corner of: Sands' models were 2.7
// million vertices a scene where their files share 1.0 million. `vertices` is
// that list; `outFrom` is each vertex once, by the first place in `vertices`
// it stands, and `outIndices` each place of `vertices` as the shared vertex it
// is, so drawing `outIndices` over the vertices `outFrom` names draws the same
// triangles in the same order. Two vertices are one only where they are equal
// to the bit, position, normal and UV, and, where a skin is given beside them
// (one RigSkinVertex a vertex), their joints and weights too. Any thread.
void ShareVertices(const std::vector<MeshVertex>& vertices, const std::vector<RigSkinVertex>* skin,
                   std::vector<unsigned int>& outIndices, std::vector<unsigned int>& outFrom);

// Whether `vertices`, three a triangle, are closed and wound outward
// (graphics-quality.md M2): every edge, by its corners' positions, is gone
// along one way by as many triangles as the other, so the surface has no
// border to be seen past, and what it encloses is more than nothing, so its
// triangles' fronts face out. Such a mesh's back faces are never seen from
// outside it, and are not drawn (Mesh::isClosed). Any thread.
bool IsClosedOutward(const std::vector<MeshVertex>& vertices);
