#include "Contexts/Game/ScenePicking.h"
#include "Contexts/Game/Heightfield.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/GeneratedMesh.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

bool ScenePicking::PoseBoxOf(const entt::registry& registry, entt::entity entity, glm::vec3& outMinimum,
                             glm::vec3& outMaximum)
{
    const AnimatorComponent* animator = registry.try_get<AnimatorComponent>(entity);
    return animator != nullptr && animator->state != nullptr && animator->state->PoseBox(outMinimum, outMaximum);
}

bool ScenePicking::ParticleBounds(const TransformComponent& transform, const ParticleSystemComponent& particleSystem,
                                  glm::vec3& outCenter, glm::vec3& outHalfExtents, glm::quat& outRotation)
{
    glm::vec3 minimum(0.0f);
    glm::vec3 maximum(0.0f);
    if (particleSystem.particles == nullptr ||
        !ParticleBox(*particleSystem.particles, particleSystem.mode, minimum, maximum))
    {
        return false;
    }
    glm::vec3 center = 0.5f * (minimum + maximum);
    glm::vec3 halfExtents = 0.5f * (maximum - minimum);
    if (particleSystem.space == ParticleSpace::World)
    {
        outCenter = center;
        outHalfExtents = halfExtents;
        outRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        return true;
    }
    glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
    outRotation = RotationMath::ToQuat(transform.rotation);
    outCenter = glm::vec3(transform.x, transform.y, transform.z) + outRotation * (center * scale);
    outHalfExtents = glm::abs(halfExtents * scale);
    return true;
}

bool ScenePicking::RayHitsBox(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& center,
                              const glm::vec3& halfExtents, const glm::quat& rotation, float& outDistance)
{
    // A turned box is met in its own frame, where it stands straight about its
    // centre: the ray is carried there by the inverse turn, and a distance
    // along it is the same in either frame, because a turn keeps lengths. A box
    // with no turn is tested where it is, with exactly the arithmetic it had
    // before anything could turn, so what picked an unturned object then picks
    // it now to the last rounding.
    glm::vec3 testOrigin = origin;
    glm::vec3 testDirection = direction;
    glm::vec3 testCenter = center;
    if (rotation != glm::quat(1.0f, 0.0f, 0.0f, 0.0f))
    {
        glm::quat intoBox = glm::conjugate(rotation);
        testOrigin = intoBox * (origin - center);
        testDirection = intoBox * direction;
        testCenter = glm::vec3(0.0f);
    }

    // Clip the ray against each pair of parallel faces in turn and see whether
    // an interval survives all three. The distance is how far along the ray the
    // box is first touched, which is what decides the nearest of several hits.
    float entering = -std::numeric_limits<float>::infinity();
    float leaving = std::numeric_limits<float>::infinity();

    for (int axis = 0; axis < 3; ++axis)
    {
        float minimum = testCenter[axis] - halfExtents[axis];
        float maximum = testCenter[axis] + halfExtents[axis];

        // Parallel to this pair of faces: either the ray is already between
        // them for its whole length, or it can never be.
        const float parallelEpsilon = 1e-6f;
        if (std::abs(testDirection[axis]) < parallelEpsilon)
        {
            if (testOrigin[axis] < minimum || testOrigin[axis] > maximum)
            {
                return false;
            }

            continue;
        }

        float inverseDirection = 1.0f / testDirection[axis];
        float firstFace = (minimum - testOrigin[axis]) * inverseDirection;
        float secondFace = (maximum - testOrigin[axis]) * inverseDirection;
        if (firstFace > secondFace)
        {
            std::swap(firstFace, secondFace);
        }

        entering = std::max(entering, firstFace);
        leaving = std::min(leaving, secondFace);
        if (entering > leaving)
        {
            return false;
        }
    }

    // Entirely behind the origin.
    if (leaving < 0.0f)
    {
        return false;
    }

    // An origin inside the box is touching it at zero distance rather than at
    // the negative distance the entering plane is at.
    outDistance = std::max(entering, 0.0f);
    return true;
}

