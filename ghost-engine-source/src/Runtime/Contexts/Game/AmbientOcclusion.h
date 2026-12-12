#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

// A scene's ambient occlusion (sands-engine.md E29): the opaque picture
// darkened where things crowd each other — under and round what stands on
// the ground, in corners and creases — read off the depth the picture was
// drawn with, by horizons (Jimenez and others, "Practical Real-Time
// Strategies for Accurate Indirect Occlusion", 2016; graphics-quality.md
// M3): through each texel, one a pixel of the target, a few slices of
// the screen, along each the highest thing within the radius either way,
// and what the two leave open of the half circle over the surface, by the
// cosine to its normal, the light that reaches it; the result blurred
// within each surface, and laid back on a sample of the target at a time,
// each sample the occlusion of the surface it is on. Raster only, and only
// for a scene that names it.
//
// What makes a band along a crease even and not a row of dashes, each
// found on a picture (graphics-quality.md M3): the steps along a slice read
// the depth between texels where the four round them are one surface, and
// the straight line from each step to the next is weighed at points
// between, so a surface seen edge on, a few texels deep and many
// centimetres a texel, is not found or missed by where the steps fall; a
// texel's normal is from the side whose texels lie in a line with it, and
// is kept beside the occlusion whole, whichever way it faces along the
// camera's axis; the blur keeps to one side of a crease and weighs every
// place of the pattern alike; a pixel an edge or a crease crosses gives
// each of its samples its own side's occlusion; and a band that would be
// narrower than a few texels of the screen fades, since no working out at
// one point a texel draws one.
//
// It runs between the opaque pass and the see-through one, inside the
// multisampled target the frame is drawn into: the target's depth is
// copied a sample for a sample into a multisample texture, the occlusion
// made from each pixel's first sample at the same size (a first look at one
// texel in two each way, then the whole where that found something), and
// the target's colour multiplied by it, so what is seen through, sprites
// and text are drawn over the darkened picture and keep their own colours.
// The multiplying is drawn a tile of 16 pixels at a time, into the target's
// colour alone, and only where a tile has something to darken: Apple's GPUs
// keep a target a tile at a time and load and store every tile a draw
// covers, so a full-screen pass over the four samples of every pixel cost
// 0.75 ms of a 2528 x 1422 frame though it changed nothing over an open
// ground (E29).
//
// What it darkens is a share of each pixel's light: all of what the fill
// gave it, and of the sun's what Settings::sunShare says, all of it unless
// asked (graphics-quality.md M3; none, E32's, kept sunlit sand its sun
// beside what stands on it, and drew a crease's band only in the sun's
// shadow). The object program writes the fill's share of each opaque
// pixel's light into the target's alpha while the occlusion is on, the
// target's colour is copied into a texture of one sample a pixel for it,
// and the last pass multiplies by mix(1, occlusion, strength * taken).
// Every Apply then sets the target's alpha back to 1, whether it drew or
// not.
//
// MAIN THREAD ONLY, like every GL call. Built on the first Apply, rebuilt
// when the target's size changes, released by Release or its destructor.
class AmbientOcclusion
{
public:
    struct Settings
    {
        // How close two surfaces are, in metres, to darken each other.
        float radiusMetres = 1.0f;
        // How dark a point wholly crowded is drawn: the share of its
        // brightness taken away, 0 to 1.
        float strength = 0.6f;
        // How far from the camera, in metres, it reaches: whole to half of
        // this, then fading to nothing at it.
        float distanceMetres = 120.0f;
        // The target holds linear light and not colours for the screen
        // (LightTarget): the factor is then laid on as its 2.2 power, which
        // darkens the picture the screen shows by what the factor itself
        // took off a colour, so a scene's strength reads as it did.
        bool isLight = false;
        // The share of the sun's part of a pixel's light it takes as well as
        // the fill's. All of it: taking the fill's alone (0, E32's, from when
        // the occlusion was a wide soft shade and sunlit ground was to keep
        // its sun) draws a crease's band only where the sun's shadow falls,
        // black in it and gone beside it, so the band took the shape of
        // every step and comb of the shadow's edge across it.
        float sunShare = 1.0f;
        // The slices through a texel, 1 to 8, and the steps along each side
        // of one, 2 to 12: twice their product in reads a texel.
        int slices = 6;
        int steps = 8;
        // Worked out a texel a pixel, and not at half the target's size: a
        // band a few pixels wide under an eave stood in scallops at half
        // size, its texels too few for where the eave's edge crosses them.
        bool isFullSize = true;
        // What the open share of a point's sky is raised to, 1 to 4: 1 is
        // the share itself, which a crease's half reads as pale; more, and
        // a crease is darker and its band narrower, as a drawn one is.
        float power = 3.0f;
        // The least a point is crowded and darkened at all, 0 to 0.45: less
        // than this is left alone and the rest spread over the whole range.
        // It is what thins a band without a smaller radius: the weak outer
        // part of it goes, which is also the part that wavers where what
        // crowds a point stands at the radius's end. A right-angled crease
        // crowds a point by a half at the most.
        float cut = 0.3f;
        // Each step's depth read at the middle of the texel it falls in, as
        // it was, and not between texels: to see what reading between them
        // mends (graphics-quality.md M3).
        bool stepsAtTexels = false;
        // The blur drawn: off, each texel's own slices and steps are what is
        // laid on, their pattern with them, to see what the blur is handed.
        bool isBlurred = true;
        // The texels the slices' turns and the steps' places repeat over each
        // way, 2 or 4, and with them the blur's width, three taps or seven:
        // two spread a thin band less, four look more ways a texel.
        int pattern = 2;
        // The fewest texels of the screen a band is drawn across, 0 to 8:
        // where it would be narrower, on a surface seen edge on or far
        // away, it fades, and is gone at three quarters of it, so a band is
        // never a line a texel wide that steps along a slanted crease. 0
        // for any. With a radius of 0.2 m and a cut of 0.3, at 1473x829, a
        // wall seen face on has all of its band within 12 m and none past
        // 16, and one seen aslant less. (3 at first, gone at half: a band
        // 2.4 texels wide, which is even, then stopped half way along a
        // wall that runs away from the camera.)
        float leastPixels = 2.4f;
        // Laid on a sample of the target at a time, each given the occlusion
        // of the surface it is on; off, every sample of a pixel its pixel's
        // one value, as it was.
        bool isPerSample = true;
        // What the bias is times: how far over a point's own surface
        // something must stand to crowd it at all.
        float biasScale = 1.0f;
        // The points weighed between each step and the one before, 0 to 4,
        // on the straight line from the one to the other.
        int between = 3;
        // A first look, one texel in two each way with few slices and steps,
        // and the whole worked out only where that found something; off,
        // every texel in full.
        bool hasFirstLook = true;
        // The widest its radius is drawn, as a share of the picture's height:
        // near the camera a radius in metres is a great part of the screen,
        // and the steps along it too far apart to find what is thin. It is
        // not what makes a band thin, which is the radius in metres: at
        // 0.025 of the height a radius of 0.3 m was 2 cm a metre from the
        // camera and 9 cm at four, less than an eave stands proud of its
        // wall, and what stands at the radius's end darkens by the pixel it
        // falls in, so the band under the eave came and went along it. 0.1
        // at the most.
        float mostRadiusShare = 0.05f;
        // The picture replaced by the occlusion alone, white where nothing
        // crowds a point, at full strength (set_raster_debug's
        // ambientOcclusionOnly).
        bool isShownAlone = false;
    };

