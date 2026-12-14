#include "Contexts/Game/EditorCamera.h"
#include "Contexts/Game/WorldConstants.h"

#include <algorithm>
#include <cmath>

namespace
{
    // Degrees of rotation per point of pointer movement. Tuned so a drag across
    // a panel-width of screen turns the stage roughly half a revolution.
    constexpr float OrbitDegreesPerPoint = 0.45f;

    // Looking straight down the pole makes the up vector ambiguous and the view
    // flip, so a drag stops the pitch just short of vertical. Only the snap onto
    // Y goes the rest of the way, and UpDirection answers for it there.
    constexpr float MaximumPitchDegrees = 88.0f;
    constexpr float VerticalPitchDegrees = 90.0f;

    // How close an orbit has to come to a quarter turn, to level or to vertical
    // to be snapped onto it, as how far the eye may stand off that line through
    // the focus point, in world units. So the snap's angle narrows as the camera
    // backs away, where a degree carries the eye further, and widens as it
    // closes in: 5 degrees about 11 units out.
    constexpr float AxisSnapWorldUnits = 1.0f;
    // Not so narrow that a drag, which stops the pitch at MaximumPitchDegrees,
    // could never reach the snap onto Y, nor so wide up close that the view
    // is pulled further than it can be told it meant to go.
    constexpr float MinimumAxisSnapDegrees = VerticalPitchDegrees - MaximumPitchDegrees;
    constexpr float MaximumAxisSnapDegrees = 10.0f;
    constexpr float QuarterTurnDegrees = 90.0f;

    // One wheel step changes the distance by this factor, which keeps zooming
    // proportional: a step feels the same whether you are close in or far out.
    constexpr float DollyFactorPerStep = 0.88f;

    // Close enough for a thing in the hand, a spoon, to fill the view.
    constexpr float MinimumDistance = 0.1f;
    constexpr float MaximumDistance = 2000.0f;

    // The clip planes follow the distance, so zooming out never cuts the world
    // off at a fixed range: the far plane stays this many distances out, and
    // the near one this fraction of the distance in, which keeps the ratio of
    // the two, and with it the depth buffer's precision, the same at any zoom.
    // Neither comes closer than the Game view's planes, but for the near one
    // within a metre, which comes in with the distance, or it would cut what
    // the camera is put close to.
    constexpr float FarPlanePerDistance = 10.0f;
    constexpr float NearPlanePerDistance = 0.001f;

    // The Game view's fixed direction (SceneRenderer), expressed as the turntable
    // angles this camera starts at so both views open on the same shot.
    constexpr float DefaultYawDegrees = 17.7f;
    constexpr float DefaultPitchDegrees = 21.8f;
    // How far back the standard angles sit from what they frame, as a multiple
    // of its radius. 3.5 is what the AI scene's 4 m stage was shown from before
    // the distance was derived from anything.
    constexpr float DistancePerRadius = 3.5f;

    constexpr float DegreesToRadians = 3.14159265358979323846f / 180.0f;

    // How far the shown angle stands off a snap line, for how far the hand's
    // does. Within snapDegrees it is held on the line; past three times that it
    // is the hand's own; between, it eases from one to the other along a cubic
    // that leaves the line flat and meets the hand's angle at the hand's pace.
    // So the view slows onto the line and gathers speed off it again, and
    // never jumps on the way in or out. Easing over twice the hold keeps the
    // catching up to at most about twice the hand's speed (its slope is
    // t (7 - 6 t) at t of the way, which peaks at 49/24 and is never negative,
    // so the view never turns back against the hand either).
    constexpr float EaseDegreesPerSnapDegree = 2.0f;

