#pragma once
#include "Infrastructure/Components.h"
#include "Infrastructure/MeshVertex.h"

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

    // Whether a ray meets the triangles of a mesh file, three vertices a
    // triangle (AssetService::MeshVerticesForName), as a Transform places
    // them, and how far along it first does: an arch is met by its posts and
    // not by its opening. Both faces count.
    bool RayHitsMeshVertices(const glm::vec3& origin, const glm::vec3& direction, const TransformComponent& transform,
                             const std::vector<MeshVertex>& vertices, float& outDistance);

    // What the renderer and the project's assets know of what is drawn, for
    // the editor's pick. Any of them may be empty, and may answer no.
    struct DrawnShapes
    {
        // The box a mesh file is drawn within, in its own space
        // (SceneRenderer::MeshBox).
        std::function<bool(const std::string&, glm::vec3&, glm::vec3&)> meshBox;
        // A mesh file's triangles, three vertices each; null for one that has
        // none on the CPU (the library's cube and sphere, one still loading),
        // which is met by its box.
        std::function<const std::vector<MeshVertex>*(const std::string&)> meshVertices;
        // The box of the line a text draws, in its object's own space and
        // unscaled, since its scale is no part of what is drawn.
        std::function<bool(const TextRendererComponent&, glm::vec3&, glm::vec3&)> textBox;
    };

    // What a click selects: what is seen where it lands. The nearest object
    // DRAWN there is found first, each by what it draws: a heightfield by its
    // ground, a mesh by its triangles, a posed one by its pose's box, a text
    // by its line, a system of mesh particles by its particles. An object
    // that draws nothing (a marker, a lamp, a camera) is met by the box its
    // scale spans, and is picked when it stands in front of what is drawn, but
    // never when the camera is inside its box, nor when what is drawn there
    // is. Two are seen through, and picked by their box only where nothing
    // else is met, never from inside it: a system of puffs (dust, smoke),
    // since dust blown about the whole scene took every click, and an
    // invisible wall (a Collider on an object that draws nothing), since the
    // walls put round a building stand a little out from it and hid the
    // ground beside it. Those are selected in the Hierarchy. `ignored` is
    // never met.
    bool Raycast(entt::registry& registry, const glm::vec3& origin, const glm::vec3& direction,
                 float maxDistance, entt::entity ignored, const DrawnShapes& shapes, RayHit& outHit);
}
