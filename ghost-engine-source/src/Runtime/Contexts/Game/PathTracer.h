#pragma once
#include "Contexts/Game/CameraLook.h"
#include "Infrastructure/MeshVertex.h"
#include "Infrastructure/TextureLoader.h"

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct GeneratedMesh;

// One mesh the tracer intersects, as SceneRenderer found it this frame. `key`
// names it for the backend's cache — the same key is the same triangles — and
// either `vertices` (three a triangle, as a library or project mesh is drawn)
// or `generated` (indexed, a game's, in sections) holds them.
// A part of a mesh file drawn in a material of its own (photoreal.md M3b):
// `vertices`' three a triangle from firstVertex on, its material in the
// frame's materials, which the entity's tints, dims and adds its glow to;
// -1 for the entity's own.
struct PathTracedSection
{
    unsigned int firstVertex = 0;
    unsigned int vertexCount = 0;
    int materialIndex = -1;
};

struct PathTracedMesh
{
    std::string key;
    const std::vector<MeshVertex>* vertices = nullptr;
    std::shared_ptr<const GeneratedMesh> generated;
    // The library's sphere, of radius 1: a glowing one scaled alike on every
    // axis is a lamp the tracer samples by the cone it fills.
    bool isUnitSphere = false;
    // A mesh file's parts; none for a mesh traced whole in its entity's
    // material.
    std::vector<PathTracedSection> sections;
};

// An image the tracer samples: `key` names a decoded copy of the asset at one
// generation.
struct PathTracedTexture
{
    std::string key;
    const TextureLoader::Pixels* pixels = nullptr;
};

// An entity's look, as the raster object shader is handed it: linear colours,
// the material held to what it means.
struct PathTracedMaterial
{
    glm::vec3 albedo = glm::vec3(1.0f);
    float roughness = 1.0f;
    glm::vec3 emissive = glm::vec3(0.0f);
    float opacity = 1.0f;
    glm::vec2 tiling = glm::vec2(1.0f);
    bool stochastic = false;
    // Into the frame's textures; -1 for a flat colour.
    int textureIndex = -1;
    // The rest of the material (photoreal.md M3a): how much of it is metal,
    // and its normal map (scaled by normalScale) and metallic-roughness map,
    // each into the frame's textures or -1 for none.
    float metallic = 0.0f;
    float normalScale = 1.0f;
    int normalMapIndex = -1;
    int metallicRoughnessMapIndex = -1;
    // Whether the texture's alpha is left out (a mesh file's part, which is
    // opaque) rather than being how much of the surface there is.
    bool opaqueTexture = false;
    // Glass (photoreal.md M3c): how much of what it does not reflect passes
    // through, and its index of refraction.
    float transmission = 0.0f;
    float ior = 1.5f;
};

// One entity: its mesh, the model matrix raster draws it with, and that
// matrix's normal transform (raster's cofactors, so a flattened entity's face
// still points out). Its name and the entity's own number say which entity it
// is from one frame to the next (the number changes when the scene is applied
// again, and a name is reused), for motion; PathTracer fills in where it was
// a frame ago.
struct PathTracedInstance
{
    int meshIndex = 0;
    int materialIndex = 0;
    glm::mat4 model = glm::mat4(1.0f);
    glm::mat3 normalMatrix = glm::mat3(1.0f);
    // The entity, whole (entt::to_integral: a re-made entity is another),
    // and its index in the registry, which its history is kept at.
    unsigned int entity = 0;
    unsigned int slot = 0;
    glm::mat4 previousFromCurrent = glm::mat4(1.0f);
};

// What one traced frame is asked for: the target it is drawn into, the camera,
// the scene's light in the
// linear units the raster shader takes, and the world, gathered by
// SceneRenderer from the entities raster would have drawn.
struct PathTracedFrame
{
    int targetWidth = 0;
    int targetHeight = 0;
    glm::mat4 view = glm::mat4(1.0f);
    glm::mat4 projection = glm::mat4(1.0f);
    glm::vec3 eyePosition = glm::vec3(0.0f);
    float exposure = 1.0f;

    glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 sunColor = glm::vec3(1.0f);
    float sunIntensity = 1.0f;
    glm::vec3 ambient = glm::vec3(0.0f);

    // What the target holds where the picture covers nothing (the clear
    // colour GameHost or the sky left), as raster stores it, encoded.
    glm::vec3 backgroundEncoded = glm::vec3(0.0f);

    // A physical sky (photoreal.md M2a). Its light is a hundred thousand lux,
    // which the half floats a picture is traced into cannot hold, so every
    // light is handed to the GPU this many times what it is (the scene's
    // exposure), and the composite's exposure is that many times less: 1, and
    // nothing changes, for every other scene. Its escaped rays bring back the
    // sky-view table (Atmosphere, `skyVersion` naming its contents) rather than
    // the ambient; and while `missesShowSky` (the Game view) a real-time
    // frame's camera ray that meets nothing shows it, with the sun's disk of
    // that radiance within that cosine of the sun.
    float radianceScale = 1.0f;
    // The scene's tone curve (ToneCurveGlsl::ToneMapWith), which the
    // composite applies and the background is taken back through.
    int toneMapping = 0;
    // The camera's look after the curve (Sands E27), applied and taken back
    // with it.
    CameraLook look;
    // How much of the light the camera's bloom spreads, 0 to 1 (0: none,
    // and nothing is built for it).
    float bloom = 0.0f;
    const std::vector<glm::vec4>* skyView = nullptr;
    unsigned long long skyVersion = 0;
    // The albedo raster drew at the target's size (a GL_TEXTURE_2D, linear,
    // 0 for none; photoreal.md M4a): what the composite puts the real-time
    // picture's texture back from.
    GLuint screenAlbedo = 0;
    // Beside it, which entity each pixel is (GL_TEXTURE_2D, R32F): a pixel
    // whose number its neighbours do not share is an entity's edge, where the
    // texture is not put back.
    GLuint screenObjects = 0;
    // The aerial perspective (photoreal.md M6a), which the composite lays over
    // the picture: the screen's depth, one sample a pixel (GL_TEXTURE_2D),
    // where each pixel's distance is found; the atmosphere's two tables
    // (GL_TEXTURE_3D, AerialPerspectiveGlsl), its sun and the sky's distance
    // scale. No depth is none: the picture is shown as it was traced.
    GLuint screenDepth = 0;
    GLuint aerialScattering = 0;
    GLuint aerialExtinction = 0;
    glm::vec3 aerialSunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
    float aerialDistanceScale = 1.0f;
    bool missesShowSky = false;
    glm::vec3 sunDiskRadiance = glm::vec3(0.0f);
    float sunDiskCosine = 1.0f;

    std::vector<PathTracedMesh> meshes;
    std::vector<PathTracedTexture> textures;
    std::vector<PathTracedMaterial> materials;
    std::vector<PathTracedInstance> instances;
};

