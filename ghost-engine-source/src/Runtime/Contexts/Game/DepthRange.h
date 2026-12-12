#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

// How the game's picture keeps its depth (graphics-quality.md M2): reversed,
// where the GL has glClipControl (4.5 core, Windows), the near plane at 1 and
// the far at 0 in the target's 32-bit float depth, so a float's finer steps
// near 0 fall where a perspective's coarsest ones were, far away; at 1 km a
// depth step was some 60 cm and is now some 0.1 mm. Elsewhere, and with
// set_raster_debug's reversedDepth off, the GL's own: near at 0, far at 1.
//
// The picture is drawn reversed between GameRenderTarget::Begin and Present;
// a pass with a projection of its own (the sun's cascades, the sky cube)
// draws with the GL's own and puts the picture's back. Every shader that
// reads the picture's depth turns it to a distance or a point through
// u_depthScale and u_depthEmpty (SetUniforms):
//
//     ndc z    = depth * u_depthScale + 1.0 - u_depthScale
//     metres   = projection[3][2] / (ndc z + projection[2][2])
//     nothing  = (depth - u_depthEmpty) * (u_depthEmpty * 2.0 - 1.0) >= 0.0
//
// MAIN THREAD ONLY, as every GL call.
namespace DepthRange
{
    // Whether the picture's depth is reversed this frame.
    bool IsReversed();

    // The picture's projection: glm::perspective's, or its reversed twin with
    // depth 0 to 1 when IsReversed.
    glm::mat4 Perspective(float verticalFov, float aspect, float nearPlane, float farPlane);

    // The picture's way set: its clip range, the depth test that keeps the
    // nearer and the depth a clear writes. Begin calls it.
    void UsePicture();
    // The GL's own way set again: for a pass with a projection of its own,
    // and once the picture is presented.
    void UseStandard();

    // The comparisons as the picture's depth wants them: what keeps the
    // nearer (GL_LESS or GL_GREATER), the nearer or equal, the farther, and
    // the farther or equal.
    GLenum Nearer();
    GLenum NearerOrEqual();
    GLenum Farther();
    GLenum FartherOrEqual();
    // The sign glPolygonOffset's arguments take to push toward the camera's
    // side as they did: 1, or -1 when reversed.
    float OffsetSign();

    // The depth a cleared pixel has: 1, or 0 when reversed.
    float EmptyDepth();
    // u_depthScale and u_depthEmpty set on the program in use.
    void SetUniforms(GLuint program);
}
