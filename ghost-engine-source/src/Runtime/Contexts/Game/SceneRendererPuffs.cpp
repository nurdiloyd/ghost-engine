#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/ToneCurveGlsl.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// Soft particles (sands-engine.md E37): every puff ParticleSystem's puffs,
// drawn after what is seen through as quads that face the camera, back to
// front, each one lit by the scene's light and faded against the depth the
// frame was drawn with. A puff with a stretch is a streak (E45): a quad along
// it, turned about it to face the camera, no thinner than about a pixel. A
// crisp system's puffs are 2D sprites (E55): whole to their edges, cut there
// over about a pixel, and lit by their own light as far as its glow says; a
// flat system's lie flat instead of facing the camera. A solid system's are
// bits of the ground and not dust in the air (E56): lit by the sun's light
// whole and the fill's in the scene's shade, as a surface is; and, standing up
// off it, in the colours of a ground layer's own shade and night. A system seen
// through (E60) is drawn whole through what stands within its seenThroughMetres
// in front of a puff, and hidden behind what stands farther. A system with a
// picture draws it over each puff's square, a flipbook's cell a puff, and one
// lit across lights each round puff as a ball (graphics-quality.md M5). One
// whose picture is lit from six ways lights it as the volume it was baked from,
// a puff may be turned, and dust takes the light a surface beside it takes:
// the sky from above, the ground from below, both in the scene's shade (E115).
// Where its motion says so a puff's stretch makes it a long ball and not a
// line (E121): as wide as it is from every side, as long as its axis is seen,
// lit as a round one. And dust shades dust (DustShadow, E121), looked up at
// each corner, so a cloud has a lit side and a shaded one across its puffs.
namespace
{
    // The units the puff program reads: the sun's shadow (and its raw depth
    // six on, SunShadowMap's), the object program's; the frame's depth; the
    // air's tables, AerialPerspectiveGlsl's.
    constexpr int kPuffShadowUnit = 1;
    constexpr int kPuffDepthUnit = 2;
    // And the clouds' pattern (Sands E35), for their shadows.
    constexpr int kPuffCloudUnit = 3;
    // A heightfield's far shadow (TerrainShadow).
    constexpr int kPuffTerrainShadowUnit = 4;
    // The shade dust casts (DustShadow), read in the vertex stage.
    constexpr int kPuffDustShadowUnit = 5;
    // The systems' pictures (graphics-quality.md M5), past the air's tables:
    // so many at once, so puffs of that many pictures among each other, back
    // to front, are one draw and not one each (E115). The last units every GL
    // has in a fragment shader.
    constexpr int kPuffImageUnit = 12;
    constexpr int kMostPuffImages = 4;
    // Floats a puff hands the GPU: its centre and radius, its colour and
    // opacity, its batch's softness, sun glow, crispness, flatness and
    // solidness (1, 2 and 4 of one whole number; E55, E56) and own light's
    // share (E55), and its stretch (E45) and its batch's brightness, and how
    // far it is seen through what stands in front of it (E60), the cell of
    // its system's flipbook it shows and the flipbook's columns and rows
    // (graphics-quality.md M5; picture and lit across are 8 and 16 of the
    // whole number, a picture lit from six ways 32, a long ball 64, dust off
    // the ground layer 128); how far
    // it is turned and which of the draw's pictures is its own (E115), and how
    // near the camera it fades away and how much of the sun it takes (E121).
    constexpr int kPuffFloats = 24;
    constexpr int kPuffAttributes = kPuffFloats / 4;

