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

bool ScenePicking::RayHitsGeneratedMesh(const glm::vec3& origin, const glm::vec3& direction,
                                        const TransformComponent& transform, const GeneratedMeshComponent& generated,
                                        float& outDistance)
{
    if (generated.mesh == nullptr)
    {
        return false;
    }

    // The ray carried into the mesh's own space: back through the turn, then
    // divided by the scale. A scale of nothing on an axis has no way back, and
    // a mesh squashed flat by it is met nowhere. The direction is not made a
    // unit again, so a distance along it there is the same distance here.
    glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
    const float smallestScale = 1e-6f;
    if (std::abs(scale.x) < smallestScale || std::abs(scale.y) < smallestScale || std::abs(scale.z) < smallestScale)
    {
        return false;
    }

    glm::vec3 position(transform.x, transform.y, transform.z);
    glm::quat turn = RotationMath::ToQuat(transform.rotation);

    // The box around the mesh first: most rays miss most meshes by far.
    glm::vec3 localCenter = (generated.boundsMinimum + generated.boundsMaximum) * 0.5f;
    glm::vec3 localHalfExtents = (generated.boundsMaximum - generated.boundsMinimum) * 0.5f;
    float boxDistance = 0.0f;
    if (!RayHitsBox(origin, direction, position + turn * (localCenter * scale), glm::abs(localHalfExtents * scale),
                    turn, boxDistance))
    {
        return false;
    }

    glm::quat unturn = glm::conjugate(turn);
    glm::vec3 localOrigin = (unturn * (origin - position)) / scale;
    glm::vec3 localDirection = (unturn * direction) / scale;

    // Moller-Trumbore, once per triangle, keeping the nearest in front.
    const std::vector<MeshVertex>& vertices = generated.mesh->vertices;
    const std::vector<unsigned int>& indices = generated.mesh->indices;
    const float parallelEpsilon = 1e-9f;
    bool found = false;
    float nearest = std::numeric_limits<float>::infinity();
    for (size_t corner = 0; corner + 2 < indices.size(); corner += 3)
    {
        if (indices[corner] >= vertices.size() || indices[corner + 1] >= vertices.size() ||
            indices[corner + 2] >= vertices.size())
        {
            continue;
        }
        const glm::vec3& first = vertices[indices[corner]].position;
        glm::vec3 firstEdge = vertices[indices[corner + 1]].position - first;
        glm::vec3 secondEdge = vertices[indices[corner + 2]].position - first;

        glm::vec3 perpendicular = glm::cross(localDirection, secondEdge);
        float determinant = glm::dot(firstEdge, perpendicular);
        if (std::abs(determinant) < parallelEpsilon)
        {
            continue;
        }
        float inverseDeterminant = 1.0f / determinant;
        glm::vec3 fromFirst = localOrigin - first;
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

bool ScenePicking::Raycast(entt::registry& registry, const glm::vec3& origin, const glm::vec3& direction,
                           float maxDistance, entt::entity ignored, RayHit& outHit)
{
    return Raycast(registry, origin, direction, maxDistance, ignored, MeshBoxLookup(), outHit);
}

bool ScenePicking::Raycast(entt::registry& registry, const glm::vec3& origin, const glm::vec3& direction,
                           float maxDistance, entt::entity ignored, const MeshBoxLookup& meshBox, RayHit& outHit)
{
    auto namedEntities = registry.view<NameComponent, TransformComponent>();

    bool found = false;
    float nearestDistance = std::numeric_limits<float>::infinity();

    for (entt::entity entity : namedEntities)
    {
        if (entity == ignored)
        {
            continue;
        }
        const TransformComponent& transform = namedEntities.get<TransformComponent>(entity);
        float distance = 0.0f;
        const MeshRendererComponent* render = registry.try_get<MeshRendererComponent>(entity);
        const GeneratedMeshComponent* generated = registry.try_get<GeneratedMeshComponent>(entity);
        bool isDrawnGenerated = render != nullptr && generated != nullptr && IsMadeMeshName(render->meshName);
        const HeightfieldComponent* heightfield = registry.try_get<HeightfieldComponent>(entity);
        // A system of particles drawn with nothing else is picked by the box
        // round them, which is what is seen of it.
        const ParticleSystemComponent* particleSystem =
            (render == nullptr) ? registry.try_get<ParticleSystemComponent>(entity) : nullptr;
        glm::vec3 particleCenter(0.0f);
        glm::vec3 particleHalfExtents(0.0f);
        glm::quat particleRotation(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 meshMinimum(0.0f);
        glm::vec3 meshMaximum(0.0f);
        if (render != nullptr && heightfield != nullptr &&
            heightfield->heightfield != nullptr)
        {
            if (!heightfield->heightfield->RayHit(origin, direction, distance))
            {
                continue;
            }
        }
        else if (isDrawnGenerated)
        {
            if (!RayHitsGeneratedMesh(origin, direction, transform, *generated, distance))
            {
                continue;
            }
        }
        else if (particleSystem != nullptr &&
                 ParticleBounds(transform, *particleSystem, particleCenter, particleHalfExtents, particleRotation))
        {
            if (!RayHitsBox(origin, direction, particleCenter, particleHalfExtents, particleRotation, distance))
            {
                continue;
            }
        }
        else if (render != nullptr && !IsMadeMeshName(render->meshName) &&
                 (PoseBoxOf(registry, entity, meshMinimum, meshMaximum) ||
                  (meshBox && meshBox(render->meshName, meshMinimum, meshMaximum))))
        {
            // A mesh file's box, as the Transform places it: the box its
            // Animator's pose fills, when it has one (skeletal-animation.md
            // D9).
            glm::quat turn = RotationMath::ToQuat(transform.rotation);
            glm::vec3 scale(transform.scaleX, transform.scaleY, transform.scaleZ);
            glm::vec3 center = glm::vec3(transform.x, transform.y, transform.z) +
                               turn * (0.5f * (meshMinimum + meshMaximum) * scale);
            if (!RayHitsBox(origin, direction, center, glm::abs(0.5f * (meshMaximum - meshMinimum) * scale), turn,
                            distance))
            {
                continue;
            }
        }
        else
        {
            glm::vec3 center(transform.x, transform.y, transform.z);
            glm::vec3 halfExtents = glm::abs(glm::vec3(transform.scaleX, transform.scaleY, transform.scaleZ));
            if (!RayHitsBox(origin, direction, center, halfExtents, RotationMath::ToQuat(transform.rotation),
                            distance))
            {
                continue;
            }
        }

        // The first of two at the same distance stays, as it always has for
        // picking.
        if (distance > maxDistance || distance >= nearestDistance)
        {
            continue;
        }

        nearestDistance = distance;
        outHit.entity = entity;
        outHit.distance = distance;
        found = true;
    }

    return found;
}
