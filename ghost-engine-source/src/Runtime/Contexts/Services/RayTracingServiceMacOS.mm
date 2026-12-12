#include "Contexts/Services/RayTracingServiceMetal.h"
#include "Contexts/Game/LightingConstants.h"
#include "Contexts/Game/SpecularAlbedo.h"

#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>

#include <cstdio>
#include <iterator>
#include <string>

// Compiled with ARC (the engine's CMakeLists turns it on for the Metal halves),
// so the device, its queue and the kernels are released when the Device
// holding them is deleted.

void RayTracingService::DeviceDeleter::operator()(Device* device) const
{
    delete device;
}

namespace
{
    // The kernels, in Metal's shading language, compiled when the service binds.
    // MSL 3.0, which is all they need, whatever newer one the machine they are
    // compiled on knows.
    //
    // testPattern is path-tracing.md M1b's stand-in for the tracer: a picture
    // whose every number is known. Its rows count from the bottom, as GL's do,
    // so the composite reads them where they are. Linear light below the tone
    // curve's knee (0.8), so what reaches the screen is EncodeSrgb of it: red
    // rising to the right, green rising upwards, blue steady; nothing covered
    // in a 64-pixel square at the top left, where the background must show;
    // and one depth everywhere, the window depth the CPU worked out for a
    // plane `testDepth` ahead of the camera. A busy loop makes it take as long
    // as a check needs.
    //
    // stampFrame runs after it, in the same encoder, so it runs once the
    // picture is written: the frame's number, into the row above the picture
    // in the depth surface. A GL read that finds an older number there read
    // before Metal was done (PathTracer counts it).
    const char* kKernelSource = R"MSL(
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace metal::raytracing;

struct TestPatternParameters
{
    uint width;
    uint height;
    uint busyIterations;
    float testDepth;
};

kernel void testPattern(texture2d<float, access::write> color [[texture(0)]],
                        texture2d<float, access::write> depth [[texture(1)]],
                        constant TestPatternParameters& parameters [[buffer(0)]],
                        uint2 position [[thread_position_in_grid]])
{
    if (position.x >= parameters.width || position.y >= parameters.height)
    {
        return;
    }

    float spin = 0.25;
    for (uint step = 0; step < parameters.busyIterations; ++step)
    {
        spin = fract(spin * 1.61803 + 0.31);
    }

    float x = (float(position.x) + 0.5) / float(parameters.width);
    float y = (float(position.y) + 0.5) / float(parameters.height);
    float3 radiance = float3(0.7 * x, 0.7 * y, 0.35);
    // Never true; there so the compiler keeps the loop.
    if (spin == 12345.0)
    {
        radiance = float3(0.0);
    }

    bool corner = position.x < 64 && position.y + 64 >= parameters.height;
    color.write(float4(radiance, corner ? 0.0 : 1.0), position);
    depth.write(float4(parameters.testDepth, 0.0, 0.0, 0.0), position);
}

struct StampParameters
{
    uint row;
    float stamp;
};

kernel void stampFrame(texture2d<float, access::write> depth [[texture(0)]],
                       constant StampParameters& parameters [[buffer(0)]],
                       uint2 position [[thread_position_in_grid]])
{
    depth.write(float4(parameters.stamp, 0.0, 0.0, 0.0), uint2(0, parameters.row));
}

// --- The tracer (path-tracing.md M2 and M3). ---
//
// The world, as PathTracerMetal.mm lays it out: an instance structure over one
// triangle structure a mesh, and tables beside it. Every layout here is the
// C++ side's, field for field.

struct PackedVertex
{
    packed_float3 position;
    packed_float3 normal;
    packed_float2 uv;
};

struct GpuInstance
{
    float4x4 model;
    float4 normalColumns[3];
    uint meshIndex;
    uint materialIndex;
    // One more than the instance's place in the emitter table; 0 for one the
    // tracer does not sample as a light.
    uint emitterSlot;
    uint padding0;
    // Where a point of the instance was a frame ago, from where it is now
    // (the previous model times this one's inverse), for motion; the
    // identity for an instance with no history.
    float4x4 previousFromCurrent;
};

struct GpuMesh
{
    uint firstGeometry;
    uint geometryCount;
    uint padding0;
    uint padding1;
};

// One section of a mesh: its own colour (linear), its vertices, and its
// indices from firstIndex on, or none, when every three vertices are a
// triangle; and, for a mesh file's part, one more than its material's place
// in the table (0 for the instance's own; photoreal.md M3b).
struct GpuGeometry
{
    float4 sectionColor;
    device const PackedVertex* vertices;
    device const uint* indices;
    uint firstIndex;
    uint materialIndex;
    uint padding1;
    uint padding2;
};

struct GpuMaterial
{
    float4 albedoRoughness;
    float4 emissiveOpacity;
    // Tiling in xy, stochastic in z (0 or 1), the texture's index in w (-1 for
    // none).
    float4 tilingStochasticTexture;
    // Metallic in x, the normal map's scale in y, the normal map's index in z
    // and the metallic-roughness map's in w (-1 for none; photoreal.md M3a).
    float4 metallicMaps;
    // In x, 1 where the texture's alpha is left out (a mesh file's part,
    // which is opaque), 0 where it is how much of the surface there is; in
    // y glass's transmission and in z its index of refraction (M3c).
    float4 coverageGlass;
};

struct TextureSlot
{
    texture2d<float> texture;
};

// A glowing instance the tracer samples as a light: what it emits, its area
// in the world, the chance it is the one a light sample picks, that chance
// summed over it and every emitter before it, and its triangles from
// firstTriangle on — or, for a lamp (the library's sphere, scaled alike on
// every axis), its centre and radius, which a light sample finds by the cone
// of directions it fills rather than by its triangles.
struct GpuEmitter
{
    float4 radiance;
    // The centre in xyz, the radius in w; 0 for an emitter sampled by its
    // triangles.
    float4 sphere;
    uint firstTriangle;
    uint triangleCount;
    float area;
    float probability;
    float cumulative;
    uint padding0;
    uint padding1;
    uint padding2;
};

// One of an emitter's triangles, in the world: a corner, and in w the share of
// the emitter's area it and the triangles before it hold; its two edges.
struct GpuEmitterTriangle
{
    float4 cornerCumulative;
    float4 edge1;
    float4 edge2;
};

struct GpuFrame
{
    float4x4 inverseViewProjection;
    float4x4 viewProjection;
    // The eye in xyz; in w, how wide a pixel is as an angle, for a texture's
    // mip level.
    float4 eyeSpread;
    float4 sunDirection;
    // The sun's colour in xyz, its intensity in w.
    float4 sunColorIntensity;
    float4 ambient;
    uint width;
    uint height;
    uint sampleIndex;
    uint seed;
    uint stampRow;
    // 0 lights a hit as raster does; more is how many times a path bounces.
    uint bounces;
    float stamp;
    uint emitterCount;
    // A Debug lever's busy work, for a dispatch that runs too long.
    uint busyIterations;
    // Whether anything in the frame can be seen through, and so whether the
    // front layer is written.
    uint hasSeeThrough;
    // The first row this dispatch traces: a sample of a large picture is
    // traced a band of rows at a time (PathTracer.h).
    uint rowStart;
    // Whether anything in the frame is glass (photoreal.md M3c), and so
    // whether a shadow ray looks for what it crosses.
    uint hasGlass;
    // The camera a frame ago, unjittered, for motion.
    float4x4 previousViewProjection;
    // What raster leaves where nothing is hit, in xyz as the linear light the
    // composite turns back into it: a real-time frame's picture carries its
    // own background, since the upscaler keeps no coverage.
    float4 background;
    // A real-time frame's jitter in xy (where in each pixel its ray goes,
    // from the pixel's corner, the same for every pixel); in z how much finer
    // the target's pixels are than this dispatch's, so a texture is read
    // with the target's footprint; in w the scale of the denoiser's
    // logarithmic depth.
    float4 jitterFootprint;
    // A physical sky (photoreal.md M2a): in x whether there is one (its
    // sky-view table bound as World::skyView), in y how many times its table
    // is to be taken (the light's pre-exposure), in z whether a camera ray
    // that meets nothing shows it, in w the cosine within which that ray meets
    // the sun's disk; the disk's radiance, pre-exposed, in sunDisk.
    float4 sky;
    float4 sunDisk;
    // A Debug build's levers (set_path_tracing_debug, photoreal.md M4b): 1
    // leaves mirror images out (WalkMirrorImage), 2 keeps no specular apart,
    // 4 leaves the radiance cache out (M5a), 8 the reservoirs (M5b), 16 their
    // reuse of last frame's.
    uint debugFlags;
    // Whether this frame's paths read and fill the radiance cache (M5a): a
    // real-time frame's, never a still picture's, which stays the reference.
    uint usesRadianceCache;
    // Whether its first points take the glows' light from reservoirs (M5b):
    // a real-time frame's too.
    uint usesReservoirs;
    uint padding3;
};

// What the kernel reads beside the structures, as one argument.
struct World
{
    device const GpuInstance* instances;
    device const GpuMesh* meshes;
    device const GpuGeometry* geometries;
    device const GpuMaterial* materials;
    device const TextureSlot* textures;
    device const GpuEmitter* emitters;
    device const GpuEmitterTriangle* emitterTriangles;
    texture2d<float> skyView;
    // The radiance cache (photoreal.md M5a), for a frame that uses it; null
    // otherwise.
    device atomic_uint* cacheKeys;
    device atomic_float* cacheSums;
    device const float4* cacheRadiance;
};

// The physical sky's table, read between its texels and never past its edge.
constexpr sampler kSkySampler(address::clamp_to_edge, filter::linear);

// Atmosphere::SkyViewCoordinates.
float2 SkyViewCoordinates(float3 direction, float3 sunDirection)
{
    float elevation = asin(clamp(direction.y, -1.0, 1.0));
    float v = 0.5 + 0.5 * ((elevation < 0.0) ? -1.0 : 1.0) * sqrt(abs(elevation) / (0.5 * M_PI_F));
    float2 sunward = (length(sunDirection.xz) > 1e-6) ? normalize(sunDirection.xz) : float2(1.0, 0.0);
    float horizontalLength = length(direction.xz);
    float azimuthCosine = (horizontalLength > 1e-6) ? clamp(dot(direction.xz / horizontalLength, sunward), -1.0, 1.0)
                                                    : 1.0;
    return float2(acos(azimuthCosine) / M_PI_F, v);
}

// What a ray that meets nothing brings back: the scene's sky — a uniform one,
// its ambient (D5), or a physical one's table, pre-exposed (photoreal.md M2a).
// The sun's disk is not in it: the sun is the light sample's.
float3 SkyLight(float3 direction, constant GpuFrame& frame, thread const World& world)
{
    if (frame.sky.x == 0.0)
    {
        return frame.ambient.xyz;
    }
    return world.skyView.sample(kSkySampler, SkyViewCoordinates(direction, frame.sunDirection.xyz)).rgb * frame.sky.y;
}

// The instance masks: what stops light (and whose depth is written), what
// is seen through, which no shadow ray meets, as raster's see-through meshes
// cast no shadow, and glass (photoreal.md M3c), which a shadow ray crosses,
// dimmed (ShadowTransmittance).
constant uint kOpaqueMask = 1;
constant uint kGlassMask = 4;
constant uint kAnyMask = 7;
// The times a path may cross glass, in and out, before glass is lit as an
// opaque surface: a crossing is not a bounce, or a ball of it would be dark
// at a bounce or two, and a shadow ray crosses as many.
constant uint kGlassCrossings = 8;
// The roughness below which a first point's gloss is a sharp reflection, kept
// apart from the denoiser (photoreal.md M4b): one sample a pixel of it is
// nearly clean, and blurred with the diffuse light it was a smear.
constant float kSharpSpecularRoughness = 0.2;
// What a camera ray sees a mirror image in rather than a surface (M4b): smooth
// glass, and a smooth metal. SceneRenderer.cpp's albedo pass marks the same.
constant float kMirrorShare = 0.5;
// The narrowest GGX width glass is sampled with.
constant float kSmoothGlassWidth = 1e-4;
// The see-through entities a path remembers crossing, each counted once; one
// it crosses after that many is counted every time.
constant uint kRememberedCrossings = 4;
// The surfaces one ray may pass through, see-through ones and their far
// sides, before it gives up.
constant uint kPassableSurfaces = 16;
// The bounce, counted from 0, from which a path may end at random (Russian
// roulette), with the chance its throughput gives it.
constant uint kFirstRouletteBounce = 2;
// How much wider a footprint gets, as an angle, at a bounce off the diffuse
// lobe: what such a ray brings back is the light of a wide patch, so its
// texture is read that blurred.
constant float kDiffuseSpread = 0.5;

// A 32-bit hash (Wellons' lowbias32): every sample's random numbers come from
// its pixel, its index and the seed alone, so the same request makes the same
// picture.
uint HashBits(uint value)
{
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return value;
}

// --- The radiance cache (photoreal.md M5a): a hash grid over the world, its
// cells cubes as wide as 1.5 % of their distance from the camera (a power of
// two times 10 cm), each side of a surface a cell of its own (the normal's
// dominant axis and sign). A real-time path writes, at each point it left
// by a diffuse bounce, the light that bounce brought back over the point's
// diffuse albedo (the incoming radiance the bounce sampled, cosine-weighted);
// the resolve (resolveRadianceCache) folds each frame's into the cell's
// running mean; and a path that has no bounce left takes its last point's
// diffuse albedo times its cell's mean, where it ended in nothing before. So
// one bounce a frame carries every bounce before it, a frame at a time: the
// light a room gets from its walls' light. kRadianceCacheEntries is
// PathTracerMetal.mm's too.
constant uint kRadianceCacheEntries = 1u << 20;
constant uint kRadianceCacheProbes = 8;
constant float kRadianceCacheCellBase = 0.1;
constant float kRadianceCacheCellPerDistance = 0.015;

// A point's cell: where in the table to look first, and the key that says
// the entry is this cell's (never 0, which is an empty entry).
void RadianceCacheCell(float3 position, float3 normal, float3 eye, thread uint& outIndex, thread uint& outKey)
{
    float wanted = max(kRadianceCacheCellBase, distance(position, eye) * kRadianceCacheCellPerDistance);
    uint level = uint(clamp(ceil(log2(wanted / kRadianceCacheCellBase)), 0.0, 15.0));
    float size = kRadianceCacheCellBase * float(1u << level);
    int3 cell = int3(floor(position / size));
    float3 magnitude = abs(normal);
    uint axis = (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z) ? 0u : ((magnitude.y >= magnitude.z) ? 1u : 2u);
    uint side = (normal[axis] >= 0.0) ? 0u : 1u;
    uint hash = HashBits(uint(cell.x) ^ HashBits(uint(cell.y) ^ HashBits(uint(cell.z) ^
                                                                       HashBits(level * 8u + axis * 2u + side))));
    outIndex = hash & (kRadianceCacheEntries - 1u);
    outKey = HashBits(hash ^ 0x9e3779b9u) | 1u;
}

// The cell's mean incoming radiance, and whether it has one.
bool ReadRadianceCache(float3 position, float3 normal, float3 eye, thread const World& world, thread float3& outLight)
{
    uint index;
    uint key;
    RadianceCacheCell(position, normal, eye, index, key);
    for (uint probe = 0; probe < kRadianceCacheProbes; ++probe)
    {
        uint slot = (index + probe) & (kRadianceCacheEntries - 1u);
        uint found = atomic_load_explicit(&world.cacheKeys[slot], memory_order_relaxed);
        if (found == key)
        {
            float4 cached = world.cacheRadiance[slot];
            outLight = cached.rgb;
            return cached.w > 0.0;
        }
        if (found == 0u)
        {
            return false;
        }
    }
    return false;
}

// A sample of a cell's incoming radiance, added to what the frame gathers for
// it; dropped when the cell has no entry within its probes and none is free.
void WriteRadianceCache(float3 position, float3 normal, float3 eye, float3 light, thread const World& world)
{
    if (!all(isfinite(light)))
    {
        return;
    }
    uint index;
    uint key;
    RadianceCacheCell(position, normal, eye, index, key);
    for (uint probe = 0; probe < kRadianceCacheProbes; ++probe)
    {
        uint slot = (index + probe) & (kRadianceCacheEntries - 1u);
        uint found = atomic_load_explicit(&world.cacheKeys[slot], memory_order_relaxed);
        if (found == 0u)
        {
            uint expected = 0u;
            if (atomic_compare_exchange_weak_explicit(&world.cacheKeys[slot], &expected, key, memory_order_relaxed,
                                                      memory_order_relaxed))
            {
                found = key;
            }
            else
            {
                found = expected;
            }
        }
        if (found == key)
        {
            atomic_fetch_add_explicit(&world.cacheSums[4 * slot], light.r, memory_order_relaxed);
            atomic_fetch_add_explicit(&world.cacheSums[4 * slot + 1], light.g, memory_order_relaxed);
            atomic_fetch_add_explicit(&world.cacheSums[4 * slot + 2], light.b, memory_order_relaxed);
            atomic_fetch_add_explicit(&world.cacheSums[4 * slot + 3], 1.0, memory_order_relaxed);
            return;
        }
    }
}

float NextRandom(thread uint& state)
{
    state = HashBits(state);
    return float(state >> 8) * (1.0 / 16777216.0);
}

// The dimensions a sample spends first — where in the pixel, and which way the
// first two bounces leave — as one point of Roberts' R6 sequence (the
// generalised golden ratio, 2018), turned by a random offset of the pixel's
// own (Cranley-Patterson): a pixel's samples then cover those six dimensions
// evenly rather than at random, so its picture settles sooner, and the offset
// keeps neighbouring pixels' errors apart. The steps are 1/phi^i for
// phi^7 = phi + 1, as 32-bit fractions, so a sample's point is exact however
// many came before it.
constant uint kR6Steps[6] = {3859688306u, 3468523226u, 3117001274u, 2801104767u, 2517223199u, 2262111973u};

struct SamplePoint
{
    float2 jitter;
    float2 firstBounce;
    float2 secondBounce;
};

SamplePoint PointOfSample(uint2 position, uint sampleIndex, uint seed)
{
    uint offsetState = HashBits(position.x + HashBits(position.y + HashBits(seed ^ 0x9e3779b9u)));
    float coordinates[6];
    for (uint dimension = 0; dimension < 6; ++dimension)
    {
        float step = float((sampleIndex * kR6Steps[dimension]) >> 8) * (1.0 / 16777216.0);
        coordinates[dimension] = fract(NextRandom(offsetState) + step);
    }
    SamplePoint result;
    result.jitter = float2(coordinates[0], coordinates[1]);
    result.firstBounce = float2(coordinates[2], coordinates[3]);
    result.secondBounce = float2(coordinates[4], coordinates[5]);
    return result;
}

float3 DecodeSrgb(float3 encoded)
{
    float3 toe = encoded / 12.92;
    float3 curve = precise::pow((encoded + 0.055) / 1.055, float3(2.4));
    return select(curve, toe, encoded <= 0.04045);
}

float Luminance(float3 linearColor)
{
    return dot(linearColor, float3(0.2126, 0.7152, 0.0722));
}

// Raster's sun highlight (SceneRenderer.cpp, SunHighlight), as it is there.
float SunHighlight(float3 normal, float3 viewDirection, float3 sunDirection, float roughness)
{
    float3 halfway = normalize(sunDirection + viewDirection);
    float width = max(roughness * roughness, 0.01);
    float exponent = 2.0 / (width * width) - 2.0;
    float normalization = (exponent + 8.0) / 25.13274;
    return (1.0 - roughness) * kSpecularReflectance * normalization *
           precise::pow(max(dot(normal, halfway), 0.0), exponent);
}

// Raster's lobe per unit of reflectance, for a metal (SceneRenderer.cpp,
// SunLobe).
float SunLobe(float3 normal, float3 viewDirection, float3 sunDirection, float roughness)
{
    float3 halfway = normalize(sunDirection + viewDirection);
    float width = max(roughness * roughness, 0.01);
    float exponent = 2.0 / (width * width) - 2.0;
    float normalization = (exponent + 8.0) / 25.13274;
    return normalization * precise::pow(max(dot(normal, halfway), 0.0), exponent);
}

// Raster's hex-tiling (SceneRenderer.cpp, SampleStochastic), with the
// footprint a compute kernel works out from ray differentials where a fragment
// shader has its derivatives, turned with each hex as raster's are.
float2 HexHash(int2 cell)
{
    float2 lattice = float2(cell);
    lattice = float2(dot(lattice, float2(127.1, 311.7)), dot(lattice, float2(269.5, 183.3)));
    return fract(sin(lattice) * 43758.5453);
}

constant float kHexScale = 3.4641016;
constant float kHexSkew = 0.57735027;
constant float kHexStretch = 1.15470054;

void HexGrid(float2 tiledUv, thread float3& weights, thread int2& id1, thread int2& id2, thread int2& id3)
{
    tiledUv *= kHexScale;
    float2 skewed = float2(tiledUv.x - kHexSkew * tiledUv.y, kHexStretch * tiledUv.y);
    int2 base = int2(floor(skewed));
    float3 local = float3(fract(skewed), 0.0);
    local.z = 1.0 - local.x - local.y;
    if (local.z > 0.0)
    {
        weights = float3(local.z, local.y, local.x);
        id1 = base;
        id2 = base + int2(0, 1);
        id3 = base + int2(1, 0);
    }
    else
    {
        weights = float3(-local.z, 1.0 - local.y, 1.0 - local.x);
        id1 = base + int2(1, 1);
        id2 = base + int2(1, 0);
        id3 = base + int2(0, 1);
    }
}

float2 HexCentre(int2 id)
{
    float2 corner = float2(id);
    return float2(corner.x + 0.5 * corner.y, corner.y / kHexStretch) / kHexScale;
}

// GL's: repeated, trilinear, and 8x anisotropic (TextureLoader.cpp).
constexpr sampler kRepeatSampler(address::repeat, filter::linear, mip_filter::linear, max_anisotropy(8));

float4 SampleHex(texture2d<float> image, int2 id, float2 tiledUv, float2 tiledUvPerPixelX, float2 tiledUvPerPixelY)
{
    float angle = HexHash(id).x * 6.2831853;
    float2 offset = HexHash(id + int2(1009, 1013));
    float cosine = cos(angle);
    float sine = sin(angle);
    float2x2 turn = float2x2(float2(cosine, sine), float2(-sine, cosine));
    float2 centre = HexCentre(id);
    float2 turned = turn * (tiledUv - centre) + centre + offset;
    return image.sample(kRepeatSampler, turned, gradient2d(turn * tiledUvPerPixelX, turn * tiledUvPerPixelY));
}

float4 SampleStochastic(texture2d<float> image, float2 tiledUv, float2 tiledUvPerPixelX, float2 tiledUvPerPixelY)
{
    float3 weights;
    int2 id1;
    int2 id2;
    int2 id3;
    HexGrid(tiledUv, weights, id1, id2, id3);
    float4 sample1 = SampleHex(image, id1, tiledUv, tiledUvPerPixelX, tiledUvPerPixelY);
    float4 sample2 = SampleHex(image, id2, tiledUv, tiledUvPerPixelX, tiledUvPerPixelY);
    float4 sample3 = SampleHex(image, id3, tiledUv, tiledUvPerPixelX, tiledUvPerPixelY);

    const float3 kLuma = float3(0.299, 0.587, 0.114);
    float3 brightness = float3(dot(sample1.rgb, kLuma), dot(sample2.rgb, kLuma), dot(sample3.rgb, kLuma));
    float3 sharpened = mix(float3(1.0), brightness, 0.6) * precise::pow(weights, float3(7.0));
    sharpened /= max(sharpened.x + sharpened.y + sharpened.z, 1e-6);
    return sharpened.x * sample1 + sharpened.y * sample2 + sharpened.z * sample3;
}

// A ray through a point of the pixel, from the near plane, as raster clips
// what is nearer.
ray CameraRay(constant GpuFrame& frame, uint2 position, float2 offset)
{
    float2 ndc = (float2(position) + offset) / float2(frame.width, frame.height) * 2.0 - 1.0;
    float4 nearPoint = frame.inverseViewProjection * float4(ndc, -1.0, 1.0);
    float4 farPoint = frame.inverseViewProjection * float4(ndc, 1.0, 1.0);
    nearPoint /= nearPoint.w;
    farPoint /= farPoint.w;
    ray result;
    result.origin = nearPoint.xyz;
    result.direction = normalize(farPoint.xyz - nearPoint.xyz);
    result.min_distance = 0.0;
    // To the far plane, which raster clips at too.
    result.max_distance = length(farPoint.xyz - nearPoint.xyz);
    return result;
}

// Any of a material's images, laid on as its texture is.
float4 SampleLaidOn(texture2d<float> image, bool isStochastic, float2 tiledUv, float2 perPixelX, float2 perPixelY)
{
    return isStochastic ? SampleStochastic(image, tiledUv, perPixelX, perPixelY)
                        : image.sample(kRepeatSampler, tiledUv, gradient2d(perPixelX, perPixelY));
}

// Where a ray meets the plane of a triangle; the ray's own origin for one that
// runs along it.
float3 OnPlane(ray along, float3 planePoint, float3 planeNormal)
{
    float facing = dot(along.direction, planeNormal);
    if (abs(facing) < 1e-8)
    {
        return along.origin;
    }
    return along.origin + along.direction * (dot(planePoint - along.origin, planeNormal) / facing);
}

// A point's place in the triangle (corner, corner + edge1, corner + edge2), as
// the weights of edge1 and edge2.
float2 Barycentric(float3 location, float3 corner, float3 edge1, float3 edge2)
{
    float3 offset = location - corner;
    float edge11 = dot(edge1, edge1);
    float edge12 = dot(edge1, edge2);
    float edge22 = dot(edge2, edge2);
    float offset1 = dot(offset, edge1);
    float offset2 = dot(offset, edge2);
    float determinant = edge11 * edge22 - edge12 * edge12;
    if (abs(determinant) < 1e-20)
    {
        return float2(0.0);
    }
    return float2(edge22 * offset1 - edge12 * offset2, edge11 * offset2 - edge12 * offset1) / determinant;
}

// The material a hit's instance and part are in: a mesh file's part is in
// its own, which its entity's colour tints, its opacity dims and its glow
// adds to (photoreal.md M3b); anything else in its entity's.
GpuMaterial MaterialAt(GpuInstance instance, GpuGeometry geometry, thread const World& world)
{
    GpuMaterial material = world.materials[instance.materialIndex];
    if (geometry.materialIndex > 0)
    {
        GpuMaterial own = world.materials[geometry.materialIndex - 1];
        own.albedoRoughness.xyz *= material.albedoRoughness.xyz;
        own.emissiveOpacity.xyz += material.emissiveOpacity.xyz;
        own.emissiveOpacity.w *= material.emissiveOpacity.w;
        material = own;
    }
    return material;
}

// What a ray met, read as raster's object shader would see that point.
struct Surface
{
    float3 position;
    // Raster's normal: each corner's through the normal matrix and made unit,
    // the three blended, made unit again.
    float3 normal;
    // The triangle's own, turned to the side `normal` is on.
    float3 faceNormal;
    // Where a shadow ray leaves from: the smooth surface the corners' normals
    // describe rather than the flat facet (Hanika, "Hacking the shadow
    // terminator", 2021), so a faceted sphere's terminator is as smooth as
    // raster's.
    float3 smoothPoint;
    float3 albedo;
    // A texel's alpha: raster blends it over what is behind; here it is how
    // much of the pixel the hit covers.
    float coverage;
    float roughness;
    // How much of it is metal, and the reflectance its highlight has head-on
    // (F0): a dielectric's 4 %, a metal's its colour.
    float metallic;
    float3 reflectance;
    // Glass: how much of what it does not reflect passes through, and its
    // index of refraction.
    float transmission;
    float ior;
    float3 emissive;
    float opacity;
    uint emitterSlot;
};

// The surface a ray met at `distance`. A camera ray reads its texture with
// the footprint GL's derivatives give a fragment (the rays through the next
// pixel across and the next one up, where they meet the triangle's plane);
// any other ray with a cone `coneWidth` wide where it lands.
Surface ReadSurface(uint instanceId, uint geometryId, uint primitiveId, float2 barycentric, ray along, float distance,
                    thread const World& world, constant GpuFrame& frame, bool isCameraRay, uint2 pixel, float2 jitter,
                    float coneWidth)
{
    GpuInstance instance = world.instances[instanceId];
    GpuMesh mesh = world.meshes[instance.meshIndex];
    GpuGeometry geometry = world.geometries[mesh.firstGeometry + geometryId];
    GpuMaterial material = MaterialAt(instance, geometry, world);

    uint first = 3 * primitiveId;
    uint corner0 = first;
    uint corner1 = first + 1;
    uint corner2 = first + 2;
    if (geometry.indices != nullptr)
    {
        corner0 = geometry.indices[geometry.firstIndex + first];
        corner1 = geometry.indices[geometry.firstIndex + first + 1];
        corner2 = geometry.indices[geometry.firstIndex + first + 2];
    }
    PackedVertex vertex0 = geometry.vertices[corner0];
    PackedVertex vertex1 = geometry.vertices[corner1];
    PackedVertex vertex2 = geometry.vertices[corner2];
    float weight0 = 1.0 - barycentric.x - barycentric.y;

    Surface surface;
    float3x3 normalMatrix = float3x3(instance.normalColumns[0].xyz, instance.normalColumns[1].xyz,
                                     instance.normalColumns[2].xyz);
    float3 normal0 = normalize(normalMatrix * float3(vertex0.normal));
    float3 normal1 = normalize(normalMatrix * float3(vertex1.normal));
    float3 normal2 = normalize(normalMatrix * float3(vertex2.normal));
    surface.normal = normalize(weight0 * normal0 + barycentric.x * normal1 + barycentric.y * normal2);

    float3 world0 = (instance.model * float4(float3(vertex0.position), 1.0)).xyz;
    float3 world1 = (instance.model * float4(float3(vertex1.position), 1.0)).xyz;
    float3 world2 = (instance.model * float4(float3(vertex2.position), 1.0)).xyz;
    float3 edge1 = world1 - world0;
    float3 edge2 = world2 - world0;
    surface.position = along.origin + along.direction * distance;
    surface.faceNormal = normalize(cross(edge1, edge2));
    if (dot(surface.faceNormal, surface.normal) < 0.0)
    {
        surface.faceNormal = -surface.faceNormal;
    }
    surface.smoothPoint = surface.position -
                          (weight0 * min(dot(surface.position - world0, normal0), 0.0) * normal0 +
                           barycentric.x * min(dot(surface.position - world1, normal1), 0.0) * normal1 +
                           barycentric.y * min(dot(surface.position - world2, normal2), 0.0) * normal2);

    surface.albedo = material.albedoRoughness.xyz * geometry.sectionColor.xyz;
    surface.roughness = material.albedoRoughness.w;
    surface.emissive = material.emissiveOpacity.xyz;
    surface.opacity = material.emissiveOpacity.w;
    surface.emitterSlot = instance.emitterSlot;
    surface.coverage = 1.0;
    surface.metallic = material.metallicMaps.x;

    int textureIndex = int(material.tilingStochasticTexture.w);
    int normalMapIndex = int(material.metallicMaps.z);
    int metallicRoughnessMapIndex = int(material.metallicMaps.w);
    if (textureIndex >= 0 || normalMapIndex >= 0 || metallicRoughnessMapIndex >= 0)
    {
        float2 tiling = material.tilingStochasticTexture.xy;
        float2 tiled0 = float2(vertex0.uv) * tiling;
        float2 tiledEdge1 = float2(vertex1.uv) * tiling - tiled0;
        float2 tiledEdge2 = float2(vertex2.uv) * tiling - tiled0;
        float2 hitWeights = Barycentric(surface.position, world0, edge1, edge2);
        float2 tiledUv = tiled0 + hitWeights.x * tiledEdge1 + hitWeights.y * tiledEdge2;

        float2 perPixelX;
        float2 perPixelY;
        if (isCameraRay)
        {
            float3 planeNormal = cross(edge1, edge2);
            float2 acrossWeights = Barycentric(OnPlane(CameraRay(frame, pixel, jitter + float2(1.0, 0.0)), world0,
                                                       planeNormal), world0, edge1, edge2);
            float2 upWeights = Barycentric(OnPlane(CameraRay(frame, pixel, jitter + float2(0.0, 1.0)), world0,
                                                   planeNormal), world0, edge1, edge2);
            perPixelX = (acrossWeights.x - hitWeights.x) * tiledEdge1 + (acrossWeights.y - hitWeights.y) * tiledEdge2;
            perPixelY = (upWeights.x - hitWeights.x) * tiledEdge1 + (upWeights.y - hitWeights.y) * tiledEdge2;
            perPixelX *= frame.jitterFootprint.z;
            perPixelY *= frame.jitterFootprint.z;
        }
        else
        {
            // The cone's footprint on the triangle's plane: stretched along
            // the way the ray runs over it, by how slanted it arrives.
            float3 planeNormal = surface.faceNormal;
            float slant = max(abs(dot(along.direction, planeNormal)), 0.05);
            float3 alongPlane = along.direction - dot(along.direction, planeNormal) * planeNormal;
            float alongLength = length(alongPlane);
            float3 axis1 = (alongLength > 1e-6) ? alongPlane / alongLength : normalize(edge1);
            float3 axis2 = cross(planeNormal, axis1);
            float2 stepWeights1 = Barycentric(world0 + axis1 * (coneWidth / slant), world0, edge1, edge2);
            float2 stepWeights2 = Barycentric(world0 + axis2 * coneWidth, world0, edge1, edge2);
            perPixelX = stepWeights1.x * tiledEdge1 + stepWeights1.y * tiledEdge2;
            perPixelY = stepWeights2.x * tiledEdge1 + stepWeights2.y * tiledEdge2;
        }

        bool isStochastic = material.tilingStochasticTexture.z > 0.5;
        if (textureIndex >= 0)
        {
            float4 texel = SampleLaidOn(world.textures[textureIndex].texture, isStochastic, tiledUv, perPixelX,
                                        perPixelY);
            surface.albedo = surface.albedo * DecodeSrgb(texel.rgb);
            surface.coverage = (material.coverageGlass.x > 0.5) ? 1.0 : texel.a;
        }
        // The maps are data: read as they are stored, never decoded.
        if (metallicRoughnessMapIndex >= 0)
        {
            float4 texel = SampleLaidOn(world.textures[metallicRoughnessMapIndex].texture, isStochastic, tiledUv,
                                        perPixelX, perPixelY);
            surface.roughness = surface.roughness * texel.g;
            surface.metallic = surface.metallic * texel.b;
        }
        if (normalMapIndex >= 0)
        {
            // The triangle's own frame, the world's directions the UV runs
            // along over it, made square to the shading normal: what a
            // tangent baked into the mesh would have been, for a mesh that
            // has none.
            float determinant = tiledEdge1.x * tiledEdge2.y - tiledEdge2.x * tiledEdge1.y;
            if (abs(determinant) > 1e-12)
            {
                float3 alongU = (edge1 * tiledEdge2.y - edge2 * tiledEdge1.y) / determinant;
                float3 alongV = (edge2 * tiledEdge1.x - edge1 * tiledEdge2.x) / determinant;
                float3 tangent = alongU - surface.normal * dot(surface.normal, alongU);
                if (dot(tangent, tangent) > 1e-20)
                {
                    tangent = normalize(tangent);
                    float3 bitangent = cross(surface.normal, tangent);
                    if (dot(bitangent, alongV) < 0.0)
                    {
                        bitangent = -bitangent;
                    }
                    float3 bump = SampleLaidOn(world.textures[normalMapIndex].texture, isStochastic, tiledUv,
                                               perPixelX, perPixelY).xyz * 2.0 - 1.0;
                    bump.xy *= material.metallicMaps.y;
                    float3 mapped = tangent * bump.x + bitangent * bump.y + surface.normal * bump.z;
                    if (dot(mapped, mapped) > 0.0)
                    {
                        surface.normal = normalize(mapped);
                    }
                }
            }
        }
    }
    surface.reflectance = mix(float3(kSpecularReflectance), surface.albedo, surface.metallic);
    surface.transmission = material.coverageGlass.y;
    surface.ior = material.coverageGlass.z;
    // With no bounce to refract it, glass is raster's see-through: what it
    // reflects covers, the rest lets what is behind through
    // (SceneRenderer.cpp, u_transmission).
    if (surface.transmission > 0.0 && frame.bounces == 0)
    {
        float reflectance = (surface.ior - 1.0) / (surface.ior + 1.0);
        reflectance = reflectance * reflectance;
        // By the side the ray meets (its far side, seen from within, is see-
        // through too), clamped: a cosine a rounding past 1 would make pow's
        // base negative.
        float complement = 1.0 - clamp(abs(dot(surface.normal, along.direction)), 0.0, 1.0);
        float fresnel = reflectance + (1.0 - reflectance) * precise::pow(complement, 5.0);
        surface.opacity *= mix(1.0, fresnel, surface.transmission);
        surface.transmission = 0.0;
    }
    return surface;
}

// How far off a surface a ray it sends leaves, so it does not meet the
// surface it left: a millimetre, and more the farther the point is from the
// camera, where floats are coarser.
float LeavingGap(float3 position, constant GpuFrame& frame)
{
    return 1e-3 + 1e-5 * distance(position, frame.eyeSpread.xyz);
}

// Just past a surface a ray met, to find what is behind it.
float PassingDistance(float distance)
{
    return distance + 1e-4 + 1e-6 * distance;
}

// Whether nothing that stops light is in the way, for `length` along the ray.
bool IsUnblocked(float3 origin, float3 direction, float length, instance_acceleration_structure scene)
{
    intersector<triangle_data, instancing> anyHit;
    anyHit.assume_geometry_type(geometry_type::triangle);
    anyHit.force_opacity(forced_opacity::opaque);
    anyHit.accept_any_intersection(true);
    ray shadowRay;
    shadowRay.origin = origin;
    shadowRay.direction = direction;
    shadowRay.min_distance = 0.0;
    shadowRay.max_distance = length;
    return anyHit.intersect(shadowRay, scene, kOpaqueMask).type == intersection_type::none;
}

// The share of light a smooth dielectric reflects, arriving at `cosine` to
// its normal, `eta` the index it leaves over the one it enters; 1 past the
// critical angle, where all of it is reflected.
float FresnelDielectric(float cosine, float eta)
{
    float sineTransmittedSquared = eta * eta * max(1.0 - cosine * cosine, 0.0);
    if (sineTransmittedSquared >= 1.0)
    {
        return 1.0;
    }
    float cosineTransmitted = sqrt(1.0 - sineTransmittedSquared);
    float perpendicular = (eta * cosine - cosineTransmitted) / (eta * cosine + cosineTransmitted);
    float parallel = (cosine - eta * cosineTransmitted) / (cosine + eta * cosineTransmitted);
    return 0.5 * (perpendicular * perpendicular + parallel * parallel);
}

// What reaches the end of an unblocked shadow ray through the glass it
// crosses (photoreal.md M3c): unbent — the light a ball of glass focuses
// (its caustic) is out of scope — and at each crossing the share no
// reflection keeps, times the square root of the glass's tint and
// transmission, so a closed body, crossed twice, tints the light once. A
// part of a glass instance that is not glass stops it.
float3 ShadowTransmittance(float3 origin, float3 direction, float length, constant GpuFrame& frame,
                           instance_acceleration_structure scene, thread const World& world)
{
    if (frame.hasGlass == 0)
    {
        return float3(1.0);
    }
    intersector<triangle_data, instancing> closest;
    closest.assume_geometry_type(geometry_type::triangle);
    closest.force_opacity(forced_opacity::opaque);
    ray shadowRay;
    shadowRay.origin = origin;
    shadowRay.direction = direction;
    shadowRay.min_distance = 0.0;
    shadowRay.max_distance = length;
    float3 transmittance = float3(1.0);
    for (uint crossing = 0; crossing < kGlassCrossings; ++crossing)
    {
        auto hit = closest.intersect(shadowRay, scene, kGlassMask);
        if (hit.type != intersection_type::triangle)
        {
            return transmittance;
        }
        GpuInstance instance = world.instances[hit.instance_id];
        GpuMesh mesh = world.meshes[instance.meshIndex];
        GpuMaterial material = MaterialAt(instance, world.geometries[mesh.firstGeometry + hit.geometry_id], world);
        float transmission = material.coverageGlass.y;
        if (transmission <= 0.0)
        {
            return float3(0.0);
        }
        float reflectance = (material.coverageGlass.z - 1.0) / (material.coverageGlass.z + 1.0);
        transmittance *= (1.0 - reflectance * reflectance) * sqrt(transmission * material.albedoRoughness.xyz);
        shadowRay.min_distance = PassingDistance(hit.distance);
    }
    return float3(0.0);
}

// The light raster's object shader gives a point (M2's parity: the sun by one
// shadow ray, the fill unoccluded, raster's own highlight, the glow): what
// `bounces` 0 draws, and what a see-through surface adds wherever it is met.
float3 ShadeAsRaster(Surface surface, float3 viewDirection, constant GpuFrame& frame,
                     instance_acceleration_structure scene)
{
    float3 sunDirection = frame.sunDirection.xyz;
    float diffuse = max(dot(surface.normal, sunDirection), 0.0);
    float visibility = 1.0;
    if (diffuse > 0.0)
    {
        float3 origin = surface.smoothPoint + surface.faceNormal * LeavingGap(surface.position, frame);
        visibility = IsUnblocked(origin, sunDirection, INFINITY, scene) ? 1.0 : 0.0;
    }

    float3 sunColor = frame.sunColorIntensity.xyz;
    float sunIntensity = frame.sunColorIntensity.w;
    float3 light = frame.ambient.xyz + kSunStrength * diffuse * visibility * sunIntensity * sunColor;
    float3 lit;
    if (surface.metallic > 0.0)
    {
        // Raster's metal, the fill standing for a uniform sky it reflects.
        float glossy = mix(1.0 - surface.roughness, 1.0, surface.metallic);
        lit = surface.albedo * (1.0 - surface.metallic) * light + surface.metallic * surface.reflectance * frame.ambient.xyz;
        if (diffuse > 0.0)
        {
            lit += glossy * surface.reflectance * SunLobe(surface.normal, viewDirection, sunDirection, surface.roughness) *
                   (kSunStrength * diffuse * visibility * sunIntensity) * sunColor;
        }
        return lit + surface.emissive;
    }
    lit = surface.albedo * light;
    if (surface.roughness < 1.0 && diffuse > 0.0)
    {
        lit += SunHighlight(surface.normal, viewDirection, sunDirection, surface.roughness) *
               (kSunStrength * diffuse * visibility * sunIntensity) * sunColor;
    }
    return lit + surface.emissive;
}

// --- The path BSDF (M3): Lambert, and a GGX lobe off a dielectric (F0 =
// kSpecularReflectance) weighted 1 - roughness, so a roughness of 1 is
// Lambert alone and an open matte face is lit exactly as raster lights it.
// It is written times pi, the units raster's light multiplies a colour in: a
// sun of raster's strength lights it as raster's does, and a sky of radiance
// `ambient` gives a face open to all of it `albedo * ambient`.

// An orthonormal basis around a unit vector (Duff et al., JCGT 2017).
void Basis(float3 normal, thread float3& tangent, thread float3& bitangent)
{
    float sign = (normal.z >= 0.0) ? 1.0 : -1.0;
    float scale = -1.0 / (sign + normal.z);
    float mixed = normal.x * normal.y * scale;
    tangent = float3(1.0 + sign * normal.x * normal.x * scale, sign * mixed, -sign * normal.x);
    bitangent = float3(mixed, sign + normal.y * normal.y * scale, -normal.y);
}

// The GGX width a roughness is, as raster's highlight takes it.
float LobeWidth(float roughness)
{
    return max(roughness * roughness, 0.01);
}

float GgxDistribution(float cosineHalfway, float width)
{
    float widthSquared = width * width;
    float denominator = cosineHalfway * cosineHalfway * (widthSquared - 1.0) + 1.0;
    return widthSquared / (M_PI_F * denominator * denominator);
}

float SmithMasking(float cosine, float width)
{
    float widthSquared = width * width;
    return 2.0 * cosine / (cosine + sqrt(widthSquared + (1.0 - widthSquared) * cosine * cosine));
}

float Fresnel(float cosine)
{
    float complement = 1.0 - cosine;
    float complementSquared = complement * complement;
    return kSpecularReflectance + (1.0 - kSpecularReflectance) * complementSquared * complementSquared * complement;
}

// Schlick's Fresnel off a reflectance of its own per channel, for a metal.
float3 FresnelOf(float cosine, float3 reflectance)
{
    float complement = 1.0 - cosine;
    float complementSquared = complement * complement;
    return reflectance + (1.0 - reflectance) * (complementSquared * complementSquared * complement);
}

// The lobe's directional albedo for a reflectance of 1 (SpecularAlbedo.h),
// between the table's entries.
float SpecularAlbedoAt(float cosine, float roughness)
{
    float column = clamp(cosine, 0.0, 1.0) * float(kSpecularAlbedoSize - 1);
    float row = clamp(roughness, 0.0, 1.0) * float(kSpecularAlbedoSize - 1);
    int column0 = min(int(column), kSpecularAlbedoSize - 2);
    int row0 = min(int(row), kSpecularAlbedoSize - 2);
    float across = column - float(column0);
    float up = row - float(row0);
    int at = row0 * kSpecularAlbedoSize + column0;
    float lower = mix(kSpecularAlbedo[at], kSpecularAlbedo[at + 1], across);
    float upper = mix(kSpecularAlbedo[at + kSpecularAlbedoSize], kSpecularAlbedo[at + kSpecularAlbedoSize + 1], across);
    return mix(lower, upper, up);
}

// How much of the lobe a metal keeps: weighted towards 1 as it is more metal,
// since a rough metal's spread-out reflection is its whole look, where a rough
// dielectric's fades to matte (raster's SunLobe weighs it alike).
float GlossyWeight(Surface surface)
{
    return mix(1.0 - surface.roughness, 1.0, surface.metallic);
}

// A metal's BSDF times pi: what is metal has no diffuse, its lobe has the
// metal's colour as Fresnel's reflectance, and what one bounce off the
// microfacets loses is given back (Turquin 2019: times 1 + F0 (1 / E - 1)),
// in the share that is metal — a dielectric keeps the lobe it always had.
float3 MetalBsdfTimesPi(Surface surface, float3 normal, float3 outgoing, float3 incoming)
{
    float3 value = surface.albedo * (1.0 - surface.metallic);
    float cosineOut = max(dot(normal, outgoing), 1e-4);
    float cosineIn = max(dot(normal, incoming), 1e-4);
    float3 halfway = normalize(outgoing + incoming);
    float width = LobeWidth(surface.roughness);
    float lobe = GgxDistribution(max(dot(normal, halfway), 0.0), width) * SmithMasking(cosineOut, width) *
                 SmithMasking(cosineIn, width) / (4.0 * cosineOut * cosineIn);
    float albedoOfLobe = max(SpecularAlbedoAt(cosineOut, surface.roughness), 1e-3);
    float3 compensation = 1.0 + surface.metallic * surface.reflectance * (1.0 / albedoOfLobe - 1.0);
    float3 fresnel = FresnelOf(max(dot(incoming, halfway), 0.0), surface.reflectance);
    return value + (M_PI_F * GlossyWeight(surface) * lobe) * fresnel * compensation;
}

// The BSDF times pi, for light arriving from `incoming` and leaving towards
// `outgoing`, both on the side `normal` points to.
float3 BsdfTimesPi(Surface surface, float3 normal, float3 outgoing, float3 incoming)
{
    if (surface.metallic > 0.0)
    {
        return MetalBsdfTimesPi(surface, normal, outgoing, incoming);
    }
    float3 value = surface.albedo;
    float glossy = 1.0 - surface.roughness;
    if (glossy > 0.0)
    {
        float cosineOut = max(dot(normal, outgoing), 1e-4);
        float cosineIn = max(dot(normal, incoming), 1e-4);
        float3 halfway = normalize(outgoing + incoming);
        float width = LobeWidth(surface.roughness);
        float specular = Fresnel(max(dot(incoming, halfway), 0.0)) *
                         GgxDistribution(max(dot(normal, halfway), 0.0), width) *
                         SmithMasking(cosineOut, width) * SmithMasking(cosineIn, width) / (4.0 * cosineOut * cosineIn);
        value += float3(M_PI_F * glossy * specular);
    }
    return value;
}

// Glass's reflection alone, times pi (photoreal.md M3c): the GGX lobe off a
// dielectric of its index, entered from the side `normal` points to. Its
// transmission is not a lobe a light sample can find through, and is
// sampled only (TracePath).
float3 GlassReflectionTimesPi(Surface surface, float3 normal, float3 outgoing, float3 incoming)
{
    float cosineOut = max(dot(normal, outgoing), 1e-4);
    float cosineIn = max(dot(normal, incoming), 1e-4);
    float3 halfway = normalize(outgoing + incoming);
    float width = LobeWidth(surface.roughness);
    bool isEntering = dot(surface.faceNormal, outgoing) >= 0.0;
    float eta = isEntering ? 1.0 / surface.ior : surface.ior;
    float lobe = GgxDistribution(max(dot(normal, halfway), 0.0), width) * SmithMasking(cosineOut, width) *
                 SmithMasking(cosineIn, width) / (4.0 * cosineOut * cosineIn);
    return float3(M_PI_F * FresnelDielectric(max(dot(incoming, halfway), 0.0), eta) * lobe);
}

// The chance a bounce follows the glossy lobe rather than the diffuse one:
// none on a matte surface, so its bounces are Lambert's own.
float GlossyChance(Surface surface, float3 normal, float3 outgoing)
{
    if (surface.metallic > 0.0)
    {
        // A pure metal has no diffuse lobe to choose.
        float metalGlossy = GlossyWeight(surface) * Luminance(FresnelOf(max(dot(normal, outgoing), 0.0),
                                                                        surface.reflectance));
        float metalDiffuse = Luminance(surface.albedo) * (1.0 - surface.metallic);
        if (metalDiffuse <= 0.0)
        {
            return 1.0;
        }
        return clamp(metalGlossy / (metalGlossy + metalDiffuse), 0.1, 0.9);
    }
    float glossy = (1.0 - surface.roughness) * Fresnel(max(dot(normal, outgoing), 0.0));
    if (glossy <= 0.0)
    {
        return 0.0;
    }
    return clamp(glossy / (glossy + Luminance(surface.albedo)), 0.1, 0.9);
}

// How likely a bounce is to leave along `incoming`, as a density per
// steradian: the cosine-weighted diffuse lobe and the visible-normal GGX one,
// mixed.
float BounceDensity(Surface surface, float3 normal, float3 outgoing, float3 incoming, float glossyChance)
{
    float cosineIn = dot(normal, incoming);
    if (cosineIn <= 0.0)
    {
        return 0.0;
    }
    float density = (1.0 - glossyChance) * cosineIn / M_PI_F;
    if (glossyChance > 0.0)
    {
        float width = LobeWidth(surface.roughness);
        float cosineOut = max(dot(normal, outgoing), 1e-4);
        float3 halfway = normalize(outgoing + incoming);
        density += glossyChance * SmithMasking(cosineOut, width) *
                   GgxDistribution(max(dot(normal, halfway), 0.0), width) / (4.0 * cosineOut);
    }
    return density;
}

// A microfacet normal seen from `outgoing` (both in the basis whose z is the
// normal), by Heitz's sampling of the visible normals (JCGT 2018).
float3 SampleVisibleNormal(float3 outgoing, float width, float first, float second)
{
    float3 stretched = normalize(float3(width * outgoing.x, width * outgoing.y, outgoing.z));
    float lengthSquared = stretched.x * stretched.x + stretched.y * stretched.y;
    float3 axis1 = (lengthSquared > 0.0) ? float3(-stretched.y, stretched.x, 0.0) * rsqrt(lengthSquared)
                                         : float3(1.0, 0.0, 0.0);
    float3 axis2 = cross(stretched, axis1);
    float radius = sqrt(first);
    float angle = 2.0 * M_PI_F * second;
    float along1 = radius * cos(angle);
    float along2 = radius * sin(angle);
    float blend = 0.5 * (1.0 + stretched.z);
    along2 = (1.0 - blend) * sqrt(max(1.0 - along1 * along1, 0.0)) + blend * along2;
    float3 normal = along1 * axis1 + along2 * axis2 +
                    sqrt(max(1.0 - along1 * along1 - along2 * along2, 0.0)) * stretched;
    return normalize(float3(width * normal.x, width * normal.y, max(normal.z, 0.0)));
}

// How much of the sky a sphere fills seen from `origin`, as 1 - cos of its
// half-angle, which stays exact for a small, far one; 0 from inside it.
float SphereConeSpan(float4 sphere, float3 origin)
{
    float3 toCentre = sphere.xyz - origin;
    float sineSquared = sphere.w * sphere.w / dot(toCentre, toCentre);
    if (sineSquared >= 1.0)
    {
        return 0.0;
    }
    return sineSquared / (1.0 + sqrt(1.0 - sineSquared));
}

// How likely a light sample from `origin` is to find this point of an
// emitter, as a density per steradian: by its triangles' area, or uniformly
// over a lamp's cone.
float EmitterDensity(GpuEmitter emitter, float3 origin, float distanceSquared, float cosineAtLight)
{
    if (emitter.sphere.w > 0.0)
    {
        float span = SphereConeSpan(emitter.sphere, origin);
        return (span > 0.0) ? emitter.probability / (2.0 * M_PI_F * span) : 0.0;
    }
    return emitter.probability * distanceSquared / (emitter.area * max(cosineAtLight, 1e-6));
}

// The power heuristic's weight (Veach, exponent 2) for the strategy whose
// density for the sample is `chosen`, against the other's.
float PowerHeuristic(float chosen, float other)
{
    float chosenSquared = chosen * chosen;
    return chosenSquared / (chosenSquared + other * other);
}

// The sun on a path's point, by one shadow ray toward it (D4): a hard sun,
// with none of the noise a sampled disc would add.
// Whether the sun is a disk the light samples (photoreal.md M2c): a physical
// sky's, its angular radius's cosine in frame.sky.w; any other is a point.
bool IsSoftSun(constant GpuFrame& frame)
{
    return frame.sky.x != 0.0 && frame.sky.w < 1.0;
}

// A direction to a point of the sun's disk, uniform over its cone: the shadow
// ray of a soft sun, whose penumbra is then the disk's own. A hard sun's is
// its direction, and draws no random number, so every other scene's picture
// is the one it was.
float3 TowardSun(constant GpuFrame& frame, thread uint& randomState)
{
    float3 sun = frame.sunDirection.xyz;
    if (!IsSoftSun(frame))
    {
        return sun;
    }
    float cosine = 1.0 - NextRandom(randomState) * (1.0 - frame.sky.w);
    float sine = sqrt(max(1.0 - cosine * cosine, 0.0));
    float turn = 2.0 * M_PI_F * NextRandom(randomState);
    float3 across = normalize(abs(sun.y) < 0.99 ? cross(sun, float3(0.0, 1.0, 0.0)) : cross(sun, float3(1.0, 0.0, 0.0)));
    float3 along = cross(sun, across);
    return normalize(sun * cosine + (across * cos(turn) + along * sin(turn)) * sine);
}

// The BSDF's diffuse lobe times pi: what of a light sample is diffuse, the
// rest of it the glossy lobe's (photoreal.md M4b). Glass has none.
float3 DiffuseTimesPi(Surface surface, bool isGlass)
{
    if (isGlass)
    {
        return float3(0.0);
    }
    return (surface.metallic > 0.0) ? surface.albedo * (1.0 - surface.metallic) : surface.albedo;
}

// The sun on a path's point; on glass, its glint off the reflection alone
// (GlassReflectionTimesPi), which no bounce finds again, since a bounce
// never meets the sun. `specularPart` is the glossy lobe's share of it.
float3 SunOnPath(Surface surface, float3 normal, float3 faceNormal, float3 origin, float3 outgoing, bool isGlass,
                 constant GpuFrame& frame, instance_acceleration_structure scene, thread const World& world,
                 thread uint& randomState, thread float3& specularPart)
{
    specularPart = float3(0.0);
    float3 toSun = TowardSun(frame, randomState);
    float cosine = dot(normal, toSun);
    if (cosine <= 0.0 || !IsUnblocked(origin, toSun, INFINITY, scene))
    {
        return float3(0.0);
    }
    float3 bsdf = isGlass ? GlassReflectionTimesPi(surface, normal, outgoing, toSun)
                          : BsdfTimesPi(surface, normal, outgoing, toSun);
    float3 light = bsdf * (kSunStrength * cosine * frame.sunColorIntensity.w) * frame.sunColorIntensity.xyz;
    specularPart = max(bsdf - DiffuseTimesPi(surface, isGlass), float3(0.0)) *
                   (kSunStrength * cosine * frame.sunColorIntensity.w) * frame.sunColorIntensity.xyz;
    if (frame.hasGlass != 0)
    {
        float3 transmittance = ShadowTransmittance(origin, toSun, INFINITY, frame, scene, world);
        light *= transmittance;
        specularPart *= transmittance;
    }
    return light;
}

// One light sample of the frame's emitters: an emitter by its share of their
// power, a triangle of it by its share of the area, a point on that, weighted
// against the bounce that could have found the same point — or taken whole
// at a path's last point, where no bounce follows to find it.
float3 EmitterOnPath(Surface surface, float3 normal, float3 faceNormal, float3 origin, float3 outgoing,
                     float glossyChance, bool bounceFollows, thread uint& randomState, constant GpuFrame& frame,
                     instance_acceleration_structure scene, thread const World& world, thread float3& specularPart,
                     bool glossyOnly = false)
{
    specularPart = float3(0.0);
    float choice = NextRandom(randomState);
    uint low = 0;
    uint high = frame.emitterCount - 1;
    while (low < high)
    {
        uint middle = (low + high) / 2;
        if (world.emitters[middle].cumulative < choice)
        {
            low = middle + 1;
        }
        else
        {
            high = middle;
        }
    }
    GpuEmitter emitter = world.emitters[low];

    // A lamp: a direction in the cone it fills, and where along it the
    // sphere is. The library's sphere is drawn inside the true one, so a
    // shadow ray stopped at the true surface never meets the lamp itself.
    if (emitter.sphere.w > 0.0)
    {
        float span = SphereConeSpan(emitter.sphere, origin);
        if (span <= 0.0)
        {
            return float3(0.0);
        }
        float3 toCentre = emitter.sphere.xyz - origin;
        float3 axis = normalize(toCentre);
        float3 tangent;
        float3 bitangent;
        Basis(axis, tangent, bitangent);
        float spread = NextRandom(randomState) * span;
        float cosineTheta = 1.0 - spread;
        float sineTheta = sqrt(max(spread * (2.0 - spread), 0.0));
        float angle = 2.0 * M_PI_F * NextRandom(randomState);
        float3 direction = sineTheta * cos(angle) * tangent + sineTheta * sin(angle) * bitangent + cosineTheta * axis;
        float along = dot(toCentre, direction);
        float reach = along - sqrt(max(along * along - (dot(toCentre, toCentre) - emitter.sphere.w * emitter.sphere.w), 0.0));
        float cosine = dot(normal, direction);
        if (cosine <= 0.0 || dot(faceNormal, direction) <= 0.0 || !IsUnblocked(origin, direction, reach * (1.0 - 1e-4), scene))
        {
            return float3(0.0);
        }
        float lightDensity = emitter.probability / (2.0 * M_PI_F * span);
        float weight = bounceFollows
                           ? PowerHeuristic(lightDensity, BounceDensity(surface, normal, outgoing, direction, glossyChance))
                           : 1.0;
        float3 bsdf = BsdfTimesPi(surface, normal, outgoing, direction);
        if (glossyOnly)
        {
            bsdf = max(bsdf - DiffuseTimesPi(surface, false), float3(0.0));
        }
        float3 light = bsdf * emitter.radiance.xyz * (cosine * weight / (M_PI_F * lightDensity));
        specularPart = max(bsdf - DiffuseTimesPi(surface, false), float3(0.0)) * emitter.radiance.xyz *
                       (cosine * weight / (M_PI_F * lightDensity));
        if (frame.hasGlass != 0)
        {
            float3 transmittance = ShadowTransmittance(origin, direction, reach * (1.0 - 1e-4), frame, scene, world);
            light *= transmittance;
            specularPart *= transmittance;
        }
        return light;
    }

    float share = NextRandom(randomState);
    uint firstTriangle = emitter.firstTriangle;
    uint lastTriangle = emitter.firstTriangle + emitter.triangleCount - 1;
    while (firstTriangle < lastTriangle)
    {
        uint middle = (firstTriangle + lastTriangle) / 2;
        if (world.emitterTriangles[middle].cornerCumulative.w < share)
        {
            firstTriangle = middle + 1;
        }
        else
        {
            lastTriangle = middle;
        }
    }
    GpuEmitterTriangle triangle = world.emitterTriangles[firstTriangle];
    float root = sqrt(NextRandom(randomState));
    float along = NextRandom(randomState);
    float3 onLight = triangle.cornerCumulative.xyz + root * (1.0 - along) * triangle.edge1.xyz +
                     root * along * triangle.edge2.xyz;

    float3 toLight = onLight - origin;
    float distanceSquared = dot(toLight, toLight);
    float lightDistance = sqrt(distanceSquared);
    float3 direction = toLight / lightDistance;
    float cosine = dot(normal, direction);
    // Emitters glow from both sides, as raster's glow is drawn on either.
    float cosineAtLight = abs(dot(normalize(cross(triangle.edge1.xyz, triangle.edge2.xyz)), direction));
    if (cosine <= 0.0 || dot(faceNormal, direction) <= 0.0 || cosineAtLight < 1e-4 ||
        !IsUnblocked(origin, direction, lightDistance * (1.0 - 1e-4), scene))
    {
        return float3(0.0);
    }
    float lightDensity = EmitterDensity(emitter, origin, distanceSquared, cosineAtLight);
    float weight = bounceFollows
                       ? PowerHeuristic(lightDensity, BounceDensity(surface, normal, outgoing, direction, glossyChance))
                       : 1.0;
    float3 bsdf = BsdfTimesPi(surface, normal, outgoing, direction);
    if (glossyOnly)
    {
        bsdf = max(bsdf - DiffuseTimesPi(surface, false), float3(0.0));
    }
    float3 light = bsdf * emitter.radiance.xyz * (cosine * weight / (M_PI_F * lightDensity));
    specularPart = max(bsdf - DiffuseTimesPi(surface, false), float3(0.0)) * emitter.radiance.xyz *
                   (cosine * weight / (M_PI_F * lightDensity));
    if (frame.hasGlass != 0)
    {
        float3 transmittance = ShadowTransmittance(origin, direction, lightDistance * (1.0 - 1e-4), frame, scene,
                                                   world);
        light *= transmittance;
        specularPart *= transmittance;
    }
    return light;
}

// --- ReSTIR DI (photoreal.md M5b; Bitterli et al. 2020): the glows' light at
// a real-time frame's first points, from a reservoir a pixel. A pixel draws
// kReservoirCandidates points on the glows, as a light sample draws one, and
// keeps one in proportion to the light it would bring (unshadowed), then
// takes in last frame's reservoirs where its point was and around it, each
// reweighed by what its point would bring here; one shadow ray, for the point
// kept, gives the light. A point is kept as where it is on its glow — a
// triangle and two weights, a lamp's direction from its centre — so a glow
// that moves takes it along.
constant uint kReservoirCandidates = 8;
constant uint kReservoirNeighbours = 4;
constant float kReservoirRadius = 16.0;
// How many candidates' worth a reservoir from last frame may weigh against
// this frame's: more, and a change takes longer to show.
constant float kReservoirHistory = 4.0;

struct Reservoir
{
    uint emitter;
    // The triangle in the emitter table, or 0xffffffff for a lamp.
    uint triangle;
    // The triangle's two weights, or the lamp's direction (octahedral).
    float u;
    float v;
    // The kept point's unbiased contribution weight, and the candidates
    // behind it; 0 for none.
    float weight;
    float count;
    // Where the pixel's point was, to tell a reservoir that is still its own:
    // its distance from the eye, and its normal (octahedral).
    float depth;
    uint normal;
};

float2 OctahedralEncode(float3 direction)
{
    direction /= (abs(direction.x) + abs(direction.y) + abs(direction.z));
    float2 folded = direction.xy;
    if (direction.z < 0.0)
    {
        folded = (1.0 - abs(direction.yx)) * select(float2(-1.0), float2(1.0), direction.xy >= 0.0);
    }
    return folded;
}

float3 OctahedralDecode(float2 folded)
{
    float3 direction = float3(folded, 1.0 - abs(folded.x) - abs(folded.y));
    if (direction.z < 0.0)
    {
        direction.xy = (1.0 - abs(direction.yx)) * select(float2(-1.0), float2(1.0), direction.xy >= 0.0);
    }
    return normalize(direction);
}

// A point on a glow, where it is now.
struct GlowPoint
{
    float3 position;
    float3 normal;
    float3 radiance;
    bool isValid;
    // A lamp's point lights only the side of it facing out.
    bool isLamp;
};

GlowPoint GlowPointOf(uint emitterIndex, uint triangle, float u, float v, constant GpuFrame& frame,
                      thread const World& world)
{
    GlowPoint point;
    point.isValid = false;
    point.isLamp = triangle == 0xffffffffu;
    if (emitterIndex >= frame.emitterCount)
    {
        return point;
    }
    GpuEmitter emitter = world.emitters[emitterIndex];
    point.radiance = emitter.radiance.xyz;
    if (triangle == 0xffffffffu)
    {
        if (emitter.sphere.w <= 0.0)
        {
            return point;
        }
        point.normal = OctahedralDecode(float2(u, v));
        point.position = emitter.sphere.xyz + point.normal * emitter.sphere.w;
        point.isValid = true;
        return point;
    }
    if (emitter.sphere.w > 0.0 || triangle < emitter.firstTriangle ||
        triangle >= emitter.firstTriangle + emitter.triangleCount)
    {
        return point;
    }
    GpuEmitterTriangle shape = world.emitterTriangles[triangle];
    point.position = shape.cornerCumulative.xyz + u * shape.edge1.xyz + v * shape.edge2.xyz;
    point.normal = normalize(cross(shape.edge1.xyz, shape.edge2.xyz));
    point.isValid = true;
    return point;
}

// What a glow's point would bring to a surface's point by its diffuse lobe,
// unshadowed, per unit of its area (the lobe, the cosines and the distance).
// The glossy lobe's share is left to a light sample weighed against the
// bounce (EmitterOnPath's glossyOnly): drawn by a reservoir, a lamp's small
// highlight in a mirror-like ball was as noisy as one sample of it can be.
float3 GlowLight(Surface surface, float3 normal, float3 faceNormal, float3 origin, float3 outgoing, GlowPoint glow,
                 thread float3& specularPart)
{
    specularPart = float3(0.0);
    float3 toGlow = glow.position - origin;
    float distanceSquared = dot(toGlow, toGlow);
    if (!glow.isValid || distanceSquared < 1e-8)
    {
        return float3(0.0);
    }
    float3 direction = toGlow * rsqrt(distanceSquared);
    float cosine = dot(normal, direction);
    // Glows glow from both sides; a lamp's point only from the side it faces.
    float cosineAtGlow = dot(glow.normal, -direction);
    if (cosine <= 0.0 || dot(faceNormal, direction) <= 0.0 || abs(cosineAtGlow) < 1e-4 ||
        (glow.isLamp && cosineAtGlow <= 0.0))
    {
        return float3(0.0);
    }
    float geometry = cosine * abs(cosineAtGlow) / (M_PI_F * distanceSquared);
    return DiffuseTimesPi(surface, false) * glow.radiance * geometry;
}

// A point drawn on the glows as EmitterOnPath draws one, as a reservoir keeps
// it, with the density per unit of area it was drawn with.
Reservoir DrawGlowPoint(float3 origin, thread uint& randomState, constant GpuFrame& frame,
                        thread const World& world, thread float& outDensity)
{
    Reservoir drawn;
    drawn.count = 0.0;
    drawn.weight = 0.0;
    outDensity = 0.0;
    float choice = NextRandom(randomState);
    uint low = 0;
    uint high = frame.emitterCount - 1;
    while (low < high)
    {
        uint middle = (low + high) / 2;
        if (world.emitters[middle].cumulative < choice)
        {
            low = middle + 1;
        }
        else
        {
            high = middle;
        }
    }
    GpuEmitter emitter = world.emitters[low];
    drawn.emitter = low;
    if (emitter.sphere.w > 0.0)
    {
        float span = SphereConeSpan(emitter.sphere, origin);
        if (span <= 0.0)
        {
            return drawn;
        }
        float3 toCentre = emitter.sphere.xyz - origin;
        float3 axis = normalize(toCentre);
        float3 tangent;
        float3 bitangent;
        Basis(axis, tangent, bitangent);
        float spread = NextRandom(randomState) * span;
        float cosineTheta = 1.0 - spread;
        float sineTheta = sqrt(max(spread * (2.0 - spread), 0.0));
        float angle = 2.0 * M_PI_F * NextRandom(randomState);
        float3 direction = sineTheta * cos(angle) * tangent + sineTheta * sin(angle) * bitangent + cosineTheta * axis;
        float along = dot(toCentre, direction);
        float reach = along - sqrt(max(along * along - (dot(toCentre, toCentre) - emitter.sphere.w * emitter.sphere.w),
                                       0.0));
        float3 onLamp = origin + direction * reach;
        float3 lampNormal = normalize(onLamp - emitter.sphere.xyz);
        float2 folded = OctahedralEncode(lampNormal);
        drawn.triangle = 0xffffffffu;
        drawn.u = folded.x;
        drawn.v = folded.y;
        float densityPerSolidAngle = emitter.probability / (2.0 * M_PI_F * span);
        outDensity = densityPerSolidAngle * max(dot(lampNormal, -direction), 1e-4) / max(reach * reach, 1e-8);
        return drawn;
    }
    float share = NextRandom(randomState);
    uint firstTriangle = emitter.firstTriangle;
    uint lastTriangle = emitter.firstTriangle + emitter.triangleCount - 1;
    while (firstTriangle < lastTriangle)
    {
        uint middle = (firstTriangle + lastTriangle) / 2;
        if (world.emitterTriangles[middle].cornerCumulative.w < share)
        {
            firstTriangle = middle + 1;
        }
        else
        {
            lastTriangle = middle;
        }
    }
    float root = sqrt(NextRandom(randomState));
    float along = NextRandom(randomState);
    drawn.triangle = firstTriangle;
    drawn.u = root * (1.0 - along);
    drawn.v = root * along;
    outDensity = emitter.probability / max(emitter.area, 1e-12);
    return drawn;
}

// A real-time frame's first point's glow light from its reservoir, and the
// reservoir it leaves for the next frame (its kept point's weight 0 when the
// point is in shadow, so no neighbour takes up light that is not there).
float3 GlowLightFromReservoirs(Surface surface, float3 normal, float3 faceNormal, float3 origin, float3 outgoing,
                               float depth, uint2 position, float2 previousCoordinate, thread uint& randomState,
                               constant GpuFrame& frame, instance_acceleration_structure scene,
                               thread const World& world, device const Reservoir* previous, thread Reservoir& kept,
                               thread float3& outSpecular)
{
    outSpecular = float3(0.0);
    float weightSum = 0.0;
    float keptTarget = 0.0;
    kept.count = 0.0;
    kept.weight = 0.0;
    kept.emitter = 0;
    kept.triangle = 0;
    kept.u = 0.0;
    kept.v = 0.0;
    float3 unused;
    for (uint candidate = 0; candidate < kReservoirCandidates; ++candidate)
    {
        float density;
        Reservoir drawn = DrawGlowPoint(origin, randomState, frame, world, density);
        kept.count += 1.0;
        if (density <= 0.0)
        {
            continue;
        }
        float target = Luminance(GlowLight(surface, normal, faceNormal, origin, outgoing,
                                           GlowPointOf(drawn.emitter, drawn.triangle, drawn.u, drawn.v, frame, world),
                                           unused));
        float sampleWeight = target / density;
        weightSum += sampleWeight;
        if (sampleWeight > 0.0 && NextRandom(randomState) * weightSum < sampleWeight)
        {
            kept.emitter = drawn.emitter;
            kept.triangle = drawn.triangle;
            kept.u = drawn.u;
            kept.v = drawn.v;
            keptTarget = target;
        }
    }

    // Last frame's, where this point was and around it: each one a point
    // drawn with its weight, reweighed by the light its point would bring
    // here, and only one that was this surface (as far, facing as it does).
    if (previous != nullptr && (frame.debugFlags & 16u) == 0 && all(previousCoordinate >= 0.0) &&
        all(previousCoordinate < 1.0))
    {
        float2 centre = previousCoordinate * float2(frame.width, frame.height);
        for (uint neighbour = 0; neighbour <= kReservoirNeighbours; ++neighbour)
        {
            float2 offset = float2(0.0);
            if (neighbour > 0)
            {
                float angle = 2.0 * M_PI_F * NextRandom(randomState);
                offset = kReservoirRadius * sqrt(NextRandom(randomState)) * float2(cos(angle), sin(angle));
            }
            int2 at = int2(centre + offset);
            if (at.x < 0 || at.y < 0 || at.x >= int(frame.width) || at.y >= int(frame.height))
            {
                continue;
            }
            Reservoir other = previous[uint(at.y) * frame.width + uint(at.x)];
            if (other.count <= 0.0 || abs(other.depth - depth) > 0.1 * depth ||
                dot(OctahedralDecode(unpack_snorm2x16_to_float(other.normal)), normal) < 0.9)
            {
                continue;
            }
            float count = min(other.count, kReservoirHistory * float(kReservoirCandidates));
            float target = Luminance(GlowLight(surface, normal, faceNormal, origin, outgoing,
                                               GlowPointOf(other.emitter, other.triangle, other.u, other.v, frame,
                                                           world),
                                               unused));
            float sampleWeight = target * other.weight * count;
            weightSum += sampleWeight;
            kept.count += count;
            if (sampleWeight > 0.0 && NextRandom(randomState) * weightSum < sampleWeight)
            {
                kept.emitter = other.emitter;
                kept.triangle = other.triangle;
                kept.u = other.u;
                kept.v = other.v;
                keptTarget = target;
            }
        }
    }

    if (keptTarget <= 0.0 || kept.count <= 0.0)
    {
        return float3(0.0);
    }
    kept.weight = weightSum / (kept.count * keptTarget);
    GlowPoint glow = GlowPointOf(kept.emitter, kept.triangle, kept.u, kept.v, frame, world);
    float3 toGlow = glow.position - origin;
    float distanceToGlow = length(toGlow);
    float3 direction = toGlow / max(distanceToGlow, 1e-6);
    if (!IsUnblocked(origin, direction, distanceToGlow * (1.0 - 1e-4), scene))
    {
        kept.weight = 0.0;
        return float3(0.0);
    }
    float3 specularPart;
    float3 light = GlowLight(surface, normal, faceNormal, origin, outgoing, glow, specularPart) * kept.weight;
    if (frame.hasGlass != 0)
    {
        light *= ShadowTransmittance(origin, direction, distanceToGlow * (1.0 - 1e-4), frame, scene, world);
    }
    return light;
}

// Whether a path counts this see-through entity: the first time it meets
// one, so each lets its own light through once, as raster draws one layer of
// it.
bool CountCrossing(thread uint* crossed, thread uint& crossedCount, uint instanceId)
{
    for (uint index = 0; index < crossedCount; ++index)
    {
        if (crossed[index] == instanceId)
        {
            return false;
        }
    }
    if (crossedCount < kRememberedCrossings)
    {
        crossed[crossedCount] = instanceId;
        ++crossedCount;
    }
    return true;
}

// Whether a camera ray sees through or in the surface it met more than the
// surface itself (photoreal.md M4b): smooth glass, a smooth metal. The real-
// time frame then guides its denoiser by what is seen there (WalkMirrorImage).
bool IsMirrorLike(Surface surface)
{
    return surface.roughness < kSharpSpecularRoughness &&
           (surface.transmission >= kMirrorShare || surface.metallic >= kMirrorShare);
}

// The points of a path the radiance cache learns from (M5a), at most this
// many: each one left by a diffuse bounce, with what the path had gathered by
// then and what divides what it gathers after into the light that bounce
// brought back (the throughput there times the point's diffuse albedo).
constant uint kRadianceCacheVertices = 4;
struct CacheVertex
{
    float3 position;
    float3 normal;
    float3 divisor;
    float3 gatheredBefore;
};

// What each such point's bounce brought back, written to its cell.
void FlushRadianceCache(thread const CacheVertex* vertices, uint count, float3 radiance, constant GpuFrame& frame,
                        thread const World& world)
{
    for (uint index = 0; index < count; ++index)
    {
        CacheVertex learned = vertices[index];
        if (any(learned.divisor < 1e-4))
        {
            continue;
        }
        WriteRadianceCache(learned.position, learned.normal, frame.eyeSpread.xyz,
                           max(radiance - learned.gatheredBefore, float3(0.0)) / learned.divisor, world);
    }
}

// The light a camera ray brings back from the opaque surface it met (M3): its
// glow, then at every point the sun and one emitter sample, and a bounce, up
// to the bounce count, with Russian roulette from the third. A bounce that
// meets nothing brings back the sky, `ambient` (D5); one that meets a
// see-through surface takes its light as raster gives it and goes on with
// the rest of its throughput; one that meets a glow takes it, undimmed by
// what it crossed and weighted against the light sample that could have
// found it.
//
// The first point's own glow and its sun come back in `firstDirect`, the rest
// as the answer: the sun's hard shadow there has no noise to take away, so
// the real-time picture keeps it out of the denoiser (D4); a still picture
// adds the two.
//
// Glass (photoreal.md M3c) is a dielectric interface the path reflects off or
// refracts through, by Fresnel's share at a microfacet normal of its
// roughness (Walter et al. 2007, sampled by the visible normals), tinted by
// its colour as light enters it. A crossing is not a bounce (kGlassCrossings);
// it takes the sun's glint off its reflection and no emitter sample, so a
// glow met through it or in it counts whole.
//
// Of all that, what a sharp reflection or a crossing of glass at the first
// point brings (photoreal.md M4b) — its glossy lobe's share of the light
// samples there, and everything a path that left it by that lobe or through
// that glass brings back — is also summed into `firstSpecular` (what of
// `firstDirect` it is) and `specular` (what of the answer), which a real-time
// frame keeps out of the denoiser and the screen's texture. A point rougher
// than kSharpSpecularRoughness has its gloss denoised with the rest.
float3 TracePath(Surface surface, float3 outgoing, float cameraDistance, SamplePoint samplePoint, thread uint& randomState,
                 thread uint* crossed, thread uint& crossedCount, constant GpuFrame& frame,
                 instance_acceleration_structure scene, thread const World& world, thread float3& firstDirect,
                 thread float3& firstSpecular, thread float3& specular, bool hasFirstGlowLight = false,
                 float3 firstGlowLight = float3(0.0), float3 firstGlowSpecular = float3(0.0))
{
    intersector<triangle_data, instancing> closest;
    closest.assume_geometry_type(geometry_type::triangle);
    closest.force_opacity(forced_opacity::opaque);

    firstDirect = surface.emissive;
    firstSpecular = float3(0.0);
    specular = float3(0.0);
    float3 radiance = float3(0.0);
    float3 throughput = float3(1.0);
    float coneWidth = frame.eyeSpread.w * cameraDistance;
    float coneSpread = frame.eyeSpread.w;
    uint glassCrossings = 0;
    // Whether the first point's gloss is kept apart, and whether the path
    // left it by that gloss or through it as glass; each point met, a
    // glass crossing too, counted from 0.
    bool splitsSpecular = surface.roughness < kSharpSpecularRoughness && !IsMirrorLike(surface) &&
                          (frame.debugFlags & 2u) == 0;
    bool isSpecularPath = false;
    uint scatters = 0;
    // The radiance cache (M5a), a real-time frame's only.
    bool usesCache = frame.usesRadianceCache != 0 && (frame.debugFlags & 4u) == 0;
    CacheVertex cacheVertices[kRadianceCacheVertices];
    uint cacheVertexCount = 0;
    // What of the first bounce's light its glossy lobe brought, where the
    // reservoir has the diffuse's (M5b).
    float3 glossyShareOfFirstBounce = float3(0.0);
    for (uint bounce = 0;;)
    {
        // The side the path arrived on: a face seen from behind is lit as the
        // side it shows, and a shading normal turned away from the path gives
        // way to the face's.
        float3 normal = surface.normal;
        float3 faceNormal = surface.faceNormal;
        float3 leaving = surface.smoothPoint;
        if (dot(faceNormal, outgoing) < 0.0)
        {
            normal = -normal;
            faceNormal = -faceNormal;
            leaving = surface.position;
        }
        if (dot(normal, outgoing) <= 0.0)
        {
            normal = faceNormal;
        }
        // Every ray the point sends leaves from one place, so a bounce and the
        // light sample it is weighed against see an emitter from the same.
        float3 origin = leaving + faceNormal * LeavingGap(surface.position, frame);
        float3 incoming;
        float density = 0.0;
        // Whether this point is crossed as glass, by the share its
        // transmission is (a draw only where there is glass, so every other
        // scene's numbers are the ones they were).
        bool isGlass = surface.transmission > 0.0 && glassCrossings < kGlassCrossings &&
                       NextRandom(randomState) < surface.transmission;
        if (isGlass)
        {
            float3 sunSpecular;
            float3 sunLight = throughput * SunOnPath(surface, normal, faceNormal, origin, outgoing, true, frame,
                                                     scene, world, randomState, sunSpecular);
            float3 sunApart = ((scatters == 0 && splitsSpecular) || isSpecularPath) ? sunLight : float3(0.0);
            if (bounce == 0 && !IsSoftSun(frame))
            {
                firstDirect += sunLight;
                firstSpecular += sunApart;
            }
            else
            {
                radiance += sunLight;
                specular += sunApart;
            }

            bool isEntering = dot(surface.faceNormal, outgoing) >= 0.0;
            float eta = isEntering ? 1.0 / surface.ior : surface.ior;
            // Sampled down to all but smooth (kSmoothGlassWidth): LobeWidth's
            // floor of 0.01, refracted twice through a pane, spreads a ground
            // seen at a grazing angle behind it by half a metre ten metres
            // off, and smooth glass is as clear as it is (photoreal.md M4b).
            // The sun's glint off it keeps LobeWidth's, so it stays a glint.
            float width = max(surface.roughness * surface.roughness, kSmoothGlassWidth);
            float3 tangent;
            float3 bitangent;
            Basis(normal, tangent, bitangent);
            float3 outgoingLocal = float3(dot(outgoing, tangent), dot(outgoing, bitangent), dot(outgoing, normal));
            float3 halfwayLocal = SampleVisibleNormal(outgoingLocal, width, NextRandom(randomState),
                                                      NextRandom(randomState));
            float3 halfway = halfwayLocal.x * tangent + halfwayLocal.y * bitangent + halfwayLocal.z * normal;
            float cosineOut = dot(outgoing, halfway);
            if (cosineOut <= 0.0)
            {
                break;
            }
            // Sampled by the visible normals, the lobe's value over the
            // density is the masking of the way the light goes, once Fresnel
            // has chosen the reflection or the refraction.
            if (NextRandom(randomState) < FresnelDielectric(cosineOut, eta))
            {
                incoming = reflect(-outgoing, halfway);
                if (dot(normal, incoming) <= 0.0 || dot(faceNormal, incoming) <= 0.0)
                {
                    break;
                }
                throughput *= SmithMasking(dot(normal, incoming), width);
                // What smooth glass reflects at the first point is no part of
                // what is seen through it, which the real-time frame divides by
                // the albedo of what is behind (WalkMirrorImage): it is kept
                // apart, as a sharp reflection's light is.
                if (scatters == 0 && IsMirrorLike(surface) && (frame.debugFlags & 2u) == 0)
                {
                    isSpecularPath = true;
                }
            }
            else
            {
                incoming = refract(-outgoing, halfway, eta);
                if (dot(normal, incoming) >= 0.0 || dot(faceNormal, incoming) >= 0.0)
                {
                    break;
                }
                throughput *= SmithMasking(-dot(normal, incoming), width);
                if (isEntering)
                {
                    throughput *= surface.albedo;
                }
                origin = surface.position - faceNormal * LeavingGap(surface.position, frame);
            }
            ++glassCrossings;
            // By the lobe's own width, not LobeWidth's floor: smooth glass
            // spreads nothing, and a floor of 0.01 a crossing read the
            // board behind a pane at a mip level as blurred as frosting.
            coneSpread += surface.roughness * surface.roughness;
            if (scatters == 0 && splitsSpecular)
            {
                isSpecularPath = true;
            }
        }
        else
        {
            float glossyChance = GlossyChance(surface, normal, outgoing);
            bool bounceFollows = bounce < frame.bounces;

            float3 sunSpecular;
            float3 sunLight = throughput * SunOnPath(surface, normal, faceNormal, origin, outgoing, false, frame, scene,
                                                     world, randomState, sunSpecular);
            // At the first point its gloss's share is apart, past it all of a
            // path that left by its gloss.
            float3 sunApart = (scatters == 0 && splitsSpecular) ? throughput * sunSpecular
                                                                : (isSpecularPath ? sunLight : float3(0.0));
            // A soft sun's penumbra is a sample's noise, which a real-time frame
            // has the denoiser take out: it goes with the rest of the path then.
            if (bounce == 0 && !IsSoftSun(frame))
            {
                firstDirect += sunLight;
                firstSpecular += sunApart;
            }
            else
            {
                radiance += sunLight;
                specular += sunApart;
            }
            if (scatters == 0 && hasFirstGlowLight)
            {
                // The first point's glow light (M5b): its diffuse share from
                // its reservoir, its glossy share from a light sample.
                radiance += throughput * firstGlowLight;
                if (glossyChance > 0.0)
                {
                    float3 emitterSpecular;
                    float3 glossyLight = throughput * EmitterOnPath(surface, normal, faceNormal, origin, outgoing,
                                                                    glossyChance, bounceFollows, randomState, frame,
                                                                    scene, world, emitterSpecular, true);
                    radiance += glossyLight;
                    specular += splitsSpecular ? glossyLight : float3(0.0);
                }
            }
            else if (frame.emitterCount > 0)
            {
                float3 emitterSpecular;
                float3 emitterLight = throughput * EmitterOnPath(surface, normal, faceNormal, origin, outgoing,
                                                                 glossyChance, bounceFollows, randomState, frame,
                                                                 scene, world, emitterSpecular);
                radiance += emitterLight;
                specular += (scatters == 0 && splitsSpecular) ? throughput * emitterSpecular
                                                              : (isSpecularPath ? emitterLight : float3(0.0));
            }
            if (!bounceFollows)
            {
                // Where the path ends, the light its next bounce would have
                // brought, as the cache has it (M5a).
                float3 cached;
                if (usesCache && ReadRadianceCache(surface.position, normal, frame.eyeSpread.xyz, world, cached))
                {
                    float3 beyond = throughput * DiffuseTimesPi(surface, false) * cached;
                    radiance += beyond;
                    specular += isSpecularPath ? beyond : float3(0.0);
                }
                break;
            }

            // The first two bounces' directions from the sample's point, every
            // later one's at random.
            bool isGlossy = NextRandom(randomState) < glossyChance;
            if (usesCache && !isGlossy && cacheVertexCount < kRadianceCacheVertices)
            {
                CacheVertex learned;
                learned.position = surface.position;
                learned.normal = normal;
                learned.divisor = throughput * DiffuseTimesPi(surface, false);
                learned.gatheredBefore = radiance;
                cacheVertices[cacheVertexCount] = learned;
                ++cacheVertexCount;
            }
            float2 directionPoint = (bounce == 0) ? samplePoint.firstBounce
                                    : (bounce == 1) ? samplePoint.secondBounce
                                                    : float2(NextRandom(randomState), NextRandom(randomState));
            float first = directionPoint.x;
            float second = directionPoint.y;
            float3 tangent;
            float3 bitangent;
            Basis(normal, tangent, bitangent);
            if (isGlossy)
            {
                float3 outgoingLocal = float3(dot(outgoing, tangent), dot(outgoing, bitangent), dot(outgoing, normal));
                float3 halfwayLocal = SampleVisibleNormal(outgoingLocal, LobeWidth(surface.roughness), first, second);
                float3 halfway = halfwayLocal.x * tangent + halfwayLocal.y * bitangent + halfwayLocal.z * normal;
                incoming = reflect(-outgoing, halfway);
            }
            else
            {
                float radius = sqrt(first);
                float angle = 2.0 * M_PI_F * second;
                incoming = normalize(radius * cos(angle) * tangent + radius * sin(angle) * bitangent +
                                     sqrt(max(1.0 - first, 0.0)) * normal);
            }
            density = BounceDensity(surface, normal, outgoing, incoming, glossyChance);
            float cosine = dot(normal, incoming);
            if (density <= 0.0 || cosine <= 0.0 || dot(faceNormal, incoming) <= 0.0)
            {
                break;
            }
            float3 bounceBsdf = BsdfTimesPi(surface, normal, outgoing, incoming);
            if (scatters == 0 && hasFirstGlowLight)
            {
                glossyShareOfFirstBounce = max(bounceBsdf - DiffuseTimesPi(surface, false), float3(0.0)) /
                                           max(bounceBsdf, float3(1e-6));
            }
            throughput *= bounceBsdf * (cosine / (M_PI_F * density));
            // Russian roulette from the third bounce on: earlier, the paths it
            // ends cost more noise than the rays they save.
            if (bounce >= kFirstRouletteBounce)
            {
                float survival = min(max(throughput.x, max(throughput.y, throughput.z)), 0.95);
                if (NextRandom(randomState) >= survival)
                {
                    break;
                }
                throughput /= survival;
            }
            coneSpread += isGlossy ? LobeWidth(surface.roughness) : kDiffuseSpread;
            if (scatters == 0 && splitsSpecular && isGlossy)
            {
                isSpecularPath = true;
            }
        }

        ray next;
        next.origin = origin;
        next.direction = incoming;
        next.min_distance = 0.0;
        next.max_distance = INFINITY;
        // What the bounce carries before any see-through surface on its way
        // dims it: a glow it reaches is not dimmed, as its light sample, which
        // no see-through surface stops, is not.
        float3 beforeCrossing = throughput;
        bool metOpaque = false;
        // A glow the first point's bounce meets is its reservoir's already.
        bool skipsGlows = scatters == 0 && hasFirstGlowLight && !isGlass;
        for (uint passed = 0; passed < kPassableSurfaces; ++passed)
        {
            auto hit = closest.intersect(next, scene, kAnyMask);
            if (hit.type != intersection_type::triangle)
            {
                float3 sky = throughput * SkyLight(next.direction, frame, world);
                radiance += sky;
                specular += isSpecularPath ? sky : float3(0.0);
                if (usesCache)
                {
                    FlushRadianceCache(cacheVertices, cacheVertexCount, radiance, frame, world);
                }
                return radiance;
            }
            float width = coneWidth + coneSpread * hit.distance;
            Surface met = ReadSurface(hit.instance_id, hit.geometry_id, hit.primitive_id,
                                      hit.triangle_barycentric_coord, next, hit.distance, world, frame, false,
                                      uint2(0), float2(0.0), width);
            if (met.opacity < 1.0)
            {
                if (dot(met.normal, -incoming) >= 0.0 && CountCrossing(crossed, crossedCount, hit.instance_id))
                {
                    float alpha = met.opacity * met.coverage;
                    float3 layer = throughput * alpha * ShadeAsRaster(met, -incoming, frame, scene);
                    radiance += layer;
                    specular += isSpecularPath ? layer : float3(0.0);
                    throughput *= 1.0 - alpha;
                }
                next.min_distance = PassingDistance(hit.distance);
                continue;
            }
            if (any(met.emissive > 0.0))
            {
                float weight = 1.0;
                float3 share = float3(1.0);
                if (met.emitterSlot > 0 && !isGlass)
                {
                    GpuEmitter emitter = world.emitters[met.emitterSlot - 1];
                    float lightDensity = EmitterDensity(emitter, origin, hit.distance * hit.distance,
                                                        abs(dot(met.faceNormal, incoming)));
                    weight = PowerHeuristic(density, lightDensity);
                    // The diffuse lobe's share is the reservoir's already.
                    if (skipsGlows)
                    {
                        share = glossyShareOfFirstBounce;
                    }
                }
                float3 glow = beforeCrossing * met.emissive * weight * share;
                radiance += glow;
                specular += isSpecularPath ? glow : float3(0.0);
            }
            surface = met;
            outgoing = -incoming;
            coneWidth = width;
            metOpaque = true;
            break;
        }
        if (!metOpaque)
        {
            break;
        }
        if (!isGlass)
        {
            ++bounce;
        }
        ++scatters;
    }
    if (usesCache)
    {
        FlushRadianceCache(cacheVertices, cacheVertexCount, radiance, frame, world);
    }
    return radiance;
}

// What a camera ray meets, through whatever can be seen through, to the first
// opaque surface. Each see-through entity's camera-facing side on the way
// joins the front layer, lit as raster lights it, which the composite blends
// over the picture as raster blends it, after the tone curve, so glass reads
// as it does in raster (path-tracing.md "See-through").
struct CameraWalk
{
    bool metOpaque;
    uint instanceId;
    Surface surface;
    float distance;
    float3 viewDirection;
    float3 frontLight;
    float frontWeight;
};

CameraWalk WalkCameraRay(ray viewRay, uint2 pixel, float2 jitter, thread uint* crossed, thread uint& crossedCount,
                         constant GpuFrame& frame, instance_acceleration_structure scene, thread const World& world)
{
    intersector<triangle_data, instancing> closest;
    closest.assume_geometry_type(geometry_type::triangle);
    closest.force_opacity(forced_opacity::opaque);

    CameraWalk walk;
    walk.metOpaque = false;
    walk.instanceId = 0;
    walk.distance = 0.0;
    walk.viewDirection = -viewRay.direction;
    walk.frontLight = float3(0.0);
    walk.frontWeight = 0.0;
    float3 eye = frame.eyeSpread.xyz;
    for (uint passed = 0; passed < kPassableSurfaces; ++passed)
    {
        auto hit = closest.intersect(viewRay, scene, kAnyMask);
        if (hit.type != intersection_type::triangle)
        {
            break;
        }
        Surface surface = ReadSurface(hit.instance_id, hit.geometry_id, hit.primitive_id,
                                      hit.triangle_barycentric_coord, viewRay, hit.distance, world, frame, true,
                                      pixel, jitter, 0.0);
        float3 viewDirection = normalize(eye - surface.position);
        if (surface.opacity < 1.0)
        {
            if (dot(surface.normal, viewDirection) >= 0.0 && CountCrossing(crossed, crossedCount, hit.instance_id))
            {
                float alpha = surface.opacity * surface.coverage;
                walk.frontLight += (1.0 - walk.frontWeight) * alpha * ShadeAsRaster(surface, viewDirection, frame, scene);
                walk.frontWeight += (1.0 - walk.frontWeight) * alpha;
            }
            viewRay.min_distance = PassingDistance(hit.distance);
            continue;
        }
        walk.metOpaque = true;
        walk.instanceId = hit.instance_id;
        walk.surface = surface;
        walk.distance = hit.distance;
        walk.viewDirection = viewDirection;
        break;
    }
    return walk;
}

// A world point as a GL window depth, 0 at the near plane and 1 at the far.
float WindowDepth(constant GpuFrame& frame, float3 point)
{
    float4 clip = frame.viewProjection * float4(point, 1.0);
    return clamp(0.5 * clip.z / clip.w + 0.5, 0.0, 1.0);
}

// The front layer at the target's size, for a frame with something
// see-through in it, once a new picture starts: through every pixel's
// centre, as the first of a still picture's samples would find it. (The
// depth everything drawn after the picture is tested against is raster's
// own, drawn by SceneRenderer before the picture.)
kernel void primary(constant GpuFrame& frame [[buffer(1)]],
                    instance_acceleration_structure scene [[buffer(2)]],
                    device const GpuInstance* instances [[buffer(3)]],
                    device const GpuMesh* meshes [[buffer(4)]],
                    device const GpuGeometry* geometries [[buffer(5)]],
                    device const GpuMaterial* materials [[buffer(6)]],
                    device const TextureSlot* textures [[buffer(7)]],
                    device const GpuEmitter* emitters [[buffer(8)]],
                    device const GpuEmitterTriangle* emitterTriangles [[buffer(9)]],
                    device float4* frontAccumulation [[buffer(10)]],
                    texture2d<float> skyView [[texture(6)]],
                    uint2 inBand [[thread_position_in_grid]])
{
    uint2 position = uint2(inBand.x, inBand.y + frame.rowStart);
    if (position.x >= frame.width || position.y >= frame.height)
    {
        return;
    }
    uint pixel = position.y * frame.width + position.x;

    World world;
    world.instances = instances;
    world.meshes = meshes;
    world.geometries = geometries;
    world.materials = materials;
    world.textures = textures;
    world.emitters = emitters;
    world.emitterTriangles = emitterTriangles;
    world.skyView = skyView;
    world.cacheKeys = nullptr;
    world.cacheSums = nullptr;
    world.cacheRadiance = nullptr;

    ray centreRay = CameraRay(frame, position, float2(0.5));
    uint crossed[kRememberedCrossings];
    uint crossedCount = 0;
    CameraWalk walk = WalkCameraRay(centreRay, position, float2(0.5), crossed, crossedCount, frame, scene, world);
    frontAccumulation[pixel] = float4(walk.frontLight, walk.frontWeight);
}

kernel void trace(device float4* accumulation [[buffer(0)]],
                  constant GpuFrame& frame [[buffer(1)]],
                  instance_acceleration_structure scene [[buffer(2)]],
                  device const GpuInstance* instances [[buffer(3)]],
                  device const GpuMesh* meshes [[buffer(4)]],
                  device const GpuGeometry* geometries [[buffer(5)]],
                  device const GpuMaterial* materials [[buffer(6)]],
                  device const TextureSlot* textures [[buffer(7)]],
                  device const GpuEmitter* emitters [[buffer(8)]],
                  device const GpuEmitterTriangle* emitterTriangles [[buffer(9)]],
                  device float4* frontAccumulation [[buffer(10)]],
                  texture2d<float> skyView [[texture(6)]],
                  uint2 inBand [[thread_position_in_grid]])
{
    uint2 position = uint2(inBand.x, inBand.y + frame.rowStart);
    if (position.x >= frame.width || position.y >= frame.height)
    {
        return;
    }
    uint pixel = position.y * frame.width + position.x;

    // A Debug lever's busy work (set_path_tracing_debug), for a dispatch the
    // GPU gives up on.
    float spin = 0.25;
    for (uint step = 0; step < frame.busyIterations; ++step)
    {
        spin = fract(spin * 1.61803 + 0.31);
    }

    // Row 0 is the bottom row, as GL's is. The first sample goes through the
    // pixel's centre, as raster's does; every later one where its point says.
    uint randomState = HashBits(position.x + HashBits(position.y + HashBits(frame.sampleIndex + HashBits(frame.seed))));
    SamplePoint samplePoint = PointOfSample(position, frame.sampleIndex, frame.seed);
    float2 jitter = (frame.sampleIndex > 0) ? samplePoint.jitter : float2(0.5);

    World world;
    world.instances = instances;
    world.meshes = meshes;
    world.geometries = geometries;
    world.materials = materials;
    world.textures = textures;
    world.emitters = emitters;
    world.emitterTriangles = emitterTriangles;
    world.skyView = skyView;
    world.cacheKeys = nullptr;
    world.cacheSums = nullptr;
    world.cacheRadiance = nullptr;

    // The camera ray, to the first opaque surface, with the see-through ones
    // in front of it as the front layer. The depth is the primary pass's.
    uint crossed[kRememberedCrossings];
    uint crossedCount = 0;
    ray cameraRay = CameraRay(frame, position, jitter);
    CameraWalk walk = WalkCameraRay(cameraRay, position, jitter, crossed, crossedCount, frame, scene, world);
    float4 sampleValue = float4(0.0);
    if (walk.metOpaque)
    {
        float3 light;
        if (frame.bounces == 0)
        {
            light = ShadeAsRaster(walk.surface, walk.viewDirection, frame, scene);
        }
        else
        {
            float3 firstDirect;
            float3 firstSpecular;
            float3 specular;
            float3 indirect = TracePath(walk.surface, walk.viewDirection, walk.distance, samplePoint, randomState,
                                        crossed, crossedCount, frame, scene, world, firstDirect, firstSpecular,
                                        specular);
            light = firstDirect + indirect;
        }
        // Weighted by its coverage, so the sum's colour over its coverage is
        // the colour of what was hit.
        sampleValue = float4(light * walk.surface.coverage, walk.surface.coverage);
    }
    // A physical sky in the Game view is the picture's own where the ray
    // meets nothing, the sun's disk in it, so the camera's bloom sees it as
    // it sees everything lit (photoreal.md M2b): every sample then covers its
    // pixel whole, and an edge is the sky and the surface averaged.
    if (frame.sky.z != 0.0)
    {
        float3 sky = SkyLight(cameraRay.direction, frame, world);
        if (dot(cameraRay.direction, frame.sunDirection.xyz) > frame.sky.w)
        {
            sky += frame.sunDisk.xyz;
        }
        sampleValue = float4(sampleValue.rgb + min(sky, float3(65504.0)) * (1.0 - sampleValue.a), 1.0);
    }
    float3 frontLight = walk.frontLight;
    float frontWeight = walk.frontWeight;
    // Never true; there so the compiler keeps the busy loop.
    if (spin == 12345.0)
    {
        sampleValue = float4(0.0);
    }

    accumulation[pixel] = (frame.sampleIndex == 0) ? sampleValue : accumulation[pixel] + sampleValue;
    if (frame.hasSeeThrough != 0)
    {
        float4 frontSample = float4(frontLight, frontWeight);
        frontAccumulation[pixel] = (frame.sampleIndex == 0) ? frontSample : frontAccumulation[pixel] + frontSample;
    }
}

// --- The real-time picture (path-tracing.md M4): a frame's one sample at
// the traced size, its indirect light denoised and the whole scaled to the
// target. ---

// Where a world point was in the picture a frame ago, as a texture
// coordinate; far outside it for a point that was behind the camera.
float2 PreviousCoordinate(constant GpuFrame& frame, float4 previousPoint)
{
    float4 clip = frame.previousViewProjection * previousPoint;
    if (clip.w <= 1e-6)
    {
        return float2(-8.0);
    }
    return clip.xy / clip.w * 0.5 + 0.5;
}

// Motion as the denoiser and the upscaler read it (M4's research): where a
// pixel's point is now minus where it was, as texture coordinates — the
// upscaler's default scale turns it into its own pixels — and never exactly
// nothing, which would make the denoiser skip its test of what was hidden.
float2 MotionOf(float2 now, float2 before)
{
    float2 motion = now - before;
    if (all(abs(motion) < 1e-6))
    {
        motion = float2(1e-6, 0.0);
    }
    return motion;
}

float3 Finite(float3 value, float largest)
{
    return select(clamp(value, 0.0, largest), float3(0.0), isnan(value) || isinf(value));
}

// What a camera ray sees in a mirror-like surface (photoreal.md M4b): the ray
// carried on as the glass bends it or the metal reflects it, the way most of
// its light goes, through as many as kGlassCrossings, to the first surface
// that is not one (or to the sky). Its depth, normal and albedo guide the
// denoiser in place of the mirror's, tinted by what it passed — so what is
// seen through a pane, or in a chrome ball, is denoised as itself and not
// smeared across the glass (primary surface replacement).
struct MirrorImage
{
    Surface surface;
    bool isSky;
    float3 tint;
    float distance;
};

MirrorImage WalkMirrorImage(Surface surface, ray viewRay, float distance, constant GpuFrame& frame,
                            instance_acceleration_structure scene, thread const World& world)
{
    intersector<triangle_data, instancing> closest;
    closest.assume_geometry_type(geometry_type::triangle);
    closest.force_opacity(forced_opacity::opaque);
    MirrorImage image;
    image.surface = surface;
    image.isSky = false;
    image.tint = float3(1.0);
    image.distance = distance;
    float3 direction = normalize(viewRay.direction);
    for (uint step = 0; step < kGlassCrossings && IsMirrorLike(image.surface); ++step)
    {
        Surface mirror = image.surface;
        bool isFront = dot(mirror.faceNormal, -direction) >= 0.0;
        float3 normal = (dot(mirror.normal, -direction) >= 0.0) ? mirror.normal : -mirror.normal;
        float3 faceNormal = isFront ? mirror.faceNormal : -mirror.faceNormal;
        float3 next;
        float3 origin;
        if (mirror.transmission >= kMirrorShare)
        {
            next = refract(direction, normal, isFront ? 1.0 / mirror.ior : mirror.ior);
            if (dot(next, next) < 0.5)
            {
                next = reflect(direction, normal);
                origin = mirror.position + faceNormal * LeavingGap(mirror.position, frame);
            }
            else
            {
                origin = mirror.position - faceNormal * LeavingGap(mirror.position, frame);
                if (isFront)
                {
                    image.tint *= mirror.albedo;
                }
            }
        }
        else
        {
            next = reflect(direction, normal);
            origin = mirror.position + faceNormal * LeavingGap(mirror.position, frame);
            image.tint *= mirror.reflectance;
        }
        direction = normalize(next);
        ray along;
        along.origin = origin;
        along.direction = direction;
        along.min_distance = 0.0;
        along.max_distance = INFINITY;
        bool found = false;
        for (uint passed = 0; passed < kPassableSurfaces; ++passed)
        {
            auto hit = closest.intersect(along, scene, kAnyMask);
            if (hit.type != intersection_type::triangle)
            {
                break;
            }
            Surface met = ReadSurface(hit.instance_id, hit.geometry_id, hit.primitive_id,
                                      hit.triangle_barycentric_coord, along, hit.distance, world, frame, false,
                                      uint2(0), float2(0.0), frame.eyeSpread.w * (image.distance + hit.distance));
            if (met.opacity < 1.0)
            {
                along.min_distance = PassingDistance(hit.distance);
                continue;
            }
            image.surface = met;
            image.distance += hit.distance;
            found = true;
            break;
        }
        if (!found)
        {
            image.isSky = true;
            break;
        }
    }
    return image;
}

// One sample of a pixel of the traced picture, through the frame's jitter:
// its first point's own light apart (its glow and its sun, which the denoiser
// is not given), the rest divided by the point's albedo (what the denoiser
// is given, and the recombine multiplies back), the albedo, the denoiser's
// depth and normal, the motion, and the depth the upscaler reads. A ray that
// meets nothing carries the background. A sharp reflection's light, and
// what is seen through smooth glass, is neither: it is the specular picture
// (photoreal.md M4b), scaled on its own and kept from the denoiser, the
// point's roughness in its alpha.
kernel void traceRealTime(constant GpuFrame& frame [[buffer(1)]],
                          instance_acceleration_structure scene [[buffer(2)]],
                          device const GpuInstance* instances [[buffer(3)]],
                          device const GpuMesh* meshes [[buffer(4)]],
                          device const GpuGeometry* geometries [[buffer(5)]],
                          device const GpuMaterial* materials [[buffer(6)]],
                          device const TextureSlot* textures [[buffer(7)]],
                          device const GpuEmitter* emitters [[buffer(8)]],
                          device const GpuEmitterTriangle* emitterTriangles [[buffer(9)]],
                          texture2d<float, access::write> directOut [[texture(0)]],
                          texture2d<float, access::write> indirectOut [[texture(1)]],
                          texture2d<float, access::write> albedoOut [[texture(2)]],
                          texture2d<float, access::write> depthNormalOut [[texture(3)]],
                          texture2d<float, access::write> motionOut [[texture(4)]],
                          texture2d<float, access::write> scalerDepthOut [[texture(5)]],
                          texture2d<float> skyView [[texture(6)]],
                          texture2d<float, access::write> specularOut [[texture(7)]],
                          device atomic_uint* cacheKeys [[buffer(11)]],
                          device atomic_float* cacheSums [[buffer(12)]],
                          device const float4* cacheRadiance [[buffer(13)]],
                          device Reservoir* reservoirsOut [[buffer(14)]],
                          device const Reservoir* reservoirsIn [[buffer(15)]],
                          uint2 inBand [[thread_position_in_grid]])
{
    uint2 position = uint2(inBand.x, inBand.y + frame.rowStart);
    if (position.x >= frame.width || position.y >= frame.height)
    {
        return;
    }

    uint randomState = HashBits(position.x + HashBits(position.y + HashBits(frame.sampleIndex + HashBits(frame.seed))));
    SamplePoint samplePoint = PointOfSample(position, frame.sampleIndex, frame.seed);
    float2 jitter = frame.jitterFootprint.xy;

    World world;
    world.instances = instances;
    world.meshes = meshes;
    world.geometries = geometries;
    world.materials = materials;
    world.textures = textures;
    world.emitters = emitters;
    world.emitterTriangles = emitterTriangles;
    world.skyView = skyView;
    world.cacheKeys = nullptr;
    world.cacheSums = nullptr;
    world.cacheRadiance = nullptr;
    if (frame.usesRadianceCache != 0)
    {
        world.cacheKeys = cacheKeys;
        world.cacheSums = cacheSums;
        world.cacheRadiance = cacheRadiance;
    }

    ray viewRay = CameraRay(frame, position, jitter);
    float2 now = (float2(position) + jitter) / float2(frame.width, frame.height);
    uint crossed[kRememberedCrossings];
    uint crossedCount = 0;
    CameraWalk walk = WalkCameraRay(viewRay, position, jitter, crossed, crossedCount, frame, scene, world);

    // A physical sky's own, in the Game view, with the sun's disk in it, as
    // raster draws it behind a still picture (photoreal.md M2a).
    float3 background = frame.background.xyz;
    if (frame.sky.z != 0.0)
    {
        background = SkyLight(viewRay.direction, frame, world);
        if (dot(viewRay.direction, frame.sunDirection.xyz) > frame.sky.w)
        {
            background += frame.sunDisk.xyz;
        }
        background = min(background, float3(65504.0));
    }
    bool usesReservoirs = frame.usesReservoirs != 0 && (frame.debugFlags & 8u) == 0 && frame.emitterCount > 0 &&
                          frame.bounces > 0;
    uint pixelIndex = position.y * frame.width + position.x;
    if (!walk.metOpaque)
    {
        if (usesReservoirs)
        {
            Reservoir none;
            none.count = 0.0;
            none.weight = 0.0;
            reservoirsOut[pixelIndex] = none;
        }
        directOut.write(float4(background, 1.0), position);
        indirectOut.write(float4(0.0), position);
        albedoOut.write(float4(1.0), position);
        specularOut.write(float4(0.0, 0.0, 0.0, 1.0), position);
        // A finite far depth and no normal: the denoiser leaves it as it is.
        depthNormalOut.write(float4(65504.0, 0.0, 0.0, 0.0), position);
        motionOut.write(float4(MotionOf(now, PreviousCoordinate(frame, float4(viewRay.direction, 0.0))), 0.0, 0.0),
                        position);
        scalerDepthOut.write(float4(1.0, 0.0, 0.0, 0.0), position);
        return;
    }

    float3 firstDirect;
    float3 indirect = float3(0.0);
    float3 firstSpecular = float3(0.0);
    float3 specular = float3(0.0);
    if (frame.bounces == 0)
    {
        firstDirect = ShadeAsRaster(walk.surface, walk.viewDirection, frame, scene);
    }
    else
    {
        // The first point's glow light from its reservoir (M5b): on the side
        // the camera sees, as TracePath lights it, glass left to its own.
        bool hasGlowLight = false;
        float3 glowLight = float3(0.0);
        float3 glowSpecular = float3(0.0);
        if (usesReservoirs)
        {
            Reservoir kept;
            kept.count = 0.0;
            kept.weight = 0.0;
            if (walk.surface.transmission <= 0.0)
            {
                Surface first = walk.surface;
                float3 outgoing = walk.viewDirection;
                float3 normal = first.normal;
                float3 faceNormal = first.faceNormal;
                float3 leaving = first.smoothPoint;
                if (dot(faceNormal, outgoing) < 0.0)
                {
                    normal = -normal;
                    faceNormal = -faceNormal;
                    leaving = first.position;
                }
                if (dot(normal, outgoing) <= 0.0)
                {
                    normal = faceNormal;
                }
                float3 origin = leaving + faceNormal * LeavingGap(first.position, frame);
                float depth = distance(first.position, frame.eyeSpread.xyz);
                GpuInstance hitInstance = instances[walk.instanceId];
                float2 before = PreviousCoordinate(frame, hitInstance.previousFromCurrent * float4(first.position, 1.0));
                glowLight = GlowLightFromReservoirs(first, normal, faceNormal, origin, outgoing, depth, position, before,
                                                    randomState, frame, scene, world, reservoirsIn, kept, glowSpecular);
                kept.depth = depth;
                kept.normal = pack_float_to_snorm2x16(OctahedralEncode(normal));
                hasGlowLight = true;
            }
            reservoirsOut[pixelIndex] = kept;
        }
        indirect = TracePath(walk.surface, walk.viewDirection, walk.distance, samplePoint, randomState, crossed,
                             crossedCount, frame, scene, world, firstDirect, firstSpecular, specular, hasGlowLight,
                             glowLight, glowSpecular);
    }
    // The specular picture out of the rest, which keeps the diffuse.
    firstDirect = max(firstDirect - firstSpecular, float3(0.0));
    indirect = max(indirect - specular, float3(0.0));
    float3 specularLight = firstSpecular + specular;
    // A texel's alpha is how much of the pixel the hit covers, the rest the
    // background, as a still picture's coverage is.
    float coverage = walk.surface.coverage;
    firstDirect = firstDirect * coverage + background * (1.0 - coverage);
    indirect *= coverage;
    specularLight *= coverage;

    // A mirror-like surface's guides are what is seen in it (M4b).
    Surface guide = walk.surface;
    float3 guideTint = float3(1.0);
    bool isMirrorImage = frame.bounces > 0 && IsMirrorLike(walk.surface) && (frame.debugFlags & 1u) == 0;
    MirrorImage image;
    if (isMirrorImage)
    {
        image = WalkMirrorImage(walk.surface, viewRay, walk.distance, frame, scene, world);
        guide = image.surface;
        guideTint = image.tint;
    }

    // Divided by the albedo, kept off zero, so the denoiser blurs light and
    // not texture; the recombine multiplies by the same. A metal's is its
    // reflection's colour, which is what its light is made of.
    float3 surfaceAlbedo = guide.albedo;
    if (guide.metallic > 0.0)
    {
        surfaceAlbedo = guide.albedo * (1.0 - guide.metallic) + guide.reflectance * guide.metallic;
    }
    if (isMirrorImage && image.isSky)
    {
        surfaceAlbedo = float3(1.0);
    }
    float3 albedo = max(surfaceAlbedo * guideTint, float3(0.03));
    directOut.write(float4(Finite(firstDirect, 65504.0), 1.0), position);
    indirectOut.write(float4(Finite(indirect / albedo, 256.0), 1.0), position);
    specularOut.write(float4(Finite(specularLight, 65504.0), walk.surface.roughness), position);
    albedoOut.write(float4(albedo, 1.0), position);
    if (isMirrorImage && image.isSky)
    {
        // The sky in a mirror: as a miss, far and with no normal.
        depthNormalOut.write(float4(65504.0, 0.0, 0.0, 0.0), position);
        motionOut.write(float4(MotionOf(now, PreviousCoordinate(frame, float4(viewRay.direction, 0.0))), 0.0, 0.0),
                        position);
        scalerDepthOut.write(float4(1.0, 0.0, 0.0, 0.0), position);
        return;
    }
    // The denoiser's guide is the normal the light was shaded with, a normal
    // map's included: a facet's own would keep each facet of a smooth ball
    // apart, and a bump's light would be blurred across the bump. A mirror
    // image's point is where it appears to be, along the camera ray as far
    // as the light went, which moves on screen as the camera moves.
    float3 normal = guide.normal;
    float3 seenFrom = isMirrorImage ? -normalize(viewRay.direction) : walk.viewDirection;
    if (dot(guide.faceNormal, seenFrom) < 0.0 && !isMirrorImage)
    {
        normal = -normal;
    }
    float3 point = walk.surface.position;
    float4 previousPoint;
    if (isMirrorImage)
    {
        point = frame.eyeSpread.xyz + normalize(viewRay.direction) * image.distance;
        previousPoint = float4(point, 1.0);
    }
    else
    {
        GpuInstance instance = instances[walk.instanceId];
        previousPoint = instance.previousFromCurrent * float4(point, 1.0);
    }
    float distanceToEye = max(distance(point, frame.eyeSpread.xyz), 1e-4);
    depthNormalOut.write(float4(log(distanceToEye) * frame.jitterFootprint.w, normal), position);
    motionOut.write(float4(MotionOf(now, PreviousCoordinate(frame, previousPoint)), 0.0, 0.0), position);
    scalerDepthOut.write(float4(WindowDepth(frame, point), 0.0, 0.0, 0.0), position);
}

// The radiance cache's frame (M5a): each entry's samples this frame folded
// into its mean, weighted by their count against the mean's (at most
// kRadianceCacheHistory samples, so a cell follows a light that changes
// within a few frames); an entry no sample has reached for
// kRadianceCacheLifetime frames is freed.
constant float kRadianceCacheHistory = 256.0;
constant uint kRadianceCacheLifetime = 300;

kernel void resolveRadianceCache(device atomic_uint* cacheKeys [[buffer(0)]],
                                 device atomic_float* cacheSums [[buffer(1)]],
                                 device float4* cacheRadiance [[buffer(2)]],
                                 device uint* cacheAges [[buffer(3)]],
                                 uint index [[thread_position_in_grid]])
{
    if (index >= kRadianceCacheEntries || atomic_load_explicit(&cacheKeys[index], memory_order_relaxed) == 0u)
    {
        return;
    }
    float count = atomic_load_explicit(&cacheSums[4 * index + 3], memory_order_relaxed);
    if (count <= 0.0)
    {
        cacheAges[index] += 1u;
        if (cacheAges[index] > kRadianceCacheLifetime)
        {
            atomic_store_explicit(&cacheKeys[index], 0u, memory_order_relaxed);
            cacheRadiance[index] = float4(0.0);
            cacheAges[index] = 0u;
        }
        return;
    }
    float3 sum = float3(atomic_load_explicit(&cacheSums[4 * index], memory_order_relaxed),
                        atomic_load_explicit(&cacheSums[4 * index + 1], memory_order_relaxed),
                        atomic_load_explicit(&cacheSums[4 * index + 2], memory_order_relaxed));
    float4 cached = cacheRadiance[index];
    float weight = min(cached.w, kRadianceCacheHistory - count);
    weight = max(weight, 0.0);
    float3 mean = (cached.rgb * weight + sum) / (weight + count);
    cacheRadiance[index] = float4(mean, min(weight + count, kRadianceCacheHistory));
    cacheAges[index] = 0u;
    for (uint channel = 0; channel < 4; ++channel)
    {
        atomic_store_explicit(&cacheSums[4 * index + channel], 0.0, memory_order_relaxed);
    }
}

// The ray probe (photoreal.md M0): rays of one kind a pixel, from the frame's
// camera into its world, so what each kind costs this GPU can be read off its
// command buffer's time. `mode` 0 is a ray through the pixel's centre to its
// nearest hit; 1 adds one from that hit toward the sun that stops at anything
// (a shadow ray); 2 adds one from it in a random direction to its nearest hit
// (a bounce, as incoherent as a path's). Each thread counts what its last ray
// met, so the work cannot be left out.
kernel void probeRays(constant GpuFrame& frame [[buffer(1)]],
                      instance_acceleration_structure scene [[buffer(2)]],
                      constant uint& mode [[buffer(11)]],
                      device atomic_uint* met [[buffer(12)]],
                      uint2 position [[thread_position_in_grid]])
{
    if (position.x >= frame.width || position.y >= frame.height)
    {
        return;
    }
    intersector<triangle_data, instancing> closest;
    closest.assume_geometry_type(geometry_type::triangle);
    closest.force_opacity(forced_opacity::opaque);
    ray cameraRay = CameraRay(frame, position, float2(0.5));
    auto hit = closest.intersect(cameraRay, scene, kAnyMask);
    bool didMeet = hit.type == intersection_type::triangle;
    if (didMeet && mode != 0u)
    {
        float3 point = cameraRay.origin + cameraRay.direction * hit.distance;
        point -= cameraRay.direction * LeavingGap(point, frame);
        if (mode == 1u)
        {
            didMeet = !IsUnblocked(point, normalize(frame.sunDirection.xyz), INFINITY, scene);
        }
        else
        {
            uint randomState = HashBits(position.x + HashBits(position.y + HashBits(frame.seed)));
            float height = NextRandom(randomState) * 2.0 - 1.0;
            float turn = NextRandom(randomState) * 6.28318530718;
            float across = sqrt(max(1.0 - height * height, 0.0));
            ray bounce;
            bounce.origin = point;
            bounce.direction = float3(across * cos(turn), height, across * sin(turn));
            bounce.min_distance = 0.0;
            bounce.max_distance = INFINITY;
            didMeet = closest.intersect(bounce, scene, kAnyMask).type == intersection_type::triangle;
        }
    }
    if (didMeet)
    {
        atomic_fetch_add_explicit(met, 1u, memory_order_relaxed);
    }
}

// A stage boundary for the GPU's timestamps (M4's research): one thread that
// rewrites one texel of what the next stage reads, so that stage, the
// denoiser's or the upscaler's, which carry no timestamps of their own,
// starts only once this pass has, and this pass's own start is where the
// stage before it ended.
kernel void marker(texture2d<float, access::read_write> touched [[texture(0)]],
                   uint2 position [[thread_position_in_grid]])
{
    touched.write(touched.read(uint2(0, 0)), uint2(0, 0));
}

// The traced picture whole again: its first points' own light, the rest,
// denoised, times the albedo it was divided by, and the specular picture,
// which the denoiser never had (photoreal.md M4b). What the upscaler is given.
kernel void recombine(texture2d<float, access::read> direct [[texture(0)]],
                      texture2d<float, access::read> denoised [[texture(1)]],
                      texture2d<float, access::read> albedo [[texture(2)]],
                      texture2d<float, access::write> color [[texture(3)]],
                      texture2d<float, access::read> specular [[texture(4)]],
                      uint2 position [[thread_position_in_grid]])
{
    if (position.x >= color.get_width() || position.y >= color.get_height())
    {
        return;
    }
    float3 light = direct.read(position).rgb + albedo.read(position).rgb * denoised.read(position).rgb +
                   specular.read(position).rgb;
    color.write(float4(Finite(light, 65504.0), 1.0), position);
}

struct ResolveParameters
{
    uint width;
    uint height;
    // The samples every pixel has, and how many rows from the bottom have one
    // more, while a sample is traced a band at a time.
    uint completedSamples;
    uint extraRows;
    uint hasSeeThrough;
    // Whether this frame's picture is the real-time one (the upscaler's, which
    // `realTime` holds) rather than the still one's sums.
    uint isRealTime;
    // Whether there is a real-time picture to fade a still one in from, and
    // over how many samples it fades.
    uint hasRealTime;
    uint blendSamples;
};

// The picture from the sums, every pixel, every frame that samples; written
// straight, not weighted, since the composite blends the colour over the
// background by the coverage, as raster's samples blend at an edge. Beside it
// the real-time picture, with in its alpha how much of the still picture is
// shown over it (none in a real-time frame; all once the still picture has
// its blend samples, or when there is no real-time picture), so a still view
// settles out of the real-time one rather than replacing it at one noisy
// sample. And the front layer: a still picture's sums, or the primary
// pass's one sample where a row has none yet.
kernel void resolve(device const float4* accumulation [[buffer(0)]],
                    device const float4* frontAccumulation [[buffer(1)]],
                    constant ResolveParameters& parameters [[buffer(3)]],
                    texture2d<float, access::write> color [[texture(0)]],
                    texture2d<float, access::write> front [[texture(2)]],
                    texture2d<float, access::write> realTimeSurface [[texture(3)]],
                    texture2d<float, access::read> realTime [[texture(4)]],
                    uint2 position [[thread_position_in_grid]])
{
    if (position.x >= parameters.width || position.y >= parameters.height)
    {
        return;
    }
    uint pixel = position.y * parameters.width + position.x;

    float samples = 0.0;
    if (parameters.isRealTime == 0)
    {
        samples = float(parameters.completedSamples + ((position.y < parameters.extraRows) ? 1u : 0u));
    }
    float4 sum = accumulation[pixel];
    if (samples > 0.0)
    {
        float3 straight = (sum.a > 0.0) ? sum.rgb / sum.a : float3(0.0);
        color.write(float4(straight, sum.a / samples), position);
    }
    else
    {
        color.write(float4(0.0), position);
    }

    float shown = 1.0;
    float3 realTimeLight = float3(0.0);
    if (parameters.isRealTime != 0)
    {
        shown = 0.0;
        realTimeLight = Finite(realTime.read(position).rgb, 65504.0);
    }
    else if (parameters.hasRealTime != 0)
    {
        shown = min(samples / float(max(parameters.blendSamples, 1u)), 1.0);
        realTimeLight = Finite(realTime.read(position).rgb, 65504.0);
    }
    realTimeSurface.write(float4(realTimeLight, shown), position);

    if (parameters.hasSeeThrough != 0)
    {
        float4 frontSum = frontAccumulation[pixel];
        float frontSamples = max(samples, 1.0);
        float3 frontStraight = (frontSum.a > 0.0) ? frontSum.rgb / frontSum.a : float3(0.0);
        front.write(float4(frontStraight, frontSum.a / frontSamples), position);
    }
}
)MSL";

    // The numbers both renderers light by (LightingConstants.h), written into
    // the source ahead of the kernels that use them.
    std::string KernelSource()
    {
        char prelude[256];
        std::snprintf(prelude, sizeof(prelude),
                      "constant float kSunStrength = %.9g;\nconstant float kSpecularReflectance = %.9g;\n",
                      LightingConstants::SunStrength, LightingConstants::SpecularReflectance);
        std::string source = kKernelSource;
        // After the includes, which open the source.
        size_t afterIncludes = source.find("using namespace metal;");
        afterIncludes = source.find('\n', afterIncludes) + 1;
        source.insert(afterIncludes, std::string(prelude) + SpecularAlbedo::KernelSource());
        return source;
    }

    id<MTLComputePipelineState> MakePipeline(id<MTLDevice> device, id<MTLLibrary> library, NSString* name,
                                             std::string& outError)
    {
        id<MTLFunction> function = [library newFunctionWithName:name];
        if (function == nil)
        {
            outError = std::string("no kernel called ") + [name UTF8String];
            return nil;
        }
        NSError* error = nil;
        id<MTLComputePipelineState> pipeline = [device newComputePipelineStateWithFunction:function error:&error];
        if (pipeline == nil)
        {
            outError = (error != nil) ? std::string([[error localizedDescription] UTF8String]) : "unknown";
        }
        return pipeline;
    }

    // The newest Apple GPU family the device is in, newest first. A family the
    // running macOS does not know is one the device is not in.
    std::string AppleFamilyName(id<MTLDevice> device, bool& outHardwareRayTracing)
    {
        const MTLGPUFamily families[] = {MTLGPUFamilyApple10, MTLGPUFamilyApple9, MTLGPUFamilyApple8,
                                         MTLGPUFamilyApple7, MTLGPUFamilyApple6};
        const char* names[] = {"apple10", "apple9", "apple8", "apple7", "apple6"};
        // M3 and A17 Pro (Apple9) are the first with ray-tracing hardware, and
        // every family after them has it.
        const size_t firstWithoutHardware = 2;

        outHardwareRayTracing = false;
        for (size_t index = 0; index < sizeof(families) / sizeof(families[0]); ++index)
        {
            if ([device supportsFamily:families[index]])
            {
                outHardwareRayTracing = index < firstWithoutHardware;
                return names[index];
            }
        }
        return "";
    }
}

