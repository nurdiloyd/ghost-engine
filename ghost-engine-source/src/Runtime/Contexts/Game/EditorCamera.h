#pragma once

#include <glm/glm.hpp>

// The Scene view's navigable camera: a turntable that orbits a focus point, the
// way every 3D editor moves (Blender, Unity). Dragging orbits, dragging with a
// modifier pans the focus point sideways, and the wheel dollies in and out
// towards whatever is under the pointer.
//
// The Game view deliberately does NOT use this. It keeps the fixed framing in
// WorldConstants, so what the player sees never depends on where the editor
// camera happened to be left.
class EditorCamera
{
public:
    EditorCamera();

    // Mouse deltas arrive in window points. Converting them to degrees and world
    // units lives here, so callers only ever forward raw pointer movement.
    //
    // An orbit snaps: a view whose yaw comes within a few degrees of a quarter
    // turn, or whose pitch comes within a few of level or of straight down or
    // up, is held exactly there, each angle on its own, until the drag carries
    // the hand out of reach of it again. How few follows the distance: the
    // further out, the fewer, since a degree carries the eye further there.
    // The view eases onto the line and off it over twice as many degrees
    // again, rather than jumping. So the view snaps whenever its shadow
    // on a plane of the axes lies along X, Y or Z, and onto the axis itself
    // when both do. The hand's own angles are kept apart from the
    // ones shown, from BeginOrbit on, so the snap is a detent and not a trap.
    void BeginOrbit();
    void Orbit(float horizontalPoints, float verticalPoints);
    void Pan(float horizontalPoints, float verticalPoints, float viewportHeightPoints);
    // Towards the point under the pointer, given as the direction of the ray from
    // the eye through it: that point stays where it is on screen and everything
    // else closes in on it (or opens out from it), the way Blender's "zoom to
    // mouse position" and Unity's Scene view zoom.
    void Dolly(float wheelSteps, const glm::vec3& pointerRayDirection);

    // Back to the standard angles, looking at the given point from far enough to
    // hold a sphere of that radius. Called when a project opens, which is the
    // only moment anything knows how big what it is about to show is.
    void Reset(const glm::vec3& focusPoint, float radius);

    // Look at the given point from far enough to hold a sphere of that radius,
    // keeping the angles it is looked at from: the editor's Frame Selected (F),
    // which brings the thing into view without turning the user around.
    void Frame(const glm::vec3& focusPoint, float radius);

    // Exactly here: looking at the focus point from these angles and this far
    // back, held to the range the camera can be in (the pitch no further than
    // straight up or down, the distance between the wheel's ends). For a shot
    // that has to be taken again from the same place.
    void Place(const glm::vec3& focusPoint, float yawDegrees, float pitchDegrees, float distance);

    // Look at the world's origin, (0, 0, 0), from the same angles and distance:
    // the camera slides there without turning or zooming.
    void FocusWorldOrigin();

    // The six views along the world's axes, named for the side they are seen
    // from, as Blender's numpad and Unity's view gizmo give them: the same focus
    // point and distance, turned to look at it from above (down -Y, -Z up on
    // screen), below, the front (from +Z, down -Z), the back, the right (from
    // +X) or the left. Like a snap, they hold exactly until the next drag.
    void LookTopView();
    void LookBottomView();
    void LookFrontView();
    void LookBackView();
    void LookRightView();
    void LookLeftView();

    // How close in it is, as a percentage of the distance Reset framed the
    // opened project from: 100 is that shot, 200 twice as close, 50 twice as
    // far. Set from the same focus point and angles, held to the wheel's range,
    // so the percentage it ends at may be short of the one asked for.
    void SetZoom(float percentage);
    float ZoomPercentage() const;

    glm::vec3 EyePosition() const;
    glm::vec3 FocusPoint() const { return focusPoint; }
    float Distance() const { return distance; }
    // The turntable's angles: about the vertical, and above the horizon.
    float YawDegrees() const { return yawDegrees; }
    float PitchDegrees() const { return pitchDegrees; }

    // Which way is up on screen. The world's up, except when the view is
    // snapped onto Y and looks straight down or up it, where the world's up is
    // the direction of view and the turntable's yaw says which way is up instead.
    glm::vec3 UpDirection() const;

    // The clip planes to look through it with, which move out as it does.
    float NearPlane() const;
    float FarPlane() const;

private:
    // Unit vector pointing from the focus point towards the eye.
    glm::vec3 OrbitDirection() const;

    glm::vec3 focusPoint;
    float yawDegrees;
    float pitchDegrees;
    float distance;
    // What Reset framed the project from: 100 % zoom.
    float openingDistance;

    // Where the drag has carried the angles, before the snap: what the shown
    // angles are snapped from, so leaving an axis takes as much drag as
    // reaching it did.
    float orbitYawDegrees;
    float orbitPitchDegrees;
};
