#include "Contexts/Game/Heightfield.h"

#include "Contexts/Game/HeightfieldRiseLine.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <math.h>
#include <utility>

// A heightfield's fine window (Heightfield.h, sands-engine.md E58): the
// torus of fine samples, what a write notes for the renderer, the bake of a
// texel and its levels, and the banked ground HeightAt answers.
//
// This file is optimised in every build: its bake of a fine window's texels
// is a few thousand a frame while a game blends a change in, and HeightAt
// comes through it for everything a game stands on the ground. The other
// compilers take -O2 for it from the list in
// ghost-engine-source/CMakeLists.txt. cl.exe cannot be told so there: a
// Debug tree's flags hold /RTC1, beside which it refuses /O2 (D8016), and
// under which `#pragma optimize` alone does nothing. So the run-time checks
// are turned off for the functions between these lines and the pair at the
// foot of the file, and then they are optimised. A Debug build inlines
// nothing (/Ob0): no loop here that runs a fine sample at a time calls a
// function, each works on raw pointers, and the root is the compiler's own.
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma runtime_checks("", off)
#pragma optimize("gt", on)
#pragma intrinsic(sqrtf)
#endif

namespace
{
    // A square of the window in detail samples, and the numbers a texel is.
    constexpr int kCellsASquare = Heightfield::FineStepSamples / Heightfield::FinePerDetail;
    constexpr int kTexelNumbers = 4;

    // What a write found of a detail sample: written for the first time,
    // its heights changed, its share changed, its share come from none.
    constexpr std::uint8_t kWriteIsNew = 1;
    constexpr std::uint8_t kWriteChanged = 2;
    constexpr std::uint8_t kWriteShared = 4;
    constexpr std::uint8_t kWriteCome = 8;

    // Which of the renderer's two lists a square is in.
    constexpr std::uint8_t kListedChanged = 1;
    constexpr std::uint8_t kListedCleared = 2;

    // How many detail samples past the heightfield's side a texel is kept
    // for, holding the edge's height: as far as a share's ground is read,
    // the two rings its sample waits for.
    constexpr int kCellsBeyond = 2;

    // Division that rounds down, whatever the sign: a sample left of the
    // origin is in the square, the tile and the texel left of it.
    int FloorDivide(int value, int divisor)
    {
        int quotient = value / divisor;
        if (value % divisor != 0 && (value < 0) != (divisor < 0))
        {
            quotient--;
        }
        return quotient;
    }

    int FloorToMultiple(int value, int step)
    {
        return FloorDivide(value, step) * step;
    }

    bool IsEmpty(const HeightfieldRectangle& rectangle)
    {
        return rectangle.minX > rectangle.maxX || rectangle.minZ > rectangle.maxZ;
    }

    // Both rectangles in one; an empty one adds nothing.
    HeightfieldRectangle JoinedWith(const HeightfieldRectangle& first, const HeightfieldRectangle& second)
    {
        if (IsEmpty(first))
        {
            return second;
        }
        if (IsEmpty(second))
        {
            return first;
        }
        HeightfieldRectangle both;
        both.minX = std::min(first.minX, second.minX);
        both.minZ = std::min(first.minZ, second.minZ);
        both.maxX = std::max(first.maxX, second.maxX);
        both.maxZ = std::max(first.maxZ, second.maxZ);
        return both;
    }

    // A rectangle with `rings` samples more on every side; an empty one
    // stays empty.
    HeightfieldRectangle GrownBy(const HeightfieldRectangle& rectangle, int rings)
    {
        if (IsEmpty(rectangle))
        {
            return rectangle;
        }
        return {rectangle.minX - rings, rectangle.minZ - rings, rectangle.maxX + rings, rectangle.maxZ + rings};
    }

    // What two rectangles share, empty where they share nothing.
    HeightfieldRectangle CutTo(const HeightfieldRectangle& rectangle, const HeightfieldRectangle& bounds)
    {
        HeightfieldRectangle cut;
        cut.minX = std::max(rectangle.minX, bounds.minX);
        cut.minZ = std::max(rectangle.minZ, bounds.minZ);
        cut.maxX = std::min(rectangle.maxX, bounds.maxX);
        cut.maxZ = std::min(rectangle.maxZ, bounds.maxZ);
        if (IsEmpty(cut))
        {
            return HeightfieldRectangle();
        }
        return cut;
    }

    // A bank's share of light, 0 to 1; one that is no number is none.
    float HeldShare(float share)
    {
        return std::isfinite(share) ? std::clamp(share, 0.0f, 1.0f) : 0.0f;
    }

    // A box grown to hold one more detail sample.
    void TakeIn(HeightfieldRectangle& box, int detailX, int detailZ)
    {
        if (IsEmpty(box))
        {
            box = {detailX, detailZ, detailX, detailZ};
            return;
        }
        box.minX = std::min(box.minX, detailX);
        box.minZ = std::min(box.minZ, detailZ);
        box.maxX = std::max(box.maxX, detailX);
        box.maxZ = std::max(box.maxZ, detailZ);
    }

    // A square's detail samples, by its place across the heightfield.
    HeightfieldRectangle SquareCells(int squareX, int squareZ)
    {
        return {squareX * kCellsASquare, squareZ * kCellsASquare, squareX * kCellsASquare + kCellsASquare - 1,
                squareZ * kCellsASquare + kCellsASquare - 1};
    }

    // The places in the tiles' table of the tiles a detail sample touches:
    // the one it lies in and, where it stands on a tile's side, the one
    // before, so one, two or four. A tile t covers the renderer's grid from
    // FineTileSamples t fine quads past the origin's half detail sample, so
    // it touches detail samples FineTileCells t to FineTileCells t +
    // FineTileCells.
    int FineTilesOf(int detailX, int detailZ, int tilesSide, std::size_t (&outPlaces)[4])
    {
        const int tileX = FloorDivide(detailX, Heightfield::FineTileCells);
        const int tileZ = FloorDivide(detailZ, Heightfield::FineTileCells);
        const int countX = (detailX % Heightfield::FineTileCells == 0) ? 2 : 1;
        const int countZ = (detailZ % Heightfield::FineTileCells == 0) ? 2 : 1;
        const int mask = tilesSide - 1;
        int count = 0;
        for (int stepZ = 0; stepZ < countZ; stepZ++)
        {
            for (int stepX = 0; stepX < countX; stepX++)
            {
                outPlaces[count] =
                    static_cast<std::size_t>((tileZ - stepZ) & mask) * static_cast<std::size_t>(tilesSide) +
                    static_cast<std::size_t>((tileX - stepX) & mask);
                count++;
            }
        }
        return count;
    }

