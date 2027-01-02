#pragma once
#include "Contexts/Game/AmbientOcclusion.h"
#include "Contexts/Game/Atmosphere.h"
#include "Contexts/Game/AtmosphereBuilder.h"
#include "Contexts/Game/BehindGlass.h"
#include "Contexts/Game/CameraLook.h"
#include "Contexts/Game/CloudVolume.h"
#include "Contexts/Game/GroundLayer.h"
#include "Contexts/Game/Heightfield.h"
#include "Contexts/Game/GroundProgram.h"
#include "Contexts/Game/HeightfieldGlsl.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Game/LightTarget.h"
#include "Contexts/Game/MeshLibrary.h"
#include "Contexts/Game/PathTracer.h"
#include "Contexts/Game/SceneDecals.h"
#include "Contexts/Game/SceneViewMatrices.h"
#include "Contexts/Game/SkinningPass.h"
#include "Contexts/Game/SunShadowMap.h"
#include "Contexts/Game/DustShadow.h"
#include "Contexts/Game/TerrainShadow.h"
#include "Contexts/Game/WorldBend.h"
#include "Infrastructure/Components.h"
#include "Infrastructure/MeshLod.h"
#include "Infrastructure/Particles.h"
#include <glad/glad.h>
#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

struct TransformComponent;
struct MeshRendererComponent;

class SceneService;
struct ColorWave;
class GroundLayer;
struct GeneratedMeshComponent;
struct GroundLayerRectangle;
struct ScreenWeather;
struct TextRendererComponent;

namespace GhostText
{
    class Font;
    class GlyphAtlas;
}

// Renders a SceneService's world. Runs on the MAIN thread only (the GL context
// lives there). A SceneGame owns one beside its SceneService, for as long as
// the game lives. It is invoked mid-frame, from SceneGame::Render inside
// GameHost::RenderActiveGame, into the multisampled target GameHost has already
// bound, sized, and cleared — so it restores nothing of the window's 2D pass:
// that state is GameHost's to hand back, after the target has been copied into
// the window.
//
// Two passes a frame. The sun's depth goes into a shadow map of its own (a
// SunShadowMap, which hands the target back as it found it and is the same one
// any game's renderer can own), then the colour pass lights every
// entity by the sun, in linear units, and darkens what the map says the sun
// cannot reach. The sun, the fill light and the Game view's sky are the scene's
// own (SceneSpec's EnvironmentSpec), read from the authored scene each frame.
// An entity's material adds a highlight (roughness), a glow the shadow cannot
// touch (emissive) and see-through (opacity): what can be seen through is drawn
// after everything else, farthest first, and casts no shadow. A mesh whose box
// is wholly outside the camera's view, or the sun's view of the shadow region,
// is left out of that pass (sands-engine.md E5), which changes no pixel. Last of all each
// fragment goes through the scene's exposure and a tone curve that leaves
// everything below its knee alone and rolls off what is brighter, so a strong
// sun or a sunlit glow never clips. The Game view's first shadow region is fixed to the stage
// (World::ShadowFrameRadius); the Scene view's follows the editor camera; in
// either, two more round slices of the view carry the shadow out to
// World::ShadowFarDistance (sands-engine.md E5b). A
// shadow falls only on another entity: neither view draws a ground of its
// own, so a scene that wants a floor makes one. An entity whose mesh its game
// made (GeneratedMesh.h) is drawn like any other, a section at a time, each in
// its own colour times the entity's. A ground layer a game laid on an entity
// (GroundLayer.h) is drawn by the same program on the faces of its mesh that
// look up, from a GPU copy brought up to date before every colour pass.
// Objects drawn alike, and a ParticleSystem's mesh particles, are drawn by
// it too, after the opaque entities and into each shadow cascade, the copies
// a pass sees in one instanced call (scene-objects.md M3, M4). A
// SpriteRenderer is drawn in the
// see-through pass, sorted by distance with what can be seen through, by an
// unlit program of its own: a square, a circle, a rounded box or an arc the
// shader draws at any size, with corners, an outline and a soft edge of its
// own (game-ui.md D4), or an image, never lit and never shadowed. A
// TextRenderer is drawn by the same program from the runtime's text package
// (Text/): its font, the project's or the runtime's own, laid out a line at a
// time, its glyphs' distance fields baked into that font's atlas the first
// time each is drawn. A sprite or a text on the UI layer is drawn instead
// after everything else in the Game view, the bloom and the shimmer
// included, in its order and with no depth test, so nothing hides it
// (game-ui.md D3).
//
// A scene whose environment asks to be path traced is drawn, in the Game view
// and in the Scene view while its preview is on, by the PathTracer instead of
// the shadow pass and the colour pass, wherever the machine can trace it: its
// picture is composited into the target over the depth raster draws for the
// same meshes, and the sprites and text are drawn over it as ever
// (path-tracing.md D1).
class SceneRenderer
{
public:
    // Draws `scene`, which outlives it.
    explicit SceneRenderer(SceneService& scene);
    // Its GL resources go with it, on the main thread, inside the frame — where
    // GameHost destroys the game that owns it.
    ~SceneRenderer();
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    // Draw into the bound target, which is `targetWidth` x `targetHeight`
    // pixels and already has its viewport set to all of it. The pass fills the
    // plain rect; the editor UI masks it back into the panel's rounded shape
    // afterwards (its GUI's panel hole), so no corner clipping happens here.
    // The same entities are drawn in either view; only the camera and the
    // ground treatment differ. GameView::Scene looks through the editor's
    // camera, which GameHost drives and hands down; GameView::Game keeps the
    // fixed 3/4 framing from WorldConstants and ignores it.
    void Render(int targetWidth, int targetHeight, GameView view, const SceneCamera& sceneCamera,
                bool isUiLayerDeferred = false);

    // The UI layer the last Render left out (its isUiLayerDeferred), drawn
    // into the framebuffer bound, in the rectangle at (x, y) of that size in
    // its pixels, through the camera that Render drew through: the parts lie
    // where they lay in the picture, at this rectangle's own pixels
    // (graphics-quality.md M2). A part that blurs what is behind it blurs
    // the picture as it was before the UI. Nothing when Render drew the UI
    // itself.
    void DrawDeferredUiLayer(int x, int y, int width, int height);

    // The camera the last Render drew through.
    const SceneViewMatrices& LastView() const { return lastView; }

    // How wide a TextRenderer's line is drawn, in its font (empty for the
    // runtime's own) and its spacing (game-ui.md M6), in LINES (its height is
    // 1): what an outline of it measures. 0 when no font can be read. CPU
    // only, so it answers before anything has been drawn.
    float MeasureText(const TextRendererComponent& text);

    // The box a mesh file is drawn within, in its own space, as a
    // MeshRenderer names it ("cube.obj", "models/crate.glb"): what the editor
    // outlines and picks an object drawn with one by, since a model is built
    // at its own size and its object's scale is no box round it. Read on the
    // first ask, as drawing it would. False when it has no box yet.
    bool MeshBox(const std::string& meshName, glm::vec3& outMinimum, glm::vec3& outMaximum);

private:
    // Lazily create GL resources on the first Render() call, when the context is
    // guaranteed current on the main thread. Never call GL from a worker.
    void EnsureResources();

    // The entities the colour pass would draw, as the path tracer takes them
    // (path-tracing.md M2): their meshes, images, materials and matrices.
    void GatherTracedWorld(PathTracedFrame& frame);

    // Every opaque entity's depth, as the sun sees each of the given regions,
    // into that cascade of the shadow map, each culled to its region. Run
    // before the colour pass, inside GameHost's target, which
    // SunShadowMap::EndCasters puts back.
    void DrawShadowMap(const glm::vec3& sunDirection, const SunShadowMap::Region* regions, int count,
                       const glm::mat4& cameraViewProjection, const glm::vec3& cameraEye);

    // A mesh a cascade's pass draws: what DrawShadowMap gathers for each
    // cascade before drawing any, so every entity is placed and culled once.
    struct ShadowCaster
    {
        const Mesh* mesh = nullptr;
        const GeneratedMeshComponent* generated = nullptr;
        glm::mat4 model = glm::mat4(1.0f);
        // Round its box, in the world: what SunShadowMap::IsCasterOutside
        // tests.
        glm::vec4 sphere = glm::vec4(0.0f);
    };
    std::vector<ShadowCaster> shadowCasters[SunShadowMap::MaximumCascades];
    std::vector<ShadowCaster> opaqueCasters;

    // Copies drawn instanced: objects drawn together (PlaceObjects) and a
    // mesh ParticleSystem's particles (PlaceParticleSystems), each a placed
    // batch. Each frame DrawShadowMap places them (a world matrix and a
    // bounding sphere a copy, which count towards the heights the shadow's
    // slices are cut to), then culls them for each pass — the colour pass
    // and each cascade — into one stream of the copies each pass draws,
    // uploaded once (CullInstanceBatches). A pass then draws a batch in one
    // instanced call a level (a section at a time for a mesh in sections).
    // The most meshes a copy is drawn with: its own and its lods.
    static constexpr int kMaximumInstanceLevels = 1 + MaximumMeshLods;
    // A level's mesh as a pass draws it: a library or asset mesh, or a
    // generated one's GPU copy and what it was made from (for its sections).
    struct InstanceMesh
    {
        const Mesh* mesh = nullptr;
        const DynamicMesh* generatedMesh = nullptr;
        const GeneratedMesh* made = nullptr;
    };
    struct PlacedBatch
    {
        // What its copies are drawn in: a mesh ParticleSystem's
        // MeshRenderer, or, for objects drawn together (PlaceObjects), the
        // first one's; and the colour that material is drawn in before a
        // copy's tint, a system's own, white for objects, whose own colours
        // are their tints; and whether the copies cast the sun's shadow.
        const MeshRendererComponent* meshRenderer = nullptr;
        glm::vec4 color = glm::vec4(1.0f);
        bool castsShadows = true;
        int levelCount = 0;
        InstanceMesh meshes[kMaximumInstanceLevels];
        // The mesh the sun's cascades draw its nearest level's copies with
        // in place of that level's own, none where its mesh is null
        // (MeshRendererComponent::shadowMeshName, sands-engine.md E82).
        InstanceMesh shadowMesh;
        // Each level's copies, together in placedCopies.
        size_t firstCopy[kMaximumInstanceLevels] = {};
        size_t copyCount[kMaximumInstanceLevels] = {};
    };
    struct PlacedCopy
    {
        glm::mat4 model = glm::mat4(1.0f);
        // Centre and radius, in the world.
        glm::vec4 sphere = glm::vec4(0.0f);
        glm::vec3 tint = glm::vec3(1.0f);
        int level = 0;
    };
    std::vector<PlacedBatch> placedBatches;
    std::vector<PlacedCopy> placedCopies;
    std::vector<PlacedCopy> unsortedCopies;
    // A batch's copies of one level one pass draws: where they start in this
    // frame's stream, in copies, and how many.
    struct InstanceDraw
    {
        const MeshRendererComponent* meshRenderer = nullptr;
        glm::vec4 color = glm::vec4(1.0f);
        InstanceMesh mesh;
        size_t firstCopy = 0;
        GLsizei copyCount = 0;
    };
    // The colour pass's at 0, then each cascade's.
    std::vector<InstanceDraw> instanceDraws[1 + SunShadowMap::MaximumCascades];
    // This frame's copies, a pass's after another's: kInstanceFloats a copy,
    // its model matrix's columns and its tint.
    std::vector<float> instanceStream;
    GLuint instanceBuffer = 0;
    // Whether every copy from `firstCopy` on, `copyCount` of them, keeps its
    // mesh's winding (its model's determinant positive), so a closed mesh's
    // back faces may be left out of them all.
    bool AreCopiesUnmirrored(size_t firstCopy, GLsizei copyCount) const;
    // A mesh system's particles placed into `placed`, whose meshes are set:
    // each copy's matrix — times `objectModel` for particles in an
    // object's space, null for the world's — the sphere round `boxMinimum` to
    // `boxMaximum` (its meshes' box, in their own space) where it is, and its
    // level by its distance from the camera (`fromDistance`, a level each);
    // one past `drawDistance` (0 none) not at all. The copies a level at a
    // time after placedCopies' last. Answers how many were placed.
    size_t PlaceCopies(PlacedBatch& placed, const std::vector<MeshParticle>& copies, const glm::mat4* objectModel,
                       const glm::vec3& boxMinimum, const glm::vec3& boxMaximum, float drawDistance,
                       const float* fromDistance, const glm::vec3& cameraEye, float& lowest, float& highest);
    void CullInstanceBatches(const glm::mat4& cameraViewProjection);
    // Points the bound vertex array's instance attributes at this frame's
    // stream from a copy on (MeshAttribute::InstanceModel), and back off.
    void BindInstanceCopies(size_t firstCopy);
    void UnbindInstanceCopies();
    // A batch's copies, whole, as a shadow cascade draws them.
    void DrawInstanceCasters(const InstanceDraw& draw);
    // Whether a mesh is drawn into the sun's map a part at a time, having one
    // cut out by its image's alpha or one that is clear, and its parts drawn
    // into it: each cutout by its image (graphics-quality.md M5), a clear one
    // not at all.
    bool CastsByParts(const Mesh& mesh) const;
    void DrawCasterParts(const Mesh& mesh, const glm::mat4& model, bool isInstanced, GLsizei copies);

