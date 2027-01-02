#include "Contexts/Game/CloudVolume.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace
{
    // The noises' texels a side (the shape's and the erosion's cubes, the
    // weather's square), as Horizon's.
    constexpr int kShapeSize = 128;
    constexpr int kDetailSize = 32;
    constexpr int kWeatherSize = 512;
    // The heaps' square's texels a side: some 30 m a texel over 32 km.
    constexpr int kHeapsSize = 1024;
    // The picture's rows at most: half the target's, or this many where
    // that is more, so a Retina target marches no more rays than a 1x one.
    constexpr int kMostPictureRows = 360;
    // The steps a ray takes through the shell at most, each at least 20 m.
    constexpr int kMarchSteps = 64;
    // The share of this frame's march laid into the history once it has
    // ten frames: some ten frames make a texel.
    constexpr float kHistoryBlend = 0.1f;
    // The camera moved this far in a frame, or the sun turned this far, and
    // the frames before are not carried on.
    constexpr float kHistoryLeapMetres = 100.0f;
    constexpr float kHistorySunDegrees = 2.0f;
    // The shadow map's texels a side and the metres it spans: the far plane
    // of 2 km either way of the camera, at some 17 m a texel.
    constexpr int kShadowSize = 256;
    constexpr float kShadowSpanMetres = 4500.0f;
    // The units the passes read from; every binding on them is put back.
    constexpr int kFirstUnit = 0;
    constexpr int kSecondUnit = 1;
    constexpr int kThirdUnit = 2;
    constexpr int kFourthUnit = 3;
    constexpr int kUnitCount = 4;

    const char* kVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // The noises, a slice of a cube or the weather's square a draw, each
    // repeating over its own side (Schneider 2015): the shape's R is Perlin
    // noise's billows remapped over Worley noise's cells, and its GBA Worley
    // noise at three frequencies, which the march sums into the cells'
    // fbm; the erosion's RGB Worley noise at three frequencies; the
    // weather's R where cloud may be, G its kind, B small cells.
    const char* kNoiseFragmentShader = R"GLSL(#version 330 core
uniform float u_size;
uniform float u_layer;
uniform int u_kind;
out vec4 FragColor;

vec3 Hash(vec3 place)
{
    place = fract(place * vec3(0.1031, 0.1030, 0.0973));
    place += dot(place, place.yxz + 33.33);
    return fract((place.xxy + place.yxx) * place.zyx);
}

// Worley noise that repeats every `frequency` cells: 1 at a cell's point,
// falling to 0 a cell away.
float Worley(vec3 place, float frequency)
{
    vec3 cell = floor(place);
    vec3 inside = fract(place);
    float nearest = 1e9;
    for (int x = -1; x <= 1; x++)
    {
        for (int y = -1; y <= 1; y++)
        {
            for (int z = -1; z <= 1; z++)
            {
                vec3 offset = vec3(float(x), float(y), float(z));
                vec3 point = Hash(mod(cell + offset, vec3(frequency)));
                vec3 between = offset + point - inside;
                nearest = min(nearest, dot(between, between));
            }
        }
    }
    return 1.0 - sqrt(nearest);
}

vec3 Gradient(vec3 lattice, float frequency)
{
    return normalize(Hash(mod(lattice, vec3(frequency))) * 2.0 - 1.0);
}

// Gradient (Perlin) noise that repeats every `frequency` cells.
float GradientNoise(vec3 place, float frequency)
{
    vec3 lattice = floor(place);
    vec3 inside = fract(place);
    vec3 eased = inside * inside * inside * (inside * (inside * 6.0 - 15.0) + 10.0);
    float corner000 = dot(Gradient(lattice + vec3(0.0, 0.0, 0.0), frequency), inside - vec3(0.0, 0.0, 0.0));
    float corner100 = dot(Gradient(lattice + vec3(1.0, 0.0, 0.0), frequency), inside - vec3(1.0, 0.0, 0.0));
    float corner010 = dot(Gradient(lattice + vec3(0.0, 1.0, 0.0), frequency), inside - vec3(0.0, 1.0, 0.0));
    float corner110 = dot(Gradient(lattice + vec3(1.0, 1.0, 0.0), frequency), inside - vec3(1.0, 1.0, 0.0));
    float corner001 = dot(Gradient(lattice + vec3(0.0, 0.0, 1.0), frequency), inside - vec3(0.0, 0.0, 1.0));
    float corner101 = dot(Gradient(lattice + vec3(1.0, 0.0, 1.0), frequency), inside - vec3(1.0, 0.0, 1.0));
    float corner011 = dot(Gradient(lattice + vec3(0.0, 1.0, 1.0), frequency), inside - vec3(0.0, 1.0, 1.0));
    float corner111 = dot(Gradient(lattice + vec3(1.0, 1.0, 1.0), frequency), inside - vec3(1.0, 1.0, 1.0));
    return mix(mix(mix(corner000, corner100, eased.x), mix(corner010, corner110, eased.x), eased.y),
               mix(mix(corner001, corner101, eased.x), mix(corner011, corner111, eased.x), eased.y), eased.z);
}

float PerlinFbm(vec3 place, float frequency, int octaves)
{
    float gain = exp2(-0.85);
    float amplitude = 1.0;
    float sum = 0.0;
    for (int octave = 0; octave < 8; octave++)
    {
        if (octave >= octaves)
        {
            break;
        }
        sum += amplitude * GradientNoise(place * frequency, frequency);
        frequency *= 2.0;
        amplitude *= gain;
    }
    return sum;
}

float WorleyFbm(vec3 place, float frequency)
{
    return Worley(place * frequency, frequency) * 0.625 + Worley(place * frequency * 2.0, frequency * 2.0) * 0.25 +
           Worley(place * frequency * 4.0, frequency * 4.0) * 0.125;
}

float Remap(float value, float low, float high, float newLow, float newHigh)
{
    return newLow + (value - low) * (newHigh - newLow) / (high - low);
}

// The cells a side of the heaps' square, a cloud in each, and the height, in
// cells, its tallest may have.
const float kHeapCells = 8.0;
const float kHeapTallest = 0.165;
const int kHeapLobes = 9;

// The larger of two, the crease between them filled over `width`.
float SmoothMost(float first, float second, float width)
{
    float near = max(width - abs(first - second), 0.0) / width;
    return max(first, second) + near * near * width * 0.25;
}

// The heaps: a cloud a cell, each of round lobes laid along a line of its
// own and run together, its rounds bent a little so none is a ball. R is its
// height there, 0 to 1 of the tallest; G its turn to stand, 0 to 1, which the
// cover is held against.
vec4 Heaps(vec2 onSquare)
{
    vec2 place = onSquare * kHeapCells;
    vec2 cell = floor(place);
    vec2 bend = vec2(GradientNoise(vec3(place * 3.0, 2.5), kHeapCells * 3.0),
                     GradientNoise(vec3(place * 3.0, 7.5), kHeapCells * 3.0)) * 0.30 +
                vec2(GradientNoise(vec3(place * 8.0, 3.5), kHeapCells * 8.0),
                     GradientNoise(vec3(place * 8.0, 11.5), kHeapCells * 8.0)) * 0.10;
    float height = 0.0;
    float turn = Hash(vec3(cell, 1.7)).z;
    for (int x = -1; x <= 1; x++)
    {
        for (int y = -1; y <= 1; y++)
        {
            vec2 neighbour = cell + vec2(float(x), float(y));
            vec2 cloudId = mod(neighbour, vec2(kHeapCells));
            vec3 stand = Hash(vec3(cloudId, 1.7));
            vec3 build = Hash(vec3(cloudId, 5.3));
            vec2 centre = neighbour + mix(vec2(0.35), vec2(0.65), stand.xy);
            // Most are small, a few large.
            float size = mix(0.13, 0.30, build.x * build.x);
            float angle = (build.y - 0.5) * 1.6;
            vec2 lengthward = vec2(cos(angle), sin(angle));
            vec2 widthward = vec2(-lengthward.y, lengthward.x);
            vec2 from = place - centre + bend * size;
            float cloud = 0.0;
            for (int lobe = 0; lobe < kHeapLobes; lobe++)
            {
                vec3 own = Hash(vec3(cloudId + 0.37, float(lobe) * 3.1 + 9.0));
                float along = (lobe == 0) ? 0.0 : (float(lobe) - 4.5) / 3.5 + (own.x - 0.5) * 0.3;
                float radius =
                    size * ((lobe == 0) ? 0.58 : mix(0.30, 0.52, own.y) * (1.0 - 0.35 * abs(along)));
                vec2 lobeCentre = lengthward * ((along + (build.z - 0.5) * 0.5) * size * 0.92) +
                                  widthward * ((own.z - 0.5) * size * 1.20);
                vec2 away = (from - lobeCentre) / radius;
                float inside = 1.0 - dot(away, away);
                if (inside > 0.0)
                {
                    cloud = SmoothMost(cloud, radius * sqrt(inside), size * 0.16);
                }
            }
            if (cloud > height)
            {
                height = cloud;
                turn = stand.z;
            }
        }
    }
    return vec4(clamp(height / kHeapTallest, 0.0, 1.0), turn, 0.0, 1.0);
}

void main()
{
    vec3 place = vec3(gl_FragCoord.xy / u_size, (u_layer + 0.5) / u_size);
    if (u_kind == 0)
    {
        float perlin = mix(1.0, PerlinFbm(place, 4.0, 7), 0.5);
        perlin = abs(perlin * 2.0 - 1.0);
        float cells = WorleyFbm(place, 4.0);
        FragColor = vec4(clamp(Remap(perlin, 0.0, 1.0, cells, 1.0), 0.0, 1.0), cells, WorleyFbm(place, 8.0),
                         WorleyFbm(place, 16.0));
    }
    else if (u_kind == 1)
    {
        FragColor = vec4(WorleyFbm(place, 2.0), WorleyFbm(place, 4.0), WorleyFbm(place, 8.0), 1.0);
    }
    else if (u_kind == 3)
    {
        FragColor = Heaps(place.xy);
    }
    else
    {
        vec3 onSquare = vec3(gl_FragCoord.xy / u_size, 0.37);
        float cloud = clamp(PerlinFbm(onSquare, 4.0, 6) * 0.6 + 0.5, 0.0, 1.0);
        float kind = clamp(PerlinFbm(onSquare + vec3(0.31, 0.57, 0.0), 2.0, 4) * 0.6 + 0.5, 0.0, 1.0);
        float cells = Worley(vec3(onSquare.xy * 16.0, 0.5), 16.0);
        FragColor = vec4(cloud, kind, cells, 1.0);
    }
}
)GLSL";

    // A cloud's density at a point, which the march and the shadow share: the
    // weather's cover there, sharpened by its contrast and broken into cells,
    // the shape noise within the profile its kind rises to (a flat layer
    // keeps to the shell's lowest third, a tower fills it), carved to that
    // cover, and its edges worn by the erosion noise, wispy at its foot and
    // billowed at its top (Schneider 2015). The shell lies over the planet's
    // curve, its ground y = 0 under the origin, so a far cloud sits low.
    const char* kDensityGlsl = R"GLSL(
