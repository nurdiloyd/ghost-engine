#include "Contexts/Game/FrameInterpolation.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/GameRenderTarget.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/RayTracingServiceMetal.h"
#include "Infrastructure/GLProgram.h"
#include "Plugins/stb_image_write.h"
#import <IOSurface/IOSurface.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/CGLIOSurface.h>
#import <MetalFX/MetalFX.h>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

namespace
{
    // The surfaces' pixel formats, as IOSurface names them: four halves, one
    // float. (GL binds no surface of two halves, so the motion is written in
    // four and packed into two by Metal: kPackShader.)
    constexpr uint32_t kRgbaHalfFormat = 'RGhA';
    constexpr uint32_t kOneFloatFormat = 'L00f';

    const char* kPackShader = R"METAL(
#include <metal_stdlib>
using namespace metal;
kernel void packMotion(texture2d<half, access::read> source [[texture(0)]],
                       texture2d<half, access::write> target [[texture(1)]],
                       uint2 position [[thread_position_in_grid]])
{
    if (position.x >= target.get_width() || position.y >= target.get_height())
    {
        return;
    }
    target.write(source.read(position), position);
}
)METAL";
    // The waits Describe takes its medians of.
    constexpr size_t kKeptWaits = 120;

    const char* kFullTargetVertexShader = R"GLSL(
#version 330 core
void main()
{
    vec2 corners[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // Each pixel's depth, as MetalFX takes it, and where the point it shows
    // stood in the picture before, from the two frames' cameras: the motion
    // that carries the pixel back to it, in pixels.
    const char* kMotionShader = R"GLSL(
#version 330 core
uniform sampler2D u_depth;
uniform mat4 u_inverseViewProjection;
uniform mat4 u_previousViewProjection;
uniform vec2 u_size;
layout(location = 0) out float Depth;
layout(location = 1) out vec4 Motion;
void main()
{
    float depth = texelFetch(u_depth, ivec2(gl_FragCoord.xy), 0).r;
    vec2 ndc = gl_FragCoord.xy / u_size * 2.0 - 1.0;
    vec4 point = u_inverseViewProjection * vec4(ndc, depth * 2.0 - 1.0, 1.0);
    vec4 before = u_previousViewProjection * vec4(point.xyz / point.w, 1.0);
    vec2 beforePixel = (before.xy / before.w * 0.5 + 0.5) * u_size;
    Depth = depth;
    Motion = vec4((before.w > 0.0) ? beforePixel - gl_FragCoord.xy : vec2(0.0), 0.0, 1.0);
}
)GLSL";

    IOSurfaceRef MakeSurface(int width, int height, int bytesPerElement, uint32_t pixelFormat)
    {
        NSDictionary* properties = @{(id)kIOSurfaceWidth: @(width),
                                     (id)kIOSurfaceHeight: @(height),
                                     (id)kIOSurfaceBytesPerElement: @(bytesPerElement),
                                     (id)kIOSurfacePixelFormat: @(pixelFormat)};
        return IOSurfaceCreate((__bridge CFDictionaryRef)properties);
    }

    // The surface as a GL rectangle texture, and a framebuffer that draws into
    // it as its first colour attachment.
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
            LogService::Log(std::string("[FrameInterpolation] GL could not bind a shared surface: ") +
                            CGLErrorString(error));
            return 0;
        }
        return name;
    }

    id<MTLTexture> MakeMetalTexture(id<MTLDevice> device, IOSurfaceRef surface, MTLPixelFormat format, int width,
                                    int height, MTLTextureUsage usage)
    {
        MTLTextureDescriptor* descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                              width:width
                                                                                             height:height
                                                                                          mipmapped:NO];
        descriptor.usage = usage | MTLTextureUsageShaderRead;
        return [device newTextureWithDescriptor:descriptor iosurface:surface plane:0];
    }

    float HalfToFloat(uint16_t half)
    {
        uint32_t sign = (half >> 15) & 1u;
        uint32_t exponent = (half >> 10) & 0x1fu;
        uint32_t mantissa = half & 0x3ffu;
        float value = 0.0f;
        if (exponent == 0)
        {
            value = std::ldexp(static_cast<float>(mantissa), -24);
        }
        else if (exponent == 31)
        {
            value = (mantissa == 0) ? INFINITY : NAN;
        }
        else
        {
            value = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
        }
        return (sign != 0) ? -value : value;
    }

    // A surface of four halves as a PNG, its top row first: the values are
    // the picture's as the window shows them, already encoded.
    bool WriteSurface(IOSurfaceRef surface, int width, int height, const std::string& path)
    {
        IOSurfaceLock(surface, kIOSurfaceLockReadOnly, nullptr);
        const unsigned char* base = static_cast<const unsigned char*>(IOSurfaceGetBaseAddress(surface));
        size_t bytesPerRow = IOSurfaceGetBytesPerRow(surface);
        std::vector<unsigned char> pixels(static_cast<size_t>(width) * height * 3);
        for (int row = 0; row < height; ++row)
        {
            // Rows are bottom-up in the surface, as GL keeps them.
            const uint16_t* source = reinterpret_cast<const uint16_t*>(base + bytesPerRow * (height - 1 - row));
            for (int column = 0; column < width; ++column)
            {
                for (int channel = 0; channel < 3; ++channel)
                {
                    float value = std::clamp(HalfToFloat(source[column * 4 + channel]), 0.0f, 1.0f);
                    pixels[(static_cast<size_t>(row) * width + column) * 3 + channel] =
                        static_cast<unsigned char>(std::lround(value * 255.0f));
                }
            }
        }
        IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, nullptr);
        return stbi_write_png(path.c_str(), width, height, 3, pixels.data(), width * 3) != 0;
    }

    double Median(std::deque<double> values)
    {
        if (values.empty())
        {
            return 0.0;
        }
        std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
        return values[values.size() / 2];
    }

    void Keep(std::deque<double>& values, double value)
    {
        values.push_back(value);
        if (values.size() > kKeptWaits)
        {
            values.pop_front();
        }
    }
}

