#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

// The weather on the screen itself (ScreenWeather, which a game hands the
// world each frame): a light mist all round the frame that running drops wipe
// clear, and a veil of blown sand at the edges whose grains fly at the screen,
// strike it and bounce off. Drawn over the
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
    // The part of the picture neither reaches: in from the sides, from the top
    // and from the bottom, in heights of the picture. As the shader's own.
    struct Hole
    {
        float side;
        float top;
        float bottom;
    };
    constexpr Hole kMistHole = {0.30f, 0.24f, 0.18f};
    constexpr Hole kSandHole = {0.36f, 0.0f, 0.26f};
    // How many grains there may be at once, in the thickest of it: so many
    // handfuls of eight, each at a place and a moment of its own.
    constexpr int kGrains = 120 * 8;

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
    // Fewer run down the middle, where only the top of the frame shows them.
    float side = smoothstep(0.50, 0.20, min(middle, aspect - middle));
    float turns = u_seconds * speed * (0.7 + 0.6 * its.y) + its.z * 9.0;
    float turn = floor(turns);
    float gone = turns - turn;
    vec3 drop = Hash3(vec2(column + turn * 17.0, seed + 3.0));
    if (drop.x > mix(0.20, 0.60, side))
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
    float wiped = (from.y < 0.0 ? 1.0 : 0.0) * smoothstep(halfWidth, halfWidth * 0.25, abs(from.x)) * (1.0 - up);
    return vec2(head, wiped);
}

