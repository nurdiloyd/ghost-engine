#include "Contexts/Game/GroundLayer.h"
#include "Contexts/Game/RasterDebug.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace
{
    // Counts up across every layer made, so no id is used twice.
    unsigned long long nextGroundLayerId = 1;

    bool IsFraction(float value)
    {
        return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
    }

    // A chunk's rectangle noted as changed: joined with every one it touches
    // or comes within `margin` of, again for what it has grown to, until none
    // is that near; past the most a chunk keeps apart, joined with the one it
    // grows least.
    void NoteRectangle(std::vector<std::vector<GroundLayerRectangle>>& changedRectangles, std::vector<int>& changedChunks,
                       int chunkIndex, const GroundLayerRectangle& rectangle, int margin)
    {
        std::vector<GroundLayerRectangle>& changed = changedRectangles[static_cast<std::size_t>(chunkIndex)];
        if (changed.empty())
        {
            changed.push_back(rectangle);
            changedChunks.push_back(chunkIndex);
            return;
        }
        auto isNear = [margin](const GroundLayerRectangle& first, const GroundLayerRectangle& second)
        {
            return first.minX - margin <= second.maxX && second.minX - margin <= first.maxX &&
                   first.minZ - margin <= second.maxZ && second.minZ - margin <= first.maxZ;
        };
        auto joined = [](const GroundLayerRectangle& first, const GroundLayerRectangle& second)
        {
            GroundLayerRectangle both;
            both.minX = std::min(first.minX, second.minX);
            both.minZ = std::min(first.minZ, second.minZ);
            both.maxX = std::max(first.maxX, second.maxX);
            both.maxZ = std::max(first.maxZ, second.maxZ);
            return both;
        };
        auto area = [](const GroundLayerRectangle& measured)
        {
            return static_cast<long long>(measured.maxX - measured.minX + 1) *
                   static_cast<long long>(measured.maxZ - measured.minZ + 1);
        };
        GroundLayerRectangle grown = rectangle;
        bool isTakingIn = true;
        while (isTakingIn)
        {
            isTakingIn = false;
            for (std::size_t index = 0; index < changed.size(); index++)
            {
                if (isNear(changed[index], grown))
                {
                    grown = joined(changed[index], grown);
                    changed[index] = changed.back();
                    changed.pop_back();
                    isTakingIn = true;
                    break;
                }
            }
        }
        if (static_cast<int>(changed.size()) < GroundLayer::MaximumChangeRectangles)
        {
            changed.push_back(grown);
            return;
        }
        std::size_t least = 0;
        long long leastGrowth = -1;
        for (std::size_t index = 0; index < changed.size(); index++)
        {
            long long growth = area(joined(changed[index], grown)) - area(changed[index]);
            if (leastGrowth < 0 || growth < leastGrowth)
            {
                least = index;
                leastGrowth = growth;
            }
        }
        changed[least] = joined(changed[least], grown);
    }
}

