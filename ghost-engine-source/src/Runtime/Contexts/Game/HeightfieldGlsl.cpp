#include "Contexts/Game/HeightfieldGlsl.h"
#include "Contexts/Game/GroundLayerGlsl.h"
#include "Contexts/Game/RasterDebug.h"

#include <glm/gtc/type_ptr.hpp>

#include <cmath>

namespace
{
    const char* kHeightfield = R"GLSL(uniform int u_heightfield;
uniform sampler2D u_heightfieldSamples;
uniform vec2 u_heightfieldOrigin;
uniform float u_heightfieldSampleMetres;
// Samples across X and Z.
uniform vec2 u_heightfieldSize;
uniform float u_heightfieldLowest;
uniform float u_heightfieldRange;
// The camera the levels were chosen from.
uniform vec3 u_heightfieldEye;
// The detail (E19a): each chunk's entry (r: 0 none, its slot plus 1; g: the
// bits of its base, E86), the slots' texels, a sample's width, a chunk's
// samples a side and the chunks across X and Z. A texel is a sample's height
// over its chunk's base (r) and its rise over a cell east (g) and south (b),
// each 16 bits of the detail's units, the rises about 32768 (E22). The
// metres 65535 of those units stand for, and a sample's value in them: the
// detail is read in them, a value of 1 being 65535 units over the lowest,
// and the samples' are read into them where it meets them (E86).
uniform int u_heightfieldDetail;
uniform usampler2D u_heightfieldDetailChunks;
uniform sampler2DArray u_heightfieldDetailSamples;
uniform float u_heightfieldDetailMetres;
uniform int u_heightfieldDetailChunkSamples;
uniform ivec2 u_heightfieldDetailChunkCount;
uniform float u_heightfieldDetailRange;
uniform float u_heightfieldSampleScale;
// Whether a point's height is read between the detail's samples by
// Catmull-Rom (E22) or by the sampler's bilinear filter, and whether the
// ground is lit per pixel from the detail's rises or from its normal at the
// vertices (set_raster_debug's heightfieldCubic and heightfieldPixelNormals).
uniform int u_heightfieldCubic;
uniform int u_heightfieldPixelNormals;
// Whether the samples' normal is read half a sample either way (E40) or off
// a spline through them (E80, the picture's; set_raster_debug's
// heightfieldSmoothNormals off is the half sample).
uniform int u_heightfieldSharpNormals;
// Whether a level coarser than the detail reads the detail's heights spread
// over its quads (E49) or at each point's own place alone
// (set_raster_debug's heightfieldSpread).
uniform int u_heightfieldSpread;
// The fine window (Heightfield.h, E58): samples a quarter of a detail sample
// across, in a square round the camera, kept in one texture laid over the
// world as a torus (a sample at its place across the heightfield, wrapped).
// A texel is a sample's height at its square's middle (r); the height its
// ground is drawn at at its square's corner of least X and Z, banked (g); how
// much of its square stands over the bank's foot (b); and how much of it is
// drawn from the fine samples at all (a); g and b times a, so their mean
// over several is the present ones'. Its levels halve it: the third is a
// texel a detail sample. Whether it is read; a sample's width; the texture's
// side; the world's X and Z of the first texel's corner, a whole number of
// windows under the window's own, so a place counted from it is never under
// zero; the distances from the camera along the ground it is drawn whole
// within and not past; its bank's floor, foot and top in world metres up
// (none where the foot is not over the floor); its bank's light: how much of
// the sun the fine ground's own shadow takes (x), how much of the fill light
// a bank's foot loses (y), how much of the sun the ground beside it has a
// bank's face turned from the sun may lose (z) and how much more than that
// ground a face turned to the sun may take (w; under 0, any); and whether a
// pixel follows its view ray to the banked ground. Its two heights count
// from its base, in metres over the lowest, in the detail's units (E86).
uniform int u_heightfieldFine;
uniform sampler2D u_heightfieldFineSamples;
uniform float u_heightfieldFineMetres;
uniform float u_heightfieldFineSide;
uniform vec2 u_heightfieldFineAnchor;
uniform vec2 u_heightfieldFineReach;
uniform vec3 u_heightfieldFineBank;
uniform vec4 u_heightfieldFineBankLight;
uniform int u_heightfieldFineMarch;
uniform float u_heightfieldFineBase;
// Its nodes (E58): whether the nodes this draw brings are fine ones, each a
// sixteenth of a node of the detail's own level, drawn a fine sample a quad;
// the distances from the eye their ground gives way to the detail's between;
// and the distances that level's own points slide between, which a fine
// point that has given way whole is drawn by.
uniform int u_heightfieldFineNodes;
uniform vec2 u_heightfieldFineNodeReach;
uniform vec2 u_heightfieldFineMorph;
// A fine sample's share of a detail sample's side, the level of the texture
// whose texels are detail samples, and how many fine quads from a node that
// is not drawn fine a fine node's ground gives way over: one detail quad.
const float kHeightfieldFinePerDetail = 4.0;
const int kHeightfieldFineShareLevel = 2;
const float kHeightfieldFineBand = 4.0;

// A heightfield's rise (sands-engine.md E81 e): a point of its middle line
// in world x and z with its way, a unit; and its half width, its height and
// the width of the slope at each edge, a height of 0 for none.
uniform vec4 u_heightfieldRise;
uniform vec3 u_heightfieldRiseShape;

)GLSL"
        // A literal of its own: MSVC takes at most 16 KB in one.
        R"GLSL(// What lies past its sides (sands-engine.md E90, Heightfield.h's
// HeightfieldBeyond): drawn (x 1, else 0), the shore's height at the side
// (y), the face's fall a metre (z) and its crest's width (w); its foot's
// rounding; and the shore's bends, each its distance out, its change of
// slope and its half width.
uniform vec4 u_heightfieldBeyond;
uniform float u_heightfieldBeyondFoot;
uniform int u_heightfieldBeyondBendCount;
uniform vec3 u_heightfieldBeyondBends[8];

// The nearest point of the samples' own square to a point: the point
// itself on it.
vec2 HeightfieldSideOf(vec2 ground)
{
    vec2 extent = (u_heightfieldSize - 1.0) * u_heightfieldSampleMetres;
    return clamp(ground, u_heightfieldOrigin, u_heightfieldOrigin + extent);
}

// Whether a point lies past the sides with ground drawn there.
bool HeightfieldIsBeyond(vec2 ground)
{
    return u_heightfieldBeyond.x > 0.5 && ground != HeightfieldSideOf(ground);
}

// A bend's share of the shore: none before it, the line after it, a
// parabola over `halfWidth` either side.
float HeightfieldBeyondRamp(float at, float halfWidth, out float slope)
{
    if (at <= -halfWidth)
    {
        slope = 0.0;
        return 0.0;
    }
    if (at >= halfWidth)
    {
        slope = 1.0;
        return at;
    }
    slope = (at + halfWidth) / (2.0 * halfWidth);
    return (at + halfWidth) * (at + halfWidth) / (4.0 * halfWidth);
}

