#include "Contexts/Game/Heightfield.h"

#include "Contexts/Game/HeightfieldDetailTexels.h"
#include "Contexts/Game/HeightfieldRiseLine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace
{
    // Counts up across every heightfield made, so no id is used twice.
    unsigned long long nextHeightfieldId = 1;

    // A ray is walked half a sample at a time, then the crossing is halved
    // this many times: a click lands within a millimetre of the ground.
    constexpr int kRayRefinements = 12;

    HeightfieldRectangle Joined(const HeightfieldRectangle& first, const HeightfieldRectangle& second)
    {
        HeightfieldRectangle both;
        both.minX = std::min(first.minX, second.minX);
        both.minZ = std::min(first.minZ, second.minZ);
        both.maxX = std::max(first.maxX, second.maxX);
        both.maxZ = std::max(first.maxZ, second.maxZ);
        return both;
    }

    long long AreaOf(const HeightfieldRectangle& measured)
    {
        return static_cast<long long>(measured.maxX - measured.minX + 1) *
               static_cast<long long>(measured.maxZ - measured.minZ + 1);
    }

    // A rectangle added to a list: it takes in every rectangle it touches or
    // comes within `margin` of, again for what it has grown to, until none
    // is that near; past `most` it joins the one it grows least. So writes
    // near each other send one rectangle, and writes far apart send each
    // their own rather than everything between them.
    void AddRectangle(std::vector<HeightfieldRectangle>& rectangles, const HeightfieldRectangle& added, int margin,
                      int most)
    {
        auto isNear = [margin](const HeightfieldRectangle& first, const HeightfieldRectangle& second)
        {
            return first.minX - margin <= second.maxX && second.minX - margin <= first.maxX &&
                   first.minZ - margin <= second.maxZ && second.minZ - margin <= first.maxZ;
        };
        HeightfieldRectangle grown = added;
        bool isTakingIn = true;
        while (isTakingIn)
        {
            isTakingIn = false;
            for (std::size_t index = 0; index < rectangles.size(); index++)
            {
                if (isNear(rectangles[index], grown))
                {
                    grown = Joined(rectangles[index], grown);
                    rectangles[index] = rectangles.back();
                    rectangles.pop_back();
                    isTakingIn = true;
                    break;
                }
            }
        }
        if (static_cast<int>(rectangles.size()) < most)
        {
            rectangles.push_back(grown);
            return;
        }
        std::size_t least = 0;
        long long leastGrowth = -1;
        for (std::size_t index = 0; index < rectangles.size(); index++)
        {
            long long growth = AreaOf(Joined(rectangles[index], grown)) - AreaOf(rectangles[index]);
            if (leastGrowth < 0 || growth < leastGrowth)
            {
                least = index;
                leastGrowth = growth;
            }
        }
        rectangles[least] = Joined(rectangles[least], grown);
    }

    // The most rectangles a detail chunk's changes keep apart.
    constexpr int kMostDetailRectangles = 8;
}

std::string Heightfield::Problem(const HeightfieldSpec& spec)
{
    if (spec.samplesX < 2 || spec.samplesZ < 2 || spec.samplesX > MaximumSamplesSide ||
        spec.samplesZ > MaximumSamplesSide)
    {
        return "its samples a side must be 2 to " + std::to_string(MaximumSamplesSide) + ".";
    }
    if (!std::isfinite(spec.sampleMetres) || spec.sampleMetres <= 0.0f)
    {
        return "its sampleMetres must be more than 0.";
    }
    if (!std::isfinite(spec.range) || spec.range <= 0.0f)
    {
        return "its range must be more than 0.";
    }
    if (!std::isfinite(spec.lowest) || !std::isfinite(spec.originX) || !std::isfinite(spec.originZ))
    {
        return "its lowest and origin must be numbers.";
    }
    if (spec.detailChunkSamples != 0)
    {
        if (spec.detailChunkSamples < 2 || spec.detailChunkSamples > MaximumDetailChunkSamples)
        {
            return "its detailChunkSamples must be 0 (no detail) or 2 to " + std::to_string(MaximumDetailChunkSamples) +
                   ".";
        }
        if (!std::isfinite(spec.detailSampleMetres) || spec.detailSampleMetres <= 0.0f ||
            spec.detailSampleMetres > spec.sampleMetres)
        {
            return "its detailSampleMetres must be more than 0 and no more than its sampleMetres.";
        }
        float chunkMetres = static_cast<float>(spec.detailChunkSamples) * spec.detailSampleMetres;
        float nodeMetres = static_cast<float>(NodeSamples) * spec.sampleMetres;
        if (std::fabs(chunkMetres - nodeMetres) > 1e-4f * nodeMetres)
        {
            return "a detail chunk spans a finest node: detailChunkSamples times detailSampleMetres must be " +
                   std::to_string(NodeSamples) + " times sampleMetres.";
        }
        if (spec.residentDetailChunks < 1 || spec.residentDetailChunks > MaximumResidentDetailChunks)
        {
            return "its residentDetailChunks must be 1 to " + std::to_string(MaximumResidentDetailChunks) + ".";
        }
        if (!std::isfinite(spec.detailUnitMetres) || spec.detailUnitMetres < 0.0f)
        {
            return "its detailUnitMetres must be 0 (the samples' unit) or more.";
        }
    }
    if (spec.fineWindowSamples != 0)
    {
        const bool isPowerOfTwo = spec.fineWindowSamples > 0 &&
                                  (spec.fineWindowSamples & (spec.fineWindowSamples - 1)) == 0;
        if (!isPowerOfTwo || spec.fineWindowSamples < MinimumFineWindowSamples ||
            spec.fineWindowSamples > MaximumFineWindowSamples)
        {
            return "its fineWindowSamples must be 0 (no fine window) or a power of two from " +
                   std::to_string(MinimumFineWindowSamples) + " to " + std::to_string(MaximumFineWindowSamples) + ".";
        }
        if (spec.detailChunkSamples <= 0)
        {
            return "its fine window needs detail.";
        }
        if (!std::isfinite(spec.fineReachMetres) || spec.fineReachMetres < 0.0f)
        {
            return "its fineReachMetres must be 0 or more.";
        }
        if (spec.mostFineNodes < 0 || spec.mostFineNodes > MaximumFineNodes)
        {
            return "its mostFineNodes must be 0 to " + std::to_string(MaximumFineNodes) + ".";
        }
        if (spec.fineReachMetres > 0.0f && spec.mostFineNodes > 0)
        {
            // Its nodes reach no further than the window is whole, eight
            // tenths of its own reach, less a tile: a node within reach
            // lies up to a tile past it. A window too small for nodes may
            // still be had with none (a reach or a count of 0).
            const float fineMetres = spec.detailSampleMetres / static_cast<float>(FinePerDetail);
            const float windowReach = static_cast<float>(spec.fineWindowSamples / 2 - FineRimSamples) * fineMetres;
            const float tileMetres = static_cast<float>(FineTileSamples) * fineMetres;
            if (0.8f * windowReach < spec.fineReachMetres + tileMetres)
            {
                return "its fine window is too small for its fine nodes' reach.";
            }
        }
    }
    return "";
}

