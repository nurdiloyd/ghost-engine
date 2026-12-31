#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Ground that rises and falls, which a game makes from its own data: dunes
// (sands-engine.md E3b). Heights over the world's X and Z, a 16-bit sample
// every `sampleMetres`, drawn in place of the mesh of the object it is set on
// (SceneService::SetHeightfield), in that object's material and with the
// ground layer it carries lying on it, lit, shadowed and casting as a mesh is.
//
// The renderer draws it coarser further from the camera (CDLOD: one small
// grid laid over squares of the heightfield, larger with the distance, its
// points read from the heights on the GPU and slid between two sizes so no
// seam opens), and leaves out the squares no view sees. Like a game-made mesh
// it is not saved: the game keeps its own heights and answers its own
// questions from them (where a player stands, a wheel's ray). This copy is
// the renderer's and the editor's pick's. Raster only, so a path-traced frame
// draws none of it (sands-engine.md D6). MAIN THREAD ONLY.
//
// Ground the game digs into changes finer than its samples (sands-engine.md
// E19a): a heightfield may have DETAIL, a finer grid of the same heights in
// chunks, each over one of its finest nodes (NodeSamples of its samples a
// side). Only the `residentDetailChunks` nearest the camera keep it, here and
// on the GPU, as a ground layer's nearest chunks keep their texels (E3c):
// the renderer chooses them each frame (FocusOn), the game writes a chosen
// one whole when it comes near (TakeWantedDetailChunks) and what changes in
// it after (WriteDetail), and every other chunk, and a chosen one the game
// gives none, is drawn from the samples. Near the camera the renderer draws
// levels finer than the samples, down to about the detail's spacing, and
// lights the ground from the detail.
//
// Ground a hand cuts changes finer than the detail (sands-engine.md E58): a
// heightfield with detail may have a FINE WINDOW, a square of samples a
// quarter of a detail sample across, kept round the camera and nowhere
// else. It lies over the world as a torus: a fine sample has its place
// across the heightfield and is kept at that place wrapped by the window's
// side, so when the window follows the camera no sample moves. The renderer
// places it every frame (FocusOn), a square of FineStepSamples samples at a
// time: the strip that left is let go, by its own samples, and the strip
// that came in is asked of the game a square at a time (TakeWantedFine); a
// game places it itself only at a jump (FocusFineOn). A game writes it a
// detail sample at a time, sixteen heights in the samples' units and a
// SHARE, how much of that detail sample's square is drawn from them
// (WriteFine). Where a share is given the ground is the fine samples',
// smoothed by a cubic B-spline and drawn with a bank (HeightfieldBank);
// everywhere else it is the detail's, as before. A share is drawn only once
// its sample and every detail sample within two of it that the window and
// the heightfield hold are written, because its ground is smoothed with
// theirs and a pixel's view ray is followed over them: nothing is read
// where nothing was written. A fine sample past the heightfield's side is
// the nearest one on it, the edge's beyond, as the detail's are. What a
// write changes is noted a square at a time (TakeFineChanges) and baked
// into a texture's texels, four numbers a sample and the levels over them
// (BakeFine), in HeightfieldFine.cpp, which is optimised in every build.
// HeightAt answers the banked ground.
//
// What lies past a heightfield's sides (sands-engine.md E90), none unless a
// game sets it (Heightfield::SetBeyond): with none the ground drawn ends at
// the samples' edge. With it, the ground goes on past every side for as far
// as its whole top-level square reaches, out to the square of that size on
// every side of it (the eight round it), and a point out there stands where
// a face falling from the side and a shore meet: the face from the height
// of the side's nearest point (round a corner, the corner's), level there
// and turning over `crestMetres` to fall `faceSlope` metres a metre; the
// shore `shoreMetres` up at the side and bending `bendCount` times, each
// bend at `bends[i].x` metres out changing its slope by `bends[i].y` metres
// a metre over `bends[i].z` metres either side of it; and the higher of the
// two taken, rounded over `footMetres` of their difference where they
// meet. A coast: a dune's face down to a beach and under a sea. Every pass
// that draws the ground draws it, lit by its own slope, and HeightAt
// answers it; the rise ends at the sides. It holds no samples and no
// detail: it is never written.
struct HeightfieldBeyond
{
    static constexpr int MaximumBends = 8;
    bool isDrawn = false;
    float shoreMetres = 0.0f;
    int bendCount = 0;
    glm::vec3 bends[MaximumBends] = {};
    float faceSlope = 0.5f;
    float crestMetres = 0.0f;
    float footMetres = 0.0f;
};

