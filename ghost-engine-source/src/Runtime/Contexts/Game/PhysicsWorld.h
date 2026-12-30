#pragma once

#include "Contexts/Game/GameGizmos.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// One body as the engine describes it to a world: where it is, what it
// collides as, and who moves it. Plain numbers; a world makes Jolt's body from
// it and the scene's side keeps a copy to see what changed (SceneBodies).
struct PhysicsBody
{
    enum class Shape
    {
        // No Collider: it moves and touches nothing.
        None,
        Box,
        Sphere,
        Capsule,
        Cylinder,
        // The convex hull of a mesh's points, and the mesh's own triangles
        // (`points` below). Triangles are for what nothing moves and for a
        // kinematic body: a dynamic body asked to be its mesh is its hull.
        ConvexHull,
        Mesh
    };

    // Who owns the pose (jolt-physics.md D7): nobody moves a static, the game
    // moves a kinematic and what it meets is pushed, the solver moves a
    // dynamic.
    enum class Motion
    {
        Static,
        Kinematic,
        Dynamic
    };

    glm::vec3 position = glm::vec3(0.0f);
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

    Shape shape = Shape::Box;
    // The shape's half extents along the body's own axes, the object's scale
    // and the Collider's size already in them: a sphere is the ball of the
    // largest, a capsule and a cylinder stand along Y, as wide as the larger
    // of X and Z.
    glm::vec3 halfExtents = glm::vec3(0.5f);
    // Where the shape's centre is from the body's, in the body's own frame.
    glm::vec3 center = glm::vec3(0.0f);
    // For a hull or a mesh: the mesh's corners, three a triangle, in its own
    // space, which `halfExtents` then scales rather than spans; and a number
    // that is the same for the same points, by which the cooked shape is
    // kept and two descriptions are told apart. Null points, as while the
    // mesh is still being read, is no shape at all: the body touches nothing
    // until a description brings them.
    std::shared_ptr<const std::vector<glm::vec3>> points;
    std::uint64_t pointsKey = 0;
    float friction = 0.5f;
    float restitution = 0.0f;
    // 0 is "Default"; the others are the scene's, in the order it names them.
    int layer = 0;

    // More shapes of the same body (jolt-physics.md M2): the Colliders of the
    // objects below a Rigidbody's that have no Rigidbody of their own, each
    // where it stands in the body's own frame. With any, the body is one
    // compound of them and of its own shape, if it has one: a table of five
    // boxes tips as one thing. They take the body's friction, restitution and
    // layer.
    struct Part
    {
        Shape shape = Shape::Box;
        glm::vec3 halfExtents = glm::vec3(0.5f);
        glm::vec3 position = glm::vec3(0.0f);
        glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

        bool operator==(const Part& other) const
        {
            return shape == other.shape && halfExtents == other.halfExtents && position == other.position &&
                   rotation == other.rotation;
        }
    };
    std::vector<Part> parts;

    Motion motion = Motion::Static;
    float mass = 1.0f;
    glm::vec3 velocity = glm::vec3(0.0f);
    glm::vec3 angularVelocity = glm::vec3(0.0f);
    bool useGravity = true;
    float linearDamping = 0.0f;
    float angularDamping = 0.05f;
    bool freezePosition[3] = {false, false, false};
    bool freezeRotation[3] = {false, false, false};
    // Its path swept each step, so it stops at what it would have passed.
    bool isContinuous = false;
    // Touches and pushes nothing: what meets it is only told (Contact's
    // isTrigger).
    bool isTrigger = false;
    // Where its centre of mass is from where its shape and mass put it, in
    // the body's own frame, and its inertia about every axis times what
    // they give: a vehicle's (VehicleSpec). A dynamic body's.
    glm::vec3 centerOfMass = glm::vec3(0.0f);
    float inertiaScale = 1.0f;

    // Whatever the maker wants back with the body: the scene puts its entity
    // here. A world never reads it.
    std::uint64_t owner = 0;
};

