#pragma once
#include <string>

// The aerial perspective in GLSL (photoreal.md M6a): what the air between the
// camera and a point does to the light that leaves the point, read from the
// atmosphere's two tables (Atmosphere::AerialScatteringTexels and
// AerialExtinctionTexels) — shared by the object shader (SceneRenderer), which
// applies it to every lit surface, and the path tracer's composite, which
// applies it to the traced picture at the depth raster drew, so a building in
// the distance carries the same haze either way. Without a #version line:
// splice it into a fragment stage after its own, as ToneCurveGlsl is.
//
// AerialPerspective(light, worldPosition, camera) is the light times the
// transmittance plus the light scattered in, in the light's own units:
// u_aerialRadianceScale is what a candela per square metre is in them (1 for
// raster, the tracer's radianceScale for a traced picture). With
// u_hasAerialPerspective 0 it is the light as it was, to the bit.
namespace AerialPerspectiveGlsl
{
    std::string Source();

    // The units the two tables are read from, clear of every other program's.
    constexpr int ScatteringUnit = 10;
    constexpr int ExtinctionUnit = 11;
}
