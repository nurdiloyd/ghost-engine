#include "Contexts/Game/GroundLayerGlsl.h"

namespace
{
    const char* kGroundLayerGrid = R"GLSL(// A ground layer's grid (GroundLayer.h): whether one lies on what is drawn;
// which chunk is Full, Bare or in which slot (a texel a chunk: 0 Full, 1
// Bare, the slot plus 2, and 65535 for a Partial chunk that keeps no
// texels) and, beside it, the slot of its marks (0 none, the slot plus 1);
// a Partial chunk's texels, its slot of the array; every chunk's coverage
// side by side, filtered; the grid's corner, a texel's width, a chunk's
// texels a side and the chunks across X and Z; how deep the layer is where
// it is whole; the thickness past the grid, 1 for Full and 0 for Bare; and
// where it begins, in world metres (E19d, E52).
uniform int u_hasGroundLayer;
uniform usampler2D u_groundLayerChunks;
uniform sampler2DArray u_groundLayerTexels;
uniform sampler2D u_groundLayerCoverage;
uniform vec2 u_groundLayerOrigin;
uniform float u_groundLayerTexelMetres;
uniform int u_groundLayerTexelsPerChunk;
uniform ivec2 u_groundLayerChunkCount;
uniform float u_groundLayerDepth;
uniform float u_groundLayerBeyond;
uniform float u_groundLayerSidesFrom;
// Round (sands-engine.md E57): how wide the layer's lip is, in metres (0,
// none: its edge as E52 cuts it), and the distances from the camera its
// round edge fades out between, into E52's.
uniform float u_groundLayerLipMetres;
uniform vec2 u_groundLayerLipReach;
const uint kGroundLayerCoverageEntry = 65535u;

// The coverage at a point, in texels from the grid's corner.
float GroundLayerCoverage(vec2 texelPosition)
{
    vec2 extent = vec2(u_groundLayerChunkCount * u_groundLayerTexelsPerChunk);
    return textureLod(u_groundLayerCoverage, texelPosition / extent, 0.0).r;
}

// The chunk a texel is in. By floats, which are exact here, since a GPU
// divides integers slowly.
ivec2 GroundLayerChunkOf(ivec2 texel)
{
    return ivec2(floor((vec2(texel) + 0.5) / float(u_groundLayerTexelsPerChunk)));
}

// One texel's thickness, 0 to 1, and what lies past the grid beyond it.
float GroundLayerTexel(ivec2 texel)
{
    ivec2 extent = u_groundLayerChunkCount * u_groundLayerTexelsPerChunk;
    if (texel.x < 0 || texel.y < 0 || texel.x >= extent.x || texel.y >= extent.y)
    {
        return u_groundLayerBeyond;
    }
    ivec2 chunk = GroundLayerChunkOf(texel);
    uint entry = texelFetch(u_groundLayerChunks, chunk, 0).r;
    if (entry == 0u)
    {
        return 1.0;
    }
    if (entry == 1u)
    {
        return 0.0;
    }
    if (entry == kGroundLayerCoverageEntry)
    {
        return GroundLayerCoverage(vec2(texel) + 0.5);
    }
    ivec2 within = texel - chunk * u_groundLayerTexelsPerChunk;
    return texelFetch(u_groundLayerTexels, ivec3(within, int(entry) - 2), 0).r;
}

// A texel of those round a point: from the one slot they are all in, or,
// with no slot, as GroundLayerTexel finds it.
float GroundLayerTap(ivec2 texel, ivec2 chunkCorner, int slot)
{
    if (slot >= 0)
    {
        return texelFetch(u_groundLayerTexels, ivec3(texel - chunkCorner, slot), 0).r;
    }
    return GroundLayerTexel(texel);
}
)GLSL"
        // Two literals, which the compiler joins: MSVC takes at most 16 KB in one.
        R"GLSL(// A texel the smooth cover would lose, a lone bare one or a lone one of the
// layer, shows itself round its middle: whole within kGroundLayerLoneWithin
// of a texel from it and not past kGroundLayerLoneReach, and taken
// kGroundLayerLoneMargin past the cut there, so a lone texel is a round hole
// about three quarters of a texel across.
const float kGroundLayerLoneMargin = 0.2;
const float kGroundLayerLoneWithin = 0.22;
const float kGroundLayerLoneReach = 0.5;