    AmbientOcclusion() = default;
    ~AmbientOcclusion();
    AmbientOcclusion(const AmbientOcclusion&) = delete;
    AmbientOcclusion& operator=(const AmbientOcclusion&) = delete;

    // Darken the bound target's colour by the occlusion its depth makes,
    // seen through `projection` (glm::perspective's). The target is
    // `targetWidth` x `targetHeight` pixels with its viewport on all of it,
    // its depth GL_DEPTH_COMPONENT32F (GameRenderTarget's). Every binding,
    // the viewport and the depth, blend and scissor state are as they were
    // afterwards. False, with nothing drawn, when the target is not one it
    // can read or its passes could not be made.
    bool Apply(int targetWidth, int targetHeight, const glm::mat4& projection, const Settings& settings);

    // Give the GL objects back. Called while the context is current.
    void Release();

private:
    bool EnsurePrograms();
    bool EnsureTargets(int width, int height, int divisor, int samples);
    bool IsReadableTarget(GLuint framebuffer, int width, int height);
    void ReleaseTargets();
    // The bound target's alpha back to 1, its colour and the state as they
    // were (E32).
    void ResetAlpha();

    bool programsTried = false;
    GLuint linearProgram = 0;
    GLuint occlusionProgram = 0;
    GLuint blurProgram = 0;
    GLuint leastProgram = 0;
    GLuint applyProgram = 0;
    GLuint vertexArray = 0;

