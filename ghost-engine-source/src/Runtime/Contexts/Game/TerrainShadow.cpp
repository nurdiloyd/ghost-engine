#include "Contexts/Game/TerrainShadow.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    // The most texels a side: a field of more samples is read between them.
    constexpr int kMostMapSide = 2048;
    // The passes after the first, each looking twice as far as the last:
    // 2^10 - 1 texels toward the sun in all.
    constexpr int kDoublings = 10;
    // The metres toward the sun the map does not look at: the cascades'.
    constexpr float kNearestCasterMetres = 6.0f;
    // The sun no lower than this over the horizon, in radians, for the map:
    // lower, a shadow is longer than the map looks.
    constexpr float kLowestSunRadians = 0.02f;
    // How far the sun moves, as the cosine of the angle, before the map is
    // made again (a twentieth of a degree), and the frames it is kept at
    // the most.
    const float kSunMovedCosine = std::cos(glm::radians(0.05f));
    constexpr int kMostFramesKept = 30;
    const char* kVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // The first pass: the ground a little toward the sun, less what the
    // sun's ray drops by over that distance, for each limb of the sun.
    const char* kFirstShader = R"GLSL(#version 330 core
uniform sampler2D u_samples;
uniform vec2 u_mapSize;
// A texel's side in metres along X and Z; the heights a sample of 0 and of
// 1 stand at.
uniform vec2 u_texelMetres;
uniform float u_lowest;
uniform float u_range;
// Toward the sun over the ground (a unit vector along X and Z), the metres
// left out, and the tangents of the sun's lower and upper limbs' elevations.
uniform vec2 u_towardSun;
uniform float u_nearestMetres;
uniform vec2 u_tangents;
out vec4 Lit;
void main()
{
    vec2 uv = (gl_FragCoord.xy + u_towardSun * u_nearestMetres / u_texelMetres) / u_mapSize;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
    {
        Lit = vec4(-1.0e6, -1.0e6, 0.0, 1.0);
        return;
    }
    float ground = u_lowest + u_range * texture(u_samples, uv).r;
    Lit = vec4(vec2(ground) - u_nearestMetres * u_tangents, 0.0, 1.0);
}
)GLSL";

    // A doubling: the higher of a texel's own and the one a stride toward
    // the sun, less the stride's drop.
    const char* kDoublingShader = R"GLSL(#version 330 core
uniform sampler2D u_lit;
uniform vec2 u_mapSize;
uniform vec2 u_texelMetres;
uniform vec2 u_towardSun;
// The stride, in metres.
uniform float u_strideMetres;
uniform vec2 u_tangents;
out vec4 Lit;
void main()
{
    vec2 own = texelFetch(u_lit, ivec2(gl_FragCoord.xy), 0).rg;
    vec2 uv = (gl_FragCoord.xy + u_towardSun * u_strideMetres / u_texelMetres) / u_mapSize;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
    {
        Lit = vec4(own, 0.0, 1.0);
        return;
    }
    vec2 ahead = texture(u_lit, uv).rg - u_strideMetres * u_tangents;
    Lit = vec4(max(own, ahead), 0.0, 1.0);
}
)GLSL";

    const char* kReceiverGlsl = R"GLSL(
// A heightfield's far shadow (TerrainShadow, graphics-quality.md M3): over
// each point of its ground, the height above which all of the sun's disk is
// seen (red) and the height below which none of it is (green).
uniform sampler2D u_terrainShadow;
uniform int u_hasTerrainShadow;
// Where the field's first sample stands, and one over its whole side in
// metres along X and Z.
uniform vec4 u_terrainShadowField;
// How far over that first height the last point looked up is, in metres: small
// or less than nothing at the edge of the ground's own shadow, and on ground
// the sun only grazes.
float g_terrainClear = 1000.0;
float TerrainSunVisibility(vec3 worldPosition)
{
    if (u_hasTerrainShadow == 0)
    {
        return 1.0;
    }
    vec2 uv = (worldPosition.xz - u_terrainShadowField.xy) * u_terrainShadowField.zw;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
    {
        return 1.0;
    }
    vec2 lit = texture(u_terrainShadow, uv).rg;
    g_terrainClear = worldPosition.y - lit.r;
    // A hand's breadth of the point's own height forgiven: the map is a
    // sample a metre, and the ground between its samples is not flat.
    float above = worldPosition.y + 0.15 - lit.g;
    float share = clamp(above / max(lit.r - lit.g, 0.05), 0.0, 1.0);
    return share * share * (3.0 - 2.0 * share);
}
)GLSL";

    bool IsSameField(const TerrainShadow::Field& first, const TerrainShadow::Field& second)
    {
        return first.samples == second.samples && first.origin == second.origin &&
               first.sampleMetres == second.sampleMetres && first.size == second.size &&
               first.lowest == second.lowest && first.range == second.range;
    }
}

