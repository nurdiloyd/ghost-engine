// Optimised in a Debug tree too (the engine's CMakeLists says why): MSVC will
// not optimise a function it also instruments with runtime checks.
#if defined(_MSC_VER) && defined(_DEBUG)
#pragma runtime_checks("", off)
#pragma optimize("gt", on)
#endif

#include "Contexts/Game/SceneBodies.h"

#include "Infrastructure/Components.h"
#include "Infrastructure/Rotation.h"
#include "Contexts/Game/TransformHierarchy.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
    const std::string kDefaultLayer = "Default";

    int LayerIndex(const PhysicsSpec& physics, const std::string& name)
    {
        return SceneBodies::LayerIndex(physics, name, false);
    }

    PhysicsBody::Shape ShapeNamed(const std::string& shape)
    {
        if (shape == "sphere")
        {
            return PhysicsBody::Shape::Sphere;
        }
        if (shape == "capsule")
        {
            return PhysicsBody::Shape::Capsule;
        }
        if (shape == "cylinder")
        {
            return PhysicsBody::Shape::Cylinder;
        }
        if (shape == "convexHull")
        {
            return PhysicsBody::Shape::ConvexHull;
        }
        if (shape == "mesh")
        {
            return PhysicsBody::Shape::Mesh;
        }
        return PhysicsBody::Shape::Box;
    }

    // What an entity's components say its body is. A Vehicle's weight is
    // its chassis' body's.
    PhysicsBody Describe(entt::entity entity, const TransformComponent& transform, const ColliderComponent* collider,
                         const RigidbodyComponent* rigidbody, const PhysicsSpec& physics,
                         const VehicleComponent* vehicle = nullptr)
    {
        PhysicsBody body;
        body.owner = static_cast<std::uint64_t>(entt::to_integral(entity));
        body.position = glm::vec3(transform.x, transform.y, transform.z);
        body.rotation = RotationMath::ToQuat(transform.rotation);

        glm::vec3 scale(std::abs(transform.scaleX), std::abs(transform.scaleY), std::abs(transform.scaleZ));
        if (collider != nullptr)
        {
            body.shape = ShapeNamed(collider->shape);
            body.halfExtents = scale * glm::vec3(std::abs(collider->sizeX), std::abs(collider->sizeY),
                                                 std::abs(collider->sizeZ));
            // A mesh or a hull keeps its scale's sign: a model drawn mirrored (a
            // negative scale, as a set's mirrored twin stands) is met mirrored.
            if (body.shape == PhysicsBody::Shape::Mesh || body.shape == PhysicsBody::Shape::ConvexHull)
            {
                body.halfExtents *= glm::vec3(transform.scaleX < 0.0f ? -1.0f : 1.0f,
                                              transform.scaleY < 0.0f ? -1.0f : 1.0f,
                                              transform.scaleZ < 0.0f ? -1.0f : 1.0f);
            }
            body.center = glm::vec3(transform.scaleX * collider->centerX, transform.scaleY * collider->centerY,
                                    transform.scaleZ * collider->centerZ);
            body.friction = collider->friction;
            body.restitution = collider->restitution;
            body.layer = LayerIndex(physics, collider->layer);
            body.isTrigger = collider->isTrigger;
        }
        else
        {
            body.shape = PhysicsBody::Shape::None;
            body.halfExtents = scale;
        }

        if (rigidbody != nullptr)
        {
            body.motion = rigidbody->isKinematic ? PhysicsBody::Motion::Kinematic : PhysicsBody::Motion::Dynamic;
            body.mass = rigidbody->mass;
            body.isContinuous = rigidbody->collisionDetection == "continuous";
            body.velocity = glm::vec3(rigidbody->velocityX, rigidbody->velocityY, rigidbody->velocityZ);
            body.angularVelocity = glm::vec3(rigidbody->angularVelocityX, rigidbody->angularVelocityY,
                                             rigidbody->angularVelocityZ);
            body.useGravity = rigidbody->useGravity;
            body.linearDamping = rigidbody->linearDamping;
            body.angularDamping = rigidbody->angularDamping;
            body.freezePosition[0] = rigidbody->freezePositionX;
            body.freezePosition[1] = rigidbody->freezePositionY;
            body.freezePosition[2] = rigidbody->freezePositionZ;
            body.freezeRotation[0] = rigidbody->freezeRotationX;
            body.freezeRotation[1] = rigidbody->freezeRotationY;
            body.freezeRotation[2] = rigidbody->freezeRotationZ;
            if (vehicle != nullptr)
            {
                body.centerOfMass = glm::vec3(vehicle->spec.centerOfMassX, vehicle->spec.centerOfMassY,
                                              vehicle->spec.centerOfMassZ);
                body.inertiaScale = vehicle->spec.inertiaScale;
            }
        }
        return body;
    }

    // What a body must be made again for.
    bool IsSameBuild(const PhysicsBody& first, const PhysicsBody& second)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            if (first.freezePosition[axis] != second.freezePosition[axis] ||
                first.freezeRotation[axis] != second.freezeRotation[axis])
            {
                return false;
            }
        }
        return first.parts == second.parts && first.pointsKey == second.pointsKey &&
               first.isTrigger == second.isTrigger && first.isContinuous == second.isContinuous &&
               (first.points == nullptr) == (second.points == nullptr) && first.shape == second.shape &&
               first.halfExtents == second.halfExtents &&
               first.center == second.center && first.layer == second.layer && first.motion == second.motion &&
               first.mass == second.mass && first.centerOfMass == second.centerOfMass &&
               first.inertiaScale == second.inertiaScale;
    }

    // The same place to within rounding. A child body's Transform is worked
    // back from its parent's and out again every step, which moves its last
    // bits: that is not a write, and must not read as a teleport.
    bool IsSamePose(const PhysicsBody& first, const PhysicsBody& second)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            float tolerance = 1e-5f * (1.0f + std::abs(second.position[axis]));
            if (std::abs(first.position[axis] - second.position[axis]) > tolerance)
            {
                return false;
            }
        }
        return std::abs(glm::dot(first.rotation, second.rotation)) >= 1.0f - 1e-6f;
    }

    bool IsSame(const TransformComponent& first, const TransformComponent& second)
    {
        return first.x == second.x && first.y == second.y && first.z == second.z &&
               first.rotation.x == second.rotation.x && first.rotation.y == second.rotation.y &&
               first.rotation.z == second.rotation.z && first.rotation.w == second.rotation.w &&
               first.scaleX == second.scaleX && first.scaleY == second.scaleY && first.scaleZ == second.scaleZ;
    }

    bool IsSame(const ColliderComponent& first, const ColliderComponent& second)
    {
        return first.sizeX == second.sizeX && first.sizeY == second.sizeY && first.sizeZ == second.sizeZ &&
               first.centerX == second.centerX && first.centerY == second.centerY &&
               first.centerZ == second.centerZ && first.friction == second.friction &&
               first.restitution == second.restitution && first.shape == second.shape &&
               first.layer == second.layer && first.mesh == second.mesh && first.isTrigger == second.isTrigger;
    }

    bool IsSame(const RigidbodyComponent& first, const RigidbodyComponent& second)
    {
        return first.collisionDetection == second.collisionDetection && first.velocityX == second.velocityX &&
               first.velocityY == second.velocityY &&
               first.velocityZ == second.velocityZ && first.angularVelocityX == second.angularVelocityX &&
               first.angularVelocityY == second.angularVelocityY &&
               first.angularVelocityZ == second.angularVelocityZ && first.mass == second.mass &&
               first.isKinematic == second.isKinematic && first.useGravity == second.useGravity &&
               first.linearDamping == second.linearDamping && first.angularDamping == second.angularDamping &&
               first.freezePositionX == second.freezePositionX && first.freezePositionY == second.freezePositionY &&
               first.freezePositionZ == second.freezePositionZ && first.freezeRotationX == second.freezeRotationX &&
               first.freezeRotationY == second.freezeRotationY && first.freezeRotationZ == second.freezeRotationZ;
    }

    // Nothing of the entity's was written since it and its body last agreed.
    bool IsUntouched(const PhysicsBodyComponent& held, const TransformComponent& transform,
                     const ColliderComponent* collider, const RigidbodyComponent* rigidbody)
    {
        if (held.hadCollider != (collider != nullptr) || held.hadRigidbody != (rigidbody != nullptr) ||
            !IsSame(transform, held.transformSeen))
        {
            return false;
        }
        if (collider != nullptr && !IsSame(*collider, held.colliderSeen))
        {
            return false;
        }
        return rigidbody == nullptr || IsSame(*rigidbody, held.rigidbodySeen);
    }

    void Remember(PhysicsBodyComponent& held, const TransformComponent& transform, const ColliderComponent* collider,
                  const RigidbodyComponent* rigidbody)
    {
        held.transformSeen = transform;
        held.hadCollider = collider != nullptr;
        held.hadRigidbody = rigidbody != nullptr;
        if (collider != nullptr)
        {
            held.colliderSeen = *collider;
        }
        if (rigidbody != nullptr)
        {
            held.rigidbodySeen = *rigidbody;
        }
    }

    void SyncOne(entt::registry& registry, PhysicsWorld& world, entt::entity entity, const PhysicsBody& described,
                 float stepSeconds)
    {
        PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
        if (held == nullptr)
        {
            PhysicsBodyComponent made;
            made.body = world.Add(described);
            made.seen = described;
            if (made.body != 0)
            {
                registry.emplace<PhysicsBodyComponent>(entity, made);
            }
            return;
        }

        PhysicsBody& seen = held->seen;
        if (!IsSameBuild(described, seen) || described.owner != seen.owner)
        {
            // A dynamic body made kinematic, or the other way, and nothing
            // else of its build changed: the same body, where Jolt allows it,
            // so its joints, its vehicle and its touches are kept.
            PhysicsBody asItWas = described;
            asItWas.motion = seen.motion;
            bool isMotionAlone = described.owner == seen.owner && described.motion != seen.motion &&
                                 IsSameBuild(asItWas, seen);
            if (!isMotionAlone || !world.SetMotion(held->body, described))
            {
                world.Replace(held->body, described);
                seen = described;
                return;
            }
            seen.motion = described.motion;
            seen.velocity = (described.motion == PhysicsBody::Motion::Dynamic) ? described.velocity : glm::vec3(0.0f);
            seen.angularVelocity = (described.motion == PhysicsBody::Motion::Dynamic) ? described.angularVelocity
                                                                                      : glm::vec3(0.0f);
        }

        if (!IsSamePose(described, seen))
        {
            if (described.motion == PhysicsBody::Motion::Kinematic)
            {
                world.MoveTo(held->body, described.position, described.rotation, stepSeconds);
            }
            else
            {
                world.SetPose(held->body, described.position, described.rotation);
            }
            seen.position = described.position;
            seen.rotation = described.rotation;
        }

        if (described.motion == PhysicsBody::Motion::Dynamic &&
            (described.velocity != seen.velocity || described.angularVelocity != seen.angularVelocity))
        {
            world.SetVelocity(held->body, described.velocity, described.angularVelocity);
        }
        seen.velocity = described.velocity;
        seen.angularVelocity = described.angularVelocity;

        if (described.friction != seen.friction || described.restitution != seen.restitution)
        {
            world.SetMaterial(held->body, described.friction, described.restitution);
            seen.friction = described.friction;
            seen.restitution = described.restitution;
        }

        if (described.useGravity != seen.useGravity || described.linearDamping != seen.linearDamping ||
            described.angularDamping != seen.angularDamping)
        {
            world.SetMotionSettings(held->body, described.useGravity, described.linearDamping,
                                    described.angularDamping);
            seen.useGravity = described.useGravity;
            seen.linearDamping = described.linearDamping;
            seen.angularDamping = described.angularDamping;
        }
    }
}

