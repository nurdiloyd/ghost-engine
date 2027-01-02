#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/GroundLayer.h"
#include "Contexts/Game/TerrainShadow.h"
#include "Contexts/Game/WorldBend.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// What a polished floor mirrors of what stands round it (GroundLayerLook's
// floorMirror): a ground layer's bare floor is level, and the ground is drawn
// last of what is opaque, so before it is drawn the picture already holds all
// that stands on it. Four passes, at half the picture's size:
//
//   1. that picture and its depth, taken down to half, the nearest of each
//      four pixels;
//   2. the ground round the camera, drawn into the same two by the world
//      cube's coarse grid (MakeWorldCubeGround), in its layer's colour: the
//      dunes the floor mirrors, and what hides what stands behind them;
//   3. for each pixel, the floor's point its ray meets, whatever stands before
//      it, and from there the mirrored ray followed through that depth. Each of
//      four by four pixels leans the floor its own way within its roughness, so
//      a thing is clear at its foot and softer the farther it stands off;
//   4. the mean of those sixteen, which leaves none of their pattern.
//
// The ground's shader lays it in its stones (u_floorMirror there). Where the
// ray meets nothing the picture holds, it says so by its alpha and the stones
// show the sky's cube.
namespace
{
    // Past the units the object program reads, which stay bound through this.
    constexpr int kMirrorColorUnit = 26;
    constexpr int kMirrorDepthUnit = 27;
    constexpr int kMirrorTerrainUnit = 28;

    const char* kMirrorVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    const char* kMirrorTakeShader = R"GLSL(#version 330 core
uniform sampler2D u_color;
uniform sampler2D u_depth;
uniform float u_depthEmpty;
out vec4 FragColor;
const float kMostLight = 5.0;
void main()
{
    ivec2 last = textureSize(u_depth, 0) - 1;
    ivec2 corner = 2 * ivec2(gl_FragCoord.xy);
    float nearer = u_depthEmpty * 2.0 - 1.0;
    float nearest = u_depthEmpty;
    ivec2 place = ivec2(-1);
    for (int which = 0; which < 4; which++)
    {
        ivec2 at = min(corner + ivec2(which & 1, which >> 1), last);
        float depth = texelFetch(u_depth, at, 0).r;
        if ((depth - nearest) * nearer < 0.0)
        {
            nearest = depth;
            place = at;
        }
    }
    gl_FragDepth = nearest;
    if (place.x < 0)
    {
        FragColor = vec4(0.0);
        return;
    }
    // A lamp is many times as bright as the screen shows: held to a few times
    // white, or one of a pixel's sixteen rays that meets it is a white block.
    vec3 light = texelFetch(u_color, place, 0).rgb;
    FragColor = vec4(light / (1.0 + dot(light, vec3(0.2126, 0.7152, 0.0722)) / kMostLight), 1.0);
}
)GLSL";

    // After the version line and WorldBendGlsl.
    const char* kMirrorGroundVertexShader = R"GLSL(
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
uniform mat4 u_viewProjection;
out vec3 vWorldPosition;
out vec3 vNormal;
void main()
{
    vWorldPosition = aPos;
    vNormal = aNormal;
    gl_Position = BendClip(u_viewProjection * vec4(aPos, 1.0), aPos.xz);
}
)GLSL";

    // After the version line, TerrainShadow's and the air's: the layer lit as
    // the object program lights it, less its ripples and all that is small,
    // and with an alpha of a half, by which the last pass knows the ground.
    const char* kMirrorGroundShader = R"GLSL(
in vec3 vWorldPosition;
in vec3 vNormal;
uniform vec3 u_eye;
uniform vec3 u_sunDirection;
uniform vec3 u_sunLight;
uniform vec3 u_ambient;
uniform float u_exposure;
uniform vec3 u_layerColor;
// The layer's colour in the shade, its share, and where it ends and how softly.
uniform vec3 u_shadeColor;
uniform vec3 u_shade;
// Its colour by night, its share and its brightness.
uniform vec3 u_nightColor;
uniform vec2 u_night;
out vec4 FragColor;
const vec3 kLuminance = vec3(0.2126, 0.7152, 0.0722);
void main()
{
    float sun = max(dot(normalize(vNormal), u_sunDirection), 0.0) * TerrainSunVisibility(vWorldPosition);
    vec3 lit = u_layerColor * (u_sunLight * sun + u_ambient);
    float sunShare = clamp(sun / max(u_sunDirection.y, 0.1), 0.0, 1.0);
    float shaded = 1.0 - smoothstep(u_shade.y - 0.5 * u_shade.z, u_shade.y + 0.5 * u_shade.z + 1.0e-4, sunShare);
    float level = dot(u_ambient + u_sunLight * max(u_sunDirection.y, 0.0), kLuminance);
    lit = mix(lit, u_shadeColor * level, u_shade.x * shaded);
    vec3 night = u_nightColor * u_night.y * (dot(lit, kLuminance) / max(dot(u_nightColor, kLuminance), 1.0e-4));
    lit = mix(lit, night, u_night.x);
    if (u_hasAir == 1)
    {
        lit = ThroughAir(lit, normalize(vWorldPosition - u_eye), AirTaken(u_eye, vWorldPosition));
    }
    FragColor = vec4(min(max(lit * u_exposure, vec3(0.0)), vec3(60000.0)), 0.5);
}
)GLSL";

    // After the version line and WorldBendGlsl.
    const char* kMirrorTraceShader = R"GLSL(