Heightfield::Heightfield(const HeightfieldSpec& heightfieldSpec)
    : spec(heightfieldSpec),
      id(nextHeightfieldId++),
      samples(static_cast<size_t>(heightfieldSpec.samplesX) * static_cast<size_t>(heightfieldSpec.samplesZ), 0)
{
    if (HasDetail())
    {
        // As the renderer lays its finest nodes: the last may run past the
        // last sample.
        detailChunksX = (spec.samplesX - 2) / NodeSamples + 1;
        detailChunksZ = (spec.samplesZ - 2) / NodeSamples + 1;
        size_t count = static_cast<size_t>(DetailChunkCount());
        detailGrids.resize(count);
        detailBases.assign(count, 0);
        isDetailResident.assign(count, false);
        changedDetailRectangles.resize(count);
        spareDetailGrids.resize(static_cast<size_t>(std::min(spec.residentDetailChunks, DetailChunkCount())));
        for (std::vector<std::uint16_t>& grid : spareDetailGrids)
        {
            grid.assign(static_cast<size_t>(spec.detailChunkSamples) * static_cast<size_t>(spec.detailChunkSamples), 0);
        }
    }
    fineReachMetres = spec.fineReachMetres;
    mostFineNodes = spec.mostFineNodes;
    if (HasFine())
    {
        // All of the window, once: its heights, a share and a flag a detail
        // sample, the squares' tables, the tiles', the texture's coarse
        // levels and what a bake and a write work in (E58).
        const size_t side = static_cast<size_t>(spec.fineWindowSamples);
        const size_t cellsSide = side / static_cast<size_t>(FinePerDetail);
        const size_t squaresSide = side / static_cast<size_t>(FineStepSamples);
        fineHeights.assign(side * side, 0);
        fineShares.assign(cellsSide * cellsSide, 0);
        fineWritten.assign(cellsSide * cellsSide, 0);
        fineSquarePresent.assign(squaresSide * squaresSide, 0);
        fineSquareWritten.assign(squaresSide * squaresSide, 0);
        fineSquareWanted.assign(squaresSide * squaresSide, 0);
        fineSquareListed.assign(squaresSide * squaresSide, 0);
        fineSquareChanged.assign(squaresSide * squaresSide, HeightfieldRectangle());
        fineChangedSquares.reserve(squaresSide * squaresSide);
        clearedFineSquares.reserve(squaresSide * squaresSide);
        // The tiles' table, a power of two a side, at or over the tiles a
        // window touches along one (those its detail samples lie in, and
        // the one before where its first stands on a tile's side), so that
        // no two of them share a place in it.
        fineTilesSide = 1;
        while (fineTilesSide < spec.fineWindowSamples / FineTileSamples + 3)
        {
            fineTilesSide *= 2;
        }
        fineTiles.assign(static_cast<size_t>(fineTilesSide) * static_cast<size_t>(fineTilesSide), FineTile());
        for (int coarse = 0; coarse < FineTextureLevels - 2; coarse++)
        {
            const size_t levelSide = side >> (coarse + 2);
            fineCoarse[coarse].assign(levelSide * levelSide * 4, 0);
        }
        const size_t bakeSide = static_cast<size_t>(FineStepSamples) + 4;
        fineBake.block.assign(bakeSide * bakeSide, 0);
        fineBake.middles.assign(bakeSide * bakeSide, 0);
        fineBake.corners.assign(bakeSide * bakeSide, 0);
        fineBake.smoothed.assign(bakeSide * bakeSide, 0);
        const size_t squareCells = static_cast<size_t>(FineStepSamples / FinePerDetail);
        fineBake.shares.assign(squareCells * squareCells, 0);
        // A write's marks, a byte a detail sample of the largest rectangle
        // a write can be, the window whole: no write makes them anew.
        fineWriteMarks.assign(cellsSide * cellsSide, 0);
    }
}