// A game's half of the path tracer (path-tracing.md): what dies with the game —
// the shared surfaces Metal writes the picture into and GL reads it from, the
// composite that puts it into GameHost's target, and the count of frames it
// read before Metal was done. The process's half, the device and the kernels,
// is RayTracingService. A SceneRenderer owns one beside its SunShadowMap.
//
// The picture is Metal's, the frame GL's. Each frame the backend traces into
// one of two sets of surfaces — RGBA16F linear light with coverage in alpha;
// R32F with one row more than the picture, which holds the frame's number,
// written after the picture (and the test pattern's window depth); RGBA16F
// for the front layer, what is seen through in front of the first opaque
// surface, lit as raster lights it, with its weight in alpha; and RGBA16F for
// the real-time picture, with the still picture's share of the pixel in alpha
// — commits (a sample too long for one command buffer as several), and waits
// only until the last is scheduled, which is enough for the GPU to order the
// work before GL's read. The composite then applies the exposure and the very
// tone curve the object shader does (ToneCurveGlsl.h), blends the result over
// what the target holds by coverage, so a pixel nothing covers keeps the
// background raster drew, then the front layer over that, tone-mapped alike
// and blended by its weight, as raster's see-through pass blends a pane over
// what is behind it. It writes no depth: what sprites, text, the editor's grid
// and a game's overlay drawn after it are tested against is the depth
// SceneRenderer drew for the same meshes before the picture. Last, one
// pixel's draw reads the frame number back inside a GL_SAMPLES_PASSED query: a
// number other than this frame's is a stale read, counted when the query
// answers, a frame or two later.
//
// The platform's half — PathTracerMetal.mm, or PathTracerNone.cpp, which never
// traces — owns the surfaces and the world it traces; this file is GL and
// bookkeeping: the still picture's samples, render_frames, the composite.
// With `bounces` 0 the tracer lights a hit as raster does (M2); otherwise
// it traces paths (M3). A frame whose picture is not the last one's is real
// time (M4): 1 sample a pixel at a fraction of the target's size, denoised,
// upscaled, at the quality Steer keeps inside the frame's budget; a still
// one adds a sample a frame (a band of rows, when a sample is too long for
// the budget) and fades in over the last real-time picture. A frame the GPU
// stops turns it off for the session.
//
// MAIN THREAD ONLY, with the context current. Made and destroyed with its
// SceneRenderer, inside the frame; the destructor waits for the GPU to finish
// with what it is about to free.
class PathTracer
{
public:
    PathTracer();
    ~PathTracer();
    PathTracer(const PathTracer&) = delete;
    PathTracer& operator=(const PathTracer&) = delete;

    // Whether a frame drawn now can be traced: the process's tracer is ready
    // and on. Cheap; asked by SceneRenderer before it decides what to draw.
    bool CanTrace() const;

    // Trace the frame and composite it into the bound target, whose viewport is
    // all of it. False when nothing was drawn, which leaves the target as it
    // was for the raster renderer to draw. Fills in where each instance was a
    // frame ago.
    bool Render(PathTracedFrame& frame);

    // What `/state`'s rayTracing.tracer says.
    nlohmann::json Describe() const;

    // What the backend is handed for one frame.
    struct TraceRequest
    {
        int width = 0;
        int height = 0;
        // Which of the two sets of surfaces, and the number stamped above the
        // picture once it is written.
        int pairIndex = 0;
        float stamp = 0.0f;
        bool skipScheduledWait = false;

        // The test pattern instead of the tracer (a Debug lever) and its depth
        // as a window depth; and the busy work, the test pattern's or the
        // tracer's, which a tracer's frame then dispatches whole.
        bool isTestPattern = false;
        float testDepth = 1.0f;
        int busyIterations = 0;
        // Whether this frame is to be taken as one the GPU stopped, when its
        // last command buffer is done (a Debug lever's failOnce).
        bool failsOnce = false;
        // Whether this frame runs the probe after its own work (a Debug
        // lever's probe, photoreal.md M0).
        bool probes = false;

        // The tracer: the world, and which sample of the still picture this is
        // (0 starts the accumulation again), from which seed.
        const PathTracedFrame* frame = nullptr;
        unsigned int sampleIndex = 0;
        unsigned int seed = 0;
        unsigned int bounces = 0;
        // The rows of that sample this frame traces, counted from the bottom,
        // and what the picture written from the sums then holds: every pixel
        // `completedSamples`, the rows below `extraRows` one more.
        int rowStart = 0;
        int rowCount = 0;
        unsigned int completedSamples = 0;
        int extraRows = 0;

