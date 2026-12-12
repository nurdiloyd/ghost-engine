#include "Contexts/Game/PathTracer.h"
#include "Contexts/Game/Atmosphere.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/RayTracingServiceMetal.h"

// After glad, which is the GL every other file sees: these declare the CGL half
// of an IOSurface binding and none of GL's functions.
#define GL_SILENCE_DEPRECATION 1
#import <IOSurface/IOSurface.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/CGLIOSurface.h>

#include "Infrastructure/GeneratedMesh.h"

#import <MetalFX/MetalFX.h>
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>
#import <simd/simd.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

// The Metal half of a game's path tracer: the two sets of surfaces, the
// frame's command buffers (a large sample cut into several, the last waited on
// until it is scheduled), and what the GPU said about them. Compiled with ARC.

namespace
{
    // Laid out as the kernels' structs are (RayTracingServiceMacOS.mm).
    struct TestPatternParameters
    {
        uint32_t width;
        uint32_t height;
        uint32_t busyIterations;
        float testDepth;
    };

    struct StampParameters
    {
        uint32_t row;
        float stamp;
    };

    // The tracer's tables, laid out as the trace kernel's structs are
    // (RayTracingServiceMacOS.mm), field for field: simd's types have MSL's
    // sizes and alignments, which is the point of using them here.
    struct GpuInstance
    {
        simd_float4x4 model;
        simd_float4 normalColumns[3];
        uint32_t meshIndex;
        uint32_t materialIndex;
        uint32_t emitterSlot;
        uint32_t padding0;
        simd_float4x4 previousFromCurrent;
    };
    static_assert(sizeof(GpuInstance) == 192, "GpuInstance is the kernel's");

    struct GpuMesh
    {
        uint32_t firstGeometry;
        uint32_t geometryCount;
        uint32_t padding0;
        uint32_t padding1;
    };
    static_assert(sizeof(GpuMesh) == 16, "GpuMesh is the kernel's");

    struct GpuGeometry
    {
        simd_float4 sectionColor;
        uint64_t vertices;
        uint64_t indices;
        uint32_t firstIndex;
        uint32_t materialIndex;
        uint32_t padding1;
        uint32_t padding2;
    };
    static_assert(sizeof(GpuGeometry) == 48, "GpuGeometry is the kernel's");

    struct GpuMaterial
    {
        simd_float4 albedoRoughness;
        simd_float4 emissiveOpacity;
        simd_float4 tilingStochasticTexture;
        simd_float4 metallicMaps;
        simd_float4 coverage;
    };
    static_assert(sizeof(GpuMaterial) == 80, "GpuMaterial is the kernel's");

    struct GpuFrame
    {
        simd_float4x4 inverseViewProjection;
        simd_float4x4 viewProjection;
        simd_float4 eyeSpread;
        simd_float4 sunDirection;
        simd_float4 sunColorIntensity;
        simd_float4 ambient;
        uint32_t width;
        uint32_t height;
        uint32_t sampleIndex;
        uint32_t seed;
        uint32_t stampRow;
        uint32_t bounces;
        float stamp;
        uint32_t emitterCount;
        uint32_t busyIterations;
        uint32_t hasSeeThrough;
        uint32_t rowStart;
        uint32_t hasGlass;
        simd_float4x4 previousViewProjection;
        simd_float4 background;
        simd_float4 jitterFootprint;
        simd_float4 sky;
        simd_float4 sunDisk;
        uint32_t debugFlags;
        uint32_t usesRadianceCache;
        uint32_t usesReservoirs;
        uint32_t padding3;
    };
    static_assert(sizeof(GpuFrame) == 384, "GpuFrame is the kernel's");

    struct ResolveParameters
    {
        uint32_t width;
        uint32_t height;
        uint32_t completedSamples;
        uint32_t extraRows;
        uint32_t hasSeeThrough;
        uint32_t isRealTime;
        uint32_t hasRealTime;
        uint32_t blendSamples;
    };
    static_assert(sizeof(ResolveParameters) == 32, "ResolveParameters is the kernel's");

    // The scale of the denoiser's depth, the logarithm of the distance to
    // the eye times this: a jump of a tenth of the distance is one the
    // denoiser does not reach across (it rejects at 4.6, M4's research), and
    // a far floor is filtered as a near one is.
    constexpr float kDenoiserDepthScale = 40.0f;

    // The GPU timestamps a frame takes, in a ring of slots, so a slot is read
    // once its frame is done while later frames go on (M4's research): at the
    // start of the instance structure's build, the primary pass, the trace,
    // the marker before the denoiser, the recombine, the marker before the
    // upscaler and the resolve, and at the resolve's end.
    constexpr int kTimingSlots = 4;
    constexpr int kSamplesPerSlot = 8;
    enum TimingSample
    {
        kStructuresStart = 0,
        kPrimaryStart = 1,
        kTraceStart = 2,
        kDenoiseStart = 3,
        kRecombineStart = 4,
        kScalerStart = 5,
        kResolveStart = 6,
        kResolveEnd = 7
    };

    // The GPU work one command buffer holds at most: past a few seconds macOS
    // stops it (path-tracing.md "Threading and lifetimes"), and long before
    // that the rest of the system's drawing waits behind it. A band larger
    // than this is cut into several, by what a pixel has cost lately (a
    // running average, FinishFrame).
    constexpr double kCommandBufferBudgetMilliseconds = 50.0;
    // The rows a command buffer takes before any has been timed.
    constexpr int kUntimedRowsPerCommandBuffer = 256;

    struct GpuEmitter
    {
        simd_float4 radiance;
        simd_float4 sphere;
        uint32_t firstTriangle;
        uint32_t triangleCount;
        float area;
        float probability;
        float cumulative;
        uint32_t padding0;
        uint32_t padding1;
        uint32_t padding2;
    };
    static_assert(sizeof(GpuEmitter) == 64, "GpuEmitter is the kernel's");

    struct GpuEmitterTriangle
    {
        simd_float4 cornerCumulative;
        simd_float4 edge1;
        simd_float4 edge2;
    };
    static_assert(sizeof(GpuEmitterTriangle) == 48, "GpuEmitterTriangle is the kernel's");

    // The instance masks the kernel's rays carry (RayTracingServiceMacOS.mm):
    // what stops light, and what is seen through.
    constexpr uint32_t kOpaqueMask = 1;
    constexpr uint32_t kSeeThroughMask = 2;
    constexpr uint32_t kGlassMask = 4;

    // The most emitter triangles a frame samples: a glowing instance past them
    // still lights its neighbours, found only by the bounces that meet it.
    constexpr size_t kLargestEmitterTriangleCount = 65536;

    // The name Metal gives a command buffer's error, for the line that says
    // why the tracer turned itself off.
    const char* CommandBufferErrorName(long code)
    {
        switch (code)
        {
            case MTLCommandBufferErrorInternal:
                return "Internal";
            case MTLCommandBufferErrorTimeout:
                return "Timeout";
            case MTLCommandBufferErrorPageFault:
                return "PageFault";
            case MTLCommandBufferErrorAccessRevoked:
                return "AccessRevoked";
            case MTLCommandBufferErrorNotPermitted:
                return "NotPermitted";
            case MTLCommandBufferErrorOutOfMemory:
                return "OutOfMemory";
            case MTLCommandBufferErrorInvalidResource:
                return "InvalidResource";
            case MTLCommandBufferErrorMemoryless:
                return "Memoryless";
            case MTLCommandBufferErrorDeviceRemoved:
                return "DeviceRemoved";
            case MTLCommandBufferErrorStackOverflow:
                return "StackOverflow";
            default:
                return "an unknown error";
        }
    }

    // Every triangle the mesh's structure holds, corner by corner, as the
    // structure is built from it (Trace, below): a game's sections, or all of
    // its indices when it has none, or three vertices a triangle.
    template <typename Visit>
    void ForEachTriangle(const PathTracedMesh& mesh, Visit visit)
    {
        if (mesh.generated != nullptr)
        {
            const std::vector<MeshVertex>& vertices = mesh.generated->vertices;
            const std::vector<unsigned int>& indices = mesh.generated->indices;
            auto visitRange = [&](size_t firstIndex, size_t lastIndex)
            {
                for (size_t index = firstIndex; index + 2 < lastIndex; index += 3)
                {
                    if (indices[index] < vertices.size() && indices[index + 1] < vertices.size() &&
                        indices[index + 2] < vertices.size())
                    {
                        visit(vertices[indices[index]].position, vertices[indices[index + 1]].position,
                              vertices[indices[index + 2]].position);
                    }
                }
            };
            if (mesh.generated->sections.empty())
            {
                visitRange(0, indices.size());
            }
            for (const GeneratedMeshSection& section : mesh.generated->sections)
            {
                size_t lastIndex = std::min<size_t>(static_cast<size_t>(section.firstIndex) + section.indexCount,
                                                    indices.size());
                visitRange(section.firstIndex, lastIndex);
            }
            return;
        }
        if (mesh.vertices != nullptr)
        {
            const std::vector<MeshVertex>& vertices = *mesh.vertices;
            for (size_t index = 0; index + 2 < vertices.size(); index += 3)
            {
                visit(vertices[index].position, vertices[index + 1].position, vertices[index + 2].position);
            }
        }
    }

    // The instance as a light a sample can pick, if it can be one: a lamp
    // (the unit sphere scaled alike on every axis, turned or not) by its
    // centre and radius, anything else by its triangles in the world with
    // their share of its area, while the frame has room for them. Answers its
    // slot in the emitter table plus one, 0 when it is none. Its probability
    // is its power (area times brightness) for now, made a chance once every
    // emitter is in.
    uint32_t AddEmitter(const PathTracedMesh& mesh, const glm::mat4& model, const glm::vec3& emissive, float brightness,
                        std::vector<GpuEmitter>& emitters, std::vector<GpuEmitterTriangle>& emitterTriangles,
                        size_t& emittersLeftOut, double& totalPower)
    {
        GpuEmitter emitter = {};
        emitter.radiance = simd_make_float4(emissive.r, emissive.g, emissive.b, 0.0f);

        float axisX = glm::length(glm::vec3(model[0]));
        float axisY = glm::length(glm::vec3(model[1]));
        float axisZ = glm::length(glm::vec3(model[2]));
        float widest = std::max(axisX, std::max(axisY, axisZ));
        float narrowest = std::min(axisX, std::min(axisY, axisZ));
        if (mesh.isUnitSphere && narrowest > 0.0f && widest - narrowest <= 1e-4f * widest)
        {
            float radius = (axisX + axisY + axisZ) / 3.0f;
            emitter.sphere = simd_make_float4(model[3][0], model[3][1], model[3][2], radius);
            emitter.area = static_cast<float>(4.0 * M_PI * radius * radius);
            emitter.probability = emitter.area * brightness;
            totalPower += emitter.probability;
            emitters.push_back(emitter);
            return static_cast<uint32_t>(emitters.size());
        }

        emitter.firstTriangle = static_cast<uint32_t>(emitterTriangles.size());
        double area = 0.0;
        bool fits = true;
        ForEachTriangle(mesh, [&](const glm::vec3& corner0, const glm::vec3& corner1, const glm::vec3& corner2)
        {
            if (!fits)
            {
                return;
            }
            if (emitterTriangles.size() >= kLargestEmitterTriangleCount)
            {
                fits = false;
                return;
            }
            glm::vec3 world0 = glm::vec3(model * glm::vec4(corner0, 1.0f));
            glm::vec3 world1 = glm::vec3(model * glm::vec4(corner1, 1.0f));
            glm::vec3 world2 = glm::vec3(model * glm::vec4(corner2, 1.0f));
            glm::vec3 edge1 = world1 - world0;
            glm::vec3 edge2 = world2 - world0;
            float triangleArea = 0.5f * glm::length(glm::cross(edge1, edge2));
            if (!(triangleArea > 0.0f) || !std::isfinite(triangleArea))
            {
                return;
            }
            area += triangleArea;
            GpuEmitterTriangle triangle = {};
            // The running area for now; a share once the whole is known.
            triangle.cornerCumulative = simd_make_float4(world0.x, world0.y, world0.z, static_cast<float>(area));
            triangle.edge1 = simd_make_float4(edge1.x, edge1.y, edge1.z, 0.0f);
            triangle.edge2 = simd_make_float4(edge2.x, edge2.y, edge2.z, 0.0f);
            emitterTriangles.push_back(triangle);
        });
        size_t triangleCount = emitterTriangles.size() - emitter.firstTriangle;
        if (!fits || triangleCount == 0 || !(area > 0.0))
        {
            emitterTriangles.resize(emitter.firstTriangle);
            if (!fits)
            {
                ++emittersLeftOut;
            }
            return 0;
        }
        for (size_t index = emitter.firstTriangle; index < emitterTriangles.size(); ++index)
        {
            emitterTriangles[index].cornerCumulative.w = static_cast<float>(emitterTriangles[index].cornerCumulative.w / area);
        }
        emitterTriangles.back().cornerCumulative.w = 1.0f;
        emitter.triangleCount = static_cast<uint32_t>(triangleCount);
        emitter.area = static_cast<float>(area);
        emitter.probability = static_cast<float>(area * brightness);
        totalPower += area * brightness;
        emitters.push_back(emitter);
        return static_cast<uint32_t>(emitters.size());
    }

    simd_float4x4 ToSimd(const glm::mat4& matrix)
    {
        simd_float4x4 converted;
        for (int column = 0; column < 4; ++column)
        {
            converted.columns[column] = simd_make_float4(matrix[column][0], matrix[column][1], matrix[column][2],
                                                         matrix[column][3]);
        }
        return converted;
    }

    // The encoded "#RRGGBB" channels a section's colour is, as linear light:
    // the shader's DecodeSrgb.
    float DecodeSrgbChannel(float encoded)
    {
        return (encoded <= 0.04045f) ? (encoded / 12.92f) : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
    }

    // A mesh's triangle structure and what the kernel reads beside it: its
    // vertices, its indices (none for three vertices a triangle), and one
    // geometry a section, each a run of triangles in a colour of its own.
    struct MeshEntry
    {
        struct Geometry
        {
            unsigned int firstIndex = 0;
            unsigned int triangleCount = 0;
            simd_float4 sectionColor = simd_make_float4(1.0f, 1.0f, 1.0f, 1.0f);
            // A mesh file's part (photoreal.md M3b): its vertices from here
            // on, and which of the mesh's sections it is, for its material;
            // -1 for none. A game-made section in a material of the game's
            // (M6b) names its section too.
            unsigned int firstVertex = 0;
            int section = -1;
        };
        id<MTLBuffer> vertices = nil;
        id<MTLBuffer> indices = nil;
        id<MTLAccelerationStructure> structure = nil;
        std::vector<Geometry> geometries;
        unsigned long long lastUsedFrame = 0;
        // The frame it was made in, whose own command buffer builds it.
        unsigned long long madeFrame = 0;
    };

    struct TextureEntry
    {
        id<MTLTexture> texture = nil;
        unsigned long long lastUsedFrame = 0;
        unsigned long long madeFrame = 0;
    };

    // A cache entry nothing has drawn for this many frames goes; a command
    // buffer still using it holds its own references until it completes.
    constexpr unsigned long long kUnusedFramesBeforeRelease = 3;

    // The mesh structures a frame builds (path-tracing.md M5): as many as an
    // estimate of their GPU time fits in this, and one at least, the rest the
    // frames after — a city's 2,018 at once made one 166 ms frame. The
    // estimate: 0.07 ms a structure, from that frame, and 0.22 us a triangle,
    // from 42 road meshes (269k triangles) in 58 ms (the plan's measure).
    constexpr double kBuildBudgetMilliseconds = 4.0;
    constexpr double kBuildMilliseconds = 0.07;
    constexpr double kBuildMillisecondsPerTriangle = 0.00022;

    // IOSurface's names for the two formats, as CoreVideo spells them: four
    // half floats a texel, and one float.
    constexpr uint32_t kRgbaHalfFormat = 'RGhA';
    constexpr uint32_t kOneFloatFormat = 'L00f';

