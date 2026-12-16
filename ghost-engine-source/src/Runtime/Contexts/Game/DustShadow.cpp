#include "Contexts/Game/DustShadow.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    // Texels a side. Dust is soft: over the 32 m a vehicle's trail takes, 4 cm
    // a texel, under the smallest puff's edge.
    constexpr int kMapSide = 768;
    // Dust farther from the camera than this casts nothing, and the map's side
    // is the least of these, each twice the last, that holds what does.
    constexpr float kFarthestMetres = 90.0f;
    constexpr float kLeastSpanMetres = 16.0f;
    constexpr float kMostSpanMetres = 192.0f;
    // The sun no lower than this over the horizon (the sine): lower, a puff's
    // shadow is longer than the map.
    constexpr float kLowestSunSine = 0.05f;
    // Floats a caster hands the GPU: its place and radius, its stretch and
    // its depth.
    constexpr int kCasterFloats = 8;

    // A caster as the sun sees it: a ball, or one drawn long, whose outline is
    // an ellipse as wide as the ball and as long as its axis is seen.
    const char* kVertexShader = R"GLSL(#version 330 core
layout(location = 0) in vec4 a_place;
layout(location = 1) in vec4 a_stretch;
uniform vec3 u_middle;
uniform vec3 u_right;
uniform vec3 u_up;
uniform vec3 u_sun;
uniform float u_spanMetres;
out vec2 vCorner;
flat out vec4 vDust;
void main()
{
    vec2 corners[4] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0), vec2(1.0, 1.0));
    vec2 corner = corners[gl_VertexID];
    float radius = a_place.w;
    float extra = length(a_stretch.xyz);
    vec2 along = vec2(0.0, 1.0);
    float halfAlong = radius;
    float halfDeep = radius;
    if (extra > 0.0)
    {
        vec3 axis = a_stretch.xyz / extra;
        vec2 seen = vec2(dot(axis, u_right), dot(axis, u_up));
        float seenLength = length(seen);
        if (seenLength > 0.001)
        {
            along = seen / seenLength;
        }
        float whole = radius + extra;
        halfAlong = sqrt(radius * radius * (1.0 - seenLength * seenLength) + whole * whole * seenLength * seenLength);
        halfDeep = sqrt(radius * radius * seenLength * seenLength + whole * whole * (1.0 - seenLength * seenLength));
    }
    vec3 fromMiddle = a_place.xyz - u_middle;
    vec2 place = vec2(dot(fromMiddle, u_right), dot(fromMiddle, u_up)) + vec2(along.y, -along.x) * (corner.x * radius) +
                 along * (corner.y * halfAlong);
    vCorner = corner;
    // Its depth, how far toward the sun it is, and how thick it is that way.
    vDust = vec4(a_stretch.w, dot(fromMiddle, u_sun), halfDeep, 0.0);
    gl_Position = vec4(place * (2.0 / u_spanMetres), 0.0, 1.0);
}
)GLSL";

    const char* kFragmentShader = R"GLSL(#version 330 core
in vec2 vCorner;
flat in vec4 vDust;
out vec4 Dust;
void main()
{
    float reach = dot(vCorner, vCorner);
    if (reach >= 1.0)
    {
        discard;
    }
    // As thick as a puff is drawn: its middle whole, its edge none.
    float depth = vDust.x * (1.0 - reach) * (1.0 - reach);
    // Dust spread through half its thickness either side of its middle.
    float spread = 0.5 * vDust.z;
    Dust = vec4(depth, depth * vDust.y, depth * (vDust.y * vDust.y + spread * spread), 0.0);
}
)GLSL";

    const char* kReceiverGlsl = R"GLSL(
