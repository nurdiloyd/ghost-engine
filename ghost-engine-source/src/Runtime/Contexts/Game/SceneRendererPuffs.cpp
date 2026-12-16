#include "Contexts/Game/SceneRenderer.h"
#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/DepthRange.h"
#include "Contexts/Game/PuffGlsl.h"
#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/RasterDebug.h"
#include "Contexts/Game/SceneService.h"
#include "Contexts/Game/ToneCurveGlsl.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// Soft particles (sands-engine.md E37): every puff ParticleSystem's puffs,
// drawn after what is seen through as quads that face the camera, back to
// front, each one lit by the scene's light and faded against the depth the
// frame was drawn with. A puff with a stretch is a streak (E45): a quad along
// it, turned about it to face the camera, no thinner than about a pixel. A
// crisp system's puffs are 2D sprites (E55): whole to their edges, cut there
// over about a pixel, and lit by their own light as far as its glow says; a
// flat system's lie flat instead of facing the camera. A solid system's are
// bits of the ground and not dust in the air (E56): lit by the sun's light
// whole and the fill's in the scene's shade, as a surface is. A system seen
// through (E60) is drawn whole through what stands within its seenThroughMetres
// in front of a puff, and hidden behind what stands farther. A system with a
// picture draws it over each puff's square, a flipbook's cell a puff, and one
// lit across lights each round puff as a ball (graphics-quality.md M5). One
// whose picture is lit from six ways lights it as the volume it was baked from,
// a puff may be turned, and dust takes the light a surface beside it takes:
// the sky from above, the ground from below, both in the scene's shade (E115).
// And dust shades dust (DustShadow, E121), looked up at each corner, so a cloud
// has a lit side and a shaded one across its puffs. Ribbons of dust are drawn
// before them, in the same light (SceneRendererRibbons.cpp).
namespace
{
    // The systems' pictures (graphics-quality.md M5), past the air's tables:
    // so many at once, so puffs of that many pictures among each other, back
    // to front, are one draw and not one each (E115). The last units every GL
    // has in a fragment shader.
    constexpr int kPuffImageUnit = PuffGlsl::OwnUnit;
    constexpr int kMostPuffImages = 4;
    // Floats a puff hands the GPU: its centre and radius, its colour and
    // opacity, its batch's softness, sun glow, crispness, flatness and
    // solidness (1, 2 and 4 of one whole number; E55, E56) and own light's
    // share (E55), and its stretch (E45) and its batch's brightness, and how
    // far it is seen through what stands in front of it (E60), the cell of
    // its system's flipbook it shows and the flipbook's columns and rows
    // (graphics-quality.md M5; picture and lit across are 8 and 16 of the
    // whole number, a picture lit from six ways 32); how far it is turned and
    // which of the draw's pictures is its own (E115), and how near the camera
    // it fades away and how much of the sun it takes (E121).
    constexpr int kPuffFloats = 24;
    constexpr int kPuffAttributes = kPuffFloats / 4;

