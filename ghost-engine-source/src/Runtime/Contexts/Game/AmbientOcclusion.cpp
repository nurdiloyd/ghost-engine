#include "Contexts/Game/AmbientOcclusion.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <string>

namespace
{
    // The units its passes read from. Each binding is put back as it was,
    // so these only have to differ from each other: 0 is every pass's
    // first, 5 the sky pass's (drawn before the colour pass), 2 a
    // heightfield's detail (drawn before this).
    constexpr int kFirstUnit = 0;
    constexpr int kSecondUnit = 5;
    constexpr int kThirdUnit = 2;
    constexpr int kFourthUnit = 3;
    constexpr int kFifthUnit = 4;
    constexpr int kUnitCount = 5;
    constexpr int kUnits[kUnitCount] = {kFirstUnit, kSecondUnit, kThirdUnit, kFourthUnit, kFifthUnit};

    // Where the taps reach at most, as a share of the half-size target's
    // height: a surface nearer the camera than the radius would cover is
    // crowded at a smaller scale, the radius cut to what this reaches there,
    // rather than read from a quarter of the screen.
    constexpr float kMostRadiusShareOfHeight = 0.1f;

    // The side of a tile the last pass draws, in the target's pixels: a
    // tile nothing darkens is not drawn at all, so Apple's GPUs, which load
    // and store every tile of the target a draw covers, never touch it.
    constexpr int kTilePixels = 16;

    const char* kVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // Each of the occlusion's texels' depth in metres along the camera's
    // axis: its pixel's first sample's, or at half size the nearest of the
    // four pixels' it covers, so a thin thing near the camera is not lost;
    // what nothing was drawn at is past any distance asked for, and still a
    // half float (the depth kept beside the occlusion is one). Every pass
    // after reads this one depth, so the taps and the texel they are taken
    // round agree on where a surface is.
    const char* kLinearFragmentShader = R"GLSL(#version 330 core
// The target's depth, every sample of it; a pixel's first is read.
uniform sampler2DMS u_depth;
// The projection's [2][2] and [3][2], which carry a depth back to metres.
uniform vec2 u_depthTerms;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform ivec2 u_fullSize;
// The target's pixels across one of the occlusion's texels: 1 or 2.
uniform int u_divisor;
out float Depth;
const float kNothingDrawn = 60000.0;

void main()
{
    ivec2 first = ivec2(gl_FragCoord.xy) * u_divisor;
    float nearest = u_depthEmpty;
    for (int up = 0; up < u_divisor; up++)
    {
        for (int across = 0; across < u_divisor; across++)
        {
            float found = texelFetch(u_depth, min(first + ivec2(across, up), u_fullSize - 1), 0).r;
            nearest = (u_depthEmpty > 0.5) ? min(nearest, found) : max(nearest, found);
        }
    }
    if (((nearest) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        Depth = kNothingDrawn;
        return;
    }
    Depth = min(u_depthTerms.y / (nearest * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x), kNothingDrawn);
}
)GLSL";

