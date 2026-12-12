#include "Contexts/Game/PathTracer.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/ToneCurveGlsl.h"
#include "Contexts/Services/RayTracingService.h"
#include "Contexts/Services/TimeService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace
{
    // The units the composite reads its two surfaces from: clear of unit 0,
    // which the editor's GUI and every renderer leave active, and of the
    // shadow map's 1.
    constexpr int kColorUnit = 2;
    constexpr int kDepthUnit = 3;
    constexpr int kRealTimeUnit = 4;
    // The bloom chain's, read by the composite and passed down and up it.
    constexpr int kBloomUnit = 6;
    // The real-time picture's albedo and the screen's (photoreal.md M4a).
    constexpr int kTracedAlbedoUnit = 7;
    constexpr int kScreenAlbedoUnit = 8;
    constexpr int kScreenObjectsUnit = 9;
    // The screen's depth, for the aerial perspective (photoreal.md M6a),
    // beside its two tables' units (AerialPerspectiveGlsl).
    constexpr int kScreenDepthUnit = 12;

    // The bloom's first step (PathTracer::BuildBloom): half the target's size,
    // each pixel four two-by-two blocks of the picture weighted by Karis's
    // 1 / (1 + luma), in linear light as the composite would show it.
    const char* kBloomPrefilterShader = R"GLSL(#version 330 core
uniform sampler2DRect u_color;
uniform sampler2DRect u_realTime;
uniform int u_hasRealTime;
uniform ivec2 u_targetSize;
out vec4 FragColor;
vec3 LightAt(ivec2 texel)
{
    texel = clamp(texel, ivec2(0), u_targetSize - 1);
    vec4 traced = texelFetch(u_color, texel);
    vec3 still = traced.rgb * traced.a;
    if (u_hasRealTime == 0)
    {
        return still;
    }
    vec4 realTime = texelFetch(u_realTime, texel);
    return (1.0 - realTime.a) * realTime.rgb + realTime.a * still;
}
void main()
{
    ivec2 base = ivec2(gl_FragCoord.xy) * 2;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int block = 0; block < 4; ++block)
    {
        ivec2 corner = base + ivec2((block & 1) * 2 - 1, (block >> 1) * 2 - 1);
        vec3 average = 0.25 * (LightAt(corner) + LightAt(corner + ivec2(1, 0)) + LightAt(corner + ivec2(0, 1)) +
                               LightAt(corner + ivec2(1, 1)));
        float karis = 1.0 / (1.0 + dot(average, vec3(0.2126, 0.7152, 0.0722)));
        sum += average * karis;
        weight += karis;
    }
    FragColor = vec4(sum / max(weight, 1e-6), 1.0);
}
)GLSL";

    // Each level after: the one above it halved, four bilinear taps around
    // each pixel's centre (a four-by-four box of the level above).
    const char* kBloomDownsampleShader = R"GLSL(#version 330 core
uniform sampler2D u_source;
uniform vec2 u_texelSize;
out vec4 FragColor;
void main()
{
    vec2 centre = gl_FragCoord.xy * 2.0 * u_texelSize;
    vec3 sum = texture(u_source, centre + vec2(-1.0, -1.0) * u_texelSize).rgb +
               texture(u_source, centre + vec2(1.0, -1.0) * u_texelSize).rgb +
               texture(u_source, centre + vec2(-1.0, 1.0) * u_texelSize).rgb +
               texture(u_source, centre + vec2(1.0, 1.0) * u_texelSize).rgb;
    FragColor = vec4(sum * 0.25, 1.0);
}
)GLSL";

    // And back up: the level below, through a three-by-three tent, added to
    // the level above (the blend is additive).
    const char* kBloomUpsampleShader = R"GLSL(#version 330 core
uniform sampler2D u_source;
uniform vec2 u_texelSize;
uniform vec2 u_destinationSize;
out vec4 FragColor;
void main()
{
    vec2 uv = gl_FragCoord.xy / u_destinationSize;
    vec3 sum = 4.0 * texture(u_source, uv).rgb;
    sum += 2.0 * (texture(u_source, uv + vec2(u_texelSize.x, 0.0)).rgb + texture(u_source, uv - vec2(u_texelSize.x, 0.0)).rgb +
                  texture(u_source, uv + vec2(0.0, u_texelSize.y)).rgb + texture(u_source, uv - vec2(0.0, u_texelSize.y)).rgb);
    sum += texture(u_source, uv + u_texelSize).rgb + texture(u_source, uv - u_texelSize).rgb +
           texture(u_source, uv + vec2(u_texelSize.x, -u_texelSize.y)).rgb +
           texture(u_source, uv + vec2(-u_texelSize.x, u_texelSize.y)).rgb;
    FragColor = vec4(sum / 16.0, 1.0);
}
)GLSL";

    // A window depth stamp is a float: frame numbers are taken modulo this, the
    // largest run of whole numbers an R32F holds exactly.
    constexpr unsigned long long kStampModulus = 1ull << 24;

    // A still picture's band is never thinner than this many rows; its GPU
    // time is what the rest of the frame leaves of the budget (D7).
    constexpr int kThinnestBand = 16;

    // The bounces a still picture is traced with when none is pinned.
    constexpr unsigned int kStillBounces = 2;
    // The samples over which a still picture fades in from the real-time one
    // it starts from (the noise of 64 samples is about a quarter of one's).
    constexpr unsigned int kBlendSamples = 64;
    // The frames in a row a real-time picture is shown again while nothing
    // in it changes, before the picture is still: in Play the world moves in
    // whole 1/60 s physics steps, so on a faster display a frame now and
    // then steps nothing, and a still picture started there would be let go
    // of, and the history with it, the next frame. Four is 33 ms at 120 Hz.
    constexpr int kHeldFrames = 4;

    // The traced size's scale against the target, per axis (D7): MetalFX
    // scales by at most 3, and a scaler made for one scale is sharper than one
    // for all of them (M4's research).
    constexpr int kScaleStepCount = 6;
    constexpr float kScaleSteps[kScaleStepCount] = {1.0f / 3.0f, 0.4f, 0.5f, 0.6f, 0.75f, 1.0f};
    // What one more bounce is expected to add, as a share of the trace stage's
    // time.
    constexpr double kBounceTraceShare = 0.6;
    // How long a quality the display could not keep up with is not gone back
    // to, in swaps (5 s at 120 Hz): a frame that fits the budget can still
    // miss the period where vsync rounds it up to two refreshes, and the
    // work rule alone would step back up into it.
    constexpr unsigned int kMissedQualitySwaps = 600;

    // The value a share of the last `count` values are at or under (0.5 the
    // median), or of all of them when there are fewer; 0 for none.
    double ShareOfLast(const std::vector<double>& values, size_t count, double share)
    {
        if (values.empty())
        {
            return 0.0;
        }
        size_t taken = std::min(count, values.size());
        std::vector<double> last(values.end() - static_cast<std::ptrdiff_t>(taken), values.end());
        size_t at = std::min(static_cast<size_t>(share * static_cast<double>(last.size())), last.size() - 1);
        std::nth_element(last.begin(), last.begin() + static_cast<std::ptrdiff_t>(at), last.end());
        return last[at];
    }

    double MedianOfLast(const std::vector<double>& values, size_t count)
    {
        return ShareOfLast(values, count, 0.5);
    }

    // How a still band's share of the budget follows the frames it made
    // (M5): smaller by this when the slowest one in twenty of the last 32
    // was past the target period, larger by this when it was well inside it,
    // between these. What the rest of the frame and the band's own work do
    // not show — GL's own GPU work after the picture, the trace's spread —
    // is in those frames.
    constexpr double kBandShrink = 0.97;
    constexpr double kBandGrow = 1.01;
    constexpr double kBandScaleLeast = 0.5;

    // The Halton sequence's point `index` in `base`: the real-time frames'
    // jitter.
    float Halton(unsigned int index, unsigned int base)
    {
        float result = 0.0f;
        float fraction = 1.0f;
        while (index > 0)
        {
            fraction /= static_cast<float>(base);
            result += fraction * static_cast<float>(index % base);
            index /= base;
        }
        return result;
    }

    // What the target holds where nothing is hit, as linear light the
    // composite turns back into it: decoded, the tone curve undone (the
    // knee at 0.8, the roll-off above it), the exposure taken out.
    // AgX undone (ToneCurveGlsl's ToneMapAgx, step by step backwards): the
    // 2.2 power and the outset taken back, the sigmoid's polynomial inverted
    // by bisection (it rises over its whole range), the log and the inset.
    glm::vec3 UndoAgx(const glm::vec3& shown)
    {
        const glm::mat3 inset(0.842479062253094f, 0.0423282422610123f, 0.0423756549057051f, 0.0784335999999992f,
                              0.878468636469772f, 0.0784336f, 0.0792237451477643f, 0.0791661274605434f,
                              0.879142973793104f);
        const float minimumEv = -12.47393f;
        const float maximumEv = 4.026069f;
        glm::vec3 encoded = glm::pow(glm::max(shown, glm::vec3(0.0f)), glm::vec3(1.0f / 2.2f));
        // The outset is the inset's inverse, so undoing it is the inset.
        glm::vec3 curved = inset * encoded;
        glm::vec3 logarithm;
        for (int channel = 0; channel < 3; ++channel)
        {
            float low = 0.0f;
            float high = 1.0f;
            for (int step = 0; step < 40; ++step)
            {
                float middle = 0.5f * (low + high);
                float x2 = middle * middle;
                float x4 = x2 * x2;
                float value = 15.5f * x4 * x2 - 40.14f * x4 * middle + 31.96f * x4 - 6.868f * x2 * middle +
                              0.4298f * x2 + 0.1191f * middle - 0.00232f;
                if (value < curved[channel])
                {
                    low = middle;
                }
                else
                {
                    high = middle;
                }
            }
            logarithm[channel] = minimumEv + 0.5f * (low + high) * (maximumEv - minimumEv);
        }
        return glm::inverse(inset) * glm::exp2(logarithm);
    }

    // The camera's look (Sands E27) is taken back first, as the composite
    // applies it last.
    glm::vec3 BackgroundLight(const glm::vec3& encoded, float exposure, int toneMapping, const CameraLook& look)
    {
        auto decode = [](float value)
        {
            value = std::clamp(value, 0.0f, 1.0f);
            return (value <= 0.04045f) ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
        };
        glm::vec3 unlooked = CameraLooks::Undo(encoded, look);
        glm::vec3 shown(decode(unlooked.r), decode(unlooked.g), decode(unlooked.b));
        if (toneMapping == ToneCurveGlsl::CurveAgx)
        {
            return UndoAgx(shown) / std::max(exposure, 1e-6f);
        }
        float brightest = std::max(shown.r, std::max(shown.g, shown.b));
        constexpr float kToneKnee = 0.8f;
        if (brightest > kToneKnee)
        {
            float rolled = std::min(brightest, 0.9999f);
            float beyond = -std::log(1.0f - (rolled - kToneKnee) / (1.0f - kToneKnee));
            float before = kToneKnee + (1.0f - kToneKnee) * beyond;
            shown *= before / brightest;
        }
        return shown / std::max(exposure, 1e-6f);
    }

    // One triangle over the whole target, made from the vertex's index.
    const char* kFullTargetVertexShader = R"GLSL(