    // Whether any detail sample of a rectangle inside the window is set in
    // a table of a byte a sample: by the squares' counts first, so a
    // rectangle over ground with nothing in it reads a number a square.
    bool IsAnySetIn(const HeightfieldRectangle& cells, const std::uint8_t* bytes, int cellsSide,
                    const std::uint16_t* squareCounts, int squaresSide)
    {
        if (IsEmpty(cells))
        {
            return false;
        }
        const int cellsMask = cellsSide - 1;
        const int squaresMask = squaresSide - 1;
        for (int squareZ = FloorDivide(cells.minZ, kCellsASquare); squareZ <= FloorDivide(cells.maxZ, kCellsASquare);
             squareZ++)
        {
            for (int squareX = FloorDivide(cells.minX, kCellsASquare);
                 squareX <= FloorDivide(cells.maxX, kCellsASquare); squareX++)
            {
                if (squareCounts[(squareZ & squaresMask) * squaresSide + (squareX & squaresMask)] == 0)
                {
                    continue;
                }
                const HeightfieldRectangle part = CutTo(cells, SquareCells(squareX, squareZ));
                for (int detailZ = part.minZ; detailZ <= part.maxZ; detailZ++)
                {
                    const std::uint8_t* row = bytes + static_cast<std::size_t>(detailZ & cellsMask) *
                                                          static_cast<std::size_t>(cellsSide);
                    for (int detailX = part.minX; detailX <= part.maxX; detailX++)
                    {
                        if (row[detailX & cellsMask] != 0)
                        {
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    // A bank in the detail's units, and whether there is one.
    struct BankUnits
    {
        float floor = 0.0f;
        float foot = 0.0f;
        float top = 0.0f;
        // One over the bank's height, 0 where its top is not over its foot:
        // such a bank has no shoulder, and since its top is asked before
        // its foot, ground is then the floor under its top and its own
        // from there.
        float inverseHeight = 0.0f;
        bool isBank = false;
    };

    BankUnits BankUnitsOf(const HeightfieldBank& bank, const HeightfieldSpec& spec)
    {
        BankUnits units;
        if (!std::isfinite(bank.floorMetres) || !std::isfinite(bank.footMetres) || !std::isfinite(bank.topMetres))
        {
            return units;
        }
        const float detailRange = Heightfield::DetailRangeOf(spec);
        units.floor = (bank.floorMetres - spec.lowest) / detailRange * 65535.0f;
        units.foot = (bank.footMetres - spec.lowest) / detailRange * 65535.0f;
        units.top = (bank.topMetres - spec.lowest) / detailRange * 65535.0f;
        units.isBank = units.foot > units.floor;
        units.inverseHeight = (units.top > units.foot) ? 1.0f / (units.top - units.foot) : 0.0f;
        return units;
    }

    // The height ground whose smoothed height is `smoothed` is drawn at:
    // its own from the bank's top up, the floor at or under its foot, and
    // between them risen from the floor with a crease at the foot and a
    // round shoulder. The top is asked first, which is what decides a bank
    // whose top is not over its foot (HeightfieldBank says what it is).
    // The bake has the same lines written out in its loop.
    float BankedUnits(float smoothed, const BankUnits& bank)
    {
        if (!bank.isBank || smoothed >= bank.top)
        {
            return smoothed;
        }
        if (smoothed <= bank.foot)
        {
            return bank.floor;
        }
        const float under = (bank.top - smoothed) * bank.inverseHeight;
        return bank.floor + (smoothed - bank.floor) * (1.0f - under * under);
    }

    float SmoothStep(float low, float high, float value)
    {
        float share = (value - low) / (high - low);
        share = (share < 0.0f) ? 0.0f : ((share > 1.0f) ? 1.0f : share);
        return share * share * (3.0f - 2.0f * share);
    }

    // How much of the ground at a place between four detail samples'
    // middles is drawn from the fine samples, by their four shares and the
    // place's fractions. Along a side of the square the four make it is a
    // straight line between the two; inside, two flat triangles, parted
    // along the diagonal whose ends differ the more, so a lone sample's
    // share falls away from it squarely, or, where neither differs more,
    // along the one with the more share, so two samples that meet at a
    // corner stay joined across it. It is the rule the points of the
    // renderer's fine nodes read a share by, kept here so that HeightAt
    // answers the ground they draw.
    float ShareBetween(float first, float plusX, float plusZ, float plusBoth, float withinX, float withinZ)
    {
        const float along = std::fabs(first - plusBoth);
        const float across = std::fabs(plusX - plusZ);
        if (along > across || (along == across && first + plusBoth >= plusX + plusZ))
        {
            return (withinZ <= withinX) ? first + (plusX - first) * withinX + (plusBoth - plusX) * withinZ
                                        : first + (plusZ - first) * withinZ + (plusBoth - plusZ) * withinX;
        }
        return (withinX + withinZ <= 1.0f)
                   ? first + (plusX - first) * withinX + (plusZ - first) * withinZ
                   : plusBoth + (plusZ - plusBoth) * (1.0f - withinX) + (plusX - plusBoth) * (1.0f - withinZ);
    }

    // The texels of a rectangle of fine samples, `width` by `depth` from
    // (minX, minZ) across the heightfield, both multiples of FinePerDetail:
    // four numbers a sample into `outTexels`, row after row. `heights` is
    // the window's torus, `side` samples a side, (windowMinX, windowMinZ)
    // the window's first sample and `acrossX` by `acrossZ` the fine samples
    // the heightfield holds; `shares` the rectangle's detail samples' shares
    // as drawn, `sharesWidth` a row. The four scratch blocks hold the
    // rectangle grown by two samples.
    //
    // The cubic B-spline over the heights, at a sample's middle (weights 1
    // 4 1 a way, over 36) and at its square's corner of least X and Z
    // (weights 1 23 23 1 a way, over 2304), in whole numbers: a row's sums
    // along X first, then those summed along Z. A texel is the sample's
    // own height; the banked height at its corner; how much of its square
    // stands over the bank's foot, by the spline at its middle against the
    // foot over a ramp one and a half times its slope there, no narrower
    // than a slope of 4 units a sample; and its share: the second and the
    // third times the share, so that the mean of several is the present
    // ones'. A sample with no share drawn is its height and three zeros,
    // and so is one past the heightfield's side, whose height is the
    // nearest sample's on it. The two heights are over `base` (E86), held
    // to what 16 bits hold there.
    void BakeFineSamples(const std::int32_t* heights, int side, int windowMinX, int windowMinZ, int acrossX,
                         int acrossZ, int minX, int minZ, int width, int depth, const std::uint8_t* shares,
                         int sharesWidth, const BankUnits& bank, std::int32_t base, std::int32_t* block,
                         std::int32_t* middles, std::int32_t* corners, std::int32_t* smoothed,
                         std::uint16_t* outTexels)
    {
        const int blockWidth = width + 4;
        const int blockDepth = depth + 4;
        const int blockMinX = minX - 2;
        const int blockMinZ = minZ - 2;
        const int mask = side - 1;
        // The one place the torus is unwrapped. A sample past the
        // heightfield's side is the nearest sample on it, the edge's
        // beyond, as the detail is read there: nothing can be written past
        // that side, and ground with a share on the heightfield's
        // outermost samples would else be smoothed against none and sag
        // toward the samples' least there. A sample the window does not
        // hold is none, as it is to every reader, and never the torus' far
        // side; so too one past the heightfield's side whose nearest
        // sample the window does not hold. So a share on the heightfield's
        // side is baked the same whether the window ends there or reaches
        // past it, and a sample past that side which the rectangle holds
        // has the edge's height for its own texel: whoever reads heights
        // off the texture round a share reads the edge's on past the side,
        // as the sums here do. First what the window and the heightfield
        // both hold along each axis, whether that reaches the
        // heightfield's first and last sample there, and the block's
        // columns of it.
        const int heldFirstX = (windowMinX > 0) ? windowMinX : 0;
        const int heldEndX = (windowMinX + side < acrossX) ? windowMinX + side : acrossX;
        const int heldFirstZ = (windowMinZ > 0) ? windowMinZ : 0;
        const int heldEndZ = (windowMinZ + side < acrossZ) ? windowMinZ + side : acrossZ;
        const bool isAnyHeld = heldFirstX < heldEndX && heldFirstZ < heldEndZ;
        const bool isFirstHeldX = windowMinX <= 0;
        const bool isLastHeldX = windowMinX + side >= acrossX;
        const bool isFirstHeldZ = windowMinZ <= 0;
        const bool isLastHeldZ = windowMinZ + side >= acrossZ;
        int firstColumn = heldFirstX - blockMinX;
        firstColumn = (firstColumn < 0) ? 0 : ((firstColumn > blockWidth) ? blockWidth : firstColumn);
        int endColumn = heldEndX - blockMinX;
        endColumn = (endColumn < firstColumn) ? firstColumn : ((endColumn > blockWidth) ? blockWidth : endColumn);
        for (int row = 0; row < blockDepth; row++)
        {
            std::int32_t* into = block + static_cast<std::size_t>(row) * static_cast<std::size_t>(blockWidth);
            // The row it reads: its own, or the heightfield's first or
            // last where it lies past that and the window holds it.
            int fineZ = blockMinZ + row;
            bool isRowHeld = isAnyHeld;
            if (fineZ < heldFirstZ)
            {
                isRowHeld = isRowHeld && isFirstHeldZ;
                fineZ = heldFirstZ;
            }
            else if (fineZ >= heldEndZ)
            {
                isRowHeld = isRowHeld && isLastHeldZ;
                fineZ = heldEndZ - 1;
            }
            if (!isRowHeld)
            {
                for (int column = 0; column < blockWidth; column++)
                {
                    into[column] = 0;
                }
                continue;
            }
            const std::int32_t* line =
                heights + static_cast<std::size_t>(fineZ & mask) * static_cast<std::size_t>(side);
            const std::int32_t before = isFirstHeldX ? line[heldFirstX & mask] : 0;
            const std::int32_t after = isLastHeldX ? line[(heldEndX - 1) & mask] : 0;
            for (int column = 0; column < firstColumn; column++)
            {
                into[column] = before;
            }
            for (int column = firstColumn; column < endColumn; column++)
            {
                into[column] = line[(blockMinX + column) & mask];
            }
            for (int column = endColumn; column < blockWidth; column++)
            {
                into[column] = after;
            }
        }
        // Along X: a row's sums about each sample and about each sample's
        // low corner.
        for (int row = 0; row < blockDepth; row++)
        {
            const std::int32_t* from = block + static_cast<std::size_t>(row) * static_cast<std::size_t>(blockWidth);
            std::int32_t* middle = middles + static_cast<std::size_t>(row) * static_cast<std::size_t>(blockWidth);
            std::int32_t* corner = corners + static_cast<std::size_t>(row) * static_cast<std::size_t>(blockWidth);
            for (int column = 1; column < blockWidth - 1; column++)
            {
                middle[column] = from[column - 1] + 4 * from[column] + from[column + 1];
            }
            for (int column = 2; column < blockWidth - 1; column++)
            {
                corner[column] = from[column - 2] + 23 * (from[column - 1] + from[column]) + from[column + 1];
            }
        }
        // Along Z: the spline at each middle, times 36, over the rectangle
        // grown by one.
        for (int row = 1; row < blockDepth - 1; row++)
        {
            const std::int32_t* above =
                middles + static_cast<std::size_t>(row - 1) * static_cast<std::size_t>(blockWidth);
            const std::int32_t* here = above + blockWidth;
            const std::int32_t* below = here + blockWidth;
            std::int32_t* into = smoothed + static_cast<std::size_t>(row) * static_cast<std::size_t>(blockWidth);
            for (int column = 1; column < blockWidth - 1; column++)
            {
                into[column] = above[column] + 4 * here[column] + below[column];
            }
        }
        const bool isBank = bank.isBank;
        const float floorUnits = bank.floor;
        const float footUnits = bank.foot;
        const float topUnits = bank.top;
        const float inverseHeight = bank.inverseHeight;
        const float baseUnits = static_cast<float>(base);
        for (int row = 0; row < depth; row++)
        {
            const int blockRow = row + 2;
            const std::int32_t* cornerFirst =
                corners + static_cast<std::size_t>(blockRow - 2) * static_cast<std::size_t>(blockWidth);
            const std::int32_t* cornerSecond = cornerFirst + blockWidth;
            const std::int32_t* cornerThird = cornerSecond + blockWidth;
            const std::int32_t* cornerFourth = cornerThird + blockWidth;
            const std::int32_t* middleAbove =
                smoothed + static_cast<std::size_t>(blockRow - 1) * static_cast<std::size_t>(blockWidth);
            const std::int32_t* middleHere = middleAbove + blockWidth;
            const std::int32_t* middleBelow = middleHere + blockWidth;
            const std::int32_t* own = block + static_cast<std::size_t>(blockRow) * static_cast<std::size_t>(blockWidth);
            const std::uint8_t* shareLine =
                shares + static_cast<std::size_t>(row) / static_cast<std::size_t>(Heightfield::FinePerDetail) *
                             static_cast<std::size_t>(sharesWidth);
            std::uint16_t* texel = outTexels + static_cast<std::size_t>(row) * static_cast<std::size_t>(width) *
                                                   static_cast<std::size_t>(kTexelNumbers);
            for (int column = 0; column < width; column++, texel += kTexelNumbers)
            {
                const int blockColumn = column + 2;
                const int share =
                    shareLine[static_cast<std::size_t>(column) / static_cast<std::size_t>(Heightfield::FinePerDetail)];
                const std::int32_t ownOverBase = own[blockColumn] - base;
                texel[0] = static_cast<std::uint16_t>(
                    (ownOverBase < 0) ? 0 : ((ownOverBase > 65535) ? 65535 : ownOverBase));
                if (share == 0)
                {
                    texel[1] = 0;
                    texel[2] = 0;
                    texel[3] = 0;
                    continue;
                }
                const float shareOfOne = static_cast<float>(share) * (1.0f / 255.0f);
                const std::int32_t cornerSum = cornerFirst[blockColumn] +
                                               23 * (cornerSecond[blockColumn] + cornerThird[blockColumn]) +
                                               cornerFourth[blockColumn];
                const float atCorner = static_cast<float>(cornerSum) * (1.0f / 2304.0f);
                float standing = 1.0f;
                float drawn = atCorner;
                if (isBank)
                {
                    const float atMiddle = static_cast<float>(middleHere[blockColumn]) * (1.0f / 36.0f);
                    const float slopeX =
                        static_cast<float>(middleHere[blockColumn + 1] - middleHere[blockColumn - 1]) * (0.5f / 36.0f);
                    const float slopeZ =
                        static_cast<float>(middleBelow[blockColumn] - middleAbove[blockColumn]) * (0.5f / 36.0f);
                    const float steep = sqrtf(slopeX * slopeX + slopeZ * slopeZ);
                    const float ramp = 1.5f * ((steep > 4.0f) ? steep : 4.0f);
                    standing = (atMiddle - footUnits) / ramp + 0.5f;
                    standing = (standing < 0.0f) ? 0.0f : ((standing > 1.0f) ? 1.0f : standing);
                    if (atCorner < topUnits)
                    {
                        if (atCorner <= footUnits)
                        {
                            drawn = floorUnits;
                        }
                        else
                        {
                            const float under = (topUnits - atCorner) * inverseHeight;
                            drawn = floorUnits + (atCorner - floorUnits) * (1.0f - under * under);
                        }
                    }
                }
                // Held to what a texel can say: a bank whose floor lies
                // under the base is drawn at the base.
                float scaled = (drawn - baseUnits) * shareOfOne + 0.5f;
                scaled = (scaled >= 0.0f) ? scaled : 0.0f;
                scaled = (scaled > 65535.0f) ? 65535.0f : scaled;
                texel[1] = static_cast<std::uint16_t>(scaled);
                texel[2] = static_cast<std::uint16_t>(65535.0f * standing * shareOfOne + 0.5f);
                texel[3] = static_cast<std::uint16_t>(65535.0f * shareOfOne + 0.5f);
            }
        }
    }

    // A level of the texture from the one under it: each texel the mean of
    // its two by two, a number at a time, halves rounded up. `from` is the
    // first texel under the first made, and `fromRowTexels` the texels from
    // one row of that level to the next: a piece's own width, or a kept
    // level's whole side.
    void HalveFineTexels(const std::uint16_t* from, int fromRowTexels, int width, int depth, std::uint16_t* outTexels)
    {
        const std::size_t fromRow = static_cast<std::size_t>(fromRowTexels) * static_cast<std::size_t>(kTexelNumbers);
        for (int row = 0; row < depth; row++)
        {
            const std::uint16_t* first = from + static_cast<std::size_t>(2 * row) * fromRow;
            const std::uint16_t* second = first + fromRow;
            std::uint16_t* texel = outTexels + static_cast<std::size_t>(row) * static_cast<std::size_t>(width) *
                                                   static_cast<std::size_t>(kTexelNumbers);
            for (int column = 0; column < width; column++)
            {
                for (int number = 0; number < kTexelNumbers; number++)
                {
                    const int sum = first[number] + first[kTexelNumbers + number] + second[number] +
                                    second[kTexelNumbers + number] + 2;
                    texel[number] = static_cast<std::uint16_t>(sum / 4);
                }
                first += 2 * kTexelNumbers;
                second += 2 * kTexelNumbers;
                texel += kTexelNumbers;
            }
        }
    }
}

float Heightfield::FineWindowReachMetres() const
{
    if (!HasFine())
    {
        return 0.0f;
    }
    return static_cast<float>(spec.fineWindowSamples / 2 - FineRimSamples) * FineSampleMetres();
}

HeightfieldRectangle Heightfield::FineWindow() const
{
    if (!HasFine() || !isFineChosen)
    {
        return HeightfieldRectangle();
    }
    const int side = spec.fineWindowSamples;
    return {FloorDivide(fineCornerX, FinePerDetail), FloorDivide(fineCornerZ, FinePerDetail),
            FloorDivide(fineCornerX + side, FinePerDetail) - 1, FloorDivide(fineCornerZ + side, FinePerDetail) - 1};
}

std::size_t Heightfield::FineCellIndex(int detailX, int detailZ) const
{
    const int cellsSide = spec.fineWindowSamples / FinePerDetail;
    return static_cast<std::size_t>(detailZ & (cellsSide - 1)) * static_cast<std::size_t>(cellsSide) +
           static_cast<std::size_t>(detailX & (cellsSide - 1));
}

int Heightfield::FineSquareSlot(int detailX, int detailZ) const
{
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    return (FloorDivide(detailZ, kCellsASquare) & (squaresSide - 1)) * squaresSide +
           (FloorDivide(detailX, kCellsASquare) & (squaresSide - 1));
}

int Heightfield::FineSquareAcross(int slotAlongAxis, int cornerAlongAxis) const
{
    // The window holds each place of the torus once: the square at a slot
    // is the one of the window's own that wraps to it.
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    const int first = FloorDivide(cornerAlongAxis, FineStepSamples);
    return first + ((slotAlongAxis - first) & (squaresSide - 1));
}

bool Heightfield::IsFineSquareOnHeightfield(int squareX, int squareZ) const
{
    const HeightfieldRectangle cells = SquareCells(squareX, squareZ);
    return cells.maxX >= 0 && cells.maxZ >= 0 && cells.minX < DetailSamplesAcrossX() &&
           cells.minZ < DetailSamplesAcrossZ();
}

bool Heightfield::AreFineSamplesAllWritten(const HeightfieldRectangle& detailSamples) const
{
    // By the squares' own counts: each square the rectangle touches holds
    // as many written samples as the heightfield holds of it at all. So it
    // may answer no where the rectangle's own samples are all written and
    // others of a square it touches are not; it never answers yes wrongly.
    // The rectangle is first held to what the window and the heightfield
    // hold, where nothing else can be written. (Written out, with no
    // std::min or std::max: HeightAt comes through here, and a Debug build
    // makes a call of each.)
    if (!isFineChosen)
    {
        return true;
    }
    const int cellsSide = spec.fineWindowSamples / FinePerDetail;
    const int windowFirstX = fineCornerX / FinePerDetail;
    const int windowFirstZ = fineCornerZ / FinePerDetail;
    const int acrossX = DetailSamplesAcrossX();
    const int acrossZ = DetailSamplesAcrossZ();
    int firstX = (detailSamples.minX > windowFirstX) ? detailSamples.minX : windowFirstX;
    int firstZ = (detailSamples.minZ > windowFirstZ) ? detailSamples.minZ : windowFirstZ;
    int lastX = (detailSamples.maxX < windowFirstX + cellsSide - 1) ? detailSamples.maxX : windowFirstX + cellsSide - 1;
    int lastZ = (detailSamples.maxZ < windowFirstZ + cellsSide - 1) ? detailSamples.maxZ : windowFirstZ + cellsSide - 1;
    firstX = (firstX > 0) ? firstX : 0;
    firstZ = (firstZ > 0) ? firstZ : 0;
    lastX = (lastX < acrossX - 1) ? lastX : acrossX - 1;
    lastZ = (lastZ < acrossZ - 1) ? lastZ : acrossZ - 1;
    if (firstX > lastX || firstZ > lastZ)
    {
        return true;
    }
    // None of them is under zero now, so plain division counts the squares.
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    const std::uint16_t* written = fineSquareWritten.data();
    for (int squareZ = firstZ / kCellsASquare; squareZ <= lastZ / kCellsASquare; squareZ++)
    {
        const int squareLastZ = squareZ * kCellsASquare + kCellsASquare - 1;
        const int heldLastZ = (squareLastZ < acrossZ - 1) ? squareLastZ : acrossZ - 1;
        for (int squareX = firstX / kCellsASquare; squareX <= lastX / kCellsASquare; squareX++)
        {
            const int squareLastX = squareX * kCellsASquare + kCellsASquare - 1;
            const int heldLastX = (squareLastX < acrossX - 1) ? squareLastX : acrossX - 1;
            const int held = (heldLastX - squareX * kCellsASquare + 1) * (heldLastZ - squareZ * kCellsASquare + 1);
            if (written[(squareZ & (squaresSide - 1)) * squaresSide + (squareX & (squaresSide - 1))] != held)
            {
                return false;
            }
        }
    }
    return true;
}

void Heightfield::SetFineShare(int detailX, int detailZ, std::uint8_t share)
{
    const std::size_t cell = FineCellIndex(detailX, detailZ);
    const std::uint8_t was = fineShares[cell];
    fineShares[cell] = share;
    if ((was > 0) == (share > 0))
    {
        return;
    }
    const bool isCome = share > 0;
    finePresentCount += isCome ? 1 : -1;
    std::uint16_t& inSquare = fineSquarePresent[static_cast<std::size_t>(FineSquareSlot(detailX, detailZ))];
    inSquare = static_cast<std::uint16_t>(isCome ? inSquare + 1 : inSquare - 1);
    std::size_t places[4];
    const int count = FineTilesOf(detailX, detailZ, fineTilesSide, places);
    for (int touched = 0; touched < count; touched++)
    {
        FineTile& tile = fineTiles[places[touched]];
        tile.present = static_cast<std::uint16_t>(isCome ? tile.present + 1 : tile.present - 1);
        if (tile.present == 0)
        {
            // Nothing fine lies in it any more: its heights are none again.
            tile = FineTile();
        }
    }
}

std::uint8_t Heightfield::FineShareDrawn(int detailX, int detailZ) const
{
    const HeightfieldRectangle window = FineWindow();
    if (detailX < window.minX || detailX > window.maxX || detailZ < window.minZ || detailZ > window.maxZ)
    {
        return 0;
    }
    const int cellsSide = spec.fineWindowSamples / FinePerDetail;
    const int cellsMask = cellsSide - 1;
    const std::uint8_t share =
        fineShares.data()[static_cast<std::size_t>(detailZ & cellsMask) * static_cast<std::size_t>(cellsSide) +
                          static_cast<std::size_t>(detailX & cellsMask)];
    if (share == 0)
    {
        return 0;
    }
    // Two rings, because a share's ground is smoothed with the ring round
    // it and a pixel's view ray is followed over the ring past that. What
    // the window or the heightfield does not hold cannot be written, and
    // is not waited for.
    const int firstX = std::max(std::max(detailX - 2, window.minX), 0);
    const int firstZ = std::max(std::max(detailZ - 2, window.minZ), 0);
    const int lastX = std::min(std::min(detailX + 2, window.maxX), DetailSamplesAcrossX() - 1);
    const int lastZ = std::min(std::min(detailZ + 2, window.maxZ), DetailSamplesAcrossZ() - 1);
    const std::uint8_t* written = fineWritten.data();
    for (int nearZ = firstZ; nearZ <= lastZ; nearZ++)
    {
        const std::uint8_t* row =
            written + static_cast<std::size_t>(nearZ & cellsMask) * static_cast<std::size_t>(cellsSide);
        for (int nearX = firstX; nearX <= lastX; nearX++)
        {
            if (row[nearX & cellsMask] == 0)
            {
                return 0;
            }
        }
    }
    return share;
}

void Heightfield::FocusFineOn(float x, float z)
{
    if (!HasFine() || !std::isfinite(x) || !std::isfinite(z))
    {
        return;
    }
    fineFocusX = x;
    fineFocusZ = z;
    const int side = spec.fineWindowSamples;
    const float fineMetres = FineSampleMetres();
    // The fine sample under the point, held to what an int counts with room
    // to spare: a camera sent a world away still has a window, with nothing
    // in it.
    const float farthest = 268435456.0f;
    const int centreX = static_cast<int>(std::floor(std::clamp((x - spec.originX) / fineMetres, -farthest, farthest)));
    const int centreZ = static_cast<int>(std::floor(std::clamp((z - spec.originZ) / fineMetres, -farthest, farthest)));
    // The corner that puts the window's middle on the multiple of
    // FineStepSamples nearest the point.
    const int wantedX = FloorToMultiple(centreX - side / 2 + FineStepSamples / 2, FineStepSamples);
    const int wantedZ = FloorToMultiple(centreZ - side / 2 + FineStepSamples / 2, FineStepSamples);
    const int offX = std::abs(centreX - (fineCornerX + side / 2));
    const int offZ = std::abs(centreZ - (fineCornerZ + side / 2));
    if (!isFineChosen || offX >= side || offZ >= side)
    {
        // A jump: nothing the window held lies in it any more.
        fineCornerX = wantedX;
        fineCornerZ = wantedZ;
        isFineChosen = true;
        ClearFine();
        PlaceFineBase(x, z);
        return;
    }
    if (offX > FineStepSamples)
    {
        ScrollFineAlongX(wantedX);
    }
    if (offZ > FineStepSamples)
    {
        ScrollFineAlongZ(wantedZ);
    }
    PlaceFineBase(x, z);
}

void Heightfield::PlaceFineBase(float x, float z)
{
    // The ground under the point, by the samples (a read of four), and what
    // the window must hold round it: FineBaseReachMetres up and down, no
    // lower than the heightfield's lowest and no higher than its samples
    // reach, all in the detail's units. A unit so coarse that the reach
    // both ways is more than 16 bits hold is held to a little under that.
    const float unitsAMetre = 65535.0f / DetailRange();
    const float reach = std::min(FineBaseReachMetres * unitsAMetre, 24000.0f);
    const float ground = SampleToDetail() * SampleValue(x, z);
    const float highest = SampleToDetail() * 65535.0f;
    const float needLow = std::max(ground - reach, 0.0f);
    const float needHigh = std::min(ground + reach, highest);
    const float base = static_cast<float>(fineBaseUnits);
    if (needLow >= base && needHigh <= base + 65535.0f)
    {
        return;
    }
    // Centred on the ground, but never under 0 or past where all of what
    // the samples reach fits: a heightfield whose ground all fits over 0
    // keeps 0 (its texels as before E86).
    const float most = std::max(highest - 65535.0f, 0.0f);
    const std::int32_t placed =
        static_cast<std::int32_t>(std::lround(std::clamp(ground - 32768.0f, 0.0f, std::ceil(most))));
    if (placed == fineBaseUnits)
    {
        return;
    }
    fineBaseUnits = placed;
    // Every written square's texels count from it now: baked whole again,
    // the kept levels with them.
    RepeatFineChanges();
}

void Heightfield::ScrollFineAlongX(int corner)
{
    if (corner == fineCornerX)
    {
        return;
    }
    // No sample moves: the strip that came in lies in the torus where the
    // strip that left lay. So it is the samples that left that are let go,
    // each by its own place, before the corner moves: a tile's count taken
    // off the sample that came in would come off another tile.
    const int side = spec.fineWindowSamples;
    const int before = fineCornerX;
    int leftFirst = before;
    int leftEnd = std::min(corner, before + side);
    int cameFirst = std::max(before + side, corner);
    int cameEnd = corner + side;
    if (corner < before)
    {
        leftFirst = std::max(corner + side, before);
        leftEnd = before + side;
        cameFirst = corner;
        cameEnd = std::min(before, corner + side);
    }
    HeightfieldRectangle left = FineWindow();
    left.minX = FloorDivide(leftFirst, FinePerDetail);
    left.maxX = FloorDivide(leftEnd, FinePerDetail) - 1;
    LetFineSquaresGo(left);
    fineCornerX = corner;
    HeightfieldRectangle cameIn = FineWindow();
    cameIn.minX = FloorDivide(cameFirst, FinePerDetail);
    cameIn.maxX = FloorDivide(cameEnd, FinePerDetail) - 1;
    WantFineSquares(cameIn);
    NoteFineBeyond(cameIn);
}

void Heightfield::ScrollFineAlongZ(int corner)
{
    if (corner == fineCornerZ)
    {
        return;
    }
    const int side = spec.fineWindowSamples;
    const int before = fineCornerZ;
    int leftFirst = before;
    int leftEnd = std::min(corner, before + side);
    int cameFirst = std::max(before + side, corner);
    int cameEnd = corner + side;
    if (corner < before)
    {
        leftFirst = std::max(corner + side, before);
        leftEnd = before + side;
        cameFirst = corner;
        cameEnd = std::min(before, corner + side);
    }
    HeightfieldRectangle left = FineWindow();
    left.minZ = FloorDivide(leftFirst, FinePerDetail);
    left.maxZ = FloorDivide(leftEnd, FinePerDetail) - 1;
    LetFineSquaresGo(left);
    fineCornerZ = corner;
    HeightfieldRectangle cameIn = FineWindow();
    cameIn.minZ = FloorDivide(cameFirst, FinePerDetail);
    cameIn.maxZ = FloorDivide(cameEnd, FinePerDetail) - 1;
    WantFineSquares(cameIn);
    NoteFineBeyond(cameIn);
}

void Heightfield::LetFineSquaresGo(const HeightfieldRectangle& detailSamples)
{
    // Whole squares of the window, as they lie before the corner moves.
    if (IsEmpty(detailSamples))
    {
        return;
    }
    const int side = spec.fineWindowSamples;
    const int mask = side - 1;
    const int cellsSide = side / FinePerDetail;
    const int cellsMask = cellsSide - 1;
    const int squaresSide = side / FineStepSamples;
    std::uint8_t* shares = fineShares.data();
    std::uint8_t* written = fineWritten.data();
    for (int detailZ = detailSamples.minZ; detailZ <= detailSamples.maxZ; detailZ++)
    {
        const std::size_t row = static_cast<std::size_t>(detailZ & cellsMask) * static_cast<std::size_t>(cellsSide);
        for (int detailX = detailSamples.minX; detailX <= detailSamples.maxX; detailX++)
        {
            const std::size_t cell = row + static_cast<std::size_t>(detailX & cellsMask);
            if (shares[cell] != 0)
            {
                SetFineShare(detailX, detailZ, 0);
            }
            written[cell] = 0;
        }
    }
    // Their heights: a row of the strip is one piece of the torus, or two
    // where it lies across the seam.
    const int fineWidth = (detailSamples.maxX - detailSamples.minX + 1) * FinePerDetail;
    const int firstColumn = (detailSamples.minX * FinePerDetail) & mask;
    const int firstPiece = std::min(fineWidth, side - firstColumn);
    std::int32_t* heights = fineHeights.data();
    for (int fineZ = detailSamples.minZ * FinePerDetail; fineZ < (detailSamples.maxZ + 1) * FinePerDetail; fineZ++)
    {
        std::int32_t* line = heights + static_cast<std::size_t>(fineZ & mask) * static_cast<std::size_t>(side);
        std::memset(line + firstColumn, 0, static_cast<std::size_t>(firstPiece) * sizeof(std::int32_t));
        if (fineWidth > firstPiece)
        {
            std::memset(line, 0, static_cast<std::size_t>(fineWidth - firstPiece) * sizeof(std::int32_t));
        }
    }
    for (int squareZ = FloorDivide(detailSamples.minZ, kCellsASquare);
         squareZ <= FloorDivide(detailSamples.maxZ, kCellsASquare); squareZ++)
    {
        for (int squareX = FloorDivide(detailSamples.minX, kCellsASquare);
             squareX <= FloorDivide(detailSamples.maxX, kCellsASquare); squareX++)
        {
            const std::size_t slot = static_cast<std::size_t>(
                (squareZ & (squaresSide - 1)) * squaresSide + (squareX & (squaresSide - 1)));
            fineSquareWritten[slot] = 0;
            fineSquareChanged[slot] = HeightfieldRectangle();
            // Its texels of the levels kept, a level's a square half as
            // many a side as the one under it.
            for (int coarse = 0; coarse < FineTextureLevels - 2; coarse++)
            {
                const int levelSide = side >> (coarse + 2);
                const int texelsASquare = kCellsASquare >> coarse;
                std::uint16_t* level = fineCoarse[coarse].data();
                for (int row = 0; row < texelsASquare; row++)
                {
                    const std::size_t at =
                        (static_cast<std::size_t>((squareZ * texelsASquare + row) & (levelSide - 1)) *
                             static_cast<std::size_t>(levelSide) +
                         static_cast<std::size_t>((squareX * texelsASquare) & (levelSide - 1))) *
                        static_cast<std::size_t>(kTexelNumbers);
                    std::memset(level + at, 0,
                                static_cast<std::size_t>(texelsASquare) * kTexelNumbers * sizeof(std::uint16_t));
                }
            }
            // Once in the renderer's list, however often it leaves before
            // the list is taken; and not at all while every square is to
            // be cleared anyway.
            if (!isFineCleared && (fineSquareListed[slot] & kListedCleared) == 0)
            {
                fineSquareListed[slot] |= kListedCleared;
                clearedFineSquares.push_back(static_cast<int>(slot));
            }
        }
    }
}

void Heightfield::WantFineSquares(const HeightfieldRectangle& detailSamples)
{
    // Every square of the window the rectangle touches is wanted where it
    // lies on the heightfield, and not where it does not: a place of the
    // torus that was wanted for a square that has left is not wanted for
    // one that came in off the heightfield.
    if (IsEmpty(detailSamples))
    {
        return;
    }
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    for (int squareZ = FloorDivide(detailSamples.minZ, kCellsASquare);
         squareZ <= FloorDivide(detailSamples.maxZ, kCellsASquare); squareZ++)
    {
        for (int squareX = FloorDivide(detailSamples.minX, kCellsASquare);
             squareX <= FloorDivide(detailSamples.maxX, kCellsASquare); squareX++)
        {
            const std::size_t slot = static_cast<std::size_t>(
                (squareZ & (squaresSide - 1)) * squaresSide + (squareX & (squaresSide - 1)));
            const std::uint8_t isWanted = IsFineSquareOnHeightfield(squareX, squareZ) ? 1 : 0;
            if (fineSquareWanted[slot] != isWanted)
            {
                fineWantedCount += (isWanted != 0) ? 1 : -1;
                fineSquareWanted[slot] = isWanted;
            }
        }
    }
}

void Heightfield::ClearFine()
{
    if (!HasFine())
    {
        return;
    }
    std::memset(fineHeights.data(), 0, fineHeights.size() * sizeof(std::int32_t));
    std::memset(fineShares.data(), 0, fineShares.size());
    std::memset(fineWritten.data(), 0, fineWritten.size());
    std::memset(fineSquarePresent.data(), 0, fineSquarePresent.size() * sizeof(std::uint16_t));
    std::memset(fineSquareWritten.data(), 0, fineSquareWritten.size() * sizeof(std::uint16_t));
    std::memset(fineSquareWanted.data(), 0, fineSquareWanted.size());
    std::memset(fineSquareListed.data(), 0, fineSquareListed.size());
    for (int coarse = 0; coarse < FineTextureLevels - 2; coarse++)
    {
        std::memset(fineCoarse[coarse].data(), 0, fineCoarse[coarse].size() * sizeof(std::uint16_t));
    }
    for (FineTile& tile : fineTiles)
    {
        tile = FineTile();
    }
    for (HeightfieldRectangle& changed : fineSquareChanged)
    {
        changed = HeightfieldRectangle();
    }
    fineChangedSquares.clear();
    clearedFineSquares.clear();
    isFineCleared = true;
    finePresentCount = 0;
    fineWantedCount = 0;
    if (!isFineChosen)
    {
        return;
    }
    // All of the window that lies on the heightfield is wanted again.
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    for (int slotZ = 0; slotZ < squaresSide; slotZ++)
    {
        const int squareZ = FineSquareAcross(slotZ, fineCornerZ);
        for (int slotX = 0; slotX < squaresSide; slotX++)
        {
            if (IsFineSquareOnHeightfield(FineSquareAcross(slotX, fineCornerX), squareZ))
            {
                fineSquareWanted[static_cast<std::size_t>(slotZ * squaresSide + slotX)] = 1;
                fineWantedCount++;
            }
        }
    }
}

std::vector<HeightfieldRectangle> Heightfield::TakeWantedFine(int most)
{
    std::vector<HeightfieldRectangle> taken;
    if (!HasFine() || !isFineChosen || fineWantedCount == 0 || most <= 0)
    {
        return taken;
    }
    // Every wanted square with how far its middle lies from the last focus,
    // squared, and the place it is kept at.
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    const float squareMetres = static_cast<float>(FineStepSamples) * FineSampleMetres();
    std::vector<std::pair<float, int>> byDistance;
    byDistance.reserve(static_cast<std::size_t>(fineWantedCount));
    for (int slotZ = 0; slotZ < squaresSide; slotZ++)
    {
        const int squareZ = FineSquareAcross(slotZ, fineCornerZ);
        const float offsetZ = spec.originZ + (static_cast<float>(squareZ) + 0.5f) * squareMetres - fineFocusZ;
        for (int slotX = 0; slotX < squaresSide; slotX++)
        {
            const int slot = slotZ * squaresSide + slotX;
            if (fineSquareWanted[static_cast<std::size_t>(slot)] == 0)
            {
                continue;
            }
            const int squareX = FineSquareAcross(slotX, fineCornerX);
            const float offsetX = spec.originX + (static_cast<float>(squareX) + 0.5f) * squareMetres - fineFocusX;
            byDistance.push_back({offsetX * offsetX + offsetZ * offsetZ, slot});
        }
    }
    const std::size_t count = std::min(byDistance.size(), static_cast<std::size_t>(most));
    std::partial_sort(byDistance.begin(), byDistance.begin() + static_cast<std::ptrdiff_t>(count), byDistance.end());
    taken.reserve(count);
    for (std::size_t rank = 0; rank < count; rank++)
    {
        const int slot = byDistance[rank].second;
        taken.push_back(SquareCells(FineSquareAcross(slot % squaresSide, fineCornerX),
                                    FineSquareAcross(slot / squaresSide, fineCornerZ)));
        fineSquareWanted[static_cast<std::size_t>(slot)] = 0;
        fineWantedCount--;
    }
    return taken;
}

void Heightfield::WantFineAgain(const HeightfieldRectangle& detailSamples)
{
    if (!HasFine() || !isFineChosen)
    {
        return;
    }
    const HeightfieldRectangle onHeightfield = {0, 0, DetailSamplesAcrossX() - 1, DetailSamplesAcrossZ() - 1};
    WantFineSquares(CutTo(CutTo(detailSamples, FineWindow()), onHeightfield));
}

bool Heightfield::WriteFine(const HeightfieldRectangle& detailSamples, const std::uint16_t* heights,
                            const std::uint8_t* shares)
{
    // The same heights, widened (E86).
    if (heights == nullptr || IsEmpty(detailSamples))
    {
        return false;
    }
    const std::size_t count =
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxX) - detailSamples.minX + 1) *
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxZ) - detailSamples.minZ + 1) *
        static_cast<std::size_t>(FinePerDetail * FinePerDetail);
    fineWidened.assign(heights, heights + count);
    return WriteWideFine(detailSamples, fineWidened.data(), shares);
}

bool Heightfield::WriteWideFine(const HeightfieldRectangle& detailSamples, const std::int32_t* heights,
                                const std::uint8_t* shares)
{
    if (!HasFine() || !isFineChosen || heights == nullptr || shares == nullptr || IsEmpty(detailSamples))
    {
        return false;
    }
    const HeightfieldRectangle window = FineWindow();
    const HeightfieldRectangle onHeightfield = {0, 0, DetailSamplesAcrossX() - 1, DetailSamplesAcrossZ() - 1};
    const HeightfieldRectangle cut = CutTo(CutTo(detailSamples, window), onHeightfield);
    if (IsEmpty(cut))
    {
        return false;
    }
    const int side = spec.fineWindowSamples;
    const int mask = side - 1;
    const int cellsSide = side / FinePerDetail;
    const int cellsMask = cellsSide - 1;
    const int squaresSide = side / FineStepSamples;
    const int cutWidth = cut.maxX - cut.minX + 1;
    const int cutDepth = cut.maxZ - cut.minZ + 1;
    const std::size_t givenWidth =
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxX) - detailSamples.minX + 1);
    const std::size_t givenFineWidth = givenWidth * static_cast<std::size_t>(FinePerDetail);
    fineWriteMarks.assign(static_cast<std::size_t>(cutWidth) * static_cast<std::size_t>(cutDepth), 0);
    std::uint8_t* marks = fineWriteMarks.data();
    std::int32_t* keptHeights = fineHeights.data();
    std::uint8_t* keptShares = fineShares.data();
    std::uint8_t* keptWritten = fineWritten.data();