    const char* kPuffVertexShader = R"GLSL(
layout(location = 0) in vec4 a_puff;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec4 a_style;
layout(location = 3) in vec4 a_stretch;
layout(location = 4) in vec4 a_through;
layout(location = 5) in vec4 a_turn;
uniform mat4 u_viewProjection;
uniform vec3 u_cameraRight;
uniform vec3 u_cameraUp;
uniform vec3 u_cameraPosition;
// The metres a pixel spans a metre from the camera (E45).
uniform float u_pixelMetres;
out vec2 vCorner;
out vec3 vWorldPosition;
flat out vec4 vColor;
flat out vec4 vStyle;
flat out float vBrightness;
flat out float vSolid;
flat out float vRadius;
flat out float vVisibility;
flat out float vHalfLength;
flat out float vThinning;
flat out float vSeenThrough;
flat out vec4 vImage;
flat out float vLitAcross;
// How a puff lies (E115): its picture's right, its up and the way out of
// it, in the world; which of the draw's pictures is its own; where its picture
// is lit from six ways, the sun's way and the sky's as the picture has them (to
// its right, above it, toward the eye); and the share of the sun the ground
// under it has.
flat out vec3 vPictureRight;
flat out vec3 vPictureUp;
flat out vec3 vPictureOut;
flat out float vSlot;
flat out float vLitSixWays;
flat out vec3 vSunWay;
flat out vec3 vUpWay;
flat out float vGroundSun;
// What the dust between it and the sun leaves a corner of it (E121), and how
// near the camera it fades away.
out float vDustSun;
flat out float vNearMetres;

// A way in the world as the puff's picture has it.
vec3 PictureWay(vec3 way)
{
    return vec3(dot(way, vPictureRight), dot(way, vPictureUp), dot(way, vPictureOut));
}

// A puff is a quad facing the camera, its corners from the vertex's number,
// and the sun's shadow, and a cloud's, looked up once, at its centre: a puff
// is soft, and puffs overlap many times over, which a lookup a pixel would
// pay for. A streak (E45) is a quad along its stretch, as wide as its radius
// across it, turned about it to face the camera, and round at its ends; drawn
// no thinner than three quarters of a pixel either side, and as much fainter
// as it was drawn wider. Its corner is in its drawn radii, the line's own
// half length among them along it. A flat one (E55) lies in the plane of its
// line and the level across it, a round one level, drawn no thinner than
// a pixel as it is seen, however slant, and as white.
void main()
{
    float cloudLight = DustCloudLight(a_puff.xyz);
    vec2 corners[4] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0), vec2(1.0, 1.0));
    vec2 corner = corners[gl_VertexID];
    float radius = a_puff.w;
    float halfLength = length(a_stretch.xyz);
    vec2 turn = vec2(cos(a_turn.x), sin(a_turn.x));
    vPictureRight = u_cameraRight * turn.x + u_cameraUp * turn.y;
    vPictureUp = u_cameraUp * turn.x - u_cameraRight * turn.y;
    vPictureOut = cross(u_cameraRight, u_cameraUp);
    vec3 world = a_puff.xyz + (vPictureRight * corner.x + vPictureUp * corner.y) * radius;
    vCorner = corner;
    vHalfLength = 0.0;
    vThinning = 1.0;
    int flags = int(a_style.z + 0.5);
    if ((flags & 2) != 0)
    {
        vec3 along = vec3(0.0, 0.0, 1.0);
        vec3 across = vec3(1.0, 0.0, 0.0);
        if (halfLength > 0.0)
        {
            along = a_stretch.xyz / halfLength;
            vec3 level = cross(along, vec3(0.0, 1.0, 0.0));
            across = (length(level) > 0.001) ? normalize(level) : vec3(1.0, 0.0, 0.0);
        }
        vec3 toCamera = u_cameraPosition - a_puff.xyz;
        float fromCamera = max(length(toCamera), 0.001);
        vec3 view = toCamera / fromCamera;
        // How much of its width the view sees, across its line as the line
        // is seen: its face's share of the view over its line's, so none is
        // lost for one running away from the camera and all but the slant's
        // sine for one running across it; a round one's by its face, the
        // way it is seen slantest.
        float faceSeen = abs(dot(normalize(cross(across, along)), view));
        float alongView = dot(along, view);
        float lineSeen = (halfLength > 0.0) ? sqrt(max(1.0 - alongView * alongView, 0.0)) : 1.0;
        float seen = clamp(faceSeen / max(lineSeen, 0.05), 0.05, 1.0);
        // Never thinner than a pixel as it is seen, and as white: a flat line
        // far off stays a crisp line a pixel wide, where one widened further
        // and faded to keep its light looked smeared and washed out.
        float drawnRadius = max(radius, 0.5 * u_pixelMetres * fromCamera / seen);
        vThinning = 1.0;
        radius = drawnRadius;
        vHalfLength = halfLength / radius;
        world = a_puff.xyz + across * (corner.x * radius) + along * (corner.y * (halfLength + radius));
        vCorner = vec2(corner.x, corner.y * (vHalfLength + 1.0));
    }
    else if (halfLength > 0.0)
    {
        vec3 along = a_stretch.xyz / halfLength;
        vec3 toCamera = u_cameraPosition - a_puff.xyz;
        float distance = max(length(toCamera), 0.001);
        vec3 across = cross(along, toCamera / distance);
        float acrossLength = length(across);
        float drawnRadius = max(radius, 0.75 * u_pixelMetres * distance);
        vThinning = radius / drawnRadius;
        radius = drawnRadius;
        if (acrossLength > 0.001)
        {
            // Seen end on, the line is the round dot it would be.
            vHalfLength = halfLength / radius;
            world = a_puff.xyz + (across / acrossLength) * (corner.x * radius) +
                    along * (corner.y * (halfLength + radius));
            vCorner = vec2(corner.x, corner.y * (vHalfLength + 1.0));
        }
        else
        {
            world = a_puff.xyz + (u_cameraRight * corner.x + u_cameraUp * corner.y) * radius;
        }
    }
    vWorldPosition = world;
    vColor = a_color;
    vStyle = vec4(a_style.xy, float(flags & 1), a_style.w);
    vBrightness = a_stretch.w;
    vSolid = float((flags >> 2) & 1);
    vRadius = radius + halfLength;
    vSeenThrough = a_through.x;
    // Its picture's flipbook (M5): whether it has one, its cell, columns and
    // rows; and lit across, a round puff facing the camera only.
    vImage = vec4(float((flags >> 3) & 1), a_through.yzw);
    bool isRound = (flags & 2) == 0 && halfLength <= 0.0;
    vLitAcross = ((flags & 16) != 0 && isRound) ? 1.0 : 0.0;
    // A picture lit from six ways (E115): on a streak or a flat puff its
    // light is the mean of them.
    vLitSixWays = ((flags & 32) != 0) ? (isRound ? 2.0 : 1.0) : 0.0;
    vSlot = a_turn.y;
    vSunWay = PictureWay(u_sunDirection);
    vUpWay = PictureWay(vec3(0.0, 1.0, 0.0));
    // And in a heightfield's far shadow (TerrainShadow): dust in a dune's
    // shade is not lit by the sun.
    vDustSun = DustSunShare(mix(a_puff.xyz, world, 0.8));
    vNearMetres = a_turn.z;
    float terrainSun = TerrainSunVisibility(a_puff.xyz);
    // Thick dust in a thing's shadow is lit by the dust beside it that is not
    // (E121): as much of the sun's light goes round in it as it takes.
    vVisibility = min(max(SunVisibility(a_puff.xyz, u_sunDirection), a_turn.w), terrainSun) * cloudLight;
    vGroundSun = terrainSun * cloudLight;
    gl_Position = u_viewProjection * vec4(world, 1.0);
}
)GLSL";

    const char* kPuffFragmentShaderHead = R"GLSL(
in vec2 vCorner;
in vec3 vWorldPosition;
flat in vec4 vColor;
flat in vec4 vStyle;
flat in float vBrightness;
flat in float vSolid;
flat in float vRadius;
flat in float vVisibility;
flat in float vHalfLength;
flat in float vThinning;
flat in float vSeenThrough;
flat in vec4 vImage;
flat in float vLitAcross;
flat in vec3 vPictureRight;
flat in vec3 vPictureUp;
flat in vec3 vPictureOut;
flat in float vSlot;
flat in float vLitSixWays;
flat in vec3 vSunWay;
flat in vec3 vUpWay;
flat in float vGroundSun;
in float vDustSun;
flat in float vNearMetres;
uniform vec3 u_cameraRight;
uniform vec3 u_cameraUp;
uniform sampler2D u_puffImages[4];
)GLSL";

    // How a puff takes a light across its face (graphics-quality.md M5, E115),
    // the lamps' among them.
    const char* kPuffFaceGlsl = R"GLSL(
