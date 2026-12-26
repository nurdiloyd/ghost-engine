#include "Contexts/Game/EditorOverlay.h"
#include "Contexts/Game/DepthRange.h"

#include "Infrastructure/GLProgram.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    const char* kOutlineVertexShader = R"(
#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 u_viewProjection;
void main()
{
    gl_Position = u_viewProjection * vec4(aPos, 1.0);
}
)";

    const char* kOutlineFragmentShader = R"(
#version 330 core
uniform vec4 u_color;
out vec4 FragColor;
void main()
{
    FragColor = u_color;
}
)";

    // A game's gizmos (sands-engine.md E53, E59): each line an instance, its
    // two ends and its width read from the pair of vertices the game wrote,
    // drawn as a band across the screen (four corners, a strip): both ends
    // projected, the band pushed out from the line's way on the screen by
    // half its width in pixels and a pixel more for its edge to fade in, and
    // out past each end by half its width, so lines that meet at a corner
    // close it. Each point is moved towards the eye by a share of its
    // distance before it is projected, so a line laid on the ground wins the
    // depth test against it near and far alike (a constant offset in depth
    // would be nothing near the camera and metres far off). An end behind the
    // near plane is brought to it along the line first, so the band follows
    // the part of the line the camera sees; a line wholly behind is drawn
    // nowhere.
    const char* kGizmoVertexShader = R"(
#version 330 core
layout(location = 0) in vec3 aFrom;
layout(location = 1) in vec3 aTo;
layout(location = 2) in vec4 aColor;
layout(location = 3) in float aWidthPoints;
uniform mat4 u_viewProjection;
uniform vec3 u_cameraPosition;
uniform float u_opacity;
uniform vec2 u_viewportPixels;
uniform float u_pixelsPerPoint;
out vec4 vColor;
noperspective out float vAcrossPixels;
flat out float vHalfWidthPixels;
void main()
{
    vec4 clipFrom = u_viewProjection * vec4(mix(aFrom, u_cameraPosition, 0.004), 1.0);
    vec4 clipTo = u_viewProjection * vec4(mix(aTo, u_cameraPosition, 0.004), 1.0);
    float nearFrom = clipFrom.z + clipFrom.w;
    float nearTo = clipTo.z + clipTo.w;
    vColor = vec4(aColor.rgb, aColor.a * u_opacity);
    vHalfWidthPixels = 0.0;
    vAcrossPixels = 0.0;
    if (nearFrom < 0.0 && nearTo < 0.0)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    if (nearFrom < 0.0)
    {
        clipFrom = mix(clipFrom, clipTo, nearFrom / (nearFrom - nearTo));
    }
    else if (nearTo < 0.0)
    {
        clipTo = mix(clipTo, clipFrom, nearTo / (nearTo - nearFrom));
    }
    vec2 halfViewport = 0.5 * u_viewportPixels;
    vec2 screenFrom = (clipFrom.xy / max(clipFrom.w, 1e-6)) * halfViewport;
    vec2 screenTo = (clipTo.xy / max(clipTo.w, 1e-6)) * halfViewport;
    vec2 along = screenTo - screenFrom;
    float alongLength = length(along);
    vec2 direction = (alongLength > 1e-4) ? along / alongLength : vec2(1.0, 0.0);
    vec2 across = vec2(-direction.y, direction.x);
    float halfWidth = 0.5 * max(aWidthPoints * u_pixelsPerPoint, 1.0);
    float reach = halfWidth + 1.0;
    bool isTo = gl_VertexID >= 2;
    float side = ((gl_VertexID & 1) == 0) ? -1.0 : 1.0;
    vec4 clip = isTo ? clipTo : clipFrom;
    vec2 offsetPixels = across * (side * reach) + direction * (isTo ? halfWidth : -halfWidth);
    clip.xy += (offsetPixels / halfViewport) * clip.w;
    gl_Position = clip;
    vAcrossPixels = side * reach;
    vHalfWidthPixels = halfWidth;
}
)";

    // How much of a pixel the band covers across it: whole inside its width,
    // fading over the pixel at its edges.
    const char* kGizmoFragmentShader = R"(