    // The occlusion, by horizons (Jimenez, Wu, Pesce and Jarabo, "Practical
    // Real-Time Strategies for Accurate Indirect Occlusion", 2016): through
    // each texel a few slices of the screen, turned for each texel by its
    // place in a pattern that repeats every two texels, and along each, both
    // ways, the highest thing found within the radius, its horizon. What of
    // the half circle over the surface the two horizons leave open, weighed
    // by the cosine to the normal, is the light that reaches it, worked out
    // exactly. A spiral of point taps (SAO's, which this was) found a thin
    // thing by luck, and drew a smear of uneven width beside a pipe on a
    // wall; a horizon is the same wherever the same thing stands as near, so
    // a crease is an even band. The depth and the normal are written beside
    // the occlusion, for the blur and the last pass to tell surfaces apart
    // by. Drawn twice: a first look at one texel in two each way, and the
    // whole where that found something.
    const char* kOcclusionFragmentShader = R"GLSL(#version 410 core
uniform sampler2D u_linear;
uniform vec2 u_size;
// The projection's [0][0] and [1][1], which carry a point out to its place.
uniform vec2 u_lensTerms;
uniform float u_radius;
uniform float u_pixelsPerMetre;
uniform float u_mostRadiusPixels;
// Whole to x metres, nothing past y.
uniform vec2 u_fade;
// The slices through a texel and the steps along each side of one
// (AmbientOcclusion::Settings).
uniform int u_slices;
uniform int u_steps;
// 1 to read each step's depth at the middle of the texel it falls in, as
// it was, and not between texels (AmbientOcclusion::Settings::stepsAtTexels).
uniform int u_stepsAtTexels;
// What the bias is times (AmbientOcclusion::Settings::biasScale).
uniform float u_biasScale;
// The points weighed between each step and the one before
// (AmbientOcclusion::Settings::between).
uniform int u_between;
// The fewest texels of the screen a band is drawn across
// (AmbientOcclusion::Settings::leastPixels); 0 for any.
uniform float u_leastPixels;
// A first look and the whole of it. The first look works out one texel in
// two each way (u_stride 2), with few slices and steps; the whole then works
// out every texel (u_stride 1) only where the four of the first look's
// nearest it found something crowded by half of what the last pass leaves
// out anyway (u_first is their picture, u_isSecond 1), and writes the rest
// open: most of a picture is open ground and flat walls, where all the
// slices and steps find nothing.
uniform int u_stride;
uniform int u_isSecond;
uniform sampler2D u_first;
// What is crowded by less than this the last pass does not darken
// (AmbientOcclusion::Settings::cut).
uniform float u_cut;
// The share of the radius a band is wide with no cut; with one, that less
// the cut. Measured on a wall under a roof: 0.26 of the radius at a cut of
// 0.2, 0.16 at 0.3, 0.06 at 0.4.
const float kBandShare = 0.46;
// The occlusion, the depth, and the surface's normal in the camera's space,
// folded into two numbers, for the blur and the last pass to tell two
// surfaces that meet apart: at a crease their depths are the same.
out vec4 Result;
const float kPi = 3.14159265;
const float kHalfPi = 1.57079633;
// The share of the radius, from its end, over which what is found counts
// for less, so nothing darkens at once as it comes within the radius.
const float kFalloffShare = 0.615;
// The texels of depth the four texels round a step may span and still be one
// surface, read between: a surface seen within some seven degrees of edge on
// spans more, and so does the gap from a thing to what stands behind it.
const float kOneSurfaceTexels = 8.0;

float DepthAt(ivec2 texel)
{
    return texelFetch(u_linear, clamp(texel, ivec2(0), ivec2(u_size) - 1), 0).r;
}

// A direction in two numbers, an octahedron's faces laid flat (Cigolle and
// others, "A Survey of Efficient Representations for Independent Unit
// Vectors", 2014): the half that faces along the camera's axis in the middle,
// the half that faces away folded out to the corners. The normal's across and
// up alone, which this was, lost which way it faces along the axis, and a
// surface seen away from the picture's middle may face either: the underside
// of a roof over a camera that looks down a little faces away, and was read
// back mirrored, a quarter of a right angle off its plane, so the blur let
// none of its own texels in and the last pass took its samples for the
// wall's.
vec2 Folded(vec3 direction)
{
    vec2 spread = direction.xy / (abs(direction.x) + abs(direction.y) + abs(direction.z));
    if (direction.z < 0.0)
    {
        spread = (1.0 - abs(spread.yx)) * vec2((spread.x >= 0.0) ? 1.0 : -1.0, (spread.y >= 0.0) ? 1.0 : -1.0);
    }
    return spread;
}

// A point in half-size texels, at its depth, in the camera's space.
vec3 PositionAt(vec2 point, float depth)
{
    vec2 device = point / u_size * 2.0 - 1.0;
    return vec3(device.x * depth / u_lensTerms.x, device.y * depth / u_lensTerms.y, -depth);
}

// Sixteen values in an order that repeats every four texels each way (a
// Bayer matrix): each texel's slices are turned, and its steps moved, by its
// place in the four by four it lies in, so the sixteen between them look
// every way, and the blur, whose weights over any four texels in a row sum
// the same, takes the pattern out whole. Interleaved gradient noise, which
// this was, repeats on no such grid, and the blur left its stripes: a
// hatching in every dark band.
const float kOrder[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
// Or four values that repeat every two texels, for a blur of three taps: a
// band a texel or two wide, a crease far away, is spread less by it.
const float kOrderOfFour[4] = float[](0.0, 2.0, 3.0, 1.0);
// The texels the pattern repeats over each way: 2 or 4
// (AmbientOcclusion::Settings::pattern).
uniform int u_pattern;

float Ordered(ivec2 cell)
{
    if (u_pattern == 2)
    {
        return (kOrderOfFour[(cell.x & 1) + 2 * (cell.y & 1)] + 0.5) / 4.0;
    }
    return (kOrder[(cell.x & 3) + 4 * (cell.y & 3)] + 0.5) / 16.0;
}

// The surface from a texel to its neighbour along an axis, on the side whose
// two texels lie in a line with it: where they say this texel's depth should
// be, were the three one flat surface, is nearer what it is. The nearer
// neighbour alone took the wrong side at a crease seen edge on: the first
// texel of a roof's underside is nearer in depth to the wall under it than to
// the underside's next, a texel being many centimetres deep there, and its
// normal was neither surface's, a different one along every step of the
// crease.
vec3 Along(ivec2 texel, ivec2 axis, vec2 centre, vec3 position, float depth)
{
    float ahead = DepthAt(texel + axis);
    float behind = DepthAt(texel - axis);
    float aheadMiss = abs(2.0 * ahead - DepthAt(texel + 2 * axis) - depth);
    float behindMiss = abs(2.0 * behind - DepthAt(texel - 2 * axis) - depth);
    return (aheadMiss < behindMiss) ? PositionAt(centre + vec2(axis), ahead) - position
                                    : position - PositionAt(centre - vec2(axis), behind);
}

// How high a point stands over the texel's, as the cosine of its angle from
// the view, counted less the nearer the radius's end it is, and never under
// `lowest`.
float Raised(vec3 toPoint, vec3 toCamera, float radius, float lowest)
{
    float distance = length(toPoint);
    float weight = clamp((radius - distance) / (kFalloffShare * radius), 0.0, 1.0);
    return mix(lowest, dot(toPoint / max(distance, 1.0e-5), toCamera), weight);
}

// The cosine of the horizon one way along a slice: of the angle from the
// view to the highest thing found, never under `lowest`, the surface's own.
float HorizonCosine(vec2 centre, vec3 position, vec3 toCamera, vec3 normal, vec2 along, float reachPixels,
                    float radius, float bias, float jitter, float lowest)
{
    float horizon = lowest;
    // The step before's point, from the texel's own: the texel's to begin
    // with, lowered as the steps' are.
    vec3 before = -normal * bias;
    bool wasNear = true;
    for (int stepIndex = 0; stepIndex < u_steps; stepIndex++)
    {
        // Nearer steps closer together: what is near counts for most. From a
        // texel away, the nearest there is anything else to read.
        float share = (float(stepIndex) + jitter) / float(u_steps);
        vec2 point = centre + along * (1.0 + (reachPixels - 1.0) * share * share);
        // The depth where the step falls, between texels, the four round it
        // mixed by how near each is, and not the depth at the middle of the
        // texel it falls in. A surface seen edge on, the underside of a roof
        // from the ground, is a few texels deep on the screen and many
        // centimetres a texel, and how much of it lies within the radius is
        // what darkens the wall under it: read at texels' middles, that
        // went by where the crease crossed the grid. Only where the four are
        // one surface: between a thing's edge and what stands behind it the
        // mix is a point on neither, which crowded what was behind in dots
        // along the edge, and there the step reads the texel it falls in.
        float found;
        vec4 four = textureGather(u_linear, point / u_size, 0);
        float nearest = min(min(four.x, four.y), min(four.z, four.w));
        float farthest = max(max(four.x, four.y), max(four.z, four.w));
        vec2 part = fract(point - 0.5);
        if (u_stepsAtTexels == 1 || farthest - nearest > kOneSurfaceTexels * nearest / u_pixelsPerMetre)
        {
            found = (part.y < 0.5) ? ((part.x < 0.5) ? four.w : four.z) : ((part.x < 0.5) ? four.x : four.y);
            point = floor(point) + 0.5;
        }
        else
        {
            found = mix(mix(four.w, four.z, part.x), mix(four.x, four.y, part.x), part.y);
        }
        // Lowered by the bias: a flat surface's own texels lie in it, but a
        // depth read back is not exact, and less so far away.
        vec3 toFound = PositionAt(point, found) - position - normal * bias;
        // And the surface between this step and the one before, a straight
        // line from the one to the other, weighed at a few points along it
        // with nothing more read. What crowds a point most is the part of a
        // surface where it is both high over the point and well within the
        // radius, and on a surface seen edge on that part is less than a
        // texel long: the steps fell on it or beside it, by their places and
        // the texel's, and the band along a crease was darker and lighter by
        // turns. Only where both ends are near: a line from the wall to
        // something far in front of it is no surface, and would shade the
        // wall round everything that stands before it.
        bool isNear = dot(toFound, toFound) < 2.25 * radius * radius;
        if (isNear && wasNear)
        {
            for (int pointBetween = 1; pointBetween <= u_between; pointBetween++)
            {
                vec3 between = mix(before, toFound, float(pointBetween) / float(u_between + 1));
                horizon = max(horizon, Raised(between, toCamera, radius, lowest));
            }
        }
        horizon = max(horizon, Raised(toFound, toCamera, radius, lowest));
        before = toFound;
        wasNear = isNear;
    }
    return horizon;
}

)GLSL"
    // (In two pieces: the compiler takes no piece of a string longer than
    // some sixteen thousand characters.)
    R"GLSL(
void main()
{
    ivec2 drawn = ivec2(gl_FragCoord.xy);
    ivec2 texel = drawn * u_stride;
    float depth = DepthAt(texel);
    float radiusPixels = min(u_radius * u_pixelsPerMetre / depth, u_mostRadiusPixels);
    if (depth >= u_fade.y || radiusPixels < 1.0)
    {
        Result = vec4(1.0, depth, 0.0, 0.0);
        return;
    }
    // The radius the steps reach at this depth, the asked one unless the
    // screen's cut it.
    float radius = radiusPixels * depth / u_pixelsPerMetre;
    vec2 centre = vec2(texel) + 0.5;
    vec3 position = PositionAt(centre, depth);

    vec3 alongX = Along(texel, ivec2(1, 0), centre, position, depth);
    vec3 alongY = Along(texel, ivec2(0, 1), centre, position, depth);
    // A sliver between two edges has no surface to speak of: it is taken
    // as facing the camera, rather than a normal of nothing.
    vec3 across = cross(alongX, alongY);
    float lengths = dot(alongX, alongX) * dot(alongY, alongY);
    vec3 toCamera = normalize(-position);
    vec3 normal = (lengths > 0.0 && dot(across, across) > 1.0e-6 * lengths) ? normalize(across) : toCamera;

    if (u_isSecond == 1)
    {
        // The four texels of the first look nearest this one: each looked
        // its own ways, so between them they looked most.
        ivec2 last = textureSize(u_first, 0) - 1;
        ivec2 low = clamp(texel / 2 - (1 - (texel & 1)), ivec2(0), last);
        ivec2 high = min(low + 1, last);
        float open = min(min(texelFetch(u_first, low, 0).r, texelFetch(u_first, ivec2(high.x, low.y), 0).r),
                         min(texelFetch(u_first, ivec2(low.x, high.y), 0).r, texelFetch(u_first, high, 0).r));
        // Half of what the last pass leaves out anyway, and never nothing:
        // the first look is a rough one.
        if (1.0 - open <= max(0.5 * u_cut, 0.02))
        {
            Result = vec4(1.0, depth, Folded(normal));
            return;
        }
    }

    float bias = (0.01 + 0.002 * depth) * u_biasScale;
    float sliceTurn = Ordered(drawn);
    float stepJitter = Ordered(drawn.yx + ivec2(1, 2));
    float open = 0.0;
    // The way on the screen to what crowds the point: each slice's direction
    // by how much more it found on that side than the other.
    vec2 toward = vec2(0.0);
    for (int slice = 0; slice < u_slices; slice++)
    {
        float angle = (float(slice) + sliceTurn) / float(u_slices) * kPi;
        vec2 along = vec2(cos(angle), sin(angle));
        // The slice's plane holds the view and this direction; the normal is
        // laid into it, and stands at `tilt` from the view, toward `along`
        // when positive.
        vec3 direction = vec3(along, 0.0);
        vec3 inPlane = direction - dot(direction, toCamera) * toCamera;
        vec3 axis = normalize(cross(inPlane, toCamera));
        vec3 laid = normal - axis * dot(normal, axis);
        float laidLength = length(laid);
        float tiltCosine = clamp(dot(laid, toCamera) / max(laidLength, 1.0e-5), 0.0, 1.0);
        float tilt = sign(dot(inPlane, laid)) * acos(tiltCosine);
        // Each slice's steps begin elsewhere, by the golden ratio: the two or
        // three slices of a texel that look nearly the same way then read
        // different places, and between them more of what they cross.
        float sliceJitter = fract(stepJitter + 0.618034 * float(slice));
        float forward = HorizonCosine(centre, position, toCamera, normal, along, radiusPixels, radius, bias,
                                      sliceJitter, cos(tilt + kHalfPi));
        float backward = HorizonCosine(centre, position, toCamera, normal, -along, radiusPixels, radius, bias,
                                       fract(sliceJitter + 0.5), cos(tilt - kHalfPi));
        float first = tilt + clamp(-acos(clamp(backward, -1.0, 1.0)) - tilt, -kHalfPi, kHalfPi);
        float second = tilt + clamp(acos(clamp(forward, -1.0, 1.0)) - tilt, -kHalfPi, kHalfPi);
        float sine = sin(tilt);
        float foundBehind = tiltCosine + 2.0 * first * sine - cos(2.0 * first - tilt);
        float foundAhead = tiltCosine + 2.0 * second * sine - cos(2.0 * second - tilt);
        open += laidLength * 0.25 * (foundBehind + foundAhead);
        // What each side would hold with nothing over it, less what it holds.
        float takenBehind = 2.0 * tiltCosine + (2.0 * tilt - kPi) * sine - foundBehind;
        float takenAhead = 2.0 * tiltCosine + (2.0 * tilt + kPi) * sine - foundAhead;
        toward += along * (laidLength * (takenAhead - takenBehind));
    }
    // How much is taken of what the point would hold with nothing over it.
    float crowded = 1.0 - clamp(open / float(u_slices), 0.0, 1.0);
    // A band too narrow for the screen is not drawn. Its width on the screen
    // is the radius as it lies along the surface toward what crowds the
    // point, times the share the cut leaves of it, and on a surface seen edge
    // on that way, the underside of a roof from the ground or the ground at
    // the foot of a far wall, or on anything far enough away, that is a texel
    // or two. A band so narrow is a row of texels dark or not by where the
    // row falls, a dash along every step of a slanted crease, however well it
    // is worked out, since it is worked out at one point a texel. It fades
    // as it narrows, and is gone at three quarters of the width it needs: at
    // 2.4 texels wide a band was found even and at 1.7 a row of dashes, on
    // the test model's eave from 8 m and from 12. What else was
    // tried there: a radius of more metres, as wide as the screen can hold,
    // which was a black line along the same steps; the slice that found the
    // most for the way to what crowds the point, which was as often one that
    // crossed the band aslant; and a smaller cut, a wider band of what is
    // weakly crowded, which is what the steps are least sure of that far.
    if (u_stride == 1 && u_leastPixels > 0.0 && dot(toward, toward) > 1.0e-8)
    {
        vec3 direction = vec3(normalize(toward), 0.0);
        vec3 inPlane = direction - dot(direction, toCamera) * toCamera;
        vec3 axis = normalize(cross(inPlane, toCamera));
        vec3 laid = normal - axis * dot(normal, axis);
        float covered = radiusPixels * clamp(dot(laid, toCamera) / max(length(laid), 1.0e-5), 0.0, 1.0);
        crowded *= smoothstep(0.75, 1.0, covered * max(kBandShare - u_cut, 0.05) / u_leastPixels);
    }
    float occlusion = 1.0 - clamp(crowded, 0.0, 1.0);
    Result = vec4(mix(occlusion, 1.0, smoothstep(u_fade.x, u_fade.y, depth)), depth, Folded(normal));
}
)GLSL";

    // A blur along one axis, a tent as wide as the occlusion's pattern
    // repeats, whose weights over that many texels in a row sum the same
    // wherever the row begins, so the pattern is gone after it. It keeps to
    // the texel's own surface: a tap counts by how near its point stands to
    // the plane through the texel's, so a surface seen edge on, whose texels
    // are far apart in depth, is still one surface, and by how alike the two
    // face, so the two sides of a crease, which lie in each other's planes
    // along it, are two. Each side keeps its own occlusion, and the last pass
    // gives each sample of a pixel its own side's. The taps are gathered by
    // their place in the pattern and each place counts alike, whichever of
    // its taps were let in: beside a crease the taps are all on one side, and
    // weighed as they came the texel's own place counted for more than the
    // others', the pattern not taken out but halved, rows dark and light by
    // turns along the crease. A place none of whose taps faces as the texel
    // does, on an edge with no sure normal, is filled by the planes alone,
    // rather than left out.
    const char* kBlurFragmentShader = R"GLSL(#version 330 core