// The shade dust casts (DustShadow, sands-engine.md E121): over the map, seen
// from the sun, the dust's optical depth, that times how far toward the sun it
// lies, and times the square of that.
uniform sampler2D u_dustShadow;
uniform int u_hasDustShadow;
uniform vec3 u_dustShadowMiddle;
uniform vec3 u_dustShadowRight;
uniform vec3 u_dustShadowUp;
uniform vec3 u_dustShadowSun;
// One over the map's side in metres.
uniform float u_dustShadowScale;
// The share of the sun's light the dust between it and a point leaves.
float DustSunShare(vec3 worldPosition)
{
    if (u_hasDustShadow == 0)
    {
        return 1.0;
    }
    vec3 fromMiddle = worldPosition - u_dustShadowMiddle;
    vec2 uv = vec2(dot(fromMiddle, u_dustShadowRight), dot(fromMiddle, u_dustShadowUp)) * u_dustShadowScale + 0.5;
    vec2 fromEdge = min(uv, 1.0 - uv);
    if (min(fromEdge.x, fromEdge.y) <= 0.0)
    {
        return 1.0;
    }
    vec3 dust = textureLod(u_dustShadow, uv, 0.0).rgb;
    if (dust.r < 0.0005)
    {
        return 1.0;
    }
    float mean = dust.g / dust.r;
    float spread = sqrt(max(dust.b / dust.r - mean * mean, 0.0004));
    // The share of it nearer the sun than the point: an even spread's, by a
    // curve near enough a bell's.
    float nearer = 1.0 / (1.0 + exp(clamp(-1.7 * (mean - dot(fromMiddle, u_dustShadowSun)) / spread, -40.0, 40.0)));
    float shade = exp(-dust.r * nearer);
    // No line where the map ends.
    return mix(1.0, shade, smoothstep(0.0, 0.04, min(fromEdge.x, fromEdge.y)));
}
)GLSL";
}

DustShadow::~DustShadow()
{
    Release();
}

const char* DustShadow::ReceiverGlsl()
{
    return kReceiverGlsl;
}

bool DustShadow::EnsureProgram()
{
    if (hasFailed)
    {
        return false;
    }
    if (drawProgram != 0)
    {
        return true;
    }
    drawProgram = GLProgram::LinkProgram(kVertexShader, kFragmentShader, "DustShadow/draw");
    GLint isLinked = GL_FALSE;
    if (drawProgram != 0)
    {
        glGetProgramiv(drawProgram, GL_LINK_STATUS, &isLinked);
    }
    if (isLinked != GL_TRUE)
    {
        hasFailed = true;
        LogService::Log("[DustShadow] Its program did not link; dust casts no shade.");
        return false;
    }
    glGenVertexArrays(1, &vertexArray);
    glGenBuffers(1, &buffer);
    glBindVertexArray(vertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    for (int attribute = 0; attribute < kCasterFloats / 4; ++attribute)
    {
        glEnableVertexAttribArray(attribute);
        glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kCasterFloats * sizeof(float),
                              reinterpret_cast<const void*>(attribute * 4 * sizeof(float)));
        glVertexAttribDivisor(attribute, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

bool DustShadow::EnsureTarget()
{
    if (texture != 0)
    {
        return true;
    }
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    // Whole floats: the spread of dust a hand deep is the small difference of
    // two squares of metres.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kMapSide, kMapSide, 0, GL_RGBA, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        hasFailed = true;
        LogService::Log("[DustShadow] Its map could not be made; dust casts no shade.");
        return false;
    }
    return true;
}

bool DustShadow::Update(const std::vector<Caster>& casters, const glm::vec3& towardSun, const glm::vec3& cameraEye)
{
    hasMap = false;
    const float length = glm::length(towardSun);
    if (casters.empty() || length <= 0.0f || towardSun.y / length < kLowestSunSine || hasFailed)
    {
        return false;
    }
    sun = towardSun / length;
    // The map's right level, so it turns only as the sun does.
    const glm::vec3 level = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), sun);
    right = (glm::length(level) > 0.001f) ? glm::normalize(level) : glm::vec3(1.0f, 0.0f, 0.0f);
    up = glm::cross(sun, right);

    // The box of what casts, as the sun sees it from the world's origin, and
    // how far toward the sun it lies.
    upload.clear();
    glm::vec2 lowest(1.0e9f);
    glm::vec2 highest(-1.0e9f);
    float toward = 0.0f;
    for (const Caster& caster : casters)
    {
        const float extra = glm::length(caster.stretch);
        if (!(caster.radius > 0.0f) || !(caster.depth > 0.0f) || !std::isfinite(extra) ||
            !(glm::length(caster.place - cameraEye) < kFarthestMetres))
        {
            continue;
        }
        const glm::vec2 seen(glm::dot(caster.place, right), glm::dot(caster.place, up));
        const float reach = caster.radius + extra;
        lowest = glm::min(lowest, seen - reach);
        highest = glm::max(highest, seen + reach);
        toward += glm::dot(caster.place, sun);
        const float values[kCasterFloats] = {caster.place.x,   caster.place.y,   caster.place.z,   caster.radius,
                                             caster.stretch.x, caster.stretch.y, caster.stretch.z, caster.depth};
        upload.insert(upload.end(), values, values + kCasterFloats);
    }
    const size_t count = upload.size() / kCasterFloats;
    if (count == 0)
    {
        return false;
    }
    const float needed = 1.1f * std::max(highest.x - lowest.x, highest.y - lowest.y);
    spanMetres = kLeastSpanMetres;
    while (spanMetres < needed && spanMetres < kMostSpanMetres)
    {
        spanMetres *= 2.0f;
    }
    // Its middle on whole texels, so a still cloud's shade does not swim as
    // the box grows.
    const float texel = spanMetres / static_cast<float>(kMapSide);
    const glm::vec2 centre = glm::floor(0.5f * (lowest + highest) / texel + 0.5f) * texel;
    middle = right * centre.x + up * centre.y + sun * (toward / static_cast<float>(count));

    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint previousProgram = 0;
    GLint previousVertexArray = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    GLfloat clearColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    GLint previousActiveTexture = GL_TEXTURE0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVertexArray);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    const GLboolean wasBlending = glIsEnabled(GL_BLEND);
    const GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

    glActiveTexture(GL_TEXTURE0);
    GLint previousTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
    if (EnsureProgram() && EnsureTarget())
    {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, kMapSide, kMapSide);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDepthMask(GL_FALSE);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(drawProgram);
        glUniform3fv(glGetUniformLocation(drawProgram, "u_middle"), 1, glm::value_ptr(middle));
        glUniform3fv(glGetUniformLocation(drawProgram, "u_right"), 1, glm::value_ptr(right));
        glUniform3fv(glGetUniformLocation(drawProgram, "u_up"), 1, glm::value_ptr(up));
        glUniform3fv(glGetUniformLocation(drawProgram, "u_sun"), 1, glm::value_ptr(sun));
        glUniform1f(glGetUniformLocation(drawProgram, "u_spanMetres"), spanMetres);
        glBindVertexArray(vertexArray);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(upload.size() * sizeof(float)), upload.data(),
                     GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(count));
        hasMap = true;
    }

    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
    glActiveTexture(static_cast<GLenum>(previousActiveTexture));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glUseProgram(static_cast<GLuint>(previousProgram));
    glBindVertexArray(static_cast<GLuint>(previousVertexArray));
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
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
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    return hasMap;
}