// A cubic B-spline's weights over the four texels round a fraction, and how
// they change a texel.
vec4 GroundLayerSplineWeights(float t)
{
    float t2 = t * t;
    float t3 = t2 * t;
    float u = 1.0 - t;
    return vec4(u * u * u, 3.0 * t3 - 6.0 * t2 + 4.0, -3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0, t3) / 6.0;
}

vec4 GroundLayerSplineSlopes(float t)
{
    float t2 = t * t;
    float u = 1.0 - t;
    return vec4(-u * u, 3.0 * t2 - 4.0 * t, -3.0 * t2 + 2.0 * t + 1.0, t2) * 0.5;
}

// Where the sixteen texels round a point of the grid are read from (in
// texels from the first one's centre): the four it lies between and the
// twelve round them, `corner` the first of the middle four, `chunkCorner` its
// chunk's first texel and `slot` the chunk's texels' slot, -1 where each is
// read alone. 0 when they are to be read (GroundLayerTap); else no edge is
// near and nothing need be: 1 where every texel near is whole, 2 where every
// one is bare (the point's chunk says so, or its coverage does), 3 where the
// chunk is drawn from its coverage and keeps no texels.
int GroundLayerSixteenWhere(vec2 position, out ivec2 corner, out ivec2 chunkCorner, out int slot)
{
    corner = ivec2(0);
    chunkCorner = ivec2(0);
    slot = -1;
    vec2 extent = vec2(u_groundLayerChunkCount * u_groundLayerTexelsPerChunk);
    if (any(lessThan(position, vec2(-2.0))) || any(greaterThan(position, extent + 1.0)))
    {
        return (u_groundLayerBeyond > 0.5) ? 1 : 2;
    }
    vec2 cornerFloor = floor(position);
    corner = ivec2(cornerFloor);
    int side = u_groundLayerTexelsPerChunk;
    ivec2 chunk = GroundLayerChunkOf(corner);
    chunkCorner = chunk * side;
    ivec2 cornerWithin = corner - chunkCorner;
    if (all(greaterThanEqual(cornerWithin, ivec2(1))) && all(lessThanEqual(cornerWithin, ivec2(side - 3))) &&
        all(greaterThanEqual(chunk, ivec2(0))) && all(lessThan(chunk, u_groundLayerChunkCount)))
    {
        uint entry = texelFetch(u_groundLayerChunks, chunk, 0).r;
        if (entry < 2u)
        {
            return (entry == 0u) ? 1 : 2;
        }
        if (entry == kGroundLayerCoverageEntry)
        {
            return 3;
        }
        slot = int(entry) - 2;
    }
    // The coverage between its cells' middles is whole only where the four
    // cells round the point are, which hold every texel read here: most of a
    // cut chunk is still whole, and answers in this one read.
    float coverage = GroundLayerCoverage(position + 0.5);
    if (coverage > 0.9995)
    {
        return 1;
    }
    if (coverage < 0.0005)
    {
        return 2;
    }
    return 0;
}

// The sixteen texels round a point of the grid, row after row along +X, in
// `values` where GroundLayerSixteenWhere answers 0, which this answers.
int GroundLayerSixteen(vec2 position, out float values[16])
{
    ivec2 corner;
    ivec2 chunkCorner;
    int slot;
    int known = GroundLayerSixteenWhere(position, corner, chunkCorner, slot);
    if (known != 0)
    {
        return known;
    }
    for (int row = 0; row < 4; row++)
    {
        for (int column = 0; column < 4; column++)
        {
            values[row * 4 + column] = GroundLayerTap(corner + ivec2(column - 1, row - 1), chunkCorner, slot);
        }
    }
    return 0;
}