void Heightfield::KeepSpareDetailGrid(std::vector<std::uint16_t>& detail)
{
    // As many kept as chunks keep detail, which is all that may be asked for.
    if (static_cast<int>(spareDetailGrids.size()) < spec.residentDetailChunks)
    {
        spareDetailGrids.emplace_back();
        spareDetailGrids.back().swap(detail);
    }
    std::vector<std::uint16_t>().swap(detail);
}

bool Heightfield::WriteSamples(const HeightfieldRectangle& rectangle, const std::uint16_t* grid)
{
    if (grid == nullptr || rectangle.minX < 0 || rectangle.minZ < 0 || rectangle.maxX >= spec.samplesX ||
        rectangle.maxZ >= spec.samplesZ || rectangle.minX > rectangle.maxX || rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }
    size_t width = static_cast<size_t>(rectangle.maxX - rectangle.minX + 1);
    for (int row = rectangle.minZ; row <= rectangle.maxZ; ++row)
    {
        size_t start = static_cast<size_t>(row) * static_cast<size_t>(spec.samplesX) + static_cast<size_t>(rectangle.minX);
        std::memcpy(samples.data() + start, grid + start, width * sizeof(std::uint16_t));
    }
    AddRectangle(changedRectangles, rectangle, NodeSamples, MaximumChangeRectangles);
    if (colliderChange.maxX < colliderChange.minX)
    {
        colliderChange = rectangle;
    }
    else
    {
        colliderChange.minX = std::min(colliderChange.minX, rectangle.minX);
        colliderChange.minZ = std::min(colliderChange.minZ, rectangle.minZ);
        colliderChange.maxX = std::max(colliderChange.maxX, rectangle.maxX);
        colliderChange.maxZ = std::max(colliderChange.maxZ, rectangle.maxZ);
    }
    return true;
}

bool Heightfield::TakeColliderChange(HeightfieldRectangle& outRectangle)
{
    if (colliderChange.maxX < colliderChange.minX)
    {
        return false;
    }
    outRectangle = colliderChange;
    colliderChange = HeightfieldRectangle();
    return true;
}

float Heightfield::SampleValue(float x, float z) const
{
    float across = std::clamp((x - spec.originX) / spec.sampleMetres, 0.0f, static_cast<float>(spec.samplesX - 1));
    float along = std::clamp((z - spec.originZ) / spec.sampleMetres, 0.0f, static_cast<float>(spec.samplesZ - 1));
    int left = std::min(static_cast<int>(across), spec.samplesX - 2);
    int near = std::min(static_cast<int>(along), spec.samplesZ - 2);
    float acrossWeight = across - static_cast<float>(left);
    float alongWeight = along - static_cast<float>(near);
    auto at = [&](int column, int row)
    {
        return static_cast<float>(samples[static_cast<size_t>(row) * static_cast<size_t>(spec.samplesX) +
                                          static_cast<size_t>(column)]);
    };
    float nearRow = at(left, near) * (1.0f - acrossWeight) + at(left + 1, near) * acrossWeight;
    float farRow = at(left, near + 1) * (1.0f - acrossWeight) + at(left + 1, near + 1) * acrossWeight;
    return nearRow * (1.0f - alongWeight) + farRow * alongWeight;
}

float Heightfield::DetailValue(int placeX, int placeZ) const
{
    const int side = spec.detailChunkSamples;
    placeX = std::clamp(placeX, 0, detailChunksX * side - 1);
    placeZ = std::clamp(placeZ, 0, detailChunksZ * side - 1);
    int chunkIndex = (placeZ / side) * detailChunksX + placeX / side;
    const std::uint16_t* grid = DetailOf(chunkIndex);
    if (grid != nullptr)
    {
        // Whole numbers to the float, so a chunk based at 0 reads as it did.
        return static_cast<float>(detailBases[static_cast<size_t>(chunkIndex)] +
                                  grid[static_cast<size_t>(placeZ % side) * static_cast<size_t>(side) +
                                       static_cast<size_t>(placeX % side)]);
    }
    return SampleToDetail() * SampleValue(spec.originX + (static_cast<float>(placeX) + 0.5f) * spec.detailSampleMetres,
                                          spec.originZ + (static_cast<float>(placeZ) + 0.5f) * spec.detailSampleMetres);
}

namespace
{
    // Catmull-Rom's weights over the four samples round a fraction.
    void CubicWeights(float t, float (&outWeights)[4])
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        outWeights[0] = -0.5f * t3 + t2 - 0.5f * t;
        outWeights[1] = 1.5f * t3 - 2.5f * t2 + 1.0f;
        outWeights[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * t;
        outWeights[3] = 0.5f * t3 - 0.5f * t2;
    }
}