    // Objects (scene-objects.md M3). Each raster frame PlaceObjects places
    // every object with a MeshRenderer once, for the shadow pass and the
    // colour pass alike: its matrix, the mesh its distance from the camera
    // picks (its lods) and whether it is drawn at all (its drawDistance).
    // Objects that draw the same meshes in the same material — every field
    // of the MeshRenderer but its colour — opaque, with no mesh of their own
    // and nothing laid on them, are drawn together when there are two or
    // more: a placed batch, its copies culled a pass at a time and drawn in
    // one instanced call, each object's colour its copy's tint.
    // Any other object is drawn by itself, as every object was before.
    struct ObjectGroup
    {
        // The first object's MeshRenderer: what the group is found by and
        // drawn in. A registry component, read within the frame only.
        const MeshRendererComponent* meshRenderer = nullptr;
        // Its meshes, nearest first, and from how far each is drawn.
        int levelCount = 0;
        InstanceMesh meshes[kMaximumInstanceLevels];
        const GeneratedMeshComponent* made[kMaximumInstanceLevels] = {};
        float fromDistance[kMaximumInstanceLevels] = {};
        // Each level's box, and one round them all, in their own space: the
        // nearest's is what the shadow's heights are taken from, as before
        // lods, and a lone object's sphere is its own mesh's; the one round
        // them all holds a copy's mesh whichever it is drawn with.
        bool hasNearestBox = false;
        glm::vec3 levelMinimum[kMaximumInstanceLevels] = {};
        glm::vec3 levelMaximum[kMaximumInstanceLevels] = {};
        glm::vec3 boxMinimum = glm::vec3(0.0f);
        glm::vec3 boxMaximum = glm::vec3(0.0f);
        // A mesh of its own for the shadow passes, read and with a box, and
        // that box (sands-engine.md E82); its mesh null for none, and while
        // the file is being read, when the nearest level casts itself. The
        // box round them all holds it too.
        InstanceMesh shadowMesh;
        glm::vec3 shadowMinimum = glm::vec3(0.0f);
        glm::vec3 shadowMaximum = glm::vec3(0.0f);
        // Whether its nearest mesh is there to draw, and whether its objects
        // can be drawn instanced.
        bool isDrawable = false;
        bool canInstance = false;
        // Its copies this frame, those to draw instanced, and where each
        // level's go in placedCopies once it is a placed batch.
        size_t instancedCount = 0;
        size_t copiesAtLevel[kMaximumInstanceLevels] = {};
        size_t nextCopyAt[kMaximumInstanceLevels] = {};
        // The next group with the same hash, or -1.
        int nextWithSameHash = -1;
    };
    // How the colour pass draws an object, by its entity's slot.
    struct PlacedObject
    {
        enum class Way : unsigned char
        {
            // Not placed: a heightfield's, which the colour pass draws.
            Unplaced,
            Alone,
            Instanced,
            // Past its draw distance, or with nothing to draw.
            Hidden
        };
        Way way = Way::Unplaced;
        // The mesh its distance picked, for one drawn alone.
        const Mesh* mesh = nullptr;
        const GeneratedMeshComponent* generated = nullptr;
        // The mesh a lamp's shadow map draws it with in place of those, for
        // one drawn alone that names a shadow mesh (sands-engine.md E82).
        const Mesh* shadowMesh = nullptr;
    };
    struct ObjectCopy
    {
        unsigned int slot = 0;
        int group = -1;
        PlacedCopy copy;
    };
    std::vector<ObjectGroup> objectGroups;
    std::unordered_map<size_t, int> objectGroupOfHash;
    // The group the last object was found in: the next is mostly of it.
    int lastObjectGroup = -1;
    std::vector<ObjectCopy> objectCopies;
    std::vector<PlacedObject> placedObjects;
    // Places every object, adding to `opaqueCasters` those cast alone and to
    // placedBatches and placedCopies the groups drawn instanced; the heights
    // what is drawn lies between widen `lowest` and `highest`.
    void PlaceObjects(const glm::vec3& cameraEye, float& lowest, float& highest);
    // An object posed by its Animator (skeletal-animation.md D5), placed
    // alone in a mesh of its own, skinned again when its pose changed; past
    // its draw distance, hidden and not skinned. False when it has no pose
    // for the mesh it draws yet, and is placed as any other object is.
    bool PlacePosedObject(unsigned int slot, const TransformComponent& transform,
                          const MeshRendererComponent& render, const AnimatorState& state,
                          const glm::vec3& cameraEye, float& lowest, float& highest);
    // A posed object's mesh, by its AnimatorState's id: the GPU's skin of its
    // last pose (SkinningPass), with the source's parts and the pose's box,
    // and what it was skinned from. Held while an object places it, freed at
    // the end of the first placing that does not.
    struct SkinnedObject
    {
        Mesh mesh;
        const Mesh* source = nullptr;
        std::shared_ptr<const MeshRig> rig;
        unsigned long long poseVersion = 0;
        bool isHeld = false;
    };
    std::unordered_map<unsigned long long, SkinnedObject> skinnedObjects;
    SkinningPass skinningPass;
    // What this frame's posing took (SceneService::PoseAnimators), for
    // PlaceObjects to count.
    float lastPoseMilliseconds = 0.0f;
    // The group of objects drawn as `render` is, made when there is none
    // yet; `own` is the object's own game-made mesh, for a MeshRenderer that
    // names one, whose object is a group of its own.
    int ObjectGroupFor(const MeshRendererComponent& render, const GeneratedMeshComponent* own);
    int MakeObjectGroup(const MeshRendererComponent& render, const GeneratedMeshComponent* own);
    // What MakeObjectGroup keeps of a MeshRenderer: its meshes a level each,
    // their boxes and whether they can be drawn instanced.
    ObjectGroup ResolveObjectLevels(const MeshRendererComponent& render, const GeneratedMeshComponent* own);
    // Every mesh ParticleSystem's particles (scene-objects.md M4), a placed
    // batch each system, after the objects, in the system's
    // MeshRenderer, which each particle's tint multiplies; and counted into
    // LastRasterObjects with the puffs DrawPuffs draws.
    void PlaceParticleSystems(const glm::vec3& cameraEye, float& lowest, float& highest);
    // How this frame draws the object at `slot`; null for one not placed.
    const PlacedObject* PlacedObjectAt(unsigned int slot) const;
    // The depth of every opaque MeshRenderer, as the colour pass writes it,
    // and nothing else: what a path-traced frame's sprites, text and overlay
    // are tested against (path-tracing.md M4).
    void DrawDepthOnly(const glm::mat4& viewProjection);
    // The framebuffers the screen's albedo is drawn into, at this size: four
    // samples, resolved into screenAlbedoTexture (photoreal.md M4a). False
    // when GL will not make them.
    bool EnsureScreenAlbedo(int width, int height);
    // Draws the screen's albedo into the bound target (photoreal.md M4a), by
    // its own program (M6c): every opaque MeshRenderer the camera can see,
    // nearest first, each value handed to GL only when it changes.
    void DrawScreenAlbedo(const glm::mat4& viewProjection);

    // The GPU copy of a game-made mesh, uploaded the first time its version is
    // drawn. A version no entity holds at the end of a frame is released, so a
    // mesh the game replaced or cleared does not stay on the GPU, and one the
    // view leaves out does (sands-engine.md E5).
    const DynamicMesh& GeneratedMeshFor(const GeneratedMeshComponent& generated);
    void ReleaseUnheldGeneratedMeshes();

    // The font a text is drawn in: the project's file it names, read the
    // first time it is drawn or measured (AssetService::FontForName), or the
    // runtime's own when it names none or one that cannot be read; null
    // (said once) when not even that can be.
    const GhostText::Font* FontFor(const std::string& fontName);

    // One text's glyphs, laid out and baked into its font's atlas, into
    // textMesh, in line units about the object's origin, and the atlas's
    // texture to draw them with. False when there is nothing to draw.
    bool BuildTextMesh(const TextRendererComponent& text, GLuint& outAtlasTexture);

    struct CachedGeneratedMesh
    {
        DynamicMesh mesh;
        bool isHeld = false;
    };
    std::unordered_map<unsigned long long, CachedGeneratedMesh> generatedMeshCache;

