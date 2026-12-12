#include "Contexts/Game/GameRenderTarget.h"
#include "Contexts/Game/DepthRange.h"

#include "Contexts/Contexts.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/GLProgram.h"

#include <algorithm>
#include <string>

namespace
{
    // Four samples unless the quality asks for fewer (QualitySettings::samples):
    // the edge a Game view viewport shows at one pixel per point is where
    // stair-steps read worst, and four is what a GPU of the last ten years
    // resolves without noticing. Clamped to what the driver offers.
    int RequestedSamples()
    {
        int samples = Contexts::Get<WindowService>()->Display().quality.samples;
        return (samples == 1 || samples == 2) ? samples : 4;
    }

    const char* kUpscaleVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // The picture made larger (graphics-quality.md M2), in one pass, after
    // what FSR 1's two passes do and not their code: each pixel the picture
    // read through a Catmull-Rom curve, whose four texels a side keep an edge
    // sharp where a linear read across two softens it, held within the least
    // and the most of the texels round it, so the curve does not ring past an
    // edge; then sharpened by how far it stands from the mean of its four
    // neighbours a texel away, less where those already differ much, so a
    // soft gradient is sharpened and a hard edge is not driven past white.
    const char* kUpscaleFragmentShader = R"GLSL(#version 330 core
uniform sampler2D u_picture;
uniform vec2 u_sourceSize;
// The rectangle drawn into, in the framebuffer's pixels: x, y, width, height.
uniform vec4 u_destination;
// QualitySettings::sharpness, 0 to 1.
uniform float u_sharpness;
out vec4 Result;

vec3 Read(vec2 texel)
{
    return texture(u_picture, texel / u_sourceSize).rgb;
}

// Catmull-Rom over the four by four texels round `point` (in texels), in nine
// bilinear reads: the middle two of each row and column, whose weights share a
// sign, read as one between them.
vec3 CatmullRom(vec2 point)
{
    vec2 first = floor(point - 0.5) + 0.5;
    vec2 part = point - first;
    vec2 weight0 = part * (-0.5 + part * (1.0 - 0.5 * part));
    vec2 weight1 = 1.0 + part * part * (-2.5 + 1.5 * part);
    vec2 weight2 = part * (0.5 + part * (2.0 - 1.5 * part));
    vec2 weight3 = part * part * (-0.5 + 0.5 * part);
    vec2 middleWeight = weight1 + weight2;
    vec2 before = first - 1.0;
    vec2 middle = first + weight2 / middleWeight;
    vec2 after = first + 2.0;
    vec3 sum = vec3(0.0);
    sum += Read(vec2(before.x, before.y)) * weight0.x * weight0.y;
    sum += Read(vec2(middle.x, before.y)) * middleWeight.x * weight0.y;
    sum += Read(vec2(after.x, before.y)) * weight3.x * weight0.y;
    sum += Read(vec2(before.x, middle.y)) * weight0.x * middleWeight.y;
    sum += Read(vec2(middle.x, middle.y)) * middleWeight.x * middleWeight.y;
    sum += Read(vec2(after.x, middle.y)) * weight3.x * middleWeight.y;
    sum += Read(vec2(before.x, after.y)) * weight0.x * weight3.y;
    sum += Read(vec2(middle.x, after.y)) * middleWeight.x * weight3.y;
    sum += Read(vec2(after.x, after.y)) * weight3.x * weight3.y;
    return sum;
}

void main()
{
    vec2 place = (gl_FragCoord.xy - u_destination.xy) / u_destination.zw;
    vec2 point = place * u_sourceSize;
    vec3 curved = CatmullRom(point);

    // The texel the point is in and its four neighbours.
    vec2 nearest = floor(point) + 0.5;
    vec3 centre = Read(nearest);
    vec3 left = Read(nearest - vec2(1.0, 0.0));
    vec3 right = Read(nearest + vec2(1.0, 0.0));
    vec3 below = Read(nearest - vec2(0.0, 1.0));
    vec3 above = Read(nearest + vec2(0.0, 1.0));
    vec3 least = min(centre, min(min(left, right), min(below, above)));
    vec3 most = max(centre, max(max(left, right), max(below, above)));
    curved = clamp(curved, least, most);

    // How much room there is to sharpen in: none where the neighbourhood
    // already spans black to white.
    vec3 room = clamp(min(least, 1.0 - most) / max(most, vec3(1.0e-4)), 0.0, 1.0);
    vec3 amount = sqrt(room) * mix(0.0, 0.2, u_sharpness);
    vec3 around = (left + right + below + above) * 0.25;
    vec3 sharpened = curved + (curved - around) * amount * 4.0 / (1.0 + amount * 4.0);
    Result = vec4(clamp(sharpened, 0.0, 1.0), 1.0);
}
)GLSL";
}

