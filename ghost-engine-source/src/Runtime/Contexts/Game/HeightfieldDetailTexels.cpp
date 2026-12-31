#include "Contexts/Game/HeightfieldDetailTexels.h"

#include "Contexts/Game/HeightfieldRiseLine.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// This file is optimised in every build: a game whose ground changes every
// tick near the camera has a hundred thousand detail samples baked a frame
// (sands-engine.md E82). The other compilers take -O2 for it from the list
// in ghost-engine-source/CMakeLists.txt. cl.exe cannot be told so there: a
// Debug tree's flags hold /RTC1, beside which it refuses /O2 (D8016), and
// under which `#pragma optimize` alone does nothing. So the run-time checks
// are turned off for the functions between these lines and the pair at the
// foot of the file, and then they are optimised. A Debug build inlines
// nothing (/Ob0): no loop here that runs a sample at a time calls a
// function, but for a sample on its chunk's edge.
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma runtime_checks("", off)
#pragma optimize("gt", on)
#endif

namespace
{
    // A rise as a texel holds it: rounded, about 32768.
    std::uint16_t EncodeRise(float rise)
    {
        return static_cast<std::uint16_t>(std::clamp(std::lround(rise) + 32768L, 0L, 65535L));
    }

    // A sample of a chunk or, past the chunk's sides, the one across its
    // edge, over the chunk's own base (E86): a rise is a difference, which
    // no base changes, but the chunk across may count from another.
    float ValueNear(const Heightfield& heightfield, const std::uint16_t* detail, std::int32_t base, int side,
                    int chunkX, int chunkZ, int localX, int localZ)
    {
        if (localX >= 0 && localZ >= 0 && localX < side && localZ < side)
        {
            return static_cast<float>(detail[static_cast<std::size_t>(localZ) * static_cast<std::size_t>(side) +
                                             static_cast<std::size_t>(localX)]);
        }
        return HeightfieldDetailTexels::ValueAt(heightfield, chunkX * side + localX, chunkZ * side + localZ) -
               static_cast<float>(base);
    }

    // The top of the ground at a detail sample, by its place across the
    // heightfield, on the rise whose line is given.
    float TopOn(const Heightfield& heightfield, const HeightfieldRiseLine& line, int placeX, int placeZ)
    {
        const HeightfieldSpec& spec = heightfield.Spec();
        const int side = spec.detailChunkSamples;
        placeX = std::clamp(placeX, 0, heightfield.DetailChunksX() * side - 1);
        placeZ = std::clamp(placeZ, 0, heightfield.DetailChunksZ() * side - 1);
        const float x = spec.originX + (static_cast<float>(placeX) + 0.5f) * spec.detailSampleMetres;
        const float z = spec.originZ + (static_cast<float>(placeZ) + 0.5f) * spec.detailSampleMetres;
        // Off the rise by as far as the samples are read, it is the height.
        const float value = HeightfieldDetailTexels::ValueAt(heightfield, placeX, placeZ);
        if (!line.IsAny() || line.InsideAt(x, z) < -3.0f * spec.sampleMetres)
        {
            return value;
        }
        if (heightfield.DetailOf((placeZ / side) * heightfield.DetailChunksX() + placeX / side) == nullptr)
        {
            return heightfield.SampleToDetail() * heightfield.SamplesTopAt(x, z);
        }
        const float metresAUnit = Heightfield::DetailRangeOf(spec) / 65535.0f;
        return value + line.Lift(x, z, line.MeanOver(x, z, spec.detailSampleMetres), spec.detailSampleMetres,
                                 value * metresAUnit) /
                           metresAUnit;
    }
}