struct FrameInterpolation::Backend
{
    bool hasAsked = false;
    bool isSupported = false;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;

    int width = 0;
    int height = 0;
    // The two pictures, this one and the one before, by turns.
    IOSurfaceRef colorSurfaces[2] = {nullptr, nullptr};
    IOSurfaceRef depthSurface = nullptr;
    IOSurfaceRef motionSurface = nullptr;
    IOSurfaceRef outputSurface = nullptr;
    GLuint colorNames[2] = {0, 0};
    GLuint depthName = 0;
    GLuint motionName = 0;
    GLuint outputName = 0;
    GLuint colorFramebuffers[2] = {0, 0};
    GLuint depthMotionFramebuffer = 0;
    GLuint outputFramebuffer = 0;
    // The target's depth, one sample a pixel, which the motion pass reads.
    GLuint resolvedDepth = 0;
    GLuint resolvedDepthFramebuffer = 0;
    GLuint program = 0;
    GLint locInverseViewProjection = -1;
    GLint locPreviousViewProjection = -1;
    GLint locSize = -1;
    GLuint vertexArray = 0;
    id<MTLTexture> colorTextures[2] = {nil, nil};
    id<MTLTexture> depthTexture = nil;
    id<MTLTexture> motionWritten = nil;
    id<MTLTexture> motionTexture = nil;
    id<MTLTexture> outputTexture = nil;
    id<MTLFXFrameInterpolator> interpolator = nil;
    id<MTLComputePipelineState> pack = nil;
    // A size the pictures could not be made at, not tried again.
    int failedWidth = 0;
    int failedHeight = 0;

    int current = 0;
    bool hasPrevious = false;
    bool isHistoryFresh = true;
    glm::mat4 previousViewProjection = glm::mat4(1.0f);

    unsigned long long made = 0;
    std::deque<double> glWaits;
    std::deque<double> metalWaits;
    std::deque<double> heldWaits;
    std::string captureDirectory;

