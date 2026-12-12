#pragma once

// The numbers the scene is lit by, wherever it is lit: the raster object shader
// (SceneRenderer.cpp, which writes them as GLSL literals) and the path tracer's
// kernels (RayTracingServiceMacOS.mm, whose source is given these values as it
// is compiled). A change here is a change to both; the GLSL's literals must be
// changed with it, and raster's pictures diff to tell.
namespace LightingConstants
{
    // The fill a scene without an environment gets, in linear units: the
    // ambient that keeps a mid-grey entity where it read before the lighting
    // was linear (SceneRenderer.cpp, kDefaultAmbient).
    constexpr float DefaultAmbient = 0.12058f;
    // The sun's strength, so ambient and a sun head-on sum to one.
    constexpr float SunStrength = 1.0f - DefaultAmbient;
    // A dielectric's reflectance, which the sun's highlight is made of.
    constexpr float SpecularReflectance = 0.04f;
}
