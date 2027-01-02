#include "Contexts/Game/SunShadowMap.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLKeep.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    // The receiving end, shared by every program that is shadowed by the sun.
    // Spliced in after the receiver's own #version line.
    const char* kReceiverGlsl = R"GLSL(
// The depth the sun sees, drawn this frame by SunShadowMap's caster pass, a
// layer a cascade, nearest first (sands-engine.md E5b), and for each the
// matrix that took the world into it.
const int kMaximumShadowCascades = 4;
uniform sampler2DArrayShadow u_shadowMap;
uniform int u_shadowCascadeCount;
uniform mat4 u_lightViewProjection[kMaximumShadowCascades];
// How far a receiver is pushed out along its own normal before it is looked up,
// in world units: a texel and a half of the map. It is what keeps a lit face
// from shadowing itself (acne) without lifting the shadow off the floor, which
// a large depth bias would.
uniform float u_shadowNormalOffset[kMaximumShadowCascades];
// Takes a world normal into the map's own space (the inverse-transpose of the
// light's matrix), where it says how the receiver's plane runs in depth.
uniform mat3 u_lightNormalMatrix[kMaximumShadowCascades];
// A sun with a disk (photoreal.md M2c, SunShadowMap::SetSunCone): the tangent
// of its angular radius, 0 for the point sun every shadow had before; the
// same maps read as raw depth, for finding what stands in the way; and the
// metres a texel spans and the depth range spans.
uniform float u_sunConeTangent;
uniform sampler2DArray u_shadowDepth;
uniform vec2 u_shadowMetres[kMaximumShadowCascades];
// The view depths each cascade shadows (a slice of the camera's view's, or
// every depth), measured from the camera along its view.
uniform vec2 u_shadowSliceDepth[kMaximumShadowCascades];
uniform vec3 u_shadowViewEye;
uniform vec3 u_shadowViewForward;

// A point of a disk of unit radius, the i-th of `count` on Vogel's spiral (the
// golden angle apart, at the square root of their share of the area): they
// fill the disk evenly, so a sum over them weighs it as its area does, and a
// straight edge's shadow ramps as a disk's would.
vec2 DiskPoint(int index, int count)
{
    float radius = sqrt((float(index) + 0.5) / float(count));
    float angle = float(index) * 2.39996323;
    return radius * vec2(cos(angle), sin(angle));
}

