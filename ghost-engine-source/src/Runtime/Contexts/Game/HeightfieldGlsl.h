#pragma once
#include "Contexts/Game/Heightfield.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <string>

// A heightfield (Heightfield.h, sands-engine.md E3b) in GLSL: its samples and
// numbers, and the functions that read them — shared by the object program
// (SceneRenderer), which draws and lights it, and the sun's depth program
// (SunShadowMap), which casts it, so the shadow is of the very ground that is
// drawn. Without a #version line: splice it after a stage's own.
//
// It is drawn as CDLOD (Strugar, "Continuous Distance-Dependent Level of
// Detail for Rendering Heightmaps", 2009): one grid of PatchQuads by
// PatchQuads quads, laid instanced over squares of the heightfield (a node:
// its corner and size, and the distances its points slide over), each point's
// height read from the samples. Past a node's morph start its odd points
// slide onto its even ones, so by the morph end the grid is the next level's,
// and two levels meet without a seam. The normal is worked out where it is
// lit, from the samples, so it does not change as the grid coarsens.
//
// Where its chunk keeps detail (sands-engine.md E19a) a point's height is
// read between the detail's samples by Catmull-Rom (E22), each from its
// chunk's slot of the detail array, or from the samples at its place where
// its chunk has none, so the detail blends into the samples as a ground
// layer's texels blend into its coverage. A level whose quads are coarser
// than the detail reads the detail's heights spread over a quad either way
// (E49), so what is finer than its grid is drawn as its mean and not as
// whichever sample each point fell on. A detail texel carries its
// sample's rise over a cell east and south beside its height, and the
// ground is lit from them a pixel at a time (HeightfieldPixelNormal); where
// there is no detail, by the samples' normal, worked out a pixel at a time.
//
// Where a ground layer with a round edge lies on it (GroundLayerGlsl,
// sands-engine.md E57), its finest level's points are drawn to that edge, in
// every pass alike: Source() begins with the layer's grid, and a pass that
// draws it under such a layer hands that grid over as well.
//
// Where it has a fine window (Heightfield.h, sands-engine.md E58) and a
// detail sample of it has a share, the window's texture is read too: a
// texel a fine sample, a quarter of a detail sample across, laid over the
// world as a torus, with the levels that halve it. A tile of
// Heightfield::FineTileSamples fine samples a side that holds a share,
// near the camera and in its view, is drawn as a node of its own, a FINE
// NODE: the same grid, a fine sample a quad, in the place of a sixteenth of
// the node of the detail's own level it lies in, which is drawn round it in
// quarters and sixteenths. Where the ground is drawn from the fine samples
// a fine point reads the height baked for its corner; where it is not,
// past the fine nodes' reach and beside a tile that is not a fine node it
// slides twice onto the detail's own lattice and is formed there by that
// level's own function, so no seam opens between the two. A pass says
// which of its draws bring fine nodes (Locations::UseFineNodes); such a
// node brings its place and its neighbours' mask where another brings its
// slide. Every pass that draws the heightfield is handed the same FineUse,
// as it is handed the same detail, or the shadow is of other ground than
// is drawn. The object program's fragment stage reads the window's spread
// (SceneRenderer.cpp): how much of a pixel is drawn from the fine samples
// and how much of that stands over the bank's foot, out to the window's
// rim, which a ground layer that stands on level ground is cut by in
// place of its own texels. Where a sample is wider than a pixel it reads
// the sixteen samples round it too, the fine ground's own height and
// slope, banked, follows its view ray to that ground where a bank is near,
// and is cut, turned and shaded by what it meets there; where that reading
// fades into the spread, the two are read at one place, where a ray falling
// the more steeply from the mesh as the spread weighs more meets the ground,
// from where the view ray meets it to straight under the mesh. Under
// such a layer a bank is the layer's lip to the light, and fine ground
// read exactly steeper than 35 degrees is drawn smooth: the layer's grain's
// relief and its ripples, which a bank that is its lip would keep, fade
// from there and are gone by 45. There too fine ground is in its
// own shadow, by twelve steps over its banked heights toward the sun, out
// to five samples, as much of it as the bank's `shadow` says, taken with
// the cascades' by the lesser and dimmed by a cloud's as the rest is.
//
// HeightfieldVertex(grid, node, morph) is a grid point's world position, a
// level's (HeightfieldLevelVertex) or a fine node's (HeightfieldFineVertex);
// HeightfieldNormal(ground), HeightfieldPixelNormal(ground) and
// HeightfieldDetailNormal(ground, step) the samples' and the detail's normal
// there, and HeightfieldUv(ground) the texture's place at a world X and Z,
// the texture laid as on a box's top face over the same square.
namespace HeightfieldGlsl
{
    // A node's grid, quads a side: a multiple of four, so a node is drawn
    // in quarters and in sixteenths (E58). A node spans NodeSamples samples,
    // so a quad of level 0 is 4/5 of a sample, and with 10 cm detail under
    // 1 m samples the finest level's quad (level -3) is exactly a detail
    // sample (E22): drawn at 32 quads, 12.5 cm, a sample-wide groove was
    // drawn at half to all of its depth by where it lay.
    constexpr int PatchQuads = 40;
    static_assert(PatchQuads % 4 == 0, "A node is drawn in quarters and sixteenths.");
    static_assert(PatchQuads == Heightfield::FineTileSamples, "A fine node's points are a fine sample apart.");
    // The unit the samples are read from, clear of every other program's.
    constexpr int SamplesUnit = 15;
    // The detail's chunk entries (0 none, a slot plus 1) and its samples'
    // array: the composite's units (2 to 4), which neither the object
    // program nor the sun's depth program reads, so theirs stay under 16.
    constexpr int DetailChunksUnit = 2;
    constexpr int DetailSamplesUnit = 3;
    // The fine window's texture (E58): the unit a ground layer's marks'
    // chunk table had until its two chunk tables were joined, so the object
    // program's sixteen stay sixteen. It is the last of the composite's
    // three, which binds its own there each frame.
    constexpr int FineSamplesUnit = 4;