    // The GPU copy of a ground layer (GroundLayer.h), by the layer's id:
    // which chunk is Full, Bare or in which slot (an RG16UI texel a chunk,
    // its first number 0, 1, or the slot plus 2), and the Partial chunks'
    // texels, a slot each of an R8 array texture. Made whole the first time
    // a frame finds an entity carrying the layer, and fed what changed in it
    // every frame after (UpdateGroundLayers, before the colour pass); a
    // layer no entity carries any longer is let go there.
    struct CachedGroundLayer
    {
        // The layer's CopyVersion it was made at: made again at another.
        unsigned long long copyVersion = 0;
        GLuint chunkTexture = 0;
        // Both entries of every chunk, the texels' and the marks', side by
        // side as the texture holds them: a write of one sends the pair.
        std::vector<GLushort> chunkEntries;
        GLuint texelArray = 0;
        // Every chunk's coverage, side by side as the chunks lie (Full 255,
        // Bare 0), filtered between cells: what a Partial chunk that keeps
        // no texels is drawn from (sands-engine.md E3c).
        GLuint coverageTexture = 0;
        std::vector<int> slotOfChunk;
        std::vector<int> freeSlots;
        // Its marks (sands-engine.md E19b), when it has them: which chunk
        // keeps them in which slot (the second number of the chunk's texel
        // in chunkTexture, E58: 0 for none, the slot plus 1), and the slots,
        // an R8 array texture, or RG8_SNORM with how deep each mark is
        // pressed or raised beside it (E19e, E91), or RGBA8_SNORM with how
        // fresh it is beside those (HasFreshMarks). A chunk keeps a slot
        // while it keeps its marks or its pressed ones.
        GLuint markArray = 0;
        std::vector<int> markSlotOfChunk;
        std::vector<int> freeMarkSlots;
        bool isCarried = false;
    };
    std::unordered_map<unsigned long long, CachedGroundLayer> groundLayerCache;
    void UpdateGroundLayers(const glm::vec3& cameraEye);
    void UploadGroundLayerCoverage(const GroundLayer& layer, GLuint coverageTexture, int chunkIndex);
    void MakeGroundLayer(const GroundLayer& layer, CachedGroundLayer& cached);
    void UpdateGroundLayerChunk(const GroundLayer& layer, CachedGroundLayer& cached, int chunkIndex,
                                const std::vector<GroundLayerRectangle>& rectangles);
    void UploadGroundLayerTexels(const GroundLayer& layer, int chunkIndex, GLuint texelArray, int slot,
                                 const GroundLayerRectangle& rectangle);
    // A layer with a lip sends its texels straightened (GroundLayerStraight,
    // sands-engine.md E57): exactly the rectangle, read with the
    // straightening's reach round it across the chunks' edges; and the
    // texels of the chunks beside one, as far as the reach from what changed
    // in it, which a run of the edge that crosses their side changes too.
    void UploadGroundLayerStraightTexels(const GroundLayer& layer, int chunkIndex, GLuint texelArray, int slot,
                                         const GroundLayerRectangle& rectangle);
    void UploadGroundLayerTexelsBeside(const GroundLayer& layer, CachedGroundLayer& cached, int chunkIndex,
                                       const GroundLayerRectangle& rectangle);
    // What is read for it and what is sent, kept from one upload to the next.
    std::vector<std::uint8_t> groundLayerRead;
    std::vector<std::uint8_t> groundLayerStraightened;
    void MakeGroundLayerMarks(const GroundLayer& layer, CachedGroundLayer& cached);
    void UpdateGroundLayerMarks(const GroundLayer& layer, CachedGroundLayer& cached, int chunkIndex,
                                const std::vector<GroundLayerRectangle>& rectangles);
    void UploadGroundLayerMarks(const GroundLayer& layer, int chunkIndex, GLuint markArray, int slot,
                                const GroundLayerRectangle& rectangle);
    // A layer's marks and pressed marks side by side, as its RG8_SNORM array takes
    // them, a rectangle at a time.
    std::vector<std::uint8_t> markUpload;
    void ReleaseGroundLayer(CachedGroundLayer& cached);
    // What the untextured view (RasterDebug's untextured) draws a ground
    // layer's shade and its night in the hue of: the light in the shade, and
    // the light on level ground.
    struct UntexturedLight
    {
        glm::vec3 shade = glm::vec3(1.0f);
        glm::vec3 level = glm::vec3(1.0f);
    };
    // Binds the layer's copy and hands its numbers to the object program,
    // whose next draw lies the layer on its mesh; in one grey with an
    // `untextured` light. False when it has no copy.
    bool UseGroundLayer(const GroundLayer& layer, const UntexturedLight* untextured);
    // After UseGroundLayer, for a layer on a heightfield: how far from the
    // camera the layer's round edge is drawn (sands-engine.md E57), which is
    // how far the heightfield's finest level is (PlacedHeightfield).
    void UseGroundLayerReach(float finestRangeMetres);
    struct GroundLayerLocations
    {
        GLint hasLayer = -1;
        GLint origin = -1;
        GLint texelMetres = -1;
        GLint texelsPerChunk = -1;
        GLint chunkCount = -1;
        GLint depth = -1;
        GLint color = -1;
        GLint roughness = -1;
        GLint grain = -1;
        GLint grainMetres = -1;
        GLint edgeShade = -1;
        GLint rippleHeight = -1;
        GLint rippleMetres = -1;
        GLint rippleWind = -1;
        GLint slopeLight = -1;
        GLint shadeSlopeLight = -1;
        GLint diffuseRoughness = -1;
        GLint sheen = -1;
        GLint sheenRoughness = -1;
        GLint glow = -1;
        GLint glowColor = -1;
        GLint glowMetres = -1;
        GLint glowRipples = -1;
        GLint glitter = -1;
        GLint glitterMetres = -1;
        GLint glitterSpread = -1;
        GLint glitterWithin = -1;
        GLint largeRippleHeight = -1;
        GLint largeRippleMetres = -1;
        GLint largeRippleCalm = -1;
        GLint largeRippleFar = -1;
        GLint largeRippleFarShare = -1;
        GLint smoothSteeper = -1;
        GLint smoothFrom = -1;
        GLint smoothLeeFrom = -1;
        GLint smoothLeeWhole = -1;
        GLint worldGrainMetres = -1;
        GLint worldGrainRelief = -1;
        GLint worldGrainVariety = -1;
        GLint stoneSpacing = -1;
        GLint stoneMetres = -1;
        GLint stoneBare = -1;
        GLint pebbleSpacing = -1;
        GLint pebbleMetres = -1;
        GLint crumbSpacing = -1;
        GLint crumbMetres = -1;
        GLint crumbAmount = -1;
        GLint crumbReach = -1;
        GLint roadShown = -1;
        GLint roadLine = -1;
        GLint roadShape = -1;
        GLint roadDash = -1;
        GLint roadColor = -1;
        GLint roadPaintColor = -1;
        GLint roadRelief = -1;
        GLint roadSkyTint = -1;
        GLint roadFarDust = -1;
        GLint roadFarDustColor = -1;
        GLint rippleVariety = -1;
        GLint ripplePatchMetres = -1;
        GLint rippleCellMetres = -1;
        GLint rippleCellTurn = -1;
        GLint rippleCellSpread = -1;
        GLint rippleCellSeamMetres = -1;
        GLint scarpMetres = -1;
        GLint scarpWarp = -1;
        GLint scarpLevels = -1;
        GLint scarpHeight = -1;
        GLint scarpSharpness = -1;
        GLint scarpSparseness = -1;
        GLint scarpRippleHeight = -1;
        GLint scarpRippleLevels = -1;
        GLint scarpRipplePatch = -1;
        GLint scarpReach = -1;
        GLint scarpRippleKeep = -1;
        GLint scarpStretch = -1;
        GLint rippleRelief = -1;
        GLint rippleHighlight = -1;
        GLint patchColor = -1;
        GLint patchAmount = -1;
        GLint patchMetres = -1;
        GLint streakAmount = -1;
        GLint streakMetres = -1;
        GLint brushAmount = -1;
        GLint brushMetres = -1;
        GLint brushLength = -1;
        GLint brushContour = -1;
        GLint brushCrispness = -1;
        GLint contourAmount = -1;
        GLint contourMetres = -1;
        GLint contourPixels = -1;
        GLint contourReach = -1;
        GLint contourWobble = -1;
        GLint floorColor = -1;
        GLint floorAmount = -1;
        GLint floorMetres = -1;
        GLint reliefMetres = -1;
        GLint crestColor = -1;
        GLint crestAmount = -1;
        GLint crestMetres = -1;
        GLint footColor = -1;
        GLint footAmount = -1;
        GLint footMetres = -1;
        GLint shadeColor = -1;
        GLint shadeAmount = -1;
        GLint shadeEdge = -1;
        GLint shadeSoftness = -1;
        GLint shadowEdgeColor = -1;
        GLint shadowEdgeAmount = -1;
        GLint shadowEdgeInside = -1;
        GLint shadeSky = -1;
        GLint shadeSkyMetres = -1;
        GLint shadeRipples = -1;
        GLint shadeShare = -1;
        GLint nightToward = -1;
        GLint nightAway = -1;
        GLint nightForm = -1;
        GLint nightLit = -1;
        GLint nightColor = -1;
        GLint nightShare = -1;
        GLint nightBrightness = -1;
        GLint beyond = -1;
        GLint cellTexels = -1;
        GLint lip = -1;
        GLint hasMarks = -1;
        GLint markTexelMetres = -1;
        GLint markTexelsPerChunk = -1;
        GLint markShade = -1;
        GLint markSmoothing = -1;
        GLint markReach = -1;
        GLint hasPressedMarks = -1;
        GLint hasFreshMarks = -1;
        GLint pressedMetres = -1;
        GLint pressedShade = -1;
        GLint coversSides = -1;
        GLint sidesFrom = -1;
        GLint onLevelGround = -1;
        GLint wetness = -1;
        GLint drying = -1;
        GLint wetShade = -1;
        GLint dropMetres = -1;
        GLint deepShade = -1;
        GLint deeperShade = -1;
        GLint deeper = -1;
        GLint strata = -1;
        GLint deep = -1;
        GLint floorRelief = -1;
        GLint floorLight = -1;
        GLint floorStones = -1;
        GLint floorPatches = -1;
        GLint floorSpecial = -1;
        GLint floorLeftColor = -1;
        GLint floorLeft = -1;
        GLint floorPolish = -1;
        GLint floorHeldToPixel = -1;
        GLint floorSkyTint = -1;
        // Dry to the eye (E54), and flowing (E56).
        GLint speckle = -1;
        GLint specklePixels = -1;
        GLint speckleReach = -1;
        GLint grainRelief = -1;
        GLint rippleCrispness = -1;
        GLint markRelief = -1;
        GLint markReliefMetres = -1;
        GLint flowCount = -1;
        GLint flowSpots = -1;
        GLint flow = -1;
        GLint flowSlope = -1;
        // Its round edge and its lip (E57).
        GLint lipMetres = -1;
        GLint lipReach = -1;
        GLint lipShadow = -1;
        GLint lipShade = -1;
        GLint lipCrease = -1;
        GLint lipSwell = -1;
        // Its lines (E55).
        GLint linesShown = -1;
        GLint linesCorner = -1;
        GLint linesCellMetres = -1;
        GLint linesCells = -1;
        GLint linesColor = -1;
        GLint linesOpacity = -1;
        GLint linesHalfWidth = -1;
        GLint linesLeastHalfWidthPixels = -1;
        GLint linesPeriod = -1;
        GLint linesDashShare = -1;
        GLint linesDotRadius = -1;
        GLint linesFillColor = -1;
        GLint linesFillOpacity = -1;
        GLint linesGlow = -1;
        GLint linesReach = -1;
        GLint linesRoundDashes = -1;
        GLint linesBrightness = -1;
        GLint linesSoft = -1;
    };
    GroundLayerLocations groundLayerLocations;
    // Hands the object program a layer's lines (E55): the window of cells
    // round where the camera stood when the layers were last updated.
    void UseGroundLines(const GroundLayer& layer);
    glm::vec3 groundLinesEye = glm::vec3(0.0f);

    // The frame's outline on the ground (E114): the first its layers have,
    // found as they are updated, and handed to the object program once a
    // frame, since what stands on the ground is drawn with it too.
    struct GroundOutlineLocations
    {
        GLint place = -1;
        GLint shape = -1;
        GLint widths = -1;
        GLint amounts = -1;
        GLint ground = -1;
        GLint side = -1;
        GLint color = -1;
        GLint edgeColor = -1;
    };
    GroundOutlineLocations groundOutlineLocations;
    std::optional<GroundOutlineSpec> groundOutline;
    void UseGroundOutline(int targetHeight);