float HeightfieldDetailTexels::ValueAt(const Heightfield& heightfield, int placeX, int placeZ)
{
    const HeightfieldSpec& spec = heightfield.Spec();
    const int side = spec.detailChunkSamples;
    placeX = std::clamp(placeX, 0, heightfield.DetailChunksX() * side - 1);
    placeZ = std::clamp(placeZ, 0, heightfield.DetailChunksZ() * side - 1);
    const int chunkIndex = (placeZ / side) * heightfield.DetailChunksX() + placeX / side;
    const std::uint16_t* grid = heightfield.DetailOf(chunkIndex);
    if (grid != nullptr)
    {
        return static_cast<float>(heightfield.DetailBaseOf(chunkIndex) +
                                  grid[static_cast<std::size_t>(placeZ % side) * static_cast<std::size_t>(side) +
                                       static_cast<std::size_t>(placeX % side)]);
    }
    const float scale = spec.detailSampleMetres / spec.sampleMetres;
    float across = std::clamp((static_cast<float>(placeX) + 0.5f) * scale, 0.0f, static_cast<float>(spec.samplesX - 1));
    float along = std::clamp((static_cast<float>(placeZ) + 0.5f) * scale, 0.0f, static_cast<float>(spec.samplesZ - 1));
    int left = std::min(static_cast<int>(across), spec.samplesX - 2);
    int near = std::min(static_cast<int>(along), spec.samplesZ - 2);
    float acrossWeight = across - static_cast<float>(left);
    float alongWeight = along - static_cast<float>(near);
    const std::uint16_t* samples = heightfield.Samples().data();
    const std::uint16_t* nearLine = samples + static_cast<std::size_t>(near) * static_cast<std::size_t>(spec.samplesX);
    const std::uint16_t* farLine = nearLine + static_cast<std::size_t>(spec.samplesX);
    float nearRow = static_cast<float>(nearLine[left]) * (1.0f - acrossWeight) +
                    static_cast<float>(nearLine[left + 1]) * acrossWeight;
    float farRow = static_cast<float>(farLine[left]) * (1.0f - acrossWeight) +
                   static_cast<float>(farLine[left + 1]) * acrossWeight;
    return heightfield.SampleToDetail() * (nearRow * (1.0f - alongWeight) + farRow * alongWeight);
}

void HeightfieldDetailTexels::Bake(const Heightfield& heightfield, int chunkIndex, const HeightfieldRectangle& rectangle,
                                   std::uint16_t* out)
{
    const std::uint16_t* detail = heightfield.DetailOf(chunkIndex);
    if (detail == nullptr || out == nullptr)
    {
        return;
    }
    const int side = heightfield.Spec().detailChunkSamples;
    const std::int32_t base = heightfield.DetailBaseOf(chunkIndex);
    const int chunkX = chunkIndex % heightfield.DetailChunksX();
    const int chunkZ = chunkIndex / heightfield.DetailChunksX();
    const std::size_t width = static_cast<std::size_t>(rectangle.maxX - rectangle.minX + 1);
    for (int localZ = rectangle.minZ; localZ <= rectangle.maxZ; ++localZ)
    {
        const std::uint16_t* here = detail + static_cast<std::size_t>(localZ) * static_cast<std::size_t>(side);
        std::uint16_t* texel = out + static_cast<std::size_t>(localZ - rectangle.minZ) * width * 4;
        const bool isRowWithin = localZ > 0 && localZ < side - 1;
        for (int localX = rectangle.minX; localX <= rectangle.maxX; ++localX, texel += 4)
        {
            texel[0] = here[localX];
            texel[3] = here[localX];
            if (isRowWithin && localX > 0 && localX < side - 1)
            {
                // Its four neighbours are the chunk's own: whole numbers,
                // so half their difference is rounded as a whole number is,
                // a half away from nothing, which is what EncodeRise does
                // with the same two as floats.
                const int east = static_cast<int>(here[localX + 1]) - static_cast<int>(here[localX - 1]);
                const int south = static_cast<int>(here[localX + side]) - static_cast<int>(here[localX - side]);
                const int eastRise = ((east >= 0) ? ((east + 1) >> 1) : -((1 - east) >> 1)) + 32768;
                const int southRise = ((south >= 0) ? ((south + 1) >> 1) : -((1 - south) >> 1)) + 32768;
                texel[1] = static_cast<std::uint16_t>((eastRise > 65535) ? 65535 : eastRise);
                texel[2] = static_cast<std::uint16_t>((southRise > 65535) ? 65535 : southRise);
                continue;
            }
            // On the chunk's edge: a neighbour is the chunk's across it, or
            // the samples' where that chunk keeps no detail.
            texel[1] =
                EncodeRise(0.5f * (ValueNear(heightfield, detail, base, side, chunkX, chunkZ, localX + 1, localZ) -
                                   ValueNear(heightfield, detail, base, side, chunkX, chunkZ, localX - 1, localZ)));
            texel[2] =
                EncodeRise(0.5f * (ValueNear(heightfield, detail, base, side, chunkX, chunkZ, localX, localZ + 1) -
                                   ValueNear(heightfield, detail, base, side, chunkX, chunkZ, localX, localZ - 1)));
        }
    }

    // On the heightfield's rise, and beside it, the tops in place of the
    // heights, and the rises between them. Few rectangles lie there: asked
    // first by how far the rectangle's middle is from it.
    const HeightfieldSpec& spec = heightfield.Spec();
    const HeightfieldRiseLine line(spec);
    const float metres = spec.detailSampleMetres;
    const int firstX = chunkX * side + rectangle.minX;
    const int firstZ = chunkZ * side + rectangle.minZ;
    const int depth = rectangle.maxZ - rectangle.minZ + 1;
    const float halfX = 0.5f * static_cast<float>(width) * metres;
    const float halfZ = 0.5f * static_cast<float>(depth) * metres;
    if (!line.IsAny() || line.InsideAt(spec.originX + static_cast<float>(firstX) * metres + halfX,
                                       spec.originZ + static_cast<float>(firstZ) * metres + halfZ) <
                             -(halfX + halfZ + 2.0f * metres))
    {
        return;
    }
    // Grown by one, for the rises.
    const std::size_t grownWidth = width + 2;
    std::vector<float> tops(grownWidth * static_cast<std::size_t>(depth + 2));
    for (int row = 0; row < depth + 2; ++row)
    {
        for (std::size_t column = 0; column < grownWidth; ++column)
        {
            tops[static_cast<std::size_t>(row) * grownWidth + column] =
                TopOn(heightfield, line, firstX - 1 + static_cast<int>(column), firstZ - 1 + row) - static_cast<float>(base);
        }
    }
    for (int row = 0; row < depth; ++row)
    {
        const float* top = tops.data() + static_cast<std::size_t>(row + 1) * grownWidth + 1;
        std::uint16_t* texel = out + static_cast<std::size_t>(row) * width * 4;
        for (std::size_t column = 0; column < width; ++column, ++top, texel += 4)
        {
            texel[0] = static_cast<std::uint16_t>(std::clamp(*top + 0.5f, 0.0f, 65535.0f));
            texel[1] = EncodeRise(0.5f * (top[1] - *(top - 1)));
            texel[2] = EncodeRise(0.5f * (top[grownWidth] - *(top - static_cast<std::ptrdiff_t>(grownWidth))));
        }
    }
}

