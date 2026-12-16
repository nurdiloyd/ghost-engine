#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/PuffGlsl.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/ToneCurveGlsl.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// Ribbons of dust (sands-engine.md E121). Puffs laid however close are still
// puffs: where they spread, their edges show one behind another. A ribbon is
// one body. Its places (ParticleRibbon) are joined by a smooth line, and round
// that line lies a tube of dust as wide as each place says; the strip drawn
// stands across the tube facing the camera, and every pixel of it walks through
// the tube behind it, front to back, adding up how much dust it crosses and how
// much of the sun's light reaches each bit of it. The dust is a body: thick to
// a little under its edge, which folds of it stand out of, billows swept back
// the way it trails. They are noise laid along the ribbon by how far along it
// each place was let go, so they go where the dust goes; dust that only thinned
// toward its edge, with folds drawn out along it, was a veil of gauze. Where
// the ground, a tyre or a hull stands in the tube, the walk ends there.
namespace
{
    // Floats a place hands the GPU: where it is and its radius, its colour and
    // how much its middle covers, how far along its ribbon it is, its share of
    // its life, its age in seconds and how far it has rolled, the way the
    // ribbon goes there and the throw's size, and which way its strip stands
    // out from it.
    constexpr int kPlaceFloats = 20;
    // A segment reads four places, the two it joins and one either side, which
    // bend its line; of the outer two, only where they are.
    constexpr int kRibbonAttributes = 12;
    // How many cuts a segment is drawn in, along it.
    constexpr int kCuts = 4;
    // The folds' noise: texels a side.
    constexpr int kFoldTexels = 64;

    const char* kRibbonVertexShader = R"GLSL(
layout(location = 0) in vec4 a_before;
layout(location = 1) in vec4 a_from;
layout(location = 2) in vec4 a_to;
layout(location = 3) in vec4 a_after;
layout(location = 4) in vec4 a_colorFrom;
layout(location = 5) in vec4 a_colorTo;
layout(location = 6) in vec4 a_alongFrom;
layout(location = 7) in vec4 a_alongTo;
layout(location = 8) in vec4 a_wayFrom;
layout(location = 9) in vec4 a_wayTo;
layout(location = 10) in vec4 a_besideFrom;
layout(location = 11) in vec4 a_besideTo;
uniform mat4 u_viewProjection;
uniform vec3 u_cameraRight;
uniform vec3 u_cameraPosition;
uniform int u_cuts;
uniform float u_dustShade;
out vec3 vPlace;
out vec3 vAxis;
out vec3 vBeside;
out float vAcross;
out float vRadius;
out vec4 vColor;
out vec4 vAlong;
out float vSize;
out float vSunShare;
out float vGroundSun;

void main()
{
    float part = float(gl_VertexID / 2) / float(u_cuts);
    vAcross = (gl_VertexID % 2 == 0) ? -1.0 : 1.0;
    // A line through the places that does not swing past them however unlike
    // the steps between them are (a centripetal Catmull-Rom's): the head
    // stands anywhere from nothing to a whole step ahead of the last place.
    vec3 p0 = a_before.xyz;
    vec3 p1 = a_from.xyz;
    vec3 p2 = a_to.xyz;
    vec3 p3 = a_after.xyz;
    float t01 = max(sqrt(distance(p0, p1)), 0.01);
    float t12 = max(sqrt(distance(p1, p2)), 0.01);
    float t23 = max(sqrt(distance(p2, p3)), 0.01);
    vec3 leaves = t12 * ((p1 - p0) / t01 - (p2 - p0) / (t01 + t12)) + (p2 - p1);
    vec3 enters = t12 * ((p3 - p2) / t23 - (p3 - p1) / (t12 + t23)) + (p2 - p1);
    float u = part;
    float uu = u * u;
    float uuu = uu * u;
    vec3 centre = (2.0 * uuu - 3.0 * uu + 1.0) * p1 + (uuu - 2.0 * uu + u) * leaves + (3.0 * uu - 2.0 * uuu) * p2 +
                  (uuu - uu) * enters;
    vec3 way = mix(a_wayFrom.xyz, a_wayTo.xyz, part);
    vAxis = (dot(way, way) < 1e-6) ? a_wayFrom.xyz : normalize(way);
    vRadius = mix(a_from.w, a_to.w, part);
    vColor = mix(a_colorFrom, a_colorTo, part);
    vAlong = mix(a_alongFrom, a_alongTo, part);
    vSize = mix(a_wayFrom.w, a_wayTo.w, part);
    vec3 toEye = normalize(u_cameraPosition - centre);
    vec3 beside = mix(a_besideFrom.xyz, a_besideTo.xyz, part);
    vBeside = (dot(beside, beside) > 1e-6) ? normalize(beside) : u_cameraRight;
    vPlace = centre + vBeside * (vAcross * vRadius);
    // The sun's shadow, a dune's and a cloud's, about the ribbon's middle: a
    // thing's shadow falls through dust and has no edge in it, so it is the
    // mean of some way along and through the ribbon. Its own shade is the
    // walk's.
    float terrainSun = TerrainSunVisibility(centre);
    float cloudLight = DustCloudLight(centre);
    float shadowReach = 0.35 + 0.8 * vRadius;
    float thingSun = 0.0;
    for (int sampled = 0; sampled < 5; ++sampled)
    {
        float along = (float(sampled) - 2.0) * 0.5;
        vec3 aside = vBeside * (sampled % 2 == 0 ? 0.35 : -0.35) * vRadius;
        thingSun += 0.2 * SunVisibility(centre + vAxis * (along * shadowReach) + aside + toEye * (0.4 * vRadius),
                                        u_sunDirection);
    }
    vSunShare = min(max(thingSun, u_dustShade), terrainSun) * cloudLight;
    vGroundSun = terrainSun * cloudLight;
    gl_Position = u_viewProjection * vec4(vPlace, 1.0);
}
)GLSL";

    const char* kRibbonFragmentShaderHead = R"GLSL(
