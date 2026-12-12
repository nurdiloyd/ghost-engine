#pragma once
#include "Infrastructure/Components.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// The editor's own geometry: what a click in the Scene view meets, and the
// boxes it outlines things by. Not physics (jolt-physics.md D11): the bodies
// a game's objects collide as are the physics world's (PhysicsWorld.h,
// SceneBodies.h), and a behaviour's ray asks that. This answers for EVERY
// object, drawn or not, with a Collider or without: an invisible wall or an
// empty marker is still something to select. Main thread only, like the
// registry it reads.
namespace ScenePicking
{
    // The box round a ParticleSystem's particles (ParticleBox) where they
    // are in the world: unturned for a system in the world's space, placed,
    // turned and scaled as the Transform (the world's) places a mesh for one
    // in the object's. What the editor picks and outlines a system by, since
    // its own Transform is no box of what it draws. False, leaving the box
    // alone, for a system with no particles.
    bool ParticleBounds(const TransformComponent& transform, const ParticleSystemComponent& particleSystem,
                        glm::vec3& outCenter, glm::vec3& outHalfExtents, glm::quat& outRotation);

    // The box an object's Animator's last pose fills, in its mesh's own space
    // (skeletal-animation.md D9): what a posed object is picked and outlined
    // by in place of its mesh's rest box. False with no Animator or no pose.
    bool PoseBoxOf(const entt::registry& registry, entt::entity entity, glm::vec3& outMinimum,
                   glm::vec3& outMaximum);

    // What a ray met, and how far along it.
    struct RayHit
    {
        entt::entity entity = entt::null;
        float distance = 0.0f;
    };

    // The slab test: whether a ray from `origin` along the unit `direction`
    // meets the box centre ± halfExtents along its own axes, turned by
    // `rotation`, and how far along it first does. An origin already inside the
    // box meets it at zero. The one ray test in the engine: the editor picks
    // with it, and behaviours ask the world with it.
    bool RayHitsBox(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& center,
                    const glm::vec3& halfExtents, const glm::quat& rotation, float& outDistance);

    // Whether a ray meets the triangles of the mesh a game made for an entity
    // (GeneratedMesh.h), as its Transform places it, and how far along it first
    // does. Both faces of a triangle count: a road is picked from below too.
    bool RayHitsGeneratedMesh(const glm::vec3& origin, const glm::vec3& direction, const TransformComponent& transform,
                              const GeneratedMeshComponent& generated, float& outDistance);

    // The nearest object a ray meets within maxDistance, through the box its
    // scale spans, turned as the object is — a sphere through the box that
    // bounds it, which is how the editor has always picked one. An object
    // drawn with a mesh its game made is met where its triangles are instead,
    // since its scale is no box around it, and one drawn with a heightfield
    // where its ground is (Heightfield.h). `ignored` is never met.
    bool Raycast(entt::registry& registry, const glm::vec3& origin, const glm::vec3& direction,
                 float maxDistance, entt::entity ignored, RayHit& outHit);

    // The box a mesh file is drawn within, in its own space (SceneRenderer::
    // MeshBox), for the editor's pick; false when there is none.
    using MeshBoxLookup = std::function<bool(const std::string&, glm::vec3&, glm::vec3&)>;

    // The same, with the boxes the renderer draws
    // mesh files within: an object drawn with one is met by that box as its
    // Transform places, turns and scales it, rather than by its scale's, so
    // a model built at its own size (a vehicle of Sands', a glTF file) is
    // picked where it is drawn. The library's cube and sphere span -1 to 1,
    // so an object drawn with either is met exactly as before.
    bool Raycast(entt::registry& registry, const glm::vec3& origin, const glm::vec3& direction,
                 float maxDistance, entt::entity ignored, const MeshBoxLookup& meshBox, RayHit& outHit);
}