#version 330 core
void main()
{
    vec2 corners[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    const char* kGlslVersion = "#version 330 core\n";

    // The traced picture, a texel to a pixel (rows bottom-up on both sides).
    // Exposure and the tone curve as the object shader applies them, encoded
    // once; blended over the target by coverage, and nothing at all where
    // nothing is covered, so the background raster drew stays as it was.
    //
    // A still picture fades in over the real-time picture it starts from
    // (M4): `u_realTime` holds that one, with its background in it, and in
    // its alpha how much of the still picture is shown. Both are tone-mapped
    // and encoded first, then mixed, so the still picture's coverage still
    // blends over the background as raster's edges do; once it is shown
    // whole, or with no real-time picture, or for the front layer, this is
    // the still picture alone, as it always was.
    const char* kCompositeBody = R"GLSL(
uniform sampler2DRect u_color;
uniform sampler2DRect u_depth;
uniform sampler2DRect u_realTime;
uniform int u_hasRealTime;
uniform float u_exposure;
uniform int u_toneMapping;
// The camera's bloom (photoreal.md M2b): the chain BuildBloom made, its sum
// of levels times u_bloomScale, mixed in by u_bloomStrength before the curve.
uniform sampler2D u_bloom;
uniform float u_bloomStrength;
uniform float u_bloomScale;
uniform vec2 u_targetSize;
// The texture the traced size could not hold, put back (photoreal.md M4a):
// the real-time picture times the screen's albedo over its own albedo scaled
// up as it was. Where the two agree — a flat colour, an edge both blend, a
// texture the scaler has gathered whole — that is 1, and nothing changes.
// Each is lifted a little first, so a near-black albedo divides nothing into
// noise, and the ratio is held to a quarter to four times. Not at an
// entity's edge (a pixel whose number, u_screenObjects, a neighbour does not
// share): there the two blend the same colours by coverages a subpixel apart,
// and their ratio is no texture's. Nor on a mirror-like surface (a negative
// number): the tracer's albedo there is the mirror image's (M4b).
uniform sampler2DRect u_tracedAlbedo;
uniform sampler2D u_screenAlbedo;
uniform sampler2D u_screenObjects;
bool IsEdge(ivec2 texel)
{
    float here = texelFetch(u_screenObjects, texel, 0).r;
    if (here < 0.0)
    {
        return true;
    }
    ivec2 last = textureSize(u_screenObjects, 0) - 1;
    float left = texelFetch(u_screenObjects, ivec2(max(texel.x - 1, 0), texel.y), 0).r;
    float right = texelFetch(u_screenObjects, ivec2(min(texel.x + 1, last.x), texel.y), 0).r;
    float down = texelFetch(u_screenObjects, ivec2(texel.x, max(texel.y - 1, 0)), 0).r;
    float up = texelFetch(u_screenObjects, ivec2(texel.x, min(texel.y + 1, last.y)), 0).r;
    return abs(left - here) + abs(right - here) + abs(down - here) + abs(up - here) > 0.001;
}
uniform int u_hasDetail;
// The air between the camera and each pixel (photoreal.md M6a), at the
// depth raster drew there, as the object shader lays it over a raster
// surface; none where nothing was drawn, the sky, which has its air in it.
uniform sampler2D u_screenDepth;
uniform mat4 u_inverseViewProjection;
uniform vec3 u_eyePosition;
vec3 ThroughTheAir(vec3 light, ivec2 texel)
{
    if (u_hasAerialPerspective == 0)
    {
        return light;
    }
    float depth = texelFetch(u_screenDepth, texel, 0).r;
    if (depth >= 1.0)
    {
        return light;
    }
    vec2 ndc = (vec2(texel) + 0.5) / u_targetSize * 2.0 - 1.0;
    vec4 point = u_inverseViewProjection * vec4(ndc, depth * 2.0 - 1.0, 1.0);
    return AerialPerspective(light, point.xyz / point.w, u_eyePosition);
}
out vec4 FragColor;
vec3 Shown(vec3 light)
{
    if (u_bloomStrength > 0.0)
    {
        vec3 spread = texture(u_bloom, gl_FragCoord.xy / u_targetSize).rgb * u_bloomScale;
        light = mix(light, spread, u_bloomStrength);
    }
    return WithLook(EncodeSrgb(clamp(ToneMapWith(max(light, vec3(0.0)) * u_exposure, u_toneMapping), 0.0, 1.0)));
}
void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    vec4 traced = texelFetch(u_color, texel);
    traced.rgb = ThroughTheAir(traced.rgb, texel);
    float stillShare = 1.0;
    vec4 realTime = vec4(0.0);
    if (u_hasRealTime == 1)
    {
        realTime = texelFetch(u_realTime, texel);
        stillShare = realTime.a;
        if (u_hasDetail == 1 && !IsEdge(texel))
        {
            vec3 traced = texelFetch(u_tracedAlbedo, texel).rgb;
            vec3 screen = texelFetch(u_screenAlbedo, texel, 0).rgb;
            vec3 detail = (screen + 0.02) / (max(traced, vec3(0.0)) + 0.02);
            realTime.rgb *= clamp(detail, 0.25, 4.0);
        }
        realTime.rgb = ThroughTheAir(realTime.rgb, texel);
    }
    if (stillShare >= 1.0)
    {
        if (traced.a <= 0.0)
        {
            discard;
        }
        FragColor = vec4(Shown(traced.rgb), traced.a);
    }
    else
    {
        vec3 still = (traced.a > 0.0) ? Shown(traced.rgb) : vec3(0.0);
        float alpha = 1.0 - stillShare * (1.0 - traced.a);
        if (alpha <= 0.0)
        {
            discard;
        }
        FragColor = vec4(((1.0 - stillShare) * Shown(realTime.rgb) + stillShare * traced.a * still) / alpha, alpha);
    }
    gl_FragDepth = texelFetch(u_depth, texel).r;
}
)GLSL";

    // The stamp check: drawn into one pixel with every write masked, so it
    // changes nothing; it passes, and is counted, only when the stamp is not
    // the one this frame wrote.
    const char* kStampFragmentShader = R"GLSL(
#version 330 core
uniform sampler2DRect u_depth;
uniform int u_stampRow;
uniform float u_expected;
out vec4 FragColor;
void main()
{
    if (texelFetch(u_depth, ivec2(0, u_stampRow)).r == u_expected)
    {
        discard;
    }
    FragColor = vec4(1.0);
}
)GLSL";

    // The window depth, 0 to 1, of a point `meters` ahead of a camera with
    // this projection.
    float WindowDepthAhead(const glm::mat4& projection, float meters)
    {
        glm::vec4 clip = projection * glm::vec4(0.0f, 0.0f, -meters, 1.0f);
        if (clip.w <= 0.0f)
        {
            return 1.0f;
        }
        return glm::clamp(0.5f * (clip.z / clip.w) + 0.5f, 0.0f, 1.0f);
    }
}