in vec3 vPlace;
in vec3 vAxis;
in vec3 vBeside;
in float vAcross;
in float vRadius;
in vec4 vColor;
in vec4 vAlong;
in float vSize;
in float vSunShare;
in float vGroundSun;
uniform sampler3D u_folds;
uniform float u_pixelMetres;
uniform float u_softMetres;
uniform float u_sunGlow;
uniform float u_nearMetres;
uniform float u_foldMetres;
uniform float u_foldsAcross;
uniform float u_fold;
uniform float u_foldEnd;
uniform float u_foldSpeed;
uniform float u_seed;
// Dust takes a lamp's light the same from every side (PuffGlsl::Lamps).
float LampSide(vec3 way)
{
    return 1.0;
}
)GLSL";

    const char* kRibbonFragmentShaderMain = R"GLSL(
// How many steps the walk through the tube takes, at the most.
const int kSteps = 9;
// The texture holds so many folds across itself.
const float kFoldsATile = 4.0;
// How far the dust at the tube's edge hangs back behind that in its middle, in
// its radii: what it billows out into is swept back, as dust in a wake is.
const float kSweptBack = 1.4;
// How deep its edge is, from no dust to whole, in its radii.
const float kEdge = 0.42;

float Brightness(vec3 light)
{
    return dot(light, vec3(0.2126, 0.7152, 0.0722));
}

// How much dust there is at a place of the tube, 0 to 1: `lies` is how far
// along the ribbon it is, in its own measure, and where across it, in its
// radii. A body with an edge, not a veil: whole dust to a little under its
// edge, which billows stand out of, large ones with smaller ones on them. What
// `fold` takes away it takes from the edge inward, so old dust is worn to
// tufts and not thinned to a film.
float DustAt(vec3 lies, vec3 scale, vec3 start, vec3 warp, float fold, float lod)
{
    float out2 = dot(lies.yz, lies.yz);
    if (out2 >= 1.0)
    {
        return 0.0;
    }
    vec3 at = vec3(lies.x + kSweptBack * vRadius / vSize * out2, lies.yz) * scale + start + warp;
    vec4 folds = textureLod(u_folds, at, lod);
    vec4 fine = textureLod(u_folds, at * vec3(2.1, 2.7, 2.7) + 0.29, lod + 1.4);
    float broad = textureLod(u_folds, at * vec3(0.5, 0.6, 0.6) + 0.43, lod).r;
    float head = 0.69 * folds.b + 0.51 * broad + 0.22 * fine.b + 0.17 * (fine.a - 0.5);
    float inside = 1.0 - sqrt(out2) - fold * (1.05 - head);
    return smoothstep(0.0, kEdge, inside);
}

