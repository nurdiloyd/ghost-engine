#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// A layer lying on the ground of an object's mesh, which a game takes away a
// little at a time: sand swept off a desert, snow cleared off a yard
// (sands-engine.md E3). It lies on the faces of the mesh that look up, in a
// grid laid flat over the world's X and Z: square texels in square chunks,
// each texel's thickness a byte from 0 (bare) to 255 (whole). Past the grid
// the layer is whole or bare everywhere, as the spec says. Where it is under
// half its thickness the mesh's own material shows. The edge between the two
// is cut at half a pixel at any distance and lit as the lip it would be, and
// the bare ground beside it lies in its shade.
//
// The object program draws it on the mesh (SceneRenderer), so the sun, its
// shadows, the fill light, the air and the exposure light it exactly as they
// light the mesh, and the object is picked and outlined as ever. The mesh is
// not raised: the layer is a few centimetres, which its edge's shading shows.
// Raster only, so a path-traced frame draws the mesh without it
// (sands-engine.md D6).
//
// A chunk is Full (every texel whole), Bare (none) or Partial (a grid of its
// own), and any number may be Partial. Every Partial chunk keeps its coverage
// (how much of each of its cells is whole, a few dozen cells a side); only
// the `residentChunks` nearest the camera keep their texels, here and on the
// GPU (FocusOn, sands-engine.md E3c), and the rest are drawn from their
// coverage, which far off is all a pixel sees. A game keeps its own data and
// writes here what changed in it; a chunk that comes near is asked of it
// again (TakeWantedChunks), and the renderer takes what changed when it next
// draws (TakeChanges). MAIN THREAD ONLY.
//
// A layer may have MARKS (sands-engine.md E19b): where it was disturbed —
// swept, pushed, slid — drawn as fresh sand is, without the wind's ripples, a
// shade darker and its grain calmer. They are a grid of their own, finer than
// the texels (a toothbrush's 5 cm stroke a crisp line on 4 cm marks over
// 10 cm texels), a byte each from 0 (none) to 255 (marked), read between
// their centres and cut at half, sharp at any distance as the layer's edge
// is. Only the `residentMarkChunks` nearest the camera keep them, here and on
// the GPU, as a heightfield's detail is kept (FocusOn, TakeWantedMarkChunks,
// WriteMarks, TakeMarkChanges); they fade out before where those chunks
// stop reaching (MarkReachMetres), past which a mark is a few pixels.
//
// Its marks may be PRESSED too (sands-engine.md E19e): where something heavy
// pressed the layer down — a tyre's track in sand — a second grid at the
// marks' own spacing, kept and faded with them, a signed byte each (E91):
// 0 not pressed, 1 to 127 pressed down, 127 `pressedMarkMetres` deep, and
// -1 to -127 (bytes 255 to 129) raised as far, the sand a tyre pushed out
// heaped beside its groove; read between their centres and not cut. Its
// slope lights the layer as the groove or the heap it is, one side to the
// sun and the other away, and where it is pressed or raised it has no
// ripples and its grain is calmer as a mark's, and a pressed floor is up to
// `pressedMarkShade` darker. The ground is not lowered: the groove is its
// light (WritePressedMarks, ClearPressedMarks).
//
// And its marks may DRY: a third grid beside those, a byte each, says how
// much of a mark's change is FRESH, laid bare since the ground last dried
// there (WriteFreshMarks). The colour beneath the layer's crust (`deepColor`)
// and the marks' shade are drawn by that and not by the change itself, so a
// place cut long ago has the layer's own colour again, still without its
// ripples and with its strata, and one cut anew is told from the ground
// round it. How fast it dries is the game's to say.
//
// And its marks may say how DEEP the ground was dug: a grid beside those, a
// byte each, of how far it lies under the ground as it was made
// (WriteMarkDepths). A mark is whole after a few centimetres and says no
// more of what lies under that; by its depth the colour beneath
// (`deepColor`) goes on to a second one, `deeperColor`, as far down as
// `deeperMetres`.
//
// It may have LINES (sands-engine.md E55): lines painted on the ground
// between the cells of a grid of their own, as a game marks out its plots,
// its fields or its lots (GroundLinesSpec, SetLines, SetLineCell).
//
// It may have an OUTLINE (sands-engine.md E114): one rounded rectangle drawn
// on the ground round a place, as a game shows what a tool will touch
// (GroundOutlineSpec, SetOutline).
enum class GroundLayerChunkState : std::uint8_t
{
    Full,
    Partial,
    Bare
};

