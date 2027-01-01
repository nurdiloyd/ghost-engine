#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The veils of sand blown off crests (ParticleMode::Veil). Puffs do not make
// one: from the side they are a veil, and from under the crest, looked at
// along their length, a fringe of hairs. So it is a volume. Each stretch of a
// crest (VeilStretch) is a box round the sand that comes off it, drawn by its
// far faces, and each pixel's ray is marched through what of the box is before
// the ground. What is in it is a shape and not a smoke: a cloth thin at the
// brink that swells as it goes, its thickness in broad folds and its end in
// tongues, all of them noise a few metres wide, smooth, drawn long down the
// wind and carried by it. The noise is the world's and the clock's, so one
// stretch goes into the next with no seam. Pale above and deeper under, it is
// lit as dust is: by the sun where a dune's shadow is not on it, by the sky and
// the ground, in the ground layer's own shade and night.
namespace
{
    constexpr int kVeilDepthUnit = 2;
    constexpr int kVeilCloudUnit = 3;
    constexpr int kVeilTerrainShadowUnit = 4;
    constexpr int kVeilNoiseUnit = 12;
    constexpr int kVeilFloats = 12;
    // The noise: so many points a side before it comes round again, four texels
    // to each, or a fold metres wide would be seen to be made of straight ones.
    constexpr int kNoisePoints = 16;
    constexpr int kNoiseTexels = 64;

    const char* kVeilVertexShader = R"GLSL(
layout(location = 0) in vec4 a_from;
layout(location = 1) in vec4 a_to;
layout(location = 2) in vec4 a_sizes;
uniform mat4 u_viewProjection;
uniform vec3 u_sunDirection;
uniform float u_cloudShadow;
uniform vec3 u_way;
// How far before the brink and past it a veil goes, and how far under and over
// it, in metres at a size of 1.
uniform vec4 u_veilBox;
out vec3 vWorldPosition;
flat out vec4 vFrom;
flat out vec4 vTo;
flat out vec2 vSizes;
flat out float vCloudLight;
const float kOverlap = 0.3;

void main()
{
    const int corners[36] = int[](0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1,
                                  2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3);
    int corner = corners[gl_VertexID];
    float size = max(a_sizes.x, a_sizes.y);
    // A little over the next stretch at either end, which it is mixed into.
    float share = ((corner & 1) != 0) ? 1.0 + kOverlap : -kOverlap;
    float along = size * (((corner & 2) != 0) ? u_veilBox.y : u_veilBox.x);
    float over = size * (((corner & 4) != 0) ? u_veilBox.w : u_veilBox.z);
    vec3 world = mix(a_from.xyz, a_to.xyz, share) + u_way * along + vec3(0.0, over, 0.0);
    vWorldPosition = world;
    vFrom = a_from;
    vTo = a_to;
    vSizes = a_sizes.xy;
    vCloudLight = 1.0;
    if (u_hasClouds == 1 && u_sunDirection.y > 0.0)
    {
        vec3 middle = 0.5 * (a_from.xyz + a_to.xyz);
        if (u_cloudVolume == 1)
        {
            vCloudLight = 1.0 - u_cloudShadow * (1.0 - CloudVolumeThrough(middle, u_sunDirection));
        }
        else
        {
            vec2 under = middle.xz + u_sunDirection.xz * ((u_cloudHeight - middle.y) / u_sunDirection.y);
            vCloudLight = 1.0 - u_cloudShadow * CloudShare(under);
        }
    }
    gl_Position = BendClip(u_viewProjection * vec4(world, 1.0), world.xz);
}
)GLSL";

    const char* kVeilFragmentShaderHead = R"GLSL(