std::string GroundLayer::Problem(const GroundLayerSpec& spec)
{
    // The renderer keeps a texel a chunk, so the chunks are bound as a
    // chunk's side is.
    if (spec.chunksX < 1 || spec.chunksZ < 1 || spec.chunksX > MaximumTexelsPerChunkSide ||
        spec.chunksZ > MaximumTexelsPerChunkSide)
    {
        return "A ground layer has 1 to " + std::to_string(MaximumTexelsPerChunkSide) + " chunks across X and Z.";
    }
    if (spec.texelsPerChunkSide < 1 || spec.texelsPerChunkSide > MaximumTexelsPerChunkSide)
    {
        return "A ground layer's chunk is 1 to " + std::to_string(MaximumTexelsPerChunkSide) + " texels a side.";
    }
    if (!std::isfinite(spec.texelMetres) || spec.texelMetres <= 0.0f)
    {
        return "A ground layer's texel is wider than nothing.";
    }
    if (!std::isfinite(spec.originX) || !std::isfinite(spec.originZ))
    {
        return "A ground layer's origin is a number.";
    }
    if (!std::isfinite(spec.depthMetres) || spec.depthMetres < 0.0f)
    {
        return "A ground layer's depth is 0 or more metres.";
    }
    if (!IsFraction(spec.color.r) || !IsFraction(spec.color.g) || !IsFraction(spec.color.b))
    {
        return "A ground layer's colour channels are 0 to 1.";
    }
    if (!IsFraction(spec.roughness) || !IsFraction(spec.grain) || !IsFraction(spec.edgeShade))
    {
        return "A ground layer's roughness, grain and edge shade are 0 to 1.";
    }
    if (!std::isfinite(spec.grainMetres) || spec.grainMetres <= 0.0f)
    {
        return "A ground layer's grain is wider than nothing.";
    }
    if (!std::isfinite(spec.rippleHeightMetres) || spec.rippleHeightMetres < 0.0f || !std::isfinite(spec.rippleMetres) ||
        spec.rippleMetres <= 0.0f || !std::isfinite(spec.rippleWind.x) || !std::isfinite(spec.rippleWind.y) ||
        (spec.rippleWind.x == 0.0f && spec.rippleWind.y == 0.0f))
    {
        return "A ground layer's ripples are 0 or more metres high, more than nothing apart, and lie across a wind "
               "that blows some way.";
    }
    if (!std::isfinite(spec.slopeLight) || spec.slopeLight < 0.0f || spec.slopeLight > 8.0f ||
        !std::isfinite(spec.shadeSlopeLight) || spec.shadeSlopeLight > 8.0f || !std::isfinite(spec.sheen) ||
        spec.sheen < 0.0f || !std::isfinite(spec.sheenRoughness) || spec.sheenRoughness < 0.0f || spec.sheenRoughness > 1.0f)
    {
        return "A ground layer's slope light is 0 to 8, its shade's 8 at most (below 0 for the slope light's), its sheen "
               "0 or more and its sheen's roughness 0 to 1.";
    }
    if (!IsFraction(spec.diffuseRoughness))
    {
        return "A ground layer's diffuse roughness is 0 to 1.";
    }
    if (!std::isfinite(spec.glow) || spec.glow < 0.0f || !std::isfinite(spec.glowMetres) || spec.glowMetres < 0.02f ||
        spec.glowMetres > 5.0f || !IsFraction(spec.glowColor.r) || !IsFraction(spec.glowColor.g) ||
        !IsFraction(spec.glowColor.b) || !IsFraction(spec.glowRipples))
    {
        return "A ground layer's glow is 0 or more, its depth 0.02 to 5 metres, its colour's channels 0 to 1 and "
               "its ripples' share of it 0 to 1.";
    }
    if (!std::isfinite(spec.glitter) || spec.glitter < 0.0f || !std::isfinite(spec.glitterMetres) ||
        spec.glitterMetres <= 0.0f || !std::isfinite(spec.glitterSpreadDegrees) || spec.glitterSpreadDegrees <= 0.0f ||
        spec.glitterSpreadDegrees > 80.0f || !std::isfinite(spec.glitterShare) || spec.glitterShare < 0.0f ||
        spec.glitterShare > 1.0f)
    {
        return "A ground layer's glitter is 0 or more, its grains wider than nothing, their facets turned more than "
               "0 and at most 80 degrees, and the share that glints 0 to 1.";
    }
    if (!std::isfinite(spec.largeRippleHeightMetres) || spec.largeRippleHeightMetres < 0.0f ||
        !std::isfinite(spec.largeRippleMetres) || spec.largeRippleMetres <= 0.0f || !IsFraction(spec.largeRippleCalm) ||
        !std::isfinite(spec.largeRippleFarMetres) || spec.largeRippleFarMetres < 0.0f ||
        !IsFraction(spec.largeRippleFarShare) || !std::isfinite(spec.smoothSlopeDegrees) ||
        spec.smoothSlopeDegrees < 0.0f || spec.smoothSlopeDegrees > 85.0f)
    {
        return "A ground layer's large ripples are 0 or more metres high, more than nothing apart, calm 0 to 1 and "
               "calmed from 0 or more metres off to a share of 0 to 1, and its slip faces smooth from 0 to 85 "
               "degrees.";
    }
    if (!IsFraction(spec.patchColor.r) || !IsFraction(spec.patchColor.g) || !IsFraction(spec.patchColor.b) ||
        !IsFraction(spec.patchAmount) || !std::isfinite(spec.patchMetres) || spec.patchMetres <= 0.0f ||
        !IsFraction(spec.streakAmount) || !std::isfinite(spec.streakMetres) || spec.streakMetres <= 0.0f ||
        !IsFraction(spec.floorColor.r) || !IsFraction(spec.floorColor.g) || !IsFraction(spec.floorColor.b) ||
        !IsFraction(spec.floorAmount) || !std::isfinite(spec.floorMetres) || spec.floorMetres <= 0.0f)
    {
        return "A ground layer's patches, streaks and floor have colours of channels 0 to 1, amounts 0 to 1 and "
               "sizes of more than nothing.";
    }
    if (!IsFraction(spec.crestColor.r) || !IsFraction(spec.crestColor.g) || !IsFraction(spec.crestColor.b) ||
        !IsFraction(spec.crestAmount) || !std::isfinite(spec.crestMetres) || spec.crestMetres <= 0.0f ||
        !IsFraction(spec.footColor.r) || !IsFraction(spec.footColor.g) || !IsFraction(spec.footColor.b) ||
        !IsFraction(spec.footAmount) || !std::isfinite(spec.footMetres) || spec.footMetres <= 0.0f ||
        !std::isfinite(spec.reliefMetres) || spec.reliefMetres < 1.0f || spec.reliefMetres > 2000.0f)
    {
        return "A ground layer's crests and feet have colours of channels 0 to 1, amounts 0 to 1 and heights of more "
               "than nothing, read over 1 to 2000 metres round a point.";
    }
    if (!IsFraction(spec.shadeColor.r) || !IsFraction(spec.shadeColor.g) || !IsFraction(spec.shadeColor.b) ||
        !IsFraction(spec.shadeAmount) || !IsFraction(spec.shadeEdge) || !std::isfinite(spec.shadeSoftness) ||
        spec.shadeSoftness <= 0.0f || spec.shadeSoftness > 2.0f)
    {
        return "A ground layer's shade has a colour of channels 0 to 1, an amount and an edge 0 to 1 and a softness "
               "over 0 up to 2.";
    }
    if (!IsFraction(spec.shadowEdgeColor.r) || !IsFraction(spec.shadowEdgeColor.g) ||
        !IsFraction(spec.shadowEdgeColor.b) || !IsFraction(spec.shadowEdgeAmount) || !IsFraction(spec.shadowEdgeInside))
    {
        return "A ground layer's shadow edge has a colour of channels 0 to 1, an amount and a share inside 0 to 1.";
    }
    if (!std::isfinite(spec.shadeSky) || spec.shadeSky < 0.0f || spec.shadeSky > 2.0f ||
        !std::isfinite(spec.shadeSkyMetres) || spec.shadeSkyMetres < 2.0f || spec.shadeSkyMetres > 100.0f ||
        !std::isfinite(spec.shadeRipples) || spec.shadeRipples < 0.0f || spec.shadeRipples > 2.0f)
    {
        return "A ground layer's sky light and ripples in the shade are 0 to 2, the light read over 2 to 100 metres.";
    }
    if (!std::isfinite(spec.scarpMetres) || spec.scarpMetres < 0.0f || !std::isfinite(spec.scarpWarp) ||
        spec.scarpWarp < 0.0f || !std::isfinite(spec.scarpLevels) || spec.scarpLevels <= 0.0f ||
        !std::isfinite(spec.scarpHeightMetres) || spec.scarpHeightMetres < 0.0f || !std::isfinite(spec.scarpSharpness) ||
        spec.scarpSharpness < 0.5f || spec.scarpSharpness > 0.99f || !IsFraction(spec.scarpSparseness) ||
        !std::isfinite(spec.scarpRippleHeightMetres) || spec.scarpRippleHeightMetres < 0.0f ||
        !std::isfinite(spec.scarpRippleLevels) || spec.scarpRippleLevels <= 0.0f || !IsFraction(spec.scarpRipplePatch) ||
        !std::isfinite(spec.scarpReachMetres) || spec.scarpReachMetres <= 0.0f || !IsFraction(spec.scarpRippleKeep) ||
        !std::isfinite(spec.scarpStretch) || spec.scarpStretch < 1.0f)
    {
        return "A ground layer's scarps are 0 (none) or more metres across, warped 0 or more, more than 0 levels a "
               "unit, 0 or more metres high, sharp 0.5 to 0.99, sparse 0 to 1, their ripples 0 or more metres "
               "high and more than 0 levels a unit in 0 to 1 of the ground, out to more than 0 metres, the small "
               "ripples kept 0 to 1 beside them, stretched 1 or more across the wind.";
    }
    if (!std::isfinite(spec.rippleCellMetres) || spec.rippleCellMetres < 0.0f ||
        !std::isfinite(spec.rippleCellTurnDegrees) || spec.rippleCellTurnDegrees < 0.0f ||
        spec.rippleCellTurnDegrees > 90.0f || !std::isfinite(spec.rippleCellSpread) || spec.rippleCellSpread < 0.0f ||
        spec.rippleCellSpread > 0.5f || !std::isfinite(spec.rippleCellSeamMetres) || spec.rippleCellSeamMetres <= 0.0f)
    {
        return "A ground layer's ripple cells are 0 (none) or more metres across, turned 0 to 90 degrees, spread 0 to "
               "0.5, with a seam wider than nothing.";
    }
    if (!IsFraction(spec.rippleVariety) || !std::isfinite(spec.ripplePatchMetres) || spec.ripplePatchMetres <= 0.0f ||
        !IsFraction(spec.rippleRelief) || !IsFraction(spec.rippleHighlight) ||
        !std::isfinite(spec.smoothSlopeFadeDegrees) || spec.smoothSlopeFadeDegrees <= 0.0f ||
        spec.smoothSlopeFadeDegrees > 45.0f)
    {
        return "A ground layer's ripples vary 0 to 1 in patches wider than nothing, stand up by a relief of 0 to 1, "
               "are lit by a highlight share of 0 to 1, and fade out on a slope over more than 0 and at most 45 "
               "degrees.";
    }
    if (!std::isfinite(spec.worldGrainMetres) || spec.worldGrainMetres < 0.0f || spec.worldGrainMetres > 0.1f ||
        !std::isfinite(spec.worldGrainRelief) || spec.worldGrainRelief < 0.0f || spec.worldGrainRelief > 2.0f ||
        !IsFraction(spec.worldGrainVariety))
    {
        return "A ground layer's grains in the world are 0 to 0.1 metres across, of a relief of 0 to 2 and a "
               "variety of 0 to 1.";
    }
    if (!std::isfinite(spec.stoneSpacingMetres) || spec.stoneSpacingMetres < 0.0f || spec.stoneSpacingMetres > 1.0f ||
        !std::isfinite(spec.stoneMetres) || spec.stoneMetres <= 0.0f || spec.stoneMetres > 0.05f ||
        (spec.stoneSpacingMetres > 0.0f && spec.stoneMetres > 0.2f * spec.stoneSpacingMetres) ||
        !IsFraction(spec.stoneBare))
    {
        return "A ground layer's stones lie 0 to 1 metres apart, are over 0 and at most 0.05 metres across and at "
               "most a fifth of their spacing, and leave 0 to 1 of the ground bare.";
    }
    if (!std::isfinite(spec.pebbleSpacingMetres) || spec.pebbleSpacingMetres < 0.0f ||
        spec.pebbleSpacingMetres > 10.0f || !std::isfinite(spec.pebbleMetres) || spec.pebbleMetres <= 0.0f ||
        spec.pebbleMetres > 0.2f ||
        (spec.pebbleSpacingMetres > 0.0f && spec.pebbleMetres > 0.1f * spec.pebbleSpacingMetres))
    {
        return "A ground layer's pebbles lie 0 to 10 metres apart and are over 0 and at most 0.2 metres long and at "
               "most a tenth of their spacing.";
    }
    // E106: crumbs a quarter of their squares across at the most, so a crumb
    // and its shadow stay in its square.
    if (!std::isfinite(spec.crumbSpacingMetres) || spec.crumbSpacingMetres <= 0.0f ||
        spec.crumbSpacingMetres > 1.0f || !std::isfinite(spec.crumbMetres) || spec.crumbMetres < 0.0f ||
        spec.crumbMetres > 0.25f * spec.crumbSpacingMetres || !IsFraction(spec.crumbAmount) ||
        !std::isfinite(spec.crumbReachMetres) || spec.crumbReachMetres < 0.0f || spec.crumbReachMetres > 4.0f)
    {
        return "A ground layer's crumbs lie in squares over 0 and at most 1 metre a side, are 0 (none) to a quarter "
               "of a square across, fill 0 to 1 of the squares at its edge, and lie 0 to 4 metres out from it.";
    }
    if (!std::isfinite(spec.roadHalfWidthMetres) || spec.roadHalfWidthMetres < 0.0f ||
        spec.roadHalfWidthMetres > 100.0f || !std::isfinite(spec.roadPoint.x) || !std::isfinite(spec.roadPoint.y) ||
        !std::isfinite(spec.roadDegrees) || !IsFraction(spec.roadRoughness) || !IsFraction(spec.roadWear) ||
        !IsFraction(spec.roadCracks) || !std::isfinite(spec.roadRelief) || spec.roadRelief < 0.0f ||
        spec.roadRelief > 4.0f || !IsFraction(spec.roadSkyTint) || !std::isfinite(spec.roadFarDustMetres) ||
        spec.roadFarDustMetres < 0.0f || !IsFraction(spec.roadFarDust) || !IsFraction(spec.roadFarDustColor.r) ||
        !IsFraction(spec.roadFarDustColor.g) || !IsFraction(spec.roadFarDustColor.b) ||
        !std::isfinite(spec.roadLineMetres) || spec.roadLineMetres < 0.0f || spec.roadLineMetres > 2.0f ||
        !std::isfinite(spec.roadEdgeInsetMetres) || spec.roadEdgeInsetMetres < 0.0f ||
        !std::isfinite(spec.roadDashMetres) || spec.roadDashMetres < 0.0f || !std::isfinite(spec.roadDashPeriodMetres) ||
        spec.roadDashPeriodMetres <= 0.0f || spec.roadDashMetres > spec.roadDashPeriodMetres)
    {
        return "A ground layer's road is 0 to 100 metres to either side, its lines 0 to 2 metres wide, its dashes no "
               "longer than their period, which is over 0, its roughness, wear and cracks 0 to 1, its relief 0 to 4, and its dust from afar 0 to 1 "
               "of the way toward a colour of 0 to 1, from 0 metres or more.";
    }
    if (!std::isfinite(spec.smoothLeeDegrees) || spec.smoothLeeDegrees < 0.0f || spec.smoothLeeDegrees > 180.0f ||
        !std::isfinite(spec.smoothLeeFadeDegrees) || spec.smoothLeeFadeDegrees <= 0.0f ||
        spec.smoothLeeFadeDegrees > 90.0f)
    {
        return "A ground layer's slip faces are smooth within 0 to 180 degrees of the wind's way, fading out over "
               "more than 0 and at most 90 more.";
    }
    if (!IsFraction(spec.speckle) || !std::isfinite(spec.specklePixels) || spec.specklePixels < 1.0f ||
        spec.specklePixels > 16.0f || !std::isfinite(spec.speckleReachMetres) || spec.speckleReachMetres < 0.0f ||
        !std::isfinite(spec.grainRelief) || spec.grainRelief < 0.0f || spec.grainRelief > 2.0f ||
        !IsFraction(spec.rippleCrispness) || !std::isfinite(spec.markRelief) || spec.markRelief < 0.0f ||
        spec.markRelief > 2.0f || !std::isfinite(spec.markReliefMetres) || spec.markReliefMetres <= 0.0f)
    {
        return "A ground layer's speckle is 0 to 1 in specks 1 to 16 pixels across, reaching 0 (everywhere) or more "
               "metres, its ripples' crispness 0 to 1, and its marks' relief a slope of 0 to 2 in lumps wider than "
               "nothing.";
    }
    if (!std::isfinite(spec.flowSpeedMetres) || spec.flowSpeedMetres < 0.0f || spec.flowSpeedMetres > 20.0f ||
        !std::isfinite(spec.flowPeriodSeconds) || spec.flowPeriodSeconds < 0.1f || spec.flowPeriodSeconds > 10.0f ||
        !IsFraction(spec.flowStreak) || !std::isfinite(spec.flowFromDegrees) || spec.flowFromDegrees < 0.0f ||
        !std::isfinite(spec.flowWholeDegrees) || spec.flowWholeDegrees <= spec.flowFromDegrees ||
        spec.flowWholeDegrees > 89.0f)
    {
        return "A ground layer flows at 0 (not at all) to 20 metres a second, in turns of 0.1 to 10 seconds, with "
               "streaks of 0 to 1, from a slope of 0 degrees or more and whole at a steeper one of 89 at most.";
    }
    if (spec.residentChunks < 1 || spec.residentChunks > MaximumResidentChunks)
    {
        return "A ground layer keeps the texels of 1 to " + std::to_string(MaximumResidentChunks) + " chunks.";
    }
    if (spec.coverageTexelsPerChunkSide < 1 || spec.coverageTexelsPerChunkSide > spec.texelsPerChunkSide ||
        static_cast<long long>(spec.chunksX) * spec.coverageTexelsPerChunkSide > MaximumCoverageSide ||
        static_cast<long long>(spec.chunksZ) * spec.coverageTexelsPerChunkSide > MaximumCoverageSide)
    {
        return "A ground layer's coverage is 1 to a chunk's texels a side, and its chunks' coverage at most " +
               std::to_string(MaximumCoverageSide) + " cells a side.";
    }
    if (spec.beyond == GroundLayerChunkState::Partial)
    {
        return "Past a ground layer's grid it is Full or Bare.";
    }
    if (spec.markTexelsPerChunkSide < 0 || spec.markTexelsPerChunkSide > MaximumTexelsPerChunkSide)
    {
        return "A ground layer's marks are 0 (none) to " + std::to_string(MaximumTexelsPerChunkSide) +
               " a chunk's side.";
    }
    if (spec.markTexelsPerChunkSide > 0 &&
        (spec.residentMarkChunks < 1 || spec.residentMarkChunks > MaximumResidentChunks))
    {
        return "A ground layer keeps the marks of 1 to " + std::to_string(MaximumResidentChunks) + " chunks.";
    }
    if (!IsFraction(spec.markShade) || !IsFraction(spec.markSmoothing))
    {
        return "A ground layer's mark shade and smoothing are 0 to 1.";
    }
    if (!std::isfinite(spec.pressedMarkMetres) || spec.pressedMarkMetres < 0.0f)
    {
        return "A ground layer's marks are pressed 0 metres (not at all) or deeper.";
    }
    if (spec.pressedMarkMetres > 0.0f && spec.markTexelsPerChunkSide == 0)
    {
        return "A ground layer's pressed marks need its marks.";
    }
    if (spec.hasFreshMarks && spec.markTexelsPerChunkSide == 0)
    {
        return "A ground layer's fresh marks need its marks.";
    }
    if (!IsFraction(spec.pressedMarkShade))
    {
        return "A ground layer's pressed mark shade is 0 to 1.";
    }
    if (spec.standsOnLevelGround && !spec.coversSides)
    {
        return "A ground layer that stands on level ground covers its sides.";
    }
    // E57: a lip of 0 metres (none) or more, on a layer that stands on level
    // ground.
    if (!std::isfinite(spec.lipMetres) || spec.lipMetres < 0.0f || !IsFraction(spec.lipShadow) ||
        !IsFraction(spec.lipShade) || !IsFraction(spec.lipCrease) || !std::isfinite(spec.lipSwell) ||
        spec.lipSwell < 0.0f || spec.lipSwell > 2.0f)
    {
        return "A ground layer's lip is 0 (none) or more metres wide, its shadow, its shade and its crease 0 to 1, "
               "and its swell 0 to 2.";
    }
    if (spec.lipMetres > 0.0f && !spec.standsOnLevelGround)
    {
        return "A ground layer's lip needs it to stand on level ground.";
    }
    // E45: a wet colour of channels 0 to 1, or every one below 0 for a damp
    // sand's.
    bool isDampSand = spec.wetColor.r < 0.0f && spec.wetColor.g < 0.0f && spec.wetColor.b < 0.0f;
    if (!isDampSand && (!IsFraction(spec.wetColor.r) || !IsFraction(spec.wetColor.g) || !IsFraction(spec.wetColor.b)))
    {
        return "A ground layer's wet colour has channels 0 to 1, or every one below 0 for a damp sand's.";
    }
    if (!std::isfinite(spec.dropMetres) || spec.dropMetres <= 0.0f)
    {
        return "A ground layer's drop is wider than nothing.";
    }
    // E123: the floor's relief, 0 to half a metre deep, out to a reach wider
    // than nothing, its shadow and its fill shares of 0 to 1.
    if (!std::isfinite(spec.floorReliefMetres) || spec.floorReliefMetres < 0.0f || spec.floorReliefMetres > 0.5f ||
        !std::isfinite(spec.floorReliefReachMetres) || spec.floorReliefReachMetres <= 0.0f ||
        !IsFraction(spec.floorReliefShadow) || !IsFraction(spec.floorReliefOcclusion) ||
        !std::isfinite(spec.floorFill) || spec.floorFill < 0.0f || spec.floorFill > 4.0f ||
        !std::isfinite(spec.floorSun) || spec.floorSun < 0.0f || spec.floorSun > 4.0f)
    {
        return "A ground layer's floor relief is 0 (none) to 0.5 m deep, out to a reach wider than nothing, with a "
               "shadow and a fill of 0 to 1, and takes 0 to 4 of the scene's fill and of its sun.";
    }
    // E125: the floor's stones, patches and what the layer left on it.
    if (!std::isfinite(spec.floorStones) || spec.floorStones < 0.0f || spec.floorStones > 256.0f ||
        !std::isfinite(spec.floorCornerStone) || spec.floorCornerStone < 0.0f || spec.floorCornerStone > 0.5f ||
        !IsFraction(spec.floorStoneTone) || !IsFraction(spec.floorStoneSink) || !IsFraction(spec.floorNewStones) ||
        !IsFraction(spec.floorNewStoneTone) || !IsFraction(spec.floorPatchTone) ||
        !std::isfinite(spec.floorPatchMetres) || spec.floorPatchMetres <= 0.0f)
    {
        return "A ground layer's floor is laid in 0 (none) to 256 stones across its image, a corner stone reaching 0 "
               "to half a stone, with a stone's tone, its sink, its newer stones' share and tone and its patches' "
               "tone 0 to 1 each, and patches wider than nothing.";
    }
    // E125 c: its special stones, whole stones of its image along one row.
    if (!IsFraction(spec.floorSpecialStones) || !std::isfinite(spec.floorSpecialKinds) ||
        spec.floorSpecialKinds < 0.0f || spec.floorSpecialKinds > 16.0f ||
        spec.floorSpecialKinds != std::floor(spec.floorSpecialKinds) || !std::isfinite(spec.floorSpecialColumn) ||
        !std::isfinite(spec.floorSpecialRow) || spec.floorSpecialColumn < 0.0f || spec.floorSpecialRow < 0.0f ||
        spec.floorSpecialColumn != std::floor(spec.floorSpecialColumn) ||
        spec.floorSpecialRow != std::floor(spec.floorSpecialRow) ||
        (spec.floorSpecialKinds > 0.0f &&
         (spec.floorSpecialColumn + spec.floorSpecialKinds > spec.floorStones || spec.floorSpecialRow >= spec.floorStones)))
    {
        return "A ground layer's floor holds 0 (none) to 16 special stones, shown on 0 to 1 of its stones, side by side "
               "from a whole stone's column and row within its image's stones.";
    }
    if (!IsFraction(spec.floorLeftColor.r) || !IsFraction(spec.floorLeftColor.g) ||
        !IsFraction(spec.floorLeftColor.b) || !IsFraction(spec.floorLeftInJoints) ||
        !IsFraction(spec.floorLeftLevel) || !IsFraction(spec.floorLeftDust) ||
        !std::isfinite(spec.floorLeftMetres) || spec.floorLeftMetres <= 0.0f)
    {
        return "What a ground layer left on its floor has a colour of channels 0 to 1, lies in 0 to 1 of its joints up "
               "to 0 to 1 of the relief high and as 0 to 1 of dust, in drifts wider than nothing.";
    }
    if (!std::isfinite(spec.floorPolish) || spec.floorPolish < 0.0f || spec.floorPolish > 3.0f ||
        !std::isfinite(spec.floorPolishRoughness) ||
        spec.floorPolishRoughness < 0.05f || spec.floorPolishRoughness > 1.0f ||
        !IsFraction(spec.floorPolishVariety) || !IsFraction(spec.floorMirror) || !IsFraction(spec.floorSkyTint))
    {
        return "A ground layer's floor is polished 0 (none) to 3, with a roughness of 0.05 to 1 and a variety of 0 to "
               "1, mirrors 0 to 1 of what stands round it and takes 0 to 1 of the sky's colour.";
    }
    // E119: the colour beneath, of channels 0 to 1, taken 0 to 2 of the way,
    // under a crust of 0 to 1 metre and over a fade wider than nothing.
    if (!IsFraction(spec.deepColor.r) || !IsFraction(spec.deepColor.g) || !IsFraction(spec.deepColor.b) ||
        !std::isfinite(spec.deepAmount) || spec.deepAmount < 0.0f || spec.deepAmount > 2.0f ||
        !std::isfinite(spec.deepCrustMetres) || spec.deepCrustMetres < 0.0f || spec.deepCrustMetres > 1.0f ||
        !std::isfinite(spec.deepFadeMetres) || spec.deepFadeMetres <= 0.0f || spec.deepFadeMetres > 1.0f ||
        !std::isfinite(spec.markFullMetres) || spec.markFullMetres < 0.0f)
    {
        return "A ground layer's colour beneath has channels 0 to 1 and is taken 0 (none) to 2 of the way, under a "
               "crust of 0 to 1 metre and over a fade wider than nothing and at most a metre; a whole mark says a "
               "change of 0 metres (nothing) or more.";
    }
    if (!IsFraction(spec.deeperColor.r) || !IsFraction(spec.deeperColor.g) || !IsFraction(spec.deeperColor.b) ||
        !std::isfinite(spec.deeperMetres) || spec.deeperMetres < 0.0f || spec.deeperMetres > 10.0f ||
        !std::isfinite(spec.markDepthMetres) || spec.markDepthMetres < 0.0f)
    {
        return "A ground layer's colour deeper down has channels 0 to 1 and is whole 0 (none) to 10 metres down, and "
               "its marks tell a depth of 0 metres (none) or more.";
    }
    if (spec.markDepthMetres > 0.0f && spec.markTexelsPerChunkSide == 0)
    {
        return "A ground layer's marks' depths need its marks.";
    }
    if (!IsFraction(spec.strataAmount) || !IsFraction(spec.strataLevelShare) || !std::isfinite(spec.strataMetres) ||
        spec.strataMetres <= 0.0f || spec.strataMetres > 1.0f || !std::isfinite(spec.strataBendMetres) ||
        spec.strataBendMetres < 0.0f || spec.strataBendMetres > 10.0f)
    {
        return "A ground layer's strata are 0 (none) to 1 lighter or darker, and 0 to 1 of that where a cut is level, "
               "thicker than nothing and at most a metre, and bend 0 to 10 metres.";
    }
    return "";
}

