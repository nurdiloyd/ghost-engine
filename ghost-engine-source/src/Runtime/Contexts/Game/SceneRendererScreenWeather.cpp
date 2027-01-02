#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

// The weather on the screen itself (ScreenWeather, which a game hands the
// world each frame): a light mist at the sides that running drops wipe clear,
// and a veil of blown sand at the edges that strikes the screen. Drawn over the
// finished Game view and under the UI layer, as an effect laid along the edges:
// the middle stays clear. What shows through is the picture, taken down to a
// quarter of its size for what is blurred. Only the bands along the edges are
// drawn, and nothing at all is done in a frame that has none of it.
namespace
{
    constexpr int kPictureUnit = 0;
    constexpr int kSoftUnit = 1;
    // Less than this is none.
    constexpr float kLeastShown = 0.004f;
    // How far in from the sides the mist comes, and the part of the picture the
    // sand never reaches: in from the sides, and from the top and the bottom,
    // all in heights of the picture. As the shader's own.
    constexpr float kMistReach = 0.30f;
    constexpr float kSandHoleSide = 0.55f;
    constexpr float kSandHoleTop = 0.28f;

    const char* kScreenVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    const char* kScreenWeatherShader = R"GLSL(#version 330 core
uniform sampler2D u_picture;
uniform sampler2D u_soft;
uniform vec2 u_targetSize;
uniform float u_seconds;
uniform float u_mist;
uniform vec3 u_mistColor;
uniform float u_sand;
uniform float u_strikes;
uniform vec3 u_sandColor;
out vec4 FragColor;

// What is laid over the picture so far, its colour times what it covers.
vec4 laid = vec4(0.0);
void Lay(vec3 color, float share)
{
    share = clamp(share, 0.0, 1.0);
    laid = vec4(color * share + laid.rgb * (1.0 - share), share + laid.a * (1.0 - share));
}

float Hash(vec2 cell)
{
    uvec2 whole = uvec2(ivec2(cell) + 40000) * uvec2(1597334673u, 3812015801u);
    return float((whole.x ^ whole.y) * 1597334673u) / 4294967295.0;
}
vec3 Hash3(vec2 cell)
{
    return vec3(Hash(cell), Hash(cell + vec2(71.0, 13.0)), Hash(cell + vec2(-37.0, 151.0)));
}
float Noise(vec2 place)
{
    vec2 cell = floor(place);
    vec2 within = fract(place);
    within = within * within * within * (within * (within * 6.0 - 15.0) + 10.0);
    return mix(mix(Hash(cell), Hash(cell + vec2(1.0, 0.0)), within.x),
               mix(Hash(cell + vec2(0.0, 1.0)), Hash(cell + vec2(1.0, 1.0)), within.x), within.y);
}
float Cloud(vec2 place)
{
    float sum = 0.0;
    float weight = 0.5;
    for (int octave = 0; octave < 4; ++octave)
    {
        sum += weight * Noise(place);
        place = mat2(1.6, 1.2, -1.2, 1.6) * place + 7.3;
        weight *= 0.5;
    }
    return sum / 0.9375;
}

// A place on the screen is in heights of the picture: x to the right, y down
// from the top.
float aspect = u_targetSize.x / u_targetSize.y;
float SideOf(vec2 place)
{
    return min(place.x, aspect - place.x);
}
vec2 TexelOf(vec2 place)
{
    return clamp(vec2(place.x / aspect, 1.0 - place.y), 0.001, 0.999);
}
vec3 Blurred(vec2 place, float radius)
{
    const int kTaps = 12;
    vec3 sum = vec3(0.0);
    for (int tap = 0; tap < kTaps; ++tap)
    {
        float share = (float(tap) + 0.5) / float(kTaps);
        float turn = float(tap) * 2.39996;
        sum += textureLod(u_soft, TexelOf(place + sqrt(share) * radius * vec2(cos(turn), sin(turn))), 0.0).rgb;
    }
    return sum / float(kTaps);
}

// Drops that run down the screen, one to a column now and then: x where one
// is, y the way it has wiped clear behind it.
vec2 Runners(vec2 place, float columns, float seed, float speed)
{
    float column = floor(place.x * columns);
    vec3 its = Hash3(vec2(column, seed));
    float middle = (column + 0.5 + (its.x - 0.5) * 0.45) / columns;
    float side = min(middle, aspect - middle);
    if (side > 0.36)
    {
        return vec2(0.0);
    }
    float turns = u_seconds * speed * (0.7 + 0.6 * its.y) + its.z * 9.0;
    float turn = floor(turns);
    float gone = turns - turn;
    vec3 drop = Hash3(vec2(column + turn * 17.0, seed + 3.0));
    if (drop.x > 0.62)
    {
        return vec2(0.0);
    }
    float down = -0.06 + 1.5 * (gone + 0.028 * sin(gone * 27.0 + drop.y * 6.0) + 0.012 * sin(gone * 61.0));
    float wander = 0.006 * sin(place.y * 17.0 + drop.y * 40.0) + 0.003 * sin(place.y * 47.0 + drop.z * 9.0);
    vec2 from = place - vec2(middle + wander, down);
    float radius = 0.0075 + 0.0065 * drop.z;
    float head = smoothstep(1.0, 0.1, length(vec2(from.x, from.y * (from.y < 0.0 ? 0.5 : 1.0))) / radius);
    float up = clamp(-from.y / (0.30 + 0.25 * drop.y), 0.0, 1.0);
    float halfWidth = radius * mix(0.75, 0.25, up) * (0.75 + 0.5 * Noise(vec2(column * 9.0, place.y * 60.0)));
    float wiped = (from.y < 0.0 ? 1.0 : 0.0) * smoothstep(halfWidth, halfWidth * 0.25, abs(from.x)) * (1.0 - up) *
                  smoothstep(0.36, 0.2, side);
    return vec2(head, wiped);
}

void LayMist(vec2 place)
{
    float reach = smoothstep(0.30, 0.0, SideOf(place)) * u_mist;
    if (reach <= 0.0)
    {
        return;
    }
    float thick = Cloud(place * vec2(4.0, 5.0) + vec2(0.0, u_seconds * 0.03));
    vec2 water = Runners(place, 14.0, 11.0, 0.085);
    water = max(water, Runners(place + vec2(0.043, 0.0), 17.0, 23.0, 0.06));
    water = max(water, Runners(place + vec2(0.021, 0.0), 19.0, 47.0, 0.07));
    water.y = min(1.0, water.y * 1.8);
    float mist = clamp(reach * (0.55 + 0.9 * thick), 0.0, 1.0) *
                 (1.0 - 0.80 * clamp(water.x + water.y * 1.4, 0.0, 1.0));
    // A drop bends what is behind it a little.
    Lay(texture(u_picture, TexelOf(place + vec2(0.0, -0.012) * water.x)).rgb,
        smoothstep(0.0, 0.35, water.x) * smoothstep(0.0, 0.05, reach));
    vec3 soft = mix(Blurred(place, 0.003 + 0.015 * mist), u_mistColor, 0.34 * mist);
    soft += 0.018 * (Hash(floor(place * 430.0)) - 0.5) * mist;
    Lay(soft, smoothstep(0.0, 0.22, mist));
    laid.rgb += u_mistColor * 0.18 * water.x * smoothstep(0.1, 0.5, reach);
}
)GLSL"
                                       R"GLSL(