#version 330 core
in vec4 vColor;
noperspective in float vAcrossPixels;
flat in float vHalfWidthPixels;
out vec4 FragColor;
void main()
{
    float coverage = clamp(vHalfWidthPixels + 0.5 - abs(vAcrossPixels), 0.0, 1.0);
    if (coverage <= 0.0)
    {
        discard;
    }
    FragColor = vec4(vColor.rgb, vColor.a * coverage);
}
)";

    // A cube of half-extent one, so the model matrix is the box: the corners are
    // scaled by the half-extents and moved to the centre.
    const float kUnitCubeCorners[] = {
        -1.0f, -1.0f, -1.0f,
         1.0f, -1.0f, -1.0f,
         1.0f,  1.0f, -1.0f,
        -1.0f,  1.0f, -1.0f,
        -1.0f, -1.0f,  1.0f,
         1.0f, -1.0f,  1.0f,
         1.0f,  1.0f,  1.0f,
        -1.0f,  1.0f,  1.0f,
    };

    // The twelve edges: the near face, the far face, and the four struts.
    const unsigned int kCubeEdges[] = {
        0, 1, 1, 2, 2, 3, 3, 0,
        4, 5, 5, 6, 6, 7, 7, 4,
        0, 4, 1, 5, 2, 6, 3, 7,
    };

    // The grid. Both the lines and their fade are computed from the world
    // position of the quad, so one draw covers the whole visible floor and the
    // lines never get thicker as the camera zooms in.
    //
    // A game's ground at y = 0 lands on the same depths as the grid, give or
    // take rounding, and the two would take turns winning pixel by pixel. So
    // the grid is moved towards the eye by u_pull, a share of its distance, as
    // the gizmos' lines are: every line stays on its own pixels, and the grid
    // wins as if its whole plane stood that share of the eye's height above the
    // floor. A flat ground hides all of it or none. A polygon offset, which is
    // a step of depth, was centimetres here and nothing there, and another on
    // each of the quad's two triangles: a ground 2 cm up hid the grid in a
    // black patch with edges of its own.
    const char* kGridVertexShader = R"(
#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 u_viewProjection;
uniform mat4 u_model;
uniform vec3 u_cameraPosition;
uniform float u_pull;
out vec3 vWorldPosition;
void main()
{
    vWorldPosition = vec3(u_model * vec4(aPos, 1.0));
    gl_Position = u_viewProjection * vec4(mix(vWorldPosition, u_cameraPosition, u_pull), 1.0);
}
)";

    const char* kGridFragmentShader = R"(
#version 330 core
in vec3 vWorldPosition;
uniform vec3 u_cameraPosition;
uniform float u_fadeDistance;
uniform vec3 u_minorColor;
uniform vec3 u_majorColor;
uniform vec3 u_axisXColor;
uniform vec3 u_axisZColor;
out vec4 FragColor;

// How much of this pixel the nearest line of a grid of the given spacing covers.
// Dividing by the screen-space derivative is what keeps a line one pixel wide at
// any distance or zoom instead of turning into moire in the distance.
float LineCoverage(vec2 planePosition, float spacing)
{
    vec2 scaled = planePosition / spacing;
    vec2 pixelWidth = max(fwidth(scaled), vec2(1e-6));
    vec2 distanceToLine = abs(fract(scaled - 0.5) - 0.5) / pixelWidth;
    return 1.0 - min(min(distanceToLine.x, distanceToLine.y), 1.0);
}

float AxisCoverage(float distanceToAxis, float pixelWidth)
{
    return 1.0 - min(distanceToAxis / max(pixelWidth, 1e-6), 1.0);
}

// How much of a grid of the given spacing to show here, by how many pixels one
// of its cells spans. A one-pixel line every few pixels is no longer a ruler but
// a grey wash that crawls as the camera moves, so a level fades out as its cells
// shrink towards that, and the next coarser level is left to carry the floor.
// The most squashed screen direction decides, which is the one that turns to
// moire first at a grazing angle.
float LevelVisibility(vec2 pixelWidth, float spacing)
{
    float pixelsPerCell = spacing / max(max(pixelWidth.x, pixelWidth.y), 1e-6);
    return smoothstep(4.0, 12.0, pixelsPerCell);
}