    bool EnsureSupport()
    {
        if (hasAsked)
        {
            return isSupported;
        }
        hasAsked = true;
        RayTracingService::Device* shared = Contexts::Get<RayTracingService>()->GetDevice();
        if (shared == nullptr || shared->device == nil || shared->queue == nil)
        {
            LogService::Log("[FrameInterpolation] No Metal device: the game is shown as it draws.");
            return false;
        }
        if (![MTLFXFrameInterpolatorDescriptor supportsDevice:shared->device])
        {
            LogService::Log("[FrameInterpolation] This GPU has no MetalFX frame interpolation: the game is shown as "
                            "it draws.");
            return false;
        }
        device = shared->device;
        queue = shared->queue;
        NSError* error = nil;
        id<MTLLibrary> library = [device newLibraryWithSource:@(kPackShader) options:nil error:&error];
        id<MTLFunction> function = [library newFunctionWithName:@"packMotion"];
        pack = (function != nil) ? [device newComputePipelineStateWithFunction:function error:&error] : nil;
        if (pack == nil)
        {
            LogService::Log("[FrameInterpolation] The motion's packing did not compile: the game is shown as it "
                            "draws.");
            return false;
        }
        program = GLProgram::LinkProgram(kFullTargetVertexShader, kMotionShader, "FrameInterpolation/motion");
        locInverseViewProjection = glGetUniformLocation(program, "u_inverseViewProjection");
        locPreviousViewProjection = glGetUniformLocation(program, "u_previousViewProjection");
        locSize = glGetUniformLocation(program, "u_size");
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "u_depth"), 0);
        glUseProgram(0);
        glGenVertexArrays(1, &vertexArray);
        isSupported = program != 0;
        return isSupported;
    }

    void ReleaseSurfaces()
    {
        for (GLuint* framebuffer : {&colorFramebuffers[0], &colorFramebuffers[1], &depthMotionFramebuffer,
                                    &outputFramebuffer, &resolvedDepthFramebuffer})
        {
            if (*framebuffer != 0)
            {
                glDeleteFramebuffers(1, framebuffer);
                *framebuffer = 0;
            }
        }
        for (GLuint* texture : {&colorNames[0], &colorNames[1], &depthName, &motionName, &outputName, &resolvedDepth})
        {
            if (*texture != 0)
            {
                glDeleteTextures(1, texture);
                *texture = 0;
            }
        }
        colorTextures[0] = nil;
        colorTextures[1] = nil;
        depthTexture = nil;
        motionWritten = nil;
        motionTexture = nil;
        outputTexture = nil;
        interpolator = nil;
        for (IOSurfaceRef* surface : {&colorSurfaces[0], &colorSurfaces[1], &depthSurface, &motionSurface,
                                      &outputSurface})
        {
            if (*surface != nullptr)
            {
                CFRelease(*surface);
                *surface = nullptr;
            }
        }
        width = 0;
        height = 0;
        hasPrevious = false;
    }

    bool Build(int newWidth, int newHeight)
    {
        ReleaseSurfaces();
        MTLFXFrameInterpolatorDescriptor* descriptor = [[MTLFXFrameInterpolatorDescriptor alloc] init];
        descriptor.colorTextureFormat = MTLPixelFormatRGBA16Float;
        descriptor.outputTextureFormat = MTLPixelFormatRGBA16Float;
        descriptor.depthTextureFormat = MTLPixelFormatR32Float;
        descriptor.motionTextureFormat = MTLPixelFormatRG16Float;
        descriptor.inputWidth = static_cast<NSUInteger>(newWidth);
        descriptor.inputHeight = static_cast<NSUInteger>(newHeight);
        descriptor.outputWidth = static_cast<NSUInteger>(newWidth);
        descriptor.outputHeight = static_cast<NSUInteger>(newHeight);
        interpolator = [descriptor newFrameInterpolatorWithDevice:device];
        if (interpolator == nil)
        {
            LogService::Log("[FrameInterpolation] MetalFX made no frame interpolator at " + std::to_string(newWidth) +
                            "x" + std::to_string(newHeight) + ".");
            failedWidth = newWidth;
            failedHeight = newHeight;
            return false;
        }

        for (int index = 0; index < 2; ++index)
        {
            colorSurfaces[index] = MakeSurface(newWidth, newHeight, 8, kRgbaHalfFormat);
            colorNames[index] = MakeGlTexture(colorSurfaces[index], GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, newWidth,
                                              newHeight);
            colorTextures[index] = MakeMetalTexture(device, colorSurfaces[index], MTLPixelFormatRGBA16Float, newWidth,
                                                    newHeight, interpolator.colorTextureUsage);
        }
        depthSurface = MakeSurface(newWidth, newHeight, 4, kOneFloatFormat);
        depthName = MakeGlTexture(depthSurface, GL_R32F, GL_RED, GL_FLOAT, newWidth, newHeight);
        depthTexture = MakeMetalTexture(device, depthSurface, MTLPixelFormatR32Float, newWidth, newHeight,
                                        interpolator.depthTextureUsage);
        motionSurface = MakeSurface(newWidth, newHeight, 8, kRgbaHalfFormat);
        motionName = MakeGlTexture(motionSurface, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, newWidth, newHeight);
        motionWritten = MakeMetalTexture(device, motionSurface, MTLPixelFormatRGBA16Float, newWidth, newHeight,
                                         MTLTextureUsageShaderRead);
        MTLTextureDescriptor* motionDescriptor =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Float
                                                               width:static_cast<NSUInteger>(newWidth)
                                                              height:static_cast<NSUInteger>(newHeight)
                                                           mipmapped:NO];
        motionDescriptor.usage = interpolator.motionTextureUsage | MTLTextureUsageShaderWrite;
        motionDescriptor.storageMode = MTLStorageModePrivate;
        motionTexture = [device newTextureWithDescriptor:motionDescriptor];
        outputSurface = MakeSurface(newWidth, newHeight, 8, kRgbaHalfFormat);
        outputName = MakeGlTexture(outputSurface, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, newWidth, newHeight);
        outputTexture = MakeMetalTexture(device, outputSurface, MTLPixelFormatRGBA16Float, newWidth, newHeight,
                                         interpolator.outputTextureUsage);

        GLint previousFramebuffer = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
        bool isComplete = true;
        auto attach = [&](GLuint& framebuffer, std::initializer_list<GLuint> textures)
        {
            glGenFramebuffers(1, &framebuffer);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            GLenum attachment = GL_COLOR_ATTACHMENT0;
            std::vector<GLenum> drawBuffers;
            for (GLuint texture : textures)
            {
                glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_RECTANGLE, texture, 0);
                drawBuffers.push_back(attachment);
                ++attachment;
            }
            glDrawBuffers(static_cast<GLsizei>(drawBuffers.size()), drawBuffers.data());
            isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        };
        attach(colorFramebuffers[0], {colorNames[0]});
        attach(colorFramebuffers[1], {colorNames[1]});
        attach(depthMotionFramebuffer, {depthName, motionName});
        attach(outputFramebuffer, {outputName});

        glGenTextures(1, &resolvedDepth);
        glBindTexture(GL_TEXTURE_2D, resolvedDepth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, newWidth, newHeight, 0, GL_DEPTH_COMPONENT, GL_FLOAT,
                     nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &resolvedDepthFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, resolvedDepthFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, resolvedDepth, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));

        bool isMade = isComplete && colorNames[0] != 0 && colorNames[1] != 0 && depthName != 0 && motionName != 0 &&
                      outputName != 0 && colorTextures[0] != nil && colorTextures[1] != nil && depthTexture != nil &&
                      motionWritten != nil && motionTexture != nil && outputTexture != nil;
        if (!isMade)
        {
            LogService::Log("[FrameInterpolation] The shared pictures could not be made at " +
                            std::to_string(newWidth) + "x" + std::to_string(newHeight) + ".");
            ReleaseSurfaces();
            failedWidth = newWidth;
            failedHeight = newHeight;
            return false;
        }
        width = newWidth;
        height = newHeight;
        isHistoryFresh = true;
        LogService::Log("[FrameInterpolation] Making frames between at " + std::to_string(width) + "x" +
                        std::to_string(height) + ".");
        return true;
    }
};

