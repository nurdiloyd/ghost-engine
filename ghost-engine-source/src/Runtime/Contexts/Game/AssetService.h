#pragma once
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/Game/IGameContextUnit.h"
#include "Contexts/Game/MeshLibrary.h"
#include "Infrastructure/TextureLoader.h"
#include "Text/Font.h"

#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// The files a project brings with it.
//
// A project is a directory, and `assets/` inside it is what it contains: meshes
// and textures, referenced by their path relative to that folder — `tree.obj`,
// `props/lamp.obj` — because a project here is something the user can open in
// Finder and edit by hand, and a GUID database would be a second source of truth
// to keep in step with the filesystem for no gain yet.
//
// A game may add a root of its own (`AddAssetRoot`). Cities' sprites ship beside
// its module, not inside whichever city is open — they are the game, not the
// save — and a game with nowhere to say that would have to keep its own loader.
// The project's folder is searched FIRST, so a save can override what the game
// ships; a name found in neither is a name the project does not have.
//
// The service is shared rather than per-game on purpose: Cities wrote its own
// loaders because the engine offered none, and a common cache is the thing that
// lets it stop. Whoever asks for the same name gets the same GL mesh.
//
// MAIN THREAD ONLY: uploading is a GL call. Loading is lazy — a scene that names
// forty meshes and draws two uploads two — and everything is released when the
// project closes, because the next project's assets are not these.
//
// Meshes and textures are READ OFF THE MAIN THREAD (MeshReader,
// TextureDecoder): the first ask for a name queues its read and answers a
// mesh with no vertices (drawn as nothing) or texture 0 (the mesh drawn in
// its own colour), and what is read is uploaded a few a frame, in Update,
// until every one asked for is in. A scene that names dozens of meshes and
// hundreds of large images held its first frame for half a minute before
// (2026-11-23); now it draws throughout and its files arrive over a few
// seconds. A picture that must be exact — a capture_frames capture, a
// render_frames still — waits for every one instead (IsPictureExact), and
// an agent that wants a screenshot of it whole asks wait_for_assets first.
//
// It also WATCHES: a few times a second it checks what it has loaded against the
// files on disk and re-reads whatever changed, so saving a mesh in another
// program shows up in the viewport without anything being clicked. Only loaded
// assets are stat'ed, and only on the tick, because an editor that walked the
// folder every frame would stat it a hundred times a second for a change that
// happens by hand.
class CommandReply;
class TextureDecoder;

class AssetService : public IGameContextUnit
{
public:
    AssetService();
    ~AssetService() override;

    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // Which project is being served. GameHost calls these as it activates and
    // clears a game, before the game loads anything: a scene applied during Load
    // asks for meshes immediately. An empty directory means a project with no
    // assets at all, which is most of them.
    void OpenProject(const std::string& projectDirectory);
    void CloseProject();

    // Another folder to resolve names against, after the project's own. Called
    // by a game from Load(), and forgotten when the project closes, because the
    // next game's files are not these.
    void AddAssetRoot(const std::string& directory);
    // Every root walked again now rather than at the next watch: a file just
    // written into one (view_model's copy) is a name at once, and one that
    // was missing gets another chance.
    void RescanAssets() { RescanNames(); }

    // Whether it watches (above), which the editor wants and a player does
    // not: a shipped game's files never change, and its folder walked twice a
    // second was a hitch in every frame that did it (photoreal.md M1).
    void SetWatching(bool watches) { isWatching = watches; }

    // What the project has, as relative paths, in the order the filesystem gave
    // them. Scanned once when the project opens — an editor that listed the
    // folder every frame would stat it 120 times a second for a change that
    // happens by hand.
    const std::vector<std::string>& AssetNames() const { return assetNames; }

    // The subset a scene can name as a mesh today. Separate because that is the
    // question everything actually asks — what the AI may name, what a mesh
    // field may be set to — and answering it by filtering the whole folder at
    // every call would be the same work over and over.
    const std::vector<std::string>& MeshNames() const { return meshNames; }

    // The image files, by the same argument.
    const std::vector<std::string>& TextureNames() const { return textureNames; }
    // The font files (.ttf, .otf), by the same argument: what a TextRenderer
    // may name as its font (game-ui.md D5).
    const std::vector<std::string>& FontNames() const { return fontNames; }
    // The font for a relative name, read on the first ask and kept until the
    // project closes; for an empty name, the runtime's own face, kept for the
    // session. Null when the project has no such file or it is not a font,
    // said once, and the caller draws in the runtime's face instead. A font
    // is never read again while it is kept, since a glyph atlas is made from
    // it and holds it, so a changed font file shows when the project opens
    // again. CPU only: measuring with one needs no GL.
    const GhostText::Font* FontForName(const std::string& assetName);