float Heightfield::HeightAt(float x, float z) const
{
    if (spec.beyond.isDrawn)
    {
        // Past a side (E90): the side's nearest point's height, and the
        // fall from it so far out.
        const float sideX = std::clamp(x, spec.originX, spec.originX + static_cast<float>(spec.samplesX - 1) * spec.sampleMetres);
        const float sideZ = std::clamp(z, spec.originZ, spec.originZ + static_cast<float>(spec.samplesZ - 1) * spec.sampleMetres);
        const float past = std::hypot(x - sideX, z - sideZ);
        if (past > 0.0f)
        {
            float slope = 0.0f;
            return BeyondHeight(spec.beyond, UnraisedHeightAt(sideX, sideZ), past, slope);
        }
    }
    float held = 0.0f;
    return ReadHeight(x, z, held);
}

namespace
{
    // A bend's share of the shore (HeightfieldGlsl's HeightfieldBeyondRamp):
    // none before it, the line after it, a parabola over `half` either side.
    float BeyondRamp(float at, float half, float& outSlope)
    {
        if (at <= -half)
        {
            outSlope = 0.0f;
            return 0.0f;
        }
        if (at >= half)
        {
            outSlope = 1.0f;
            return at;
        }
        outSlope = (at + half) / (2.0f * half);
        return (at + half) * (at + half) / (4.0f * half);
    }
}

float Heightfield::BeyondHeight(const HeightfieldBeyond& beyond, float sideHeight, float pastMetres, float& outSlope)
{
    const float past = std::max(pastMetres, 0.0f);
    float shore = beyond.shoreMetres;
    float shoreSlope = 0.0f;
    for (int bend = 0; bend < beyond.bendCount; ++bend)
    {
        const glm::vec3& at = beyond.bends[bend];
        float rampSlope = 0.0f;
        shore += at.y * BeyondRamp(past - at.x, std::max(at.z, 1.0e-3f), rampSlope);
        shoreSlope += at.y * rampSlope;
    }
    const float crest = std::max(beyond.crestMetres, 1.0e-3f);
    float face = 0.0f;
    float faceSlope = 0.0f;
    if (past < crest)
    {
        face = sideHeight - beyond.faceSlope * past * past / (2.0f * crest);
        faceSlope = -beyond.faceSlope * past / crest;
    }
    else
    {
        face = sideHeight - beyond.faceSlope * (past - 0.5f * crest);
        faceSlope = -beyond.faceSlope;
    }
    // The higher, rounded where they meet.
    const float foot = std::max(beyond.footMetres, 1.0e-3f);
    const float apart = std::fabs(face - shore);
    const bool isFace = face >= shore;
    float height = isFace ? face : shore;
    outSlope = isFace ? faceSlope : shoreSlope;
    if (apart < foot)
    {
        const float lower = isFace ? shoreSlope : faceSlope;
        const float share = (foot - apart) / (2.0f * foot);
        height += (foot - apart) * (foot - apart) / (4.0f * foot);
        outSlope = outSlope * (1.0f - share) + lower * share;
    }
    return height;
}

void Heightfield::SetBeyond(const HeightfieldBeyond& beyond)
{
    auto number = [](float value)
    {
        return std::isfinite(value) ? value : 0.0f;
    };
    HeightfieldBeyond held;
    held.shoreMetres = number(beyond.shoreMetres);
    held.bendCount = std::clamp(beyond.bendCount, 0, HeightfieldBeyond::MaximumBends);
    for (int bend = 0; bend < held.bendCount; ++bend)
    {
        held.bends[bend] = glm::vec3(number(beyond.bends[bend].x), number(beyond.bends[bend].y),
                                     std::max(number(beyond.bends[bend].z), 0.0f));
    }
    held.faceSlope = std::max(number(beyond.faceSlope), 0.0f);
    held.crestMetres = std::max(number(beyond.crestMetres), 0.0f);
    held.footMetres = std::max(number(beyond.footMetres), 0.0f);
    held.isDrawn = beyond.isDrawn && held.faceSlope > 0.0f;
    spec.beyond = held;
    // Out to a top-level square past the side: the field's longer side
    // rounded up to whole finest nodes and doubled until one node holds it.
    const float leafMetres = static_cast<float>(NodeSamples) * spec.sampleMetres;
    float square = leafMetres;
    const float longer = static_cast<float>(std::max(spec.samplesX, spec.samplesZ) - 1) * spec.sampleMetres;
    while (square < longer)
    {
        square *= 2.0f;
    }
    float lowest = std::numeric_limits<float>::max();
    const int steps = 512;
    for (int step = 0; step <= steps; ++step)
    {
        float slope = 0.0f;
        // A side as low as a sample may stand: the face is then the lowest
        // it can be, and the shore the same.
        const float past = 1.5f * square * static_cast<float>(step) / static_cast<float>(steps);
        lowest = std::min(lowest, BeyondHeight(spec.beyond, Lowest(), past, slope));
    }
    beyondLowest = std::min(lowest, Lowest());
}

