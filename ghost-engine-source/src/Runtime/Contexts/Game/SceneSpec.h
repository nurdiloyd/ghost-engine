#pragma once
#include "Contexts/Game/GroundLayer.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/MeshLod.h"
#include "Infrastructure/Particles.h"
#include "Infrastructure/Rotation.h"

#include <string>
#include <utility>
#include <vector>
#include <optional>

// Plain-old-data description of a scene: what a project's scene.json holds,
// read and written by SceneParser — on the main thread, and on the
// builder's worker.
//
// Deliberately free of any <entt/...> include: the worker reads it, and the
// entt::registry lives on the main thread ONLY. Keeping it POD (strings +
// numbers) keeps it safe to use there.
//
// Field defaults mirror Infrastructure/Components.h so an omitted JSON field
// falls back to the same value the engine would use anyway, and an object has
// the components the spec gives it and no others.

// Where an object is, how it is turned and how big it is. With a parent
// (scene-objects.md M1) every number is in the parent's space, as Unity's
// localPosition, localRotation and localScale are: the object moves, turns and
// grows with its parent, and where it stands in the world is worked out from
// the chain above it (TransformHierarchy.h). Without one they are the world's.
struct TransformSpec
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    // "rotation": {"x", "y", "z", "w"} in the JSON, normalised as it is read.
    // Left out of the JSON when it is no turn.
    Rotation rotation;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float scaleZ = 1.0f;
    // The name of the object this one is a child of, or empty for none: a
    // root. Left out of the JSON when empty. A name no object has, the
    // object's own, or one that leads back to it is a problem the parser
    // names, and the object stands as a root (SceneParser).
    std::string parent;
};

// The components an object may have beside its Transform (components.md).
// Each is an std::optional on EntitySpec: absent is absent, and a default-made
// one is what `{"type": "<Name>"}` with no fields means.
struct MeshRendererSpec
{
    std::string mesh = "cube.obj";
    std::string colorHex = "#FFFFFF";
    // Empty for a flat colour; otherwise a file in the project's assets folder.
    std::string texture = "";
    // How it is laid over the mesh, as MeshRendererComponent describes it:
    // repeated this many times across the mesh's UV range on each axis, and
    // with its repeats hidden when stochastic.
    float tilingX = 1.0f;
    float tilingY = 1.0f;
    bool stochastic = false;
    // How far its pictures are slid across the mesh, in repeats of them on
    // each axis (sands-engine.md E103): its texture, and a mesh file's parts'
    // own images, each moved by this much of itself after its tiling, past
    // its edge coming round again. 0 for as drawn; a game slides a screen's
    // picture along by changing it with time (SceneService::WriteMeshUvOffset).
    // Raster only; not with a stochastic texture.
    float uvOffsetX = 0.0f;
    float uvOffsetY = 0.0f;
    // Drawn as the road a ground layer has under it (sands-engine.md E81 f,
    // GroundLayerSpec's road): its asphalt, paint, cracks and relief by
    // where each point is in the world, in place of this material, on a
    // mesh a game lays where that road runs (a slab standing off the
    // ground). A game's code sets it; a scene's file does not hold it.
    bool groundRoad = false;
    // The material, as MeshRendererComponent describes it: 1 is matte, "" is no
    // glow, 1 is opaque — what every entity was before a scene could say otherwise.
    float roughness = 1.0f;
    std::string emissive = "";
    // How strongly the glow shines: its colour times this, 1 being the colour
    // as written. A lamp is a bright one (5 to 50), which a path-traced scene
    // lights its neighbours with (path-tracing.md D5).
    float emissiveIntensity = 1.0f;
    float opacity = 1.0f;
    // A metal (photoreal.md M3a): 0 is a dielectric, whose highlight is white,
    // 1 a metal, whose colour is its highlight's and which has no diffuse.
    float metallic = 0.0f;
    // A tangent-space normal map in the project's assets (glTF's convention:
    // +Y up the texture), "" for none, its bumps scaled by normalScale; and a
    // glTF metallic-roughness map, whose green channel multiplies roughness
    // and blue metallic. Both are read as data, not as colour, and laid on as
    // the texture is.
    std::string normalMap = "";
    float normalScale = 1.0f;
    std::string metallicRoughnessMap = "";
    // Glass (photoreal.md M3c): how much of the light that is not reflected
    // passes through rather than being scattered, 0 for none, and the index
    // of refraction it bends by (1.5 for glass, 1.33 for water).
    float transmission = 0.0f;
    float ior = 1.5f;
    // What it is made of past its numbers (materials.md M2): a clear coat of
    // its own, its weight and roughness (-1 the scene's coat, 0 none); a soft
    // sheen at its edge, as cloth and rubber have, its weight (0 none) and
    // roughness; and its micro detail, a relief finer than any map, near
    // the camera: its kind ("" none, "grain", "brushed"), its size in
    // millimetres and its strength (0 none).
    float coat = -1.0f;
    float coatRoughness = 0.03f;
    float sheen = 0.0f;
    float sheenRoughness = 0.5f;
    std::string detail = "";
    float detailMillimetres = 1.0f;
    float detailStrength = 0.0f;
    // Coarser meshes for further away, nearest first (MeshLod.h); how far
    // from the camera it is drawn at all, 0 for no limit; and whether a
    // shadow falls from it, the sun's (scene-objects.md M3) and a lamp's
    // (sands-engine.md E82). An object of many drawn far off, a robot or a
    // crate, names them; the rest none.
    std::vector<MeshLod> lods;
    float drawDistance = 0.0f;
    bool castsShadows = true;
    // Whether a camera's feed draws it; the Game view does either way.
    bool showsInFeeds = true;
    // A mesh of its own for the shadow passes, "" for none (sands-engine.md
    // E82): a file in the project's assets, or "cube.obj" or "sphere.obj",
    // that the sun's cascades and the lamps' shadow maps draw in place of
    // `mesh` wherever the object is drawn with `mesh` (one of its lods
    // casts itself, as before). The picture never draws it. For a dense
    // mesh the camera stands beside, a building or a prop, where a level by
    // distance is the nearest for the colour pass and the shadow passes
    // alike: a coarse copy of it, geometry only, laid just inside its
    // surface, casts the same shadow from a twentieth of the triangles. It
    // is cast whole and opaque, so a part the mesh cuts out by its image's
    // alpha is not cut out of its shadow; until it is read, and when the
    // project has no such file, the mesh casts its own. A posed object
    // (an Animator's) casts its own skin whatever this names. Raster only.
    std::string shadowMesh = "";
};

// What the object collides as (jolt-physics.md D9). The unit shape spans -1 to
// 1 on each of the object's own axes, as the library's cube and sphere do,
// times `size`, times the Transform's scale, about `center` (in the object's
// space, scaled with it): a Collider that names no size and no centre is
// exactly the box, the ball or the capsule its object is drawn as.
struct ColliderSpec
{
    // "box"; "sphere", the ball of the largest of its three half-extents;
    // "capsule", upright along the object's own Y, as wide as the larger of
    // its X and Z and as tall as its Y (never shorter than it is wide);
    // "cylinder", along its Y, as wide as the larger of its X and Z;
    // "convexHull", the hull of a mesh's corners, and "mesh", its triangles
    // (for what nothing moves, or a kinematic body: a dynamic body's is its
    // hull). Those two are of `mesh`, or of the MeshRenderer's when that is
    // empty, in the mesh's own space times `size` times the scale; while
    // the mesh is being read they collide as nothing. "heightfield" is
    // the ground of the samples of the heightfield a game gave the object
    // (SceneService::SetHeightfield): where the heightfield says, whatever
    // the Transform, nothing until the game has given one, and its samples
    // alone, without its detail, its fine window, its rise or what lies
    // beyond its sides.
    std::string shape = "box";
    std::string mesh = "";
    float sizeX = 1.0f;
    float sizeY = 1.0f;
    float sizeZ = 1.0f;
    float centerX = 0.0f;
    float centerY = 0.0f;
    float centerZ = 0.0f;
    // How much two surfaces grip, 0 (ice) upward; a contact takes the
    // geometric mean of its two.
    float friction = World::DefaultFriction;
    // The share of its speed into a surface a body keeps coming off it, 0 to
    // 1; a contact takes the larger of its two.
    float restitution = World::DefaultRestitution;
    // One of the scene's "physics" layers by name; empty is "Default".
    std::string layer = "";
    // A trigger touches and pushes nothing (jolt-physics.md M3): bodies pass
    // through it, and both are told as one enters and as it leaves
    // (OnTriggerEnter, OnTriggerExit). A goal line, a pickup, a danger zone.
    bool isTrigger = false;
};

// What moves the object. Without `isKinematic` the solver owns where it is
// and how it is turned; with it, the game does, and what it meets is pushed.
struct RigidbodySpec
{
    float mass = 1.0f;
    // Metres a second.
    float velocityX = 0.0f;
    float velocityY = 0.0f;
    float velocityZ = 0.0f;
    // Radians a second about each world axis.
    float angularVelocityX = 0.0f;
    float angularVelocityY = 0.0f;
    float angularVelocityZ = 0.0f;
    bool isKinematic = false;
    bool useGravity = true;
    // The share of its speed, and of its turn, a body loses a second.
    float linearDamping = World::DefaultLinearDamping;
    float angularDamping = World::DefaultAngularDamping;
    // Axes of the world the solver may not move it along, or turn it about.
    bool freezePositionX = false;
    bool freezePositionY = false;
    bool freezePositionZ = false;
    bool freezeRotationX = false;
    bool freezeRotationY = false;
    bool freezeRotationZ = false;
    // Drawn between its last two steps, so it moves smoothly at any frame
    // rate; false draws it where the last step left it.
    bool interpolate = true;
    // "discrete": where it is each step is tested, so a small body moving
    // further than its own size a step (a bullet) can pass through a thin
    // wall. "continuous": its whole path each step is swept, and it stops at
    // what it would have passed; costlier, for the few bodies that need it.
    std::string collisionDetection = "discrete";
};

// One number of a component's spec by the name the scene file has it under,
// with the value it has when the file names none: what the parser reads, the
// writer leaves out and the inspector shows a Vehicle's and a Wheel's numbers
// by, so a number added to either is added in one place.
template <typename Spec>
struct SpecNumber
{
    const char* name;
    float Spec::*field;
    float standard;
};

// A vehicle on wheels (jolt-physics.md M4): on an object with a Rigidbody and
// a Collider, its chassis, whose child objects with a Wheel are its wheels.
// It drives along the object's own -Z, its +Y up. A behaviour, or a game by
// the chassis' handle, gives it a throttle, a steering and a brake each step.
struct VehicleSpec
{
    // The most its engine turns the driven wheels with, and its brakes hold
    // each wheel with, newton metres; the furthest a steering wheel turns,
    // degrees.
    float maxEngineTorque = 500.0f;
    float maxBrakeTorque = 1500.0f;
    float maxSteerAngle = 30.0f;
    // How its steered wheels share a turn (sands-engine.md E104). At 0
    // every one turns the same angle, as a vehicle always did: on a short,
    // narrow vehicle at a tight lock the two then scrub against each
    // other, each asking a circle of its own. At 1 each is turned to its
    // own circle round one centre on the line of the wheels that do not
    // steer (Ackermann): the inner wheel further than the steering asks,
    // the outer less, the middle of the axle what it asks. Between, a
    // share of the way from the one to the other. A vehicle whose wheels
    // all steer, or none, turns them alike whatever is asked.
    float ackermann = 0.0f;