PathTracer::PathTracer()
{
    Contexts::Get<RayTracingService>()->SetTracerReport(this, [this]()
    {
        return Describe();
    });
}

PathTracer::~PathTracer()
{
    RayTracingService* service = Contexts::Get<RayTracingService>();
    service->ClearTracerReport(this);

    // Every frame in flight finished before the surfaces go, and what the GPU
    // said of them read: a frame it stopped as a reload came still turns the
    // tracer off, or the next game's would trace again.
    if (backend != nullptr)
    {
        std::string failure = FinishBackend(*backend);
        if (!failure.empty())
        {
            service->TurnOffForSession(failure);
        }
    }
    backend.reset();
    for (StampQuery& query : stampQueries)
    {
        if (query.name != 0)
        {
            glDeleteQueries(1, &query.name);
        }
    }
    if (emptyVertexArray != 0)
    {
        glDeleteVertexArrays(1, &emptyVertexArray);
    }
    if (compositeProgram != 0)
    {
        GLProgram::ReleaseProgram(compositeProgram);
    }
    if (stampProgram != 0)
    {
        GLProgram::ReleaseProgram(stampProgram);
    }
    for (GLuint program : {bloomPrefilterProgram, bloomDownsampleProgram, bloomUpsampleProgram})
    {
        if (program != 0)
        {
            GLProgram::ReleaseProgram(program);
        }
    }
    for (int level = 0; level < kBloomLevels; ++level)
    {
        if (bloomFramebuffers[level] != 0)
        {
            glDeleteFramebuffers(1, &bloomFramebuffers[level]);
        }
        if (bloomTextures[level] != 0)
        {
            glDeleteTextures(1, &bloomTextures[level]);
        }
    }
}

void PathTracer::BuildBloom(GLuint color, GLuint realTime, int width, int height)
{
    if (bloomPrefilterProgram == 0 || bloomDownsampleProgram == 0 || bloomUpsampleProgram == 0)
    {
        return;
    }
    // The levels, made again for a new target size.
    if (width != bloomTargetWidth || height != bloomTargetHeight)
    {
        for (int level = 0; level < kBloomLevels; ++level)
        {
            if (bloomTextures[level] == 0)
            {
                glGenTextures(1, &bloomTextures[level]);
                glGenFramebuffers(1, &bloomFramebuffers[level]);
            }
            bloomWidths[level] = std::max(width >> (level + 1), 1);
            bloomHeights[level] = std::max(height >> (level + 1), 1);
            glActiveTexture(GL_TEXTURE0 + kBloomUnit);
            glBindTexture(GL_TEXTURE_2D, bloomTextures[level]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, bloomWidths[level], bloomHeights[level], 0, GL_RGBA, GL_FLOAT,
                         nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        bloomTargetWidth = width;
        bloomTargetHeight = height;
    }

    // What this changes, to put back.
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    GLint viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    GLint sourceFactor = GL_ONE;
    GLint destinationFactor = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceFactor);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationFactor);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBindVertexArray(emptyVertexArray);

    // Down: the picture into level 0, then each level into the next.
    glActiveTexture(GL_TEXTURE0 + kColorUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, color);
    glActiveTexture(GL_TEXTURE0 + kRealTimeUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, realTime);
    glBindFramebuffer(GL_FRAMEBUFFER, bloomFramebuffers[0]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTextures[0], 0);
    glViewport(0, 0, bloomWidths[0], bloomHeights[0]);
    glUseProgram(bloomPrefilterProgram);
    glUniform2i(locBloomPrefilterTargetSize, width, height);
    glUniform1i(locBloomPrefilterHasRealTime, (realTime != 0) ? 1 : 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glUseProgram(bloomDownsampleProgram);
    glActiveTexture(GL_TEXTURE0 + kBloomUnit);
    for (int level = 1; level < kBloomLevels; ++level)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, bloomFramebuffers[level]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTextures[level], 0);
        glViewport(0, 0, bloomWidths[level], bloomHeights[level]);
        glBindTexture(GL_TEXTURE_2D, bloomTextures[level - 1]);
        glUniform2f(locBloomDownsampleTexelSize, 1.0f / bloomWidths[level - 1], 1.0f / bloomHeights[level - 1]);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    // Up: each level, through the tent, added onto the one above it.
    glUseProgram(bloomUpsampleProgram);
    GLint destinationSize = glGetUniformLocation(bloomUpsampleProgram, "u_destinationSize");
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int level = kBloomLevels - 2; level >= 0; --level)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, bloomFramebuffers[level]);
        glViewport(0, 0, bloomWidths[level], bloomHeights[level]);
        glBindTexture(GL_TEXTURE_2D, bloomTextures[level + 1]);
        glUniform2f(locBloomUpsampleTexelSize, 1.0f / bloomWidths[level + 1], 1.0f / bloomHeights[level + 1]);
        glUniform2f(destinationSize, static_cast<float>(bloomWidths[level]), static_cast<float>(bloomHeights[level]));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glBlendFunc(static_cast<GLenum>(sourceFactor), static_cast<GLenum>(destinationFactor));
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
}

bool PathTracer::CanTrace() const
{
    return Contexts::Get<RayTracingService>()->CanTrace();
}

