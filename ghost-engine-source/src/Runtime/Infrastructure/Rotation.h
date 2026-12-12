#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>

// How something is turned: a unit quaternion, the one way the scene contract
// says it (rotation.md D1). Plain numbers, so it sits in the POD specs the AI
// worker hands across threads as well as in the component the renderer draws;
// the arithmetic is glm's, reached through RotationMath below. The default is
// no turn at all.
//
// A quaternion is one thing, not four numbers: change one component alone and
// it is a different rotation, and no longer a unit one. So every way into the
// engine — the parser, a behaviour, the editor — takes a whole one and normalises
// it, and nothing offers a single component to write.
struct Rotation
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

namespace RotationMath
{
    inline glm::quat ToQuat(const Rotation& rotation)
    {
        // glm takes w first.
        return glm::quat(rotation.w, rotation.x, rotation.y, rotation.z);
    }

    inline Rotation FromQuat(const glm::quat& quaternion)
    {
        Rotation rotation;
        rotation.x = quaternion.x;
        rotation.y = quaternion.y;
        rotation.z = quaternion.z;
        rotation.w = quaternion.w;
        return rotation;
    }

    // Unit length; no turn for what has no length or is not a number. One that
    // is already unit to float precision comes back exactly as it went in, so
    // normalising is idempotent: a scene read, saved and read again keeps the
    // same bits, the way every other field of it does.
    inline Rotation Normalized(const Rotation& rotation)
    {
        float lengthSquared = rotation.x * rotation.x + rotation.y * rotation.y +
                              rotation.z * rotation.z + rotation.w * rotation.w;
        if (!std::isfinite(lengthSquared) || lengthSquared < 1e-12f)
        {
            return Rotation();
        }
        if (std::abs(lengthSquared - 1.0f) < 1e-6f)
        {
            return rotation;
        }

        float inverseLength = 1.0f / std::sqrt(lengthSquared);
        Rotation normalized;
        normalized.x = rotation.x * inverseLength;
        normalized.y = rotation.y * inverseLength;
        normalized.z = rotation.z * inverseLength;
        normalized.w = rotation.w * inverseLength;
        return normalized;
    }

    // Exactly no turn, as the default is written. The serialiser leaves such a
    // rotation out.
    inline bool IsIdentity(const Rotation& rotation)
    {
        return rotation.x == 0.0f && rotation.y == 0.0f && rotation.z == 0.0f && rotation.w == 1.0f;
    }

    // A turn of `degrees` about `axis`, counter-clockwise looking from the
    // axis's positive end back at the origin (the right-hand rule): about +z it
    // lifts the +x end. No turn for an axis of no length.
    inline Rotation AboutAxis(const glm::vec3& axis, float degrees)
    {
        float axisLength = glm::length(axis);
        if (!std::isfinite(axisLength) || axisLength < 1e-6f || !std::isfinite(degrees))
        {
            return Rotation();
        }

        return Normalized(FromQuat(glm::angleAxis(glm::radians(degrees), axis / axisLength)));
    }

    // Euler angles in degrees, in Unity's order: R = Ry · Rx · Rz for column
    // vectors — a roll about z first, then a pitch about x, then a heading
    // about y, each about the world's axes. Only what a person reads or types
    // is ever in these terms; the contract itself is the quaternion.
    inline Rotation FromEulerDegrees(float xDegrees, float yDegrees, float zDegrees)
    {
        glm::quat aboutX = glm::angleAxis(glm::radians(xDegrees), glm::vec3(1.0f, 0.0f, 0.0f));
        glm::quat aboutY = glm::angleAxis(glm::radians(yDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
        glm::quat aboutZ = glm::angleAxis(glm::radians(zDegrees), glm::vec3(0.0f, 0.0f, 1.0f));
        return Normalized(FromQuat(aboutY * aboutX * aboutZ));
    }

    // The Euler angles in degrees that FromEulerDegrees would build this turn
    // from: x (the pitch) in [-90, 90], y and z in (-180, 180]. Many triples
    // name one turn; this is the one with the pitch in range. At a pitch of
    // ±90° the heading and the roll turn about the same axis and only their sum
    // or difference is known, so the roll is given as 0 and the heading takes
    // all of it.
    inline glm::vec3 EulerDegreesFromRotation(const Rotation& rotation)
    {
        // Indexed [column][row]. R = Ry · Rx · Rz has -sin(x) in row 1 of
        // column 2, sin(y)cos(x) and cos(y)cos(x) in rows 0 and 2 of column 2,
        // and cos(x)sin(z) and cos(x)cos(z) in row 1 of columns 0 and 1.
        // The pitch from its sine and its cosine together rather than from
        // the sine alone: asin is ill-conditioned near ±1, which is exactly
        // where a pitch near ±90° has to be read.
        glm::mat3 matrix = glm::mat3_cast(ToQuat(rotation));
        float sinePitch = -matrix[2][1];
        float cosinePitch = std::sqrt(matrix[2][0] * matrix[2][0] + matrix[2][2] * matrix[2][2]);
        float pitch = std::atan2(sinePitch, cosinePitch);
        float heading = 0.0f;
        float roll = 0.0f;
        if (cosinePitch > 1e-4f)
        {
            heading = std::atan2(matrix[2][0], matrix[2][2]);
            roll = std::atan2(matrix[0][1], matrix[1][1]);
        }
        else
        {
            heading = std::atan2(-matrix[0][2], matrix[0][0]);
        }

        return glm::degrees(glm::vec3(pitch, heading, roll));
    }
}