        // Whether this frame's front layer is found first, at the target's
        // size (a new picture with something see-through in it); whether there is a real-time picture
        // to fade the still one in from, and over how many samples.
        bool runsPrimaryPass = false;
        bool hasRealTimePicture = false;
        unsigned int blendSamples = 1;
        // The swap that ends the frame it is traced in (TimeService::NextSwap),
        // which its stage times come back with.
        unsigned int swap = 0;
        // The GPU milliseconds of mesh structures it may build; 0 for the
        // backend's own budget (a Debug lever's, set_path_tracing_debug).
        double buildBudgetMilliseconds = 0.0;
        // Which still picture its samples are for, which its stage times
        // come back with.
        unsigned long long picture = 0;

        // A real-time frame (M4) instead: one sample at the traced size,
        // through the frame's jitter (where in each pixel, from its corner),
        // denoised and scaled to the target; the camera a frame ago; the
        // background as linear light; and whether the denoiser and the
        // upscaler start again (a cut).
        bool isRealTime = false;
        int tracedWidth = 0;
        int tracedHeight = 0;
        glm::vec2 jitter = glm::vec2(0.5f);
        glm::mat4 previousViewProjection = glm::mat4(1.0f);
        glm::vec3 background = glm::vec3(0.0f);
        bool resetsHistory = false;
        // Debug levers (set_path_tracing_debug, photoreal.md M4b): whether a
        // mirror-like surface's guides are its mirror image's, and whether a
        // sharp reflection is kept apart from the denoiser.
        bool mirrorImages = true;
        bool specularApart = true;
        // Whether a real-time frame reads and fills the radiance cache (M5a),
        // and takes its first points' glow light from reservoirs (M5b).
        bool radianceCache = true;
        bool reservoirs = true;
        bool reservoirReuse = true;
        // Whether the meshes and images are the residency set's (M7a).
        bool residencySet = true;
    };

    // What the GPU's timestamps said a frame's stages took, in milliseconds
    // (0 for a stage the frame did not run), and the whole frame.
    struct StageTimes
    {
        unsigned long long frame = 0;
        unsigned int swap = 0;
        bool isRealTime = false;
        // The rows a still frame's band traced (0 for a real-time frame),
        // from which, and for which picture.
        int rowStart = 0;
        int rows = 0;
        unsigned long long picture = 0;
        double structures = 0.0;
        double primary = 0.0;
        double trace = 0.0;
        double denoise = 0.0;
        double recombine = 0.0;
        double scaler = 0.0;
        double resolve = 0.0;
        double total = 0.0;
    };

    // The platform's half, opaque here (PathTracerMetal.mm, PathTracerNone.cpp).
    struct Backend;
    struct BackendDeleter
    {
        void operator()(Backend* backend) const;
    };

private:

    // The platform's half. CreateBackend is null where there is no tracer.
    // Trace writes the request's surface pair and hands back its GL textures
    // (GL_TEXTURE_RECTANGLE): the picture, its depth, the front layer of
    // what is seen through, 0 for a frame with nothing of the kind, the
    // real-time picture and its albedo scaled as it is (M4a), 0 while there
    // is none; false when it cannot. DescribeBackend is what the backend adds to Describe.
    static std::unique_ptr<Backend, BackendDeleter> CreateBackend();
    static bool Trace(Backend& backend, const TraceRequest& request, GLuint& outColor, GLuint& outDepth,
                      GLuint& outFront, GLuint& outRealTime, GLuint& outAlbedo);
    static nlohmann::json DescribeBackend(const Backend& backend);
    // What went wrong with a frame since the last call, as a clause ("the GPU
    // stopped a traced frame (Timeout, code 2)"), from the command buffers
    // done by now; empty when nothing did. FinishBackend waits for every one
    // in flight first, for a tracer about to go.
    static std::string TakeFailure(Backend& backend);
    static std::string FinishBackend(Backend& backend);
    // How many command buffers were committed, and how many of them have been
    // seen done (by TakeFailure).
    static unsigned long long CommandBuffersCommitted(const Backend& backend);
    static unsigned long long CommandBuffersRetired(const Backend& backend);
    // The GPU time a traced pixel has cost lately; 0 until one has been timed.
    static double MillisecondsPerPixel(const Backend& backend);
    // How many frames were not the scene's picture for want of a mesh's
    // structure — traced with another standing in, or left to raster while
    // it was built — which moves the picture on, and nothing else a build
    // does; whether the last frame was left to raster for one; and whether
    // the last traced frame had a stand-in (path-tracing.md M5: builds take
    // a budget of each frame).
    static unsigned long long IncompleteFrames(const Backend& backend);
    static bool IsWaitingForStructures(const Backend& backend);
    static bool HadStandIns(const Backend& backend);
    // Whether the backend can scale a traced size up to a target size now,
    // the picture and its albedo (asking starts making the upscalers, when
    // it has none yet).
    static bool CanScale(Backend& backend, int tracedWidth, int tracedHeight, int targetWidth, int targetHeight);
    // The stage times of frames the GPU has finished since the last call, the
    // newest last (read when TakeFailure retires them).
    static std::vector<StageTimes> TakeStageTimes(Backend& backend);

