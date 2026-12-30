#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

// The lines round objects a game points out (OutlineComponent,
// SceneService::WriteOutline), over the finished picture of the Game view and
// under its UI layer: after the curve, the bloom and the grain, so a line is
// the colour it was asked in by day and by night, and as wide near the camera
// as far from it.
//
// Each object by itself, in the part of the picture it takes: what is seen of
// its mesh drawn as a mask, four samples a pixel, against the frame's depth;
// for each pixel the nearest of the mask along its row, and then of those the
// nearest along its column, which is its distance from the shape, whole round
// every corner and to a share of a pixel, by how much of the nearest pixel
// the shape covers; and the line, with a dark edge beyond it, by that
// distance. What stands well in front of the object (a tool in the player's
// hands) hides the line as it hides the object, and the ground it stands in,
// which is only just in front of its foot, does not.
namespace
{
    constexpr int kOutlineMaskUnit = 0;
    constexpr int kOutlineNearestUnit = 1;
    constexpr int kOutlineDepthUnit = 2;
    // The samples of a pixel the mask is drawn in.
    constexpr GLsizei kMaskSamples = 4;
    // The widest a line and its edge are together, in pixels.
    constexpr int kMostRadius = 32;
    // The mask's textures are made this many pixels larger at a time, so an
    // object walked up to does not make them again every frame.
    constexpr int kSizeStep = 256;

    // After the version line and WorldBendGlsl.
    const char* kMaskVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
uniform mat4 u_mvp;
uniform mat4 u_model;
void main()
{
    gl_Position = BendClip(u_mvp * vec4(aPos, 1.0), (u_model * vec4(aPos, 1.0)).xz);
}
)GLSL";

    const char* kMaskFragmentShader = R"GLSL(#version 330 core
uniform sampler2D u_depth;
// The projection's [2][2] and [3][2], which carry a depth back to metres.
uniform vec2 u_depthTerms;
// The picture's depth range (DepthRange.h).
uniform float u_depthScale;
// Where the mask's own first pixel is in the picture.
uniform ivec2 u_origin;
out vec4 Seen;

float MetresOf(float stored)
{
    return u_depthTerms.y / (stored * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

void main()
{
    float own = MetresOf(gl_FragCoord.z);
    float there = MetresOf(texelFetch(u_depth, ivec2(gl_FragCoord.xy) + u_origin, 0).r);
    // The frame's depth is one sample's of a pixel and this one's its
    // middle's: they part by as much as the surface climbs across a pixel.
    if (own > there + 0.02 + 0.004 * own + 1.5 * fwidth(own))
    {
        discard;
    }
    Seen = vec4(1.0);
}
)GLSL";

    const char* kFullVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // Along the row: how many pixels off the nearest of the mask is, and how
    // much of that pixel it covers; nothing covered where there is none.
    const char* kNearestFragmentShader = R"GLSL(#version 330 core
uniform sampler2D u_mask;
uniform ivec2 u_size;
uniform int u_radius;
out vec4 Nearest;
void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float nearest = 1.0e6;
    vec2 found = vec2(1.0, 0.0);
    for (int aside = -u_radius; aside <= u_radius; ++aside)
    {
        int column = pixel.x + aside;
        if (column < 0 || column >= u_size.x)
        {
            continue;
        }
        float covered = texelFetch(u_mask, ivec2(column, pixel.y), 0).r;
        float away = abs(float(aside)) - covered;
        if (covered > 0.0 && away < nearest)
        {
            nearest = away;
            found = vec2(abs(float(aside)) / 255.0, covered);
        }
    }
    Nearest = vec4(found, 0.0, 1.0);
}
)GLSL";

    const char* kLineFragmentShader = R"GLSL(#version 330 core