    float EasedOffsetFromSnap(float handOffsetDegrees, float snapDegrees)
    {
        float handDistance = std::fabs(handOffsetDegrees);
        if (handDistance <= snapDegrees)
        {
            return 0.0f;
        }

        float easeDegrees = snapDegrees * EaseDegreesPerSnapDegree;
        float releaseDegrees = snapDegrees + easeDegrees;
        if (handDistance >= releaseDegrees)
        {
            return handOffsetDegrees;
        }

        // Hermite, from (snap, 0) with slope 0 to (release, release) with slope 1.
        float progress = (handDistance - snapDegrees) / easeDegrees;
        float progressSquared = progress * progress;
        float progressCubed = progressSquared * progress;
        float shownDistance = ((3.0f * progressSquared) - (2.0f * progressCubed)) * releaseDegrees +
                              (progressCubed - progressSquared) * easeDegrees;
        return std::copysign(shownDistance, handOffsetDegrees);
    }

    // The other way: where the hand stands off a snap line for the shown angle
    // to stand where it does. One shown angle comes from one hand angle,
    // except on the line, where the hand is put on it too, so leaving takes the
    // whole hold. The ease climbs without turning back, so halving finds it.
    float HandOffsetForShown(float shownOffsetDegrees, float snapDegrees)
    {
        float shownDistance = std::fabs(shownOffsetDegrees);
        float releaseDegrees = snapDegrees * (1.0f + EaseDegreesPerSnapDegree);
        if (shownDistance == 0.0f || shownDistance >= releaseDegrees)
        {
            return shownOffsetDegrees;
        }

        const int halvings = 24;
        float nearHand = snapDegrees;
        float farHand = releaseDegrees;
        for (int halving = 0; halving < halvings; halving++)
        {
            float middleHand = (nearHand + farHand) * 0.5f;
            if (EasedOffsetFromSnap(middleHand, snapDegrees) < shownDistance)
            {
                nearHand = middleHand;
            }
            else
            {
                farHand = middleHand;
            }
        }
        return std::copysign(farHand, shownOffsetDegrees);
    }

    // How far off a snap line the hand holds, at this distance from the focus.
    float SnapDegreesAt(float distance)
    {
        float snapDegrees = std::atan(AxisSnapWorldUnits / distance) / DegreesToRadians;
        return std::clamp(snapDegrees, MinimumAxisSnapDegrees, MaximumAxisSnapDegrees);
    }

    // 180 and -180 are the same view, so the nearest quarter needs no wrapping.
    float NearestQuarterDegrees(float yawDegrees)
    {
        return std::round(yawDegrees / QuarterTurnDegrees) * QuarterTurnDegrees;
    }

    // Straight down or up Y, or level: whichever is nearer.
    float NearestLevelDegrees(float pitchDegrees)
    {
        if (std::fabs(pitchDegrees) > VerticalPitchDegrees * 0.5f)
        {
            return std::copysign(VerticalPitchDegrees, pitchDegrees);
        }
        return 0.0f;
    }
}

EditorCamera::EditorCamera()
{
    Reset(glm::vec3(0.0f, World::CameraFrameCenterY, 0.0f), World::CameraFrameRadius);
}

void EditorCamera::Reset(const glm::vec3& newFocusPoint, float radius)
{
    focusPoint = newFocusPoint;
    yawDegrees = DefaultYawDegrees;
    pitchDegrees = DefaultPitchDegrees;
    orbitYawDegrees = yawDegrees;
    orbitPitchDegrees = pitchDegrees;
    distance = std::max(radius, 0.1f) * DistancePerRadius;
    openingDistance = std::clamp(distance, MinimumDistance, MaximumDistance);
}

void EditorCamera::Frame(const glm::vec3& newFocusPoint, float radius)
{
    focusPoint = newFocusPoint;
    // Within the range the wheel moves in, so the first dolly after framing a
    // pebble or a mountain does not jump to the nearest end of it.
    distance = std::clamp(std::max(radius, 0.1f) * DistancePerRadius, MinimumDistance, MaximumDistance);
}

void EditorCamera::Place(const glm::vec3& newFocusPoint, float newYawDegrees, float newPitchDegrees,
                         float newDistance)
{
    focusPoint = newFocusPoint;
    yawDegrees = newYawDegrees;
    pitchDegrees = std::clamp(newPitchDegrees, -VerticalPitchDegrees, VerticalPitchDegrees);
    orbitYawDegrees = yawDegrees;
    orbitPitchDegrees = pitchDegrees;
    distance = std::clamp(newDistance, MinimumDistance, MaximumDistance);
}