struct HeightfieldSpec
{
    // Samples across X and Z, each `sampleMetres` from the next, the first at
    // (originX, originZ) in world metres. It does not move with the object.
    int samplesX = 2;
    int samplesZ = 2;
    float sampleMetres = 1.0f;
    float originX = 0.0f;
    float originZ = 0.0f;
    // What a sample of 0 and of 65535 stand for, in world metres up: `lowest`
    // and `lowest + range`. The detail's samples are in units of their own
    // (detailUnitMetres), the samples' unless a game says otherwise.
    float lowest = 0.0f;
    float range = 1.0f;
    // A rise (sands-engine.md E81 e), none at a height of 0: a straight band
    // of the ground that stands `riseMetres` higher than its samples say,
    // `riseHalfWidthMetres` to either side of a line through (`riseX`,
    // `riseZ`) along `riseDegrees` (0 toward +z, 90 toward +x) without end,
    // sloping down to the samples' own height over the last
    // `riseEdgeMetres` within each side. The samples, the detail and the
    // fine window hold what lies on it, as they hold what lies on the rest:
    // a sample less the rise at its point, a detail sample less the rise's
    // mean over its square, a fine sample less the rise at its middle. Each is
    // lifted back by just that, once, before anything reads between them
    // (HeightfieldRiseLine.h): what is drawn, lit and answered by HeightAt is
    // the ground's top, so a rise under deep ground leaves no trace on it. A
    // slab under what a ground layer covers (a road under sand) is what it is
    // for. Set by Heightfield::SetRise.
    float riseX = 0.0f;
    float riseZ = 0.0f;
    float riseDegrees = 0.0f;
    float riseHalfWidthMetres = 0.0f;
    float riseMetres = 0.0f;
    float riseEdgeMetres = 0.0f;
    // What lies past its sides (E90): none until Heightfield::SetBeyond.
    HeightfieldBeyond beyond;
    // The detail (E19a), none when detailChunkSamples is 0: a chunk is
    // detailChunkSamples samples a side, each detailSampleMetres across and
    // standing for the middle of its square, so the chunk spans exactly one
    // finest node (NodeSamples * sampleMetres); chunks lie as the nodes do,
    // from the origin. How many keep it at once: those nearest the camera.
    int detailChunkSamples = 0;
    float detailSampleMetres = 0.1f;
    int residentDetailChunks = 25;
    // The metres a unit of the detail and the fine window stands for
    // (sands-engine.md E86), 0 for the samples' own (range / 65535). Each
    // detail chunk's 16-bit samples count from a base of its own
    // (Heightfield::WriteDetail), and the fine window's are 32-bit, so
    // ground far higher than 65535 of these units is drawn at the feet as
    // finely as a unit says while its samples, coarser, reach the top of a
    // tall dune: a detail sample of `v` in a chunk based at `b` stands at
    // `lowest + (b + v) * detailUnitMetres`.
    float detailUnitMetres = 0.0f;
    // The fine window (sands-engine.md E58), none when fineWindowSamples is
    // 0; it needs detail. A square of fineWindowSamples samples a side (a
    // power of two, MinimumFineWindowSamples to MaximumFineWindowSamples),
    // each a quarter of a detail sample across and standing for the middle
    // of its square, round the camera. A game writes it a detail sample at a
    // time, sixteen heights and a share (WriteFine); where a share is given
    // the ground is drawn from the fine samples, smoothed, and everywhere
    // else as before. Out to fineReachMetres from the camera, a tile of
    // FineTileSamples samples a side that the view holds and that touches a
    // detail sample with a share is drawn as a node of its own, a fine
    // sample a quad, the mostFineNodes nearest; that needs the finest
    // level's quad to be a detail sample across (as 10 cm detail is under
    // 1 m samples), and a window that is whole out past that reach and a
    // tile. Past that reach, and with mostFineNodes 0, it is drawn on the
    // detail's own ground and read a pixel at a time.
    int fineWindowSamples = 0;
    float fineReachMetres = 5.0f;
    int mostFineNodes = 64;
};

// The fine samples as loose ground on a level floor (E58): ground whose own
// smoothed height stands no higher than footMetres is drawn as the floor, at
// floorMetres, and from there it rises with a crease at its foot and a round
// shoulder to its own height at topMetres, above which it is its own. World
// metres up; none unless the foot is over the floor. A ground layer that
// stands on level ground is cut where that smoothed height passes the foot,
// so the foot is where a game says its layer begins, and the bank is that
// layer's lip: under the bank's top the layer's shape is level and the
// bank's slope is lit against it. `shadow` (0 to 1) is how much of the sun
// the fine ground's own shadow takes, as far as five fine samples can throw
// it. `shade` (0 to 1) is how much of the fill light the foot of a bank
// loses, less up it and none at its top; the bare floor right beside the
// foot is darkened by as much, all of its light, as a layer's edge shade
// darkens it. `faceShade` (0 to 1) is how much of the sun the level ground
// beside it has a bank's face turned from the sun may lose (1: all of it),
// and `faceGain` how much more than that ground a face turned to the sun
// may take, as a share of it (0.3: three tenths more; under 0: any): a
// ground layer's hold on its lip (GroundLayerSpec::lipShade), the bank's
// own. With no layer on it a bank is lit by its own normal. The three
// heights shape the ground HeightAt answers and the texels BakeFine makes;
// the other four are its light, the renderer's. A top at or under the foot
// makes no shoulder: ground under that top is then drawn as the floor and
// all of it from the top up as its own, also under the foot, while how much
// of it stands is measured at the foot still.
struct HeightfieldBank
{
    float floorMetres = 0.0f;
    float footMetres = 0.0f;
    float topMetres = 0.0f;
    float shadow = 0.0f;
    float shade = 0.0f;
    float faceShade = 1.0f;
    float faceGain = -1.0f;
};