int SceneBodies::LayerIndex(const PhysicsSpec& physics, const std::string& name, bool orNone)
{
    if (name.empty() || name == kDefaultLayer)
    {
        return 0;
    }
    int index = 1;
    for (const std::string& layer : physics.layers)
    {
        if (layer == kDefaultLayer)
        {
            continue;
        }
        if (layer == name)
        {
            return (index < PhysicsWorld::MaximumLayers) ? index : 0;
        }
        ++index;
    }
    return orNone ? -1 : 0;
}

void SceneBodies::UseSettings(PhysicsWorld& world, const PhysicsSpec& physics)
{
    world.SetGravity(glm::vec3(physics.gravityX, physics.gravityY, physics.gravityZ));

    std::vector<std::pair<int, int>> ignoredPairs;
    for (const std::pair<std::string, std::string>& ignored : physics.ignoredPairs)
    {
        ignoredPairs.emplace_back(LayerIndex(physics, ignored.first), LayerIndex(physics, ignored.second));
    }
    world.SetLayers(ignoredPairs);
}

namespace
{
    // The Colliders that are parts of another object's body (jolt-physics.md
    // M2): an object with a Collider and no Rigidbody, below an object with a
    // Rigidbody, is a shape of that nearest one's body and has none of its
    // own. Where each stands in the body's frame is worked out from the
    // objects' own Transforms down the chain, never from the world's, which
    // the solver moves and whose last bits change every step.
    struct CompoundParts
    {
        std::unordered_map<entt::entity, std::vector<PhysicsBody::Part>> byBody;
        std::unordered_set<entt::entity> partEntities;
    };

    void GatherParts(entt::registry& registry, CompoundParts& outParts)
    {
        auto& parents = registry.storage<ParentComponent>();
        if (parents.empty())
        {
            return;
        }
        auto& transforms = registry.storage<TransformComponent>();
        auto& colliders = registry.storage<ColliderComponent>();
        auto& rigidbodies = registry.storage<RigidbodyComponent>();

        for (auto&& [entity, collider] : colliders.each())
        {
            if (rigidbodies.contains(entity) || !parents.contains(entity))
            {
                continue;
            }
            // Up to the nearest object with a Rigidbody, composing each
            // object's own Transform on the way: `below` is the part in the
            // frame of `above`, scale and all.
            std::vector<TransformComponent> chain;
            entt::entity above = entity;
            entt::entity body = entt::null;
            for (int depth = 0; depth < 64 && parents.contains(above); ++depth)
            {
                const ParentComponent& link = parents.get(above);
                if (link.parent == entt::null || !registry.valid(link.parent))
                {
                    break;
                }
                chain.push_back(link.local);
                above = link.parent;
                if (rigidbodies.contains(above))
                {
                    body = above;
                    break;
                }
            }
            if (body == entt::null || !transforms.contains(body))
            {
                continue;
            }

            // The body's frame has its place and turn and none of its scale.
            const TransformComponent& bodyWorld = transforms.get(body);
            TransformComponent placed;
            placed.scaleX = bodyWorld.scaleX;
            placed.scaleY = bodyWorld.scaleY;
            placed.scaleZ = bodyWorld.scaleZ;
            for (auto link = chain.rbegin(); link != chain.rend(); ++link)
            {
                placed = TransformHierarchy::Compose(placed, *link);
            }

            PhysicsBody::Part part;
            part.shape = ShapeNamed(collider.shape);
            part.halfExtents = glm::abs(glm::vec3(placed.scaleX * collider.sizeX, placed.scaleY * collider.sizeY,
                                                  placed.scaleZ * collider.sizeZ));
            part.rotation = RotationMath::ToQuat(placed.rotation);
            part.position = glm::vec3(placed.x, placed.y, placed.z) +
                            part.rotation * glm::vec3(placed.scaleX * collider.centerX,
                                                      placed.scaleY * collider.centerY,
                                                      placed.scaleZ * collider.centerZ);
            outParts.byBody[body].push_back(part);
            outParts.partEntities.insert(entity);
        }
    }
}