    // Its weight (sands-engine.md E99): where its centre of mass is from
    // where its chassis' shape and mass put it, metres along the chassis'
    // own axes (a Y below 0 lowers it: it leans and does not roll over at
    // the first hard turn), and how hard it is to turn about every axis,
    // times what that shape and mass give.
    float centerOfMassX = 0.0f;
    float centerOfMassY = 0.0f;
    float centerOfMassZ = 0.0f;
    float inertiaScale = 1.0f;
    // The furthest it leans or pitches from upright, degrees: past 180
    // nothing holds it and it can end on its roof.
    float maxLeanAngle = 180.0f;

    // Its motor (E101). `topSpeed` 0 is the solver's own engine and gearbox
    // of five gears, as a vehicle always had, and none of the three below
    // is read. Above 0 it is the speed, metres a second, the vehicle does
    // not pass under its own pedal on the level, and the pedal is a push:
    // `maxEngineTorque` is the torque at the driven wheels in all, held
    // full up to `fullTorqueTo` of the top speed and falling from there to
    // `torqueAtTopSpeed` of itself just short of it (98 %), then to none
    // at it; backing, its top is `reverseSpeed` of the top speed. The push
    // is each driven wheel's on the ground it stands on, the way it
    // points, and no more than its tyre grips with there; a wheel in the
    // air pushes nothing. A vehicle whose drag is more than that last push
    // stops short of its top.
    float topSpeed = 0.0f;
    float fullTorqueTo = 0.5f;
    float torqueAtTopSpeed = 0.3f;
    float reverseSpeed = 0.3f;
    // What slows it with no pedal: `drag`, the share of its speed along
    // its own facing it loses a second (the air), and `rollingDrag`, the
    // metres a second squared its wheels lose rolling free (held as a
    // touch of every brake).
    float drag = 0.0f;
    float rollingDrag = 0.0f;

    static const std::vector<SpecNumber<VehicleSpec>>& Numbers()
    {
        static const std::vector<SpecNumber<VehicleSpec>> numbers = {
            {"maxEngineTorque", &VehicleSpec::maxEngineTorque, 500.0f},
            {"maxBrakeTorque", &VehicleSpec::maxBrakeTorque, 1500.0f},
            {"maxSteerAngle", &VehicleSpec::maxSteerAngle, 30.0f},
            {"ackermann", &VehicleSpec::ackermann, 0.0f},
            {"centerOfMassX", &VehicleSpec::centerOfMassX, 0.0f},
            {"centerOfMassY", &VehicleSpec::centerOfMassY, 0.0f},
            {"centerOfMassZ", &VehicleSpec::centerOfMassZ, 0.0f},
            {"inertiaScale", &VehicleSpec::inertiaScale, 1.0f},
            {"maxLeanAngle", &VehicleSpec::maxLeanAngle, 180.0f},
            {"topSpeed", &VehicleSpec::topSpeed, 0.0f},
            {"fullTorqueTo", &VehicleSpec::fullTorqueTo, 0.5f},
            {"torqueAtTopSpeed", &VehicleSpec::torqueAtTopSpeed, 0.3f},
            {"reverseSpeed", &VehicleSpec::reverseSpeed, 0.3f},
            {"drag", &VehicleSpec::drag, 0.0f},
            {"rollingDrag", &VehicleSpec::rollingDrag, 0.0f},
        };
        return numbers;
    }

    bool operator==(const VehicleSpec& other) const
    {
        for (const SpecNumber<VehicleSpec>& number : Numbers())
        {
            if (this->*number.field != other.*number.field)
            {
                return false;
            }
        }
        return true;
    }
};

// A wheel of the Vehicle its object is a child of. Where the object stands
// under its parent when the scene is applied is where its suspension hangs
// from; the engine then places it each step, at the wheel's centre, turned as
// the wheel rolls and steers about its own X. It has no Collider: a wheel is
// a ray cast down from the chassis, not a body.
struct WheelSpec
{
    float radius = 0.3f;
    float width = 0.2f;
    // How far the wheel's centre can hang below where it is hung from,
    // metres; how many times a second the spring swings and how fast that
    // dies (0 never, 1 at once).
    float suspensionLength = 0.3f;
    float suspensionFrequency = 1.5f;
    float suspensionDamping = 0.5f;
    // Turned by the steering; turned by the engine.
    bool steers = false;
    bool drives = true;

    // Its grip (sands-engine.md E100), as a tyre's friction against what it
    // stands on (the geometric mean of this and that Collider's own
    // friction): along its rolling, `gripAlong` where it grips best (a
    // slip of 6 % of its speed) and `slideAlong` once it spins or locks (20
    // % and past); across it, `gripAcross` where it grips best, at
    // `gripAngle` degrees between where it points and where it goes, and
    // `slideAcross` from `slideAngle` degrees on. A slide above its grip is
    // a tyre that holds better sliding, which no tyre is.
    float gripAlong = 1.2f;
    float slideAlong = 1.0f;
    float gripAcross = 1.2f;
    float slideAcross = 1.0f;
    float gripAngle = 3.0f;
    float slideAngle = 20.0f;
    // The bar against roll between this wheel and the one across the
    // vehicle from it (the same place along it), as a share of this
    // wheel's own spring: at 1 it is about as stiff as the spring, so the
    // vehicle leans about half as far in a turn. The mean of the two
    // wheels' numbers, none while both are 0. Past 2 or so the wheels
    // start to hop on rough ground.
    float antiRoll = 0.0f;
    // The share of the Vehicle's `maxBrakeTorque` its brake holds it with,
    // and its hand brake: below 0, the hand brake holds a wheel that does
    // not steer with twice that torque and one that steers with none, as a
    // vehicle always had it.
    float brake = 1.0f;
    float handBrake = -1.0f;

    static const std::vector<SpecNumber<WheelSpec>>& Numbers()
    {
        static const std::vector<SpecNumber<WheelSpec>> numbers = {
            {"radius", &WheelSpec::radius, 0.3f},
            {"width", &WheelSpec::width, 0.2f},
            {"suspensionLength", &WheelSpec::suspensionLength, 0.3f},
            {"suspensionFrequency", &WheelSpec::suspensionFrequency, 1.5f},
            {"suspensionDamping", &WheelSpec::suspensionDamping, 0.5f},
            {"gripAlong", &WheelSpec::gripAlong, 1.2f},
            {"slideAlong", &WheelSpec::slideAlong, 1.0f},
            {"gripAcross", &WheelSpec::gripAcross, 1.2f},
            {"slideAcross", &WheelSpec::slideAcross, 1.0f},
            {"gripAngle", &WheelSpec::gripAngle, 3.0f},
            {"slideAngle", &WheelSpec::slideAngle, 20.0f},
            {"antiRoll", &WheelSpec::antiRoll, 0.0f},
            {"brake", &WheelSpec::brake, 1.0f},
            {"handBrake", &WheelSpec::handBrake, -1.0f},
        };
        return numbers;
    }

    bool operator==(const WheelSpec& other) const
    {
        for (const SpecNumber<WheelSpec>& number : Numbers())
        {
            if (this->*number.field != other.*number.field)
            {
                return false;
            }
        }
        return steers == other.steers && drives == other.drives;
    }
};

// A character that walks (jolt-physics.md M4): a capsule the game moves by a
// velocity, which slides along walls, climbs slopes and steps, stands on
// what is under it and is carried by it, pushes bodies and is not knocked
// over. It is its own collider, upright along Y, as wide as the larger of the
// object's X and Z scale and as tall as its Y: an object with one needs no
// Collider and no Rigidbody, and has neither's body if it has them.
struct CharacterControllerSpec
{
    // The steepest ground it stands and walks on, degrees from level; on
    // steeper it slides.
    float slopeLimit = 45.0f;
    // The highest step it walks up without a jump, metres.
    float stepHeight = 0.3f;
    // What it weighs on what it stands on, and how hard it pushes, newtons.
    float mass = 70.0f;
    float pushForce = 100.0f;
    // Falls by the scene's gravity while nothing is under it.
    bool useGravity = true;
    // One of the scene's "physics" layers; empty is "Default".
    std::string layer = "";
    // The layer of the kinematic capsule other bodies, rays and touches
    // meet it as; empty is `layer`. A body whose layer meets `layer` and
    // not this one is met by the character and does not meet it: it shoves
    // the character out of its way and is not stopped by it (E105).
    std::string bodyLayer = "";

    bool operator==(const CharacterControllerSpec& other) const
    {
        return slopeLimit == other.slopeLimit && stepHeight == other.stepHeight && IsSameButClimb(other);
    }
    // The same but for the slope and the step, which a character takes
    // where it stands and is not made again for.
    bool IsSameButClimb(const CharacterControllerSpec& other) const
    {
        return mass == other.mass && pushForce == other.pushForce && useGravity == other.useGravity &&
               layer == other.layer && bodyLayer == other.bodyLayer;
    }
};

// What holds the object's body to another's, or to the world (jolt-physics.md
// M3). The object needs a Rigidbody; `connectedTo` names the other object,
// which needs a Collider or a Rigidbody, and empty is the world itself. The
// joint is made where the two stand when the scene is applied: that is its
// rest, and a hinge's angle and a slider's travel count from there.
struct JointSpec
{
    // "fixed": the two move as one. "hinge": they turn about `axis` through
    // `anchor`, a door, a wheel. "slider": they slide along `axis`, a drawer,
    // a lift. "distance": `anchor` and `connectedAnchor` stay a length apart,
    // a rope (with `spring`, an elastic one). "ball": `anchor` is held on
    // `connectedAnchor` and the two turn every way about it, a trailer's
    // hitch. Its rest is not how they stood but the two turned alike, so it
    // may be made with a trailer already turned; and the two never meet each
    // other, so their shapes may reach over it.
    std::string kind = "fixed";
    std::string connectedTo = "";
    // The point the joint is at and the direction it turns about or slides
    // along, in this object's own space (the anchor scaled with it, like a
    // Collider's centre).
    float anchorX = 0.0f;
    float anchorY = 0.0f;
    float anchorZ = 0.0f;
    float axisX = 0.0f;
    float axisY = 1.0f;
    float axisZ = 0.0f;
    // A distance joint's other end, and the point of the connected object a
    // ball is held at: in the connected object's space, or the world's when
    // it is connected to none.
    float connectedAnchorX = 0.0f;
    float connectedAnchorY = 0.0f;
    float connectedAnchorZ = 0.0f;
    // With `hasLimits`: a hinge turns between `minimum` and `maximum`
    // degrees (-180 to 0 and 0 to 180), a slider travels between them in
    // metres, a distance joint's ends keep between them in metres. A ball
    // twists about `axis` between them in degrees, and `axis` swings off its
    // rest no further than `swingAside` degrees to either side and `swingUp`
    // up or down, up being the object's own Y. Without, a hinge, a slider
    // and a ball are free and a distance joint keeps the length its ends
    // were apart.
    bool hasLimits = false;
    float minimum = 0.0f;
    float maximum = 0.0f;
    float swingAside = 45.0f;
    float swingUp = 45.0f;
    // A motor, for a hinge (degrees a second, newton metres at most) and a
    // slider (metres a second, newtons at most): none while `motorForce` is
    // 0. A ball has none, and is held against turning by up to `motorForce`
    // newton metres.
    float motorSpeed = 0.0f;
    float motorForce = 0.0f;
    // A distance joint as a spring: how many times a second it swings, 0 for
    // a stiff one, and how fast that dies (0 never, 1 at once).
    float spring = 0.0f;
    float damping = 0.0f;