// Samples, counted from the first, both ends included.
struct HeightfieldRectangle
{
    int minX = 0;
    int minZ = 0;
    int maxX = -1;
    int maxZ = -1;
};

class Heightfield
{
public:
    // The most samples a side: well inside every GL's texture size, and
    // 128 MB of samples at most.
    static constexpr int MaximumSamplesSide = 8193;
    // A finest node's samples a side: the renderer's patch, and a detail
    // chunk's span.
    static constexpr int NodeSamples = 32;
    // The most detail chunks kept at once (GL 3.3's least array size), and
    // the most samples a detail chunk has a side.
    static constexpr int MaximumResidentDetailChunks = 256;
    static constexpr int MaximumDetailChunkSamples = 4096;
    // The most rectangles TakeChanges keeps apart; past it, a change joins
    // the one it grows least.
    static constexpr int MaximumChangeRectangles = 16;
    // The fine window (E58). A fine sample is a detail sample's side over
    // this.
    static constexpr int FinePerDetail = 4;
    static constexpr int MinimumFineWindowSamples = 512;
    static constexpr int MaximumFineWindowSamples = 4096;
    // How far the camera moves before the window follows it, and a square's
    // side, in fine samples: the window is wanted, changed, baked and sent a
    // square at a time.
    static constexpr int FineStepSamples = 64;
    // The samples at the window's rim that are never drawn: the spline's
    // two, the filter's footprint and the frames a game takes to fill a
    // strip that came in. The window is drawn out to half its side less
    // this (FineWindowReachMetres).
    static constexpr int FineRimSamples = 136;
    // A fine node's quads a side (the renderer's patch) and the detail
    // samples it spans; it touches one more.
    static constexpr int FineTileSamples = 40;
    static constexpr int FineTileCells = FineTileSamples / FinePerDetail;
    // The levels of the texture BakeFine makes texels for: the last is a
    // texel a FineStepSamples square.
    static constexpr int FineTextureLevels = 7;
    // The most fine nodes a game may ask for (SetFineNodes, the spec's
    // mostFineNodes).
    static constexpr int MaximumFineNodes = 256;

    // Why the spec cannot make a heightfield, or "" when it can.
    static std::string Problem(const HeightfieldSpec& spec);

    // Every sample 0, and no chunk with detail. The spec must have no Problem.
    explicit Heightfield(const HeightfieldSpec& spec);

    const HeightfieldSpec& Spec() const { return spec; }
    // Unique among the heightfields this process has made: what the renderer
    // keeps its GPU copy by.
    unsigned long long Id() const { return id; }

    // Every sample, row after row along +X, the rows along +Z.
    const std::vector<std::uint16_t>& Samples() const { return samples; }

    // The rectangle of `grid`, the whole heightfield in Samples's order,
    // copied in. False, and nothing written, for a rectangle outside the
    // heightfield or no grid.
    bool WriteSamples(const HeightfieldRectangle& rectangle, const std::uint16_t* grid);

    // The heights a sample may stand for, in world metres.
    float Lowest() const { return spec.lowest; }
    float Highest() const { return spec.lowest + spec.range; }
    // The metres 65535 units of the detail and the fine window stand for
    // (E86): the spec's detailUnitMetres times 65535, or `range` where it
    // is 0. And what a sample's value is in those units, a unit a unit:
    // exactly 1 where the two are one.
    static float DetailRangeOf(const HeightfieldSpec& spec)
    {
        return (spec.detailUnitMetres > 0.0f) ? 65535.0f * spec.detailUnitMetres : spec.range;
    }
    float DetailRange() const { return DetailRangeOf(spec); }
    float SampleToDetail() const { return spec.range / DetailRange(); }
    // The height at a world point as the renderer draws it: by Catmull-Rom
    // between the detail's samples where the point's chunk keeps them
    // (sands-engine.md E22), between the samples elsewhere (bilinear), the
    // edge's beyond the heightfield. Where the fine window has a share drawn
    // round the point it answers the banked fine ground (E58), by as much as
    // the share there: the two triangles a fine quad is between the four
    // banked corners round the point, a fine sample past the heightfield's
    // side being the nearest on it. It leaves out the window's rim and the
    // reach of the renderer's nodes, which are the eye's. A point outside
    // the window answers the detail's height.
    float HeightAt(float x, float z) const;