    // The GPU copy of a heightfield (Heightfield.h, sands-engine.md E3b), by
    // its id: its samples, an R16 texture, and the heights every node of
    // every level lies between, for culling. A node of level 0 is
    // HeightfieldGlsl::PatchQuads samples a side, and each level's nodes are
    // twice its children's. Made whole the first time a frame finds it, fed
    // what changed after, and let go once no entity holds it.
    struct CachedHeightfield
    {
        GLuint samples = 0;
        int levelCount = 0;
        // Nodes across X and Z, and their lowest and highest heights in
        // metres, level by level, row by row.
        std::vector<glm::ivec2> nodeCounts;
        std::vector<std::vector<glm::vec2>> nodeHeights;
        // Its detail (sands-engine.md E19a): every chunk's entry (0 none, its
        // slot plus 1), the slots' samples, which slot each chunk holds, and
        // the heights a chunk's detail lies between, which its finest node's
        // box takes in ((1e30, -1e30) for none). With detail, levels finer
        // than level 0 are drawn near the camera, down to this one (0 or
        // less), whose nodes take their box from the level 0 node over them.
        GLuint detailChunks = 0;
        GLuint detailSamples = 0;
        std::vector<int> slotOfChunk;
        std::vector<int> freeSlots;
        std::vector<glm::vec2> detailHeights;
        // Those heights a block of HeightfieldDetailTexels::BlockSamples
        // samples at a time, the least and the most of each, slot after
        // slot: a change reads again only the blocks it touched
        // (sands-engine.md E82). And the level 0 nodes measured since the
        // levels over them last were, a rectangle of nodes each.
        std::vector<std::uint16_t> detailBlockBounds;
        std::vector<HeightfieldRectangle> measuredNodes;
        int finestLevel = 0;
        bool isHeld = false;
        // Its fine window (sands-engine.md E58): the texture, or that this
        // machine cannot hold one (logged once, never tried again); which of
        // its squares of Heightfield::FineStepSamples samples hold anything
        // sent; and how far the fine nodes reach this frame (it is drawn in
        // when more than the heightfield's most lie within reach).
        GLuint fineSamples = 0;
        bool isFineRefused = false;
        std::vector<std::uint8_t> fineSquareSent;
        float fineReachNow = 0.0f;
        bool isFineReachSet = false;
    };
    std::unordered_map<unsigned long long, CachedHeightfield> heightfieldCache;
    // A node the frame draws: its corner and size in world metres, its level,
    // the part of it drawn, the distances its points slide over, and the box
    // that part lies in.
    struct HeightfieldNode
    {
        glm::vec2 corner;
        float size;
        // 0 for the samples' own level, below it the finer ones (E19a).
        int level;
        // -1 all of it; 0 to 3 a quarter; 4 to 19 a sixteenth (4 + 4 * its
        // quarter + which of that quarter's), each counted along X and then
        // along Z (sands-engine.md E58).
        int part;
        glm::vec2 morph;
        glm::vec3 boxMinimum;
        glm::vec3 boxMaximum;
    };
    // A fine node (sands-engine.md E58): a tile of the fine window
    // (Heightfield::FineTilePresent), a sixteenth of a node of the detail's
    // own level, that is drawn as a node of its own. The node it lies in,
    // which of that node's sixteen it is along X and Z, the eight tiles
    // round it that are not drawn fine (a bit each, HeightfieldGlsl's
    // mask), where it is counted across the heightfield, its own box and
    // how far that is from the eye.
    struct HeightfieldFineNode
    {
        glm::vec2 parentCorner;
        float parentSize;
        int level;
        glm::ivec2 place;
        int mask;
        int tileX;
        int tileZ;
        glm::vec3 boxMinimum;
        glm::vec3 boxMaximum;
        float distance;
    };
    // Every heightfield an entity draws this frame, with the nodes its levels
    // chose from the camera; each pass draws those it can see.
    struct PlacedHeightfield
    {
        const Heightfield* heightfield;
        GLuint samples;
        // Its detail's two textures, 0 without.
        GLuint detailChunks;
        GLuint detailSamples;
        // How far from the camera its finest level is drawn, in metres, when
        // that level is its detail's own spacing; 0 when it draws no detail.
        // A ground layer's round edge reaches as far (sands-engine.md E57).
        float finestRangeMetres = 0.0f;
        // The ground layer with a round edge that lies on it, whose edge its
        // finest points are drawn to (GroundLayerGlsl); null without.
        const GroundLayer* roundLayer = nullptr;
        // The nodes the picture draws, and those each of the sun's cascades
        // draws: no finer than the picture draws the nearest ground the
        // cascade shadows (sands-engine.md E19c).
        std::vector<HeightfieldNode> nodes;
        std::vector<HeightfieldNode> castingNodes[SunShadowMap::MaximumCascades];
        // Its fine window (E58): the texture, 0 while nothing reads it, and
        // what every pass that draws it is handed.
        GLuint fineSamples = 0;
        HeightfieldGlsl::FineUse fine;
        // The fine tiles the picture draws, and the first cascade casts
        // where it casts at the detail's own level (castsFine): nodes and
        // castingNodes[0] are split round them. No later cascade casts one.
        std::vector<HeightfieldFineNode> fineNodes;
        bool castsFine = false;
    };
    std::vector<PlacedHeightfield> placedHeightfields;
    glm::vec3 heightfieldEye = glm::vec3(0.0f);
    // Before the shadow pass: each heightfield's GPU copy brought up to date
    // and its nodes chosen from the camera, the heights they lie between
    // widening `lowest` and `highest`; `shadowedFrom` is how near the
    // camera the ground each cascade shadows comes. The fine nodes are
    // those the camera's own view holds (E58).
    void PlaceHeightfields(const glm::vec3& cameraEye, const glm::mat4& cameraViewProjection, const float* shadowedFrom,
                           int cascadeCount, float& lowest, float& highest);
    CachedHeightfield& HeightfieldCopyOf(Heightfield& heightfield);
    // The fine window's texture (E58), every level none; and what changed in
    // the window since the last frame baked and sent, a square's texels
    // cleared first where the window let them go.
    void MakeHeightfieldFine(const Heightfield& heightfield, CachedHeightfield& cached);
    void UpdateHeightfieldFine(Heightfield& heightfield, CachedHeightfield& cached);
    // What the passes are handed of the fine window this frame, and the
    // tiles drawn as nodes of their own: those with a share that the
    // camera's view holds within the fine nodes' reach, nearest first, each
    // with the mask of its neighbours that are not.
    void ChooseHeightfieldFineNodes(const Heightfield& heightfield, CachedHeightfield& cached,
                                    PlacedHeightfield& placed, int finestLevel, const glm::mat4& cameraViewProjection);
    // The finest nodes over the rectangle, from their samples and their
    // chunk's detail; then every coarser level from the finer.
    void MeasureHeightfieldNodes(const Heightfield& heightfield, CachedHeightfield& cached,
                                 const HeightfieldRectangle& rectangle);
    void MeasureHeightfieldLevels(CachedHeightfield& cached);
    void MeasureHeightfieldLevelsOver(CachedHeightfield& cached, const HeightfieldRectangle& leaves);
    void MeasureHeightfieldDetail(const Heightfield& heightfield, CachedHeightfield& cached, int chunkIndex,
                                  const HeightfieldRectangle* rectangles, size_t rectangleCount);
    void MakeHeightfieldDetail(const Heightfield& heightfield, CachedHeightfield& cached);
    void UpdateHeightfieldDetail(const Heightfield& heightfield, CachedHeightfield& cached,
                                 const Heightfield::DetailChange& change);
    void UploadHeightfieldDetail(const Heightfield& heightfield, GLuint detailSamples, int chunkIndex, int slot,
                                 const HeightfieldRectangle& rectangle);
    // The strips of the chunks across the rectangle's edges baked again, where
    // it reaches an edge and the chunk across keeps detail in a slot: a
    // sample's rises read its neighbours, the chunk across's edge included
    // (E22).
    void UploadHeightfieldDetailEdges(const Heightfield& heightfield, CachedHeightfield& cached, int chunkIndex,
                                      const HeightfieldRectangle& rectangle);
    void ReleaseHeightfieldCopy(CachedHeightfield& cached);
    // The nodes of a level's node and its children down to `finestLevel`.
    void ChooseHeightfieldNodes(const Heightfield& heightfield, const CachedHeightfield& cached, int level, int nodeX,
                                int nodeZ, int finestLevel, std::vector<HeightfieldNode>& outNodes);
    // The top-level nodes round the heightfield's own and their children
    // down to `finestLevel`, where ground is drawn past its sides (E90).
    void ChooseHeightfieldBeyondNodes(const Heightfield& heightfield, const CachedHeightfield& cached, int finestLevel,
                                      std::vector<HeightfieldNode>& outNodes);
    // The nodes of the detail's own level that hold a fine node, drawn
    // instead as the quarters and sixteenths of them that hold none
    // (sands-engine.md E58).
    void SplitHeightfieldNodes(const CachedHeightfield& cached, const Heightfield& heightfield,
                               std::vector<HeightfieldNode>& nodes, const std::vector<HeightfieldFineNode>& fineNodes);
    const PlacedHeightfield* PlacedHeightfieldOf(const Heightfield* heightfield) const;
    // The nodes a view-projection can see, streamed and drawn in one
    // instanced call for the fine nodes (E58), one for the whole nodes, one
    // for each quarter and one for each sixteenth, by the program that is
    // current, its heightfield uniforms already set and `locations` theirs;
    // into a sun's cascade, `casterCascade`, only those that can shadow its
    // slice.
    void DrawHeightfieldNodes(const PlacedHeightfield& placed, const std::vector<HeightfieldNode>& nodes,
                              const std::vector<HeightfieldFineNode>& fineNodes,
                              const HeightfieldGlsl::Locations& locations, const glm::mat4& cullViewProjection,
                              int casterCascade = -1);
    void ReleaseUnheldHeightfields();
    void MakeHeightfieldPatch();
    // The grid every node is drawn with, its indices a sixteenth of it after
    // another, the four of a quarter together, and the stream of nodes a
    // draw reads (8 floats a node).
    GLuint heightfieldPatchVertexArray = 0;
    GLuint heightfieldPatchVertices = 0;
    GLuint heightfieldPatchIndices = 0;
    GLuint heightfieldNodeBuffer = 0;
    std::vector<float> heightfieldNodeStream;
    // A detail rectangle's texels baked for the GPU (E22): height, the rise
    // east, the rise south, and a spare, 16 bits each; kept, so a frame's
    // uploads allocate nothing.
    std::vector<std::uint16_t> heightfieldDetailStaging;
    HeightfieldGlsl::Locations heightfieldLocations;
    // The ground's own variant of the object program.
    GroundProgram groundProgram;
    // The pictures painted on surfaces.
    SceneDecals decals;
    // The fine window's uploads (E58): a rectangle's texels as baked, kept,
    // so a frame's uploads allocate nothing; a square of none; the tiles
    // chosen this frame, a byte a tile of the square of tiles in reach, for
    // their neighbours' masks; no fine nodes, for a pass that draws none;
    // and what this machine allows: GL_MAX_TEXTURE_SIZE and
    // GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS.
    Heightfield::FineTexels heightfieldFineTexels;
    std::vector<std::uint16_t> heightfieldFineZeros;
    std::vector<std::uint8_t> heightfieldFineTileGrid;
    const std::vector<HeightfieldFineNode> heightfieldNoFineNodes;
    int heightfieldFineLimits[2] = {0, 0};

    SceneService& scene;
    SceneViewMatrices lastView;
    bool resourcesReady = false;
    GLuint shaderProgram = 0;
    GLint locMvp = -1;
    GLint locModel = -1;
    GLint locNormalMatrix = -1;
    GLint locInstanced = -1;
    GLint locJointTinted = -1;
    GLint locViewProjection = -1;
    GLint locColor = -1;
    GLint locHasTexture = -1;
    GLint locTexture = -1;
    GLint locTiling = -1;
    GLint locStochastic = -1;
    GLint locGroundRoadMesh = -1;
    GLint locSunDirection = -1;
    GLint locSunColor = -1;
    GLint locSunIntensity = -1;
    GLint locExposure = -1;
    GLint locLampGlass = -1;
    GLint locAmbient = -1;
    // The light's colours (Sands E27): the fill from below, the shade's hue
    // and the sun's edge, each with whether the scene names it.
    GLint locHasBounce = -1;
    GLint locBounce = -1;
    GLint locHasShade = -1;
    GLint locShadeTint = -1;
    GLint locShadeAmount = -1;
    // What stands' own light (Sands E107): its fill's strength, and its
    // shade's hue and amount with whether the scene names them.
    GLint locStandingFill = -1;
    GLint locHasStandingShade = -1;
    GLint locStandingShadeTint = -1;
    GLint locStandingShadeAmount = -1;
    GLint locHasSunEdge = -1;
    GLint locSunEdgeColor = -1;
    GLint locSunEdgeWidth = -1;
    // A stylised light (Sands E28): the cel step and the rim.
    GLint locHasCel = -1;
    GLint locCelEdge = -1;
    // The light through a ramp of designed colours (E61b).
    GLint locHasLightRamp = -1;
    GLint locLightRampShade = -1;
    GLint locLightRampTurn = -1;
    GLint locLightRampLit = -1;
    GLint locLightRampEdge = -1;
    GLint locLightRampSoftness = -1;
    GLint locLightRampAmount = -1;
    GLint locLightRampHighlight = -1;
    GLint locLightRampGrain = -1;
    GLint locLightRampGrainPixels = -1;
    // What stands painted (E61d).
    GLint locHasMeshPaint = -1;
    GLint locMeshPaintStrokes = -1;
    GLint locMeshPaintStrokeMetres = -1;
    GLint locMeshPaintEdges = -1;
    GLint locMeshPaintFlatten = -1;
    GLint locMeshPaintReach = -1;
    GLint locCelWidth = -1;
    GLint locCelAmount = -1;
    GLint locCelBands = -1;
    GLint locCelShine = -1;
    GLint locCelNear = -1;
    // A scene's lamps (Sands E71): how many are drawn, each one's place and
    // reach, and its light.
    static constexpr int MostLocalLights = 8;
    GLint locLocalLightCount = -1;
    GLint locLocalLightPlace = -1;
    GLint locLocalLightColor = -1;
    GLint locLocalLightCone = -1;
    // A file's part's other maps and ways (graphics-quality.md M5).
    struct MaterialMapLocations
    {
        GLint hasEmissiveMap = -1;
        GLint hasOcclusionMap = -1;
        GLint occlusionStrength = -1;
        GLint alphaCutoff = -1;
        GLint doubleSided = -1;
        GLint uvTransform = -1;
        // What it is made of (materials.md M2).
        GLint ownCoat = -1;
        GLint coat = -1;
        GLint coatRoughness = -1;
        GLint sheenColor = -1;
        GLint sheenRoughness = -1;
        GLint detailKind = -1;
        GLint detailMetres = -1;
        GLint detailStrength = -1;
    };
    MaterialMapLocations materialMapLocations;
    GLint locLocalLightInner = -1;
    // The scene's lamps as the GPU takes them (graphics-quality.md M4), the
    // environment's and every Light component's: its place and reach, its
    // light, the way a spot points with its outer cone's cosine (-2 for a
    // lamp that lights every way), and its inner cone's cosine.
    struct LampGpu
    {
        glm::vec4 placeRange = glm::vec4(0.0f);
        glm::vec4 color = glm::vec4(0.0f);
        glm::vec4 directionCone = glm::vec4(0.0f, -1.0f, 0.0f, -2.0f);
        glm::vec4 extra = glm::vec4(-2.0f, -1.0f, 0.0f, 0.0f);
    };
    std::vector<LampGpu> frameLamps;
    // The environment's lampShare this frame, which every lamp's light is
    // times.
    float frameLampShare = 1.0f;
    // Sorted into the view's clusters by a compute pass, where the GL has
    // one: the clusters across, down and deep, the most lamps one lists, and
    // the most lamps a frame takes.
    static constexpr int ClusterColumns = 16;
    static constexpr int ClusterRows = 9;
    static constexpr int ClusterSlices = 24;
    static constexpr int MostClusterLamps = 128;
    static constexpr int MostLamps = 4096;
    bool areLampsClustered = false;
    GLuint clusterProgram = 0;
    GLuint lampBuffer = 0;
    GLuint clusterCountBuffer = 0;
    GLuint clusterLampBuffer = 0;
    glm::vec2 clusterDepths = glm::vec2(0.5f, 600.0f);
    glm::vec3 clusterForward = glm::vec3(0.0f, 0.0f, -1.0f);
    // The object program's lines that turn the clusters on: none where the
    // GL has no compute.
    std::string ClusteredLampsHeader() const;
    void GatherLamps(const EnvironmentSpec& environment);
    // A lamp for this frame: its place, colour, candela and reach, the way it
    // points, and its outer and inner cones' cosines (-2 for every way).
    void AddFrameLamp(const glm::vec3& position, const std::string& colorHex, float intensity, float range,
                      const glm::vec3& direction, float cosOuter, float cosInner);
    // Every Light component's lamp, added.
    void GatherLightComponents();
    void ClusterLamps(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cameraEye, int targetWidth,
                      int targetHeight);
    void ReleaseLampClusters();
    // The lamps' shadows (graphics-quality.md M4): one depth atlas of tiles,
    // a spot's one and a point's six (its cube's faces), for the `mostLamps`
    // casting lamps nearest the camera; a lamp keeps its tiles while it
    // stands still, and they are drawn again only when what is in its reach
    // has moved. Each lamp's first tile goes into its extra.y.
    void DrawLampShadows(const glm::vec3& cameraEye, int mostLamps);
    struct LampShadowTileGpu
    {
        glm::mat4 viewProjection = glm::mat4(1.0f);
        glm::vec4 tile = glm::vec4(0.0f);
    };
    struct LampShadowSlot
    {
        glm::vec4 placeRange = glm::vec4(0.0f);
        glm::vec4 directionCone = glm::vec4(0.0f);
        int firstTile = 0;
        int tileCount = 0;
        double change = -1.0;
        bool isSeen = false;
    };
    static constexpr int LampShadowAtlasSide = 4096;
    static constexpr int LampShadowTileSide = 512;
    static constexpr int LampShadowTiles = (LampShadowAtlasSide / LampShadowTileSide) * (LampShadowAtlasSide / LampShadowTileSide);
    std::vector<LampShadowTileGpu> lampShadowTiles;
    std::vector<LampShadowSlot> lampShadowSlots;
    // The casting lamp the next frame's drawing starts from.
    size_t lampShadowTurn = 0;
    GLuint lampShadowAtlas = 0;
    GLuint lampShadowFramebuffer = 0;
    GLuint lampShadowBuffer = 0;
    GLuint lampShadowProgram = 0;
    GLint locHasRim = -1;
    GLint locRim = -1;
    GLint locRimPower = -1;
    GLint locSkyReflection = -1;
    GLint locAlphaIsFillShare = -1;
    // The camera's look (Sands E27) in the object program and the sky's.
    CameraLooks::Locations objectLook;
    CameraLooks::Locations skyLook;
    GLint locCameraPosition = -1;
    GLint locRoughness = -1;
    GLint locEmissive = -1;
    GLint locSoftLight = -1;
    GLint locShine = -1;
    GLint locMetallic = -1;
    GLint locHasNormalMap = -1;
    GLint locNormalMap = -1;
    GLint locNormalScale = -1;
    GLint locHasMetallicRoughnessMap = -1;
    GLint locMetallicRoughnessMap = -1;
    GLint locOpaqueTexture = -1;
    GLint locTransmission = -1;
    GLint locIor = -1;
    GLint locBehindBlur = -1;
    GLint locBehindTexel = -1;
    GLint locFrontFacesOnly = -1;
    // A path-traced frame's depth pass: a transform, and no colour.
    GLuint depthOnlyProgram = 0;
    GLint locDepthOnlyMvp = -1;
    GLint locDepthOnlyModel = -1;
    // What the last traced frame made of each entity, by the entity's index,
    // kept while what it was made from is the same (path-tracing.md M5: a
    // city's thousands of buildings stand still, and remaking their matrices,
    // keys and colours was most of a frame's gathering). An entry is checked
    // against its inputs, not its entity, so one an entity made again (a
    // scene applied again) inherits is still right.
    struct TracedEntity
    {
        bool isKnown = false;
        // The Transform it was made from: position, rotation, scale.
        float transformValues[10] = {};
        // As raster draws it, and as traced: each axis kept at a millionth of
        // the largest; false when there is no largest (scaled to nothing).
        glm::mat4 rasterModel = glm::mat4(1.0f);
        glm::mat4 tracedModel = glm::mat4(1.0f);
        glm::mat3 normalMatrix = glm::mat3(1.0f);
        bool hasScale = false;
        unsigned long long generatedVersion = 0;
        std::string meshKey;
        std::string colorHex;
        bool hasAlbedo = false;
        glm::vec3 albedo = glm::vec3(1.0f);
    };
    std::vector<TracedEntity> tracedEntities;
    // The entry for the entity at `slot` (its index in the registry), made
    // again when its Transform is not the one it was made from.
    TracedEntity& TracedEntityFor(unsigned int slot, const TransformComponent& transform);
    // The unlit program SpriteRenderers are drawn by.
    GLuint spriteProgram = 0;
    GLint locSpriteMvp = -1;
    GLint locSpriteModel = -1;
    GLint locSpriteShape = -1;
    GLint locSpriteColor = -1;
    GLint locSpriteHalfSize = -1;
    GLint locSpriteCornerRadius = -1;
    GLint locSpriteArc = -1;
    GLint locSpriteOutlineWidth = -1;
    GLint locSpriteOutlineColor = -1;
    GLint locSpriteFill = -1;
    GLint locSpriteSoftness = -1;
    GLint locSpriteGlyphSoftness = -1;
    GLint locSpriteIsBackdrop = -1;
    GLint locSpriteTargetSize = -1;
    MeshLibrary meshLibrary;
    // The text package's state: an atlas for each font a text is drawn in
    // (GL, made with the first text drawn in it; the fonts are AssetService's,
    // kept until the project closes, after this renderer is gone), and the
    // mesh one text at a time is uploaded into.
    std::unordered_map<const GhostText::Font*, std::unique_ptr<GhostText::GlyphAtlas>> glyphAtlases;
    bool hasReportedFullAtlas = false;
    DynamicMesh textMesh;
    // The default size: 4096 texels across the Game view's 24 m stage.
    SunShadowMap shadowMap;
    // What draws a scene that asks to be path traced (path-tracing.md).
    PathTracer pathTracer;
    // A scene's ambient occlusion (sands-engine.md E29), between the opaque
    // pass and the see-through one.
    AmbientOcclusion ambientOcclusion;
    // The frame's light, kept apart from the target's colour until the last
    // pass (graphics-quality.md M1).
    LightTarget lightTarget;
    // What is behind a frosted part, for it to show blurred.
    BehindGlass behindGlass;
    // A heightfield's shadow past the cascades (graphics-quality.md M3), the
    // first heightfield the frame placed, and whether this frame has one.
    TerrainShadow terrainShadow;
    bool hasTerrainShadow = false;
    // The shade dust casts (sands-engine.md E121), and the puffs that cast it
    // this frame.
    DustShadow dustShadow;
    std::vector<DustShadow::Caster> dustCasters;
    bool hasDustShadow = false;
    void GatherDustCasters();
    // The sky all round, as a cube (graphics-quality.md M3): what a metal
    // and a surface with a sky reflection reflect of it, in place of the
    // fill's one colour. A physical sky's alone, drawn by the sky program
    // without its clouds or its sun's disk, six faces every few frames, its
    // coarser levels for rougher surfaces.
    void UpdateSkyCube(const glm::vec3& sunDirection, int toneMapping, float keepColor, const CameraLook& look);
    void ReleaseSkyCube();
    // The world round the camera drawn into a cube of the sky cube's size
    // (graphics-quality.md M3), a face a frame: the sky cube's face, then
    // the ground (WorldCubeGround) and every placed object over it, lit by the sun and the
    // fill and hazed as the picture is, without textures' detail (a
    // texture's mean colour) or shadows but the ground's far shadow, and the
    // sea where it is what lies under the camera (SeaShareUnder); in a world
    // with neither a heightfield nor a sea over a level ground of the scene's
    // bounceColor, or the sky's own. What a metal and a sky reflection read
    // in place of the sky cube, and what stands takes its fill from, once
    // each face has been drawn.
    void UpdateWorldCube(const glm::vec3& cameraEye, const glm::vec3& sunDirection, const glm::vec3& sunLight,
                         const glm::vec3& ambient, float fillStrength, bool hasTerrainShadow);
    void ReleaseWorldCube();
    GLuint worldCubeTexture = 0;
    GLuint worldCubeFramebuffer = 0;
    GLuint worldCubeReadFramebuffer = 0;
    GLuint worldCubeDepth = 0;
    GLuint worldCubeProgram = 0;
    bool hasWorldCubeProgramFailed = false;
    // A heightfield's ground as the cube draws it: a grid of 113 points a
    // side over all of it, a quarter of a metre apart round the camera and
    // wider the further off, its heights read on the CPU (Heightfield::
    // HeightAt), made again every sixty faces, as the sand moves, and a round
    // of six after the camera has left its middle. Not the
    // picture's nodes: those drawn through this program stopped NVIDIA's
    // driver, and a face's pixel is a degree and a half.
    struct WorldCubeGround
    {
        const Heightfield* heightfield = nullptr;
        GLuint vertexArray = 0;
        GLuint vertexBuffer = 0;
        GLuint indexBuffer = 0;
        GLsizei indexCount = 0;
        int facesSinceMade = 0;
        // Where the camera was when it was made.
        float middleX = 0.0f;
        float middleZ = 0.0f;
        bool isSeen = false;
    };
    std::vector<WorldCubeGround> worldCubeGrounds;
    void MakeWorldCubeGround(const Heightfield& heightfield, const glm::vec3& cameraEye, WorldCubeGround& ground);