GroundLayer::GroundLayer(const GroundLayerSpec& layerSpec)
    : spec(layerSpec),
      id(nextGroundLayerId++)
{
    std::size_t chunkCount = static_cast<std::size_t>(ChunkCount());
    states.assign(chunkCount, GroundLayerChunkState::Full);
    grids.resize(chunkCount);
    // The grids the nearest chunks' texels are kept in, made now: one made
    // while the game is played costs its first touch of every page.
    spareGrids.resize(static_cast<std::size_t>(std::min(spec.residentChunks, ChunkCount())));
    for (std::vector<std::uint8_t>& grid : spareGrids)
    {
        grid.assign(static_cast<std::size_t>(TexelsPerChunk()), 0);
    }
    coverages.resize(chunkCount);
    isResident.assign(chunkCount, false);
    changedRectangles.resize(chunkCount);
    if (HasMarks())
    {
        markGrids.resize(chunkCount);
        isMarkResident.assign(chunkCount, false);
        changedMarkRectangles.resize(chunkCount);
        // The grids the nearest chunks' marks are kept in, made now: one
        // made while the game is played costs its first touch of every page,
        // about 2 ms a chunk in the editor.
        spareMarkGrids.resize(static_cast<std::size_t>(std::min(spec.residentMarkChunks, ChunkCount())));
        for (std::vector<std::uint8_t>& grid : spareMarkGrids)
        {
            grid.assign(static_cast<std::size_t>(MarksPerChunk()), 0);
        }
    }
    if (HasPressedMarks())
    {
        // And their pressed marks' (E19e), for the same reason.
        pressedGrids.resize(chunkCount);
        sparePressedGrids.resize(spareMarkGrids.size());
        for (std::vector<std::uint8_t>& grid : sparePressedGrids)
        {
            grid.assign(static_cast<std::size_t>(MarksPerChunk()), 0);
        }
    }
    if (HasFreshMarks())
    {
        // And how fresh they are, the same way.
        freshGrids.resize(chunkCount);
        spareFreshGrids.resize(spareMarkGrids.size());
        for (std::vector<std::uint8_t>& grid : spareFreshGrids)
        {
            grid.assign(static_cast<std::size_t>(MarksPerChunk()), 0);
        }
    }
    if (HasMarkDepths())
    {
        // And how deep they were dug, the same way.
        depthGrids.resize(chunkCount);
        spareDepthGrids.resize(spareMarkGrids.size());
        for (std::vector<std::uint8_t>& grid : spareDepthGrids)
        {
            grid.assign(static_cast<std::size_t>(MarksPerChunk()), 0);
        }
    }
}