    std::string Source();
    // Of that, its samples and the ground past its sides alone
    // (HeightfieldSampleValue, HeightfieldSideOf, HeightfieldBeyondHeight),
    // for a pass that draws no heightfield and asks where one's shore is (the
    // sea's surf, SeaSurfGlsl.h). Locations find and set what it has of them.
    std::string SidesSource();

    // What a pass that draws a heightfield with a fine window is handed
    // (E58); every pass the same.
    struct FineUse
    {
        // Read at all: the window holds a share.
        bool isOn = false;
        // A pixel follows its view ray to the banked ground.
        bool isFollowed = true;
        float sampleMetres = 0.0f;
        // What its texels' heights count from, in metres over the
        // heightfield's lowest (E86).
        float base = 0.0f;
        int side = 0;
        // The world's X and Z of the first texel's corner.
        glm::vec2 anchor = glm::vec2(0.0f);
        // Metres from the camera it is whole within, and none past.
        glm::vec2 reach = glm::vec2(0.0f);
        // Floor, foot, top.
        glm::vec3 bank = glm::vec3(0.0f);
        // Shadow, shade, faceShade, faceGain.
        glm::vec4 bankLight = glm::vec4(0.0f);
        // Metres from the eye the fine nodes give way between.
        glm::vec2 nodeReach = glm::vec2(0.0f);
        // The finest level's own slide.
        glm::vec2 morph = glm::vec2(0.0f);
    };

    // A program's heightfield uniforms.
    struct Locations
    {
        GLint isOn = -1;
        GLint samples = -1;
        GLint origin = -1;
        GLint sampleMetres = -1;
        GLint size = -1;
        GLint lowest = -1;
        GLint range = -1;
        GLint eye = -1;
        GLint isDetailOn = -1;
        GLint detailChunks = -1;
        GLint detailSamples = -1;
        GLint detailMetres = -1;
        GLint detailChunkSamples = -1;
        GLint detailChunkCount = -1;
        GLint detailRange = -1;
        GLint sampleScale = -1;
        GLint cubic = -1;
        GLint pixelNormals = -1;
        GLint sharpNormals = -1;
        GLint spread = -1;
        GLint fineOn = -1;
        GLint fineSamples = -1;
        GLint fineMetres = -1;
        GLint fineSide = -1;
        GLint fineAnchor = -1;
        GLint fineReach = -1;
        GLint fineBank = -1;
        GLint fineBankLight = -1;
        GLint rise = -1;
        GLint riseShape = -1;
        GLint beyond = -1;
        GLint beyondFoot = -1;
        GLint beyondBendCount = -1;
        GLint beyondBends = -1;
        GLint fineMarch = -1;
        GLint fineBase = -1;
        GLint fineNodes = -1;
        GLint fineNodeReach = -1;
        GLint fineMorph = -1;

        void Find(GLuint program);
        // The current program draws this heightfield, its levels chosen from
        // `eye`, its samples on SamplesUnit and, with `isDetailOn`, its
        // detail on DetailChunksUnit and DetailSamplesUnit, its heights
        // between the detail's samples by Catmull-Rom with `isCubic` (every
        // pass that draws it must agree, or a seam opens between the picture
        // and its shadow), lit per pixel from the detail's rises with
        // `isLitPerPixel`, and where it has none from its samples half a
        // sample either way with `isLitSharply` (E40), else a whole one,
        // and its fine window as `fine` says (E58), its texture on
        // FineSamplesUnit, the nodes that follow not fine ones; Stop draws
        // meshes again.
        void Use(const HeightfieldSpec& spec, const glm::vec3& eye, bool isDetailOn, bool isCubic,
                 bool isLitPerPixel, bool isLitSharply, const FineUse& fine) const;
        // Whether the nodes of the draws that follow are fine ones (E58).
        void UseFineNodes(bool areFine) const;
        void Stop() const;
        // Once, with the program current: its samplers on their units, so
        // none shares a unit with a sampler of another type, and off.
        void Prepare() const;
    };
}