    // First what each sample of the rectangle is and was, with a byte kept
    // of what the write found of it.
    for (int detailZ = cut.minZ; detailZ <= cut.maxZ; detailZ++)
    {
        const std::size_t givenRow = static_cast<std::size_t>(static_cast<long long>(detailZ) - detailSamples.minZ);
        const std::size_t cellRow = static_cast<std::size_t>(detailZ & cellsMask) * static_cast<std::size_t>(cellsSide);
        std::uint8_t* markRow =
            marks + static_cast<std::size_t>(detailZ - cut.minZ) * static_cast<std::size_t>(cutWidth);
        for (int detailX = cut.minX; detailX <= cut.maxX; detailX++)
        {
            const std::size_t givenColumn =
                static_cast<std::size_t>(static_cast<long long>(detailX) - detailSamples.minX);
            const std::size_t cell = cellRow + static_cast<std::size_t>(detailX & cellsMask);
            std::uint8_t mark = 0;
            if (keptWritten[cell] == 0)
            {
                keptWritten[cell] = 1;
                fineSquareWritten[static_cast<std::size_t>(FineSquareSlot(detailX, detailZ))]++;
                mark |= kWriteIsNew;
            }
            // Its four rows of four: a detail sample's columns never lie
            // across the torus' seam.
            const std::int32_t* from =
                heights + givenRow * static_cast<std::size_t>(FinePerDetail) * givenFineWidth +
                givenColumn * static_cast<std::size_t>(FinePerDetail);
            std::int32_t* to =
                keptHeights +
                static_cast<std::size_t>((detailZ * FinePerDetail) & mask) * static_cast<std::size_t>(side) +
                static_cast<std::size_t>((detailX * FinePerDetail) & mask);
            std::int32_t lowest = 2147483647;
            std::int32_t highest = -2147483647 - 1;
            bool isChanged = false;
            for (int row = 0; row < FinePerDetail; row++)
            {
                for (int column = 0; column < FinePerDetail; column++)
                {
                    const std::int32_t height = from[column];
                    if (to[column] != height)
                    {
                        to[column] = height;
                        isChanged = true;
                    }
                    lowest = (height < lowest) ? height : lowest;
                    highest = (height > highest) ? height : highest;
                }
                from += givenFineWidth;
                to += side;
            }
            if (isChanged)
            {
                mark |= kWriteChanged;
            }
            const std::uint8_t share = shares[givenRow * givenWidth + givenColumn];
            const std::uint8_t was = keptShares[cell];
            if (share != was)
            {
                mark |= kWriteShared;
                if (was == 0)
                {
                    mark |= kWriteCome;
                }
                SetFineShare(detailX, detailZ, share);
            }
            if (share > 0)
            {
                // Each tile it touches takes in the sixteen.
                std::size_t places[4];
                const int count = FineTilesOf(detailX, detailZ, fineTilesSide, places);
                for (int touched = 0; touched < count; touched++)
                {
                    FineTile& tile = fineTiles[places[touched]];
                    tile.lowest = (lowest < tile.lowest) ? lowest : tile.lowest;
                    tile.highest = (highest > tile.highest) ? highest : tile.highest;
                }
            }
            markRow[detailX - cut.minX] = mark;
        }
    }