bool GroundLayer::SetLook(const GroundLayerLook& look, std::string& outProblem)
{
    GroundLayerSpec changed = spec;
    static_cast<GroundLayerLook&>(changed) = look;
    std::string problem = Problem(changed);
    if (!problem.empty())
    {
        outProblem = problem;
        return false;
    }
    bool wasRound = spec.lipMetres > 0.0f && spec.standsOnLevelGround;
    bool isRound = changed.lipMetres > 0.0f && changed.standsOnLevelGround;
    spec = changed;
    if (wasRound != isRound)
    {
        copyVersion++;
    }
    return true;
}

GroundLayerRectangle GroundLayer::WholeChunk() const
{
    GroundLayerRectangle whole;
    whole.maxX = spec.texelsPerChunkSide - 1;
    whole.maxZ = spec.texelsPerChunkSide - 1;
    return whole;
}

GroundLayerChunkState GroundLayer::StateOf(int chunkIndex) const
{
    if (chunkIndex < 0 || chunkIndex >= ChunkCount())
    {
        return GroundLayerChunkState::Full;
    }
    return states[static_cast<std::size_t>(chunkIndex)];
}

const std::uint8_t* GroundLayer::TexelsOf(int chunkIndex) const
{
    if (StateOf(chunkIndex) != GroundLayerChunkState::Partial || grids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        return nullptr;
    }
    return grids[static_cast<std::size_t>(chunkIndex)].data();
}