    bool operator==(const JointSpec& other) const
    {
        return kind == other.kind && connectedTo == other.connectedTo && anchorX == other.anchorX &&
               anchorY == other.anchorY && anchorZ == other.anchorZ && axisX == other.axisX &&
               axisY == other.axisY && axisZ == other.axisZ && connectedAnchorX == other.connectedAnchorX &&
               connectedAnchorY == other.connectedAnchorY && connectedAnchorZ == other.connectedAnchorZ &&
               hasLimits == other.hasLimits && minimum == other.minimum && maximum == other.maximum &&
               swingAside == other.swingAside && swingUp == other.swingUp && motorSpeed == other.motorSpeed && motorForce == other.motorForce && spring == other.spring &&
               damping == other.damping;
    }
};

// The scene's "physics": what pulls every body, and which layers meet. Two
// layers meet unless a pair of `ignoredPairs` names them (a layer may be
// paired with itself). "Default" is always a layer, named or not.
struct PhysicsSpec
{
    float gravityX = 0.0f;
    float gravityY = -World::StandardGravity;
    float gravityZ = 0.0f;
    std::vector<std::string> layers;
    std::vector<std::pair<std::string, std::string>> ignoredPairs;
};

// What the Game view is drawn through (camera-object.md): the lens. Where the
// camera stands and which way it looks are its Transform's — it looks down its
// own -Z with its own +Y up — and its scale is only the box it is picked by.
struct CameraSpec
{
    // The vertical field of view, in degrees.
    float fieldOfView = World::CameraFovDegrees;
    float nearPlane = World::CameraNear;
    float farPlane = World::CameraFar;
    // The camera's feed: a picture of its own, `feedWidth` by `feedHeight`
    // pixels (World::MaximumCameraFeedSide at most), drawn every frame from
    // where the camera stands, whether or not the Game view is drawn through
    // it; none while either is 0. A MeshRenderer's "texture" or a
    // SpriteRenderer's "sprite" shows it by the name "camera:<the camera's
    // object's name>" (AssetService::IsLivePictureName): a monitor, a mirror,
    // a scope. It is drawn by a program of its own, not the picture's
    // (SceneRenderer::DrawCameraFeeds): every opaque MeshRenderer, lit by the
    // sun, the fill and the lamps nearest the camera, with no shadow, and
    // hazed over distance; nothing that is seen through, no sprite, text,
    // particle, heightfield or sky. `feedLook` is how it is shown: "" as
    // drawn, "cctv" as a security camera's — grey, in scan lines, noisy, and
    // torn across where its signal slips.
    int feedWidth = 0;
    int feedHeight = 0;
    std::string feedLook = "";
};

// A lamp (graphics-quality.md M4): light from the object's place, the same to
// every side ("point") or in a cone down its own -Z ("spot"), as a camera
// looks. Its colour; its candela, what it gives a face turned to it a metre
// away in lux; the metres it reaches, its light falling with the square of
// the distance and brought smoothly to none there; a spot's cone, its whole
// angle in degrees, and the whole angle within which it is at full strength;
// and whether it casts shadows. As many as a scene likes: the view's clusters
// list the lamps each part of it needs.
struct LightSpec
{
    std::string kind = "point";
    std::string colorHex = "#FFFFFF";
    float intensity = 1000.0f;
    float range = 10.0f;
    float spotAngle = 60.0f;
    float innerSpotAngle = 40.0f;
    bool castsShadows = false;
};

// A picture painted on a surface: a stamp on a floor, an arrow, a number on a
// wall (SceneDecals.h). It lies in the object's own XY plane as a sprite does,
// spanning 2·scaleX by 2·scaleY and seen from its own +Z, and becomes the
// colour of the surface that runs through it there: so it is lit, shaded and
// worn as the surface is, and a ground layer over the surface hides it. Raster
// alone; it casts nothing and no body touches it.
struct DecalSpec
{
    // An image file in the project's assets folder, painted where its alpha
    // says; empty paints the whole rectangle.
    std::string image = "";
    // Multiplies the image; white leaves it as it was drawn.
    std::string colorHex = "#FFFFFF";
    float opacity = 1.0f;
    // The paint's own, in place of the surface's: 0 a mirror to 1 chalk.
    float roughness = 0.9f;
    // How much of it is worn off, 0 new to 1 mostly gone, in spots of its own.
    float wear = 0.0f;
    // How far before and behind its plane a surface is painted, in metres.
    float reach = 0.05f;
    // The one surface it is on: an object by its name, or, empty, the ground
    // (every Heightfield). Nothing else near it is painted.
    std::string surface = "";
    // Where two lie over each other the higher order is on top.
    int order = 0;
};

// A flat shape or image in the object's own XY plane, facing its own +Z
// (ui-objects.md D2): unlit, seen from both sides, blended over what is behind
// it, casting and receiving no shadow. The quad spans 2·scaleX by 2·scaleY.
// Its shape's measures (cornerRadius, thickness, outlineWidth, softness) are
// shares of the quad's shorter half side (game-ui.md D4); its backdrop's blur
// is in world units.
struct SpriteRendererSpec
{
    // "square", "circle", "rounded" or "arc", drawn by the shader at any size;
    // any other name is an image file in the project's assets folder.
    std::string sprite = "square";
    // Multiplies the image; white leaves it as it was drawn.
    std::string colorHex = "#FFFFFF";
    float opacity = 1.0f;
    // 0 (square) to 1; below 0, none named: 0.5 for "rounded", else 0.
    float cornerRadius = -1.0f;
    // An arc's sweep, clockwise as seen from the front (0 to the right, 90
    // down), and its band's share of the radius.
    float startDegrees = 0.0f;
    float endDegrees = 360.0f;
    float thickness = 0.2f;
    float outlineWidth = 0.0f;
    std::string outlineColorHex = "#FFFFFF";
    bool fill = true;
    float softness = 0.0f;
    // On the UI layer in the Game view, how much what is drawn behind the
    // sprite is blurred within its shape before the sprite is drawn over it,
    // as CSS's backdrop-filter: blur() does: the blur's standard deviation in
    // world units. 0, none; elsewhere it is not drawn (game-ui.md M8).
    float backdropBlur = 0.0f;
    // "world" (among what is seen through) or "ui" (last in the Game view,
    // over everything, by `order`: higher over lower; game-ui.md D3).
    std::string layer = "world";
    int order = 0;
};

// One line of text in the object's own XY plane, facing its own +Z
// (ui-objects.md D3), drawn by the runtime's text package. NOT scaled by the
// Transform: its size is its own, so a label on a wide button does not stretch
// with it, and a text-only object's scale is only the box it is picked by.
struct TextRendererSpec
{
    // UTF-8, as the JSON holds it. Every character the font has is drawn; one
    // it lacks is its .notdef box.
    std::string text = "Text";
    std::string colorHex = "#FFFFFF";
    // The line's height, ascent to descent, in world units.
    float size = 0.5f;
    // Where the object's origin sits on the line: "left", "center" or "right".
    // The line's vertical middle is on the origin whatever it is.
    std::string align = "center";
    // A .ttf or .otf in the project's assets folder; empty for the runtime's
    // own face (game-ui.md D5).
    std::string font;
    float opacity = 1.0f;
    std::string layer = "world";
    int order = 0;
    // The room between two letters, in ems of the font, as CSS's
    // letter-spacing (none after the last): 0.18 spaces out a label in
    // capitals; below 0 draws them closer (game-ui.md M6).
    float letterSpacing = 0.0f;
    // Each figure 0 to 9 in a cell of one width, its face's widest figure's,
    // so a count keeps its width as its digits change (game-ui.md M6).
    bool tabularFigures = false;
    // How soft its letters' edges are, as a share of the line: each edge
    // fades from that far outside its outline to that far inside it, as a
    // blurred copy's does (a CSS text-shadow's blur over the line's height
    // is about it). Up to 0.125, what the glyphs' field holds; 0 is the
    // pixel's own edge (game-ui.md M7).
    float softness = 0.0f;
};

// Particles a game writes as data (scene-objects.md M4): the scene says how
// they are drawn, never what the particles are, which the game's code writes
// while it runs (SceneService::Particles) and nothing saves. One object with
// one is a whole effect.
struct ParticleSystemSpec
{
    // "mesh" (copies of a mesh) or "puff" (soft puffs facing the camera).
    std::string mode = "mesh";
    // "world" (where the game puts them) or "local" (in the object's own
    // space, moving with it).
    std::string space = "world";
    // A mesh system's mesh and material, read from the same entry as a
    // MeshRenderer's fields are; its drawDistance is the system's in either
    // mode.
    MeshRendererSpec meshRenderer;
    // A puff system's softness and sun glow, and whether it is drawn as 2D
    // sprites: whole to their edges (crisp), lit by their own light (glow,
    // brightness) and lying flat instead of facing the camera (flat),
    // sands-engine.md E55; and whether its puffs are bits of the ground, lit
    // as a surface is and not as dust (solid), E56 (ParticleSystemComponent).
    float softMetres = 0.5f;
    float sunGlow = 1.0f;
    bool crisp = false;
    float glow = 0.0f;
    float brightness = 1.0f;
    bool flat = false;
    bool solid = false;
    // How far in front of a puff what is drawn may stand and the puff still
    // be seen through it, E60 (ParticleSystemComponent).
    float seenThroughMetres = 0.0f;
    // How much of the sun's light its puffs take from what is behind them,
    // and how near the camera they fade away, E121 (ParticleSystemComponent).
    float dustShade = 0.0f;
    float nearMetres = 0.0f;
    // A puff system's picture in place of the round soft dot, a flipbook of
    // imageColumns by imageRows cells, and whether its puffs are lit across
    // their face as a ball is (graphics-quality.md M5,
    // ParticleSystemComponent).
    std::string image;
    int imageColumns = 1;
    int imageRows = 1;
    bool litAcross = false;
    // Whether that picture is twice as wide and holds the light of six ways,
    // in place of its colour (sands-engine.md E115, ParticleSystemComponent).
    bool litSixWays = false;
    // Whether its puffs are the ground's own dust, in the colours of its
    // GroundLayer's shade and night (ParticleSystemComponent).
    bool ofGround = false;
    // How a veil looks: `"veil": {...}` in the entry, each field of VeilLook
    // where it is not the default.
    VeilLook veil;
    // How its puffs are born, move and fade where the engine moves them
    // (sands-engine.md E116): `"motion": {...}` in the entry, each field of
    // ParticleMotion where it is not the default; absent, the game's to write.
    std::optional<ParticleMotion> motion;
};