// The turn, in radians, a point's taps are given round their disk. A fragment
// stage sets it from its pixel (ShadowTurnAt) before it asks: the same taps at
// every pixel lay as many faint copies of a caster's edge beside one another,
// like cut-outs laid over each other, where the disk makes one soft ramp. A
// vertex stage leaves it at none.
float g_shadowTurn = 0.0;
// Interleaved gradient noise: pixels beside one another turned far apart, so a
// few of them together have taken the whole disk.
float ShadowTurnAt(vec2 pixel)
{
    return 6.2831853 * fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// The widest a penumbra is drawn, in metres either side of its middle, the same
// in every cascade: capped in texels, one shadow was three widths, and stepped
// where one cascade gave way to the next. Nor wider than what stands so many
// metres off makes it: a sun as small as the real one has penumbrae a
// centimetre wide, which a search forty wide would find by luck, in a grain.
// Never more than an eighth of a map. SunShadowMap::SoftReachTexels is the same
// number.
const float kWidestPenumbraMetres = 0.4;
const float kFarthestBlockerMetres = 30.0;
float SoftReachTexels(int cascade, float mapTexels)
{
    float widest = min(kWidestPenumbraMetres, kFarthestBlockerMetres * u_sunConeTangent);
    return min(widest / u_shadowMetres[cascade].x, mapTexels / 8.0);
}

// The disk a point's taps are laid over: its two axes in the map, and how much
// nearer the sun than the point what lies at a tap must be to stand in its way,
// as a depth of the map. Two things nearer than it do not: the receiver's own
// plane (`plane`, its depth along the two axes), which runs toward the sun
// across the disk; and what is so near for how far aside it lies that the
// sun's disk clears it, the ground's own swells among them, given three times
// the disk's room (`clear`, at the rim). Without it the ground to the side
// shadowed the point, and a penumbra began half dark with a cut for its edge.
struct ShadowDisk
{
    vec2 across;
    vec2 along;
    vec2 plane;
    float clear;
};
ShadowDisk ShadowDiskOf(float radiusTexels, float mapTexels, vec2 depthPerMapUnit, float texelsPerDepth)
{
    vec2 turned = vec2(cos(g_shadowTurn), sin(g_shadowTurn)) * (radiusTexels / mapTexels);
    ShadowDisk disk;
    disk.across = turned;
    disk.along = vec2(-turned.y, turned.x);
    disk.plane = vec2(dot(depthPerMapUnit, disk.across), dot(depthPerMapUnit, disk.along));
    disk.clear = radiusTexels / (3.0 * texelsPerDepth);
    return disk;
}
// A tap's place in the map from the point's, and the depth it must be nearer
// than: `unit` a point of the disk of unit radius, `radius` how far out it is.
vec3 ShadowTap(ShadowDisk disk, vec3 mapCoordinate, vec2 unit, float radius)
{
    return vec3(mapCoordinate.xy + disk.across * unit.x + disk.along * unit.y,
                mapCoordinate.z - max(-dot(disk.plane, unit), disk.clear * radius));
}

// How much of the widest penumbra's disk about the last point looked up has
// something standing between it and the sun, 0 to 1: the search's own count. So
// it begins outside a shadow, where the point itself is still lit whole.
float g_shadowAbout = 0.0;

// A disk's shadow, percentage-closer soft shadows (Fernando, 2005): the depth
// of what stands between the point and the sun gives how far the shadow has
// spread (the distance from blocker to receiver times the tangent), and the
// comparisons are averaged over that, twenty-four taps over the disk each
// already a 2x2 comparison. The search looks as wide as the widest penumbra,
// or a shadow's edge would be cut off where the search ended, and closer
// together toward its middle, so that what is thin or close by is found too.
// A point where nothing it finds stands in the way is lit, and one where all
// of it does is in the shadow's middle if the first eight comparisons say so
// too, so only a point near a penumbra pays for the twenty-four.
//
// Every loop here is a count of its own with no way out of it, and reads its
// points by nothing but its count, so that the driver can lay it out with the
// points already worked out and no tap works a sine out.
float SunVisibilitySoft(int cascade, vec3 mapCoordinate, vec2 depthPerMapUnit)
{
    float mapTexels = float(textureSize(u_shadowMap, 0).x);
    float layer = float(cascade);
    vec2 metres = u_shadowMetres[cascade];
    float texelsPerDepth = metres.y * u_sunConeTangent / metres.x;
    float bias = 2.0 * metres.x / metres.y;
    float widestTexels = SoftReachTexels(cascade, mapTexels);
    ShadowDisk search = ShadowDiskOf(widestTexels, mapTexels, depthPerMapUnit, texelsPerDepth);
    float blockerSum = 0.0;
    float blockers = 0.0;
    for (int tap = 0; tap < 12; ++tap)
    {
        // From the disk's even spread to the three halves' power of the share.
        float share = (float(tap) + 0.5) / 12.0;
        vec3 at = ShadowTap(search, mapCoordinate, DiskPoint(tap, 12) * share, sqrt(share) * share);
        float depth = texture(u_shadowDepth, vec3(at.xy, layer)).r;
        float blocks = step(depth, at.z - bias);
        blockerSum += depth * blocks;
        blockers += blocks;
    }
    g_shadowAbout = blockers / 12.0;
    if (blockers == 0.0)
    {
        return 1.0;
    }
    float penumbraTexels =
        clamp((mapCoordinate.z - blockerSum / blockers) * texelsPerDepth, 1.5, widestTexels);
    ShadowDisk disk = ShadowDiskOf(penumbraTexels, mapTexels, depthPerMapUnit, texelsPerDepth);
    // Every third of the spiral's points, which are spread over the whole of
    // the disk as all of them are, and then the two between.
    float visibility = 0.0;
    for (int tap = 0; tap < 8; ++tap)
    {
        vec3 at = ShadowTap(disk, mapCoordinate, DiskPoint(tap * 3, 24), sqrt((float(tap * 3) + 0.5) / 24.0));
        visibility += texture(u_shadowMap, vec4(at.xy, layer, at.z));
    }
    if (visibility == 0.0 && blockers == 12.0)
    {
        return 0.0;
    }
    for (int tap = 0; tap < 8; ++tap)
    {
        vec3 at = ShadowTap(disk, mapCoordinate, DiskPoint(tap * 3 + 1, 24), sqrt((float(tap * 3) + 1.5) / 24.0));
        visibility += texture(u_shadowMap, vec4(at.xy, layer, at.z));
        at = ShadowTap(disk, mapCoordinate, DiskPoint(tap * 3 + 2, 24), sqrt((float(tap * 3) + 2.5) / 24.0));
        visibility += texture(u_shadowMap, vec4(at.xy, layer, at.z));
    }
    return visibility / 24.0;
}

// How much of the sun reaches this point, from 0 to 1. Nine taps a texel and a
// half apart, each already a 2x2 comparison by the hardware's filtering: that
// averaging is percentage-closer filtering, and it is what softens the edge.
// Outside the map is lit, because nothing was drawn there to cast.
//
// A surface the sun grazes runs steeply in depth across the map, so a tap a
// texel and a half towards the sun would meet the surface itself nearer the
// sun than the point being lit, and shadow it: a speckle of lost light on a
// wall. So on such a surface each tap compares against where the receiver's
// own plane lies under it, but only where that plane is nearer the sun than
// the point: a tap can be lit by following it, never darkened. A surface
// within 45 degrees of facing the sun needs none of this — the normal offset
// already keeps it clear of itself — and follows nothing, so the ground, a
// roof or a floor is looked up exactly as it always was, and a thin shadow a
// low object casts on it is not lifted; the following fades in up to 63
// degrees, and every wall is steeper than that.
// One cascade's answer, at the point's place in its map.
float SunVisibilityIn(int cascade, vec3 mapCoordinate, vec3 worldNormal)
{
    // The plane's depth per unit of map coordinate; a plane edge-on to the map
    // has none worth following. The sun's direction is the light matrix's
    // depth row, turned round: its view looks down -z, towards the ground.
    mat4 lightViewProjection = u_lightViewProjection[cascade];
    vec3 mapNormal = u_lightNormalMatrix[cascade] * worldNormal;
    vec2 depthPerMapUnit = (abs(mapNormal.z) > 1e-6) ? -mapNormal.xy / mapNormal.z : vec2(0.0);
    vec3 towardsSun = -normalize(vec3(lightViewProjection[0][2], lightViewProjection[1][2],
                                      lightViewProjection[2][2]));
    float facing = max(dot(worldNormal, towardsSun), 1e-4);
    if (u_sunConeTangent > 0.0)
    {
        // The disk's taps lie as far aside as a hand or an arm, where the
        // ground itself is well nearer the sun, so they follow the plane
        // however it lies; one the sun hardly meets no steeper than twenty.
        return SunVisibilitySoft(cascade, mapCoordinate, depthPerMapUnit * min(1.0, facing * 20.0));
    }
    float steepness = sqrt(max(1.0 - facing * facing, 0.0)) / facing;
    depthPerMapUnit *= smoothstep(1.0, 2.0, steepness);

    float layer = float(cascade);
    vec2 tapSpacing = 1.5 / vec2(textureSize(u_shadowMap, 0).xy);
    float visibility = 0.0;
    for (int row = -1; row <= 1; ++row)
    {
        for (int column = -1; column <= 1; ++column)
        {
            vec2 tapOffset = vec2(float(column), float(row)) * tapSpacing;
            float tapDepth = mapCoordinate.z + min(dot(depthPerMapUnit, tapOffset), 0.0);
            visibility += texture(u_shadowMap, vec4(mapCoordinate.xy + tapOffset, layer, tapDepth));
        }
    }
    return visibility / 9.0;
}

// The first cascade that shadows the point's view depth and whose map holds
// it, with room for its widest lookup (the soft shadow's SoftReachTexels, the
// filter's 3), answers; a point none does is lit, because nothing was drawn
// there to cast. The last slice's shadow fades out over its last tenth, so
// the shadows end without a line.
float SunVisibility(vec3 worldPosition, vec3 worldNormal)
{
    float mapTexels = float(textureSize(u_shadowMap, 0).x);
    float viewDepth = dot(worldPosition - u_shadowViewEye, u_shadowViewForward);
    for (int cascade = 0; cascade < u_shadowCascadeCount; ++cascade)
    {
        vec2 sliceDepth = u_shadowSliceDepth[cascade];
        if (viewDepth < sliceDepth.x || viewDepth >= sliceDepth.y)
        {
            continue;
        }
        float reach = ((u_sunConeTangent > 0.0) ? SoftReachTexels(cascade, mapTexels) + 1.0 : 3.0) / mapTexels;
        vec4 lightClip = u_lightViewProjection[cascade] *
                         vec4(worldPosition + worldNormal * u_shadowNormalOffset[cascade], 1.0);
        vec3 mapCoordinate = (lightClip.xyz / lightClip.w) * 0.5 + 0.5;
        if (mapCoordinate.z < 1.0 && all(greaterThanEqual(mapCoordinate.xy, vec2(reach))) &&
            all(lessThanEqual(mapCoordinate.xy, vec2(1.0 - reach))))
        {
            float visibility = SunVisibilityIn(cascade, mapCoordinate, worldNormal);
            if (cascade == u_shadowCascadeCount - 1 && sliceDepth.y < 1e29)
            {
                float faded = smoothstep(0.9 * sliceDepth.y, sliceDepth.y, viewDepth);
                visibility = mix(visibility, 1.0, faded);
                g_shadowAbout *= 1.0 - faded;
            }
            return visibility;
        }
    }
    return 1.0;
}

// The nearest cascade whose map holds all of a disk of ground round `middle`,
// `reach` metres out, with where its middle lies in that map and what takes a
// step in the world from there to one in the map; -1 where none does. For a
// light that comes off many places at a time, each told from a shadow by one
// comparison: the map is found once for them all.
int SunCascadeOver(vec3 middle, float reach, out vec3 middleInMap, out mat3 worldToMap)
{
    middleInMap = vec3(0.0);
    worldToMap = mat3(0.0);
    for (int cascade = 0; cascade < u_shadowCascadeCount; ++cascade)
    {
        // By where its map reaches and not by its slice: a place behind the
        // camera has a shadow on it as one before it does. The sun's rays are
        // parallel, so its matrix has no perspective.
        mat4 lightViewProjection = u_lightViewProjection[cascade];
        worldToMap = 0.5 * mat3(lightViewProjection);
        middleInMap = 0.5 * (lightViewProjection * vec4(middle, 1.0)).xyz + 0.5;
        vec2 side = reach * (abs(worldToMap[0].xy) + abs(worldToMap[2].xy)) + 0.002;
        if (middleInMap.z < 1.0 && all(greaterThan(middleInMap.xy, side)) &&
            all(lessThan(middleInMap.xy, vec2(1.0) - side)))
        {
            return cascade;
        }
    }
    return -1;
}
)GLSL";

    // The depth pass: position only, into the sun's view. No colour is written,
    // so the fragment stage has nothing to do.
    // A copy drawn instanced (an object of a group, a mesh particle) brings
    // its own model matrix, a column an attribute, as
    // MeshAttribute::InstanceModel numbers them; a heightfield's node (HeightfieldGlsl) its corner and size, and
    // its morph, in the first two of those attributes.
    const char* kDepthVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