uniform sampler2D u_occlusion;
uniform ivec2 u_step;
uniform ivec2 u_size;
// The projection's [0][0] and [1][1], which carry a point out to its place.
uniform vec2 u_lensTerms;
// The texels the occlusion's pattern repeats over each way.
uniform int u_pattern;
// How far from the texel's surface, in metres, a tap's point may stand and
// count at all.
uniform float u_apart;
out vec4 Result;

// A normal out of the two numbers the occlusion's pass folded it into.
vec3 NormalOf(vec2 folded)
{
    vec3 direction = vec3(folded, 1.0 - abs(folded.x) - abs(folded.y));
    if (direction.z < 0.0)
    {
        direction.xy = (1.0 - abs(direction.yx)) *
                       vec2((direction.x >= 0.0) ? 1.0 : -1.0, (direction.y >= 0.0) ? 1.0 : -1.0);
    }
    return normalize(direction);
}

vec3 PositionAt(vec2 point, float depth)
{
    vec2 device = point / vec2(u_size) * 2.0 - 1.0;
    return vec3(device.x * depth / u_lensTerms.x, device.y * depth / u_lensTerms.y, -depth);
}

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    vec4 middle = texelFetch(u_occlusion, texel, 0);
    // A texel wholly open is one the first look left out, or the sky: what
    // its neighbours could lend it is under what is drawn at all.
    if (middle.x >= 1.0)
    {
        Result = middle;
        return;
    }
    vec3 normal = NormalOf(middle.zw);
    vec3 position = PositionAt(vec2(texel) + 0.5, middle.y);
    // Far away a texel is wide and its surface less sure: more is let in.
    float apart = max(u_apart, 0.01 * middle.y);
    // By place in the pattern: a tap `tap` texels one way or the other is at
    // place `tap` or `u_pattern - tap`. The texel itself is place 0's only.
    float sums[4] = float[](0.0, 0.0, 0.0, 0.0);
    float totals[4] = float[](0.0, 0.0, 0.0, 0.0);
    float nearSums[4] = float[](0.0, 0.0, 0.0, 0.0);
    float nearTotals[4] = float[](0.0, 0.0, 0.0, 0.0);
    for (int tap = 1; tap < u_pattern; tap++)
    {
        for (int side = -1; side <= 1; side += 2)
        {
            ivec2 at = clamp(texel + u_step * (tap * side), ivec2(0), u_size - 1);
            int place = (side > 0) ? tap : u_pattern - tap;
            vec4 found = texelFetch(u_occlusion, at, 0);
            float off = abs(dot(normal, PositionAt(vec2(at) + 0.5, found.y) - position));
            float near = float(u_pattern - tap) * clamp(1.0 - off / apart, 0.0, 1.0);
            float weight = near * clamp((dot(normal, NormalOf(found.zw)) - 0.8) / 0.15, 0.0, 1.0);
            sums[place] += found.x * weight;
            totals[place] += weight;
            nearSums[place] += found.x * near;
            nearTotals[place] += near;
        }
    }
    float sum = middle.x;
    float count = 1.0;
    for (int place = 1; place < u_pattern; place++)
    {
        float total = totals[place];
        float value = sums[place];
        if (total < 0.05)
        {
            total = nearTotals[place];
            value = nearSums[place];
        }
        if (total >= 0.05)
        {
            // A place let in by half a tap or more counts whole.
            float share = min(2.0 * total, 1.0);
            sum += share * value / total;
            count += share;
        }
    }
    Result = vec4(sum / count, middle.yzw);
}
)GLSL";

    // The full-screen triangle again, for the one pass written in GLSL
    // 4.10 (Apple's GL's, and the least that gathers).
    const char* kGatheringVertexShader = R"GLSL(#version 410 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // Each tile's least occlusion: of its half-size texels and the ring
    // round them, which the last pass's pixels at the tile's edge read too,
    // four texels a gather.
    const char* kLeastFragmentShader = R"GLSL(#version 410 core