namespace
{
    // Whether a ray meets any of `triangleCount` triangles as a Transform
    // places them, and how far along it first does. `cornerOf` gives the
    // position of a triangle's corner (0 to 2) in the mesh's own space, or
    // null to leave the triangle out.
    template <typename CornerOf>
    bool RayHitsTriangles(const glm::vec3& origin, const glm::vec3& direction, const TransformComponent& transform,
                          size_t triangleCount, const CornerOf& cornerOf, float& outDistance)
    {
        // The ray carried into the mesh's own space: back through the turn,
        // then divided by the scale. A scale of nothing on an axis has no way
        // back, and a mesh squashed flat by it is met nowhere. The direction is
        // not made a unit again, so a distance along it there is the same
        // distance here.
        glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
        const float smallestScale = 1e-6f;
        if (std::abs(scale.x) < smallestScale || std::abs(scale.y) < smallestScale ||
            std::abs(scale.z) < smallestScale)
        {
            return false;
        }
        glm::vec3 position(transform.x, transform.y, transform.z);
        glm::quat unturn = glm::conjugate(RotationMath::ToQuat(transform.rotation));
        glm::vec3 localOrigin = (unturn * (origin - position)) / scale;
        glm::vec3 localDirection = (unturn * direction) / scale;

        // Moller-Trumbore, once per triangle, keeping the nearest in front.
        const float parallelEpsilon = 1e-9f;
        bool found = false;
        float nearest = std::numeric_limits<float>::infinity();
        for (size_t triangle = 0; triangle < triangleCount; ++triangle)
        {
            const glm::vec3* first = cornerOf(triangle, 0);
            const glm::vec3* second = cornerOf(triangle, 1);
            const glm::vec3* third = cornerOf(triangle, 2);
            if (first == nullptr || second == nullptr || third == nullptr)
            {
                continue;
            }
            glm::vec3 firstEdge = *second - *first;
            glm::vec3 secondEdge = *third - *first;

            glm::vec3 perpendicular = glm::cross(localDirection, secondEdge);
            float determinant = glm::dot(firstEdge, perpendicular);
            if (std::abs(determinant) < parallelEpsilon)
            {
                continue;
            }
            float inverseDeterminant = 1.0f / determinant;
            glm::vec3 fromFirst = localOrigin - *first;
            float alongFirstEdge = glm::dot(fromFirst, perpendicular) * inverseDeterminant;
            if (alongFirstEdge < 0.0f || alongFirstEdge > 1.0f)
            {
                continue;
            }
            glm::vec3 crossed = glm::cross(fromFirst, firstEdge);
            float alongSecondEdge = glm::dot(localDirection, crossed) * inverseDeterminant;
            if (alongSecondEdge < 0.0f || alongFirstEdge + alongSecondEdge > 1.0f)
            {
                continue;
            }
            float distance = glm::dot(secondEdge, crossed) * inverseDeterminant;
            if (distance >= 0.0f && distance < nearest)
            {
                nearest = distance;
                found = true;
            }
        }

        if (found)
        {
            outDistance = nearest;
        }
        return found;
    }

    // A box in the world, turned: what a ray is tested against, and what a
    // point is asked to be inside.
    struct TurnedBox
    {
        glm::vec3 center = glm::vec3(0.0f);
        glm::vec3 halfExtents = glm::vec3(0.0f);
        glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    };

    // A box in an object's own space as its Transform places it.
    TurnedBox BoxPlaced(const TransformComponent& transform, const glm::vec3& minimum, const glm::vec3& maximum,
                        const glm::vec3& scale)
    {
        TurnedBox box;
        box.rotation = RotationMath::ToQuat(transform.rotation);
        box.center = glm::vec3(transform.x, transform.y, transform.z) +
                     box.rotation * (0.5f * (minimum + maximum) * scale);
        box.halfExtents = glm::abs(0.5f * (maximum - minimum) * scale);
        return box;
    }

    bool IsInside(const TurnedBox& box, const glm::vec3& point)
    {
        glm::vec3 local = glm::abs(glm::conjugate(box.rotation) * (point - box.center));
        return local.x <= box.halfExtents.x && local.y <= box.halfExtents.y && local.z <= box.halfExtents.z;
    }

    bool RayHitsTurnedBox(const glm::vec3& origin, const glm::vec3& direction, const TurnedBox& box,
                          float& outDistance)
    {
        return ScenePicking::RayHitsBox(origin, direction, box.center, box.halfExtents, box.rotation, outDistance);
    }