// A ball's light across its face (graphics-quality.md M5), by the cosine of
// the angle between its normal and the light: wrapped, so the side away is
// not black, as light through a puff is not: 2 facing it, 0.5 away, and 1
// over a ball's whole surface, the light of a puff lit the same all over.
float AcrossLight(float facingCosine)
{
    float facing = clamp(facingCosine * 0.5 + 0.5, 0.0, 1.0);
    return 0.5 + 1.5 * facing * facing;
}

// A picture lit from six ways (E115), read once a pixel in main: its left
// half's light from the right, above and behind, its right half's from the
// left, below and the front.
vec3 g_lightFrom = vec3(0.5);
vec3 g_lightFromOther = vec3(0.5);

// What of a light coming from `way`, as the picture has it, reaches the eye:
// each of the three ways it comes from by the square of its share, twice
// over, so a puff lit the same from everywhere is about as light as one lit
// the same all over.
float SixWaysLight(vec3 way)
{
    vec3 share = way * way;
    return 2.0 * (share.x * (way.x > 0.0 ? g_lightFrom.r : g_lightFromOther.r) +
                  share.y * (way.y > 0.0 ? g_lightFrom.g : g_lightFromOther.g) +
                  share.z * (way.z > 0.0 ? g_lightFromOther.b : g_lightFrom.b));
}

// A lamp's way as the picture has it, as the vertex shader gives the sun's.
vec3 PictureWay(vec3 way)
{
    return vec3(dot(way, vPictureRight), dot(way, vPictureUp), dot(way, vPictureOut));
}

// The way out of the puff's face where it is drawn, set in main.
vec3 g_face = vec3(0.0, 1.0, 0.0);

// How much of a lamp's light from this way the puff sends to the eye
// (PuffGlsl::Lamps).
float LampSide(vec3 way)
{
    if (vLitSixWays > 1.5)
    {
        return SixWaysLight(PictureWay(way));
    }
    return (vLitAcross > 0.5) ? AcrossLight(dot(g_face, way)) : 1.0;
}
)GLSL";

    const char* kPuffFragmentShaderMain = R"GLSL(
// The draw's picture that is this puff's own (E115). The slot is the puff's,
// so the whole quad takes one branch and its mip's derivatives hold.
vec4 PuffTexel(vec2 place)
{
    if (vSlot < 0.5)
    {
        return texture(u_puffImages[0], place);
    }
    if (vSlot < 1.5)
    {
        return texture(u_puffImages[1], place);
    }
    if (vSlot < 2.5)
    {
        return texture(u_puffImages[2], place);
    }
    return texture(u_puffImages[3], place);
}

// One cell of the flipbook at `across` over it, 0 to 1 left to right and
// bottom to top: cells counted left to right from the picture's top row,
// which a decoded picture holds at the top of its texture. `otherHalf` reads
// the right half of a picture lit from six ways (E115), 0 its left.
vec4 PuffCell(float cell, vec2 across, float otherHalf)
{
    float columns = max(vImage.z, 1.0);
    float rows = max(vImage.w, 1.0);
    float column = mod(cell, columns);
    float row = floor(cell / columns);
    vec2 place = vec2((column + across.x) / columns, (rows - 1.0 - row + across.y) / rows);
    if (vLitSixWays > 0.5)
    {
        place.x = 0.5 * (place.x + otherHalf);
    }
    return PuffTexel(place);
}

// The puff's picture (M5) where it is drawn: its cell, blended into the
// next by the frame's fraction.
vec4 PuffImage(vec2 across, float otherHalf)
{
    float cells = max(vImage.z * vImage.w, 1.0);
    float frame = mod(max(vImage.y, 0.0), cells);
    float first = floor(frame);
    vec4 shown = PuffCell(first, across, otherHalf);
    float blend = frame - first;
    if (blend > 0.001)
    {
        shown = mix(shown, PuffCell(mod(first + 1.0, cells), across, otherHalf), blend);
    }
    return shown;
}