    // A camera's feed (CameraSpec::feedWidth): the picture a Camera with a
    // feed draws of its own, which a texture or a sprite shows by the name
    // "camera:<its object's name>" (AssetService::SetLivePicture). Drawn once
    // the objects are placed and the lamps gathered, by a program of its own
    // into a target of its own: every opaque MeshRenderer as the picture
    // placed it, lit by the sun, the fill and the kCameraFeedLamps lamps
    // nearest the camera, with no shadow, glowing as its material glows, and
    // hazed and tinted over distance as the picture is; then, for a feed with
    // a look, through the look's program into the texture that is shown. Its
    // rows are laid as a loaded image's are, the bottom one first, so a
    // mesh's UVs and a sprite show it the way up they show a file. A feed whose
    // camera is gone, or asks for none, is released by the first frame that
    // does not draw it.
    struct CameraFeed
    {
        // What the world is drawn into, and what is shown: the same texture
        // for a feed shown as drawn, the look's target for one with a look.
        GLuint worldTexture = 0;
        GLuint worldFramebuffer = 0;
        GLuint depth = 0;
        GLuint texture = 0;
        GLuint lookFramebuffer = 0;
        int width = 0;
        int height = 0;
        bool hasLook = false;
        bool isHeld = false;
    };
    std::unordered_map<std::string, CameraFeed> cameraFeeds;
    GLuint cameraFeedProgram = 0;
    GLuint cameraFeedLookProgram = 0;
    GLuint cameraFeedVertexArray = 0;
    // Counted a frame that draws a feed: what a look's noise moves by.
    unsigned int cameraFeedFrame = 0;
    // `background` is what shows where nothing is drawn, as it is written to
    // the screen; `exposure` what the light is times before the feed's own
    // tone curve.
    void DrawCameraFeeds(const glm::vec3& sunDirection, const glm::vec3& sunLight, const glm::vec3& ambient,
                         const glm::vec3& background, float exposure);
    bool EnsureCameraFeedPrograms();
    bool EnsureCameraFeed(CameraFeed& feed, int width, int height, bool hasLook);
    // Its GL objects freed; and, released, its name taken back as well.
    void FreeCameraFeed(CameraFeed& feed);
    void ReleaseCameraFeed(const std::string& name, CameraFeed& feed);
    void ReleaseCameraFeeds();
    int worldCubeNextFace = 0;
    // How many faces have been drawn since the cube was made: it is read
    // once all six have.
    int worldCubeFacesDrawn = 0;
    GLuint skyCubeTexture = 0;
    GLuint skyCubeFramebuffer = 0;
    int skyCubeFramesKept = 0;
    bool hasSkyCube = false;

    // A physical sky (photoreal.md M2a): the atmosphere, computed again only
    // when its parameters or its sun change (UpdateSky, which says whether its
    // tables changed and bumps skyVersion), the GL copy of its sky-view table,
    // and the program that draws it behind the Game view, the sun's disk in
    // it. New parameters build every table there and then; a sun that moves
    // only has its own tables built, on skyBuilder's thread, each time it
    // rises or sets by kSkySunStepDegrees and once more where it stops
    // (sands-engine.md E6). `pixelAngle` is the angle a pixel spans at the
    // view's centre, which the stars' size is a share of (Sands E46).
    bool UpdateSky(const AtmosphereParameters& parameters, const glm::vec3& sunDirection);
    void UploadSky();
    // The world's bend this frame (WorldBend.h), none unless the scene names
    // one, and the view-projection's second column, which lowers a point of
    // the picture. UseBend gives a program both, or none of it.
    WorldBend frameBend;
    glm::vec4 frameBendUp = glm::vec4(0.0f);
    void UseBend(GLuint program, bool isBent) const;
    void DrawSky(const glm::mat4& viewProjection, int targetWidth, int targetHeight, const glm::vec3& sunDirection,
                 const glm::vec3& sunDiskRadiance, float exposure, int toneMapping, float keepColor,
                 const CameraLook& look, float pixelAngle);
    Atmosphere atmosphere;
    AtmosphereParameters skyParameters;
    glm::vec3 skySunDirection = glm::vec3(0.0f);
    unsigned long long skyVersion = 0;
    AtmosphereBuilder skyBuilder;
    // The sun the newest sun tables were asked for, normalised as the
    // atmosphere keeps it; and the builds taken since the sun last stood
    // still, with the longest, for the line logged when it stops.
    glm::vec3 skyRequestedSun = glm::vec3(0.0f);
    int skySunBuilds = 0;
    float skySunLongestBuild = 0.0f;
    GLuint skyTexture = 0;
    // Its aerial perspective's two tables (photoreal.md M6a), 3D textures
    // the object shader and the traced picture's composite both read.
    GLuint aerialScatteringTexture = 0;
    GLuint aerialExtinctionTexture = 0;
    GLuint skyProgram = 0;
    GLuint skyVertexArray = 0;
    // The screen's albedo, for a real-time traced picture's texture
    // (photoreal.md M4a).
    GLuint screenAlbedoMultisampleFramebuffer = 0;
    GLuint screenAlbedoColorRenderbuffer = 0;
    GLuint screenAlbedoObjectRenderbuffer = 0;
    GLuint screenAlbedoDepthRenderbuffer = 0;
    GLuint screenAlbedoFramebuffer = 0;
    GLuint screenObjectFramebuffer = 0;
    GLuint screenAlbedoTexture = 0;
    // Which entity each pixel is (its slot plus one; 0 for none), its samples
    // averaged, so a pixel two entities share holds neither's number.
    GLuint screenObjectTexture = 0;
    // Its depth, one sample a pixel, which the traced picture's composite
    // finds each pixel's distance in for the aerial perspective (M6a).
    GLuint screenDepthTexture = 0;
    int screenAlbedoWidth = 0;
    int screenAlbedoHeight = 0;
    GLuint screenProgram = 0;
    struct ScreenLocations
    {
        GLint mvp = -1;
        GLint color = -1;
        GLint hasTexture = -1;
        GLint tiling = -1;
        GLint stochastic = -1;
        GLint roughness = -1;
        GLint metallic = -1;
        GLint hasMetallicRoughnessMap = -1;
        GLint transmission = -1;
        GLint objectNumber = -1;
    };
    ScreenLocations screenLocations;
    GLint locHasAerialPerspective = -1;
    GLint locAerialSunDirection = -1;
    GLint locAerialDistanceScale = -1;
    GLint locAerialRadianceScale = -1;
    GLint locSkyInverseViewProjection = -1;
    GLint locSkyViewportSize = -1;
    GLint locSkySunDirection = -1;
    GLint locSkySunDisk = -1;
    GLint locSkySunDiskCosine = -1;
    GLint locSkyExposure = -1;
    GLint locSkyToneMapping = -1;
    GLint locToneMapping = -1;
    // AgX's brightness in the light's own colour (Sands E31), in both.
    GLint locSkyKeepColor = -1;
    GLint locKeepColor = -1;
    // A stylised horizon (Sands E33), the sky program's.
    GLint locSkyHorizonTint = -1;
    GLint locSkyHorizonAmount = -1;
    GLint locSkyHorizonSine = -1;
    GLint locSkyView = -1;