uniform sampler2D u_mask;
uniform sampler2D u_nearest;
uniform sampler2D u_depth;
uniform vec2 u_depthTerms;
uniform float u_depthScale;
uniform ivec2 u_origin;
uniform ivec2 u_size;
uniform int u_radius;
// The line's width and its dark edge's beyond it, in pixels.
uniform float u_linePixels;
uniform float u_edgePixels;
uniform vec3 u_color;
uniform vec3 u_edgeColor;
uniform float u_edgeOpacity;
uniform float u_fillOpacity;
uniform float u_opacity;
// How far off the nearest of the object is, and how much nearer than that a
// thing in front hides the line from.
uniform float u_objectMetres;
uniform float u_inFrontMetres;
out vec4 Color;

float MetresOf(float stored)
{
    return u_depthTerms.y / (stored * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy) - u_origin;
    // From the shape's edge, in pixels: under -0.5 wholly inside it.
    float off = 1.0e6;
    for (int aside = -u_radius; aside <= u_radius; ++aside)
    {
        int row = pixel.y + aside;
        if (row < 0 || row >= u_size.y)
        {
            continue;
        }
        vec2 nearest = texelFetch(u_nearest, ivec2(pixel.x, row), 0).rg;
        if (nearest.g > 0.0)
        {
            off = min(off, length(vec2(nearest.r * 255.0, float(aside))) + 0.5 - nearest.g);
        }
    }
    float outside = clamp(off + 0.5, 0.0, 1.0);
    float line = outside * clamp(u_linePixels - off + 0.5, 0.0, 1.0);
    float edge = 0.0;
    if (u_edgePixels > 0.0)
    {
        edge = outside * u_edgeOpacity * (1.0 - smoothstep(u_linePixels - 0.5, u_linePixels + u_edgePixels, off));
    }
    float fill = u_fillOpacity * texelFetch(u_mask, pixel, 0).r;
    // The line over its edge over the object's own colour.
    float under = edge + fill * (1.0 - edge);
    vec3 color = u_edgeColor * edge + u_color * fill * (1.0 - edge);
    float alpha = line + under * (1.0 - line);
    if (alpha <= 0.002)
    {
        discard;
    }
    color = u_color * line + color * (1.0 - line);
    float there = MetresOf(texelFetch(u_depth, ivec2(gl_FragCoord.xy), 0).r);
    float shown = u_opacity * (1.0 - smoothstep(0.7, 1.3, (u_objectMetres - there) / u_inFrontMetres));
    Color = vec4(color, alpha) * shown;
}
)GLSL";

    // Where the object's box falls on the picture, in pixels, grown by the
    // line's reach, and how far off its nearest corner is; the whole picture
    // where some of it is behind the eye. False for one that falls outside.
    // `lowered` is what the world's bend takes off its place on it (WorldBend.h).
    bool PlaceOnPicture(const glm::mat4& modelViewProjection, const glm::vec4& lowered, const glm::vec3& boxMinimum, const glm::vec3& boxMaximum,
                        int targetWidth, int targetHeight, int grown, glm::ivec2& outOrigin, glm::ivec2& outSize,
                        float& outMetres)
    {
        constexpr float kLeastMetres = 0.05f;
        glm::vec2 lowest(1.0e9f);
        glm::vec2 highest(-1.0e9f);
        outMetres = 1.0e9f;
        bool isWhole = false;
        for (int corner = 0; corner < 8; ++corner)
        {
            const glm::vec3 at((corner & 1) ? boxMaximum.x : boxMinimum.x, (corner & 2) ? boxMaximum.y : boxMinimum.y,
                               (corner & 4) ? boxMaximum.z : boxMinimum.z);
            const glm::vec4 clip = modelViewProjection * glm::vec4(at, 1.0f) - lowered;
            outMetres = std::min(outMetres, clip.w);
            if (clip.w < kLeastMetres)
            {
                isWhole = true;
                continue;
            }
            const glm::vec2 place = (glm::vec2(clip) / clip.w * 0.5f + 0.5f) *
                                    glm::vec2(static_cast<float>(targetWidth), static_cast<float>(targetHeight));
            lowest = glm::min(lowest, place);
            highest = glm::max(highest, place);
        }
        outMetres = std::max(outMetres, 0.0f);
        const glm::vec2 target(static_cast<float>(targetWidth), static_cast<float>(targetHeight));
        if (isWhole)
        {
            lowest = glm::vec2(0.0f);
            highest = target;
        }
        const float reach = static_cast<float>(grown);
        const glm::ivec2 first(glm::clamp(glm::floor(lowest - reach), glm::vec2(0.0f), target));
        const glm::ivec2 last(glm::clamp(glm::ceil(highest + reach), glm::vec2(0.0f), target));
        outOrigin = first;
        outSize = last - first;
        return outSize.x > 0 && outSize.y > 0;
    }
}