// The ground `past` metres out from a side whose nearest point stands at
// `sideHeight`, and its slope out from the side: the higher of the face
// falling from the side and the shore, rounded where they meet (as
// Heightfield::BeyondHeight has it).
float HeightfieldBeyondHeight(float sideHeight, float past, out float slope)
{
    float shore = u_heightfieldBeyond.y;
    float shoreSlope = 0.0;
    for (int bend = 0; bend < u_heightfieldBeyondBendCount; bend++)
    {
        vec3 at = u_heightfieldBeyondBends[bend];
        float rampSlope;
        shore += at.y * HeightfieldBeyondRamp(past - at.x, max(at.z, 1.0e-3), rampSlope);
        shoreSlope += at.y * rampSlope;
    }
    float crest = max(u_heightfieldBeyond.w, 1.0e-3);
    float face = (past < crest) ? sideHeight - u_heightfieldBeyond.z * past * past / (2.0 * crest)
                                : sideHeight - u_heightfieldBeyond.z * (past - 0.5 * crest);
    float faceSlope = -u_heightfieldBeyond.z * min(past / crest, 1.0);
    float foot = max(u_heightfieldBeyondFoot, 1.0e-3);
    float apart = abs(face - shore);
    bool isFace = face >= shore;
    float height = isFace ? face : shore;
    slope = isFace ? faceSlope : shoreSlope;
    if (apart < foot)
    {
        float share = (foot - apart) / (2.0 * foot);
        height += (foot - apart) * (foot - apart) / (4.0 * foot);
        slope = mix(slope, isFace ? shoreSlope : faceSlope, share);
    }
    return height;
}
)GLSL"
        // A literal of its own: MSVC takes at most 16 KB in one.
        R"GLSL(

// How much higher than its samples the ground stands at a point for its
// rise. Every pass that draws the ground adds it to its points, and what a
// pixel reads of the ground's own height takes it off again. `inset` is how
// far apart the points it is asked for are: the rise is that much narrower
// to either side, so the ground drawn between a lifted point and the next
// one out never stands past the rise's own edge (a slab laid there hides
// it), however coarse the level.
float HeightfieldRise(vec2 ground, float inset)
{
    if (u_heightfieldRiseShape.y <= 0.0 || HeightfieldIsBeyond(ground))
    {
        return 0.0;
    }
    vec2 fromPoint = ground - u_heightfieldRise.xy;
    float across = abs(dot(fromPoint, vec2(u_heightfieldRise.w, -u_heightfieldRise.z)));
    float fromEdge = u_heightfieldRiseShape.x - inset - across;
    return u_heightfieldRiseShape.y * clamp(fromEdge / max(u_heightfieldRiseShape.z, 1.0e-4), 0.0, 1.0);
}

// The samples' value at a point, 0 to 1: between them, the edge's past them.
float HeightfieldSampleValue(vec2 ground)
{
    vec2 sampleAt = (ground - u_heightfieldOrigin) / u_heightfieldSampleMetres;
    return texture(u_heightfieldSamples, (sampleAt + 0.5) / u_heightfieldSize).r;
}

// A chunk's base as its entry holds it, as a detail value (E86).
float HeightfieldDetailBase(uint bits)
{
    return float(int(bits)) / 65535.0;
}

// The middle of a detail sample's square, by its place across the
// heightfield.
vec2 HeightfieldDetailCentre(ivec2 place)
{
    return u_heightfieldOrigin + (vec2(place) + 0.5) * u_heightfieldDetailMetres;
}

// A detail texel by its sample's place across the heightfield, clamped to
// it: its chunk's, its height over the lowest (E86), or, where the chunk has
// none, the samples' at the sample's middle, with the rises the samples have
// there, both in the detail's units. The chunk by floats, which are exact
// here, since a GPU divides integers slowly.
vec4 HeightfieldDetailTexel(ivec2 place)
{
    int side = u_heightfieldDetailChunkSamples;
    place = clamp(place, ivec2(0), u_heightfieldDetailChunkCount * side - 1);
    ivec2 chunk = ivec2(floor((vec2(place) + 0.5) / float(side)));
    uvec2 entry = texelFetch(u_heightfieldDetailChunks, chunk, 0).rg;
    if (entry.x == 0u)
    {
        vec2 centre = HeightfieldDetailCentre(place);
        vec2 east = vec2(u_heightfieldDetailMetres, 0.0);
        vec2 south = vec2(0.0, u_heightfieldDetailMetres);
        float riseEast = 0.5 * (HeightfieldSampleValue(centre + east) - HeightfieldSampleValue(centre - east));
        float riseSouth = 0.5 * (HeightfieldSampleValue(centre + south) - HeightfieldSampleValue(centre - south));
        return vec4(u_heightfieldSampleScale * HeightfieldSampleValue(centre),
                    u_heightfieldSampleScale * riseEast + 32768.0 / 65535.0,
                    u_heightfieldSampleScale * riseSouth + 32768.0 / 65535.0, 0.0);
    }
    vec4 texel = texelFetch(u_heightfieldDetailSamples, ivec3(place - chunk * side, int(entry.x) - 1), 0);
    texel.r += HeightfieldDetailBase(entry.y);
    return texel;
}

// The detail's texel between the four samples round a point (bilinear), as
// Heightfield::HeightAt reads a height; a point whose four lie in one chunk
// looks its chunk up once and reads the four by the sampler's own filter
// (E19c). `isDetail` is false where that chunk keeps none, and the point is
// the samples' alone.
vec4 HeightfieldDetailRead(vec2 ground, out bool isDetail)
{
    isDetail = true;
    int side = u_heightfieldDetailChunkSamples;
    vec2 position = (ground - u_heightfieldOrigin) / u_heightfieldDetailMetres - 0.5;
    vec2 cornerFloor = floor(position);
    ivec2 corner = ivec2(cornerFloor);
    vec2 within = position - cornerFloor;
    ivec2 chunk = ivec2(floor((cornerFloor + 0.5) / float(side)));
    ivec2 cornerWithin = corner - chunk * side;
    if (all(greaterThanEqual(cornerWithin, ivec2(0))) && all(lessThanEqual(cornerWithin, ivec2(side - 2))) &&
        all(greaterThanEqual(chunk, ivec2(0))) && all(lessThan(chunk, u_heightfieldDetailChunkCount)))
    {
        uvec2 entry = texelFetch(u_heightfieldDetailChunks, chunk, 0).rg;
        if (entry.x == 0u)
        {
            isDetail = false;
            return vec4(u_heightfieldSampleScale * HeightfieldSampleValue(ground), 0.5, 0.5, 0.0);
        }
        vec2 inSlot = (vec2(cornerWithin) + 0.5 + within) / float(side);
        vec4 texel = texture(u_heightfieldDetailSamples, vec3(inSlot, float(entry.x - 1u)));
        texel.r += HeightfieldDetailBase(entry.y);
        return texel;
    }
    vec4 first = HeightfieldDetailTexel(corner);
    vec4 plusX = HeightfieldDetailTexel(corner + ivec2(1, 0));
    vec4 plusZ = HeightfieldDetailTexel(corner + ivec2(0, 1));
    vec4 plusBoth = HeightfieldDetailTexel(corner + ivec2(1, 1));
    return mix(mix(first, plusX, within.x), mix(plusZ, plusBoth, within.x), within.y);
}