    // A haze over distance and a layer of clouds (Sands E35): what a frame
    // makes of them from its environment and its light, for the object
    // program and the sky program alike, which each find them by the same
    // names (FindHazeAndClouds); the sky's own ones the object program has
    // not. Off unless the scene names each, and the haze in the Game view
    // only, as the air's perspective is.
    struct HazeAndClouds
    {
        bool hasHaze = false;
        glm::vec3 hazeRadiance = glm::vec3(0.0f);
        float hazeAmount = 0.0f;
        float hazeStart = 0.0f;
        float hazeDistance = 1.0f;
        float hazeSine = 0.1f;
        // A tint over distance (Sands E44): the colour a lit surface's light
        // is multiplied by at most, how much of it at most, from how far, and
        // how far past that it comes to 63 % of the most. The Game view only,
        // as the haze; the sky program has none of it.
        bool hasDistanceTint = false;
        glm::vec3 distanceTint = glm::vec3(1.0f);
        float distanceTintAmount = 0.0f;
        float distanceTintStart = 0.0f;
        float distanceTintDistance = 1.0f;
        float distanceTintFlatten = 0.0f;
        bool hasClouds = false;
        // The pattern's place for a point of the world, along the clouds'
        // length and across it in its repeats (Sands E50), where the offset
        // has moved it there, and how far across a long cloud wanders.
        glm::mat2 cloudFrame = glm::mat2(1.0f);
        glm::vec2 cloudOffset = glm::vec2(0.0f);
        float cloudBend = 0.0f;
        // Drawn as cloud is (Sands E50): how much its wisps fray it, and how
        // deep it is where thickest, 0 a picture's cover.
        float cloudWisps = 0.0f;
        float cloudThickness = 0.0f;
        float cloudHeight = 0.0f;
        float cloudThreshold = 1.0f;
        float cloudSoftness = 0.1f;
        float cloudShadow = 0.0f;
        glm::vec3 cloudLit = glm::vec3(0.0f);
        glm::vec3 cloudShade = glm::vec3(0.0f);
        glm::vec2 cloudSunward = glm::vec2(0.0f);
        // Drawn as a picture's (Sands E44), where the scene names a shade
        // colour: the width in metres of each cloud's underside, its shade;
        // 0, the shade where more cloud lies toward the sun.
        float cloudUnderside = 0.0f;
        // Clouds as a volume (Sands E51), in place of the layer: CloudVolume's
        // settings; whether this frame has their picture, the Game view's
        // under a physical sky; and the light of the sky above and the
        // ground below them, as a white face looking up and one looking down
        // give it back.
        bool hasCloudVolume = false;
        bool hasCloudPicture = false;
        CloudVolume::Settings cloudVolumeSettings;
        glm::vec3 cloudSkyLight = glm::vec3(0.0f);
        glm::vec3 cloudGroundLight = glm::vec3(0.0f);
        // What the sun's light in them is multiplied by, the scene's lit
        // colour (white unless named), and the sky's and ground's, its shade
        // colour: a painter's hold on a physical cloud's colours.
        glm::vec3 cloudSunTint = glm::vec3(1.0f);
        glm::vec3 cloudAmbientTint = glm::vec3(1.0f);
        // One air (Sands E89), in the Game view where the scene names it, in
        // place of the haze and the tint (both off while it is on): the
        // sky's light at the horizon away from the sun and the glow added
        // toward it, as the paint draws them (ResolveAir), the glow's angle
        // to a third, the sun's direction, the density a metre at y = 0 and
        // its falloff a metre of height, where it starts, the most it takes,
        // and the frame's far plane, where it takes all.
        bool hasAir = false;
        glm::vec3 airHorizon = glm::vec3(0.0f);
        glm::vec3 airGlow = glm::vec3(0.0f);
        float airGlowRadians = 1.0f;
        glm::vec3 airSunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        float airDensity = 0.0f;
        float airFalloff = 0.0f;
        float airStart = 0.0f;
        float airAmount = 0.0f;
        float airFar = 0.0f;
        // A thin mist lying low (Sands, 2027-01-02), in the Game view where
        // the scene names one: its light, then its density a metre at y = 0,
        // its falloff a metre of height, where it starts and where it has
        // faded out, and the most it takes and its wisps.
        bool hasMist = false;
        glm::vec3 mistLight = glm::vec3(0.0f);
        glm::vec4 mistShape = glm::vec4(0.0f);
        glm::vec2 mistLook = glm::vec2(0.0f);
    };
    struct HazeAndCloudLocations
    {
        GLint hasHaze = -1;
        GLint hazeRadiance = -1;
        GLint hazeAmount = -1;
        GLint hazeStart = -1;
        GLint hazeDistance = -1;
        GLint hazeSine = -1;
        GLint hasDistanceTint = -1;
        GLint distanceTint = -1;
        GLint distanceTintAmount = -1;
        GLint distanceTintStart = -1;
        GLint distanceTintDistance = -1;
        GLint distanceTintFlatten = -1;
        GLint hasClouds = -1;
        GLint cloudPattern = -1;
        GLint cloudFrame = -1;
        GLint cloudOffset = -1;
        GLint cloudBend = -1;
        GLint cloudWisps = -1;
        GLint cloudThickness = -1;
        GLint cloudHeight = -1;
        GLint cloudThreshold = -1;
        GLint cloudSoftness = -1;
        GLint cloudShadow = -1;
        GLint cloudLit = -1;
        GLint cloudShade = -1;
        GLint cloudSunward = -1;
        GLint cloudUnderside = -1;
        // Clouds as a volume (Sands E51): whether they are one, where its
        // shadow map lies (read through the pattern's sampler, on the
        // pattern's unit), and the sky program's picture of them, its
        // sampler on that unit too.
        GLint cloudVolume = -1;
        GLint cloudShadowFrame = -1;
        GLint cloudPicture = -1;
        GLint hasAir = -1;
        GLint airHorizon = -1;
        GLint airGlow = -1;
        GLint airGlowRadians = -1;
        GLint airSunDirection = -1;
        GLint airDensity = -1;
        GLint airFalloff = -1;
        GLint airStart = -1;
        GLint airAmount = -1;
        GLint airFar = -1;
        GLint hasMist = -1;
        GLint mistLight = -1;
        GLint mistShape = -1;
        GLint mistLook = -1;
    };
    static HazeAndCloudLocations FindHazeAndClouds(GLuint program);
    // This frame's haze and clouds, into frameHazeAndClouds: the sun's light
    // on a face turned to it and the fill's, as the object program lights
    // with them, and whether the Game view is drawn, where alone the haze is.
    void ResolveHazeAndClouds(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                              const glm::vec3& sunLight, const glm::vec3& fillLight, bool isGameView);
    // What a program reads on the clouds' unit where they are a volume (Sands
    // E51): the sky program their picture, the object and puff programs
    // their shadow map.
    enum class CloudVolumeImage
    {
        ShadowMap,
        Picture
    };
    // Hands the frame's haze and clouds to the program in use, the pattern
    // bound on `patternUnit`, which the program's sampler is set to; for a
    // volume, the image `volumeImage` names in its place.
    void UseHazeAndClouds(const HazeAndCloudLocations& locations, int patternUnit,
                          CloudVolumeImage volumeImage) const;
    HazeAndCloudLocations objectHazeAndClouds;
    HazeAndCloudLocations skyHazeAndClouds;
    GLint locSkyCameraPosition = -1;
    HazeAndClouds frameHazeAndClouds;
    // The clouds' pattern, an R8 texture that repeats, made the first time a
    // scene asks for clouds (MakeCloudPatternTexels) and kept; made again
    // when a scene asks for another detail (Sands E44), the octaves it sums.
    GLuint cloudPattern = 0;
    int cloudPatternOctaves = 0;
    // Clouds as a volume (Sands E51): their noises, picture and shadow map,
    // made the first time a scene asks for them.
    CloudVolume cloudVolume;

    // A painted sky (Sands E44): what a frame makes of the scene's paint, its
    // three colours lit as a level surface of each is, the sun's own light
    // round it, and how far the sky is taken from the atmosphere's to it;
    // none (amount 0) unless the scene names one. And its stars (Sands E46):
    // the light of the brightest, six times a white level surface's, times
    // their amount (black, none, unless the scene names them), the cells a side of
    // their cube is cut into, and the share of those cells that hold one.
    // Resolved where the haze is, with the frame's light, and handed to the
    // sky program by DrawSky.
    struct SkyPaint
    {
        float amount = 0.0f;
        glm::vec3 zenith = glm::vec3(0.0f);
        glm::vec3 middle = glm::vec3(0.0f);
        glm::vec3 horizon = glm::vec3(0.0f);
        float middleSine = 0.34f;
        glm::vec3 glow = glm::vec3(0.0f);
        float glowRadians = 0.17f;
        glm::vec3 starLight = glm::vec3(0.0f);
        float starCells = 64.0f;
        float starShare = 0.0f;
        float starSize = 1.0f;
        // A Milky Way, none (amount 0) unless the scene names one: its two
        // colours lit as the paint's are, the pole of its circle, the way
        // it rises highest, and its width's angle.
        float milkyWayAmount = 0.0f;
        glm::vec3 milkyWayColor = glm::vec3(0.0f);
        glm::vec3 milkyWayHeart = glm::vec3(0.0f);
        glm::vec3 milkyWayPole = glm::vec3(0.0f, 0.0f, 1.0f);
        glm::vec3 milkyWayTop = glm::vec3(0.0f, 1.0f, 0.0f);
        float milkyWayWidth = 0.2f;
        // A moon, none (amount 0) unless the scene names one: where it
        // stands, its half-width's angle, its face's and its seas' light, and
        // its own light round it.
        float moonAmount = 0.0f;
        glm::vec3 moonDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        float moonRadius = 0.05f;
        glm::vec3 moonColor = glm::vec3(0.0f);
        glm::vec3 moonShade = glm::vec3(0.0f);
        glm::vec3 moonGlow = glm::vec3(0.0f);
        float moonGlowRadians = 0.15f;
    };
    void ResolveSkyPaint(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                         const glm::vec3& sunLight, const glm::vec3& fillLight);
    // Its Milky Way and its moon, by the light a level surface is given.
    void ResolveNightSky(const EnvironmentSpec& environment, const glm::vec3& level);
    SkyPaint frameSkyPaint;
    // One air (Sands E89): what the frame makes of the scene's, after its
    // haze and its paint, whose sky its light is; the haze and the tint off
    // while it is on.
    void ResolveAir(const EnvironmentSpec& environment, const glm::vec3& sunDirection, const glm::vec3& sunLight,
                    const glm::vec3& fillLight, bool isGameView);
    // The scene's low mist (Sands, 2027-01-02), after its air, whose
    // brightness it takes.
    void ResolveMist(const EnvironmentSpec& environment, const glm::vec3& sunDirection, const glm::vec3& sunLight,
                     const glm::vec3& fillLight, bool isGameView);
    // Its uniforms in a program that declares AirGlsl's, found by name.
    void UseAirIn(GLuint program) const;
    // AirGlsl: the uniforms and the sums, spliced after a program's own.
    static const char* AirGlsl();
    GLint locSkyPaintAmount = -1;
    // How far a volume's outline is drawn as an edge (Sands E70).
    GLint locSkyCloudCrisp = -1;
    float frameCloudCrisp = 0.0f;
    GLint locSkyPaintZenith = -1;
    GLint locSkyPaintMiddle = -1;
    GLint locSkyPaintHorizon = -1;
    GLint locSkyPaintMiddleSine = -1;
    GLint locSkyPaintGlow = -1;
    GLint locSkyPaintGlowRadians = -1;
    GLint locSkyStarLight = -1;
    GLint locSkyStarCells = -1;
    // The sky's grain (Sands E66e): its spread and a grain's angle.
    GLint locSkyGrain = -1;
    GLint locSkyGrainAngle = -1;
    GLint locSkyStarShare = -1;
    GLint locSkyStarSize = -1;
    GLint locSkyMilkyWayAmount = -1;
    GLint locSkyMilkyWayColor = -1;
    GLint locSkyMilkyWayHeart = -1;
    GLint locSkyMilkyWayPole = -1;
    GLint locSkyMilkyWayTop = -1;
    GLint locSkyMilkyWayWidth = -1;
    GLint locSkyMoonAmount = -1;
    GLint locSkyMoonDirection = -1;
    GLint locSkyMoonRadius = -1;
    GLint locSkyMoonColor = -1;
    GLint locSkyMoonShade = -1;
    GLint locSkyMoonGlow = -1;
    GLint locSkyMoonGlowRadians = -1;
    GLint locSkyPixelAngle = -1;