vec3 Paler(float share)
{
    return mix(u_sandColor, min(u_sandColor * vec3(1.06, 1.17, 1.32), 1.0), share);
}
// A layer of grains, one to a cell at most, the lit side of each up.
void LayGrains(vec2 cells, float density, float share)
{
    vec2 cell = floor(cells);
    vec3 its = Hash3(cell);
    if (its.x > density)
    {
        return;
    }
    vec2 from = fract(cells) - 0.5 - (its.yz - 0.5) * 0.55;
    float radius = 0.22 + 0.26 * its.y;
    float covers = smoothstep(radius, radius * 0.45, length(from));
    float lit = clamp((0.5 - 0.9 * (from.x * 0.4 + from.y * 0.9)) * 0.7 + its.z * 0.45, 0.0, 1.0);
    Lay(mix(u_sandColor * vec3(0.93, 0.87, 0.83), Paler(1.0), lit), covers * share);
}

// Grains that fly out of the middle toward the eye.
void LayFlying(vec2 place, float amount)
{
    vec2 from = place - vec2(aspect * 0.5, 0.5);
    float outward = length(from);
    float zone = smoothstep(0.42, 0.85, length(from * vec2(0.78, 1.05)) * 1.25);
    if (zone <= 0.0)
    {
        return;
    }
    float turn = atan(from.y, from.x) / 6.2831853 + 0.5;
    for (int layer = 0; layer < 2; ++layer)
    {
        float sectors = (layer == 0) ? 150.0 : 90.0;
        float around = turn * sectors;
        float sector = mod(floor(around), sectors);
        float speed = 2.3 + 2.0 * Hash(vec2(sector, 21.0 + float(layer)));
        float along = log(max(outward, 0.02)) * 3.2 - u_seconds * speed + 40.0 * Hash(vec2(sector, 5.0));
        vec3 its = Hash3(vec2(sector + 300.0 * float(layer), floor(along)));
        if (its.x > 0.16 * amount)
        {
            continue;
        }
        float across = (fract(around) - 0.5 - (its.y - 0.5) * 0.5) / sectors * 6.2831853 * outward;
        float halfWidth = (0.0016 + 0.0022 * its.z) * (0.5 + outward);
        float covers = smoothstep(halfWidth, halfWidth * 0.2, abs(across)) * smoothstep(0.22, 0.02, abs(fract(along) - 0.4));
        Lay(Paler(0.4 + 0.6 * its.y), covers * 0.50 * zone);
    }
}