// Catmull-Rom's weights over the four samples round a fraction.
vec4 HeightfieldCubicWeights(float t)
{
    float t2 = t * t;
    float t3 = t2 * t;
    return vec4(-0.5 * t3 + t2 - 0.5 * t, 1.5 * t3 - 2.5 * t2 + 1.0, -1.5 * t3 + 2.0 * t2 + 0.5 * t,
                0.5 * t3 - 0.5 * t2);
}

// A height between the detail's samples by Catmull-Rom over the sixteen
// round the point (E22): it passes through every sample, so a groove keeps
// its depth where its sample is, and bends between them, so a slope is
// one surface and not a hundred facets. Held within the sixteen's lowest
// and highest, which takes the ringing out of a step. The sixteen are read
// off one chunk's slot where they all lie in it, a texel at a time where
// they do not; a point whose sixteen lie in one chunk with no detail is the
// samples'. A detail value: 1 is 65535 of the detail's units (E86).
float HeightfieldCubicValue(vec2 ground, out bool isDetail)
{
    isDetail = true;
    int side = u_heightfieldDetailChunkSamples;
    vec2 position = (ground - u_heightfieldOrigin) / u_heightfieldDetailMetres - 0.5;
    vec2 cornerFloor = floor(position);
    ivec2 corner = ivec2(cornerFloor);
    vec2 within = position - cornerFloor;
    vec4 weightsX = HeightfieldCubicWeights(within.x);
    vec4 weightsZ = HeightfieldCubicWeights(within.y);
    ivec2 chunk = ivec2(floor((cornerFloor + 0.5) / float(side)));
    ivec2 cornerWithin = corner - chunk * side;
    bool isInOneChunk = all(greaterThanEqual(cornerWithin, ivec2(1))) &&
                        all(lessThanEqual(cornerWithin, ivec2(side - 3))) && all(greaterThanEqual(chunk, ivec2(0))) &&
                        all(lessThan(chunk, u_heightfieldDetailChunkCount));
    int layer = -1;
    float base = 0.0;
    if (isInOneChunk)
    {
        uvec2 entry = texelFetch(u_heightfieldDetailChunks, chunk, 0).rg;
        if (entry.x == 0u)
        {
            isDetail = false;
            return u_heightfieldSampleScale * HeightfieldSampleValue(ground);
        }
        layer = int(entry.x) - 1;
        base = HeightfieldDetailBase(entry.y);
    }
    float value = 0.0;
    float lowest = 1.0e30;
    float highest = -1.0e30;
    for (int row = 0; row < 4; row++)
    {
        float rowValue = 0.0;
        for (int column = 0; column < 4; column++)
        {
            ivec2 offset = ivec2(column - 1, row - 1);
            float sampled = (layer >= 0)
                               ? base + texelFetch(u_heightfieldDetailSamples, ivec3(cornerWithin + offset, layer), 0).r
                               : HeightfieldDetailTexel(corner + offset).r;
            lowest = min(lowest, sampled);
            highest = max(highest, sampled);
            rowValue += weightsX[column] * sampled;
        }
        value += weightsZ[row] * rowValue;
    }
    return clamp(value, lowest, highest);
}

// A point's height: between the detail's samples where its chunk keeps them
// (by Catmull-Rom, or by the sampler's bilinear filter with
// heightfieldCubic off), between the samples where it keeps none.
float HeightfieldHeight(vec2 ground)
{
    if (u_heightfieldDetail == 0)
    {
        return u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(ground);
    }
    bool isDetail;
    float value = (u_heightfieldCubic == 1) ? HeightfieldCubicValue(ground, isDetail)
                                            : HeightfieldDetailRead(ground, isDetail).r;
    return u_heightfieldLowest + u_heightfieldDetailRange * value;
}

// The detail's height at a point for a grid whose quads are `cells` of its
// samples across (E49), a detail value: the mean of `cells` by `cells` reads between
// the samples, a sample apart, about the point, each the mean of the four
// samples round it, so the heights within a quad either way of the point,
// most of those nearest. A grid coarser than the detail that read one sample
// a point drew a wall that crosses it at a slant as a zigzag, each point of
// its rim on the wall's top or on its foot by where it fell, and the sun, low,
// cast every tooth five times its height along the ground; read so, the wall
// is a slope a quad wide and its rim a line.
float HeightfieldSpreadValue(vec2 ground, float cells)
{
    int count = int(cells + 0.5);
    float sum = 0.0;
    for (int row = 0; row < count; row++)
    {
        for (int column = 0; column < count; column++)
        {
            vec2 place = ground + (vec2(float(column), float(row)) + 0.5 - 0.5 * cells) * u_heightfieldDetailMetres;
            bool isDetail;
            sum += HeightfieldDetailRead(place, isDetail).r;
        }
    }
    return sum / float(count * count);
}

)GLSL"
        // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
        R"GLSL(// A point's place in the fine window's texture (E58): a sample's middle is
// its texel's.
vec2 HeightfieldFineUv(vec2 ground)
{
    return (ground - u_heightfieldFineAnchor) / (u_heightfieldFineMetres * u_heightfieldFineSide);
}