    // The mesh for a relative name, loaded on the first ask and kept. Null when
    // the project has no such file or it will not parse — the caller decides
    // what to draw instead, and is told once per name rather than per frame.
    // While it is being read (above), a mesh with no vertices, no sections
    // and no box, so it draws nothing and is picked by its object's scale;
    // IsMeshLoading tells it apart. The pictures its materials name are part
    // of it: until they are in too it is still loading, or a model first
    // seen in a run would stand white for a few frames, bare of them.
    const Mesh* MeshForName(const std::string& assetName);
    bool IsMeshLoading(const std::string& assetName) const;

    // The rig a .glb or .gltf carries (MeshRig.h, skeletal-animation.md M1),
    // loading the mesh as MeshForName does, but at once, waiting for it; null for a mesh with none, a name
    // of another kind, or one the project does not have. A file read again
    // answers a new rig.
    std::shared_ptr<const MeshRig> RigForName(const std::string& assetName);

    // The GL texture for a relative name, loaded on the first ask and kept. Zero
    // when the project has no such file or it will not decode, which the caller
    // draws as a flat colour — and zero while it is being decoded, which the
    // first ask starts (above): it is drawn as soon as it is in, a frame or a
    // few later. While the picture must be exact it is decoded before this
    // answers, with every other one asked for.
    GLuint TextureForName(const std::string& assetName);
    // Whether it is that zero of one still being decoded: a sprite and a puff
    // draw nothing for those frames, never a flat box in their picture's place.
    bool IsTextureLoading(const std::string& assetName) const;
    // A number that goes up each time a loaded texture's file is read again,
    // which keeps its GL name: what a copy of it is told old by. Zero for one
    // not loaded and for a picture no file has.
    unsigned long long TextureGeneration(const std::string& assetName) const;

    // A picture made while the game runs, under a name no file has: a
    // camera's feed, "camera:<its object's name>" (CameraSpec::feedWidth).
    // Whoever draws it hands its texture here and goes on owning it; zero
    // takes the name back. TextureForName answers it for that name, and zero
    // for a live name nobody has set, without looking for a file.
    static bool IsLivePictureName(const std::string& assetName);
    void SetLivePicture(const std::string& assetName, GLuint texture);
    // A picture a game works out itself as it runs, under a name no file has
    // either, "made:<anything>": its pixels as Pixels lays them, the bottom
    // row first, kept here and drawn wherever that name stands until it is
    // given others or the project closes. Uploaded whole at each call, so it
    // is called when the picture changes. False, and the picture as it was,
    // for a name that does not begin so and for pixels that are no image.
    bool SetMadePicture(const std::string& assetName, const TextureLoader::Pixels& pixels);

    // The longest edge a triangle of a mesh file may have along the ground, in
    // metres (MeshSplit.h): what the renderer asks for in a world that is bent
    // as it is drawn. 0, a file as it is. Another number has the meshes read
    // already read again.
    void SetLongestMeshEdge(float metres);

    // Meshes and textures asked for and not yet in, and those that are.
    size_t MeshesLoading() const;
    size_t MeshesLoaded() const;
    size_t TexturesLoading() const;
    size_t TexturesLoaded() const;
    // The loaded meshes' vertices on the GPU, shared (MeshShare.h), and their
    // indices, three a triangle: what they would be unshared.
    size_t MeshVerticesLoaded() const;
    size_t MeshIndicesLoaded() const;
    // The loaded meshes that are closed and wound outward (Mesh::isClosed).
    size_t MeshesClosed() const;

    // Every mesh and texture asked for, read and uploaded before this
    // returns: for a picture drawn while something else is on show, which is
    // to be whole when it is shown (a player's first frame, behind its
    // splash). A mesh brings its images in to be asked for by the next draw.
    void LoadRequestedAssetsNow();
    // As much of it as is in within this long, the frame's own share of the
    // wait: for a picture that must go on being drawn meanwhile.
    void LoadRequestedAssetsFor(double milliseconds);

    // Answers `reply` once nothing is loading and a game picture has been
    // drawn whole since (PictureCompleteness, wait_for_assets), or fails it
    // when the project closes first.
    void AnswerWhenAssetsLoaded(const CommandReply& reply);

    // What the path tracer intersects and samples (path-tracing.md M2): a mesh's
    // vertices and a texture's pixels on the CPU, for a name this service has
    // loaded (MeshForName and TextureForName load it), with a generation that
    // goes up whenever the file is read again, so a copy made from them can
    // tell it is old. Null for a name it has not loaded. The pixels are decoded
    // the first time they are asked for, and kept.
    const std::vector<MeshVertex>* MeshVerticesForName(const std::string& assetName,
                                                       unsigned long long& outGeneration) const;
    const TextureLoader::Pixels* TexturePixelsForName(const std::string& assetName, unsigned long long& outGeneration);

private:
    // What was loaded, and when the file it came from was last written. The
    // write time is what the watch compares against; a file whose re-read fails
    // keeps the old copy and its old time, so the next tick tries again — which
    // is what a file caught half-saved needs.
    struct LoadedMesh
    {
        Mesh mesh;
        std::filesystem::file_time_type writeTime;
        // Read, but its materials' pictures were not all in the last time it
        // was asked for: it counts as loading until they are.
        bool awaitsPictures = false;
    };
    // Whether every picture the mesh's materials name is in (or cannot be),
    // asking for those nobody has yet.
    bool ArePicturesIn(const Mesh& mesh);