void main()
{
    // Round and soft: whole at the centre, gone at the edge; a streak (E45)
    // as soft across it all along its line, and round at its ends. A crisp
    // one (E55) whole to its edge, cut there over about a pixel.
    vec2 fromLine = vec2(vCorner.x, max(abs(vCorner.y) - vHalfLength, 0.0));
    float reach = dot(fromLine, fromLine);
    // What a pixel spans of it, taken before any pixel of the quad is
    // discarded, where the derivatives still hold.
    float fromMiddle = sqrt(reach);
    float pixel = max(fwidth(fromMiddle), 0.0001);
    // A picture (M5) over the whole square, a streak's along its length:
    // its alpha the shape. Read before any pixel is discarded, where its
    // mip's derivatives hold; the picture is the puff's alone, so the whole
    // quad takes the same branch.
    bool hasImage = vImage.x > 0.5;
    vec4 texel = vec4(1.0);
    if (hasImage)
    {
        vec2 across = vec2(vCorner.x, vCorner.y / (vHalfLength + 1.0)) * 0.5 + 0.5;
        texel = PuffImage(across, 0.0);
        if (vLitSixWays > 0.5)
        {
            g_lightFrom = texel.rgb;
            g_lightFromOther = PuffImage(across, 1.0).rgb;
        }
    }
    else if (reach >= 1.0)
    {
        discard;
    }
    float shape = (1.0 - reach) * (1.0 - reach);
    if (hasImage)
    {
        shape = texel.a;
    }
    else if (vStyle.z > 0.5)
    {
        shape = 1.0 - smoothstep(1.0 - pixel, 1.0, fromMiddle);
    }
    // Faded where what is drawn behind it comes within its softness, and
    // where the camera comes within half its reach; a streak drawn wider than
    // it is as much fainter.
    float behind = DepthInMetres(texelFetch(u_sceneDepth, ivec2(gl_FragCoord.xy), 0).r) -
                   DepthInMetres(gl_FragCoord.z);
    float soft = clamp(behind / max(vStyle.x, 0.001), 0.0, 1.0);
    // Seen through (E60): whole through what stands no farther in front of
    // it than its system says, fading out over the last tenth of that.
    if (vSeenThrough > 0.0 && behind < 0.0)
    {
        soft = 1.0 - smoothstep(0.9 * vSeenThrough, vSeenThrough, -behind);
    }
    float fromCamera = length(vWorldPosition - u_cameraPosition);
    float near = clamp(fromCamera / max(vRadius, 0.01) - 0.5, 0.0, 1.0);
    // Or sooner, where its system says how near (E121).
    if (vNearMetres > 0.0)
    {
        near *= smoothstep(0.33 * vNearMetres, vNearMetres, fromCamera);
    }
    float alpha = vColor.a * vThinning * shape * soft * near;
    if (alpha <= 0.002)
    {
        discard;
    }
    // Lit as fine dust is: 0.6 of the sun's light on a face turned to it,
    // where its shadow does not fall, brighter seen toward the sun by the
    // batch's glow, and the fill's. A solid one (E56) is a bit of the
    // ground: the sun's light whole, as on a face turned to it, and the
    // fill's, from above. Dust in the air is lit by the sky from above and by
    // the ground from below, half and half where it is lit the same all over
    // (E115), both in the scene's shade as a surface's fill is (the object
    // program's E27): under the sky's fill alone it was grey over orange sand.
    vec3 toPuff = normalize(vWorldPosition - u_cameraPosition);
    float forward = max(dot(toPuff, u_sunDirection), 0.0);
    forward = forward * forward * forward * forward;
    // Lit across its face (M5): a ball's normal where this pixel is on it,
    // its face toward the camera, and the sun's and each lamp's light by it.
    vec3 normal = -toPuff;
    float sunAcross = 1.0;
    if (vLitAcross > 0.5)
    {
        float onFace = min(dot(vCorner, vCorner), 1.0);
        normal = normalize(vPictureRight * vCorner.x + vPictureUp * vCorner.y - toPuff * sqrt(1.0 - onFace));
        sunAcross = AcrossLight(dot(normal, u_sunDirection));
    }
    // How much of the sky's light and the ground's reaches the eye.
    float fromAbove = mix(0.5, 1.0, vSolid);
    float fromBelow = mix(0.5, 0.0, vSolid);
    if (vLitAcross > 0.5)
    {
        fromAbove = 0.5 + 0.5 * normal.y;
        fromBelow = 1.0 - fromAbove;
    }
    if (vLitSixWays > 0.5)
    {
        // The sky and the ground are wide: half of each by the way it comes
        // from, half from every side of it.
        float mean = (dot(g_lightFrom, vec3(1.0)) + dot(g_lightFromOther, vec3(1.0))) / 3.0;
        sunAcross = mean;
        fromAbove = 0.5 * mean;
        fromBelow = 0.5 * mean;
        if (vLitSixWays > 1.5)
        {
            sunAcross = SixWaysLight(vSunWay);
            fromAbove = 0.25 * (mean + SixWaysLight(vUpWay));
            fromBelow = 0.25 * (mean + SixWaysLight(-vUpWay));
        }
    }
    vec3 ground = u_groundLight + vGroundSun * u_groundSunLight;
    // Dust deep in a cloud gets less of the sun's light through it (E121), and
    // half as much less of the sky's, which comes from every side.
    vec3 light = u_sunLight * (mix(0.6, 1.0, vSolid) * vVisibility * vDustSun * sunAcross *
                               (1.0 + vStyle.y * forward)) +
                 (u_fillLight * fromAbove + ground * fromBelow) * u_fillShade * (0.5 + 0.5 * vDustSun);
    // A sprite's own light (E55): its colour as level ground in the sun is
    // lit, unshadowed, its brightness times, by its glow's share.
    if (vStyle.w > 0.0)
    {
        vec3 levelLight = u_sunLight * max(u_sunDirection.y, 0.0) + u_fillLight;
        light = mix(light, vBrightness * levelLight, vStyle.w);
    }
    // The lamps' (M5), as the sun's: 0.6 on fine dust, whole on a solid one.
    g_face = normal;
    light += PuffLamps(vWorldPosition) * mix(0.6, 1.0, vSolid);
    vec3 albedo = DecodeSrgb(vColor.rgb);
    if (hasImage && vLitSixWays < 0.5)
    {
        albedo *= DecodeSrgb(texel.rgb);
    }
    FragColor = vec4(DustSeen(albedo, light, vWorldPosition), alpha);
    FragDisplay = vec4(0.0, 0.0, 0.0, alpha);
}
)GLSL";
}

void SceneRenderer::FindPuffLocations(GLuint program, PuffLocations& locations)
{
    locations.viewProjection = glGetUniformLocation(program, "u_viewProjection");
    locations.cameraRight = glGetUniformLocation(program, "u_cameraRight");
    locations.cameraUp = glGetUniformLocation(program, "u_cameraUp");
    locations.cameraPosition = glGetUniformLocation(program, "u_cameraPosition");
    locations.depthTerms = glGetUniformLocation(program, "u_depthTerms");
    locations.sceneDepth = glGetUniformLocation(program, "u_sceneDepth");
    locations.sunDirection = glGetUniformLocation(program, "u_sunDirection");
    locations.sunLight = glGetUniformLocation(program, "u_sunLight");
    locations.fillLight = glGetUniformLocation(program, "u_fillLight");
    locations.groundLight = glGetUniformLocation(program, "u_groundLight");
    locations.groundSunLight = glGetUniformLocation(program, "u_groundSunLight");
    locations.fillShade = glGetUniformLocation(program, "u_fillShade");
    locations.exposure = glGetUniformLocation(program, "u_exposure");
    locations.toneMapping = glGetUniformLocation(program, "u_toneMapping");
    locations.keepColor = glGetUniformLocation(program, "u_keepColor");
    locations.hasAerialPerspective = glGetUniformLocation(program, "u_hasAerialPerspective");
    locations.aerialSunDirection = glGetUniformLocation(program, "u_aerialSunDirection");
    locations.aerialDistanceScale = glGetUniformLocation(program, "u_aerialDistanceScale");
    locations.aerialRadianceScale = glGetUniformLocation(program, "u_aerialRadianceScale");
    locations.pixelMetres = glGetUniformLocation(program, "u_pixelMetres");
}

