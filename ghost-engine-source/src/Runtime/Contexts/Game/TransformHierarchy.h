#pragma once
#include "Infrastructure/Components.h"
#include "Infrastructure/Rotation.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <string>

// Parents and children, as Unity's Transform has them (scene-objects.md M1).
//
// An entity's TransformComponent is always where it is in the WORLD: what the
// renderer draws, the solver moves, a ray meets and the editor outlines, so
// none of them has to know about parents. A child has a ParentComponent as
// well, holding its parent and its own Transform in the parent's space; its
// TransformComponent is worked out from that and from its parent's
// (SceneService::PlaceChildren) whenever either changes. A root has none, and
// its TransformComponent is its own Transform, as before there were parents.
//
// Composition is Unity's: a child's world position is its local one scaled,
// turned and moved by its parent's; its world turn is its parent's times its
// own; and its world scale is Unity's lossy scale — each of its own axes'
// lengths once its parent has scaled and turned them, which is exact whenever
// the child is not turned against a parent scaled unevenly, and the nearest
// box otherwise (D5). Scale here is a half-extent (Components.h), which
// composes as any scale does.

struct ParentComponent
{
    // The parent's name, as the scene names it; the entity is looked up from
    // it after every change of the world's objects (SceneService::
    // ResolveParents), since a scene may list a child before its parent.
    std::string parentName;
    entt::entity parent = entt::null;
    // The child's Transform in its parent's space: what is authored and saved.
    TransformComponent local;
    // Set by PlaceChildren when it has placed this child in the pass under
    // way, so a parent shared by many children is placed once.
    unsigned int placedInPass = 0;
};

namespace TransformHierarchy
{
    // A division that makes no infinity of a scale of 0: what lies along an
    // axis squashed flat is put at 0 on it, where every point of it is drawn.
    inline float DivideOrZero(float numerator, float denominator)
    {
        if (std::abs(denominator) < 1e-12f)
        {
            return 0.0f;
        }
        return numerator / denominator;
    }

    inline glm::vec3 PositionOf(const TransformComponent& transform)
    {
        return glm::vec3(transform.x, transform.y, transform.z);
    }

    inline glm::vec3 ScaleOf(const TransformComponent& transform)
    {
        return glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ);
    }

    // How long one of the child's own axes, `localAxis` (unit, in its parent's
    // space), is once the parent's scale has stretched it: the factor its own
    // scale along that axis is multiplied by in the world.
    inline float StretchAlong(const glm::vec3& parentScale, const glm::vec3& localAxis)
    {
        return glm::length(parentScale * localAxis);
    }

    // Where a child stands in the world: its parent's world Transform applied to
    // its own.
    inline TransformComponent Compose(const TransformComponent& parentWorld, const TransformComponent& local)
    {
        glm::quat parentTurn = RotationMath::ToQuat(parentWorld.rotation);
        glm::quat localTurn = RotationMath::ToQuat(local.rotation);
        glm::vec3 parentScale = ScaleOf(parentWorld);

        glm::vec3 position = PositionOf(parentWorld) + parentTurn * (parentScale * PositionOf(local));
        glm::quat turn = glm::normalize(parentTurn * localTurn);

        TransformComponent world;
        world.x = position.x;
        world.y = position.y;
        world.z = position.z;
        world.rotation = RotationMath::Normalized(RotationMath::FromQuat(turn));
        world.scaleX = local.scaleX * StretchAlong(parentScale, localTurn * glm::vec3(1.0f, 0.0f, 0.0f));
        world.scaleY = local.scaleY * StretchAlong(parentScale, localTurn * glm::vec3(0.0f, 1.0f, 0.0f));
        world.scaleZ = local.scaleZ * StretchAlong(parentScale, localTurn * glm::vec3(0.0f, 0.0f, 1.0f));
        return world;
    }

    // The other way: the Transform in a parent's space that puts a child where
    // `world` is. Compose(parentWorld, Relative(parentWorld, world)) is `world`
    // again wherever Compose is exact.
    inline TransformComponent Relative(const TransformComponent& parentWorld, const TransformComponent& world)
    {
        glm::quat parentTurn = RotationMath::ToQuat(parentWorld.rotation);
        glm::vec3 parentScale = ScaleOf(parentWorld);

        glm::vec3 unturned = glm::inverse(parentTurn) * (PositionOf(world) - PositionOf(parentWorld));
        glm::quat localTurn = glm::normalize(glm::inverse(parentTurn) * RotationMath::ToQuat(world.rotation));

        TransformComponent local;
        local.x = DivideOrZero(unturned.x, parentScale.x);
        local.y = DivideOrZero(unturned.y, parentScale.y);
        local.z = DivideOrZero(unturned.z, parentScale.z);
        local.rotation = RotationMath::Normalized(RotationMath::FromQuat(localTurn));
        local.scaleX =
            DivideOrZero(world.scaleX, StretchAlong(parentScale, localTurn * glm::vec3(1.0f, 0.0f, 0.0f)));
        local.scaleY =
            DivideOrZero(world.scaleY, StretchAlong(parentScale, localTurn * glm::vec3(0.0f, 1.0f, 0.0f)));
        local.scaleZ =
            DivideOrZero(world.scaleZ, StretchAlong(parentScale, localTurn * glm::vec3(0.0f, 0.0f, 1.0f)));
        return local;
    }
}