void LayMist(vec2 place)
{
    // All round the frame, fuller in its corners.
    vec2 within = max(vec2(1.0) - vec2(SideOf(place) / 0.30, (place.y < 0.5) ? place.y / 0.24 : (1.0 - place.y) / 0.18), 0.0);
    float reach = smoothstep(0.0, 1.0, length(within)) * u_mist;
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

    // The grains that strike the screen, each a small quad: flown in out of the
    // middle, it meets the screen, hops off it up and aside, and falls back into
    // the picture, smaller as it goes. In handfuls, at the edges, by the clock
    // alone: nothing of them is kept.
    const char* kGrainVertexShader = R"GLSL(#version 330 core
uniform vec2 u_targetSize;
uniform float u_seconds;
uniform float u_amount;
out vec2 v_from;
out float v_reach;
out float v_radius;
out float v_shown;
out float v_pale;
flat out vec2 v_along;

float Hash(vec2 cell)
{
    uvec2 whole = uvec2(ivec2(cell) + 40000) * uvec2(1597334673u, 3812015801u);
    return float((whole.x ^ whole.y) * 1597334673u) / 4294967295.0;
}
vec3 Hash3(vec2 cell)
{
    return vec3(Hash(cell), Hash(cell + vec2(71.0, 13.0)), Hash(cell + vec2(-37.0, 151.0)));
}
// As the veil's gusts.
float Gust(float seconds)
{
    float place = seconds * 0.55;
    float within = fract(place);
    within = within * within * within * (within * (within * 6.0 - 15.0) + 10.0);
    return smoothstep(0.25, 0.75, mix(Hash(vec2(floor(place), 4.0)), Hash(vec2(floor(place) + 1.0, 4.0)), within));
}

const float kFliesIn = 0.14;
const float kBouncesFor = 0.56;

// Where a grain is at an age (x, y, in heights of the picture, y down) and how
// large beside what it is on the screen.
vec3 PlaceAt(float age, vec2 struck, vec2 hop, vec2 middle)
{
    if (age < kFliesIn)
    {
        float away = mix(3.4, 1.0, clamp(age / kFliesIn, 0.0, 1.0));
        return vec3(middle + (struck - middle) / away, 1.0 / away);
    }
    float since = age - kFliesIn;
    float away = 1.0 + 1.5 * since;
    vec2 hopped = struck + hop * since + vec2(0.0, 1.35 * since * since);
    // Larger for a moment as it meets the screen, then away from it.
    return vec3(mix(hopped, middle + (hopped - middle) / away, 0.25), (1.0 + 0.45 * exp(-26.0 * since)) / (1.0 + 2.0 * since));
}

void main()
{
    float aspect = u_targetSize.x / u_targetSize.y;
    vec2 middle = vec2(aspect * 0.5, 0.5);
    float handful = float(gl_InstanceID / 8);
    vec3 its = Hash3(vec2(handful, 3.0));
    float period = 0.95 + 0.70 * its.x;
    float turns = u_seconds / period + 7.0 * its.y;
    float turn = floor(turns);
    vec3 thrown = Hash3(vec2(handful + 11.0, turn));
    vec3 where = Hash3(vec2(handful + 500.0, turn));
    vec3 grain = Hash3(vec2(float(gl_InstanceID) + 1000.0, turn));
    vec3 way = Hash3(vec2(float(gl_InstanceID) + 7000.0, turn));

    // Most at the sides, some along the bottom and a few at the top, clear of
    // the middle.
    vec2 struck;
    if (where.z < 0.68)
    {
        float inward = 0.03 + 0.36 * where.x * where.x;
        struck = vec2((thrown.z < 0.5) ? inward : aspect - inward, 0.06 + 0.90 * where.y);
    }
    else
    {
        float across = (where.x - 0.5) * 2.0;
        struck.x = middle.x + sign(across) * mix(0.34, aspect * 0.5, abs(across));
        struck.y = (where.z < 0.92) ? 1.0 - 0.18 * where.y * where.y - 0.02 : 0.02 + 0.13 * where.y;
    }
    struck += (way.xy - 0.5) * vec2(0.075, 0.060);

    float age = (turns - turn) * period - 0.11 * grain.x;
    vec2 outward = normalize(struck - middle + vec2(0.0001, 0.0));
    vec2 hop = 0.16 * outward + vec2(0.95 * (way.y - 0.5), -0.34 - 0.46 * way.z * (0.4 + 0.6 * way.x));
    vec3 now = PlaceAt(age, struck, hop, middle);
    vec3 before = PlaceAt(max(age - 0.012, 0.0), struck, hop, middle);

    float amount = u_amount * (0.60 + 0.60 * Gust((turn - 7.0 * its.y) * period));
    v_shown = smoothstep(0.0, 0.10, 0.85 * amount - thrown.x) * smoothstep(0.0, 0.05, age) *
              smoothstep(kFliesIn + kBouncesFor, kFliesIn + 0.65 * kBouncesFor, age);
    v_radius = (0.0023 + 0.0044 * grain.y * grain.y * grain.y) * now.z;
    v_pale = grain.z;

    // A quad along the way it went in the last hundredth of a second.
    vec2 went = now.xy - before.xy;
    float wentFar = length(went);
    vec2 along = (wentFar > 0.00001) ? went / wentFar : vec2(1.0, 0.0);
    v_along = along;
    v_reach = min(0.5 * wentFar, 3.5 * v_radius);
    vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    float soft = v_radius + 1.5 / u_targetSize.y;
    v_from = corner * vec2(v_reach + soft, soft);
    vec2 place = now.xy - along * v_reach + along * v_from.x + vec2(-along.y, along.x) * v_from.y;
    gl_Position = (v_shown > 0.002 && age > 0.0)
                      ? vec4(place.x / aspect * 2.0 - 1.0, 1.0 - 2.0 * place.y, 0.0, 1.0)
                      : vec4(-2.0, -2.0, 0.0, 1.0);
}
)GLSL";

    const char* kGrainFragmentShader = R"GLSL(#version 330 core