const std::uint8_t* GroundLayer::CoverageOf(int chunkIndex) const
{
    if (StateOf(chunkIndex) != GroundLayerChunkState::Partial)
    {
        return nullptr;
    }
    return coverages[static_cast<std::size_t>(chunkIndex)].data();
}

void GroundLayer::ReadTexels(int minX, int minZ, int width, int height, std::uint8_t* out) const
{
    if (out == nullptr || width <= 0 || height <= 0)
    {
        return;
    }
    const int side = spec.texelsPerChunkSide;
    const int cells = spec.coverageTexelsPerChunkSide;
    const std::uint8_t beyond = (spec.beyond == GroundLayerChunkState::Full) ? std::uint8_t(255) : std::uint8_t(0);
    // A chunk's row of them at a time: the texels of one chunk along a row
    // are one copy, or one fill.
    for (int row = 0; row < height; row++)
    {
        const int texelZ = minZ + row;
        std::uint8_t* line = out + static_cast<std::size_t>(row) * static_cast<std::size_t>(width);
        const bool isRowInside = texelZ >= 0 && texelZ < spec.chunksZ * side;
        int column = 0;
        while (column < width)
        {
            const int texelX = minX + column;
            if (!isRowInside || texelX < 0 || texelX >= spec.chunksX * side)
            {
                line[column] = beyond;
                column++;
                continue;
            }
            const int chunkX = texelX / side;
            const int chunkZ = texelZ / side;
            const int withinX = texelX - chunkX * side;
            const int withinZ = texelZ - chunkZ * side;
            const int count = std::min(width - column, side - withinX);
            const std::size_t chunkIndex = static_cast<std::size_t>(chunkZ) * static_cast<std::size_t>(spec.chunksX) +
                                           static_cast<std::size_t>(chunkX);
            const GroundLayerChunkState state = states[chunkIndex];
            if (state != GroundLayerChunkState::Partial)
            {
                std::memset(line + column, (state == GroundLayerChunkState::Full) ? 255 : 0, static_cast<std::size_t>(count));
            }
            else if (grids[chunkIndex].empty() && coverages[chunkIndex].empty())
            {
                std::memset(line + column, 255, static_cast<std::size_t>(count));
            }
            else if (!grids[chunkIndex].empty())
            {
                std::memcpy(line + column,
                            grids[chunkIndex].data() + static_cast<std::size_t>(withinZ) * static_cast<std::size_t>(side) +
                                static_cast<std::size_t>(withinX),
                            static_cast<std::size_t>(count));
            }
            else
            {
                // A cut chunk that keeps no texels: its coverage's cell over
                // each.
                const std::uint8_t* coverage = coverages[chunkIndex].data();
                const int cellZ = withinZ * cells / side;
                for (int index = 0; index < count; index++)
                {
                    const int cellX = (withinX + index) * cells / side;
                    line[column + index] =
                        coverage[static_cast<std::size_t>(cellZ) * static_cast<std::size_t>(cells) + static_cast<std::size_t>(cellX)];
                }
            }
            column += count;
        }
    }
}

bool GroundLayer::IsResident(int chunkIndex) const
{
    return chunkIndex >= 0 && chunkIndex < ChunkCount() && isResident[static_cast<std::size_t>(chunkIndex)];
}

void GroundLayer::LetGo(int chunkIndex)
{
    std::size_t index = static_cast<std::size_t>(chunkIndex);
    if (!grids[index].empty() && static_cast<int>(spareGrids.size()) < spec.residentChunks)
    {
        spareGrids.emplace_back();
        spareGrids.back().swap(grids[index]);
    }
    std::vector<std::uint8_t>().swap(grids[index]);
    if (isResident[index])
    {
        isResident[index] = false;
        residentCount--;
    }
}

void GroundLayer::TakeSpareGrid(std::vector<std::uint8_t>& texels)
{
    if (texels.empty() && !spareGrids.empty())
    {
        texels.swap(spareGrids.back());
        spareGrids.pop_back();
    }
}

bool GroundLayer::SetChunkState(int chunkIndex, GroundLayerChunkState state)
{
    if (chunkIndex < 0 || chunkIndex >= ChunkCount() || state == GroundLayerChunkState::Partial)
    {
        return false;
    }

    GroundLayerChunkState& current = states[static_cast<std::size_t>(chunkIndex)];
    if (current == state)
    {
        return true;
    }
    if (current == GroundLayerChunkState::Partial)
    {
        LetGo(chunkIndex);
        std::vector<std::uint8_t>().swap(coverages[static_cast<std::size_t>(chunkIndex)]);
        partialChunkCount--;
        isChoiceStale = true;
    }
    current = state;
    NoteChange(chunkIndex, WholeChunk());
    return true;
}

bool GroundLayer::WriteTexels(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    const int side = spec.texelsPerChunkSide;
    if (chunkIndex < 0 || chunkIndex >= ChunkCount() || grid == nullptr)
    {
        return false;
    }
    if (rectangle.minX < 0 || rectangle.minZ < 0 || rectangle.maxX >= side || rectangle.maxZ >= side ||
        rectangle.minX > rectangle.maxX || rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }

    std::size_t index = static_cast<std::size_t>(chunkIndex);
    GroundLayerChunkState& state = states[index];
    std::vector<std::uint8_t>& texels = grids[index];
    if (state != GroundLayerChunkState::Partial)
    {
        // What the chunk was, everywhere the rectangle does not reach: its
        // texels, while there is room for them, and its coverage.
        std::uint8_t was = (state == GroundLayerChunkState::Full) ? std::uint8_t(255) : std::uint8_t(0);
        if (residentCount < spec.residentChunks)
        {
            TakeSpareGrid(texels);
            texels.assign(static_cast<std::size_t>(TexelsPerChunk()), was);
            isResident[index] = true;
            residentCount++;
        }
        coverages[index].assign(static_cast<std::size_t>(CoverageCellCount()), was);
        state = GroundLayerChunkState::Partial;
        partialChunkCount++;
        isChoiceStale = true;
        NoteChange(chunkIndex, WholeChunk());
    }
    else if (isResident[index] && texels.empty())
    {
        // Chosen while it kept no texels: the game's grid is all of them.
        TakeSpareGrid(texels);
        texels.assign(grid, grid + TexelsPerChunk());
        NoteChange(chunkIndex, WholeChunk());
    }

    if (!texels.empty())
    {
        std::size_t width = static_cast<std::size_t>(rectangle.maxX - rectangle.minX + 1);
        for (int row = rectangle.minZ; row <= rectangle.maxZ; row++)
        {
            std::size_t offset = static_cast<std::size_t>(row) * static_cast<std::size_t>(side) +
                                 static_cast<std::size_t>(rectangle.minX);
            std::memcpy(texels.data() + offset, grid + offset, width);
        }
    }
    MeasureCoverage(chunkIndex, rectangle, grid);
    NoteChange(chunkIndex, rectangle);
    return true;
}

void GroundLayer::MeasureCoverage(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    // A cell spans the texels from side * cell / cells up to the next cell's.
    RasterWorkTimer timer(RasterWork().groundLayerCoverageMeasureMicroseconds);
    const int side = spec.texelsPerChunkSide;
    const int cells = spec.coverageTexelsPerChunkSide;
    std::vector<std::uint8_t>& coverage = coverages[static_cast<std::size_t>(chunkIndex)];
    auto firstTexel = [&](int cell)
    {
        return side * cell / cells;
    };
    int firstColumn = rectangle.minX * cells / side;
    int lastColumn = rectangle.maxX * cells / side;
    int firstRow = rectangle.minZ * cells / side;
    int lastRow = rectangle.maxZ * cells / side;
    for (int row = firstRow; row <= lastRow; row++)
    {
        // A cell's texels, found once a cell and not once a texel (E82):
        // a game that changes a chunk's layer every tick has a hundred
        // thousand texels summed a frame.
        const int firstTexelRow = firstTexel(row);
        const int endTexelRow = firstTexel(row + 1);
        for (int column = firstColumn; column <= lastColumn; column++)
        {
            const int firstTexelColumn = firstTexel(column);
            const int endTexelColumn = firstTexel(column + 1);
            unsigned int sum = 0;
            int texelCount = 0;
            for (int texelRow = firstTexelRow; texelRow < endTexelRow; texelRow++)
            {
                const std::uint8_t* line = grid + static_cast<std::size_t>(texelRow) * static_cast<std::size_t>(side);
                for (int texelColumn = firstTexelColumn; texelColumn < endTexelColumn; texelColumn++)
                {
                    sum += line[texelColumn];
                }
                texelCount += endTexelColumn - firstTexelColumn;
            }
            coverage[static_cast<std::size_t>(row) * static_cast<std::size_t>(cells) + static_cast<std::size_t>(column)] =
                static_cast<std::uint8_t>((texelCount > 0) ? (sum + static_cast<unsigned int>(texelCount) / 2) /
                                                                 static_cast<unsigned int>(texelCount)
                                                           : 0);
        }
    }
}