// How a layer looks: its material, its ripples, its light, its colours, its
// grain, its marks' shade, its road's paint, its flow and its lip
// (ground-layer-component.md D2). It is what an object's GroundLayer
// component holds (SceneSpec.h), set in the Inspector and saved in
// scene.json, and what GroundLayer::SetLook changes in place. Where things
// are, which a game's own data decides, is GroundLayerSpec's below; a field
// a comment here names that is not one of these is one of those.
struct GroundLayerLook
{
    // Its material: a "#RRGGBB"'s channels, 0 to 1, as a GeneratedMeshSection's
    // colour is; a roughness, 1 being matte; and how far its colour varies
    // either way, as a fraction, in a grain `grainMetres` across with a coarser
    // one six times that. The grain fades out where it is smaller than a pixel.
    glm::vec3 color = glm::vec3(1.0f);
    float roughness = 1.0f;
    float grain = 0.0f;
    float grainMetres = 0.05f;
    // How much darker the bare ground is right beside the layer, 0 to 1.
    float edgeShade = 0.0f;
    // Wind ripples on the layer (sands-engine.md E16, drawn anew by E48):
    // crests about `rippleMetres` apart, lying across `rippleWind` (a
    // direction on the ground, x and z), wandering, bending, closer together
    // in some places than in others, forking and merging, each stronger in
    // some stretches than in others; `rippleHeightMetres` from trough to
    // crest, the windward side two thirds of the way and the lee the last
    // third, the crest round and broad and the trough narrow, lit by their
    // slope. They are drawn as a plain wave where a crest is a few pixels
    // from the next and fade out where it is under two. None at height 0.
    float rippleHeightMetres = 0.0f;
    float rippleMetres = 0.1f;
    // How the sun lights the layer (sands-engine.md E34), raster, each none at
    // its default:
    // - `slopeLight`: how many times the turn of the ground's shape toward or
    //   from the sun counts in the sun's share of it, level ground lit as
    //   before and its ripples and marks by their own slopes whole. Below 1 a
    //   face turned to the sun is lit less brightly and one turned from it
    //   less darkly, a soft picture's dunes; above 1 a dune's face reads more
    //   strongly, as Journey's sand did (its 4 x N(1, 0.3, 1)).
    // - `shadeSlopeLight` (E39): how many times a face's turn from the sun
    //   counts, where `slopeLight` then counts only its turn toward it; below
    //   0, as `slopeLight` (the default). A soft picture's sunlit faces with a
    //   slip face's own shade: `slopeLight` under 1 and this 1, so a brink
    //   reads as a line between light and shade.
    // - `diffuseRoughness`: how rough its matte light is, 0 to 1, as Oren and
    //   Nayar's: brighter with the sun behind the eye and darker looking toward
    //   it, as sand is, by this share of the sun's light at most either way;
    //   the same as without it seen from straight above. 0 looks the same from
    //   every side (Lambert's).
    // - `sheen`: the sun's highlight off the layer, strongest looking toward
    //   it across the ground: `sheen` times a dielectric's at `sheenRoughness`
    //   (0 to 1), its Fresnel rising whole toward a glancing angle.
    // - `glitter`: its grains catching the sun, one a `glitterMetres` cell
    //   (laid out where the layer is seen from above), its facet turned up to
    //   `glitterSpreadDegrees` from the ground's; where the sun's reflection
    //   falls within that spread, `glitterShare` of them glint (0 to 1), each
    //   a small spot `glitter` times as bright as the sun's light on a face
    //   turned to it. Faded out where a grain is under a pixel, where they
    //   would only flicker; none in a shadow.
    // - `glow`: the sun through the layer where it is thin, looking toward the
    //   sun: the top of a face turned from it, under a crest it stands behind
    //   or the rim of a cut, lit through in `glowColor`, this many times as
    //   bright as the sun's light on level ground. It is brightest at the very
    //   crest and goes with the sand that stands between the point and the
    //   sun, a third of it left at `glowMetres` of it near the eye and deeper
    //   far off. None with the sun beside or behind the eye, in a shadow,
    //   where the layer is wet or by night (GroundLayer::NightShare), and
    //   under half of it with the sun high.
    //   `glowRipples` (0 to 1), times `glow`, is the same on the edges of the
    //   large ripples, where more than a little is a line drawn on each.
    float slopeLight = 1.0f;
    float shadeSlopeLight = -1.0f;
    float diffuseRoughness = 0.0f;
    float sheen = 0.0f;
    float sheenRoughness = 0.3f;
    float glitter = 0.0f;
    float glitterMetres = 0.02f;
    float glitterSpreadDegrees = 40.0f;
    float glitterShare = 0.02f;
    float glow = 0.0f;
    glm::vec3 glowColor = glm::vec3(1.0f);
    float glowMetres = 0.35f;
    float glowRipples = 0.0f;
    // Detail at every distance (sands-engine.md E36), raster, each none at its
    // default, so a layer that names none is drawn as before:
    // - `largeRippleHeightMetres`, `largeRippleMetres`: a second set of wind
    //   ripples across the same wind, wandering on noise of their own, drawn
    //   by the same rule (none where a crest is under four pixels from the
    //   next), so, larger, they are seen as much farther as they are larger.
    //   `largeRippleCalm` (0 to 1, sands-engine.md E106; 1 unless named) is
    //   how calm they lie: at 1 long even lines with no fork or break (E75),
    //   ribs metres apart; toward 0 they wind, fork and break off as the
    //   small set does, so a set a few hand's widths apart reads as sand's
    //   ripples where the small one is too fine to draw.
    //   `largeRippleFarMetres` (sands-engine.md E110; 0, none) calms them
    //   from afar: from this far from the camera to twice as far, all of
    //   them but `largeRippleFarShare` (0 to 1) is handed to their tone, as
    //   if too fine to draw, so the ground keeps their light on the whole
    //   and a wide view over it is not a field of even stripes.
    // - `smoothSlopeDegrees`: both sets fade out where the ground's shape is
    //   steeper than this, over `smoothSlopeFadeDegrees` (E48; five unless
    //   named), as a dune's slip face, where the sand slides, is smooth. 0,
    //   none. Whatever it is, they fade too on a heightfield's fine ground
    //   read exactly from 35 degrees, none by 45, a bank that is the
    //   layer's lip included, whose shape is level (sands-engine.md E58's
    //   E7b).
    // - `patchColor`, `patchAmount`, `patchMetres`: the layer's colour taken
    //   up to `patchAmount` (0 to 1) of the way toward this colour in soft
    //   patches about `patchMetres` across, as a desert's sand differs from
    //   place to place.
    // - `streakAmount`, `streakMetres`: streaks along the ripples' wind, about
    //   `streakMetres` wide and ten times as long, the layer's colour up to
    //   `streakAmount` (0 to 1) darker or lighter in them; faded out where one
    //   is under two pixels across.
    // - `brushAmount`, `brushMetres`, `brushLength`, `brushCrispness` (Sands
    //   E61e): a painter's brush strokes laid along the ripples' wind,
    //   `brushMetres` wide and `brushLength` times as long, bent along their
    //   length as a hand
    //   moves, in two sizes (the second 2.3 times the first), the layer's
    //   colour up to `brushAmount` (0 to 1) lighter or darker in them, their
    //   edges soft at `brushCrispness` 0 and a brush's at 1; each size faded
    //   out where a stroke is under two pixels across. `brushContour` turns
    //   them round the dunes: the ground's height counts that many times its
    //   metres across the strokes, so on a slope they follow its contours and
    //   on the flats they lie along the wind. None at an amount of 0.
    // - `contourAmount`, `contourMetres`, `contourPixels`, `contourReach`,
    //   `contourWobbleMetres` (Sands E66b): contour lines, one every
    //   `contourMetres` of the ground's height, `contourPixels` wide whatever
    //   their distance, the layer's colour `contourAmount` (0 to 1) darker on
    //   them; each height moved up or down by up to `contourWobbleMetres` by
    //   a slow noise, so they are drawn by hand and not ruled; none on ground
    //   flatter than about 2 degrees, where the lines would spread over it,
    //   faded where they crowd closer than 8 pixels (gone at 4), and between
    //   six tenths of `contourReach` metres from the camera and all of it.
    //   None at an amount of 0.
    // - `floorColor`, `floorAmount`, `floorMetres`: where the ground is lower
    //   than `floorMetres` above y = 0, the floor between dunes, the colour is
    //   taken up to `floorAmount` (0 to 1) of the way toward this one, fading
    //   in over the last fifth of that height.
    float largeRippleHeightMetres = 0.0f;
    float largeRippleMetres = 1.0f;
    float largeRippleCalm = 1.0f;
    float largeRippleFarMetres = 0.0f;
    float largeRippleFarShare = 0.0f;
    float smoothSlopeDegrees = 0.0f;
    glm::vec3 patchColor = glm::vec3(1.0f);
    float patchAmount = 0.0f;
    float patchMetres = 60.0f;
    float streakAmount = 0.0f;
    float streakMetres = 2.0f;
    float brushAmount = 0.0f;
    float brushMetres = 0.3f;
    float brushLength = 8.0f;
    float brushContour = 0.0f;
    float brushCrispness = 0.6f;
    float contourAmount = 0.0f;
    float contourMetres = 1.0f;
    float contourPixels = 1.5f;
    float contourReach = 200.0f;
    float contourWobbleMetres = 0.0f;
    glm::vec3 floorColor = glm::vec3(1.0f);
    float floorAmount = 0.0f;
    float floorMetres = 1.0f;
    // The layer's colour by its height over the ground round it
    // (sands-engine.md E83), raster, on a heightfield only, none at amounts
    // of 0: the heightfield's own samples read on two rings round a point,
    // the nearer half of `reliefMetres` out, the farther all of it, give the
    // ground's mean height there; where the point stands higher than that
    // mean, a dune's crest and its upper faces, the colour is taken up to
    // `crestAmount` (0 to 1) of the way toward `crestColor`, all of it by
    // `crestMetres` higher; where it stands lower, a dune's foot and the
    // trough beside it, toward `footColor` by up to `footAmount`, all of it by
    // `footMetres` lower. Level ground, however high or low, is the mean of
    // itself and keeps its colour, which floorMetres's height over y = 0
    // cannot tell apart from a dune's foot.
    float reliefMetres = 60.0f;
    glm::vec3 crestColor = glm::vec3(1.0f);
    float crestAmount = 0.0f;
    float crestMetres = 8.0f;
    glm::vec3 footColor = glm::vec3(1.0f);
    float footAmount = 0.0f;
    float footMetres = 4.0f;
    // The layer's colour in the shade (sands-engine.md E69), raster, none at
    // an amount of 0: where the sun does not reach it (a shadow on it, a
    // cloud's, a face turned from the sun), the layer is drawn up to
    // `shadeAmount` (0 to 1) of the way toward `shadeColor` under the
    // luminance level ground has in the open, so the colour is read against
    // `color` as the two are drawn side by side, and its hue is its own and
    // not what the sky's light leaves of the layer's. The scene's shade tint
    // (E27) multiplies the surface, and a blue light on an orange sand is a
    // grey brown; this is the colour itself, as much darker or paler as the
    // layer is drawn there than `color`, so a cut's damp sand and a pebble
    // are seen in it. The shade ends about
    // `shadeEdge` (0 to 1) of level ground's sun, `shadeSoftness` wide: by
    // the share the ground's own shape takes of the sun, its ripples and
    // grains aside, so a narrow edge is a clean line along a dune's brink
    // and round a shadow, as a cel's is (E70); 0.3 and 0.6 are a soft turn.
    glm::vec3 shadeColor = glm::vec3(1.0f);
    float shadeAmount = 0.0f;
    float shadeEdge = 0.3f;
    float shadeSoftness = 0.6f;
    // The edge of a shadow that falls on the layer, painted, raster, none at
    // an amount of 0: where the sun's light gives way to the shadow of what
    // stands or of a dune, the layer's hue goes up to `shadowEdgeAmount` (0 to
    // 1) of the way toward `shadowEdgeColor`'s, as a painter's shade goes from
    // the light to the dark through a deeper, warmer colour of the thing itself
    // and not through a grey. A hue alone: the layer is as light there as it
    // was, so a shadow is no darker, no wider and has no line round it.
    // `shadowEdgeInside` (0 to 1) is how much of it is carried on under the
    // shadow's middle: 0, the edge alone, a rim round a colder shade; 1, all of
    // the shadow alike. A dune's own shadow has little of it, and one far off a
    // quarter of what it has near. The ripples' and the grains' shade have none
    // of it, nor has a cloud's shadow, and it goes with the layer's shade by
    // night and under an overcast (GroundLayer::ShadeShare).
    glm::vec3 shadowEdgeColor = glm::vec3(1.0f);
    float shadowEdgeAmount = 0.0f;
    float shadowEdgeInside = 0.5f;
    // Form in that shade, raster, none at 0: the shade is one colour, so a
    // large shaded face is flat. What the sun reaches is not touched.
    // - `shadeSky` (0 to 2): how much lighter the open sky makes it where the
    //   ground stands out over what is round it, whole on a sharp crest and
    //   gone some metres down from it; and, two fifths as much, lighter on a
    //   face that looks aside from the sun than on one turned right from it.
    //   Level ground keeps its shade. On a heightfield only.
    // - `shadeSkyMetres` (2 to 100): how far round a point that is read: the
    //   light reaches as far down from a crest.
    // - `shadeRipples` (0 to 2): how much the large ripples' faces differ in
    //   it, lit from the sun's side as they are in the sun, so a crest goes
    //   on from the light into the shade. Half as much on a slip face, which
    //   has none in the sun (`smoothSlopeDegrees`), and none where the layer
    //   was cut.
    float shadeSky = 0.0f;
    float shadeSkyMetres = 14.0f;
    float shadeRipples = 0.0f;
    // The ripples from place to place (sands-engine.md E48), raster, each
    // none at its default:
    // - `rippleVariety` (0 to 1): how far the ripples differ from place to
    //   place, in patches about `ripplePatchMetres` across: the small set
    //   whole where the patches run high, the large set where they run low
    //   and calm sand between, so a place has its ripples dense, sparse or
    //   hardly any. 0, alike everywhere.
    // - `rippleRelief` (0 to 1): how much of the fill light the bottom of a
    //   ripple's trough loses, less up its sides and none on its crest, so
    //   they stand up as soft swells in a shadow as well as in the sun and
    //   no crest is paler than level sand.
    // - `rippleHighlight` (0 to 1, 1 unless named): what share of their
    //   faces' turn toward the sun lights them, where their turn from it
    //   darkens them whole; below 1 they are drawn by their shade more than
    //   their light, so where level sand in the sun is already at the top
    //   of the screen a face turned to it does not burn out pale.
    // - `smoothSlopeFadeDegrees`: the degrees past `smoothSlopeDegrees` over
    //   which the ripples fade out, more than 0 and at most 45.
    // - `smoothLeeDegrees` (sands-engine.md E62): a slip face is told by its
    //   facing as well as its slope: a face steeper than
    //   `smoothSlopeDegrees` is smooth only where its way downhill is within
    //   this many degrees of the ripples' wind, fading out over
    //   `smoothLeeFadeDegrees` more, so a dune's windward face keeps its
    //   ripples at any slope and only the faces the wind leaves are smooth.
    //   0, every face as steep, as before E62; at most 180.
    float rippleVariety = 0.0f;
    float ripplePatchMetres = 10.0f;
    // The small ripples in cells (sands-engine.md E92), each its own way:
    // cells about `rippleCellMetres` across (0, none: one field over all, as
    // before), each turned off the wind by up to `rippleCellTurnDegrees`
    // (0 to 90) either way and its crests up to `rippleCellSpread` (0 to
    // 0.5) closer or farther, two cells' fields crossing over a seam
    // `rippleCellSeamMetres` wide (more than 0), where their crests meet and
    // break off. The large set and the ripples' tone far off keep the wind.
    float rippleCellMetres = 0.0f;
    float rippleCellTurnDegrees = 35.0f;
    float rippleCellSpread = 0.2f;
    float rippleCellSeamMetres = 0.4f;
    // Scarps (sands-engine.md E93), as a real desert's wind-cut sand has: a
    // field about `scarpMetres` across (0, none: the default), its point
    // pushed by `scarpWarp` of itself so its contours wind and close in
    // loops; along every `1 / scarpLevels` of it the ground rises slowly over
    // `scarpSharpness` (0.5 to 0.99) of the way and drops sharply over the
    // rest, `scarpHeightMetres` in all, where a second field leaves them
    // (`scarpSparseness`, 0 to 1, how much of the ground has none); in
    // clusters over `scarpRipplePatch` (0 to 1) of the ground, ripples
    // `scarpRippleHeightMetres` high along the same contours,
    // `scarpRippleLevels` a unit; the small ripples kept beside them at
    // `scarpRippleKeep` (0 to 1) of their strength, none in a cluster; and
    // none of it past `scarpReachMetres`. Each part is drawn only where its
    // steps are four pixels apart and more.
    float scarpMetres = 0.0f;
    float scarpWarp = 1.8f;
    float scarpLevels = 3.5f;
    float scarpHeightMetres = 0.025f;
    float scarpSharpness = 0.95f;
    float scarpSparseness = 0.35f;
    float scarpRippleHeightMetres = 0.005f;
    float scarpRippleLevels = 28.0f;
    float scarpRipplePatch = 0.45f;
    float scarpReachMetres = 80.0f;
    float scarpRippleKeep = 1.0f;
    // How many times longer across the wind than along it the field is
    // (1 or more), so its contours lie long across the wind.
    float scarpStretch = 1.0f;
    float rippleRelief = 0.0f;
    float rippleHighlight = 1.0f;
    float smoothSlopeFadeDegrees = 5.0f;
    float smoothLeeDegrees = 0.0f;
    float smoothLeeFadeDegrees = 20.0f;
    // Whether the edge between whole and bare is lit as the lip it would be,
    // with the bare ground beside it in its shade (edgeShade): what a flat
    // mesh needs. Ground that deforms with the layer draws its own edge.
    bool lip = true;
    // The marks (E19b): `markTexelsPerChunkSide` a side over each chunk, none
    // at 0; kept for the `residentMarkChunks` chunks nearest the camera. A
    // marked spot is `markShade` darker (0 to 1) and keeps `1 - markSmoothing`
    // of the grain's variation.
    float markShade = 0.08f;
    float markSmoothing = 0.5f;
    // Pressed marks (E19e): how deep a mark of 127 is pressed (and one of
    // -127 raised, E91), in metres,
    // none at 0; it needs marks. Its floor is `pressedMarkShade` darker
    // where it is deepest (0 to 1).
    float pressedMarkShade = 0.1f;
    // Whether the layer is what the ground is made of, as sand is, and not
    // something lying on it, as snow is (sands-engine.md E19d): then its
    // look covers the faces too steep for it to lie on as well, wherever they
    // stand higher than `sidesFromMetres`, its grain read across each face,
    // so a wall cut in it shows it and not what is under it. A side has no
    // ripples and no marks.
    bool coversSides = false;
    // Whether what such a layer lies on is level, at `sidesFromMetres`
    // (sands-engine.md E52): then the layer is all of the ground that stands
    // higher than that, whichever way it faces and whatever its texels say,
    // and the bare ground is the rest, lit as the level ground it is. Ground
    // that slopes from the bare ground up to the layer's top, as a
    // heightfield's does between two of its points, is then the layer's down
    // to its foot: the layer stands on the ground, where its texels, cut half
    // way between a whole one and a bare one, drew the lower half of that
    // slope as the ground climbing to meet it. It needs coversSides.
    bool standsOnLevelGround = false;
    // Wet (sands-engine.md E45): the layer's colour where it is wet, as
    // `color` is its colour dry, every colour of its own (its grain, its
    // patches, streaks and floor, its marks) taken toward it in the same
    // proportion, channel by channel; every channel below 0, its colour 0.6
    // times as light, a damp sand's. And how wide a drop's stain is, in
    // metres, as the first drops fall. Where it is wet its grains glint no
    // more and its sheen is gone: damp sand is matte. How wet it is, and how
    // that is laid out, is the game's to say (GroundLayer::SetWetness); none
    // until it does. Raster only.
    glm::vec3 wetColor = glm::vec3(-1.0f);
    float dropMetres = 0.025f;
    // Beneath (sands-engine.md E119): what the layer is under its dry crust,
    // shown where its marks say it was cut or laid anew, as sand dug into is
    // damp. A mark says how far the ground changed there, its whole value the
    // spec's `markFullMetres` (the game's to say). Through the first
    // `deepCrustMetres` of that the layer keeps its own colour; over the next
    // `deepFadeMetres` its colour is multiplied, channel by channel, by
    // `deepColor` against `color` raised to up to `deepAmount` (0 none, 1
    // `deepColor` itself, up to 2 deeper still the same way), every colour of
    // its own taken alike, as wetColor takes them. Its steep faces too, so a
    // cut's wall shows its dry crust at the top and the colour beneath under
    // it. None where it is wet, which is its wet colour then, and none
    // without marks or past where they fade out. Raster only.
    glm::vec3 deepColor = glm::vec3(1.0f);
    float deepAmount = 0.0f;
    float deepCrustMetres = 0.0f;
    float deepFadeMetres = 0.02f;
    // Deeper still, where its marks say how deep it was dug (the spec's
    // `markDepthMetres`): the colour beneath goes from `deepColor` at the
    // surface to `deeperColor` `deeperMetres` down and past it, fast at first
    // and ever slower, so no line shows where it is whole. Read against
    // `color` as deepColor is, whole whatever `deepAmount` is, but none
    // without it. 0 metres, `deepColor` alone at any depth.
    glm::vec3 deeperColor = glm::vec3(1.0f);
    float deeperMetres = 0.0f;
    // Its strata: the thin layers the wind laid it in, shown where its marks
    // say it was cut, as a dune sliced open shows them. Each is told by its
    // height in the world and has a tone of its own, up to `strataAmount`
    // lighter or darker (0 none), `strataMetres` thick with thinner ones a
    // third as thick within them, and bent up to `strataBendMetres` up and
    // down over some metres. A cut's steep faces are ruled across by them
    // whole; where the cut is near level their edges are drawn
    // `strataLevelShare` as strongly, so its floor is lined as it crosses
    // them. Gone where one is thinner than a pixel, and none without marks.
    // Raster only.
    float strataAmount = 0.0f;
    float strataMetres = 0.02f;
    float strataBendMetres = 0.05f;
    float strataLevelShare = 0.4f;
    // The floor's relief (sands-engine.md E123): the bare floor under the
    // layer drawn with a height its MeshRenderer's metal-roughness map keeps
    // in blue (0 the bottom of a joint, 1 a stone's top, at the floor's
    // level; the floor has no metal, so its blue is free), at most
    // `floorReliefMetres` deep: the eye's ray marched down through it
    // (parallax occlusion), so a stone's edge hides its joint; the sun's ray
    // from where it met it, so the edge shades the joint, `floorReliefShadow`
    // of that shadow (0 to 1); and the fill taken by how deep it met it,
    // `floorReliefOcclusion` of it at a joint's bottom (0 to 1). Out to
    // `floorReliefReachMetres` from the camera, fading from three fifths of
    // that; past it the floor's normal map alone. Sooner where a pixel spans
    // more of the floor than a joint is wide, some six metres off at a
    // walker's eye: there a ray that stops at one of a joint's edges is in
    // one frame and gone in the next, so the joint is as dark as its mean
    // over the pixel, and the polish leaves it by its share (set_raster_debug's
    // floorHeldToPixel). None at 0. Raster only.
    float floorReliefMetres = 0.0f;
    float floorReliefReachMetres = 20.0f;
    float floorReliefShadow = 1.0f;
    float floorReliefOcclusion = 0.5f;
    // The floor's own light (E123 b): what the bare floor under the layer
    // takes of the scene's fill (`floorFill`, 1 the scene's own) and of its
    // sun (`floorSun`), so the floor may stand in a harder light than the
    // rest of the scene, its joints and the faces turned from the sun darker
    // and its lit bevels brighter, as a material is shown in a studio. The
    // layer's own sand and the road keep the scene's. Raster only.
    float floorFill = 1.0f;
    float floorSun = 1.0f;
    // The floor's variety (sands-engine.md E125), on the bare floor under the
    // layer, so a floor laid of one repeating image is not the same from
    // stone to stone or from place to place. The image is laid in stones,
    // `floorStones` of them across one of its tiles (0 none), with a smaller
    // stone at each one's corner out to `floorCornerStone` of a stone's width
    // (0 none). Each stone, told by where it lies in the world and so never
    // repeating: its tone lighter or darker and a little warmer or cooler by
    // up to `floorStoneTone`; and lower than its image has it by up to
    // `floorStoneSink` of the relief, most of them hardly and a few plainly.
    // `floorNewStones` of them (a share, 0 to 1) were laid later and are
    // paler by `floorNewStoneTone`. Over the world the floor is paler and
    // greyer or deeper in patches `floorPatchMetres` wide, by up to
    // `floorPatchTone`.
    float floorStones = 0.0f;
    float floorCornerStone = 0.0f;
    float floorStoneTone = 0.0f;
    float floorStoneSink = 0.0f;
    float floorNewStones = 0.0f;
    float floorNewStoneTone = 0.2f;
    float floorPatchMetres = 8.0f;
    float floorPatchTone = 0.0f;
    // Special stones (E125 c): the floor's image holds `floorSpecialKinds`
    // of them (0 none) side by side along one of its rows of stones, the
    // first at stone `floorSpecialColumn` of row `floorSpecialRow`, counted
    // from 0 in the image's coordinates, which run up from the picture's
    // bottom-left stone as it is laid. Each shows only where a stone is
    // picked, `floorSpecialStones` of them (a share, 0 to 1) by a hash of its
    // place, one of the kinds each; a stone the image has as a special one
    // and that is not picked is read from a plain stone three over and three
    // along. Its corner stones stay where they lie. Needs `floorStones`.
    float floorSpecialStones = 0.0f;
    float floorSpecialKinds = 0.0f;
    float floorSpecialColumn = 0.0f;
    float floorSpecialRow = 0.0f;
    // What the layer left on its floor (E125 b), in `floorLeftColor`: in
    // drifts `floorLeftMetres` wide it still lies in the floor's joints, in
    // about `floorLeftInJoints` of them (0 none, 1 all), up to
    // `floorLeftLevel` of the relief high, level and matte, so a joint
    // holding it is shallower and shades less; and `floorLeftDust` of it (0
    // none, 1 the colour itself) lies over the stones in drifts of its own,
    // thicker toward their edges. Needs the floor's relief map (its
    // metal-roughness map's blue); raster only.
    glm::vec3 floorLeftColor = glm::vec3(1.0f);
    float floorLeftInJoints = 0.0f;
    float floorLeftLevel = 0.6f;
    float floorLeftMetres = 3.0f;
    float floorLeftDust = 0.0f;
    // The floor's polish: the bare floor's stones swept clean and smooth, so
    // each one's top softly reflects the sky and the ground that stands round
    // (the world's cube), by Fresnel's share, more the flatter it is looked
    // at. `floorPolish` (0 none, 1 a sealed stone's whole share, up to 3) is
    // how much;
    // `floorPolishRoughness` how blurred, 0.05 near a mirror, 1 a wash of the
    // sky; `floorPolishVariety` (0 to 1) how far the stones differ in both and
    // lie tilted, so what is reflected breaks from stone to stone and the
    // floor is no glass. The joints, what the layer left in them and its dust
    // over the stones are matte. The sun and the lamps shine in it, softly.
    // `floorMirror` (0 to 1) is how much of what stands on the floor and
    // round it, as the picture holds it, is seen in it over the sky
    // (SceneRendererFloorMirror.cpp; the floor is taken level, at
    // `sidesFromMetres`). `floorSkyTint` (0 to 1) is how much of the sky's
    // colour the bare floor takes, reflected and as the fill on it, each at
    // its own brightness: at 1, as the scene has it, a brown floor under a
    // blue sky goes mauve in the shade and in its polish.
    // Needs the floor's relief map (its metal-roughness map's blue) and its
    // `floorStones`; raster only, and none of the polish where the player's
    // quality has no ground detail.
    float floorPolish = 0.0f;
    float floorPolishRoughness = 0.3f;
    float floorPolishVariety = 0.5f;
    float floorMirror = 1.0f;
    float floorSkyTint = 1.0f;
    // Dry (sands-engine.md E54): what keeps a smooth layer from reading as
    // clay or dough, raster, each none at its default:
    // - `grainRelief`: the layer is rough at the size of a pixel wherever it
    //   is seen from, near or far, as loose grains are and a paste is not:
    //   its normal tilted by a slope of up to about `grainRelief` (metres
    //   down a metre) in a roughness about `specklePixels` pixels across,
    //   whose lattice doubles as the ground a pixel spans does, one size
    //   fading into the next, so it is a tooth at every distance and none
    //   of it shimmers. Lit as the ripples are, its hollows with that much
    //   less of the fill light, so it shows in a shadow too; less as the
    //   sun sinks, so it keeps its share of the light it stands in; none
    //   where the ground is pressed, nor on a heightfield's fine ground read
    //   exactly where it stands steeper than 35 degrees (none by 45:
    //   sands-engine.md E58's E7b), where a tooth laid
    //   flat is drawn out down the face into a dark streak. Faded out
    //   between half of `speckleReachMetres` from the camera and all of it;
    //   0, everywhere.
    // - `speckle` (0 to 1): its colour up to that much darker or lighter in
    //   a tooth on the same lattices, with the same reach. Faint in the
    //   sun, where a tone curve leaves little room; it is the roughness
    //   that reads as grains.
    // - `rippleCrispness` (0 to 1): how far the ripples' crests are edges and
    //   not round: at 1 each side of a ripple steepens up to its crest and
    //   breaks there, the trough between them round, so the sun draws a line
    //   along every crest, as it does on wind ripples; at 0, E48's round,
    //   broad crests. The break is never sharper than a pixel.
    // - `markRelief`, `markReliefMetres`: a mark is fresh, loose sand, and
    //   loose sand lies in lumps: its normal is tilted by a slope of up to
    //   about `markRelief` (metres down a metre) in lumps about
    //   `markReliefMetres` across with finer ones on them, lit as its
    //   ripples are, faded out where a lump is under two pixels. 0, a mark
    //   as smooth as E19b's.
    float speckle = 0.0f;
    float specklePixels = 2.0f;
    float speckleReachMetres = 0.0f;
    float grainRelief = 0.0f;
    float rippleCrispness = 0.0f;
    float markRelief = 0.0f;
    float markReliefMetres = 0.05f;
    // A grain in the world (sands-engine.md E62c), raster, none at its
    // default: the layer laid with grains about `worldGrainMetres` across on
    // the ground itself, not the picture's pixels, each a low dome lit by its
    // own slope (up to `worldGrainRelief`, metres down a metre, less as the
    // sun sinks, as E54's grain), the hollows between them with less of the
    // fill light, and each of a tone of its own, `worldGrainVariety` (0 to 1)
    // of the way from the layer's colour to its kind's: most the layer's,
    // some duller and darker, a few reddish, a few brown, none paler, so a
    // grain never burns out where the sunlit layer is at the top of the
    // screen. Clumps four times as large lie under them, a soft mottle. Each
    // size is drawn as its mean where a grain spans under a pixel, so it
    // never shimmers and the layer far away is its mean tone; it lies flat
    // where the ground is pressed, and runs down a face where the layer
    // flows (E56), as E54's grain does.
    float worldGrainMetres = 0.0f;
    float worldGrainRelief = 0.0f;
    float worldGrainVariety = 0.0f;
    // Stones on the layer (sands-engine.md E64a), raster, none at its
    // default: dark specks lying on it, one at most in each square of the
    // ground `stoneSpacingMetres` a side (0, none), placed at random within
    // it, the largest `stoneMetres` across and most of them smaller, down to
    // a third of that, near-black, dark brown or dark grey whatever the
    // layer's colour; in patches, `stoneBare` (0 to 1) of the ground with
    // none and the rest thinning toward it. A speck is drawn by how much of
    // a pixel it covers, so one under a pixel fades as it shrinks and far
    // away there are none to see; none on a mark, which is fresh sand, and
    // they run down a face where the layer flows (E56).
    float stoneSpacingMetres = 0.0f;
    float stoneMetres = 0.004f;
    float stoneBare = 0.0f;
    // Pebbles on the layer (sands-engine.md E64b), raster, none at its
    // default: seven squares of the ground in ten, `pebbleSpacingMetres` a
    // side (0, none), hold a dark pebble, the longest `pebbleMetres` long
    // and the shortest half that, a third longer than wide and turned its
    // own way, standing out of the layer by a third of its width and lit as
    // a dome by its slopes, the layer round its foot with less of the fill
    // light and its shadow cast on the layer away from the sun, soft. Gone
    // under about two pixels; none on a mark nor where the layer flows.
    float pebbleSpacingMetres = 0.0f;
    float pebbleMetres = 0.015f;
    // Crumbs of the layer beside its edge (sands-engine.md E106), raster,
    // none at its default: on the bare ground within about two texels of
    // where the layer lies, by its smooth cover (E57), loose crumbs of it
    // in squares `crumbSpacingMetres` a side, at most `crumbAmount` (0 to
    // 1) of the squares holding one right at the edge and fewer farther
    // out, none past it; each round, `crumbMetres` across at the most and
    // a third of that at the least, standing out of the ground by three
    // tenths of its width, of the layer's colour a little lighter or
    // darker, lit as a dome with its shadow and the ground round its foot
    // with less of the fill light. Fading out under two and a half pixels
    // across and gone under one, so only near the camera; never where the
    // layer lies whole. `crumbReachMetres` (sands-engine.md E109; 0 unless
    // named, E106's two texels) strews them farther out, as far as this
    // from the edge: a square holds one by how near the edge is, as many as
    // at the edge within a quarter of the reach, then 0.56, 0.25 and 0.06
    // of them by each quarter farther, none past it, smaller the farther
    // out (0.6 of their size at the reach), in drifts half the reach across
    // (past the edge only in a drift, along it half as many between).
    float crumbSpacingMetres = 0.05f;
    float crumbMetres = 0.0f;
    float crumbAmount = 0.5f;
    float crumbReachMetres = 0.0f;
    // A road on the ground under the layer (sands-engine.md E81), raster, none at its
    // default: a straight band of old asphalt drawn on what the layer leaves
    // bare, in place of the ground's own material, so the layer lies on it
    // as it lies on the ground, its edge, lip and shade the same. It runs
    // through `roadPoint` (world x and z, metres) along `roadDegrees` (0
    // toward +z, 90 toward +x) without end, `roadHalfWidthMetres` to either
    // side of its middle (0, none), `roadColor` its asphalt and
    // `roadRoughness` its roughness. Its paint, `roadPaintColor`, is a solid
    // line `roadLineMetres` wide along each side, its middle
    // `roadEdgeInsetMetres` in from the edge, and a dashed one down the
    // middle, each dash `roadDashMetres` long and one every
    // `roadDashPeriodMetres`. `roadWear` (0 to 1) is how worn it is: the
    // paint chipped away in flakes, the asphalt paler in broad patches and
    // where the wheels ran, and the layer's dust left on it, in long thin
    // streaks down the layer's wind and along its two edges. `roadCracks`
    // (0 to 1) is how much of its length is cracked: winding cracks about
    // 3 m apart, each holding a line of the layer. A line under a pixel
    // wide is drawn by the share of the pixel it covers, the dashes as
    // their mean where one is under a pixel or two long, and the cracks
    // not at all where one is under a pixel. It is a surface and not a
    // picture (E81 c): its stones a centimetre across, its grit, lumps and
    // unevenness, its cracks' grooves 12 mm deep, its paint standing 6 mm
    // off it with a flake's rim where it is chipped, and its own edge
    // standing 4 cm off the ground are slopes in its normal, which the sun
    // lights and shades, the ground beside its edge in its shade.
    // `roadRelief` is how many times those slopes count (0, a flat picture;
    // 1, as built). `roadSkyTint` is how much of the sky's colour the road
    // keeps in the light the sky fills it with and in the shade's hue (1,
    // all of it, as any surface; 0, the fill's brightness in no colour):
    // grey asphalt under a low sun or a night sky is otherwise the sky's
    // blue, where a ground of the sand's colour is not.
    glm::vec3 roadColor = glm::vec3(0.17f, 0.19f, 0.2f);
    glm::vec3 roadPaintColor = glm::vec3(0.85f, 0.79f, 0.66f);
    float roadRoughness = 0.9f;
    float roadLineMetres = 0.15f;
    float roadEdgeInsetMetres = 0.3f;
    float roadDashMetres = 3.0f;
    float roadDashPeriodMetres = 12.0f;
    float roadWear = 0.5f;
    float roadCracks = 0.4f;
    float roadRelief = 1.0f;
    float roadSkyTint = 0.3f;
    // Dusted from afar (sands-engine.md E111; 0, none): from
    // `roadFarDustMetres` from the camera to twice that, the asphalt is drawn
    // `roadFarDust` (0 to 1) of the way toward `roadFarDustColor`, its dust's
    // colour, under its paint, as a road under fine dust reads paler and
    // warmer from afar, where its stones, grit and streaks are under a pixel,
    // than near, where they show. Lit as the asphalt is.
    float roadFarDustMetres = 0.0f;
    glm::vec3 roadFarDustColor = glm::vec3(0.37f, 0.31f, 0.28f);
    float roadFarDust = 0.0f;
    // Flowing (sands-engine.md E56), raster, none at its default. A layer's
    // grain is laid on the ground from above, so where the ground sinks, as
    // a bank of sand that slides does, the grain goes straight down with it
    // and is seen pressed down the face, where sand runs down it. Where the
    // game says the layer flows (GroundLayer::SetFlow), on ground steeper
    // than `flowFromDegrees` and whole from `flowWholeDegrees`, its grain
    // (its roughness, its speckle and its glints) runs down the slope
    // instead, the way the ground's broad shape falls (a heightfield's, by
    // its samples), at `flowSpeedMetres` a second along the ground, in two
    // turns `flowPeriodSeconds` long and half a period apart, each fading
    // into the other as it starts again, so it runs for ever and is never
    // smeared; with streaks along the way it runs, the layer's colour up to
    // about `flowStreak` darker or lighter in them, a few specks wide, as
    // sand pouring down a face draws them; and a mark's lumps smoothed
    // away. 0 metres a second, none.
    float flowSpeedMetres = 0.0f;
    float flowPeriodSeconds = 0.8f;
    float flowStreak = 0.0f;
    float flowFromDegrees = 18.0f;
    float flowWholeDegrees = 26.0f;
    // Round (sands-engine.md E57), raster, none at its default. A layer that
    // stands on level ground (E52) is cut where the ground drawn stands
    // above where it begins, and a heightfield draws its ground between the
    // middles of its detail's cells: where a game takes the layer away a
    // texel at a time, that cut follows the texels, a stair along every
    // slant and a hexagon round a lone one. It needs standsOnLevelGround.
    // - `lipMetres`: above 0, the layer's edge is read off its own texels
    //   near the camera, round: its cover between the sixteen texels round a
    //   point by a cubic B-spline, cut at half, so a stair of texels along a
    //   slant is a line and a corner is round; a texel that would lose, a
    //   lone bare one or a lone one of the layer, a round hole or a round
    //   spot about three quarters of a texel across; a texel blended from
    //   whole to bare by a game moves the edge with it. The renderer's copy
    //   of the texels has their stairs made slanted lines first
    //   (GroundLayerStraight), so a line cut at any slant is straight, and a
    //   heightfield's finest points under the edge are drawn to it, in the
    //   picture and in the sun's shadow alike (GroundLayerGlsl); TexelsOf
    //   and ReadTexels answer what the game wrote. Out to where a
    //   heightfield under it is drawn as fine as its detail, and while a
    //   texel is wider than a pixel; past that, E52's cut, on ground drawn
    //   coarser, whose rim is a line already (E49). Ground that stands
    //   higher than twice the layer's depth above where it begins is the
    //   layer whatever its texels say. Along that edge the layer has a lip
    //   this many metres wide: rounded down to the bare ground over it,
    //   steepest at its foot and `depthMetres` high, lit by that slope as
    //   its ripples are by theirs but no more than three tenths over the
    //   layer beside it, and with no sheen of its own, so no lip glows
    //   under a low sun; with the bare ground beside it in its shade
    //   (`edgeShade`, as far as the layer stands round it: all of it in a
    //   lone hole). 0, the edge as E52 cuts it.
    // - `lipShadow` (0 to 1): how much of the sun's light the bare ground
    //   loses in the lip's shadow, which reaches from the lip as far as a
    //   wall `depthMetres` high throws it under the sun, twice its height
    //   at the most, and is half as dark at its far end.
    // - `lipShade` (0 to 1, 1 unless named): how much of the sun's light
    //   the lip's own face turned from the sun loses at the most. At 1, all
    //   of it, a wall in its own shade; below it that face keeps the rest,
    //   as a bank a few centimetres high stands in the light the ground
    //   beside it throws back.
    // - `lipCrease` (0 to 1): how much of the fill light the lip's foot
    //   loses, less up it and none at its top.
    // - `lipSwell` (0 to 2): where the layer is no thicker than its depth
    //   near that edge, it is lit by its own shape, the smooth cover's, in
    //   place of the ground's, which between a heightfield's cells is drawn
    //   in facets that follow the cells: a surface that climbs `depthMetres`
    //   from bare to whole, this many times as steep; 0, level.
    float lipMetres = 0.0f;
    float lipShadow = 0.0f;
    float lipShade = 1.0f;
    float lipCrease = 0.0f;
    float lipSwell = 1.0f;
};

