#include "Contexts/Game/AssetService.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/FrameCapture.h"
#include "Contexts/Game/PictureCompleteness.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/SkinningPass.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/RayTracingService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/EmbeddedMapUses.h"
#include "Infrastructure/MeshReader.h"
#include "Infrastructure/MeshShare.h"
#include "Infrastructure/TextureCompression.h"
#include "Infrastructure/TextureDecoder.h"
#include "Infrastructure/TextureLoader.h"
#include "Infrastructure/Time.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <unordered_set>

namespace
{
    const char* kAssetFolderName = "assets";

    // How often the folder is looked at. Often enough that saving a file in
    // another program feels like it landed, rare enough that nothing is stat'ed
    // at frame rate.
    constexpr float kWatchIntervalSeconds = 0.5f;
    // How a made picture's name begins (SetMadePicture).
    constexpr const char* kMadePictureStart = "made:";

    // How long a frame may spend uploading decoded textures, past the first
    // it always uploads. A 2048 x 2048 image is 16 MB to copy and a mip chain
    // to make; a few of those a frame keeps the frame near its interval while
    // a scene's hundreds arrive in seconds.
    constexpr double kUploadBudgetMilliseconds = 4.0;

    double MillisecondsSince(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    // Lower-cased extension, dot included, so "Tree.OBJ" and "tree.obj" are the
    // same kind of file.
    std::string ExtensionOf(const std::filesystem::path& path)
    {
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
        return extension;
    }

    bool IsMeshExtension(const std::string& extension)
    {
        return extension == ".obj" || extension == ".gltf" || extension == ".glb";
    }

    bool IsTextureExtension(const std::string& extension)
    {
        return extension == ".png" || extension == ".jpg" || extension == ".jpeg";
    }

    bool IsFontExtension(const std::string& extension)
    {
        return extension == ".ttf" || extension == ".otf";
    }

    Mesh UploadMesh(const MeshImport& import)
    {
        const std::vector<MeshVertex>& vertices = import.vertices;
        // Shared where it was read (MeshReader); a file read some other way
        // is shared here.
        std::vector<unsigned int> sharedIndices = import.sharedIndices;
        std::vector<unsigned int> sharedFrom = import.sharedFrom;
        bool hasSkin = import.rig != nullptr && import.rig->skin.size() == vertices.size();
        if (sharedIndices.size() != vertices.size())
        {
            ShareVertices(vertices, hasSkin ? &import.rig->skin : nullptr, sharedIndices, sharedFrom);
        }
        Mesh mesh = UploadSharedMesh(vertices, sharedIndices, sharedFrom);
        mesh.isClosed = import.isClosed;
        mesh.sections = import.sections;
        mesh.materials = import.materials;

        // A rigged file's skin beside its rest pose, for a pose to be skinned
        // from (skeletal-animation.md D5), shared as its vertices are.
        if (hasSkin)
        {
            mesh.rig = import.rig;
            mesh.sharedFrom = sharedFrom;
            SkinningPass::UploadSource(*import.rig, sharedFrom, mesh.skinVao, mesh.skinVbo);
        }
        return mesh;
    }

    void ReleaseMesh(Mesh& mesh)
    {
        SkinningPass::ReleaseSource(mesh.skinVao, mesh.skinVbo);
        if (mesh.vbo != 0)
        {
            glDeleteBuffers(1, &mesh.vbo);
        }
        if (mesh.ebo != 0)
        {
            glDeleteBuffers(1, &mesh.ebo);
        }

        if (mesh.vao != 0)
        {
            glDeleteVertexArrays(1, &mesh.vao);
        }

        mesh = Mesh();
    }
}

// What is being read off the main thread (AssetService.h): the workers, what
// each name asked for is waiting on, the mesh drawn while one loads, and who
// waits for them all.
struct AssetService::Streaming
{
    struct Pending
    {
        unsigned long long ticket = 0;
        std::filesystem::file_time_type writeTime;
    };

    // A burst of one kind, for the line that says how it went: from the
    // first ask while nothing of that kind was loading to the last upload.
    struct Burst
    {
        std::chrono::steady_clock::time_point start;
        int count = 0;
        double uploadMilliseconds = 0.0;
        double longestUploadMilliseconds = 0.0;

        void Begin()
        {
            start = std::chrono::steady_clock::now();
            count = 0;
            uploadMilliseconds = 0.0;
            longestUploadMilliseconds = 0.0;
        }

        void Add(double milliseconds)
        {
            ++count;
            uploadMilliseconds += milliseconds;
            longestUploadMilliseconds = std::max(longestUploadMilliseconds, milliseconds);
        }