uniform sampler2D u_from;
// The block a texel takes the least of, and how far round it: together an
// even number of texels across.
uniform int u_block;
uniform int u_ring;
out float Least;

void main()
{
    vec2 size = vec2(textureSize(u_from, 0));
    ivec2 first = ivec2(gl_FragCoord.xy) * u_block - u_ring;
    int side = u_block + 2 * u_ring;
    float least = 1.0;
    for (int up = 0; up < side; up += 2)
    {
        for (int across = 0; across < side; across += 2)
        {
            // The corner the four texels from this one share.
            vec2 corner = vec2(first + ivec2(across, up)) + 1.0;
            vec4 four = textureGather(u_from, corner / size, 0);
            least = min(least, min(min(four.x, four.y), min(four.z, four.w)));
        }
    }
    Least = least;
}
)GLSL";

    // The last pass's tiles: one square a tile, instanced, its corners all
    // put off the screen when nothing in it is darkened, so it is never
    // drawn.
    const char* kApplyVertexShader = R"GLSL(#version 400 core
uniform sampler2D u_tiles;
uniform ivec2 u_tileCount;
uniform vec2 u_targetSize;
uniform float u_tilePixels;
uniform float u_strength;
uniform int u_shownAlone;
// What is crowded by less than this is not darkened (the fragment's u_cut).
uniform float u_cut;