// A layer as a game lays it: its look, and its LAYOUT, what the game's own
// data decides and the Inspector never shows (ground-layer-component.md D2):
// the grid its texels are kept in, how much of it is resident, what lies past
// it, the wind its ripples lie across, how deep it is and where its sides
// begin, how deep a pressed mark goes, and where the road runs.
struct GroundLayerSpec : GroundLayerLook
{
    // The grid: chunks across X and Z, each `texelsPerChunkSide` texels a
    // side, a texel `texelMetres` across, the corner at the smallest X and Z
    // at (originX, originZ) in world metres. It does not move with the object.
    int chunksX = 1;
    int chunksZ = 1;
    int texelsPerChunkSide = 1;
    float texelMetres = 1.0f;
    float originX = 0.0f;
    float originZ = 0.0f;
    // How deep the layer is where it is whole, in metres: the slope its edge
    // is lit by.
    float depthMetres = 0.03f;
    // The ripples' wind: a direction on the ground, x and z (`rippleMetres`).
    glm::vec2 rippleWind = glm::vec2(1.0f, 0.0f);
    // How many Partial chunks keep their texels at once, here and on the GPU:
    // those nearest the camera. Every other one is drawn from its coverage.
    int residentChunks = 64;
    // A Partial chunk's coverage, cells a side: each cell the mean of the
    // texels it spans, all that is kept of a chunk that keeps no texels.
    int coverageTexelsPerChunkSide = 32;
    // What lies past the grid's edge, on all of the mesh beyond it: the layer
    // whole (Full), so the grid is the part of a wider layer that can be
    // taken away, or none of it (Bare), so the layer ends with the grid, its
    // edge lit as any other. Never Partial.
    GroundLayerChunkState beyond = GroundLayerChunkState::Bare;
    // The marks' grid (`markShade`): `markTexelsPerChunkSide` a side over
    // each chunk, none at 0, kept for the `residentMarkChunks` chunks nearest
    // the camera.
    int markTexelsPerChunkSide = 0;
    int residentMarkChunks = 16;
    // How deep a pressed mark of 127 is (`pressedMarkShade`).
    float pressedMarkMetres = 0.0f;
    // Whether its marks dry (WriteFreshMarks): the colour beneath and the
    // marks' shade are then drawn by how much of each is fresh, and none
    // where the game says none is. False, every mark is as fresh as it is
    // deep. It needs marks.
    bool hasFreshMarks = false;
    // How far the ground changed where a mark is whole, 255 (`deepColor`,
    // E119): a mark's value is that change in proportion, as far as 255
    // reaches. 0, the marks say nothing of it and nothing is drawn beneath.
    float markFullMetres = 0.0f;
    // The deepest a mark's depth tells (`deeperColor`, WriteMarkDepths,
    // DepthMark): anything under it is told as this deep. 0, the marks keep
    // no depth. It needs marks.
    float markDepthMetres = 0.0f;
    // Where a layer's sides begin (`coversSides`, `standsOnLevelGround`).
    float sidesFromMetres = 0.0f;
    // The road's line (`roadColor`): its half width (0, none), a point on it
    // and its way.
    float roadHalfWidthMetres = 0.0f;
    glm::vec2 roadPoint = glm::vec2(0.0f);
    float roadDegrees = 0.0f;
};