        // Said once its kind has nothing left loading.
        void Report(const std::string& what, const std::string& how)
        {
            if (count == 0)
            {
                return;
            }
            LogService::Log("[AssetService] " + std::to_string(count) + " " + what + " in " +
                            std::to_string(static_cast<int>(MillisecondsSince(start))) + " ms, " + how +
                            " off the main thread; uploading took " +
                            std::to_string(static_cast<int>(uploadMilliseconds)) + " ms of it, " +
                            std::to_string(static_cast<int>(longestUploadMilliseconds)) + " ms the longest.");
            count = 0;
        }
    };

    TextureDecoder decoder;
    MeshReader reader;
    std::unordered_map<std::string, Pending> pendingTextures;
    std::unordered_map<std::string, Pending> pendingMeshes;
    // The images a mesh file's materials name as a normal map and as a
    // metal-roughness map (sands-engine.md E65): the first BC5, its X and Y
    // (E65c), since BC1 bends a normal map's light in blocks; the second
    // BC5, roughness and metalness each a channel of its own,
    // where BC1, its channels sharing their ends, left a few texels of
    // Sands' maps 19 to 28 steps of 255 out.
    // Kept by EmbeddedMapUses, which an export reads the same way (E87).
    EmbeddedMapUses mapUses;
    unsigned long long nextTicket = 1;
    Burst textureBurst;
    // Of the burst's textures, those block compressed on the workers and
    // what that took of the workers' time together (E65).
    int compressedInBurst = 0;
    int keptInBurst = 0;
    double compressMillisecondsInBurst = 0.0;
    Burst meshBurst;

    // What a mesh being read is drawn as: nothing, from a real vertex array
    // with no vertices, so every pass that draws it draws nothing and none
    // binds a vertex array GL has not made. No box, so it is picked and
    // outlined by its scale until its file is in.
    Mesh loadingMesh;