    // Where a ray first meets the ground, if it does over the heightfield:
    // for the editor's pick.
    bool RayHit(const glm::vec3& origin, const glm::vec3& direction, float& outDistance) const;

    // What changed since the last call: a rectangle round each write, those
    // within a node of each other joined, up to MaximumChangeRectangles; for
    // the renderer, which sends only them.
    std::vector<HeightfieldRectangle> TakeChanges();

    // The same for the collider made of the samples (jolt-physics.md M2), a
    // record of its own, since TakeChanges empties as the renderer reads it:
    // one rectangle round every sample written since the last call. False
    // when none was.
    bool TakeColliderChange(HeightfieldRectangle& outRectangle);

    // The detail (E19a). A chunk is addressed by chunkZ * DetailChunksX() +
    // chunkX, as the finest nodes lie.
    bool HasDetail() const { return spec.detailChunkSamples > 0; }
    int DetailChunksX() const { return detailChunksX; }
    int DetailChunksZ() const { return detailChunksZ; }
    int DetailChunkCount() const { return detailChunksX * detailChunksZ; }
    bool IsDetailResident(int chunkIndex) const;
    // A resident chunk's detail once the game has written it, row after row
    // along +X (detailChunkSamples a side), each sample counted from the
    // chunk's base (E86); null for any other chunk. And that base, in the
    // detail's units over `lowest`: 0 for a chunk with no detail.
    const std::uint16_t* DetailOf(int chunkIndex) const;
    std::int32_t DetailBaseOf(int chunkIndex) const;

    // Chooses which chunks keep detail: the residentDetailChunks nearest this
    // point of the world's X and Z (their centres'), where the camera is.
    // Chosen again only once the point has moved half a chunk. A chunk that
    // stops being chosen lets its detail go; one that is chosen waits for the
    // game (TakeWantedDetailChunks). The renderer calls it every frame. A
    // fine window is centred on the same point first (FocusFineOn).
    void FocusOn(float x, float z);
    // Chunks chosen and still without detail, which the game writes whole,
    // each once: at most `most`, nearest first, the rest left for the next
    // call. A chunk the game leaves without is drawn from the samples.
    std::vector<int> TakeWantedDetailChunks(int most = MaximumResidentDetailChunks);
    // The rectangle of `grid`, the chunk's whole detail in DetailOf's order,
    // written into a resident chunk; all of the grid when the chunk has none
    // yet. False, and nothing written, for a chunk that is not resident, a
    // rectangle outside the chunk or no grid: a chunk that comes near is
    // asked for whole again. `baseUnits` is what the grid's samples count
    // from (E86); where it is not the chunk's base the rest of the chunk is
    // counted from it too, each sample where it stood as far as 16 bits
    // over the new base hold it, and the whole chunk is sent again. The
    // first form is a base of 0.
    bool WriteDetail(int chunkIndex, const HeightfieldRectangle& rectangle, const std::uint16_t* grid);
    bool WriteDetail(int chunkIndex, const HeightfieldRectangle& rectangle, const std::uint16_t* grid,
                     std::int32_t baseUnits);
    // The chunk drawn from the samples again, while it stays resident: what
    // the game does where the samples say all there is (ground dug down to
    // its floor, say). False for a chunk that is not resident.
    bool ClearDetail(int chunkIndex);

    // What changed in the detail since the last call: each chunk once, with
    // the rectangles that changed in it, the whole chunk when it gained or
    // lost its detail. For the renderer.
    struct DetailChange
    {
        int chunkIndex = 0;
        std::vector<HeightfieldRectangle> rectangles;
    };
    std::vector<DetailChange> TakeDetailChanges();

    // The fine window (E58). Its samples and squares are counted across the
    // heightfield from the origin, as the detail's samples are, and a
    // rectangle of it is given in detail samples.
    bool HasFine() const { return spec.fineWindowSamples > 0; }
    float FineSampleMetres() const { return spec.detailSampleMetres / static_cast<float>(FinePerDetail); }
    // How far from the camera the window is drawn: whole within eight tenths
    // of it, and not past it.
    float FineWindowReachMetres() const;
    // The detail samples the window holds now, counted across the
    // heightfield, both ends included. It may reach past the heightfield's
    // sides, where nothing is kept. Empty until the first FocusFineOn.
    HeightfieldRectangle FineWindow() const;
    // Where the window is centred: within FineStepSamples of the point it
    // stays, past that it follows a square at a time, and past its own side
    // it is cleared and all of it wanted. The renderer calls it with the
    // drawn camera's place every raster frame (through FocusOn); a game
    // calls it itself only at a jump, so that the window is in place before
    // it writes. It chooses nothing of the detail's.
    void FocusFineOn(float x, float z);