uniform sampler2D u_color;
uniform sampler2D u_depth;
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform vec2 u_size;
// The projection's depth terms ([2][2], [3][2]) and its lens ([0][0], [1][1]).
uniform vec2 u_depthTerms;
uniform vec2 u_lens;
uniform mat4 u_viewToWorld;
uniform mat4 u_viewProjection;
uniform vec3 u_eye;
// How high the floor lies, and the slope its roughness leans it by at most.
uniform float u_level;
uniform float u_lean;
out vec4 FragColor;

// The floor farther than this is not followed, and what is farther along a
// mirrored ray than this is not looked for.
const float kFloorMetres = 90.0;
const float kRayMetres = 260.0;
const int kSteps = 22;

float MetresAt(ivec2 pixel)
{
    float depth = texelFetch(u_depth, pixel, 0).r;
    if ((depth - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0)
    {
        return 1.0e9;
    }
    return u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

void main()
{
    FragColor = vec4(0.0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 ndc = gl_FragCoord.xy / u_size * 2.0 - 1.0;
    vec3 seen = mat3(u_viewToWorld) * vec3(ndc / u_lens, -1.0);
    // Where that ray meets the floor as the world's bend lowers it, by how far
    // it comes down a metre: along the ground `away` metres the floor is seen
    // u_bend.z * (sqrt(away^2 + u_bend.w^2) - u_bend.w) lower than it lies.
    float along = length(seen.xz);
    float fall = -seen.y / max(along, 1.0e-5);
    float bend = u_bend.z;
    float over = u_eye.y - u_level - bend * u_bend.w;
    float steeper = fall * fall - bend * bend;
    if (fall <= bend || steeper <= 1.0e-7 || u_eye.y <= u_level)
    {
        return;
    }
    float held = fall * fall * over * over - steeper * (over * over - bend * bend * u_bend.w * u_bend.w);
    float away = (fall * over + sqrt(max(held, 0.0))) / steeper;
    if (away > kFloorMetres)
    {
        return;
    }
    vec3 floorPoint = vec3(u_eye.x + seen.x / max(along, 1.0e-5) * away, u_level,
                           u_eye.z + seen.z / max(along, 1.0e-5) * away);
    vec4 from = BendClip(u_viewProjection * vec4(floorPoint, 1.0), floorPoint.xz);
    // The layer lies over the floor here: nothing of it is seen.
    if (texelFetch(u_color, pixel, 0).a == 0.5 && MetresAt(pixel) < 0.96 * from.w - 0.35)
    {
        return;
    }

    // Which way the floor leans here, one of sixteen over four by four pixels,
    // each ring and each side of them in every two by two.
    int column = pixel.x & 3;
    int row = pixel.y & 3;
    const int order[16] = int[](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    float number = float(order[row * 4 + column]);
    float turned = 2.3999632 * number;
    vec2 lean = u_lean * sqrt((number + 0.5) / 16.0) * vec2(cos(turned), sin(turned));
    float jitter = (float(order[column * 4 + ((row + 2) & 3)]) + 0.5) / 16.0;

    vec3 view = normalize(floorPoint - u_eye);
    vec3 ray = reflect(view, normalize(vec3(lean.x, 1.0, lean.y)));
    ray = normalize(vec3(ray.x, max(ray.y, 0.01), ray.z));
    // Steps as far apart on the picture as each other, out to where the ray
    // leaves it: told without the bend, which moves it by little.
    vec4 perMetre = u_viewProjection * vec4(ray, 0.0);
    float reach = (perMetre.w < 0.0) ? min(kRayMetres, 0.9 * from.w / -perMetre.w) : kRayMetres;
    vec4 to = from + perMetre * reach;
    vec2 fromNdc = from.xy / from.w;
    vec2 wayNdc = to.xy / to.w - fromNdc;
    vec2 toEdge = (sign(wayNdc) * 1.02 - fromNdc) / (abs(wayNdc) + 1.0e-6) * sign(wayNdc);
    float share = clamp(min(toEdge.x, toEdge.y), 0.0, 1.0);

    float metresBefore = from.w;
    float stepBefore = 0.0;
    for (int number = 0; number < kSteps; number++)
    {
        float part = share * (float(number) + jitter) / float(kSteps);
        float metresAlong = reach * part * from.w / ((1.0 - part) * to.w + part * from.w);
        vec3 point = floorPoint + ray * metresAlong;
        vec4 clip = BendClip(u_viewProjection * vec4(point, 1.0), point.xz);
        vec2 place = clip.xy / clip.w * 0.5 + 0.5;
        if (clip.w <= 0.0 || any(lessThan(place, vec2(0.0))) || any(greaterThanEqual(place, vec2(1.0))))
        {
            return;
        }
        ivec2 at = ivec2(place * u_size);
        float metres = MetresAt(at);
        // Met where it goes from before what is there to behind it, and not
        // where it has gone behind a thing thinner than it is far past it. The
        // ground has no behind.
        float thick = (texelFetch(u_color, at, 0).a == 0.5) ? 4.0 + 0.25 * metres : 0.5 + 0.05 * metres;
        if (clip.w > metres + 0.01 && min(metresBefore, clip.w) < metres + thick)
        {
            float before = stepBefore;
            float after = part;
            ivec2 metAt = at;
            vec2 metPlace = place;
            for (int halving = 0; halving < 4; halving++)
            {
                float middle = 0.5 * (before + after);
                metresAlong = reach * middle * from.w / ((1.0 - middle) * to.w + middle * from.w);
                point = floorPoint + ray * metresAlong;
                clip = BendClip(u_viewProjection * vec4(point, 1.0), point.xz);
                place = clip.xy / clip.w * 0.5 + 0.5;
                at = ivec2(clamp(place, vec2(0.0), vec2(0.9999)) * u_size);
                metres = MetresAt(at);
                if (clip.w > metres + 0.01 && clip.w < metres + thick)
                {
                    after = middle;
                    metAt = at;
                    metPlace = place;
                }
                else
                {
                    before = middle;
                }
            }
            // Going over to the cube toward the picture's sides, where what is
            // mirrored would end at once as the view turns.
            vec2 side = smoothstep(vec2(0.0), vec2(0.06, 0.08), min(metPlace, 1.0 - metPlace));
            float whole = side.x * side.y * (1.0 - smoothstep(0.7 * kFloorMetres, kFloorMetres, away));
            FragColor = vec4(texelFetch(u_color, metAt, 0).rgb * whole, whole);
            return;
        }
        metresBefore = clip.w;
        stepBefore = part;
    }
}
)GLSL";

    // The mean of four by four texels, each of the sixteen ways the floor was
    // leaned once: half a texel up and along from the pixel's own middle, which
    // the ground's shader takes back.
    const char* kMirrorMeanShader = R"GLSL(#version 330 core
uniform sampler2D u_color;
out vec4 FragColor;
void main()
{
    vec2 texel = 1.0 / vec2(textureSize(u_color, 0));
    vec2 at = gl_FragCoord.xy * texel;
    FragColor = 0.25 * (textureLod(u_color, at + texel * vec2(-0.5, -0.5), 0.0) +
                        textureLod(u_color, at + texel * vec2(1.5, -0.5), 0.0) +
                        textureLod(u_color, at + texel * vec2(-0.5, 1.5), 0.0) +
                        textureLod(u_color, at + texel * vec2(1.5, 1.5), 0.0));
}
)GLSL";

    GLuint MakePicture(GLenum internalFormat, GLenum format, GLenum type, GLint filter, int width, int height)
    {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glActiveTexture(GL_TEXTURE0 + kMirrorColorUnit);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), width, height, 0, format, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        return texture;
    }
}

