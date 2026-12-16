#pragma once

// The GLSL the programs that draw dust share (SceneRendererPuffs.cpp and
// SceneRendererRibbons.cpp): what light reaches a point of it and how that
// light leaves for the picture, so a puff and a ribbon of one dust are one
// colour in any light. Without a #version line: splice after a program's own,
// as ToneCurveGlsl's are. SceneRenderer::UsePuffLight hands over what they
// read.
namespace PuffGlsl
{
    // The units they read: the sun's shadow (and its raw depth six on,
    // SunShadowMap's), the object program's; the frame's depth; the clouds'
    // pattern or volume (Sands E35, E51), for their shadows; a heightfield's
    // far shadow (TerrainShadow); the shade dust casts (DustShadow). Then the
    // air's tables, AerialPerspectiveGlsl's, and from OwnUnit on what is a
    // program's own.
    constexpr int ShadowUnit = 1;
    constexpr int DepthUnit = 2;
    constexpr int CloudUnit = 3;
    constexpr int TerrainShadowUnit = 4;
    constexpr int DustShadowUnit = 5;
    constexpr int OwnUnit = 12;

    // A fragment stage's uniforms and outputs, and DepthInMetres.
    const char* LightUniforms();

    // The vertex stage's DustCloudLight(place): what of the sun's light the
    // clouds leave there. After SceneRenderer::CloudGlsl; it declares
    // u_sunDirection, which the program then has.
    const char* CloudLight();

    // PuffLamps(place): the light of every lamp its cluster lists
    // (graphics-quality.md M5), by the square of the distance to its reach and
    // its cone, times the program's own LampSide(way), which it defines before
    // this; none where the GL has no clusters.
    const char* Lamps();

    // DustSeen(albedo, light, place): its light as the picture takes it,
    // through the distance's tint, the air and the haze, exposed. After
    // ToneCurveGlsl's and AerialPerspectiveGlsl's.
    const char* Seen();
}