    // The bank its fine ground is drawn with, its `shadow`, `shade` and
    // `faceShade` held to 0 to 1 (one that is no number none); where it
    // changes, every sample with a share is noted to be baked again. Not the
    // spec's: a game tunes it.
    void SetBank(const HeightfieldBank& bank);
    // Its rise (HeightfieldSpec's `rise...`): a band that stands higher. A
    // height that is no number or under 0 is none.
    void SetRise(float x, float z, float degrees, float halfWidthMetres, float metres, float edgeMetres);
    // How high the rise itself stands at a point, and what the samples hold
    // on it there, over the lowest.
    float RiseAt(float x, float z) const;
    float UnraisedHeightAt(float x, float z) const;
    // The samples of a rectangle, both ends included, lifted by the rise under
    // each: what a renderer draws between. Row after row, in their own units.
    void ReadTops(const HeightfieldRectangle& rectangle, std::vector<std::uint16_t>& outTops) const;
    // The same between them at a point, 0 to 65535.
    float SamplesTopAt(float x, float z) const;
    // What lies past its sides (HeightfieldBeyond, E90). One with more bends
    // than MaximumBends keeps the first; numbers that are none are 0, a face
    // that falls none is none.
    void SetBeyond(const HeightfieldBeyond& beyond);
    const HeightfieldBeyond& Beyond() const { return spec.beyond; }
    // The ground so far out past a side whose nearest point stands at
    // `sideHeight`, and its slope out from the side (metres a metre, up
    // positive), as HeightfieldGlsl's HeightfieldBeyondHeight has them.
    static float BeyondHeight(const HeightfieldBeyond& beyond, float sideHeight, float pastMetres, float& outSlope);
    // The lowest the ground past the sides stands, out to the edge of what is
    // drawn (a top-level square past the side): the shore's lowest there,
    // or Lowest with none drawn.
    float BeyondLowest() const { return spec.beyond.isDrawn ? beyondLowest : Lowest(); }
    const HeightfieldBank& Bank() const { return bank; }
    // How far from the camera its fine nodes reach and how many there are
    // at the most: the spec's until a game tunes them (a reach under 0, or
    // one that is no number, is 0, a count outside 0 to MaximumFineNodes the
    // nearer end). The renderer reads them every frame, so a game prices a
    // node by a command and not by a build; and the renderer holds the reach
    // it draws by under eight tenths of the window's, less a tile, whatever
    // it reads here: FineReachMetres answers what a game set.
    void SetFineNodes(float reachMetres, int most);
    float FineReachMetres() const { return fineReachMetres; }
    int MostFineNodes() const { return mostFineNodes; }