void main()
{
    ivec2 tile = ivec2(gl_InstanceID % u_tileCount.x, gl_InstanceID / u_tileCount.x);
    float least = texelFetch(u_tiles, tile, 0).r;
    if (u_shownAlone == 0 && (mix(1.0, least, u_strength) > 0.998 || 1.0 - least <= u_cut))
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vec2 pixel = min((vec2(tile) + corner) * u_tilePixels, u_targetSize);
    gl_Position = vec4(pixel / u_targetSize * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

    // Back on the target, a sample at a time: each sample of a pixel is given
    // the occlusion of the surface it is on. The occlusion is worked out one
    // value a texel, for the surface the pixel's first sample is on; a sample
    // on that surface, in the plane through the texel's point, takes it, and
    // one that is not, where an edge or a crease crosses the pixel, takes the
    // texel's beside in whose plane the line to it from that texel's own
    // point most nearly lies.
    // One value a pixel gave both surfaces of such a pixel the one's
    // occlusion: along a wall's crease with what hangs over it the pixels
    // that hold some of each were dark or light by which their first sample
    // was on, a row of them a step of the crease. A sample it would not
    // change is left as it is, which is most of an open sky and an open
    // ground.
    const char* kApplyFragmentShader = R"GLSL(#version 400 core
uniform sampler2D u_occlusion;
// Each of the occlusion's texels' depth in metres, whole floats: the depth
// kept beside the occlusion is a half float, a centimetre's step eight metres
// away, too coarse to tell which of two surfaces a sample is on.
uniform sampler2D u_linear;
// The target's depth, every sample of it.
uniform sampler2DMS u_depth;
// The target's colour, one sample a pixel: its alpha the share of each pixel's
// light the fill gave it (E32).
uniform sampler2D u_color;
uniform vec2 u_depthTerms;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform ivec2 u_halfSize;
// The occlusion's texels across one of the target's pixels: 1 or a half.
uniform float u_scale;
uniform float u_strength;
// The occlusion alone, every pixel written, nothing drawn white.
uniform int u_shownAlone;
// 1 when the target holds linear light (AmbientOcclusion::Settings::isLight).
uniform int u_isLight;
// The share of the sun's part of a pixel's light the occlusion takes too
// (AmbientOcclusion::Settings::sunShare): 0, the fill's alone (E32).
uniform float u_sunShare;
// How the blurred open share is shaped (AmbientOcclusion::Settings): what is
// crowded by less than the cut is left alone and the rest spread over the
// whole range, then the open share raised to the power.
uniform float u_cut;
uniform float u_power;
// The projection's [0][0] and [1][1], which carry a point out to its place.
uniform vec2 u_lensTerms;
// Where in its pixel the first sample stands, whose depth each of the
// occlusion's texels was worked out from: that is the texel's middle.
uniform vec2 u_firstSample;
// 1 to give every sample its pixel's own texel, as it was
// (AmbientOcclusion::Settings::isPerSample, off).
uniform int u_pixelAlone;
out vec4 Factor;

// A point among the occlusion's texels, at its depth, in the camera's space.
vec3 PositionAt(vec2 point, float depth)
{
    vec2 device = point / vec2(u_halfSize) * 2.0 - 1.0;
    return vec3(device.x * depth / u_lensTerms.x, device.y * depth / u_lensTerms.y, -depth);
}

// A normal out of the two numbers the occlusion's pass folded it into.
vec3 NormalOf(vec2 folded)
{
    vec3 direction = vec3(folded, 1.0 - abs(folded.x) - abs(folded.y));
    if (direction.z < 0.0)
    {
        direction.xy = (1.0 - abs(direction.yx)) *
                       vec2((direction.x >= 0.0) ? 1.0 : -1.0, (direction.y >= 0.0) ? 1.0 : -1.0);
    }
    return normalize(direction);
}

// How far off a texel's surface a point is, the plane through the texel's own
// point (its normal folded in the occlusion's b and a): in metres
// (`off`), and as the sine of the angle the line from the texel's point to it
// makes with the plane. Both say a sample is on its pixel's own surface, and
// the sine picks among the texels beside. Along a crease the metres alone
// took the wrong side: a sample on the underside of a roof, a few millimetres
// out from the wall, is as little off the wall's plane, and may be as much
// off the plane of the underside's own texel, whose point is centimetres
// away along a surface seen edge on and whose normal is only as good as the
// depths it was read from; but the line to it from the wall's point stands
// straight off the wall, and the line from the underside's lies in it.
float Aslant(vec4 texel, ivec2 at, vec3 point, out float off)
{
    vec3 normal = NormalOf(texel.zw);
    vec3 toPoint = point - PositionAt(vec2(at) + 0.5, texelFetch(u_linear, at, 0).r);
    off = abs(dot(normal, toPoint));
    return off / max(length(toPoint), 1.0e-6);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float stored = texelFetch(u_depth, pixel, gl_SampleID).r;
    if (((stored) - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        if (u_shownAlone == 1)
        {
            Factor = vec4(vec3((u_isLight == 1) ? 2.0 : 1.0), 1.0);
            return;
        }
        discard;
    }
    float depth = u_depthTerms.y / (stored * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
    // The sample's place among the occlusion's texels, whose middles are
    // where their pixels' first samples stand; and its pixel's own texel.
    vec2 place = (vec2(pixel) + gl_SamplePosition - u_firstSample + 0.5) * u_scale;
    ivec2 own = clamp(ivec2(vec2(pixel) * u_scale), ivec2(0), u_halfSize - 1);
    vec4 mine = texelFetch(u_occlusion, own, 0);
    float open = mine.x;
    if (u_pixelAlone == 0)
    {
        vec3 point = PositionAt(place, depth);
        // What a texel is across at this depth.
        float texelMetres = 2.0 * depth / (u_lensTerms.y * float(u_halfSize.y));
        float off;
        float least = Aslant(mine, own, point, off);
        if (off > 0.25 * texelMetres || least > 0.2)
        {
            const ivec2 kBeside[4] = ivec2[](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
            for (int side = 0; side < 4; side++)
            {
                ivec2 at = clamp(own + kBeside[side], ivec2(0), u_halfSize - 1);
                vec4 beside = texelFetch(u_occlusion, at, 0);
                float offBeside;
                float aslant = Aslant(beside, at, point, offBeside);
                if (aslant < least)
                {
                    least = aslant;
                    open = beside.x;
                }
            }
        }
    }
    float crowded = clamp((1.0 - open - u_cut) / (1.0 - u_cut), 0.0, 1.0);
    if (u_shownAlone == 0 && crowded <= 0.0)
    {
        discard;
    }
    float occlusion = pow(1.0 - crowded, u_power);
    if (u_shownAlone == 1)
    {
        // Shown alone into a target of light it is written bright enough
        // that the tone curve takes what is unoccluded to the screen's white.
        Factor = vec4(vec3((u_isLight == 1) ? 2.0 * pow(occlusion, 2.2) : occlusion), 1.0);
        return;
    }
    // What it takes of the pixel's light: the fill's, and the sun's by its
    // share (E32 took the fill's alone).
    float fillShare = texelFetch(u_color, pixel, 0).a;
    float taken = fillShare + u_sunShare * (1.0 - fillShare);
    float factor = mix(1.0, occlusion, u_strength * taken);
    // Within half a step of an 8-bit channel of 1, it changes nothing.
    if (factor > 0.998)
    {
        discard;
    }
    Factor = vec4(vec3((u_isLight == 1) ? pow(factor, 2.2) : factor), 1.0);
}
)GLSL";

    GLuint MakeTexture(GLenum internalFormat, GLenum format, GLenum type, int width, int height)
    {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, format, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return texture;
    }

    // A framebuffer drawing into `texture` alone, at its first colour
    // attachment, or as its depth with `isDepth`.
    GLuint MakeFramebuffer(GLuint texture, bool isDepth, bool& isComplete)
    {
        GLuint framebuffer = 0;
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, isDepth ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                               texture, 0);
        if (isDepth)
        {
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
        }
        isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        return framebuffer;
    }

    void DeleteTexture(GLuint& texture)
    {
        if (texture != 0)
        {
            glDeleteTextures(1, &texture);
            texture = 0;
        }
    }

    void DeleteFramebuffer(GLuint& framebuffer)
    {
        if (framebuffer != 0)
        {
            glDeleteFramebuffers(1, &framebuffer);
            framebuffer = 0;
        }
    }

    void DeleteProgram(GLuint& program)
    {
        if (program != 0)
        {
            GLProgram::ReleaseProgram(program);
            program = 0;
        }
    }

    // What the passes change, kept to be put back.
    struct SavedState
    {
        GLint drawFramebuffer = 0;
        GLint readFramebuffer = 0;
        GLint viewport[4] = {0, 0, 0, 0};
        GLboolean scissorTest = GL_FALSE;
        GLboolean depthTest = GL_FALSE;
        GLboolean depthWrites = GL_TRUE;
        GLboolean blend = GL_FALSE;
        GLboolean cullFace = GL_FALSE;
        GLint blendSourceColor = GL_ONE;
        GLint blendDestinationColor = GL_ZERO;
        GLint blendSourceAlpha = GL_ONE;
        GLint blendDestinationAlpha = GL_ZERO;
        GLint blendEquationColor = GL_FUNC_ADD;
        GLint blendEquationAlpha = GL_FUNC_ADD;
        GLint program = 0;
        GLint vertexArray = 0;
        GLint activeTexture = GL_TEXTURE0;
        GLint textures[kUnitCount] = {0, 0, 0, 0, 0};
        // The multisample texture on the unit the target's depth is read
        // from.
        GLint depthSamplesTexture = 0;

        void Save()
        {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
            glGetIntegerv(GL_VIEWPORT, viewport);
            scissorTest = glIsEnabled(GL_SCISSOR_TEST);
            depthTest = glIsEnabled(GL_DEPTH_TEST);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
            blend = glIsEnabled(GL_BLEND);
            cullFace = glIsEnabled(GL_CULL_FACE);
            glGetIntegerv(GL_BLEND_SRC_RGB, &blendSourceColor);
            glGetIntegerv(GL_BLEND_DST_RGB, &blendDestinationColor);
            glGetIntegerv(GL_BLEND_SRC_ALPHA, &blendSourceAlpha);
            glGetIntegerv(GL_BLEND_DST_ALPHA, &blendDestinationAlpha);
            glGetIntegerv(GL_BLEND_EQUATION_RGB, &blendEquationColor);
            glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &blendEquationAlpha);
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
            for (int index = 0; index < kUnitCount; index++)
            {
                glActiveTexture(GL_TEXTURE0 + kUnits[index]);
                glGetIntegerv(GL_TEXTURE_BINDING_2D, &textures[index]);
            }
            glActiveTexture(GL_TEXTURE0 + kSecondUnit);
            glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &depthSamplesTexture);
        }

        void Restore() const
        {
            for (int index = 0; index < kUnitCount; index++)
            {
                glActiveTexture(GL_TEXTURE0 + kUnits[index]);
                glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textures[index]));
            }
            glActiveTexture(GL_TEXTURE0 + kSecondUnit);
            glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(depthSamplesTexture));
            glActiveTexture(static_cast<GLenum>(activeTexture));
            glBindVertexArray(static_cast<GLuint>(vertexArray));
            glUseProgram(static_cast<GLuint>(program));
            glBlendEquationSeparate(static_cast<GLenum>(blendEquationColor), static_cast<GLenum>(blendEquationAlpha));
            glBlendFuncSeparate(static_cast<GLenum>(blendSourceColor), static_cast<GLenum>(blendDestinationColor),
                                static_cast<GLenum>(blendSourceAlpha), static_cast<GLenum>(blendDestinationAlpha));
            auto setEnabled = [](GLenum capability, GLboolean isEnabled) {
                if (isEnabled)
                {
                    glEnable(capability);
                }
                else
                {
                    glDisable(capability);
                }
            };
            setEnabled(GL_BLEND, blend);
            setEnabled(GL_CULL_FACE, cullFace);
            setEnabled(GL_DEPTH_TEST, depthTest);
            setEnabled(GL_SCISSOR_TEST, scissorTest);
            glDepthMask(depthWrites);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
            glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        }
    };

    void BindTexture(int unit, GLuint texture)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, texture);
    }
}