bool SceneRenderer::EnsureFloorMirror(int targetWidth, int targetHeight)
{
    if (hasFloorMirrorFailed || !EnsurePostResources(targetWidth, targetHeight) ||
        !EnsurePuffDepth(targetWidth, targetHeight))
    {
        return false;
    }
    if (floorMirrorTraceProgram == 0)
    {
        const std::string version = "#version 330 core\n";
        const std::string bend = WorldBendGlsl::Source();
        const std::string groundVertex = version + bend + kMirrorGroundVertexShader;
        const std::string ground = version + TerrainShadow::ReceiverGlsl() + AirGlsl() + kMirrorGroundShader;
        const std::string trace = version + bend + kMirrorTraceShader;
        floorMirrorTakeProgram =
            GLProgram::LinkProgramOrNone(kMirrorVertexShader, kMirrorTakeShader, "SceneRenderer/floor-mirror-take");
        floorMirrorGroundProgram =
            GLProgram::LinkProgramOrNone(groundVertex.c_str(), ground.c_str(), "SceneRenderer/floor-mirror-ground");
        floorMirrorTraceProgram =
            GLProgram::LinkProgramOrNone(kMirrorVertexShader, trace.c_str(), "SceneRenderer/floor-mirror");
        floorMirrorMeanProgram =
            GLProgram::LinkProgramOrNone(kMirrorVertexShader, kMirrorMeanShader, "SceneRenderer/floor-mirror-mean");
        if (floorMirrorTakeProgram == 0 || floorMirrorGroundProgram == 0 || floorMirrorTraceProgram == 0 ||
            floorMirrorMeanProgram == 0)
        {
            hasFloorMirrorFailed = true;
            LogService::Log("[SceneRenderer] The floor mirror's programs did not link; a polished floor mirrors the "
                            "sky alone.");
            return false;
        }
    }
    const glm::ivec2 size((targetWidth + 1) / 2, (targetHeight + 1) / 2);
    if (floorMirrorTexture != 0 && floorMirrorSize == size)
    {
        return true;
    }
    ReleaseFloorMirrorTargets();
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    floorMirrorSceneTexture = MakePicture(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, GL_NEAREST, size.x, size.y);
    floorMirrorDepthTexture =
        MakePicture(GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, GL_NEAREST, size.x, size.y);
    floorMirrorTracedTexture = MakePicture(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, GL_LINEAR, size.x, size.y);
    floorMirrorTexture = MakePicture(GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, GL_LINEAR, size.x, size.y);
    glGenFramebuffers(1, &floorMirrorSceneFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, floorMirrorSceneFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, floorMirrorSceneTexture, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, floorMirrorDepthTexture, 0);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &floorMirrorTracedFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, floorMirrorTracedFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, floorMirrorTracedTexture, 0);
    isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &floorMirrorFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, floorMirrorFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, floorMirrorTexture, 0);
    isComplete = isComplete && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    if (!isComplete)
    {
        ReleaseFloorMirrorTargets();
        hasFloorMirrorFailed = true;
        LogService::Log("[SceneRenderer] The floor mirror's pictures could not be made; a polished floor mirrors the "
                        "sky alone.");
        return false;
    }
    floorMirrorSize = size;
    return true;
}

