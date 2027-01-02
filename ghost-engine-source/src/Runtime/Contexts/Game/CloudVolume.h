#pragma once
#include "Contexts/Game/WorldBend.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

// A scene's clouds as a volume (sands-engine.md E51), raster: heaps, towers
// and flocks of them in a shell over the planet's curve between two heights,
// marched by rays as Guerrilla draws Horizon's skies (Schneider, "The
// Real-time Volumetric Cloudscapes of Horizon Zero Dawn", 2015, and
// "Nubis: Authoring Real-Time Volumetric Cloudscapes", 2017): a weather map
// says where cloud may be and what kind, a Perlin-Worley noise shapes it
// within the profile its kind rises to, and a finer Worley noise wears its
// edges, wispy at its foot and billowed at its top. Or plump heaps (Sands,
// 2027-01-02), each a few round lobes run together over a flat foot, their
// heights drawn once into a square and the density read off them, so a
// cloud has a shape and not a noise's rags. Lit as Frostbite lights
// its own (Hillaire, "Physically Based Sky, Atmosphere and Cloud Rendering
// in Frostbite", 2016): each step's light integrated over its length, so a
// coarse step keeps its energy; the sun's light through the cloud toward it
// by a short march, scattered on by Wrenninge's octaves ("Oz: The Great and
// Volumetric", 2013), so a thick cloud is white rather than smoke; a phase of
// two Henyey-Greenstein lobes, the forward one the silver lining round a
// cloud before the sun; the powder that darkens a cloud's edges seen from
// the sun's side; the sky's light from above and the ground's from below;
// and the sun's own light at each height through the air (the atmosphere's
// transmittance), so at sunset a cloud is lit red from below while the
// ground is in the dusk. Far clouds fade into the sky behind them.
//
// The picture is marched at half the target's size, or less where that is
// over some 360 rows: a ray a texel, jittered within it and along itself a
// frame at a time, each frame's laid into what the frames before it left,
// carried to where the view has turned (the clouds are far enough to be at
// infinity) and held within what this frame's neighbours show, so some ten
// frames make a texel and a cloud that moves leaves no trail. Its texels are
// the light scattered toward the camera, times the frame's exposure so it
// fits half floats, and the share of what is behind them that shows through:
// the sky program lays it over the sky (radiance * share + light), under the
// haze. The shadow map is the share of the sun's light the clouds leave each
// point of the ground (y = 0) over a square round the camera, marched toward
// the sun every frame; the object and puff programs read it where the sun's
// ray through a point meets the ground, so a shadow lies under its cloud.
//
// Its noises are made on the GPU the first time a scene asks for it, and
// kept; its pictures are made again when the target's size changes.
//
// MAIN THREAD ONLY, like every GL call. Every binding, the viewport and the
// blend, depth and scissor state are as they were after each Render.
class CloudVolume
{
public:
    // The heights the sun's light is handed over at: every kilometre from
    // the ground to 12 km.
    static constexpr int SunHeights = 13;

    struct Settings
    {
        // The share of the sky the weather leaves cloud, 0 to 1.
        float cover = 0.4f;
        // How sharply the weather parts cloud from clear sky: 1 soft, 4 sharp.
        float contrast = 2.2f;
        // The shell's bottom and top, in metres above the ground.
        float baseMetres = 1500.0f;
        float topMetres = 4000.0f;
        // The kind of cloud the weather grows: 0 a flat layer, 0.5 heaped
        // cumulus, 1 towers; the weather varies it a little either way.
        float kind = 0.55f;
        // How dense a cloud is where it is whole: its extinction a metre.
        float density = 0.04f;
        // How much the fine noise wears its edges away, 0 to 1.
        float erosion = 0.35f;
        // How much the weather is broken into small cells, an altocumulus's
        // flock of them, 0 to 1.
        float cells = 0.0f;
        // How strongly the light it scatters goes on forward, 0 to 0.95: the
        // silver lining round a cloud before the sun.
        float forward = 0.8f;
        // The share of the sky's and the ground's light that reaches into
        // it: less draws its shaded sides darker.
        float ambient = 1.0f;
        // The metres the shape noise and the erosion noise repeat every.
        float shapeMetres = 7000.0f;
        float detailMetres = 900.0f;
        // A point of the world's X and Z to its place in the weather, in the
        // weather's repeats: along the clouds' length and across it (E50's
        // stretch), a square of `size` metres where they are round.
        glm::mat2 weatherFrame = glm::mat2(1.0f / 30000.0f);
        // Where the wind has moved each, in its own repeats, 0 to 1 each way:
        // the weather's, and the noises' along X and Z.
        glm::vec2 weatherOffset = glm::vec2(0.0f);
        glm::vec2 shapeOffset = glm::vec2(0.0f);
        glm::vec2 detailOffset = glm::vec2(0.0f);
        // Painted (Sands E61c): how much the sunlight that reaches a point
        // is stepped at `paintEdge`, `paintSoftness` wide, and how many times
        // longer along `strokeAlong` (a unit way in X and Z) the erosion's
        // noise is drawn.
        float paint = 0.0f;
        float paintEdge = 0.5f;
        float paintSoftness = 0.15f;
        float strokeStretch = 1.0f;
        glm::vec2 strokeAlong = glm::vec2(1.0f, 0.0f);
        // Plump heaps in place of the noises' clouds: how much of the clouds
        // they are (0 none of them, 1 all), the share of them that stand, the
        // metres their square of eight by eight repeats over, along the
        // world's X and Z, and where the wind has moved it, in its repeats.
        float heaps = 0.0f;
        float heapCover = 0.25f;
        float heapMetres = 32000.0f;
        glm::vec2 heapOffset = glm::vec2(0.0f);
    };