void GroundLayer::FocusOn(float x, float z)
{
    ChooseMarkChunks(x, z);

    // While every Partial chunk fits, every one keeps its texels.
    if (partialChunkCount <= spec.residentChunks)
    {
        if (residentCount < partialChunkCount)
        {
            for (int chunkIndex = 0; chunkIndex < ChunkCount(); chunkIndex++)
            {
                std::size_t index = static_cast<std::size_t>(chunkIndex);
                if (states[index] == GroundLayerChunkState::Partial && !isResident[index])
                {
                    isResident[index] = true;
                    residentCount++;
                    wantedChunks.push_back(chunkIndex);
                }
            }
        }
        isChoiceStale = true;
        return;
    }

    float chunkMetres = static_cast<float>(spec.texelsPerChunkSide) * spec.texelMetres;
    float movedX = x - chosenX;
    float movedZ = z - chosenZ;
    if (!isChoiceStale && movedX * movedX + movedZ * movedZ < 0.25f * chunkMetres * chunkMetres)
    {
        return;
    }
    chosenX = x;
    chosenZ = z;
    isChoiceStale = false;

    // The nearest residentChunks Partial chunks, by their centres.
    std::vector<std::pair<float, int>> partial;
    partial.reserve(static_cast<std::size_t>(partialChunkCount));
    for (int chunkIndex = 0; chunkIndex < ChunkCount(); chunkIndex++)
    {
        if (states[static_cast<std::size_t>(chunkIndex)] != GroundLayerChunkState::Partial)
        {
            continue;
        }
        float centreX = spec.originX + (static_cast<float>(chunkIndex % spec.chunksX) + 0.5f) * chunkMetres;
        float centreZ = spec.originZ + (static_cast<float>(chunkIndex / spec.chunksX) + 0.5f) * chunkMetres;
        float offsetX = centreX - x;
        float offsetZ = centreZ - z;
        partial.push_back({offsetX * offsetX + offsetZ * offsetZ, chunkIndex});
    }
    std::nth_element(partial.begin(), partial.begin() + spec.residentChunks, partial.end());
    std::sort(partial.begin(), partial.begin() + spec.residentChunks);
    std::vector<bool> isChosen(static_cast<std::size_t>(ChunkCount()), false);
    for (int rank = 0; rank < spec.residentChunks; rank++)
    {
        isChosen[static_cast<std::size_t>(partial[static_cast<std::size_t>(rank)].second)] = true;
    }

    // Those let go first, so there is room for those chosen.
    for (int chunkIndex = 0; chunkIndex < ChunkCount(); chunkIndex++)
    {
        std::size_t index = static_cast<std::size_t>(chunkIndex);
        if (isResident[index] && !isChosen[index])
        {
            LetGo(chunkIndex);
            NoteChange(chunkIndex, WholeChunk());
        }
    }
    // Nearest first, and before any still waiting from an earlier choice.
    std::vector<int> waiting;
    waiting.swap(wantedChunks);
    for (int rank = 0; rank < spec.residentChunks; rank++)
    {
        int chunkIndex = partial[static_cast<std::size_t>(rank)].second;
        std::size_t index = static_cast<std::size_t>(chunkIndex);
        if (!isResident[index])
        {
            isResident[index] = true;
            residentCount++;
            wantedChunks.push_back(chunkIndex);
        }
    }
    wantedChunks.insert(wantedChunks.end(), waiting.begin(), waiting.end());
}

