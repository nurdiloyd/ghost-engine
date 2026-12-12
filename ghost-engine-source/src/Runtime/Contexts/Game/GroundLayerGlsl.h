#pragma once
#include "Contexts/Game/GroundLayer.h"

#include <glad/glad.h>

#include <string>

// A ground layer's grid in GLSL (GroundLayer.h, sands-engine.md E3): which
// chunk is Full, Bare or in which slot, the slots' texels and every chunk's
// coverage, read a texel at a time; and its edge read round off them (E57):
// the smooth cover between sixteen texels, what the layer is cut by, and the
// height a heightfield's ground is drawn at under that edge. Shared by the
// object program (SceneRenderer), whose fragments lie the layer on a mesh
// and whose heightfield's points are drawn to its round edge, and by the
// sun's depth program (SunShadowMap), which casts that ground, so the shadow
// is of the very ground that is drawn. Without a #version line.
// HeightfieldGlsl::Source() begins with it, since a heightfield's points
// read it: a stage that splices that in has this, and declares none of it
// again.
namespace GroundLayerGlsl
{
    // The units the grid's three textures are read from, in every program:
    // clear of the object program's own and of a heightfield's
    // (HeightfieldGlsl).
    constexpr int ChunkUnit = 13;
    constexpr int TexelUnit = 14;
    constexpr int CoverageUnit = 6;

    std::string GridSource();

    // The grid's uniforms in a program that draws a heightfield's ground
    // under a layer and nothing else of the layer: the sun's depth program.
    // The object program finds them among its own (SceneRenderer's
    // GroundLayerLocations).
    struct GridLocations
    {
        GLint hasLayer = -1;
        GLint chunks = -1;
        GLint texels = -1;
        GLint coverage = -1;
        GLint origin = -1;
        GLint texelMetres = -1;
        GLint texelsPerChunk = -1;
        GLint chunkCount = -1;
        GLint depth = -1;
        GLint beyond = -1;
        GLint sidesFrom = -1;
        GLint lipMetres = -1;
        GLint lipReach = -1;

        void Find(GLuint program);
        // Once, with the program current: its samplers on their units, and
        // no layer.
        void Prepare() const;
        // The current program draws under this layer, whose three textures
        // the caller has bound on the units above; Stop draws under none.
        void Use(const GroundLayerSpec& spec) const;
        void Stop() const;
    };
}