// How much of the ground at a point is drawn from the fine samples, 0 to 1:
// the shares of the four detail samples round it, between their middles.
// Along a side of the square they make it is a straight line between the
// two; inside, two flat triangles, parted along the diagonal whose ends
// differ the more, so a lone sample's share falls away from it squarely, or,
// where neither differs more, along the one with the more share, so two
// samples that meet at a corner stay joined across it. Read so, and not by
// the sampler's filter, the points that slide by it turn no triangle over.
float HeightfieldFineShare(vec2 ground)
{
    vec2 position = (ground - u_heightfieldFineAnchor) / (kHeightfieldFinePerDetail * u_heightfieldFineMetres) - 0.5;
    vec2 cornerFloor = floor(position);
    ivec2 corner = ivec2(cornerFloor);
    vec2 within = position - cornerFloor;
    int wrap = int(u_heightfieldFineSide / kHeightfieldFinePerDetail) - 1;
    float first = texelFetch(u_heightfieldFineSamples, corner & wrap, kHeightfieldFineShareLevel).a;
    float plusX = texelFetch(u_heightfieldFineSamples, (corner + ivec2(1, 0)) & wrap, kHeightfieldFineShareLevel).a;
    float plusZ = texelFetch(u_heightfieldFineSamples, (corner + ivec2(0, 1)) & wrap, kHeightfieldFineShareLevel).a;
    float plusBoth = texelFetch(u_heightfieldFineSamples, (corner + ivec2(1, 1)) & wrap, kHeightfieldFineShareLevel).a;
    float along = abs(first - plusBoth);
    float across = abs(plusX - plusZ);
    if (along > across || (along == across && first + plusBoth >= plusX + plusZ))
    {
        return (within.y <= within.x) ? first + (plusX - first) * within.x + (plusBoth - plusX) * within.y
                                      : first + (plusZ - first) * within.y + (plusBoth - plusZ) * within.x;
    }
    return (within.x + within.y <= 1.0)
               ? first + (plusX - first) * within.x + (plusZ - first) * within.y
               : plusBoth + (plusZ - plusBoth) * (1.0 - within.x) + (plusX - plusBoth) * (1.0 - within.y);
}

// How far a fine node's ground has given way to the detail's at a point, 0
// its own to 2 the detail's: by how little of the ground there is drawn from
// the fine samples (`finePart`, handed back); by the point's distance from the
// eye, measured to the samples' height there (one read, the same in every
// pass); and by how near it lies to one of the eight nodes round its own
// that is not drawn fine. `point` is in fine quads from the node's corner;
// `mask` has a bit for each of the eight: 1, 2, 4 and 8 the sides toward -X,
// +X, -Z and +Z, 16, 32, 64 and 128 the corners at (-X, -Z), (+X, -Z),
// (-X, +Z) and (+X, +Z). A point two nodes share is given the same by both.
// Ground with no share has given way whole whatever else: nothing else is
// read for it.
float HeightfieldFineCoarsen(vec2 point, vec2 ground, float mask, out float finePart)
{
    finePart = HeightfieldFineShare(ground);
    if (finePart <= 0.0)
    {
        return 2.0;
    }
    float sampledHeight = u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(ground);
    float distanceToEye = length(vec3(ground.x, sampledHeight, ground.y) - u_heightfieldEye);
    float away = clamp((distanceToEye - u_heightfieldFineNodeReach.x) /
                           (u_heightfieldFineNodeReach.y - u_heightfieldFineNodeReach.x),
                       0.0, 1.0);
    int bits = int(mask + 0.5);
    vec2 high = vec2(kHeightfieldPatchQuads) - point;
    float far = 1.0e9;
    far = ((bits & 1) != 0) ? min(far, point.x) : far;
    far = ((bits & 2) != 0) ? min(far, high.x) : far;
    far = ((bits & 4) != 0) ? min(far, point.y) : far;
    far = ((bits & 8) != 0) ? min(far, high.y) : far;
    far = ((bits & 16) != 0) ? min(far, max(point.x, point.y)) : far;
    far = ((bits & 32) != 0) ? min(far, max(high.x, point.y)) : far;
    far = ((bits & 64) != 0) ? min(far, max(point.x, high.y)) : far;
    far = ((bits & 128) != 0) ? min(far, max(high.x, high.y)) : far;
    float given = max(away, 1.0 - clamp(far / kHeightfieldFineBand, 0.0, 1.0));
    return 2.0 * max(given, smoothstep(0.02, 0.98, 1.0 - finePart));
}

// `grid` is a point of the node's grid, 0 to kHeightfieldPatchQuads a side;
// `node` its corner (xy), size (z) and level (w, 0 for the samples' own,
// below it the finer ones) in world metres; `morph` the distances its
// points start (x) and end (y) sliding onto the next level's, measured to
// the samples' height there: one read, where the detail's are more, and
// the same in every pass that draws it (E19c). With detail, the grid
// stands half a detail sample over from the node's corner (E22): at the
// finest level a quad is a detail sample across, so every point of the
// grid is a sample's middle, and a groove one sample wide is drawn at its
// depth wherever it lies. A level coarser than that reads the detail spread
// over its quads (HeightfieldSpreadValue, E49), and a point sliding onto the
// next level's reads the two levels' heights by how far it has slid, the
// samples' for the level that meets theirs, so the ground does not step
// where two levels meet.
vec3 HeightfieldLevelVertex(vec2 grid, vec4 node, vec4 morph)
{
    float quadMetres = node.z / kHeightfieldPatchQuads;
    vec2 offset = (u_heightfieldDetail == 1) ? vec2(0.5 * u_heightfieldDetailMetres) : vec2(0.0);
    vec2 ground = node.xy + grid * quadMetres + offset;
    float sampledHeight = u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(ground);
    float distanceToEye = length(vec3(ground.x, sampledHeight, ground.y) - u_heightfieldEye);
    float amount = clamp((distanceToEye - morph.x) / (morph.y - morph.x), 0.0, 1.0);
    vec2 slid = grid - fract(grid * 0.5) * 2.0 * amount;
    vec2 extent = (u_heightfieldSize - 1.0) * u_heightfieldSampleMetres;
    vec2 unheld = node.xy + slid * quadMetres + offset;
    ground = clamp(unheld, u_heightfieldOrigin, u_heightfieldOrigin + extent);
    // Past the sides, where ground is drawn there (E90), the point stays
    // where it is and stands as the fall from its side's nearest point.
    if (u_heightfieldBeyond.x > 0.5 && unheld != ground)
    {
        float sideHeight = u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(ground);
        float slope;
        return vec3(unheld.x, HeightfieldBeyondHeight(sideHeight, length(unheld - ground), slope), unheld.y);
    }
    // A level of the samples' or coarser is drawn from them, and so is a
    // point of the level under it slid all the way onto it, where the two
    // meet: only the levels finer than the samples, which are all it shows
    // in, read the detail (E19c).
    bool isOnSamples = node.w >= 0.0 || (amount >= 1.0 && node.w >= -1.0);
    float height = 0.0;
    if (isOnSamples)
    {
        height = u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(ground);
    }
    else if (u_heightfieldSpread == 0)
    {
        height = HeightfieldHeight(ground);
        if (quadMetres < 1.5 * u_heightfieldDetailMetres)
        {
            height = mix(GroundLayerRoundedHeight(ground, height), height, amount);
        }
    }
    else
    {
        // The finest level's points, a detail sample apart, are drawn to a
        // ground layer's round edge where one lies on it (E57,
        // GroundLayerGlsl): its own heights there are a stair of its cells.
        // A coarser level reads them spread, a slope already, and a point
        // sliding onto it leaves the round edge as it slides.
        float cells = quadMetres / u_heightfieldDetailMetres;
        float own = (cells < 1.5) ? GroundLayerRoundedHeight(ground, HeightfieldHeight(ground))
                                  : u_heightfieldLowest + u_heightfieldDetailRange * HeightfieldSpreadValue(ground, cells);
        float next = own;
        if (amount > 0.0)
        {
            next = (node.w >= -1.0)
                       ? u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(ground)
                       : u_heightfieldLowest + u_heightfieldDetailRange * HeightfieldSpreadValue(ground, 2.0 * cells);
        }
        height = mix(own, next, amount);
    }
    return vec3(ground.x, height, ground.y);
}

)GLSL"
        // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
        R"GLSL(// A point of a fine node's grid (E58): `node` is the corner (xy), size (z) and