bool PathTracer::Render(PathTracedFrame& frame)
{
    if (frame.targetWidth <= 0 || frame.targetHeight <= 0 || !CanTrace() || !EnsurePrograms())
    {
        return false;
    }
    if (backend == nullptr)
    {
        // Asked once: a machine whose backend cannot be made draws raster.
        if (hasTriedBackend)
        {
            return false;
        }
        hasTriedBackend = true;
        backend = CreateBackend();
        if (backend == nullptr)
        {
            return false;
        }
    }

    CollectStampAnswers();

    // A frame the GPU stopped (a timeout, a fault) turns the tracer off until
    // the application restarts: macOS takes the GPU from a process whose work
    // it keeps stopping, and the editor draws with it too.
    RayTracingService* service = Contexts::Get<RayTracingService>();
    std::string failure = TakeFailure(*backend);
    if (!failure.empty())
    {
        service->TurnOffForSession(failure);
        if (isServingRequest)
        {
            service->FailRenderRequest(this, failure);
            isServingRequest = false;
            requestedSamples = 0;
        }
        return false;
    }
    // What the GPU says the finished frames took: the real-time ones steer
    // the quality, after the frames that ran at the quality before.
    // Each timed frame against what its whole frame took (D7 covers the
    // whole frame): the rest of a frame is what the tracer's GPU time leaves
    // out, the frame's work where TimeService has it, the tracer's alone
    // where it does not.
    TimeService* timeService = Contexts::Get<TimeService>();
    auto keepLast = [](std::vector<double>& values, size_t count)
    {
        if (values.size() > count)
        {
            values.erase(values.begin(), values.end() - static_cast<std::ptrdiff_t>(count));
        }
    };
    for (const StageTimes& times : TakeStageTimes(*backend))
    {
        lastStageTimes = times;
        double workMilliseconds = 0.0;
        double intervalMilliseconds = 0.0;
        bool knowsFrame = timeService->ReadFrame(times.swap, workMilliseconds, intervalMilliseconds);
        if (knowsFrame && workMilliseconds >= times.total)
        {
            controller.restMilliseconds.push_back(workMilliseconds - times.total);
            keepLast(controller.restMilliseconds, 64);
        }
        if (!times.isRealTime)
        {
            if (times.rows > 0 && times.trace > 0.0)
            {
                stillOverheadMilliseconds.push_back(std::max(times.total - times.trace, 0.0));
                keepLast(stillOverheadMilliseconds, 16);
                if (knowsFrame)
                {
                    stillIntervalMilliseconds.push_back(intervalMilliseconds);
                    keepLast(stillIntervalMilliseconds, 32);
                }
            }
            if (times.rows > 0 && times.trace > 0.0)
            {
                stillRowMilliseconds.push_back(times.trace / static_cast<double>(times.rows));
                keepLast(stillRowMilliseconds, 16);
            }
            if (times.rows > 0 && times.trace > 0.0 && times.picture == picture)
            {
                double perRow = times.trace / static_cast<double>(times.rows);
                int last = std::min(times.rowStart + times.rows, static_cast<int>(rowCostMilliseconds.size()));
                for (int row = std::max(times.rowStart, 0); row < last; ++row)
                {
                    rowCostMilliseconds[static_cast<size_t>(row)] = perRow;
                }
            }
            continue;
        }
        if (controller.observationsToSkip > 0)
        {
            --controller.observationsToSkip;
            continue;
        }
        controller.frameMilliseconds.push_back(knowsFrame ? std::max(workMilliseconds, times.total) : times.total);
        controller.scalingMilliseconds.push_back(times.trace + times.denoise + times.recombine + 0.5 * times.scaler);
        controller.traceMilliseconds.push_back(times.trace);
        controller.intervalMilliseconds.push_back(knowsFrame ? intervalMilliseconds : times.total);
        keepLast(controller.frameMilliseconds, 64);
        keepLast(controller.scalingMilliseconds, 64);
        keepLast(controller.traceMilliseconds, 64);
        keepLast(controller.intervalMilliseconds, 64);
    }
    const RayTracingService::DebugSettings& debug = service->GetDebugSettings();
    const RayTracingService::QualitySettings& quality = service->GetQualitySettings();
    bool isTestPattern = debug.testPattern;
    unsigned int stillBounces = (quality.bounces >= 0) ? static_cast<unsigned int>(quality.bounces) : kStillBounces;

    // A render_frames request starts the picture again and holds it at its
    // samples; so does anything in the picture changing, which also lets go of
    // a held one.
    if (isServingRequest && !service->IsServingRenderRequest(this))
    {
        // Answered or refused elsewhere (the service's patience ran out).
        isServingRequest = false;
        requestedSamples = 0;
    }
    unsigned int requestedCount = 0;
    unsigned int requestedSeed = 0;
    bool startsRequest = service->TakeRenderRequest(this, requestedCount, requestedSeed);
    if (startsRequest)
    {
        isServingRequest = true;
        requestedSamples = requestedCount;
        awaitedCommandBuffers = 0;
    }
    // The scene's hash, then the picture's: the scene's and how many frames
    // were not its picture for want of a structure (M5: traced with another
    // standing in, or left to raster), which a picture moves on from once
    // the structures are its own.
    unsigned long long sceneHash = FrameHash(frame, quality.seed, stillBounces, isTestPattern);
    unsigned long long hash = sceneHash ^ (IncompleteFrames(*backend) * 0x9E3779B97F4A7C15ull);
    bool sceneChanged = sceneHash != stillSceneHash;
    // A picture unlike the last frame's is a moving one: it is drawn real
    // time, one sample denoised and scaled, where the tracer can scale it
    // (M4); a picture like the last gathers samples, still — as one a
    // request is gathering does when only its structures moved on. The
    // first picture is a new one too: its first sample traced whole cost a
    // city 100 ms in one frame (M5).
    bool moved = (hash != stillHash || lastPairIndex < 0) && (sceneChanged || !isServingRequest);
    if (hash != stillHash || startsRequest || lastPairIndex < 0)
    {
        if (sceneChanged && !startsRequest && lastPairIndex >= 0)
        {
            // A picture that changes before its samples are on screen is not
            // the picture asked for: the request is refused rather than
            // started again, and a held picture lets go.
            if (isServingRequest)
            {
                service->FailRenderRequest(this, "the picture changed before its " + std::to_string(requestedSamples) +
                                                     " samples were on screen");
                isServingRequest = false;
            }
            requestedSamples = 0;
        }
        stillHash = hash;
        stillSceneHash = sceneHash;
        samplesInPicture = 0;
        rowsInSample = 0;
        blendCap = kBlendSamples;
        // A request's samples started again are awaited again.
        awaitedCommandBuffers = 0;
        ++picture;
        rowCostMilliseconds.assign(static_cast<size_t>(std::max(frame.targetHeight, 0)), 0.0);
        // What a row costs lately is a first guess at a new picture's rows
        // at the same width, and at no other.
        if (frame.targetWidth != stillRowWidth)
        {
            stillRowMilliseconds.clear();
            stillRowWidth = frame.targetWidth;
        }
    }
    unsigned int sampleLimit = (requestedSamples > 0) ? requestedSamples : quality.samplesWhenStill;

    glm::mat4 viewProjection = frame.projection * frame.view;
    unsigned int appFrame = Contexts::Get<TimeService>()->GetFrameCount();
    bool isRealTime = false;
    int tracedWidth = 0;
    int tracedHeight = 0;
    if (moved && !isTestPattern && !startsRequest)
    {
        Steer(frame.targetWidth, frame.targetHeight);
        TracedSize(controller.step, frame.targetWidth, frame.targetHeight, tracedWidth, tracedHeight);
        isRealTime = CanScale(*backend, tracedWidth, tracedHeight, frame.targetWidth, frame.targetHeight);
        if (!isRealTime)
        {
            // No upscaler for the size yet (it is being made, a fraction of a
            // second): the moving picture is drawn raster until there is.
            isWaitingForScaler = true;
            scalerWaitHash = hash;
            scalerWaitAppFrame = appFrame;
            scalerWaitFrames = 0;
            RememberWhereThingsAre(frame, viewProjection);
            return false;
        }
    }
    // A frame like the one just drawn raster for want of an upscaler, right
    // after it, is raster too, for a few frames (as a real-time picture is
    // held), rather than a whole still sample the next moving frame drops.
    if (!moved && !startsRequest && !isServingRequest && !isTestPattern && isWaitingForScaler &&
        scalerWaitHash == hash && scalerWaitAppFrame + 1 == appFrame && scalerWaitFrames < kHeldFrames &&
        samplesInPicture == 0 && rowsInSample == 0)
    {
        ++scalerWaitFrames;
        scalerWaitAppFrame = appFrame;
        RememberWhereThingsAre(frame, viewProjection);
        return false;
    }
    isWaitingForScaler = false;

    // The test pattern is drawn every frame, as the stamp check wants; a
    // real-time frame always; a still picture until it has all its samples,
    // and after that drawn again from the surfaces that hold it, with
    // nothing dispatched — but for one frame that writes it again, shown
    // whole, when it was held short of its fade-in. Right after a real-time
    // frame, a frame whose picture is the same shows it again for a few
    // frames, dispatching nothing, before the still picture starts
    // (kHeldFrames). The real-time picture holds the background at the
    // exposure it was traced with, so another exposure neither holds it nor
    // fades from it.
    bool followsRealTime = hasRealTimeFrame && lastContinuousAppFrame + 1 == appFrame;
    bool hasRealTimePicture = hasRealTimeFrame && realTimeHash == stillHash && realTimeExposure == frame.exposure;
    bool holdsRealTime = !isRealTime && !moved && !startsRequest && !isServingRequest && !isTestPattern &&
                         followsRealTime && hasRealTimePicture && samplesInPicture == 0 && rowsInSample == 0 &&
                         heldFrames < kHeldFrames;
    // (A limit lowered in the middle of a sample leaves its rows traced so far
    // as they are: the resolve counts them as having one sample more.)
    bool showsWhole = !isTestPattern && !isRealTime && samplesInPicture >= sampleLimit && samplesInPicture > 0 &&
                      hasRealTimePicture && lastBlendSamples > samplesInPicture;
    bool samplesThisFrame = !holdsRealTime &&
                            (isTestPattern || isRealTime || samplesInPicture < sampleLimit || showsWhole);
    if (holdsRealTime)
    {
        ++heldFrames;
        ++framesHeld;
    }
    if (samplesThisFrame)
    {
        ++frameNumber;
        TraceRequest request;
        request.width = frame.targetWidth;
        request.height = frame.targetHeight;
        request.pairIndex = static_cast<int>(frameNumber % 2);
        request.stamp = static_cast<float>(frameNumber % kStampModulus);
        request.skipScheduledWait = debug.skipScheduledWait;
        request.isTestPattern = isTestPattern;
        request.testDepth = WindowDepthAhead(frame.projection, debug.testDepthMeters);
        request.busyIterations = debug.busyIterations;
        request.failsOnce = !isTestPattern && service->TakeFailureInjection();
        request.probes = !isTestPattern && service->TakeProbeRequest();
        request.frame = &frame;
        request.seed = quality.seed;
        request.background = BackgroundLight(frame.backgroundEncoded, frame.exposure / frame.radianceScale,
                                             frame.toneMapping, frame.look);
        request.swap = Contexts::Get<TimeService>()->NextSwap();
        request.buildBudgetMilliseconds = debug.buildBudgetMilliseconds;
        request.mirrorImages = debug.mirrorImages;
        request.specularApart = debug.specularApart;
        request.radianceCache = debug.radianceCache;
        request.reservoirs = debug.reservoirs;
        request.residencySet = debug.residencySet;
        request.reservoirReuse = debug.reservoirReuse;
        request.picture = picture;

        // Where each instance was a frame ago: none for one that is new or
        // re-created (a scene applied again), and none at all after a pause
        // in the real-time frames or a change of the camera's lens, when the
        // history starts again. One that has not moved needs no inverse.
        bool continues = hasPreviousCamera && followsRealTime && frame.projection == previousProjection;
        request.previousViewProjection = hasPreviousCamera ? previousViewProjection : viewProjection;
        for (PathTracedInstance& instance : frame.instances)
        {
            instance.previousFromCurrent = glm::mat4(1.0f);
            if (instance.slot >= histories.size())
            {
                continue;
            }
            const History& history = histories[instance.slot];
            if (history.remembered == rememberings && history.entity == instance.entity &&
                history.model != instance.model)
            {
                instance.previousFromCurrent = history.model * glm::inverse(instance.model);
            }
        }

        int rowCount = showsWhole ? 0 : frame.targetHeight - rowsInSample;
        if (isRealTime)
        {
            request.isRealTime = true;
            request.tracedWidth = tracedWidth;
            request.tracedHeight = tracedHeight;
            request.bounces = controller.bounces;
            request.sampleIndex = static_cast<unsigned int>(realTimeFrames);
            // Halton (2, 3): the jitter the upscaler gathers a sharp picture
            // from, 16 frames to a cycle (M4's research: sharper than 8, no
            // worse than 32).
            unsigned int haltonIndex = static_cast<unsigned int>(realTimeFrames % 16) + 1;
            request.jitter = glm::vec2(Halton(haltonIndex, 2), Halton(haltonIndex, 3));
            request.resetsHistory = !continues;
            request.rowStart = 0;
            request.rowCount = 0;
        }
        else
        {
            request.sampleIndex = samplesInPicture;
            request.bounces = stillBounces;
            // The rows: as many as the budget holds, from where the last frame
            // stopped, for every sample; all of them for the first one when
            // there is no real-time picture to show until it is in. The busy
            // lever's work is never cut into bands: it is there to make one
            // dispatch too long.
            // A row's trace as bands have cost lately at this width, or
            // before any, the command buffers' time a pixel: what a row not
            // timed in this picture yet is taken to cost.
            double millisecondsPerRow = (stillRowMilliseconds.size() >= 3)
                                            ? MedianOfLast(stillRowMilliseconds, 8)
                                            : MillisecondsPerPixel(*backend) * frame.targetWidth;
            bool tracesWhole = isTestPattern || (samplesInPicture == 0 && !hasRealTimePicture) ||
                               debug.busyIterations > 0;
            if (!tracesWhole)
            {
                // Untimed yet (a picture that has only moved so far, whose
                // frames are not timed per pixel): the thinnest band, which
                // times one. The band's trace has what the rest of the frame
                // and the band's own other GPU work leave of the budget, as
                // they have lately (a third for the rest until that is
                // known), and never less than a fifth of it — scaled by how
                // the bands' own frames have kept to the target period,
                // unless the budget is pinned (pt-lamp's frames had a p95 of
                // 18.0 ms against the 17.17 line, from GL's work after the
                // picture and the trace's spread).
                double budget = service->FrameBudgetMilliseconds();
                double rest = (controller.restMilliseconds.size() >= 8)
                                  ? MedianOfLast(controller.restMilliseconds, 8)
                                  : budget / 3.0;
                double overhead = MedianOfLast(stillOverheadMilliseconds, 8);
                if (!service->IsBudgetPinned() && stillIntervalMilliseconds.size() >= 16)
                {
                    double slow = ShareOfLast(stillIntervalMilliseconds, 32, 0.95);
                    double target = service->TargetPeriodMilliseconds();
                    if (slow > target)
                    {
                        bandScale = std::max(bandScale * kBandShrink, kBandScaleLeast);
                    }
                    else if (slow < target - 1.5)
                    {
                        bandScale = std::min(bandScale * kBandGrow, 1.0);
                    }
                }
                double bandScaleNow = service->IsBudgetPinned() ? 1.0 : bandScale;
                budget = std::max((budget - rest - overhead) * bandScaleNow, 0.2 * budget);
                // As many rows as their own cost in the last sample fits.
                int fitting = 0;
                double spent = 0.0;
                for (int row = rowsInSample; row < frame.targetHeight && millisecondsPerRow > 0.0; ++row)
                {
                    double cost = millisecondsPerRow;
                    if (static_cast<size_t>(row) < rowCostMilliseconds.size() &&
                        rowCostMilliseconds[static_cast<size_t>(row)] > 0.0)
                    {
                        cost = rowCostMilliseconds[static_cast<size_t>(row)];
                    }
                    if (spent + cost > budget && fitting >= kThinnestBand)
                    {
                        break;
                    }
                    spent += cost;
                    ++fitting;
                }
                rowCount = std::min(std::max(fitting, kThinnestBand), rowCount);
            }
            request.rowStart = rowsInSample;
            request.rowCount = rowCount;
            request.runsPrimaryPass = !isTestPattern && samplesInPicture == 0 && rowsInSample == 0 &&
                                      !(primaryIsFresh && hasRealTimePicture);
            request.hasRealTimePicture = hasRealTimePicture;
            // Never more than a picture was shown whole at: a limit raised
            // again after it carries on from the still picture.
            if (showsWhole)
            {
                blendCap = samplesInPicture;
            }
            request.blendSamples = std::min({kBlendSamples, std::max(sampleLimit, 1u), blendCap});
            lastBlendSamples = request.blendSamples;
        }
        int rowsAfter = rowsInSample + rowCount;
        bool finishesSample = isTestPattern || rowsAfter >= frame.targetHeight;
        request.completedSamples = finishesSample ? samplesInPicture + 1 : samplesInPicture;
        request.extraRows = finishesSample ? 0 : rowsAfter;

        GLuint color = 0;
        GLuint depth = 0;
        GLuint front = 0;
        GLuint realTime = 0;
        GLuint albedo = 0;
        if (!Trace(*backend, request, color, depth, front, realTime, albedo))
        {
            // Raster's frame: nothing to trace, or a mesh whose structure is
            // still to be built, which a request waits for.
            if (isServingRequest && !IsWaitingForStructures(*backend))
            {
                service->FailRenderRequest(this, "there is nothing opaque in the scene to trace");
                isServingRequest = false;
                requestedSamples = 0;
            }
            RememberWhereThingsAre(frame, viewProjection);
            return false;
        }
        lastPairIndex = request.pairIndex;
        lastColor = color;
        lastDepth = depth;
        lastFront = front;
        lastRealTime = realTime;
        lastAlbedo = albedo;
        lastStamp = request.stamp;
        if (isRealTime)
        {
            ++realTimeFrames;
            heldFrames = 0;
            realTimeHash = hash;
            realTimeExposure = frame.exposure;
            hasRealTimeFrame = true;
            primaryIsFresh = true;
        }
        else if (!isTestPattern)
        {
            primaryIsFresh = false;
            if (finishesSample)
            {
                ++samplesInPicture;
                rowsInSample = 0;
            }
            else
            {
                rowsInSample = rowsAfter;
            }
            service->NoteRenderProgress(this);
        }

        Composite(color, depth, front, realTime, albedo, frame.screenAlbedo, frame.screenObjects,
                  frame.exposure / frame.radianceScale,
                  isTestPattern ? ToneCurveGlsl::CurveRollOff : frame.toneMapping,
                  isTestPattern ? CameraLook() : frame.look, isTestPattern ? 0.0f : frame.bloom, frame.targetWidth,
                  frame.targetHeight, isTestPattern, frame);
        CheckStamp(depth, frame.targetHeight, request.stamp);
        if (request.skipScheduledWait)
        {
            // The negative control: GL's reads sent to the GPU at once, as close
            // behind Metal's commit as they can be. Left to the frame's own
            // flush, the milliseconds of drawing between give Metal time to be
            // scheduled first, and the race the check exists for never runs.
            glFlush();
        }
    }
    else
    {
        Composite(lastColor, lastDepth, lastFront, lastRealTime, lastAlbedo, frame.screenAlbedo,
                  frame.screenObjects, frame.exposure / frame.radianceScale,
                  isTestPattern ? ToneCurveGlsl::CurveRollOff : frame.toneMapping,
                  isTestPattern ? CameraLook() : frame.look, isTestPattern ? 0.0f : frame.bloom, frame.targetWidth,
                  frame.targetHeight, isTestPattern, frame);
    }
    ReleaseUnits();
    RememberWhereThingsAre(frame, viewProjection);
    // The real-time picture's history is good for as long as every frame
    // since showed that picture, traced, held or still: a still frame
    // touches nothing a real-time one keeps.
    if (isRealTime || (hasRealTimeFrame && stillHash == realTimeHash))
    {
        lastContinuousAppFrame = appFrame;
    }

    ++framesTraced;
    lastWidth = frame.targetWidth;
    lastHeight = frame.targetHeight;
    lastInstanceCount = frame.instances.size();
    lastMeshCount = frame.meshes.size();
    ServeRenderRequest();
    return true;
}