TerrainShadow::~TerrainShadow()
{
    Release();
}

const char* TerrainShadow::ReceiverGlsl()
{
    return kReceiverGlsl;
}

bool TerrainShadow::EnsurePrograms()
{
    if (hasFailed)
    {
        return false;
    }
    if (firstProgram != 0)
    {
        return true;
    }
    firstProgram = GLProgram::LinkProgram(kVertexShader, kFirstShader, "TerrainShadow/first");
    doublingProgram = GLProgram::LinkProgram(kVertexShader, kDoublingShader, "TerrainShadow/doubling");
    GLint firstLinked = GL_FALSE;
    GLint doublingLinked = GL_FALSE;
    glGetProgramiv(firstProgram, GL_LINK_STATUS, &firstLinked);
    glGetProgramiv(doublingProgram, GL_LINK_STATUS, &doublingLinked);
    if (firstLinked != GL_TRUE || doublingLinked != GL_TRUE)
    {
        hasFailed = true;
        LogService::Log("[TerrainShadow] Its programs did not link; a heightfield casts no far shadow.");
        return false;
    }
    glGenVertexArrays(1, &vertexArray);
    return true;
}

bool TerrainShadow::EnsureTargets(int width, int height)
{
    if (textures[0] != 0 && mapWidth == width && mapHeight == height)
    {
        return true;
    }
    for (int index = 0; index < 2; ++index)
    {
        if (textures[index] != 0)
        {
            glDeleteTextures(1, &textures[index]);
            glDeleteFramebuffers(1, &framebuffers[index]);
        }
        glGenTextures(1, &textures[index]);
        glBindTexture(GL_TEXTURE_2D, textures[index]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG32F, width, height, 0, GL_RG, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &framebuffers[index]);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffers[index]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[index], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            hasFailed = true;
            LogService::Log("[TerrainShadow] Its map could not be made; a heightfield casts no far shadow.");
            return false;
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    mapWidth = width;
    mapHeight = height;
    hasMap = false;
    return true;
}

bool TerrainShadow::Update(const Field& field, const glm::vec3& towardSun, float sunAngularDiameterDegrees)
{
    if (field.samples == 0 || field.size.x < 2 || field.size.y < 2 || field.sampleMetres <= 0.0f)
    {
        return false;
    }
    float length = glm::length(towardSun);
    if (length <= 0.0f)
    {
        return false;
    }
    glm::vec3 sun = towardSun / length;
    float elevation = std::asin(std::clamp(sun.y, -1.0f, 1.0f));
    glm::vec2 overGround(sun.x, sun.z);
    if (elevation < kLowestSunRadians || glm::length(overGround) < 1.0e-4f)
    {
        // Under the horizon there is no sun to shade from; straight overhead
        // nothing is shaded by anything a stride away.
        return false;
    }

    ++framesSinceMade;
    bool isDue = !hasMap || !IsSameField(field, mapField) || glm::dot(sun, mapSun) < kSunMovedCosine ||
                 sunAngularDiameterDegrees != mapDiameter || framesSinceMade >= kMostFramesKept;
    if (!isDue)
    {
        return true;
    }
    if (!EnsurePrograms())
    {
        return false;
    }

    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint previousProgram = 0;
    GLint previousVertexArray = 0;
    GLint previousActiveTexture = GL_TEXTURE0;
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVertexArray);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

    int width = std::min(field.size.x, kMostMapSide);
    int height = std::min(field.size.y, kMostMapSide);
    bool isMade = EnsureTargets(width, height);
    if (isMade)
    {
        glm::vec2 texelMetres(field.sampleMetres * static_cast<float>(field.size.x) / static_cast<float>(width),
                              field.sampleMetres * static_cast<float>(field.size.y) / static_cast<float>(height));
        glm::vec2 direction = glm::normalize(overGround);
        float halfDisk = glm::radians(0.5f * std::clamp(sunAngularDiameterDegrees, 0.0f, 20.0f));
        // The lower limb's ray drops least, so its lit height is the higher.
        glm::vec2 tangents(std::tan(std::max(elevation - halfDisk, 0.5f * kLowestSunRadians)),
                           std::tan(std::min(elevation + halfDisk, glm::radians(89.0f))));

        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDepthMask(GL_FALSE);
        glViewport(0, 0, width, height);
        glBindVertexArray(vertexArray);
        glActiveTexture(GL_TEXTURE0);

        glUseProgram(firstProgram);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffers[0]);
        glBindTexture(GL_TEXTURE_2D, field.samples);
        glUniform1i(glGetUniformLocation(firstProgram, "u_samples"), 0);
        glUniform2f(glGetUniformLocation(firstProgram, "u_mapSize"), static_cast<float>(width),
                    static_cast<float>(height));
        glUniform2fv(glGetUniformLocation(firstProgram, "u_texelMetres"), 1, glm::value_ptr(texelMetres));
        glUniform1f(glGetUniformLocation(firstProgram, "u_lowest"), field.lowest);
        glUniform1f(glGetUniformLocation(firstProgram, "u_range"), field.range);
        glUniform2fv(glGetUniformLocation(firstProgram, "u_towardSun"), 1, glm::value_ptr(direction));
        glUniform1f(glGetUniformLocation(firstProgram, "u_nearestMetres"), kNearestCasterMetres);
        glUniform2fv(glGetUniformLocation(firstProgram, "u_tangents"), 1, glm::value_ptr(tangents));
        glDrawArrays(GL_TRIANGLES, 0, 3);

        glUseProgram(doublingProgram);
        glUniform1i(glGetUniformLocation(doublingProgram, "u_lit"), 0);
        glUniform2f(glGetUniformLocation(doublingProgram, "u_mapSize"), static_cast<float>(width),
                    static_cast<float>(height));
        glUniform2fv(glGetUniformLocation(doublingProgram, "u_texelMetres"), 1, glm::value_ptr(texelMetres));
        glUniform2fv(glGetUniformLocation(doublingProgram, "u_towardSun"), 1, glm::value_ptr(direction));
        glUniform2fv(glGetUniformLocation(doublingProgram, "u_tangents"), 1, glm::value_ptr(tangents));
        float strideMetres = std::min(texelMetres.x, texelMetres.y);
        int source = 0;
        for (int doubling = 0; doubling < kDoublings; ++doubling)
        {
            int target = 1 - source;
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffers[target]);
            glBindTexture(GL_TEXTURE_2D, textures[source]);
            glUniform1f(glGetUniformLocation(doublingProgram, "u_strideMetres"), strideMetres);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            source = target;
            strideMetres *= 2.0f;
        }
        finished = source;
        hasMap = true;
        mapField = field;
        mapSun = sun;
        mapDiameter = sunAngularDiameterDegrees;
        framesSinceMade = 0;
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glUseProgram(static_cast<GLuint>(previousProgram));
    glBindVertexArray(static_cast<GLuint>(previousVertexArray));
    glActiveTexture(static_cast<GLenum>(previousActiveTexture));
    glDepthMask(depthWrites);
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
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    return isMade;
}