void main()
{
    vec2 planePosition = vWorldPosition.xz;
    vec2 pixelWidth = fwidth(planePosition);

    // Lines every 1, 10, 100 and 1000 metres. A level is drawn heavy while the
    // one finer than it still shows, and becomes the light one as that fades,
    // so zooming out hands the floor from level to level instead of losing it.
    vec3 color = u_minorColor;
    float alpha = 0.0;
    float finerVisibility = 0.0;
    float spacing = 1.0;
    for (int level = 0; level < 4; ++level)
    {
        float visibility = LevelVisibility(pixelWidth, spacing);
        float coverage = LineCoverage(planePosition, spacing) * visibility;
        color = mix(color, mix(u_minorColor, u_majorColor, finerVisibility), coverage);
        alpha = max(alpha, coverage * mix(0.30, 0.55, finerVisibility));
        finerVisibility = visibility;
        spacing *= 10.0;
    }

    // The two world axes read as colored lines, as they do in every 3D editor:
    // red along X (where z is zero), blue along Z (where x is zero).
    float axisXCoverage = AxisCoverage(abs(planePosition.y), pixelWidth.y);
    float axisZCoverage = AxisCoverage(abs(planePosition.x), pixelWidth.x);

    color = mix(color, u_axisXColor, axisXCoverage);
    alpha = max(alpha, axisXCoverage * 0.85);

    color = mix(color, u_axisZColor, axisZCoverage);
    alpha = max(alpha, axisZCoverage * 0.85);

    // Fade out with distance so the grid reads as unbounded rather than ending
    // at the edge of the quad it is drawn on.
    float distanceFromCamera = length(planePosition - u_cameraPosition.xz);
    alpha *= 1.0 - smoothstep(u_fadeDistance * 0.35, u_fadeDistance, distanceFromCamera);

    // Near the horizon the view runs almost along the plane, where a whole
    // stretch of grid falls inside one pixel and turns into a shimmering band.
    // Fade it out over that last sliver of angle instead.
    vec3 viewDirection = normalize(vWorldPosition - u_cameraPosition);
    alpha *= smoothstep(0.0, 0.14, abs(viewDirection.y));

    if (alpha <= 0.002)
    {
        discard;
    }
    FragColor = vec4(color, alpha);
}
)";

    // Two triangles spanning [-1, 1] in XZ at y = 0; the model matrix sizes and
    // places them.
    const float kUnitFloorQuad[] = {
        -1.0f, 0.0f, -1.0f,
         1.0f, 0.0f, -1.0f,
         1.0f, 0.0f,  1.0f,
        -1.0f, 0.0f, -1.0f,
         1.0f, 0.0f,  1.0f,
        -1.0f, 0.0f,  1.0f,
    };

    // The height the grid rules: y = 0, where a native game lays its ground
    // and where an AI scene's floor entity has its top.
    constexpr float kGridHeight = 0.0f;

    // How far towards the eye the grid is pulled, as a share of its distance:
    // 2 cm of height seen from 10 m up, 2 mm from 1 m. Several times what the
    // GL's own depth rounds away at the far end of the grid (DepthRange.h, a
    // Mac's), too little to lift the grid through anything standing on the
    // floor, and half the gizmo lines' share, so a line laid on the floor is
    // in front of the grid.
    constexpr float kGridPull = 0.002f;

    // How much of the far plane the grid may reach before it has faded out.
    constexpr float kGridFarPlaneFraction = 0.95f;
}