// Where sand strikes the screen: it bursts flat against it, ragged at its edge
// with a few spurts, and thins as it slides down; its last grains fall off.
void LayStrikes(vec2 place, float amount)
{
    for (int layer = 0; layer < 3; ++layer)
    {
        float cells = (layer == 0) ? 5.0 : (layer == 1) ? 8.0 : 12.0;
        float shift = float(layer) * 3.7;
        vec2 cell = floor(place * cells + shift);
        float period = 1.3 + 0.9 * Hash(cell + 77.0 * float(layer));
        float turns = u_seconds / period + Hash(cell + 13.0) * 9.0;
        vec3 its = Hash3(cell + floor(turns) * 23.0 + 101.0 * float(layer));
        vec2 struck = (cell + 0.5 + (its.yz - 0.5) * 0.35 - shift) / cells;
        float side = SideOf(struck);
        float edge = max(smoothstep(0.42, 0.04, side),
                         smoothstep(0.24, 0.02, 1.0 - struck.y) * smoothstep(0.66, 0.36, side));
        if (its.x > 0.60 * amount * edge)
        {
            continue;
        }
        float age = fract(turns) * period;
        float size = ((layer == 0) ? 0.050 : (layer == 1) ? 0.031 : 0.018) * (0.7 + 0.5 * its.y);
        vec2 from = place - struck - vec2(0.0, 0.030 * age * age);
        float grown = size * (0.35 + 0.65 * (1.0 - exp(-age * 16.0)));
        float turn = atan(from.y, from.x);
        vec2 around = vec2(cos(turn), sin(turn));
        float spurts = 0.65 * Noise(5.0 + 1.1 * around + its.xy * 37.0) + 0.35 * Noise(9.0 + 3.1 * around + its.yx * 53.0);
        float outward = length(from) / (grown * (0.60 + 0.70 * spurts));
        float lasts = exp(-age * 2.6) * smoothstep(1.3, 0.9, age);
        // Thicker in clumps, and worn through as it thins.
        float clumps = Noise(from / size * 3.2 + its.yz * 51.0);
        float body = smoothstep(1.0, 0.35, outward) * smoothstep(0.25, 0.75, clumps + 0.55 * lasts);
        Lay(Paler(0.45 + 0.55 * clumps), body * lasts * 0.85);
        // Turned its own way, so the grains' cells are not seen.
        mat2 turned = mat2(cos(its.y * 6.3), sin(its.y * 6.3), -sin(its.y * 6.3), cos(its.y * 6.3));
        LayGrains(turned * from * ((layer == 2) ? 290.0 : 230.0) + its.yz * 90.0,
                  0.50 * smoothstep(1.55, 0.55, outward) * lasts, 0.9);
    }
}