// The engine's rigid bodies, as Jolt Physics steps them (jolt-physics.md).
//
// This header is the whole of what the rest of the engine, and any game
// module, sees of it: glm and the standard library, and a pointer to what is
// behind. Jolt's own headers are named in PhysicsWorld.cpp and nowhere else
// (D4): its include directory and its compile definitions are the runtime
// target's own, so a header that leaked one would stop a module's build.
//
// A world is a SceneService's, made again at every ApplyScene. MAIN THREAD
// ONLY, like the registry it mirrors: Jolt's own threads work only inside
// Step, while the main thread waits in it and works beside them.
class PhysicsWorld
{
public:
    // The most a world holds, fixed when it is made: past any of them Jolt
    // drops what does not fit and says so in the log.
    static constexpr unsigned int MaximumBodies = 65536;
    static constexpr unsigned int MaximumBodyPairs = 65536;
    static constexpr unsigned int MaximumContactConstraints = 20480;
    // "Default" and 31 of a scene's own.
    static constexpr int MaximumLayers = 32;

    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // A body of this world, by the number it was given when it was made:
    // counted up from 1 and never given twice, where Jolt's own ids and entt's
    // are both used again. 0 is none.
    using BodyId = std::uint64_t;

    // What pulls every body that takes gravity, metres a second squared.
    void SetGravity(const glm::vec3& gravity);

    // The pairs of layers that do not meet (a layer may be paired with
    // itself); every other pair does. Before any body is made.
    void SetLayers(const std::vector<std::pair<int, int>>& ignoredPairs);

    // A body made. 0, with a line in the log, when the world is full.
    BodyId Add(const PhysicsBody& body);
    // A ground of heights (jolt-physics.md M2): `samplesX` by `samplesZ`
    // 16-bit samples, row after row along +X, each `sampleMetres` from the
    // next, the first at (originX, originZ); a sample of 0 stands `lowest`
    // metres up and one of 65535 `lowest + range`. A still body, of two
    // triangles a square of samples. It is where it says, not where an
    // object is.
    struct Ground
    {
        const std::uint16_t* samples = nullptr;
        int samplesX = 0;
        int samplesZ = 0;
        float sampleMetres = 1.0f;
        float originX = 0.0f;
        float originZ = 0.0f;
        float lowest = 0.0f;
        float range = 1.0f;
        float friction = 0.5f;
        float restitution = 0.0f;
        int layer = 0;
        std::uint64_t owner = 0;
    };
    BodyId AddGround(const Ground& ground);
    // The samples of a rectangle of it (first and last, inclusive) taken in
    // again from `ground.samples`, and what rests there woken.
    void UpdateGround(BodyId body, const Ground& ground, int minX, int minZ, int maxX, int maxZ);

    // A ground handed over in tiles (sands-engine.md E94): a tile is a
    // ground as AddGround's is, made and let go while the world runs, but
    // not a body of its own. Every tile of one layer, friction and
    // restitution is a shape of ONE still body, so the row of samples two
    // tiles share is an edge inside a body, and that body is made with
    // Jolt's enhanced removal of internal edges: a box slides and a ball
    // rolls from one tile onto the next as over one ground, where two bodies
    // side by side would trip it on the second one's border. A tile's number
    // is counted with the bodies' and is no body's: a question's Hit names
    // it as its `body` with the tile's owner, and a Contact carries it
    // beside the pair (`firstTile`, `secondTile`). 0 when it was not made.
    BodyId AddGroundTile(const Ground& ground);
    // As UpdateGround, for rectangles of several tiles' samples at once
    // (inclusive): each tile's written into its shape on a thread of the
    // pool, side by side with the others' (Jolt's SetHeights is most of a
    // write, and one tile's shape is no other's), and each ground's compound
    // and body told of the change once for them all. Not while a step runs.
    // Every awake body resting on a tile of the same ground loses its kept
    // contacts for a step (Jolt's, on a shape that changed), which costs it
    // its warm start and no more.
    struct GroundRectangle
    {
        int minX = 0;
        int minZ = 0;
        int maxX = 0;
        int maxZ = 0;
    };
    struct GroundTileUpdate
    {
        BodyId tile = 0;
        Ground ground;
        std::vector<GroundRectangle> rectangles;
    };
    void UpdateGroundTiles(const std::vector<GroundTileUpdate>& updates);
    // Gone, and what rested on it woken.
    void RemoveGroundTile(BodyId tile);

    // The same body made again from a new description, under its number: for
    // a shape, a layer, a mass, a motion or a frozen axis that changed.
    void Replace(BodyId body, const PhysicsBody& description);
    void Remove(BodyId body);