    // The light the clouds are lit by, each times the frame's exposure.
    struct Light
    {
        glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        // What a white face turned to the sun gives back, its illuminance
        // over pi, at each of SunHeights through the air above it.
        glm::vec3 sunLight[SunHeights] = {};
        // What a white face looking up gives back of the sky's light, and one
        // looking down of the ground's.
        glm::vec3 skyLight = glm::vec3(0.0f);
        glm::vec3 groundLight = glm::vec3(0.0f);
        // The exposure they were multiplied by, which the frames before are
        // carried over by when it changes.
        float exposure = 1.0f;
    };

    CloudVolume() = default;
    ~CloudVolume();
    CloudVolume(const CloudVolume&) = delete;
    CloudVolume& operator=(const CloudVolume&) = delete;

    // Marches this frame's clouds into Picture(), for a target `targetWidth`
    // x `targetHeight` seen through `viewProjection` from `cameraPosition`.
    // False, with no picture, when its programs or images could not be made
    // or the camera stands in or over the shell.
    // Lowered by the horizon as the sky is with the world's bend.
    bool RenderPicture(const Settings& settings, const Light& light, const glm::mat4& viewProjection,
                       const glm::vec3& cameraPosition, const WorldBend& bend, int targetWidth, int targetHeight);
    // Marches the ground's shadow toward the sun over the square round
    // `centre`'s X and Z into ShadowMap(). False, with none, when its
    // programs or images could not be made.
    bool RenderShadow(const Settings& settings, const glm::vec3& sunDirection, const glm::vec3& centre);

    // The last picture: RGBA half floats, the light (times the exposure) and
    // the share of what is behind that shows through, the clouds faded into
    // the sky with distance counted; and beside it an R half float a texel,
    // the share that passes through the clouds alone, which the sun's disk
    // is seen by. 0 before the first.
    GLuint Picture() const;
    GLuint PictureThrough() const;
    // The last shadow map: an R half float a texel, the share of the sun's
    // light the clouds leave the ground there. 0 before the first.
    GLuint ShadowMap() const { return shadowTexture; }
    // Where the shadow map lies: its lower corner's X and Z in the world,
    // and one over the metres it spans.
    glm::vec3 ShadowFrame() const { return shadowFrame; }
    // The picture's texels across and down.
    int PictureWidth() const { return pictureWidth; }
    int PictureHeight() const { return pictureHeight; }