// Which clip of its mesh's rig the object plays (skeletal-animation.md D2),
// Unity's Animator: `{"type": "Animator", "clip": "idle", "speed": 1, "loop":
// true}`. Its MeshRenderer draws a rigged .glb or .gltf (MeshRig.h); without
// an Animator a rigged mesh stands in its rest pose. A stopped world shows
// the clip's first frame, a run plays it on, and Stop puts it back there
// (D8). What the run does with it — the time, a fade — is never saved.
struct AnimatorSpec
{
    // The clip's name as the file gives it; empty for the rest pose.
    std::string clip;
    // How fast it plays, 1 as made; below 0, backwards.
    float speed = 1.0f;
    // Whether it starts again at its end, or holds its last frame.
    bool loop = true;
};

// One field a Behaviour component carries in the scene: data of the game's own
// that the engine keeps without knowing what it means, as a script's
// serialized fields are in Unity — a road's points, a building's boxes. The
// value is the field's JSON, compact (`2`, `true`, `"north"`, `[[0,0,0]]`), so
// this header stays free of any JSON library and a value the engine never
// reads goes back into the file as it came.
struct BehaviourField
{
    std::string name;
    std::string valueJson;
};

// One object: its name, the Transform every object has, and the components it
// has of the rest.
struct EntitySpec
{
    std::string name = "Unknown";
    TransformSpec transform;
    std::optional<MeshRendererSpec> meshRenderer;
    std::optional<ColliderSpec> collider;
    std::optional<RigidbodySpec> rigidbody;
    std::optional<JointSpec> joint;
    std::optional<CharacterControllerSpec> characterController;
    std::optional<VehicleSpec> vehicle;
    std::optional<WheelSpec> wheel;
    std::optional<CameraSpec> camera;
    std::optional<LightSpec> light;
    std::optional<DecalSpec> decal;
    std::optional<SpriteRendererSpec> spriteRenderer;
    std::optional<TextRendererSpec> textRenderer;
    std::optional<ParticleSystemSpec> particleSystem;
    std::optional<AnimatorSpec> animator;
    // The GroundLayer component (ground-layer-component.md D3): how the
    // layer lying on this object's ground looks. Where it lies, what is
    // whole and what bare, is a game's (GroundLayerSpec's layout).
    std::optional<GroundLayerLook> groundLayer;
    // The Behaviour component, by the name its code is registered under in the
    // project's own module (`GHOST_BEHAVIOUR(Name)` in src/behaviours/,
    // every-project-native.md D6): `{"type": "Behaviour", "name": "Spinner"}`.
    // Empty => no behaviour.
    std::string behaviourName;
    // The Behaviour component's "fields", by name (the order the parser reads
    // them in, and so the order they are saved in). None without a behaviour.
    std::vector<BehaviourField> behaviourFields;
};

// How a scene is lit and drawn (path-tracing.md D3).
enum class SceneLighting
{
    // The raster renderer: the sun through a shadow map, and a fill light that
    // reaches every face alike. What every scene was before it could say.
    Raster,
    // Light carried by rays, bounced and occluded, where the machine has a
    // tracer; the raster renderer where it has none.
    PathTraced
};

// The name a scene file gives it: "raster", "pathTraced".
inline const char* SceneLightingName(SceneLighting lighting)
{
    return (lighting == SceneLighting::PathTraced) ? "pathTraced" : "raster";
}

// False, leaving `outLighting` alone, for a name that is neither.
inline bool SceneLightingFromName(const std::string& name, SceneLighting& outLighting)
{
    if (name == "raster")
    {
        outLighting = SceneLighting::Raster;
        return true;
    }
    if (name == "pathTraced")
    {
        outLighting = SceneLighting::PathTraced;
        return true;
    }
    return false;
}

// The light a scene is lit by: one sun, the fill light the sun does not reach,
// and the sky. Every default is what the engine lit every scene with before a
// scene could say, so a scene without an "environment" block renders exactly as
// one did — and is saved back without one.
//
// Two of the colours default to EMPTY for that reason. The engine's own fill
// light (0.12058 of white, in linear units) and its own sky (whatever the editor
// draws behind the viewport) are not any "#RRGGBB"; empty means "the engine's",
// the way an empty texture means "none".
// A lamp (Sands E71): a light at a point of the world, the same to every
// side, which lights what faces it by its distance and casts no shadow.
struct LocalLightSpec
{
    glm::vec3 position = glm::vec3(0.0f);
    std::string colorHex = "#FFFFFF";
    // In candela: what it gives a face turned to it a metre away, in lux.
    // A full moon in these scenes gives level ground some tens of lux, so a
    // lamp of a few thousand lights a pool a few metres across by night
    // and nothing that shows under the sun.
    float intensity = 0.0f;
    // The metres it reaches: its light falls with the square of the
    // distance and is brought smoothly to none here.
    float range = 10.0f;
};

struct EnvironmentSpec
{
    // A direction pointing AT the sun; the renderer normalises it. How high the
    // sun stands is its y against its length: straight up is noon, a y near
    // zero a sunset whose shadows run long.
    float sunDirectionX = 0.4f;
    float sunDirectionY = 1.0f;
    float sunDirectionZ = 0.6f;

    // The sun by the hour (photoreal.md M6a): "sunTime": {"hour", "latitude",
    // "dayOfYear", "north"}. Named, it sets where the sun stands — the sun at
    // that solar time (noon its highest), that latitude in degrees (+ north)
    // and that day of the year (1 to 365; 172 the June solstice) — and
    // sunDirection is not read. North is the world's -Z turned by `north`
    // degrees toward +X; east is a quarter turn on from it. Under a physical
    // sky the sun's colour is then that hour's too.
    bool hasSunTime = false;
    float sunHour = 12.0f;
    float sunLatitude = 45.0f;
    float sunDayOfYear = 172.0f;
    float sunNorth = 0.0f;

    // The sunlight's colour. It multiplies the sun's light, so "#FFFFFF" is the
    // default daylight's colour; how strong the sun is, is the next field's.
    std::string sunColorHex = "#FFFFFF";

    // How strong the sun is: 1 is the default daylight, 3 a harsh desert noon.
    // Light past what the screen can show is rolled off by the renderer's tone
    // curve rather than clipped, so a strong sun keeps its colours.
    float sunIntensity = 1.0f;

    // What all the light is multiplied by before that curve — the camera's
    // exposure. Below 1 brings a scene lit by a strong sun back down.
    float exposure = 1.0f;

    // The light that reaches what the sun does not, shaded faces and shadows
    // alike. Empty for the engine's neutral fill, which is about "#626262".
    std::string ambientColorHex = "";

    // What the Game view shows wherever nothing is drawn. Empty for the
    // editor's own scene background behind the viewport.
    std::string skyColorHex = "";

    // The light's colours (Sands E27), drawn raster (a traced frame carries
    // its own bounce), each none unless the scene names it, and a scene that
    // names none is lit as it was, to the bit; under either sky.
    // "bounceColor": the ground's colour. The fill is then the sky's above
    // and the sunlit ground's below, a face lit by each as far as it looks up
    // or down (a metal by where it reflects), not the same from every side.
    // Under a physical sky the fill is taken from the world round the camera,
    // and this is the ground of a world with neither a heightfield nor a sea.
    std::string bounceColorHex = "";
    // "shadeColor" and "shadeAmount" (0 to 1): the share of what a surface
    // sends back that the fill gave it, tinted that far by this hue (the
    // colour over its own luminance), so a shadow is cooled or warmed over
    // the colour it falls on, as a painter's is, instead of being the sky's
    // light times the surface alone.
    std::string shadeColorHex = "";
    float shadeAmount = 0.0f;
    // "sunEdgeColor" and "sunEdgeWidth" (0 to 1): the sun's light tinted
    // toward this colour where it ends, over that much of its lit share —
    // where a face turns away from the sun, and in a shadow's penumbra.
    std::string sunEdgeColorHex = "";
    float sunEdgeWidth = 0.0f;

