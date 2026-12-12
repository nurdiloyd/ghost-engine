#pragma once

#include <cstdint>

// A ground layer's texels straightened for its round edge (GroundLayer.h's
// lipMetres, sands-engine.md E57). A game that takes a layer away a texel at
// a time leaves its edge a stair wherever it runs at a slant: so many texels
// along, one across, so many along again. Read smoothly, a stair of one
// texel a step is a line, but a longer one is a wave, a bend at every step.
// Here each run of a stair is made the slanted line it stands for, as
// morphological antialiasing does it for a picture's pixels (Reshetov,
// "Morphological Antialiasing", 2009): where a run of the edge ends in a
// step of one texel, the line through it stands half a texel off the edge
// there, toward the step, and comes back to the edge half way along the run
// (MostRamp texels along at the most); the texels the line cuts through are
// given the share of them that lies beyond it. A whole texel and a bare one
// across an edge are all it reads: a texel between the two is a share of the
// layer already, and is left as it is, as is a corner, a run that ends in
// no step, and a lone texel. Optimised in every build: by the engine's
// CMakeLists, as a ground layer's mark pairs are, and under cl.exe, which
// that list cannot reach, by the pragmas round its own functions (E58).
namespace GroundLayerStraight
{
    // The most texels along a run a step's line takes to come back to the
    // edge: a stair of longer runs is level in their middles.
    constexpr int MostRamp = 8;
    // How far from a texel what it is straightened to is read, along a row
    // or a column: a run is followed twice the ramp either way, and its end
    // and the rows beside it one further.
    constexpr int Reach = 2 * MostRamp + 2;

    // `texels` is a grid `width` by `height`, row after row along +X. Its
    // rectangle from (minX, minZ) to (maxX, maxZ), both included and at
    // least Reach from each side of the grid, is written into `out`
    // straightened, row after row.
    void Straighten(const std::uint8_t* texels, int width, int height, int minX, int minZ, int maxX, int maxZ,
                    std::uint8_t* out);
}