    const char* kPuffVertexShader = R"GLSL(
layout(location = 0) in vec4 a_puff;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec4 a_style;
layout(location = 3) in vec4 a_stretch;
layout(location = 4) in vec4 a_through;
layout(location = 5) in vec4 a_turn;
uniform mat4 u_viewProjection;
uniform vec3 u_cameraRight;
uniform vec3 u_cameraUp;
uniform vec3 u_cameraPosition;
uniform vec3 u_sunDirection;
// The share of the sun's light a cloud's shadow takes (Sands E35).
uniform float u_cloudShadow;
// The metres a pixel spans a metre from the camera (E45).
uniform float u_pixelMetres;
out vec2 vCorner;
out vec3 vWorldPosition;
flat out vec4 vColor;
flat out vec4 vStyle;
flat out float vBrightness;
flat out float vSolid;
flat out float vOffLayer;
flat out float vLayerDust;
flat out float vRadius;
flat out float vVisibility;
flat out float vHalfLength;
flat out float vThinning;
flat out float vSeenThrough;
flat out vec4 vImage;
flat out float vLitAcross;
// How a puff lies (E115, E121): its picture's right, its up and the way out of
// it, in the world; which of the draw's pictures is its own; where its picture
// is lit from six ways, the sun's way and the sky's as the picture has them (to
// its right, above it, toward the eye); and the share of the sun the ground
// under it has.
flat out vec3 vPictureRight;
flat out vec3 vPictureUp;
flat out vec3 vPictureOut;
flat out float vSlot;
flat out float vLitSixWays;
flat out vec3 vSunWay;
flat out vec3 vUpWay;
flat out float vGroundSun;
// What the dust between it and the sun leaves a corner of it (E121), and how
// near the camera it fades away.
out float vDustSun;
flat out float vNearMetres;

// A way in the world as the puff's picture has it.
vec3 PictureWay(vec3 way)
{
    return vec3(dot(way, vPictureRight), dot(way, vPictureUp), dot(way, vPictureOut));
}

// A puff is a quad facing the camera, its corners from the vertex's number,
// and the sun's shadow, and a cloud's, looked up once, at its centre: a puff
// is soft, and puffs overlap many times over, which a lookup a pixel would
// pay for. A streak (E45) is a quad along its stretch, as wide as its radius
// across it, turned about it to face the camera, and round at its ends; drawn
// no thinner than three quarters of a pixel either side, and as much fainter
// as it was drawn wider. Its corner is in its drawn radii, the line's own
// half length among them along it. A flat one (E55) lies in the plane of its
// line and the level across it, a round one level, drawn no thinner than
// a pixel as it is seen, however slant, and as white.
void main()
{
    float cloudLight = 1.0;
    if (u_hasClouds == 1 && u_sunDirection.y > 0.0)
    {
        if (u_cloudVolume == 1)
        {
            // A volume's shadow (Sands E51), read off its map.
            cloudLight = 1.0 - u_cloudShadow * (1.0 - CloudVolumeThrough(a_puff.xyz, u_sunDirection));
        }
        else
        {
            vec2 under = a_puff.xz + u_sunDirection.xz * ((u_cloudHeight - a_puff.y) / u_sunDirection.y);
            cloudLight = 1.0 - u_cloudShadow * CloudShare(under);
        }
    }
    vec2 corners[4] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0), vec2(1.0, 1.0));
    vec2 corner = corners[gl_VertexID];
    float radius = a_puff.w;
    float halfLength = length(a_stretch.xyz);
    vec2 turn = vec2(cos(a_turn.x), sin(a_turn.x));
    vPictureRight = u_cameraRight * turn.x + u_cameraUp * turn.y;
    vPictureUp = u_cameraUp * turn.x - u_cameraRight * turn.y;
    vPictureOut = cross(u_cameraRight, u_cameraUp);
    vec3 world = a_puff.xyz + (vPictureRight * corner.x + vPictureUp * corner.y) * radius;
    vCorner = corner;
    vHalfLength = 0.0;
    vThinning = 1.0;
    int flags = int(a_style.z + 0.5);
    if ((flags & 2) != 0)
    {
        vec3 along = vec3(0.0, 0.0, 1.0);
        vec3 across = vec3(1.0, 0.0, 0.0);
        if (halfLength > 0.0)
        {
            along = a_stretch.xyz / halfLength;
            vec3 level = cross(along, vec3(0.0, 1.0, 0.0));
            across = (length(level) > 0.001) ? normalize(level) : vec3(1.0, 0.0, 0.0);
        }
        vec3 toCamera = u_cameraPosition - a_puff.xyz;
        float fromCamera = max(length(toCamera), 0.001);
        vec3 view = toCamera / fromCamera;
        // How much of its width the view sees, across its line as the line
        // is seen: its face's share of the view over its line's, so none is
        // lost for one running away from the camera and all but the slant's
        // sine for one running across it; a round one's by its face, the
        // way it is seen slantest.
        float faceSeen = abs(dot(normalize(cross(across, along)), view));
        float alongView = dot(along, view);
        float lineSeen = (halfLength > 0.0) ? sqrt(max(1.0 - alongView * alongView, 0.0)) : 1.0;
        float seen = clamp(faceSeen / max(lineSeen, 0.05), 0.05, 1.0);
        // Never thinner than a pixel as it is seen, and as white: a flat line
        // far off stays a crisp line a pixel wide, where one widened further
        // and faded to keep its light looked smeared and washed out.
        float drawnRadius = max(radius, 0.5 * u_pixelMetres * fromCamera / seen);
        vThinning = 1.0;
        radius = drawnRadius;
        vHalfLength = halfLength / radius;
        world = a_puff.xyz + across * (corner.x * radius) + along * (corner.y * (halfLength + radius));
        vCorner = vec2(corner.x, corner.y * (vHalfLength + 1.0));
    }
    else if ((flags & 64) != 0 && halfLength > 0.0)
    {
        // A long ball (E121): its outline is an ellipse as wide as the ball
        // and as long as its axis is seen, round when seen end on. Its picture
        // is laid along it, over or turned about by where its turn stands, and
        // a little aslant, so puffs of one picture side by side differ.
        vec3 axis = a_stretch.xyz / halfLength;
        vec3 toward = normalize(u_cameraPosition - a_puff.xyz);
        vec3 across = axis - toward * dot(axis, toward);
        float seen = length(across);
        vec3 along = (seen > 0.001) ? across / seen : u_cameraUp;
        vec3 beside = cross(along, toward);
        float slant = 0.22 * sin(a_turn.x * 5.0);
        vec3 pictureUp = along * cos(slant) + beside * sin(slant);
        vec3 pictureRight = cross(pictureUp, toward);
        float whole = radius + halfLength;
        float halfSeen = sqrt(radius * radius * (1.0 - seen * seen) + whole * whole * seen * seen);
        vPictureRight = pictureRight * (turn.x < 0.0 ? -1.0 : 1.0);
        vPictureUp = pictureUp * (turn.y < 0.0 ? -1.0 : 1.0);
        vPictureOut = toward;
        world = a_puff.xyz + vPictureRight * (corner.x * radius) + vPictureUp * (corner.y * halfSeen);
        halfLength = 0.0;
    }
    else if (halfLength > 0.0)
    {
        vec3 along = a_stretch.xyz / halfLength;
        vec3 toCamera = u_cameraPosition - a_puff.xyz;
        float distance = max(length(toCamera), 0.001);
        vec3 across = cross(along, toCamera / distance);
        float acrossLength = length(across);
        float drawnRadius = max(radius, 0.75 * u_pixelMetres * distance);
        vThinning = radius / drawnRadius;
        radius = drawnRadius;
        if (acrossLength > 0.001)
        {
            // Seen end on, the line is the round dot it would be.
            vHalfLength = halfLength / radius;
            world = a_puff.xyz + (across / acrossLength) * (corner.x * radius) +
                    along * (corner.y * (halfLength + radius));
            vCorner = vec2(corner.x, corner.y * (vHalfLength + 1.0));
        }
        else
        {
            world = a_puff.xyz + (u_cameraRight * corner.x + u_cameraUp * corner.y) * radius;
        }
    }
    vWorldPosition = world;
    vColor = a_color;
    vStyle = vec4(a_style.xy, float(flags & 1), a_style.w);
    vBrightness = a_stretch.w;
    vSolid = float((flags >> 2) & 1);
    // A solid one that is not flat is a bit of the layer itself; a flat one
    // is a stain on whatever it lies on, the bare floor too.
    vOffLayer = ((flags & 4) != 0 && (flags & 2) == 0) ? 1.0 : 0.0;
    vLayerDust = ((flags & 128) != 0) ? 1.0 - vOffLayer : 0.0;
    vRadius = radius + halfLength;
    vSeenThrough = a_through.x;
    // Its picture's flipbook (M5): whether it has one, its cell, columns and
    // rows; and lit across, a round puff facing the camera only.
    vImage = vec4(float((flags >> 3) & 1), a_through.yzw);
    bool isRound = (flags & 2) == 0 && halfLength <= 0.0;
    vLitAcross = ((flags & 16) != 0 && isRound) ? 1.0 : 0.0;
    // A picture lit from six ways (E115): on a streak or a flat puff its
    // light is the mean of them.
    vLitSixWays = ((flags & 32) != 0) ? (isRound ? 2.0 : 1.0) : 0.0;
    vSlot = a_turn.y;
    vSunWay = PictureWay(u_sunDirection);
    vUpWay = PictureWay(vec3(0.0, 1.0, 0.0));
    // And in a heightfield's far shadow (TerrainShadow): dust in a dune's
    // shade is not lit by the sun.
    vDustSun = DustSunShare(mix(a_puff.xyz, world, 0.8));
    vNearMetres = a_turn.z;
    float terrainSun = TerrainSunVisibility(a_puff.xyz);
    // Thick dust in a thing's shadow is lit by the dust beside it that is not
    // (E121): as much of the sun's light goes round in it as it takes.
    vVisibility = min(max(SunVisibility(a_puff.xyz, u_sunDirection), a_turn.w), terrainSun) * cloudLight;
    vGroundSun = terrainSun * cloudLight;
    gl_Position = BendClip(u_viewProjection * vec4(world, 1.0), world.xz);
}
)GLSL";

    const char* kPuffFragmentShaderHead = R"GLSL(
