#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/RayTracingService.h"
#include "Contexts/Services/WindowService.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/PictureCompleteness.h"
#include "Contexts/Game/DefaultCamera.h"
#include "Contexts/Game/FrameCapture.h"
#include "Contexts/Game/PlayMode.h"
#include "Contexts/Game/GroundLayer.h"
#include "Contexts/Game/GroundLayerGlsl.h"
#include "Contexts/Game/GroundLayerMarkPairs.h"
#include "Contexts/Game/GroundLayerStraight.h"
#include "Contexts/Game/HeightfieldDetailTexels.h"
#include "Contexts/Game/LightingConstants.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/RenderTiming.h"
#include "Contexts/Game/SunPosition.h"
#include "Contexts/Game/ToneCurveGlsl.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/Components.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/GeneratedMesh.h"
#include "Infrastructure/GLProgram.h"
#include "Text/Font.h"
#include "Text/GlyphAtlas.h"
#include "Text/TextLayout.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <limits>
#include <string>
#include <algorithm>
#include <array>
#include <unordered_map>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
    const char* kGlslVersion = "#version 330 core\n";

    // Position + normal. Lambert shading from the sun gives faces distinct
    // brightness so 3D shape reads clearly, and the sun's shadow says where
    // things are: without it a cube five metres up and one on the floor look
    // the same from the fixed camera.
    // After the version line and HeightfieldGlsl, in EnsureResources.
    const char* kVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
// A copy drawn instanced (an object of a group, a mesh particle): its model
// matrix a column an attribute, and its tint, read once a copy
// (MeshAttribute::InstanceModel and InstanceTint). A heightfield's node
// (HeightfieldGlsl) brings its corner and size, and its morph, in the first
// two.
layout(location = 4) in vec4 aInstanceColumn0;
layout(location = 5) in vec4 aInstanceColumn1;
layout(location = 6) in vec4 aInstanceColumn2;
layout(location = 7) in vec4 aInstanceColumn3;
layout(location = 8) in vec4 aInstanceTint;
uniform mat4 u_mvp;
uniform mat4 u_model;
// Built on the CPU once per entity (NormalMatrix below). mat3(model) is NOT a
// normal transform: under a non-uniform scale it tilts every normal that is not
// on an axis the wrong way, so a stretched sphere is lit as if it leaned.
uniform mat3 u_normalMatrix;
// One while copies are drawn instanced, each bringing its own model
// matrix; the camera's view-projection then takes it to the screen.
uniform int u_instanced;
// One for a posed mesh whose joints tint it: the colour they give a vertex is
// where a copy's tint is, linear.
uniform int u_jointTinted;
uniform mat4 u_viewProjection;
// The same place, to the last bit, as kDepthOnlyVertexShader's: what laid its
// depth down there is lit here where the two are equal.
invariant gl_Position;
out vec3 vWorldPosition;
// The point in its object's own frame (the ground's, the world's), which a
// grain laid on the surface reads (E66d), so it goes with what moves.
out vec3 vObjectPosition;
out vec3 vNormal;
out vec2 vUv;
out vec3 vInstanceTint;
// How much of a heightfield's height at the point is its rise's (E81 e), 0
// for anything else.
out float vHeightfieldRise;
void main()
{
    vUv = aUv;
    vObjectPosition = aPos;
    vHeightfieldRise = 0.0;
    if (u_heightfield == 1)
    {
        vec3 ground = HeightfieldVertex(aPos.xz, aInstanceColumn0, aInstanceColumn1);
        // What it holds lies on its rise: the pixels are told how much of
        // the height is the rise's.
        ground.y = HeightfieldStanding(ground.xz, ground.y, aInstanceColumn0.z / kHeightfieldPatchQuads, vHeightfieldRise);
        gl_Position = BendClip(u_viewProjection * vec4(ground, 1.0), ground.xz);
        vWorldPosition = ground;
        vObjectPosition = ground;
        // Lit per pixel from the detail's rises (E22), or, with
        // heightfieldPixelNormals off, by the detail's normal here on a
        // level finer than the samples, a quad either way (E19a); any
        // other leaves its fragments to the samples' (a normal of no
        // length).
        float quadMetres = aInstanceColumn0.z / kHeightfieldPatchQuads;
        vNormal = (u_heightfieldPixelNormals == 0 && u_heightfieldDetail == 1 && aInstanceColumn0.w < 0.0)
                      ? HeightfieldDetailNormal(ground.xz, max(quadMetres, u_heightfieldDetailMetres))
                      : vec3(0.0);
        vUv = HeightfieldUv(ground.xz);
        vInstanceTint = vec3(1.0);
        return;
    }
    if (u_instanced == 1)
    {
        mat4 model = mat4(aInstanceColumn0, aInstanceColumn1, aInstanceColumn2, aInstanceColumn3);
        // The cofactors, as NormalMatrix builds them on the CPU, turned round
        // for a mirrored copy.
        mat3 linear = mat3(model);
        mat3 normalMatrix = mat3(cross(linear[1], linear[2]), cross(linear[2], linear[0]), cross(linear[0], linear[1]));
        if (determinant(linear) < 0.0)
        {
            normalMatrix = -normalMatrix;
        }
        vec4 world = model * vec4(aPos, 1.0);
        gl_Position = BendClip(u_viewProjection * world, world.xz);
        vWorldPosition = world.xyz;
        vNormal = normalize(normalMatrix * aNormal);
        vInstanceTint = aInstanceTint.rgb;
        return;
    }
    gl_Position = BendClip(u_mvp * vec4(aPos, 1.0), (u_model * vec4(aPos, 1.0)).xz);
    vWorldPosition = vec3(u_model * vec4(aPos, 1.0));
    vNormal = normalize(u_normalMatrix * aNormal);
    vInstanceTint = (u_jointTinted == 1) ? aInstanceTint.rgb : vec3(1.0);
}
)GLSL";

    // The object program's fragment stage, in parts around the colour curves
    // it shares with the path tracer's composite (ToneCurveGlsl.h), assembled
    // in EnsureResources.
    const char* kFragmentShaderBeforeSrgb = R"GLSL(
in vec3 vWorldPosition;
// How much of the point's height is a heightfield's rise (E81 e): how much
// ground lies there is the height less this.
in float vHeightfieldRise;
in vec3 vObjectPosition;
in vec3 vNormal;
in vec2 vUv;
// An instanced copy's tint, encoded, and whether one is drawn (kVertexShader).
in vec3 vInstanceTint;
uniform int u_instanced;
uniform int u_jointTinted;
uniform vec4 u_color;
// Zero for a flat colour, one when the entity named a texture the project has.
uniform int u_hasTexture;
uniform sampler2D u_texture;
// How the texture is laid over the mesh (MeshRendererComponent): how many
// times it repeats across the mesh's UV range, and whether the repeats are
// hidden (SampleStochastic below).
uniform vec2 u_tiling;
uniform int u_stochastic;
// The scene's environment, resolved on the CPU once a frame: a unit vector
// pointing AT the sun, the sunlight's colour and the fill light, both linear.
uniform vec3 u_sunDirection;
uniform vec3 u_sunColor;
uniform float u_sunIntensity;
uniform float u_exposure;
// The scene's tone curve (ToneCurveGlsl::ToneMapWith).
uniform int u_toneMapping;
uniform vec3 u_ambient;
// The light's colours (Sands E27), each off (0) unless the scene names it,
// which leaves the light as it was: the fill from below, the light of the
// sunlit ground a face looking straight down gets (u_ambient is then the
// sky's from above); the shade's hue at a luminance of 1, and how far the
// fill's share of a surface's light is tinted by it; and the colour the
// sun's light takes where it ends, over how much of its lit share.
uniform int u_hasBounce;
// What the ground sends up: its colour times the fill on it (u_bounce), and
// times the sun on level ground (u_bounceSun), which it only sends where the
// sun reaches it: g_groundSun, the share of the sun the ground about a point
// has, by the far shadow over it and the clouds' (graphics-quality.md M3).
// A thing in a dune's shade or under a cloud is no longer lit from below as
// if the sand round it were in the sun.
uniform vec3 u_bounce;
uniform vec3 u_bounceSun;
float g_groundSun = 1.0;
vec3 GroundBounce()
{
    return u_bounce + g_groundSun * u_bounceSun;
}
uniform int u_hasShade;
uniform vec3 u_shadeTint;
uniform float u_shadeAmount;
// What stands' own light (Sands E107): its fill times u_standingFill (1, the
// scene's), and where the scene names it, its shade's hue at a luminance of 1
// and its amount in place of the scene's, so the ground keeps its own.
uniform float u_standingFill;
uniform int u_hasStandingShade;
uniform vec3 u_standingShadeTint;
uniform float u_standingShadeAmount;
// The sunlit ground's light on what stands: what it sends a face looking
// straight down, black none; the power of a face's turn down that lights it,
// by which an upright one has its share; whether the ground round a point is
// read, off the heightfield's samples; the height over its lowest its layer
// lies from; and the share of the light ground with no layer on it sends.
uniform vec3 u_standingBounce;
uniform float u_standingBounceTurn;
// And the metres up over which that power grows from 1, 0 none.
uniform float u_standingBounceRise;
uniform int u_standingBounceGround;
uniform float u_standingBounceFloor;
uniform float u_standingBounceBare;
uniform int u_hasSunEdge;
uniform vec3 u_sunEdgeColor;
uniform float u_sunEdgeWidth;
// A stylised light (Sands E28), each off (0) unless the scene names it: the
// sun's lit share through a soft step (edge, width, how much of it), and a
// rim of light where a face turns from the camera (its light, its power).
// The fill's strength is the CPU's, in u_ambient and u_bounce.
uniform int u_hasCel;
uniform float u_celEdge;
uniform float u_celWidth;
uniform float u_celAmount;
uniform int u_celBands;
uniform float u_celShine;
// The metres from the camera within which nothing is stepped (E70), 0 none.
uniform float u_celNear;
// A scene's lamps (E71, graphics-quality.md M4): each one's place with its
// reach in metres, its light (its candela over pi, as the sun's is its lux
// over pi), the way a spot points with the cosine of its cone's outer half
// angle (under -1.5 for a lamp that lights every way) and the cosine of its
// inner one. Where the GL has compute, every lamp of the scene is in a buffer
// and each cluster of the view lists the lamps that reach it
// (ClusterLamps); elsewhere the eight nearest are uniforms.
const int kMostLocalLights = 8;
uniform int u_localLightCount;
uniform vec4 u_localLightPlace[kMostLocalLights];
uniform vec3 u_localLightColor[kMostLocalLights];
uniform vec4 u_localLightCone[kMostLocalLights];
uniform float u_localLightInner[kMostLocalLights];
#ifdef GHOST_CLUSTERED_LAMPS
struct Lamp
{
    vec4 placeRange;
    vec4 color;
    vec4 directionCone;
    vec4 extra;
};
layout(std430, binding = 3) readonly buffer Lamps
{
    Lamp sceneLamps[];
};
layout(std430, binding = 4) readonly buffer ClusterCounts
{
    uint clusterCounts[];
};
layout(std430, binding = 5) readonly buffer ClusterLamps
{
    uint clusterLamps[];
};
// The clusters across, down and deep, a tile's pixels, the depths in metres
// the slices span (near, far), the camera's forward, and the most lamps a
// cluster lists.
uniform ivec3 u_clusterGrid;
uniform vec2 u_clusterTile;
uniform vec2 u_clusterDepths;
uniform vec3 u_cameraForward;
const int kMostClusterLamps = 128;
// The lamps' shadows (graphics-quality.md M4): a tile of one atlas each a
// spot's, six a point's (its cube's faces in GL's order), each with the
// matrix that takes the world to it and where it lies in the atlas (offset,
// size).
struct LampShadowTile
{
    mat4 viewProjection;
    vec4 tile;
};
layout(std430, binding = 6) readonly buffer LampShadows
{
    LampShadowTile lampShadowTiles[];
};
uniform sampler2DShadow u_lampShadowAtlas;
uniform float u_lampShadowTexel;
#endif
// The light through a ramp of designed colours (E61b): each a hue over its
// own luminance; the highlight's share is 1 without a ramp.
uniform int u_hasLightRamp;
uniform vec3 u_lightRampShade;
uniform vec3 u_lightRampTurn;
uniform vec3 u_lightRampLit;
uniform float u_lightRampEdge;
uniform float u_lightRampSoftness;
uniform float u_lightRampAmount;
uniform float u_lightRampHighlight;
// The grain in the ramp's shade (E66d): its share, and its size in pixels.
uniform float u_lightRampGrain;
uniform float u_lightRampGrainPixels;
// What stands painted (E61d): strokes on a mesh, its edges' light and its
// maps toward their mean, fading out by the reach.
uniform int u_hasMeshPaint;
uniform float u_meshPaintStrokes;
// The scene's weathering (realistic-look.md M1): how much, 0 none, and the
// colour of the dust that settles, decoded.
uniform float u_weathering;
uniform vec3 u_weatherDustColor;
// What the sunlit ground sends up at a face, 0 to 1: by how far the face
// looks down, an upright one more the nearer the ground it is; and by the
// ground itself, eight places over it before the face, as far out as the
// face is high and no nearer than a metre and a half, each by what lies there
// and by whether the sun reaches it. One in a shadow still sends a share: it
// has the sky's light, and there is ground in the sun past it. The places are
// the same at every pixel: turned from one to the next, as a shadow's taps
// are, they were a dotting over every pale thing the light fell on.
float GroundSentUp(vec3 place, vec3 normal)
{
    float down = clamp(0.5 - 0.5 * normal.y, 0.0, 1.0);
    if (u_standingBounceGround == 0)
    {
        return pow(down, u_standingBounceTurn);
    }
    const float kInShadow = 0.45;
    const int kPlaces = 8;
    float under = u_heightfieldRange * HeightfieldSampleValue(place.xz);
    float high = max(place.y - u_heightfieldLowest - under, 0.0);
    float byGround = (u_standingBounceRise > 0.0) ? exp(-high / u_standingBounceRise) : 0.0;
    float turned = pow(down, mix(u_standingBounceTurn, min(u_standingBounceTurn, 1.0), byGround));
    // A share too small to be seen is none, so a tall wall reads no ground.
    turned = max(turned - 0.03, 0.0) / 0.97;
    if (turned <= 0.0)
    {
        return 0.0;
    }
    float reach = clamp(1.5 * high, 1.5, 6.0);
    vec2 middle = place.xz + reach * normal.xz;
    vec3 middleInMap;
    mat3 worldToMap;
    // Over the ground at the face's own height, each place then as much higher
    // or lower as its ground is, and a hand's breadth clear of its shadow.
    vec3 overGround = vec3(middle.x, u_heightfieldLowest + under + 0.15, middle.y);
    int cascade = SunCascadeOver(overGround, reach, middleInMap, worldToMap);
    float sent = 0.0;
    for (int tap = 0; tap < kPlaces; ++tap)
    {
        vec2 aside = reach * DiskPoint(tap, kPlaces);
        vec2 ground = middle + aside;
        float over = u_heightfieldRange * HeightfieldSampleValue(ground);
        // A finger's breadth of the layer sends all of its light: the ground
        // is its colour from there on.
        float layer = smoothstep(0.0, 0.015, HeightfieldHeldBySamples(ground, over) - u_standingBounceFloor);
        float sun = 1.0;
        if (cascade >= 0)
        {
            vec3 inMap = middleInMap + worldToMap * vec3(aside.x, over - under, aside.y);
            sun = texture(u_shadowMap, vec4(inMap.xy, float(cascade), inMap.z));
        }
        sent += mix(u_standingBounceBare, 1.0, layer) * mix(kInShadow, 1.0, sun);
    }
    return turned * sent / float(kPlaces);
}
// The scene's gloss coat (realistic-look.md M1b): how much, 0 none, and how
// rough.
uniform float u_coat;
uniform float u_coatRoughness;
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// What a material is made of past its numbers (materials.md M2): its own coat
// (u_ownCoat 1, a file's clearcoat or a library's material) in place of the
// scene's, its weight and roughness; its sheen's colour (black none) and
// roughness; and its micro detail's kind (0 none, 1 grain, 2 brushed), size in
// metres and strength.
uniform int u_ownCoat;
uniform float u_materialCoat;
uniform float u_materialCoatRoughness;
uniform vec3 u_sheenColor;
uniform float u_sheenRoughness;
uniform int u_detailKind;
uniform float u_detailMetres;
uniform float u_detailStrength;
// The coat over a mesh (materials.md M2): its own where it says what it is
// made of; else the scene's, held off what is rough itself (rubber, clay),
// which a lacquer would not stay on; none where dust has settled.
float CoatWeight(float roughness, float settled)
{
    float weight = (u_ownCoat == 1) ? u_materialCoat : u_coat * (1.0 - smoothstep(0.5, 0.8, roughness));
    return weight * (1.0 - settled);
}
float CoatRoughness()
{
    return (u_ownCoat == 1) ? u_materialCoatRoughness : u_coatRoughness;
}
// Schlick's Fresnel from `facing` (0 at the edge, 1 facing the eye), its rise
// toward the edge held to what a surface this rough keeps (max(1 - roughness,
// its own), after Lagarde): a rough one has no bright rim.
float HeldFresnel(float reflectance, float facing, float roughness)
{
    float edge = 1.0 - clamp(facing, 0.0, 1.0);
    float edge2 = edge * edge;
    return reflectance + (max(1.0 - roughness, reflectance) - reflectance) * edge2 * edge2 * edge;
}
// A material's numbers shown in place of the picture (RasterDebug's
// materialView, materials.md M0): 0 the picture, 1 to 4 the metallic, the
// roughness, the transmission or the coat in steps, 5 the three as colours.
uniform int u_materialView;
// A number from 0 to 1 as one of eleven colours of the screen's, the nearest
// tenth's: black, purple, blue, sky, teal, green, lime, yellow, orange, red
// and white.
vec3 MaterialViewStep(float value)
{
    const vec3 steps[11] = vec3[11](vec3(0.05), vec3(0.35, 0.10, 0.60), vec3(0.10, 0.25, 0.90),
                                    vec3(0.10, 0.60, 1.00), vec3(0.00, 0.80, 0.75), vec3(0.15, 0.70, 0.20),
                                    vec3(0.65, 0.88, 0.15), vec3(1.00, 0.90, 0.15), vec3(1.00, 0.55, 0.05),
                                    vec3(0.85, 0.12, 0.10), vec3(1.00));
    int index = int(floor(clamp(value, 0.0, 1.0) * 10.0 + 0.5));
    return steps[index];
}
float WeatherLattice(vec3 cell)
{
    return fract(sin(dot(cell, vec3(127.1, 311.7, 74.7))) * 43758.5453);
}
// Smooth noise 0 to 1 over the world, a lump a unit across.
float WeatherNoise(vec3 place)
{
    vec3 whole = floor(place);
    vec3 part = place - whole;
    part = part * part * (3.0 - 2.0 * part);
    float near = mix(mix(WeatherLattice(whole), WeatherLattice(whole + vec3(1, 0, 0)), part.x),
                     mix(WeatherLattice(whole + vec3(0, 1, 0)), WeatherLattice(whole + vec3(1, 1, 0)), part.x), part.y);
    float far = mix(mix(WeatherLattice(whole + vec3(0, 0, 1)), WeatherLattice(whole + vec3(1, 0, 1)), part.x),
                    mix(WeatherLattice(whole + vec3(0, 1, 1)), WeatherLattice(whole + vec3(1, 1, 1)), part.x), part.y);
    return mix(near, far, part.z);
}
uniform float u_meshPaintStrokeMetres;
uniform float u_meshPaintEdges;
uniform float u_meshPaintFlatten;
uniform float u_meshPaintReach;
uniform int u_hasRim;
uniform vec3 u_rim;
uniform float u_rimPower;
// The sky in what is painted (Sands E30): how much of the fill a surface that
// is not a metal reflects, times its Fresnel share (1 its own, up to 4 a
// lacquer's), 0 (none) unless the scene names it.
uniform float u_skyReflection;
uniform vec3 u_cameraPosition;
// The entity's material (MeshRendererComponent): a roughness of 1 is matte and skips
// the highlight, and a black emissive is no glow — the defaults, which leave
// every entity as it was before it could say.
uniform float u_roughness;
uniform vec3 u_emissive;
// How much a lamp's glass is drawn in its light's colour (EnvironmentSpec's
// cameraLampBloom, which its glow goes by too), 0 as its material has it.
uniform float u_lampGlass;
// A soft white light from above in place of the scene's own (E113): its share,
// and how bright it is on a face turned down and on one turned up.
uniform vec3 u_softLight;
// The rest of the material (photoreal.md M3a), each default leaving the entity
// as it was: 0 is a dielectric; no normal map is the mesh's own normal; no
// metallic-roughness map leaves both as the numbers say. The maps are data,
// read without DecodeSrgb, on units of their own (kNormalMapUnit).
uniform float u_metallic;
uniform int u_hasNormalMap;
uniform sampler2D u_normalMap;
uniform float u_normalScale;
uniform int u_hasMetallicRoughnessMap;
uniform sampler2D u_metallicRoughnessMap;
// One for a mesh file's part, whose texture's alpha is not coverage.
uniform int u_opaqueTexture;
// A file's part's other maps and ways (graphics-quality.md M5): its glow's
// image (sRGB, times u_emissive), its occlusion (red, taking the fill by its
// strength), the alpha under which it is cut out (under 0, none), whether a
// back face is lit as its own side, and how its UVs are laid on.
uniform int u_hasEmissiveMap;
uniform sampler2D u_emissiveMap;
uniform int u_hasOcclusionMap;
uniform sampler2D u_occlusionMap;
uniform float u_occlusionStrength;
uniform float u_alphaCutoff;
uniform int u_doubleSided;
uniform mat3 u_uvTransform;
// Glass (photoreal.md M3c), drawn see-through: what it reflects covers what
// is behind it, a dielectric's Fresnel share of its index of refraction, and
// the rest lets it through.
uniform float u_transmission;
uniform float u_ior;
// The shine painted on glass (MeshMaterial::shine): how bright, and how much of
// a pair of its bands each repeat of the part's U and V is.
uniform vec3 u_shine;
// Frosted glass: how far apart, in pixels a metre from the eye, a rough part
// spreads what is behind it, 0 for one that shows it sharp; the light behind
// it (BehindGlass), and a pixel's share of that picture.
uniform float u_behindBlur;
uniform sampler2D u_behind;
uniform vec2 u_behindTexel;
// One in the pass that draws what can be seen through: only the side of a
// surface that faces the camera is drawn, one layer per entity, so an opacity
// of 0.5 lets half of what is behind through. Decided by the normal, not the
// winding, because the meshes do not agree on a winding.
uniform int u_frontFacesOnly;
// One in the opaque pass while the scene's ambient occlusion is on (Sands
// E32): the alpha written is the share of the pixel's light the fill gave it,
// which the occlusion darkens alone (AmbientOcclusion.h), not a coverage.
uniform int u_alphaIsFillShare;
// A haze over distance (Sands E35), off (0) unless the scene names one: the
// light a level surface of its colour gives back under the scene's sun and
// fill, how much of the way toward it at most, from how far, and how far
// past that it comes to 63 % of the most; and the share of the sun's light a
// cloud's shadow takes, held down as the sun sinks (CloudLight).
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
uniform float u_cloudShadow;
// A tint over distance (Sands E44), off (0) unless the scene names one: the
// colour the surface's light is multiplied by at most, how much of it at
// most, from how far, and how far past that it comes to 63 % of the most.
uniform int u_hasDistanceTint;
uniform vec3 u_distanceTint;
uniform float u_distanceTintAmount;
uniform float u_distanceTintStart;
uniform float u_distanceTintDistance;
uniform float u_distanceTintFlatten;
// The light, and beside it what a see-through surface takes off the display
// layer behind it (LightTarget): nothing but its alpha, which the blend there
// multiplies the layer's by one less than.
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 FragDisplay;

)GLSL";

    // One air between the eye and what it sees (Sands E89), off (0) unless
    // the scene names one, in place of the haze and the tint over distance:
    // what a point sends is taken down by the air between it and the eye,
    // and the air's own light is added (Hillaire 2020; the big engines'
    // height fog). The air is `u_airDensity` thick a metre at y = 0, thinning
    // by exp(-u_airFalloff * height) above it, none of it nearer than
    // `u_airStart`; `u_airAmount` is the most of the way it takes anything,
    // and all of it is taken by the far plane (`u_airFar`, 0 none), so the
    // ground drawn to it meets the sky beyond in the air's light. That light
    // is the sky's own at the horizon in the point's direction, as the paint
    // draws it: its horizon's colour, and the sun's glow round the sun.
    const char* kAirGlsl = R"GLSL(
uniform int u_hasAir;
uniform vec3 u_airHorizon;
uniform vec3 u_airGlow;
uniform float u_airGlowRadians;
uniform vec3 u_airSunDirection;
uniform float u_airDensity;
uniform float u_airFalloff;
uniform float u_airStart;
uniform float u_airAmount;
uniform float u_airFar;
// A thin mist lying low (Sands, 2027-01-02), off (0) unless the scene names
// one: its light; its density a metre at y = 0, its falloff a metre of
// height, where it starts and where it has faded out; the most of the way it
// takes anything and its wisps.
uniform int u_hasMist;
uniform vec3 u_mistLight;
uniform vec4 u_mistShape;
uniform vec2 u_mistLook;

// The optical depth between `eye` and `point`, past `start`, of a layer
// `density` thick a metre at y = 0 and thinning by exp(-falloff * height),
// held level under `lowest`: its density at the start's height times the
// mean of exp(-falloff * height) along the straight line from there, which
// is exact for a line, its limit for a level one.
float LayerDepth(vec3 eye, vec3 point, float density, float falloff, float start, float lowest)
{
    vec3 toPoint = point - eye;
    float distance = length(toPoint);
    float through = distance - start;
    if (through <= 0.0)
    {
        return 0.0;
    }
    vec3 from = eye + toPoint * (start / distance);
    float fromHeight = max(from.y, lowest);
    float toHeight = max(point.y, lowest);
    float rise = falloff * (toHeight - fromHeight);
    float atFrom = exp(-falloff * fromHeight);
    float mean = (abs(rise) > 1e-4) ? atFrom * (1.0 - exp(-rise)) / rise : atFrom * (1.0 - 0.5 * rise);
    return density * through * mean;
}

// The air's between `eye` and `point`.
float AirDepth(vec3 eye, vec3 point)
{
    return LayerDepth(eye, point, u_airDensity, u_airFalloff, u_airStart, -100.0);
}

// How much of the way to the mist's light what is at `point` is taken. Its
// wisps are long soft streaks over the ground, three waves bent by one
// another, which thin it and thicken it by as much.
float MistTaken(vec3 eye, vec3 point)
{
    float depth = LayerDepth(eye, point, u_mistShape.x, u_mistShape.y, u_mistShape.z, 0.0);
    float along = 0.38 * point.x + 0.92 * point.z;
    float across = 0.38 * point.z - 0.92 * point.x;
    float wisp = 0.5 * sin(0.071 * across + 1.9 * sin(0.013 * along + 0.7) + 0.6) +
                 0.3 * sin(0.163 * across + 1.3 * sin(0.031 * along + 2.1)) +
                 0.2 * sin(0.047 * along + 0.021 * across);
    float kept = 1.0 - smoothstep(0.5 * u_mistShape.w, u_mistShape.w, length(point - eye));
    return u_mistLook.x * kept * (1.0 - exp(-depth * exp(2.0 * u_mistLook.y * wisp)));
}

// How much of the way to the air's light what is at `point` is taken.
float AirTaken(vec3 eye, vec3 point)
{
    float taken = u_airAmount * (1.0 - exp(-AirDepth(eye, point)));
    if (u_airFar > 0.0)
    {
        taken = mix(taken, 1.0, smoothstep(0.85 * u_airFar, u_airFar, length(point - eye)));
    }
    return taken;
}

// The air's light seen along `direction`: the painted sky's at the horizon
// that way, the glow by the angle to the sun of the direction lifted to the
// horizon where it looks down, as the sky over the horizon there is drawn.
vec3 AirLight(vec3 direction)
{
    vec3 level = vec3(direction.x, max(direction.y, 0.0), direction.z);
    float levelLength = length(level);
    level = (levelLength > 1e-6) ? level / levelLength : vec3(0.0, 1.0, 0.0);
    float fromSun = acos(clamp(dot(level, u_airSunDirection), -1.0, 1.0));
    return u_airHorizon + u_airGlow * exp(-fromSun / u_airGlowRadians);
}

// Oklab of a light and back (as the sky's paint, E85), its lightness scaled
// with the cube root of the light, so it holds for a radiance as for a colour.
vec3 AirToOklab(vec3 light)
{
    vec3 cone = vec3(dot(light, vec3(0.4122214708, 0.5363325363, 0.0514459929)),
                     dot(light, vec3(0.2119034982, 0.6806995451, 0.1073969566)),
                     dot(light, vec3(0.0883024619, 0.2817188376, 0.6299787005)));
    cone = pow(max(cone, vec3(0.0)), vec3(1.0 / 3.0));
    return vec3(dot(cone, vec3(0.2104542553, 0.7936177850, -0.0040720468)),
                dot(cone, vec3(1.9779984951, -2.4285922050, 0.4505937099)),
                dot(cone, vec3(0.0259040371, 0.7827717662, -0.8086757660)));
}

vec3 AirFromOklab(vec3 lab)
{
    vec3 cone = vec3(lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z,
                     lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z,
                     lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z);
    cone = cone * cone * cone;
    return max(vec3(dot(cone, vec3(4.0767416621, -3.3077115913, 0.2309699292)),
                    dot(cone, vec3(-1.2684380046, 2.6097574011, -0.3413193965)),
                    dot(cone, vec3(-0.0041960863, -0.7034186147, 1.7076147010))),
               vec3(0.0));
}

// `light` seen through air that takes `taken` of the way to its light along
// `direction`: eased in Oklab, so a far orange pales toward the sky's pale
// horizon by its own hue, never through the salmon and pink a mix of the
// lights passes (the far dunes of a desert read as sand, not as rose).
vec3 ThroughAir(vec3 light, vec3 direction, float taken)
{
    return AirFromOklab(mix(AirToOklab(light), AirToOklab(AirLight(direction)), taken));
}

// `light` seen through mist that takes `taken` of the way to its own.
vec3 ThroughMist(vec3 light, float taken)
{
    return AirFromOklab(mix(AirToOklab(light), AirToOklab(u_mistLight), taken));
}

)GLSL";

    // A layer of clouds (Sands E35), which the object program shadows by and
    // the sky program draws, so a shadow lies under its cloud: off (0) unless
    // the scene names one; the engine's pattern (MakeCloudPatternTexels); the
    // frame that takes a point of the world's X and Z to the pattern's place,
    // along the clouds' length and across it over the metres it repeats
    // every each way (E50), and where the scene's offset has moved it there;
    // how far across a long cloud's line wanders, in the pattern's widths;
    // the layer's height; the pattern's value a cloud starts at (1 less its
    // cover: the pattern's values are spread evenly) and how wide its edges
    // are in those values.
    const char* kCloudGlsl = R"GLSL(
uniform int u_hasClouds;
uniform sampler2D u_cloudPattern;
uniform mat2 u_cloudFrame;
uniform vec2 u_cloudOffset;
uniform float u_cloudBend;
uniform float u_cloudWisps;
uniform float u_cloudThickness;
uniform float u_cloudHeight;
uniform float u_cloudThreshold;
uniform float u_cloudSoftness;

// Where in the pattern a point of the world's X and Z is read: along the
// clouds' length and across it (E50), a long cloud's line moved across by
// the pattern's own shapes read along it, four times as broad across, so
// neighbours bend alike, as streets of cloud do.
vec2 CloudPlace(vec2 ground)
{
    vec2 place = u_cloudFrame * ground + u_cloudOffset;
    if (u_cloudBend > 0.0)
    {
        float wander = texture(u_cloudPattern, vec2(place.x, 0.25 * place.y) + vec2(0.37, 0.71)).r - 0.5;
        place.y += u_cloudBend * wander;
    }
    return place;
}

// The pattern's value over a point of the world's X and Z, frayed by its
// wisps (E50): a copy of the pattern twice as fine along the clouds and
// seven times across, which streaks their edges and their insides along
// their length as a thin cloud's fibres do. Read at whole multiples of the
// pattern's place, it moves with them.
float CloudValue(vec2 ground)
{
    vec2 place = CloudPlace(ground);
    float value = texture(u_cloudPattern, place).r;
    if (u_cloudWisps > 0.0)
    {
        float fibre = texture(u_cloudPattern, place * vec2(2.0, 7.0) + vec2(0.53, 0.29)).r;
        value += 0.4 * u_cloudWisps * (fibre - 0.5);
    }
    return value;
}

// How deep a cloud is at a value of the pattern (E50): 0 at its edge, 1
// where the pattern is highest, eased in from its edge, so a cloud thins
// out softly into the sky.
float CloudDepth(float value)
{
    return smoothstep(u_cloudThreshold, 1.0, value);
}

// How much of the layer a value of the pattern is cloud, 0 to 1: a
// picture's cover, its edges `softness` wide; or, for a cloud with a
// thickness (E50), the share of the light behind it it takes, by its depth.
float CloudOfValue(float value)
{
    if (u_cloudThickness > 0.0)
    {
        return 1.0 - exp(-u_cloudThickness * CloudDepth(value));
    }
    float edge = 0.5 * max(u_cloudSoftness, 0.001);
    return smoothstep(u_cloudThreshold - edge, u_cloudThreshold + edge, value);
}

// How much of the layer over a point of the world's X and Z is cloud, 0 to 1.
float CloudShare(vec2 ground)
{
    return CloudOfValue(CloudValue(ground));
}

// Clouds as a volume (Sands E51), in place of the layer: 1 where they are,
// and the shadow map read in the pattern's place, through the pattern's own
// sampler, u_cloudPattern (the sky program's picture, 2 where it has none
// this frame): the two are never read in one frame, and a sampler of its
// own for the map was the object program's seventeenth, one more than
// macOS's OpenGL links. Where the map lies: its lower corner's X and Z in
// the world and one over the metres it spans.
uniform int u_cloudVolume;
uniform vec3 u_cloudShadowFrame;

// The share of the sun's light a volume of clouds leaves a point: the map's
// where the sun's ray through the point meets the ground, which it is of.
float CloudVolumeThrough(vec3 position, vec3 sunDirection)
{
    vec2 ground = position.xz - sunDirection.xz * (position.y / max(sunDirection.y, 0.02));
    return textureLod(u_cloudPattern, (ground - u_cloudShadowFrame.xy) * u_cloudShadowFrame.z, 0.0).r;
}

)GLSL";

    const char* kFragmentShaderBeforeToneMap = R"GLSL(// Chosen so a mid-grey (#808080) entity reads exactly as it did when the
// lighting was done on encoded numbers with an ambient of 0.35, at both ends of
// the falloff: 44.8 where no light reaches it and 128 facing the light. What
// changes is the middle, which is the point. The ambient is
// Decode(g * 0.35) / Decode(g) for g = 128/255; the two sum to one, so a face
// the light hits head-on shows its colour as authored. The fill a scene without
// an environment gets (u_ambient) is this default, handed in from the CPU; the
// sun's strength stays derived from it, so a sun of any colour is never
// brighter than the default one.
// These three numbers are LightingConstants.h's, which the path tracer's
// kernels are compiled with: a change is made in both.
const float kDefaultAmbient = 0.12058;
const float kSunStrength = 1.0 - kDefaultAmbient;

// The sun's highlight on a glossy surface, per unit of the sun's light. Blinn-
// Phong, with the exponent a roughness maps to as a microfacet width would
// (2 / w^2 - 2, w = roughness squared), normalised by (n + 8) / 8 pi so a
// sharper highlight is brighter rather than only smaller, off a dielectric's 4 %
// reflectance — so it is white whatever the surface's colour, as on painted
// plastic. It fades out towards a roughness of 1, which is matte.
const float kSpecularReflectance = 0.04;
float Highlight(vec3 normal, vec3 viewDirection, vec3 toward, float roughness)
{
    vec3 halfway = normalize(toward + viewDirection);
    float width = max(roughness * roughness, 0.01);
    float exponent = 2.0 / (width * width) - 2.0;
    float normalization = (exponent + 8.0) / 25.13274;
    return (1.0 - roughness) * kSpecularReflectance * normalization * pow(max(dot(normal, halfway), 0.0), exponent);
}
float SunHighlight(vec3 normal, vec3 viewDirection, float roughness)
{
    return Highlight(normal, viewDirection, u_sunDirection, roughness);
}

// A lamp's glass by night: thousands of candelas a square metre of a pale
// warm light are far over what the curve keeps a hue at, so the glass was
// white over an orange ground. It is held to kGlassMost, and a warm one the
// paler its colour the deeper it is made, one that is deep already as it was;
// a cool one's hue may say something (a robot's lamp) and stays. A white
// light, a warm white too, keeps its own (the same hues as the bloom's, in
// SceneRendererPost.cpp), and so does what only glows, a
// screen or a window, under kGlassFrom.
const float kGlassFrom = 300.0;
const float kGlassMost = 900.0;
vec3 LampGlass(vec3 emissive)
{
    float most = max(emissive.r, max(emissive.g, emissive.b));
    if (most <= kGlassFrom)
    {
        return emissive;
    }
    vec3 color = max(emissive, vec3(0.0)) / most;
    float hue = 1.0 - min(color.r, min(color.g, color.b));
    float deeper = (color.r >= color.b) ? mix(5.0, 1.0, smoothstep(0.1, 0.9, hue)) : 1.0;
    vec3 glass = pow(color, vec3(deeper)) * min(most, kGlassMost);
    return mix(emissive, glass, u_lampGlass * smoothstep(0.20, 0.27, hue) * smoothstep(kGlassFrom, kGlassMost, most));
}

// A lamp's light at a point (E71, graphics-quality.md M4): by the square of
// its distance, brought smoothly to none at its reach, by its cone for a
// spot, on a face by its turn to it, and its highlight as the sun's is.
#ifdef GHOST_CLUSTERED_LAMPS
// How much of a lamp reaches a point past what stands between, from the
// lamp's tiles from `first` (a spot's one, a point's six): its depth there
// against the point's, a texel's four taps, each filtered.
float LampShadow(int first, vec3 toLamp, vec3 position, vec3 normal, bool isSpot)
{
    int which = first;
    if (!isSpot)
    {
        vec3 away = -toLamp;
        vec3 size = abs(away);
        if (size.x >= size.y && size.x >= size.z)
        {
            which += (away.x > 0.0) ? 0 : 1;
        }
        else if (size.y >= size.z)
        {
            which += (away.y > 0.0) ? 2 : 3;
        }
        else
        {
            which += (away.z > 0.0) ? 4 : 5;
        }
    }
    // Pushed off the surface by about a texel at its distance.
    float metres = length(toLamp);
    vec3 pushed = position + normal * (0.006 * metres + 0.01);
    vec4 clip = lampShadowTiles[which].viewProjection * vec4(pushed, 1.0);
    if (clip.w <= 0.0)
    {
        return 1.0;
    }
    vec3 ndc = clip.xyz / clip.w;
    if (abs(ndc.x) > 1.0 || abs(ndc.y) > 1.0 || ndc.z > 1.0)
    {
        return 1.0;
    }
    vec4 tile = lampShadowTiles[which].tile;
    float margin = 1.5 * u_lampShadowTexel / tile.z;
    vec2 uv = tile.xy + clamp(ndc.xy * 0.5 + 0.5, vec2(margin), vec2(1.0 - margin)) * tile.zw;
    float depth = ndc.z * 0.5 + 0.5 - 0.0002;
    float lit = 0.0;
    for (int tap = 0; tap < 4; ++tap)
    {
        vec2 offset = (vec2(tap & 1, tap >> 1) - 0.5) * u_lampShadowTexel;
        lit += texture(u_lampShadowAtlas, vec3(uv + offset, depth));
    }
    return lit * 0.25;
}
#endif

void AddLamp(vec4 placeRange, vec3 color, vec4 directionCone, float cosInner, float shadowFirst, vec3 position,
             vec3 normal, vec3 viewDirection, float roughness, inout vec3 diffuse, inout vec3 highlight)
{
    vec3 toLamp = placeRange.xyz - position;
    float squared = max(dot(toLamp, toLamp), 0.01);
    float metres = sqrt(squared);
    float through = metres / max(placeRange.w, 0.01);
    float reach = clamp(1.0 - through * through * through * through, 0.0, 1.0);
    vec3 toward = toLamp / metres;
    float cone = 1.0;
    if (directionCone.w > -1.5)
    {
        cone = smoothstep(directionCone.w, max(cosInner, directionCone.w + 1e-4), dot(-toward, directionCone.xyz));
    }
    float facing = max(dot(normal, toward), 0.0);
#ifdef GHOST_CLUSTERED_LAMPS
    if (shadowFirst >= 0.0 && facing > 0.0 && reach > 0.0 && cone > 0.0)
    {
        cone *= LampShadow(int(shadowFirst), toLamp, position, normal, directionCone.w > -1.5);
    }
#endif
    vec3 arriving = color * (reach * reach * cone * facing / squared);
    diffuse += arriving;
    if (roughness < 1.0)
    {
        highlight += arriving * Highlight(normal, viewDirection, toward, roughness);
    }
}

// The sky in what is painted (Sands E30). The share of the fill a dielectric
// reflects at this angle: Schlick's Fresnel from its 4 %, the rise toward the
// edge held to what a surface this rough keeps (max(1 - roughness, 4 %), after
// Lagarde), and faded out toward a roughness of 1 as the sun's highlight is,
// so matte sand and clay reflect none of it.
float FillReflectance(vec3 normal, vec3 viewDirection, float roughness)
{
    float facing = clamp(dot(normal, viewDirection), 0.0, 1.0);
    float edge = max(1.0 - roughness, kSpecularReflectance);
    float fresnel = kSpecularReflectance + (edge - kSpecularReflectance) * pow(1.0 - facing, 5.0);
    return (1.0 - roughness) * fresnel;
}

// The share of the sun's light the clouds leave a point (Sands E35): the
// layer where the sun's ray from the point meets it, as cloudy as it is
// there, taking u_cloudShadow of the light. Called where every pixel of a
// draw calls it, since its pattern is filtered by how fast it changes.
float CloudLight(vec3 position)
{
    if (u_hasClouds == 0 || u_sunDirection.y <= 0.0)
    {
        return 1.0;
    }
    if (u_cloudVolume == 1)
    {
        return 1.0 - u_cloudShadow * (1.0 - CloudVolumeThrough(position, u_sunDirection));
    }
    vec2 under = position.xz + u_sunDirection.xz * ((u_cloudHeight - position.y) / u_sunDirection.y);
    return 1.0 - u_cloudShadow * CloudShare(under);
}

// The fill as a surface reflects it: the sky's light from above and, with the
// ground's colour, the sunlit ground's from below, by where it reflects. A
// rougher surface reflects more of the sky at once, so where it looks is drawn
// toward its own up and the horizon between the two is softened; a smooth one
// shows the horizon as a line.
vec3 ReflectedFill(vec3 normal, vec3 viewDirection, float roughness)
{
    if (u_hasBounce == 0)
    {
        return u_ambient;
    }
    float spread = roughness * roughness;
    float up = mix(reflect(-viewDirection, normal).y, normal.y, spread);
    float horizon = 0.02 + spread;
    vec3 toward = normalize(mix(reflect(-viewDirection, normal), normal, spread));
    return ReflectedLight(toward, roughness, u_ambient, GroundBounce(), smoothstep(-horizon, horizon, up));
}

// How much of what is in a frosted part is seen, by how near its face is to
// looking at the eye: all of it there, and none toward its edge, where the way
// through its wall is long and it has its own colour alone, a rim round what
// is in it.
float SeenInFrost(float facing)
{
    return smoothstep(0.5, 0.92, facing);
}

// The sun on a frosted part's coat, per unit of its light, by how near the
// face's normal is to half way between the sun and the eye: not the sun's
// point spread out, faint where it is wide, but a patch of one brightness
// with an edge, as a lamp's is on a matte thing: thirty degrees either way
// times the coat's roughness, its edge a degree, or a pixel, wide.
float CoatSunPatch(float halfwayCosine, float roughness)
{
    float away = degrees(acos(clamp(halfwayCosine, -1.0, 1.0)));
    float edge = 0.5 * max(1.0, fwidth(away));
    return 2.4 * (1.0 - smoothstep(30.0 * roughness - edge, 30.0 * roughness + edge, away));
}

// A shine painted on glass, as a cartoon's is: how much of it is here, two soft
// bands aslant the pane, a wide one and a thin. They lie on the part's own UVs,
// so a bent pane does not break them, and slide over it as the eye goes round
// it, never with the screen. A face whose UVs stand still has none, nor one seen
// from behind, and they go where a pair is a few pixels wide and would flicker.
float GlassShine(vec2 st, vec3 faceNormal, vec3 viewDirection)
{
    float laid = dot(st, u_shine.yz);
    vec3 across = vec3(faceNormal.z, 0.0, -faceNormal.x);
    across /= max(length(across), 0.05);
    float along = laid - 0.45 * dot(viewDirection, across);
    float perPixel = fwidth(along);
    float seen = smoothstep(0.0, 0.25, dot(faceNormal, viewDirection)) * (1.0 - smoothstep(0.08, 0.2, perPixel)) *
                 step(1e-6, fwidth(laid));
    float place = fract(along);
    float soft = 0.035 + perPixel;
    float wide = smoothstep(0.30 - soft, 0.30 + soft, place) * (1.0 - smoothstep(0.50 - soft, 0.50 + soft, place));
    float thin = smoothstep(0.60 - soft, 0.60 + soft, place) * (1.0 - smoothstep(0.66 - soft, 0.66 + soft, place));
    return seen * max(wide, thin);
}

// The light behind a frosted part, spread over `pixels` either way: its
// middle, and six places round it at half as far and six at as far, each a mip
// whose texels meet, their weights a bell's.
vec4 BehindSpread(float pixels)
{
    vec2 middle = gl_FragCoord.xy * u_behindTexel;
    float level = log2(max(0.3 * pixels, 1.0));
    vec4 sum = textureLod(u_behind, middle, level);
    float weights = 1.0;
    for (int number = 0; number < 12; number++)
    {
        bool isFar = number >= 6;
        float angle = (float(number) + (isFar ? 0.5 : 0.0)) * 1.0471975512;
        float weight = isFar ? 0.22 : 0.68;
        vec2 away = vec2(cos(angle), sin(angle)) * (isFar ? pixels : 0.5 * pixels);
        sum += weight * textureLod(u_behind, middle + away * u_behindTexel, level);
        weights += weight;
    }
    return sum / weights;
}

// The same lobe per unit of reflectance, for a metal, whose reflectance is its
// colour: weighted towards 1 as it is more metal, so a rough metal keeps its
// reflection (spread wide, it is the metal's whole look) where a rough
// dielectric's fades to matte.
float SunLobe(vec3 normal, vec3 viewDirection, float roughness)
{
    vec3 halfway = normalize(u_sunDirection + viewDirection);
    float width = max(roughness * roughness, 0.01);
    float exponent = 2.0 / (width * width) - 2.0;
    float normalization = (exponent + 8.0) / 25.13274;
    return normalization * pow(max(dot(normal, halfway), 0.0), exponent);
}

)GLSL";

    const char* kFragmentShaderLaidOn = R"GLSL(// A texture laid down so that it never visibly repeats, after Mikkelsen's
// hex-tiling (JCGT 2022): the UV plane is cut into a hexagonal grid, each hex
// shows the texture turned by its own random angle and shifted by its own
// random offset, and where three hexes meet their three samples are blended.
// The blend's weights are sharpened and lean towards the brighter sample, so
// the join reads as one surface rather than a cross-fade of three. Every
// sample is taken with the gradients of the plain, unbroken UV, turned as the
// sample is, so the sampler picks the level it would for a plain repeat, and
// the edges between hexes, where the UV jumps, get no hairline: a texture()
// there would see the jump in its derivatives and fetch the coarsest level.
vec2 HexHash(ivec2 cell)
{
    vec2 p = vec2(cell);
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

// 2 sqrt 3: the lattice is scaled so a hex is about a third of a tile across,
// which is small enough that a tile's repeat is never seen whole.
const float kHexScale = 3.4641016;
const float kHexSkew = 0.57735027;
const float kHexStretch = 1.15470054;

// The three hex centres nearest st, as ids on a triangular lattice, and the
// barycentric weights of st between them.
void HexGrid(vec2 st, out vec3 weights, out ivec2 id1, out ivec2 id2, out ivec2 id3)
{
    st *= kHexScale;
    vec2 skewed = vec2(st.x - kHexSkew * st.y, kHexStretch * st.y);
    ivec2 base = ivec2(floor(skewed));
    vec3 local = vec3(fract(skewed), 0.0);
    local.z = 1.0 - local.x - local.y;
    if (local.z > 0.0)
    {
        weights = vec3(local.z, local.y, local.x);
        id1 = base;
        id2 = base + ivec2(0, 1);
        id3 = base + ivec2(1, 0);
    }
    else
    {
        weights = vec3(-local.z, 1.0 - local.y, 1.0 - local.x);
        id1 = base + ivec2(1, 1);
        id2 = base + ivec2(1, 0);
        id3 = base + ivec2(0, 1);
    }
}

vec2 HexCentre(ivec2 id)
{
    vec2 vertex = vec2(id);
    return vec2(vertex.x + 0.5 * vertex.y, vertex.y / kHexStretch) / kHexScale;
}

vec4 SampleHex(sampler2D image, ivec2 id, vec2 st, vec2 dstdx, vec2 dstdy)
{
    float angle = HexHash(id).x * 6.2831853;
    vec2 offset = HexHash(id + ivec2(1009, 1013));
    float c = cos(angle);
    float s = sin(angle);
    mat2 turn = mat2(c, s, -s, c);
    vec2 centre = HexCentre(id);
    vec2 turned = turn * (st - centre) + centre + offset;
    return textureGrad(image, turned, turn * dstdx, turn * dstdy);
}

// With the UV's change across a pixel given: what a caller that may branch
// per pixel passes, having taken it where every pixel of a quad runs
// (sands-engine.md E18), since a derivative is undefined in a branch.
vec4 SampleStochasticGrad(sampler2D image, vec2 st, vec2 dstdx, vec2 dstdy)
{
    vec3 weights;
    ivec2 id1;
    ivec2 id2;
    ivec2 id3;
    HexGrid(st, weights, id1, id2, id3);
    vec4 sample1 = SampleHex(image, id1, st, dstdx, dstdy);
    vec4 sample2 = SampleHex(image, id2, st, dstdx, dstdy);
    vec4 sample3 = SampleHex(image, id3, st, dstdx, dstdy);

    const vec3 kLuma = vec3(0.299, 0.587, 0.114);
    vec3 brightness = vec3(dot(sample1.rgb, kLuma), dot(sample2.rgb, kLuma), dot(sample3.rgb, kLuma));
    vec3 sharpened = mix(vec3(1.0), brightness, 0.6) * pow(weights, vec3(7.0));
    sharpened /= max(sharpened.x + sharpened.y + sharpened.z, 1e-6);
    return sharpened.x * sample1 + sharpened.y * sample2 + sharpened.z * sample3;
}

vec4 SampleStochastic(sampler2D image, vec2 st)
{
    return SampleStochasticGrad(image, st, dFdx(st), dFdy(st));
}

// Any of the entity's images, laid on as its texture is.
vec4 SampleLaidOn(sampler2D image, vec2 st)
{
    return (u_stochastic == 1) ? SampleStochastic(image, st) : texture(image, st);
}

// The same, the UV's change across a pixel given (SampleStochasticGrad).
vec4 SampleLaidOnGrad(sampler2D image, vec2 st, vec2 dstdx, vec2 dstdy)
{
    return (u_stochastic == 1) ? SampleStochasticGrad(image, st, dstdx, dstdy) : textureGrad(image, st, dstdx, dstdy);
}
)GLSL";

    // A layer lying on the ground (GroundLayer.h, sands-engine.md E3): a grid
    // of texels over the world's X and Z, a byte of thickness each, in chunks.
    // Its grid (which chunk is Full, Bare or in which slot, the slots'
    // texels, every chunk's coverage) and its readers are GroundLayerGlsl's,
    // which HeightfieldGlsl brings in ahead of this, since a heightfield's
    // points read the layer's round edge too (E57). The texels are read a
    // texel at a time and blended here, so a chunk's edge blends into its
    // neighbour's texels as any texel does into the next. A chunk with no
    // slot is read from its coverage, filtered (E3c): its thickness only,
    // since it is far, where a lip is under a pixel.
    const char* kFragmentShaderGroundLayer = R"GLSL(
// Linear, decoded on the CPU.
uniform vec3 u_groundLayerColor;
uniform float u_groundLayerRoughness;
uniform float u_groundLayerGrain;
uniform float u_groundLayerGrainMetres;
uniform float u_groundLayerEdgeShade;
// Wind ripples (sands-engine.md E16): their height and spacing in metres, and
// the wind they lie across, a unit vector on the ground.
uniform float u_groundLayerRippleHeight;
uniform float u_groundLayerRippleMetres;
uniform vec2 u_groundLayerRippleWind;
// How the sun lights it (sands-engine.md E34): a slope's turn toward the sun
// counted u_groundLayerSlopeLight times and its turn from it
// u_groundLayerShadeSlopeLight times (E39), its sheen, and its grains'
// glints, the spread and the glinting share as cosines of their angles.
uniform float u_groundLayerSlopeLight;
uniform float u_groundLayerShadeSlopeLight;
// How rough its matte light is, 0 to 1 (GroundLayerRoughLight).
uniform float u_groundLayerDiffuseRoughness;
// The sun through its crests (GroundLayerGlowAt): how many times the sun's
// light on level ground, its colour, how far either way along the sun's line
// the ground is looked at, and the large ripples' share of it.
uniform float u_groundLayerGlow;
uniform vec3 u_groundLayerGlowColor;
uniform float u_groundLayerGlowMetres;
uniform float u_groundLayerGlowRipples;
uniform float u_groundLayerSheen;
uniform float u_groundLayerSheenRoughness;
uniform float u_groundLayerGlitter;
uniform float u_groundLayerGlitterMetres;
uniform float u_groundLayerGlitterSpread;
uniform float u_groundLayerGlitterWithin;
// Detail at every distance (sands-engine.md E36), each none at 0: a second
// set of ripples; the cosines of the slopes the ripples fade out between on
// a slip face, the steeper first (none, -3 and -2); patches toward a colour,
// streaks along the wind, and a floor between dunes in a colour of its own.
uniform float u_groundLayerLargeRippleHeight;
uniform float u_groundLayerLargeRippleMetres;
// How calm the large set lies (E106), 1 the long even lines of E75.
uniform float u_groundLayerLargeRippleCalm;
uniform float u_groundLayerLargeRippleFar;
uniform float u_groundLayerLargeRippleFarShare;
uniform float u_groundLayerSmoothSteeper;
uniform float u_groundLayerSmoothFrom;
// Which way a slip face looks (E62): the cosines between a face's way
// downhill and the ripples' wind that its smoothness fades in between, the
// wider first; -3 and -2 where every steep face is smooth, as before.
uniform float u_groundLayerSmoothLeeFrom;
uniform float u_groundLayerSmoothLeeWhole;
uniform vec3 u_groundLayerPatchColor;
uniform float u_groundLayerPatchAmount;
uniform float u_groundLayerPatchMetres;
uniform float u_groundLayerStreakAmount;
uniform float u_groundLayerStreakMetres;
uniform float u_groundLayerBrushAmount;
uniform float u_groundLayerBrushMetres;
uniform float u_groundLayerBrushLength;
uniform float u_groundLayerBrushContour;
uniform float u_groundLayerBrushCrispness;
// Contour lines (E66b): how much darker on a line, how many metres of height
// apart, how many pixels wide, the reach in metres, the wobble in metres.
uniform float u_groundLayerContourAmount;
uniform float u_groundLayerContourMetres;
uniform float u_groundLayerContourPixels;
uniform float u_groundLayerContourReach;
uniform float u_groundLayerContourWobble;
uniform vec3 u_groundLayerFloorColor;
uniform float u_groundLayerFloorAmount;
uniform float u_groundLayerFloorMetres;
// Its colour by its height over the ground round it (E83): how far round a
// point the ground's mean is read; the crests' colour, amount and the height
// over that mean they are whole at; and the feet's, below it.
uniform float u_groundLayerReliefMetres;
uniform vec3 u_groundLayerCrestColor;
uniform float u_groundLayerCrestAmount;
uniform float u_groundLayerCrestMetres;
uniform vec3 u_groundLayerFootColor;
uniform float u_groundLayerFootAmount;
uniform float u_groundLayerFootMetres;
// The layer's colour in the shade (E69): the colour, how far toward it, and
// the share of level ground's sun from which there is none of it.
uniform vec3 u_groundLayerShadeColor;
uniform float u_groundLayerShadeAmount;
uniform float u_groundLayerShadeEdge;
uniform float u_groundLayerShadeSoftness;
// The painted edge of a shadow that falls on it (GroundLayerLook's
// `shadowEdge...`).
uniform vec3 u_groundLayerShadowEdgeColor;
uniform float u_groundLayerShadowEdgeAmount;
uniform float u_groundLayerShadowEdgeInside;
// Form in it: the open sky's light, how far round a point it is read, and the
// large ripples' (GroundLayerLook's `shadeSky`).
uniform float u_groundLayerShadeSky;
uniform float u_groundLayerShadeSkyMetres;
uniform float u_groundLayerShadeRipples;
// How much of the shade is drawn at this hour (GroundLayer::ShadeShare).
uniform float u_groundLayerShadeShare;
// The layer's colour by night (E71), how far it is drawn in it, and how
// bright against the light it has (E108).
uniform vec3 u_groundLayerNightColor;
uniform float u_groundLayerNightShare;
uniform float u_groundLayerNightBrightness;
// The night's colours by a dune's form (GroundLayer::NightForm), w how far they
// are taken and how much darker the second is; how much lighter the first is,
// one over the steepness a face counts whole at, what the sky counts and how
// far round it is read; how much lighter the first is where the light reaches
// it; and this pixel's own, 1 the first, -1 the second, and its lighter.
uniform vec4 u_groundLayerNightToward;
uniform vec4 u_groundLayerNightAway;
uniform vec4 u_groundLayerNightForm;
uniform float u_groundLayerNightLit;
float g_groundNightTurn = 0.0;
float g_groundNightLighter = 0.0;

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(
// A light on the layer in the night's hue (E71), at its own luminance times
// the night's brightness (E108), as far as the night's share and the layer's
// cover say.
vec3 GroundLayerNightHue(vec3 light, float cover)
{
    vec3 luminanceOf = vec3(0.2126, 0.7152, 0.0722);
    vec3 hue = mix(u_groundLayerNightColor,
                   (g_groundNightTurn > 0.0) ? u_groundLayerNightToward.rgb : u_groundLayerNightAway.rgb,
                   abs(g_groundNightTurn) * u_groundLayerNightToward.w);
    float lighter = (g_groundNightTurn > 0.0) ? g_groundNightLighter : u_groundLayerNightAway.w;
    vec3 night = hue * u_groundLayerNightBrightness * (1.0 + lighter * g_groundNightTurn) *
                 (dot(light, luminanceOf) / max(dot(hue, luminanceOf), 1e-4));
    return mix(light, night, u_groundLayerNightShare * cover);
}
// The ripples from place to place (E48): how far they differ, in patches how
// many metres across, and how much of the fill light their troughs lose,
// each none at 0; and what share of their faces' turn toward the sun lights
// them, 1 whole.
uniform float u_groundLayerRippleVariety;
uniform float u_groundLayerRipplePatchMetres;
// The small ripples in cells (E92): cells about u_groundLayerRippleCellMetres
// across (0, none), each its ripples turned by up to
// u_groundLayerRippleCellTurn radians either way off the wind and their
// spacing by up to u_groundLayerRippleCellSpread of it, two cells' fields
// crossing over a seam u_groundLayerRippleCellSeamMetres wide.
uniform float u_groundLayerRippleCellMetres;
uniform float u_groundLayerRippleCellTurn;
uniform float u_groundLayerRippleCellSpread;
uniform float u_groundLayerRippleCellSeamMetres;
// Scarps (E93): sparse sharp steps along the contours of a warped field
// u_groundLayerScarpMetres across (0, none), and ripples in clusters along
// the same contours; see GroundLayerScarps.
uniform float u_groundLayerScarpMetres;
uniform float u_groundLayerScarpWarp;
uniform float u_groundLayerScarpLevels;
uniform float u_groundLayerScarpHeight;
uniform float u_groundLayerScarpSharpness;
uniform float u_groundLayerScarpSparseness;
uniform float u_groundLayerScarpRippleHeight;
uniform float u_groundLayerScarpRippleLevels;
uniform float u_groundLayerScarpRipplePatch;
uniform float u_groundLayerScarpReach;
uniform float u_groundLayerScarpRippleKeep;
uniform float u_groundLayerScarpStretch;
uniform float u_groundLayerRippleRelief;
uniform float u_groundLayerRippleHighlight;
// A coverage cell's side in texels.
uniform float u_groundLayerCellTexels;
// Whether its edge is lit as a lip, the bare ground beside it in its shade.
uniform int u_groundLayerLip;
// Its marks (sands-engine.md E19b): a finer grid over the chunks nearest the
// camera, which u_groundLayerChunks' second number gives the slot of (0 for
// none, the slot plus 1); faded out before u_groundLayerMarkReach from the
// camera.
uniform int u_groundLayerHasMarks;
uniform sampler2DArray u_groundLayerMarks;
uniform float u_groundLayerMarkTexelMetres;
uniform int u_groundLayerMarkTexelsPerChunk;
uniform float u_groundLayerMarkShade;
uniform float u_groundLayerMarkSmoothing;
uniform float u_groundLayerMarkReach;
// Its pressed marks (sands-engine.md E19e): the marks' second channel, how
// deep the ground is pressed, 1 at u_groundLayerPressedMetres and -1 raised
// as far (E91), a pressed floor up to u_groundLayerPressedShade darker.
uniform int u_groundLayerHasPressedMarks;
// Whether its marks dry: their third channel then says how much of each is
// fresh, in the mark's own measure, which the marks' shade and the colour
// beneath are drawn by.
uniform int u_groundLayerHasFreshMarks;
uniform float u_groundLayerPressedMetres;
uniform float u_groundLayerPressedShade;
// Whether the layer is the ground's own stuff, its steep faces the layer too
// where they stand above u_groundLayerSidesFrom, in world metres (E19d).
uniform int u_groundLayerCoversSides;
// Whether what it lies on is level at u_groundLayerSidesFrom (E52): the layer
// is then all that stands above that, and the bare ground is lit level.
uniform int u_groundLayerOnLevelGround;
// Wet (sands-engine.md E45): how wet the layer is, 0 to 1, none at 0; laid out
// from drops falling (0) to drying, its ripples' crests first (1); what its
// colour is multiplied by where it is wet, channel by channel; and the width
// of a drop's stain, in metres.
uniform float u_groundLayerWetness;
uniform float u_groundLayerDrying;
uniform vec3 u_groundLayerWetShade;
uniform float u_groundLayerDropMetres;
// Beneath (sands-engine.md E119): what its colour is multiplied by where it
// was cut deep, channel by channel; and how far (x, 0 none), under how thick
// a crust (y) and over how deep a fade (z), in metres, with how far the ground
// changed where a mark is whole (w).
uniform vec3 u_groundLayerDeepShade;
uniform vec4 u_groundLayerDeep;
// Deeper still: what its colour is multiplied by as far down as the colour
// goes on, and how far that is as a share of the deepest its marks tell (x,
// 0 none), whose fourth channel then says how deep each was dug
// (GroundLayer's DepthMark).
uniform vec3 u_groundLayerDeeperShade;
uniform float u_groundLayerDeeper;
// Its strata: how much lighter or darker one is at the most (x, 0 none), how
// thick (y) and how far they bend up and down (z), in metres, and how much of
// them is drawn where a cut is level (w).
uniform vec4 u_groundLayerStrata;
// The floor's relief (sands-engine.md E123): how deep its joints are drawn at
// most, in metres (x, 0 none), out to how far from the camera (y), and how
// much of its own shadow (z) and of the fill its depth takes (w).
uniform vec4 u_groundLayerFloorRelief;
// The floor's own light (E123 b): its share of the scene's fill (x) and of
// its sun (y), 1 each the scene's own.
uniform vec2 u_groundLayerFloorLight;
// The floor's variety (sands-engine.md E125): its image laid in stones, how
// many across one of its tiles (x, 0 none) with a stone at each one's corner
// of that reach (y, a share of a stone's width, 0 none); how far a stone's
// tone differs from its neighbours' (z) and how much lower one may lie (w, a
// share of the relief).
uniform vec4 u_groundLayerFloorStones;
// Its patches: how wide (x, metres) and how far their tone differs (y); the
// share of its stones laid later (z) and how much paler those are (w).
uniform vec4 u_groundLayerFloorPatches;
// Its special stones (E125 c): the share of its stones that are one (x), how
// many its image holds (y), and the first one's column and row there (z, w).
uniform vec4 u_groundLayerFloorSpecial;
// What the layer left on its floor: its colour; how much of the floor's
// joints hold it (x), how high it stands in a joint (y, a share of the
// relief), how wide its drifts are (z, metres) and how much of it lies over
// the stones as dust (w).
uniform vec3 u_groundLayerFloorLeftColor;
uniform vec4 u_groundLayerFloorLeft;
// The floor's polish: how much a clean stone's top reflects (x, 0 none), how
// rough it is (y), how far its stones differ (z) and how much of what stands
// round it is seen in it (w), which the picture beside it holds (half the
// target's size: premultiplied, its alpha how much the picture knows of what is
// mirrored there).
uniform vec4 u_groundLayerFloorPolish;
uniform sampler2D u_floorMirror;
// Whether the floor's relief and its polish are held to what a pixel can
// draw of a joint: 0, each cut at a pixel's one reading however far off.
uniform int u_floorHeldToPixel;
// How much of the sky's colour the bare floor takes, 1 the scene's own.
uniform float u_groundLayerFloorSkyTint;

// Between four texels' centres: plusX is +X of the first, plusZ +Z of it.
float GroundLayerBlend(float first, float plusX, float plusZ, float plusBoth, vec2 within)
{
    return mix(mix(first, plusX, within.x), mix(plusZ, plusBoth, within.x), within.y);
}

// The layer at a point on the ground: its thickness, 0 to 1 between the texel
// centres; the slope of its top along X and Z, from its thickness a texel
// either way; and how much thicker it is around the point than at it, which
// is where bare ground lies in its shade. Where a coverage cell is six
// pixels across or fewer (`texelsPerPixel` the fewer of the two axes'), the
// coverage alone answers, in one read: texels far under a pixel, unfiltered,
// only shimmer and thrash the cache (sands-engine.md E3c), and their lip
// has faded out already.
void GroundLayerAt(vec2 ground, float texelsPerPixel, out float thickness, out vec2 slope, out float beside)
{
    vec2 position = (ground - u_groundLayerOrigin) / u_groundLayerTexelMetres - 0.5;
    // Two texels past the grid nothing it holds reaches the point.
    vec2 extent = vec2(u_groundLayerChunkCount * u_groundLayerTexelsPerChunk);
    if (any(lessThan(position, vec2(-2.0))) || any(greaterThan(position, extent + 1.0)))
    {
        thickness = u_groundLayerBeyond;
        slope = vec2(0.0);
        beside = 0.0;
        return;
    }
    if (texelsPerPixel * 6.0 >= u_groundLayerCellTexels)
    {
        thickness = GroundLayerCoverage(position + 0.5);
        slope = vec2(0.0);
        beside = 0.0;
        return;
    }
    vec2 cornerFloor = floor(position);
    ivec2 corner = ivec2(cornerFloor);
    vec2 within = position - cornerFloor;

    // The twelve texels the point and its four neighbours fall between: the
    // corner's row and the next, four wide, and two above and two below. All
    // but the points beside a chunk's edge read them from one chunk, which
    // answers at once when it is whole or bare, and gives its slot otherwise.
    int side = u_groundLayerTexelsPerChunk;
    ivec2 chunk = GroundLayerChunkOf(corner);
    ivec2 chunkCorner = chunk * side;
    ivec2 cornerWithin = corner - chunkCorner;
    int slot = -1;
    if (all(greaterThanEqual(cornerWithin, ivec2(1))) && all(lessThanEqual(cornerWithin, ivec2(side - 3))) &&
        all(greaterThanEqual(chunk, ivec2(0))) && all(lessThan(chunk, u_groundLayerChunkCount)))
    {
        uint entry = texelFetch(u_groundLayerChunks, chunk, 0).r;
        if (entry < 2u || entry == kGroundLayerCoverageEntry)
        {
            thickness = (entry == 0u) ? 1.0 : (entry == 1u) ? 0.0 : GroundLayerCoverage(position + 0.5);
            slope = vec2(0.0);
            beside = 0.0;
            return;
        }
        slot = int(entry) - 2;
    }
    float nearRow[4];
    float farRow[4];
    for (int column = 0; column < 4; column++)
    {
        nearRow[column] = GroundLayerTap(corner + ivec2(column - 1, 0), chunkCorner, slot);
        farRow[column] = GroundLayerTap(corner + ivec2(column - 1, 1), chunkCorner, slot);
    }
    float belowFirst = GroundLayerTap(corner + ivec2(0, -1), chunkCorner, slot);
    float belowSecond = GroundLayerTap(corner + ivec2(1, -1), chunkCorner, slot);
    float aboveFirst = GroundLayerTap(corner + ivec2(0, 2), chunkCorner, slot);
    float aboveSecond = GroundLayerTap(corner + ivec2(1, 2), chunkCorner, slot);

    thickness = GroundLayerBlend(nearRow[1], nearRow[2], farRow[1], farRow[2], within);
    float plusX = GroundLayerBlend(nearRow[2], nearRow[3], farRow[2], farRow[3], within);
    float minusX = GroundLayerBlend(nearRow[0], nearRow[1], farRow[0], farRow[1], within);
    float plusZ = GroundLayerBlend(farRow[1], farRow[2], aboveFirst, aboveSecond, within);
    float minusZ = GroundLayerBlend(belowFirst, belowSecond, nearRow[1], nearRow[2], within);
    slope = vec2(plusX - minusX, plusZ - minusZ) * (u_groundLayerDepth / (2.0 * u_groundLayerTexelMetres));
    beside = clamp((plusX + minusX + plusZ + minusZ) * 0.25 - thickness, 0.0, 1.0);
}

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// One mark, how deep it is pressed (E19e), how much of it is fresh and how
// deep it was dug, 0 to 1 each: its chunk's, and none where the chunk keeps
// none or past the grid. A layer without pressed marks keeps one channel,
// whose second reads 0, and one that neither dries nor tells its depths two,
// whose fourth reads 1; what it does not keep is not asked.
vec4 GroundLayerMark(ivec2 mark)
{
    ivec2 extent = u_groundLayerChunkCount * u_groundLayerMarkTexelsPerChunk;
    if (any(lessThan(mark, ivec2(0))) || any(greaterThanEqual(mark, extent)))
    {
        return vec4(0.0);
    }
    ivec2 chunk = ivec2(floor((vec2(mark) + 0.5) / float(u_groundLayerMarkTexelsPerChunk)));
    uint entry = texelFetch(u_groundLayerChunks, chunk, 0).g;
    if (entry == 0u)
    {
        return vec4(0.0);
    }
    return texelFetch(u_groundLayerMarks, ivec3(mark - chunk * u_groundLayerMarkTexelsPerChunk, int(entry) - 1), 0);
}

// The marks at a point of their grid, in marks from the first one's centre:
// the four round it blended, each as a mark, as pressed, as fresh and as dug.
// All four in one chunk, but beside a chunk's edge: its entry read once, and
// the four blended by the texture's filter, one read.
vec4 GroundLayerMarksNear(vec2 position)
{
    vec2 cornerFloor = floor(position);
    ivec2 corner = ivec2(cornerFloor);
    vec2 within = position - cornerFloor;
    int side = u_groundLayerMarkTexelsPerChunk;
    ivec2 chunk = ivec2(floor((cornerFloor + 0.5) / float(side)));
    ivec2 cornerWithin = corner - chunk * side;
    if (all(greaterThanEqual(cornerWithin, ivec2(0))) && all(lessThan(cornerWithin, ivec2(side - 1))) &&
        all(greaterThanEqual(chunk, ivec2(0))) && all(lessThan(chunk, u_groundLayerChunkCount)))
    {
        uint entry = texelFetch(u_groundLayerChunks, chunk, 0).g;
        if (entry == 0u)
        {
            return vec4(0.0);
        }
        vec2 st = (vec2(cornerWithin) + 0.5 + within) / float(side);
        return textureLod(u_groundLayerMarks, vec3(st, float(int(entry) - 1)), 0.0);
    }
    vec4 first = GroundLayerMark(corner);
    vec4 plusX = GroundLayerMark(corner + ivec2(1, 0));
    vec4 plusZ = GroundLayerMark(corner + ivec2(0, 1));
    vec4 plusBoth = GroundLayerMark(corner + ivec2(1, 1));
    return mix(mix(first, plusX, within.x), mix(plusZ, plusBoth, within.x), within.y);
}

// How marked the ground is at a point, 0 to 1 (E19b): the four marks round it
// blended and cut at half within half a pixel, so a mark's edge is sharp at
// any distance and a mark under a pixel is its share of it, faded out with
// the distance from the camera before the marks' reach. The derivative is
// taken where every pixel of a quad runs. And how deep it is pressed there
// (E19e), -1 (raised, E91) to 1, not cut, with the slope of that depth in metres down a
// metre along X and Z: from the marks half a mark to either side, so it turns
// smoothly from one mark to the next, read only where the ground is pressed.
// Both fade out with the marks, and the slope as a mark shrinks under a
// pixel too, where it would only flicker.
// A mark, cut at half so its edge is crisp; `changed` is its value as read,
// faded with it, how far the ground changed there as a share of a whole mark
// (E119), `dug` how deep it was dug, as its marks tell it, and `fresh` how
// much of the change has not dried, all of it on a layer whose marks do not.
float GroundLayerMarkAt(vec2 ground, float distance, vec2 metresPerPixel, out float pressed, out vec2 pressedSlope,
                        out float changed, out float dug, out float fresh)
{
    float fade = 1.0 - smoothstep(0.8 * u_groundLayerMarkReach, u_groundLayerMarkReach, distance);
    vec4 value = vec4(0.0);
    pressedSlope = vec2(0.0);
    if (u_groundLayerHasMarks == 1 && fade > 0.0)
    {
        vec2 position = (ground - u_groundLayerOrigin) / u_groundLayerMarkTexelMetres - 0.5;
        value = fade * GroundLayerMarksNear(position);
        float marksPerPixel = max(metresPerPixel.x, metresPerPixel.y) / u_groundLayerMarkTexelMetres;
        float detail = 1.0 - smoothstep(0.5, 1.5, marksPerPixel);
        if (u_groundLayerHasPressedMarks == 1 && value.y != 0.0 && detail > 0.0)
        {
            float acrossX = GroundLayerMarksNear(position + vec2(0.5, 0.0)).y -
                            GroundLayerMarksNear(position - vec2(0.5, 0.0)).y;
            float acrossZ = GroundLayerMarksNear(position + vec2(0.0, 0.5)).y -
                            GroundLayerMarksNear(position - vec2(0.0, 0.5)).y;
            pressedSlope = fade * detail * vec2(acrossX, acrossZ) * (u_groundLayerPressedMetres / u_groundLayerMarkTexelMetres);
        }
    }
    pressed = (u_groundLayerHasPressedMarks == 1) ? value.y : 0.0;
    changed = value.x;
    dug = value.w;
    fresh = (u_groundLayerHasFreshMarks == 1) ? value.z : value.x;
    float edge = max(fwidth(value.x) * 0.5, 0.001);
    return smoothstep(0.5 - edge, 0.5 + edge, value.x);
}

// A lattice point's hash, 0 to 1, in integers, so it is as good a kilometre
// from the origin as beside it.
float GroundLayerHash(ivec2 cell)
{
    uvec2 bits = uvec2(cell);
    uint mixed = bits.x * 1597334677u ^ bits.y * 3812015801u;
    mixed = (mixed ^ (mixed >> 16u)) * 2246822519u;
    mixed = mixed ^ (mixed >> 13u);
    return float(mixed) * (1.0 / 4294967295.0);
}

// Value noise, 0 to 1, its lattice a unit apart.
float GroundLayerNoise(vec2 point)
{
    vec2 cellFloor = floor(point);
    ivec2 cell = ivec2(cellFloor);
    vec2 within = point - cellFloor;
    vec2 blend = within * within * (3.0 - 2.0 * within);
    return mix(mix(GroundLayerHash(cell), GroundLayerHash(cell + ivec2(1, 0)), blend.x),
               mix(GroundLayerHash(cell + ivec2(0, 1)), GroundLayerHash(cell + ivec2(1, 1)), blend.x), blend.y);
}

// The tone of the layer's strata at a point of the world, -1 to 1: thick ones
// and ones a third as thick within them, each of one tone up to the next
// one's edge, which is as soft as a pixel is tall there, and none where one is
// thinner than a pixel.
float GroundLayerStrataAt(vec3 place, float heightPerPixel)
{
    float bend = u_groundLayerStrata.z * (0.7 * GroundLayerNoise(place.xz * 0.19 + vec2(11.0, 47.0)) +
                                          0.3 * GroundLayerNoise(place.xz * 0.83 + vec2(5.0, 23.0)));
    float thickness = max(u_groundLayerStrata.y, 0.0001);
    float weight = 0.6;
    float tone = 0.0;
    for (int size = 0; size < 2; size++)
    {
        float perPixel = heightPerPixel / thickness;
        float shown = weight * (1.0 - smoothstep(0.4, 1.0, perPixel));
        if (shown > 0.0)
        {
            float along = (place.y + bend) / thickness;
            float own = floor(along);
            float first = GroundLayerHash(ivec2(int(own), 71 + size));
            float next = GroundLayerHash(ivec2(int(own) + 1, 71 + size));
            tone += shown * (2.0 * mix(first, next, smoothstep(1.0 - clamp(perPixel, 0.15, 1.0), 1.0, along - own)) - 1.0);
        }
        thickness *= 0.34;
        weight = 0.4;
    }
    return tone;
}

// What the layer's colour is multiplied by at a point: a fine grain and one
// six times coarser, each fading out as it shrinks under a pixel, so the
// layer far away is its colour rather than a shimmer. The point is in grains
// from the origin, a pixel spanning cellsPerPixel of them.
float GroundLayerGrainOf(vec2 cells, float cellsPerPixel)
{
    float fineWeight = 0.6 * clamp(2.0 - cellsPerPixel, 0.0, 1.0);
    float coarseWeight = 0.4 * clamp(2.0 - cellsPerPixel / 6.0, 0.0, 1.0);
    if (u_groundLayerGrain <= 0.0 || fineWeight + coarseWeight <= 0.0)
    {
        return 1.0;
    }
    float fine = fineWeight * (GroundLayerNoise(cells) - 0.5);
    float coarse = coarseWeight * (GroundLayerNoise(cells / 6.0) - 0.5);
    return 1.0 + 2.0 * u_groundLayerGrain * (fine + coarse);
}

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// The layer's grain on the ground at a point, as seen from above.
float GroundLayerGrain(vec2 ground)
{
    vec2 cells = ground / u_groundLayerGrainMetres;
    return GroundLayerGrainOf(cells, max(fwidth(cells.x), fwidth(cells.y)));
}

// Dry (sands-engine.md E54): a grain at the picture's own size, how far the
// layer's colour varies in specks about so many pixels across, out to so
// many metres from the camera (0, everywhere); how far its ripples' crests
// are edges; and the slope of a mark's lumps, each about so many metres
// across. Each none at 0.
uniform float u_groundLayerSpeckle;
uniform float u_groundLayerSpecklePixels;
uniform float u_groundLayerSpeckleReach;
uniform float u_groundLayerGrainRelief;
uniform float u_groundLayerRippleCrispness;
uniform float u_groundLayerMarkRelief;
uniform float u_groundLayerMarkReliefMetres;

// One size of the speckle at a point, in its lattice's cells (E54): how much
// lighter the layer is there, -1 to 1 and 0 on the whole. Two value noises,
// one nearly twice as fine as the other, so it is a tooth and not blots;
// `size` moves the noises, so no size's specks lie on the next's.
float GroundLayerSpecksOf(vec2 cells, float size)
{
    return GroundLayerNoise(cells + vec2(17.0, 3.0) * size) +
           GroundLayerNoise(cells * 1.87 + vec2(5.0, 29.0) * size) - 1.0;
}

// What the layer's colour is multiplied by for its speckle at a point (E54),
// where a pixel spans `metresPerPixel` of the ground, `distance` from the
// camera. The specks' lattice is a whole power of two of a millimetre, the
// one whose cell is nearest under the pixels asked for, mixed with the next
// one up by how far between them the pixel's span is: so a speck is about as
// many pixels across at any distance, one size fades into the next as the
// ground comes nearer, and no lattice is ever finer than the picture. A pixel
// that spans more of the ground one way than the other, as ground seen
// across does, takes its longer span, so its specks lie long across the
// view, as foreshortened grain does, and none shimmers.
float GroundLayerSpeckle(vec2 ground, float metresPerPixel, float distance)
{
    float reach = 1.0;
    if (u_groundLayerSpeckleReach > 0.0)
    {
        reach = 1.0 - smoothstep(0.5 * u_groundLayerSpeckleReach, u_groundLayerSpeckleReach, distance);
    }
    if (u_groundLayerSpeckle <= 0.0 || reach <= 0.0)
    {
        return 1.0;
    }
    float level = log2(max(metresPerPixel * u_groundLayerSpecklePixels, 0.00025) * 1024.0);
    float whole = floor(level);
    float cell = exp2(whole) / 1024.0;
    float specks = mix(GroundLayerSpecksOf(ground / cell, whole), GroundLayerSpecksOf(ground / (2.0 * cell), whole + 1.0),
                       level - whole);
    return 1.0 + u_groundLayerSpeckle * reach * specks;
}

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// A lattice point's gradient (E48): a unit vector at its hash's angle.
vec2 GroundLayerLatticeGradient(ivec2 cell)
{
    float angle = 6.2831853 * GroundLayerHash(cell);
    return vec2(cos(angle), sin(angle));
}

// Gradient noise, about -0.7 to 0.7, its lattice a unit apart (Perlin's, its
// corners blended by the quintic), and its gradient, worked out with it
// rather than by differences (after Quilez). What the ripples are bent by
// (E48): value noise bent them in straight runs between its lattice's lines,
// which read as a grating.
float GroundLayerGradientNoise(vec2 point, out vec2 gradient)
{
    vec2 cellFloor = floor(point);
    ivec2 cell = ivec2(cellFloor);
    vec2 within = point - cellFloor;
    vec2 blend = within * within * within * (within * (within * 6.0 - 15.0) + 10.0);
    vec2 blendSlope = 30.0 * within * within * (within * (within - 2.0) + 1.0);
    vec2 corner = GroundLayerLatticeGradient(cell);
    vec2 plusX = GroundLayerLatticeGradient(cell + ivec2(1, 0));
    vec2 plusY = GroundLayerLatticeGradient(cell + ivec2(0, 1));
    vec2 plusBoth = GroundLayerLatticeGradient(cell + ivec2(1, 1));
    float atCorner = dot(corner, within);
    float atPlusX = dot(plusX, within - vec2(1.0, 0.0));
    float atPlusY = dot(plusY, within - vec2(0.0, 1.0));
    float atPlusBoth = dot(plusBoth, within - vec2(1.0, 1.0));
    float twist = atCorner - atPlusX - atPlusY + atPlusBoth;
    gradient = corner + blend.x * (plusX - corner) + blend.y * (plusY - corner) +
               blend.x * blend.y * (corner - plusX - plusY + plusBoth) +
               blendSlope * (blend.yx * twist + vec2(atPlusX, atPlusY) - atCorner);
    return atCorner + blend.x * (atPlusX - atCorner) + blend.y * (atPlusY - atCorner) + blend.x * blend.y * twist;
}

// How the ripples' noises are turned off their own axes (E48), so no lattice
// lies along the crests or across them: by 0.6, -1.1, 0.93 and 0.64 radians.
const mat2 kGroundLayerBendTurn = mat2(0.8253, 0.5646, -0.5646, 0.8253);
const mat2 kGroundLayerWobbleTurn = mat2(0.4536, -0.8912, 0.8912, 0.4536);
const mat2 kGroundLayerCrestTurn = mat2(0.6, 0.8, -0.8, 0.6);
const mat2 kGroundLayerPatchTurn = mat2(0.8, 0.6, -0.6, 0.8);

// One octave of a field's warp (E48): gradient noise over the ripples' units,
// a lattice cell `cells` of them across the crests and along them, turned by
// `turn`, times `amount`; its gradient added into `gradient`.
float GroundLayerWarp(vec2 inRipples, float amount, vec2 cells, mat2 turn, vec2 seed, inout vec2 gradient)
{
    vec2 noiseGradient;
    float noise = GroundLayerGradientNoise(turn * (inRipples / cells) + seed, noiseGradient);
    gradient += amount * ((noiseGradient * turn) / cells);
    return amount * noise;
}

// The phase of a field of crests at a point in the ripples' units (E48), a
// crest at each whole number: across the wind a unit apart, warped by a slow
// octave long along the crests, which bends them and draws them closer
// together in some places and farther apart in others, and a quicker one,
// which wobbles them. And its gradient, per ripple unit. Its share along the
// wind stays above 0.16 (measured over 60,000 points; 0.46 at the hundredth
// least), so no crest folds back on itself. `calm` (E75), 0 to 1, takes the
// wobble away and the bend to under half, so the crests are long even lines
// that sweep one way and then the other.
float GroundLayerRipplePhase(vec2 inRipples, vec2 seed, float calm, out vec2 gradient)
{
    gradient = vec2(1.0, 0.0);
    float phase = inRipples.x;
    phase += GroundLayerWarp(inRipples, mix(5.0, 2.2, calm), vec2(16.0, 22.0), kGroundLayerBendTurn, seed, gradient);
    if (calm < 1.0)
    {
        phase += GroundLayerWarp(inRipples, 1.4 * (1.0 - calm), vec2(6.0, 9.0), kGroundLayerWobbleTurn,
                                 seed * 1.7 + vec2(13.0, 7.0), gradient);
    }
    return phase;
}

// A crest's profile at a phase (E48): its height's share, 0 in a trough to 1
// on the crest, and its slope per crest. The windward side rises over two
// thirds of the way and the lee falls over the last third, each a smoothstep,
// so the crest and the trough are round; then half puffed (toward
// 1 - (1 - h)^2), the crest broad and the trough narrow, as wind ripples
// are. `sharpness` 0 is a plain sine instead, its crest in the same place,
// for crests a few pixels apart, where a narrow lee would only shimmer.
// Crisp (E54), each side steepens up to the crest instead (its height the
// way up it to the power of one and a half) and the slope breaks there, the
// trough between two crests round: mixed in by the layer's crispness, the
// break spread over the `perPixel` of a crest a pixel spans, so it is an
// edge and never a stair.
vec2 GroundLayerRippleProfile(float phase, float sharpness, float perPixel)
{
    const float kWindwardShare = 0.68;
    float along = fract(phase);
    float rising = along / kWindwardShare;
    float falling = (1.0 - along) / (1.0 - kWindwardShare);
    float height;
    float slope;
    if (along < kWindwardShare)
    {
        height = rising * rising * (3.0 - 2.0 * rising);
        slope = 6.0 * rising * (1.0 - rising) / kWindwardShare;
    }
    else
    {
        height = falling * falling * (3.0 - 2.0 * falling);
        slope = -6.0 * falling * (1.0 - falling) / (1.0 - kWindwardShare);
    }
    vec2 puffed = vec2(height + 0.5 * height * (1.0 - height), slope * (1.5 - height));
    if (u_groundLayerRippleCrispness > 0.0)
    {
        float windwardRoot = sqrt(rising);
        float leeRoot = sqrt(falling);
        float breakWidth = max(0.75 * perPixel, 0.004);
        float lee = smoothstep(-breakWidth, breakWidth, along - kWindwardShare);
        vec2 crisp = vec2((along < kWindwardShare) ? rising * windwardRoot : falling * leeRoot,
                          mix(1.5 * windwardRoot / kWindwardShare, -1.5 * leeRoot / (1.0 - kWindwardShare), lee));
        puffed = mix(puffed, crisp, u_groundLayerRippleCrispness);
    }
    float angle = 6.2831853 * (along - kWindwardShare + 0.25);
    vec2 sine = vec2(0.5 + 0.5 * sin(angle), 3.14159265 * cos(angle));
    return mix(sine, puffed, sharpness);
}

// How much of the ripples' relief is drawn as the light sinks (E74), x their
// slopes' share and y their troughs' share of the fill light they lose: all
// of both with the light over about 12 degrees, and down with its height
// over its length along the ground to 0.35 and 0.5 at the horizon. A slope
// turns a face by the same angle whatever the hour, but a light that low
// lies along the ground, so every lee face lost all of it, and with it gone
// the fill light is all there is, of which a trough loses most: a dusk's
// ripples were black bars, the sand between them gone.
vec2 GroundLayerRippleLowShare()
{
    float high = clamp(4.7 * u_sunDirection.y / max(length(u_sunDirection.xz), 0.05), 0.0, 1.0);
    return vec2(mix(0.35, 1.0, high), mix(0.5, 1.0, high));
}

// One field of crests at a point (E48), `spacing` ripple units apart, warped
// as a field a unit apart is but over as much more ground, so it bends as
// broadly as it is wide: its height's share and its slope (x and z, per
// metre of the ground), each times how far it is shown, which is the last.
// None where a crest is under three and a half pixels from the next, fading
// from seven (E73; two and four before, where it would only shimmer: but
// crests that wind, fork and break off, two to four pixels apart, are a
// stipple of short marks and whorls, which a low light drew all over a far
// face), and a plain sine from four pixels down: its spacing as the warp
// draws it here, across the pixel's span of the ground.
vec4 GroundLayerRippleField(vec2 inRipples, float spacing, vec2 seed, float metres, float calm,
                            vec2 metresPerPixelX, vec2 metresPerPixelY, vec2 wind)
{
    vec2 across = vec2(-wind.y, wind.x);
    vec2 gradient;
    float phase = GroundLayerRipplePhase(inRipples / spacing, seed, calm, gradient);
    vec2 perMetre = (gradient.x * wind + gradient.y * across) / (spacing * metres);
    float perPixel = abs(dot(perMetre, metresPerPixelX)) + abs(dot(perMetre, metresPerPixelY));
    // By the field's own spacing too, the warp aside (E74): where the warp
    // draws a few crests farther apart than the rest, those alone were shown
    // past where the field had gone, short marks scattered on a far face.
    vec2 plainPerMetre = wind / (spacing * metres);
    float plainPerPixel = abs(dot(plainPerMetre, metresPerPixelX)) + abs(dot(plainPerMetre, metresPerPixelY));
    float shown = clamp(1.0 - (max(perPixel, plainPerPixel) - 1.0 / 7.0) * 7.0, 0.0, 1.0);
    if (shown <= 0.0)
    {
        return vec4(0.0);
    }
    vec2 profile = GroundLayerRippleProfile(phase, 1.0 - smoothstep(0.08, 0.25, perPixel), perPixel);
    return vec4(shown * profile.x, shown * profile.y * perMetre, shown);
}

// One set of the layer's wind ripples at a point on the ground (E16, drawn
// anew by E48): crests `metres` apart across the wind, wandering on their
// warp; a second field of crests 1.4 times as far apart takes over in
// patches, so the crests fork and merge where the two meet; and each crest is
// stronger in some stretches than in others, so it breaks off and starts
// again. `strength` (0 to 1) is how strongly they lie here. Answers the slope
// of the ground they make (x and z, metres down a metre), their height's
// share (0 in a trough to 1 on a crest) and how strongly they are drawn, the
// last two times that strength. `seed` moves the noises, so another set
// wanders its own way. And `tone` (E62): how much of the set, times that
// strength, is too fine to draw here, which is drawn as its tone instead
// (GroundLayerRippleTone). A `calm` set (E75), 0 to 1, has no forked field
// and no crest that breaks off, on a calm warp: ripples a hand's width apart
// are sand because they wind, fork and break, but ribs metres apart that do
// are a tangle of creases over a whole dune. `wind` is the way across the
// crests, the layer's own or a cell's (E92).
vec4 GroundLayerRipplesOf(vec2 ground, float heightMetres, float metres, vec2 seed, float strength, float calm,
                          vec2 metresPerPixelX, vec2 metresPerPixelY, vec2 wind, out float tone)
{
    tone = 0.0;
    if (heightMetres <= 0.0 || strength <= 0.0)
    {
        return vec4(0.0);
    }
    // Where even the forked field's crests would be under two pixels from
    // the next where its warp draws them farthest apart (1.4 times the set's
    // spacing, and that up to 6 times over, the least share along the wind
    // its phase takes: 8.5 in all), none is drawn, and none is worked out:
    // all of it is tone.
    float crestsPerPixel = (abs(dot(wind, metresPerPixelX)) + abs(dot(wind, metresPerPixelY))) / metres;
    if (crestsPerPixel >= 4.2)
    {
        tone = strength;
        return vec4(0.0);
    }
    vec2 inRipples = vec2(dot(ground, wind), dot(ground, vec2(-wind.y, wind.x))) / metres;
    vec2 unused;
    float forkShare = (calm < 1.0)
                          ? (1.0 - calm) * smoothstep(-0.2, 0.2,
                                                      GroundLayerGradientNoise(inRipples / vec2(8.0, 14.0) + seed +
                                                                                   vec2(3.1, 9.4),
                                                                               unused))
                          : 0.0;
    vec4 field = vec4(0.0);
    if (forkShare < 1.0)
    {
        field = GroundLayerRippleField(inRipples, 1.0, seed, metres, calm, metresPerPixelX, metresPerPixelY, wind);
    }
    if (forkShare > 0.0)
    {
        vec4 forked = GroundLayerRippleField(inRipples, 1.4, seed + vec2(31.0, 57.0), metres, calm, metresPerPixelX,
                                             metresPerPixelY, wind);
        field = mix(field, forked, forkShare);
    }
    // What the fields do not show of themselves where their crests close up
    // is their tone (E62), so the two hand over to each other.
    tone = strength * (1.0 - field.w);
    float crest = smoothstep(-0.35, 0.25,
                             GroundLayerGradientNoise(kGroundLayerCrestTurn * (inRipples / vec2(2.5, 6.0)) + seed +
                                                          vec2(7.7, 2.2),
                                                      unused));
    float drawn = strength * mix(1.0, crest, 0.8 * (1.0 - calm));
    return vec4(drawn * heightMetres * GroundLayerRippleLowShare().x * field.yz, drawn * field.x, drawn * field.w);
}

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// Where the ripples lie dense, sparse or hardly at all (E48): two octaves of
// gradient noise over the ground, about u_groundLayerRipplePatchMetres
// across, 0 to 1 and about a half on the whole.
float GroundLayerRipplePatches(vec2 ground)
{
    vec2 unused;
    vec2 inPatches = ground / u_groundLayerRipplePatchMetres;
    float noise = GroundLayerGradientNoise(inPatches + vec2(19.0, 5.0), unused) +
                  0.5 * GroundLayerGradientNoise(kGroundLayerPatchTurn * inPatches * 2.13 + vec2(5.3, 1.7), unused);
    return clamp(0.5 + noise / 1.05, 0.0, 1.0);
}

// The cell of the small ripples a point lies in (E92): the ground cut into
// cells about u_groundLayerRippleCellMetres across round points scattered one
// to a square (Voronoi's), each cell's ripples their own: turned off the wind
// by up to u_groundLayerRippleCellTurn either way, their spacing up to
// u_groundLayerRippleCellSpread of it closer or farther, on a seed of their
// own. Answers the nearest cell's way across its crests (xy), its spacing's
// share (z) and its seed's (w), the next nearest's the same, and how much of
// the nearer is drawn: all of it past half the seam from the line between
// the two, a half on the line, so across a seam the two fields cross and
// their crests meet and break off, as sand in patches does.
float GroundLayerRippleCells(vec2 ground, out vec4 nearCell, out vec4 nextCell)
{
    vec2 inCells = ground / u_groundLayerRippleCellMetres;
    ivec2 base = ivec2(floor(inCells));
    float nearest = 1.0e9;
    float next = 1.0e9;
    ivec2 nearestCell = base;
    ivec2 nextCellAt = base;
    vec2 nearestPoint = vec2(0.0);
    vec2 nextPoint = vec2(0.0);
    for (int row = -1; row <= 1; row++)
    {
        for (int column = -1; column <= 1; column++)
        {
            ivec2 cell = base + ivec2(column, row);
            vec2 point = vec2(cell) + 0.1 + 0.8 * vec2(GroundLayerHash(cell), GroundLayerHash(cell + ivec2(7919, 104729)));
            vec2 toPoint = point - inCells;
            float distance = dot(toPoint, toPoint);
            if (distance < nearest)
            {
                next = nearest;
                nextCellAt = nearestCell;
                nextPoint = nearestPoint;
                nearest = distance;
                nearestCell = cell;
                nearestPoint = point;
            }
            else if (distance < next)
            {
                next = distance;
                nextCellAt = cell;
                nextPoint = point;
            }
        }
    }
    ivec2 cells[2] = ivec2[2](nearestCell, nextCellAt);
    vec4 found[2];
    for (int index = 0; index < 2; index++)
    {
        float turn = u_groundLayerRippleCellTurn * (2.0 * GroundLayerHash(cells[index] + ivec2(3571, 7)) - 1.0);
        vec2 wind = u_groundLayerRippleWind;
        vec2 turned = vec2(wind.x * cos(turn) - wind.y * sin(turn), wind.x * sin(turn) + wind.y * cos(turn));
        float spacing = 1.0 + u_groundLayerRippleCellSpread * (2.0 * GroundLayerHash(cells[index] + ivec2(11, 6151)) - 1.0);
        found[index] = vec4(turned, spacing, GroundLayerHash(cells[index] + ivec2(97, 89)));
    }
    nearCell = found[0];
    nextCell = found[1];
    // How far the point is from the line between the two cells, in metres,
    // toward the nearer.
    vec2 between = nextPoint - nearestPoint;
    float inside = dot(0.5 * (nearestPoint + nextPoint) - inCells, between) / max(length(between), 1.0e-4) *
                   u_groundLayerRippleCellMetres;
    return 0.5 + 0.5 * smoothstep(0.0, 0.5 * u_groundLayerRippleCellSeamMetres, inside);
}

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// The scarps' field (E93): three octaves of gradient noise, each turned
// off the last, about -1 to 1.
float GroundLayerScarpOctaves(vec2 point)
{
    vec2 unused;
    return GroundLayerGradientNoise(point, unused) +
           0.5 * GroundLayerGradientNoise(kGroundLayerBendTurn * point * 2.03 + vec2(5.2, 1.3), unused) +
           0.25 * GroundLayerGradientNoise(kGroundLayerWobbleTurn * point * 4.11 + vec2(2.9, 8.1), unused);
}

// The field the scarps and their ripples lie along (E93), in its own units:
// the octaves read at a point pushed by two more readings of them, so its
// contours wind, curl into loops and close round its tops, as a real
// desert's wind-cut sand does.
float GroundLayerScarpField(vec2 ground)
{
    // Stretched across the wind (u_groundLayerScarpStretch), so its contours
    // lie long and curving across it, as wind-cut sand's do, and few close
    // in rings.
    vec2 wind = u_groundLayerRippleWind;
    vec2 point = vec2(dot(ground, wind), dot(ground, vec2(-wind.y, wind.x)) / u_groundLayerScarpStretch) /
                 u_groundLayerScarpMetres;
    vec2 push = vec2(GroundLayerScarpOctaves(point + vec2(1.7, 9.2)), GroundLayerScarpOctaves(point + vec2(8.3, 2.8)));
    return GroundLayerScarpOctaves(point + u_groundLayerScarpWarp * push);
}

// A terrace at `along` (0 to 1 up one): a slow rise over `sharpness` of it
// and a sharp drop over the rest, a scarp; its height's share and its slope
// per terrace.
vec2 GroundLayerTerrace(float along, float sharpness)
{
    float rising = clamp(along / sharpness, 0.0, 1.0);
    float falling = clamp((along - sharpness) / (1.0 - sharpness), 0.0, 1.0);
    float rise = rising * rising * (3.0 - 2.0 * rising);
    float drop = falling * falling * (3.0 - 2.0 * falling);
    float riseSlope = 6.0 * rising * (1.0 - rising) / sharpness;
    float dropSlope = 6.0 * falling * (1.0 - falling) / (1.0 - sharpness);
    return vec2(rise * (1.0 - drop), riseSlope * (1.0 - drop) - rise * dropSlope);
}

// The scarps at a point of the ground (E93): what slope they give it (x and
// z, metres down a metre), and how much of the small ripples the cluster
// there takes the place of (0 to 1). One field `F` (GroundLayerScarpField):
// where it crosses a level of u_groundLayerScarpLevels a unit the ground
// steps down sharply, u_groundLayerScarpHeight metres, after a slow rise,
// so the steps run along its contours, winding and closing in loops; a
// second field drops them in patches (u_groundLayerScarpSparseness of the
// ground), so they are few and broken. And in clusters (a third field,
// u_groundLayerScarpRipplePatch of the ground) ripples along the same
// contours, u_groundLayerScarpRippleLevels a unit, so they lie beside the
// scarps as a real desert's do. The field's slope is read across a pixel
// (never under 5 mm), and each part is drawn only where its steps are four
// pixels apart and more, its drop never narrower than a pixel and a half,
// and none past u_groundLayerScarpReach.
vec3 GroundLayerScarps(vec2 ground, vec2 metresPerPixelX, vec2 metresPerPixelY)
{
    float distance = length(ground - u_cameraPosition.xz);
    float reach = 1.0 - smoothstep(0.7 * u_groundLayerScarpReach, u_groundLayerScarpReach, distance);
    if (reach <= 0.0)
    {
        return vec3(0.0);
    }
    float metresPerPixel = max(length(metresPerPixelX), length(metresPerPixelY));
    float step = max(0.005, metresPerPixel);
    float here = GroundLayerScarpField(ground);
    vec2 slope = vec2(GroundLayerScarpField(ground + vec2(step, 0.0)) - here,
                      GroundLayerScarpField(ground + vec2(0.0, step)) - here) / step;
    float steepness = max(length(slope), 1.0e-4);
    float sparse = 0.5 + 0.7 * GroundLayerScarpOctaves(ground / (1.7 * u_groundLayerScarpMetres) + vec2(4.1, 7.7));
    float scarpShown = reach * smoothstep(u_groundLayerScarpSparseness - 0.15, u_groundLayerScarpSparseness + 0.15, sparse);
    vec2 result = vec2(0.0);
    if (scarpShown > 0.0 && u_groundLayerScarpHeight > 0.0)
    {
        // How many pixels one terrace spans here, and its drop.
        float terracePixels = 1.0 / (u_groundLayerScarpLevels * steepness * metresPerPixel);
        float shown = scarpShown * clamp((terracePixels - 3.0) / 3.0, 0.0, 1.0);
        if (shown > 0.0)
        {
            float sharpness = min(u_groundLayerScarpSharpness, 1.0 - 1.5 / terracePixels);
            vec2 terrace = GroundLayerTerrace(fract(here * u_groundLayerScarpLevels), max(sharpness, 0.5));
            result += shown * u_groundLayerScarpHeight * terrace.y * u_groundLayerScarpLevels * slope;
        }
    }
    float cluster = 0.5 + 0.7 * GroundLayerScarpOctaves(ground / (0.6 * u_groundLayerScarpMetres) + vec2(2.2, 5.5));
    // None where the field is nearly level, round its tops and hollows,
    // where its contours close in rings and the ripples would be a
    // fingerprint.
    float clustered = reach * smoothstep(1.0 - u_groundLayerScarpRipplePatch - 0.08,
                                         1.0 - u_groundLayerScarpRipplePatch + 0.08, cluster) *
                      smoothstep(0.35, 0.8, steepness * u_groundLayerScarpMetres);
    if (clustered > 0.0 && u_groundLayerScarpRippleHeight > 0.0)
    {
        float ripplePixels = 1.0 / (u_groundLayerScarpRippleLevels * steepness * metresPerPixel);
        float shown = clustered * clamp((ripplePixels - 3.5) / 3.5, 0.0, 1.0);
        if (shown > 0.0)
        {
            vec2 profile = GroundLayerRippleProfile(here * u_groundLayerScarpRippleLevels,
                                                    smoothstep(4.0, 12.0, ripplePixels),
                                                    1.0 / ripplePixels);
            result += shown * u_groundLayerScarpRippleHeight * profile.y * u_groundLayerScarpRippleLevels * slope;
        }
    }
    // As the ripples' slope (GroundLayerRippleField): the ground's rise a
    // metre along x and z, a terrace rising along the field's own.
    return vec3(result, clustered);
}

// Both sets of ripples at a point (E16, E36's larger one, E48): the slope of
// the ground they make, x and z, and what their troughs do to the fill
// light, a multiplier of 1 on a crest and less down a trough, never more,
// so a crest is never paler than level sand. With variety the patches share the
// ground out (their value's tenths and fifths measured, 0.5 on the whole and
// 0.23 either way): the small set whole above 0.6, about two places in five;
// the large set whole from 0.3 to 0.5, about three in ten, the two together
// between; and calm sand below 0.15, about one in fourteen, fading in from
// 0.3. And `crest`: the height's share of the ripples drawn there, both
// sets' by how strongly each is drawn (0.5 where none is), and how strongly
// they are drawn, at most 1, which the wet's drying follows (E45). And
// `tone` (E62): each set's share drawn as its tone, the small set's first.
// `metresAway` is the point's distance from the camera, which calms the
// large set from afar (E110).
vec3 GroundLayerRipples(vec2 ground, float metresAway, vec2 metresPerPixelX, vec2 metresPerPixelY, out vec2 crest,
                        out vec2 tone, out vec2 largeSlope, out float smallSunk)
{
    float smallStrength = 1.0;
    float largeStrength = 1.0;
    // The scarps and their clusters of ripples (E93), and how much of the
    // small set is left beside them.
    vec3 scarps = vec3(0.0);
    if (u_groundLayerScarpMetres > 0.0)
    {
        scarps = GroundLayerScarps(ground, metresPerPixelX, metresPerPixelY);
        smallStrength = u_groundLayerScarpRippleKeep * (1.0 - scarps.z);
    }
    if (u_groundLayerRippleVariety > 0.0)
    {
        float patches = GroundLayerRipplePatches(ground);
        smallStrength *= mix(1.0, smoothstep(0.45, 0.6, patches), u_groundLayerRippleVariety);
        largeStrength = mix(1.0, smoothstep(0.15, 0.3, patches) * (1.0 - smoothstep(0.5, 0.65, patches)),
                            u_groundLayerRippleVariety);
    }
    vec4 small;
    if (u_groundLayerRippleCellMetres > 0.0 && u_groundLayerRippleHeight > 0.0 && smallStrength > 0.0)
    {
        // In cells (E92), each its own way, two crossing over a seam.
        vec4 nearCell;
        vec4 nextCell;
        float nearShare = GroundLayerRippleCells(ground, nearCell, nextCell);
        small = GroundLayerRipplesOf(ground, u_groundLayerRippleHeight, u_groundLayerRippleMetres * nearCell.z,
                                     vec2(61.0, 23.0) * nearCell.w, smallStrength, 0.0, metresPerPixelX,
                                     metresPerPixelY, nearCell.xy, tone.x);
        if (nearShare < 0.999)
        {
            float nextTone;
            vec4 nextSmall = GroundLayerRipplesOf(ground, u_groundLayerRippleHeight,
                                                  u_groundLayerRippleMetres * nextCell.z, vec2(61.0, 23.0) * nextCell.w,
                                                  smallStrength, 0.0, metresPerPixelX, metresPerPixelY, nextCell.xy,
                                                  nextTone);
            small = mix(nextSmall, small, nearShare);
            tone.x = mix(nextTone, tone.x, nearShare);
        }
    }
    else
    {
        small = GroundLayerRipplesOf(ground, u_groundLayerRippleHeight, u_groundLayerRippleMetres, vec2(0.0),
                                     smallStrength, 0.0, metresPerPixelX, metresPerPixelY, u_groundLayerRippleWind,
                                     tone.x);
    }
    // The large set lies where the small one is too fine to draw (E75), as
    // far as it is: one pattern at a place, the ripples near and the ribs
    // past them. Both at once were whorls over bands, and a rib's lee a few
    // metres off was a dark band across ground the player stands on, which
    // is level.
    if (u_groundLayerRippleHeight > 0.0 && smallStrength > 0.0)
    {
        largeStrength *= clamp(tone.x / smallStrength, 0.0, 1.0);
    }
    // From afar (E110) all of it but the layer's far share is its tone, as
    // if too fine to draw: seen from above, a set drawn whole as far as its
    // crests are pixels apart was a field of even stripes to the horizon.
    float largeDrawn = 1.0;
    if (u_groundLayerLargeRippleFar > 0.0)
    {
        largeDrawn = mix(1.0, u_groundLayerLargeRippleFarShare,
                         smoothstep(u_groundLayerLargeRippleFar, 2.0 * u_groundLayerLargeRippleFar, metresAway));
    }
    // Calm (E75) unless the layer says otherwise (E106): a set a few hand's
    // widths apart winds, forks and breaks off as the small one does.
    vec4 large = GroundLayerRipplesOf(ground, u_groundLayerLargeRippleHeight, u_groundLayerLargeRippleMetres,
                                      vec2(41.0, 7.0), largeStrength * largeDrawn, u_groundLayerLargeRippleCalm,
                                      metresPerPixelX, metresPerPixelY, u_groundLayerRippleWind, tone.y);
    tone.y += largeStrength * (1.0 - largeDrawn);
    // How far down each set's trough a point is where it is drawn, 0 on a
    // crest to 1 in a trough.
    // The large set's slope alone (E74): the layer's shade is read off it.
    largeSlope = large.xy;
    // And what the small set's troughs alone lose of the fill light (E77).
    smallSunk = u_groundLayerRippleRelief * GroundLayerRippleLowShare().y * (small.w - small.z);
    float sunk = (small.w - small.z) + (large.w - large.z);
    float drawn = small.w + large.w;
    crest = vec2((drawn > 0.0) ? (small.z + large.z) / drawn : 0.5, min(drawn, 1.0));
    // A set too fine to draw is drawn as its tone at the set's strength on
    // the whole, not the patch's here (E74): the patches, some ten metres
    // across, were soft blots of a darker sand on a far face, where no
    // ripple is left to say what they are. Half the ground has the small
    // set and three tenths the large, by the patches' measured shares.
    if (u_groundLayerRippleVariety > 0.0)
    {
        float smallHidden = tone.x / max(smallStrength, 0.0001);
        float largeHidden = tone.y / max(largeStrength, 0.0001);
        tone.x = smallHidden * mix(smallStrength, mix(1.0, 0.5, u_groundLayerRippleVariety), smallHidden);
        tone.y = largeHidden * mix(largeStrength, mix(1.0, 0.3, u_groundLayerRippleVariety), largeHidden);
    }
    return vec3(small.xy + large.xy + scarps.xy,
                max(1.0 - u_groundLayerRippleRelief * GroundLayerRippleLowShare().y * sunk, 0.0));
}

// One set's ripples as their tone (E62), for where they are too fine to
// draw: what they do to the light on the whole over a crest and a trough,
// worked out at twelve places along a crest of the plain field, its crests
// across the wind, on the ground's own shape. Their slope there is shown at
// 0.57 of a drawn crest's: a crest is drawn at 0.66 of the set's strength
// on the whole where it breaks off and starts again (GroundLayerRipplesOf),
// and half the set is the forked field, its crests 1.4 times as far apart.
// Answers what the sun's share gains (less than nothing where the set's lee
// faces turn from the sun, as its faces turned to the sun count only the
// highlight's share), each place's share held from 0 to 1 about the
// ground's own, `sunShare`, as a drawn crest's pixel is, so that under a low
// sun a lee face loses no more than all of it; and the fill light's share
// its troughs lose; each per the set's whole strength.
vec2 GroundLayerRippleToneOf(vec3 shapeNormal, float sunShare, float heightMetres, float metres)
{
    const float kToneDrawn = 0.66;
    const float kToneSlope = 0.57;
    vec2 lowShare = GroundLayerRippleLowShare();
    vec2 slopePerCrest = (kToneSlope * lowShare.x * heightMetres / metres) * u_groundLayerRippleWind;
    float shapeTurn = dot(shapeNormal, u_sunDirection);
    float sunGain = 0.0;
    float sunk = 0.0;
    for (int place = 0; place < 12; place++)
    {
        vec2 profile = GroundLayerRippleProfile((float(place) + 0.5) / 12.0, 1.0, 0.0);
        vec2 slope = profile.y * slopePerCrest;
        float turn = dot(normalize(shapeNormal - vec3(slope.x, 0.0, slope.y)), u_sunDirection) - shapeTurn;
        float gain = turn - (1.0 - u_groundLayerRippleHighlight) * max(turn, 0.0);
        sunGain += clamp(sunShare + gain, 0.0, 1.0) - sunShare;
        sunk += 1.0 - profile.x;
    }
    return vec2(sunGain / 12.0, u_groundLayerRippleRelief * lowShare.y * kToneDrawn * sunk / 12.0);
}

// Both sets' tone (E62), each as far as `tone` says it is drawn so: what the
// sun's share (`sunShare` the ground's own) gains and what the fill light is
// multiplied by.
vec2 GroundLayerRippleTone(vec3 shapeNormal, float sunShare, vec2 tone)
{
    vec2 sunAndFill = vec2(0.0);
    if (tone.x > 0.0 && u_groundLayerRippleHeight > 0.0)
    {
        sunAndFill += tone.x * GroundLayerRippleToneOf(shapeNormal, sunShare, u_groundLayerRippleHeight,
                                                       u_groundLayerRippleMetres);
    }
    if (tone.y > 0.0 && u_groundLayerLargeRippleHeight > 0.0)
    {
        sunAndFill += tone.y * GroundLayerRippleToneOf(shapeNormal, sunShare, u_groundLayerLargeRippleHeight,
                                                       u_groundLayerLargeRippleMetres);
    }
    return vec2(sunAndFill.x, max(1.0 - sunAndFill.y, 0.0));
}

)GLSL"
    // A third literal: the second was near MSVC's 16 KB.
    R"GLSL(// How much higher a point of a heightfield stands than the ground round it
// (E83), in metres, under 0 lower: its samples' height there against their
// mean on two rings, six points half of u_groundLayerReliefMetres out and ten
// all of it, the second turned from the first, so a ridge the rings cross
// moves the mean a sixteenth at a time as the point moves and no ring is
// drawn. The samples alone, a metre apart, so a hand's cut in the sand
// does not move it; the rings are fixed to the ground, so it does not
// shimmer as the camera moves.
float GroundLayerReliefAt(vec2 ground)
{
    float sum = 0.0;
    for (int index = 0; index < 6; index++)
    {
        float angle = 1.0471976 * float(index);
        sum += HeightfieldSampleValue(ground + 0.5 * u_groundLayerReliefMetres * vec2(cos(angle), sin(angle)));
    }
    for (int index = 0; index < 10; index++)
    {
        float angle = 0.62831853 * (float(index) + 0.5);
        sum += HeightfieldSampleValue(ground + u_groundLayerReliefMetres * vec2(cos(angle), sin(angle)));
    }
    return (HeightfieldSampleValue(ground) - sum / 16.0) * u_heightfieldRange;
}

// The layer's colour at a point (E36): its own, taken toward the patches'
// colour in soft patches, darker or lighter in streaks along the wind (faded
// out where a streak is under two pixels across), and toward the floor's
// colour where the ground is low. Each none at an amount of 0.
vec3 GroundLayerColorAt(vec3 position)
{
    vec3 color = u_groundLayerColor;
    if (u_groundLayerPatchAmount > 0.0)
    {
        vec2 inPatches = position.xz / u_groundLayerPatchMetres;
        float patches = 0.65 * GroundLayerNoise(inPatches + vec2(5.0, 11.0)) +
                        0.35 * GroundLayerNoise(inPatches * 2.7 + vec2(23.0, 2.0));
        color = mix(color, u_groundLayerPatchColor, u_groundLayerPatchAmount * smoothstep(0.35, 0.75, patches));
    }
    if (u_groundLayerStreakAmount > 0.0)
    {
        vec2 wind = u_groundLayerRippleWind;
        vec2 across = vec2(-wind.y, wind.x);
        vec2 inStreaks = vec2(dot(position.xz, wind) / (10.0 * u_groundLayerStreakMetres),
                              dot(position.xz, across) / u_groundLayerStreakMetres);
        float shown = 1.0 - smoothstep(0.25, 0.5, fwidth(inStreaks.y));
        float streak = GroundLayerNoise(inStreaks + vec2(3.0, 31.0)) - 0.5;
        color = color * (1.0 + 2.0 * u_groundLayerStreakAmount * shown * streak);
    }
    // A painter's strokes along the wind (E61e): two sizes, as long as asked
    // against their width, bent along their length, their edges as crisp as asked,
    // each size gone where a stroke is under two pixels across.
    if (u_groundLayerBrushAmount > 0.0)
    {
        vec2 wind = u_groundLayerRippleWind;
        vec2 across = vec2(-wind.y, wind.x);
        // Across them, the ground's height counted too: on a slope they
        // follow its contours, on the flats the wind.
        vec2 inWind = vec2(dot(position.xz, wind), dot(position.xz, across) + u_groundLayerBrushContour * position.y) /
                      u_groundLayerBrushMetres;
        float soft = mix(0.5, 0.04, u_groundLayerBrushCrispness);
        float strokes = 0.0;
        float weight = 0.6;
        for (int size = 0; size < 2; size++)
        {
            vec2 place = vec2(inWind.x / u_groundLayerBrushLength, inWind.y);
            place.y += 1.5 * (GroundLayerNoise(vec2(place.x * 0.35, inWind.y * 0.08) + vec2(41.0, 7.0)) - 0.5);
            float shown = 1.0 - smoothstep(0.25, 0.5, fwidth(place.y));
            float value = GroundLayerNoise(place + vec2(13.0 + 7.0 * float(size), 29.0));
            strokes += weight * shown * (2.0 * smoothstep(0.5 - soft, 0.5 + soft, value) - 1.0);
            inWind /= 2.3;
            weight = 0.4;
        }
        color = color * (1.0 + u_groundLayerBrushAmount * strokes);
    }
    if (u_groundLayerFloorAmount > 0.0)
    {
        float low = 1.0 - smoothstep(0.8 * u_groundLayerFloorMetres, u_groundLayerFloorMetres, position.y);
        color = mix(color, u_groundLayerFloorColor, u_groundLayerFloorAmount * low);
    }
    // By its height over the ground round it (E83): a crest paler, a foot
    // deeper, level ground its own however high it lies.
    if ((u_groundLayerCrestAmount > 0.0 || u_groundLayerFootAmount > 0.0) && u_heightfield == 1)
    {
        float over = GroundLayerReliefAt(position.xz);
        color = mix(color, u_groundLayerCrestColor,
                    u_groundLayerCrestAmount * smoothstep(0.0, u_groundLayerCrestMetres, over));
        color = mix(color, u_groundLayerFootColor,
                    u_groundLayerFootAmount * smoothstep(0.0, u_groundLayerFootMetres, -over));
    }
    return color;
}

// What a roughness's slopes are multiplied by as the sun sinks (E54): a slope
// turns a face by the same angle whatever the hour, but a low sun's light on
// level ground is little and its share along the ground nearly all of it, so
// the same grain that takes a fifth off a noon's light would take all of an
// evening's, and the sand would be black specks. Their share of the light
// they stand in is kept instead: 1 with the sun over about 52 degrees, and
// down with its height over its length along the ground to 0.15.
float GroundLayerLowSunShare()
{
    return clamp(1.3 * u_sunDirection.y / max(length(u_sunDirection.xz), 0.05), 0.15, 1.0);
}

// The slope of a mark's lumps at a point (E54), x and z, metres down a
// metre: loose sand lies in lumps about u_groundLayerMarkReliefMetres across
// with finer ones on them, two octaves of gradient noise whose slopes are
// their gradients. Each octave fades out where its lumps are under two
// pixels across, where they would only shimmer.
vec2 GroundLayerLumps(vec2 ground, float metresPerPixel)
{
    float lumpsPerPixel = metresPerPixel / u_groundLayerMarkReliefMetres;
    float shown = 1.0 - smoothstep(0.25, 0.5, lumpsPerPixel);
    if (u_groundLayerMarkRelief <= 0.0 || shown <= 0.0)
    {
        return vec2(0.0);
    }
    vec2 coarse;
    vec2 fine;
    GroundLayerGradientNoise(ground / u_groundLayerMarkReliefMetres + vec2(11.0, 4.0), coarse);
    GroundLayerGradientNoise(kGroundLayerPatchTurn * (ground / (0.37 * u_groundLayerMarkReliefMetres)) + vec2(2.0, 17.0),
                             fine);
    float fineShown = 1.0 - smoothstep(0.25, 0.5, lumpsPerPixel / 0.37);
    return u_groundLayerMarkRelief * GroundLayerLowSunShare() *
           (shown * coarse + 0.6 * fineShown * (fine * kGroundLayerPatchTurn));
}

// The slope of the layer's grain at a point (E54), x and z, metres down a
// metre: sand is rough at the size of a pixel wherever it is seen from, and
// it is that roughness, lit, that says it is loose grains and not a paste.
// Gradient noise on the speckle's lattices (GroundLayerSpeckle: the power of
// two of a millimetre nearest under the pixels asked for, mixed with the
// next), its gradient the slope, u_groundLayerGrainRelief at the steepest or
// so, faded out toward the speckle's reach. And, the last, how far down a
// hollow between grains the point is, 0 to 1 times that relief: what the
// fill light loses there, so the grain shows in a shadow too, where no sun
// lights its slopes.
vec3 GroundLayerGrainSlope(vec2 ground, float metresPerPixel, float distance)
{
    float reach = 1.0;
    if (u_groundLayerSpeckleReach > 0.0)
    {
        reach = 1.0 - smoothstep(0.5 * u_groundLayerSpeckleReach, u_groundLayerSpeckleReach, distance);
    }
    if (u_groundLayerGrainRelief <= 0.0 || reach <= 0.0)
    {
        return vec3(0.0);
    }
    float level = log2(max(metresPerPixel * u_groundLayerSpecklePixels, 0.00025) * 1024.0);
    float whole = floor(level);
    float cell = exp2(whole) / 1024.0;
    vec2 near;
    vec2 far;
    float nearHeight = GroundLayerGradientNoise(ground / cell + vec2(7.0, 13.0) * whole, near);
    float farHeight = GroundLayerGradientNoise(kGroundLayerPatchTurn * (ground / (2.0 * cell)) +
                                                   vec2(7.0, 13.0) * (whole + 1.0),
                                               far);
    float between = level - whole;
    float hollow = clamp(-2.0 * mix(nearHeight, farHeight, between), 0.0, 1.0);
    return u_groundLayerGrainRelief * reach *
           vec3(GroundLayerLowSunShare() * mix(near, far * kGroundLayerPatchTurn, between), hollow);
}
)GLSL"
    R"GLSL(
// Contour lines on the ground (E66b): what the layer's colour is multiplied
// by at a point, 1 off a line. A line every u_groundLayerContourMetres of
// height, each height moved by a slow noise so the lines are drawn by hand,
// as wide in pixels at any distance (how far a pixel is from a line is read
// off how fast the height changes across a pixel); none on ground flatter
// than about 2 degrees (its own face, from the position's derivatives), where
// a line would spread over it, faded where they crowd under 8 pixels apart
// and gone at 4, and faded out toward the reach.
float GroundLayerContours(vec3 position)
{
    if (u_groundLayerContourAmount <= 0.0)
    {
        return 1.0;
    }
    float wobble = u_groundLayerContourWobble * (2.0 * GroundLayerNoise(position.xz / 17.0 + vec2(29.0, 13.0)) - 1.0);
    float level = (position.y + wobble) / u_groundLayerContourMetres + 0.37;
    float levelsPerPixel = max(length(vec2(dFdx(level), dFdy(level))), 1.0e-6);
    float pixelsFromLine = abs(fract(level + 0.5) - 0.5) / levelsPerPixel;
    float covered = clamp(0.5 * u_groundLayerContourPixels + 0.5 - pixelsFromLine, 0.0, 1.0);
    float shown = 1.0 - smoothstep(0.125, 0.25, levelsPerPixel);
    vec3 face = cross(dFdx(position), dFdy(position));
    float rise = length(face.xz) / max(abs(face.y), 1.0e-6);
    shown *= smoothstep(0.025, 0.05, rise);
    float metres = length(position - u_cameraPosition);
    shown *= 1.0 - smoothstep(0.6 * u_groundLayerContourReach, u_groundLayerContourReach, metres);
    return 1.0 - u_groundLayerContourAmount * covered * shown;
}
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(
// Flowing (sands-engine.md E56): the places the layer flows at now, each a
// spot on the ground (x, z, its radius, how far it flows there), the nearest
// the camera first, and how many of them; how its grain runs there: the
// metres it goes down a slope in a period, the share of this period gone and
// what its streaks take off its colour or add to it; and the cosines of the
// slopes it is whole at and shows from.
uniform int u_groundLayerFlowCount;
uniform vec4 u_groundLayerFlowSpots[48];
uniform vec4 u_groundLayerFlow;
uniform vec2 u_groundLayerFlowSlope;

// How far the layer flows at a point of the ground, 0 to 1 (E56): the most
// of the spots that reach it, each whole within two thirds of its radius and
// none at it.
float GroundLayerFlowAt(vec2 ground)
{
    float flowing = 0.0;
    for (int index = 0; index < u_groundLayerFlowCount; ++index)
    {
        vec4 spot = u_groundLayerFlowSpots[index];
        vec2 from = ground - spot.xy;
        float share = 1.0 - smoothstep(0.45, 1.0, dot(from, from) / (spot.z * spot.z));
        flowing = max(flowing, spot.w * share);
    }
    return flowing;
}

// The streaks sand pouring down a face draws (E56), at a point of the grain
// as it has run, on a lattice `cell` metres across: value noise taken at
// four places along the way down, a cell and a third apart, and averaged, so
// what is long lies along the way and what is across it stays as fine as the
// lattice. About -0.25 to 0.25.
float GroundLayerFlowStreaksOf(vec2 at, vec2 way, float cell, float size)
{
    vec2 cells = at / cell + vec2(3.0, 71.0) * size;
    vec2 along = 1.3 * way;
    return 0.25 * (GroundLayerNoise(cells - 1.5 * along) + GroundLayerNoise(cells - 0.5 * along) +
                   GroundLayerNoise(cells + 0.5 * along) + GroundLayerNoise(cells + 1.5 * along)) -
           0.5;
}

// The streaks on the speckle's lattices, a size up (GroundLayerSpeckle: the
// power of two of a millimetre nearest under the pixels asked for, mixed
// with the next), so a streak is a few pixels wide at any distance.
float GroundLayerFlowStreaks(vec2 at, vec2 way, float metresPerPixel)
{
    float level = log2(max(metresPerPixel * u_groundLayerSpecklePixels, 0.00025) * 1024.0);
    float whole = floor(level);
    float cell = exp2(whole + 1.0) / 1024.0;
    return mix(GroundLayerFlowStreaksOf(at, way, cell, whole), GroundLayerFlowStreaksOf(at, way, 2.0 * cell, whole + 1.0),
               level - whole);
}

// The layer's grain at a point of the ground that may flow (E56): its
// roughness's slope and its hollow (GroundLayerGrainSlope), and what its
// colour is multiplied by (GroundLayerSpeckle). Where it does not flow, as
// they lie on the ground. Where it flows, read where the grain was before
// it ran down `way` (a unit vector on the ground, the face's way down) to
// here: twice, a turn that is u_groundLayerFlow's share of the way through
// its period and one half a period ahead of it, mixed so that each is all of
// the picture half way through its own period and none of it as it starts
// again, with the flow's streaks on each. Two turns that are not alike mix
// to less than either is, which is made up for, so the grain is as rough
// between two turns as in one. `flowing` mixes the two, 0 to 1.
vec4 GroundLayerGrainAt(vec2 ground, float metresPerPixel, float distance, vec2 way, float flowing)
{
    vec4 still = vec4(0.0, 0.0, 0.0, 1.0);
    if (flowing < 1.0)
    {
        still = vec4(GroundLayerGrainSlope(ground, metresPerPixel, distance),
                     GroundLayerSpeckle(ground, metresPerPixel, distance));
    }
    if (flowing <= 0.0)
    {
        return still;
    }
    float first = u_groundLayerFlow.y;
    float second = fract(first + 0.5);
    float toSecond = abs(1.0 - 2.0 * first);
    vec2 firstAt = ground - way * (u_groundLayerFlow.x * first);
    vec2 secondAt = ground - way * (u_groundLayerFlow.x * second) + vec2(37.3, 11.7);
    vec4 one = vec4(GroundLayerGrainSlope(firstAt, metresPerPixel, distance),
                    GroundLayerSpeckle(firstAt, metresPerPixel, distance) - 1.0 +
                        u_groundLayerFlow.z * 4.0 * GroundLayerFlowStreaks(firstAt, way, metresPerPixel));
    vec4 other = vec4(GroundLayerGrainSlope(secondAt, metresPerPixel, distance),
                      GroundLayerSpeckle(secondAt, metresPerPixel, distance) - 1.0 +
                          u_groundLayerFlow.z * 4.0 * GroundLayerFlowStreaks(secondAt, way, metresPerPixel));
    float keep = inversesqrt(toSecond * toSecond + (1.0 - toSecond) * (1.0 - toSecond));
    vec4 moving = mix(one, other, toSecond);
    moving.xyw *= keep;
    moving.w += 1.0;
    return mix(still, moving, flowing);
}
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(
// A grain in the world (sands-engine.md E62c): the grains' width in metres
// (0, none), their domes' slope at the steepest, and how far their tones
// differ from the layer's colour.
uniform float u_groundLayerWorldGrainMetres;
uniform float u_groundLayerWorldGrainRelief;
uniform float u_groundLayerWorldGrainVariety;

// The grains' kinds of tone (E62c), as multipliers of the layer's colour,
// none paler: duller and darker, reddish, brown; the rest the layer's own.
// Each grain is a little darker again, up to 8 %. And the mean of a grain's
// tone over many grains (60 % the layer's, 22 % dull, 8 % reddish, 10 %
// brown, each 4 % darker on the whole), which a grain under a pixel is
// drawn as; and the mean share of the ground in a hollow between domes
// six tenths of a cell wide (0.50, by sampling), which a grain under a pixel is
// drawn as too, so the layer is as dark on the whole near as far.
const vec3 kWorldGrainDull = vec3(0.84, 0.84, 0.86);
const vec3 kWorldGrainRed = vec3(0.92, 0.72, 0.64);
const vec3 kWorldGrainBrown = vec3(0.62, 0.52, 0.48);
const vec3 kWorldGrainMeanKind = vec3(0.9204, 0.8944, 0.8884);
const float kWorldGrainMeanHollow = 0.50;

// One size of grain at a point (E62c), `cell` metres a grain: the nearest of
// the grains whose middles lie jittered in the nine cells round it, a dome
// six tenths of a cell wide. Answers its slope there (x and z, its relief's
// share: 1 at its rim) and how far down a hollow the point is (0 on a
// grain's top to 1 between grains), and its tone.
vec3 GroundLayerWorldGrainOf(vec2 ground, float cell, vec2 seed, out vec3 tone)
{
    vec2 inCells = ground / cell + seed;
    vec2 base = floor(inCells);
    vec2 within = inCells - base;
    float nearest = 9.0;
    vec2 fromMiddle = vec2(0.0);
    ivec2 grain = ivec2(base);
    for (int stepZ = -1; stepZ <= 1; ++stepZ)
    {
        for (int stepX = -1; stepX <= 1; ++stepX)
        {
            ivec2 at = ivec2(base) + ivec2(stepX, stepZ);
            vec2 middle = vec2(stepX, stepZ) + 0.15 +
                          0.7 * vec2(GroundLayerHash(at), GroundLayerHash(at + ivec2(57, 113)));
            vec2 offset = within - middle;
            float squared = dot(offset, offset);
            if (squared < nearest)
            {
                nearest = squared;
                fromMiddle = offset;
                grain = at;
            }
        }
    }
    const float kRadius = 0.6;
    float height = max(1.0 - nearest / (kRadius * kRadius), 0.0);
    vec2 slope = (height > 0.0) ? -fromMiddle / kRadius : vec2(0.0);
    float pick = GroundLayerHash(grain + ivec2(911, 397));
    vec3 kind = (pick < 0.10) ? kWorldGrainBrown : (pick < 0.18) ? kWorldGrainRed : (pick < 0.40) ? kWorldGrainDull
                                                                                                    : vec3(1.0);
    tone = kind * (1.0 - 0.08 * GroundLayerHash(grain + ivec2(31, 7)));
    return vec3(slope, 1.0 - height);
}

// Both sizes of grain at a point (E62c), a pixel spanning `metresPerPixel`
// of the ground: the grains and clumps four times as large, a quarter as
// strong and their tones 0.15 as far apart, a soft mottle under them, each
// drawn as its mean as it shrinks from three pixels across to one.
// Answers the slope (x and z, metres down a metre) and what the fill light
// loses there, and the tone the colour is multiplied by.
vec3 GroundLayerWorldGrainsAt(vec2 ground, float metresPerPixel, out vec3 tone)
{
    tone = vec3(1.0);
    if (u_groundLayerWorldGrainMetres <= 0.0)
    {
        return vec3(0.0);
    }
    vec3 meanTone = mix(vec3(1.0), 0.96 * kWorldGrainMeanKind, u_groundLayerWorldGrainVariety);
    vec3 meanClumpTone = mix(vec3(1.0), 0.96 * kWorldGrainMeanKind, 0.15 * u_groundLayerWorldGrainVariety);
    float relief = u_groundLayerWorldGrainRelief * GroundLayerLowSunShare();
    vec2 slope = vec2(0.0);
    float hollow = kWorldGrainMeanHollow * 1.25;
    tone = meanTone * meanClumpTone;
    float sizes[2] = float[2](1.0, 4.0);
    for (int size = 0; size < 2; ++size)
    {
        float cell = sizes[size] * u_groundLayerWorldGrainMetres;
        float shown = smoothstep(1.0, 3.0, cell / max(metresPerPixel, 0.000001));
        if (shown <= 0.0)
        {
            continue;
        }
        float strength = (size == 0) ? 1.0 : 0.25;
        vec3 grainTone;
        vec3 here = GroundLayerWorldGrainOf(ground, cell, vec2(13.1, 7.7) * float(size), grainTone);
        vec3 mean = (size == 0) ? meanTone : meanClumpTone;
        float variety = (size == 0) ? 1.0 : 0.15;
        vec3 drawnTone = mix(vec3(1.0), grainTone, variety * u_groundLayerWorldGrainVariety);
        tone *= mix(vec3(1.0), drawnTone / mean, shown);
        slope += shown * strength * relief * here.xy;
        hollow += shown * strength * (here.z - kWorldGrainMeanHollow);
    }
    return vec3(slope, 0.25 * u_groundLayerWorldGrainRelief * hollow / 1.25);
}

// The grains at a point that may flow (E62c, as GroundLayerGrainAt does
// E54's): where it flows, read where they were before they ran down `way`,
// in two turns half a period apart, so they run down the face with E54's.
vec3 GroundLayerWorldGrainsFlowing(vec2 ground, float metresPerPixel, vec2 way, float flowing, out vec3 tone)
{
    vec3 still = vec3(0.0);
    tone = vec3(1.0);
    if (flowing < 1.0)
    {
        still = GroundLayerWorldGrainsAt(ground, metresPerPixel, tone);
    }
    if (flowing <= 0.0 || u_groundLayerWorldGrainMetres <= 0.0)
    {
        return still;
    }
    float first = u_groundLayerFlow.y;
    float second = fract(first + 0.5);
    float toSecond = abs(1.0 - 2.0 * first);
    vec3 oneTone;
    vec3 otherTone;
    vec3 one = GroundLayerWorldGrainsAt(ground - way * (u_groundLayerFlow.x * first), metresPerPixel, oneTone);
    vec3 other = GroundLayerWorldGrainsAt(ground - way * (u_groundLayerFlow.x * second) + vec2(37.3, 11.7),
                                          metresPerPixel, otherTone);
    vec3 moving = mix(one, other, toSecond);
    vec3 movingTone = mix(oneTone, otherTone, toSecond);
    tone = mix(tone, movingTone, flowing);
    return mix(still, moving, flowing);
}

// Stones on the layer (sands-engine.md E64a): the squares' side in metres (0,
// none), the largest speck's width, and the share of the ground with none.
uniform float u_groundLayerStoneSpacing;
uniform float u_groundLayerStoneMetres;
uniform float u_groundLayerStoneBare;

// The stones' kinds of colour (E64a), the colour itself, not a multiplier of
// the layer's: near-black, dark brown, dark grey.
const vec3 kStoneBlack = vec3(0.022, 0.019, 0.017);
const vec3 kStoneBrown = vec3(0.070, 0.042, 0.026);
const vec3 kStoneGrey = vec3(0.055, 0.055, 0.060);

// The stone at a point (E64a), a pixel spanning `metresPerPixel` of the
// ground: its colour, and how much of the pixel it covers. One speck at most
// lies in a square, its middle within the square's inner four fifths and its
// width at most a fifth of the square, so the square holding the point is
// the only one to read. A speck is a little long, turned its own way, and
// one narrower than a pixel and a fifth is drawn that wide, as faint as it
// is smaller, so it keeps its share of the pixel's colour as it shrinks.
vec4 GroundLayerStonesAt(vec2 ground, float metresPerPixel)
{
    if (u_groundLayerStoneSpacing <= 0.0)
    {
        return vec4(0.0);
    }
    vec2 inSquares = ground / u_groundLayerStoneSpacing;
    vec2 squareFloor = floor(inSquares);
    ivec2 square = ivec2(squareFloor);
    float patches = GroundLayerNoise(inSquares / 9.0 + vec2(5.3, 1.7));
    float bare = u_groundLayerStoneBare;
    float density = clamp((patches - bare) / max(1.0 - bare, 0.001) * 1.5, 0.0, 1.0);
    if (GroundLayerHash(square + ivec2(401, 77)) >= density)
    {
        return vec4(0.0);
    }
    vec2 middle = 0.1 + 0.8 * vec2(GroundLayerHash(square), GroundLayerHash(square + ivec2(57, 113)));
    vec2 offset = (inSquares - squareFloor - middle) * u_groundLayerStoneSpacing;
    float turn = 6.2831853 * GroundLayerHash(square + ivec2(19, 233));
    vec2 along = vec2(cos(turn), sin(turn));
    vec2 turned = vec2(dot(offset, along), dot(offset, vec2(-along.y, along.x)) * 1.35);
    float size = GroundLayerHash(square + ivec2(311, 29));
    float radius = 0.5 * u_groundLayerStoneMetres * mix(0.33, 1.0, size * size);
    float drawn = max(radius, 0.6 * metresPerPixel);
    float faint = (radius / drawn) * (radius / drawn);
    float covered = faint * (1.0 - smoothstep(drawn - 0.5 * metresPerPixel, drawn + 0.5 * metresPerPixel,
                                              length(turned)));
    float pick = GroundLayerHash(square + ivec2(73, 911));
    vec3 colour = (pick < 0.45) ? kStoneBlack : (pick < 0.75) ? kStoneBrown : kStoneGrey;
    colour *= 0.8 + 0.4 * GroundLayerHash(square + ivec2(5, 641));
    return vec4(colour, covered);
}

// The stones at a point that may flow (E64a, as the world's grains do):
// where it flows, read where they were before they ran down `way`, in two
// turns half a period apart.
vec4 GroundLayerStonesFlowing(vec2 ground, float metresPerPixel, vec2 way, float flowing)
{
    vec4 still = vec4(0.0);
    if (flowing < 1.0)
    {
        still = GroundLayerStonesAt(ground, metresPerPixel);
    }
    if (flowing <= 0.0 || u_groundLayerStoneSpacing <= 0.0)
    {
        return still;
    }
    float first = u_groundLayerFlow.y;
    float second = fract(first + 0.5);
    float toSecond = abs(1.0 - 2.0 * first);
    vec4 one = GroundLayerStonesAt(ground - way * (u_groundLayerFlow.x * first), metresPerPixel);
    vec4 other = GroundLayerStonesAt(ground - way * (u_groundLayerFlow.x * second) + vec2(37.3, 11.7), metresPerPixel);
    one.a *= 1.0 - toSecond;
    other.a *= toSecond;
    vec4 moving = (one.a >= other.a) ? vec4(one.rgb, one.a + other.a) : vec4(other.rgb, one.a + other.a);
    return vec4(mix(still.rgb, moving.rgb, step(still.a * (1.0 - flowing), moving.a * flowing)),
                mix(still.a, moving.a, flowing));
}

// Pebbles on the layer (sands-engine.md E64b): the squares' side in metres
// (0, none), the largest pebble's length.
uniform float u_groundLayerPebbleSpacing;
uniform float u_groundLayerPebbleMetres;

// The pebble at a point (E64b), a pixel spanning `metresPerPixel` of the
// ground: its colour and how much of the pixel it covers, its dome's slope
// (metres down a metre, held to 2 at its rim), the share of the sun its
// shadow takes from the ground beside it and the share of the fill the
// ground round its foot loses. Seven squares in ten hold one, in the middle
// three fifths of the square, so its shadow stays in the square too; each
// is a third longer than wide, half its length to the whole, turned its own
// way, and stands out of the ground by a third of its width. Its shadow is
// itself moved away from the sun by its height over the sun's, no farther
// than twice its half length, its edge soft; neither is drawn where it is
// under about two pixels wide, and both are whole from two and a half.
vec4 GroundLayerPebbleAt(vec2 ground, float metresPerPixel, out vec2 slope, out float shadow, out float foot)
{
    slope = vec2(0.0);
    shadow = 0.0;
    foot = 0.0;
    if (u_groundLayerPebbleSpacing <= 0.0)
    {
        return vec4(0.0);
    }
    vec2 inSquares = ground / u_groundLayerPebbleSpacing;
    vec2 squareFloor = floor(inSquares);
    ivec2 square = ivec2(squareFloor);
    if (GroundLayerHash(square + ivec2(613, 41)) >= 0.7)
    {
        return vec4(0.0);
    }
    float size = GroundLayerHash(square + ivec2(87, 503));
    float halfLength = 0.5 * u_groundLayerPebbleMetres * mix(0.5, 1.0, size);
    float halfWidth = halfLength / 1.35;
    float shown = smoothstep(0.5, 1.25, halfWidth / max(metresPerPixel, 0.000001));
    if (shown <= 0.0)
    {
        return vec4(0.0);
    }
    vec2 middle = 0.2 + 0.6 * vec2(GroundLayerHash(square + ivec2(3, 977)), GroundLayerHash(square + ivec2(701, 13)));
    vec2 offset = (inSquares - squareFloor - middle) * u_groundLayerPebbleSpacing;
    float turn = 6.2831853 * GroundLayerHash(square + ivec2(229, 61));
    vec2 along = vec2(cos(turn), sin(turn));
    vec2 across = vec2(-along.y, along.x);
    float height = 0.67 * halfWidth;
    vec2 inPebble = vec2(dot(offset, along) / halfLength, dot(offset, across) / halfWidth);
    float reach = length(inPebble);
    float edge = 0.5 * metresPerPixel / halfWidth;
    float covered = shown * (1.0 - smoothstep(1.0 - edge, 1.0 + edge, reach));
    if (reach < 1.0)
    {
        float rise = sqrt(max(1.0 - reach * reach, 0.0625));
        vec2 down = -height * vec2(inPebble.x / halfLength, inPebble.y / halfWidth) / rise;
        slope = shown * (along * down.x + across * down.y);
        float steepest = length(slope);
        if (steepest > 2.0)
        {
            slope *= 2.0 / steepest;
        }
    }
    vec2 castAlong = -u_sunDirection.xz / max(u_sunDirection.y, 0.05) * height;
    float castLength = length(castAlong);
    if (castLength > 2.0 * halfLength)
    {
        castAlong *= 2.0 * halfLength / castLength;
    }
    vec2 fromShadow = offset - 0.6 * castAlong;
    float inShadow = length(vec2(dot(fromShadow, along) / halfLength, dot(fromShadow, across) / halfWidth));
    shadow = shown * 0.85 * (1.0 - smoothstep(0.6, 1.25, inShadow)) * (1.0 - covered) * step(0.0, u_sunDirection.y);
    foot = shown * 0.45 * (1.0 - smoothstep(1.0, 1.5, reach)) * (1.0 - covered);
    float pick = GroundLayerHash(square + ivec2(457, 89));
    vec3 colour = (pick < 0.5) ? vec3(0.030, 0.024, 0.020) : (pick < 0.8) ? vec3(0.060, 0.038, 0.024)
                                                                          : vec3(0.050, 0.050, 0.054);
    colour *= 0.8 + 0.4 * GroundLayerHash(square + ivec2(17, 311));
    return vec4(colour, covered);
}
)GLSL"
    // A literal of their own: MSVC takes at most 16 KB in one.
    R"GLSL(
// Crumbs of the layer beside its edge (sands-engine.md E106): the squares'
// side in metres, the largest crumb's width (0, none) and the share of the
// squares at the edge that hold one; and how far out from the edge they lie
// (E109, metres; 0, about two texels as E106 laid them).
uniform float u_groundLayerCrumbSpacing;
uniform float u_groundLayerCrumbMetres;
uniform float u_groundLayerCrumbAmount;
uniform float u_groundLayerCrumbReach;

// The crumb at a point of the bare ground (E106), a pixel spanning
// `metresPerPixel` of it: how much lighter or darker than the layer it is
// (x, a factor) and how much of the pixel it covers (y), its dome's slope
// (metres down a metre, held to 2 at its rim), the share of the sun its
// shadow takes from the ground beside it and the share of the ground's light
// round its foot it takes. A square holds one by how near the layer's edge
// its middle is: the layer's smooth cover there (E57), a half at the edge and
// none about two texels out, so they lie thickest at the edge and thin out
// away from it, and none where the layer lies, whose own stuff they are.
// Round, u_groundLayerCrumbMetres across at the most and a third of that at
// the least, most of them small, in the middle three fifths of the square;
// its shadow moved from it away from the sun by its height over the sun's,
// no farther than its width. Both fade out as it narrows from two and a
// half pixels across, and neither is drawn under one.
// Out to u_groundLayerCrumbReach metres from the edge (E109), a square past
// E106's two texels holds one by the nearest of four rings round its middle,
// a quarter of the reach apart, that meets where the layer lies, read at
// four points each, turned by the square's own turn and each ring half a
// step from the last: a square whose first ring meets it holds one as one
// at the edge does, the next as 0.56 of them, then 0.25 and 0.06, none past
// the reach, and its crumb is smaller the farther out it lies, down to 0.6
// of its size at the reach. And they lie in drifts half the reach across:
// past the edge's own two texels only where a drift is, and along the edge
// half as many between drifts. So they are strewn round the foot of the
// sand in heaps and thin out away from it, as sand fallen from a bank lies,
// never as dots spread evenly.
vec2 GroundLayerCrumbAt(vec2 ground, float metresPerPixel, out vec2 slope, out float shadow, out float foot)
{
    slope = vec2(0.0);
    shadow = 0.0;
    foot = 0.0;
    if (u_groundLayerCrumbMetres <= 0.0 || u_groundLayerCrumbAmount <= 0.0 ||
        u_groundLayerCrumbMetres < metresPerPixel)
    {
        return vec2(1.0, 0.0);
    }
    vec2 inSquares = ground / u_groundLayerCrumbSpacing;
    vec2 squareFloor = floor(inSquares);
    ivec2 square = ivec2(squareFloor);
    float pick = GroundLayerHash(square + ivec2(523, 197));
    if (pick >= u_groundLayerCrumbAmount)
    {
        return vec2(1.0, 0.0);
    }
    float size = GroundLayerHash(square + ivec2(311, 829));
    float largest = 0.5 * u_groundLayerCrumbMetres * mix(0.33, 1.0, size * size);
    if (smoothstep(0.5, 1.25, largest / max(metresPerPixel, 0.000001)) <= 0.0)
    {
        return vec2(1.0, 0.0);
    }
    vec2 middle = 0.2 + 0.6 * vec2(GroundLayerHash(square + ivec2(41, 613)), GroundLayerHash(square + ivec2(977, 3)));
    vec2 centre = (squareFloor + middle) * u_groundLayerCrumbSpacing;
    vec2 centreTexel = (centre - u_groundLayerOrigin) / u_groundLayerTexelMetres - 0.5;
    float cover = GroundLayerSmoothCover(centreTexel);
    if (cover >= 0.5)
    {
        return vec2(1.0, 0.0);
    }
    float held = smoothstep(0.04, 0.45, cover);
    float sizeFarOut = 1.0;
    float drift = 1.0;
    if (u_groundLayerCrumbReach > 0.0)
    {
        drift = smoothstep(0.3, 0.7, GroundLayerNoise(centre / max(0.5 * u_groundLayerCrumbReach, 0.05) + vec2(17.3, 41.9)));
        held *= mix(0.5, 1.0, drift);
    }
    if (u_groundLayerCrumbReach > 0.0 && drift > 0.0 && pick >= u_groundLayerCrumbAmount * held)
    {
        float squareTurn = 6.2831853 * GroundLayerHash(square + ivec2(733, 271));
        for (int ring = 1; ring <= 4; ring++)
        {
            float ringShare = 0.25 * float(ring);
            float ringTexels = ringShare * u_groundLayerCrumbReach / u_groundLayerTexelMetres;
            bool meets = false;
            for (int point = 0; point < 4; point++)
            {
                float angle = squareTurn + 1.5707963 * (float(point) + 0.5 * float(ring));
                if (GroundLayerCoverage(centreTexel + 0.5 + ringTexels * vec2(cos(angle), sin(angle))) >= 0.5)
                {
                    meets = true;
                    break;
                }
            }
            if (meets)
            {
                float nearness = 1.25 - ringShare;
                held = max(held, nearness * nearness * drift);
                sizeFarOut = mix(0.6, 1.0, nearness);
                break;
            }
        }
    }
    if (pick >= u_groundLayerCrumbAmount * held)
    {
        return vec2(1.0, 0.0);
    }
    float radius = largest * sizeFarOut;
    float shown = smoothstep(0.5, 1.25, radius / max(metresPerPixel, 0.000001));
    if (shown <= 0.0)
    {
        return vec2(1.0, 0.0);
    }
    vec2 offset = ground - centre;
    float reach = length(offset) / radius;
    float height = 0.6 * radius;
    float edge = 0.5 * metresPerPixel / radius;
    float covered = shown * (1.0 - smoothstep(1.0 - edge, 1.0 + edge, reach));
    if (reach < 1.0)
    {
        float rise = sqrt(max(1.0 - reach * reach, 0.0625));
        slope = shown * (-height / (radius * radius)) * offset / rise;
        float steepest = length(slope);
        if (steepest > 2.0)
        {
            slope *= 2.0 / steepest;
        }
    }
    vec2 castAlong = -u_sunDirection.xz / max(u_sunDirection.y, 0.05) * height;
    float castLength = length(castAlong);
    if (castLength > 2.0 * radius)
    {
        castAlong *= 2.0 * radius / castLength;
    }
    float inShadow = length(offset - 0.6 * castAlong) / radius;
    shadow = shown * 0.7 * (1.0 - smoothstep(0.6, 1.25, inShadow)) * (1.0 - covered) * step(0.0, u_sunDirection.y);
    foot = shown * 0.4 * (1.0 - smoothstep(1.0, 1.5, reach)) * (1.0 - covered);
    return vec2(0.82 + 0.3 * GroundLayerHash(square + ivec2(59, 401)), covered);
}
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(
// Wet (sands-engine.md E45). How wet a point of the layer is as drops fall
// on it: the stains' lattice is a drop and a half a side, and each of its
// cells holds one stain, round, of its own width (0.6 to 1.4 drops) and
// place, which comes in once the wetness reaches the cell's own share (all
// of them by five eighths) and soaks to a third wider over the next sixth;
// from halfway on, the ground between them wets too, all of it at 1. Where a
// stain is under two pixels across it fades into the share of the ground the
// stains cover, and its edge is never sharper than half a pixel.
float GroundLayerDropsAt(vec2 ground, float metresPerPixel)
{
    float fallen = u_groundLayerWetness * 1.6;
    float between = smoothstep(0.45, 1.0, u_groundLayerWetness);
    float cellMetres = 1.5 * u_groundLayerDropMetres;
    float shown = clamp(u_groundLayerDropMetres / max(metresPerPixel, 0.00001) - 1.0, 0.0, 1.0);
    float stains = 0.0;
    if (shown > 0.0)
    {
        vec2 cells = ground / cellMetres;
        ivec2 home = ivec2(floor(cells));
        float edge = max(0.5 * metresPerPixel / cellMetres, 0.04);
        for (int stepZ = -1; stepZ <= 1; ++stepZ)
        {
            for (int stepX = -1; stepX <= 1; ++stepX)
            {
                ivec2 cell = home + ivec2(stepX, stepZ);
                float arrival = GroundLayerHash(cell + ivec2(7919, 1543));
                if (arrival < fallen)
                {
                    vec2 centre = vec2(cell) + vec2(GroundLayerHash(cell + ivec2(31, 17)),
                                                    GroundLayerHash(cell + ivec2(53, 97)));
                    float width = (0.6 + 0.8 * GroundLayerHash(cell + ivec2(211, 3))) / 1.5;
                    float soaked = clamp((fallen - arrival) * 6.0, 0.0, 1.0);
                    float radius = 0.5 * width * (0.75 + 0.25 * soaked);
                    stains = max(stains, 1.0 - smoothstep(radius - edge, radius + edge, length(cells - centre)));
                }
            }
        }
    }
    // Far off, the share of the ground the stains cover: the cells that hold
    // one, by a whole stain's mean area in its cell.
    float covered = 0.35 * min(fallen, 1.0);
    return max(mix(covered, stains, shown), between);
}

// How wet a point of the layer is as it dries (E45): the water stays longest
// in its ripples' troughs and leaves their crests first, in patches two dozen
// drops across where there are none to see, wet all over at 1 and dry at 0;
// the patches fade into their mean where one is under four pixels across,
// so far ground dries evenly instead of in speckles. What is drying is a
// fifth of the way up a ripple either side of where the water stands, so the
// crests come out of the wet softly and not as stripes. `crest` is the
// ripples' as they are drawn there (E48, GroundLayerRipples): their height's
// share, 0.5 where there are none, and how strongly they are drawn.
float GroundLayerDryingAt(vec2 ground, float metresPerPixel, vec2 crest)
{
    float crests = crest.x;
    float shown = crest.y;
    float patchMetres = 24.0 * u_groundLayerDropMetres;
    float patchesShown = clamp(0.5 * patchMetres / max(metresPerPixel, 0.00001) - 1.0, 0.0, 1.0);
    float patches = mix(0.5, GroundLayerNoise(ground / patchMetres + vec2(13.0, 29.0)), patchesShown);
    float height = mix(patches, crests, 0.7 * shown);
    float edge = 0.2;
    float level = u_groundLayerWetness * (1.0 + 2.0 * edge) - edge;
    return smoothstep(height - edge, height + edge, level);
}

// How wet a point of the layer is (E45), 0 to 1: as drops lay it out and as
// it dries, mixed by how far it has dried; all of it at 1. `crest` is the
// ripples' there, as GroundLayerDryingAt takes it.
float GroundLayerWetAt(vec2 ground, float metresPerPixel, vec2 crest)
{
    if (u_groundLayerWetness >= 1.0)
    {
        return 1.0;
    }
    float drops = (u_groundLayerDrying < 1.0) ? GroundLayerDropsAt(ground, metresPerPixel) : 0.0;
    float dried = (u_groundLayerDrying > 0.0) ? GroundLayerDryingAt(ground, metresPerPixel, crest) : 0.0;
    return mix(drops, dried, u_groundLayerDrying);
}
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(

// The sun's lit share of the layer (sands-engine.md E34): Lambert's, with a
// slope's turn toward the sun counted u_groundLayerSlopeLight times and its
// turn from the sun u_groundLayerShadeSlopeLight times (E39), so level ground
// keeps its light.
float GroundLayerSunShare(vec3 normal)
{
    float level = normal.y * u_sunDirection.y;
    float turn = dot(normal.xz, u_sunDirection.xz);
    float counted = (turn >= 0.0) ? u_groundLayerSlopeLight : u_groundLayerShadeSlopeLight;
    return clamp(level + counted * turn, 0.0, 1.0);
}

// How many times the sun's light a rough matte layer gives back toward the eye,
// against Lambert's, which looks the same from every side: Oren and Nayar's, as
// Fujii wrote it. Its grains shade one another, so with the sun behind the eye
// the lit side of each is seen and the ground is brighter, and looking toward
// the sun their shaded sides are, and it is darker. From straight above it is
// 1, so what is at the player's feet keeps the light it was tuned by.
// Two things of theirs are left out. The light one grain takes from another is
// not taken from the whole, so the layer stays as bright as it was on the
// whole. And the bright side is not divided by the greater of the two cosines:
// sunlit sand is near the top of the screen already, and a slope that looks at
// the sun burnt out and was flatter. So it is within the roughness either way.
// By the ground's own shape, so its ripples and grains keep the contrast they
// have.
float GroundLayerRoughLight(vec3 normal, vec3 viewDirection)
{
    float turn = dot(viewDirection, u_sunDirection) - dot(normal, viewDirection) * dot(normal, u_sunDirection);
    return 1.0 + u_groundLayerDiffuseRoughness * turn;
}

// The layer's sheen, per unit of the sun's light (E34): a highlight as
// SunHighlight's at the sheen's own roughness, its Fresnel (Schlick's, on the
// half vector) rising from a dielectric's 4 % to all of it at a glancing
// angle, so it is strongest looking toward the sun across the ground.
float GroundLayerSheen(vec3 normal, vec3 viewDirection)
{
    if (u_groundLayerSheen <= 0.0)
    {
        return 0.0;
    }
    vec3 halfway = normalize(u_sunDirection + viewDirection);
    float width = max(u_groundLayerSheenRoughness * u_groundLayerSheenRoughness, 0.01);
    float exponent = 2.0 / (width * width) - 2.0;
    float normalization = (exponent + 8.0) / 25.13274;
    float glancing = pow(1.0 - clamp(dot(viewDirection, halfway), 0.0, 1.0), 5.0);
    float fresnel = kSpecularReflectance + (1.0 - kSpecularReflectance) * glancing;
    return u_groundLayerSheen * fresnel * normalization * pow(max(dot(normal, halfway), 0.0), exponent);
}

// How much a grain glints at a point, 0 to 1 times its spot's share (E34).
// The ground is cut into cells a grain apart; each cell's grain sits at its
// own place in it, its facet turned from the ground's normal by its own
// angle (spread evenly over the cone of u_groundLayerGlitterSpread) and its
// own way round, and it glints as its facet comes within the glinting angle
// of the sun's half vector, softly, so a grain twinkles as the eye moves.
// Its spot is a fifth of a cell across and never under about a pixel: where
// a pixel holds more of the cell it is wider and dimmer by as much, so a
// glint keeps its light, and it fades out as a cell comes under a pixel.
float GroundLayerGlints(vec2 ground, vec3 normal, vec3 viewDirection, float cellsPerPixel)
{
    float fade = 1.0 - smoothstep(0.5, 1.0, cellsPerPixel);
    if (u_groundLayerGlitter <= 0.0 || fade <= 0.0)
    {
        return 0.0;
    }
    vec2 cells = ground / u_groundLayerGlitterMetres;
    vec2 cellFloor = floor(cells);
    ivec2 cell = ivec2(cellFloor);
    vec2 place = 0.25 + 0.5 * vec2(GroundLayerHash(cell + ivec2(7919, 104729)), GroundLayerHash(cell + ivec2(15485863, 3)));
    float spotRadius = max(0.1, 0.7 * cellsPerPixel);
    float fromSpot = length(cells - cellFloor - place);
    float spot = (0.01 / (spotRadius * spotRadius)) * (1.0 - smoothstep(0.5 * spotRadius, spotRadius, fromSpot));
    if (spot <= 0.0)
    {
        return 0.0;
    }
    // Spread evenly over the cone: the cosine of the tilt uniform between 1
    // and the spread's.
    float tiltCosine = 1.0 - GroundLayerHash(cell + ivec2(49979687, 11)) * (1.0 - u_groundLayerGlitterSpread);
    float tiltSine = sqrt(max(1.0 - tiltCosine * tiltCosine, 0.0));
    float turn = 6.2831853 * GroundLayerHash(cell + ivec2(86028121, 29));
    vec3 across = normalize(cross(normal, vec3(0.0, 0.0, 1.0)));
    vec3 along = cross(across, normal);
    vec3 facet = tiltCosine * normal + tiltSine * (cos(turn) * across + sin(turn) * along);
    vec3 halfway = normalize(u_sunDirection + viewDirection);
    float aligned = dot(facet, halfway);
    float within = u_groundLayerGlitterWithin;
    float glint = smoothstep(within, 1.0 - 0.25 * (1.0 - within), aligned);
    return fade * spot * glint;
}

// Round (sands-engine.md E57), what only the picture's light reads of it;
// the edge itself is GroundLayerGlsl's. How much of the sun the bare ground
// loses in the lip's shadow; how much of it the lip's own face turned from
// the sun loses at the most; how much of the fill light the lip's foot
// loses; and how far the layer, where it is thin, is lit by its own shape.
uniform float u_groundLayerLipShadow;
uniform float u_groundLayerLipShade;
uniform float u_groundLayerLipCrease;
uniform float u_groundLayerLipSwell;
)GLSL";

    // A ground layer's lines (sands-engine.md E55, GroundLinesSpec): the
    // window of cells round the camera, GroundLayer::LineWindowCells a side,
    // handed over as numbers, two cells to a word and eight to a uvec4, each
    // cell its outline's byte low and its fill's high; its corner in world
    // metres and a cell's side. Their colours are linear, decoded on the CPU;
    // their widths are halves, in metres; a dash and its gap are one period,
    // fitted to a whole number on an edge, the dash its share of it (1,
    // solid), and whether its ends are round; a dot's radius in metres, none
    // at 0; how far they reach from the camera, 0 the window's; how many
    // metres their edges are blurred over besides the pixel's half; and how
    // many times the light of level ground in the sun their own light is.
    const char* kFragmentShaderGroundLines = R"GLSL(
const int kGroundLinesWindow = 16;
uniform int u_groundLinesShown;
uniform vec2 u_groundLinesCorner;
uniform float u_groundLinesCellMetres;
uniform uvec4 u_groundLinesCells[32];
uniform vec3 u_groundLinesColor;
uniform float u_groundLinesOpacity;
uniform float u_groundLinesHalfWidth;
uniform float u_groundLinesLeastHalfWidthPixels;
uniform float u_groundLinesPeriod;
uniform float u_groundLinesDashShare;
uniform int u_groundLinesRoundDashes;
uniform float u_groundLinesDotRadius;
uniform vec3 u_groundLinesFillColor;
uniform float u_groundLinesFillOpacity;
uniform float u_groundLinesGlow;
uniform float u_groundLinesBrightness;
uniform float u_groundLinesReach;
uniform float u_groundLinesSoft;

// A cell of the window: how strongly its edges are drawn (x) and how strongly
// it is filled (y), 0 to 1; none outside the window.
vec2 GroundLinesCell(ivec2 cell)
{
    if (cell.x < 0 || cell.y < 0 || cell.x >= kGroundLinesWindow || cell.y >= kGroundLinesWindow)
    {
        return vec2(0.0);
    }
    int index = cell.y * kGroundLinesWindow + cell.x;
    uvec4 four = u_groundLinesCells[index / 8];
    int lane = (index / 2) % 4;
    uint word = (lane == 0) ? four.x : ((lane == 1) ? four.y : ((lane == 2) ? four.z : four.w));
    uint value = (word >> (16u * uint(index % 2))) & 65535u;
    return vec2(float(value & 255u), float(value >> 8u)) / 255.0;
}

// How much of a pixel the line along an edge covers, 0 to 1: `across` metres
// from the edge, `along` metres along it from its corner, the metres a pixel
// spans each way, and how many metres more its edge is blurred (a shadow's).
// Never thinner than its least pixels, and as much fainter as it was drawn
// wider, so a far line does not grow heavy. A dash is a bar, or with round
// ends a capsule, its straight part shortened by half a width at each end so
// that it keeps its length; the dashes fade into their share of a solid line
// where a period is under eight pixels, where they would only flicker.
float GroundLinesDash(float across, float along, float pixelAcross, float pixelAlong, float blur)
{
    float halfWidth = max(u_groundLinesHalfWidth, u_groundLinesLeastHalfWidthPixels * pixelAcross);
    float faint = u_groundLinesHalfWidth / halfWidth;
    float soft = 0.5 * pixelAcross + blur;
    float line = 1.0 - smoothstep(halfWidth - soft, halfWidth + soft, abs(across));
    if (u_groundLinesDashShare >= 1.0)
    {
        return line * faint;
    }
    float fromMiddle = abs(fract(along / u_groundLinesPeriod) - 0.5) * u_groundLinesPeriod;
    float halfDash = 0.5 * u_groundLinesDashShare * u_groundLinesPeriod;
    float dash = 0.0;
    if (u_groundLinesRoundDashes == 1)
    {
        float straight = max(halfDash - halfWidth, 0.0);
        vec2 offset = vec2(max(fromMiddle - straight, 0.0), abs(across));
        float fromCapsule = length(offset);
        float alongShare = offset.x / max(fromCapsule, 0.000001);
        float capsuleSoft = 0.5 * mix(pixelAcross, pixelAlong, alongShare) + blur;
        dash = 1.0 - smoothstep(halfWidth - capsuleSoft, halfWidth + capsuleSoft, fromCapsule);
    }
    else
    {
        float softAlong = 0.5 * pixelAlong + blur;
        dash = line * (1.0 - smoothstep(halfDash - softAlong, halfDash + softAlong, fromMiddle));
    }
    float shown = clamp(0.25 * u_groundLinesPeriod / pixelAlong - 1.0, 0.0, 1.0);
    return mix(u_groundLinesDashShare * line, dash, shown) * faint;
}

// The lines' share of a point of the ground (E55), 0 to 1 times their
// opacity, and its cell's fill's: the nearest edge each way, drawn as
// strongly as the stronger of the two cells it parts, and the nearest corner's
// dot, as strongly as the strongest of the four round it. `metresPerPixel` is
// what a pixel spans along X and along Z, and `blur` the metres their edges
// are blurred by besides.
float GroundLinesAt(vec2 ground, vec2 metresPerPixel, float blur, out float fillShare)
{
    float cellMetres = u_groundLinesCellMetres;
    vec2 local = (ground - u_groundLinesCorner) / cellMetres;
    vec2 cellFloor = floor(local);
    ivec2 cell = ivec2(cellFloor);
    vec2 within = local - cellFloor;
    fillShare = GroundLinesCell(cell).y * u_groundLinesFillOpacity;
    // The edge nearer each way, by its number: the line x = corner.x along
    // Z, and z = corner.y along X, which meet at the nearest corner.
    ivec2 nearer = ivec2(step(0.5, within));
    ivec2 corner = cell + nearer;
    vec2 toEdge = abs(within - vec2(nearer)) * cellMetres;
    float alongZ = max(GroundLinesCell(ivec2(corner.x - 1, cell.y)).x, GroundLinesCell(ivec2(corner.x, cell.y)).x);
    float alongX = max(GroundLinesCell(ivec2(cell.x, corner.y - 1)).x, GroundLinesCell(ivec2(cell.x, corner.y)).x);
    float line = 0.0;
    if (alongZ > 0.0)
    {
        line = alongZ * GroundLinesDash(toEdge.x, within.y * cellMetres, metresPerPixel.x, metresPerPixel.y, blur);
    }
    if (alongX > 0.0)
    {
        line = max(line,
                   alongX * GroundLinesDash(toEdge.y, within.x * cellMetres, metresPerPixel.y, metresPerPixel.x, blur));
    }
    if (u_groundLinesDotRadius > 0.0)
    {
        float cornerStrength =
            max(max(GroundLinesCell(corner - ivec2(1)).x, GroundLinesCell(ivec2(corner.x, corner.y - 1)).x),
                max(GroundLinesCell(ivec2(corner.x - 1, corner.y)).x, GroundLinesCell(corner).x));
        if (cornerStrength > 0.0)
        {
            float pixel = max(metresPerPixel.x, metresPerPixel.y);
            float radius = max(u_groundLinesDotRadius, u_groundLinesLeastHalfWidthPixels * pixel);
            float soft = 0.5 * pixel + blur;
            float cornerDot = (1.0 - smoothstep(radius - soft, radius + soft, length(toEdge))) *
                              (u_groundLinesDotRadius / radius);
            line = max(line, cornerStrength * cornerDot);
        }
    }
    return line * u_groundLinesOpacity;
}
)GLSL";

    // The frame's outline on the ground (sands-engine.md E114,
    // GroundOutlineSpec): its middle in world x and z and the way forward, a
    // unit; its halves across and along, its corners' radius and how much of
    // it is drawn, none at 0; half the line's width, the dark edge's reach
    // and the light's in pixels, and the most metres the light goes inward;
    // how much of the edge and of the light is drawn, how much of the line over
    // what stands on the ground and how far in front of the ground that may
    // be; the ground as a plane, its height at the middle and its climbs
    // along x and z, with how bright the line is; the side that works, across
    // and along, and how much brighter it is there; and the two colours,
    // linear. It is worked out last of all in main, from the point alone, so
    // that nothing of it is held while the ground is lit (E112).
    const char* kFragmentShaderGroundOutline = R"GLSL(
uniform vec4 u_groundOutlinePlace;
uniform vec4 u_groundOutlineShape;
uniform vec4 u_groundOutlineWidths;
uniform vec4 u_groundOutlineAmounts;
uniform vec4 u_groundOutlineGround;
uniform vec3 u_groundOutlineSide;
uniform vec3 u_groundOutlineColor;
uniform vec3 u_groundOutlineEdgeColor;

// The outline over a point of the world: what the light there is multiplied
// by (xyz, its dark edge's and what it covers) and how much of its own light
// is added (w), in its colour. On the ground (`isGround`) it is drawn where
// the point is; on what stands on it, where the view through the point meets
// the ground's plane.
vec4 GroundOutlineAt(vec3 point, bool isGround)
{
    vec2 at = point.xz;
    float shown = u_groundOutlineShape.w;
    if (!isGround)
    {
        vec3 ray = point - u_cameraPosition;
        vec2 climb = u_groundOutlineGround.yz;
        float over = point.y - u_groundOutlineGround.x - dot(climb, point.xz - u_groundOutlinePlace.xy);
        float falls = dot(climb, ray.xz) - ray.y;
        float further = over / max(falls, 0.00001);
        at += ray.xz * further;
        float through = length(ray) * further;
        bool isBefore = falls > 0.00001 && over > 0.0 && through < u_groundOutlineAmounts.w;
        shown *= isBefore ? u_groundOutlineAmounts.z * (1.0 - smoothstep(0.8, 1.0, through / u_groundOutlineAmounts.w)) : 0.0;
    }
    // What a pixel spans of the ground, before anything turns on the point.
    vec2 pixelAcross = dFdx(at);
    vec2 pixelUp = dFdy(at);
    vec2 forward = u_groundOutlinePlace.zw;
    vec2 right = vec2(-forward.y, forward.x);
    vec2 from = at - u_groundOutlinePlace.xy;
    vec2 here = vec2(dot(from, right), dot(from, forward));
    // The distance from the edge, under 0 inside, and the way out of it.
    vec2 past = abs(here) - (u_groundOutlineShape.xy - u_groundOutlineShape.z);
    vec2 corner = max(past, vec2(0.0));
    float fromCorner = length(corner);
    float outside = fromCorner + min(max(past.x, past.y), 0.0) - u_groundOutlineShape.z;
    vec2 way = (fromCorner > 0.0) ? corner / fromCorner : ((past.x > past.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
    way *= vec2((here.x < 0.0) ? -1.0 : 1.0, (here.y < 0.0) ? -1.0 : 1.0);
    vec2 wayOut = right * way.x + forward * way.y;
    float pixel = max(length(vec2(dot(wayOut, pixelAcross), dot(wayOut, pixelUp))), 0.000001);
    float pixels = outside / pixel;
    float beside = max(abs(pixels) - u_groundOutlineWidths.x, 0.0);
    float line = clamp(u_groundOutlineWidths.x + 0.5 - abs(pixels), 0.0, 1.0) * min(2.0 * u_groundOutlineWidths.x, 1.0);
    float edge = beside / max(u_groundOutlineWidths.y, 0.0001);
    float dark = isGround ? u_groundOutlineAmounts.x * exp(-edge * edge) : 0.0;
    float inward = min(u_groundOutlineWidths.z * pixel, u_groundOutlineWidths.w);
    float light = (isGround && outside < 0.0) ? clamp(1.0 + outside / max(inward, 0.000001), 0.0, 1.0) : 0.0;
    light *= light * u_groundOutlineAmounts.y;
    float side = u_groundOutlineSide.z * smoothstep(0.3, 0.85, dot(way, u_groundOutlineSide.xy));
    light = min(light * (1.0 + side), 1.0);
    // The light first, the dark edge over it and the line over both.
    float own = light * (1.0 - dark * shown) * (1.0 - line) + line * (1.0 + 0.5 * side);
    float left = (1.0 - light * shown) * (1.0 - line * shown);
    return vec4(mix(vec3(1.0), u_groundOutlineEdgeColor, dark * shown) * left, own * shown);
}
)GLSL";

    // A road on the ground under a layer (sands-engine.md E81, GroundLayerSpec's road):
    // a point of its middle in world x and z with its way, a unit; its half
    // width, its lines' width, how far in from the edge a side line's middle
    // is and how worn it is; a dash's length, the dashes' period, the road's
    // roughness and how much of it is cracked; how many times its relief's
    // slopes count. Its colours are linear, decoded on the CPU.
    const char* kFragmentShaderGroundRoad = R"GLSL(
uniform int u_groundRoadShown;
// One while a mesh is drawn as the road (E81 f): a slab a game lays where
// the road runs, standing off the ground.
uniform int u_groundRoadMesh;
uniform vec4 u_groundRoadLine;
uniform vec4 u_groundRoadShape;
uniform vec4 u_groundRoadDash;
uniform vec3 u_groundRoadColor;
uniform vec3 u_groundRoadPaintColor;
uniform float u_groundRoadRelief;
uniform float u_groundRoadSkyTint;
// Its dust from afar (E111): from x metres away to twice that, y of the way
// toward u_groundRoadFarDustColor.
uniform vec2 u_groundRoadFarDust;
uniform vec3 u_groundRoadFarDustColor;

// How near a point is to a border between cells a unit across, each with a
// point of its own somewhere in it: the second nearest point's distance less
// the nearest's, 0 on a border, and the way that grows, a unit. The borders
// are what an old road's cracks run along.
float GroundRoadBorder(vec2 point, out vec2 away)
{
    vec2 cellFloor = floor(point);
    ivec2 cell = ivec2(cellFloor);
    vec2 within = point - cellFloor;
    float nearest = 8.0;
    float second = 8.0;
    vec2 toNearest = vec2(1.0, 0.0);
    vec2 toSecond = vec2(0.0, 1.0);
    for (int z = -1; z <= 1; z++)
    {
        for (int x = -1; x <= 1; x++)
        {
            ivec2 other = cell + ivec2(x, z);
            vec2 its = vec2(float(x), float(z)) + vec2(GroundLayerHash(other), GroundLayerHash(other + ivec2(57, 113))) - within;
            float apart = dot(its, its);
            if (apart < nearest)
            {
                second = nearest;
                toSecond = toNearest;
                nearest = apart;
                toNearest = its;
            }
            else if (apart < second)
            {
                second = apart;
                toSecond = its;
            }
        }
    }
    float nearestMetres = sqrt(nearest);
    float secondMetres = sqrt(second);
    vec2 grows = toNearest / max(nearestMetres, 1.0e-4) - toSecond / max(secondMetres, 1.0e-4);
    float growsLength = length(grows);
    away = (growsLength > 1.0e-4) ? grows / growsLength : vec2(0.0);
    return secondMetres - nearestMetres;
}

// The road at a point of the ground: how much of the pixel is road, its
// colour there, its surface's slope (metres up a metre along the world's x
// and z), its roughness, and how much of the light the ground loses there
// to the road's edge standing beside it. Where the layer hides the ground
// whole only the share is worked out. It is a surface and not a picture
// (E81 c): the asphalt's stones and its unevenness, the cracks' grooves,
// the paint standing off it and its chipped edges, and the road's own edge
// standing off the ground are slopes the sun lights and shades. A line
// narrower than a pixel is drawn by the share of the pixel it covers, the
// dashes as their mean where one is a pixel or two long, and what its wear,
// its cracks and its relief draw fades where it is under a pixel, so
// nothing of it shimmers far off.
float GroundRoadAt(vec2 ground, float metresAway, bool isHidden, out vec3 colour, out vec2 slope, out float rough,
                   out float shade)
{
    colour = u_groundRoadColor;
    slope = vec2(0.0);
    rough = u_groundRoadDash.z;
    shade = 0.0;
    vec2 fromPoint = ground - u_groundRoadLine.xy;
    vec2 way = u_groundRoadLine.zw;
    vec2 acrossWay = vec2(way.y, -way.x);
    float along = dot(fromPoint, way);
    float across = dot(fromPoint, acrossWay);
    float acrossPixel = max(fwidth(across), 1.0e-4);
    float alongPixel = max(fwidth(along), 1.0e-4);
    float pixel = max(acrossPixel, alongPixel);
    float halfWidth = u_groundRoadShape.x;
    float relief = u_groundRoadRelief;
    float road = clamp((halfWidth - abs(across)) / acrossPixel + 0.5, 0.0, 1.0);
    if (isHidden)
    {
        return road;
    }
    // The road stands 4 cm off the ground: its edge is a bevel 10 cm wide,
    // and the ground beside it is in its shade for 14 cm.
    const float kEdgeMetres = 0.04;
    const float kBevelMetres = 0.1;
    float edgeSeen = 1.0 - smoothstep(0.5 * kBevelMetres, 2.0 * kBevelMetres, pixel);
    if (road < 1.0)
    {
        shade = 0.35 * min(relief, 1.0) * edgeSeen * (1.0 - smoothstep(0.0, 0.14, abs(across) - halfWidth));
    }
    if (road <= 0.0)
    {
        return road;
    }
    float bevel = clamp((abs(across) - (halfWidth - kBevelMetres)) / kBevelMetres, 0.0, 1.0);
    slope += acrossWay * (sign(across) * -kEdgeMetres * 6.0 * bevel * (1.0 - bevel) / kBevelMetres * edgeSeen);

    float wear = u_groundRoadShape.w;
    // The asphalt: a little paler in broad patches, a tooth near, and
    // paler where the wheels ran, a metre to either side of each lane's
    // middle.
    float broad = 0.6 * GroundLayerNoise(ground * 0.23) + 0.4 * GroundLayerNoise(ground * 0.9 + 17.0);
    float tooth = (GroundLayerNoise(ground * 50.0) - 0.5) * (1.0 - smoothstep(0.01, 0.04, pixel));
    float fromWheels = abs(abs(abs(across) - 0.5 * halfWidth) - 0.9);
    float wheels = (1.0 - smoothstep(0.1, 0.5, fromWheels)) * (0.6 + 0.4 * GroundLayerNoise(vec2(along * 0.3, across * 3.0)));
    // Its stones, 6 mm, a few paler and a few darker, seen near.
    float speck = GroundLayerHash(ivec2(floor(ground * 160.0)));
    float aggregate = ((speck > 0.82) ? 0.5 : (speck < 0.15) ? -0.3 : 0.0) * (1.0 - smoothstep(0.003, 0.012, pixel));
    colour = u_groundRoadColor * (1.0 + wear * (0.45 * (broad - 0.45) + 0.3 * tooth + 0.22 * wheels) + 0.35 * aggregate);
    // Its surface: stones a centimetre across, grit of 3 cm, low lumps of
    // 9 cm and an unevenness half a metre long, each by its own slope. The
    // stones and the grit carry it; the lumps alone read as hammered metal.
    vec2 stoneSlope;
    vec2 gritSlope;
    vec2 lumpSlope;
    vec2 unevenSlope;
    GroundLayerGradientNoise(ground * 90.0, stoneSlope);
    GroundLayerGradientNoise(ground * 31.0 + 11.0, gritSlope);
    GroundLayerGradientNoise(ground * 11.0 + 7.0, lumpSlope);
    GroundLayerGradientNoise(ground * 1.9 + 3.0, unevenSlope);
    vec2 asphaltSlope = 0.22 * stoneSlope * (1.0 - smoothstep(0.004, 0.014, pixel)) +
                        0.14 * gritSlope * (1.0 - smoothstep(0.012, 0.045, pixel)) +
                        0.04 * lumpSlope * (1.0 - smoothstep(0.03, 0.1, pixel)) +
                        0.05 * unevenSlope * (1.0 - smoothstep(0.15, 0.6, pixel));
    // The layer's dust left on it: a little everywhere, long thin streaks
    // of it down the layer's wind, and more along the road's two edges. The
    // layer's colour is many times the asphalt's light, so a fifth of the
    // share is what reads as dust and not as the layer itself.
    vec2 wind = u_groundLayerRippleWind;
    vec2 downWind = vec2(dot(ground, wind) * 0.11, dot(ground, vec2(-wind.y, wind.x)) * 2.4);
    float streak = 0.6 * GroundLayerNoise(downWind) + 0.4 * GroundLayerNoise(downWind * vec2(2.3, 3.1) + 13.0);
    float streaked = mix(0.2, smoothstep(0.52, 0.8, streak), 1.0 - smoothstep(0.12, 0.5, pixel));
    float atEdge = smoothstep(halfWidth - 1.3, halfWidth, abs(across));
    float dust = wear * (0.05 + 0.22 * streaked + 0.45 * atEdge * (0.4 + 0.6 * streak));
    colour = mix(colour, u_groundLayerColor, 0.2 * dust);
    // From afar (E111): the dust an even film over it, its stones, grit and
    // streaks under a pixel, toward the dust's colour from the near distance
    // to twice it; under the paint, which stays as it is.
    if (u_groundRoadFarDust.x > 0.0)
    {
        float far = smoothstep(u_groundRoadFarDust.x, 2.0 * u_groundRoadFarDust.x, metresAway);
        colour = mix(colour, u_groundRoadFarDustColor, u_groundRoadFarDust.y * far);
    }
    float lineHalf = 0.5 * u_groundRoadShape.y;
    float painted = 0.0;
    if (lineHalf > 0.0)
    {
        float thin = min(1.0, 2.0 * lineHalf / acrossPixel);
        float sideMiddle = halfWidth - u_groundRoadShape.z;
        float fromSideLine = abs(abs(across) - sideMiddle);
        float sideLine = clamp((lineHalf - fromSideLine) / acrossPixel + 0.5, 0.0, 1.0);
        float middleLine = clamp((lineHalf - abs(across)) / acrossPixel + 0.5, 0.0, 1.0);
        float dash = u_groundRoadDash.x;
        float period = u_groundRoadDash.y;
        float within = along - period * floor(along / period);
        float toThisDash = abs(within - 0.5 * dash);
        float toNextDash = period - within + 0.5 * dash;
        float fromDashMiddle = min(toThisDash, toNextDash);
        float dashed = clamp((0.5 * dash - fromDashMiddle) / alongPixel + 0.5, 0.0, 1.0);
        float dashSeen = smoothstep(1.0, 3.0, dash / alongPixel);
        dashed = mix(dash / period, dashed, dashSeen);
        float shape = max(sideLine, middleLine * dashed);
        // The paint chipped away in flakes, more of it where the wheels ran.
        vec2 flakeSlope;
        vec2 fineFlakeSlope;
        float chipped = 0.5 + 0.55 * GroundLayerGradientNoise(ground * 9.0 + 3.0, flakeSlope) +
                        0.3 * GroundLayerGradientNoise(ground * 37.0, fineFlakeSlope);
        vec2 chippedSlope = 0.55 * 9.0 * flakeSlope + 0.3 * 37.0 * fineFlakeSlope;
        float threshold = 0.7 * wear + 0.12 * wheels;
        float keptAt = clamp((chipped - (threshold - 0.05)) / 0.1, 0.0, 1.0);
        float kept = keptAt * keptAt * (3.0 - 2.0 * keptAt);
        float flakesSeen = 1.0 - smoothstep(0.02, 0.1, pixel);
        float keptNear = mix(1.0, 0.25 + 0.75 * kept, min(1.0, 2.0 * wear));
        float paint = shape * thin * mix(1.0 - 0.45 * wear, keptNear, flakesSeen);
        colour = mix(colour, u_groundRoadPaintColor, paint);
        painted = paint;
        // The paint stands 6 mm off the asphalt, its edges bevels 2 cm
        // wide: a line's two sides, a dash's two ends, and a flake's rim.
        const float kPaintMetres = 0.006;
        const float kPaintBevel = 0.02;
        float paintSeen = (1.0 - smoothstep(0.008, 0.03, pixel)) * mix(1.0, kept, min(1.0, 2.0 * wear));
        float sideBevel = clamp((fromSideLine - (lineHalf - kPaintBevel)) / kPaintBevel, 0.0, 1.0);
        vec2 paintSlope = acrossWay * (sign(across) * sign(abs(across) - sideMiddle) * -6.0 * sideBevel * (1.0 - sideBevel));
        float dashBevelAcross = clamp((abs(across) - (lineHalf - kPaintBevel)) / kPaintBevel, 0.0, 1.0);
        float dashBevelAlong = clamp((fromDashMiddle - (0.5 * dash - kPaintBevel)) / kPaintBevel, 0.0, 1.0);
        float onDash = step(fromDashMiddle, 0.5 * dash) * step(abs(across), lineHalf) * dashSeen;
        float alongSign = (toThisDash <= toNextDash) ? sign(within - 0.5 * dash) : -1.0;
        paintSlope += onDash * (acrossWay * (sign(across) * -6.0 * dashBevelAcross * (1.0 - dashBevelAcross)) +
                                way * (alongSign * -6.0 * dashBevelAlong * (1.0 - dashBevelAlong)));
        slope += paintSlope * (kPaintMetres / kPaintBevel) * paintSeen;
        // A flake's rim, where the paint ends on the asphalt.
        slope += chippedSlope * (kPaintMetres * shape * 6.0 * keptAt * (1.0 - keptAt) / 0.1) * flakesSeen *
                 (1.0 - smoothstep(0.004, 0.02, pixel)) * min(1.0, 2.0 * wear);
        rough = mix(rough, min(rough, 0.6), paint);
    }
    // The paint lies over the asphalt's stones.
    slope += asphaltSlope * (1.0 - 0.7 * painted);
    // Its cracks: the borders of cells about 3 m across, winding, over the
    // stretches a slow noise picks, each a groove 12 mm deep whose floor
    // holds a line of the layer.
    float cracks = u_groundRoadDash.w;
    float crackSeen = 1.0 - smoothstep(0.03, 0.12, pixel);
    if (cracks > 0.0 && crackSeen > 0.0)
    {
        const float kCellMetres = 3.2;
        const float kCrackDepth = 0.012;
        vec2 inCells = ground / kCellMetres +
                       0.3 * vec2(GroundLayerNoise(ground * 0.8 + 5.0), GroundLayerNoise(ground * 0.8 + 71.0)) +
                       0.03 * vec2(GroundLayerNoise(ground * 9.0 + 31.0), GroundLayerNoise(ground * 9.0 + 47.0));
        vec2 away;
        float fromBorder = GroundRoadBorder(inCells, away) * kCellMetres * 0.5;
        float halfCrack = 0.006 + 0.012 * GroundLayerNoise(ground * 0.6 + 88.0);
        float crack = clamp((halfCrack - fromBorder) / pixel + 0.5, 0.0, 1.0) * min(1.0, 2.0 * halfCrack / pixel);
        float cracked = smoothstep(1.0 - cracks - 0.12, 1.0 - cracks + 0.12, GroundLayerNoise(ground * 0.13 + 23.0));
        vec3 crackColour = mix(0.35 * u_groundRoadColor, 0.5 * u_groundLayerColor, 0.7);
        float shown = cracked * crackSeen;
        // Its walls, from the line of the layer on its floor up to the
        // asphalt, darker toward their foot.
        float wallFrom = 0.6 * halfCrack;
        float wallWide = 1.6 * halfCrack + 0.004;
        float wall = clamp((fromBorder - wallFrom) / wallWide, 0.0, 1.0);
        float wallSeen = 1.0 - smoothstep(0.008, 0.03, pixel);
        slope += away * (kCrackDepth * 6.0 * wall * (1.0 - wall) / wallWide) * shown * wallSeen;
        colour *= 1.0 - 0.5 * (1.0 - wall) * shown * min(relief, 1.0);
        colour = mix(colour, crackColour, crack * shown);
        rough = mix(rough, 1.0, crack * shown);
    }
    slope *= relief;
    float steep = length(slope);
    slope *= (steep > 2.0) ? 2.0 / steep : 1.0;
    return road;
}
)GLSL";

    // A heightfield's fine window as the pixels read it (sands-engine.md
    // E58): its uniforms and its place in the texture are HeightfieldGlsl's,
    // which both stages begin with.
    const char* kFragmentShaderHeightfieldFine = R"GLSL(
// A heightfield's fine window in the picture's light (HeightfieldGlsl, E58).
// How much of it is drawn at a point of the ground: all of it near the
// camera, none before the window's rim.
float HeightfieldFineWithin(vec2 ground)
{
    return 1.0 - smoothstep(u_heightfieldFineReach.x, u_heightfieldFineReach.y, length(ground - u_heightfieldEye.xz));
}

// The height fine ground is drawn at, `height` being its own, smoothed: the
// floor's where it stands no higher than the bank's foot, and from there up
// to the bank's top a bank, a crease at its foot and its shoulder round, as
// loose ground lies on a floor. `steepness` is how that height changes with
// its own: none on the floor, about two at the foot, one from the top up.
float HeightfieldBanked(float height, out float steepness)
{
    float level = u_heightfieldFineBank.x;
    float foot = u_heightfieldFineBank.y;
    float top = u_heightfieldFineBank.z;
    steepness = 1.0;
    if (foot <= level || height >= top)
    {
        return height;
    }
    if (height <= foot)
    {
        steepness = 0.0;
        return level;
    }
    float under = (top - height) / (top - foot);
    steepness = (1.0 - under * under) + 2.0 * under * (height - level) / (top - foot);
    return level + (height - level) * (1.0 - under * under);
}

// The fine ground at a point, off the sixteen samples round it by a cubic
// B-spline: its top in world metres (x) and that height's change a
// metre along X and Z (yz). It does not pass through the samples: a lone low
// one is a dip of four ninths, and an edge a sample wide is a slope whose
// line of any height is straight at any slant.
vec3 HeightfieldFineGround(vec2 ground)
{
    vec2 position = (ground - u_heightfieldFineAnchor) / u_heightfieldFineMetres - 0.5;
    vec2 cornerFloor = floor(position);
    ivec2 corner = ivec2(cornerFloor);
    vec2 within = position - cornerFloor;
    vec4 weightsX = GroundLayerSplineWeights(within.x);
    vec4 weightsZ = GroundLayerSplineWeights(within.y);
    vec4 slopesX = GroundLayerSplineSlopes(within.x);
    vec4 slopesZ = GroundLayerSplineSlopes(within.y);
    int wrap = int(u_heightfieldFineSide) - 1;
    float value = 0.0;
    vec2 slope = vec2(0.0);
    for (int row = 0; row < 4; row++)
    {
        float rowValue = 0.0;
        float rowSlope = 0.0;
        for (int column = 0; column < 4; column++)
        {
            float fetched = texelFetch(u_heightfieldFineSamples, (corner + ivec2(column - 1, row - 1)) & wrap, 0).r;
            rowValue += weightsX[column] * fetched;
            rowSlope += slopesX[column] * fetched;
        }
        value += weightsZ[row] * rowValue;
        slope += vec2(weightsZ[row] * rowSlope, slopesZ[row] * rowValue);
    }
    return vec3(u_heightfieldLowest + u_heightfieldFineBase + u_heightfieldDetailRange * value,
                slope * (u_heightfieldDetailRange / u_heightfieldFineMetres));
}

// The heightfield's rise under a point of the fine ground, read as the fine
// ground is, by the spline over its sixteen samples' middles: in metres (x),
// and its change a metre along X and Z (yz). For ground too thin to stand
// clear of it, which is banked on it (HeightfieldFineOnRise).
vec3 HeightfieldFineRise(vec2 ground)
{
    vec2 position = (ground - u_heightfieldFineAnchor) / u_heightfieldFineMetres - 0.5;
    vec2 cornerFloor = floor(position);
    vec2 within = position - cornerFloor;
    vec4 weightsX = GroundLayerSplineWeights(within.x);
    vec4 weightsZ = GroundLayerSplineWeights(within.y);
    vec4 slopesX = GroundLayerSplineSlopes(within.x);
    vec4 slopesZ = GroundLayerSplineSlopes(within.y);
    vec2 first = u_heightfieldFineAnchor + (cornerFloor - 0.5) * u_heightfieldFineMetres;
    vec2 perMetre = vec2(u_heightfieldRise.w, -u_heightfieldRise.z);
    vec4 alongX = dot(first - u_heightfieldRise.xy, perMetre) +
                  perMetre.x * u_heightfieldFineMetres * vec4(0.0, 1.0, 2.0, 3.0);
    float edge = max(u_heightfieldRiseShape.z, 1.0e-4);
    vec3 rise = vec3(0.0);
    for (int row = 0; row < 4; row++)
    {
        vec4 across = abs(alongX + perMetre.y * u_heightfieldFineMetres * float(row));
        vec4 rises = clamp((u_heightfieldRiseShape.x - across) / edge, 0.0, 1.0);
        float rowValue = dot(weightsX, rises);
        rise += vec3(weightsZ[row] * rowValue, weightsZ[row] * dot(slopesX, rises), slopesZ[row] * rowValue);
    }
    return u_heightfieldRiseShape.y * vec3(rise.x, rise.yz / u_heightfieldFineMetres);
}

// What the fine ground at a point lies on, for its bank: none, wherever its
// top stands clear of the rise and its bank, since nothing is asked of the
// floor under deep ground; the rise under it where it does not.
vec3 HeightfieldFineOnRise(vec2 ground, float top)
{
    float clear = max(u_heightfieldFineBank.z, u_heightfieldLowest + 0.02) + u_heightfieldRiseShape.y;
    return (u_heightfieldRiseShape.y <= 0.0 || top >= clear) ? vec3(0.0) : HeightfieldFineRise(ground);
}

// The height the fine ground whose top is `top` is drawn at, on `rise`: banked
// by how much of it lies there, and bare, on the rise made narrower, as its
// points are (HeightfieldStanding).
float HeightfieldFineDrawn(vec2 ground, float top, float rise)
{
    float steepness = 1.0;
    float drawn = HeightfieldBanked(top - rise, steepness);
    if (rise <= 0.0)
    {
        return drawn;
    }
    float held = smoothstep(0.002, 0.02, drawn - u_heightfieldLowest);
    return drawn + mix(HeightfieldRise(ground, u_heightfieldDetailMetres), rise, held);
}

float HeightfieldFineTop(vec2 ground)
{
    float top = HeightfieldFineGround(ground).x;
    return HeightfieldFineDrawn(ground, top, HeightfieldFineOnRise(ground, top).x);
}

// Where a view ray meets the fine ground as it is drawn: how far along the
// ground from `point`, a point of the mesh the pixel is drawn on, `way`
// being the view's way along the ground and `fall` what the ray falls a
// metre of it. The mesh's points are as far apart as a bank is wide, so it
// stands off the banked ground, under its shoulder and over its foot, and
// the ray that met the mesh may have met the ground before it or meet it
// past it. From `back` before the point, where the ray is as high as a
// bank's top, to `ahead` past it, where it is down at the floor: eight even
// steps to the first at which the ray is at or under the ground, three
// halvings between that step and the one before, then the straight line.
// Each step reads the sixteen samples. Four reads of the sampler's own
// filter, set between the spline's pairs, would give the same height if
// the filter weighed two samples exactly; an NVIDIA RTX 5080's does not,
// and there four reads came out up to a quarter of a millimetre off the
// sixteen at a bank (E58's E6).
float HeightfieldFineMeets(vec3 point, vec2 way, float fall, float back, float ahead)
{
    float pace = (ahead + back) / 8.0;
    float before = -back;
    float gapBefore = point.y + back * fall - HeightfieldFineTop(point.xz - way * back);
    if (gapBefore <= 0.0)
    {
        return before;
    }
    for (int step = 1; step <= 8; step++)
    {
        float at = pace * float(step) - back;
        float gapAt = point.y - at * fall - HeightfieldFineTop(point.xz + way * at);
        if (gapAt <= 0.0)
        {
            float low = before;
            float lowGap = gapBefore;
            float high = at;
            float highGap = gapAt;
            for (int halving = 0; halving < 3; halving++)
            {
                float middle = 0.5 * (low + high);
                float middleGap = point.y - middle * fall - HeightfieldFineTop(point.xz + way * middle);
                if (middleGap <= 0.0)
                {
                    high = middle;
                    highGap = middleGap;
                }
                else
                {
                    low = middle;
                    lowGap = middleGap;
                }
            }
            return low + (high - low) * lowGap / max(lowGap - highGap, 0.000001);
        }
        before = at;
        gapBefore = gapAt;
    }
    return ahead;
}

// How much of the sun reaches a point of the fine ground drawn at `drawn`
// metres, `slope` being how the ground drawn there rises a metre along X and
// Z, past the fine ground toward the sun: twelve even steps out to five
// samples, each the height the ground is drawn at there, the shadow's edge
// softer the farther the ground that casts it, and level ground lit whole
// under any sun. The steps read the heights baked for the samples' corners
// between them, which stand over the ground at a bank's hollow foot, so the
// point starts no lower than the same read has it: a foot that looks at the
// sun is not shadowed by the ground it stands on. A face turned from the
// sun is in its own shade already, as much as its layer holds it to, and is
// left out. Ground that is not drawn from the fine samples casts none here,
// and what stands higher than five samples can reach is the cascades'.
float HeightfieldFineSunlit(vec2 ground, float drawn, vec2 slope, vec3 sunDirection)
{
    float across = length(sunDirection.xz);
    if (across < 0.0001)
    {
        return 1.0;
    }
    vec2 toward = sunDirection.xz / across;
    float faces = 1.0 - smoothstep(0.1, 0.3, dot(slope, toward) * inversesqrt(1.0 + dot(slope, slope)));
    if (faces <= 0.0)
    {
        return 1.0;
    }
    float rise = sunDirection.y / across;
    vec2 corner = vec2(0.5 / u_heightfieldFineSide);
    vec4 here = textureLod(u_heightfieldFineSamples, HeightfieldFineUv(ground) + corner, 0.0);
    float from = (here.a > 0.5)
                     ? max(drawn, u_heightfieldLowest + u_heightfieldFineBase + u_heightfieldDetailRange * here.g / here.a)
                     : drawn;
    float pace = 0.4 * u_heightfieldFineMetres;
    float sunlit = 1.0;
    for (int step = 1; step <= 12; step++)
    {
        float along = pace * float(step);
        vec4 there = textureLod(u_heightfieldFineSamples, HeightfieldFineUv(ground + toward * along) + corner, 0.0);
        if (there.a > 0.5)
        {
            float standing = u_heightfieldLowest + u_heightfieldFineBase + u_heightfieldDetailRange * there.g / there.a;
            float clear = from + along * rise + 0.001 - standing;
            sunlit = min(sunlit, clear / (0.3 * along * rise + 0.001));
        }
    }
    return mix(1.0, clamp(sunlit, 0.0, 1.0), faces);
}
)GLSL";

    // The sun through a ground layer's crests (GroundLayerLook's `glow`).
    const char* kFragmentShaderGroundGlow = R"GLSL(
// A heightfield's height at a point off its samples by a cubic B-spline, in
// metres over the lowest: four reads of the sampler's own filter, set between
// the spline's pairs. It is smooth where the ground between the samples is
// flat facets, so a crest told by it is a line and not a row of steps.
float HeightfieldSoftHeight(vec2 ground)
{
    vec2 position = (ground - u_heightfieldOrigin) / u_heightfieldSampleMetres;
    vec2 cornerFloor = floor(position);
    vec2 within = position - cornerFloor;
    vec4 weightsX = GroundLayerSplineWeights(within.x);
    vec4 weightsZ = GroundLayerSplineWeights(within.y);
    vec2 lower = vec2(weightsX.x + weightsX.y, weightsZ.x + weightsZ.y);
    vec2 upper = 1.0 - lower;
    vec2 lowerAt = (cornerFloor - 0.5 + vec2(weightsX.y, weightsZ.y) / lower) / u_heightfieldSize;
    vec2 upperAt = (cornerFloor + 1.5 + vec2(weightsX.w, weightsZ.w) / upper) / u_heightfieldSize;
    float first = textureLod(u_heightfieldSamples, lowerAt, 0.0).r;
    float plusX = textureLod(u_heightfieldSamples, vec2(upperAt.x, lowerAt.y), 0.0).r;
    float plusZ = textureLod(u_heightfieldSamples, vec2(lowerAt.x, upperAt.y), 0.0).r;
    float plusBoth = textureLod(u_heightfieldSamples, upperAt, 0.0).r;
    return u_heightfieldRange * (lower.y * (lower.x * first + upper.x * plusX) +
                                 upper.y * (lower.x * plusZ + upper.x * plusBoth));
}

// How much sand the sun's light has to come through to a heightfield's point,
// in metres: how high the ground before it stands over a line from the point
// toward the sun, none where the line is clear, summed over places along it, so
// it grows smoothly down a face from its crest. Near, off the samples; past
// that, off the heightfield's far shadow, which knows every ridge but the
// nearest metres. The line near the point is almost level, whatever the sun's
// height: along the sun's own, a gentle face that a low sun just misses was
// clear of it from crest to foot and lit all over, and a slip face that a high
// one just lights with it. Near the eye (`near`, 1 to 0) from the height the
// point is drawn at where it is the lower, so a cut's face, too narrow for the
// samples, darkens as it goes down from its rim; far off, where the ground is
// drawn in coarse pieces, from the samples alone, or those would show.
const float kGroundGlowLineFall = 0.05;
float GroundLayerSandBefore(vec3 place, vec2 toward, float near)
{
    const float kAhead[4] = float[4](0.5, 1.2, 2.4, 4.5);
    float here = HeightfieldSoftHeight(place.xz);
    here -= near * max(here - (place.y - u_heightfieldLowest), 0.0);
    float over = 0.0;
    for (int step = 0; step < 4; step++)
    {
        float ahead = HeightfieldSoftHeight(place.xz + toward * kAhead[step]);
        over += 0.7 * max(ahead - here - kGroundGlowLineFall * kAhead[step], 0.0);
    }
    if (u_hasTerrainShadow == 1)
    {
        vec2 uv = (place.xz - u_terrainShadowField.xy) * u_terrainShadowField.zw;
        if (all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0))))
        {
            vec2 line = textureLod(u_terrainShadow, uv, 0.0).rg;
            over += max(0.5 * (line.r + line.g) - u_heightfieldLowest - here, 0.0);
        }
    }
    return over;
}

// How many metres a heightfield's point stands out over the mean of a ring that
// far round it, less than none in a hollow: off the samples' spline, so no
// facet shows. None past its sides.
float GroundLayerStandsOut(vec3 place, float metres)
{
    if (u_heightfield == 0 || HeightfieldIsBeyond(place.xz))
    {
        return 0.0;
    }
    float sum = 0.0;
    for (int index = 0; index < 8; index++)
    {
        float angle = 0.78539816 * (float(index) + 0.5);
        sum += HeightfieldSampleValue(place.xz + metres * vec2(cos(angle), sin(angle)));
    }
    return HeightfieldSoftHeight(place.xz) - sum / 8.0 * u_heightfieldRange;
}

// How many times its shade's light a point of a ground layer has (the look's
// `shadeSky` and `shadeRipples`): more where it stands out; more or less by the
// way the face looks; and by its large ripples' faces, as a sky brighter on the
// sun's side lights them.
float GroundLayerShadeForm(vec3 place, vec3 shapeNormal, vec2 rippleSlope)
{
    float form = 1.0;
    float towardLength = length(u_sunDirection.xz);
    vec2 toward = (towardLength > 0.01) ? u_sunDirection.xz / towardLength : vec2(0.0);
    if (u_groundLayerShadeSky > 0.0)
    {
        float open = smoothstep(0.0, 0.25 * u_groundLayerShadeSkyMetres,
                                GroundLayerStandsOut(place, u_groundLayerShadeSkyMetres));
        float aside = clamp(dot(shapeNormal.xz, toward) + 0.7 * length(shapeNormal.xz), -0.5, 0.5);
        form += u_groundLayerShadeSky * (open + 0.4 * aside);
    }
    if (u_groundLayerShadeRipples > 0.0)
    {
        vec3 brightSky = normalize(vec3(toward.x, 1.0, toward.y));
        vec3 rippled = normalize(shapeNormal - vec3(rippleSlope.x, 0.0, rippleSlope.y));
        form += u_groundLayerShadeRipples * (dot(rippled, brightSky) - dot(shapeNormal, brightSky));
    }
    return max(form, 0.0);
}
)GLSL";

    const char* kFragmentShaderAfterToneMap = R"GLSL(
// The normal map's normal, in a frame built from the screen derivatives of the
// position and the UV (Schueler, "Normal Mapping Without Precomputed
// Tangents", 2013): no mesh carries tangents, and the frame this gives is the
// UV's own whichever way the mesh is wound or mirrored. The derivatives are
// the caller's, taken where every pixel of a quad runs.
vec3 MappedNormal(vec3 normal, vec2 st, vec3 positionPerPixelX, vec3 positionPerPixelY, vec2 stPerPixelX,
                  vec2 stPerPixelY)
{
    vec3 acrossY = cross(positionPerPixelY, normal);
    vec3 acrossX = cross(normal, positionPerPixelX);
    vec3 tangent = acrossY * stPerPixelX.x + acrossX * stPerPixelY.x;
    vec3 bitangent = acrossY * stPerPixelX.y + acrossX * stPerPixelY.y;
    float largest = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (largest <= 0.0)
    {
        return normal;
    }
    float scale = inversesqrt(largest);
    // Its X and Y as the map holds them, and its Z rebuilt from them, as a
    // tangent-space normal of length one: a map kept as BC5 has only the two
    // (sands-engine.md E65c), and one of three channels is read the same way.
    vec3 bump;
    bump.xy = SampleLaidOnGrad(u_normalMap, st, stPerPixelX, stPerPixelY).xy * 2.0 - 1.0;
    bump.z = sqrt(max(1.0 - dot(bump.xy, bump.xy), 0.0));
    bump.xy *= u_normalScale;
    vec3 mapped = tangent * (scale * bump.x) + bitangent * (scale * bump.y) + normal * bump.z;
    return (dot(mapped, mapped) > 0.0) ? normalize(mapped) : normal;
}

// What stands painted (E61d): a hash of a cell, without a sine, so it holds
// for cells far from the origin.
float MeshPaintHash(vec2 cell)
{
    vec3 hashed = fract(vec3(cell.xyx) * 0.1031);
    hashed += dot(hashed, hashed.yzx + 33.33);
    return fract((hashed.x + hashed.y) * hashed.z);
}

// Value noise over cells of 1.
float MeshPaintNoise(vec2 place)
{
    vec2 cell = floor(place);
    vec2 inside = fract(place);
    vec2 eased = inside * inside * (3.0 - 2.0 * inside);
    return mix(mix(MeshPaintHash(cell), MeshPaintHash(cell + vec2(1.0, 0.0)), eased.x),
               mix(MeshPaintHash(cell + vec2(0.0, 1.0)), MeshPaintHash(cell + vec2(1.0, 1.0)), eased.x), eased.y);
}

// Strokes on a plane, `place` in strokes' widths: five times as long along
// its first axis as across, two sizes of them, 0 to 1.
float MeshPaintStrokes(vec2 place)
{
    vec2 lengthwise = vec2(place.x * 0.2, place.y);
    return MeshPaintNoise(lengthwise) * 0.65 + MeshPaintNoise(lengthwise * 2.3 + vec2(17.0, 5.0)) * 0.35;
}

// Laid on each face by its own way: three planes, each with its strokes
// level, blended by how the face is turned to them.
float MeshPaintStroke(vec3 position, vec3 normal)
{
    vec3 weights = pow(abs(normal), vec3(4.0));
    weights /= max(weights.x + weights.y + weights.z, 1e-5);
    vec3 place = position / u_meshPaintStrokeMetres;
    return MeshPaintStrokes(place.zy) * weights.x + MeshPaintStrokes(place.xz) * weights.y +
           MeshPaintStrokes(place.xy) * weights.z;
}

// The grain in the ramp's shade (E66d): a cell of the world's own grain,
// -1 to 1, from an integer hash, so it holds far from the origin.
float ShadeGrainHash(ivec3 cell)
{
    uvec3 place = uvec3(cell + ivec3(1 << 20));
    uint value = (place.x * 0x8da6b343u) ^ (place.y * 0xd8163841u) ^ (place.z * 0xcb1ab31fu);
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return float(value >> 8u) / 8388608.0 - 1.0;
}

// The grain at a point, `grainMetres` across: cells of a power of two of
// metres, the one no wider than it and the one twice that, blended by where
// it falls between them, so the grain stays on the surface as the camera
// moves and grows by halves without a jump; brought back to its spread.
float ShadeGrain(vec3 position, float grainMetres)
{
    float level = log2(max(grainMetres, 1e-4));
    float finer = exp2(floor(level));
    float blend = fract(level);
    float grain = mix(ShadeGrainHash(ivec3(floor(position / finer))),
                      ShadeGrainHash(ivec3(floor(position / (2.0 * finer))) + ivec3(7919, 104729, 1299709)), blend);
    return grain / max(length(vec2(1.0 - blend, blend)), 0.5);
}

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(// The floor's stones (sands-engine.md E125). Which stone of the floor's image
// a point of it lies on: its own, or the one at its corner, told apart by an
// even or an odd number.
ivec2 GroundLayerFloorStone(vec2 st)
{
    vec2 stones = st * u_groundLayerFloorStones.x;
    vec2 corner = floor(stones + 0.5);
    vec2 fromCorner = abs(stones - corner);
    float reach = u_groundLayerFloorStones.y;
    if (reach > 0.0 &&
        fromCorner.x * sqrt(fromCorner.x) + fromCorner.y * sqrt(fromCorner.y) < reach * sqrt(reach))
    {
        return ivec2(corner) * 2 + ivec2(1);
    }
    return ivec2(floor(stones)) * 2;
}

// Where the floor's images are read at a point (E125 c). The image holds
// special stones side by side along one of its rows: a stone picked by a hash
// of its place is read from one of them, and a stone the image has as one but
// not picked from a plain stone three over and three along, so each shows
// only where it is picked. A corner stone is read where it lies.
vec2 GroundLayerFloorRead(vec2 st)
{
    float count = u_groundLayerFloorStones.x;
    float kinds = u_groundLayerFloorSpecial.y;
    if (count <= 0.0 || kinds < 1.0)
    {
        return st;
    }
    ivec2 stone = GroundLayerFloorStone(st);
    if ((stone.x & 1) == 1)
    {
        return st;
    }
    vec2 within = mod(floor(st * count), count);
    vec2 first = u_groundLayerFloorSpecial.zw;
    vec2 read = within;
    if (GroundLayerHash(stone + ivec2(503, 89)) < u_groundLayerFloorSpecial.x)
    {
        read = first + vec2(min(floor(GroundLayerHash(stone + ivec2(37, 761)) * kinds), kinds - 1.0), 0.0);
    }
    else if (within.y == first.y && within.x >= first.x && within.x < first.x + kinds)
    {
        read = mod(within + vec2(3.0), count);
    }
    return st + (read - within) / count;
}

// How much of a joint a pixel has lost, 0 none to 1 all but its share, by the
// longer side of what the pixel spans of the floor (metres). Seen low across
// the floor that side is many times the other: a joint two or three
// centimetres wide is under a pixel from some six metres, where a ray that
// stops at one of its edges, or a step between its bottom and its stone's
// top, is there in one frame and gone in the next.
float GroundLayerFloorCoarse(float metresPerPixel)
{
    return (u_floorHeldToPixel == 1) ? smoothstep(0.015, 0.045, metresPerPixel) : 0.0;
}

// The floor's height at a point of its image, 0 a joint's bottom to 1 a
// stone's top (E123): a stone lower by its own share, most of them hardly and
// a few plainly, and its joints no lower than what the layer left in them
// (E125).
float GroundLayerFloorHeight(vec2 st, vec2 stPerPixelX, vec2 stPerPixelY, float leftLevel)
{
    float height = SampleLaidOnGrad(u_metallicRoughnessMap, GroundLayerFloorRead(st), stPerPixelX, stPerPixelY).b;
    if (u_groundLayerFloorStones.x > 0.0 && u_groundLayerFloorStones.w > 0.0)
    {
        float sunk = GroundLayerHash(GroundLayerFloorStone(st) + ivec2(71, 13));
        height = max(height - u_groundLayerFloorStones.w * sunk * sunk, 0.0);
    }
    return max(height, leftLevel);
}

void main()
{
    // The pass is confined to the panel rect by glScissor; the editor UI masks
    // the result into the panel's rounded shape afterwards (DrawPanelHole), so
    // no per-fragment clipping is needed here.
    // A heightfield's normal is its detail's rises where it is lit (E22),
    // or its samples' where its chunk keeps no detail; with
    // heightfieldPixelNormals off, its detail's from the vertices on a
    // level finer than the samples (HeightfieldGlsl).
    vec3 surfaceNormal = (u_heightfield == 1)
                             ? ((dot(vNormal, vNormal) > 0.25)
                                    ? normalize(vNormal)
                                    : ((u_heightfieldDetail == 1 && u_heightfieldPixelNormals == 1)
                                           ? HeightfieldPixelNormal(vWorldPosition.xz)
                                           : HeightfieldNormal(vWorldPosition.xz)))
                             : normalize(vNormal);
    // Bare ground beside a heightfield's bare rise is level: the climb its
    // samples have there is the rise's side, which a slab lies on.
    if (u_heightfield == 1 && u_heightfieldRiseShape.y > 0.0)
    {
        float held = smoothstep(0.002, 0.02, (vWorldPosition.y - vHeightfieldRise) - u_heightfieldLowest);
        if (held < 1.0 && HeightfieldRiseIsNearEdge(vWorldPosition.xz, 3.0 * u_heightfieldSampleMetres))
        {
            surfaceNormal = normalize(vec3(held * surfaceNormal.x, surfaceNormal.y, held * surfaceNormal.z));
        }
    }
    vec3 normal = surfaceNormal;
    // A part made to be seen from both sides lit on the side that is seen.
    if (u_doubleSided == 1 && !gl_FrontFacing)
    {
        normal = -normal;
    }
    vec3 viewDirection = normalize(u_cameraPosition - vWorldPosition);
    // The see-through pass (u_frontFacesOnly) leaves a back face out by
    // blending none of it in, not by discard: a program that may discard
    // keeps the GPU from skipping what opaque surfaces hide (Apple's
    // hidden-surface removal), for every draw it makes, the ground's too. That
    // pass writes no depth, so the two leave the same picture. A frosted part
    // (u_behindBlur) does write it, so its near side hides its far one, and
    // none of it is left out: a face stretched by its joints is seen where
    // its normal, which they do not turn as far, looks away, and was a slit.
    float faceAlpha =
        (u_frontFacesOnly == 1 && u_behindBlur <= 0.0 && dot(normal, viewDirection) < 0.0) ? 0.0 : 1.0;
    vec2 st = (u_uvTransform * vec3(vUv * u_tiling, 1.0)).xy;
    // The derivatives the images are read with, taken here, where every pixel
    // of a quad runs, so a pixel may then skip them (sands-engine.md E18).
    vec2 stPerPixelX = dFdx(st);
    vec2 stPerPixelY = dFdy(st);
    vec3 positionPerPixelX = dFdx(vWorldPosition);
    vec3 positionPerPixelY = dFdy(vWorldPosition);
    // How the surface's normal turns across a pixel, for a painted mesh's
    // edges (E61d), taken here with the rest.
    vec3 normalPerPixelX = dFdx(surfaceNormal);
    vec3 normalPerPixelY = dFdy(surfaceNormal);
    // How the object's own frame moves across a pixel, for the grain in the
    // ramp's shade (E66d).
    vec3 objectPerPixelX = dFdx(vObjectPosition);
    vec3 objectPerPixelY = dFdy(vObjectPosition);
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A heightfield's fine window (E58). Past where a sample is a pixel wide
    // the pixel reads its spread: how much of it is drawn from the fine
    // samples and how much of that stands over the bank's foot, a mean over
    // what the pixel spans, so a groove thinner than a pixel is its share of
    // one. Nearer, it reads the sixteen samples round it: the fine ground's
    // own height and slope, banked, so its normal, its cut and its shade are
    // the surface's and not the mesh's it is drawn on.
    float fineShare = 0.0;
    float fineExact = 0.0;
    float fineStanding = 0.0;
    float fineUnder = 0.0;
    float fineBeside = 0.0;
    float fineSunlit = 1.0;
    // What a bank adds to its ground's own slope, for a layer that lies on
    // it: the layer's lip's slope there.
    vec2 fineBankSlope = vec2(0.0);
    // How steep the fine ground is drawn where it is read exactly, banked:
    // its slope's length there, metres a metre (E58's E7b).
    float fineSlope = 0.0;
    // The point of the drawn ground the pixel is, and how much its height
    // changes across the pixel: the fine ground's where it is read exactly.
    vec3 groundPlace = vWorldPosition;
    float groundRisePerPixel = fwidth(groundPlace.y);
    if (u_heightfield == 1 && u_heightfieldFine == 1)
    {
        vec4 spread = HeightfieldFineWithin(vWorldPosition.xz) *
                      texture(u_heightfieldFineSamples, HeightfieldFineUv(vWorldPosition.xz));
        fineShare = spread.a;
        // The share that stands, read crisp across the view where it changes
        // from pixel to pixel that way, and as it is along it.
        float standing = spread.b / max(spread.a, 0.001);
        float acrossView = abs(dFdx(standing));
        float alongView = abs(dFdy(standing));
        float crisp = acrossView / (acrossView + alongView + 0.0001);
        float gain = mix(1.0, clamp(1.0 / max(acrossView, 0.125), 1.0, 8.0), crisp);
        fineStanding = fineShare * clamp((standing - 0.5) * gain + 0.5, 0.0, 1.0);
        float widest = max(length(positionPerPixelX.xz), length(positionPerPixelY.xz)) / u_heightfieldFineMetres;
        // How much of what is drawn is the exact reading, 0 to 1, and the
        // rest the spread's.
        float exactWeight = 1.0 - smoothstep(0.5, 1.0, widest);
        fineExact = fineShare * exactWeight;
        if (fineExact > 0.0)
        {
            float level = u_heightfieldFineBank.x;
            float foot = u_heightfieldFineBank.y;
            float top = u_heightfieldFineBank.z;
            // Its top, what it lies on where it is thin, and its height over
            // that, which is what it is banked by.
            vec3 fineGround = HeightfieldFineGround(vWorldPosition.xz);
            vec3 onRise = HeightfieldFineOnRise(vWorldPosition.xz, fineGround.x);
            vec3 toPixel = vWorldPosition - u_cameraPosition;
            float flatLength = max(length(toPixel.xz), 0.0001);
            vec2 way = toPixel.xz / flatLength;
            float fall = -toPixel.y / flatLength;
            float steepness = 1.0;
            float travel = 0.0;
            // Where the ground is read: `travel` along the view's way.
            vec2 there = vWorldPosition.xz;
            float height = fineGround.x - onRise.x;
            float drawTo = smoothstep(0.9, 1.0, fineShare);
            if (drawTo > 0.0)
            {
                // The pixel reads the ground where its view ray meets the
                // banked ground, not where it met the mesh. Where the mesh
                // stands off that ground at the pixel, or ground stands
                // toward the eye within the reach a bank's height gives the
                // ray, it follows the ray (HeightfieldFineMeets) and reads
                // the sixteen samples again where they meet. That is where
                // a bank is, or where the mesh is the detail's, past the
                // fine nodes; everywhere else two steps of Newton along the
                // ray, the fine ground taken as a plane, no further than a
                // sample. It follows the ray no further than four samples
                // either way (`most`), which a fine node's mesh, standing
                // within millimetres of the banked ground, does not need
                // near the camera. Where the mesh is the detail's and
                // stands higher over the floor than the ray falls in four
                // samples, as from a low eye, the ray stops short of the
                // floor, and the floor is drawn a pixel or more, up to
                // about three, into a bank that faces the eye (E58's E6).
                // Where the exact reading fades into the spread, which is
                // read where the mesh is, both are read at one place, which
                // slides back from where the ray meets the ground to where
                // it meets the mesh as the spread weighs more: two places
                // mixed drew a groove twice, a few pixels apart, each band
                // paler than the groove (E58's E7b).
                bool isFollowed = false;
                if (u_heightfieldFineMarch == 1 && foot > level && fall > 0.0 && (vWorldPosition.y - vHeightfieldRise) < 2.0 * top - level)
                {
                    float most = 4.0 * u_heightfieldFineMetres;
                    float back = clamp((top - (vWorldPosition.y - vHeightfieldRise)) / max(fall, 0.05), 0.0, most);
                    float ahead = clamp(((vWorldPosition.y - vHeightfieldRise) - level) / max(fall, 0.05), 0.0, most);
                    isFollowed = abs(vWorldPosition.y - HeightfieldFineDrawn(there, fineGround.x, onRise.x)) > 0.0003;
                    if (!isFollowed && back > 0.0003)
                    {
                        vec4 behind = textureLod(u_heightfieldFineSamples,
                                                 HeightfieldFineUv(vWorldPosition.xz - way * (0.5 * back)),
                                                 log2(max(2.0 * back / u_heightfieldFineMetres, 1.0)));
                        isFollowed = behind.b > 0.0005;
                    }
                    if (isFollowed)
                    {
                        // Where the spread weighs too, the ray is followed
                        // as if it fell from the mesh the more steeply as
                        // the spread weighs more, `fall` over `placeWeight`:
                        // falling straight down it reads where the mesh is,
                        // and in between it meets what a ray meets, a far
                        // bank as a bank. A place slid back along the view
                        // ray itself is over the floor for the rows that see
                        // the far bank, and drew a groove wider than its
                        // opening. The place goes in step with the pixel's
                        // width, from half a sample to a whole one, where the
                        // exact reading's weight goes by a smoothstep over
                        // the same span: by that weight the place hardly
                        // moved where the weight begins to fall, and the
                        // groove's band, walked toward, turned back toward
                        // its true place there before it went on to the
                        // mesh's (E58's E7b). Both are 1 together.
                        float meetFall = fall;
                        float meetBack = back;
                        float meetAhead = ahead;
                        if (exactWeight < 1.0)
                        {
                            float placeWeight = 1.0 - clamp((widest - 0.5) / 0.5, 0.0, 1.0);
                            meetFall = fall / max(placeWeight, 0.001);
                            meetBack = clamp((top - (vWorldPosition.y - vHeightfieldRise)) / max(meetFall, 0.05), 0.0, most);
                            meetAhead = clamp(((vWorldPosition.y - vHeightfieldRise) - level) / max(meetFall, 0.05), 0.0, most);
                        }
                        travel = drawTo * HeightfieldFineMeets(vWorldPosition, way, meetFall, meetBack, meetAhead);
                        there = vWorldPosition.xz + way * travel;
                        fineGround = HeightfieldFineGround(there);
                        onRise = HeightfieldFineOnRise(there, fineGround.x);
                        height = fineGround.x - onRise.x;
                        if (exactWeight < 1.0)
                        {
                            // The spread there, read as finely as where the
                            // mesh is, and as crisp.
                            float windowMetres = u_heightfieldFineMetres * u_heightfieldFineSide;
                            vec4 samplesThere = textureGrad(u_heightfieldFineSamples, HeightfieldFineUv(there),
                                                            positionPerPixelX.xz / windowMetres,
                                                            positionPerPixelY.xz / windowMetres);
                            float standingThere = samplesThere.b / max(samplesThere.a, 0.001);
                            fineStanding = fineShare * clamp((standingThere - 0.5) * gain + 0.5, 0.0, 1.0);
                        }
                    }
                }
                if (!isFollowed)
                {
                    float under = dot(onRise.yz, way);
                    float rise = dot(fineGround.yz, way) - under;
                    for (int pace = 0; pace < 2; pace++)
                    {
                        float lit = HeightfieldBanked(height + rise * travel, steepness) + onRise.x + under * travel;
                        float closing = -fall - steepness * rise - under;
                        closing = (abs(closing) < 0.2) ? ((closing < 0.0) ? -0.2 : 0.2) : closing;
                        travel = clamp(travel - (vWorldPosition.y - travel * fall - lit) / closing,
                                       -u_heightfieldFineMetres, u_heightfieldFineMetres);
                    }
                    travel *= drawTo;
                    there = vWorldPosition.xz + way * travel;
                    height += rise * travel;
                }
            }
            // Banked once more at the height met, for the `steepness` there,
            // which `own`, the lip's slope and the bank's own shadow below
            // take; the height drawn is where that shadow starts.
            float drawn = HeightfieldBanked(height, steepness);
            // Under a layer that stands on level ground the ground's shape
            // under a bank's top is level, as the layer lying on a floor is,
            // and all of the bank's slope is the layer's lip's: lit and held
            // against the level ground beside it (E57). Its own slope comes
            // back over the half of the bank's height above its top. With
            // no such layer the ground is lit by the slope it is drawn at.
            float own = steepness;
            if (u_hasGroundLayer == 1 && u_groundLayerCoversSides == 1 && u_groundLayerOnLevelGround == 1 && foot > level)
            {
                own = smoothstep(top, top + 0.5 * (top - level), height);
            }
            vec2 bankSlope = fineGround.yz - onRise.yz;
            onRise *= smoothstep(0.002, 0.02, drawn - u_heightfieldLowest);
            vec2 lyingSlope = own * bankSlope + onRise.yz;
            float lying = inversesqrt(1.0 + dot(lyingSlope, lyingSlope));
            vec3 fineNormal = vec3(-lyingSlope.x, 1.0, -lyingSlope.y) * lying;
            fineBankSlope = (fineExact * (steepness - own) * lying) * bankSlope;
            vec2 drawnSlope = steepness * bankSlope + onRise.yz;
            fineSlope = length(drawnSlope);
            groundPlace = mix(groundPlace, vec3(there.x, drawn + onRise.x, there.y), fineExact);
            groundRisePerPixel = mix(groundRisePerPixel,
                                     dot(abs(drawnSlope), abs(positionPerPixelX.xz) + abs(positionPerPixelY.xz)), fineExact);
            float cut = 1.0;
            if (foot > level)
            {
                // Cut within half a pixel, by how far the height changes
                // across one.
                float span = max(dot(abs(bankSlope), abs(positionPerPixelX.xz) + abs(positionPerPixelY.xz)), 0.0002);
                cut = clamp((height - foot) / span + 0.5, 0.0, 1.0);
                fineUnder = (height > foot) ? clamp((top - height) / (top - foot), 0.0, 1.0) : 0.0;
                fineBeside = (height > foot) ? 0.0 : smoothstep(0.35, 1.0, (height - level) / (foot - level));
            }
            fineStanding = mix(fineStanding, fineShare * cut, fineExact / fineShare);
            surfaceNormal = normalize(mix(surfaceNormal, fineNormal, fineExact));
            normal = surfaceNormal;
            if (u_heightfieldFineBankLight.x > 0.0 && u_sunDirection.y > 0.02)
            {
                fineSunlit = mix(1.0, HeightfieldFineSunlit(there, drawn + onRise.x, drawnSlope, u_sunDirection), fineExact);
            }
        }
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A ground layer (GroundLayer.h) covers the faces that look up: its own
    // colour, grain and roughness where it lies, cut at half a pixel at any
    // distance, the slope of its edge in the normal, and its shade on the bare
    // ground beside it. A layer that is the ground's own stuff covers the
    // faces too steep for it to lie on too (E19d), above where it begins: its
    // side, which adds to its cover where they meet, so the two make one. One
    // that stands on level ground (E52) is all of the ground that stands above
    // where it begins, by the height drawn and not by its texels: a slope from
    // the bare ground up to its top is its own down to its foot, where its
    // texels, cut half way between a whole one and a bare one, drew the lower
    // half of it as the ground climbing to meet it.
    float groundCover = 0.0;
    float groundSide = 0.0;
    float glitterCellsPerPixel = 0.0;
    float groundMetresPerPixel = 0.0;
    float groundWet = 0.0;
    vec3 groundShapeNormal = normal;
    vec2 groundLargeSlope = vec2(0.0);
    vec2 groundShadeSlope = vec2(0.0);
    vec2 groundRippleSlope = vec2(0.0);
    float groundRippleSunk = 0.0;
    float groundShade = 0.0;
    float groundLip = 0.0;
    float groundMark = 0.0;
    float groundChanged = 0.0;
    float groundDug = 0.0;
    float groundFresh = 0.0;
    float groundPressed = 0.0;
    vec2 groundPressedSlope = vec2(0.0);
    vec2 groundSlope = vec2(0.0);
    vec3 groundSurface = vec3(0.0);
    float groundRippleFill = 1.0;
    float groundRippleTurn = 0.0;
    // A pebble's shadow on a ground layer (E64b), the share of the sun it
    // takes.
    float groundPebbleShadow = 0.0;
    // What a ground layer's ripples too fine to draw add to its sun's share
    // as their tone (E62).
    float groundRippleToneSun = 0.0;
    // Its lip's own turn to or from the sun (E57), and the layer's normal
    // and its ripples' turn without the lip.
    float groundLipTurn = 0.0;
    float groundUnlippedTurn = 0.0;
    vec3 groundUnlippedNormal = normal;
    vec2 groundRippleCrest = vec2(0.5, 0.0);
    float groundFlowing = 0.0;
    vec2 groundFlowWay = vec2(0.0);
    // Its round edge (E57): the lip's slope and how much of the fill light
    // its foot loses, how far the layer is thin there and its own shape's
    // slope, the bare ground's shade beside it, and its shadow from the sun.
    vec2 groundLipSlope = vec2(0.0);
    float groundLipCrease = 0.0;
    float groundThin = 0.0;
    vec2 groundThinSlope = vec2(0.0);
    float groundLipShade = 0.0;
    float groundLipShadow = 0.0;
    // Its crumbs on the bare ground beside it (E106): how much of the pixel
    // one covers, its tone, its dome's slope, its shadow and the light its
    // foot takes from the ground round it.
    float groundCrumb = 0.0;
    float groundCrumbTone = 1.0;
    vec2 groundCrumbSlope = vec2(0.0);
    float groundCrumbShadow = 0.0;
    float groundCrumbFoot = 0.0;
    if (u_hasGroundLayer == 1)
    {
        float facing = smoothstep(0.5, 0.7, surfaceNormal.y);
        float thickness = 0.0;
        float beside = 0.0;
        vec2 texelsPerPixel = fwidth(vWorldPosition.xz) / u_groundLayerTexelMetres;
        // On level ground its texels are read only for its lip (E52).
        bool isOnLevelGround = u_groundLayerCoversSides == 1 && u_groundLayerOnLevelGround == 1;
        if (!isOnLevelGround || u_groundLayerLip == 1)
        {
            GroundLayerAt(vWorldPosition.xz, min(texelsPerPixel.x, texelsPerPixel.y), thickness, groundSlope, beside);
        }
        float edgeWidth = max(fwidth(thickness) * 0.5, 0.001);
        // The lip and its shade are a texel or two wide: they fade out as a
        // texel shrinks under a pixel, where they would only flicker.
        groundLip = facing * (1.0 - smoothstep(0.5, 1.5, max(texelsPerPixel.x, texelsPerPixel.y))) *
                    float(u_groundLayerLip);
        groundCover = facing * smoothstep(0.5 - edgeWidth, 0.5 + edgeWidth, thickness);
        if (u_groundLayerCoversSides == 1)
        {
            float above = (vWorldPosition.y - vHeightfieldRise) - u_groundLayerSidesFrom;
            // Past a heightfield's sides (E90) the ground is the layer's at
            // any height: a seabed under the floor's level is covered too.
            if (u_heightfield == 1 && HeightfieldIsBeyond(vWorldPosition.xz))
            {
                above = 1.0;
            }
            float aboveEdge = max(fwidth(above) * 0.5, 0.001);
            float standing = smoothstep(-aboveEdge, aboveEdge, above);
            if (isOnLevelGround)
            {
                // The edge's pixel is blended below where the layer begins,
                // not about it: a pixel's span of heights is its slope's, so
                // where a thin sheet of the layer meets a slope far off, a
                // blend about that height drew a line of bare ground that is
                // not there. On flat ground the blend is a fifth of a
                // millimetre, so ground a hair under where the layer begins
                // is bare, not half the layer.
                standing = smoothstep(-max(fwidth(above), 0.0002), 0.0, above);
                // Near the camera its edge is read off its texels, round
                // (E57): the ground drawn there runs between the middles of
                // a heightfield's cells, so a cut by its height follows the
                // cells, a stair along every slant. Out to where the ground
                // is drawn that fine, and while a texel is wider than a
                // pixel; past it, E52's cut, on ground drawn coarser, whose
                // rim is a line already (E49).
                float widestSpan = max(texelsPerPixel.x, texelsPerPixel.y);
                float near = (u_groundLayerLipMetres > 0.0)
                                 ? (1.0 - smoothstep(u_groundLayerLipReach.x, u_groundLayerLipReach.y,
                                                     length(vWorldPosition - u_cameraPosition))) *
                                       (1.0 - smoothstep(0.5, 1.0, widestSpan))
                                 : 0.0;
                // A pixel that is all a heightfield's fine ground (E58) is
                // cut by that ground below, and reads none of these texels.
                if (near > 0.0 && fineShare < 0.999)
                {
                    vec2 position = (vWorldPosition.xz - u_groundLayerOrigin) / u_groundLayerTexelMetres - 0.5;
                    float sixteen[16];
                    if (GroundLayerSixteen(position, sixteen) == 0)
                    {
                        vec3 smoothed;
                        vec3 field;
                        GroundLayerRound(position - floor(position), sixteen, smoothed, field);
                        // Cut within half a pixel, by how far the field
                        // changes across one. And ground that stands well
                        // above where the layer begins is the layer whatever
                        // its texels say: a wall just cut, before it slides.
                        float fieldSpan = max(dot(abs(field.yz), texelsPerPixel), 0.0001);
                        float rounded = clamp(field.x / fieldSpan + 0.5, 0.0, 1.0);
                        float tall = smoothstep(1.5 * u_groundLayerDepth, 2.0 * u_groundLayerDepth, above);
                        standing = mix(standing, max(rounded, tall), near);
                        // Its lip: the layer rounded down to the bare ground
                        // over the lip's width, steepest at its foot, as
                        // high as the layer is deep; gone where it is under
                        // a pixel wide. The field climbs 0.75 a texel across
                        // a straight edge.
                        float shown = near * (1.0 - tall) *
                                      (1.0 - smoothstep(0.5, 1.5, widestSpan * u_groundLayerTexelMetres / u_groundLayerLipMetres));
                        float top = 0.75 * u_groundLayerLipMetres / u_groundLayerTexelMetres;
                        float up = clamp(field.x / top, 0.0, 1.0);
                        groundLipSlope = shown * (1.5 * sqrt(1.0 - up) * u_groundLayerDepth / (top * u_groundLayerTexelMetres)) *
                                         field.yz;
                        groundLipCrease = shown * u_groundLayerLipCrease * (1.0 - up) * (1.0 - up);
                        // Where it is no thicker than its depth it is lit by
                        // its own shape, the smooth cover's, and not by the
                        // facets the ground is drawn in between its cells.
                        groundThin = near * (1.0 - smoothstep(0.75 * u_groundLayerDepth, 1.5 * u_groundLayerDepth, above));
                        groundThinSlope = (u_groundLayerLipSwell * u_groundLayerDepth / u_groundLayerTexelMetres) * smoothed.yz;
                        // The bare ground beside it in its shade, as far as
                        // the layer stands round it; and in the lip's shadow
                        // where the layer stands between it and the sun, as
                        // far toward the sun as a wall that high throws it,
                        // twice its height at the most, whole from half that
                        // far and half as dark from all of it, as a low
                        // bank's shadow thins toward its end.
                        groundLipShade = shown * u_groundLayerEdgeShade * smoothstep(0.12, 0.5, smoothed.x);
                        if (u_groundLayerLipShadow > 0.0 && rounded < 1.0 && smoothed.x > 0.002 && u_sunDirection.y > 0.02)
                        {
                            float across = length(u_sunDirection.xz);
                            float reach = min(u_groundLayerDepth * across / u_sunDirection.y, 2.0 * u_groundLayerDepth);
                            vec2 toward = u_sunDirection.xz * (reach / (max(across, 0.0001) * u_groundLayerTexelMetres));
                            float blocked = max(smoothstep(0.38, 0.62, GroundLayerSmoothCover(position + 0.5 * toward)),
                                                0.5 * smoothstep(0.38, 0.62, GroundLayerSmoothCover(position + toward)));
                            groundLipShadow = shown * u_groundLayerLipShadow * blocked;
                        }
                    }
                }
                // Where the heightfield under it keeps fine samples (E58) the
                // layer is what of that ground stands over the bank's foot,
                // by the fine heights and not by its texels, and it has that
                // ground's bank in place of its painted lip: the bank's
                // slope is its lip's, lit and held as the lip is, and the
                // foot of the bank and the bare ground beside it lose their
                // share, as a crease does.
                if (fineShare > 0.0)
                {
                    float rest = 1.0 - fineShare;
                    standing = rest * standing + fineStanding;
                    groundLipSlope = rest * groundLipSlope + fineBankSlope;
                    groundThin *= rest;
                    groundLipShadow *= rest;
                    groundLipCrease = max(rest * groundLipCrease, fineExact * u_heightfieldFineBankLight.y * fineUnder * fineUnder);
                    groundLipShade = max(rest * groundLipShade, fineExact * u_heightfieldFineBankLight.y * fineBeside);
                }
                else if (u_heightfieldFine == 1 && groundThin > 0.0)
                {
                    // Its thin shape reads its cover two texels round: within
                    // half a texel of ground that is drawn from the fine
                    // samples it would lean toward a cut it does not draw.
                    groundThin *= 1.0 - smoothstep(0.0, 0.25,
                                                   textureLod(u_heightfieldFineSamples, HeightfieldFineUv(vWorldPosition.xz),
                                                              float(kHeightfieldFineShareLevel)).a);
                }
                groundCover = facing * standing;
            }
            groundSide = (1.0 - facing) * standing;
        }
        groundShade = max(groundLip * u_groundLayerEdgeShade * beside, groundLipShade);
        groundMark = groundCover * GroundLayerMarkAt(vWorldPosition.xz, length(vWorldPosition.xz - u_cameraPosition.xz),
                                                     fwidth(vWorldPosition.xz), groundPressed, groundPressedSlope,
                                                     groundChanged, groundDug, groundFresh);
        groundPressed *= groundCover;
        // Where a heightfield's fine ground is drawn, a game may have pressed
        // its marks into the fine ground itself (E91b): its slope is the
        // surface's there, and the marks' would light the groove twice.
        groundPressedSlope *= groundCover * (1.0 - fineShare);
        // Taken here, where every pixel of a quad runs, for the glints (E34)
        // and the wet ground's stains and crests (E45).
        groundMetresPerPixel = max(fwidth(vWorldPosition.x), fwidth(vWorldPosition.z));
        glitterCellsPerPixel = groundMetresPerPixel / max(u_groundLayerGlitterMetres, 0.0001);
        // Its crumbs (E106), where it does not lie: the layer's own stuff
        // where one lies, so it takes the layer's colour, grain and light,
        // and it is lit as a dome by its slope; its shadow and its foot
        // darken the bare ground round it.
        if (u_groundLayerCrumbMetres > 0.0 && groundCover < 1.0 && facing > 0.0)
        {
            vec2 crumb = GroundLayerCrumbAt(vWorldPosition.xz, groundMetresPerPixel, groundCrumbSlope,
                                            groundCrumbShadow, groundCrumbFoot);
            float bare = facing * (1.0 - groundCover);
            groundCrumb = bare * crumb.y;
            groundCrumbTone = crumb.x;
            groundCrumbSlope *= bare;
            groundCrumbShadow *= bare;
            groundCrumbFoot *= bare;
            groundCover += groundCrumb;
            groundShade = 1.0 - (1.0 - groundShade) * (1.0 - groundCrumbFoot);
        }
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // Where the layer lies whole, what is under it shows nothing of itself:
    // its own images are not read (E18), and the picture is the same.
    float groundWhole = groundCover + groundSide;
    bool isUnderLayer = groundWhole >= 1.0;
    // The floor's relief (sands-engine.md E123): a ground layer's bare
    // floor drawn with the height its metal-roughness map keeps in blue (0
    // the bottom of a joint, 1 a stone's top; the floor has no metal), its
    // top at the floor's level and its joints below it. The eye's ray is
    // marched down through that height (parallax occlusion) and its images
    // are read where the ray met it, so a stone's edge hides its joint.
    // Near the camera, fading out toward its reach; the derivatives the
    // images are read with stay the floor's own, so no seam shows.
    // None of it where the layer lies whole and nothing of the floor shows,
    // so what is worked out here is read nowhere: a pixel of whole sand
    // marched as many steps as one of bare floor.
    // What the layer left on its floor (E125): how high it stands in the
    // joints here, in drifts over the world.
    float floorLeftLevel = 0.0;
    float floorLeftDrift = 0.0;
    if (!isUnderLayer && u_hasGroundLayer == 1 && u_heightfield == 1 && u_hasMetallicRoughnessMap == 1 &&
        (u_groundLayerFloorLeft.x > 0.0 || u_groundLayerFloorLeft.w > 0.0))
    {
        vec2 place = vWorldPosition.xz / max(u_groundLayerFloorLeft.z, 0.01);
        floorLeftDrift = 0.65 * GroundLayerNoise(place) + 0.35 * GroundLayerNoise(place * 3.7 + vec2(31.0, 7.0));
        float held = smoothstep(0.88 - u_groundLayerFloorLeft.x, 1.12 - u_groundLayerFloorLeft.x, floorLeftDrift);
        floorLeftLevel = (u_groundLayerFloorLeft.x > 0.0) ? u_groundLayerFloorLeft.y * held : 0.0;
    }
    float floorReliefDepth = 0.0;
    float floorReliefShare = 0.0;
    float floorReliefMost = 0.0;
    // How far down a joint the eye meets the floor, 0 on a stone's top to 1;
    // and how much of that is read off the height as the pixel has it whole,
    // and not off a ray.
    float floorSunk = 0.0;
    float floorCoarse = 0.0;
    mat2 floorStPerMetre = mat2(0.0);
    if (!isUnderLayer && u_hasGroundLayer == 1 && u_heightfield == 1 && u_groundLayerFloorRelief.x > 0.0 &&
        u_hasMetallicRoughnessMap == 1)
    {
        float fromCamera = length(vWorldPosition - u_cameraPosition);
        float floorReach = 1.0 - smoothstep(0.6 * u_groundLayerFloorRelief.y, u_groundLayerFloorRelief.y, fromCamera);
        floorCoarse = GroundLayerFloorCoarse(max(length(positionPerPixelX.xz), length(positionPerPixelY.xz)));
        floorReliefShare = floorReach * (1.0 - floorCoarse);
        // How the images' coordinates move a metre across the floor, from
        // the two derivatives: the floor is level, so its x and z are enough.
        mat2 metresPerPixel = mat2(positionPerPixelX.xz, positionPerPixelY.xz);
        float metresDeterminant = determinant(metresPerPixel);
        if (floorReliefShare > 0.0 && abs(metresDeterminant) > 1e-14)
        {
            floorStPerMetre = mat2(stPerPixelX, stPerPixelY) * inverse(metresPerPixel);
            floorReliefMost = u_groundLayerFloorRelief.x * floorReliefShare;
            vec3 ray = normalize(vWorldPosition - u_cameraPosition);
            vec2 shiftPerDepth = floorStPerMetre * (ray.xz / max(-ray.y, 0.08));
            // More steps the flatter the ray, as it crosses more of the height.
            float steps = mix(32.0, 10.0, clamp(-ray.y, 0.0, 1.0));
            float stepDepth = floorReliefMost / steps;
            float gapBefore = floorReliefMost *
                              (1.0 - GroundLayerFloorHeight(st, stPerPixelX, stPerPixelY, floorLeftLevel));
            float depthBefore = 0.0;
            float metDepth = 0.0;
            if (gapBefore > 0.0)
            {
                metDepth = floorReliefMost;
                for (int marchStep = 1; marchStep <= 32; marchStep++)
                {
                    if (float(marchStep) > steps)
                    {
                        break;
                    }
                    float depth = float(marchStep) * stepDepth;
                    float surface = floorReliefMost * (1.0 - GroundLayerFloorHeight(st + shiftPerDepth * depth,
                                                                                    stPerPixelX, stPerPixelY,
                                                                                    floorLeftLevel));
                    float gap = surface - depth;
                    if (gap <= 0.0)
                    {
                        // Between the last two steps the crossing is halved
                        // down five times, then met on the line between, so a
                        // stone's edge is smooth and not a stair of steps.
                        float above = depthBefore;
                        float below = depth;
                        float gapAbove = gapBefore;
                        float gapBelow = gap;
                        for (int halving = 0; halving < 5; halving++)
                        {
                            float middle = 0.5 * (above + below);
                            float gapMiddle = floorReliefMost *
                                              (1.0 - GroundLayerFloorHeight(st + shiftPerDepth * middle, stPerPixelX,
                                                                            stPerPixelY, floorLeftLevel)) -
                                              middle;
                            if (gapMiddle > 0.0)
                            {
                                above = middle;
                                gapAbove = gapMiddle;
                            }
                            else
                            {
                                below = middle;
                                gapBelow = gapMiddle;
                            }
                        }
                        metDepth = above + (below - above) * gapAbove / max(gapAbove - gapBelow, 1e-6);
                        break;
                    }
                    gapBefore = gap;
                    depthBefore = depth;
                }
            }
            floorReliefDepth = metDepth;
            floorSunk = floorReliefDepth / floorReliefMost;
            st = st + shiftPerDepth * floorReliefDepth;
        }
        // Where the ray gives way, the joint keeps its shade: the mean of the
        // height over the pixel, which the images' own filter has, and of
        // that as much as is seen, since a joint seen low across the floor
        // shows the top of its far side and not its bottom.
        if (floorReach > 0.0 && floorCoarse > 0.0)
        {
            vec3 toFloor = vWorldPosition - u_cameraPosition;
            float seen = clamp(-2.5 * toFloor.y / max(length(toFloor.xz), 0.01), 0.0, 1.0);
            float sunk = seen * (1.0 - GroundLayerFloorHeight(st, stPerPixelX, stPerPixelY, floorLeftLevel));
            floorSunk = mix(floorSunk, sunk, floorCoarse);
        }
    }
    // Where the floor's images are read here, its special stones' among them
    // (E125 c); the stone a point lies on is still told by st.
    vec2 readSt = (u_hasGroundLayer == 1 && u_heightfield == 1) ? GroundLayerFloorRead(st) : st;
    // Where the eye's ray met what the layer left, not a stone (E125).
    float floorLeft = 0.0;
    float floorStoneHeight = 1.0;
    if (!isUnderLayer && u_hasGroundLayer == 1 && u_heightfield == 1 && u_hasMetallicRoughnessMap == 1 &&
        (floorLeftLevel > 0.0 || u_groundLayerFloorLeft.w > 0.0 || u_groundLayerFloorPolish.x > 0.0))
    {
        floorStoneHeight = GroundLayerFloorHeight(st, stPerPixelX, stPerPixelY, 0.0);
        // What lies at a joint's bottom is hidden by the stone before it where
        // the floor is seen low, as it is where a pixel has lost the joint.
        floorLeft = (floorLeftLevel > 0.0) ? (1.0 - floorCoarse) * smoothstep(-0.03, 0.05, floorLeftLevel - floorStoneHeight) : 0.0;
    }
    float roughness = u_roughness;
    float metallic = u_metallic;
    if (u_hasMetallicRoughnessMap == 1 && !isUnderLayer)
    {
        vec4 texel = SampleLaidOnGrad(u_metallicRoughnessMap, readSt, stPerPixelX, stPerPixelY);
        roughness = roughness * texel.g;
        metallic = metallic * texel.b;
    }
    // What the layer left on its floor is as matte as sand (E125).
    roughness = mix(roughness, 0.95, floorLeft);
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A road on the ground under the layer (E81): its asphalt and paint
    // in place of the ground's own material, on the faces that look up.
    float groundRoad = 0.0;
    vec3 groundRoadSurface = vec3(0.0);
    vec2 groundRoadSlope = vec2(0.0);
    float groundRoadShade = 0.0;
    bool isRoadMesh = u_groundRoadMesh == 1 && u_groundRoadShown == 1 && u_hasGroundLayer == 0;
    if ((u_hasGroundLayer == 1 || isRoadMesh) && u_groundRoadShown == 1)
    {
        float groundRoadRough = 1.0;
        float isUp = step(0.5, surfaceNormal.y);
        groundRoad = GroundRoadAt(vWorldPosition.xz, length(vWorldPosition - u_cameraPosition), isUnderLayer,
                                  groundRoadSurface, groundRoadSlope, groundRoadRough, groundRoadShade) * isUp;
        groundRoadShade *= isUp;
        if (isRoadMesh)
        {
            // A slab's top is the road whole, and its sides its asphalt,
            // darker toward the ground they stand on; nothing of it is in
            // the ground's shade beside the road, being the road.
            groundRoad = isUp;
            groundRoadShade = 0.0;
            if (isUp < 0.5)
            {
                groundRoad = 1.0;
                groundRoadSlope = vec2(0.0);
                groundRoadRough = u_groundRoadDash.z;
                groundRoadSurface = u_groundRoadColor * 0.6;
            }
        }
        roughness = mix(roughness, groundRoadRough, groundRoad);
        metallic = metallic * (1.0 - groundRoad);
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // What a layer on level ground leaves bare is level (E52), whatever the
    // slope drawn there: the foot of a slope up to the layer, a few
    // millimetres of it left.
    if (u_hasGroundLayer == 1 && u_groundLayerCoversSides == 1 && u_groundLayerOnLevelGround == 1)
    {
        normal = vec3(0.0, 1.0, 0.0);
    }
    // What stands painted (E61d), a mesh's alone: how much of the paint
    // reaches it, by how far it is.
    float meshPainted = 0.0;
    if (u_hasMeshPaint == 1 && u_heightfield == 0 && u_hasGroundLayer == 0)
    {
        float fromCamera = length(vWorldPosition - u_cameraPosition);
        meshPainted = 1.0 - smoothstep(0.5 * u_meshPaintReach, u_meshPaintReach, fromCamera);
    }
    if (u_hasNormalMap == 1 && !isUnderLayer)
    {
        vec3 unmappedNormal = normal;
        normal = MappedNormal(normal, readSt, positionPerPixelX, positionPerPixelY, stPerPixelX, stPerPixelY);
        // A road has none of the ground's relief; its own is below.
        normal = normalize(mix(normal, unmappedNormal, groundRoad));
        // What the layer left in the floor's joints lies level (E125).
        normal = normalize(mix(normal, unmappedNormal, floorLeft));
        // Its photograph's relief given way to the paint (E61d).
        if (meshPainted > 0.0)
        {
            normal = normalize(mix(normal, surfaceNormal, u_meshPaintFlatten * meshPainted));
        }
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A material's micro detail (materials.md M2): a relief of its own grain
    // in the object's frame, so it goes with what moves, at its size in
    // metres, a brushed one drawn out along the object's X; laid on the
    // normal by the screen's derivatives (Mikkelsen's surface gradient),
    // and seen only where a grain spans a few pixels, so it never shimmers.
    if (u_detailKind != 0 && u_detailStrength > 0.0 && u_heightfield == 0 && u_hasGroundLayer == 0)
    {
        vec3 objectPerPixelX = dFdx(vObjectPosition);
        vec3 objectPerPixelY = dFdy(vObjectPosition);
        float pixelMetres = max(length(positionPerPixelX), length(positionPerPixelY));
        float objectScale = (length(positionPerPixelX) + length(positionPerPixelY)) /
                            max(length(objectPerPixelX) + length(objectPerPixelY), 1e-8);
        float detailSeen = smoothstep(2.0, 5.0, u_detailMetres / max(pixelMetres, 1e-7));
        if (detailSeen > 0.0)
        {
            vec3 grainPlace = vObjectPosition * objectScale / u_detailMetres;
            if (u_detailKind == 2)
            {
                grainPlace.x *= 0.08;
            }
            float height = u_detailStrength * detailSeen * u_detailMetres *
                           (WeatherNoise(grainPlace) + 0.5 * WeatherNoise(grainPlace * 2.17 + vec3(5.3)));
            float heightPerPixelX = dFdx(height);
            float heightPerPixelY = dFdy(height);
            vec3 acrossY = cross(positionPerPixelY, normal);
            vec3 acrossX = cross(normal, positionPerPixelX);
            float determinant = dot(positionPerPixelX, acrossY);
            vec3 gradient = sign(determinant) * (heightPerPixelX * acrossY + heightPerPixelY * acrossX);
            normal = normalize(abs(determinant) * normal - gradient);
        }
    }
    // A road's own relief (E81 c): its surface's slope in the normal, so the
    // sun lights and shades its stones, its cracks, its paint and its edge.
    if (groundRoad > 0.0)
    {
        normal = normalize(normal + groundRoad * vec3(-groundRoadSlope.x, 0.0, -groundRoadSlope.y));
    }
    // A mesh drawn as the road takes its colour here, where the ground
    // takes the road's under its layer.
    if (u_hasGroundLayer == 1)
    {
        vec3 faceNormal = surfaceNormal;
        // Thin, near its round edge (E57), the layer's shape is its own.
        if (groundThin > 0.0)
        {
            vec3 ownShape = normalize(vec3(-groundThinSlope.x, 1.0, -groundThinSlope.y));
            faceNormal = normalize(mix(surfaceNormal, ownShape, groundThin));
        }
        normal = normalize(mix(normal, faceNormal, groundWhole) + groundLip * vec3(-groundSlope.x, 0.0, -groundSlope.y));
        // The ground's own shape, before its ripples and its pressed marks:
        // what the layer's slope light softens or sharpens (E34).
        groundShapeNormal = normal;
        // A mark is fresh sand (E19b): no ripples, darker, its grain calmer.
        // Pressed (E19e) it is pressed smooth as well, a fifth of the depth
        // smoothing it whole, its floor darker, and its slope lights it as
        // the groove it is.
        // Raised (E91) it is the sand a tyre pushed out, as smooth and not
        // darker.
        float smoothed = max(groundMark, smoothstep(0.0, 0.2, abs(groundPressed)));
        // A slip face is smooth (E36): no ripples where the ground's shape
        // is steeper than the layer's smooth slope, and (E62) its way
        // downhill lies near the wind's, so a windward face keeps them.
        // Where none are drawn, none are worked out (E48). Their troughs
        // lose their share of the fill light (E48's relief), and their own
        // turn toward the sun is kept apart, for the sun's share below.
        float steepShare = 1.0 - smoothstep(u_groundLayerSmoothSteeper, u_groundLayerSmoothFrom, groundShapeNormal.y);
        if (steepShare > 0.0)
        {
            float downhillLength = length(groundShapeNormal.xz);
            float facing = (downhillLength > 1.0e-4) ? dot(groundShapeNormal.xz / downhillLength, u_groundLayerRippleWind)
                                                     : -1.0;
            steepShare *= smoothstep(u_groundLayerSmoothLeeFrom, u_groundLayerSmoothLeeWhole, facing);
        }
        // A crumb (E106) has none of the layer's ripples, nor its lip.
        float laid = groundCover - groundCrumb;
        float rippled = laid * (1.0 - smoothed) * (1.0 - steepShare);
        // A heightfield's fine ground read exactly (E58) that stands steeper
        // than 35 degrees, and all of it by 45, is smooth (E58's E7b): no
        // ripples, which a bank that is the layer's lip keeps whatever its
        // slope, its shape under it being level; and none of the grain
        // below. No dune is drawn that steep, and no sand stands steeper
        // than 35 degrees but where it is cut or about to slide.
        float fineSmooth = fineExact * smoothstep(0.7002, 1.0, fineSlope);
        if (fineSmooth > 0.0)
        {
            rippled *= 1.0 - fineSmooth;
        }
        // What of the large set is left on a slip face in the shade
        // (GroundLayerLook's `shadeRipples`).
        float shadeRippled = (u_groundLayerShadeRipples > 0.0)
                                 ? 0.5 * laid * (1.0 - smoothed) * steepShare * (1.0 - fineSmooth)
                                 : 0.0;
        vec2 ripple = vec2(0.0);
        if (rippled + shadeRippled > 0.0)
        {
            vec2 rippleTone;
            float smallSunk;
            vec3 ripples = GroundLayerRipples(vWorldPosition.xz, length(vWorldPosition - u_cameraPosition),
                                              positionPerPixelX.xz, positionPerPixelY.xz, groundRippleCrest,
                                              rippleTone, groundLargeSlope, smallSunk);
            groundShadeSlope = groundLargeSlope * (rippled + shadeRippled);
            groundLargeSlope *= rippled;
            ripple = rippled * ripples.xy;
            groundRippleFill = mix(1.0, ripples.z, rippled);
            // The small ripples' own slope and how far down one of their
            // troughs the point is, the grain's and the large set's aside
            // (E77): their shade's hue is read off them.
            groundRippleSlope = ripple - groundLargeSlope;
            groundRippleSunk = rippled * smallSunk;
            groundRippleCrest.y *= rippled;
            // Where they are too fine to draw they are drawn as their tone
            // (E62), so the sand keeps their light to the horizon.
            if (rippled > 0.0 && rippleTone.x + rippleTone.y > 0.0)
            {
                vec2 tone = GroundLayerRippleTone(groundShapeNormal, GroundLayerSunShare(groundShapeNormal),
                                                  rippleTone);
                groundRippleToneSun = rippled * tone.x;
                groundRippleFill *= mix(1.0, tone.y, rippled);
            }
        }
        // Its lip (E57) is lit as its ripples are, by its own slope, held
        // to the layer beside it where the sun's share is worked out below;
        // its foot with less of the fill light.
        ripple += laid * groundLipSlope;
        groundRippleFill *= 1.0 - laid * groundLipCrease;
        // A crumb's dome (E106).
        ripple += groundCrumbSlope;
        // A mark's loose sand lies in lumps (E54), but where it is pressed
        // smooth; their slope lights them as the ripples' does, so a lump's
        // face to the sun is no paler than the ripples' are.
        // Where the layer flows (E56): at the spots the game named, on a face
        // steep enough to run down, and the way down it. The way is the
        // ground's broad shape's, a heightfield's read off its samples a
        // sample either side: the grain is read where it was before it ran
        // here, as far back as it runs in a period, so a way that differs
        // from one pixel to the next, as the normal of a face that is
        // sliding does, reads every pixel's grain from somewhere else, and
        // the face boils instead of running. Where the broad shape has no
        // way down to speak of (the bottom of a cut, a heap's top) nothing
        // runs.
        float flowing = 0.0;
        vec2 flowWay = vec2(0.0);
        if (u_groundLayerFlowCount > 0)
        {
            float steep = 1.0 - smoothstep(u_groundLayerFlowSlope.x, u_groundLayerFlowSlope.y, groundShapeNormal.y);
            if (steep > 0.0)
            {
                vec2 fall = groundShapeNormal.xz;
                if (u_heightfield == 1)
                {
                    vec2 across = vec2(u_heightfieldSampleMetres, 0.0);
                    fall = vec2(HeightfieldSampleValue(vWorldPosition.xz - across) -
                                    HeightfieldSampleValue(vWorldPosition.xz + across),
                                HeightfieldSampleValue(vWorldPosition.xz - across.yx) -
                                    HeightfieldSampleValue(vWorldPosition.xz + across.yx)) *
                           (u_heightfieldRange / (2.0 * u_heightfieldSampleMetres));
                }
                float lying = length(fall);
                float sure = smoothstep(0.08, 0.25, lying);
                if (sure > 0.0)
                {
                    flowing = steep * sure * groundCover * GroundLayerFlowAt(vWorldPosition.xz);
                    flowWay = fall / lying;
                }
            }
        }
        groundFlowing = flowing;
        groundFlowWay = flowWay;
        float lumpy = groundMark * (1.0 - smoothstep(0.0, 0.2, abs(groundPressed))) * (1.0 - flowing);
        if (lumpy > 0.0)
        {
            ripple += lumpy * GroundLayerLumps(vWorldPosition.xz, groundMetresPerPixel);
        }
        // And all of it is rough at the size of a pixel (E54), pressed
        // smooth in a track: its grains' slopes lit as the ripples' are, the
        // hollows between them with less of the fill light. Where it flows,
        // that grain runs down the face (E56). Where a heightfield's fine
        // ground read exactly stands steeper than 35 degrees it fades, and
        // by 45 it is smooth (`fineSmooth`, E58's E7b): the grain is laid
        // flat, so down so steep a face each tooth is drawn out into a dark
        // streak, and a face turned from the sun, held near the least its
        // light may be, has its pixels lifted off it one by one.
        // And it fades where a pixel spans the ground over four times as
        // far one way as the other, gone by ten (E72). Its lattice is sized
        // to the shorter span (E88: sized to the longer, far grain grew),
        // and taken down by the stretch's root, as averaging would.
        vec2 groundSpanX = positionPerPixelX.xz;
        vec2 groundSpanY = positionPerPixelY.xz;
        float groundLong = max(dot(groundSpanX, groundSpanX), dot(groundSpanY, groundSpanY));
        float groundArea = max(abs(groundSpanX.x * groundSpanY.y - groundSpanX.y * groundSpanY.x), 1.0e-12);
        float groundStretch = groundLong / groundArea;
        vec4 grainHere = GroundLayerGrainAt(vWorldPosition.xz, groundArea * inversesqrt(max(groundLong, 1.0e-12)),
                                            length(vWorldPosition.xz - u_cameraPosition.xz), flowWay, flowing);
        float grainRound = (1.0 - smoothstep(4.0, 10.0, groundStretch)) * inversesqrt(max(groundStretch, 1.0));
        grainHere = vec4(grainHere.xyz * grainRound, mix(1.0, grainHere.w, grainRound));
        vec3 grains = groundCover * (1.0 - smoothstep(0.0, 0.2, abs(groundPressed))) * grainHere.xyz;
        if (fineSmooth > 0.0)
        {
            grains *= 1.0 - fineSmooth;
        }
        ripple += grains.xy;
        groundRippleFill *= 1.0 - min(grains.z, 0.6);
        // Its grains in the world (E62c): lit as the ripples are, the
        // hollows between them with less of the fill light, each of its own
        // tone; flat where it is pressed or a fine bank too steep, and run
        // down the face where it flows.
        vec3 worldTone;
        vec3 worldGrains = GroundLayerWorldGrainsFlowing(vWorldPosition.xz, groundMetresPerPixel, flowWay, flowing,
                                                         worldTone);
        float worldShare = groundCover * (1.0 - smoothstep(0.0, 0.2, abs(groundPressed))) * (1.0 - fineSmooth);
        ripple += worldShare * worldGrains.xy;
        groundRippleFill *= 1.0 - worldShare * worldGrains.z;
        worldTone = mix(vec3(1.0), worldTone, worldShare);
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(        // Its pebbles (E64b), where it has not been worked and does not
        // flow: lit as domes by their slopes, the ground round their feet
        // with less of the fill light, their shadows taking the sun.
        vec2 pebbleSlope;
        float pebbleShadow;
        float pebbleFoot;
        vec4 pebble = GroundLayerPebbleAt(vWorldPosition.xz, groundMetresPerPixel, pebbleSlope, pebbleShadow,
                                          pebbleFoot);
        float pebbleShare = (laid - groundMark) * (1.0 - fineSmooth) * (1.0 - flowing);
        if (pebbleShare > 0.0)
        {
            ripple += pebbleShare * pebbleSlope;
            groundRippleFill *= 1.0 - pebbleShare * pebbleFoot;
            groundPebbleShadow = pebbleShare * pebbleShadow;
        }
        vec3 unrippled = normalize(normal + vec3(groundPressedSlope.x, 0.0, groundPressedSlope.y));
        // The lip's own share of that turn (E57), where it has one: the
        // ground with every slope but the lip's against the ground with
        // them all.
        vec2 lipSlope = laid * groundLipSlope;
        vec3 unlipped = normalize(normal + vec3(groundPressedSlope.x - ripple.x + lipSlope.x, 0.0,
                                                groundPressedSlope.y - ripple.y + lipSlope.y));
        normal = normalize(normal + vec3(groundPressedSlope.x - ripple.x, 0.0, groundPressedSlope.y - ripple.y));
        groundRippleTurn = dot(normal, u_sunDirection) - dot(unrippled, u_sunDirection);
        groundUnlippedNormal = normal;
        if (dot(lipSlope, lipSlope) > 0.0)
        {
            groundLipTurn = dot(normal, u_sunDirection) - dot(unlipped, u_sunDirection);
            groundUnlippedTurn = dot(unlipped, u_sunDirection) - dot(unrippled, u_sunDirection);
            groundUnlippedNormal = unlipped;
        }
        // A mark's shade is its fresh sand's: whole while half of it is
        // fresh, as every mark is whose layer does not dry, and gone as it
        // dries.
        float freshShade = groundMark * clamp(2.0 * groundFresh, 0.0, 1.0);
        float grain = mix(GroundLayerGrain(vWorldPosition.xz), 1.0, u_groundLayerMarkSmoothing * smoothed) *
                      (1.0 - u_groundLayerMarkShade * freshShade) * (1.0 - u_groundLayerPressedShade * max(groundPressed, 0.0));
        if (groundSide > 0.0)
        {
            // A side's grain is read across it, by which way it faces, not
            // down onto it, where a wall's height is a point (E19d); only
            // where there is a side, which is little of the ground, so its
            // spans are the ones taken above, where every pixel runs.
            vec3 cellsPerPixel = (abs(positionPerPixelX) + abs(positionPerPixelY)) / u_groundLayerGrainMetres;
            vec2 facingAcross = abs(surfaceNormal.xz) + vec2(0.0001);
            float acrossX = GroundLayerGrainOf(vWorldPosition.zy / u_groundLayerGrainMetres,
                                               max(cellsPerPixel.z, cellsPerPixel.y));
            float acrossZ = GroundLayerGrainOf(vWorldPosition.xy / u_groundLayerGrainMetres,
                                               max(cellsPerPixel.x, cellsPerPixel.y));
            float sideGrain = (facingAcross.x * acrossX + facingAcross.y * acrossZ) / (facingAcross.x + facingAcross.y);
            grain = mix(grain, sideGrain, groundSide / groundWhole);
        }
        // Its speckle (E54), read from above on a side too, where it runs
        // down the face in streaks, as sand that slid down one leaves it;
        // run down the face with its streaks where it flows (E56).
        grain *= grainHere.w;
        groundSurface = GroundLayerColorAt(vWorldPosition) * grain * worldTone;
        // A crumb (E106) a little lighter or darker than the layer.
        if (groundCrumb > 0.0)
        {
            groundSurface *= mix(1.0, groundCrumbTone, clamp(groundCrumb / max(groundWhole, 0.0001), 0.0, 1.0));
        }
        // Its stones (E64a), of their own colour, lying on the layer where
        // it has not been worked: none on a mark, and running down the face
        // where it flows.
        vec4 stones = GroundLayerStonesFlowing(vWorldPosition.xz, groundMetresPerPixel, flowWay, flowing);
        if (stones.a > 0.0)
        {
            float stoneShare = (laid - groundMark) * (1.0 - fineSmooth) * stones.a;
            groundSurface = mix(groundSurface, stones.rgb, clamp(stoneShare, 0.0, 1.0));
        }
        if (pebbleShare > 0.0 && pebble.a > 0.0)
        {
            groundSurface = mix(groundSurface, pebble.rgb, clamp(pebbleShare * pebble.a, 0.0, 1.0));
        }
        // Its contour lines (E66b), drawn over the sand and its stones alike.
        groundSurface *= GroundLayerContours(vWorldPosition);
        // Wet (E45): its colour taken toward its wet colour, channel by
        // channel, as far as it is wet there.
        if (u_groundLayerWetness > 0.0)
        {
            groundWet = min(groundWhole, 1.0) * GroundLayerWetAt(vWorldPosition.xz, groundMetresPerPixel,
                                                                 groundRippleCrest);
            groundSurface = groundSurface * mix(vec3(1.0), u_groundLayerWetShade, groundWet);
        }
        // Beneath (E119): where it was cut or laid anew, by how far its marks
        // say the ground changed there, the colour under its dry crust; on its
        // steep faces too, where the change read between the marks is the
        // wall's own height under the ground as it stood, so a cut's wall is
        // dry at its top. None where it is wet, which is its wet colour then.
        // A wall is taller than a whole mark says, and is a mark's width or
        // less across: down a fine ground's steep face the change read counts
        // for more, so that only the wall's rim is its crust. On a layer whose
        // marks dry only what is still fresh of that change counts: the crust
        // thickens until all of it is dry, however deep it was dug.
        if (u_groundLayerDeep.x > 0.0 && groundFresh > 0.0)
        {
            float freshMetres = groundFresh * u_groundLayerDeep.w * (1.0 + 2.5 * fineSmooth);
            float deepShare = smoothstep(u_groundLayerDeep.y, u_groundLayerDeep.y + u_groundLayerDeep.z, freshMetres);
            float deep = u_groundLayerDeep.x * deepShare;
            // Deeper still, the farther it was dug under the ground as made:
            // on from that colour to the second, slower and slower, so it is
            // whole with no line where.
            vec3 deeperShade = vec3(1.0);
            if (u_groundLayerDeeper > 0.0)
            {
                float dugShare = clamp((1.0 - sqrt(clamp(1.0 - groundDug, 0.0, 1.0))) / u_groundLayerDeeper, 0.0, 1.0);
                dugShare *= 2.0 - dugShare;
                deep *= 1.0 - dugShare;
                deeperShade = pow(u_groundLayerDeeperShade, vec3(deepShare * dugShare));
            }
            groundSurface *= mix(pow(u_groundLayerDeepShade, vec3(deep)) * deeperShade, vec3(1.0),
                                 clamp(groundWet, 0.0, 1.0));
        }
        // And its strata there, from under its crust: whole on a steep face,
        // fainter as the cut lies level, and none where it is pressed.
        if (u_groundLayerStrata.x > 0.0 && groundChanged > 0.0)
        {
            float cutShare = smoothstep(0.2, 0.7, groundChanged * (1.0 + 1.5 * fineSmooth)) *
                             (1.0 - smoothstep(0.0, 0.2, abs(groundPressed)));
            if (cutShare > 0.0)
            {
                float steepness = max(fineSlope, length(surfaceNormal.xz) / max(surfaceNormal.y, 0.05));
                float strength = u_groundLayerStrata.x * cutShare *
                                 mix(u_groundLayerStrata.w, 1.0, smoothstep(0.35, 0.9, steepness));
                // A pale one is greyer and a dark one redder, as sand is.
                groundSurface *= max(vec3(0.0), 1.0 + strength * GroundLayerStrataAt(groundPlace, groundRisePerPixel) *
                                                          vec3(0.85, 1.0, 1.2));
            }
        }
        roughness = mix(roughness, u_groundLayerRoughness, groundWhole);
        metallic = metallic * (1.0 - groundWhole);
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    float facingSun = max(dot(normal, u_sunDirection), 0.0);
    float diffuse = facingSun;
    // How much of it a rough layer gives back this way. Kept apart from the
    // share itself, which says where the light ends, its edge's colour and the
    // layer's shade with it: those do not move as the eye does.
    float groundRoughLight = 1.0;
    // Where a ground layer lies, its own share of the sun (E34): the turn of
    // the ground's shape counted as the layer says, level ground as lit as
    // before, and its ripples' and marks' slopes added whole, so they keep
    // the light they are drawn by; but of the ripples' faces turned toward
    // the sun only the layer's highlight share (E48), so where level sand is
    // already at the top of the screen a crest's face does not burn out pale.
    if (u_hasGroundLayer == 1 && groundWhole > 0.0)
    {
        float detail = dot(normal, u_sunDirection) - dot(groundShapeNormal, u_sunDirection) -
                       (1.0 - u_groundLayerRippleHighlight) * max(groundRippleTurn, 0.0) + groundRippleToneSun;
        float shapeShare = GroundLayerSunShare(groundShapeNormal);
        float layerShare = clamp(shapeShare + detail, 0.0, 1.0);
        // A ripple's or a grain's face turned from the sun keeps half the
        // sun its ground has (E76): it is a few millimetres high and stands
        // in the light the sand round it throws back, not in a wall's
        // shade. Losing all of it, every lee was a hard black line under an
        // afternoon's sun, and a field of ripples a black hatching.
        layerShare = max(layerShare, 0.5 * shapeShare);
        // Its lip (E57) is lit against the layer beside it, as it would be
        // with no lip. Its face turned from the sun loses no more of the sun
        // than the lip's shade says: a bank a few centimetres high stands in
        // the light the ground beside it throws back, not in a wall's shade.
        // And its face turned to the sun gains no more than three tenths:
        // under a low sun a face that looks at it is many times as bright as
        // level ground, and the lip would be a glowing line round every edge.
        if (groundLipTurn != 0.0)
        {
            float unlippedDetail = dot(groundUnlippedNormal, u_sunDirection) - dot(groundShapeNormal, u_sunDirection) -
                                   (1.0 - u_groundLayerRippleHighlight) * max(groundUnlippedTurn, 0.0);
            float unlippedShare = clamp(GroundLayerSunShare(groundShapeNormal) + unlippedDetail, 0.0, 1.0);
            // Where the lip is a heightfield's bank (E58) the hold is the
            // bank's own.
            float lipLoses = mix(u_groundLayerLipShade, u_heightfieldFineBankLight.z, fineShare);
            float lipTakes = (u_heightfieldFineBankLight.w < 0.0) ? 1.0e6 : 1.0 + u_heightfieldFineBankLight.w;
            layerShare = clamp(layerShare, (1.0 - lipLoses) * unlippedShare, mix(1.3, lipTakes, fineShare) * unlippedShare);
        }
        diffuse = mix(diffuse, layerShare, groundWhole);
        if (u_groundLayerDiffuseRoughness > 0.0)
        {
            groundRoughLight = mix(1.0, GroundLayerRoughLight(groundShapeNormal, viewDirection), groundWhole);
        }
    }
    // A face turned away from the sun gets none of it anyway, so only the faces
    // it reaches pay for the lookup. The shadow takes away the sun, never the
    // ambient: a shadowed face reads as the same face in the shade. A cloud's
    // shadow (E35) is the same, looked up by every pixel, as its filter needs.
    // Dust between the sun and the point takes of it as a cloud does (E121).
    float cloudLight = CloudLight(vWorldPosition) * DustSunShare(vWorldPosition);
    // A heightfield's fine ground in its own shadow (E58): no darker than the
    // cascades have it already, where they reach it at all. A cloud's shadow
    // and a lip's are other light lost, and dim it as they dim the rest: were
    // the lesser taken with the cloud's in it, a bank's shadow under a cloud
    // would be the cloud's and no darker.
    float fineSun = mix(1.0, fineSunlit, u_heightfieldFineBankLight.x);
    // And in a heightfield's far shadow (TerrainShadow, graphics-quality.md
    // M3), a dune's or a ridge's past what the cascades take in: the lesser
    // of the two, since near the camera both know the same shadow.
    float terrainSun = TerrainSunVisibility(vWorldPosition);
    g_groundSun = terrainSun * cloudLight;
    g_shadowTurn = ShadowTurnAt(gl_FragCoord.xy);
    float visibility = (diffuse > 0.0)
                           ? min(min(SunVisibility(vWorldPosition, normal), terrainSun), fineSun) * cloudLight
                           : fineSun;
    // How near a shadow's edge the point is, for a ground layer's painted one:
    // what stands or a dune blocks of the disk about it.
    float groundShadowAbout = (diffuse > 0.0) ? max(g_shadowAbout, 1.0 - terrainSun) : 0.0;
    // And how far that is the ground's own shadow, a dune's, and not what
    // stands: within half a metre's fall of the sun's line over it.
    float groundShadowOwn = 1.0 - smoothstep(0.0, 0.5 * max(u_sunDirection.y, 0.05), g_terrainClear);
    // The bare ground in a ground layer's lip's shadow (E57).
    visibility *= 1.0 - groundLipShadow * (1.0 - min(groundCover + groundSide, 1.0));
    // A pebble's shadow on the layer beside it (E64b).
    visibility *= 1.0 - groundPebbleShadow;
    // A crumb's on the bare ground beside it (E106).
    visibility *= 1.0 - groundCrumbShadow;
    // The floor's relief in its own shadow (E123): from where the eye's ray
    // met it, up toward the sun through the same height, the more of the
    // stone above the ray, the less of the sun, softened toward the top.
    float floorBare = (u_hasGroundLayer == 1 && u_heightfield == 1)
                          ? (1.0 - min(groundCover + groundSide, 1.0)) * (1.0 - groundRoad)
                          : 0.0;
    // The floor's own sun (E123 b), more or less of it than the scene's.
    visibility *= mix(1.0, u_groundLayerFloorLight.y, floorBare);
    if (floorReliefDepth > 0.0 && u_groundLayerFloorRelief.z > 0.0 && u_sunDirection.y > 0.02 && floorBare > 0.0)
    {
        vec2 shiftPerRise = floorStPerMetre * (u_sunDirection.xz / max(u_sunDirection.y, 0.05));
        float blocked = 0.0;
        for (int sunStep = 1; sunStep <= 16; sunStep++)
        {
            float risen = floorReliefDepth * float(sunStep) / 16.0;
            float surface = floorReliefMost * (1.0 - GroundLayerFloorHeight(st + shiftPerRise * risen, stPerPixelX,
                                                                            stPerPixelY, floorLeftLevel));
            float above = (floorReliefDepth - risen) - surface;
            blocked = max(blocked, above / (0.2 * floorReliefMost) * (1.0 - float(sunStep) / 17.0));
        }
        visibility *= 1.0 - u_groundLayerFloorRelief.z * (1.0 - floorCoarse) * floorBare * clamp(blocked, 0.0, 1.0);
    }
    // Past where the ray reaches a joint, its share of the pixel in shadow: a
    // joint is about as wide as it is deep, so a sun under 45 degrees leaves
    // all of it dark and a higher one the less.
    if (floorCoarse > 0.0 && floorSunk > 0.0 && u_sunDirection.y > 0.02)
    {
        float leaning = clamp(length(u_sunDirection.xz) / u_sunDirection.y, 0.0, 1.0);
        visibility *= 1.0 - u_groundLayerFloorRelief.z * floorCoarse * floorBare * leaning * floorSunk;
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A ground layer's lines (E55), painted on whatever the ground is there,
    // the layer or the bare ground, and gone on a face too steep to stand on.
    float groundLine = 0.0;
    float groundLineFill = 0.0;
    if (u_hasGroundLayer == 1 && u_groundLinesShown == 1)
    {
        float shown = smoothstep(0.35, 0.6, surfaceNormal.y);
        if (u_groundLinesReach > 0.0)
        {
            float fromCamera = length(vWorldPosition.xz - u_cameraPosition.xz);
            shown = shown * (1.0 - smoothstep(0.75 * u_groundLinesReach, u_groundLinesReach, fromCamera));
        }
        groundLine = shown * GroundLinesAt(vWorldPosition.xz, max(fwidth(vWorldPosition.xz), vec2(0.00001)),
                                           u_groundLinesSoft, groundLineFill);
        groundLineFill = shown * groundLineFill;
    }
    // The fill (Sands E27): the same from every side, unless the scene names
    // the ground's colour; then the sky's from above and the sunlit ground's
    // from below, each as far as the face looks up or down.
    vec3 fill = u_ambient;
    if (u_hasBounce == 1)
    {
        fill = mix(GroundBounce(), u_ambient, 0.5 + 0.5 * normal.y);
    }
    fill = CubeFill(normal, fill, u_ambient);
    // What stands (E107), every mesh but the ground: not a heightfield, not
    // under a ground layer, not drawn as the road. Its fill its own strength,
    // so its shade is lifted while the ground's light stays as it is tuned.
    bool standing = u_heightfield == 0 && u_hasGroundLayer == 0 && !isRoadMesh;
    if (standing)
    {
        fill = fill * u_standingFill;
    }
    // The sunlit ground's light on it, by how far the face looks down, and as
    // the far shadow and the clouds over the place leave the ground its sun.
    vec3 bounced = vec3(0.0);
    if (standing && u_standingBounce.r + u_standingBounce.g + u_standingBounce.b > 0.0)
    {
        bounced = u_standingBounce * (g_groundSun * GroundSentUp(vWorldPosition, normal));
    }
    // A ground layer's ripples (E48): less of it down their troughs, so they
    // stand up in a shadow as well as in the sun.
    fill = fill * groundRippleFill;
    // The floor's joints and hollows take less of the fill (E123), by how
    // deep the eye's ray met them.
    // And its own share of the fill (E123 b).
    fill = fill * mix(1.0, u_groundLayerFloorLight.x, floorBare);
    if (floorSunk > 0.0 && u_groundLayerFloorRelief.w > 0.0)
    {
        fill = fill * (1.0 - u_groundLayerFloorRelief.w * floorBare * smoothstep(0.0, 1.0, floorSunk));
    }
    // A file's occlusion map (M5): its red takes the fill in its creases.
    if (u_hasOcclusionMap == 1)
    {
        float creased = mix(1.0, texture(u_occlusionMap, st).r, u_occlusionStrength);
        fill = fill * creased;
        bounced = bounced * creased;
    }
    fill = fill + bounced;
    // A road (E81 g): the fill at its own brightness with a share of its
    // colour, so grey asphalt is not the sky's blue under a low sun.
    // Only where the road is seen: under a layer's sand it is the sand's
    // light, which keeps the sky's colour as all sand does.
    float roadUntinted = groundRoad * (1.0 - u_groundRoadSkyTint) * ((u_hasGroundLayer == 1) ? 1.0 - groundWhole : 1.0);
    // And the bare floor, by its own share.
    roadUntinted = max(roadUntinted, floorBare * (1.0 - u_groundLayerFloorSkyTint));
    fill = mix(fill, vec3(dot(fill, vec3(0.2126, 0.7152, 0.0722))), roadUntinted);
    // The sun's colour where its light ends (E27): toward the edge's colour
    // over the first u_sunEdgeWidth of its lit share, so the turn of a face
    // away from it and a shadow's penumbra take that colour alike.
    vec3 sunColor = u_sunColor;
    if (u_hasSunEdge == 1)
    {
        sunColor = u_sunColor * mix(u_sunEdgeColor, vec3(1.0), smoothstep(0.0, u_sunEdgeWidth, diffuse * visibility));
    }
    vec3 light = fill + kSunStrength * diffuse * groundRoughLight * visibility * u_sunIntensity * sunColor;
    // Cel (E28): the sun's lit share stepped softly at an edge, so light and
    // shade are bands, as a toon's are, mixed in by its amount. The lit band
    // is as bright as level ground is lit, which is what the camera meters,
    // so a step does not light every face as if it faced the sun.
    // A heightfield is not stepped (E68): the ground is not something that
    // stands, and its light is a ground layer's own, its ripples' and its
    // grains' with it. Stepped, each ripple's face fell to one side of an
    // edge or the other, so the sand was dark flecks all over, a soft
    // shadow's edge on it broke up along the ripples, and a dune's turn from
    // the sun was a jagged band. Nor is a mesh drawn as the road (E81 g):
    // it is ground, lit as the ground beside it is, and a low sun's share
    // on a level face is under the first band's edge, which left it with no
    // sun and no relief.
    if (u_hasCel == 1 && u_heightfield == 0 && !isRoadMesh)
    {
        float share = diffuse * visibility;
        float stepped = smoothstep(u_celEdge - 0.5 * u_celWidth, u_celEdge + 0.5 * u_celWidth, share) *
                        max(u_sunDirection.y, 0.0);
        // A cel material (E67): the face's own lit share in so many flat
        // bands, the first at the edge and the rest evenly above it, each
        // the next level of the share, so a face turned to a low sun keeps
        // its light and the bands follow the shape as the light does.
        if (u_celBands > 0)
        {
            float bands = float(u_celBands);
            float rise = (1.0 - u_celEdge) / bands;
            stepped = 0.0;
            for (int band = 0; band < 4; band++)
            {
                if (band < u_celBands)
                {
                    float at = u_celEdge + float(band) * rise;
                    stepped += smoothstep(at - 0.5 * u_celWidth, at + 0.5 * u_celWidth, share);
                }
            }
            stepped = stepped / bands;
        }
        // What is held before the camera is not stepped (E70): a cel's
        // bands say a shape at a distance, and on a hand or a tool that
        // fills a quarter of the picture they are blotches. None of the
        // step within u_celNear metres, all of it from 2.4 times as far.
        float celFar = (u_celNear > 0.0)
                           ? smoothstep(u_celNear, 2.4 * u_celNear, length(vWorldPosition - u_cameraPosition))
                           : 1.0;
        light = fill + kSunStrength * mix(share, stepped, u_celAmount * celFar) * u_sunIntensity * sunColor;
    }
    // The light through a ramp of designed colours (E61b): the light on the
    // face, its fill and its sun, tinted by where the sun's lit share falls
    // against level ground's in the sun (1, at any hour), the shade's hue
    // where none reaches, the turn's at the edge, the lit's past it, each at
    // the light's own luminance.
    // How far the face is in the ramp's shade, for its grain (E66d): all of
    // it where no sun reaches, none past the ramp's soft edge.
    float rampShade = 0.0;
    if (u_hasLightRamp == 1)
    {
        float lightShare = clamp(diffuse * visibility / max(u_sunDirection.y, 0.1), 0.0, 1.0);
        rampShade = 1.0 - smoothstep(0.0, u_lightRampEdge + u_lightRampSoftness, lightShare);
        vec3 ramp = (lightShare < u_lightRampEdge)
                        ? mix(u_lightRampShade, u_lightRampTurn,
                              smoothstep(0.0, max(u_lightRampEdge, 1e-4), lightShare))
                        : mix(u_lightRampTurn, u_lightRampLit,
                              smoothstep(u_lightRampEdge, u_lightRampEdge + u_lightRampSoftness, lightShare));
        light = light * mix(vec3(1.0), ramp, u_lightRampAmount);
    }

    // The colour MULTIPLIES the texture rather than replacing it, so an entity
    // that names one reads white as "as authored" and anything else as a tint.
    // Both are decoded before they meet, so the product is one of reflectances
    // rather than of their encodings.
    vec3 surface = DecodeSrgb(u_color.rgb);
    float alpha = u_color.a;
    float cutoutCoverage = 1.0;
    if (u_hasTexture == 1 && !(isUnderLayer && u_opaqueTexture == 1))
    {
        vec4 texel = SampleLaidOnGrad(u_texture, readSt, stPerPixelX, stPerPixelY);
        vec3 texelColor = DecodeSrgb(texel.rgb);
        // Painted (E61d): the texture drawn toward its mean round the point,
        // the mip three finer levels coarser than the one the pixel reads
        // (eight texels' worth either way), so its photograph's detail gives
        // way to the paint and an atlas's other islands stay their own.
        if (meshPainted > 0.0)
        {
            vec2 texelsPerPixelX = stPerPixelX * vec2(textureSize(u_texture, 0));
            vec2 texelsPerPixelY = stPerPixelY * vec2(textureSize(u_texture, 0));
            float readLevel = 0.5 * log2(max(max(dot(texelsPerPixelX, texelsPerPixelX),
                                                 dot(texelsPerPixelY, texelsPerPixelY)), 1e-8));
            vec3 meanColor = DecodeSrgb(textureLod(u_texture, readSt, max(readLevel, 0.0) + 3.0).rgb);
            texelColor = mix(texelColor, meanColor, u_meshPaintFlatten * meshPainted);
        }
        surface = surface * texelColor;
        alpha = (u_opaqueTexture == 1) ? alpha : alpha * texel.a;
        // A cutout (M5): what is under its alpha is not there, and the rest
        // is whole, by the samples it covers (alpha to coverage, which the
        // CPU turns on for such a part): its alpha made a sharp step a pixel
        // wide at the cutoff. Not by discard: a program that may discard
        // keeps the GPU from testing depth before shading for every draw it
        // makes, which cost Sands' camp a third more of its frame.
        if (u_alphaCutoff >= 0.0)
        {
            cutoutCoverage = clamp((texel.a - u_alphaCutoff) / max(fwidth(texel.a), 1e-4) + 0.5, 0.0, 1.0);
            alpha = u_color.a;
        }
    }
    // A brush's strokes laid on in the world (E61d), gone where a stroke is
    // under a few pixels wide, so nothing shimmers.
    if (meshPainted > 0.0 && u_meshPaintStrokes > 0.0)
    {
        float pixelMetres = sqrt(max(dot(positionPerPixelX, positionPerPixelX), dot(positionPerPixelY, positionPerPixelY)));
        float strokeSeen = smoothstep(1.5, 4.0, u_meshPaintStrokeMetres / max(pixelMetres, 1e-5));
        float stroke = MeshPaintStroke(vWorldPosition, surfaceNormal) * 2.0 - 1.0;
        surface = surface * (1.0 + u_meshPaintStrokes * stroke * strokeSeen * meshPainted);
    }
    if (u_instanced == 1)
    {
        surface = surface * DecodeSrgb(vInstanceTint);
    }
    else if (u_jointTinted == 1)
    {
        // What tints a frosted part is in it.
        float seenIn = (u_behindBlur > 0.0) ? SeenInFrost(dot(surfaceNormal, viewDirection)) : 1.0;
        surface = surface * mix(vec3(1.0), vInstanceTint, seenIn);
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // The floor's variety (sands-engine.md E125), on the bare floor under a
    // layer: each stone its own tone, a little warmer or cooler, and a few
    // laid later, paler; the floor paler where the sun bleached it and
    // deeper where it did not, in patches over the world; and what the layer
    // left, as dust over the stones, thicker toward their edges, and in the
    // joints.
    // How dusty the floor is here, whatever its dust's strength: dust is matte.
    float floorDusty = 0.0;
    if (u_hasGroundLayer == 1 && u_heightfield == 1 && !isUnderLayer && u_hasTexture == 1)
    {
        if (u_groundLayerFloorStones.x > 0.0)
        {
            ivec2 stone = GroundLayerFloorStone(st);
            float own = 2.0 * GroundLayerHash(stone) - 1.0;
            float warm = 2.0 * GroundLayerHash(stone + ivec2(193, 57)) - 1.0;
            float tone = u_groundLayerFloorStones.z;
            surface = surface * (1.0 + tone * own) *
                      vec3(1.0 + 0.35 * tone * warm, 1.0, 1.0 - 0.6 * tone * warm);
            if (GroundLayerHash(stone + ivec2(11, 401)) < u_groundLayerFloorPatches.z)
            {
                float stoneGrey = dot(surface, vec3(0.2126, 0.7152, 0.0722));
                surface = mix(surface, vec3(stoneGrey), 0.25 * u_groundLayerFloorPatches.w) *
                          (1.0 + u_groundLayerFloorPatches.w);
            }
        }
        if (u_groundLayerFloorPatches.y > 0.0)
        {
            vec2 place = vWorldPosition.xz / max(u_groundLayerFloorPatches.x, 0.01);
            float patchTone = 2.0 * (0.7 * GroundLayerNoise(place) +
                                     0.3 * GroundLayerNoise(place * 2.9 + vec2(11.0, 47.0))) - 1.0;
            float patchGrey = dot(surface, vec3(0.2126, 0.7152, 0.0722));
            surface = mix(vec3(patchGrey), surface, 1.0 - 0.5 * u_groundLayerFloorPatches.y * patchTone) *
                      (1.0 + u_groundLayerFloorPatches.y * patchTone);
        }
        vec3 leftColor = u_groundLayerFloorLeftColor * (0.94 + 0.12 * floorLeftDrift);
        if (u_groundLayerFloorLeft.w > 0.0)
        {
            vec2 place = vWorldPosition.xz / max(u_groundLayerFloorLeft.z, 0.01) * 1.9 + vec2(57.0, 23.0);
            float dust = smoothstep(0.45, 0.85, 0.6 * GroundLayerNoise(place) + 0.4 * floorLeftDrift);
            surface = mix(surface, leftColor,
                          u_groundLayerFloorLeft.w * dust * mix(0.55, 1.0, 1.0 - floorStoneHeight));
            floorDusty = dust;
        }
        surface = max(mix(surface, leftColor, floorLeft), vec3(0.0));
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // The scene's weathering (realistic-look.md M1): what has stood in
    // the desert. Its colour and roughness broken up over the world in lumps
    // of a third of a metre and of three; its edges, where the face bends
    // fast across the screen for the metres it spans, worn lighter and
    // smoother; a film of dust over all, and dust settled where it faces up,
    // lumpy, rough as the sand. Each by the scene's amount, 1 as designed.
    // What is held in the hand, within a metre or two of the camera, is
    // kept clean: none within 0.8 m, whole from 2 m.
    float weatheringNear = smoothstep(0.8, 2.0, length(vWorldPosition - u_cameraPosition));
    // Where its dust has settled, which takes the coat off (M1b).
    float weatherSettled = 0.0;
    if (u_weathering > 0.0 && weatheringNear > 0.0 && u_heightfield == 0 && u_hasGroundLayer == 0 && !isRoadMesh)
    {
        float weathering = u_weathering * weatheringNear;
        float fine = WeatherNoise(vWorldPosition * 3.0);
        float broad = WeatherNoise(vWorldPosition * 0.35 + vec3(17.0));
        vec3 unweathered = surface;
        float unweatheredRoughness = roughness;
        surface = surface * (0.88 + 0.16 * fine) * (0.92 + 0.12 * broad);
        roughness = clamp(roughness + 0.25 * (fine - 0.5) + 0.15 * (broad - 0.5), 0.05, 1.0);
        float bend = length(fwidth(surfaceNormal)) /
                     max(length(fwidth(vWorldPosition)), 1e-4);
        float worn = smoothstep(4.0, 14.0, bend) * smoothstep(0.35, 0.65, fine);
        surface = mix(surface, min(surface * 1.35 + vec3(0.03), vec3(1.0)), 0.6 * worn);
        roughness = mix(roughness, roughness * 0.6, worn);
        // A film of it over everything, thicker in the broad lumps.
        surface = mix(surface, u_weatherDustColor, 0.1 + 0.12 * broad);
        float settled = smoothstep(0.2, 0.7, surfaceNormal.y) * smoothstep(0.25, 0.6, broad * 0.6 + fine * 0.4);
        surface = mix(surface, u_weatherDustColor, 0.85 * settled);
        roughness = mix(roughness, 0.95, settled);
        weatherSettled = settled * min(weathering, 1.0);
        metallic = metallic * (1.0 - settled * min(weathering, 1.0));
        // By the amount: none at 0, as designed at 1, past it at 2.
        surface = max(mix(unweathered, surface, weathering), vec3(0.0));
        roughness = clamp(mix(unweatheredRoughness, roughness, weathering), 0.02, 1.0);
    }
    if (isRoadMesh)
    {
        surface = mix(surface, groundRoadSurface, groundRoad);
    }
    // The pictures painted on this surface (SceneDecals.h), its own colour
    // from here on; on the floor under a layer, none on what the layer left
    // and less in the joints, and the layer goes over them next.
    if (u_decals == 1 && u_decalSurface >= 0 && !isUnderLayer)
    {
        float taken = (1.0 - floorLeft) * mix(0.5, 1.0, smoothstep(0.1, 0.5, floorStoneHeight));
        LayDecals(vWorldPosition, positionPerPixelX, positionPerPixelY, surfaceNormal, taken, surface, roughness);
    }
    if (u_hasGroundLayer == 1)
    {
        surface = mix(surface * (1.0 - groundRoadShade), groundRoadSurface, groundRoad);
        surface = mix(surface * (1.0 - groundShade), groundSurface, groundWhole);
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A ground line's cell's fill (E55), over whatever the ground is there.
    surface = mix(surface, u_groundLinesFillColor, groundLineFill);

    vec3 lit;
    // How much of the sun's highlight and the sky's reflection a cel
    // material keeps (E67), all of it without one.
    float celShine = (u_hasCel == 1 && u_heightfield == 0) ? u_celShine : 1.0;
    if (metallic > 0.0)
    {
        // A metal's reflectance is its colour, a dielectric's the white 4 %,
        // and what is metal has no diffuse. With no sky to reflect, the fill
        // stands for one: a uniform sky of its light, which a mirror of
        // reflectance F returns as F times it.
        vec3 reflectance = mix(vec3(kSpecularReflectance), surface, metallic);
        float glossy = mix(1.0 - roughness, 1.0, metallic);
        // Toward white at a grazing edge, as a metal is (materials.md M2), the
        // rise held to what a surface this rough keeps.
        float facingView = clamp(dot(normal, viewDirection), 0.0, 1.0);
        vec3 edgeReflectance = max(vec3(1.0 - roughness), reflectance);
        float grazing = 1.0 - facingView;
        float grazing2 = grazing * grazing;
        reflectance = reflectance + (edgeReflectance - reflectance) * (grazing2 * grazing2 * grazing);
        // What the metal reflects of the fill: with a ground's colour, the
        // sky or the ground by the way it reflects (E27). A rougher metal
        // reflects a wider cone, drawn toward its own up by its roughness,
        // and the sky cube blurred by half as much again as its roughness,
        // so a satin steel is a soft silver, its horizon a gradient, and a
        // polished one, a chrome, a mirror (materials.md M2).
        vec3 reflectedFill = u_ambient;
        if (u_hasBounce == 1)
        {
            vec3 toward = normalize(mix(reflect(-viewDirection, normal), normal, roughness));
            float blur = clamp(1.5 * roughness, 0.0, 1.0);
            reflectedFill = ReflectedLight(toward, blur, u_ambient, GroundBounce(), 0.5 + 0.5 * toward.y);
        }
        lit = surface * (1.0 - metallic) * light + metallic * reflectance * reflectedFill;
        if (diffuse > 0.0)
        {
            lit = lit + celShine * glossy * reflectance * SunLobe(normal, viewDirection, roughness) *
                            (kSunStrength * diffuse * visibility * u_sunIntensity) * sunColor;
        }
    }
    else
    {
        lit = surface * light;
        // The sky in what is painted (E30): what the surface reflects of the
        // fill takes its share of what it gave back diffusely.
        if (u_skyReflection > 0.0)
        {
            float share = min(celShine * u_skyReflection * FillReflectance(normal, viewDirection, roughness), 1.0);
            lit = mix(lit, ReflectedFill(normal, viewDirection, roughness), share);
        }
        if (roughness < 1.0 && diffuse > 0.0)
        {
            lit = lit + celShine * u_lightRampHighlight * SunHighlight(normal, viewDirection, roughness) *
                            (kSunStrength * diffuse * visibility * u_sunIntensity) * sunColor;
        }
    }
    // A sheen (materials.md M2): cloth's and rubber's soft light at the edge,
    // the light the face takes in its colour, toward the edge the more as the
    // sheen is smoother; never a line, as a coat's Fresnel is.
    if (u_sheenColor.r + u_sheenColor.g + u_sheenColor.b > 0.0 && u_heightfield == 0 && u_hasGroundLayer == 0)
    {
        float grazing = 1.0 - clamp(dot(normal, viewDirection), 0.0, 1.0);
        float rim = pow(grazing, mix(1.5, 4.0, 1.0 - u_sheenRoughness));
        lit = lit + 0.6 * rim * u_sheenColor * light;
    }
    // The gloss coat (realistic-look.md M1b, materials.md M2): a clear
    // lacquer over the mesh, the material's own where it says what it is
    // made of, else the scene's held off what is rough itself (CoatWeight),
    // which reflects the sky by Fresnel's share, held to what a coat this
    // rough keeps (HeldFresnel), over what the mesh gives back under it,
    // and the sun off its own surface; none where dust has settled, nor on
    // the ground or a road.
    float coat = (u_heightfield == 0 && u_hasGroundLayer == 0 && !isRoadMesh) ? CoatWeight(roughness, weatherSettled)
                                                                              : 0.0;
    if (coat > 0.0)
    {
        float coatRoughness = CoatRoughness();
        float coatShare = coat * HeldFresnel(kSpecularReflectance, dot(normal, viewDirection), coatRoughness);
        lit = mix(lit, ReflectedFill(normal, viewDirection, coatRoughness), coatShare);
        if (diffuse > 0.0)
        {
            vec3 halfway = normalize(u_sunDirection + viewDirection);
            float sunShare = HeldFresnel(kSpecularReflectance, dot(halfway, viewDirection), coatRoughness);
            lit = lit + coat * sunShare * SunLobe(normal, viewDirection, coatRoughness) *
                            (kSunStrength * diffuse * visibility * u_sunIntensity) * sunColor;
        }
    }
    // A ground layer's sheen and its grains' glints (E34), by the sun's own
    // light on the face, none in its shadow, and none where it is wet (E45).
    // Off the layer as it lies, without its lip (E57): a lip's face turned
    // to a low sun would shine as a line.
    vec3 sheenNormal = (u_hasGroundLayer == 1) ? groundUnlippedNormal : normal;
    float sheenFacing = max(dot(sheenNormal, u_sunDirection), 0.0);
    if (u_hasGroundLayer == 1 && groundWhole > 0.0 && sheenFacing > 0.0 && visibility > 0.0)
    {
        float sheen = groundWhole * sheenFacing * GroundLayerSheen(sheenNormal, viewDirection) * (1.0 - groundWet);
        float glints = 0.0;
        if (groundCover > 0.0)
        {
            float glinting = GroundLayerGlints(vWorldPosition.xz, sheenNormal, viewDirection, glitterCellsPerPixel);
            // Where the layer flows (E56) its grains go down the face with
            // its grain: the glints of the two turns the grain is read at,
            // mixed as it is, so they run down the face and twinkle, where
            // glints that stood still on a face that runs said it did not.
            if (groundFlowing > 0.0)
            {
                float first = u_groundLayerFlow.y;
                vec2 firstAt = vWorldPosition.xz - groundFlowWay * (u_groundLayerFlow.x * first);
                vec2 secondAt = vWorldPosition.xz - groundFlowWay * (u_groundLayerFlow.x * fract(first + 0.5)) +
                                vec2(37.3, 11.7);
                glinting = mix(glinting,
                               mix(GroundLayerGlints(firstAt, sheenNormal, viewDirection, glitterCellsPerPixel),
                                   GroundLayerGlints(secondAt, sheenNormal, viewDirection, glitterCellsPerPixel),
                                   abs(1.0 - 2.0 * first)),
                               groundFlowing);
            }
            glints = groundCover * u_groundLayerGlitter * glinting * (1.0 - groundWet);
        }
        lit = lit + (sheen + glints) * (kSunStrength * visibility * u_sunIntensity) * sunColor;
    }
    // The shade's hue (E27): the share of the light the fill gave the
    // surface tinted u_shadeAmount of the way by the shade's colour (over
    // its own luminance), as a painter cools a shadow over the colour it
    // falls on: a red wall's shade stays red, only cooler. In the sun that
    // share is small and so is the tint; in a shadow it is all of it.
    // What stands takes its own hue where the scene names one (E107).
    bool standingShade = standing && u_hasStandingShade == 1;
    if (u_hasShade == 1 || standingShade)
    {
        vec3 shadeTint = standingShade ? u_standingShadeTint : u_shadeTint;
        float shadeAmount = standingShade ? u_standingShadeAmount : u_shadeAmount;
        // The ground's light on it has its own colour already.
        vec3 filled = surface * (1.0 - metallic) * (fill - bounced);
        lit = lit + shadeAmount * (1.0 - roadUntinted) * filled * (shadeTint - vec3(1.0));
    }
    // A material's soft light (E113): a share of what the scene's light made
    // of it, its warm shade with it, given up for a white light from above, as
    // a figure is lit in a studio, so a blue one is as clear in the shade as in
    // the sun. As strong as the light on level ground, so it falls with the
    // day and a night does not make a lantern of it; a quarter of that light's
    // own colour, so it still belongs to the hour.
    if (u_softLight.x > 0.0)
    {
        vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor;
        vec3 whitened = mix(vec3(dot(levelLight, vec3(0.2126, 0.7152, 0.0722))), levelLight, 0.25);
        float turnedUp = 0.5 + 0.5 * normal.y;
        lit = mix(lit, surface * whitened * mix(u_softLight.y, u_softLight.z, turnedUp), u_softLight.x);
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A ground layer's own colour in the shade (E69): where the sun does not
    // reach it, the layer is that colour under the luminance level ground
    // has in the open, its ripples' troughs with it. So the colour is read
    // against the layer's own as the two are drawn side by side: a shade of
    // half the layer's value is half as bright as the sunlit layer beside
    // it, whatever the sky's fill is. By the sun's share of the ground's
    // own shape, without its ripples and grains (E70: read off them, a
    // narrow edge was flecks along every ripple, as the cel step's were),
    // against level ground's, as the light's ramp reads it (E61b), so the
    // hour does not move the edge; the softness wide about the edge. And
    // by its large ripples' slope too (E74), metres from crest to crest:
    // a rib's lee face that turns from the sun is in the layer's shade, with
    // the shade's own edge, as the dune it lies on is.
    if (u_hasGroundLayer == 1 && u_groundLayerShadeAmount > 0.0 && groundWhole > 0.0)
    {
        vec3 shadeNormal = normalize(groundShapeNormal - vec3(groundLargeSlope.x, 0.0, groundLargeSlope.y));
        float sunShare = clamp(GroundLayerSunShare(shadeNormal) * visibility / max(u_sunDirection.y, 0.1), 0.0, 1.0);
        float shaded = 1.0 - smoothstep(u_groundLayerShadeEdge - 0.5 * u_groundLayerShadeSoftness,
                                        u_groundLayerShadeEdge + 0.5 * u_groundLayerShadeSoftness, sunShare);
        vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor;
        // As much darker or paler as the layer is there than its own colour:
        // what is drawn in its colour, a deep cut's damp sand, a pebble, a
        // swept strip, is seen in the shade as it is in the sun. Laid on as
        // one colour, it took them away by its amount, and a pit dug in the
        // shade was flat.
        vec3 drawnAgainstOwn = groundSurface / max(u_groundLayerColor, vec3(1.0e-3));
        vec3 shadeLit = u_groundLayerShadeColor * drawnAgainstOwn * dot(levelLight, vec3(0.2126, 0.7152, 0.0722)) *
                        groundRippleFill;
        lit = mix(lit, shadeLit, u_groundLayerShadeAmount * shaded * groundWhole);
        // And the edge of a shadow that falls on it, painted (GroundLayerLook's
        // `shadowEdge...`): a hue alone, as light as the layer is there, so the
        // shadow goes from the light to the dark by the one ramp it had.
        // Lighter or darker than that, or begun outside the shadow, it was a
        // band of its own between the sand and the shade. It grows as the sun
        // goes, whole half way in, and is carried on into the dark down to
        // `shadowEdgeInside` of it under the middle, so the shade is the same
        // colour's deep end. By what stands and by the dunes' far shadow alone,
        // so no ripple, grain or cloud has it. A dune's own shadow has little
        // of it, and one far off less and less: whole, every patch of shade on
        // the dunes had an outline, metres wide. None on a face turned from
        // the sun.
        if (u_groundLayerShadowEdgeAmount > 0.0 && groundShadowAbout > 0.0)
        {
            float gone = 1.0 - clamp(visibility / max(cloudLight, 0.05), 0.0, 1.0);
            float within = smoothstep(0.0, 0.6, gone) *
                           mix(1.0, u_groundLayerShadowEdgeInside, smoothstep(0.35, 1.0, groundShadowAbout * gone));
            float whose = mix(1.0, 0.15, groundShadowOwn) *
                          mix(1.0, 0.25, smoothstep(25.0, 140.0, length(vWorldPosition - u_cameraPosition)));
            float ownSun = smoothstep(0.35, 0.85, dot(groundShapeNormal, u_sunDirection) / max(u_sunDirection.y, 0.05));
            vec3 luminanceOf = vec3(0.2126, 0.7152, 0.0722);
            vec3 edgeLit = u_groundLayerShadowEdgeColor * drawnAgainstOwn;
            edgeLit *= dot(lit, luminanceOf) / max(dot(edgeLit, luminanceOf), 1.0e-6);
            lit = mix(lit, edgeLit, u_groundLayerShadowEdgeAmount * within * whose * ownSun * cloudLight * groundWhole);
        }
        // Form in it, over the sky's own light and the layer's colour alike.
        if (shaded > 0.0 && (u_groundLayerShadeSky > 0.0 || u_groundLayerShadeRipples > 0.0))
        {
            lit *= mix(1.0, GroundLayerShadeForm(groundPlace, groundShapeNormal, groundShadeSlope),
                       shaded * groundWhole * u_groundLayerShadeShare);
        }
        // And the shade of its small ripples is a hue of the layer's own
        // (E77), as light as it is: a lee and a trough in the sun were the
        // layer's colour under less light and the sky's fill, a dull dark
        // brown that read as black lines. The hue three quarters of the
        // way from the layer's colour to its shade colour, a warm
        // red-orange. The shade colour's own was a red that went pink far
        // off, where the large ripples carried it over whole faces under
        // the far tint; half way was the brown again, the layer's colour
        // the brighter of the two; and the layer's own hue so dark was a
        // mustard. As far as a small
        // ripple's face turns from the sun, of the half of its ground's sun
        // it may lose (E76), or lies down a trough, of half the fill light;
        // not the grain's, which is on every pixel, nor the large set's,
        // which lies far off.
        vec3 rippleNormal = normalize(groundShapeNormal - vec3(groundRippleSlope.x, 0.0, groundRippleSlope.y));
        float rippleLoss = (dot(groundShapeNormal, u_sunDirection) - dot(rippleNormal, u_sunDirection)) /
                           max(GroundLayerSunShare(groundShapeNormal), 0.001);
        float detailShade = clamp(2.0 * max(rippleLoss, groundRippleSunk), 0.0, 1.0);
        if (detailShade > 0.0)
        {
            vec3 luminanceOf = vec3(0.2126, 0.7152, 0.0722);
            vec3 hue = mix(u_groundLayerColor, u_groundLayerShadeColor, 0.75);
            vec3 hued = hue * (dot(lit, luminanceOf) / max(dot(hue, luminanceOf), 1.0e-4));
            lit = mix(lit, hued, u_groundLayerShadeAmount * detailShade * (1.0 - shaded) * groundWhole);
        }
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // The sun through a ground layer where it is thin (GroundLayerLook's
    // `glow`): looking toward the sun, the face turned from it, brightest where
    // the last of the sun goes over the crest and gone as the sand over the
    // point grows; and the edge of a large ripple's lee. Added after the shade,
    // which is what it shines in, and as a share of the light level ground has
    // of the sun, so it is as strong at any hour the camera meters. What the
    // sun lights itself has none: a face turned no further from it than level
    // ground is, and the colour of the sun's own edge (u_sunEdgeColor) is that
    // light's, not this one's.
    if (u_hasGroundLayer == 1 && u_groundLayerGlow > 0.0 && groundWhole > 0.0 && u_sunDirection.y > 0.0)
    {
        float againstSun = smoothstep(0.35, 0.95, -dot(viewDirection, u_sunDirection));
        float towardLength = length(u_sunDirection.xz);
        // A third of it once the sun is over 23 degrees up: it comes down on
        // the crest then and not through it, and the sunlit sand beside it is
        // near the top of the screen, where a rim lit whole was a bright line.
        float open = againstSun * cloudLight * (1.0 - groundWet) * (1.0 - u_groundLayerNightShare) *
                     mix(1.0, 0.33, smoothstep(0.12, 0.4, u_sunDirection.y));
        if (open > 0.0 && towardLength > 0.01)
        {
            vec2 toward = u_sunDirection.xz / towardLength;
            float through = 0.0;
            float turnedAway = smoothstep(0.45, 1.0,
                                          1.0 - dot(groundShapeNormal, u_sunDirection) / max(u_sunDirection.y, 0.05));
            if (u_heightfield == 1 && turnedAway > 0.0 && !HeightfieldIsBeyond(vWorldPosition.xz))
            {
                // A crest far off is let through deeper, so it is still a
                // soft edge and not a thread of it.
                float fromCamera = length(vWorldPosition - u_cameraPosition);
                float deep = u_groundLayerGlowMetres * (1.0 + 0.015 * fromCamera);
                float over = GroundLayerSandBefore(groundPlace, toward, 1.0 - smoothstep(20.0, 40.0, fromCamera));
                through = turnedAway * exp(-over / deep);
                // Only what the sun reaches: not through the shadow of what
                // stands, looked up where the sun's line passes over the point.
                vec3 clear = vWorldPosition + vec3(0.0, over + 0.1, 0.0);
                through = (through > 0.01) ? through * SunVisibility(clear, vec3(0.0, 1.0, 0.0)) : 0.0;
            }
            // A large ripple's lee, from its crest half way down, where the
            // ground it lies on has the sun.
            if (u_groundLayerGlowRipples > 0.0)
            {
                float leeTurn = smoothstep(0.02, 0.2, dot(groundLargeSlope, toward));
                float edge = smoothstep(0.5, 1.0, groundRippleCrest.x) * groundRippleCrest.y;
                through = max(through, u_groundLayerGlowRipples * leeTurn * edge * visibility);
            }
            if (through > 0.0)
            {
                vec3 levelSun = (kSunStrength * max(u_sunDirection.y, 0.1) * u_sunIntensity) * u_sunColor;
                vec3 drawnAgainstOwn = groundSurface / max(u_groundLayerColor, vec3(1.0e-3));
                lit = lit + (u_groundLayerGlow * open * through * groundWhole) * u_groundLayerGlowColor *
                                drawnAgainstOwn * levelSun;
            }
        }
    }
    // A ground layer's colour by night (E71): its hue the night's at the
    // brightness it has, before the lamps, which light it in its own. And
    // by the dune's form (GroundLayer::NightForm), a face turned to the light
    // the less so in a shadow. By the dune's own shape, without its large
    // ripples: by their faces a field of them was stripes of the two hues. And
    // lighter only as far as the light does not reach it, level ground and a
    // face turned to it being lit already: a crest under the light was lit
    // twice over, a pale patch that grew as the light came round to it.
    if (u_hasGroundLayer == 1 && u_groundLayerNightShare > 0.0 && groundWhole > 0.0)
    {
        if (u_groundLayerNightToward.w > 0.0)
        {
            float lightLength = length(u_sunDirection.xz);
            float turned = dot(groundShapeNormal.xz, u_sunDirection.xz / max(lightLength, 0.01)) *
                           min(lightLength / 0.3, 1.0);
            float reached = visibility * smoothstep(-0.25, 0.05, turned);
            g_groundNightLighter = mix(u_groundLayerNightForm.x, u_groundLayerNightLit, reached);
            turned = clamp(turned * u_groundLayerNightForm.y, -1.0, 1.0) * ((turned > 0.0) ? mix(0.3, 1.0, visibility) : 1.0);
            if (u_groundLayerNightForm.z > 0.0)
            {
                float over = GroundLayerStandsOut(groundPlace, u_groundLayerNightForm.w);
                turned += u_groundLayerNightForm.z * clamp(over / (0.15 * u_groundLayerNightForm.w), -1.0, 1.0);
            }
            turned = clamp(turned, -1.0, 1.0);
            g_groundNightTurn = turned * (1.5 - 0.5 * turned * turned);
        }
        lit = GroundLayerNightHue(lit, groundWhole);
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // The floor's polish: how much of it is on a clean stone's top here,
    // none down a joint, on what the layer left or under its dust; how rough
    // and how tilted this stone is, each its own, and rougher where a pixel
    // spans many, whose tilts it then holds; and its share of what it
    // reflects, by Fresnel's.
    float floorPolished = 0.0;
    float floorPolishRough = roughness;
    vec2 floorPolishTilt = vec2(0.0);
    vec3 floorPolishNormal = normal;
    if (u_groundLayerFloorPolish.x > 0.0 && floorBare > 0.0 && u_hasMetallicRoughnessMap == 1)
    {
        ivec2 stone = (u_groundLayerFloorStones.x > 0.0) ? GroundLayerFloorStone(st) : ivec2(0);
        float variety = u_groundLayerFloorPolish.z;
        float pixelMetres = max(length(positionPerPixelX), length(positionPerPixelY));
        float many = smoothstep(0.1, 1.0, pixelMetres);
        float stoneShare = mix(GroundLayerHash(stone + ivec2(617, 31)), 0.5, many);
        float stoneRough = mix(GroundLayerHash(stone + ivec2(89, 977)), 0.5, many);
        floorPolishTilt = variety * (1.0 - many) * (vec2(GroundLayerHash(stone + ivec2(313, 5)),
                                                         GroundLayerHash(stone + ivec2(7, 541))) - 0.5);
        // A stone's top is told from its joint by a step on the height, which
        // makes more of every difference between one pixel and the next. So
        // the height is read over a pixel and a half or so, and the step
        // widens as the pixel takes in more of the floor, to the height's own
        // mean: a joint far off dims its stones' polish by its share and does
        // not flicker in it.
        // And a stone's rounded edge, which at a low view turns what it
        // reflects many times over, gives way to its level top there, whose
        // polish loses the tenth the edges took.
        float polishHeight = floorStoneHeight;
        vec2 polishStep = vec2(0.4, 0.75);
        float polishRelief = 0.5;
        float polishKept = 1.0;
        if (u_floorHeldToPixel == 1)
        {
            polishHeight = GroundLayerFloorHeight(st, 1.6 * stPerPixelX, 1.6 * stPerPixelY, 0.0);
            polishStep = mix(polishStep, vec2(0.1, 1.0), smoothstep(0.03, 0.15, pixelMetres));
            float coarse = GroundLayerFloorCoarse(pixelMetres);
            polishRelief = polishRelief * (1.0 - coarse);
            polishKept = 1.0 - 0.1 * coarse;
        }
        floorPolished = polishKept * floorBare * smoothstep(polishStep.x, polishStep.y, polishHeight) * (1.0 - floorLeft) *
                        (1.0 - 0.7 * floorDusty) * (1.0 - 0.7 * variety * stoneShare);
        floorPolishRough = clamp(u_groundLayerFloorPolish.y + 0.3 * variety * (stoneRough - 0.5) + 0.15 * many, 0.05, 1.0);
        floorPolishNormal = normalize(mix(vec3(0.0, 1.0, 0.0), normal, polishRelief) +
                                      0.06 * vec3(floorPolishTilt.x, 0.0, floorPolishTilt.y));
        // Rain makes more of it, as on any stone.
        floorPolished *= u_groundLayerFloorPolish.x * (1.0 + 0.5 * u_groundLayerWetness);
    }
    // What a lamp shines in: the floor's polish where it has one.
    float lampRoughness = (floorPolished > 0.0) ? floorPolishRough : roughness;
    // The scene's lamps (E71): each lights a face by its turn to it and the
    // square of the distance, brought smoothly to none at its reach; no
    // shadow, and not through a cel's step or a ground layer's shade, which
    // are the sun's.
    if (u_localLightCount > 0)
    {
        vec3 lamps = vec3(0.0);
        vec3 lampHighlight = vec3(0.0);
#ifdef GHOST_CLUSTERED_LAMPS
        // This pixel's cluster: its tile across the picture and its slice
        // of the depth, slices growing with the distance.
        float ahead = max(dot(vWorldPosition - u_cameraPosition, u_cameraForward), u_clusterDepths.x);
        int slice = int(floor(log(ahead / u_clusterDepths.x) / log(u_clusterDepths.y / u_clusterDepths.x) *
                              float(u_clusterGrid.z)));
        ivec2 tile = ivec2(gl_FragCoord.xy / u_clusterTile);
        if (slice < u_clusterGrid.z)
        {
            tile = clamp(tile, ivec2(0), u_clusterGrid.xy - 1);
            int cluster = tile.x + u_clusterGrid.x * (tile.y + u_clusterGrid.y * max(slice, 0));
            int listed = int(min(clusterCounts[cluster], uint(kMostClusterLamps)));
            for (int entry = 0; entry < listed; ++entry)
            {
                Lamp lamp = sceneLamps[clusterLamps[cluster * kMostClusterLamps + entry]];
                AddLamp(lamp.placeRange, lamp.color.rgb, lamp.directionCone, lamp.extra.x, lamp.extra.y,
                        vWorldPosition, normal, viewDirection, lampRoughness, lamps, lampHighlight);
            }
        }
#else
        for (int which = 0; which < kMostLocalLights; ++which)
        {
            if (which < u_localLightCount)
            {
                AddLamp(u_localLightPlace[which], u_localLightColor[which], u_localLightCone[which],
                        u_localLightInner[which], -1.0, vWorldPosition, normal, viewDirection, lampRoughness, lamps,
                        lampHighlight);
            }
        }
#endif
        if (floorPolished > 0.0)
        {
            lampHighlight *= floorPolished *
                             HeldFresnel(kSpecularReflectance, dot(floorPolishNormal, viewDirection), floorPolishRough) /
                             kSpecularReflectance;
        }
        // A metal's highlight in its own colour, a dielectric's white.
        vec3 lampLit = surface * (1.0 - metallic) * lamps +
                       lampHighlight * mix(vec3(1.0), surface / kSpecularReflectance, metallic);
        // On a ground layer drawn in its night colour, a lamp's light is the
        // night's hue too until it outshines what level ground has in the
        // open, so its faint far reach does not lay a thin wash of the
        // layer's own colour over the night's and a pool has an edge. Under
        // the lamp, where its light is the stronger, the layer is its own.
        if (u_hasGroundLayer == 1 && u_groundLayerNightShare > 0.0 && groundWhole > 0.0)
        {
            vec3 luminanceOf = vec3(0.2126, 0.7152, 0.0722);
            vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor;
            float own = smoothstep(0.75, 3.0, dot(lampLit, luminanceOf) /
                                                  max(dot(surface * levelLight, luminanceOf), 1e-6));
            lampLit = mix(GroundLayerNightHue(lampLit, groundWhole), lampLit, own);
        }
        lit = lit + lampLit;
    }
    // The floor's polish, over its own light: what its stones reflect of the
    // world's cube, in the cube's own light (without the fill's strength,
    // which would make it brighter than the sky it mirrors), and the sun in
    // them, spread wider than the sky is so it is a sheen and not a glint.
    if (floorPolished > 0.0)
    {
        vec3 toward = reflect(-viewDirection, floorPolishNormal);
        toward = normalize(vec3(toward.x, max(toward.y, 0.01), toward.z));
        float share = floorPolished * HeldFresnel(kSpecularReflectance, dot(floorPolishNormal, viewDirection),
                                                  floorPolishRough);
        // Never near all of it: flat ground far off would be a lake.
        share = 0.6 * (1.0 - exp(-share / 0.6));
        vec3 mirrored = ReflectedLight(toward, floorPolishRough, u_ambient, u_ambient, 1.0) /
                        max(u_skyCubeScale, 1.0e-3);
        mirrored = mix(vec3(dot(mirrored, vec3(0.2126, 0.7152, 0.0722))), mirrored, u_groundLayerFloorSkyTint);
        // And over it what stands round, as its own passes followed it, half a
        // texel back (their mean's), drawn out a little down the picture as a
        // wet stone does, and read a little aside by this stone's tilt.
        if (u_groundLayerFloorPolish.w > 0.0)
        {
            vec2 texel = 1.0 / vec2(textureSize(u_floorMirror, 0));
            vec2 at = (0.5 * gl_FragCoord.xy - 0.5) * texel + 0.02 * floorPolishTilt;
            vec4 standing = 0.25 * (textureLod(u_floorMirror, at + texel * vec2(-0.5, -1.5), 0.0) +
                                    textureLod(u_floorMirror, at + texel * vec2(0.5, -0.5), 0.0) +
                                    textureLod(u_floorMirror, at + texel * vec2(-0.5, 0.5), 0.0) +
                                    textureLod(u_floorMirror, at + texel * vec2(0.5, 1.5), 0.0));
            standing *= u_groundLayerFloorPolish.w;
            mirrored = mirrored * (1.0 - standing.a) + standing.rgb / max(u_exposure, 1.0e-6);
        }
        lit = mix(lit, mirrored, share);
        if (diffuse > 0.0)
        {
            vec3 halfway = normalize(u_sunDirection + viewDirection);
            float sunShare = floorPolished * HeldFresnel(kSpecularReflectance, dot(halfway, viewDirection),
                                                         floorPolishRough);
            // A third of it: whole, it lay as a chalky wash over the floor
            // before an eye that looks toward the sun.
            lit = lit + 0.33 * sunShare * SunLobe(floorPolishNormal, viewDirection, min(floorPolishRough + 0.15, 1.0)) *
                            (kSunStrength * diffuse * visibility * u_sunIntensity) * sunColor;
        }
    }
    // A grain in the ramp's shade (E66d), fixed to the surface in its
    // object's own frame (so it goes with a vehicle or the tool in hand), as
    // many pixels wide wherever it is seen from: darker and lighter by its
    // share of the ramp's own, so a night or an overcast sky that draws the
    // ramp out draws the grain out with it.
    if (u_lightRampGrain > 0.0 && rampShade > 0.0)
    {
        float pixelUnits = sqrt(max(dot(objectPerPixelX, objectPerPixelX), dot(objectPerPixelY, objectPerPixelY)));
        float grain = ShadeGrain(vObjectPosition, pixelUnits * u_lightRampGrainPixels);
        lit = lit * max(1.0 + u_lightRampGrain * u_lightRampAmount * rampShade * grain, 0.0);
    }
    // A painted light along every edge that bulges (E61d): the surface's
    // turn across a pixel against the pixel's span is its curvature, a
    // metre's, positive where it bulges; its light the level ground's, more
    // on the side to the sun.
    if (meshPainted > 0.0 && u_meshPaintEdges > 0.0)
    {
        float spanned = dot(positionPerPixelX, positionPerPixelX) + dot(positionPerPixelY, positionPerPixelY);
        float bulge = (dot(normalPerPixelX, positionPerPixelX) + dot(normalPerPixelY, positionPerPixelY)) /
                      max(spanned, 1e-8);
        float edgeShare = smoothstep(4.0, 20.0, bulge) * meshPainted;
        vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor;
        lit = lit + u_meshPaintEdges * edgeShare * surface * levelLight *
                        (0.6 + 0.4 * max(dot(normal, u_sunDirection), 0.0));
    }
    // The rim (E28): the surface's colour lit where it turns from the
    // camera, a toy's soft glow round its edges.
    if (u_hasRim == 1)
    {
        float facing = clamp(dot(normal, viewDirection), 0.0, 1.0);
        vec3 rimLit = surface * u_rim * pow(1.0 - facing, u_rimPower);
        // On a ground layer in its night colour the rim is the night's hue
        // too (E71). Level ground far off is seen edge on, so all of the
        // rim is on it: three tenths of level ground's light in the layer's
        // own orange, over a slate sand, was a mauve-brown haze on all the
        // far sand and a brown stain in every shadow on it.
        if (u_hasGroundLayer == 1 && u_groundLayerNightShare > 0.0 && groundWhole > 0.0)
        {
            rimLit = GroundLayerNightHue(rimLit, groundWhole);
        }
        lit = lit + rimLit;
    }
    // A ground line (E55), over all of that: its colour lit as the ground is
    // there, and by its glow's share as level ground in the sun is, its
    // brightness times. A dark one is a soft shadow laid on the ground.
    if (groundLine > 0.0)
    {
        vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor;
        vec3 lineLight = mix(light, u_groundLinesBrightness * levelLight, u_groundLinesGlow);
        lit = mix(lit, u_groundLinesColor * lineLight, groundLine);
    }

    // What covers the pixel before glass lets the rest through: the
    // material view shows a pane whole.
    float coverBeforeGlass = alpha;
    // Glass (materials.md M2): what it reflects, by its index of refraction's
    // Fresnel held to its roughness and drawn at two and a half times its
    // share, so a pane facing the camera shows a tenth of the sky and its
    // edge all of it; what it lets through is what is behind, and what it
    // does not, its own colour as it is lit. Its highlight is added whole
    // over what it covers, so the sun on a pane is not dimmed with it.
    if (u_transmission > 0.0)
    {
        // A coat over it is its face: a frosted tube glossy outside reflects
        // by its coat's roughness, and spreads what is in it by its own. The
        // coat lies over the relief of its map (glTF gives it none of it).
        bool hasFaceCoat = u_ownCoat == 1 && u_materialCoat > 0.0;
        float faceRoughness = hasFaceCoat ? u_materialCoatRoughness : roughness;
        vec3 faceNormal = hasFaceCoat ? surfaceNormal : normal;
        // A pane is a mirror toward its edge, two and a half times its share;
        // what is frosted is no pane, and reflects its share, or as much of it
        // as its coat weighs. 0.3 is kFrostedRoughness.
        float mirrorShare = (roughness < 0.3) ? 2.5 : (hasFaceCoat ? u_materialCoat : 1.0);
        float reflectance = (u_ior - 1.0) / (u_ior + 1.0);
        reflectance = reflectance * reflectance;
        float mirror =
            clamp(mirrorShare * HeldFresnel(reflectance, dot(faceNormal, viewDirection), faceRoughness), 0.0, 1.0);
        float letThrough = u_transmission;
        if (u_behindBlur > 0.0)
        {
            letThrough *= SeenInFrost(dot(surfaceNormal, viewDirection));
        }
        float body = (1.0 - mirror) * (1.0 - letThrough);
        float cover = max(mirror + body, 1e-3);
        vec3 glassHighlight = vec3(0.0);
        if (hasFaceCoat && roughness >= 0.3)
        {
            glassHighlight = celShine * u_lightRampHighlight *
                             CoatSunPatch(dot(faceNormal, normalize(u_sunDirection + viewDirection)), faceRoughness) *
                             (kSunStrength * smoothstep(0.0, 0.15, diffuse) * visibility * u_sunIntensity) * sunColor;
        }
        else if (faceRoughness < 1.0 && diffuse > 0.0)
        {
            glassHighlight = celShine * u_lightRampHighlight * SunHighlight(faceNormal, viewDirection, faceRoughness) *
                             (kSunStrength * diffuse * visibility * u_sunIntensity) * sunColor;
        }
        // The shine painted on it: the sun's light, half of it on a pane that
        // the sun does not reach, and none once the sun is down.
        if (u_shine.x > 0.0)
        {
            float inSun = (facingSun > 0.0) ? visibility * smoothstep(0.0, 0.2, facingSun) : 0.0;
            glassHighlight += u_shine.x * GlassShine(vUv, surfaceNormal, viewDirection) * mix(0.55, 1.0, inSun) *
                              (kSunStrength * smoothstep(0.0, 0.2, u_sunDirection.y) * u_sunIntensity) * u_sunColor;
        }
        lit = (ReflectedFill(faceNormal, viewDirection, faceRoughness) * mirror + surface * light * body) / cover +
              glassHighlight / max(cover, 0.05);
        alpha = alpha * cover;
    }

)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // The tint over distance (E44): the light, its shade and its sun alike,
    // times the tint's colour by how far past its start the point is, so the
    // far world turns toward a hue and keeps its shape.
    if (u_hasDistanceTint == 1)
    {
        float past = max(length(vWorldPosition - u_cameraPosition) - u_distanceTintStart, 0.0);
        float farShare = 1.0 - exp(-past / u_distanceTintDistance);
        // Flattened (E61a): the light and shade of what is far drawn toward
        // the light a level face of its colour gets there, by the same
        // curve, a cloud's shadow kept: far hills as flat shapes.
        if (u_distanceTintFlatten > 0.0)
        {
            vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor *
                                              cloudLight;
            lit = mix(lit, surface * levelLight, u_distanceTintFlatten * farShare);
        }
        float tinted = u_distanceTintAmount * farShare;
        lit = lit * mix(vec3(1.0), u_distanceTint, tinted);
    }
    // The glow goes on after everything the light did, so a shadow cannot touch
    // it: an emissive surface reads the same in the shade as in the sun.
    // Then the air between it and the camera (photoreal.md M6a), and the
    // haze (E35): toward the light a level surface of its colour gives back,
    // by how far past its start the point is. Then the exposure, and the
    // curve that keeps the sum on screen.
    // The glow, by its image where the file gives one (M5).
    vec3 emissive = u_emissive;
    if (u_hasEmissiveMap == 1)
    {
        emissive = emissive * DecodeSrgb(texture(u_emissiveMap, st).rgb);
    }
    if (u_lampGlass > 0.0)
    {
        emissive = LampGlass(emissive);
    }
    // The outline on the ground (E114), a glow of its own like the one above:
    // no shade, tint or occlusion takes from it.
    // A road laid on the ground as a mesh is the ground there.
    bool isOutlineGround = u_hasGroundLayer == 1 || u_groundRoadMesh == 1;
    if (u_groundOutlineShape.w > 0.0 && (isOutlineGround || u_groundOutlineAmounts.z > 0.0))
    {
        vec4 outline = GroundOutlineAt(vWorldPosition, isOutlineGround);
        vec3 levelLight = u_ambient + kSunStrength * max(u_sunDirection.y, 0.0) * u_sunIntensity * u_sunColor;
        lit *= outline.rgb;
        emissive = emissive * outline.rgb + u_groundOutlineColor * levelLight * (u_groundOutlineGround.w * outline.w);
    }
    vec3 seen = AerialPerspective(lit + emissive, vWorldPosition, u_cameraPosition);
    float hazed = 0.0;
    if (u_hasHaze == 1)
    {
        float past = max(length(vWorldPosition - u_cameraPosition) - u_hazeStart, 0.0);
        hazed = u_hazeAmount * (1.0 - exp(-past / u_hazeDistance));
        seen = mix(seen, u_hazeRadiance, hazed);
    }
    // The mist lying low, under the air, so far off it pales as the ground
    // it lies on does.
    float misted = 0.0;
    if (u_hasMist == 1)
    {
        misted = MistTaken(u_cameraPosition, vWorldPosition);
        seen = ThroughMist(seen, misted);
    }
    // One air (E89), in place of the haze and the tint where the scene names
    // it: a far shade is filled by its light as a lit face is, so it pales
    // first, and what it covers is not the surface's, as the haze's.
    if (u_hasAir == 1)
    {
        hazed = AirTaken(u_cameraPosition, vWorldPosition);
        seen = ThroughAir(seen, normalize(vWorldPosition - u_cameraPosition), hazed);
    }
    hazed = 1.0 - (1.0 - hazed) * (1.0 - misted);
    vec3 radiance = seen * u_exposure;
    float written = alpha * faceAlpha;
    if (u_alphaIsFillShare == 1)
    {
        // The fill's share of the light on the surface, whatever its colour
        // (the sun's is what is left), and of what it shows, less its glow:
        // what the occlusion may take away (E32). In a shadow it is all of
        // it; in the sun, the sky's part only.
        const vec3 kShareLuminance = vec3(0.2126, 0.7152, 0.0722);
        float fromAll = dot(light, kShareLuminance);
        float share = (fromAll > 1e-6) ? clamp(dot(fill, kShareLuminance) / fromAll, 0.0, 1.0) : 1.0;
        float shown = dot(lit, kShareLuminance);
        written = share * shown / max(shown + dot(emissive, kShareLuminance), 1e-6);
        // What the haze covers is not the surface's, nor the occlusion's.
        written = written * (1.0 - hazed);
    }
    // A cutout's alpha is its coverage (alpha to coverage).
    if (u_alphaCutoff >= 0.0)
    {
        written = cutoutCoverage;
    }
    // Frosted: what it lets through is what is behind it, spread, and laid
    // here in place of being blended over it, so it covers all it is.
    if (u_behindBlur > 0.0)
    {
        vec4 behind = BehindSpread(u_behindBlur * gl_FragCoord.w);
        float covered = written + (1.0 - written) * behind.a;
        radiance = (radiance * written + behind.rgb * (1.0 - written)) / max(covered, 1e-4);
        written = covered;
    }
)GLSL"
    // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
    R"GLSL(    // A material's numbers in place of the picture (RasterDebug's
    // materialView): one of them in steps of colour, or three as red, green
    // and blue, which the last pass shows as they are; shaded a little by
    // how the face turns from the camera, so a shape still reads.
    if (u_materialView != 0)
    {
        float shownCoat = coat;
        vec3 shown;
        if (u_materialView == 5)
        {
            shown = vec3(metallic, roughness, shownCoat);
        }
        else
        {
            float value = shownCoat;
            if (u_materialView == 1)
            {
                value = metallic;
            }
            else if (u_materialView == 2)
            {
                value = roughness;
            }
            else if (u_materialView == 3)
            {
                value = u_transmission;
            }
            shown = MaterialViewStep(value);
        }
        shown *= 0.8 + 0.2 * clamp(dot(normal, viewDirection), 0.0, 1.0);
        float shownCover = (u_alphaCutoff >= 0.0) ? cutoutCoverage : coverBeforeGlass * faceAlpha;
        FragColor = vec4(DecodeSrgb(clamp(shown, 0.0, 1.0)), shownCover);
        FragDisplay = vec4(0.0, 0.0, 0.0, shownCover);
        return;
    }
    // Light, kept as light (graphics-quality.md M1): the tone curve, the
    // look and the encoding are the frame's last pass's
    // (SceneRenderer::DrawPost), once for the whole picture. Held within
    // what a half float holds.
    FragColor = vec4(min(max(radiance, vec3(0.0)), vec3(60000.0)), written);
    FragDisplay = vec4(0.0, 0.0, 0.0, written);
}
)GLSL";

    // What a SpriteRenderer is drawn by (ui-objects.md D4): no light, no
    // shadow, no tone curve, so a "#FF0000" sprite is that red on screen
    // whatever the sun is doing. A program of its own rather than the lit one
    // with its light switched off, because a sprite has none of the lit
    // program's inputs — no normal, no material, no shadow to receive.
    // A path-traced frame's depth: where each opaque mesh is, and no colour.
    // After the version line and WorldBendGlsl, as the object program's.
    const char* kDepthOnlyVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
uniform mat4 u_mvp;
uniform mat4 u_model;
invariant gl_Position;
void main()
{
    gl_Position = BendClip(u_mvp * vec4(aPos, 1.0), (u_model * vec4(aPos, 1.0)).xz);
}
)GLSL";

    const char* kDepthOnlyFragmentShader = R"GLSL(
#version 330 core
void main()
{
}
)GLSL";

    // A mesh file's triangles' edges over its surface (RasterDebug's
    // partEdges): each point drawn a thousandth of the way to the eye, which
    // moves it nowhere on the screen, so an edge is not lost in the faces it
    // lies between.
    const char* kPartEdgesVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 u_mvp;
uniform vec4 u_eyeInClip;
void main()
{
    gl_Position = mix(u_mvp * vec4(aPos, 1.0), u_eyeInClip, 0.001);
}
)GLSL";

    const char* kPartEdgesFragmentShader = R"GLSL(
#version 330 core
layout(location = 0) out vec4 FragColor;
uniform vec3 u_color;
void main()
{
    FragColor = vec4(u_color, 1.0);
}
)GLSL";

    // The screen's albedo (photoreal.md M4a), drawn by a program of its own
    // (M6c): what the object program's albedo branch wrote, to the bit — the
    // same colour, image laid on as the object program lays it, metal and
    // mirror test — with none of its light, so a city's thousands of
    // sections cost their draws and little more.
    const char* kScreenVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
// A game-made mesh's section colour, linear, where it is drawn whole; white
// (the attribute's value when no array gives it) for everything else.
layout(location = 3) in vec3 aSectionColor;
uniform mat4 u_mvp;
out vec2 vUv;
flat out vec3 vSectionColor;
void main()
{
    gl_Position = u_mvp * vec4(aPos, 1.0);
    vUv = aUv;
    vSectionColor = aSectionColor;
}
)GLSL";

    const char* kScreenFragmentShaderHead = R"GLSL(#version 330 core
in vec2 vUv;
flat in vec3 vSectionColor;
uniform vec4 u_color;
uniform int u_hasTexture;
uniform sampler2D u_texture;
uniform vec2 u_tiling;
uniform int u_stochastic;
uniform float u_roughness;
uniform float u_metallic;
uniform int u_hasMetallicRoughnessMap;
uniform sampler2D u_metallicRoughnessMap;
uniform float u_transmission;
uniform float u_objectNumber;
layout(location = 0) out vec4 FragColor;
layout(location = 1) out float ObjectNumber;
const float kSpecularReflectance = 0.04;
)GLSL";

    const char* kScreenFragmentShaderMain = R"GLSL(
void main()
{
    vec2 st = vUv * u_tiling;
    float roughness = u_roughness;
    float metallic = u_metallic;
    if (u_hasMetallicRoughnessMap == 1)
    {
        vec4 texel = SampleLaidOn(u_metallicRoughnessMap, st);
        roughness = roughness * texel.g;
        metallic = metallic * texel.b;
    }
    // As the tracer's real-time kernel writes it: a metal's is its
    // reflection's colour, and none is darker than 0.03.
    vec3 albedo = DecodeSrgb(u_color.rgb) * vSectionColor;
    if (u_hasTexture == 1)
    {
        albedo = albedo * DecodeSrgb(SampleLaidOn(u_texture, st).rgb);
    }
    if (metallic > 0.0)
    {
        albedo = albedo * (1.0 - metallic) + mix(vec3(kSpecularReflectance), albedo, metallic) * metallic;
    }
    FragColor = vec4(max(albedo, vec3(0.03)), 1.0);
    // Negative where the tracer sees a mirror image rather than the surface
    // (smooth glass, a smooth metal: the kernel's IsMirrorLike), whose albedo
    // is the image's and not this one (photoreal.md M4b).
    bool isMirror = roughness < 0.2 && (u_transmission >= 0.5 || metallic >= 0.5);
    ObjectNumber = isMirror ? -u_objectNumber : u_objectNumber;
}
)GLSL";

    // After the version line and WorldBendGlsl.
    const char* kSpriteVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
uniform mat4 u_mvp;
uniform mat4 u_model;
out vec2 vUv;
void main()
{
    gl_Position = BendClip(u_mvp * vec4(aPos, 1.0), (u_model * vec4(aPos, 1.0)).xz);
    vUv = aUv;
}
)GLSL";

    const char* kSpriteFragmentShader = R"GLSL(
#version 330 core
in vec2 vUv;
// What the quad shows: the SpriteShape below.
uniform int u_shape;
// "#RRGGBB" as it was written (encoded), and the opacity.
uniform vec4 u_color;
uniform sampler2D u_texture;
// Half the quad's size in world units, so a shape keeps its proportions on a
// quad of any aspect: a rounded corner stays round on a 4:1 button.
uniform vec2 u_halfSize;
// The glyph atlas's value on an outline (GlyphAtlas::EdgeValue).
uniform float u_glyphEdge;
// How far either side of the outline a glyph's edge fades, in the field's
// units (TextRendererSpec::softness, game-ui.md M7); 0 for a pixel's edge.
uniform float u_glyphSoftness;
// A UI sprite's backdrop (game-ui.md M8): when this draw is it, the shape is
// filled with the blurred picture behind it, read where the fragment stands
// on the target, and the sprite is drawn over that next.
uniform int u_isBackdrop;
// Where the rectangle drawn into begins, in the framebuffer's pixels: 0 in the
// picture, the window's rectangle for a UI layer drawn apart.
uniform vec2 u_backdropOrigin;
uniform sampler2D u_backdrop;
uniform vec2 u_targetSize;
// What a shape is drawn with beyond its kind (game-ui.md D4), each length a
// share of the quad's shorter half side: a box's or an image's corner
// radius; an arc's ring, as the radius to the middle of its band, half the
// band, the direction of its middle and half its sweep, the angles in
// radians clockwise from the right as the sprite is seen from its front; the
// width of the edge drawn inside it (0 for none) and that edge's colour,
// encoded as u_color's is; whether its inside is drawn; and how far in from
// its edge it fades.
uniform float u_cornerRadius;
uniform vec4 u_arc;
uniform float u_outlineWidth;
uniform vec3 u_outlineColor;
uniform int u_fill;
uniform float u_softness;
out vec4 FragColor;

vec3 DecodeSrgb(vec3 encoded)
{
    vec3 toe = encoded / 12.92;
    vec3 curve = pow((encoded + 0.055) / 1.055, vec3(2.4));
    return mix(curve, toe, vec3(lessThanEqual(encoded, vec3(0.04045))));
}

vec3 EncodeSrgb(vec3 linear)
{
    vec3 toe = linear * 12.92;
    vec3 curve = 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055;
    return mix(curve, toe, vec3(lessThanEqual(linear, vec3(0.0031308))));
}

// How much of this fragment a shape covers, from a distance that is negative
// inside it: half a pixel either side of the edge, measured by how fast the
// distance changes across the screen, so the edge is one pixel soft at every
// size and every distance from the camera. A soft shape, `soft` world units
// wider than a pixel, fades instead from its edge to that far inside it, so
// it still fits its quad, easing in and out as a shadow's edge does.
float Coverage(float signedDistance, float soft)
{
    float pixel = max(fwidth(signedDistance), 1e-6);
    float width = max(soft, pixel);
    float covered = clamp(0.5 - (signedDistance + 0.5 * (width - pixel)) / width, 0.0, 1.0);
    return (width > pixel) ? covered * covered * (3.0 - 2.0 * covered) : covered;
}

// A box `halfSize` either side of the centre, its corners rounded by `radius`.
float RoundedBoxDistance(vec2 position, vec2 halfSize, float radius)
{
    vec2 corner = abs(position) - halfSize + vec2(radius);
    return length(max(corner, 0.0)) + min(max(corner.x, corner.y), 0.0) - radius;
}

// An arc of a ring about the centre, its band `radius` out and `halfBand`
// either side of that, swept `halfSweep` either side of `middle`, its ends
// round: Inigo Quilez's sdArc, turned so the arc's middle is its axis.
// `point` has y down, as the angles are counted.
float ArcDistance(vec2 point, float radius, float halfBand, float middle, float halfSweep)
{
    vec2 towardMiddle = vec2(cos(middle), sin(middle));
    vec2 folded = vec2(abs(point.x * towardMiddle.y - point.y * towardMiddle.x), dot(point, towardMiddle));
    vec2 end = vec2(sin(halfSweep), cos(halfSweep));
    float toBand = (end.y * folded.x > end.x * folded.y) ? length(folded - end * radius) : abs(length(folded) - radius);
    return toBand - halfBand;
}

void main()
{
    // The fragment's place on the quad, in world units from its centre.
    vec2 centred = vUv * 2.0 - 1.0;
    vec2 position = centred * u_halfSize;
    float shorter = min(u_halfSize.x, u_halfSize.y);

    float coverage = 1.0;
    // How much of the fragment the shape covers, whatever its outline and
    // fill: where a backdrop is laid.
    float shapeCoverage = 1.0;
    vec3 color = u_color.rgb;
    if (u_shape == 3)
    {
        // An image, multiplied by the colour as reflectances are: decoded,
        // multiplied, encoded again, so white leaves it as it was drawn; its
        // corners rounded when it names a radius.
        vec4 texel = texture(u_texture, vUv);
        color = EncodeSrgb(DecodeSrgb(u_color.rgb) * DecodeSrgb(texel.rgb));
        float rounded = Coverage(RoundedBoxDistance(position, u_halfSize, u_cornerRadius * shorter), 0.0);
        shapeCoverage = (u_cornerRadius > 0.0) ? rounded : 1.0;
        coverage = texel.a * shapeCoverage;
    }
    else if (u_shape == 4)
    {
        // A glyph: the atlas holds how far each texel is from its outline, so
        // the edge is wherever that crosses u_glyphEdge, a pixel soft as the
        // shapes' are. One bake is sharp near and far. A soft one fades from
        // as far outside the outline as inside it, as a blurred copy's edge
        // does, never over less than a pixel.
        float field = texture(u_texture, vUv).r;
        if (u_glyphSoftness > 0.0)
        {
            float halfWidth = max(u_glyphSoftness, 0.5 * fwidth(field));
            coverage = smoothstep(u_glyphEdge - halfWidth, u_glyphEdge + halfWidth, field);
        }
        else
        {
            coverage = Coverage(u_glyphEdge - field, 0.0);
        }
        shapeCoverage = coverage;
    }
    else
    {
        // A shape the shader draws, by its distance in world units, negative
        // inside it.
        float signedDistance;
        if (u_shape == 1)
        {
            // The ellipse the quad holds, a circle on a square one. Its
            // implicit function, not its exact distance, but Coverage divides
            // by its own rate of change, which is what makes the edge even all
            // round; in world units, so an outline is as wide as a box's.
            signedDistance = (length(centred) - 1.0) * shorter;
        }
        else if (u_shape == 5)
        {
            signedDistance =
                ArcDistance(vec2(position.x, -position.y), u_arc.x * shorter, u_arc.y * shorter, u_arc.z, u_arc.w);
        }
        else
        {
            // A box, its corners rounded by u_cornerRadius of its shorter half
            // side: a square names none, a rounded box a half.
            signedDistance = RoundedBoxDistance(position, u_halfSize, u_cornerRadius * shorter);
        }
        float soft = u_softness * shorter;
        float covered = Coverage(signedDistance, soft);
        // A plain square is the quad itself, its edge the rasteriser's.
        bool isPlainQuad = u_shape == 0 && u_cornerRadius <= 0.0 && soft <= 0.0;
        coverage = isPlainQuad ? 1.0 : covered;
        shapeCoverage = coverage;

        // What lies further in than the edge is the inside, a pixel soft where
        // the two meet.
        float outline = u_outlineWidth * shorter;
        float inside = Coverage(signedDistance + outline, 0.0);
        if (outline > 0.0)
        {
            if (u_fill == 1)
            {
                color = mix(u_outlineColor, u_color.rgb, inside);
            }
            else
            {
                color = u_outlineColor;
                coverage = coverage * (1.0 - inside);
            }
        }
        else if (u_fill == 0)
        {
            coverage = 0.0;
        }
    }

    if (u_isBackdrop == 1)
    {
        // The blurred picture behind it, over the whole shape.
        if (shapeCoverage <= 0.0)
        {
            discard;
        }
        FragColor = vec4(texture(u_backdrop, (gl_FragCoord.xy - u_backdropOrigin) / u_targetSize).rgb, shapeCoverage);
        return;
    }
    float alpha = u_color.a * coverage;
    if (alpha <= 0.0)
    {
        discard;
    }
    FragColor = vec4(color, alpha);
}
)GLSL";

    // The u_shape a SpriteRenderer's sprite names: one of the shapes the
    // shader draws, or an image of the project's.
    enum class SpriteShape
    {
        Square = 0,
        Circle = 1,
        Rounded = 2,
        Image = 3,
        Glyph = 4,
        Arc = 5,
    };

    SpriteShape SpriteShapeOf(const std::string& spriteName)
    {
        if (spriteName == "circle")
        {
            return SpriteShape::Circle;
        }
        if (spriteName == "rounded")
        {
            return SpriteShape::Rounded;
        }
        if (spriteName == "arc")
        {
            return SpriteShape::Arc;
        }
        if (spriteName == "square" || spriteName.empty())
        {
            return SpriteShape::Square;
        }
        return SpriteShape::Image;
    }

    // An arc's ring as the sprite program takes it (u_arc): the radius to the
    // middle of its band and half the band, as shares of the quad's shorter
    // half side, the band reaching the quad's edge; the direction of its
    // middle; and half its sweep, at most half a turn, the whole ring.
    glm::vec4 ArcUniform(const SpriteRendererComponent& sprite)
    {
        float thickness = std::isfinite(sprite.thickness) ? std::clamp(sprite.thickness, 0.001f, 1.0f) : 0.2f;
        float start = std::isfinite(sprite.startDegrees) ? sprite.startDegrees : 0.0f;
        float end = std::isfinite(sprite.endDegrees) ? sprite.endDegrees : 360.0f;
        float sweep = std::clamp(end - start, 0.0f, 360.0f);
        float middle = glm::radians(start + 0.5f * sweep);
        return glm::vec4(1.0f - 0.5f * thickness, 0.5f * thickness, middle, glm::radians(0.5f * sweep));
    }

    // A share of the quad's shorter half side, as a sprite's field names it:
    // from 0 to 1, and 0 for one that is not a number.
    float ShareOf(float value)
    {
        return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
    }

    // The fill light a scene that names none is lit by: the object shader's
    // kDefaultAmbient, where its value is derived.
    constexpr float kDefaultAmbient = LightingConstants::DefaultAmbient;

    // The Scene view's shadow region follows the editor camera: centred on its
    // focus point, this many times its distance across in radius, so zooming out
    // keeps showing shadows rather than the edge of the map.
    constexpr float kSceneShadowRadiusPerDistance = 1.5f;

    // The texture unit the shadow map is sampled from. The entity's texture is
    // on unit 0, and the two are different sampler types, which one unit may
    // not carry at once, so each has its unit for good.
    constexpr int kShadowTextureUnit = 1;
    // The unit a UI sprite's blurred backdrop is read from (game-ui.md M8):
    // the traced composite's albedo's, which that pass binds again each frame
    // before the UI layer is drawn and never needs after.
    constexpr int kSpriteBackdropUnit = 7;
    constexpr float kPiFloat = 3.14159265358979f;
    // The physical sky's table, for the sky pass: past the composite's 2-4.
    constexpr int kSkyTextureUnit = 5;
    // How far a moving sun rises or sets before its sky's tables are built
    // again (sands-engine.md E6): a step no eye sees in the sky, where a
    // build is about 35 ms of a core.
    constexpr float kSkySunStepDegrees = 0.1f;
    // How far the sun may stand from the one its tables were asked for when
    // its light changes, for the tables to be scaled to the new light rather
    // than built again at once (sands-engine.md E42): further is another sun
    // altogether, as the moon is when it takes the sky over, whose own sky
    // must not wait a build.
    constexpr float kSkyLightJumpDegrees = 1.0f;
    // A heightfield's levels (sands-engine.md E3b): level 0 is drawn out to
    // this many of its nodes from the camera, each level twice as far as the
    // one before, and a level's points start sliding onto the next's at this
    // share of its distance. A node is drawn where its nearest point is
    // within its level's range, so its far corner is at most the range and
    // the node's diagonal away, 2.5 + 1.42 nodes; the next level's points
    // start sliding at its share of twice the range, 5 nodes of this one,
    // so the start must be past 3.92 / 5 = 0.78 for a node's far side to be
    // nearer than the next level's slide starts, and two levels to meet
    // without a seam. 0.8 keeps that and slides over a fifth of a level's
    // range (E22; 0.85 before it).
    constexpr float kHeightfieldFirstRangeInNodes = 2.5f;
    constexpr float kHeightfieldMorphStart = 0.8f;
    // With detail (E19a), levels finer than level 0 are drawn near the
    // camera, each half the one before, until a quad is the detail's
    // spacing, and at most this many: a 1 m heightfield with 10 cm detail,
    // its nodes of 32 samples drawn as 40 quads (HeightfieldGlsl, E22),
    // draws 10 cm quads within 10 m, 20 cm within 20 m, 40 cm within 40 m.
    // Each of the sun's cascades draws them no finer than the level the
    // picture draws the nearest ground it shadows at (PlaceHeightfields):
    // cast coarser, a pile's foot curving up under 50 cm quads stood below
    // them and was shadowed in patches (E19c), and cast finest in every
    // cascade, they were 1.2 ms of Sands' P3 frame (E19a).
    constexpr int kHeightfieldMostDetailLevels = 4;
    // The level of quads half a sample across, which E19a cast every
    // cascade at (set_raster_debug's heightfieldsCastAsDrawn off).
    constexpr int kHeightfieldHalfSampleLevel = -1;
    // The parts a node is drawn in when not all of it is its own to draw
    // (HeightfieldNode::part, E58): one of its four quarters, where a child
    // is chosen from in another quarter's place (ChooseHeightfieldNodes) or
    // another quarter holds a fine node (SplitHeightfieldNodes), or one of a
    // quarter's four sixteenths, where another of them is a fine node
    // (SplitHeightfieldNodes). The patch's indices are laid a sixteenth after
    // another, the four of a quarter together (MakeHeightfieldPatch), so
    // every part is one range of them, and a pass draws the nodes in a group
    // for each: the whole ones, then a quarter after another, then a
    // sixteenth after another. The fine nodes are a group of their own
    // before those, the twenty-second (DrawHeightfieldNodes).
    constexpr int kHeightfieldQuarters = 4;
    constexpr int kHeightfieldSixteenthsPerQuarter = 4;
    constexpr int kHeightfieldSixteenths = kHeightfieldQuarters * kHeightfieldSixteenthsPerQuarter;
    constexpr int kHeightfieldNodeGroups = 1 + kHeightfieldQuarters + kHeightfieldSixteenths;
    // A heightfield's fine window (Heightfield.h, sands-engine.md E58). The
    // textures a vertex stage reads once the window's is among them, the
    // sun's depth program's count: a machine that allows fewer draws no
    // window. Its texture's anisotropy, at the most. The share of a reach
    // within which the window, and its nodes, are whole: they give way over
    // the rest. How far inside the distance at which the finest level's own
    // points begin to slide the fine nodes stop, so that a fine node's
    // parent stands still. How far a fine node's box is grown along X and Z
    // for the view's test, and how far over its heights it reaches; how many
    // frames the nodes' reach takes to be drawn in or let out all the way;
    // and the least it is handed to a shader as, which divides by it.
    constexpr int kHeightfieldVertexSamplersWithFine = 7;
    constexpr float kHeightfieldFineAnisotropy = 8.0f;
    constexpr float kHeightfieldFineWholeWithin = 0.8f;
    constexpr float kHeightfieldFineInsideSlideMetres = 0.5f;
    constexpr float kHeightfieldFineViewMarginMetres = 1.0f;
    constexpr float kHeightfieldFineBoxAboveMetres = 0.01f;
    constexpr float kHeightfieldFineReachFrames = 50.0f;
    constexpr float kHeightfieldFineLeastReachMetres = 0.001f;
    // An entity's normal map and metallic-roughness map (photoreal.md M3a):
    // past the shadow map's raw-depth unit (SunShadowMap, its unit plus 6).
    constexpr int kNormalMapUnit = 8;
    // A heightfield's far shadow (TerrainShadow): the first unit past the
    // sixteen the object program was once held to.
    constexpr int kTerrainShadowUnit = 16;
    // The sky all round (UpdateSkyCube).
    constexpr int kSkyCubeUnit = 17;
    // The lamps' shadow atlas (DrawLampShadows).
    constexpr int kLampShadowUnit = 18;
    // A file's part's glow and occlusion maps (graphics-quality.md M5).
    constexpr int kEmissiveMapUnit = 19;
    constexpr int kOcclusionMapUnit = 20;
    // The shade dust casts (DustShadow).
    constexpr int kDustShadowUnit = 21;
    // What is behind a frosted part (BehindGlass): past the last pass's.
    constexpr int kBehindUnit = 24;
    // What a polished floor mirrors (DrawFloorMirror).
    constexpr int kFloorMirrorUnit = 25;
    // A see-through part this rough or rougher is frosted: it spreads what is
    // behind it by its roughness squared, so far to either side for one as
    // rough as can be.
    constexpr float kFrostedRoughness = 0.3f;
    constexpr float kFrostedMetres = 0.1f;
    // Spread less than this many pixels it is drawn as clear glass is, and the
    // picture behind it is not taken for it; and over this many its shader
    // reads that picture's mips (BehindSpread's level).
    constexpr float kLeastFrostPixels = 0.8f;
    constexpr float kFrostMipPixels = 3.3f;
    // A face's side, the frames a cube is kept, and its levels.
    constexpr int kSkyCubeSide = 64;
    constexpr int kSkyCubeFramesKept = 12;
    constexpr int kSkyCubeLevels = 7;
    // A ground's grid in the world cube: its points a side, how far apart
    // they lie round the camera and how much of the way out they widen by,
    // and how many faces it is drawn before it is made again: sixty, or a
    // round of them once the camera has moved this far from its middle.
    constexpr int kWorldCubeGroundPoints = 113;
    constexpr float kWorldCubeGroundNearMetres = 0.25f;
    constexpr float kWorldCubeGroundWidening = 3.2f;
    constexpr int kWorldCubeGroundFaces = 60;
    constexpr int kWorldCubeGroundRound = 6;
    constexpr float kWorldCubeGroundMovedMetres = 0.75f;
    // A plane in the world cube, the sea or a level ground: how far out from
    // the camera it goes, inside the cube's far plane, and how far under a
    // camera that is at it or below it it is laid, past the cube's near one.
    constexpr float kWorldCubePlaneMetres = 29000.0f;
    constexpr float kWorldCubePlaneUnderMetres = 0.5f;

    // What a surface reflects of the sky (graphics-quality.md M3): the sky
    // toward where it looks, from the cube, a coarser level the rougher it
    // is; with no cube, the fill, as before. Only the sky's side of a
    // reflection: below the horizon it is the ground's bounce.
    const char* kSkyCubeGlsl = R"GLSL(
uniform samplerCube u_skyCube;
uniform int u_hasSkyCube;
// What the cube's light is times, to stand beside the fill: the fill's
// strength.
uniform float u_skyCubeScale;
// How much of the cube is taken: all of it under a clear sky, and less as
// the clouds close over, which the cube does not hold. Under an overcast the
// sky that is seen is the clouds', and the fill is nearer its colour.
uniform float u_skyCubeShare;
// Whether the cube holds the world's ground (UpdateWorldCube): then it is read
// under the horizon too, where it shows the ground round the camera.
uniform int u_skyCubeHasGround;
vec3 SkyLight(vec3 toward, float roughness, vec3 fill)
{
    if (u_hasSkyCube == 0)
    {
        return fill;
    }
    // Never under the horizon: there the cube holds the sky program's
    // ground, and the bounce is what is reflected.
    vec3 up = normalize(vec3(toward.x, max(toward.y, 0.02), toward.z));
    vec3 sky = u_skyCubeScale * textureLod(u_skyCube, up, 6.0 * clamp(roughness, 0.0, 1.0)).rgb;
    return mix(fill, sky, u_skyCubeShare);
}
// Whether the fill is taken from the cube (graphics-quality.md M5's list, the
// fill all round): where it holds the world's ground, the light that reaches a
// face from every way it looks, sky and ground and what stands round, in place
// of the scene's one fill or its sky-and-ground two.
uniform int u_cubeFill;
// The cube's light over the half of it a face looks into, by the cosine: five
// of its coarse levels' taps, the normal's and four leaning off it, each the
// mean of a wide cone.
vec3 CubeFill(vec3 normal, vec3 fill, vec3 ambient)
{
    if (u_cubeFill == 0 || u_hasSkyCube == 0 || u_skyCubeHasGround == 0)
    {
        return fill;
    }
    vec3 side = normalize(abs(normal.y) < 0.9 ? cross(normal, vec3(0.0, 1.0, 0.0)) : cross(normal, vec3(1.0, 0.0, 0.0)));
    vec3 other = cross(normal, side);
    const float kLevel = 4.5;
    // Leaning 60 degrees off the normal: a cosine of a half, by the cosine
    // weighted twice the normal's share against each of the four.
    vec3 light = 2.0 * textureLod(u_skyCube, normal, kLevel).rgb;
    light += textureLod(u_skyCube, normalize(normal + 1.732 * side), kLevel).rgb;
    light += textureLod(u_skyCube, normalize(normal - 1.732 * side), kLevel).rgb;
    light += textureLod(u_skyCube, normalize(normal + 1.732 * other), kLevel).rgb;
    light += textureLod(u_skyCube, normalize(normal - 1.732 * other), kLevel).rgb;
    light /= 6.0;
    // As bright as the scene's own fill is tuned, the cube's mean all round
    // its measure: the cube gives the fill its way and its colour, which way
    // the sky and the ground and what stands round are, and the scene keeps
    // how strong it is. Its ground is unshadowed and would lift every shade.
    vec3 around = vec3(0.0);
    around += textureLod(u_skyCube, vec3(1.0, 0.0, 0.0), 6.0).rgb + textureLod(u_skyCube, vec3(-1.0, 0.0, 0.0), 6.0).rgb;
    around += textureLod(u_skyCube, vec3(0.0, 1.0, 0.0), 6.0).rgb + textureLod(u_skyCube, vec3(0.0, -1.0, 0.0), 6.0).rgb;
    around += textureLod(u_skyCube, vec3(0.0, 0.0, 1.0), 6.0).rgb + textureLod(u_skyCube, vec3(0.0, 0.0, -1.0), 6.0).rgb;
    const vec3 kLuminance = vec3(0.2126, 0.7152, 0.0722);
    float aroundLight = max(dot(around / 6.0, kLuminance), 1e-6);
    vec3 shaped = light * (dot(ambient, kLuminance) / aroundLight);
    return mix(fill, shaped, u_skyCubeShare);
}

// What a surface reflects toward `toward`: the ground's bounce `ground` under
// the horizon and the sky over it, `skyShare` of it the sky's; where the cube
// holds the world's ground, the cube all round.
vec3 ReflectedLight(vec3 toward, float roughness, vec3 fill, vec3 ground, float skyShare)
{
    if (u_hasSkyCube == 1 && u_skyCubeHasGround == 1)
    {
        vec3 seen = u_skyCubeScale * textureLod(u_skyCube, normalize(toward), 6.0 * clamp(roughness, 0.0, 1.0)).rgb;
        return mix(mix(ground, fill, skyShare), seen, u_skyCubeShare);
    }
    return mix(ground, SkyLight(toward, roughness, fill), skyShare);
}
)GLSL";
    // The world cube's program (UpdateWorldCube), after the version line: a
    // mesh by its model, a ground's grid by none.
    const char* kWorldCubeVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 u_viewProjection;
uniform mat4 u_model;
uniform mat3 u_normalMatrix;
out vec3 vWorldPosition;
out vec3 vNormal;
void main()
{
    vec4 world = u_model * vec4(aPos, 1.0);
    vWorldPosition = world.xyz;
    vNormal = u_normalMatrix * aNormal;
    gl_Position = u_viewProjection * world;
}
)GLSL";

    // Lit as the object program lights a surface, its sun and its fill, and
    // hazed and tinted over distance as it is, in light before the camera's
    // exposure over the fill's strength, as the sky cube holds its light; the
    // sea as its own pass lights it (kSeaShader), and hazed as it is.
    const char* kWorldCubeFragmentShader = R"GLSL(
in vec3 vWorldPosition;
in vec3 vNormal;
out vec4 FragColor;
uniform vec4 u_color;
uniform int u_hasTexture;
uniform sampler2D u_texture;
uniform vec3 u_sunDirection;
uniform vec3 u_sunLight;
uniform vec3 u_ambient;
uniform float u_fillStrength;
uniform vec3 u_eye;
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
uniform int u_hasDistanceTint;
uniform vec3 u_distanceTint;
uniform float u_distanceTintAmount;
uniform float u_distanceTintStart;
uniform float u_distanceTintDistance;
// The sea, drawn after everything else: the sky it mirrors, off the sky's own
// cube, and how much of what lies under it it covers.
uniform int u_isSea;
uniform samplerCube u_sky;
uniform vec3 u_seaDeep;
uniform float u_seaReflection;
uniform float u_seaShare;
vec3 DecodeSrgb(vec3 encoded)
{
    vec3 toe = encoded / 12.92;
    vec3 curve = pow((encoded + 0.055) / 1.055, vec3(2.4));
    return mix(curve, toe, vec3(lessThanEqual(encoded, vec3(0.04045))));
}
// The water along a ray from the eye, as the picture's is on the mean over its
// waves, since a face's pixel is a degree and a half: the deep's colour, a
// share of the light the sky gives over the horizon, and over it the sky the
// water mirrors. A wave turns some of its faces to the eye however low it is
// seen, so the mirrored share rises toward the horizon by a cube where still
// water's is Schlick's fifth power, and stops short of all of it.
vec3 SeaLight(vec3 ray)
{
    vec3 horizon = textureLod(u_sky, vec3(1.0, 0.1, 0.0), 2.0).rgb + textureLod(u_sky, vec3(-1.0, 0.1, 0.0), 2.0).rgb +
                   textureLod(u_sky, vec3(0.0, 0.1, 1.0), 2.0).rgb + textureLod(u_sky, vec3(0.0, 0.1, -1.0), 2.0).rgb;
    float skyLight = dot(0.25 * horizon, vec3(0.2126, 0.7152, 0.0722));
    vec3 mirrored = textureLod(u_sky, vec3(ray.x, max(-ray.y, 0.1), ray.z), 1.0).rgb;
    float facing = max(-ray.y, 0.18);
    return mix(u_seaDeep * skyLight, mirrored, u_seaReflection * (0.02 + 0.98 * pow(1.0 - facing, 3.0)));
}
void main()
{
    vec3 normal = normalize(vNormal);
    vec3 surface = DecodeSrgb(u_color.rgb);
    if (u_hasTexture == 1)
    {
        // The texture's mean colour, its coarsest level: a face's pixel is a
        // degree and a half.
        surface = surface * DecodeSrgb(textureLod(u_texture, vec2(0.5), 20.0).rgb);
    }
    float sun = max(dot(normal, u_sunDirection), 0.0) * TerrainSunVisibility(vWorldPosition);
    vec3 lit = surface * (u_sunLight * sun + u_ambient);
    float distance = length(vWorldPosition - u_eye);
    if (u_isSea == 1)
    {
        // The sky's light given back, so held against the sky's as it is seen,
        // whatever the fill's strength makes of the two.
        lit = u_fillStrength * SeaLight(normalize(vWorldPosition - u_eye));
    }
    else if (u_hasDistanceTint == 1)
    {
        float past = max(distance - u_distanceTintStart, 0.0);
        lit = lit * mix(vec3(1.0), u_distanceTint, u_distanceTintAmount * (1.0 - exp(-past / u_distanceTintDistance)));
    }
    if (u_hasHaze == 1)
    {
        float past = max(distance - u_hazeStart, 0.0);
        lit = mix(lit, u_hazeRadiance, u_hazeAmount * (1.0 - exp(-past / u_hazeDistance)));
    }
    if (u_hasAir == 1)
    {
        lit = ThroughAir(lit, normalize(vWorldPosition - u_eye), AirTaken(u_eye, vWorldPosition));
    }
    FragColor = vec4(lit / max(u_fillStrength, 1e-3), (u_isSea == 1) ? u_seaShare : 1.0);
}
)GLSL";
    constexpr int kMetallicRoughnessMapUnit = 9;
    // A ground layer's chunks and texels (GroundLayer.h): past the aerial
    // perspective's 10 and 11, and the path tracer's composite's 12.
    constexpr int kGroundLayerChunkUnit = GroundLayerGlsl::ChunkUnit;
    constexpr int kGroundLayerTexelUnit = GroundLayerGlsl::TexelUnit;
    // And its coverage (E3c): the composite's bloom unit, which only the
    // composite reads, so the object program's units stay under 16.
    constexpr int kGroundLayerCoverageUnit = GroundLayerGlsl::CoverageUnit;
    // And its marks (E19b): the composite's screen-depth unit, as the
    // coverage is. Which chunk keeps them where is the second number of a
    // chunk's texel, on the chunks' unit (E58).
    constexpr int kGroundLayerMarkUnit = 12;
    // The clouds' pattern (Sands E35): the sky's table's unit, which the
    // object program reads nothing from, its sixteenth; and the one past it
    // in the sky program, which reads only its table.
    constexpr int kObjectCloudPatternUnit = 5;
    constexpr int kSkyCloudPatternUnit = 6;
    // A volume of clouds' transmittance beside its picture (Sands E51), in
    // the sky program, which reads nothing else there: a UI sprite's
    // backdrop's unit, which its pass binds again before it reads it.
    constexpr int kSkyCloudThroughUnit = 7;
    // The pattern's texels across, a side; its lattice's cells across at its
    // coarsest octave, and how many octaves it sums at most (a scene's
    // "detail", Sands E44, 5 unless named), each twice as fine and half as
    // strong as the one before.
    constexpr int kCloudPatternSize = 512;
    constexpr int kCloudPatternCells = 4;
    constexpr int kCloudPatternOctaves = 5;
    // How far toward the sun across the layer, as a share of the pattern's
    // size, a cloud is looked for that shades the one seen; and the sun's
    // light on a cloud's lit side and in its own shade, as shares of the
    // light it gives a surface facing it.
    constexpr float kCloudSunwardShare = 0.03f;
    // How wide, as a share of the pattern's size, the underside of a cloud
    // drawn as a picture's is (Sands E44).
    constexpr float kCloudUndersideShare = 0.05f;
    // The stars (Sands E46): the cells each side of their cube is cut into,
    // a cell some 1.4 degrees across at a face's middle, and the share of
    // the cells that hold a star at a density of 1: 6 x 64 x 64 x 0.17, some
    // 4,000 round the whole sky.
    constexpr float kStarCellsPerSide = 64.0f;
    constexpr float kStarShare = 0.17f;
    // How much brighter than a white level surface is lit the brightest star
    // is: a light of its own, so it stands out white on a dark sky, as the
    // lit sand at a white surface's light would not.
    constexpr float kStarBrightest = 6.0f;
    // The cells a side of the finer cube is cut into that holds the stars
    // gathered in a Milky Way.
    constexpr float kMilkyWayStarCells = 120.0f;
    constexpr float kCloudLitShare = 0.8f;
    constexpr float kCloudShadeShare = 0.25f;
    // A volume of clouds' ground (Sands E51) where the scene names no bounce
    // colour and has no physical sky's: a grey's.
    constexpr float kCloudGroundAlbedo = 0.3f;

    // An offset of `metres` in repeats of `repeat` metres, kept within one,
    // so a wind that blows all day does not wear the floats' precision away.
    float WrappedRepeats(double metres, double repeat)
    {
        double repeats = metres / repeat;
        return static_cast<float>(repeats - std::floor(repeats));
    }

    // A pattern over the world's X and Z drawn long (Sands E50): the frame
    // that takes a point to its place, in repeats of `size` metres across the
    // clouds' length and `stretch` times that along it, which lies along the
    // scene's `stretchAlong` (the world's X unless named); and where the
    // scene's offset has moved it there, kept within one repeat each way. A
    // stretch of 1 along X is the frame the layer always had.
    void CloudFrameFor(const EnvironmentSpec& environment, float size, glm::mat2& outFrame, glm::vec2& outOffset)
    {
        float stretch =
            std::isfinite(environment.cloudStretch) ? std::clamp(environment.cloudStretch, 1.0f, 50.0f) : 1.0f;
        glm::vec2 lengthward(1.0f, 0.0f);
        glm::vec2 namedLengthward(environment.cloudStretchAlongX, environment.cloudStretchAlongZ);
        if (std::isfinite(namedLengthward.x) && std::isfinite(namedLengthward.y) &&
            glm::length(namedLengthward) > 1e-6f)
        {
            lengthward = glm::normalize(namedLengthward);
        }
        glm::vec2 widthward(-lengthward.y, lengthward.x);
        double lengthRepeat = static_cast<double>(size) * static_cast<double>(stretch);
        double widthRepeat = static_cast<double>(size);
        outFrame = glm::mat2(glm::vec2(static_cast<float>(lengthward.x / lengthRepeat),
                                       static_cast<float>(widthward.x / widthRepeat)),
                             glm::vec2(static_cast<float>(lengthward.y / lengthRepeat),
                                       static_cast<float>(widthward.y / widthRepeat)));
        double offsetX = static_cast<double>(environment.cloudOffsetX);
        double offsetZ = static_cast<double>(environment.cloudOffsetZ);
        outOffset = glm::vec2(
            WrappedRepeats(static_cast<double>(lengthward.x) * offsetX + static_cast<double>(lengthward.y) * offsetZ,
                           lengthRepeat),
            WrappedRepeats(static_cast<double>(widthward.x) * offsetX + static_cast<double>(widthward.y) * offsetZ,
                           widthRepeat));
    }
    // A Partial chunk's entry when it keeps no texels.
    constexpr GLushort kGroundLayerCoverageEntry = 65535;
    // The screen's albedo's samples a pixel: GameRenderTarget's, so its depth
    // can be copied into the target's (photoreal.md M4a).
    constexpr GLsizei kScreenAlbedoSamples = 4;

    // The physical sky behind the Game view (photoreal.md M2a): a triangle
    // covering the target, each pixel's direction read off the inverse of the
    // camera's view and projection, the sky-view table at it (Atmosphere's
    // mapping, which the tracer's kernels repeat), the sun's disk where the
    // direction falls inside it, and the camera's exposure and tone curve as
    // every lit surface has them.
    const char* kSkyVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // After the version line and WorldBendGlsl.
    const char* kSkyFragmentShaderHead = R"GLSL(
uniform mat4 u_inverseViewProjection;
uniform vec2 u_viewportSize;
uniform vec3 u_sunDirection;
uniform vec3 u_sunDisk;
uniform float u_sunDiskCosine;
uniform float u_exposure;
uniform int u_toneMapping;
uniform sampler2D u_skyView;
// A stylised horizon (Sands E33): the colour over its own luminance, how far
// the sky is taken toward it at the horizon (0, none, unless the scene names
// one), and the sine of the height it fades out by.
uniform vec3 u_horizonTint;
uniform float u_horizonAmount;
uniform float u_horizonSine;
// A painted sky (Sands E44): how far the sky is taken from the atmosphere's
// to it (0, none, unless the scene names one); its three colours, each lit
// as a level surface of it is; the sine of the height the middle one is
// at; and the sun's own light round the sun, and the angle it falls to a
// third by.
uniform float u_paintAmount;
uniform vec3 u_paintZenith;
uniform vec3 u_paintMiddle;
uniform vec3 u_paintHorizon;
uniform float u_paintMiddleSine;
uniform vec3 u_paintGlow;
uniform float u_paintGlowRadians;
// A haze over distance (Sands E35): the light it is, how far the sky is
// taken toward it at the horizon (0, none, unless the scene names one), and
// the sine of the height it fades out by. And the clouds' (kCloudGlsl): where
// the camera stands, the light of a cloud's side lit by the sun and of one
// in its own shade, and how far toward the sun across the layer a cloud is
// looked for that shades this one.
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeSine;
uniform vec3 u_cameraPosition;
uniform vec3 u_cloudLit;
uniform vec3 u_cloudShade;
uniform vec2 u_cloudSunward;
// Clouds drawn as a picture's (Sands E44): where the scene names a shade
// colour, the width in metres of the band along each cloud's edge farthest
// from the camera that is its shade, which a layer seen from below draws as
// the cloud's lowest edge, its underside, the rest of it lit, as a painter
// shades a cloud; 0 the shade where more cloud lies toward the sun, as
// before.
uniform float u_cloudUnderside;
// Clouds as a volume (Sands E51): their picture, marched at a smaller size,
// its light times the exposure it was marched with and its share of what is
// behind that shows through.
uniform sampler2D u_cloudPicture;
uniform sampler2D u_cloudThrough;
// How far a volume's outline is drawn as an edge (E70), 0 as it is marched.
uniform float u_cloudCrisp;
// Stars (Sands E46): the light of the brightest (black, none, unless the
// scene names them), the cells each side of a cube round the camera is cut
// into, the share of the cells that hold a star, and the angle a pixel
// spans, which a star's size is a share of.
uniform vec3 u_starLight;
uniform float u_starCells;
uniform float u_starShare;
uniform float u_starSize;
uniform float u_pixelAngle;
// A Milky Way: how far the sky is taken toward it where it is thickest (0,
// none, unless the scene names one), its body's and its heart's colour, lit
// as the paint's are, the pole of the circle it follows, the way it rises
// highest, and the angle its light falls to a third by to either side; and
// the cells the cube of its own fine stars is cut into.
uniform float u_milkyWayAmount;
uniform vec3 u_milkyWayColor;
uniform vec3 u_milkyWayHeart;
uniform vec3 u_milkyWayPole;
uniform vec3 u_milkyWayTop;
uniform float u_milkyWayWidth;
uniform float u_milkyWayStarCells;
// A moon: how much of it is there (0, none, unless the scene names one),
// where it stands, its half-width's angle, its face's and its seas' light,
// and its own light round it with the angle that falls to a third by.
uniform float u_moonAmount;
uniform vec3 u_moonDirection;
uniform float u_moonRadius;
uniform vec3 u_moonColor;
uniform vec3 u_moonShade;
uniform vec3 u_moonGlow;
uniform float u_moonGlowRadians;
// A grain in the sky (Sands E66e): its spread in the screen's range (0,
// none), and the angle a grain spans.
uniform float u_skyGrain;
uniform float u_skyGrainAngle;
out vec4 FragColor;
const float kPi = 3.14159265358979;
// The sky's shown luminance (its light times the exposure) the stars begin
// to fade at and are gone by (E85): a night's sky is well under the first,
// a day's well over the second.
const float kStarsGoneFrom = 0.06;
const float kStarsGoneBy = 0.2;

// Oklab (Bjorn Ottosson's) of a light and back, its lightness scaled with the
// cube root of the light, so it holds for a radiance as for a colour.
vec3 ToOklab(vec3 light)
{
    vec3 cone = vec3(dot(light, vec3(0.4122214708, 0.5363325363, 0.0514459929)),
                     dot(light, vec3(0.2119034982, 0.6806995451, 0.1073969566)),
                     dot(light, vec3(0.0883024619, 0.2817188376, 0.6299787005)));
    cone = pow(max(cone, vec3(0.0)), vec3(1.0 / 3.0));
    return vec3(dot(cone, vec3(0.2104542553, 0.7936177850, -0.0040720468)),
                dot(cone, vec3(1.9779984951, -2.4285922050, 0.4505937099)),
                dot(cone, vec3(0.0259040371, 0.7827717662, -0.8086757660)));
}

vec3 FromOklab(vec3 lab)
{
    vec3 cone = vec3(lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z,
                     lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z,
                     lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z);
    cone = cone * cone * cone;
    return max(vec3(dot(cone, vec3(4.0767416621, -3.3077115913, 0.2309699292)),
                    dot(cone, vec3(-1.2684380046, 2.6097574011, -0.3413193965)),
                    dot(cone, vec3(-0.0041960863, -0.7034186147, 1.7076147010))),
               vec3(0.0));
}

// Two of the paint's colours eased into each other (E85): mixed in Oklab, and
// where their hues cancel (a warm horizon under a blue sky) the colour the mix
// loses given back as lightness, up to the lighter one's, so the crossing is a
// pale glow and not a grey, as a clear sky's is.
vec3 PaintMix(vec3 from, vec3 to, float share)
{
    vec3 fromLab = ToOklab(from);
    vec3 toLab = ToOklab(to);
    vec3 mixed = mix(fromLab, toLab, share);
    float straightChroma = mix(length(fromLab.yz), length(toLab.yz), share);
    float lost = max(straightChroma - length(mixed.yz), 0.0) / max(straightChroma, 1e-6);
    mixed.x = mix(mixed.x, max(fromLab.x, toLab.x), min(lost, 1.0));
    return FromOklab(mixed);
}

// Atmosphere::SkyViewCoordinates.
vec2 SkyViewCoordinates(vec3 direction, vec3 sunDirection)
{
    float elevation = asin(clamp(direction.y, -1.0, 1.0));
    float v = 0.5 + 0.5 * ((elevation < 0.0) ? -1.0 : 1.0) * sqrt(abs(elevation) / (0.5 * kPi));
    vec2 sunward = (length(sunDirection.xz) > 1e-6) ? normalize(sunDirection.xz) : vec2(1.0, 0.0);
    float horizontalLength = length(direction.xz);
    float azimuthCosine = (horizontalLength > 1e-6) ? clamp(dot(direction.xz / horizontalLength, sunward), -1.0, 1.0)
                                                    : 1.0;
    return vec2(acos(azimuthCosine) / kPi, v);
}

// Three numbers between 0 and 1 for a cell of the stars' cube (E46), the
// same every frame: Jarzynski and Olano's PCG3D.
vec3 StarHash(vec3 cell)
{
    uvec3 value = uvec3(ivec3(cell) + ivec3(65536));
    value = value * 1664525u + 1013904223u;
    value.x += value.y * value.z;
    value.y += value.z * value.x;
    value.z += value.x * value.y;
    value ^= value >> 16u;
    value.x += value.y * value.z;
    value.y += value.z * value.x;
    value.z += value.x * value.y;
    return vec3(value) * (1.0 / 4294967296.0);
}

// The face of the cube round the camera a direction leaves through (0 to
// 5, in z) and where on it, -1 to 1 either way (in x and y); and back.
vec3 OnCubeFace(vec3 direction)
{
    vec3 across = abs(direction);
    if (across.x >= across.y && across.x >= across.z)
    {
        return vec3(direction.zy / across.x, (direction.x > 0.0) ? 0.0 : 1.0);
    }
    if (across.y >= across.z)
    {
        return vec3(direction.xz / across.y, (direction.y > 0.0) ? 2.0 : 3.0);
    }
    return vec3(direction.xy / across.z, (direction.z > 0.0) ? 4.0 : 5.0);
}

vec3 FromCubeFace(vec2 place, float face)
{
    if (face < 1.5)
    {
        return normalize(vec3((face < 0.5) ? 1.0 : -1.0, place.y, place.x));
    }
    if (face < 3.5)
    {
        return normalize(vec3(place.x, (face < 2.5) ? 1.0 : -1.0, place.y));
    }
    return normalize(vec3(place.x, place.y, (face < 4.5) ? 1.0 : -1.0));
}

// The stars' light toward a direction (E46): the one star of the cell it
// falls in, if that cell holds one, at a place of its own kept off the
// cell's edges, as a soft dot a pixel or two across; most faint, a few
// bright and a little larger, from a cool blue to a warm white. The cube is
// cut into `cells` a side, and `share` of them hold one.
vec3 StarLight(vec3 direction, float cells, float share)
{
    vec3 onFace = OnCubeFace(direction);
    vec2 cell = floor((onFace.xy * 0.5 + 0.5) * cells);
    vec3 first = StarHash(vec3(cell, onFace.z));
    if (first.x >= share)
    {
        return vec3(0.0);
    }
    vec3 second = StarHash(vec3(cell + vec2(4099.0, 8191.0), onFace.z));
    vec2 place = (cell + 0.2 + 0.6 * second.xy) / cells * 2.0 - 1.0;
    float apart = length(direction - FromCubeFace(place, onFace.z));
    float brightness = pow(first.y, 5.0);
    float radius = u_pixelAngle * (0.55 + 0.6 * brightness) * mix(1.0, u_starSize, brightness);
    float shape = exp(-(apart * apart) / (radius * radius));
    vec3 tint = mix(vec3(0.75, 0.85, 1.0), vec3(1.0, 0.9, 0.75), first.z);
    return tint * ((0.08 + 0.92 * brightness) * shape);
}

// The sky's grain (E66e): a cell of directions' own grain, -1 to 1, from an
// integer hash.
float SkyGrainHash(ivec3 cell)
{
    uvec3 place = uvec3(cell + ivec3(1 << 20));
    uint value = (place.x * 0x8da6b343u) ^ (place.y * 0xd8163841u) ^ (place.z * 0xcb1ab31fu);
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return float(value >> 8u) / 8388608.0 - 1.0;
}

// The grain toward a direction, `angle` across: the direction's cell in a
// grid a power of two of radians wide, the one no wider than the angle and
// the one twice that, blended by where it falls between them, so it keeps
// its place as the view turns and grows by halves without a jump; brought
// back to a spread of one.
float SkyGrain(vec3 direction, float angle)
{
    float level = log2(max(angle, 1e-5));
    float finer = exp2(floor(level));
    float blend = fract(level);
    float grain = mix(SkyGrainHash(ivec3(floor(direction / finer))),
                      SkyGrainHash(ivec3(floor(direction / (2.0 * finer))) + ivec3(7919, 104729, 1299709)), blend);
    return 1.7320508 * grain / max(length(vec2(1.0 - blend, blend)), 0.5);
}

// A smooth number between 0 and 1 over space: the eight corners' of a cell
// eased into each other, so nothing of it has an edge.
float SkyNoise(vec3 place)
{
    vec3 cell = floor(place);
    vec3 part = place - cell;
    part = part * part * part * (part * (part * 6.0 - 15.0) + 10.0);
    ivec3 corner = ivec3(cell);
    float low = mix(mix(SkyGrainHash(corner), SkyGrainHash(corner + ivec3(1, 0, 0)), part.x),
                    mix(SkyGrainHash(corner + ivec3(0, 1, 0)), SkyGrainHash(corner + ivec3(1, 1, 0)), part.x), part.y);
    float high = mix(mix(SkyGrainHash(corner + ivec3(0, 0, 1)), SkyGrainHash(corner + ivec3(1, 0, 1)), part.x),
                     mix(SkyGrainHash(corner + ivec3(0, 1, 1)), SkyGrainHash(corner + ivec3(1, 1, 1)), part.x), part.y);
    return 0.5 + 0.5 * mix(low, high, part.z);
}

// The Milky Way toward a direction: how much of the sky it covers, and how
// much of that is its heart's colour (0 to 1 each). A band round the sky
// whose course winds and whose width swells and thins, soft to both sides,
// its light gathered into a few long billows that lie along it, with a dark
// lane where it is broken: large soft shapes alone, as the painted sky's own
// are, none of a photograph's fine grain. Its noise is read along the band
// and across it, so its shapes are drawn out the way it runs, on a turned
// lattice, so none of them has a side.
vec2 MilkyWay(vec3 direction)
{
    float across = asin(clamp(dot(direction, u_milkyWayPole), -1.0, 1.0)) / u_milkyWayWidth;
    if (abs(across) > 3.0)
    {
        return vec2(0.0);
    }
    const mat3 kTurned = mat3(0.36, 0.48, -0.80, -0.80, 0.60, 0.00, 0.48, 0.64, 0.60);
    vec2 along = normalize(vec2(dot(direction, u_milkyWayTop), dot(direction, cross(u_milkyWayPole, u_milkyWayTop))));
    across += 0.85 * (SkyNoise(kTurned * vec3(along * 1.9, 4.0)) - 0.5);
    float broad = mix(0.7, 1.2, SkyNoise(kTurned * vec3(along * 1.6, 9.0)));
    vec3 place = kTurned * vec3(along * 3.1, across * 0.95);
    place += 0.55 * (vec3(SkyNoise(place + 21.0), SkyNoise(place + 37.0), SkyNoise(place + 51.0)) - 0.5);
    float billow = 0.6 * SkyNoise(place) + 0.28 * SkyNoise(kTurned * place * 2.2 + 13.0) +
                   0.12 * SkyNoise(kTurned * place * 4.7 + 29.0);
    float from = across / broad;
    float body = exp(-from * from);
    float cover = body * mix(0.4, 1.0, smoothstep(0.25, 0.7, billow));
    float lane = (from - 0.9 * (SkyNoise(kTurned * vec3(along * 2.6, 17.0)) - 0.5)) / 0.26;
    cover *= 1.0 - 0.55 * exp(-lane * lane) * smoothstep(0.3, 0.65, SkyNoise(kTurned * vec3(along * 2.2, 23.0)));
    float heart = body * body * smoothstep(0.3, 0.8, billow);
    return vec2(cover, heart);
}

// The moon's disk at a place on it (its middle 0, its edge 1 away), as light
// as it is there: its colour, its few seas a soft shade of it, and a ball's
// gentle fall of light toward the edge.
vec3 MoonFace(vec2 place)
{
    // Its seas: a few round pools, large, run into each other.
    const vec3 kSeas[5] = vec3[5](vec3(-0.36, 0.34, 0.42), vec3(0.14, 0.44, 0.27), vec3(0.44, 0.12, 0.30),
                                  vec3(-0.54, -0.20, 0.27), vec3(0.02, -0.50, 0.21));
    float pool = 0.0;
    for (int index = 0; index < 5; ++index)
    {
        vec2 apart = (place - kSeas[index].xy) / kSeas[index].z;
        pool += exp(-dot(apart, apart) * 1.2);
    }
    float sea = smoothstep(0.2, 1.05, pool);
    float facing = sqrt(max(1.0 - dot(place, place), 0.0));
    return mix(u_moonColor, u_moonShade, sea) * mix(0.72, 1.0, smoothstep(0.0, 0.75, facing));
}
)GLSL";

    const char* kSkyFragmentShaderMain = R"GLSL(
void main()
{
    vec2 ndc = gl_FragCoord.xy / u_viewportSize * 2.0 - 1.0;
    vec4 nearPoint = u_inverseViewProjection * vec4(ndc, -1.0, 1.0);
    vec4 farPoint = u_inverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 direction = BendTrueWay(normalize(farPoint.xyz / farPoint.w - nearPoint.xyz / nearPoint.w));
    vec3 radiance = texture(u_skyView, SkyViewCoordinates(direction, u_sunDirection)).rgb;
    if (u_paintAmount > 0.0)
    {
        // The paint (E44): eased from the horizon's colour to the middle's
        // and on to the zenith's by the sine of the height (in Oklab, E85),
        // the horizon's below it too, and the sun's light round the sun.
        float rise = max(direction.y, 0.0);
        vec3 painted = (rise < u_paintMiddleSine)
                           ? PaintMix(u_paintHorizon, u_paintMiddle, smoothstep(0.0, u_paintMiddleSine, rise))
                           : PaintMix(u_paintMiddle, u_paintZenith, smoothstep(u_paintMiddleSine, 1.0, rise));
        float fromSun = acos(clamp(dot(direction, u_sunDirection), -1.0, 1.0));
        painted = painted + u_paintGlow * exp(-fromSun / u_paintGlowRadians);
        radiance = mix(radiance, painted, u_paintAmount);
    }
    if (u_horizonAmount > 0.0)
    {
        // Toward the horizon's colour at the sky's own luminance, all of the
        // amount at the horizon and below, none at its height (E33).
        float near = 1.0 - smoothstep(0.0, u_horizonSine, max(direction.y, 0.0));
        float luminance = dot(radiance, vec3(0.2126, 0.7152, 0.0722));
        radiance = mix(radiance, u_horizonTint * luminance, u_horizonAmount * near);
    }
    // The stars (E46), over the sky, faded out over its lowest 15 degrees,
    // under the sun's disk, the clouds and the haze; and hidden by a sky bright
    // as it is shown (E85), as a day's is, so a scene that names stars has
    // none by day whatever writes its sky. A Milky Way under them, hidden as
    // they are, its own finest among them; it pales toward the moon, whose
    // light drowns it.
    float fromMoon = (u_moonAmount > 0.0) ? 2.0 * asin(min(0.5 * length(direction - u_moonDirection), 1.0)) : kPi;
    if ((u_starLight != vec3(0.0) || u_milkyWayAmount > 0.0) && direction.y > 0.0)
    {
        float shown = dot(radiance, vec3(0.2126, 0.7152, 0.0722)) * u_exposure;
        float dark = (1.0 - smoothstep(kStarsGoneFrom, kStarsGoneBy, shown)) * smoothstep(0.0, 0.26, direction.y);
        vec3 starLight = vec3(0.0);
        if (u_milkyWayAmount > 0.0 && dark > 0.0)
        {
            vec2 band = MilkyWay(direction);
            band.x *= dark * (1.0 - 0.75 * u_moonAmount * exp(-fromMoon / (2.0 * u_moonGlowRadians)));
            if (band.x > 0.002)
            {
                radiance = PaintMix(radiance, mix(u_milkyWayColor, u_milkyWayHeart, band.y), u_milkyWayAmount * band.x);
                starLight = 0.32 * u_milkyWayAmount * band.x * StarLight(direction, u_milkyWayStarCells, 0.5);
            }
        }
        radiance += u_starLight * (starLight + StarLight(direction, u_starCells, u_starShare) * dark);
    }
    // The moon, over them all and over the sun's disk, which is the moon's own
    // light where a game's one sun has become it; its foot pales into the sky
    // by the horizon, as the air before it has it.
    float moonCover = 0.0;
    if (u_moonAmount > 0.0)
    {
        radiance += u_moonAmount * u_moonGlow * exp(-fromMoon / u_moonGlowRadians);
        float edge = 0.75 * u_pixelAngle;
        moonCover = u_moonAmount * (1.0 - smoothstep(u_moonRadius - edge, u_moonRadius + edge, fromMoon));
        if (moonCover > 0.0)
        {
            vec3 right = cross(u_moonDirection, vec3(0.0, 1.0, 0.0));
            right = (dot(right, right) > 1e-8) ? normalize(right) : vec3(1.0, 0.0, 0.0);
            vec3 upward = cross(right, u_moonDirection);
            vec2 place = vec2(dot(direction, right), dot(direction, upward)) / sin(u_moonRadius);
            vec3 face = mix(MoonFace(place), radiance, 0.45 * (1.0 - smoothstep(0.0, 0.2, direction.y)));
            radiance = mix(radiance, face, moonCover);
        }
    }
    vec3 disk = (dot(direction, u_sunDirection) > u_sunDiskCosine) ? u_sunDisk * (1.0 - moonCover) : vec3(0.0);
    if (u_cloudVolume != 1)
    {
        radiance += disk;
    }
    // The clouds (E35), over the sun: where the view meets their layer, lit
    // as a white surface is on the side the sun reaches and in their own
    // shade where more cloud lies toward the sun, thinned out from 17
    // degrees up to 3, where the layer is too far to draw but as rows of
    // streaks, so the horizon is the sky's. Looked up by every pixel, as the
    // pattern's filter needs; the camera above the layer sees none.
    if (u_cloudVolume == 1)
    {
        // A volume (E51): its picture laid over the sky, a far cloud faded
        // into it, and the sun's disk only through what the clouds let
        // pass (its transmittance apart), not through their fading.
        vec2 place = gl_FragCoord.xy / u_viewportSize;
        vec4 cloud = texture(u_cloudPicture, place);
        float through = texture(u_cloudThrough, place).r;
        // Its outline as an edge (E70): by how much of what is behind them
        // the clouds cover, none of them under about a third and all of
        // them from a little over it, their light and their fading into
        // the far sky scaled with it, so a cloud is a shape and not a mist.
        // The picture is filtered as it is read, so the edge is a smooth
        // line across its texels.
        float cover = 1.0 - through;
        float scale = mix(1.0, smoothstep(0.30, 0.42, cover) / max(cover, 1e-4), u_cloudCrisp);
        float opacity = clamp((1.0 - cloud.a) * scale, 0.0, 1.0);
        radiance = radiance * (1.0 - opacity) + disk * through + cloud.rgb * scale / max(u_exposure, 1e-12);
    }
    else if (u_cloudVolume == 0 && u_hasClouds == 1 && u_cameraPosition.y < u_cloudHeight)
    {
        float rise = max(direction.y, 0.01);
        vec2 met = u_cameraPosition.xz + direction.xz * ((u_cloudHeight - u_cameraPosition.y) / rise);
        float value = CloudValue(met);
        float share = CloudOfValue(value);
        vec3 cloud;
        if (u_cloudThickness > 0.0)
        {
            // A cloud with a thickness (E50): lit by the share of the sun's
            // light that comes through it, by how deep it is here and toward
            // the sun, so its thick middle is in its own shade, its side
            // away from the sun too, and its edge toward the sun is lit.
            float spent = 0.5 * (CloudDepth(value) + CloudDepth(CloudValue(met + u_cloudSunward)));
            cloud = mix(u_cloudShade, u_cloudLit, exp(-u_cloudThickness * spent));
        }
        else
        {
            float shaded = CloudShare(met + u_cloudSunward);
            if (u_cloudUnderside > 0.0)
            {
                // Its underside (E44): in shade where, away from the camera,
                // the cloud ends within the band, its edge nearest the
                // horizon.
                vec2 fromCamera = met - u_cameraPosition.xz;
                float across = length(fromCamera);
                shaded = (across > 1.0) ? 1.0 - CloudShare(met + fromCamera * (u_cloudUnderside / across)) : 0.0;
            }
            cloud = mix(u_cloudLit, u_cloudShade, shaded);
        }
        radiance = mix(radiance, cloud, share * smoothstep(0.05, 0.3, direction.y));
    }
    // The haze (E35): toward its light, all of the amount at the horizon and
    // below, none at its height, so the far ground meets the sky in it.
    if (u_hasHaze == 1)
    {
        float low = 1.0 - smoothstep(0.0, u_hazeSine, max(direction.y, 0.0));
        radiance = mix(radiance, u_hazeRadiance, u_hazeAmount * low);
    }
    // Light, kept as light (graphics-quality.md M1), as the object program
    // writes it.
    vec3 color = min(max(radiance * u_exposure, vec3(0.0)), vec3(60000.0));
    // The grain (E66e), over the sky and its clouds as drawn: one tone for
    // the three channels, all of the spread where they are dark and a third
    // where they are white, faded out toward black so a night's sky is not
    // lifted. Worked out on the colour the screen will show and laid on the
    // light as the share it changes that colour's brightness by.
    if (u_skyGrain > 0.0)
    {
        vec3 shown = EncodeSrgb(clamp(ToneMapWith(color, u_toneMapping), 0.0, 1.0));
        float luminance = dot(shown, vec3(0.2126, 0.7152, 0.0722));
        float share = mix(1.0, 0.33, smoothstep(0.3, 1.0, luminance)) * smoothstep(0.0, 0.12, luminance);
        float grained = clamp(luminance + u_skyGrain * share * SkyGrain(direction, u_skyGrainAngle), 0.0, 1.0);
        color *= pow(grained / max(luminance, 1.0e-4), 2.2);
    }
    FragColor = vec4(color, 1.0);
}
)GLSL";

    // An entity's model matrix: translate, turn, then scale by the
    // half-extents. The scale is along the entity's own axes (Components.h),
    // which is why it is applied before the turn. No turn is an exact identity,
    // so an entity that is not turned is drawn from the same floats it was
    // before anything could be. The shadow pass draws with this same matrix,
    // and NormalMatrix follows it, so a turned entity is lit and shadowed as
    // it stands.
    glm::mat4 EntityModel(const TransformComponent& transform)
    {
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(transform.x, transform.y, transform.z));
        model = model * glm::mat4_cast(RotationMath::ToQuat(transform.rotation));
        return glm::scale(model, glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ));
    }

    // An instanced copy in the stream (SceneRenderer::instanceStream): its model
    // matrix's sixteen numbers, then its tint and a one.
    constexpr size_t kInstanceFloats = 20;

    // A view-projection's six planes, inward, each normalised; one with no
    // normal (a box a cascade with nothing to cast was squeezed to) keeps
    // only its sign, and holds nothing or everything.
    void FrustumPlanes(const glm::mat4& viewProjection, glm::vec4 outPlanes[6])
    {
        glm::vec4 rows[4];
        for (int row = 0; row < 4; ++row)
        {
            rows[row] = glm::vec4(viewProjection[0][row], viewProjection[1][row], viewProjection[2][row],
                                  viewProjection[3][row]);
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            outPlanes[axis * 2] = rows[3] + rows[axis];
            outPlanes[axis * 2 + 1] = rows[3] - rows[axis];
        }
        for (int plane = 0; plane < 6; ++plane)
        {
            float length = glm::length(glm::vec3(outPlanes[plane]));
            if (length > 1e-12f)
            {
                outPlanes[plane] /= length;
            }
            else
            {
                outPlanes[plane] = glm::vec4(0.0f, 0.0f, 0.0f, (outPlanes[plane].w < 0.0f) ? -1.0f : 1.0f);
            }
        }
    }

    // Whether a sphere (centre, radius) is wholly behind one of the planes.
    bool IsSphereOutside(const glm::vec4 planes[6], const glm::vec4& sphere)
    {
        for (int plane = 0; plane < 6; ++plane)
        {
            glm::vec3 normal(planes[plane]);
            float reach = (glm::dot(normal, normal) > 0.0f) ? sphere.w : 0.0f;
            if (glm::dot(normal, glm::vec3(sphere)) + planes[plane].w < -reach)
            {
                return true;
            }
        }
        return false;
    }

    // Whether an entity's mesh is wholly outside a view (sands-engine.md E5),
    // by the box around it in its own space: a library mesh's, or the one
    // SceneService worked out when the game handed its mesh over. Leaving out
    // what this says is outside changes no pixel (IsBoxOutsideView).
    bool IsMeshOutsideView(const Mesh* mesh, const GeneratedMeshComponent* generated,
                           const glm::mat4& modelViewProjection)
    {
        if (generated != nullptr)
        {
            return IsBoxOutsideView(modelViewProjection, generated->boundsMinimum, generated->boundsMaximum);
        }
        return mesh != nullptr && mesh->hasBounds &&
               IsBoxOutsideView(modelViewProjection, mesh->boundsMin, mesh->boundsMax);
    }

    // How far `eye` stands from the nearest point of a box in a model's own
    // space, in metres: 0 from inside it, and for a mesh with no box.
    float DistanceToMesh(const Mesh* mesh, const GeneratedMeshComponent* generated, const glm::mat4& model,
                         const glm::vec3& eye)
    {
        glm::vec3 boundsMin(0.0f);
        glm::vec3 boundsMax(0.0f);
        if (generated != nullptr)
        {
            boundsMin = generated->boundsMinimum;
            boundsMax = generated->boundsMaximum;
        }
        else if (mesh != nullptr && mesh->hasBounds)
        {
            boundsMin = mesh->boundsMin;
            boundsMax = mesh->boundsMax;
        }
        else
        {
            return 0.0f;
        }
        glm::vec3 toEye = eye - glm::vec3(model * glm::vec4((boundsMin + boundsMax) * 0.5f, 1.0f));
        glm::vec3 halfSize = (boundsMax - boundsMin) * 0.5f;
        float squared = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            // A box flat on an axis still has the way it faces.
            glm::vec3 column = glm::vec3(model[axis]);
            float scale = glm::length(column);
            if (scale <= 0.0f)
            {
                continue;
            }
            float past = std::max(std::fabs(glm::dot(toEye, column)) / scale - halfSize[axis] * scale, 0.0f);
            squared += past * past;
        }
        return std::sqrt(squared);
    }

    // What normals are transformed by: the inverse-transpose of the model's 3x3,
    // up to a positive factor, which the shader's renormalize takes out. Built
    // from cofactors (the cross products of the columns) rather than an inverse
    // because an entity scaled to nothing on one axis is a real scene — a flat
    // floor — and its inverse does not exist, while its cofactors still point the
    // flat face straight out. The sign of the determinant keeps a mirrored
    // (negative) scale's normals facing out rather than in.
    glm::mat3 NormalMatrix(const glm::mat4& model)
    {
        glm::mat3 linear(model);
        glm::mat3 cofactors(glm::cross(linear[1], linear[2]),
                            glm::cross(linear[2], linear[0]),
                            glm::cross(linear[0], linear[1]));
        if (glm::determinant(linear) < 0.0f)
        {
            return -cofactors;
        }
        return cofactors;
    }

    // "#RRGGBB" (the '#' optional) as three encoded channels, 0 to 1. False for
    // anything else, so each caller chooses what an unreadable colour means.
    bool ParseHexColor(const std::string& hex, glm::vec3& outColor)
    {
        // Six hex digits are read here, as they are most of the time: every
        // object's colour, every frame (scene-objects.md M3), where copying
        // the text and three std::stoi were most of what placing an object
        // cost. Anything else is read by std::stoi as it always was, a sign
        // or a space included, so no colour reads differently.
        size_t first = (!hex.empty() && hex[0] == '#') ? 1 : 0;
        if (hex.size() == first + 6)
        {
            int values[6] = {};
            bool isPlain = true;
            for (size_t index = 0; index < 6; ++index)
            {
                char digit = hex[first + index];
                if (digit >= '0' && digit <= '9')
                {
                    values[index] = digit - '0';
                }
                else if (digit >= 'a' && digit <= 'f')
                {
                    values[index] = 10 + (digit - 'a');
                }
                else if (digit >= 'A' && digit <= 'F')
                {
                    values[index] = 10 + (digit - 'A');
                }
                else
                {
                    isPlain = false;
                }
            }
            if (isPlain)
            {
                outColor.r = (values[0] * 16 + values[1]) / 255.0f;
                outColor.g = (values[2] * 16 + values[3]) / 255.0f;
                outColor.b = (values[4] * 16 + values[5]) / 255.0f;
                return true;
            }
        }
        std::string digits = hex;
        if (!digits.empty() && digits[0] == '#')
        {
            digits = digits.substr(1);
        }
        if (digits.size() != 6)
        {
            return false;
        }
        try
        {
            outColor.r = std::stoi(digits.substr(0, 2), nullptr, 16) / 255.0f;
            outColor.g = std::stoi(digits.substr(2, 2), nullptr, 16) / 255.0f;
            outColor.b = std::stoi(digits.substr(4, 2), nullptr, 16) / 255.0f;
            return true;
        }
        catch (const std::exception&)
        {
            return false;
        }
    }

    // A number from three, well mixed: the clouds' pattern's lattice.
    std::uint32_t CloudLatticeHash(std::uint32_t x, std::uint32_t y, std::uint32_t octave)
    {
        std::uint32_t hash = x * 0x8DA6B343u ^ y * 0xD8163841u ^ octave * 0xCB1AB31Fu;
        hash ^= hash >> 16;
        hash *= 0x7FEB352Du;
        hash ^= hash >> 15;
        hash *= 0x846CA68Bu;
        hash ^= hash >> 16;
        return hash;
    }

    // The clouds' pattern (Sands E35): `octaves` of gradient noise (up to
    // kCloudPatternOctaves; fewer draw rounder shapes, Sands E44) over
    // lattices that wrap at the pattern's edges, so it repeats without a
    // seam, each twice as fine and half as strong as the one before; then
    // each texel's value replaced by its rank among them all, so the values
    // are spread evenly over 0 to 255 and a cloud starting at 1 - cover
    // covers exactly that share, whatever the octaves. The same every time.
    std::vector<std::uint8_t> MakeCloudPatternTexels(int octaves)
    {
        const int texelCount = kCloudPatternSize * kCloudPatternSize;
        std::vector<float> values(static_cast<size_t>(texelCount), 0.0f);
        float strength = 1.0f;
        for (int octave = 0; octave < octaves; ++octave)
        {
            int cells = kCloudPatternCells << octave;
            float cellsPerTexel = static_cast<float>(cells) / static_cast<float>(kCloudPatternSize);
            auto slope = [&](int cellX, int cellY, float offsetX, float offsetY)
            {
                std::uint32_t hash = CloudLatticeHash(static_cast<std::uint32_t>(cellX % cells),
                                                      static_cast<std::uint32_t>(cellY % cells),
                                                      static_cast<std::uint32_t>(octave));
                float angle = static_cast<float>(hash) * (2.0f * kPiFloat / 4294967296.0f);
                return std::cos(angle) * offsetX + std::sin(angle) * offsetY;
            };
            auto fade = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
            for (int texelY = 0; texelY < kCloudPatternSize; ++texelY)
            {
                float latticeY = (static_cast<float>(texelY) + 0.5f) * cellsPerTexel;
                int cellY = static_cast<int>(std::floor(latticeY));
                float withinY = latticeY - static_cast<float>(cellY);
                for (int texelX = 0; texelX < kCloudPatternSize; ++texelX)
                {
                    float latticeX = (static_cast<float>(texelX) + 0.5f) * cellsPerTexel;
                    int cellX = static_cast<int>(std::floor(latticeX));
                    float withinX = latticeX - static_cast<float>(cellX);
                    float below = slope(cellX, cellY, withinX, withinY) +
                                  fade(withinX) * (slope(cellX + 1, cellY, withinX - 1.0f, withinY) -
                                                   slope(cellX, cellY, withinX, withinY));
                    float above = slope(cellX, cellY + 1, withinX, withinY - 1.0f) +
                                  fade(withinX) * (slope(cellX + 1, cellY + 1, withinX - 1.0f, withinY - 1.0f) -
                                                   slope(cellX, cellY + 1, withinX, withinY - 1.0f));
                    values[static_cast<size_t>(texelY * kCloudPatternSize + texelX)] +=
                        strength * (below + fade(withinY) * (above - below));
                }
            }
            strength *= 0.5f;
        }
        std::vector<int> order(static_cast<size_t>(texelCount));
        for (int texel = 0; texel < texelCount; ++texel)
        {
            order[static_cast<size_t>(texel)] = texel;
        }
        std::stable_sort(order.begin(), order.end(), [&](int first, int second)
        {
            return values[static_cast<size_t>(first)] < values[static_cast<size_t>(second)];
        });
        std::vector<std::uint8_t> texels(static_cast<size_t>(texelCount));
        for (int rank = 0; rank < texelCount; ++rank)
        {
            texels[static_cast<size_t>(order[static_cast<size_t>(rank)])] =
                static_cast<std::uint8_t>((static_cast<long long>(rank) * 256) / texelCount);
        }
        return texels;
    }

    // An entity's colour; one that cannot be read is white, which is what an
    // entity with no colour at all is.
    glm::vec4 HexToColor(const std::string& hex)
    {
        glm::vec3 color(1.0f);
        if (!ParseHexColor(hex, color))
        {
            return glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
        }
        return glm::vec4(color, 1.0f);
    }

    // The shader's DecodeSrgb, for the environment's colours: decoded once a
    // frame here rather than once a fragment there.
    glm::vec3 DecodeSrgb(const glm::vec3& encoded)
    {
        glm::vec3 linear;
        for (int channel = 0; channel < 3; ++channel)
        {
            float value = encoded[channel];
            linear[channel] = (value <= 0.04045f) ? (value / 12.92f) : std::pow((value + 0.055f) / 1.055f, 2.4f);
        }
        return linear;
    }

    // The other way: linear light back to the encoded numbers a colour is
    // written in, for a colour made on the CPU that the shader will decode.
    glm::vec3 EncodeSrgb(const glm::vec3& linear)
    {
        glm::vec3 encoded;
        for (int channel = 0; channel < 3; ++channel)
        {
            float value = std::max(linear[channel], 0.0f);
            encoded[channel] = (value <= 0.0031308f) ? (value * 12.92f) : (1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f);
        }
        return encoded;
    }

    // A section of a game-made mesh in the entity's colour: the two multiplied
    // as reflectances, decoded and encoded again, as the shader multiplies a
    // colour and a texture. A white entity leaves the section's colour as it is.
    glm::vec4 SectionColor(const glm::vec4& entityColor, const glm::vec3& sectionColor)
    {
        glm::vec3 product = DecodeSrgb(glm::vec3(entityColor)) * DecodeSrgb(sectionColor);
        return glm::vec4(EncodeSrgb(product), entityColor.a);
    }

    // What every part is drawn in while its own look is off (plainParts), and
    // everything in the untextured view.
    const glm::vec3 PlainPartColor(RasterDebugSettings::PlainGrey);

    // A mesh file's part in the entity's colour: the part's base colour (glTF's
    // is linear already) tinted by the entity's, as a section's is.
    glm::vec4 PartColor(const glm::vec4& entityColor, const MeshMaterial& own)
    {
        if (RasterDebug().plainParts)
        {
            return glm::vec4(PlainPartColor, entityColor.a);
        }
        glm::vec3 product = DecodeSrgb(glm::vec3(entityColor)) * own.baseColor;
        return glm::vec4(EncodeSrgb(product), entityColor.a);
    }

    // Whether two MeshRenderers draw alike but for their colours: the same
    // meshes in the same material, which is what objects drawn together share
    // (scene-objects.md M3), each bringing its colour as its copy's tint.
    bool IsSameLook(const MeshRendererComponent& first, const MeshRendererComponent& second)
    {
        if (first.meshName != second.meshName || first.textureName != second.textureName ||
            first.tilingX != second.tilingX || first.tilingY != second.tilingY ||
            first.stochastic != second.stochastic || first.groundRoad != second.groundRoad ||
            first.uvOffsetX != second.uvOffsetX || first.uvOffsetY != second.uvOffsetY ||
            first.roughness != second.roughness ||
            first.emissiveHex != second.emissiveHex || first.emissiveIntensity != second.emissiveIntensity ||
            first.opacity != second.opacity || first.metallic != second.metallic ||
            first.normalMapName != second.normalMapName || first.normalScale != second.normalScale ||
            first.metallicRoughnessMapName != second.metallicRoughnessMapName ||
            first.transmission != second.transmission || first.ior != second.ior ||
            first.coat != second.coat || first.coatRoughness != second.coatRoughness ||
            first.sheen != second.sheen || first.sheenRoughness != second.sheenRoughness ||
            first.detail != second.detail || first.detailMillimetres != second.detailMillimetres ||
            first.detailStrength != second.detailStrength ||
            first.drawDistance != second.drawDistance || first.castsShadows != second.castsShadows ||
            first.showsInFeeds != second.showsInFeeds || first.shadowMeshName != second.shadowMeshName ||
            first.lods.size() != second.lods.size())
        {
            return false;
        }
        for (size_t index = 0; index < first.lods.size(); ++index)
        {
            if (first.lods[index].mesh != second.lods[index].mesh ||
                first.lods[index].fromDistance != second.lods[index].fromDistance)
            {
                return false;
            }
        }
        return true;
    }

    // A hash of what IsSameLook compares, of the fields that tell looks apart
    // most often; IsSameLook settles the rest.
    size_t LookHash(const MeshRendererComponent& look)
    {
        size_t hash = std::hash<std::string>()(look.meshName);
        auto mix = [&hash](size_t value)
        {
            hash ^= value + static_cast<size_t>(0x9e3779b97f4a7c15ULL) + (hash << 6) + (hash >> 2);
        };
        mix(std::hash<std::string>()(look.textureName));
        mix(std::hash<std::string>()(look.emissiveHex));
        mix(std::hash<float>()(look.roughness));
        mix(std::hash<float>()(look.metallic));
        mix(std::hash<float>()(look.opacity));
        mix(look.lods.size());
        return hash;
    }

    // The environment as the passes use it. Anything a scene left out, or wrote
    // in a way that cannot be read, is the engine's own light — the same light a
    // scene without the block gets — so a typo dims nothing to black.
    struct SceneLight
    {
        glm::vec3 sunDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 sunColor = glm::vec3(1.0f);
        float sunIntensity = 1.0f;
        float exposure = 1.0f;
        glm::vec3 ambient = glm::vec3(kDefaultAmbient);
        bool hasSky = false;
        glm::vec3 skyColor = glm::vec3(0.0f);
    };

    SceneLight ResolveEnvironment(const EnvironmentSpec& environment)
    {
        const EnvironmentSpec defaults;
        SceneLight light;

        glm::vec3 direction(environment.sunDirectionX, environment.sunDirectionY, environment.sunDirectionZ);
        // The sun by the hour, when the scene names one (photoreal.md M6a).
        if (environment.hasSunTime)
        {
            direction = SunPosition::DirectionAt(environment.sunHour, environment.sunLatitude, environment.sunDayOfYear,
                                                 environment.sunNorth);
        }
        if (glm::length(direction) < 1e-6f)
        {
            direction = glm::vec3(defaults.sunDirectionX, defaults.sunDirectionY, defaults.sunDirectionZ);
        }
        light.sunDirection = glm::normalize(direction);

        glm::vec3 encoded(1.0f);
        if (ParseHexColor(environment.sunColorHex, encoded))
        {
            light.sunColor = DecodeSrgb(encoded);
        }
        // Neither may go below zero, which would light by taking light away.
        light.sunIntensity = std::max(environment.sunIntensity, 0.0f);
        light.exposure = std::max(environment.exposure, 0.0f);
        if (!environment.ambientColorHex.empty() && ParseHexColor(environment.ambientColorHex, encoded))
        {
            light.ambient = DecodeSrgb(encoded);
        }
        // The sky is written straight into the target, which holds encoded
        // colour, so it stays encoded.
        if (!environment.skyColorHex.empty() && ParseHexColor(environment.skyColorHex, encoded))
        {
            light.hasSky = true;
            light.skyColor = encoded;
        }
        return light;
    }

    // How much of the shine painted on glass (MeshMaterial::shine) the light
    // there is shows: all of it by day, none when what the scene calls its sun
    // is a moon, a thousandth as strong, which an eye used to the dark would
    // see as bright.
    float GlassShineByDay(const EnvironmentSpec& environment)
    {
        const float realSun = EnvironmentSpec().sunIlluminance;
        const float share = std::max(environment.sunIntensity, 0.0f) *
                            (environment.hasPhysicalSky ? environment.sunIlluminance / realSun : 1.0f);
        return std::isfinite(share) ? glm::smoothstep(0.01f, 0.1f, share) : 0.0f;
    }

    // The light's colours (Sands E27) as the object program takes them, each
    // off unless the scene names it, and off for anything it cannot read.
    struct LightStyle
    {
        bool hasBounce = false;
        // What a face looking straight down is lit by: the ground's colour
        // times the light on the ground, the sun's at its height and the
        // fill's, as a white face looking up is lit.
        glm::vec3 bounce = glm::vec3(0.0f);
        // And by the sun on level ground, which the ground sends up only
        // where the sun reaches it (graphics-quality.md M3).
        glm::vec3 bounceSun = glm::vec3(0.0f);
        bool hasShade = false;
        // The shade's colour over its own luminance, so a grey light tinted
        // by it keeps its luminance.
        glm::vec3 shadeTint = glm::vec3(1.0f);
        float shadeAmount = 0.0f;
        bool hasSunEdge = false;
        glm::vec3 sunEdgeColor = glm::vec3(1.0f);
        float sunEdgeWidth = 0.0f;
        // What stands' own light (E107): its fill's strength over the
        // scene's (1: the scene's), and its shade's hue over its own
        // luminance and its amount, in place of the scene's where named.
        float standingFill = 1.0f;
        bool hasStandingShade = false;
        glm::vec3 standingShadeTint = glm::vec3(1.0f);
        float standingShadeAmount = 0.0f;
        // The sunlit ground's light on what stands: what a face looking
        // straight down has of it, black none, and the power of a face's
        // turn down that gives an upright one its share.
        glm::vec3 standingBounce = glm::vec3(0.0f);
        float standingBounceTurn = 1.0f;
        // And the metres up from the ground an upright one has more.
        float standingBounceRise = 0.0f;
        // A stylised light (E28): the fill's strength (1: as it was), the
        // cel step, and the rim's light (its colour times its strength times
        // the light on the ground) and power.
        float fillStrength = 1.0f;
        bool hasCel = false;
        float celEdge = 0.0f;
        float celWidth = 0.0f;
        float celAmount = 0.0f;
        int celBands = 0;
        float celShine = 1.0f;
        float celNear = 0.0f;
        // The light through a ramp of designed colours (E61b): each a hue
        // over its own luminance, and the share of the sun's highlight kept.
        bool hasLightRamp = false;
        glm::vec3 lightRampShade = glm::vec3(1.0f);
        glm::vec3 lightRampTurn = glm::vec3(1.0f);
        glm::vec3 lightRampLit = glm::vec3(1.0f);
        float lightRampEdge = 0.0f;
        float lightRampSoftness = 1.0f;
        float lightRampAmount = 0.0f;
        float lightRampHighlight = 1.0f;
        // Its shade's grain (E66d): a share, and its size in pixels.
        float lightRampGrain = 0.0f;
        float lightRampGrainPixels = 2.0f;
        // What stands painted (E61d).
        bool hasMeshPaint = false;
        float meshPaintStrokes = 0.0f;
        float meshPaintStrokeMetres = 1.0f;
        float meshPaintEdges = 0.0f;
        float meshPaintFlatten = 0.0f;
        float meshPaintReach = 1.0f;
        bool hasRim = false;
        glm::vec3 rim = glm::vec3(0.0f);
        float rimPower = 1.0f;
        // Weathering (realistic-look.md M1): how much, 0 none, and the
        // dust's colour, decoded.
        float weatheringAmount = 0.0f;
        glm::vec3 weatheringColor = glm::vec3(0.8f, 0.5f, 0.27f);
        // A gloss coat (realistic-look.md M1b): how much, 0 none, and how
        // rough.
        float coatAmount = 0.0f;
        float coatRoughness = 0.15f;
        // The sky in what is painted (E30): the fill a dielectric reflects,
        // times its Fresnel share, 0 to 4.
        float skyReflection = 0.0f;
    };

    // From the scene and its light as the frame has it resolved — a physical
    // sky's sun and fill included, so the ground's light follows the hour.
    LightStyle ResolveLightStyle(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                                 const glm::vec3& sunColor, float sunIntensity, const glm::vec3& ambient)
    {
        LightStyle style;
        glm::vec3 encoded(1.0f);
        if (!environment.bounceColorHex.empty() && ParseHexColor(environment.bounceColorHex, encoded))
        {
            style.hasBounce = true;
            style.bounce = DecodeSrgb(encoded) * ambient;
            style.bounceSun = DecodeSrgb(encoded) * LightingConstants::SunStrength * std::max(sunDirection.y, 0.0f) *
                              sunIntensity * sunColor;
        }
        float shadeAmount = std::isfinite(environment.shadeAmount) ? std::clamp(environment.shadeAmount, 0.0f, 1.0f)
                                                                    : 0.0f;
        if (shadeAmount > 0.0f && ParseHexColor(environment.shadeColorHex, encoded))
        {
            glm::vec3 shade = DecodeSrgb(encoded);
            float luminance = glm::dot(shade, glm::vec3(0.2126f, 0.7152f, 0.0722f));
            if (luminance > 1e-4f)
            {
                style.hasShade = true;
                style.shadeTint = shade / luminance;
                style.shadeAmount = shadeAmount;
            }
        }
        float sunEdgeWidth = std::isfinite(environment.sunEdgeWidth) ? std::clamp(environment.sunEdgeWidth, 0.0f, 1.0f)
                                                                      : 0.0f;
        if (sunEdgeWidth > 0.0f && ParseHexColor(environment.sunEdgeColorHex, encoded))
        {
            style.hasSunEdge = true;
            style.sunEdgeColor = DecodeSrgb(encoded);
            style.sunEdgeWidth = sunEdgeWidth;
        }
        // A stylised light (E28).
        if (std::isfinite(environment.fillStrength))
        {
            style.fillStrength = std::clamp(environment.fillStrength, 0.0f, 10.0f);
        }
        style.bounce *= style.fillStrength;
        style.bounceSun *= style.fillStrength;
        // What stands' own light (E107).
        if (std::isfinite(environment.standingFill))
        {
            style.standingFill = std::clamp(environment.standingFill, 0.0f, 10.0f);
        }
        float standingShadeAmount = std::isfinite(environment.standingShadeAmount)
                                        ? std::clamp(environment.standingShadeAmount, 0.0f, 1.0f)
                                        : 0.0f;
        if (standingShadeAmount > 0.0f && ParseHexColor(environment.standingShadeColorHex, encoded))
        {
            glm::vec3 shade = DecodeSrgb(encoded);
            float luminance = glm::dot(shade, glm::vec3(0.2126f, 0.7152f, 0.0722f));
            if (luminance > 1e-4f)
            {
                style.hasStandingShade = true;
                style.standingShadeTint = shade / luminance;
                style.standingShadeAmount = standingShadeAmount;
            }
        }
        // The sunlit ground's light on what stands.
        if (std::isfinite(environment.standingBounce) && environment.standingBounce > 0.0f &&
            ParseHexColor(environment.standingBounceColorHex, encoded))
        {
            style.standingBounce = DecodeSrgb(encoded) * std::min(environment.standingBounce, 10.0f) *
                                   LightingConstants::SunStrength * std::max(sunDirection.y, 0.0f) * sunIntensity *
                                   sunColor;
            // An upright face is turned half way down: the power a half is
            // raised to for its share.
            const float sides = std::isfinite(environment.standingBounceSides)
                                    ? std::clamp(environment.standingBounceSides, 0.001f, 1.0f)
                                    : 0.1f;
            style.standingBounceTurn = std::max(-std::log2(sides), 0.01f);
            style.standingBounceRise =
                std::isfinite(environment.standingBounceRise) ? std::max(environment.standingBounceRise, 0.0f) : 0.0f;
        }
        if (environment.hasCel && std::isfinite(environment.celEdge) && std::isfinite(environment.celWidth) &&
            std::isfinite(environment.celAmount))
        {
            style.hasCel = true;
            style.celEdge = std::clamp(environment.celEdge, 0.0f, 1.0f);
            style.celWidth = std::clamp(environment.celWidth, 0.001f, 1.0f);
            style.celAmount = std::clamp(environment.celAmount, 0.0f, 1.0f);
            style.celBands = std::isfinite(environment.celBands)
                                 ? static_cast<int>(std::lround(std::clamp(environment.celBands, 0.0f, 4.0f)))
                                 : 0;
            style.celShine = std::isfinite(environment.celShine) ? std::clamp(environment.celShine, 0.0f, 1.0f) : 1.0f;
            style.celNear =
                std::isfinite(environment.celNearMetres) ? std::clamp(environment.celNearMetres, 0.0f, 20.0f) : 0.0f;
        }
        // The light through a ramp of designed colours (E61b), in place of
        // the shade's tint while it is named.
        glm::vec3 encodedShade(1.0f);
        glm::vec3 encodedTurn(1.0f);
        glm::vec3 encodedLit(1.0f);
        if (environment.hasLightRamp && std::isfinite(environment.lightRampEdge) &&
            std::isfinite(environment.lightRampSoftness) && std::isfinite(environment.lightRampAmount) &&
            std::isfinite(environment.lightRampHighlight) &&
            ParseHexColor(environment.lightRampShadeHex, encodedShade) &&
            ParseHexColor(environment.lightRampTurnHex, encodedTurn) &&
            ParseHexColor(environment.lightRampLitHex, encodedLit))
        {
            auto hueOf = [](const glm::vec3& encodedColor)
            {
                glm::vec3 color = DecodeSrgb(encodedColor);
                float luminance = glm::dot(color, glm::vec3(0.2126f, 0.7152f, 0.0722f));
                return (luminance > 1e-4f) ? color / luminance : glm::vec3(1.0f);
            };
            style.hasLightRamp = true;
            style.lightRampShade = hueOf(encodedShade);
            style.lightRampTurn = hueOf(encodedTurn);
            style.lightRampLit = hueOf(encodedLit);
            style.lightRampEdge = std::clamp(environment.lightRampEdge, 0.0f, 1.0f);
            style.lightRampSoftness = std::clamp(environment.lightRampSoftness, 0.001f, 1.0f);
            style.lightRampAmount = std::clamp(environment.lightRampAmount, 0.0f, 1.0f);
            style.lightRampHighlight = std::clamp(environment.lightRampHighlight, 0.0f, 1.0f);
            if (RasterDebug().shadeGrain && std::isfinite(environment.lightRampGrain) &&
                std::isfinite(environment.lightRampGrainPixels))
            {
                style.lightRampGrain = std::clamp(environment.lightRampGrain, 0.0f, 1.0f);
                style.lightRampGrainPixels = std::clamp(environment.lightRampGrainPixels, 1.0f, 8.0f);
            }
            style.hasShade = false;
            style.hasStandingShade = false;
        }
        // What stands painted (E61d).
        if (environment.hasMeshPaint && std::isfinite(environment.meshPaintStrokes) &&
            std::isfinite(environment.meshPaintStrokeMetres) && std::isfinite(environment.meshPaintEdges) &&
            std::isfinite(environment.meshPaintFlatten) && std::isfinite(environment.meshPaintReach))
        {
            style.hasMeshPaint = true;
            style.meshPaintStrokes = std::clamp(environment.meshPaintStrokes, 0.0f, 1.0f);
            style.meshPaintStrokeMetres = std::clamp(environment.meshPaintStrokeMetres, 0.005f, 10.0f);
            style.meshPaintEdges = std::clamp(environment.meshPaintEdges, 0.0f, 2.0f);
            style.meshPaintFlatten = std::clamp(environment.meshPaintFlatten, 0.0f, 1.0f);
            style.meshPaintReach = std::clamp(environment.meshPaintReach, 1.0f, 10000.0f);
        }
        if (environment.hasRim && std::isfinite(environment.rimStrength) && std::isfinite(environment.rimPower) &&
            ParseHexColor(environment.rimColorHex, encoded))
        {
            glm::vec3 groundLight =
                ambient + LightingConstants::SunStrength * std::max(sunDirection.y, 0.0f) * sunIntensity * sunColor;
            float groundLuminance = glm::dot(groundLight, glm::vec3(0.2126f, 0.7152f, 0.0722f));
            style.hasRim = true;
            style.rim = DecodeSrgb(encoded) * std::clamp(environment.rimStrength, 0.0f, 10.0f) * groundLuminance;
            style.rimPower = std::clamp(environment.rimPower, 0.5f, 16.0f);
        }
        if (environment.hasWeathering && std::isfinite(environment.weatheringAmount) &&
            ParseHexColor(environment.weatheringColorHex, encoded))
        {
            style.weatheringAmount = std::clamp(environment.weatheringAmount, 0.0f, 2.0f);
            style.weatheringColor = DecodeSrgb(encoded);
        }
        if (environment.hasCoat && std::isfinite(environment.coatAmount) && std::isfinite(environment.coatRoughness))
        {
            style.coatAmount = std::clamp(environment.coatAmount, 0.0f, 1.0f);
            style.coatRoughness = std::clamp(environment.coatRoughness, 0.02f, 1.0f);
        }
        if (std::isfinite(environment.skyReflection))
        {
            style.skyReflection = std::clamp(environment.skyReflection, 0.0f, 4.0f);
        }
        return style;
    }

    // Whether what is seen through a surface is spread (BehindGlass): one
    // that says it lets light through, not one its colour's alpha thins.
    bool IsFrosted(float transmission, float roughness)
    {
        return std::isfinite(transmission) && std::isfinite(roughness) && transmission > 0.0f &&
               roughness >= kFrostedRoughness;
    }

    // An entity's material as the shader takes it: roughness and opacity held to
    // what they mean (0 to 1), the glow decoded to linear light, and anything
    // unreadable left at the default — matte, dark, opaque.
    struct EntityMaterial
    {
        float roughness = 1.0f;
        glm::vec3 emissive = glm::vec3(0.0f);
        float opacity = 1.0f;
        glm::vec2 tiling = glm::vec2(1.0f);
        // How far its pictures are slid, in repeats of them, held within one
        // (MeshRendererSpec::uvOffsetX, sands-engine.md E103).
        glm::vec2 uvOffset = glm::vec2(0.0f);
        bool stochastic = false;
        // Drawn as a ground layer's road (E81 f).
        bool groundRoad = false;
        float metallic = 0.0f;
        float normalScale = 1.0f;
        // The maps' textures, for raster; 0 for none.
        GLuint normalMap = 0;
        GLuint metallicRoughnessMap = 0;
        // Whether the texture's alpha is left out: a mesh file's part is
        // opaque whatever its image's alpha (GltfLoader.h); an entity's own
        // texture's alpha is how much of it covers.
        bool opaqueTexture = false;
        float transmission = 0.0f;
        // Whether what is behind it is seen spread (IsFrosted).
        bool isFrosted = false;
        float ior = 1.5f;
        // A file's part's (graphics-quality.md M5): its glow's and its
        // occlusion's maps, 0 for none; the alpha it is cut out under, -1
        // none; whether a back face is lit as its own side; and how its UVs
        // are laid on.
        GLuint emissiveMap = 0;
        GLuint occlusionMap = 0;
        float occlusionStrength = 1.0f;
        float alphaCutoff = -1.0f;
        bool isDoubleSided = false;
        bool isBlended = false;
        // Made of a mesh's own part, not of the entity's numbers.
        bool isFilePart = false;
        // A file's part's soft light (E113); none without one.
        glm::vec3 softLight = glm::vec3(0.0f);
        // A file's part's painted shine (MeshMaterial::shine); none without one.
        glm::vec3 shine = glm::vec3(0.0f);
        glm::mat3 uvTransform = glm::mat3(1.0f);
        // What it is made of (materials.md M2): its own coat in place of the
        // scene's, its weight and roughness; its sheen's colour (black none)
        // and roughness; its micro detail's kind (0 none, 1 grain, 2
        // brushed), size in metres and strength.
        bool hasOwnCoat = false;
        float coat = 0.0f;
        float coatRoughness = 0.03f;
        glm::vec3 sheenColor = glm::vec3(0.0f);
        float sheenRoughness = 0.5f;
        int detailKind = 0;
        float detailMetres = 0.001f;
        float detailStrength = 0.0f;
    };

    // A material's micro detail's kind by its name: "" none, "brushed", any
    // other a grain (materials.md M2).
    int DetailKindOf(const std::string& kind)
    {
        return kind.empty() ? 0 : (kind == "brushed" ? 2 : 1);
    }

    // KHR_texture_transform's matrix (scale, then a turn, then a move, on the
    // file's UVs, V down) on the engine's UVs, V up as GltfLoader turns them.
    glm::mat3 UvTransformOf(const MeshMaterial& own)
    {
        if (own.uvOffset == glm::vec2(0.0f) && own.uvScale == glm::vec2(1.0f) && own.uvRotation == 0.0f)
        {
            return glm::mat3(1.0f);
        }
        const float cosine = std::cos(own.uvRotation);
        const float sine = std::sin(own.uvRotation);
        glm::mat3 translation(1.0f);
        translation[2] = glm::vec3(own.uvOffset, 1.0f);
        glm::mat3 rotation(glm::vec3(cosine, sine, 0.0f), glm::vec3(-sine, cosine, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        glm::mat3 scale(glm::vec3(own.uvScale.x, 0.0f, 0.0f), glm::vec3(0.0f, own.uvScale.y, 0.0f),
                        glm::vec3(0.0f, 0.0f, 1.0f));
        // (u, v) to (u, 1 - v) and back.
        glm::mat3 flip(glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 1.0f));
        return flip * translation * rotation * scale * flip;
    }

    // A slide of the pictures by `offset` (E103), on the engine's UVs after
    // their tiling and the file's own transform.
    glm::mat3 UvOffsetOf(const glm::vec2& offset)
    {
        glm::mat3 translation(1.0f);
        translation[2] = glm::vec3(offset, 1.0f);
        return translation;
    }

    EntityMaterial MaterialOf(const MeshRendererComponent& render)
    {
        EntityMaterial material;
        material.roughness = std::clamp(render.roughness, 0.0f, 1.0f);
        material.opacity = std::clamp(render.opacity, 0.0f, 1.0f);
        material.tiling = glm::vec2(std::isfinite(render.tilingX) ? render.tilingX : 1.0f,
                                    std::isfinite(render.tilingY) ? render.tilingY : 1.0f);
        material.stochastic = render.stochastic;
        // Held within one repeat, where a float keeps its precision; a
        // repeat further on is the same picture.
        if (std::isfinite(render.uvOffsetX) && std::isfinite(render.uvOffsetY))
        {
            material.uvOffset = glm::vec2(render.uvOffsetX - std::floor(render.uvOffsetX),
                                          render.uvOffsetY - std::floor(render.uvOffsetY));
        }
        material.uvTransform = UvOffsetOf(material.uvOffset);
        material.groundRoad = render.groundRoad;
        material.metallic = std::clamp(render.metallic, 0.0f, 1.0f);
        material.normalScale = std::isfinite(render.normalScale) ? render.normalScale : 1.0f;
        material.transmission = std::isfinite(render.transmission) ? std::clamp(render.transmission, 0.0f, 1.0f)
                                                                   : 0.0f;
        material.isFrosted = IsFrosted(render.transmission, material.roughness);
        material.ior = std::isfinite(render.ior) ? std::clamp(render.ior, 1.0f, 3.0f) : 1.5f;
        // Its own coat when it names one (0 or more), the scene's at -1.
        if (std::isfinite(render.coat) && render.coat >= 0.0f)
        {
            material.hasOwnCoat = true;
            material.coat = std::min(render.coat, 1.0f);
        }
        material.coatRoughness =
            std::isfinite(render.coatRoughness) ? std::clamp(render.coatRoughness, 0.0f, 1.0f) : 0.03f;
        material.sheenColor = glm::vec3(std::isfinite(render.sheen) ? std::clamp(render.sheen, 0.0f, 1.0f) : 0.0f);
        material.sheenRoughness =
            std::isfinite(render.sheenRoughness) ? std::clamp(render.sheenRoughness, 0.0f, 1.0f) : 0.5f;
        material.detailKind = DetailKindOf(render.detail);
        material.detailMetres = 0.001f * (std::isfinite(render.detailMillimetres)
                                              ? std::clamp(render.detailMillimetres, 0.05f, 100.0f)
                                              : 1.0f);
        material.detailStrength =
            std::isfinite(render.detailStrength) ? std::clamp(render.detailStrength, 0.0f, 1.0f) : 0.0f;
        glm::vec3 encoded(0.0f);
        if (!render.emissiveHex.empty() && ParseHexColor(render.emissiveHex, encoded))
        {
            // Times its intensity, in linear light: past white, the tone curve
            // rolls it off rather than clipping it.
            float intensity = std::isfinite(render.emissiveIntensity) ? std::max(render.emissiveIntensity, 0.0f) : 1.0f;
            material.emissive = DecodeSrgb(encoded) * intensity;
        }
        return material;
    }

    // How much of what is behind it a mesh file's part lets through: what its
    // file's transmission says, or, of a blended part with none, what its
    // base colour's alpha leaves uncovered. Clear plastic is drawn as glass
    // is, what it reflects whole over what is seen through it.
    float TransmissionOf(const MeshMaterial& own)
    {
        const float transmission = std::isfinite(own.transmission) ? std::clamp(own.transmission, 0.0f, 1.0f) : 0.0f;
        if (transmission > 0.0f || own.alphaMode != MeshMaterial::AlphaMode::Blend || !std::isfinite(own.opacity))
        {
            return transmission;
        }
        return 1.0f - std::clamp(own.opacity, 0.0f, 1.0f);
    }

    // Whether a mesh file's part lets more of the light through than it
    // stops.
    bool IsClear(const MeshMaterial& own)
    {
        return TransmissionOf(own) > 0.5f;
    }

    // Whether a mesh file's part is drawn over what is behind it, after the
    // opaque world: a blended one, whatever covers it, and glass. In the
    // untextured view glass is solid, and only what an image's alpha leaves
    // open is seen through.
    bool IsSeenThrough(const MeshMaterial& own)
    {
        if (RasterDebug().IsUntextured())
        {
            return own.alphaMode == MeshMaterial::AlphaMode::Blend && TransmissionOf(own) <= 0.0f;
        }
        return own.alphaMode == MeshMaterial::AlphaMode::Blend || own.transmission > 0.0f;
    }

    // A mesh file's part as it is lit (photoreal.md M3b): in the material its
    // file gave it, laid on once across its UVs, which the entity's opacity
    // dims and its glow adds to. The rest of the MeshRenderer's material is
    // the file's to say for such a part.
    EntityMaterial PartMaterial(const EntityMaterial& entity, const MeshMaterial& own, AssetService& assets)
    {
        EntityMaterial material;
        material.isFilePart = true;
        material.roughness = std::isfinite(own.roughness) ? std::clamp(own.roughness, 0.0f, 1.0f) : 1.0f;
        material.metallic = std::isfinite(own.metallic) ? std::clamp(own.metallic, 0.0f, 1.0f) : 0.0f;
        material.normalScale = std::isfinite(own.normalScale) ? own.normalScale : 1.0f;
        material.emissive = entity.emissive + glm::max(own.emissive, glm::vec3(0.0f));
        material.opacity = entity.opacity;
        material.normalMap = assets.TextureForName(own.normalTexture);
        material.metallicRoughnessMap = assets.TextureForName(own.metallicRoughnessTexture);
        material.opaqueTexture = true;
        material.transmission = TransmissionOf(own);
        material.isFrosted = IsFrosted(own.transmission, own.roughness);
        material.ior = std::isfinite(own.ior) ? std::clamp(own.ior, 1.0f, 3.0f) : 1.5f;
        material.emissiveMap = assets.TextureForName(own.emissiveTexture);
        material.occlusionMap = assets.TextureForName(own.occlusionTexture);
        material.occlusionStrength =
            std::isfinite(own.occlusionStrength) ? std::clamp(own.occlusionStrength, 0.0f, 1.0f) : 1.0f;
        material.isDoubleSided = own.isDoubleSided;
        material.softLight = own.softLight;
        material.shine = own.shine;
        material.hasOwnCoat = own.hasOwnCoat;
        material.coat = std::isfinite(own.coat) ? std::clamp(own.coat, 0.0f, 1.0f) : 0.0f;
        material.coatRoughness = std::isfinite(own.coatRoughness) ? std::clamp(own.coatRoughness, 0.0f, 1.0f) : 0.03f;
        material.sheenColor = glm::clamp(own.sheenColor, glm::vec3(0.0f), glm::vec3(1.0f));
        material.sheenRoughness =
            std::isfinite(own.sheenRoughness) ? std::clamp(own.sheenRoughness, 0.0f, 1.0f) : 0.5f;
        material.detailKind = own.detailKind;
        material.detailMetres = 0.001f * (std::isfinite(own.detailMillimetres)
                                              ? std::clamp(own.detailMillimetres, 0.05f, 100.0f)
                                              : 1.0f);
        material.detailStrength =
            std::isfinite(own.detailStrength) ? std::clamp(own.detailStrength, 0.0f, 1.0f) : 0.0f;
        material.uvOffset = entity.uvOffset;
        material.uvTransform = UvOffsetOf(entity.uvOffset) * UvTransformOf(own);
        if (own.alphaMode == MeshMaterial::AlphaMode::Mask)
        {
            material.alphaCutoff = std::isfinite(own.alphaCutoff) ? std::clamp(own.alphaCutoff, 0.0f, 1.0f) : 0.5f;
            material.opaqueTexture = false;
        }
        else if (own.alphaMode == MeshMaterial::AlphaMode::Blend)
        {
            material.isBlended = true;
            material.opaqueTexture = false;
        }
        return material;
    }

    // A game-made mesh's section in a material of the game's (photoreal.md
    // M6b): a part as a file's is, its images laid on as the MeshRenderer
    // tiles them, since the game's UVs, unlike a file's, are the object's to
    // repeat.
    EntityMaterial SectionMaterial(const EntityMaterial& entity, const MeshMaterial& own, AssetService& assets)
    {
        EntityMaterial material = PartMaterial(entity, own, assets);
        material.tiling = entity.tiling;
        material.stochastic = entity.stochastic;
        material.groundRoad = entity.groundRoad;
        return material;
    }

    // A material as the untextured view has it (RasterDebug's untextured):
    // matte and plain, with no glow and no glass, its colour given by the
    // draw. How its images are laid on is kept, for the alpha that cuts it
    // out; the maps that stand in for triangles (its relief, and the shade a
    // file baked into its creases) only when asked for.
    EntityMaterial UntexturedMaterial(const EntityMaterial& shown, bool hasRelief)
    {
        EntityMaterial plain;
        plain.opacity = shown.opacity;
        plain.tiling = shown.tiling;
        plain.uvOffset = shown.uvOffset;
        plain.uvTransform = shown.uvTransform;
        plain.stochastic = shown.stochastic;
        plain.opaqueTexture = shown.opaqueTexture;
        plain.alphaCutoff = shown.alphaCutoff;
        plain.isBlended = shown.isBlended;
        plain.isDoubleSided = shown.isDoubleSided;
        plain.isFilePart = shown.isFilePart;
        // Light, though a material asks for it: a hall or a figure lit by it
        // is as light as it is painted.
        plain.softLight = shown.softLight;
        if (hasRelief)
        {
            plain.occlusionMap = shown.occlusionMap;
            plain.occlusionStrength = shown.occlusionStrength;
            plain.normalMap = shown.normalMap;
            plain.normalScale = shown.normalScale;
            plain.detailKind = shown.detailKind;
            plain.detailMetres = shown.detailMetres;
            plain.detailStrength = shown.detailStrength;
        }
        return plain;
    }

    // Light `luminance` bright in another light's hue.
    glm::vec3 InHueOf(const glm::vec3& light, float luminance)
    {
        const glm::vec3 luminanceOf(0.2126f, 0.7152f, 0.0722f);
        return light * (luminance / std::max(glm::dot(light, luminanceOf), 1.0e-6f));
    }

    // A ground layer as the untextured view has it: the plain colour all
    // over, and of its shade how dark it is, in the hue of the light there.
    // The shape the game gave it, its edge and the tracks pressed into it, is
    // always its own; its ripples, grains and crumbs are the relief, drawn
    // when asked for. Its stones and pebbles are colours and go.
    GroundLayerSpec UntexturedLayer(const GroundLayerSpec& own, bool hasRelief, const glm::vec3& shadeLight)
    {
        const glm::vec3 luminanceOf(0.2126f, 0.7152f, 0.0722f);
        const float ownLuminance = std::max(glm::dot(DecodeSrgb(own.color), luminanceOf), 1.0e-4f);
        const float shadeShare = glm::dot(DecodeSrgb(own.shadeColor), luminanceOf) / ownLuminance;
        GroundLayerSpec plain = own;
        plain.color = PlainPartColor;
        plain.shadeColor = EncodeSrgb(InHueOf(shadeLight, DecodeSrgb(PlainPartColor).g * shadeShare));
        plain.wetColor = PlainPartColor;
        plain.roadColor = PlainPartColor;
        plain.roadPaintColor = PlainPartColor;
        plain.roadFarDustColor = PlainPartColor;
        plain.roadWear = 0.0f;
        plain.roughness = 1.0f;
        plain.roadRoughness = 1.0f;
        plain.sheen = 0.0f;
        plain.glitter = 0.0f;
        plain.glow = 0.0f;
        plain.shadeSky = 0.0f;
        plain.shadeRipples = 0.0f;
        plain.patchAmount = 0.0f;
        plain.streakAmount = 0.0f;
        plain.brushAmount = 0.0f;
        plain.contourAmount = 0.0f;
        plain.floorAmount = 0.0f;
        plain.crestAmount = 0.0f;
        plain.footAmount = 0.0f;
        plain.shadowEdgeAmount = 0.0f;
        plain.grain = 0.0f;
        plain.speckle = 0.0f;
        plain.worldGrainVariety = 0.0f;
        plain.stoneSpacingMetres = 0.0f;
        plain.pebbleSpacingMetres = 0.0f;
        plain.deepAmount = 0.0f;
        plain.strataAmount = 0.0f;
        plain.markShade = 0.0f;
        plain.pressedMarkShade = 0.0f;
        // The floor under it is told by its images, which are not read.
        plain.floorReliefMetres = 0.0f;
        plain.floorLeftInJoints = 0.0f;
        plain.floorLeftDust = 0.0f;
        plain.floorPolish = 0.0f;
        plain.floorSkyTint = 1.0f;
        if (!hasRelief)
        {
            plain.rippleHeightMetres = 0.0f;
            plain.largeRippleHeightMetres = 0.0f;
            plain.scarpHeightMetres = 0.0f;
            plain.scarpRippleHeightMetres = 0.0f;
            plain.grainRelief = 0.0f;
            plain.worldGrainMetres = 0.0f;
            plain.crumbAmount = 0.0f;
            plain.markRelief = 0.0f;
            plain.roadHalfWidthMetres = 0.0f;
        }
        return plain;
    }

    // A texture read for its alpha alone, its colour white, until it is put
    // back: what the untextured view reads of an image that cuts its surface
    // out. One at a time, for the draw that asked, since anything else may
    // read the same texture after it.
    class AlphaAlone
    {
    public:
        AlphaAlone() = default;
        ~AlphaAlone() { PutBack(); }

        AlphaAlone(const AlphaAlone&) = delete;
        AlphaAlone& operator=(const AlphaAlone&) = delete;

        // On the texture unit in use, which is left with no texture bound.
        void Show(GLuint shown)
        {
            PutBack();
            if (shown == 0)
            {
                return;
            }
            texture = shown;
            glBindTexture(GL_TEXTURE_2D, texture);
            glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, channels);
            const GLint alphaAlone[4] = {GL_ONE, GL_ONE, GL_ONE, channels[3]};
            glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, alphaAlone);
        }

        void PutBack()
        {
            if (texture == 0)
            {
                return;
            }
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, channels);
            glBindTexture(GL_TEXTURE_2D, 0);
            texture = 0;
        }

    private:
        GLuint texture = 0;
        GLint channels[4] = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
    };
}

// A part of the frame kept for a later pass: what is seen through, for the
// second pass, and the UI layer's parts, for the last (Render).
struct SceneRenderer::SeeThroughDraw
{
    float distanceSquared;
    const Mesh* mesh;
    const GeneratedMeshComponent* generated;
    glm::mat4 model;
    glm::vec4 color;
    GLuint texture;
    EntityMaterial material;
    // A SpriteRenderer's quad, drawn by the sprite program, rather than a
    // MeshRenderer's mesh, with its shape's measures (game-ui.md D4).
    bool isSprite = false;
    SpriteShape spriteShape = SpriteShape::Square;
    glm::vec2 spriteHalfSize = glm::vec2(1.0f);
    float cornerRadius = 0.0f;
    glm::vec4 arc = glm::vec4(0.0f);
    float outlineWidth = 0.0f;
    glm::vec3 outlineColor = glm::vec3(1.0f);
    bool fill = true;
    float softness = 0.0f;
    // On the UI layer, the order it is drawn in (game-ui.md D3), and the
    // blur of what is behind it, in world units (game-ui.md M8).
    int order = 0;
    float backdropBlur = 0.0f;
    // A TextRenderer's line, drawn by the sprite program's glyph mode. The
    // component is read within this frame only, where nothing changes it;
    // its letters' soft edge, as a share of the line (game-ui.md M7).
    const TextRendererComponent* text = nullptr;
    float textSoftness = 0.0f;
};

SceneRenderer::SceneRenderer(SceneService& scene) : scene(scene)
{
}

void SceneRenderer::EnsureResources()
{
    if (resourcesReady)
    {
        return;
    }

    std::string objectVertexShader = std::string(kGlslVersion) + WorldBendGlsl::Source() + HeightfieldGlsl::Source() + kVertexShader;
    std::string objectFragmentShader = std::string(kGlslVersion) + ClusteredLampsHeader() + SunShadowMap::ReceiverGlsl() +
                                       TerrainShadow::ReceiverGlsl() + DustShadow::ReceiverGlsl() + kSkyCubeGlsl +
                                       HeightfieldGlsl::Source() + kFragmentShaderBeforeSrgb + kAirGlsl + kCloudGlsl +
                                       ToneCurveGlsl::Srgb() + kFragmentShaderBeforeToneMap + ToneCurveGlsl::ToneMap() +
                                       AerialPerspectiveGlsl::Source() + kFragmentShaderLaidOn +
                                       kFragmentShaderGroundLayer + SceneDecals::Source() + kFragmentShaderGroundLines +
                                       kFragmentShaderGroundOutline +
                                       kFragmentShaderGroundRoad + kFragmentShaderHeightfieldFine + kFragmentShaderGroundGlow +
                                       kFragmentShaderAfterToneMap;
    const char* const objectProgramLabel = "SceneRenderer/object";
    shaderProgram =
        GLProgram::LinkProgram(objectVertexShader.c_str(), objectFragmentShader.c_str(), objectProgramLabel);
    // Every object, the ground and its layer are drawn by this one program,
    // and it is the largest there is: the first a driver refuses, for a
    // construct its compiler does not take or for a stage that reads more
    // textures than it allows one. GLProgram has logged the driver's
    // reasons; this says what they mean (E58). A link that succeeds does not
    // say the stages are within their texture units: the GL specification
    // has a driver refuse a program over them where it finds that out, and
    // NVIDIA's linked a stage reading 33 against its limit of 32. So
    // GLProgram counts the samplers a program reads as it links, and logs
    // one that reads more than this driver gives a stage.
    const std::vector<std::string>& failedPrograms = GLProgram::FailedPrograms();
    if (std::find(failedPrograms.begin(), failedPrograms.end(), objectProgramLabel) != failedPrograms.end())
    {
        LogService::Error("[SceneRenderer] The object program did not link: nothing of the scene is drawn right.");
    }
    else
    {
        // Before any uniform is given to it, which the ground's own program
        // is handed on.
        groundProgram.Initialize(shaderProgram, objectVertexShader, objectFragmentShader);
    }
    heightfieldLocations.Find(shaderProgram);
    {
        GLint current = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &current);
        glUseProgram(shaderProgram);
        heightfieldLocations.Prepare();
        glUseProgram(static_cast<GLuint>(current));
    }
    // What a heightfield's fine window asks of this machine (E58,
    // MakeHeightfieldFine).
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &heightfieldFineLimits[0]);
    glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &heightfieldFineLimits[1]);
    MakeHeightfieldPatch();
    locMvp = glGetUniformLocation(shaderProgram, "u_mvp");
    locModel = glGetUniformLocation(shaderProgram, "u_model");
    locNormalMatrix = glGetUniformLocation(shaderProgram, "u_normalMatrix");
    locInstanced = glGetUniformLocation(shaderProgram, "u_instanced");
    locJointTinted = glGetUniformLocation(shaderProgram, "u_jointTinted");
    locViewProjection = glGetUniformLocation(shaderProgram, "u_viewProjection");
    locColor = glGetUniformLocation(shaderProgram, "u_color");
    locHasTexture = glGetUniformLocation(shaderProgram, "u_hasTexture");
    locTexture = glGetUniformLocation(shaderProgram, "u_texture");
    locTiling = glGetUniformLocation(shaderProgram, "u_tiling");
    locStochastic = glGetUniformLocation(shaderProgram, "u_stochastic");
    locGroundRoadMesh = glGetUniformLocation(shaderProgram, "u_groundRoadMesh");
    locSunDirection = glGetUniformLocation(shaderProgram, "u_sunDirection");

    std::string skyFragmentShader = std::string(kGlslVersion) + WorldBendGlsl::Source() + kSkyFragmentShaderHead + kCloudGlsl + ToneCurveGlsl::Srgb() +
                                    ToneCurveGlsl::ToneMap() + kSkyFragmentShaderMain;
    skyProgram = GLProgram::LinkProgram(kSkyVertexShader, skyFragmentShader.c_str(), "SceneRenderer/sky");
    locSkyInverseViewProjection = glGetUniformLocation(skyProgram, "u_inverseViewProjection");
    locSkyViewportSize = glGetUniformLocation(skyProgram, "u_viewportSize");
    locSkySunDirection = glGetUniformLocation(skyProgram, "u_sunDirection");
    locSkySunDisk = glGetUniformLocation(skyProgram, "u_sunDisk");
    locSkySunDiskCosine = glGetUniformLocation(skyProgram, "u_sunDiskCosine");
    locSkyExposure = glGetUniformLocation(skyProgram, "u_exposure");
    locSkyToneMapping = glGetUniformLocation(skyProgram, "u_toneMapping");
    locSkyKeepColor = glGetUniformLocation(skyProgram, "u_keepColor");
    locSkyHorizonTint = glGetUniformLocation(skyProgram, "u_horizonTint");
    locSkyHorizonAmount = glGetUniformLocation(skyProgram, "u_horizonAmount");
    locSkyHorizonSine = glGetUniformLocation(skyProgram, "u_horizonSine");
    locSkyPaintAmount = glGetUniformLocation(skyProgram, "u_paintAmount");
    locSkyCloudCrisp = glGetUniformLocation(skyProgram, "u_cloudCrisp");
    locSkyPaintZenith = glGetUniformLocation(skyProgram, "u_paintZenith");
    locSkyPaintMiddle = glGetUniformLocation(skyProgram, "u_paintMiddle");
    locSkyPaintHorizon = glGetUniformLocation(skyProgram, "u_paintHorizon");
    locSkyPaintMiddleSine = glGetUniformLocation(skyProgram, "u_paintMiddleSine");
    locSkyPaintGlow = glGetUniformLocation(skyProgram, "u_paintGlow");
    locSkyPaintGlowRadians = glGetUniformLocation(skyProgram, "u_paintGlowRadians");
    locSkyStarLight = glGetUniformLocation(skyProgram, "u_starLight");
    locSkyStarCells = glGetUniformLocation(skyProgram, "u_starCells");
    locSkyStarShare = glGetUniformLocation(skyProgram, "u_starShare");
    locSkyStarSize = glGetUniformLocation(skyProgram, "u_starSize");
    locSkyMilkyWayAmount = glGetUniformLocation(skyProgram, "u_milkyWayAmount");
    locSkyMilkyWayColor = glGetUniformLocation(skyProgram, "u_milkyWayColor");
    locSkyMilkyWayHeart = glGetUniformLocation(skyProgram, "u_milkyWayHeart");
    locSkyMilkyWayPole = glGetUniformLocation(skyProgram, "u_milkyWayPole");
    locSkyMilkyWayTop = glGetUniformLocation(skyProgram, "u_milkyWayTop");
    locSkyMilkyWayWidth = glGetUniformLocation(skyProgram, "u_milkyWayWidth");
    locSkyMoonAmount = glGetUniformLocation(skyProgram, "u_moonAmount");
    locSkyMoonDirection = glGetUniformLocation(skyProgram, "u_moonDirection");
    locSkyMoonRadius = glGetUniformLocation(skyProgram, "u_moonRadius");
    locSkyMoonColor = glGetUniformLocation(skyProgram, "u_moonColor");
    locSkyMoonShade = glGetUniformLocation(skyProgram, "u_moonShade");
    locSkyMoonGlow = glGetUniformLocation(skyProgram, "u_moonGlow");
    locSkyMoonGlowRadians = glGetUniformLocation(skyProgram, "u_moonGlowRadians");
    locSkyPixelAngle = glGetUniformLocation(skyProgram, "u_pixelAngle");
    locSkyGrain = glGetUniformLocation(skyProgram, "u_skyGrain");
    locSkyGrainAngle = glGetUniformLocation(skyProgram, "u_skyGrainAngle");
    skyLook = CameraLooks::Find(skyProgram);
    locSkyView = glGetUniformLocation(skyProgram, "u_skyView");
    skyHazeAndClouds = FindHazeAndClouds(skyProgram);
    locSkyCameraPosition = glGetUniformLocation(skyProgram, "u_cameraPosition");
    glUseProgram(skyProgram);
    glUniform1i(skyHazeAndClouds.cloudPattern, kSkyCloudPatternUnit);
    glUniform1i(skyHazeAndClouds.cloudPicture, kSkyCloudPatternUnit);
    glUniform1i(glGetUniformLocation(skyProgram, "u_cloudThrough"), kSkyCloudThroughUnit);
    glUniform1f(glGetUniformLocation(skyProgram, "u_milkyWayStarCells"), kMilkyWayStarCells);
    // A core context draws nothing without a vertex array bound, even one
    // that holds nothing: the triangle's corners are the shader's own.
    glGenVertexArrays(1, &skyVertexArray);
    locSunColor = glGetUniformLocation(shaderProgram, "u_sunColor");
    locSunIntensity = glGetUniformLocation(shaderProgram, "u_sunIntensity");
    locExposure = glGetUniformLocation(shaderProgram, "u_exposure");
    locLampGlass = glGetUniformLocation(shaderProgram, "u_lampGlass");
    locToneMapping = glGetUniformLocation(shaderProgram, "u_toneMapping");
    locKeepColor = glGetUniformLocation(shaderProgram, "u_keepColor");
    locAmbient = glGetUniformLocation(shaderProgram, "u_ambient");
    locHasBounce = glGetUniformLocation(shaderProgram, "u_hasBounce");
    locBounce = glGetUniformLocation(shaderProgram, "u_bounce");
    locHasShade = glGetUniformLocation(shaderProgram, "u_hasShade");
    locShadeTint = glGetUniformLocation(shaderProgram, "u_shadeTint");
    locShadeAmount = glGetUniformLocation(shaderProgram, "u_shadeAmount");
    locStandingFill = glGetUniformLocation(shaderProgram, "u_standingFill");
    locHasStandingShade = glGetUniformLocation(shaderProgram, "u_hasStandingShade");
    locStandingShadeTint = glGetUniformLocation(shaderProgram, "u_standingShadeTint");
    locStandingShadeAmount = glGetUniformLocation(shaderProgram, "u_standingShadeAmount");
    locHasSunEdge = glGetUniformLocation(shaderProgram, "u_hasSunEdge");
    locSunEdgeColor = glGetUniformLocation(shaderProgram, "u_sunEdgeColor");
    locSunEdgeWidth = glGetUniformLocation(shaderProgram, "u_sunEdgeWidth");
    locHasCel = glGetUniformLocation(shaderProgram, "u_hasCel");
    locCelEdge = glGetUniformLocation(shaderProgram, "u_celEdge");
    locCelWidth = glGetUniformLocation(shaderProgram, "u_celWidth");
    locCelAmount = glGetUniformLocation(shaderProgram, "u_celAmount");
    locCelBands = glGetUniformLocation(shaderProgram, "u_celBands");
    locCelShine = glGetUniformLocation(shaderProgram, "u_celShine");
    locCelNear = glGetUniformLocation(shaderProgram, "u_celNear");
    locLocalLightCount = glGetUniformLocation(shaderProgram, "u_localLightCount");
    locLocalLightPlace = glGetUniformLocation(shaderProgram, "u_localLightPlace");
    locLocalLightColor = glGetUniformLocation(shaderProgram, "u_localLightColor");
    locLocalLightCone = glGetUniformLocation(shaderProgram, "u_localLightCone");
    // The program reads the clusters where the GL has compute (ClusterLamps).
    areLampsClustered = !ClusteredLampsHeader().empty();
    locLocalLightInner = glGetUniformLocation(shaderProgram, "u_localLightInner");
    locHasLightRamp = glGetUniformLocation(shaderProgram, "u_hasLightRamp");
    locLightRampShade = glGetUniformLocation(shaderProgram, "u_lightRampShade");
    locLightRampTurn = glGetUniformLocation(shaderProgram, "u_lightRampTurn");
    locLightRampLit = glGetUniformLocation(shaderProgram, "u_lightRampLit");
    locLightRampEdge = glGetUniformLocation(shaderProgram, "u_lightRampEdge");
    locLightRampSoftness = glGetUniformLocation(shaderProgram, "u_lightRampSoftness");
    locLightRampAmount = glGetUniformLocation(shaderProgram, "u_lightRampAmount");
    locLightRampHighlight = glGetUniformLocation(shaderProgram, "u_lightRampHighlight");
    locLightRampGrain = glGetUniformLocation(shaderProgram, "u_lightRampGrain");
    locLightRampGrainPixels = glGetUniformLocation(shaderProgram, "u_lightRampGrainPixels");
    locHasMeshPaint = glGetUniformLocation(shaderProgram, "u_hasMeshPaint");
    locMeshPaintStrokes = glGetUniformLocation(shaderProgram, "u_meshPaintStrokes");
    locMeshPaintStrokeMetres = glGetUniformLocation(shaderProgram, "u_meshPaintStrokeMetres");
    locMeshPaintEdges = glGetUniformLocation(shaderProgram, "u_meshPaintEdges");
    locMeshPaintFlatten = glGetUniformLocation(shaderProgram, "u_meshPaintFlatten");
    locMeshPaintReach = glGetUniformLocation(shaderProgram, "u_meshPaintReach");
    locHasRim = glGetUniformLocation(shaderProgram, "u_hasRim");
    locRim = glGetUniformLocation(shaderProgram, "u_rim");
    locRimPower = glGetUniformLocation(shaderProgram, "u_rimPower");
    locSkyReflection = glGetUniformLocation(shaderProgram, "u_skyReflection");
    objectLook = CameraLooks::Find(shaderProgram);
    locCameraPosition = glGetUniformLocation(shaderProgram, "u_cameraPosition");
    locRoughness = glGetUniformLocation(shaderProgram, "u_roughness");
    locEmissive = glGetUniformLocation(shaderProgram, "u_emissive");
    locSoftLight = glGetUniformLocation(shaderProgram, "u_softLight");
    locShine = glGetUniformLocation(shaderProgram, "u_shine");
    locFrontFacesOnly = glGetUniformLocation(shaderProgram, "u_frontFacesOnly");
    locAlphaIsFillShare = glGetUniformLocation(shaderProgram, "u_alphaIsFillShare");
    objectHazeAndClouds = FindHazeAndClouds(shaderProgram);
    locMetallic = glGetUniformLocation(shaderProgram, "u_metallic");
    locHasNormalMap = glGetUniformLocation(shaderProgram, "u_hasNormalMap");
    locNormalMap = glGetUniformLocation(shaderProgram, "u_normalMap");
    locNormalScale = glGetUniformLocation(shaderProgram, "u_normalScale");
    locHasMetallicRoughnessMap = glGetUniformLocation(shaderProgram, "u_hasMetallicRoughnessMap");
    materialMapLocations.hasEmissiveMap = glGetUniformLocation(shaderProgram, "u_hasEmissiveMap");
    materialMapLocations.ownCoat = glGetUniformLocation(shaderProgram, "u_ownCoat");
    materialMapLocations.coat = glGetUniformLocation(shaderProgram, "u_materialCoat");
    materialMapLocations.coatRoughness = glGetUniformLocation(shaderProgram, "u_materialCoatRoughness");
    materialMapLocations.sheenColor = glGetUniformLocation(shaderProgram, "u_sheenColor");
    materialMapLocations.sheenRoughness = glGetUniformLocation(shaderProgram, "u_sheenRoughness");
    materialMapLocations.detailKind = glGetUniformLocation(shaderProgram, "u_detailKind");
    materialMapLocations.detailMetres = glGetUniformLocation(shaderProgram, "u_detailMetres");
    materialMapLocations.detailStrength = glGetUniformLocation(shaderProgram, "u_detailStrength");
    materialMapLocations.hasOcclusionMap = glGetUniformLocation(shaderProgram, "u_hasOcclusionMap");
    materialMapLocations.occlusionStrength = glGetUniformLocation(shaderProgram, "u_occlusionStrength");
    materialMapLocations.alphaCutoff = glGetUniformLocation(shaderProgram, "u_alphaCutoff");
    materialMapLocations.doubleSided = glGetUniformLocation(shaderProgram, "u_doubleSided");
    materialMapLocations.uvTransform = glGetUniformLocation(shaderProgram, "u_uvTransform");
    locMetallicRoughnessMap = glGetUniformLocation(shaderProgram, "u_metallicRoughnessMap");
    locOpaqueTexture = glGetUniformLocation(shaderProgram, "u_opaqueTexture");
    locTransmission = glGetUniformLocation(shaderProgram, "u_transmission");
    locIor = glGetUniformLocation(shaderProgram, "u_ior");
    locBehindBlur = glGetUniformLocation(shaderProgram, "u_behindBlur");
    locBehindTexel = glGetUniformLocation(shaderProgram, "u_behindTexel");
    locHasAerialPerspective = glGetUniformLocation(shaderProgram, "u_hasAerialPerspective");
    locAerialSunDirection = glGetUniformLocation(shaderProgram, "u_aerialSunDirection");
    locAerialDistanceScale = glGetUniformLocation(shaderProgram, "u_aerialDistanceScale");
    locAerialRadianceScale = glGetUniformLocation(shaderProgram, "u_aerialRadianceScale");
    groundLayerLocations.hasLayer = glGetUniformLocation(shaderProgram, "u_hasGroundLayer");
    groundLayerLocations.origin = glGetUniformLocation(shaderProgram, "u_groundLayerOrigin");
    groundLayerLocations.texelMetres = glGetUniformLocation(shaderProgram, "u_groundLayerTexelMetres");
    groundLayerLocations.texelsPerChunk = glGetUniformLocation(shaderProgram, "u_groundLayerTexelsPerChunk");
    groundLayerLocations.chunkCount = glGetUniformLocation(shaderProgram, "u_groundLayerChunkCount");
    groundLayerLocations.depth = glGetUniformLocation(shaderProgram, "u_groundLayerDepth");
    groundLayerLocations.color = glGetUniformLocation(shaderProgram, "u_groundLayerColor");
    groundLayerLocations.roughness = glGetUniformLocation(shaderProgram, "u_groundLayerRoughness");
    groundLayerLocations.grain = glGetUniformLocation(shaderProgram, "u_groundLayerGrain");
    groundLayerLocations.grainMetres = glGetUniformLocation(shaderProgram, "u_groundLayerGrainMetres");
    groundLayerLocations.edgeShade = glGetUniformLocation(shaderProgram, "u_groundLayerEdgeShade");
    groundLayerLocations.rippleHeight = glGetUniformLocation(shaderProgram, "u_groundLayerRippleHeight");
    groundLayerLocations.rippleMetres = glGetUniformLocation(shaderProgram, "u_groundLayerRippleMetres");
    groundLayerLocations.rippleWind = glGetUniformLocation(shaderProgram, "u_groundLayerRippleWind");
    groundLayerLocations.slopeLight = glGetUniformLocation(shaderProgram, "u_groundLayerSlopeLight");
    groundLayerLocations.shadeSlopeLight = glGetUniformLocation(shaderProgram, "u_groundLayerShadeSlopeLight");
    groundLayerLocations.diffuseRoughness = glGetUniformLocation(shaderProgram, "u_groundLayerDiffuseRoughness");
    groundLayerLocations.glow = glGetUniformLocation(shaderProgram, "u_groundLayerGlow");
    groundLayerLocations.glowColor = glGetUniformLocation(shaderProgram, "u_groundLayerGlowColor");
    groundLayerLocations.glowMetres = glGetUniformLocation(shaderProgram, "u_groundLayerGlowMetres");
    groundLayerLocations.glowRipples = glGetUniformLocation(shaderProgram, "u_groundLayerGlowRipples");
    groundLayerLocations.sheen = glGetUniformLocation(shaderProgram, "u_groundLayerSheen");
    groundLayerLocations.sheenRoughness = glGetUniformLocation(shaderProgram, "u_groundLayerSheenRoughness");
    groundLayerLocations.glitter = glGetUniformLocation(shaderProgram, "u_groundLayerGlitter");
    groundLayerLocations.glitterMetres = glGetUniformLocation(shaderProgram, "u_groundLayerGlitterMetres");
    groundLayerLocations.glitterSpread = glGetUniformLocation(shaderProgram, "u_groundLayerGlitterSpread");
    groundLayerLocations.glitterWithin = glGetUniformLocation(shaderProgram, "u_groundLayerGlitterWithin");
    groundLayerLocations.largeRippleHeight = glGetUniformLocation(shaderProgram, "u_groundLayerLargeRippleHeight");
    groundLayerLocations.largeRippleMetres = glGetUniformLocation(shaderProgram, "u_groundLayerLargeRippleMetres");
    groundLayerLocations.largeRippleCalm = glGetUniformLocation(shaderProgram, "u_groundLayerLargeRippleCalm");
    groundLayerLocations.largeRippleFar = glGetUniformLocation(shaderProgram, "u_groundLayerLargeRippleFar");
    groundLayerLocations.largeRippleFarShare = glGetUniformLocation(shaderProgram, "u_groundLayerLargeRippleFarShare");
    groundLayerLocations.smoothSteeper = glGetUniformLocation(shaderProgram, "u_groundLayerSmoothSteeper");
    groundLayerLocations.smoothFrom = glGetUniformLocation(shaderProgram, "u_groundLayerSmoothFrom");
    groundLayerLocations.smoothLeeFrom = glGetUniformLocation(shaderProgram, "u_groundLayerSmoothLeeFrom");
    groundLayerLocations.smoothLeeWhole = glGetUniformLocation(shaderProgram, "u_groundLayerSmoothLeeWhole");
    groundLayerLocations.worldGrainMetres = glGetUniformLocation(shaderProgram, "u_groundLayerWorldGrainMetres");
    groundLayerLocations.worldGrainRelief = glGetUniformLocation(shaderProgram, "u_groundLayerWorldGrainRelief");
    groundLayerLocations.worldGrainVariety = glGetUniformLocation(shaderProgram, "u_groundLayerWorldGrainVariety");
    groundLayerLocations.stoneSpacing = glGetUniformLocation(shaderProgram, "u_groundLayerStoneSpacing");
    groundLayerLocations.stoneMetres = glGetUniformLocation(shaderProgram, "u_groundLayerStoneMetres");
    groundLayerLocations.stoneBare = glGetUniformLocation(shaderProgram, "u_groundLayerStoneBare");
    groundLayerLocations.pebbleSpacing = glGetUniformLocation(shaderProgram, "u_groundLayerPebbleSpacing");
    groundLayerLocations.pebbleMetres = glGetUniformLocation(shaderProgram, "u_groundLayerPebbleMetres");
    groundLayerLocations.crumbSpacing = glGetUniformLocation(shaderProgram, "u_groundLayerCrumbSpacing");
    groundLayerLocations.crumbMetres = glGetUniformLocation(shaderProgram, "u_groundLayerCrumbMetres");
    groundLayerLocations.crumbAmount = glGetUniformLocation(shaderProgram, "u_groundLayerCrumbAmount");
    groundLayerLocations.crumbReach = glGetUniformLocation(shaderProgram, "u_groundLayerCrumbReach");
    groundLayerLocations.roadShown = glGetUniformLocation(shaderProgram, "u_groundRoadShown");
    groundLayerLocations.roadLine = glGetUniformLocation(shaderProgram, "u_groundRoadLine");
    groundLayerLocations.roadShape = glGetUniformLocation(shaderProgram, "u_groundRoadShape");
    groundLayerLocations.roadDash = glGetUniformLocation(shaderProgram, "u_groundRoadDash");
    groundLayerLocations.roadColor = glGetUniformLocation(shaderProgram, "u_groundRoadColor");
    groundLayerLocations.roadPaintColor = glGetUniformLocation(shaderProgram, "u_groundRoadPaintColor");
    groundLayerLocations.roadRelief = glGetUniformLocation(shaderProgram, "u_groundRoadRelief");
    groundLayerLocations.roadFarDust = glGetUniformLocation(shaderProgram, "u_groundRoadFarDust");
    groundLayerLocations.roadFarDustColor = glGetUniformLocation(shaderProgram, "u_groundRoadFarDustColor");
    groundLayerLocations.roadSkyTint = glGetUniformLocation(shaderProgram, "u_groundRoadSkyTint");
    groundLayerLocations.rippleVariety = glGetUniformLocation(shaderProgram, "u_groundLayerRippleVariety");
    groundLayerLocations.ripplePatchMetres = glGetUniformLocation(shaderProgram, "u_groundLayerRipplePatchMetres");
    groundLayerLocations.rippleCellMetres = glGetUniformLocation(shaderProgram, "u_groundLayerRippleCellMetres");
    groundLayerLocations.rippleCellTurn = glGetUniformLocation(shaderProgram, "u_groundLayerRippleCellTurn");
    groundLayerLocations.rippleCellSpread = glGetUniformLocation(shaderProgram, "u_groundLayerRippleCellSpread");
    groundLayerLocations.rippleCellSeamMetres = glGetUniformLocation(shaderProgram, "u_groundLayerRippleCellSeamMetres");
    groundLayerLocations.scarpMetres = glGetUniformLocation(shaderProgram, "u_groundLayerScarpMetres");
    groundLayerLocations.scarpWarp = glGetUniformLocation(shaderProgram, "u_groundLayerScarpWarp");
    groundLayerLocations.scarpLevels = glGetUniformLocation(shaderProgram, "u_groundLayerScarpLevels");
    groundLayerLocations.scarpHeight = glGetUniformLocation(shaderProgram, "u_groundLayerScarpHeight");
    groundLayerLocations.scarpSharpness = glGetUniformLocation(shaderProgram, "u_groundLayerScarpSharpness");
    groundLayerLocations.scarpSparseness = glGetUniformLocation(shaderProgram, "u_groundLayerScarpSparseness");
    groundLayerLocations.scarpRippleHeight = glGetUniformLocation(shaderProgram, "u_groundLayerScarpRippleHeight");
    groundLayerLocations.scarpRippleLevels = glGetUniformLocation(shaderProgram, "u_groundLayerScarpRippleLevels");
    groundLayerLocations.scarpRipplePatch = glGetUniformLocation(shaderProgram, "u_groundLayerScarpRipplePatch");
    groundLayerLocations.scarpReach = glGetUniformLocation(shaderProgram, "u_groundLayerScarpReach");
    groundLayerLocations.scarpRippleKeep = glGetUniformLocation(shaderProgram, "u_groundLayerScarpRippleKeep");
    groundLayerLocations.scarpStretch = glGetUniformLocation(shaderProgram, "u_groundLayerScarpStretch");
    groundLayerLocations.rippleRelief = glGetUniformLocation(shaderProgram, "u_groundLayerRippleRelief");
    groundLayerLocations.rippleHighlight = glGetUniformLocation(shaderProgram, "u_groundLayerRippleHighlight");
    groundLayerLocations.patchColor = glGetUniformLocation(shaderProgram, "u_groundLayerPatchColor");
    groundLayerLocations.patchAmount = glGetUniformLocation(shaderProgram, "u_groundLayerPatchAmount");
    groundLayerLocations.patchMetres = glGetUniformLocation(shaderProgram, "u_groundLayerPatchMetres");
    groundLayerLocations.streakAmount = glGetUniformLocation(shaderProgram, "u_groundLayerStreakAmount");
    groundLayerLocations.streakMetres = glGetUniformLocation(shaderProgram, "u_groundLayerStreakMetres");
    groundLayerLocations.brushAmount = glGetUniformLocation(shaderProgram, "u_groundLayerBrushAmount");
    groundLayerLocations.brushMetres = glGetUniformLocation(shaderProgram, "u_groundLayerBrushMetres");
    groundLayerLocations.brushLength = glGetUniformLocation(shaderProgram, "u_groundLayerBrushLength");
    groundLayerLocations.brushContour = glGetUniformLocation(shaderProgram, "u_groundLayerBrushContour");
    groundLayerLocations.brushCrispness = glGetUniformLocation(shaderProgram, "u_groundLayerBrushCrispness");
    groundLayerLocations.contourAmount = glGetUniformLocation(shaderProgram, "u_groundLayerContourAmount");
    groundLayerLocations.contourMetres = glGetUniformLocation(shaderProgram, "u_groundLayerContourMetres");
    groundLayerLocations.contourPixels = glGetUniformLocation(shaderProgram, "u_groundLayerContourPixels");
    groundLayerLocations.contourReach = glGetUniformLocation(shaderProgram, "u_groundLayerContourReach");
    groundLayerLocations.contourWobble = glGetUniformLocation(shaderProgram, "u_groundLayerContourWobble");
    groundLayerLocations.floorColor = glGetUniformLocation(shaderProgram, "u_groundLayerFloorColor");
    groundLayerLocations.floorAmount = glGetUniformLocation(shaderProgram, "u_groundLayerFloorAmount");
    groundLayerLocations.floorMetres = glGetUniformLocation(shaderProgram, "u_groundLayerFloorMetres");
    groundLayerLocations.reliefMetres = glGetUniformLocation(shaderProgram, "u_groundLayerReliefMetres");
    groundLayerLocations.crestColor = glGetUniformLocation(shaderProgram, "u_groundLayerCrestColor");
    groundLayerLocations.crestAmount = glGetUniformLocation(shaderProgram, "u_groundLayerCrestAmount");
    groundLayerLocations.crestMetres = glGetUniformLocation(shaderProgram, "u_groundLayerCrestMetres");
    groundLayerLocations.footColor = glGetUniformLocation(shaderProgram, "u_groundLayerFootColor");
    groundLayerLocations.footAmount = glGetUniformLocation(shaderProgram, "u_groundLayerFootAmount");
    groundLayerLocations.footMetres = glGetUniformLocation(shaderProgram, "u_groundLayerFootMetres");
    groundLayerLocations.shadeColor = glGetUniformLocation(shaderProgram, "u_groundLayerShadeColor");
    groundLayerLocations.shadeAmount = glGetUniformLocation(shaderProgram, "u_groundLayerShadeAmount");
    groundLayerLocations.shadeEdge = glGetUniformLocation(shaderProgram, "u_groundLayerShadeEdge");
    groundLayerLocations.shadeSoftness = glGetUniformLocation(shaderProgram, "u_groundLayerShadeSoftness");
    groundLayerLocations.shadowEdgeColor = glGetUniformLocation(shaderProgram, "u_groundLayerShadowEdgeColor");
    groundLayerLocations.shadowEdgeAmount = glGetUniformLocation(shaderProgram, "u_groundLayerShadowEdgeAmount");
    groundLayerLocations.shadowEdgeInside = glGetUniformLocation(shaderProgram, "u_groundLayerShadowEdgeInside");
    groundLayerLocations.shadeSky = glGetUniformLocation(shaderProgram, "u_groundLayerShadeSky");
    groundLayerLocations.shadeSkyMetres = glGetUniformLocation(shaderProgram, "u_groundLayerShadeSkyMetres");
    groundLayerLocations.shadeRipples = glGetUniformLocation(shaderProgram, "u_groundLayerShadeRipples");
    groundLayerLocations.shadeShare = glGetUniformLocation(shaderProgram, "u_groundLayerShadeShare");
    groundLayerLocations.nightToward = glGetUniformLocation(shaderProgram, "u_groundLayerNightToward");
    groundLayerLocations.nightAway = glGetUniformLocation(shaderProgram, "u_groundLayerNightAway");
    groundLayerLocations.nightForm = glGetUniformLocation(shaderProgram, "u_groundLayerNightForm");
    groundLayerLocations.nightLit = glGetUniformLocation(shaderProgram, "u_groundLayerNightLit");
    groundLayerLocations.nightColor = glGetUniformLocation(shaderProgram, "u_groundLayerNightColor");
    groundLayerLocations.nightShare = glGetUniformLocation(shaderProgram, "u_groundLayerNightShare");
    groundLayerLocations.nightBrightness = glGetUniformLocation(shaderProgram, "u_groundLayerNightBrightness");
    groundLayerLocations.beyond = glGetUniformLocation(shaderProgram, "u_groundLayerBeyond");
    groundLayerLocations.cellTexels = glGetUniformLocation(shaderProgram, "u_groundLayerCellTexels");
    groundLayerLocations.lip = glGetUniformLocation(shaderProgram, "u_groundLayerLip");
    groundLayerLocations.hasMarks = glGetUniformLocation(shaderProgram, "u_groundLayerHasMarks");
    groundLayerLocations.markTexelMetres = glGetUniformLocation(shaderProgram, "u_groundLayerMarkTexelMetres");
    groundLayerLocations.markTexelsPerChunk = glGetUniformLocation(shaderProgram, "u_groundLayerMarkTexelsPerChunk");
    groundLayerLocations.markShade = glGetUniformLocation(shaderProgram, "u_groundLayerMarkShade");
    groundLayerLocations.markSmoothing = glGetUniformLocation(shaderProgram, "u_groundLayerMarkSmoothing");
    groundLayerLocations.markReach = glGetUniformLocation(shaderProgram, "u_groundLayerMarkReach");
    groundLayerLocations.hasPressedMarks = glGetUniformLocation(shaderProgram, "u_groundLayerHasPressedMarks");
    groundLayerLocations.hasFreshMarks = glGetUniformLocation(shaderProgram, "u_groundLayerHasFreshMarks");
    groundLayerLocations.pressedMetres = glGetUniformLocation(shaderProgram, "u_groundLayerPressedMetres");
    groundLayerLocations.pressedShade = glGetUniformLocation(shaderProgram, "u_groundLayerPressedShade");
    groundLayerLocations.coversSides = glGetUniformLocation(shaderProgram, "u_groundLayerCoversSides");
    groundLayerLocations.sidesFrom = glGetUniformLocation(shaderProgram, "u_groundLayerSidesFrom");
    groundLayerLocations.onLevelGround = glGetUniformLocation(shaderProgram, "u_groundLayerOnLevelGround");
    groundLayerLocations.wetness = glGetUniformLocation(shaderProgram, "u_groundLayerWetness");
    groundLayerLocations.drying = glGetUniformLocation(shaderProgram, "u_groundLayerDrying");
    groundLayerLocations.wetShade = glGetUniformLocation(shaderProgram, "u_groundLayerWetShade");
    groundLayerLocations.dropMetres = glGetUniformLocation(shaderProgram, "u_groundLayerDropMetres");
    groundLayerLocations.deepShade = glGetUniformLocation(shaderProgram, "u_groundLayerDeepShade");
    groundLayerLocations.deeperShade = glGetUniformLocation(shaderProgram, "u_groundLayerDeeperShade");
    groundLayerLocations.deeper = glGetUniformLocation(shaderProgram, "u_groundLayerDeeper");
    groundLayerLocations.strata = glGetUniformLocation(shaderProgram, "u_groundLayerStrata");
    groundLayerLocations.deep = glGetUniformLocation(shaderProgram, "u_groundLayerDeep");
    groundLayerLocations.floorRelief = glGetUniformLocation(shaderProgram, "u_groundLayerFloorRelief");
    groundLayerLocations.floorLight = glGetUniformLocation(shaderProgram, "u_groundLayerFloorLight");
    groundLayerLocations.floorStones = glGetUniformLocation(shaderProgram, "u_groundLayerFloorStones");
    groundLayerLocations.floorPatches = glGetUniformLocation(shaderProgram, "u_groundLayerFloorPatches");
    groundLayerLocations.floorSpecial = glGetUniformLocation(shaderProgram, "u_groundLayerFloorSpecial");
    groundLayerLocations.floorLeftColor = glGetUniformLocation(shaderProgram, "u_groundLayerFloorLeftColor");
    groundLayerLocations.floorLeft = glGetUniformLocation(shaderProgram, "u_groundLayerFloorLeft");
    groundLayerLocations.floorPolish = glGetUniformLocation(shaderProgram, "u_groundLayerFloorPolish");
    groundLayerLocations.floorHeldToPixel = glGetUniformLocation(shaderProgram, "u_floorHeldToPixel");
    groundLayerLocations.floorSkyTint = glGetUniformLocation(shaderProgram, "u_groundLayerFloorSkyTint");
    groundLayerLocations.speckle = glGetUniformLocation(shaderProgram, "u_groundLayerSpeckle");
    groundLayerLocations.specklePixels = glGetUniformLocation(shaderProgram, "u_groundLayerSpecklePixels");
    groundLayerLocations.speckleReach = glGetUniformLocation(shaderProgram, "u_groundLayerSpeckleReach");
    groundLayerLocations.grainRelief = glGetUniformLocation(shaderProgram, "u_groundLayerGrainRelief");
    groundLayerLocations.rippleCrispness = glGetUniformLocation(shaderProgram, "u_groundLayerRippleCrispness");
    groundLayerLocations.markRelief = glGetUniformLocation(shaderProgram, "u_groundLayerMarkRelief");
    groundLayerLocations.markReliefMetres = glGetUniformLocation(shaderProgram, "u_groundLayerMarkReliefMetres");
    groundLayerLocations.flowCount = glGetUniformLocation(shaderProgram, "u_groundLayerFlowCount");
    groundLayerLocations.flowSpots = glGetUniformLocation(shaderProgram, "u_groundLayerFlowSpots");
    groundLayerLocations.flow = glGetUniformLocation(shaderProgram, "u_groundLayerFlow");
    groundLayerLocations.flowSlope = glGetUniformLocation(shaderProgram, "u_groundLayerFlowSlope");
    groundLayerLocations.lipMetres = glGetUniformLocation(shaderProgram, "u_groundLayerLipMetres");
    groundLayerLocations.lipReach = glGetUniformLocation(shaderProgram, "u_groundLayerLipReach");
    groundLayerLocations.lipShadow = glGetUniformLocation(shaderProgram, "u_groundLayerLipShadow");
    groundLayerLocations.lipShade = glGetUniformLocation(shaderProgram, "u_groundLayerLipShade");
    groundLayerLocations.lipCrease = glGetUniformLocation(shaderProgram, "u_groundLayerLipCrease");
    groundLayerLocations.lipSwell = glGetUniformLocation(shaderProgram, "u_groundLayerLipSwell");
    groundLayerLocations.linesShown = glGetUniformLocation(shaderProgram, "u_groundLinesShown");
    groundLayerLocations.linesCorner = glGetUniformLocation(shaderProgram, "u_groundLinesCorner");
    groundLayerLocations.linesCellMetres = glGetUniformLocation(shaderProgram, "u_groundLinesCellMetres");
    groundLayerLocations.linesCells = glGetUniformLocation(shaderProgram, "u_groundLinesCells");
    groundLayerLocations.linesColor = glGetUniformLocation(shaderProgram, "u_groundLinesColor");
    groundLayerLocations.linesOpacity = glGetUniformLocation(shaderProgram, "u_groundLinesOpacity");
    groundLayerLocations.linesHalfWidth = glGetUniformLocation(shaderProgram, "u_groundLinesHalfWidth");
    groundLayerLocations.linesLeastHalfWidthPixels =
        glGetUniformLocation(shaderProgram, "u_groundLinesLeastHalfWidthPixels");
    groundLayerLocations.linesPeriod = glGetUniformLocation(shaderProgram, "u_groundLinesPeriod");
    groundLayerLocations.linesDashShare = glGetUniformLocation(shaderProgram, "u_groundLinesDashShare");
    groundLayerLocations.linesDotRadius = glGetUniformLocation(shaderProgram, "u_groundLinesDotRadius");
    groundLayerLocations.linesFillColor = glGetUniformLocation(shaderProgram, "u_groundLinesFillColor");
    groundLayerLocations.linesFillOpacity = glGetUniformLocation(shaderProgram, "u_groundLinesFillOpacity");
    groundLayerLocations.linesGlow = glGetUniformLocation(shaderProgram, "u_groundLinesGlow");
    groundLayerLocations.linesReach = glGetUniformLocation(shaderProgram, "u_groundLinesReach");
    groundLayerLocations.linesRoundDashes = glGetUniformLocation(shaderProgram, "u_groundLinesRoundDashes");
    groundLayerLocations.linesBrightness = glGetUniformLocation(shaderProgram, "u_groundLinesBrightness");
    groundLayerLocations.linesSoft = glGetUniformLocation(shaderProgram, "u_groundLinesSoft");
    groundOutlineLocations.place = glGetUniformLocation(shaderProgram, "u_groundOutlinePlace");
    groundOutlineLocations.shape = glGetUniformLocation(shaderProgram, "u_groundOutlineShape");
    groundOutlineLocations.widths = glGetUniformLocation(shaderProgram, "u_groundOutlineWidths");
    groundOutlineLocations.amounts = glGetUniformLocation(shaderProgram, "u_groundOutlineAmounts");
    groundOutlineLocations.ground = glGetUniformLocation(shaderProgram, "u_groundOutlineGround");
    groundOutlineLocations.side = glGetUniformLocation(shaderProgram, "u_groundOutlineSide");
    groundOutlineLocations.color = glGetUniformLocation(shaderProgram, "u_groundOutlineColor");
    groundOutlineLocations.edgeColor = glGetUniformLocation(shaderProgram, "u_groundOutlineEdgeColor");
    // The entity's texture is on unit 0 for good; the shadow map's unit is
    // handed over each frame by SunShadowMap::BindReceiver.
    glUseProgram(shaderProgram);
    glUniform1i(locTexture, 0);
    glUniform1i(locNormalMap, kNormalMapUnit);
    glUniform1i(locMetallicRoughnessMap, kMetallicRoughnessMapUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_emissiveMap"), kEmissiveMapUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_occlusionMap"), kOcclusionMapUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_behind"), kBehindUnit);
    {
        const glm::mat3 unturned(1.0f);
        glUniformMatrix3fv(materialMapLocations.uvTransform, 1, GL_FALSE, glm::value_ptr(unturned));
        glUniform1f(materialMapLocations.alphaCutoff, -1.0f);
    }
    glUniform1i(glGetUniformLocation(shaderProgram, "u_aerialScattering"), AerialPerspectiveGlsl::ScatteringUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_aerialExtinction"), AerialPerspectiveGlsl::ExtinctionUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_groundLayerChunks"), kGroundLayerChunkUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_groundLayerTexels"), kGroundLayerTexelUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_groundLayerCoverage"), kGroundLayerCoverageUnit);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_groundLayerMarks"), kGroundLayerMarkUnit);
    glUniform1i(objectHazeAndClouds.cloudPattern, kObjectCloudPatternUnit);
    glUniform1i(groundLayerLocations.hasLayer, 0);
    glUniform1i(groundLayerLocations.linesShown, 0);
    glUniform1i(locInstanced, 0);
    glGenBuffers(1, &instanceBuffer);

    std::string screenFragmentShader = std::string(kScreenFragmentShaderHead) + ToneCurveGlsl::Srgb() +
                                       kFragmentShaderLaidOn + kScreenFragmentShaderMain;
    screenProgram = GLProgram::LinkProgram(kScreenVertexShader, screenFragmentShader.c_str(), "SceneRenderer/screen");
    screenLocations.mvp = glGetUniformLocation(screenProgram, "u_mvp");
    screenLocations.color = glGetUniformLocation(screenProgram, "u_color");
    screenLocations.hasTexture = glGetUniformLocation(screenProgram, "u_hasTexture");
    screenLocations.tiling = glGetUniformLocation(screenProgram, "u_tiling");
    screenLocations.stochastic = glGetUniformLocation(screenProgram, "u_stochastic");
    screenLocations.roughness = glGetUniformLocation(screenProgram, "u_roughness");
    screenLocations.metallic = glGetUniformLocation(screenProgram, "u_metallic");
    screenLocations.hasMetallicRoughnessMap = glGetUniformLocation(screenProgram, "u_hasMetallicRoughnessMap");
    screenLocations.transmission = glGetUniformLocation(screenProgram, "u_transmission");
    screenLocations.objectNumber = glGetUniformLocation(screenProgram, "u_objectNumber");
    glUseProgram(screenProgram);
    glUniform1i(glGetUniformLocation(screenProgram, "u_texture"), 0);
    glUniform1i(glGetUniformLocation(screenProgram, "u_metallicRoughnessMap"), kMetallicRoughnessMapUnit);

    depthOnlyProgram = GLProgram::LinkProgram(
        (std::string(kGlslVersion) + WorldBendGlsl::Source() + kDepthOnlyVertexShader).c_str(), kDepthOnlyFragmentShader,
        "SceneRenderer/depth");
    locDepthOnlyMvp = glGetUniformLocation(depthOnlyProgram, "u_mvp");
    locDepthOnlyModel = glGetUniformLocation(depthOnlyProgram, "u_model");

    spriteProgram =
        GLProgram::LinkProgram((std::string(kGlslVersion) + WorldBendGlsl::Source() + kSpriteVertexShader).c_str(),
                               kSpriteFragmentShader, "SceneRenderer/sprite");
    locSpriteMvp = glGetUniformLocation(spriteProgram, "u_mvp");
    locSpriteModel = glGetUniformLocation(spriteProgram, "u_model");
    locSpriteShape = glGetUniformLocation(spriteProgram, "u_shape");
    locSpriteColor = glGetUniformLocation(spriteProgram, "u_color");
    locSpriteHalfSize = glGetUniformLocation(spriteProgram, "u_halfSize");
    locSpriteCornerRadius = glGetUniformLocation(spriteProgram, "u_cornerRadius");
    locSpriteArc = glGetUniformLocation(spriteProgram, "u_arc");
    locSpriteOutlineWidth = glGetUniformLocation(spriteProgram, "u_outlineWidth");
    locSpriteOutlineColor = glGetUniformLocation(spriteProgram, "u_outlineColor");
    locSpriteFill = glGetUniformLocation(spriteProgram, "u_fill");
    locSpriteSoftness = glGetUniformLocation(spriteProgram, "u_softness");
    locSpriteGlyphSoftness = glGetUniformLocation(spriteProgram, "u_glyphSoftness");
    locSpriteIsBackdrop = glGetUniformLocation(spriteProgram, "u_isBackdrop");
    locSpriteTargetSize = glGetUniformLocation(spriteProgram, "u_targetSize");
    locSpriteBackdropOrigin = glGetUniformLocation(spriteProgram, "u_backdropOrigin");
    glUseProgram(spriteProgram);
    glUniform1i(glGetUniformLocation(spriteProgram, "u_texture"), 0);
    glUniform1i(glGetUniformLocation(spriteProgram, "u_backdrop"), kSpriteBackdropUnit);
    glUniform1f(glGetUniformLocation(spriteProgram, "u_glyphEdge"), GhostText::GlyphAtlas::EdgeValue());

    glUseProgram(0);

    meshLibrary.Initialize();
    shadowMap.Initialize();
    skinningPass.Initialize();

    LogService::Log("[SceneRenderer] GL resources ready. Shadow map " + std::to_string(shadowMap.MapSize()) + "x" +
                    std::to_string(shadowMap.MapSize()) + ".");

    resourcesReady = true;
}

void SceneRenderer::Render(int targetWidth, int targetHeight, GameView view, const SceneCamera& sceneCamera,
                           bool isUiLayerDeferred)
{
    deferredUiDraws.clear();
    if (targetWidth <= 0 || targetHeight <= 0)
    {
        return;
    }
    // Chosen again by this frame's shadow pass, which a traced frame skips.
    placedHeightfields.clear();

    // Until the driver has compiled the programs the last process linked
    // (GLProgram::BeginWarmUp), linking them here would hold the main
    // thread for as long as it takes, the editor's own frame with it: the
    // world is not drawn meanwhile, and the picture is the background
    // GameHost cleared to, as while the first atmosphere is built.
    if (GLProgram::IsWarmingUp())
    {
        PictureCompleteness::NoteMissing();
        return;
    }

    EnsureResources();

    // Every Animator's pose, worked out where it changed (skeletal-animation.md
    // D8), before anything is placed by it.
    {
        std::chrono::steady_clock::time_point poseStart = std::chrono::steady_clock::now();
        scene.PoseAnimators();
        lastPoseMilliseconds =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - poseStart).count();
    }

    SceneService* sceneService = &scene;
    entt::registry& registry = sceneService->GetRegistry();
    auto renderView = registry.view<TransformComponent, MeshRendererComponent>();

    // The light is the authored scene's: what the registry was built from, which
    // is what the project stores. No behaviour can change it, so a run leaves it
    // where Play found it.
    const EnvironmentSpec& environment = sceneService->AuthoredScene().environment;
    SceneLight light = ResolveEnvironment(environment);

    // A physical sky (photoreal.md M2a): its atmosphere over the scene's sun,
    // and every light in physical units, onto the same uniforms — the sun's
    // illuminance at the ground through the air, as the colour that, times
    // kSunStrength, is that illuminance over pi (what a white face lit by it
    // reflects); the fill the sky's illuminance over pi; the exposure the
    // camera's EV100 makes of it (1 / (1.2 * 2^EV100), as a light meter's
    // calibration has it) times the scene's own. A glow is then candela per
    // square metre as it stands.
    glm::vec3 sunDiskRadiance(0.0f);
    // The scene's tint of a physical sun, which a volume of clouds is lit by
    // at its own heights (Sands E51).
    glm::vec3 physicalSunTint(1.0f);
    if (environment.hasPhysicalSky)
    {
        AtmosphereParameters parameters;
        parameters.groundAlbedo = glm::vec3(std::clamp(environment.skyGroundAlbedo, 0.0f, 1.0f));
        parameters.mieScattering *= std::max(environment.skyHaze, 0.0f);
        parameters.mieAbsorption *= std::max(environment.skyHaze, 0.0f);
        parameters.sunIlluminance = std::max(environment.sunIlluminance, 0.0f);
        parameters.sunAngularDiameter = std::clamp(environment.sunAngularDiameter, 0.01f, 20.0f);
        UpdateSky(parameters, light.sunDirection);
        // The first atmosphere is built on the builder's thread (UpdateSky):
        // until it is in, nothing of the world can be lit, so nothing of it
        // is drawn, and the picture is the background GameHost cleared to.
        if (!atmosphere.IsComputed())
        {
            PictureCompleteness::NoteMissing();
            return;
        }
        // sunColor and sunIntensity still tint and scale the sun, its disk too.
        // The sun's own light is this frame's sun's, read off the air's table;
        // the sky's is its tables', which can be a build behind a moving sun.
        glm::vec3 tint = light.sunColor;
        physicalSunTint = tint;
        glm::vec3 sunAtObserver = atmosphere.SunIlluminanceAtObserver(light.sunDirection);
        light.sunColor = tint * sunAtObserver / (kPiFloat * LightingConstants::SunStrength);
        // The disk drawn as dim as the scene says (E63), its light not.
        float diskBrightness = std::isfinite(environment.sunDiskBrightness)
                                   ? std::clamp(environment.sunDiskBrightness, 0.0f, 1.0f)
                                   : 1.0f;
        sunDiskRadiance = atmosphere.SunDiskRadiance(light.sunDirection) * tint * light.sunIntensity * diskBrightness;
        light.ambient = atmosphere.SkyIrradiance() / kPiFloat;
        // "auto" (photoreal.md M2b) is an incident-light meter's reading: the
        // illuminance on the ground, the sun's at its angle and the sky's,
        // as EV100 = log2(E * 100 / 250), the meters' calibration constant;
        // held between the scene's least (ev100Min, a moonless night's
        // unless it names one; Sands E15) and a snowfield's.
        float ev100 = environment.cameraEv100;
        if (environment.cameraAutoExposure)
        {
            glm::vec3 ground = sunAtObserver * std::max(light.sunDirection.y, 0.0f) + atmosphere.SkyIrradiance();
            float illuminance = 0.2126f * ground.r + 0.7152f * ground.g + 0.0722f * ground.b;
            float least = std::clamp(environment.cameraEv100Min, -4.0f, 17.0f);
            ev100 = std::clamp(std::log2(std::max(illuminance, 1e-6f) * 100.0f / 250.0f), least, 17.0f);
        }
        light.exposure *= 1.0f / (1.2f * std::pow(2.0f, ev100));
        light.hasSky = false;
    }
    // The camera's compensation, in stops, and its curve, in any scene.
    light.exposure *= std::pow(2.0f, environment.cameraExposureCompensation);
    // The air between the camera and what it sees (photoreal.md M6a): a
    // physical sky's, in the Game view, where that sky is drawn behind it.
    float aerialDistanceScale = std::max(environment.skyDistanceScale, 0.0f);
    // The material view (RasterDebug's materialView) shows numbers as
    // colours: what the frame would add over the picture is left out.
    RasterDebugSettings frameDebug = RasterDebug();
    if (frameDebug.materialView != RasterDebugSettings::MaterialViewOff)
    {
        frameDebug.ambientOcclusion = false;
        frameDebug.contactShadows = false;
        frameDebug.bloom = false;
        frameDebug.heatShimmer = false;
        frameDebug.mirage = false;
        frameDebug.grain = false;
        frameDebug.ink = false;
    }
    const RasterDebugSettings& debug = frameDebug;
    bool hasAerialPerspective = environment.hasPhysicalSky && view == GameView::Game && aerialDistanceScale > 0.0f &&
                                aerialScatteringTexture != 0 && debug.aerialPerspective;
    int toneMapping = (environment.cameraToneMapping == "agx") ? ToneCurveGlsl::CurveAgx : ToneCurveGlsl::CurveRollOff;
    // AgX's brightness in the light's own colour (Sands E31), raster: the
    // object and sky programs take it, the tracer's composite keeps AgX's own.
    float keepColor = std::isfinite(environment.cameraKeepColor)
                          ? std::clamp(environment.cameraKeepColor, 0.0f, 1.0f)
                          : 0.0f;
    // The camera's look and the light's colours (Sands E27), from the light
    // as this frame has it, each off unless the scene names it.
    CameraLook look = CameraLooks::From(environment);
    LightStyle style =
        ResolveLightStyle(environment, light.sunDirection, light.sunColor, light.sunIntensity, light.ambient);
    ResolveHazeAndClouds(environment, light.sunDirection, LightingConstants::SunStrength * light.sunIntensity *
                                                             light.sunColor,
                         light.ambient * style.fillStrength, view == GameView::Game);
    ResolveSkyPaint(environment, light.sunDirection,
                    LightingConstants::SunStrength * light.sunIntensity * light.sunColor,
                    light.ambient * style.fillStrength);
    ResolveAir(environment, light.sunDirection, LightingConstants::SunStrength * light.sunIntensity * light.sunColor,
               light.ambient * style.fillStrength, view == GameView::Game);
    ResolveMist(environment, light.sunDirection, LightingConstants::SunStrength * light.sunIntensity * light.sunColor,
                light.ambient * style.fillStrength, view == GameView::Game);

    float fov = glm::radians(World::CameraFovDegrees);
    float nearPlane = World::CameraNear;
    float farPlane = World::CameraFar;
    float aspect = (float)targetWidth / (float)targetHeight;
    glm::vec3 cameraCenter(0.0f, World::CameraFrameCenterY, 0.0f);
    glm::vec3 cameraEye;
    glm::vec3 cameraUp(0.0f, 1.0f, 0.0f);

    if (view == GameView::Scene)
    {
        // The Scene view is navigated, so it simply reads wherever the editor
        // camera has been left — projection included. The editor builds its
        // picking ray from those same numbers, so reading them here is what
        // keeps a click landing on what it looks like it landed on.
        cameraCenter = sceneCamera.focusPoint;
        cameraEye = sceneCamera.eyePosition;
        cameraUp = sceneCamera.upDirection;
        fov = glm::radians(sceneCamera.verticalFovDegrees);
        nearPlane = sceneCamera.nearPlane;
        farPlane = sceneCamera.farPlane;
    }
    else
    {
        // The scene's own camera (camera-object.md): it stands where its
        // Transform puts it and looks down its own -Z, its own +Y up, through
        // its own lens. A scene without one shows nothing but its sky, the way
        // Unity shows no picture without a camera; the editor says why
        // (SceneGame::GameViewNotice).
        entt::entity gameCamera = sceneService->GameCamera();
        if (gameCamera == entt::null)
        {
            lastView.isValid = false;
            if (light.hasSky)
            {
                glClearColor(light.skyColor.r, light.skyColor.g, light.skyColor.b, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            return;
        }

        const TransformComponent& transform = registry.get<TransformComponent>(gameCamera);
        const CameraComponent& camera = registry.get<CameraComponent>(gameCamera);
        glm::quat turn = RotationMath::ToQuat(transform.rotation);
        cameraEye = glm::vec3(transform.x, transform.y, transform.z);
        cameraUp = turn * glm::vec3(0.0f, 1.0f, 0.0f);
        // The point it looks at as far ahead as a new scene's camera stands
        // from its stage: where the Game view's shadow is centred, below.
        cameraCenter = cameraEye + turn * glm::vec3(0.0f, 0.0f, -1.0f) * DefaultCameraPose().distance;
        fov = glm::radians(camera.fieldOfView);
        nearPlane = camera.nearPlane;
        farPlane = camera.farPlane;
    }

    glm::mat4 projection = DepthRange::Perspective(fov, aspect, nearPlane, farPlane);
    // The air takes all by the far plane (E89), so what is drawn to it meets
    // the sky past it.
    frameHazeAndClouds.airFar = frameHazeAndClouds.hasAir ? farPlane : 0.0f;
    glm::mat4 viewMatrix = glm::lookAt(cameraEye, cameraCenter, cameraUp);
    glm::mat4 viewProjection = projection * viewMatrix;
    // The world's bend (WorldBend.h), the Game view's alone. What it lowers
    // into the picture stood over the top of it, so what the camera sees is
    // worked out with a wider lens: half as much again as it bends, for the
    // picture's corners. None where the frame is traced, whose rays run
    // straight.
    // Its large flat pieces come in smaller triangles, to bend with it.
    constexpr float kLongestBentEdge = 2.5f;
    Contexts::Get<AssetService>()->SetLongestMeshEdge(environment.hasWorldBend ? kLongestBentEdge : 0.0f);
    frameBend = WorldBend();
    glm::mat4 seenViewProjection = viewProjection;
    float seenFov = fov;
    if (view == GameView::Game && environment.hasWorldBend && std::isfinite(environment.worldBendDegrees) &&
        std::isfinite(environment.worldBendMetres) && environment.worldBendDegrees > 0.0f &&
        environment.lighting != SceneLighting::PathTraced)
    {
        frameBend.eye = glm::vec2(cameraEye.x, cameraEye.z);
        frameBend.slope = std::tan(glm::radians(std::min(environment.worldBendDegrees, 20.0f)));
        frameBend.metres = std::clamp(environment.worldBendMetres, 1.0f, 1000.0f);
        const float wider = 1.5f * frameBend.Radians();
        const float halfAcross = std::min(std::atan(std::tan(0.5f * fov) * aspect) + wider, glm::radians(85.0f));
        seenFov = std::min(fov + 2.0f * wider, glm::radians(170.0f));
        seenViewProjection =
            DepthRange::Perspective(seenFov, std::tan(halfAcross) / std::tan(0.5f * seenFov), nearPlane, farPlane) *
            viewMatrix;
    }
    frameBendUp = viewProjection[1];
    UseBend(spriteProgram, true);
    lastView.view = viewMatrix;
    lastView.projection = projection;
    lastView.eyePosition = cameraEye;
    lastView.isValid = true;

    // The regions the sun's shadow covers, nearest first: a point takes the
    // first that holds it. The Game view's first goes with its camera,
    // ShadowFrameRadius around the point ahead of it: for a new scene's
    // camera, exactly its stage. The Scene view's goes wherever the editor
    // camera looks, and grows with it. Then, in either view, two round what
    // the camera sees out to ShadowFarDistance (sands-engine.md E5b).
    // Before them all, what the camera sees nearest it, in texels of its
    // own (graphics-quality.md M3, World::ShadowNearDistance).
    SunShadowMap::Region shadowRegions[SunShadowMap::MaximumCascades];
    // The nearest as the lens has it: the bend is nothing there.
    shadowRegions[0] =
        SunShadowMap::AroundViewSlice(cameraEye, cameraCenter - cameraEye, cameraUp, std::tan(0.5f * fov), aspect, 0.0f,
                                      World::ShadowNearDistance);
    float tangentHalfVertical = std::tan(0.5f * seenFov);
    shadowRegions[1].center = cameraCenter;
    shadowRegions[1].radius = World::ShadowFrameRadius;
    if (view == GameView::Scene)
    {
        shadowRegions[1] = SunShadowMap::AroundCamera(cameraCenter, cameraEye, kSceneShadowRadiusPerDistance,
                                                      World::CameraFrameRadius);
    }
    shadowRegions[2] = SunShadowMap::AroundViewSlice(cameraEye, cameraCenter - cameraEye, cameraUp,
                                                     tangentHalfVertical, aspect, 0.0f, World::ShadowSplitDistance);
    shadowRegions[3] = SunShadowMap::AroundViewSlice(cameraEye, cameraCenter - cameraEye, cameraUp,
                                                     tangentHalfVertical, aspect, World::ShadowSplitDistance,
                                                     World::ShadowFarDistance);

    // Clouds as a volume (Sands E51): the ground's shadow under them round
    // what the view looks from (the Game view's camera, the Scene view's
    // focus), in either view; and in the Game view under a physical sky
    // their picture, lit by the sun through the air at each of their
    // heights, which the sky program lays over the sky. Both before anything
    // reads them; a shadow that could not be made leaves the frame without
    // its clouds, and a picture that could not, without their picture.
    if (frameHazeAndClouds.hasCloudVolume)
    {
        RenderTiming::Pass cloudVolumePass("cloud volume");
        const CloudVolume::Settings& volume = frameHazeAndClouds.cloudVolumeSettings;
        glm::vec3 shadowCentre = (view == GameView::Game) ? cameraEye : cameraCenter;
        if (!cloudVolume.RenderShadow(volume, light.sunDirection, shadowCentre))
        {
            frameHazeAndClouds.hasClouds = false;
            frameHazeAndClouds.hasCloudVolume = false;
        }
        else if (view == GameView::Game && environment.hasPhysicalSky)
        {
            CloudVolume::Light cloudLight;
            cloudLight.sunDirection = light.sunDirection;
            float sunCosine = Atmosphere::NormalizedSun(light.sunDirection).y;
            glm::vec3 lightAtTop =
                physicalSunTint * light.sunIntensity * atmosphere.Parameters().sunIlluminance / kPiFloat;
            for (int height = 0; height < CloudVolume::SunHeights; ++height)
            {
                cloudLight.sunLight[height] =
                    lightAtTop * atmosphere.Transmittance(1000.0f * static_cast<float>(height), sunCosine) *
                    frameHazeAndClouds.cloudSunTint * light.exposure;
            }
            cloudLight.skyLight = frameHazeAndClouds.cloudSkyLight * frameHazeAndClouds.cloudAmbientTint * light.exposure;
            cloudLight.groundLight =
                frameHazeAndClouds.cloudGroundLight * frameHazeAndClouds.cloudAmbientTint * light.exposure;
            cloudLight.exposure = light.exposure;
            frameHazeAndClouds.hasCloudPicture =
                cloudVolume.RenderPicture(volume, cloudLight, viewProjection, cameraEye, frameBend, targetWidth, targetHeight);
        }
    }

    // A scene with a sky of its own fills the Game view with it. One without
    // leaves GameHost's clear — the background its host hands it, the
    // editor's scene background. The Scene view is the editor's surface and
    // keeps that background whatever the sky. First, so a traced picture is
    // blended over it where it covers nothing, as raster leaves it there.
    RenderTiming::BeginPass("sky");
    // From here the frame's light is kept apart from the target's colour
    // (LightTarget, graphics-quality.md M1), until the last pass takes it
    // through the tone curve. A sky that is one colour is a colour of the
    // screen, so it is the background the last pass shows where nothing is
    // drawn, in place of the host's.
    lightTarget.Begin(targetWidth, targetHeight);
    if (view == GameView::Game && light.hasSky)
    {
        if (lightTarget.IsOn())
        {
            lightTarget.SetBackground(light.skyColor);
        }
        else
        {
            glClearColor(light.skyColor.r, light.skyColor.g, light.skyColor.b, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    // A physical sky is drawn there instead, over the same clear.
    if (view == GameView::Game && environment.hasPhysicalSky)
    {
        DrawSky(viewProjection, targetWidth, targetHeight, light.sunDirection, sunDiskRadiance, light.exposure,
                toneMapping, keepColor, look, 2.0f * std::tan(0.5f * fov) / static_cast<float>(targetHeight));
    }
    RenderTiming::EndPass();

    // The sky all round, for what reflects it (graphics-quality.md M3).
    hasSkyCube = false;
    if (environment.hasPhysicalSky && debug.skyCube && lightTarget.IsOn())
    {
        RenderTiming::Pass skyCubePass("sky cube");
        UpdateSkyCube(light.sunDirection, toneMapping, keepColor, look);
    }

    // Whether the draw spreads what is behind it (drawSeeThrough), and how
    // many pixels a metre spans a metre from the eye.
    bool spreadsBehind = false;
    const float pixelsPerMetre = 0.5f * static_cast<float>(targetHeight) * std::abs(projection[1][1]);

    // The untextured view (RasterDebug's untextured): every draw in one grey.
    // It is made of what each draw is given and of nothing in the programs,
    // which a picture in its own colours would pay for.
    const bool isUntextured = debug.IsUntextured();
    const float glassShine = debug.glassShine * GlassShineByDay(environment);
    AlphaAlone alphaAlone;
    auto useColor = [&](const glm::vec4& color)
    {
        const glm::vec4 shown = isUntextured ? glm::vec4(PlainPartColor, color.a) : color;
        glUniform4fv(locColor, 1, glm::value_ptr(shown));
    };
    // Its ground's shade and night, in the hue of the light they stand in:
    // the fill's, and the light on level ground.
    UntexturedLight untexturedLight;
    if (isUntextured)
    {
        untexturedLight.shade = light.ambient;
        if (style.hasShade)
        {
            untexturedLight.shade *= glm::mix(glm::vec3(1.0f), style.shadeTint, style.shadeAmount);
        }
        untexturedLight.level = untexturedLight.shade * style.fillStrength +
                                LightingConstants::SunStrength * std::max(light.sunDirection.y, 0.0f) *
                                    light.sunIntensity * light.sunColor;
    }
    const UntexturedLight* untextured = isUntextured ? &untexturedLight : nullptr;

    // The material a draw is lit in: its numbers, its glow and its images.
    auto useMaterial = [&](GLuint texture, const EntityMaterial& shown) {
        // A material without its images, when set_raster_debug says so.
        EntityMaterial material = shown;
        if (!debug.meshImages)
        {
            texture = 0;
            material.normalMap = 0;
            material.metallicRoughnessMap = 0;
            material.emissiveMap = 0;
            material.occlusionMap = 0;
        }
        if (debug.plainParts && material.isFilePart)
        {
            texture = 0;
            float opacity = material.opacity;
            material = EntityMaterial();
            material.opacity = opacity;
            material.roughness = 0.7f;
            material.isDoubleSided = shown.isDoubleSided;
        }
        if (isUntextured)
        {
            // An image is read only where its alpha says what is there.
            texture = (shown.opaqueTexture || shown.transmission > 0.0f) ? 0 : texture;
            alphaAlone.Show(texture);
            material = UntexturedMaterial(shown, debug.untexturedRelief);
        }
        glUniform1f(locRoughness, material.roughness);
        glUniform3fv(locEmissive, 1, glm::value_ptr(material.emissive));
        glUniform3fv(locSoftLight, 1, glm::value_ptr(material.softLight));
        glUniform3f(locShine, glassShine * material.shine.x, material.shine.y, material.shine.z);
        glUniform1f(locMetallic, material.metallic);
        glUniform1f(locNormalScale, material.normalScale);
        glUniform1i(locHasNormalMap, (material.normalMap != 0) ? 1 : 0);
        glUniform1i(locHasMetallicRoughnessMap, (material.metallicRoughnessMap != 0) ? 1 : 0);
        glUniform1i(locOpaqueTexture, material.opaqueTexture ? 1 : 0);
        glUniform1f(locTransmission, material.transmission);
        glUniform1f(locIor, material.ior);
        glUniform1f(locBehindBlur, (spreadsBehind && material.isFrosted)
                                       ? kFrostedMetres * material.roughness * material.roughness * pixelsPerMetre
                                       : 0.0f);
        glUniform1i(materialMapLocations.ownCoat, material.hasOwnCoat ? 1 : 0);
        glUniform1f(materialMapLocations.coat, material.coat);
        glUniform1f(materialMapLocations.coatRoughness, material.coatRoughness);
        glUniform3fv(materialMapLocations.sheenColor, 1, glm::value_ptr(material.sheenColor));
        glUniform1f(materialMapLocations.sheenRoughness, material.sheenRoughness);
        glUniform1i(materialMapLocations.detailKind, material.detailKind);
        glUniform1f(materialMapLocations.detailMetres, material.detailMetres);
        glUniform1f(materialMapLocations.detailStrength, material.detailStrength);
        // The maps repeat as the texture does, on units of their own; unit 0
        // is left the active one, as everything after expects.
        auto bindMap = [](int unit, GLuint map) {
            if (map == 0)
            {
                return;
            }
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, map);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glActiveTexture(GL_TEXTURE0);
        };
        bindMap(kNormalMapUnit, material.normalMap);
        bindMap(kMetallicRoughnessMapUnit, material.metallicRoughnessMap);
        bindMap(kEmissiveMapUnit, material.emissiveMap);
        bindMap(kOcclusionMapUnit, material.occlusionMap);
        glUniform1i(materialMapLocations.hasEmissiveMap, (material.emissiveMap != 0) ? 1 : 0);
        glUniform1i(materialMapLocations.hasOcclusionMap, (material.occlusionMap != 0) ? 1 : 0);
        glUniform1f(materialMapLocations.occlusionStrength, material.occlusionStrength);
        glUniform1f(materialMapLocations.alphaCutoff, material.alphaCutoff);
        // A cutout by the samples it covers (M5).
        if (material.alphaCutoff >= 0.0f)
        {
            glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        }
        else
        {
            glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
        }
        glUniform1i(materialMapLocations.doubleSided, material.isDoubleSided ? 1 : 0);
        glUniformMatrix3fv(materialMapLocations.uvTransform, 1, GL_FALSE, glm::value_ptr(material.uvTransform));

        glUniform1i(locHasTexture, (texture != 0) ? 1 : 0);
        if (texture != 0)
        {
            glBindTexture(GL_TEXTURE_2D, texture);
            // Past its edge the texture repeats, which is what tiling needs;
            // the sprite program clamps the same texture at its bind, so each
            // sets what it wants rather than trusting the other left it.
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        }
        // Every image is laid on alike, a map with no texture beside it too.
        glUniform2fv(locTiling, 1, glm::value_ptr(material.tiling));
        glUniform1i(locStochastic, material.stochastic ? 1 : 0);
        glUniform1i(locGroundRoadMesh, material.groundRoad ? 1 : 0);
    };

    // One entity: a named mesh in one draw, or a part at a time in the
    // materials its file gave them (photoreal.md M3b), or a game-made one a
    // section at a time, each section in its own colour times the entity's.
    // Which parts of a mesh file drawMesh draws: all of them, or, for an
    // entity drawn with what is seen through, its opaque parts first and its
    // see-through ones after (the see-through pass below).
    enum class PartsDrawn
    {
        All,
        Opaque,
        SeenThrough
    };
    PartsDrawn partsDrawn = PartsDrawn::All;
    auto drawMesh = [&](const Mesh* mesh, const GeneratedMeshComponent* generated, const glm::mat4& model,
                        const glm::vec4& color, GLuint texture, const EntityMaterial& material) {
        glm::mat4 mvp = viewProjection * model;
        glm::mat3 normalMatrix = NormalMatrix(model);
        glUniformMatrix4fv(locMvp, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix3fv(locNormalMatrix, 1, GL_FALSE, glm::value_ptr(normalMatrix));
        glUniform1i(locJointTinted, (generated == nullptr && mesh->hasJointTints && !isUntextured) ? 1 : 0);

        // Back faces left out where none can be seen: an opaque, closed mesh
        // the model does not mirror (graphics-quality.md M2).
        SetBackFacesCulled(generated == nullptr && material.opacity >= 1.0f && material.transmission <= 0.0f &&
                           MayCullBackFaces(*mesh, model));
        if (generated == nullptr)
        {
            glBindVertexArray(mesh->vao);
            if (mesh->sections.empty())
            {
                useMaterial(texture, material);
                useColor(color);
                DrawMeshIndices(0, mesh->indexCount);
                return;
            }
            AssetService* assets = Contexts::Get<AssetService>();
            for (const MeshSection& section : mesh->sections)
            {
                const bool hasOwn =
                    section.materialIndex >= 0 && section.materialIndex < static_cast<int>(mesh->materials.size());
                if (partsDrawn != PartsDrawn::All)
                {
                    const bool isSeenThrough =
                        hasOwn ? IsSeenThrough(mesh->materials[section.materialIndex])
                               : (material.opacity < 1.0f || (material.transmission > 0.0f && !isUntextured));
                    if (isSeenThrough != (partsDrawn == PartsDrawn::SeenThrough))
                    {
                        continue;
                    }
                }
                if (!hasOwn)
                {
                    useMaterial(texture, material);
                    useColor(color);
                }
                else
                {
                    const MeshMaterial& own = mesh->materials[section.materialIndex];
                    useMaterial(assets->TextureForName(own.baseColorTexture), PartMaterial(material, own, *assets));
                    glm::vec4 partColor = PartColor(color, own);
                    useColor(partColor);
                }
                DrawMeshIndices(static_cast<GLsizei>(section.firstVertex), static_cast<GLsizei>(section.vertexCount));
            }
            return;
        }

        useMaterial(texture, material);
        const DynamicMesh& uploaded = GeneratedMeshFor(*generated);
        if (generated->mesh->sections.empty())
        {
            useColor(color);
            uploaded.Draw();
            return;
        }
        // A section in a material of the game's (photoreal.md M6b) is drawn
        // as a mesh file's part, the entity's material put back after it.
        const std::vector<MeshMaterial>& materials = generated->mesh->materials;
        bool isInPart = false;
        for (const GeneratedMeshSection& section : generated->mesh->sections)
        {
            if (section.materialIndex >= 0 && section.materialIndex < static_cast<int>(materials.size()))
            {
                AssetService* assets = Contexts::Get<AssetService>();
                const MeshMaterial& own = materials[section.materialIndex];
                useMaterial(assets->TextureForName(own.baseColorTexture), SectionMaterial(material, own, *assets));
                glm::vec4 partColor = PartColor(color, own);
                useColor(partColor);
                isInPart = true;
            }
            else
            {
                if (isInPart)
                {
                    useMaterial(texture, material);
                    isInPart = false;
                }
                glm::vec4 sectionColor = SectionColor(color, section.color);
                useColor(sectionColor);
            }
            uploaded.DrawRange(static_cast<GLsizei>(section.firstIndex), static_cast<GLsizei>(section.indexCount));
        }
    };

    // The depth alone of what drawMesh draws opaque, by the depth program: a
    // cutout's parts left out, since what their image leaves open hides
    // nothing.
    auto drawDepth = [&](const Mesh* mesh, const GeneratedMeshComponent* generated, const glm::mat4& model) {
        glm::mat4 mvp = viewProjection * model;
        glUniformMatrix4fv(locDepthOnlyMvp, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniformMatrix4fv(locDepthOnlyModel, 1, GL_FALSE, glm::value_ptr(model));
        SetBackFacesCulled(generated == nullptr && MayCullBackFaces(*mesh, model));
        const std::vector<MeshMaterial>& materials =
            (generated != nullptr) ? generated->mesh->materials : mesh->materials;
        auto isCutout = [&](int materialIndex) {
            return materialIndex >= 0 && materialIndex < static_cast<int>(materials.size()) &&
                   materials[materialIndex].alphaMode == MeshMaterial::AlphaMode::Mask;
        };
        bool hasCutout = false;
        for (const MeshMaterial& own : materials)
        {
            hasCutout = hasCutout || own.alphaMode == MeshMaterial::AlphaMode::Mask;
        }
        if (generated != nullptr)
        {
            const DynamicMesh& uploaded = GeneratedMeshFor(*generated);
            if (!hasCutout || generated->mesh->sections.empty())
            {
                uploaded.Draw();
                return;
            }
            for (const GeneratedMeshSection& section : generated->mesh->sections)
            {
                if (!isCutout(section.materialIndex))
                {
                    uploaded.DrawRange(static_cast<GLsizei>(section.firstIndex),
                                       static_cast<GLsizei>(section.indexCount));
                }
            }
            return;
        }
        glBindVertexArray(mesh->vao);
        if (!hasCutout || mesh->sections.empty())
        {
            DrawMeshIndices(0, mesh->indexCount);
            return;
        }
        for (const MeshSection& section : mesh->sections)
        {
            if (!isCutout(section.materialIndex))
            {
                DrawMeshIndices(static_cast<GLsizei>(section.firstVertex), static_cast<GLsizei>(section.vertexCount));
            }
        }
    };

    // A scene that asks to be path traced is, in either view (path-tracing.md
    // D3, D6), wherever the machine can trace it: the tracer draws what every
    // MeshRenderer would,
    // over the depth raster draws for them, which sprites and text are then
    // drawn against. Anything else, and a frame the tracer could not draw, is
    // raster.
    for (std::vector<InstanceDraw>& draws : instanceDraws)
    {
        draws.clear();
    }
    bool isTraced = false;
    // The untextured view is raster's alone.
    if (sceneService->AuthoredScene().environment.lighting == SceneLighting::PathTraced && pathTracer.CanTrace() &&
        !isUntextured)
    {
        PathTracedFrame tracedFrame;
        tracedFrame.targetWidth = targetWidth;
        tracedFrame.targetHeight = targetHeight;
        tracedFrame.view = viewMatrix;
        tracedFrame.projection = projection;
        tracedFrame.eyePosition = cameraEye;
        tracedFrame.exposure = light.exposure;
        tracedFrame.sunDirection = light.sunDirection;
        tracedFrame.sunColor = light.sunColor;
        tracedFrame.sunIntensity = light.sunIntensity;
        tracedFrame.ambient = light.ambient;
        tracedFrame.toneMapping = toneMapping;
        tracedFrame.look = look;
        tracedFrame.bloom = std::clamp(environment.cameraBloom, 0.0f, 1.0f);
        // A physical scene's light is handed to the GPU pre-exposed, so it
        // fits half floats, and its escaped rays read the sky (M2a).
        if (environment.hasPhysicalSky)
        {
            tracedFrame.radianceScale = light.exposure;
            tracedFrame.skyView = &atmosphere.SkyViewTexels();
            tracedFrame.skyVersion = skyVersion;
            tracedFrame.missesShowSky = (view == GameView::Game);
            tracedFrame.sunDiskRadiance = sunDiskRadiance;
            tracedFrame.sunDiskCosine = std::cos(glm::radians(0.5f * atmosphere.Parameters().sunAngularDiameter));
        }
        // What the target holds where nothing is hit: the last colour it was
        // cleared to (GameHost's, or the sky's just above), which a real-time
        // picture carries inside it (M4's research: nothing but clears comes
        // before this).
        GLfloat clearColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
        tracedFrame.backgroundEncoded = glm::vec3(clearColor[0], clearColor[1], clearColor[2]);
        GatherTracedWorld(tracedFrame);
        // The screen's albedo (photoreal.md M4a): what the opaque pass would
        // draw, and glass, which the tracer meets as a surface, each in its
        // colour times its texture, into a target of its own, four samples a
        // pixel and resolved, so an edge is the two colours blended as the
        // traced albedo's is. Nothing at all is white, as a traced miss is.
        // Its depth is what the aerial perspective finds each pixel's
        // distance in (M6a), so the pass runs for either. It is drawn by a
        // program of its own, nearest first (DrawScreenAlbedo, M6c).
        bool hasTargetDepth = false;
        bool hasScreenDetail = Contexts::Get<RayTracingService>()->GetDebugSettings().screenDetail;
        if ((hasScreenDetail || hasAerialPerspective) && EnsureScreenAlbedo(targetWidth, targetHeight))
        {
            GLint drawFramebuffer = 0;
            GLint readFramebuffer = 0;
            GLint viewport[4] = {0, 0, 0, 0};
            GLint targetSamples = 0;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
            glGetIntegerv(GL_VIEWPORT, viewport);
            glGetIntegerv(GL_SAMPLES, &targetSamples);
            GLboolean wasBlending = glIsEnabled(GL_BLEND);
            glBindFramebuffer(GL_FRAMEBUFFER, screenAlbedoMultisampleFramebuffer);
            glViewport(0, 0, targetWidth, targetHeight);
            GLfloat white[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            GLfloat nothing[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            glClearBufferfv(GL_COLOR, 0, white);
            glClearBufferfv(GL_COLOR, 1, nothing);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDisable(GL_BLEND);
            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
            DrawScreenAlbedo(viewProjection);
            glBindVertexArray(0);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, screenAlbedoMultisampleFramebuffer);
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, screenAlbedoFramebuffer);
            glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                              GL_NEAREST);
            glReadBuffer(GL_COLOR_ATTACHMENT1);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, screenObjectFramebuffer);
            glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                              GL_NEAREST);
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            if (hasAerialPerspective)
            {
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, screenAlbedoFramebuffer);
                glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight,
                                  GL_DEPTH_BUFFER_BIT, GL_NEAREST);
                tracedFrame.screenDepth = screenDepthTexture;
                tracedFrame.aerialScattering = aerialScatteringTexture;
                tracedFrame.aerialExtinction = aerialExtinctionTexture;
                tracedFrame.aerialSunDirection = Atmosphere::NormalizedSun(light.sunDirection);
                tracedFrame.aerialDistanceScale = aerialDistanceScale;
            }
            // Its depth is the one DrawDepthOnly would draw — the same meshes,
            // models and vertex stage — so where the target is one GL can
            // copy it into (its samples and size), it is copied rather than
            // drawn twice: the draws were most of what this pass cost a city.
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
            if (targetSamples == kScreenAlbedoSamples && viewport[0] == 0 && viewport[1] == 0 &&
                viewport[2] == targetWidth && viewport[3] == targetHeight)
            {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, screenAlbedoMultisampleFramebuffer);
                glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight,
                                  GL_DEPTH_BUFFER_BIT, GL_NEAREST);
                hasTargetDepth = glGetError() == GL_NO_ERROR;
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
            glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
            glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
            if (wasBlending)
            {
                glEnable(GL_BLEND);
            }
            if (hasScreenDetail)
            {
                tracedFrame.screenAlbedo = screenAlbedoTexture;
                tracedFrame.screenObjects = screenObjectTexture;
            }
        }
        // The depth sprites, text and an overlay are tested against: raster's
        // own, which the composite leaves as it is.
        if (!hasTargetDepth)
        {
            DrawDepthOnly(viewProjection);
        }
        isTraced = pathTracer.Render(tracedFrame);
        if (!isTraced)
        {
            // Raster draws this frame after all, and its pass would fail its
            // own depth test against the same depth.
            glClear(GL_DEPTH_BUFFER_BIT);
        }
    }

    // What the game wrote into its ground layers since the last frame, in a
    // traced frame too, so nothing waits for the next raster one; before the
    // sun's depth pass, which casts the ground under a layer's round edge as
    // the layer has it this frame (E57).
    RenderTiming::BeginPass("ground layers");
    {
        RasterWorkTimer timer(RasterWork().groundLayerMicroseconds);
        UpdateGroundLayers(cameraEye);
    }
    RenderTiming::EndPass();
    // Before the objects are placed: one painted on is drawn alone.
    decals.Update(scene, cameraEye, !isTraced && debug.decals && !debug.IsUntextured());

    if (!isTraced)
    {
        // A physical sky's sun is a disk, and its shadows soften with distance
        // (photoreal.md M2c); every other scene's is a point. A scene that
        // names the shadows' own disk (Sands E30) has its shadows cast from
        // that one, whichever sky it has, and the sun drawn as it was.
        float shadowDiameter = 0.0f;
        if (environment.hasShadowAngularDiameter)
        {
            shadowDiameter = std::isfinite(environment.shadowAngularDiameter)
                                 ? std::clamp(environment.shadowAngularDiameter, 0.0f, 20.0f)
                                 : 0.0f;
        }
        else if (environment.hasPhysicalSky)
        {
            shadowDiameter = atmosphere.Parameters().sunAngularDiameter;
        }
        const QualitySettings& quality = Contexts::Get<WindowService>()->Display().quality;
        shadowMap.SetSunCone((debug.softShadows && quality.softShadows && shadowDiameter > 0.0f)
                                 ? std::tan(glm::radians(0.5f * shadowDiameter))
                                 : 0.0f);
        // set_raster_debug's size first, for measuring; then the quality's.
        int mapSize = SunShadowMap::DefaultMapSize;
        if (debug.shadowMapSize > 0)
        {
            mapSize = debug.shadowMapSize;
        }
        else if (quality.shadowMapSize > 0)
        {
            mapSize = quality.shadowMapSize;
        }
        shadowMap.SetMapSize(mapSize);
        // It also places the objects, the particles and the heightfields the
        // colour pass draws, so it runs whatever set_raster_debug says; with the
        // sun's shadows off, the receivers are then handed no cascades, and
        // every one is lit.
        RenderTiming::BeginPass("sun shadows");
        DrawShadowMap(light.sunDirection, shadowRegions, SunShadowMap::MaximumCascades, seenViewProjection, cameraEye);
        if (!debug.sunShadows)
        {
            shadowMap.PlaceCascades(light.sunDirection, nullptr, 0);
        }
        // Apple's GL hands the GPU nothing until the picture is presented, so
        // the GPU drew none of a frame while the CPU set the rest of it up:
        // handed the cascades now, it draws them while the colour pass is set
        // up (sands-engine.md E21).
        glFlush();
        RenderTiming::EndPass();

        // The first heightfield's far shadow (graphics-quality.md M3), made
        // again when the sun has moved or its half second is up.
        hasTerrainShadow = false;
        if (debug.sunShadows && debug.terrainShadows && !placedHeightfields.empty())
        {
            RenderTiming::Pass terrainShadowPass("terrain shadow");
            const PlacedHeightfield& ground = placedHeightfields.front();
            const HeightfieldSpec& spec = ground.heightfield->Spec();
            TerrainShadow::Field field;
            field.samples = ground.samples;
            field.origin = glm::vec2(spec.originX, spec.originZ);
            field.sampleMetres = spec.sampleMetres;
            field.size = glm::ivec2(spec.samplesX, spec.samplesZ);
            field.lowest = spec.lowest;
            field.range = spec.range;
            hasTerrainShadow = terrainShadow.Update(field, light.sunDirection, shadowDiameter);
        }

        // The shade this frame's dust casts (sands-engine.md E121).
        hasDustShadow = false;
        if (debug.sunShadows && debug.dustShadows)
        {
            GatherDustCasters();
            if (!dustCasters.empty())
            {
                RenderTiming::Pass dustShadowPass("dust shadow");
                hasDustShadow = dustShadow.Update(dustCasters, light.sunDirection, cameraEye);
            }
        }
    }

    // GameHost has bound its target, set the viewport to all of it and cleared
    // it, and the shadow pass has put all three back, so the colour pass only has
    // to choose its own program and hand it the sun.

    // The world in the sky cube (graphics-quality.md M3): a face a frame,
    // once the objects and the ground are placed for this one.
    bool isWorldInCube = false;
    if (hasSkyCube && debug.worldCube && !isTraced)
    {
        RenderTiming::Pass worldCubePass("world cube");
        glm::vec3 sunLight = (1.0f - LightingConstants::DefaultAmbient) * light.sunIntensity * light.sunColor;
        UpdateWorldCube(cameraEye, light.sunDirection, sunLight, light.ambient * style.fillStrength, style.fillStrength,
                        hasTerrainShadow);
        isWorldInCube = worldCubeFacesDrawn >= 6;
    }
    else
    {
        worldCubeFacesDrawn = 0;
    }

    // The lamps, every one of the scene, sorted into the view's clusters
    // (graphics-quality.md M4).
    GatherLamps(environment);
    LastRasterObjects().lamps = static_cast<int>(frameLamps.size());
    LastRasterObjects().areLampsClustered = areLampsClustered && !isTraced;
    if (areLampsClustered && !isTraced)
    {
        {
            RenderTiming::Pass lampShadowPass("lamp shadows");
            RasterWorkTimer timer(RasterWork().lampShadowMicroseconds);
            DrawLampShadows(cameraEye, Contexts::Get<WindowService>()->Display().quality.lampShadows);
        }
        RenderTiming::Pass lampClusterPass("lamp clusters");
        ClusterLamps(viewMatrix, projection, cameraEye, targetWidth, targetHeight);
    }
    else
    {
        for (LampGpu& lamp : frameLamps)
        {
            lamp.extra.y = -1.0f;
        }
    }

    // The feeds of the cameras that have one (CameraSpec::feedWidth), once
    // the objects are placed and the lamps gathered. A traced frame places
    // none, and its feeds stay as they were last drawn.
    if (!isTraced)
    {
        RenderTiming::Pass cameraFeedPass("camera feeds");
        glm::vec3 feedSunLight = (1.0f - LightingConstants::DefaultAmbient) * light.sunIntensity * light.sunColor;
        DrawCameraFeeds(light.sunDirection, feedSunLight, light.ambient * style.fillStrength,
                        light.hasSky ? light.skyColor : glm::vec3(0.0f), light.exposure);
    }

    glUseProgram(shaderProgram);
    UseBend(shaderProgram, !isTraced);
    terrainShadow.Use(shaderProgram, kTerrainShadowUnit, hasTerrainShadow && !isTraced);
    dustShadow.Use(shaderProgram, kDustShadowUnit, hasDustShadow && !isTraced);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_hasSkyCube"), (hasSkyCube && !isTraced) ? 1 : 0);
    // With the world in it the cube always holds ground (UpdateWorldCube).
    glUniform1i(glGetUniformLocation(shaderProgram, "u_skyCubeHasGround"), isWorldInCube ? 1 : 0);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_cubeFill"), debug.cubeFill ? 1 : 0);
    glUniform1f(glGetUniformLocation(shaderProgram, "u_weathering"), isUntextured ? 0.0f : style.weatheringAmount);
    // Untextured, no lacquer lies over anything, no dust on it, no sky shines
    // in it and no brush has painted it.
    glUniform1f(glGetUniformLocation(shaderProgram, "u_coat"), isUntextured ? 0.0f : style.coatAmount);
    glUniform1f(glGetUniformLocation(shaderProgram, "u_coatRoughness"), style.coatRoughness);
    glUniform1i(glGetUniformLocation(shaderProgram, "u_materialView"), debug.materialView);
    glUniform3fv(glGetUniformLocation(shaderProgram, "u_weatherDustColor"), 1, glm::value_ptr(style.weatheringColor));
    glUniform1i(glGetUniformLocation(shaderProgram, "u_skyCube"), kSkyCubeUnit);
    glUniform1f(glGetUniformLocation(shaderProgram, "u_skyCubeScale"), style.fillStrength);
    float cloudCover = (environment.hasClouds && debug.clouds && std::isfinite(environment.cloudCover))
                           ? std::clamp(environment.cloudCover, 0.0f, 1.0f)
                           : 0.0f;
    glUniform1f(glGetUniformLocation(shaderProgram, "u_skyCubeShare"),
                1.0f - glm::smoothstep(0.5f, 0.85f, cloudCover));
    glActiveTexture(GL_TEXTURE0 + kSkyCubeUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, hasSkyCube ? (isWorldInCube ? worldCubeTexture : skyCubeTexture) : 0);
    glActiveTexture(GL_TEXTURE0);
    glUniform3fv(locSunDirection, 1, glm::value_ptr(light.sunDirection));
    glUniform3fv(locSunColor, 1, glm::value_ptr(light.sunColor));
    glUniform1f(locSunIntensity, light.sunIntensity);
    glUniform1f(locExposure, light.exposure);
    // As its glow is (the post pass's lampBloom): in the Game view, with the
    // camera's bloom.
    const bool hasLampGlass = view == GameView::Game && RasterDebug().bloom &&
                              std::isfinite(environment.cameraBloom) && environment.cameraBloom > 0.0f &&
                              std::isfinite(environment.cameraLampBloom);
    glUniform1f(locLampGlass, hasLampGlass ? std::clamp(environment.cameraLampBloom, 0.0f, 1.0f) : 0.0f);
    glUniform1i(locToneMapping, toneMapping);
    glUniform1f(locKeepColor, keepColor);
    UseGroundOutline(targetHeight);
    glm::vec3 drawnAmbient = light.ambient * style.fillStrength;
    glUniform3fv(locAmbient, 1, glm::value_ptr(drawnAmbient));
    glUniform1i(locHasBounce, style.hasBounce ? 1 : 0);
    glUniform3fv(locBounce, 1, glm::value_ptr(style.bounce));
    glUniform3fv(glGetUniformLocation(shaderProgram, "u_bounceSun"), 1, glm::value_ptr(style.bounceSun));
    glUniform1i(locHasShade, style.hasShade ? 1 : 0);
    glUniform3fv(locShadeTint, 1, glm::value_ptr(style.shadeTint));
    glUniform1f(locShadeAmount, style.shadeAmount);
    glUniform1f(locStandingFill, style.standingFill);
    glUniform1i(locHasStandingShade, style.hasStandingShade ? 1 : 0);
    glUniform3fv(locStandingShadeTint, 1, glm::value_ptr(style.standingShadeTint));
    glUniform1f(locStandingShadeAmount, style.standingShadeAmount);
    UseStandingBounce(style.standingBounce, style.standingBounceTurn, style.standingBounceRise, isTraced);
    glUniform1i(locHasSunEdge, style.hasSunEdge ? 1 : 0);
    glUniform3fv(locSunEdgeColor, 1, glm::value_ptr(style.sunEdgeColor));
    glUniform1f(locSunEdgeWidth, style.sunEdgeWidth);
    glUniform1i(locHasCel, style.hasCel ? 1 : 0);
    glUniform1f(locCelEdge, style.celEdge);
    glUniform1f(locCelWidth, style.celWidth);
    glUniform1f(locCelAmount, style.celAmount);
    glUniform1i(locCelBands, style.celBands);
    glUniform1f(locCelShine, style.celShine);
    glUniform1f(locCelNear, style.celNear);
    decals.Use(shaderProgram);
    LastRasterObjects().decals = decals.Count();
    LastRasterObjects().decalImages = decals.ImageCount();
    // The scene's lamps (E71, graphics-quality.md M4), gathered and sorted
    // into the view's clusters before this program was chosen: where the GL
    // has compute, the clusters' buffers; elsewhere the eight nearest the
    // camera by how far past their reach it stands.
    {
        glUniform1i(locLocalLightCount, (clusterProgram != 0) ? static_cast<int>(frameLamps.size()) : 0);
        if (areLampsClustered)
        {
            glUniform3i(glGetUniformLocation(shaderProgram, "u_clusterGrid"), ClusterColumns, ClusterRows,
                        ClusterSlices);
            glUniform2f(glGetUniformLocation(shaderProgram, "u_clusterTile"),
                        static_cast<float>(targetWidth) / static_cast<float>(ClusterColumns),
                        static_cast<float>(targetHeight) / static_cast<float>(ClusterRows));
            glUniform2f(glGetUniformLocation(shaderProgram, "u_clusterDepths"), clusterDepths.x, clusterDepths.y);
            glUniform3fv(glGetUniformLocation(shaderProgram, "u_cameraForward"), 1, glm::value_ptr(clusterForward));
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, lampBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, clusterCountBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, clusterLampBuffer);
            glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, lampShadowBuffer);
            glActiveTexture(GL_TEXTURE0 + kLampShadowUnit);
            glBindTexture(GL_TEXTURE_2D, lampShadowAtlas);
            glActiveTexture(GL_TEXTURE0);
            glUniform1i(glGetUniformLocation(shaderProgram, "u_lampShadowAtlas"), kLampShadowUnit);
            glUniform1f(glGetUniformLocation(shaderProgram, "u_lampShadowTexel"),
                        1.0f / static_cast<float>(LampShadowAtlasSide));
        }
        else
        {
            std::vector<size_t> order(frameLamps.size());
            for (size_t index = 0; index < order.size(); ++index)
            {
                order[index] = index;
            }
            std::sort(order.begin(), order.end(), [&](size_t first, size_t second)
            {
                return glm::length(glm::vec3(frameLamps[first].placeRange) - cameraEye) - frameLamps[first].placeRange.w <
                       glm::length(glm::vec3(frameLamps[second].placeRange) - cameraEye) - frameLamps[second].placeRange.w;
            });
            int count = std::min(static_cast<int>(order.size()), MostLocalLights);
            glm::vec4 places[MostLocalLights];
            glm::vec3 colors[MostLocalLights];
            glm::vec4 cones[MostLocalLights];
            float inners[MostLocalLights];
            for (int which = 0; which < count; ++which)
            {
                const LampGpu& lamp = frameLamps[order[static_cast<size_t>(which)]];
                places[which] = lamp.placeRange;
                colors[which] = glm::vec3(lamp.color);
                cones[which] = lamp.directionCone;
                inners[which] = lamp.extra.x;
            }
            glUniform1i(locLocalLightCount, count);
            if (count > 0)
            {
                glUniform4fv(locLocalLightPlace, count, glm::value_ptr(places[0]));
                glUniform3fv(locLocalLightColor, count, glm::value_ptr(colors[0]));
                glUniform4fv(locLocalLightCone, count, glm::value_ptr(cones[0]));
                glUniform1fv(locLocalLightInner, count, inners);
            }
        }
    }
    glUniform1i(locHasLightRamp, style.hasLightRamp ? 1 : 0);
    glUniform3fv(locLightRampShade, 1, glm::value_ptr(style.lightRampShade));
    glUniform3fv(locLightRampTurn, 1, glm::value_ptr(style.lightRampTurn));
    glUniform3fv(locLightRampLit, 1, glm::value_ptr(style.lightRampLit));
    glUniform1f(locLightRampEdge, style.lightRampEdge);
    glUniform1f(locLightRampSoftness, style.lightRampSoftness);
    glUniform1f(locLightRampAmount, style.lightRampAmount);
    glUniform1f(locLightRampHighlight, style.hasLightRamp ? style.lightRampHighlight : 1.0f);
    glUniform1f(locLightRampGrain, style.hasLightRamp ? style.lightRampGrain : 0.0f);
    glUniform1f(locLightRampGrainPixels, style.lightRampGrainPixels);
    glUniform1i(locHasMeshPaint, (style.hasMeshPaint && !isUntextured) ? 1 : 0);
    glUniform1f(locMeshPaintStrokes, style.meshPaintStrokes);
    glUniform1f(locMeshPaintStrokeMetres, style.meshPaintStrokeMetres);
    glUniform1f(locMeshPaintEdges, style.meshPaintEdges);
    glUniform1f(locMeshPaintFlatten, style.meshPaintFlatten);
    glUniform1f(locMeshPaintReach, style.meshPaintReach);
    glUniform1i(locHasRim, style.hasRim ? 1 : 0);
    glUniform3fv(locRim, 1, glm::value_ptr(style.rim));
    glUniform1f(locRimPower, style.rimPower);
    glUniform1f(locSkyReflection, isUntextured ? 0.0f : style.skyReflection);
    CameraLooks::Upload(objectLook, look);
    glUniform1i(locHasAerialPerspective, hasAerialPerspective ? 1 : 0);
    if (hasAerialPerspective)
    {
        glm::vec3 aerialSunDirection = Atmosphere::NormalizedSun(light.sunDirection);
        glUniform3fv(locAerialSunDirection, 1, glm::value_ptr(aerialSunDirection));
        glUniform1f(locAerialDistanceScale, aerialDistanceScale);
        glUniform1f(locAerialRadianceScale, 1.0f);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ScatteringUnit);
        glBindTexture(GL_TEXTURE_3D, aerialScatteringTexture);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ExtinctionUnit);
        glBindTexture(GL_TEXTURE_3D, aerialExtinctionTexture);
        glActiveTexture(GL_TEXTURE0);
    }
    glUniform3fv(locCameraPosition, 1, glm::value_ptr(cameraEye));
    // The haze and the clouds' shadows (Sands E35).
    UseHazeAndClouds(objectHazeAndClouds, kObjectCloudPatternUnit, CloudVolumeImage::ShadowMap);
    glUniform1i(locFrontFacesOnly, 0);
    // While the scene's ambient occlusion is on, each opaque pixel's alpha is
    // the share of its light the fill gave it, which the occlusion darkens
    // alone and then sets back to 1 (Sands E32); the opaque pass is drawn
    // unblended for it, so that alpha is a share and never a coverage.
    // The contact shadows (graphics-quality.md M3) take the sun's share of a
    // pixel's light, which is what the fill's share leaves, so they have the
    // opaque pass keep that share as the occlusion does.
    const QualitySettings& frameQuality = Contexts::Get<WindowService>()->Display().quality;
    bool drawsContactShadows = !isTraced && lightTarget.IsOn() && debug.sunShadows && debug.contactShadows &&
                               frameQuality.contactShadows && light.sunDirection.y > 0.02f;
    bool drawsOcclusion =
        !isTraced && environment.hasAmbientOcclusion && debug.ambientOcclusion && frameQuality.ambientOcclusion;
    bool writesFillShare = drawsOcclusion || drawsContactShadows;
    GLboolean wasBlendingOpaque = glIsEnabled(GL_BLEND);
    glUniform1i(locAlphaIsFillShare, writesFillShare ? 1 : 0);
    if (writesFillShare)
    {
        glDisable(GL_BLEND);
    }
    glUniform1i(groundLayerLocations.hasLayer, 0);
    // What a polished floor mirrors: of the first ground layer that asks,
    // made ready before the textures below are bound.
    isFloorMirrorDrawn = false;
    FloorMirrorFrame floorMirror;
    if (!isTraced && !isUntextured && lightTarget.IsOn() && debug.floorMirror && frameQuality.groundDetail)
    {
        auto floors = registry.view<GroundLayerComponent, HeightfieldComponent>();
        for (entt::entity entity : floors)
        {
            const GroundLayerComponent& carried = floors.get<GroundLayerComponent>(entity);
            if (carried.layer == nullptr || carried.layer->Spec().floorPolish <= 0.0f ||
                carried.layer->Spec().floorMirror <= 0.0f)
            {
                continue;
            }
            const GroundLayerSpec& spec = carried.layer->Spec();
            floorMirror.look = &spec;
            floorMirror.level = spec.sidesFromMetres;
            floorMirror.layerColor = DecodeSrgb(spec.color);
            floorMirror.shadeColor = DecodeSrgb(spec.shadeColor);
            floorMirror.nightColor = DecodeSrgb(carried.layer->NightColor());
            floorMirror.nightShare = carried.layer->NightShare();
            floorMirror.nightBrightness = carried.layer->NightBrightness();
            break;
        }
    }
    if (floorMirror.look != nullptr && EnsureFloorMirror(targetWidth, targetHeight))
    {
        isFloorMirrorDrawn = true;
        glUseProgram(shaderProgram);
    }
    glUniform1i(glGetUniformLocation(shaderProgram, "u_floorMirror"), kFloorMirrorUnit);
    shadowMap.BindReceiver(shaderProgram, kShadowTextureUnit);

    // One mesh per entity. Iterate a FRESH view every frame; never cache handles.
    // What can be seen through waits for the second pass, so it is kept aside
    // with what it will need.
    std::vector<SeeThroughDraw> seeThrough;
    // The sprites and text on the UI layer, drawn last in the Game view
    // (below); in the Scene view they are seen through as any other is.
    std::vector<SeeThroughDraw> uiDraws;
    // The ground is drawn after everything else opaque (below), with what it
    // needs kept here.
    struct GroundDraw
    {
        const PlacedHeightfield* placed;
        GLuint texture;
        EntityMaterial material;
        glm::vec4 color;
        const GroundLayer* layer;
    };
    std::vector<GroundDraw> groundDraws;
    // What is opaque and drawn alone, kept until all of it is known, so it can
    // be drawn nearest first: a pixel is lit for what is seen there, and not
    // before it for what stands behind.
    struct OpaqueDraw
    {
        // The metres from the eye to its box, 0 from inside it.
        float distance;
        // Laid on with the entity's own image, which may be open in places and
        // is then blended with what is behind it: after all the others, in the
        // scene's order, and its depth never first.
        bool isLast;
        bool hasDepth;
        const Mesh* mesh;
        const GeneratedMeshComponent* generated;
        glm::mat4 model;
        glm::vec4 color;
        GLuint texture;
        EntityMaterial material;
        const GroundLayer* layer;
        // Which surface of the decals' it is (SceneDecals.h).
        int decalSurface;
    };
    std::vector<OpaqueDraw> opaqueDraws;
    // A traced frame has every MeshRenderer in its picture already, the
    // see-through ones as its front layer (path-tracing.md "See-through"); what
    // is left of this pass for it is sprites and text.
    if (!isTraced)
    {
        RenderTiming::BeginPass("opaque");
        // All that is opaque as its triangles' edges (set_raster_debug's
        // wireframe, E79), over the sky drawn already: to see what a surface
        // is drawn in.
        if (debug.wireframe)
        {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        }
        AssetService* assets = Contexts::Get<AssetService>();
        for (entt::entity entity : renderView)
        {
            // As the shadow pass placed it (PlaceObjects): alone, in the mesh
            // its distance picked; with its group, drawn below; not at all;
            // or not placed, a heightfield, drawn in place of its mesh
            // (Heightfield.h), opaque, a node at a time.
            const PlacedObject* placed = PlacedObjectAt(static_cast<unsigned int>(entt::to_entity(entity)));
            if (placed == nullptr || placed->way == PlacedObject::Way::Instanced ||
                placed->way == PlacedObject::Way::Hidden)
            {
                continue;
            }
            const TransformComponent& transform = renderView.get<TransformComponent>(entity);
            const MeshRendererComponent& render = renderView.get<MeshRendererComponent>(entity);
            const Mesh* mesh = placed->mesh;
            const GeneratedMeshComponent* generated = placed->generated;
            const PlacedHeightfield* placedHeightfield = nullptr;
            if (placed->way == PlacedObject::Way::Unplaced)
            {
                const HeightfieldComponent* heightfield = registry.try_get<HeightfieldComponent>(entity);
                placedHeightfield =
                    (heightfield != nullptr) ? PlacedHeightfieldOf(heightfield->heightfield.get()) : nullptr;
                if (placedHeightfield == nullptr)
                {
                    continue;
                }
            }

            // What the camera cannot see is not drawn, nor kept for the
            // see-through pass (sands-engine.md E5): a city seen from one
            // corner is a few hundred of its two thousand meshes.
            glm::mat4 model = EntityModel(transform);
            if (placedHeightfield == nullptr && IsMeshOutsideView(mesh, generated, seenViewProjection * model))
            {
                continue;
            }

            // The texture, if the entity named one and the project has it. Cached by
            // the service, so this is a map lookup per entity per frame.
            GLuint texture = assets->TextureForName(render.textureName);
            EntityMaterial material = MaterialOf(render);
            material.normalMap = assets->TextureForName(render.normalMapName);
            material.metallicRoughnessMap = assets->TextureForName(render.metallicRoughnessMapName);
            glm::vec4 color = HexToColor(render.colorHex);
            color.a = material.opacity;
            if (material.opacity <= 0.0f)
            {
                continue;
            }
            // Glass is drawn with what can be seen through, the whole entity
            // when any part of a mesh file is (a part is drawn in turn, and
            // an opaque one covers as it always does).
            bool hasGlass = material.transmission > 0.0f && !isUntextured;
            if (mesh != nullptr)
            {
                for (const MeshMaterial& own : mesh->materials)
                {
                    hasGlass = hasGlass || IsSeenThrough(own);
                }
            }
            if (placedHeightfield == nullptr && (material.opacity < 1.0f || hasGlass))
            {
                glm::vec3 offset = glm::vec3(transform.x, transform.y, transform.z) - cameraEye;
                seeThrough.push_back({glm::dot(offset, offset), mesh, generated, model, color, texture, material});
                continue;
            }
            // A ground layer is drawn on the opaque mesh it lies on, and
            // nothing else is drawn with it.
            const GroundLayerComponent* groundLayer = registry.try_get<GroundLayerComponent>(entity);
            if (placedHeightfield != nullptr)
            {
                groundDraws.push_back({placedHeightfield, texture, material, color,
                                       (groundLayer != nullptr) ? groundLayer->layer.get() : nullptr});
                continue;
            }
            OpaqueDraw draw;
            draw.distance = DistanceToMesh(mesh, generated, model, cameraEye);
            draw.isLast = texture != 0;
            draw.hasDepth = false;
            draw.mesh = mesh;
            draw.generated = generated;
            draw.model = model;
            draw.color = color;
            draw.texture = texture;
            draw.material = material;
            draw.layer = (groundLayer != nullptr) ? groundLayer->layer.get() : nullptr;
            draw.decalSurface = decals.HasObjectSurfaces() ? decals.SurfaceOf(entity) : SceneDecals::NoSurface;
            opaqueDraws.push_back(draw);
        }

        // Sorted by their places, not moved: a draw is a few hundred bytes.
        std::vector<size_t> opaqueOrder(opaqueDraws.size());
        for (size_t index = 0; index < opaqueOrder.size(); ++index)
        {
            opaqueOrder[index] = index;
        }
        if (debug.nearestFirst)
        {
            std::stable_sort(opaqueOrder.begin(), opaqueOrder.end(), [&](size_t first, size_t second)
            {
                const OpaqueDraw& firstDraw = opaqueDraws[first];
                const OpaqueDraw& secondDraw = opaqueDraws[second];
                if (firstDraw.isLast != secondDraw.isLast)
                {
                    return secondDraw.isLast;
                }
                return !firstDraw.isLast && firstDraw.distance < secondDraw.distance;
            });
        }

        // The depth of the nearest first: sorting puts one mesh before
        // another, but a room or a vehicle is one mesh, and lights its own far
        // wall, then the seat in front of it. Seen from the seat of a bus, on
        // a GTX 1050 at 960x530, what is opaque took 18.8 ms in the scene's
        // order, 17.0 sorted, and 9.5 with its depth laid down first
        // (2026-12-28).
        if (debug.depthFirst > 0 && !debug.wireframe)
        {
            RenderTiming::Pass depthPass("opaque depth");
            glUseProgram(depthOnlyProgram);
            UseBend(depthOnlyProgram, true);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            int laid = 0;
            for (size_t index : opaqueOrder)
            {
                OpaqueDraw& draw = opaqueDraws[index];
                if (draw.isLast)
                {
                    continue;
                }
                if (laid >= debug.depthFirst)
                {
                    break;
                }
                drawDepth(draw.mesh, draw.generated, draw.model);
                draw.hasDepth = true;
                laid++;
            }
            LastRasterObjects().depthFirst = laid;
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glUseProgram(shaderProgram);
        }

        bool passesEqual = false;
        for (size_t index : opaqueOrder)
        {
            const OpaqueDraw& draw = opaqueDraws[index];
            if (draw.hasDepth != passesEqual)
            {
                glDepthFunc(draw.hasDepth ? DepthRange::NearerOrEqual() : DepthRange::Nearer());
                passesEqual = draw.hasDepth;
            }
            bool isOnGroundLayer = draw.layer != nullptr && UseGroundLayer(*draw.layer, untextured);
            if (draw.decalSurface != SceneDecals::NoSurface)
            {
                decals.UseSurface(draw.decalSurface);
            }
            drawMesh(draw.mesh, draw.generated, draw.model, draw.color, draw.texture, draw.material);
            if (draw.decalSurface != SceneDecals::NoSurface)
            {
                decals.UseSurface(SceneDecals::NoSurface);
            }
            if (isOnGroundLayer)
            {
                glUniform1i(groundLayerLocations.hasLayer, 0);
            }
        }
        if (passesEqual)
        {
            glDepthFunc(DepthRange::Nearer());
        }
        RenderTiming::EndPass();

        // Then each group of objects drawn together and each mesh
        // ParticleSystem the camera sees any copy of (scene-objects.md M3,
        // M4), in one call a level (one a section for a mesh in sections), in
        // its MeshRenderer's material times each copy's tint.
        if (!instanceDraws[0].empty())
        {
            RenderTiming::Pass instancedPass("instanced");
            glUniform1i(locInstanced, 1);
            auto bindCopies = [&](size_t firstCopy)
            {
                BindInstanceCopies(firstCopy);
                if (isUntextured)
                {
                    // White on every copy in place of its tint.
                    glDisableVertexAttribArray(MeshAttribute::InstanceTint);
                    glVertexAttrib4f(MeshAttribute::InstanceTint, 1.0f, 1.0f, 1.0f, 1.0f);
                }
            };
            glUniformMatrix4fv(locViewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));
            for (const InstanceDraw& draw : instanceDraws[0])
            {
                const MeshRendererComponent& render = *draw.meshRenderer;
                GLuint texture = assets->TextureForName(render.textureName);
                EntityMaterial material = MaterialOf(render);
                material.normalMap = assets->TextureForName(render.normalMapName);
                material.metallicRoughnessMap = assets->TextureForName(render.metallicRoughnessMapName);
                material.opacity = 1.0f;
                material.transmission = 0.0f;
                glm::vec4 color = draw.color;
                if (draw.mesh.generatedMesh != nullptr)
                {
                    const DynamicMesh& uploaded = *draw.mesh.generatedMesh;
                    if (!uploaded.Bind())
                    {
                        continue;
                    }
                    bindCopies(draw.firstCopy);
                    const GeneratedMesh& made = *draw.mesh.made;
                    if (made.sections.empty())
                    {
                        useMaterial(texture, material);
                        useColor(color);
                        uploaded.DrawBoundRangeInstanced(0, uploaded.IndexCount(), draw.copyCount);
                    }
                    for (const GeneratedMeshSection& section : made.sections)
                    {
                        if (section.materialIndex >= 0 && section.materialIndex < static_cast<int>(made.materials.size()))
                        {
                            const MeshMaterial& own = made.materials[section.materialIndex];
                            useMaterial(assets->TextureForName(own.baseColorTexture), SectionMaterial(material, own, *assets));
                            glm::vec4 partColor = PartColor(color, own);
                            useColor(partColor);
                        }
                        else
                        {
                            useMaterial(texture, material);
                            glm::vec4 sectionColor = SectionColor(color, section.color);
                            useColor(sectionColor);
                        }
                        uploaded.DrawBoundRangeInstanced(static_cast<GLsizei>(section.firstIndex),
                                                         static_cast<GLsizei>(section.indexCount), draw.copyCount);
                    }
                }
                else
                {
                    const Mesh& library = *draw.mesh.mesh;
                    SetBackFacesCulled(library.isClosed && AreCopiesUnmirrored(draw.firstCopy, draw.copyCount));
                    glBindVertexArray(library.vao);
                    bindCopies(draw.firstCopy);
                    if (library.sections.empty())
                    {
                        useMaterial(texture, material);
                        useColor(color);
                        DrawMeshIndicesInstanced(0, library.indexCount, draw.copyCount);
                    }
                    for (const MeshSection& section : library.sections)
                    {
                        if (section.materialIndex < 0 || section.materialIndex >= static_cast<int>(library.materials.size()))
                        {
                            useMaterial(texture, material);
                            useColor(color);
                        }
                        else
                        {
                            const MeshMaterial& own = library.materials[section.materialIndex];
                            useMaterial(assets->TextureForName(own.baseColorTexture), PartMaterial(material, own, *assets));
                            glm::vec4 partColor = PartColor(color, own);
                            useColor(partColor);
                        }
                        DrawMeshIndicesInstanced(static_cast<GLsizei>(section.firstVertex),
                                                 static_cast<GLsizei>(section.vertexCount), draw.copyCount);
                    }
                }
                UnbindInstanceCopies();
                glBindVertexArray(0);
                SetBackFacesCulled(false);
            }
            glUniform1i(locInstanced, 0);
        }
        SetBackFacesCulled(false);

        // The ground last of what is opaque: what stands on it is drawn first,
        // so the depth test passes over the ground it hides before that
        // ground is shaded, and the ground, with its layer, is the dearest
        // surface there is. Drawn first, it was shaded under everything on
        // it: Sands' belts and crates, on a third of a 1080p frame, cost 5 ms
        // of GPU time (sands-engine.md E5c).
        // And before it, what a polished floor of it mirrors of them.
        if (isFloorMirrorDrawn && !groundDraws.empty())
        {
            RenderTiming::Pass mirrorPass("floor mirror");
            floorMirror.view = viewMatrix;
            floorMirror.projection = projection;
            floorMirror.eye = cameraEye;
            floorMirror.sunDirection = light.sunDirection;
            floorMirror.sunLight = (1.0f - LightingConstants::DefaultAmbient) * light.sunIntensity * light.sunColor;
            floorMirror.ambient = light.ambient * style.fillStrength;
            floorMirror.exposure = light.exposure;
            floorMirror.hasTerrainShadow = hasTerrainShadow;
            DrawFloorMirror(targetWidth, targetHeight, floorMirror);
            glActiveTexture(GL_TEXTURE0 + kFloorMirrorUnit);
            glBindTexture(GL_TEXTURE_2D, floorMirrorTexture);
            glActiveTexture(GL_TEXTURE0);
        }
        RenderTiming::BeginPass("ground");
        for (const GroundDraw& ground : groundDraws)
        {
            bool isOnGroundLayer = ground.layer != nullptr && UseGroundLayer(*ground.layer, untextured);
            if (isOnGroundLayer)
            {
                UseGroundLayerReach(ground.placed->finestRangeMetres);
            }
            useMaterial(isUntextured ? 0 : ground.texture, ground.material);
            useColor(ground.color);
            glUniformMatrix4fv(locViewProjection, 1, GL_FALSE, glm::value_ptr(viewProjection));
            heightfieldLocations.Use(ground.placed->heightfield->Spec(), heightfieldEye, ground.placed->detailChunks != 0,
                                     RasterDebug().heightfieldCubic, RasterDebug().heightfieldPixelNormals,
                                     !RasterDebug().heightfieldSmoothNormals, ground.placed->fine);
            decals.UseSurface(SceneDecals::GroundSurface);
            // By its own program once that is in (GroundProgram.h), given
            // what the object program was just given.
            const HeightfieldGlsl::Locations* ownLocations =
                RasterDebug().groundProgram ? groundProgram.Use(ground.placed->heightfield->HasFine()) : nullptr;
            DrawHeightfieldNodes(*ground.placed, ground.placed->nodes, ground.placed->fineNodes,
                                 (ownLocations != nullptr) ? *ownLocations : heightfieldLocations, seenViewProjection);
            RasterObjectCounts& counts = LastRasterObjects();
            counts.groundDraws++;
            if (ownLocations != nullptr)
            {
                counts.groundDrawsByOwnProgram++;
                glUseProgram(shaderProgram);
            }
            counts.groundPrograms = groundProgram.VariantCount();
            decals.UseSurface(SceneDecals::NoSurface);
            heightfieldLocations.Stop();
            if (isOnGroundLayer)
            {
                glUniform1i(groundLayerLocations.hasLayer, 0);
            }
        }
        RenderTiming::EndPass();
        if (isFloorMirrorDrawn)
        {
            // Read by no more of this frame, and written by the next.
            glActiveTexture(GL_TEXTURE0 + kFloorMirrorUnit);
            glBindTexture(GL_TEXTURE_2D, 0);
            glActiveTexture(GL_TEXTURE0);
        }
        if (debug.wireframe)
        {
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        }
        if (debug.partEdges)
        {
            RenderTiming::Pass edgesPass("part edges");
            // Made when first asked for and kept for the process: no game's
            // picture has it.
            static const GLuint edgesProgram =
                GLProgram::LinkProgram(kPartEdgesVertexShader, kPartEdgesFragmentShader, "SceneRenderer/part edges");
            GLint objectProgram = 0;
            glGetIntegerv(GL_CURRENT_PROGRAM, &objectProgram);
            glUseProgram(edgesProgram);
            GLint locEdgesMvp = glGetUniformLocation(edgesProgram, "u_mvp");
            glUniform4fv(glGetUniformLocation(edgesProgram, "u_eyeInClip"), 1,
                         glm::value_ptr(viewProjection * glm::vec4(cameraEye, 1.0f)));
            // Dark on the plain grey; over a model's own colours, which may be
            // as dark, a bright one few are painted in.
            glm::vec3 edgeColor = debug.plainParts ? glm::vec3(0.02f) : glm::vec3(0.1f, 0.85f, 0.9f);
            glUniform3fv(glGetUniformLocation(edgesProgram, "u_color"), 1, glm::value_ptr(edgeColor));
            // Seen through by how small the triangles are on the screen, so a
            // model of many, or one far off, keeps its shape and colours
            // under its edges, and they come out as the camera closes in.
            GLboolean wasBlendingEdges = glIsEnabled(GL_BLEND);
            glEnable(GL_BLEND);
            glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
            glDepthMask(GL_FALSE);
            // The alpha may be the fill's share, the occlusion's to read.
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            SetBackFacesCulled(false);
            for (entt::entity entity : renderView)
            {
                const PlacedObject* placed = PlacedObjectAt(static_cast<unsigned int>(entt::to_entity(entity)));
                if (placed == nullptr || placed->generated != nullptr ||
                    (placed->way != PlacedObject::Way::Alone && placed->way != PlacedObject::Way::Instanced))
                {
                    continue;
                }
                const Mesh& mesh = (placed->mesh != nullptr)
                                       ? *placed->mesh
                                       : meshLibrary.ForName(renderView.get<MeshRendererComponent>(entity).meshName);
                // A cube or a ball of the library's has no parts.
                if (mesh.sections.empty())
                {
                    continue;
                }
                glm::mat4 model = EntityModel(renderView.get<TransformComponent>(entity));
                float strength = 0.7f;
                if (mesh.hasBounds && mesh.indexCount > 0)
                {
                    // A triangle's side in pixels, were the model a ball of
                    // its box's size with its triangles spread evenly over it.
                    glm::vec3 center = glm::vec3(model * glm::vec4((mesh.boundsMin + mesh.boundsMax) * 0.5f, 1.0f));
                    float radius = glm::length(glm::mat3(model) * (mesh.boundsMax - mesh.boundsMin)) * 0.5f;
                    float away = std::max(glm::length(center - cameraEye) - radius, radius * 0.1f);
                    float radiusPixels = radius * projection[1][1] * static_cast<float>(targetHeight) * 0.5f /
                                         std::max(away, 1e-4f);
                    float sidePixels = radiusPixels * 5.0f / std::sqrt(static_cast<float>(mesh.indexCount) / 3.0f);
                    strength = std::clamp(sidePixels / 40.0f, 0.1f, 0.7f);
                }
                glBlendColor(0.0f, 0.0f, 0.0f, strength);
                glm::mat4 mvp = viewProjection * model;
                glUniformMatrix4fv(locEdgesMvp, 1, GL_FALSE, glm::value_ptr(mvp));
                glBindVertexArray(mesh.vao);
                DrawMeshIndices(0, mesh.indexCount);
            }
            glBindVertexArray(0);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_TRUE);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            if (!wasBlendingEdges)
            {
                glDisable(GL_BLEND);
            }
            glUseProgram(static_cast<GLuint>(objectProgram));
        }

        // The contact shadows, before the occlusion sets the alpha back.
        if (drawsContactShadows)
        {
            RenderTiming::Pass contactPass("contact shadows");
            glBindVertexArray(0);
            DrawContactShadows(targetWidth, targetHeight, projection, viewMatrix, light.sunDirection);
        }
        if (writesFillShare && !drawsOcclusion)
        {
            // No occlusion to set the alpha back to 1: done here, as it does
            // (AmbientOcclusion::ResetAlpha), a clear masked to the alpha.
            GLfloat cleared[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            glGetFloatv(GL_COLOR_CLEAR_VALUE, cleared);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(cleared[0], cleared[1], cleared[2], cleared[3]);
        }

        // The scene's ambient occlusion (sands-engine.md E29), once all that
        // is opaque is drawn and before what is seen through: the picture
        // darkened where its depth says things crowd each other.
        if (drawsOcclusion)
        {
            RenderTiming::Pass occlusionPass("ambient occlusion");
            AmbientOcclusion::Settings occlusion;
            occlusion.radiusMetres = environment.ambientOcclusionRadius;
            occlusion.strength = environment.ambientOcclusionStrength;
            occlusion.distanceMetres = environment.ambientOcclusionDistance;
            occlusion.isShownAlone = debug.ambientOcclusionOnly;
            occlusion.isLight = lightTarget.IsOn();
            occlusion.sunShare = debug.ambientOcclusionSun;
            occlusion.slices = debug.ambientOcclusionSlices;
            occlusion.steps = debug.ambientOcclusionSteps;
            occlusion.power = debug.ambientOcclusionPower;
            occlusion.cut = debug.ambientOcclusionCut;
            occlusion.stepsAtTexels = debug.ambientOcclusionAtTexels;
            occlusion.isBlurred = debug.ambientOcclusionBlur;
            occlusion.pattern = debug.ambientOcclusionPattern;
            occlusion.leastPixels = debug.ambientOcclusionLeastPixels;
            occlusion.isPerSample = debug.ambientOcclusionPerSample;
            occlusion.biasScale = debug.ambientOcclusionBias;
            occlusion.between = debug.ambientOcclusionBetween;
            occlusion.hasFirstLook = debug.ambientOcclusionFirstLook;
            occlusion.isFullSize = !debug.ambientOcclusionHalfSize;
            occlusion.mostRadiusShare = debug.ambientOcclusionReach;
            glBindVertexArray(0);
            ambientOcclusion.Apply(targetWidth, targetHeight, projection, occlusion);
        }
        if (writesFillShare)
        {
            glUseProgram(shaderProgram);
            glUniform1i(locAlphaIsFillShare, 0);
            if (wasBlendingOpaque)
            {
                glEnable(GL_BLEND);
            }
            // The alpha held the fill's share and is 1 again, in every
            // sample. As the light's alpha it is what a sample is covered
            // by, so where nothing was drawn it goes back to nothing, unless
            // a sky filled the picture.
            if (lightTarget.IsOn() && !(view == GameView::Game && environment.hasPhysicalSky))
            {
                MarkUncovered();
            }
        }
    }

    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    // The heat's mirage (sands-engine.md E43), raster, in the Game view: once
    // all that is opaque is drawn, the sky with it, and before what is seen
    // through, so a puff, a sprite or a pane in front of it is drawn over it.
    if (!isTraced && view == GameView::Game && environment.hasMirage && debug.mirage &&
        std::isfinite(environment.mirageAmount) && environment.mirageAmount > 0.0f &&
        std::isfinite(environment.mirageDegrees) && std::isfinite(environment.mirageStart) &&
        std::isfinite(environment.miragePatchMetres) && std::isfinite(environment.miragePhase))
    {
        RenderTiming::Pass miragePass("mirage");
        MirageFrame mirage;
        mirage.view = viewMatrix;
        mirage.projection = projection;
        mirage.amount = std::min(environment.mirageAmount, 1.0f);
        mirage.grazeRadians = glm::radians(std::clamp(environment.mirageDegrees, 0.05f, 5.0f));
        mirage.start = std::max(environment.mirageStart, 0.0f);
        mirage.patchMetres = (environment.miragePatchMetres > 0.0f) ? std::max(environment.miragePatchMetres, 1.0f)
                                                                     : 0.0f;
        mirage.phase = static_cast<float>(std::fmod(static_cast<double>(environment.miragePhase), 3600.0));
        mirage.isShownAlone = debug.mirageAlone;
        DrawMirage(targetWidth, targetHeight, mirage);
    }
    // The sea (sands-engine.md E90 b): after the mirage, over what it
    // mirrored where the sea lies, and before what is seen through.
    SeaFrame sea;
    if (!isTraced && view == GameView::Game && ReadSea(environment, sea))
    {
        RenderTiming::Pass seaPass("sea");
        sea.view = viewMatrix;
        sea.projection = projection;
        sea.sunDirection = light.sunDirection;
        sea.exposure = light.exposure;
        sea.levelLight = LightingConstants::SunStrength * light.sunIntensity * light.sunColor *
                             std::max(light.sunDirection.y, 0.0f) +
                         light.ambient * style.fillStrength;
        // The haze as the frame has it: none while the air is on (E89).
        if (frameHazeAndClouds.hasHaze)
        {
            sea.hazeAmount = std::clamp(environment.hazeAmount, 0.0f, 1.0f);
            sea.hazeStart = std::max(environment.hazeStart, 0.0f);
            sea.hazeDistance = std::max(environment.hazeDistance, 1.0f);
        }
        DrawSea(targetWidth, targetHeight, sea);
    }
    // The dark edges of what is drawn with one (OutlineComponent's
    // isInWorld): over all that is opaque, before what is seen through and
    // the dust, which go over them as they do over the thing.
    if (!isTraced && view == GameView::Game)
    {
        const std::vector<OutlineDraw> outlines = OutlinesOfFrame(true);
        if (!outlines.empty())
        {
            RenderTiming::Pass edgesPass("object edges");
            const glm::vec3 skyLight = light.exposure * light.ambient * style.fillStrength;
            DrawOutlines(targetWidth, targetHeight, viewProjection, projection, outlines, &skyLight);
        }
    }

    RenderTiming::BeginPass("see-through");
    // Every sprite joins what is seen through, opaque or not (ui-objects.md
    // D4): it is blended at its edges whatever its opacity, and it layers over
    // other sprites by distance rather than by the order it was drawn in. One
    // on the UI layer waits instead for the end of the Game view (below).
    auto sprites = registry.view<TransformComponent, SpriteRendererComponent>();
    for (entt::entity entity : sprites)
    {
        const TransformComponent& transform = sprites.get<TransformComponent>(entity);
        const SpriteRendererComponent& sprite = sprites.get<SpriteRendererComponent>(entity);
        float opacity = std::isfinite(sprite.opacity) ? std::clamp(sprite.opacity, 0.0f, 1.0f) : 1.0f;
        if (opacity <= 0.0f)
        {
            continue;
        }

        // An image the project does not have is the flat square, said once by
        // AssetService, as a missing mesh is the cube; one still being
        // decoded is nothing until it is in, as a puff's picture is.
        SpriteShape shape = SpriteShapeOf(sprite.spriteName);
        GLuint texture = 0;
        if (shape == SpriteShape::Image)
        {
            AssetService* assets = Contexts::Get<AssetService>();
            texture = assets->TextureForName(sprite.spriteName);
            if (texture == 0)
            {
                if (assets->IsTextureLoading(sprite.spriteName))
                {
                    continue;
                }
                shape = SpriteShape::Square;
            }
        }

        SeeThroughDraw draw;
        glm::vec3 offset = glm::vec3(transform.x, transform.y, transform.z) - cameraEye;
        draw.distanceSquared = glm::dot(offset, offset);
        draw.mesh = &meshLibrary.Quad();
        draw.generated = nullptr;
        draw.model = EntityModel(transform);
        draw.color = HexToColor(sprite.colorHex);
        draw.color.a = opacity;
        draw.texture = texture;
        draw.isSprite = true;
        draw.spriteShape = shape;
        draw.spriteHalfSize = glm::abs(glm::vec2(transform.scaleX, transform.scaleY));
        // A corner names its own radius, or is its shape's: a rounded box's
        // half of the shorter half side, as before there was a choice.
        bool namesCorner = std::isfinite(sprite.cornerRadius) && sprite.cornerRadius >= 0.0f;
        float shapeCorner = (shape == SpriteShape::Rounded) ? 0.5f : 0.0f;
        draw.cornerRadius = namesCorner ? ShareOf(sprite.cornerRadius) : shapeCorner;
        draw.arc = ArcUniform(sprite);
        draw.outlineWidth = ShareOf(sprite.outlineWidth);
        draw.outlineColor = glm::vec3(HexToColor(sprite.outlineColorHex));
        draw.fill = sprite.fill;
        draw.softness = ShareOf(sprite.softness);
        draw.order = sprite.order;
        bool isUi = sprite.layer == RenderLayer::Ui && view == GameView::Game;
        // A backdrop is blurred on the UI layer of the Game view alone.
        draw.backdropBlur = (isUi && std::isfinite(sprite.backdropBlur)) ? std::max(sprite.backdropBlur, 0.0f) : 0.0f;
        (isUi ? uiDraws : seeThrough).push_back(draw);
    }

    // Every text after every sprite, so an object's label, at the same
    // distance as its sprite, is drawn over it by the stable sort below. It
    // is placed by the Transform's position and turn, and sized by its own
    // size rather than the Transform's scale (ui-objects.md D3).
    auto texts = registry.view<TransformComponent, TextRendererComponent>();
    for (entt::entity entity : texts)
    {
        const TransformComponent& transform = texts.get<TransformComponent>(entity);
        const TextRendererComponent& text = texts.get<TextRendererComponent>(entity);
        float opacity = std::isfinite(text.opacity) ? std::clamp(text.opacity, 0.0f, 1.0f) : 1.0f;
        if (text.text.empty() || !(text.size > 0.0f) || opacity <= 0.0f)
        {
            continue;
        }

        glm::vec3 position(transform.x, transform.y, transform.z);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), position);
        model = model * glm::mat4_cast(RotationMath::ToQuat(transform.rotation));
        model = glm::scale(model, glm::vec3(text.size));

        SeeThroughDraw draw;
        glm::vec3 offset = position - cameraEye;
        draw.distanceSquared = glm::dot(offset, offset);
        draw.mesh = nullptr;
        draw.generated = nullptr;
        draw.model = model;
        draw.color = HexToColor(text.colorHex);
        draw.color.a = opacity;
        draw.texture = 0;
        draw.isSprite = true;
        draw.spriteShape = SpriteShape::Glyph;
        draw.order = text.order;
        draw.text = &text;
        draw.textSoftness = std::isfinite(text.softness)
                                ? std::clamp(text.softness, 0.0f, GhostText::GlyphAtlas::MostSoftness())
                                : 0.0f;
        bool isUi = text.layer == RenderLayer::Ui && view == GameView::Game;
        (isUi ? uiDraws : seeThrough).push_back(draw);
    }

    // A sprite's quad or a text's line, by the sprite program, which is in
    // use: the world's among what is seen through, the UI's at the end.
    auto drawSprite = [&](const SeeThroughDraw& draw)
    {
        DrawSpritePart(draw, viewProjection);
    };

    // What can be seen through, last of all and farthest first, each blended
    // over whatever is already behind it: depth-tested, so the opaque world
    // still hides it, but not depth-written, so one see-through entity never
    // hides another it is in front of. Sorting by centre is the one order an
    // entity can be given without splitting it, and is right for entities that
    // do not interpenetrate.
    std::stable_sort(seeThrough.begin(), seeThrough.end(),
                     [](const SeeThroughDraw& first, const SeeThroughDraw& second)
                     {
                         return first.distanceSquared > second.distanceSquared;
                     });
    // How many pixels a draw spreads what is behind it over: none for one that
    // is clear or so far off that it could not be told.
    auto frostPixelsOf = [&](const SeeThroughDraw& draw)
    {
        if (draw.isSprite || isTraced)
        {
            return 0.0f;
        }
        float roughness = draw.material.isFrosted ? draw.material.roughness : 0.0f;
        if (draw.generated == nullptr && draw.mesh != nullptr && !draw.mesh->materials.empty())
        {
            roughness = 0.0f;
            for (const MeshMaterial& own : draw.mesh->materials)
            {
                if (IsFrosted(own.transmission, own.roughness))
                {
                    roughness = std::max(roughness, std::min(own.roughness, 1.0f));
                }
            }
        }
        const float pixels = kFrostedMetres * roughness * roughness * pixelsPerMetre /
                             std::sqrt(std::max(draw.distanceSquared, 0.01f));
        return (pixels >= kLeastFrostPixels) ? pixels : 0.0f;
    };
    // Where a draw stands on the screen, and as far round it as it reads what
    // is behind: the whole of it for one with no bounds or partly behind the
    // eye.
    auto regionOf = [&](const SeeThroughDraw& draw, float around)
    {
        BehindGlass::Region region;
        region.toX = targetWidth;
        region.toY = targetHeight;
        if (draw.generated != nullptr || draw.mesh == nullptr || !draw.mesh->hasBounds)
        {
            return region;
        }
        glm::vec2 least(std::numeric_limits<float>::max());
        glm::vec2 most(std::numeric_limits<float>::lowest());
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::vec3 place((corner & 1) != 0 ? draw.mesh->boundsMax.x : draw.mesh->boundsMin.x,
                                  (corner & 2) != 0 ? draw.mesh->boundsMax.y : draw.mesh->boundsMin.y,
                                  (corner & 4) != 0 ? draw.mesh->boundsMax.z : draw.mesh->boundsMin.z);
            const glm::vec4 world = draw.model * glm::vec4(place, 1.0f);
            const glm::vec4 clip = viewProjection * world - frameBendUp * frameBend.DropAt(glm::vec3(world));
            if (clip.w < 0.01f)
            {
                return region;
            }
            const glm::vec2 pixel = (glm::vec2(clip) / clip.w * 0.5f + 0.5f) *
                                    glm::vec2(static_cast<float>(targetWidth), static_cast<float>(targetHeight));
            least = glm::min(least, pixel);
            most = glm::max(most, pixel);
        }
        const auto held = [](float pixel, int size)
        {
            return static_cast<int>(std::clamp(pixel, 0.0f, static_cast<float>(size)));
        };
        region.fromX = held(least.x - around, targetWidth);
        region.fromY = held(least.y - around, targetHeight);
        region.toX = held(most.x + around + 1.0f, targetWidth);
        region.toY = held(most.y + around + 1.0f, targetHeight);
        return region;
    };
    auto drawSeeThrough = [&](size_t firstDraw, size_t endDraw)
    {
        if (firstDraw >= endDraw)
        {
            return;
        }
        glUseProgram(shaderProgram);
        glUniform1i(locFrontFacesOnly, 1);
        // The clouds' pattern again: the occlusion's pass uses its unit.
        UseHazeAndClouds(objectHazeAndClouds, kObjectCloudPatternUnit, CloudVolumeImage::ShadowMap);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        // What is lit is blended into the light and takes its share off the
        // display layer behind it; a sprite or a text is a colour of the
        // screen and is laid on that layer (LightTarget).
        lightTarget.UseLightAndLayer();
        glDepthMask(GL_FALSE);
        GLuint usedProgram = shaderProgram;
        for (size_t index = firstDraw; index < endDraw; ++index)
        {
            const SeeThroughDraw& draw = seeThrough[index];
            GLuint wantedProgram = draw.isSprite ? spriteProgram : shaderProgram;
            if (wantedProgram != usedProgram)
            {
                glUseProgram(wantedProgram);
                usedProgram = wantedProgram;
                if (draw.isSprite)
                {
                    lightTarget.UseLayerAlone();
                }
                else
                {
                    lightTarget.UseLightAndLayer();
                }
            }
            // A frosted one lays down all it covers, so it writes its depth
            // as an opaque one does: its own near side hides its far one.
            // What is behind it is the frame as it finds it.
            const float frostPixels = frostPixelsOf(draw);
            const bool hasMips = frostPixels > kFrostMipPixels;
            spreadsBehind = frostPixels > 0.0f && lightTarget.IsOn() &&
                            behindGlass.Take(lightTarget.Framebuffer(), targetWidth, targetHeight,
                                             regionOf(draw, 3.0f * frostPixels + 8.0f), hasMips);
            if (spreadsBehind)
            {
                glActiveTexture(GL_TEXTURE0 + kBehindUnit);
                glBindTexture(GL_TEXTURE_2D, behindGlass.Texture());
                glActiveTexture(GL_TEXTURE0);
                glUniform2f(locBehindTexel, 1.0f / static_cast<float>(targetWidth),
                            1.0f / static_cast<float>(targetHeight));
            }
            const GLboolean writesDepth = spreadsBehind ? GL_TRUE : GL_FALSE;
            if (!draw.isSprite)
            {
                // A mesh file's opaque parts hide one another and what is
                // behind them as they do in the opaque pass, depth-written
                // (a squeegee's grip and the pads on it, its clear wand and
                // chamber its only see-through parts); then its see-through
                // ones over them.
                if (draw.generated == nullptr && draw.mesh != nullptr && !draw.mesh->sections.empty())
                {
                    glDepthMask(GL_TRUE);
                    partsDrawn = PartsDrawn::Opaque;
                    drawMesh(draw.mesh, draw.generated, draw.model, draw.color, draw.texture, draw.material);
                    glDepthMask(writesDepth);
                    partsDrawn = PartsDrawn::SeenThrough;
                    drawMesh(draw.mesh, draw.generated, draw.model, draw.color, draw.texture, draw.material);
                    partsDrawn = PartsDrawn::All;
                    glDepthMask(GL_FALSE);
                    continue;
                }
                glDepthMask(writesDepth);
                drawMesh(draw.mesh, draw.generated, draw.model, draw.color, draw.texture, draw.material);
                glDepthMask(GL_FALSE);
                continue;
            }
            alphaAlone.PutBack();
            drawSprite(draw);
        }
        alphaAlone.PutBack();
        lightTarget.UseLightAlone();
        glUseProgram(shaderProgram);
        glDepthMask(GL_TRUE);
        glUniform1i(locFrontFacesOnly, 0);
        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    };
    // What is held before the eye (a can or a tool's clear chamber in a
    // player's hands) waits for the puffs: they are farther than it and, since
    // it writes no depth, would be laid over it.
    constexpr float kHeldMetres = 1.5f;
    size_t heldFrom = seeThrough.size();
    while (!isTraced && heldFrom > 0 && seeThrough[heldFrom - 1].distanceSquared < kHeldMetres * kHeldMetres)
    {
        --heldFrom;
    }
    drawSeeThrough(0, heldFrom);
    RenderTiming::EndPass();

    // Soft particles (sands-engine.md E37), over all of it, in this frame's
    // light; raster only, as the batches are.
    if (!isTraced)
    {
        RenderTiming::Pass puffsPass("puffs");
        PuffLight puffLight;
        puffLight.viewProjection = viewProjection;
        puffLight.view = viewMatrix;
        puffLight.projection = projection;
        puffLight.cameraEye = cameraEye;
        puffLight.sunDirection = light.sunDirection;
        puffLight.sunLight = LightingConstants::SunStrength * light.sunIntensity * light.sunColor;
        puffLight.fillLight = light.ambient * style.fillStrength;
        puffLight.groundLight = style.hasBounce ? style.bounce : puffLight.fillLight;
        puffLight.groundSunLight = style.hasBounce ? style.bounceSun : glm::vec3(0.0f);
        if (style.hasShade)
        {
            puffLight.fillShade = glm::mix(glm::vec3(1.0f), style.shadeTint, style.shadeAmount);
        }
        for (const GroundDraw& draw : groundDraws)
        {
            if (draw.layer != nullptr)
            {
                UseLayerLight(*draw.layer, untextured, puffLight);
                break;
            }
        }
        puffLight.exposure = light.exposure;
        puffLight.toneMapping = toneMapping;
        puffLight.keepColor = keepColor;
        puffLight.look = look;
        puffLight.hasAerialPerspective = hasAerialPerspective;
        puffLight.aerialSunDirection = Atmosphere::NormalizedSun(light.sunDirection);
        puffLight.aerialDistanceScale = aerialDistanceScale;
        // The veils first: what hangs over a crest is farther than the dust a
        // player raises, as a rule.
        DrawVeils(targetWidth, targetHeight, puffLight);
        DrawPuffs(targetWidth, targetHeight, puffLight);
    }
    if (heldFrom < seeThrough.size())
    {
        RenderTiming::Pass heldPass("held see-through");
        drawSeeThrough(heldFrom, seeThrough.size());
    }

    // The light of the air (graphics-quality.md M4): the lamps' glow and the
    // sun's shafts in the haze, by how much of the light a metre of it
    // scatters (its amount over its distance), where the lamps are clustered.
    if (!isTraced && lightTarget.IsOn() && areLampsClustered && frameHazeAndClouds.hasHaze)
    {
        AirLight air;
        air.scattering = frameHazeAndClouds.hazeAmount / std::max(frameHazeAndClouds.hazeDistance, 1.0f);
        air.exposure = light.exposure;
        air.hasLampGlow = debug.lampGlow && !frameLamps.empty();
        // Not where the scene has shafts of its own (below).
        air.hasSunShafts =
            debug.sunShafts && debug.sunShadows && light.sunDirection.y > 0.0f && !environment.hasSunShafts;
        air.towardSun = glm::normalize(light.sunDirection);
        air.sunLight = (1.0f - LightingConstants::DefaultAmbient) * light.sunIntensity * light.sunColor;
        air.shadowUnit = kShadowTextureUnit;
        air.hazeSine = frameHazeAndClouds.hazeSine;
        if (air.scattering > 0.0f && (air.hasLampGlow || air.hasSunShafts))
        {
            RenderTiming::Pass airPass("air light");
            DrawAirLight(targetWidth, targetHeight, projection, viewMatrix, cameraEye, air);
        }
    }
    // The sun's shafts (Sands), in the Game view: the air warmed on the sun's
    // side, with the shade of what stands in it.
    glm::vec3 encodedShafts(1.0f);
    if (!isTraced && view == GameView::Game && lightTarget.IsOn() && environment.hasSunShafts && debug.sunShafts &&
        debug.sunShadows && frameQuality.softShadows && light.sunDirection.y > 0.0f &&
        std::isfinite(environment.sunShaftsAmount) && environment.sunShaftsAmount > 0.0f &&
        std::isfinite(environment.sunShaftsStart) && std::isfinite(environment.sunShaftsDistance) &&
        ParseHexColor(environment.sunShaftsColorHex, encodedShafts))
    {
        SunShafts shafts;
        shafts.amount = std::min(environment.sunShaftsAmount, 8.0f);
        // What a face of the tint's colour turned to the sun gives back.
        shafts.light = DecodeSrgb(encodedShafts) * LightingConstants::SunStrength * light.sunIntensity *
                       light.sunColor * light.exposure;
        shafts.start = std::clamp(environment.sunShaftsStart, 0.0f, 1000.0f);
        // No shorter than the metres it comes in over, or it would count for
        // less than nothing.
        shafts.distance = std::clamp(environment.sunShaftsDistance, 15.0f, 1000.0f);
        shafts.towardSun = glm::normalize(light.sunDirection);
        shafts.shadowUnit = kShadowTextureUnit;
        RenderTiming::Pass shaftsPass("sun shafts");
        DrawSunShafts(targetWidth, targetHeight, projection, viewMatrix, cameraEye, shafts);
    }

    // A pass over the finished Game view (sands-engine.md E38): the camera's
    // bloom, which a traced frame's composite draws from its own HDR picture,
    // and the heat's shimmer; raster only, and neither unless the scene asks.
    if (!isTraced)
    {
        PostFrame post;
        post.viewProjection = viewProjection;
        post.projection = projection;
        post.toneMapping = toneMapping;
        post.keepColor = keepColor;
        post.look = look;
        post.isShownAsIs = debug.materialView != RasterDebugSettings::MaterialViewOff;
        post.bloom = (debug.bloom && std::isfinite(environment.cameraBloom))
                         ? std::clamp(environment.cameraBloom, 0.0f, 1.0f)
                         : 0.0f;
        post.lampBloom = (post.bloom > 0.0f && std::isfinite(environment.cameraLampBloom))
                             ? std::clamp(environment.cameraLampBloom, 0.0f, 1.0f)
                             : 0.0f;
        post.hasShimmer = environment.hasHeatShimmer && debug.heatShimmer &&
                          std::isfinite(environment.heatShimmerAmount) && environment.heatShimmerAmount > 0.0f &&
                          std::isfinite(environment.heatShimmerStart) && std::isfinite(environment.heatShimmerDegrees) &&
                          std::isfinite(environment.heatShimmerPhase);
        if (post.hasShimmer)
        {
            post.shimmerAmount = std::min(environment.heatShimmerAmount, 0.02f);
            post.shimmerStart = std::max(environment.heatShimmerStart, 0.0f);
            post.shimmerSine = std::sin(glm::radians(std::clamp(environment.heatShimmerDegrees, 0.1f, 45.0f)));
            post.shimmerPhase = static_cast<float>(std::fmod(static_cast<double>(environment.heatShimmerPhase), 3600.0));
        }
        if (debug.grain && std::isfinite(environment.cameraGrain) && environment.cameraGrain > 0.0f)
        {
            post.grain = std::min(environment.cameraGrain, 0.2f);
            float grainSize = std::isfinite(environment.cameraGrainSize)
                                  ? std::clamp(environment.cameraGrainSize, 0.5f, 8.0f)
                                  : 1.0f;
            post.grainPixels = std::max(grainSize * static_cast<float>(targetHeight) / 1080.0f, 1.0f);
            // New with every frame of a run. A stopped world's stands still:
            // the editor draws one again only now and then (StillPicture),
            // and a grain that jumped with it would flicker.
            postGrainFrames += g_isPlaying.load() ? 1u : 0u;
            post.grainFrame = postGrainFrames;
        }
        if (debug.ink && std::isfinite(environment.cameraInk) && environment.cameraInk > 0.0f)
        {
            post.ink = std::min(environment.cameraInk, 1.0f);
            float inkPixels = std::isfinite(environment.cameraInkPixels)
                                  ? std::clamp(environment.cameraInkPixels, 0.5f, 4.0f)
                                  : 1.5f;
            post.inkPixels = std::max(inkPixels * static_cast<float>(targetHeight) / 1080.0f, 1.0f);
            post.inkReach = std::isfinite(environment.cameraInkReach)
                                ? std::clamp(environment.cameraInkReach, 1.0f, 5000.0f)
                                : 200.0f;
            post.inkCrease = std::isfinite(environment.cameraInkCrease)
                                 ? std::clamp(environment.cameraInkCrease, 0.0f, 1.0f)
                                 : 0.6f;
            // No crease on what a cel material leaves unstepped (E70).
            post.inkNear = (environment.hasCel && std::isfinite(environment.celNearMetres))
                               ? std::clamp(environment.celNearMetres, 0.0f, 20.0f)
                               : 0.0f;
            // No crease on the ground itself (E80): the first heightfield
            // the frame placed, by its samples.
            if (!placedHeightfields.empty())
            {
                const PlacedHeightfield& ground = placedHeightfields.front();
                const HeightfieldSpec& spec = ground.heightfield->Spec();
                post.groundSamples = ground.samples;
                post.groundOrigin = glm::vec2(spec.originX, spec.originZ);
                post.groundSampleMetres = spec.sampleMetres;
                post.groundSize = glm::vec2(static_cast<float>(spec.samplesX), static_cast<float>(spec.samplesZ));
                post.groundLowest = spec.lowest;
                post.groundRange = spec.range;
            }
        }
        // The game's waves of colour are the world's, in either view.
        post.colorWaves = &scene.ColorWaves();
        // The camera's bloom, the shimmer, the grain and the ink are the
        // Game view's; the curve itself is every view's.
        if (view != GameView::Game)
        {
            post.bloom = 0.0f;
            post.lampBloom = 0.0f;
            post.hasShimmer = false;
            post.grain = 0.0f;
            post.ink = 0.0f;
        }
        if (lightTarget.IsOn())
        {
            RenderTiming::Pass postPass("post");
            DrawPost(targetWidth, targetHeight, post);
        }
    }

    // The lines round what the game points out (OutlineComponent), over the
    // finished picture. Their programs are linked with the frame's first, so
    // the first thing pointed out holds up no frame.
    if (!isTraced && view == GameView::Game && EnsureOutlinePrograms())
    {
        const std::vector<OutlineDraw> outlines = OutlinesOfFrame(false);
        if (!outlines.empty())
        {
            RenderTiming::Pass outlinePass("object outlines");
            DrawOutlines(targetWidth, targetHeight, viewProjection, projection, outlines, nullptr);
        }
    }

    // The weather on the screen itself (ScreenWeather), over all of that and
    // under the UI. Its program is linked with the frame's first too.
    if (!isTraced && view == GameView::Game && lightTarget.IsOn() && EnsureScreenWeatherProgram() &&
        debug.screenWeather && HasScreenWeather(scene.CurrentScreenWeather()))
    {
        RenderTiming::Pass screenWeatherPass("screen weather");
        DrawScreenWeather(targetWidth, targetHeight, scene.CurrentScreenWeather());
    }

    // The UI layer (game-ui.md D3), last of the Game view, raster or traced:
    // after the puffs, the bloom and the shimmer, so none of them touches it,
    // with no depth test, so nothing in the world hides it, each part in its
    // order, higher over lower. Parts of one order are drawn as the world's
    // are, farthest first and an object's text over its sprite. Where the
    // host shows the picture larger than it is drawn, the layer is kept for
    // DrawDeferredUiLayer instead, which draws it at the window's own pixels
    // (graphics-quality.md M2), with the picture as it is now kept for the
    // parts that blur what is behind them.
    if (!uiDraws.empty() && isUiLayerDeferred)
    {
        bool hasBackdrop = false;
        for (const SeeThroughDraw& draw : uiDraws)
        {
            hasBackdrop = hasBackdrop || (draw.backdropBlur > 0.0f && draw.text == nullptr);
        }
        if (hasBackdrop)
        {
            if (deferredBackdropTexture == 0 || deferredBackdropWidth != targetWidth ||
                deferredBackdropHeight != targetHeight)
            {
                if (deferredBackdropTexture != 0)
                {
                    glDeleteTextures(1, &deferredBackdropTexture);
                    glDeleteFramebuffers(1, &deferredBackdropFramebuffer);
                }
                GLint drawFramebuffer = 0;
                glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
                glGenTextures(1, &deferredBackdropTexture);
                glBindTexture(GL_TEXTURE_2D, deferredBackdropTexture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, targetWidth, targetHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                             nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glBindTexture(GL_TEXTURE_2D, 0);
                glGenFramebuffers(1, &deferredBackdropFramebuffer);
                glBindFramebuffer(GL_FRAMEBUFFER, deferredBackdropFramebuffer);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, deferredBackdropTexture, 0);
                glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
                deferredBackdropWidth = targetWidth;
                deferredBackdropHeight = targetHeight;
            }
            GLint drawFramebuffer = 0;
            GLint readFramebuffer = 0;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, deferredBackdropFramebuffer);
            glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                              GL_NEAREST);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        }
        deferredUiDraws = uiDraws;
        deferredUiView = viewMatrix;
        deferredUiProjection = projection;
    }
    else if (!uiDraws.empty())
    {
        RenderTiming::Pass uiLayerPass("ui layer");
        deferredUiDraws = uiDraws;
        DrawUiParts(viewProjection, viewMatrix, projection, 0, targetWidth, targetHeight, glm::vec2(0.0f),
                    glm::vec2(static_cast<float>(targetWidth), static_cast<float>(targetHeight)));
        deferredUiDraws.clear();
        glUseProgram(shaderProgram);
    }

    // A 2D pass over the window (the editor's GUI, the runtime's painter)
    // draws with texture unit 0 active and binds its own texture there; the
    // shadow map is on its own unit, and goes, as a ground layer's do.
    shadowMap.ReleaseReceiver(kShadowTextureUnit);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerChunkUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerTexelUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerCoverageUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerMarkUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::FineSamplesUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::SamplesUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    // What no entity holds any longer the game has stopped using.
    ReleaseUnheldGeneratedMeshes();
    ReleaseUnheldHeightfields();
    if (hasAerialPerspective)
    {
        for (int unit : {AerialPerspectiveGlsl::ScatteringUnit, AerialPerspectiveGlsl::ExtinctionUnit})
        {
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_3D, 0);
        }
        glActiveTexture(GL_TEXTURE0);
    }

    // Nothing to put back: this drew into GameHost's target, and GameHost
    // hands the window's 2D pass its state once the target is in the window.
}

void SceneRenderer::UseBend(GLuint program, bool isBent) const
{
    if (program == 0)
    {
        return;
    }
    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glUseProgram(program);
    glUniform4f(glGetUniformLocation(program, "u_bend"), frameBend.eye.x, frameBend.eye.y,
                isBent ? frameBend.slope : 0.0f, frameBend.metres);
    // A program that places nothing has none of it (-1, which GL lets be).
    glUniform4fv(glGetUniformLocation(program, "u_bendUp"), 1, glm::value_ptr(frameBendUp));
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::DrawSpritePart(const SeeThroughDraw& draw, const glm::mat4& viewProjection)
{
    // A text is laid out and baked now, just before it is drawn: a bake can
    // grow its font's atlas, which moves every cell, so nothing laid out
    // earlier may be drawn after it.
    GLuint atlasTexture = 0;
    if (draw.text != nullptr && !BuildTextMesh(*draw.text, atlasTexture))
    {
        return;
    }

    glm::mat4 mvp = viewProjection * draw.model;
    glUniformMatrix4fv(locSpriteMvp, 1, GL_FALSE, glm::value_ptr(mvp));
    glUniformMatrix4fv(locSpriteModel, 1, GL_FALSE, glm::value_ptr(draw.model));
    glUniform1i(locSpriteShape, static_cast<int>(draw.spriteShape));
    glUniform4fv(locSpriteColor, 1, glm::value_ptr(draw.color));
    glUniform2fv(locSpriteHalfSize, 1, glm::value_ptr(draw.spriteHalfSize));
    glUniform1f(locSpriteCornerRadius, draw.cornerRadius);
    glUniform4fv(locSpriteArc, 1, glm::value_ptr(draw.arc));
    glUniform1f(locSpriteOutlineWidth, draw.outlineWidth);
    glUniform3fv(locSpriteOutlineColor, 1, glm::value_ptr(draw.outlineColor));
    glUniform1i(locSpriteFill, draw.fill ? 1 : 0);
    glUniform1f(locSpriteSoftness, draw.softness);
    glUniform1f(locSpriteGlyphSoftness, draw.textSoftness * GhostText::GlyphAtlas::FieldPerLine());
    if (draw.text != nullptr)
    {
        glBindTexture(GL_TEXTURE_2D, atlasTexture);
        textMesh.Draw();
        return;
    }
    glBindTexture(GL_TEXTURE_2D, draw.texture);
    if (draw.texture != 0)
    {
        // Drawn once per quad: a repeat would bleed the opposite edge in under
        // filtering (the object program sets repeat at ITS bind, for the
        // tiling it draws).
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindVertexArray(draw.mesh->vao);
    DrawMeshIndices(0, draw.mesh->indexCount);
}

void SceneRenderer::DrawUiParts(const glm::mat4& viewProjection, const glm::mat4& view, const glm::mat4& projection,
                                GLuint backdropSource, int backdropWidth, int backdropHeight,
                                const glm::vec2& origin, const glm::vec2& size)
{
    std::vector<SeeThroughDraw>& parts = deferredUiDraws;
    std::stable_sort(parts.begin(), parts.end(),
                     [](const SeeThroughDraw& first, const SeeThroughDraw& second)
                     {
                         if (first.order != second.order)
                         {
                             return first.order < second.order;
                         }
                         return first.distanceSquared > second.distanceSquared;
                     });
    glUseProgram(spriteProgram);
    // The interface is laid by its own numbers on the picture, not bent.
    UseBend(spriteProgram, false);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glUniform2f(locSpriteBackdropOrigin, origin.x, origin.y);
    for (const SeeThroughDraw& draw : parts)
    {
        // A part that blurs what is behind it (game-ui.md M8): the picture so
        // far, blurred by its standard deviation in the picture's pixels where
        // the part stands, laid within its shape before the part.
        if (draw.backdropBlur > 0.0f && draw.text == nullptr)
        {
            glm::vec4 centre = view * draw.model * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            float depth = -centre.z;
            float sigmaPixels = (depth > 0.0f) ? draw.backdropBlur * 0.5f * static_cast<float>(backdropHeight) *
                                                     projection[1][1] / depth
                                               : 0.0f;
            GLuint blurred = 0;
            if (sigmaPixels >= 0.5f)
            {
                blurred = (backdropSource != 0)
                              ? BlurBackdropFrom(backdropSource, backdropWidth, backdropHeight, sigmaPixels)
                              : BlurBackdrop(backdropWidth, backdropHeight, sigmaPixels);
            }
            if (blurred != 0)
            {
                glActiveTexture(GL_TEXTURE0 + kSpriteBackdropUnit);
                glBindTexture(GL_TEXTURE_2D, blurred);
                glActiveTexture(GL_TEXTURE0);
                glUniform1i(locSpriteIsBackdrop, 1);
                glUniform2f(locSpriteTargetSize, size.x, size.y);
                DrawSpritePart(draw, viewProjection);
                glUniform1i(locSpriteIsBackdrop, 0);
                LastRasterObjects().backdropBlurs++;
            }
        }
        DrawSpritePart(draw, viewProjection);
    }
    glActiveTexture(GL_TEXTURE0 + kSpriteBackdropUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void SceneRenderer::DrawDeferredUiLayer(int x, int y, int width, int height)
{
    if (deferredUiDraws.empty() || width <= 0 || height <= 0)
    {
        return;
    }
    RenderTiming::Pass uiLayerPass("ui layer");
    GLint previousProgram = 0;
    GLint previousViewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VIEWPORT, previousViewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glViewport(x, y, width, height);
    // The camera's projection kept its aspect; the rectangle is the picture's
    // shape at another size, so the parts lie where they lay.
    glm::mat4 viewProjection = deferredUiProjection * deferredUiView;
    DrawUiParts(viewProjection, deferredUiView, deferredUiProjection, deferredBackdropFramebuffer,
                deferredBackdropWidth, deferredBackdropHeight, glm::vec2(static_cast<float>(x), static_cast<float>(y)),
                glm::vec2(static_cast<float>(width), static_cast<float>(height)));
    glUseProgram(static_cast<GLuint>(previousProgram));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    else
    {
        glDisable(GL_BLEND);
    }
    if (!wasDepthTesting)
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
}

void SceneRenderer::GatherTracedWorld(PathTracedFrame& frame)
{
    // The cube's and the sphere's triangles, as MeshLibrary draws them, made
    // once for the process.
    static const std::vector<MeshVertex> cubeVertices = MeshLibrary::CubeVertices();
    static const std::vector<MeshVertex> sphereVertices = MeshLibrary::SphereVertices();

    AssetService* assets = Contexts::Get<AssetService>();
    entt::registry& registry = scene.GetRegistry();
    std::unordered_map<std::string, int> meshIndexOfKey;
    std::unordered_map<std::string, int> textureIndexOfKey;

    auto meshIndexFor = [&](const std::string& key, const std::vector<MeshVertex>* vertices,
                            std::shared_ptr<const GeneratedMesh> generated)
    {
        std::unordered_map<std::string, int>::iterator found = meshIndexOfKey.find(key);
        if (found != meshIndexOfKey.end())
        {
            return found->second;
        }
        PathTracedMesh mesh;
        mesh.key = key;
        mesh.vertices = vertices;
        mesh.generated = std::move(generated);
        frame.meshes.push_back(std::move(mesh));
        int index = static_cast<int>(frame.meshes.size()) - 1;
        meshIndexOfKey.emplace(key, index);
        return index;
    };

    // An image of the project's, once a frame however many entities use it,
    // colour or data alike: the kernel decodes what is colour itself. -1 for
    // no name, or one the project does not have.
    auto textureIndexFor = [&](const std::string& name)
    {
        if (name.empty() || assets->TextureForName(name) == 0)
        {
            return -1;
        }
        unsigned long long generation = 0;
        const TextureLoader::Pixels* pixels = assets->TexturePixelsForName(name, generation);
        if (pixels == nullptr)
        {
            return -1;
        }
        std::string key = "asset:" + name + "#" + std::to_string(generation);
        std::unordered_map<std::string, int>::iterator found = textureIndexOfKey.find(key);
        if (found == textureIndexOfKey.end())
        {
            frame.textures.push_back({key, pixels});
            found = textureIndexOfKey.emplace(key, static_cast<int>(frame.textures.size()) - 1).first;
        }
        return found->second;
    };

    // A part's material as the kernel takes it: a mesh file's (M3b) or a
    // game-made section's (M6b), which its entity tints in the kernel.
    auto partMaterialFor = [&](const MeshMaterial& material)
    {
        PathTracedMaterial part;
        part.albedo = material.baseColor;
        part.roughness = std::isfinite(material.roughness) ? std::clamp(material.roughness, 0.0f, 1.0f) : 1.0f;
        part.metallic = std::isfinite(material.metallic) ? std::clamp(material.metallic, 0.0f, 1.0f) : 0.0f;
        part.normalScale = std::isfinite(material.normalScale) ? material.normalScale : 1.0f;
        part.emissive = glm::max(material.emissive, glm::vec3(0.0f));
        part.textureIndex = textureIndexFor(material.baseColorTexture);
        part.normalMapIndex = textureIndexFor(material.normalTexture);
        part.metallicRoughnessMapIndex = textureIndexFor(material.metallicRoughnessTexture);
        part.opaqueTexture = true;
        part.transmission = TransmissionOf(material);
        part.ior = std::isfinite(material.ior) ? std::clamp(material.ior, 1.0f, 3.0f) : 1.5f;
        return part;
    };

    auto renderView = registry.view<TransformComponent, MeshRendererComponent>();
    for (entt::entity entity : renderView)
    {
        const TransformComponent& transform = renderView.get<TransformComponent>(entity);
        const MeshRendererComponent& render = renderView.get<MeshRendererComponent>(entity);
        EntityMaterial material = MaterialOf(render);
        // A heightfield is raster's alone (sands-engine.md D6): a traced
        // frame has nothing where it lies.
        if (registry.all_of<HeightfieldComponent>(entity))
        {
            continue;
        }
        // Nothing at all, as raster skips it; anything more is traced, what
        // can be seen through by the tracer's own rule for it.
        if (material.opacity <= 0.0f)
        {
            continue;
        }
        unsigned int slot = static_cast<unsigned int>(entt::to_entity(entity));
        TracedEntity& cached = TracedEntityFor(slot, transform);
        // An entity scaled to nothing on every axis has no face to trace.
        if (!cached.hasScale)
        {
            continue;
        }

        // The mesh, as the raster pass finds it: a game's, the library's, or
        // the project's, and the cube for a name the project does not have.
        int meshIndex = -1;
        if (IsMadeMeshName(render.meshName))
        {
            const GeneratedMeshComponent* generated = registry.try_get<GeneratedMeshComponent>(entity);
            if (generated == nullptr || generated->mesh == nullptr)
            {
                continue;
            }
            if (cached.meshKey.empty() || cached.generatedVersion != generated->version)
            {
                cached.meshKey = "generated:" + std::to_string(generated->version);
                cached.generatedVersion = generated->version;
            }
            meshIndex = meshIndexFor(cached.meshKey, nullptr, generated->mesh);
            // Its sections' materials (M6b), a section each in order, laid on
            // as this entity tiles them; none when it names none.
            PathTracedMesh& traced = frame.meshes[meshIndex];
            const GeneratedMesh& made = *generated->mesh;
            if (traced.sections.empty() && !made.materials.empty())
            {
                std::vector<int> materialIndexOfOwn(made.materials.size(), -1);
                for (size_t own = 0; own < made.materials.size(); ++own)
                {
                    PathTracedMaterial part = partMaterialFor(made.materials[own]);
                    part.tiling = material.tiling;
                    part.stochastic = material.stochastic;
                    frame.materials.push_back(part);
                    materialIndexOfOwn[own] = static_cast<int>(frame.materials.size()) - 1;
                }
                for (const GeneratedMeshSection& section : made.sections)
                {
                    PathTracedSection part;
                    if (section.materialIndex >= 0 && section.materialIndex < static_cast<int>(materialIndexOfOwn.size()))
                    {
                        part.materialIndex = materialIndexOfOwn[section.materialIndex];
                    }
                    traced.sections.push_back(part);
                }
            }
        }
        else if (render.meshName == "sphere.obj" || render.meshName == "sphere")
        {
            meshIndex = meshIndexFor("library:sphere", &sphereVertices, nullptr);
            frame.meshes[meshIndex].isUnitSphere = true;
        }
        else if (render.meshName == "cube.obj" || render.meshName == "cube")
        {
            meshIndex = meshIndexFor("library:cube", &cubeVertices, nullptr);
        }
        else
        {
            unsigned long long generation = 0;
            const std::vector<MeshVertex>* vertices = nullptr;
            const Mesh* asset = assets->MeshForName(render.meshName);
            // A mesh file still being read is traced as nothing, as raster
            // draws it (AssetService), and not as the cube one it cannot read
            // is.
            if (asset != nullptr && assets->IsMeshLoading(render.meshName))
            {
                continue;
            }
            if (asset != nullptr)
            {
                vertices = assets->MeshVerticesForName(render.meshName, generation);
            }
            if (vertices != nullptr)
            {
                meshIndex = meshIndexFor("asset:" + render.meshName + "#" + std::to_string(generation), vertices, nullptr);
                // Its parts' materials, once a frame however many entities
                // draw it: the file's own, tinted by each entity in the kernel.
                PathTracedMesh& traced = frame.meshes[meshIndex];
                if (traced.sections.empty() && !asset->sections.empty())
                {
                    std::vector<int> materialIndexOfOwn(asset->materials.size(), -1);
                    for (size_t own = 0; own < asset->materials.size(); ++own)
                    {
                        frame.materials.push_back(partMaterialFor(asset->materials[own]));
                        materialIndexOfOwn[own] = static_cast<int>(frame.materials.size()) - 1;
                    }
                    for (const MeshSection& section : asset->sections)
                    {
                        PathTracedSection part;
                        part.firstVertex = section.firstVertex;
                        part.vertexCount = section.vertexCount;
                        if (section.materialIndex >= 0 &&
                            section.materialIndex < static_cast<int>(materialIndexOfOwn.size()))
                        {
                            part.materialIndex = materialIndexOfOwn[section.materialIndex];
                        }
                        traced.sections.push_back(part);
                    }
                }
            }
            else
            {
                meshIndex = meshIndexFor("library:cube", &cubeVertices, nullptr);
            }
        }

        if (!cached.hasAlbedo || cached.colorHex != render.colorHex)
        {
            cached.colorHex = render.colorHex;
            cached.albedo = DecodeSrgb(glm::vec3(HexToColor(render.colorHex)));
            cached.hasAlbedo = true;
        }
        PathTracedMaterial tracedMaterial;
        tracedMaterial.albedo = cached.albedo;
        tracedMaterial.roughness = material.roughness;
        tracedMaterial.emissive = material.emissive;
        tracedMaterial.opacity = material.opacity;
        tracedMaterial.tiling = material.tiling;
        tracedMaterial.stochastic = material.stochastic;
        tracedMaterial.metallic = material.metallic;
        tracedMaterial.normalScale = material.normalScale;
        tracedMaterial.transmission = material.transmission;
        tracedMaterial.ior = material.ior;
        tracedMaterial.textureIndex = textureIndexFor(render.textureName);
        tracedMaterial.normalMapIndex = textureIndexFor(render.normalMapName);
        tracedMaterial.metallicRoughnessMapIndex = textureIndexFor(render.metallicRoughnessMapName);
        frame.materials.push_back(tracedMaterial);

        PathTracedInstance instance;
        instance.meshIndex = meshIndex;
        instance.materialIndex = static_cast<int>(frame.materials.size()) - 1;
        instance.entity = static_cast<unsigned int>(entt::to_integral(entity));
        instance.slot = slot;
        instance.model = cached.tracedModel;
        instance.normalMatrix = cached.normalMatrix;
        frame.instances.push_back(instance);
    }
}

SceneRenderer::TracedEntity& SceneRenderer::TracedEntityFor(unsigned int slot, const TransformComponent& transform)
{
    if (slot >= tracedEntities.size())
    {
        tracedEntities.resize(slot + 1);
    }
    TracedEntity& cached = tracedEntities[slot];
    const float values[10] = {transform.x,          transform.y,          transform.z,          transform.rotation.x,
                              transform.rotation.y, transform.rotation.z, transform.rotation.w, transform.scaleX,
                              transform.scaleY,     transform.scaleZ};
    if (cached.isKnown && std::equal(std::begin(values), std::end(values), std::begin(cached.transformValues)))
    {
        return cached;
    }
    cached.isKnown = true;
    std::copy(std::begin(values), std::end(values), std::begin(cached.transformValues));
    cached.rasterModel = EntityModel(transform);

    // An entity scaled to nothing on an axis is a real floor, and its matrix
    // has no inverse for a ray to be carried into: each axis is kept at a
    // millionth of the largest, which leaves the face raster draws where
    // raster draws it. Its normals come from that matrix, whose cofactors
    // point that face exactly as raster's do and give the slivers it grows
    // real directions.
    glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
    float largest = std::max(std::fabs(scale.x), std::max(std::fabs(scale.y), std::fabs(scale.z)));
    cached.hasScale = largest > 0.0f;
    if (cached.hasScale)
    {
        TransformComponent traced = transform;
        float smallest = largest * 1e-6f;
        traced.scaleX = (std::fabs(scale.x) < smallest) ? std::copysign(smallest, scale.x) : scale.x;
        traced.scaleY = (std::fabs(scale.y) < smallest) ? std::copysign(smallest, scale.y) : scale.y;
        traced.scaleZ = (std::fabs(scale.z) < smallest) ? std::copysign(smallest, scale.z) : scale.z;
        cached.tracedModel = EntityModel(traced);
        cached.normalMatrix = NormalMatrix(cached.tracedModel);
    }
    return cached;
}

void SceneRenderer::DrawScreenAlbedo(const glm::mat4& viewProjection)
{
    glUseProgram(screenProgram);
    AssetService* assets = Contexts::Get<AssetService>();
    entt::registry& registry = scene.GetRegistry();
    auto meshes = registry.view<TransformComponent, MeshRendererComponent>();

    // What the camera can see and cannot see through, nearest first, so what
    // is nearer hides the rest before it is shaded.
    struct ScreenDraw
    {
        float distance;
        entt::entity entity;
        unsigned int slot;
        glm::mat4 modelViewProjection;
        const Mesh* mesh;
        const GeneratedMeshComponent* generated;
    };
    std::vector<ScreenDraw> draws;
    draws.reserve(meshes.size_hint());
    // White where no array gives a section colour.
    glVertexAttrib3f(MeshAttribute::SectionColor, 1.0f, 1.0f, 1.0f);
    for (entt::entity entity : meshes)
    {
        const TransformComponent& transform = meshes.get<TransformComponent>(entity);
        const MeshRendererComponent& render = meshes.get<MeshRendererComponent>(entity);
        if (render.opacity < 1.0f || registry.all_of<HeightfieldComponent>(entity))
        {
            continue;
        }
        unsigned int slot = static_cast<unsigned int>(entt::to_entity(entity));
        glm::mat4 modelViewProjection = viewProjection * TracedEntityFor(slot, transform).rasterModel;
        const Mesh* mesh = nullptr;
        const GeneratedMeshComponent* generated = nullptr;
        if (IsMadeMeshName(render.meshName))
        {
            generated = registry.try_get<GeneratedMeshComponent>(entity);
            if (generated == nullptr || generated->mesh == nullptr ||
                GeneratedMeshFor(*generated).IsOutsideView(modelViewProjection))
            {
                continue;
            }
        }
        else
        {
            mesh = &meshLibrary.ForName(render.meshName);
            if (mesh->hasBounds && IsBoxOutsideView(modelViewProjection, mesh->boundsMin, mesh->boundsMax))
            {
                continue;
            }
        }
        // How far ahead its origin is: the clip's w.
        float distance = (modelViewProjection * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)).w;
        draws.push_back({distance, entity, slot, modelViewProjection, mesh, generated});
    }
    std::sort(draws.begin(), draws.end(),
              [](const ScreenDraw& first, const ScreenDraw& second) { return first.distance < second.distance; });

    // What GL holds, so a value is handed over only when it changes: a city's
    // buildings differ in little but their transform and their colours.
    struct Held
    {
        bool isKnown = false;
        glm::vec4 color = glm::vec4(0.0f);
        GLuint texture = 0;
        GLuint metallicRoughnessMap = 0;
        glm::vec2 tiling = glm::vec2(0.0f);
        bool stochastic = false;
        float roughness = 0.0f;
        float metallic = 0.0f;
        float transmission = 0.0f;
    } held;
    auto setMaterial = [&](GLuint texture, const EntityMaterial& material)
    {
        bool isFirst = !held.isKnown;
        held.isKnown = true;
        if (isFirst || texture != held.texture)
        {
            glUniform1i(screenLocations.hasTexture, (texture != 0) ? 1 : 0);
            if (texture != 0)
            {
                glBindTexture(GL_TEXTURE_2D, texture);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            }
            held.texture = texture;
        }
        if (isFirst || material.metallicRoughnessMap != held.metallicRoughnessMap)
        {
            glUniform1i(screenLocations.hasMetallicRoughnessMap, (material.metallicRoughnessMap != 0) ? 1 : 0);
            if (material.metallicRoughnessMap != 0)
            {
                glActiveTexture(GL_TEXTURE0 + kMetallicRoughnessMapUnit);
                glBindTexture(GL_TEXTURE_2D, material.metallicRoughnessMap);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                glActiveTexture(GL_TEXTURE0);
            }
            held.metallicRoughnessMap = material.metallicRoughnessMap;
        }
        if (isFirst || material.tiling != held.tiling)
        {
            glUniform2fv(screenLocations.tiling, 1, glm::value_ptr(material.tiling));
            held.tiling = material.tiling;
        }
        if (isFirst || material.stochastic != held.stochastic)
        {
            glUniform1i(screenLocations.stochastic, material.stochastic ? 1 : 0);
            held.stochastic = material.stochastic;
        }
        if (isFirst || material.roughness != held.roughness)
        {
            glUniform1f(screenLocations.roughness, material.roughness);
            held.roughness = material.roughness;
        }
        if (isFirst || material.metallic != held.metallic)
        {
            glUniform1f(screenLocations.metallic, material.metallic);
            held.metallic = material.metallic;
        }
        if (isFirst || material.transmission != held.transmission)
        {
            glUniform1f(screenLocations.transmission, material.transmission);
            held.transmission = material.transmission;
        }
    };
    bool hasColor = false;
    auto setColor = [&](const glm::vec4& color)
    {
        if (!hasColor || color != held.color)
        {
            glUniform4fv(screenLocations.color, 1, glm::value_ptr(color));
            held.color = color;
            hasColor = true;
        }
    };

    for (const ScreenDraw& draw : draws)
    {
        const MeshRendererComponent& render = meshes.get<MeshRendererComponent>(draw.entity);
        EntityMaterial material = MaterialOf(render);
        material.metallicRoughnessMap = assets->TextureForName(render.metallicRoughnessMapName);
        GLuint texture = assets->TextureForName(render.textureName);
        glm::vec4 color = HexToColor(render.colorHex);
        glUniformMatrix4fv(screenLocations.mvp, 1, GL_FALSE, glm::value_ptr(draw.modelViewProjection));
        glUniform1f(screenLocations.objectNumber, static_cast<float>(draw.slot + 1));

        if (draw.generated != nullptr)
        {
            const DynamicMesh& uploaded = GeneratedMeshFor(*draw.generated);
            const GeneratedMesh& made = *draw.generated->mesh;
            if (!uploaded.Bind())
            {
                continue;
            }
            // Sections that differ in colour alone carry it a vertex: one
            // draw in the entity's colour (M6c).
            if (made.sections.empty() || uploaded.HasVertexColors())
            {
                setMaterial(texture, material);
                setColor(color);
                uploaded.DrawBoundRange(0, uploaded.IndexCount());
                continue;
            }
            for (const GeneratedMeshSection& section : made.sections)
            {
                if (section.materialIndex >= 0 && section.materialIndex < static_cast<int>(made.materials.size()))
                {
                    const MeshMaterial& own = made.materials[section.materialIndex];
                    setMaterial(assets->TextureForName(own.baseColorTexture), SectionMaterial(material, own, *assets));
                    setColor(PartColor(color, own));
                }
                else
                {
                    setMaterial(texture, material);
                    setColor(SectionColor(color, section.color));
                }
                uploaded.DrawBoundRange(static_cast<GLsizei>(section.firstIndex),
                                        static_cast<GLsizei>(section.indexCount));
            }
            continue;
        }

        glBindVertexArray(draw.mesh->vao);
        if (draw.mesh->sections.empty())
        {
            setMaterial(texture, material);
            setColor(color);
            DrawMeshIndices(0, draw.mesh->indexCount);
            continue;
        }
        for (const MeshSection& section : draw.mesh->sections)
        {
            if (section.materialIndex < 0 || section.materialIndex >= static_cast<int>(draw.mesh->materials.size()))
            {
                setMaterial(texture, material);
                setColor(color);
            }
            else
            {
                const MeshMaterial& own = draw.mesh->materials[section.materialIndex];
                setMaterial(assets->TextureForName(own.baseColorTexture), PartMaterial(material, own, *assets));
                setColor(PartColor(color, own));
            }
            DrawMeshIndices(static_cast<GLsizei>(section.firstVertex), static_cast<GLsizei>(section.vertexCount));
        }
    }
    glBindVertexArray(0);
}

std::vector<SceneRenderer::OutlineDraw> SceneRenderer::OutlinesOfFrame(bool isInWorld)
{
    std::vector<OutlineDraw> outlines;
    entt::registry& registry = scene.GetRegistry();
    auto outlined = registry.view<OutlineComponent, TransformComponent, MeshRendererComponent>();
    for (entt::entity entity : outlined)
    {
        const OutlineComponent& outline = outlined.get<OutlineComponent>(entity);
        const MeshRendererComponent& render = outlined.get<MeshRendererComponent>(entity);
        const PlacedObject* placed = PlacedObjectAt(static_cast<unsigned int>(entt::to_entity(entity)));
        if (outline.isInWorld != isInWorld || outline.opacity <= 0.0f || placed == nullptr ||
            placed->way == PlacedObject::Way::Unplaced ||
            placed->way == PlacedObject::Way::Hidden)
        {
            continue;
        }
        OutlineDraw draw;
        draw.generated = placed->generated;
        // One drawn with its group is in its own mesh, which the group's
        // distance may have a coarser one of: the same shape to a pixel.
        draw.mesh = (placed->mesh != nullptr || placed->generated != nullptr) ? placed->mesh
                                                                             : &meshLibrary.ForName(render.meshName);
        if (draw.generated != nullptr)
        {
            draw.boundsMinimum = draw.generated->boundsMinimum;
            draw.boundsMaximum = draw.generated->boundsMaximum;
        }
        else if (draw.mesh->hasBounds)
        {
            draw.boundsMinimum = draw.mesh->boundsMin;
            draw.boundsMaximum = draw.mesh->boundsMax;
        }
        else
        {
            continue;
        }
        draw.model = EntityModel(outlined.get<TransformComponent>(entity));
        draw.color = glm::vec3(HexToColor(outline.colorHex));
        draw.edgeColor = glm::vec3(HexToColor(outline.edgeColorHex));
        draw.opacity = std::clamp(outline.opacity, 0.0f, 1.0f);
        draw.linePoints = std::max(outline.linePoints, 0.0f);
        draw.edgePoints = std::max(outline.edgePoints, 0.0f);
        draw.edgeOpacity = std::clamp(outline.edgeOpacity, 0.0f, 1.0f);
        draw.fillOpacity = std::clamp(outline.fillOpacity, 0.0f, 1.0f);
        draw.inFrontMetres = outline.inFrontMetres;
        draw.group = outline.group;
        draw.mostMetres = std::max(outline.mostMetres, 0.0f);
        outlines.push_back(draw);
    }
    std::stable_sort(outlines.begin(), outlines.end(),
                     [](const OutlineDraw& first, const OutlineDraw& second) { return first.group < second.group; });
    return outlines;
}

void SceneRenderer::DrawDepthOnly(const glm::mat4& viewProjection)
{
    glUseProgram(depthOnlyProgram);
    UseBend(depthOnlyProgram, false);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);

    // What the colour pass would draw opaque, as it draws it: see-through
    // meshes write no depth there either.
    entt::registry& registry = scene.GetRegistry();
    auto meshes = registry.view<TransformComponent, MeshRendererComponent>();
    for (entt::entity entity : meshes)
    {
        const TransformComponent& transform = meshes.get<TransformComponent>(entity);
        const MeshRendererComponent& render = meshes.get<MeshRendererComponent>(entity);
        if (render.opacity < 1.0f || registry.all_of<HeightfieldComponent>(entity))
        {
            continue;
        }
        // The model the gathering just made, from the same Transform. What the
        // camera cannot see is left out: a city's thousands of meshes, each a
        // draw, were most of a traced frame's CPU time (photoreal.md M1).
        unsigned int slot = static_cast<unsigned int>(entt::to_entity(entity));
        glm::mat4 mvp = viewProjection * TracedEntityFor(slot, transform).rasterModel;
        if (IsMadeMeshName(render.meshName))
        {
            const GeneratedMeshComponent* generated = registry.try_get<GeneratedMeshComponent>(entity);
            if (generated != nullptr && generated->mesh != nullptr)
            {
                const DynamicMesh& uploaded = GeneratedMeshFor(*generated);
                if (!uploaded.IsOutsideView(mvp))
                {
                    glUniformMatrix4fv(locDepthOnlyMvp, 1, GL_FALSE, glm::value_ptr(mvp));
                    uploaded.Draw();
                }
            }
            continue;
        }
        const Mesh& mesh = meshLibrary.ForName(render.meshName);
        if (mesh.hasBounds && IsBoxOutsideView(mvp, mesh.boundsMin, mesh.boundsMax))
        {
            continue;
        }
        glUniformMatrix4fv(locDepthOnlyMvp, 1, GL_FALSE, glm::value_ptr(mvp));
        glBindVertexArray(mesh.vao);
        DrawMeshIndices(0, mesh.indexCount);
    }
    glBindVertexArray(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

void SceneRenderer::DrawShadowMap(const glm::vec3& sunDirection, const SunShadowMap::Region* regions, int count,
                                  const glm::mat4& cameraViewProjection, const glm::vec3& cameraEye)
{
    for (std::vector<ShadowCaster>& casters : shadowCasters)
    {
        casters.clear();
    }
    opaqueCasters.clear();

    // Every object that casts, alone or with its group (PlaceObjects), and
    // every mesh particle, each placed once for every pass.
    float lowest = 1e30f;
    float highest = -1e30f;
    placedBatches.clear();
    placedCopies.clear();
    RasterWorkTotals& work = RasterWork();
    work.frames++;
    {
        RasterWorkTimer timer(work.placeObjectsMicroseconds);
        PlaceObjects(cameraEye, lowest, highest);
    }
    {
        RasterWorkTimer timer(work.placeParticlesMicroseconds);
        PlaceParticleSystems(cameraEye, lowest, highest);
    }
    // How near the camera the ground each cascade shadows comes: the first's
    // from the camera; the region that is no slice of the view, from where
    // the slice before it ends; and each slice after, from where it starts or
    // where that region ends, whichever is farther.
    float shadowedFrom[SunShadowMap::MaximumCascades] = {};
    float pastRegion = 0.0f;
    for (int cascade = 1; cascade < count && cascade < SunShadowMap::MaximumCascades; ++cascade)
    {
        const SunShadowMap::Region& region = regions[cascade];
        if (region.sliceFar > region.sliceNear)
        {
            shadowedFrom[cascade] = std::max(region.sliceNear, pastRegion);
            continue;
        }
        const SunShadowMap::Region& before = regions[cascade - 1];
        shadowedFrom[cascade] = (before.sliceFar > before.sliceNear) ? before.sliceFar : 0.0f;
        pastRegion = std::max(pastRegion, region.radius - glm::length(region.center - cameraEye));
    }
    {
        RasterWorkTimer timer(work.placeHeightfieldsMicroseconds);
        PlaceHeightfields(cameraEye, cameraViewProjection, shadowedFrom, std::min(count, SunShadowMap::MaximumCascades),
                          lowest, highest);
    }
    RasterWorkTimer castersTimer(work.castersMicroseconds);

    // The slices cut to those heights, then each opaque entity into every
    // cascade whose box of the sun's view it is in, and into none of the
    // others.
    SunShadowMap::Region placed[SunShadowMap::MaximumCascades];
    for (int cascade = 0; cascade < count && cascade < SunShadowMap::MaximumCascades; ++cascade)
    {
        placed[cascade] = regions[cascade];
        if (highest >= lowest)
        {
            placed[cascade].sliceBottom = lowest;
            placed[cascade].sliceTop = highest;
        }
    }
    shadowMap.PlaceCascades(sunDirection, placed, count);
    for (const ShadowCaster& caster : opaqueCasters)
    {
        for (int cascade = 0; cascade < shadowMap.CascadeCount(); ++cascade)
        {
            if (!IsMeshOutsideView(caster.mesh, caster.generated, shadowMap.CullViewProjection(cascade) * caster.model) &&
                !shadowMap.IsCasterOutside(cascade, caster.sphere))
            {
                shadowCasters[cascade].push_back(caster);
            }
        }
    }
    CullInstanceBatches(cameraViewProjection);

    const RasterDebugSettings& debug = RasterDebug();
    for (int cascade = 0; cascade < shadowMap.CascadeCount(); ++cascade)
    {
        // A pass of its own for each cascade (graphics-quality.md M0), a part of
        // the sun's shadows.
        static const char* const kCascadePassNames[SunShadowMap::MaximumCascades] = {"cascade 0", "cascade 1",
                                                                                     "cascade 2", "cascade 3"};
        RenderTiming::Pass cascadePass(kCascadePassNames[std::min(cascade, SunShadowMap::MaximumCascades - 1)]);
        shadowMap.BeginCasters(cascade);
        if (!debug.objectsCast)
        {
            shadowCasters[cascade].clear();
        }
        for (const ShadowCaster& caster : shadowCasters[cascade])
        {
            shadowMap.SetCasterModel(caster.model);
            if (caster.generated != nullptr)
            {
                SetBackFacesCulled(false);
                GeneratedMeshFor(*caster.generated).Draw();
                continue;
            }
            // What faces away from the sun is behind what faces it, which
            // the map keeps: the same depth, fewer fragments.
            SetBackFacesCulled(MayCullBackFaces(*caster.mesh, caster.model));
            glBindVertexArray(caster.mesh->vao);
            if (!CastsByParts(*caster.mesh))
            {
                DrawMeshIndices(0, caster.mesh->indexCount);
                continue;
            }
            DrawCasterParts(*caster.mesh, caster.model, false, 0);
        }
        SetBackFacesCulled(false);
        glBindVertexArray(0);
        if (!instanceDraws[1 + cascade].empty() && debug.instancesCast)
        {
            shadowMap.SetCastersInstanced(true);
            for (const InstanceDraw& draw : instanceDraws[1 + cascade])
            {
                DrawInstanceCasters(draw);
            }
            shadowMap.SetCastersInstanced(false);
        }
        for (const PlacedHeightfield& placed : placedHeightfields)
        {
            if (!debug.heightfieldsCast)
            {
                break;
            }
            shadowMap.SetCastersHeightfield(&placed.heightfield->Spec(), heightfieldEye, placed.detailChunks != 0,
                                            RasterDebug().heightfieldCubic, placed.fine);
            // The ground under a layer's round edge is cast as it is drawn
            // (E57): the layer's grid on its units for the depth program.
            auto roundCopy = (placed.roundLayer != nullptr) ? groundLayerCache.find(placed.roundLayer->Id())
                                                            : groundLayerCache.end();
            if (roundCopy != groundLayerCache.end())
            {
                glActiveTexture(GL_TEXTURE0 + kGroundLayerChunkUnit);
                glBindTexture(GL_TEXTURE_2D, roundCopy->second.chunkTexture);
                glActiveTexture(GL_TEXTURE0 + kGroundLayerTexelUnit);
                glBindTexture(GL_TEXTURE_2D_ARRAY, roundCopy->second.texelArray);
                glActiveTexture(GL_TEXTURE0 + kGroundLayerCoverageUnit);
                glBindTexture(GL_TEXTURE_2D, roundCopy->second.coverageTexture);
                glActiveTexture(GL_TEXTURE0);
                shadowMap.SetCastersGroundLayer(&placed.roundLayer->Spec());
            }
            else
            {
                shadowMap.SetCastersGroundLayer(nullptr);
            }
            // Fine nodes are cast into the first cascade alone (E58), and
            // there they are the picture's own, with the picture's masks: a
            // tile is cast fine or as the detail's ground, never both and
            // never neither. A later cascade casts the detail's ground under
            // every tile.
            const std::vector<HeightfieldFineNode>& castFineNodes =
                (cascade == 0 && placed.castsFine) ? placed.fineNodes : heightfieldNoFineNodes;
            DrawHeightfieldNodes(placed, placed.castingNodes[cascade], castFineNodes,
                                 shadowMap.CastersHeightfieldLocations(), shadowMap.CullViewProjection(cascade),
                                 cascade);
        }
        shadowMap.EndCasters();
    }
}

size_t SceneRenderer::PlaceCopies(PlacedBatch& placed, const std::vector<MeshParticle>& copies, const glm::mat4* objectModel,
                                  const glm::vec3& boxMinimum, const glm::vec3& boxMaximum, float drawDistance,
                                  const float* fromDistance, const glm::vec3& cameraEye, float& lowest,
                                  float& highest)
{
    glm::vec3 boxCentre = 0.5f * (boxMinimum + boxMaximum);
    float boxRadius = 0.5f * glm::length(boxMaximum - boxMinimum);
    // How much the object's matrix grows what it carries, at most: what a
    // copy's sphere is widened by in its space.
    float objectScale = 1.0f;
    if (objectModel != nullptr)
    {
        objectScale = std::max(glm::length(glm::vec3((*objectModel)[0])),
                               std::max(glm::length(glm::vec3((*objectModel)[1])),
                                        glm::length(glm::vec3((*objectModel)[2]))));
    }

    // Each copy's matrix, as an entity's Transform makes one, the sphere
    // round it, and the level its distance from the camera picks; one past
    // the draw distance is not drawn at all.
    unsortedCopies.clear();
    for (const MeshParticle& instance : copies)
    {
        PlacedCopy copy;
        copy.model = glm::mat4_cast(instance.rotation);
        copy.model[0] *= instance.scale.x;
        copy.model[1] *= instance.scale.y;
        copy.model[2] *= instance.scale.z;
        copy.model[3] = glm::vec4(instance.position, 1.0f);
        if (objectModel != nullptr)
        {
            copy.model = *objectModel * copy.model;
        }
        float largestScale = std::max(std::abs(instance.scale.x),
                                      std::max(std::abs(instance.scale.y), std::abs(instance.scale.z))) *
                             objectScale;
        glm::vec3 centre = glm::vec3(copy.model * glm::vec4(boxCentre, 1.0f));
        float radius = boxRadius * largestScale;
        float distance = glm::length(centre - cameraEye);
        if (drawDistance > 0.0f && distance - radius > drawDistance)
        {
            continue;
        }
        copy.sphere = glm::vec4(centre, radius);
        copy.tint = instance.tint;
        copy.level = 0;
        while (copy.level + 1 < placed.levelCount && distance >= fromDistance[copy.level + 1])
        {
            copy.level++;
        }
        lowest = std::min(lowest, centre.y - radius);
        highest = std::max(highest, centre.y + radius);
        unsortedCopies.push_back(copy);
    }

    // Each level's copies together, so a pass draws a level in one call.
    for (int level = 0; level < placed.levelCount; ++level)
    {
        placed.firstCopy[level] = placedCopies.size();
        for (const PlacedCopy& copy : unsortedCopies)
        {
            if (copy.level == level)
            {
                placedCopies.push_back(copy);
            }
        }
        placed.copyCount[level] = placedCopies.size() - placed.firstCopy[level];
    }
    return unsortedCopies.size();
}

void SceneRenderer::CullInstanceBatches(const glm::mat4& cameraViewProjection)
{
    for (std::vector<InstanceDraw>& draws : instanceDraws)
    {
        draws.clear();
    }
    // Room for every copy in every pass, grown and never shrunk, so a copy
    // is written in place rather than appended a number at a time.
    size_t mostCopies = placedCopies.size() * static_cast<size_t>(1 + shadowMap.CascadeCount());
    if (instanceStream.size() < mostCopies * kInstanceFloats)
    {
        instanceStream.resize(mostCopies * kInstanceFloats);
    }
    size_t streamCopies = 0;
    glm::vec4 planes[6];
    for (int pass = 0; pass < 1 + shadowMap.CascadeCount(); ++pass)
    {
        FrustumPlanes((pass == 0) ? cameraViewProjection : shadowMap.CullViewProjection(pass - 1), planes);
        for (const PlacedBatch& placed : placedBatches)
        {
            if (pass > 0 && !placed.castsShadows)
            {
                continue;
            }
            for (int level = 0; level < placed.levelCount; ++level)
            {
                InstanceDraw draw;
                draw.meshRenderer = placed.meshRenderer;
                draw.color = placed.color;
                // A cascade draws the nearest level's copies with the
                // batch's shadow mesh, where it has one (E82).
                draw.mesh = (pass > 0 && level == 0 && placed.shadowMesh.mesh != nullptr) ? placed.shadowMesh
                                                                                         : placed.meshes[level];
                draw.firstCopy = streamCopies;
                size_t last = placed.firstCopy[level] + placed.copyCount[level];
                for (size_t index = placed.firstCopy[level]; index < last; ++index)
                {
                    const PlacedCopy& copy = placedCopies[index];
                    if (IsSphereOutside(planes, copy.sphere) ||
                        (pass > 0 && shadowMap.IsCasterOutside(pass - 1, copy.sphere)))
                    {
                        continue;
                    }
                    float* written = instanceStream.data() + streamCopies * kInstanceFloats;
                    std::memcpy(written, glm::value_ptr(copy.model), 16 * sizeof(float));
                    written[16] = copy.tint.r;
                    written[17] = copy.tint.g;
                    written[18] = copy.tint.b;
                    written[19] = 1.0f;
                    streamCopies++;
                }
                draw.copyCount = static_cast<GLsizei>(streamCopies - draw.firstCopy);
                if (draw.copyCount > 0)
                {
                    instanceDraws[pass].push_back(draw);
                }
            }
        }
    }

    if (streamCopies == 0)
    {
        return;
    }
    // A whole new store each frame, which the driver orphans rather than
    // waiting for the frame still reading the last.
    glBindBuffer(GL_ARRAY_BUFFER, instanceBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(streamCopies * kInstanceFloats * sizeof(float)),
                 instanceStream.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void SceneRenderer::BindInstanceCopies(size_t firstCopy)
{
    const GLsizei stride = static_cast<GLsizei>(kInstanceFloats * sizeof(float));
    const size_t base = firstCopy * kInstanceFloats * sizeof(float);
    glBindBuffer(GL_ARRAY_BUFFER, instanceBuffer);
    for (GLuint column = 0; column < 4; ++column)
    {
        GLuint location = MeshAttribute::InstanceModel + column;
        glVertexAttribPointer(location, 4, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(base + column * 4 * sizeof(float)));
        glVertexAttribDivisor(location, 1);
        glEnableVertexAttribArray(location);
    }
    glVertexAttribPointer(MeshAttribute::InstanceTint, 4, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(base + 16 * sizeof(float)));
    glVertexAttribDivisor(MeshAttribute::InstanceTint, 1);
    glEnableVertexAttribArray(MeshAttribute::InstanceTint);
}

void SceneRenderer::UnbindInstanceCopies()
{
    // The mesh's vertex array is the one an entity of that mesh is drawn
    // with too: it is left as it was found.
    for (GLuint location = MeshAttribute::InstanceModel; location <= MeshAttribute::InstanceTint; ++location)
    {
        glDisableVertexAttribArray(location);
        glVertexAttribDivisor(location, 0);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

bool SceneRenderer::CastsByParts(const Mesh& mesh) const
{
    for (const MeshSection& section : mesh.sections)
    {
        if (section.materialIndex < 0 || section.materialIndex >= static_cast<int>(mesh.materials.size()))
        {
            continue;
        }
        const MeshMaterial& own = mesh.materials[static_cast<size_t>(section.materialIndex)];
        if (own.alphaMode == MeshMaterial::AlphaMode::Mask || IsClear(own))
        {
            return true;
        }
    }
    return false;
}

void SceneRenderer::DrawCasterParts(const Mesh& mesh, const glm::mat4& model, bool isInstanced, GLsizei copies)
{
    // A part at a time: a cutout's by its image's alpha (graphics-quality.md
    // M5), the rest by the depth program alone, but for a clear one: what
    // lies behind a pane is in the sun, as it is behind an entity drawn
    // see-through. The mesh's vertex array is bound, and the copies' too
    // where instanced.
    AssetService* assets = Contexts::Get<AssetService>();
    for (const MeshSection& section : mesh.sections)
    {
        const MeshMaterial* own = (section.materialIndex >= 0 &&
                                   section.materialIndex < static_cast<int>(mesh.materials.size()))
                                      ? &mesh.materials[static_cast<size_t>(section.materialIndex)]
                                      : nullptr;
        if (own != nullptr && IsClear(*own))
        {
            continue;
        }
        const GLuint image = (own != nullptr && own->alphaMode == MeshMaterial::AlphaMode::Mask)
                                 ? assets->TextureForName(own->baseColorTexture)
                                 : 0;
        if (image != 0)
        {
            shadowMap.BeginCutout(image, std::isfinite(own->alphaCutoff) ? own->alphaCutoff : 0.5f, UvTransformOf(*own),
                                  model, isInstanced);
        }
        if (isInstanced)
        {
            DrawMeshIndicesInstanced(static_cast<GLsizei>(section.firstVertex), static_cast<GLsizei>(section.vertexCount),
                                     copies);
        }
        else
        {
            DrawMeshIndices(static_cast<GLsizei>(section.firstVertex), static_cast<GLsizei>(section.vertexCount));
        }
        if (image != 0)
        {
            shadowMap.EndCutout();
        }
    }
}

void SceneRenderer::DrawInstanceCasters(const InstanceDraw& draw)
{
    if (draw.mesh.generatedMesh != nullptr)
    {
        if (!draw.mesh.generatedMesh->Bind())
        {
            return;
        }
        BindInstanceCopies(draw.firstCopy);
        draw.mesh.generatedMesh->DrawBoundRangeInstanced(0, draw.mesh.generatedMesh->IndexCount(), draw.copyCount);
    }
    else
    {
        SetBackFacesCulled(draw.mesh.mesh->isClosed && AreCopiesUnmirrored(draw.firstCopy, draw.copyCount));
        glBindVertexArray(draw.mesh.mesh->vao);
        BindInstanceCopies(draw.firstCopy);
        if (CastsByParts(*draw.mesh.mesh))
        {
            DrawCasterParts(*draw.mesh.mesh, glm::mat4(1.0f), true, draw.copyCount);
        }
        else
        {
            DrawMeshIndicesInstanced(0, draw.mesh.mesh->indexCount, draw.copyCount);
        }
        SetBackFacesCulled(false);
    }
    UnbindInstanceCopies();
    glBindVertexArray(0);
}

bool SceneRenderer::AreCopiesUnmirrored(size_t firstCopy, GLsizei copyCount) const
{
    for (size_t copy = firstCopy; copy < firstCopy + static_cast<size_t>(std::max<GLsizei>(copyCount, 0)); ++copy)
    {
        size_t base = copy * kInstanceFloats;
        if (base + 16 > instanceStream.size())
        {
            return false;
        }
        glm::mat3 turn(glm::make_mat4(&instanceStream[base]));
        if (glm::determinant(turn) <= 0.0f)
        {
            return false;
        }
    }
    return true;
}

void SceneRenderer::PlaceParticleSystems(const glm::vec3& cameraEye, float& lowest, float& highest)
{
    RasterObjectCounts& counts = LastRasterObjects();
    counts.particleSystems = 0;
    counts.meshParticles = 0;
    entt::registry& registry = scene.GetRegistry();
    auto systems = registry.view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.particles == nullptr)
        {
            continue;
        }
        counts.particleSystems++;
        if (system.mode != ParticleMode::Mesh || system.particles->meshes.empty())
        {
            continue;
        }

        // Its meshes as an object's MeshRenderer's are found, a shared one
        // uploaded now; one of the object's own is none (no particle is the
        // object). Drawn as far as the levels whose meshes have a box go,
        // since a copy is culled by the sphere round it.
        const MeshRendererComponent& render = system.meshRenderer;
        ObjectGroup levels = ResolveObjectLevels(render, nullptr);
        if (!levels.isDrawable || !levels.hasNearestBox)
        {
            continue;
        }
        PlacedBatch placed;
        placed.meshRenderer = &render;
        placed.color = HexToColor(render.colorHex);
        placed.castsShadows = render.castsShadows;
        placed.shadowMesh = levels.shadowMesh;
        placed.levelCount = levels.levelCount;
        glm::vec3 boxMinimum = levels.levelMinimum[0];
        glm::vec3 boxMaximum = levels.levelMaximum[0];
        for (int level = 0; level < levels.levelCount; ++level)
        {
            bool hasBox = levels.meshes[level].mesh != nullptr ? levels.meshes[level].mesh->hasBounds
                                                               : levels.made[level] != nullptr;
            if (!hasBox)
            {
                placed.levelCount = level;
                break;
            }
            placed.meshes[level] = levels.meshes[level];
            boxMinimum = glm::min(boxMinimum, levels.levelMinimum[level]);
            boxMaximum = glm::max(boxMaximum, levels.levelMaximum[level]);
        }
        if (placed.shadowMesh.mesh != nullptr)
        {
            boxMinimum = glm::min(boxMinimum, levels.shadowMinimum);
            boxMaximum = glm::max(boxMaximum, levels.shadowMaximum);
        }

        glm::mat4 objectModel(1.0f);
        if (system.space == ParticleSpace::Local)
        {
            objectModel = EntityModel(systems.get<TransformComponent>(entity));
        }
        counts.meshParticles += static_cast<int>(PlaceCopies(
            placed, system.particles->meshes, (system.space == ParticleSpace::Local) ? &objectModel : nullptr,
            boxMinimum, boxMaximum, render.drawDistance, levels.fromDistance, cameraEye, lowest, highest));
        placedBatches.push_back(placed);
    }
}

const SceneRenderer::PlacedObject* SceneRenderer::PlacedObjectAt(unsigned int slot) const
{
    return (slot < placedObjects.size()) ? &placedObjects[slot] : nullptr;
}

int SceneRenderer::MakeObjectGroup(const MeshRendererComponent& render, const GeneratedMeshComponent* own)
{
    objectGroups.push_back(ResolveObjectLevels(render, own));
    return static_cast<int>(objectGroups.size()) - 1;
}

SceneRenderer::ObjectGroup SceneRenderer::ResolveObjectLevels(const MeshRendererComponent& render,
                                                              const GeneratedMeshComponent* own)
{
    ObjectGroup group;
    group.meshRenderer = &render;
    // What is seen through, glass in any part of a mesh file too, is drawn
    // alone, back to front; and so is a mesh of the object's own.
    bool canInstance = render.opacity >= 1.0f && render.transmission <= 0.0f;
    bool hasEveryBox = true;
    int lodCount = std::min(static_cast<int>(render.lods.size()), MaximumMeshLods);
    for (int level = 0; level < 1 + lodCount; ++level)
    {
        const std::string& name = (level == 0) ? render.meshName : render.lods[static_cast<size_t>(level - 1)].mesh;
        InstanceMesh mesh;
        const GeneratedMeshComponent* made = nullptr;
        glm::vec3 levelMinimum(0.0f);
        glm::vec3 levelMaximum(0.0f);
        bool hasBox = false;
        if (IsMadeMeshName(name))
        {
            // The object's own, or one its game shares; none yet is nothing
            // to draw at this distance or past it.
            made = (name == GeneratedMeshName) ? own : scene.SharedMesh(name);
            canInstance = canInstance && name != GeneratedMeshName;
            if (made == nullptr || made->mesh == nullptr)
            {
                break;
            }
            // A shared one is uploaded now, for the instanced draws; the
            // object's own only once it is drawn, as it always was, so a
            // city's buildings out of view wait on the GPU's side.
            if (name != GeneratedMeshName)
            {
                mesh.generatedMesh = &GeneratedMeshFor(*made);
            }
            mesh.made = made->mesh.get();
            levelMinimum = made->boundsMinimum;
            levelMaximum = made->boundsMaximum;
            hasBox = true;
        }
        else
        {
            mesh.mesh = &meshLibrary.ForName(name);
            levelMinimum = mesh.mesh->boundsMin;
            levelMaximum = mesh.mesh->boundsMax;
            hasBox = mesh.mesh->hasBounds;
            for (const MeshMaterial& part : mesh.mesh->materials)
            {
                canInstance = canInstance && !IsSeenThrough(part);
            }
        }
        if (level == 0)
        {
            group.isDrawable = true;
            group.hasNearestBox = hasBox;
            group.boxMinimum = levelMinimum;
            group.boxMaximum = levelMaximum;
        }
        else
        {
            group.boxMinimum = glm::min(group.boxMinimum, levelMinimum);
            group.boxMaximum = glm::max(group.boxMaximum, levelMaximum);
        }
        hasEveryBox = hasEveryBox && hasBox;
        group.meshes[level] = mesh;
        group.made[level] = made;
        group.levelMinimum[level] = levelMinimum;
        group.levelMaximum[level] = levelMaximum;
        group.fromDistance[level] = (level == 0) ? 0.0f : render.lods[static_cast<size_t>(level - 1)].fromDistance;
        group.levelCount = level + 1;
    }
    // A mesh of its own for the shadow passes (E82): a file's, or one of the
    // two the library makes, once it is read and has a box. A name the
    // project has no file for is none, said once by the AssetService, and
    // never the cube a missing mesh is drawn as.
    if (group.isDrawable && RasterDebug().shadowMeshes && !render.shadowMeshName.empty() &&
        !IsMadeMeshName(render.shadowMeshName))
    {
        const std::string& name = render.shadowMeshName;
        const bool isLibraryMesh = name == "cube.obj" || name == "cube" || name == "sphere.obj" || name == "sphere";
        const Mesh* shadow =
            isLibraryMesh ? &meshLibrary.ForName(name) : Contexts::Get<AssetService>()->MeshForName(name);
        if (shadow != nullptr && shadow->hasBounds && shadow->indexCount > 0)
        {
            group.shadowMesh.mesh = shadow;
            group.shadowMinimum = shadow->boundsMin;
            group.shadowMaximum = shadow->boundsMax;
            group.boxMinimum = glm::min(group.boxMinimum, shadow->boundsMin);
            group.boxMaximum = glm::max(group.boxMaximum, shadow->boundsMax);
        }
    }
    // A copy is culled by the sphere round its box, which every mesh needs.
    group.canInstance = canInstance && group.isDrawable && hasEveryBox;
    return group;
}

int SceneRenderer::ObjectGroupFor(const MeshRendererComponent& render, const GeneratedMeshComponent* own)
{
    // A mesh of the object's own is drawn by it alone: its group is its own.
    bool hasOwnMesh = render.meshName == GeneratedMeshName;
    for (const MeshLod& lod : render.lods)
    {
        hasOwnMesh = hasOwnMesh || lod.mesh == GeneratedMeshName;
    }
    if (hasOwnMesh)
    {
        return MakeObjectGroup(render, own);
    }

    // Objects of one kind are mostly made one after another, so the last
    // object's group is asked first, and the hash only after.
    if (lastObjectGroup >= 0 && IsSameLook(*objectGroups[static_cast<size_t>(lastObjectGroup)].meshRenderer, render))
    {
        return lastObjectGroup;
    }
    size_t hash = LookHash(render);
    auto found = objectGroupOfHash.find(hash);
    int first = (found != objectGroupOfHash.end()) ? found->second : -1;
    for (int index = first; index >= 0; index = objectGroups[static_cast<size_t>(index)].nextWithSameHash)
    {
        if (IsSameLook(*objectGroups[static_cast<size_t>(index)].meshRenderer, render))
        {
            lastObjectGroup = index;
            return index;
        }
    }
    int made = MakeObjectGroup(render, own);
    objectGroups[static_cast<size_t>(made)].nextWithSameHash = first;
    objectGroupOfHash[hash] = made;
    lastObjectGroup = made;
    return made;
}

void SceneRenderer::PlaceObjects(const glm::vec3& cameraEye, float& lowest, float& highest)
{
    objectGroups.clear();
    objectGroupOfHash.clear();
    objectCopies.clear();
    lastObjectGroup = -1;
    RasterObjectCounts& counts = LastRasterObjects();
    counts = RasterObjectCounts();
    counts.poseMilliseconds = lastPoseMilliseconds;
    for (auto& skinned : skinnedObjects)
    {
        skinned.second.isHeld = false;
    }
    const RasterDebugSettings& debug = RasterDebug();

    // A lone object's caster: its matrix, and the sphere round the box of the
    // mesh it is drawn with, in the world.
    auto loneCaster = [this](const ObjectGroup& group, int level, const glm::mat4& model, float largestScale)
    {
        // Its shadow mesh in place of its own (E82), where it names one.
        const bool castsShadowMesh = level == 0 && group.shadowMesh.mesh != nullptr;
        const glm::vec3& boxMinimum = castsShadowMesh ? group.shadowMinimum : group.levelMinimum[level];
        const glm::vec3& boxMaximum = castsShadowMesh ? group.shadowMaximum : group.levelMaximum[level];
        glm::vec4 sphere(glm::vec3(model * glm::vec4(0.5f * (boxMinimum + boxMaximum), 1.0f)),
                         0.5f * glm::length(boxMaximum - boxMinimum) * largestScale);
        if (castsShadowMesh)
        {
            return ShadowCaster{group.shadowMesh.mesh, nullptr, model, sphere};
        }
        return ShadowCaster{group.meshes[level].mesh, group.made[level], model, sphere};
    };

    entt::registry& registry = scene.GetRegistry();
    auto objects = registry.view<TransformComponent, MeshRendererComponent>();
    // An object's colour, read once for the objects after it in the same one.
    const std::string* lastColorHex = nullptr;
    glm::vec3 lastTint(1.0f);
    for (entt::entity entity : objects)
    {
        unsigned int slot = static_cast<unsigned int>(entt::to_entity(entity));
        if (slot >= placedObjects.size())
        {
            placedObjects.resize(static_cast<size_t>(slot) + 1);
        }
        placedObjects[slot] = PlacedObject();
        // A heightfield casts its nodes (PlaceHeightfields), not the mesh,
        // and the colour pass draws them.
        if (registry.all_of<HeightfieldComponent>(entity))
        {
            continue;
        }
        const TransformComponent& transform = objects.get<TransformComponent>(entity);
        const MeshRendererComponent& render = objects.get<MeshRendererComponent>(entity);
        // Posed by its Animator: alone, in its own skin of its pose.
        const AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);
        if (animator != nullptr && animator->state != nullptr && debug.skinning &&
            PlacePosedObject(slot, transform, render, *animator->state, cameraEye, lowest, highest))
        {
            continue;
        }
        int groupIndex = ObjectGroupFor(render, registry.try_get<GeneratedMeshComponent>(entity));
        ObjectGroup& group = objectGroups[static_cast<size_t>(groupIndex)];
        if (!group.isDrawable)
        {
            placedObjects[slot].way = PlacedObject::Way::Hidden;
            counts.hidden++;
            continue;
        }

        // How far it is from the camera, from the middle of the box any of
        // its meshes fills: what picks its mesh, and whether it is drawn at
        // all (one past its draw distance is not, nor cast, nor counted
        // towards the shadow's heights, as a particle past it is not).
        glm::mat4 model = EntityModel(transform);
        float largestScale = std::max(glm::length(glm::vec3(model[0])),
                                      std::max(glm::length(glm::vec3(model[1])), glm::length(glm::vec3(model[2]))));
        glm::vec3 centre = glm::vec3(model * glm::vec4(0.5f * (group.boxMinimum + group.boxMaximum), 1.0f));
        float radius = 0.5f * glm::length(group.boxMaximum - group.boxMinimum) * largestScale;
        float distance = glm::length(centre - cameraEye);
        if (render.drawDistance > 0.0f && distance - radius > render.drawDistance)
        {
            placedObjects[slot].way = PlacedObject::Way::Hidden;
            counts.hidden++;
            continue;
        }
        int level = 0;
        while (level + 1 < group.levelCount && distance >= group.fromDistance[level + 1])
        {
            level++;
        }

        // Everything drawn counts towards the heights everything that can take
        // a shadow lies between, what is seen through too: its nearest mesh's
        // box's lowest and highest world heights, a term an axis.
        if (group.hasNearestBox)
        {
            float bottom = model[3][1];
            float top = model[3][1];
            for (int axis = 0; axis < 3; ++axis)
            {
                float low = model[axis][1] * group.levelMinimum[0][axis];
                float high = model[axis][1] * group.levelMaximum[0][axis];
                bottom += std::min(low, high);
                top += std::max(low, high);
            }
            lowest = std::min(lowest, bottom);
            highest = std::max(highest, top);
        }

        // One of a group drawn together, once the group is known to be more
        // than one. A ground layer is laid on its own mesh's faces alone.
        if (group.canInstance && !registry.all_of<GroundLayerComponent>(entity) &&
            (!decals.HasObjectSurfaces() || decals.SurfaceOf(entity) == SceneDecals::NoSurface))
        {
            if (lastColorHex == nullptr || *lastColorHex != render.colorHex)
            {
                lastTint = glm::vec3(HexToColor(render.colorHex));
                lastColorHex = &render.colorHex;
            }
            ObjectCopy copy;
            copy.slot = slot;
            copy.group = groupIndex;
            copy.copy.model = model;
            copy.copy.sphere = glm::vec4(centre, radius);
            copy.copy.tint = lastTint;
            copy.copy.level = level;
            objectCopies.push_back(copy);
            group.instancedCount++;
            group.copiesAtLevel[level]++;
            continue;
        }

        // Alone. It casts if it is opaque: glass lets the sun through, and a
        // shadow as dark as a wall's under a pane of it would say it was a
        // wall, though it takes one.
        placedObjects[slot].way = PlacedObject::Way::Alone;
        placedObjects[slot].mesh = group.meshes[level].mesh;
        placedObjects[slot].generated = group.made[level];
        placedObjects[slot].shadowMesh = (level == 0) ? group.shadowMesh.mesh : nullptr;
        counts.alone++;
        counts.atLevel[level]++;
        if (render.castsShadows && !(render.opacity < 1.0f || render.transmission > 0.0f))
        {
            opaqueCasters.push_back(loneCaster(group, level, model, largestScale));
        }
    }

    // Each group of two or more is a placed batch, its copies together a
    // level at a time after the batches' own, so a pass draws a level in one
    // call; one of one is drawn alone after all.
    size_t nextCopy = placedCopies.size();
    for (ObjectGroup& group : objectGroups)
    {
        if (group.instancedCount < 2)
        {
            continue;
        }
        PlacedBatch placed;
        placed.meshRenderer = group.meshRenderer;
        placed.color = glm::vec4(1.0f);
        placed.castsShadows = group.meshRenderer->castsShadows;
        placed.shadowMesh = group.shadowMesh;
        placed.levelCount = group.levelCount;
        for (int level = 0; level < group.levelCount; ++level)
        {
            placed.meshes[level] = group.meshes[level];
            placed.firstCopy[level] = nextCopy;
            placed.copyCount[level] = group.copiesAtLevel[level];
            group.nextCopyAt[level] = nextCopy;
            nextCopy += group.copiesAtLevel[level];
        }
        placedBatches.push_back(placed);
    }
    placedCopies.resize(nextCopy);
    for (const ObjectCopy& copy : objectCopies)
    {
        ObjectGroup& group = objectGroups[static_cast<size_t>(copy.group)];
        PlacedObject& placed = placedObjects[copy.slot];
        int level = copy.copy.level;
        if (group.instancedCount >= 2)
        {
            placedCopies[group.nextCopyAt[level]++] = copy.copy;
            placed.way = PlacedObject::Way::Instanced;
            counts.instanced++;
            counts.atLevel[level]++;
            continue;
        }
        placed.way = PlacedObject::Way::Alone;
        placed.mesh = group.meshes[level].mesh;
        placed.generated = group.made[level];
        placed.shadowMesh = (level == 0) ? group.shadowMesh.mesh : nullptr;
        counts.alone++;
        counts.atLevel[level]++;
        if (group.meshRenderer->castsShadows)
        {
            float largestScale =
                std::max(glm::length(glm::vec3(copy.copy.model[0])),
                         std::max(glm::length(glm::vec3(copy.copy.model[1])), glm::length(glm::vec3(copy.copy.model[2]))));
            opaqueCasters.push_back(loneCaster(group, level, copy.copy.model, largestScale));
        }
    }
    for (const ObjectGroup& group : objectGroups)
    {
        counts.instancedGroups += (group.instancedCount >= 2) ? 1 : 0;
    }

    // A posed object no longer placed (gone, past its draw distance, its
    // Animator taken off) gives its skin back.
    for (auto skinned = skinnedObjects.begin(); skinned != skinnedObjects.end();)
    {
        if (skinned->second.isHeld)
        {
            ++skinned;
            continue;
        }
        SkinningPass::ReleaseTarget(skinned->second.mesh);
        skinned = skinnedObjects.erase(skinned);
    }
}

bool SceneRenderer::PlacePosedObject(unsigned int slot, const TransformComponent& transform,
                                     const MeshRendererComponent& render, const AnimatorState& state,
                                     const glm::vec3& cameraEye, float& lowest, float& highest)
{
    // The mesh its pose was worked out for, and the box the pose fills.
    const Mesh& source = meshLibrary.ForName(render.meshName);
    glm::vec3 boxMinimum(0.0f);
    glm::vec3 boxMaximum(0.0f);
    if (state.Rig() == nullptr || source.rig != state.Rig() || !state.PoseBox(boxMinimum, boxMaximum))
    {
        return false;
    }

    RasterObjectCounts& counts = LastRasterObjects();
    glm::mat4 model = EntityModel(transform);
    float largestScale = std::max(glm::length(glm::vec3(model[0])),
                                  std::max(glm::length(glm::vec3(model[1])), glm::length(glm::vec3(model[2]))));
    glm::vec3 centre = glm::vec3(model * glm::vec4(0.5f * (boxMinimum + boxMaximum), 1.0f));
    float radius = 0.5f * glm::length(boxMaximum - boxMinimum) * largestScale;
    if (render.drawDistance > 0.0f && glm::length(centre - cameraEye) - radius > render.drawDistance)
    {
        placedObjects[slot].way = PlacedObject::Way::Hidden;
        counts.hidden++;
        return true;
    }

    SkinnedObject& skinned = skinnedObjects[state.Id()];
    skinned.isHeld = true;
    if (skinned.poseVersion != state.PoseVersion() || skinned.source != &source || skinned.rig != state.Rig() ||
        skinned.mesh.vao == 0)
    {
        std::chrono::steady_clock::time_point skinStart = std::chrono::steady_clock::now();
        if (!skinningPass.Skin(source, state.PaletteMatrices(), state.PaletteTints(), skinned.mesh))
        {
            skinned.isHeld = false;
            return false;
        }
        counts.skinMilliseconds +=
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - skinStart).count();
        RasterDebugSettings& debug = RasterDebug();
        float positionDifference = 0.0f;
        float normalDifference = 0.0f;
        if (debug.checkSkinning &&
            SkinningPass::CompareWithCpu(source, state.PaletteMatrices(), skinned.mesh, positionDifference,
                                         normalDifference))
        {
            debug.checkSkinning = false;
            LogService::Log("[SkinningPass] The GPU's skin of " + render.meshName + " against the CPU's: " +
                            std::to_string(source.vertexCount) + " vertices, largest differences " +
                            std::to_string(positionDifference) + " in position and " +
                            std::to_string(normalDifference) + " in the normal.");
        }
        if (skinned.source != &source || skinned.rig != state.Rig())
        {
            skinned.mesh.sections = source.sections;
            skinned.mesh.materials = source.materials;
        }
        skinned.source = &source;
        skinned.rig = state.Rig();
        skinned.poseVersion = state.PoseVersion();
        counts.skinned++;
        counts.skinnedVertices += source.vertexCount;
    }
    skinned.mesh.hasBounds = true;
    skinned.mesh.boundsMin = boxMinimum;
    skinned.mesh.boundsMax = boxMaximum;

    // The heights everything that can take a shadow lies between, as a
    // group's nearest mesh widens them.
    float bottom = model[3][1];
    float top = model[3][1];
    for (int axis = 0; axis < 3; ++axis)
    {
        float low = model[axis][1] * boxMinimum[axis];
        float high = model[axis][1] * boxMaximum[axis];
        bottom += std::min(low, high);
        top += std::max(low, high);
    }
    lowest = std::min(lowest, bottom);
    highest = std::max(highest, top);

    placedObjects[slot].way = PlacedObject::Way::Alone;
    placedObjects[slot].mesh = &skinned.mesh;
    placedObjects[slot].generated = nullptr;
    counts.alone++;
    counts.atLevel[0]++;
    counts.posed++;
    counts.posedJoints += static_cast<int>(state.Rig()->joints.size());
    counts.reaches += static_cast<int>(state.Reaches().size());
    counts.writes += static_cast<int>(state.Writes().size());
    if (render.castsShadows && !(render.opacity < 1.0f || render.transmission > 0.0f))
    {
        opaqueCasters.push_back(ShadowCaster{&skinned.mesh, nullptr, model, glm::vec4(centre, radius)});
    }
    return true;
}

const GhostText::Font* SceneRenderer::FontFor(const std::string& fontName)
{
    AssetService* assets = Contexts::Get<AssetService>();
    const GhostText::Font* font = fontName.empty() ? nullptr : assets->FontForName(fontName);
    return (font != nullptr) ? font : assets->FontForName(std::string());
}

// A TextRenderer's spacing as its line is laid out (game-ui.md M6).
static GhostText::TextSpacing SpacingOf(const TextRendererComponent& text)
{
    GhostText::TextSpacing spacing;
    spacing.letterSpacingEms = text.letterSpacing;
    spacing.tabularFigures = text.tabularFigures;
    return spacing;
}

float SceneRenderer::MeasureText(const TextRendererComponent& text)
{
    const GhostText::Font* font = FontFor(text.font);
    if (font == nullptr)
    {
        return 0.0f;
    }
    return GhostText::TextLayout::Width(*font, text.text, SpacingOf(text));
}

bool SceneRenderer::MeshBox(const std::string& meshName, glm::vec3& outMinimum, glm::vec3& outMaximum)
{
    const Mesh& mesh = meshLibrary.ForName(meshName);
    if (!mesh.hasBounds)
    {
        return false;
    }
    outMinimum = mesh.boundsMin;
    outMaximum = mesh.boundsMax;
    return true;
}

bool SceneRenderer::BuildTextMesh(const TextRendererComponent& text, GLuint& outAtlasTexture)
{
    const GhostText::Font* font = FontFor(text.font);
    if (font == nullptr)
    {
        return false;
    }
    std::unique_ptr<GhostText::GlyphAtlas>& glyphAtlas = glyphAtlases[font];
    if (glyphAtlas == nullptr)
    {
        glyphAtlas = std::make_unique<GhostText::GlyphAtlas>(*font);
    }

    GhostText::LaidLine line =
        GhostText::TextLayout::Lay(*font, text.text, GhostText::TextLayout::AlignNamed(text.align), SpacingOf(text));
    std::vector<int> glyphs;
    glyphs.reserve(line.glyphs.size());
    for (const GhostText::LaidGlyph& laid : line.glyphs)
    {
        glyphs.push_back(laid.glyph);
    }
    glyphAtlas->EnsureCells(glyphs);
    if (glyphAtlas->HasOverflowed() && !hasReportedFullAtlas)
    {
        hasReportedFullAtlas = true;
        LogService::Error("[SceneRenderer] The glyph atlas is full at " + std::to_string(glyphAtlas->Size()) +
                          " across; glyphs past it are not drawn.");
    }
    outAtlasTexture = glyphAtlas->Texture();

    // Four corners and two triangles a glyph, in line units: the model
    // matrix's uniform scale is the text's size.
    std::vector<MeshVertex> vertices;
    std::vector<unsigned int> indices;
    for (const GhostText::LaidGlyph& laid : line.glyphs)
    {
        const GhostText::GlyphCell& cell = glyphAtlas->Cell(laid.glyph);
        if (cell.isEmpty)
        {
            continue;
        }
        GhostText::GlyphQuad quad = GhostText::TextLayout::QuadOf(line, laid, cell);
        unsigned int first = static_cast<unsigned int>(vertices.size());
        glm::vec3 normal(0.0f, 0.0f, 1.0f);
        vertices.push_back({glm::vec3(quad.left, quad.bottom, 0.0f), normal, glm::vec2(quad.uLeft, quad.vBottom)});
        vertices.push_back({glm::vec3(quad.right, quad.bottom, 0.0f), normal, glm::vec2(quad.uRight, quad.vBottom)});
        vertices.push_back({glm::vec3(quad.right, quad.top, 0.0f), normal, glm::vec2(quad.uRight, quad.vTop)});
        vertices.push_back({glm::vec3(quad.left, quad.top, 0.0f), normal, glm::vec2(quad.uLeft, quad.vTop)});
        for (unsigned int corner : {0u, 1u, 2u, 0u, 2u, 3u})
        {
            indices.push_back(first + corner);
        }
    }
    if (indices.empty())
    {
        return false;
    }
    textMesh.Upload(vertices, indices);
    return true;
}

const DynamicMesh& SceneRenderer::GeneratedMeshFor(const GeneratedMeshComponent& generated)
{
    CachedGeneratedMesh& cached = generatedMeshCache[generated.version];
    if (cached.mesh.IsEmpty())
    {
        // A mesh whose sections differ in colour alone, each vertex in one
        // colour and the sections covering every index once, carries its
        // colours a vertex, so the screen pass draws it whole (M6c).
        const GeneratedMesh& made = *generated.mesh;
        std::vector<glm::vec3> colors;
        bool isWhole = !made.sections.empty() && made.materials.empty();
        if (isWhole)
        {
            colors.assign(made.vertices.size(), glm::vec3(-1.0f));
            std::vector<const GeneratedMeshSection*> ordered;
            for (const GeneratedMeshSection& section : made.sections)
            {
                ordered.push_back(&section);
            }
            std::sort(ordered.begin(), ordered.end(), [](const GeneratedMeshSection* first, const GeneratedMeshSection* second)
            {
                return first->firstIndex < second->firstIndex;
            });
            size_t covered = 0;
            for (const GeneratedMeshSection* section : ordered)
            {
                if (section->firstIndex != covered ||
                    static_cast<size_t>(section->firstIndex) + section->indexCount > made.indices.size())
                {
                    isWhole = false;
                    break;
                }
                glm::vec3 linear = DecodeSrgb(section->color);
                for (size_t index = section->firstIndex; index < section->firstIndex + section->indexCount; ++index)
                {
                    unsigned int vertex = made.indices[index];
                    if (vertex >= colors.size() || (colors[vertex].x >= 0.0f && colors[vertex] != linear))
                    {
                        isWhole = false;
                        break;
                    }
                    colors[vertex] = linear;
                }
                if (!isWhole)
                {
                    break;
                }
                covered += section->indexCount;
            }
            isWhole = isWhole && covered == made.indices.size();
        }
        if (isWhole)
        {
            for (glm::vec3& color : colors)
            {
                color = glm::max(color, glm::vec3(0.0f));
            }
            cached.mesh.Upload(made.vertices, made.indices, colors);
        }
        else
        {
            cached.mesh.Upload(made.vertices, made.indices);
        }
    }
    return cached.mesh;
}

void SceneRenderer::ReleaseUnheldGeneratedMeshes()
{
    // Held is not drawn: a mesh the view leaves out this frame is still its
    // entity's, and is drawn again as soon as it is seen.
    auto held = scene.GetRegistry().view<GeneratedMeshComponent>();
    for (entt::entity entity : held)
    {
        auto cached = generatedMeshCache.find(held.get<GeneratedMeshComponent>(entity).version);
        if (cached != generatedMeshCache.end())
        {
            cached->second.isHeld = true;
        }
    }
    // A shared mesh only a lod names is on no entity (scene-objects.md M3).
    for (const auto& shared : scene.SharedMeshes())
    {
        auto cached = generatedMeshCache.find(shared.second.version);
        if (cached != generatedMeshCache.end())
        {
            cached->second.isHeld = true;
        }
    }
    for (auto cached = generatedMeshCache.begin(); cached != generatedMeshCache.end();)
    {
        if (!cached->second.isHeld)
        {
            cached->second.mesh.Release();
            cached = generatedMeshCache.erase(cached);
            continue;
        }
        cached->second.isHeld = false;
        ++cached;
    }
}

void SceneRenderer::UpdateGroundLayers(const glm::vec3& cameraEye)
{
    for (auto& cached : groundLayerCache)
    {
        cached.second.isCarried = false;
    }
    // The lines' window is laid round the camera (E55).
    groundLinesEye = cameraEye;
    groundOutline.reset();

    entt::registry& registry = scene.GetRegistry();
    auto carriers = registry.view<GroundLayerComponent>();
    for (entt::entity entity : carriers)
    {
        const GroundLayerComponent& carried = carriers.get<GroundLayerComponent>(entity);
        if (carried.layer == nullptr)
        {
            continue;
        }
        GroundLayer& layer = *carried.layer;
        if (!groundOutline.has_value() && layer.HasOutline())
        {
            groundOutline = layer.Outline();
        }
        // The chunks nearest the camera keep their texels (E3c).
        layer.FocusOn(cameraEye.x, cameraEye.z);
        // Taken whether or not there is a copy yet, so a new copy, which is
        // made whole, never sees them twice.
        std::vector<GroundLayer::Change> changes = layer.TakeChanges();
        std::vector<GroundLayer::Change> markChanges = layer.TakeMarkChanges();
        auto found = groundLayerCache.find(layer.Id());
        // A look that changed how its texels are sent (GroundLayer::SetLook,
        // a round edge's straightened) makes its copy again, whole.
        if (found != groundLayerCache.end() && found->second.copyVersion != layer.CopyVersion())
        {
            ReleaseGroundLayer(found->second);
            groundLayerCache.erase(found);
            found = groundLayerCache.end();
        }
        if (found == groundLayerCache.end())
        {
            CachedGroundLayer& made = groundLayerCache[layer.Id()];
            MakeGroundLayer(layer, made);
            made.copyVersion = layer.CopyVersion();
            made.isCarried = true;
            continue;
        }
        found->second.isCarried = true;
        RasterWorkTotals& work = RasterWork();
        {
            RasterWorkTimer timer(work.groundLayerTexelMicroseconds);
            for (const GroundLayer::Change& change : changes)
            {
                work.groundLayerChunks++;
                for (const GroundLayerRectangle& rectangle : change.rectangles)
                {
                    work.groundLayerTexels += static_cast<long long>(rectangle.maxX - rectangle.minX + 1) *
                                              (rectangle.maxZ - rectangle.minZ + 1);
                }
                UpdateGroundLayerChunk(layer, found->second, change.chunkIndex, change.rectangles);
            }
        }
        {
            RasterWorkTimer timer(work.groundLayerMarkMicroseconds);
            for (const GroundLayer::Change& change : markChanges)
            {
                work.groundLayerMarkChunks++;
                for (const GroundLayerRectangle& rectangle : change.rectangles)
                {
                    work.groundLayerMarkTexels += static_cast<long long>(rectangle.maxX - rectangle.minX + 1) *
                                                  (rectangle.maxZ - rectangle.minZ + 1);
                }
                UpdateGroundLayerMarks(layer, found->second, change.chunkIndex, change.rectangles);
            }
        }
    }

    // A layer nothing carries any longer was replaced or cleared, or its
    // object went: its copy goes with it.
    for (auto cached = groundLayerCache.begin(); cached != groundLayerCache.end();)
    {
        if (!cached->second.isCarried)
        {
            ReleaseGroundLayer(cached->second);
            cached = groundLayerCache.erase(cached);
            continue;
        }
        ++cached;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

void SceneRenderer::MakeGroundLayer(const GroundLayer& layer, CachedGroundLayer& cached)
{
    const GroundLayerSpec& spec = layer.Spec();
    const int chunkCount = layer.ChunkCount();
    const int slotCount = std::max(1, std::min(spec.residentChunks, chunkCount));
    cached.slotOfChunk.assign(static_cast<size_t>(chunkCount), -1);
    cached.freeSlots.clear();
    // Taken from the back, so the first chunk gets slot 0.
    for (int slot = slotCount - 1; slot >= 0; slot--)
    {
        cached.freeSlots.push_back(slot);
    }

    glGenTextures(1, &cached.texelArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, cached.texelArray);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, spec.texelsPerChunkSide, spec.texelsPerChunkSide, slotCount, 0,
                 GL_RED, GL_UNSIGNED_BYTE, nullptr);

    // Every chunk's coverage at once, laid as the chunks lie.
    const int cells = spec.coverageTexelsPerChunkSide;
    const int coverageWidth = spec.chunksX * cells;
    const int coverageHeight = spec.chunksZ * cells;
    std::vector<std::uint8_t> coverage(static_cast<size_t>(coverageWidth) * static_cast<size_t>(coverageHeight), 255);
    for (int chunkIndex = 0; chunkIndex < chunkCount; chunkIndex++)
    {
        GroundLayerChunkState state = layer.StateOf(chunkIndex);
        if (state == GroundLayerChunkState::Full)
        {
            continue;
        }
        const std::uint8_t* own = layer.CoverageOf(chunkIndex);
        int firstColumn = (chunkIndex % spec.chunksX) * cells;
        int firstRow = (chunkIndex / spec.chunksX) * cells;
        for (int row = 0; row < cells; row++)
        {
            std::uint8_t* line = coverage.data() + static_cast<size_t>(firstRow + row) * static_cast<size_t>(coverageWidth) +
                                 static_cast<size_t>(firstColumn);
            if (own == nullptr)
            {
                std::memset(line, 0, static_cast<size_t>(cells));
            }
            else
            {
                std::memcpy(line, own + static_cast<size_t>(row) * static_cast<size_t>(cells), static_cast<size_t>(cells));
            }
        }
    }
    glGenTextures(1, &cached.coverageTexture);
    glBindTexture(GL_TEXTURE_2D, cached.coverageTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, coverageWidth, coverageHeight, 0, GL_RED, GL_UNSIGNED_BYTE, coverage.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    // Every chunk's entry at once, each Partial one's texels whole when it
    // keeps them. Its marks' entry beside it is none until
    // MakeGroundLayerMarks says otherwise.
    cached.chunkEntries.assign(static_cast<size_t>(chunkCount) * 2, 0);
    GroundLayerRectangle whole;
    whole.maxX = spec.texelsPerChunkSide - 1;
    whole.maxZ = spec.texelsPerChunkSide - 1;
    for (int chunkIndex = 0; chunkIndex < chunkCount; chunkIndex++)
    {
        GroundLayerChunkState state = layer.StateOf(chunkIndex);
        if (state == GroundLayerChunkState::Bare)
        {
            cached.chunkEntries[2 * static_cast<size_t>(chunkIndex)] = 1;
        }
        else if (state == GroundLayerChunkState::Partial && layer.TexelsOf(chunkIndex) != nullptr &&
                 !cached.freeSlots.empty())
        {
            int slot = cached.freeSlots.back();
            cached.freeSlots.pop_back();
            cached.slotOfChunk[static_cast<size_t>(chunkIndex)] = slot;
            cached.chunkEntries[2 * static_cast<size_t>(chunkIndex)] = static_cast<GLushort>(slot + 2);
            UploadGroundLayerTexels(layer, chunkIndex, cached.texelArray, slot, whole);
        }
        else if (state == GroundLayerChunkState::Partial)
        {
            cached.chunkEntries[2 * static_cast<size_t>(chunkIndex)] = kGroundLayerCoverageEntry;
        }
    }

    // Its marks' entries beside those, before the one texture is made of
    // the two (E58).
    if (layer.HasMarks())
    {
        MakeGroundLayerMarks(layer, cached);
    }

    glGenTextures(1, &cached.chunkTexture);
    glBindTexture(GL_TEXTURE_2D, cached.chunkTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16UI, spec.chunksX, spec.chunksZ, 0, GL_RG_INTEGER, GL_UNSIGNED_SHORT,
                 cached.chunkEntries.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void SceneRenderer::MakeGroundLayerMarks(const GroundLayer& layer, CachedGroundLayer& cached)
{
    const GroundLayerSpec& spec = layer.Spec();
    const int chunkCount = layer.ChunkCount();
    const int slotCount = std::max(1, std::min(spec.residentMarkChunks, chunkCount));
    cached.markSlotOfChunk.assign(static_cast<size_t>(chunkCount), -1);
    cached.freeMarkSlots.clear();
    for (int slot = slotCount - 1; slot >= 0; slot--)
    {
        cached.freeMarkSlots.push_back(slot);
    }

    glGenTextures(1, &cached.markArray);
    glBindTexture(GL_TEXTURE_2D_ARRAY, cached.markArray);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    const bool isPressed = layer.HasPressedMarks();
    const bool isFour = layer.HasFreshMarks() || layer.HasMarkDepths();
    // Pressed, signed (E91): a mark pressed down or raised, and filtered
    // between the two through flat. With how fresh each is or how deep it was
    // dug, four: every texture unit the object program has is taken, so
    // neither is a texture of its own.
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, isFour ? GL_RGBA8_SNORM : (isPressed ? GL_RG8_SNORM : GL_R8),
                 spec.markTexelsPerChunkSide, spec.markTexelsPerChunkSide, slotCount, 0,
                 isFour ? GL_RGBA : (isPressed ? GL_RG : GL_RED), (isFour || isPressed) ? GL_BYTE : GL_UNSIGNED_BYTE,
                 nullptr);

    // Every chunk's marks' entry at once, each marked or pressed one's marks
    // whole: beside its texels' entry, in the one texture MakeGroundLayer
    // makes of the two once these are in (E58).
    GroundLayerRectangle whole;
    whole.maxX = spec.markTexelsPerChunkSide - 1;
    whole.maxZ = spec.markTexelsPerChunkSide - 1;
    for (int chunkIndex = 0; chunkIndex < chunkCount; chunkIndex++)
    {
        if ((layer.MarksOf(chunkIndex) == nullptr && layer.PressedMarksOf(chunkIndex) == nullptr) ||
            cached.freeMarkSlots.empty())
        {
            continue;
        }
        int slot = cached.freeMarkSlots.back();
        cached.freeMarkSlots.pop_back();
        cached.markSlotOfChunk[static_cast<size_t>(chunkIndex)] = slot;
        cached.chunkEntries[2 * static_cast<size_t>(chunkIndex) + 1] = static_cast<GLushort>(slot + 1);
        UploadGroundLayerMarks(layer, chunkIndex, cached.markArray, slot, whole);
    }
}

void SceneRenderer::UpdateGroundLayerMarks(const GroundLayer& layer, CachedGroundLayer& cached, int chunkIndex,
                                           const std::vector<GroundLayerRectangle>& rectangles)
{
    if (chunkIndex < 0 || chunkIndex >= static_cast<int>(cached.markSlotOfChunk.size()))
    {
        return;
    }
    int& slot = cached.markSlotOfChunk[static_cast<size_t>(chunkIndex)];
    GLushort entry = 0;
    if (layer.MarksOf(chunkIndex) == nullptr && layer.PressedMarksOf(chunkIndex) == nullptr)
    {
        if (slot >= 0)
        {
            cached.freeMarkSlots.push_back(slot);
            slot = -1;
        }
    }
    else
    {
        // A chunk the layer chose was let go of first, so a slot is free;
        // should none be, the chunk is drawn unmarked.
        bool isWhole = false;
        if (slot < 0 && !cached.freeMarkSlots.empty())
        {
            slot = cached.freeMarkSlots.back();
            cached.freeMarkSlots.pop_back();
            isWhole = true;
        }
        if (slot >= 0)
        {
            if (isWhole)
            {
                GroundLayerRectangle whole;
                whole.maxX = layer.Spec().markTexelsPerChunkSide - 1;
                whole.maxZ = layer.Spec().markTexelsPerChunkSide - 1;
                UploadGroundLayerMarks(layer, chunkIndex, cached.markArray, slot, whole);
            }
            else
            {
                for (const GroundLayerRectangle& rectangle : rectangles)
                {
                    UploadGroundLayerMarks(layer, chunkIndex, cached.markArray, slot, rectangle);
                }
            }
            entry = static_cast<GLushort>(slot + 1);
        }
    }
    // The chunk's marks' entry, sent with its texels' entry beside it, as
    // the one texture holds the two (E58).
    cached.chunkEntries[2 * static_cast<size_t>(chunkIndex) + 1] = entry;
    const int chunksX = layer.Spec().chunksX;
    glBindTexture(GL_TEXTURE_2D, cached.chunkTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, chunkIndex % chunksX, chunkIndex / chunksX, 1, 1, GL_RG_INTEGER,
                    GL_UNSIGNED_SHORT, &cached.chunkEntries[2 * static_cast<size_t>(chunkIndex)]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void SceneRenderer::UploadGroundLayerMarks(const GroundLayer& layer, int chunkIndex, GLuint markArray, int slot,
                                           const GroundLayerRectangle& rectangle)
{
    const std::uint8_t* marks = layer.MarksOf(chunkIndex);
    const int side = layer.Spec().markTexelsPerChunkSide;
    const bool isFour = layer.HasFreshMarks() || layer.HasMarkDepths();
    if (layer.HasPressedMarks() || isFour)
    {
        // Each mark and how deep it is pressed side by side (E19e), and how
        // fresh it is and how deep it was dug where the layer keeps either,
        // none of any where the chunk keeps no grid of it: an R channel alone
        // would clear those beside it.
        const int width = rectangle.maxX - rectangle.minX + 1;
        const int height = rectangle.maxZ - rectangle.minZ + 1;
        // Grown and never shrunk: a Debug build lets a vector's elements go
        // one at a time, 4 ms for a chunk's.
        const std::size_t bytes =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * (isFour ? 4 : 2);
        if (markUpload.size() < bytes)
        {
            markUpload.resize(bytes);
        }
        if (isFour)
        {
            WeaveGroundLayerMarks(marks, layer.PressedMarksOf(chunkIndex), layer.FreshMarksOf(chunkIndex),
                                  layer.MarkDepthsOf(chunkIndex), side, rectangle, markUpload.data());
        }
        else
        {
            PairGroundLayerMarks(marks, layer.PressedMarksOf(chunkIndex), side, rectangle, markUpload.data());
        }
        glBindTexture(GL_TEXTURE_2D_ARRAY, markArray);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, rectangle.minX, rectangle.minZ, slot, width, height, 1,
                        isFour ? GL_RGBA : GL_RG, GL_BYTE, markUpload.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        return;
    }
    if (marks == nullptr)
    {
        return;
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, markArray);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, side);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, rectangle.minX);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, rectangle.minZ);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, rectangle.minX, rectangle.minZ, slot, rectangle.maxX - rectangle.minX + 1,
                    rectangle.maxZ - rectangle.minZ + 1, 1, GL_RED, GL_UNSIGNED_BYTE, marks);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

namespace
{
    // Whether a layer's edge is read round off its texels (E57), which are
    // then sent straightened.
    bool HasRoundEdge(const GroundLayerSpec& spec)
    {
        return spec.lipMetres > 0.0f && spec.standsOnLevelGround;
    }
}

void SceneRenderer::UpdateGroundLayerChunk(const GroundLayer& layer, CachedGroundLayer& cached, int chunkIndex,
                                           const std::vector<GroundLayerRectangle>& rectangles)
{
    if (chunkIndex < 0 || chunkIndex >= static_cast<int>(cached.slotOfChunk.size()))
    {
        return;
    }

    int& slot = cached.slotOfChunk[static_cast<size_t>(chunkIndex)];
    GroundLayerChunkState state = layer.StateOf(chunkIndex);
    {
        RasterWorkTimer timer(RasterWork().groundLayerCoverageMicroseconds);
        UploadGroundLayerCoverage(layer, cached.coverageTexture, chunkIndex);
    }
    GLushort entry = 0;
    // Whether all of the chunk changed, as the chunks beside it read it
    // (E57): its state, or whether it keeps its texels.
    bool isChangedWhole = false;
    if (state != GroundLayerChunkState::Partial || layer.TexelsOf(chunkIndex) == nullptr)
    {
        isChangedWhole = true;
        if (slot >= 0)
        {
            cached.freeSlots.push_back(slot);
            slot = -1;
        }
        entry = (state == GroundLayerChunkState::Bare)   ? 1
                : (state == GroundLayerChunkState::Full) ? 0
                                                         : kGroundLayerCoverageEntry;
    }
    else
    {
        bool isWhole = false;
        if (slot < 0)
        {
            // The layer never keeps the texels of more chunks than there are
            // slots, and a chunk it let go of was let go a frame before the
            // game wrote the one chosen in its place. Should none be free,
            // the chunk is drawn from its coverage.
            if (cached.freeSlots.empty())
            {
                entry = kGroundLayerCoverageEntry;
            }
            else
            {
                slot = cached.freeSlots.back();
                cached.freeSlots.pop_back();
                isWhole = true;
            }
        }
        isChangedWhole = isWhole || slot < 0;
        if (slot >= 0)
        {
            if (isWhole)
            {
                GroundLayerRectangle whole;
                whole.maxX = layer.Spec().texelsPerChunkSide - 1;
                whole.maxZ = layer.Spec().texelsPerChunkSide - 1;
                UploadGroundLayerTexels(layer, chunkIndex, cached.texelArray, slot, whole);
            }
            else
            {
                for (const GroundLayerRectangle& rectangle : rectangles)
                {
                    UploadGroundLayerTexels(layer, chunkIndex, cached.texelArray, slot, rectangle);
                }
            }
            entry = static_cast<GLushort>(slot + 2);
        }
    }
    // The texels across the chunk's sides from what changed, straightened
    // again (E57).
    if (HasRoundEdge(layer.Spec()))
    {
        if (isChangedWhole)
        {
            GroundLayerRectangle whole;
            whole.maxX = layer.Spec().texelsPerChunkSide - 1;
            whole.maxZ = layer.Spec().texelsPerChunkSide - 1;
            UploadGroundLayerTexelsBeside(layer, cached, chunkIndex, whole);
        }
        else
        {
            for (const GroundLayerRectangle& rectangle : rectangles)
            {
                UploadGroundLayerTexelsBeside(layer, cached, chunkIndex, rectangle);
            }
        }
    }

    // The chunk's entry, sent with its marks' entry beside it, as the one
    // texture holds the two (E58).
    cached.chunkEntries[2 * static_cast<size_t>(chunkIndex)] = entry;
    const int chunksX = layer.Spec().chunksX;
    glBindTexture(GL_TEXTURE_2D, cached.chunkTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, chunkIndex % chunksX, chunkIndex / chunksX, 1, 1, GL_RG_INTEGER,
                    GL_UNSIGNED_SHORT, &cached.chunkEntries[2 * static_cast<size_t>(chunkIndex)]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void SceneRenderer::UploadGroundLayerTexels(const GroundLayer& layer, int chunkIndex, GLuint texelArray, int slot,
                                            const GroundLayerRectangle& rectangle)
{
    const std::uint8_t* texels = layer.TexelsOf(chunkIndex);
    if (texels == nullptr)
    {
        return;
    }
    const int side = layer.Spec().texelsPerChunkSide;
    if (HasRoundEdge(layer.Spec()))
    {
        // Straightened (E57): a texel that changed changes what the texels
        // along its row and its column are straightened to, as far as a run
        // is followed, so the rectangle goes with that much round it.
        const int reach = GroundLayerStraight::Reach;
        GroundLayerRectangle grown;
        grown.minX = std::max(rectangle.minX - reach, 0);
        grown.minZ = std::max(rectangle.minZ - reach, 0);
        grown.maxX = std::min(rectangle.maxX + reach, side - 1);
        grown.maxZ = std::min(rectangle.maxZ + reach, side - 1);
        UploadGroundLayerStraightTexels(layer, chunkIndex, texelArray, slot, grown);
        return;
    }
    // Read out of the chunk's whole grid in place: only the rectangle goes.
    glBindTexture(GL_TEXTURE_2D_ARRAY, texelArray);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, side);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, rectangle.minX);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, rectangle.minZ);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, rectangle.minX, rectangle.minZ, slot, rectangle.maxX - rectangle.minX + 1,
                    rectangle.maxZ - rectangle.minZ + 1, 1, GL_RED, GL_UNSIGNED_BYTE, texels);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void SceneRenderer::UploadGroundLayerStraightTexels(const GroundLayer& layer, int chunkIndex, GLuint texelArray, int slot,
                                                    const GroundLayerRectangle& rectangle)
{
    // The rectangle and the straightening's reach round it, read across the
    // chunks' edges as the layer has it, and the rectangle of that sent
    // straightened.
    const GroundLayerSpec& spec = layer.Spec();
    const int side = spec.texelsPerChunkSide;
    const int reach = GroundLayerStraight::Reach;
    const int width = rectangle.maxX - rectangle.minX + 1;
    const int height = rectangle.maxZ - rectangle.minZ + 1;
    if (width <= 0 || height <= 0)
    {
        return;
    }
    const int readWidth = width + 2 * reach;
    const int readHeight = height + 2 * reach;
    RasterWorkTotals& work = RasterWork();
    work.groundLayerStraightTexels += static_cast<long long>(width) * height;
    {
        RasterWorkTimer timer(work.groundLayerReadMicroseconds);
        groundLayerRead.resize(static_cast<size_t>(readWidth) * static_cast<size_t>(readHeight));
        layer.ReadTexels((chunkIndex % spec.chunksX) * side + rectangle.minX - reach,
                         (chunkIndex / spec.chunksX) * side + rectangle.minZ - reach, readWidth, readHeight,
                         groundLayerRead.data());
    }
    {
        RasterWorkTimer timer(work.groundLayerStraightenMicroseconds);
        groundLayerStraightened.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
        GroundLayerStraight::Straighten(groundLayerRead.data(), readWidth, readHeight, reach, reach, reach + width - 1,
                                        reach + height - 1, groundLayerStraightened.data());
    }
    RasterWorkTimer timer(work.groundLayerSendMicroseconds);
    glBindTexture(GL_TEXTURE_2D_ARRAY, texelArray);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, rectangle.minX, rectangle.minZ, slot, width, height, 1, GL_RED,
                    GL_UNSIGNED_BYTE, groundLayerStraightened.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void SceneRenderer::UploadGroundLayerTexelsBeside(const GroundLayer& layer, CachedGroundLayer& cached, int chunkIndex,
                                                  const GroundLayerRectangle& rectangle)
{
    // A run of the edge crosses from chunk to chunk: what changed within the
    // straightening's reach of a chunk's side changes what the texels across
    // it are straightened to.
    const GroundLayerSpec& spec = layer.Spec();
    const int side = spec.texelsPerChunkSide;
    const int reach = GroundLayerStraight::Reach;
    if (rectangle.minX >= reach && rectangle.minZ >= reach && rectangle.maxX < side - reach &&
        rectangle.maxZ < side - reach)
    {
        return;
    }
    const int chunkX = chunkIndex % spec.chunksX;
    const int chunkZ = chunkIndex / spec.chunksX;
    for (int besideZ = chunkZ - 1; besideZ <= chunkZ + 1; besideZ++)
    {
        for (int besideX = chunkX - 1; besideX <= chunkX + 1; besideX++)
        {
            if ((besideX == chunkX && besideZ == chunkZ) || besideX < 0 || besideZ < 0 || besideX >= spec.chunksX ||
                besideZ >= spec.chunksZ)
            {
                continue;
            }
            const int beside = besideZ * spec.chunksX + besideX;
            const int slot = cached.slotOfChunk[static_cast<size_t>(beside)];
            if (slot < 0 || layer.TexelsOf(beside) == nullptr)
            {
                continue;
            }
            // The rectangle and its reach, counted from that chunk's corner.
            GroundLayerRectangle strip;
            strip.minX = std::max(rectangle.minX - reach + (chunkX - besideX) * side, 0);
            strip.minZ = std::max(rectangle.minZ - reach + (chunkZ - besideZ) * side, 0);
            strip.maxX = std::min(rectangle.maxX + reach + (chunkX - besideX) * side, side - 1);
            strip.maxZ = std::min(rectangle.maxZ + reach + (chunkZ - besideZ) * side, side - 1);
            if (strip.minX > strip.maxX || strip.minZ > strip.maxZ)
            {
                continue;
            }
            UploadGroundLayerStraightTexels(layer, beside, cached.texelArray, slot, strip);
        }
    }
}

void SceneRenderer::UploadGroundLayerCoverage(const GroundLayer& layer, GLuint coverageTexture, int chunkIndex)
{
    // The chunk's cells, from its coverage or its state.
    const GroundLayerSpec& spec = layer.Spec();
    const int cells = spec.coverageTexelsPerChunkSide;
    const std::uint8_t* own = layer.CoverageOf(chunkIndex);
    std::vector<std::uint8_t> uniform;
    if (own == nullptr)
    {
        uniform.assign(static_cast<size_t>(cells) * static_cast<size_t>(cells),
                       (layer.StateOf(chunkIndex) == GroundLayerChunkState::Bare) ? std::uint8_t(0) : std::uint8_t(255));
        own = uniform.data();
    }
    glBindTexture(GL_TEXTURE_2D, coverageTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, (chunkIndex % spec.chunksX) * cells, (chunkIndex / spec.chunksX) * cells, cells,
                    cells, GL_RED, GL_UNSIGNED_BYTE, own);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

void SceneRenderer::ReleaseGroundLayer(CachedGroundLayer& cached)
{
    if (cached.chunkTexture != 0)
    {
        glDeleteTextures(1, &cached.chunkTexture);
        cached.chunkTexture = 0;
    }
    if (cached.texelArray != 0)
    {
        glDeleteTextures(1, &cached.texelArray);
        cached.texelArray = 0;
    }
    if (cached.coverageTexture != 0)
    {
        glDeleteTextures(1, &cached.coverageTexture);
        cached.coverageTexture = 0;
    }
    if (cached.markArray != 0)
    {
        glDeleteTextures(1, &cached.markArray);
        cached.markArray = 0;
    }
}

void SceneRenderer::UseLayerLight(const GroundLayer& layer, const UntexturedLight* untextured, PuffLight& outLight)
{
    std::optional<GroundLayerSpec> plain;
    if (untextured != nullptr)
    {
        plain = UntexturedLayer(layer.Spec(), RasterDebug().untexturedRelief, untextured->shade);
    }
    const GroundLayerSpec& spec = plain.has_value() ? *plain : layer.Spec();
    const glm::vec3 luminanceOf(0.2126f, 0.7152f, 0.0722f);
    const glm::vec3 shade = DecodeSrgb(spec.shadeColor);
    outLight.layerShadeTint = shade / glm::max(DecodeSrgb(spec.color), glm::vec3(1.0e-3f));
    outLight.layerShadeHue = shade / std::max(glm::dot(shade, luminanceOf), 1.0e-4f);
    // Whole where the layer has a shade at all, and not by its amount: what is
    // left of the ground is lit by the world round it (the sky's cube), red of
    // an evening, which a puff does not read, and by the sky's fill alone that
    // share of a grain was yellower than the sand it lies on. And of a dusk, as
    // a game takes the shade away for the night, whole still under the night's
    // share, which is laid over it.
    const float day = 1.0f - layer.NightShare();
    const float shadeShare = (spec.shadeAmount > 0.0f && day > 0.0f) ? std::min(layer.ShadeShare() / day, 1.0f) : 0.0f;
    outLight.layerShade = glm::vec3(shadeShare, std::clamp(spec.shadeEdge, 0.0f, 1.0f),
                                    std::clamp(spec.shadeSoftness, 0.005f, 2.0f));
    const glm::vec3 night = (untextured != nullptr) ? untextured->level : DecodeSrgb(layer.NightColor());
    outLight.layerNight = glm::vec4(night * (layer.NightBrightness() / std::max(glm::dot(night, luminanceOf), 1.0e-4f)),
                                    layer.NightShare());
}

bool SceneRenderer::UseGroundLayer(const GroundLayer& layer, const UntexturedLight* untextured)
{
    auto found = groundLayerCache.find(layer.Id());
    if (found == groundLayerCache.end())
    {
        return false;
    }

    glActiveTexture(GL_TEXTURE0 + kGroundLayerChunkUnit);
    glBindTexture(GL_TEXTURE_2D, found->second.chunkTexture);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerTexelUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, found->second.texelArray);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerCoverageUnit);
    glBindTexture(GL_TEXTURE_2D, found->second.coverageTexture);
    glActiveTexture(GL_TEXTURE0 + kGroundLayerMarkUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, found->second.markArray);
    glActiveTexture(GL_TEXTURE0);

    std::optional<GroundLayerSpec> plain;
    if (untextured != nullptr)
    {
        plain = UntexturedLayer(layer.Spec(), RasterDebug().untexturedRelief, untextured->shade);
    }
    const GroundLayerSpec& spec = plain.has_value() ? *plain : layer.Spec();
    glUniform1i(groundLayerLocations.hasLayer, 1);
    glUniform2f(groundLayerLocations.origin, spec.originX, spec.originZ);
    glUniform1f(groundLayerLocations.texelMetres, spec.texelMetres);
    glUniform1i(groundLayerLocations.texelsPerChunk, spec.texelsPerChunkSide);
    glUniform2i(groundLayerLocations.chunkCount, spec.chunksX, spec.chunksZ);
    glUniform1f(groundLayerLocations.depth, spec.depthMetres);
    glm::vec3 linear = DecodeSrgb(spec.color);
    glUniform3fv(groundLayerLocations.color, 1, glm::value_ptr(linear));
    glUniform1f(groundLayerLocations.roughness, spec.roughness);
    // Its smallest things as the player's quality has them, whole or none
    // (QualitySettings::groundDetail).
    const float detail = Contexts::Get<WindowService>()->Display().quality.groundDetail ? 1.0f : 0.0f;
    glUniform1f(groundLayerLocations.grain, spec.grain);
    glUniform1f(groundLayerLocations.grainMetres, spec.grainMetres);
    glUniform1f(groundLayerLocations.edgeShade, spec.edgeShade);
    glm::vec2 wind = glm::normalize(spec.rippleWind);
    glUniform1f(groundLayerLocations.rippleHeight, spec.rippleHeightMetres);
    glUniform1f(groundLayerLocations.rippleMetres, spec.rippleMetres);
    glUniform2f(groundLayerLocations.rippleWind, wind.x, wind.y);
    // E34: the spread and the glinting share as cosines, the share being of
    // the facets' cone, whose solid angle goes as 1 - cos.
    float spreadCosine = std::cos(glm::radians(spec.glitterSpreadDegrees));
    glUniform1f(groundLayerLocations.slopeLight, spec.slopeLight);
    // E39: a face's turn from the sun counted as the turn toward it unless the
    // layer says otherwise.
    glUniform1f(groundLayerLocations.shadeSlopeLight, spec.shadeSlopeLight < 0.0f ? spec.slopeLight : spec.shadeSlopeLight);
    glUniform1f(groundLayerLocations.diffuseRoughness, spec.diffuseRoughness);
    const glm::vec3 glowColor = DecodeSrgb(spec.glowColor);
    glUniform1f(groundLayerLocations.glow, spec.glow);
    glUniform3fv(groundLayerLocations.glowColor, 1, glm::value_ptr(glowColor));
    glUniform1f(groundLayerLocations.glowMetres, spec.glowMetres);
    glUniform1f(groundLayerLocations.glowRipples, spec.glow > 0.0f ? spec.glowRipples : 0.0f);
    glUniform1f(groundLayerLocations.sheen, spec.sheen);
    glUniform1f(groundLayerLocations.sheenRoughness, spec.sheenRoughness);
    glUniform1f(groundLayerLocations.glitter, detail * spec.glitter);
    glUniform1f(groundLayerLocations.glitterMetres, spec.glitterMetres);
    glUniform1f(groundLayerLocations.glitterSpread, spreadCosine);
    glUniform1f(groundLayerLocations.glitterWithin, 1.0f - spec.glitterShare * (1.0f - spreadCosine));
    // E36: the slip faces' slope as the cosines its fade runs between, the
    // steeper first, over E48's fade; none, cosines no normal is under.
    glUniform1f(groundLayerLocations.largeRippleHeight, spec.largeRippleHeightMetres);
    glUniform1f(groundLayerLocations.largeRippleMetres, spec.largeRippleMetres);
    // E106: how calm the large set lies.
    glUniform1f(groundLayerLocations.largeRippleCalm, spec.largeRippleCalm);
    // E110: from how far it is calmed, and to what share.
    glUniform1f(groundLayerLocations.largeRippleFar, spec.largeRippleFarMetres);
    glUniform1f(groundLayerLocations.largeRippleFarShare, spec.largeRippleFarShare);
    bool smoothsSlopes = spec.smoothSlopeDegrees > 0.0f;
    float smoothSteeperDegrees = std::min(spec.smoothSlopeDegrees + spec.smoothSlopeFadeDegrees, 90.0f);
    glUniform1f(groundLayerLocations.smoothSteeper, smoothsSlopes ? std::cos(glm::radians(smoothSteeperDegrees)) : -3.0f);
    glUniform1f(groundLayerLocations.smoothFrom, smoothsSlopes ? std::cos(glm::radians(spec.smoothSlopeDegrees)) : -2.0f);
    // E62: a slip face by its facing, the cosines of the angle off the wind
    // its smoothness fades in between, the wider first; none, cosines every
    // facing is over.
    bool smoothsLee = spec.smoothLeeDegrees > 0.0f && spec.smoothLeeDegrees < 180.0f;
    float leeFromDegrees = std::min(spec.smoothLeeDegrees + spec.smoothLeeFadeDegrees, 180.0f);
    glUniform1f(groundLayerLocations.smoothLeeFrom, smoothsLee ? std::cos(glm::radians(leeFromDegrees)) : -3.0f);
    glUniform1f(groundLayerLocations.smoothLeeWhole,
                smoothsLee ? std::cos(glm::radians(spec.smoothLeeDegrees)) : -2.0f);
    glUniform1f(groundLayerLocations.rippleVariety, spec.rippleVariety);
    glUniform1f(groundLayerLocations.ripplePatchMetres, spec.ripplePatchMetres);
    glUniform1f(groundLayerLocations.rippleCellMetres, spec.rippleCellMetres);
    glUniform1f(groundLayerLocations.rippleCellTurn, glm::radians(spec.rippleCellTurnDegrees));
    glUniform1f(groundLayerLocations.rippleCellSpread, spec.rippleCellSpread);
    glUniform1f(groundLayerLocations.rippleCellSeamMetres, spec.rippleCellSeamMetres);
    glUniform1f(groundLayerLocations.scarpMetres, spec.scarpMetres);
    glUniform1f(groundLayerLocations.scarpWarp, spec.scarpWarp);
    glUniform1f(groundLayerLocations.scarpLevels, spec.scarpLevels);
    glUniform1f(groundLayerLocations.scarpHeight, spec.scarpHeightMetres);
    glUniform1f(groundLayerLocations.scarpSharpness, spec.scarpSharpness);
    glUniform1f(groundLayerLocations.scarpSparseness, spec.scarpSparseness);
    glUniform1f(groundLayerLocations.scarpRippleHeight, spec.scarpRippleHeightMetres);
    glUniform1f(groundLayerLocations.scarpRippleLevels, spec.scarpRippleLevels);
    glUniform1f(groundLayerLocations.scarpRipplePatch, spec.scarpRipplePatch);
    glUniform1f(groundLayerLocations.scarpReach, spec.scarpReachMetres);
    // What the game gives back of it (E110), as its sun goes down.
    glUniform1f(groundLayerLocations.scarpRippleKeep,
                spec.scarpRippleKeep + (1.0f - spec.scarpRippleKeep) * layer.SmallRippleLift());
    glUniform1f(groundLayerLocations.scarpStretch, spec.scarpStretch);
    glUniform1f(groundLayerLocations.rippleRelief, spec.rippleRelief);
    glUniform1f(groundLayerLocations.rippleHighlight, spec.rippleHighlight);
    glm::vec3 patchLinear = DecodeSrgb(spec.patchColor);
    glUniform3fv(groundLayerLocations.patchColor, 1, glm::value_ptr(patchLinear));
    glUniform1f(groundLayerLocations.patchAmount, spec.patchAmount);
    glUniform1f(groundLayerLocations.patchMetres, spec.patchMetres);
    glUniform1f(groundLayerLocations.streakAmount, spec.streakAmount);
    glUniform1f(groundLayerLocations.streakMetres, spec.streakMetres);
    glUniform1f(groundLayerLocations.brushAmount,
                std::isfinite(spec.brushAmount) ? std::clamp(spec.brushAmount, 0.0f, 1.0f) : 0.0f);
    glUniform1f(groundLayerLocations.brushMetres,
                std::isfinite(spec.brushMetres) ? std::clamp(spec.brushMetres, 0.01f, 100.0f) : 0.3f);
    glUniform1f(groundLayerLocations.brushLength,
                std::isfinite(spec.brushLength) ? std::clamp(spec.brushLength, 1.0f, 40.0f) : 8.0f);
    glUniform1f(groundLayerLocations.brushContour,
                std::isfinite(spec.brushContour) ? std::clamp(spec.brushContour, 0.0f, 100.0f) : 0.0f);
    glUniform1f(groundLayerLocations.brushCrispness,
                std::isfinite(spec.brushCrispness) ? std::clamp(spec.brushCrispness, 0.0f, 1.0f) : 0.6f);
    // set_raster_debug's groundContours off draws none (E66b).
    glUniform1f(groundLayerLocations.contourAmount,
                (RasterDebug().groundContours && std::isfinite(spec.contourAmount))
                    ? std::clamp(spec.contourAmount, 0.0f, 1.0f)
                    : 0.0f);
    glUniform1f(groundLayerLocations.contourMetres,
                std::isfinite(spec.contourMetres) ? std::clamp(spec.contourMetres, 0.05f, 1000.0f) : 1.0f);
    glUniform1f(groundLayerLocations.contourPixels,
                std::isfinite(spec.contourPixels) ? std::clamp(spec.contourPixels, 0.5f, 8.0f) : 1.5f);
    glUniform1f(groundLayerLocations.contourReach,
                std::isfinite(spec.contourReach) ? std::clamp(spec.contourReach, 1.0f, 100000.0f) : 200.0f);
    glUniform1f(groundLayerLocations.contourWobble,
                std::isfinite(spec.contourWobbleMetres) ? std::clamp(spec.contourWobbleMetres, 0.0f, 100.0f) : 0.0f);
    glm::vec3 floorLinear = DecodeSrgb(spec.floorColor);
    glUniform3fv(groundLayerLocations.floorColor, 1, glm::value_ptr(floorLinear));
    glUniform1f(groundLayerLocations.floorAmount, spec.floorAmount);
    glUniform1f(groundLayerLocations.floorMetres, spec.floorMetres);
    glUniform1f(groundLayerLocations.reliefMetres, spec.reliefMetres);
    glm::vec3 crestLinear = DecodeSrgb(spec.crestColor);
    glUniform3fv(groundLayerLocations.crestColor, 1, glm::value_ptr(crestLinear));
    glUniform1f(groundLayerLocations.crestAmount, spec.crestAmount);
    glUniform1f(groundLayerLocations.crestMetres, spec.crestMetres);
    glm::vec3 footLinear = DecodeSrgb(spec.footColor);
    glUniform3fv(groundLayerLocations.footColor, 1, glm::value_ptr(footLinear));
    glUniform1f(groundLayerLocations.footAmount, spec.footAmount);
    glUniform1f(groundLayerLocations.footMetres, spec.footMetres);
    glm::vec3 shadeLinear = DecodeSrgb(spec.shadeColor);
    glUniform3fv(groundLayerLocations.shadeColor, 1, glm::value_ptr(shadeLinear));
    glUniform1f(groundLayerLocations.shadeAmount, spec.shadeAmount * layer.ShadeShare());
    glUniform1f(groundLayerLocations.shadeEdge, std::clamp(spec.shadeEdge, 0.0f, 1.0f));
    glUniform1f(groundLayerLocations.shadeSoftness, std::clamp(spec.shadeSoftness, 0.005f, 2.0f));
    glm::vec3 shadowEdgeLinear = DecodeSrgb(spec.shadowEdgeColor);
    glUniform3fv(groundLayerLocations.shadowEdgeColor, 1, glm::value_ptr(shadowEdgeLinear));
    glUniform1f(groundLayerLocations.shadowEdgeAmount, spec.shadowEdgeAmount * layer.ShadeShare());
    glUniform1f(groundLayerLocations.shadowEdgeInside, spec.shadowEdgeInside);
    glUniform1f(groundLayerLocations.shadeSky, spec.shadeSky);
    glUniform1f(groundLayerLocations.shadeSkyMetres, std::clamp(spec.shadeSkyMetres, 2.0f, 100.0f));
    glUniform1f(groundLayerLocations.shadeRipples, spec.shadeRipples);
    glUniform1f(groundLayerLocations.shadeShare, layer.ShadeShare());
    const GroundLayer::NightForm& nightForm = layer.GetNightForm();
    const bool hasNightForm = untextured == nullptr && layer.NightShare() > 0.0f;
    const float nightFormAmount = hasNightForm ? std::clamp(nightForm.amount, 0.0f, 1.0f) : 0.0f;
    const glm::vec4 nightToward(DecodeSrgb(nightForm.toward), nightFormAmount);
    const glm::vec4 nightAway(DecodeSrgb(nightForm.away), std::clamp(nightForm.darker, 0.0f, 1.0f));
    glUniform4fv(groundLayerLocations.nightToward, 1, glm::value_ptr(nightToward));
    glUniform4fv(groundLayerLocations.nightAway, 1, glm::value_ptr(nightAway));
    glUniform4f(groundLayerLocations.nightForm, std::clamp(nightForm.lighter, 0.0f, 1.0f),
                nightForm.byLight / std::max(nightForm.steepness, 0.01f), nightForm.bySky,
                std::clamp(nightForm.skyMetres, 2.0f, 200.0f));
    glUniform1f(groundLayerLocations.nightLit, std::clamp(nightForm.lit, -1.0f, 1.0f));
    glm::vec3 nightLinear = (untextured != nullptr) ? untextured->level : DecodeSrgb(layer.NightColor());
    glUniform3fv(groundLayerLocations.nightColor, 1, glm::value_ptr(nightLinear));
    glUniform1f(groundLayerLocations.nightShare, layer.NightShare());
    glUniform1f(groundLayerLocations.nightBrightness, layer.NightBrightness());
    glUniform1f(groundLayerLocations.beyond, (spec.beyond == GroundLayerChunkState::Full) ? 1.0f : 0.0f);
    glUniform1f(groundLayerLocations.cellTexels,
                static_cast<float>(spec.texelsPerChunkSide) / static_cast<float>(spec.coverageTexelsPerChunkSide));
    glUniform1i(groundLayerLocations.lip, spec.lip ? 1 : 0);
    glUniform1i(groundLayerLocations.coversSides, spec.coversSides ? 1 : 0);
    glUniform1f(groundLayerLocations.sidesFrom, spec.sidesFromMetres);
    glUniform1i(groundLayerLocations.onLevelGround, spec.standsOnLevelGround ? 1 : 0);
    // set_raster_debug's groundMarks off draws the layer unmarked (E19b).
    glUniform1i(groundLayerLocations.hasMarks, (layer.HasMarks() && RasterDebug().groundMarks) ? 1 : 0);
    if (layer.HasMarks())
    {
        // A chunk's marks span its texels.
        glUniform1f(groundLayerLocations.markTexelMetres,
                    spec.texelMetres * static_cast<float>(spec.texelsPerChunkSide) /
                        static_cast<float>(spec.markTexelsPerChunkSide));
        glUniform1i(groundLayerLocations.markTexelsPerChunk, spec.markTexelsPerChunkSide);
        glUniform1f(groundLayerLocations.markShade, spec.markShade);
        glUniform1f(groundLayerLocations.markSmoothing, spec.markSmoothing);
        glUniform1f(groundLayerLocations.markReach, layer.MarkReachMetres());
    }
    // Its pressed marks (E19e), which the marks' switch draws or leaves out
    // with them.
    glUniform1i(groundLayerLocations.hasPressedMarks, layer.HasPressedMarks() ? 1 : 0);
    glUniform1i(groundLayerLocations.hasFreshMarks, layer.HasFreshMarks() ? 1 : 0);
    glUniform1f(groundLayerLocations.pressedMetres, spec.pressedMarkMetres);
    glUniform1f(groundLayerLocations.pressedShade, spec.pressedMarkShade);
    // E54: its speckle, its ripples' crispness and its marks' relief.
    glUniform1f(groundLayerLocations.speckle, detail * spec.speckle);
    glUniform1f(groundLayerLocations.specklePixels, spec.specklePixels);
    glUniform1f(groundLayerLocations.speckleReach, spec.speckleReachMetres);
    glUniform1f(groundLayerLocations.grainRelief, spec.grainRelief);
    // E62c: the grains in the world.
    glUniform1f(groundLayerLocations.worldGrainMetres, detail * spec.worldGrainMetres);
    glUniform1f(groundLayerLocations.worldGrainRelief, spec.worldGrainRelief);
    glUniform1f(groundLayerLocations.worldGrainVariety, spec.worldGrainVariety);
    // E64a: the stones on it.
    glUniform1f(groundLayerLocations.stoneSpacing, detail * spec.stoneSpacingMetres);
    glUniform1f(groundLayerLocations.stoneMetres, spec.stoneMetres);
    glUniform1f(groundLayerLocations.stoneBare, spec.stoneBare);
    glUniform1f(groundLayerLocations.pebbleSpacing, detail * spec.pebbleSpacingMetres);
    glUniform1f(groundLayerLocations.pebbleMetres, spec.pebbleMetres);
    // E106: its crumbs beside its edge.
    glUniform1f(groundLayerLocations.crumbSpacing, spec.crumbSpacingMetres);
    glUniform1f(groundLayerLocations.crumbMetres, spec.crumbMetres);
    glUniform1f(groundLayerLocations.crumbAmount, detail * spec.crumbAmount);
    // E109: how far out from it they lie.
    glUniform1f(groundLayerLocations.crumbReach, spec.crumbReachMetres);
    // E81: the road under it, none at a half width of 0.
    glUniform1i(groundLayerLocations.roadShown, (spec.roadHalfWidthMetres > 0.0f) ? 1 : 0);
    float roadRadians = glm::radians(spec.roadDegrees);
    glUniform4f(groundLayerLocations.roadLine, spec.roadPoint.x, spec.roadPoint.y, std::sin(roadRadians),
                std::cos(roadRadians));
    glUniform4f(groundLayerLocations.roadShape, spec.roadHalfWidthMetres, spec.roadLineMetres, spec.roadEdgeInsetMetres,
                spec.roadWear);
    glUniform4f(groundLayerLocations.roadDash, spec.roadDashMetres, spec.roadDashPeriodMetres, spec.roadRoughness,
                spec.roadCracks);
    glm::vec3 roadLinear = DecodeSrgb(spec.roadColor);
    glUniform3fv(groundLayerLocations.roadColor, 1, glm::value_ptr(roadLinear));
    glm::vec3 roadPaintLinear = DecodeSrgb(spec.roadPaintColor);
    glUniform3fv(groundLayerLocations.roadPaintColor, 1, glm::value_ptr(roadPaintLinear));
    glUniform1f(groundLayerLocations.roadRelief, spec.roadRelief);
    // E111: its dust from afar.
    glUniform2f(groundLayerLocations.roadFarDust, spec.roadFarDustMetres, spec.roadFarDust);
    glm::vec3 roadFarDustLinear = DecodeSrgb(spec.roadFarDustColor);
    glUniform3fv(groundLayerLocations.roadFarDustColor, 1, glm::value_ptr(roadFarDustLinear));
    glUniform1f(groundLayerLocations.roadSkyTint, spec.roadSkyTint);
    glUniform1f(groundLayerLocations.rippleCrispness, spec.rippleCrispness);
    glUniform1f(groundLayerLocations.markRelief, spec.markRelief);
    glUniform1f(groundLayerLocations.markReliefMetres, spec.markReliefMetres);
    // E45: how wet it is and how that is laid out, as the game last said; its
    // wet colour over its dry one, channel by channel (a damp sand's 0.6 when
    // it names none), never more than twice as light; and a drop's width.
    constexpr float kDampSandShade = 0.6f;
    glm::vec3 wetShade(kDampSandShade);
    if (spec.wetColor.r >= 0.0f || spec.wetColor.g >= 0.0f || spec.wetColor.b >= 0.0f)
    {
        wetShade = glm::clamp(DecodeSrgb(spec.wetColor) / glm::max(linear, glm::vec3(0.0001f)), 0.0f, 2.0f);
    }
    glUniform1f(groundLayerLocations.wetness, layer.Wetness());
    glUniform1f(groundLayerLocations.drying, layer.Drying());
    glUniform3fv(groundLayerLocations.wetShade, 1, glm::value_ptr(wetShade));
    glUniform1f(groundLayerLocations.dropMetres, spec.dropMetres);
    // E119: the colour beneath against the layer's own, as the wet one is;
    // none unless it is taken some of the way and the marks say how deep.
    glm::vec3 deepShade = glm::clamp(DecodeSrgb(spec.deepColor) / glm::max(linear, glm::vec3(0.0001f)), 0.0f, 2.0f);
    const bool isDeepShown = spec.deepAmount > 0.0f && spec.markFullMetres > 0.0f && layer.HasMarks();
    glUniform3fv(groundLayerLocations.deepShade, 1, glm::value_ptr(deepShade));
    glUniform4f(groundLayerLocations.deep, isDeepShown ? spec.deepAmount : 0.0f, spec.deepCrustMetres,
                spec.deepFadeMetres, spec.markFullMetres);
    // And the one deeper still, where the marks say how deep each was dug.
    glm::vec3 deeperShade = glm::clamp(DecodeSrgb(spec.deeperColor) / glm::max(linear, glm::vec3(0.0001f)), 0.0f, 2.0f);
    const bool isDeeperShown = isDeepShown && spec.deeperMetres > 0.0f && layer.HasMarkDepths();
    glUniform3fv(groundLayerLocations.deeperShade, 1, glm::value_ptr(deeperShade));
    glUniform1f(groundLayerLocations.deeper, isDeeperShown ? spec.deeperMetres / spec.markDepthMetres : 0.0f);
    glUniform4f(groundLayerLocations.strata, layer.HasMarks() ? spec.strataAmount : 0.0f, spec.strataMetres,
                spec.strataBendMetres, spec.strataLevelShare);
    // E123: the floor's relief, how deep, how far, its shadow and its fill.
    glUniform4f(groundLayerLocations.floorRelief, spec.floorReliefMetres, spec.floorReliefReachMetres,
                spec.floorReliefShadow, spec.floorReliefOcclusion);
    glUniform2f(groundLayerLocations.floorLight, spec.floorFill, spec.floorSun);
    // E125: the floor's stones each their own, its patches, and what the
    // layer left on it.
    glUniform4f(groundLayerLocations.floorStones, spec.floorStones, spec.floorCornerStone, spec.floorStoneTone,
                spec.floorStoneSink);
    glUniform4f(groundLayerLocations.floorPatches, spec.floorPatchMetres, spec.floorPatchTone, spec.floorNewStones,
                spec.floorNewStoneTone);
    glUniform4f(groundLayerLocations.floorSpecial, spec.floorSpecialStones, spec.floorSpecialKinds,
                spec.floorSpecialColumn, spec.floorSpecialRow);
    glm::vec3 floorLeftLinear = DecodeSrgb(spec.floorLeftColor);
    glUniform3fv(groundLayerLocations.floorLeftColor, 1, glm::value_ptr(floorLeftLinear));
    glUniform4f(groundLayerLocations.floorLeft, spec.floorLeftInJoints, spec.floorLeftLevel, spec.floorLeftMetres,
                spec.floorLeftDust);
    // The floor's polish, whole or none with the player's ground detail.
    // set_raster_debug's floorHeldToPixel.
    glUniform1i(groundLayerLocations.floorHeldToPixel, RasterDebug().floorHeldToPixel ? 1 : 0);
    glUniform4f(groundLayerLocations.floorPolish, detail * spec.floorPolish, spec.floorPolishRoughness,
                spec.floorPolishVariety, isFloorMirrorDrawn ? spec.floorMirror : 0.0f);
    glUniform1f(groundLayerLocations.floorSkyTint, spec.floorSkyTint);
    // E56: where it flows, as the game last said: the spots nearest the
    // camera, nearest first, as many as the program takes; how far its grain
    // runs in a period and the share of this period gone, worked out in
    // doubles so an hour's clock still tells a hundredth of a second; its
    // streaks; and the cosines of the slopes it is whole at and shows from.
    const std::vector<GroundLayerFlowSpot>& flowSpots = layer.FlowSpots();
    int flowCount = 0;
    if (spec.flowSpeedMetres > 0.0f && !flowSpots.empty())
    {
        const glm::vec2 eye(lastView.eyePosition.x, lastView.eyePosition.z);
        std::vector<std::pair<float, std::size_t>> byDistance;
        byDistance.reserve(flowSpots.size());
        for (std::size_t index = 0; index < flowSpots.size(); ++index)
        {
            const glm::vec2 from = glm::vec2(flowSpots[index].x, flowSpots[index].z) - eye;
            byDistance.emplace_back(glm::dot(from, from), index);
        }
        flowCount = static_cast<int>(std::min<std::size_t>(flowSpots.size(), GroundLayer::MaximumFlowSpots));
        std::partial_sort(byDistance.begin(), byDistance.begin() + flowCount, byDistance.end());
        float packed[GroundLayer::MaximumFlowSpots * 4];
        for (int index = 0; index < flowCount; ++index)
        {
            const GroundLayerFlowSpot& spot = flowSpots[byDistance[static_cast<std::size_t>(index)].second];
            packed[index * 4] = spot.x;
            packed[index * 4 + 1] = spot.z;
            packed[index * 4 + 2] = spot.radius;
            packed[index * 4 + 3] = spot.amount;
        }
        glUniform4fv(groundLayerLocations.flowSpots, flowCount, packed);
        const double periods = layer.FlowSeconds() / static_cast<double>(spec.flowPeriodSeconds);
        const float phase = static_cast<float>(periods - std::floor(periods));
        glUniform4f(groundLayerLocations.flow, spec.flowSpeedMetres * spec.flowPeriodSeconds, phase, spec.flowStreak, 0.0f);
        glUniform2f(groundLayerLocations.flowSlope, std::cos(glm::radians(spec.flowWholeDegrees)),
                    std::cos(glm::radians(spec.flowFromDegrees)));
    }
    glUniform1i(groundLayerLocations.flowCount, flowCount);
    // E57: its lip, on a layer that stands on level ground; its round edge
    // everywhere a texel is wider than a pixel, until a heightfield's draw
    // says how far its ground is drawn that fine (UseGroundLayerReach).
    glUniform1f(groundLayerLocations.lipMetres, spec.standsOnLevelGround ? spec.lipMetres : 0.0f);
    glUniform2f(groundLayerLocations.lipReach, 1.0e9f, 2.0e9f);
    glUniform1f(groundLayerLocations.lipShadow, spec.lipShadow);
    glUniform1f(groundLayerLocations.lipShade, spec.lipShade);
    glUniform1f(groundLayerLocations.lipCrease, spec.lipCrease);
    glUniform1f(groundLayerLocations.lipSwell, spec.lipSwell);
    UseGroundLines(layer);
    return true;
}

void SceneRenderer::UseGroundLayerReach(float finestRangeMetres)
{
    // The layer's round edge (E57) reads its texels where the heightfield
    // under it is drawn between the middles of its detail's cells: whole to
    // where the finest level's points start sliding onto the next level's,
    // and gone where they have, where the ground is drawn coarser and its
    // rim is a line already (E49). None on a heightfield that draws no
    // detail, whose ground a texel is far finer than.
    if (finestRangeMetres > 0.0f)
    {
        glUniform2f(groundLayerLocations.lipReach, kHeightfieldMorphStart * finestRangeMetres, finestRangeMetres);
    }
    else
    {
        glUniform2f(groundLayerLocations.lipReach, -2.0f, -1.0f);
    }
}

void SceneRenderer::UseGroundLines(const GroundLayer& layer)
{
    // set_raster_debug's groundLines off draws the layer without them (E55).
    bool isShown = layer.HasLines() && RasterDebug().groundLines;
    glUniform1i(groundLayerLocations.linesShown, isShown ? 1 : 0);
    if (!isShown)
    {
        return;
    }
    const GroundLinesSpec& lines = layer.Lines();
    // The window's cells round the camera, its corner the one half the
    // window down and to the side of the cell the camera is over; two cells a
    // word, the first in the low half.
    constexpr int window = GroundLayer::LineWindowCells;
    int cameraCellX = static_cast<int>(std::floor((groundLinesEye.x - lines.originX) / lines.cellMetres));
    int cameraCellZ = static_cast<int>(std::floor((groundLinesEye.z - lines.originZ) / lines.cellMetres));
    int cornerX = cameraCellX - window / 2;
    int cornerZ = cameraCellZ - window / 2;
    std::array<GLuint, window * window / 2> words = {};
    int outlined = 0;
    for (int row = 0; row < window; ++row)
    {
        for (int column = 0; column < window; ++column)
        {
            std::uint16_t cell = layer.LineCellAt(cornerX + column, cornerZ + row);
            if ((cell & 0xFFu) != 0)
            {
                outlined++;
            }
            int index = row * window + column;
            words[static_cast<std::size_t>(index / 2)] |= static_cast<GLuint>(cell) << (16 * (index % 2));
        }
    }
    LastRasterObjects().groundLineCells += outlined;
    glUniform4uiv(groundLayerLocations.linesCells, static_cast<GLsizei>(words.size() / 4), words.data());
    glUniform2f(groundLayerLocations.linesCorner,
                lines.originX + static_cast<float>(cornerX) * lines.cellMetres,
                lines.originZ + static_cast<float>(cornerZ) * lines.cellMetres);
    glUniform1f(groundLayerLocations.linesCellMetres, lines.cellMetres);
    glm::vec3 color = DecodeSrgb(lines.color);
    glUniform3fv(groundLayerLocations.linesColor, 1, glm::value_ptr(color));
    glUniform1f(groundLayerLocations.linesOpacity, lines.opacity);
    glUniform1f(groundLayerLocations.linesHalfWidth, 0.5f * lines.widthMetres);
    glUniform1f(groundLayerLocations.linesLeastHalfWidthPixels, 0.5f * lines.leastWidthPixels);
    // A dash and its gap fitted to a whole number of them on an edge; with
    // no gap, solid.
    float period = lines.dashMetres + lines.gapMetres;
    float periods = std::max(std::round(lines.cellMetres / period), 1.0f);
    glUniform1f(groundLayerLocations.linesPeriod, lines.cellMetres / periods);
    glUniform1f(groundLayerLocations.linesDashShare, (lines.gapMetres > 0.0f) ? lines.dashMetres / period : 1.0f);
    glUniform1f(groundLayerLocations.linesDotRadius, 0.5f * lines.dotMetres);
    glm::vec3 fillColor = DecodeSrgb(lines.fillColor);
    glUniform3fv(groundLayerLocations.linesFillColor, 1, glm::value_ptr(fillColor));
    glUniform1f(groundLayerLocations.linesFillOpacity, lines.fillOpacity);
    glUniform1f(groundLayerLocations.linesGlow, lines.glow);
    glUniform1f(groundLayerLocations.linesReach, lines.reachMetres);
    glUniform1i(groundLayerLocations.linesRoundDashes, lines.roundDashes ? 1 : 0);
    glUniform1f(groundLayerLocations.linesBrightness, lines.brightness);
    glUniform1f(groundLayerLocations.linesSoft, lines.softMetres);
}

void SceneRenderer::UseGroundOutline(int targetHeight)
{
    // set_raster_debug's groundLines off draws the ground without it, as
    // without its lines (E55).
    if (!groundOutline.has_value() || !RasterDebug().groundLines)
    {
        glUniform4f(groundOutlineLocations.shape, 1.0f, 1.0f, 0.0f, 0.0f);
        return;
    }
    const GroundOutlineSpec& outline = *groundOutline;
    // Its widths are points of a view 1,080 high.
    const float pixelsPerPoint = static_cast<float>(targetHeight) / 1080.0f;
    glUniform4f(groundOutlineLocations.place, outline.middleX, outline.middleZ, outline.forwardX, outline.forwardZ);
    glUniform4f(groundOutlineLocations.shape, outline.halfAcrossMetres, outline.halfAlongMetres, outline.cornerMetres,
                outline.opacity);
    glUniform4f(groundOutlineLocations.widths, 0.5f * outline.linePoints * pixelsPerPoint,
                outline.edgePoints * pixelsPerPoint, outline.lightPoints * pixelsPerPoint,
                0.5f * std::min(outline.halfAcrossMetres, outline.halfAlongMetres));
    glUniform4f(groundOutlineLocations.amounts, outline.edgeOpacity, outline.lightOpacity, outline.throughOpacity,
                outline.throughMetres);
    glUniform4f(groundOutlineLocations.ground, outline.groundHeight, outline.groundClimbX, outline.groundClimbZ,
                outline.brightness);
    glUniform3f(groundOutlineLocations.side, outline.sideAcross, outline.sideAlong, outline.sideMore);
    const glm::vec3 color = DecodeSrgb(outline.color);
    glUniform3fv(groundOutlineLocations.color, 1, glm::value_ptr(color));
    const glm::vec3 edgeColor = DecodeSrgb(outline.edgeColor);
    glUniform3fv(groundOutlineLocations.edgeColor, 1, glm::value_ptr(edgeColor));
}

void SceneRenderer::MakeHeightfieldPatch()
{
    // The grid's points at whole numbers along X and Z, its indices a
    // sixteenth of the grid after another, the four of a quarter together
    // (E58): so a quarter of a node is a quarter of the range and a
    // sixteenth a sixteenth of it, each counted along X and then along Z,
    // and all of the range is every quad once. Each quad's two triangles
    // face up.
    const int quads = HeightfieldGlsl::PatchQuads;
    // A quarter's side and a sixteenth's, in quads.
    const int half = quads / 2;
    const int fourth = quads / 4;
    std::vector<float> points;
    points.reserve(static_cast<size_t>((quads + 1) * (quads + 1) * 3));
    for (int row = 0; row <= quads; ++row)
    {
        for (int column = 0; column <= quads; ++column)
        {
            points.push_back(static_cast<float>(column));
            points.push_back(0.0f);
            points.push_back(static_cast<float>(row));
        }
    }
    std::vector<GLushort> indices;
    indices.reserve(static_cast<size_t>(quads * quads * 6));
    for (int sixteenth = 0; sixteenth < kHeightfieldSixteenths; ++sixteenth)
    {
        int quarter = sixteenth / kHeightfieldSixteenthsPerQuarter;
        int which = sixteenth % kHeightfieldSixteenthsPerQuarter;
        int firstColumn = (quarter % 2) * half + (which % 2) * fourth;
        int firstRow = (quarter / 2) * half + (which / 2) * fourth;
        for (int row = firstRow; row < firstRow + fourth; ++row)
        {
            for (int column = firstColumn; column < firstColumn + fourth; ++column)
            {
                GLushort corner = static_cast<GLushort>(row * (quads + 1) + column);
                GLushort right = static_cast<GLushort>(corner + 1);
                GLushort below = static_cast<GLushort>(corner + quads + 1);
                GLushort across = static_cast<GLushort>(below + 1);
                indices.insert(indices.end(), {corner, below, right, right, below, across});
            }
        }
    }

    glGenVertexArrays(1, &heightfieldPatchVertexArray);
    glGenBuffers(1, &heightfieldPatchVertices);
    glGenBuffers(1, &heightfieldPatchIndices);
    glGenBuffers(1, &heightfieldNodeBuffer);
    glBindVertexArray(heightfieldPatchVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, heightfieldPatchVertices);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(points.size() * sizeof(float)), points.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(MeshAttribute::Position, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glEnableVertexAttribArray(MeshAttribute::Position);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, heightfieldPatchIndices);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(GLushort)), indices.data(),
                 GL_STATIC_DRAW);
    // A node's corner and size, then its morph: once a node.
    glBindBuffer(GL_ARRAY_BUFFER, heightfieldNodeBuffer);
    for (GLuint column = 0; column < 2; ++column)
    {
        GLuint location = MeshAttribute::InstanceModel + column;
        glVertexAttribPointer(location, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                              reinterpret_cast<const void*>(column * 4 * sizeof(float)));
        glVertexAttribDivisor(location, 1);
        glEnableVertexAttribArray(location);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

SceneRenderer::CachedHeightfield& SceneRenderer::HeightfieldCopyOf(Heightfield& heightfield)
{
    CachedHeightfield& cached = heightfieldCache[heightfield.Id()];
    const HeightfieldSpec& spec = heightfield.Spec();
    // The chunks nearest the camera keep detail (E19a). What changed is
    // taken whether or not there is a copy yet, so a new copy, which is made
    // whole, never sees it twice.
    heightfield.FocusOn(heightfieldEye.x, heightfieldEye.z);
    std::vector<HeightfieldRectangle> changes = heightfield.TakeChanges();
    std::vector<Heightfield::DetailChange> detailChanges = heightfield.TakeDetailChanges();
    const HeightfieldRectangle whole = {0, 0, spec.samplesX - 1, spec.samplesZ - 1};

    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::SamplesUnit);
    if (cached.samples == 0)
    {
        // Its levels: nodes of NodeSamples samples a side, each level's twice
        // its children's, up to one node over all of it.
        glm::ivec2 counts((spec.samplesX - 2) / Heightfield::NodeSamples + 1,
                          (spec.samplesZ - 2) / Heightfield::NodeSamples + 1);
        cached.nodeCounts.push_back(counts);
        while (counts.x > 1 || counts.y > 1)
        {
            counts = (counts + 1) / 2;
            cached.nodeCounts.push_back(counts);
        }
        cached.levelCount = static_cast<int>(cached.nodeCounts.size());
        cached.nodeHeights.resize(cached.nodeCounts.size());
        for (size_t level = 0; level < cached.nodeCounts.size(); ++level)
        {
            cached.nodeHeights[level].assign(
                static_cast<size_t>(cached.nodeCounts[level].x) * static_cast<size_t>(cached.nodeCounts[level].y),
                glm::vec2(0.0f));
        }
        // The samples' tops: each lifted by the heightfield's rise under it,
        // so that nothing drawn between them reads the rise.
        std::vector<std::uint16_t> tops;
        heightfield.ReadTops(whole, tops);
        glGenTextures(1, &cached.samples);
        glBindTexture(GL_TEXTURE_2D, cached.samples);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R16, spec.samplesX, spec.samplesZ, 0, GL_RED, GL_UNSIGNED_SHORT, tops.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        if (heightfield.HasDetail())
        {
            MakeHeightfieldDetail(heightfield, cached);
        }
        MeasureHeightfieldNodes(heightfield, cached, whole);
        MeasureHeightfieldLevels(cached);
        if (heightfield.HasFine())
        {
            UpdateHeightfieldFine(heightfield, cached);
        }
        return cached;
    }

    // What changed, a rectangle at a time.
    RasterWorkTotals& work = RasterWork();
    if (!changes.empty())
    {
        RasterWorkTimer timer(work.heightfieldSamplesMicroseconds);
        glBindTexture(GL_TEXTURE_2D, cached.samples);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        for (const HeightfieldRectangle& changed : changes)
        {
            heightfield.ReadTops(changed, heightfieldDetailStaging);
            glTexSubImage2D(GL_TEXTURE_2D, 0, changed.minX, changed.minZ, changed.maxX - changed.minX + 1,
                            changed.maxZ - changed.minZ + 1, GL_RED, GL_UNSIGNED_SHORT, heightfieldDetailStaging.data());
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    for (const Heightfield::DetailChange& change : detailChanges)
    {
        UpdateHeightfieldDetail(heightfield, cached, change);
    }
    {
        RasterWorkTimer timer(work.heightfieldDetailMeasureMicroseconds);
        for (const HeightfieldRectangle& changed : changes)
        {
            MeasureHeightfieldNodes(heightfield, cached, changed);
        }
        if (!changes.empty() || !detailChanges.empty())
        {
            MeasureHeightfieldLevels(cached);
        }
    }
    // Its fine window (E58), in this frame as the rest is, so that the
    // sun's depth pass and the picture read the same frame's ground.
    if (heightfield.HasFine())
    {
        RasterWorkTimer timer(work.heightfieldFineMicroseconds);
        UpdateHeightfieldFine(heightfield, cached);
    }
    return cached;
}

void SceneRenderer::MakeHeightfieldDetail(const Heightfield& heightfield, CachedHeightfield& cached)
{
    const HeightfieldSpec& spec = heightfield.Spec();
    const int chunkCount = heightfield.DetailChunkCount();
    const int slotCount = std::max(1, std::min(spec.residentDetailChunks, chunkCount));
    const int side = spec.detailChunkSamples;
    cached.slotOfChunk.assign(static_cast<size_t>(chunkCount), -1);
    cached.detailHeights.assign(static_cast<size_t>(chunkCount), glm::vec2(1e30f, -1e30f));
    // A slot's heights a block at a time (E82): two numbers a block.
    const int blocksASide = HeightfieldDetailTexels::BlocksASide(side);
    cached.detailBlockBounds.assign(
        static_cast<size_t>(slotCount) * static_cast<size_t>(blocksASide) * static_cast<size_t>(blocksASide) * 2, 0);
    cached.freeSlots.clear();
    // Taken from the back, so the first chunk gets slot 0.
    for (int slot = slotCount - 1; slot >= 0; slot--)
    {
        cached.freeSlots.push_back(slot);
    }
    // Levels finer than 0 while a quad is no finer than the detail's
    // spacing: with 10 cm detail under 1 m samples, 10 cm quads at level -3.
    const float leafQuadMetres =
        static_cast<float>(Heightfield::NodeSamples) * spec.sampleMetres / static_cast<float>(HeightfieldGlsl::PatchQuads);
    cached.finestLevel = 0;
    while (cached.finestLevel > -kHeightfieldMostDetailLevels &&
           std::ldexp(leafQuadMetres, cached.finestLevel - 1) >= spec.detailSampleMetres)
    {
        cached.finestLevel--;
    }

    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailSamplesUnit);
    glGenTextures(1, &cached.detailSamples);
    glBindTexture(GL_TEXTURE_2D_ARRAY, cached.detailSamples);
    // Filtered: a point between four samples of one chunk is read by the
    // sampler (HeightfieldGlsl, E19c); one that needs another chunk's is
    // read a sample at a time.
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    // A texel is the sample's height and its rise over a cell east and
    // south, baked on the CPU as it is uploaded (E22), so the ground is lit
    // from them a pixel at a time.
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA16, side, side, slotCount, 0, GL_RGBA, GL_UNSIGNED_SHORT, nullptr);

    // Every chunk's entry at once, each with detail whole in its slot: two
    // numbers, its slot plus 1 (0 none) and its base's bits (E86).
    std::vector<GLuint> entries(static_cast<size_t>(chunkCount) * 2, 0);
    const HeightfieldRectangle whole = {0, 0, side - 1, side - 1};
    for (int chunkIndex = 0; chunkIndex < chunkCount; chunkIndex++)
    {
        if (heightfield.DetailOf(chunkIndex) == nullptr || cached.freeSlots.empty())
        {
            continue;
        }
        int slot = cached.freeSlots.back();
        cached.freeSlots.pop_back();
        cached.slotOfChunk[static_cast<size_t>(chunkIndex)] = slot;
        entries[2 * static_cast<size_t>(chunkIndex)] = static_cast<GLuint>(slot + 1);
        entries[2 * static_cast<size_t>(chunkIndex) + 1] = static_cast<GLuint>(heightfield.DetailBaseOf(chunkIndex));
        UploadHeightfieldDetail(heightfield, cached.detailSamples, chunkIndex, slot, whole);
    }
    // Each chunk's edges read its neighbours, which were not all in when it
    // was baked: once more, with every chunk in.
    for (int chunkIndex = 0; chunkIndex < chunkCount; chunkIndex++)
    {
        if (cached.slotOfChunk[static_cast<size_t>(chunkIndex)] >= 0)
        {
            UploadHeightfieldDetailEdges(heightfield, cached, chunkIndex, whole);
        }
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailChunksUnit);
    glGenTextures(1, &cached.detailChunks);
    glBindTexture(GL_TEXTURE_2D, cached.detailChunks);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32UI, heightfield.DetailChunksX(), heightfield.DetailChunksZ(), 0,
                 GL_RG_INTEGER, GL_UNSIGNED_INT, entries.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    for (int chunkIndex = 0; chunkIndex < chunkCount; chunkIndex++)
    {
        if (cached.slotOfChunk[static_cast<size_t>(chunkIndex)] < 0)
        {
            continue;
        }
        MeasureHeightfieldDetail(heightfield, cached, chunkIndex, &whole, 1);
    }
}

void SceneRenderer::MeasureHeightfieldDetail(const Heightfield& heightfield, CachedHeightfield& cached, int chunkIndex,
                                             const HeightfieldRectangle* rectangles, size_t rectangleCount)
{
    // The heights the chunk's detail lies between (E82): the blocks the
    // rectangles touch read again, and the least and the most of all its
    // blocks, which is what reading the whole chunk answers.
    const HeightfieldSpec& spec = heightfield.Spec();
    const int side = spec.detailChunkSamples;
    const int slot = cached.slotOfChunk[static_cast<size_t>(chunkIndex)];
    const std::uint16_t* detail = heightfield.DetailOf(chunkIndex);
    if (slot < 0 || detail == nullptr)
    {
        return;
    }
    const int blocksASide = HeightfieldDetailTexels::BlocksASide(side);
    const size_t blockCount = static_cast<size_t>(blocksASide) * static_cast<size_t>(blocksASide);
    std::uint16_t* bounds = cached.detailBlockBounds.data() + static_cast<size_t>(slot) * blockCount * 2;
    for (size_t index = 0; index < rectangleCount; ++index)
    {
        HeightfieldDetailTexels::MeasureBlocks(detail, side, rectangles[index], bounds);
    }
    std::uint16_t least = 0;
    std::uint16_t most = 0;
    HeightfieldDetailTexels::Bounds(bounds, static_cast<int>(blockCount), least, most);
    // Over the chunk's base, in the detail's units (E86).
    const float scale = heightfield.DetailRange() / 65535.0f;
    const float base = static_cast<float>(heightfield.DetailBaseOf(chunkIndex));
    cached.detailHeights[static_cast<size_t>(chunkIndex)] =
        glm::vec2(spec.lowest + scale * (base + least), spec.lowest + scale * (base + most));
}

void SceneRenderer::UpdateHeightfieldDetail(const Heightfield& heightfield, CachedHeightfield& cached,
                                            const Heightfield::DetailChange& change)
{
    const int chunkIndex = change.chunkIndex;
    if (cached.detailChunks == 0 || chunkIndex < 0 || chunkIndex >= static_cast<int>(cached.slotOfChunk.size()))
    {
        return;
    }
    const HeightfieldSpec& spec = heightfield.Spec();
    const int side = spec.detailChunkSamples;
    int& slot = cached.slotOfChunk[static_cast<size_t>(chunkIndex)];
    const std::uint16_t* detail = heightfield.DetailOf(chunkIndex);
    // Its slot plus 1 (0 none) and its base's bits (E86).
    GLuint entry[2] = {0, 0};
    glm::vec2& heights = cached.detailHeights[static_cast<size_t>(chunkIndex)];
    const HeightfieldRectangle whole = {0, 0, side - 1, side - 1};
    if (detail == nullptr)
    {
        if (slot >= 0)
        {
            cached.freeSlots.push_back(slot);
            slot = -1;
            // Its neighbours' edges read it; now they read the samples.
            glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailSamplesUnit);
            UploadHeightfieldDetailEdges(heightfield, cached, chunkIndex, whole);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        }
        heights = glm::vec2(1e30f, -1e30f);
    }
    else
    {
        bool isWhole = false;
        if (slot < 0 && !cached.freeSlots.empty())
        {
            // The heightfield never keeps the detail of more chunks than
            // there are slots, and a chunk it let go of was let go a frame
            // before the game wrote the one chosen in its place. Should none
            // be free, the chunk is drawn from the samples.
            slot = cached.freeSlots.back();
            cached.freeSlots.pop_back();
            isWhole = true;
        }
        if (slot >= 0)
        {
            glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailSamplesUnit);
            glBindTexture(GL_TEXTURE_2D_ARRAY, cached.detailSamples);
            if (isWhole)
            {
                UploadHeightfieldDetail(heightfield, cached.detailSamples, chunkIndex, slot, whole);
                UploadHeightfieldDetailEdges(heightfield, cached, chunkIndex, whole);
            }
            else
            {
                for (const HeightfieldRectangle& rectangle : change.rectangles)
                {
                    UploadHeightfieldDetail(heightfield, cached.detailSamples, chunkIndex, slot, rectangle);
                    UploadHeightfieldDetailEdges(heightfield, cached, chunkIndex, rectangle);
                }
            }
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            entry[0] = static_cast<GLuint>(slot + 1);
            entry[1] = static_cast<GLuint>(heightfield.DetailBaseOf(chunkIndex));
            RasterWorkTotals& work = RasterWork();
            work.heightfieldDetailChunks++;
            work.heightfieldDetailRectangles += isWhole ? 1 : static_cast<long long>(change.rectangles.size());
            RasterWorkTimer timer(work.heightfieldDetailMeasureMicroseconds);
            if (isWhole)
            {
                MeasureHeightfieldDetail(heightfield, cached, chunkIndex, &whole, 1);
            }
            else
            {
                MeasureHeightfieldDetail(heightfield, cached, chunkIndex, change.rectangles.data(),
                                         change.rectangles.size());
            }
        }
        else
        {
            heights = glm::vec2(1e30f, -1e30f);
        }
    }

    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailChunksUnit);
    glBindTexture(GL_TEXTURE_2D, cached.detailChunks);
    glTexSubImage2D(GL_TEXTURE_2D, 0, chunkIndex % heightfield.DetailChunksX(), chunkIndex / heightfield.DetailChunksX(),
                    1, 1, GL_RG_INTEGER, GL_UNSIGNED_INT, entry);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    // Its finest node's box takes its detail in.
    const int nodeSamples = Heightfield::NodeSamples;
    const int nodeX = chunkIndex % heightfield.DetailChunksX();
    const int nodeZ = chunkIndex / heightfield.DetailChunksX();
    MeasureHeightfieldNodes(heightfield, cached,
                            {nodeX * nodeSamples + 1, nodeZ * nodeSamples + 1,
                             std::min(nodeX * nodeSamples + 1, spec.samplesX - 1),
                             std::min(nodeZ * nodeSamples + 1, spec.samplesZ - 1)});
}

void SceneRenderer::UploadHeightfieldDetail(const Heightfield& heightfield, GLuint detailSamples, int chunkIndex,
                                            int slot, const HeightfieldRectangle& rectangle)
{
    const std::uint16_t* detail = heightfield.DetailOf(chunkIndex);
    if (detail == nullptr)
    {
        return;
    }
    // Each texel baked as it goes (E22): the sample's top (its height with the
    // heightfield's rise under it), and its rise
    // over a cell east and south, half the difference of its two
    // neighbours either way (the chunk across the edge's where a neighbour
    // lies there, or the samples' where that chunk keeps none), about
    // 32768. A sample's rises read its neighbours, so the rectangle goes
    // with a sample round it.
    const int side = heightfield.Spec().detailChunkSamples;
    const HeightfieldRectangle grown = {std::max(0, rectangle.minX - 1), std::max(0, rectangle.minZ - 1),
                                        std::min(side - 1, rectangle.maxX + 1), std::min(side - 1, rectangle.maxZ + 1)};
    const int width = grown.maxX - grown.minX + 1;
    const int height = grown.maxZ - grown.minZ + 1;
    if (width <= 0 || height <= 0)
    {
        return;
    }
    heightfieldDetailStaging.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    RasterWorkTotals& work = RasterWork();
    work.heightfieldDetailTexels += static_cast<long long>(width) * height;
    {
        RasterWorkTimer bakeTimer(work.heightfieldDetailBakeMicroseconds);
        HeightfieldDetailTexels::Bake(heightfield, chunkIndex, grown, heightfieldDetailStaging.data());
    }
    {
        RasterWorkTimer sendTimer(work.heightfieldDetailSendMicroseconds);
        glBindTexture(GL_TEXTURE_2D_ARRAY, detailSamples);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, grown.minX, grown.minZ, slot, width, height, 1, GL_RGBA,
                        GL_UNSIGNED_SHORT, heightfieldDetailStaging.data());
    }
}

void SceneRenderer::UploadHeightfieldDetailEdges(const Heightfield& heightfield, CachedHeightfield& cached,
                                                 int chunkIndex, const HeightfieldRectangle& rectangle)
{
    const int side = heightfield.Spec().detailChunkSamples;
    const int chunksX = heightfield.DetailChunksX();
    const int chunksZ = heightfield.DetailChunksZ();
    const int chunkX = chunkIndex % chunksX;
    const int chunkZ = chunkIndex / chunksX;
    struct Edge
    {
        bool isReached;
        int acrossX;
        int acrossZ;
        HeightfieldRectangle strip;
    };
    const int firstZ = std::max(0, rectangle.minZ - 1);
    const int lastZ = std::min(side - 1, rectangle.maxZ + 1);
    const int firstX = std::max(0, rectangle.minX - 1);
    const int lastX = std::min(side - 1, rectangle.maxX + 1);
    const Edge edges[4] = {{rectangle.minX == 0, chunkX - 1, chunkZ, {side - 1, firstZ, side - 1, lastZ}},
                           {rectangle.maxX == side - 1, chunkX + 1, chunkZ, {0, firstZ, 0, lastZ}},
                           {rectangle.minZ == 0, chunkX, chunkZ - 1, {firstX, side - 1, lastX, side - 1}},
                           {rectangle.maxZ == side - 1, chunkX, chunkZ + 1, {firstX, 0, lastX, 0}}};
    for (const Edge& edge : edges)
    {
        if (!edge.isReached || edge.acrossX < 0 || edge.acrossZ < 0 || edge.acrossX >= chunksX || edge.acrossZ >= chunksZ)
        {
            continue;
        }
        const int across = edge.acrossZ * chunksX + edge.acrossX;
        const int slot = cached.slotOfChunk[static_cast<size_t>(across)];
        if (slot >= 0)
        {
            UploadHeightfieldDetail(heightfield, cached.detailSamples, across, slot, edge.strip);
        }
    }
}

void SceneRenderer::ReleaseHeightfieldCopy(CachedHeightfield& cached)
{
    GLuint textures[4] = {cached.samples, cached.detailChunks, cached.detailSamples, cached.fineSamples};
    for (GLuint texture : textures)
    {
        if (texture != 0)
        {
            glDeleteTextures(1, &texture);
        }
    }
    cached.samples = 0;
    cached.detailChunks = 0;
    cached.detailSamples = 0;
    cached.fineSamples = 0;
    cached.fineSquareSent.clear();
    cached.isFineReachSet = false;
}

void SceneRenderer::MeasureHeightfieldNodes(const Heightfield& heightfield, CachedHeightfield& cached,
                                            const HeightfieldRectangle& rectangle)
{
    // The level 0 nodes the rectangle touches, from their samples, edges
    // included (a sample on a node's edge is its neighbour's too), and their
    // chunk's detail.
    const HeightfieldSpec& spec = heightfield.Spec();
    const std::vector<std::uint16_t>& samples = heightfield.Samples();
    const int quads = Heightfield::NodeSamples;
    glm::ivec2 leaves = cached.nodeCounts[0];
    int firstX = std::max(0, (rectangle.minX - 1) / quads);
    int firstZ = std::max(0, (rectangle.minZ - 1) / quads);
    int lastX = std::min(leaves.x - 1, rectangle.maxX / quads);
    int lastZ = std::min(leaves.y - 1, rectangle.maxZ / quads);
    float scale = spec.range / 65535.0f;
    for (int nodeZ = firstZ; nodeZ <= lastZ; ++nodeZ)
    {
        for (int nodeX = firstX; nodeX <= lastX; ++nodeX)
        {
            std::uint16_t least = 65535;
            std::uint16_t most = 0;
            int endX = std::min((nodeX + 1) * quads, spec.samplesX - 1);
            int endZ = std::min((nodeZ + 1) * quads, spec.samplesZ - 1);
            for (int row = nodeZ * quads; row <= endZ; ++row)
            {
                const std::uint16_t* line = samples.data() + static_cast<size_t>(row) * static_cast<size_t>(spec.samplesX);
                for (int column = nodeX * quads; column <= endX; ++column)
                {
                    least = std::min(least, line[column]);
                    most = std::max(most, line[column]);
                }
            }
            size_t node = static_cast<size_t>(nodeZ) * static_cast<size_t>(leaves.x) + static_cast<size_t>(nodeX);
            glm::vec2 heights(spec.lowest + scale * least, spec.lowest + scale * most);
            if (node < cached.detailHeights.size())
            {
                heights = glm::vec2(std::min(heights.x, cached.detailHeights[node].x),
                                    std::max(heights.y, cached.detailHeights[node].y));
            }
            cached.nodeHeights[0][node] = heights;
        }
    }
    // The levels over them are measured again from these (E82).
    if (firstX <= lastX && firstZ <= lastZ)
    {
        cached.measuredNodes.push_back({firstX, firstZ, lastX, lastZ});
    }
}

void SceneRenderer::MeasureHeightfieldLevels(CachedHeightfield& cached)
{
    // Each level's nodes over the level 0 nodes measured since the last
    // call, and no others (E82): a node's heights are its four children's,
    // so one over no measured node holds what it held. A game that changes
    // a chunk's ground a frame had every node of every level made again.
    for (const HeightfieldRectangle& measured : cached.measuredNodes)
    {
        MeasureHeightfieldLevelsOver(cached, measured);
    }
    cached.measuredNodes.clear();
}

void SceneRenderer::MeasureHeightfieldLevelsOver(CachedHeightfield& cached, const HeightfieldRectangle& leaves)
{
    HeightfieldRectangle over = leaves;
    for (int level = 1; level < cached.levelCount; ++level)
    {
        glm::ivec2 counts = cached.nodeCounts[level];
        glm::ivec2 childCounts = cached.nodeCounts[level - 1];
        over = {over.minX / 2, over.minZ / 2, std::min(over.maxX / 2, counts.x - 1),
                std::min(over.maxZ / 2, counts.y - 1)};
        for (int nodeZ = over.minZ; nodeZ <= over.maxZ; ++nodeZ)
        {
            for (int nodeX = over.minX; nodeX <= over.maxX; ++nodeX)
            {
                glm::vec2 heights(1e30f, -1e30f);
                for (int child = 0; child < 4; ++child)
                {
                    int childX = nodeX * 2 + child % 2;
                    int childZ = nodeZ * 2 + child / 2;
                    if (childX < childCounts.x && childZ < childCounts.y)
                    {
                        glm::vec2 childHeights =
                            cached.nodeHeights[level - 1][static_cast<size_t>(childZ) * static_cast<size_t>(childCounts.x) +
                                                          static_cast<size_t>(childX)];
                        heights = glm::vec2(std::min(heights.x, childHeights.x), std::max(heights.y, childHeights.y));
                    }
                }
                cached.nodeHeights[level][static_cast<size_t>(nodeZ) * static_cast<size_t>(counts.x) +
                                          static_cast<size_t>(nodeX)] = heights;
            }
        }
    }
}

void SceneRenderer::PlaceHeightfields(const glm::vec3& cameraEye, const glm::mat4& cameraViewProjection,
                                      const float* shadowedFrom, int cascadeCount, float& lowest, float& highest)
{
    placedHeightfields.clear();
    heightfieldEye = cameraEye;
    entt::registry& registry = scene.GetRegistry();
    auto carriers = registry.view<HeightfieldComponent, MeshRendererComponent>();
    for (entt::entity entity : carriers)
    {
        const HeightfieldComponent& carried = carriers.get<HeightfieldComponent>(entity);
        if (carried.heightfield == nullptr)
        {
            continue;
        }
        CachedHeightfield& cached = HeightfieldCopyOf(*carried.heightfield);
        RasterWorkTimer chooseTimer(RasterWork().heightfieldChooseMicroseconds);
        PlacedHeightfield placed;
        placed.heightfield = carried.heightfield.get();
        placed.samples = cached.samples;
        // set_raster_debug's heightfieldDetail off draws it from its samples
        // alone (E19a).
        bool isDetailDrawn = RasterDebug().heightfieldDetail;
        placed.detailChunks = isDetailDrawn ? cached.detailChunks : 0;
        placed.detailSamples = isDetailDrawn ? cached.detailSamples : 0;
        int finestLevel = isDetailDrawn ? cached.finestLevel : 0;
        ChooseHeightfieldNodes(*carried.heightfield, cached, cached.levelCount - 1, 0, 0, finestLevel, placed.nodes);
        ChooseHeightfieldBeyondNodes(*carried.heightfield, cached, finestLevel, placed.nodes);
        const float leafMetres =
            static_cast<float>(Heightfield::NodeSamples) * carried.heightfield->Spec().sampleMetres;
        // How far the finest level reaches, where its quads are finer than
        // the samples: out there the ground is drawn between the middles of
        // its detail's cells, which a ground layer's round edge reads past
        // (E57).
        placed.finestRangeMetres =
            (isDetailDrawn && carried.heightfield->HasDetail() && finestLevel < 0)
                ? kHeightfieldFirstRangeInNodes * std::ldexp(leafMetres, finestLevel)
                : 0.0f;
        const GroundLayerComponent* layered = registry.try_get<GroundLayerComponent>(entity);
        placed.roundLayer = (layered != nullptr && layered->layer != nullptr && HasRoundEdge(layered->layer->Spec()) &&
                             placed.finestRangeMetres > 0.0f)
                                ? layered->layer.get()
                                : nullptr;
        // Each cascade from the level the picture draws at its nearest
        // ground: the first level whose nodes are drawn out that far. With
        // set_raster_debug's heightfieldsCastAsDrawn off, every one no finer
        // than half the samples, as E19a drew them.
        int firstCastingLevel = finestLevel;
        for (int cascade = 0; cascade < cascadeCount; ++cascade)
        {
            int castingLevel = finestLevel;
            while (castingLevel < cached.levelCount - 1 &&
                   kHeightfieldFirstRangeInNodes * std::ldexp(leafMetres, castingLevel) < shadowedFrom[cascade])
            {
                castingLevel++;
            }
            if (!RasterDebug().heightfieldsCastAsDrawn)
            {
                castingLevel = std::max(finestLevel, kHeightfieldHalfSampleLevel);
            }
            ChooseHeightfieldNodes(*carried.heightfield, cached, cached.levelCount - 1, 0, 0, castingLevel,
                                   placed.castingNodes[cascade]);
            ChooseHeightfieldBeyondNodes(*carried.heightfield, cached, castingLevel, placed.castingNodes[cascade]);
            if (cascade == 0)
            {
                firstCastingLevel = castingLevel;
            }
        }
        // Its fine window's nodes (E58), and the nodes of the detail's own
        // level drawn round them. The first cascade's were chosen from the
        // same eye, so where it casts at that level the one split fits
        // both, and it casts the fine nodes the picture draws.
        ChooseHeightfieldFineNodes(*carried.heightfield, cached, placed, finestLevel, cameraViewProjection);
        if (!placed.fineNodes.empty())
        {
            SplitHeightfieldNodes(cached, *carried.heightfield, placed.nodes, placed.fineNodes);
            placed.castsFine = cascadeCount > 0 && firstCastingLevel == finestLevel;
            if (placed.castsFine)
            {
                SplitHeightfieldNodes(cached, *carried.heightfield, placed.castingNodes[0], placed.fineNodes);
            }
        }
        glm::vec2 heights = cached.nodeHeights.back()[0];
        lowest = std::min(lowest, std::min(heights.x, carried.heightfield->BeyondLowest()));
        highest = std::max(highest, heights.y);
        placedHeightfields.push_back(std::move(placed));
    }
}

void SceneRenderer::MakeHeightfieldFine(const Heightfield& heightfield, CachedHeightfield& cached)
{
    // The fine window's texture (E58): a texel a fine sample, laid over the
    // world as a torus (GL_REPEAT), with the levels the heightfield bakes
    // for it, every one none until what the window holds is sent. A machine
    // whose textures are smaller than the window, or whose vertex stage
    // reads fewer than the seven the sun's depth program then would, draws
    // the heightfield from its detail as before E58, and is told once.
    const int side = heightfield.Spec().fineWindowSamples;
    if (heightfieldFineLimits[0] < side || heightfieldFineLimits[1] < kHeightfieldVertexSamplersWithFine)
    {
        LogService::Error("[SceneRenderer] A heightfield's fine window of " + std::to_string(side) +
                          " samples a side is not drawn: this machine's largest texture is " +
                          std::to_string(heightfieldFineLimits[0]) + " a side and its vertex stage reads " +
                          std::to_string(heightfieldFineLimits[1]) + " textures, where it needs " +
                          std::to_string(kHeightfieldVertexSamplersWithFine) + ".");
        cached.isFineRefused = true;
        return;
    }
    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::FineSamplesUnit);
    glGenTextures(1, &cached.fineSamples);
    glBindTexture(GL_TEXTURE_2D, cached.fineSamples);
    {
        // One vector of none for every level, the first's size, freed after.
        const std::vector<std::uint16_t> none(static_cast<size_t>(side) * static_cast<size_t>(side) * 4, 0);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        for (int level = 0; level < Heightfield::FineTextureLevels; ++level)
        {
            glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA16, side >> level, side >> level, 0, GL_RGBA, GL_UNSIGNED_SHORT,
                         none.data());
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, Heightfield::FineTextureLevels - 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    if (GLAD_GL_EXT_texture_filter_anisotropic || GLAD_GL_ARB_texture_filter_anisotropic)
    {
        GLfloat largestAnisotropy = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &largestAnisotropy);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY,
                        std::min(largestAnisotropy, kHeightfieldFineAnisotropy));
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    const size_t squaresSide = static_cast<size_t>(side / Heightfield::FineStepSamples);
    cached.fineSquareSent.assign(squaresSide * squaresSide, 0);
    heightfieldFineZeros.assign(
        static_cast<size_t>(Heightfield::FineStepSamples) * static_cast<size_t>(Heightfield::FineStepSamples) * 4, 0);
}

void SceneRenderer::UpdateHeightfieldFine(Heightfield& heightfield, CachedHeightfield& cached)
{
    // What changed in the fine window since the last frame (E58), baked and
    // sent a rectangle at a time, each inside one of the window's squares,
    // after the squares the window let go of are made none. The heightfield
    // keeps the texture's upper levels from one bake to the next, so every
    // rectangle it hands out is baked, and a copy that is new asks for all
    // of it again first.
    if (cached.isFineRefused)
    {
        // Nothing is bound and nothing tried again; what changed is still
        // taken, so the window's queue does not grow.
        heightfield.TakeFineChanges();
        return;
    }
    if (cached.fineSamples == 0)
    {
        MakeHeightfieldFine(heightfield, cached);
        if (cached.isFineRefused)
        {
            return;
        }
        heightfield.RepeatFineChanges();
    }
    Heightfield::FineChanges changes = heightfield.TakeFineChanges();
    if (!changes.isCleared && changes.clearedSquares.empty() && changes.rectangles.empty())
    {
        return;
    }
    const int side = heightfield.Spec().fineWindowSamples;
    const int step = Heightfield::FineStepSamples;
    const int squaresSide = side / step;
    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::FineSamplesUnit);
    glBindTexture(GL_TEXTURE_2D, cached.fineSamples);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    // A square's texels none at every level: only one something was sent
    // into holds anything.
    auto clearSquare = [&](int square)
    {
        if (square < 0 || square >= squaresSide * squaresSide ||
            cached.fineSquareSent[static_cast<size_t>(square)] == 0)
        {
            return;
        }
        const int squareX = square % squaresSide;
        const int squareZ = square / squaresSide;
        for (int level = 0; level < Heightfield::FineTextureLevels; ++level)
        {
            glTexSubImage2D(GL_TEXTURE_2D, level, (squareX * step) >> level, (squareZ * step) >> level, step >> level,
                            step >> level, GL_RGBA, GL_UNSIGNED_SHORT, heightfieldFineZeros.data());
        }
        cached.fineSquareSent[static_cast<size_t>(square)] = 0;
    };
    if (changes.isCleared)
    {
        for (int square = 0; square < squaresSide * squaresSide; ++square)
        {
            clearSquare(square);
        }
    }
    else
    {
        for (int square : changes.clearedSquares)
        {
            clearSquare(square);
        }
    }
    RasterObjectCounts& counts = LastRasterObjects();
    for (const HeightfieldRectangle& rectangle : changes.rectangles)
    {
        const std::chrono::steady_clock::time_point bakeStart = std::chrono::steady_clock::now();
        heightfield.BakeFine(rectangle, heightfieldFineTexels);
        const std::chrono::steady_clock::time_point sendStart = std::chrono::steady_clock::now();
        for (const Heightfield::FineTexels::Piece& piece : heightfieldFineTexels.pieces)
        {
            glTexSubImage2D(GL_TEXTURE_2D, piece.level, piece.x, piece.z, piece.width, piece.height, GL_RGBA,
                            GL_UNSIGNED_SHORT, heightfieldFineTexels.texels.data() + piece.first);
            if (piece.level == 0)
            {
                counts.heightfieldFineTexels += piece.width * piece.height;
                // The square the rectangle lies in, in the texture's own
                // places, as the window counts its cleared ones.
                const int square = (piece.z / step) * squaresSide + piece.x / step;
                cached.fineSquareSent[static_cast<size_t>(square)] = 1;
            }
        }
        const std::chrono::steady_clock::time_point sendEnd = std::chrono::steady_clock::now();
        counts.heightfieldFineSquares += heightfieldFineTexels.pieces.empty() ? 0 : 1;
        counts.heightfieldFineBakeMicroseconds +=
            static_cast<int>(std::chrono::duration_cast<std::chrono::microseconds>(sendStart - bakeStart).count());
        counts.heightfieldFineSendMicroseconds +=
            static_cast<int>(std::chrono::duration_cast<std::chrono::microseconds>(sendEnd - sendStart).count());
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
}

void SceneRenderer::ChooseHeightfieldFineNodes(const Heightfield& heightfield, CachedHeightfield& cached,
                                               PlacedHeightfield& placed, int finestLevel,
                                               const glm::mat4& cameraViewProjection)
{
    placed.fine = HeightfieldGlsl::FineUse();
    placed.fineNodes.clear();
    placed.fineSamples = 0;
    placed.castsFine = false;
    // Nothing reads the window with set_raster_debug's heightfieldFine or
    // heightfieldDetail off, on a machine that refused its texture, or
    // while no detail sample has a share: the heightfield is then drawn from
    // its detail by the path it was drawn by before E58.
    const RasterDebugSettings& debug = RasterDebug();
    if (!debug.heightfieldFine || !debug.heightfieldDetail || !heightfield.HasFine() || cached.fineSamples == 0 ||
        heightfield.FinePresentCount() <= 0)
    {
        cached.isFineReachSet = false;
        return;
    }
    const HeightfieldSpec& spec = heightfield.Spec();
    const int side = spec.fineWindowSamples;
    const float fineMetres = heightfield.FineSampleMetres();
    const glm::vec2 fieldMinimum(spec.originX, spec.originZ);
    const glm::vec2 fieldMaximum = fieldMinimum + glm::vec2(static_cast<float>(spec.samplesX - 1),
                                                            static_cast<float>(spec.samplesZ - 1)) * spec.sampleMetres;
    // A whole number divided, rounded down also under zero.
    auto floorDivide = [](int value, int divisor)
    {
        return (value >= 0) ? value / divisor : -((-value + divisor - 1) / divisor);
    };
    placed.fineSamples = cached.fineSamples;
    HeightfieldGlsl::FineUse& fine = placed.fine;
    fine.isOn = true;
    fine.isFollowed = debug.heightfieldFineMarch;
    fine.sampleMetres = fineMetres;
    // What its texels count their heights from, in metres over the lowest
    // (E86).
    fine.base = heightfield.DetailRange() * static_cast<float>(heightfield.FineBaseUnits()) / 65535.0f;
    fine.side = side;
    // The nodes' reach is never handed to a shader as none, which divides by
    // it: the least, until the nodes are chosen below.
    fine.nodeReach = glm::vec2(kHeightfieldFineWholeWithin, 1.0f) * kHeightfieldFineLeastReachMetres;
    // The first texel's corner a whole window under the window's own first
    // sample, so a place counted from it is never under zero, where a
    // shader's whole numbers and its fractions round the other way.
    const glm::ivec2 corner = heightfield.FineCorner();
    fine.anchor = fieldMinimum + glm::vec2(static_cast<float>((floorDivide(corner.x, side) - 1) * side),
                                           static_cast<float>((floorDivide(corner.y, side) - 1) * side)) * fineMetres;
    const float windowReach = heightfield.FineWindowReachMetres();
    fine.reach = glm::vec2(kHeightfieldFineWholeWithin, 1.0f) * windowReach;
    const HeightfieldBank& bank = heightfield.Bank();
    fine.bank = glm::vec3(bank.floorMetres, bank.footMetres, bank.topMetres);
    fine.bankLight = glm::vec4(bank.shadow, bank.shade, bank.faceShade, bank.faceGain);
    RasterObjectCounts& counts = LastRasterObjects();
    counts.heightfieldFinePresent += heightfield.FinePresentCount();

    // The fine nodes: they need the finest level's quad to be a detail
    // sample across, since a fine node stands in a sixteenth of that level's
    // node and gives way to that level's own points.
    const int most = heightfield.MostFineNodes();
    const float reach = heightfield.FineReachMetres();
    const float leafMetres = static_cast<float>(Heightfield::NodeSamples) * spec.sampleMetres;
    const float parentSize = std::ldexp(leafMetres, finestLevel);
    const float finestRange = kHeightfieldFirstRangeInNodes * parentSize;
    // The very numbers a node of that level is given (ChooseHeightfieldNodes):
    // a fine point that has given way whole is drawn by them.
    fine.morph = glm::vec2(kHeightfieldMorphStart * finestRange, finestRange);
    const float tileMetres = static_cast<float>(Heightfield::FineTileSamples) * fineMetres;
    const bool isQuadADetailSample =
        finestLevel < 0 && std::abs(parentSize / static_cast<float>(HeightfieldGlsl::PatchQuads) -
                                    spec.detailSampleMetres) <= 1e-4f * spec.detailSampleMetres;
    // No farther than the game says; inside where the finest level's own
    // points begin to slide, so a fine node's parent is a whole node of
    // that level that stands still; and inside what the window holds whole,
    // less a tile.
    const float insideSlide = kHeightfieldMorphStart * finestRange - kHeightfieldFineInsideSlideMetres;
    const float insideWindow = kHeightfieldFineWholeWithin * windowReach - tileMetres;
    const float reachLimit = std::min(reach, std::min(insideSlide, insideWindow));
    if (most <= 0 || !isQuadADetailSample || !(reachLimit > 0.0f))
    {
        cached.isFineReachSet = false;
        return;
    }

    // A tile is a sixteenth of its parent: a quarter of that node's side.
    static_assert(HeightfieldGlsl::PatchQuads / Heightfield::FineTileCells == 4,
                  "A fine tile is a sixteenth of a node of the detail's own level.");
    const int tilesPerNodeSide = HeightfieldGlsl::PatchQuads / Heightfield::FineTileCells;
    // Tiles are counted from the heightfield's origin and stand half a
    // detail sample over, as the grid does (HeightfieldGlsl).
    const glm::vec2 tileOrigin = fieldMinimum + glm::vec2(0.5f * spec.detailSampleMetres);
    const float span = reachLimit + tileMetres;
    const int firstTileX = static_cast<int>(std::floor((heightfieldEye.x - span - tileOrigin.x) / tileMetres));
    const int lastTileX = static_cast<int>(std::floor((heightfieldEye.x + span - tileOrigin.x) / tileMetres));
    const int firstTileZ = static_cast<int>(std::floor((heightfieldEye.z - span - tileOrigin.y) / tileMetres));
    const int lastTileZ = static_cast<int>(std::floor((heightfieldEye.z + span - tileOrigin.y) / tileMetres));
    const glm::ivec2 leaves = cached.nodeCounts[0];
    const int levelsBelow = -finestLevel;
    const float bankHeight = std::max(bank.topMetres - bank.floorMetres, 0.0f);
    std::vector<HeightfieldFineNode>& candidates = placed.fineNodes;
    for (int tileZ = firstTileZ; tileZ <= lastTileZ; ++tileZ)
    {
        for (int tileX = firstTileX; tileX <= lastTileX; ++tileX)
        {
            if (heightfield.FineTilePresent(tileX, tileZ) <= 0)
            {
                continue;
            }
            // Its parent must be a node there is (ChooseHeightfieldNodes'
            // `exists`): inside the level 0 nodes, its corner on the
            // heightfield.
            const glm::ivec2 parent(floorDivide(tileX, tilesPerNodeSide), floorDivide(tileZ, tilesPerNodeSide));
            const glm::vec2 parentCorner =
                fieldMinimum + glm::vec2(static_cast<float>(parent.x), static_cast<float>(parent.y)) * parentSize;
            if (parent.x < 0 || parent.y < 0 || (parent.x >> levelsBelow) >= leaves.x ||
                (parent.y >> levelsBelow) >= leaves.y || parentCorner.x >= fieldMaximum.x ||
                parentCorner.y >= fieldMaximum.y)
            {
                continue;
            }
            // Its own box: the heights its detail samples and its fine
            // samples with a share lie between, or its level 0 node's where
            // a chunk it touches keeps no detail; a bank's height lower,
            // since ground under a bank's foot is drawn at the floor, and a
            // centimetre higher. A fine node's points stay inside its
            // square, wherever they slide. With the 32 m node's span for a
            // box, tiles beside and behind the eye on a dune's flank passed
            // the view's test, and every cascade took them.
            const glm::vec2 tileCorner =
                tileOrigin + glm::vec2(static_cast<float>(tileX), static_cast<float>(tileZ)) * tileMetres;
            float lowest = 0.0f;
            float highest = 0.0f;
            if (!heightfield.FineTileHeights(tileX, tileZ, lowest, highest))
            {
                const glm::ivec2 leaf = glm::clamp(glm::ivec2(glm::floor((tileCorner - fieldMinimum) / leafMetres)),
                                                   glm::ivec2(0), leaves - 1);
                const size_t leafIndex =
                    static_cast<size_t>(leaf.y) * static_cast<size_t>(leaves.x) + static_cast<size_t>(leaf.x);
                const glm::vec2 heights = cached.nodeHeights[0][leafIndex];
                lowest = heights.x;
                highest = heights.y;
            }
            HeightfieldFineNode node;
            node.parentCorner = parentCorner;
            node.parentSize = parentSize;
            node.level = finestLevel;
            node.place = glm::ivec2(tileX, tileZ) - parent * tilesPerNodeSide;
            node.mask = 0;
            node.tileX = tileX;
            node.tileZ = tileZ;
            node.boxMinimum = glm::vec3(tileCorner.x, lowest - bankHeight, tileCorner.y);
            node.boxMaximum = glm::vec3(tileCorner.x + tileMetres, highest + kHeightfieldFineBoxAboveMetres,
                                        tileCorner.y + tileMetres);
            // Only tiles the view holds are counted, their boxes grown so
            // that a tile that is a node never has a side on screen beside
            // a tile left out for being off it.
            const glm::vec3 grown(kHeightfieldFineViewMarginMetres, 0.0f, kHeightfieldFineViewMarginMetres);
            if (IsBoxOutsideView(cameraViewProjection, node.boxMinimum - grown, node.boxMaximum + grown))
            {
                continue;
            }
            // As a node's nearness is measured (ChooseHeightfieldNodes).
            const glm::vec3 nearest = glm::clamp(heightfieldEye, node.boxMinimum, node.boxMaximum);
            node.distance = glm::length(nearest - heightfieldEye);
            if (node.distance <= reachLimit)
            {
                candidates.push_back(node);
            }
        }
    }
    auto isNearer = [](const HeightfieldFineNode& first, const HeightfieldFineNode& second)
    {
        if (first.distance != second.distance)
        {
            return first.distance < second.distance;
        }
        if (first.tileZ != second.tileZ)
        {
            return first.tileZ < second.tileZ;
        }
        return first.tileX < second.tileX;
    };
    std::sort(candidates.begin(), candidates.end(), isNearer);
    // The reach is drawn in to the distance of the last node there is room
    // for, and let out again, a fiftieth of it a frame, so that tiles do
    // not come and go at its rim by the frame; a frame that follows one in
    // which the window was not read, or had no room for nodes, starts where
    // it should stand. It is never past the limit: no candidate is, so when
    // a game lowers its reach the nodes' give-way comes in with it at once,
    // where a reach still on its way down would end them at the limit with
    // none.
    float target = reachLimit;
    if (candidates.size() > static_cast<size_t>(most))
    {
        target = candidates[static_cast<size_t>(most) - 1].distance;
    }
    if (!cached.isFineReachSet)
    {
        cached.fineReachNow = target;
        cached.isFineReachSet = true;
    }
    else
    {
        const float mostMoved = reachLimit / kHeightfieldFineReachFrames;
        cached.fineReachNow = std::min(cached.fineReachNow, reachLimit);
        cached.fineReachNow += glm::clamp(target - cached.fineReachNow, -mostMoved, mostMoved);
    }
    // While the reach is on its way in, up to a quarter more than the most
    // are drawn, so that the frame drops none that the reach has not yet
    // given up.
    size_t kept = 0;
    const size_t mostKept = static_cast<size_t>(most + most / 4);
    while (kept < candidates.size() && kept < mostKept && candidates[kept].distance <= cached.fineReachNow)
    {
        ++kept;
    }
    candidates.resize(kept);

    // Each node's mask: a bit for each of the eight tiles round it that is
    // not a node, looked up in a byte a tile of the square of tiles in
    // reach and one more either way.
    const int gridSide = std::max(lastTileX - firstTileX, lastTileZ - firstTileZ) + 3;
    heightfieldFineTileGrid.assign(static_cast<size_t>(gridSide) * static_cast<size_t>(gridSide), 0);
    auto gridAt = [&](int tileX, int tileZ) -> std::uint8_t&
    {
        return heightfieldFineTileGrid[static_cast<size_t>(tileZ - firstTileZ + 1) * static_cast<size_t>(gridSide) +
                                       static_cast<size_t>(tileX - firstTileX + 1)];
    };
    for (const HeightfieldFineNode& node : placed.fineNodes)
    {
        gridAt(node.tileX, node.tileZ) = 1;
    }
    // HeightfieldFineCoarsen's bits, in their order: the sides toward -X,
    // +X, -Z and +Z, then the corners at (-X, -Z), (+X, -Z), (-X, +Z) and
    // (+X, +Z).
    static const int kNeighbours[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (HeightfieldFineNode& node : placed.fineNodes)
    {
        for (int neighbour = 0; neighbour < 8; ++neighbour)
        {
            if (gridAt(node.tileX + kNeighbours[neighbour][0], node.tileZ + kNeighbours[neighbour][1]) == 0)
            {
                node.mask |= 1 << neighbour;
            }
        }
    }
    // Never none, as above.
    const float reachNow = std::max(cached.fineReachNow, kHeightfieldFineLeastReachMetres);
    fine.nodeReach = glm::vec2(kHeightfieldFineWholeWithin, 1.0f) * reachNow;
    counts.heightfieldFineReachMetres = std::max(counts.heightfieldFineReachMetres, cached.fineReachNow);
}

void SceneRenderer::ChooseHeightfieldNodes(const Heightfield& heightfield, const CachedHeightfield& cached, int level,
                                           int nodeX, int nodeZ, int finestLevel, std::vector<HeightfieldNode>& outNodes)
{
    // CDLOD's choice (HeightfieldGlsl): a node is drawn whole where none of
    // its children is near enough for the level below, and otherwise each
    // child near enough is chosen from in turn, and each other one drawn as
    // a quarter of this node, at this level. With detail the levels go on
    // below 0 (E19a), a level -n node a 2^n-th of a level 0 one, its box
    // the level 0 node's over it.
    const HeightfieldSpec& spec = heightfield.Spec();
    const float leafMetres = static_cast<float>(Heightfield::NodeSamples) * spec.sampleMetres;
    glm::vec2 fieldMinimum(spec.originX, spec.originZ);
    glm::vec2 fieldMaximum = fieldMinimum + glm::vec2(static_cast<float>(spec.samplesX - 1),
                                                      static_cast<float>(spec.samplesZ - 1)) * spec.sampleMetres;
    auto sizeOf = [&](int ofLevel)
    {
        return std::ldexp(leafMetres, ofLevel);
    };
    auto rangeOf = [&](int ofLevel)
    {
        return kHeightfieldFirstRangeInNodes * sizeOf(ofLevel);
    };
    // Past its sides, where ground is drawn there (E90): nodes out to a
    // top-level node's width on every side, of no level finer than the
    // samples', their boxes from the ground's lowest out there to the
    // highest of all.
    const bool isBeyondDrawn = heightfield.Beyond().isDrawn;
    const int topLevel = cached.levelCount - 1;
    const glm::vec2 beyondHeights(heightfield.BeyondLowest(),
                                  std::max(cached.nodeHeights[topLevel][0].y,
                                           heightfield.Beyond().shoreMetres + heightfield.Beyond().footMetres));
    auto isOnGrid = [&](int ofLevel, int x, int z)
    {
        return x >= 0 && z >= 0 && x < cached.nodeCounts[ofLevel].x && z < cached.nodeCounts[ofLevel].y;
    };
    // Whether a node of the level is there: inside the counts, and for a
    // level below 0, its corner on the heightfield.
    auto exists = [&](int ofLevel, int x, int z)
    {
        if (ofLevel >= 0)
        {
            if (isOnGrid(ofLevel, x, z))
            {
                return true;
            }
            if (!isBeyondDrawn)
            {
                return false;
            }
            const int across = 1 << (topLevel - ofLevel);
            return x >= -across && z >= -across && x < (cached.nodeCounts[topLevel].x + 1) * across &&
                   z < (cached.nodeCounts[topLevel].y + 1) * across;
        }
        int shift = -ofLevel;
        return x >= 0 && z >= 0 && (x >> shift) < cached.nodeCounts[0].x && (z >> shift) < cached.nodeCounts[0].y &&
               fieldMinimum.x + static_cast<float>(x) * sizeOf(ofLevel) < fieldMaximum.x &&
               fieldMinimum.y + static_cast<float>(z) * sizeOf(ofLevel) < fieldMaximum.y;
    };
    auto boxOf = [&](int ofLevel, int x, int z, glm::vec3& outMinimum, glm::vec3& outMaximum)
    {
        float size = sizeOf(ofLevel);
        glm::vec2 corner = fieldMinimum + glm::vec2(static_cast<float>(x), static_cast<float>(z)) * size;
        glm::vec2 far = isBeyondDrawn ? corner + size : glm::min(corner + size, fieldMaximum);
        int heightsLevel = std::max(ofLevel, 0);
        int shift = heightsLevel - ofLevel;
        glm::vec2 heights = beyondHeights;
        if (isOnGrid(heightsLevel, x >> shift, z >> shift))
        {
            heights = cached.nodeHeights[heightsLevel][static_cast<size_t>(z >> shift) *
                                                           static_cast<size_t>(cached.nodeCounts[heightsLevel].x) +
                                                       static_cast<size_t>(x >> shift)];
            // One reaching past a side holds some of the ground out there.
            if (isBeyondDrawn && (far.x > fieldMaximum.x || far.y > fieldMaximum.y))
            {
                heights.x = std::min(heights.x, beyondHeights.x);
            }
        }
        outMinimum = glm::vec3(corner.x, heights.x, corner.y);
        outMaximum = glm::vec3(far.x, heights.y, far.y);
    };
    auto isNear = [&](const glm::vec3& minimum, const glm::vec3& maximum, float range)
    {
        glm::vec3 nearest = glm::clamp(heightfieldEye, minimum, maximum);
        glm::vec3 offset = nearest - heightfieldEye;
        return glm::dot(offset, offset) <= range * range;
    };
    auto add = [&](int part, const glm::vec3& minimum, const glm::vec3& maximum)
    {
        HeightfieldNode node;
        float size = sizeOf(level);
        node.corner = fieldMinimum + glm::vec2(static_cast<float>(nodeX), static_cast<float>(nodeZ)) * size;
        node.size = size;
        node.level = level;
        node.part = part;
        // The top level has no level to slide onto.
        node.morph = (level == cached.levelCount - 1)
                         ? glm::vec2(1e30f, 2e30f)
                         : glm::vec2(kHeightfieldMorphStart * rangeOf(level), rangeOf(level));
        node.boxMinimum = minimum;
        node.boxMaximum = maximum;
        outNodes.push_back(node);
    };

    glm::vec3 minimum;
    glm::vec3 maximum;
    boxOf(level, nodeX, nodeZ, minimum, maximum);
    if (level == finestLevel)
    {
        add(-1, minimum, maximum);
        return;
    }
    bool hasNearChild = false;
    for (int child = 0; child < 4 && !hasNearChild; ++child)
    {
        int childX = nodeX * 2 + child % 2;
        int childZ = nodeZ * 2 + child / 2;
        if (exists(level - 1, childX, childZ))
        {
            glm::vec3 childMinimum;
            glm::vec3 childMaximum;
            boxOf(level - 1, childX, childZ, childMinimum, childMaximum);
            hasNearChild = isNear(childMinimum, childMaximum, rangeOf(level - 1));
        }
    }
    if (!hasNearChild)
    {
        add(-1, minimum, maximum);
        return;
    }
    for (int child = 0; child < 4; ++child)
    {
        int childX = nodeX * 2 + child % 2;
        int childZ = nodeZ * 2 + child / 2;
        if (!exists(level - 1, childX, childZ))
        {
            continue;
        }
        glm::vec3 childMinimum;
        glm::vec3 childMaximum;
        boxOf(level - 1, childX, childZ, childMinimum, childMaximum);
        if (isNear(childMinimum, childMaximum, rangeOf(level - 1)))
        {
            ChooseHeightfieldNodes(heightfield, cached, level - 1, childX, childZ, finestLevel, outNodes);
        }
        else
        {
            add(child, childMinimum, childMaximum);
        }
    }
}

void SceneRenderer::ChooseHeightfieldBeyondNodes(const Heightfield& heightfield, const CachedHeightfield& cached,
                                                 int finestLevel, std::vector<HeightfieldNode>& outNodes)
{
    // The top-level nodes round the heightfield's own (E90), each chosen
    // from as the heightfield's are, where ground is drawn past its sides.
    if (!heightfield.Beyond().isDrawn)
    {
        return;
    }
    const int topLevel = cached.levelCount - 1;
    const glm::ivec2 counts = cached.nodeCounts[topLevel];
    for (int z = -1; z <= counts.y; ++z)
    {
        for (int x = -1; x <= counts.x; ++x)
        {
            if (x >= 0 && z >= 0 && x < counts.x && z < counts.y)
            {
                continue;
            }
            ChooseHeightfieldNodes(heightfield, cached, topLevel, x, z, finestLevel, outNodes);
        }
    }
}

void SceneRenderer::SplitHeightfieldNodes(const CachedHeightfield& cached, const Heightfield& heightfield,
                                          std::vector<HeightfieldNode>& nodes,
                                          const std::vector<HeightfieldFineNode>& fineNodes)
{
    // A fine node takes the place of a sixteenth of the node of the detail's
    // own level it lies in (E58), so that node is drawn round it: a quarter
    // of it that holds no fine node as a quarter, and of a quarter that
    // holds one, each sixteenth that is not a fine node. Such a node is in
    // the list whole: the finest level's always are (ChooseHeightfieldNodes).
    if (fineNodes.empty())
    {
        return;
    }
    const HeightfieldSpec& spec = heightfield.Spec();
    glm::vec2 fieldMinimum(spec.originX, spec.originZ);
    glm::vec2 fieldMaximum = fieldMinimum + glm::vec2(static_cast<float>(spec.samplesX - 1),
                                                      static_cast<float>(spec.samplesZ - 1)) * spec.sampleMetres;
    // A node's side in sixteenths: two quarters of two sixteenths each, the
    // quarters and a quarter's sixteenths both counted along X and then
    // along Z, as the patch's indices are laid (MakeHeightfieldPatch).
    const int sixteenthsPerSide = 4;
    // With detail a node's grid stands half a detail sample over from its
    // corner (HeightfieldGlsl's HeightfieldVertex, E22), so a part draws
    // that far past its square toward +X and +Z, and its box reaches as far:
    // a pass leaves a part out by its box (DrawHeightfieldNodes), and one
    // left out while that strip is in the picture would leave ground undrawn
    // that the node, whole and in the pass by its larger box, drew. With
    // set_raster_debug's heightfieldDetail off the grid does not stand over,
    // and the box is that much too large, which leaves nothing out.
    const float gridOffsetMetres = heightfield.HasDetail() ? 0.5f * spec.detailSampleMetres : 0.0f;
    // The level 0 nodes, a side in metres and how many across X and Z: a
    // finer node's box takes its heights from the one over it (boxOf, in
    // ChooseHeightfieldNodes), and a part's from each it is drawn from.
    const float leafMetres = static_cast<float>(Heightfield::NodeSamples) * spec.sampleMetres;
    const glm::ivec2 leaves = cached.nodeCounts[0];
    // Which of them a place lies in, a place off the heightfield held to it.
    auto leafAt = [&](const glm::vec2& place)
    {
        return glm::clamp(glm::ivec2(glm::floor((place - fieldMinimum) / leafMetres)), glm::ivec2(0), leaves - 1);
    };
    std::vector<HeightfieldNode> split;
    split.reserve(nodes.size() + static_cast<size_t>(kHeightfieldSixteenths));
    for (const HeightfieldNode& node : nodes)
    {
        // Which of its sixteen are fine nodes, a quarter after another.
        bool isFine[kHeightfieldSixteenths] = {};
        bool holdsFine = false;
        if (node.part == -1 && node.level == cached.finestLevel)
        {
            for (const HeightfieldFineNode& fineNode : fineNodes)
            {
                // Two corners of one level are a whole node apart, so within
                // a quarter of one they are the same corner, however each
                // was worked out.
                glm::vec2 apart = glm::abs(fineNode.parentCorner - node.corner);
                bool isInThisNode = fineNode.level == node.level && std::max(apart.x, apart.y) < 0.25f * node.size &&
                                    fineNode.place.x >= 0 && fineNode.place.x < sixteenthsPerSide &&
                                    fineNode.place.y >= 0 && fineNode.place.y < sixteenthsPerSide;
                if (!isInThisNode)
                {
                    continue;
                }
                int quarter = (fineNode.place.y / 2) * 2 + fineNode.place.x / 2;
                int which = (fineNode.place.y % 2) * 2 + fineNode.place.x % 2;
                isFine[quarter * kHeightfieldSixteenthsPerQuarter + which] = true;
                holdsFine = true;
            }
        }
        if (!holdsFine)
        {
            split.push_back(node);
            continue;
        }
        // A part of the node, `side` sixteenths a side from the sixteenth at
        // `column` and `row`: its box is the node's, cut to the part's
        // square and grown toward +X and +Z by what the grid stands over
        // (gridOffsetMetres), between the heights of every level 0 node the
        // part is drawn from. One whose corner is off the heightfield is
        // left out, as a child that is not there is (ChooseHeightfieldNodes).
        const float sixteenthMetres = node.size / static_cast<float>(sixteenthsPerSide);
        // How far round a point the vertex stage reads its height from, at
        // the most (HeightfieldGlsl's HeightfieldVertex): Catmull-Rom's
        // sixteen detail samples round it, and the next level's spread for
        // a point sliding onto that level, each within two of the node's
        // quads.
        const float readReachMetres = 2.0f * node.size / static_cast<float>(HeightfieldGlsl::PatchQuads);
        auto addPart = [&](int part, int column, int row, int side)
        {
            glm::vec2 corner =
                node.corner + glm::vec2(static_cast<float>(column), static_cast<float>(row)) * sixteenthMetres;
            if (corner.x >= fieldMaximum.x || corner.y >= fieldMaximum.y)
            {
                return;
            }
            glm::vec2 far =
                glm::min(corner + static_cast<float>(side) * sixteenthMetres + gridOffsetMetres, fieldMaximum);
            // The node's heights are its level 0 node's alone, and a part on
            // that node's side is drawn from the ground past it too: its
            // last column and row stand on the next node's, and a point's
            // height is read from as far as readReachMetres round it. Left
            // at the node's heights, a part of level ground whose last
            // column climbs the foot of a bank just past its level 0 node
            // would be left out of a pass by its box while that foot is in
            // the picture, where the node, whole and in the pass by its
            // larger box, drew it. So its heights are joined with those of
            // every level 0 node within that reach of where its points
            // stand.
            glm::ivec2 firstLeaf = leafAt(corner - readReachMetres);
            glm::ivec2 lastLeaf = leafAt(far + readReachMetres);
            glm::vec2 heights(node.boxMinimum.y, node.boxMaximum.y);
            for (int leafZ = firstLeaf.y; leafZ <= lastLeaf.y; ++leafZ)
            {
                for (int leafX = firstLeaf.x; leafX <= lastLeaf.x; ++leafX)
                {
                    size_t leaf =
                        static_cast<size_t>(leafZ) * static_cast<size_t>(leaves.x) + static_cast<size_t>(leafX);
                    glm::vec2 leafHeights = cached.nodeHeights[0][leaf];
                    heights = glm::vec2(std::min(heights.x, leafHeights.x), std::max(heights.y, leafHeights.y));
                }
            }
            HeightfieldNode piece = node;
            piece.part = part;
            piece.boxMinimum = glm::vec3(corner.x, heights.x, corner.y);
            piece.boxMaximum = glm::vec3(far.x, heights.y, far.y);
            split.push_back(piece);
        };
        for (int quarter = 0; quarter < kHeightfieldQuarters; ++quarter)
        {
            // The quarter's first sixteenth along X and along Z.
            int quarterColumn = (quarter % 2) * 2;
            int quarterRow = (quarter / 2) * 2;
            const bool* isFineInQuarter = isFine + quarter * kHeightfieldSixteenthsPerQuarter;
            bool quarterHoldsFine = false;
            for (int which = 0; which < kHeightfieldSixteenthsPerQuarter; ++which)
            {
                quarterHoldsFine = quarterHoldsFine || isFineInQuarter[which];
            }
            if (!quarterHoldsFine)
            {
                addPart(quarter, quarterColumn, quarterRow, 2);
                continue;
            }
            for (int which = 0; which < kHeightfieldSixteenthsPerQuarter; ++which)
            {
                if (!isFineInQuarter[which])
                {
                    addPart(kHeightfieldQuarters + quarter * kHeightfieldSixteenthsPerQuarter + which,
                            quarterColumn + which % 2, quarterRow + which / 2, 1);
                }
            }
        }
    }
    nodes.swap(split);
}

const SceneRenderer::PlacedHeightfield* SceneRenderer::PlacedHeightfieldOf(const Heightfield* heightfield) const
{
    for (const PlacedHeightfield& placed : placedHeightfields)
    {
        if (placed.heightfield == heightfield)
        {
            return &placed;
        }
    }
    return nullptr;
}

void SceneRenderer::DrawHeightfieldNodes(const PlacedHeightfield& placed, const std::vector<HeightfieldNode>& nodes,
                                         const std::vector<HeightfieldFineNode>& fineNodes,
                                         const HeightfieldGlsl::Locations& locations,
                                         const glm::mat4& cullViewProjection, int casterCascade)
{
    // The nodes the view can see: the fine ones first, the nearest ground
    // there is, then the whole ones, then a quarter after another and then
    // a sixteenth after another (E58), each group drawn in one call: a
    // node's group is its part plus one. Into a cascade, only those whose
    // shadow can reach the slice it shadows (E19c), as an object's.
    heightfieldNodeStream.clear();
    // The view's test, and a cascade's, of a node's box.
    auto isLeftOut = [&](const glm::vec3& boxMinimum, const glm::vec3& boxMaximum)
    {
        if (IsBoxOutsideView(cullViewProjection, boxMinimum, boxMaximum))
        {
            return true;
        }
        if (casterCascade >= 0)
        {
            glm::vec4 sphere(0.5f * (boxMinimum + boxMaximum), 0.5f * glm::length(boxMaximum - boxMinimum));
            return shadowMap.IsCasterOutside(casterCascade, sphere);
        }
        return false;
    };
    // A fine node brings its parent's corner, size and level, and in the
    // place of a node's slide its own place among that parent's sixteen and
    // the mask of its neighbours (HeightfieldGlsl's HeightfieldFineVertex).
    GLsizei fineNodeCount = 0;
    for (const HeightfieldFineNode& fineNode : fineNodes)
    {
        if (isLeftOut(fineNode.boxMinimum, fineNode.boxMaximum))
        {
            continue;
        }
        heightfieldNodeStream.insert(heightfieldNodeStream.end(),
                                     {fineNode.parentCorner.x, fineNode.parentCorner.y, fineNode.parentSize,
                                      static_cast<float>(fineNode.level), static_cast<float>(fineNode.place.x),
                                      static_cast<float>(fineNode.place.y), static_cast<float>(fineNode.mask), 0.0f});
        ++fineNodeCount;
    }
    // How many nodes the list holds for each group, before any is culled: a
    // frame has none for most groups, and such a group is not looked for.
    int listed[kHeightfieldNodeGroups] = {};
    for (const HeightfieldNode& node : nodes)
    {
        ++listed[node.part + 1];
    }
    size_t firstNode[kHeightfieldNodeGroups] = {};
    GLsizei nodeCount[kHeightfieldNodeGroups] = {};
    for (int group = 0; group < kHeightfieldNodeGroups; ++group)
    {
        firstNode[group] = heightfieldNodeStream.size() / 8;
        if (listed[group] == 0)
        {
            continue;
        }
        for (const HeightfieldNode& node : nodes)
        {
            if (node.part != group - 1 || isLeftOut(node.boxMinimum, node.boxMaximum))
            {
                continue;
            }
            heightfieldNodeStream.insert(heightfieldNodeStream.end(),
                                         {node.corner.x, node.corner.y, node.size, static_cast<float>(node.level),
                                          node.morph.x, node.morph.y, 0.0f, 0.0f});
            ++nodeCount[group];
        }
    }
    if (heightfieldNodeStream.empty())
    {
        return;
    }

    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::SamplesUnit);
    glBindTexture(GL_TEXTURE_2D, placed.samples);
    if (placed.detailChunks != 0)
    {
        glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailChunksUnit);
        glBindTexture(GL_TEXTURE_2D, placed.detailChunks);
        glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::DetailSamplesUnit);
        glBindTexture(GL_TEXTURE_2D_ARRAY, placed.detailSamples);
    }
    if (placed.fineSamples != 0)
    {
        glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::FineSamplesUnit);
        glBindTexture(GL_TEXTURE_2D, placed.fineSamples);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(heightfieldPatchVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, heightfieldNodeBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(heightfieldNodeStream.size() * sizeof(float)),
                 heightfieldNodeStream.data(), GL_STREAM_DRAW);
    // A sixteenth's indices in the patch, which holds them a sixteenth after
    // another (MakeHeightfieldPatch).
    const GLsizei sixteenthIndices = 6 * (HeightfieldGlsl::PatchQuads / 4) * (HeightfieldGlsl::PatchQuads / 4);
    // What is drawn of it is counted (E58, get_state's game.render.heightfield):
    // the picture's nodes and their triangles, or this cascade's. PlaceObjects
    // set the counts to none before the frame's first pass.
    static_assert(static_cast<int>(sizeof(RasterObjectCounts::heightfieldCastNodes) / sizeof(int)) >=
                      SunShadowMap::MaximumCascades,
                  "Every cascade has a count of its own.");
    RasterObjectCounts& counts = LastRasterObjects();
    auto countDrawn = [&](GLsizei drawnNodeCount, GLsizei indexCount, bool areFine)
    {
        const int drawnNodes = static_cast<int>(drawnNodeCount);
        const int drawnTriangles = drawnNodes * static_cast<int>(indexCount / 3);
        if (casterCascade < 0)
        {
            counts.heightfieldNodes += drawnNodes;
            counts.heightfieldTriangles += drawnTriangles;
            counts.heightfieldFineNodes += areFine ? drawnNodes : 0;
        }
        else if (casterCascade < SunShadowMap::MaximumCascades)
        {
            counts.heightfieldCastNodes[casterCascade] += drawnNodes;
            counts.heightfieldCastTriangles[casterCascade] += drawnTriangles;
            counts.heightfieldFineCastNodes[casterCascade] += areFine ? drawnNodes : 0;
        }
    };
    if (fineNodeCount > 0)
    {
        // The fine nodes, the stream's first, all of the patch each. With
        // set_raster_debug's heightfieldFineRepeats they are drawn over that
        // many times, to price them: the depth test (less) passes none of a
        // repeat's pixels, so what a repeat costs is the vertex stage's.
        // They are counted once however often they are drawn.
        for (GLuint column = 0; column < 2; ++column)
        {
            glVertexAttribPointer(MeshAttribute::InstanceModel + column, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                                  reinterpret_cast<const void*>(column * 4 * sizeof(float)));
        }
        const GLsizei indexCount = kHeightfieldSixteenths * sixteenthIndices;
        const int repeats =
            std::clamp(RasterDebug().heightfieldFineRepeats, 1, RasterDebugSettings::MostHeightfieldFineRepeats);
        locations.UseFineNodes(true);
        for (int repeat = 0; repeat < repeats; ++repeat)
        {
            glDrawElementsInstanced(GL_TRIANGLES, indexCount, GL_UNSIGNED_SHORT, nullptr, fineNodeCount);
        }
        locations.UseFineNodes(false);
        countDrawn(fineNodeCount, indexCount, true);
    }
    for (int group = 0; group < kHeightfieldNodeGroups; ++group)
    {
        if (nodeCount[group] == 0)
        {
            continue;
        }
        for (GLuint column = 0; column < 2; ++column)
        {
            glVertexAttribPointer(MeshAttribute::InstanceModel + column, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                                  reinterpret_cast<const void*>((firstNode[group] * 8 + column * 4) * sizeof(float)));
        }
        // The group's range of those indices: all of them for the whole
        // nodes, a quarter's four sixteenths, or one sixteenth's.
        GLsizei indexCount = kHeightfieldSixteenths * sixteenthIndices;
        size_t firstIndex = 0;
        if (group > kHeightfieldQuarters)
        {
            indexCount = sixteenthIndices;
            firstIndex = static_cast<size_t>(group - 1 - kHeightfieldQuarters) * static_cast<size_t>(sixteenthIndices);
        }
        else if (group > 0)
        {
            indexCount = kHeightfieldSixteenthsPerQuarter * sixteenthIndices;
            firstIndex = static_cast<size_t>(group - 1) * static_cast<size_t>(indexCount);
        }
        glDrawElementsInstanced(GL_TRIANGLES, indexCount, GL_UNSIGNED_SHORT,
                                reinterpret_cast<const void*>(firstIndex * sizeof(GLushort)), nodeCount[group]);
        countDrawn(nodeCount[group], indexCount, false);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void SceneRenderer::ReleaseUnheldHeightfields()
{
    for (auto& cached : heightfieldCache)
    {
        cached.second.isHeld = false;
    }
    auto holders = scene.GetRegistry().view<HeightfieldComponent>();
    for (entt::entity entity : holders)
    {
        const HeightfieldComponent& held = holders.get<HeightfieldComponent>(entity);
        if (held.heightfield == nullptr)
        {
            continue;
        }
        auto cached = heightfieldCache.find(held.heightfield->Id());
        if (cached != heightfieldCache.end())
        {
            cached->second.isHeld = true;
        }
    }
    for (auto cached = heightfieldCache.begin(); cached != heightfieldCache.end();)
    {
        if (cached->second.isHeld)
        {
            ++cached;
            continue;
        }
        ReleaseHeightfieldCopy(cached->second);
        cached = heightfieldCache.erase(cached);
    }
}

SceneRenderer::~SceneRenderer()
{
    for (auto& cached : generatedMeshCache)
    {
        cached.second.mesh.Release();
    }
    generatedMeshCache.clear();
    for (auto& skinned : skinnedObjects)
    {
        SkinningPass::ReleaseTarget(skinned.second.mesh);
    }
    skinnedObjects.clear();
    skinningPass.Shutdown();
    for (auto& cached : groundLayerCache)
    {
        ReleaseGroundLayer(cached.second);
    }
    groundLayerCache.clear();
    if (instanceBuffer != 0)
    {
        glDeleteBuffers(1, &instanceBuffer);
        instanceBuffer = 0;
    }
    ReleaseLampClusters();
    if (deferredBackdropTexture != 0)
    {
        glDeleteTextures(1, &deferredBackdropTexture);
        glDeleteFramebuffers(1, &deferredBackdropFramebuffer);
        deferredBackdropTexture = 0;
        deferredBackdropFramebuffer = 0;
    }
    for (auto& cached : heightfieldCache)
    {
        ReleaseHeightfieldCopy(cached.second);
    }
    heightfieldCache.clear();
    for (GLuint* buffer : {&heightfieldPatchVertices, &heightfieldPatchIndices, &heightfieldNodeBuffer})
    {
        if (*buffer != 0)
        {
            glDeleteBuffers(1, buffer);
        }
    }
    if (heightfieldPatchVertexArray != 0)
    {
        glDeleteVertexArrays(1, &heightfieldPatchVertexArray);
    }
    textMesh.Release();
    glyphAtlases.clear();
    meshLibrary.Shutdown();
    groundProgram.Release();
    decals.Release();
    if (shaderProgram)
    {
        GLProgram::ReleaseProgram(shaderProgram);
    }
    if (spriteProgram)
    {
        GLProgram::ReleaseProgram(spriteProgram);
    }
    if (screenProgram)
    {
        GLProgram::ReleaseProgram(screenProgram);
    }
    if (depthOnlyProgram)
    {
        GLProgram::ReleaseProgram(depthOnlyProgram);
    }
    if (skyProgram)
    {
        GLProgram::ReleaseProgram(skyProgram);
    }
    if (skyVertexArray)
    {
        glDeleteVertexArrays(1, &skyVertexArray);
    }
    if (skyTexture)
    {
        glDeleteTextures(1, &skyTexture);
    }
    for (GLuint* texture : {&aerialScatteringTexture, &aerialExtinctionTexture, &cloudPattern})
    {
        if (*texture != 0)
        {
            glDeleteTextures(1, texture);
            *texture = 0;
        }
    }
    cloudVolume.Release();
    ReleasePuffs();
    ReleaseVeils();
    ReleasePost();
    ReleaseOutlines();
    ReleaseCameraFeeds();
    EnsureScreenAlbedo(0, 0);
    shadowMap.Shutdown();
}

bool SceneRenderer::EnsureScreenAlbedo(int width, int height)
{
    if (width == screenAlbedoWidth && height == screenAlbedoHeight && screenAlbedoFramebuffer != 0)
    {
        return true;
    }
    if (screenAlbedoMultisampleFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &screenAlbedoMultisampleFramebuffer);
        glDeleteFramebuffers(1, &screenAlbedoFramebuffer);
        glDeleteFramebuffers(1, &screenObjectFramebuffer);
        glDeleteRenderbuffers(1, &screenAlbedoColorRenderbuffer);
        glDeleteRenderbuffers(1, &screenAlbedoObjectRenderbuffer);
        glDeleteRenderbuffers(1, &screenAlbedoDepthRenderbuffer);
        glDeleteTextures(1, &screenAlbedoTexture);
        glDeleteTextures(1, &screenObjectTexture);
        glDeleteTextures(1, &screenDepthTexture);
        screenAlbedoMultisampleFramebuffer = 0;
        screenAlbedoFramebuffer = 0;
        screenObjectFramebuffer = 0;
        screenAlbedoColorRenderbuffer = 0;
        screenAlbedoObjectRenderbuffer = 0;
        screenAlbedoDepthRenderbuffer = 0;
        screenAlbedoTexture = 0;
        screenObjectTexture = 0;
        screenDepthTexture = 0;
    }
    screenAlbedoWidth = 0;
    screenAlbedoHeight = 0;
    if (width <= 0 || height <= 0)
    {
        return false;
    }

    GLint previousFramebuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGenRenderbuffers(1, &screenAlbedoColorRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, screenAlbedoColorRenderbuffer);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, kScreenAlbedoSamples, GL_RGBA16F, width, height);
    glGenRenderbuffers(1, &screenAlbedoObjectRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, screenAlbedoObjectRenderbuffer);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, kScreenAlbedoSamples, GL_R32F, width, height);
    glGenRenderbuffers(1, &screenAlbedoDepthRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, screenAlbedoDepthRenderbuffer);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, kScreenAlbedoSamples, GL_DEPTH_COMPONENT32F, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &screenAlbedoMultisampleFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, screenAlbedoMultisampleFramebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, screenAlbedoColorRenderbuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, screenAlbedoObjectRenderbuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, screenAlbedoDepthRenderbuffer);
    GLenum drawBuffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, drawBuffers);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    glGenTextures(1, &screenAlbedoTexture);
    glBindTexture(GL_TEXTURE_2D, screenAlbedoTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    // The depth resolved beside the albedo: one of each pixel's samples,
    // which GL chooses (a depth is not averaged).
    glGenTextures(1, &screenDepthTexture);
    glBindTexture(GL_TEXTURE_2D, screenDepthTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, width, height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &screenAlbedoFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, screenAlbedoFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, screenAlbedoTexture, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, screenDepthTexture, 0);
    isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    glGenTextures(1, &screenObjectTexture);
    glBindTexture(GL_TEXTURE_2D, screenObjectTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, width, height, 0, GL_RED, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &screenObjectFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, screenObjectFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, screenObjectTexture, 0);
    isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));
    if (!isComplete)
    {
        LogService::Log("[SceneRenderer] The screen's albedo target could not be made; real-time traced pictures "
                        "are shown at the traced size's texture.");
        EnsureScreenAlbedo(0, 0);
        return false;
    }
    screenAlbedoWidth = width;
    screenAlbedoHeight = height;
    return true;
}

bool SceneRenderer::UpdateSky(const AtmosphereParameters& parameters, const glm::vec3& sunDirection)
{
    // The sun's light alone changed, its sun where the tables were asked for
    // or near it (sands-engine.md E42): the tables are scaled to it, where a
    // build of every table on this thread cost a game whose moon brightens
    // as it rises (Sands' dusk and dawn) a dropped frame or two each time.
    bool isLightScaled = false;
    if (atmosphere.IsComputed() && skyParameters != parameters && Atmosphere::IsSameAir(skyParameters, parameters))
    {
        glm::vec3 sun = Atmosphere::NormalizedSun(sunDirection);
        float elevation = std::asin(std::clamp(sun.y, -1.0f, 1.0f));
        float requestedElevation = std::asin(std::clamp(skyRequestedSun.y, -1.0f, 1.0f));
        if (std::fabs(elevation - requestedElevation) <= glm::radians(kSkyLightJumpDegrees) &&
            atmosphere.SetSunLight(parameters.sunIlluminance, parameters.sunAngularDiameter))
        {
            skyParameters = parameters;
            isLightScaled = true;
        }
    }

    // None yet: every table, on the builder's thread, the scene drawn as
    // nothing until they are in, since a Debug build takes half a second
    // over them, which held a project's first frame. A capture's frames are
    // the same every time (FrameCapture), so one builds them here and now.
    if (!atmosphere.IsComputed() && !FrameCapture::IsRunning())
    {
        if (!isSkyWholeRequested || skyWholeParameters != parameters)
        {
            skyBuilder.RequestWhole(parameters, sunDirection);
            isSkyWholeRequested = true;
            skyWholeParameters = parameters;
            skyWholeSun = sunDirection;
        }
        float wholeMilliseconds = 0.0f;
        if (!skyBuilder.TakeWhole(atmosphere, parameters, wholeMilliseconds))
        {
            return false;
        }
        isSkyWholeRequested = false;
        skyParameters = parameters;
        // Where it was asked for: a sun that moved since is followed from
        // there by the builder, as any moving sun is (below).
        skySunDirection = skyWholeSun;
        skyRequestedSun = Atmosphere::NormalizedSun(skyWholeSun);
        skySunBuilds = 0;
        skySunLongestBuild = 0.0f;
        ++skyVersion;
        LogService::Log("[SceneRenderer] Physical sky computed in " +
                        std::to_string(static_cast<int>(wholeMilliseconds)) + " ms, off the main thread.");
        UploadSky();
        return true;
    }

    // New parameters, or none yet: every table, here and now. Against what it
    // was last asked for, not what the atmosphere keeps, which normalises the
    // sun again.
    if (!atmosphere.IsComputed() || skyParameters != parameters)
    {
        isSkyWholeRequested = false;
        skyParameters = parameters;
        skySunDirection = sunDirection;
        skyRequestedSun = Atmosphere::NormalizedSun(sunDirection);
        skySunBuilds = 0;
        skySunLongestBuild = 0.0f;
        skyBuilder.Discard();
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        atmosphere.Compute(parameters, sunDirection);
        ++skyVersion;
        double milliseconds =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        LogService::Log("[SceneRenderer] Physical sky computed in " + std::to_string(static_cast<int>(milliseconds)) +
                        " ms.");
        UploadSky();
        return true;
    }

    // The sun alone (sands-engine.md E6): its tables are built on the
    // builder's thread while the frame draws the ones it has. They are in the
    // sun's own frame, so only its elevation changes them: while it moves, a
    // build each kSkySunStepDegrees it rises or sets, and once it stands
    // still, one for exactly where it stands.
    bool isMoving = sunDirection != skySunDirection;
    skySunDirection = sunDirection;
    glm::vec3 sun = Atmosphere::NormalizedSun(sunDirection);
    if (sun != skyRequestedSun)
    {
        float elevation = std::asin(std::clamp(sun.y, -1.0f, 1.0f));
        float requestedElevation = std::asin(std::clamp(skyRequestedSun.y, -1.0f, 1.0f));
        if (!isMoving || std::fabs(elevation - requestedElevation) > glm::radians(kSkySunStepDegrees))
        {
            skyBuilder.Request(atmosphere, sunDirection);
            skyRequestedSun = sun;
        }
    }
    // A capture's frames are the same every time (FrameCapture): it waits.
    if (FrameCapture::IsRunning())
    {
        skyBuilder.Wait();
    }
    float milliseconds = 0.0f;
    if (!skyBuilder.TakeFinished(atmosphere, milliseconds))
    {
        if (isLightScaled)
        {
            ++skyVersion;
            UploadSky();
        }
        return isLightScaled;
    }
    ++skyVersion;
    ++skySunBuilds;
    skySunLongestBuild = std::max(skySunLongestBuild, milliseconds);
    if (!isMoving && atmosphere.SunDirection() == skyRequestedSun)
    {
        // A sun taken across the sky is worth a line; a game's clock moves it
        // a step at a time all day, a build a step.
        if (skySunBuilds > 2)
        {
            LogService::Log("[SceneRenderer] The sky followed the sun in " + std::to_string(skySunBuilds) +
                            " builds of at most " + std::to_string(static_cast<int>(skySunLongestBuild)) + " ms.");
        }
        skySunBuilds = 0;
        skySunLongestBuild = 0.0f;
    }
    UploadSky();
    return true;
}

const char* SceneRenderer::CloudGlsl()
{
    return kCloudGlsl;
}

SceneRenderer::HazeAndCloudLocations SceneRenderer::FindHazeAndClouds(GLuint program)
{
    HazeAndCloudLocations locations;
    locations.hasHaze = glGetUniformLocation(program, "u_hasHaze");
    locations.hazeRadiance = glGetUniformLocation(program, "u_hazeRadiance");
    locations.hazeAmount = glGetUniformLocation(program, "u_hazeAmount");
    locations.hazeStart = glGetUniformLocation(program, "u_hazeStart");
    locations.hazeDistance = glGetUniformLocation(program, "u_hazeDistance");
    locations.hazeSine = glGetUniformLocation(program, "u_hazeSine");
    locations.hasDistanceTint = glGetUniformLocation(program, "u_hasDistanceTint");
    locations.distanceTint = glGetUniformLocation(program, "u_distanceTint");
    locations.distanceTintAmount = glGetUniformLocation(program, "u_distanceTintAmount");
    locations.distanceTintStart = glGetUniformLocation(program, "u_distanceTintStart");
    locations.distanceTintDistance = glGetUniformLocation(program, "u_distanceTintDistance");
    locations.distanceTintFlatten = glGetUniformLocation(program, "u_distanceTintFlatten");
    locations.hasClouds = glGetUniformLocation(program, "u_hasClouds");
    locations.cloudPattern = glGetUniformLocation(program, "u_cloudPattern");
    locations.cloudFrame = glGetUniformLocation(program, "u_cloudFrame");
    locations.cloudOffset = glGetUniformLocation(program, "u_cloudOffset");
    locations.cloudBend = glGetUniformLocation(program, "u_cloudBend");
    locations.cloudWisps = glGetUniformLocation(program, "u_cloudWisps");
    locations.cloudThickness = glGetUniformLocation(program, "u_cloudThickness");
    locations.cloudHeight = glGetUniformLocation(program, "u_cloudHeight");
    locations.cloudThreshold = glGetUniformLocation(program, "u_cloudThreshold");
    locations.cloudSoftness = glGetUniformLocation(program, "u_cloudSoftness");
    locations.cloudShadow = glGetUniformLocation(program, "u_cloudShadow");
    locations.cloudLit = glGetUniformLocation(program, "u_cloudLit");
    locations.cloudShade = glGetUniformLocation(program, "u_cloudShade");
    locations.cloudSunward = glGetUniformLocation(program, "u_cloudSunward");
    locations.cloudUnderside = glGetUniformLocation(program, "u_cloudUnderside");
    locations.cloudVolume = glGetUniformLocation(program, "u_cloudVolume");
    locations.cloudShadowFrame = glGetUniformLocation(program, "u_cloudShadowFrame");
    locations.cloudPicture = glGetUniformLocation(program, "u_cloudPicture");
    locations.hasAir = glGetUniformLocation(program, "u_hasAir");
    locations.airHorizon = glGetUniformLocation(program, "u_airHorizon");
    locations.airGlow = glGetUniformLocation(program, "u_airGlow");
    locations.airGlowRadians = glGetUniformLocation(program, "u_airGlowRadians");
    locations.airSunDirection = glGetUniformLocation(program, "u_airSunDirection");
    locations.airDensity = glGetUniformLocation(program, "u_airDensity");
    locations.airFalloff = glGetUniformLocation(program, "u_airFalloff");
    locations.airStart = glGetUniformLocation(program, "u_airStart");
    locations.airAmount = glGetUniformLocation(program, "u_airAmount");
    locations.airFar = glGetUniformLocation(program, "u_airFar");
    locations.hasMist = glGetUniformLocation(program, "u_hasMist");
    locations.mistLight = glGetUniformLocation(program, "u_mistLight");
    locations.mistShape = glGetUniformLocation(program, "u_mistShape");
    locations.mistLook = glGetUniformLocation(program, "u_mistLook");
    return locations;
}

void SceneRenderer::ResolveHazeAndClouds(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                                         const glm::vec3& sunLight, const glm::vec3& fillLight, bool isGameView)
{
    const RasterDebugSettings& debug = RasterDebug();
    frameHazeAndClouds = HazeAndClouds();
    // The haze: what a level surface of its colour gives back under the sun
    // and the fill, so it is lit as the ground is, at any hour.
    glm::vec3 encodedHaze(1.0f);
    if (environment.hasHaze && isGameView && debug.haze && ParseHexColor(environment.hazeColorHex, encodedHaze) &&
        std::isfinite(environment.hazeAmount) && std::isfinite(environment.hazeStart) &&
        std::isfinite(environment.hazeDistance) && std::isfinite(environment.hazeDegrees))
    {
        frameHazeAndClouds.hasHaze = true;
        frameHazeAndClouds.hazeRadiance =
            DecodeSrgb(encodedHaze) * (sunLight * std::max(sunDirection.y, 0.0f) + fillLight);
        frameHazeAndClouds.hazeAmount = std::clamp(environment.hazeAmount, 0.0f, 1.0f);
        frameHazeAndClouds.hazeStart = std::max(environment.hazeStart, 0.0f);
        frameHazeAndClouds.hazeDistance = std::max(environment.hazeDistance, 1.0f);
        frameHazeAndClouds.hazeSine = std::sin(glm::radians(std::clamp(environment.hazeDegrees, 0.5f, 90.0f)));
    }
    // The tint over distance (E44): its colour as light is multiplied, in
    // the Game view, as the haze is.
    glm::vec3 encodedTint(1.0f);
    if (environment.hasDistanceTint && isGameView && debug.distanceTint &&
        ParseHexColor(environment.distanceTintColorHex, encodedTint) &&
        std::isfinite(environment.distanceTintAmount) && std::isfinite(environment.distanceTintStart) &&
        std::isfinite(environment.distanceTintDistance))
    {
        frameHazeAndClouds.hasDistanceTint = true;
        frameHazeAndClouds.distanceTint = DecodeSrgb(encodedTint);
        frameHazeAndClouds.distanceTintAmount = std::clamp(environment.distanceTintAmount, 0.0f, 1.0f);
        frameHazeAndClouds.distanceTintStart = std::max(environment.distanceTintStart, 0.0f);
        frameHazeAndClouds.distanceTintDistance = std::max(environment.distanceTintDistance, 1.0f);
        frameHazeAndClouds.distanceTintFlatten =
            std::isfinite(environment.distanceTintFlatten) ? std::clamp(environment.distanceTintFlatten, 0.0f, 1.0f)
                                                           : 0.0f;
    }
    if (!environment.hasClouds || !debug.clouds || !std::isfinite(environment.cloudCover) ||
        environment.cloudCover <= 0.0f || !std::isfinite(environment.cloudSize) ||
        !std::isfinite(environment.cloudHeight) || !std::isfinite(environment.cloudSoftness) ||
        !std::isfinite(environment.cloudShadow) || !std::isfinite(environment.cloudOffsetX) ||
        !std::isfinite(environment.cloudOffsetZ))
    {
        return;
    }
    // The shadows go as the sun sinks, which would stretch them past what
    // the pattern can draw, and are none once it is down.
    float risen = std::clamp((sunDirection.y - 0.02f) / (0.15f - 0.02f), 0.0f, 1.0f);
    risen = risen * risen * (3.0f - 2.0f * risen);
    float cloudShadow = std::clamp(environment.cloudShadow, 0.0f, 1.0f) * risen;
    // Clouds as a volume (E51), in place of the layer: CloudVolume's
    // settings, each in its own range; its weather drawn long as the layer's
    // pattern is (E50) and moved by the scene's offset, and its noises moved
    // with it, each kept within one of its repeats; its light from the sky
    // above, the fill, and from the ground below, the scene's bounce colour
    // (or a physical sky's ground albedo, or a grey) lit as the ground is.
    if (environment.hasCloudVolume)
    {
        auto finiteOr = [](float value, float fallback)
        {
            return std::isfinite(value) ? value : fallback;
        };
        CloudVolume::Settings volume;
        volume.cover = std::clamp(environment.cloudCover, 0.0f, 1.0f);
        volume.contrast = std::clamp(finiteOr(environment.cloudContrast, 2.2f), 0.5f, 8.0f);
        volume.baseMetres = std::clamp(environment.cloudHeight, 100.0f, 15000.0f);
        volume.topMetres =
            std::clamp(finiteOr(environment.cloudTop, 4000.0f), volume.baseMetres + 100.0f, 16000.0f);
        volume.kind = std::clamp(finiteOr(environment.cloudKind, 0.55f), 0.0f, 1.0f);
        volume.density = std::clamp(finiteOr(environment.cloudDensity, 0.04f), 0.001f, 1.0f);
        volume.erosion = std::clamp(finiteOr(environment.cloudErosion, 0.35f), 0.0f, 1.0f);
        volume.cells = std::clamp(finiteOr(environment.cloudCells, 0.0f), 0.0f, 1.0f);
        volume.forward = std::clamp(finiteOr(environment.cloudForward, 0.8f), 0.0f, 0.95f);
        volume.ambient = std::clamp(finiteOr(environment.cloudAmbient, 1.0f), 0.0f, 4.0f);
        // Painted (E61c): the step of its sunlight, and its erosion drawn
        // longer along the clouds' own length (the stretch's way), X unnamed.
        volume.paint = std::clamp(finiteOr(environment.cloudPaint, 0.0f), 0.0f, 1.0f);
        volume.paintEdge = std::clamp(finiteOr(environment.cloudPaintEdge, 0.5f), 0.0f, 1.0f);
        volume.paintSoftness = std::clamp(finiteOr(environment.cloudPaintSoftness, 0.15f), 0.01f, 1.0f);
        volume.strokeStretch = std::clamp(finiteOr(environment.cloudStrokeStretch, 1.0f), 1.0f, 8.0f);
        glm::vec2 strokeAlong(finiteOr(environment.cloudStretchAlongX, 0.0f),
                              finiteOr(environment.cloudStretchAlongZ, 0.0f));
        volume.strokeAlong = (glm::length(strokeAlong) > 1e-4f) ? glm::normalize(strokeAlong) : glm::vec2(1.0f, 0.0f);
        volume.shapeMetres = std::clamp(environment.cloudSize, 100.0f, 1.0e6f);
        volume.detailMetres = std::clamp(finiteOr(environment.cloudDetailSize, 900.0f), 10.0f, 1.0e5f);
        float weatherMetres = std::clamp(finiteOr(environment.cloudWeatherSize, 30000.0f), 100.0f, 1.0e7f);
        CloudFrameFor(environment, weatherMetres, volume.weatherFrame, volume.weatherOffset);
        double offsetX = static_cast<double>(environment.cloudOffsetX);
        double offsetZ = static_cast<double>(environment.cloudOffsetZ);
        volume.shapeOffset = glm::vec2(WrappedRepeats(offsetX, volume.shapeMetres),
                                       WrappedRepeats(offsetZ, volume.shapeMetres));
        volume.detailOffset = glm::vec2(WrappedRepeats(offsetX, volume.detailMetres),
                                        WrappedRepeats(offsetZ, volume.detailMetres));
        // Plump heaps, in a square of their own along the world's X and Z,
        // moved the wind's way with the rest.
        volume.heaps = std::clamp(finiteOr(environment.cloudHeaps, 0.0f), 0.0f, 1.0f);
        volume.heapCover = std::clamp(finiteOr(environment.cloudHeapCover, 0.25f), 0.0f, 1.0f);
        volume.heapMetres = std::clamp(finiteOr(environment.cloudHeapSize, 32000.0f), 1000.0f, 1.0e6f);
        volume.heapOffset =
            glm::vec2(WrappedRepeats(offsetX, volume.heapMetres), WrappedRepeats(offsetZ, volume.heapMetres));
        glm::vec3 groundAlbedo(kCloudGroundAlbedo);
        glm::vec3 encodedGround(1.0f);
        if (!environment.bounceColorHex.empty() && ParseHexColor(environment.bounceColorHex, encodedGround))
        {
            groundAlbedo = DecodeSrgb(encodedGround);
        }
        else if (environment.hasPhysicalSky && std::isfinite(environment.skyGroundAlbedo))
        {
            groundAlbedo = glm::vec3(std::clamp(environment.skyGroundAlbedo, 0.0f, 1.0f));
        }
        frameHazeAndClouds.hasClouds = true;
        frameHazeAndClouds.hasCloudVolume = true;
        frameHazeAndClouds.cloudVolumeSettings = volume;
        frameHazeAndClouds.cloudHeight = volume.baseMetres;
        frameHazeAndClouds.cloudShadow = cloudShadow;
        frameHazeAndClouds.cloudSkyLight = fillLight;
        frameHazeAndClouds.cloudGroundLight = groundAlbedo * (sunLight * std::max(sunDirection.y, 0.0f) + fillLight);
        glm::vec3 encodedTint(1.0f);
        if (!environment.cloudLitColorHex.empty() && ParseHexColor(environment.cloudLitColorHex, encodedTint))
        {
            frameHazeAndClouds.cloudSunTint = DecodeSrgb(encodedTint);
        }
        if (!environment.cloudShadeColorHex.empty() && ParseHexColor(environment.cloudShadeColorHex, encodedTint))
        {
            frameHazeAndClouds.cloudAmbientTint = DecodeSrgb(encodedTint);
        }
        return;
    }
    // The pattern, made the first time and again for another detail (E44).
    int octaves = std::isfinite(environment.cloudDetail)
                      ? std::clamp(static_cast<int>(std::lround(environment.cloudDetail)), 1, kCloudPatternOctaves)
                      : kCloudPatternOctaves;
    if (cloudPattern == 0 || cloudPatternOctaves != octaves)
    {
        auto started = std::chrono::steady_clock::now();
        std::vector<std::uint8_t> texels = MakeCloudPatternTexels(octaves);
        if (cloudPattern == 0)
        {
            glGenTextures(1, &cloudPattern);
        }
        cloudPatternOctaves = octaves;
        glActiveTexture(GL_TEXTURE0 + kObjectCloudPatternUnit);
        glBindTexture(GL_TEXTURE_2D, cloudPattern);
        GLint alignment = 4;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kCloudPatternSize, kCloudPatternSize, 0, GL_RED, GL_UNSIGNED_BYTE,
                     texels.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        float milliseconds =
            std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count();
        LogService::Log("[SceneRenderer] Clouds' pattern made: " + std::to_string(kCloudPatternSize) + " texels a "
                        "side, " + std::to_string(octaves) + " octaves, " +
                        std::to_string(static_cast<int>(milliseconds)) + " ms.");
    }
    // The pattern's frame (E50), and where the offset has moved it.
    float size = std::clamp(environment.cloudSize, 10.0f, 1.0e6f);
    frameHazeAndClouds.hasClouds = true;
    CloudFrameFor(environment, size, frameHazeAndClouds.cloudFrame, frameHazeAndClouds.cloudOffset);
    frameHazeAndClouds.cloudBend =
        std::isfinite(environment.cloudBend) ? std::clamp(environment.cloudBend, 0.0f, 1.0f) : 0.0f;
    // Drawn as cloud is (E50): frayed by its wisps, and seen through and
    // lit by its thickness, 0 a picture's cover as before.
    frameHazeAndClouds.cloudWisps =
        std::isfinite(environment.cloudWisps) ? std::clamp(environment.cloudWisps, 0.0f, 1.0f) : 0.0f;
    frameHazeAndClouds.cloudThickness =
        std::isfinite(environment.cloudThickness) ? std::clamp(environment.cloudThickness, 0.0f, 20.0f) : 0.0f;
    frameHazeAndClouds.cloudHeight = environment.cloudHeight;
    frameHazeAndClouds.cloudThreshold = 1.0f - std::clamp(environment.cloudCover, 0.0f, 1.0f);
    frameHazeAndClouds.cloudSoftness = std::clamp(environment.cloudSoftness, 0.001f, 1.0f);
    frameHazeAndClouds.cloudShadow = cloudShadow;
    // A cloud is a white surface: lit by kCloudLitShare of the sun on the
    // side it reaches, by kCloudShadeShare in its own shade, and by the fill.
    // Drawn as a picture's (E44), its lit side is its lit colour, and its
    // shade, when the scene names a colour for it, that colour lit as the lit
    // side is, so a light colour is a light shade.
    glm::vec3 litLight = kCloudLitShare * sunLight + fillLight;
    glm::vec3 encodedLit(1.0f);
    glm::vec3 encodedShade(1.0f);
    bool hasLitColor = !environment.cloudLitColorHex.empty() && ParseHexColor(environment.cloudLitColorHex, encodedLit);
    bool hasShadeColor =
        !environment.cloudShadeColorHex.empty() && ParseHexColor(environment.cloudShadeColorHex, encodedShade);
    frameHazeAndClouds.cloudLit = hasLitColor ? DecodeSrgb(encodedLit) * litLight : litLight;
    frameHazeAndClouds.cloudShade =
        hasShadeColor ? DecodeSrgb(encodedShade) * litLight : kCloudShadeShare * sunLight + fillLight;
    frameHazeAndClouds.cloudUnderside = hasShadeColor ? kCloudUndersideShare * size : 0.0f;
    glm::vec2 sunward(sunDirection.x, sunDirection.z);
    float across = glm::length(sunward);
    frameHazeAndClouds.cloudSunward =
        (across > 1e-4f) ? sunward / across * (kCloudSunwardShare * size) : glm::vec2(0.0f);
}

void SceneRenderer::UseHazeAndClouds(const HazeAndCloudLocations& locations, int patternUnit,
                                     CloudVolumeImage volumeImage) const
{
    const HazeAndClouds& resolved = frameHazeAndClouds;
    glUniform1i(locations.hasHaze, resolved.hasHaze ? 1 : 0);
    glUniform3fv(locations.hazeRadiance, 1, glm::value_ptr(resolved.hazeRadiance));
    glUniform1f(locations.hazeAmount, resolved.hazeAmount);
    glUniform1f(locations.hazeStart, resolved.hazeStart);
    glUniform1f(locations.hazeDistance, resolved.hazeDistance);
    glUniform1f(locations.hazeSine, resolved.hazeSine);
    glUniform1i(locations.hasDistanceTint, resolved.hasDistanceTint ? 1 : 0);
    glUniform3fv(locations.distanceTint, 1, glm::value_ptr(resolved.distanceTint));
    glUniform1f(locations.distanceTintAmount, resolved.distanceTintAmount);
    glUniform1f(locations.distanceTintStart, resolved.distanceTintStart);
    glUniform1f(locations.distanceTintDistance, resolved.distanceTintDistance);
    glUniform1f(locations.distanceTintFlatten, resolved.hasDistanceTint ? resolved.distanceTintFlatten : 0.0f);
    glUniform1i(locations.hasClouds, resolved.hasClouds ? 1 : 0);
    glUniformMatrix2fv(locations.cloudFrame, 1, GL_FALSE, glm::value_ptr(resolved.cloudFrame));
    glUniform2fv(locations.cloudOffset, 1, glm::value_ptr(resolved.cloudOffset));
    glUniform1f(locations.cloudBend, resolved.cloudBend);
    glUniform1f(locations.cloudWisps, resolved.cloudWisps);
    glUniform1f(locations.cloudThickness, resolved.cloudThickness);
    glUniform1f(locations.cloudHeight, resolved.cloudHeight);
    glUniform1f(locations.cloudThreshold, resolved.cloudThreshold);
    glUniform1f(locations.cloudSoftness, resolved.cloudSoftness);
    glUniform1f(locations.cloudShadow, resolved.cloudShadow);
    glUniform3fv(locations.cloudLit, 1, glm::value_ptr(resolved.cloudLit));
    glUniform3fv(locations.cloudShade, 1, glm::value_ptr(resolved.cloudShade));
    glUniform2fv(locations.cloudSunward, 1, glm::value_ptr(resolved.cloudSunward));
    glUniform1f(locations.cloudUnderside, resolved.cloudUnderside);
    glUniform1i(locations.hasAir, resolved.hasAir ? 1 : 0);
    glUniform3fv(locations.airHorizon, 1, glm::value_ptr(resolved.airHorizon));
    glUniform3fv(locations.airGlow, 1, glm::value_ptr(resolved.airGlow));
    glUniform1f(locations.airGlowRadians, resolved.airGlowRadians);
    glUniform3fv(locations.airSunDirection, 1, glm::value_ptr(resolved.airSunDirection));
    glUniform1f(locations.airDensity, resolved.airDensity);
    glUniform1f(locations.airFalloff, resolved.airFalloff);
    glUniform1f(locations.airStart, resolved.airStart);
    glUniform1f(locations.airAmount, resolved.airAmount);
    glUniform1f(locations.airFar, resolved.airFar);
    glUniform1i(locations.hasMist, resolved.hasMist ? 1 : 0);
    glUniform3fv(locations.mistLight, 1, glm::value_ptr(resolved.mistLight));
    glUniform4fv(locations.mistShape, 1, glm::value_ptr(resolved.mistShape));
    glUniform2fv(locations.mistLook, 1, glm::value_ptr(resolved.mistLook));
    // Clouds as a volume (E51): its image on the pattern's unit in the
    // pattern's place, the sky program's its picture (2 where it has none
    // this frame, which draws none), the others' its shadow map.
    int volume = 0;
    GLuint image = resolved.hasClouds ? cloudPattern : 0;
    if (resolved.hasCloudVolume)
    {
        if (volumeImage == CloudVolumeImage::Picture)
        {
            volume = resolved.hasCloudPicture ? 1 : 2;
            image = resolved.hasCloudPicture ? cloudVolume.Picture() : 0;
            glActiveTexture(GL_TEXTURE0 + kSkyCloudThroughUnit);
            glBindTexture(GL_TEXTURE_2D, resolved.hasCloudPicture ? cloudVolume.PictureThrough() : 0);
        }
        else
        {
            volume = 1;
            image = cloudVolume.ShadowMap();
        }
    }
    glUniform1i(locations.cloudVolume, volume);
    glUniform3fv(locations.cloudShadowFrame, 1, glm::value_ptr(cloudVolume.ShadowFrame()));
    glActiveTexture(GL_TEXTURE0 + patternUnit);
    glBindTexture(GL_TEXTURE_2D, image);
    glActiveTexture(GL_TEXTURE0);
}

void SceneRenderer::ResolveSkyPaint(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                                    const glm::vec3& sunLight, const glm::vec3& fillLight)
{
    frameSkyPaint = SkyPaint();
    frameCloudCrisp = (environment.hasClouds && std::isfinite(environment.cloudPaintCrisp))
                          ? std::clamp(environment.cloudPaintCrisp, 0.0f, 1.0f)
                          : 0.0f;
    // The light a level surface is given under the sun and the fill, which
    // the paint's colours and the stars are measured by.
    glm::vec3 level = sunLight * std::max(sunDirection.y, 0.0f) + fillLight;
    // The stars (E46): the brightest kStarBrightest times a white level
    // surface's light, times their amount; the cells a cube face's side is
    // cut into, and the share of them that hold a star, 0.17 at a density of
    // 1, some 4,000 stars.
    if (environment.hasPhysicalSky && environment.hasSkyStars && RasterDebug().stars &&
        std::isfinite(environment.skyStarsAmount) && std::isfinite(environment.skyStarsDensity))
    {
        frameSkyPaint.starLight = std::clamp(environment.skyStarsAmount, 0.0f, 1.0f) * kStarBrightest * level;
        frameSkyPaint.starCells = kStarCellsPerSide;
        frameSkyPaint.starShare = std::clamp(kStarShare * environment.skyStarsDensity, 0.0f, 1.0f);
        frameSkyPaint.starSize =
            std::isfinite(environment.skyStarsSize) ? std::clamp(environment.skyStarsSize, 0.5f, 4.0f) : 1.0f;
    }
    ResolveNightSky(environment, level);
    glm::vec3 encodedZenith(1.0f);
    glm::vec3 encodedMiddle(1.0f);
    glm::vec3 encodedHorizon(1.0f);
    if (!environment.hasPhysicalSky || !environment.hasSkyPaint || !RasterDebug().skyPaint ||
        !std::isfinite(environment.skyPaintAmount) || !std::isfinite(environment.skyPaintMiddleDegrees) ||
        !std::isfinite(environment.skyPaintGlow) || !std::isfinite(environment.skyPaintGlowDegrees) ||
        !std::isfinite(environment.skyPaintBrightness) ||
        !ParseHexColor(environment.skyPaintZenithHex, encodedZenith) ||
        !ParseHexColor(environment.skyPaintMiddleHex, encodedMiddle) ||
        !ParseHexColor(environment.skyPaintHorizonHex, encodedHorizon))
    {
        return;
    }
    // Each colour lit as a level surface of it is under the sun and the fill,
    // as the haze is, so the paint meets the haze where both are one colour,
    // `brightness` times over (E108: a low sun lights a level face little,
    // and its sky shines far past that).
    float brightness = std::clamp(environment.skyPaintBrightness, 0.0f, 8.0f);
    frameSkyPaint.amount = std::clamp(environment.skyPaintAmount, 0.0f, 1.0f);
    frameSkyPaint.zenith = DecodeSrgb(encodedZenith) * level * brightness;
    frameSkyPaint.middle = DecodeSrgb(encodedMiddle) * level * brightness;
    frameSkyPaint.horizon = DecodeSrgb(encodedHorizon) * level * brightness;
    frameSkyPaint.middleSine = std::sin(glm::radians(std::clamp(environment.skyPaintMiddleDegrees, 0.5f, 89.5f)));
    // The sun's own light round it: at the sun, `glow` times what a white
    // face turned to it gives back.
    frameSkyPaint.glow = std::clamp(environment.skyPaintGlow, 0.0f, 4.0f) * sunLight;
    frameSkyPaint.glowRadians = glm::radians(std::clamp(environment.skyPaintGlowDegrees, 0.5f, 90.0f));
}

void SceneRenderer::ResolveNightSky(const EnvironmentSpec& environment, const glm::vec3& level)
{
    if (!environment.hasPhysicalSky || !RasterDebug().nightSky)
    {
        return;
    }
    // Both are lights of their own, so they are as bright as the light on a
    // level face has the paint, and the colour they are named: a night lit by
    // a lavender moon would draw a cream moon pink.
    glm::vec3 white(0.2126f * level.r + 0.7152f * level.g + 0.0722f * level.b);
    // A Milky Way, the paint's `brightness` over, so the two stay beside each
    // other whatever lights them.
    glm::vec3 encodedColor(1.0f);
    glm::vec3 encodedHeart(1.0f);
    if (environment.hasSkyMilkyWay && std::isfinite(environment.skyMilkyWayAmount) &&
        std::isfinite(environment.skyMilkyWayDegrees) && std::isfinite(environment.skyMilkyWayHeight) &&
        std::isfinite(environment.skyMilkyWayToward) && ParseHexColor(environment.skyMilkyWayColorHex, encodedColor) &&
        ParseHexColor(environment.skyMilkyWayHeartHex, encodedHeart))
    {
        float brightness = (environment.hasSkyPaint && std::isfinite(environment.skyPaintBrightness))
                               ? std::clamp(environment.skyPaintBrightness, 0.0f, 8.0f)
                               : 1.0f;
        frameSkyPaint.milkyWayAmount = std::clamp(environment.skyMilkyWayAmount, 0.0f, 1.0f);
        frameSkyPaint.milkyWayColor = DecodeSrgb(encodedColor) * white * brightness;
        frameSkyPaint.milkyWayHeart = DecodeSrgb(encodedHeart) * white * brightness;
        frameSkyPaint.milkyWayWidth = glm::radians(std::clamp(environment.skyMilkyWayDegrees, 2.0f, 45.0f));
        // The circle that rises `height` over `toward`, a compass direction
        // (SunPosition's: north the world's -Z, turned by the scene's).
        float height = glm::radians(std::clamp(environment.skyMilkyWayHeight, 0.0f, 90.0f));
        float north = std::isfinite(environment.sunNorth) ? environment.sunNorth : 0.0f;
        float toward = glm::radians(environment.skyMilkyWayToward + north);
        glm::vec3 compass(std::sin(toward), 0.0f, -std::cos(toward));
        frameSkyPaint.milkyWayTop = compass * std::cos(height) + glm::vec3(0.0f, std::sin(height), 0.0f);
        frameSkyPaint.milkyWayPole = -compass * std::sin(height) + glm::vec3(0.0f, std::cos(height), 0.0f);
    }
    // A moon, where the sun would stand at its hour.
    if (environment.hasSkyMoon && std::isfinite(environment.skyMoonAmount) && std::isfinite(environment.skyMoonHour) &&
        std::isfinite(environment.skyMoonDayOfYear) && std::isfinite(environment.skyMoonDegrees) &&
        std::isfinite(environment.skyMoonBrightness) && std::isfinite(environment.skyMoonGlow) &&
        std::isfinite(environment.skyMoonGlowDegrees) && ParseHexColor(environment.skyMoonColorHex, encodedColor) &&
        ParseHexColor(environment.skyMoonShadeHex, encodedHeart))
    {
        glm::vec3 light = white * std::clamp(environment.skyMoonBrightness, 0.0f, 32.0f);
        frameSkyPaint.moonAmount = std::clamp(environment.skyMoonAmount, 0.0f, 1.0f);
        frameSkyPaint.moonDirection = SunPosition::DirectionAt(environment.skyMoonHour, environment.sunLatitude,
                                                               environment.skyMoonDayOfYear, environment.sunNorth);
        frameSkyPaint.moonRadius = glm::radians(0.5f * std::clamp(environment.skyMoonDegrees, 0.1f, 40.0f));
        frameSkyPaint.moonColor = DecodeSrgb(encodedColor) * light;
        frameSkyPaint.moonShade = DecodeSrgb(encodedHeart) * light;
        // The light round it is the sky's, lit by it: most of it the paint's
        // own hue, since a warm moon's over a blue sky made a brown.
        const glm::vec3 kLuminance(0.2126f, 0.7152f, 0.0722f);
        glm::vec3 glow = frameSkyPaint.moonColor;
        glm::vec3 encodedSky(1.0f);
        if (environment.hasSkyPaint && ParseHexColor(environment.skyPaintMiddleHex, encodedSky))
        {
            glm::vec3 sky = DecodeSrgb(encodedSky);
            sky *= glm::dot(glow, kLuminance) / std::max(glm::dot(sky, kLuminance), 1e-4f);
            glow = glm::mix(glow, sky, 0.7f);
        }
        frameSkyPaint.moonGlow = glow * std::clamp(environment.skyMoonGlow, 0.0f, 1.0f);
        frameSkyPaint.moonGlowRadians = glm::radians(std::clamp(environment.skyMoonGlowDegrees, 0.5f, 90.0f));
    }
}

void SceneRenderer::ResolveAir(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                               const glm::vec3& sunLight, const glm::vec3& fillLight, bool isGameView)
{
    HazeAndClouds& resolved = frameHazeAndClouds;
    resolved.hasAir = false;
    glm::vec3 encodedColor(1.0f);
    if (!environment.hasAir || !isGameView || !RasterDebug().air || !std::isfinite(environment.airDensity) ||
        !std::isfinite(environment.airHeightMetres) || !std::isfinite(environment.airStart) ||
        !std::isfinite(environment.airAmount) || !std::isfinite(environment.airSky) ||
        !ParseHexColor(environment.airColorHex, encodedColor))
    {
        return;
    }
    // In place of the haze and the tint, which the scene may keep named for
    // a comparison (RasterDebug's air off).
    resolved.hasHaze = false;
    resolved.hasDistanceTint = false;
    resolved.hasAir = true;
    // Its light: the light a level surface of its colour gives back, as the
    // haze's, taken `sky` of the way to the painted sky's own at the horizon
    // (a sky not painted has none to take).
    glm::vec3 colorLight = DecodeSrgb(encodedColor) * (sunLight * std::max(sunDirection.y, 0.0f) + fillLight);
    float sky = (frameSkyPaint.amount > 0.0f) ? std::clamp(environment.airSky, 0.0f, 1.0f) * frameSkyPaint.amount
                                              : 0.0f;
    resolved.airHorizon = glm::mix(colorLight, frameSkyPaint.horizon, sky);
    resolved.airGlow = frameSkyPaint.glow * sky;
    resolved.airGlowRadians = std::max(frameSkyPaint.glowRadians, 1e-3f);
    resolved.airSunDirection =
        (glm::length(sunDirection) > 1e-6f) ? glm::normalize(sunDirection) : glm::vec3(0.0f, 1.0f, 0.0f);
    resolved.airDensity = std::clamp(environment.airDensity, 0.0f, 0.1f);
    resolved.airFalloff = 1.0f / std::clamp(environment.airHeightMetres, 1.0f, 100000.0f);
    resolved.airStart = std::max(environment.airStart, 0.0f);
    resolved.airAmount = std::clamp(environment.airAmount, 0.0f, 1.0f);
}

void SceneRenderer::ResolveMist(const EnvironmentSpec& environment, const glm::vec3& sunDirection,
                                const glm::vec3& sunLight, const glm::vec3& fillLight, bool isGameView)
{
    HazeAndClouds& resolved = frameHazeAndClouds;
    resolved.hasMist = false;
    glm::vec3 encodedColor(1.0f);
    if (!environment.hasMist || !isGameView || !RasterDebug().mist || !std::isfinite(environment.mistDensity) ||
        !std::isfinite(environment.mistHeightMetres) || !std::isfinite(environment.mistStart) ||
        !std::isfinite(environment.mistEnd) || !std::isfinite(environment.mistAmount) ||
        !std::isfinite(environment.mistWisps) || environment.mistDensity <= 0.0f ||
        environment.mistAmount <= 0.0f || !ParseHexColor(environment.mistColorHex, encodedColor))
    {
        return;
    }
    resolved.hasMist = true;
    // Its colour's hue, as bright as the air's light and with none of the
    // air's own hue: the blue of a sky at dawn would turn a warm mist grey.
    // A deep colour is as bright as a pale one, or a warm mist would be a
    // brown one.
    const glm::vec3 luminance(0.2126f, 0.7152f, 0.0722f);
    const glm::vec3 color = DecodeSrgb(encodedColor);
    const glm::vec3 levelLight = sunLight * std::max(sunDirection.y, 0.0f) + fillLight;
    const float brightness = glm::dot(resolved.hasAir ? resolved.airHorizon : levelLight, luminance);
    resolved.mistLight = color * (brightness / std::max(glm::dot(color, luminance), 1e-3f));
    const float end = std::max(environment.mistEnd, 1.0f);
    resolved.mistShape = glm::vec4(std::clamp(environment.mistDensity, 0.0f, 1.0f),
                                   1.0f / std::clamp(environment.mistHeightMetres, 0.1f, 1000.0f),
                                   std::max(environment.mistStart, 0.0f), end);
    resolved.mistLook = glm::vec2(std::clamp(environment.mistAmount, 0.0f, 1.0f),
                                  std::clamp(environment.mistWisps, 0.0f, 1.0f));
}

void SceneRenderer::UseAirIn(GLuint program) const
{
    const HazeAndClouds& resolved = frameHazeAndClouds;
    glUniform1i(glGetUniformLocation(program, "u_hasAir"), resolved.hasAir ? 1 : 0);
    glUniform3fv(glGetUniformLocation(program, "u_airHorizon"), 1, glm::value_ptr(resolved.airHorizon));
    glUniform3fv(glGetUniformLocation(program, "u_airGlow"), 1, glm::value_ptr(resolved.airGlow));
    glUniform1f(glGetUniformLocation(program, "u_airGlowRadians"), resolved.airGlowRadians);
    glUniform3fv(glGetUniformLocation(program, "u_airSunDirection"), 1, glm::value_ptr(resolved.airSunDirection));
    glUniform1f(glGetUniformLocation(program, "u_airDensity"), resolved.airDensity);
    glUniform1f(glGetUniformLocation(program, "u_airFalloff"), resolved.airFalloff);
    glUniform1f(glGetUniformLocation(program, "u_airStart"), resolved.airStart);
    glUniform1f(glGetUniformLocation(program, "u_airAmount"), resolved.airAmount);
    // The mist, which the sea draws and the world's cube does not.
    glUniform1i(glGetUniformLocation(program, "u_hasMist"), resolved.hasMist ? 1 : 0);
    glUniform3fv(glGetUniformLocation(program, "u_mistLight"), 1, glm::value_ptr(resolved.mistLight));
    glUniform4fv(glGetUniformLocation(program, "u_mistShape"), 1, glm::value_ptr(resolved.mistShape));
    glUniform2fv(glGetUniformLocation(program, "u_mistLook"), 1, glm::value_ptr(resolved.mistLook));
    // The world's cube is drawn out to its own far, which the air need not
    // reach: none there.
    glUniform1f(glGetUniformLocation(program, "u_airFar"), 0.0f);
}

const char* SceneRenderer::AirGlsl()
{
    return kAirGlsl;
}

void SceneRenderer::UploadSky()
{
    if (skyTexture == 0)
    {
        glGenTextures(1, &skyTexture);
    }
    glActiveTexture(GL_TEXTURE0 + kSkyTextureUnit);
    glBindTexture(GL_TEXTURE_2D, skyTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, Atmosphere::SkyViewWidth, Atmosphere::SkyViewHeight, 0, GL_RGBA,
                 GL_FLOAT, atmosphere.SkyViewTexels().data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    // The aerial perspective's tables, filtered between slices too.
    auto uploadAerial = [](GLuint& texture, const std::vector<glm::vec4>& texels)
    {
        if (texture == 0)
        {
            glGenTextures(1, &texture);
        }
        glBindTexture(GL_TEXTURE_3D, texture);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA32F, Atmosphere::AerialAzimuthSize, Atmosphere::AerialElevationSize,
                     Atmosphere::AerialDistanceSize, 0, GL_RGBA, GL_FLOAT, texels.data());
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_3D, 0);
    };
    uploadAerial(aerialScatteringTexture, atmosphere.AerialScatteringTexels());
    uploadAerial(aerialExtinctionTexture, atmosphere.AerialExtinctionTexels());
    // A 2D pass over the window draws through unit 0 and expects to find it
    // active.
    glActiveTexture(GL_TEXTURE0);
}

void SceneRenderer::UpdateSkyCube(const glm::vec3& sunDirection, int toneMapping, float keepColor,
                                  const CameraLook& look)
{
    if (skyProgram == 0 || skyTexture == 0)
    {
        return;
    }
    if (skyCubeTexture == 0)
    {
        glGenTextures(1, &skyCubeTexture);
        glBindTexture(GL_TEXTURE_CUBE_MAP, skyCubeTexture);
        for (int level = 0; level < kSkyCubeLevels; ++level)
        {
            int side = std::max(kSkyCubeSide >> level, 1);
            for (int face = 0; face < 6; ++face)
            {
                glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGBA16F, side, side, 0, GL_RGBA,
                             GL_HALF_FLOAT, nullptr);
            }
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, kSkyCubeLevels - 1);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        glGenFramebuffers(1, &skyCubeFramebuffer);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        skyCubeFramesKept = kSkyCubeFramesKept;
    }
    hasSkyCube = true;
    ++skyCubeFramesKept;
    if (skyCubeFramesKept < kSkyCubeFramesKept)
    {
        return;
    }
    skyCubeFramesKept = 0;

    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint previousProgram = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);

    // The sky alone: its clouds are a picture of the view's, which a face of
    // the cube is not, and its sun's disk is the highlight's to give.
    HazeAndClouds kept = frameHazeAndClouds;
    frameHazeAndClouds.hasClouds = false;
    frameHazeAndClouds.hasCloudVolume = false;
    frameHazeAndClouds.hasCloudPicture = false;
    // Nor its stars: each is a share of a pixel wide, and a face's pixel is
    // a degree and a half. Nor a Milky Way or a moon, which light nothing.
    SkyPaint keptSkyPaint = frameSkyPaint;
    frameSkyPaint.starLight = glm::vec3(0.0f);
    frameSkyPaint.milkyWayAmount = 0.0f;
    frameSkyPaint.moonAmount = 0.0f;

    // Each face looks along its axis, turned as OpenGL lays a cube's faces.
    const glm::vec3 kToward[6] = {glm::vec3(1.0f, 0.0f, 0.0f),  glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                                  glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),  glm::vec3(0.0f, 0.0f, -1.0f)};
    const glm::vec3 kUp[6] = {glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),
                              glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f)};
    // A lens of its own, and the GL's own depth range for it, the picture's
    // put back after.
    glm::mat4 lens = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
    bool wasPictureDepth = DepthRange::IsReversed();
    DepthRange::UseStandard();
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, skyCubeFramebuffer);
    glViewport(0, 0, kSkyCubeSide, kSkyCubeSide);
    for (int face = 0; face < 6; ++face)
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,
                               skyCubeTexture, 0);
        glm::mat4 faceView = glm::lookAt(glm::vec3(0.0f), kToward[face], kUp[face]);
        // Its light as the object program counts light, before the camera's
        // exposure.
        DrawSky(lens * faceView, kSkyCubeSide, kSkyCubeSide, sunDirection, glm::vec3(0.0f), 1.0f, toneMapping,
                keepColor, look, glm::radians(90.0f) / static_cast<float>(kSkyCubeSide));
    }
    frameHazeAndClouds = kept;
    frameSkyPaint = keptSkyPaint;
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCubeTexture);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glUseProgram(static_cast<GLuint>(previousProgram));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    if (wasPictureDepth)
    {
        DepthRange::UsePicture();
    }
}

void SceneRenderer::UseStandingBounce(const glm::vec3& bounce, float turn, float riseMetres, bool isTraced)
{
    glUniform3fv(glGetUniformLocation(shaderProgram, "u_standingBounce"), 1, glm::value_ptr(bounce));
    glUniform1f(glGetUniformLocation(shaderProgram, "u_standingBounceTurn"), turn);
    glUniform1f(glGetUniformLocation(shaderProgram, "u_standingBounceRise"), riseMetres);
    // The ground it comes off, read from the first heightfield's samples,
    // whose numbers stay with the program once the ground is no longer drawn.
    const bool isGroundRead = !isTraced && !placedHeightfields.empty() && glm::dot(bounce, bounce) > 0.0f;
    glUniform1i(glGetUniformLocation(shaderProgram, "u_standingBounceGround"), isGroundRead ? 1 : 0);
    if (!isGroundRead)
    {
        return;
    }
    const PlacedHeightfield& ground = placedHeightfields.front();
    const HeightfieldSpec& spec = ground.heightfield->Spec();
    heightfieldLocations.Use(spec, heightfieldEye, false, false, false, false, HeightfieldGlsl::FineUse());
    heightfieldLocations.Stop();
    glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::SamplesUnit);
    glBindTexture(GL_TEXTURE_2D, ground.samples);
    glActiveTexture(GL_TEXTURE0);
    // Where a layer stands on level ground it is all that is higher; on any
    // other ground, and with no layer, the ground is the same everywhere.
    constexpr float kBareShare = 0.2f;
    float floorOverLowest = 0.0f;
    bool isLayerRead = false;
    auto carriers = scene.GetRegistry().view<HeightfieldComponent, GroundLayerComponent>();
    for (entt::entity entity : carriers)
    {
        const GroundLayerComponent& layered = carriers.get<GroundLayerComponent>(entity);
        if (carriers.get<HeightfieldComponent>(entity).heightfield.get() != ground.heightfield || layered.layer == nullptr)
        {
            continue;
        }
        const GroundLayerSpec& layer = layered.layer->Spec();
        isLayerRead = layer.coversSides && layer.standsOnLevelGround;
        floorOverLowest = layer.sidesFromMetres - spec.lowest;
    }
    glUniform1f(glGetUniformLocation(shaderProgram, "u_standingBounceFloor"), floorOverLowest);
    glUniform1f(glGetUniformLocation(shaderProgram, "u_standingBounceBare"), isLayerRead ? kBareShare : 1.0f);
}

float SceneRenderer::SeaShareUnder(const SeaFrame& sea, const glm::vec3& cameraEye) const
{
    // The water over each heightfield's ground, past its sides the ground it
    // draws there or its side's own, and what the picture's sea leaves to be
    // seen through so much of it (kSeaShader).
    const float surface = std::min(sea.level, cameraEye.y);
    float share = 1.0f;
    for (const PlacedHeightfield& placed : placedHeightfields)
    {
        const float water = std::max(surface - placed.heightfield->HeightAt(cameraEye.x, cameraEye.z), 0.0f);
        share = std::min(share, 1.0f - std::exp(-water * 1.1f / sea.clearMetres));
    }
    return share;
}

void SceneRenderer::UpdateWorldCube(const glm::vec3& cameraEye, const glm::vec3& sunDirection,
                                    const glm::vec3& sunLight, const glm::vec3& ambient, float fillStrength,
                                    bool hasTerrainShadow)
{
    if (skyCubeTexture == 0 || hasWorldCubeProgramFailed)
    {
        return;
    }
    if (worldCubeProgram == 0)
    {
        std::string vertexShader = std::string(kGlslVersion) + kWorldCubeVertexShader;
        std::string fragmentShader =
            std::string(kGlslVersion) + TerrainShadow::ReceiverGlsl() + kAirGlsl + kWorldCubeFragmentShader;
        worldCubeProgram =
            GLProgram::LinkProgramOrNone(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/worldCube");
        if (worldCubeProgram == 0)
        {
            hasWorldCubeProgramFailed = true;
            LogService::Log("[SceneRenderer] The world cube's program did not link; the sky alone is mirrored.");
            return;
        }
        glUseProgram(worldCubeProgram);
        glUniform1i(glGetUniformLocation(worldCubeProgram, "u_texture"), 0);
        glUniform1i(glGetUniformLocation(worldCubeProgram, "u_sky"), kSkyCubeUnit);
    }
    if (worldCubeTexture == 0)
    {
        glGenTextures(1, &worldCubeTexture);
        glBindTexture(GL_TEXTURE_CUBE_MAP, worldCubeTexture);
        for (int level = 0; level < kSkyCubeLevels; ++level)
        {
            int side = std::max(kSkyCubeSide >> level, 1);
            for (int face = 0; face < 6; ++face)
            {
                glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGBA16F, side, side, 0, GL_RGBA,
                             GL_HALF_FLOAT, nullptr);
            }
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, kSkyCubeLevels - 1);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
        glGenRenderbuffers(1, &worldCubeDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, worldCubeDepth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSkyCubeSide, kSkyCubeSide);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glGenFramebuffers(1, &worldCubeFramebuffer);
        glGenFramebuffers(1, &worldCubeReadFramebuffer);
        worldCubeFacesDrawn = 0;
        worldCubeNextFace = 0;
    }

    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint previousProgram = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    bool wasPictureDepth = DepthRange::IsReversed();
    DepthRange::UseStandard();
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);

    // The sky's face first, as UpdateSkyCube drew it.
    const int face = worldCubeNextFace;
    worldCubeNextFace = (worldCubeNextFace + 1) % 6;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, worldCubeReadFramebuffer);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,
                           skyCubeTexture, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, worldCubeFramebuffer);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,
                           worldCubeTexture, 0);
    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, worldCubeDepth);
    glBlitFramebuffer(0, 0, kSkyCubeSide, kSkyCubeSide, 0, 0, kSkyCubeSide, kSkyCubeSide, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, worldCubeFramebuffer);
    glViewport(0, 0, kSkyCubeSide, kSkyCubeSide);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);

    // The face as UpdateSkyCube lays it, from the camera.
    const glm::vec3 kToward[6] = {glm::vec3(1.0f, 0.0f, 0.0f),  glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                                  glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),  glm::vec3(0.0f, 0.0f, -1.0f)};
    const glm::vec3 kUp[6] = {glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),
                              glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f)};
    glm::mat4 faceViewProjection = glm::perspective(glm::radians(90.0f), 1.0f, 0.25f, 30000.0f) *
                                   glm::lookAt(cameraEye, cameraEye + kToward[face], kUp[face]);

    glUseProgram(worldCubeProgram);
    auto locationOf = [this](const char* name)
    {
        return glGetUniformLocation(worldCubeProgram, name);
    };
    const GLint locViewProjectionHere = locationOf("u_viewProjection");
    const GLint locModelHere = locationOf("u_model");
    const GLint locNormalMatrixHere = locationOf("u_normalMatrix");
    const GLint locColorHere = locationOf("u_color");
    const GLint locHasTextureHere = locationOf("u_hasTexture");
    glUniformMatrix4fv(locViewProjectionHere, 1, GL_FALSE, glm::value_ptr(faceViewProjection));
    glUniform3fv(locationOf("u_sunDirection"), 1, glm::value_ptr(sunDirection));
    glUniform3fv(locationOf("u_sunLight"), 1, glm::value_ptr(sunLight));
    glUniform3fv(locationOf("u_ambient"), 1, glm::value_ptr(ambient));
    glUniform1f(locationOf("u_fillStrength"), fillStrength);
    glUniform3fv(locationOf("u_eye"), 1, glm::value_ptr(cameraEye));
    const HazeAndClouds& air = frameHazeAndClouds;
    glUniform1i(locationOf("u_hasHaze"), air.hasHaze ? 1 : 0);
    glUniform3fv(locationOf("u_hazeRadiance"), 1, glm::value_ptr(air.hazeRadiance));
    glUniform1f(locationOf("u_hazeAmount"), air.hazeAmount);
    glUniform1f(locationOf("u_hazeStart"), air.hazeStart);
    glUniform1f(locationOf("u_hazeDistance"), std::max(air.hazeDistance, 1e-3f));
    glUniform1i(locationOf("u_hasDistanceTint"), air.hasDistanceTint ? 1 : 0);
    glUniform3fv(locationOf("u_distanceTint"), 1, glm::value_ptr(air.distanceTint));
    glUniform1f(locationOf("u_distanceTintAmount"), air.distanceTintAmount);
    glUniform1f(locationOf("u_distanceTintStart"), air.distanceTintStart);
    glUniform1f(locationOf("u_distanceTintDistance"), std::max(air.distanceTintDistance, 1e-3f));
    UseAirIn(worldCubeProgram);
    terrainShadow.Use(worldCubeProgram, kTerrainShadowUnit, hasTerrainShadow);
    glUniform1i(locationOf("u_isSea"), 0);
    glActiveTexture(GL_TEXTURE0 + kSkyCubeUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, skyCubeTexture);
    glActiveTexture(GL_TEXTURE0);

    AssetService* assets = Contexts::Get<AssetService>();
    auto useColor = [&](const glm::vec4& color, GLuint texture)
    {
        glUniform4fv(locColorHere, 1, glm::value_ptr(color));
        glUniform1i(locHasTextureHere, (texture != 0) ? 1 : 0);
        glBindTexture(GL_TEXTURE_2D, texture);
    };
    // A mesh, a library's or a generated one's, at `model`, each of its parts
    // in its own colour.
    auto drawObject = [&](const Mesh* mesh, const DynamicMesh* uploaded, const GeneratedMesh* made,
                          const glm::mat4& model, const glm::vec4& color, GLuint texture)
    {
        glm::mat3 normalMatrix = NormalMatrix(model);
        glUniformMatrix4fv(locModelHere, 1, GL_FALSE, glm::value_ptr(model));
        glUniformMatrix3fv(locNormalMatrixHere, 1, GL_FALSE, glm::value_ptr(normalMatrix));
        if (mesh != nullptr)
        {
            glBindVertexArray(mesh->vao);
            if (mesh->sections.empty())
            {
                useColor(color, texture);
                DrawMeshIndices(0, mesh->indexCount);
                return;
            }
            for (const MeshSection& section : mesh->sections)
            {
                if (section.materialIndex < 0 || section.materialIndex >= static_cast<int>(mesh->materials.size()))
                {
                    useColor(color, texture);
                }
                else
                {
                    const MeshMaterial& own = mesh->materials[section.materialIndex];
                    useColor(PartColor(color, own), assets->TextureForName(own.baseColorTexture));
                }
                DrawMeshIndices(static_cast<GLsizei>(section.firstVertex), static_cast<GLsizei>(section.vertexCount));
            }
            return;
        }
        if (uploaded == nullptr || made == nullptr || !uploaded->Bind())
        {
            return;
        }
        if (made->sections.empty())
        {
            useColor(color, texture);
            uploaded->DrawBoundRange(0, uploaded->IndexCount());
            return;
        }
        for (const GeneratedMeshSection& section : made->sections)
        {
            if (section.materialIndex >= 0 && section.materialIndex < static_cast<int>(made->materials.size()))
            {
                const MeshMaterial& own = made->materials[section.materialIndex];
                useColor(PartColor(color, own), assets->TextureForName(own.baseColorTexture));
            }
            else
            {
                useColor(SectionColor(color, section.color), texture);
            }
            uploaded->DrawBoundRange(static_cast<GLsizei>(section.firstIndex),
                                     static_cast<GLsizei>(section.indexCount));
        }
    };

    // A plane without end at a height, or under a camera that is not over it.
    auto planeAt = [&cameraEye](float height)
    {
        const float laid = std::min(height, cameraEye.y - kWorldCubePlaneUnderMetres);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(cameraEye.x, laid, cameraEye.z));
        return glm::scale(model, glm::vec3(kWorldCubePlaneMetres, 1.0f, kWorldCubePlaneMetres));
    };
    const EnvironmentSpec& environment = scene.AuthoredScene().environment;
    SeaFrame sea;
    const bool hasSea = ReadSea(environment, sea);
    // The cube always holds ground, and is read under the horizon and gives
    // the fill whatever the camera is over: told by whether anything was
    // drawn under it, a bird passing there changed the light of all that
    // stands in one frame. A world with neither a heightfield nor a sea
    // stands on level ground at 0 of the colour its light names for the
    // ground (bounceColor), behind everything else drawn here; one that
    // names none on the sky's own, which the picture shows under its horizon
    // and the face holds already.
    glm::vec3 groundColor(1.0f);
    if (placedHeightfields.empty() && !hasSea && !environment.bounceColorHex.empty() &&
        ParseHexColor(environment.bounceColorHex, groundColor))
    {
        glDepthMask(GL_FALSE);
        drawObject(&meshLibrary.Ground(), nullptr, nullptr, planeAt(0.0f), glm::vec4(groundColor, 1.0f), 0);
        glDepthMask(GL_TRUE);
    }
    // The ground, each heightfield by its grid, made again now and then as
    // its sand moves.
    for (WorldCubeGround& ground : worldCubeGrounds)
    {
        ground.isSeen = false;
    }
    auto carriers = scene.GetRegistry().view<HeightfieldComponent, MeshRendererComponent>();
    for (entt::entity entity : carriers)
    {
        const HeightfieldComponent& carried = carriers.get<HeightfieldComponent>(entity);
        if (carried.heightfield == nullptr || PlacedHeightfieldOf(carried.heightfield.get()) == nullptr)
        {
            continue;
        }
        WorldCubeGround* ground = nullptr;
        for (WorldCubeGround& kept : worldCubeGrounds)
        {
            if (kept.heightfield == carried.heightfield.get())
            {
                ground = &kept;
            }
        }
        if (ground == nullptr)
        {
            worldCubeGrounds.emplace_back();
            ground = &worldCubeGrounds.back();
            ground->heightfield = carried.heightfield.get();
            ground->facesSinceMade = kWorldCubeGroundFaces;
        }
        ground->isSeen = true;
        const float movedMetres =
            std::max(std::abs(cameraEye.x - ground->middleX), std::abs(cameraEye.z - ground->middleZ));
        ++ground->facesSinceMade;
        if (ground->facesSinceMade >= kWorldCubeGroundFaces ||
            (ground->facesSinceMade >= kWorldCubeGroundRound && movedMetres > kWorldCubeGroundMovedMetres))
        {
            MakeWorldCubeGround(*carried.heightfield, cameraEye, *ground);
            ground->facesSinceMade = 0;
        }
        if (ground->indexCount == 0)
        {
            continue;
        }
        const MeshRendererComponent& render = carriers.get<MeshRendererComponent>(entity);
        useColor(HexToColor(render.colorHex), assets->TextureForName(render.textureName));
        glm::mat4 identity(1.0f);
        glm::mat3 unturned(1.0f);
        glUniformMatrix4fv(locModelHere, 1, GL_FALSE, glm::value_ptr(identity));
        glUniformMatrix3fv(locNormalMatrixHere, 1, GL_FALSE, glm::value_ptr(unturned));
        glBindVertexArray(ground->vertexArray);
        glDrawElements(GL_TRIANGLES, ground->indexCount, GL_UNSIGNED_INT, nullptr);
    }
    // A ground no longer in the scene goes.
    for (size_t index = worldCubeGrounds.size(); index > 0; --index)
    {
        WorldCubeGround& ground = worldCubeGrounds[index - 1];
        if (!ground.isSeen)
        {
            glDeleteVertexArrays(1, &ground.vertexArray);
            glDeleteBuffers(1, &ground.vertexBuffer);
            glDeleteBuffers(1, &ground.indexBuffer);
            worldCubeGrounds.erase(worldCubeGrounds.begin() + static_cast<std::ptrdiff_t>(index - 1));
        }
    }

    // The objects drawn alone, and those drawn together, each at its
    // coarsest level.
    auto objects = scene.GetRegistry().view<TransformComponent, MeshRendererComponent>();
    for (entt::entity entity : objects)
    {
        const PlacedObject* placed = PlacedObjectAt(static_cast<unsigned int>(entt::to_entity(entity)));
        if (placed == nullptr || placed->way != PlacedObject::Way::Alone)
        {
            continue;
        }
        const MeshRendererComponent& render = objects.get<MeshRendererComponent>(entity);
        if (render.opacity < 1.0f || render.transmission > 0.0f)
        {
            continue;
        }
        glm::mat4 model = EntityModel(objects.get<TransformComponent>(entity));
        if (IsMeshOutsideView(placed->mesh, placed->generated, faceViewProjection * model))
        {
            continue;
        }
        const DynamicMesh* uploaded = (placed->generated != nullptr) ? &GeneratedMeshFor(*placed->generated) : nullptr;
        const GeneratedMesh* made = (placed->generated != nullptr) ? placed->generated->mesh.get() : nullptr;
        drawObject(placed->mesh, uploaded, made, model, HexToColor(render.colorHex),
                   assets->TextureForName(render.textureName));
    }
    for (const ObjectCopy& copy : objectCopies)
    {
        if (copy.group < 0 || copy.group >= static_cast<int>(objectGroups.size()))
        {
            continue;
        }
        const ObjectGroup& group = objectGroups[static_cast<size_t>(copy.group)];
        if (!group.isDrawable || group.levelCount <= 0 || group.meshRenderer == nullptr)
        {
            continue;
        }
        const InstanceMesh& coarsest = group.meshes[group.levelCount - 1];
        if (IsMeshOutsideView(coarsest.mesh, nullptr, faceViewProjection * copy.copy.model))
        {
            continue;
        }
        glm::vec4 color(copy.copy.tint, 1.0f);
        drawObject(coarsest.mesh, coarsest.generatedMesh, coarsest.made, copy.copy.model, color,
                   assets->TextureForName(group.meshRenderer->textureName));
    }
    // The sea, once what stands in it is drawn: level water out to the
    // horizon, over as much of what lies under it as it hides there. In
    // either view, since the light is one, though only the Game view draws
    // the water.
    const float seaShare = hasSea ? SeaShareUnder(sea, cameraEye) : 0.0f;
    if (seaShare > 0.0f)
    {
        glUniform1i(locationOf("u_isSea"), 1);
        glUniform3fv(locationOf("u_seaDeep"), 1, glm::value_ptr(sea.deepColor));
        glUniform1f(locationOf("u_seaReflection"), sea.reflection);
        glUniform1f(locationOf("u_seaShare"), seaShare);
        GLint blendSource = GL_ONE;
        GLint blendDestination = GL_ZERO;
        GLint blendSourceAlpha = GL_ONE;
        GLint blendDestinationAlpha = GL_ZERO;
        glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
        glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSourceAlpha);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDestinationAlpha);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        drawObject(&meshLibrary.Ground(), nullptr, nullptr, planeAt(sea.level), glm::vec4(1.0f), 0);
        glDisable(GL_BLEND);
        glBlendFuncSeparate(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination),
                            static_cast<GLenum>(blendSourceAlpha), static_cast<GLenum>(blendDestinationAlpha));
    }
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindTexture(GL_TEXTURE_CUBE_MAP, worldCubeTexture);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    worldCubeFacesDrawn = std::min(worldCubeFacesDrawn + 1, 6);

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glUseProgram(static_cast<GLuint>(previousProgram));
    glDepthMask(depthWrites);
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    if (!wasDepthTesting)
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    if (wasPictureDepth)
    {
        DepthRange::UsePicture();
    }
}

void SceneRenderer::MakeWorldCubeGround(const Heightfield& heightfield, const glm::vec3& cameraEye,
                                        WorldCubeGround& ground)
{
    const HeightfieldSpec& spec = heightfield.Spec();
    const int points = kWorldCubeGroundPoints;
    // Where the grid's lines lie along one way: close together round the
    // camera and further apart the further from it, out to the ground's
    // sides. A wall dug at an arm's length is half of what the camera has
    // round it; a grid of one step over a whole desert laid a slope of ten
    // metres there, with the camera under it and every shade near it black.
    auto linesAlong = [points](float origin, float length, float eye)
    {
        const int middle = (points - 1) / 2;
        const float centre = std::clamp(eye, origin, origin + length);
        std::vector<float> lines(static_cast<size_t>(points));
        for (int index = 0; index < points; ++index)
        {
            const float share = static_cast<float>(std::abs(index - middle)) / static_cast<float>(middle);
            const float reach = (index < middle) ? centre - origin : origin + length - centre;
            const float nearReach = std::min(kWorldCubeGroundNearMetres * static_cast<float>(middle), reach);
            const float away = nearReach * share + (reach - nearReach) * std::pow(share, kWorldCubeGroundWidening);
            lines[static_cast<size_t>(index)] = (index < middle) ? centre - away : centre + away;
        }
        return lines;
    };
    const std::vector<float> linesX = linesAlong(
        spec.originX, static_cast<float>(std::max(spec.samplesX - 1, 1)) * spec.sampleMetres, cameraEye.x);
    const std::vector<float> linesZ = linesAlong(
        spec.originZ, static_cast<float>(std::max(spec.samplesZ - 1, 1)) * spec.sampleMetres, cameraEye.z);
    ground.middleX = cameraEye.x;
    ground.middleZ = cameraEye.z;
    std::vector<float> heights(static_cast<size_t>(points) * points);
    for (int row = 0; row < points; ++row)
    {
        for (int column = 0; column < points; ++column)
        {
            heights[static_cast<size_t>(row) * points + column] =
                heightfield.HeightAt(linesX[static_cast<size_t>(column)], linesZ[static_cast<size_t>(row)]);
        }
    }
    auto heightOf = [&](int column, int row)
    {
        column = std::clamp(column, 0, points - 1);
        row = std::clamp(row, 0, points - 1);
        return heights[static_cast<size_t>(row) * points + column];
    };
    // How far apart the two lines either side of one are.
    auto across = [points](const std::vector<float>& lines, int index)
    {
        return std::max(lines[static_cast<size_t>(std::min(index + 1, points - 1))] -
                            lines[static_cast<size_t>(std::max(index - 1, 0))],
                        1e-3f);
    };
    // A point and its normal across its neighbours, six floats a point.
    std::vector<float> vertices;
    vertices.reserve(static_cast<size_t>(points) * points * 6);
    for (int row = 0; row < points; ++row)
    {
        for (int column = 0; column < points; ++column)
        {
            float slopeX = (heightOf(column + 1, row) - heightOf(column - 1, row)) / across(linesX, column);
            float slopeZ = (heightOf(column, row + 1) - heightOf(column, row - 1)) / across(linesZ, row);
            glm::vec3 normal = glm::normalize(glm::vec3(-slopeX, 1.0f, -slopeZ));
            vertices.insert(vertices.end(), {linesX[static_cast<size_t>(column)], heightOf(column, row),
                                             linesZ[static_cast<size_t>(row)], normal.x, normal.y, normal.z});
        }
    }
    std::vector<unsigned int> indices;
    indices.reserve(static_cast<size_t>(points - 1) * (points - 1) * 6);
    for (int row = 0; row + 1 < points; ++row)
    {
        for (int column = 0; column + 1 < points; ++column)
        {
            unsigned int corner = static_cast<unsigned int>(row * points + column);
            unsigned int below = corner + static_cast<unsigned int>(points);
            indices.insert(indices.end(), {corner, below, corner + 1, corner + 1, below, below + 1});
        }
    }
    if (ground.vertexArray == 0)
    {
        glGenVertexArrays(1, &ground.vertexArray);
        glGenBuffers(1, &ground.vertexBuffer);
        glGenBuffers(1, &ground.indexBuffer);
        glBindVertexArray(ground.vertexArray);
        glBindBuffer(GL_ARRAY_BUFFER, ground.vertexBuffer);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ground.indexBuffer);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                              reinterpret_cast<const void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(1);
    }
    glBindVertexArray(ground.vertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, ground.vertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(),
                 GL_DYNAMIC_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(unsigned int)),
                 indices.data(), GL_DYNAMIC_DRAW);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    ground.indexCount = static_cast<GLsizei>(indices.size());
}

void SceneRenderer::ReleaseWorldCube()
{
    for (WorldCubeGround& ground : worldCubeGrounds)
    {
        glDeleteVertexArrays(1, &ground.vertexArray);
        glDeleteBuffers(1, &ground.vertexBuffer);
        glDeleteBuffers(1, &ground.indexBuffer);
    }
    worldCubeGrounds.clear();
    if (worldCubeTexture != 0)
    {
        glDeleteTextures(1, &worldCubeTexture);
        glDeleteRenderbuffers(1, &worldCubeDepth);
        glDeleteFramebuffers(1, &worldCubeFramebuffer);
        glDeleteFramebuffers(1, &worldCubeReadFramebuffer);
    }
    if (worldCubeProgram != 0)
    {
        GLProgram::ReleaseProgram(worldCubeProgram);
    }
    worldCubeTexture = 0;
    worldCubeDepth = 0;
    worldCubeFramebuffer = 0;
    worldCubeReadFramebuffer = 0;
    worldCubeProgram = 0;
    worldCubeFacesDrawn = 0;
}

namespace
{
    // The compute pass that sorts the lamps into the view's clusters
    // (graphics-quality.md M4): a cluster an invocation, its box in the
    // camera's space from its tile's corners at its slice's two depths, a
    // lamp listed where its sphere meets the box.
    const char* kClusterShader = R"GLSL(#version 430 core
layout(local_size_x = 64) in;
struct Lamp
{
    vec4 placeRange;
    vec4 color;
    vec4 directionCone;
    vec4 extra;
};
layout(std430, binding = 3) readonly buffer Lamps
{
    Lamp sceneLamps[];
};
layout(std430, binding = 4) writeonly buffer ClusterCounts
{
    uint clusterCounts[];
};
layout(std430, binding = 5) writeonly buffer ClusterLamps
{
    uint clusterLamps[];
};
uniform int u_lampCount;
uniform mat4 u_view;
uniform mat4 u_inverseProjection;
uniform ivec3 u_clusterGrid;
uniform vec2 u_clusterDepths;
// The world's bend (WorldBend.h): a lamp is where it is seen, as the pixels it
// lights are.
uniform vec4 u_bend;
const int kMostClusterLamps = 128;

// A point of the camera's space on the ray through `ndc`, `metres` ahead.
vec3 Ahead(vec2 ndc, float metres)
{
    vec4 point = u_inverseProjection * vec4(ndc, 0.5, 1.0);
    point /= point.w;
    return point.xyz * (metres / -point.z);
}

void main()
{
    int cluster = int(gl_GlobalInvocationID.x);
    int total = u_clusterGrid.x * u_clusterGrid.y * u_clusterGrid.z;
    if (cluster >= total)
    {
        return;
    }
    int column = cluster % u_clusterGrid.x;
    int row = (cluster / u_clusterGrid.x) % u_clusterGrid.y;
    int slice = cluster / (u_clusterGrid.x * u_clusterGrid.y);
    float ratio = u_clusterDepths.y / u_clusterDepths.x;
    float near = u_clusterDepths.x * pow(ratio, float(slice) / float(u_clusterGrid.z));
    float far = u_clusterDepths.x * pow(ratio, float(slice + 1) / float(u_clusterGrid.z));
    vec2 low = vec2(column, row) / vec2(u_clusterGrid.xy) * 2.0 - 1.0;
    vec2 high = vec2(column + 1, row + 1) / vec2(u_clusterGrid.xy) * 2.0 - 1.0;
    vec3 boxLow = vec3(1e30);
    vec3 boxHigh = vec3(-1e30);
    for (int corner = 0; corner < 8; ++corner)
    {
        vec2 ndc = vec2((corner & 1) == 0 ? low.x : high.x, (corner & 2) == 0 ? low.y : high.y);
        vec3 point = Ahead(ndc, (corner & 4) == 0 ? near : far);
        boxLow = min(boxLow, point);
        boxHigh = max(boxHigh, point);
    }
    uint listed = 0u;
    for (int which = 0; which < u_lampCount && listed < uint(kMostClusterLamps); ++which)
    {
        vec3 stands = sceneLamps[which].placeRange.xyz;
        vec2 away = stands.xz - u_bend.xy;
        stands.y -= u_bend.z * (sqrt(dot(away, away) + u_bend.w * u_bend.w) - u_bend.w);
        vec3 centre = (u_view * vec4(stands, 1.0)).xyz;
        float reach = sceneLamps[which].placeRange.w * (1.0 + u_bend.z);
        vec3 nearest = clamp(centre, boxLow, boxHigh);
        vec3 apart = centre - nearest;
        if (dot(apart, apart) <= reach * reach)
        {
            clusterLamps[cluster * kMostClusterLamps + int(listed)] = uint(which);
            listed++;
        }
    }
    clusterCounts[cluster] = listed;
}
)GLSL";
}

std::string SceneRenderer::ClusteredLampsHeader() const
{
#ifdef __APPLE__
    return std::string();
#else
    // The vendored loader is GL 3.3's with 4.x as extensions
    // (graphics-quality.md D2).
    if (!GLAD_GL_ARB_compute_shader || !GLAD_GL_ARB_shader_storage_buffer_object || glad_glDispatchCompute == nullptr)
    {
        return std::string();
    }
    return "#extension GL_ARB_shader_storage_buffer_object : require\n"
           "#extension GL_ARB_shader_image_load_store : enable\n#extension GL_ARB_shading_language_420pack : enable\n"
           "#define GHOST_CLUSTERED_LAMPS 1\n";
#endif
}

void SceneRenderer::AddFrameLamp(const glm::vec3& position, const std::string& colorHex, float intensity, float range,
                                 const glm::vec3& direction, float cosOuter, float cosInner)
{
    if (!std::isfinite(intensity) || intensity <= 0.0f || !std::isfinite(range) || range <= 0.0f ||
        static_cast<int>(frameLamps.size()) >= MostLamps)
    {
        return;
    }
    glm::vec3 encoded(1.0f);
    if (!ParseHexColor(colorHex, encoded))
    {
        encoded = glm::vec3(1.0f);
    }
    LampGpu lamp;
    lamp.placeRange = glm::vec4(position, range);
    lamp.color = glm::vec4(DecodeSrgb(encoded) * (intensity * frameLampShare / kPiFloat), 0.0f);
    lamp.directionCone = glm::vec4(direction, cosOuter);
    lamp.extra = glm::vec4(cosInner, -1.0f, 0.0f, 0.0f);
    frameLamps.push_back(lamp);
}

void SceneRenderer::GatherLamps(const EnvironmentSpec& environment)
{
    frameLamps.clear();
    frameLampShare = std::isfinite(environment.lampShare) ? std::max(environment.lampShare, 0.0f) : 1.0f;
    for (const LocalLightSpec& lamp : environment.lights)
    {
        AddFrameLamp(lamp.position, lamp.colorHex, lamp.intensity, lamp.range, glm::vec3(0.0f, -1.0f, 0.0f), -2.0f,
                     -2.0f);
    }
    GatherLightComponents();
}

void SceneRenderer::GatherLightComponents()
{
    auto lights = scene.GetRegistry().view<TransformComponent, LightComponent>();
    for (entt::entity entity : lights)
    {
        const TransformComponent& transform = lights.get<TransformComponent>(entity);
        const LightComponent& light = lights.get<LightComponent>(entity);
        glm::vec3 position(transform.x, transform.y, transform.z);
        // Down its own -Z, as a camera looks.
        glm::vec3 direction = RotationMath::ToQuat(transform.rotation) * glm::vec3(0.0f, 0.0f, -1.0f);
        float cosOuter = -2.0f;
        float cosInner = -2.0f;
        if (light.isSpot)
        {
            float outer = std::clamp(light.spotAngle, 1.0f, 179.0f);
            float inner = std::clamp(light.innerSpotAngle, 0.0f, outer);
            cosOuter = std::cos(glm::radians(0.5f * outer));
            cosInner = std::cos(glm::radians(0.5f * inner));
        }
        const size_t before = frameLamps.size();
        AddFrameLamp(position, light.colorHex, light.intensity, light.range, direction, cosOuter, cosInner);
        if (light.castsShadows && frameLamps.size() > before)
        {
            frameLamps.back().extra.y = 1.0f;
        }
    }
}

void SceneRenderer::ClusterLamps(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cameraEye,
                                 int targetWidth, int targetHeight)
{
    if (clusterProgram == 0)
    {
        clusterProgram = GLProgram::LinkComputeProgram(kClusterShader, "SceneRenderer/lampClusters");
        if (clusterProgram == 0)
        {
            areLampsClustered = false;
            LogService::Log("[SceneRenderer] The lamps' program did not link; no lamp lights the scene.");
            return;
        }
        glGenBuffers(1, &lampBuffer);
        glGenBuffers(1, &clusterCountBuffer);
        glGenBuffers(1, &clusterLampBuffer);
        const GLsizeiptr clusters = static_cast<GLsizeiptr>(ClusterColumns) * ClusterRows * ClusterSlices;
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, clusterCountBuffer);
        glBufferData(GL_SHADER_STORAGE_BUFFER, clusters * static_cast<GLsizeiptr>(sizeof(GLuint)), nullptr,
                     GL_DYNAMIC_COPY);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, clusterLampBuffer);
        glBufferData(GL_SHADER_STORAGE_BUFFER,
                     clusters * MostClusterLamps * static_cast<GLsizeiptr>(sizeof(GLuint)), nullptr, GL_DYNAMIC_COPY);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    }
    // At least one lamp's room, so the buffer is never empty.
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lampBuffer);
    LampGpu none;
    const GLsizeiptr bytes = static_cast<GLsizeiptr>(std::max<size_t>(frameLamps.size(), 1) * sizeof(LampGpu));
    glBufferData(GL_SHADER_STORAGE_BUFFER, bytes, frameLamps.empty() ? &none : frameLamps.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);

    // The slices from the near plane, held off the camera, to as far as a
    // lamp can matter.
    glm::mat4 inverseView = glm::inverse(view);
    clusterForward = -glm::normalize(glm::vec3(inverseView[2]));
    clusterDepths = glm::vec2(0.5f, 600.0f);

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glUseProgram(clusterProgram);
    UseBend(clusterProgram, true);
    glUniform1i(glGetUniformLocation(clusterProgram, "u_lampCount"), static_cast<int>(frameLamps.size()));
    glUniformMatrix4fv(glGetUniformLocation(clusterProgram, "u_view"), 1, GL_FALSE, glm::value_ptr(view));
    glm::mat4 inverseProjection = glm::inverse(projection);
    glUniformMatrix4fv(glGetUniformLocation(clusterProgram, "u_inverseProjection"), 1, GL_FALSE,
                       glm::value_ptr(inverseProjection));
    glUniform3i(glGetUniformLocation(clusterProgram, "u_clusterGrid"), ClusterColumns, ClusterRows, ClusterSlices);
    glUniform2f(glGetUniformLocation(clusterProgram, "u_clusterDepths"), clusterDepths.x, clusterDepths.y);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, lampBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, clusterCountBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, clusterLampBuffer);
    const GLuint clusters = static_cast<GLuint>(ClusterColumns * ClusterRows * ClusterSlices);
    glDispatchCompute((clusters + 63) / 64, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    glUseProgram(static_cast<GLuint>(previousProgram));
    (void)cameraEye;
    (void)targetWidth;
    (void)targetHeight;
}

namespace
{
    // What a lamp's tiles are drawn with: depth alone.
    const char* kLampShadowVertexShader = R"GLSL(#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 u_mvp;
void main()
{
    gl_Position = u_mvp * vec4(aPos, 1.0);
}
)GLSL";
    const char* kLampShadowFragmentShader = R"GLSL(#version 330 core
void main()
{
}
)GLSL";
}

void SceneRenderer::DrawLampShadows(const glm::vec3& cameraEye, int mostLamps)
{
    // A Light that casts marks its lamp's extra.y above 0 (GatherLightComponents);
    // every lamp's becomes its first tile here, or -1.
    std::vector<bool> wantsShadow(frameLamps.size(), false);
    for (size_t index = 0; index < frameLamps.size(); ++index)
    {
        wantsShadow[index] = frameLamps[index].extra.y > 0.0f;
        frameLamps[index].extra.y = -1.0f;
    }
    if (lampShadowAtlas == 0)
    {
        lampShadowProgram = GLProgram::LinkProgram(kLampShadowVertexShader, kLampShadowFragmentShader,
                                                   "SceneRenderer/lampShadows");
        glGenTextures(1, &lampShadowAtlas);
        glBindTexture(GL_TEXTURE_2D, lampShadowAtlas);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, LampShadowAtlasSide, LampShadowAtlasSide, 0,
                     GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        glBindTexture(GL_TEXTURE_2D, 0);
        GLint drawFramebuffer = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
        glGenFramebuffers(1, &lampShadowFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, lampShadowFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, lampShadowAtlas, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glGenBuffers(1, &lampShadowBuffer);
        lampShadowTiles.assign(LampShadowTiles, LampShadowTileGpu());
        lampShadowSlots.clear();
    }

    // The lamps that would cast, the nearest the camera first, as many as
    // the quality says.
    std::vector<size_t> casting;
    for (size_t index = 0; index < frameLamps.size(); ++index)
    {
        if (wantsShadow[index])
        {
            casting.push_back(index);
        }
    }
    auto apart = [&](size_t index)
    {
        return glm::length(glm::vec3(frameLamps[index].placeRange) - cameraEye) - frameLamps[index].placeRange.w;
    };
    std::sort(casting.begin(), casting.end(), [&](size_t first, size_t second)
    {
        return apart(first) < apart(second);
    });
    if (static_cast<int>(casting.size()) > std::max(mostLamps, 0))
    {
        casting.resize(static_cast<size_t>(std::max(mostLamps, 0)));
    }

    // What casts this frame: every opaque object drawn alone or in a group
    // that casts shadows at all (its castsShadows, as the sun's cascades
    // heed it, E82), with a sphere round it and what says it has changed.
    // One that does not cast is not counted in a lamp's change either, so
    // a small thing a game moves every frame, marked not to cast, leaves
    // the lamps round it their tiles.
    struct Caster
    {
        const Mesh* mesh = nullptr;
        const DynamicMesh* uploaded = nullptr;
        glm::mat4 model = glm::mat4(1.0f);
        glm::vec4 sphere = glm::vec4(0.0f);
        double change = 0.0;
    };
    std::vector<Caster> casters;
    if (!casting.empty())
    {
        auto sphereOf = [](const glm::vec3& minimum, const glm::vec3& maximum, const glm::mat4& model)
        {
            glm::vec3 middle = 0.5f * (minimum + maximum);
            glm::vec3 half = 0.5f * (maximum - minimum);
            float stretch = std::max({glm::length(glm::vec3(model[0])), glm::length(glm::vec3(model[1])),
                                      glm::length(glm::vec3(model[2]))});
            return glm::vec4(glm::vec3(model * glm::vec4(middle, 1.0f)), glm::length(half) * stretch);
        };
        // With a mesh file's triangles in it, so a lamp's tiles are drawn
        // again when a shadow mesh comes in, or is switched off (E82).
        auto changeOf = [](const glm::mat4& model, unsigned long long version)
        {
            double change = static_cast<double>(version);
            for (int column = 0; column < 4; ++column)
            {
                for (int row = 0; row < 3; ++row)
                {
                    change += static_cast<double>(model[column][row]) * (1.0 + column * 4 + row);
                }
            }
            return change;
        };
        auto objects = scene.GetRegistry().view<TransformComponent, MeshRendererComponent>();
        for (entt::entity entity : objects)
        {
            const PlacedObject* placed = PlacedObjectAt(static_cast<unsigned int>(entt::to_entity(entity)));
            if (placed == nullptr || placed->way != PlacedObject::Way::Alone)
            {
                continue;
            }
            const MeshRendererComponent& render = objects.get<MeshRendererComponent>(entity);
            if (!render.castsShadows || render.opacity < 1.0f || render.transmission > 0.0f)
            {
                continue;
            }
            Caster caster;
            caster.model = EntityModel(objects.get<TransformComponent>(entity));
            if (placed->shadowMesh != nullptr)
            {
                // Its shadow mesh in place of whichever it is drawn with
                // (E82).
                caster.mesh = placed->shadowMesh;
                caster.sphere = sphereOf(placed->shadowMesh->boundsMin, placed->shadowMesh->boundsMax, caster.model);
                caster.change = changeOf(caster.model, static_cast<unsigned long long>(caster.mesh->indexCount));
            }
            else if (placed->generated != nullptr)
            {
                caster.uploaded = &GeneratedMeshFor(*placed->generated);
                caster.sphere = sphereOf(placed->generated->boundsMinimum, placed->generated->boundsMaximum,
                                         caster.model);
                caster.change = changeOf(caster.model, placed->generated->version);
            }
            else if (placed->mesh != nullptr && placed->mesh->hasBounds)
            {
                caster.mesh = placed->mesh;
                caster.sphere = sphereOf(placed->mesh->boundsMin, placed->mesh->boundsMax, caster.model);
                caster.change = changeOf(caster.model, static_cast<unsigned long long>(caster.mesh->indexCount));
            }
            else
            {
                continue;
            }
            casters.push_back(caster);
        }
        for (const ObjectCopy& copy : objectCopies)
        {
            if (copy.group < 0 || copy.group >= static_cast<int>(objectGroups.size()))
            {
                continue;
            }
            const ObjectGroup& group = objectGroups[static_cast<size_t>(copy.group)];
            if (!group.isDrawable || group.levelCount <= 0 || !group.meshRenderer->castsShadows)
            {
                continue;
            }
            const InstanceMesh& nearest = (group.shadowMesh.mesh != nullptr) ? group.shadowMesh : group.meshes[0];
            Caster caster;
            caster.mesh = nearest.mesh;
            caster.uploaded = nearest.generatedMesh;
            caster.model = copy.copy.model;
            caster.sphere = copy.copy.sphere;
            caster.change = changeOf(caster.model, (caster.mesh != nullptr)
                                                       ? static_cast<unsigned long long>(caster.mesh->indexCount)
                                                       : 0ULL);
            if (caster.mesh == nullptr && caster.uploaded == nullptr)
            {
                continue;
            }
            casters.push_back(caster);
        }
    }

    // Each casting lamp keeps its tiles while it stands where it stood; one
    // that moved, or a lamp new to casting, takes free ones.
    for (LampShadowSlot& slot : lampShadowSlots)
    {
        slot.isSeen = false;
    }
    std::vector<int> lampSlot(casting.size(), -1);
    for (size_t which = 0; which < casting.size(); ++which)
    {
        const LampGpu& lamp = frameLamps[casting[which]];
        for (size_t slotIndex = 0; slotIndex < lampShadowSlots.size(); ++slotIndex)
        {
            LampShadowSlot& slot = lampShadowSlots[slotIndex];
            if (!slot.isSeen && slot.placeRange == lamp.placeRange && slot.directionCone == lamp.directionCone)
            {
                slot.isSeen = true;
                lampSlot[which] = static_cast<int>(slotIndex);
                break;
            }
        }
    }
    std::vector<LampShadowSlot> kept;
    std::vector<int> remap(lampShadowSlots.size(), -1);
    for (size_t slotIndex = 0; slotIndex < lampShadowSlots.size(); ++slotIndex)
    {
        if (lampShadowSlots[slotIndex].isSeen)
        {
            remap[slotIndex] = static_cast<int>(kept.size());
            kept.push_back(lampShadowSlots[slotIndex]);
        }
    }
    lampShadowSlots = kept;
    std::vector<bool> isTileTaken(LampShadowTiles, false);
    for (const LampShadowSlot& slot : lampShadowSlots)
    {
        for (int tile = slot.firstTile; tile < slot.firstTile + slot.tileCount; ++tile)
        {
            isTileTaken[static_cast<size_t>(tile)] = true;
        }
    }
    for (size_t which = 0; which < casting.size(); ++which)
    {
        if (lampSlot[which] >= 0)
        {
            lampSlot[which] = remap[static_cast<size_t>(lampSlot[which])];
            continue;
        }
        const LampGpu& lamp = frameLamps[casting[which]];
        const int tileCount = (lamp.directionCone.w > -1.5f) ? 1 : 6;
        int first = -1;
        for (int start = 0; start + tileCount <= LampShadowTiles && first < 0; ++start)
        {
            bool isFree = true;
            for (int tile = start; tile < start + tileCount; ++tile)
            {
                isFree = isFree && !isTileTaken[static_cast<size_t>(tile)];
            }
            if (isFree)
            {
                first = start;
            }
        }
        if (first < 0)
        {
            continue;
        }
        for (int tile = first; tile < first + tileCount; ++tile)
        {
            isTileTaken[static_cast<size_t>(tile)] = true;
        }
        LampShadowSlot slot;
        slot.placeRange = lamp.placeRange;
        slot.directionCone = lamp.directionCone;
        slot.firstTile = first;
        slot.tileCount = tileCount;
        slot.change = -1.0;
        slot.isSeen = true;
        lampSlot[which] = static_cast<int>(lampShadowSlots.size());
        lampShadowSlots.push_back(slot);
    }

    // What has changed in each lamp's reach, and its tiles drawn again where
    // it has.
    GLint drawFramebuffer = 0;
    GLint previousProgram = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLint scissorBox[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_SCISSOR_BOX, scissorBox);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    bool wasPictureDepth = DepthRange::IsReversed();
    bool hasBound = false;
    int drawnTiles = 0;
    const glm::vec3 kToward[6] = {glm::vec3(1.0f, 0.0f, 0.0f),  glm::vec3(-1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
                                  glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),  glm::vec3(0.0f, 0.0f, -1.0f)};
    const glm::vec3 kUp[6] = {glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f),
                              glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f)};
    const int tilesAcross = LampShadowAtlasSide / LampShadowTileSide;
    const GLint locMvp = glGetUniformLocation(lampShadowProgram, "u_mvp");
    // At most a lamp's worth of tiles past this many a frame, the lamps taken
    // round in turn from where the last frame stopped, so a scene where
    // something in every lamp's reach moves each frame waits a frame or two
    // for some rather than drawing them all.
    constexpr int kMostTilesAFrame = 12;
    const size_t castingCount = casting.size();
    bool hasDeferred = false;
    size_t firstDeferred = 0;
    for (size_t turn = 0; turn < castingCount; ++turn)
    {
        const size_t which = (turn + lampShadowTurn) % castingCount;
        if (lampSlot[which] < 0)
        {
            continue;
        }
        LampGpu& lamp = frameLamps[casting[which]];
        LampShadowSlot& slot = lampShadowSlots[static_cast<size_t>(lampSlot[which])];
        lamp.extra.y = static_cast<float>(slot.firstTile);
        const glm::vec3 place(lamp.placeRange);
        const float reach = lamp.placeRange.w;
        double change = 0.0;
        // What stands in its reach casts, but not what holds the lamp
        // inside it, its bulb's glass or its fixture.
        auto casts = [&](const Caster& caster)
        {
            float apart = glm::length(glm::vec3(caster.sphere) - place);
            return apart <= reach + caster.sphere.w && apart > caster.sphere.w;
        };
        for (const Caster& caster : casters)
        {
            if (casts(caster))
            {
                change += caster.change;
            }
        }
        const bool isSpot = lamp.directionCone.w > -1.5f;
        bool isDrawn = change != slot.change;
        if (isDrawn && drawnTiles > 0 && drawnTiles + slot.tileCount > kMostTilesAFrame)
        {
            isDrawn = false;
            if (!hasDeferred)
            {
                hasDeferred = true;
                firstDeferred = which;
            }
        }
        // A lamp whose tiles were never drawn waits unshadowed rather than
        // reading what another lamp left there.
        if (!isDrawn && slot.change == -1.0)
        {
            lamp.extra.y = -1.0f;
        }
        for (int face = 0; face < slot.tileCount; ++face)
        {
            const int tile = slot.firstTile + face;
            glm::mat4 lens;
            glm::mat4 view;
            const float nearPlane = std::max(0.05f, reach * 0.002f);
            if (isSpot)
            {
                glm::vec3 direction = glm::normalize(glm::vec3(lamp.directionCone));
                glm::vec3 up = (std::abs(direction.y) > 0.99f) ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
                float halfAngle = std::acos(std::clamp(lamp.directionCone.w, -1.0f, 1.0f));
                lens = glm::perspective(std::min(2.0f * halfAngle + glm::radians(4.0f), glm::radians(170.0f)), 1.0f,
                                        nearPlane, reach);
                view = glm::lookAt(place, place + direction, up);
            }
            else
            {
                // A few texels wider than a quarter turn, so the taps by a
                // face's edge, held inside its tile, still read its ground
                // and no seam of light runs where two faces meet.
                const float widened = 1.0f + 4.0f / (0.5f * static_cast<float>(LampShadowTileSide));
                lens = glm::perspective(2.0f * std::atan(widened), 1.0f, nearPlane, reach);
                view = glm::lookAt(place, place + kToward[face], kUp[face]);
            }
            LampShadowTileGpu& entry = lampShadowTiles[static_cast<size_t>(tile)];
            entry.viewProjection = lens * view;
            const float tileShare = static_cast<float>(LampShadowTileSide) / static_cast<float>(LampShadowAtlasSide);
            entry.tile = glm::vec4(static_cast<float>(tile % tilesAcross) * tileShare,
                                   static_cast<float>(tile / tilesAcross) * tileShare, tileShare, tileShare);
            if (!isDrawn)
            {
                continue;
            }
            if (!hasBound)
            {
                DepthRange::UseStandard();
                glBindFramebuffer(GL_FRAMEBUFFER, lampShadowFramebuffer);
                glUseProgram(lampShadowProgram);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LESS);
                glDepthMask(GL_TRUE);
                glDisable(GL_BLEND);
                glDisable(GL_CULL_FACE);
                glEnable(GL_SCISSOR_TEST);
                glEnable(GL_POLYGON_OFFSET_FILL);
                glPolygonOffset(1.5f, 2.0f);
                hasBound = true;
            }
            const int left = (tile % tilesAcross) * LampShadowTileSide;
            const int bottom = (tile / tilesAcross) * LampShadowTileSide;
            glViewport(left, bottom, LampShadowTileSide, LampShadowTileSide);
            glScissor(left, bottom, LampShadowTileSide, LampShadowTileSide);
            glClear(GL_DEPTH_BUFFER_BIT);
            for (const Caster& caster : casters)
            {
                if (!casts(caster))
                {
                    continue;
                }
                glm::mat4 mvp = entry.viewProjection * caster.model;
                if (caster.mesh != nullptr && IsMeshOutsideView(caster.mesh, nullptr, mvp))
                {
                    continue;
                }
                glUniformMatrix4fv(locMvp, 1, GL_FALSE, glm::value_ptr(mvp));
                if (caster.mesh != nullptr)
                {
                    glBindVertexArray(caster.mesh->vao);
                    DrawMeshIndices(0, caster.mesh->indexCount);
                }
                else if (caster.uploaded != nullptr && caster.uploaded->Bind())
                {
                    caster.uploaded->DrawBoundRange(0, caster.uploaded->IndexCount());
                }
            }
            ++drawnTiles;
        }
        if (isDrawn)
        {
            slot.change = change;
        }
    }
    lampShadowTurn = hasDeferred ? firstDeferred : 0;
    if (hasBound)
    {
        glBindVertexArray(0);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glUseProgram(static_cast<GLuint>(previousProgram));
        glDepthMask(depthWrites);
        // The picture's scissor box back: the colour pass is drawn with the
        // target's scissor on, and the last tile's would clip it to a tile.
        glScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);
        if (!wasScissoring)
        {
            glDisable(GL_SCISSOR_TEST);
        }
        if (wasBlending)
        {
            glEnable(GL_BLEND);
        }
        if (wasCulling)
        {
            glEnable(GL_CULL_FACE);
        }
        if (wasPictureDepth)
        {
            DepthRange::UsePicture();
        }
        else
        {
            DepthRange::UseStandard();
        }
    }
    LastRasterObjects().lampShadowTilesDrawn = drawnTiles;
    LastRasterObjects().lampShadowLamps = static_cast<int>(lampShadowSlots.size());
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, lampShadowBuffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(lampShadowTiles.size() * sizeof(LampShadowTileGpu)),
                 lampShadowTiles.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
}

void SceneRenderer::ReleaseLampClusters()
{
    if (lampShadowAtlas != 0)
    {
        glDeleteTextures(1, &lampShadowAtlas);
        glDeleteFramebuffers(1, &lampShadowFramebuffer);
        glDeleteBuffers(1, &lampShadowBuffer);
        GLProgram::ReleaseProgram(lampShadowProgram);
    }
    lampShadowAtlas = 0;
    lampShadowFramebuffer = 0;
    lampShadowBuffer = 0;
    lampShadowProgram = 0;
    lampShadowSlots.clear();
    if (clusterProgram != 0)
    {
        GLProgram::ReleaseProgram(clusterProgram);
        glDeleteBuffers(1, &lampBuffer);
        glDeleteBuffers(1, &clusterCountBuffer);
        glDeleteBuffers(1, &clusterLampBuffer);
    }
    clusterProgram = 0;
    lampBuffer = 0;
    clusterCountBuffer = 0;
    clusterLampBuffer = 0;
}

namespace
{
    // The most lamps a camera's feed is lit by: those nearest its camera.
    constexpr int kCameraFeedLamps = 16;

    // A camera's feed (CameraSpec::feedWidth): a surface in its colour and
    // its image.
    const char* kCameraFeedVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
uniform mat4 u_viewProjection;
uniform mat4 u_model;
uniform mat3 u_normalMatrix;
out vec3 vWorldPosition;
out vec3 vNormal;
out vec2 vUv;
void main()
{
    vec4 world = u_model * vec4(aPos, 1.0);
    vWorldPosition = world.xyz;
    vNormal = u_normalMatrix * aNormal;
    vUv = aUv;
    gl_Position = u_viewProjection * world;
}
)GLSL";

    // Lit by the sun, the fill and the lamps as the object program counts
    // their light (AddLamp), on whichever side faces the camera and with no
    // shadow; glowing as its material glows; hazed and tinted over distance
    // as the world cube's faces are. Then the scene's exposure and a curve of
    // its own, which leaves what is under its knee alone and rolls off what
    // is brighter, and written as an image file is, sRGB-encoded.
    const char* kCameraFeedFragmentShader = R"GLSL(
in vec3 vWorldPosition;
in vec3 vNormal;
in vec2 vUv;
out vec4 FragColor;
uniform vec4 u_color;
uniform int u_hasTexture;
uniform sampler2D u_texture;
uniform vec2 u_tiling;
uniform vec2 u_uvOffset;
uniform vec3 u_emissive;
uniform vec3 u_sunDirection;
uniform vec3 u_sunLight;
uniform vec3 u_ambient;
uniform vec3 u_eye;
uniform float u_exposure;
uniform int u_lampCount;
uniform vec4 u_lampPlaceRange[16];
uniform vec3 u_lampColor[16];
uniform vec4 u_lampDirectionCone[16];
uniform float u_lampInner[16];
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
uniform int u_hasDistanceTint;
uniform vec3 u_distanceTint;
uniform float u_distanceTintAmount;
uniform float u_distanceTintStart;
uniform float u_distanceTintDistance;
vec3 DecodeSrgb(vec3 encoded)
{
    vec3 toe = encoded / 12.92;
    vec3 curve = pow((encoded + 0.055) / 1.055, vec3(2.4));
    return mix(curve, toe, vec3(lessThanEqual(encoded, vec3(0.04045))));
}
vec3 EncodeSrgb(vec3 linear)
{
    vec3 toe = linear * 12.92;
    vec3 curve = 1.055 * pow(max(linear, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(curve, toe, vec3(lessThanEqual(linear, vec3(0.0031308))));
}
vec3 FeedTone(vec3 shown)
{
    const float kKnee = 0.75;
    vec3 over = max(shown - kKnee, vec3(0.0));
    vec3 rolled = kKnee + (1.0 - kKnee) * (1.0 - exp(-over / (1.0 - kKnee)));
    return mix(shown, rolled, vec3(greaterThan(shown, vec3(kKnee))));
}
void main()
{
    vec3 normal = normalize(vNormal);
    vec3 toEye = u_eye - vWorldPosition;
    if (dot(normal, toEye) < 0.0)
    {
        normal = -normal;
    }
    vec3 surface = DecodeSrgb(u_color.rgb);
    if (u_hasTexture == 1)
    {
        surface = surface * DecodeSrgb(texture(u_texture, vUv * u_tiling + u_uvOffset).rgb);
    }
    vec3 light = u_ambient + u_sunLight * max(dot(normal, u_sunDirection), 0.0);
    for (int which = 0; which < u_lampCount; ++which)
    {
        vec4 placeRange = u_lampPlaceRange[which];
        vec4 directionCone = u_lampDirectionCone[which];
        vec3 toLamp = placeRange.xyz - vWorldPosition;
        float squared = max(dot(toLamp, toLamp), 0.01);
        float metres = sqrt(squared);
        float through = metres / max(placeRange.w, 0.01);
        float reach = clamp(1.0 - through * through * through * through, 0.0, 1.0);
        vec3 toward = toLamp / metres;
        float cone = 1.0;
        if (directionCone.w > -1.5)
        {
            cone = smoothstep(directionCone.w, max(u_lampInner[which], directionCone.w + 1e-4),
                              dot(-toward, directionCone.xyz));
        }
        float facing = max(dot(normal, toward), 0.0);
        light += u_lampColor[which] * (reach * reach * cone * facing / squared);
    }
    vec3 seen = surface * light + u_emissive;
    float metresAway = length(toEye);
    if (u_hasDistanceTint == 1)
    {
        float past = max(metresAway - u_distanceTintStart, 0.0);
        float tinted = u_distanceTintAmount * (1.0 - exp(-past / u_distanceTintDistance));
        seen = seen * mix(vec3(1.0), u_distanceTint, tinted);
    }
    if (u_hasHaze == 1)
    {
        float past = max(metresAway - u_hazeStart, 0.0);
        seen = mix(seen, u_hazeRadiance, u_hazeAmount * (1.0 - exp(-past / u_hazeDistance)));
    }
    FragColor = vec4(EncodeSrgb(clamp(FeedTone(seen * u_exposure), 0.0, 1.0)), 1.0);
}
)GLSL";

    // One triangle over the target; the corners are the vertex's number.
    const char* kCameraFeedLookVertexShader = R"GLSL(
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // A security camera's picture of the feed (CameraSpec::feedLook "cctv"):
    // its signal's brightness alone, its blacks lifted as a cheap sensor's
    // gain lifts them, every other row dimmer, noise that changes every
    // other frame, darker toward the corners, each row slid a hair sideways
    // and a band of rows slid further where the signal slips, wandering
    // across the picture; a shade of green over the grey.
    const char* kCameraFeedLookFragmentShader = R"GLSL(
out vec4 FragColor;
uniform sampler2D u_world;
uniform vec2 u_size;
uniform float u_frame;
float FeedNoise(vec2 seed)
{
    vec3 folded = fract(vec3(seed.xyx) * 0.1031);
    folded += dot(folded, folded.yzx + 33.33);
    return fract((folded.x + folded.y) * folded.z);
}
void main()
{
    vec2 pixel = gl_FragCoord.xy;
    float row = floor(pixel.y);
    float tick = floor(u_frame * 0.5);
    float tearRow = fract(u_frame * 0.0031) * (u_size.y + 60.0) - 30.0;
    float inTear = 1.0 - smoothstep(0.0, 5.0, abs(pixel.y - tearRow));
    float slide = inTear * (FeedNoise(vec2(row, tick)) - 0.5) * 0.08 * u_size.x;
    slide += (FeedNoise(vec2(row * 1.7 + 3.0, tick * 0.37)) - 0.5) * 0.8;
    vec2 place = vec2((pixel.x + slide) / u_size.x, pixel.y / u_size.y);
    vec3 signal = texture(u_world, place).rgb;
    float grey = dot(signal, vec3(0.299, 0.587, 0.114)) * 1.12 + 0.035;
    grey *= 1.0 - 0.16 * step(1.0, mod(pixel.y, 2.0));
    grey += (FeedNoise(pixel + vec2(tick * 13.0, tick * 7.0)) - 0.5) * 0.10;
    vec2 fromCentre = place - 0.5;
    grey *= 1.0 - 0.7 * dot(fromCentre, fromCentre);
    FragColor = vec4(clamp(vec3(grey) * vec3(0.88, 1.0, 0.92), 0.0, 1.0), 1.0);
}
)GLSL";

    // The feed's curve and encoding on the CPU, for what it clears to.
    glm::vec3 CameraFeedShown(const glm::vec3& light)
    {
        const float kKnee = 0.75f;
        glm::vec3 shown = glm::max(light, glm::vec3(0.0f));
        for (int channel = 0; channel < 3; ++channel)
        {
            if (shown[channel] > kKnee)
            {
                shown[channel] = kKnee + (1.0f - kKnee) * (1.0f - std::exp(-(shown[channel] - kKnee) / (1.0f - kKnee)));
            }
        }
        return EncodeSrgb(glm::clamp(shown, glm::vec3(0.0f), glm::vec3(1.0f)));
    }
}

bool SceneRenderer::EnsureCameraFeedPrograms()
{
    if (cameraFeedProgram != 0 && cameraFeedLookProgram != 0 && cameraFeedVertexArray != 0)
    {
        return true;
    }
    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    if (cameraFeedProgram == 0)
    {
        std::string vertexShader = std::string(kGlslVersion) + kCameraFeedVertexShader;
        std::string fragmentShader = std::string(kGlslVersion) + kCameraFeedFragmentShader;
        cameraFeedProgram =
            GLProgram::LinkProgram(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/cameraFeed");
        if (cameraFeedProgram != 0)
        {
            glUseProgram(cameraFeedProgram);
            glUniform1i(glGetUniformLocation(cameraFeedProgram, "u_texture"), 0);
        }
    }
    if (cameraFeedLookProgram == 0)
    {
        std::string vertexShader = std::string(kGlslVersion) + kCameraFeedLookVertexShader;
        std::string fragmentShader = std::string(kGlslVersion) + kCameraFeedLookFragmentShader;
        cameraFeedLookProgram =
            GLProgram::LinkProgram(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/cameraFeedLook");
        if (cameraFeedLookProgram != 0)
        {
            glUseProgram(cameraFeedLookProgram);
            glUniform1i(glGetUniformLocation(cameraFeedLookProgram, "u_world"), 0);
        }
    }
    if (cameraFeedVertexArray == 0)
    {
        glGenVertexArrays(1, &cameraFeedVertexArray);
    }
    glUseProgram(static_cast<GLuint>(previousProgram));
    return cameraFeedProgram != 0 && cameraFeedLookProgram != 0;
}

bool SceneRenderer::EnsureCameraFeed(CameraFeed& feed, int width, int height, bool hasLook)
{
    if (feed.worldTexture != 0 && feed.width == width && feed.height == height && feed.hasLook == hasLook)
    {
        return true;
    }
    // Made again at its new size, or with or without its look's target.
    FreeCameraFeed(feed);

    auto makeTexture = [width, height]()
    {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return texture;
    };
    feed.worldTexture = makeTexture();
    glGenRenderbuffers(1, &feed.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, feed.depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glGenFramebuffers(1, &feed.worldFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, feed.worldFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, feed.worldTexture, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, feed.depth);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    feed.texture = feed.worldTexture;
    if (hasLook)
    {
        feed.texture = makeTexture();
        glGenFramebuffers(1, &feed.lookFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, feed.lookFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, feed.texture, 0);
        isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    feed.width = width;
    feed.height = height;
    feed.hasLook = hasLook;
    return isComplete;
}

void SceneRenderer::ReleaseCameraFeed(const std::string& name, CameraFeed& feed)
{
    AssetService* assets = Contexts::Get<AssetService>();
    if (assets != nullptr)
    {
        assets->SetLivePicture(name, 0);
    }
    FreeCameraFeed(feed);
}

void SceneRenderer::FreeCameraFeed(CameraFeed& feed)
{
    if (feed.texture != 0 && feed.texture != feed.worldTexture)
    {
        glDeleteTextures(1, &feed.texture);
    }
    if (feed.worldTexture != 0)
    {
        glDeleteTextures(1, &feed.worldTexture);
    }
    if (feed.depth != 0)
    {
        glDeleteRenderbuffers(1, &feed.depth);
    }
    if (feed.worldFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &feed.worldFramebuffer);
    }
    if (feed.lookFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &feed.lookFramebuffer);
    }
    feed = CameraFeed();
}

void SceneRenderer::ReleaseCameraFeeds()
{
    for (std::pair<const std::string, CameraFeed>& entry : cameraFeeds)
    {
        ReleaseCameraFeed(entry.first, entry.second);
    }
    cameraFeeds.clear();
    for (GLuint* program : {&cameraFeedProgram, &cameraFeedLookProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
    if (cameraFeedVertexArray != 0)
    {
        glDeleteVertexArrays(1, &cameraFeedVertexArray);
        cameraFeedVertexArray = 0;
    }
}

void SceneRenderer::DrawCameraFeeds(const glm::vec3& sunDirection, const glm::vec3& sunLight,
                                    const glm::vec3& ambient, const glm::vec3& background, float exposure)
{
    entt::registry& registry = scene.GetRegistry();
    AssetService* assets = Contexts::Get<AssetService>();
    for (std::pair<const std::string, CameraFeed>& entry : cameraFeeds)
    {
        entry.second.isHeld = false;
    }

    // The cameras that ask for a feed, each under its object's name: the
    // first of a name is the one that name shows.
    struct FeedCamera
    {
        entt::entity entity;
        std::string name;
        int width;
        int height;
    };
    std::vector<FeedCamera> feedCameras;
    auto cameras = registry.view<TransformComponent, CameraComponent, NameComponent>();
    for (entt::entity entity : cameras)
    {
        const CameraComponent& camera = cameras.get<CameraComponent>(entity);
        int width = std::min(camera.feedWidth, World::MaximumCameraFeedSide);
        int height = std::min(camera.feedHeight, World::MaximumCameraFeedSide);
        if (width <= 0 || height <= 0)
        {
            continue;
        }
        std::string name = "camera:" + cameras.get<NameComponent>(entity).name;
        bool isNamedAlready = false;
        for (const FeedCamera& other : feedCameras)
        {
            isNamedAlready = isNamedAlready || other.name == name;
        }
        if (!isNamedAlready)
        {
            feedCameras.push_back({entity, name, width, height});
        }
    }

    if (!feedCameras.empty() && assets != nullptr && EnsureCameraFeedPrograms())
    {
        GLint drawFramebuffer = 0;
        GLint readFramebuffer = 0;
        GLint previousProgram = 0;
        GLint viewport[4] = {0, 0, 0, 0};
        GLfloat clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
        glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
        glGetIntegerv(GL_VIEWPORT, viewport);
        glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
        GLboolean wasBlending = glIsEnabled(GL_BLEND);
        GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
        GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
        GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
        GLboolean depthWrites = GL_TRUE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
        bool wasPictureDepth = DepthRange::IsReversed();
        // A lens of its own, and the GL's own depth range for it, the
        // picture's put back after.
        DepthRange::UseStandard();
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glActiveTexture(GL_TEXTURE0);
        cameraFeedFrame++;

        const HazeAndClouds& air = frameHazeAndClouds;
        glm::vec3 shownBackground = background;
        if (air.hasHaze)
        {
            shownBackground = glm::mix(background, CameraFeedShown(air.hazeRadiance * exposure),
                                       std::clamp(air.hazeAmount, 0.0f, 1.0f));
        }

        auto locationOf = [this](const char* name)
        {
            return glGetUniformLocation(cameraFeedProgram, name);
        };
        glUseProgram(cameraFeedProgram);
        const GLint viewProjectionLocation = locationOf("u_viewProjection");
        const GLint modelLocation = locationOf("u_model");
        const GLint normalMatrixLocation = locationOf("u_normalMatrix");
        const GLint colorLocation = locationOf("u_color");
        const GLint hasTextureLocation = locationOf("u_hasTexture");
        const GLint tilingLocation = locationOf("u_tiling");
        const GLint uvOffsetLocation = locationOf("u_uvOffset");
        const GLint emissiveLocation = locationOf("u_emissive");
        glUniform3fv(locationOf("u_sunDirection"), 1, glm::value_ptr(sunDirection));
        glUniform3fv(locationOf("u_sunLight"), 1, glm::value_ptr(sunLight));
        glUniform3fv(locationOf("u_ambient"), 1, glm::value_ptr(ambient));
        glUniform1f(locationOf("u_exposure"), exposure);
        glUniform1i(locationOf("u_hasHaze"), air.hasHaze ? 1 : 0);
        glUniform3fv(locationOf("u_hazeRadiance"), 1, glm::value_ptr(air.hazeRadiance));
        glUniform1f(locationOf("u_hazeAmount"), air.hazeAmount);
        glUniform1f(locationOf("u_hazeStart"), air.hazeStart);
        glUniform1f(locationOf("u_hazeDistance"), std::max(air.hazeDistance, 1e-3f));
        glUniform1i(locationOf("u_hasDistanceTint"), air.hasDistanceTint ? 1 : 0);
        glUniform3fv(locationOf("u_distanceTint"), 1, glm::value_ptr(air.distanceTint));
        glUniform1f(locationOf("u_distanceTintAmount"), air.distanceTintAmount);
        glUniform1f(locationOf("u_distanceTintStart"), air.distanceTintStart);
        glUniform1f(locationOf("u_distanceTintDistance"), std::max(air.distanceTintDistance, 1e-3f));

        for (const FeedCamera& feedCamera : feedCameras)
        {
            const TransformComponent& transform = cameras.get<TransformComponent>(feedCamera.entity);
            const CameraComponent& camera = cameras.get<CameraComponent>(feedCamera.entity);
            CameraFeed& feed = cameraFeeds[feedCamera.name];
            bool hasLook = camera.feedLook == "cctv";
            if (!EnsureCameraFeed(feed, feedCamera.width, feedCamera.height, hasLook))
            {
                continue;
            }
            feed.isHeld = true;

            // Where its Transform puts it, down its own -Z with its own +Y
            // up, as the Game view's camera looks. The target's first row is
            // the picture's bottom one, as a loaded image's is.
            glm::quat turn = RotationMath::ToQuat(transform.rotation);
            glm::vec3 eye(transform.x, transform.y, transform.z);
            float fieldOfView = glm::radians(std::clamp(camera.fieldOfView, 1.0f, 179.0f));
            float nearPlane = std::max(camera.nearPlane, 1e-3f);
            float farPlane = std::max(camera.farPlane, nearPlane * 2.0f);
            glm::mat4 lens = glm::perspective(
                fieldOfView, static_cast<float>(feedCamera.width) / static_cast<float>(feedCamera.height), nearPlane,
                farPlane);
            glm::mat4 viewProjection =
                lens * glm::lookAt(eye, eye + turn * glm::vec3(0.0f, 0.0f, -1.0f), turn * glm::vec3(0.0f, 1.0f, 0.0f));

            // The lamps nearest it, by how far off the edge of each one's
            // reach is.
            std::vector<int> nearest(frameLamps.size());
            for (size_t index = 0; index < nearest.size(); ++index)
            {
                nearest[index] = static_cast<int>(index);
            }
            auto edgeDistance = [this, &eye](int index)
            {
                const glm::vec4& placeRange = frameLamps[static_cast<size_t>(index)].placeRange;
                return glm::length(glm::vec3(placeRange) - eye) - placeRange.w;
            };
            std::sort(nearest.begin(), nearest.end(),
                      [&edgeDistance](int first, int second)
                      {
                          return edgeDistance(first) < edgeDistance(second);
                      });
            int lampCount = std::min(static_cast<int>(nearest.size()), kCameraFeedLamps);
            glm::vec4 lampPlaces[kCameraFeedLamps];
            glm::vec3 lampColors[kCameraFeedLamps];
            glm::vec4 lampCones[kCameraFeedLamps];
            float lampInners[kCameraFeedLamps];
            for (int which = 0; which < lampCount; ++which)
            {
                const LampGpu& lamp = frameLamps[static_cast<size_t>(nearest[static_cast<size_t>(which)])];
                lampPlaces[which] = lamp.placeRange;
                lampColors[which] = glm::vec3(lamp.color);
                lampCones[which] = lamp.directionCone;
                lampInners[which] = lamp.extra.x;
            }

            glUseProgram(cameraFeedProgram);
            glBindFramebuffer(GL_FRAMEBUFFER, feed.worldFramebuffer);
            glViewport(0, 0, feed.width, feed.height);
            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
            glClearColor(shownBackground.r, shownBackground.g, shownBackground.b, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glUniformMatrix4fv(viewProjectionLocation, 1, GL_FALSE, glm::value_ptr(viewProjection));
            glUniform3fv(locationOf("u_eye"), 1, glm::value_ptr(eye));
            glUniform1i(locationOf("u_lampCount"), lampCount);
            if (lampCount > 0)
            {
                glUniform4fv(locationOf("u_lampPlaceRange"), lampCount, glm::value_ptr(lampPlaces[0]));
                glUniform3fv(locationOf("u_lampColor"), lampCount, glm::value_ptr(lampColors[0]));
                glUniform4fv(locationOf("u_lampDirectionCone"), lampCount, glm::value_ptr(lampCones[0]));
                glUniform1fv(locationOf("u_lampInner"), lampCount, lampInners);
            }

            // A part in its colour, its image and its glow. A feed's own
            // texture is not read while it is drawn into: a screen that
            // shows this feed is drawn in its colour alone.
            auto usePart = [&](const glm::vec4& color, GLuint texture, const EntityMaterial& material)
            {
                if (texture == feed.worldTexture || texture == feed.texture)
                {
                    texture = 0;
                }
                glUniform4fv(colorLocation, 1, glm::value_ptr(color));
                glUniform1i(hasTextureLocation, (texture != 0) ? 1 : 0);
                glBindTexture(GL_TEXTURE_2D, texture);
                if (texture != 0)
                {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
                }
                glUniform2fv(tilingLocation, 1, glm::value_ptr(material.tiling));
                glUniform2fv(uvOffsetLocation, 1, glm::value_ptr(material.uvOffset));
                glUniform3fv(emissiveLocation, 1, glm::value_ptr(material.emissive));
            };
            // A mesh, a library's or a generated one's, at `model`, each of
            // its parts as itself.
            auto drawObject = [&](const Mesh* mesh, const DynamicMesh* uploaded, const GeneratedMesh* made,
                                  const glm::mat4& model, const glm::vec4& color, GLuint texture,
                                  const EntityMaterial& material)
            {
                glm::mat3 normalMatrix = NormalMatrix(model);
                glUniformMatrix4fv(modelLocation, 1, GL_FALSE, glm::value_ptr(model));
                glUniformMatrix3fv(normalMatrixLocation, 1, GL_FALSE, glm::value_ptr(normalMatrix));
                if (mesh != nullptr)
                {
                    glBindVertexArray(mesh->vao);
                    if (mesh->sections.empty())
                    {
                        usePart(color, texture, material);
                        DrawMeshIndices(0, mesh->indexCount);
                        return;
                    }
                    for (const MeshSection& section : mesh->sections)
                    {
                        if (section.materialIndex < 0 ||
                            section.materialIndex >= static_cast<int>(mesh->materials.size()))
                        {
                            usePart(color, texture, material);
                        }
                        else
                        {
                            const MeshMaterial& own = mesh->materials[section.materialIndex];
                            if (IsSeenThrough(own))
                            {
                                continue;
                            }
                            usePart(PartColor(color, own), assets->TextureForName(own.baseColorTexture),
                                    PartMaterial(material, own, *assets));
                        }
                        DrawMeshIndices(static_cast<GLsizei>(section.firstVertex),
                                        static_cast<GLsizei>(section.vertexCount));
                    }
                    return;
                }
                if (uploaded == nullptr || made == nullptr || !uploaded->Bind())
                {
                    return;
                }
                if (made->sections.empty())
                {
                    usePart(color, texture, material);
                    uploaded->DrawBoundRange(0, uploaded->IndexCount());
                    return;
                }
                for (const GeneratedMeshSection& section : made->sections)
                {
                    if (section.materialIndex >= 0 && section.materialIndex < static_cast<int>(made->materials.size()))
                    {
                        const MeshMaterial& own = made->materials[section.materialIndex];
                        usePart(PartColor(color, own), assets->TextureForName(own.baseColorTexture),
                                SectionMaterial(material, own, *assets));
                    }
                    else
                    {
                        usePart(SectionColor(color, section.color), texture, material);
                    }
                    uploaded->DrawBoundRange(static_cast<GLsizei>(section.firstIndex),
                                             static_cast<GLsizei>(section.indexCount));
                }
            };

            // The objects drawn alone, then those drawn together, each as
            // the picture placed it.
            auto objects = registry.view<TransformComponent, MeshRendererComponent>();
            for (entt::entity entity : objects)
            {
                const PlacedObject* placed = PlacedObjectAt(static_cast<unsigned int>(entt::to_entity(entity)));
                if (placed == nullptr || placed->way != PlacedObject::Way::Alone)
                {
                    continue;
                }
                const MeshRendererComponent& render = objects.get<MeshRendererComponent>(entity);
                if (!render.showsInFeeds || render.opacity < 1.0f || render.transmission > 0.0f)
                {
                    continue;
                }
                glm::mat4 model = EntityModel(objects.get<TransformComponent>(entity));
                if (IsMeshOutsideView(placed->mesh, placed->generated, viewProjection * model))
                {
                    continue;
                }
                const DynamicMesh* uploaded =
                    (placed->generated != nullptr) ? &GeneratedMeshFor(*placed->generated) : nullptr;
                const GeneratedMesh* made = (placed->generated != nullptr) ? placed->generated->mesh.get() : nullptr;
                drawObject(placed->mesh, uploaded, made, model, HexToColor(render.colorHex),
                           assets->TextureForName(render.textureName), MaterialOf(render));
            }
            for (const ObjectCopy& copy : objectCopies)
            {
                const PlacedObject* placed = PlacedObjectAt(copy.slot);
                if (placed == nullptr || placed->way != PlacedObject::Way::Instanced || copy.group < 0 ||
                    copy.group >= static_cast<int>(objectGroups.size()))
                {
                    continue;
                }
                const ObjectGroup& group = objectGroups[static_cast<size_t>(copy.group)];
                if (!group.isDrawable || group.levelCount <= 0 || group.meshRenderer == nullptr)
                {
                    continue;
                }
                const MeshRendererComponent& render = *group.meshRenderer;
                if (!render.showsInFeeds || render.opacity < 1.0f || render.transmission > 0.0f)
                {
                    continue;
                }
                const InstanceMesh& level = group.meshes[std::clamp(copy.copy.level, 0, group.levelCount - 1)];
                if (IsMeshOutsideView(level.mesh, nullptr, viewProjection * copy.copy.model))
                {
                    continue;
                }
                drawObject(level.mesh, level.generatedMesh, level.made, copy.copy.model,
                           glm::vec4(copy.copy.tint, 1.0f), assets->TextureForName(render.textureName),
                           MaterialOf(render));
            }
            glBindVertexArray(0);
            glBindTexture(GL_TEXTURE_2D, 0);

            // Its look, from what was drawn into what is shown.
            if (feed.hasLook)
            {
                glBindFramebuffer(GL_FRAMEBUFFER, feed.lookFramebuffer);
                glDisable(GL_DEPTH_TEST);
                glDepthMask(GL_FALSE);
                glUseProgram(cameraFeedLookProgram);
                glUniform2f(glGetUniformLocation(cameraFeedLookProgram, "u_size"), static_cast<float>(feed.width),
                            static_cast<float>(feed.height));
                glUniform1f(glGetUniformLocation(cameraFeedLookProgram, "u_frame"),
                            static_cast<float>(cameraFeedFrame % 100000u));
                glBindTexture(GL_TEXTURE_2D, feed.worldTexture);
                glBindVertexArray(cameraFeedVertexArray);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                glBindVertexArray(0);
                glBindTexture(GL_TEXTURE_2D, 0);
            }
            assets->SetLivePicture(feedCamera.name, feed.texture);
        }

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glUseProgram(static_cast<GLuint>(previousProgram));
        glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
        glDepthMask(depthWrites);
        if (wasBlending)
        {
            glEnable(GL_BLEND);
        }
        if (wasScissoring)
        {
            glEnable(GL_SCISSOR_TEST);
        }
        if (wasDepthTesting)
        {
            glEnable(GL_DEPTH_TEST);
        }
        else
        {
            glDisable(GL_DEPTH_TEST);
        }
        if (wasCulling)
        {
            glEnable(GL_CULL_FACE);
        }
        if (wasPictureDepth)
        {
            DepthRange::UsePicture();
        }
    }

    // A feed no camera drew this frame goes, and its name with it.
    for (std::unordered_map<std::string, CameraFeed>::iterator entry = cameraFeeds.begin();
         entry != cameraFeeds.end();)
    {
        if (entry->second.isHeld)
        {
            ++entry;
            continue;
        }
        ReleaseCameraFeed(entry->first, entry->second);
        entry = cameraFeeds.erase(entry);
    }
}

void SceneRenderer::ReleaseSkyCube()
{
    ReleaseWorldCube();
    if (skyCubeTexture != 0)
    {
        glDeleteTextures(1, &skyCubeTexture);
        glDeleteFramebuffers(1, &skyCubeFramebuffer);
    }
    skyCubeTexture = 0;
    skyCubeFramebuffer = 0;
    hasSkyCube = false;
}

void SceneRenderer::DrawSky(const glm::mat4& viewProjection, int targetWidth, int targetHeight,
                            const glm::vec3& sunDirection, const glm::vec3& sunDiskRadiance, float exposure,
                            int toneMapping, float keepColor, const CameraLook& look, float pixelAngle)
{
    if (skyProgram == 0 || skyTexture == 0)
    {
        return;
    }
    GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    const EnvironmentSpec& environment = scene.AuthoredScene().environment;
    glUseProgram(skyProgram);
    UseBend(skyProgram, true);
    glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
    glUniformMatrix4fv(locSkyInverseViewProjection, 1, GL_FALSE, glm::value_ptr(inverseViewProjection));
    glUniform2f(locSkyViewportSize, static_cast<float>(targetWidth), static_cast<float>(targetHeight));
    glUniform3fv(locSkySunDirection, 1, glm::value_ptr(sunDirection));
    glUniform3fv(locSkySunDisk, 1, glm::value_ptr(sunDiskRadiance));
    float halfAngle = glm::radians(0.5f * atmosphere.Parameters().sunAngularDiameter);
    glUniform1f(locSkySunDiskCosine, std::cos(halfAngle));
    glUniform1f(locSkyExposure, exposure);
    glUniform1i(locSkyToneMapping, toneMapping);
    glUniform1f(locSkyKeepColor, keepColor);
    // A stylised horizon (Sands E33), none unless the scene names one with a
    // colour that is not black.
    glm::vec3 horizonTint(1.0f);
    float horizonAmount = 0.0f;
    glm::vec3 encodedHorizon(1.0f);
    if (environment.hasSkyHorizon && std::isfinite(environment.skyHorizonAmount) &&
        ParseHexColor(environment.skyHorizonColorHex, encodedHorizon))
    {
        glm::vec3 horizon = DecodeSrgb(encodedHorizon);
        float luminance = glm::dot(horizon, glm::vec3(0.2126f, 0.7152f, 0.0722f));
        if (luminance > 1e-4f)
        {
            horizonTint = horizon / luminance;
            horizonAmount = std::clamp(environment.skyHorizonAmount, 0.0f, 1.0f);
        }
    }
    float horizonDegrees = std::isfinite(environment.skyHorizonDegrees)
                               ? std::clamp(environment.skyHorizonDegrees, 0.5f, 90.0f)
                               : 30.0f;
    glUniform3fv(locSkyHorizonTint, 1, glm::value_ptr(horizonTint));
    glUniform1f(locSkyHorizonAmount, horizonAmount);
    glUniform1f(locSkyHorizonSine, std::sin(glm::radians(horizonDegrees)));
    // A painted sky (Sands E44), none (amount 0) unless the scene names one.
    glUniform1f(locSkyPaintAmount, frameSkyPaint.amount);
    glUniform1f(locSkyCloudCrisp, frameCloudCrisp);
    glUniform3fv(locSkyPaintZenith, 1, glm::value_ptr(frameSkyPaint.zenith));
    glUniform3fv(locSkyPaintMiddle, 1, glm::value_ptr(frameSkyPaint.middle));
    glUniform3fv(locSkyPaintHorizon, 1, glm::value_ptr(frameSkyPaint.horizon));
    glUniform1f(locSkyPaintMiddleSine, frameSkyPaint.middleSine);
    glUniform3fv(locSkyPaintGlow, 1, glm::value_ptr(frameSkyPaint.glow));
    glUniform1f(locSkyPaintGlowRadians, frameSkyPaint.glowRadians);
    // Its stars (Sands E46), none (black) unless the scene names them, each a
    // share of a pixel's angle across.
    glUniform3fv(locSkyStarLight, 1, glm::value_ptr(frameSkyPaint.starLight));
    glUniform1f(locSkyStarCells, frameSkyPaint.starCells);
    glUniform1f(locSkyStarShare, frameSkyPaint.starShare);
    glUniform1f(locSkyStarSize, frameSkyPaint.starSize);
    // A Milky Way and a moon, none (amount 0) unless the scene names them.
    glUniform1f(locSkyMilkyWayAmount, frameSkyPaint.milkyWayAmount);
    glUniform3fv(locSkyMilkyWayColor, 1, glm::value_ptr(frameSkyPaint.milkyWayColor));
    glUniform3fv(locSkyMilkyWayHeart, 1, glm::value_ptr(frameSkyPaint.milkyWayHeart));
    glUniform3fv(locSkyMilkyWayPole, 1, glm::value_ptr(frameSkyPaint.milkyWayPole));
    glUniform3fv(locSkyMilkyWayTop, 1, glm::value_ptr(frameSkyPaint.milkyWayTop));
    glUniform1f(locSkyMilkyWayWidth, frameSkyPaint.milkyWayWidth);
    glUniform1f(locSkyMoonAmount, frameSkyPaint.moonAmount);
    glUniform3fv(locSkyMoonDirection, 1, glm::value_ptr(frameSkyPaint.moonDirection));
    glUniform1f(locSkyMoonRadius, frameSkyPaint.moonRadius);
    glUniform3fv(locSkyMoonColor, 1, glm::value_ptr(frameSkyPaint.moonColor));
    glUniform3fv(locSkyMoonShade, 1, glm::value_ptr(frameSkyPaint.moonShade));
    glUniform3fv(locSkyMoonGlow, 1, glm::value_ptr(frameSkyPaint.moonGlow));
    glUniform1f(locSkyMoonGlowRadians, frameSkyPaint.moonGlowRadians);
    glUniform1f(locSkyPixelAngle, std::max(pixelAngle, 1e-6f));
    // Its grain (Sands E66e), none unless the scene names one: a size in the
    // pixels of a picture 1080 high, a pixel at least, as an angle.
    float skyGrain = 0.0f;
    float skyGrainPixels = 1.0f;
    if (environment.hasPhysicalSky && RasterDebug().skyGrain && std::isfinite(environment.skyGrain) &&
        std::isfinite(environment.skyGrainPixels))
    {
        skyGrain = std::clamp(environment.skyGrain, 0.0f, 0.2f);
        skyGrainPixels = std::max(std::clamp(environment.skyGrainPixels, 1.0f, 8.0f) *
                                      static_cast<float>(targetHeight) / 1080.0f,
                                  1.0f);
    }
    glUniform1f(locSkyGrain, skyGrain);
    glUniform1f(locSkyGrainAngle, std::max(pixelAngle, 1e-6f) * skyGrainPixels);
    // The haze and the clouds (Sands E35), the camera where the view meets
    // the clouds' layer from.
    glUniform3fv(locSkyCameraPosition, 1, glm::value_ptr(lastView.eyePosition));
    UseHazeAndClouds(skyHazeAndClouds, kSkyCloudPatternUnit, CloudVolumeImage::Picture);
    CameraLooks::Upload(skyLook, look);
    glUniform1i(locSkyView, kSkyTextureUnit);
    glActiveTexture(GL_TEXTURE0 + kSkyTextureUnit);
    glBindTexture(GL_TEXTURE_2D, skyTexture);
    glBindVertexArray(skyVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    // The pattern's unit is the object program's ground layer coverage's.
    glActiveTexture(GL_TEXTURE0 + kSkyCloudPatternUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + kSkyCloudThroughUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    glDepthMask(depthWrites);
    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
}