// A place a layer flows at (E56): a round spot on the ground in world metres,
// whole within two thirds of its radius and none at it, and how far it flows
// there, 0 to 1.
struct GroundLayerFlowSpot
{
    float x = 0.0f;
    float z = 0.0f;
    float radius = 1.0f;
    float amount = 1.0f;
};

// Texels of one chunk, counted from its corner, both ends included.
struct GroundLayerRectangle
{
    int minX = 0;
    int minZ = 0;
    int maxX = -1;
    int maxZ = -1;
};

// Lines on a ground layer's ground (sands-engine.md E55): a grid of square
// cells laid flat over the world's X and Z, apart from the layer's texels,
// each cell holding two bytes the game writes (GroundLayer::SetLineCell): how
// strongly its edges are drawn and how strongly it is filled, 0 none and 255
// whole. An edge is drawn as strongly as the stronger of the two cells it
// parts, so a cell outlined beside one that is not still has all four of its
// edges, and a corner's dot as strongly as the strongest of the four cells
// round it. They are painted by the object program on all of the object's
// ground, the layer and the bare ground alike, over every ripple and groove
// it draws, and lit as it is; on a face steeper than 53 degrees they fade
// out, gone at 70. Only the `GroundLayer::LineWindowCells` a side round the camera
// are drawn. Raster only.
struct GroundLinesSpec
{
    // The grid: cells across X and Z, each `cellMetres` a side, the corner
    // at the smallest X and Z at (originX, originZ) in world metres. No
    // cells, no lines.
    int cellsX = 0;
    int cellsZ = 0;
    float cellMetres = 1.0f;
    float originX = 0.0f;
    float originZ = 0.0f;
    // The lines: a "#RRGGBB"'s channels, 0 to 1, painted over the ground at
    // `opacity` (0 to 1) where a cell's byte is 255; `widthMetres` wide, and
    // never thinner on screen than `leastWidthPixels`, as much fainter as
    // they are drawn wider than their width, so far lines do not grow heavy.
    glm::vec3 color = glm::vec3(1.0f);
    float opacity = 1.0f;
    float widthMetres = 0.1f;
    float leastWidthPixels = 1.0f;
    // Dashed: dashes about `dashMetres` long with gaps about `gapMetres`
    // between, as many whole ones as fit an edge, laid out so that each edge
    // starts and ends with half a gap; solid with no gap. Where a dash and
    // its gap are under eight pixels the dashes fade into a fainter solid
    // line, where they would only flicker. With `roundDashes` each dash's
    // ends are round, half its width, within its length.
    float dashMetres = 1.0f;
    float gapMetres = 0.0f;
    bool roundDashes = false;
    // A round dot `dotMetres` across at each corner of a cell drawn, none at
    // 0, never smaller on screen than the line is wide.
    float dotMetres = 0.0f;
    // A cell's fill: this colour over the ground at up to `fillOpacity` (0
    // to 1) where the cell's fill byte is 255.
    glm::vec3 fillColor = glm::vec3(1.0f);
    float fillOpacity = 0.0f;
    // How much of their light is their own (0 to 1): at 1 a line is
    // `brightness` times as light as the line's colour on level ground in
    // the sun, whatever shades it or however the ground turns; at 0 it is
    // lit as the ground under it is, so a dark line is a shadow laid on it.
    float glow = 0.0f;
    float brightness = 1.0f;
    // How far from the camera they are drawn, faded out over the last
    // quarter of it, in metres along the ground; 0, as far as the window
    // reaches.
    float reachMetres = 0.0f;
    // How many metres their edges, their dashes' ends and their dots are
    // blurred over, besides half a pixel: 0 crisp. Blurred wider than half
    // their width, their middle is no longer whole either, as a soft shadow
    // laid under something standing over the ground is not.
    float softMetres = 0.0f;
};

