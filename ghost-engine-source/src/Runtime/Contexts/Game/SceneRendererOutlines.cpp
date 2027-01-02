#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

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
//
// Objects of one group are drawn into one mask, so the line goes round all of
// them together. The mask holds what they cover and, apart, whether anything
// of theirs is seen there: a pixel on the seam where one meets another has
// one sample of depth, by which a part of it is hidden, and counted by what
// is seen alone it would be half covered and have a faint line.
//
// A line of the world's (OutlineComponent::isInWorld) is the same, drawn into
// the frame's light once all that is opaque is in and before what is seen
// through: an edge of the thing itself, under the dust, the glow and the
// curve. All of the world's groups are drawn once, each sample of a pixel
// keeping whose it is (the later group's, where two lie at one place, so a
// shape that is never drawn may take a part of another's mesh for its group),
// and what each covers is counted off that. Where two meet there is one line
// and not two: a group's is laid on another's pixel only where that is behind
// it, or as near and of an earlier group.
namespace
{
    constexpr int kOutlineMaskUnit = 0;
    constexpr int kOutlineNearestUnit = 1;
    constexpr int kOutlineDepthUnit = 2;
    constexpr int kOutlineOwnerUnit = 3;
    // The most groups of the world's told from one another in a frame.
    constexpr int kMostOwners = 255;
    // A line fainter than this, far off, is left out with all it costs.
    constexpr float kLeastOpacity = 0.04f;
    // The samples of a pixel the mask is drawn in.
    constexpr GLsizei kMaskSamples = 4;
    // The widest a line and its edge are together, in pixels.
    constexpr int kMostRadius = 32;
    // The screen's encoding undone, near enough for a line's colour.
    constexpr float kScreenGamma = 2.2f;
    // How far before an object a thing may be and not hide it, in metres and
    // as a share of how far off it is. One outlined by itself may wear others
    // that are not outlined with it (a can, the gauge on it); a group is all
    // there is of its thing, and what is close before it is something else.
    constexpr glm::vec2 kApartAlone(0.02f, 0.004f);
    constexpr glm::vec2 kApartInGroup(0.003f, 0.001f);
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
// How far before it a thing may be and not hide it: in metres, and a share
// of how far off it is.
uniform vec2 u_apart;
// Whose it is, where that is what is drawn; 0 for the mask.
uniform int u_owner;
// Covered, and seen.
out vec4 Seen;

float MetresOf(float stored)
{
    return u_depthTerms.y / (stored * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

void main()
{
    float own = MetresOf(gl_FragCoord.z);
    ivec2 pixel = ivec2(gl_FragCoord.xy) + u_origin;
    float there = MetresOf(texelFetch(u_depth, pixel, 0).r);
    // The frame's depth is one sample's of a pixel and this one's its
    // middle's: they part by as much as the surface climbs across a pixel,
    // by the lesser of what the frame climbs there, to the nearer of the two
    // pixels beside it each way (the other may be past an edge), and what
    // this does. Where it is seen they are the same surface; a hidden side of
    // it may climb by more than what stands before it is off, and so may the
    // ground its foot is in.
    ivec2 last = textureSize(u_depth, 0) - 1;
    ivec2 beside[4] = ivec2[](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
    float climbs[4];
    for (int side = 0; side < 4; ++side)
    {
        climbs[side] = abs(MetresOf(texelFetch(u_depth, clamp(pixel + beside[side], ivec2(0), last), 0).r) - there);
    }
    float climb = min(min(climbs[0], climbs[1]) + min(climbs[2], climbs[3]), fwidth(own));
    float apart = u_apart.x + u_apart.y * own + 0.75 * climb;
    bool isHidden = own > there + apart;
    if (u_owner > 0)
    {
        if (isHidden)
        {
            discard;
        }
        Seen = vec4(float(u_owner) / 255.0);
        return;
    }
    Seen = vec4(1.0, isHidden ? 0.0 : 1.0, 0.0, 1.0);
}
)GLSL";

    // Whose each of a pixel's samples is, before the programs that ask.
    const char* kOwnersGlsl = R"GLSL(#version 330 core
uniform sampler2DMS u_owners;

int OwnerAt(ivec2 pixel, int one)
{
    return int(round(texelFetch(u_owners, clamp(pixel, ivec2(0), textureSize(u_owners) - 1), one).r * 255.0));
}

// How many of a pixel's four samples are one's.
int SamplesOf(ivec2 pixel, int owner)
{
    int found = 0;
    for (int one = 0; one < 4; ++one)
    {
        found += OwnerAt(pixel, one) == owner ? 1 : 0;
    }
    return found;
}

// Whether a group is on both sides of a pixel, across or up and down.
bool IsWithin(ivec2 pixel, int owner)
{
    return (SamplesOf(pixel + ivec2(1, 0), owner) > 0 && SamplesOf(pixel - ivec2(1, 0), owner) > 0) ||
           (SamplesOf(pixel + ivec2(0, 1), owner) > 0 && SamplesOf(pixel - ivec2(0, 1), owner) > 0);
}

// How much of a pixel a group covers. Where it is some of it and the group
// is on both sides of it, it is a seam between two of its own parts, the
// other of which the frame's one sample of depth has hidden: all of it. Where
// it is some of it and none of what is beside it, it is a speck of something
// that lies just under what is seen there: none of it.
float CoveredBy(ivec2 pixel, int owner)
{
    int own = SamplesOf(pixel, owner);
    if (own == 0 || own == 4)
    {
        return float(own) / 4.0;
    }
    if (SamplesOf(pixel + ivec2(1, 0), owner) + SamplesOf(pixel - ivec2(1, 0), owner) +
            SamplesOf(pixel + ivec2(0, 1), owner) + SamplesOf(pixel - ivec2(0, 1), owner) == 0)
    {
        return 0.0;
    }
    bool isSeam = own + SamplesOf(pixel, 0) == 4 && IsWithin(pixel, owner);
    return isSeam ? 1.0 : float(own) / 4.0;
}

// Whose most of a pixel is, 0 where it is mostly nobody's.
int MostlyOf(ivec2 pixel)
{
    int most = 0;
    int samples = 0;
    for (int one = 0; one < 4; ++one)
    {
        int owner = OwnerAt(pixel, one);
        int found = SamplesOf(pixel, owner);
        if (found > samples || (found == samples && owner > most))
        {
            most = owner;
            samples = found;
        }
    }
    return most;
}
)GLSL";

    const char* kFullVertexShader = R"GLSL(#version 330 core
void main()
{
    vec2 corners[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(corners[gl_VertexID], 0.0, 1.0);
}
)GLSL";

    // Along the row: how many pixels off the nearest of the mask is, to the
    // right 128 and up, to the left under it, and how much of that pixel it
    // covers; nothing covered where there is none.
    const char* kNearestFragmentShader = R"GLSL(
uniform sampler2D u_mask;
// Whose line it is, of the world's groups; 0, the mask's.
uniform int u_owner;
uniform ivec2 u_origin;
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
        float covered = 0.0;
        if (u_owner > 0)
        {
            covered = CoveredBy(ivec2(column, pixel.y) + u_origin, u_owner);
        }
        else
        {
            vec2 mask = texelFetch(u_mask, ivec2(column, pixel.y), 0).rg;
            covered = mask.g > 0.0 ? mask.r : 0.0;
        }
        float away = abs(float(aside)) - covered;
        if (covered > 0.0 && away < nearest)
        {
            nearest = away;
            found = vec2((float(aside) + 128.0) / 255.0, covered);
        }
    }
    Nearest = vec4(found, 0.0, 1.0);
}
)GLSL";

    const char* kLineFragmentShader = R"GLSL(