void main()
{
    // Half the tube's depth where this pixel goes through it, in its radii.
    float halfDeep = sqrt(max(1.0 - vAcross * vAcross, 0.0));
    vec3 fromEye = vPlace - u_cameraPosition;
    float fromCamera = length(fromEye);
    vec3 toEye = -fromEye / max(fromCamera, 0.001);
    vec3 axis = normalize(vAxis);
    vec3 beside = normalize(vBeside);
    // The way out of the tube toward the eye, across its length; and how far
    // along it a step toward the eye goes: looked at slantwise, a pixel walks
    // along the ribbon as it walks through it.
    float alongView = dot(axis, toEye);
    float seen = sqrt(max(1.0 - alongView * alongView, 0.0));
    vec3 outward = normalize(toEye - axis * (alongView * smoothstep(0.05, 0.35, seen)));
    float slant = max(seen, 0.3);

    float near = smoothstep(0.33 * u_nearMetres, max(u_nearMetres, 0.001), fromCamera);
    float covers = clamp(vColor.a, 0.0, 0.985) * near;
    if (halfDeep <= 0.0 || covers <= 0.002)
    {
        discard;
    }
    // Its thickness a radius: half a radius of whole dust covers what it says.
    float thickness = -log(1.0 - covers) / 0.5;

    // Across the ribbon as it lies in the world, so its folds stay where they
    // are as the camera goes round it: level, and up from that.
    vec3 level = cross(axis, vec3(0.0, 1.0, 0.0));
    level = (dot(level, level) > 1e-4) ? normalize(level) : vec3(1.0, 0.0, 0.0);
    vec3 upward = cross(level, axis);
    float rolledSin = sin(vAlong.w);
    float rolledCos = cos(vAlong.w);
    mat2 rolled = mat2(rolledCos, rolledSin, -rolledSin, rolledCos);
    vec3 foldScale = vec3(1.0 / max(u_foldMetres, 0.05), u_foldsAcross * 0.5, u_foldsAcross * 0.5) / kFoldsATile;
    // Gone slowly across the noise as it goes along it, the folds never come
    // round again.
    vec3 foldStart = vec3(u_seed * 7.31, u_seed * 3.17 + u_foldSpeed * vAlong.z / kFoldsATile, u_seed * 5.53) +
                     vec3(0.0, 0.057, 0.083) * (vAlong.x * foldScale.x);
    float lod = log2(max(u_pixelMetres * fromCamera * 64.0 * foldScale.y / max(vRadius, 0.01), 1.0));
    float fold = mix(u_fold, u_foldEnd, vAlong.y);

    // The sun's way along the ribbon and across it, as DustAt reads a place.
    vec3 sunLies = vec3(dot(u_sunDirection, axis) * vRadius / vSize,
                        rolled * vec2(dot(u_sunDirection, level), dot(u_sunDirection, upward)));

    // What stands behind this pixel, and how far each step is in front of it.
    float behind = DepthInMetres(texelFetch(u_sceneDepth, ivec2(gl_FragCoord.xy), 0).r) -
                   DepthInMetres(gl_FragCoord.z);
    float reach = vRadius / slant;
    float stepDeep = 2.0 * halfDeep / float(kSteps);

    float passed = 1.0;
    float lit = 0.0;
    float open = 0.0;
    vec3 middleAt = vec3(vAlong.x, rolled * vec2(dot(beside, level), dot(beside, upward)) * vAcross) * foldScale +
                    foldStart;
    // The folds bend, the older the more: noise laid out by noise.
    vec3 warp = (textureLod(u_folds, middleAt * 0.5 + 0.37, lod).rga - 0.5) * vec3(0.10, 0.20, 0.20) *
                (0.35 + 0.65 * vAlong.y);
    for (int index = 0; index < kSteps && passed > 0.02; ++index)
    {
        float deep = halfDeep - stepDeep * (float(index) + 0.5);
        vec3 from = beside * vAcross + outward * deep;
        vec3 lies = vec3(vAlong.x + deep * reach * alongView / vSize,
                         rolled * vec2(dot(from, level), dot(from, upward)));
        float dust = DustAt(lies, foldScale, foldStart, warp, fold, lod);
        dust *= clamp((behind + deep * reach) / max(u_softMetres, 0.001) + 0.5, 0.0, 1.0);
        if (dust <= 0.001)
        {
            continue;
        }
        // The sun's light through the rest of the ribbon to here: what dust
        // lies close on the sun's way, farther and farther yet, so a billow
        // has a bright side and shades what is behind it.
        float toSun = 0.22 * DustAt(lies + sunLies * 0.16, foldScale, foldStart, warp, fold, lod) +
                      0.34 * DustAt(lies + sunLies * 0.42, foldScale, foldStart, warp, fold, lod) +
                      0.50 * DustAt(lies + sunLies * 0.85, foldScale, foldStart, warp, fold, lod);
        float through = exp(-min(thickness, 5.0) * 0.6 * toSun);
        float taken = 1.0 - exp(-thickness * dust * stepDeep * min(1.0 / slant, 2.0));
        lit += passed * taken * through;
        // How open to the sky: up, and out of the tube.
        open += passed * taken * clamp(0.5 + 0.5 * dot(from, vec3(0.0, 1.0, 0.0)), 0.0, 1.0);
        passed *= 1.0 - taken;
    }
    float alpha = 1.0 - passed;
    if (alpha <= 0.002)
    {
        discard;
    }
    lit /= alpha;
    open /= alpha;

    // Lit as a puff of fine dust is (SceneRendererPuffs.cpp): the sun's light
    // through it and through the dust between it and the sun, brighter seen
    // toward the sun; the sky's from above and the ground's from below.
    vec3 front = vPlace + outward * (halfDeep * 0.6 * vRadius);
    float dustSun = DustSunShare(front);
    float forward = max(dot(-toEye, u_sunDirection), 0.0);
    forward = forward * forward * forward * forward;
    float sunLit = 0.34 + 1.25 * lit;
    float upFace = 0.3 + 0.6 * open;
    vec3 ground = u_groundLight + vGroundSun * u_groundSunLight;
    ground = mix(vec3(Brightness(ground)), ground, 0.6);
    vec3 light = u_sunLight * (0.6 * vSunShare * dustSun * sunLit * (1.0 + u_sunGlow * forward)) +
                 (u_fillLight * upFace + ground * (1.0 - upFace)) * u_fillShade * (0.5 + 0.5 * dustSun);
    light += PuffLamps(vPlace) * 0.6;
    // Light that comes to the eye out of thick dust's shade has gone from grain
    // to grain, taking its colour each time: shade is deeper and warmer, not
    // paler.
    vec3 albedo = DecodeSrgb(vColor.rgb);
    float sunPower = Brightness(u_sunLight);
    float day = smoothstep(0.6, 0.85, sunPower / (sunPower + 1.5 * Brightness(u_fillLight) + 0.0001));
    float sunHere = vSunShare * dustSun * lit;
    albedo *= pow(albedo / max(Brightness(albedo), 0.001), vec3(0.55 * (1.0 - sunHere) * day));
    // With little of the sun's light in all there is, a low sun's or a moon's,
    // some of the sand's own colour lies on it, or it is khaki on red sand.
    albedo *= mix(vec3(1.0), ground / max(Brightness(ground), 0.0001), 0.35 * (1.0 - day));
    FragColor = vec4(DustSeen(albedo, light, vPlace), alpha);
    FragDisplay = vec4(0.0, 0.0, 0.0, alpha);
}
)GLSL";

    // A number of 0 to 1 for a corner of the folds' lattice, always the same.
    float CornerNumber(int x, int y, int z, int salt)
    {
        std::uint32_t wild = static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^
                             static_cast<std::uint32_t>(z) * 83492791u ^ static_cast<std::uint32_t>(salt) * 2654435u;
        wild = (wild ^ (wild >> 16)) * 0x45d9f3bu;
        wild = (wild ^ (wild >> 16)) * 0x45d9f3bu;
        wild ^= wild >> 16;
        return static_cast<float>(wild & 0xFFFFu) / 65535.0f;
    }

    // Smooth noise of so many cells a side, the far side the near one's again:
    // a slope of its own at every corner (Perlin's), about 0 to 1.
    float FoldNoise(const glm::vec3& at, int cells, int salt)
    {
        const glm::vec3 scaled = at * static_cast<float>(cells);
        const glm::ivec3 whole(glm::floor(scaled));
        const glm::vec3 part = scaled - glm::vec3(whole);
        const glm::vec3 eased = part * part * part * (part * (part * 6.0f - 15.0f) + 10.0f);
        float sum = 0.0f;
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::ivec3 step(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
            const glm::ivec3 place = (whole + step) % cells;
            const float turned = 6.2831853f * CornerNumber(place.x, place.y, place.z, salt);
            const float rises = 2.0f * CornerNumber(place.x, place.y, place.z, salt + 17) - 1.0f;
            const float level = std::sqrt(std::max(1.0f - rises * rises, 0.0f));
            const glm::vec3 slope(level * std::cos(turned), level * std::sin(turned), rises);
            const glm::vec3 weights = glm::mix(glm::vec3(1.0f) - eased, eased, glm::vec3(step));
            sum += weights.x * weights.y * weights.z * glm::dot(slope, part - glm::vec3(step));
        }
        return std::clamp(0.5f + 0.9f * sum, 0.0f, 1.0f);
    }

    // Billows: round heads with creases between them, smaller ones on the
    // larger (how far each smooth noise is from its middle), about 0 to 1.
    float Billows(const glm::vec3& at)
    {
        float sum = 0.0f;
        float share = 0.60f;
        int cells = 4;
        for (int size = 0; size < 3; ++size)
        {
            sum += share * std::min(std::fabs(FoldNoise(at, cells, 7 + size) - 0.5f) * 2.6f, 1.0f);
            share *= 0.46f;
            cells *= 2;
        }
        return std::clamp(sum, 0.0f, 1.0f);
    }
}