    // One frame's surfaces, seen from both sides: Metal writes them, GL reads
    // them, and they are the same memory. The front layer is what is seen
    // through, which the composite blends over the rest. (Named for the
    // colour and depth it first held.)
    struct SurfacePair
    {
        IOSurfaceRef colorSurface = nullptr;
        IOSurfaceRef depthSurface = nullptr;
        IOSurfaceRef frontSurface = nullptr;
        // The real-time picture, with in its alpha how much of the still
        // picture is shown over it (the resolve kernel).
        IOSurfaceRef realTimeSurface = nullptr;
        // The real-time picture's albedo at the target's size (M4a).
        IOSurfaceRef albedoSurface = nullptr;
        id<MTLTexture> colorTexture = nil;
        id<MTLTexture> depthTexture = nil;
        id<MTLTexture> frontTexture = nil;
        id<MTLTexture> realTimeTexture = nil;
        id<MTLTexture> albedoTexture = nil;
        GLuint colorName = 0;
        GLuint depthName = 0;
        GLuint frontName = 0;
        GLuint realTimeName = 0;
        GLuint albedoName = 0;
    };

    // What a command buffer's completion handler measures, on Metal's thread:
    // only atomics, in a block the handler holds by shared_ptr, so it outlives
    // the tracer if the GPU is slower than a reload. Whether a buffer failed is
    // not among them: the main thread reads that from the buffer itself
    // (Backend::Retire), so it cannot be read half-written or lost.
    struct FrameReport
    {
        std::atomic<double> lastGpuMilliseconds{0.0};
        // What a traced pixel has cost lately, in GPU milliseconds; 0 before
        // any traced command buffer completed.
        std::atomic<double> millisecondsPerPixel{0.0};
        std::atomic<unsigned long long> completed{0};
    };

    // What a Debug build's probe measured (photoreal.md M0): each probe's GPU
    // milliseconds a run (-1 before it is done, -2 for a run the GPU failed)
    // and what a ray probe's rays met, written by the command buffers'
    // completion handlers; how many probes have finished. What it probed —
    // the sizes, why a probe could not run — is the main thread's, beside it
    // in the backend.
    enum ProbeIndex
    {
        kProbePrimary,
        kProbeShadow,
        kProbeBounce,
        kProbeSvgfHalf,
        kProbeSvgfThird,
        kProbeDenoisedHalf,
        kProbeDenoisedThird,
        kProbeCount
    };
    // Five runs each, the least of them taken: the first pays for warming up,
    // and a run can share the GPU with the frame's own work.
    constexpr int kProbeRuns = 5;
    const char* const kProbeNames[kProbeCount] = {"primaryRays", "shadowRays", "bounceRays", "svgfAndScalerHalf",
                                                  "svgfAndScalerThird", "denoisedScalerHalf", "denoisedScalerThird"};

    struct ProbeReport
    {
        ProbeReport()
        {
            Clear();
        }
        void Clear()
        {
            for (int probe = 0; probe < kProbeCount; ++probe)
            {
                for (int run = 0; run < kProbeRuns; ++run)
                {
                    milliseconds[probe][run].store(-1.0);
                }
                met[probe].store(0);
            }
        }
        std::atomic<double> milliseconds[kProbeCount][kProbeRuns];
        std::atomic<unsigned int> met[kProbeCount];
        std::atomic<int> pending{0};
        std::atomic<int> finished{0};
    };

    IOSurfaceRef MakeSurface(int width, int height, int bytesPerElement, uint32_t pixelFormat)
    {
        NSDictionary* properties = @{(id)kIOSurfaceWidth: @(width),
                                     (id)kIOSurfaceHeight: @(height),
                                     (id)kIOSurfaceBytesPerElement: @(bytesPerElement),
                                     (id)kIOSurfacePixelFormat: @(pixelFormat)};
        return IOSurfaceCreate((__bridge CFDictionaryRef)properties);
    }

    id<MTLTexture> MakeMetalTexture(id<MTLDevice> device, IOSurfaceRef surface, MTLPixelFormat format, int width,
                                    int height)
    {
        MTLTextureDescriptor* descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                              width:width
                                                                                             height:height
                                                                                          mipmapped:NO];
        descriptor.usage = MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead;
        return [device newTextureWithDescriptor:descriptor iosurface:surface plane:0];
    }

    // The surface as a GL rectangle texture of the current context: bound once,
    // here, and only re-bound by name each frame.
    GLuint MakeGlTexture(IOSurfaceRef surface, GLint internalFormat, GLenum format, GLenum type, int width, int height)
    {
        GLuint name = 0;
        glGenTextures(1, &name);
        glBindTexture(GL_TEXTURE_RECTANGLE, name);
        CGLError error = CGLTexImageIOSurface2D(CGLGetCurrentContext(), GL_TEXTURE_RECTANGLE,
                                                static_cast<GLenum>(internalFormat), width, height, format, type,
                                                surface, 0);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_RECTANGLE, 0);
        if (error != kCGLNoError)
        {
            glDeleteTextures(1, &name);
            LogService::Log(std::string("[PathTracer] GL could not bind a shared surface: ") + CGLErrorString(error));
            return 0;
        }
        return name;
    }
}

struct PathTracer::Backend
{
    RayTracingService::Device* device = nullptr;
    int width = 0;
    int height = 0;
    std::array<SurfacePair, 2> pairs;
    std::shared_ptr<FrameReport> report = std::make_shared<FrameReport>();
    // The probe's times, and on the main thread what each probe ran at
    // ([width, height, rays], rays 0 for a denoiser) and why one could not.
    std::shared_ptr<ProbeReport> probe = std::make_shared<ProbeReport>();
    nlohmann::json probeSizes = nlohmann::json::object();
    std::vector<std::string> probeNotes;

    // The command buffers committed and not yet seen done, oldest first, and
    // the counts of them: committed, retired (seen done), and failed, with the
    // first failure's code and the clause no one has taken yet.
    std::deque<id<MTLCommandBuffer>> inFlight;
    unsigned long long committed = 0;
    unsigned long long retired = 0;
    unsigned long long errors = 0;
    long firstErrorCode = 0;
    std::string untakenFailure;
    // A command buffer a Debug lever asked to be taken as stopped (failOnce),
    // when it is retired.
    id<MTLCommandBuffer> failureStandIn = nil;

    // The real-time picture (M4), at the traced size: the first points' own
    // light, the indirect light divided by the albedo, the albedo, the
    // denoiser's depth and normal (this frame's and last frame's), the
    // motion, the depth the upscaler reads, and the picture recombined from
    // them; the denoiser; and the upscaler's output at the target's size,
    // which a still picture fades in from (`realTimeHash` is the picture it
    // shows).
    int tracedWidth = 0;
    int tracedHeight = 0;
    id<MTLTexture> directLight = nil;
    id<MTLTexture> indirectLight = nil;
    id<MTLTexture> albedo = nil;
    std::array<id<MTLTexture>, 2> depthNormal = {nil, nil};
    id<MTLTexture> motion = nil;
    id<MTLTexture> scalerDepth = nil;
    id<MTLTexture> recombined = nil;
    unsigned long long realTimeFrames = 0;
    MPSSVGFDefaultTextureAllocator* denoiserTextures = nil;
    MPSSVGFDenoiser* denoiser = nil;
    id<MTLTexture> scalerOutput = nil;
    int scalerOutputWidth = 0;
    int scalerOutputHeight = 0;
    // The upscaler the last real-time frame used: another one (a quality
    // step) starts its history again.
    id<MTLFXTemporalScaler> lastScaler = nil;
    // Whether scalerOutput holds a real-time picture at its size.
    bool realTimePictureValid = false;
    // The real-time picture's albedo, scaled to the target as the picture is
    // by a scaler of its own (photoreal.md M4a): what the composite divides
    // the screen's albedo by, to put back the texture the traced size could
    // not hold. Whether it holds the last real-time picture's.
    id<MTLTexture> albedoScalerOutput = nil;
    id<MTLFXTemporalScaler> lastAlbedoScaler = nil;
    bool albedoPictureValid = false;
    // The specular picture (photoreal.md M4b): a sharp reflection's light, at
    // the traced size, which the recombine adds after the denoiser has had
    // the rest. (Scaled on its own it was a third MetalFX scaler, and three
    // in a frame once took the process down inside MetalFX.)
    id<MTLTexture> specularLight = nil;
    // The radiance cache (photoreal.md M5a): each entry's key, this frame's
    // sums (red, green, blue, count), its mean (and how many samples it
    // holds) and the frames since a sample reached it. kRadianceCacheEntries
    // is the kernel's too.
    static constexpr NSUInteger kRadianceCacheEntries = 1u << 20;
    id<MTLBuffer> cacheKeys = nil;
    id<MTLBuffer> cacheSums = nil;
    id<MTLBuffer> cacheRadiance = nil;
    id<MTLBuffer> cacheAges = nil;
    // The glows' reservoirs (photoreal.md M5b), a pixel's at the traced size,
    // this frame's and last frame's by turns; the kernel's Reservoir, 32
    // bytes.
    static constexpr NSUInteger kReservoirBytes = 32;
    id<MTLBuffer> reservoirs[2] = {nil, nil};
    // Whether they were made since they were last emptied.
    bool reservoirsStale = true;
    // A stand-in for the real-time picture's slot when there is none.
    id<MTLTexture> placeholder = nil;
    // The physical sky's sky-view table, and the version of it it holds.
    id<MTLTexture> skyTexture = nil;
    unsigned long long skyTextureVersion = 0;

    // The GPU timestamps (kTimingSlots slots of kSamplesPerSlot), whether the
    // device takes them, and for each slot the frame's last command buffer
    // once its samples are in it; the one buffer every pass of a frame reads
    // and writes, so the passes run one after another and their times add up
    // (M4's research); and the stage times read back, until taken.
    id<MTLCounterSampleBuffer> timestamps = nil;
    bool hasTriedTimestamps = false;
    struct TimingSlot
    {
        id<MTLCommandBuffer> lastBuffer = nil;
        bool isRealTime = false;
        unsigned long long frame = 0;
        unsigned int swap = 0;
        int rowStart = 0;
        int rows = 0;
        unsigned long long picture = 0;
        // Which of the slot's samples this frame asked for: the others hold
        // an older frame's.
        unsigned int takenSamples = 0;
    };
    std::array<TimingSlot, kTimingSlots> timingSlots;
    unsigned long long timedFrames = 0;
    // Real-time frames whose denoiser and upscaler started their history
    // again: after a pause, a lens change, or with another upscaler.
    unsigned long long historyResets = 0;
    id<MTLBuffer> chain = nil;
    std::vector<PathTracer::StageTimes> stageTimes;
    PathTracer::StageTimes lastStageTimes;

    // The tracer's world, kept between frames: a structure a mesh, a texture
    // an image, the instance structure rebuilt every frame over them, and the
    // sum of the picture's samples so far.
    std::unordered_map<std::string, MeshEntry> meshes;
    std::unordered_map<std::string, TextureEntry> textures;
    // The mesh each instance's slot (its entity's index) was last traced
    // with, and which entity that was: what a mesh whose new version waits
    // for its structure is traced with meanwhile.
    struct SlotMesh
    {
        unsigned int entity = 0;
        std::string key;
    };
    std::vector<SlotMesh> slotMeshes;
    // The last frame's meshes waiting for a structure, and whether it was
    // left to raster for one no structure could stand in for.
    size_t pendingStructures = 0;
    bool isWaitingForStructures = false;
    // The last traced frame's instances traced with a structure standing in,
    // every one since the backend was made, and the frames that were not
    // the scene's picture for want of a structure — a traced one with a
    // stand-in, or one left to raster (what moves the picture on).
    size_t standIns = 0;
    unsigned long long standInsEver = 0;
    unsigned long long incompleteFrames = 0;
    // When each mesh that waits for its structure first did (the frame
    // counter's), so the oldest is built first and none waits for good.
    std::unordered_map<std::string, unsigned long long> pendingSince;
    id<MTLAccelerationStructure> instanceStructure = nil;
    NSUInteger instanceStructureSize = 0;
    id<MTLBuffer> instanceScratch = nil;
    id<MTLBuffer> accumulation = nil;
    id<MTLBuffer> frontAccumulation = nil;
    size_t accumulationPixels = 0;
    id<MTLBuffer> emptyTable = nil;
    unsigned long long frameCounter = 0;
    unsigned long long structuresBuilt = 0;
    // What the last traced frame held, for Describe.
    size_t lastEmitterCount = 0;
    size_t lastEmitterTriangleCount = 0;
    size_t lastEmittersLeftOut = 0;
    size_t lastSeeThroughCount = 0;

    // Every cached mesh's and image's allocations, resident for every
    // command buffer of the queue (photoreal.md M7a), so a frame need not
    // declare its thousands of them with useResources: a set holds no
    // reference and tracks no hazard, so what a frame makes is declared
    // there still, and what leaves the caches is kept until every command
    // buffer committed before it left is done.
    id<MTLResidencySet> residency = nil;
    id<MTLCommandQueue> residencyQueue = nil;
    bool isResidencyChanged = false;
    struct Leaving
    {
        std::vector<id<MTLAllocation>> allocations;
        unsigned long long committedBefore = 0;
    };
    std::deque<Leaving> leaving;

    void MakeResident(const std::vector<id<MTLAllocation>>& allocations)
    {
        if (residency == nil)
        {
            return;
        }
        for (id<MTLAllocation> allocation : allocations)
        {
            if (allocation != nil)
            {
                [residency addAllocation:allocation];
            }
        }
        isResidencyChanged = true;
    }

    void Unresident(std::vector<id<MTLAllocation>> allocations)
    {
        if (residency != nil)
        {
            for (id<MTLAllocation> allocation : allocations)
            {
                if (allocation != nil)
                {
                    [residency removeAllocation:allocation];
                }
            }
            isResidencyChanged = true;
        }
        leaving.push_back({std::move(allocations), committed});
    }

    // What left the caches, let go once nothing that could read it runs.
    void LetGoOfLeaving()
    {
        while (!leaving.empty() && leaving.front().committedBefore <= retired)
        {
            leaving.pop_front();
        }
    }

    ~Backend()
    {
        WaitForGpu();
        if (residencyQueue != nil && residency != nil)
        {
            [residencyQueue removeResidencySet:residency];
        }
        leaving.clear();
        ReleaseSurfaces();
    }

    // Until every frame is done with the surfaces, nothing may free them; what
    // the waited-on buffers say is kept for TakeFailure.
    void WaitForGpu()
    {
        for (id<MTLCommandBuffer> commandBuffer : inFlight)
        {
            [commandBuffer waitUntilCompleted];
        }
        Retire();
    }

    // The command buffers that are done, out of the list: a failed one is
    // counted, and the first failure kept as a clause until it is taken.
    void Retire()
    {
        while (!inFlight.empty())
        {
            id<MTLCommandBuffer> oldest = inFlight.front();
            MTLCommandBufferStatus status = oldest.status;
            if (status != MTLCommandBufferStatusCompleted && status != MTLCommandBufferStatusError)
            {
                break;
            }
            bool isStandIn = oldest == failureStandIn;
            if (status == MTLCommandBufferStatusError || isStandIn)
            {
                long code = (status == MTLCommandBufferStatusError) ? static_cast<long>(oldest.error.code) : 0;
                if (errors == 0)
                {
                    firstErrorCode = code;
                }
                ++errors;
                if (untakenFailure.empty())
                {
                    untakenFailure = (status == MTLCommandBufferStatusError)
                        ? std::string("the GPU stopped a traced frame (") + CommandBufferErrorName(code) + ", code " +
                              std::to_string(code) + ")"
                        : std::string("the GPU stopped a traced frame (as set_path_tracing_debug's failOnce asked)");
                }
            }
            if (isStandIn)
            {
                failureStandIn = nil;
            }
            for (TimingSlot& slot : timingSlots)
            {
                if (slot.lastBuffer == oldest)
                {
                    if (status == MTLCommandBufferStatusCompleted)
                    {
                        ReadTimes(slot, static_cast<int>(&slot - &timingSlots[0]));
                    }
                    slot.lastBuffer = nil;
                }
            }
            inFlight.pop_front();
            ++retired;
        }
    }