    // A body put somewhere at once, with no sweep between: what rests on a
    // static put elsewhere is woken.
    void SetPose(BodyId body, const glm::vec3& position, const glm::quat& rotation);
    // A vehicle on this body set down anew, as it was when it was made: its
    // wheels still and their springs out, its engine and gearbox at rest,
    // and its count of steps (which says which steps test which wheel)
    // where Jolt began it; the keys held kept. So a vehicle set down at a
    // place goes on from there the same whatever it did before
    // (SceneBodies::Place). No vehicle, nothing.
    void SetVehiclesDownAnew(BodyId body);
    // A kinematic body sent somewhere, to arrive over the next step of
    // `seconds`: what it meets on the way is pushed and what stands on it is
    // carried. It stops there. Any other body, or no seconds, is SetPose.
    void MoveTo(BodyId body, const glm::vec3& position, const glm::quat& rotation, float seconds);
    void SetVelocity(BodyId body, const glm::vec3& velocity, const glm::vec3& angularVelocity);
    void SetMaterial(BodyId body, float friction, float restitution);
    void SetMotionSettings(BodyId body, bool useGravity, float linearDamping, float angularDamping);

    // A change of velocity of impulse over mass, at the centre of mass, and a
    // force and a torque held for the next step alone. A dynamic body's.
    void AddImpulse(BodyId body, const glm::vec3& impulse);
    void AddForce(BodyId body, const glm::vec3& force);
    void AddTorque(BodyId body, const glm::vec3& torque);
    // An impulse at a point of the world, which turns the body as well as
    // moving it, and one that only turns it (newton metre seconds about
    // the world's axes), at once.
    void AddImpulseAt(BodyId body, const glm::vec3& impulse, const glm::vec3& point);
    void AddAngularImpulse(BodyId body, const glm::vec3& impulse);

    // A dynamic body made kinematic, or a kinematic one dynamic, where it
    // stands: the same body of Jolt's, so its joints, its vehicle and what it
    // touches are kept, where Replace makes it again and drops them. A body
    // made dynamic takes the description's mass, frozen axes and velocities;
    // one made kinematic stands still until it is sent. False, and nothing
    // changed, where it has to be made again: to or from a static, a shape of
    // a mesh's triangles (a dynamic body's is its hull), or a dynamic body
    // frozen on every axis (held as a kinematic one already).
    bool SetMotion(BodyId body, const PhysicsBody& description);
    // A dynamic body woken, and one put to sleep where it is: it wakes again
    // when something meets it.
    void Wake(BodyId body);
    void Sleep(BodyId body);

    // What holds two bodies together (jolt-physics.md M3), made where they
    // stand: `second` 0 is the world. `anchor`, `otherAnchor` and `axis` are
    // the world's. The limits and the motor are a hinge's in radians and
    // radians a second, a slider's and a distance joint's in metres. A ball
    // holds `anchor` on `otherAnchor`: at its rest `axis` lies along
    // `otherAxis` and `up` along `otherUp`, wherever the two stand when it is
    // made; it twists about `axis` by its limits, swings off it by the two
    // `swing`s, is held against turning by `motorForce`, and the two bodies
    // do not meet each other while it is there.
    struct Joint
    {
        enum class Kind
        {
            Fixed,
            Hinge,
            Slider,
            Distance,
            Ball
        };
        Kind kind = Kind::Fixed;
        BodyId first = 0;
        BodyId second = 0;
        glm::vec3 anchor = glm::vec3(0.0f);
        glm::vec3 otherAnchor = glm::vec3(0.0f);
        glm::vec3 axis = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 otherAxis = glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 up = glm::vec3(0.0f, 0.0f, 1.0f);
        glm::vec3 otherUp = glm::vec3(0.0f, 0.0f, 1.0f);
        bool hasLimits = false;
        float minimum = 0.0f;
        float maximum = 0.0f;
        float swingAside = 0.0f;
        float swingUp = 0.0f;
        float motorSpeed = 0.0f;
        float motorForce = 0.0f;
        float spring = 0.0f;
        float damping = 0.0f;
    };
    using JointId = std::uint64_t;
    // 0 when a body of it is not there, or the first is one nothing moves.
    JointId AddJoint(const Joint& joint);
    void RemoveJoint(JointId joint);
    // False once it, or a body it held, was removed or made again: a joint
    // goes with either of its bodies.
    bool HasJoint(JointId joint) const;