    // A stylised light (Sands E28), raster, each none unless named, for a
    // look less like a photograph: "cel": {"edge", "width", "amount"} puts
    // the sun's lit share through a soft step at `edge` (0 to 1), `width`
    // wide, mixed in by `amount` (0 to 1): a toon's bands of light and shade.
    bool hasCel = false;
    float celEdge = 0.15f;
    float celWidth = 0.1f;
    float celAmount = 1.0f;
    // A cel material (E67): "bands" (1 to 4) steps the face's own lit share
    // into that many flat bands, each at its own level of the sun's light
    // (the first at `edge`, the rest evenly above it), so a face turned to a
    // low sun keeps its warm light where E28's single step dims it with the
    // sun's height; 0 is E28's step. "shine" (0 to 1) is how much of the
    // sun's highlight and of the sky's reflection what stands keeps, 1 all.
    // "near" (metres, Sands E70; 0, none) is how near the camera a surface
    // is drawn with no step at all, the step whole from 2.4 times as far:
    // a cel's bands say a shape at a distance, and on what is held before
    // the camera, a hand or a tool filling a quarter of the picture, they
    // are blotches. An ink line's creases (E66c) fade with them, its
    // outline kept.
    float celBands = 0.0f;
    float celShine = 1.0f;
    float celNearMetres = 0.0f;
    // The light through a ramp of designed colours (Sands E61b), raster,
    // none unless named: "lightRamp": {"shade", "turn", "lit", "edge",
    // "softness", "amount", "highlight"}. The light on a face (its sun and
    // its fill) is tinted by where the sun's lit share on it falls, against
    // level ground's in the sun (1, at any hour): the shade's colour where
    // none reaches, the turn's at `edge` (0 to 1), the
    // lit's past `edge + softness`, each a hue at the light's own luminance
    // (the colour over its luminance), mixed in by `amount` (0 to 1); in
    // place of the shade's tint ("shadeColor") while named. `highlight` (0 to
    // 1) is the share of the sun's highlight a surface that is not metal
    // keeps, for a matte look. `grain` (Sands E66d, 0 to 1) lays a grain
    // on the faces in its shade, fixed to the surface in its object's own
    // frame, none past `edge + softness`: that share darker and lighter at
    // most; `grainPixels` (1 to 8) a grain's size in the picture's pixels,
    // its cells a power of two of the object's units blended across the
    // step. None unless named.
    bool hasLightRamp = false;
    std::string lightRampShadeHex = "#9A5A50";
    std::string lightRampTurnHex = "#E8945A";
    std::string lightRampLitHex = "#FFFFFF";
    float lightRampEdge = 0.15f;
    float lightRampSoftness = 0.3f;
    float lightRampAmount = 1.0f;
    float lightRampHighlight = 1.0f;
    float lightRampGrain = 0.0f;
    float lightRampGrainPixels = 2.0f;
    // What stands painted (Sands E61d), raster, none unless named:
    // "meshPaint": {"strokes", "strokeMetres", "edges", "flatten", "reach"}.
    // On a mesh (never a heightfield or a ground layer): strokes of a brush
    // laid on each face in the world by its own way, long and level,
    // `strokeMetres` wide, its colour lighter and darker by up to `strokes`
    // (0 to 1) of itself, gone where a stroke is under a few pixels wide; a
    // painted light along every edge that bulges, `edges` (0 to 2) of the
    // light on level ground; and its maps (its texture and its normal map)
    // drawn `flatten` (0 to 1) of the way toward their mean round the point
    // (eight texels either way; its normal toward the face's), so its
    // photograph's detail gives way to the paint; all of it fading out
    // between half of `reach` metres and `reach`.
    bool hasMeshPaint = false;
    float meshPaintStrokes = 0.1f;
    float meshPaintStrokeMetres = 0.12f;
    float meshPaintEdges = 0.35f;
    float meshPaintFlatten = 0.5f;
    float meshPaintReach = 40.0f;
    // "fillStrength": the fill and its bounce times this (1 none; more makes
    // shadows lighter and softer, as a toy's under a bright room's light).
    float fillStrength = 1.0f;
    // What stands' own light (Sands E107), raster, each none unless named:
    // "standingFill", its fill times this over the scene's (1 none), and
    // "standingShadeColor" with "standingShadeAmount" (0 to 1), its shade's
    // hue in place of "shadeColor" and "shadeAmount". What stands is every
    // mesh but the ground: not a heightfield, not under a ground layer, not
    // drawn as the road. So a scene whose ground is tuned to a picture can
    // lift and warm the shade on its walls and its props alone, the ground's
    // light as it was.
    float standingFill = 1.0f;
    std::string standingShadeColorHex = "";
    float standingShadeAmount = 0.0f;
    // What the sunlit ground throws up onto what stands, raster, none unless
    // named: "standingBounce" times the sun's light on level ground (1, what
    // a ground of "standingBounceColor" in the sun all round gives a face
    // looking straight down; 0, the default, none), by how far a face looks
    // down: none looking up, "standingBounceSides" (0 to 1) of it upright,
    // all of it looking down; and an upright face by the ground half of it,
    // which is the light's own share, going over to its "Sides" as it rises,
    // 63 % of the way "standingBounceRise" metres up (0, its "Sides" from the
    // ground on), so what stands is warm at its foot. It is read off the
    // ground round the point: a fifth of it over ground its GroundLayer has
    // been taken off, and under half of it where that ground lies in a
    // shadow. It is beside the fill, which takes its ground from the cube of
    // the world round the camera, and is not tinted by the shade's hue. The
    // ground, a ground layer and a road are never lit by it, so their own
    // colours stay as they are.
    float standingBounce = 0.0f;
    std::string standingBounceColorHex = "#FFFFFF";
    float standingBounceSides = 0.1f;
    float standingBounceRise = 1.0f;
    // "rim": {"color", "strength", "power"}: light a face gives back where it
    // turns from the camera, its own colour times this colour, `strength`
    // times the light on the ground, by (1 - its facing) to the `power`: the
    // glow round a toy's edges.
    bool hasRim = false;
    std::string rimColorHex = "#FFFFFF";
    float rimStrength = 0.3f;
    float rimPower = 3.0f;
    // "weathering": {"color", "amount"}: every mesh drawn as one that has
    // stood in the desert (realistic-look.md M1): a film of dust of this
    // colour over it, dust settled where it faces up, its edges worn lighter
    // where the face bends, and its colour and roughness broken up over the
    // world; `amount` 0 to 2, 1 as designed. None unless named; the ground
    // and a road are never weathered.
    bool hasWeathering = false;
    std::string weatheringColorHex = "#E8BC8E";
    float weatheringAmount = 1.0f;
    // "coat": {"amount", "roughness"}: a clear lacquer over every mesh
    // (realistic-look.md M1b), as a toy's or a car's: the sky reflected in
    // it by Fresnel's share, more toward a face's edge, and the sun's
    // highlight off its own smooth surface, over whatever the mesh's own
    // material is; none where weathering's dust has settled. `amount` 0 to
    // 1, `roughness` 0.02 to 1. None unless named; never the ground or a
    // road.
    bool hasCoat = false;
    float coatAmount = 1.0f;
    float coatRoughness = 0.15f;

    // Ambient occlusion (Sands E29), raster, none unless named:
    // "ambientOcclusion": {"radius", "strength", "distance"} darkens the
    // light the fill gives the opaque picture where things crowd each other
    // — under and round what stands on the ground, in corners and creases —
    // as the depth it was drawn with says: surfaces within `radius` metres of
    // each other, at most `strength` (0 to 1) of a point's fill taken away,
    // its sunlight kept (E32), out to `distance` metres from the camera,
    // fading over its second half.
    bool hasAmbientOcclusion = false;
    float ambientOcclusionRadius = 1.0f;
    float ambientOcclusionStrength = 0.6f;
    float ambientOcclusionDistance = 120.0f;

    // The shadows' own sun and the sky in what is painted (Sands E30),
    // raster, each none unless named, and a scene that names neither is
    // drawn to the bit as before.
    // "shadowAngularDiameter": the disk, in degrees, the sun's shadows are
    // cast from (SunShadowMap::SetSunCone's percentage-closer soft shadows),
    // apart from the sun drawn in the sky, so a stylised scene's shadows can
    // be soft away from what casts them and sharp where it touches without
    // a bigger sun. Unnamed, a physical sky's shadows are its sun's own
    // disk's (sunAngularDiameter) and every other scene's a point's.
    bool hasShadowAngularDiameter = false;
    float shadowAngularDiameter = 0.53f;
    // "skyReflection", 0 to 4: how much of the fill a surface that is not a
    // metal reflects, times its Fresnel share, which grows toward the edges it
    // turns from the camera and shrinks as it roughens: the sky's light from
    // above and, with a bounceColor, the sunlit ground's from below, the
    // horizon between them as sharp as the surface is smooth. 1 is a
    // dielectric's own share, which a satin paint shows only at its very
    // edges; more is a lacquer's or a rendered picture's, the share held to
    // the whole of the surface's light.
    float skyReflection = 0.0f;