void EditorOverlay::EnsureResources()
{
    if (resourcesReady)
    {
        return;
    }

    program = GLProgram::LinkProgram(kOutlineVertexShader, kOutlineFragmentShader, "editor overlay");
    locationViewProjection = glGetUniformLocation(program, "u_viewProjection");
    locationColor = glGetUniformLocation(program, "u_color");

    glGenVertexArrays(1, &boxVertexArray);
    glGenBuffers(1, &boxVertexBuffer);
    glGenBuffers(1, &boxIndexBuffer);

    glBindVertexArray(boxVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, boxVertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kUnitCubeCorners), kUnitCubeCorners, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, boxIndexBuffer);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(kCubeEdges), kCubeEdges, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    glGenVertexArrays(1, &lineVertexArray);
    glGenBuffers(1, &lineVertexBuffer);
    glBindVertexArray(lineVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, lineVertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 6, nullptr, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    glGenVertexArrays(1, &ringVertexArray);
    glGenBuffers(1, &ringVertexBuffer);
    glBindVertexArray(ringVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, ringVertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 3 * kRingSegments, nullptr, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    gridProgram = GLProgram::LinkProgram(kGridVertexShader, kGridFragmentShader, "editor grid");
    locationGridViewProjection = glGetUniformLocation(gridProgram, "u_viewProjection");
    locationGridModel = glGetUniformLocation(gridProgram, "u_model");
    locationGridCameraPosition = glGetUniformLocation(gridProgram, "u_cameraPosition");
    locationGridPull = glGetUniformLocation(gridProgram, "u_pull");
    locationGridFadeDistance = glGetUniformLocation(gridProgram, "u_fadeDistance");
    locationGridMinorColor = glGetUniformLocation(gridProgram, "u_minorColor");
    locationGridMajorColor = glGetUniformLocation(gridProgram, "u_majorColor");
    locationGridAxisXColor = glGetUniformLocation(gridProgram, "u_axisXColor");
    locationGridAxisZColor = glGetUniformLocation(gridProgram, "u_axisZColor");

    glGenVertexArrays(1, &gridVertexArray);
    glGenBuffers(1, &gridVertexBuffer);
    glBindVertexArray(gridVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, gridVertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kUnitFloorQuad), kUnitFloorQuad, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    gizmoProgram = GLProgram::LinkProgram(kGizmoVertexShader, kGizmoFragmentShader, "game gizmos");
    locationGizmoViewProjection = glGetUniformLocation(gizmoProgram, "u_viewProjection");
    locationGizmoCameraPosition = glGetUniformLocation(gizmoProgram, "u_cameraPosition");
    locationGizmoOpacity = glGetUniformLocation(gizmoProgram, "u_opacity");
    locationGizmoViewportPixels = glGetUniformLocation(gizmoProgram, "u_viewportPixels");
    locationGizmoPixelsPerPoint = glGetUniformLocation(gizmoProgram, "u_pixelsPerPoint");

    // A line is an instance: its pair of vertices one step of the buffer,
    // the first end's place, colour and width and the second's place read
    // from it, and the band's four corners from gl_VertexID.
    glGenVertexArrays(1, &gizmoVertexArray);
    glGenBuffers(1, &gizmoVertexBuffer);
    glBindVertexArray(gizmoVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, gizmoVertexBuffer);
    const GLsizei lineStride = static_cast<GLsizei>(2 * sizeof(GizmoVertex));
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, lineStride, (void*)offsetof(GizmoVertex, x));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, lineStride,
                          (void*)(sizeof(GizmoVertex) + offsetof(GizmoVertex, x)));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, lineStride, (void*)offsetof(GizmoVertex, color));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, lineStride, (void*)offsetof(GizmoVertex, widthPoints));
    for (GLuint attribute = 0; attribute < 4; attribute++)
    {
        glEnableVertexAttribArray(attribute);
        glVertexAttribDivisor(attribute, 1);
    }
    glBindVertexArray(0);

    resourcesReady = true;
}

void EditorOverlay::BeginLines(const glm::mat4& viewProjection, const glm::vec4& color)
{
    glUseProgram(program);
    glUniformMatrix4fv(locationViewProjection, 1, GL_FALSE, &viewProjection[0][0]);
    glUniform4fv(locationColor, 1, &color[0]);

    // Through whatever is in front of it. An overlay hidden behind the thing it
    // is about is one the user has to orbit around to believe in, and lines this
    // thin read as an annotation rather than as another object in the scene.
    glDisable(GL_DEPTH_TEST);
}

void EditorOverlay::EndLines()
{
    glBindVertexArray(0);

    // Back to the state the pass was handed.
    glEnable(GL_DEPTH_TEST);
    glUseProgram(0);
}