    // Soft particles (sands-engine.md E37), in SceneRendererPuffs.cpp: the
    // light a frame draws them in, gathered where the object program is
    // handed its own; every puff ParticleSystem's puffs (scene-objects.md
    // M4) drawn after what is seen through, back to front, faded against a
    // copy of the depth the frame was drawn with. Nothing is made until there
    // is a puff to draw.
    struct PuffLight
    {
        glm::mat4 viewProjection = glm::mat4(1.0f);
        glm::mat4 view = glm::mat4(1.0f);
        glm::mat4 projection = glm::mat4(1.0f);
        glm::vec3 cameraEye = glm::vec3(0.0f);
        glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        // The sun's light on a face turned to it, and the fill's.
        glm::vec3 sunLight = glm::vec3(0.0f);
        glm::vec3 fillLight = glm::vec3(0.0f);
        // What the ground sends up (E115), as a surface takes it (E27): its
        // colour times the fill on it, and times the sun on it, where the sun
        // reaches it. The fill's again where the scene names no bounce.
        glm::vec3 groundLight = glm::vec3(0.0f);
        glm::vec3 groundSunLight = glm::vec3(0.0f);
        // What the fill's light is multiplied by: 1 and that much of the
        // shade's tint, as the object program tints the fill's share of a
        // surface's light; on a solid puff since E56, on every one since E115.
        glm::vec3 fillShade = glm::vec3(1.0f);
        // The shade and the night of the ground layer the frame draws, which
        // a solid puff that stands up is a bit of, and its dust (ofGround) off
        // (UseLayerLight): its shade's colour over its own, and at a luminance
        // of 1, and its share, edge and softness; its night's
        // colour at a luminance of its brightness, and its share. None at a
        // share of 0.
        glm::vec3 layerShadeTint = glm::vec3(1.0f);
        glm::vec3 layerShadeHue = glm::vec3(1.0f);
        glm::vec3 layerShade = glm::vec3(0.0f);
        glm::vec4 layerNight = glm::vec4(0.0f);
        float exposure = 1.0f;
        int toneMapping = 0;
        float keepColor = 0.0f;
        CameraLook look;
        bool hasAerialPerspective = false;
        glm::vec3 aerialSunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        float aerialDistanceScale = 1.0f;
    };
    static void UseLayerLight(const GroundLayer& layer, const UntexturedLight* untextured, PuffLight& outLight);
    void DrawPuffs(int targetWidth, int targetHeight, const PuffLight& light);
    // The clouds' GLSL (CloudShare and its uniforms), which the object, sky
    // and puff programs share, so a cloud shadows all three alike.
    static const char* CloudGlsl();
    bool EnsurePuffProgram();
    bool EnsurePuffDepth(int targetWidth, int targetHeight);
    // The frame's depth into the puffs' own, which puffs and veils are faded
    // and stopped by; false where the target's cannot be copied.
    bool CopyPuffDepth(int targetWidth, int targetHeight);
    // The veils of sand off crests (ParticleMode::Veil), in
    // SceneRendererVeils.cpp: each stretch a box marched a ray at a time.
    void DrawVeils(int targetWidth, int targetHeight, const PuffLight& light);
    bool EnsureVeilProgram();
    void ReleaseVeils();
    GLuint veilProgram = 0;
    bool hasVeilProgramFailed = false;
    GLuint veilVertexArray = 0;
    GLuint veilBuffer = 0;
    GLuint veilNoise = 0;
    void ReleasePuffs();
    struct PuffLocations
    {
        GLint viewProjection = -1;
        GLint cameraRight = -1;
        GLint cameraUp = -1;
        GLint cameraPosition = -1;
        GLint depthTerms = -1;
        GLint sceneDepth = -1;
        GLint sunDirection = -1;
        GLint sunLight = -1;
        GLint fillLight = -1;
        GLint groundLight = -1;
        GLint groundSunLight = -1;
        GLint fillShade = -1;
        GLint layerShadeTint = -1;
        GLint layerShadeHue = -1;
        GLint layerShade = -1;
        GLint layerNight = -1;
        GLint exposure = -1;
        GLint toneMapping = -1;
        GLint keepColor = -1;
        GLint hasAerialPerspective = -1;
        GLint aerialSunDirection = -1;
        GLint aerialDistanceScale = -1;
        GLint aerialRadianceScale = -1;
        GLint pixelMetres = -1;
    };
    PuffLocations puffLocations;
    CameraLooks::Locations puffLook;
    HazeAndCloudLocations puffHazeAndClouds;
    GLuint puffProgram = 0;
    bool hasPuffProgramFailed = false;
    GLuint puffVertexArray = 0;
    GLuint puffBuffer = 0;
    // The depth the frame was drawn with, one sample a pixel, in the target's
    // own depth format, which a blit needs.
    GLuint puffDepthTexture = 0;
    GLuint puffDepthFramebuffer = 0;
    GLint puffDepthFormat = 0;
    int puffDepthWidth = 0;
    int puffDepthHeight = 0;
    // A frame's puffs, each where it is in the world, with its stretch there
    // (a streak's, E45), its system's softness and glow and its distance
    // along the view, and what is handed to the GPU (kPuffFloats a puff).
    struct SortedPuff
    {
        glm::vec3 position = glm::vec3(0.0f);
        float radius = 0.5f;
        glm::vec3 color = glm::vec3(1.0f);
        float opacity = 0.5f;
        glm::vec3 stretch = glm::vec3(0.0f);
        float softMetres = 0.5f;
        float sunGlow = 1.0f;
        // Its system's sprite look (E55): crisp, its own light's share and
        // how bright that is.
        bool crisp = false;
        float glow = 0.0f;
        float brightness = 1.0f;
        bool flat = false;
        // Whether its system's puffs are bits of the ground (E56).
        bool solid = false;
        // How far in front of it what is drawn may stand and it still be
        // seen through it (E60).
        float seenThroughMetres = 0.0f;
        // Its system's picture and flipbook, the cell it shows, and whether it
        // is lit across its face (graphics-quality.md M5).
        GLuint image = 0;
        int imageColumns = 1;
        int imageRows = 1;
        float frame = 0.0f;
        bool litAcross = false;
        // How far it is turned, and whether its picture is lit from six ways
        // (E115).
        float turn = 0.0f;
        bool litSixWays = false;
        // Whether it is dust off the ground layer (ParticleSystemComponent).
        bool ofGround = false;
        // Whether its stretch makes it a long ball and not a streak, how near
        // the camera it fades away, and how much of the sun's light its
        // system's dust takes (E121).
        bool longBall = false;
        float nearMetres = 0.0f;
        float dustShade = 0.0f;
        float depth = 0.0f;
    };
    std::vector<SortedPuff> sortedPuffs;
    std::vector<float> puffUpload;