    // The nearest of a system's mesh particles a ray meets, each by the box
    // its scale spans, turned as it is (a scale is a half-extent, ParticleBox).
    // A ray into an object's own space is not made a unit again, so a distance
    // along it there is the same distance here.
    bool RayHitsMeshParticles(const glm::vec3& origin, const glm::vec3& direction,
                              const TransformComponent& transform, const ParticleSystemComponent& system,
                              float& outDistance)
    {
        glm::vec3 localOrigin = origin;
        glm::vec3 localDirection = direction;
        if (system.space == ParticleSpace::Local)
        {
            glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
            const float smallestScale = 1e-6f;
            if (std::abs(scale.x) < smallestScale || std::abs(scale.y) < smallestScale ||
                std::abs(scale.z) < smallestScale)
            {
                return false;
            }
            glm::quat unturn = glm::conjugate(RotationMath::ToQuat(transform.rotation));
            localOrigin = (unturn * (origin - glm::vec3(transform.x, transform.y, transform.z))) / scale;
            localDirection = (unturn * direction) / scale;
        }
        bool found = false;
        float nearest = std::numeric_limits<float>::infinity();
        for (const MeshParticle& particle : system.particles->meshes)
        {
            float distance = 0.0f;
            if (ScenePicking::RayHitsBox(localOrigin, localDirection, particle.position, glm::abs(particle.scale),
                                         particle.rotation, distance) &&
                distance < nearest)
            {
                nearest = distance;
                found = true;
            }
        }
        if (found)
        {
            outDistance = nearest;
        }
        return found;
    }
}

bool ScenePicking::RayHitsGeneratedMesh(const glm::vec3& origin, const glm::vec3& direction,
                                        const TransformComponent& transform, const GeneratedMeshComponent& generated,
                                        float& outDistance)
{
    if (generated.mesh == nullptr)
    {
        return false;
    }

    // The box around the mesh first: most rays miss most meshes by far.
    glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
    float boxDistance = 0.0f;
    if (!RayHitsTurnedBox(origin, direction,
                          BoxPlaced(transform, generated.boundsMinimum, generated.boundsMaximum, scale), boxDistance))
    {
        return false;
    }

    const std::vector<MeshVertex>& vertices = generated.mesh->vertices;
    const std::vector<unsigned int>& indices = generated.mesh->indices;
    return RayHitsTriangles(origin, direction, transform, indices.size() / 3,
                            [&vertices, &indices](size_t triangle, size_t corner) -> const glm::vec3*
                            {
                                unsigned int index = indices[triangle * 3 + corner];
                                return (index < vertices.size()) ? &vertices[index].position : nullptr;
                            },
                            outDistance);
}

bool ScenePicking::RayHitsMeshVertices(const glm::vec3& origin, const glm::vec3& direction,
                                       const TransformComponent& transform, const std::vector<MeshVertex>& vertices,
                                       float& outDistance)
{
    return RayHitsTriangles(origin, direction, transform, vertices.size() / 3,
                            [&vertices](size_t triangle, size_t corner) -> const glm::vec3*
                            {
                                return &vertices[triangle * 3 + corner].position;
                            },
                            outDistance);
}