    // Then, with every share of the call in place, what is to be baked
    // again; so the order the rectangle's samples are walked in changes
    // nothing. A share that changed with the ring round it (they are
    // smoothed with it), as heights that changed near a share; a share
    // that came with the two rings round it (their heights are read from
    // now on, and may never have been sent), as a sample written for the
    // first time near a share (the shares round it may be drawn from now
    // on). Ground with no share within two of it sends nothing.
    const HeightfieldRectangle reach = CutTo(GrownBy(cut, 2), window);
    const bool isShareNear = finePresentCount > 0 &&
                             IsAnySetIn(reach, keptShares, cellsSide, fineSquarePresent.data(), squaresSide);
    HeightfieldRectangle comeBox;
    HeightfieldRectangle shareBox;
    HeightfieldRectangle heightBox;
    HeightfieldRectangle newBox;
    for (int detailZ = cut.minZ; detailZ <= cut.maxZ; detailZ++)
    {
        const std::uint8_t* markRow =
            marks + static_cast<std::size_t>(detailZ - cut.minZ) * static_cast<std::size_t>(cutWidth);
        for (int detailX = cut.minX; detailX <= cut.maxX; detailX++)
        {
            const std::uint8_t mark = markRow[detailX - cut.minX];
            if (mark == 0)
            {
                continue;
            }
            if ((mark & kWriteCome) != 0)
            {
                TakeIn(comeBox, detailX, detailZ);
            }
            else if ((mark & kWriteShared) != 0)
            {
                TakeIn(shareBox, detailX, detailZ);
            }
            if ((mark & (kWriteIsNew | kWriteChanged)) == 0 || !isShareNear)
            {
                continue;
            }
            // A share within two of it: its own, or one of the 24 round it
            // that the window holds.
            bool hasShareNear = false;
            const int firstX = (detailX - 2 > window.minX) ? detailX - 2 : window.minX;
            const int firstZ = (detailZ - 2 > window.minZ) ? detailZ - 2 : window.minZ;
            const int lastX = (detailX + 2 < window.maxX) ? detailX + 2 : window.maxX;
            const int lastZ = (detailZ + 2 < window.maxZ) ? detailZ + 2 : window.maxZ;
            for (int nearZ = firstZ; nearZ <= lastZ && !hasShareNear; nearZ++)
            {
                const std::uint8_t* shareRow =
                    keptShares + static_cast<std::size_t>(nearZ & cellsMask) * static_cast<std::size_t>(cellsSide);
                for (int nearX = firstX; nearX <= lastX; nearX++)
                {
                    if (shareRow[nearX & cellsMask] != 0)
                    {
                        hasShareNear = true;
                        break;
                    }
                }
            }
            if (!hasShareNear)
            {
                continue;
            }
            if ((mark & kWriteIsNew) != 0)
            {
                TakeIn(newBox, detailX, detailZ);
            }
            else
            {
                TakeIn(heightBox, detailX, detailZ);
            }
        }
    }
    const HeightfieldRectangle box =
        JoinedWith(GrownBy(JoinedWith(shareBox, heightBox), 1), GrownBy(JoinedWith(comeBox, newBox), 2));
    if (!IsEmpty(box))
    {
        NoteFineChange(box);
    }
    return true;
}