    // A character that walks (jolt-physics.md M4): an upright capsule moved
    // by a velocity each step, which slides, climbs and steps, and stands
    // on, is carried by and pushes the bodies. `halfHeight` is the whole
    // capsule's, its round ends in it.
    struct Character
    {
        glm::vec3 position = glm::vec3(0.0f);
        float radius = 0.3f;
        float halfHeight = 0.9f;
        float slopeLimitRadians = 0.785f;
        float stepHeight = 0.3f;
        float mass = 70.0f;
        float pushForce = 100.0f;
        int layer = 0;
        // The layer of the body others meet it as (CharacterBody); below 0,
        // its own `layer`. What meets `layer` and not this one is met by the
        // character and does not meet it: a body that comes at it then
        // shoves it and is not stopped (sands-engine.md E105).
        int bodyLayer = -1;
        std::uint64_t owner = 0;
    };
    using CharacterId = std::uint64_t;
    CharacterId AddCharacter(const Character& character);
    void RemoveCharacter(CharacterId character);
    void SetCharacterPosition(CharacterId character, const glm::vec3& position);
    // Its slope and its step changed where it stands, the character kept.
    void SetCharacterClimb(CharacterId character, float slopeLimitRadians, float stepHeight);
    // The body other bodies and questions meet a character as.
    BodyId CharacterBody(CharacterId character) const;

    struct CharacterState
    {
        glm::vec3 position = glm::vec3(0.0f);
        glm::vec3 velocity = glm::vec3(0.0f);
        bool isGrounded = false;
        glm::vec3 groundNormal = glm::vec3(0.0f, 1.0f, 0.0f);
        // What it stands or slides on, 0 in the air: the body (a ground
        // tile's number where the ground is in tiles), its owner, and the
        // ground's velocity where the character is.
        BodyId groundBody = 0;
        std::uint64_t groundOwner = 0;
        glm::vec3 groundVelocity = glm::vec3(0.0f);
        // The moving body that came at it fastest in this step, 0 when none
        // did: the velocity of that body where they met, and how much of it
        // is towards the character, metres a second.
        BodyId shoveBody = 0;
        std::uint64_t shoveOwner = 0;
        glm::vec3 shoveVelocity = glm::vec3(0.0f);
        float shoveSpeed = 0.0f;
    };
    // One step of a character's: `wanted` is the velocity the game asks
    // for, its X and Z across the ground and its Y the upward speed it holds
    // (a jump is a Y above nothing). On ground it takes the ground's own
    // velocity under that, and leaves it only where `isLaunched` says the
    // Y was written for this step (a jump) and is upward of the ground's:
    // the Y it was left with by the step before, on a deck that pitches or
    // bounces under it, is no jump. In the air it keeps the velocity across
    // the ground of what it last touched and, with `useGravity`, falls;
    // standing, it does not creep down the slope it stands on.
    void MoveCharacter(CharacterId character, const glm::vec3& wanted, bool isLaunched, bool useGravity,
                       float seconds, CharacterState& outState);
    // Where a character is now. After a Step it is where the body it stood
    // on took it: MoveCharacter moves it by that body's velocity as it was
    // before the step, and the step then puts it where the place it stood
    // at on that body went, so that it is carried through a start, a stop
    // and a turn without sliding on what carries it (sands-engine.md E105).
    // False for no such character.
    bool CharacterPosition(CharacterId character, glm::vec3& outPosition) const;