void EditorCamera::FocusWorldOrigin()
{
    focusPoint = glm::vec3(0.0f);
}

void EditorCamera::LookTopView()
{
    Place(focusPoint, 0.0f, VerticalPitchDegrees, distance);
}

void EditorCamera::LookBottomView()
{
    Place(focusPoint, 0.0f, -VerticalPitchDegrees, distance);
}

void EditorCamera::LookFrontView()
{
    Place(focusPoint, 0.0f, 0.0f, distance);
}

void EditorCamera::LookBackView()
{
    Place(focusPoint, 2.0f * QuarterTurnDegrees, 0.0f, distance);
}

void EditorCamera::LookRightView()
{
    Place(focusPoint, QuarterTurnDegrees, 0.0f, distance);
}

void EditorCamera::LookLeftView()
{
    Place(focusPoint, -QuarterTurnDegrees, 0.0f, distance);
}

void EditorCamera::SetZoom(float percentage)
{
    if (percentage <= 0.0f)
    {
        return;
    }
    distance = std::clamp(openingDistance * 100.0f / percentage, MinimumDistance, MaximumDistance);
}

float EditorCamera::ZoomPercentage() const
{
    return openingDistance * 100.0f / distance;
}

glm::vec3 EditorCamera::OrbitDirection() const
{
    float yawRadians = yawDegrees * DegreesToRadians;
    float pitchRadians = pitchDegrees * DegreesToRadians;
    float horizontalLength = std::cos(pitchRadians);
    return glm::vec3(horizontalLength * std::sin(yawRadians),
                     std::sin(pitchRadians),
                     horizontalLength * std::cos(yawRadians));
}

glm::vec3 EditorCamera::UpDirection() const
{
    // Exactly the world's up wherever a drag can take the pitch, so every view
    // short of the pole is the one it always was.
    if (std::fabs(pitchDegrees) <= MaximumPitchDegrees)
    {
        return glm::vec3(0.0f, 1.0f, 0.0f);
    }

    // The way OrbitDirection turns as the pitch rises: square to the view, in
    // its vertical plane, and the world's up projected onto the screen as the
    // pole is approached, so snapping onto Y does not turn the picture.
    float yawRadians = yawDegrees * DegreesToRadians;
    float pitchRadians = pitchDegrees * DegreesToRadians;
    float sineOfPitch = std::sin(pitchRadians);
    return glm::vec3(-sineOfPitch * std::sin(yawRadians),
                     std::cos(pitchRadians),
                     -sineOfPitch * std::cos(yawRadians));
}

glm::vec3 EditorCamera::EyePosition() const
{
    return focusPoint + OrbitDirection() * distance;
}

float EditorCamera::NearPlane() const
{
    return std::max(World::CameraNear * std::min(distance, 1.0f), distance * NearPlanePerDistance);
}

float EditorCamera::FarPlane() const
{
    return std::max(World::CameraFar, distance * FarPlanePerDistance);
}

void EditorCamera::BeginOrbit()
{
    // From the angles shown, put back to where the hand would have had to be
    // to show them: so the first movement of a drag carries on from the
    // picture rather than jumping, wherever the camera was left or placed, and
    // a drag that starts on an axis has to travel the whole hold to leave it.
    float snapDegrees = SnapDegreesAt(distance);
    float nearestQuarterDegrees = NearestQuarterDegrees(yawDegrees);
    orbitYawDegrees = nearestQuarterDegrees + HandOffsetForShown(yawDegrees - nearestQuarterDegrees, snapDegrees);
    float nearestLevelDegrees = NearestLevelDegrees(pitchDegrees);
    orbitPitchDegrees = nearestLevelDegrees + HandOffsetForShown(pitchDegrees - nearestLevelDegrees, snapDegrees);
    orbitPitchDegrees = std::clamp(orbitPitchDegrees, -MaximumPitchDegrees, MaximumPitchDegrees);
}