std::unique_ptr<RayTracingService::Device, RayTracingService::DeviceDeleter>
RayTracingService::OpenDevice(Capabilities& capabilities)
{
    @autoreleasepool
    {
        id<MTLDevice> metalDevice = MTLCreateSystemDefaultDevice();
        if (metalDevice == nil)
        {
            capabilities.reason = "there is no Metal device";
            return nullptr;
        }

        capabilities.backend = "metal";
        capabilities.device = [[metalDevice name] UTF8String];
        capabilities.gpuFamily = AppleFamilyName(metalDevice, capabilities.hardwareRayTracing);
        capabilities.supportsRayTracing = [metalDevice supportsRaytracing];
        capabilities.supportsRayTracingFromRender = [metalDevice supportsRaytracingFromRender];
        capabilities.svgf = MPSSupportsMTLDevice(metalDevice);
        capabilities.temporalScaler = [MTLFXTemporalScalerDescriptor supportsDevice:metalDevice];
        capabilities.denoisedScaler = [MTLFXTemporalDenoisedScalerDescriptor supportsDevice:metalDevice];

        bool appleSilicon = !capabilities.gpuFamily.empty() && capabilities.gpuFamily != "apple6";
        capabilities.available = appleSilicon && capabilities.supportsRayTracing;
        if (!appleSilicon)
        {
            capabilities.reason = "the GPU is not Apple silicon";
        }
        else if (!capabilities.supportsRayTracing)
        {
            capabilities.reason = "the device cannot trace rays";
        }

        std::unique_ptr<Device, DeviceDeleter> opened(new Device());
        opened->device = metalDevice;
        opened->queue = [metalDevice newCommandQueue];
        return opened;
    }
}

