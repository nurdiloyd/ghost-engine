#pragma once
#include <string>
#include <vector>

// How much light the path tracer's GGX lobe sends back, of all that arrives,
// for a mirror of reflectance 1 (photoreal.md M3a): its directional albedo E,
// by the cosine of the angle it is seen at and its roughness. One bounce off
// the microfacets is all a microfacet BRDF counts, so a rough lobe returns
// less than all of it and a rough metal reads darker than it is; Turquin's
// compensation ("Practical multiple scattering compensation for microfacet
// models", 2019) gives that back by scaling the lobe by 1 + F0 (1 / E - 1).
//
// The table is the kernel's own lobe integrated (RayTracingServiceMacOS.mm:
// LobeWidth, SmithMasking, SampleVisibleNormal, repeated here), made once on
// the CPU when the kernel is compiled and handed to it as a constant array.
namespace SpecularAlbedo
{
    constexpr int Size = 32;

    // Row by row from roughness 0 to 1, each from a cosine of 0 to 1, Size
    // steps of each, both ends included.
    std::vector<float> Table();

    // The table as MSL: a constant array, kSpecularAlbedo, and its size.
    std::string KernelSource();
}