void Heightfield::ReadFine(const HeightfieldRectangle& detailSamples, std::uint16_t* outHeights,
                           std::uint8_t* outShares, std::uint8_t* outWritten) const
{
    // Read wide, then held to 16 bits (E86).
    if (outHeights == nullptr || IsEmpty(detailSamples))
    {
        ReadWideFine(detailSamples, nullptr, outShares, outWritten);
        return;
    }
    const std::size_t count =
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxX) - detailSamples.minX + 1) *
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxZ) - detailSamples.minZ + 1) *
        static_cast<std::size_t>(FinePerDetail * FinePerDetail);
    fineWidened.resize(count);
    ReadWideFine(detailSamples, fineWidened.data(), outShares, outWritten);
    for (std::size_t index = 0; index < count; index++)
    {
        const std::int32_t height = fineWidened[index];
        outHeights[index] = static_cast<std::uint16_t>((height < 0) ? 0 : ((height > 65535) ? 65535 : height));
    }
}

void Heightfield::ReadWideFine(const HeightfieldRectangle& detailSamples, std::int32_t* outHeights,
                               std::uint8_t* outShares, std::uint8_t* outWritten) const
{
    if (IsEmpty(detailSamples))
    {
        return;
    }
    const std::size_t givenWidth =
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxX) - detailSamples.minX + 1);
    const std::size_t givenDepth =
        static_cast<std::size_t>(static_cast<long long>(detailSamples.maxZ) - detailSamples.minZ + 1);
    const std::size_t givenFineWidth = givenWidth * static_cast<std::size_t>(FinePerDetail);
    // What the window does not hold answers none.
    if (outHeights != nullptr)
    {
        std::memset(outHeights, 0,
                    givenFineWidth * givenDepth * static_cast<std::size_t>(FinePerDetail) * sizeof(std::int32_t));
    }
    if (outShares != nullptr)
    {
        std::memset(outShares, 0, givenWidth * givenDepth);
    }
    if (outWritten != nullptr)
    {
        std::memset(outWritten, 0, givenWidth * givenDepth);
    }
    if (!HasFine() || !isFineChosen)
    {
        return;
    }
    const HeightfieldRectangle cut = CutTo(detailSamples, FineWindow());
    if (IsEmpty(cut))
    {
        return;
    }
    const int side = spec.fineWindowSamples;
    const int mask = side - 1;
    const int cellsSide = side / FinePerDetail;
    const int cellsMask = cellsSide - 1;
    const std::int32_t* keptHeights = fineHeights.data();
    const std::uint8_t* keptShares = fineShares.data();
    const std::uint8_t* keptWritten = fineWritten.data();
    for (int detailZ = cut.minZ; detailZ <= cut.maxZ; detailZ++)
    {
        const std::size_t givenRow = static_cast<std::size_t>(static_cast<long long>(detailZ) - detailSamples.minZ);
        const std::size_t cellRow = static_cast<std::size_t>(detailZ & cellsMask) * static_cast<std::size_t>(cellsSide);
        for (int detailX = cut.minX; detailX <= cut.maxX; detailX++)
        {
            const std::size_t givenColumn =
                static_cast<std::size_t>(static_cast<long long>(detailX) - detailSamples.minX);
            const std::size_t cell = cellRow + static_cast<std::size_t>(detailX & cellsMask);
            if (outHeights != nullptr)
            {
                const std::int32_t* from =
                    keptHeights +
                    static_cast<std::size_t>((detailZ * FinePerDetail) & mask) * static_cast<std::size_t>(side) +
                    static_cast<std::size_t>((detailX * FinePerDetail) & mask);
                std::int32_t* to = outHeights + givenRow * static_cast<std::size_t>(FinePerDetail) * givenFineWidth +
                                    givenColumn * static_cast<std::size_t>(FinePerDetail);
                for (int row = 0; row < FinePerDetail; row++)
                {
                    for (int column = 0; column < FinePerDetail; column++)
                    {
                        to[column] = from[column];
                    }
                    from += side;
                    to += givenFineWidth;
                }
            }
            if (outShares != nullptr)
            {
                outShares[givenRow * givenWidth + givenColumn] = keptShares[cell];
            }
            if (outWritten != nullptr)
            {
                outWritten[givenRow * givenWidth + givenColumn] = keptWritten[cell];
            }
        }
    }
}