uniform sampler2D u_weather;
uniform sampler3D u_shape;
uniform sampler3D u_detail;
uniform float u_base;
uniform float u_top;
uniform float u_cover;
uniform float u_contrast;
uniform float u_kind;
uniform float u_erosion;
uniform float u_cells;
uniform float u_shapeScale;
uniform float u_detailScale;
uniform mat2 u_weatherFrame;
uniform vec2 u_weatherOffset;
uniform vec2 u_shapeOffset;
uniform vec2 u_detailOffset;
uniform float u_density;
// Painted (E61c): the erosion's noise drawn this many times longer along
// this way in X and Z, so the edges it wears read as a brush's strokes.
uniform float u_strokeStretch;
uniform vec2 u_strokeAlong;
// The heaps (Sands' plump clouds): their square, how much of the clouds they
// are, the share of them that stand, and where the square lies.
uniform sampler2D u_heapMap;
uniform float u_heaps;
uniform float u_heapCover;
uniform float u_heapScale;
uniform vec2 u_heapOffset;
// 1 where the ground's shadow is marched: the square read coarser and the
// heaps thinner, so their shadow's edge is as soft as the noises' clouds'.
uniform float u_heapShadow;
const float kPlanetRadius = 6371000.0;
const float kPi = 3.14159265358979;
// How far the weather's kind moves a cloud's own from the scene's, either
// way; how much finer the cells are than the weather; and how high, in
// metres, a cloud's foot is worn into wisps before its body is billowed, so
// a tall shell's clouds do not hang in long vertical streaks.
const float kKindSpread = 0.8;
const float kCellsScale = 6.0;
const float kWispyFootMetres = 500.0;
// A heap's, in shares of the shell's height: where its flat foot stands, how
// high its tallest rises over that and how far its belly hangs under it, how
// far in from its skin it is whole, so its edge melts, and how much of the
// erosion moves its skin in and out.
const float kHeapFoot = 0.18;
const float kHeapRise = 0.8;
const float kHeapBelly = 0.16;
const float kHeapSoft = 0.18;
const float kHeapWorn = 0.4;
// A heap whose turn the cover has reached begins to stand, and is whole once
// the cover is a tenth past it, so none comes or goes at once and no cover
// has none.
const float kHeapSink = 10.0;
// The square's mip a shadow reads, and the share of its density it keeps.
const float kHeapShadowLevel = 4.5;
const float kHeapShadowDensity = 0.12;

// A point's height over the planet's ground, worked so a float keeps it to
// the centimetre: |p - centre| - R, as (|p - centre|^2 - R^2) / (|p - centre| + R).
float HeightOf(vec3 point)
{
    float squared = dot(point.xz, point.xz) + point.y * point.y + 2.0 * kPlanetRadius * point.y;
    return squared / (sqrt(squared + kPlanetRadius * kPlanetRadius) + kPlanetRadius);
}

// How far along `direction` a ray from `origin`, under the sphere `height`
// over the ground, leaves it: the far root, its terms kept small for floats.
float LeaveSphere(vec3 origin, vec3 direction, float height)
{
    float halfLinear = dot(origin.xz, direction.xz) + (origin.y + kPlanetRadius) * direction.y;
    float rest = dot(origin.xz, origin.xz) + (origin.y - height) * (origin.y + height) +
                 2.0 * kPlanetRadius * (origin.y - height);
    float discriminant = halfLinear * halfLinear - rest;
    if (discriminant < 0.0)
    {
        return -1.0;
    }
    float root = sqrt(discriminant);
    return (halfLinear > 0.0) ? -rest / (halfLinear + root) : root - halfLinear;
}

float Remap(float value, float low, float high, float newLow, float newHigh)
{
    return newLow + (value - low) * (newHigh - newLow) / (high - low);
}

// How much of the shell's height, 0 its base to 1 its top, a kind fills.
float Profile(float height, float kind)
{
    float foot = smoothstep(0.0, 0.07, height);
    float tallest = mix(0.3, 1.0, kind);
    float crown = 1.0 - smoothstep(tallest * 0.4, tallest, height);
    return foot * crown;
}