namespace
{
    const std::string kHeightfieldShape = "heightfield";

    PhysicsWorld::Ground GroundOf(entt::entity entity, const Heightfield& heightfield, const ColliderComponent& collider,
                                  const PhysicsSpec& physics)
    {
        const HeightfieldSpec& spec = heightfield.Spec();
        PhysicsWorld::Ground ground;
        ground.samples = heightfield.Samples().data();
        ground.samplesX = spec.samplesX;
        ground.samplesZ = spec.samplesZ;
        ground.sampleMetres = spec.sampleMetres;
        ground.originX = spec.originX;
        ground.originZ = spec.originZ;
        ground.lowest = spec.lowest;
        ground.range = spec.range;
        ground.friction = collider.friction;
        ground.restitution = collider.restitution;
        ground.layer = LayerIndex(physics, collider.layer);
        ground.owner = static_cast<std::uint64_t>(entt::to_integral(entity));
        return ground;
    }
}

namespace
{
    constexpr float kDegreesToRadians = 3.14159265358979f / 180.0f;

    // The vehicles made to agree with their components, once the bodies
    // are: made for a chassis with a body and wheels below it, and again
    // when its spec, its body or any wheel of it changed.
    void SyncVehicles(entt::registry& registry, PhysicsWorld& world)
    {
        auto& vehicles = registry.storage<VehicleComponent>();
        auto& wheels = registry.storage<WheelComponent>();
        auto& made = registry.storage<PhysicsVehicleComponent>();
        auto& bodies = registry.storage<PhysicsBodyComponent>();
        auto& parents = registry.storage<ParentComponent>();
        auto& transforms = registry.storage<TransformComponent>();

        std::vector<entt::entity> orphaned;
        for (auto&& [entity, held] : made.each())
        {
            if (!vehicles.contains(entity))
            {
                world.RemoveVehicle(held.vehicle);
                orphaned.push_back(entity);
            }
        }
        for (entt::entity entity : orphaned)
        {
            registry.remove<PhysicsVehicleComponent>(entity);
        }

        // Each chassis' wheels: its child objects with a Wheel. Where each
        // hangs from is its own Transform under the chassis as first seen.
        std::unordered_map<entt::entity, std::vector<entt::entity>> wheelsOf;
        for (auto&& [entity, wheel] : wheels.each())
        {
            if (!parents.contains(entity))
            {
                continue;
            }
            ParentComponent& link = parents.get(entity);
            if (link.parent == entt::null || !vehicles.contains(link.parent))
            {
                continue;
            }
            if (!wheel.hasAttachment)
            {
                wheel.attachment = link.local;
                wheel.hasAttachment = true;
            }
            wheelsOf[link.parent].push_back(entity);
        }

        std::vector<std::pair<entt::entity, PhysicsVehicleComponent>> fresh;
        for (auto&& [entity, component] : vehicles.each())
        {
            PhysicsWorld::BodyId body = bodies.contains(entity) ? bodies.get(entity).body : 0;
            std::vector<entt::entity>& ownWheels = wheelsOf[entity];
            std::vector<WheelSpec> specs;
            for (entt::entity wheel : ownWheels)
            {
                specs.push_back(wheels.get(wheel).spec);
            }
            // A vehicle is a dynamic body's: while its chassis is kinematic
            // (a game showing it where another machine has it) there is
            // none, its wheels are the game's to place, and it is made
            // again when the chassis is dynamic again.
            bool isPossible = body != 0 && !ownWheels.empty() && transforms.contains(entity) &&
                              bodies.get(entity).seen.motion == PhysicsBody::Motion::Dynamic;

            PhysicsVehicleComponent* held = made.contains(entity) ? &made.get(entity) : nullptr;
            if (held != nullptr && isPossible && held->vehicle != 0 && world.HasVehicle(held->vehicle) &&
                held->body == body && held->seen == component.spec && held->wheels == ownWheels &&
                held->wheelsSeen == specs)
            {
                continue;
            }
            if (held != nullptr)
            {
                world.RemoveVehicle(held->vehicle);
                held->vehicle = 0;
            }
            if (!isPossible)
            {
                continue;
            }

            const TransformComponent& chassis = transforms.get(entity);
            PhysicsWorld::Vehicle vehicle;
            vehicle.body = body;
            vehicle.maxEngineTorque = component.spec.maxEngineTorque;
            vehicle.maxBrakeTorque = component.spec.maxBrakeTorque;
            vehicle.maxSteerRadians = component.spec.maxSteerAngle * kDegreesToRadians;
            vehicle.ackermann = component.spec.ackermann;
            vehicle.maxLeanRadians = component.spec.maxLeanAngle * kDegreesToRadians;
            vehicle.topSpeed = component.spec.topSpeed;
            vehicle.fullTorqueTo = component.spec.fullTorqueTo;
            vehicle.torqueAtTopSpeed = component.spec.torqueAtTopSpeed;
            vehicle.reverseSpeed = component.spec.reverseSpeed;
            vehicle.drag = component.spec.drag;
            vehicle.rollingDrag = component.spec.rollingDrag;
            vehicle.layer = bodies.get(entity).seen.layer;
            for (entt::entity wheelEntity : ownWheels)
            {
                const WheelComponent& wheel = wheels.get(wheelEntity);
                PhysicsWorld::Vehicle::Wheel hung;
                // In the chassis' frame, which has its place and turn and
                // none of its scale.
                hung.position = glm::vec3(chassis.scaleX * wheel.attachment.x, chassis.scaleY * wheel.attachment.y,
                                          chassis.scaleZ * wheel.attachment.z);
                hung.radius = wheel.spec.radius;
                hung.width = wheel.spec.width;
                hung.suspensionLength = wheel.spec.suspensionLength;
                hung.suspensionFrequency = wheel.spec.suspensionFrequency;
                hung.suspensionDamping = wheel.spec.suspensionDamping;
                hung.steers = wheel.spec.steers;
                hung.drives = wheel.spec.drives;
                hung.gripAlong = wheel.spec.gripAlong;
                hung.slideAlong = wheel.spec.slideAlong;
                hung.gripAcross = wheel.spec.gripAcross;
                hung.slideAcross = wheel.spec.slideAcross;
                hung.gripDegrees = wheel.spec.gripAngle;
                hung.slideDegrees = wheel.spec.slideAngle;
                hung.antiRoll = wheel.spec.antiRoll;
                hung.brake = wheel.spec.brake;
                hung.handBrake = wheel.spec.handBrake;
                vehicle.wheels.push_back(hung);
            }

            PhysicsVehicleComponent now;
            now.vehicle = world.AddVehicle(vehicle);
            now.body = body;
            now.seen = component.spec;
            now.wheels = ownWheels;
            now.wheelsSeen = specs;
            if (held != nullptr)
            {
                *held = now;
            }
            else
            {
                fresh.emplace_back(entity, now);
            }
        }
        for (const std::pair<entt::entity, PhysicsVehicleComponent>& entry : fresh)
        {
            registry.emplace<PhysicsVehicleComponent>(entry.first, entry.second);
        }
    }