    // A rectangle of detail samples (across the heightfield, as FineWindow
    // counts them): `heights` its fine samples, row after row along +X,
    // FinePerDetail times as many a side, in the detail's units over
    // `lowest` (WriteWideFine's 32-bit since E86; WriteFine's 16 bits are
    // the same heights, reaching no higher); `shares` one byte a detail
    // sample,
    // how much of its square is drawn from its fine samples, 0 none to 255
    // all. The heights of a sample with a share are smoothed with those of
    // the detail samples round it, and a pixel's view ray is followed over
    // them: a share is drawn only once the sample and every detail sample
    // within two of it that the window and the heightfield hold has been
    // written, so the game writes those too, with whatever share they have.
    // What lies outside the window or the heightfield is left out.
    // False, and nothing written, with no window, before the first
    // FocusFineOn, with a null pointer or a rectangle wholly outside. A
    // write of what the window holds already notes nothing for the
    // renderer, and neither does one with no share within two of it.
    bool WriteWideFine(const HeightfieldRectangle& detailSamples, const std::int32_t* heights,
                       const std::uint8_t* shares);
    bool WriteFine(const HeightfieldRectangle& detailSamples, const std::uint16_t* heights, const std::uint8_t* shares);
    // The same rectangle as the window holds it, and whether each detail
    // sample was written since it came into the window (0 or 1); one that
    // is not written, and one outside the window, answers heights 0, share
    // 0, not written. Any pointer may be null. ReadFine holds each height
    // to the 0 to 65535 its 16 bits say.
    void ReadWideFine(const HeightfieldRectangle& detailSamples, std::int32_t* outHeights, std::uint8_t* outShares,
                      std::uint8_t* outWritten) const;
    void ReadFine(const HeightfieldRectangle& detailSamples, std::uint16_t* outHeights, std::uint8_t* outShares,
                  std::uint8_t* outWritten) const;
    // What the window's texels count their heights from (E86), in the
    // detail's units over `lowest`: chosen where the window is placed
    // (FocusFineOn), so the ground within FineBaseReachMetres up or down of
    // the focus' is held, and moved only when that ground leaves what 16
    // bits over it hold. 0 while all the heightfield's ground fits over 0.
    // A move notes every written square whole for the renderer, which bakes
    // them in the frame it moved in.
    static constexpr float FineBaseReachMetres = 10.0f;
    std::int32_t FineBaseUnits() const { return fineBaseUnits; }
    // Whether a detail sample of the rectangle has a share, and whether any
    // was written.
    bool HasFineShareIn(const HeightfieldRectangle& detailSamples) const;
    bool HasFineWrittenIn(const HeightfieldRectangle& detailSamples) const;
    // Every detail sample of the rectangle unwritten, of no share and of no
    // height: ground the game has nothing fine to say of any more. Nothing
    // is wanted again.
    void ForgetFine(const HeightfieldRectangle& detailSamples);
    // The squares the rectangle touches wanted again: the game fills them
    // as squares that came in (TakeWantedFine). What they hold stays until
    // then.
    void WantFineAgain(const HeightfieldRectangle& detailSamples);
    // Every detail sample unwritten and of no share, and all of the window
    // wanted again.
    void ClearFine();
    // Squares of the window, each FineStepSamples fine samples a side and
    // given in detail samples, that came into it or were wanted again and
    // have not been handed out yet, nearest the last focus first, at most
    // `most`: the game writes what it has there, or forgets them. Only a
    // square that lies on the heightfield, in part at the least, is ever
    // wanted.
    std::vector<HeightfieldRectangle> TakeWantedFine(int most);
    // How many detail samples have a share, and how many squares are still
    // wanted.
    int FinePresentCount() const { return finePresentCount; }
    int FineWantedCount() const { return fineWantedCount; }

    // For the renderer. What changed since the last call: `rectangles` in
    // detail samples, each inside one square and to be baked again, those
    // past the heightfield's side among them (BakeFine says what such a
    // texel is); `clearedSquares` the squares of the texture (z * squares a
    // side + x, in the texture's own places) whose texels are all none now,
    // each to be cleared before any rectangle is baked; `isCleared` when
    // every square is.
    struct FineChanges
    {
        bool isCleared = false;
        std::vector<int> clearedSquares;
        std::vector<HeightfieldRectangle> rectangles;
    };
    FineChanges TakeFineChanges();
    // Every square that holds a written sample noted as changed, whole, and
    // the levels BakeFine keeps made none: for a renderer whose copy is new
    // and holds nothing, which needs the heights round a share as well as
    // the share's own texels.
    void RepeatFineChanges();
    // A rectangle of detail samples inside one square as a renderer sends
    // it: for each level of the texture the texels that changed, four 16-bit
    // numbers each, one piece a level (a square never crosses the texture's
    // seam). A texel of the first level is a fine sample: its height at its
    // square's middle and the height its ground is drawn at at its square's
    // corner of least X and Z, banked, times its share, both over
    // FineBaseUnits and held to 0 to 65535 there (E86); how much of its
    // square stands over the bank's foot, times its share; and its detail
    // sample's share as drawn, 0 to 65535. A sample with no share drawn is
    // its height and three zeros. Each level above is the mean of the four
    // texels under each of its own, so the third is a texel a detail sample
    // and the last a texel a square; from the third up a level is kept here
    // as last baked and the one over it halved from that, so a renderer
    // bakes every rectangle it is handed, and says when its copy is new
    // (RepeatFineChanges). A sample the window does not hold is none to the
    // smoothing, never the torus' far side. One past the heightfield's side
    // is the nearest sample on it, the edge's beyond: to the smoothing, and
    // in its own texel, which is that sample's height and three zeros. Such
    // texels are kept two detail samples out from the side, as far as a
    // share's ground is read, so whoever reads heights off the texture
    // round a share reads the edge's on past the side. A rectangle that
    // reaches past its first sample's square is cut to that square.
    struct FineTexels
    {
        struct Piece
        {
            int level = 0;
            int x = 0;              // the piece's first texel in the texture
            int z = 0;
            int width = 0;
            int height = 0;
            std::size_t first = 0;  // its first texel's first number in `texels`
        };
        std::vector<Piece> pieces;
        std::vector<std::uint16_t> texels;
    };
    void BakeFine(const HeightfieldRectangle& detailSamples, FineTexels& outTexels);
    // The window's first sample across the heightfield.
    glm::ivec2 FineCorner() const { return glm::ivec2(fineCornerX, fineCornerZ); }
    // A tile: FineTileSamples fine samples a side from the heightfield's
    // origin, standing half a detail sample over as the renderer's grid
    // does. How many detail samples with a share it touches; and the heights
    // its ground lies between, in world metres: its detail samples' and its
    // fine samples' that have a share (false, and both untouched, where a
    // chunk it touches keeps no detail).
    int FineTilePresent(int tileX, int tileZ) const;
    bool FineTileHeights(int tileX, int tileZ, float& outLowest, float& outHighest) const;

private:
    HeightfieldRectangle WholeDetailChunk() const;
    // A detail sample's value in the detail's units over `lowest`, by its
    // place across the heightfield (clamped to it): its chunk's over its
    // base, or the samples' at its middle where the chunk has none. And the
    // samples' value between them, 0 to 65535 in their own.
    float DetailValue(int placeX, int placeZ) const;
    float SampleValue(float x, float z) const;
    float SampleTop(int column, int row) const;
    // The ground's top at a point, and what its samples hold there
    // (`outHeld`), both world metres up.
    float ReadHeight(float x, float z, float& outHeld) const;
    void NoteDetailChange(int chunkIndex, const HeightfieldRectangle& rectangle);
    void LetGoOfDetail(int chunkIndex);
    // The fine window's base moved, where it must, for ground at a world
    // point (E86, FineBaseUnits).
    void PlaceFineBase(float x, float z);