void DustShadow::Use(GLuint program, int unit, bool isOn) const
{
    const bool isRead = isOn && hasMap;
    glUniform1i(glGetUniformLocation(program, "u_hasDustShadow"), isRead ? 1 : 0);
    glUniform1i(glGetUniformLocation(program, "u_dustShadow"), unit);
    if (!isRead)
    {
        return;
    }
    glUniform3fv(glGetUniformLocation(program, "u_dustShadowMiddle"), 1, glm::value_ptr(middle));
    glUniform3fv(glGetUniformLocation(program, "u_dustShadowRight"), 1, glm::value_ptr(right));
    glUniform3fv(glGetUniformLocation(program, "u_dustShadowUp"), 1, glm::value_ptr(up));
    glUniform3fv(glGetUniformLocation(program, "u_dustShadowSun"), 1, glm::value_ptr(sun));
    glUniform1f(glGetUniformLocation(program, "u_dustShadowScale"), 1.0f / spanMetres);
    GLint previousActiveTexture = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    glActiveTexture(static_cast<GLenum>(previousActiveTexture));
}

void DustShadow::Release()
{
    if (texture != 0)
    {
        glDeleteTextures(1, &texture);
        texture = 0;
    }
    if (framebuffer != 0)
    {
        glDeleteFramebuffers(1, &framebuffer);
        framebuffer = 0;
    }
    if (buffer != 0)
    {
        glDeleteBuffers(1, &buffer);
        buffer = 0;
    }
    if (vertexArray != 0)
    {
        glDeleteVertexArrays(1, &vertexArray);
        vertexArray = 0;
    }
    if (drawProgram != 0)
    {
        GLProgram::ReleaseProgram(drawProgram);
        drawProgram = 0;
    }
    hasMap = false;
}