    // The characters made to agree with their components: made, made again
    // when what they are built from changed, and put where a Transform
    // written since the last step says.
    void SyncCharacters(entt::registry& registry, PhysicsWorld& world, const PhysicsSpec& physics)
    {
        auto& characters = registry.storage<CharacterControllerComponent>();
        auto& made = registry.storage<PhysicsCharacterComponent>();
        auto& transforms = registry.storage<TransformComponent>();

        std::vector<entt::entity> orphaned;
        for (auto&& [entity, held] : made.each())
        {
            (void)held;
            if (!characters.contains(entity) || !transforms.contains(entity))
            {
                orphaned.push_back(entity);
            }
        }
        for (entt::entity entity : orphaned)
        {
            registry.remove<PhysicsCharacterComponent>(entity);
        }

        std::vector<std::pair<entt::entity, PhysicsCharacterComponent>> fresh;
        for (auto&& [entity, component] : characters.each())
        {
            if (!transforms.contains(entity))
            {
                continue;
            }
            const TransformComponent& transform = transforms.get(entity);
            glm::vec3 scale(std::abs(transform.scaleX), std::abs(transform.scaleY), std::abs(transform.scaleZ));
            PhysicsCharacterComponent* held = made.contains(entity) ? &made.get(entity) : nullptr;
            if (held != nullptr && held->seen.IsSameButClimb(component.spec) && held->scaleSeen == scale)
            {
                // Its slope and its step are taken where it stands.
                if (!(held->seen == component.spec))
                {
                    world.SetCharacterClimb(held->character, component.spec.slopeLimit * kDegreesToRadians,
                                            component.spec.stepHeight);
                    held->seen = component.spec;
                }
                if (!IsSame(transform, held->transformSeen))
                {
                    // Put somewhere else, it is not drawn between where it
                    // was and where it was put; turned, it is where it was.
                    if (transform.x != held->transformSeen.x || transform.y != held->transformSeen.y ||
                        transform.z != held->transformSeen.z)
                    {
                        world.SetCharacterPosition(held->character, glm::vec3(transform.x, transform.y, transform.z));
                        held->movedInStep = 0;
                        held->isShownBetween = false;
                    }
                    held->transformSeen = transform;
                }
                continue;
            }
            if (held != nullptr)
            {
                world.RemoveCharacter(held->character);
            }
            PhysicsWorld::Character character;
            character.position = glm::vec3(transform.x, transform.y, transform.z);
            character.radius = std::max(scale.x, scale.z);
            character.halfHeight = std::max(scale.y, character.radius);
            character.slopeLimitRadians = component.spec.slopeLimit * kDegreesToRadians;
            character.stepHeight = component.spec.stepHeight;
            character.mass = component.spec.mass;
            character.pushForce = component.spec.pushForce;
            character.layer = LayerIndex(physics, component.spec.layer);
            character.bodyLayer = component.spec.bodyLayer.empty() ? -1
                                                                   : LayerIndex(physics, component.spec.bodyLayer);
            character.owner = static_cast<std::uint64_t>(entt::to_integral(entity));

            PhysicsCharacterComponent now;
            now.character = world.AddCharacter(character);
            now.body = world.CharacterBody(now.character);
            now.seen = component.spec;
            now.scaleSeen = scale;
            now.transformSeen = transform;
            if (held != nullptr)
            {
                *held = now;
            }
            else
            {
                fresh.emplace_back(entity, now);
            }
        }
        for (const std::pair<entt::entity, PhysicsCharacterComponent>& entry : fresh)
        {
            registry.emplace<PhysicsCharacterComponent>(entry.first, entry.second);
        }
    }

    // The joints made to agree with their components, once the bodies are.
    void SyncJoints(entt::registry& registry, PhysicsWorld& world, const SceneBodies::NameSource& named)
    {
        auto& joints = registry.storage<JointComponent>();
        auto& made = registry.storage<PhysicsJointComponent>();
        auto& bodies = registry.storage<PhysicsBodyComponent>();
        auto& transforms = registry.storage<TransformComponent>();

        // A joint whose component is gone goes.
        std::vector<entt::entity> orphaned;
        for (auto&& [entity, held] : made.each())
        {
            if (!joints.contains(entity))
            {
                world.RemoveJoint(held.joint);
                orphaned.push_back(entity);
            }
        }
        for (entt::entity entity : orphaned)
        {
            registry.remove<PhysicsJointComponent>(entity);
        }

        std::vector<std::pair<entt::entity, PhysicsJointComponent>> fresh;
        for (auto&& [entity, component] : joints.each())
        {
            const JointSpec& spec = component.spec;
            PhysicsWorld::BodyId first = bodies.contains(entity) ? bodies.get(entity).body : 0;
            entt::entity other = entt::null;
            if (!spec.connectedTo.empty() && named)
            {
                other = named(spec.connectedTo);
            }
            PhysicsWorld::BodyId second = (other != entt::null && bodies.contains(other)) ? bodies.get(other).body : 0;
            bool isPossible = first != 0 && transforms.contains(entity) && (spec.connectedTo.empty() || second != 0);

            PhysicsJointComponent* held = made.contains(entity) ? &made.get(entity) : nullptr;
            if (held != nullptr && isPossible && held->joint != 0 && world.HasJoint(held->joint) &&
                held->seen == spec && held->first == first && held->second == second)
            {
                continue;
            }
            if (held != nullptr)
            {
                world.RemoveJoint(held->joint);
                held->joint = 0;
            }
            if (!isPossible)
            {
                continue;
            }

            const TransformComponent& transform = transforms.get(entity);
            glm::quat turn = RotationMath::ToQuat(transform.rotation);
            PhysicsWorld::Joint joint;
            joint.first = first;
            joint.second = second;
            joint.anchor = glm::vec3(transform.x, transform.y, transform.z) +
                           turn * glm::vec3(transform.scaleX * spec.anchorX, transform.scaleY * spec.anchorY,
                                            transform.scaleZ * spec.anchorZ);
            joint.axis = turn * glm::vec3(spec.axisX, spec.axisY, spec.axisZ);
            joint.otherAnchor = glm::vec3(spec.connectedAnchorX, spec.connectedAnchorY, spec.connectedAnchorZ);
            if (other != entt::null && transforms.contains(other))
            {
                const TransformComponent& otherTransform = transforms.get(other);
                joint.otherAnchor = glm::vec3(otherTransform.x, otherTransform.y, otherTransform.z) +
                                    RotationMath::ToQuat(otherTransform.rotation) *
                                        glm::vec3(otherTransform.scaleX * spec.connectedAnchorX,
                                                  otherTransform.scaleY * spec.connectedAnchorY,
                                                  otherTransform.scaleZ * spec.connectedAnchorZ);
            }
            joint.hasLimits = spec.hasLimits;
            joint.minimum = spec.minimum;
            joint.maximum = spec.maximum;
            joint.motorSpeed = spec.motorSpeed;
            joint.motorForce = spec.motorForce;
            joint.spring = spec.spring;
            joint.damping = spec.damping;
            joint.kind = PhysicsWorld::Joint::Kind::Fixed;
            if (spec.kind == "hinge")
            {
                joint.kind = PhysicsWorld::Joint::Kind::Hinge;
                joint.minimum = spec.minimum * kDegreesToRadians;
                joint.maximum = spec.maximum * kDegreesToRadians;
                joint.motorSpeed = spec.motorSpeed * kDegreesToRadians;
            }
            else if (spec.kind == "slider")
            {
                joint.kind = PhysicsWorld::Joint::Kind::Slider;
            }
            else if (spec.kind == "distance")
            {
                joint.kind = PhysicsWorld::Joint::Kind::Distance;
            }
            else if (spec.kind == "ball")
            {
                // Its rest: the same axis and the same up in both.
                joint.kind = PhysicsWorld::Joint::Kind::Ball;
                glm::vec3 axis(spec.axisX, spec.axisY, spec.axisZ);
                axis = (glm::length(axis) > 1.0e-6f) ? glm::normalize(axis) : glm::vec3(0.0f, 1.0f, 0.0f);
                glm::vec3 up = glm::vec3(0.0f, 1.0f, 0.0f) - axis * axis.y;
                up = (glm::length(up) > 1.0e-3f) ? glm::normalize(up)
                                                 : glm::normalize(glm::vec3(0.0f, 0.0f, 1.0f) - axis * axis.z);
                glm::quat otherTurn(1.0f, 0.0f, 0.0f, 0.0f);
                if (other != entt::null && transforms.contains(other))
                {
                    otherTurn = RotationMath::ToQuat(transforms.get(other).rotation);
                }
                joint.axis = turn * axis;
                joint.up = turn * up;
                joint.otherAxis = otherTurn * axis;
                joint.otherUp = otherTurn * up;
                joint.minimum = spec.minimum * kDegreesToRadians;
                joint.maximum = spec.maximum * kDegreesToRadians;
                joint.swingAside = spec.swingAside * kDegreesToRadians;
                joint.swingUp = spec.swingUp * kDegreesToRadians;
            }

            PhysicsJointComponent now;
            now.joint = world.AddJoint(joint);
            now.seen = spec;
            now.first = first;
            now.second = second;
            if (held != nullptr)
            {
                *held = now;
            }
            else
            {
                fresh.emplace_back(entity, now);
            }
        }
        for (const std::pair<entt::entity, PhysicsJointComponent>& entry : fresh)
        {
            registry.emplace<PhysicsJointComponent>(entry.first, entry.second);
        }
    }
}