void PathTracer::RememberWhereThingsAre(const PathTracedFrame& frame, const glm::mat4& viewProjection)
{
    ++rememberings;
    for (const PathTracedInstance& instance : frame.instances)
    {
        if (instance.slot >= histories.size())
        {
            histories.resize(instance.slot + 1);
        }
        History& history = histories[instance.slot];
        history.entity = instance.entity;
        history.model = instance.model;
        history.remembered = rememberings;
    }
    previousViewProjection = viewProjection;
    previousProjection = frame.projection;
    hasPreviousCamera = true;
}

void PathTracer::TracedSize(int step, int targetWidth, int targetHeight, int& outWidth, int& outHeight)
{
    float scale = kScaleSteps[std::clamp(step, 0, kScaleStepCount - 1)];
    outWidth = std::max(1, static_cast<int>(std::lround(targetWidth * scale)));
    outHeight = std::max(1, static_cast<int>(std::lround(targetHeight * scale)));
}

void PathTracer::Steer(int targetWidth, int targetHeight)
{
    RayTracingService* service = Contexts::Get<RayTracingService>();
    const RayTracingService::QualitySettings& quality = service->GetQualitySettings();
    double budget = service->FrameBudgetMilliseconds();

    // Pins first: a pinned resolution or bounce count is kept, whatever the
    // frames take.
    bool pinsScale = quality.resolutionScale > 0.0f;
    bool pinsBounces = quality.bounces >= 0;
    if (pinsScale)
    {
        int nearest = 0;
        for (int step = 1; step < kScaleStepCount; ++step)
        {
            if (std::fabs(kScaleSteps[step] - quality.resolutionScale) <
                std::fabs(kScaleSteps[nearest] - quality.resolutionScale))
            {
                nearest = step;
            }
        }
        controller.step = nearest;
    }
    if (pinsBounces)
    {
        controller.bounces = static_cast<unsigned int>(quality.bounces);
    }

    // A move is made only to a step whose upscaler is made already; the
    // neighbours' are asked for ahead, so a move does not wait — once this
    // step's is made, so a size that changes (a resize) waits for one
    // upscaler, not three.
    auto scalerReady = [&](int step)
    {
        int width = 0;
        int height = 0;
        TracedSize(step, targetWidth, targetHeight, width, height);
        return CanScale(*backend, width, height, targetWidth, targetHeight);
    };
    if (scalerReady(controller.step))
    {
        if (controller.step > 0)
        {
            scalerReady(controller.step - 1);
        }
        if (controller.step + 1 < kScaleStepCount)
        {
            scalerReady(controller.step + 1);
        }
    }

    std::vector<double>& measured = controller.frameMilliseconds;
    auto moved = [&]()
    {
        measured.clear();
        controller.scalingMilliseconds.clear();
        controller.traceMilliseconds.clear();
        controller.intervalMilliseconds.clear();
        // The frames already on the GPU ran at the old quality.
        controller.observationsToSkip = 4;
        ++controller.changes;
    };

    // A bounce count pinned outside the controller's 1–3 (0, raster's
    // lighting) and let go comes back inside it, measured again.
    if (!pinsBounces && (controller.bounces < 1 || controller.bounces > 3))
    {
        controller.bounces = std::clamp(controller.bounces, 1u, 3u);
        moved();
        return;
    }

    // Down at once when the last few frames run over the budget, or — a
    // backstop, for a frame whose work did not wait for the tracer before
    // its swap — when the display has shown the last eight a fifth slower
    // than the target period, unless the budget is pinned: a step smaller,
    // or at the smallest, a bounce fewer.
    bool isOverBudget = measured.size() >= 4 && MedianOfLast(measured, 4) > budget;
    bool missesPeriod = !service->IsBudgetPinned() && controller.intervalMilliseconds.size() >= 8 &&
                        MedianOfLast(controller.intervalMilliseconds, 8) > 1.2 * service->TargetPeriodMilliseconds();
    if (isOverBudget || missesPeriod)
    {
        if (!isOverBudget)
        {
            controller.missedStep = controller.step;
            controller.missedBounces = controller.bounces;
            controller.missedUntilSwap = Contexts::Get<TimeService>()->NextSwap() + kMissedQualitySwaps;
        }
        if (!pinsScale && controller.step > 0 && scalerReady(controller.step - 1))
        {
            --controller.step;
            moved();
        }
        else if (!pinsBounces && (pinsScale || controller.step == 0) && controller.bounces > 1)
        {
            --controller.bounces;
            moved();
        }
        return;
    }
    // Up only when many frames ran well under it, and the next quality is
    // expected to fit: a second bounce first, then the resolution, then a
    // third bounce.
    // What a step up is expected to cost: what the target's size fixes
    // stays, what the traced size sets grows with its pixels; a bounce more
    // adds most of a trace again.
    // Whether a quality is one the display could not keep up with lately.
    auto missedLately = [&](int step, unsigned int bounces)
    {
        return step == controller.missedStep && bounces == controller.missedBounces &&
               Contexts::Get<TimeService>()->NextSwap() < controller.missedUntilSwap;
    };
    if (measured.size() >= 30)
    {
        double median = MedianOfLast(measured, 30);
        double scaling = std::min(MedianOfLast(controller.scalingMilliseconds, 30), median);
        double trace = std::min(MedianOfLast(controller.traceMilliseconds, 30), median);
        double headroom = 0.8 * budget;
        double withBounce = median + kBounceTraceShare * trace;
        double withStep = median;
        if (controller.step + 1 < kScaleStepCount)
        {
            double ratio = kScaleSteps[controller.step + 1] / kScaleSteps[controller.step];
            withStep = median + scaling * (ratio * ratio - 1.0);
        }
        if (!pinsBounces && controller.bounces < 2 && withBounce < headroom &&
            !missedLately(controller.step, controller.bounces + 1))
        {
            ++controller.bounces;
            moved();
        }
        else if (!pinsScale && controller.step + 1 < kScaleStepCount && withStep < headroom &&
                 !missedLately(controller.step + 1, controller.bounces) && scalerReady(controller.step + 1))
        {
            ++controller.step;
            moved();
        }
        else if (!pinsBounces && controller.bounces < 3 &&
                 (pinsScale || controller.step + 1 >= kScaleStepCount) && withBounce < headroom &&
                 !missedLately(controller.step, controller.bounces + 1))
        {
            ++controller.bounces;
            moved();
        }
    }
}