// level (w) of the node of the detail's own level it lies in, and `place`
// which of that node's fine nodes it is, counted from its corner along X and
// Z (xy), with the mask of those round it that are not drawn fine (z). The
// point is formed as that level forms its own, in its quads from its corner,
// so a point on both lattices is the same to the bit and no seam opens
// between a fine node and the detail's ground beside it. Where the ground is
// drawn from the fine samples the point reads the height baked for its
// corner. Toward a node that is not drawn fine, past the fine nodes' reach
// and where the ground is not drawn from the fine samples it gives way: its
// odd points slide onto the lattice twice as wide and those onto the
// detail's, each slide by how far the ground has given way where the one
// before left the point, so points that have met move on together; it reads
// the texture's level whose texels are as wide as its quads have become; and
// its height goes over to the detail's. A point that has given way whole is
// formed by the detail's own level's function: on that level's lattice it is
// that level's own point, so ground with no share inside a fine node is the
// very triangles that level draws; off it, which a point is only while a
// share is on its way in or out, it is a point of that level's ground.
vec3 HeightfieldFineVertex(vec2 grid, vec4 node, vec4 place)
{
    float quadMetres = node.z / kHeightfieldPatchQuads;
    float perQuad = 1.0 / kHeightfieldFinePerDetail;
    vec2 offset = vec2(0.5 * u_heightfieldDetailMetres);
    vec2 first = place.xy * kHeightfieldPatchQuads;
    vec2 index = first + grid;
    vec2 ground = node.xy + (index * perQuad) * quadMetres + offset;
    vec4 levelMorph = vec4(u_heightfieldFineMorph, 0.0, 0.0);
    float finePart = 0.0;
    float coarsen = HeightfieldFineCoarsen(grid, ground, place.z, finePart);
    if (finePart <= 0.0)
    {
        // None of the four detail samples round it has a share, and so
        // nowhere between them has: both slides are whole, onto the
        // lattice's point at or under its own.
        return HeightfieldLevelVertex(floor(index * perQuad), node, levelMorph);
    }
    if (coarsen > 0.0)
    {
        index -= fract(index * 0.5) * 2.0 * min(coarsen, 1.0);
        ground = node.xy + (index * perQuad) * quadMetres + offset;
        coarsen = HeightfieldFineCoarsen(index - first, ground, place.z, finePart);
        vec2 wide = index * 0.5;
        index = (wide - fract(wide * 0.5) * 2.0 * clamp(coarsen - 1.0, 0.0, 1.0)) * 2.0;
        ground = node.xy + (index * perQuad) * quadMetres + offset;
        coarsen = HeightfieldFineCoarsen(index - first, ground, place.z, finePart);
    }
    if (coarsen >= 2.0)
    {
        return HeightfieldLevelVertex(index * perQuad, node, levelMorph);
    }
    vec2 extent = (u_heightfieldSize - 1.0) * u_heightfieldSampleMetres;
    ground = clamp(ground, u_heightfieldOrigin, u_heightfieldOrigin + extent);
    vec2 corner = HeightfieldFineUv(ground) + vec2(0.5 / u_heightfieldFineSide);
    vec4 fine = textureLod(u_heightfieldFineSamples, corner, coarsen);
    if (coarsen > 0.0)
    {
        // A level above the first holds the mean of the corners round the
        // point that have a share, which on a slope stands to one side of it
        // where the share ends beside it: there the point reads its own
        // corner. A corner with no share of its own (the far side of the
        // last sample that has one) is the detail's.
        vec4 own = textureLod(u_heightfieldFineSamples, corner, 0.0);
        fine = (fine.a < 0.98 * own.a) ? own : fine;
        fine = (own.a > 0.001) ? fine : vec4(0.0);
    }
    float share = (fine.a > 0.001) ? 1.0 - 0.5 * coarsen : 0.0;
    float height = u_heightfieldLowest + u_heightfieldFineBase + u_heightfieldDetailRange * fine.g / max(fine.a, 0.001);
    if (share < 1.0)
    {
        height = mix(GroundLayerRoundedHeight(ground, HeightfieldHeight(ground)), height, share);
    }
    return vec3(ground.x, height, ground.y);
}

// A grid point's world position: a fine node's (E58), `morph` then its place
// among its node's fine nodes and its mask, or a level's.
vec3 HeightfieldVertex(vec2 grid, vec4 node, vec4 morph)
{
    if (u_heightfieldFineNodes == 1)
    {
        return HeightfieldFineVertex(grid, node, morph);
    }
    return HeightfieldLevelVertex(grid, node, morph);
}

// A cubic B-spline's weights for the four knots round a fraction, and their
// slopes a knot.
vec4 HeightfieldSplineWeights(float t)
{
    float t2 = t * t;
    float t3 = t2 * t;
    return vec4(1.0 - 3.0 * t + 3.0 * t2 - t3, 3.0 * t3 - 6.0 * t2 + 4.0, -3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0, t3) / 6.0;
}

vec4 HeightfieldSplineSlopes(float t)
{
    float t2 = t * t;
    return vec4(-(1.0 - t) * (1.0 - t), 3.0 * t2 - 4.0 * t, -3.0 * t2 + 2.0 * t + 1.0, t2) * 0.5;
}