bool Heightfield::HasFineShareIn(const HeightfieldRectangle& detailSamples) const
{
    if (!HasFine() || !isFineChosen || finePresentCount == 0)
    {
        return false;
    }
    return IsAnySetIn(CutTo(detailSamples, FineWindow()), fineShares.data(), spec.fineWindowSamples / FinePerDetail,
                      fineSquarePresent.data(), spec.fineWindowSamples / FineStepSamples);
}

bool Heightfield::HasFineWrittenIn(const HeightfieldRectangle& detailSamples) const
{
    if (!HasFine() || !isFineChosen)
    {
        return false;
    }
    return IsAnySetIn(CutTo(detailSamples, FineWindow()), fineWritten.data(), spec.fineWindowSamples / FinePerDetail,
                      fineSquareWritten.data(), spec.fineWindowSamples / FineStepSamples);
}

void Heightfield::ForgetFine(const HeightfieldRectangle& detailSamples)
{
    if (!HasFine() || !isFineChosen)
    {
        return;
    }
    const HeightfieldRectangle window = FineWindow();
    const HeightfieldRectangle cells = CutTo(detailSamples, window);
    if (IsEmpty(cells))
    {
        return;
    }
    const int side = spec.fineWindowSamples;
    const int mask = side - 1;
    const int cellsSide = side / FinePerDetail;
    const int cellsMask = cellsSide - 1;
    // A share within two of the rectangle is no longer drawn once a sample
    // beside it is unwritten: asked before anything is forgotten, since the
    // shares in the rectangle go too.
    const HeightfieldRectangle reach = CutTo(GrownBy(cells, 2), window);
    const bool wasShareNear = finePresentCount > 0 &&
                              IsAnySetIn(reach, fineShares.data(), cellsSide, fineSquarePresent.data(),
                                         side / FineStepSamples);
    std::int32_t* heights = fineHeights.data();
    std::uint8_t* shares = fineShares.data();
    std::uint8_t* written = fineWritten.data();
    for (int detailZ = cells.minZ; detailZ <= cells.maxZ; detailZ++)
    {
        const std::size_t row = static_cast<std::size_t>(detailZ & cellsMask) * static_cast<std::size_t>(cellsSide);
        for (int detailX = cells.minX; detailX <= cells.maxX; detailX++)
        {
            const std::size_t cell = row + static_cast<std::size_t>(detailX & cellsMask);
            if (shares[cell] != 0)
            {
                SetFineShare(detailX, detailZ, 0);
            }
            if (written[cell] != 0)
            {
                // Unwritten again, and of no height: a sample that is not
                // written is none in all the window holds of it, as one
                // that came in is, so a renderer whose copy is new misses
                // nothing where no square is noted for it.
                written[cell] = 0;
                fineSquareWritten[static_cast<std::size_t>(FineSquareSlot(detailX, detailZ))]--;
                std::int32_t* line =
                    heights +
                    static_cast<std::size_t>((detailZ * FinePerDetail) & mask) * static_cast<std::size_t>(side) +
                    static_cast<std::size_t>((detailX * FinePerDetail) & mask);
                for (int fineRow = 0; fineRow < FinePerDetail; fineRow++)
                {
                    for (int fineColumn = 0; fineColumn < FinePerDetail; fineColumn++)
                    {
                        line[fineColumn] = 0;
                    }
                    line += side;
                }
            }
        }
    }
    if (wasShareNear)
    {
        NoteFineChange(reach);
    }
}

void Heightfield::SetBank(const HeightfieldBank& givenBank)
{
    // Its three shares of light are held to the 0 to 1 they are, and one
    // that is no number is none: the renderer mixes the sun by them, and
    // past 1 it would take the sun below none, which draws black.
    HeightfieldBank newBank = givenBank;
    newBank.shadow = HeldShare(givenBank.shadow);
    newBank.shade = HeldShare(givenBank.shade);
    newBank.faceShade = HeldShare(givenBank.faceShade);
    const bool isSame = newBank.floorMetres == bank.floorMetres && newBank.footMetres == bank.footMetres &&
                        newBank.topMetres == bank.topMetres && newBank.shadow == bank.shadow &&
                        newBank.shade == bank.shade && newBank.faceShade == bank.faceShade &&
                        newBank.faceGain == bank.faceGain;
    bank = newBank;
    if (isSame || !HasFine() || !isFineChosen)
    {
        return;
    }
    // Every sample with a share is baked again: a square that holds one,
    // whole.
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    for (int slotZ = 0; slotZ < squaresSide; slotZ++)
    {
        for (int slotX = 0; slotX < squaresSide; slotX++)
        {
            if (fineSquarePresent[static_cast<std::size_t>(slotZ * squaresSide + slotX)] != 0)
            {
                NoteFineChange(SquareCells(FineSquareAcross(slotX, fineCornerX), FineSquareAcross(slotZ, fineCornerZ)));
            }
        }
    }
}

void Heightfield::SetFineNodes(float reachMetres, int most)
{
    fineReachMetres = (std::isfinite(reachMetres) && reachMetres > 0.0f) ? reachMetres : 0.0f;
    mostFineNodes = std::clamp(most, 0, MaximumFineNodes);
}

void Heightfield::NoteFineChange(const HeightfieldRectangle& box)
{
    // A box that holds one of the heightfield's outermost detail samples
    // reaches kCellsBeyond samples past that side with it. The texels
    // there hold the edge's heights (BakeFineSamples), which are those
    // outermost samples' own and change with them, and nothing is ever
    // written there to note them.
    HeightfieldRectangle reached = box;
    if (!IsEmpty(reached))
    {
        const int lastX = DetailSamplesAcrossX() - 1;
        const int lastZ = DetailSamplesAcrossZ() - 1;
        if (reached.minX <= 0 && reached.maxX >= 0)
        {
            reached.minX = std::min(reached.minX, -kCellsBeyond);
        }
        if (reached.minX <= lastX && reached.maxX >= lastX)
        {
            reached.maxX = std::max(reached.maxX, lastX + kCellsBeyond);
        }
        if (reached.minZ <= 0 && reached.maxZ >= 0)
        {
            reached.minZ = std::min(reached.minZ, -kCellsBeyond);
        }
        if (reached.minZ <= lastZ && reached.maxZ >= lastZ)
        {
            reached.maxZ = std::max(reached.maxZ, lastZ + kCellsBeyond);
        }
    }
    // A box a square, never a list of joined rectangles: a frame bakes at
    // the most the squares it wrote and their neighbours' edges, and a bake
    // works in one square's room.
    const HeightfieldRectangle cells = CutTo(reached, FineWindow());
    if (IsEmpty(cells))
    {
        return;
    }
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    for (int squareZ = FloorDivide(cells.minZ, kCellsASquare); squareZ <= FloorDivide(cells.maxZ, kCellsASquare);
         squareZ++)
    {
        for (int squareX = FloorDivide(cells.minX, kCellsASquare); squareX <= FloorDivide(cells.maxX, kCellsASquare);
             squareX++)
        {
            const std::size_t slot = static_cast<std::size_t>(
                (squareZ & (squaresSide - 1)) * squaresSide + (squareX & (squaresSide - 1)));
            fineSquareChanged[slot] = JoinedWith(fineSquareChanged[slot], CutTo(cells, SquareCells(squareX, squareZ)));
            if ((fineSquareListed[slot] & kListedChanged) == 0)
            {
                fineSquareListed[slot] |= kListedChanged;
                fineChangedSquares.push_back(static_cast<int>(slot));
            }
        }
    }
}

void Heightfield::NoteFineBeyond(const HeightfieldRectangle& cameIn)
{
    // Samples past the heightfield's side have the edge's heights in their
    // texels, kCellsBeyond samples out (BakeFineSamples). A write notes
    // them with the outermost samples it changes (NoteFineChange); but
    // where the window comes to hold them only now, beside ground it held
    // already and that has a share, no write is coming to note them. So
    // those of a strip that came in are noted here, a square's at a time,
    // where a share lies within kCellsBeyond of them. Ground with no share
    // near sends nothing, as everywhere.
    if (finePresentCount == 0 || IsEmpty(cameIn))
    {
        return;
    }
    const HeightfieldRectangle window = FineWindow();
    const int lastX = DetailSamplesAcrossX() - 1;
    const int lastZ = DetailSamplesAcrossZ() - 1;
    // The four bands round the heightfield: the two past its sides along X
    // with the corners, and the two past its sides along Z between them.
    const HeightfieldRectangle bands[4] = {{-kCellsBeyond, -kCellsBeyond, -1, lastZ + kCellsBeyond},
                                           {lastX + 1, -kCellsBeyond, lastX + kCellsBeyond, lastZ + kCellsBeyond},
                                           {0, -kCellsBeyond, lastX, -1},
                                           {0, lastZ + 1, lastX, lastZ + kCellsBeyond}};
    const int cellsSide = spec.fineWindowSamples / FinePerDetail;
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    for (const HeightfieldRectangle& band : bands)
    {
        const HeightfieldRectangle beyond = CutTo(cameIn, band);
        if (IsEmpty(beyond))
        {
            continue;
        }
        for (int squareZ = FloorDivide(beyond.minZ, kCellsASquare); squareZ <= FloorDivide(beyond.maxZ, kCellsASquare);
             squareZ++)
        {
            for (int squareX = FloorDivide(beyond.minX, kCellsASquare);
                 squareX <= FloorDivide(beyond.maxX, kCellsASquare); squareX++)
            {
                const HeightfieldRectangle part = CutTo(beyond, SquareCells(squareX, squareZ));
                if (IsAnySetIn(CutTo(GrownBy(part, kCellsBeyond), window), fineShares.data(), cellsSide,
                               fineSquarePresent.data(), squaresSide))
                {
                    NoteFineChange(part);
                }
            }
        }
    }
}