bool ScenePicking::Raycast(entt::registry& registry, const glm::vec3& origin, const glm::vec3& direction,
                           float maxDistance, entt::entity ignored, const DrawnShapes& shapes, RayHit& outHit)
{
    // What the ray meets of an object that draws nothing, kept until what is
    // drawn there is known.
    struct UnseenHit
    {
        entt::entity entity = entt::null;
        float distance = 0.0f;
        TurnedBox box;
        bool isSeenThrough = false;
    };
    std::vector<UnseenHit> unseenHits;

    bool isSeenFound = false;
    RayHit seen;
    seen.distance = std::numeric_limits<float>::infinity();

    auto namedEntities = registry.view<NameComponent, TransformComponent>();
    for (entt::entity entity : namedEntities)
    {
        if (entity == ignored)
        {
            continue;
        }
        const TransformComponent& transform = namedEntities.get<TransformComponent>(entity);
        const glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
        const MeshRendererComponent* render = registry.try_get<MeshRendererComponent>(entity);
        const SpriteRendererComponent* sprite = registry.try_get<SpriteRendererComponent>(entity);
        const TextRendererComponent* text = registry.try_get<TextRendererComponent>(entity);
        const ParticleSystemComponent* particleSystem = registry.try_get<ParticleSystemComponent>(entity);
        const GeneratedMeshComponent* generated = registry.try_get<GeneratedMeshComponent>(entity);
        const HeightfieldComponent* heightfield = registry.try_get<HeightfieldComponent>(entity);

        float distance = 0.0f;
        bool isHit = false;
        bool isSeen = true;
        // The box its scale spans, unless it draws something of a size of
        // its own.
        TurnedBox box = BoxPlaced(transform, glm::vec3(-1.0f), glm::vec3(1.0f), scale);
        glm::vec3 minimum(0.0f);
        glm::vec3 maximum(0.0f);
        if (render != nullptr && render->opacity > 0.0f)
        {
            if (heightfield != nullptr && heightfield->heightfield != nullptr)
            {
                isHit = heightfield->heightfield->RayHit(origin, direction, distance);
            }
            else if (generated != nullptr && IsMadeMeshName(render->meshName))
            {
                isHit = RayHitsGeneratedMesh(origin, direction, transform, *generated, distance);
            }
            else if (!IsMadeMeshName(render->meshName) && PoseBoxOf(registry, entity, minimum, maximum))
            {
                // The box its Animator's pose fills (skeletal-animation.md D9).
                isHit = RayHitsTurnedBox(origin, direction, BoxPlaced(transform, minimum, maximum, scale), distance);
            }
            else if (!IsMadeMeshName(render->meshName) && shapes.meshBox &&
                     shapes.meshBox(render->meshName, minimum, maximum))
            {
                // The box first, then the triangles where they are to be had.
                isHit = RayHitsTurnedBox(origin, direction, BoxPlaced(transform, minimum, maximum, scale), distance);
                const std::vector<MeshVertex>* vertices =
                    (isHit && shapes.meshVertices) ? shapes.meshVertices(render->meshName) : nullptr;
                if (vertices != nullptr && vertices->size() >= 3)
                {
                    isHit = RayHitsMeshVertices(origin, direction, transform, *vertices, distance);
                }
            }
            else
            {
                isHit = RayHitsTurnedBox(origin, direction, box, distance);
            }
        }
        else if (sprite != nullptr && sprite->opacity > 0.0f)
        {
            isHit = RayHitsTurnedBox(origin, direction, box, distance);
        }
        else if (text != nullptr && text->opacity > 0.0f && shapes.textBox && shapes.textBox(*text, minimum, maximum))
        {
            isHit = RayHitsTurnedBox(origin, direction, BoxPlaced(transform, minimum, maximum, glm::vec3(1.0f)),
                                     distance);
        }
        else if (particleSystem != nullptr && particleSystem->mode == ParticleMode::Mesh &&
                 particleSystem->particles != nullptr && !particleSystem->particles->meshes.empty())
        {
            isHit = RayHitsMeshParticles(origin, direction, transform, *particleSystem, distance);
        }
        else
        {
            isSeen = false;
            bool isPuffs = particleSystem != nullptr && ParticleBounds(transform, *particleSystem, box.center,
                                                                       box.halfExtents, box.rotation);
            bool isWall = registry.all_of<ColliderComponent>(entity);
            if (RayHitsTurnedBox(origin, direction, box, distance) && distance <= maxDistance &&
                !IsInside(box, origin))
            {
                unseenHits.push_back(UnseenHit{entity, distance, box, isPuffs || isWall});
            }
        }

        // The first of two at the same distance stays, as it always has for
        // picking.
        if (isSeen && isHit && distance <= maxDistance && distance < seen.distance)
        {
            seen.entity = entity;
            seen.distance = distance;
            isSeenFound = true;
        }
    }

    // Something that draws nothing, when it stands clear in front of what is
    // drawn there; puffs and walls only where nothing else is met at all.
    const glm::vec3 seenPoint = origin + direction * (isSeenFound ? seen.distance : 0.0f);
    bool isFound = isSeenFound;
    outHit = isSeenFound ? seen : outHit;
    for (const UnseenHit& unseen : unseenHits)
    {
        bool isHidden = isSeenFound && (unseen.distance >= seen.distance || IsInside(unseen.box, seenPoint));
        if (unseen.isSeenThrough || isHidden || (isFound && unseen.distance >= outHit.distance))
        {
            continue;
        }
        outHit.entity = unseen.entity;
        outHit.distance = unseen.distance;
        isFound = true;
    }
    if (isFound)
    {
        return true;
    }
    for (const UnseenHit& unseen : unseenHits)
    {
        if (!isFound || unseen.distance < outHit.distance)
        {
            outHit.entity = unseen.entity;
            outHit.distance = unseen.distance;
            isFound = true;
        }
    }
    return isFound;
}