// The density the noises give at `point`, as CloudDensity's below.
float NoiseDensity(vec3 point, float height, bool isCoarse, float level)
{
    vec2 weatherPlace = u_weatherFrame * point.xz + u_weatherOffset;
    vec4 weather = textureLod(u_weather, weatherPlace, 0.0);
    float cover = clamp((weather.r - 0.5) * u_contrast + u_cover, 0.0, 1.0);
    if (u_cells > 0.0)
    {
        float cells = textureLod(u_weather, weatherPlace * kCellsScale, 0.0).b;
        cover *= mix(1.0, smoothstep(0.25, 0.85, cells), u_cells);
    }
    if (cover <= 0.0)
    {
        return 0.0;
    }
    float kind = clamp(u_kind + (weather.g - 0.5) * kKindSpread, 0.0, 1.0);
    vec3 shapePlace = point * u_shapeScale + vec3(u_shapeOffset.x, 0.0, u_shapeOffset.y);
    vec4 shape = textureLod(u_shape, shapePlace, level);
    float cellsFbm = shape.g * 0.625 + shape.b * 0.25 + shape.a * 0.125;
    float base = Remap(shape.r, cellsFbm - 1.0, 1.0, 0.0, 1.0) * Profile(height, kind);
    float cloud = clamp(Remap(base, 1.0 - cover, 1.0, 0.0, 1.0), 0.0, 1.0) * cover;
    if (cloud <= 0.0 || isCoarse)
    {
        return cloud;
    }
    vec3 strokePoint = point;
    if (u_strokeStretch > 1.0)
    {
        float lengthward = dot(point.xz, u_strokeAlong);
        strokePoint.xz = point.xz - u_strokeAlong * (lengthward * (1.0 - 1.0 / u_strokeStretch));
    }
    vec3 detailPlace = strokePoint * u_detailScale + vec3(u_detailOffset.x, 0.0, u_detailOffset.y);
    vec3 detail = textureLod(u_detail, detailPlace, level).rgb;
    float detailFbm = detail.r * 0.625 + detail.g * 0.25 + detail.b * 0.125;
    float wear = mix(detailFbm, 1.0 - detailFbm, clamp(height * (u_top - u_base) / kWispyFootMetres, 0.0, 1.0));
    return max(Remap(cloud, wear * u_erosion, 1.0, 0.0, 1.0), 0.0);
}

// The density a heap gives there: the square says how high it stands over
// its foot, and it is whole from a way in from that skin. The coarse one, a
// shadow's, is softer still.
float HeapDensity(vec3 point, float height, bool isCoarse, float level)
{
    vec2 heap = textureLod(u_heapMap, point.xz * u_heapScale + u_heapOffset, u_heapShadow * kHeapShadowLevel).rg;
    float tall = heap.r - clamp(1.0 - (u_heapCover - heap.g) * kHeapSink, 0.0, 1.0);
    if (tall <= 0.0)
    {
        return 0.0;
    }
    float over = height - kHeapFoot;
    float roof = tall * kHeapRise;
    float belly = -tall * kHeapBelly;
    if (!isCoarse && u_erosion > 0.0)
    {
        vec3 detailPlace = point * u_detailScale + vec3(u_detailOffset.x, 0.0, u_detailOffset.y);
        vec3 detail = textureLod(u_detail, detailPlace, level).rgb;
        float detailFbm = detail.r * 0.625 + detail.g * 0.25 + detail.b * 0.125;
        // Less where it is thin, so its rim is not torn off.
        float worn = (detailFbm - 0.5) * u_erosion * kHeapWorn * min(1.0, tall * 6.0);
        roof += worn;
        belly -= worn * 0.5;
    }
    float soft = isCoarse ? kHeapSoft * 1.5 : kHeapSoft;
    return smoothstep(-0.3 * soft, soft, roof - over) * smoothstep(-0.3 * soft, soft, over - belly) *
           mix(1.0, kHeapShadowDensity, u_heapShadow);
}

// The density at `point`, `height` up the shell (0 to 1), 0 to 1 of the
// scene's; `isCoarse` leaves the erosion out, and `level` is the noises'
// mip, coarser for what is far.
float CloudDensity(vec3 point, float height, bool isCoarse, float level)
{
    if (u_heaps >= 1.0)
    {
        return HeapDensity(point, height, isCoarse, level);
    }
    float cloud = NoiseDensity(point, height, isCoarse, level);
    return (u_heaps > 0.0) ? mix(cloud, HeapDensity(point, height, isCoarse, level), u_heaps) : cloud;
}
)GLSL";

    // The march: a ray a texel through the shell, its light gathered step by
    // step (Hillaire 2016) and faded into the sky with its distance.
    const char* kMarchFragmentShader = R"GLSL(
uniform mat4 u_inverseViewProjection;
uniform vec2 u_size;
uniform vec2 u_jitter;
uniform float u_frame;
uniform vec3 u_camera;
uniform vec3 u_sunDirection;
uniform vec3 u_sunLight[13];
uniform vec3 u_skyLight;
uniform vec3 u_groundLight;
uniform float u_forward;
uniform int u_steps;
// Painted (E61c): the sunlight that reaches a point stepped at the edge.
uniform float u_paint;
uniform float u_paintEdge;
uniform float u_paintSoftness;
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 FragThrough;
// A cloud this far is faded 63 % into the sky behind it; none farther than
// the farthest is marched.
const float kFadeMetres = 40000.0;
const float kFarthestMetres = 100000.0;
const int kMostSteps = 128;
// Wrenninge's octaves of multiple scattering: six of them, each one's
// extinction, share and eccentricity times the one before's (an extinction
// no more than the share keeps the energy), so a thick cloud's sunlit side
// gives back about what a white face would, as a cloud's does.
const int kOctaves = 6;
const float kOctaveExtinction = 0.35;
const float kOctaveShare = 0.8;
const float kOctaveEccentricity = 0.5;
// How much the powder darkens an edge seen from the sun's side.
const float kPowder = 0.6;

float HenyeyGreenstein(float cosine, float eccentricity)
{
    float squared = eccentricity * eccentricity;
    return (1.0 - squared) / (4.0 * kPi * pow(max(1.0 + squared - 2.0 * eccentricity * cosine, 1e-4), 1.5));
}

// The forward lobe, the silver lining, and a weaker one back toward the sun.
float Phase(float cosine, float eccentricity)
{
    return mix(HenyeyGreenstein(cosine, u_forward * eccentricity), HenyeyGreenstein(cosine, -0.25 * eccentricity),
               0.3);
}

// The sun's light at a height, through the air above it.
vec3 SunLightAt(float height)
{
    float kilometres = clamp(height / 1000.0, 0.0, 11.999);
    int below = int(floor(kilometres));
    return mix(u_sunLight[below], u_sunLight[below + 1], fract(kilometres));
}

// The density between a point and the sun, a few growing steps toward it.
float DepthTowardSun(vec3 point)
{
    float depth = 0.0;
    float stride = (u_top - u_base) / 16.0;
    vec3 along = point;
    for (int stepIndex = 0; stepIndex < 6; stepIndex++)
    {
        float stepLength = stride * (1.0 + float(stepIndex) * 0.8);
        along += u_sunDirection * stepLength;
        float height = HeightOf(along);
        if (height > u_top || height < u_base)
        {
            break;
        }
        depth += CloudDensity(along, (height - u_base) / (u_top - u_base), stepIndex >= 3, 1.0) * stepLength;
    }
    return depth;
}