void EditorCamera::Orbit(float horizontalPoints, float verticalPoints)
{
    // Dragging right swings the stage to the right, which means the camera
    // travels the other way around it.
    orbitYawDegrees -= horizontalPoints * OrbitDegreesPerPoint;
    orbitPitchDegrees += verticalPoints * OrbitDegreesPerPoint;
    orbitPitchDegrees = std::clamp(orbitPitchDegrees, -MaximumPitchDegrees, MaximumPitchDegrees);

    // Keep the yaw in a sane range so it cannot grow without bound over a long
    // session of dragging in one direction.
    if (orbitYawDegrees > 180.0f || orbitYawDegrees < -180.0f)
    {
        orbitYawDegrees -= std::floor((orbitYawDegrees + 180.0f) / 360.0f) * 360.0f;
    }

    yawDegrees = orbitYawDegrees;
    pitchDegrees = orbitPitchDegrees;

    float snapDegrees = SnapDegreesAt(distance);

    // Each angle snaps on its own, so the view snaps whenever its shadow on a
    // plane of the axes does: the yaw on a quarter turn is the view seen from
    // above lying along X or Z, whatever the pitch, and a level pitch is the
    // view seen from the side lying flat, whatever the yaw. Both at once is the
    // view along X or Z itself.
    float nearestQuarterDegrees = NearestQuarterDegrees(yawDegrees);
    yawDegrees = nearestQuarterDegrees + EasedOffsetFromSnap(yawDegrees - nearestQuarterDegrees, snapDegrees);

    // The eased pitch stands no further off its line than the hand's, so it
    // stays within a drag's range unless it is on the pole itself.
    float nearestLevelDegrees = NearestLevelDegrees(pitchDegrees);
    pitchDegrees = nearestLevelDegrees + EasedOffsetFromSnap(pitchDegrees - nearestLevelDegrees, snapDegrees);
}

void EditorCamera::Pan(float horizontalPoints, float verticalPoints, float viewportHeightPoints)
{
    if (viewportHeightPoints <= 0.0f)
    {
        return;
    }

    // Move the focus point by however much world space one point of screen
    // covers at the focus plane, so the scene tracks the pointer exactly.
    float halfFieldOfView = World::CameraFovDegrees * 0.5f * DegreesToRadians;
    float worldUnitsPerPoint = (2.0f * distance * std::tan(halfFieldOfView)) / viewportHeightPoints;

    glm::vec3 forward = -OrbitDirection();
    glm::vec3 right = glm::normalize(glm::cross(forward, UpDirection()));
    glm::vec3 up = glm::cross(right, forward);

    focusPoint -= right * (horizontalPoints * worldUnitsPerPoint);
    focusPoint += up * (verticalPoints * worldUnitsPerPoint);
}

void EditorCamera::Dolly(float wheelSteps, const glm::vec3& pointerRayDirection)
{
    float previousDistance = distance;
    distance *= std::pow(DollyFactorPerStep, wheelSteps);
    distance = std::clamp(distance, MinimumDistance, MaximumDistance);

    // The point under the pointer is where its ray meets the focus plane, the
    // plane through the focus point facing the eye. Scaling the whole camera
    // about that point by the same factor as the distance moves the eye along
    // the ray, so the point keeps its place on screen, and keeps the angles.
    // A ray that does not cross the plane ahead (it cannot, inside the field of
    // view) falls back to the focus point, which is the old dolly.
    glm::vec3 forward = -OrbitDirection();
    float rayAlongForward = glm::dot(pointerRayDirection, forward);
    if (rayAlongForward <= 0.0f)
    {
        return;
    }

    glm::vec3 previousEyePosition = focusPoint - (forward * previousDistance);
    glm::vec3 pointUnderPointer = previousEyePosition + pointerRayDirection * (previousDistance / rayAlongForward);
    float scale = distance / previousDistance;
    focusPoint = pointUnderPointer + (focusPoint - pointUnderPointer) * scale;
}