void PathTracer::ServeRenderRequest()
{
    if (!isServingRequest || samplesInPicture < requestedSamples)
    {
        return;
    }
    // A picture traced with a structure standing in is not the scene's: it
    // starts again once the structure is in, and the request waits for that.
    if (HadStandIns(*backend))
    {
        return;
    }
    // The samples are in; the answer waits until the GPU has finished them,
    // which a later frame's TakeFailure sees (and refuses the request if one
    // failed).
    if (awaitedCommandBuffers == 0)
    {
        awaitedCommandBuffers = CommandBuffersCommitted(*backend);
    }
    if (CommandBuffersRetired(*backend) < awaitedCommandBuffers)
    {
        return;
    }
    isServingRequest = false;
    awaitedCommandBuffers = 0;

    RayTracingService* service = Contexts::Get<RayTracingService>();
    nlohmann::json data = {{"samples", samplesInPicture},
                           {"seed", service->GetQualitySettings().seed},
                           {"width", lastWidth},
                           {"height", lastHeight}};
    if (backend != nullptr)
    {
        data["backend"] = DescribeBackend(*backend);
    }
    service->AnswerRenderRequest(this, data);
}

unsigned long long PathTracer::FrameHash(const PathTracedFrame& frame, unsigned int seed, unsigned int bounces,
                                         bool isTestPattern) const
{
    // FNV-1a over everything a sample is made from, eight bytes at a time (a
    // city's thousands of instances made a byte at a time a millisecond of
    // every frame; M5). Exposure is not in it: the composite applies it, so
    // changing it needs no new samples.
    unsigned long long hash = 1469598103934665603ull;
    auto mix = [&hash](const void* data, size_t size)
    {
        const unsigned char* bytes = static_cast<const unsigned char*>(data);
        size_t index = 0;
        for (; index + sizeof(unsigned long long) <= size; index += sizeof(unsigned long long))
        {
            unsigned long long word = 0;
            std::memcpy(&word, bytes + index, sizeof(word));
            hash ^= word;
            hash *= 1099511628211ull;
            // A multiply carries a word's high bits up only: folded back down,
            // two changes in them cannot cancel.
            hash ^= hash >> 32;
        }
        for (; index < size; ++index)
        {
            hash ^= bytes[index];
            hash *= 1099511628211ull;
        }
    };
    auto mixString = [&mix](const std::string& text)
    {
        mix(text.data(), text.size());
        unsigned char end = 0;
        mix(&end, 1);
    };

    mix(&frame.targetWidth, sizeof(frame.targetWidth));
    mix(&frame.targetHeight, sizeof(frame.targetHeight));
    mix(&frame.view, sizeof(frame.view));
    mix(&frame.projection, sizeof(frame.projection));
    mix(&frame.sunDirection, sizeof(frame.sunDirection));
    mix(&frame.sunColor, sizeof(frame.sunColor));
    mix(&frame.sunIntensity, sizeof(frame.sunIntensity));
    mix(&frame.ambient, sizeof(frame.ambient));
    mix(&seed, sizeof(seed));
    mix(&bounces, sizeof(bounces));
    mix(&isTestPattern, sizeof(isTestPattern));
    // A physical sky's, only where there is one, so every other scene's hash
    // is the one it was.
    if (frame.skyView != nullptr)
    {
        mix(&frame.radianceScale, sizeof(frame.radianceScale));
        mix(&frame.skyVersion, sizeof(frame.skyVersion));
        mix(&frame.missesShowSky, sizeof(frame.missesShowSky));
        mix(&frame.sunDiskRadiance, sizeof(frame.sunDiskRadiance));
        mix(&frame.sunDiskCosine, sizeof(frame.sunDiskCosine));
    }
    for (const PathTracedMesh& mesh : frame.meshes)
    {
        mixString(mesh.key);
    }
    for (const PathTracedTexture& texture : frame.textures)
    {
        mixString(texture.key);
    }
    for (const PathTracedMaterial& material : frame.materials)
    {
        mix(&material.albedo, sizeof(material.albedo));
        mix(&material.roughness, sizeof(material.roughness));
        mix(&material.emissive, sizeof(material.emissive));
        mix(&material.opacity, sizeof(material.opacity));
        mix(&material.tiling, sizeof(material.tiling));
        mix(&material.stochastic, sizeof(material.stochastic));
        mix(&material.textureIndex, sizeof(material.textureIndex));
        mix(&material.metallic, sizeof(material.metallic));
        mix(&material.normalScale, sizeof(material.normalScale));
        mix(&material.normalMapIndex, sizeof(material.normalMapIndex));
        mix(&material.metallicRoughnessMapIndex, sizeof(material.metallicRoughnessMapIndex));
        mix(&material.opaqueTexture, sizeof(material.opaqueTexture));
        mix(&material.transmission, sizeof(material.transmission));
        mix(&material.ior, sizeof(material.ior));
    }
    for (const PathTracedInstance& instance : frame.instances)
    {
        mix(&instance.meshIndex, sizeof(instance.meshIndex));
        mix(&instance.materialIndex, sizeof(instance.materialIndex));
        mix(&instance.model, sizeof(instance.model));
    }
    return hash;
}

