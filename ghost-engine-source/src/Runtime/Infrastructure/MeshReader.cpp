#include "Infrastructure/MeshReader.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/GltfLoader.h"
#include "Infrastructure/MeshShare.h"
#include "Infrastructure/MeshSplit.h"
#include "Infrastructure/ObjLoader.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace
{
    constexpr std::size_t kMostWaitingMeshes = 8;

    MeshResult Read(MeshJob& job)
    {
        MeshResult result;
        result.ticket = job.ticket;
        result.label = job.label;
        result.isRead = ReadMeshFile(job.path, job.label, result.import, job.longestEdge);
        return result;
    }
}

bool ReadMeshFile(const std::string& filePath, const std::string& assetName, MeshImport& outImport, float longestEdge)
{
    outImport = MeshImport();
    std::string extension = std::filesystem::path(filePath).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    bool isRead = false;
    if (extension == ".obj")
    {
        isRead = ObjLoader::Load(filePath, outImport.vertices);
    }
    else if (extension == ".gltf" || extension == ".glb")
    {
        isRead = GltfLoader::Load(filePath, assetName, outImport);
    }
    else
    {
        LogService::Log("[AssetService] Not a mesh this build can read: " + assetName);
        return false;
    }
    if (isRead)
    {
        SplitLongEdges(outImport, longestEdge);
        // Here, on the reader's thread: a million vertices take tens of
        // milliseconds to share, which the main thread's upload has not.
        const std::vector<RigSkinVertex>* skin = (outImport.rig != nullptr) ? &outImport.rig->skin : nullptr;
        ShareVertices(outImport.vertices, skin, outImport.sharedIndices, outImport.sharedFrom);
        outImport.isClosed = IsClosedOutward(outImport.vertices);
    }
    return isRead;
}

MeshReader::MeshReader()
    : WorkerPool<MeshJob, MeshResult>(&Read, kMostWaitingMeshes)
{
}