// Where the ground is lit, a pixel at a time, with no detail under it: the
// normal of a smooth surface through the samples (E80). A cubic B-spline
// whose knots stand two samples apart, each the mean of the four samples
// round it (one read between them, the sampler's own filter), its slope
// worked out exactly from the sixteen knots round the pixel. The ground
// between the samples is bilinear, so its slope jumps at every line of
// their lattice, and a brink that lies across the lattice stands on one row
// of samples for a few metres and then on the next: read half a sample
// either way (E40, for a brink lit as a line; heightfieldSmoothNormals off)
// the light and the shade met in a line that went down a ridge in steps,
// some 15 cm of them, which a ground layer's shade, an edge since E70, drew
// as a stair; a whole sample either way (E79) they were 11 cm. The spline
// is smooth twice over and takes in the samples within two metres, so its
// slope has no step in it: the edge strays some 5 cm from a line, as the
// brink's own bends do. A turn is spread over three metres or so, and it is
// the shade's edge that draws the brink's line.
vec3 HeightfieldNormal(vec2 ground)
{
    if (HeightfieldIsBeyond(ground))
    {
        // Past the sides (E90): the fall's own slope, out from the side.
        vec2 side = HeightfieldSideOf(ground);
        vec2 outward = ground - side;
        float past = length(outward);
        float slope;
        HeightfieldBeyondHeight(u_heightfieldLowest + u_heightfieldRange * HeightfieldSampleValue(side), past, slope);
        vec2 way = outward / past;
        return normalize(vec3(-slope * way.x, 1.0, -slope * way.y));
    }
    if (u_heightfieldSharpNormals == 0)
    {
        vec2 inKnots = ((ground - u_heightfieldOrigin) / u_heightfieldSampleMetres - 0.5) * 0.5;
        vec2 first = floor(inKnots);
        vec2 within = inKnots - first;
        vec4 weightsX = HeightfieldSplineWeights(within.x);
        vec4 weightsZ = HeightfieldSplineWeights(within.y);
        vec4 slopesX = HeightfieldSplineSlopes(within.x);
        vec4 slopesZ = HeightfieldSplineSlopes(within.y);
        vec2 rise = vec2(0.0);
        for (int row = 0; row < 4; row++)
        {
            for (int column = 0; column < 4; column++)
            {
                // The knot's place: between its four samples.
                vec2 knot = first + vec2(float(column - 1), float(row - 1));
                float value = texture(u_heightfieldSamples, (2.0 * knot + 1.0) / u_heightfieldSize).r;
                rise += vec2(slopesX[column] * weightsZ[row], weightsX[column] * slopesZ[row]) * value;
            }
        }
        rise *= u_heightfieldRange / (2.0 * u_heightfieldSampleMetres);
        return normalize(vec3(-rise.x, 1.0, -rise.y));
    }
    float step = 0.5 * u_heightfieldSampleMetres;
    vec2 across = vec2(step, 0.0);
    vec2 along = vec2(0.0, step);
    float slopeX = u_heightfieldRange * (HeightfieldSampleValue(ground + across) - HeightfieldSampleValue(ground - across));
    float slopeZ = u_heightfieldRange * (HeightfieldSampleValue(ground + along) - HeightfieldSampleValue(ground - along));
    return normalize(vec3(-slopeX, 2.0 * step, -slopeZ));
}

// From the detail's rises, between the four texels round the pixel (E22):
// where the ground is lit, a pixel at a time, one filtered read where the
// four lie in one chunk, so a slope's shading is as fine as the detail
// and bends with it, not with the grid it is drawn on. Where the pixel's
// chunk keeps no detail, the samples'.
vec3 HeightfieldPixelNormal(vec2 ground)
{
    if (HeightfieldIsBeyond(ground))
    {
        return HeightfieldNormal(ground);
    }
    bool isDetail;
    vec4 texel = HeightfieldDetailRead(ground, isDetail);
    if (!isDetail)
    {
        return HeightfieldNormal(ground);
    }
    vec2 rises = (texel.gb * 65535.0 - 32768.0) * (u_heightfieldDetailRange / 65535.0);
    return normalize(vec3(-rises.x, u_heightfieldDetailMetres, -rises.y));
}

)GLSL"
        // A literal of its own: MSVC takes at most 16 KB in one.
        R"GLSL(// A rise under what the ground holds (E81 h). A game whose ground is sand
// lying on the rise keeps the sand thinner there by the rise's height, so
// that its top is as smooth as if nothing lay under it. Its samples then
// hold a trough the shape of the rise, sampled where the samples are, and
// the rise must be added back the same way, between the same samples, or
// the two differ within a sample of each edge and the edge shows as a ridge
// and a line of shade along the whole rise. This is the rise between the
// four points of a lattice round a point (bilinear), the lattice's first
// point and its spacing given. A point of the lattice that holds nothing
// (the heightfield's lowest: bare ground, which a slab on the rise hides)
// counts for no rise: nothing was made thinner there, and the ground beside
// a bare rise must not climb toward it. `isDetail` says the lattice is the
// detail's, whose points are its texels.
float HeightfieldRiseAtNode(vec2 node, bool isDetail)
{
    float rise = HeightfieldRise(node, 0.0);
    if (rise <= 0.0)
    {
        return 0.0;
    }
    float held = isDetail ? u_heightfieldDetailRange *
                                HeightfieldDetailTexel(ivec2(floor((node - u_heightfieldOrigin) / u_heightfieldDetailMetres))).r
                          : u_heightfieldRange * HeightfieldSampleValue(node);
    return rise * smoothstep(0.002, 0.02, held);
}

float HeightfieldRiseBetween(vec2 ground, vec2 first, float spacing, bool isDetail)
{
    vec2 position = (ground - first) / spacing;
    vec2 corner = floor(position);
    vec2 within = position - corner;
    vec2 at = first + corner * spacing;
    float low = mix(HeightfieldRiseAtNode(at, isDetail), HeightfieldRiseAtNode(at + vec2(spacing, 0.0), isDetail), within.x);
    float high = mix(HeightfieldRiseAtNode(at + vec2(0.0, spacing), isDetail),
                     HeightfieldRiseAtNode(at + vec2(spacing), isDetail), within.x);
    return mix(low, high, within.y);
}

// How far a point is from the rise's middle line, and whether it is within
// `reach` of either of its edges' slopes, where the rise is neither none nor
// whole.
bool HeightfieldRiseIsNearEdge(vec2 ground, float reach, out float across)
{
    vec2 fromPoint = ground - u_heightfieldRise.xy;
    across = abs(dot(fromPoint, vec2(u_heightfieldRise.w, -u_heightfieldRise.z)));
    return across < u_heightfieldRiseShape.x + reach && across > u_heightfieldRiseShape.x - u_heightfieldRiseShape.z - reach;
}

// The rise under a point of the ground that holds `height` before it is
// lifted, drawn with points `spacing` apart. Bare ground (nothing over the
// heightfield's lowest) is lifted by the rise made narrower by the spacing,
// so it never stands out of a slab laid on the rise; ground that holds
// something is lifted by the rise between its own samples, the detail's
// where its chunk keeps them and the samples' where it keeps none.
float HeightfieldRiseUnder(vec2 ground, float height, float spacing)
{
    if (u_heightfieldRiseShape.y <= 0.0)
    {
        return 0.0;
    }
    float narrow = HeightfieldRise(ground, spacing);
    float held = smoothstep(0.002, 0.02, height - u_heightfieldLowest);
    if (held <= 0.0)
    {
        return narrow;
    }
    float across;
    float whole = HeightfieldRise(ground, 0.0);
    if (HeightfieldRiseIsNearEdge(ground, 2.0 * u_heightfieldSampleMetres, across))
    {
        bool isDetail = false;
        if (u_heightfieldDetail == 1)
        {
            HeightfieldDetailRead(ground, isDetail);
        }
        whole = isDetail ? HeightfieldRiseBetween(ground, u_heightfieldOrigin + 0.5 * u_heightfieldDetailMetres,
                                                  u_heightfieldDetailMetres, true)
                         : HeightfieldRiseBetween(ground, u_heightfieldOrigin, u_heightfieldSampleMetres, false);
    }
    return mix(narrow, whole, held);
}