    // A vehicle on wheels (jolt-physics.md M4), on a dynamic body: it drives
    // along the body's own -Z, its +Y up. A wheel hangs from `position`, in
    // the body's frame, on a spring, and is a cylinder cast down from there,
    // not a body. It goes with its body.
    struct Vehicle
    {
        struct Wheel
        {
            glm::vec3 position = glm::vec3(0.0f);
            float radius = 0.3f;
            float width = 0.2f;
            float suspensionLength = 0.3f;
            float suspensionFrequency = 1.5f;
            float suspensionDamping = 0.5f;
            bool steers = false;
            bool drives = true;
            // WheelSpec's (SceneSpec.h), the two angles in degrees as it
            // has them.
            float gripAlong = 1.2f;
            float slideAlong = 1.0f;
            float gripAcross = 1.2f;
            float slideAcross = 1.0f;
            float gripDegrees = 3.0f;
            float slideDegrees = 20.0f;
            float antiRoll = 0.0f;
            float brake = 1.0f;
            float handBrake = -1.0f;
        };
        BodyId body = 0;
        float maxEngineTorque = 500.0f;
        float maxBrakeTorque = 1500.0f;
        float maxSteerRadians = 0.5f;
        // VehicleSpec's: 0 its steered wheels turned alike, 1 each to its
        // own circle round one centre.
        float ackermann = 0.0f;
        // VehicleSpec's (SceneSpec.h), the angle in radians. The centre of
        // mass and the inertia are its body's (PhysicsBody).
        float maxLeanRadians = 3.1416f;
        float topSpeed = 0.0f;
        float fullTorqueTo = 0.5f;
        float torqueAtTopSpeed = 0.3f;
        float reverseSpeed = 0.3f;
        float drag = 0.0f;
        float rollingDrag = 0.0f;
        int layer = 0;
        std::vector<Wheel> wheels;
    };
    using VehicleId = std::uint64_t;
    VehicleId AddVehicle(const Vehicle& vehicle);
    void RemoveVehicle(VehicleId vehicle);
    bool HasVehicle(VehicleId vehicle) const;
    // What its driver asks for the next step: the throttle, -1 back to 1
    // ahead; the steering, -1 left to 1 right; the brake, 0 to 1.
    void DriveVehicle(VehicleId vehicle, float throttle, float steering, float brake, bool handbrake);
    // A scale on one wheel's grip along and across, 1 as it is made: what
    // the ground's kind under a tyre is to it (sand, clay, asphalt), written
    // as often as a game likes with the vehicle never made again. It scales
    // the friction the tyre's curve and the ground's own friction give.
    void SetWheelGrip(VehicleId vehicle, int wheel, float along, float across);
    // Each wheel after a step, in the body's frame: its centre, how it is
    // turned (it rolls about its own X), whether it is on something and
    // where in the world; and how fast the vehicle goes ahead. And what a
    // game reads a tyre by (sands-engine.md E102): how far its suspension
    // is pressed from hanging free, metres; what it stands on (a body's
    // number or a ground tile's, with its owner) and the ground's normal
    // there; its slip along, the share of the ground's speed its tread is
    // faster or slower by, and across, the radians between where it points
    // and where it goes; how fast it turns, radians a second, and how far
    // it is steered, radians, right positive.
    struct WheelState
    {
        glm::vec3 position = glm::vec3(0.0f);
        glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        bool hasContact = false;
        glm::vec3 contactPoint = glm::vec3(0.0f);
        glm::vec3 contactNormal = glm::vec3(0.0f, 1.0f, 0.0f);
        BodyId contactBody = 0;
        std::uint64_t contactOwner = 0;
        float pressedMetres = 0.0f;
        float slipAlong = 0.0f;
        float slipAcross = 0.0f;
        float angularVelocity = 0.0f;
        float steerRadians = 0.0f;
    };
    // `outSideSpeed`, when given, is how fast it goes to its own right.
    bool ReadVehicle(VehicleId vehicle, std::vector<WheelState>& outWheels, float& outSpeed,
                     float* outSideSpeed = nullptr) const;

    // A figure gone limp (Ragdoll.h): a capsule for each of its limbs, held to
    // the limb above it at its joint, by a ball or a hinge that turns no
    // further than it is told. Every limb is a dynamic body of this world's,
    // numbered with the rest, and met, asked for and told of as they are, all
    // under the figure's one owner. Among themselves the limbs meet, but for
    // two that are joined or were in each other as the figure was made, and
    // tell of no touch.
    //
    // It is no match for what weighs more than the whole of it: such a body
    // meets it as if nothing could move it, and a vehicle's wheel finds no
    // ground in it. So whatever runs into a figure, or over one, is not
    // slowed, turned or lifted by it.
    struct LimbPlace
    {
        glm::vec3 position = glm::vec3(0.0f);
        glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