in vec2 vCorner;
in vec3 vWorldPosition;
flat in vec4 vColor;
flat in vec4 vStyle;
flat in float vBrightness;
flat in float vSolid;
flat in float vOffLayer;
flat in float vLayerDust;
flat in float vRadius;
flat in float vVisibility;
flat in float vHalfLength;
flat in float vThinning;
flat in float vSeenThrough;
flat in vec4 vImage;
flat in float vLitAcross;
flat in vec3 vPictureRight;
flat in vec3 vPictureUp;
flat in vec3 vPictureOut;
flat in float vSlot;
flat in float vLitSixWays;
flat in vec3 vSunWay;
flat in vec3 vUpWay;
flat in float vGroundSun;
in float vDustSun;
flat in float vNearMetres;
uniform vec3 u_cameraPosition;
uniform vec3 u_cameraRight;
uniform vec3 u_cameraUp;
uniform sampler2D u_puffImages[4];
// The projection's [2][2] and [3][2], which carry a depth back to metres.
uniform vec2 u_depthTerms;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform sampler2D u_sceneDepth;
uniform vec3 u_sunDirection;
// The sun's light on a face turned to it, and the fill's.
uniform vec3 u_sunLight;
uniform vec3 u_fillLight;
// What the ground sends up (E115): by the fill on it, and by the sun on it.
uniform vec3 u_groundLight;
uniform vec3 u_groundSunLight;
// What the fill's light is multiplied by (E56, E115): 1 where the scene names
// no shade colour.
uniform vec3 u_fillShade;
// The ground layer's colour in the shade over its own, and at a luminance of
// 1, and how much of it, as
// of how much of the sun and how softly (GroundLayerLook's shade); and its
// colour by night at a luminance of 1, its brightness in it, and its share.
uniform vec3 u_layerShadeTint;
uniform vec3 u_layerShadeHue;
uniform vec3 u_layerShade;
uniform vec4 u_layerNight;
uniform float u_exposure;
uniform int u_toneMapping;
// The haze (Sands E35), as the object program takes it.
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
// The tint over distance (Sands E44), as the object program takes it.
uniform int u_hasDistanceTint;
uniform vec3 u_distanceTint;
uniform float u_distanceTintAmount;
uniform float u_distanceTintStart;
uniform float u_distanceTintDistance;
// The light, and what the puff takes off the display layer behind it
// (LightTarget), as the object program writes them.
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 FragDisplay;
)GLSL";

    // The lamps on a puff (graphics-quality.md M5): every lamp its cluster
    // lists, by the square of the distance to its reach and its cone, the
    // same from every side, as dust takes light; none where the GL has no
    // clusters.
    const char* kPuffLampGlsl = R"GLSL(
// A ball's light across its face (graphics-quality.md M5), by the cosine of
// the angle between its normal and the light: wrapped, so the side away is
// not black, as light through a puff is not: 2 facing it, 0.5 away, and 1
// over a ball's whole surface, the light of a puff lit the same all over.
float AcrossLight(float facingCosine)
{
    float facing = clamp(facingCosine * 0.5 + 0.5, 0.0, 1.0);
    return 0.5 + 1.5 * facing * facing;
}

// A picture lit from six ways (E115), read once a pixel in main: its left
// half's light from the right, above and behind, its right half's from the
// left, below and the front.
vec3 g_lightFrom = vec3(0.5);
vec3 g_lightFromOther = vec3(0.5);

// What of a light coming from `way`, as the picture has it, reaches the eye:
// each of the three ways it comes from by the square of its share, twice
// over, so a puff lit the same from everywhere is about as light as one lit
// the same all over.
float SixWaysLight(vec3 way)
{
    vec3 share = way * way;
    return 2.0 * (share.x * (way.x > 0.0 ? g_lightFrom.r : g_lightFromOther.r) +
                  share.y * (way.y > 0.0 ? g_lightFrom.g : g_lightFromOther.g) +
                  share.z * (way.z > 0.0 ? g_lightFromOther.b : g_lightFrom.b));
}

// A lamp's way as the picture has it, as the vertex shader gives the sun's.
vec3 PictureWay(vec3 way)
{
    return vec3(dot(way, vPictureRight), dot(way, vPictureUp), dot(way, vPictureOut));
}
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
uniform int u_puffLampCount;
uniform ivec3 u_clusterGrid;
uniform vec2 u_clusterTile;
uniform vec2 u_clusterDepths;
uniform vec3 u_cameraForward;
const int kMostClusterLamps = 128;
vec3 PuffLamps(vec3 position, vec3 normal, float across)
{
    if (u_puffLampCount == 0)
    {
        return vec3(0.0);
    }
    float ahead = max(dot(position - u_cameraPosition, u_cameraForward), u_clusterDepths.x);
    int slice = int(floor(log(ahead / u_clusterDepths.x) / log(u_clusterDepths.y / u_clusterDepths.x) *
                          float(u_clusterGrid.z)));
    if (slice >= u_clusterGrid.z)
    {
        return vec3(0.0);
    }
    ivec2 tile = clamp(ivec2(gl_FragCoord.xy / u_clusterTile), ivec2(0), u_clusterGrid.xy - 1);
    int cluster = tile.x + u_clusterGrid.x * (tile.y + u_clusterGrid.y * max(slice, 0));
    int listed = int(min(clusterCounts[cluster], uint(kMostClusterLamps)));
    vec3 light = vec3(0.0);
    for (int entry = 0; entry < listed; ++entry)
    {
        Lamp lamp = sceneLamps[clusterLamps[cluster * kMostClusterLamps + entry]];
        vec3 toLamp = lamp.placeRange.xyz - position;
        float squared = max(dot(toLamp, toLamp), 0.01);
        float through = sqrt(squared) / max(lamp.placeRange.w, 0.01);
        float reach = clamp(1.0 - through * through * through * through, 0.0, 1.0);
        float cone = 1.0;
        if (lamp.directionCone.w > -1.5)
        {
            cone = smoothstep(lamp.directionCone.w, max(lamp.extra.x, lamp.directionCone.w + 1e-4),
                              dot(-normalize(toLamp), lamp.directionCone.xyz));
        }
        float side = 1.0;
        if (across > 0.5)
        {
            side = AcrossLight(dot(normal, toLamp) / sqrt(squared));
        }
        if (vLitSixWays > 1.5)
        {
            side = SixWaysLight(PictureWay(toLamp / sqrt(squared)));
        }
        light += lamp.color.rgb * (reach * reach * cone * side / squared);
    }
    return light;
}
#else
vec3 PuffLamps(vec3 position, vec3 normal, float across)
{
    return vec3(0.0);
}
#endif
)GLSL";

    const char* kPuffFragmentShaderMain = R"GLSL(