    struct LoadedTexture
    {
        GLuint id = 0;
        std::filesystem::file_time_type writeTime;
    };

    void ReleaseMeshes();
    void ReleaseTextures();

    // The folder as it is now: new files join the lists, and a name that was
    // missing is given another chance.
    void RescanNames();
    void ReloadChangedAssets();
    float longestMeshEdge = 0.0f;

    // Read a mesh file, whichever reader its extension calls for.
    bool ReadMeshFile(const std::filesystem::path& filePath, const std::string& assetName, MeshImport& outImport);

    // Keep the images a mesh file carries, under their names, and write a new
    // copy over any already drawn (a reloaded file's).
    void KeepEmbeddedImages(MeshImport& import);

    // Where a name resolved to at the last scan, or empty for a name no root
    // has. Resolved once per scan rather than probed per call: the scan walks
    // every file anyway, and a lookup that stat'ed each root in turn would do it
    // again for every entity of every frame.
    std::filesystem::path PathOf(const std::string& assetName) const;

    void ScanRoot(const std::filesystem::path& root);

    std::string projectDirectory;
    // The project's own folder first, then whatever a game added.
    std::vector<std::filesystem::path> assetRoots;
    std::unordered_map<std::string, std::filesystem::path> resolvedPaths;
    std::vector<std::string> assetNames;
    std::vector<std::string> meshNames;
    std::vector<std::string> textureNames;
    std::unordered_map<std::string, LoadedMesh> loadedMeshes;
    std::unordered_map<std::string, LoadedTexture> loadedTextures;
    // The pictures made while the game runs (SetLivePicture, SetMadePicture),
    // by name.
    std::unordered_map<std::string, GLuint> livePictures;
    // Names already complained about, so a missing mesh drawn every frame says
    // so once.
    std::set<std::string> reportedMissing;

    float secondsSinceWatch = 0.0f;

    // The path tracer's CPU copies. After everything above, so nothing a game
    // module reads through this header's inline functions moves.
    struct CpuMesh
    {
        std::vector<MeshVertex> vertices;
        unsigned long long generation = 0;
    };
    struct CpuTexture
    {
        TextureLoader::Pixels pixels;
        bool isDecoded = false;
        unsigned long long generation = 0;
    };
    std::unordered_map<std::string, CpuMesh> cpuMeshes;
    std::unordered_map<std::string, CpuTexture> cpuTextures;
    unsigned long long nextGeneration = 1;

    // Last, for the same reason.
    bool isWatching = true;

    // The image files mesh files carry inside them, by the names the meshes'
    // materials give them ("<mesh>#image<n>", GltfLoader.h): a texture name
    // no folder has is looked for here. Shared with the decoder's jobs, never
    // copied for them (TextureJob::encoded).
    std::unordered_map<std::string, std::shared_ptr<const std::vector<unsigned char>>> embeddedImages;
    // The fonts (FontForName), last for the same reason: the project's by
    // name, the runtime's own apart, as it outlives every project.
    std::vector<std::string> fontNames;
    std::unordered_map<std::string, std::unique_ptr<GhostText::Font>> loadedFonts;
    std::unique_ptr<GhostText::Font> runtimeFont;
    bool hasTriedRuntimeFont = false;

    // What is being read off the main thread (above), last for the same
    // reason; its parts are AssetService.cpp's own.
    struct Streaming;
    std::unique_ptr<Streaming> streaming;

    // Whether a picture now must be drawn whole: a capture or a render_frames
    // still is running.
    static bool IsPictureExact();
    // Queues a read for a name not yet asked for; a texture's path is empty
    // for an image a mesh file embeds.
    void RequestTexture(const std::string& assetName, const std::filesystem::path& filePath);
    void RequestMesh(const std::string& assetName, const std::filesystem::path& filePath);
    // Uploads what is read until `budgetMilliseconds` is spent (at least
    // one), or, with a negative budget, waits for and uploads every one.
    void UploadDecodedTextures(double budgetMilliseconds);
    void UploadReadMeshes(double budgetMilliseconds);
    void AnswerAssetWaiters();
    // The mesh with no vertices a mesh being read is drawn as, made on the
    // first ask.
    const Mesh* LoadingMesh();
    // The pictures a game made (SetMadePicture), by name, last for the same
    // reason; they outlive a change of the textures' largest side, since no
    // file has them to be loaded again from.
    std::unordered_map<std::string, TextureLoader::Texture> madePictures;
    void ReleaseMadePictures();
};