layout(location = 4) in vec4 aInstanceColumn0;
layout(location = 5) in vec4 aInstanceColumn1;
layout(location = 6) in vec4 aInstanceColumn2;
layout(location = 7) in vec4 aInstanceColumn3;
uniform mat4 u_lightMvp;
uniform mat4 u_lightViewProjection;
uniform int u_instanced;
void main()
{
    if (u_heightfield == 1)
    {
        // Bare ground on its rise (E81 e), as the picture draws it.
        vec3 ground = HeightfieldVertex(aPos.xz, aInstanceColumn0, aInstanceColumn1);
        float rise;
        ground.y = HeightfieldStanding(ground.xz, ground.y, aInstanceColumn0.z / kHeightfieldPatchQuads, rise);
        gl_Position = u_lightViewProjection * vec4(ground, 1.0);
        return;
    }
    if (u_instanced == 1)
    {
        mat4 model = mat4(aInstanceColumn0, aInstanceColumn1, aInstanceColumn2, aInstanceColumn3);
        gl_Position = u_lightViewProjection * (model * vec4(aPos, 1.0));
        return;
    }
    gl_Position = u_lightMvp * vec4(aPos, 1.0);
}
)GLSL";

    const char* kDepthFragmentShader = R"GLSL(
#version 330 core
void main()
{
}
)GLSL";

    // A part cut out by its image's alpha (graphics-quality.md M5): its UVs
    // laid on as the picture lays them, and what is under the cutoff left
    // out of the map, so a leaf's or a grille's holes let the sun through.
    // A program of its own, so the possibility of a discard is in no other
    // caster's draw.
    const char* kCutoutVertexShader = R"GLSL(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