// The layer's edge read round (E57) from the sixteen texels round a point,
// `within` where it lies between the middle four. `smoothed` is its cover
// between the texels by a cubic B-spline (x), 0 to 1, and how that changes a
// texel along X and Z (yz): cut at half, a stair of texels along a slant is
// a line and a corner is round. `field` is what the layer is cut by, above 0
// the layer and below it the bare ground, with its change a texel (yz): the
// smooth cover less a half, and, where that would lose the point's own texel
// (a lone bare texel reads as covered at its very middle, a lone covered one
// as bare), that texel shown round its middle, as strongly as it takes.
void GroundLayerRound(vec2 within, float values[16], out vec3 smoothed, out vec3 field)
{
    vec4 weightsX = GroundLayerSplineWeights(within.x);
    vec4 weightsZ = GroundLayerSplineWeights(within.y);
    vec4 slopesX = GroundLayerSplineSlopes(within.x);
    vec4 slopesZ = GroundLayerSplineSlopes(within.y);
    float cover = 0.0;
    vec2 slope = vec2(0.0);
    for (int row = 0; row < 4; row++)
    {
        float rowValue = 0.0;
        float rowSlope = 0.0;
        for (int column = 0; column < 4; column++)
        {
            float value = values[row * 4 + column];
            rowValue += weightsX[column] * value;
            rowSlope += slopesX[column] * value;
        }
        cover += weightsZ[row] * rowValue;
        slope += vec2(weightsZ[row] * rowSlope, slopesZ[row] * rowValue);
    }
    smoothed = vec3(cover, slope);
    field = vec3(cover - 0.5, slope);

    // The point's own texel is one of the middle four, and the nine round it
    // are among the sixteen: the smooth cover at its middle is theirs.
    vec2 nearer = step(0.5, within);
    ivec2 own = ivec2(nearer) + 1;
    vec2 fromMiddle = within - nearer;
    float atMiddle = 0.0;
    for (int row = -1; row <= 1; row++)
    {
        for (int column = -1; column <= 1; column++)
        {
            float weight = ((row == 0) ? 4.0 : 1.0) * ((column == 0) ? 4.0 : 1.0);
            atMiddle += weight * values[(own.y + row) * 4 + own.x + column];
        }
    }
    atMiddle /= 36.0;
    // Only a texel that is whole or bare itself: one between the two is a
    // share of the layer, as a straightened stair's are (GroundLayerStraight),
    // and the smooth cover is its own.
    float ownSide = 2.0 * values[own.y * 4 + own.x] - 1.0;
    float lost = max(0.0, kGroundLayerLoneMargin - sign(ownSide) * (atMiddle - 0.5)) * smoothstep(0.75, 0.95, abs(ownSide));
    if (lost > 0.0)
    {
        float away = length(fromMiddle);
        field.x += sign(ownSide) * lost * (1.0 - smoothstep(kGroundLayerLoneWithin, kGroundLayerLoneReach, away));
        if (away > kGroundLayerLoneWithin && away < kGroundLayerLoneReach)
        {
            float span = kGroundLayerLoneReach - kGroundLayerLoneWithin;
            float along = (away - kGroundLayerLoneWithin) / span;
            field.yz -= sign(ownSide) * lost * (6.0 * along * (1.0 - along) / span) * fromMiddle / away;
        }
    }
}

// The smooth cover alone at a point of the grid (E57), 0 to 1. Each texel
// is summed as it is read, with no array of the sixteen (E109): inlined where
// a program holds much else, as the crumbs' (E106) is in the object
// program's, an array of sixteen took registers the whole program paid for,
// and on an RTX 2070 SUPER Sands' ground pass was 28 to 31 ms where 15 to
// 16 without it, the picture the same to the pixel.
float GroundLayerSmoothCover(vec2 position)
{
    ivec2 corner;
    ivec2 chunkCorner;
    int slot;
    int known = GroundLayerSixteenWhere(position, corner, chunkCorner, slot);
    if (known != 0)
    {
        return (known == 1) ? 1.0 : (known == 2) ? 0.0 : GroundLayerCoverage(position + 0.5);
    }
    vec2 within = position - floor(position);
    vec4 weightsX = GroundLayerSplineWeights(within.x);
    vec4 weightsZ = GroundLayerSplineWeights(within.y);
    float cover = 0.0;
    for (int row = 0; row < 4; row++)
    {
        float rowValue = 0.0;
        for (int column = 0; column < 4; column++)
        {
            rowValue += weightsX[column] * GroundLayerTap(corner + ivec2(column - 1, row - 1), chunkCorner, slot);
        }
        cover += weightsZ[row] * rowValue;
    }
    return cover;
}