float DepthInMetres(float depth)
{
    return u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

// The draw's picture that is this puff's own (E115). The slot is the puff's,
// so the whole quad takes one branch and its mip's derivatives hold.
vec4 PuffTexel(vec2 place)
{
    if (vSlot < 0.5)
    {
        return texture(u_puffImages[0], place);
    }
    if (vSlot < 1.5)
    {
        return texture(u_puffImages[1], place);
    }
    if (vSlot < 2.5)
    {
        return texture(u_puffImages[2], place);
    }
    return texture(u_puffImages[3], place);
}

// One cell of the flipbook at `across` over it, 0 to 1 left to right and
// bottom to top: cells counted left to right from the picture's top row,
// which a decoded picture holds at the top of its texture. `otherHalf` reads
// the right half of a picture lit from six ways (E115), 0 its left.
vec4 PuffCell(float cell, vec2 across, float otherHalf)
{
    float columns = max(vImage.z, 1.0);
    float rows = max(vImage.w, 1.0);
    float column = mod(cell, columns);
    float row = floor(cell / columns);
    vec2 place = vec2((column + across.x) / columns, (rows - 1.0 - row + across.y) / rows);
    if (vLitSixWays > 0.5)
    {
        place.x = 0.5 * (place.x + otherHalf);
    }
    return PuffTexel(place);
}

// The puff's picture (M5) where it is drawn: its cell, blended into the
// next by the frame's fraction.
vec4 PuffImage(vec2 across, float otherHalf)
{
    float cells = max(vImage.z * vImage.w, 1.0);
    float frame = mod(max(vImage.y, 0.0), cells);
    float first = floor(frame);
    vec4 shown = PuffCell(first, across, otherHalf);
    float blend = frame - first;
    if (blend > 0.001)
    {
        shown = mix(shown, PuffCell(mod(first + 1.0, cells), across, otherHalf), blend);
    }
    return shown;
}

void main()
{
    // Round and soft: whole at the centre, gone at the edge; a streak (E45)
    // as soft across it all along its line, and round at its ends. A crisp
    // one (E55) whole to its edge, cut there over about a pixel.
    vec2 fromLine = vec2(vCorner.x, max(abs(vCorner.y) - vHalfLength, 0.0));
    float reach = dot(fromLine, fromLine);
    // What a pixel spans of it, taken before any pixel of the quad is
    // discarded, where the derivatives still hold.
    float fromMiddle = sqrt(reach);
    float pixel = max(fwidth(fromMiddle), 0.0001);
    // A picture (M5) over the whole square, a streak's along its length:
    // its alpha the shape. Read before any pixel is discarded, where its
    // mip's derivatives hold; the picture is the puff's alone, so the whole
    // quad takes the same branch.
    bool hasImage = vImage.x > 0.5;
    vec4 texel = vec4(1.0);
    if (hasImage)
    {
        vec2 across = vec2(vCorner.x, vCorner.y / (vHalfLength + 1.0)) * 0.5 + 0.5;
        texel = PuffImage(across, 0.0);
        if (vLitSixWays > 0.5)
        {
            g_lightFrom = texel.rgb;
            g_lightFromOther = PuffImage(across, 1.0).rgb;
        }
    }
    else if (reach >= 1.0)
    {
        discard;
    }
    float shape = (1.0 - reach) * (1.0 - reach);
    if (hasImage)
    {
        shape = texel.a;
    }
    else if (vStyle.z > 0.5)
    {
        shape = 1.0 - smoothstep(1.0 - pixel, 1.0, fromMiddle);
    }
    // Faded where what is drawn behind it comes within its softness, and
    // where the camera comes within half its reach; a streak drawn wider than
    // it is as much fainter.
    float behind = DepthInMetres(texelFetch(u_sceneDepth, ivec2(gl_FragCoord.xy), 0).r) -
                   DepthInMetres(gl_FragCoord.z);
    float soft = clamp(behind / max(vStyle.x, 0.001), 0.0, 1.0);
    // Seen through (E60): whole through what stands no farther in front of
    // it than its system says, fading out over the last tenth of that.
    if (vSeenThrough > 0.0 && behind < 0.0)
    {
        soft = 1.0 - smoothstep(0.9 * vSeenThrough, vSeenThrough, -behind);
    }
    float fromCamera = length(vWorldPosition - u_cameraPosition);
    float near = clamp(fromCamera / max(vRadius, 0.01) - 0.5, 0.0, 1.0);
    // Or sooner, where its system says how near (E121).
    if (vNearMetres > 0.0)
    {
        near *= smoothstep(0.33 * vNearMetres, vNearMetres, fromCamera);
    }
    float alpha = vColor.a * vThinning * shape * soft * near;
    if (alpha <= 0.002)
    {
        discard;
    }
    // Lit as fine dust is: 0.6 of the sun's light on a face turned to it,
    // where its shadow does not fall, brighter seen toward the sun by the
    // batch's glow, and the fill's. A solid one (E56) is a bit of the
    // ground: the sun's light whole, as on a face turned to it, and the
    // fill's, from above. Dust in the air is lit by the sky from above and by
    // the ground from below, half and half where it is lit the same all over
    // (E115), both in the scene's shade as a surface's fill is (the object
    // program's E27): under the sky's fill alone it was grey over orange sand.
    vec3 toPuff = normalize(vWorldPosition - u_cameraPosition);
    float forward = max(dot(toPuff, u_sunDirection), 0.0);
    forward = forward * forward * forward * forward;
    // Lit across its face (M5): a ball's normal where this pixel is on it,
    // its face toward the camera, and the sun's and each lamp's light by it.
    vec3 normal = -toPuff;
    float sunAcross = 1.0;
    if (vLitAcross > 0.5)
    {
        float onFace = min(dot(vCorner, vCorner), 1.0);
        normal = normalize(vPictureRight * vCorner.x + vPictureUp * vCorner.y - toPuff * sqrt(1.0 - onFace));
        sunAcross = AcrossLight(dot(normal, u_sunDirection));
    }
    // How much of the sky's light and the ground's reaches the eye.
    float fromAbove = mix(0.5, 1.0, vSolid);
    float fromBelow = mix(0.5, 0.0, vSolid);
    if (vLitAcross > 0.5)
    {
        fromAbove = 0.5 + 0.5 * normal.y;
        fromBelow = 1.0 - fromAbove;
    }
    if (vLitSixWays > 0.5)
    {
        // The sky and the ground are wide: half of each by the way it comes
        // from, half from every side of it.
        float mean = (dot(g_lightFrom, vec3(1.0)) + dot(g_lightFromOther, vec3(1.0))) / 3.0;
        sunAcross = mean;
        fromAbove = 0.5 * mean;
        fromBelow = 0.5 * mean;
        if (vLitSixWays > 1.5)
        {
            sunAcross = SixWaysLight(vSunWay);
            fromAbove = 0.25 * (mean + SixWaysLight(vUpWay));
            fromBelow = 0.25 * (mean + SixWaysLight(-vUpWay));
        }
    }
    vec3 ground = u_groundLight + vGroundSun * u_groundSunLight;
    // Dust deep in a cloud gets less of the sun's light through it (E121), and
    // half as much less of the sky's, which comes from every side.
    vec3 filled = (u_fillLight * fromAbove + ground * fromBelow) * u_fillShade * (0.5 + 0.5 * vDustSun);
    vec3 light = u_sunLight * (mix(0.6, 1.0, vSolid) * vVisibility * vDustSun * sunAcross *
                               (1.0 + vStyle.y * forward)) +
                 filled;
    vec3 luminanceOf = vec3(0.2126, 0.7152, 0.0722);
    // A bit of a ground layer has the layer's own shade, as the object program
    // lays it on the ground: under the sky's fill alone an orange grain was an
    // olive one on warm sand. As bright as the fill leaves this side of it.
    float layerShaded = 0.0;
    if (vOffLayer + vLayerDust > 0.5 && u_layerShade.x > 0.0)
    {
        layerShaded = 1.0 - smoothstep(u_layerShade.y - 0.5 * u_layerShade.z, u_layerShade.y + 0.5 * u_layerShade.z,
                                        vVisibility * vDustSun);
        float levelLight = dot(u_sunLight * max(u_sunDirection.y, 0.0) + u_fillLight, luminanceOf);
        float turned = min(dot(filled, luminanceOf) / max(dot(u_fillLight, luminanceOf), 1.0e-5), 1.0);
        layerShaded *= u_layerShade.x;
        light = mix(light, u_layerShadeTint * (levelLight * turned), layerShaded * vOffLayer);
    }
    // A sprite's own light (E55): its colour as level ground in the sun is
    // lit, unshadowed, its brightness times, by its glow's share.
    if (vStyle.w > 0.0)
    {
        vec3 levelLight = u_sunLight * max(u_sunDirection.y, 0.0) + u_fillLight;
        light = mix(light, vBrightness * levelLight, vStyle.w);
    }
    vec3 albedo = DecodeSrgb(vColor.rgb);
    if (hasImage && vLitSixWays < 0.5)
    {
        albedo *= DecodeSrgb(texel.rgb);
    }
    vec3 lit = albedo * light;
    // The layer's dust has the hue of its shade, as bright as it is lit: it is
    // paler than the layer, and by the shade over the layer's own colour, as a
    // grain has it, was a grey pink.
    lit = mix(lit, u_layerShadeHue * dot(lit, luminanceOf), layerShaded * vLayerDust);
    // And the layer's night, before the lamps, as the ground's.
    if (vOffLayer + vLayerDust > 0.5 && u_layerNight.w > 0.0)
    {
        lit = mix(lit, u_layerNight.rgb * dot(lit, luminanceOf), u_layerNight.w);
    }
    // The lamps' (M5), as the sun's: 0.6 on fine dust, whole on a solid one.
    lit += albedo * PuffLamps(vWorldPosition, normal, vLitAcross) * mix(0.6, 1.0, vSolid);
    if (u_hasDistanceTint == 1)
    {
        float past = max(fromCamera - u_distanceTintStart, 0.0);
        float tinted = u_distanceTintAmount * (1.0 - exp(-past / u_distanceTintDistance));
        lit = lit * mix(vec3(1.0), u_distanceTint, tinted);
    }
    vec3 seen = AerialPerspective(lit, vWorldPosition, u_cameraPosition);
    if (u_hasHaze == 1)
    {
        float past = max(fromCamera - u_hazeStart, 0.0);
        seen = mix(seen, u_hazeRadiance, u_hazeAmount * (1.0 - exp(-past / u_hazeDistance)));
    }
    // Light, kept as light (graphics-quality.md M1): the curve is the
    // frame's last pass's.
    vec3 color = min(max(seen * u_exposure, vec3(0.0)), vec3(60000.0));
    FragColor = vec4(color, alpha);
    FragDisplay = vec4(0.0, 0.0, 0.0, alpha);
}
)GLSL";
}