void Heightfield::SetRise(float x, float z, float degrees, float halfWidthMetres, float metres, float edgeMetres)
{
    const bool isNone = !std::isfinite(x) || !std::isfinite(z) || !std::isfinite(degrees) ||
                        !std::isfinite(halfWidthMetres) || !std::isfinite(metres) || !std::isfinite(edgeMetres) ||
                        metres <= 0.0f || halfWidthMetres <= 0.0f;
    const HeightfieldSpec before = spec;
    spec.riseX = isNone ? 0.0f : x;
    spec.riseZ = isNone ? 0.0f : z;
    spec.riseDegrees = isNone ? 0.0f : degrees;
    spec.riseHalfWidthMetres = isNone ? 0.0f : halfWidthMetres;
    spec.riseMetres = isNone ? 0.0f : metres;
    spec.riseEdgeMetres = isNone ? 0.0f : std::max(edgeMetres, 0.0f);
    if (before.riseX == spec.riseX && before.riseZ == spec.riseZ && before.riseDegrees == spec.riseDegrees &&
        before.riseHalfWidthMetres == spec.riseHalfWidthMetres && before.riseMetres == spec.riseMetres &&
        before.riseEdgeMetres == spec.riseEdgeMetres)
    {
        return;
    }
    // What a renderer holds is lifted by it: all of it is handed over again.
    AddRectangle(changedRectangles, {0, 0, spec.samplesX - 1, spec.samplesZ - 1}, NodeSamples, MaximumChangeRectangles);
    for (int chunkIndex = 0; chunkIndex < DetailChunkCount(); chunkIndex++)
    {
        if (DetailOf(chunkIndex) != nullptr)
        {
            NoteDetailChange(chunkIndex, WholeDetailChunk());
        }
    }
    if (HasFine() && isFineChosen)
    {
        RepeatFineChanges();
    }
}

float Heightfield::RiseAt(float x, float z) const
{
    if (spec.riseMetres <= 0.0f)
    {
        return 0.0f;
    }
    // The rise ends at the sides where the ground goes on past them (E90).
    if (spec.beyond.isDrawn &&
        (x < spec.originX || z < spec.originZ ||
         x > spec.originX + static_cast<float>(spec.samplesX - 1) * spec.sampleMetres ||
         z > spec.originZ + static_cast<float>(spec.samplesZ - 1) * spec.sampleMetres))
    {
        return 0.0f;
    }
    // As HeightfieldGlsl's HeightfieldRise reads it.
    return HeightfieldRiseLine(spec).At(x, z);
}

float Heightfield::UnraisedHeightAt(float x, float z) const
{
    float held = 0.0f;
    ReadHeight(x, z, held);
    return held;
}

float Heightfield::SampleTop(int column, int row) const
{
    const float value = static_cast<float>(
        samples[static_cast<size_t>(row) * static_cast<size_t>(spec.samplesX) + static_cast<size_t>(column)]);
    const HeightfieldRiseLine line(spec);
    if (!line.IsAny())
    {
        return value;
    }
    const float x = spec.originX + static_cast<float>(column) * spec.sampleMetres;
    const float z = spec.originZ + static_cast<float>(row) * spec.sampleMetres;
    const float metresAUnit = spec.range / 65535.0f;
    return value + line.Lift(x, z, line.At(x, z), spec.sampleMetres, value * metresAUnit) / metresAUnit;
}

void Heightfield::ReadTops(const HeightfieldRectangle& rectangle, std::vector<std::uint16_t>& outTops) const
{
    const size_t width = static_cast<size_t>(rectangle.maxX - rectangle.minX + 1);
    outTops.resize(width * static_cast<size_t>(rectangle.maxZ - rectangle.minZ + 1));
    const HeightfieldRiseLine line(spec);
    std::uint16_t* top = outTops.data();
    for (int row = rectangle.minZ; row <= rectangle.maxZ; ++row)
    {
        const std::uint16_t* own = samples.data() + static_cast<size_t>(row) * static_cast<size_t>(spec.samplesX) +
                                   static_cast<size_t>(rectangle.minX);
        std::memcpy(top, own, width * sizeof(std::uint16_t));
        const float z = spec.originZ + static_cast<float>(row) * spec.sampleMetres;
        for (int column = rectangle.minX; line.IsAny() && column <= rectangle.maxX; ++column)
        {
            if (line.InsideAt(spec.originX + static_cast<float>(column) * spec.sampleMetres, z) > 0.0f)
            {
                top[column - rectangle.minX] =
                    static_cast<std::uint16_t>(std::min(SampleTop(column, row) + 0.5f, 65535.0f));
            }
        }
        top += width;
    }
}

float Heightfield::SamplesTopAt(float x, float z) const
{
    const float across = std::clamp((x - spec.originX) / spec.sampleMetres, 0.0f, static_cast<float>(spec.samplesX - 1));
    const float along = std::clamp((z - spec.originZ) / spec.sampleMetres, 0.0f, static_cast<float>(spec.samplesZ - 1));
    const int left = std::min(static_cast<int>(across), spec.samplesX - 2);
    const int near = std::min(static_cast<int>(along), spec.samplesZ - 2);
    const float acrossWeight = across - static_cast<float>(left);
    const float alongWeight = along - static_cast<float>(near);
    const float nearRow = SampleTop(left, near) * (1.0f - acrossWeight) + SampleTop(left + 1, near) * acrossWeight;
    const float farRow = SampleTop(left, near + 1) * (1.0f - acrossWeight) + SampleTop(left + 1, near + 1) * acrossWeight;
    return nearRow * (1.0f - alongWeight) + farRow * alongWeight;
}