    // Who waits for everything to be in, and the picture count when the
    // first of them began: they are answered by a picture drawn after it,
    // whole (PictureCompleteness), with nothing left loading.
    std::vector<CommandReply> waiters;
    unsigned long long waitersSinceFrame = 0;
};

AssetService::AssetService()
    : streaming(std::make_unique<Streaming>())
{
}

AssetService::~AssetService() = default;

void AssetService::Bind()
{
}

void AssetService::Update()
{
    // The textures' largest side (QualitySettings::textureLargestSide): when
    // it changes, every texture is let go and loaded again at it, each drawn
    // as its mesh's colour for the frames until it is in.
    int largestSide = Contexts::Get<WindowService>()->Display().quality.textureLargestSide;
    if (largestSide != TextureLoader::LargestSide())
    {
        TextureLoader::SetLargestSide(largestSide);
        if (!loadedTextures.empty())
        {
            LogService::Log("[AssetService] The textures' largest side is " +
                            (largestSide > 0 ? std::to_string(largestSide) : std::string("as authored")) +
                            " now; loading them again.");
            ReleaseTextures();
        }
    }
    UploadReadMeshes(kUploadBudgetMilliseconds);
    UploadDecodedTextures(kUploadBudgetMilliseconds);
    AnswerAssetWaiters();

    if (projectDirectory.empty() || !isWatching)
    {
        return;
    }

    secondsSinceWatch += Time::DeltaTime();
    if (secondsSinceWatch < kWatchIntervalSeconds)
    {
        return;
    }

    secondsSinceWatch = 0.0f;
    RescanNames();
    ReloadChangedAssets();
}

void AssetService::Shutdown()
{
    CloseProject();
    runtimeFont.reset();
    ReleaseMesh(streaming->loadingMesh);
}

bool AssetService::IsPictureExact()
{
    return FrameCapture::IsRunning() || Contexts::Get<RayTracingService>()->IsRenderingStill();
}

size_t AssetService::TexturesLoading() const
{
    return streaming->pendingTextures.size();
}

size_t AssetService::TexturesLoaded() const
{
    return loadedTextures.size();
}

size_t AssetService::MeshesLoading() const
{
    return streaming->pendingMeshes.size();
}

size_t AssetService::MeshesLoaded() const
{
    return loadedMeshes.size();
}

size_t AssetService::MeshVerticesLoaded() const
{
    size_t vertices = 0;
    for (const std::pair<const std::string, LoadedMesh>& entry : loadedMeshes)
    {
        vertices += static_cast<size_t>(entry.second.mesh.vertexCount);
    }
    return vertices;
}

size_t AssetService::MeshesClosed() const
{
    size_t closed = 0;
    for (const std::pair<const std::string, LoadedMesh>& entry : loadedMeshes)
    {
        closed += entry.second.mesh.isClosed ? 1 : 0;
    }
    return closed;
}

size_t AssetService::MeshIndicesLoaded() const
{
    size_t indices = 0;
    for (const std::pair<const std::string, LoadedMesh>& entry : loadedMeshes)
    {
        indices += static_cast<size_t>(entry.second.mesh.indexCount);
    }
    return indices;
}

bool AssetService::IsMeshLoading(const std::string& assetName) const
{
    if (streaming->pendingMeshes.count(assetName) > 0)
    {
        return true;
    }
    const std::unordered_map<std::string, LoadedMesh>::const_iterator loaded = loadedMeshes.find(assetName);
    return loaded != loadedMeshes.end() && loaded->second.awaitsPictures;
}

bool AssetService::ArePicturesIn(const Mesh& mesh)
{
    bool areIn = true;
    for (const MeshMaterial& material : mesh.materials)
    {
        for (const std::string* name : {&material.baseColorTexture, &material.normalTexture,
                                        &material.metallicRoughnessTexture, &material.emissiveTexture,
                                        &material.occlusionTexture})
        {
            if (!name->empty() && TextureForName(*name) == 0 && IsTextureLoading(*name))
            {
                areIn = false;
            }
        }
    }
    return areIn;
}

bool AssetService::IsTextureLoading(const std::string& assetName) const
{
    return streaming->pendingTextures.count(assetName) > 0;
}

void AssetService::LoadRequestedAssetsNow()
{
    UploadReadMeshes(-1.0);
    UploadDecodedTextures(-1.0);
}

void AssetService::LoadRequestedAssetsFor(double milliseconds)
{
    const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    while (!streaming->pendingMeshes.empty() || !streaming->pendingTextures.empty())
    {
        const double left = milliseconds - MillisecondsSince(started);
        if (left <= 0.0)
        {
            return;
        }
        UploadReadMeshes(left);
        UploadDecodedTextures(std::max(0.0, milliseconds - MillisecondsSince(started)));
        // What is left is with the workers.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void AssetService::AnswerWhenAssetsLoaded(const CommandReply& reply)
{
    if (streaming->waiters.empty())
    {
        streaming->waitersSinceFrame = PictureCompleteness::FramesDrawn();
    }
    streaming->waiters.push_back(reply);
}

void AssetService::AnswerAssetWaiters()
{
    if (streaming->waiters.empty() || !streaming->pendingTextures.empty() || !streaming->pendingMeshes.empty())
    {
        return;
    }
    if (PictureCompleteness::FramesDrawn() <= streaming->waitersSinceFrame ||
        !PictureCompleteness::WasLastFrameWhole())
    {
        return;
    }
    std::vector<CommandReply> waiters = std::move(streaming->waiters);
    streaming->waiters.clear();
    for (CommandReply& reply : waiters)
    {
        reply.Succeed("Every mesh and texture asked for is in: " + std::to_string(loadedMeshes.size()) +
                          " meshes and " + std::to_string(loadedTextures.size()) + " textures loaded.",
                      {{"meshesLoaded", loadedMeshes.size()},
                       {"meshesLoading", 0},
                       {"texturesLoaded", loadedTextures.size()},
                       {"texturesLoading", 0}});
    }
}

const Mesh* AssetService::LoadingMesh()
{
    Mesh& mesh = streaming->loadingMesh;
    if (mesh.vao == 0)
    {
        glGenVertexArrays(1, &mesh.vao);
        glGenBuffers(1, &mesh.vbo);
        glBindVertexArray(mesh.vao);
        glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(MeshVertex), nullptr, GL_STATIC_DRAW);
        MeshLibrary::BindVertexAttributes();
        glBindVertexArray(0);
        mesh.vertexCount = 0;
        mesh.hasBounds = false;
    }
    return &mesh;
}

void AssetService::RequestTexture(const std::string& assetName, const std::filesystem::path& filePath)
{
    TextureJob job;
    job.ticket = streaming->nextTicket++;
    job.label = assetName;
    Streaming::Pending entry;
    entry.ticket = job.ticket;
    if (filePath.empty())
    {
        // Shared: the mesh's bytes stay where they are, for the tracer's
        // decode and the next reload, while a worker reads them.
        job.encoded = embeddedImages[assetName];
        // A mesh's own maps are block compressed as they are decoded (E65),
        // so they take an eighth or a quarter of the GPU's memory RGBA8
        // takes: a project's images beside its meshes, its sprites and its
        // UI among them, are drawn crisp as they are.
        if (RasterDebug().textureCompression && TextureCompression::IsAvailable())
        {
            job.compression = streaming->mapUses.KindOf(assetName);
            job.keptDirectory = Constants::TextureCacheDir();
        }
    }
    else
    {
        job.path = filePath.string();
        // The time when it was asked for, so a save made while it decodes is
        // seen by the watch and read again.
        std::error_code timeError;
        entry.writeTime = std::filesystem::last_write_time(filePath, timeError);
    }

    if (streaming->pendingTextures.empty())
    {
        streaming->textureBurst.Begin();
    }
    streaming->pendingTextures[assetName] = entry;
    streaming->decoder.Submit(std::move(job));
}

void AssetService::RequestMesh(const std::string& assetName, const std::filesystem::path& filePath)
{
    MeshJob job;
    job.ticket = streaming->nextTicket++;
    job.label = assetName;
    job.path = filePath.string();
    job.longestEdge = longestMeshEdge;
    Streaming::Pending entry;
    entry.ticket = job.ticket;
    std::error_code timeError;
    entry.writeTime = std::filesystem::last_write_time(filePath, timeError);

    if (streaming->pendingMeshes.empty())
    {
        streaming->meshBurst.Begin();
    }
    streaming->pendingMeshes[assetName] = entry;
    streaming->reader.Submit(std::move(job));
}

void AssetService::UploadDecodedTextures(double budgetMilliseconds)
{
    if (streaming->pendingTextures.empty())
    {
        return;
    }

    bool waitsForAll = budgetMilliseconds < 0.0;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    int uploaded = 0;
    while (waitsForAll || uploaded == 0 || MillisecondsSince(started) < budgetMilliseconds)
    {
        TextureResult result;
        bool isTaken = waitsForAll ? streaming->decoder.WaitForFinished(result)
                                   : streaming->decoder.TakeFinished(result);
        if (!isTaken)
        {
            break;
        }

        // A result nobody waits for any more: the project closed, or the
        // mesh carrying the image was read again since it was asked for.
        std::unordered_map<std::string, Streaming::Pending>::iterator found =
            streaming->pendingTextures.find(result.label);
        if (found == streaming->pendingTextures.end() || found->second.ticket != result.ticket)
        {
            continue;
        }
        Streaming::Pending entry = found->second;
        streaming->pendingTextures.erase(found);

        if (!result.isDecoded)
        {
            LogService::Log("[AssetService] Could not decode: " + result.label + " (" + result.why +
                            "; drawing without it)");
            reportedMissing.insert(result.label);
            continue;
        }

        std::chrono::steady_clock::time_point uploadStarted = std::chrono::steady_clock::now();
        TextureLoader::Texture texture;
        bool isUploaded = result.isCompressed
                              ? TextureLoader::UploadCompressed(result.compressed, result.label, texture)
                              : TextureLoader::UploadPixels(result.pixels, result.label, texture);
        if (!isUploaded)
        {
            reportedMissing.insert(result.label);
            continue;
        }
        ++uploaded;
        streaming->textureBurst.Add(MillisecondsSince(uploadStarted));
        if (result.isCompressed)
        {
            streaming->compressedInBurst++;
            streaming->keptInBurst += result.wasKept ? 1 : 0;
            streaming->compressMillisecondsInBurst += result.compressMilliseconds;
        }

        // An embedded image has no file of its own to watch: it is read
        // again with the mesh that carries it (KeepEmbeddedImages).
        LoadedTexture loaded;
        loaded.id = texture.id;
        loaded.writeTime = entry.writeTime;
        loadedTextures[result.label] = loaded;
        CpuTexture copy;
        copy.generation = nextGeneration++;
        cpuTextures[result.label] = copy;
    }

    if (waitsForAll)
    {
        // Nothing is queued or decoding any more, so whatever is still marked
        // pending was asked for by a ticket that will never land.
        streaming->pendingTextures.clear();
    }
    if (streaming->pendingTextures.empty())
    {
        if (streaming->textureBurst.count > 0 && streaming->compressedInBurst > 0)
        {
            LogService::Log("[AssetService] " + std::to_string(streaming->compressedInBurst) +
                            " of them block compressed, " + std::to_string(streaming->keptInBurst) +
                            " read as they were kept, in " +
                            std::to_string(static_cast<int>(streaming->compressMillisecondsInBurst)) +
                            " ms of the workers' time together.");
        }
        streaming->compressedInBurst = 0;
        streaming->keptInBurst = 0;
        streaming->compressMillisecondsInBurst = 0.0;
        streaming->textureBurst.Report("textures", "decoded");
    }
}

void AssetService::UploadReadMeshes(double budgetMilliseconds)
{
    if (streaming->pendingMeshes.empty())
    {
        return;
    }

    bool waitsForAll = budgetMilliseconds < 0.0;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    int uploaded = 0;
    while (waitsForAll || uploaded == 0 || MillisecondsSince(started) < budgetMilliseconds)
    {
        MeshResult result;
        bool isTaken = waitsForAll ? streaming->reader.WaitForFinished(result) : streaming->reader.TakeFinished(result);
        if (!isTaken)
        {
            break;
        }

        // As a texture's: the project closed since it was asked for.
        std::unordered_map<std::string, Streaming::Pending>::iterator found =
            streaming->pendingMeshes.find(result.label);
        if (found == streaming->pendingMeshes.end() || found->second.ticket != result.ticket)
        {
            continue;
        }
        Streaming::Pending entry = found->second;
        streaming->pendingMeshes.erase(found);

        if (!result.isRead)
        {
            // A file that will not parse is a file that will not parse every
            // frame: remembered, so the log (the reader's) says it once and
            // the fallback is drawn quietly.
            reportedMissing.insert(result.label);
            continue;
        }

        std::chrono::steady_clock::time_point uploadStarted = std::chrono::steady_clock::now();
        LoadedMesh loaded;
        KeepEmbeddedImages(result.import);
        loaded.mesh = UploadMesh(result.import);
        loaded.writeTime = entry.writeTime;
        loaded.awaitsPictures = !loaded.mesh.materials.empty();
        loadedMeshes[result.label] = loaded;
        cpuMeshes[result.label] = {std::move(result.import.vertices), nextGeneration++};
        ++uploaded;
        streaming->meshBurst.Add(MillisecondsSince(uploadStarted));
    }

    if (waitsForAll)
    {
        streaming->pendingMeshes.clear();
    }
    if (streaming->pendingMeshes.empty())
    {
        streaming->meshBurst.Report("meshes", "read");
    }
}

std::filesystem::path AssetService::PathOf(const std::string& assetName) const
{
    std::unordered_map<std::string, std::filesystem::path>::const_iterator resolved =
        resolvedPaths.find(assetName);
    if (resolved == resolvedPaths.end())
    {
        return std::filesystem::path();
    }

    return resolved->second;
}

void AssetService::OpenProject(const std::string& directory)
{
    CloseProject();

    projectDirectory = directory;
    if (projectDirectory.empty())
    {
        return;
    }

    assetRoots.push_back(std::filesystem::path(projectDirectory) / kAssetFolderName);
    RescanNames();
    LogService::Log("[AssetService] " + std::to_string(assetNames.size()) + " asset(s) in " +
                    assetRoots.front().string());
}

void AssetService::AddAssetRoot(const std::string& directory)
{
    if (directory.empty())
    {
        return;
    }

    std::filesystem::path root = std::filesystem::absolute(directory);
    if (std::find(assetRoots.begin(), assetRoots.end(), root) != assetRoots.end())
    {
        return;
    }

    assetRoots.push_back(root);
    RescanNames();
    LogService::Log("[AssetService] " + std::to_string(assetNames.size()) + " asset(s) after adding " +
                    root.string());
}

void AssetService::RescanNames()
{
    assetNames.clear();
    meshNames.clear();
    textureNames.clear();
    fontNames.clear();
    resolvedPaths.clear();

    // In order, so the project's own folder wins a name the game also ships.
    for (const std::filesystem::path& root : assetRoots)
    {
        ScanRoot(root);
    }

    std::sort(assetNames.begin(), assetNames.end());
    std::sort(meshNames.begin(), meshNames.end());
    std::sort(textureNames.begin(), textureNames.end());
    std::sort(fontNames.begin(), fontNames.end());
}

void AssetService::ScanRoot(const std::filesystem::path& root)
{
    std::error_code error;
    if (!std::filesystem::is_directory(root, error))
    {
        // No folder is not a problem: most projects are a scene and nothing
        // else. It appears the moment the user puts a file in it.
        return;
    }

    for (const std::filesystem::directory_entry& entry :
         std::filesystem::recursive_directory_iterator(root, error))
    {
        if (!entry.is_regular_file(error))
        {
            continue;
        }

        // By the paths' names alone: the walk hands back paths under `root`,
        // so asking the filesystem to resolve them (std::filesystem::relative)
        // only made the walk a system call a file slower.
        std::filesystem::path relative = entry.path().lexically_relative(root);
        if (relative.empty())
        {
            continue;
        }

        std::string relativeName = relative.generic_string();
        if (resolvedPaths.count(relativeName) > 0)
        {
            // An earlier root already answers to this name.
            continue;
        }

        resolvedPaths.emplace(relativeName, entry.path());

        std::string extension = ExtensionOf(entry.path());
        assetNames.push_back(relativeName);
        if (IsMeshExtension(extension))
        {
            meshNames.push_back(relativeName);
        }
        else if (IsTextureExtension(extension))
        {
            textureNames.push_back(relativeName);
        }
        else if (IsFontExtension(extension))
        {
            fontNames.push_back(relativeName);
        }

        // A name that was missing when something asked for it, and is here now,
        // deserves another go: the file may simply have been added since.
        reportedMissing.erase(relativeName);
    }
}

void AssetService::SetLongestMeshEdge(float metres)
{
    if (metres == longestMeshEdge)
    {
        return;
    }
    longestMeshEdge = metres;
    // Those in already are read again as a file that was saved is.
    for (std::pair<const std::string, LoadedMesh>& entry : loadedMeshes)
    {
        entry.second.writeTime = std::filesystem::file_time_type();
    }
}

void AssetService::ReloadChangedAssets()
{
    for (std::pair<const std::string, LoadedMesh>& entry : loadedMeshes)
    {
        std::error_code error;
        std::filesystem::file_time_type writeTime = std::filesystem::last_write_time(PathOf(entry.first), error);
        if (error || writeTime == entry.second.writeTime)
        {
            continue;
        }

        MeshImport import;
        if (!ReadMeshFile(PathOf(entry.first), entry.first, import))
        {
            // The last good mesh stays on screen — better than a hole where the
            // object was. The failed write time is remembered even so: the
            // reader has already said what is wrong with the file, and a watch
            // that retried it every half-second would say it again for as long
            // as the file sat there broken. A save that fixes it moves the time
            // again, which is what brings it back.
            entry.second.writeTime = writeTime;
            continue;
        }

        ReleaseMesh(entry.second.mesh);
        KeepEmbeddedImages(import);
        entry.second.mesh = UploadMesh(import);
        entry.second.writeTime = writeTime;
        cpuMeshes[entry.first] = {std::move(import.vertices), nextGeneration++};
        LogService::Log("[AssetService] Reloaded " + entry.first);
    }

    for (std::pair<const std::string, LoadedTexture>& entry : loadedTextures)
    {
        std::error_code error;
        std::filesystem::file_time_type writeTime = std::filesystem::last_write_time(PathOf(entry.first), error);
        if (error || writeTime == entry.second.writeTime)
        {
            continue;
        }

        // Into the SAME texture name: a game is told an id once, at load, and
        // hands it to its renderer. Replacing the name would leave everyone
        // holding a deleted one, so the pixels are written over instead.
        TextureLoader::Texture texture;
        texture.id = entry.second.id;
        if (!TextureLoader::LoadInto(PathOf(entry.first).string(), texture))
        {
            // As above: keep what is on screen, remember the write time so the
            // complaint is made once per save rather than twice a second.
            LogService::Log("[AssetService] Could not decode " + entry.first + " (keeping the last one)");
            entry.second.writeTime = writeTime;
            continue;
        }

        entry.second.id = texture.id;
        entry.second.writeTime = writeTime;
        CpuTexture reloaded;
        reloaded.generation = nextGeneration++;
        cpuTextures[entry.first] = reloaded;
        LogService::Log("[AssetService] Reloaded " + entry.first);
    }
}

void AssetService::CloseProject()
{
    streaming->decoder.Cancel();
    streaming->reader.Cancel();
    streaming->pendingTextures.clear();
    streaming->pendingMeshes.clear();
    streaming->textureBurst.count = 0;
    streaming->compressedInBurst = 0;
    streaming->keptInBurst = 0;
    streaming->compressMillisecondsInBurst = 0.0;
    streaming->meshBurst.count = 0;
    std::vector<CommandReply> waiters = std::move(streaming->waiters);
    streaming->waiters.clear();
    for (CommandReply& reply : waiters)
    {
        reply.Fail("The project closed before its meshes and textures were in.");
    }
    ReleaseMeshes();
    ReleaseTextures();
    ReleaseMadePictures();
    // After the game that drew with them has gone (GameHost::Clear unloads it
    // first), so no glyph atlas still holds one.
    loadedFonts.clear();
    fontNames.clear();
    assetNames.clear();
    meshNames.clear();
    textureNames.clear();
    resolvedPaths.clear();
    assetRoots.clear();
    reportedMissing.clear();
    embeddedImages.clear();
    streaming->mapUses.Clear();
    projectDirectory.clear();
    secondsSinceWatch = 0.0f;
}

void AssetService::ReleaseMeshes()
{
    for (std::pair<const std::string, LoadedMesh>& entry : loadedMeshes)
    {
        ReleaseMesh(entry.second.mesh);
    }

    loadedMeshes.clear();
    cpuMeshes.clear();
}

void AssetService::ReleaseTextures()
{
    for (std::pair<const std::string, LoadedTexture>& entry : loadedTextures)
    {
        TextureLoader::Texture texture;
        texture.id = entry.second.id;
        TextureLoader::Release(texture);
    }

    loadedTextures.clear();
    cpuTextures.clear();
}

bool AssetService::ReadMeshFile(const std::filesystem::path& filePath, const std::string& assetName,
                                MeshImport& outImport)
{
    return ::ReadMeshFile(filePath.string(), assetName, outImport, longestMeshEdge);
}

bool AssetService::IsLivePictureName(const std::string& assetName)
{
    return assetName.rfind("camera:", 0) == 0 || assetName.rfind(kMadePictureStart, 0) == 0;
}

void AssetService::SetLivePicture(const std::string& assetName, GLuint texture)
{
    if (texture == 0)
    {
        livePictures.erase(assetName);
        return;
    }
    livePictures[assetName] = texture;
}

bool AssetService::SetMadePicture(const std::string& assetName, const TextureLoader::Pixels& pixels)
{
    if (assetName.rfind(kMadePictureStart, 0) != 0)
    {
        LogService::Error("[AssetService] A made picture's name begins with \"" + std::string(kMadePictureStart) +
                          "\": " + assetName);
        return false;
    }
    TextureLoader::Texture& texture = madePictures[assetName];
    if (!TextureLoader::UploadPixels(pixels, assetName, texture))
    {
        return false;
    }
    livePictures[assetName] = texture.id;
    return true;
}

void AssetService::ReleaseMadePictures()
{
    for (std::pair<const std::string, TextureLoader::Texture>& entry : madePictures)
    {
        livePictures.erase(entry.first);
        TextureLoader::Release(entry.second);
    }
    madePictures.clear();
}

GLuint AssetService::TextureForName(const std::string& assetName)
{
    if (assetName.empty())
    {
        return 0;
    }
    if (IsLivePictureName(assetName))
    {
        std::unordered_map<std::string, GLuint>::const_iterator live = livePictures.find(assetName);
        return (live != livePictures.end()) ? live->second : 0;
    }
    if (projectDirectory.empty())
    {
        return 0;
    }

    std::unordered_map<std::string, LoadedTexture>::iterator loaded = loadedTextures.find(assetName);
    if (loaded != loadedTextures.end())
    {
        return loaded->second.id;
    }

    bool isPending = streaming->pendingTextures.count(assetName) > 0;
    if (!isPending)
    {
        if (reportedMissing.count(assetName) > 0)
        {
            return 0;
        }

        std::filesystem::path filePath = PathOf(assetName);
        if (filePath.empty() && embeddedImages.find(assetName) == embeddedImages.end())
        {
            LogService::Log("[AssetService] No such asset: " + assetName + " (drawing without it)");
            reportedMissing.insert(assetName);
            return 0;
        }
        RequestTexture(assetName, filePath);
    }

    // Drawn as the mesh's own colour until it is in, unless this picture must
    // be whole: then it, and every other one asked for, is in before the
    // draw goes on.
    if (!IsPictureExact())
    {
        PictureCompleteness::NoteMissing();
        return 0;
    }
    UploadDecodedTextures(-1.0);
    loaded = loadedTextures.find(assetName);
    return (loaded != loadedTextures.end()) ? loaded->second.id : 0;
}

const GhostText::Font* AssetService::FontForName(const std::string& assetName)
{
    if (assetName.empty())
    {
        if (!hasTriedRuntimeFont)
        {
            hasTriedRuntimeFont = true;
            std::unique_ptr<GhostText::Font> font = std::make_unique<GhostText::Font>();
            if (font->Load(Constants::WorldFont))
            {
                runtimeFont = std::move(font);
            }
            else
            {
                LogService::Error("[AssetService] Could not read the runtime's font, " + Constants::WorldFont +
                                  "; no TextRenderer is drawn.");
            }
        }
        return runtimeFont.get();
    }

    std::unordered_map<std::string, std::unique_ptr<GhostText::Font>>::const_iterator loaded =
        loadedFonts.find(assetName);
    if (loaded != loadedFonts.end())
    {
        return loaded->second.get();
    }

    if (projectDirectory.empty() || reportedMissing.count(assetName) > 0)
    {
        return nullptr;
    }

    std::filesystem::path filePath = PathOf(assetName);
    if (filePath.empty())
    {
        LogService::Log("[AssetService] No such font: " + assetName + " (drawing in the runtime's own)");
        reportedMissing.insert(assetName);
        return nullptr;
    }

    std::unique_ptr<GhostText::Font> font = std::make_unique<GhostText::Font>();
    if (!font->Load(filePath.string()))
    {
        LogService::Log("[AssetService] Not a font this build can read: " + assetName +
                        " (drawing in the runtime's own)");
        reportedMissing.insert(assetName);
        return nullptr;
    }

    const GhostText::Font* kept = font.get();
    loadedFonts.emplace(assetName, std::move(font));
    return kept;
}

std::shared_ptr<const MeshRig> AssetService::RigForName(const std::string& assetName)
{
    std::string extension = ExtensionOf(std::filesystem::path(assetName));
    if (extension != ".glb" && extension != ".gltf")
    {
        return nullptr;
    }
    // At once: an Animator is set up from its rig as the scene is applied
    // (SceneService::RefreshAnimator), and a rig that came a few frames later
    // would leave it in no pose and playing nothing.
    if (MeshForName(assetName) != nullptr && IsMeshLoading(assetName))
    {
        UploadReadMeshes(-1.0);
    }
    std::unordered_map<std::string, LoadedMesh>::iterator loaded = loadedMeshes.find(assetName);
    return (loaded != loadedMeshes.end()) ? loaded->second.mesh.rig : nullptr;
}

const Mesh* AssetService::MeshForName(const std::string& assetName)
{
    if (assetName.empty() || projectDirectory.empty())
    {
        return nullptr;
    }

    std::unordered_map<std::string, LoadedMesh>::iterator loaded = loadedMeshes.find(assetName);
    if (loaded != loadedMeshes.end())
    {
        if (loaded->second.awaitsPictures)
        {
            loaded->second.awaitsPictures = !ArePicturesIn(loaded->second.mesh);
        }
        return loaded->second.awaitsPictures ? LoadingMesh() : &loaded->second.mesh;
    }

    if (!IsMeshLoading(assetName))
    {
        // Once per name: a scene that names a mesh nobody ever added draws
        // every frame, and a log line per frame is a log nobody reads.
        if (reportedMissing.count(assetName) > 0)
        {
            return nullptr;
        }

        std::filesystem::path filePath = PathOf(assetName);
        if (filePath.empty())
        {
            LogService::Log("[AssetService] No such asset: " + assetName + " (drawing the fallback)");
            reportedMissing.insert(assetName);
            return nullptr;
        }
        RequestMesh(assetName, filePath);
    }

    // Drawn as nothing until it is read, unless this picture must be whole:
    // then it, and every other mesh asked for, is in before the draw goes on.
    if (!IsPictureExact())
    {
        PictureCompleteness::NoteMissing();
        return LoadingMesh();
    }
    UploadReadMeshes(-1.0);
    loaded = loadedMeshes.find(assetName);
    if (loaded == loadedMeshes.end())
    {
        return nullptr;
    }
    // Its pictures too, each in before TextureForName returns.
    loaded->second.awaitsPictures = !ArePicturesIn(loaded->second.mesh);
    return &loaded->second.mesh;
}

const std::vector<MeshVertex>* AssetService::MeshVerticesForName(const std::string& assetName,
                                                                 unsigned long long& outGeneration) const
{
    std::unordered_map<std::string, CpuMesh>::const_iterator found = cpuMeshes.find(assetName);
    if (found == cpuMeshes.end())
    {
        return nullptr;
    }
    outGeneration = found->second.generation;
    return &found->second.vertices;
}

unsigned long long AssetService::TextureGeneration(const std::string& assetName) const
{
    std::unordered_map<std::string, CpuTexture>::const_iterator found = cpuTextures.find(assetName);
    return (found != cpuTextures.end()) ? found->second.generation : 0;
}

const TextureLoader::Pixels* AssetService::TexturePixelsForName(const std::string& assetName,
                                                                unsigned long long& outGeneration)
{
    std::unordered_map<std::string, CpuTexture>::iterator found = cpuTextures.find(assetName);
    if (found == cpuTextures.end())
    {
        return nullptr;
    }
    if (!found->second.isDecoded)
    {
        // Decoded once, the first time the tracer asks: a project drawn raster
        // never pays for a second copy of its images.
        found->second.isDecoded = true;
        std::filesystem::path filePath = PathOf(assetName);
        std::unordered_map<std::string, std::shared_ptr<const std::vector<unsigned char>>>::const_iterator
            embedded = embeddedImages.find(assetName);
        bool isDecoded = false;
        if (!filePath.empty())
        {
            isDecoded = TextureLoader::Decode(filePath.string(), found->second.pixels);
        }
        else if (embedded != embeddedImages.end() && embedded->second &&
                 !TextureCompression::IsKeyStub(*embedded->second))
        {
            // An image an export left out of its model (E118 b) is only its
            // key: the tracer draws without it.
            isDecoded = TextureLoader::DecodeFromMemory(*embedded->second, assetName, found->second.pixels);
        }
        if (!isDecoded)
        {
            found->second.pixels = TextureLoader::Pixels();
        }
    }
    if (found->second.pixels.rgba.empty())
    {
        return nullptr;
    }
    outGeneration = found->second.generation;
    return &found->second.pixels;
}

void AssetService::KeepEmbeddedImages(MeshImport& import)
{
    streaming->mapUses.Add(import);
    for (MeshImport::EmbeddedImage& image : import.images)
    {
        embeddedImages[image.name] = std::make_shared<const std::vector<unsigned char>>(std::move(image.encoded));
        reportedMissing.erase(image.name);
        // Asked for and still decoding from the bytes before: dropped when it
        // lands, and asked for again from these by the next draw.
        streaming->pendingTextures.erase(image.name);

        // Drawn already, from the copy this file had before: into the same
        // texture name, as a reloaded image file is. An image an export left
        // out of its model (E118 b) is its key alone, which stands for the
        // image drawn.
        std::unordered_map<std::string, LoadedTexture>::iterator loaded = loadedTextures.find(image.name);
        if (loaded == loadedTextures.end() || TextureCompression::IsKeyStub(*embeddedImages[image.name]))
        {
            continue;
        }
        TextureLoader::Texture texture;
        texture.id = loaded->second.id;
        if (TextureLoader::LoadIntoFromMemory(*embeddedImages[image.name], image.name, texture))
        {
            CpuTexture reloaded;
            reloaded.generation = nextGeneration++;
            cpuTextures[image.name] = reloaded;
        }
    }
    import.images.clear();
}