void SceneBodies::SyncIn(entt::registry& registry, PhysicsWorld& world, const PhysicsSpec& physics,
                         float stepSeconds, const PointsSource& points, const NameSource& named)
{
    auto& heightfields = registry.storage<HeightfieldComponent>();
    // An object with a CharacterController is its character, and no body.
    auto& walkers = registry.storage<CharacterControllerComponent>();

    // A hull's or a mesh's corners into its description.
    auto withPoints = [&points](entt::entity entity, const ColliderComponent* collider, PhysicsBody& described)
    {
        if (described.shape != PhysicsBody::Shape::ConvexHull && described.shape != PhysicsBody::Shape::Mesh)
        {
            return false;
        }
        if (collider != nullptr && points)
        {
            points(entity, *collider, described.points, described.pointsKey);
        }
        return true;
    };

    CompoundParts compound;
    GatherParts(registry, compound);
    auto partsOf = [&compound](entt::entity entity) -> const std::vector<PhysicsBody::Part>*
    {
        auto found = compound.byBody.find(entity);
        return (found != compound.byBody.end()) ? &found->second : nullptr;
    };

    // The four pools, looked up once: the registry finds a component's pool
    // by its type at every call, which for every body every substep costs
    // more than everything else here.
    auto& held = registry.storage<PhysicsBodyComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    auto& colliders = registry.storage<ColliderComponent>();
    auto& rigidbodies = registry.storage<RigidbodyComponent>();
    auto& chassis = registry.storage<VehicleComponent>();

    // Every body there is: passed over when nothing of its entity's was
    // written, made to agree when something was, and gone when its entity has
    // neither a Collider nor a Rigidbody any more.
    std::vector<entt::entity> bare;
    for (auto&& [entity, body] : held.each())
    {
        const TransformComponent* transform = transforms.contains(entity) ? &transforms.get(entity) : nullptr;
        const ColliderComponent* collider = colliders.contains(entity) ? &colliders.get(entity) : nullptr;
        const RigidbodyComponent* rigidbody = rigidbodies.contains(entity) ? &rigidbodies.get(entity) : nullptr;
        if (transform == nullptr || (collider == nullptr && rigidbody == nullptr) ||
            compound.partEntities.count(entity) != 0 || walkers.contains(entity))
        {
            bare.push_back(entity);
            continue;
        }
        // A ground of a heightfield's samples: gone when its Collider is no
        // longer one or the heightfield is another (and made again below),
        // and otherwise only what was written into the samples is taken in.
        bool wantsGround = collider != nullptr && collider->shape == kHeightfieldShape;
        if (body.isGround || wantsGround)
        {
            const HeightfieldComponent* field = heightfields.contains(entity) ? &heightfields.get(entity) : nullptr;
            if (!body.isGround || !wantsGround || field == nullptr || field->heightfield != body.ground)
            {
                bare.push_back(entity);
                continue;
            }
            HeightfieldRectangle written;
            if (body.ground->TakeColliderChange(written))
            {
                world.UpdateGround(body.body, GroundOf(entity, *body.ground, *collider, physics), written.minX,
                                   written.minZ, written.maxX, written.maxZ);
            }
            if (collider->friction != body.colliderSeen.friction ||
                collider->restitution != body.colliderSeen.restitution)
            {
                world.SetMaterial(body.body, collider->friction, collider->restitution);
            }
            body.colliderSeen = *collider;
            continue;
        }

        // A Transform that still holds the pose a frame was drawn at between
        // two steps (ShowBetween) was not written: the body is where the step
        // left it. So a world whose bodies are held while its frames go on
        // (SceneService::HoldBodies) is made to agree with no pose put back
        // and none taken for a teleport.
        const TransformComponent& placed = (body.isShownBetween && IsSame(*transform, body.shown)) ? body.transformSeen
                                                                                                  : *transform;

        // A body of several objects is described anew each time: which of
        // them changed is not this entity's to know.
        const std::vector<PhysicsBody::Part>* parts = partsOf(entity);
        // A Vehicle's weight is its chassis' body's: a centre of mass or an
        // inertia written to its spec is this body's to take in.
        const VehicleComponent* vehicle = chassis.contains(entity) ? &chassis.get(entity) : nullptr;
        bool isWeightSeen =
            (vehicle == nullptr || rigidbody == nullptr)
                ? (body.seen.centerOfMass == glm::vec3(0.0f) && body.seen.inertiaScale == 1.0f)
                : (body.seen.centerOfMass == glm::vec3(vehicle->spec.centerOfMassX, vehicle->spec.centerOfMassY,
                                                       vehicle->spec.centerOfMassZ) &&
                   body.seen.inertiaScale == vehicle->spec.inertiaScale);
        if (parts == nullptr && body.seen.parts.empty() && !body.isOfPoints && isWeightSeen &&
            IsUntouched(body, placed, collider, rigidbody))
        {
            continue;
        }
        PhysicsBody described = Describe(entity, placed, collider, rigidbody, physics, vehicle);
        body.isOfPoints = withPoints(entity, collider, described);
        if (parts != nullptr)
        {
            described.parts = *parts;
        }
        // `placed` may be the body's own remembered Transform: copied, since
        // what is remembered is written through it.
        TransformComponent remembered = placed;
        SyncOne(registry, world, entity, described, stepSeconds);
        Remember(body, remembered, collider, rigidbody);
    }
    for (entt::entity entity : bare)
    {
        registry.remove<PhysicsBodyComponent>(entity);
    }

    // And every entity that should have one and has not yet: with a
    // Collider first, then with a Rigidbody alone.
    std::vector<entt::entity> unmade;
    for (auto&& [entity, collider] : colliders.each())
    {
        (void)collider;
        if (!held.contains(entity) && transforms.contains(entity) && compound.partEntities.count(entity) == 0 &&
            !walkers.contains(entity))
        {
            unmade.push_back(entity);
        }
    }
    for (auto&& [entity, rigidbody] : rigidbodies.each())
    {
        (void)rigidbody;
        if (!held.contains(entity) && !colliders.contains(entity) && transforms.contains(entity) &&
            !walkers.contains(entity))
        {
            unmade.push_back(entity);
        }
    }
    for (entt::entity entity : unmade)
    {
        const TransformComponent& transform = transforms.get(entity);
        const ColliderComponent* collider = colliders.contains(entity) ? &colliders.get(entity) : nullptr;
        if (collider != nullptr && collider->shape == kHeightfieldShape)
        {
            // No body until the game has given the object its heightfield.
            if (!heightfields.contains(entity) || heightfields.get(entity).heightfield == nullptr)
            {
                continue;
            }
            PhysicsBodyComponent ground;
            ground.ground = heightfields.get(entity).heightfield;
            HeightfieldRectangle taken;
            ground.ground->TakeColliderChange(taken);
            ground.body = world.AddGround(GroundOf(entity, *ground.ground, *collider, physics));
            ground.isGround = true;
            ground.colliderSeen = *collider;
            ground.seen.owner = static_cast<std::uint64_t>(entt::to_integral(entity));
            if (ground.body != 0)
            {
                registry.emplace<PhysicsBodyComponent>(entity, ground);
            }
            continue;
        }
        const RigidbodyComponent* rigidbody = rigidbodies.contains(entity) ? &rigidbodies.get(entity) : nullptr;
        PhysicsBody described = Describe(entity, transform, collider, rigidbody, physics,
                                         chassis.contains(entity) ? &chassis.get(entity) : nullptr);
        bool isOfPoints = withPoints(entity, collider, described);
        const std::vector<PhysicsBody::Part>* parts = partsOf(entity);
        if (parts != nullptr)
        {
            described.parts = *parts;
        }
        SyncOne(registry, world, entity, described, stepSeconds);
        PhysicsBodyComponent* made = registry.try_get<PhysicsBodyComponent>(entity);
        if (made != nullptr)
        {
            Remember(*made, transform, collider, rigidbody);
            made->isOfPoints = isOfPoints;
        }
    }

    if (!registry.storage<CharacterControllerComponent>().empty() ||
        !registry.storage<PhysicsCharacterComponent>().empty())
    {
        SyncCharacters(registry, world, physics);
    }

    if (!registry.storage<VehicleComponent>().empty() || !registry.storage<PhysicsVehicleComponent>().empty())
    {
        SyncVehicles(registry, world);
    }

    if (!registry.storage<JointComponent>().empty() || !registry.storage<PhysicsJointComponent>().empty())
    {
        SyncJoints(registry, world, named);
    }
}