float Heightfield::ReadHeight(float x, float z, float& outHeld) const
{
    // The ground's top between its samples' tops, and what they hold beside
    // it. Off the rise the two are one, and nothing of it is asked for.
    const HeightfieldRiseLine line(spec);
    const bool isLifted = line.IsAny() && line.InsideAt(x, z) > -3.0f * spec.sampleMetres;
    const float rise = RiseAt(x, z);
    // Ground that holds nothing is the rise's own top.
    auto finish = [&](float held, float top)
    {
        outHeld = held;
        if (!isLifted)
        {
            return held;
        }
        const float share = HeightfieldRiseLine::HeldShare(held - spec.lowest);
        return top * share + (held + rise) * (1.0f - share);
    };
    if (!HasDetail())
    {
        return finish(spec.lowest + spec.range * SampleValue(x, z) / 65535.0f,
                      isLifted ? spec.lowest + spec.range * SamplesTopAt(x, z) / 65535.0f : 0.0f);
    }
    // In the detail's units from here (E86), the samples' read into them.
    const float metresAUnit = DetailRange() / 65535.0f;
    float value = 0.0f;
    float top = 0.0f;
    auto readSamples = [&]()
    {
        value = SampleToDetail() * SampleValue(x, z);
        top = isLifted ? SampleToDetail() * SamplesTopAt(x, z) : value;
    };
    if (detailResidentCount == 0)
    {
        readSamples();
    }
    else
    {
        // As the renderer reads it (HeightfieldGlsl, E22): by Catmull-Rom
        // over the sixteen detail samples round the point, held within their
        // lowest and highest; where all sixteen are in one chunk with no
        // detail, between the samples. (With set_raster_debug's
        // heightfieldCubic off the renderer reads between the four, for
        // pricing, and the pick is a little off the picture.)
        const int side = spec.detailChunkSamples;
        float positionX = (x - spec.originX) / spec.detailSampleMetres - 0.5f;
        float positionZ = (z - spec.originZ) / spec.detailSampleMetres - 0.5f;
        float cornerX = std::floor(positionX);
        float cornerZ = std::floor(positionZ);
        int placeX = static_cast<int>(cornerX);
        int placeZ = static_cast<int>(cornerZ);
        float weightsX[4];
        float weightsZ[4];
        CubicWeights(positionX - cornerX, weightsX);
        CubicWeights(positionZ - cornerZ, weightsZ);
        int chunkX = static_cast<int>(std::floor((cornerX + 0.5f) / static_cast<float>(side)));
        int chunkZ = static_cast<int>(std::floor((cornerZ + 0.5f) / static_cast<float>(side)));
        int withinX = placeX - chunkX * side;
        int withinZ = placeZ - chunkZ * side;
        bool isInsideOneChunk = withinX >= 1 && withinZ >= 1 && withinX <= side - 3 && withinZ <= side - 3 &&
                                chunkX >= 0 && chunkZ >= 0 && chunkX < detailChunksX && chunkZ < detailChunksZ;
        if (isInsideOneChunk && DetailOf(chunkZ * detailChunksX + chunkX) == nullptr)
        {
            readSamples();
        }
        else
        {
            float lowest = std::numeric_limits<float>::max();
            float highest = -std::numeric_limits<float>::max();
            for (int row = 0; row < 4; row++)
            {
                float rowValue = 0.0f;
                float rowTop = 0.0f;
                for (int column = 0; column < 4; column++)
                {
                    const int sampleX = placeX + column - 1;
                    const int sampleZ = placeZ + row - 1;
                    const float sample = DetailValue(sampleX, sampleZ);
                    const float sampleTop = isLifted ? HeightfieldDetailTexels::TopAt(*this, sampleX, sampleZ) : sample;
                    lowest = std::min(lowest, sampleTop);
                    highest = std::max(highest, sampleTop);
                    rowValue += weightsX[column] * sample;
                    rowTop += weightsX[column] * sampleTop;
                }
                value += weightsZ[row] * rowValue;
                top += weightsZ[row] * rowTop;
            }
            top = std::clamp(top, lowest, highest);
            value = isLifted ? std::max(value, 0.0f) : top;
        }
    }
    if (HasFine() && finePresentCount > 0)
    {
        // Where the fine window has a share drawn round the point, the
        // banked fine ground, by as much as the share there (E58).
        float fine = 0.0f;
        float fineTop = 0.0f;
        const float weight = FineAt(x, z, fine, fineTop);
        if (weight > 0.0f)
        {
            value += (fine - value) * weight;
            top += (fineTop - top) * weight;
        }
    }
    return finish(spec.lowest + metresAUnit * value, spec.lowest + metresAUnit * top);
}