bool SceneRenderer::EnsurePuffProgram()
{
    if (puffProgram != 0)
    {
        return true;
    }
    if (hasPuffProgramFailed)
    {
        return false;
    }
    const std::string version = "#version 330 core\n";
    std::string vertexShader =
        version + SunShadowMap::ReceiverGlsl() + TerrainShadow::ReceiverGlsl() + DustShadow::ReceiverGlsl() +
        CloudGlsl() + PuffGlsl::CloudLight() + kPuffVertexShader;
    std::string fragmentShader = version + ClusteredLampsHeader() + kPuffFragmentShaderHead +
                                 PuffGlsl::LightUniforms() + ToneCurveGlsl::Srgb() + ToneCurveGlsl::ToneMap() +
                                 AerialPerspectiveGlsl::Source() + PuffGlsl::Seen() + kPuffFaceGlsl +
                                 PuffGlsl::Lamps() + kPuffFragmentShaderMain;
    puffProgram = GLProgram::LinkProgram(vertexShader.c_str(), fragmentShader.c_str(), "SceneRenderer/puffs");
    if (puffProgram == 0)
    {
        hasPuffProgramFailed = true;
        LogService::Log("[SceneRenderer] The puffs' program did not link; puffs are not drawn.");
        return false;
    }
    FindPuffLocations(puffProgram, puffLocations);
    puffLook = CameraLooks::Find(puffProgram);
    puffHazeAndClouds = FindHazeAndClouds(puffProgram);
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    glUseProgram(puffProgram);
    glUniform1i(puffLocations.sceneDepth, PuffGlsl::DepthUnit);
    glUniform1i(puffHazeAndClouds.cloudPattern, PuffGlsl::CloudUnit);
    const GLint imageUnits[kMostPuffImages] = {kPuffImageUnit, kPuffImageUnit + 1, kPuffImageUnit + 2,
                                               kPuffImageUnit + 3};
    glUniform1iv(glGetUniformLocation(puffProgram, "u_puffImages"), kMostPuffImages, imageUnits);
    glUniform1i(glGetUniformLocation(puffProgram, "u_aerialScattering"), AerialPerspectiveGlsl::ScatteringUnit);
    glUniform1i(glGetUniformLocation(puffProgram, "u_aerialExtinction"), AerialPerspectiveGlsl::ExtinctionUnit);
    glUseProgram(static_cast<GLuint>(current));

    // Its attributes a puff, read once a copy; the quad's corners are the
    // vertex shader's own.
    glGenVertexArrays(1, &puffVertexArray);
    glGenBuffers(1, &puffBuffer);
    glBindVertexArray(puffVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, puffBuffer);
    for (int attribute = 0; attribute < kPuffAttributes; ++attribute)
    {
        glEnableVertexAttribArray(attribute);
        glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kPuffFloats * sizeof(float),
                              reinterpret_cast<const void*>(attribute * 4 * sizeof(float)));
        glVertexAttribDivisor(attribute, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

bool SceneRenderer::EnsurePuffDepth(int targetWidth, int targetHeight)
{
    // The target's depth must be a renderbuffer whose format the copy can
    // take: a blit carries depth only between the same formats.
    GLint objectType = GL_NONE;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &objectType);
    if (objectType != GL_RENDERBUFFER)
    {
        return false;
    }
    GLint objectName = 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                          GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &objectName);
    GLint boundRenderbuffer = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &boundRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(objectName));
    GLint format = 0;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &format);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(boundRenderbuffer));
    if (format != GL_DEPTH_COMPONENT32F && format != GL_DEPTH_COMPONENT24 && format != GL_DEPTH24_STENCIL8)
    {
        return false;
    }
    if (puffDepthTexture != 0 && puffDepthWidth == targetWidth && puffDepthHeight == targetHeight &&
        puffDepthFormat == format)
    {
        return true;
    }
    if (puffDepthFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &puffDepthFramebuffer);
        puffDepthFramebuffer = 0;
    }
    if (puffDepthTexture != 0)
    {
        glDeleteTextures(1, &puffDepthTexture);
        puffDepthTexture = 0;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGenTextures(1, &puffDepthTexture);
    glActiveTexture(GL_TEXTURE0 + PuffGlsl::DepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    GLenum pixelFormat = (format == GL_DEPTH24_STENCIL8) ? GL_DEPTH_STENCIL : GL_DEPTH_COMPONENT;
    GLenum pixelType = (format == GL_DEPTH24_STENCIL8) ? GL_UNSIGNED_INT_24_8
                       : (format == GL_DEPTH_COMPONENT32F) ? GL_FLOAT : GL_UNSIGNED_INT;
    glTexImage2D(GL_TEXTURE_2D, 0, format, targetWidth, targetHeight, 0, pixelFormat, pixelType, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    // Bound as both while it is made, so its own read and draw buffers are
    // set and the frame's target is never touched.
    glGenFramebuffers(1, &puffDepthFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, puffDepthFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, (format == GL_DEPTH24_STENCIL8) ? GL_DEPTH_STENCIL_ATTACHMENT
                                                                           : GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_2D, puffDepthTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    if (!isComplete)
    {
        glDeleteFramebuffers(1, &puffDepthFramebuffer);
        glDeleteTextures(1, &puffDepthTexture);
        puffDepthFramebuffer = 0;
        puffDepthTexture = 0;
        return false;
    }
    puffDepthWidth = targetWidth;
    puffDepthHeight = targetHeight;
    puffDepthFormat = format;
    return true;
}

// The puffs that take of the sun's light for what is behind them (E121), where
// their systems' objects place them.
void SceneRenderer::GatherDustCasters()
{
    dustCasters.clear();
    entt::registry& registry = scene.GetRegistry();
    auto systems = registry.view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.mode == ParticleMode::Mesh || system.particles == nullptr || !(system.dustShade > 0.0f) ||
            system.space != ParticleSpace::World)
        {
            continue;
        }
        if (system.mode == ParticleMode::Ribbon)
        {
            for (const ParticleRibbon& ribbon : system.particles->ribbons)
            {
                GatherRibbonCasters(ribbon, system.dustShade);
            }
            continue;
        }
        for (const PuffParticle& puff : system.particles->puffs)
        {
            DustShadow::Caster caster;
            caster.place = puff.position;
            caster.radius = puff.radius;
            const float taken = std::clamp(system.dustShade * std::min(puff.opacity, 1.0f), 0.0f, 0.98f);
            caster.depth = -std::log(1.0f - taken);
            if (caster.depth > 0.001f)
            {
                dustCasters.push_back(caster);
            }
        }
    }
}

void SceneRenderer::UsePuffLight(GLuint program, const PuffLocations& locations,
                                 const CameraLooks::Locations& cameraLook, const HazeAndCloudLocations& hazeAndClouds,
                                 const PuffLight& light, int targetWidth, int targetHeight)
{
    terrainShadow.Use(program, PuffGlsl::TerrainShadowUnit, hasTerrainShadow);
    dustShadow.Use(program, PuffGlsl::DustShadowUnit, hasDustShadow);
    glUniformMatrix4fv(locations.viewProjection, 1, GL_FALSE, glm::value_ptr(light.viewProjection));
    glm::vec3 right(light.view[0][0], light.view[1][0], light.view[2][0]);
    glm::vec3 up(light.view[0][1], light.view[1][1], light.view[2][1]);
    glUniform3fv(locations.cameraRight, 1, glm::value_ptr(right));
    glUniform3fv(locations.cameraUp, 1, glm::value_ptr(up));
    glUniform3fv(locations.cameraPosition, 1, glm::value_ptr(light.cameraEye));
    glUniform2f(locations.depthTerms, light.projection[2][2], light.projection[3][2]);
    DepthRange::SetUniforms(program);
    // A pixel's metres a metre away (E45): the view's height there over the
    // target's pixels, the projection's [1][1] being 1 / tan(half its angle).
    float pixelMetres = 0.0f;
    if (targetHeight > 0 && light.projection[1][1] > 0.0f)
    {
        pixelMetres = 2.0f / (light.projection[1][1] * static_cast<float>(targetHeight));
    }
    glUniform1f(locations.pixelMetres, pixelMetres);
    glUniform3fv(locations.sunDirection, 1, glm::value_ptr(light.sunDirection));
    glUniform3fv(locations.sunLight, 1, glm::value_ptr(light.sunLight));
    glUniform3fv(locations.fillLight, 1, glm::value_ptr(light.fillLight));
    glUniform3fv(locations.groundLight, 1, glm::value_ptr(light.groundLight));
    glUniform3fv(locations.groundSunLight, 1, glm::value_ptr(light.groundSunLight));
    glUniform3fv(locations.fillShade, 1, glm::value_ptr(light.fillShade));
    // The lamps' clusters (M5), as the object program reads them.
    const bool hasPuffLamps = areLampsClustered && clusterProgram != 0 && !frameLamps.empty();
    glUniform1i(glGetUniformLocation(program, "u_puffLampCount"), hasPuffLamps ? 1 : 0);
    if (hasPuffLamps)
    {
        glUniform3i(glGetUniformLocation(program, "u_clusterGrid"), ClusterColumns, ClusterRows, ClusterSlices);
        glUniform2f(glGetUniformLocation(program, "u_clusterTile"),
                    static_cast<float>(targetWidth) / static_cast<float>(ClusterColumns),
                    static_cast<float>(targetHeight) / static_cast<float>(ClusterRows));
        glUniform2f(glGetUniformLocation(program, "u_clusterDepths"), clusterDepths.x, clusterDepths.y);
        glUniform3fv(glGetUniformLocation(program, "u_cameraForward"), 1, glm::value_ptr(clusterForward));
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, lampBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, clusterCountBuffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, clusterLampBuffer);
    }
    glUniform1f(locations.exposure, light.exposure);
    glUniform1i(locations.toneMapping, light.toneMapping);
    glUniform1f(locations.keepColor, light.keepColor);
    CameraLooks::Upload(cameraLook, light.look);
    glUniform1i(locations.hasAerialPerspective, light.hasAerialPerspective ? 1 : 0);
    if (light.hasAerialPerspective)
    {
        glUniform3fv(locations.aerialSunDirection, 1, glm::value_ptr(light.aerialSunDirection));
        glUniform1f(locations.aerialDistanceScale, light.aerialDistanceScale);
        glUniform1f(locations.aerialRadianceScale, 1.0f);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ScatteringUnit);
        glBindTexture(GL_TEXTURE_3D, aerialScatteringTexture);
        glActiveTexture(GL_TEXTURE0 + AerialPerspectiveGlsl::ExtinctionUnit);
        glBindTexture(GL_TEXTURE_3D, aerialExtinctionTexture);
    }
    // The haze, and the clouds' shadows (Sands E35).
    UseHazeAndClouds(hazeAndClouds, PuffGlsl::CloudUnit, CloudVolumeImage::ShadowMap);
    shadowMap.BindReceiver(program, PuffGlsl::ShadowUnit);
    glActiveTexture(GL_TEXTURE0 + PuffGlsl::DepthUnit);
    glBindTexture(GL_TEXTURE_2D, puffDepthTexture);
    glActiveTexture(GL_TEXTURE0);
}