    bool EnsurePrograms();
    // The picture over the target; its depth written only for the test
    // pattern, whose depth is its own: a traced frame's depth is the raster
    // depth SceneRenderer drew first.
    // The real-time picture's texture is put back where the screen's albedo
    // has more of it than the traced albedo scaled up (M4a): times the one
    // over the other. And the air between the camera and each pixel is laid
    // over both, as `frame` has it (M6a).
    void Composite(GLuint color, GLuint depth, GLuint front, GLuint realTime, GLuint tracedAlbedo,
                   GLuint screenAlbedo, GLuint screenObjects, float exposure, int toneMapping,
                   const CameraLook& look, float bloom, int width, int height, bool writesDepth,
                   const PathTracedFrame& frame);
    // The camera's bloom (photoreal.md M2b): the picture, as the composite
    // blends its still and real-time halves but in linear light, halved six
    // times (the first with Karis's weighting, so a lone bright sample does
    // not spread as a blob) and summed back up through a tent filter, into
    // bloomTextures[0], at half the target's size. GL's state is put back.
    void BuildBloom(GLuint color, GLuint realTime, int width, int height);
    // The one-pixel read of the frame's stamp, inside a query.
    void CheckStamp(GLuint depth, int stampRow, float stamp);
    // The composite's texture units emptied and unit 0 left active, as every
    // renderer leaves it.
    void ReleaseUnits();
    // The queries the GPU has answered since the last frame.
    void CollectStampAnswers();

    std::unique_ptr<Backend, BackendDeleter> backend;
    bool hasTriedBackend = false;

    bool programsReady = false;
    GLuint compositeProgram = 0;
    GLint locCompositeColor = -1;
    GLint locCompositeDepth = -1;
    GLint locCompositeExposure = -1;
    GLint locCompositeToneMapping = -1;
    CameraLooks::Locations compositeLook;
    GLint locCompositeRealTime = -1;
    GLint locCompositeHasRealTime = -1;
    GLint locCompositeBloom = -1;
    GLint locCompositeBloomStrength = -1;
    GLint locCompositeBloomScale = -1;
    GLint locCompositeTargetSize = -1;
    GLint locCompositeTracedAlbedo = -1;
    GLint locCompositeScreenAlbedo = -1;
    GLint locCompositeHasDetail = -1;
    GLint locCompositeScreenObjects = -1;
    GLint locCompositeHasAerial = -1;
    GLint locCompositeAerialSunDirection = -1;
    GLint locCompositeAerialDistanceScale = -1;
    GLint locCompositeAerialRadianceScale = -1;
    GLint locCompositeInverseViewProjection = -1;
    GLint locCompositeEyePosition = -1;
    static constexpr int kBloomLevels = 6;
    GLuint bloomTextures[kBloomLevels] = {};
    GLuint bloomFramebuffers[kBloomLevels] = {};
    int bloomWidths[kBloomLevels] = {};
    int bloomHeights[kBloomLevels] = {};
    int bloomTargetWidth = 0;
    int bloomTargetHeight = 0;
    GLuint bloomPrefilterProgram = 0;
    GLuint bloomDownsampleProgram = 0;
    GLuint bloomUpsampleProgram = 0;
    GLint locBloomPrefilterTargetSize = -1;
    GLint locBloomPrefilterHasRealTime = -1;
    GLint locBloomDownsampleTexelSize = -1;
    GLint locBloomUpsampleTexelSize = -1;
    GLuint stampProgram = 0;
    GLint locStampDepth = -1;
    GLint locStampRow = -1;
    GLint locStampExpected = -1;
    // A full-target triangle is made in the vertex stage from gl_VertexID; a
    // core context still wants a vertex array bound to draw it.
    GLuint emptyVertexArray = 0;