bool Heightfield::RayHit(const glm::vec3& origin, const glm::vec3& direction, float& outDistance) const
{
    // Where the ray is inside the box the heightfield can fill, its floor put
    // a little under the lowest sample: level ground at the very lowest is the
    // box's own floor, and a ray that ended there ended a rounding above it as
    // often as under it, and met nothing.
    const float floorMarginMetres = 0.01f;
    glm::vec3 boxMinimum(spec.originX, Lowest() - floorMarginMetres, spec.originZ);
    glm::vec3 boxMaximum(spec.originX + static_cast<float>(spec.samplesX - 1) * spec.sampleMetres, Highest(),
                         spec.originZ + static_cast<float>(spec.samplesZ - 1) * spec.sampleMetres);
    float enter = 0.0f;
    float exit = std::numeric_limits<float>::infinity();
    for (int axis = 0; axis < 3; ++axis)
    {
        if (std::fabs(direction[axis]) < 1e-12f)
        {
            if (origin[axis] < boxMinimum[axis] || origin[axis] > boxMaximum[axis])
            {
                return false;
            }
            continue;
        }
        float first = (boxMinimum[axis] - origin[axis]) / direction[axis];
        float second = (boxMaximum[axis] - origin[axis]) / direction[axis];
        enter = std::max(enter, std::min(first, second));
        exit = std::min(exit, std::max(first, second));
    }
    float length = glm::length(direction);
    if (enter > exit || length <= 0.0f)
    {
        return false;
    }

    auto above = [&](float distance)
    {
        glm::vec3 point = origin + direction * distance;
        return point.y - HeightAt(point.x, point.z);
    };
    float step = 0.5f * spec.sampleMetres / length;
    float previous = enter;
    if (above(previous) <= 0.0f)
    {
        outDistance = previous;
        return true;
    }
    for (float next = enter + step; previous < exit; next += step)
    {
        float distance = std::min(next, exit);
        if (above(distance) <= 0.0f)
        {
            float high = previous;
            float low = distance;
            for (int refinement = 0; refinement < kRayRefinements; ++refinement)
            {
                float middle = 0.5f * (high + low);
                if (above(middle) <= 0.0f)
                {
                    low = middle;
                }
                else
                {
                    high = middle;
                }
            }
            outDistance = low;
            return true;
        }
        previous = distance;
    }
    return false;
}

std::vector<HeightfieldRectangle> Heightfield::TakeChanges()
{
    std::vector<HeightfieldRectangle> taken;
    taken.swap(changedRectangles);
    return taken;
}

bool Heightfield::IsDetailResident(int chunkIndex) const
{
    return chunkIndex >= 0 && chunkIndex < DetailChunkCount() && isDetailResident[static_cast<size_t>(chunkIndex)];
}

const std::uint16_t* Heightfield::DetailOf(int chunkIndex) const
{
    if (chunkIndex < 0 || chunkIndex >= DetailChunkCount() || detailGrids[static_cast<size_t>(chunkIndex)].empty())
    {
        return nullptr;
    }
    return detailGrids[static_cast<size_t>(chunkIndex)].data();
}

std::int32_t Heightfield::DetailBaseOf(int chunkIndex) const
{
    return (DetailOf(chunkIndex) != nullptr) ? detailBases[static_cast<size_t>(chunkIndex)] : 0;
}

HeightfieldRectangle Heightfield::WholeDetailChunk() const
{
    return {0, 0, spec.detailChunkSamples - 1, spec.detailChunkSamples - 1};
}

void Heightfield::FocusOn(float x, float z)
{
    // The fine window follows the point whether or not the detail's choice
    // is made again (E58).
    if (HasFine())
    {
        FocusFineOn(x, z);
    }
    if (!HasDetail())
    {
        return;
    }
    float chunkMetres = static_cast<float>(NodeSamples) * spec.sampleMetres;
    float movedX = x - chosenX;
    float movedZ = z - chosenZ;
    if (!isDetailChoiceStale && movedX * movedX + movedZ * movedZ < 0.25f * chunkMetres * chunkMetres)
    {
        return;
    }
    chosenX = x;
    chosenZ = z;
    isDetailChoiceStale = false;

    // The nearest residentDetailChunks chunks, by their centres.
    const int count = DetailChunkCount();
    const int resident = std::min(spec.residentDetailChunks, count);
    std::vector<std::pair<float, int>> byDistance;
    byDistance.reserve(static_cast<size_t>(count));
    for (int chunkIndex = 0; chunkIndex < count; chunkIndex++)
    {
        float centreX = spec.originX + (static_cast<float>(chunkIndex % detailChunksX) + 0.5f) * chunkMetres;
        float centreZ = spec.originZ + (static_cast<float>(chunkIndex / detailChunksX) + 0.5f) * chunkMetres;
        float offsetX = centreX - x;
        float offsetZ = centreZ - z;
        byDistance.push_back({offsetX * offsetX + offsetZ * offsetZ, chunkIndex});
    }
    std::nth_element(byDistance.begin(), byDistance.begin() + (resident - 1), byDistance.end());
    std::sort(byDistance.begin(), byDistance.begin() + resident);
    std::vector<bool> isChosen(static_cast<size_t>(count), false);
    for (int rank = 0; rank < resident; rank++)
    {
        isChosen[static_cast<size_t>(byDistance[static_cast<size_t>(rank)].second)] = true;
    }

    // Those let go first; then those chosen, nearest first, before any still
    // waiting from an earlier choice.
    for (int chunkIndex = 0; chunkIndex < count; chunkIndex++)
    {
        if (isDetailResident[static_cast<size_t>(chunkIndex)] && !isChosen[static_cast<size_t>(chunkIndex)])
        {
            LetGoOfDetail(chunkIndex);
        }
    }
    std::vector<int> waiting;
    waiting.swap(wantedDetailChunks);
    for (int rank = 0; rank < resident; rank++)
    {
        int chunkIndex = byDistance[static_cast<size_t>(rank)].second;
        if (!isDetailResident[static_cast<size_t>(chunkIndex)])
        {
            isDetailResident[static_cast<size_t>(chunkIndex)] = true;
            detailResidentCount++;
            wantedDetailChunks.push_back(chunkIndex);
        }
    }
    wantedDetailChunks.insert(wantedDetailChunks.end(), waiting.begin(), waiting.end());
}