    GLint locLinearDepth = -1;
    GLint locLinearDepthTerms = -1;
    GLint locLinearFullSize = -1;
    GLint locOcclusionLinear = -1;
    GLint locOcclusionSize = -1;
    GLint locOcclusionLensTerms = -1;
    GLint locOcclusionRadius = -1;
    GLint locOcclusionPixelsPerMetre = -1;
    GLint locOcclusionMostRadiusPixels = -1;
    GLint locOcclusionFade = -1;
    GLint locBlurOcclusion = -1;
    GLint locBlurStep = -1;
    GLint locBlurSize = -1;
    GLint locLeastFrom = -1;
    GLint locLeastBlock = -1;
    GLint locLeastRing = -1;
    GLint locApplyTiles = -1;
    GLint locApplyTileCount = -1;
    GLint locApplyTargetSize = -1;
    GLint locApplyTilePixels = -1;
    GLint locApplyOcclusion = -1;
    GLint locApplyDepth = -1;
    GLint locApplyDepthTerms = -1;
    GLint locApplyHalfSize = -1;
    GLint locApplyStrength = -1;
    GLint locApplyShownAlone = -1;
    GLint locApplyColor = -1;

    int width = 0;
    int height = 0;
    // The occlusion's own size: the target's over `divisor`, 1 or 2.
    int halfWidth = 0;
    int halfHeight = 0;
    int divisor = 2;
    // The target's samples a pixel.
    int samples = 0;
    int tileColumns = 0;
    int tileRows = 0;
    bool targetsFailed = false;

    // The target's depth, every sample of it (a multisample texture).
    GLuint depthTexture = 0;
    GLuint depthFramebuffer = 0;
    // Each half-size texel's nearest depth, in metres from the camera along
    // its axis.
    GLuint linearTexture = 0;
    GLuint linearFramebuffer = 0;
    // The occlusion at its own size, 1 where nothing crowds a point,
    // beside each texel's depth in metres and its normal, and its blur's
    // half way.
    GLuint occlusionTexture = 0;
    GLuint occlusionFramebuffer = 0;
    GLuint blurTexture = 0;
    GLuint blurFramebuffer = 0;
    // Each tile's least occlusion, which says which tiles the last pass
    // draws.
    GLuint tileTexture = 0;
    GLuint tileFramebuffer = 0;
    // The first look: the open share of one texel in two each way.
    GLuint firstTexture = 0;
    GLuint firstFramebuffer = 0;
    // The target's colour, one sample a pixel: its alpha the fill's share
    // of each pixel's light (E32).
    GLuint colorTexture = 0;
    GLuint colorFramebuffer = 0;

    // The target's colour alone, drawn into by the last pass.
    GLuint colorOnlyFramebuffer = 0;
    // The target last found readable, so its attachment is asked once.
    GLuint checkedFramebuffer = 0;
    int checkedWidth = 0;
    int checkedHeight = 0;
    int checkedSamples = 0;
    bool checkedReadable = false;
};