        bool operator==(const LimbPlace& other) const
        {
            return position == other.position && rotation == other.rotation;
        }
    };
    struct Ragdoll
    {
        struct Limb
        {
            // The limb above it, one before it in the list; -1 for the first.
            int above = -1;
            // Its body's frame is its joint's: where that is, how it is
            // turned.
            LimbPlace place;
            // The middles of its capsule's two round ends in that frame, one
            // point for a ball.
            glm::vec3 begin = glm::vec3(0.0f);
            glm::vec3 end = glm::vec3(0.0f);
            float radius = 0.05f;
            float mass = 5.0f;
            // How it turns on the limb above, each way told in the frame of
            // the one it is of. A ball: the middle of its cone in the limb
            // above and its own bone, and what is aside of each, which has
            // no twist between them. A hinge: what it turns about, and the
            // two ways that are one when it is straight.
            bool isHinge = false;
            glm::vec3 axisInAbove = glm::vec3(0.0f, 1.0f, 0.0f);
            glm::vec3 axisInLimb = glm::vec3(0.0f, 1.0f, 0.0f);
            glm::vec3 zeroInAbove = glm::vec3(1.0f, 0.0f, 0.0f);
            glm::vec3 zeroInLimb = glm::vec3(1.0f, 0.0f, 0.0f);
            float foreAndAftRadians = 0.8f;
            float asideRadians = 0.8f;
            float twistRadians = 0.5f;
            float bendRadians = 2.2f;
            // Newton metres it is held by against turning.
            float stiffness = 0.0f;
        };
        std::vector<Limb> limbs;
        // How the whole of it sets out: a velocity, and turning about its
        // middle.
        glm::vec3 velocity = glm::vec3(0.0f);
        glm::vec3 angularVelocity = glm::vec3(0.0f);
        float friction = 0.9f;
        float restitution = 0.05f;
        float linearDamping = 0.05f;
        float angularDamping = 0.35f;
        int layer = 0;
        std::uint64_t owner = 0;
    };
    using RagdollId = std::uint64_t;
    // 0, with a line in the log, for no limbs, a limb above that is not
    // before it, or a full world.
    RagdollId AddRagdoll(const Ragdoll& ragdoll);
    void RemoveRagdoll(RagdollId ragdoll);
    // Every limb's velocity changed by this much at once, the whole of it
    // pushed as one and turned by nothing.
    void PushRagdoll(RagdollId ragdoll, const glm::vec3& velocity);
    // Every limb as it is, in their order; and how low the figure reaches,
    // when asked. False for no such ragdoll.
    struct State;
    bool ReadRagdoll(RagdollId ragdoll, std::vector<State>& outLimbs, float* outLowest = nullptr) const;

    // Called once the first bodies of a scene are in: the tree they are
    // looked up in is built whole, which a tree grown a body at a time is not.
    void FinishFilling();

    // One fixed step for every body: `onThreads` over the process's pool of
    // Jolt's threads, or all of it on the calling thread.
    void Step(float seconds, bool onThreads = true);

    // Where a body is and how it moves.
    struct State
    {
        BodyId body = 0;
        std::uint64_t owner = 0;
        glm::vec3 position = glm::vec3(0.0f);
        glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 velocity = glm::vec3(0.0f);
        glm::vec3 angularVelocity = glm::vec3(0.0f);
        bool isAwake = false;
    };
    bool Read(BodyId body, State& outState) const;
    // Every dynamic body that was awake before the last step or after it (one
    // that fell asleep in it is read once more, at rest), in the order the
    // bodies were made.
    void ReadMoved(std::vector<State>& outStates) const;

    // Two bodies touching, the one made first first. The point, the normal
    // (from the first towards the second) and the speed they closed at are
    // from the step the touch began in.
    struct Contact
    {
        BodyId first = 0;
        BodyId second = 0;
        std::uint64_t firstOwner = 0;
        std::uint64_t secondOwner = 0;
        glm::vec3 point = glm::vec3(0.0f);
        glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
        float speed = 0.0f;
        // One of the two is a trigger: they overlap, and nothing was pushed.
        bool isTrigger = false;
        // The ground tile the touch began on, when that one of the two is
        // the body of a ground handed over in tiles (AddGroundTile); 0
        // otherwise. The pair is the body's: crossing onto the next tile
        // begins no new touch.
        BodyId firstTile = 0;
        BodyId secondTile = 0;
    };
    // After a step, each sorted by its pair: the touches that began in it,
    // every touch standing after it (two bodies asleep on each other still
    // touch), and the ones that ended in it.
    const std::vector<Contact>& Began() const;
    const std::vector<Contact>& Touching() const;
    const std::vector<Contact>& Ended() const;

    // What a question met: the body, how far along the cast, where on the
    // body's surface, and the direction out of that surface there.
    struct Hit
    {
        BodyId body = 0;
        std::uint64_t owner = 0;
        float distance = 0.0f;
        glm::vec3 point = glm::vec3(0.0f);
        glm::vec3 normal = glm::vec3(0.0f, 1.0f, 0.0f);
    };
    // Every layer: bit n of a mask is layer n.
    static constexpr std::uint32_t AllLayers = 0xffffffffu;

