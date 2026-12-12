#include "Contexts/Game/GroundLayerStraight.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

// This file is optimised in every build: a chunk of texels is straightened
// whole each time one comes near. The other compilers take -O2 for it from
// the list in ghost-engine-source/CMakeLists.txt. cl.exe cannot be told so
// there: a Debug tree's flags hold /RTC1, beside which it refuses /O2
// (D8016), and under which `#pragma optimize` alone does nothing. So the
// run-time checks are turned off for the functions between these lines and
// the pair at the foot of the file, and then they are optimised. A Debug
// build still inlines nothing (/Ob0), so the calls from one function here
// to the next stay calls, and what this buys is short of /O2's
// (sands-engine.md E58 has the three times).
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma runtime_checks("", off)
#pragma optimize("gt", on)
#endif

namespace
{
    // A texel this low is bare and one this high is whole: an edge between
    // two such is a hard one. A texel between them is a share of the layer
    // already.
    constexpr int kBareAtMost = 16;
    constexpr int kWholeAtLeast = 239;
    constexpr int kBare = 0;
    constexpr int kWhole = 1;
    constexpr int kBetween = 2;

    int KindOf(std::uint8_t texel)
    {
        return (texel <= kBareAtMost) ? kBare : (texel >= kWholeAtLeast) ? kWhole : kBetween;
    }

    // The grid read one of its two ways: from a texel to the next along a
    // run of the edge, and to the one across the edge from it.
    struct Way
    {
        const std::uint8_t* texels;
        std::ptrdiff_t alongStep;
        std::ptrdiff_t acrossStep;
    };

    // Whether the texel at `at` is of `kind`, whole or bare, and the one
    // across from it the other: a hard edge with `kind` on this side.
    bool IsEdge(const Way& way, std::ptrdiff_t at, int kind)
    {
        return KindOf(way.texels[at]) == kind && KindOf(way.texels[at + way.acrossStep]) == 1 - kind;
    }

    // How a run ends, `end` being the texel on this side one past its last
    // edge: 1 where the edge goes on one texel further across (a step up),
    // -1 where it goes on one texel back (a step down), 0 where it does
    // neither, as at a corner, or both.
    int StepAt(const Way& way, std::ptrdiff_t end, int kind)
    {
        bool isUp = IsEdge(way, end + way.acrossStep, kind);
        bool isDown = IsEdge(way, end - way.acrossStep, kind);
        return (isUp == isDown) ? 0 : (isUp ? 1 : -1);
    }

    // The share of a texel between the edge and a step's line: the line
    // stands half a texel off the edge at the run's end and is back on it
    // `ramp` texels along, and the texel lies from `from` to `from + 1`
    // texels from that end.
    float RampShare(int from, float ramp)
    {
        float first = std::min(static_cast<float>(from), ramp);
        float last = std::min(static_cast<float>(from + 1), ramp);
        return 0.5f * ((last - first) - (last * last - first * first) / (2.0f * ramp));
    }

    // What the hard edge between the texel at `at`, of `kind`, and the one
    // across from it shifts: `outAcross`, the share of the texel across that
    // is this side's, where the line stands beyond the edge, and `outBack`,
    // the share of this texel that is the other side's, where it stands
    // short of it. The run is followed twice the ramp either way: an end
    // farther than that reaches no texel here.
    void EdgeShares(const Way& way, std::ptrdiff_t at, int kind, float& outAcross, float& outBack)
    {
        outAcross = 0.0f;
        outBack = 0.0f;
        const int most = 2 * GroundLayerStraight::MostRamp;
        int ahead = 0;
        while (ahead < most && IsEdge(way, at + (ahead + 1) * way.alongStep, kind))
        {
            ahead++;
        }
        int behind = 0;
        while (behind < most && IsEdge(way, at - (behind + 1) * way.alongStep, kind))
        {
            behind++;
        }
        const bool isAheadFound = ahead < most;
        const bool isBehindFound = behind < most;
        const int stepAhead = isAheadFound ? StepAt(way, at + (ahead + 1) * way.alongStep, kind) : 0;
        const int stepBehind = isBehindFound ? StepAt(way, at - (behind + 1) * way.alongStep, kind) : 0;
        if (stepAhead == 0 && stepBehind == 0)
        {
            return;
        }
        // Each end's line is back on the edge half way along the run, the
        // most ramp along at the most: so a step down at one end and a step
        // up at the other make one line through the run's middle, and two
        // steps the same way a hollow or a hump with its turn there.
        float ramp = static_cast<float>(GroundLayerStraight::MostRamp);
        if (isAheadFound && isBehindFound)
        {
            ramp = std::min(ramp, 0.5f * static_cast<float>(ahead + behind + 1));
        }
        if (stepAhead != 0)
        {
            (stepAhead > 0 ? outAcross : outBack) += RampShare(ahead, ramp);
        }
        if (stepBehind != 0)
        {
            (stepBehind > 0 ? outAcross : outBack) += RampShare(behind, ramp);
        }
    }
}