// The rise's own slope along x and z at a point, as the normals read the
// ground's: over the detail's samples where the point's chunk keeps them,
// over the samples where it keeps none. Added to the slope the samples
// give, it takes the trough's edges out of the light.
vec2 HeightfieldRiseSlope(vec2 ground)
{
    float across;
    if (u_heightfieldRiseShape.y <= 0.0 || HeightfieldIsBeyond(ground) ||
        !HeightfieldRiseIsNearEdge(ground, 5.0 * u_heightfieldSampleMetres, across))
    {
        return vec2(0.0);
    }
    bool isDetail = false;
    if (u_heightfieldDetail == 1)
    {
        HeightfieldDetailRead(ground, isDetail);
    }
    // Where the samples light the ground off a spline through their knots
    // (E80, HeightfieldNormal), the rise's slope is that spline's too, each
    // knot the mean of the rise at its four samples.
    if (!isDetail && u_heightfieldSharpNormals == 0)
    {
        vec2 inKnots = ((ground - u_heightfieldOrigin) / u_heightfieldSampleMetres - 0.5) * 0.5;
        vec2 firstKnot = floor(inKnots);
        vec2 within = inKnots - firstKnot;
        vec4 weightsX = HeightfieldSplineWeights(within.x);
        vec4 weightsZ = HeightfieldSplineWeights(within.y);
        vec4 slopesX = HeightfieldSplineSlopes(within.x);
        vec4 slopesZ = HeightfieldSplineSlopes(within.y);
        vec2 rise = vec2(0.0);
        for (int row = 0; row < 4; row++)
        {
            for (int column = 0; column < 4; column++)
            {
                vec2 knot = firstKnot + vec2(float(column - 1), float(row - 1));
                vec2 corner = u_heightfieldOrigin + 2.0 * knot * u_heightfieldSampleMetres;
                float value = 0.25 * (HeightfieldRiseAtNode(corner, false) +
                                      HeightfieldRiseAtNode(corner + vec2(u_heightfieldSampleMetres, 0.0), false) +
                                      HeightfieldRiseAtNode(corner + vec2(0.0, u_heightfieldSampleMetres), false) +
                                      HeightfieldRiseAtNode(corner + vec2(u_heightfieldSampleMetres), false));
                rise += vec2(slopesX[column] * weightsZ[row], weightsX[column] * slopesZ[row]) * value;
            }
        }
        return rise / (2.0 * u_heightfieldSampleMetres);
    }
    vec2 first = isDetail ? u_heightfieldOrigin + 0.5 * u_heightfieldDetailMetres : u_heightfieldOrigin;
    float spacing = isDetail ? u_heightfieldDetailMetres : u_heightfieldSampleMetres;
    float step = isDetail ? spacing : ((u_heightfieldSharpNormals == 1) ? 0.5 * spacing : spacing);
    vec2 east = vec2(step, 0.0);
    vec2 south = vec2(0.0, step);
    return vec2(HeightfieldRiseBetween(ground + east, first, spacing, isDetail) -
                    HeightfieldRiseBetween(ground - east, first, spacing, isDetail),
                HeightfieldRiseBetween(ground + south, first, spacing, isDetail) -
                    HeightfieldRiseBetween(ground - south, first, spacing, isDetail)) /
           (2.0 * step);
}

// From the detail, `step` either way: at a vertex of a level finer than the
// samples, a quad apart, which the fragments blend (E19a); the way the
// ground was lit before E22, kept for pricing (heightfieldPixelNormals
// off).
vec3 HeightfieldDetailNormal(vec2 ground, float step)
{
    vec2 across = vec2(step, 0.0);
    vec2 along = vec2(0.0, step);
    float slopeX = HeightfieldHeight(ground + across) - HeightfieldHeight(ground - across);
    float slopeZ = HeightfieldHeight(ground + along) - HeightfieldHeight(ground - along);
    return normalize(vec3(-slopeX, 2.0 * step, -slopeZ));
}

vec2 HeightfieldUv(vec2 ground)
{
    vec2 extent = (u_heightfieldSize - 1.0) * u_heightfieldSampleMetres;
    vec2 within = (ground - u_heightfieldOrigin) / extent;
    return vec2(within.x, 1.0 - within.y);
}
)GLSL";
}

namespace HeightfieldGlsl
{
    std::string Source()
    {
        // A ground layer's grid first: a heightfield's finest points are
        // drawn to its round edge (GroundLayerRoundedHeight, E57).
        return GroundLayerGlsl::GridSource() + "const float kHeightfieldPatchQuads = " + std::to_string(PatchQuads) +
               ".0;\n" + kHeightfield;
    }