in vec3 vWorldPosition;
flat in vec4 vFrom;
flat in vec4 vTo;
flat in vec2 vSizes;
flat in float vCloudLight;
uniform vec3 u_cameraPosition;
uniform vec3 u_cameraForward;
uniform vec2 u_depthTerms;
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform sampler2D u_sceneDepth;
uniform float u_pixelMetres;
// How near the camera it is gone by, as the puffs of a system are.
uniform float u_nearMetres;
uniform vec3 u_sunDirection;
uniform vec3 u_sunLight;
uniform vec3 u_fillLight;
uniform vec3 u_groundLight;
uniform vec3 u_groundSunLight;
uniform vec3 u_fillShade;
// The ground layer's shade and night, as the puffs take them.
uniform vec3 u_layerShadeHue;
uniform vec3 u_layerShade;
uniform vec4 u_layerNight;
uniform float u_ofGround;
uniform float u_exposure;
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
uniform int u_hasDistanceTint;
uniform vec3 u_distanceTint;
uniform float u_distanceTintAmount;
uniform float u_distanceTintStart;
uniform float u_distanceTintDistance;
uniform vec3 u_way;
uniform vec4 u_veilBox;
// Its look (VeilLook): its reach, thickness, density and softness; its rise,
// fall, wave and speed; its tongues and folds as so many a metre, the most
// steps, and the sun's glow.
uniform vec4 u_veilShape;
uniform vec4 u_veilPath;
uniform vec4 u_veilFolds;
uniform vec3 u_veilColor;
uniform vec3 u_veilUnderColor;
uniform float u_veilSeconds;
uniform sampler3D u_veilNoise;
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 FragDisplay;
)GLSL";

    const char* kVeilFragmentShaderMain = R"GLSL(
// How far a stretch goes over the next at either end, as a share of itself.
// Two boxes side by side with one face between them left a line there: a ray
// that runs along that face meets it metres off for a hair's difference. Over
// each other, each gives way to the next as it goes, the two always making one.
const float kOverlap = 0.3;