bool SceneRenderer::EnsureOutlinePrograms()
{
    if (hasOutlineProgramsFailed)
    {
        return false;
    }
    if (outlineMaskProgram != 0)
    {
        return true;
    }
    outlineMaskProgram =
        GLProgram::LinkProgramOrNone((std::string("#version 330 core\n") + WorldBendGlsl::Source() + kMaskVertexShader).c_str(),
                                     kMaskFragmentShader, "SceneRenderer/outline-mask");
    outlineNearestProgram =
        GLProgram::LinkProgramOrNone(kFullVertexShader, kNearestFragmentShader, "SceneRenderer/outline-nearest");
    outlineLineProgram =
        GLProgram::LinkProgramOrNone(kFullVertexShader, kLineFragmentShader, "SceneRenderer/outline-line");
    if (outlineMaskProgram == 0 || outlineNearestProgram == 0 || outlineLineProgram == 0)
    {
        hasOutlineProgramsFailed = true;
        LogService::Log("[SceneRenderer] The outlines' programs did not link; no object is outlined.");
        return false;
    }
    glGenVertexArrays(1, &outlineVertexArray);
    return true;
}

bool SceneRenderer::EnsureOutlineTargets(int width, int height)
{
    if (outlineMaskTexture != 0 && outlineWidth >= width && outlineHeight >= height)
    {
        return true;
    }
    auto steppedTo = [](int size) { return (size + kSizeStep - 1) / kSizeStep * kSizeStep; };
    const int madeWidth = std::max(steppedTo(width), outlineWidth);
    const int madeHeight = std::max(steppedTo(height), outlineHeight);
    ReleaseOutlineTargets();

    GLint boundRenderbuffer = 0;
    GLint boundTexture = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &boundRenderbuffer);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);
    glGenRenderbuffers(1, &outlineSampledBuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, outlineSampledBuffer);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, kMaskSamples, GL_R8, madeWidth, madeHeight);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(boundRenderbuffer));
    glGenFramebuffers(1, &outlineSampledFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, outlineSampledFramebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, outlineSampledBuffer);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    auto makeTexture = [&](GLenum internalFormat, GLenum format, GLuint& outTexture, GLuint& outFramebuffer)
    {
        glGenTextures(1, &outTexture);
        glBindTexture(GL_TEXTURE_2D, outTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), madeWidth, madeHeight, 0, format,
                     GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &outFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, outFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, outTexture, 0);
        isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    };
    makeTexture(GL_R8, GL_RED, outlineMaskTexture, outlineMaskFramebuffer);
    makeTexture(GL_RG8, GL_RG, outlineNearestTexture, outlineNearestFramebuffer);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(boundTexture));
    if (!isComplete)
    {
        ReleaseOutlineTargets();
        hasOutlineProgramsFailed = true;
        LogService::Log("[SceneRenderer] The GL would not make the outlines' textures; no object is outlined.");
        return false;
    }
    outlineWidth = madeWidth;
    outlineHeight = madeHeight;
    return true;
}