uniform vec2 u_targetSize;
uniform vec3 u_sandColor;
in vec2 v_from;
in float v_reach;
in float v_radius;
in float v_shown;
in float v_pale;
flat in vec2 v_along;
out vec4 FragColor;
void main()
{
    // A streak has a head and thins to its tail, and covers less than a grain.
    float streaks = clamp(v_reach / (3.0 * v_radius), 0.0, 1.0);
    float behind = (v_reach > 0.0) ? clamp(0.5 - 0.5 * v_from.x / (v_reach + v_radius), 0.0, 1.0) : 0.0;
    float radius = v_radius * mix(1.0, 1.0 - 0.75 * behind, streaks);
    vec2 from = vec2(max(abs(v_from.x) - v_reach, 0.0), v_from.y);
    float away = length(from);
    float pixel = 1.0 / u_targetSize.y;
    float covers = smoothstep(radius + 0.8 * pixel, radius - 0.8 * pixel, away) * v_shown *
                   mix(1.0, 0.75 * (1.0 - behind), streaks);
    float roundness = sqrt(max(1.0 - away * away / (radius * radius), 0.0));
    // Round, lit from above and dark beneath, so it is seen over sand as over
    // the sky.
    vec2 local = vec2(sign(v_from.x) * from.x, from.y) / radius;
    float up = -(v_along.y * local.x + v_along.x * local.y);
    vec3 pale = min(u_sandColor * vec3(1.08, 1.30, 1.60), 1.0);
    float lit = clamp(0.30 + 0.45 * up + 0.28 * roundness + 0.50 * (v_pale - 0.5), 0.0, 1.0);
    vec3 color = mix(u_sandColor * vec3(0.79, 0.66, 0.55), pale, lit);
    FragColor = vec4(color * covers, covers);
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
    screenGrainProgram =
        GLProgram::LinkProgramOrNone(kGrainVertexShader, kGrainFragmentShader, "SceneRenderer/screen-grains");
    if (screenWeatherProgram == 0 || screenGrainProgram == 0)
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
    const float seconds = std::isfinite(weather.seconds) ? std::clamp(weather.seconds, 0.0f, 3600.0f) : 0.0f;
    const glm::vec3 sandColor = Color(weather.sandColor);
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_seconds"), seconds);
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_mist"), mist);
    glUniform3fv(glGetUniformLocation(screenWeatherProgram, "u_mistColor"), 1, glm::value_ptr(Color(weather.mistColor)));
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_sand"), sand);
    glUniform1f(glGetUniformLocation(screenWeatherProgram, "u_strikes"), Share(weather.strikes));
    glUniform3fv(glGetUniformLocation(screenWeatherProgram, "u_sandColor"), 1, glm::value_ptr(sandColor));
    glActiveTexture(GL_TEXTURE0 + kSoftUnit);
    glBindTexture(GL_TEXTURE_2D, postBloomTextures[1]);
    glActiveTexture(GL_TEXTURE0 + kPictureUnit);
    glBindTexture(GL_TEXTURE_2D, postColorTexture);
    glBindVertexArray(postVertexArray);

    // The bands along the edges alone: the two sides, and what is between them
    // at the top and at the bottom.
    const float height = static_cast<float>(targetHeight);
    auto inward = [&](float Hole::*edge)
    {
        const float mostIn = std::max((mist > 0.0f) ? kMistHole.*edge : 0.0f, (sand > 0.0f) ? kSandHole.*edge : 0.0f);
        return static_cast<int>(std::ceil(height * mostIn));
    };
    const int side = std::min(inward(&Hole::side), (targetWidth + 1) / 2);
    const int right = std::max(targetWidth - side, side);
    const int top = inward(&Hole::top);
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
    drawBand(right, 0, targetWidth - right, targetHeight);
    drawBand(side, 0, right - side, inward(&Hole::bottom));
    drawBand(side, targetHeight - top, right - side, top);

    // And the grains over it.
    const float strikes = Share(weather.strikes) * sand;
    if (strikes > kLeastShown)
    {
        glDisable(GL_SCISSOR_TEST);
        glUseProgram(screenGrainProgram);
        glUniform2f(glGetUniformLocation(screenGrainProgram, "u_targetSize"), static_cast<float>(targetWidth),
                    static_cast<float>(targetHeight));
        glUniform1f(glGetUniformLocation(screenGrainProgram, "u_seconds"), seconds);
        glUniform1f(glGetUniformLocation(screenGrainProgram, "u_amount"), strikes);
        glUniform3fv(glGetUniformLocation(screenGrainProgram, "u_sandColor"), 1, glm::value_ptr(sandColor));
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, kGrains);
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
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    else
    {
        glDisable(GL_SCISSOR_TEST);
    }
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::ReleaseScreenWeather()
{
    for (GLuint* program : {&screenWeatherProgram, &screenGrainProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
}