float DepthInMetres(float depth)
{
    return u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

float VeilNoise(vec3 place)
{
    return textureLod(u_veilNoise, place / 16.0, 0.0).r;
}

// How much sand there is at a place, a metre of it. `across` is along the
// crest, `on` past the brink down the wind and `over` above it, all over the
// veil's size, and `gust` how hard it blows there: a harder one's tongues are
// longer. Answers how high in the cloth the place is, -1 its underside and 1
// its top, and how far outside it, in metres.
float VeilAt(float across, float on, float over, float gust, out float height, out float outside)
{
    float past = max(on, 0.0);
    float gone = u_veilPath.w * u_veilSeconds;
    float sway = (VeilNoise(vec3(across * 0.05, on * 0.07 - 0.07 * gone, 1.0)) - 0.5) * min(past * 0.30, 2.6);
    float combed = across + sway;
    float tongue = smoothstep(0.22, 0.80, VeilNoise(vec3(combed * u_veilFolds.x, (on - 0.8 * gone) * 0.05, 0.025 * gone)));
    float reach = u_veilShape.x * (0.42 + 0.75 * tongue) * (0.30 + 0.70 * gust);
    float share = clamp(past / reach, 0.0, 1.0);
    float fold = smoothstep(0.15, 0.85, VeilNoise(vec3(combed * u_veilFolds.y + 5.0, (on - 1.15 * gone) * 0.17, 0.03 * gone + 2.0)));
    float swell = mix(0.45, 1.0, smoothstep(0.0, 0.55, share)) * sqrt(max(1.0 - share * share * share, 0.0));
    float middle = 0.10 + u_veilPath.x * past - u_veilPath.y * past * past +
                   u_veilPath.z * (VeilNoise(vec3(across * 0.09, (on - 0.9 * gone) * 0.15, 4.0)) - 0.5) * min(past * 0.28, 1.5) +
                   min(on, 0.0) * 0.10;
    float thick = u_veilShape.y * swell * (0.45 + 0.75 * fold) * (0.30 + 0.70 * gust) * smoothstep(-2.8, 0.3, on);
    height = clamp((over - middle) / max(thick, 0.05), -1.0, 1.0);
    outside = abs(over - middle) - thick;
    float edge = u_veilShape.w * (0.5 + share) * max(thick, 0.12);
    return smoothstep(0.5 * edge, -edge, outside) * (1.0 - smoothstep(0.45, 1.0, share)) *
           mix(1.0, 0.36, smoothstep(0.0, 0.8, share)) * smoothstep(0.02, 0.35, gust) * smoothstep(0.02, 0.10, thick);
}

void main()
{
    vec3 ray = vWorldPosition - u_cameraPosition;
    float toFace = length(ray);
    ray /= toFace;
    // The ray in the stretch's own space, which is straight: how far along the
    // crest from one end to the other, past the brink and above it there.
    vec3 side = vec3(-u_way.z, 0.0, u_way.x);
    vec3 span = vTo.xyz - vFrom.xyz;
    float width = max(dot(span, side), 0.01);
    float spanOn = dot(span, u_way);
    vec3 fromEnd = u_cameraPosition - vFrom.xyz;
    vec3 start = vec3(dot(fromEnd, side) / width, dot(fromEnd, u_way), fromEnd.y);
    vec3 each = vec3(dot(ray, side) / width, dot(ray, u_way), ray.y);
    start.yz -= vec2(spanOn, span.y) * start.x;
    each.yz -= vec2(spanOn, span.y) * each.x;
    float size = max(vSizes.x, vSizes.y);
    vec3 least = vec3(-kOverlap, size * u_veilBox.x, size * u_veilBox.z);
    vec3 most = vec3(1.0 + kOverlap, size * u_veilBox.y, size * u_veilBox.w);
    vec3 over = 1.0 / mix(each, vec3(1.0e-6), lessThan(abs(each), vec3(1.0e-6)));
    vec3 one = (least - start) * over;
    vec3 other = (most - start) * over;
    vec3 nearer = min(one, other);
    vec3 farther = max(one, other);
    float enters = max(max(nearer.x, nearer.y), nearer.z);
    float leaves = min(min(farther.x, farther.y), farther.z);
    // Its far face alone, so each ray is marched once, from inside it too.
    if (leaves <= max(enters, 0.0) || toFace < 0.5 * (enters + leaves))
    {
        discard;
    }
    float ground = DepthInMetres(texelFetch(u_sceneDepth, ivec2(gl_FragCoord.xy), 0).r) / max(dot(ray, u_cameraForward), 0.01);
    enters = max(enters, 0.15);
    leaves = min(leaves, ground);
    if (leaves <= enters)
    {
        discard;
    }
    // As few steps as its thickness is pixels: one far off is a line.
    float pixel = max(u_pixelMetres * enters / size, 1.0e-4);
    float steps = u_veilFolds.z * clamp(0.25 * u_veilShape.y / pixel, 0.5, 1.0);
    float shortest = (leaves - enters) / steps;
    float spread = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float toward = dot(ray, u_sunDirection);
    float glow = 1.0 + u_veilFolds.w * pow(max(toward, 0.0), 4.0);
    vec3 sum = vec3(0.0);
    float through = 1.0;
    float sunlit = 0.0;
    float metres = 0.0;
    float at = enters;
    float acrossFrom = dot(vFrom.xyz, side);
    for (int taken = 0; taken < 128 && at < leaves; ++taken)
    {
        // Read somewhere in the step and not at its beginning, every pixel at
        // its own place, and the whole of the step counted: what one box left
        // out at its edge was a line between it and the next.
        float read = min(at + spread * shortest, leaves);
        vec3 place = start + each * read;
        float within = clamp(place.x, 0.0, 1.0);
        float mine = mix(vSizes.x, vSizes.y, within);
        float ownShare = clamp((place.x + kOverlap) / (2.0 * kOverlap), 0.0, 1.0) *
                         clamp((1.0 + kOverlap - place.x) / (2.0 * kOverlap), 0.0, 1.0);
        float height = 0.0;
        float outside = 9.0;
        float sand = u_veilShape.z * ownShare * VeilAt((acrossFrom + place.x * width) / mine, place.y / mine, place.z / mine,
                                            mix(vFrom.w, vTo.w, within), height, outside);
        if (u_nearMetres > 0.0)
        {
            sand *= smoothstep(0.33 * u_nearMetres, u_nearMetres, read);
        }
        float onward = max(shortest, mine * clamp(0.14 + 0.5 * max(outside, 0.0), 0.14, 1.5));
        onward = min(onward, leaves - at + 0.001);
        float thickness = sand * onward / mine;
        if (thickness > 0.0005)
        {
            vec3 world = u_cameraPosition + ray * read;
            float lit = TerrainSunVisibility(world) * vCloudLight;
            vec3 color = mix(u_veilUnderColor, u_veilColor, smoothstep(-0.9, 0.7, height));
            vec3 light = u_sunLight * (0.62 * glow * lit) +
                         0.5 * (u_fillLight + u_groundLight + vCloudLight * u_groundSunLight) * u_fillShade;
            float taking = 1.0 - exp(-thickness);
            sum += through * taking * color * light;
            sunlit += through * taking * lit;
            metres += through * taking * read;
            through *= 1.0 - taking;
            if (through < 0.03)
            {
                break;
            }
        }
        at += onward;
    }
    float alpha = 1.0 - through;
    if (alpha < 0.002)
    {
        discard;
    }
    vec3 seenColor = sum / alpha;
    sunlit /= alpha;
    metres /= alpha;
    vec3 luminanceOf = vec3(0.2126, 0.7152, 0.0722);
    if (u_ofGround > 0.5)
    {
        float shaded = 1.0 - smoothstep(u_layerShade.y - 0.5 * u_layerShade.z, u_layerShade.y + 0.5 * u_layerShade.z, sunlit);
        seenColor = mix(seenColor, u_layerShadeHue * dot(seenColor, luminanceOf), u_layerShade.x * shaded);
        seenColor = mix(seenColor, u_layerNight.rgb * dot(seenColor, luminanceOf), u_layerNight.w);
    }
    if (u_hasDistanceTint == 1)
    {
        float past = max(metres - u_distanceTintStart, 0.0);
        seenColor *= mix(vec3(1.0), u_distanceTint, u_distanceTintAmount * (1.0 - exp(-past / u_distanceTintDistance)));
    }
    seenColor = AerialPerspective(seenColor, u_cameraPosition + ray * metres, u_cameraPosition);
    if (u_hasHaze == 1)
    {
        float past = max(metres - u_hazeStart, 0.0);
        seenColor = mix(seenColor, u_hazeRadiance, u_hazeAmount * (1.0 - exp(-past / u_hazeDistance)));
    }
    // One that comes to the eye thins out before it.
    alpha *= smoothstep(0.15, 1.6, metres);
    FragColor = vec4(min(max(seenColor * u_exposure, vec3(0.0)), vec3(60000.0)), alpha);
    FragDisplay = vec4(0.0, 0.0, 0.0, alpha);
}
)GLSL";

    // The noise its folds are made of: a value at every point, smooth between
    // them, the same every run.
    GLuint MakeVeilNoise()
    {
        std::vector<float> points(static_cast<std::size_t>(kNoisePoints * kNoisePoints * kNoisePoints));
        std::uint32_t seed = 1234567u;
        for (float& point : points)
        {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            point = static_cast<float>(seed & 0xFFFFFFu) / static_cast<float>(0x1000000);
        }
        std::vector<std::uint8_t> texels(static_cast<std::size_t>(kNoiseTexels * kNoiseTexels * kNoiseTexels));
        const auto eased = [](float share) { return share * share * share * (share * (share * 6.0f - 15.0f) + 10.0f); };
        constexpr float kPointsPerTexel = static_cast<float>(kNoisePoints) / static_cast<float>(kNoiseTexels);
        for (int z = 0; z < kNoiseTexels; ++z)
        {
            for (int y = 0; y < kNoiseTexels; ++y)
            {
                for (int x = 0; x < kNoiseTexels; ++x)
                {
                    const glm::vec3 place = (glm::vec3(x, y, z) + 0.5f) * kPointsPerTexel;
                    const glm::ivec3 whole(glm::floor(place));
                    const glm::vec3 part = place - glm::vec3(whole);
                    const glm::vec3 share(eased(part.x), eased(part.y), eased(part.z));
                    float value = 0.0f;
                    for (int corner = 0; corner < 8; ++corner)
                    {
                        const glm::ivec3 step(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
                        const glm::ivec3 at = (whole + step) % kNoisePoints;
                        const float weight = (step.x != 0 ? share.x : 1.0f - share.x) * (step.y != 0 ? share.y : 1.0f - share.y) *
                                             (step.z != 0 ? share.z : 1.0f - share.z);
                        value += weight * points[static_cast<std::size_t>((at.z * kNoisePoints + at.y) * kNoisePoints + at.x)];
                    }
                    texels[static_cast<std::size_t>((z * kNoiseTexels + y) * kNoiseTexels + x)] =
                        static_cast<std::uint8_t>(value * 255.0f + 0.5f);
                }
            }
        }
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glActiveTexture(GL_TEXTURE0 + kVeilNoiseUnit);
        glBindTexture(GL_TEXTURE_3D, texture);
        GLint alignment = 4;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, kNoiseTexels, kNoiseTexels, kNoiseTexels, 0, GL_RED, GL_UNSIGNED_BYTE,
                     texels.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
        glBindTexture(GL_TEXTURE_3D, 0);
        glActiveTexture(GL_TEXTURE0);
        return texture;
    }

    // A "#RRGGBB"'s channels as light.
    glm::vec3 LightOf(const glm::vec3& encoded)
    {
        const auto decoded = [](float channel)
        { return (channel <= 0.04045f) ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f); };
        return glm::vec3(decoded(encoded.r), decoded(encoded.g), decoded(encoded.b));
    }

    // How far a look's veil goes: before the brink and past it, under it and
    // over it.
    glm::vec4 VeilBoxOf(const VeilLook& look)
    {
        // The longest tongue, and its path's highest and lowest on the way.
        const float past = 1.17f * look.reachMetres;
        const float round = 1.2f * look.thickMetres * (1.0f + look.softness) + 0.75f * look.waveMetres;
        const float top = (look.fall > 0.0f) ? std::clamp(0.5f * look.rise / look.fall, 0.0f, past) : past;
        const float highest = std::max(look.rise * top - look.fall * top * top, 0.0f);
        const float lowest = std::min(look.rise * past - look.fall * past * past, 0.0f);
        return glm::vec4(-2.8f, past, lowest - round, highest + round + 0.1f);
    }
}