void SceneRenderer::GatherRibbonCasters(const ParticleRibbon& ribbon, float dustShade)
{
    // A ball of its width every half radius or so along it, drawn out along it
    // to lie well over the next, so a thin ribbon's shade is no row of beads;
    // each as much of the depth there as it stands for of its own length.
    float gone = 0.0f;
    for (size_t index = 1; index < ribbon.places.size(); ++index)
    {
        const RibbonPlace& place = ribbon.places[index];
        gone += glm::length(place.position - ribbon.places[index - 1].position);
        const float taken = std::clamp(dustShade * place.covers, 0.0f, 0.95f);
        if (gone < 0.5f * place.radius || !(taken > 0.005f) || !std::isfinite(gone))
        {
            continue;
        }
        DustShadow::Caster caster;
        caster.place = place.position;
        caster.radius = std::max(place.radius, 0.05f);
        const float halfLong = std::max(caster.radius, 1.6f * gone);
        caster.stretch = place.way * (halfLong - caster.radius);
        // Laid along a line, each thick by the square of its face, they add up
        // to 16 / 15 of their half length over the step between them.
        caster.depth = -std::log(1.0f - taken) * gone / (1.07f * halfLong);
        dustCasters.push_back(caster);
        gone = 0.0f;
    }
}

void SceneRenderer::StandRibbon(const std::vector<RibbonPlace>& places, const glm::vec3& eye)
{
    // The strip stands across the ribbon and across the view. Where the ribbon
    // is looked at along its length that way is none and all ways, and where it
    // bends within its own width the strips of two places cross: either would
    // be drawn as a fan of blades. So each place's is the mean of those about
    // it, as far as its ribbon is wide, over and over, the ones seen end on
    // counting least.
    constexpr int kPasses = 3;
    ribbonBesides.resize(places.size());
    ribbonBesidesBefore.resize(places.size());
    glm::vec3 last(0.0f);
    for (size_t index = 0; index < places.size(); ++index)
    {
        const glm::vec3 toEye = eye - places[index].position;
        const float distance = std::max(glm::length(toEye), 0.001f);
        glm::vec3 beside = glm::cross(places[index].way, toEye / distance);
        // The ribbon gone through the view's line: the same side kept, so the
        // strip is not turned over on itself.
        if (glm::dot(beside, last) < 0.0f)
        {
            beside = -beside;
        }
        if (glm::length(beside) > 0.05f)
        {
            last = beside;
        }
        ribbonBesides[index] = beside;
    }
    for (int pass = 0; pass < kPasses; ++pass)
    {
        ribbonBesidesBefore.swap(ribbonBesides);
        for (size_t index = 0; index < places.size(); ++index)
        {
            const float reach = 1.2f * std::max(places[index].radius, 0.1f);
            glm::vec3 sum = ribbonBesidesBefore[index];
            float gone = 0.0f;
            for (size_t at = index; at > 0 && gone < reach; --at)
            {
                gone += glm::length(places[at].position - places[at - 1].position) + 0.01f;
                sum += ribbonBesidesBefore[at - 1] * std::max(1.0f - gone / (1.5f * reach), 0.0f);
            }
            gone = 0.0f;
            for (size_t at = index; at + 1 < places.size() && gone < reach; ++at)
            {
                gone += glm::length(places[at + 1].position - places[at].position) + 0.01f;
                sum += ribbonBesidesBefore[at + 1] * std::max(1.0f - gone / (1.5f * reach), 0.0f);
            }
            const float length = glm::length(sum);
            ribbonBesides[index] = (length > 0.0001f) ? sum / length : ribbonBesidesBefore[index];
        }
    }
    for (size_t index = 0; index < places.size(); ++index)
    {
        const glm::vec3 toEye = eye - places[index].position;
        const glm::vec3 view = toEye / std::max(glm::length(toEye), 0.001f);
        const glm::vec3 across = ribbonBesides[index] - view * glm::dot(ribbonBesides[index], view);
        const float length = glm::length(across);
        ribbonBesides[index] = (length > 0.0001f) ? across / length : glm::vec3(0.0f);
    }

    // What folds are left. A strip goes on across its own sides, as the view
    // sees it, or it lies over itself with a hard line where it turns: where it
    // is looked at along its length and comes back on the view, and where its
    // edge turns back farther than its middle goes on, like the ribs of a
    // shell. There it fades, and what is before and behind it on the view is
    // seen in its place.
    ribbonFades.resize(places.size());
    ribbonFadesBefore.resize(places.size());
    for (size_t index = 0; index < places.size(); ++index)
    {
        const size_t from = (index > 0) ? index - 1 : 0;
        const size_t to = std::min(index + 1, places.size() - 1);
        const glm::vec3 toEye = eye - places[index].position;
        const glm::vec3 view = toEye / std::max(glm::length(toEye), 0.001f);
        const glm::vec3 onward = glm::cross(view, ribbonBesides[index]);
        const glm::vec3 comes = places[index].position - places[from].position;
        const glm::vec3 goes = places[to].position - places[index].position;
        const float comesOn = glm::dot(comes, onward);
        const float goesOn = glm::dot(goes, onward);
        const float length = std::max(glm::length(comes) + glm::length(goes), 0.001f);
        const float across = std::fabs(comesOn + goesOn) / length;
        const float turned = places[index].radius * glm::length(ribbonBesides[to] - ribbonBesides[from]) /
                             std::max(std::fabs(comesOn + goesOn), 0.001f);
        const float seen = std::clamp((across - 0.12f) / 0.22f, 0.0f, 1.0f);
        const float flat = 1.0f - std::clamp((turned - 0.25f) / 0.6f, 0.0f, 1.0f);
        ribbonFades[index] =
            (comesOn * goesOn < 0.0f) ? 0.0f : seen * seen * (3.0f - 2.0f * seen) * flat * flat * (3.0f - 2.0f * flat);
    }
    // Faded whole as far about each fold as the fade is then drawn out over, so
    // none is left in the fold itself, whose edge is a hard line.
    auto over = [&places](size_t index, auto&& take)
    {
        const float reach = 0.5f * std::max(places[index].radius, 0.1f);
        for (int way = -1; way <= 1; way += 2)
        {
            float gone = 0.0f;
            size_t at = index;
            do
            {
                if (way < 0 ? at == 0 : at + 1 >= places.size())
                {
                    break;
                }
                const size_t next = (way < 0) ? at - 1 : at + 1;
                gone += glm::length(places[next].position - places[at].position) + 0.01f;
                at = next;
                take(at);
            } while (gone < reach);
        }
    };
    for (size_t index = 0; index < places.size(); ++index)
    {
        float least = ribbonFades[index];
        over(index, [&](size_t at) { least = std::min(least, ribbonFades[at]); });
        ribbonFadesBefore[index] = least;
    }
    for (size_t index = 0; index < places.size(); ++index)
    {
        float sum = ribbonFadesBefore[index];
        float weights = 1.0f;
        over(index,
             [&](size_t at)
             {
                 sum += ribbonFadesBefore[at];
                 weights += 1.0f;
             });
        ribbonFades[index] = sum / weights;
    }
}

