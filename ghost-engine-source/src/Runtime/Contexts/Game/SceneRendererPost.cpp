#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/SceneSpec.h"
#include "Contexts/Game/SeaSurfGlsl.h"
#include "Contexts/Game/ToneCurveGlsl.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// The frame's last pass (graphics-quality.md M1): the light the frame kept
// (LightTarget) taken through the scene's tone curve and the camera's look
// into the game's target, in either view. Each sample of a pixel goes
// through the curve on its own and the colours are averaged, so an edge
// against something far brighter stays an edge; where nothing is drawn the
// host's background shows; and the display layer, the sprites and texts laid
// down in screen colours, is over all of it.
//
// With it, in the Game view (sands-engine.md E38): the camera's bloom and the
// heat's shimmer near the horizon. The light is resolved into a texture of
// one sample a pixel; the bloom takes from it, at half the size, the light
// of what the screen shows near the top of its range, blurs it down four
// levels and back up, each level added to the one above, and is added to
// the light before the curve, so what is bright blooms by how bright it is
// and not by where the screen clipped it; a pixel the heat shimmers is read
// from that resolved light a little off its place. The lamps' light may bloom
// by itself (EnvironmentSpec's cameraLampBloom): taken out of the rest, held
// to the same most by its brightest channel, so in its own hue, spread down
// more levels, each wider one counting for more, and added to the rest's.
//
// And a UI part's backdrop (game-ui.md M8), as CSS's backdrop-filter blurs
// what is behind an element: the target as it stands when the part is drawn
// is copied the same way, taken down to half its size (a quarter for a wide
// blur) through the bloom's levels, and blurred there by a Gaussian across
// and then down, for the sprite program to lay within the part's shape.
//
// And the heat's mirage (sands-engine.md E43), earlier in the frame, once
// what is opaque is drawn: the picture and its depth copied the same way,
// and the far ground the view grazes written over with what stands over it,
// mirrored.
namespace
{
    // The units the passes read: the copied colour, a bloom level, and the
    // frame's depth (the puffs' copy, E37).
    constexpr int kPostColorUnit = 0;
    constexpr int kPostBloomUnit = 1;
    constexpr int kPostDepthUnit = 2;
    constexpr int kPostGroundUnit = 3;
    // The light's own samples, which the last pass reads.
    constexpr int kPostLightUnit = 4;
    // The sky's cube, and the light the sea takes of the sky (kSeaSkyShader):
    // past the scene's own units, which stay bound through the sea's pass.
    constexpr int kPostSkyUnit = 22;
    constexpr int kPostSeaSkyUnit = 23;
    // The places that light is read at, a pixel for each, and what is read:
    // the sky's light, and what stands there.
    constexpr int kSeaSkyPlaces = 24;
    constexpr int kSeaSkyRows = 2;
    // What is brought into the bloom: a pixel whose luminance, as the screen
    // shows it, reaches past kBloomFrom, all of it at 1.
    constexpr float kBloomFrom = 0.82f;
    // A backdrop's blur, in the picture's pixels, past which it is blurred
    // at a quarter of the picture's size rather than half; and the most taps
    // the Gaussian takes either side, three standard deviations at either.
    constexpr float kBackdropQuarterFrom = 16.0f;
    constexpr int kMostBlurTaps = 24;

    const char* kPostVertexShader = R"GLSL(#version 330 core
// One triangle over the target; the corners are the vertex's number.
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // A level of the bloom from the one above it (or from the picture): a box
    // of four bilinear taps, a texel of the source either way, and for the
    // first only what is bright.
    // The tone curve is put before it (EnsurePostResources): the first level
    // weighs the light by how bright the screen shows it.
    const char* kPostDownShader = R"GLSL(
uniform sampler2D u_source;
uniform vec2 u_sourceTexel;
uniform vec2 u_outputSize;
uniform int u_isFirst;
uniform float u_bloomFrom;
uniform int u_toneMapping;
// The most light a pixel brings into the bloom: a lamp or the sun's disk
// would otherwise spread over the whole picture.
const float kMostBloomLight = 8.0;
// The lamps' light taken apart (cameraLampBloom): how much of it, and whether
// this pass writes it or the rest. A lamp is what is brighter, in its
// brightest channel, than a lit surface is, from the first of these, all of
// it from the second, and has a colour: how far its least channel is under
// its most, from the third of these, all of it from the fourth. A white light
// blooms as ever, having no hue to lose, or a room of them would be veiled;
// and so do the sky's sun and moon.
uniform float u_lampBloom;
uniform int u_writesLamps;
uniform sampler2D u_depth;
uniform float u_depthEmpty;
const float kLampFrom = 3.0;
const float kLampWhole = 6.0;
const float kHueFrom = 0.20;
const float kHueWhole = 0.27;
out vec4 FragColor;

// Whether there is only sky about a place: nine texels round it, so that a
// lamp's edge against the sky is the lamp's.
bool IsOnlySky(vec2 uv)
{
    ivec2 size = textureSize(u_depth, 0);
    ivec2 middle = ivec2(uv * vec2(size));
    for (int down = -1; down <= 1; ++down)
    {
        for (int across = -1; across <= 1; ++across)
        {
            float depth = texelFetch(u_depth, clamp(middle + 2 * ivec2(across, down), ivec2(0), size - 1), 0).r;
            if ((depth - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) < 0.0)
            {
                return false;
            }
        }
    }
    return true;
}

void main()
{
    vec2 uv = gl_FragCoord.xy / u_outputSize;
    vec2 texel = u_sourceTexel;
    vec3 color = 0.25 * (texture(u_source, uv + vec2(-texel.x, -texel.y)).rgb +
                         texture(u_source, uv + vec2(texel.x, -texel.y)).rgb +
                         texture(u_source, uv + vec2(-texel.x, texel.y)).rgb +
                         texture(u_source, uv + vec2(texel.x, texel.y)).rgb);
    if (u_isFirst == 1)
    {
        // What blooms is what the screen shows near the top of its range,
        // as before; what it brings is its light.
        vec3 shown = EncodeSrgb(clamp(ToneMapWith(color, u_toneMapping), 0.0, 1.0));
        float luminance = dot(shown, vec3(0.2126, 0.7152, 0.0722));
        vec3 rest = min(color, vec3(kMostBloomLight)) * smoothstep(u_bloomFrom, 1.0, luminance);
        if (u_lampBloom > 0.0)
        {
            float most = max(color.r, max(color.g, color.b));
            float hue = 1.0 - min(color.r, min(color.g, color.b)) / max(most, 1.0e-4);
            float lamp = u_lampBloom * smoothstep(kLampFrom, kLampWhole, most) * smoothstep(kHueFrom, kHueWhole, hue);
            if (lamp > 0.0 && IsOnlySky(uv))
            {
                lamp = 0.0;
            }
            rest = (u_writesLamps == 1) ? color * (min(1.0, kMostBloomLight / max(most, 1.0e-4)) * lamp)
                                        : rest * (1.0 - lamp);
        }
        color = rest;
    }
    FragColor = vec4(color, 1.0);
}
)GLSL";

    // A level of the bloom spread onto the one above it, added there: a tent
    // of nine taps.
    const char* kPostUpShader = R"GLSL(#version 330 core
uniform sampler2D u_source;
uniform vec2 u_sourceTexel;
uniform vec2 u_outputSize;
// How much the level spread counts for.
uniform float u_weight;
out vec4 FragColor;
void main()
{
    vec2 uv = gl_FragCoord.xy / u_outputSize;
    vec2 x = vec2(u_sourceTexel.x, 0.0);
    vec2 y = vec2(0.0, u_sourceTexel.y);
    vec3 sum = 4.0 * texture(u_source, uv).rgb;
    sum += 2.0 * (texture(u_source, uv + x).rgb + texture(u_source, uv - x).rgb +
                  texture(u_source, uv + y).rgb + texture(u_source, uv - y).rgb);
    sum += texture(u_source, uv + x + y).rgb + texture(u_source, uv + x - y).rgb +
           texture(u_source, uv - x + y).rgb + texture(u_source, uv - x - y).rgb;
    FragColor = vec4(sum / 16.0 * u_weight, 1.0);
}
)GLSL";

    // A level blurred along one axis by a Gaussian of `u_sigma` texels,
    // `u_radius` taps either side of the middle, weighed and summed to 1.
    const char* kPostBlurShader = R"GLSL(#version 330 core
uniform sampler2D u_source;
uniform vec2 u_step;
uniform vec2 u_outputSize;
uniform float u_sigma;
uniform int u_radius;
out vec4 FragColor;
void main()
{
    vec2 uv = gl_FragCoord.xy / u_outputSize;
    vec3 sum = texture(u_source, uv).rgb;
    float total = 1.0;
    float spread = 2.0 * u_sigma * u_sigma;
    for (int tap = 1; tap <= u_radius; ++tap)
    {
        float weight = exp(-float(tap * tap) / spread);
        sum += weight * (texture(u_source, uv + float(tap) * u_step).rgb +
                         texture(u_source, uv - float(tap) * u_step).rgb);
        total += 2.0 * weight;
    }
    FragColor = vec4(sum / total, 1.0);
}
)GLSL";

    // The picture written back: read from a little off its place where the
    // heat shimmers (far ground and the sky just over the horizon, by a slow
    // rising wave), with the bloom added over it.
    // The tone curve and the look are put before it (EnsurePostResources).
    const char* kPostCompositeShader = R"GLSL(
// The light, every sample of it; the same resolved to one sample a pixel,
// which a shimmering pixel is read from off its place; how many samples a
// pixel has; the scene's curve; and the screen's colour where nothing is
// drawn.
uniform sampler2DMS u_light;
uniform int u_samples;
uniform int u_toneMapping;
uniform vec3 u_background;
uniform sampler2D u_color;
uniform sampler2D u_bloom;
uniform sampler2D u_depth;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform vec2 u_targetSize;
uniform int u_hasBloom;
uniform float u_bloomAmount;
uniform int u_hasShimmer;
// How far a pixel is read off its place at most, in pixels; from how far
// the ground shimmers (all of it at twice that); the sine of the height
// over the horizon it fades out by; and the wave's time, in seconds.
uniform float u_shimmerPixels;
uniform float u_shimmerStart;
uniform float u_shimmerSine;
uniform float u_shimmerPhase;
uniform vec2 u_depthTerms;
uniform mat4 u_inverseViewProjection;
// The grain (E66a): its spread in the screen's range (0 for none), a
// grain's size in pixels, and the frame's seed.
uniform float u_grain;
uniform float u_grainPixels;
uniform uint u_grainFrame;
// The ink (E66c): how far a line takes the picture toward its ink (0 for
// none), the line's width in pixels, the distance it is gone by, and a
// crease's share of a silhouette's line.
uniform float u_ink;
uniform float u_inkPixels;
uniform float u_inkReach;
uniform float u_inkCrease;
// The metres within which a crease is not drawn (E70), 0 for none.
uniform float u_inkNear;
// The ground no crease is drawn on (E80): whether there is one, a
// heightfield's samples, where the first stands and how far apart they are,
// how many, and the heights a sample of 0 and of 1 stand at.
uniform int u_hasGround;
uniform sampler2D u_groundSamples;
uniform vec2 u_groundOrigin;
uniform float u_groundSampleMetres;
uniform vec2 u_groundSize;
uniform vec2 u_groundHeights;
out vec4 FragColor;

// One over a pixel's distance, 0 for the sky (which stands at no depth).
// It, unlike the distance, changes evenly across a flat face in the
// picture, so a face's turn is read as a change of its slope.
float InkNearness(ivec2 pixel)
{
    pixel = clamp(pixel, ivec2(0), ivec2(u_targetSize) - 1);
    float depth = texelFetch(u_depth, pixel, 0).r;
    if (((depth) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        return 0.0;
    }
    return max((depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x) / u_depthTerms.y, 0.0);
}

)GLSL"
                                       // Two of them: a compiler's most for one is 16 KB.
                                       R"GLSL(
// Where a pixel stands in the world, by its depth.
vec3 InkPlace(ivec2 pixel)
{
    pixel = clamp(pixel, ivec2(0), ivec2(u_targetSize) - 1);
    float depth = texelFetch(u_depth, pixel, 0).r;
    vec4 place = u_inverseViewProjection * vec4((vec2(pixel) + 0.5) / u_targetSize * 2.0 - 1.0, depth * u_depthScale + 1.0 - u_depthScale, 1.0);
    // Where it stands, not where the world's bend shows it.
    vec3 stands = place.xyz / place.w;
    stands.y += BendDrop(stands.xz);
    return stands;
}

)GLSL"
                                       R"GLSL(
// The waves of colour over the world (ColorWave): how many; each one's middle,
// level, its square's half side and how much richer; and how far out its front
// and its end are, how softly it ends and how near the camera it is not drawn.
uniform int u_colorWaves;
uniform vec4 u_colorWavePlaces[4];
uniform vec4 u_colorWaveFronts[4];

// A colour of the screen's as rich as the waves make it where it stands. Only
// its distance from the grey it is as light as grows, so the picture is no
// lighter and no darker for it; not for a colour that is rich already, and
// never so far that a channel would have to be cut.
vec3 WithColorWaves(vec3 color, ivec2 pixel)
{
    pixel = clamp(pixel, ivec2(0), ivec2(u_targetSize) - 1);
    float depth = texelFetch(u_depth, pixel, 0).r;
    if ((depth - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        return color;
    }
    float metres = u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
    vec2 stands = InkPlace(pixel).xz;
    float richer = 0.0;
    for (int index = 0; index < u_colorWaves; ++index)
    {
        vec4 place = u_colorWavePlaces[index];
        vec4 front = u_colorWaveFronts[index];
        vec2 from = stands - place.xy;
        float outward = length(from);
        float within = 1.0 - smoothstep(place.z - front.z, place.z, max(abs(from.x), abs(from.y)));
        float reached = 1.0 - smoothstep(front.x - front.z, front.x, outward);
        float lives = smoothstep(front.y, max(front.x, front.y + 0.001), outward);
        richer += place.w * within * reached * lives * smoothstep(0.5 * front.w, front.w, metres);
    }
    if (richer <= 0.0)
    {
        return color;
    }
    vec3 light = DecodeSrgb(color);
    float grey = dot(light, kLinearLuminance);
    float most = max(light.r, max(light.g, light.b));
    float least = min(light.r, min(light.g, light.b));
    // A cold grey is left nearly as it is: the sky's light on a stone would be
    // a violet one.
    richer *= 1.0 - 0.75 * smoothstep(-0.02, 0.08, (color.b - color.r) / max(max(color.r, max(color.g, color.b)), 1.0e-3));
    // As far as no channel is cut, and no farther than where the least channel
    // is a tenth of the most, as rich as an orange sand in the sun: past that a
    // warm colour is a neon one. What is richer than that already stays.
    const float kRichest = 0.1;
    float room = min((1.0 - grey) / max(most - grey, 1.0e-5), grey / max(grey - least, 1.0e-5));
    room = min(room, grey * (1.0 - kRichest) / max(grey - least + kRichest * (most - grey), 1.0e-5));
    float grows = min(1.0 + richer, max(room, 1.0));
    return EncodeSrgb(clamp(vec3(grey) + grows * (light - vec3(grey)), 0.0, 1.0));
}

)GLSL"
                                       R"GLSL(
// How far what a pixel shows is ground that lies (E78), 0 to 1: the least
// level of the four faces between it and its neighbours `reach` pixels away
// up, down and aside is within 37 degrees of level, fading out to 42. Sand
// rests at 32 to 35 degrees, so a dune's faces and its brink are ground that
// lies; a wall, a crate's side and the side of a cut in the sand are not.
float InkLies(ivec2 pixel, int reach)
{
    vec3 here = InkPlace(pixel);
    vec3 arms[4] = vec3[](InkPlace(pixel + ivec2(reach, 0)) - here, InkPlace(pixel + ivec2(0, reach)) - here,
                          InkPlace(pixel - ivec2(reach, 0)) - here, InkPlace(pixel - ivec2(0, reach)) - here);
    float leastLevel = 1.0;
    for (int which = 0; which < 4; ++which)
    {
        vec3 across = cross(arms[which], arms[(which + 1) % 4]);
        leastLevel = min(leastLevel, abs(across.y) / max(length(across), 1.0e-12));
    }
    return smoothstep(0.74, 0.80, leastLevel);
}