// One outline on a ground layer's ground (sands-engine.md E114): the edge of
// a rectangle with round corners (a circle where the corner is as wide as
// both halves) about a place, drawn by the object program on the ground as it
// is drawn there, each pixel by its distance from the edge, so the line is
// one shape with no pieces: whole round every corner and over every ripple,
// and as wide on the picture near the camera as far from it. A dark edge
// beside the line parts it from light ground, and a light inside it fades
// toward the middle. What stands on the ground hides it, unless it is seen
// through. The game says it again whenever it moves, every frame if it likes:
// nothing is uploaded for it but these numbers. Raster only.
struct GroundOutlineSpec
{
    // Its middle in world metres and the way forward on the ground, a unit
    // along world X and Z; half its width across that way and half its length
    // along it, and its corners' radius, no more than the lesser half.
    float middleX = 0.0f;
    float middleZ = 0.0f;
    float forwardX = 0.0f;
    float forwardZ = -1.0f;
    float halfAcrossMetres = 0.5f;
    float halfAlongMetres = 0.5f;
    float cornerMetres = 0.0f;
    // How much of it is drawn, 0 (nothing) to 1.
    float opacity = 1.0f;
    // The line's and the light's colour, a "#RRGGBB"'s channels, 0 to 1, lit
    // by its own light whatever shades the ground: `brightness` times that
    // colour on level ground in the sun.
    glm::vec3 color = glm::vec3(1.0f);
    float brightness = 1.0f;
    // Widths on the picture, in points of a view 1,080 points high, so it
    // looks the same at every size of the picture: the line's, how far the
    // dark edge reaches to either side of it, and how far inward the light
    // does, though never farther than half of the lesser half.
    float linePoints = 2.0f;
    float edgePoints = 1.5f;
    float lightPoints = 14.0f;
    // What the dark edge multiplies the ground's light by where it is whole,
    // and how much of it and of the light is drawn, 0 to 1.
    glm::vec3 edgeColor = glm::vec3(0.1f, 0.05f, 0.03f);
    float edgeOpacity = 0.5f;
    float lightOpacity = 0.3f;
    // A side that works: the way, across (right positive) and along, a unit,
    // and how much brighter the line and the light are on the side facing
    // it, 0 none.
    float sideAcross = 0.0f;
    float sideAlong = 1.0f;
    float sideMore = 0.0f;
    // Seen through what stands on the ground: how much of the line is drawn
    // over it, 0 (none, it hides the line) to 1, where it stands
    // no farther than this in front of the ground along the view. There the
    // ground is taken as a plane: its height at the outline's middle and how
    // it climbs a metre along X and along Z.
    float throughOpacity = 0.0f;
    float throughMetres = 0.5f;
    float groundHeight = 0.0f;
    float groundClimbX = 0.0f;
    float groundClimbZ = 0.0f;
};