float HeightfieldDetailTexels::TopAt(const Heightfield& heightfield, int placeX, int placeZ)
{
    return TopOn(heightfield, HeightfieldRiseLine(heightfield.Spec()), placeX, placeZ);
}

void HeightfieldDetailTexels::MeasureBlocks(const std::uint16_t* detail, int side, const HeightfieldRectangle& rectangle,
                                            std::uint16_t* bounds)
{
    if (detail == nullptr || bounds == nullptr || side <= 0)
    {
        return;
    }
    const int blocks = BlocksASide(side);
    const int firstBlockX = std::max(rectangle.minX, 0) / BlockSamples;
    const int firstBlockZ = std::max(rectangle.minZ, 0) / BlockSamples;
    const int lastBlockX = std::min(rectangle.maxX, side - 1) / BlockSamples;
    const int lastBlockZ = std::min(rectangle.maxZ, side - 1) / BlockSamples;
    for (int blockZ = firstBlockZ; blockZ <= lastBlockZ; ++blockZ)
    {
        const int endZ = std::min((blockZ + 1) * BlockSamples, side);
        for (int blockX = firstBlockX; blockX <= lastBlockX; ++blockX)
        {
            const int endX = std::min((blockX + 1) * BlockSamples, side);
            std::uint16_t least = 65535;
            std::uint16_t most = 0;
            for (int row = blockZ * BlockSamples; row < endZ; ++row)
            {
                const std::uint16_t* line = detail + static_cast<std::size_t>(row) * static_cast<std::size_t>(side);
                for (int column = blockX * BlockSamples; column < endX; ++column)
                {
                    const std::uint16_t value = line[column];
                    least = (value < least) ? value : least;
                    most = (value > most) ? value : most;
                }
            }
            std::uint16_t* block = bounds + 2 * (static_cast<std::size_t>(blockZ) * static_cast<std::size_t>(blocks) +
                                                 static_cast<std::size_t>(blockX));
            block[0] = least;
            block[1] = most;
        }
    }
}

void HeightfieldDetailTexels::Bounds(const std::uint16_t* bounds, int blockCount, std::uint16_t& outLeast,
                                     std::uint16_t& outMost)
{
    std::uint16_t least = 65535;
    std::uint16_t most = 0;
    for (int block = 0; block < blockCount; ++block)
    {
        const std::uint16_t blockLeast = bounds[2 * static_cast<std::size_t>(block)];
        const std::uint16_t blockMost = bounds[2 * static_cast<std::size_t>(block) + 1];
        least = (blockLeast < least) ? blockLeast : least;
        most = (blockMost > most) ? blockMost : most;
    }
    outLeast = least;
    outMost = most;
}

// The compiler's own settings again, for whatever is compiled after this
// file's functions.
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma optimize("", on)
#pragma runtime_checks("", restore)
#endif