bool GameRenderTarget::Build(int width, int height)
{
    Release();

    GLint maximumSamples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maximumSamples);
    requestedSamples = RequestedSamples();
    sampleCount = std::min(requestedSamples, (int)maximumSamples);

    glGenRenderbuffers(1, &multisampleColor);
    glBindRenderbuffer(GL_RENDERBUFFER, multisampleColor);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, sampleCount, GL_RGBA8, width, height);

    // 32-bit float depth, because the window's own depth buffer — which the 3D
    // pass drew into until this target existed — has 32 bits, and fewer would
    // bring z-fighting to surfaces that sat apart before.
    glGenRenderbuffers(1, &multisampleDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, multisampleDepth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, sampleCount, GL_DEPTH_COMPONENT32F, width, height);

    glGenFramebuffers(1, &multisampleFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, multisampleFramebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, multisampleColor);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, multisampleDepth);
    GLenum multisampleStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    GLint previousTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
    glGenTextures(1, &resolveColor);
    glBindTexture(GL_TEXTURE_2D, resolveColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));

    glGenFramebuffers(1, &resolveFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, resolveFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, resolveColor, 0);
    GLenum resolveStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);

    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, previousFramebuffer);

    if (multisampleStatus != GL_FRAMEBUFFER_COMPLETE || resolveStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        LogService::Log("[GameRenderTarget] ERROR: framebuffer incomplete at " + std::to_string(width) + "x" +
                        std::to_string(height) + " (multisampled status " + std::to_string(multisampleStatus) +
                        ", resolve status " + std::to_string(resolveStatus) + ")");
        Release();
        return false;
    }

    targetWidth = width;
    targetHeight = height;
    return true;
}

bool GameRenderTarget::Begin(int width, int height, const glm::vec4& clearColor)
{
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousFramebuffer);

    if (multisampleFramebuffer == 0 || width != targetWidth || height != targetHeight ||
        RequestedSamples() != requestedSamples)
    {
        // Said once, not on every resize: dragging the window's edge rebuilds
        // this every frame.
        bool isFirstBuild = (multisampleFramebuffer == 0);
        if (!Build(width, height))
        {
            return false;
        }
        if (isFirstBuild)
        {
            LogService::Log("[GameRenderTarget] Drawing games into a " + std::to_string(sampleCount) +
                            "x multisampled target, " + std::to_string(width) + "x" + std::to_string(height) +
                            " to start with.");
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, multisampleFramebuffer);
    glViewport(0, 0, targetWidth, targetHeight);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, targetWidth, targetHeight);

    // A clear honours the write masks, and a game's transparent pass is free to
    // have stopped writing depth on its way out: a masked clear clears nothing.
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    // The picture's depth range (DepthRange.h), until Present.
    DepthRange::UsePicture();
    glClearColor(clearColor.r, clearColor.g, clearColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    return true;
}

void GameRenderTarget::Present(int destinationX, int destinationY, int destinationWidth, int destinationHeight)
{
    // A blit is clipped by the scissor and masked by the colour mask like any
    // other write. The target's scissor would clip the copy to the target's
    // size at the window's origin, and a game may have masked colour writes.
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // The GL's own depth range again, for whatever draws into the window.
    DepthRange::UseStandard();

    glBindFramebuffer(GL_READ_FRAMEBUFFER, multisampleFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);

    bool isStretched = destinationWidth != targetWidth || destinationHeight != targetHeight;
    bool isEnlarged = destinationWidth > targetWidth || destinationHeight > targetHeight;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, resolveFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, previousFramebuffer);
    if (!isEnlarged || !DrawUpscaled(destinationX, destinationY, destinationWidth, destinationHeight))
    {
        glBlitFramebuffer(0, 0, targetWidth, targetHeight,
                          destinationX, destinationY, destinationX + destinationWidth, destinationY + destinationHeight,
                          GL_COLOR_BUFFER_BIT, isStretched ? GL_LINEAR : GL_NEAREST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, previousFramebuffer);
}