entt::entity SceneBodies::EntityOf(const entt::registry& registry, std::uint64_t owner, PhysicsWorld::BodyId body)
{
    entt::entity entity = static_cast<entt::entity>(static_cast<entt::id_type>(owner));
    if (!registry.valid(entity))
    {
        return entt::null;
    }
    // A character is met as the body it carries.
    const PhysicsCharacterComponent* walker = registry.try_get<PhysicsCharacterComponent>(entity);
    if (walker != nullptr && walker->body == body && body != 0)
    {
        return entity;
    }
    // A limp figure as any of its limbs.
    const RagdollComponent* limp = registry.try_get<RagdollComponent>(entity);
    if (limp != nullptr && std::find(limp->bodies.begin(), limp->bodies.end(), body) != limp->bodies.end())
    {
        return entity;
    }
    const PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
    if (held == nullptr || held->body != body)
    {
        return entt::null;
    }
    return entity;
}

namespace
{
    void TakeLimbs(const std::vector<PhysicsWorld::State>& limbs, std::vector<PhysicsWorld::LimbPlace>& outPlaces)
    {
        outPlaces.resize(limbs.size());
        for (size_t index = 0; index < limbs.size(); ++index)
        {
            outPlaces[index].position = limbs[index].position;
            outPlaces[index].rotation = limbs[index].rotation;
        }
    }
}

bool SceneBodies::StartRagdoll(entt::registry& registry, PhysicsWorld& world, const PhysicsSpec& physics,
                               entt::entity entity, const MeshRig& rig, const std::vector<glm::mat4>& nodeMatrices,
                               const RagdollSpec& spec, const RagdollThrow& thrown, std::string& outProblem)
{
    const TransformComponent* transform = registry.try_get<TransformComponent>(entity);
    if (transform == nullptr)
    {
        outProblem = "it has no Transform";
        return false;
    }
    glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(transform->x, transform->y, transform->z));
    model = model * glm::mat4_cast(RotationMath::ToQuat(transform->rotation));
    model = glm::scale(model, glm::vec3(transform->scaleX, transform->scaleY, transform->scaleZ));

    RagdollComponent limp;
    PhysicsWorld::Ragdoll described;
    if (!RagdollPose::Bind(rig, spec, nodeMatrices, model, limp.binding, described, outProblem))
    {
        return false;
    }
    described.velocity = thrown.velocity;
    described.angularVelocity = thrown.angularVelocity;
    described.layer = LayerIndex(physics, spec.layer);
    described.owner = static_cast<std::uint64_t>(entt::to_integral(entity));
    limp.ragdoll = world.AddRagdoll(described);
    std::vector<PhysicsWorld::State> limbs;
    if (limp.ragdoll == 0 || !world.ReadRagdoll(limp.ragdoll, limbs))
    {
        outProblem = "the physics world has no room for it";
        return false;
    }
    for (const PhysicsWorld::State& limb : limbs)
    {
        limp.bodies.push_back(limb.body);
    }
    TakeLimbs(limbs, limp.now);
    limp.before = limp.now;
    registry.emplace<RagdollComponent>(entity, std::move(limp));
    return true;
}

void SceneBodies::ReadRagdolls(entt::registry& registry, PhysicsWorld& world, unsigned long long stepNumber)
{
    std::vector<PhysicsWorld::State> limbs;
    for (auto&& [entity, limp] : registry.storage<RagdollComponent>().each())
    {
        (void)entity;
        if (!world.ReadRagdoll(limp.ragdoll, limbs))
        {
            continue;
        }
        limp.before.swap(limp.now);
        TakeLimbs(limbs, limp.now);
        limp.movedInStep = stepNumber;
        limp.shownShare = 1.0f;
    }
}

void SceneBodies::ShowRagdollsBetween(entt::registry& registry, float alpha, unsigned long long stepNumber)
{
    for (auto&& [entity, limp] : registry.storage<RagdollComponent>().each())
    {
        (void)entity;
        limp.shownShare = (limp.movedInStep == stepNumber) ? std::min(std::max(alpha, 0.0f), 1.0f) : 1.0f;
    }
}

std::vector<PhysicsWorld::LimbPlace> SceneBodies::ShownLimbs(const RagdollComponent& limp)
{
    std::vector<PhysicsWorld::LimbPlace> shown = limp.now;
    if (limp.shownShare >= 1.0f || limp.before.size() != limp.now.size())
    {
        return shown;
    }
    for (size_t index = 0; index < shown.size(); ++index)
    {
        shown[index].position = glm::mix(limp.before[index].position, limp.now[index].position, limp.shownShare);
        shown[index].rotation =
            glm::normalize(glm::slerp(limp.before[index].rotation, limp.now[index].rotation, limp.shownShare));
    }
    return shown;
}

void SceneBodies::Place(entt::registry& registry, PhysicsWorld& world, entt::entity entity)
{
    PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
    const TransformComponent* transform = registry.try_get<TransformComponent>(entity);
    // A character is put at the place alone, and is there at once.
    PhysicsCharacterComponent* walker = registry.try_get<PhysicsCharacterComponent>(entity);
    if (walker != nullptr && transform != nullptr)
    {
        world.SetCharacterPosition(walker->character, glm::vec3(transform->x, transform->y, transform->z));
        walker->transformSeen = *transform;
        walker->isShownBetween = false;
        walker->movedInStep = 0;
        return;
    }
    if (held == nullptr || transform == nullptr || held->isGround)
    {
        return;
    }
    glm::vec3 position(transform->x, transform->y, transform->z);
    glm::quat rotation = RotationMath::ToQuat(transform->rotation);
    world.SetPose(held->body, position, rotation);
    world.SetVehiclesDownAnew(held->body);
    held->seen.position = position;
    held->seen.rotation = rotation;
    held->transformSeen.x = transform->x;
    held->transformSeen.y = transform->y;
    held->transformSeen.z = transform->z;
    held->transformSeen.rotation = transform->rotation;
    // Not drawn between where it was and where it was put.
    held->isShownBetween = false;
    held->movedInStep = 0;

    const RigidbodyComponent* rigidbody = registry.try_get<RigidbodyComponent>(entity);
    if (rigidbody == nullptr || !held->hadRigidbody || held->seen.motion != PhysicsBody::Motion::Dynamic)
    {
        return;
    }
    glm::vec3 velocity(rigidbody->velocityX, rigidbody->velocityY, rigidbody->velocityZ);
    glm::vec3 angularVelocity(rigidbody->angularVelocityX, rigidbody->angularVelocityY, rigidbody->angularVelocityZ);
    world.SetVelocity(held->body, velocity, angularVelocity);
    world.Wake(held->body);
    held->seen.velocity = velocity;
    held->seen.angularVelocity = angularVelocity;
    held->rigidbodySeen.velocityX = rigidbody->velocityX;
    held->rigidbodySeen.velocityY = rigidbody->velocityY;
    held->rigidbodySeen.velocityZ = rigidbody->velocityZ;
    held->rigidbodySeen.angularVelocityX = rigidbody->angularVelocityX;
    held->rigidbodySeen.angularVelocityY = rigidbody->angularVelocityY;
    held->rigidbodySeen.angularVelocityZ = rigidbody->angularVelocityZ;
}