void main()
{
    vec2 place = (floor(gl_FragCoord.xy) + u_jitter) / u_size;
    vec2 ndc = place * 2.0 - 1.0;
    vec4 nearPoint = u_inverseViewProjection * vec4(ndc, -1.0, 1.0);
    vec4 farPoint = u_inverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 direction = BendTrueWay(normalize(farPoint.xyz / farPoint.w - nearPoint.xyz / nearPoint.w));
    vec3 scattered = vec3(0.0);
    float transmittance = 1.0;
    float faded = 0.0;
    if (direction.y > 0.0)
    {
        float enter = LeaveSphere(u_camera, direction, u_base);
        float leave = min(LeaveSphere(u_camera, direction, u_top), kFarthestMetres);
        if (enter > 0.0 && leave > enter)
        {
            float stride = max((leave - enter) / float(u_steps), 20.0);
            // Interleaved gradient noise, moved each frame, spreads the steps.
            float offset = fract(52.9829189 * fract(dot(gl_FragCoord.xy + 5.588238 * u_frame,
                                                        vec2(0.06711056, 0.00583715))));
            float along = enter + stride * offset;
            float cosine = dot(direction, u_sunDirection);
            float phases[kOctaves];
            float eccentricity = 1.0;
            for (int octave = 0; octave < kOctaves; octave++)
            {
                phases[octave] = Phase(cosine, eccentricity);
                eccentricity *= kOctaveEccentricity;
            }
            float powderShare = kPowder * clamp(0.6 - 0.6 * cosine, 0.0, 1.0);
            for (int stepIndex = 0; stepIndex < kMostSteps; stepIndex++)
            {
                if (stepIndex >= u_steps || along > leave)
                {
                    break;
                }
                // So little shows through that the rest is opaque: the sun's
                // disk behind a thick cloud is hidden, not a hundredth seen.
                if (transmittance < 0.01)
                {
                    transmittance = 0.0;
                    break;
                }
                vec3 point = u_camera + direction * along;
                float height = HeightOf(point);
                float up = (height - u_base) / (u_top - u_base);
                float level = clamp(log2(along / 12000.0), 0.0, 3.0);
                float cloud = CloudDensity(point, up, false, level);
                if (cloud > 0.0005)
                {
                    float extinction = cloud * u_density;
                    float depth = DepthTowardSun(point) * u_density;
                    float scatter = 0.0;
                    float octaveExtinction = 1.0;
                    float octaveShare = 1.0;
                    for (int octave = 0; octave < kOctaves; octave++)
                    {
                        float reaching = exp(-depth * octaveExtinction);
                        if (u_paint > 0.0)
                        {
                            reaching = mix(reaching,
                                           smoothstep(u_paintEdge - u_paintSoftness, u_paintEdge + u_paintSoftness,
                                                      reaching),
                                           u_paint);
                        }
                        scatter += octaveShare * phases[octave] * reaching;
                        octaveExtinction *= kOctaveExtinction;
                        octaveShare *= kOctaveShare;
                    }
                    float powder = mix(1.0, 1.0 - exp(-2.0 * (depth + extinction * 60.0)), powderShare * (1.0 - u_paint));
                    vec3 ambient = mix(u_groundLight, u_skyLight, smoothstep(0.0, 0.8, up));
                    vec3 source = (kPi * SunLightAt(height) * scatter * powder + ambient) * extinction;
                    float through = exp(-extinction * stride);
                    vec3 gathered = (source - source * through) / max(extinction, 1e-8);
                    float fade = 1.0 - exp(-along / kFadeMetres);
                    scattered += transmittance * gathered * (1.0 - fade);
                    faded += transmittance * (1.0 - through) * fade;
                    transmittance *= through;
                }
                along += stride;
            }
        }
    }
    FragColor = vec4(scattered, transmittance + faded);
    FragThrough = vec4(transmittance, 0.0, 0.0, 1.0);
}
)GLSL";

    // This frame's march laid into the frames before: the history read where
    // this texel's direction was last frame, held within what this frame's
    // neighbours show, then blended.
    const char* kResolveFragmentShader = R"GLSL(#version 330 core
uniform sampler2D u_current;
uniform sampler2D u_history;
uniform sampler2D u_currentThrough;
uniform sampler2D u_historyThrough;
uniform mat4 u_inverseViewProjection;
uniform mat4 u_previousViewProjection;
uniform vec2 u_size;
uniform float u_historyScale;
uniform float u_blend;
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 FragThrough;

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    vec4 current = texelFetch(u_current, texel, 0);
    float currentThrough = texelFetch(u_currentThrough, texel, 0).r;
    if (u_blend >= 1.0)
    {
        FragColor = current;
        FragThrough = vec4(currentThrough, 0.0, 0.0, 1.0);
        return;
    }
    vec4 least = current;
    vec4 most = current;
    float leastThrough = currentThrough;
    float mostThrough = currentThrough;
    ivec2 last = ivec2(u_size) - 1;
    for (int y = -1; y <= 1; y++)
    {
        for (int x = -1; x <= 1; x++)
        {
            ivec2 neighbourTexel = clamp(texel + ivec2(x, y), ivec2(0), last);
            vec4 neighbour = texelFetch(u_current, neighbourTexel, 0);
            float neighbourThrough = texelFetch(u_currentThrough, neighbourTexel, 0).r;
            least = min(least, neighbour);
            most = max(most, neighbour);
            leastThrough = min(leastThrough, neighbourThrough);
            mostThrough = max(mostThrough, neighbourThrough);
        }
    }
    vec2 ndc = gl_FragCoord.xy / u_size * 2.0 - 1.0;
    vec4 nearPoint = u_inverseViewProjection * vec4(ndc, -1.0, 1.0);
    vec4 farPoint = u_inverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 direction = normalize(farPoint.xyz / farPoint.w - nearPoint.xyz / nearPoint.w);
    // A direction (w 0) through last frame's view: where it was, the
    // camera's move left out, as for a sky.
    vec4 previous = u_previousViewProjection * vec4(direction, 0.0);
    vec2 place = (previous.w > 1e-6) ? previous.xy / previous.w * 0.5 + 0.5 : vec2(-1.0);
    if (any(lessThan(place, vec2(0.0))) || any(greaterThan(place, vec2(1.0))))
    {
        FragColor = current;
        FragThrough = vec4(currentThrough, 0.0, 0.0, 1.0);
        return;
    }
    vec4 history = texture(u_history, place);
    history.rgb *= u_historyScale;
    history = clamp(history, least, most);
    float historyThrough = clamp(texture(u_historyThrough, place).r, leastThrough, mostThrough);
    FragColor = mix(history, current, u_blend);
    FragThrough = vec4(mix(historyThrough, currentThrough, u_blend), 0.0, 0.0, 1.0);
}
)GLSL";

    // The ground's shadow: from each texel's point of the ground (y = 0)
    // toward the sun through the shell, the coarse density alone, at the
    // noises' second level.
    const char* kShadowFragmentShader = R"GLSL(
uniform vec3 u_sunDirection;
uniform vec2 u_corner;
uniform float u_span;
uniform float u_mapSize;
out vec4 FragColor;
const int kShadowSteps = 24;