// The height a heightfield's ground is drawn at under the layer's round edge
// (E57), `height` being its own there, at one of its finest points. The
// ground is drawn between the middles of its cells, so where a game takes
// the layer away a texel at a time its own heights are a stair along every
// slant, and seen low across the ground that stair shows as teeth along the
// edge, however the edge is painted. Where the layer is no thicker than its
// depth and its edge is near, the ground is drawn to what the layer is cut
// by instead: where the layer begins at the cut, half its depth under that
// where it is bare and half over it where it is whole. So the ground under
// the edge is a slope whose line of that height is the edge itself, and its
// outline and its shadow are the edge's and not the texels'.
float GroundLayerRoundedHeight(vec2 ground, float height)
{
    if (u_hasGroundLayer == 0 || u_groundLayerLipMetres <= 0.0)
    {
        return height;
    }
    float above = height - u_groundLayerSidesFrom;
    float thin = 1.0 - smoothstep(0.75 * u_groundLayerDepth, 1.5 * u_groundLayerDepth, above);
    if (thin <= 0.0)
    {
        return height;
    }
    vec2 position = (ground - u_groundLayerOrigin) / u_groundLayerTexelMetres - 0.5;
    float sixteen[16];
    if (GroundLayerSixteen(position, sixteen) != 0)
    {
        return height;
    }
    vec3 smoothed;
    vec3 field;
    GroundLayerRound(position - floor(position), sixteen, smoothed, field);
    float rounded = u_groundLayerSidesFrom + clamp(field.x, -0.5, 0.5) * u_groundLayerDepth;
    // Only as near the edge as the smooth cover falls short of whole: past
    // it the ground is its own again.
    float beside = 1.0 - smoothstep(0.9, 1.0, smoothed.x);
    return mix(height, rounded, thin * beside);
}
)GLSL";
}

namespace GroundLayerGlsl
{
    std::string GridSource()
    {
        return kGroundLayerGrid;
    }

    void GridLocations::Find(GLuint program)
    {
        hasLayer = glGetUniformLocation(program, "u_hasGroundLayer");
        chunks = glGetUniformLocation(program, "u_groundLayerChunks");
        texels = glGetUniformLocation(program, "u_groundLayerTexels");
        coverage = glGetUniformLocation(program, "u_groundLayerCoverage");
        origin = glGetUniformLocation(program, "u_groundLayerOrigin");
        texelMetres = glGetUniformLocation(program, "u_groundLayerTexelMetres");
        texelsPerChunk = glGetUniformLocation(program, "u_groundLayerTexelsPerChunk");
        chunkCount = glGetUniformLocation(program, "u_groundLayerChunkCount");
        depth = glGetUniformLocation(program, "u_groundLayerDepth");
        beyond = glGetUniformLocation(program, "u_groundLayerBeyond");
        sidesFrom = glGetUniformLocation(program, "u_groundLayerSidesFrom");
        lipMetres = glGetUniformLocation(program, "u_groundLayerLipMetres");
        lipReach = glGetUniformLocation(program, "u_groundLayerLipReach");
    }

    void GridLocations::Prepare() const
    {
        glUniform1i(chunks, ChunkUnit);
        glUniform1i(texels, TexelUnit);
        glUniform1i(coverage, CoverageUnit);
        glUniform1i(hasLayer, 0);
    }

    void GridLocations::Use(const GroundLayerSpec& spec) const
    {
        glUniform1i(hasLayer, 1);
        glUniform2f(origin, spec.originX, spec.originZ);
        glUniform1f(texelMetres, spec.texelMetres);
        glUniform1i(texelsPerChunk, spec.texelsPerChunkSide);
        glUniform2i(chunkCount, spec.chunksX, spec.chunksZ);
        glUniform1f(depth, spec.depthMetres);
        glUniform1f(beyond, (spec.beyond == GroundLayerChunkState::Full) ? 1.0f : 0.0f);
        glUniform1f(sidesFrom, spec.sidesFromMetres);
        glUniform1f(lipMetres, spec.standsOnLevelGround ? spec.lipMetres : 0.0f);
    }

    void GridLocations::Stop() const
    {
        glUniform1i(hasLayer, 0);
    }
}