void EditorOverlay::DrawGrid(const glm::mat4& viewProjection, const glm::vec3& cameraEye,
                             const glm::vec3& focusPoint, float farPlane, const SceneViewColors& colors)
{
    EnsureResources();

    // How far out the lines survive. Tied to how far the camera is from its
    // focus point, so zooming out keeps showing grid rather than emptiness, but
    // faded out before the far plane: a fragment's distance from the eye is never
    // less than its depth, so a grid gone by then is never cut off by the clip
    // in a hard line across the view.
    float fadeDistance = std::max(glm::length(cameraEye - focusPoint) * 4.0f, 20.0f);
    fadeDistance = std::min(fadeDistance, farPlane * kGridFarPlaneFraction);

    // Centred under the camera and large enough to reach past the fade, so the
    // quad's own edge is always outside what is drawn.
    glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(cameraEye.x, kGridHeight, cameraEye.z));
    model = glm::scale(model, glm::vec3(fadeDistance * 1.5f, 1.0f, fadeDistance * 1.5f));

    glUseProgram(gridProgram);
    glUniformMatrix4fv(locationGridViewProjection, 1, GL_FALSE, &viewProjection[0][0]);
    glUniformMatrix4fv(locationGridModel, 1, GL_FALSE, &model[0][0]);
    glUniform3fv(locationGridCameraPosition, 1, &cameraEye[0]);
    glUniform1f(locationGridPull, kGridPull);
    glUniform1f(locationGridFadeDistance, fadeDistance);
    glUniform3f(locationGridMinorColor, colors.gridMinor.r, colors.gridMinor.g, colors.gridMinor.b);
    glUniform3f(locationGridMajorColor, colors.gridMajor.r, colors.gridMajor.g, colors.gridMajor.b);
    glUniform3f(locationGridAxisXColor, colors.axisX.r, colors.axisX.g, colors.axisX.b);
    glUniform3f(locationGridAxisZColor, colors.axisZ.r, colors.axisZ.g, colors.axisZ.b);

    // Depth-tested so the world hides it, but not depth-written: it is a
    // reference, not something the rest of the overlay should be hidden by.
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);

    glBindVertexArray(gridVertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);

    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

void EditorOverlay::DrawBox(const glm::mat4& viewProjection, const glm::vec3& center, const glm::vec3& halfExtents,
                            const glm::quat& rotation, const glm::vec4& color)
{
    EnsureResources();

    // Built the way SceneRenderer builds an entity's model — translate, turn,
    // scale — so the outline is turned about the same centre as what it is of.
    // Not padded: the lines lie on the box itself, so a selected cube's outline
    // is its own edges and a collider's is exactly what the physics tests.
    glm::mat4 model = glm::translate(glm::mat4(1.0f), center);
    model = model * glm::mat4_cast(rotation);
    model = glm::scale(model, halfExtents);

    BeginLines(viewProjection * model, color);
    glBindVertexArray(boxVertexArray);
    glDrawElements(GL_LINES, sizeof(kCubeEdges) / sizeof(kCubeEdges[0]), GL_UNSIGNED_INT, nullptr);
    EndLines();
}

void EditorOverlay::DrawLine(const glm::mat4& viewProjection, const glm::vec3& from,
                             const glm::vec3& to, const glm::vec4& color)
{
    EnsureResources();

    const float points[6] = {from.x, from.y, from.z, to.x, to.y, to.z};

    // The points are already in world space, so the matrix goes in as it came.
    BeginLines(viewProjection, color);
    glBindVertexArray(lineVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, lineVertexBuffer);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(points), points);
    glDrawArrays(GL_LINES, 0, 2);
    EndLines();
}

void EditorOverlay::DrawGizmoLines(const glm::mat4& viewProjection, const glm::vec3& cameraEye,
                                   const GizmoVertex* vertices, std::size_t vertexCount, float hiddenOpacity,
                                   const glm::vec2& viewportPixels, float pixelsPerPoint)
{
    if (vertexCount < 2)
    {
        return;
    }
    EnsureResources();

    glBindVertexArray(gizmoVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, gizmoVertexBuffer);
    // Orphaned and filled again: last frame's may still be read by the GPU.
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertexCount * sizeof(GizmoVertex)), nullptr,
                 GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(vertexCount * sizeof(GizmoVertex)), vertices);

    glUseProgram(gizmoProgram);
    glUniformMatrix4fv(locationGizmoViewProjection, 1, GL_FALSE, &viewProjection[0][0]);
    glUniform3fv(locationGizmoCameraPosition, 1, &cameraEye[0]);
    glUniform2f(locationGizmoViewportPixels, std::max(viewportPixels.x, 1.0f), std::max(viewportPixels.y, 1.0f));
    glUniform1f(locationGizmoPixelsPerPoint, std::max(pixelsPerPoint, 0.01f));

    GLint depthFunctionBefore = GL_LESS;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunctionBefore);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    // What stands behind the world first, faint, then what is in front of
    // it, whole: a line is drawn once in each pixel, by one pass or the other.
    const GLsizei lines = static_cast<GLsizei>(vertexCount / 2);
    glDepthFunc(DepthRange::Farther());
    glUniform1f(locationGizmoOpacity, hiddenOpacity);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, lines);
    glDepthFunc(DepthRange::NearerOrEqual());
    glUniform1f(locationGizmoOpacity, 1.0f);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, lines);

    // Back to the state the pass was handed.
    glDepthFunc(static_cast<GLenum>(depthFunctionBefore));
    glDepthMask(GL_TRUE);
    glBindVertexArray(0);
    glUseProgram(0);
}