    // The timestamp buffer, the first time it is wanted, where the device
    // samples at stage boundaries (Apple GPUs, M4's research).
    void EnsureTiming()
    {
        if (hasTriedTimestamps)
        {
            return;
        }
        hasTriedTimestamps = true;
        id<MTLDevice> metalDevice = device->device;
        if (![metalDevice supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary])
        {
            return;
        }
        id<MTLCounterSet> timestampSet = nil;
        for (id<MTLCounterSet> set in metalDevice.counterSets)
        {
            if ([set.name isEqualToString:MTLCommonCounterSetTimestamp])
            {
                timestampSet = set;
            }
        }
        if (timestampSet == nil)
        {
            return;
        }
        MTLCounterSampleBufferDescriptor* descriptor = [MTLCounterSampleBufferDescriptor new];
        descriptor.counterSet = timestampSet;
        descriptor.storageMode = MTLStorageModeShared;
        descriptor.sampleCount = kTimingSlots * kSamplesPerSlot;
        NSError* error = nil;
        timestamps = [metalDevice newCounterSampleBufferWithDescriptor:descriptor error:&error];
    }

    // The real-time picture's textures at a traced size, and the upscaler's
    // output at the target's (made again when a size changes, the denoiser's
    // history with them); and the denoiser, the first time.
    bool EnsureRealTime(int wantedTracedWidth, int wantedTracedHeight, int targetWidth, int targetHeight,
                        id<MTLFXTemporalScaler> scaler)
    {
        id<MTLDevice> metalDevice = device->device;
        auto make = [&](MTLPixelFormat format, int width, int height, MTLTextureUsage usage)
        {
            MTLTextureDescriptor* descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                                  width:width
                                                                                                 height:height
                                                                                              mipmapped:NO];
            descriptor.usage = usage;
            descriptor.storageMode = MTLStorageModePrivate;
            return [metalDevice newTextureWithDescriptor:descriptor];
        };
        MTLTextureUsage readWrite = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        if (denoiser == nil)
        {
            MPSSVGF* svgf = [[MPSSVGF alloc] initWithDevice:metalDevice];
            svgf.channelCount = 3;
            // A moving picture's history fades (an exponential average): the
            // plain average never forgets a pixel's past (M4's research).
            svgf.temporalWeighting = MPSTemporalWeightingExponentialMovingAverage;
            svgf.temporalReprojectionBlendFactor = 0.2f;
            svgf.depthWeight = 1.0f;
            denoiserTextures = [[MPSSVGFDefaultTextureAllocator alloc] initWithDevice:metalDevice];
            denoiser = [[MPSSVGFDenoiser alloc] initWithSVGF:svgf textureAllocator:denoiserTextures];
            // Three: one crashes, five costs twice as much for less (M4's
            // research).
            denoiser.bilateralFilterIterations = 3;
        }
        if (wantedTracedWidth != tracedWidth || wantedTracedHeight != tracedHeight || directLight == nil)
        {
            directLight = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight, readWrite);
            indirectLight = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight, readWrite);
            albedo = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight,
                          scaler.colorTextureUsage | readWrite);
            specularLight = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight, readWrite);
            depthNormal[0] = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight, readWrite);
            depthNormal[1] = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight, readWrite);
            motion = make(MTLPixelFormatRG16Float, wantedTracedWidth, wantedTracedHeight,
                          scaler.motionTextureUsage | readWrite);
            scalerDepth = make(MTLPixelFormatR32Float, wantedTracedWidth, wantedTracedHeight,
                               scaler.depthTextureUsage | readWrite);
            recombined = make(MTLPixelFormatRGBA16Float, wantedTracedWidth, wantedTracedHeight,
                              scaler.colorTextureUsage | readWrite);
            reservoirsStale = true;
            for (int index = 0; index < 2; ++index)
            {
                reservoirs[index] = [metalDevice newBufferWithLength:static_cast<NSUInteger>(wantedTracedWidth) *
                                                                     static_cast<NSUInteger>(wantedTracedHeight) *
                                                                     kReservoirBytes
                                                             options:MTLResourceStorageModePrivate];
            }
            tracedWidth = wantedTracedWidth;
            tracedHeight = wantedTracedHeight;
            // The denoiser's own textures were the old size's.
            [denoiser releaseTemporaryTextures];
            [denoiserTextures reset];
            [denoiser clearTemporalHistory];
        }
        if (scalerOutput == nil || scalerOutputWidth != targetWidth || scalerOutputHeight != targetHeight)
        {
            // The resolve reads it, beyond the least the upscaler needs.
            scalerOutput = make(MTLPixelFormatRGBA16Float, targetWidth, targetHeight,
                                scaler.outputTextureUsage | MTLTextureUsageShaderRead);
            albedoScalerOutput = make(MTLPixelFormatRGBA16Float, targetWidth, targetHeight,
                                      scaler.outputTextureUsage | MTLTextureUsageShaderRead);

            scalerOutputWidth = targetWidth;
            scalerOutputHeight = targetHeight;
            realTimePictureValid = false;
            albedoPictureValid = false;
        }
        return directLight != nil && indirectLight != nil && albedo != nil && depthNormal[0] != nil &&
               depthNormal[1] != nil && motion != nil && scalerDepth != nil && recombined != nil &&
               scalerOutput != nil && albedoScalerOutput != nil && specularLight != nil;
    }

    // A slot's samples as stage times: each stage from its start to the
    // start of the next stage the frame ran.
    void ReadTimes(const TimingSlot& slot, int slotIndex)
    {
        NSData* data = [timestamps resolveCounterRange:NSMakeRange(static_cast<NSUInteger>(slotIndex) * kSamplesPerSlot,
                                                                   kSamplesPerSlot)];
        if (data == nil || data.length < sizeof(uint64_t) * kSamplesPerSlot)
        {
            return;
        }
        const uint64_t* nanoseconds = static_cast<const uint64_t*>(data.bytes);
        auto taken = [&](int index)
        {
            return (slot.takenSamples & (1u << index)) != 0 && nanoseconds[index] != 0 && nanoseconds[index] != ~0ull;
        };
        auto stage = [&](int index) -> double
        {
            if (!taken(index))
            {
                return 0.0;
            }
            for (int next = index + 1; next < kSamplesPerSlot; ++next)
            {
                if (taken(next) && nanoseconds[next] >= nanoseconds[index])
                {
                    return static_cast<double>(nanoseconds[next] - nanoseconds[index]) / 1.0e6;
                }
            }
            return 0.0;
        };
        PathTracer::StageTimes times;
        times.frame = slot.frame;
        times.swap = slot.swap;
        times.rowStart = slot.rowStart;
        times.rows = slot.rows;
        times.picture = slot.picture;
        times.isRealTime = slot.isRealTime;
        times.structures = stage(kStructuresStart);
        times.primary = stage(kPrimaryStart);
        times.trace = stage(kTraceStart);
        times.denoise = stage(kDenoiseStart);
        times.recombine = stage(kRecombineStart);
        times.scaler = stage(kScalerStart);
        times.resolve = stage(kResolveStart);
        for (int first = 0; first < kResolveEnd; ++first)
        {
            if (taken(first) && taken(kResolveEnd) && nanoseconds[kResolveEnd] >= nanoseconds[first])
            {
                times.total = static_cast<double>(nanoseconds[kResolveEnd] - nanoseconds[first]) / 1.0e6;
                break;
            }
        }
        if (times.total <= 0.0)
        {
            return;
        }
        lastStageTimes = times;
        stageTimes.push_back(times);
        if (stageTimes.size() > 64)
        {
            stageTimes.erase(stageTimes.begin());
        }
    }

    void ReleaseSurfaces()
    {
        for (SurfacePair& pair : pairs)
        {
            if (pair.colorName != 0)
            {
                glDeleteTextures(1, &pair.colorName);
            }
            if (pair.depthName != 0)
            {
                glDeleteTextures(1, &pair.depthName);
            }
            if (pair.frontName != 0)
            {
                glDeleteTextures(1, &pair.frontName);
            }
            if (pair.realTimeName != 0)
            {
                glDeleteTextures(1, &pair.realTimeName);
            }
            if (pair.albedoName != 0)
            {
                glDeleteTextures(1, &pair.albedoName);
            }
            pair.albedoTexture = nil;
            pair.colorTexture = nil;
            pair.depthTexture = nil;
            pair.frontTexture = nil;
            pair.realTimeTexture = nil;
            if (pair.colorSurface != nullptr)
            {
                CFRelease(pair.colorSurface);
            }
            if (pair.depthSurface != nullptr)
            {
                CFRelease(pair.depthSurface);
            }
            if (pair.frontSurface != nullptr)
            {
                CFRelease(pair.frontSurface);
            }
            if (pair.realTimeSurface != nullptr)
            {
                CFRelease(pair.realTimeSurface);
            }
            if (pair.albedoSurface != nullptr)
            {
                CFRelease(pair.albedoSurface);
            }

            pair = SurfacePair();
        }
        width = 0;
        height = 0;
    }

    // Both pairs at this size: made again when it changes (every frame of a
    // window drag, for now; path-tracing.md M4 has the policy that stops that).
    // The depth surface has a row more than the picture, for the stamp.
    bool EnsureSurfaces(int wantedWidth, int wantedHeight)
    {
        if (wantedWidth == width && wantedHeight == height)
        {
            return true;
        }

        WaitForGpu();
        ReleaseSurfaces();
        for (SurfacePair& pair : pairs)
        {
            pair.colorSurface = MakeSurface(wantedWidth, wantedHeight, 8, kRgbaHalfFormat);
            pair.depthSurface = MakeSurface(wantedWidth, wantedHeight + 1, 4, kOneFloatFormat);
            pair.frontSurface = MakeSurface(wantedWidth, wantedHeight, 8, kRgbaHalfFormat);
            pair.realTimeSurface = MakeSurface(wantedWidth, wantedHeight, 8, kRgbaHalfFormat);
            pair.albedoSurface = MakeSurface(wantedWidth, wantedHeight, 8, kRgbaHalfFormat);
            if (pair.colorSurface == nullptr || pair.depthSurface == nullptr || pair.frontSurface == nullptr ||
                pair.realTimeSurface == nullptr || pair.albedoSurface == nullptr)
            {
                ReleaseSurfaces();
                return false;
            }
            pair.colorTexture = MakeMetalTexture(device->device, pair.colorSurface, MTLPixelFormatRGBA16Float,
                                                 wantedWidth, wantedHeight);
            pair.depthTexture = MakeMetalTexture(device->device, pair.depthSurface, MTLPixelFormatR32Float,
                                                 wantedWidth, wantedHeight + 1);
            pair.frontTexture = MakeMetalTexture(device->device, pair.frontSurface, MTLPixelFormatRGBA16Float,
                                                 wantedWidth, wantedHeight);
            pair.realTimeTexture = MakeMetalTexture(device->device, pair.realTimeSurface, MTLPixelFormatRGBA16Float,
                                                    wantedWidth, wantedHeight);
            pair.colorName = MakeGlTexture(pair.colorSurface, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, wantedWidth,
                                           wantedHeight);
            pair.depthName = MakeGlTexture(pair.depthSurface, GL_R32F, GL_RED, GL_FLOAT, wantedWidth,
                                           wantedHeight + 1);
            pair.frontName = MakeGlTexture(pair.frontSurface, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, wantedWidth,
                                           wantedHeight);
            pair.realTimeName = MakeGlTexture(pair.realTimeSurface, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, wantedWidth,
                                              wantedHeight);
            pair.albedoTexture = MakeMetalTexture(device->device, pair.albedoSurface, MTLPixelFormatRGBA16Float,
                                                  wantedWidth, wantedHeight);
            pair.albedoName = MakeGlTexture(pair.albedoSurface, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, wantedWidth,
                                            wantedHeight);

            if (pair.colorTexture == nil || pair.depthTexture == nil || pair.frontTexture == nil ||
                pair.realTimeTexture == nil || pair.colorName == 0 || pair.depthName == 0 || pair.frontName == 0 ||
                pair.realTimeName == 0 || pair.albedoTexture == nil || pair.albedoName == 0)
            {
                ReleaseSurfaces();
                return false;
            }
        }
        width = wantedWidth;
        height = wantedHeight;
        return true;
    }
};

void PathTracer::BackendDeleter::operator()(Backend* backend) const
{
    delete backend;
}

std::unique_ptr<PathTracer::Backend, PathTracer::BackendDeleter> PathTracer::CreateBackend()
{
    RayTracingService::Device* device = Contexts::Get<RayTracingService>()->GetDevice();
    if (device == nullptr || device->queue == nil)
    {
        return nullptr;
    }
    std::unique_ptr<Backend, BackendDeleter> backend(new Backend());
    backend->device = device;
    return backend;
}

namespace
{
    void FinishFrame(PathTracer::Backend& backend, id<MTLCommandBuffer> commandBuffer, bool waitUntilScheduled,
                     size_t tracedPixels);

    // The stamp, after everything else the frame's encoder runs: the frame's
    // number, in the row above the picture.
    void EncodeStamp(id<MTLComputeCommandEncoder> encoder, const RayTracingKernels& kernels, id<MTLTexture> depth,
                     int row, float stampValue)
    {
        StampParameters stamp = {static_cast<uint32_t>(row), stampValue};
        [encoder setComputePipelineState:kernels.stampFrame];
        [encoder setTexture:depth atIndex:0];
        [encoder setBytes:&stamp length:sizeof(stamp) atIndex:0];
        [encoder dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    }

    MTLSize ThreadgroupFor(id<MTLComputePipelineState> pipeline)
    {
        NSUInteger threadWidth = pipeline.threadExecutionWidth;
        return MTLSizeMake(threadWidth, pipeline.maxTotalThreadsPerThreadgroup / threadWidth, 1);
    }
}

bool PathTracer::Trace(Backend& backend, const TraceRequest& request, GLuint& outColor, GLuint& outDepth,
                       GLuint& outFront, GLuint& outRealTime, GLuint& outAlbedo)
{
    @autoreleasepool
    {
        outFront = 0;
        outRealTime = 0;
        outAlbedo = 0;
        const RayTracingKernels* kernels = backend.device->kernels.get();
        if (kernels == nullptr || kernels->testPattern == nil || kernels->stampFrame == nil || kernels->trace == nil ||
            kernels->resolve == nil || kernels->primary == nil || kernels->traceRealTime == nil ||
            kernels->recombine == nil || kernels->marker == nil || kernels->resolveRadianceCache == nil ||
            !backend.EnsureSurfaces(request.width, request.height))
        {
            return false;
        }
        SurfacePair& pair = backend.pairs[request.pairIndex];
        id<MTLCommandBuffer> commandBuffer = [backend.device->queue commandBuffer];

        if (request.isTestPattern)
        {
            // The picture, a thread a pixel. A serial encoder runs the stamp
            // after it, so the stamp is there only once the picture is.
            id<MTLComputeCommandEncoder> encoder = [commandBuffer computeCommandEncoder];
            TestPatternParameters parameters = {static_cast<uint32_t>(request.width),
                                                static_cast<uint32_t>(request.height),
                                                static_cast<uint32_t>(request.busyIterations), request.testDepth};
            [encoder setComputePipelineState:kernels->testPattern];
            [encoder setTexture:pair.colorTexture atIndex:0];
            [encoder setTexture:pair.depthTexture atIndex:1];
            [encoder setBytes:&parameters length:sizeof(parameters) atIndex:0];
            [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.width),
                                                 static_cast<NSUInteger>(request.height), 1)
                threadsPerThreadgroup:ThreadgroupFor(kernels->testPattern)];
            EncodeStamp(encoder, *kernels, pair.depthTexture, request.height, request.stamp);
            [encoder endEncoding];
            FinishFrame(backend, commandBuffer, !request.skipScheduledWait, 0);
            outColor = pair.colorName;
            outDepth = pair.depthName;
            return true;
        }