AmbientOcclusion::~AmbientOcclusion()
{
    Release();
}

bool AmbientOcclusion::EnsurePrograms()
{
    if (programsTried)
    {
        return linearProgram != 0 && occlusionProgram != 0 && blurProgram != 0 && leastProgram != 0 &&
               applyProgram != 0;
    }
    programsTried = true;
    linearProgram = GLProgram::LinkProgramOrNone(kVertexShader, kLinearFragmentShader, "AmbientOcclusion/linear");
    occlusionProgram =
        GLProgram::LinkProgramOrNone(kGatheringVertexShader, kOcclusionFragmentShader, "AmbientOcclusion/occlusion");
    blurProgram = GLProgram::LinkProgramOrNone(kVertexShader, kBlurFragmentShader, "AmbientOcclusion/blur");
    leastProgram =
        GLProgram::LinkProgramOrNone(kGatheringVertexShader, kLeastFragmentShader, "AmbientOcclusion/least");
    applyProgram = GLProgram::LinkProgramOrNone(kApplyVertexShader, kApplyFragmentShader, "AmbientOcclusion/apply");
    if (linearProgram == 0 || occlusionProgram == 0 || blurProgram == 0 || leastProgram == 0 || applyProgram == 0)
    {
        LogService::Log("[AmbientOcclusion] Its programs could not be made; the scene is drawn without it.");
        return false;
    }
    locLinearDepth = glGetUniformLocation(linearProgram, "u_depth");
    locLinearDepthTerms = glGetUniformLocation(linearProgram, "u_depthTerms");
    locLinearFullSize = glGetUniformLocation(linearProgram, "u_fullSize");
    locOcclusionLinear = glGetUniformLocation(occlusionProgram, "u_linear");
    locOcclusionSize = glGetUniformLocation(occlusionProgram, "u_size");
    locOcclusionLensTerms = glGetUniformLocation(occlusionProgram, "u_lensTerms");
    locOcclusionRadius = glGetUniformLocation(occlusionProgram, "u_radius");
    locOcclusionPixelsPerMetre = glGetUniformLocation(occlusionProgram, "u_pixelsPerMetre");
    locOcclusionMostRadiusPixels = glGetUniformLocation(occlusionProgram, "u_mostRadiusPixels");
    locOcclusionFade = glGetUniformLocation(occlusionProgram, "u_fade");
    locBlurOcclusion = glGetUniformLocation(blurProgram, "u_occlusion");
    locBlurStep = glGetUniformLocation(blurProgram, "u_step");
    locBlurSize = glGetUniformLocation(blurProgram, "u_size");
    locLeastFrom = glGetUniformLocation(leastProgram, "u_from");
    locLeastBlock = glGetUniformLocation(leastProgram, "u_block");
    locLeastRing = glGetUniformLocation(leastProgram, "u_ring");
    locApplyTiles = glGetUniformLocation(applyProgram, "u_tiles");
    locApplyTileCount = glGetUniformLocation(applyProgram, "u_tileCount");
    locApplyTargetSize = glGetUniformLocation(applyProgram, "u_targetSize");
    locApplyTilePixels = glGetUniformLocation(applyProgram, "u_tilePixels");
    locApplyOcclusion = glGetUniformLocation(applyProgram, "u_occlusion");
    locApplyDepth = glGetUniformLocation(applyProgram, "u_depth");
    locApplyDepthTerms = glGetUniformLocation(applyProgram, "u_depthTerms");
    locApplyHalfSize = glGetUniformLocation(applyProgram, "u_halfSize");
    locApplyStrength = glGetUniformLocation(applyProgram, "u_strength");
    locApplyShownAlone = glGetUniformLocation(applyProgram, "u_shownAlone");
    locApplyColor = glGetUniformLocation(applyProgram, "u_color");
    // A core context draws nothing without a vertex array bound, even one
    // that holds nothing: the corners are the shaders' own.
    glGenVertexArrays(1, &vertexArray);
    return true;
}

bool AmbientOcclusion::EnsureTargets(int newWidth, int newHeight, int newDivisor, int newSamples)
{
    if (newWidth == width && newHeight == height && newDivisor == divisor && newSamples == samples &&
        (depthTexture != 0 || targetsFailed))
    {
        return !targetsFailed;
    }
    ReleaseTargets();
    width = newWidth;
    height = newHeight;
    divisor = newDivisor;
    samples = newSamples;
    halfWidth = (newWidth + divisor - 1) / divisor;
    halfHeight = (newHeight + divisor - 1) / divisor;
    tileColumns = (newWidth + kTilePixels - 1) / kTilePixels;
    tileRows = (newHeight + kTilePixels - 1) / kTilePixels;
    // The target's depth, a sample for each of its own, their places fixed
    // as a renderbuffer's are.
    GLint boundSamplesTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &boundSamplesTexture);
    glGenTextures(1, &depthTexture);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, depthTexture);
    glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples, GL_DEPTH_COMPONENT32F, width, height, GL_TRUE);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(boundSamplesTexture));
    linearTexture = MakeTexture(GL_R32F, GL_RED, GL_FLOAT, halfWidth, halfHeight);
    // Filtered: the occlusion reads its steps' depths between texels.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    occlusionTexture = MakeTexture(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, halfWidth, halfHeight);
    // Filtered for the last pass's first look; every other read is a fetch.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    blurTexture = MakeTexture(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, halfWidth, halfHeight);
    tileTexture = MakeTexture(GL_R16F, GL_RED, GL_HALF_FLOAT, tileColumns, tileRows);
    firstTexture = MakeTexture(GL_R16F, GL_RED, GL_HALF_FLOAT, (halfWidth + 1) / 2, (halfHeight + 1) / 2);
    colorTexture = MakeTexture(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, width, height);
    glBindTexture(GL_TEXTURE_2D, 0);
    bool isComplete = true;
    colorFramebuffer = MakeFramebuffer(colorTexture, false, isComplete);
    glGenFramebuffers(1, &depthFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, depthFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D_MULTISAMPLE, depthTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    linearFramebuffer = MakeFramebuffer(linearTexture, false, isComplete);
    occlusionFramebuffer = MakeFramebuffer(occlusionTexture, false, isComplete);
    blurFramebuffer = MakeFramebuffer(blurTexture, false, isComplete);
    tileFramebuffer = MakeFramebuffer(tileTexture, false, isComplete);
    firstFramebuffer = MakeFramebuffer(firstTexture, false, isComplete);
    targetsFailed = !isComplete;
    if (targetsFailed)
    {
        LogService::Log("[AmbientOcclusion] Its targets could not be made at " + std::to_string(width) + "x" +
                        std::to_string(height) + ", " + std::to_string(samples) +
                        " samples; the scene is drawn without it.");
    }
    return !targetsFailed;
}