void SceneRenderer::DrawFloorMirror(int targetWidth, int targetHeight, const FloorMirrorFrame& frame)
{
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint previousProgram = 0;
    GLint previousVertexArray = 0;
    GLint depthFunction = GL_LESS;
    GLint viewport[4] = {0, 0, targetWidth, targetHeight};
    GLboolean depthWrites = GL_TRUE;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVertexArray);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunction);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    // What stands, one sample a pixel, its light and its depth.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postColorFramebuffer);
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));

    GLuint program = 0;
    auto location = [&program](const char* name)
    {
        return glGetUniformLocation(program, name);
    };
    auto use = [&](GLuint nextProgram)
    {
        program = nextProgram;
        glUseProgram(program);
        glUniform1i(location("u_color"), kMirrorColorUnit);
        glUniform1i(location("u_depth"), kMirrorDepthUnit);
        DepthRange::SetUniforms(program);
    };
    auto read = [](GLuint color, GLuint depth)
    {
        glActiveTexture(GL_TEXTURE0 + kMirrorColorUnit);
        glBindTexture(GL_TEXTURE_2D, color);
        glActiveTexture(GL_TEXTURE0 + kMirrorDepthUnit);
        glBindTexture(GL_TEXTURE_2D, depth);
    };

    // Taken down to half.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, floorMirrorSceneFramebuffer);
    glViewport(0, 0, floorMirrorSize.x, floorMirrorSize.y);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_TRUE);
    use(floorMirrorTakeProgram);
    read(postColorTexture, puffDepthTexture);
    glBindVertexArray(postVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // The ground round it, over and under what stands as it lies.
    const GroundLayerLook& look = *frame.look;
    const glm::mat4 viewProjection = frame.projection * frame.view;
    read(0, 0);
    glDepthFunc(DepthRange::Nearer());
    use(floorMirrorGroundProgram);
    UseBend(program, true);
    UseAirIn(program);
    terrainShadow.Use(program, kMirrorTerrainUnit, frame.hasTerrainShadow);
    glUniformMatrix4fv(location("u_viewProjection"), 1, GL_FALSE, glm::value_ptr(viewProjection));
    glUniform3fv(location("u_eye"), 1, glm::value_ptr(frame.eye));
    glUniform3fv(location("u_sunDirection"), 1, glm::value_ptr(frame.sunDirection));
    glUniform3fv(location("u_sunLight"), 1, glm::value_ptr(frame.sunLight));
    glUniform3fv(location("u_ambient"), 1, glm::value_ptr(frame.ambient));
    glUniform1f(location("u_exposure"), frame.exposure);
    glUniform3fv(location("u_layerColor"), 1, glm::value_ptr(frame.layerColor));
    glUniform3fv(location("u_shadeColor"), 1, glm::value_ptr(frame.shadeColor));
    glUniform3f(location("u_shade"), look.shadeAmount, look.shadeEdge, look.shadeSoftness);
    glUniform3fv(location("u_nightColor"), 1, glm::value_ptr(frame.nightColor));
    glUniform2f(location("u_night"), frame.nightShare, frame.nightBrightness);
    for (const WorldCubeGround& ground : worldCubeGrounds)
    {
        if (ground.indexCount > 0)
        {
            glBindVertexArray(ground.vertexArray);
            glDrawElements(GL_TRIANGLES, ground.indexCount, GL_UNSIGNED_INT, nullptr);
        }
    }

    // What the floor mirrors of the two.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, floorMirrorTracedFramebuffer);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    use(floorMirrorTraceProgram);
    UseBend(program, true);
    read(floorMirrorSceneTexture, floorMirrorDepthTexture);
    glm::mat4 viewToWorld = glm::inverse(frame.view);
    glUniform2f(location("u_size"), static_cast<float>(floorMirrorSize.x), static_cast<float>(floorMirrorSize.y));
    glUniform2f(location("u_depthTerms"), frame.projection[2][2], frame.projection[3][2]);
    glUniform2f(location("u_lens"), frame.projection[0][0], frame.projection[1][1]);
    glUniformMatrix4fv(location("u_viewToWorld"), 1, GL_FALSE, glm::value_ptr(viewToWorld));
    glUniformMatrix4fv(location("u_viewProjection"), 1, GL_FALSE, glm::value_ptr(viewProjection));
    glUniform3fv(location("u_eye"), 1, glm::value_ptr(frame.eye));
    glUniform1f(location("u_level"), frame.level);
    glUniform1f(location("u_lean"), look.floorPolishRoughness * look.floorPolishRoughness);
    glBindVertexArray(postVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // And its mean.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, floorMirrorFramebuffer);
    use(floorMirrorMeanProgram);
    read(floorMirrorTracedTexture, 0);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    read(0, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindVertexArray(static_cast<GLuint>(previousVertexArray));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glDepthFunc(static_cast<GLenum>(depthFunction));
    glDepthMask(depthWrites);
    if (wasDepthTesting)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (wasBlending)
    {
        glEnable(GL_BLEND);
    }
    if (wasCulling)
    {
        glEnable(GL_CULL_FACE);
    }
    if (wasScissoring)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glUseProgram(static_cast<GLuint>(previousProgram));
}

void SceneRenderer::ReleaseFloorMirrorTargets()
{
    for (GLuint* framebuffer : {&floorMirrorSceneFramebuffer, &floorMirrorTracedFramebuffer, &floorMirrorFramebuffer})
    {
        if (*framebuffer != 0)
        {
            glDeleteFramebuffers(1, framebuffer);
            *framebuffer = 0;
        }
    }
    for (GLuint* texture :
         {&floorMirrorSceneTexture, &floorMirrorDepthTexture, &floorMirrorTracedTexture, &floorMirrorTexture})
    {
        if (*texture != 0)
        {
            glDeleteTextures(1, texture);
            *texture = 0;
        }
    }
    floorMirrorSize = glm::ivec2(0);
}

void SceneRenderer::ReleaseFloorMirror()
{
    ReleaseFloorMirrorTargets();
    for (GLuint* program :
         {&floorMirrorTakeProgram, &floorMirrorGroundProgram, &floorMirrorTraceProgram, &floorMirrorMeanProgram})
    {
        if (*program != 0)
        {
            GLProgram::ReleaseProgram(*program);
            *program = 0;
        }
    }
}
