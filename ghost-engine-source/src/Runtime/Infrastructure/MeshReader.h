#pragma once
#include "Infrastructure/MeshImport.h"
#include "Infrastructure/WorkerPool.h"

#include <string>

// Mesh files read off the main thread (a project's .obj, .gltf and .glb,
// which AssetService asks for as a scene first draws or frames them).
//
// A Debug build reads a 50 000-triangle .glb in about 50 ms, and a scene of
// a few dozen such files held the frame that first named them for most of a
// second. Here a WorkerPool reads them (GltfLoader, ObjLoader: files and
// arithmetic, logged through LogService, which any thread may call), and
// the main thread uploads each read mesh (a GL buffer) a few a frame. At
// most eight read meshes wait to be uploaded.
struct MeshJob
{
    // As TextureJob's: who asked, and by which name.
    unsigned long long ticket = 0;
    std::string label;
    std::string path;
    // The longest edge its triangles may have along the ground (MeshSplit.h),
    // 0 for as they are.
    float longestEdge = 0.0f;
};

struct MeshResult
{
    unsigned long long ticket = 0;
    std::string label;
    bool isRead = false;
    MeshImport import;
};

// Reads a mesh file, whichever reader its extension calls for, into
// `outImport`: false, logged, for one that will not parse or is no mesh this
// build reads. Any thread.
bool ReadMeshFile(const std::string& filePath, const std::string& assetName, MeshImport& outImport,
                  float longestEdge = 0.0f);

class MeshReader : public WorkerPool<MeshJob, MeshResult>
{
public:
    MeshReader();
};