    void Locations::Find(GLuint program)
    {
        isOn = glGetUniformLocation(program, "u_heightfield");
        samples = glGetUniformLocation(program, "u_heightfieldSamples");
        origin = glGetUniformLocation(program, "u_heightfieldOrigin");
        sampleMetres = glGetUniformLocation(program, "u_heightfieldSampleMetres");
        size = glGetUniformLocation(program, "u_heightfieldSize");
        lowest = glGetUniformLocation(program, "u_heightfieldLowest");
        range = glGetUniformLocation(program, "u_heightfieldRange");
        eye = glGetUniformLocation(program, "u_heightfieldEye");
        isDetailOn = glGetUniformLocation(program, "u_heightfieldDetail");
        detailChunks = glGetUniformLocation(program, "u_heightfieldDetailChunks");
        detailSamples = glGetUniformLocation(program, "u_heightfieldDetailSamples");
        detailMetres = glGetUniformLocation(program, "u_heightfieldDetailMetres");
        detailChunkSamples = glGetUniformLocation(program, "u_heightfieldDetailChunkSamples");
        detailChunkCount = glGetUniformLocation(program, "u_heightfieldDetailChunkCount");
        detailRange = glGetUniformLocation(program, "u_heightfieldDetailRange");
        sampleScale = glGetUniformLocation(program, "u_heightfieldSampleScale");
        cubic = glGetUniformLocation(program, "u_heightfieldCubic");
        pixelNormals = glGetUniformLocation(program, "u_heightfieldPixelNormals");
        sharpNormals = glGetUniformLocation(program, "u_heightfieldSharpNormals");
        spread = glGetUniformLocation(program, "u_heightfieldSpread");
        fineOn = glGetUniformLocation(program, "u_heightfieldFine");
        fineSamples = glGetUniformLocation(program, "u_heightfieldFineSamples");
        fineMetres = glGetUniformLocation(program, "u_heightfieldFineMetres");
        fineSide = glGetUniformLocation(program, "u_heightfieldFineSide");
        fineAnchor = glGetUniformLocation(program, "u_heightfieldFineAnchor");
        fineReach = glGetUniformLocation(program, "u_heightfieldFineReach");
        fineBank = glGetUniformLocation(program, "u_heightfieldFineBank");
        fineBankLight = glGetUniformLocation(program, "u_heightfieldFineBankLight");
        rise = glGetUniformLocation(program, "u_heightfieldRise");
        riseShape = glGetUniformLocation(program, "u_heightfieldRiseShape");
        beyond = glGetUniformLocation(program, "u_heightfieldBeyond");
        beyondFoot = glGetUniformLocation(program, "u_heightfieldBeyondFoot");
        beyondBendCount = glGetUniformLocation(program, "u_heightfieldBeyondBendCount");
        beyondBends = glGetUniformLocation(program, "u_heightfieldBeyondBends");
        fineMarch = glGetUniformLocation(program, "u_heightfieldFineMarch");
        fineBase = glGetUniformLocation(program, "u_heightfieldFineBase");
        fineNodes = glGetUniformLocation(program, "u_heightfieldFineNodes");
        fineNodeReach = glGetUniformLocation(program, "u_heightfieldFineNodeReach");
        fineMorph = glGetUniformLocation(program, "u_heightfieldFineMorph");
    }

    void Locations::Use(const HeightfieldSpec& spec, const glm::vec3& cameraEye, bool isDetailInUse, bool isCubic,
                        bool isLitPerPixel, bool isLitSharply, const FineUse& fine) const
    {
        glUniform1i(isOn, 1);
        glUniform1i(cubic, isCubic ? 1 : 0);
        glUniform1i(pixelNormals, isLitPerPixel ? 1 : 0);
        glUniform1i(sharpNormals, isLitSharply ? 1 : 0);
        // Read here, so that every pass that draws it agrees (E49).
        glUniform1i(spread, RasterDebug().heightfieldSpread ? 1 : 0);
        glUniform1i(samples, SamplesUnit);
        glUniform2f(origin, spec.originX, spec.originZ);
        glUniform1f(sampleMetres, spec.sampleMetres);
        glUniform2f(size, static_cast<float>(spec.samplesX), static_cast<float>(spec.samplesZ));
        glUniform1f(lowest, spec.lowest);
        glUniform1f(range, spec.range);
        // The detail's own units (E86), every pass the same.
        const float heldRange = Heightfield::DetailRangeOf(spec);
        glUniform1f(detailRange, heldRange);
        glUniform1f(sampleScale, spec.range / heldRange);
        // Its rise (E81 e), the same in every pass that draws it.
        const float riseRadians = glm::radians(spec.riseDegrees);
        glUniform4f(rise, spec.riseX, spec.riseZ, std::sin(riseRadians), std::cos(riseRadians));
        glUniform3f(riseShape, spec.riseHalfWidthMetres, spec.riseMetres, spec.riseEdgeMetres);
        // What lies past its sides (E90), the same in every pass.
        const HeightfieldBeyond& past = spec.beyond;
        glUniform4f(beyond, past.isDrawn ? 1.0f : 0.0f, past.shoreMetres, past.faceSlope, past.crestMetres);
        glUniform1f(beyondFoot, past.footMetres);
        glUniform1i(beyondBendCount, past.isDrawn ? past.bendCount : 0);
        if (past.isDrawn && past.bendCount > 0)
        {
            glUniform3fv(beyondBends, past.bendCount, glm::value_ptr(past.bends[0]));
        }
        glUniform3fv(eye, 1, glm::value_ptr(cameraEye));
        bool hasDetail = isDetailInUse && spec.detailChunkSamples > 0;
        glUniform1i(isDetailOn, hasDetail ? 1 : 0);
        if (hasDetail)
        {
            glUniform1f(detailMetres, spec.detailSampleMetres);
            glUniform1i(detailChunkSamples, spec.detailChunkSamples);
            // As the heightfield lays them: its finest nodes.
            glUniform2i(detailChunkCount, (spec.samplesX - 2) / Heightfield::NodeSamples + 1,
                        (spec.samplesZ - 2) / Heightfield::NodeSamples + 1);
        }
        // The fine window (E58), the same in every pass that draws it, as
        // the rest is: a pass that read it where another did not would cast
        // a shadow of other ground than is drawn.
        glUniform1i(fineNodes, 0);
        glUniform1i(fineOn, fine.isOn ? 1 : 0);
        if (fine.isOn)
        {
            glUniform1f(fineMetres, fine.sampleMetres);
            glUniform1f(fineSide, static_cast<float>(fine.side));
            glUniform2f(fineAnchor, fine.anchor.x, fine.anchor.y);
            glUniform2f(fineReach, fine.reach.x, fine.reach.y);
            glUniform3f(fineBank, fine.bank.x, fine.bank.y, fine.bank.z);
            glUniform4f(fineBankLight, fine.bankLight.x, fine.bankLight.y, fine.bankLight.z, fine.bankLight.w);
            glUniform1i(fineMarch, fine.isFollowed ? 1 : 0);
            glUniform1f(fineBase, fine.base);
            glUniform2f(fineNodeReach, fine.nodeReach.x, fine.nodeReach.y);
            glUniform2f(fineMorph, fine.morph.x, fine.morph.y);
        }
    }

    void Locations::UseFineNodes(bool areFine) const
    {
        glUniform1i(fineNodes, areFine ? 1 : 0);
    }

    void Locations::Stop() const
    {
        glUniform1i(isOn, 0);
        glUniform4f(beyond, 0.0f, 0.0f, 0.0f, 0.0f);
        glUniform1i(isDetailOn, 0);
        glUniform1i(fineOn, 0);
        glUniform1i(fineNodes, 0);
    }

    void Locations::Prepare() const
    {
        glUniform4f(beyond, 0.0f, 0.0f, 0.0f, 0.0f);
        glUniform1i(samples, SamplesUnit);
        glUniform1i(detailChunks, DetailChunksUnit);
        glUniform1i(detailSamples, DetailSamplesUnit);
        glUniform1i(fineSamples, FineSamplesUnit);
        glUniform1i(isOn, 0);
        glUniform1i(isDetailOn, 0);
        glUniform1i(fineOn, 0);
        glUniform1i(fineNodes, 0);
    }
}