class GroundLayer
{
public:
    // GL 3.3's least array texture size: the most chunks that keep texels.
    static constexpr int MaximumResidentChunks = 256;
    // The largest chunk side, kept well inside every GL's texture size.
    static constexpr int MaximumTexelsPerChunkSide = 4096;
    // The largest side of the coverage of every chunk, which the renderer
    // keeps as one texture: chunks a side times their coverage's side.
    static constexpr int MaximumCoverageSide = 8192;

    // Why the spec cannot make a layer, or "" when it can.
    static std::string Problem(const GroundLayerSpec& spec);

    // Every chunk Full. The spec must have no Problem.
    explicit GroundLayer(const GroundLayerSpec& spec);

    const GroundLayerSpec& Spec() const { return spec; }
    // Its look replaced (ground-layer-component.md D5): its layout, texels,
    // marks, pressed marks, lines, wetness and flow kept, so the next frame
    // draws the ground as it was in the new look. False, nothing changed and
    // `outProblem` why, for a look its Problem refuses.
    bool SetLook(const GroundLayerLook& look, std::string& outProblem);
    // Counts the looks that changed how the renderer's copy of its texels is
    // made (a round edge's texels are sent straightened, E57): a copy made
    // at another is made again.
    unsigned long long CopyVersion() const { return copyVersion; }
    // Unique among the layers this process has made: what the renderer keeps
    // its GPU copy by.
    unsigned long long Id() const { return id; }
    int ChunkCount() const { return spec.chunksX * spec.chunksZ; }
    int TexelsPerChunk() const { return spec.texelsPerChunkSide * spec.texelsPerChunkSide; }
    int PartialChunkCount() const { return partialChunkCount; }
    // The Partial chunks chosen to keep texels, written yet or not.
    int ResidentChunkCount() const { return residentCount; }
    int CoverageCellCount() const { return spec.coverageTexelsPerChunkSide * spec.coverageTexelsPerChunkSide; }

    // Full for a chunk outside the grid.
    GroundLayerChunkState StateOf(int chunkIndex) const;
    // A Partial chunk's texels, row after row along +X, the rows along +Z,
    // when it keeps them: when it is one of the nearest and the game has
    // written it since it came near. Null for any other chunk.
    const std::uint8_t* TexelsOf(int chunkIndex) const;
    // A Partial chunk's coverage, row after row as its texels are, 0 to 255;
    // null for any other chunk.
    const std::uint8_t* CoverageOf(int chunkIndex) const;
    // A rectangle of the grid's texels whatever chunks it crosses, `width`
    // by `height` from the texel (minX, minZ), counted from the grid's
    // corner, copied into `out` row after row as they are drawn: a chunk's
    // own where it keeps them, 255 or 0 for a chunk that is Full or Bare,
    // its coverage's cell over each for a Partial one that keeps none, and
    // what lies beyond past the grid. For the renderer, which straightens
    // the edge of a layer with a lip across its chunks' edges (E57).
    void ReadTexels(int minX, int minZ, int width, int height, std::uint8_t* out) const;
    bool IsResident(int chunkIndex) const;