        const PathTracedFrame& frame = *request.frame;
        id<MTLDevice> device = backend.device->device;
        ++backend.frameCounter;

        // The residency set (M7a), made with the first frame traced and handed
        // to the queue, so every command buffer of it has what the set holds;
        // and what left the caches let go of once nothing reading it runs.
        if (backend.residency == nil && backend.residencyQueue == nil)
        {
            MTLResidencySetDescriptor* descriptor = [[MTLResidencySetDescriptor alloc] init];
            descriptor.label = @"Path tracer meshes and images";
            descriptor.initialCapacity = 4096;
            NSError* error = nil;
            backend.residency = [device newResidencySetWithDescriptor:descriptor error:&error];
            backend.residencyQueue = backend.device->queue;
            if (backend.residency != nil)
            {
                [backend.residencyQueue addResidencySet:backend.residency];
            }
        }
        backend.Retire();
        backend.LetGoOfLeaving();

        // The meshes this frame draws: built the first time a key is seen,
        // in this frame's command buffer, before the instance structure that
        // stands on them, as many as the build budget holds (M5), the one
        // that has waited longest first and one at least; a mesh past the
        // budget waits for a later frame, and is pending until then.
        std::vector<size_t> newMeshes;
        for (size_t meshIndex = 0; meshIndex < frame.meshes.size(); ++meshIndex)
        {
            if (backend.meshes.find(frame.meshes[meshIndex].key) == backend.meshes.end())
            {
                newMeshes.push_back(meshIndex);
            }
        }
        std::unordered_map<std::string, unsigned long long> pendingSince;
        for (size_t meshIndex : newMeshes)
        {
            const std::string& key = frame.meshes[meshIndex].key;
            std::unordered_map<std::string, unsigned long long>::const_iterator since = backend.pendingSince.find(key);
            pendingSince[key] = (since != backend.pendingSince.end()) ? since->second : backend.frameCounter;
        }
        // First the meshes an instance has nothing to stand in for, which hold
        // the whole frame at raster; then the longest waiting.
        std::vector<bool> isNeededFirst(frame.meshes.size(), false);
        for (const PathTracedInstance& instance : frame.instances)
        {
            if (instance.meshIndex < 0 || instance.meshIndex >= static_cast<int>(frame.meshes.size()) ||
                pendingSince.find(frame.meshes[instance.meshIndex].key) == pendingSince.end())
            {
                continue;
            }
            bool hasStandIn = false;
            if (instance.slot < backend.slotMeshes.size() && backend.slotMeshes[instance.slot].entity == instance.entity)
            {
                std::unordered_map<std::string, MeshEntry>::const_iterator previous =
                    backend.meshes.find(backend.slotMeshes[instance.slot].key);
                hasStandIn = previous != backend.meshes.end() && previous->second.structure != nil;
            }
            if (!hasStandIn)
            {
                isNeededFirst[instance.meshIndex] = true;
            }
        }
        std::stable_sort(newMeshes.begin(), newMeshes.end(), [&](size_t first, size_t second)
        {
            if (isNeededFirst[first] != isNeededFirst[second])
            {
                return static_cast<bool>(isNeededFirst[first]);
            }
            return pendingSince[frame.meshes[first].key] < pendingSince[frame.meshes[second].key];
        });
        std::vector<bool> isPending(frame.meshes.size(), false);
        double budget = (request.buildBudgetMilliseconds > 0.0) ? request.buildBudgetMilliseconds
                                                                 : kBuildBudgetMilliseconds;
        double buildMilliseconds = 0.0;
        size_t builtThisFrame = 0;
        backend.pendingStructures = 0;
        for (size_t meshIndex : newMeshes)
        {
            const PathTracedMesh& mesh = frame.meshes[meshIndex];
            size_t triangles = 0;
            if (mesh.generated != nullptr)
            {
                triangles = mesh.generated->indices.size() / 3;
            }
            else if (mesh.vertices != nullptr)
            {
                triangles = mesh.vertices->size() / 3;
            }
            double cost = kBuildMilliseconds + kBuildMillisecondsPerTriangle * static_cast<double>(triangles);
            if (builtThisFrame > 0 && buildMilliseconds + cost > budget)
            {
                isPending[meshIndex] = true;
                ++backend.pendingStructures;
                continue;
            }
            buildMilliseconds += cost;
            ++builtThisFrame;
            pendingSince.erase(mesh.key);
        }
        backend.pendingSince.swap(pendingSince);