std::vector<int> GroundLayer::TakeWantedChunks(int most)
{
    // Only those still chosen and still waiting.
    std::vector<int> wanted;
    std::vector<int> later;
    for (int chunkIndex : wantedChunks)
    {
        if (!IsResident(chunkIndex) || !grids[static_cast<std::size_t>(chunkIndex)].empty())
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
    wantedChunks.swap(later);
    return wanted;
}

std::vector<GroundLayer::Change> GroundLayer::TakeChanges()
{
    std::vector<Change> changes;
    changes.reserve(changedChunks.size());
    for (int chunkIndex : changedChunks)
    {
        Change change;
        change.chunkIndex = chunkIndex;
        change.rectangles.swap(changedRectangles[static_cast<std::size_t>(chunkIndex)]);
        changes.push_back(std::move(change));
    }
    changedChunks.clear();
    return changes;
}

void GroundLayer::NoteChange(int chunkIndex, const GroundLayerRectangle& rectangle)
{
    // Writes within a coverage cell of each other are one rectangle.
    const int margin = std::max(spec.texelsPerChunkSide / spec.coverageTexelsPerChunkSide, 1);
    NoteRectangle(changedRectangles, changedChunks, chunkIndex, rectangle, margin);
}

GroundLayerRectangle GroundLayer::WholeMarkChunk() const
{
    GroundLayerRectangle whole;
    whole.maxX = spec.markTexelsPerChunkSide - 1;
    whole.maxZ = spec.markTexelsPerChunkSide - 1;
    return whole;
}

bool GroundLayer::IsMarkResident(int chunkIndex) const
{
    return HasMarks() && chunkIndex >= 0 && chunkIndex < ChunkCount() &&
           isMarkResident[static_cast<std::size_t>(chunkIndex)];
}

const std::uint8_t* GroundLayer::MarksOf(int chunkIndex) const
{
    if (!IsMarkResident(chunkIndex) || markGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        return nullptr;
    }
    return markGrids[static_cast<std::size_t>(chunkIndex)].data();
}

const std::uint8_t* GroundLayer::PressedMarksOf(int chunkIndex) const
{
    if (!HasPressedMarks() || !IsMarkResident(chunkIndex) || pressedGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        return nullptr;
    }
    return pressedGrids[static_cast<std::size_t>(chunkIndex)].data();
}

const std::uint8_t* GroundLayer::MarkDepthsOf(int chunkIndex) const
{
    if (!HasMarkDepths() || !IsMarkResident(chunkIndex) || depthGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        return nullptr;
    }
    return depthGrids[static_cast<std::size_t>(chunkIndex)].data();
}

const std::uint8_t* GroundLayer::FreshMarksOf(int chunkIndex) const
{
    if (!HasFreshMarks() || !IsMarkResident(chunkIndex) || freshGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        return nullptr;
    }
    return freshGrids[static_cast<std::size_t>(chunkIndex)].data();
}

void GroundLayer::ChooseMarkChunks(float x, float z)
{
    if (!HasMarks())
    {
        return;
    }
    const float chunkMetres = static_cast<float>(spec.texelsPerChunkSide) * spec.texelMetres;
    const float movedX = x - markChosenX;
    const float movedZ = z - markChosenZ;
    if (!isMarkChoiceStale && movedX * movedX + movedZ * movedZ < 0.25f * chunkMetres * chunkMetres)
    {
        return;
    }
    markChosenX = x;
    markChosenZ = z;
    isMarkChoiceStale = false;

    // The nearest residentMarkChunks chunks, by their centres.
    const int count = std::min(spec.residentMarkChunks, ChunkCount());
    std::vector<std::pair<float, int>> nearest;
    nearest.reserve(static_cast<std::size_t>(ChunkCount()));
    for (int chunkIndex = 0; chunkIndex < ChunkCount(); chunkIndex++)
    {
        float centreX = spec.originX + (static_cast<float>(chunkIndex % spec.chunksX) + 0.5f) * chunkMetres;
        float centreZ = spec.originZ + (static_cast<float>(chunkIndex / spec.chunksX) + 0.5f) * chunkMetres;
        float offsetX = centreX - x;
        float offsetZ = centreZ - z;
        nearest.push_back({offsetX * offsetX + offsetZ * offsetZ, chunkIndex});
    }
    std::nth_element(nearest.begin(), nearest.begin() + (count - 1), nearest.end());
    std::sort(nearest.begin(), nearest.begin() + count);
    std::vector<bool> isChosen(static_cast<std::size_t>(ChunkCount()), false);
    for (int rank = 0; rank < count; rank++)
    {
        isChosen[static_cast<std::size_t>(nearest[static_cast<std::size_t>(rank)].second)] = true;
    }

    // Those let go first, then those chosen, nearest first and before any
    // still waiting from an earlier choice; and how far the chosen reach: to
    // the nearest edge of a chunk not chosen.
    float nearestUnchosen = -1.0f;
    for (int chunkIndex = 0; chunkIndex < ChunkCount(); chunkIndex++)
    {
        std::size_t index = static_cast<std::size_t>(chunkIndex);
        if (isChosen[index])
        {
            continue;
        }
        if (isMarkResident[index])
        {
            isMarkResident[index] = false;
            LetGoOfMarks(chunkIndex);
            NoteMarkChange(chunkIndex, WholeMarkChunk());
        }
        float minX = spec.originX + static_cast<float>(chunkIndex % spec.chunksX) * chunkMetres;
        float minZ = spec.originZ + static_cast<float>(chunkIndex / spec.chunksX) * chunkMetres;
        float awayX = std::max({minX - x, 0.0f, x - (minX + chunkMetres)});
        float awayZ = std::max({minZ - z, 0.0f, z - (minZ + chunkMetres)});
        float distance = std::sqrt(awayX * awayX + awayZ * awayZ);
        if (nearestUnchosen < 0.0f || distance < nearestUnchosen)
        {
            nearestUnchosen = distance;
        }
    }
    std::vector<int> waiting;
    waiting.swap(wantedMarkChunks);
    for (int rank = 0; rank < count; rank++)
    {
        int chunkIndex = nearest[static_cast<std::size_t>(rank)].second;
        std::size_t index = static_cast<std::size_t>(chunkIndex);
        if (!isMarkResident[index])
        {
            isMarkResident[index] = true;
            wantedMarkChunks.push_back(chunkIndex);
        }
    }
    wantedMarkChunks.insert(wantedMarkChunks.end(), waiting.begin(), waiting.end());
    // With every chunk chosen nothing past them is marked to fade into.
    markReachMetres = (nearestUnchosen < 0.0f) ? 1.0e9f : std::max(0.0f, nearestUnchosen - 0.5f * chunkMetres);
}

std::vector<int> GroundLayer::TakeWantedMarkChunks(int most)
{
    // Only those still chosen and still waiting.
    std::vector<int> wanted;
    std::vector<int> later;
    for (int chunkIndex : wantedMarkChunks)
    {
        if (!IsMarkResident(chunkIndex) || !markGrids[static_cast<std::size_t>(chunkIndex)].empty())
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
    wantedMarkChunks.swap(later);
    return wanted;
}

bool GroundLayer::WriteMarks(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    const int side = spec.markTexelsPerChunkSide;
    if (!IsMarkResident(chunkIndex) || grid == nullptr || rectangle.minX < 0 || rectangle.minZ < 0 ||
        rectangle.maxX >= side || rectangle.maxZ >= side || rectangle.minX > rectangle.maxX ||
        rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }
    return WriteMarkGrid(markGrids, spareMarkGrids, chunkIndex, rectangle, grid);
}

bool GroundLayer::WritePressedMarks(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    const int side = spec.markTexelsPerChunkSide;
    if (!HasPressedMarks() || !IsMarkResident(chunkIndex) || grid == nullptr || rectangle.minX < 0 ||
        rectangle.minZ < 0 || rectangle.maxX >= side || rectangle.maxZ >= side || rectangle.minX > rectangle.maxX ||
        rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }
    return WriteMarkGrid(pressedGrids, sparePressedGrids, chunkIndex, rectangle, grid);
}

bool GroundLayer::WriteMarkDepths(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    const int side = spec.markTexelsPerChunkSide;
    if (!HasMarkDepths() || !IsMarkResident(chunkIndex) || grid == nullptr || rectangle.minX < 0 ||
        rectangle.minZ < 0 || rectangle.maxX >= side || rectangle.maxZ >= side || rectangle.minX > rectangle.maxX ||
        rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }
    return WriteMarkGrid(depthGrids, spareDepthGrids, chunkIndex, rectangle, grid);
}

bool GroundLayer::WriteFreshMarks(int chunkIndex, const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    const int side = spec.markTexelsPerChunkSide;
    if (!HasFreshMarks() || !IsMarkResident(chunkIndex) || grid == nullptr || rectangle.minX < 0 ||
        rectangle.minZ < 0 || rectangle.maxX >= side || rectangle.maxZ >= side || rectangle.minX > rectangle.maxX ||
        rectangle.minZ > rectangle.maxZ)
    {
        return false;
    }
    return WriteMarkGrid(freshGrids, spareFreshGrids, chunkIndex, rectangle, grid);
}

bool GroundLayer::WriteMarkGrid(std::vector<std::vector<std::uint8_t>>& markOrPressedGrids,
                                std::vector<std::vector<std::uint8_t>>& spares, int chunkIndex,
                                const GroundLayerRectangle& rectangle, const std::uint8_t* grid)
{
    const int side = spec.markTexelsPerChunkSide;
    std::vector<std::uint8_t>& marks = markOrPressedGrids[static_cast<std::size_t>(chunkIndex)];
    if (marks.empty())
    {
        if (!spares.empty())
        {
            marks.swap(spares.back());
            spares.pop_back();
        }
        marks.assign(grid, grid + MarksPerChunk());
        NoteMarkChange(chunkIndex, WholeMarkChunk());
        return true;
    }
    std::size_t width = static_cast<std::size_t>(rectangle.maxX - rectangle.minX + 1);
    for (int row = rectangle.minZ; row <= rectangle.maxZ; row++)
    {
        std::size_t offset =
            static_cast<std::size_t>(row) * static_cast<std::size_t>(side) + static_cast<std::size_t>(rectangle.minX);
        std::memcpy(marks.data() + offset, grid + offset, width);
    }
    NoteMarkChange(chunkIndex, rectangle);
    return true;
}

bool GroundLayer::ClearMarks(int chunkIndex)
{
    if (!IsMarkResident(chunkIndex))
    {
        return false;
    }
    if (!markGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        LetGoOfMarkGrid(markGrids[static_cast<std::size_t>(chunkIndex)], spareMarkGrids);
        NoteMarkChange(chunkIndex, WholeMarkChunk());
    }
    // Unmarked, nothing of it is dug.
    if (HasMarkDepths() && !depthGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        LetGoOfMarkGrid(depthGrids[static_cast<std::size_t>(chunkIndex)], spareDepthGrids);
        NoteMarkChange(chunkIndex, WholeMarkChunk());
    }
    // Nor fresh.
    return ClearFreshMarks(chunkIndex);
}

bool GroundLayer::ClearFreshMarks(int chunkIndex)
{
    if (!IsMarkResident(chunkIndex))
    {
        return false;
    }
    if (HasFreshMarks() && !freshGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        LetGoOfMarkGrid(freshGrids[static_cast<std::size_t>(chunkIndex)], spareFreshGrids);
        NoteMarkChange(chunkIndex, WholeMarkChunk());
    }
    return true;
}

bool GroundLayer::ClearPressedMarks(int chunkIndex)
{
    if (!IsMarkResident(chunkIndex))
    {
        return false;
    }
    if (HasPressedMarks() && !pressedGrids[static_cast<std::size_t>(chunkIndex)].empty())
    {
        LetGoOfMarkGrid(pressedGrids[static_cast<std::size_t>(chunkIndex)], sparePressedGrids);
        NoteMarkChange(chunkIndex, WholeMarkChunk());
    }
    return true;
}

void GroundLayer::SetFlow(const std::vector<GroundLayerFlowSpot>& spots, double seconds)
{
    flowSeconds = std::isfinite(seconds) ? seconds : 0.0;
    flowSpots.clear();
    for (const GroundLayerFlowSpot& spot : spots)
    {
        const bool isNumber = std::isfinite(spot.x) && std::isfinite(spot.z) && std::isfinite(spot.radius) &&
                              std::isfinite(spot.amount);
        if (!isNumber || spot.radius <= 0.0f || spot.amount <= 0.0f)
        {
            continue;
        }
        GroundLayerFlowSpot kept = spot;
        kept.amount = std::min(spot.amount, 1.0f);
        flowSpots.push_back(kept);
    }
}

void GroundLayer::LetGoOfMarks(int chunkIndex)
{
    LetGoOfMarkGrid(markGrids[static_cast<std::size_t>(chunkIndex)], spareMarkGrids);
    if (HasPressedMarks())
    {
        LetGoOfMarkGrid(pressedGrids[static_cast<std::size_t>(chunkIndex)], sparePressedGrids);
    }
    if (HasFreshMarks())
    {
        LetGoOfMarkGrid(freshGrids[static_cast<std::size_t>(chunkIndex)], spareFreshGrids);
    }
    if (HasMarkDepths())
    {
        LetGoOfMarkGrid(depthGrids[static_cast<std::size_t>(chunkIndex)], spareDepthGrids);
    }
}

void GroundLayer::LetGoOfMarkGrid(std::vector<std::uint8_t>& grid, std::vector<std::vector<std::uint8_t>>& spares)
{
    if (grid.empty())
    {
        return;
    }
    // As many kept as chunks keep marks, which is all that may be asked for.
    if (static_cast<int>(spares.size()) < spec.residentMarkChunks)
    {
        spares.emplace_back();
        spares.back().swap(grid);
    }
    std::vector<std::uint8_t>().swap(grid);
}

std::vector<GroundLayer::Change> GroundLayer::TakeMarkChanges()
{
    std::vector<Change> changes;
    changes.reserve(changedMarkChunks.size());
    for (int chunkIndex : changedMarkChunks)
    {
        Change change;
        change.chunkIndex = chunkIndex;
        change.rectangles.swap(changedMarkRectangles[static_cast<std::size_t>(chunkIndex)]);
        changes.push_back(std::move(change));
    }
    changedMarkChunks.clear();
    return changes;
}

void GroundLayer::NoteMarkChange(int chunkIndex, const GroundLayerRectangle& rectangle)
{
    // Writes within a coverage cell's width of each other are one rectangle,
    // as the texels' are.
    const int margin = std::max(spec.markTexelsPerChunkSide / spec.coverageTexelsPerChunkSide, 1);
    NoteRectangle(changedMarkRectangles, changedMarkChunks, chunkIndex, rectangle, margin);
}

std::string GroundLayer::LinesProblem(const GroundLinesSpec& lines)
{
    if (lines.cellsX < 0 || lines.cellsZ < 0 || lines.cellsX > MaximumLineCellsPerSide ||
        lines.cellsZ > MaximumLineCellsPerSide)
    {
        return "A ground layer's lines have 0 (none) to " + std::to_string(MaximumLineCellsPerSide) +
               " cells across X and Z.";
    }
    if (!std::isfinite(lines.cellMetres) || lines.cellMetres <= 0.0f)
    {
        return "A ground layer's line cell is wider than nothing.";
    }
    if (!std::isfinite(lines.originX) || !std::isfinite(lines.originZ))
    {
        return "A ground layer's lines' origin is a number.";
    }
    if (!IsFraction(lines.color.r) || !IsFraction(lines.color.g) || !IsFraction(lines.color.b) ||
        !IsFraction(lines.fillColor.r) || !IsFraction(lines.fillColor.g) || !IsFraction(lines.fillColor.b))
    {
        return "A ground layer's lines and fill have colour channels 0 to 1.";
    }
    if (!IsFraction(lines.opacity) || !IsFraction(lines.fillOpacity) || !IsFraction(lines.glow))
    {
        return "A ground layer's lines' opacity, fill opacity and glow are 0 to 1.";
    }
    if (!std::isfinite(lines.widthMetres) || lines.widthMetres <= 0.0f || lines.widthMetres > lines.cellMetres ||
        !std::isfinite(lines.leastWidthPixels) || lines.leastWidthPixels < 0.0f || lines.leastWidthPixels > 16.0f)
    {
        return "A ground layer's lines are wider than nothing and no wider than a cell, and at least 0 to 16 "
               "pixels wide.";
    }
    if (!std::isfinite(lines.dashMetres) || lines.dashMetres <= 0.0f || !std::isfinite(lines.gapMetres) ||
        lines.gapMetres < 0.0f || !std::isfinite(lines.dotMetres) || lines.dotMetres < 0.0f ||
        lines.dotMetres > lines.cellMetres)
    {
        return "A ground layer's dashes are longer than nothing, its gaps 0 (solid) or longer, and its dots 0 "
               "(none) to a cell across.";
    }
    if (!std::isfinite(lines.reachMetres) || lines.reachMetres < 0.0f)
    {
        return "A ground layer's lines reach 0 (the window's) or more metres.";
    }
    if (!std::isfinite(lines.brightness) || lines.brightness < 0.0f || lines.brightness > 4.0f)
    {
        return "A ground layer's lines are 0 to 4 times as bright as level ground in the sun.";
    }
    if (!std::isfinite(lines.softMetres) || lines.softMetres < 0.0f || lines.softMetres > lines.cellMetres)
    {
        return "A ground layer's lines are blurred over 0 to a cell's width.";
    }
    return "";
}

bool GroundLayer::SetLines(const GroundLinesSpec& lines)
{
    if (!LinesProblem(lines).empty())
    {
        return false;
    }
    bool isSameGrid = lines.cellsX == lineSpec.cellsX && lines.cellsZ == lineSpec.cellsZ &&
                      lines.cellMetres == lineSpec.cellMetres && lines.originX == lineSpec.originX &&
                      lines.originZ == lineSpec.originZ;
    lineSpec = lines;
    if (!isSameGrid)
    {
        lineCells.assign(static_cast<std::size_t>(lines.cellsX) * static_cast<std::size_t>(lines.cellsZ), 0);
    }
    return true;
}

void GroundLayer::ClearLines()
{
    lineSpec = GroundLinesSpec();
    std::vector<std::uint16_t>().swap(lineCells);
}

bool GroundLayer::SetLineCell(int cellX, int cellZ, std::uint8_t outline, std::uint8_t fill)
{
    if (cellX < 0 || cellZ < 0 || cellX >= lineSpec.cellsX || cellZ >= lineSpec.cellsZ)
    {
        return false;
    }
    std::size_t index = static_cast<std::size_t>(cellZ) * static_cast<std::size_t>(lineSpec.cellsX) +
                        static_cast<std::size_t>(cellX);
    lineCells[index] = static_cast<std::uint16_t>(outline | (fill << 8));
    return true;
}

void GroundLayer::ClearLineCells()
{
    std::fill(lineCells.begin(), lineCells.end(), static_cast<std::uint16_t>(0));
}

std::string GroundLayer::OutlineProblem(const GroundOutlineSpec& outline)
{
    if (!std::isfinite(outline.middleX) || !std::isfinite(outline.middleZ) || !std::isfinite(outline.groundHeight) ||
        !std::isfinite(outline.groundClimbX) || !std::isfinite(outline.groundClimbZ))
    {
        return "A ground layer's outline's middle and the ground under it are numbers.";
    }
    const float forward = std::sqrt(outline.forwardX * outline.forwardX + outline.forwardZ * outline.forwardZ);
    const float side = std::sqrt(outline.sideAcross * outline.sideAcross + outline.sideAlong * outline.sideAlong);
    if (!(std::fabs(forward - 1.0f) < 0.01f) || !(std::fabs(side - 1.0f) < 0.01f))
    {
        return "A ground layer's outline's way forward and the side that works are units.";
    }
    if (!std::isfinite(outline.halfAcrossMetres) || outline.halfAcrossMetres <= 0.0f ||
        !std::isfinite(outline.halfAlongMetres) || outline.halfAlongMetres <= 0.0f ||
        !(outline.cornerMetres >= 0.0f) ||
        outline.cornerMetres > std::min(outline.halfAcrossMetres, outline.halfAlongMetres))
    {
        return "A ground layer's outline is wider and longer than nothing, its corners no wider than its lesser half.";
    }
    if (!IsFraction(outline.color.r) || !IsFraction(outline.color.g) || !IsFraction(outline.color.b) ||
        !IsFraction(outline.edgeColor.r) || !IsFraction(outline.edgeColor.g) || !IsFraction(outline.edgeColor.b))
    {
        return "A ground layer's outline has colour channels 0 to 1.";
    }
    if (!IsFraction(outline.opacity) || !IsFraction(outline.edgeOpacity) || !IsFraction(outline.lightOpacity) ||
        !IsFraction(outline.throughOpacity))
    {
        return "A ground layer's outline's opacities are 0 to 1.";
    }
    if (!(outline.brightness >= 0.0f) || outline.brightness > 4.0f || !(outline.sideMore >= 0.0f) ||
        outline.sideMore > 4.0f)
    {
        return "A ground layer's outline is 0 to 4 times as bright as level ground in the sun, and a side of it up to "
               "4 times more.";
    }
    if (!(outline.linePoints >= 0.0f) || outline.linePoints > 64.0f || !(outline.edgePoints >= 0.0f) ||
        outline.edgePoints > 64.0f || !(outline.lightPoints >= 0.0f) || outline.lightPoints > 256.0f)
    {
        return "A ground layer's outline's line and dark edge are 0 to 64 points wide and its light 0 to 256.";
    }
    if (!(outline.throughMetres >= 0.0f) || !std::isfinite(outline.throughMetres))
    {
        return "A ground layer's outline is seen through 0 or more metres.";
    }
    return "";
}

bool GroundLayer::SetOutline(const GroundOutlineSpec& outline)
{
    if (!OutlineProblem(outline).empty())
    {
        return false;
    }
    outlineSpec = outline;
    hasOutline = true;
    return true;
}

std::uint16_t GroundLayer::LineCellAt(int cellX, int cellZ) const
{
    if (cellX < 0 || cellZ < 0 || cellX >= lineSpec.cellsX || cellZ >= lineSpec.cellsZ)
    {
        return 0;
    }
    return lineCells[static_cast<std::size_t>(cellZ) * static_cast<std::size_t>(lineSpec.cellsX) +
                     static_cast<std::size_t>(cellX)];
}
