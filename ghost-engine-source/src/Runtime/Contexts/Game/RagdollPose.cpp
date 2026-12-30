#include "Contexts/Game/RagdollPose.h"

#include "Infrastructure/Animation.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kLeastLength = 1.0e-5f;

    // How a matrix with one scale turns what it carries.
    glm::quat TurnOf(const glm::mat4& matrix)
    {
        glm::mat3 turn(matrix);
        for (int column = 0; column < 3; ++column)
        {
            float length = glm::length(turn[column]);
            if (length > kLeastLength)
            {
                turn[column] /= length;
            }
        }
        return glm::normalize(glm::quat_cast(turn));
    }

    glm::vec3 PlaceOf(const glm::mat4& matrix)
    {
        return glm::vec3(matrix[3]);
    }

    bool Normalize(glm::vec3& vector)
    {
        float length = glm::length(vector);
        if (length <= kLeastLength)
        {
            return false;
        }
        vector /= length;
        return true;
    }

    // What of `vector` lies across `axis` (a unit one).
    glm::vec3 Across(const glm::vec3& vector, const glm::vec3& axis)
    {
        return vector - axis * glm::dot(vector, axis);
    }

    // The shortest turn that takes one unit way to another.
    glm::quat ShortestTurn(const glm::vec3& from, const glm::vec3& toward)
    {
        float along = glm::dot(from, toward);
        if (along < -0.9999f)
        {
            glm::vec3 axis = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), from);
            if (!Normalize(axis))
            {
                axis = glm::vec3(0.0f, 1.0f, 0.0f);
            }
            return glm::angleAxis(3.14159265358979f, axis);
        }
        glm::vec3 axis = glm::cross(from, toward);
        return glm::normalize(glm::quat(1.0f + along, axis.x, axis.y, axis.z));
    }
}

bool RagdollPose::Bind(const MeshRig& rig, const RagdollSpec& spec, const std::vector<glm::mat4>& nodeMatrices,
                       const glm::mat4& objectModel, RagdollBinding& outBinding, PhysicsWorld::Ragdoll& outRagdoll,
                       std::string& outProblem)
{
    outBinding = RagdollBinding();
    outRagdoll = PhysicsWorld::Ragdoll();
    if (spec.limbs.empty() || nodeMatrices.size() != rig.nodes.size())
    {
        outProblem = "it is told of no limbs";
        return false;
    }

    std::vector<RigNodePose> restLocal;
    std::vector<glm::mat4> rest;
    Animation::RestPose(rig, restLocal);
    Animation::WorldMatrices(rig, restLocal, rest);
    float scale = glm::length(glm::vec3(objectModel[0]));

    // Each limb's bone at rest, in the mesh's axes, and how its joint is
    // turned there: what every way of the spec is carried into its body by.
    std::vector<glm::vec3> ways(spec.limbs.size());
    std::vector<glm::quat> restTurns(spec.limbs.size());
    const glm::vec3 right(1.0f, 0.0f, 0.0f);

    for (size_t index = 0; index < spec.limbs.size(); ++index)
    {
        const RagdollLimb& limb = spec.limbs[index];
        RagdollBinding::Limb bound;
        bound.node = Animation::FindNode(rig, limb.joint);
        int toward = Animation::FindNode(rig, limb.toward);
        if (bound.node < 0 || toward < 0)
        {
            outProblem = "its rig has no joint \"" + ((bound.node < 0) ? limb.joint : limb.toward) + "\"";
            return false;
        }

        // The limb above, and the joints between.
        for (int node = bound.node; node >= 0 && bound.above < 0; node = rig.nodes[static_cast<size_t>(node)].parent)
        {
            for (size_t before = 0; before < index; ++before)
            {
                if (outBinding.limbs[before].node == node)
                {
                    bound.above = static_cast<int>(before);
                }
            }
            if (bound.above < 0)
            {
                bound.path.insert(bound.path.begin(), node);
            }
        }
        if ((index == 0) != (bound.above < 0) || bound.path.empty())
        {
            outProblem = "\"" + limb.joint + "\" hangs from none of the limbs before it";
            return false;
        }

        const glm::mat4& atRest = rest[static_cast<size_t>(bound.node)];
        restTurns[index] = TurnOf(atRest);
        ways[index] = PlaceOf(rest[static_cast<size_t>(toward)]) - PlaceOf(atRest);
        if (!Normalize(ways[index]))
        {
            outProblem = "\"" + limb.toward + "\" is where \"" + limb.joint + "\" is, and points it no way";
            return false;
        }
        const glm::vec3 way = ways[index];
        const glm::quat intoLimb = glm::inverse(restTurns[index]);

        const glm::mat4 placed = objectModel * nodeMatrices[static_cast<size_t>(bound.node)];
        PhysicsWorld::Ragdoll::Limb body;
        body.above = bound.above;
        body.place.position = PlaceOf(placed);
        body.place.rotation = TurnOf(placed);
        body.begin = intoLimb * (limb.offset + way * limb.begin) * scale;
        body.end = intoLimb * (limb.offset + way * limb.end) * scale;
        body.radius = limb.radius * scale;
        body.mass = limb.mass;
        body.isHinge = limb.isHinge;
        body.foreAndAftRadians = glm::radians(limb.foreAndAft);
        body.asideRadians = glm::radians(limb.aside);
        body.twistRadians = glm::radians(limb.twist);
        body.bendRadians = glm::radians(limb.bend);
        body.stiffness = limb.stiffness;

        if (bound.above >= 0)
        {
            const glm::quat intoAbove = glm::inverse(restTurns[static_cast<size_t>(bound.above)]);
            if (limb.isHinge)
            {
                // About what takes the bone above toward the way it bends;
                // straight where the two bones lie along one another.
                const glm::vec3 above = ways[static_cast<size_t>(bound.above)];
                glm::vec3 axis = glm::cross(above, limb.bendsToward);
                glm::vec3 straightAbove = above;
                glm::vec3 straight = way;
                if (!Normalize(axis))
                {
                    outProblem = "\"" + limb.joint + "\" is a hinge that bends along the bone above it";
                    return false;
                }
                straightAbove = Across(above, axis);
                straight = Across(way, axis);
                if (!Normalize(straightAbove) || !Normalize(straight))
                {
                    outProblem = "\"" + limb.joint + "\" is a hinge about its own bone";
                    return false;
                }
                body.axisInAbove = intoAbove * axis;
                body.axisInLimb = intoLimb * axis;
                body.zeroInAbove = intoAbove * straightAbove;
                body.zeroInLimb = intoLimb * straight;
            }
            else
            {
                // The cone's middle in the limb above, and the bone in it;
                // its sides are the mesh's.
                glm::vec3 middle = limb.middle;
                if (!Normalize(middle))
                {
                    middle = way;
                }
                glm::vec3 side = Across(right, middle);
                if (!Normalize(side))
                {
                    side = Across(glm::vec3(0.0f, 0.0f, 1.0f), middle);
                    Normalize(side);
                }
                body.axisInAbove = intoAbove * middle;
                body.axisInLimb = intoLimb * way;
                body.zeroInAbove = intoAbove * side;
                body.zeroInLimb = intoLimb * (ShortestTurn(middle, way) * side);
            }
        }
        outBinding.limbs.push_back(bound);
        outRagdoll.limbs.push_back(body);
    }
    outRagdoll.friction = spec.friction;
    outRagdoll.restitution = spec.restitution;
    outRagdoll.linearDamping = spec.linearDamping;
    outRagdoll.angularDamping = spec.angularDamping;

    // The pose it went limp in, node by node, out of what was drawn: the
    // clip with all that was written and held over it.
    outBinding.start.resize(rig.nodes.size());
    for (size_t node = 0; node < rig.nodes.size(); ++node)
    {
        int parent = rig.nodes[node].parent;
        outBinding.start[node] = Animation::PoseOfMatrix(
            (parent >= 0) ? glm::inverse(nodeMatrices[static_cast<size_t>(parent)]) * nodeMatrices[node]
                          : nodeMatrices[node]);
    }
    int overRoot = rig.nodes[static_cast<size_t>(outBinding.limbs[0].node)].parent;
    outBinding.overRoot = (overRoot >= 0) ? nodeMatrices[static_cast<size_t>(overRoot)] : glm::mat4(1.0f);
    return true;
}