// How far what a pixel shows is the ground itself (E80), 0 to 1: it stands
// at the height the heightfield's samples have under it, within 12 cm near
// and six thousandths of its distance far off, where the ground is drawn
// in coarser quads that stand a little off the samples; fading out over as
// much again. What stands on the ground is off it but for its foot.
float InkIsGround(ivec2 pixel, float metres)
{
    if (u_hasGround == 0)
    {
        return 0.0;
    }
    vec3 place = InkPlace(pixel);
    vec2 inSamples = (place.xz - u_groundOrigin) / u_groundSampleMetres;
    if (any(lessThan(inSamples, vec2(0.0))) || any(greaterThan(inSamples, u_groundSize - 1.0)))
    {
        return 0.0;
    }
    float height = u_groundHeights.x + u_groundHeights.y * texture(u_groundSamples, (inSamples + 0.5) / u_groundSize).r;
    float within = max(0.12, 0.006 * metres);
    return 1.0 - smoothstep(within, 2.0 * within, abs(place.y - height));
}

// How steeply a pixel's own face runs away from the view, as the share its
// nearness changes by down the whole picture: some 4.5 at twelve degrees from
// edge on and 9 at six, for a 50-degree lens, the same at any size of the
// picture. Along each axis the face is taken on the side the nearness runs
// straight on along, two steps out, so the face a crease's other side
// belongs to does not count.
float InkSteepness(ivec2 pixel, int reach, float nearness)
{
    vec2 slopes = vec2(0.0);
    for (int axis = 0; axis < 2; ++axis)
    {
        ivec2 step = ((axis == 0) ? ivec2(1, 0) : ivec2(0, 1)) * reach;
        float ahead = InkNearness(pixel + step);
        float behind = InkNearness(pixel - step);
        float aheadBend = abs(InkNearness(pixel + 2 * step) - 2.0 * ahead + nearness);
        float behindBend = abs(InkNearness(pixel - 2 * step) - 2.0 * behind + nearness);
        slopes[axis] = (aheadBend < behindBend) ? ahead - nearness : nearness - behind;
    }
    return length(slopes) / nearness / float(reach) * u_targetSize.y;
}

// How much of a line a pixel is, from its neighbours `reach` pixels away
// along four directions: a silhouette where it stands nearer than the line
// through them by a share of its own nearness (the farther side has none:
// it stands farther), a crease where the slope on one side is not the
// other's though neither jumps. `metres` is the pixel's distance.
float InkLine(ivec2 pixel, int reach, out float metres)
{
    float nearness = InkNearness(pixel);
    metres = (nearness > 0.0) ? 1.0 / nearness : 1.0e9;
    if (nearness <= 0.0)
    {
        return 0.0;
    }
    ivec2 directions[4] = ivec2[](ivec2(1, 0), ivec2(0, 1), ivec2(1, 1), ivec2(1, -1));
    float silhouette = 0.0;
    float crease = 0.0;
    for (int which = 0; which < 4; ++which)
    {
        ivec2 step = directions[which] * reach;
        float ahead = InkNearness(pixel + step);
        float behind = InkNearness(pixel - step);
        float bend = (ahead + behind - 2.0 * nearness) / nearness;
        silhouette = max(silhouette, smoothstep(0.03, 0.08, -bend));
        float slopeAhead = ahead - nearness;
        float slopeBehind = nearness - behind;
        float turn = abs(slopeAhead - slopeBehind) / (abs(slopeAhead) + abs(slopeBehind) + 0.001 * nearness);
        float creaseHere = smoothstep(0.35, 0.65, turn) * (1.0 - smoothstep(0.015, 0.03, abs(bend)));
        crease = max(crease, creaseHere);
    }
    // Nor a crease on the side of one that is seen edge on
    // (graphics-quality.md M3): the underside of a roof from its yard read
    // as a crease only where the pixels' edges happened to fall on the crease
    // itself, a dot at every step of a slanted one, beside the unbroken line
    // the wall it meets is given.
    if (u_inkCrease * crease > 0.0)
    {
        crease *= 1.0 - smoothstep(4.5, 9.0, InkSteepness(pixel, reach, nearness));
    }
    // No crease on what is held before the camera (E70), where a cel
    // material is not stepped either: there a crease is every edge of a
    // model's faces. Its outline is kept.
    float creased = (u_inkNear > 0.0) ? smoothstep(u_inkNear, 2.4 * u_inkNear, metres) : 1.0;
    // Nor on ground that lies (E78): a heightfield's faces meet at a brink
    // in the steps of its lattice, a metre or so each, and the line drew
    // every step and its riser, a jagged stair along a dune's ridge. The
    // brink's outline against the sky is a silhouette, and kept. Read at
    // the line's reach and at four times it: a step's riser is a steep
    // face a few pixels wide, which the wider read looks past.
    // And none on the ground itself (E80), known by the heightfield's own
    // samples: the lie's read is thrown where a brink hides a little of the
    // face behind it, and left a dotted line there.
    if (u_inkCrease * crease * creased > 0.0)
    {
        creased *= 1.0 - InkIsGround(pixel, metres);
    }
    if (u_inkCrease * crease * creased > 0.0)
    {
        creased *= 1.0 - max(InkLies(pixel, reach), InkLies(pixel, 4 * reach));
    }
    return max(silhouette, u_inkCrease * crease * creased);
}

// A cell's grain for this frame: four integer hashes of the cell and the
// frame summed, near a normal noise of spread 1.
uint GrainHash(uint value)
{
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return value;
}

float GrainNoise(vec2 cell)
{
    uvec2 place = uvec2(ivec2(cell) + ivec2(32768));
    uint seed = GrainHash(place.x ^ GrainHash(place.y ^ GrainHash(u_grainFrame)));
    float sum = 0.0;
    for (int draw = 0; draw < 4; ++draw)
    {
        seed = GrainHash(seed + uint(draw) * 0x9e3779b9u);
        sum += float(seed >> 8u) / 16777216.0;
    }
    return (sum - 2.0) * 1.7320508;
}

float ShimmerHash(vec2 cell)
{
    return fract(sin(dot(cell, vec2(127.1, 311.7))) * 43758.5453);
}

float ShimmerNoise(vec2 point)
{
    vec2 cell = floor(point);
    vec2 within = point - cell;
    vec2 blend = within * within * (3.0 - 2.0 * within);
    return mix(mix(ShimmerHash(cell), ShimmerHash(cell + vec2(1.0, 0.0)), blend.x),
               mix(ShimmerHash(cell + vec2(0.0, 1.0)), ShimmerHash(cell + vec2(1.0, 1.0)), blend.x), blend.y);
}

// The light as the screen's colours already, with no curve and no look
// (RasterDebug's materialView).
uniform int u_shownAsIs;

// A sample's colour on the screen, and how much of it is covered: its light
// (kept times what covers it, as blending over nothing leaves it) with the
// bloom over it, through the curve, the look and the encoding, and the
// background for the rest of it.
vec4 Shown(vec4 light, vec3 bloom)
{
    float cover = clamp(light.a, 0.0, 1.0);
    vec3 own = (cover > 1.0e-4) ? light.rgb / cover : vec3(0.0);
    vec3 lit = (u_shownAsIs == 1) ? EncodeSrgb(clamp(own, 0.0, 1.0))
                                  : WithLook(EncodeSrgb(clamp(ToneMapWith(own + bloom, u_toneMapping), 0.0, 1.0)));
    return vec4(mix(u_background, lit, cover), cover);
}