void TerrainShadow::Use(GLuint program, int unit, bool isOn) const
{
    bool isRead = isOn && hasMap;
    glUniform1i(glGetUniformLocation(program, "u_hasTerrainShadow"), isRead ? 1 : 0);
    glUniform1i(glGetUniformLocation(program, "u_terrainShadow"), unit);
    if (!isRead)
    {
        return;
    }
    // A sample stands at a texel's middle: the field's first half a sample
    // in from the map's edge.
    float sideX = mapField.sampleMetres * static_cast<float>(mapField.size.x);
    float sideZ = mapField.sampleMetres * static_cast<float>(mapField.size.y);
    glUniform4f(glGetUniformLocation(program, "u_terrainShadowField"),
                mapField.origin.x - 0.5f * mapField.sampleMetres, mapField.origin.y - 0.5f * mapField.sampleMetres,
                1.0f / sideX, 1.0f / sideZ);
    GLint previousActiveTexture = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, textures[finished]);
    glActiveTexture(static_cast<GLenum>(previousActiveTexture));
}

void TerrainShadow::Release()
{
    for (int index = 0; index < 2; ++index)
    {
        if (textures[index] != 0)
        {
            glDeleteTextures(1, &textures[index]);
            glDeleteFramebuffers(1, &framebuffers[index]);
        }
        textures[index] = 0;
        framebuffers[index] = 0;
    }
    for (GLuint* program : {&firstProgram, &doublingProgram})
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
    mapWidth = 0;
    mapHeight = 0;
    hasMap = false;
}