Heightfield::FineChanges Heightfield::TakeFineChanges()
{
    FineChanges changes;
    if (!HasFine())
    {
        return changes;
    }
    changes.isCleared = isFineCleared;
    isFineCleared = false;
    changes.clearedSquares = clearedFineSquares;
    for (int slot : clearedFineSquares)
    {
        fineSquareListed[static_cast<std::size_t>(slot)] &= static_cast<std::uint8_t>(~kListedCleared);
    }
    clearedFineSquares.clear();
    // A square that left the window after it changed has an empty box: its
    // place stays in the list until now and hands out nothing.
    const HeightfieldRectangle window = FineWindow();
    changes.rectangles.reserve(fineChangedSquares.size());
    for (int slot : fineChangedSquares)
    {
        fineSquareListed[static_cast<std::size_t>(slot)] &= static_cast<std::uint8_t>(~kListedChanged);
        HeightfieldRectangle& changed = fineSquareChanged[static_cast<std::size_t>(slot)];
        const HeightfieldRectangle cells = CutTo(changed, window);
        if (!IsEmpty(cells))
        {
            changes.rectangles.push_back(cells);
        }
        changed = HeightfieldRectangle();
    }
    fineChangedSquares.clear();
    return changes;
}

void Heightfield::RepeatFineChanges()
{
    if (!HasFine() || !isFineChosen)
    {
        return;
    }
    // A copy that is new holds nothing, so the levels kept here from the
    // bakes for the copy before are none again with it: a bake halves its
    // upper levels from them, and they must be that copy's own. Each square
    // noted below is baked whole, which makes its levels anew; a square
    // with no written sample holds no height and no share, and is none in
    // a new copy already, but for the edge's heights past the heightfield's
    // side beside a square that is noted, which the note reaches
    // (NoteFineChange).
    for (int coarse = 0; coarse < FineTextureLevels - 2; coarse++)
    {
        std::memset(fineCoarse[coarse].data(), 0, fineCoarse[coarse].size() * sizeof(std::uint16_t));
    }
    const int squaresSide = spec.fineWindowSamples / FineStepSamples;
    for (int slotZ = 0; slotZ < squaresSide; slotZ++)
    {
        for (int slotX = 0; slotX < squaresSide; slotX++)
        {
            if (fineSquareWritten[static_cast<std::size_t>(slotZ * squaresSide + slotX)] != 0)
            {
                NoteFineChange(SquareCells(FineSquareAcross(slotX, fineCornerX), FineSquareAcross(slotZ, fineCornerZ)));
            }
        }
    }
}

void Heightfield::BakeFine(const HeightfieldRectangle& detailSamples, FineTexels& outTexels)
{
    outTexels.pieces.clear();
    HeightfieldRectangle cells;
    if (HasFine() && isFineChosen)
    {
        cells = CutTo(detailSamples, FineWindow());
    }
    if (IsEmpty(cells))
    {
        outTexels.texels.clear();
        return;
    }
    cells = CutTo(cells, SquareCells(FloorDivide(cells.minX, kCellsASquare), FloorDivide(cells.minZ, kCellsASquare)));
    const int side = spec.fineWindowSamples;
    const int cellsWidth = cells.maxX - cells.minX + 1;
    const int cellsDepth = cells.maxZ - cells.minZ + 1;

    // The shares as drawn, a byte a detail sample of the rectangle. Mostly
    // a game writes a square whole as it comes in: then the squares' own
    // counts say that everything round the rectangle is written, and every
    // share is drawn as it is.
    std::uint8_t* drawn = fineBake.shares.data();
    const bool isAllWritten = AreFineSamplesAllWritten(GrownBy(cells, 2));
    const int cellsSide = side / FinePerDetail;
    const std::uint8_t* shares = fineShares.data();
    for (int detailZ = cells.minZ; detailZ <= cells.maxZ; detailZ++)
    {
        const std::uint8_t* shareRow =
            shares + static_cast<std::size_t>(detailZ & (cellsSide - 1)) * static_cast<std::size_t>(cellsSide);
        std::uint8_t* drawnRow =
            drawn + static_cast<std::size_t>(detailZ - cells.minZ) * static_cast<std::size_t>(cellsWidth);
        for (int detailX = cells.minX; detailX <= cells.maxX; detailX++)
        {
            drawnRow[detailX - cells.minX] =
                isAllWritten ? shareRow[detailX & (cellsSide - 1)] : FineShareDrawn(detailX, detailZ);
        }
    }

    // Where each level's texels lie, counted across the heightfield: a
    // texel of level L is two to the L fine samples a side.
    int firstX[FineTextureLevels];
    int firstZ[FineTextureLevels];
    int widths[FineTextureLevels];
    int depths[FineTextureLevels];
    std::size_t total = 0;
    outTexels.pieces.resize(static_cast<std::size_t>(FineTextureLevels));
    for (int level = 0; level < FineTextureLevels; level++)
    {
        const int samplesATexel = 1 << level;
        firstX[level] = FloorDivide(cells.minX * FinePerDetail, samplesATexel);
        firstZ[level] = FloorDivide(cells.minZ * FinePerDetail, samplesATexel);
        widths[level] = FloorDivide(cells.maxX * FinePerDetail + FinePerDetail - 1, samplesATexel) - firstX[level] + 1;
        depths[level] = FloorDivide(cells.maxZ * FinePerDetail + FinePerDetail - 1, samplesATexel) - firstZ[level] + 1;
        const int levelSide = side >> level;
        FineTexels::Piece& piece = outTexels.pieces[static_cast<std::size_t>(level)];
        piece.level = level;
        piece.x = firstX[level] & (levelSide - 1);
        piece.z = firstZ[level] & (levelSide - 1);
        piece.width = widths[level];
        piece.height = depths[level];
        piece.first = total;
        total += static_cast<std::size_t>(widths[level]) * static_cast<std::size_t>(depths[level]) *
                 static_cast<std::size_t>(kTexelNumbers);
    }
    // Every number of it is written below, so nothing is emptied first: a
    // vector kept from one bake to the next is not filled anew each time.
    outTexels.texels.resize(total);
    std::uint16_t* texels = outTexels.texels.data();

    // The first level baked, and the two above it halved from it.
    BakeFineSamples(fineHeights.data(), side, fineCornerX, fineCornerZ, DetailSamplesAcrossX() * FinePerDetail,
                    DetailSamplesAcrossZ() * FinePerDetail, cells.minX * FinePerDetail, cells.minZ * FinePerDetail,
                    cellsWidth * FinePerDetail, cellsDepth * FinePerDetail, drawn, cellsWidth, BankUnitsOf(bank, spec),
                    fineBaseUnits, fineBake.block.data(), fineBake.middles.data(), fineBake.corners.data(), fineBake.smoothed.data(),
                    texels + outTexels.pieces[0].first);
    LiftFineTexels(cells, texels + outTexels.pieces[0].first);
    HalveFineTexels(texels + outTexels.pieces[0].first, widths[0], widths[1], depths[1],
                    texels + outTexels.pieces[1].first);
    HalveFineTexels(texels + outTexels.pieces[1].first, widths[1], widths[2], depths[2],
                    texels + outTexels.pieces[2].first);
    // The third level, a texel a detail sample, is kept, and each level
    // above it is halved from the one under it as kept and kept in turn: no
    // level is stale and none is baked twice. A square's texels never lie
    // across the texture's seam, at any level, so the two by two under a
    // rectangle's texels are whole rows of the kept level, one after the
    // other.
    for (int level = 2; level < FineTextureLevels; level++)
    {
        const int levelSide = side >> level;
        std::uint16_t* piece = texels + outTexels.pieces[static_cast<std::size_t>(level)].first;
        if (level > 2)
        {
            const int underSide = side >> (level - 1);
            const std::uint16_t* under =
                fineCoarse[level - 3].data() +
                (static_cast<std::size_t>((2 * firstZ[level]) & (underSide - 1)) * static_cast<std::size_t>(underSide) +
                 static_cast<std::size_t>((2 * firstX[level]) & (underSide - 1))) *
                    static_cast<std::size_t>(kTexelNumbers);
            HalveFineTexels(under, underSide, widths[level], depths[level], piece);
        }
        std::uint16_t* kept = fineCoarse[level - 2].data();
        const std::size_t rowNumbers =
            static_cast<std::size_t>(widths[level]) * static_cast<std::size_t>(kTexelNumbers);
        for (int row = 0; row < depths[level]; row++)
        {
            std::uint16_t* to = kept + (static_cast<std::size_t>((firstZ[level] + row) & (levelSide - 1)) *
                                            static_cast<std::size_t>(levelSide) +
                                        static_cast<std::size_t>(firstX[level] & (levelSide - 1))) *
                                           static_cast<std::size_t>(kTexelNumbers);
            std::memcpy(to, piece + static_cast<std::size_t>(row) * rowNumbers, rowNumbers * sizeof(std::uint16_t));
        }
    }
}

void Heightfield::LiftFineTexels(const HeightfieldRectangle& cells, std::uint16_t* texels) const
{
    const HeightfieldRiseLine line(spec);
    if (!line.IsAny())
    {
        return;
    }
    const float fineMetres = FineSampleMetres();
    const float apart = spec.detailSampleMetres;
    const float metresAUnit = DetailRange() / 65535.0f;
    const float baseMetres = static_cast<float>(fineBaseUnits) * metresAUnit;
    const int width = (cells.maxX - cells.minX + 1) * FinePerDetail;
    const int depth = (cells.maxZ - cells.minZ + 1) * FinePerDetail;
    const float firstX = spec.originX + static_cast<float>(cells.minX) * apart;
    const float firstZ = spec.originZ + static_cast<float>(cells.minZ) * apart;
    const float halfX = 0.5f * static_cast<float>(width) * fineMetres;
    const float halfZ = 0.5f * static_cast<float>(depth) * fineMetres;
    if (line.InsideAt(firstX + halfX, firstZ + halfZ) < -(halfX + halfZ + apart))
    {
        return;
    }
    for (int row = 0; row < depth; row++)
    {
        const float cornerZ = firstZ + static_cast<float>(row) * fineMetres;
        std::uint16_t* texel = texels + static_cast<std::size_t>(row) * static_cast<std::size_t>(width) *
                                            static_cast<std::size_t>(kTexelNumbers);
        for (int column = 0; column < width; column++, texel += kTexelNumbers)
        {
            const float cornerX = firstX + static_cast<float>(column) * fineMetres;
            const float middleX = cornerX + 0.5f * fineMetres;
            const float middleZ = cornerZ + 0.5f * fineMetres;
            // The sample's own by the rise at its middle; its corner's, which
            // holds the spline over the sixteen round it banked, by the same
            // spline over the rise, as much as the share it is weighed by.
            const float own = line.Lift(middleX, middleZ, line.At(middleX, middleZ), apart,
                                        baseMetres + static_cast<float>(texel[0]) * metresAUnit) /
                              metresAUnit;
            texel[0] = static_cast<std::uint16_t>(std::min(static_cast<float>(texel[0]) + own + 0.5f, 65535.0f));
            if (texel[3] == 0)
            {
                continue;
            }
            const float share = static_cast<float>(texel[3]) / 65535.0f;
            const float corner = line.Lift(cornerX, cornerZ, line.SplineAt(cornerX, cornerZ, fineMetres), apart,
                                           baseMetres + static_cast<float>(texel[1]) / share * metresAUnit) /
                                 metresAUnit;
            texel[1] = static_cast<std::uint16_t>(std::min(static_cast<float>(texel[1]) + corner * share + 0.5f, 65535.0f));
        }
    }
}