void LaySand(vec2 place)
{
    float side = SideOf(place);
    float above = 1.0 - place.y;
    // It comes in gusts.
    float gust = smoothstep(0.25, 0.75, Noise(vec2(u_seconds * 0.55, 4.0)));
    float reach = max(smoothstep(0.36, 0.0, side) * smoothstep(1.05, 0.35, above),
                      smoothstep(0.26, 0.0, above) * mix(0.35, 1.0, smoothstep(0.80, 0.40, side)));
    if (reach > 0.0)
    {
        vec2 rolls = vec2(Cloud(place * 2.2 + vec2(u_seconds * 0.10, -u_seconds * 0.06)),
                          Cloud(place * 2.2 + vec2(5.2 - u_seconds * 0.08, u_seconds * 0.07)));
        float thick = Cloud(place * vec2(2.6, 3.4) + 1.9 * rolls + u_seconds * vec2(0.08, 0.03));
        float veil = clamp(reach * (0.25 + 1.5 * smoothstep(0.30, 0.72, thick)), 0.0, 1.0) * u_sand *
                     mix(1.0, 0.72 + 0.38 * gust, min(u_strikes * 4.0, 1.0));
        Lay(Blurred(place, 0.012), smoothstep(0.0, 0.5, veil));
        // Little of it where it is thin, so it has an edge and does not grey
        // the sky behind it.
        float body = veil * smoothstep(0.08, 0.62, veil);
        Lay(Paler(clamp(0.30 + 2.2 * (thick - 0.40), 0.0, 1.0)), body * 0.80);
        LayGrains((place - u_seconds * vec2(0.16, 0.05)) * 300.0, body * 0.22, 0.6);
    }
    float amount = u_strikes * u_sand * (0.25 + 0.95 * gust);
    if (amount > 0.01)
    {
        LayFlying(place, amount);
        LayStrikes(place, amount);
    }
}

void main()
{
    vec2 place = vec2(gl_FragCoord.x, u_targetSize.y - gl_FragCoord.y) / u_targetSize.y;
    if (u_mist > 0.0)
    {
        LayMist(place);
    }
    if (u_sand > 0.0)
    {
        LaySand(place);
    }
    FragColor = laid;
}
)GLSL";

    float Share(float value)
    {
        return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
    }

    glm::vec3 Color(const glm::vec3& color)
    {
        return glm::vec3(Share(color.x), Share(color.y), Share(color.z));
    }
}

bool SceneRenderer::EnsureScreenWeatherProgram()
{
    if (hasScreenWeatherProgramFailed)
    {
        return false;
    }
    if (screenWeatherProgram != 0)
    {
        return true;
    }
    screenWeatherProgram =
        GLProgram::LinkProgramOrNone(kScreenVertexShader, kScreenWeatherShader, "SceneRenderer/screen-weather");
    if (screenWeatherProgram == 0)
    {
        hasScreenWeatherProgramFailed = true;
        LogService::Log("[SceneRenderer] The screen weather's program did not link; none is drawn on the screen.");
        return false;
    }
    return true;
}

bool SceneRenderer::HasScreenWeather(const ScreenWeather& weather)
{
    return Share(weather.mist) > kLeastShown || Share(weather.sand) > kLeastShown;
}