    struct StampQuery
    {
        GLuint name = 0;
        bool pending = false;
    };
    std::array<StampQuery, 4> stampQueries{};

    // The still picture: a hash of everything a sample depends on, and how many
    // samples of it are in. A frame whose hash differs starts again from 0.
    unsigned long long FrameHash(const PathTracedFrame& frame, unsigned int seed, unsigned int bounces,
                                 bool isTestPattern) const;
    // render_frames: counts the request this frame serves, and answers it once
    // its samples are composited and the GPU has finished them, so a frame the
    // GPU stopped is never answered as rendered.
    void ServeRenderRequest();

    unsigned long long frameNumber = 0;
    unsigned long long framesTraced = 0;
    unsigned long long framesChecked = 0;
    unsigned long long staleFrames = 0;
    int lastWidth = 0;
    int lastHeight = 0;

    unsigned long long stillHash = 0;
    // The same picture's hash without its stand-ins: what tells a scene that
    // changed from a picture only its structures moved on (M5), which starts
    // the samples again without refusing a render_frames request.
    unsigned long long stillSceneHash = 0;
    unsigned int samplesInPicture = 0;
    // The rows, from the bottom, that already have the sample being added:
    // a picture's later samples are traced a band of rows a frame, so a
    // frame keeps to its budget however long a whole sample takes.
    int rowsInSample = 0;
    // Which pair holds the picture last written, for a frame that draws it
    // again rather than sampling it further.
    int lastPairIndex = -1;
    GLuint lastColor = 0;
    GLuint lastDepth = 0;
    GLuint lastFront = 0;
    GLuint lastRealTime = 0;
    GLuint lastAlbedo = 0;
    float lastStamp = 0.0f;
    // A render_frames request: whether it is still being served, and the
    // samples it asked for, which the picture is held at until it changes.
    bool isServingRequest = false;
    unsigned int requestedSamples = 0;
    // The command buffers committed when the request's samples were all in:
    // it is answered once the GPU has retired that many; 0 while they are not.
    unsigned long long awaitedCommandBuffers = 0;

    // The real-time picture (M4). The quality the frame budget settles at
    // (D7): a step of the traced size's scale and a bounce count, moved
    // down when the frames run over the budget and up when they run well
    // under it, with the frame times measured since the last move.
    struct QualityController
    {
        int step = 2;
        unsigned int bounces = 2;
        // Each measured frame's whole time — its work, the tracer's and the
        // rest of the frame's (TimeService::ReadFrame), or the tracer's alone
        // where the frame's is not known — the part of the tracer's that
        // grows with the traced size (the trace, the denoiser, the
        // recombine, half the upscaler), the trace's own, which a bounce adds
        // to, and the frame's interval as the display showed it.
        std::vector<double> frameMilliseconds;
        std::vector<double> scalingMilliseconds;
        std::vector<double> traceMilliseconds;
        std::vector<double> intervalMilliseconds;
        // What the rest of a traced frame took besides the tracer's GPU work,
        // still frames' too: what a still picture's band leaves room for.
        std::vector<double> restMilliseconds;
        int observationsToSkip = 0;
        unsigned long long changes = 0;
        // The quality the frame intervals last stepped down from, and until
        // which swap it is not gone back to.
        int missedStep = -1;
        unsigned int missedBounces = 0;
        unsigned int missedUntilSwap = 0;
    };
    QualityController controller;
    // Picks the controller's step and bounces for this frame, from the
    // budget and the pins.
    void Steer(int targetWidth, int targetHeight);
    // Where everything is this frame, as the history the next frame's motion
    // is measured from.
    void RememberWhereThingsAre(const PathTracedFrame& frame, const glm::mat4& viewProjection);
    // The traced size at a step.
    static void TracedSize(int step, int targetWidth, int targetHeight, int& outWidth, int& outHeight);