    // A haze over distance and a layer of clouds (Sands E35), raster, each
    // none unless named, and a scene that names neither is drawn to the bit
    // as before.
    // "haze": {"color", "amount", "start", "distance", "degrees"}: what the
    // Game view sees farther than `start` metres is taken toward the light a
    // level surface of `color` gives back under the scene's sun and fill, so
    // the haze is lit as the ground is, by day, at dusk and under the moon:
    // `amount` (0 to 1) of the way at most, 63 % of that `distance` metres
    // past the start. A physical sky behind the view is taken the whole
    // amount toward it at the horizon and below, and none `degrees` above
    // it, so the far ground meets the sky in the haze. Over the air's own
    // aerial perspective; a traced frame keeps that alone.
    bool hasHaze = false;
    std::string hazeColorHex = "#F2C9A0";
    float hazeAmount = 0.5f;
    float hazeStart = 100.0f;
    float hazeDistance = 1000.0f;
    float hazeDegrees = 8.0f;
    // A tint over distance (Sands E44), raster, in the Game view, none unless
    // named: "distanceTint": {"color", "amount", "start", "distance"}. What is
    // lit farther than `start` metres keeps its light and shade, its light
    // times `color` by `amount` (0 to 1) at most, 63 % of that `distance`
    // metres past the start, as the haze comes: the far world turned toward a
    // hue (a desert's dunes toward red) rather than covered. Before the air
    // and the haze, which still pale it; its glow is left as it is.
    // "flatten" (Sands E61a), 0 to 1, none unless named: by the same curve
    // (without `amount`), what is far has its light and shade drawn that
    // share of the way toward the light a level face of its colour gets
    // there, a cloud's shadow kept: each row of far hills a flatter shape
    // than the one before it, as layered paper is.
    bool hasDistanceTint = false;
    std::string distanceTintColorHex = "#FF7A5A";
    float distanceTintAmount = 0.6f;
    float distanceTintStart = 100.0f;
    float distanceTintDistance = 500.0f;
    float distanceTintFlatten = 0.0f;
    // One air between the eye and what it sees (Sands E89), raster, in the
    // Game view, none unless named; where named it is drawn in place of the
    // haze and the tint over distance, which a scene may keep for a
    // comparison (set_raster_debug's `air` off draws them again).
    // "air": {"density", "heightMetres", "start", "amount", "color", "sky"}:
    // what a point sends is taken down by the air between it and the eye,
    // and the air's own light is added, as games draw it (Hillaire 2020;
    // the big engines' height fog): the air is `density` thick a metre at
    // the ground's height (y = 0), thinning to 37 % every `heightMetres`
    // above it, none of it nearer than `start` metres; `amount` (0 to 1) is
    // the most of the way it takes anything, so a far peak is never wholly
    // the sky's. Its light is the sky's own at the horizon in each
    // direction, as a painted sky draws it, its sun's glow on the sun's
    // side, `sky` (0 to 1) of the way from the light a level surface of
    // `color` gives back under the sun and the fill (all of it unless the
    // sky is painted): a far shade is filled before a lit face is, and the
    // farthest ground meets the sky in the sky's own colour.
    bool hasAir = false;
    float airDensity = 0.0007f;
    float airHeightMetres = 250.0f;
    float airStart = 0.0f;
    float airAmount = 0.9f;
    std::string airColorHex = "#E4EEF0";
    float airSky = 1.0f;
    // A thin mist lying low (Sands, 2027-01-02), raster, in the Game view,
    // none unless named: a second layer beside the air, whose one falloff and
    // one colour cannot both pale a far dune and fill the hollow before it.
    // "mist": {"density", "heightMetres", "start", "end", "amount", "color",
    // "wisps"}: `density` thick a metre at the ground's height (y = 0),
    // thinning to 37 % every `heightMetres` above it, so a hollow holds it
    // and a crest stands clear; none nearer than `start` metres, so what is
    // at hand is seen as it is, and none past `end`, where it has faded out
    // from half as far: the far world is the air's. `amount` (0 to 1) is the
    // most of the way it takes anything. Its light is the hue of `color`, as
    // bright as the air's own (the light on a level surface where there is no
    // air) however deep the colour, one flat colour with no glow in it: it is
    // painted, not a fog.
    // `wisps` (0 to 1) thins and thickens it in long soft streaks.
    bool hasMist = false;
    float mistDensity = 0.03f;
    float mistHeightMetres = 2.5f;
    float mistStart = 12.0f;
    float mistEnd = 600.0f;
    float mistAmount = 0.6f;
    std::string mistColorHex = "#FFB592";
    float mistWisps = 0.5f;
    // "clouds": {"cover", "height", "size", "softness", "shadow", "offset"}:
    // one layer of them `height` metres above y = 0, a pattern of the engine's
    // repeating every `size` metres across the world's X and Z, `cover` (0 to
    // 1) of it cloud, their edges `softness` (0 to 1) of the pattern's range
    // wide. A physical sky behind the Game view draws them, lit by the sun
    // and the fill as a white surface is, greyer where they are thick toward
    // the sun; and in either view their shadows take `shadow` (0 to 1) of the
    // sun's light under them, where the sun's ray meets the layer, so a
    // shadow lies under its cloud. `offset` ([x, z] metres) moves the
    // pattern: the scene's stands still, and a game may move it by its own
    // clock as a wind would.
    bool hasClouds = false;
    float cloudCover = 0.3f;
    float cloudHeight = 1500.0f;
    float cloudSize = 4000.0f;
    float cloudSoftness = 0.15f;
    float cloudShadow = 0.6f;
    float cloudOffsetX = 0.0f;
    float cloudOffsetZ = 0.0f;
    // Clouds drawn as a picture's (Sands E44), each as before unless named:
    // "detail", the octaves the pattern sums (1 to 5, 5 the default): fewer
    // draw rounder, puffier shapes, still `cover` of the sky; "litColor", the
    // colour of their lit side (white unless named); and "shadeColor", the
    // colour of their underside, lit as their lit side is, so a light colour
    // is a light shade: the band of each cloud farthest from the camera, a
    // twentieth of `size` wide, which a layer seen from below draws as the
    // cloud's lowest edge, the rest of it lit, as a painter shades a cloud.
    // Unnamed, their shade is where more cloud lies toward the sun, a white
    // surface lit by a quarter of the sun, as before.
    float cloudDetail = 5.0f;
    std::string cloudLitColorHex = "";
    std::string cloudShadeColorHex = "";
    // Clouds drawn long (Sands E50), round as before unless named:
    // "stretch" (1 to 50), how many times as long as they are wide the
    // pattern draws them, along "stretchAlong" ([x, z], a direction across
    // the world's X and Z, [1, 0] unless named), which a game whose wind
    // moves them names as its wind's, as cloud streets lie along theirs; and
    // "bend" (0 to 1), how far across a long cloud wanders along its length,
    // in shares of `size`, 0 straight. Their shadows are as long and bent.
    float cloudStretch = 1.0f;
    float cloudStretchAlongX = 1.0f;
    float cloudStretchAlongZ = 0.0f;
    float cloudBend = 0.0f;
    // Clouds drawn as cloud is (Sands E50), as before unless named:
    // "thickness" (0 to 20), how deep a cloud is where the pattern is
    // highest, as light goes through it. It takes 1 - e^-thickness of the
    // sky behind it there and less toward its edges, so a thin cloud is
    // seen through, and its shadow is as deep; and it is lit by what of the
    // sun's light comes through it, so its thick middle is its shade colour
    // (unnamed, a white surface lit by a quarter of the sun and the fill,
    // and no underside band) and its edge toward the sun its lit colour.
    // 0 is a picture's cover, its edges `softness` wide. "wisps" (0 to 1):
    // how much a copy of the pattern twice as fine along the clouds and
    // seven times across frays their edges and streaks them, as a thin
    // cloud's fibres.
    float cloudThickness = 0.0f;
    float cloudWisps = 0.0f;
    // Clouds as a volume (Sands E51), raster, in place of the layer where
    // the clouds name "model": "volumetric" ("layer" the default): heaps,
    // towers or flocks of them in a shell from `height` to "top" metres over
    // the planet's curve, marched by rays (CloudVolume) in the Game view
    // under a physical sky, lit by the sun through the air at their height,
    // the sky's light from above and the ground's from below (the scene's
    // bounceColor, or the sky's ground albedo), so a cloud before the sun
    // has a silver lining and a sunset lights them red from below, and far
    // ones fade into the sky. `cover` (0 to 1) is the share of the sky the
    // weather leaves cloud, its edges sharpened by "contrast" (0.5 to 8; 2
    // to 3 is a fair day's); "weatherSize" the metres the weather repeats
    // every, drawn long by `stretch` along `stretchAlong`; `size` and
    // "detailSize" the metres the shape noise and the finer one that wears
    // its edges ("erosion", 0 to 1) repeat every; "kind" how high a cloud
    // rises in the shell (0 a flat layer, 0.5 heaped cumulus, 1 towers);
    // "density" its extinction a metre where it is whole (0.02 to 0.1);
    // "cells" (0 to 1) breaks the weather into an altocumulus's flock;
    // "forward" (0 to 0.95) how much of its light goes on forward, the
    // silver lining; "ambient" (0 to 4) the share of the sky's and the
    // ground's light it takes. `shadow` and `offset` are the layer's, its
    // shadows marched toward the sun (in either view) and the wind moving
    // the weather and the noises alike; `litColor` and `shadeColor`, where
    // named, tint the sun's light in it and the sky's and ground's (a
    // painter's hold on its colours, a grey for a drizzle's deck); the
    // layer's other fields are kept and not read.
    bool hasCloudVolume = false;
    float cloudTop = 4000.0f;
    float cloudContrast = 2.2f;
    float cloudWeatherSize = 30000.0f;
    float cloudDetailSize = 900.0f;
    float cloudKind = 0.55f;
    float cloudDensity = 0.04f;
    float cloudErosion = 0.35f;
    float cloudCells = 0.0f;
    float cloudForward = 0.8f;
    float cloudAmbient = 1.0f;
    // A volume painted (Sands E61c), none unless named: "paint" (0 to 1)
    // draws the sun's light that reaches a point through a soft step at
    // "paintEdge" (0 to 1 of it), "paintSoftness" wide, so a cloud is a lit
    // side and a shade side as a painter's are, its powdered edges with
    // them; "strokeStretch" (1 none, to 8) draws the noise that wears its
    // edges that many times longer along its length (the stretch's way, or
    // X), so they read as strokes of a brush. "paintCrisp" (0 to 1, Sands
    // E70) draws a volume's outline as an edge: where the clouds cover
    // under about a third of what is behind them they are not drawn, and
    // from a little over that they cover it whole, so a cloud is a shape
    // with an edge and not a mist, as far as the number says.
    // "heaps" (0 to 1) draws plump heaps in place of the noises' clouds: a
    // few round lobes run together over a flat foot, whole within and melting
    // at the edge, which `erosion` stirs a little. "heapCover" (0 to 1) is
    // the share of them that stand, one growing or sinking as it moves, and
    // "heapSize" the metres their square of eight by eight repeats over, so
    // each cloud's size with it; `height`, "top", `density` and the light are
    // the volume's. Between 0 and 1 both are drawn, each by its share, so a
    // deck can close over them.
    float cloudHeaps = 0.0f;
    float cloudHeapCover = 0.25f;
    float cloudHeapSize = 32000.0f;
    float cloudPaint = 0.0f;
    float cloudPaintEdge = 0.5f;
    float cloudPaintSoftness = 0.15f;
    float cloudStrokeStretch = 1.0f;
    float cloudPaintCrisp = 0.0f;
    // The scene's lamps (Sands E71), raster, none unless named: "lights":
    // [{"position": [x, y, z], "color": "#RRGGBB", "intensity": candela,
    // "range": metres}]. The eight nearest the camera that reach it or are
    // seen are drawn, on everything the object program draws, the ground
    // with it; a game with a night turns their intensity with the hour.
    std::vector<LocalLightSpec> lights;
    // How much of every lamp's light is lit, the environment's and every
    // Light component's (graphics-quality.md M4): 1, all of it. A game sets
    // it while it runs, to put its lamps out by day; it is never read from a
    // scene or saved.
    float lampShare = 1.0f;
    // The world bent into a dome about the camera (WorldBend.h), raster, in
    // the Game view, none unless named: "worldBend": {"degrees", "metres"}.
    // Far off everything is seen `degrees` lower than it stands, the skyline
    // and the sky by it alike, and by the camera's feet nothing: it comes in
    // over about `metres`. The picture's alone.
    bool hasWorldBend = false;
    float worldBendDegrees = 6.0f;
    float worldBendMetres = 14.0f;
    // The heat's shimmer (Sands E38), raster, in the Game view, none unless
    // named: "heatShimmer": {"amount", "start", "degrees", "phase"}. Ground
    // farther than `start` metres (all of it at twice that), wherever it
    // stands in the picture, and the sky within `degrees` of the horizon are
    // drawn a little off their place, by
    // a wave that climbs, at most `amount` of the picture's height (0.0015 a
    // pixel and a half in a thousand). `phase` is the wave's time in
    // seconds: the scene's stands still, and a game moves it by its clock.
    bool hasHeatShimmer = false;
    float heatShimmerAmount = 0.0015f;
    float heatShimmerStart = 120.0f;
    float heatShimmerDegrees = 3.0f;
    float heatShimmerPhase = 0.0f;
    // The heat's mirage (Sands E43), raster, in the Game view, none unless
    // named: "mirage": {"amount", "degrees", "start", "patchMetres",
    // "phase"}. A layer of hot air over the ground turns back up a ray that
    // meets the ground at less than `degrees`, so far ground the view
    // grazes shows what stands over it, mirrored: the sky by the horizon,
    // and a far ridge upside down, as a lake would. `amount` (0 to 1) of the
    // way at most, from `start` metres (all of it at twice that), in patches
    // `patchMetres` across where the layer is thicker or thinner (0 for an
    // even layer). `phase` is its shimmer's time in seconds: the scene's
    // stands still, and a game moves it by its clock. A real desert's layer
    // turns rays within about half a degree; a game's few-kilometre world,
    // whose flats undulate a degree or so, wants 2 to 3 to show any.
    bool hasMirage = false;
    float mirageAmount = 1.0f;
    float mirageDegrees = 2.0f;
    float mirageStart = 150.0f;
    float miragePatchMetres = 300.0f;
    float miragePhase = 0.0f;
    // The sun's shafts (Sands), raster, in the Game view, none unless named:
    // "sunShafts": {"amount", "color", "start", "distance"}. The air between
    // the camera and what it sees is warmed by the sun on the sun's side, and
    // what stands in the sun's way, an object or a dune, leaves its shade in
    // it. `amount` (0 to 8) is how strong, 1 a calm evening's; `color` tints
    // the sun's own light; the air counts from `start` metres before the eye,
    // so what is near stays clear, and thins out over `distance` metres, three
    // times which is the farthest it is looked through. Nothing with the sun
    // well behind the camera, and none with the player's soft shadows off. It
    // is told the sun alone: a scene whose sun climbs, or is the moon by
    // night, has its game move the amount.
    bool hasSunShafts = false;
    float sunShaftsAmount = 1.0f;
    std::string sunShaftsColorHex = "#FFFFFF";
    float sunShaftsStart = 4.0f;
    float sunShaftsDistance = 50.0f;