void SceneRenderer::DrawOutlines(int targetWidth, int targetHeight, const glm::mat4& viewProjection,
                                 const glm::mat4& projection, const std::vector<OutlineDraw>& outlines)
{
    if (outlines.empty() || !EnsureOutlinePrograms())
    {
        return;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glActiveTexture(GL_TEXTURE0);
    if (!EnsurePuffDepth(targetWidth, targetHeight))
    {
        return;
    }
    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLfloat clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    const GLboolean wasBlending = glIsEnabled(GL_BLEND);
    const GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    const GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLint scissor[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_SCISSOR_BOX, scissor);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);

    // The frame's depth, one sample a pixel, as the last pass has it too.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    const GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                       : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glActiveTexture(GL_TEXTURE0 + kOutlineDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    const glm::vec2 depthTerms(projection[2][2], projection[3][2]);
    const float pointPixels = static_cast<float>(targetHeight) / 1080.0f;

    for (const OutlineDraw& outline : outlines)
    {
        const float linePixels = std::clamp(outline.linePoints * pointPixels, 1.0f, static_cast<float>(kMostRadius) - 2.0f);
        const float edgePixels =
            std::clamp(outline.edgePoints * pointPixels, 0.0f, static_cast<float>(kMostRadius) - 2.0f - linePixels);
        const int radius = static_cast<int>(std::ceil(linePixels + edgePixels)) + 1;
        const glm::mat4 modelViewProjection = viewProjection * outline.model;
        glm::ivec2 origin(0);
        glm::ivec2 size(0);
        float objectMetres = 0.0f;
        // By its middle: what is pointed out is small beside what the bend
        // comes in over, and its line's reach takes the rest.
        const glm::vec3 middle(outline.model * glm::vec4(0.5f * (outline.boundsMinimum + outline.boundsMaximum), 1.0f));
        const glm::vec4 lowered = frameBendUp * frameBend.DropAt(middle);
        if (!PlaceOnPicture(modelViewProjection, lowered, outline.boundsMinimum, outline.boundsMaximum, targetWidth, targetHeight,
                            radius + 1, origin, size, objectMetres) ||
            !EnsureOutlineTargets(size.x, size.y))
        {
            continue;
        }

        // What is seen of it.
        glDisable(GL_BLEND);
        glBindFramebuffer(GL_FRAMEBUFFER, outlineSampledFramebuffer);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, size.x, size.y);
        glClear(GL_COLOR_BUFFER_BIT);
        // The whole picture's viewport, slid so that the object's part of it
        // begins at the mask's corner.
        glViewport(-origin.x, -origin.y, targetWidth, targetHeight);
        glUseProgram(outlineMaskProgram);
        glUniform1i(glGetUniformLocation(outlineMaskProgram, "u_depth"), kOutlineDepthUnit);
        glUniform2fv(glGetUniformLocation(outlineMaskProgram, "u_depthTerms"), 1, glm::value_ptr(depthTerms));
        glUniform2i(glGetUniformLocation(outlineMaskProgram, "u_origin"), origin.x, origin.y);
        glUniformMatrix4fv(glGetUniformLocation(outlineMaskProgram, "u_mvp"), 1, GL_FALSE,
                           glm::value_ptr(modelViewProjection));
        glUniformMatrix4fv(glGetUniformLocation(outlineMaskProgram, "u_model"), 1, GL_FALSE,
                           glm::value_ptr(outline.model));
        UseBend(outlineMaskProgram, true);
        DepthRange::SetUniforms(outlineMaskProgram);
        if (outline.generated != nullptr)
        {
            GeneratedMeshFor(*outline.generated).Draw();
        }
        else
        {
            glBindVertexArray(outline.mesh->vao);
            DrawMeshIndices(0, outline.mesh->indexCount);
        }
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, outlineSampledFramebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, outlineMaskFramebuffer);
        glBlitFramebuffer(0, 0, size.x, size.y, 0, 0, size.x, size.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);

        // The nearest of it along each row.
        glBindVertexArray(outlineVertexArray);
        glBindFramebuffer(GL_FRAMEBUFFER, outlineNearestFramebuffer);
        glViewport(0, 0, size.x, size.y);
        glUseProgram(outlineNearestProgram);
        glActiveTexture(GL_TEXTURE0 + kOutlineMaskUnit);
        glBindTexture(GL_TEXTURE_2D, outlineMaskTexture);
        glUniform1i(glGetUniformLocation(outlineNearestProgram, "u_mask"), kOutlineMaskUnit);
        glUniform2i(glGetUniformLocation(outlineNearestProgram, "u_size"), size.x, size.y);
        glUniform1i(glGetUniformLocation(outlineNearestProgram, "u_radius"), radius);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        // The line, over the picture.
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        glViewport(origin.x, origin.y, size.x, size.y);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glUseProgram(outlineLineProgram);
        glActiveTexture(GL_TEXTURE0 + kOutlineNearestUnit);
        glBindTexture(GL_TEXTURE_2D, outlineNearestTexture);
        glUniform1i(glGetUniformLocation(outlineLineProgram, "u_mask"), kOutlineMaskUnit);
        glUniform1i(glGetUniformLocation(outlineLineProgram, "u_nearest"), kOutlineNearestUnit);
        glUniform1i(glGetUniformLocation(outlineLineProgram, "u_depth"), kOutlineDepthUnit);
        glUniform2fv(glGetUniformLocation(outlineLineProgram, "u_depthTerms"), 1, glm::value_ptr(depthTerms));
        DepthRange::SetUniforms(outlineLineProgram);
        glUniform2i(glGetUniformLocation(outlineLineProgram, "u_origin"), origin.x, origin.y);
        glUniform2i(glGetUniformLocation(outlineLineProgram, "u_size"), size.x, size.y);
        glUniform1i(glGetUniformLocation(outlineLineProgram, "u_radius"), radius);
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_linePixels"), linePixels);
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_edgePixels"), edgePixels);
        glUniform3fv(glGetUniformLocation(outlineLineProgram, "u_color"), 1, glm::value_ptr(outline.color));
        glUniform3fv(glGetUniformLocation(outlineLineProgram, "u_edgeColor"), 1, glm::value_ptr(outline.edgeColor));
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_edgeOpacity"), outline.edgeOpacity);
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_fillOpacity"), outline.fillOpacity);
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_opacity"), outline.opacity);
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_objectMetres"), objectMetres);
        glUniform1f(glGetUniformLocation(outlineLineProgram, "u_inFrontMetres"), std::max(outline.inFrontMetres, 0.01f));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    for (int unit : {kOutlineDepthUnit, kOutlineNearestUnit, kOutlineMaskUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glBindVertexArray(0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    else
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
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::ReleaseOutlineTargets()
{
    for (GLuint* framebuffer : {&outlineSampledFramebuffer, &outlineMaskFramebuffer, &outlineNearestFramebuffer})
    {
        if (*framebuffer != 0)
        {
            glDeleteFramebuffers(1, framebuffer);
            *framebuffer = 0;
        }
    }
    for (GLuint* texture : {&outlineMaskTexture, &outlineNearestTexture})
    {
        if (*texture != 0)
        {
            glDeleteTextures(1, texture);
            *texture = 0;
        }
    }
    if (outlineSampledBuffer != 0)
    {
        glDeleteRenderbuffers(1, &outlineSampledBuffer);
        outlineSampledBuffer = 0;
    }
    outlineWidth = 0;
    outlineHeight = 0;
}

void SceneRenderer::ReleaseOutlines()
{
    ReleaseOutlineTargets();
    for (GLuint* program : {&outlineMaskProgram, &outlineNearestProgram, &outlineLineProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
    if (outlineVertexArray != 0)
    {
        glDeleteVertexArrays(1, &outlineVertexArray);
        outlineVertexArray = 0;
    }
    hasOutlineProgramsFailed = false;
}