std::vector<int> Heightfield::TakeWantedDetailChunks(int most)
{
    // Only those still chosen and still without detail.
    std::vector<int> wanted;
    std::vector<int> later;
    for (int chunkIndex : wantedDetailChunks)
    {
        if (!IsDetailResident(chunkIndex) || DetailOf(chunkIndex) != nullptr)
        {
            continue;
        }
        if (static_cast<int>(wanted.size()) < most)
        {
            wanted.push_back(chunkIndex);
        }
        else
        {
            later.push_back(chunkIndex);
        }
    }
    wantedDetailChunks.swap(later);
    return wanted;
}

bool Heightfield::WriteDetail(int chunkIndex, const HeightfieldRectangle& rectangle, const std::uint16_t* grid)
{
    return WriteDetail(chunkIndex, rectangle, grid, 0);
}

bool Heightfield::WriteDetail(int chunkIndex, const HeightfieldRectangle& rectangle, const std::uint16_t* grid,
                              std::int32_t baseUnits)
{
    const int side = spec.detailChunkSamples;
    if (!IsDetailResident(chunkIndex) || grid == nullptr || rectangle.minX < 0 || rectangle.minZ < 0 ||
        rectangle.maxX >= side || rectangle.maxZ >= side || rectangle.minX > rectangle.maxX ||
        rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }
    std::vector<std::uint16_t>& detail = detailGrids[static_cast<size_t>(chunkIndex)];
    std::int32_t& base = detailBases[static_cast<size_t>(chunkIndex)];
    if (detail.empty())
    {
        // Its first: the game's grid is all of it, in a grid kept spare.
        if (!spareDetailGrids.empty())
        {
            detail.swap(spareDetailGrids.back());
            spareDetailGrids.pop_back();
        }
        detail.assign(grid, grid + static_cast<size_t>(side) * static_cast<size_t>(side));
        base = baseUnits;
        NoteDetailChange(chunkIndex, WholeDetailChunk());
        return true;
    }
    HeightfieldRectangle changed = rectangle;
    if (baseUnits != base)
    {
        // Counted from another base (E86): what the rectangle leaves is
        // counted from the new one too, held to what 16 bits hold over it,
        // and every sample's texel is another number now.
        const std::int64_t moved = static_cast<std::int64_t>(base) - static_cast<std::int64_t>(baseUnits);
        for (std::uint16_t& sample : detail)
        {
            sample = static_cast<std::uint16_t>(std::clamp<std::int64_t>(sample + moved, 0, 65535));
        }
        base = baseUnits;
        changed = WholeDetailChunk();
    }
    size_t width = static_cast<size_t>(rectangle.maxX - rectangle.minX + 1);
    for (int row = rectangle.minZ; row <= rectangle.maxZ; ++row)
    {
        size_t start = static_cast<size_t>(row) * static_cast<size_t>(side) + static_cast<size_t>(rectangle.minX);
        std::memcpy(detail.data() + start, grid + start, width * sizeof(std::uint16_t));
    }
    NoteDetailChange(chunkIndex, changed);
    return true;
}

bool Heightfield::ClearDetail(int chunkIndex)
{
    if (!IsDetailResident(chunkIndex))
    {
        return false;
    }
    std::vector<std::uint16_t>& detail = detailGrids[static_cast<size_t>(chunkIndex)];
    if (!detail.empty())
    {
        KeepSpareDetailGrid(detail);
        NoteDetailChange(chunkIndex, WholeDetailChunk());
    }
    return true;
}

void Heightfield::LetGoOfDetail(int chunkIndex)
{
    std::vector<std::uint16_t>& detail = detailGrids[static_cast<size_t>(chunkIndex)];
    if (!detail.empty())
    {
        KeepSpareDetailGrid(detail);
        NoteDetailChange(chunkIndex, WholeDetailChunk());
    }
    isDetailResident[static_cast<size_t>(chunkIndex)] = false;
    detailResidentCount--;
}

std::vector<Heightfield::DetailChange> Heightfield::TakeDetailChanges()
{
    std::vector<DetailChange> changes;
    changes.reserve(changedDetailChunks.size());
    for (int chunkIndex : changedDetailChunks)
    {
        DetailChange change;
        change.chunkIndex = chunkIndex;
        change.rectangles.swap(changedDetailRectangles[static_cast<size_t>(chunkIndex)]);
        changes.push_back(std::move(change));
    }
    changedDetailChunks.clear();
    return changes;
}

void Heightfield::NoteDetailChange(int chunkIndex, const HeightfieldRectangle& rectangle)
{
    std::vector<HeightfieldRectangle>& changed = changedDetailRectangles[static_cast<size_t>(chunkIndex)];
    if (changed.empty())
    {
        changedDetailChunks.push_back(chunkIndex);
    }
    // Within a metre's samples of each other, one rectangle.
    int margin = std::max(1, static_cast<int>(std::lround(spec.sampleMetres / spec.detailSampleMetres)));
    AddRectangle(changed, rectangle, margin, kMostDetailRectangles);
}