void SceneRenderer::DrawPuffs(int targetWidth, int targetHeight, const PuffLight& light)
{
    // Every puff a batch has that could be seen, its distance along the view
    // with it, farthest first.
    sortedPuffs.clear();
    glm::vec3 forward(-light.view[0][2], -light.view[1][2], -light.view[2][2]);
    // A puff where it is in the world, its stretch there (a streak's, E45),
    // kept when it reaches in front of the camera and within its draw
    // distance.
    int streaks = 0;
    auto gather = [this, &light, &forward, &streaks](const glm::vec3& position, float radius, const glm::vec3& color,
                                                     float opacity, const glm::vec3& stretch, float frame,
                                                     float turn, float drawDistance,
                                                     const ParticleSystemComponent& system,
                                                     GLuint image)
    {
        float halfLength = glm::length(stretch);
        if (!(radius > 0.0f) || !(opacity > 0.0f) || !std::isfinite(halfLength))
        {
            return;
        }
        float reach = radius + halfLength;
        glm::vec3 toPuff = position - light.cameraEye;
        float depth = glm::dot(toPuff, forward);
        if (depth + reach <= 0.0f || (drawDistance > 0.0f && glm::length(toPuff) > drawDistance + reach))
        {
            return;
        }
        SortedPuff sorted;
        sorted.position = position;
        sorted.radius = radius;
        sorted.color = color;
        sorted.opacity = opacity;
        sorted.stretch = stretch;
        sorted.softMetres = system.softMetres;
        sorted.sunGlow = system.sunGlow;
        sorted.crisp = system.crisp;
        sorted.glow = system.glow;
        sorted.brightness = system.brightness;
        sorted.flat = system.flat;
        sorted.solid = system.solid;
        sorted.seenThroughMetres = system.seenThroughMetres;
        sorted.image = image;
        sorted.imageColumns = system.imageColumns;
        sorted.imageRows = system.imageRows;
        sorted.frame = frame;
        sorted.litAcross = system.litAcross && !system.litSixWays;
        sorted.turn = turn;
        sorted.litSixWays = system.litSixWays && image != 0;
        sorted.nearMetres = system.nearMetres;
        sorted.dustShade = system.dustShade;
        sorted.depth = depth;
        sortedPuffs.push_back(sorted);
        if (halfLength > 0.0f)
        {
            ++streaks;
        }
    };
    // Every puff ParticleSystem's (scene-objects.md M4): in the world, or in
    // the object's space, placed by its Transform and grown by its largest
    // scale.
    entt::registry& registry = scene.GetRegistry();
    AssetService* assets = Contexts::Get<AssetService>();
    auto systems = registry.view<TransformComponent, ParticleSystemComponent>();
    for (entt::entity entity : systems)
    {
        const ParticleSystemComponent& system = systems.get<ParticleSystemComponent>(entity);
        if (system.mode != ParticleMode::Puff || system.particles == nullptr)
        {
            continue;
        }
        // A picture not in yet draws nothing, not dots in its place (M5).
        GLuint image = 0;
        if (!system.image.empty())
        {
            image = (assets != nullptr) ? assets->TextureForName(system.image) : 0;
            if (image == 0)
            {
                continue;
            }
        }
        float drawDistance = system.meshRenderer.drawDistance;
        if (system.space == ParticleSpace::World)
        {
            for (const PuffParticle& puff : system.particles->puffs)
            {
                gather(puff.position, puff.radius, puff.color, puff.opacity, puff.stretch, puff.frame, puff.turn,
                       drawDistance, system, image);
            }
            continue;
        }
        const TransformComponent& transform = systems.get<TransformComponent>(entity);
        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(transform.x, transform.y, transform.z)) *
                          glm::mat4_cast(RotationMath::ToQuat(transform.rotation)) *
                          glm::scale(glm::mat4(1.0f), glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ));
        float largestScale = std::max(std::abs(transform.scaleX),
                                      std::max(std::abs(transform.scaleY), std::abs(transform.scaleZ)));
        for (const PuffParticle& puff : system.particles->puffs)
        {
            gather(glm::vec3(model * glm::vec4(puff.position, 1.0f)), puff.radius * largestScale, puff.color,
                   puff.opacity, glm::vec3(model * glm::vec4(puff.stretch, 0.0f)), puff.frame, puff.turn,
                   drawDistance, system, image);
        }
    }
    LastRasterObjects().puffs = static_cast<int>(sortedPuffs.size());
    LastRasterObjects().streaks = streaks;
    const bool hasRibbons = GatherRibbons(light);
    if (sortedPuffs.empty() && !hasRibbons)
    {
        return;
    }
    // The depth the frame was drawn with, one sample a pixel, which each
    // puff and ribbon fades against.
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    if (!EnsurePuffDepth(targetWidth, targetHeight))
    {
        return;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, puffDepthFramebuffer);
    GLbitfield copied = (puffDepthFormat == GL_DEPTH24_STENCIL8) ? (GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT)
                                                                  : GL_DEPTH_BUFFER_BIT;
    glBlitFramebuffer(0, 0, targetWidth, targetHeight, 0, 0, targetWidth, targetHeight, copied, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));

    // The ribbons of dust (E121), then the puffs over them.
    if (hasRibbons)
    {
        DrawRibbons(targetWidth, targetHeight, light);
    }
    if (sortedPuffs.empty() || !EnsurePuffProgram())
    {
        return;
    }
    std::sort(sortedPuffs.begin(), sortedPuffs.end(),
              [](const SortedPuff& first, const SortedPuff& second) { return first.depth > second.depth; });

    // In runs of at most kMostPuffImages pictures (E115), back to front as
    // sorted: each run a draw, its pictures bound to the units one after
    // another, each puff saying which is its own. A frame of dots and four
    // pictures among each other is one run and one draw.
    struct PuffRun
    {
        size_t start = 0;
        GLuint images[kMostPuffImages] = {};
        int imageCount = 0;
    };
    std::vector<PuffRun> runs(1);
    puffUpload.resize(sortedPuffs.size() * kPuffFloats);
    float* written = puffUpload.data();
    for (size_t index = 0; index < sortedPuffs.size(); ++index)
    {
        const SortedPuff& sorted = sortedPuffs[index];
        int slot = 0;
        if (sorted.image != 0)
        {
            PuffRun& run = runs.back();
            while (slot < run.imageCount && run.images[slot] != sorted.image)
            {
                ++slot;
            }
            if (slot == kMostPuffImages)
            {
                runs.emplace_back();
                runs.back().start = index;
                slot = 0;
            }
            PuffRun& own = runs.back();
            if (slot == own.imageCount)
            {
                own.images[slot] = sorted.image;
                own.imageCount++;
            }
        }
        const float values[kPuffFloats] = {sorted.position.x, sorted.position.y, sorted.position.z, sorted.radius,
                                           sorted.color.r,    sorted.color.g,    sorted.color.b,
                                           std::min(sorted.opacity, 1.0f), sorted.softMetres, sorted.sunGlow,
                                           (sorted.crisp ? 1.0f : 0.0f) + (sorted.flat ? 2.0f : 0.0f) +
                                               (sorted.solid ? 4.0f : 0.0f) + (sorted.image != 0 ? 8.0f : 0.0f) +
                                               (sorted.litAcross ? 16.0f : 0.0f) + (sorted.litSixWays ? 32.0f : 0.0f),
                                           sorted.glow,
                                           sorted.stretch.x,  sorted.stretch.y,  sorted.stretch.z, sorted.brightness,
                                           sorted.seenThroughMetres, sorted.frame,
                                           static_cast<float>(sorted.imageColumns),
                                           static_cast<float>(sorted.imageRows),
                                           sorted.turn, static_cast<float>(slot), sorted.nearMetres,
                                           sorted.dustShade};
        std::copy(values, values + kPuffFloats, written);
        written += kPuffFloats;
    }
    glBindBuffer(GL_ARRAY_BUFFER, puffBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(puffUpload.size() * sizeof(float)), puffUpload.data(),
                 GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    GLint previousProgram = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
    GLboolean wasBlending = glIsEnabled(GL_BLEND);
    GLboolean wasDepthTesting = glIsEnabled(GL_DEPTH_TEST);
    GLboolean wasCulling = glIsEnabled(GL_CULL_FACE);
    GLboolean depthWrites = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthWrites);
    GLint blendSource = GL_ONE;
    GLint blendDestination = GL_ZERO;
    glGetIntegerv(GL_BLEND_SRC_RGB, &blendSource);
    glGetIntegerv(GL_BLEND_DST_RGB, &blendDestination);

    glUseProgram(puffProgram);
    UsePuffLight(puffProgram, puffLocations, puffLook, puffHazeAndClouds, light, targetWidth, targetHeight);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // Into the light, and off the display layer behind it (LightTarget).
    lightTarget.UseLightAndLayer();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(puffVertexArray);
    // Each run's copies read from its first, its pictures bound.
    glBindBuffer(GL_ARRAY_BUFFER, puffBuffer);
    for (size_t runIndex = 0; runIndex < runs.size(); ++runIndex)
    {
        const PuffRun& run = runs[runIndex];
        const size_t runStart = run.start;
        const size_t runEnd = (runIndex + 1 < runs.size()) ? runs[runIndex + 1].start : sortedPuffs.size();
        for (int attribute = 0; attribute < kPuffAttributes; ++attribute)
        {
            glVertexAttribPointer(attribute, 4, GL_FLOAT, GL_FALSE, kPuffFloats * sizeof(float),
                                  reinterpret_cast<const void*>((runStart * kPuffFloats + attribute * 4) *
                                                                sizeof(float)));
        }
        for (int slot = 0; slot < kMostPuffImages; ++slot)
        {
            glActiveTexture(GL_TEXTURE0 + kPuffImageUnit + slot);
            glBindTexture(GL_TEXTURE_2D, run.images[slot]);
        }
        glActiveTexture(GL_TEXTURE0);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(runEnd - runStart));
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    lightTarget.UseLightAlone();

    for (int unit : {PuffGlsl::DepthUnit, PuffGlsl::CloudUnit, PuffGlsl::DustShadowUnit, kPuffImageUnit,
                     kPuffImageUnit + 1, kPuffImageUnit + 2, kPuffImageUnit + 3})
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

void SceneRenderer::ReleasePuffs()
{
    if (puffProgram != 0)
    {
        GLProgram::ReleaseProgram(puffProgram);
        puffProgram = 0;
    }
    if (puffVertexArray != 0)
    {
        glDeleteVertexArrays(1, &puffVertexArray);
        puffVertexArray = 0;
    }
    if (puffBuffer != 0)
    {
        glDeleteBuffers(1, &puffBuffer);
        puffBuffer = 0;
    }
    if (puffDepthFramebuffer != 0)
    {
        glDeleteFramebuffers(1, &puffDepthFramebuffer);
        puffDepthFramebuffer = 0;
    }
    if (puffDepthTexture != 0)
    {
        glDeleteTextures(1, &puffDepthTexture);
        puffDepthTexture = 0;
    }
    puffDepthWidth = 0;
    puffDepthHeight = 0;
}