    // The chunk made Full or Bare, its texels let go. False for a chunk
    // outside the grid, or for Partial, which is WriteTexels's.
    bool SetChunkState(int chunkIndex, GroundLayerChunkState state);

    // The rectangle of `grid`, the chunk's whole grid in TexelsOf's order,
    // written into the chunk, which is Partial from then on. A chunk that was
    // not starts as it was, every texel whole (Full) or bare (Bare). Its
    // coverage is worked out from the grid, and its texels kept when it is
    // resident: all of the grid's, when it had none yet. False, and nothing
    // written, for a chunk outside the grid, a rectangle outside the chunk or
    // no grid.
    bool WriteTexels(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);

    // Chooses which Partial chunks keep their texels: the residentChunks
    // nearest this point of the world's X and Z (their centres'), where the
    // camera is. Every one, while there are no more. Chosen again only once
    // the point has moved half a chunk or a chunk became or stopped being
    // Partial. A chunk that stops being chosen lets its texels go; one that
    // is chosen waits for the game (TakeWantedChunks). The renderer calls
    // it every frame.
    void FocusOn(float x, float z);

    // Chunks chosen to keep texels, which the game writes again
    // (WriteTexels, any rectangle: the whole grid is read), each once: at
    // most `most`, nearest first, the rest left for the next call, so a game
    // can spread them over frames. Until it does, a chunk is drawn from its
    // coverage.
    std::vector<int> TakeWantedChunks(int most = MaximumResidentChunks);

    // What changed since the last call: each chunk once, with the rectangles
    // covering what changed in it, the whole chunk when its state did. Writes
    // within a coverage cell of each other are one rectangle; those farther
    // apart stay apart, up to MaximumChangeRectangles a chunk, so robots
    // sweeping one chunk at its two ends send two strips and not the field
    // between them. For the renderer, which draws the layer as StateOf and
    // TexelsOf now say.
    static constexpr int MaximumChangeRectangles = 8;
    struct Change
    {
        int chunkIndex = 0;
        std::vector<GroundLayerRectangle> rectangles;
    };
    std::vector<Change> TakeChanges();

    // The marks (E19b). Every chunk may keep them, Partial or not: the
    // residentMarkChunks nearest the camera are chosen with the texels'
    // chunks (FocusOn), each waiting for the game to write it whole or clear
    // it, and every other chunk is unmarked.
    bool HasMarks() const { return spec.markTexelsPerChunkSide > 0; }
    int MarksPerChunk() const { return spec.markTexelsPerChunkSide * spec.markTexelsPerChunkSide; }
    bool IsMarkResident(int chunkIndex) const;
    // A resident chunk's marks once the game has written them, row after row
    // as its texels are; null for any other chunk, and for one cleared.
    const std::uint8_t* MarksOf(int chunkIndex) const;
    // Chunks chosen to keep marks and not yet written or cleared, which the
    // game writes whole (WriteMarks) or clears (ClearMarks), each once: at
    // most `most`, nearest first, the rest left for the next call.
    std::vector<int> TakeWantedMarkChunks(int most = MaximumResidentChunks);
    // The rectangle of `grid`, the chunk's whole marks in MarksOf's order,
    // written into a resident chunk: all of the grid when the chunk has none
    // yet. False, and nothing written, for a chunk that is not resident, a
    // rectangle outside it or no grid.
    bool WriteMarks(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);
    // The resident chunk unmarked, holding no grid until it is written again.
    // False for a chunk that is not resident.
    bool ClearMarks(int chunkIndex);
    // How far from the camera every chunk keeps its marks for sure, whatever
    // way it looks, in metres: from where they were last chosen to the
    // nearest chunk that keeps none, less the half chunk the camera may have
    // moved since. The marks are faded out before it.
    float MarkReachMetres() const { return markReachMetres; }
    // What changed in the marks since the last call, as TakeChanges says it:
    // the whole chunk when it gained, lost or cleared its grid. A change of
    // its pressed marks is a change of its marks, which the renderer keeps
    // together.
    std::vector<Change> TakeMarkChanges();

    // The pressed marks (E19e), kept by the chunks that keep marks and let go
    // with them. A chunk the game never pressed holds no grid and is drawn
    // unpressed; one that came near again is pressed again by the game when
    // it writes its marks.
    bool HasPressedMarks() const { return HasMarks() && spec.pressedMarkMetres > 0.0f; }
    // A resident chunk's pressed marks once the game has written them, in
    // MarksOf's order; null for any other chunk, and for one cleared.
    const std::uint8_t* PressedMarksOf(int chunkIndex) const;
    // As WriteMarks, into the pressed marks: all of the grid when the chunk
    // has none yet. False, and nothing written, for a layer without them too.
    bool WritePressedMarks(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);
    // The resident chunk unpressed, holding no grid until it is written
    // again. False for a chunk that is not resident.
    bool ClearPressedMarks(int chunkIndex);

    // How much of each mark is fresh, kept by the chunks that keep marks and
    // let go with them (ClearMarks too): a byte each in a mark's own measure,
    // from 0 (dry) up to the mark itself. A chunk the game wrote none into is
    // dry.
    bool HasFreshMarks() const { return HasMarks() && spec.hasFreshMarks; }
    // A resident chunk's once the game has written them, in MarksOf's order;
    // null for any other chunk, and for one cleared.
    const std::uint8_t* FreshMarksOf(int chunkIndex) const;
    // As WriteMarks, into the fresh marks: all of the grid when the chunk has
    // none yet. False, and nothing written, for a layer without them too.
    bool WriteFreshMarks(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);
    // The resident chunk dry, holding no grid until it is written again.
    // False for a chunk that is not resident.
    bool ClearFreshMarks(int chunkIndex);

    // How deep each mark was dug, kept by the chunks that keep marks and let
    // go with them (ClearMarks too): a byte each, DepthMark's. A chunk the
    // game wrote none into is as shallow as it was made.
    bool HasMarkDepths() const { return HasMarks() && spec.markDepthMetres > 0.0f; }
    // The byte that says so many metres under the ground as made, of
    // `fullMetres` the most: finer near the surface, where the eye tells one
    // depth from the next, than at the bottom.
    static std::uint8_t DepthMark(float metres, float fullMetres)
    {
        const float left = 1.0f - std::clamp(metres / fullMetres, 0.0f, 1.0f);
        return static_cast<std::uint8_t>((1.0f - left * left) * 255.0f + 0.5f);
    }
    // A resident chunk's once the game has written them, in MarksOf's order;
    // null for any other chunk, and for one cleared.
    const std::uint8_t* MarkDepthsOf(int chunkIndex) const;
    // As WriteMarks, into the depths: all of the grid when the chunk has none
    // yet. False, and nothing written, for a layer without them too.
    bool WriteMarkDepths(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);

    // How wet the layer is (E45), drawn from the next frame on, written
    // whenever it changes: `wetnessShare` from 0 (dry, drawn as before) to 1
    // (wet all over), laid out by `dryingShare`: at 0 as drops falling on it,
    // a stain at a time that soaks in and grows, then the ground between
    // them; at 1 as it dries, its ripples' crests first and their troughs
    // last; between, a mix of the two. Wet all over, the two are one, so a
    // game that wets the layer by drops and dries it by its crests turns
    // `dryingShare` from 0 to 1 while it is wet all over, and nothing jumps.
    // Each is kept between 0 and 1, and one that is no number is taken as 0.
    void SetWetness(float wetnessShare, float dryingShare)
    {
        wetness = std::isfinite(wetnessShare) ? std::clamp(wetnessShare, 0.0f, 1.0f) : 0.0f;
        drying = std::isfinite(dryingShare) ? std::clamp(dryingShare, 0.0f, 1.0f) : 0.0f;
    }
    float Wetness() const { return wetness; }
    float Drying() const { return drying; }

    // How much of the spec's shade colour is drawn (E69), from 0 (none, the
    // layer in the shade as the scene's light leaves it) to 1 (the spec's
    // `shadeAmount`, as it is until this is called), drawn from the next
    // frame on and written whenever it changes: a shade colour made for the
    // day's sun is no colour for a moon's shadow, so a game with a night
    // turns it down through the dusk. Kept between 0 and 1, and one that is
    // no number is taken as 1.
    void SetShadeShare(float share) { shadeShare = std::isfinite(share) ? std::clamp(share, 0.0f, 1.0f) : 1.0f; }
    float ShadeShare() const { return shadeShare; }

    // How much of what the scarps take from the small ripples beside them
    // (the spec's `scarpRippleKeep`) is given back (E110), from 0 (none, as
    // until this is called) to 1 (all: the small set whole beside them),
    // drawn from the next frame on: a sun low over the sand shows its
    // ripples in full relief where a high one leaves them faint, so a game
    // with a day lifts it as its sun goes down. Kept between 0 and 1, and
    // one that is no number is taken as 0.
    void SetSmallRippleLift(float share)
    {
        smallRippleLift = std::isfinite(share) ? std::clamp(share, 0.0f, 1.0f) : 0.0f;
    }
    float SmallRippleLift() const { return smallRippleLift; }