namespace GroundLayerStraight
{
    void Straighten(const std::uint8_t* texels, int width, int height, int minX, int minZ, int maxX, int maxZ,
                    std::uint8_t* out)
    {
        (void)height;
        // Runs along X have their edges between rows, and runs along Z
        // between columns.
        const Way ways[2] = {{texels, 1, static_cast<std::ptrdiff_t>(width)}, {texels, static_cast<std::ptrdiff_t>(width), 1}};
        // A texel is changed only where one beside it, along its row or its
        // column, is of the other hard kind. So a row is copied as it is
        // where it and the rows beside it hold no bare texel, or no whole
        // one, across the rectangle and a texel either side of it
        // (sands-engine.md E82): most of what a game changes in a layer
        // away from its edge, which was read a texel at a time to find
        // nothing. `rowKinds` is a bit for each kind a row holds there.
        const std::size_t rowWidth = static_cast<std::size_t>(maxX - minX + 1);
        std::uint8_t rowKinds[3] = {0, 0, 0};
        auto kindsOfRow = [&](int z)
        {
            const std::uint8_t* row = texels + static_cast<std::ptrdiff_t>(z) * width + (minX - 1);
            int hasBare = 0;
            int hasWhole = 0;
            for (std::size_t index = 0; index < rowWidth + 2; index++)
            {
                hasBare |= (row[index] <= kBareAtMost) ? 1 : 0;
                hasWhole |= (row[index] >= kWholeAtLeast) ? 2 : 0;
            }
            return static_cast<std::uint8_t>(hasBare | hasWhole);
        };
        rowKinds[1] = kindsOfRow(minZ - 1);
        rowKinds[2] = kindsOfRow(minZ);
        std::uint8_t* to = out;
        for (int z = minZ; z <= maxZ; z++)
        {
            rowKinds[0] = rowKinds[1];
            rowKinds[1] = rowKinds[2];
            rowKinds[2] = kindsOfRow(z + 1);
            if ((rowKinds[0] | rowKinds[1] | rowKinds[2]) != 3)
            {
                std::memcpy(to, texels + static_cast<std::ptrdiff_t>(z) * width + minX, rowWidth);
                to += rowWidth;
                continue;
            }
            for (int x = minX; x <= maxX; x++)
            {
                const std::ptrdiff_t at = static_cast<std::ptrdiff_t>(z) * width + x;
                const std::uint8_t raw = texels[at];
                const int kind = (raw <= kBareAtMost) ? kBare : (raw >= kWholeAtLeast) ? kWhole : kBetween;
                if (kind == kBetween)
                {
                    *to++ = raw;
                    continue;
                }
                // The share of this texel that is the other side's, by each
                // way: from the edge to the texel across, and from the edge
                // to the one back across, which is that texel's edge to
                // this one.
                const int other = 1 - kind;
                // And nothing is shifted where none of the four beside it
                // is of the other kind: told here, with no call.
                const std::uint8_t east = texels[at + 1];
                const std::uint8_t west = texels[at - 1];
                const std::uint8_t south = texels[at + width];
                const std::uint8_t north = texels[at - width];
                const bool isBesideOther =
                    (kind == kWhole) ? (east <= kBareAtMost || west <= kBareAtMost || south <= kBareAtMost ||
                                        north <= kBareAtMost)
                                     : (east >= kWholeAtLeast || west >= kWholeAtLeast || south >= kWholeAtLeast ||
                                        north >= kWholeAtLeast);
                if (!isBesideOther)
                {
                    *to++ = raw;
                    continue;
                }
                float shares[2] = {0.0f, 0.0f};
                for (int index = 0; index < 2; index++)
                {
                    const Way& way = ways[index];
                    float across = 0.0f;
                    float back = 0.0f;
                    if (KindOf(texels[at + way.acrossStep]) == other)
                    {
                        EdgeShares(way, at, kind, across, back);
                        shares[index] += back;
                    }
                    if (KindOf(texels[at - way.acrossStep]) == other)
                    {
                        EdgeShares(way, at - way.acrossStep, other, across, back);
                        shares[index] += across;
                    }
                }
                // A stair of one texel a step is a run both ways, and each
                // way cuts the same corner off the texel: the larger of the
                // two, not their sum.
                const float share = std::min(std::max(shares[0], shares[1]), 1.0f);
                if (share <= 0.0f)
                {
                    *to++ = raw;
                    continue;
                }
                const float toward = (kind == kWhole) ? 0.0f : 255.0f;
                const float value = static_cast<float>(raw) + (toward - static_cast<float>(raw)) * share;
                *to++ = static_cast<std::uint8_t>(value + 0.5f);
            }
        }
    }
}

// The compiler's own settings again, for whatever is compiled after this
// file's functions.
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma optimize("", on)
#pragma runtime_checks("", restore)
#endif