void main()
{
    vec2 ground = u_corner + gl_FragCoord.xy / u_mapSize * u_span;
    vec3 origin = vec3(ground.x, 0.0, ground.y);
    float depth = 0.0;
    if (u_sunDirection.y > 0.0)
    {
        float enter = LeaveSphere(origin, u_sunDirection, u_base);
        float leave = LeaveSphere(origin, u_sunDirection, u_top);
        if (enter > 0.0 && leave > enter)
        {
            float stride = (leave - enter) / float(kShadowSteps);
            float along = enter + 0.5 * stride;
            for (int stepIndex = 0; stepIndex < kShadowSteps; stepIndex++)
            {
                vec3 point = origin + u_sunDirection * along;
                float up = (HeightOf(point) - u_base) / (u_top - u_base);
                depth += CloudDensity(point, up, true, 1.0) * stride;
                along += stride;
            }
        }
    }
    FragColor = vec4(exp(-depth * u_density), 0.0, 0.0, 1.0);
}
)GLSL";

    // The units the passes use, 2D and 3D bindings both, and the state they
    // change, put back as they were.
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
        GLint program = 0;
        GLint vertexArray = 0;
        GLint activeTexture = GL_TEXTURE0;
        GLint textures2d[kUnitCount] = {0, 0, 0, 0};
        GLint textures3d[kUnitCount] = {0, 0, 0, 0};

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
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertexArray);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
            for (int unit = 0; unit < kUnitCount; unit++)
            {
                glActiveTexture(GL_TEXTURE0 + unit);
                glGetIntegerv(GL_TEXTURE_BINDING_2D, &textures2d[unit]);
                glGetIntegerv(GL_TEXTURE_BINDING_3D, &textures3d[unit]);
            }
        }

        void Restore() const
        {
            for (int unit = 0; unit < kUnitCount; unit++)
            {
                glActiveTexture(GL_TEXTURE0 + unit);
                glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textures2d[unit]));
                glBindTexture(GL_TEXTURE_3D, static_cast<GLuint>(textures3d[unit]));
            }
            glActiveTexture(static_cast<GLenum>(activeTexture));
            glBindVertexArray(static_cast<GLuint>(vertexArray));
            glUseProgram(static_cast<GLuint>(program));
            auto setEnabled = [](GLenum capability, GLboolean isEnabled)
            {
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

    // The state every pass draws in: no depth, blend, scissor or culling.
    void PlainState()
    {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDepthMask(GL_FALSE);
    }

    GLuint LinkCheckedProgram(const std::string& fragmentShader, const char* label)
    {
        GLuint program = GLProgram::LinkProgram(kVertexShader, fragmentShader.c_str(), label);
        if (program == 0)
        {
            return 0;
        }
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE)
        {
            GLProgram::ReleaseProgram(program);
            return 0;
        }
        return program;
    }

    // The Halton sequence's `index`th number in `base`, 0 to 1: the
    // picture's jitter within a texel, a frame at a time.
    float Halton(unsigned int index, unsigned int base)
    {
        float result = 0.0f;
        float fraction = 1.0f;
        while (index > 0)
        {
            fraction /= static_cast<float>(base);
            result += fraction * static_cast<float>(index % base);
            index /= base;
        }
        return result;
    }

    // A noise's texture made and filtered to repeat, its levels made after.
    // The framebuffers bound when one of these is made, put back when it is
    // told to and again when it goes: making a target of the clouds' own must
    // leave the frame's target bound, which is the window's only when the
    // window is this process's (IRemoteWindow).
    struct FramebufferBinding
    {
        GLint drawFramebuffer = 0;
        GLint readFramebuffer = 0;

        FramebufferBinding()
        {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
        }

        ~FramebufferBinding()
        {
            PutBack();
        }

        void PutBack() const
        {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        }
    };

    GLuint MakeNoiseTexture(GLenum target, int size)
    {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(target, texture);
        if (target == GL_TEXTURE_3D)
        {
            glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, size, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
        }
        else
        {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        return texture;
    }

    // A float texture to draw into, and its framebuffer; false when the
    // framebuffer is not complete.
    bool MakeFloatTarget(GLenum format, int width, int height, GLenum filter, GLuint& outTexture,
                         GLuint& outFramebuffer)
    {
        glGenTextures(1, &outTexture);
        glBindTexture(GL_TEXTURE_2D, outTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, format, width, height, 0, (format == GL_R16F) ? GL_RED : GL_RGBA, GL_FLOAT,
                     nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &outFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, outFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, outTexture, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }

    // A second target beside a framebuffer's first, an R half float a texel:
    // the picture's true transmittance (E51), which its alpha's fading into
    // the sky is kept apart from. Both drawn into from then on.
    bool AddThroughTarget(GLuint framebuffer, int width, int height, GLenum filter, GLuint& outTexture)
    {
        glGenTextures(1, &outTexture);
        glBindTexture(GL_TEXTURE_2D, outTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R16F, width, height, 0, GL_RED, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, outTexture, 0);
        const GLenum attachments[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, attachments);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }

    // Whether two numbers differ by no more than `share` of the larger.
    bool IsWithinShare(float first, float second, float share)
    {
        return std::fabs(first - second) <= share * std::max(std::fabs(first), std::fabs(second));
    }

    // Whether one frame's clouds are near enough the last's for the frames
    // before to be carried on: a game that turns its sky a little at a time
    // (a day's clouds growing, Sands' D195) keeps its history, which this
    // frame's neighbours hold it to, and a jump starts it again.
    bool IsNearClouds(const CloudVolume::Settings& first, const CloudVolume::Settings& second)
    {
        bool isFrameNear = true;
        for (int column = 0; column < 2; column++)
        {
            for (int row = 0; row < 2; row++)
            {
                isFrameNear = isFrameNear &&
                              std::fabs(first.weatherFrame[column][row] - second.weatherFrame[column][row]) <=
                                  0.02f * std::max(std::fabs(first.weatherFrame[column][row]), 1e-9f) + 1e-9f;
            }
        }
        return isFrameNear && std::fabs(first.cover - second.cover) <= 0.02f &&
               std::fabs(first.contrast - second.contrast) <= 0.05f &&
               std::fabs(first.baseMetres - second.baseMetres) <= 50.0f &&
               std::fabs(first.topMetres - second.topMetres) <= 50.0f && std::fabs(first.kind - second.kind) <= 0.02f &&
               IsWithinShare(first.density, second.density, 0.05f) &&
               std::fabs(first.erosion - second.erosion) <= 0.02f && std::fabs(first.cells - second.cells) <= 0.02f &&
               std::fabs(first.forward - second.forward) <= 0.02f && IsWithinShare(first.ambient, second.ambient, 0.05f) &&
               IsWithinShare(first.shapeMetres, second.shapeMetres, 0.02f) &&
               IsWithinShare(first.detailMetres, second.detailMetres, 0.02f) &&
               std::fabs(first.paint - second.paint) <= 0.02f &&
               std::fabs(first.paintEdge - second.paintEdge) <= 0.02f &&
               std::fabs(first.paintSoftness - second.paintSoftness) <= 0.02f &&
               std::fabs(first.strokeStretch - second.strokeStretch) <= 0.05f &&
               std::fabs(first.heaps - second.heaps) <= 0.02f &&
               std::fabs(first.heapCover - second.heapCover) <= 0.02f &&
               IsWithinShare(first.heapMetres, second.heapMetres, 0.02f) &&
               glm::dot(first.strokeAlong, second.strokeAlong) >= 0.999f;
    }
}

CloudVolume::~CloudVolume()
{
    Release();
}

GLuint CloudVolume::Picture() const
{
    return (lastHistory >= 0) ? historyTextures[lastHistory] : 0;
}

GLuint CloudVolume::PictureThrough() const
{
    return (lastHistory >= 0) ? historyThroughTextures[lastHistory] : 0;
}

bool CloudVolume::EnsurePrograms()
{
    if (programsTried)
    {
        return programsMade;
    }
    programsTried = true;
    std::string head = "#version 330 core\n";
    noiseProgram = LinkCheckedProgram(kNoiseFragmentShader, "CloudVolume/noise");
    marchProgram = LinkCheckedProgram(head + WorldBendGlsl::Source() + kDensityGlsl + kMarchFragmentShader, "CloudVolume/march");
    resolveProgram = LinkCheckedProgram(kResolveFragmentShader, "CloudVolume/resolve");
    shadowProgram = LinkCheckedProgram(head + kDensityGlsl + kShadowFragmentShader, "CloudVolume/shadow");
    if (noiseProgram == 0 || marchProgram == 0 || resolveProgram == 0 || shadowProgram == 0)
    {
        LogService::Log("[CloudVolume] Its programs could not be made; the scene is drawn without its clouds.");
        return false;
    }
    locNoiseSize = glGetUniformLocation(noiseProgram, "u_size");
    locNoiseLayer = glGetUniformLocation(noiseProgram, "u_layer");
    locNoiseKind = glGetUniformLocation(noiseProgram, "u_kind");
    marchDensity = FindDensity(marchProgram);
    locMarchInverseViewProjection = glGetUniformLocation(marchProgram, "u_inverseViewProjection");
    locMarchSize = glGetUniformLocation(marchProgram, "u_size");
    locMarchJitter = glGetUniformLocation(marchProgram, "u_jitter");
    locMarchFrame = glGetUniformLocation(marchProgram, "u_frame");
    locMarchCamera = glGetUniformLocation(marchProgram, "u_camera");
    locMarchSunDirection = glGetUniformLocation(marchProgram, "u_sunDirection");
    locMarchSunLight = glGetUniformLocation(marchProgram, "u_sunLight");
    locMarchSkyLight = glGetUniformLocation(marchProgram, "u_skyLight");
    locMarchGroundLight = glGetUniformLocation(marchProgram, "u_groundLight");
    locMarchForward = glGetUniformLocation(marchProgram, "u_forward");
    locMarchPaint = glGetUniformLocation(marchProgram, "u_paint");
    locMarchPaintEdge = glGetUniformLocation(marchProgram, "u_paintEdge");
    locMarchPaintSoftness = glGetUniformLocation(marchProgram, "u_paintSoftness");
    locMarchSteps = glGetUniformLocation(marchProgram, "u_steps");
    locResolveCurrent = glGetUniformLocation(resolveProgram, "u_current");
    locResolveHistory = glGetUniformLocation(resolveProgram, "u_history");
    locResolveCurrentThrough = glGetUniformLocation(resolveProgram, "u_currentThrough");
    locResolveHistoryThrough = glGetUniformLocation(resolveProgram, "u_historyThrough");
    locResolveInverseViewProjection = glGetUniformLocation(resolveProgram, "u_inverseViewProjection");
    locResolvePreviousViewProjection = glGetUniformLocation(resolveProgram, "u_previousViewProjection");
    locResolveSize = glGetUniformLocation(resolveProgram, "u_size");
    locResolveHistoryScale = glGetUniformLocation(resolveProgram, "u_historyScale");
    locResolveBlend = glGetUniformLocation(resolveProgram, "u_blend");
    shadowDensity = FindDensity(shadowProgram);
    locShadowSunDirection = glGetUniformLocation(shadowProgram, "u_sunDirection");
    locShadowCorner = glGetUniformLocation(shadowProgram, "u_corner");
    locShadowSpan = glGetUniformLocation(shadowProgram, "u_span");
    locShadowMapSize = glGetUniformLocation(shadowProgram, "u_mapSize");
    locShadowHeapShadow = glGetUniformLocation(shadowProgram, "u_heapShadow");
    // A core context draws nothing without a vertex array bound, even one
    // that holds nothing: the corners are the shaders' own.
    glGenVertexArrays(1, &vertexArray);
    programsMade = true;
    return true;
}

CloudVolume::DensityLocations CloudVolume::FindDensity(GLuint program)
{
    DensityLocations locations;
    locations.weather = glGetUniformLocation(program, "u_weather");
    locations.shape = glGetUniformLocation(program, "u_shape");
    locations.detail = glGetUniformLocation(program, "u_detail");
    locations.base = glGetUniformLocation(program, "u_base");
    locations.top = glGetUniformLocation(program, "u_top");
    locations.cover = glGetUniformLocation(program, "u_cover");
    locations.contrast = glGetUniformLocation(program, "u_contrast");
    locations.kind = glGetUniformLocation(program, "u_kind");
    locations.erosion = glGetUniformLocation(program, "u_erosion");
    locations.cells = glGetUniformLocation(program, "u_cells");
    locations.shapeScale = glGetUniformLocation(program, "u_shapeScale");
    locations.detailScale = glGetUniformLocation(program, "u_detailScale");
    locations.weatherFrame = glGetUniformLocation(program, "u_weatherFrame");
    locations.weatherOffset = glGetUniformLocation(program, "u_weatherOffset");
    locations.shapeOffset = glGetUniformLocation(program, "u_shapeOffset");
    locations.detailOffset = glGetUniformLocation(program, "u_detailOffset");
    locations.density = glGetUniformLocation(program, "u_density");
    locations.strokeStretch = glGetUniformLocation(program, "u_strokeStretch");
    locations.heapMap = glGetUniformLocation(program, "u_heapMap");
    locations.heaps = glGetUniformLocation(program, "u_heaps");
    locations.heapCover = glGetUniformLocation(program, "u_heapCover");
    locations.heapScale = glGetUniformLocation(program, "u_heapScale");
    locations.heapOffset = glGetUniformLocation(program, "u_heapOffset");
    locations.strokeAlong = glGetUniformLocation(program, "u_strokeAlong");
    return locations;
}

void CloudVolume::UseDensity(const DensityLocations& locations, const Settings& settings) const
{
    glUniform1i(locations.weather, kFirstUnit);
    glUniform1i(locations.shape, kSecondUnit);
    glUniform1i(locations.detail, kThirdUnit);
    glUniform1i(locations.heapMap, kFourthUnit);
    glActiveTexture(GL_TEXTURE0 + kFirstUnit);
    glBindTexture(GL_TEXTURE_2D, weatherTexture);
    glActiveTexture(GL_TEXTURE0 + kSecondUnit);
    glBindTexture(GL_TEXTURE_3D, shapeTexture);
    glActiveTexture(GL_TEXTURE0 + kThirdUnit);
    glBindTexture(GL_TEXTURE_3D, detailTexture);
    glActiveTexture(GL_TEXTURE0 + kFourthUnit);
    glBindTexture(GL_TEXTURE_2D, heapsTexture);
    glActiveTexture(GL_TEXTURE0);
    glUniform1f(locations.base, settings.baseMetres);
    glUniform1f(locations.top, settings.topMetres);
    glUniform1f(locations.cover, settings.cover);
    glUniform1f(locations.contrast, settings.contrast);
    glUniform1f(locations.kind, settings.kind);
    glUniform1f(locations.erosion, settings.erosion);
    glUniform1f(locations.cells, settings.cells);
    glUniform1f(locations.shapeScale, 1.0f / settings.shapeMetres);
    glUniform1f(locations.detailScale, 1.0f / settings.detailMetres);
    glUniformMatrix2fv(locations.weatherFrame, 1, GL_FALSE, glm::value_ptr(settings.weatherFrame));
    glUniform2fv(locations.weatherOffset, 1, glm::value_ptr(settings.weatherOffset));
    glUniform2fv(locations.shapeOffset, 1, glm::value_ptr(settings.shapeOffset));
    glUniform2fv(locations.detailOffset, 1, glm::value_ptr(settings.detailOffset));
    glUniform1f(locations.density, settings.density);
    glUniform1f(locations.strokeStretch, settings.strokeStretch);
    glUniform2fv(locations.strokeAlong, 1, glm::value_ptr(settings.strokeAlong));
    glUniform1f(locations.heaps, (heapsTexture != 0) ? settings.heaps : 0.0f);
    glUniform1f(locations.heapCover, settings.heapCover);
    glUniform1f(locations.heapScale, 1.0f / settings.heapMetres);
    glUniform2fv(locations.heapOffset, 1, glm::value_ptr(settings.heapOffset));
}

bool CloudVolume::EnsureNoises()
{
    if (noisesTried)
    {
        return noisesMade;
    }
    noisesTried = true;
    auto started = std::chrono::steady_clock::now();
    FramebufferBinding keptBinding;
    shapeTexture = MakeNoiseTexture(GL_TEXTURE_3D, kShapeSize);
    detailTexture = MakeNoiseTexture(GL_TEXTURE_3D, kDetailSize);
    weatherTexture = MakeNoiseTexture(GL_TEXTURE_2D, kWeatherSize);
    GLuint framebuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glUseProgram(noiseProgram);
    glBindVertexArray(vertexArray);
    bool isComplete = true;
    // A cube a slice a draw, the shape's then the erosion's, then the square.
    struct Noise
    {
        GLuint texture;
        int size;
        int kind;
    };
    for (const Noise& noise : {Noise{shapeTexture, kShapeSize, 0}, Noise{detailTexture, kDetailSize, 1}})
    {
        glViewport(0, 0, noise.size, noise.size);
        glUniform1f(locNoiseSize, static_cast<float>(noise.size));
        glUniform1i(locNoiseKind, noise.kind);
        for (int layer = 0; layer < noise.size && isComplete; layer++)
        {
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, noise.texture, 0, layer);
            if (layer == 0 && glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            {
                isComplete = false;
                break;
            }
            glUniform1f(locNoiseLayer, static_cast<float>(layer));
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
    if (isComplete)
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, weatherTexture, 0);
        isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (isComplete)
        {
            glViewport(0, 0, kWeatherSize, kWeatherSize);
            glUniform1f(locNoiseSize, static_cast<float>(kWeatherSize));
            glUniform1f(locNoiseLayer, 0.0f);
            glUniform1i(locNoiseKind, 2);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
    keptBinding.PutBack();
    glDeleteFramebuffers(1, &framebuffer);
    if (!isComplete)
    {
        LogService::Log("[CloudVolume] Its noises could not be drawn; the scene is drawn without its clouds.");
        return false;
    }
    glBindTexture(GL_TEXTURE_3D, shapeTexture);
    glGenerateMipmap(GL_TEXTURE_3D);
    glBindTexture(GL_TEXTURE_3D, detailTexture);
    glGenerateMipmap(GL_TEXTURE_3D);
    glBindTexture(GL_TEXTURE_3D, 0);
    glBindTexture(GL_TEXTURE_2D, weatherTexture);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    // No glFinish: the GPU draws them before the first draw that samples
    // them, as GL orders it, and waiting here for them held the frame a
    // scene first drew in by up to 40 ms (editor-performance.md M4 (4)). The
    // time logged is the asking.
    float milliseconds = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count();
    LogService::Log("[CloudVolume] Its noises made: a shape of " + std::to_string(kShapeSize) + " texels a side, "
                    "an erosion of " + std::to_string(kDetailSize) + ", a weather of " +
                    std::to_string(kWeatherSize) + ", asked in " + std::to_string(static_cast<int>(milliseconds)) + " ms.");
    noisesMade = true;
    return true;
}

void CloudVolume::EnsureHeaps(const Settings& settings)
{
    if (settings.heaps <= 0.0f || heapsTried)
    {
        return;
    }
    heapsTried = true;
    FramebufferBinding keptBinding;
    heapsTexture = MakeNoiseTexture(GL_TEXTURE_2D, kHeapsSize);
    GLuint framebuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, heapsTexture, 0);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (isComplete)
    {
        glUseProgram(noiseProgram);
        glBindVertexArray(vertexArray);
        glViewport(0, 0, kHeapsSize, kHeapsSize);
        glUniform1f(locNoiseSize, static_cast<float>(kHeapsSize));
        glUniform1f(locNoiseLayer, 0.0f);
        glUniform1i(locNoiseKind, 3);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    keptBinding.PutBack();
    glDeleteFramebuffers(1, &framebuffer);
    if (!isComplete)
    {
        glDeleteTextures(1, &heapsTexture);
        heapsTexture = 0;
        LogService::Log("[CloudVolume] Its heaps could not be drawn; the clouds are the noises' alone.");
        return;
    }
    glBindTexture(GL_TEXTURE_2D, heapsTexture);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool CloudVolume::EnsurePictureTargets(int width, int height)
{
    if (width == pictureWidth && height == pictureHeight && marchTexture != 0)
    {
        return true;
    }
    if (pictureTargetsFailed && width == pictureWidth && height == pictureHeight)
    {
        return false;
    }
    ReleasePictureTargets();
    pictureWidth = width;
    pictureHeight = height;
    FramebufferBinding keptBinding;
    bool isComplete = MakeFloatTarget(GL_RGBA16F, width, height, GL_NEAREST, marchTexture, marchFramebuffer) &&
                      AddThroughTarget(marchFramebuffer, width, height, GL_NEAREST, marchThroughTexture);
    for (int index = 0; index < 2; index++)
    {
        isComplete = MakeFloatTarget(GL_RGBA16F, width, height, GL_LINEAR, historyTextures[index],
                                     historyFramebuffers[index]) &&
                     AddThroughTarget(historyFramebuffers[index], width, height, GL_LINEAR,
                                      historyThroughTextures[index]) &&
                     isComplete;
    }
    keptBinding.PutBack();
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!isComplete)
    {
        LogService::Log("[CloudVolume] Its picture's targets could not be made at " + std::to_string(width) + " x " +
                        std::to_string(height) + "; the scene is drawn without its clouds.");
        ReleasePictureTargets();
        pictureWidth = width;
        pictureHeight = height;
        pictureTargetsFailed = true;
        return false;
    }
    pictureTargetsFailed = false;
    hasHistory = false;
    lastHistory = -1;
    return true;
}

bool CloudVolume::EnsureShadowTarget()
{
    if (shadowTexture != 0)
    {
        return true;
    }
    if (shadowTargetFailed)
    {
        return false;
    }
    FramebufferBinding keptBinding;
    bool isComplete = MakeFloatTarget(GL_R16F, kShadowSize, kShadowSize, GL_LINEAR, shadowTexture, shadowFramebuffer);
    keptBinding.PutBack();
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!isComplete)
    {
        LogService::Log("[CloudVolume] Its shadow map could not be made; the clouds cast no shadow.");
        glDeleteFramebuffers(1, &shadowFramebuffer);
        glDeleteTextures(1, &shadowTexture);
        shadowFramebuffer = 0;
        shadowTexture = 0;
        shadowTargetFailed = true;
        return false;
    }
    return true;
}

bool CloudVolume::IsHistoryUsable(const Settings& settings, const Light& light,
                                  const glm::vec3& cameraPosition) const
{
    if (!hasHistory || lastHistory < 0 || !IsNearClouds(settings, historySettings))
    {
        return false;
    }
    if (glm::length(cameraPosition - historyCamera) > kHistoryLeapMetres)
    {
        return false;
    }
    float sunCosine = glm::dot(glm::normalize(light.sunDirection), glm::normalize(historySunDirection));
    return sunCosine >= std::cos(glm::radians(kHistorySunDegrees)) && historyExposure > 0.0f &&
           light.exposure > 0.0f;
}

bool CloudVolume::RenderPicture(const Settings& settings, const Light& light, const glm::mat4& viewProjection,
                                const glm::vec3& cameraPosition, const WorldBend& bend, int targetWidth, int targetHeight)
{
    if (targetWidth <= 0 || targetHeight <= 0 || cameraPosition.y >= settings.baseMetres)
    {
        return false;
    }
    SavedState saved;
    saved.Save();
    if (!EnsurePrograms() || !EnsureNoises())
    {
        saved.Restore();
        return false;
    }
    float scale = std::min(0.5f, static_cast<float>(kMostPictureRows) / static_cast<float>(targetHeight));
    int width = std::max(1, static_cast<int>(std::lround(static_cast<float>(targetWidth) * scale)));
    int height = std::max(1, static_cast<int>(std::lround(static_cast<float>(targetHeight) * scale)));
    if (!EnsurePictureTargets(width, height))
    {
        saved.Restore();
        return false;
    }
    PlainState();
    EnsureHeaps(settings);
    glBindVertexArray(vertexArray);
    glViewport(0, 0, pictureWidth, pictureHeight);
    glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
    frameIndex++;
    // The march: jittered within each texel by the Halton sequence's first
    // sixteen, and along each ray by a noise the frame moves.
    glBindFramebuffer(GL_FRAMEBUFFER, marchFramebuffer);
    glUseProgram(marchProgram);
    UseDensity(marchDensity, settings);
    unsigned int jitterIndex = (frameIndex % 16u) + 1u;
    glUniformMatrix4fv(locMarchInverseViewProjection, 1, GL_FALSE, glm::value_ptr(inverseViewProjection));
    glUniform4f(glGetUniformLocation(marchProgram, "u_bend"), bend.eye.x, bend.eye.y, bend.slope, bend.metres);
    glUniform2f(locMarchSize, static_cast<float>(pictureWidth), static_cast<float>(pictureHeight));
    glUniform2f(locMarchJitter, Halton(jitterIndex, 2), Halton(jitterIndex, 3));
    glUniform1f(locMarchFrame, static_cast<float>(frameIndex % 64u));
    glUniform3fv(locMarchCamera, 1, glm::value_ptr(cameraPosition));
    glUniform3fv(locMarchSunDirection, 1, glm::value_ptr(glm::normalize(light.sunDirection)));
    glUniform3fv(locMarchSunLight, SunHeights, glm::value_ptr(light.sunLight[0]));
    glm::vec3 skyLight = light.skyLight * settings.ambient;
    glm::vec3 groundLight = light.groundLight * settings.ambient;
    glUniform3fv(locMarchSkyLight, 1, glm::value_ptr(skyLight));
    glUniform3fv(locMarchGroundLight, 1, glm::value_ptr(groundLight));
    glUniform1f(locMarchForward, settings.forward);
    glUniform1f(locMarchPaint, settings.paint);
    glUniform1f(locMarchPaintEdge, settings.paintEdge);
    glUniform1f(locMarchPaintSoftness, settings.paintSoftness);
    glUniform1i(locMarchSteps, kMarchSteps);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Laid into the frames before, into the history not shown last.
    bool isCarried = IsHistoryUsable(settings, light, cameraPosition);
    if (!isCarried)
    {
        framesSinceReset = 0;
    }
    float blend = isCarried ? std::max(kHistoryBlend, 1.0f / static_cast<float>(framesSinceReset + 1)) : 1.0f;
    int next = (lastHistory == 0) ? 1 : 0;
    glBindFramebuffer(GL_FRAMEBUFFER, historyFramebuffers[next]);
    glUseProgram(resolveProgram);
    glActiveTexture(GL_TEXTURE0 + kFirstUnit);
    glBindTexture(GL_TEXTURE_2D, marchTexture);
    glActiveTexture(GL_TEXTURE0 + kSecondUnit);
    glBindTexture(GL_TEXTURE_2D, isCarried ? historyTextures[lastHistory] : 0);
    glActiveTexture(GL_TEXTURE0 + kThirdUnit);
    glBindTexture(GL_TEXTURE_2D, marchThroughTexture);
    glActiveTexture(GL_TEXTURE0 + kFourthUnit);
    glBindTexture(GL_TEXTURE_2D, isCarried ? historyThroughTextures[lastHistory] : 0);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(locResolveCurrent, kFirstUnit);
    glUniform1i(locResolveHistory, kSecondUnit);
    glUniform1i(locResolveCurrentThrough, kThirdUnit);
    glUniform1i(locResolveHistoryThrough, kFourthUnit);
    glUniformMatrix4fv(locResolveInverseViewProjection, 1, GL_FALSE, glm::value_ptr(inverseViewProjection));
    glUniformMatrix4fv(locResolvePreviousViewProjection, 1, GL_FALSE, glm::value_ptr(historyViewProjection));
    glUniform2f(locResolveSize, static_cast<float>(pictureWidth), static_cast<float>(pictureHeight));
    glUniform1f(locResolveHistoryScale, isCarried ? light.exposure / historyExposure : 1.0f);
    glUniform1f(locResolveBlend, blend);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    lastHistory = next;
    hasHistory = true;
    framesSinceReset++;
    historySettings = settings;
    historySunDirection = light.sunDirection;
    historyCamera = cameraPosition;
    historyExposure = light.exposure;
    historyViewProjection = viewProjection;
    saved.Restore();
    return true;
}

bool CloudVolume::RenderShadow(const Settings& settings, const glm::vec3& sunDirection, const glm::vec3& centre)
{
    SavedState saved;
    saved.Save();
    if (!EnsurePrograms() || !EnsureNoises() || !EnsureShadowTarget())
    {
        saved.Restore();
        return false;
    }
    // Its corner on whole texels of the world, so it does not crawl as the
    // camera moves.
    float texelMetres = kShadowSpanMetres / static_cast<float>(kShadowSize);
    glm::vec2 corner(std::floor((centre.x - 0.5f * kShadowSpanMetres) / texelMetres) * texelMetres,
                     std::floor((centre.z - 0.5f * kShadowSpanMetres) / texelMetres) * texelMetres);
    shadowFrame = glm::vec3(corner, 1.0f / kShadowSpanMetres);
    PlainState();
    EnsureHeaps(settings);
    glBindVertexArray(vertexArray);
    glViewport(0, 0, kShadowSize, kShadowSize);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer);
    glUseProgram(shadowProgram);
    UseDensity(shadowDensity, settings);
    glUniform3fv(locShadowSunDirection, 1, glm::value_ptr(glm::normalize(sunDirection)));
    glUniform2fv(locShadowCorner, 1, glm::value_ptr(corner));
    glUniform1f(locShadowSpan, kShadowSpanMetres);
    glUniform1f(locShadowMapSize, static_cast<float>(kShadowSize));
    glUniform1f(locShadowHeapShadow, 1.0f);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    saved.Restore();
    return true;
}

void CloudVolume::ReleasePictureTargets()
{
    if (marchFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &marchFramebuffer);
        marchFramebuffer = 0;
    }
    if (marchTexture != 0)
    {
        glDeleteTextures(1, &marchTexture);
        marchTexture = 0;
    }
    if (marchThroughTexture != 0)
    {
        glDeleteTextures(1, &marchThroughTexture);
        marchThroughTexture = 0;
    }
    for (int index = 0; index < 2; index++)
    {
        if (historyFramebuffers[index] != 0)
        {
            glDeleteFramebuffers(1, &historyFramebuffers[index]);
            historyFramebuffers[index] = 0;
        }
        if (historyTextures[index] != 0)
        {
            glDeleteTextures(1, &historyTextures[index]);
            historyTextures[index] = 0;
        }
        if (historyThroughTextures[index] != 0)
        {
            glDeleteTextures(1, &historyThroughTextures[index]);
            historyThroughTextures[index] = 0;
        }
    }
    pictureWidth = 0;
    pictureHeight = 0;
    lastHistory = -1;
    hasHistory = false;
}

void CloudVolume::Release()
{
    ReleasePictureTargets();
    if (shadowFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &shadowFramebuffer);
        shadowFramebuffer = 0;
    }
    if (shadowTexture != 0)
    {
        glDeleteTextures(1, &shadowTexture);
        shadowTexture = 0;
    }
    for (GLuint* texture : {&shapeTexture, &detailTexture, &weatherTexture, &heapsTexture})
    {
        if (*texture != 0)
        {
            glDeleteTextures(1, texture);
            *texture = 0;
        }
    }
    for (GLuint* program : {&noiseProgram, &marchProgram, &resolveProgram, &shadowProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
    if (vertexArray != 0)
    {
        glDeleteVertexArrays(1, &vertexArray);
        vertexArray = 0;
    }
    programsTried = false;
    programsMade = false;
    noisesTried = false;
    noisesMade = false;
    heapsTried = false;
    shadowTargetFailed = false;
    pictureTargetsFailed = false;
}