    // Where each entity was last frame, for motion, by its slot — and which
    // entity that was, and which remembering it was written by (one written
    // before the last is an entity that has gone); and the camera.
    struct History
    {
        unsigned int entity = 0;
        glm::mat4 model = glm::mat4(1.0f);
        unsigned long long remembered = 0;
    };
    std::vector<History> histories;
    unsigned long long rememberings = 0;
    glm::mat4 previousViewProjection = glm::mat4(1.0f);
    glm::mat4 previousProjection = glm::mat4(0.0f);
    bool hasPreviousCamera = false;
    // The application's frame (TimeService's count) the tracer last showed
    // the real-time picture's picture in — traced, held, or still — so a
    // frame between that did not (another picture, raster, or not drawn by
    // the tracer at all) starts the history again; and the frames in a row
    // that held it.
    unsigned int lastContinuousAppFrame = 0;
    int heldFrames = 0;
    unsigned long long realTimeFrames = 0;
    // For Describe: every frame held.
    unsigned long long framesHeld = 0;
    // A still band's cost, from its own stage times (M5): the trace's GPU
    // time a row, and what its frame's GPU work takes besides the trace (the
    // instance structure, the resolve) — the command buffer's whole time a
    // pixel, which sized bands before, counted that work as the rows', and
    // a city's bands shrank to the thinnest.
    std::vector<double> stillRowMilliseconds;
    std::vector<double> stillOverheadMilliseconds;
    // The intervals of the frames still bands were traced in, and the share
    // of what the budget leaves them that the bands take, which those
    // intervals steer (PathTracer.cpp, kBandShrink).
    std::vector<double> stillIntervalMilliseconds;
    double bandScale = 1.0;
    // Each row's trace in this picture's last sample, by row (0 for one not
    // timed yet): a band is as many rows as their own cost fits, since a row
    // of sky costs a fraction of one of a city. Started again with the
    // picture, which is counted so its stage times are told from an older
    // one's.
    std::vector<double> rowCostMilliseconds;
    unsigned long long picture = 0;
    // The target width the recent row costs are for.
    int stillRowWidth = 0;
    // The exposure the last real-time picture was traced with: its
    // background is in it at that exposure.
    float realTimeExposure = 0.0f;
    // A moving frame drawn raster for want of an upscaler: its picture, its
    // application frame, and the frames like it drawn raster after it.
    bool isWaitingForScaler = false;
    unsigned long long scalerWaitHash = 0;
    unsigned int scalerWaitAppFrame = 0;
    int scalerWaitFrames = 0;
    // The samples the last still picture's fade-in was spread over, so a
    // picture held short of them (its sample limit lowered) is shown whole;
    // and the most this picture's fade may be spread over, which showing it
    // whole lowers to its samples.
    unsigned int lastBlendSamples = 0;
    unsigned int blendCap = 0;
    // The picture the last real-time frame showed, which a still one fades
    // in from when it is the same picture.
    unsigned long long realTimeHash = 0;
    bool hasRealTimeFrame = false;
    // Whether the front layer the primary pass found is this picture's
    // still: true after a real-time frame (which runs it), false once a still
    // band has written the front layer's sums over it.
    bool primaryIsFresh = false;
    StageTimes lastStageTimes;
    size_t lastInstanceCount = 0;
    size_t lastMeshCount = 0;
};
