#pragma once
#include "Contexts/Game/GameGizmos.h"
#include "Contexts/Game/SceneViewColors.h"
#include <cstddef>
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// What the editor draws over a game's world in the Scene view: the reference
// grid on the floor, the box around the selection, and the gizmo's axes or
// rings.
//
// It belongs to the editor rather than to the game, for the same reason the
// selection itself does: every project should show a selection the same way, and
// a game renderer that had to draw one would draw it its own way — a different
// colour, a different thickness, a different idea of what "selected" looks like.
// So GameHost owns one of these and draws it after the game's pass, from what
// the game reported through ReadBounds and ReadTransform.
//
// Everything but the grid is drawn in lines, WITHOUT depth testing: an overlay
// hidden behind the thing it is about is one the user has to orbit around to
// believe in. The grid is the exception because it is not ABOUT anything — it is
// the floor's ruler, and one drawn over a building would say the building was
// under the floor.
//
// MAIN THREAD ONLY, like every other GL call in this codebase. Resources are
// built on the first draw, when the context is certainly current, and released
// by Release() on the way out.
class EditorOverlay
{
public:
    // The floor's reference grid at y = 0, as far as the camera at `cameraEye`,
    // looking at `focusPoint`, can usefully see: lines every 1, 10, 100 and
    // 1000 metres, each level fading out as its cells shrink to a few pixels
    // and the next coarser one taking its place, the X axis red and the Z
    // axis blue, fading out with distance and at grazing angles, and gone
    // before `farPlane`, the one `viewProjection` clips at. Depth-tested
    // against what the game drew, so the world hides it, and pulled a small
    // share of its distance towards the camera, so a game's own ground at the
    // same height does not fight it. Writes no depth. Expects the viewport, the
    // scissor and the depth buffer GameHost::RenderActiveGame has already set,
    // and leaves them as it found them.
    void DrawGrid(const glm::mat4& viewProjection, const glm::vec3& cameraEye, const glm::vec3& focusPoint,
                  float farPlane, const SceneViewColors& colors);

    // Twelve edges around the given box, its half-extents along its own axes
    // and those axes turned by `rotation`. Expects the viewport, the scissor and
    // the depth buffer GameHost::RenderActiveGame has already set, and leaves
    // them as it found them.
    void DrawBox(const glm::mat4& viewProjection, const glm::vec3& center, const glm::vec3& halfExtents,
                 const glm::quat& rotation, const glm::vec4& color);

    // One segment between two world points, under the same contract.
    void DrawLine(const glm::mat4& viewProjection, const glm::vec3& from,
                  const glm::vec3& to, const glm::vec4& color);

    // A circle of `radius` about `center` in the plane square to the unit
    // `axis`, drawn as kRingSegments segments, under the same contract. The
    // rotate gizmo's handles.
    void DrawRing(const glm::mat4& viewProjection, const glm::vec3& center, const glm::vec3& axis,
                  float radius, const glm::vec4& color);

    // Point `index` of that circle, the same points DrawRing draws through, so
    // what is aimed at is exactly what is drawn.
    static constexpr int kRingSegments = 64;
    static glm::vec3 RingPoint(const glm::vec3& center, const glm::vec3& axis, float radius, int index);

    // A game's gizmos (sands-engine.md E53): `vertexCount` vertices, two a
    // line, each in its own colour, in one call. Unlike the outlines they are
    // drawn against the world's depth, pulled a share of their distance
    // towards `cameraEye` so a line laid on the ground is not lost in it:
    // whole where nothing stands in front of them and at `hiddenOpacity` of
    // their colour's alpha where something does, so a line behind a dune is
    // there but reads as behind it. Writes no depth. Under the contract of
    // the others.
    // Each line is drawn as a band its vertices' width in points across
    // (E59): `viewportPixels` is the target's size and `pixelsPerPoint` how
    // many of its pixels a window point is.
    void DrawGizmoLines(const glm::mat4& viewProjection, const glm::vec3& cameraEye, const GizmoVertex* vertices,
                        std::size_t vertexCount, float hiddenOpacity, const glm::vec2& viewportPixels,
                        float pixelsPerPoint);

    // Give the GL objects back. Called while the context is still current.
    void Release();

private:
    void EnsureResources();
    void BeginLines(const glm::mat4& viewProjection, const glm::vec4& color);
    void EndLines();

    bool resourcesReady = false;
    GLuint program = 0;
    // The grid: a quad of half-extent one in XZ, with the lines computed per
    // fragment from its world position.
    GLuint gridProgram = 0;
    GLuint gridVertexArray = 0;
    GLuint gridVertexBuffer = 0;
    GLint locationGridViewProjection = -1;
    GLint locationGridModel = -1;
    GLint locationGridCameraPosition = -1;
    GLint locationGridPull = -1;
    GLint locationGridFadeDistance = -1;
    GLint locationGridMinorColor = -1;
    GLint locationGridMajorColor = -1;
    GLint locationGridAxisXColor = -1;
    GLint locationGridAxisZColor = -1;
    GLuint boxVertexArray = 0;
    GLuint boxVertexBuffer = 0;
    GLuint boxIndexBuffer = 0;
    // Two points, rewritten per segment: a gizmo is six of them a frame, which
    // is not worth a buffer each.
    GLuint lineVertexArray = 0;
    GLuint lineVertexBuffer = 0;
    // A ring's points, rewritten per ring.
    GLuint ringVertexArray = 0;
    GLuint ringVertexBuffer = 0;
    GLint locationViewProjection = -1;
    GLint locationColor = -1;
    // A game's gizmos: a colour a vertex, the buffer orphaned and filled
    // again each frame they are drawn.
    GLuint gizmoProgram = 0;
    GLuint gizmoVertexArray = 0;
    GLuint gizmoVertexBuffer = 0;
    GLint locationGizmoViewProjection = -1;
    GLint locationGizmoCameraPosition = -1;
    GLint locationGizmoOpacity = -1;
    GLint locationGizmoViewportPixels = -1;
    GLint locationGizmoPixelsPerPoint = -1;
};