    HeightfieldSpec spec;
    // The lowest the ground past the sides stands (BeyondLowest), found once
    // when it is set.
    float beyondLowest = 0.0f;
    unsigned long long id = 0;
    std::vector<std::uint16_t> samples;
    std::vector<HeightfieldRectangle> changedRectangles;
    HeightfieldRectangle colliderChange;

    int detailChunksX = 0;
    int detailChunksZ = 0;
    std::vector<std::vector<std::uint16_t>> detailGrids;
    std::vector<std::int32_t> detailBases;
    // Grids made at the start and kept when a chunk lets its detail go, so
    // the next chunk to keep detail is handed one: a grid made anew costs
    // its first touch of every page, a few milliseconds a chunk (E19c).
    std::vector<std::vector<std::uint16_t>> spareDetailGrids;
    void KeepSpareDetailGrid(std::vector<std::uint16_t>& detail);
    std::vector<bool> isDetailResident;
    int detailResidentCount = 0;
    std::vector<int> wantedDetailChunks;
    std::vector<int> changedDetailChunks;
    std::vector<std::vector<HeightfieldRectangle>> changedDetailRectangles;
    float chosenX = 0.0f;
    float chosenZ = 0.0f;
    bool isDetailChoiceStale = true;

    // The fine window (E58), all of it made once, in the constructor, for
    // the reason the spare detail grids are; HeightfieldFine.cpp has what
    // works on it. N is fineWindowSamples.
    //
    // A tile's count and the heights its fine samples with a share have
    // lain between, in the detail's units: none while it has no share.
    struct FineTile
    {
        std::uint16_t present = 0;
        std::int32_t lowest = 2147483647;
        std::int32_t highest = -2147483647 - 1;
    };
    // What a bake works in, a square grown by two samples at the most: the
    // heights unwrapped, each row's sums about a sample's middle and about
    // its low corner, the spline at each middle; and the shares of the
    // rectangle's detail samples as drawn.
    struct FineBake
    {
        std::vector<std::int32_t> block;
        std::vector<std::int32_t> middles;
        std::vector<std::int32_t> corners;
        std::vector<std::int32_t> smoothed;
        std::vector<std::uint8_t> shares;
    };
    // The detail samples the heightfield has a side: its chunks'.
    int DetailSamplesAcrossX() const { return detailChunksX * spec.detailChunkSamples; }
    int DetailSamplesAcrossZ() const { return detailChunksZ * spec.detailChunkSamples; }
    // A detail sample's place in fineShares and fineWritten, and its
    // square's in the tables that hold a number a square (the texture's
    // own places): by the sample's place across the heightfield, wrapped.
    std::size_t FineCellIndex(int detailX, int detailZ) const;
    int FineSquareSlot(int detailX, int detailZ) const;
    // The square a slot holds now, counted across the heightfield along one
    // axis from the window's corner there.
    int FineSquareAcross(int slotAlongAxis, int cornerAlongAxis) const;
    bool IsFineSquareOnHeightfield(int squareX, int squareZ) const;
    // The only writer of fineShares, handed the sample's own place across
    // the heightfield: where a share comes or goes the counts follow, the
    // window's, the square's and each touched tile's.
    void SetFineShare(int detailX, int detailZ, std::uint8_t share);
    // A share as drawn: the sample's own where it and every detail sample
    // within two of it that the window and the heightfield hold are
    // written, and none otherwise. The bake and HeightAt read shares by
    // this rule, and nothing else does.
    std::uint8_t FineShareDrawn(int detailX, int detailZ) const;
    // Whether every detail sample of a rectangle that the window and the
    // heightfield hold is written, by the squares' counts alone: no where
    // a square the rectangle touches holds an unwritten sample anywhere,
    // so never yes wrongly. Where it says yes of all that the bake or
    // HeightAt would ask round a share, they take the shares as they are.
    bool AreFineSamplesAllWritten(const HeightfieldRectangle& detailSamples) const;
    // The window moved along one axis to a new corner: the squares of the
    // strip that left let go, each sample by its own place across the
    // heightfield (LetFineSquaresGo), and then the squares of the strip that
    // came in wanted where they lie on the heightfield (WantFineSquares)
    // and what of it lies past the heightfield's sides noted where a share
    // is near (NoteFineBeyond).
    void ScrollFineAlongX(int corner);
    void ScrollFineAlongZ(int corner);
    void LetFineSquaresGo(const HeightfieldRectangle& detailSamples);
    void WantFineSquares(const HeightfieldRectangle& detailSamples);
    // A box of detail samples to be baked again, kept a box a square. One
    // that holds an outermost sample of the heightfield reaches two samples
    // past that side, where the texels hold the edge's heights.
    void NoteFineChange(const HeightfieldRectangle& box);
    // The samples past the heightfield's sides in a strip that came into
    // the window, noted where a share lies within two of them: no write
    // notes those, since the ground beside them was held already.
    void NoteFineBeyond(const HeightfieldRectangle& cameIn);
    // The banked fine ground under a world point, in the samples' units,
    // its top with the rise under it, and how much of the ground there is
    // drawn from it (0: none, and nothing answered).
    float FineAt(float x, float z, float& outUnits, float& outTop) const;
    // The texels of a bake's first level lifted by the rise under each, their
    // own heights and those at their corners, before the levels over it are
    // halved from it.
    void LiftFineTexels(const HeightfieldRectangle& cells, std::uint16_t* texels) const;