nlohmann::json PathTracer::Describe() const
{
    nlohmann::json described;
    described["framesTraced"] = framesTraced;
    described["framesChecked"] = framesChecked;
    described["staleFrames"] = staleFrames;
    described["width"] = lastWidth;
    described["height"] = lastHeight;
    described["samples"] = samplesInPicture;
    described["rowsInSample"] = rowsInSample;
    described["sampleLimit"] = (requestedSamples > 0) ? requestedSamples
                                                      : Contexts::Get<RayTracingService>()->GetQualitySettings().samplesWhenStill;
    described["servingRenderRequest"] = isServingRequest;
    described["realTimeFrames"] = realTimeFrames;
    // Frames that showed the last real-time picture again (nothing in it had
    // changed).
    described["heldFrames"] = framesHeld;
    // What a still band's trace has cost a row lately, and its frame's other
    // GPU work (M5).
    described["stillRowMs"] = MedianOfLast(stillRowMilliseconds, 8);
    described["stillOverheadMs"] = MedianOfLast(stillOverheadMilliseconds, 8);
    described["bandScale"] = bandScale;
    // What the frame budget has the real-time picture settled at (D7).
    std::vector<double> sorted = controller.frameMilliseconds;
    std::sort(sorted.begin(), sorted.end());
    described["controller"] = {{"resolutionScale", kScaleSteps[std::clamp(controller.step, 0, kScaleStepCount - 1)]},
                               {"bounces", controller.bounces},
                               {"budgetMs", Contexts::Get<RayTracingService>()->FrameBudgetMilliseconds()},
                               {"changes", controller.changes},
                               {"medianFrameMs", sorted.empty() ? 0.0 : sorted[sorted.size() / 2]},
                               {"medianIntervalMs", MedianOfLast(controller.intervalMilliseconds, 64)},
                               {"medianRestMs", MedianOfLast(controller.restMilliseconds, 64)},
                               {"measuredFrames", sorted.size()}};
    described["instances"] = lastInstanceCount;
    described["meshes"] = lastMeshCount;
    described["backend"] = (backend != nullptr) ? DescribeBackend(*backend) : nlohmann::json();
    return described;
}

bool PathTracer::EnsurePrograms()
{
    if (programsReady)
    {
        return compositeProgram != 0 && stampProgram != 0;
    }
    programsReady = true;

    std::string compositeFragment =
        std::string(kGlslVersion) + ToneCurveGlsl::Srgb() + ToneCurveGlsl::ToneMap() +
        AerialPerspectiveGlsl::Source() + kCompositeBody;
    compositeProgram = GLProgram::LinkProgram(kFullTargetVertexShader, compositeFragment.c_str(), "PathTracer/composite");
    locCompositeColor = glGetUniformLocation(compositeProgram, "u_color");
    locCompositeDepth = glGetUniformLocation(compositeProgram, "u_depth");
    locCompositeExposure = glGetUniformLocation(compositeProgram, "u_exposure");
    locCompositeToneMapping = glGetUniformLocation(compositeProgram, "u_toneMapping");
    compositeLook = CameraLooks::Find(compositeProgram);
    locCompositeRealTime = glGetUniformLocation(compositeProgram, "u_realTime");
    locCompositeHasRealTime = glGetUniformLocation(compositeProgram, "u_hasRealTime");
    locCompositeBloom = glGetUniformLocation(compositeProgram, "u_bloom");
    locCompositeBloomStrength = glGetUniformLocation(compositeProgram, "u_bloomStrength");
    locCompositeBloomScale = glGetUniformLocation(compositeProgram, "u_bloomScale");
    locCompositeTargetSize = glGetUniformLocation(compositeProgram, "u_targetSize");
    locCompositeTracedAlbedo = glGetUniformLocation(compositeProgram, "u_tracedAlbedo");
    locCompositeScreenAlbedo = glGetUniformLocation(compositeProgram, "u_screenAlbedo");
    locCompositeHasDetail = glGetUniformLocation(compositeProgram, "u_hasDetail");
    locCompositeScreenObjects = glGetUniformLocation(compositeProgram, "u_screenObjects");
    locCompositeHasAerial = glGetUniformLocation(compositeProgram, "u_hasAerialPerspective");
    locCompositeAerialSunDirection = glGetUniformLocation(compositeProgram, "u_aerialSunDirection");
    locCompositeAerialDistanceScale = glGetUniformLocation(compositeProgram, "u_aerialDistanceScale");
    locCompositeAerialRadianceScale = glGetUniformLocation(compositeProgram, "u_aerialRadianceScale");
    locCompositeInverseViewProjection = glGetUniformLocation(compositeProgram, "u_inverseViewProjection");
    locCompositeEyePosition = glGetUniformLocation(compositeProgram, "u_eyePosition");
    glUseProgram(compositeProgram);
    glUniform1i(glGetUniformLocation(compositeProgram, "u_aerialScattering"), AerialPerspectiveGlsl::ScatteringUnit);
    glUniform1i(glGetUniformLocation(compositeProgram, "u_aerialExtinction"), AerialPerspectiveGlsl::ExtinctionUnit);
    glUniform1i(glGetUniformLocation(compositeProgram, "u_screenDepth"), kScreenDepthUnit);

    bloomPrefilterProgram = GLProgram::LinkProgram(kFullTargetVertexShader, kBloomPrefilterShader, "PathTracer/bloom-prefilter");
    locBloomPrefilterTargetSize = glGetUniformLocation(bloomPrefilterProgram, "u_targetSize");
    locBloomPrefilterHasRealTime = glGetUniformLocation(bloomPrefilterProgram, "u_hasRealTime");
    bloomDownsampleProgram = GLProgram::LinkProgram(kFullTargetVertexShader, kBloomDownsampleShader, "PathTracer/bloom-down");
    locBloomDownsampleTexelSize = glGetUniformLocation(bloomDownsampleProgram, "u_texelSize");
    bloomUpsampleProgram = GLProgram::LinkProgram(kFullTargetVertexShader, kBloomUpsampleShader, "PathTracer/bloom-up");
    locBloomUpsampleTexelSize = glGetUniformLocation(bloomUpsampleProgram, "u_texelSize");
    glUseProgram(bloomPrefilterProgram);
    glUniform1i(glGetUniformLocation(bloomPrefilterProgram, "u_color"), kColorUnit);
    glUniform1i(glGetUniformLocation(bloomPrefilterProgram, "u_realTime"), kRealTimeUnit);
    glUseProgram(bloomDownsampleProgram);
    glUniform1i(glGetUniformLocation(bloomDownsampleProgram, "u_source"), kBloomUnit);
    glUseProgram(bloomUpsampleProgram);
    glUniform1i(glGetUniformLocation(bloomUpsampleProgram, "u_source"), kBloomUnit);

    stampProgram = GLProgram::LinkProgram(kFullTargetVertexShader, kStampFragmentShader, "PathTracer/stamp");
    locStampDepth = glGetUniformLocation(stampProgram, "u_depth");
    locStampRow = glGetUniformLocation(stampProgram, "u_stampRow");
    locStampExpected = glGetUniformLocation(stampProgram, "u_expected");

    glUseProgram(compositeProgram);
    glUniform1i(locCompositeColor, kColorUnit);
    glUniform1i(locCompositeDepth, kDepthUnit);
    glUniform1i(locCompositeRealTime, kRealTimeUnit);
    glUniform1i(locCompositeBloom, kBloomUnit);
    glUniform1i(locCompositeTracedAlbedo, kTracedAlbedoUnit);
    glUniform1i(locCompositeScreenAlbedo, kScreenAlbedoUnit);
    glUniform1i(locCompositeScreenObjects, kScreenObjectsUnit);
    glUseProgram(stampProgram);
    glUniform1i(locStampDepth, kDepthUnit);
    glUseProgram(0);

    glGenVertexArrays(1, &emptyVertexArray);
    for (StampQuery& query : stampQueries)
    {
        glGenQueries(1, &query.name);
    }
    return compositeProgram != 0 && stampProgram != 0;
}