FrameInterpolation::FrameInterpolation() : backend(std::make_unique<Backend>())
{
}

FrameInterpolation::~FrameInterpolation() = default;

bool FrameInterpolation::TakeFrame(const GameRenderTarget& target, const glm::mat4& view, const glm::mat4& projection,
                                   double seconds)
{
    Backend& state = *backend;
    if (!state.EnsureSupport() || target.Width() <= 0 || target.Height() <= 0)
    {
        return false;
    }
    if (target.Width() == state.failedWidth && target.Height() == state.failedHeight)
    {
        return false;
    }
    if ((target.Width() != state.width || target.Height() != state.height) &&
        !state.Build(target.Width(), target.Height()))
    {
        return false;
    }

    // What this changes, to put back.
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    GLint program = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);

    // This picture into its surface, and its depth out of the samples.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target.ResolvedFramebuffer());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, state.colorFramebuffers[state.current]);
    glBlitFramebuffer(0, 0, state.width, state.height, 0, 0, state.width, state.height, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target.MultisampleFramebuffer());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, state.resolvedDepthFramebuffer);
    glBlitFramebuffer(0, 0, state.width, state.height, 0, 0, state.width, state.height, GL_DEPTH_BUFFER_BIT,
                      GL_NEAREST);

    // Its depth and motion, against the camera before (its own the first
    // time, which moves nothing).
    glm::mat4 viewProjection = projection * view;
    glm::mat4 previous = state.hasPrevious ? state.previousViewProjection : viewProjection;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, state.depthMotionFramebuffer);
    glViewport(0, 0, state.width, state.height);
    glUseProgram(state.program);
    glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
    glUniformMatrix4fv(state.locInverseViewProjection, 1, GL_FALSE, glm::value_ptr(inverseViewProjection));
    glUniformMatrix4fv(state.locPreviousViewProjection, 1, GL_FALSE, glm::value_ptr(previous));
    glUniform2f(state.locSize, static_cast<float>(state.width), static_cast<float>(state.height));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, state.resolvedDepth);
    glBindVertexArray(state.vertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glUseProgram(static_cast<GLuint>(program));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }

    bool hadPrevious = state.hasPrevious;
    state.previousViewProjection = viewProjection;
    state.hasPrevious = true;
    if (!hadPrevious)
    {
        state.current ^= 1;
        return false;
    }

    // GL done with the surfaces before Metal reads them.
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    glFinish();
    std::chrono::steady_clock::time_point glDone = std::chrono::steady_clock::now();

    // The camera, as MetalFX takes it: GL's perspective, read back.
    float nearPlane = projection[3][2] / (projection[2][2] - 1.0f);
    float farPlane = projection[3][2] / (projection[2][2] + 1.0f);
    float fieldOfView = glm::degrees(2.0f * std::atan(1.0f / projection[1][1]));
    float aspectRatio = projection[1][1] / projection[0][0];

    id<MTLFXFrameInterpolator> interpolator = state.interpolator;
    interpolator.colorTexture = state.colorTextures[state.current];
    interpolator.prevColorTexture = state.colorTextures[state.current ^ 1];
    interpolator.depthTexture = state.depthTexture;
    interpolator.motionTexture = state.motionTexture;
    interpolator.outputTexture = state.outputTexture;
    interpolator.motionVectorScaleX = 1.0f;
    interpolator.motionVectorScaleY = 1.0f;
    interpolator.deltaTime = static_cast<float>(seconds);
    interpolator.nearPlane = nearPlane;
    interpolator.farPlane = farPlane;
    interpolator.fieldOfView = fieldOfView;
    interpolator.aspectRatio = aspectRatio;
    interpolator.jitterOffsetX = 0.0f;
    interpolator.jitterOffsetY = 0.0f;
    interpolator.depthReversed = NO;
    interpolator.shouldResetHistory = state.isHistoryFresh;
    id<MTLCommandBuffer> commandBuffer = [state.queue commandBuffer];
    id<MTLComputeCommandEncoder> packing = [commandBuffer computeCommandEncoder];
    [packing setComputePipelineState:state.pack];
    [packing setTexture:state.motionWritten atIndex:0];
    [packing setTexture:state.motionTexture atIndex:1];
    NSUInteger side = 16;
    [packing dispatchThreads:MTLSizeMake(static_cast<NSUInteger>(state.width), static_cast<NSUInteger>(state.height), 1)
        threadsPerThreadgroup:MTLSizeMake(side, side, 1)];
    [packing endEncoding];
    [interpolator encodeToCommandBuffer:commandBuffer];
    [commandBuffer commit];
    [commandBuffer waitUntilCompleted];
    std::chrono::steady_clock::time_point metalDone = std::chrono::steady_clock::now();
    state.isHistoryFresh = false;
    if (commandBuffer.status == MTLCommandBufferStatusError)
    {
        LogService::Log("[FrameInterpolation] MetalFX's frame failed; the game is shown as it draws.");
        state.current ^= 1;
        return false;
    }

    Keep(state.glWaits, std::chrono::duration<double, std::milli>(glDone - started).count());
    Keep(state.metalWaits, std::chrono::duration<double, std::milli>(metalDone - glDone).count());
    ++state.made;

    if (!state.captureDirectory.empty())
    {
        std::string directory = state.captureDirectory;
        state.captureDirectory.clear();
        bool wrote = WriteSurface(state.colorSurfaces[state.current ^ 1], state.width, state.height,
                                  directory + "/before.png") &&
                     WriteSurface(state.outputSurface, state.width, state.height, directory + "/between.png") &&
                     WriteSurface(state.colorSurfaces[state.current], state.width, state.height,
                                  directory + "/after.png");
        LogService::Log(std::string("[FrameInterpolation] ") + (wrote ? "Wrote" : "Could not write") +
                        " before, between and after into " + directory + ".");
    }
    state.current ^= 1;
    return true;
}