    // The nearest body with a Collider a ray from `origin` along the unit
    // `direction` meets within `maxDistance`, among the layers of `layers`,
    // `ignored` (0 for none) left out. Against the bodies as they stand: where
    // the last step, or the last SyncIn, left them.
    bool Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, std::uint32_t layers,
                 BodyId ignored, Hit& outHit) const;
    // The same for a ball of `radius` and for a box swept along the
    // direction: the first body either touches, and how far its centre had
    // travelled. One it starts inside is met at no distance.
    bool SphereCast(const glm::vec3& origin, float radius, const glm::vec3& direction, float maxDistance,
                    std::uint32_t layers, BodyId ignored, Hit& outHit) const;
    bool BoxCast(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                 const glm::vec3& direction, float maxDistance, std::uint32_t layers, BodyId ignored,
                 Hit& outHit) const;
    // Every body with a Collider a ball, or a box, overlaps, in the order the
    // bodies were made.
    void OverlapSphere(const glm::vec3& center, float radius, std::uint32_t layers, BodyId ignored,
                       std::vector<Hit>& outHits) const;
    void OverlapBox(const glm::vec3& center, const glm::vec3& halfExtents, const glm::quat& rotation,
                    std::uint32_t layers, BodyId ignored, std::vector<Hit>& outHits) const;

    // How many bodies it holds, and how many of them are awake.
    int BodyCount() const;
    int AwakeBodyCount() const;

    // A hash of every body's position, rotation and velocities, in the order
    // the bodies were made: two worlds made and stepped the same way give one
    // hash, or the step is not deterministic.
    std::string Hash() const;

    // What Jolt's debug renderer draws of this world, as lines, added to
    // `vertices` two a line: every body's real shape in wireframe, coloured by
    // whether it sleeps, and the contacts its last step found (kept from that
    // step, since Jolt draws them while it steps). `cameraEye` chooses how
    // finely a round shape is drawn. Nothing in a build without the renderer.
    void CollectDebugLines(const glm::vec3& cameraEye, std::vector<GizmoVertex>& vertices) const;

private:
    struct Implementation;
    std::unique_ptr<Implementation> implementation;
};

// What is one a process and outlives every world: Jolt's allocator, factory
// and registered types, its step memory, and its pool of threads (the cores
// less two, at most eight, as WorkerPool sizes the asset pools, which are idle
// while a game plays). Made by the first world. MAIN THREAD ONLY.
namespace PhysicsRuntime
{
    // The pool's threads joined and Jolt's types unregistered, once no world
    // is left: called as the runtime shuts down. A world made after it makes
    // them again.
    void Shutdown();

    // What Jolt was built as: its version, its precision, its instruction
    // set, its asserts, and how many threads the pool has.
    nlohmann::json Describe();

    // Jolt's debug renderer (jolt-physics.md M0 d), which every editor's Jolt
    // is built with (D3, widened 2026-12-13) and a carried Windows player's
    // is not: whether this build has it, whether its
    // drawing is shown, and the switch. While it is shown a step also draws
    // its contacts, which costs the step; off, a step draws nothing.
    bool HasDebugRenderer();
    bool IsDebugShown();
    void ShowDebug(bool isShown);

    // CollectDebugLines of every world standing, the self-test's kept pile
    // among them. Nothing while it is not shown.
    void CollectDebugLines(const glm::vec3& cameraEye, std::vector<GizmoVertex>& vertices);

    // A pile of `boxes` half-metre boxes dropped on a ground, in a world of
    // its own with no scene, stepped `steps` times: each step's microseconds
    // as median, p95, max and mean, how many bodies are awake after, and the
    // world's hash; and a lone box falling for 120 steps against the discrete
    // parabola, in millimetres; and a limp figure run into by a heavy body
    // (`figure`): when it lies still, how far its joints came apart and what
    // the body lost of its speed. What says the library runs here before any
    // scene steps on it (jolt-physics.md M0). With `keepPile` the pile's
    // world is left standing, for the debug drawing to show, until the next
    // self-test or Shutdown; without, the one kept before is dropped.
    nlohmann::json SelfTest(int boxes, int steps, bool onThreads, bool keepPile = false);
}