    // The sea (sands-engine.md E90 b), raster, in the Game view, none unless
    // a game sets it (it is not read from a scene's file): a level water
    // surface at `seaLevel` metres up, without end, to the horizon. What
    // lies under it is seen through it, darker and bluer the more water the
    // eye looks through (`seaClearMetres` of it takes away all but a third),
    // toward `seaDeepColor`; over it the sky and what stands round it are
    // reflected, more as it is seen edge on; the sun glitters on its waves,
    // `seaWaveMetres` long, which move with `seaPhase` (seconds; a game
    // moves it by its clock); where the ground under it lies within
    // `seaFoamMetres` of the surface, foam. Its colours are shares of the
    // light the sky over the horizon gives, so the sea darkens as the day
    // goes; the air's haze lies over it as over the ground. `seaGlitter` is
    // how bright the sun's glitter is, times the sky's light, and
    // `seaReflection` how much of what Fresnel says is reflected. Under a
    // physical sky it counts as ground where it lies under the camera, in
    // either view: what stands is lit from below by it and mirrors it.
    // `seaBedShare` is how much of its own colour what lies under the
    // shallows keeps, the rest being `seaShallowColor`. Along the shore of a
    // heightfield whose ground goes on past its sides down into the sea
    // (HeightfieldBeyond), waves wash up to about `seaSurfMetres` up the sand
    // and draw back, one every `seaSurfSeconds`: foam in uneven tongues, whole
    // at its lip and opening behind it, in place of the foam above; 0 for
    // none. `seaGlints` is how bright the few soft glints are that wander the
    // water while the sun is up, times the sky's light, 0 for none.
    bool hasSea = false;
    float seaLevel = 0.0f;
    glm::vec3 seaDeepColor = glm::vec3(0.03f, 0.14f, 0.24f);
    glm::vec3 seaShallowColor = glm::vec3(0.2f, 0.7f, 0.65f);
    float seaClearMetres = 6.0f;
    float seaFoamMetres = 0.6f;
    float seaWaveMetres = 4.0f;
    float seaPhase = 0.0f;
    float seaGlitter = 2.5f;
    float seaReflection = 0.8f;
    float seaBedShare = 0.55f;
    float seaSurfMetres = 0.0f;
    float seaSurfSeconds = 9.0f;
    float seaGlints = 0.0f;

    // Whether the scene asks to be path traced: by rays, a bounce and an
    // escaped bounce bringing back the fill light above as the sky's, rather
    // than by the raster renderer. Raster, the default, is never written.
    SceneLighting lighting = SceneLighting::Raster;

    // A physical sky (photoreal.md M2a, D2-D4): "sky": {"model": "physical"}.
    // The sky is then an atmosphere's, over the sun at sunDirection (Atmosphere),
    // and every light is in physical units — the sun an illuminance in lux at
    // the top of the atmosphere (sunIlluminance), through the air to the ground,
    // the fill the sky's own light, a glow (emissive times emissiveIntensity)
    // a luminance in candela per square metre — seen by a camera set at an
    // exposure value (cameraEv100, "camera": {"ev100"}). sunColor and
    // sunIntensity still tint and scale the sun, exposure still multiplies the
    // camera's; ambientColor and skyColor are the atmosphere's to decide, and
    // are not read. Off, none of the fields below is read, and none written.
    bool hasPhysicalSky = false;
    // The ground's albedo under the sky, which lights the sky from below, and
    // how hazy the air is (Mie scattering times this; 1 is a clear day).
    float skyGroundAlbedo = 0.3f;
    float skyHaze = 1.0f;
    // What every distance is multiplied by for the air between the camera and
    // what it sees (the aerial perspective, photoreal.md M6a): 1 is the real
    // world's, 10 gives a 200 m town a 2 km city's haze, 0 none.
    float skyDistanceScale = 1.0f;
    // A stylised horizon (Sands E33), raster: "horizon": {"color", "amount",
    // "degrees"} inside the physical sky, none unless named. The sky drawn
    // behind the Game view is taken toward that colour at its own luminance,
    // `amount` (0 to 1) of the way at the horizon and less as it rises, to
    // none `degrees` above it: a rendered picture's pale band over the
    // ground, which the atmosphere's clear air does not give (more of its
    // haze greys the whole sky). A traced frame's sky keeps the
    // atmosphere's own.
    bool hasSkyHorizon = false;
    std::string skyHorizonColorHex = "#AABEE2";
    float skyHorizonAmount = 1.0f;
    float skyHorizonDegrees = 30.0f;
    // A painted sky (Sands E44), raster: "paint": {"zenith", "middle",
    // "middleDegrees", "horizon", "amount", "glow", "glowDegrees",
    // "brightness"} inside the physical sky, none unless named. The sky drawn
    // behind the Game view is a painter's gradient instead of the
    // atmosphere's: `horizon`'s colour at the horizon and below, `middle`'s
    // `middleDegrees` above it and `zenith`'s straight up, eased between
    // them, each lit as a level surface of that colour is under the scene's
    // sun and fill (as the haze is), `brightness` (0 to 8, Sands E108) times
    // over, so it follows the light by day, at dusk and under the moon, and a
    // low sun's sky may shine past what a level face gives back, as a real
    // one does over the ground it lights; and round the
    // sun its own light, `glow` (0 to 4) times what a white face turned to it
    // gives back at the sun, a third of that `glowDegrees` away; past 1 it
    // outshines the brightest of the ground, a sun that dazzles. `amount` (0
    // to 1) of the way from the atmosphere's sky to it. The atmosphere still
    // lights the scene and draws the sun's disk; the clouds, the haze and a
    // stylised horizon are drawn over the paint as over the atmosphere; a
    // traced frame's sky keeps the atmosphere's own.
    bool hasSkyPaint = false;
    std::string skyPaintZenithHex = "#2F6FD0";
    std::string skyPaintMiddleHex = "#7DB7EA";
    float skyPaintMiddleDegrees = 20.0f;
    std::string skyPaintHorizonHex = "#F2D6BE";
    float skyPaintAmount = 1.0f;
    float skyPaintGlow = 0.0f;
    float skyPaintGlowDegrees = 10.0f;
    float skyPaintBrightness = 1.0f;
    // Stars (Sands E46), raster: "stars": {"amount", "density"} inside the
    // physical sky, none unless named. Points of light fixed to the sky's
    // directions, so they keep their places as the view turns: the brightest
    // six times as bright as a white level surface is lit, times `amount` (0
    // to 1), so the moon and the exposure carry them, they stand out white on
    // a dark sky, and a game fades them in by night;
    // `density` (0 to 4) times the engine's count of them, some 4,000 round
    // the whole sky at 1. Each is a dot a pixel or two across whatever the
    // view's size, most of them faint and a few bright, a little blue or
    // yellow, faded out over the lowest 15 degrees; drawn over the paint (or
    // the atmosphere's sky), under the sun's disk, the clouds and the haze.
    // `size` (0.5 to 4) times a bright one's width, a faint one's left.
    bool hasSkyStars = false;
    float skyStarsAmount = 1.0f;
    float skyStarsDensity = 1.0f;
    float skyStarsSize = 1.0f;
    // A Milky Way, raster: "milkyWay": {"amount", "color", "heart",
    // "degrees", "height", "toward"} inside the physical sky, none unless
    // named. A band of light right across the sky, fixed to its directions as
    // the stars are: a great circle that rises highest, `height` degrees up
    // (0 to 90), over the compass direction `toward` (0 north, 90 east, by
    // the sunTime's north), its light falling to a third `degrees` (2 to 45)
    // to either side; `color` its body and `heart` its brightest middle, each
    // as bright as a level surface of it is lit and never tinted by that
    // light, laid over `amount` (0 to 1) of the sky where it is thickest. Large soft shapes, as a painted sky's are, and no
    // photograph's grain; the stars' finest gather in it (none where the
    // scene names no stars). Hidden by a sky as bright as hides the stars,
    // faded out by the horizon and round the moon.
    bool hasSkyMilkyWay = false;
    float skyMilkyWayAmount = 1.0f;
    std::string skyMilkyWayColorHex = "#5A619C";
    std::string skyMilkyWayHeartHex = "#A08CB8";
    float skyMilkyWayDegrees = 13.0f;
    float skyMilkyWayHeight = 50.0f;
    float skyMilkyWayToward = 180.0f;
    // A moon, raster: "moon": {"amount", "hour", "dayOfYear", "degrees",
    // "color", "shade", "brightness", "glow", "glowDegrees"} inside the
    // physical sky, none unless named. A disk of its own in the sky, whatever
    // lights the scene, so a game whose one sun becomes the moon by night has
    // it rise behind the hills while the sun still has the sky. It stands
    // where the sun would at `hour` of `dayOfYear` by the scene's sunTime (its
    // latitude and north): a full moon is half a day and half a year from
    // the sun. `degrees` (0.1 to 40) across; `color` its face, `shade` its
    // few soft seas, each as bright as a level surface of it is lit and never
    // tinted by that light, `brightness` (0 to 32) times over; round it the
    // sky lit by it, mostly the paint's own hue, `glow` (0 to 1) of its face's
    // at its middle, a third of that `glowDegrees` (0.5 to 90) away; `amount`
    // (0 to 1) of it there. It covers the stars and the sun's disk, its foot
    // pales into the sky by the horizon, and the clouds, the haze and the
    // ground are before it. It lights nothing.
    bool hasSkyMoon = false;
    float skyMoonAmount = 1.0f;
    float skyMoonHour = 0.0f;
    float skyMoonDayOfYear = 355.0f;
    float skyMoonDegrees = 6.0f;
    std::string skyMoonColorHex = "#F0E4D4";
    std::string skyMoonShadeHex = "#D2C4C4";
    float skyMoonBrightness = 1.0f;
    float skyMoonGlow = 0.1f;
    float skyMoonGlowDegrees = 9.0f;
    // A grain in the sky (Sands E66e), raster: the physical sky's "grain",
    // its spread in the screen's range (0 to 0.2), and "grainPixels" (1 to
    // 8), a grain's size in the pixels of a picture 1080 high. Fixed to the
    // view's directions, so it stays on the sky as the view turns, and laid
    // over the sky and its clouds as drawn, all of it where they are dark and
    // a third where they are white, so the clouds are no darker. None unless
    // named.
    float skyGrain = 0.0f;
    float skyGrainPixels = 2.0f;
    float sunIlluminance = 128000.0f;
    float sunAngularDiameter = 0.53f;
    // "sunDiskBrightness" (Sands E63): the sun's disk as it is drawn, in the
    // sky and in a traced frame's, times this (0 to 1); its light on the
    // world is untouched. A disk's radiance is its illuminance over its solid
    // angle, so a moon drawn small and lit as the real one is is many times
    // white; a game draws it as dim as it likes with this.
    float sunDiskBrightness = 1.0f;
    // EV100: 15 is a sunny day's (the "sunny 16" rule), 12 an overcast one's,
    // 9 a bright interior's, 0 a moonlit street's.
    float cameraEv100 = 15.0f;

