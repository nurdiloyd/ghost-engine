#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/WorldBend.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// The sun's shafts (EnvironmentSpec::hasSunShafts, Sands): the air between
// the camera and what it sees, warmed by a low sun on the sun's own side, with
// the shade of what stands left in it. Nothing is drawn as a beam: each ray
// asks the sun's cascades, and the dunes' long shade past them (TerrainShadow),
// which part of the air it crosses is lit, and a doorway, a gap between two
// walls and a dip in a crest come of that by themselves.
//
// Three passes. The first, half the picture's size, walks the ray in
// kSteps steps and keeps the share of its air that is lit and how far the ray
// went; where the steps start differs over each four by four pixels. The
// second gathers those four by four, each start once, so no grain is left and
// nothing stands still on the screen as the camera turns. The third, the
// picture's size, lays the light on: the share times what the whole of the
// air to that very pixel would give, worked out in closed form, so a thing's
// edge is as sharp as the picture's own.
//
// The air counts from a few metres before the eye, comes in slowly, and
// counts less the farther it is, so what is near is as clear as without it.
namespace
{
    constexpr int kShaftSharesUnit = 0;
    constexpr int kShaftDepthUnit = 2;
    constexpr int kShaftTerrainUnit = 4;
    // How strongly the air throws the light on toward the camera
    // (Henyey-Greenstein), and the part of it taken off everywhere, so that
    // there is none at all with the sun well behind.
    constexpr float kForward = 0.55f;
    constexpr float kLeastPhase = 0.04f;

    const char* kShaftVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // After the version line, for the first pass and the last: where a pixel
    // of the picture is, as it is seen (the world's bend in it), and the air
    // along the way there.
    const char* kShaftShared = R"GLSL(
uniform sampler2D u_depth;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform vec2 u_targetSize;
uniform mat4 u_inverseProjection;
uniform mat4 u_inverseView;
uniform vec3 u_eye;
// The metres before the eye with no air, and those it thins out over.
uniform vec2 u_airMetres;
// The metres the air comes in over, and the farthest it is asked about, as
// many times as it thins out over.
const float kComesInMetres = 12.0;
const float kReaches = 3.0;
const float kNothingMetres = 10000.0;

// The unit way a pixel is seen along, and how far off what is seen there is.
vec4 SeenAt(ivec2 pixel)
{
    float depth = texelFetch(u_depth, pixel, 0).r;
    bool isEmpty = (depth - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0;
    vec2 uv = (vec2(pixel) + 0.5) / u_targetSize;
    vec4 place = u_inverseProjection * vec4(uv * 2.0 - 1.0, isEmpty ? 0.5 : depth * u_depthScale + 1.0 - u_depthScale, 1.0);
    vec3 seen = (u_inverseView * vec4(place.xyz / place.w, 1.0)).xyz - u_eye;
    float metres = length(seen);
    return vec4(seen / max(metres, 1.0e-4), isEmpty ? kNothingMetres : min(metres, kNothingMetres));
}

// How much the air `beyond` metres past its start counts, and all of it to
// there.
float AirAt(float beyond)
{
    return exp(-beyond / u_airMetres.y) - exp(-beyond / kComesInMetres);
}
float AirTo(float beyond)
{
    return u_airMetres.y * (1.0 - exp(-beyond / u_airMetres.y)) - kComesInMetres * (1.0 - exp(-beyond / kComesInMetres));
}
float AirBeyond(float metres)
{
    return clamp(metres - u_airMetres.x, 0.0, kReaches * u_airMetres.y);
}
)GLSL";