bool SceneRenderer::EnsurePuffProgram()
{
    if (puffProgram != 0)
    {
        return true;
    }
    if (hasPuffProgramFailed)
    {
        return false;
    }
    const std::string version = "#version 330 core\n";
    std::string vertexShader =
        version + WorldBendGlsl::Source() + SunShadowMap::ReceiverGlsl() + TerrainShadow::ReceiverGlsl() + DustShadow::ReceiverGlsl() +
        CloudGlsl() + kPuffVertexShader;
    std::string fragmentShader = version + ClusteredLampsHeader() + kPuffFragmentShaderHead + ToneCurveGlsl::Srgb() +
                                 ToneCurveGlsl::ToneMap() + AerialPerspectiveGlsl::Source() + kPuffLampGlsl +
                                 kPuffFragmentShaderMain;
    puffProgram = GLProgram::LinkProgramOrNone(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/puffs");
    if (puffProgram == 0)
    {
        hasPuffProgramFailed = true;
        LogService::Log("[SceneRenderer] The puffs' program did not link; puffs are not drawn.");
        return false;
    }
    puffLocations.viewProjection = glGetUniformLocation(puffProgram, "u_viewProjection");
    puffLocations.cameraRight = glGetUniformLocation(puffProgram, "u_cameraRight");
    puffLocations.cameraUp = glGetUniformLocation(puffProgram, "u_cameraUp");
    puffLocations.cameraPosition = glGetUniformLocation(puffProgram, "u_cameraPosition");
    puffLocations.depthTerms = glGetUniformLocation(puffProgram, "u_depthTerms");
    puffLocations.sceneDepth = glGetUniformLocation(puffProgram, "u_sceneDepth");
    puffLocations.sunDirection = glGetUniformLocation(puffProgram, "u_sunDirection");
    puffLocations.sunLight = glGetUniformLocation(puffProgram, "u_sunLight");
    puffLocations.fillLight = glGetUniformLocation(puffProgram, "u_fillLight");
    puffLocations.groundLight = glGetUniformLocation(puffProgram, "u_groundLight");
    puffLocations.groundSunLight = glGetUniformLocation(puffProgram, "u_groundSunLight");
    puffLocations.fillShade = glGetUniformLocation(puffProgram, "u_fillShade");
    puffLocations.layerShadeTint = glGetUniformLocation(puffProgram, "u_layerShadeTint");
    puffLocations.layerShadeHue = glGetUniformLocation(puffProgram, "u_layerShadeHue");
    puffLocations.layerShade = glGetUniformLocation(puffProgram, "u_layerShade");
    puffLocations.layerNight = glGetUniformLocation(puffProgram, "u_layerNight");
    puffLocations.exposure = glGetUniformLocation(puffProgram, "u_exposure");
    puffLocations.toneMapping = glGetUniformLocation(puffProgram, "u_toneMapping");
    puffLocations.keepColor = glGetUniformLocation(puffProgram, "u_keepColor");
    puffLocations.hasAerialPerspective = glGetUniformLocation(puffProgram, "u_hasAerialPerspective");
    puffLocations.aerialSunDirection = glGetUniformLocation(puffProgram, "u_aerialSunDirection");
    puffLocations.aerialDistanceScale = glGetUniformLocation(puffProgram, "u_aerialDistanceScale");
    puffLocations.aerialRadianceScale = glGetUniformLocation(puffProgram, "u_aerialRadianceScale");
    puffLocations.pixelMetres = glGetUniformLocation(puffProgram, "u_pixelMetres");
    puffLook = CameraLooks::Find(puffProgram);
    puffHazeAndClouds = FindHazeAndClouds(puffProgram);
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    glUseProgram(puffProgram);
    glUniform1i(puffLocations.sceneDepth, kPuffDepthUnit);
    glUniform1i(puffHazeAndClouds.cloudPattern, kPuffCloudUnit);
    const GLint imageUnits[kMostPuffImages] = {kPuffImageUnit, kPuffImageUnit + 1, kPuffImageUnit + 2,
                                               kPuffImageUnit + 3};
    glUniform1iv(glGetUniformLocation(puffProgram, "u_puffImages"), kMostPuffImages, imageUnits);
    glUniform1i(glGetUniformLocation(puffProgram, "u_aerialScattering"), AerialPerspectiveGlsl::ScatteringUnit);
    glUniform1i(glGetUniformLocation(puffProgram, "u_aerialExtinction"), AerialPerspectiveGlsl::ExtinctionUnit);
    glUseProgram(static_cast<GLuint>(current));

    // Its attributes a puff, read once a copy; the quad's corners are the
    // vertex shader's own.
    glGenVertexArrays(1, &puffVertexArray);
    glGenBuffers(1, &puffBuffer);
    glBindVertexArray(puffVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, puffBuffer);
    for (int attribute = 0; attribute < kPuffAttributes; ++attribute)
    {
        glEnableVertexAttribArray(attribute);
        glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kPuffFloats * sizeof(float),
                              reinterpret_cast<const void*>(attribute * 4 * sizeof(float)));
        glVertexAttribDivisor(attribute, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

bool SceneRenderer::EnsurePuffDepth(int targetWidth, int targetHeight)
{
    // The target's depth must be a renderbuffer whose format the copy can
    // take: a blit carries depth only between the same formats.
    GLint objectType = GL_NONE;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &objectType);
    if (objectType != GL_RENDERBUFFER)
    {
        return false;
    }
    GLint objectName = 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &objectName);
    GLint boundRenderbuffer = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &boundRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(objectName));
    GLint format = 0;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &format);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(boundRenderbuffer));
    if (format != GL_DEPTH_COMPONENT32F && format != GL_DEPTH_COMPONENT24 && format != GL_DEPTH24_STENCIL8)
    {
        return false;
    }
    if (puffDepthTexture != 0 && puffDepthWidth == targetWidth && puffDepthHeight == targetHeight &&
        puffDepthFormat == format)
    {
        return true;
    }
    if (puffDepthFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &puffDepthFramebuffer);
        puffDepthFramebuffer = 0;
    }
    if (puffDepthTexture != 0)
    {
        glDeleteTextures(1, &puffDepthTexture);
        puffDepthTexture = 0;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGenTextures(1, &puffDepthTexture);
    glActiveTexture(GL_TEXTURE0 + kPuffDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    GLenum pixelFormat = (format == GL_DEPTH24_STENCIL8) ? GL_DEPTH_STENCIL : GL_DEPTH_COMPONENT;
    GLenum pixelType = (format == GL_DEPTH24_STENCIL8) ? GL_UNSIGNED_INT_24_8
                       : (format == GL_DEPTH_COMPONENT32F) ? GL_FLOAT : GL_UNSIGNED_INT;
    glTexImage2D(GL_TEXTURE_2D, 0, format, targetWidth, targetHeight, 0, pixelFormat, pixelType, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    // Bound as both while it is made, so its own read and draw buffers are
    // set and the frame's target is never touched.
    glGenFramebuffers(1, &puffDepthFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, puffDepthFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, (format == GL_DEPTH24_STENCIL8) ? GL_DEPTH_STENCIL_ATTACHMENT
                                                                           : GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_2D, puffDepthTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    if (!isComplete)
    {
        glDeleteFramebuffers(1, &puffDepthFramebuffer);
        glDeleteTextures(1, &puffDepthTexture);
        puffDepthFramebuffer = 0;
        puffDepthTexture = 0;
        return false;
    }
    puffDepthWidth = targetWidth;
    puffDepthHeight = targetHeight;
    puffDepthFormat = format;
    return true;
}

bool SceneRenderer::CopyPuffDepth(int targetWidth, int targetHeight)
{
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (!EnsurePuffDepth(targetWidth, targetHeight))
    {
        return false;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    return true;
}

// The puffs that take of the sun's light for what is behind them (E121), where
// their systems' objects place them.
void SceneRenderer::GatherDustCasters()
{
    dustCasters.clear();
    entt::registry& registry = scene.GetRegistry();
    auto systems = registry.view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.mode != ParticleMode::Puff || system.particles == nullptr || !(system.dustShade > 0.0f) ||
            system.space != ParticleSpace::World)
        {
            continue;
        }
        const bool isLongBall = system.motion.has_value() && system.motion->longer > 0.0f;
        for (const PuffParticle& puff : system.particles->puffs)
        {
            DustShadow::Caster caster;
            caster.place = puff.position;
            caster.radius = puff.radius;
            caster.stretch = isLongBall ? puff.stretch : glm::vec3(0.0f);
            const float taken = std::clamp(system.dustShade * std::min(puff.opacity, 1.0f), 0.0f, 0.98f);
            caster.depth = -std::log(1.0f - taken);
            if (caster.depth > 0.001f)
            {
                dustCasters.push_back(caster);
            }
        }
    }
}

void SceneRenderer::DrawPuffs(int targetWidth, int targetHeight, const PuffLight& light)
{
    // Every puff a batch has that could be seen, its distance along the view
    // with it, farthest first.
    sortedPuffs.clear();
    glm::vec3 forward(-light.view[0][2], -light.view[1][2], -light.view[2][2]);
    // A puff where it is in the world, its stretch there (a streak's, E45),
    // kept when it reaches in front of the camera and within its draw
    // distance.
    int streaks = 0;
    const bool isUntextured = RasterDebug().IsUntextured();
    auto gather = [this, &light, &forward, &streaks, isUntextured](const glm::vec3& position, float radius, const glm::vec3& color,
                                                     float opacity, const glm::vec3& stretch, float frame,
                                                     float turn, float drawDistance,
                                                     const ParticleSystemComponent& system,
                                                     GLuint image)
    {
        float halfLength = glm::length(stretch);
        if (!(radius > 0.0f) || !(opacity > 0.0f) || !std::isfinite(halfLength))
        {
            return;
        }
        float reach = radius + halfLength;
        glm::vec3 toPuff = position - light.cameraEye;
        float depth = glm::dot(toPuff, forward);
        if (depth + reach <= 0.0f || (drawDistance > 0.0f && glm::length(toPuff) > drawDistance + reach))
        {
            return;
        }
        SortedPuff sorted;
        sorted.position = position;
        sorted.radius = radius;
        sorted.color = isUntextured ? glm::vec3(RasterDebugSettings::PlainGrey) : color;
        sorted.opacity = opacity;
        sorted.stretch = stretch;
        sorted.softMetres = system.softMetres;
        sorted.sunGlow = system.sunGlow;
        sorted.crisp = system.crisp;
        sorted.glow = system.glow;
        sorted.brightness = system.brightness;
        sorted.flat = system.flat;
        sorted.solid = system.solid;
        sorted.seenThroughMetres = system.seenThroughMetres;
        sorted.image = image;
        sorted.imageColumns = system.imageColumns;
        sorted.imageRows = system.imageRows;
        sorted.frame = frame;
        sorted.litAcross = system.litAcross && !system.litSixWays;
        sorted.turn = turn;
        sorted.litSixWays = system.litSixWays && image != 0;
        sorted.ofGround = system.ofGround;
        sorted.longBall = system.motion.has_value() && system.motion->longer > 0.0f;
        sorted.nearMetres = system.nearMetres;
        sorted.dustShade = system.dustShade;
        sorted.depth = depth;
        sortedPuffs.push_back(sorted);
        if (halfLength > 0.0f && !sorted.longBall)
        {
            ++streaks;
        }
    };
    // Every puff ParticleSystem's (scene-objects.md M4): in the world, or in
    // the object's space, placed by its Transform and grown by its largest
    // scale.
    entt::registry& registry = scene.GetRegistry();
    AssetService* assets = Contexts::Get<AssetService>();
    auto systems = registry.view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.mode != ParticleMode::Puff || system.particles == nullptr)
        {
            continue;
        }
        // A picture not in yet draws nothing, not dots in its place (M5).
        GLuint image = 0;
        if (!system.image.empty())
        {
            image = (assets != nullptr) ? assets->TextureForName(system.image) : 0;
            if (image == 0)
            {
                continue;
            }
        }
        float drawDistance = system.meshRenderer.drawDistance;
        if (system.space == ParticleSpace::World)
        {
            for (const PuffParticle& puff : system.particles->puffs)
            {
                gather(puff.position, puff.radius, puff.color, puff.opacity, puff.stretch, puff.frame, puff.turn,
                       drawDistance, system, image);
            }
            continue;
        }
        const TransformComponent& transform = systems.get<TransformComponent>(entity);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(transform.x, transform.y, transform.z)) *
                          glm::mat4_cast(RotationMath::ToQuat(transform.rotation)) *
                          glm::scale(glm::mat4(1.0f), glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ));
        float largestScale = std::max(std::abs(transform.scaleX),
                                      std::max(std::abs(transform.scaleY), std::abs(transform.scaleZ)));
        for (const PuffParticle& puff : system.particles->puffs)
        {
            gather(glm::vec3(model * glm::vec4(puff.position, 1.0f)), puff.radius * largestScale, puff.color,
                   puff.opacity, glm::vec3(model * glm::vec4(puff.stretch, 0.0f)), puff.frame, puff.turn,
                   drawDistance, system, image);
        }
    }
    LastRasterObjects().puffs = static_cast<int>(sortedPuffs.size());
    LastRasterObjects().streaks = streaks;
    if (sortedPuffs.empty() || !EnsurePuffProgram())
    {
        return;
    }
    std::sort(sortedPuffs.begin(), sortedPuffs.end(),
              [](const SortedPuff& first, const SortedPuff& second) { return first.depth > second.depth; });

    // The depth the frame was drawn with, one sample a pixel, which each
    // puff fades against.
    if (!CopyPuffDepth(targetWidth, targetHeight))
    {
        return;
    }

    // In runs of at most kMostPuffImages pictures (E115), back to front as
    // sorted: each run a draw, its pictures bound to the units one after
    // another, each puff saying which is its own. A frame of dots and four
    // pictures among each other is one run and one draw.
    struct PuffRun
    {
        size_t start = 0;
        GLuint images[kMostPuffImages] = {};
        int imageCount = 0;
    };
    std::vector<PuffRun> runs(1);
    puffUpload.resize(sortedPuffs.size() * kPuffFloats);
    float* written = puffUpload.data();
    for (size_t index = 0; index < sortedPuffs.size(); ++index)
    {
        const SortedPuff& sorted = sortedPuffs[index];
        int slot = 0;
        if (sorted.image != 0)
        {
            PuffRun& run = runs.back();
            while (slot < run.imageCount && run.images[slot] != sorted.image)
            {
                ++slot;
            }
            if (slot == kMostPuffImages)
            {
                runs.emplace_back();
                runs.back().start = index;
                slot = 0;
            }
            PuffRun& own = runs.back();
            if (slot == own.imageCount)
            {
                own.images[slot] = sorted.image;
                own.imageCount++;
            }
        }
        const float values[kPuffFloats] = {sorted.position.x, sorted.position.y, sorted.position.z, sorted.radius,
                                           sorted.color.r,    sorted.color.g,    sorted.color.b,
                                           std::min(sorted.opacity, 1.0f), sorted.softMetres, sorted.sunGlow,
                                           (sorted.crisp ? 1.0f : 0.0f) + (sorted.flat ? 2.0f : 0.0f) +
                                               (sorted.solid ? 4.0f : 0.0f) + (sorted.image != 0 ? 8.0f : 0.0f) +
                                               (sorted.litAcross ? 16.0f : 0.0f) + (sorted.litSixWays ? 32.0f : 0.0f) +
                                               (sorted.longBall ? 64.0f : 0.0f) + (sorted.ofGround ? 128.0f : 0.0f),
                                           sorted.glow,
                                           sorted.stretch.x,  sorted.stretch.y,  sorted.stretch.z, sorted.brightness,
                                           sorted.seenThroughMetres, sorted.frame,
                                           static_cast<float>(sorted.imageColumns),
                                           static_cast<float>(sorted.imageRows),
                                           sorted.turn, static_cast<float>(slot), sorted.nearMetres,
                                           sorted.dustShade};
        std::copy(values, values + kPuffFloats, written);
        written += kPuffFloats;
    }
    glBindBuffer(GL_ARRAY_BUFFER, puffBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(puffUpload.size() * sizeof(float)), puffUpload.data(),
                 GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);

    glUseProgram(puffProgram);
    terrainShadow.Use(puffProgram, kPuffTerrainShadowUnit, hasTerrainShadow);
    dustShadow.Use(puffProgram, kPuffDustShadowUnit, hasDustShadow);
    glUniformMatrix4fv(puffLocations.viewProjection, 1, GL_FALSE, glm::value_ptr(light.viewProjection));
    UseBend(puffProgram, true);
    glm::vec3 right(light.view[0][0], light.view[1][0], light.view[2][0]);
    glm::vec3 up(light.view[0][1], light.view[1][1], light.view[2][1]);
    glUniform3fv(puffLocations.cameraRight, 1, glm::value_ptr(right));
    glUniform3fv(puffLocations.cameraUp, 1, glm::value_ptr(up));
    glUniform3fv(puffLocations.cameraPosition, 1, glm::value_ptr(light.cameraEye));
    glUniform2f(puffLocations.depthTerms, light.projection[2][2], light.projection[3][2]);
    DepthRange::SetUniforms(puffProgram);
    // A pixel's metres a metre away (E45): the view's height there over the
    // target's pixels, the projection's [1][1] being 1 / tan(half its angle).
    float pixelMetres = 0.0f;
    if (targetHeight > 0 && light.projection[1][1] > 0.0f)
    {
        pixelMetres = 2.0f / (light.projection[1][1] * static_cast<float>(targetHeight));
    }
    glUniform1f(puffLocations.pixelMetres, pixelMetres);
    glUniform3fv(puffLocations.sunDirection, 1, glm::value_ptr(light.sunDirection));
    glUniform3fv(puffLocations.sunLight, 1, glm::value_ptr(light.sunLight));
    glUniform3fv(puffLocations.fillLight, 1, glm::value_ptr(light.fillLight));
    glUniform3fv(puffLocations.groundLight, 1, glm::value_ptr(light.groundLight));
    glUniform3fv(puffLocations.groundSunLight, 1, glm::value_ptr(light.groundSunLight));
    glUniform3fv(puffLocations.fillShade, 1, glm::value_ptr(light.fillShade));
    glUniform3fv(puffLocations.layerShadeTint, 1, glm::value_ptr(light.layerShadeTint));
    glUniform3fv(puffLocations.layerShadeHue, 1, glm::value_ptr(light.layerShadeHue));
    glUniform3fv(puffLocations.layerShade, 1, glm::value_ptr(light.layerShade));
    glUniform4fv(puffLocations.layerNight, 1, glm::value_ptr(light.layerNight));
    // The lamps' clusters (M5), as the object program reads them.
    const bool hasPuffLamps = areLampsClustered && clusterProgram != 0 && !frameLamps.empty();
    glUniform1i(glGetUniformLocation(puffProgram, "u_puffLampCount"), hasPuffLamps ? 1 : 0);
    if (hasPuffLamps)
    {
        glUniform3i(glGetUniformLocation(puffProgram, "u_clusterGrid"), ClusterColumns, ClusterRows, ClusterSlices);
        glUniform2f(glGetUniformLocation(puffProgram, "u_clusterTile"),
                    static_cast<float>(targetWidth) / static_cast<float>(ClusterColumns),
                    static_cast<float>(targetHeight) / static_cast<float>(ClusterRows));
        glUniform2f(glGetUniformLocation(puffProgram, "u_clusterDepths"), clusterDepths.x, clusterDepths.y);
        glUniform3fv(glGetUniformLocation(puffProgram, "u_cameraForward"), 1, glm::value_ptr(clusterForward));
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, lampBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, clusterCountBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, clusterLampBuffer);
    }
    glUniform1f(puffLocations.exposure, light.exposure);
    glUniform1i(puffLocations.toneMapping, light.toneMapping);
    glUniform1f(puffLocations.keepColor, light.keepColor);
    CameraLooks::Upload(puffLook, light.look);
    glUniform1i(puffLocations.hasAerialPerspective, light.hasAerialPerspective ? 1 : 0);
    if (light.hasAerialPerspective)
    {
        glUniform3fv(puffLocations.aerialSunDirection, 1, glm::value_ptr(light.aerialSunDirection));
        glUniform1f(puffLocations.aerialDistanceScale, light.aerialDistanceScale);
        glUniform1f(puffLocations.aerialRadianceScale, 1.0f);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ScatteringUnit);
        glBindTexture(GL_TEXTURE_3D, aerialScatteringTexture);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ExtinctionUnit);
        glBindTexture(GL_TEXTURE_3D, aerialExtinctionTexture);
    }
    // The haze, and the clouds' shadows (Sands E35).
    UseHazeAndClouds(puffHazeAndClouds, kPuffCloudUnit, CloudVolumeImage::ShadowMap);
    shadowMap.BindReceiver(puffProgram, kPuffShadowUnit);
    glActiveTexture(GL_TEXTURE0 + kPuffDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glActiveTexture(GL_TEXTURE0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // Into the light, and off the display layer behind it (LightTarget).
    lightTarget.UseLightAndLayer();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(puffVertexArray);
    // Each run's copies read from its first, its pictures bound.
    glBindBuffer(GL_ARRAY_BUFFER, puffBuffer);
    for (size_t runIndex = 0; runIndex < runs.size(); ++runIndex)
    {
        const PuffRun& run = runs[runIndex];
        const size_t runStart = run.start;
        const size_t runEnd = (runIndex + 1 < runs.size()) ? runs[runIndex + 1].start : sortedPuffs.size();
        for (int attribute = 0; attribute < kPuffAttributes; ++attribute)
        {
            glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kPuffFloats * sizeof(float),
                                  reinterpret_cast<const void*>((runStart * kPuffFloats + attribute * 4) *
                                                                sizeof(float)));
        }
        for (int slot = 0; slot < kMostPuffImages; ++slot)
        {
            glActiveTexture(GL_TEXTURE0 + kPuffImageUnit + slot);
            glBindTexture(GL_TEXTURE_2D, run.images[slot]);
        }
        glActiveTexture(GL_TEXTURE0);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(runEnd - runStart));
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    lightTarget.UseLightAlone();

    for (int unit : {kPuffDepthUnit, kPuffCloudUnit, kPuffDustShadowUnit, kPuffImageUnit, kPuffImageUnit + 1, kPuffImageUnit + 2,
                     kPuffImageUnit + 3})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    if (!wasBlending)
    {
        glDisable(GL_BLEND);
    }
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::ReleasePuffs()
{
    if (puffProgram != 0)
    {
        GLProgram::ReleaseProgram(puffProgram);
        puffProgram = 0;
    }
    if (puffVertexArray != 0)
    {
        glDeleteVertexArrays(1, &puffVertexArray);
        puffVertexArray = 0;
    }
    if (puffBuffer != 0)
    {
        glDeleteBuffers(1, &puffBuffer);
        puffBuffer = 0;
    }
    if (puffDepthFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &puffDepthFramebuffer);
        puffDepthFramebuffer = 0;
    }
    if (puffDepthTexture != 0)
    {
        glDeleteTextures(1, &puffDepthTexture);
        puffDepthTexture = 0;
    }
    puffDepthWidth = 0;
    puffDepthHeight = 0;
}