    // Give the GL objects back. Called while the context is current.
    void Release();

private:
    bool EnsurePrograms();
    bool EnsureNoises();
    // The heaps' square, made the first time a scene asks for heaps; without
    // it the clouds are the noises'.
    void EnsureHeaps(const Settings& settings);
    bool EnsurePictureTargets(int width, int height);
    bool EnsureShadowTarget();
    void ReleasePictureTargets();
    // Whether the frames before this one can be carried into it: the same
    // clouds, sun and size, the camera not moved far.
    bool IsHistoryUsable(const Settings& settings, const Light& light, const glm::vec3& cameraPosition) const;
    // The density's uniforms, which the march and the shadow programs share.
    struct DensityLocations
    {
        GLint weather = -1;
        GLint shape = -1;
        GLint detail = -1;
        GLint base = -1;
        GLint top = -1;
        GLint cover = -1;
        GLint contrast = -1;
        GLint kind = -1;
        GLint erosion = -1;
        GLint cells = -1;
        GLint shapeScale = -1;
        GLint detailScale = -1;
        GLint weatherFrame = -1;
        GLint weatherOffset = -1;
        GLint shapeOffset = -1;
        GLint detailOffset = -1;
        GLint density = -1;
        GLint strokeStretch = -1;
        GLint strokeAlong = -1;
        GLint heapMap = -1;
        GLint heaps = -1;
        GLint heapCover = -1;
        GLint heapScale = -1;
        GLint heapOffset = -1;
    };
    static DensityLocations FindDensity(GLuint program);
    void UseDensity(const DensityLocations& locations, const Settings& settings) const;

    bool programsTried = false;
    bool programsMade = false;
    GLuint noiseProgram = 0;
    GLuint marchProgram = 0;
    GLuint resolveProgram = 0;
    GLuint shadowProgram = 0;
    GLuint vertexArray = 0;

    GLint locNoiseSize = -1;
    GLint locNoiseLayer = -1;
    GLint locNoiseKind = -1;
    DensityLocations marchDensity;
    GLint locMarchInverseViewProjection = -1;
    GLint locMarchSize = -1;
    GLint locMarchJitter = -1;
    GLint locMarchFrame = -1;
    GLint locMarchCamera = -1;
    GLint locMarchSunDirection = -1;
    GLint locMarchSunLight = -1;
    GLint locMarchSkyLight = -1;
    GLint locMarchGroundLight = -1;
    GLint locMarchForward = -1;
    GLint locMarchPaint = -1;
    GLint locMarchPaintEdge = -1;
    GLint locMarchPaintSoftness = -1;
    GLint locMarchSteps = -1;
    GLint locResolveCurrent = -1;
    GLint locResolveHistory = -1;
    GLint locResolveCurrentThrough = -1;
    GLint locResolveHistoryThrough = -1;
    GLint locResolveInverseViewProjection = -1;
    GLint locResolvePreviousViewProjection = -1;
    GLint locResolveSize = -1;
    GLint locResolveHistoryScale = -1;
    GLint locResolveBlend = -1;
    DensityLocations shadowDensity;
    GLint locShadowSunDirection = -1;
    GLint locShadowCorner = -1;
    GLint locShadowSpan = -1;
    GLint locShadowMapSize = -1;
    GLint locShadowHeapShadow = -1;

    // The noises: the shape's (Perlin-Worley in R, three octaves of Worley
    // in GBA), the erosion's (three octaves of Worley), and the weather's
    // (where cloud may be in R, its kind in G, cells in B).
    bool noisesTried = false;
    bool noisesMade = false;
    GLuint shapeTexture = 0;
    GLuint detailTexture = 0;
    GLuint weatherTexture = 0;
    // The heaps' (a cloud's height in R, its turn to stand in G), 0 until a
    // scene has heaps.
    bool heapsTried = false;
    GLuint heapsTexture = 0;

    // The picture: this frame's march, and the two the frames are laid into
    // by turns, the last written the one shown; each with its transmittance
    // beside it, a second target of the same framebuffer.
    int pictureWidth = 0;
    int pictureHeight = 0;
    bool pictureTargetsFailed = false;
    GLuint marchTexture = 0;
    GLuint marchFramebuffer = 0;
    GLuint marchThroughTexture = 0;
    GLuint historyTextures[2] = {0, 0};
    GLuint historyThroughTextures[2] = {0, 0};
    GLuint historyFramebuffers[2] = {0, 0};
    int lastHistory = -1;

    // What the history was made with, which says whether it is carried on.
    bool hasHistory = false;
    int framesSinceReset = 0;
    unsigned int frameIndex = 0;
    Settings historySettings;
    glm::vec3 historySunDirection = glm::vec3(0.0f);
    glm::vec3 historyCamera = glm::vec3(0.0f);
    float historyExposure = 1.0f;
    glm::mat4 historyViewProjection = glm::mat4(1.0f);

    GLuint shadowTexture = 0;
    GLuint shadowFramebuffer = 0;
    bool shadowTargetFailed = false;
    glm::vec3 shadowFrame = glm::vec3(0.0f, 0.0f, 1.0f);
};