    // The camera (photoreal.md M2b), "camera": {...}, in any scene. Under a
    // physical sky, "ev100": "auto" meters the light as an incident-light
    // meter would — the sun's and the sky's illuminance on the ground — so
    // the exposure follows the time of day; exposureCompensation is in stops,
    // + brightening, on either. toneMapping "agx" takes the picture through
    // AgX instead of the engine's roll-off (ToneCurveGlsl); bloom, 0 to 1,
    // spreads the brightest light into its surroundings: in a traced frame
    // from its HDR picture, and in a raster one (Sands E38), which has none,
    // from what reaches near the top of the screen's range, in the Game
    // view. All of them off unless named.
    bool cameraAutoExposure = false;
    float cameraExposureCompensation = 0.0f;
    // "ev100Min" (Sands E15): the least light "auto" opens the camera for,
    // as EV100 — under it the picture darkens as the light does, as a
    // camera at its widest would. -4, a moonless night's, unless named; a
    // game raises it by night, so a low moon is not exposed as a high one.
    float cameraEv100Min = -4.0f;
    std::string cameraToneMapping = "";
    float cameraBloom = 0.0f;
    // "lampBloom", 0 to 1, raster, in the Game view and only with "bloom":
    // how much of the lamps' light (what is far brighter than a lit surface
    // and has a colour, the sky aside) blooms by itself, kept in its own hue
    // and spread wide and round, and how much a lamp's glass is drawn in its
    // colour; a white light's are as ever. Without it each channel is held to
    // the same most, so a lamp's glow is white whatever its colour. 0, the
    // default, draws both as they were, to the bit: a game gives it by the
    // hour, none by day.
    float cameraLampBloom = 0.0f;
    // "grain" and "grainSize" (Sands E66a): a fine grain over the Game view's
    // raster picture, before its UI, of one tone for the three channels and
    // new every frame. "grain" is the noise's spread in the screen's range,
    // 0 to 0.2, most of it in the middle tones and a third of it in the
    // darkest and brightest; "grainSize" a grain's size in the pixels of a
    // picture 1080 high, 0.5 to 8. None unless named.
    float cameraGrain = 0.0f;
    float cameraGrainSize = 1.0f;
    // "ink", "inkPixels", "inkReach" and "inkCrease" (Sands E66c): an ink
    // line round what stands in the Game view's raster picture, before its
    // UI, read off the frame's depth: where the distance jumps (a
    // silhouette, on the nearer side) and where a face turns sharply (a
    // crease). "ink" is how far the picture is taken there toward a dark
    // ink of its own colour, 0 to 1; "inkPixels" the line's width in the
    // pixels of a picture 1080 high, 0.5 to 4; "inkReach" the distance in
    // metres it is gone by, fading from half of it; "inkCrease" a crease's
    // share of a silhouette's line, 0 to 1. The sky and the clouds, which
    // stand at no depth, are never inked. None unless named.
    float cameraInk = 0.0f;
    float cameraInkPixels = 1.5f;
    float cameraInkReach = 200.0f;
    float cameraInkCrease = 0.6f;
    // "keepColor" (Sands E31), 0 to 1, with "agx": how much of the light's
    // own hue and saturation a pixel keeps at the brightness AgX gives it,
    // taken toward grey only as far as the screen needs, where AgX alone
    // takes a bright colour toward white and a warm one toward yellow. 0,
    // none, unless named; raster (a traced frame keeps AgX's own).
    float cameraKeepColor = 0.0f;
    // "frameInterpolation": true (photoreal.md M7b): an exported player shows
    // a frame MetalFX makes between each two the game draws, from their
    // colour, depth and the camera's motion — twice the frames on screen, a
    // frame later. The editor shows the game as it draws.
    bool cameraFrameInterpolation = false;
    // "look" (Sands E27): {"contrast", "saturation", "shadows",
    // "shadowsAmount", "highlights", "highlightsAmount"}, a grade on the
    // picture as the screen shows it (its sRGB-encoded values), after
    // whichever tone curve the scene has (CameraLook.h): contrast an S-curve
    // about the middle (1 none, more harder), saturation about each pixel's
    // luminance (1 none, 0 grey), and the dark and the bright tinted toward
    // the shadows' and the highlights' colours by how dark or bright they
    // are, each by its amount (0 to 1).
    // None unless named, and a scene with none is drawn as it was, to the bit.
    float cameraLookContrast = 1.0f;
    float cameraLookSaturation = 1.0f;
    std::string cameraLookShadowsHex = "";
    float cameraLookShadowsAmount = 0.0f;
    std::string cameraLookHighlightsHex = "";
    float cameraLookHighlightsAmount = 0.0f;
};

struct SceneSpec
{
    std::vector<EntitySpec> entities;
    EnvironmentSpec environment;
    PhysicsSpec physics;
};

// The fields of one component as a scene file gives them. A present optional
// is a field the file has; an absent one takes the engine's default.
struct TransformEditSpec
{
    std::optional<float> x;
    std::optional<float> y;
    std::optional<float> z;
    // The WHOLE quaternion, never a component of one.
    std::optional<Rotation> rotation;
    std::optional<float> scaleX;
    std::optional<float> scaleY;
    std::optional<float> scaleZ;
    // An empty string is no parent: a root.
    std::optional<std::string> parent;
};

struct MeshRendererEditSpec
{
    std::optional<std::string> mesh;
    std::optional<std::string> colorHex;
    std::optional<std::string> texture;
    std::optional<float> tilingX;
    std::optional<float> tilingY;
    std::optional<bool> stochastic;
    std::optional<float> uvOffsetX;
    std::optional<float> uvOffsetY;
    std::optional<float> roughness;
    std::optional<std::string> emissive;
    std::optional<float> emissiveIntensity;
    std::optional<float> opacity;
    std::optional<float> metallic;
    std::optional<std::string> normalMap;
    std::optional<float> normalScale;
    std::optional<std::string> metallicRoughnessMap;
    std::optional<float> transmission;
    std::optional<float> ior;
    std::optional<float> coat;
    std::optional<float> coatRoughness;
    std::optional<float> sheen;
    std::optional<float> sheenRoughness;
    std::optional<std::string> detail;
    std::optional<float> detailMillimetres;
    std::optional<float> detailStrength;
    std::optional<std::vector<MeshLod>> lods;
    std::optional<float> drawDistance;
    std::optional<bool> castsShadows;
    std::optional<bool> showsInFeeds;
    std::optional<std::string> shadowMesh;
};

struct ColliderEditSpec
{
    std::optional<std::string> shape;
    std::optional<std::string> mesh;
    std::optional<float> sizeX;
    std::optional<float> sizeY;
    std::optional<float> sizeZ;
    std::optional<float> centerX;
    std::optional<float> centerY;
    std::optional<float> centerZ;
    std::optional<float> friction;
    std::optional<float> restitution;
    std::optional<std::string> layer;
    std::optional<bool> isTrigger;
};

struct RigidbodyEditSpec
{
    std::optional<float> mass;
    std::optional<float> velocityX;
    std::optional<float> velocityY;
    std::optional<float> velocityZ;
    std::optional<float> angularVelocityX;
    std::optional<float> angularVelocityY;
    std::optional<float> angularVelocityZ;
    std::optional<bool> isKinematic;
    std::optional<bool> useGravity;
    std::optional<float> linearDamping;
    std::optional<float> angularDamping;
    std::optional<bool> freezePositionX;
    std::optional<bool> freezePositionY;
    std::optional<bool> freezePositionZ;
    std::optional<bool> freezeRotationX;
    std::optional<bool> freezeRotationY;
    std::optional<bool> freezeRotationZ;
    std::optional<bool> interpolate;
    std::optional<std::string> collisionDetection;
};

struct CameraEditSpec
{
    std::optional<float> fieldOfView;
    std::optional<float> nearPlane;
    std::optional<float> farPlane;
    std::optional<int> feedWidth;
    std::optional<int> feedHeight;
    std::optional<std::string> feedLook;
};

struct LightEditSpec
{
    std::optional<std::string> kind;
    std::optional<std::string> colorHex;
    std::optional<float> intensity;
    std::optional<float> range;
    std::optional<float> spotAngle;
    std::optional<float> innerSpotAngle;
    std::optional<bool> castsShadows;
};

struct SpriteRendererEditSpec
{
    std::optional<std::string> sprite;
    std::optional<std::string> colorHex;
    std::optional<float> opacity;
    std::optional<float> cornerRadius;
    std::optional<float> startDegrees;
    std::optional<float> endDegrees;
    std::optional<float> thickness;
    std::optional<float> outlineWidth;
    std::optional<std::string> outlineColorHex;
    std::optional<bool> fill;
    std::optional<float> softness;
    std::optional<float> backdropBlur;
    std::optional<std::string> layer;
    std::optional<int> order;
};

struct TextRendererEditSpec
{
    std::optional<std::string> text;
    std::optional<std::string> colorHex;
    std::optional<float> size;
    std::optional<std::string> align;
    std::optional<std::string> font;
    std::optional<float> opacity;
    std::optional<std::string> layer;
    std::optional<int> order;
    std::optional<float> letterSpacing;
    std::optional<bool> tabularFigures;
    std::optional<float> softness;
};

struct ParticleSystemEditSpec
{
    std::optional<std::string> mode;
    std::optional<std::string> space;
    // Whatever MeshRenderer fields the entry has.
    MeshRendererEditSpec meshRenderer;
    std::optional<float> softMetres;
    std::optional<float> sunGlow;
    std::optional<bool> crisp;
    std::optional<float> glow;
    std::optional<float> brightness;
    std::optional<bool> flat;
    std::optional<bool> solid;
    std::optional<float> seenThroughMetres;
    std::optional<float> dustShade;
    std::optional<float> nearMetres;
    std::optional<std::string> image;
    std::optional<int> imageColumns;
    std::optional<int> imageRows;
    std::optional<bool> litAcross;
    std::optional<bool> litSixWays;
    std::optional<bool> ofGround;
    // A veil's look as the entry gives it, on the defaults.
    std::optional<VeilLook> veil;
    // A motion as the entry gives it, on the defaults.
    std::optional<ParticleMotion> motion;
};

struct AnimatorEditSpec
{
    std::optional<std::string> clip;
    std::optional<float> speed;
    std::optional<bool> loop;
};

// One entity of a scene file as it is read: the fields each of its components
// carries, every one present only when the file gives it. SceneParser builds
// the EntitySpec from it, which is where an absent field takes its default.
struct EntityEditSpec
{
    std::string name;

    TransformEditSpec transform;
    std::optional<MeshRendererEditSpec> meshRenderer;
    std::optional<ColliderEditSpec> collider;
    std::optional<RigidbodyEditSpec> rigidbody;
    // Read whole, onto its defaults: a Joint has no fields kept from before.
    std::optional<JointSpec> joint;
    std::optional<CharacterControllerSpec> characterController;
    std::optional<VehicleSpec> vehicle;
    std::optional<WheelSpec> wheel;
    std::optional<CameraEditSpec> camera;
    std::optional<LightEditSpec> light;
    // Read whole, onto its defaults, as a Joint is.
    std::optional<DecalSpec> decal;
    std::optional<SpriteRendererEditSpec> spriteRenderer;
    std::optional<TextRendererEditSpec> textRenderer;
    std::optional<ParticleSystemEditSpec> particleSystem;
    std::optional<AnimatorEditSpec> animator;
    // Read whole, onto its defaults, as a Joint is.
    std::optional<GroundLayerLook> groundLayer;
    // A Behaviour component's "name" (EntitySpec's behaviourName), present
    // when the file gives it.
    std::optional<std::string> behaviourName;
    std::vector<BehaviourField> behaviourFields;
};