    // The layer's colour by night (E71): `share` (0 to 1; 0, none, until
    // this is called) of the way, the layer is drawn in `color`'s hue at the
    // brightness it has, so its light and shade are as they were and only
    // its colour is the night's. A warm sand under a moon's blue light is a
    // mauve; this says what colour it is instead. A scene's lamps (E71) are
    // laid over it after, so under a lamp the layer is its own colour.
    // `brightness` (E108; 1, as it is lit, 0 to 4) is how bright it is drawn
    // in that hue against the brightness it has, so a bright sand can be
    // darker by night than the ground beside it, as the same share of the
    // way. Drawn from the next frame on, written whenever it changes.
    void SetNight(const glm::vec3& color, float share, float brightness = 1.0f)
    {
        nightColor = glm::clamp(color, glm::vec3(0.0f), glm::vec3(1.0f));
        nightShare = std::isfinite(share) ? std::clamp(share, 0.0f, 1.0f) : 0.0f;
        nightBrightness = std::isfinite(brightness) ? std::clamp(brightness, 0.0f, 4.0f) : 1.0f;
    }
    // The night's colour by a dune's form (none until this is called):
    // `toward` for what is turned to the night's light, the scene's sun then,
    // or stands out under the open sky, a crest; `away` for what is turned
    // from the light or lies low, a foot; each up to `amount` (0 to 1) of the
    // way from the night's own colour, which level ground keeps. A hue alone;
    // `lighter` and `darker` (0 to 1) are how much of each the two are, so
    // the light need be no stronger to tell a dune's shape; but where the
    // light reaches it the first is `lit` lighter instead (-1 to 1, less than
    // none darker), since it is lit there already. A face turned to
    // the light counts `byLight`, whole at `steepness` (its slope's sine), by
    // the dune's shape and not its ripples', and how far a point stands out
    // over what is `skyMetres` round it `bySky`, on a heightfield only. A game
    // whose sun is the moon by night brings the amount in as the moon rises:
    // the light comes from another side then. Drawn from the next frame on.
    struct NightForm
    {
        glm::vec3 toward = glm::vec3(1.0f);
        glm::vec3 away = glm::vec3(1.0f);
        float amount = 0.0f;
        float lighter = 0.0f;
        float lit = 0.0f;
        float darker = 0.0f;
        float byLight = 1.0f;
        float steepness = 0.5f;
        float bySky = 0.0f;
        float skyMetres = 30.0f;
    };
    void SetNightForm(const NightForm& form) { nightForm = form; }
    const NightForm& GetNightForm() const { return nightForm; }
    const glm::vec3& NightColor() const { return nightColor; }
    float NightShare() const { return nightShare; }
    float NightBrightness() const { return nightBrightness; }

    // The most places a layer is drawn flowing at once: those nearest the
    // camera, of all the game named.
    static constexpr int MaximumFlowSpots = 48;
    // Where the layer flows now (E56), drawn from the next frame on, and the
    // clock its grain runs down the slopes by, in seconds: the game's own,
    // so a game held still holds its flow still, and written every frame
    // anything flows. A spot that is no number, or reaches or flows nothing,
    // is left out, and a spot flows no more than whole. No spots, nothing
    // flows, whatever the clock says.
    void SetFlow(const std::vector<GroundLayerFlowSpot>& spots, double seconds);
    const std::vector<GroundLayerFlowSpot>& FlowSpots() const { return flowSpots; }
    double FlowSeconds() const { return flowSeconds; }

    // The lines (E55). The cells a side round the camera that are drawn,
    // which the object program is handed as numbers, every texture unit it
    // has being taken; and the most cells a side a grid of them has.
    static constexpr int LineWindowCells = 16;
    static constexpr int MaximumLineCellsPerSide = 1024;
    // Why the spec cannot draw lines, or "" when it can.
    static std::string LinesProblem(const GroundLinesSpec& lines);
    // The lines drawn from the next frame on as `lines` says. Their cells
    // are kept when the grid is the same as before (its cells, their size
    // and its corner) and none drawn otherwise. False, and nothing changed,
    // for a spec with a LinesProblem.
    bool SetLines(const GroundLinesSpec& lines);
    // No lines.
    void ClearLines();
    bool HasLines() const { return lineSpec.cellsX > 0 && lineSpec.cellsZ > 0; }
    const GroundLinesSpec& Lines() const { return lineSpec; }
    // A cell's edges drawn `outline` strongly and the cell filled `fill`
    // strongly, 0 none and 255 whole. False for a cell outside the grid.
    bool SetLineCell(int cellX, int cellZ, std::uint8_t outline, std::uint8_t fill);
    // Every cell none.
    void ClearLineCells();
    // A cell's two bytes, its outline's in the low byte and its fill's in
    // the high one; 0 outside the grid.
    std::uint16_t LineCellAt(int cellX, int cellZ) const;

    // Why the spec cannot draw an outline (E114), or "" when it can.
    static std::string OutlineProblem(const GroundOutlineSpec& outline);
    // The outline drawn from the next frame on, in place of the one before.
    // False, and nothing changed, for a spec with an OutlineProblem. A frame
    // draws one: the first of its layers' that has any.
    bool SetOutline(const GroundOutlineSpec& outline);
    // No outline.
    void ClearOutline() { hasOutline = false; }
    bool HasOutline() const { return hasOutline; }
    const GroundOutlineSpec& Outline() const { return outlineSpec; }

private:
    void NoteChange(int chunkIndex, const GroundLayerRectangle& rectangle);
    GroundLayerRectangle WholeChunk() const;
    // The cells of a chunk's coverage the rectangle reaches, worked out
    // again from the chunk's whole grid.
    void MeasureCoverage(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);
    void LetGo(int chunkIndex);
    // Hands an empty grid a spare one's room, while there is one.
    void TakeSpareGrid(std::vector<std::uint8_t>& texels);

    GroundLayerSpec spec;
    unsigned long long id = 0;
    unsigned long long copyVersion = 0;
    std::vector<GroundLayerChunkState> states;
    // A Partial chunk's texels when it keeps them, and its coverage; empty
    // for any other. A chunk that lets its texels go keeps its grid spare
    // for the next to take, as the layer made one for each chunk that may
    // keep texels (E19c), like the marks' below.
    std::vector<std::vector<std::uint8_t>> grids;
    std::vector<std::vector<std::uint8_t>> spareGrids;
    std::vector<std::vector<std::uint8_t>> coverages;
    int partialChunkCount = 0;
    // Which Partial chunks keep texels, and how many; which wait for the
    // game, in the order they were chosen.
    std::vector<bool> isResident;
    int residentCount = 0;
    std::vector<int> wantedChunks;
    // Where the nearest were last chosen from, and whether the Partial
    // chunks changed since.
    float chosenX = 0.0f;
    float chosenZ = 0.0f;
    bool isChoiceStale = true;
    // What changed since TakeChanges: a chunk's rectangles, none when it did
    // not, and the chunks that have some, in the order they first changed.
    std::vector<std::vector<GroundLayerRectangle>> changedRectangles;
    std::vector<int> changedChunks;

    // The marks: a resident chunk's grid once written, which chunks are
    // chosen, which wait for the game, where they were chosen from and how
    // far they reach, and what changed since TakeMarkChanges.
    void ChooseMarkChunks(float x, float z);
    void NoteMarkChange(int chunkIndex, const GroundLayerRectangle& rectangle);
    GroundLayerRectangle WholeMarkChunk() const;
    // A chunk's marks, pressed, fresh and depths, let go of, their grids kept for the
    // next chunk to take, as the layer made one for each chunk that may keep
    // marks: a grid made anew costs its first touch of every page, a few
    // milliseconds a chunk.
    void LetGoOfMarks(int chunkIndex);
    void LetGoOfMarkGrid(std::vector<std::uint8_t>& grid, std::vector<std::vector<std::uint8_t>>& spares);
    // The rectangle of `grid` written into one of a resident chunk's grids,
    // its marks', its pressed, its fresh or its depths', a spare's room taken for one it has
    // none in yet, which takes all of `grid`.
    bool WriteMarkGrid(std::vector<std::vector<std::uint8_t>>& grids, std::vector<std::vector<std::uint8_t>>& spares,
                       int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid);
    std::vector<std::vector<std::uint8_t>> markGrids;
    std::vector<std::vector<std::uint8_t>> spareMarkGrids;
    std::vector<std::vector<std::uint8_t>> pressedGrids;
    std::vector<std::vector<std::uint8_t>> sparePressedGrids;
    std::vector<std::vector<std::uint8_t>> freshGrids;
    std::vector<std::vector<std::uint8_t>> spareFreshGrids;
    std::vector<std::vector<std::uint8_t>> depthGrids;
    std::vector<std::vector<std::uint8_t>> spareDepthGrids;
    std::vector<bool> isMarkResident;
    std::vector<int> wantedMarkChunks;
    float markChosenX = 0.0f;
    float markChosenZ = 0.0f;
    bool isMarkChoiceStale = true;
    float markReachMetres = 0.0f;
    std::vector<std::vector<GroundLayerRectangle>> changedMarkRectangles;
    std::vector<int> changedMarkChunks;

    // How wet it is, and how far that is laid out as drying (E45).
    float wetness = 0.0f;
    float drying = 0.0f;

    // How much of the spec's shade colour is drawn (E69).
    float shadeShare = 1.0f;

    // How much of the small ripples' strength by the scarps is given back
    // (E110).
    float smallRippleLift = 0.0f;

    // Its colour by night, and how far it is drawn in it (E71), and how
    // bright (E108).
    glm::vec3 nightColor = glm::vec3(1.0f);
    float nightShare = 0.0f;
    float nightBrightness = 1.0f;
    // And by a dune's form.
    NightForm nightForm;

    // Where it flows, and its grain's clock (E56).
    std::vector<GroundLayerFlowSpot> flowSpots;
    double flowSeconds = 0.0;

    // The lines (E55) and their cells, row after row along +X, the rows
    // along +Z, as LineCellAt says them.
    GroundLinesSpec lineSpec;
    std::vector<std::uint16_t> lineCells;

    // The outline (E114), drawn while there is one.
    GroundOutlineSpec outlineSpec;
    bool hasOutline = false;
};
