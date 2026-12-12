#pragma once
#include "Infrastructure/MeshVertex.h"

#include <string>
#include <vector>

// Reads a Wavefront OBJ into the engine's one vertex format.
//
// OBJ first, and OBJ alone for now, because it needs no dependency at all and
// MeshVertex is exactly what it carries: position, normal, UV. glTF is what real
// assets arrive as and comes next, through a vendored parser, without changing
// anything that reads what this produces.
//
// The output is EXPANDED — three vertices per triangle, no index buffer —
// because that is the shape Mesh already draws with (glDrawArrays). A file that
// declares no normals gets flat ones computed per face: a file without them is
// ordinary, and a mesh lit as if every normal pointed up is not a useful answer
// to it.
//
// This header knows nothing about GL, like MeshVertex: reading a file and
// uploading it are different jobs, and only one of them needs a context.
namespace ObjLoader
{
    // False when the file cannot be opened, or holds no triangles. The reason is
    // logged; the caller decides what to draw instead.
    bool Load(const std::string& filePath, std::vector<MeshVertex>& outVertices);
}