layout(location = 4) in vec4 aInstanceColumn0;
layout(location = 5) in vec4 aInstanceColumn1;
layout(location = 6) in vec4 aInstanceColumn2;
layout(location = 7) in vec4 aInstanceColumn3;
uniform mat4 u_lightViewProjection;
uniform mat4 u_model;
uniform int u_instanced;
uniform mat3 u_uvTransform;
out vec2 vUv;
void main()
{
    vUv = (u_uvTransform * vec3(aUv, 1.0)).xy;
    mat4 model = (u_instanced == 1) ? mat4(aInstanceColumn0, aInstanceColumn1, aInstanceColumn2, aInstanceColumn3)
                                    : u_model;
    gl_Position = u_lightViewProjection * (model * vec4(aPos, 1.0));
}
)GLSL";

    const char* kCutoutFragmentShader = R"GLSL(#version 330 core
in vec2 vUv;
uniform sampler2D u_cutoutImage;
uniform float u_alphaCutoff;
void main()
{
    if (texture(u_cutoutImage, vUv).a < u_alphaCutoff)
    {
        discard;
    }
}
)GLSL";

    // How far above the shadow region a caster may sit and still cast into it,
    // in world units: the map's depth range runs this far towards the sun, so a
    // cube dropped from high up has its shadow waiting for it on the floor.
    constexpr float kShadowCasterReach = 100.0f;

    // Receivers are pushed out along their normal by this many texels before
    // the lookup (the shader's u_shadowNormalOffset).
    constexpr float kShadowNormalOffsetTexels = 1.5f;

    // The widest a soft shadow's penumbra is drawn, in metres either side of
    // its middle, and the farthest off what casts it is taken to stand (the
    // shader's constants of the same names).
    constexpr float kWidestPenumbraMetres = 0.4f;
    constexpr float kFarthestBlockerMetres = 30.0f;

    // The depth pass's slope-scaled and constant bias (glPolygonOffset). Slope
    // is what a face the sun grazes needs; the normal offset does the rest, and
    // keeping both small is what keeps a resting cube's shadow touching it.
    constexpr float kShadowSlopeBias = 1.5f;
    constexpr float kShadowConstantBias = 2.0f;

    // The sun's view of a sphere of the world: an orthographic box around it,
    // looking the way the light travels, reaching kShadowCasterReach further
    // towards the sun than the sphere does.
    glm::mat4 SunViewProjection(const glm::vec3& sunDirection, const glm::vec3& center, float radius, int mapSize)
    {
        // Looking straight down world up is no direction to be "up" in.
        glm::vec3 up = (std::abs(sunDirection.y) > 0.99f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        glm::mat4 sunRotation = glm::lookAt(glm::vec3(0.0f), -sunDirection, up);
        glm::vec3 centerInSunView = glm::vec3(sunRotation * glm::vec4(center, 1.0f));

        // Snapped to whole texels, so a region that follows a camera slides the
        // map a texel at a time instead of re-sampling every shadow edge each
        // frame, which is what makes them shimmer.
        float texelSize = (2.0f * radius) / (float)mapSize;
        centerInSunView.x = std::floor(centerInSunView.x / texelSize) * texelSize;
        centerInSunView.y = std::floor(centerInSunView.y / texelSize) * texelSize;

        // View space looks down -z, and z grows towards the sun, so the near
        // plane is the sun's side of the region and the far plane the other.
        glm::mat4 projection = glm::ortho(centerInSunView.x - radius, centerInSunView.x + radius,
                                          centerInSunView.y - radius, centerInSunView.y + radius,
                                          -(centerInSunView.z + radius + kShadowCasterReach),
                                          -(centerInSunView.z - radius));
        return projection * sunRotation;
    }
}

SunShadowMap::Region SunShadowMap::AroundCamera(const glm::vec3& focusPoint, const glm::vec3& eyePosition,
                                                float radiusPerDistance, float minimumRadius)
{
    Region region;
    region.center = focusPoint;
    region.radius = std::max(glm::length(eyePosition - focusPoint) * radiusPerDistance, minimumRadius);
    return region;
}