        std::vector<MeshEntry*> frameMeshes(frame.meshes.size(), nullptr);
        id<MTLAccelerationStructureCommandEncoder> meshBuilds = nil;
        for (size_t meshIndex = 0; meshIndex < frame.meshes.size(); ++meshIndex)
        {
            const PathTracedMesh& mesh = frame.meshes[meshIndex];
            if (isPending[meshIndex])
            {
                continue;
            }
            std::unordered_map<std::string, MeshEntry>::iterator found = backend.meshes.find(mesh.key);
            if (found == backend.meshes.end())
            {
                const std::vector<MeshVertex>* vertices = (mesh.generated != nullptr) ? &mesh.generated->vertices
                                                                                      : mesh.vertices;
                MeshEntry entry;
                if (vertices != nullptr && !vertices->empty())
                {
                    entry.vertices = [device newBufferWithBytes:vertices->data()
                                                         length:vertices->size() * sizeof(MeshVertex)
                                                        options:MTLResourceStorageModeShared];
                }
                if (mesh.generated != nullptr && !mesh.generated->indices.empty())
                {
                    const std::vector<unsigned int>& indices = mesh.generated->indices;
                    entry.indices = [device newBufferWithBytes:indices.data()
                                                        length:indices.size() * sizeof(unsigned int)
                                                       options:MTLResourceStorageModeShared];
                    if (mesh.generated->sections.empty())
                    {
                        entry.geometries.push_back({0, static_cast<unsigned int>(indices.size() / 3),
                                                    simd_make_float4(1.0f, 1.0f, 1.0f, 1.0f)});
                    }
                    const std::vector<GeneratedMeshSection>& sections = mesh.generated->sections;
                    for (size_t sectionIndex = 0; sectionIndex < sections.size(); ++sectionIndex)
                    {
                        const GeneratedMeshSection& section = sections[sectionIndex];
                        unsigned int last = std::min<unsigned int>(section.firstIndex + section.indexCount,
                                                                   static_cast<unsigned int>(indices.size()));
                        unsigned int count = (last > section.firstIndex) ? (last - section.firstIndex) / 3 : 0;
                        if (count == 0)
                        {
                            continue;
                        }
                        MeshEntry::Geometry geometry;
                        geometry.firstIndex = section.firstIndex;
                        geometry.triangleCount = count;
                        // A section in a material of the game's (M6b) is
                        // that material's colour, not its own.
                        bool hasMaterial = section.materialIndex >= 0 &&
                                           section.materialIndex < static_cast<int>(mesh.generated->materials.size());
                        geometry.sectionColor = hasMaterial ? simd_make_float4(1.0f, 1.0f, 1.0f, 1.0f)
                                                            : simd_make_float4(DecodeSrgbChannel(section.color.r),
                                                                               DecodeSrgbChannel(section.color.g),
                                                                               DecodeSrgbChannel(section.color.b), 1.0f);
                        geometry.section = hasMaterial ? static_cast<int>(sectionIndex) : -1;
                        entry.geometries.push_back(geometry);
                    }
                }
                else if (entry.vertices != nil && mesh.generated == nullptr && mesh.sections.empty())
                {
                    entry.geometries.push_back({0, static_cast<unsigned int>(vertices->size() / 3),
                                                simd_make_float4(1.0f, 1.0f, 1.0f, 1.0f)});
                }
                else if (entry.vertices != nil && mesh.generated == nullptr)
                {
                    // A mesh file's parts, each a geometry of its own, so a
                    // hit says which part (and so which material) it met.
                    for (size_t section = 0; section < mesh.sections.size(); ++section)
                    {
                        const PathTracedSection& part = mesh.sections[section];
                        if (static_cast<size_t>(part.firstVertex) + part.vertexCount > vertices->size() ||
                            part.vertexCount < 3)
                        {
                            continue;
                        }
                        MeshEntry::Geometry geometry;
                        geometry.triangleCount = part.vertexCount / 3;
                        geometry.firstVertex = part.firstVertex;
                        geometry.section = static_cast<int>(section);
                        entry.geometries.push_back(geometry);
                    }
                }

                if (entry.vertices != nil && !entry.geometries.empty())
                {
                    NSMutableArray<MTLAccelerationStructureTriangleGeometryDescriptor*>* geometries =
                        [NSMutableArray array];
                    for (const MeshEntry::Geometry& geometry : entry.geometries)
                    {
                        MTLAccelerationStructureTriangleGeometryDescriptor* triangles =
                            [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
                        triangles.vertexBuffer = entry.vertices;
                        triangles.vertexBufferOffset = geometry.firstVertex * sizeof(MeshVertex);
                        triangles.vertexStride = sizeof(MeshVertex);
                        if (entry.indices != nil)
                        {
                            triangles.indexBuffer = entry.indices;
                            triangles.indexType = MTLIndexTypeUInt32;
                            triangles.indexBufferOffset = geometry.firstIndex * sizeof(unsigned int);
                        }
                        triangles.triangleCount = geometry.triangleCount;
                        triangles.opaque = YES;
                        [geometries addObject:triangles];
                    }
                    MTLPrimitiveAccelerationStructureDescriptor* descriptor =
                        [MTLPrimitiveAccelerationStructureDescriptor descriptor];
                    descriptor.geometryDescriptors = geometries;
                    MTLAccelerationStructureSizes sizes = [device accelerationStructureSizesWithDescriptor:descriptor];
                    entry.structure = [device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
                    id<MTLBuffer> scratch = [device newBufferWithLength:std::max<NSUInteger>(sizes.buildScratchBufferSize, 16)
                                                                options:MTLResourceStorageModePrivate];
                    if (meshBuilds == nil)
                    {
                        meshBuilds = [commandBuffer accelerationStructureCommandEncoder];
                    }
                    [meshBuilds buildAccelerationStructure:entry.structure
                                                descriptor:descriptor
                                             scratchBuffer:scratch
                                       scratchBufferOffset:0];
                    ++backend.structuresBuilt;
                }
                entry.madeFrame = backend.frameCounter;
                backend.MakeResident({entry.structure, entry.vertices, entry.indices});
                found = backend.meshes.emplace(mesh.key, entry).first;
            }
            found->second.lastUsedFrame = backend.frameCounter;
            if (found->second.structure != nil)
            {
                frameMeshes[meshIndex] = &found->second;
            }
        }
        if (meshBuilds != nil)
        {
            [meshBuilds endEncoding];
        }

        // Each instance's structure: its mesh's, or while that waits, the one
        // its slot was last traced with (its entity's previous version), whose
        // own triangles and sections are its rows meanwhile. An instance with
        // neither leaves the frame to raster while the builds go on (the
        // plan's Readiness): a city loading is raster for a few frames, a road
        // edited is traced as it was until its new structure is in.
        std::vector<MeshEntry*> tableEntries = frameMeshes;
        std::vector<int> tableOfInstance(frame.instances.size(), -1);
        std::unordered_map<MeshEntry*, int> tableOfStandIn;
        bool isMissingStructure = false;
        for (size_t instanceIndex = 0; instanceIndex < frame.instances.size(); ++instanceIndex)
        {
            const PathTracedInstance& instance = frame.instances[instanceIndex];
            if (instance.meshIndex < 0 || instance.meshIndex >= static_cast<int>(frame.meshes.size()))
            {
                continue;
            }
            if (instance.slot >= backend.slotMeshes.size())
            {
                backend.slotMeshes.resize(instance.slot + 1);
            }
            Backend::SlotMesh& slotMesh = backend.slotMeshes[instance.slot];
            if (frameMeshes[instance.meshIndex] != nullptr)
            {
                tableOfInstance[instanceIndex] = instance.meshIndex;
                const std::string& key = frame.meshes[instance.meshIndex].key;
                if (slotMesh.entity != instance.entity || slotMesh.key != key)
                {
                    slotMesh.entity = instance.entity;
                    slotMesh.key = key;
                }
                continue;
            }
            if (!isPending[instance.meshIndex])
            {
                // A mesh with nothing in it: nothing to trace.
                continue;
            }
            MeshEntry* standIn = nullptr;
            if (slotMesh.entity == instance.entity && !slotMesh.key.empty())
            {
                std::unordered_map<std::string, MeshEntry>::iterator previous = backend.meshes.find(slotMesh.key);
                if (previous != backend.meshes.end() && previous->second.structure != nil)
                {
                    standIn = &previous->second;
                    previous->second.lastUsedFrame = backend.frameCounter;
                }
            }
            if (standIn == nullptr)
            {
                isMissingStructure = true;
                continue;
            }
            std::pair<std::unordered_map<MeshEntry*, int>::iterator, bool> table =
                tableOfStandIn.emplace(standIn, static_cast<int>(tableEntries.size()));
            if (table.second)
            {
                tableEntries.push_back(standIn);
            }
            tableOfInstance[instanceIndex] = table.first->second;
        }
        backend.isWaitingForStructures = isMissingStructure;
        if (isMissingStructure)
        {
            // The builds go to the GPU; the frame is raster's.
            ++backend.incompleteFrames;
            FinishFrame(backend, commandBuffer, false, 0);
            return false;
        }
        size_t standIns = 0;
        for (size_t instanceIndex = 0; instanceIndex < frame.instances.size(); ++instanceIndex)
        {
            if (tableOfInstance[instanceIndex] >= static_cast<int>(frame.meshes.size()))
            {
                ++standIns;
            }
        }
        backend.standIns = standIns;
        backend.standInsEver += standIns;
        if (standIns > 0)
        {
            ++backend.incompleteFrames;
        }

        // The images, uploaded the first time a key is seen, their mips made by
        // the GPU from the decoded pixels, as GL makes them from the same.
        std::vector<id<MTLTexture>> frameTextures(frame.textures.size(), nil);
        std::vector<bool> frameTextureIsNew(frame.textures.size(), false);
        id<MTLBlitCommandEncoder> mipmaps = nil;
        for (size_t textureIndex = 0; textureIndex < frame.textures.size(); ++textureIndex)
        {
            const PathTracedTexture& image = frame.textures[textureIndex];
            std::unordered_map<std::string, TextureEntry>::iterator found = backend.textures.find(image.key);
            if (found == backend.textures.end())
            {
                TextureEntry entry;
                // Larger than any Apple GPU's 2D texture is drawn without it, as a
                // flat colour, rather than refused by Metal.
                constexpr int kLargestSide = 16384;
                bool fits = image.pixels != nullptr && image.pixels->width > 0 && image.pixels->height > 0 &&
                            image.pixels->width <= kLargestSide && image.pixels->height <= kLargestSide;
                if (image.pixels != nullptr && !fits)
                {
                    LogService::Log("[PathTracer] " + image.key + " is larger than 16384 texels; traced without it.");
                }
                if (fits)
                {
                    MTLTextureDescriptor* descriptor =
                        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                           width:image.pixels->width
                                                                          height:image.pixels->height
                                                                       mipmapped:YES];
                    descriptor.usage = MTLTextureUsageShaderRead;
                    entry.texture = [device newTextureWithDescriptor:descriptor];
                }
                if (entry.texture != nil)
                {
                    [entry.texture replaceRegion:MTLRegionMake2D(0, 0, image.pixels->width, image.pixels->height)
                                     mipmapLevel:0
                                       withBytes:image.pixels->rgba.data()
                                     bytesPerRow:static_cast<NSUInteger>(image.pixels->width) * 4];
                    // A one-texel image has no level to make.
                    if (entry.texture.mipmapLevelCount > 1)
                    {
                        if (mipmaps == nil)
                        {
                            mipmaps = [commandBuffer blitCommandEncoder];
                        }
                        [mipmaps generateMipmapsForTexture:entry.texture];
                    }
                }
                entry.madeFrame = backend.frameCounter;
                backend.MakeResident({entry.texture});
                found = backend.textures.emplace(image.key, entry).first;
            }
            found->second.lastUsedFrame = backend.frameCounter;
            frameTextures[textureIndex] = found->second.texture;
            frameTextureIsNew[textureIndex] = found->second.madeFrame == backend.frameCounter;
        }
        if (mipmaps != nil)
        {
            [mipmaps endEncoding];
        }

        // The tables the kernel reads, made afresh each frame: the command
        // buffer keeps them for as long as it runs.
        std::vector<GpuGeometry> geometries;
        std::vector<GpuMesh> meshTable(tableEntries.size(), GpuMesh{0, 0, 0, 0});
        NSMutableArray<id<MTLAccelerationStructure>>* structures = [NSMutableArray array];
        std::vector<int> structureIndexOfMesh(tableEntries.size(), -1);
        std::vector<id<MTLResource>> resident;
        for (size_t meshIndex = 0; meshIndex < tableEntries.size(); ++meshIndex)
        {
            MeshEntry* entry = tableEntries[meshIndex];
            if (entry == nullptr)
            {
                continue;
            }
            meshTable[meshIndex].firstGeometry = static_cast<uint32_t>(geometries.size());
            meshTable[meshIndex].geometryCount = static_cast<uint32_t>(entry->geometries.size());
            // A part's material is this frame's, which only the mesh this
            // frame names has: a stand-in's parts are traced in their
            // entity's material until their own structure is in.
            const PathTracedMesh* named = (meshIndex < frame.meshes.size() && entry == frameMeshes[meshIndex])
                                              ? &frame.meshes[meshIndex]
                                              : nullptr;
            for (const MeshEntry::Geometry& geometry : entry->geometries)
            {
                GpuGeometry row = {};
                row.sectionColor = geometry.sectionColor;
                row.vertices = entry->vertices.gpuAddress + geometry.firstVertex * sizeof(MeshVertex);
                row.indices = (entry->indices != nil) ? entry->indices.gpuAddress : 0;
                row.firstIndex = geometry.firstIndex;
                if (named != nullptr && geometry.section >= 0 &&
                    geometry.section < static_cast<int>(named->sections.size()))
                {
                    int material = named->sections[geometry.section].materialIndex;
                    if (material >= 0 && material < static_cast<int>(frame.materials.size()))
                    {
                        row.materialIndex = static_cast<uint32_t>(material + 1);
                    }
                }
                geometries.push_back(row);
            }
            structureIndexOfMesh[meshIndex] = static_cast<int>(structures.count);
            [structures addObject:entry->structure];
            // The residency set has every cached mesh (M7a); what this frame
            // built is declared too, so its trace waits for the build.
            if (entry->madeFrame == backend.frameCounter || backend.residency == nil || !request.residencySet)
            {
                resident.push_back(entry->structure);
                resident.push_back(entry->vertices);
                if (entry->indices != nil)
                {
                    resident.push_back(entry->indices);
                }
            }
        }

        // An image the frame names but could not upload is none.
        auto uploadedIndex = [&](int textureIndex)
        {
            if (textureIndex >= 0 &&
                (textureIndex >= static_cast<int>(frameTextures.size()) || frameTextures[textureIndex] == nil))
            {
                return -1;
            }
            return textureIndex;
        };
        std::vector<GpuMaterial> materials;
        for (const PathTracedMaterial& material : frame.materials)
        {
            int textureIndex = uploadedIndex(material.textureIndex);
            materials.push_back({simd_make_float4(material.albedo.r, material.albedo.g, material.albedo.b,
                                                  material.roughness),
                                 simd_make_float4(material.emissive.r * frame.radianceScale,
                                                  material.emissive.g * frame.radianceScale,
                                                  material.emissive.b * frame.radianceScale, material.opacity),
                                 simd_make_float4(material.tiling.x, material.tiling.y,
                                                  material.stochastic ? 1.0f : 0.0f, static_cast<float>(textureIndex)),
                                 simd_make_float4(material.metallic, material.normalScale,
                                                  static_cast<float>(uploadedIndex(material.normalMapIndex)),
                                                  static_cast<float>(uploadedIndex(material.metallicRoughnessMapIndex))),
                                 simd_make_float4(material.opaqueTexture ? 1.0f : 0.0f, material.transmission,
                                                  material.ior, 0.0f)});
        }

        std::vector<MTLResourceID> textureTable;
        for (size_t textureIndex = 0; textureIndex < frameTextures.size(); ++textureIndex)
        {
            id<MTLTexture> texture = frameTextures[textureIndex];
            if (texture != nil)
            {
                textureTable.push_back(texture.gpuResourceID);
                if (frameTextureIsNew[textureIndex] || backend.residency == nil || !request.residencySet)
                {
                    resident.push_back(texture);
                }
            }
            else
            {
                textureTable.push_back(MTLResourceID{0});
            }
        }

        // The instances, and among them the glowing ones a light sample picks
        // from: each opaque instance whose material emits, its triangles in
        // the world with their share of its area, chosen by its share of the
        // emitters' power (area times brightness).
        std::vector<GpuInstance> instances;
        std::vector<MTLAccelerationStructureInstanceDescriptor> instanceDescriptors;
        std::vector<GpuEmitter> emitters;
        std::vector<GpuEmitterTriangle> emitterTriangles;
        size_t emittersLeftOut = 0;
        size_t seeThroughCount = 0;
        size_t glassCount = 0;
        double totalPower = 0.0;
        for (size_t instanceIndex = 0; instanceIndex < frame.instances.size(); ++instanceIndex)
        {
            const PathTracedInstance& instance = frame.instances[instanceIndex];
            int table = tableOfInstance[instanceIndex];
            if (table < 0 || structureIndexOfMesh[table] < 0 || instance.materialIndex < 0 ||
                instance.materialIndex >= static_cast<int>(frame.materials.size()))
            {
                continue;
            }
            // An instance a structure stands in for is no light sample's: its
            // triangles are not the mesh it now has.
            bool isStoodIn = table != instance.meshIndex;
            const PathTracedMaterial& material = frame.materials[instance.materialIndex];
            bool isSeeThrough = material.opacity < 1.0f;
            // Glass, its own or a part's (photoreal.md M3c): met by every
            // ray that looks for surfaces, and passed by a shadow ray, which
            // is dimmed by what it crosses (ShadowTransmittance).
            bool isGlass = material.transmission > 0.0f;
            for (const PathTracedSection& section : frame.meshes[instance.meshIndex].sections)
            {
                isGlass = isGlass || (section.materialIndex >= 0 &&
                                      frame.materials[section.materialIndex].transmission > 0.0f);
            }
            GpuInstance row = {};
            row.model = ToSimd(instance.model);
            for (int column = 0; column < 3; ++column)
            {
                row.normalColumns[column] = simd_make_float4(instance.normalMatrix[column][0],
                                                             instance.normalMatrix[column][1],
                                                             instance.normalMatrix[column][2], 0.0f);
            }
            row.meshIndex = static_cast<uint32_t>(table);
            row.materialIndex = static_cast<uint32_t>(instance.materialIndex);
            row.previousFromCurrent = ToSimd(instance.previousFromCurrent);

            float brightness = 0.2126f * material.emissive.r + 0.7152f * material.emissive.g +
                               0.0722f * material.emissive.b;
            if (!isSeeThrough && !isGlass && !isStoodIn && brightness > 0.0f && std::isfinite(brightness))
            {
                row.emitterSlot = AddEmitter(frame.meshes[instance.meshIndex], instance.model,
                                             material.emissive * frame.radianceScale, brightness * frame.radianceScale,
                                             emitters, emitterTriangles, emittersLeftOut, totalPower);
            }
            instances.push_back(row);
            if (isSeeThrough)
            {
                ++seeThroughCount;
            }
            else if (isGlass)
            {
                ++glassCount;
            }

            MTLAccelerationStructureInstanceDescriptor descriptor = {};
            for (int column = 0; column < 4; ++column)
            {
                descriptor.transformationMatrix.columns[column] =
                    MTLPackedFloat3Make(instance.model[column][0], instance.model[column][1], instance.model[column][2]);
            }
            descriptor.options = MTLAccelerationStructureInstanceOptionOpaque |
                                 MTLAccelerationStructureInstanceOptionDisableTriangleCulling;
            descriptor.mask = isSeeThrough ? kSeeThroughMask : (isGlass ? kGlassMask : kOpaqueMask);
            descriptor.intersectionFunctionTableOffset = 0;
            descriptor.accelerationStructureIndex = static_cast<uint32_t>(structureIndexOfMesh[table]);
            instanceDescriptors.push_back(descriptor);
        }
        if (instances.empty())
        {
            // Nothing to trace: PathTracer draws nothing, and the background
            // shows, as raster would leave it.
            [commandBuffer commit];
            return false;
        }
        double cumulativePower = 0.0;
        for (GpuEmitter& emitter : emitters)
        {
            cumulativePower += emitter.probability;
            emitter.probability = static_cast<float>(emitter.probability / totalPower);
            emitter.cumulative = static_cast<float>(cumulativePower / totalPower);
        }
        if (!emitters.empty())
        {
            emitters.back().cumulative = 1.0f;
        }
        if (emittersLeftOut > 0 && backend.lastEmittersLeftOut == 0)
        {
            LogService::Log("[PathTracer] More than " + std::to_string(kLargestEmitterTriangleCount) +
                            " glowing triangles: " + std::to_string(emittersLeftOut) +
                            " glowing instance(s) light only what their bounces meet.");
        }
        backend.lastEmitterCount = emitters.size();
        backend.lastEmitterTriangleCount = emitterTriangles.size();
        backend.lastEmittersLeftOut = emittersLeftOut;
        backend.lastSeeThroughCount = seeThroughCount;

        // The instance structure, rebuilt every frame over the meshes' (0.72 ms
        // at 4,853 instances, measured): no refit rule to keep.
        id<MTLBuffer> instanceBuffer =
            [device newBufferWithBytes:instanceDescriptors.data()
                                length:instanceDescriptors.size() * sizeof(MTLAccelerationStructureInstanceDescriptor)
                               options:MTLResourceStorageModeShared];
        MTLInstanceAccelerationStructureDescriptor* instanceDescriptor =
            [MTLInstanceAccelerationStructureDescriptor descriptor];
        instanceDescriptor.instancedAccelerationStructures = structures;
        instanceDescriptor.instanceCount = instanceDescriptors.size();
        instanceDescriptor.instanceDescriptorBuffer = instanceBuffer;
        instanceDescriptor.instanceDescriptorType = MTLAccelerationStructureInstanceDescriptorTypeDefault;
        MTLAccelerationStructureSizes instanceSizes = [device accelerationStructureSizesWithDescriptor:instanceDescriptor];
        if (backend.instanceStructure == nil || backend.instanceStructureSize < instanceSizes.accelerationStructureSize)
        {
            backend.instanceStructure = [device newAccelerationStructureWithSize:instanceSizes.accelerationStructureSize];
            backend.instanceStructureSize = instanceSizes.accelerationStructureSize;
        }
        if (backend.instanceScratch == nil || backend.instanceScratch.length < instanceSizes.buildScratchBufferSize)
        {
            backend.instanceScratch = [device newBufferWithLength:std::max<NSUInteger>(instanceSizes.buildScratchBufferSize, 16)
                                                          options:MTLResourceStorageModePrivate];
        }
        // The frame's timestamps, in a free slot (none when the device takes
        // none, or every slot's frame is still on the GPU: that frame goes
        // untimed rather than waited for).
        backend.EnsureTiming();
        int timingBase = -1;
        int timingSlot = -1;
        if (backend.timestamps != nil)
        {
            int slot = static_cast<int>(backend.timedFrames % kTimingSlots);
            if (backend.timingSlots[slot].lastBuffer == nil)
            {
                timingSlot = slot;
                timingBase = slot * kSamplesPerSlot;
            }
        }
        unsigned int takenSamples = 0;
        auto sampleAt = [&](int which) -> NSUInteger
        {
            if (timingBase < 0)
            {
                return MTLCounterDontSample;
            }
            takenSamples |= 1u << which;
            return static_cast<NSUInteger>(timingBase + which);
        };

        MTLAccelerationStructurePassDescriptor* buildPass =
            [MTLAccelerationStructurePassDescriptor accelerationStructurePassDescriptor];
        if (timingBase >= 0)
        {
            buildPass.sampleBufferAttachments[0].sampleBuffer = backend.timestamps;
            buildPass.sampleBufferAttachments[0].startOfEncoderSampleIndex = sampleAt(kStructuresStart);
            buildPass.sampleBufferAttachments[0].endOfEncoderSampleIndex = MTLCounterDontSample;
        }
        id<MTLAccelerationStructureCommandEncoder> instanceBuild =
            [commandBuffer accelerationStructureCommandEncoderWithDescriptor:buildPass];
        [instanceBuild buildAccelerationStructure:backend.instanceStructure
                                       descriptor:instanceDescriptor
                                    scratchBuffer:backend.instanceScratch
                              scratchBufferOffset:0];
        [instanceBuild endEncoding];

        size_t pixels = static_cast<size_t>(request.width) * static_cast<size_t>(request.height);
        if (backend.accumulation == nil || backend.accumulationPixels != pixels)
        {
            backend.accumulation = [device newBufferWithLength:pixels * sizeof(float) * 4
                                                       options:MTLResourceStorageModePrivate];
            backend.frontAccumulation = nil;
            backend.accumulationPixels = pixels;
        }
        // The front layer's sum, made the first time something can be seen
        // through; a frame with nothing of the kind never reads it.
        // Glass with no bounces to refract it is drawn as raster draws it,
        // see-through, in the front layer (ReadSurface).
        bool hasSeeThrough = seeThroughCount > 0 || glassCount > 0;
        if (hasSeeThrough && backend.frontAccumulation == nil)
        {
            backend.frontAccumulation = [device newBufferWithLength:pixels * sizeof(float) * 4
                                                            options:MTLResourceStorageModePrivate];
        }
        if (backend.emptyTable == nil)
        {
            backend.emptyTable = [device newBufferWithLength:64 options:MTLResourceStorageModeShared];
        }
        if (backend.chain == nil)
        {
            backend.chain = [device newBufferWithLength:16 options:MTLResourceStorageModePrivate];
        }
        // The physical sky's table, made again when its contents change
        // (photoreal.md M2a).
        if (frame.skyView != nullptr && frame.skyVersion != backend.skyTextureVersion &&
            frame.skyView->size() == static_cast<size_t>(Atmosphere::SkyViewWidth * Atmosphere::SkyViewHeight))
        {
            MTLTextureDescriptor* descriptor =
                [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
                                                                   width:Atmosphere::SkyViewWidth
                                                                  height:Atmosphere::SkyViewHeight
                                                               mipmapped:NO];
            descriptor.usage = MTLTextureUsageShaderRead;
            descriptor.storageMode = MTLStorageModeShared;
            backend.skyTexture = [device newTextureWithDescriptor:descriptor];
            [backend.skyTexture replaceRegion:MTLRegionMake2D(0, 0, Atmosphere::SkyViewWidth, Atmosphere::SkyViewHeight)
                                  mipmapLevel:0
                                    withBytes:frame.skyView->data()
                                  bytesPerRow:Atmosphere::SkyViewWidth * sizeof(glm::vec4)];
            backend.skyTextureVersion = frame.skyVersion;
        }
        if (backend.placeholder == nil)
        {
            MTLTextureDescriptor* descriptor =
                [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                   width:1
                                                                  height:1
                                                               mipmapped:NO];
            descriptor.usage = MTLTextureUsageShaderRead;
            descriptor.storageMode = MTLStorageModePrivate;
            backend.placeholder = [device newTextureWithDescriptor:descriptor];
        }

        glm::mat4 viewProjection = frame.projection * frame.view;
        GpuFrame frameData = {};
        frameData.inverseViewProjection = ToSimd(glm::inverse(viewProjection));
        frameData.viewProjection = ToSimd(viewProjection);
        // A pixel's angle: the view's height over the target's rows, at unit
        // distance.
        float pixelSpread = 2.0f / (frame.projection[1][1] * static_cast<float>(request.height));
        frameData.eyeSpread = simd_make_float4(frame.eyePosition.x, frame.eyePosition.y, frame.eyePosition.z, pixelSpread);
        frameData.sunDirection = simd_make_float4(frame.sunDirection.x, frame.sunDirection.y, frame.sunDirection.z, 0.0f);
        // Every light pre-exposed by the frame's radianceScale (1 but for a
        // physical sky's, photoreal.md M2a), and the sky with it.
        float scale = frame.radianceScale;
        frameData.sunColorIntensity = simd_make_float4(frame.sunColor.r * scale, frame.sunColor.g * scale,
                                                       frame.sunColor.b * scale, frame.sunIntensity);
        frameData.ambient = simd_make_float4(frame.ambient.r * scale, frame.ambient.g * scale, frame.ambient.b * scale,
                                             0.0f);
        bool hasSkyView = frame.skyView != nullptr && backend.skyTexture != nil;
        frameData.sky = simd_make_float4(hasSkyView ? 1.0f : 0.0f, scale, (hasSkyView && frame.missesShowSky) ? 1.0f : 0.0f,
                                         frame.sunDiskCosine);
        frameData.sunDisk = simd_make_float4(frame.sunDiskRadiance.r * scale, frame.sunDiskRadiance.g * scale,
                                             frame.sunDiskRadiance.b * scale, 0.0f);
        frameData.width = static_cast<uint32_t>(request.width);
        frameData.height = static_cast<uint32_t>(request.height);
        frameData.sampleIndex = request.sampleIndex;
        frameData.seed = request.seed;
        frameData.stampRow = static_cast<uint32_t>(request.height);
        frameData.bounces = request.bounces;
        frameData.stamp = request.stamp;
        frameData.emitterCount = static_cast<uint32_t>(emitters.size());
        frameData.busyIterations = static_cast<uint32_t>(std::max(request.busyIterations, 0));
        frameData.hasSeeThrough = hasSeeThrough ? 1u : 0u;
        frameData.hasGlass = (glassCount > 0) ? 1u : 0u;
        frameData.debugFlags = (request.mirrorImages ? 0u : 1u) | (request.specularApart ? 0u : 2u) |
                               (request.radianceCache ? 0u : 4u) | (request.reservoirs ? 0u : 8u) |
                               (request.reservoirReuse ? 0u : 16u);
        frameData.previousViewProjection = ToSimd(request.previousViewProjection);
        frameData.background = simd_make_float4(request.background.r, request.background.g, request.background.b, 0.0f);
        frameData.jitterFootprint = simd_make_float4(0.5f, 0.5f, 1.0f, kDenoiserDepthScale);

        auto tableOf = [&](const void* data, size_t size) -> id<MTLBuffer>
        {
            if (size == 0)
            {
                return backend.emptyTable;
            }
            return [device newBufferWithBytes:data length:size options:MTLResourceStorageModeShared];
        };

        // The tables, made once for every command buffer of the frame.
        id<MTLBuffer> instanceTable = tableOf(instances.data(), instances.size() * sizeof(GpuInstance));
        id<MTLBuffer> meshTableBuffer = tableOf(meshTable.data(), meshTable.size() * sizeof(GpuMesh));
        id<MTLBuffer> geometryTable = tableOf(geometries.data(), geometries.size() * sizeof(GpuGeometry));
        id<MTLBuffer> materialTable = tableOf(materials.data(), materials.size() * sizeof(GpuMaterial));
        id<MTLBuffer> textureSlots = tableOf(textureTable.data(), textureTable.size() * sizeof(MTLResourceID));
        id<MTLBuffer> emitterTable = tableOf(emitters.data(), emitters.size() * sizeof(GpuEmitter));
        id<MTLBuffer> emitterTriangleTable =
            tableOf(emitterTriangles.data(), emitterTriangles.size() * sizeof(GpuEmitterTriangle));
        id<MTLBuffer> frontSums = hasSeeThrough ? backend.frontAccumulation : backend.accumulation;
        if (backend.residency != nil && backend.isResidencyChanged)
        {
            [backend.residency commit];
            backend.isResidencyChanged = false;
        }
        // The strong references in `resident` keep them alive; useResources
        // takes a plain array of them.
        std::vector<__unsafe_unretained id<MTLResource>> residentArray(resident.begin(), resident.end());

        // A compute pass of the frame: serial, in the frame's chain, with the
        // world bound for a kernel that traces, and timestamps where asked.
        auto beginPass = [&](id<MTLCommandBuffer> target, NSUInteger startSample, NSUInteger endSample)
        {
            MTLComputePassDescriptor* pass = [MTLComputePassDescriptor computePassDescriptor];
            pass.dispatchType = MTLDispatchTypeSerial;
            if (startSample != MTLCounterDontSample || endSample != MTLCounterDontSample)
            {
                pass.sampleBufferAttachments[0].sampleBuffer = backend.timestamps;
                pass.sampleBufferAttachments[0].startOfEncoderSampleIndex = startSample;
                pass.sampleBufferAttachments[0].endOfEncoderSampleIndex = endSample;
            }
            id<MTLComputeCommandEncoder> encoder = [target computeCommandEncoderWithDescriptor:pass];
            [encoder useResource:backend.chain usage:MTLResourceUsageRead | MTLResourceUsageWrite];
            return encoder;
        };
        auto bindWorld = [&](id<MTLComputeCommandEncoder> encoder)
        {
            [encoder setAccelerationStructure:backend.instanceStructure atBufferIndex:2];
            [encoder setBuffer:instanceTable offset:0 atIndex:3];
            [encoder setBuffer:meshTableBuffer offset:0 atIndex:4];
            [encoder setBuffer:geometryTable offset:0 atIndex:5];
            [encoder setBuffer:materialTable offset:0 atIndex:6];
            [encoder setBuffer:textureSlots offset:0 atIndex:7];
            [encoder setBuffer:emitterTable offset:0 atIndex:8];
            [encoder setBuffer:emitterTriangleTable offset:0 atIndex:9];
            [encoder setTexture:((frame.skyView != nullptr && backend.skyTexture != nil) ? backend.skyTexture
                                                                                         : backend.placeholder)
                        atIndex:6];
            // What the kernel reaches only through the structures and the
            // tables' addresses, made resident for it.
            if (!residentArray.empty())
            {
                [encoder useResources:residentArray.data() count:residentArray.size() usage:MTLResourceUsageRead];
            }
        };
        // One thread touching what the next stage reads: the boundary of a
        // stage that carries no timestamps of its own (M4's research).
        auto encodeMarker = [&](id<MTLCommandBuffer> target, id<MTLTexture> touched, NSUInteger startSample)
        {
            id<MTLComputeCommandEncoder> encoder = beginPass(target, startSample, MTLCounterDontSample);
            [encoder setComputePipelineState:kernels->marker];
            [encoder setTexture:touched atIndex:0];
            [encoder dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
            [encoder endEncoding];
        };

        // A new picture's front layer, at the target's size, through every
        // pixel's centre. (Its depth is raster's, drawn before the picture.)
        if ((request.runsPrimaryPass || request.isRealTime) && hasSeeThrough)
        {
            GpuFrame primaryData = frameData;
            primaryData.rowStart = 0;
            id<MTLComputeCommandEncoder> encoder = beginPass(commandBuffer, sampleAt(kPrimaryStart), MTLCounterDontSample);
            [encoder setComputePipelineState:kernels->primary];
            [encoder setBytes:&primaryData length:sizeof(primaryData) atIndex:1];
            bindWorld(encoder);
            [encoder setBuffer:frontSums offset:0 atIndex:10];
            [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.width),
                                                 static_cast<NSUInteger>(request.height), 1)
                threadsPerThreadgroup:ThreadgroupFor(kernels->primary)];
            [encoder endEncoding];
        }