void SceneBodies::GiveVelocities(entt::registry& registry, PhysicsWorld& world, entt::entity entity)
{
    PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
    const RigidbodyComponent* rigidbody = registry.try_get<RigidbodyComponent>(entity);
    if (held == nullptr || rigidbody == nullptr || held->seen.motion != PhysicsBody::Motion::Dynamic)
    {
        return;
    }
    glm::vec3 velocity(rigidbody->velocityX, rigidbody->velocityY, rigidbody->velocityZ);
    glm::vec3 angularVelocity(rigidbody->angularVelocityX, rigidbody->angularVelocityY, rigidbody->angularVelocityZ);
    if (velocity == held->seen.velocity && angularVelocity == held->seen.angularVelocity)
    {
        return;
    }
    world.SetVelocity(held->body, velocity, angularVelocity);
    held->seen.velocity = velocity;
    held->seen.angularVelocity = angularVelocity;
    held->rigidbodySeen.velocityX = rigidbody->velocityX;
    held->rigidbodySeen.velocityY = rigidbody->velocityY;
    held->rigidbodySeen.velocityZ = rigidbody->velocityZ;
    held->rigidbodySeen.angularVelocityX = rigidbody->angularVelocityX;
    held->rigidbodySeen.angularVelocityY = rigidbody->angularVelocityY;
    held->rigidbodySeen.angularVelocityZ = rigidbody->angularVelocityZ;
}

void SceneBodies::TakeVelocities(entt::registry& registry, PhysicsWorld& world, entt::entity entity)
{
    PhysicsBodyComponent* held = registry.try_get<PhysicsBodyComponent>(entity);
    RigidbodyComponent* rigidbody = registry.try_get<RigidbodyComponent>(entity);
    PhysicsWorld::State state;
    if (held == nullptr || rigidbody == nullptr || !world.Read(held->body, state))
    {
        return;
    }
    rigidbody->velocityX = state.velocity.x;
    rigidbody->velocityY = state.velocity.y;
    rigidbody->velocityZ = state.velocity.z;
    rigidbody->angularVelocityX = state.angularVelocity.x;
    rigidbody->angularVelocityY = state.angularVelocity.y;
    rigidbody->angularVelocityZ = state.angularVelocity.z;
    held->seen.velocity = state.velocity;
    held->seen.angularVelocity = state.angularVelocity;
    held->rigidbodySeen.velocityX = rigidbody->velocityX;
    held->rigidbodySeen.velocityY = rigidbody->velocityY;
    held->rigidbodySeen.velocityZ = rigidbody->velocityZ;
    held->rigidbodySeen.angularVelocityX = rigidbody->angularVelocityX;
    held->rigidbodySeen.angularVelocityY = rigidbody->angularVelocityY;
    held->rigidbodySeen.angularVelocityZ = rigidbody->angularVelocityZ;
}

void SceneBodies::SyncOut(entt::registry& registry, PhysicsWorld& world, unsigned long long stepNumber,
                          std::vector<entt::entity>* outMoved)
{
    auto& bodies = registry.storage<PhysicsBodyComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    auto& rigidbodies = registry.storage<RigidbodyComponent>();

    std::vector<PhysicsWorld::State> moved;
    world.ReadMoved(moved);
    for (const PhysicsWorld::State& state : moved)
    {
        entt::entity entity = static_cast<entt::entity>(static_cast<entt::id_type>(state.owner));
        if (!bodies.contains(entity) || !transforms.contains(entity) || !rigidbodies.contains(entity))
        {
            continue;
        }
        PhysicsBodyComponent& held = bodies.get(entity);
        if (held.body != state.body || held.seen.motion != PhysicsBody::Motion::Dynamic)
        {
            continue;
        }
        TransformComponent* transform = &transforms.get(entity);
        RigidbodyComponent* rigidbody = &rigidbodies.get(entity);
        held.previousPosition = held.seen.position;
        held.previousRotation = held.seen.rotation;
        held.movedInStep = stepNumber;

        transform->x = state.position.x;
        transform->y = state.position.y;
        transform->z = state.position.z;
        transform->rotation = RotationMath::FromQuat(state.rotation);
        rigidbody->velocityX = state.velocity.x;
        rigidbody->velocityY = state.velocity.y;
        rigidbody->velocityZ = state.velocity.z;
        rigidbody->angularVelocityX = state.angularVelocity.x;
        rigidbody->angularVelocityY = state.angularVelocity.y;
        rigidbody->angularVelocityZ = state.angularVelocity.z;

        held.seen.position = state.position;
        held.seen.rotation = RotationMath::ToQuat(transform->rotation);
        held.seen.velocity = state.velocity;
        held.seen.angularVelocity = state.angularVelocity;
        held.transformSeen = *transform;
        held.rigidbodySeen = *rigidbody;
        if (outMoved != nullptr)
        {
            outMoved->push_back(entity);
        }
    }
}

void SceneBodies::ShowBetween(entt::registry& registry, float alpha, unsigned long long stepNumber,
                              std::vector<entt::entity>& outChanged)
{
    auto& bodies = registry.storage<PhysicsBodyComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    auto& rigidbodies = registry.storage<RigidbodyComponent>();
    auto& parents = registry.storage<ParentComponent>();

    for (auto&& [entity, held] : bodies.each())
    {
        if (held.movedInStep != stepNumber || held.seen.motion != PhysicsBody::Motion::Dynamic ||
            !rigidbodies.contains(entity) || !rigidbodies.get(entity).interpolate || !transforms.contains(entity))
        {
            continue;
        }
        // A child body's Transform is its parent's to place.
        if (parents.contains(entity) && parents.get(entity).parent != entt::null)
        {
            continue;
        }
        TransformComponent& transform = transforms.get(entity);
        if (!IsSame(transform, held.transformSeen))
        {
            // Written since the step: left as written.
            continue;
        }
        glm::vec3 position = glm::mix(held.previousPosition, held.seen.position, alpha);
        glm::quat rotation = glm::normalize(glm::slerp(held.previousRotation, held.seen.rotation, alpha));
        transform.x = position.x;
        transform.y = position.y;
        transform.z = position.z;
        transform.rotation = RotationMath::FromQuat(rotation);
        held.shown = transform;
        held.isShownBetween = true;
        outChanged.push_back(entity);
    }

    // A character's place, its turn left to the game.
    auto& characters = registry.storage<PhysicsCharacterComponent>();
    for (auto&& [entity, held] : characters.each())
    {
        if (held.movedInStep != stepNumber || !transforms.contains(entity))
        {
            continue;
        }
        if (parents.contains(entity) && parents.get(entity).parent != entt::null)
        {
            continue;
        }
        TransformComponent& transform = transforms.get(entity);
        glm::vec3 stepped(held.transformSeen.x, held.transformSeen.y, held.transformSeen.z);
        if (transform.x != stepped.x || transform.y != stepped.y || transform.z != stepped.z)
        {
            // Put somewhere since the step: left as written.
            continue;
        }
        glm::vec3 position = glm::mix(held.previousPosition, stepped, alpha);
        transform.x = position.x;
        transform.y = position.y;
        transform.z = position.z;
        held.shownPosition = position;
        held.isShownBetween = true;
        outChanged.push_back(entity);
    }
}