void SceneRenderer::DrawScreenWeather(int targetWidth, int targetHeight, const ScreenWeather& weather)
{
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    // The bloom's own pictures, which nothing reads any more in this frame.
    if (targetWidth <= 0 || targetHeight <= 0 || !EnsureScreenWeatherProgram() ||
        !EnsurePostResources(targetWidth, targetHeight))
    {
        return;
    }
    static_assert(PostBloomLevels >= 2, "The picture is taken down to a quarter in the bloom's first two levels.");
    const float mist = (Share(weather.mist) > kLeastShown) ? Share(weather.mist) : 0.0f;
    const float sand = (Share(weather.sand) > kLeastShown) ? Share(weather.sand) : 0.0f;

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLint scissor[4] = {0, 0, targetWidth, targetHeight};
    glGetIntegerv(GL_SCISSOR_BOX, scissor);
    const GLboolean wasBlending = glIsEnabled(GL_BLEND);
    const GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    const GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);

    // The picture as it is, one sample a pixel, and a quarter of its size.
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glm::ivec2 size(targetWidth, targetHeight);
    GLuint larger = postColorFramebuffer;
    for (int level = 0; level < 2; ++level)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, larger);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postBloomFramebuffers[level]);
        glBlitFramebuffer(0, 0, size.x, size.y, 0, 0, postBloomSizes[level].x, postBloomSizes[level].y,
                          GL_COLOR_BUFFER_BIT, GL_LINEAR);
        size = postBloomSizes[level];
        larger = postBloomFramebuffers[level];
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));

    glViewport(0, 0, targetWidth, targetHeight);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    // Its colours times what they cover, the target's alpha as it was.
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glUseProgram(screenWeatherProgram);
    glUniform1i(glGetUniformLocation(screenWeatherProgram, "u_picture"), kPictureUnit);
    glUniform1i(glGetUniformLocation(screenWeatherProgram, "u_soft"), kSoftUnit);
    glUniform2f(glGetUniformLocation(screenWeatherProgram, "u_targetSize"), static_cast<float>(targetWidth),
                static_cast<float>(targetHeight));
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_seconds"),
                std::isfinite(weather.seconds) ? std::clamp(weather.seconds, 0.0f, 3600.0f) : 0.0f);
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_mist"), mist);
    glUniform3fv(glGetUniformLocation(screenWeatherProgram, "u_mistColor"), 1, glm::value_ptr(Color(weather.mistColor)));
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_sand"), sand);
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_strikes"), Share(weather.strikes));
    glUniform3fv(glGetUniformLocation(screenWeatherProgram, "u_sandColor"), 1, glm::value_ptr(Color(weather.sandColor)));
    glActiveTexture(GL_TEXTURE0 + kSoftUnit);
    glBindTexture(GL_TEXTURE_2D, postBloomTextures[1]);
    glActiveTexture(GL_TEXTURE0 + kPictureUnit);
    glBindTexture(GL_TEXTURE_2D, postColorTexture);
    glBindVertexArray(postVertexArray);

    // The bands along the edges alone: the two sides, and for the sand what is
    // between them at the top and at the bottom.
    const float height = static_cast<float>(targetHeight);
    const int side = std::min(static_cast<int>(std::ceil(height * ((sand > 0.0f) ? kSandHoleSide : kMistReach))),
                              (targetWidth + 1) / 2);
    glEnable(GL_SCISSOR_TEST);
    auto drawBand = [](int left, int bottom, int width, int tall)
    {
        if (width > 0 && tall > 0)
        {
            glScissor(left, bottom, width, tall);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
    };
    drawBand(0, 0, side, targetHeight);
    const int right = std::max(targetWidth - side, side);
    drawBand(right, 0, targetWidth - right, targetHeight);
    if (sand > 0.0f)
    {
        const int band = static_cast<int>(std::ceil(height * kSandHoleTop));
        drawBand(side, 0, right - side, band);
        drawBand(side, targetHeight - band, right - side, band);
    }

    glBindVertexArray(0);
    glActiveTexture(GL_TEXTURE0 + kSoftUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + kPictureUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    if (!wasBlending)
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
    if (!wasScissoring)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::ReleaseScreenWeather()
{
    if (screenWeatherProgram != 0)
    {
        GLProgram::ReleaseProgram(screenWeatherProgram);
        screenWeatherProgram = 0;
    }
}