bool AmbientOcclusion::IsReadableTarget(GLuint framebuffer, int targetWidth, int targetHeight)
{
    if (framebuffer == checkedFramebuffer && targetWidth == checkedWidth && targetHeight == checkedHeight)
    {
        return checkedReadable;
    }
    checkedFramebuffer = framebuffer;
    checkedWidth = targetWidth;
    checkedHeight = targetHeight;
    checkedReadable = false;
    DeleteFramebuffer(colorOnlyFramebuffer);
    // Its depth is copied by a blit, which wants the two formats the same:
    // a renderbuffer of 32-bit float depth, the target's size. The window's
    // own framebuffer is never one: its depth is not promised.
    if (framebuffer == 0)
    {
        return false;
    }
    GLint objectType = GL_NONE;
    GLint objectName = 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &objectType);
    if (objectType != GL_RENDERBUFFER)
    {
        return false;
    }
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &objectName);
    GLint boundRenderbuffer = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &boundRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(objectName));
    GLint format = 0;
    GLint renderbufferWidth = 0;
    GLint renderbufferHeight = 0;
    GLint renderbufferSamples = 0;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &renderbufferSamples);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &format);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &renderbufferWidth);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &renderbufferHeight);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(boundRenderbuffer));
    // Multisampled, as the game's target is: its depth is copied a sample for
    // a sample, and the occlusion laid on a sample at a time.
    checkedSamples = renderbufferSamples;
    checkedReadable = format == GL_DEPTH_COMPONENT32F && renderbufferWidth == targetWidth &&
                      renderbufferHeight == targetHeight && renderbufferSamples >= 1;

    // The target's colour alone, which the last pass draws into, so a tile
    // of it is loaded and stored without its depth.
    GLint colorType = GL_NONE;
    GLint colorName = 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &colorType);
    if (checkedReadable && colorType == GL_RENDERBUFFER)
    {
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                              GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &colorName);
        GLint boundDraw = 0;
        GLint boundRead = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &boundDraw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &boundRead);
        glGenFramebuffers(1, &colorOnlyFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, colorOnlyFramebuffer);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER,
                                  static_cast<GLuint>(colorName));
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            DeleteFramebuffer(colorOnlyFramebuffer);
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(boundDraw));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(boundRead));
    }
    return checkedReadable;
}