void RayTracingService::StartCompile(Device& device)
{
    std::shared_ptr<RayTracingKernels> kernels = std::make_shared<RayTracingKernels>();
    device.kernels = kernels;
    device.compileGroup = dispatch_group_create();

    MTLCompileOptions* options = [MTLCompileOptions new];
    options.languageVersion = MTLLanguageVersion3_0;

    // The pipelines are made in the handler too, on the compiler's queue: on the
    // main thread they would be a hitch of their own.
    id<MTLDevice> metalDevice = device.device;
    dispatch_group_t group = device.compileGroup;
    dispatch_group_enter(group);
    [metalDevice newLibraryWithSource:[NSString stringWithUTF8String:KernelSource().c_str()]
                              options:options
                    completionHandler:^(id<MTLLibrary> library, NSError* error)
    {
        std::string failure;
        if (library == nil)
        {
            failure = (error != nil) ? std::string([[error localizedDescription] UTF8String]) : "unknown";
        }
        else
        {
            kernels->testPattern = MakePipeline(metalDevice, library, @"testPattern", failure);
            if (kernels->testPattern != nil)
            {
                kernels->stampFrame = MakePipeline(metalDevice, library, @"stampFrame", failure);
            }
            if (kernels->stampFrame != nil)
            {
                kernels->trace = MakePipeline(metalDevice, library, @"trace", failure);
            }
            if (kernels->trace != nil)
            {
                kernels->resolve = MakePipeline(metalDevice, library, @"resolve", failure);
            }
            if (kernels->resolve != nil)
            {
                kernels->primary = MakePipeline(metalDevice, library, @"primary", failure);
            }
            if (kernels->primary != nil)
            {
                kernels->traceRealTime = MakePipeline(metalDevice, library, @"traceRealTime", failure);
            }
            if (kernels->traceRealTime != nil)
            {
                kernels->recombine = MakePipeline(metalDevice, library, @"recombine", failure);
            }
            if (kernels->recombine != nil)
            {
                kernels->marker = MakePipeline(metalDevice, library, @"marker", failure);
            }
            if (kernels->marker != nil)
            {
                kernels->resolveRadianceCache = MakePipeline(metalDevice, library, @"resolveRadianceCache", failure);
            }
#ifdef GHOST_DEBUG_HOOKS
            // A Debug build's probe: the tracer runs without it, and the
            // probe says it has none.
            if (kernels->marker != nil)
            {
                std::string probeFailure;
                kernels->probeRays = MakePipeline(metalDevice, library, @"probeRays", probeFailure);
            }
#endif
        }

        bool ready = kernels->testPattern != nil && kernels->stampFrame != nil && kernels->trace != nil &&
                     kernels->resolve != nil && kernels->primary != nil && kernels->traceRealTime != nil &&
                     kernels->recombine != nil && kernels->marker != nil && kernels->resolveRadianceCache != nil;
        kernels->error = failure;
        kernels->state.store(static_cast<int>(ready ? KernelState::Ready : KernelState::Failed),
                             std::memory_order_release);
        dispatch_group_leave(group);
    }];
}