        // The resolve, last of the frame's last command buffer: the picture,
        // the real-time one beside it, the front layer, and the stamp once
        // they are written.
        bool wroteAlbedo = false;
        auto encodeResolve = [&](id<MTLCommandBuffer> target, id<MTLTexture> realTime, bool hasRealTime)
        {
            // The real-time picture's albedo beside it, for the composite.
            if (realTime != nil && backend.albedoPictureValid)
            {
                id<MTLBlitCommandEncoder> copy = [target blitCommandEncoder];
                [copy copyFromTexture:backend.albedoScalerOutput toTexture:pair.albedoTexture];
                [copy endEncoding];
                wroteAlbedo = true;
            }
            ResolveParameters resolve = {static_cast<uint32_t>(request.width), static_cast<uint32_t>(request.height),
                                         request.completedSamples, static_cast<uint32_t>(request.extraRows),
                                         hasSeeThrough ? 1u : 0u, request.isRealTime ? 1u : 0u,
                                         hasRealTime ? 1u : 0u, std::max(request.blendSamples, 1u)};
            id<MTLComputeCommandEncoder> encoder = beginPass(target, sampleAt(kResolveStart), sampleAt(kResolveEnd));
            [encoder setComputePipelineState:kernels->resolve];
            [encoder setBuffer:backend.accumulation offset:0 atIndex:0];
            [encoder setBuffer:frontSums offset:0 atIndex:1];
            [encoder setBytes:&resolve length:sizeof(resolve) atIndex:3];
            [encoder setTexture:pair.colorTexture atIndex:0];
            [encoder setTexture:pair.frontTexture atIndex:2];
            [encoder setTexture:pair.realTimeTexture atIndex:3];
            [encoder setTexture:(realTime != nil ? realTime : backend.placeholder) atIndex:4];
            [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.width),
                                                 static_cast<NSUInteger>(request.height), 1)
                threadsPerThreadgroup:ThreadgroupFor(kernels->resolve)];
            EncodeStamp(encoder, *kernels, pair.depthTexture, request.height, request.stamp);
            [encoder endEncoding];
        };

        id<MTLCommandBuffer> lastCommandBuffer = commandBuffer;
        int stillRows = 0;
        if (request.isRealTime)
        {
            id<MTLFXTemporalScaler> scaler = RayTracingScalerFor(*backend.device, request.tracedWidth,
                                                                 request.tracedHeight, request.width, request.height);
            if (scaler == nil || !backend.EnsureRealTime(request.tracedWidth, request.tracedHeight, request.width,
                                                          request.height, scaler))
            {
                [commandBuffer commit];
                return false;
            }
            int current = static_cast<int>(backend.realTimeFrames & 1);
            ++backend.realTimeFrames;
            bool resets = request.resetsHistory || scaler != backend.lastScaler;
            backend.lastScaler = scaler;
            if (resets)
            {
                ++backend.historyResets;
            }

            // The radiance cache, made empty the first time and at a cut, so
            // a world it no longer is lights nothing (M5a).
            bool makesCache = backend.cacheKeys == nil;
            if (makesCache)
            {
                id<MTLDevice> metalDevice = backend.device->device;
                NSUInteger entries = Backend::kRadianceCacheEntries;
                backend.cacheKeys = [metalDevice newBufferWithLength:entries * 4 options:MTLResourceStorageModePrivate];
                backend.cacheSums = [metalDevice newBufferWithLength:entries * 16 options:MTLResourceStorageModePrivate];
                backend.cacheRadiance = [metalDevice newBufferWithLength:entries * 16
                                                                 options:MTLResourceStorageModePrivate];
                backend.cacheAges = [metalDevice newBufferWithLength:entries * 4 options:MTLResourceStorageModePrivate];
            }
            bool hasCache = backend.cacheKeys != nil && backend.cacheSums != nil && backend.cacheRadiance != nil &&
                            backend.cacheAges != nil;
            if (hasCache && (makesCache || resets))
            {
                id<MTLBlitCommandEncoder> clear = [commandBuffer blitCommandEncoder];
                for (id<MTLBuffer> buffer : {backend.cacheKeys, backend.cacheSums, backend.cacheRadiance,
                                             backend.cacheAges})
                {
                    [clear fillBuffer:buffer range:NSMakeRange(0, buffer.length) value:0];
                }
                [clear endEncoding];
            }
            // The reservoirs, empty at a cut (a new traced size is one): last
            // frame's are this frame's only while the pixels are the same.
            bool hasReservoirs = backend.reservoirs[0] != nil && backend.reservoirs[1] != nil;
            if (hasReservoirs && (resets || backend.reservoirsStale))
            {
                id<MTLBlitCommandEncoder> clear = [commandBuffer blitCommandEncoder];
                for (id<MTLBuffer> buffer : backend.reservoirs)
                {
                    [clear fillBuffer:buffer range:NSMakeRange(0, buffer.length) value:0];
                }
                [clear endEncoding];
                backend.reservoirsStale = false;
            }

            // One sample a pixel at the traced size, the target's footprint
            // for its textures.
            GpuFrame tracedData = frameData;
            tracedData.usesRadianceCache = hasCache ? 1u : 0u;
            tracedData.usesReservoirs = hasReservoirs ? 1u : 0u;
            tracedData.width = static_cast<uint32_t>(request.tracedWidth);
            tracedData.height = static_cast<uint32_t>(request.tracedHeight);
            tracedData.rowStart = 0;
            tracedData.eyeSpread.w = 2.0f / (frame.projection[1][1] * static_cast<float>(request.tracedHeight));
            tracedData.jitterFootprint = simd_make_float4(request.jitter.x, request.jitter.y,
                                                          static_cast<float>(request.tracedHeight) /
                                                              static_cast<float>(request.height),
                                                          kDenoiserDepthScale);
            id<MTLComputeCommandEncoder> encoder = beginPass(commandBuffer, sampleAt(kTraceStart), MTLCounterDontSample);
            [encoder setComputePipelineState:kernels->traceRealTime];
            [encoder setBytes:&tracedData length:sizeof(tracedData) atIndex:1];
            bindWorld(encoder);
            [encoder setTexture:backend.directLight atIndex:0];
            [encoder setTexture:backend.indirectLight atIndex:1];
            [encoder setTexture:backend.albedo atIndex:2];
            [encoder setTexture:backend.depthNormal[current] atIndex:3];
            [encoder setTexture:backend.motion atIndex:4];
            [encoder setTexture:backend.scalerDepth atIndex:5];
            [encoder setTexture:backend.specularLight atIndex:7];
            if (hasCache)
            {
                [encoder setBuffer:backend.cacheKeys offset:0 atIndex:11];
                [encoder setBuffer:backend.cacheSums offset:0 atIndex:12];
                [encoder setBuffer:backend.cacheRadiance offset:0 atIndex:13];
            }
            if (hasReservoirs)
            {
                [encoder setBuffer:backend.reservoirs[current] offset:0 atIndex:14];
                [encoder setBuffer:backend.reservoirs[1 - current] offset:0 atIndex:15];
            }
            [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.tracedWidth),
                                                 static_cast<NSUInteger>(request.tracedHeight), 1)
                threadsPerThreadgroup:ThreadgroupFor(kernels->traceRealTime)];
            if (hasCache)
            {
                // What the paths gathered, folded into the cache for the next
                // frame's.
                [encoder setComputePipelineState:kernels->resolveRadianceCache];
                [encoder setBuffer:backend.cacheKeys offset:0 atIndex:0];
                [encoder setBuffer:backend.cacheSums offset:0 atIndex:1];
                [encoder setBuffer:backend.cacheRadiance offset:0 atIndex:2];
                [encoder setBuffer:backend.cacheAges offset:0 atIndex:3];
                [encoder dispatchThreads:MTLSizeMake(Backend::kRadianceCacheEntries, 1, 1)
                    threadsPerThreadgroup:MTLSizeMake(256, 1, 1)];
            }
            [encoder endEncoding];

            // The indirect light denoised (MPSSVGF: reprojection, variance,
            // three bilateral steps), between a marker that writes its input
            // and the recombine that reads its output.
            encodeMarker(commandBuffer, backend.indirectLight, sampleAt(kDenoiseStart));
            if (resets)
            {
                [backend.denoiser clearTemporalHistory];
            }
            id<MTLTexture> denoised = [backend.denoiser encodeToCommandBuffer:commandBuffer
                                                                sourceTexture:backend.indirectLight
                                                          motionVectorTexture:backend.motion
                                                           depthNormalTexture:backend.depthNormal[current]
                                                   previousDepthNormalTexture:backend.depthNormal[1 - current]];

            encoder = beginPass(commandBuffer, sampleAt(kRecombineStart), MTLCounterDontSample);
            [encoder setComputePipelineState:kernels->recombine];
            [encoder setTexture:backend.directLight atIndex:0];
            [encoder setTexture:denoised atIndex:1];
            [encoder setTexture:backend.albedo atIndex:2];
            [encoder setTexture:backend.recombined atIndex:3];
            [encoder setTexture:backend.specularLight atIndex:4];
            [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.tracedWidth),
                                                 static_cast<NSUInteger>(request.tracedHeight), 1)
                threadsPerThreadgroup:ThreadgroupFor(kernels->recombine)];
            [encoder endEncoding];
            [backend.denoiserTextures returnTexture:denoised];

            // Scaled to the target (MetalFX), between a marker that writes
            // its input and the resolve that reads its output. Motion is the
            // denoiser's (now minus before, as texture coordinates), which
            // the upscaler's scale turns into its own pixels from before to
            // now; its jitter is the offset from the pixel's centre, negated.
            encodeMarker(commandBuffer, backend.recombined, sampleAt(kScalerStart));
            scaler.colorTexture = backend.recombined;
            scaler.depthTexture = backend.scalerDepth;
            scaler.motionTexture = backend.motion;
            scaler.outputTexture = backend.scalerOutput;
            scaler.jitterOffsetX = 0.5f - request.jitter.x;
            scaler.jitterOffsetY = 0.5f - request.jitter.y;
            scaler.motionVectorScaleX = -static_cast<float>(request.tracedWidth);
            scaler.motionVectorScaleY = -static_cast<float>(request.tracedHeight);
            scaler.depthReversed = NO;
            scaler.reset = resets;
            [scaler encodeToCommandBuffer:commandBuffer];

            // Its albedo, by a scaler of its own through the same jitter,
            // depth and motion (M4a): until that one is made, the picture is
            // shown without the screen's texture put back.
            id<MTLFXTemporalScaler> albedoScaler = RayTracingScalerFor(*backend.device, request.tracedWidth,
                                                                       request.tracedHeight, request.width,
                                                                       request.height, 1);
            backend.albedoPictureValid = false;
            if (albedoScaler != nil)
            {
                bool albedoResets = resets || albedoScaler != backend.lastAlbedoScaler;
                backend.lastAlbedoScaler = albedoScaler;
                albedoScaler.colorTexture = backend.albedo;
                albedoScaler.depthTexture = backend.scalerDepth;
                albedoScaler.motionTexture = backend.motion;
                albedoScaler.outputTexture = backend.albedoScalerOutput;
                albedoScaler.jitterOffsetX = scaler.jitterOffsetX;
                albedoScaler.jitterOffsetY = scaler.jitterOffsetY;
                albedoScaler.motionVectorScaleX = scaler.motionVectorScaleX;
                albedoScaler.motionVectorScaleY = scaler.motionVectorScaleY;
                albedoScaler.depthReversed = NO;
                albedoScaler.reset = albedoResets;
                [albedoScaler encodeToCommandBuffer:commandBuffer];
                backend.albedoPictureValid = true;
            }

            encodeResolve(commandBuffer, backend.scalerOutput, true);
            // No pixels counted: what a still picture's pixel costs is what
            // sizes its bands, and this buffer holds the denoiser, the
            // upscaler and a resolve at the target's size besides.
            FinishFrame(backend, commandBuffer, !request.skipScheduledWait, 0);
            if (request.failsOnce)
            {
                backend.failureStandIn = commandBuffer;
            }
            backend.realTimePictureValid = true;
        }
        else
        {
            // The band, a command buffer to every few rows the budget holds, the
            // first after the structures it stands on; the last then writes the
            // picture from the sums, and the stamp after it.
            double millisecondsPerRow = backend.report->millisecondsPerPixel.load() * request.width;
            int rowsPerCommandBuffer = (millisecondsPerRow > 0.0)
                ? std::max(1, static_cast<int>(kCommandBufferBudgetMilliseconds / millisecondsPerRow))
                : kUntimedRowsPerCommandBuffer;
            // The busy lever's work goes in one command buffer, which is what it
            // is for: a dispatch the GPU stops.
            if (request.busyIterations > 0)
            {
                rowsPerCommandBuffer = std::max(request.rowCount, 1);
            }
            bool fadesIn = request.hasRealTimePicture && backend.realTimePictureValid &&
                           backend.scalerOutput != nil && backend.scalerOutputWidth == request.width &&
                           backend.scalerOutputHeight == request.height;
            int rowEnd = std::min(request.rowStart + request.rowCount, request.height);
            stillRows = std::max(rowEnd - request.rowStart, 0);
            id<MTLCommandBuffer> current = commandBuffer;
            bool isFirstBand = true;
            for (int chunkStart = request.rowStart; chunkStart < rowEnd; chunkStart += rowsPerCommandBuffer)
            {
                int chunkRows = std::min(rowsPerCommandBuffer, rowEnd - chunkStart);
                bool isLast = chunkStart + chunkRows >= rowEnd;
                frameData.rowStart = static_cast<uint32_t>(chunkStart);

                id<MTLComputeCommandEncoder> encoder =
                    beginPass(current, isFirstBand ? sampleAt(kTraceStart) : MTLCounterDontSample, MTLCounterDontSample);
                isFirstBand = false;
                [encoder setComputePipelineState:kernels->trace];
                [encoder setBuffer:backend.accumulation offset:0 atIndex:0];
                [encoder setBytes:&frameData length:sizeof(frameData) atIndex:1];
                bindWorld(encoder);
                [encoder setBuffer:frontSums offset:0 atIndex:10];
                [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.width),
                                                     static_cast<NSUInteger>(chunkRows), 1)
                    threadsPerThreadgroup:ThreadgroupFor(kernels->trace)];
                [encoder endEncoding];

                if (!isLast)
                {
                    FinishFrame(backend, current, false, static_cast<size_t>(chunkRows) * request.width);
                    current = [backend.device->queue commandBuffer];
                    continue;
                }

                encodeResolve(current, fadesIn ? backend.scalerOutput : nil, fadesIn);
                FinishFrame(backend, current, !request.skipScheduledWait, static_cast<size_t>(chunkRows) * request.width);
                if (request.failsOnce)
                {
                    backend.failureStandIn = current;
                }
                lastCommandBuffer = current;
            }
            if (rowEnd <= request.rowStart)
            {
                // No rows (a picture held at its samples is not traced): only
                // the picture written again.
                encodeResolve(commandBuffer, fadesIn ? backend.scalerOutput : nil, fadesIn);
                FinishFrame(backend, commandBuffer, !request.skipScheduledWait, 0);
            }
        }
        // The probe (photoreal.md M0), after the frame's own work: each kind of
        // ray at the target's size, and each denoiser from 1/2 and 1/3 of it,
        // in command buffers of their own, kProbeRuns each, timed by the GPU.
        if (request.probes)
        {
            std::shared_ptr<ProbeReport> probe = backend.probe;
            probe->Clear();
            // One count held while the probes are encoded, so a run that
            // finishes before the next is committed does not end the probe.
            probe->pending.fetch_add(1);
            backend.probeSizes = nlohmann::json::object();
            backend.probeNotes.clear();
            id<MTLDevice> metalDevice = backend.device->device;
            id<MTLCommandQueue> queue = backend.device->queue;
            // A probe's run, committed in the frame's chain; its handler
            // keeps only the shared report.
            auto commitProbe = [&](id<MTLCommandBuffer> target, int probeIndex, int run, id<MTLBuffer> met)
            {
                // A copy of its own for the block, which would otherwise hold
                // this lambda's reference to the frame's local.
                std::shared_ptr<ProbeReport> report = probe;
                report->pending.fetch_add(1);
                [target addCompletedHandler:^(id<MTLCommandBuffer> finished)
                {
                    bool failed = finished.status == MTLCommandBufferStatusError;
                    report->milliseconds[probeIndex][run].store(
                        failed ? -2.0 : (finished.GPUEndTime - finished.GPUStartTime) * 1000.0);
                    if (met != nil && !failed)
                    {
                        report->met[probeIndex].store(*static_cast<const uint32_t*>(met.contents));
                    }
                    if (report->pending.fetch_sub(1) == 1)
                    {
                        report->finished.fetch_add(1);
                    }
                }];
                FinishFrame(backend, target, false, 0);
            };
            auto makeTexture = [&](MTLPixelFormat format, int width, int height, MTLTextureUsage usage)
            {
                MTLTextureDescriptor* descriptor =
                    [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                       width:static_cast<NSUInteger>(width)
                                                                      height:static_cast<NSUInteger>(height)
                                                                   mipmapped:NO];
                descriptor.usage = usage;
                descriptor.storageMode = MTLStorageModePrivate;
                return [metalDevice newTextureWithDescriptor:descriptor];
            };
            MTLTextureUsage readWrite = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;

            // Rays: through every pixel of the target, then from each hit.
            if (kernels->probeRays == nil)
            {
                backend.probeNotes.push_back("no ray probe: its kernel did not compile");
            }
            else
            {
                GpuFrame probeData = frameData;
                probeData.rowStart = 0;
                for (int probeIndex : {kProbePrimary, kProbeShadow, kProbeBounce})
                {
                    uint32_t mode = static_cast<uint32_t>(probeIndex - kProbePrimary);
                    backend.probeSizes[kProbeNames[probeIndex]] = {request.width, request.height,
                                                                   request.width * request.height};
                    for (int run = 0; run < kProbeRuns; ++run)
                    {
                        id<MTLBuffer> met = [metalDevice newBufferWithLength:sizeof(uint32_t)
                                                                     options:MTLResourceStorageModeShared];
                        *static_cast<uint32_t*>(met.contents) = 0;
                        id<MTLCommandBuffer> probeBuffer = [queue commandBuffer];
                        id<MTLComputeCommandEncoder> encoder = beginPass(probeBuffer, MTLCounterDontSample,
                                                                         MTLCounterDontSample);
                        [encoder setComputePipelineState:kernels->probeRays];
                        [encoder setBytes:&probeData length:sizeof(probeData) atIndex:1];
                        bindWorld(encoder);
                        [encoder setBytes:&mode length:sizeof(mode) atIndex:11];
                        [encoder setBuffer:met offset:0 atIndex:12];
                        [encoder dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(request.width),
                                                             static_cast<NSUInteger>(request.height), 1)
                            threadsPerThreadgroup:ThreadgroupFor(kernels->probeRays)];
                        [encoder endEncoding];
                        commitProbe(probeBuffer, probeIndex, run, met);
                    }
                }
            }

            // The denoisers, on textures of the sizes they would be given
            // (their contents do not change what they cost): MPSSVGF then the
            // temporal upscaler, as a real-time frame runs them, and MetalFX's
            // denoised upscaler alone. Their upscalers are made here, on the
            // main thread, which stalls this frame.
            for (int divisor : {2, 3})
            {
                int inputWidth = std::max(request.width / divisor, 1);
                int inputHeight = std::max(request.height / divisor, 1);
                int svgfIndex = (divisor == 2) ? kProbeSvgfHalf : kProbeSvgfThird;
                int denoisedIndex = (divisor == 2) ? kProbeDenoisedHalf : kProbeDenoisedThird;

                MTLFXTemporalScalerDescriptor* scalerDescriptor = [MTLFXTemporalScalerDescriptor new];
                scalerDescriptor.colorTextureFormat = MTLPixelFormatRGBA16Float;
                scalerDescriptor.depthTextureFormat = MTLPixelFormatR32Float;
                scalerDescriptor.motionTextureFormat = MTLPixelFormatRG16Float;
                scalerDescriptor.outputTextureFormat = MTLPixelFormatRGBA16Float;
                scalerDescriptor.inputWidth = static_cast<NSUInteger>(inputWidth);
                scalerDescriptor.inputHeight = static_cast<NSUInteger>(inputHeight);
                scalerDescriptor.outputWidth = static_cast<NSUInteger>(request.width);
                scalerDescriptor.outputHeight = static_cast<NSUInteger>(request.height);
                scalerDescriptor.requiresSynchronousInitialization = YES;
                id<MTLFXTemporalScaler> scaler = [scalerDescriptor newTemporalScalerWithDevice:metalDevice];
                if (scaler == nil)
                {
                    backend.probeNotes.push_back(std::string("no temporal upscaler from 1/") +
                                                 std::to_string(divisor));
                }
                else
                {
                    backend.probeSizes[kProbeNames[svgfIndex]] = {inputWidth, inputHeight, 0};
                    MPSSVGF* svgf = [[MPSSVGF alloc] initWithDevice:metalDevice];
                    svgf.channelCount = 3;
                    svgf.temporalWeighting = MPSTemporalWeightingExponentialMovingAverage;
                    svgf.temporalReprojectionBlendFactor = 0.2f;
                    svgf.depthWeight = 1.0f;
                    MPSSVGFDefaultTextureAllocator* allocator =
                        [[MPSSVGFDefaultTextureAllocator alloc] initWithDevice:metalDevice];
                    MPSSVGFDenoiser* denoiser = [[MPSSVGFDenoiser alloc] initWithSVGF:svgf textureAllocator:allocator];
                    denoiser.bilateralFilterIterations = 3;
                    id<MTLTexture> light = makeTexture(MTLPixelFormatRGBA16Float, inputWidth, inputHeight, readWrite);
                    id<MTLTexture> depthNormals[2] = {
                        makeTexture(MTLPixelFormatRGBA16Float, inputWidth, inputHeight, readWrite),
                        makeTexture(MTLPixelFormatRGBA16Float, inputWidth, inputHeight, readWrite)};
                    id<MTLTexture> motion =
                        makeTexture(MTLPixelFormatRG16Float, inputWidth, inputHeight, scaler.motionTextureUsage | readWrite);
                    id<MTLTexture> depth =
                        makeTexture(MTLPixelFormatR32Float, inputWidth, inputHeight, scaler.depthTextureUsage | readWrite);
                    id<MTLTexture> color = makeTexture(MTLPixelFormatRGBA16Float, inputWidth, inputHeight,
                                                       scaler.colorTextureUsage | readWrite);
                    id<MTLTexture> output = makeTexture(MTLPixelFormatRGBA16Float, request.width, request.height,
                                                        scaler.outputTextureUsage | MTLTextureUsageShaderRead);
                    for (int run = 0; run < kProbeRuns; ++run)
                    {
                        id<MTLCommandBuffer> probeBuffer = [queue commandBuffer];
                        id<MTLTexture> denoised = [denoiser encodeToCommandBuffer:probeBuffer
                                                                    sourceTexture:light
                                                              motionVectorTexture:motion
                                                               depthNormalTexture:depthNormals[run % 2]
                                                       previousDepthNormalTexture:depthNormals[1 - run % 2]];
                        [allocator returnTexture:denoised];
                        scaler.colorTexture = color;
                        scaler.depthTexture = depth;
                        scaler.motionTexture = motion;
                        scaler.outputTexture = output;
                        scaler.jitterOffsetX = 0.0f;
                        scaler.jitterOffsetY = 0.0f;
                        scaler.motionVectorScaleX = -static_cast<float>(inputWidth);
                        scaler.motionVectorScaleY = -static_cast<float>(inputHeight);
                        scaler.depthReversed = NO;
                        scaler.reset = (run == 0);
                        [scaler encodeToCommandBuffer:probeBuffer];
                        commitProbe(probeBuffer, svgfIndex, run, nil);
                    }
                }

                if (![MTLFXTemporalDenoisedScalerDescriptor supportsDevice:metalDevice])
                {
                    backend.probeNotes.push_back("no denoised upscaler on this device");
                    continue;
                }
                MTLFXTemporalDenoisedScalerDescriptor* descriptor = [MTLFXTemporalDenoisedScalerDescriptor new];
                descriptor.colorTextureFormat = MTLPixelFormatRGBA16Float;
                descriptor.depthTextureFormat = MTLPixelFormatR32Float;
                descriptor.motionTextureFormat = MTLPixelFormatRG16Float;
                descriptor.diffuseAlbedoTextureFormat = MTLPixelFormatRGBA16Float;
                descriptor.specularAlbedoTextureFormat = MTLPixelFormatRGBA16Float;
                descriptor.normalTextureFormat = MTLPixelFormatRGBA16Float;
                descriptor.roughnessTextureFormat = MTLPixelFormatR16Float;
                descriptor.outputTextureFormat = MTLPixelFormatRGBA16Float;
                descriptor.inputWidth = static_cast<NSUInteger>(inputWidth);
                descriptor.inputHeight = static_cast<NSUInteger>(inputHeight);
                descriptor.outputWidth = static_cast<NSUInteger>(request.width);
                descriptor.outputHeight = static_cast<NSUInteger>(request.height);
                descriptor.requiresSynchronousInitialization = YES;
                id<MTLFXTemporalDenoisedScaler> denoisedScaler =
                    [descriptor newTemporalDenoisedScalerWithDevice:metalDevice];
                if (denoisedScaler == nil)
                {
                    backend.probeNotes.push_back(std::string("no denoised upscaler from 1/") +
                                                 std::to_string(divisor));
                    continue;
                }
                backend.probeSizes[kProbeNames[denoisedIndex]] = {inputWidth, inputHeight, 0};
                auto input = [&](MTLPixelFormat format, MTLTextureUsage usage)
                {
                    return makeTexture(format, inputWidth, inputHeight, usage | readWrite);
                };
                denoisedScaler.colorTexture = input(MTLPixelFormatRGBA16Float, denoisedScaler.colorTextureUsage);
                denoisedScaler.depthTexture = input(MTLPixelFormatR32Float, denoisedScaler.depthTextureUsage);
                denoisedScaler.motionTexture = input(MTLPixelFormatRG16Float, denoisedScaler.motionTextureUsage);
                denoisedScaler.diffuseAlbedoTexture =
                    input(MTLPixelFormatRGBA16Float, denoisedScaler.diffuseAlbedoTextureUsage);
                denoisedScaler.specularAlbedoTexture =
                    input(MTLPixelFormatRGBA16Float, denoisedScaler.specularAlbedoTextureUsage);
                denoisedScaler.normalTexture = input(MTLPixelFormatRGBA16Float, denoisedScaler.normalTextureUsage);
                denoisedScaler.roughnessTexture = input(MTLPixelFormatR16Float, denoisedScaler.roughnessTextureUsage);
                denoisedScaler.outputTexture = makeTexture(MTLPixelFormatRGBA16Float, request.width, request.height,
                                                           denoisedScaler.outputTextureUsage | MTLTextureUsageShaderRead);
                denoisedScaler.worldToViewMatrix = matrix_identity_float4x4;
                denoisedScaler.viewToClipMatrix = matrix_identity_float4x4;
                denoisedScaler.motionVectorScaleX = -static_cast<float>(inputWidth);
                denoisedScaler.motionVectorScaleY = -static_cast<float>(inputHeight);
                denoisedScaler.depthReversed = NO;
                for (int run = 0; run < kProbeRuns; ++run)
                {
                    id<MTLCommandBuffer> probeBuffer = [queue commandBuffer];
                    denoisedScaler.shouldResetHistory = (run == 0);
                    [denoisedScaler encodeToCommandBuffer:probeBuffer];
                    commitProbe(probeBuffer, denoisedIndex, run, nil);
                }
            }
            if (probe->pending.fetch_sub(1) == 1)
            {
                probe->finished.fetch_add(1);
            }
        }

        if (timingSlot >= 0)
        {
            Backend::TimingSlot& slot = backend.timingSlots[timingSlot];
            slot.lastBuffer = request.isRealTime ? commandBuffer : lastCommandBuffer;
            slot.isRealTime = request.isRealTime;
            slot.swap = request.swap;
            slot.rows = request.isRealTime ? 0 : stillRows;
            slot.rowStart = request.rowStart;
            slot.picture = request.picture;
            slot.frame = backend.frameCounter;
            slot.takenSamples = takenSamples;
            ++backend.timedFrames;
        }

        // What nothing has drawn for a few frames goes.
        for (std::unordered_map<std::string, MeshEntry>::iterator entry = backend.meshes.begin();
             entry != backend.meshes.end();)
        {
            if (backend.frameCounter - entry->second.lastUsedFrame > kUnusedFramesBeforeRelease)
            {
                backend.Unresident({entry->second.structure, entry->second.vertices, entry->second.indices});
                entry = backend.meshes.erase(entry);
            }
            else
            {
                ++entry;
            }
        }
        for (std::unordered_map<std::string, TextureEntry>::iterator entry = backend.textures.begin();
             entry != backend.textures.end();)
        {
            if (backend.frameCounter - entry->second.lastUsedFrame > kUnusedFramesBeforeRelease)
            {
                backend.Unresident({entry->second.texture});
                entry = backend.textures.erase(entry);
            }
            else
            {
                ++entry;
            }
        }

        outColor = pair.colorName;
        outDepth = pair.depthName;
        outFront = hasSeeThrough ? pair.frontName : 0;
        outRealTime = pair.realTimeName;
        outAlbedo = wroteAlbedo ? pair.albedoName : 0;
        return true;
    }
}