void main()
{
    vec2 uv = gl_FragCoord.xy / u_targetSize;
    vec2 offset = vec2(0.0);
    if (u_hasShimmer == 1)
    {
        float depth = texelFetch(u_depth, ivec2(gl_FragCoord.xy), 0).r;
        bool isSky = ((depth) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0;
        float metres = isSky ? 1.0e9 : u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
        vec4 nearPoint = u_inverseViewProjection * vec4(uv * 2.0 - 1.0, -1.0, 1.0);
        vec4 farPoint = u_inverseViewProjection * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
        vec3 direction = BendTrueWay(normalize(farPoint.xyz / farPoint.w - nearPoint.xyz / nearPoint.w));
        // Ground by how far it is, wherever it stands in the picture (a far
        // dune's ridge is well over the horizon); the sky only near the
        // horizon, where hot air lies over the ground.
        float weight = isSky ? 1.0 - smoothstep(0.0, u_shimmerSine, abs(direction.y))
                                      : smoothstep(u_shimmerStart, 2.0 * u_shimmerStart, metres);
        if (weight > 0.0)
        {
            // Heat rises: the wave is finer up the screen than across it,
            // and climbs.
            vec2 wave = vec2(gl_FragCoord.x / 18.0, gl_FragCoord.y / 6.0 - u_shimmerPhase * 3.0);
            vec2 sway = vec2(ShimmerNoise(wave) - 0.5, ShimmerNoise(wave + vec2(37.0, 11.0)) - 0.5);
            offset = weight * u_shimmerPixels * vec2(sway.x, 0.6 * sway.y) / u_targetSize;
        }
    }
    vec3 bloom = (u_hasBloom == 1) ? u_bloomAmount * texture(u_bloom, uv).rgb : vec3(0.0);
    vec4 seen = vec4(0.0);
    if (offset == vec2(0.0))
    {
        // Each sample through the curve on its own, and the colours
        // averaged: an edge of the light's is resolved as the screen sees it.
        // Inside a surface every sample holds the same light, and one trip
        // through the curve serves them all: most of the picture.
        ivec2 place = ivec2(gl_FragCoord.xy);
        vec4 light = texelFetch(u_light, place, 0);
        bool isAlike = true;
        for (int index = 1; index < u_samples; ++index)
        {
            isAlike = isAlike && (texelFetch(u_light, place, index) == light);
        }
        if (isAlike)
        {
            seen = Shown(light, bloom);
        }
        else
        {
            for (int index = 0; index < u_samples; ++index)
            {
                seen += Shown(texelFetch(u_light, place, index), bloom);
            }
            seen /= float(max(u_samples, 1));
        }
    }
    else
    {
        seen = Shown(texture(u_color, uv + offset), bloom);
    }
    vec3 color = seen.rgb;
    if (u_colorWaves > 0)
    {
        color = WithColorWaves(color, ivec2(gl_FragCoord.xy + offset * u_targetSize));
    }
    if (u_ink > 0.0)
    {
        // Read where the picture was read from, so a shimmering edge keeps
        // its line; the width between two whole reaches blended.
        ivec2 pixel = ivec2(gl_FragCoord.xy + offset * u_targetSize);
        float within = fract(u_inkPixels);
        int reach = int(u_inkPixels);
        float metres = 0.0;
        float line = InkLine(pixel, reach, metres);
        if (within > 0.0)
        {
            line = mix(line, InkLine(pixel, reach + 1, metres), within);
        }
        line *= 1.0 - smoothstep(0.5 * u_inkReach, u_inkReach, metres);
        // A dark ink of the picture's own colour: its square, darker and
        // richer in hue.
        vec3 ink = 0.45 * color * color;
        color = mix(color, ink, u_ink * line);
    }
    if (u_grain > 0.0)
    {
        // A grain's noise, smoothly between the cells where a grain is wider
        // than a pixel, brought back to its spread (a blend of four cells
        // narrows it); most in the middle tones.
        vec2 cellPoint = gl_FragCoord.xy / u_grainPixels;
        vec2 cell = floor(cellPoint);
        vec2 within = cellPoint - cell;
        vec2 blend = (u_grainPixels > 1.0) ? within * within * (3.0 - 2.0 * within) : vec2(0.0);
        float noise = mix(mix(GrainNoise(cell), GrainNoise(cell + vec2(1.0, 0.0)), blend.x),
                          mix(GrainNoise(cell + vec2(0.0, 1.0)), GrainNoise(cell + vec2(1.0, 1.0)), blend.x), blend.y);
        float narrowed = length(vec4((1.0 - blend.x) * (1.0 - blend.y), blend.x * (1.0 - blend.y),
                                     (1.0 - blend.x) * blend.y, blend.x * blend.y));
        noise /= max(narrowed, 0.5);
        float luminance = clamp(dot(color, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
        float middle = 1.0 - (2.0 * luminance - 1.0) * (2.0 * luminance - 1.0);
        color += vec3(noise * u_grain * (0.35 + 0.65 * middle));
    }
    // A step of an 8-bit channel of triangular noise, fixed to the pixel, on
    // what the frame lit: a slow gradient (a night's sky, a wall in shade)
    // is then written without the steps eight bits give it. None on the
    // background, which is a colour of the screen already.
    uvec2 at = uvec2(gl_FragCoord.xy);
    uint first = GrainHash(at.x ^ GrainHash(at.y + 0x9e3779b9u));
    uint second = GrainHash(first);
    float step = (float(first >> 8u) + float(second >> 8u)) / 16777216.0 - 1.0;
    color += vec3(seen.a * step / 255.0);
    // Under the display layer, which is over it already where a sprite or a
    // text stands: the blend lays this beneath what the target holds.
    FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
)GLSL";

    // The contact shadows (graphics-quality.md M3). From each pixel's place
    // a short way toward the sun, a few steps through the frame's depth: where
    // something stands in the way, nearer the camera than the ray by less
    // than its own thickness, the pixel is in its shadow, more wholly the
    // nearer the ray met it. What it takes is the sun's share of the pixel's
    // light, the rest of what the fill's share, kept in the light's alpha,
    // leaves, so a pixel already in a cascade's shadow loses nothing more.
    // A face the sun grazes is left alone: a ray along a surface meets the
    // surface. The steps start at one of four places, by a pixel's place in
    // a two by two, so their spacing is not bands, and what each pixel takes
    // is written to a picture of its own, which the pass after blurs: a grain
    // that differed pixel to pixel and was laid on as it came, which this
    // was, stood as a checker of dark pixels wherever some starts met a
    // thing and some did not, the side of a ball's shadow.
    // The light the air between the camera and a pixel sends toward it
    // (graphics-quality.md M4), added onto the light: each lamp's, by the
    // closed form of the inverse square along the ray, and the sun's, scattered
    // forward, by a short march that asks the sun's cascades whether each step
    // is lit. The ray is cut at the view's slices, and a slice takes the lamps
    // its cluster lists for the part of the ray within it, so no lamp is
    // counted twice and none that reaches the ray is missed.
    const char* kAirShader = R"GLSL(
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
uniform sampler2D u_depth;
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform vec2 u_targetSize;
uniform mat4 u_inverseProjection;
uniform mat4 u_inverseView;
uniform vec3 u_eye;
uniform vec3 u_forward;
uniform ivec3 u_clusterGrid;
uniform vec2 u_clusterTile;
uniform vec2 u_clusterDepths;
// How much of the light a metre of the air scatters, the exposure the light
// is drawn at, and whether the lamps' and the sun's are drawn.
uniform float u_scattering;
uniform float u_exposure;
uniform int u_hasLampGlow;
uniform int u_hasSunShafts;
uniform vec3 u_towardSun;
uniform vec3 u_sunLight;
// The sine of the height the haze is drawn up to over the horizon, as the sky
// draws it: the sun's shafts thin out above it as the haze does.
uniform float u_hazeSine;
const int kMostClusterLamps = 128;
const int kShaftSteps = 16;
const float kShaftReach = 150.0;
// How strongly the air throws the sun's light on, toward the camera
// (Henyey-Greenstein), and the most of the ray a lamp's glow is taken over.
const float kForward = 0.6;
const float kFarthest = 2000.0;
out vec4 FragColor;

// What a lamp gives the ray between t0 and t1 (metres along it, the ray a
// unit direction from the eye): its candela over pi times the integral of the
// inverse square, by the arctangent, inside its reach.
vec3 LampGlow(Lamp lamp, vec3 direction, float t0, float t1)
{
    vec3 toLamp = lamp.placeRange.xyz - u_eye;
    float along = dot(toLamp, direction);
    vec3 aside = toLamp - along * direction;
    float apartSquared = dot(aside, aside);
    float reach = lamp.placeRange.w;
    if (apartSquared >= reach * reach)
    {
        return vec3(0.0);
    }
    float halfChord = sqrt(reach * reach - apartSquared);
    float start = max(t0, along - halfChord);
    float end = min(t1, along + halfChord);
    if (end <= start)
    {
        return vec3(0.0);
    }
    float apart = sqrt(max(apartSquared, 0.0025));
    float integral = (atan((end - along) / apart) - atan((start - along) / apart)) / apart;
    // A spot's cone where the ray passes nearest the lamp.
    float cone = 1.0;
    if (lamp.directionCone.w > -1.5)
    {
        vec3 nearest = u_eye + direction * clamp(along, start, end);
        vec3 fromLamp = normalize(nearest - lamp.placeRange.xyz);
        cone = smoothstep(lamp.directionCone.w, max(lamp.extra.x, lamp.directionCone.w + 1e-4),
                          dot(fromLamp, lamp.directionCone.xyz));
    }
    // An isotropic scatter, a quarter of the candela over pi times the
    // integral (the phase's one over four pi).
    return lamp.color.rgb * (0.25 * integral * cone);
}

// Whether the sun reaches a point of the air: the first cascade that holds
// it, one filtered tap.
float SunReaches(vec3 worldPosition)
{
    float viewDepth = dot(worldPosition - u_shadowViewEye, u_shadowViewForward);
    for (int cascade = 0; cascade < u_shadowCascadeCount; ++cascade)
    {
        vec2 sliceDepth = u_shadowSliceDepth[cascade];
        if (viewDepth < sliceDepth.x || viewDepth >= sliceDepth.y)
        {
            continue;
        }
        vec4 lightClip = u_lightViewProjection[cascade] * vec4(worldPosition, 1.0);
        vec3 mapCoordinate = (lightClip.xyz / lightClip.w) * 0.5 + 0.5;
        if (mapCoordinate.z < 1.0 && all(greaterThanEqual(mapCoordinate.xy, vec2(0.0))) &&
            all(lessThanEqual(mapCoordinate.xy, vec2(1.0))))
        {
            return texture(u_shadowMap, vec4(mapCoordinate.xy, float(cascade), mapCoordinate.z));
        }
    }
    return 1.0;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(u_depth, pixel, 0).r;
    bool isEmpty = (depth - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0;
    vec2 uv = gl_FragCoord.xy / u_targetSize;
    vec4 place = u_inverseProjection * vec4(uv * 2.0 - 1.0, isEmpty ? 0.5 : depth * u_depthScale + 1.0 - u_depthScale, 1.0);
    vec3 viewPoint = place.xyz / place.w;
    vec3 worldPoint = (u_inverseView * vec4(viewPoint, 1.0)).xyz;
    vec3 direction = normalize(worldPoint - u_eye);
    float metres = isEmpty ? kFarthest : min(length(worldPoint - u_eye), kFarthest);
    vec3 light = vec3(0.0);

    if (u_hasLampGlow == 1)
    {
        // Each slice the ray crosses before the surface: its part of the ray,
        // and the lamps its cluster lists.
        float cosine = max(dot(direction, u_forward), 0.05);
        ivec2 tile = clamp(ivec2(gl_FragCoord.xy / u_clusterTile), ivec2(0), u_clusterGrid.xy - 1);
        float ratio = u_clusterDepths.y / u_clusterDepths.x;
        for (int slice = 0; slice < u_clusterGrid.z; ++slice)
        {
            float near = (slice == 0) ? 0.0 : u_clusterDepths.x * pow(ratio, float(slice) / float(u_clusterGrid.z));
            float far = u_clusterDepths.x * pow(ratio, float(slice + 1) / float(u_clusterGrid.z));
            float t0 = near / cosine;
            float t1 = min(far / cosine, metres);
            if (t1 <= t0)
            {
                break;
            }
            int cluster = tile.x + u_clusterGrid.x * (tile.y + u_clusterGrid.y * slice);
            int listed = int(min(clusterCounts[cluster], uint(kMostClusterLamps)));
            for (int entry = 0; entry < listed; ++entry)
            {
                light += LampGlow(sceneLamps[clusterLamps[cluster * kMostClusterLamps + entry]], direction, t0, t1);
            }
        }
        light *= u_scattering;
    }

    if (u_hasSunShafts == 1)
    {
        // The sun's light thrown forward by the air, a step lit or not, from
        // a start that differs pixel to pixel so the steps blur into one.
        float reach = min(metres, kShaftReach);
        float step = reach / float(kShaftSteps);
        float start = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
        float lit = 0.0;
        for (int index = 0; index < kShaftSteps; ++index)
        {
            float t = (float(index) + start) * step;
            lit += SunReaches(u_eye + direction * t) * exp(-u_scattering * t);
        }
        float cosine = dot(direction, u_towardSun);
        float denominator = 1.0 + kForward * kForward - 2.0 * kForward * cosine;
        float phase = (1.0 - kForward * kForward) / (12.566371 * denominator * sqrt(denominator));
        // As the sky's haze, all of it at the horizon and below and none a
        // few times its height above.
        float low = 1.0 - smoothstep(0.0, 3.0 * u_hazeSine, max(direction.y, 0.0));
        light += u_sunLight * (u_scattering * phase * lit * step * low);
    }
    FragColor = vec4(light * u_exposure, 0.0);
}
)GLSL";

    const char* kContactShader = R"GLSL(#version 330 core
uniform sampler2D u_depth;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform sampler2D u_light;
uniform vec2 u_targetSize;
uniform mat4 u_projection;
uniform mat4 u_inverseProjection;
// Toward the sun, in the view's own space.
uniform vec3 u_towardSun;
// The share of the sun's light the pixel loses.
out float Taken;
const int kSteps = 12;
// Four starts in an order that repeats every two pixels each way.
const float kOrderOfFour[4] = float[](0.0, 2.0, 3.0, 1.0);
// How far it reaches from the camera, in metres, fading over the last third.
const float kReach = 60.0;
const float kStrength = 0.85;

vec3 PlaceAt(vec2 uv, float depth)
{
    vec4 place = u_inverseProjection * vec4(uv * 2.0 - 1.0, depth * u_depthScale + 1.0 - u_depthScale, 1.0);
    return place.xyz / place.w;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(u_depth, pixel, 0).r;
    if (((depth) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        discard;
    }
    vec2 uv = gl_FragCoord.xy / u_targetSize;
    vec3 place = PlaceAt(uv, depth);
    float metres = -place.z;
    float sunShare = 1.0 - clamp(texelFetch(u_light, pixel, 0).a, 0.0, 1.0);
    // Not on what is held before the camera: there a step of the ray is a
    // pixel wide and its start, which differs pixel to pixel, shows as a
    // grain on a hand or a tool.
    float near = (1.0 - smoothstep(0.66 * kReach, kReach, metres)) * smoothstep(1.0, 2.0, metres);
    if (sunShare * near <= 0.01)
    {
        discard;
    }
    // The surface's own facing, off the depth beside it, turned toward the
    // camera: toward where it is seen from, and not along the camera's axis,
    // which away from the picture's middle is another way. The underside of
    // a canopy at the top of the picture faces the camera and away along
    // the axis; turned by the axis it was taken to face the sun through the
    // cloth, and its rays met the cloth itself, a shadow in streaks.
    vec3 facing = normalize(cross(dFdx(place), dFdy(place)));
    if (dot(facing, place) > 0.0)
    {
        facing = -facing;
    }
    float towardSun = dot(facing, u_towardSun);
    float lit = smoothstep(0.08, 0.3, towardSun);
    if (lit <= 0.0)
    {
        discard;
    }
    // A hand's breadth near by, longer far off, where a pixel is wider.
    float reach = max(0.4, 0.04 * metres);
    float thickness = 0.25 + 0.02 * metres;
    float slack = 0.015 + 0.004 * metres;
    vec3 start = place + facing * slack;
    float offset = (kOrderOfFour[(pixel.x & 1) + 2 * (pixel.y & 1)] + 0.5) / 4.0;
    float shadow = 0.0;
    for (int index = 0; index < kSteps; ++index)
    {
        float along = (float(index) + offset) / float(kSteps);
        vec3 at = start + u_towardSun * (along * reach);
        vec4 clip = u_projection * vec4(at, 1.0);
        vec2 atUv = clip.xy / clip.w * 0.5 + 0.5;
        if (clip.w <= 0.0 || any(lessThan(atUv, vec2(0.0))) || any(greaterThan(atUv, vec2(1.0))))
        {
            break;
        }
        float seenDepth = texelFetch(u_depth, ivec2(atUv * u_targetSize), 0).r;
        if (((seenDepth) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
        {
            continue;
        }
        float nearer = PlaceAt(atUv, seenDepth).z - at.z;
        if (nearer > slack && nearer < thickness)
        {
            shadow = max(shadow, 1.0 - along);
        }
    }
    float taken = kStrength * shadow * lit * near * sunShare;
    if (taken <= 0.002)
    {
        discard;
    }
    Taken = taken;
}
)GLSL";

    // What the contact shadows take, blurred and laid on the light. A tent
    // three pixels wide each way, whose weights over any two pixels in a row
    // sum the same, so the four starts are gone after it; within a surface
    // only, by the depths, and the pixels gathered by their place in the two
    // by two, each place counting alike, so the starts are as well gone
    // beside an edge, where some pixels are left out.
    const char* kContactBlurShader = R"GLSL(#version 330 core
uniform sampler2D u_taken;
uniform sampler2D u_depth;
// The projection's [2][2] and [3][2], which carry a depth back to metres.
uniform vec2 u_depthTerms;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform ivec2 u_size;
out vec4 Factor;

float MetresAt(ivec2 pixel)
{
    return u_depthTerms.y / (texelFetch(u_depth, pixel, 0).r * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float found[9];
    float most = 0.0;
    for (int tap = 0; tap < 9; ++tap)
    {
        ivec2 at = clamp(pixel + ivec2(tap % 3 - 1, tap / 3 - 1), ivec2(0), u_size - 1);
        found[tap] = texelFetch(u_taken, at, 0).r;
        most = max(most, found[tap]);
    }
    if (most <= 0.002)
    {
        discard;
    }
    float metres = MetresAt(pixel);
    float sums[4] = float[](0.0, 0.0, 0.0, 0.0);
    float totals[4] = float[](0.0, 0.0, 0.0, 0.0);
    for (int tap = 0; tap < 9; ++tap)
    {
        ivec2 aside = ivec2(tap % 3 - 1, tap / 3 - 1);
        ivec2 at = clamp(pixel + aside, ivec2(0), u_size - 1);
        float weight = 1.0 - smoothstep(0.03, 0.08, abs(MetresAt(at) - metres) / metres);
        int place = abs(aside.x) + 2 * abs(aside.y);
        sums[place] += weight * found[tap];
        totals[place] += weight;
    }
    float taken = 0.0;
    float places = 0.0;
    for (int place = 0; place < 4; ++place)
    {
        if (totals[place] > 0.01)
        {
            taken += sums[place] / totals[place];
            places += 1.0;
        }
    }
    taken /= max(places, 1.0);
    if (taken <= 0.002)
    {
        discard;
    }
    Factor = vec4(vec3(1.0 - taken), 1.0);
}
)GLSL";

    // Nothing where the frame drew nothing: a triangle over the target at
    // the far plane, which passes the depth test only where the depth is
    // still as it was cleared, writing an alpha of 0 (MarkUncovered).
    const char* kUncoveredVertexShader = R"GLSL(#version 330 core
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    // The far plane: z 1, or 0 reversed (u_depthEmpty in either).
    gl_Position = vec4(corners[gl_VertexID], u_depthEmpty, 1.0);
}
)GLSL";

    const char* kUncoveredFragmentShader = R"GLSL(#version 330 core
out vec4 FragColor;
void main()
{
    FragColor = vec4(0.0);
}
)GLSL";

    // The heat's mirage (E43, drawn anew in E84). Over hot ground the air is
    // thinner the lower it lies, so a ray that comes down to the ground at
    // less than a critical angle is turned back up before it reaches it, and
    // leaves as steeply as it came: far flat ground shows the sky over the
    // horizon, and a far ridge upside down under itself, as a still lake
    // would. How much a pixel mirrors follows how far the ray to it dips
    // under the view's level, against the critical angle (wider and
    // narrower in patches over the world's ground, its edge wavering slowly
    // with the heat), so the mirage lies along the horizon in whole pools
    // that grow toward it. The ground's own slope only shuts it where a far
    // dune's face turns to the view: read off the frame's depth a few
    // pixels up and down, the middle of three columns side by side, over
    // three rows, and shut softly from one and a half times the critical
    // angle to three and a half. E43 turned the ray by that slope, read two
    // pixels apart against the critical angle alone, so the sand's ripples
    // and the depth's steps broke its pools into hard white flecks and
    // strips (the user, 2026-12-02: "çok çirkin ve bozuk"). What it shows is the
    // picture mirrored about the view's level by as much as the ray dips
    // under it, read in five taps up the picture so the mirrored image is
    // soft, each only where what it shows is farther than the ground the
    // ray turned over. Only below the view's level, where rays come down to
    // the ground. Everything else is left as it was drawn.
    const char* kMirageShader = R"GLSL(#version 330 core
uniform sampler2D u_color;
uniform sampler2D u_depth;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform vec2 u_targetSize;
// The projection's depth terms ([2][2], [3][2]) and its lens ([0][0], [1][1]).
uniform vec2 u_depthTerms;
uniform vec2 u_lens;
// The world's up in view space, and the view's place in the world.
uniform vec3 u_up;
uniform mat4 u_viewToWorld;
// The share mirrored at most; the steepest graze turned up, in radians; from
// how far, in metres (all of it at twice that); how wide its patches are, in
// metres (0 for an even layer); its shimmer's time, in seconds; and the
// target's height over 1080, so its shimmer is as wide at any size.
uniform float u_amount;
uniform float u_grazeRadians;
uniform float u_start;
uniform float u_patchMetres;
uniform float u_phase;
uniform float u_pixelScale;
// 1 draws the mirage's parts alone (set_raster_debug's mirageAlone): red
// the share mirrored, green the graze against the steepest turned up (1 at
// it and past it), blue how much of what is mirrored is farther than the
// ground.
uniform int u_showAlone;
out vec4 FragColor;

float MirageHash(vec2 cell)
{
    return fract(sin(dot(cell, vec2(127.1, 311.7))) * 43758.5453);
}

float MirageNoise(vec2 point)
{
    vec2 cell = floor(point);
    vec2 within = point - cell;
    vec2 blend = within * within * (3.0 - 2.0 * within);
    return mix(mix(MirageHash(cell), MirageHash(cell + vec2(1.0, 0.0)), blend.x),
               mix(MirageHash(cell + vec2(0.0, 1.0)), MirageHash(cell + vec2(1.0, 1.0)), blend.x), blend.y);
}

// The point a pixel shows, in view space; false where nothing is drawn.
bool ViewPoint(ivec2 pixel, out vec3 point)
{
    point = vec3(0.0);
    if (pixel.x < 0 || pixel.y < 0 || pixel.x >= int(u_targetSize.x) || pixel.y >= int(u_targetSize.y))
    {
        return false;
    }
    float depth = texelFetch(u_depth, pixel, 0).r;
    if (((depth) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        return false;
    }
    float metres = u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
    vec2 ndc = (vec2(pixel) + 0.5) / u_targetSize * 2.0 - 1.0;
    point = vec3(ndc / u_lens * metres, -metres);
    return true;
}

// The angle between a ray and a line along the ground.
float AngleTo(vec3 ray, vec3 along)
{
    float span = length(along);
    return (span > 1.0e-4) ? asin(clamp(length(cross(ray, along)) / span, 0.0, 1.0)) : -1.0;
}

// How steeply the ray to a pixel's point meets the ground, from the points
// `reach` pixels up the picture and down. Where the two sides step on as far
// as each other, the three lie on one ground, and the line through the outer
// two is taken; where one steps much farther (an edge: the ground behind a
// nearer ridge, or the ridge in front of farther ground), the nearer side
// alone, so an edge neither opens nor shuts a pool. Below 0 where nothing is
// drawn there.
float GrazeAt(ivec2 pixel, int reach)
{
    vec3 point;
    if (!ViewPoint(pixel, point))
    {
        return -1.0;
    }
    vec3 ray = normalize(point);
    vec3 upPoint;
    vec3 downPoint;
    bool hasUp = ViewPoint(pixel + ivec2(0, reach), upPoint);
    bool hasDown = ViewPoint(pixel - ivec2(0, reach), downPoint);
    if (!hasUp && !hasDown)
    {
        return -1.0;
    }
    // How far each side steps from the point, as a ratio of distances.
    float upStep = hasUp ? abs(log(upPoint.z / point.z)) : 1.0e6;
    float downStep = hasDown ? abs(log(point.z / downPoint.z)) : 1.0e6;
    if (hasUp && hasDown && max(upStep, downStep) < 2.0 * min(upStep, downStep) + 0.002)
    {
        return AngleTo(ray, upPoint - downPoint);
    }
    return (upStep < downStep) ? AngleTo(ray, upPoint - point) : AngleTo(ray, point - downPoint);
}

// The middle one of three.
float Middle(float first, float second, float third)
{
    return max(min(first, second), min(max(first, second), third));
}

// How flat the ground at a pixel lies for the layer to turn its ray: 1 on
// ground the ray grazes within one and a half times the critical angle,
// none on a slope that faces the view at three and a half times it (a far
// dune's face), the graze the middle one of three columns side by side, so
// the sand's ripples and the depth's steps do not fleck it.
float FlatAt(ivec2 pixel, int reach)
{
    float centre = GrazeAt(pixel, reach);
    if (centre < 0.0)
    {
        return 0.0;
    }
    float left = GrazeAt(pixel - ivec2(reach, 0), reach);
    float right = GrazeAt(pixel + ivec2(reach, 0), reach);
    float graze = (left < 0.0 || right < 0.0) ? centre : Middle(left, centre, right);
    return 1.0 - smoothstep(1.5 * u_grazeRadians, 3.5 * u_grazeRadians, graze);
}

// The steepest graze turned up at a point: wider where the layer is thicker,
// in patches over the world's ground that stay where they are as the view
// moves, its edge wavering slowly as the heat climbs, in the world too.
float Critical(vec3 point)
{
    vec2 ground = (u_viewToWorld * vec4(point, 1.0)).xz;
    float critical = u_grazeRadians;
    if (u_patchMetres > 0.0)
    {
        vec2 patchPoint = ground / u_patchMetres;
        float heat = 0.65 * MirageNoise(patchPoint) + 0.35 * MirageNoise(2.3 * patchPoint + vec2(17.0, 5.0));
        critical *= mix(0.15, 1.0, smoothstep(0.3, 0.7, heat));
    }
    float waver = MirageNoise(vec2(ground.x / 23.0 + u_phase * 0.07, ground.y / 23.0 - u_phase * 0.05));
    return critical * (0.85 + 0.3 * waver);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec3 point;
    if (!ViewPoint(pixel, point))
    {
        discard;
    }
    float metres = length(point);
    // The way the light truly came, in view space, before the world's bend
    // lowered it in the picture.
    mat3 toWorld = mat3(u_viewToWorld);
    vec3 ray = transpose(toWorld) * BendTrueWay(toWorld * (point / metres));
    float rise = clamp(dot(ray, u_up), -1.0, 1.0);
    // The layer turns up rays that come down to it: what is seen over the
    // view's own level, a ridge's top or a far slope, mirrors nothing.
    float nearness = (u_start > 0.0) ? smoothstep(u_start, 2.0 * u_start, metres) : 1.0;
    if (rise >= 0.0 || nearness <= 0.0)
    {
        if (u_showAlone == 1)
        {
            FragColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        discard;
    }
    vec2 screen = gl_FragCoord.xy / u_pixelScale;

    // How flat the ground lies, over three rows, the middle one weighed
    // most, so a pool's edge on the picture is soft.
    int reach = max(2, int(floor(3.0 * u_pixelScale + 0.5)));
    float flatness = 0.5 * FlatAt(pixel, reach) + 0.25 * FlatAt(pixel + ivec2(0, reach), reach) +
                 0.25 * FlatAt(pixel - ivec2(0, reach), reach);
    // How much the layer turns: all of it where the view dips under its
    // level by less than the critical angle, none from that angle on, so
    // the mirage lies along the horizon and grows toward it, as a lake does.
    float dip = asin(-rise);
    float critical = Critical(point);
    float pool = nearness * flatness * (1.0 - smoothstep(0.35 * critical, critical, dip));

    // Where the mirrored ray is seen: up out of the ground by as much as it
    // came down to it, about the view's level, in the upright plane it
    // travels in; wavering in fine bands that climb.
    float coverage = 0.0;
    vec3 seenColor = vec3(0.0);
    if (pool > 0.002)
    {
        vec3 level = ray - rise * u_up;
        float levelLength = length(level);
        vec3 outward = (levelLength > 1.0e-4) ? (cos(dip) * (level / levelLength) + sin(dip) * u_up) : vec3(0.0);
        outward = transpose(toWorld) * BendSeenWay(toWorld * outward);
        if (outward.z < -1.0e-4)
        {
            vec2 source = (outward.xy * u_lens / -outward.z) * 0.5 + 0.5;
            vec2 wave = vec2(screen.x / 26.0, screen.y / 3.5 - u_phase * 2.2);
            vec2 sway = vec2(MirageNoise(wave) - 0.5, MirageNoise(wave + vec2(23.0, 41.0)) - 0.5);
            vec2 texel = u_pixelScale / u_targetSize;
            source += sway * vec2(1.5, 3.0) * texel;
            // Five taps up the picture, the middle weighed most, each only
            // where what it shows is farther than this ground.
            float weightSum = 0.0;
            for (int tap = -2; tap <= 2; ++tap)
            {
                float weight = 3.0 - abs(float(tap));
                vec2 at = source + vec2(0.5 * float(tap & 1) - 0.25, 1.25 * float(tap)) * texel;
                if (at.x < 0.0 || at.x > 1.0 || at.y < 0.0 || at.y > 1.0)
                {
                    weightSum += weight;
                    continue;
                }
                vec3 seen;
                ivec2 atPixel = clamp(ivec2(at * u_targetSize), ivec2(0), ivec2(u_targetSize) - 1);
                float farEnough = ViewPoint(atPixel, seen) ? smoothstep(0.9, 1.0, seen.z / point.z) : 1.0;
                seenColor += weight * farEnough * texture(u_color, at).rgb;
                coverage += weight * farEnough;
                weightSum += weight;
            }
            seenColor /= max(coverage, 1.0e-4);
            coverage /= weightSum;
        }
    }
    // Faint bands across, as the heat over the ground thins and thickens.
    float bands = 0.85 + 0.15 * MirageNoise(vec2(screen.x / 90.0, screen.y / 1.8 - u_phase * 1.3));
    float share = clamp(pool * coverage * bands * u_amount, 0.0, 1.0);
    if (u_showAlone == 1)
    {
        FragColor = vec4(share, flatness, coverage, 1.0);
        return;
    }
    if (share <= 0.002)
    {
        discard;
    }
    vec3 groundColor = texelFetch(u_color, pixel, 0).rgb;
    // Seen through the hot air, the mirrored picture is a little paler.
    float seenLight = dot(seenColor, vec3(0.2126, 0.7152, 0.0722));
    seenColor = mix(seenColor, vec3(seenLight), 0.15);
    FragColor = vec4(mix(groundColor, seenColor, share), 1.0);
}
)GLSL";

    // The sky's light the whole water takes, read off the frame before the sea
    // is drawn, into a picture with a pixel for each place it is read at: 8
    // along the frame's top and 16 just over the horizon. A pixel holds the
    // light there and how much it counts beside its row's others. What stands
    // before the sky at a place is looked past, to the sky round it. Taken as
    // it stood there, a balloon or a sail that came to the frame's edge was the
    // sky, and the whole sea flashed its colour. The pixel over it holds what
    // stands at the place, be it the sky or not.
    const char* kSeaSkyShader = R"GLSL(#version 330 core
uniform sampler2D u_color;
uniform sampler2D u_depth;
uniform samplerCube u_sky;
uniform int u_hasSky;
uniform float u_exposure;
uniform float u_depthEmpty;
uniform vec2 u_targetSize;
uniform vec2 u_lens;
uniform mat4 u_viewToWorld;
uniform vec3 u_sunDirection;
out vec4 FragColor;

const float TOP = 0.975;
// How many looks go out from a covered place to each side, how much farther
// along its row than up and down, the sky's light being more alike there, and
// what the sky's own cube weighs beside them: as much as all of them past an
// edge a tenth of the picture's height away.
const int LOOKS = 64;
const float ALONG = 3.0;
const float CUBE_WEIGHT = 2.2;

// The way out of the eye through a place of the picture, in the world.
vec3 WayThrough(vec2 place)
{
    return normalize(mat3(u_viewToWorld) * vec3((place * 2.0 - 1.0) / u_lens, -1.0));
}

bool IsEmpty(ivec2 pixel)
{
    return (texelFetch(u_depth, pixel, 0).r - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0;
}

// Where the way so many radians over the horizon is in a column of the
// picture, up from its bottom: past 1 with the horizon over the picture's
// top, under 0 with it under its bottom.
float HorizonIn(float across, float radiansOver)
{
    vec3 up = vec3(u_viewToWorld[0][1], max(u_viewToWorld[1][1], 1.0e-3), u_viewToWorld[2][1]);
    float side = (across * 2.0 - 1.0) / u_lens.x;
    float height = (up.z - up.x * side) / up.y;
    height += radiansOver * sqrt(side * side + height * height + 1.0) / up.y;
    return height * u_lens.y * 0.5 + 0.5;
}

// The sky's light at a place of the picture, false where something stands
// there, the sun's disk (half a degree across) among it, and under the
// horizon, where what is empty is no sky and is dark. All of a small cross
// round the place has to be empty: a pixel on a lamp's edge is empty by its
// depth and holds the lamp's light. A place far brighter than all the
// cross's ends is a star's, and is held to what is round it.
bool SkyAt(vec2 place, out vec3 light)
{
    ivec2 pixel = clamp(ivec2(place * u_targetSize), ivec2(3), ivec2(u_targetSize) - 4);
    light = vec3(0.0);
    if (place.y < HorizonIn(place.x, 0.004) || !IsEmpty(pixel) ||
        dot(WayThrough(place), u_sunDirection) > 0.99995)
    {
        return false;
    }
    const ivec2 arms[4] = ivec2[](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
    vec3 brightest = vec3(0.0);
    int open = 0;
    for (int arm = 0; arm < 4; arm++)
    {
        brightest = max(brightest, texelFetch(u_color, pixel + 3 * arms[arm], 0).rgb);
        open += (IsEmpty(pixel + arms[arm]) ? 1 : 0) + (IsEmpty(pixel + 3 * arms[arm]) ? 1 : 0);
    }
    light = min(texelFetch(u_color, pixel, 0).rgb, 1.25 * brightest);
    return open == 8;
}

// What the sky's cube (UpdateSkyCube) holds toward a way, as the picture takes
// light: the sky without its clouds, its stars and its sun's disk. No lower
// than one of its texels over the horizon, where they go over to the ground;
// and never none, for the picture's light is told by it.
vec3 CubeAt(vec3 way)
{
    vec3 light = textureLod(u_sky, vec3(way.x, max(way.y, 0.04), way.z), 0.0).rgb;
    return max(light * u_exposure, vec3(1.0e-6));
}

// How high in the picture a row runs at a place across it: along the top, or
// just over the horizon.
float RowAt(float across, bool isTop)
{
    return isTop ? TOP : clamp(HorizonIn(across, 0.02), 0.001, TOP);
}

// Adds a look at the sky to a sum of them: how far the picture is off the
// sky's cube there, its clouds, or the light itself where the sky has none.
void Look(vec2 place, float weight, inout vec4 sum)
{
    vec3 light;
    bool isInPicture = place.x > 0.0 && place.x < 1.0 && place.y > 0.0 && place.y < 1.0;
    if (isInPicture && SkyAt(place, light))
    {
        vec3 seen = (u_hasSky == 0) ? light : light / CubeAt(WayThrough(place));
        sum += vec4(seen, 1.0) * weight;
    }
}

// The sky's light in a row at a place across it, and how much it counts.
vec4 SkyIn(float across, bool isTop)
{
    vec2 place = vec2(across, RowAt(across, isTop));
    vec3 light;
    if (SkyAt(place, light))
    {
        return vec4(light, 1.0);
    }
    // Looks along the row and up and down from it, close by the place and then
    // ever wider apart, each worth less the farther it is, and at other
    // distances from every place of the row: a thing's edge goes over them one
    // by one, be it straight along the whole row, and the light goes on with it
    // and does not jump.
    float first = 0.1 + 0.9 * fract(4.944 * across);
    vec4 sum = vec4(0.0);
    for (int look = 0; look < LOOKS; look++)
    {
        float reach = (float(look) + first) / float(LOOKS);
        float away = reach * reach;
        float aside = ALONG * away * u_lens.x / u_lens.y;
        float weight = 1.0 / (away * float(LOOKS));
        Look(vec2(across - aside, RowAt(across - aside, isTop)), weight, sum);
        Look(vec2(across + aside, RowAt(across + aside, isTop)), weight, sum);
        Look(vec2(across, place.y + away), weight, sum);
        Look(vec2(across, place.y - away), weight, sum);
    }
    // A sky with no cube: the light round the place, counting by how much sky
    // there is.
    if (u_hasSky == 0)
    {
        return sum / (sum.a + CUBE_WEIGHT);
    }
    // With the horizon over the picture its top is water too, and stands for
    // the sky that water mirrors; the horizon's own row is the sky at it still.
    vec3 way = WayThrough(place);
    way.y = isTop ? abs(way.y) : way.y;
    return vec4(CubeAt(way) * (sum.rgb + CUBE_WEIGHT) / (sum.a + CUBE_WEIGHT), 1.0);
}

void main()
{
    int place = int(gl_FragCoord.x);
    bool isTop = place < 8;
    float across = isTop ? 0.06 + 0.125 * float(place) : 0.03 + 0.06 * float(place - 8);
    FragColor = (gl_FragCoord.y < 1.0) ? SkyIn(across, isTop) : texture(u_color, vec2(across, RowAt(across, isTop)));
}
)GLSL";

    // The sea's triangle, and the light of the sky at the picture's top and
    // over the horizon (kSeaSkyShader), the horizon's no brighter than the
    // water shows any light of the sky.
    const char* kSeaVertexShader = R"GLSL(#version 330 core
uniform sampler2D u_seaSky;
flat out vec3 v_skyTop;
flat out vec3 v_skyHorizon;
flat out vec3 v_brightest;

// A row's light, the mean of its places, none brighter than `most`. With
// hardly any sky in a picture whose sky has no cube it goes over to what
// stands in the row, all there is for the water to mirror.
vec3 LightOf(int first, int end, vec3 most)
{
    vec4 sky = vec4(0.0);
    vec3 standing = vec3(0.0);
    for (int place = first; place < end; place++)
    {
        vec4 light = texelFetch(u_seaSky, ivec2(place, 0), 0);
        sky += vec4(min(light.rgb, most * light.a), light.a);
        standing += min(texelFetch(u_seaSky, ivec2(place, 1), 0).rgb, most);
    }
    float count = float(end - first);
    return mix(standing / count, sky.rgb / max(sky.a, 1.0e-6), smoothstep(0.0, 0.02, sky.a / count));
}

void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
    v_skyTop = LightOf(0, 8, vec3(1.0e6));
    v_brightest = 1.6 * v_skyTop + vec3(0.05);
    v_skyHorizon = LightOf(8, 24, v_brightest);
}
)GLSL";

    // The sea (E90 b). A pixel's ray from the eye meets the sea's level (a
    // plane without end) at `t`; where the frame's depth holds ground nearer
    // than that, or the eye is under the level, or the ray looks up, the
    // pixel is left as it was drawn. Otherwise it is water: what the frame
    // drew there (the seabed) seen through as much water as the ray goes
    // through to it, toward the deep's colour; the sky and what stands round
    // reflected (read off the frame where the reflected ray is in the
    // picture, its top row past it), by Schlick's Fresnel; the sun's glitter;
    // foam where the seabed is within the foam's depth, or the surf that washes
    // up the shore and the sand over the level it reaches (SeaSurfGlsl.h); the
    // haze over it all as far as the water is, toward the frame's colour at the horizon.
    // The water's colours are shares of the light of the sky over the
    // horizon, read off the frame, so they darken with it. Its depth is
    // written, so what is seen through after it is hidden behind it.
    const char* kSeaShader = R"GLSL(#version 330 core
uniform sampler2D u_color;
uniform sampler2D u_depth;
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform vec2 u_targetSize;
uniform vec2 u_depthTerms;
uniform vec2 u_lens;
uniform mat4 u_viewToWorld;
uniform mat4 u_worldToClip;
uniform vec3 u_sunDirection;
uniform vec3 u_deep;
uniform vec3 u_shallow;
uniform float u_clearMetres;
uniform float u_foamMetres;
uniform float u_waveMetres;
uniform float u_bedShare;
uniform float u_glitter;
uniform float u_reflection;
uniform float u_glints;
uniform float u_exposure;
uniform vec3 u_levelLight;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
flat in vec3 v_skyTop;
flat in vec3 v_skyHorizon;
flat in vec3 v_brightest;
out vec4 FragColor;

// The waves' slope at a point of the surface along x and z: four trains of
// waves from the sea's wind, crossing, their lengths about `u_waveMetres`,
// each moving at its own speed; `fade` (0 to 1) calms them where they are
// too small to see, and each alone where its own are (`pixelMetres` a pixel
// across). No train runs on in straight, even lines: each is bent and comes
// and goes over the water by a slow noise of its own, so they cross in no grid.
vec2 SeaSlope(vec2 place, float fade, float pixelMetres)
{
    vec2 slope = vec2(0.0);
    const vec2 ways[4] = vec2[](vec2(0.94, 0.34), vec2(0.62, -0.78), vec2(-0.27, 0.96), vec2(0.99, -0.12));
    const float lengths[4] = float[](1.0, 0.63, 0.41, 0.27);
    for (int train = 0; train < 4; train++)
    {
        float waveLength = u_waveMetres * lengths[train];
        float number = 6.2831853 / waveLength;
        float speed = sqrt(9.81 / number);
        float steepness = 0.12 * (1.0 - 0.6 * fade * float(train) / 3.0);
        vec2 slow = place / (4.5 * waveLength) + vec2(13.7, 5.3) * float(train) + u_phase * vec2(0.021, -0.013);
        float swell = SeaNoise(slow);
        steepness *= 1.7 * smoothstep(0.38, 0.8, swell) * (1.0 - smoothstep(0.1, 0.35, pixelMetres / waveLength));
        float along = dot(place, ways[train]) * number - speed * number * u_phase + 1.7 * float(train) +
                      7.0 * SeaNoise(0.7 * slow + 31.0);
        slope += ways[train] * steepness * cos(along);
    }
    // And a fine roughness that breaks the trains' lines.
    vec2 fine = place / (0.35 * u_waveMetres) + vec2(u_phase * 0.31, -u_phase * 0.23);
    slope += 0.08 * vec2(SeaNoise(fine) - 0.5, SeaNoise(fine + vec2(19.0, 7.0)) - 0.5);
    return slope * (1.0 - fade);
}

// The world point a pixel's depth holds, its distance along `ray` from the
// eye; false where nothing is drawn.
bool GroundAlong(ivec2 pixel, vec3 viewRay, out float distanceAlong)
{
    distanceAlong = 1.0e9;
    float depth = texelFetch(u_depth, pixel, 0).r;
    if (((depth) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        return false;
    }
    float metres = u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
    distanceAlong = metres / max(-viewRay.z, 1.0e-6);
    return true;
}

// Where a way out of the eye is in the picture, 0 to 1, not held inside it
// (behind the eye, far over the top).
vec2 PlaceToward(vec3 eye, vec3 way)
{
    way = BendSeenWay(way);
    vec4 clip = u_worldToClip * vec4(eye + way * 1.0e4, 1.0);
    if (clip.w <= 1.0e-4)
    {
        return vec2(0.5, 9.0);
    }
    return clip.xy / clip.w * 0.5 + 0.5;
}

// The frame's colour about a place, over a spread, wider across than up,
// each tap no brighter than `brightest` (the sun's disk is the glitter's,
// not a reflection read off the frame): where the spread nears the
// picture's top, going over to the sky's colour there before any tap reaches
// it, so no column of the water reads its own column of the sky.
vec3 SpreadAt(vec2 centre, vec2 spread, vec3 brightest)
{
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    // Eleven taps, all moved by a pixel's own share of a tap's spacing, so
    // where one tap meets a cloud's edge and its neighbour does not, the
    // water shows a fine grain and not a band.
    float jitter = SeaHash(gl_FragCoord.xy) - 0.5;
    for (int tap = 0; tap < 11; tap++)
    {
        float across = (float(tap) + jitter - 5.0) / 5.0;
        float up = (float((tap * 7) % 11) + jitter - 5.0) / 5.0;
        float weight = 1.0 - 0.5 * min(abs(across), 1.0);
        vec2 at = clamp(centre + vec2(across * spread.x, up * spread.y), vec2(0.001), vec2(0.999));
        sum += weight * min(texture(u_color, at).rgb, brightest);
        weights += weight;
    }
    vec3 seen = sum / weights;
    float over = smoothstep(0.8, 0.95, centre.y + spread.y);
    return mix(seen, min(v_skyTop, brightest), over);
}

// What rough water reflects toward a way: the picture there read over a
// spread, wider across than up, the wider the rougher (`rough`, 0 to 1), as
// waves too small to see turn the ray every way about it.
vec3 ReflectedToward(vec3 eye, vec3 way, float rough, vec3 brightest)
{
    return SpreadAt(PlaceToward(eye, way), vec2(0.006 + 0.06 * rough, 0.004 + 0.09 * rough), brightest);
}

// The light the sky gives over the horizon, the water's colours its shares:
// the whole horizon's for the most, so a cloud by it does not stripe the sea,
// and a little of what is over the pixel's own.
vec3 HorizonSky(vec3 eye, vec3 ray)
{
    vec2 horizonPlace = PlaceToward(eye, normalize(vec3(ray.x, 0.02, ray.z)));
    return mix(v_skyHorizon, SpreadAt(horizonPlace, vec2(0.15, 0.004), v_brightest), 0.3);
}

// Light through as much air as lies before a point: the haze, or, where the
// scene names it, the one air (E89) in its place, toward the very light the
// sand before it pales to (AirLight, the painted sky's at its horizon).
// `horizonSky` is no such light where the world is bent: it is read over the
// horizon as it truly lies, some degrees over the skyline that is seen, where
// the sky is blue already, and a sea gone over to it stood along the skyline as
// a hard blue band between a pale shore and a pale sky.
// Near the horizon the sea goes over to the sky's colour there, so the two
// meet in a line of haze and not an edge (`graze`).
vec3 SeaThroughAir(vec3 light, vec3 eye, vec3 point, vec3 horizonSky, float graze)
{
    vec3 way = point - eye;
    // The mist's light and the air's are the scene's, the picture's so much
    // of them.
    float exposure = max(u_exposure, 1.0e-6);
    // The low mist lies over the water as over the beach beside it.
    if (u_hasMist == 1)
    {
        light = exposure * ThroughMist(light / exposure, MistTaken(eye, point));
    }
    if (u_hasAir == 1)
    {
        return exposure * ThroughAir(light / exposure, normalize(way), max(AirTaken(eye, point), 0.5 * graze));
    }
    float hazed = u_hazeAmount * (1.0 - exp(-max(length(way) - u_hazeStart, 0.0) / u_hazeDistance));
    return mix(light, horizonSky, max(hazed, 0.5 * graze));
}

// The foam's light: white, its thin edges the cooler, lit as the level sand
// beside it is, so by night it is the paler of the two as by day, and never
// dimmer than the sky over the horizon, which a low sun leaves the brighter.
vec3 FoamLight(float white, vec3 horizonSky)
{
    vec3 light = max(u_levelLight, vec3(dot(horizonSky, vec3(0.2126, 0.7152, 0.0722))));
    return vec3(0.92, 0.93, 0.92) * mix(vec3(0.84, 0.93, 0.96), vec3(1.0), white) * white * light;
}

// How light the water's own colours are: as the sky over the horizon, and by
// night, when that is all but black, as what is lit beside it.
float WaterLight(vec3 horizonSky)
{
    const vec3 luminance = vec3(0.2126, 0.7152, 0.0722);
    return max(dot(horizonSky, luminance), 0.5 * dot(u_levelLight, luminance));
}

// How much of the shore a pixel spans out from its edge (x) and along it (y),
// in metres, `metres` off along `ray`.
vec2 ShoreSpan(vec3 ray, float metres, vec2 outward)
{
    float wide = metres / (u_lens.y * 0.5 * u_targetSize.y);
    float deep = wide / max(-ray.y, 0.02);
    vec2 way = ray.xz / max(length(ray.xz), 1.0e-6);
    return vec2(max(wide, deep * abs(dot(way, outward))),
                max(wide, deep * abs(dot(way, vec2(-outward.y, outward.x)))));
}

// Wet sand, of the sand as it was drawn.
const vec3 kWetSand = vec3(0.8, 0.74, 0.72);

// The sand over the water's level that the surf washes up: drawn on it where
// it lies, at its own depth. Discards where none does, and what stands there.
void WashSand(ivec2 pixel, vec3 eye, vec3 seenWay, float seenAlong)
{
    vec3 point = eye + seenWay * seenAlong;
    point.y += BendDrop(point.xz);
    float offShore;
    vec2 edge;
    float ground;
    if (point.y > u_level + 1.6 * u_surfMetres * u_heightfieldBeyond.z ||
        !SurfShoreAt(point.xz, offShore, edge, ground) || offShore < -1.6 * u_surfMetres ||
        abs(point.y - ground) > 0.08 + 0.01 * seenAlong)
    {
        discard;
    }
    vec3 way = point - eye;
    float metres = length(way);
    way /= metres;
    vec2 outward = normalize(edge - HeightfieldSideOf(edge));
    vec2 span = ShoreSpan(way, metres, outward);
    vec4 surf = SurfAt(offShore, edge, point.xz, span.x, span.y);
    if (max(max(surf.x, surf.z), surf.w) < 0.003)
    {
        discard;
    }
    vec3 horizonSky = HorizonSky(eye, way);
    float skyLight = WaterLight(horizonSky);
    vec3 sand = texelFetch(u_color, pixel, 0).rgb;
    vec3 wet = sand * kWetSand;
    vec3 under = mix(wet, u_shallow * skyLight, 0.12);
    sand *= 1.0 - 0.2 * surf.w;
    sand = mix(sand, mix(wet, under, smoothstep(0.45, 1.0, surf.z)), surf.z);
    sand = mix(sand, SeaThroughAir(FoamLight(surf.y, horizonSky), eye, point, horizonSky, 0.0), surf.x);
    FragColor = vec4(sand, 1.0);
    gl_FragDepth = texelFetch(u_depth, pixel, 0).r;
}

)GLSL"
        // A literal of its own: MSVC takes at most 16 KB in one.
        R"GLSL(void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 ndc = (vec2(pixel) + 0.5) / u_targetSize * 2.0 - 1.0;
    vec3 viewRay = normalize(vec3(ndc / u_lens, -1.0));
    vec3 eye = u_viewToWorld[3].xyz;
    vec3 ray = normalize(mat3(u_viewToWorld) * viewRay);
    vec3 seenWay = ray;
    // How far out the ray meets the sea: the level, or, with the world bent,
    // where the level is as much lower as the ray is there. In the picture it
    // is met at `seenAlong`, and the light came along `ray` to it.
    float flatLength = max(length(ray.xz), 1.0e-6);
    float falls = ray.y / flatLength;
    if (eye.y <= u_level || falls >= -u_bend.z - 1.0e-5)
    {
        discard;
    }
    float over = eye.y - u_level;
    float seenAlong = -over / ray.y;
    float t = seenAlong;
    if (u_bend.z > 0.0)
    {
        // over + slope * (sqrt(out^2 + metres^2) - metres) = -falls * out.
        float kept = u_bend.z * u_bend.w - over;
        float square = falls * falls - u_bend.z * u_bend.z;
        float root = max(falls * falls * kept * kept - square * (kept * kept - u_bend.z * u_bend.z * u_bend.w * u_bend.w), 0.0);
        float outward = max((falls * kept + sqrt(root)) / square, 0.0);
        seenAlong = outward / flatLength;
        ray = vec3(ray.xz / flatLength * outward, -over).xzy;
        t = length(ray);
        ray /= t;
    }
    float groundAlong;
    bool hasGround = GroundAlong(pixel, viewRay, groundAlong);
    if (hasGround && groundAlong <= seenAlong)
    {
        if (u_surfMetres <= 0.0)
        {
            discard;
        }
        WashSand(pixel, eye, seenWay, groundAlong);
        return;
    }
    vec3 surface = eye + ray * t;
    // The waves calm out where a wave is under a couple of pixels.
    float pixelMetres = t / (u_lens.y * 0.5 * u_targetSize.y) / max(-ray.y, 0.02);
    float fade = smoothstep(0.08, 0.5, pixelMetres / u_waveMetres);
    vec2 slope = SeaSlope(surface.xz, fade, pixelMetres);
    vec3 normal = normalize(vec3(-slope.x, 1.0, -slope.y));
    vec3 horizonSky = HorizonSky(eye, ray);
    float skyLight = WaterLight(horizonSky);
    // Seen through: the seabed the frame drew, through as much water as the
    // ray goes, toward the deep, tinted by the shallow's colour first.
    vec3 seabed = texelFetch(u_color, pixel, 0).rgb;
    float through = hasGround ? groundAlong - seenAlong : 1.0e9;
    float kept = exp(-through * 1.1 / u_clearMetres);
    vec3 deep = u_deep * skyLight;
    float tint = 1.0 - u_bedShare;
    // By a shore with surf the water is clear at its edge, over wet sand, and
    // takes its own colour within half a metre of depth.
    float offShore = 1.0e9;
    vec2 edge = surface.xz;
    float ground;
    bool hasShore = SurfShoreAt(surface.xz, offShore, edge, ground);
    if (hasShore)
    {
        tint = mix(0.12, tint, smoothstep(0.0, 0.45, u_level - ground));
        seabed *= kWetSand;
    }
    vec3 shallow = mix(seabed, u_shallow * skyLight, tint);
    vec3 body = mix(deep, shallow, kept);
    // Reflected, by Schlick's Fresnel.
    vec3 reflected = reflect(ray, normal);
    // Far off, where its waves are under a pixel, the water is as rough on
    // the mean: it reflects the sky its slopes turn the ray up to, bluer
    // than the horizon's, and less of it than a mirror would.
    reflected.y += 0.15 * fade;
    reflected.y = max(reflected.y, 0.03);
    float facing = max(clamp(dot(-ray, normal), 0.0, 1.0), 0.18 * fade);
    float fresnel = u_reflection * (0.02 + 0.98 * pow(1.0 - facing, 5.0));
    vec3 mirrored = ReflectedToward(eye, normalize(reflected), fade, v_brightest);
    vec3 water = mix(body, mirrored, fresnel);
    // The sun's glitter, while it is up.
    // Near, off each wave's own slope; far off, where the waves are under a
    // pixel, as a path under the sun as wide as their slopes turn the
    // reflection (a fifteenth of a radian), broken into glints.
    float sunUp = smoothstep(-0.02, 0.06, u_sunDirection.y);
    vec3 sun = normalize(u_sunDirection);
    float glint = pow(max(dot(normalize(reflect(ray, normal)), sun), 0.0), 600.0);
    vec3 level = reflect(ray, vec3(0.0, 1.0, 0.0));
    float offSun = acos(clamp(dot(level, sun), -1.0, 1.0));
    float sparkle = smoothstep(0.55, 0.9, SeaNoise(surface.xz / (0.5 * u_waveMetres) + vec2(u_phase * 0.7, -u_phase * 0.5)));
    float path = exp(-offSun * offSun / (2.0 * 0.065 * 0.065)) * mix(0.35, 1.0, sparkle);
    float shine = mix(glint, 0.5 * path, fade);
    water += sunUp * shine * u_glitter * skyLight * vec3(1.0, 0.95, 0.85);
    // Glints that wander it, while the sun is up.
    if (u_glints > 0.0 && sunUp > 0.0)
    {
        vec2 outward = ray.xz / max(length(ray.xz), 1.0e-6);
        float wide = t / (u_lens.y * 0.5 * u_targetSize.y);
        float glints = SurfGlints(surface.xz, outward, vec2(-outward.y, outward.x), t, wide, max(-ray.y, 0.02));
        water += sunUp * u_glints * glints * skyLight * vec3(1.0, 0.97, 0.9);
    }
    // The surf along the shore; or, with none, foam where the seabed lies
    // within the foam's depth under the surface: a line along the beach,
    // broken and moving.
    if (hasShore)
    {
        if (offShore < 12.0 * u_surfMetres)
        {
            vec2 span = ShoreSpan(ray, t, normalize(edge - HeightfieldSideOf(edge)));
            vec4 surf = SurfAt(offShore, edge, surface.xz, span.x, span.y);
            water = mix(water, FoamLight(surf.y, horizonSky), surf.x);
        }
    }
    else if (hasGround && u_foamMetres > 0.0)
    {
        float under = through * -ray.y;
        float edge = 1.0 - smoothstep(0.0, u_foamMetres, under);
        vec2 drift = surface.xz / 1.6 + vec2(u_phase * 0.4, u_phase * 0.25);
        float broken = smoothstep(0.35, 0.75, SeaNoise(drift) * 0.7 + SeaNoise(drift * 3.1) * 0.3);
        float foam = edge * mix(0.55, 1.0, broken) * (0.75 + 0.25 * sin(u_phase * 0.9 - under * 6.0));
        water = mix(water, vec3(0.95, 0.96, 0.94) * skyLight * 1.4, clamp(foam, 0.0, 1.0));
    }
    float graze = 1.0 - smoothstep(0.0, 0.012, -ray.y);
    water = SeaThroughAir(water, eye, surface, horizonSky, graze);
    FragColor = vec4(water, 1.0);
    // Its depth, held inside the depth's range.
    float viewMetres = seenAlong * -viewRay.z;
    float ndcDepth = u_depthTerms.y / viewMetres - u_depthTerms.x;
    float depth = (ndcDepth - 1.0 + u_depthScale) / u_depthScale;
    gl_FragDepth = clamp(depth, 0.0, 1.0);
}
)GLSL";

    GLuint MakeLevel(GLenum internalFormat, int width, int height, GLuint& outFramebuffer)
    {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, GL_RGBA,
                     (internalFormat == GL_RGBA16F) ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &outFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, outFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        return texture;
    }
}