    const char* kShaftWalkShader = R"GLSL(
// The lit share of the air, and the metres to what is seen.
out vec2 Share;
const int kSteps = 16;
// A start each over four by four pixels, in an order whose neighbours lie far
// apart.
const float kStarts[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);

// Whether the sun reaches a point of the air: the first cascade that holds
// it, one filtered tap, and the dunes' own shade.
float SunReaches(vec3 worldPosition)
{
    float ground = TerrainSunVisibility(worldPosition);
    float viewDepth = dot(worldPosition - u_shadowViewEye, u_shadowViewForward);
    for (int cascade = 0; cascade < u_shadowCascadeCount; ++cascade)
    {
        vec2 sliceDepth = u_shadowSliceDepth[cascade];
        if (viewDepth < sliceDepth.x || viewDepth >= sliceDepth.y)
        {
            continue;
        }
        vec4 lightClip = u_lightViewProjection[cascade] * vec4(worldPosition, 1.0);
        vec3 mapCoordinate = (lightClip.xyz / lightClip.w) * 0.5 + 0.5;
        if (mapCoordinate.z < 1.0 && all(greaterThanEqual(mapCoordinate.xy, vec2(0.0))) &&
            all(lessThanEqual(mapCoordinate.xy, vec2(1.0))))
        {
            return min(ground, texture(u_shadowMap, vec4(mapCoordinate.xy, float(cascade), mapCoordinate.z)));
        }
    }
    return ground;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 seen = SeenAt(min(pixel * 2, ivec2(u_targetSize) - 1));
    float beyond = AirBeyond(seen.w);
    if (beyond <= 0.0)
    {
        Share = vec2(1.0, seen.w);
        return;
    }
    float stride = beyond / float(kSteps);
    float start = (kStarts[(pixel.x & 3) + 4 * (pixel.y & 3)] + 0.5) / 16.0;
    float lit = 0.0;
    float whole = 0.0;
    for (int index = 0; index < kSteps; ++index)
    {
        float along = (float(index) + start) * stride;
        vec3 place = u_eye + seen.xyz * (u_airMetres.x + along);
        // Where it truly stands, seen that much lower by the bend.
        place.y += (u_bend.z > 0.0) ? BendDrop(place.xz) : 0.0;
        float counts = AirAt(along);
        lit += counts * SunReaches(place);
        whole += counts;
    }
    Share = vec2(lit / max(whole, 1.0e-6), seen.w);
}
)GLSL";

    const char* kShaftGatherShader = R"GLSL(#version 330 core
uniform sampler2D u_shares;
uniform ivec2 u_size;
out vec2 Share;
void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 own = texelFetch(u_shares, pixel, 0).rg;
    float lit = 0.0;
    float whole = 0.0;
    for (int tap = 0; tap < 16; ++tap)
    {
        ivec2 at = clamp(pixel + ivec2(tap & 3, tap >> 2) - 1, ivec2(0), u_size - 1);
        vec2 found = texelFetch(u_shares, at, 0).rg;
        // Of the same thing, or the same ground running off.
        float counts = 1.0 - smoothstep(0.35, 0.7, abs(found.g - own.g) / min(found.g, own.g));
        lit += counts * found.r;
        whole += counts;
    }
    Share = vec2(lit / max(whole, 1.0e-4), own.g);
}
)GLSL";

    const char* kShaftLayShader = R"GLSL(
uniform sampler2D u_shares;
uniform ivec2 u_size;
uniform vec3 u_towardSun;
// The light the whole of the air gives looked at beside the sun, as the
// picture is exposed, and how much of it there is.
uniform vec3 u_airLight;
uniform float u_amount;
// The phase's forward throw, and what is taken off it.
uniform vec2 u_phase;
// Of what is behind it, how much the fullest light covers.
const float kCovers = 0.35;
// The air before the open sky and what is as far counts so much: the sky has
// its own glow round the sun.
const float kBeforeSky = 0.55;
out vec4 FragColor;

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 seen = SeenAt(pixel);
    float beyond = AirBeyond(seen.w);
    vec3 way = BendTrueWay(seen.xyz);
    float cosine = dot(way, u_towardSun);
    float thrown = (1.0 - u_phase.x) * (1.0 - u_phase.x) / (1.0 + u_phase.x * u_phase.x - 2.0 * u_phase.x * cosine);
    float phase = max(thrown * sqrt(thrown) - u_phase.y, 0.0) / (1.0 - u_phase.y);
    // The warm air lies low.
    float low = 1.0 - smoothstep(0.08, 0.45, way.y);
    float air = AirTo(beyond) / u_airMetres.y * phase * low * u_amount;
    if (air <= 0.0005)
    {
        discard;
    }
    air *= mix(1.0, kBeforeSky, smoothstep(0.6, 1.0, beyond / (kReaches * u_airMetres.y)));
    // The four shares round it, those of what it is part of: a share of the
    // picture's half size was read at its first pixel, and gathered from one
    // before it to two after.
    vec2 at = vec2(pixel) * 0.5 - 0.5;
    ivec2 first = ivec2(floor(at));
    vec2 past = at - vec2(first);
    float lit = 0.0;
    float whole = 0.0;
    for (int tap = 0; tap < 4; ++tap)
    {
        ivec2 aside = ivec2(tap & 1, tap >> 1);
        vec2 found = texelFetch(u_shares, clamp(first + aside, ivec2(0), u_size - 1), 0).rg;
        vec2 nearness = mix(1.0 - past, past, vec2(aside));
        float counts = nearness.x * nearness.y *
                           (1.0 - smoothstep(0.1, 0.4, abs(found.g - seen.w) / min(found.g, seen.w))) +
                       1.0e-4;
        lit += counts * found.r;
        whole += counts;
    }
    float light = 1.0 - exp(-air * lit / whole);
    FragColor = vec4(u_airLight * light, kCovers * light);
}
)GLSL";

    GLuint MakeShares(int width, int height, GLuint& outFramebuffer)
    {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, width, height, 0, GL_RG, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &outFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, outFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        return texture;
    }

    // Whether any of the picture looks close enough to the sun's way to have
    // any of the light: the angle past which the phase is nothing.
    bool SeesAny(const glm::mat4& projection, const glm::mat4& view, const glm::vec3& towardSun)
    {
        const float thrown = std::pow(kLeastPhase, 2.0f / 3.0f);
        const float least =
            (1.0f + kForward * kForward - (1.0f - kForward) * (1.0f - kForward) / thrown) / (2.0f * kForward);
        const glm::vec3 forward = -glm::vec3(view[0][2], view[1][2], view[2][2]);
        const float corner = std::atan(std::sqrt(1.0f / (projection[0][0] * projection[0][0]) +
                                                 1.0f / (projection[1][1] * projection[1][1])));
        const float apart = std::acos(std::clamp(glm::dot(forward, towardSun), -1.0f, 1.0f));
        return apart - corner < std::acos(std::clamp(least, -1.0f, 1.0f));
    }
}

