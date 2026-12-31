#pragma once

#include "Contexts/Game/Heightfield.h"

#include <cstdint>

// A heightfield's detail as a renderer sends it and bounds it (Heightfield.h,
// sands-engine.md E19a, E22): the texels a rectangle of a chunk is baked
// into, and the heights a chunk lies between, kept a block at a time so a
// change measures only the blocks it touched (E82). A game that changes its
// ground every tick near the camera (Sands' sand sliding into a cut) hands
// over a hundred thousand samples a frame, so this is optimised in every
// build: by the engine's CMakeLists, as a ground layer's straightened texels
// are, and under cl.exe, which that list cannot reach, by the pragmas round
// its own functions (E58).
namespace HeightfieldDetailTexels
{
    // The samples a block has a side, and the blocks a chunk of `side`
    // samples has a side, the last one short where the side is no multiple.
    constexpr int BlockSamples = 32;
    constexpr int BlocksASide(int side)
    {
        return (side + BlockSamples - 1) / BlockSamples;
    }

    // A detail sample's value by its place across the heightfield, in the
    // detail's units over the heightfield's lowest, as
    // Heightfield::DetailValue reads it: its chunk's over its base where the
    // chunk keeps detail (E86), the samples' at the sample's middle where it
    // keeps none, and the nearest one's past the heightfield's sides.
    float ValueAt(const Heightfield& heightfield, int placeX, int placeZ);

    // The same with the heightfield's rise under it (HeightfieldRiseLine.h):
    // the top of the ground there, which is what is read between samples.
    float TopAt(const Heightfield& heightfield, int placeX, int placeZ);

    // The rectangle of a chunk's detail (both ends included, inside the
    // chunk) as its texels, row after row along +X, four 16-bit numbers a
    // sample: its top over the chunk's base (its height with the rise under
    // it); its rise over a cell east
    // and south, half the difference of its two neighbours either way (the
    // chunk across the edge's where a neighbour lies there, by TopAt,
    // whatever that chunk's base), about 32768; and its height alone, over the
    // base, which says where the ground is thin. Nothing is written
    // for a chunk that keeps no detail.
    void Bake(const Heightfield& heightfield, int chunkIndex, const HeightfieldRectangle& rectangle, std::uint16_t* out);

    // The least and the most of every block the rectangle touches, read
    // from `detail` (a chunk's, `side` samples a side) and written into
    // `bounds`: two numbers a block, least then most, the blocks row after
    // row along +X, BlocksASide(side) a side; over the chunk's base, as the
    // samples are.
    void MeasureBlocks(const std::uint16_t* detail, int side, const HeightfieldRectangle& rectangle,
                       std::uint16_t* bounds);

    // The least and the most over `blockCount` blocks of `bounds`.
    void Bounds(const std::uint16_t* bounds, int blockCount, std::uint16_t& outLeast, std::uint16_t& outMost);
}
