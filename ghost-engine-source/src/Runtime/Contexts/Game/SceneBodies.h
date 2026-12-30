#pragma once

#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/RagdollPose.h"
#include "Contexts/Game/SceneSpec.h"
#include "Contexts/Game/Heightfield.h"
#include "Infrastructure/Components.h"

#include <entt/entt.hpp>

#include <functional>
#include <memory>
#include <vector>

// The body a world holds for an entity, and what the entity's components said
// when the two were last made to agree. Not part of the scene contract: never
// authored, never saved, never shown to a behaviour, made by SyncIn and gone
// with its entity (SceneService tells the world when one is destroyed).
struct PhysicsBodyComponent
{
    PhysicsWorld::BodyId body = 0;
    PhysicsBody seen;
    // The components themselves as they were then: an entity whose three are
    // what they were is passed over by SyncIn after a few compares, which is
    // every wall of a scene, every step.
    TransformComponent transformSeen;
    ColliderComponent colliderSeen;
    RigidbodyComponent rigidbodySeen;
    bool hadCollider = false;
    bool hadRigidbody = false;
    // Its shape is of a mesh's points, which may arrive, or change, with no
    // component written: it is described anew at every SyncIn.
    bool isOfPoints = false;
    // Its body is a ground of its HeightfieldComponent's samples (a Collider
    // of shape "heightfield"), and which heightfield that was.
    bool isGround = false;
    std::shared_ptr<Heightfield> ground;

    // Where the body was before the step that last moved it, and which step
    // that was: what the picture between two steps is drawn from.
    glm::vec3 previousPosition = glm::vec3(0.0f);
    glm::quat previousRotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    unsigned long long movedInStep = 0;
    // True while its Transform holds a pose between the two, for the frame
    // being drawn, and that pose: put back before anything steps or syncs.
    bool isShownBetween = false;
    TransformComponent shown;
};

// A vehicle (SceneSpec.h's VehicleSpec) with what its driver asks each step
// and how fast it goes; a wheel of one, with where it hangs from, taken from
// its own Transform under its parent when it is first seen; and the vehicle
// the world holds, with what it was made from.
struct VehicleComponent
{
    VehicleSpec spec;
    float throttle = 0.0f;
    float steering = 0.0f;
    float brake = 0.0f;
    bool handbrake = false;
    float speed = 0.0f;
    // How fast it goes to its own right, read with its speed.
    float sideSpeed = 0.0f;
};

// A wheel also carries the scale a game puts on its grip (SceneService::
// SetWheelGrip; never the spec's, so the vehicle is not made again for it)
// and what the last step read of it (PhysicsWorld::WheelState).
struct WheelComponent
{
    WheelSpec spec;
    bool hasAttachment = false;
    TransformComponent attachment;
    float gripAlongScale = 1.0f;
    float gripAcrossScale = 1.0f;
    bool hasContact = false;
    glm::vec3 contactPoint = glm::vec3(0.0f);
    glm::vec3 contactNormal = glm::vec3(0.0f, 1.0f, 0.0f);
    PhysicsWorld::BodyId contactBody = 0;
    std::uint64_t contactOwner = 0;
    float pressedMetres = 0.0f;
    float slipAlong = 0.0f;
    float slipAcross = 0.0f;
    float angularVelocity = 0.0f;
    float steerRadians = 0.0f;
};

struct PhysicsVehicleComponent
{
    PhysicsWorld::VehicleId vehicle = 0;
    PhysicsWorld::BodyId body = 0;
    VehicleSpec seen;
    std::vector<entt::entity> wheels;
    std::vector<WheelSpec> wheelsSeen;
};

// A character that walks (SceneSpec.h's CharacterControllerSpec), with what
// a game writes and reads of it each step: the velocity it is to move by,
// and whether it stands on something. And the character the world holds for
// it, with what it was made from and where its Transform was left.
struct CharacterControllerComponent
{
    CharacterControllerSpec spec;
    float velocityX = 0.0f;
    float velocityY = 0.0f;
    float velocityZ = 0.0f;
    bool isGrounded = false;
    glm::vec3 groundNormal = glm::vec3(0.0f, 1.0f, 0.0f);
    // What the last step left of it besides (SceneService::ReadCharacter):
    // the velocity it ended with, and what it is on, with that ground's
    // velocity there.
    glm::vec3 velocity = glm::vec3(0.0f);
    PhysicsWorld::BodyId groundBody = 0;
    std::uint64_t groundOwner = 0;
    glm::vec3 groundVelocity = glm::vec3(0.0f);
    // The moving body that came at it fastest in the steps of the last
    // SceneService::Step, 0 when none did (PhysicsWorld::CharacterState).
    PhysicsWorld::BodyId shoveBody = 0;
    std::uint64_t shoveOwner = 0;
    glm::vec3 shoveVelocity = glm::vec3(0.0f);
    float shoveSpeed = 0.0f;
};