bool SceneRenderer::EnsureVeilProgram()
{
    if (veilProgram != 0)
    {
        return true;
    }
    if (hasVeilProgramFailed)
    {
        return false;
    }
    const std::string version = "#version 330 core\n";
    const std::string vertexShader = version + WorldBendGlsl::Source() + CloudGlsl() + kVeilVertexShader;
    const std::string fragmentShader = version + kVeilFragmentShaderHead + TerrainShadow::ReceiverGlsl() +
                                       AerialPerspectiveGlsl::Source() + kVeilFragmentShaderMain;
    veilProgram = GLProgram::LinkProgramOrNone(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/veils");
    if (veilProgram == 0)
    {
        hasVeilProgramFailed = true;
        LogService::Log("[SceneRenderer] The veils' program did not link; veils of sand are not drawn.");
        return false;
    }
    veilNoise = MakeVeilNoise();
    glGenVertexArrays(1, &veilVertexArray);
    glGenBuffers(1, &veilBuffer);
    glBindVertexArray(veilVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, veilBuffer);
    for (int attribute = 0; attribute < kVeilFloats / 4; ++attribute)
    {
        glEnableVertexAttribArray(attribute);
        glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kVeilFloats * sizeof(float),
                              reinterpret_cast<const void*>(attribute * 4 * sizeof(float)));
        glVertexAttribDivisor(attribute, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void SceneRenderer::DrawVeils(int targetWidth, int targetHeight, const PuffLight& light)
{
    const glm::vec3 forward(-light.view[0][2], -light.view[1][2], -light.view[2][2]);
    bool isReady = false;
    GLint previousProgram = 0;
    GLboolean wasBlending = GL_FALSE;
    GLboolean wasDepthTesting = GL_FALSE;
    GLboolean wasCulling = GL_FALSE;
    GLboolean depthWrites = GL_TRUE;
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    const auto at = [this](const char* name) { return glGetUniformLocation(veilProgram, name); };
    entt::registry& registry = scene.GetRegistry();
    auto systems = registry.view<ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.mode != ParticleMode::Veil || system.particles == nullptr || system.particles->veils.empty())
        {
            continue;
        }
        const VeilLook& look = system.veil;
        const glm::vec4 box = VeilBoxOf(look);
        // The stretches that smoke and could be seen, farthest first.
        struct Shown
        {
            const VeilStretch* stretch;
            float metres;
        };
        std::vector<Shown> shown;
        for (const VeilStretch& stretch : system.particles->veils)
        {
            if (std::max(stretch.fromStrength, stretch.toStrength) < 0.01f)
            {
                continue;
            }
            const glm::vec3 toMiddle = 0.5f * (stretch.from + stretch.to) - light.cameraEye;
            const float metres = glm::length(toMiddle);
            const float reach = std::max(stretch.fromSize, stretch.toSize) * (box.y + box.w) + glm::length(stretch.to - stretch.from);
            if (glm::dot(toMiddle, forward) + reach <= 0.0f ||
                (system.meshRenderer.drawDistance > 0.0f && metres > system.meshRenderer.drawDistance + reach))
            {
                continue;
            }
            shown.push_back({&stretch, metres});
        }
        if (shown.empty() || !EnsureVeilProgram())
        {
            continue;
        }
        std::sort(shown.begin(), shown.end(),
                  [](const Shown& first, const Shown& second) { return first.metres > second.metres; });
        std::vector<float> upload;
        upload.reserve(shown.size() * kVeilFloats);
        for (const Shown& each : shown)
        {
            const VeilStretch& stretch = *each.stretch;
            upload.insert(upload.end(), {stretch.from.x, stretch.from.y, stretch.from.z, stretch.fromStrength, stretch.to.x,
                                         stretch.to.y, stretch.to.z, stretch.toStrength, stretch.fromSize, stretch.toSize, 0.0f, 0.0f});
        }
        if (!isReady)
        {
            if (!CopyPuffDepth(targetWidth, targetHeight))
            {
                return;
            }
            isReady = true;
            glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
            wasBlending = glIsEnabled(GL_BLEND);
            wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
            wasCulling = glIsEnabled(GL_CULL_FACE);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
            glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
            glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);
            glUseProgram(veilProgram);
            terrainShadow.Use(veilProgram, kVeilTerrainShadowUnit, hasTerrainShadow);
            UseBend(veilProgram, true);
            DepthRange::SetUniforms(veilProgram);
            glUniformMatrix4fv(at("u_viewProjection"), 1, GL_FALSE, glm::value_ptr(light.viewProjection));
            glUniform3fv(at("u_cameraPosition"), 1, glm::value_ptr(light.cameraEye));
            glUniform3fv(at("u_cameraForward"), 1, glm::value_ptr(forward));
            glUniform2f(at("u_depthTerms"), light.projection[2][2], light.projection[3][2]);
            glUniform1f(at("u_pixelMetres"), (targetHeight > 0 && light.projection[1][1] > 0.0f)
                                                 ? 2.0f / (light.projection[1][1] * static_cast<float>(targetHeight))
                                                 : 0.0f);
            glUniform3fv(at("u_sunDirection"), 1, glm::value_ptr(light.sunDirection));
            glUniform3fv(at("u_sunLight"), 1, glm::value_ptr(light.sunLight));
            glUniform3fv(at("u_fillLight"), 1, glm::value_ptr(light.fillLight));
            glUniform3fv(at("u_groundLight"), 1, glm::value_ptr(light.groundLight));
            glUniform3fv(at("u_groundSunLight"), 1, glm::value_ptr(light.groundSunLight));
            glUniform3fv(at("u_fillShade"), 1, glm::value_ptr(light.fillShade));
            glUniform3fv(at("u_layerShadeHue"), 1, glm::value_ptr(light.layerShadeHue));
            glUniform3fv(at("u_layerShade"), 1, glm::value_ptr(light.layerShade));
            glUniform4fv(at("u_layerNight"), 1, glm::value_ptr(light.layerNight));
            glUniform1f(at("u_exposure"), light.exposure);
            glUniform1i(at("u_hasAerialPerspective"), light.hasAerialPerspective ? 1 : 0);
            glUniform1i(at("u_aerialScattering"), AerialPerspectiveGlsl::ScatteringUnit);
            glUniform1i(at("u_aerialExtinction"), AerialPerspectiveGlsl::ExtinctionUnit);
            if (light.hasAerialPerspective)
            {
                glUniform3fv(at("u_aerialSunDirection"), 1, glm::value_ptr(light.aerialSunDirection));
                glUniform1f(at("u_aerialDistanceScale"), light.aerialDistanceScale);
                glUniform1f(at("u_aerialRadianceScale"), 1.0f);
                glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ScatteringUnit);
                glBindTexture(GL_TEXTURE_3D, aerialScatteringTexture);
                glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ExtinctionUnit);
                glBindTexture(GL_TEXTURE_3D, aerialExtinctionTexture);
            }
            HazeAndCloudLocations hazeAndClouds = FindHazeAndClouds(veilProgram);
            glUniform1i(hazeAndClouds.cloudPattern, kVeilCloudUnit);
            UseHazeAndClouds(hazeAndClouds, kVeilCloudUnit, CloudVolumeImage::ShadowMap);
            glUniform1i(at("u_sceneDepth"), kVeilDepthUnit);
            glActiveTexture(GL_TEXTURE0 + kVeilDepthUnit);
            glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
            glUniform1i(at("u_veilNoise"), kVeilNoiseUnit);
            glActiveTexture(GL_TEXTURE0 + kVeilNoiseUnit);
            glBindTexture(GL_TEXTURE_3D, veilNoise);
            glActiveTexture(GL_TEXTURE0);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            lightTarget.UseLightAndLayer();
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glDepthMask(GL_FALSE);
            glBindVertexArray(veilVertexArray);
        }
        glUniform3fv(at("u_way"), 1, glm::value_ptr(system.particles->veilWay));
        glUniform4fv(at("u_veilBox"), 1, glm::value_ptr(box));
        glUniform4f(at("u_veilShape"), look.reachMetres, look.thickMetres, look.density, look.softness);
        glUniform4f(at("u_veilPath"), look.rise, look.fall, look.waveMetres, look.speed);
        glUniform4f(at("u_veilFolds"), 1.0f / look.tongueMetres, 1.0f / look.foldMetres, look.steps, system.sunGlow);
        glUniform3fv(at("u_veilColor"), 1, glm::value_ptr(LightOf(look.color)));
        glUniform3fv(at("u_veilUnderColor"), 1, glm::value_ptr(LightOf(look.underColor)));
        glUniform1f(at("u_veilSeconds"), system.particles->veilSeconds);
        glUniform1f(at("u_ofGround"), system.ofGround ? 1.0f : 0.0f);
        glUniform1f(at("u_nearMetres"), system.nearMetres);
        glBindBuffer(GL_ARRAY_BUFFER, veilBuffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(upload.size() * sizeof(float)), upload.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 36, static_cast<GLsizei>(shown.size()));
    }
    if (!isReady)
    {
        return;
    }
    glBindVertexArray(0);
    lightTarget.UseLightAlone();
    glActiveTexture(GL_TEXTURE0 + kVeilNoiseUnit);
    glBindTexture(GL_TEXTURE_3D, 0);
    for (int unit : {kVeilDepthUnit, kVeilCloudUnit})
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE0);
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
    glDepthMask(depthWrites);
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::ReleaseVeils()
{
    if (veilProgram != 0)
    {
        GLProgram::ReleaseProgram(veilProgram);
        veilProgram = 0;
    }
    if (veilVertexArray != 0)
    {
        glDeleteVertexArrays(1, &veilVertexArray);
        veilVertexArray = 0;
    }
    if (veilBuffer != 0)
    {
        glDeleteBuffers(1, &veilBuffer);
        veilBuffer = 0;
    }
    if (veilNoise != 0)
    {
        glDeleteTextures(1, &veilNoise);
        veilNoise = 0;
    }
}