bool SceneRenderer::GatherRibbons(const PuffLight& light)
{
    ribbonDraws.clear();
    ribbonUpload.clear();
    const glm::vec3 forward(-light.view[0][2], -light.view[1][2], -light.view[2][2]);
    bool hasSystem = false;
    int placesDrawn = 0;
    auto systems = scene.GetRegistry().view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.mode != ParticleMode::Ribbon || !system.motion.has_value() || system.particles == nullptr)
        {
            continue;
        }
        hasSystem = true;
        const float rollSpeed = glm::radians(system.motion.value().rollDegrees);
        for (const ParticleRibbon& ribbon : system.particles->ribbons)
        {
            const std::vector<RibbonPlace>& places = ribbon.places;
            if (places.size() < 2)
            {
                continue;
            }
            float depth = 0.0f;
            float covers = 0.0f;
            bool isNear = false;
            bool isAhead = false;
            for (const RibbonPlace& place : places)
            {
                const glm::vec3 toPlace = place.position - light.cameraEye;
                const float along = glm::dot(toPlace, forward);
                depth += along;
                covers = std::max(covers, place.covers);
                isAhead = isAhead || along + place.radius > 0.0f;
                isNear = isNear || system.meshRenderer.drawDistance <= 0.0f ||
                         glm::length(toPlace) < system.meshRenderer.drawDistance + place.radius;
            }
            if (!isNear || !isAhead || covers <= 0.002f)
            {
                continue;
            }
            RibbonDraw draw;
            draw.system = &system;
            draw.start = static_cast<int>(ribbonUpload.size() / kPlaceFloats);
            draw.segments = static_cast<int>(places.size()) - 1;
            draw.depth = depth / static_cast<float>(places.size());
            draw.seed = ribbon.seed;
            StandRibbon(places, light.cameraEye);
            auto write = [&](size_t index, const glm::vec3& position)
            {
                const RibbonPlace& place = places[index];
                const glm::vec3& beside = ribbonBesides[index];
                const float values[kPlaceFloats] = {position.x,
                                                    position.y,
                                                    position.z,
                                                    place.radius,
                                                    place.color.r,
                                                    place.color.g,
                                                    place.color.b,
                                                    place.covers * ribbonFades[index],
                                                    place.metres,
                                                    std::min(place.age / place.life, 1.0f),
                                                    place.age,
                                                    ribbon.rollWay * rollSpeed * place.age,
                                                    place.way.x,
                                                    place.way.y,
                                                    place.way.z,
                                                    place.size,
                                                    beside.x,
                                                    beside.y,
                                                    beside.z,
                                                    0.0f};
                ribbonUpload.insert(ribbonUpload.end(), values, values + kPlaceFloats);
            };
            // One more at either end, as far on as the last step went.
            write(0, 2.0f * places[0].position - places[1].position);
            for (size_t index = 0; index < places.size(); ++index)
            {
                write(index, places[index].position);
            }
            write(places.size() - 1, 2.0f * places.back().position - places[places.size() - 2].position);
            placesDrawn += static_cast<int>(places.size());
            ribbonDraws.push_back(draw);
        }
    }
    LastRasterObjects().ribbons = static_cast<int>(ribbonDraws.size());
    LastRasterObjects().ribbonPlaces = placesDrawn;
    // Its program and its folds made as soon as a scene has a system of them,
    // not at the first dust a run throws.
    return hasSystem && EnsureRibbonProgram() && !ribbonDraws.empty();
}