SunShadowMap::Region SunShadowMap::AroundViewSlice(const glm::vec3& eyePosition, const glm::vec3& forward,
                                                   const glm::vec3& up, float tangentHalfVertical, float aspect,
                                                   float nearDistance, float farDistance)
{
    // A corner of the slice at a distance d ahead is d times this from the
    // view's axis. The centre on the axis that is as far from the near
    // corners as from the far ones, or the far plane when a wide slice puts
    // that past it.
    float cornerSpread = tangentHalfVertical * std::sqrt(1.0f + aspect * aspect);
    float spreadSquared = cornerSpread * cornerSpread;
    float centreDistance = std::min(farDistance, 0.5f * (farDistance + nearDistance) * (1.0f + spreadSquared));
    float nearReach = std::sqrt((centreDistance - nearDistance) * (centreDistance - nearDistance) +
                                nearDistance * nearDistance * spreadSquared);
    float farReach = std::sqrt((farDistance - centreDistance) * (farDistance - centreDistance) +
                               farDistance * farDistance * spreadSquared);

    Region region;
    region.center = eyePosition + glm::normalize(forward) * centreDistance;
    region.radius = std::max(nearReach, farReach);
    region.sliceEye = eyePosition;
    region.sliceForward = glm::normalize(forward);
    region.sliceUp = up;
    region.sliceTangentHalfVertical = tangentHalfVertical;
    region.sliceAspect = aspect;
    region.sliceNear = nearDistance;
    region.sliceFar = farDistance;
    return region;
}

SunShadowMap::SunShadowMap(int requestedMapSize) : mapSize(std::max(requestedMapSize, 1))
{
    for (int cascade = 0; cascade < MaximumCascades; ++cascade)
    {
        lightViewProjections[cascade] = glm::mat4(1.0f);
        cullViewProjections[cascade] = glm::mat4(1.0f);
        sliceDepths[cascade] = glm::vec2(-1e30f, 1e30f);
    }
}

void SunShadowMap::Initialize()
{
    if (ready)
    {
        return;
    }

    std::string depthVertexShader = std::string("#version 330 core\n") + HeightfieldGlsl::Source() + kDepthVertexShader;
    depthProgram = GLProgram::LinkProgram(depthVertexShader.c_str(), kDepthFragmentShader, "SunShadowMap/depth");
    locationLightModelViewProjection = glGetUniformLocation(depthProgram, "u_lightMvp");
    locationLightViewProjection = glGetUniformLocation(depthProgram, "u_lightViewProjection");
    locationInstanced = glGetUniformLocation(depthProgram, "u_instanced");
    heightfieldLocations.Find(depthProgram);
    groundLayerLocations.Find(depthProgram);
    glUseProgram(depthProgram);
    glUniform1i(locationInstanced, 0);
    heightfieldLocations.Prepare();
    groundLayerLocations.Prepare();
    glUseProgram(0);

    // The last renderer's, when a build has just made this one: the same
    // texture and framebuffer, made once a window (GLKeep).
    GLKeep::Objects kept;
    if (GLKeep::Take(KeptKey(), kept))
    {
        depthTexture = kept.texture;
        depthFramebuffer = kept.framebuffer;
        rawSampler = kept.sampler;
        ready = true;
        return;
    }

    // A depth texture the lit pass samples with comparison, so each tap answers
    // "lit or not" already filtered, a layer a cascade. Its border is the far
    // plane, which is what makes everywhere outside a map lit.
    glGenTextures(1, &depthTexture);
    glBindTexture(GL_TEXTURE_2D_ARRAY, depthTexture);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT32F, mapSize, mapSize, MaximumCascades, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float farPlaneBorder[] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BORDER_COLOR, farPlaneBorder);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    // Built mid-frame, inside GameHost's target, so the target goes back.
    GLint foundFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &foundFramebuffer);
    glGenFramebuffers(1, &depthFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, depthFramebuffer);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depthTexture, 0, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        LogService::Log("[SunShadowMap] ERROR: the shadow map's framebuffer is incomplete; nothing will cast.");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, foundFramebuffer);

    ready = true;
}

void SunShadowMap::Shutdown()
{
    if (depthProgram != 0)
    {
        GLProgram::ReleaseProgram(depthProgram);
        depthProgram = 0;
    }
    if (cutoutProgram != 0)
    {
        GLProgram::ReleaseProgram(cutoutProgram);
        cutoutProgram = 0;
    }
    // Kept for the next renderer of this window, whose build may land in
    // this very frame (GLKeep).
    if (depthTexture != 0)
    {
        GLKeep::Keep(KeptKey(), GLKeep::Objects{depthTexture, depthFramebuffer, rawSampler});
    }
    else if (depthFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &depthFramebuffer);
    }
    depthFramebuffer = 0;
    depthTexture = 0;
    rawSampler = 0;
    locationLightModelViewProjection = -1;
    locationLightViewProjection = -1;
    locationInstanced = -1;
    ready = false;
}

void SunShadowMap::SetMapSize(int requestedMapSize)
{
    int size = std::clamp(requestedMapSize, 256, 8192);
    if (size == mapSize)
    {
        return;
    }
    // Made again at the new size, where it was made at all; the program in
    // use and the array texture bound are whoever called's, and go back.
    bool wasReady = ready;
    GLint program = 0;
    GLint arrayTexture = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &arrayTexture);
    if (wasReady)
    {
        Shutdown();
    }
    mapSize = size;
    if (wasReady)
    {
        Initialize();
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, static_cast<GLuint>(arrayTexture));
    glUseProgram(static_cast<GLuint>(program));
}