bool SceneRenderer::EnsurePostResources(int targetWidth, int targetHeight)
{
    if (hasPostProgramsFailed)
    {
        return false;
    }
    if (postCompositeProgram == 0)
    {
        const std::string toneCurve =
            std::string("#version 330 core\n") + ToneCurveGlsl::Srgb() + ToneCurveGlsl::ToneMap();
        const std::string downShader = toneCurve + kPostDownShader;
        const std::string compositeShader = toneCurve + WorldBendGlsl::Source() + kPostCompositeShader;
        postDownProgram =
            GLProgram::LinkProgramOrNone(kPostVertexShader, downShader.c_str(), "SceneRenderer/post-down");
        postUpProgram = GLProgram::LinkProgramOrNone(kPostVertexShader, kPostUpShader, "SceneRenderer/post-up");
        postCompositeProgram =
            GLProgram::LinkProgramOrNone(kPostVertexShader, compositeShader.c_str(), "SceneRenderer/post-composite");
        postBlurProgram = GLProgram::LinkProgramOrNone(kPostVertexShader, kPostBlurShader, "SceneRenderer/post-blur");
        if (postDownProgram == 0 || postUpProgram == 0 || postCompositeProgram == 0 || postBlurProgram == 0)
        {
            hasPostProgramsFailed = true;
            LogService::Log("[SceneRenderer] The post pass's programs did not link; no bloom, shimmer or backdrop "
                            "blur is drawn.");
            return false;
        }
        if (postVertexArray == 0)
        {
            glGenVertexArrays(1, &postVertexArray);
        }
    }

    // The copy is half floats: it holds the frame's light, resolved
    // (graphics-quality.md M1), and a backdrop's colours as well as it held
    // them in eight bits.
    const GLint format = GL_RGBA16F;
    if (postColorTexture != 0 && postWidth == targetWidth && postHeight == targetHeight)
    {
        return true;
    }

    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    ReleasePostTargets();
    postColorTexture = MakeLevel(static_cast<GLenum>(format), targetWidth, targetHeight, postColorFramebuffer);
    int width = targetWidth;
    int height = targetHeight;
    for (int level = 0; level < PostBloomLevels; ++level)
    {
        width = std::max(width / 2, 1);
        height = std::max(height / 2, 1);
        postBloomTextures[level] = MakeLevel(GL_RGBA16F, width, height, postBloomFramebuffers[level]);
        postBloomSizes[level] = glm::ivec2(width, height);
        if (level < BackdropLevels)
        {
            backdropScratchTextures[level] =
                MakeLevel(GL_RGBA16F, width, height, backdropScratchFramebuffers[level]);
        }
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    postWidth = targetWidth;
    postHeight = targetHeight;
    return true;
}

void SceneRenderer::DrawPost(int targetWidth, int targetHeight, const PostFrame& frame)
{
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (!EnsurePostResources(targetWidth, targetHeight))
    {
        return;
    }
    // The shimmer, the ink, the waves of colour and the lamps' bloom read the
    // frame's depth, as the puffs do.
    const bool asksWaves = frame.colorWaves != nullptr && !frame.colorWaves->empty() && !frame.isShownAsIs;
    bool hasDepth = (frame.hasShimmer || frame.ink > 0.0f || asksWaves || frame.lampBloom > 0.0f) &&
                    EnsurePuffDepth(targetWidth, targetHeight);
    bool hasShimmer = frame.hasShimmer && hasDepth;
    bool hasInk = frame.ink > 0.0f && hasDepth;

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);

    // The light, one sample a pixel, for the bloom and a shimmering pixel;
    // and the frame's depth.
    bool hasBloom = frame.bloom > 0.0f;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    if (hasBloom || hasShimmer)
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
        glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                          GL_NEAREST);
    }
    if (hasDepth)
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
        GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                      : GL_DEPTH_BUFFER_BIT;
        glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE);
    glBindVertexArray(postVertexArray);

    if (hasBloom)
    {
        // Down: what is bright at half the size, then each level from the
        // one above it.
        glDisable(GL_BLEND);
        glUseProgram(postDownProgram);
        glUniform1i(glGetUniformLocation(postDownProgram, "u_source"), 0);
        glUniform1f(glGetUniformLocation(postDownProgram, "u_bloomFrom"), kBloomFrom);
        glUniform1i(glGetUniformLocation(postDownProgram, "u_toneMapping"), frame.toneMapping);
        glUniform1f(glGetUniformLocation(postDownProgram, "u_keepColor"), frame.keepColor);
        CameraLooks::Upload(CameraLooks::Find(postDownProgram), frame.look);
        const bool hasLampBloom = frame.lampBloom > 0.0f && hasDepth;
        glUniform1f(glGetUniformLocation(postDownProgram, "u_lampBloom"), hasLampBloom ? frame.lampBloom : 0.0f);
        glUniform1i(glGetUniformLocation(postDownProgram, "u_writesLamps"), 0);
        glUniform1i(glGetUniformLocation(postDownProgram, "u_depth"), kPostDepthUnit);
        DepthRange::SetUniforms(postDownProgram);
        if (hasLampBloom)
        {
            glActiveTexture(GL_TEXTURE0 + kPostDepthUnit);
            glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
        }
        glActiveTexture(GL_TEXTURE0);
        for (int level = 0; level < PostBloomLevels; ++level)
        {
            GLuint source = (level == 0) ? postColorTexture : postBloomTextures[level - 1];
            glm::ivec2 sourceSize = (level == 0) ? glm::ivec2(targetWidth, targetHeight) : postBloomSizes[level - 1];
            glBindFramebuffer(GL_FRAMEBUFFER, postBloomFramebuffers[level]);
            glViewport(0, 0, postBloomSizes[level].x, postBloomSizes[level].y);
            glBindTexture(GL_TEXTURE_2D, source);
            glUniform2f(glGetUniformLocation(postDownProgram, "u_sourceTexel"), 1.0f / sourceSize.x,
                        1.0f / sourceSize.y);
            glUniform2f(glGetUniformLocation(postDownProgram, "u_outputSize"),
                        static_cast<float>(postBloomSizes[level].x), static_cast<float>(postBloomSizes[level].y));
            glUniform1i(glGetUniformLocation(postDownProgram, "u_isFirst"), (level == 0) ? 1 : 0);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        // Up: each level spread onto the one above it, added there.
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(postUpProgram);
        glUniform1i(glGetUniformLocation(postUpProgram, "u_source"), 0);
        glUniform1f(glGetUniformLocation(postUpProgram, "u_weight"), 1.0f);
        for (int level = PostBloomLevels - 1; level > 0; --level)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, postBloomFramebuffers[level - 1]);
            glViewport(0, 0, postBloomSizes[level - 1].x, postBloomSizes[level - 1].y);
            glBindTexture(GL_TEXTURE_2D, postBloomTextures[level]);
            glUniform2f(glGetUniformLocation(postUpProgram, "u_sourceTexel"), 1.0f / postBloomSizes[level].x,
                        1.0f / postBloomSizes[level].y);
            glUniform2f(glGetUniformLocation(postUpProgram, "u_outputSize"),
                        static_cast<float>(postBloomSizes[level - 1].x), static_cast<float>(postBloomSizes[level - 1].y));
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glDisable(GL_BLEND);
        if (hasLampBloom)
        {
            SpreadLampLight(frame, targetWidth, targetHeight);
        }
    }

    // The picture written into the host's target, every sample of a pixel
    // alike, as the resolve after would make them, and beneath what the
    // target holds already: the display layer, a sprite's or a text's
    // colours times what they cover.
    lightTarget.BindHost();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(0, 0, targetWidth, targetHeight);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE_MINUS_DST_ALPHA, GL_ONE, GL_ONE_MINUS_DST_ALPHA, GL_ONE);
    glUseProgram(postCompositeProgram);
    UseBend(postCompositeProgram, true);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_light"), kPostLightUnit);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_samples"), std::max(lightTarget.Samples(), 1));
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_toneMapping"), frame.toneMapping);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_keepColor"), frame.keepColor);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_shownAsIs"), frame.isShownAsIs ? 1 : 0);
    CameraLooks::Upload(CameraLooks::Find(postCompositeProgram), frame.look);
    glUniform3fv(glGetUniformLocation(postCompositeProgram, "u_background"), 1,
                 glm::value_ptr(lightTarget.Background()));
    glActiveTexture(GL_TEXTURE0 + kPostLightUnit);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, lightTarget.LightTexture());
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_color"), kPostColorUnit);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_bloom"), kPostBloomUnit);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_depth"), kPostDepthUnit);
    glUniform2f(glGetUniformLocation(postCompositeProgram, "u_targetSize"), static_cast<float>(targetWidth),
                static_cast<float>(targetHeight));
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_hasBloom"), hasBloom ? 1 : 0);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_bloomAmount"), frame.bloom);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_hasShimmer"), hasShimmer ? 1 : 0);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_shimmerPixels"),
                frame.shimmerAmount * static_cast<float>(targetHeight));
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_shimmerStart"), frame.shimmerStart);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_shimmerSine"), frame.shimmerSine);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_shimmerPhase"), frame.shimmerPhase);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_grain"), frame.grain);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_grainPixels"), frame.grainPixels);
    glUniform1ui(glGetUniformLocation(postCompositeProgram, "u_grainFrame"), frame.grainFrame);
    glm::vec4 wavePlaces[SceneService::MostColorWaves] = {};
    glm::vec4 waveFronts[SceneService::MostColorWaves] = {};
    int waveCount = 0;
    if (asksWaves && hasDepth)
    {
        for (const ColorWave& wave : *frame.colorWaves)
        {
            const bool isNumber = std::isfinite(wave.middle.x) && std::isfinite(wave.middle.y) &&
                                  std::isfinite(wave.half) && std::isfinite(wave.front) && std::isfinite(wave.back) &&
                                  std::isfinite(wave.amount) && std::isfinite(wave.soft) && std::isfinite(wave.nearMetres);
            if (!isNumber || wave.amount <= 0.0f || waveCount >= SceneService::MostColorWaves)
            {
                continue;
            }
            wavePlaces[waveCount] = glm::vec4(wave.middle, wave.half, std::min(wave.amount, 2.0f));
            waveFronts[waveCount] = glm::vec4(wave.front, wave.back, std::max(wave.soft, 0.001f),
                                              std::max(wave.nearMetres, 0.001f));
            waveCount++;
        }
    }
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_colorWaves"), waveCount);
    glUniform4fv(glGetUniformLocation(postCompositeProgram, "u_colorWavePlaces"), SceneService::MostColorWaves,
                 glm::value_ptr(wavePlaces[0]));
    glUniform4fv(glGetUniformLocation(postCompositeProgram, "u_colorWaveFronts"), SceneService::MostColorWaves,
                 glm::value_ptr(waveFronts[0]));
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_ink"), hasInk ? frame.ink : 0.0f);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_inkPixels"), frame.inkPixels);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_inkReach"), frame.inkReach);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_inkCrease"), frame.inkCrease);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_inkNear"), frame.inkNear);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_hasGround"), frame.groundSamples != 0 ? 1 : 0);
    glUniform1i(glGetUniformLocation(postCompositeProgram, "u_groundSamples"), kPostGroundUnit);
    glUniform2f(glGetUniformLocation(postCompositeProgram, "u_groundOrigin"), frame.groundOrigin.x, frame.groundOrigin.y);
    glUniform1f(glGetUniformLocation(postCompositeProgram, "u_groundSampleMetres"), frame.groundSampleMetres);
    glUniform2f(glGetUniformLocation(postCompositeProgram, "u_groundSize"), frame.groundSize.x, frame.groundSize.y);
    glUniform2f(glGetUniformLocation(postCompositeProgram, "u_groundHeights"), frame.groundLowest, frame.groundRange);
    glUniform2f(glGetUniformLocation(postCompositeProgram, "u_depthTerms"), frame.projection[2][2],
                frame.projection[3][2]);
    DepthRange::SetUniforms(postCompositeProgram);
    glm::mat4 inverseViewProjection = glm::inverse(frame.viewProjection);
    glUniformMatrix4fv(glGetUniformLocation(postCompositeProgram, "u_inverseViewProjection"), 1, GL_FALSE,
                       glm::value_ptr(inverseViewProjection));
    glActiveTexture(GL_TEXTURE0 + kPostColorUnit);
    glBindTexture(GL_TEXTURE_2D, postColorTexture);
    glActiveTexture(GL_TEXTURE0 + kPostBloomUnit);
    glBindTexture(GL_TEXTURE_2D, hasBloom ? postBloomTextures[0] : 0);
    glActiveTexture(GL_TEXTURE0 + kPostDepthUnit);
    glBindTexture(GL_TEXTURE_2D, hasDepth ? puffDepthTexture : 0);
    glActiveTexture(GL_TEXTURE0 + kPostGroundUnit);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(frame.groundSamples));
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glActiveTexture(GL_TEXTURE0 + kPostLightUnit);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
    for (int unit : {kPostColorUnit, kPostBloomUnit, kPostDepthUnit, kPostGroundUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::DrawAirLight(int targetWidth, int targetHeight, const glm::mat4& projection,
                                 const glm::mat4& view, const glm::vec3& cameraEye, const AirLight& air)
{
    if (hasAirProgramFailed || clusterProgram == 0)
    {
        return;
    }
    if (airProgram == 0)
    {
        std::string fragment = std::string("#version 430 core\n") + SunShadowMap::ReceiverGlsl() + kAirShader;
        airProgram = GLProgram::LinkProgram(kPostVertexShader, fragment.c_str(), "SceneRenderer/air-light");
        GLint linked = GL_FALSE;
        glGetProgramiv(airProgram, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE)
        {
            hasAirProgramFailed = true;
            LogService::Log("[SceneRenderer] The air's light program did not link; none is drawn.");
            return;
        }
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (!EnsurePostResources(targetWidth, targetHeight) || !EnsurePuffDepth(targetWidth, targetHeight))
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        return;
    }
    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

    // The depth, one sample a pixel.
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));

    // Added onto the light, its alpha (the fill's share) as it was.
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    glUseProgram(airProgram);
    glUniform1i(glGetUniformLocation(airProgram, "u_depth"), kPostDepthUnit);
    DepthRange::SetUniforms(airProgram);
    glUniform2f(glGetUniformLocation(airProgram, "u_targetSize"), static_cast<float>(targetWidth),
                static_cast<float>(targetHeight));
    glm::mat4 inverseProjection = glm::inverse(projection);
    glm::mat4 inverseView = glm::inverse(view);
    glUniformMatrix4fv(glGetUniformLocation(airProgram, "u_inverseProjection"), 1, GL_FALSE,
                       glm::value_ptr(inverseProjection));
    glUniformMatrix4fv(glGetUniformLocation(airProgram, "u_inverseView"), 1, GL_FALSE, glm::value_ptr(inverseView));
    glUniform3fv(glGetUniformLocation(airProgram, "u_eye"), 1, glm::value_ptr(cameraEye));
    glUniform3fv(glGetUniformLocation(airProgram, "u_forward"), 1, glm::value_ptr(clusterForward));
    glUniform3i(glGetUniformLocation(airProgram, "u_clusterGrid"), ClusterColumns, ClusterRows, ClusterSlices);
    glUniform2f(glGetUniformLocation(airProgram, "u_clusterTile"),
                static_cast<float>(targetWidth) / static_cast<float>(ClusterColumns),
                static_cast<float>(targetHeight) / static_cast<float>(ClusterRows));
    glUniform2f(glGetUniformLocation(airProgram, "u_clusterDepths"), clusterDepths.x, clusterDepths.y);
    glUniform1f(glGetUniformLocation(airProgram, "u_scattering"), air.scattering);
    glUniform1f(glGetUniformLocation(airProgram, "u_exposure"), air.exposure);
    glUniform1i(glGetUniformLocation(airProgram, "u_hasLampGlow"), air.hasLampGlow ? 1 : 0);
    glUniform1i(glGetUniformLocation(airProgram, "u_hasSunShafts"), air.hasSunShafts ? 1 : 0);
    glUniform3fv(glGetUniformLocation(airProgram, "u_towardSun"), 1, glm::value_ptr(air.towardSun));
    glUniform3fv(glGetUniformLocation(airProgram, "u_sunLight"), 1, glm::value_ptr(air.sunLight));
    glUniform1f(glGetUniformLocation(airProgram, "u_hazeSine"), air.hazeSine);
    shadowMap.BindReceiver(airProgram, air.shadowUnit);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, lampBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, clusterCountBuffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, clusterLampBuffer);
    glActiveTexture(GL_TEXTURE0 + kPostDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glBindVertexArray(postVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    glUseProgram(static_cast<GLuint>(previousProgram));
    glDepthMask(depthWrites);
    if (!wasBlending)
    {
        glDisable(GL_BLEND);
    }
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
}

void SceneRenderer::DrawContactShadows(int targetWidth, int targetHeight, const glm::mat4& projection,
                                       const glm::mat4& view, const glm::vec3& towardSun)
{
    if (hasContactProgramFailed)
    {
        return;
    }
    if (contactProgram == 0)
    {
        contactProgram = GLProgram::LinkProgram(kPostVertexShader, kContactShader, "SceneRenderer/contact-shadows");
        GLint linked = GL_FALSE;
        glGetProgramiv(contactProgram, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE)
        {
            hasContactProgramFailed = true;
            LogService::Log("[SceneRenderer] The contact shadows' program did not link; none are drawn.");
            return;
        }
        contactBlurProgram =
            GLProgram::LinkProgram(kPostVertexShader, kContactBlurShader, "SceneRenderer/contact-shadows-blur");
        glGetProgramiv(contactBlurProgram, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE)
        {
            hasContactProgramFailed = true;
            LogService::Log("[SceneRenderer] The contact shadows' blur did not link; none are drawn.");
            return;
        }
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (!EnsurePostResources(targetWidth, targetHeight) || !EnsurePuffDepth(targetWidth, targetHeight))
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        return;
    }
    // The picture of what each pixel takes, one number a pixel.
    if (contactTexture == 0 || contactWidth != targetWidth || contactHeight != targetHeight)
    {
        if (contactTexture != 0)
        {
            glDeleteTextures(1, &contactTexture);
            glDeleteFramebuffers(1, &contactFramebuffer);
        }
        glGenTextures(1, &contactTexture);
        glBindTexture(GL_TEXTURE_2D, contactTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, targetWidth, targetHeight, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &contactFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, contactFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, contactTexture, 0);
        bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        contactWidth = targetWidth;
        contactHeight = targetHeight;
        if (!isComplete)
        {
            glDeleteTextures(1, &contactTexture);
            glDeleteFramebuffers(1, &contactFramebuffer);
            contactTexture = 0;
            contactFramebuffer = 0;
            hasContactProgramFailed = true;
            LogService::Log("[SceneRenderer] The contact shadows' picture could not be made; none are drawn.");
            return;
        }
    }

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

    // The light, whose alpha is the fill's share, and the depth, each one
    // sample a pixel.
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));

    // What each pixel takes, into its own picture, nothing where none.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, contactFramebuffer);
    const GLfloat nothingTaken[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glClearBufferfv(GL_COLOR, 0, nothingTaken);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glUseProgram(contactProgram);
    glUniform1i(glGetUniformLocation(contactProgram, "u_depth"), kPostDepthUnit);
    glUniform1i(glGetUniformLocation(contactProgram, "u_light"), kPostColorUnit);
    glUniform2f(glGetUniformLocation(contactProgram, "u_targetSize"), static_cast<float>(targetWidth),
                static_cast<float>(targetHeight));
    glUniformMatrix4fv(glGetUniformLocation(contactProgram, "u_projection"), 1, GL_FALSE, glm::value_ptr(projection));
    glm::mat4 inverseProjection = glm::inverse(projection);
    glUniformMatrix4fv(glGetUniformLocation(contactProgram, "u_inverseProjection"), 1, GL_FALSE,
                       glm::value_ptr(inverseProjection));
    DepthRange::SetUniforms(contactProgram);
    glm::vec3 sunInView = glm::normalize(glm::mat3(view) * towardSun);
    glUniform3fv(glGetUniformLocation(contactProgram, "u_towardSun"), 1, glm::value_ptr(sunInView));
    glActiveTexture(GL_TEXTURE0 + kPostColorUnit);
    glBindTexture(GL_TEXTURE_2D, postColorTexture);
    glActiveTexture(GL_TEXTURE0 + kPostDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glBindVertexArray(postVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Blurred, onto the light: each channel times the factor, its alpha as
    // it was.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ZERO, GL_SRC_COLOR, GL_ZERO, GL_ONE);
    glUseProgram(contactBlurProgram);
    glUniform1i(glGetUniformLocation(contactBlurProgram, "u_taken"), kPostColorUnit);
    glUniform1i(glGetUniformLocation(contactBlurProgram, "u_depth"), kPostDepthUnit);
    glUniform2f(glGetUniformLocation(contactBlurProgram, "u_depthTerms"), projection[2][2], projection[3][2]);
    DepthRange::SetUniforms(contactBlurProgram);
    glUniform2i(glGetUniformLocation(contactBlurProgram, "u_size"), targetWidth, targetHeight);
    glActiveTexture(GL_TEXTURE0 + kPostColorUnit);
    glBindTexture(GL_TEXTURE_2D, contactTexture);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    for (int unit : {kPostColorUnit, kPostDepthUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    lightTarget.UseLightAlone();
    if (!wasBlending)
    {
        glDisable(GL_BLEND);
    }
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::MarkUncovered()
{
    if (uncoveredProgram == 0)
    {
        uncoveredProgram =
            GLProgram::LinkProgram(kUncoveredVertexShader, kUncoveredFragmentShader, "SceneRenderer/uncovered");
    }
    if (postVertexArray == 0)
    {
        glGenVertexArrays(1, &postVertexArray);
    }

    GLint previousProgram = 0;
    GLint depthFunction = GL_LESS;
    GLboolean depthWrites = GL_TRUE;
    GLboolean colorWrites[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    glGetBooleanv(GL_COLOR_WRITEMASK, colorWrites);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);

    // At the far plane, and passing where the depth is still the far
    // plane's: where nothing was drawn. Its alpha alone is written.
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(DepthRange::NearerOrEqual());
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glUseProgram(uncoveredProgram);
    DepthRange::SetUniforms(uncoveredProgram);
    glBindVertexArray(postVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    glColorMask(colorWrites[0], colorWrites[1], colorWrites[2], colorWrites[3]);
    glDepthMask(depthWrites);
    glDepthFunc(static_cast<GLenum>(depthFunction));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (!wasDepthTesting)
    {
        glDisable(GL_DEPTH_TEST);
    }
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::DrawMirage(int targetWidth, int targetHeight, const MirageFrame& frame)
{
    if (hasMirageProgramFailed)
    {
        return;
    }
    if (mirageProgram == 0)
    {
        std::string mirageShader = kMirageShader;
        mirageShader.insert(mirageShader.find('\n') + 1, WorldBendGlsl::Source());
        mirageProgram =
            GLProgram::LinkProgramOrNone(kPostVertexShader, mirageShader.c_str(), "SceneRenderer/mirage");
        if (mirageProgram == 0)
        {
            hasMirageProgramFailed = true;
            LogService::Log("[SceneRenderer] The mirage's program did not link; no mirage is drawn.");
            return;
        }
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    // The picture and its depth, one sample a pixel, in the copies the post
    // pass and the puffs read.
    if (!EnsurePostResources(targetWidth, targetHeight) || !EnsurePuffDepth(targetWidth, targetHeight))
    {
        return;
    }

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);

    // Written over the target where the ground mirrors, every sample of a
    // pixel alike; everywhere else it is left as it was drawn.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(0, 0, targetWidth, targetHeight);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE);
    glUseProgram(mirageProgram);
    UseBend(mirageProgram, true);
    glUniform1i(glGetUniformLocation(mirageProgram, "u_color"), kPostColorUnit);
    glUniform1i(glGetUniformLocation(mirageProgram, "u_depth"), kPostDepthUnit);
    glUniform2f(glGetUniformLocation(mirageProgram, "u_targetSize"), static_cast<float>(targetWidth),
                static_cast<float>(targetHeight));
    glUniform2f(glGetUniformLocation(mirageProgram, "u_depthTerms"), frame.projection[2][2], frame.projection[3][2]);
    DepthRange::SetUniforms(mirageProgram);
    glUniform2f(glGetUniformLocation(mirageProgram, "u_lens"), frame.projection[0][0], frame.projection[1][1]);
    glm::vec3 up = glm::normalize(glm::mat3(frame.view) * glm::vec3(0.0f, 1.0f, 0.0f));
    glUniform3fv(glGetUniformLocation(mirageProgram, "u_up"), 1, glm::value_ptr(up));
    glm::mat4 viewToWorld = glm::inverse(frame.view);
    glUniformMatrix4fv(glGetUniformLocation(mirageProgram, "u_viewToWorld"), 1, GL_FALSE,
                       glm::value_ptr(viewToWorld));
    glUniform1f(glGetUniformLocation(mirageProgram, "u_amount"), frame.amount);
    glUniform1f(glGetUniformLocation(mirageProgram, "u_grazeRadians"), frame.grazeRadians);
    glUniform1f(glGetUniformLocation(mirageProgram, "u_start"), frame.start);
    glUniform1f(glGetUniformLocation(mirageProgram, "u_patchMetres"), frame.patchMetres);
    glUniform1f(glGetUniformLocation(mirageProgram, "u_phase"), frame.phase);
    glUniform1f(glGetUniformLocation(mirageProgram, "u_pixelScale"), static_cast<float>(targetHeight) / 1080.0f);
    glUniform1i(glGetUniformLocation(mirageProgram, "u_showAlone"), frame.isShownAlone ? 1 : 0);
    glActiveTexture(GL_TEXTURE0 + kPostColorUnit);
    glBindTexture(GL_TEXTURE_2D, postColorTexture);
    glActiveTexture(GL_TEXTURE0 + kPostDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glBindVertexArray(postVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    for (int unit : {kPostColorUnit, kPostDepthUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

GLuint SceneRenderer::BlurBackdrop(int targetWidth, int targetHeight, float sigmaPixels)
{
    GLint drawFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    return BlurBackdropFrom(static_cast<GLuint>(drawFramebuffer), targetWidth, targetHeight, sigmaPixels);
}

GLuint SceneRenderer::BlurBackdropFrom(GLuint sourceFramebuffer, int targetWidth, int targetHeight, float sigmaPixels)
{
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (!EnsurePostResources(targetWidth, targetHeight))
    {
        return 0;
    }

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLint activeTexture = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    GLint vertexArray = 0;
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);
    glActiveTexture(GL_TEXTURE0);
    GLint boundTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);

    // The picture so far, one sample a pixel.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sourceFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(postVertexArray);

    // Down to half, and on to a quarter for a wide blur: each level the
    // bloom's box of four taps over the one above, all of it.
    const int levels = (sigmaPixels > kBackdropQuarterFrom) ? 2 : 1;
    glUseProgram(postDownProgram);
    glUniform1i(glGetUniformLocation(postDownProgram, "u_source"), 0);
    glUniform1i(glGetUniformLocation(postDownProgram, "u_isFirst"), 0);
    for (int level = 0; level < levels; ++level)
    {
        GLuint source = (level == 0) ? postColorTexture : postBloomTextures[level - 1];
        glm::ivec2 sourceSize = (level == 0) ? glm::ivec2(targetWidth, targetHeight) : postBloomSizes[level - 1];
        glBindFramebuffer(GL_FRAMEBUFFER, postBloomFramebuffers[level]);
        glViewport(0, 0, postBloomSizes[level].x, postBloomSizes[level].y);
        glBindTexture(GL_TEXTURE_2D, source);
        glUniform2f(glGetUniformLocation(postDownProgram, "u_sourceTexel"), 1.0f / sourceSize.x, 1.0f / sourceSize.y);
        glUniform2f(glGetUniformLocation(postDownProgram, "u_outputSize"), static_cast<float>(postBloomSizes[level].x),
                    static_cast<float>(postBloomSizes[level].y));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    // The boxes blurred already, in the picture's pixels: each spans four of
    // its source's texels, a variance of 1.25 of them squared, a texel of
    // the half level being two pixels. The Gaussian adds the rest, in the
    // level's own texels, across into the scratch and down back into the
    // level.
    const int level = levels - 1;
    const float pixelsPerTexel = static_cast<float>(1 << levels);
    const float boxVariance = 1.25f * ((levels == 2) ? 5.0f : 1.0f);
    const float sigma = std::sqrt(std::max(sigmaPixels * sigmaPixels - boxVariance, 0.0f)) / pixelsPerTexel;
    if (sigma > 0.2f)
    {
        const glm::ivec2 size = postBloomSizes[level];
        const int radius = std::min(static_cast<int>(std::ceil(3.0f * sigma)), kMostBlurTaps);
        glUseProgram(postBlurProgram);
        glUniform1i(glGetUniformLocation(postBlurProgram, "u_source"), 0);
        glUniform1f(glGetUniformLocation(postBlurProgram, "u_sigma"), sigma);
        glUniform1i(glGetUniformLocation(postBlurProgram, "u_radius"), radius);
        glUniform2f(glGetUniformLocation(postBlurProgram, "u_outputSize"), static_cast<float>(size.x),
                    static_cast<float>(size.y));
        glViewport(0, 0, size.x, size.y);
        glBindFramebuffer(GL_FRAMEBUFFER, backdropScratchFramebuffers[level]);
        glBindTexture(GL_TEXTURE_2D, postBloomTextures[level]);
        glUniform2f(glGetUniformLocation(postBlurProgram, "u_step"), 1.0f / static_cast<float>(size.x), 0.0f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_FRAMEBUFFER, postBloomFramebuffers[level]);
        glBindTexture(GL_TEXTURE_2D, backdropScratchTextures[level]);
        glUniform2f(glGetUniformLocation(postBlurProgram, "u_step"), 0.0f, 1.0f / static_cast<float>(size.y));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(boundTexture));
    glActiveTexture(static_cast<GLenum>(activeTexture));
    glBindVertexArray(static_cast<GLuint>(vertexArray));
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glUseProgram(static_cast<GLuint>(previousProgram));
    return postBloomTextures[level];
}

void SceneRenderer::SpreadLampLight(const PostFrame& frame, int targetWidth, int targetHeight)
{
    // As many levels as take the widest down to some seventeen rows, so a
    // glow is as wide a share of the picture at any size: six at 1080.
    const int levels = std::clamp(
        static_cast<int>(std::lround(std::log2(static_cast<float>(std::max(targetHeight, 1)) / 17.0f))), 2,
        LampBloomLevels);
    for (int level = 0; level < LampBloomLevels; ++level)
    {
        if (lampBloomTextures[level] == 0)
        {
            lampBloomSizes[level] = glm::ivec2(std::max(targetWidth >> (level + 1), 1),
                                               std::max(targetHeight >> (level + 1), 1));
            lampBloomTextures[level] = MakeLevel(GL_RGBA16F, lampBloomSizes[level].x, lampBloomSizes[level].y,
                                                 lampBloomFramebuffers[level]);
        }
    }
    // What each counts for: the widest the most, for a soft round fall with
    // no edge, a lamp's own close glow the least.
    const auto weightOf = [levels](int level)
    {
        const float wide = static_cast<float>(level) / static_cast<float>(levels - 1);
        return 0.40f + 0.75f * wide;
    };
    // Down, from the frame's light, the lamps' alone.
    glUseProgram(postDownProgram);
    glUniform1i(glGetUniformLocation(postDownProgram, "u_writesLamps"), 1);
    for (int level = 0; level < levels; ++level)
    {
        const glm::ivec2 sourceSize = (level == 0) ? glm::ivec2(targetWidth, targetHeight) : lampBloomSizes[level - 1];
        glBindFramebuffer(GL_FRAMEBUFFER, lampBloomFramebuffers[level]);
        glViewport(0, 0, lampBloomSizes[level].x, lampBloomSizes[level].y);
        glBindTexture(GL_TEXTURE_2D, (level == 0) ? postColorTexture : lampBloomTextures[level - 1]);
        glUniform2f(glGetUniformLocation(postDownProgram, "u_sourceTexel"), 1.0f / sourceSize.x, 1.0f / sourceSize.y);
        glUniform2f(glGetUniformLocation(postDownProgram, "u_outputSize"), static_cast<float>(lampBloomSizes[level].x),
                    static_cast<float>(lampBloomSizes[level].y));
        glUniform1i(glGetUniformLocation(postDownProgram, "u_isFirst"), (level == 0) ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    // Up: each spread onto the one above, which counts for its own weight
    // there, and the last onto the rest's bloom.
    glEnable(GL_BLEND);
    glUseProgram(postUpProgram);
    for (int level = levels - 1; level >= 0; --level)
    {
        const bool isLast = level == 0;
        const glm::ivec2 size = isLast ? postBloomSizes[0] : lampBloomSizes[level - 1];
        const float above = isLast ? 1.0f : weightOf(level - 1);
        glBlendColor(above, above, above, above);
        glBlendFunc(GL_ONE, GL_CONSTANT_COLOR);
        glUniform1f(glGetUniformLocation(postUpProgram, "u_weight"), (level == levels - 1) ? weightOf(level) : 1.0f);
        glBindFramebuffer(GL_FRAMEBUFFER, isLast ? postBloomFramebuffers[0] : lampBloomFramebuffers[level - 1]);
        glViewport(0, 0, size.x, size.y);
        glBindTexture(GL_TEXTURE_2D, lampBloomTextures[level]);
        glUniform2f(glGetUniformLocation(postUpProgram, "u_sourceTexel"), 1.0f / lampBloomSizes[level].x,
                    1.0f / lampBloomSizes[level].y);
        glUniform2f(glGetUniformLocation(postUpProgram, "u_outputSize"), static_cast<float>(size.x),
                    static_cast<float>(size.y));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glBlendColor(0.0f, 0.0f, 0.0f, 0.0f);
    glBlendFunc(GL_ONE, GL_ONE);
    glDisable(GL_BLEND);
}

void SceneRenderer::ReleasePostTargets()
{
    if (postColorFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &postColorFramebuffer);
        postColorFramebuffer = 0;
    }
    if (postColorTexture != 0)
    {
        glDeleteTextures(1, &postColorTexture);
        postColorTexture = 0;
    }
    for (int level = 0; level < PostBloomLevels; ++level)
    {
        if (postBloomFramebuffers[level] != 0)
        {
            glDeleteFramebuffers(1, &postBloomFramebuffers[level]);
            postBloomFramebuffers[level] = 0;
        }
        if (postBloomTextures[level] != 0)
        {
            glDeleteTextures(1, &postBloomTextures[level]);
            postBloomTextures[level] = 0;
        }
    }
    for (int level = 0; level < LampBloomLevels; ++level)
    {
        if (lampBloomFramebuffers[level] != 0)
        {
            glDeleteFramebuffers(1, &lampBloomFramebuffers[level]);
            lampBloomFramebuffers[level] = 0;
        }
        if (lampBloomTextures[level] != 0)
        {
            glDeleteTextures(1, &lampBloomTextures[level]);
            lampBloomTextures[level] = 0;
        }
    }
    for (int level = 0; level < BackdropLevels; ++level)
    {
        if (backdropScratchFramebuffers[level] != 0)
        {
            glDeleteFramebuffers(1, &backdropScratchFramebuffers[level]);
            backdropScratchFramebuffers[level] = 0;
        }
        if (backdropScratchTextures[level] != 0)
        {
            glDeleteTextures(1, &backdropScratchTextures[level]);
            backdropScratchTextures[level] = 0;
        }
    }
    postWidth = 0;
    postHeight = 0;
}

void SceneRenderer::ReleasePost()
{
    ReleasePostTargets();
    ReleaseFloorMirror();
    ReleaseScreenWeather();
    lightTarget.Release();
    terrainShadow.Release();
    dustShadow.Release();
    ReleaseSunShafts();
    ReleaseSkyCube();
    for (GLuint* program : {&postDownProgram, &postUpProgram, &postCompositeProgram, &postBlurProgram, &mirageProgram,
                            &seaProgram, &seaSkyProgram, &uncoveredProgram, &contactProgram, &contactBlurProgram,
                            &airProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
    if (contactTexture != 0)
    {
        glDeleteTextures(1, &contactTexture);
        glDeleteFramebuffers(1, &contactFramebuffer);
        contactTexture = 0;
        contactFramebuffer = 0;
    }
    if (seaSkyTexture != 0)
    {
        glDeleteTextures(1, &seaSkyTexture);
        glDeleteFramebuffers(1, &seaSkyFramebuffer);
        seaSkyTexture = 0;
        seaSkyFramebuffer = 0;
    }
    if (postVertexArray != 0)
    {
        glDeleteVertexArrays(1, &postVertexArray);
        postVertexArray = 0;
    }
}

bool SceneRenderer::ReadSea(const EnvironmentSpec& environment, SeaFrame& outSea)
{
    if (!environment.hasSea || !std::isfinite(environment.seaLevel) || !std::isfinite(environment.seaPhase))
    {
        return false;
    }
    outSea.level = environment.seaLevel;
    outSea.deepColor = glm::max(environment.seaDeepColor, glm::vec3(0.0f));
    outSea.shallowColor = glm::max(environment.seaShallowColor, glm::vec3(0.0f));
    outSea.clearMetres = std::max(environment.seaClearMetres, 0.01f);
    outSea.foamMetres = std::max(environment.seaFoamMetres, 0.0f);
    outSea.waveMetres = std::max(environment.seaWaveMetres, 0.1f);
    outSea.phase = static_cast<float>(std::fmod(static_cast<double>(environment.seaPhase), 3600.0));
    outSea.glitter = std::isfinite(environment.seaGlitter) ? std::max(environment.seaGlitter, 0.0f) : 0.0f;
    outSea.reflection =
        std::isfinite(environment.seaReflection) ? std::clamp(environment.seaReflection, 0.0f, 1.0f) : 0.8f;
    outSea.bedShare = std::isfinite(environment.seaBedShare) ? std::clamp(environment.seaBedShare, 0.0f, 1.0f) : 0.55f;
    outSea.surfMetres = std::isfinite(environment.seaSurfMetres) ? std::clamp(environment.seaSurfMetres, 0.0f, 20.0f) : 0.0f;
    outSea.surfSeconds =
        std::isfinite(environment.seaSurfSeconds) ? std::clamp(environment.seaSurfSeconds, 1.0f, 120.0f) : 9.0f;
    outSea.glints = std::isfinite(environment.seaGlints) ? std::max(environment.seaGlints, 0.0f) : 0.0f;
    return true;
}

void SceneRenderer::DrawSea(int targetWidth, int targetHeight, const SeaFrame& frame)
{
    if (hasSeaProgramFailed)
    {
        return;
    }
    if (seaProgram == 0)
    {
        // The air's sums (E89) after its #version line.
        std::string source = kSeaShader;
        source.insert(source.find('\n') + 1, WorldBendGlsl::Source() + std::string(AirGlsl()) +
                                                 HeightfieldGlsl::SidesSource() + SeaSurfGlsl::Source());
        seaProgram = GLProgram::LinkProgramOrNone(kSeaVertexShader, source.c_str(), "SceneRenderer/sea");
        seaSkyProgram = GLProgram::LinkProgramOrNone(kPostVertexShader, kSeaSkyShader, "SceneRenderer/sea-sky");
        if (seaProgram == 0 || seaSkyProgram == 0)
        {
            hasSeaProgramFailed = true;
            LogService::Log("[SceneRenderer] The sea's programs did not link; no sea is drawn.");
            return;
        }
        seaHeightfieldLocations.Find(seaProgram);
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    // The picture and its depth, one sample a pixel, in the copies the post
    // pass and the puffs read (as the mirage takes them).
    if (!EnsurePostResources(targetWidth, targetHeight) || !EnsurePuffDepth(targetWidth, targetHeight))
    {
        return;
    }
    if (seaSkyTexture == 0)
    {
        seaSkyTexture = MakeLevel(GL_RGBA16F, kSeaSkyPlaces, kSeaSkyRows, seaSkyFramebuffer);
    }

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint depthFunction = GL_LESS;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);

    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_TRUE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(postVertexArray);
    glActiveTexture(GL_TEXTURE0 + kPostColorUnit);
    glBindTexture(GL_TEXTURE_2D, postColorTexture);
    glActiveTexture(GL_TEXTURE0 + kPostDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glm::mat4 viewToWorld = glm::inverse(frame.view);
    GLuint program = 0;
    auto location = [&](const char* name)
    {
        return glGetUniformLocation(program, name);
    };
    // Takes a program into use and gives it what both of the sea's read.
    auto use = [&](GLuint nextProgram)
    {
        program = nextProgram;
        glUseProgram(program);
        glUniform1i(location("u_color"), kPostColorUnit);
        glUniform1i(location("u_depth"), kPostDepthUnit);
        DepthRange::SetUniforms(program);
        glUniform2f(location("u_targetSize"), static_cast<float>(targetWidth), static_cast<float>(targetHeight));
        glUniform2f(location("u_lens"), frame.projection[0][0], frame.projection[1][1]);
        glUniformMatrix4fv(location("u_viewToWorld"), 1, GL_FALSE, glm::value_ptr(viewToWorld));
        glUniform3fv(location("u_sunDirection"), 1, glm::value_ptr(frame.sunDirection));
    };

    // The sky's light first, a pixel for each place it is read at.
    glBindFramebuffer(GL_FRAMEBUFFER, seaSkyFramebuffer);
    glViewport(0, 0, kSeaSkyPlaces, kSeaSkyRows);
    use(seaSkyProgram);
    glUniform1i(location("u_sky"), kPostSkyUnit);
    glUniform1i(location("u_hasSky"), hasSkyCube ? 1 : 0);
    glUniform1f(location("u_exposure"), frame.exposure);
    glActiveTexture(GL_TEXTURE0 + kPostSkyUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, hasSkyCube ? skyCubeTexture : 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    // Then the sea, written over the target where it lies, its colour and its
    // depth, every sample of a pixel alike; everywhere else it is left as drawn.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(0, 0, targetWidth, targetHeight);
    use(seaProgram);
    glUniform2f(location("u_depthTerms"), frame.projection[2][2], frame.projection[3][2]);
    glm::mat4 worldToClip = frame.projection * frame.view;
    glUniformMatrix4fv(location("u_worldToClip"), 1, GL_FALSE, glm::value_ptr(worldToClip));
    glUniform1f(location("u_level"), frame.level);
    glUniform3fv(location("u_deep"), 1, glm::value_ptr(frame.deepColor));
    glUniform3fv(location("u_shallow"), 1, glm::value_ptr(frame.shallowColor));
    glUniform1f(location("u_clearMetres"), frame.clearMetres);
    glUniform1f(location("u_foamMetres"), frame.foamMetres);
    glUniform1f(location("u_waveMetres"), frame.waveMetres);
    glUniform1f(location("u_phase"), frame.phase);
    glUniform1f(location("u_glitter"), frame.glitter);
    glUniform1f(location("u_reflection"), frame.reflection);
    glUniform1f(location("u_bedShare"), frame.bedShare);
    glUniform1f(location("u_glints"), frame.glints);
    glUniform1f(location("u_exposure"), frame.exposure);
    const glm::vec3 levelLight = frame.levelLight * frame.exposure;
    glUniform3fv(location("u_levelLight"), 1, glm::value_ptr(levelLight));
    // The surf: along the shore of the heightfield whose ground goes on past
    // its sides down into the sea.
    const PlacedHeightfield* island = nullptr;
    for (const PlacedHeightfield& placed : placedHeightfields)
    {
        const HeightfieldBeyond& beyond = placed.heightfield->Beyond();
        if (frame.surfMetres > 0.0f && beyond.isDrawn && beyond.shoreMetres < frame.level)
        {
            island = &placed;
            break;
        }
    }
    seaHeightfieldLocations.Prepare();
    if (island != nullptr)
    {
        seaHeightfieldLocations.Use(island->heightfield->Spec(), glm::vec3(viewToWorld[3]), false, false, false, false,
                                    HeightfieldGlsl::FineUse());
        glActiveTexture(GL_TEXTURE0 + HeightfieldGlsl::SamplesUnit);
        glBindTexture(GL_TEXTURE_2D, island->samples);
    }
    glUniform1f(location("u_surfMetres"), (island != nullptr) ? frame.surfMetres : 0.0f);
    glUniform1f(location("u_surfSeconds"), frame.surfSeconds);
    glUniform1f(location("u_hazeAmount"), frame.hazeAmount);
    glUniform1f(location("u_hazeStart"), frame.hazeStart);
    glUniform1f(location("u_hazeDistance"), frame.hazeDistance);
    // The air (E89), none at the far plane: the sea reaches the horizon.
    UseAirIn(seaProgram);
    UseBend(seaProgram, true);
    glUniform1i(location("u_seaSky"), kPostSeaSkyUnit);
    glActiveTexture(GL_TEXTURE0 + kPostSeaSkyUnit);
    glBindTexture(GL_TEXTURE_2D, seaSkyTexture);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    for (int unit : {kPostColorUnit, kPostDepthUnit, kPostSeaSkyUnit, HeightfieldGlsl::SamplesUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glDepthFunc(static_cast<GLenum>(depthFunction));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (!wasDepthTesting)
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}