void FrameInterpolation::PresentBetween(int destinationX, int destinationY)
{
    Backend& state = *backend;
    if (state.outputFramebuffer == 0)
    {
        return;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, state.outputFramebuffer);
    glBlitFramebuffer(0, 0, state.width, state.height, destinationX, destinationY, destinationX + state.width,
                      destinationY + state.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
}

void FrameInterpolation::Reset()
{
    backend->hasPrevious = false;
    backend->isHistoryFresh = true;
}

void FrameInterpolation::Release()
{
    Backend& state = *backend;
    state.ReleaseSurfaces();
    if (state.program != 0)
    {
        glDeleteProgram(state.program);
        state.program = 0;
    }
    if (state.vertexArray != 0)
    {
        glDeleteVertexArrays(1, &state.vertexArray);
        state.vertexArray = 0;
    }
    state.hasAsked = false;
    state.isSupported = false;
}

void FrameInterpolation::NoteHeldMilliseconds(double milliseconds)
{
    Keep(backend->heldWaits, milliseconds);
}

nlohmann::json FrameInterpolation::Describe() const
{
    const Backend& state = *backend;
    return {{"available", state.isSupported},
            {"width", state.width},
            {"height", state.height},
            {"framesMade", state.made},
            {"glWaitMsMedian", Median(state.glWaits)},
            {"metalFxMsMedian", Median(state.metalWaits)},
            {"heldMsMedian", Median(state.heldWaits)}};
}

bool FrameInterpolation::CaptureNext(const std::string& directory)
{
    if (!backend->EnsureSupport())
    {
        return false;
    }
    backend->captureDirectory = directory;
    return true;
}
