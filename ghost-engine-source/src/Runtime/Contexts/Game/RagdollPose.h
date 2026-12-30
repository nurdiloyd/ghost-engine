#pragma once

#include "Contexts/Game/PhysicsWorld.h"
#include "Contexts/Game/Ragdoll.h"
#include "Infrastructure/MeshRig.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

// Where a ragdoll's limbs are in its rig: each one's node, the limb above it,
// and the nodes from under that one's down to its own; and every node's own
// transform as the figure went limp, which what is no limb's keeps.
struct RagdollBinding
{
    struct Limb
    {
        int node = -1;
        int above = -1;
        std::vector<int> path;
    };
    std::vector<Limb> limbs;
    std::vector<RigNodePose> start;
    // The matrix the root's node hangs from, in the mesh's space.
    glm::mat4 overRoot = glm::mat4(1.0f);
};

// Between a rig's joints and a ragdoll's bodies, both ways. No Jolt and no
// entt: numbers alone.
namespace RagdollPose
{
    // The bodies of a figure posed as `nodeMatrices` (every node's, in the
    // mesh's space) and drawn by `objectModel`, as the physics world takes
    // them, and where they are in the rig. False, with why, for a spec with
    // no limbs, a joint the rig has not, a limb under none of those before
    // it, or a hinge that bends along its own bone.
    bool Bind(const MeshRig& rig, const RagdollSpec& spec, const std::vector<glm::mat4>& nodeMatrices,
              const glm::mat4& objectModel, RagdollBinding& outBinding, PhysicsWorld::Ragdoll& outRagdoll,
              std::string& outProblem);

    // Every node's own transform with the limbs at `places`, for a mesh drawn
    // by `objectModel`. The root is put where its body is; every other limb
    // is TURNED as its body is and stands where the rig hangs it, so a joint
    // a hard blow pulled open for a step is not seen open. Where several
    // joints lie between two limbs (a back), each takes a share of the bend,
    // more the nearer it is to the limb that turned.
    void LocalPose(const RagdollBinding& binding, const std::vector<PhysicsWorld::LimbPlace>& places,
                   const glm::mat4& objectModel, std::vector<RigNodePose>& outLocal);
}