void PathTracer::Composite(GLuint color, GLuint depth, GLuint front, GLuint realTime, GLuint tracedAlbedo,
                           GLuint screenAlbedo, GLuint screenObjects, float exposure, int toneMapping,
                           const CameraLook& look, float bloom, int width, int height, bool writesDepth,
                           const PathTracedFrame& frame)
{
    if (bloom > 0.0f)
    {
        BuildBloom(color, realTime, width, height);
    }

    // What this changes, to put back: blending and its factors, the depth
    // test's function (GL_LESS everywhere else) and write mask.
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLint sourceFactor = GL_ONE;
    GLint destinationFactor = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceFactor);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationFactor);
    GLint depthFunction = GL_LESS;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

    glActiveTexture(GL_TEXTURE0 + kColorUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, color);
    glActiveTexture(GL_TEXTURE0 + kDepthUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, depth);
    glActiveTexture(GL_TEXTURE0 + kRealTimeUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, realTime);

    glUseProgram(compositeProgram);
    glUniform1f(locCompositeExposure, exposure);
    glUniform1i(locCompositeToneMapping, toneMapping);
    CameraLooks::Upload(compositeLook, look);
    glUniform1f(locCompositeBloomStrength, std::clamp(bloom, 0.0f, 1.0f));
    // The upsampled chain holds every level summed; its mean is the bloom.
    glUniform1f(locCompositeBloomScale, 1.0f / kBloomLevels);
    glUniform2f(locCompositeTargetSize, static_cast<float>(width), static_cast<float>(height));
    glActiveTexture(GL_TEXTURE0 + kBloomUnit);
    glBindTexture(GL_TEXTURE_2D, (bloom > 0.0f) ? bloomTextures[0] : 0);
    glUniform1i(locCompositeHasRealTime, (realTime != 0) ? 1 : 0);
    bool hasDetail = realTime != 0 && tracedAlbedo != 0 && screenAlbedo != 0 && screenObjects != 0;
    glUniform1i(locCompositeHasDetail, hasDetail ? 1 : 0);
    glActiveTexture(GL_TEXTURE0 + kTracedAlbedoUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, hasDetail ? tracedAlbedo : 0);
    glActiveTexture(GL_TEXTURE0 + kScreenAlbedoUnit);
    glBindTexture(GL_TEXTURE_2D, hasDetail ? screenAlbedo : 0);
    glActiveTexture(GL_TEXTURE0 + kScreenObjectsUnit);
    glBindTexture(GL_TEXTURE_2D, hasDetail ? screenObjects : 0);
    bool hasAerial = frame.screenDepth != 0 && frame.aerialScattering != 0 && frame.aerialExtinction != 0;
    glUniform1i(locCompositeHasAerial, hasAerial ? 1 : 0);
    if (hasAerial)
    {
        glm::mat4 inverseViewProjection = glm::inverse(frame.projection * frame.view);
        glUniformMatrix4fv(locCompositeInverseViewProjection, 1, GL_FALSE, glm::value_ptr(inverseViewProjection));
        glUniform3fv(locCompositeEyePosition, 1, glm::value_ptr(frame.eyePosition));
        glUniform3fv(locCompositeAerialSunDirection, 1, glm::value_ptr(frame.aerialSunDirection));
        glUniform1f(locCompositeAerialDistanceScale, frame.aerialDistanceScale);
        // The picture's light is pre-exposed (M2a): the air's light with it.
        glUniform1f(locCompositeAerialRadianceScale, frame.radianceScale);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ScatteringUnit);
        glBindTexture(GL_TEXTURE_3D, frame.aerialScattering);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ExtinctionUnit);
        glBindTexture(GL_TEXTURE_3D, frame.aerialExtinction);
        glActiveTexture(GL_TEXTURE0 + kScreenDepthUnit);
        glBindTexture(GL_TEXTURE_2D, frame.screenDepth);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(writesDepth ? GL_TRUE : GL_FALSE);
    glBindVertexArray(emptyVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // What is seen through, over it, as raster's see-through pass blends it:
    // after the tone curve, by the layer's weight, and writing no depth.
    if (front != 0)
    {
        glActiveTexture(GL_TEXTURE0 + kColorUnit);
        glBindTexture(GL_TEXTURE_RECTANGLE, front);
        glUniform1i(locCompositeHasRealTime, 0);
        glUniform1i(locCompositeHasDetail, 0);
        // The layer is not spread: the bloom is the picture's behind it.
        glUniform1f(locCompositeBloomStrength, 0.0f);
        glDepthMask(GL_FALSE);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBlendFunc(static_cast<GLenum>(sourceFactor), static_cast<GLenum>(destinationFactor));
    if (!wasBlending)
    {
        glDisable(GL_BLEND);
    }
    glDepthFunc(static_cast<GLenum>(depthFunction));
    glDepthMask(depthWrites);
}

void PathTracer::CheckStamp(GLuint depth, int stampRow, float stamp)
{
    StampQuery* freeQuery = nullptr;
    for (StampQuery& query : stampQueries)
    {
        if (!query.pending)
        {
            freeQuery = &query;
            break;
        }
    }

    if (freeQuery != nullptr)
    {
        GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
        GLint scissorBox[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_SCISSOR_BOX, scissorBox);
        GLint depthFunction = GL_LESS;
        glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);
        GLboolean depthWrites = GL_TRUE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);

        // One pixel, writing nothing: what the query counts is whether it ran.
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, 1, 1);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDepthMask(GL_FALSE);
        glDepthFunc(GL_ALWAYS);
        glUseProgram(stampProgram);
        glUniform1i(locStampRow, stampRow);
        glUniform1f(locStampExpected, stamp);
        glBeginQuery(GL_SAMPLES_PASSED, freeQuery->name);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glEndQuery(GL_SAMPLES_PASSED);
        freeQuery->pending = true;

        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(depthWrites);
        glDepthFunc(static_cast<GLenum>(depthFunction));
        glScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);
        if (!wasScissoring)
        {
            glDisable(GL_SCISSOR_TEST);
        }
    }

}

void PathTracer::ReleaseUnits()
{
    glBindVertexArray(0);
    glActiveTexture(GL_TEXTURE0 + kColorUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, 0);
    glActiveTexture(GL_TEXTURE0 + kDepthUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, 0);
    glActiveTexture(GL_TEXTURE0 + kRealTimeUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, 0);
    glActiveTexture(GL_TEXTURE0 + kBloomUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + kTracedAlbedoUnit);
    glBindTexture(GL_TEXTURE_RECTANGLE, 0);
    glActiveTexture(GL_TEXTURE0 + kScreenAlbedoUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + kScreenObjectsUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ScatteringUnit);
    glBindTexture(GL_TEXTURE_3D, 0);
    glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ExtinctionUnit);
    glBindTexture(GL_TEXTURE_3D, 0);
    glActiveTexture(GL_TEXTURE0 + kScreenDepthUnit);
    glBindTexture(GL_TEXTURE_2D, 0);
    // Unit 0 active, as every renderer leaves it.
    glActiveTexture(GL_TEXTURE0);
}

void PathTracer::CollectStampAnswers()
{
    for (StampQuery& query : stampQueries)
    {
        if (!query.pending)
        {
            continue;
        }

        GLint available = 0;
        glGetQueryObjectiv(query.name, GL_QUERY_RESULT_AVAILABLE, &available);
        if (available == 0)
        {
            continue;
        }

        GLuint samples = 0;
        glGetQueryObjectuiv(query.name, GL_QUERY_RESULT, &samples);
        query.pending = false;
        ++framesChecked;
        if (samples > 0)
        {
            ++staleFrames;
        }
    }
}