glm::vec3 EditorOverlay::RingPoint(const glm::vec3& center, const glm::vec3& axis, float radius, int index)
{
    // Two directions square to the axis and to each other span the ring's
    // plane. Any pair will do; this one is fixed so the points never move.
    glm::vec3 helper = (std::abs(axis.y) < 0.9f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 first = glm::normalize(glm::cross(axis, helper));
    glm::vec3 second = glm::cross(axis, first);

    float angle = (2.0f * 3.14159265358979f * (float)index) / (float)kRingSegments;
    return center + (first * std::cos(angle) + second * std::sin(angle)) * radius;
}

void EditorOverlay::DrawRing(const glm::mat4& viewProjection, const glm::vec3& center, const glm::vec3& axis,
                             float radius, const glm::vec4& color)
{
    EnsureResources();

    float points[3 * kRingSegments];
    for (int index = 0; index < kRingSegments; ++index)
    {
        glm::vec3 point = RingPoint(center, axis, radius, index);
        points[3 * index] = point.x;
        points[3 * index + 1] = point.y;
        points[3 * index + 2] = point.z;
    }

    BeginLines(viewProjection, color);
    glBindVertexArray(ringVertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, ringVertexBuffer);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(points), points);
    glDrawArrays(GL_LINE_LOOP, 0, kRingSegments);
    EndLines();
}

void EditorOverlay::Release()
{
    if (!resourcesReady)
    {
        return;
    }

    glDeleteBuffers(1, &gizmoVertexBuffer);
    glDeleteVertexArrays(1, &gizmoVertexArray);
    GLProgram::ReleaseProgram(gizmoProgram);
    gizmoVertexBuffer = 0;
    gizmoVertexArray = 0;
    gizmoProgram = 0;
    locationGizmoViewProjection = -1;
    locationGizmoCameraPosition = -1;
    locationGizmoOpacity = -1;
    locationGizmoViewportPixels = -1;
    locationGizmoPixelsPerPoint = -1;

    glDeleteBuffers(1, &gridVertexBuffer);
    glDeleteVertexArrays(1, &gridVertexArray);
    GLProgram::ReleaseProgram(gridProgram);
    glDeleteBuffers(1, &ringVertexBuffer);
    glDeleteVertexArrays(1, &ringVertexArray);
    glDeleteBuffers(1, &lineVertexBuffer);
    glDeleteVertexArrays(1, &lineVertexArray);
    glDeleteBuffers(1, &boxIndexBuffer);
    glDeleteBuffers(1, &boxVertexBuffer);
    glDeleteVertexArrays(1, &boxVertexArray);
    GLProgram::ReleaseProgram(program);

    gridVertexBuffer = 0;
    gridVertexArray = 0;
    gridProgram = 0;
    locationGridViewProjection = -1;
    locationGridModel = -1;
    locationGridCameraPosition = -1;
    locationGridPull = -1;
    locationGridFadeDistance = -1;
    locationGridMinorColor = -1;
    locationGridMajorColor = -1;
    locationGridAxisXColor = -1;
    locationGridAxisZColor = -1;
    ringVertexBuffer = 0;
    ringVertexArray = 0;
    lineVertexBuffer = 0;
    lineVertexArray = 0;
    boxIndexBuffer = 0;
    boxVertexBuffer = 0;
    boxVertexArray = 0;
    program = 0;
    locationViewProjection = -1;
    locationColor = -1;
    resourcesReady = false;
}