uniform sampler2D u_mask;
uniform sampler2D u_nearest;
uniform sampler2D u_depth;
uniform int u_owner;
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
// Whether how far off it is is read where the line is, off the nearest of it
// that is seen: what is long and has things standing along it.
uniform int u_isReadThere;
// What its cover is raised by: in the world's light, where half of what is
// bright is still bright to the eye, a dark line drawn by its plain share
// would be paler and thinner than it was asked.
uniform float u_screenGamma;
layout(location = 0) out vec4 Color;
// The layer of screen colours behind it keeps what the line lets through.
layout(location = 1) out vec4 Display;

float MetresOf(float stored)
{
    return u_depthTerms.y / (stored * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy) - u_origin;
    // From the shape's edge, in pixels: under -0.5 wholly inside it.
    float off = 1.0e6;
    vec2 toward = vec2(0.0);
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
            vec2 way = vec2(round(nearest.r * 255.0) - 128.0, float(aside));
            float away = length(way) + 0.5 - nearest.g;
            if (away < off)
            {
                off = away;
                toward = way;
            }
        }
    }
    float outside = clamp(off + 0.5, 0.0, 1.0);
    float line = outside * clamp(u_linePixels - off + 0.5, 0.0, 1.0);
    float edge = 0.0;
    if (u_edgePixels > 0.0)
    {
        edge = outside * u_edgeOpacity * (1.0 - smoothstep(u_linePixels - 0.5, u_linePixels + u_edgePixels, off));
    }
    float covered = 0.0;
    if (u_owner > 0)
    {
        covered = CoveredBy(ivec2(gl_FragCoord.xy), u_owner);
    }
    else
    {
        vec2 mask = texelFetch(u_mask, pixel, 0).rg;
        covered = mask.g > 0.0 ? mask.r : 0.0;
    }
    float fill = u_fillOpacity * covered;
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
    float objectMetres = u_objectMetres;
    float inFrontMetres = u_inFrontMetres;
    if (u_isReadThere != 0 && off < 1.0e5)
    {
        // A pixel further in than its edge, whose depth may be what is
        // behind it.
        vec2 inward = toward + (length(toward) > 0.0 ? 1.5 * normalize(toward) : vec2(0.0));
        ivec2 seen = clamp(ivec2(gl_FragCoord.xy) + ivec2(round(inward)), ivec2(0), textureSize(u_depth, 0) - 1);
        objectMetres = MetresOf(texelFetch(u_depth, seen, 0).r);
        // The ground at its foot is nearer by what it comes toward the eye
        // in the line's few pixels, which is the more the farther off; up
        // close, what is held a hand before it is no ground.
        inFrontMetres = min(inFrontMetres, 0.02 + 0.012 * objectMetres);
        if (u_owner > 0)
        {
            int owner = MostlyOf(ivec2(gl_FragCoord.xy));
            // A pixel of its own it was taken to be hidden at, on a side that
            // climbs steeply by an edge: no gap to draw a line round.
            if (owner == 0 && IsWithin(ivec2(gl_FragCoord.xy), u_owner))
            {
                discard;
            }
            float about = 0.01 + 0.004 * objectMetres;
            if (owner != 0 && owner != u_owner &&
                (there < objectMetres - about || (there < objectMetres + about && owner > u_owner)))
            {
                discard;
            }
        }
    }
    float shown = u_opacity * (1.0 - smoothstep(0.7, 1.3, (objectMetres - there) / inFrontMetres));
    float cover = 1.0 - pow(1.0 - min(alpha * shown, 1.0), u_screenGamma);
    Color = vec4(color / alpha * cover, cover);
    Display = vec4(0.0, 0.0, 0.0, cover);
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
        GLProgram::LinkProgramOrNone(kFullVertexShader, (std::string(kOwnersGlsl) + kNearestFragmentShader).c_str(),
                                     "SceneRenderer/outline-nearest");
    outlineLineProgram =
        GLProgram::LinkProgramOrNone(kFullVertexShader, (std::string(kOwnersGlsl) + kLineFragmentShader).c_str(),
                                     "SceneRenderer/outline-line");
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
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, kMaskSamples, GL_RG8, madeWidth, madeHeight);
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
    makeTexture(GL_RG8, GL_RG, outlineMaskTexture, outlineMaskFramebuffer);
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
                                 const glm::mat4& projection, const std::vector<OutlineDraw>& outlines,
                                 const glm::vec3* worldLight)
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
    // Lines drawn into the world come in the middle of the frame, which may
    // read what these units hold.
    GLint boundTextures[4] = {0, 0, 0, 0};
    const int usedUnits[4] = {kOutlineMaskUnit, kOutlineNearestUnit, kOutlineDepthUnit, kOutlineOwnerUnit};
    for (int index = 0; index < 4; ++index)
    {
        glActiveTexture(GL_TEXTURE0 + usedUnits[index]);
        glGetIntegerv(usedUnits[index] == kOutlineOwnerUnit ? GL_TEXTURE_BINDING_2D_MULTISAMPLE : GL_TEXTURE_BINDING_2D,
                      &boundTextures[index]);
    }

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

    // Each group that has a line to draw: its parts, its line's numbers here
    // and the part of the picture it takes.
    struct Group
    {
        size_t first = 0;
        size_t end = 0;
        float linePixels = 1.0f;
        float edgePixels = 0.0f;
        float opacity = 1.0f;
        int radius = 1;
        glm::ivec2 origin = glm::ivec2(0);
        glm::ivec2 size = glm::ivec2(0);
        float metres = 0.0f;
    };
    std::vector<Group> groups;
    for (size_t first = 0; first < outlines.size();)
    {
        // Those of its group, which follow it, in the one mask with it.
        const OutlineDraw& outline = outlines[first];
        Group group;
        group.first = first;
        group.end = first + 1;
        while (outline.group != 0 && group.end < outlines.size() && outlines[group.end].group == outline.group)
        {
            ++group.end;
        }
        first = group.end;
        group.linePixels = std::clamp(outline.linePoints * pointPixels, 1.0f, static_cast<float>(kMostRadius) - 2.0f);
        group.opacity = outline.opacity;
        if (outline.mostMetres > 0.0f)
        {
            const glm::vec4 middle = viewProjection * outline.model *
                                     glm::vec4(0.5f * (outline.boundsMinimum + outline.boundsMaximum), 1.0f);
            const float most = outline.mostMetres * 0.5f * projection[1][1] * static_cast<float>(targetHeight) /
                               std::max(middle.w, 0.1f);
            // Under a pixel it is a pixel's line, and so much the fainter.
            group.opacity *= std::min(most, 1.0f);
            group.linePixels = std::max(std::min(group.linePixels, most), 1.0f);
        }
        if (group.opacity <= kLeastOpacity)
        {
            continue;
        }
        group.edgePixels = std::clamp(outline.edgePoints * pointPixels, 0.0f,
                                      static_cast<float>(kMostRadius) - 2.0f - group.linePixels);
        group.radius = static_cast<int>(std::ceil(group.linePixels + group.edgePixels)) + 1;
        glm::ivec2 origin(targetWidth, targetHeight);
        glm::ivec2 end(0);
        group.metres = 1.0e9f;
        for (size_t member = group.first; member < group.end; ++member)
        {
            const OutlineDraw& part = outlines[member];
            // By its middle: what is pointed out is small beside what the bend
            // comes in over, and its line's reach takes the rest.
            const glm::vec3 middle(part.model * glm::vec4(0.5f * (part.boundsMinimum + part.boundsMaximum), 1.0f));
            const glm::vec4 lowered = frameBendUp * frameBend.DropAt(middle);
            glm::ivec2 partOrigin(0);
            glm::ivec2 partSize(0);
            float partMetres = 0.0f;
            if (PlaceOnPicture(viewProjection * part.model, lowered, part.boundsMinimum, part.boundsMaximum, targetWidth,
                               targetHeight, group.radius + 1, partOrigin, partSize, partMetres))
            {
                origin = glm::min(origin, partOrigin);
                end = glm::max(end, partOrigin + partSize);
                group.metres = std::min(group.metres, partMetres);
            }
        }
        group.origin = origin;
        group.size = end - origin;
        if (group.size.x > 0 && group.size.y > 0)
        {
            groups.push_back(group);
        }
    }

    // What is the same for all of them is set once, and each uniform that is
    // not is looked up once: a vehicle and its wagons are some thirty groups.
    const auto at = [](GLuint program, const char* name) { return glGetUniformLocation(program, name); };
    const GLint maskMvp = at(outlineMaskProgram, "u_mvp");
    const GLint maskModel = at(outlineMaskProgram, "u_model");
    const GLint maskOrigin = at(outlineMaskProgram, "u_origin");
    const GLint maskApart = at(outlineMaskProgram, "u_apart");
    const GLint maskOwner = at(outlineMaskProgram, "u_owner");
    glUseProgram(outlineMaskProgram);
    glUniform1i(at(outlineMaskProgram, "u_depth"), kOutlineDepthUnit);
    glUniform2fv(at(outlineMaskProgram, "u_depthTerms"), 1, glm::value_ptr(depthTerms));
    UseBend(outlineMaskProgram, true);
    DepthRange::SetUniforms(outlineMaskProgram);
    const GLint nearestOwner = at(outlineNearestProgram, "u_owner");
    const GLint nearestOrigin = at(outlineNearestProgram, "u_origin");
    const GLint nearestSize = at(outlineNearestProgram, "u_size");
    const GLint nearestRadius = at(outlineNearestProgram, "u_radius");
    glUseProgram(outlineNearestProgram);
    glUniform1i(at(outlineNearestProgram, "u_mask"), kOutlineMaskUnit);
    glUniform1i(at(outlineNearestProgram, "u_owners"), kOutlineOwnerUnit);
    const GLint lineOwner = at(outlineLineProgram, "u_owner");
    const GLint lineOrigin = at(outlineLineProgram, "u_origin");
    const GLint lineSize = at(outlineLineProgram, "u_size");
    const GLint lineRadius = at(outlineLineProgram, "u_radius");
    const GLint lineLinePixels = at(outlineLineProgram, "u_linePixels");
    const GLint lineEdgePixels = at(outlineLineProgram, "u_edgePixels");
    const GLint lineColor = at(outlineLineProgram, "u_color");
    const GLint lineEdgeColor = at(outlineLineProgram, "u_edgeColor");
    const GLint lineEdgeOpacity = at(outlineLineProgram, "u_edgeOpacity");
    const GLint lineFillOpacity = at(outlineLineProgram, "u_fillOpacity");
    const GLint lineOpacity = at(outlineLineProgram, "u_opacity");
    const GLint lineIsReadThere = at(outlineLineProgram, "u_isReadThere");
    const GLint lineObjectMetres = at(outlineLineProgram, "u_objectMetres");
    const GLint lineInFrontMetres = at(outlineLineProgram, "u_inFrontMetres");
    glUseProgram(outlineLineProgram);
    glUniform1i(at(outlineLineProgram, "u_mask"), kOutlineMaskUnit);
    glUniform1i(at(outlineLineProgram, "u_nearest"), kOutlineNearestUnit);
    glUniform1i(at(outlineLineProgram, "u_depth"), kOutlineDepthUnit);
    glUniform1i(at(outlineLineProgram, "u_owners"), kOutlineOwnerUnit);
    glUniform2fv(at(outlineLineProgram, "u_depthTerms"), 1, glm::value_ptr(depthTerms));
    glUniform1f(at(outlineLineProgram, "u_screenGamma"), worldLight != nullptr ? kScreenGamma : 1.0f);
    DepthRange::SetUniforms(outlineLineProgram);

    // An object's shape by the mask's program, which is in use.
    auto drawShape = [&](const OutlineDraw& part)
    {
        const glm::mat4 modelViewProjection = viewProjection * part.model;
        glUniformMatrix4fv(maskMvp, 1, GL_FALSE, glm::value_ptr(modelViewProjection));
        glUniformMatrix4fv(maskModel, 1, GL_FALSE, glm::value_ptr(part.model));
        if (part.generated != nullptr)
        {
            GeneratedMeshFor(*part.generated).Draw();
        }
        else
        {
            glBindVertexArray(part.mesh->vao);
            DrawMeshIndices(0, part.mesh->indexCount);
        }
    };

    // Whose each pixel is, of the world's groups, by their order.
    const bool hasOwners = worldLight != nullptr && !groups.empty() && EnsureOutlineOwners(targetWidth, targetHeight);
    const auto ownerOf = [hasOwners](size_t number)
    {
        return (hasOwners && number < static_cast<size_t>(kMostOwners)) ? static_cast<int>(number) + 1 : 0;
    };
    if (hasOwners)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, outlineOwnerFramebuffer);
        glDisable(GL_BLEND);
        glViewport(0, 0, targetWidth, targetHeight);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(outlineMaskProgram);
        glUniform2i(maskOrigin, 0, 0);
        glUniform2fv(maskApart, 1, glm::value_ptr(kApartInGroup));
        for (size_t number = 0; number < groups.size() && ownerOf(number) > 0; ++number)
        {
            glUniform1i(maskOwner, ownerOf(number));
            for (size_t member = groups[number].first; member < groups[number].end; ++member)
            {
                drawShape(outlines[member]);
            }
        }
        glActiveTexture(GL_TEXTURE0 + kOutlineOwnerUnit);
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, outlineOwnerTexture);
    }

    for (size_t number = 0; number < groups.size(); ++number)
    {
        const Group& group = groups[number];
        const OutlineDraw& outline = outlines[group.first];
        const int owner = ownerOf(number);
        const glm::ivec2& origin = group.origin;
        const glm::ivec2& size = group.size;
        if (!EnsureOutlineTargets(size.x, size.y))
        {
            continue;
        }

        if (owner == 0)
        {
            // What it covers and whether it is seen, the most of each where its
            // faces lie over one another.
            glEnable(GL_BLEND);
            glBlendEquation(GL_MAX);
            glBindFramebuffer(GL_FRAMEBUFFER, outlineSampledFramebuffer);
            glEnable(GL_SCISSOR_TEST);
            glScissor(0, 0, size.x, size.y);
            glClear(GL_COLOR_BUFFER_BIT);
            // The whole picture's viewport, slid so that the object's part of it
            // begins at the mask's corner.
            glViewport(-origin.x, -origin.y, targetWidth, targetHeight);
            glUseProgram(outlineMaskProgram);
            glUniform2i(maskOrigin, origin.x, origin.y);
            glUniform2fv(maskApart, 1, glm::value_ptr(outline.group != 0 ? kApartInGroup : kApartAlone));
            glUniform1i(maskOwner, 0);
            for (size_t member = group.first; member < group.end; ++member)
            {
                drawShape(outlines[member]);
            }
            glBlendEquation(GL_FUNC_ADD);
            glDisable(GL_BLEND);
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, outlineSampledFramebuffer);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, outlineMaskFramebuffer);
            glBlitFramebuffer(0, 0, size.x, size.y, 0, 0, size.x, size.y, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        }

        // The nearest of it along each row.
        glDisable(GL_BLEND);
        glBindVertexArray(outlineVertexArray);
        glBindFramebuffer(GL_FRAMEBUFFER, outlineNearestFramebuffer);
        glViewport(0, 0, size.x, size.y);
        glUseProgram(outlineNearestProgram);
        glActiveTexture(GL_TEXTURE0 + kOutlineMaskUnit);
        glBindTexture(GL_TEXTURE_2D, outlineMaskTexture);
        glUniform1i(nearestOwner, owner);
        glUniform2i(nearestOrigin, origin.x, origin.y);
        glUniform2i(nearestSize, size.x, size.y);
        glUniform1i(nearestRadius, group.radius);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        // The line, over the picture, or into the light and off the layer of
        // screen colours behind it.
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        glViewport(origin.x, origin.y, size.x, size.y);
        glEnable(GL_BLEND);
        if (worldLight == nullptr)
        {
            glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        }
        else
        {
            glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            if (lightTarget.IsOn())
            {
                lightTarget.UseLightAndLayer();
                glBlendFuncSeparateiARB(0, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
        }
        // A line of the world's is a matt surface in the sky's light.
        glm::vec3 color = outline.color;
        glm::vec3 edgeColor = outline.edgeColor;
        if (worldLight != nullptr)
        {
            color = glm::pow(color, glm::vec3(kScreenGamma)) * *worldLight;
            edgeColor = glm::pow(edgeColor, glm::vec3(kScreenGamma)) * *worldLight;
        }
        glUseProgram(outlineLineProgram);
        glActiveTexture(GL_TEXTURE0 + kOutlineNearestUnit);
        glBindTexture(GL_TEXTURE_2D, outlineNearestTexture);
        glUniform1i(lineOwner, owner);
        glUniform2i(lineOrigin, origin.x, origin.y);
        glUniform2i(lineSize, size.x, size.y);
        glUniform1i(lineRadius, group.radius);
        glUniform1f(lineLinePixels, group.linePixels);
        glUniform1f(lineEdgePixels, group.edgePixels);
        glUniform3fv(lineColor, 1, glm::value_ptr(color));
        glUniform3fv(lineEdgeColor, 1, glm::value_ptr(edgeColor));
        glUniform1f(lineEdgeOpacity, outline.edgeOpacity);
        glUniform1f(lineFillOpacity, outline.fillOpacity);
        glUniform1f(lineOpacity, group.opacity);
        glUniform1i(lineIsReadThere, (outline.group != 0 || worldLight != nullptr) ? 1 : 0);
        glUniform1f(lineObjectMetres, group.metres);
        glUniform1f(lineInFrontMetres, std::max(outline.inFrontMetres, 0.01f));
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    for (int index = 3; index >= 0; --index)
    {
        glActiveTexture(GL_TEXTURE0 + usedUnits[index]);
        glBindTexture(usedUnits[index] == kOutlineOwnerUnit ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D,
                      static_cast<GLuint>(boundTextures[index]));
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    glBlendFunc(static_cast<GLenum>(blendSource), static_cast<GLenum>(blendDestination));
    if (worldLight != nullptr)
    {
        lightTarget.UseLightAlone();
    }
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

bool SceneRenderer::EnsureOutlineOwners(int width, int height)
{
    if (outlineOwnerTexture != 0 && outlineOwnerWidth == width && outlineOwnerHeight == height)
    {
        return true;
    }
    ReleaseOutlineOwners();
    GLint boundTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &boundTexture);
    glGenTextures(1, &outlineOwnerTexture);
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, outlineOwnerTexture);
    glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, kMaskSamples, GL_R8, width, height, GL_TRUE);
    glGenFramebuffers(1, &outlineOwnerFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, outlineOwnerFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D_MULTISAMPLE, outlineOwnerTexture, 0);
    const bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(boundTexture));
    if (!isComplete)
    {
        ReleaseOutlineOwners();
        return false;
    }
    outlineOwnerWidth = width;
    outlineOwnerHeight = height;
    return true;
}

void SceneRenderer::ReleaseOutlineOwners()
{
    if (outlineOwnerFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &outlineOwnerFramebuffer);
        outlineOwnerFramebuffer = 0;
    }
    if (outlineOwnerTexture != 0)
    {
        glDeleteTextures(1, &outlineOwnerTexture);
        outlineOwnerTexture = 0;
    }
    outlineOwnerWidth = 0;
    outlineOwnerHeight = 0;
}

void SceneRenderer::ReleaseOutlines()
{
    ReleaseOutlineTargets();
    ReleaseOutlineOwners();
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