bool SceneRenderer::EnsureSunShafts(int targetWidth, int targetHeight)
{
    if (hasSunShaftProgramsFailed)
    {
        return false;
    }
    if (sunShaftWalkProgram == 0)
    {
        const std::string version = "#version 330 core\n";
        const std::string walk = version + WorldBendGlsl::Source() + SunShadowMap::ReceiverGlsl() +
                                 TerrainShadow::ReceiverGlsl() + kShaftShared + kShaftWalkShader;
        const std::string lay = version + WorldBendGlsl::Source() + kShaftShared + kShaftLayShader;
        sunShaftWalkProgram =
            GLProgram::LinkProgramOrNone(kShaftVertexShader, walk.c_str(), "SceneRenderer/sun-shafts-walk");
        sunShaftGatherProgram =
            GLProgram::LinkProgramOrNone(kShaftVertexShader, kShaftGatherShader, "SceneRenderer/sun-shafts-gather");
        sunShaftLayProgram =
            GLProgram::LinkProgramOrNone(kShaftVertexShader, lay.c_str(), "SceneRenderer/sun-shafts-lay");
        if (sunShaftWalkProgram == 0 || sunShaftGatherProgram == 0 || sunShaftLayProgram == 0)
        {
            hasSunShaftProgramsFailed = true;
            LogService::Log("[SceneRenderer] The sun's shafts' programs did not link; none are drawn.");
            return false;
        }
    }
    if (postVertexArray == 0)
    {
        glGenVertexArrays(1, &postVertexArray);
    }
    const int width = std::max((targetWidth + 1) / 2, 1);
    const int height = std::max((targetHeight + 1) / 2, 1);
    if (sunShaftTextures[0] != 0 && sunShaftWidth == width && sunShaftHeight == height)
    {
        return true;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    ReleaseSunShaftTargets();
    bool isComplete = true;
    for (int index = 0; index < 2; ++index)
    {
        sunShaftTextures[index] = MakeShares(width, height, sunShaftFramebuffers[index]);
        isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    if (!isComplete)
    {
        ReleaseSunShaftTargets();
        hasSunShaftProgramsFailed = true;
        LogService::Log("[SceneRenderer] The sun's shafts' pictures could not be made; none are drawn.");
        return false;
    }
    sunShaftWidth = width;
    sunShaftHeight = height;
    return true;
}

void SceneRenderer::DrawSunShafts(int targetWidth, int targetHeight, const glm::mat4& projection,
                                  const glm::mat4& view, const glm::vec3& cameraEye, const SunShafts& shafts)
{
    if (!SeesAny(projection, view, shafts.towardSun))
    {
        return;
    }
    GLint activeUnit = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeUnit);
    glActiveTexture(GL_TEXTURE0);
    if (!EnsureSunShafts(targetWidth, targetHeight) || !EnsurePuffDepth(targetWidth, targetHeight))
    {
        glActiveTexture(static_cast<GLenum>(activeUnit));
        return;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint previousProgram = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blends[4] = {GL_ONE, GL_ZERO, GL_ONE, GL_ZERO};
    glGetIntegerv(GL_BLEND_SRC_RGB, &blends[0]);
    glGetIntegerv(GL_BLEND_DST_RGB, &blends[1]);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &blends[2]);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &blends[3]);

    // The depth, one sample a pixel.
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0 + kShaftDepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glBindVertexArray(postVertexArray);
    const glm::mat4 inverseProjection = glm::inverse(projection);
    const glm::mat4 inverseView = glm::inverse(view);
    const auto useShared = [&](GLuint program)
    {
        UseBend(program, true);
        glUseProgram(program);
        DepthRange::SetUniforms(program);
        glUniform1i(glGetUniformLocation(program, "u_depth"), kShaftDepthUnit);
        glUniform2f(glGetUniformLocation(program, "u_targetSize"), static_cast<float>(targetWidth),
                    static_cast<float>(targetHeight));
        glUniformMatrix4fv(glGetUniformLocation(program, "u_inverseProjection"), 1, GL_FALSE,
                           glm::value_ptr(inverseProjection));
        glUniformMatrix4fv(glGetUniformLocation(program, "u_inverseView"), 1, GL_FALSE, glm::value_ptr(inverseView));
        glUniform3fv(glGetUniformLocation(program, "u_eye"), 1, glm::value_ptr(cameraEye));
        glUniform2f(glGetUniformLocation(program, "u_airMetres"), shafts.start, shafts.distance);
    };

    // What of each ray's air is lit.
    glViewport(0, 0, sunShaftWidth, sunShaftHeight);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sunShaftFramebuffers[0]);
    useShared(sunShaftWalkProgram);
    shadowMap.BindReceiver(sunShaftWalkProgram, shafts.shadowUnit);
    terrainShadow.Use(sunShaftWalkProgram, kShaftTerrainUnit, hasTerrainShadow);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // The sixteen starts gathered.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sunShaftFramebuffers[1]);
    glUseProgram(sunShaftGatherProgram);
    glUniform1i(glGetUniformLocation(sunShaftGatherProgram, "u_shares"), kShaftSharesUnit);
    glUniform2i(glGetUniformLocation(sunShaftGatherProgram, "u_size"), sunShaftWidth, sunShaftHeight);
    glActiveTexture(GL_TEXTURE0 + kShaftSharesUnit);
    glBindTexture(GL_TEXTURE_2D, sunShaftTextures[0]);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Laid over the light, its alpha as it was.
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    useShared(sunShaftLayProgram);
    glUniform1i(glGetUniformLocation(sunShaftLayProgram, "u_shares"), kShaftSharesUnit);
    glUniform2i(glGetUniformLocation(sunShaftLayProgram, "u_size"), sunShaftWidth, sunShaftHeight);
    glUniform3fv(glGetUniformLocation(sunShaftLayProgram, "u_towardSun"), 1, glm::value_ptr(shafts.towardSun));
    glUniform3fv(glGetUniformLocation(sunShaftLayProgram, "u_airLight"), 1, glm::value_ptr(shafts.light));
    glUniform1f(glGetUniformLocation(sunShaftLayProgram, "u_amount"), shafts.amount);
    glUniform2f(glGetUniformLocation(sunShaftLayProgram, "u_phase"), kForward, kLeastPhase);
    glBindTexture(GL_TEXTURE_2D, sunShaftTextures[1]);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindVertexArray(0);
    for (int unit : {kShaftTerrainUnit, kShaftDepthUnit, kShaftSharesUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(static_cast<GLenum>(activeUnit));
    glUseProgram(static_cast<GLuint>(previousProgram));
    glDepthMask(depthWrites);
    glBlendFuncSeparate(static_cast<GLenum>(blends[0]), static_cast<GLenum>(blends[1]),
                        static_cast<GLenum>(blends[2]), static_cast<GLenum>(blends[3]));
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
}

void SceneRenderer::ReleaseSunShaftTargets()
{
    for (int index = 0; index < 2; ++index)
    {
        if (sunShaftTextures[index] != 0)
        {
            glDeleteTextures(1, &sunShaftTextures[index]);
            glDeleteFramebuffers(1, &sunShaftFramebuffers[index]);
            sunShaftTextures[index] = 0;
            sunShaftFramebuffers[index] = 0;
        }
    }
    sunShaftWidth = 0;
    sunShaftHeight = 0;
}

void SceneRenderer::ReleaseSunShafts()
{
    ReleaseSunShaftTargets();
    for (GLuint* program : {&sunShaftWalkProgram, &sunShaftGatherProgram, &sunShaftLayProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
}