    // A pass over the finished Game view (sands-engine.md E38), in
    // SceneRendererPost.cpp: the camera's bloom in a raster frame, spread
    // from what is near the top of the screen's range, and the heat's
    // shimmer near the horizon. Nothing is made until a scene asks for
    // either, and a frame that asks for neither draws as before.
    struct PostFrame
    {
        glm::mat4 viewProjection = glm::mat4(1.0f);
        glm::mat4 projection = glm::mat4(1.0f);
        // The scene's tone curve (ToneCurveGlsl), the share of the light's
        // own colour AgX keeps, and the camera's look: what the last pass
        // takes the frame's light through, in either view.
        int toneMapping = 0;
        float keepColor = 0.0f;
        CameraLook look;
        // The light shown as screen colours as it is, with no curve and no
        // look: the material view's (RasterDebug's materialView).
        bool isShownAsIs = false;
        float bloom = 0.0f;
        // How much of the lamps' light blooms by itself, in its own hue.
        float lampBloom = 0.0f;
        bool hasShimmer = false;
        // As a share of the target's height; in metres; the sine of the
        // height over the horizon; in seconds.
        float shimmerAmount = 0.0f;
        float shimmerStart = 100.0f;
        float shimmerSine = 0.05f;
        float shimmerPhase = 0.0f;
        // The grain's spread in the screen's range, 0 for none; a grain's
        // size in the target's pixels; and the frame it is drawn for, which
        // gives each frame a grain of its own (E66a).
        float grain = 0.0f;
        float grainPixels = 1.0f;
        unsigned int grainFrame = 0;
        // The ink line round what stands (E66c): how far toward its ink, 0
        // for none; its width in the target's pixels; the distance it is
        // gone by, in metres; and a crease's share of a silhouette's line.
        float ink = 0.0f;
        float inkPixels = 1.5f;
        float inkReach = 200.0f;
        float inkCrease = 0.6f;
        // The metres within which a crease is not drawn (E70), 0 for none.
        float inkNear = 0.0f;
        // The ground no crease is drawn on (E80): a heightfield's samples
        // (0 for none), where the first stands, how far apart they are, how
        // many there are, and the height a sample of 0 and of 1 stand at.
        unsigned int groundSamples = 0;
        glm::vec2 groundOrigin = glm::vec2(0.0f);
        float groundSampleMetres = 1.0f;
        glm::vec2 groundSize = glm::vec2(1.0f);
        float groundLowest = 0.0f;
        float groundRange = 0.0f;
        // The waves of colour over the world (SceneService::SetColorWaves),
        // none at null.
        const std::vector<ColorWave>* colorWaves = nullptr;
    };
    // The frames the post pass has drawn a grain for, its seed (E66a).
    unsigned int postGrainFrames = 0;
    void DrawPost(int targetWidth, int targetHeight, const PostFrame& frame);
    // The heat's mirage (sands-engine.md E43), in SceneRendererPost.cpp, in
    // the Game view once what is opaque is drawn: far ground the view
    // grazes, as the frame's depth says, shows what stands over it mirrored.
    // Nothing is made until a scene asks for it.
    struct MirageFrame
    {
        glm::mat4 view = glm::mat4(1.0f);
        glm::mat4 projection = glm::mat4(1.0f);
        // A share, 0 to 1; the steepest graze turned up, in radians; in
        // metres (0 for an even layer); in seconds.
        float amount = 1.0f;
        float grazeRadians = 0.01f;
        float start = 150.0f;
        float patchMetres = 300.0f;
        float phase = 0.0f;
        // Its parts drawn alone (set_raster_debug's mirageAlone).
        bool isShownAlone = false;
    };
    void DrawMirage(int targetWidth, int targetHeight, const MirageFrame& frame);
    // What a polished floor mirrors of what stands round it (GroundLayerLook's
    // floorMirror), in SceneRendererFloorMirror.cpp: once all that is opaque
    // but the ground is drawn, into a picture of half the target's size, which
    // the ground's own shader reads. Nothing is made until a floor asks.
    struct FloorMirrorFrame
    {
        glm::mat4 view = glm::mat4(1.0f);
        glm::mat4 projection = glm::mat4(1.0f);
        glm::vec3 eye = glm::vec3(0.0f);
        glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 sunLight = glm::vec3(0.0f);
        glm::vec3 ambient = glm::vec3(0.0f);
        float exposure = 1.0f;
        bool hasTerrainShadow = false;
        // How high the floor lies, and its layer's look with its colours as
        // light: its own, its shade's and its night's.
        float level = 0.0f;
        const GroundLayerLook* look = nullptr;
        glm::vec3 layerColor = glm::vec3(1.0f);
        glm::vec3 shadeColor = glm::vec3(1.0f);
        glm::vec3 nightColor = glm::vec3(1.0f);
        float nightShare = 0.0f;
        float nightBrightness = 1.0f;
    };
    // Makes what it draws with and into; false where it cannot be. Asked
    // before the object program's textures are bound, whose units it takes.
    bool EnsureFloorMirror(int targetWidth, int targetHeight);
    void DrawFloorMirror(int targetWidth, int targetHeight, const FloorMirrorFrame& frame);
    void ReleaseFloorMirrorTargets();
    void ReleaseFloorMirror();
    GLuint floorMirrorTakeProgram = 0;
    GLuint floorMirrorGroundProgram = 0;
    GLuint floorMirrorTraceProgram = 0;
    GLuint floorMirrorMeanProgram = 0;
    bool hasFloorMirrorFailed = false;
    // What stands with the ground round it, its depth, what is mirrored of it
    // ray by ray, and the mean of that.
    GLuint floorMirrorSceneTexture = 0;
    GLuint floorMirrorDepthTexture = 0;
    GLuint floorMirrorSceneFramebuffer = 0;
    GLuint floorMirrorTracedTexture = 0;
    GLuint floorMirrorTracedFramebuffer = 0;
    GLuint floorMirrorTexture = 0;
    GLuint floorMirrorFramebuffer = 0;
    glm::ivec2 floorMirrorSize = glm::ivec2(0);
    // Whether this frame has it drawn.
    bool isFloorMirrorDrawn = false;
    // The sea (sands-engine.md E90 b), in SceneRendererPost.cpp, in the Game
    // view once what is opaque is drawn and the mirage over it: wherever a
    // pixel's ray meets the sea's level before the ground the frame's depth
    // holds (or meets it under the sky), the water, its depth written.
    struct SeaFrame
    {
        glm::mat4 view = glm::mat4(1.0f);
        glm::mat4 projection = glm::mat4(1.0f);
        glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        // What the picture takes of the light, the sky cube's too.
        float exposure = 1.0f;
        // What a white, level surface gives back of the sun and the fill: its
        // foam's light, which is lit as the sand beside it is.
        glm::vec3 levelLight = glm::vec3(1.0f);
        float level = 0.0f;
        glm::vec3 deepColor = glm::vec3(0.0f);
        glm::vec3 shallowColor = glm::vec3(0.0f);
        float clearMetres = 6.0f;
        float foamMetres = 0.6f;
        float waveMetres = 4.0f;
        float phase = 0.0f;
        float glitter = 2.5f;
        float reflection = 0.8f;
        float bedShare = 0.55f;
        float surfMetres = 0.0f;
        float surfSeconds = 9.0f;
        float glints = 0.0f;
        // The air's haze (EnvironmentSpec's haze...), none at an amount of 0.
        float hazeAmount = 0.0f;
        float hazeStart = 0.0f;
        float hazeDistance = 1000.0f;
    };
    void DrawSea(int targetWidth, int targetHeight, const SeaFrame& frame);
    // The scene's sea, its numbers held in range, the frame's own (the view,
    // the sun, the haze) left as they are; false for a scene with none.
    static bool ReadSea(const EnvironmentSpec& environment, SeaFrame& outSea);
    // Hands the object program the sunlit ground's light on what stands
    // (EnvironmentSpec::standingBounce): `bounce`, black none, the power of a
    // face's turn down and the metres up it grows over, with the first
    // heightfield's samples and where its ground layer lies, which the shader
    // reads the ground round a point off (GroundSentUp).
    void UseStandingBounce(const glm::vec3& bounce, float turn, float riseMetres, bool isTraced);
    // How much of the ground under the camera the sea is, for the world cube
    // (UpdateWorldCube): all of it over open water; none over a heightfield's
    // land, whose light is as it was tuned with the land alone in the cube;
    // and over the ground a heightfield has under the water the share of it
    // the water hides there, so the cube goes over from the one to the other
    // as the camera leaves the shore.
    float SeaShareUnder(const SeaFrame& sea, const glm::vec3& cameraEye) const;
    bool EnsurePostResources(int targetWidth, int targetHeight);
    // The weather on the screen itself (ScreenWeather), in
    // SceneRendererScreenWeather.cpp: over the finished Game view, under the
    // UI layer, in the bands along the edges alone.
    static bool HasScreenWeather(const ScreenWeather& weather);
    bool EnsureScreenWeatherProgram();
    void DrawScreenWeather(int targetWidth, int targetHeight, const ScreenWeather& weather);
    void ReleaseScreenWeather();
    GLuint screenWeatherProgram = 0;
    GLuint screenGrainProgram = 0;
    bool hasScreenWeatherProgramFailed = false;
    void ReleasePostTargets();
    // The light's alpha set back to nothing wherever the frame has drawn
    // nothing (its depth still as it was cleared), after a pass that left
    // it 1 everywhere: the alpha is what a sample is covered by
    // (LightTarget).
    void MarkUncovered();
    GLuint uncoveredProgram = 0;
    // The shadow of what stands on or just over a surface, too small or too
    // near for the sun's cascades to hold (graphics-quality.md M3): a short
    // way toward the sun through the frame's depth, taken off the sun's
    // share of each pixel's light, once what is opaque is drawn.
    void DrawContactShadows(int targetWidth, int targetHeight, const glm::mat4& projection, const glm::mat4& view,
                            const glm::vec3& towardSun);
    GLuint contactProgram = 0;
    // What each pixel takes, a picture of the target's size, and the pass
    // that blurs it onto the light.
    GLuint contactBlurProgram = 0;
    GLuint contactTexture = 0;
    GLuint contactFramebuffer = 0;
    int contactWidth = 0;
    int contactHeight = 0;
    bool hasContactProgramFailed = false;
    // The light of the air (graphics-quality.md M4): the lamps' glow and the
    // sun's shafts, added onto the light before the post pass, where the
    // lamps are clustered. How much a metre of the air scatters, the
    // exposure, which of the two are drawn, the sun's way and light, and the
    // unit its cascades are read on.
    struct AirLight
    {
        float scattering = 0.0f;
        float exposure = 1.0f;
        bool hasLampGlow = false;
        bool hasSunShafts = false;
        glm::vec3 towardSun = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 sunLight = glm::vec3(0.0f);
        float hazeSine = 0.1f;
        int shadowUnit = 1;
    };
    void DrawAirLight(int targetWidth, int targetHeight, const glm::mat4& projection, const glm::mat4& view,
                      const glm::vec3& cameraEye, const AirLight& air);
    // The sun's shafts (EnvironmentSpec::hasSunShafts), in
    // SceneRendererSunShafts.cpp, laid over the light before the post pass:
    // how strong, the light the fullest air gives as the picture is exposed,
    // the metres before the eye without any and those it thins out over, the
    // sun's way, and the unit its cascades are read on. In half the picture's
    // size, the share of each ray's air that is lit, as walked and as
    // gathered.
    struct SunShafts
    {
        float amount = 1.0f;
        glm::vec3 light = glm::vec3(0.0f);
        float start = 4.0f;
        float distance = 50.0f;
        glm::vec3 towardSun = glm::vec3(0.0f, 1.0f, 0.0f);
        int shadowUnit = 1;
    };
    void DrawSunShafts(int targetWidth, int targetHeight, const glm::mat4& projection, const glm::mat4& view,
                       const glm::vec3& cameraEye, const SunShafts& shafts);
    bool EnsureSunShafts(int targetWidth, int targetHeight);
    void ReleaseSunShaftTargets();
    void ReleaseSunShafts();
    GLuint sunShaftWalkProgram = 0;
    GLuint sunShaftGatherProgram = 0;
    GLuint sunShaftLayProgram = 0;
    bool hasSunShaftProgramsFailed = false;
    GLuint sunShaftTextures[2] = {};
    GLuint sunShaftFramebuffers[2] = {};
    int sunShaftWidth = 0;
    int sunShaftHeight = 0;
    // The lines round objects (OutlineComponent), in
    // SceneRendererOutlines.cpp, over the finished picture or into the world:
    // each object as the frame drew it, its box in its own space, and its
    // line's numbers. Those of one group follow one another.
    struct OutlineDraw
    {
        const Mesh* mesh = nullptr;
        const GeneratedMeshComponent* generated = nullptr;
        glm::mat4 model = glm::mat4(1.0f);
        glm::vec3 boundsMinimum = glm::vec3(0.0f);
        glm::vec3 boundsMaximum = glm::vec3(0.0f);
        glm::vec3 color = glm::vec3(1.0f);
        glm::vec3 edgeColor = glm::vec3(0.0f);
        float opacity = 1.0f;
        float linePoints = 2.5f;
        float edgePoints = 2.5f;
        float edgeOpacity = 0.5f;
        float fillOpacity = 0.0f;
        float inFrontMetres = 0.4f;
        unsigned int group = 0;
        float mostMetres = 0.0f;
    };
    std::vector<OutlineDraw> OutlinesOfFrame(bool isInWorld);
    // `worldLight` is what a line drawn into the world is lit by, pre-exposed
    // (isInWorld), into the light's target; null, over the finished picture.
    void DrawOutlines(int targetWidth, int targetHeight, const glm::mat4& viewProjection, const glm::mat4& projection,
                      const std::vector<OutlineDraw>& outlines, const glm::vec3* worldLight);
    bool EnsureOutlinePrograms();
    // The mask's targets, at least this many pixels: made larger as an
    // object takes more of the picture, and kept.
    bool EnsureOutlineTargets(int width, int height);
    void ReleaseOutlineTargets();
    // Which of the world's groups each pixel of the picture shows, for where
    // one meets another.
    bool EnsureOutlineOwners(int width, int height);
    void ReleaseOutlineOwners();
    void ReleaseOutlines();
    GLuint outlineMaskProgram = 0;
    GLuint outlineNearestProgram = 0;
    GLuint outlineLineProgram = 0;
    bool hasOutlineProgramsFailed = false;
    GLuint outlineVertexArray = 0;
    GLuint outlineSampledBuffer = 0;
    GLuint outlineSampledFramebuffer = 0;
    GLuint outlineMaskTexture = 0;
    GLuint outlineMaskFramebuffer = 0;
    GLuint outlineNearestTexture = 0;
    GLuint outlineNearestFramebuffer = 0;
    int outlineWidth = 0;
    int outlineHeight = 0;
    GLuint outlineOwnerTexture = 0;
    GLuint outlineOwnerFramebuffer = 0;
    int outlineOwnerWidth = 0;
    int outlineOwnerHeight = 0;
    GLuint airProgram = 0;
    bool hasAirProgramFailed = false;
    void ReleasePost();
    // A UI part's backdrop (game-ui.md M8), in SceneRendererPost.cpp: what
    // the target holds so far, blurred by `sigmaPixels` (a Gaussian's
    // standard deviation in the target's pixels) at half or a quarter of its
    // size. Answers the blurred texture, a bloom level's, or 0 when the
    // target cannot be read; it leaves the GL state as it found it.
    GLuint BlurBackdrop(int targetWidth, int targetHeight, float sigmaPixels);
    // The same, reading `sourceFramebuffer` (`width` by `height`) in place of
    // the framebuffer bound.
    GLuint BlurBackdropFrom(GLuint sourceFramebuffer, int width, int height, float sigmaPixels);
    // A part of the frame kept for a later pass (SceneRenderer.cpp).
    struct SeeThroughDraw;
    // A part of the frame drawn as a sprite or a text, through `viewProjection`.
    void DrawSpritePart(const SeeThroughDraw& draw, const glm::mat4& viewProjection);
    // The UI layer's parts, sorted, drawn into the framebuffer bound with the
    // viewport set: their backdrops blurred from `backdropSource` (0, the
    // framebuffer bound) of `backdropWidth` by `backdropHeight`, read where
    // a pixel stands in the rectangle at `origin` of `size`.
    void DrawUiParts(const glm::mat4& viewProjection, const glm::mat4& view, const glm::mat4& projection,
                     GLuint backdropSource, int backdropWidth, int backdropHeight, const glm::vec2& origin,
                     const glm::vec2& size);
    // The UI layer's parts the last Render kept for DrawDeferredUiLayer, its
    // camera, and the picture before the UI, for their backdrops.
    std::vector<SeeThroughDraw> deferredUiDraws;
    glm::mat4 deferredUiView = glm::mat4(1.0f);
    glm::mat4 deferredUiProjection = glm::mat4(1.0f);
    GLuint deferredBackdropTexture = 0;
    GLuint deferredBackdropFramebuffer = 0;
    int deferredBackdropWidth = 0;
    int deferredBackdropHeight = 0;
    GLint locSpriteBackdropOrigin = -1;
    // The bloom's levels below the picture, each half the one above.
    static constexpr int PostBloomLevels = 4;
    // And the lamps' own (EnvironmentSpec's cameraLampBloom), more of them,
    // as many as make a glow as wide a share of a picture of any height.
    static constexpr int LampBloomLevels = 7;
    // The levels a backdrop is blurred at: half the picture and a quarter.
    static constexpr int BackdropLevels = 2;
    GLuint postDownProgram = 0;
    GLuint postUpProgram = 0;
    GLuint postCompositeProgram = 0;
    GLuint postBlurProgram = 0;
    bool hasPostProgramsFailed = false;
    GLuint mirageProgram = 0;
    bool hasMirageProgramFailed = false;
    GLuint seaProgram = 0;
    // The shore its surf is laid along (SeaSurfGlsl.h).
    HeightfieldGlsl::Locations seaHeightfieldLocations;
    bool hasSeaProgramFailed = false;
    // The sky's light the sea takes, a pixel for each place it is read at.
    GLuint seaSkyProgram = 0;
    GLuint seaSkyTexture = 0;
    GLuint seaSkyFramebuffer = 0;
    GLuint postVertexArray = 0;
    GLuint postColorTexture = 0;
    GLuint postColorFramebuffer = 0;
    GLuint postBloomTextures[PostBloomLevels] = {};
    GLuint postBloomFramebuffers[PostBloomLevels] = {};
    glm::ivec2 postBloomSizes[PostBloomLevels] = {};
    // The lamps' levels, made by the first frame that spreads them.
    GLuint lampBloomTextures[LampBloomLevels] = {};
    GLuint lampBloomFramebuffers[LampBloomLevels] = {};
    glm::ivec2 lampBloomSizes[LampBloomLevels] = {};
    void SpreadLampLight(const PostFrame& frame, int targetWidth, int targetHeight);
    // A backdrop's blur across, before it is blurred down into its level.
    GLuint backdropScratchTextures[BackdropLevels] = {};
    GLuint backdropScratchFramebuffers[BackdropLevels] = {};
    int postWidth = 0;
    int postHeight = 0;

    // The first atmosphere, asked of the builder's thread (UpdateSky): over
    // which parameters and toward which sun, while it is being built.
    bool isSkyWholeRequested = false;
    AtmosphereParameters skyWholeParameters;
    glm::vec3 skyWholeSun = glm::vec3(0.0f);
};