RayTracingService::KernelState RayTracingService::ReadKernelState(const Device& device, std::string& outError)
{
    if (device.kernels == nullptr)
    {
        return KernelState::Unavailable;
    }
    KernelState state = static_cast<KernelState>(device.kernels->state.load(std::memory_order_acquire));
    if (state == KernelState::Failed)
    {
        outError = device.kernels->error;
    }
    return state;
}

void RayTracingService::WaitForCompile(Device& device)
{
    if (device.compileGroup != nil)
    {
        dispatch_group_wait(device.compileGroup, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    }
    // A scaler still being made, too, before the device it is made on goes.
    if (device.scalers != nullptr && device.scalers->group != nil)
    {
        dispatch_group_wait(device.scalers->group, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    }
}

id<MTLFXTemporalScaler> RayTracingScalerFor(RayTracingService::Device& device, int inputWidth, int inputHeight,
                                             int outputWidth, int outputHeight, int role)
{
    if (device.scalers == nullptr)
    {
        device.scalers = std::make_shared<RayTracingScalers>();
        device.scalers->queue = dispatch_queue_create("Ghost Engine scalers", DISPATCH_QUEUE_SERIAL);
        device.scalers->group = dispatch_group_create();
    }
    std::shared_ptr<RayTracingScalers> scalers = device.scalers;
    RayTracingScalers::Key key(inputWidth, inputHeight, outputWidth, outputHeight, role);
    {
        std::lock_guard<std::mutex> lock(scalers->mutex);
        // A scaler is fixed to its output's size, and each holds its history
        // at that size, so those made for another target go once this one is
        // asked for (a window resized through many sizes kept every one;
        // 2528x1422 then 2560x1440 took the process from 1.3 GB to 2.5 GB on
        // the device), and one still queued for another is not made: a resize
        // asks for every size it passes through. A backend still holding one,
        // and a command buffer that used one, keep it alive until they are
        // done.
        scalers->wantedOutputWidth = outputWidth;
        scalers->wantedOutputHeight = outputHeight;
        for (std::map<RayTracingScalers::Key, id<MTLFXTemporalScaler>>::iterator entry = scalers->ready.begin();
             entry != scalers->ready.end();)
        {
            bool sameOutput = std::get<2>(entry->first) == outputWidth && std::get<3>(entry->first) == outputHeight;
            entry = sameOutput ? std::next(entry) : scalers->ready.erase(entry);
        }
        std::map<RayTracingScalers::Key, id<MTLFXTemporalScaler>>::iterator found = scalers->ready.find(key);
        if (found != scalers->ready.end())
        {
            return found->second;
        }
        if (scalers->pending.count(key) > 0 || scalers->failed.count(key) > 0)
        {
            return nil;
        }
        scalers->pending.insert(key);
    }

    // Made as M4's research found it works: colour, GL window depth and
    // motion in, a private output the resolve copies into the shared surface;
    // a fixed input size, at this quality step's scale.
    id<MTLDevice> metalDevice = device.device;
    dispatch_group_async(scalers->group, scalers->queue, ^{
        {
            std::lock_guard<std::mutex> lock(scalers->mutex);
            if (scalers->wantedOutputWidth != outputWidth || scalers->wantedOutputHeight != outputHeight)
            {
                scalers->pending.erase(key);
                return;
            }
        }
        MTLFXTemporalScalerDescriptor* descriptor = [MTLFXTemporalScalerDescriptor new];
        descriptor.colorTextureFormat = MTLPixelFormatRGBA16Float;
        descriptor.depthTextureFormat = MTLPixelFormatR32Float;
        descriptor.motionTextureFormat = MTLPixelFormatRG16Float;
        descriptor.outputTextureFormat = MTLPixelFormatRGBA16Float;
        descriptor.inputWidth = static_cast<NSUInteger>(inputWidth);
        descriptor.inputHeight = static_cast<NSUInteger>(inputHeight);
        descriptor.outputWidth = static_cast<NSUInteger>(outputWidth);
        descriptor.outputHeight = static_cast<NSUInteger>(outputHeight);
        descriptor.requiresSynchronousInitialization = YES;
        id<MTLFXTemporalScaler> scaler = [descriptor newTemporalScalerWithDevice:metalDevice];
        std::lock_guard<std::mutex> lock(scalers->mutex);
        scalers->pending.erase(key);
        if (scaler == nil)
        {
            scalers->failed.insert(key);
        }
        else if (scalers->wantedOutputWidth == outputWidth && scalers->wantedOutputHeight == outputHeight)
        {
            scaler.depthReversed = NO;
            scalers->ready[key] = scaler;
        }
        // A scaler for a target no longer asked for goes as it is made.
    });
    return nil;
}