void SunShadowMap::PlaceCascades(const glm::vec3& sunDirection, const Region* regions, int count)
{
    cascadeCount = std::clamp(count, 0, MaximumCascades);
    for (int cascade = 0; cascade < cascadeCount; ++cascade)
    {
        const Region& region = regions[cascade];
        casterPlaneCounts[cascade] = 0;
        lightViewProjections[cascade] = SunViewProjection(sunDirection, region.center, region.radius, mapSize);
        cullViewProjections[cascade] = lightViewProjections[cascade];
        normalOffsets[cascade] = kShadowNormalOffsetTexels * (2.0f * region.radius) / (float)mapSize;
        texelMetres[cascade] = (2.0f * region.radius) / (float)mapSize;
        depthRangeMetres[cascade] = 2.0f * region.radius + kShadowCasterReach;
        // How far a receiver's lookup reaches round it, in metres and in the
        // map's [-1, 1]: the soft shadow's and a texel, or the filter's 3.
        float reachTexels = (sunConeTangent > 0.0f) ? SoftReachTexels(cascade) + 1.0f : 3.0f;
        reachMetres[cascade] = reachTexels * texelMetres[cascade];
        float reach = 2.0f * reachTexels / (float)mapSize;
        sliceDepths[cascade] = glm::vec2(-1e30f, 1e30f);
        if (region.sliceFar <= region.sliceNear)
        {
            continue;
        }

        // A slice shadows its own view depths only, and what can cast onto
        // them is what the sun sees over the part of it between the heights
        // anything lies at: the box round that part in the map, widened by a
        // lookup's reach, which casters are culled to.
        sliceDepths[cascade] = glm::vec2(region.sliceNear, region.sliceFar);
        viewEye = region.sliceEye;
        viewForward = region.sliceForward;
        PlaceCasterPlanes(cascade, region, sunDirection);
        glm::vec3 right = glm::cross(region.sliceForward, region.sliceUp);
        right = (glm::dot(right, right) > 1e-8f) ? glm::normalize(right) : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 up = glm::cross(right, region.sliceForward);
        glm::vec3 corners[8];
        for (int end = 0; end < 2; ++end)
        {
            float distance = (end == 0) ? region.sliceNear : region.sliceFar;
            float halfHeight = distance * region.sliceTangentHalfVertical;
            float halfWidth = halfHeight * region.sliceAspect;
            for (int corner = 0; corner < 4; ++corner)
            {
                corners[end * 4 + corner] = region.sliceEye + region.sliceForward * distance +
                                            right * ((corner & 1) ? halfWidth : -halfWidth) +
                                            up * ((corner & 2) ? halfHeight : -halfHeight);
            }
        }

        // The slice's corners between the heights, and where its twelve
        // edges cross them: the corners of the part of it between them.
        const int edges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
                                  {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        glm::vec2 boxMin(1e30f);
        glm::vec2 boxMax(-1e30f);
        auto enclose = [&](const glm::vec3& point)
        {
            glm::vec4 inMap = lightViewProjections[cascade] * glm::vec4(point, 1.0f);
            boxMin = glm::min(boxMin, glm::vec2(inMap));
            boxMax = glm::max(boxMax, glm::vec2(inMap));
        };
        for (const glm::vec3& corner : corners)
        {
            if (corner.y >= region.sliceBottom && corner.y <= region.sliceTop)
            {
                enclose(corner);
            }
        }
        for (const auto& edge : edges)
        {
            const glm::vec3& from = corners[edge[0]];
            const glm::vec3& to = corners[edge[1]];
            for (float height : {region.sliceBottom, region.sliceTop})
            {
                if ((from.y - height) * (to.y - height) < 0.0f)
                {
                    enclose(from + (to - from) * ((height - from.y) / (to.y - from.y)));
                }
            }
        }
        if (boxMax.x < boxMin.x)
        {
            // Nothing that can take a shadow is in the slice: nothing casts.
            cullViewProjections[cascade] = glm::mat4(0.0f);
            cullViewProjections[cascade][3][0] = 2.0f;
            cullViewProjections[cascade][3][3] = 1.0f;
            continue;
        }
        boxMin = glm::max(boxMin - glm::vec2(reach), glm::vec2(-1.0f));
        boxMax = glm::min(boxMax + glm::vec2(reach), glm::vec2(1.0f));
        if (boxMax.x <= boxMin.x || boxMax.y <= boxMin.y)
        {
            continue;
        }
        // The box made the whole of x and y, depth left as it is.
        glm::mat4 crop(1.0f);
        crop[0][0] = 2.0f / (boxMax.x - boxMin.x);
        crop[1][1] = 2.0f / (boxMax.y - boxMin.y);
        crop[3][0] = -(boxMax.x + boxMin.x) / (boxMax.x - boxMin.x);
        crop[3][1] = -(boxMax.y + boxMin.y) / (boxMax.y - boxMin.y);
        cullViewProjections[cascade] = crop * lightViewProjections[cascade];
    }
}

float SunShadowMap::SoftReachTexels(int cascade) const
{
    float widest = std::min(kWidestPenumbraMetres, kFarthestBlockerMetres * sunConeTangent);
    return std::min(widest / std::max(texelMetres[cascade], 1e-6f), (float)mapSize / 8.0f);
}

void SunShadowMap::PlaceCasterPlanes(int cascade, const Region& region, const glm::vec3& sunDirection)
{
    // The slice's view as a frustum, its planes inward (Gribb and Hartmann),
    // then the heights it is cut to.
    glm::mat4 view = glm::lookAt(region.sliceEye, region.sliceEye + region.sliceForward, region.sliceUp);
    glm::mat4 projection = glm::perspective(2.0f * std::atan(region.sliceTangentHalfVertical), region.sliceAspect,
                                            std::max(region.sliceNear, 0.01f), region.sliceFar);
    glm::mat4 viewProjection = projection * view;
    glm::vec4 planes[8];
    int planeCount = 0;
    for (int axis = 0; axis < 3; ++axis)
    {
        glm::vec4 row(viewProjection[0][axis], viewProjection[1][axis], viewProjection[2][axis], viewProjection[3][axis]);
        glm::vec4 last(viewProjection[0][3], viewProjection[1][3], viewProjection[2][3], viewProjection[3][3]);
        planes[planeCount++] = last + row;
        planes[planeCount++] = last - row;
    }
    if (region.sliceBottom > -1e29f)
    {
        planes[planeCount++] = glm::vec4(0.0f, 1.0f, 0.0f, -region.sliceBottom);
    }
    if (region.sliceTop < 1e29f)
    {
        planes[planeCount++] = glm::vec4(0.0f, -1.0f, 0.0f, region.sliceTop);
    }

    // Only a plane the light does not cross inwards culls: behind one it
    // does, a caster's shadow can still reach what is in front of it.
    for (int plane = 0; plane < planeCount; ++plane)
    {
        float length = glm::length(glm::vec3(planes[plane]));
        if (length <= 1e-12f)
        {
            continue;
        }
        glm::vec4 normalised = planes[plane] / length;
        if (glm::dot(glm::vec3(normalised), sunDirection) >= 0.0f)
        {
            casterPlanes[cascade][casterPlaneCounts[cascade]++] = normalised;
        }
    }
}

bool SunShadowMap::IsCasterOutside(int cascade, const glm::vec4& sphere) const
{
    if (cascade < 0 || cascade >= cascadeCount)
    {
        return false;
    }
    for (int plane = 0; plane < casterPlaneCounts[cascade]; ++plane)
    {
        const glm::vec4& inward = casterPlanes[cascade][plane];
        if (glm::dot(glm::vec3(inward), glm::vec3(sphere)) + inward.w < -sphere.w - reachMetres[cascade])
        {
            return true;
        }
    }
    return false;
}

const glm::mat4& SunShadowMap::LightViewProjection(int cascade) const
{
    return lightViewProjections[std::clamp(cascade, 0, MaximumCascades - 1)];
}

const glm::mat4& SunShadowMap::CullViewProjection(int cascade) const
{
    return cullViewProjections[std::clamp(cascade, 0, MaximumCascades - 1)];
}

void SunShadowMap::BeginCasters(int cascade)
{
    activeCascade = std::clamp(cascade, 0, MaximumCascades - 1);

    // The pass runs inside whatever target the renderer was handed: note what
    // was bound, and how it was clipped, to give it back.
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &targetFramebuffer);
    glGetIntegerv(GL_VIEWPORT, targetViewport);
    targetScissorEnabled = glIsEnabled(GL_SCISSOR_TEST);

    // The sun's own projection, in the GL's own depth range; EndCasters puts
    // the picture's back (DepthRange.h).
    DepthRange::UseStandard();
    glBindFramebuffer(GL_FRAMEBUFFER, depthFramebuffer);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depthTexture, 0, activeCascade);
    glViewport(0, 0, mapSize, mapSize);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(kShadowSlopeBias, kShadowConstantBias);

    glUseProgram(depthProgram);
}