struct PhysicsCharacterComponent
{
    PhysicsWorld::CharacterId character = 0;
    PhysicsWorld::BodyId body = 0;
    CharacterControllerSpec seen;
    glm::vec3 scaleSeen = glm::vec3(0.0f);
    TransformComponent transformSeen;
    // For the picture between steps (ShowBetween): where it was before the
    // step that last moved it, that step's number, and where it was drawn.
    // Its place alone: its turn is the game's.
    glm::vec3 previousPosition = glm::vec3(0.0f);
    unsigned long long movedInStep = 0;
    // The upward speed the last step left in its component: another there
    // at the next step was written by the game, a jump.
    float velocityYLeft = 0.0f;
    glm::vec3 shownPosition = glm::vec3(0.0f);
    bool isShownBetween = false;
};

// What holds the entity's body to another's (SceneSpec.h's JointSpec), and
// the joint the world holds for it with what it was made from: made again
// when the component, either body or the world's own record says it must be.
struct JointComponent
{
    JointSpec spec;
};

struct PhysicsJointComponent
{
    PhysicsWorld::JointId joint = 0;
    JointSpec seen;
    PhysicsWorld::BodyId first = 0;
    PhysicsWorld::BodyId second = 0;
};

// A rigged object gone limp (SceneService::StartRagdoll): the ragdoll the
// world holds for it, its limbs' bodies and where they are in its rig; and
// where each limb was before the step that last moved them and where that
// left it, which the pose is worked out from, `shownShare` of the way from
// the one to the other. The run's alone, as PhysicsBodyComponent is: never
// authored, never saved, gone with its object.
struct RagdollComponent
{
    PhysicsWorld::RagdollId ragdoll = 0;
    std::vector<PhysicsWorld::BodyId> bodies;
    RagdollBinding binding;
    std::vector<PhysicsWorld::LimbPlace> before;
    std::vector<PhysicsWorld::LimbPlace> now;
    unsigned long long movedInStep = 0;
    float shownShare = 1.0f;
};

// The registry and the physics world kept in step (jolt-physics.md D7). The
// components are what everything writes and reads: an editor edit, a
// behaviour's copy coming back, a game's handle, a game writing the registry
// itself. None of them tells the world. So the two are reconciled here, and
// nowhere else is a body of the world's made, moved or read:
//
// - SyncIn, before a step and wherever the world must be current. Every entity
//   with a Collider or a Rigidbody has a body; what its components say that is
//   not what was last seen is applied by who owns the pose. A static put
//   elsewhere is put there. A kinematic body written elsewhere is sent there
//   over the step, pushing what it meets. A dynamic body written elsewhere is
//   teleported, and a velocity written to it is set.
// - SyncOut, after a step. Every dynamic body that moved has its position,
//   rotation and velocities written into its entity's components, and
//   remembered, so the next SyncIn sees no change it did not make.
// - Place, for a game's placement (SceneService::PlaceBody): the one write
//   that is applied to the world as it is made, so that a kinematic body is
//   put there and not sent there.
//
// MAIN THREAD ONLY, like the registry and the world.
namespace SceneBodies
{
    // The scene's gravity and which of its layers meet, into a world with no
    // bodies yet.
    void UseSettings(PhysicsWorld& world, const PhysicsSpec& physics);

    // `stepSeconds` is the step about to be taken, over which a kinematic
    // body written elsewhere travels; 0 when none is (a stopped world, an
    // edit), and it is put there at once.
    // `points` answers for a Collider that is a hull or a mesh: the corners
    // of the mesh it is of, three a triangle, and their key; false while
    // there are none yet.
    using PointsSource = std::function<bool(entt::entity, const ColliderComponent&,
                                            std::shared_ptr<const std::vector<glm::vec3>>&, std::uint64_t&)>;
    // `named` finds an object by its name, for a Joint's `connectedTo`.
    using NameSource = std::function<entt::entity(const std::string&)>;
    void SyncIn(entt::registry& registry, PhysicsWorld& world, const PhysicsSpec& physics, float stepSeconds,
                const PointsSource& points = PointsSource(), const NameSource& named = NameSource());

    // The characters moved one step by their velocities, each written into
    // its Transform (its place; its turn is the game's) and its component
    // (the velocity it ended with, whether it is grounded, what it is on and
    // what shoved it). After SyncIn, before the world's step, whose number
    // `stepNumber` is, for the picture between steps.
    // True when any was moved, for what hangs below them to be placed.
    bool StepCharacters(entt::registry& registry, PhysicsWorld& world, float stepSeconds,
                        unsigned long long stepNumber);
    // After the world's step: each character written where the step left it,
    // which is where what it stood on carried it (PhysicsWorld::
    // CharacterPosition), and the velocity it went that step by, the
    // carrying in it. True when any was carried.
    bool ReadCharacters(entt::registry& registry, PhysicsWorld& world, float stepSeconds);