bool AmbientOcclusion::Apply(int targetWidth, int targetHeight, const glm::mat4& projection, const Settings& settings)
{
    if (targetWidth <= 0 || targetHeight <= 0 || !EnsurePrograms())
    {
        ResetAlpha();
        return false;
    }
    SavedState saved;
    saved.Save();
    GLuint target = static_cast<GLuint>(saved.drawFramebuffer);
    if (!IsReadableTarget(target, targetWidth, targetHeight) ||
        !EnsureTargets(targetWidth, targetHeight, settings.isFullSize ? 1 : 2, checkedSamples))
    {
        saved.Restore();
        ResetAlpha();
        return false;
    }
    // Where in a pixel the target's first sample stands (the target bound
    // again: making the passes' own targets binds them).
    GLfloat firstSample[2] = {0.5f, 0.5f};
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target);
    glGetMultisamplefv(GL_SAMPLE_POSITION, 0, firstSample);

    float radius = std::clamp(settings.radiusMetres, 0.05f, 10.0f);
    int pattern = (settings.pattern == 2) ? 2 : 4;
    float strength = std::clamp(settings.strength, 0.0f, 1.0f);
    float distance = std::clamp(settings.distanceMetres, 1.0f, 50000.0f);
    // glm::perspective's: [2][2] and [3][2] carry a depth back to metres,
    // [0][0] and [1][1] a point on the screen out to its place.
    glm::vec2 depthTerms(projection[2][2], projection[3][2]);
    glm::vec2 lensTerms(projection[0][0], projection[1][1]);

    // The depth the opaque pass left, every sample of it.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depthFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_DEPTH_BUFFER_BIT,
                      GL_NEAREST);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);

    // Its colour, one sample a pixel, for the fill's share of each pixel's
    // light the object program left in its alpha (E32).
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, colorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);

    glBindVertexArray(vertexArray);
    glViewport(0, 0, halfWidth, halfHeight);

    // Its depth in metres, each pixel's first sample's, at the occlusion's
    // size.
    glBindFramebuffer(GL_FRAMEBUFFER, linearFramebuffer);
    glUseProgram(linearProgram);
    glActiveTexture(GL_TEXTURE0 + kSecondUnit);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, depthTexture);
    glUniform1i(locLinearDepth, kSecondUnit);
    glUniform2fv(locLinearDepthTerms, 1, glm::value_ptr(depthTerms));
    DepthRange::SetUniforms(linearProgram);
    glUniform2i(locLinearFullSize, targetWidth, targetHeight);
    glUniform1i(glGetUniformLocation(linearProgram, "u_divisor"), divisor);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // The occlusion: a first look, one texel in two each way, and then the
    // whole of it where that found something.
    glUseProgram(occlusionProgram);
    BindTexture(kFirstUnit, linearTexture);
    glUniform1i(locOcclusionLinear, kFirstUnit);
    glUniform2f(locOcclusionSize, static_cast<float>(halfWidth), static_cast<float>(halfHeight));
    glUniform2fv(locOcclusionLensTerms, 1, glm::value_ptr(lensTerms));
    glUniform1f(locOcclusionRadius, radius);
    glUniform1f(locOcclusionPixelsPerMetre, 0.5f * static_cast<float>(halfHeight) * lensTerms.y);
    glUniform1f(locOcclusionMostRadiusPixels,
                std::clamp(settings.mostRadiusShare, 0.01f, kMostRadiusShareOfHeight) * static_cast<float>(halfHeight));
    glUniform2f(locOcclusionFade, 0.5f * distance, distance);
    GLint locOcclusionSlices = glGetUniformLocation(occlusionProgram, "u_slices");
    GLint locOcclusionSteps = glGetUniformLocation(occlusionProgram, "u_steps");
    GLint locOcclusionStride = glGetUniformLocation(occlusionProgram, "u_stride");
    GLint locOcclusionIsSecond = glGetUniformLocation(occlusionProgram, "u_isSecond");
    glUniform1i(glGetUniformLocation(occlusionProgram, "u_first"), kThirdUnit);
    glUniform1f(glGetUniformLocation(occlusionProgram, "u_cut"), std::clamp(settings.cut, 0.0f, 0.45f));
    glUniform1i(glGetUniformLocation(occlusionProgram, "u_stepsAtTexels"), settings.stepsAtTexels ? 1 : 0);
    glUniform1i(glGetUniformLocation(occlusionProgram, "u_pattern"), pattern);
    glUniform1f(glGetUniformLocation(occlusionProgram, "u_biasScale"), std::clamp(settings.biasScale, 0.0f, 2.0f));
    glUniform1i(glGetUniformLocation(occlusionProgram, "u_between"), std::clamp(settings.between, 0, 4));
    glUniform1f(glGetUniformLocation(occlusionProgram, "u_leastPixels"), std::clamp(settings.leastPixels, 0.0f, 8.0f));
    if (settings.hasFirstLook)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, firstFramebuffer);
        glViewport(0, 0, (halfWidth + 1) / 2, (halfHeight + 1) / 2);
        glUniform1i(locOcclusionSlices, 3);
        glUniform1i(locOcclusionSteps, 6);
        glUniform1i(locOcclusionStride, 2);
        glUniform1i(locOcclusionIsSecond, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glViewport(0, 0, halfWidth, halfHeight);
        BindTexture(kThirdUnit, firstTexture);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, occlusionFramebuffer);
    glUniform1i(locOcclusionSlices, std::clamp(settings.slices, 1, 8));
    glUniform1i(locOcclusionSteps, std::clamp(settings.steps, 2, 12));
    glUniform1i(locOcclusionStride, 1);
    glUniform1i(locOcclusionIsSecond, settings.hasFirstLook ? 1 : 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Blurred across, into the blur's texture, then up, back into its own.
    if (settings.isBlurred)
    {
        glUseProgram(blurProgram);
        glUniform1i(locBlurOcclusion, kFirstUnit);
        glUniform2i(locBlurSize, halfWidth, halfHeight);
        glUniform2fv(glGetUniformLocation(blurProgram, "u_lensTerms"), 1, glm::value_ptr(lensTerms));
        glUniform1i(glGetUniformLocation(blurProgram, "u_pattern"), pattern);
        glUniform1f(glGetUniformLocation(blurProgram, "u_apart"), 0.25f * radius);
        glBindFramebuffer(GL_FRAMEBUFFER, blurFramebuffer);
        BindTexture(kFirstUnit, occlusionTexture);
        glUniform2i(locBlurStep, 1, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindFramebuffer(GL_FRAMEBUFFER, occlusionFramebuffer);
        BindTexture(kFirstUnit, blurTexture);
        glUniform2i(locBlurStep, 0, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    // Each tile's least occlusion.
    glUseProgram(leastProgram);
    glUniform1i(locLeastFrom, kFirstUnit);
    glBindFramebuffer(GL_FRAMEBUFFER, tileFramebuffer);
    glViewport(0, 0, tileColumns, tileRows);
    BindTexture(kFirstUnit, occlusionTexture);
    glUniform1i(locLeastBlock, kTilePixels / divisor);
    glUniform1i(locLeastRing, 1);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Onto the target's colour, a tile at a time and only where it darkens
    // something: each channel times the factor, its alpha as it was; or,
    // shown alone, in its place.
    glBindFramebuffer(GL_FRAMEBUFFER, (colorOnlyFramebuffer != 0) ? colorOnlyFramebuffer : target);
    glViewport(0, 0, targetWidth, targetHeight);
    if (!settings.isShownAlone)
    {
        glEnable(GL_BLEND);
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_ZERO, GL_SRC_COLOR, GL_ZERO, GL_ONE);
    }
    glUseProgram(applyProgram);
    BindTexture(kFirstUnit, occlusionTexture);
    glActiveTexture(GL_TEXTURE0 + kSecondUnit);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, depthTexture);
    BindTexture(kThirdUnit, tileTexture);
    BindTexture(kFourthUnit, colorTexture);
    BindTexture(kFifthUnit, linearTexture);
    glUniform1i(glGetUniformLocation(applyProgram, "u_linear"), kFifthUnit);
    glUniform1i(locApplyOcclusion, kFirstUnit);
    glUniform1i(locApplyDepth, kSecondUnit);
    glUniform1i(locApplyTiles, kThirdUnit);
    glUniform1i(locApplyColor, kFourthUnit);
    glUniform2fv(locApplyDepthTerms, 1, glm::value_ptr(depthTerms));
    DepthRange::SetUniforms(applyProgram);
    glUniform2i(locApplyHalfSize, halfWidth, halfHeight);
    glUniform1f(glGetUniformLocation(applyProgram, "u_scale"), 1.0f / static_cast<float>(divisor));
    glUniform1f(locApplyStrength, strength);
    glUniform1i(locApplyShownAlone, settings.isShownAlone ? 1 : 0);
    glUniform1i(glGetUniformLocation(applyProgram, "u_isLight"), settings.isLight ? 1 : 0);
    glUniform1f(glGetUniformLocation(applyProgram, "u_sunShare"), std::clamp(settings.sunShare, 0.0f, 1.0f));
    glUniform1f(glGetUniformLocation(applyProgram, "u_cut"), std::clamp(settings.cut, 0.0f, 0.45f));
    glUniform1f(glGetUniformLocation(applyProgram, "u_power"), std::clamp(settings.power, 1.0f, 4.0f));
    glUniform2fv(glGetUniformLocation(applyProgram, "u_lensTerms"), 1, glm::value_ptr(lensTerms));
    glUniform2f(glGetUniformLocation(applyProgram, "u_firstSample"), firstSample[0], firstSample[1]);
    glUniform1i(glGetUniformLocation(applyProgram, "u_pixelAlone"), settings.isPerSample ? 0 : 1);
    glUniform2i(locApplyTileCount, tileColumns, tileRows);
    glUniform2f(locApplyTargetSize, static_cast<float>(targetWidth), static_cast<float>(targetHeight));
    glUniform1f(locApplyTilePixels, static_cast<float>(kTilePixels));
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, tileColumns * tileRows);

    saved.Restore();
    ResetAlpha();
    return true;
}

void AmbientOcclusion::ResetAlpha()
{
    // The bound target's alpha back to 1 for every sample, so what is drawn
    // after, the window and a recording of it see an opaque picture, as they
    // did before the fill's share was kept there (E32). A clear masked to the
    // alpha: nothing else of the target is touched.
    GLboolean colorWrites[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLfloat clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glGetBooleanv(GL_COLOR_WRITEMASK, colorWrites);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(colorWrites[0], colorWrites[1], colorWrites[2], colorWrites[3]);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
}

void AmbientOcclusion::ReleaseTargets()
{
    DeleteFramebuffer(depthFramebuffer);
    DeleteFramebuffer(linearFramebuffer);
    DeleteFramebuffer(occlusionFramebuffer);
    DeleteFramebuffer(blurFramebuffer);
    DeleteFramebuffer(tileFramebuffer);
    DeleteFramebuffer(firstFramebuffer);
    DeleteFramebuffer(colorFramebuffer);
    DeleteTexture(depthTexture);
    DeleteTexture(linearTexture);
    DeleteTexture(occlusionTexture);
    DeleteTexture(blurTexture);
    DeleteTexture(tileTexture);
    DeleteTexture(firstTexture);
    DeleteTexture(colorTexture);
    width = 0;
    height = 0;
    halfWidth = 0;
    halfHeight = 0;
    tileColumns = 0;
    tileRows = 0;
    samples = 0;
    targetsFailed = false;
}

void AmbientOcclusion::Release()
{
    ReleaseTargets();
    DeleteProgram(occlusionProgram);
    DeleteProgram(blurProgram);
    DeleteProgram(linearProgram);
    DeleteProgram(leastProgram);
    DeleteProgram(applyProgram);
    if (vertexArray != 0)
    {
        glDeleteVertexArrays(1, &vertexArray);
        vertexArray = 0;
    }
    programsTried = false;
    DeleteFramebuffer(colorOnlyFramebuffer);
    checkedFramebuffer = 0;
    checkedWidth = 0;
    checkedHeight = 0;
    checkedReadable = false;
}
