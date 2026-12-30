#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

// A rigged figure gone limp (SceneService::StartRagdoll): its clip let go,
// and each of its limbs a body of the physics world's, held to the one above
// it where the rig has its joint and turning no further on it than a body's
// limb goes. The world works out what becomes of it, and the figure is drawn
// as its limbs lie.
//
// A game says what its figure's limbs are once, by the joints' names, so one
// spec serves every mesh on the same rig. Every length and way in it is the
// MESH's own, metres along its axes with the rig at REST, and takes the
// object's scale (one scale, the same along every axis).

// One limb: the joint whose body it is, and which carries all that hangs
// below that joint down to the next limb's. It turns where that joint is, on
// the limb above it, the nearest joint over it that is a limb's too. The
// first limb is the root (the hips), and has none above.
struct RagdollLimb
{
    std::string joint;
    // The joint its bone points at when the rig is at rest; and its body, a
    // capsule along that way: how far from its own joint the middles of the
    // two round ends are (alike for a ball), how thick it is, and how far it
    // stands off the bone.
    std::string toward;
    float begin = 0.0f;
    float end = 0.2f;
    float radius = 0.06f;
    glm::vec3 offset = glm::vec3(0.0f);
    float mass = 5.0f;

    // How it turns on the limb above. A ball (a shoulder, a hip, a neck)
    // swings about `middle`, or about its bone's own way at rest where that
    // is zero, so many degrees fore and aft of the mesh and so many to its
    // sides, and twists about itself so many either way. A hinge (a knee, an
    // elbow) bends from straight toward `bendsToward`, `bend` degrees at the
    // most.
    bool isHinge = false;
    glm::vec3 middle = glm::vec3(0.0f);
    float foreAndAft = 45.0f;
    float aside = 45.0f;
    float twist = 30.0f;
    glm::vec3 bendsToward = glm::vec3(0.0f, 0.0f, 1.0f);
    float bend = 130.0f;
    // What it takes to turn it, in newton metres: with none a figure falls
    // as a rag does, with some as a body.
    float stiffness = 5.0f;
};

struct RagdollSpec
{
    std::vector<RagdollLimb> limbs;
    // One of the scene's "physics" layers, for every limb; empty is
    // "Default".
    std::string layer;
    float friction = 0.9f;
    float restitution = 0.05f;
    float linearDamping = 0.05f;
    float angularDamping = 0.35f;
};

// How a figure sets out as it goes limp: the whole of it by a velocity, and
// turning about its middle, radians a second about the world's axes.
struct RagdollThrow
{
    glm::vec3 velocity = glm::vec3(0.0f);
    glm::vec3 angularVelocity = glm::vec3(0.0f);
};

// What a game reads of a limp figure (SceneService::ReadRagdoll): its root's
// joint, where the last step left it and where this frame draws it, and how
// it is turned; how fast the whole of it goes, and its quickest limb; how low
// it reaches; and whether anything of it is awake.
struct RagdollReading
{
    glm::vec3 position = glm::vec3(0.0f);
    glm::vec3 drawnPosition = glm::vec3(0.0f);
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 velocity = glm::vec3(0.0f);
    float quickestLimb = 0.0f;
    float lowest = 0.0f;
    bool isAwake = false;
};