    // The vehicles: what each driver asks handed to the world before its
    // step, and after it each wheel object placed where its wheel is and
    // the speed written.
    // `outRead`, when given, takes each chassis whose wheels were placed
    // under it, for the wheels' Transforms in the world to be worked out.
    void DriveVehicles(entt::registry& registry, PhysicsWorld& world);
    void ReadVehicles(entt::registry& registry, PhysicsWorld& world, std::vector<entt::entity>* outRead = nullptr);

    // A rigged object given to the world limp, and its limbs' bodies: posed
    // as `nodeMatrices` have its rig in the mesh's space, where its Transform
    // stands. False, with why, for a spec its rig cannot take
    // (RagdollPose::Bind), no Transform or a full world.
    bool StartRagdoll(entt::registry& registry, PhysicsWorld& world, const PhysicsSpec& physics, entt::entity entity,
                      const MeshRig& rig, const std::vector<glm::mat4>& nodeMatrices, const RagdollSpec& spec,
                      const RagdollThrow& thrown, std::string& outProblem);
    // After a step: every limb of the limp where it left them.
    void ReadRagdolls(entt::registry& registry, PhysicsWorld& world, unsigned long long stepNumber);
    // How far between the last step's two places a frame draws the limp: a
    // step behind, as ShowBetween draws a body, and 1 where the step left
    // them. Nothing is written that has to be put back: the pose is worked
    // out anew each time from the two.
    void ShowRagdollsBetween(entt::registry& registry, float alpha, unsigned long long stepNumber);
    // The limbs as a frame draws them.
    std::vector<PhysicsWorld::LimbPlace> ShownLimbs(const RagdollComponent& limp);

    // `stepNumber` counts the world's steps, from 1. `outMoved`, when given,
    // takes each entity whose Transform the step wrote, for what hangs below
    // it to be placed: a step that moved nothing names none.
    void SyncOut(entt::registry& registry, PhysicsWorld& world, unsigned long long stepNumber,
                 std::vector<entt::entity>* outMoved = nullptr);

    // The entity's body put where its Transform is now, with its Rigidbody's
    // velocities, at once: a placement, with no sweep between for a kinematic
    // body and nothing pushed on the way. What the next SyncIn would have
    // read as a write is remembered as seen. An entity with no body yet is
    // left to that SyncIn, which makes its body there; a character is put
    // there by it too.
    void Place(entt::registry& registry, PhysicsWorld& world, entt::entity entity);

    // A dynamic body's velocities between two steps, for what acts on the
    // body itself there (an impulse at a point): Give sets the body's to its
    // Rigidbody's where they were written since they last agreed, and Take
    // writes the body's into its Rigidbody; each remembers them as seen.
    void GiveVelocities(entt::registry& registry, PhysicsWorld& world, entt::entity entity);
    void TakeVelocities(entt::registry& registry, PhysicsWorld& world, entt::entity entity);

    // The picture between steps (jolt-physics.md D6). A frame falls between
    // two steps more often than on one, and a body drawn where the last step
    // left it moves in jerks whenever the frame rate is not the step rate. So
    // after a frame's steps, every dynamic body that moved in the last one,
    // asks for it (`interpolate`) and has no parent is written into its
    // Transform `alpha` of the way from where it was before that step to
    // where it is after: one step behind, and smooth. A character with no
    // parent is too, its place alone (E105). RestoreSimulated puts
    // the true pose back, before the next step's behaviours read it and
    // before any SyncIn, which would take the drawn pose for a write. Each
    // fills `outChanged` with the entities whose Transform it wrote, for
    // their children to be placed again. A Transform written by something
    // else in between is left as written: that is a teleport, as ever.
    void ShowBetween(entt::registry& registry, float alpha, unsigned long long stepNumber,
                     std::vector<entt::entity>& outChanged);
    void RestoreSimulated(entt::registry& registry, std::vector<entt::entity>& outChanged);

    // A layer's number in a world: 0 for "Default" and for a name the scene
    // has not, then the scene's own in the order it names them. -1 for a name
    // it has not when `orNone`.
    int LayerIndex(const PhysicsSpec& physics, const std::string& name, bool orNone = false);

    // The entity a body was made for, by the owner the world gives back with
    // it; null when that entity is gone or has another body now.
    entt::entity EntityOf(const entt::registry& registry, std::uint64_t owner, PhysicsWorld::BodyId body);
}