    // Sample (X, Z) at (Z & (N - 1)) * N + (X & (N - 1)), in the detail's
    // units over `lowest` (E86).
    std::vector<std::int32_t> fineHeights;
    // What the texels count heights from (FineBaseUnits), and the heights
    // a 16-bit form of WriteFine or ReadFine is widened or narrowed in.
    std::int32_t fineBaseUnits = 0;
    mutable std::vector<std::int32_t> fineWidened;
    // A detail sample's share and whether it was written, N / 4 a side.
    std::vector<std::uint8_t> fineShares;
    std::vector<std::uint8_t> fineWritten;
    // A FineStepSamples square's, N / FineStepSamples a side: the detail
    // samples in it with a share, and written; whether it is wanted and not
    // handed out yet; which of the two lists below it is in; and what
    // changed in it since the renderer took it, in detail samples across
    // the heightfield.
    std::vector<std::uint16_t> fineSquarePresent;
    std::vector<std::uint16_t> fineSquareWritten;
    std::vector<std::uint8_t> fineSquareWanted;
    std::vector<std::uint8_t> fineSquareListed;
    std::vector<HeightfieldRectangle> fineSquareChanged;
    // The squares that changed, in the order they first did, and those
    // whose texels are all none now: the renderer's queue, with
    // isFineCleared.
    std::vector<int> fineChangedSquares;
    std::vector<int> clearedFineSquares;
    bool isFineCleared = false;
    // Tile (tileX, tileZ) at (tileZ & (side - 1)) * side + (tileX & (side -
    // 1)), the side a power of two at or over the tiles a window touches
    // along one.
    std::vector<FineTile> fineTiles;
    int fineTilesSide = 0;
    // The texture's levels 2 to 6 as last baked, four numbers a texel: the
    // levels above the second are made from them and never baked again.
    // None again when a renderer's copy is new (RepeatFineChanges).
    std::vector<std::uint16_t> fineCoarse[FineTextureLevels - 2];
    // The window's first sample (a multiple of FineStepSamples), whether it
    // has been placed, and the last focus, in world metres.
    int fineCornerX = 0;
    int fineCornerZ = 0;
    bool isFineChosen = false;
    float fineFocusX = 0.0f;
    float fineFocusZ = 0.0f;
    // Its bank, and its nodes' reach and count, the spec's until a game
    // tunes them; the detail samples with a share and the squares wanted.
    HeightfieldBank bank;
    float fineReachMetres = 0.0f;
    int mostFineNodes = 0;
    int finePresentCount = 0;
    int fineWantedCount = 0;
    FineBake fineBake;
    // A byte a detail sample of the rectangle a write is in the middle of,
    // with room for the window whole.
    std::vector<std::uint8_t> fineWriteMarks;
};