void SunShadowMap::SetCasterModel(const glm::mat4& model)
{
    glm::mat4 lightModelViewProjection = lightViewProjections[activeCascade] * model;
    glUniformMatrix4fv(locationLightModelViewProjection, 1, GL_FALSE, glm::value_ptr(lightModelViewProjection));
}

void SunShadowMap::BeginCutout(GLuint image, float cutoff, const glm::mat3& uvTransform, const glm::mat4& model,
                               bool isInstanced)
{
    if (cutoutProgram == 0)
    {
        cutoutProgram = GLProgram::LinkProgram(kCutoutVertexShader, kCutoutFragmentShader, "SunShadowMap/cutout");
    }
    glUseProgram(cutoutProgram);
    glUniformMatrix4fv(glGetUniformLocation(cutoutProgram, "u_lightViewProjection"), 1, GL_FALSE,
                       glm::value_ptr(lightViewProjections[activeCascade]));
    glUniformMatrix4fv(glGetUniformLocation(cutoutProgram, "u_model"), 1, GL_FALSE, glm::value_ptr(model));
    glUniform1i(glGetUniformLocation(cutoutProgram, "u_instanced"), isInstanced ? 1 : 0);
    glUniformMatrix3fv(glGetUniformLocation(cutoutProgram, "u_uvTransform"), 1, GL_FALSE, glm::value_ptr(uvTransform));
    glUniform1f(glGetUniformLocation(cutoutProgram, "u_alphaCutoff"), cutoff);
    glUniform1i(glGetUniformLocation(cutoutProgram, "u_cutoutImage"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, image);
}

void SunShadowMap::EndCutout()
{
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(depthProgram);
}

void SunShadowMap::SetCastersInstanced(bool isInstanced)
{
    glUniform1i(locationInstanced, isInstanced ? 1 : 0);
    if (isInstanced)
    {
        glUniformMatrix4fv(locationLightViewProjection, 1, GL_FALSE,
                           glm::value_ptr(lightViewProjections[activeCascade]));
    }
}

void SunShadowMap::SetCastersHeightfield(const HeightfieldSpec* spec, const glm::vec3& eye, bool isDetailOn,
                                         bool isCubic, const HeightfieldGlsl::FineUse& fine)
{
    if (spec == nullptr)
    {
        heightfieldLocations.Stop();
        return;
    }
    // Its heights as the picture reads them, so the shadow is of the ground
    // drawn; a depth pass lights nothing.
    heightfieldLocations.Use(*spec, eye, isDetailOn, isCubic, false, false, fine);
    glUniformMatrix4fv(locationLightViewProjection, 1, GL_FALSE, glm::value_ptr(lightViewProjections[activeCascade]));
}

void SunShadowMap::SetCastersGroundLayer(const GroundLayerSpec* spec)
{
    if (spec == nullptr)
    {
        groundLayerLocations.Stop();
        return;
    }
    groundLayerLocations.Use(*spec);
}

void SunShadowMap::EndCasters()
{
    glUniform1i(locationInstanced, 0);
    heightfieldLocations.Stop();
    groundLayerLocations.Stop();
    glDisable(GL_POLYGON_OFFSET_FILL);

    glBindFramebuffer(GL_FRAMEBUFFER, targetFramebuffer);
    glViewport(targetViewport[0], targetViewport[1], targetViewport[2], targetViewport[3]);
    if (targetScissorEnabled)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    DepthRange::UsePicture();
}

const char* SunShadowMap::ReceiverGlsl()
{
    return kReceiverGlsl;
}

void SunShadowMap::BindReceiver(GLuint program, int textureUnit) const
{
    glUniform1i(glGetUniformLocation(program, "u_shadowMap"), textureUnit);
    glUniform1i(glGetUniformLocation(program, "u_shadowCascadeCount"), cascadeCount);
    // The light's matrix is an orthographic box, so its 3x3 is all there is to
    // how a direction is carried into a map.
    glm::mat3 lightNormalMatrices[MaximumCascades];
    glm::vec2 metres[MaximumCascades];
    for (int cascade = 0; cascade < MaximumCascades; ++cascade)
    {
        lightNormalMatrices[cascade] = glm::transpose(glm::inverse(glm::mat3(lightViewProjections[cascade])));
        metres[cascade] = glm::vec2(texelMetres[cascade], depthRangeMetres[cascade]);
    }
    if (cascadeCount > 0)
    {
        glUniformMatrix4fv(glGetUniformLocation(program, "u_lightViewProjection"), cascadeCount, GL_FALSE,
                           glm::value_ptr(lightViewProjections[0]));
        glUniform1fv(glGetUniformLocation(program, "u_shadowNormalOffset"), cascadeCount, normalOffsets);
        glUniformMatrix3fv(glGetUniformLocation(program, "u_lightNormalMatrix"), cascadeCount, GL_FALSE,
                           glm::value_ptr(lightNormalMatrices[0]));
        glUniform2fv(glGetUniformLocation(program, "u_shadowMetres"), cascadeCount, glm::value_ptr(metres[0]));
        glUniform2fv(glGetUniformLocation(program, "u_shadowSliceDepth"), cascadeCount,
                     glm::value_ptr(sliceDepths[0]));
    }
    glUniform3fv(glGetUniformLocation(program, "u_shadowViewEye"), 1, glm::value_ptr(viewEye));
    glUniform3fv(glGetUniformLocation(program, "u_shadowViewForward"), 1, glm::value_ptr(viewForward));

    glActiveTexture(GL_TEXTURE0 + textureUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, depthTexture);

    // A sun with a disk: the same depth on a unit of its own, through a
    // sampler that compares nothing, for the blocker search. The unit is set
    // whatever the sun: an array sampler left on unit 0 would meet the
    // program's plain one there.
    int rawUnit = textureUnit + kRawDepthUnitOffset;
    glUniform1i(glGetUniformLocation(program, "u_shadowDepth"), rawUnit);
    glUniform1f(glGetUniformLocation(program, "u_sunConeTangent"), sunConeTangent);
    if (sunConeTangent > 0.0f)
    {
        if (rawSampler == 0)
        {
            glGenSamplers(1, &rawSampler);
            glSamplerParameteri(rawSampler, GL_TEXTURE_COMPARE_MODE, GL_NONE);
            glSamplerParameteri(rawSampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glSamplerParameteri(rawSampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glSamplerParameteri(rawSampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glSamplerParameteri(rawSampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glActiveTexture(GL_TEXTURE0 + rawUnit);
        glBindTexture(GL_TEXTURE_2D_ARRAY, depthTexture);
        glBindSampler(static_cast<GLuint>(rawUnit), rawSampler);
    }
    glActiveTexture(GL_TEXTURE0);
}

void SunShadowMap::ReleaseReceiver(int textureUnit) const
{
    glActiveTexture(GL_TEXTURE0 + textureUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    if (sunConeTangent > 0.0f)
    {
        int rawUnit = textureUnit + kRawDepthUnitOffset;
        glActiveTexture(GL_TEXTURE0 + rawUnit);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glBindSampler(static_cast<GLuint>(rawUnit), 0);
    }
    glActiveTexture(GL_TEXTURE0);
}