void RagdollPose::LocalPose(const RagdollBinding& binding, const std::vector<PhysicsWorld::LimbPlace>& places,
                            const glm::mat4& objectModel, std::vector<RigNodePose>& outLocal)
{
    outLocal = binding.start;
    if (binding.limbs.empty() || places.size() != binding.limbs.size())
    {
        return;
    }

    // The root where its body is, seen from what it hangs from.
    const glm::quat intoMesh = glm::inverse(TurnOf(objectModel));
    RigNodePose& root = outLocal[static_cast<size_t>(binding.limbs[0].node)];
    root.translation =
        glm::vec3(glm::inverse(objectModel * binding.overRoot) * glm::vec4(places[0].position, 1.0f));
    root.rotation = glm::normalize(glm::inverse(TurnOf(binding.overRoot)) * intoMesh * places[0].rotation);

    for (size_t index = 1; index < binding.limbs.size(); ++index)
    {
        const RagdollBinding::Limb& limb = binding.limbs[index];
        const glm::quat above = intoMesh * places[static_cast<size_t>(limb.above)].rotation;
        const glm::quat wanted = intoMesh * places[index].rotation;

        // As it would be with nothing between the two bent since it went
        // limp, and the bend from there, shared out down the way.
        glm::quat unbent = above;
        for (int node : limb.path)
        {
            unbent = unbent * binding.start[static_cast<size_t>(node)].rotation;
        }
        glm::quat bend = glm::normalize(wanted * glm::inverse(unbent));
        if (bend.w < 0.0f)
        {
            bend = -bend;
        }
        const glm::quat none(1.0f, 0.0f, 0.0f, 0.0f);
        glm::quat straight = above;
        glm::quat over = above;
        for (size_t step = 0; step < limb.path.size(); ++step)
        {
            const size_t node = static_cast<size_t>(limb.path[step]);
            straight = straight * binding.start[node].rotation;
            const float along = static_cast<float>(step + 1) / static_cast<float>(limb.path.size());
            const glm::quat turned = glm::normalize(glm::slerp(none, bend, along * along) * straight);
            outLocal[node].rotation = glm::normalize(glm::inverse(over) * turned);
            over = turned;
        }
    }
}