void SceneBodies::RestoreSimulated(entt::registry& registry, std::vector<entt::entity>& outChanged)
{
    auto& bodies = registry.storage<PhysicsBodyComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    for (auto&& [entity, held] : bodies.each())
    {
        if (!held.isShownBetween)
        {
            continue;
        }
        held.isShownBetween = false;
        if (!transforms.contains(entity))
        {
            continue;
        }
        TransformComponent& transform = transforms.get(entity);
        if (IsSame(transform, held.shown))
        {
            transform = held.transformSeen;
            outChanged.push_back(entity);
        }
    }

    auto& characters = registry.storage<PhysicsCharacterComponent>();
    for (auto&& [entity, held] : characters.each())
    {
        if (!held.isShownBetween)
        {
            continue;
        }
        held.isShownBetween = false;
        if (!transforms.contains(entity))
        {
            continue;
        }
        TransformComponent& transform = transforms.get(entity);
        if (transform.x == held.shownPosition.x && transform.y == held.shownPosition.y &&
            transform.z == held.shownPosition.z)
        {
            transform.x = held.transformSeen.x;
            transform.y = held.transformSeen.y;
            transform.z = held.transformSeen.z;
            // Its turn may have been written while it was shown: kept, and
            // not taken for a placement.
            held.transformSeen = transform;
            outChanged.push_back(entity);
        }
    }
}

bool SceneBodies::StepCharacters(entt::registry& registry, PhysicsWorld& world, float stepSeconds,
                                 unsigned long long stepNumber)
{
    auto& characters = registry.storage<CharacterControllerComponent>();
    if (characters.empty())
    {
        return false;
    }
    bool hasMoved = false;
    auto& made = registry.storage<PhysicsCharacterComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    for (auto&& [entity, component] : characters.each())
    {
        if (!made.contains(entity) || !transforms.contains(entity))
        {
            continue;
        }
        PhysicsCharacterComponent& held = made.get(entity);
        PhysicsWorld::CharacterState state;
        world.MoveCharacter(held.character, glm::vec3(component.velocityX, component.velocityY, component.velocityZ),
                            component.velocityY != held.velocityYLeft, component.spec.useGravity, stepSeconds, state);
        TransformComponent& transform = transforms.get(entity);
        held.previousPosition = glm::vec3(transform.x, transform.y, transform.z);
        held.movedInStep = stepNumber;
        transform.x = state.position.x;
        transform.y = state.position.y;
        transform.z = state.position.z;
        held.transformSeen = transform;
        // The game's X and Z are what it asked for and asks again; the Y is
        // what gravity and the ground left it.
        component.velocityY = state.velocity.y;
        held.velocityYLeft = state.velocity.y;
        component.isGrounded = state.isGrounded;
        component.groundNormal = state.groundNormal;
        component.groundBody = state.groundBody;
        component.groundOwner = state.groundOwner;
        component.groundVelocity = state.groundVelocity;
        // The hardest shove of the frame's steps is kept until the next
        // frame's begin (SceneService::Step).
        if (state.shoveBody != 0 && state.shoveSpeed > component.shoveSpeed)
        {
            component.shoveBody = state.shoveBody;
            component.shoveOwner = state.shoveOwner;
            component.shoveVelocity = state.shoveVelocity;
            component.shoveSpeed = state.shoveSpeed;
        }
        hasMoved = true;
    }
    return hasMoved;
}

bool SceneBodies::ReadCharacters(entt::registry& registry, PhysicsWorld& world, float stepSeconds)
{
    auto& characters = registry.storage<CharacterControllerComponent>();
    if (characters.empty())
    {
        return false;
    }
    bool hasCarried = false;
    auto& made = registry.storage<PhysicsCharacterComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    for (auto&& [entity, component] : characters.each())
    {
        if (!made.contains(entity) || !transforms.contains(entity))
        {
            continue;
        }
        PhysicsCharacterComponent& held = made.get(entity);
        glm::vec3 position(0.0f);
        if (!world.CharacterPosition(held.character, position))
        {
            continue;
        }
        TransformComponent& transform = transforms.get(entity);
        // Only one the step itself moved: a Transform written since is a
        // placement the next sync takes.
        if (transform.x == held.transformSeen.x && transform.y == held.transformSeen.y &&
            transform.z == held.transformSeen.z &&
            (position.x != transform.x || position.y != transform.y || position.z != transform.z))
        {
            transform.x = position.x;
            transform.y = position.y;
            transform.z = position.z;
            held.transformSeen = transform;
            hasCarried = true;
        }
        if (stepSeconds > 0.0f)
        {
            component.velocity = (position - held.previousPosition) / stepSeconds;
        }
    }
    return hasCarried;
}

void SceneBodies::DriveVehicles(entt::registry& registry, PhysicsWorld& world)
{
    auto& vehicles = registry.storage<VehicleComponent>();
    auto& wheels = registry.storage<WheelComponent>();
    auto& made = registry.storage<PhysicsVehicleComponent>();
    for (auto&& [entity, held] : made.each())
    {
        if (!vehicles.contains(entity))
        {
            continue;
        }
        const VehicleComponent& vehicle = vehicles.get(entity);
        world.DriveVehicle(held.vehicle, vehicle.throttle, vehicle.steering, vehicle.brake, vehicle.handbrake);
        // And what the game says the ground is to each tyre.
        for (std::size_t index = 0; index < held.wheels.size(); ++index)
        {
            if (registry.valid(held.wheels[index]) && wheels.contains(held.wheels[index]))
            {
                const WheelComponent& wheel = wheels.get(held.wheels[index]);
                world.SetWheelGrip(held.vehicle, static_cast<int>(index), wheel.gripAlongScale, wheel.gripAcrossScale);
            }
        }
    }
}

void SceneBodies::ReadVehicles(entt::registry& registry, PhysicsWorld& world, std::vector<entt::entity>* outRead)
{
    auto& vehicles = registry.storage<VehicleComponent>();
    auto& wheels = registry.storage<WheelComponent>();
    auto& made = registry.storage<PhysicsVehicleComponent>();
    auto& parents = registry.storage<ParentComponent>();
    auto& transforms = registry.storage<TransformComponent>();
    std::vector<PhysicsWorld::WheelState> states;
    for (auto&& [entity, held] : made.each())
    {
        float speed = 0.0f;
        float sideSpeed = 0.0f;
        if (!vehicles.contains(entity) || !transforms.contains(entity) ||
            !world.ReadVehicle(held.vehicle, states, speed, &sideSpeed) || states.size() != held.wheels.size())
        {
            continue;
        }
        vehicles.get(entity).speed = speed;
        vehicles.get(entity).sideSpeed = sideSpeed;
        const TransformComponent& chassis = transforms.get(entity);
        for (std::size_t index = 0; index < states.size(); ++index)
        {
            entt::entity wheelEntity = held.wheels[index];
            if (!registry.valid(wheelEntity) || !wheels.contains(wheelEntity) || !parents.contains(wheelEntity))
            {
                continue;
            }
            // The wheel object under its chassis, where the wheel is: the
            // chassis' frame back into its own space, scale and all.
            TransformComponent& local = parents.get(wheelEntity).local;
            local.x = TransformHierarchy::DivideOrZero(states[index].position.x, chassis.scaleX);
            local.y = TransformHierarchy::DivideOrZero(states[index].position.y, chassis.scaleY);
            local.z = TransformHierarchy::DivideOrZero(states[index].position.z, chassis.scaleZ);
            local.rotation = RotationMath::FromQuat(states[index].rotation);
            WheelComponent& wheel = wheels.get(wheelEntity);
            wheel.hasContact = states[index].hasContact;
            wheel.contactPoint = states[index].contactPoint;
            wheel.contactNormal = states[index].contactNormal;
            wheel.contactBody = states[index].contactBody;
            wheel.contactOwner = states[index].contactOwner;
            wheel.pressedMetres = states[index].pressedMetres;
            wheel.slipAlong = states[index].slipAlong;
            wheel.slipAcross = states[index].slipAcross;
            wheel.angularVelocity = states[index].angularVelocity;
            wheel.steerRadians = states[index].steerRadians;
        }
        if (outRead != nullptr)
        {
            outRead->push_back(entity);
        }
    }
}