int Heightfield::FineTilePresent(int tileX, int tileZ) const
{
    if (!HasFine() || !isFineChosen)
    {
        return 0;
    }
    // A tile the window does not touch holds nothing; the table is a torus
    // and would answer with another tile's count.
    const HeightfieldRectangle window = FineWindow();
    const long long firstX = static_cast<long long>(tileX) * FineTileCells;
    const long long firstZ = static_cast<long long>(tileZ) * FineTileCells;
    if (firstX + FineTileCells < window.minX || firstX > window.maxX || firstZ + FineTileCells < window.minZ ||
        firstZ > window.maxZ)
    {
        return 0;
    }
    const int mask = fineTilesSide - 1;
    return fineTiles[static_cast<std::size_t>(tileZ & mask) * static_cast<std::size_t>(fineTilesSide) +
                     static_cast<std::size_t>(tileX & mask)]
        .present;
}

bool Heightfield::FineTileHeights(int tileX, int tileZ, float& outLowest, float& outHighest) const
{
    if (!HasFine())
    {
        return false;
    }
    // Its eleven by eleven detail samples, those off the heightfield its
    // edge's, as the detail is read everywhere.
    const int chunkSide = spec.detailChunkSamples;
    const long long acrossX = DetailSamplesAcrossX();
    const long long acrossZ = DetailSamplesAcrossZ();
    std::int32_t lowest = 2147483647;
    std::int32_t highest = -2147483647 - 1;
    for (int stepZ = 0; stepZ <= FineTileCells; stepZ++)
    {
        const int placeZ = static_cast<int>(
            std::clamp(static_cast<long long>(tileZ) * FineTileCells + stepZ, 0LL, acrossZ - 1));
        for (int stepX = 0; stepX <= FineTileCells; stepX++)
        {
            const int placeX = static_cast<int>(
                std::clamp(static_cast<long long>(tileX) * FineTileCells + stepX, 0LL, acrossX - 1));
            const int chunkIndex = (placeZ / chunkSide) * detailChunksX + placeX / chunkSide;
            const std::uint16_t* grid = DetailOf(chunkIndex);
            if (grid == nullptr)
            {
                return false;
            }
            const std::int32_t value =
                detailBases[static_cast<std::size_t>(chunkIndex)] +
                grid[static_cast<std::size_t>(placeZ % chunkSide) * static_cast<std::size_t>(chunkSide) +
                     static_cast<std::size_t>(placeX % chunkSide)];
            lowest = std::min(lowest, value);
            highest = std::max(highest, value);
        }
    }
    if (FineTilePresent(tileX, tileZ) > 0)
    {
        const int mask = fineTilesSide - 1;
        const FineTile& tile =
            fineTiles[static_cast<std::size_t>(tileZ & mask) * static_cast<std::size_t>(fineTilesSide) +
                      static_cast<std::size_t>(tileX & mask)];
        lowest = std::min(lowest, tile.lowest);
        highest = std::max(highest, tile.highest);
    }
    outLowest = spec.lowest + DetailRange() * static_cast<float>(lowest) / 65535.0f;
    outHighest = spec.lowest + DetailRange() * static_cast<float>(highest) / 65535.0f;
    return true;
}

float Heightfield::FineAt(float x, float z, float& outUnits, float& outTop) const
{
    if (!isFineChosen)
    {
        return 0.0f;
    }
    // The point in fine samples from the origin's corner. Every sample it
    // would read must lie in the window: the five by five heights from two
    // before the sample it lies in, and the four detail samples round it.
    // Both are so from two samples inside the window's sides, asked of the
    // floats first, so that a point far off, or one that is no number, is
    // never made a whole number. A point outside answers the detail's
    // height, never the torus' far side.
    const int side = spec.fineWindowSamples;
    const float fineMetres = FineSampleMetres();
    const float placeX = (x - spec.originX) / fineMetres;
    const float placeZ = (z - spec.originZ) / fineMetres;
    const float cornerX = static_cast<float>(fineCornerX);
    const float cornerZ = static_cast<float>(fineCornerZ);
    const float across = static_cast<float>(side);
    if (!(placeX >= cornerX && placeX < cornerX + across && placeZ >= cornerZ && placeZ < cornerZ + across))
    {
        return 0.0f;
    }
    const float floorX = std::floor(placeX);
    const float floorZ = std::floor(placeZ);
    const int fineX = static_cast<int>(floorX);
    const int fineZ = static_cast<int>(floorZ);
    if (fineX - 2 < fineCornerX || fineX + 2 >= fineCornerX + side || fineZ - 2 < fineCornerZ ||
        fineZ + 2 >= fineCornerZ + side)
    {
        return 0.0f;
    }
    // The share there: the four detail samples round the point, between
    // their middles, each as drawn.
    const float detailPlaceX = placeX / static_cast<float>(FinePerDetail) - 0.5f;
    const float detailPlaceZ = placeZ / static_cast<float>(FinePerDetail) - 0.5f;
    const float detailFloorX = std::floor(detailPlaceX);
    const float detailFloorZ = std::floor(detailPlaceZ);
    const int detailX = static_cast<int>(detailFloorX);
    const int detailZ = static_cast<int>(detailFloorZ);
    const int cellsSide = side / FinePerDetail;
    // The four are the window's wherever a float still tells one sample
    // from the next; where it no longer does, nothing is answered.
    if (detailX < fineCornerX / FinePerDetail || detailX + 1 >= fineCornerX / FinePerDetail + cellsSide ||
        detailZ < fineCornerZ / FinePerDetail || detailZ + 1 >= fineCornerZ / FinePerDetail + cellsSide)
    {
        return 0.0f;
    }
    const std::uint8_t* shares = fineShares.data();
    const std::uint8_t* shareRow =
        shares + static_cast<std::size_t>(detailZ & (cellsSide - 1)) * static_cast<std::size_t>(cellsSide);
    const std::uint8_t* nextShareRow =
        shares + static_cast<std::size_t>((detailZ + 1) & (cellsSide - 1)) * static_cast<std::size_t>(cellsSide);
    int first = shareRow[detailX & (cellsSide - 1)];
    int plusX = shareRow[(detailX + 1) & (cellsSide - 1)];
    int plusZ = nextShareRow[detailX & (cellsSide - 1)];
    int plusBoth = nextShareRow[(detailX + 1) & (cellsSide - 1)];
    if (first == 0 && plusX == 0 && plusZ == 0 && plusBoth == 0)
    {
        return 0.0f;
    }
    // Each as drawn: as it is where the squares' counts say that all round
    // the four is written, which is how a game mostly leaves a square, and
    // asked a sample at a time otherwise.
    if (!AreFineSamplesAllWritten({detailX - 2, detailZ - 2, detailX + 3, detailZ + 3}))
    {
        first = FineShareDrawn(detailX, detailZ);
        plusX = FineShareDrawn(detailX + 1, detailZ);
        plusZ = FineShareDrawn(detailX, detailZ + 1);
        plusBoth = FineShareDrawn(detailX + 1, detailZ + 1);
        if (first == 0 && plusX == 0 && plusZ == 0 && plusBoth == 0)
        {
            return 0.0f;
        }
    }
    const float share = ShareBetween(static_cast<float>(first) / 255.0f, static_cast<float>(plusX) / 255.0f,
                                     static_cast<float>(plusZ) / 255.0f, static_cast<float>(plusBoth) / 255.0f,
                                     detailPlaceX - detailFloorX, detailPlaceZ - detailFloorZ);
    // Where the share falls short of whole the ground goes over to the
    // detail's, by the ramp the points of the renderer's fine nodes give
    // way by.
    const float weight = 1.0f - SmoothStep(0.02f, 0.98f, 1.0f - share);
    if (weight <= 0.0f)
    {
        return 0.0f;
    }
    // The four banked corners round the point, off the one block of
    // heights: the spline at a sample's corner of least X and Z reads the
    // four by four from two before it. A sample past the heightfield's
    // side is the nearest sample on it, as the bake reads it; where a
    // share is drawn the window holds that sample, and it is written.
    const int mask = side - 1;
    const int lastX = detailChunksX * spec.detailChunkSamples * FinePerDetail - 1;
    const int lastZ = detailChunksZ * spec.detailChunkSamples * FinePerDetail - 1;
    const std::int32_t* heights = fineHeights.data();
    int columns[5];
    for (int column = 0; column < 5; column++)
    {
        const int sampleX = fineX - 2 + column;
        columns[column] = ((sampleX < 0) ? 0 : ((sampleX > lastX) ? lastX : sampleX)) & mask;
    }
    int block[5][5];
    for (int row = 0; row < 5; row++)
    {
        const int sampleZ = fineZ - 2 + row;
        const int heldZ = (sampleZ < 0) ? 0 : ((sampleZ > lastZ) ? lastZ : sampleZ);
        const std::int32_t* line = heights + static_cast<std::size_t>(heldZ & mask) * static_cast<std::size_t>(side);
        for (int column = 0; column < 5; column++)
        {
            block[row][column] = line[columns[column]];
        }
    }
    const BankUnits units = BankUnitsOf(bank, spec);
    float banked[2][2];
    for (int stepZ = 0; stepZ < 2; stepZ++)
    {
        for (int stepX = 0; stepX < 2; stepX++)
        {
            int sum = 0;
            for (int row = 0; row < 4; row++)
            {
                const int* line = block[stepZ + row] + stepX;
                const int rowSum = line[0] + 23 * (line[1] + line[2]) + line[3];
                sum += (row == 0 || row == 3) ? rowSum : 23 * rowSum;
            }
            banked[stepZ][stepX] = BankedUnits(static_cast<float>(sum) * (1.0f / 2304.0f), units);
        }
    }
    // The mesh at its finest, by the patch's own two triangles a quad:
    // corner, below, right and right, below, across.
    const float withinX = placeX - floorX;
    const float withinZ = placeZ - floorZ;
    const float corner = banked[0][0];
    const float right = banked[0][1];
    const float below = banked[1][0];
    const float opposite = banked[1][1];
    outUnits = (withinX + withinZ <= 1.0f)
                   ? corner + withinX * (right - corner) + withinZ * (below - corner)
                   : opposite + (1.0f - withinX) * (below - opposite) + (1.0f - withinZ) * (right - opposite);
    outTop = outUnits;
    const HeightfieldRiseLine line(spec);
    if (line.IsAny() && line.InsideAt(x, z) > -spec.detailSampleMetres)
    {
        // Its four corners as they are baked, lifted (LiftFineTexels).
        const float metresAUnit = DetailRange() / 65535.0f;
        float lifts[2][2];
        for (int stepZ = 0; stepZ < 2; stepZ++)
        {
            for (int stepX = 0; stepX < 2; stepX++)
            {
                const float atX = spec.originX + (floorX + static_cast<float>(stepX)) * fineMetres;
                const float atZ = spec.originZ + (floorZ + static_cast<float>(stepZ)) * fineMetres;
                lifts[stepZ][stepX] = line.Lift(atX, atZ, line.SplineAt(atX, atZ, fineMetres), spec.detailSampleMetres,
                                                banked[stepZ][stepX] * metresAUnit) /
                                      metresAUnit;
            }
        }
        outTop += (withinX + withinZ <= 1.0f)
                      ? lifts[0][0] + withinX * (lifts[0][1] - lifts[0][0]) + withinZ * (lifts[1][0] - lifts[0][0])
                      : lifts[1][1] + (1.0f - withinX) * (lifts[1][0] - lifts[1][1]) + (1.0f - withinZ) * (lifts[0][1] - lifts[1][1]);
    }
    return weight;
}

// The compiler's own settings again, for whatever is compiled after this
// file's functions.
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma optimize("", on)
#pragma runtime_checks("", restore)
#endif
