#pragma once

#include "Contexts/Game/Heightfield.h"

#include <algorithm>
#include <cmath>

// A heightfield's rise (HeightfieldSpec's `rise...`, sands-engine.md E81) as
// the CPU reads it, its line worked out once: what HeightfieldGlsl's
// HeightfieldRise is to the GPU.
//
// What a game hands a heightfield is how much lies on the rise at each
// sample; what is read between the samples, drawn, lit and answered is the
// ground's TOP there: each sample is lifted by the rise under it once, on the
// way (Lift), and nothing past that adds the rise to anything. So a rise
// under deep ground leaves no trace on it: no reading between lifted samples
// knows where the rise ends. The rise is asked for again only where the
// ground on it is thin, or bare.
struct HeightfieldRiseLine
{
    explicit HeightfieldRiseLine(const HeightfieldSpec& spec)
        : pointX(spec.riseX), pointZ(spec.riseZ), halfWidth(spec.riseHalfWidthMetres), height(spec.riseMetres),
          edge(std::max(spec.riseEdgeMetres, 1.0e-4f))
    {
        const float radians = spec.riseDegrees * 0.01745329252f;
        wayX = std::sin(radians);
        wayZ = std::cos(radians);
    }

    bool IsAny() const { return height > 0.0f; }

    // How far inside the rise's side a point lies, in metres, under 0 past it.
    float InsideAt(float x, float z) const { return halfWidth - std::fabs((x - pointX) * wayZ - (z - pointZ) * wayX); }

    float At(float x, float z) const { return HeightOf(InsideAt(x, z)); }

    // The mean over the square about a point, `side` a side, by sixteen
    // points: a detail sample stands for its square, and what a game keeps of
    // the ground on it is the mean over it.
    float MeanOver(float x, float z, float side) const
    {
        const float inside = InsideAt(x, z);
        const float reach = 0.375f * side * (std::fabs(wayX) + std::fabs(wayZ));
        if (inside <= -reach || inside >= edge + reach)
        {
            return HeightOf(inside);
        }
        float sum = 0.0f;
        for (int row = 0; row < 4; row++)
        {
            for (int column = 0; column < 4; column++)
            {
                sum += At(x + (static_cast<float>(column) - 1.5f) * 0.25f * side, z + (static_cast<float>(row) - 1.5f) * 0.25f * side);
            }
        }
        return sum / 16.0f;
    }

    // The same by the cubic B-spline over the sixteen fine samples round a
    // corner of theirs, `side` apart, which is what the fine window's corners
    // are smoothed by.
    float SplineAt(float x, float z, float side) const
    {
        const float inside = InsideAt(x, z);
        const float reach = 1.5f * side * (std::fabs(wayX) + std::fabs(wayZ));
        if (inside <= -reach || inside >= edge + reach)
        {
            return HeightOf(inside);
        }
        constexpr float kWeights[4] = {1.0f / 48.0f, 23.0f / 48.0f, 23.0f / 48.0f, 1.0f / 48.0f};
        float sum = 0.0f;
        for (int row = 0; row < 4; row++)
        {
            for (int column = 0; column < 4; column++)
            {
                sum += kWeights[row] * kWeights[column] *
                       At(x + (static_cast<float>(column) - 1.5f) * side, z + (static_cast<float>(row) - 1.5f) * side);
            }
        }
        return sum;
    }

    // What a sample that holds `metres` over the heightfield's lowest is
    // lifted by: the rise under it, `under`; and one that holds nothing by the
    // rise made narrower by how far apart its samples are, so that the bare
    // ground beside a bare rise does not climb toward it, and a slab laid on
    // the rise hides what lies under.
    float Lift(float x, float z, float under, float apart, float metres) const
    {
        const float held = HeldShare(metres);
        return (held >= 1.0f) ? under : held * under + (1.0f - held) * HeightOf(InsideAt(x, z) - apart);
    }

    // How much of a ground that holds `metres` is ground, 0 bare to 1.
    static float HeldShare(float metres)
    {
        const float share = std::clamp((metres - 0.002f) / 0.018f, 0.0f, 1.0f);
        return share * share * (3.0f - 2.0f * share);
    }

private:
    float HeightOf(float inside) const { return height * std::clamp(inside / edge, 0.0f, 1.0f); }

    float pointX;
    float pointZ;
    float wayX = 0.0f;
    float wayZ = 1.0f;
    float halfWidth;
    float height;
    float edge;
};