bool SceneRenderer::EnsureRibbonProgram()
{
    if (ribbonProgram != 0)
    {
        return true;
    }
    if (hasRibbonProgramFailed)
    {
        return false;
    }
    const std::string version = "#version 330 core\n";
    const std::string vertexShader = version + SunShadowMap::ReceiverGlsl() + TerrainShadow::ReceiverGlsl() +
                                     CloudGlsl() + PuffGlsl::CloudLight() + kRibbonVertexShader;
    const std::string fragmentShader = version + ClusteredLampsHeader() + kRibbonFragmentShaderHead +
                                       PuffGlsl::LightUniforms() + DustShadow::ReceiverGlsl() + ToneCurveGlsl::Srgb() +
                                       ToneCurveGlsl::ToneMap() + AerialPerspectiveGlsl::Source() + PuffGlsl::Seen() +
                                       PuffGlsl::Lamps() + kRibbonFragmentShaderMain;
    ribbonProgram = GLProgram::LinkProgram(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/ribbons");
    if (ribbonProgram == 0)
    {
        hasRibbonProgramFailed = true;
        LogService::Log("[SceneRenderer] The ribbons' program did not link; ribbons of dust are not drawn.");
        return false;
    }
    FindPuffLocations(ribbonProgram, ribbonLocations);
    ribbonLook = CameraLooks::Find(ribbonProgram);
    ribbonHazeAndClouds = FindHazeAndClouds(ribbonProgram);
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    glUseProgram(ribbonProgram);
    glUniform1i(ribbonLocations.sceneDepth, PuffGlsl::DepthUnit);
    glUniform1i(ribbonHazeAndClouds.cloudPattern, PuffGlsl::CloudUnit);
    glUniform1i(glGetUniformLocation(ribbonProgram, "u_folds"), PuffGlsl::OwnUnit);
    glUniform1i(glGetUniformLocation(ribbonProgram, "u_cuts"), kCuts);
    glUniform1i(glGetUniformLocation(ribbonProgram, "u_aerialScattering"), AerialPerspectiveGlsl::ScatteringUnit);
    glUniform1i(glGetUniformLocation(ribbonProgram, "u_aerialExtinction"), AerialPerspectiveGlsl::ExtinctionUnit);
    glUseProgram(static_cast<GLuint>(current));

    glGenVertexArrays(1, &ribbonVertexArray);
    glGenBuffers(1, &ribbonBuffer);
    glBindVertexArray(ribbonVertexArray);
    for (int attribute = 0; attribute < kRibbonAttributes; ++attribute)
    {
        glEnableVertexAttribArray(attribute);
        glVertexAttribDivisor(attribute, 1);
    }
    glBindVertexArray(0);

    // The folds: two smooth noises, the billows and a finer noise, each round
    // again past the texture's side.
    std::vector<unsigned char> texels(static_cast<size_t>(kFoldTexels) * kFoldTexels * kFoldTexels * 4);
    size_t written = 0;
    for (int z = 0; z < kFoldTexels; ++z)
    {
        for (int y = 0; y < kFoldTexels; ++y)
        {
            for (int x = 0; x < kFoldTexels; ++x)
            {
                const glm::vec3 at = (glm::vec3(x, y, z) + 0.5f) / static_cast<float>(kFoldTexels);
                const float noises[4] = {FoldNoise(at, 4, 1), FoldNoise(at, 4, 2), Billows(at),
                                         0.65f * FoldNoise(at, 8, 4) + 0.35f * FoldNoise(at, 16, 5)};
                for (float noise : noises)
                {
                    texels[written++] = static_cast<unsigned char>(std::lround(255.0f * noise));
                }
            }
        }
    }
    glGenTextures(1, &ribbonFoldTexture);
    glActiveTexture(GL_TEXTURE0 + PuffGlsl::OwnUnit);
    glBindTexture(GL_TEXTURE_3D, ribbonFoldTexture);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, kFoldTexels, kFoldTexels, kFoldTexels, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 texels.data());
    glGenerateMipmap(GL_TEXTURE_3D);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
    glBindTexture(GL_TEXTURE_3D, 0);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

void SceneRenderer::DrawRibbons(int targetWidth, int targetHeight, const PuffLight& light)
{
    std::stable_sort(ribbonDraws.begin(), ribbonDraws.end(),
                     [](const RibbonDraw& first, const RibbonDraw& second) { return first.depth > second.depth; });
    glBindBuffer(GL_ARRAY_BUFFER, ribbonBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ribbonUpload.size() * sizeof(float)), ribbonUpload.data(),
                 GL_STREAM_DRAW);

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    const GLboolean wasBlending = glIsEnabled(GL_BLEND);
    const GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);

    glUseProgram(ribbonProgram);
    UsePuffLight(ribbonProgram, ribbonLocations, ribbonLook, ribbonHazeAndClouds, light, targetWidth, targetHeight);
    glActiveTexture(GL_TEXTURE0 + PuffGlsl::OwnUnit);
    glBindTexture(GL_TEXTURE_3D, ribbonFoldTexture);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // Into the light, and off the display layer behind it (LightTarget).
    lightTarget.UseLightAndLayer();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(ribbonVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, ribbonBuffer);

    // A draw a ribbon: each segment reads the places from its own on.
    auto set = [this](const char* name, float value)
    {
        glUniform1f(glGetUniformLocation(ribbonProgram, name), value);
    };
    const ParticleSystemComponent* used = nullptr;
    for (const RibbonDraw& draw : ribbonDraws)
    {
        if (draw.system != used)
        {
            used = draw.system;
            const ParticleMotion& motion = used->motion.value();
            set("u_softMetres", used->softMetres);
            set("u_sunGlow", used->sunGlow);
            set("u_dustShade", used->dustShade);
            set("u_nearMetres", used->nearMetres);
            set("u_foldMetres", motion.foldMetres);
            set("u_foldsAcross", motion.foldsAcross);
            set("u_fold", motion.fold);
            set("u_foldEnd", motion.foldEnd);
            set("u_foldSpeed", motion.foldSpeed);
        }
        set("u_seed", draw.seed);
        auto read = [&draw](int attribute, int place, int part)
        {
            const size_t offset =
                static_cast<size_t>(draw.start + place) * kPlaceFloats + static_cast<size_t>(part) * 4;
            glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kPlaceFloats * sizeof(float),
                                  reinterpret_cast<const void*>(offset * sizeof(float)));
        };
        for (int place = 0; place < 4; ++place)
        {
            read(place, place, 0);
        }
        read(4, 1, 1);
        read(5, 2, 1);
        read(6, 1, 2);
        read(7, 2, 2);
        read(8, 1, 3);
        read(9, 2, 3);
        read(10, 1, 4);
        read(11, 2, 4);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 2 * (kCuts + 1), draw.segments);
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    lightTarget.UseLightAlone();
    glActiveTexture(GL_TEXTURE0 + PuffGlsl::OwnUnit);
    glBindTexture(GL_TEXTURE_3D, 0);
    for (int unit : {PuffGlsl::DepthUnit, PuffGlsl::CloudUnit, PuffGlsl::DustShadowUnit})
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

void SceneRenderer::ReleaseRibbons()
{
    if (ribbonProgram != 0)
    {
        GLProgram::ReleaseProgram(ribbonProgram);
        ribbonProgram = 0;
    }
    if (ribbonVertexArray != 0)
    {
        glDeleteVertexArrays(1, &ribbonVertexArray);
        ribbonVertexArray = 0;
    }
    if (ribbonBuffer != 0)
    {
        glDeleteBuffers(1, &ribbonBuffer);
        ribbonBuffer = 0;
    }
    if (ribbonFoldTexture != 0)
    {
        glDeleteTextures(1, &ribbonFoldTexture);
        ribbonFoldTexture = 0;
    }
}