double PathTracer::MillisecondsPerPixel(const Backend& backend)
{
    return backend.report->millisecondsPerPixel.load();
}

bool PathTracer::CanScale(Backend& backend, int tracedWidth, int tracedHeight, int targetWidth, int targetHeight)
{
    // Both asked for, so the albedo's is made beside the picture's, and the
    // controller steps only where both are: a step without its albedo's
    // would show the traced size's texture until it was made (M4c).
    bool picture = RayTracingScalerFor(*backend.device, tracedWidth, tracedHeight, targetWidth, targetHeight, 0) != nil;
    bool albedo = RayTracingScalerFor(*backend.device, tracedWidth, tracedHeight, targetWidth, targetHeight, 1) != nil;
    return picture && albedo;
}

std::vector<PathTracer::StageTimes> PathTracer::TakeStageTimes(Backend& backend)
{
    std::vector<StageTimes> taken;
    taken.swap(backend.stageTimes);
    return taken;
}

std::string PathTracer::TakeFailure(Backend& backend)
{
    backend.Retire();
    std::string failure = backend.untakenFailure;
    backend.untakenFailure.clear();
    return failure;
}

std::string PathTracer::FinishBackend(Backend& backend)
{
    backend.WaitForGpu();
    return TakeFailure(backend);
}