bool GameRenderTarget::DrawUpscaled(int destinationX, int destinationY, int destinationWidth, int destinationHeight)
{
    if (hasUpscaleFailed)
    {
        return false;
    }
    if (upscaleProgram == 0)
    {
        upscaleProgram = GLProgram::LinkProgram(kUpscaleVertexShader, kUpscaleFragmentShader, "GameRenderTarget/upscale");
        GLint linked = GL_FALSE;
        if (upscaleProgram != 0)
        {
            glGetProgramiv(upscaleProgram, GL_LINK_STATUS, &linked);
        }
        if (linked != GL_TRUE)
        {
            hasUpscaleFailed = true;
            LogService::Log("[GameRenderTarget] The upscale's program did not link; the picture is stretched linearly.");
            return false;
        }
        glGenVertexArrays(1, &upscaleVertexArray);
    }

    // What this changes, kept to be put back.
    GLint previousProgram = 0;
    GLint previousVertexArray = 0;
    GLint previousActiveTexture = GL_TEXTURE0;
    GLint previousTexture = 0;
    GLint previousViewport[4] = {0, 0, 0, 0};
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVertexArray);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
    glGetIntegerv(GL_VIEWPORT, previousViewport);

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glViewport(destinationX, destinationY, destinationWidth, destinationHeight);
    glUseProgram(upscaleProgram);
    glBindTexture(GL_TEXTURE_2D, resolveColor);
    glUniform1i(glGetUniformLocation(upscaleProgram, "u_picture"), 0);
    glUniform2f(glGetUniformLocation(upscaleProgram, "u_sourceSize"), static_cast<float>(targetWidth),
                static_cast<float>(targetHeight));
    glUniform4f(glGetUniformLocation(upscaleProgram, "u_destination"), static_cast<float>(destinationX),
                static_cast<float>(destinationY), static_cast<float>(destinationWidth),
                static_cast<float>(destinationHeight));
    float sharpness = Contexts::Get<WindowService>()->Display().quality.sharpness;
    glUniform1f(glGetUniformLocation(upscaleProgram, "u_sharpness"), std::clamp(sharpness, 0.0f, 1.0f));
    glBindVertexArray(upscaleVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(static_cast<GLuint>(previousVertexArray));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
    glActiveTexture(static_cast<GLenum>(previousActiveTexture));
    glUseProgram(static_cast<GLuint>(previousProgram));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);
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
    return true;
}

bool GameRenderTarget::ReadPresented(std::vector<unsigned char>& outRgb, int& outWidth, int& outHeight) const
{
    if (resolveFramebuffer == 0 || targetWidth <= 0 || targetHeight <= 0)
    {
        return false;
    }

    GLint previousReadFramebuffer = 0;
    GLint previousPackAlignment = 4;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousReadFramebuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previousPackAlignment);

    outWidth = targetWidth;
    outHeight = targetHeight;
    outRgb.resize(static_cast<size_t>(targetWidth) * targetHeight * 3);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, resolveFramebuffer);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, targetWidth, targetHeight, GL_RGB, GL_UNSIGNED_BYTE, outRgb.data());

    glPixelStorei(GL_PACK_ALIGNMENT, previousPackAlignment);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousReadFramebuffer));
    return true;
}

void GameRenderTarget::DrawIntoResolved(const std::function<void()>& draw)
{
    if (resolveFramebuffer == 0)
    {
        return;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolveFramebuffer);
    draw();
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
}

void GameRenderTarget::CopyResolved(int destinationX, int destinationY) const
{
    GLint drawFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, resolveFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight,
                      destinationX, destinationY, destinationX + targetWidth, destinationY + targetHeight,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
}

void GameRenderTarget::Release()
{
    if (multisampleFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &multisampleFramebuffer);
    }
    if (resolveFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &resolveFramebuffer);
    }

    GLuint renderbuffers[] = {multisampleColor, multisampleDepth};
    for (GLuint renderbuffer : renderbuffers)
    {
        if (renderbuffer != 0)
        {
            glDeleteRenderbuffers(1, &renderbuffer);
        }
    }
    if (resolveColor != 0)
    {
        glDeleteTextures(1, &resolveColor);
    }

    multisampleFramebuffer = 0;
    multisampleColor = 0;
    multisampleDepth = 0;
    resolveFramebuffer = 0;
    resolveColor = 0;
    targetWidth = 0;
    targetHeight = 0;
}