unsigned long long PathTracer::CommandBuffersCommitted(const Backend& backend)
{
    return backend.committed;
}

unsigned long long PathTracer::CommandBuffersRetired(const Backend& backend)
{
    return backend.retired;
}

unsigned long long PathTracer::IncompleteFrames(const Backend& backend)
{
    return backend.incompleteFrames;
}

bool PathTracer::HadStandIns(const Backend& backend)
{
    return backend.standIns > 0;
}

bool PathTracer::IsWaitingForStructures(const Backend& backend)
{
    return backend.isWaitingForStructures;
}

namespace
{
    // Commits a command buffer of the frame, which traced `tracedPixels`
    // pixels, keeps it in flight until the main thread sees it done, and
    // records what it cost when it is: its time, and the time a pixel took (a
    // running average, for the next band's size and the next cut). The
    // frame's last waits until it is scheduled: the GPU then runs it (and the
    // queue's earlier ones) before the GL work this frame sends after it. That
    // wait is skipped only to show that the stale-frame check catches it.
    void FinishFrame(PathTracer::Backend& backend, id<MTLCommandBuffer> commandBuffer, bool waitUntilScheduled,
                     size_t tracedPixels)
    {
        std::shared_ptr<FrameReport> report = backend.report;
        [commandBuffer addCompletedHandler:^(id<MTLCommandBuffer> finished)
        {
            report->completed.fetch_add(1);
            if (finished.status == MTLCommandBufferStatusError)
            {
                return;
            }
            double milliseconds = (finished.GPUEndTime - finished.GPUStartTime) * 1000.0;
            report->lastGpuMilliseconds.store(milliseconds);
            if (tracedPixels > 0)
            {
                double millisecondsPerPixel = milliseconds / static_cast<double>(tracedPixels);
                double before = report->millisecondsPerPixel.load();
                report->millisecondsPerPixel.store((before > 0.0) ? 0.5 * (before + millisecondsPerPixel)
                                                                  : millisecondsPerPixel);
            }
        }];
        [commandBuffer commit];
        if (waitUntilScheduled)
        {
            [commandBuffer waitUntilScheduled];
        }
        backend.inFlight.push_back(commandBuffer);
        ++backend.committed;
    }
}

nlohmann::json PathTracer::DescribeBackend(const Backend& backend)
{
    nlohmann::json described;
    described["gpuMs"] = backend.report->lastGpuMilliseconds.load();
    // What a whole sample of the picture costs, by what its pixels have cost
    // lately.
    described["msPerSample"] = backend.report->millisecondsPerPixel.load() * backend.width * backend.height;
    described["commandBuffersCompleted"] = backend.report->completed.load();
    described["commandBufferErrors"] = backend.errors;
    described["firstErrorCode"] = backend.firstErrorCode;
    described["surfaces"] = {backend.width, backend.height};
    described["meshStructures"] = backend.meshes.size();
    described["structuresBuilt"] = backend.structuresBuilt;
    described["pendingStructures"] = backend.pendingStructures;
    described["standIns"] = backend.standIns;
    described["standInsEver"] = backend.standInsEver;
    described["waitingForStructures"] = backend.isWaitingForStructures;
    described["textures"] = backend.textures.size();
    const StageTimes& stages = backend.lastStageTimes;
    described["stages"] = {{"frame", stages.frame},
                           {"realTime", stages.isRealTime},
                           {"structuresMs", stages.structures},
                           {"primaryMs", stages.primary},
                           {"traceMs", stages.trace},
                           {"denoiseMs", stages.denoise},
                           {"recombineMs", stages.recombine},
                           {"scalerMs", stages.scaler},
                           {"resolveMs", stages.resolve},
                           {"totalMs", stages.total}};
    described["traced"] = {backend.tracedWidth, backend.tracedHeight};
    described["historyResets"] = backend.historyResets;
    // What the tracer itself holds: the shared surfaces, the sums, the
    // structures and images, the real-time textures (the denoiser's own and
    // the upscalers' are not counted: Metal does not say); and all the
    // process has allocated on the device, GL's included.
    double bytes = 0.0;
    for (const SurfacePair& pair : backend.pairs)
    {
        for (IOSurfaceRef surface : {pair.colorSurface, pair.depthSurface, pair.frontSurface, pair.realTimeSurface})
        {
            if (surface != nullptr)
            {
                bytes += static_cast<double>(IOSurfaceGetAllocSize(surface));
            }
        }
    }
    for (id<MTLResource> resource : {static_cast<id<MTLResource>>(backend.accumulation),
                                     static_cast<id<MTLResource>>(backend.frontAccumulation),
                                     static_cast<id<MTLResource>>(backend.instanceStructure),
                                     static_cast<id<MTLResource>>(backend.instanceScratch),
                                     static_cast<id<MTLResource>>(backend.directLight),
                                     static_cast<id<MTLResource>>(backend.indirectLight),
                                     static_cast<id<MTLResource>>(backend.albedo),
                                     static_cast<id<MTLResource>>(backend.depthNormal[0]),
                                     static_cast<id<MTLResource>>(backend.depthNormal[1]),
                                     static_cast<id<MTLResource>>(backend.motion),
                                     static_cast<id<MTLResource>>(backend.scalerDepth),
                                     static_cast<id<MTLResource>>(backend.recombined),
                                     static_cast<id<MTLResource>>(backend.scalerOutput)})
    {
        if (resource != nil)
        {
            bytes += static_cast<double>(resource.allocatedSize);
        }
    }
    for (const std::pair<const std::string, MeshEntry>& entry : backend.meshes)
    {
        for (id<MTLResource> resource : {static_cast<id<MTLResource>>(entry.second.vertices),
                                         static_cast<id<MTLResource>>(entry.second.indices),
                                         static_cast<id<MTLResource>>(entry.second.structure)})
        {
            if (resource != nil)
            {
                bytes += static_cast<double>(resource.allocatedSize);
            }
        }
    }
    for (const std::pair<const std::string, TextureEntry>& entry : backend.textures)
    {
        if (entry.second.texture != nil)
        {
            bytes += static_cast<double>(entry.second.texture.allocatedSize);
        }
    }
    described["memoryMB"] = bytes / (1024.0 * 1024.0);
    described["deviceMemoryMB"] = static_cast<double>(backend.device->device.currentAllocatedSize) / (1024.0 * 1024.0);
    described["emitters"] = backend.lastEmitterCount;
    described["emitterTriangles"] = backend.lastEmitterTriangleCount;
    described["emittersLeftOut"] = backend.lastEmittersLeftOut;
    described["seeThrough"] = backend.lastSeeThroughCount;

    // The probe's last measurements (photoreal.md M0): each probe's least
    // run, its runs, its size, and for rays what they met and how many a
    // millisecond.
    const ProbeReport& probe = *backend.probe;
    nlohmann::json probed;
    probed["runs"] = probe.finished.load();
    probed["pending"] = probe.pending.load();
    probed["notes"] = backend.probeNotes;
    for (int probeIndex = 0; probeIndex < kProbeCount; ++probeIndex)
    {
        const char* name = kProbeNames[probeIndex];
        if (!backend.probeSizes.contains(name))
        {
            continue;
        }
        nlohmann::json entry;
        nlohmann::json runs = nlohmann::json::array();
        double least = -1.0;
        for (int run = 0; run < kProbeRuns; ++run)
        {
            double milliseconds = probe.milliseconds[probeIndex][run].load();
            runs.push_back(milliseconds);
            if (milliseconds >= 0.0 && (least < 0.0 || milliseconds < least))
            {
                least = milliseconds;
            }
        }
        std::vector<double> done;
        for (const nlohmann::json& milliseconds : runs)
        {
            if (milliseconds.get<double>() >= 0.0)
            {
                done.push_back(milliseconds.get<double>());
            }
        }
        std::sort(done.begin(), done.end());
        entry["ms"] = least;
        entry["medianMs"] = done.empty() ? -1.0 : done[done.size() / 2];
        entry["runsMs"] = runs;
        entry["size"] = {backend.probeSizes[name][0], backend.probeSizes[name][1]};
        double rays = backend.probeSizes[name][2].get<double>();
        if (rays > 0.0)
        {
            entry["met"] = probe.met[probeIndex].load();
            entry["rays"] = rays;
        }
        probed[name] = entry;
    }
    // A shadow or bounce ray's own cost is its probe's less the primary
    // probe's, whose ray it starts from, over the rays that had a hit to
    // start from.
    if (probed.contains("primaryRays") && probed["primaryRays"]["ms"].get<double>() > 0.0)
    {
        double primaryMs = probed["primaryRays"]["ms"].get<double>();
        double rays = probed["primaryRays"]["rays"].get<double>();
        probed["primaryRays"]["megaRaysPerSecond"] = rays / primaryMs / 1000.0;
        double started = static_cast<double>(probed["primaryRays"]["met"].get<unsigned int>());
        for (const char* name : {"shadowRays", "bounceRays"})
        {
            if (probed.contains(name) && probed[name]["ms"].get<double>() > primaryMs && started > 0.0)
            {
                probed[name]["megaRaysPerSecond"] = started / (probed[name]["ms"].get<double>() - primaryMs) / 1000.0;
            }
        }
    }
    described["probe"] = probed;
    return described;
}
