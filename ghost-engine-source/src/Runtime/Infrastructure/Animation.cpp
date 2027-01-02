#include "Infrastructure/Animation.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace
{
    // Every state's id, never the same twice in a process.
    unsigned long long nextAnimatorId = 1;

    // The key a time falls after, and how far towards the next it is: the
    // key before it, or the first or the last with nothing to go to.
    void FindKeys(const std::vector<float>& times, float seconds, size_t& outKey, float& outShare, float& outGap)
    {
        outShare = 0.0f;
        outGap = 0.0f;
        if (seconds <= times.front())
        {
            outKey = 0;
            return;
        }
        if (seconds >= times.back())
        {
            outKey = times.size() - 1;
            return;
        }
        std::vector<float>::const_iterator after = std::upper_bound(times.begin(), times.end(), seconds);
        size_t next = static_cast<size_t>(after - times.begin());
        outKey = next - 1;
        outGap = times[next] - times[outKey];
        outShare = (outGap > 0.0f) ? (seconds - times[outKey]) / outGap : 0.0f;
    }

    // A key's value of `width` numbers; a cubic spline's value is the middle
    // of its three.
    const float* ValueAt(const RigChannel& channel, size_t key, size_t width, int part)
    {
        if (channel.interpolation == RigInterpolation::CubicSpline)
        {
            return channel.values.data() + (key * 3 + static_cast<size_t>(part)) * width;
        }
        return channel.values.data() + key * width;
    }

    // glTF writes a quaternion x, y, z, w; glm's constructor takes w first.
    glm::quat QuatOf(const float* values)
    {
        return glm::quat(values[3], values[0], values[1], values[2]);
    }

    // A channel's value at a time, `width` numbers (3 or 4) into `out`.
    void SampleChannel(const RigChannel& channel, float seconds, size_t width, float* out)
    {
        size_t key = 0;
        float share = 0.0f;
        float gap = 0.0f;
        FindKeys(channel.times, seconds, key, share, gap);
        bool isBetween = share > 0.0f && key + 1 < channel.times.size();
        if (!isBetween || channel.interpolation == RigInterpolation::Step)
        {
            const float* value = ValueAt(channel, key, width, 1);
            std::copy(value, value + width, out);
            return;
        }

        const float* first = ValueAt(channel, key, width, 1);
        const float* second = ValueAt(channel, key + 1, width, 1);
        if (channel.interpolation == RigInterpolation::Linear)
        {
            if (width == 4)
            {
                glm::quat turned = glm::slerp(QuatOf(first), QuatOf(second), share);
                out[0] = turned.x;
                out[1] = turned.y;
                out[2] = turned.z;
                out[3] = turned.w;
                return;
            }
            for (size_t component = 0; component < width; ++component)
            {
                out[component] = first[component] + (second[component] - first[component]) * share;
            }
            return;
        }

        // A cubic Hermite spline, glTF's: the value and the out-tangent of
        // the key before, the in-tangent and the value of the key after, the
        // tangents scaled by the time between them.
        const float* leaving = ValueAt(channel, key, width, 2);
        const float* arriving = ValueAt(channel, key + 1, width, 0);
        float squared = share * share;
        float cubed = squared * share;
        float fromFirst = 2.0f * cubed - 3.0f * squared + 1.0f;
        float fromLeaving = (cubed - 2.0f * squared + share) * gap;
        float fromSecond = -2.0f * cubed + 3.0f * squared;
        float fromArriving = (cubed - squared) * gap;
        for (size_t component = 0; component < width; ++component)
        {
            out[component] = fromFirst * first[component] + fromLeaving * leaving[component] +
                             fromSecond * second[component] + fromArriving * arriving[component];
        }
        if (width == 4)
        {
            glm::quat turned = glm::normalize(QuatOf(out));
            out[0] = turned.x;
            out[1] = turned.y;
            out[2] = turned.z;
            out[3] = turned.w;
        }
    }

    void Extend(const glm::vec3& point, bool& inOutHasBox, glm::vec3& inOutMinimum, glm::vec3& inOutMaximum)
    {
        if (!inOutHasBox)
        {
            inOutMinimum = point;
            inOutMaximum = point;
            inOutHasBox = true;
            return;
        }
        inOutMinimum = glm::min(inOutMinimum, point);
        inOutMaximum = glm::max(inOutMaximum, point);
    }

    const glm::quat kNoTurn(1.0f, 0.0f, 0.0f, 0.0f);
    // A length the solve takes for none, in the mesh's units (a metre for a
    // file made in metres).
    constexpr float kNoLength = 1e-6f;
    // How far short of straight, and of folded, a reached chain stops, as a
    // share of its length: its middle keeps a plane to bend in, and its end
    // lands within a hundred-thousandth of the chain's length of a target
    // just out of reach.
    constexpr float kStraightMargin = 1e-5f;

    // Two turns mixed, `weight` of the way to `toward`, on the shorter arc
    // and made whole again: what Blend does for each node.
    glm::quat MixTurns(const glm::quat& from, const glm::quat& toward, float weight)
    {
        glm::quat target = toward;
        if (glm::dot(from, target) < 0.0f)
        {
            target = -target;
        }
        return glm::normalize(glm::quat(from.w + (target.w - from.w) * weight, from.x + (target.x - from.x) * weight,
                                        from.y + (target.y - from.y) * weight, from.z + (target.z - from.z) * weight));
    }

    // A direction square to this one, of length 1: across it from the X axis,
    // or from the Y axis for one that lies along X.
    glm::vec3 SquareTo(const glm::vec3& direction)
    {
        glm::vec3 across = glm::cross(direction, glm::vec3(1.0f, 0.0f, 0.0f));
        if (glm::length(across) < 1e-3f * glm::length(direction))
        {
            across = glm::cross(direction, glm::vec3(0.0f, 1.0f, 0.0f));
        }
        float length = glm::length(across);
        return (length > 0.0f) ? across / length : glm::vec3(0.0f, 0.0f, 1.0f);
    }

    // The turn that carries the direction `from` onto `toward` by the
    // shortest arc: its half angle's cosine and sine made from the whole
    // angle's (1 + cos and the cross product), so it holds for small ones.
    // No turn when either has no length; half a turn about a direction
    // square to them when they are opposite.
    glm::quat ShortestArc(const glm::vec3& from, const glm::vec3& toward)
    {
        float fromLength = glm::length(from);
        float towardLength = glm::length(toward);
        if (fromLength <= 0.0f || towardLength <= 0.0f)
        {
            return kNoTurn;
        }
        glm::vec3 start = from / fromLength;
        glm::vec3 finish = toward / towardLength;
        float cosine = glm::dot(start, finish);
        if (cosine < -0.999999f)
        {
            return glm::angleAxis(glm::pi<float>(), SquareTo(start));
        }
        glm::vec3 axis = glm::cross(start, finish);
        return glm::normalize(glm::quat(1.0f + cosine, axis.x, axis.y, axis.z));
    }

    // The angle between two directions, in radians, from both its sine and
    // its cosine, so it holds near 0 and near half a turn; 0 when either has
    // no length.
    float AngleBetween(const glm::vec3& first, const glm::vec3& second)
    {
        return std::atan2(glm::length(glm::cross(first, second)), glm::dot(first, second));
    }

    glm::quat TurnOf(const glm::mat4& matrix)
    {
        return Animation::PoseOfMatrix(matrix).rotation;
    }

    // A node turned by `turn` in the mesh's space, about its own origin: its
    // own turn made to give that through its parent's as the matrices stand.
    // Exact where the scales above it are uniform, as a rig's almost always
    // are; a scale that is not only approximates it.
    void TurnNode(const MeshRig& rig, int node, const glm::quat& turn, const std::vector<glm::mat4>& world,
                  std::vector<RigNodePose>& inOutLocal)
    {
        int parent = rig.nodes[static_cast<size_t>(node)].parent;
        glm::quat parentTurn = (parent >= 0) ? TurnOf(world[static_cast<size_t>(parent)]) : kNoTurn;
        RigNodePose& pose = inOutLocal[static_cast<size_t>(node)];
        pose.rotation = glm::normalize(glm::inverse(parentTurn) * turn * parentTurn * pose.rotation);
    }

    // The matrices of a chain's nodes worked out again, from its root down to
    // its end, the root's parent's as it stands: all the solve reads between
    // its steps. What hangs off the chain is placed once, at its end.
    void PlaceChain(const MeshRig& rig, const Animation::TwoBoneChain& chain, const std::vector<RigNodePose>& local,
                    std::vector<glm::mat4>& inOutWorld)
    {
        for (int node : chain.path)
        {
            size_t index = static_cast<size_t>(node);
            int parent = rig.nodes[index].parent;
            glm::mat4 own = Animation::MatrixOf(local[index]);
            inOutWorld[index] = (parent >= 0) ? inOutWorld[static_cast<size_t>(parent)] * own : own;
        }
    }

    bool IsFinite(const glm::vec3& vector)
    {
        return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
    }

    // A turn checked and made whole: false for one that is not a number or
    // has no length.
    bool WholeTurn(const glm::quat& turn, glm::quat& outWhole)
    {
        if (!std::isfinite(turn.x) || !std::isfinite(turn.y) || !std::isfinite(turn.z) || !std::isfinite(turn.w))
        {
            return false;
        }
        float length = glm::length(turn);
        if (!(length > 1e-6f))
        {
            return false;
        }
        outWhole = turn / length;
        return true;
    }

    // A write as it is kept: its numbers checked, its turn made whole and
    // its weight put between 0 and 1; and its node in the rig, -1 with none
    // yet. False, with why, for one the rig cannot take.
    bool KeepWrite(const MeshRig* rig, const std::string& joint, const JointWrite& write, JointWrite& outKept,
                   int& outNode, std::string& outProblem)
    {
        outKept = write;
        outNode = -1;
        if (!std::isfinite(write.weight))
        {
            outProblem = "its weight is not a number";
            return false;
        }
        outKept.weight = std::min(std::max(write.weight, 0.0f), 1.0f);
        if (write.hasRotation && !WholeTurn(write.rotation, outKept.rotation))
        {
            outProblem = "its rotation is not a turn (not a number, or of no length)";
            return false;
        }
        if (write.hasScale && !IsFinite(write.scale))
        {
            outProblem = "its scale is not a number";
            return false;
        }
        if (write.hasTint && !IsFinite(write.tint))
        {
            outProblem = "its tint is not a number";
            return false;
        }
        if (rig != nullptr)
        {
            outNode = Animation::FindNode(*rig, joint);
            if (outNode < 0)
            {
                outProblem = "its rig has no joint \"" + joint + "\"";
                return false;
            }
        }
        return true;
    }

    // A reach as it is kept, as a write is, and its chain in the rig.
    bool KeepReach(const MeshRig* rig, const std::string& joint, const JointReach& reach, JointReach& outKept,
                   Animation::TwoBoneChain& outChain, std::string& outProblem)
    {
        outKept = reach;
        outChain = Animation::TwoBoneChain();
        if (!IsFinite(reach.target))
        {
            outProblem = "its target is not a number";
            return false;
        }
        if (reach.hasPole && !IsFinite(reach.pole))
        {
            outProblem = "its pole is not a number";
            return false;
        }
        if (!std::isfinite(reach.weight))
        {
            outProblem = "its weight is not a number";
            return false;
        }
        outKept.weight = std::min(std::max(reach.weight, 0.0f), 1.0f);
        if (reach.hasRotation && !WholeTurn(reach.rotation, outKept.rotation))
        {
            outProblem = "its rotation is not a turn (not a number, or of no length)";
            return false;
        }
        if (rig != nullptr &&
            !Animation::FindChain(*rig, joint, reach.middleJoint, reach.rootJoint, outChain, outProblem))
        {
            return false;
        }
        return true;
    }

    bool IsSameWrite(const JointWrite& first, const JointWrite& second)
    {
        return first.hasRotation == second.hasRotation && first.rotation == second.rotation &&
               first.isAdded == second.isAdded && first.hasScale == second.hasScale && first.scale == second.scale &&
               first.hasTint == second.hasTint && first.tint == second.tint && first.weight == second.weight;
    }

    bool IsSameReach(const JointReach& first, const JointReach& second)
    {
        return first.target == second.target && first.hasRotation == second.hasRotation &&
               first.rotation == second.rotation && first.hasPole == second.hasPole && first.pole == second.pole &&
               first.weight == second.weight && first.middleJoint == second.middleJoint &&
               first.rootJoint == second.rootJoint;
    }

    // A spring's damping is kept within these: under the one it would swing for
    // ever, and at 1 what it is solved by is another formula.
    constexpr float kLeastSpringDamping = 0.02f;
    constexpr float kMostSpringDamping = 0.99f;
    // How far past its reach a spring is ever swung, which its easing draws as
    // four fifths of it: a blow harder than that swings it no longer.
    constexpr float kMostSpringSwing = 1.5f;
    // Faster than anything a game moves goes, metres a second: an object stood
    // elsewhere, which swings nothing.
    constexpr float kLeapMetresPerSecond = 80.0f;
    // Under these a spring hangs still, in metres and metres a second.
    constexpr float kStillMetres = 1e-5f;
    constexpr float kStillMetresPerSecond = 1e-4f;
    // A joint drawn smaller than this, its three scales multiplied, has no
    // space to swing in (one gathered to its point).
    constexpr float kNoVolume = 1e-7f;

    // A spring as it is kept, as a write is, and its node in the rig.
    bool KeepSpring(const MeshRig* rig, const std::string& joint, const JointSpring& spring, JointSpring& outKept,
                    int& outNode, std::string& outProblem)
    {
        outKept = spring;
        outNode = -1;
        if (!std::isfinite(spring.swingsPerSecond) || !(spring.swingsPerSecond > 0.0f))
        {
            outProblem = "its swings a second are not a number over 0";
            return false;
        }
        if (!std::isfinite(spring.damping) || !std::isfinite(spring.share))
        {
            outProblem = "its damping or its share is not a number";
            return false;
        }
        if (!IsFinite(spring.reach) || !IsFinite(spring.tip))
        {
            outProblem = "its reach or its tip is not a number";
            return false;
        }
        outKept.damping = std::min(std::max(spring.damping, kLeastSpringDamping), kMostSpringDamping);
        outKept.share = std::max(spring.share, 0.0f);
        outKept.reach = glm::max(spring.reach, glm::vec3(0.0f));
        if (rig != nullptr)
        {
            outNode = Animation::FindNode(*rig, joint);
            if (outNode < 0)
            {
                outProblem = "its rig has no joint \"" + joint + "\"";
                return false;
            }
        }
        return true;
    }

    bool IsSameSpring(const JointSpring& first, const JointSpring& second)
    {
        return first.swingsPerSecond == second.swingsPerSecond && first.damping == second.damping &&
               first.share == second.share && first.reach == second.reach && first.tip == second.tip;
    }

    // A length along each axis as a share of the most along it: none along an
    // axis nothing goes along.
    glm::vec3 SharesOf(const glm::vec3& lengths, const glm::vec3& most)
    {
        glm::vec3 shares(0.0f);
        for (int axis = 0; axis < 3; ++axis)
        {
            if (most[axis] > kNoLength)
            {
                shares[axis] = lengths[axis] / most[axis];
            }
        }
        return shares;
    }
}

glm::mat4 Animation::MatrixOf(const RigNodePose& pose)
{
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), pose.translation);
    matrix = matrix * glm::mat4_cast(pose.rotation);
    return glm::scale(matrix, pose.scale);
}

RigNodePose Animation::PoseOfMatrix(const glm::mat4& matrix)
{
    RigNodePose pose;
    pose.translation = glm::vec3(matrix[3]);
    glm::vec3 columns[3] = {glm::vec3(matrix[0]), glm::vec3(matrix[1]), glm::vec3(matrix[2])};
    pose.scale = glm::vec3(glm::length(columns[0]), glm::length(columns[1]), glm::length(columns[2]));
    if (glm::dot(glm::cross(columns[0], columns[1]), columns[2]) < 0.0f)
    {
        pose.scale.x = -pose.scale.x;
    }
    glm::mat3 turn(1.0f);
    for (int axis = 0; axis < 3; ++axis)
    {
        if (std::abs(pose.scale[axis]) > 1e-12f)
        {
            turn[axis] = columns[axis] / pose.scale[axis];
        }
    }
    pose.rotation = glm::normalize(glm::quat_cast(turn));
    return pose;
}

void Animation::RestPose(const MeshRig& rig, std::vector<RigNodePose>& outLocal)
{
    outLocal.resize(rig.nodes.size());
    for (size_t node = 0; node < rig.nodes.size(); ++node)
    {
        outLocal[node] = rig.nodes[node].rest;
    }
}

void Animation::SampleClip(const RigClip& clip, float seconds, std::vector<RigNodePose>& inOutLocal)
{
    float values[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    for (const RigChannel& channel : clip.channels)
    {
        if (channel.node < 0 || static_cast<size_t>(channel.node) >= inOutLocal.size() || channel.times.empty())
        {
            continue;
        }
        RigNodePose& pose = inOutLocal[static_cast<size_t>(channel.node)];
        switch (channel.path)
        {
            case RigChannelPath::Translation:
                SampleChannel(channel, seconds, 3, values);
                pose.translation = glm::vec3(values[0], values[1], values[2]);
                break;
            case RigChannelPath::Rotation:
                SampleChannel(channel, seconds, 4, values);
                pose.rotation = glm::normalize(QuatOf(values));
                break;
            case RigChannelPath::Scale:
                SampleChannel(channel, seconds, 3, values);
                pose.scale = glm::vec3(values[0], values[1], values[2]);
                break;
        }
    }
}

void Animation::Blend(const std::vector<RigNodePose>& from, const std::vector<RigNodePose>& toward, float weight,
                      std::vector<RigNodePose>& outLocal)
{
    size_t count = std::min(from.size(), toward.size());
    outLocal.resize(toward.size());
    for (size_t node = 0; node < count; ++node)
    {
        RigNodePose mixed;
        mixed.translation = glm::mix(from[node].translation, toward[node].translation, weight);
        mixed.scale = glm::mix(from[node].scale, toward[node].scale, weight);
        glm::quat target = toward[node].rotation;
        if (glm::dot(from[node].rotation, target) < 0.0f)
        {
            target = -target;
        }
        mixed.rotation = glm::normalize(glm::quat(from[node].rotation.w + (target.w - from[node].rotation.w) * weight,
                                                  from[node].rotation.x + (target.x - from[node].rotation.x) * weight,
                                                  from[node].rotation.y + (target.y - from[node].rotation.y) * weight,
                                                  from[node].rotation.z + (target.z - from[node].rotation.z) * weight));
        outLocal[node] = mixed;
    }
    for (size_t node = count; node < toward.size(); ++node)
    {
        outLocal[node] = toward[node];
    }
}

void Animation::WorldMatrices(const MeshRig& rig, const std::vector<RigNodePose>& local,
                              std::vector<glm::mat4>& outWorld)
{
    outWorld.resize(rig.nodes.size());
    for (size_t node = 0; node < rig.nodes.size(); ++node)
    {
        glm::mat4 own = (node < local.size()) ? MatrixOf(local[node]) : MatrixOf(rig.nodes[node].rest);
        int parent = rig.nodes[node].parent;
        outWorld[node] = (parent >= 0) ? outWorld[static_cast<size_t>(parent)] * own : own;
    }
}

void Animation::Palette(const MeshRig& rig, const std::vector<glm::mat4>& world, std::vector<glm::mat4>& outPalette)
{
    outPalette.resize(rig.joints.size());
    for (size_t joint = 0; joint < rig.joints.size(); ++joint)
    {
        int node = rig.joints[joint].node;
        glm::mat4 nodeMatrix =
            (node >= 0 && static_cast<size_t>(node) < world.size()) ? world[static_cast<size_t>(node)] : glm::mat4(1.0f);
        outPalette[joint] = nodeMatrix * rig.joints[joint].inverseBind;
    }
}

bool Animation::PaletteBox(const MeshRig& rig, const std::vector<glm::mat4>& palette, glm::vec3& outMinimum,
                           glm::vec3& outMaximum)
{
    bool hasBox = false;
    for (size_t joint = 0; joint < rig.joints.size() && joint < palette.size(); ++joint)
    {
        const RigJoint& rigJoint = rig.joints[joint];
        if (!rigJoint.hasBox)
        {
            continue;
        }
        for (int corner = 0; corner < 8; ++corner)
        {
            glm::vec3 point((corner & 1) ? rigJoint.boxMaximum.x : rigJoint.boxMinimum.x,
                            (corner & 2) ? rigJoint.boxMaximum.y : rigJoint.boxMinimum.y,
                            (corner & 4) ? rigJoint.boxMaximum.z : rigJoint.boxMinimum.z);
            Extend(glm::vec3(palette[joint] * glm::vec4(point, 1.0f)), hasBox, outMinimum, outMaximum);
        }
    }
    return hasBox;
}

void Animation::Skin(const MeshRig& rig, const std::vector<glm::mat4>& palette, std::vector<MeshVertex>& outVertices)
{
    outVertices.resize(rig.skin.size());
    for (size_t vertex = 0; vertex < rig.skin.size(); ++vertex)
    {
        const RigSkinVertex& skin = rig.skin[vertex];
        glm::mat4 mixed(0.0f);
        for (int influence = 0; influence < 4; ++influence)
        {
            size_t joint = skin.joints[influence];
            if (skin.weights[influence] != 0.0f && joint < palette.size())
            {
                mixed += palette[joint] * skin.weights[influence];
            }
        }
        MeshVertex& posed = outVertices[vertex];
        posed.position = glm::vec3(mixed * glm::vec4(skin.bound.position, 1.0f));
        glm::vec3 normal = glm::mat3(mixed) * skin.bound.normal;
        float length = glm::length(normal);
        posed.normal = (length > 0.0f) ? normal / length : skin.bound.normal;
        posed.uv = skin.bound.uv;
    }
}

int Animation::FindClip(const MeshRig& rig, const std::string& name)
{
    for (size_t clip = 0; clip < rig.clips.size(); ++clip)
    {
        if (rig.clips[clip].name == name)
        {
            return static_cast<int>(clip);
        }
    }
    return -1;
}

int Animation::FindNode(const MeshRig& rig, const std::string& name)
{
    for (size_t node = 0; node < rig.nodes.size(); ++node)
    {
        if (rig.nodes[node].name == name)
        {
            return static_cast<int>(node);
        }
    }
    return -1;
}

void Animation::WorldMatricesBelow(const MeshRig& rig, const std::vector<RigNodePose>& local, int top,
                                   std::vector<glm::mat4>& inOutWorld)
{
    size_t count = rig.nodes.size();
    if (top < 0 || static_cast<size_t>(top) >= count || inOutWorld.size() != count)
    {
        return;
    }
    // Parents come before their children (MeshRig.h), so one pass on from
    // the top meets every node below it after its parent.
    std::vector<bool> isBelow(count, false);
    for (size_t node = static_cast<size_t>(top); node < count; ++node)
    {
        int parent = rig.nodes[node].parent;
        if (node != static_cast<size_t>(top) && (parent < 0 || !isBelow[static_cast<size_t>(parent)]))
        {
            continue;
        }
        isBelow[node] = true;
        glm::mat4 own = (node < local.size()) ? MatrixOf(local[node]) : MatrixOf(rig.nodes[node].rest);
        inOutWorld[node] = (parent >= 0) ? inOutWorld[static_cast<size_t>(parent)] * own : own;
    }
}

void Animation::ApplyWrite(const JointWrite& write, RigNodePose& inOutLocal)
{
    float weight = std::min(std::max(write.weight, 0.0f), 1.0f);
    if (weight <= 0.0f)
    {
        return;
    }
    if (write.hasRotation)
    {
        glm::quat written = write.isAdded ? inOutLocal.rotation * write.rotation : write.rotation;
        inOutLocal.rotation = MixTurns(inOutLocal.rotation, glm::normalize(written), weight);
    }
    if (write.hasScale)
    {
        inOutLocal.scale = glm::mix(inOutLocal.scale, write.scale, weight);
    }
}

bool Animation::FindChain(const MeshRig& rig, const std::string& end, const std::string& middle,
                          const std::string& root, TwoBoneChain& outChain, std::string& outProblem)
{
    outChain = TwoBoneChain();
    int endNode = FindNode(rig, end);
    if (endNode < 0)
    {
        outProblem = "its rig has no joint \"" + end + "\"";
        return false;
    }
    int middleNode = middle.empty() ? rig.nodes[static_cast<size_t>(endNode)].parent : FindNode(rig, middle);
    if (middleNode < 0)
    {
        outProblem = middle.empty() ? "\"" + end + "\" hangs from no joint" : "its rig has no joint \"" + middle + "\"";
        return false;
    }
    const std::string& middleName = rig.nodes[static_cast<size_t>(middleNode)].name;
    int rootNode = root.empty() ? rig.nodes[static_cast<size_t>(middleNode)].parent : FindNode(rig, root);
    if (rootNode < 0)
    {
        outProblem = root.empty() ? "\"" + middleName + "\" hangs from no joint"
                                  : "its rig has no joint \"" + root + "\"";
        return false;
    }

    // Up from the end to the middle, then to the root, each found above the
    // one before: the nodes on the way ride along unturned (D9).
    std::vector<int> upward = {endNode};
    int node = rig.nodes[static_cast<size_t>(endNode)].parent;
    while (node >= 0 && node != middleNode)
    {
        upward.push_back(node);
        node = rig.nodes[static_cast<size_t>(node)].parent;
    }
    if (node != middleNode)
    {
        outProblem = "\"" + middleName + "\" is not above \"" + end + "\"";
        return false;
    }
    upward.push_back(middleNode);
    node = rig.nodes[static_cast<size_t>(middleNode)].parent;
    while (node >= 0 && node != rootNode)
    {
        upward.push_back(node);
        node = rig.nodes[static_cast<size_t>(node)].parent;
    }
    if (node != rootNode)
    {
        outProblem = "\"" + rig.nodes[static_cast<size_t>(rootNode)].name + "\" is not above \"" + middleName + "\"";
        return false;
    }
    upward.push_back(rootNode);

    outChain.root = rootNode;
    outChain.middle = middleNode;
    outChain.end = endNode;
    outChain.path.assign(upward.rbegin(), upward.rend());
    return true;
}

void Animation::ReachTwoBone(const MeshRig& rig, const TwoBoneChain& chain, const JointReach& reach,
                             std::vector<RigNodePose>& inOutLocal, std::vector<glm::mat4>& inOutWorld)
{
    size_t count = rig.nodes.size();
    if (chain.root < 0 || chain.middle < 0 || chain.end < 0 || chain.path.empty() || inOutLocal.size() != count ||
        inOutWorld.size() != count)
    {
        return;
    }
    float weight = std::min(std::max(reach.weight, 0.0f), 1.0f);
    if (weight <= 0.0f)
    {
        return;
    }
    size_t root = static_cast<size_t>(chain.root);
    size_t middle = static_cast<size_t>(chain.middle);
    size_t end = static_cast<size_t>(chain.end);

    // The clip's turns, which the weight mixes the solve's with.
    glm::quat clipRoot = inOutLocal[root].rotation;
    glm::quat clipMiddle = inOutLocal[middle].rotation;
    glm::quat clipEnd = inOutLocal[end].rotation;

    // The bones as the clip and the writes left them: their lengths are kept.
    glm::vec3 rootPoint(inOutWorld[root][3]);
    glm::vec3 middlePoint(inOutWorld[middle][3]);
    glm::vec3 endPoint(inOutWorld[end][3]);
    float upper = glm::length(middlePoint - rootPoint);
    float lower = glm::length(endPoint - middlePoint);
    if (upper <= kNoLength || lower <= kNoLength)
    {
        return;
    }

    // How far from the root the end is to be: the target's distance, a hair
    // short of straight and of folded.
    glm::vec3 towardTarget = reach.target - rootPoint;
    float targetDistance = glm::length(towardTarget);
    float longest = (upper + lower) * (1.0f - kStraightMargin);
    float shortest = std::abs(upper - lower) + (upper + lower) * kStraightMargin;
    float distance = std::min(std::max(targetDistance, shortest), longest);

    // The middle turned in the plane its chain bends in now (its own hinge),
    // to the angle that puts the end that far from the root: the law of
    // cosines. A chain straight or folded has no plane of its own; it bends
    // toward the pole, or square to itself, and the pole's turn below puts
    // the middle where it belongs.
    glm::vec3 middleToRoot = rootPoint - middlePoint;
    glm::vec3 middleToEnd = endPoint - middlePoint;
    glm::vec3 bendAxis = glm::cross(middleToRoot, middleToEnd);
    if (glm::length(bendAxis) <= kStraightMargin * upper * lower)
    {
        bendAxis = reach.hasPole ? glm::cross(middleToRoot, reach.pole - middlePoint) : glm::vec3(0.0f);
        if (glm::length(bendAxis) <= kStraightMargin * upper * glm::length(reach.pole - middlePoint))
        {
            bendAxis = SquareTo(middleToRoot);
        }
    }
    bendAxis = glm::normalize(bendAxis);
    float angleNow = AngleBetween(middleToRoot, middleToEnd);
    float cosine = (upper * upper + lower * lower - distance * distance) / (2.0f * upper * lower);
    float angleWanted = std::acos(std::min(std::max(cosine, -1.0f), 1.0f));
    TurnNode(rig, chain.middle, glm::angleAxis(angleWanted - angleNow, bendAxis), inOutWorld, inOutLocal);
    PlaceChain(rig, chain, inOutLocal, inOutWorld);

    // The root swung by the shortest arc to point the end at the target.
    if (targetDistance > kNoLength)
    {
        endPoint = glm::vec3(inOutWorld[end][3]);
        TurnNode(rig, chain.root, ShortestArc(endPoint - rootPoint, towardTarget), inOutWorld, inOutLocal);
        PlaceChain(rig, chain, inOutLocal, inOutWorld);
    }

    // With a pole, turned about the root-target line until the middle faces
    // it: the end stays where it is, on that line.
    if (reach.hasPole && targetDistance > kNoLength)
    {
        glm::vec3 along = towardTarget / targetDistance;
        middlePoint = glm::vec3(inOutWorld[middle][3]);
        glm::vec3 middleAside = (middlePoint - rootPoint) - along * glm::dot(middlePoint - rootPoint, along);
        glm::vec3 poleAside = (reach.pole - rootPoint) - along * glm::dot(reach.pole - rootPoint, along);
        if (glm::length(middleAside) > kNoLength && glm::length(poleAside) > kNoLength)
        {
            float angle =
                std::atan2(glm::dot(glm::cross(middleAside, poleAside), along), glm::dot(middleAside, poleAside));
            TurnNode(rig, chain.root, glm::angleAxis(angle, along), inOutWorld, inOutLocal);
            PlaceChain(rig, chain, inOutLocal, inOutWorld);
        }
    }

    // With a turn, the end turned to it: its own turn through its parent's.
    if (reach.hasRotation)
    {
        int parent = rig.nodes[end].parent;
        glm::quat parentTurn = (parent >= 0) ? TurnOf(inOutWorld[static_cast<size_t>(parent)]) : kNoTurn;
        inOutLocal[end].rotation = glm::normalize(glm::inverse(parentTurn) * reach.rotation);
    }

    if (weight < 1.0f)
    {
        inOutLocal[root].rotation = MixTurns(clipRoot, inOutLocal[root].rotation, weight);
        inOutLocal[middle].rotation = MixTurns(clipMiddle, inOutLocal[middle].rotation, weight);
        inOutLocal[end].rotation = MixTurns(clipEnd, inOutLocal[end].rotation, weight);
    }

    // Everything below the root, what hangs off the chain too, where the
    // reached chain puts it.
    WorldMatricesBelow(rig, inOutLocal, chain.root, inOutWorld);
}

glm::vec3 Animation::MoveSpring(const JointSpring& spring, const glm::mat3& jointToWorld, const glm::vec3& anchor,
                                float seconds, SpringMotion& inOutMotion)
{
    const float swing = glm::two_pi<float>() * spring.swingsPerSecond;
    const glm::mat3 worldToJoint = glm::inverse(jointToWorld);
    if (inOutMotion.hasAnchor && seconds > 1e-6f)
    {
        const glm::vec3 anchorVelocity = (anchor - inOutMotion.anchor) / seconds;
        if (glm::length(anchorVelocity) > kLeapMetresPerSecond)
        {
            inOutMotion = SpringMotion();
        }
        else
        {
            // What it hangs from goes at a new speed: seen from there, the
            // spring is thrown the other way by as much.
            if (inOutMotion.hasAnchorVelocity)
            {
                inOutMotion.velocity -= spring.share * (anchorVelocity - inOutMotion.anchorVelocity);
            }
            inOutMotion.anchorVelocity = anchorVelocity;
            inOutMotion.hasAnchorVelocity = true;

            // No further than it may be swung: how far it is and how far its
            // speed would take it, together.
            const glm::vec3 far = SharesOf(worldToJoint * inOutMotion.offset, spring.reach);
            const glm::vec3 fast = SharesOf(worldToJoint * inOutMotion.velocity, spring.reach * swing);
            const float swung = std::sqrt(glm::dot(far, far) + glm::dot(fast, fast));
            if (swung > kMostSpringSwing)
            {
                inOutMotion.offset *= kMostSpringSwing / swung;
                inOutMotion.velocity *= kMostSpringSwing / swung;
            }

            // A damped spring after `seconds`, whole.
            const float loss = spring.damping * swing;
            const float turning = swing * std::sqrt(1.0f - spring.damping * spring.damping);
            const float left = std::exp(-loss * seconds);
            const float cosine = std::cos(turning * seconds);
            const float sine = std::sin(turning * seconds) / turning;
            const glm::vec3 offset = inOutMotion.offset;
            const glm::vec3 velocity = inOutMotion.velocity;
            inOutMotion.offset = left * (offset * cosine + (velocity + loss * offset) * sine);
            inOutMotion.velocity = left * (velocity * cosine - (loss * velocity + swing * swing * offset) * sine);
        }
    }
    inOutMotion.anchor = anchor;
    inOutMotion.hasAnchor = true;

    // Along the joint's own axes, eased into the reach.
    glm::vec3 drawn = worldToJoint * inOutMotion.offset;
    const glm::vec3 share = SharesOf(drawn, spring.reach);
    for (int axis = 0; axis < 3; ++axis)
    {
        drawn[axis] = (spring.reach[axis] > kNoLength) ? drawn[axis] : 0.0f;
    }
    return drawn / std::sqrt(1.0f + glm::dot(share, share));
}

bool Animation::IsSpringStill(const SpringMotion& motion)
{
    return motion.hasAnchorVelocity && glm::length(motion.offset) < kStillMetres &&
           glm::length(motion.velocity) < kStillMetresPerSecond &&
           glm::length(motion.anchorVelocity) < kStillMetresPerSecond;
}

AnimatorState::AnimatorState()
    : id(nextAnimatorId++)
{
}

void AnimatorState::UseRig(const std::shared_ptr<const MeshRig>& newRig)
{
    if (newRig == rig)
    {
        return;
    }
    rig = newRig;
    clipIndex = (rig != nullptr && !playingName.empty()) ? Animation::FindClip(*rig, playingName) : -1;
    if (clipIndex >= 0)
    {
        seconds = std::min(seconds, rig->clips[static_cast<size_t>(clipIndex)].seconds);
    }
    else
    {
        seconds = 0.0f;
        isFinished = false;
    }
    // A fade's pose, and one given from outside, is the old rig's nodes: let
    // both go.
    isHeld = false;
    held.clear();
    fadeSeconds = 0.0f;
    fromClipIndex = -1;
    fromHeld.clear();
    // What the game writes and holds, by name, in the new rig's nodes.
    FindHeldJoints();
    needsPose = true;
    hasPose = false;
}

void AnimatorState::FindHeldJoints()
{
    for (size_t index = 0; index < writes.size(); ++index)
    {
        writeNodes[index] = (rig != nullptr) ? Animation::FindNode(*rig, writes[index].joint) : -1;
    }
    for (size_t index = 0; index < reaches.size(); ++index)
    {
        std::string problem;
        Animation::TwoBoneChain chain;
        if (rig == nullptr || !Animation::FindChain(*rig, reaches[index].joint, reaches[index].reach.middleJoint,
                                                    reaches[index].reach.rootJoint, chain, problem))
        {
            chain = Animation::TwoBoneChain();
        }
        reachChains[index] = chain;
    }
    for (size_t index = 0; index < springs.size(); ++index)
    {
        springNodes[index] = (rig != nullptr) ? Animation::FindNode(*rig, springs[index].joint) : -1;
    }
    RestSprings();
}

void AnimatorState::RestSprings()
{
    springsBefore.assign(springs.size(), Animation::SpringMotion());
    springsPosed.assign(springs.size(), Animation::SpringMotion());
    for (HeldJointSpring& held : springs)
    {
        held.offset = glm::vec3(0.0f);
    }
    areSpringsPosed = false;
    springSeconds = 0.0f;
}

bool AnimatorState::Spring(const std::string& joint, const JointSpring& spring, std::string& outProblem)
{
    JointSpring kept;
    int node = -1;
    if (!KeepSpring(rig.get(), joint, spring, kept, node, outProblem))
    {
        return false;
    }
    for (size_t index = 0; index < springs.size(); ++index)
    {
        if (springs[index].joint != joint)
        {
            continue;
        }
        if (!IsSameSpring(springs[index].spring, kept))
        {
            springs[index].spring = kept;
            springNodes[index] = node;
            needsPose = true;
        }
        return true;
    }
    springs.push_back(HeldJointSpring{joint, kept});
    springNodes.push_back(node);
    springsBefore.push_back(Animation::SpringMotion());
    springsPosed.push_back(Animation::SpringMotion());
    needsPose = true;
    return true;
}

bool AnimatorState::ClearSpring(const std::string& joint)
{
    bool cleared = false;
    for (size_t index = springs.size(); index > 0; --index)
    {
        if (joint.empty() || springs[index - 1].joint == joint)
        {
            const std::ptrdiff_t place = static_cast<std::ptrdiff_t>(index - 1);
            springs.erase(springs.begin() + place);
            springNodes.erase(springNodes.begin() + place);
            springsBefore.erase(springsBefore.begin() + place);
            springsPosed.erase(springsPosed.begin() + place);
            cleared = true;
        }
    }
    if (cleared)
    {
        needsPose = true;
    }
    return cleared;
}

bool AnimatorState::Write(const std::string& joint, const JointWrite& write, std::string& outProblem)
{
    JointWrite kept;
    int node = -1;
    if (!KeepWrite(rig.get(), joint, write, kept, node, outProblem))
    {
        return false;
    }
    for (size_t index = 0; index < writes.size(); ++index)
    {
        if (writes[index].joint != joint)
        {
            continue;
        }
        if (!IsSameWrite(writes[index].write, kept))
        {
            writes[index].write = kept;
            writeNodes[index] = node;
            needsPose = true;
        }
        return true;
    }
    writes.push_back(HeldJointWrite{joint, kept});
    writeNodes.push_back(node);
    needsPose = true;
    return true;
}

bool AnimatorState::Reach(const std::string& joint, const JointReach& reach, std::string& outProblem)
{
    JointReach kept;
    Animation::TwoBoneChain chain;
    if (!KeepReach(rig.get(), joint, reach, kept, chain, outProblem))
    {
        return false;
    }
    for (size_t index = 0; index < reaches.size(); ++index)
    {
        if (reaches[index].joint != joint)
        {
            continue;
        }
        if (!IsSameReach(reaches[index].reach, kept))
        {
            reaches[index].reach = kept;
            reachChains[index] = chain;
            needsPose = true;
        }
        return true;
    }
    reaches.push_back(HeldJointReach{joint, kept});
    reachChains.push_back(chain);
    needsPose = true;
    return true;
}

bool AnimatorState::Clear(const std::string& joint)
{
    bool cleared = false;
    for (size_t index = writes.size(); index > 0; --index)
    {
        if (joint.empty() || writes[index - 1].joint == joint)
        {
            writes.erase(writes.begin() + static_cast<std::ptrdiff_t>(index - 1));
            writeNodes.erase(writeNodes.begin() + static_cast<std::ptrdiff_t>(index - 1));
            cleared = true;
        }
    }
    for (size_t index = reaches.size(); index > 0; --index)
    {
        if (joint.empty() || reaches[index - 1].joint == joint)
        {
            reaches.erase(reaches.begin() + static_cast<std::ptrdiff_t>(index - 1));
            reachChains.erase(reachChains.begin() + static_cast<std::ptrdiff_t>(index - 1));
            cleared = true;
        }
    }
    if (cleared)
    {
        needsPose = true;
    }
    return cleared;
}

bool AnimatorState::Replace(const std::vector<HeldJointWrite>& newWrites, const std::vector<HeldJointReach>& newReaches,
                            std::string& outProblem)
{
    bool isWhole = true;
    std::vector<HeldJointWrite> keptWrites;
    std::vector<int> keptNodes;
    for (const HeldJointWrite& held : newWrites)
    {
        JointWrite kept;
        int node = -1;
        std::string problem;
        if (!KeepWrite(rig.get(), held.joint, held.write, kept, node, problem))
        {
            isWhole = false;
            outProblem = "the write of \"" + held.joint + "\": " + problem;
            continue;
        }
        // A joint named twice keeps the later.
        bool isNamedBefore = false;
        for (size_t index = 0; index < keptWrites.size(); ++index)
        {
            if (keptWrites[index].joint == held.joint)
            {
                keptWrites[index].write = kept;
                keptNodes[index] = node;
                isNamedBefore = true;
                break;
            }
        }
        if (!isNamedBefore)
        {
            keptWrites.push_back(HeldJointWrite{held.joint, kept});
            keptNodes.push_back(node);
        }
    }

    std::vector<HeldJointReach> keptReaches;
    std::vector<Animation::TwoBoneChain> keptChains;
    for (const HeldJointReach& held : newReaches)
    {
        JointReach kept;
        Animation::TwoBoneChain chain;
        std::string problem;
        if (!KeepReach(rig.get(), held.joint, held.reach, kept, chain, problem))
        {
            isWhole = false;
            outProblem = "the reach of \"" + held.joint + "\": " + problem;
            continue;
        }
        bool isNamedBefore = false;
        for (size_t index = 0; index < keptReaches.size(); ++index)
        {
            if (keptReaches[index].joint == held.joint)
            {
                keptReaches[index].reach = kept;
                keptChains[index] = chain;
                isNamedBefore = true;
                break;
            }
        }
        if (!isNamedBefore)
        {
            keptReaches.push_back(HeldJointReach{held.joint, kept});
            keptChains.push_back(chain);
        }
    }

    // The same as held: nothing posed again.
    bool isSame = keptWrites.size() == writes.size() && keptReaches.size() == reaches.size();
    for (size_t index = 0; isSame && index < keptWrites.size(); ++index)
    {
        isSame = keptWrites[index].joint == writes[index].joint &&
                 IsSameWrite(keptWrites[index].write, writes[index].write);
    }
    for (size_t index = 0; isSame && index < keptReaches.size(); ++index)
    {
        isSame = keptReaches[index].joint == reaches[index].joint &&
                 IsSameReach(keptReaches[index].reach, reaches[index].reach);
    }
    if (!isSame)
    {
        writes = std::move(keptWrites);
        writeNodes = std::move(keptNodes);
        reaches = std::move(keptReaches);
        reachChains = std::move(keptChains);
        needsPose = true;
    }
    return isWhole;
}

bool AnimatorState::ReachChainJoints(size_t index, std::string& outRoot, std::string& outMiddle) const
{
    if (rig == nullptr || index >= reachChains.size() || reachChains[index].end < 0)
    {
        return false;
    }
    outRoot = rig->nodes[static_cast<size_t>(reachChains[index].root)].name;
    outMiddle = rig->nodes[static_cast<size_t>(reachChains[index].middle)].name;
    return true;
}

void AnimatorState::UsePlacement(const glm::mat4& objectModel)
{
    if (objectModel == placement)
    {
        return;
    }
    placement = objectModel;
    if (!reaches.empty() || !springs.empty())
    {
        needsPose = true;
    }
}

void AnimatorState::ReachHeldJoints()
{
    if (reaches.empty())
    {
        return;
    }
    // The world carried into the mesh's space by the placement undone; an
    // object scaled to nothing has no space of its own to reach into.
    if (!(std::abs(glm::determinant(placement)) > 1e-12f))
    {
        return;
    }
    glm::mat4 worldToMesh = glm::inverse(placement);
    glm::quat turnFromWorld = glm::inverse(TurnOf(placement));
    for (size_t index = 0; index < reaches.size(); ++index)
    {
        if (reachChains[index].end < 0)
        {
            continue;
        }
        JointReach inMesh = reaches[index].reach;
        inMesh.target = glm::vec3(worldToMesh * glm::vec4(inMesh.target, 1.0f));
        inMesh.pole = glm::vec3(worldToMesh * glm::vec4(inMesh.pole, 1.0f));
        inMesh.rotation = glm::normalize(turnFromWorld * inMesh.rotation);
        Animation::ReachTwoBone(*rig, reachChains[index], inMesh, local, world);
    }
}

void AnimatorState::SwingJoints()
{
    for (size_t index = 0; index < springs.size(); ++index)
    {
        springsPosed[index] = springsBefore[index];
        springs[index].offset = glm::vec3(0.0f);
        const int node = springNodes[index];
        if (node < 0)
        {
            continue;
        }
        const size_t place = static_cast<size_t>(node);
        const glm::mat4 jointToWorld = placement * world[place];
        if (!(std::abs(glm::determinant(glm::mat3(jointToWorld))) > kNoVolume))
        {
            springsPosed[index] = Animation::SpringMotion();
            continue;
        }
        const JointSpring& spring = springs[index].spring;
        const glm::vec3 anchor(jointToWorld * glm::vec4(spring.tip, 1.0f));
        const glm::vec3 offset =
            Animation::MoveSpring(spring, glm::mat3(jointToWorld), anchor, springSeconds, springsPosed[index]);
        springs[index].offset = offset;
        if (glm::length(offset) <= kNoLength)
        {
            continue;
        }
        RigNodePose& pose = local[place];
        if (glm::length(spring.tip) > kNoLength)
        {
            pose.rotation = glm::normalize(pose.rotation * ShortestArc(spring.tip, spring.tip + offset));
        }
        else
        {
            pose.translation += pose.rotation * (pose.scale * offset);
        }
        PlaceSwung(node);
    }
    areSpringsPosed = true;
}

void AnimatorState::PlaceSwung(int node)
{
    // The ends held under it, those nearer the root first, so that one under
    // another is put back after it.
    std::vector<size_t> heldUnder;
    for (size_t index = 0; index < reaches.size(); ++index)
    {
        int above = reachChains[index].end;
        while (above > node)
        {
            above = rig->nodes[static_cast<size_t>(above)].parent;
        }
        if (above == node && reachChains[index].end != node && reaches[index].reach.weight > 0.0f)
        {
            heldUnder.push_back(index);
        }
    }
    std::sort(heldUnder.begin(), heldUnder.end(), [this](size_t first, size_t second)
    {
        return reachChains[first].end < reachChains[second].end;
    });
    std::vector<glm::mat4> heldAt;
    for (size_t index : heldUnder)
    {
        heldAt.push_back(world[static_cast<size_t>(reachChains[index].end)]);
    }
    Animation::WorldMatricesBelow(*rig, local, node, world);
    for (size_t place = 0; place < heldUnder.size(); ++place)
    {
        const int end = reachChains[heldUnder[place]].end;
        const glm::mat4& parent = world[static_cast<size_t>(rig->nodes[static_cast<size_t>(end)].parent)];
        if (!(std::abs(glm::determinant(glm::mat3(parent))) > kNoVolume))
        {
            continue;
        }
        const RigNodePose back = Animation::PoseOfMatrix(glm::inverse(parent) * heldAt[place]);
        const float weight = std::min(reaches[heldUnder[place]].reach.weight, 1.0f);
        RigNodePose& pose = local[static_cast<size_t>(end)];
        pose.translation = glm::mix(pose.translation, back.translation, weight);
        pose.rotation = glm::normalize(glm::slerp(pose.rotation, back.rotation, weight));
        Animation::WorldMatricesBelow(*rig, local, end, world);
    }
}

bool AnimatorState::Play(const std::string& clip, float fade)
{
    int found = (rig != nullptr && !clip.empty()) ? Animation::FindClip(*rig, clip) : -1;

    if (fade > 0.0f && hasPose && rig != nullptr)
    {
        if (isHeld)
        {
            // Out of a pose given from outside, as it was last given.
            fromHeld = held;
            fromClipIndex = -1;
        }
        else if (fadeSeconds > 0.0f)
        {
            // Cut short: the pose as the fade had it is what the next starts
            // from, held still.
            LocalPose(fromHeld);
            fromClipIndex = -1;
        }
        else if (clipIndex >= 0)
        {
            fromClipIndex = clipIndex;
            fromSeconds = seconds;
            fromFinished = isFinished;
            fromHeld.clear();
        }
        else
        {
            fromClipIndex = -1;
            Animation::RestPose(*rig, fromHeld);
        }
        fadeSeconds = fade;
        fadeElapsed = 0.0f;
    }
    else
    {
        fadeSeconds = 0.0f;
        fromClipIndex = -1;
        fromHeld.clear();
    }

    isHeld = false;
    held.clear();
    playingName = clip;
    clipIndex = found;
    seconds = 0.0f;
    isFinished = false;
    needsPose = true;
    return found >= 0 || rig == nullptr || clip.empty();
}

void AnimatorState::Hold(const std::vector<RigNodePose>& pose)
{
    if (rig == nullptr || pose.size() != rig->nodes.size())
    {
        return;
    }
    auto isSame = [](const RigNodePose& first, const RigNodePose& second)
    {
        return first.translation == second.translation && first.rotation == second.rotation &&
               first.scale == second.scale;
    };
    if (isHeld && std::equal(pose.begin(), pose.end(), held.begin(), held.end(), isSame))
    {
        return;
    }
    held = pose;
    isHeld = true;
    needsPose = true;
}

float AnimatorState::Moved(float position, float delta, float length, bool loop, bool& outFinished)
{
    outFinished = false;
    if (length <= 0.0f)
    {
        outFinished = !loop;
        return 0.0f;
    }
    float moved = position + delta;
    if (loop)
    {
        moved = std::fmod(moved, length);
        if (moved < 0.0f)
        {
            moved += length;
        }
        return moved;
    }
    if (moved >= length)
    {
        outFinished = delta > 0.0f;
        return length;
    }
    if (moved <= 0.0f)
    {
        outFinished = delta < 0.0f;
        return 0.0f;
    }
    return moved;
}

void AnimatorState::Advance(float elapsed, float speed, bool loop)
{
    if (elapsed == 0.0f || rig == nullptr)
    {
        return;
    }
    if (!springs.empty())
    {
        // On from where the last pose left them. Not posed since, nothing moved
        // and they hang still, so the time gone by is not to be made up for.
        const bool areStill = std::all_of(springsPosed.begin(), springsPosed.end(), Animation::IsSpringStill);
        if (areSpringsPosed)
        {
            springsBefore = springsPosed;
            areSpringsPosed = false;
            springSeconds = 0.0f;
        }
        else if (areStill)
        {
            springSeconds = 0.0f;
        }
        springSeconds += std::abs(elapsed);
        needsPose = needsPose || !areStill;
    }
    if (clipIndex >= 0)
    {
        seconds = Moved(seconds, elapsed * speed, rig->clips[static_cast<size_t>(clipIndex)].seconds, loop, isFinished);
        needsPose = true;
    }
    if (fadeSeconds > 0.0f)
    {
        fadeElapsed += std::abs(elapsed);
        // One that had come to its end stays there: the clip after it may go
        // round and it did not, and wound on by that one's looping it began
        // again while it was crossed over from (a figure that had got up off
        // the ground lay down once more on its way to standing).
        if (fromClipIndex >= 0 && !fromFinished)
        {
            fromSeconds = Moved(fromSeconds, elapsed * speed, rig->clips[static_cast<size_t>(fromClipIndex)].seconds,
                                loop, fromFinished);
        }
        if (fadeElapsed >= fadeSeconds)
        {
            fadeSeconds = 0.0f;
            fromClipIndex = -1;
            fromHeld.clear();
        }
        needsPose = true;
    }
}

void AnimatorState::LocalPose(std::vector<RigNodePose>& outLocal)
{
    if (isHeld && held.size() == rig->nodes.size())
    {
        outLocal = held;
        return;
    }
    Animation::RestPose(*rig, outLocal);
    if (clipIndex >= 0)
    {
        Animation::SampleClip(rig->clips[static_cast<size_t>(clipIndex)], seconds, outLocal);
    }
    if (fadeSeconds <= 0.0f)
    {
        return;
    }
    if (fromClipIndex >= 0)
    {
        Animation::RestPose(*rig, fromLocal);
        Animation::SampleClip(rig->clips[static_cast<size_t>(fromClipIndex)], fromSeconds, fromLocal);
    }
    else if (fromHeld.size() == rig->nodes.size())
    {
        fromLocal = fromHeld;
    }
    else
    {
        Animation::RestPose(*rig, fromLocal);
    }
    float weight = std::min(std::max(fadeElapsed / fadeSeconds, 0.0f), 1.0f);
    Animation::Blend(fromLocal, outLocal, weight, outLocal);
}

void AnimatorState::TintJoints()
{
    paletteTints.clear();
    for (size_t index = 0; index < writes.size(); ++index)
    {
        const JointWrite& write = writes[index].write;
        if (!write.hasTint || writeNodes[index] < 0)
        {
            continue;
        }
        if (paletteTints.empty())
        {
            paletteTints.assign(rig->joints.size(), glm::vec4(1.0f));
        }
        for (size_t joint = 0; joint < rig->joints.size(); ++joint)
        {
            if (rig->joints[joint].node == writeNodes[index])
            {
                paletteTints[joint] = glm::vec4(glm::mix(glm::vec3(1.0f), write.tint, write.weight), 1.0f);
            }
        }
    }
}

bool AnimatorState::Pose()
{
    if (rig == nullptr)
    {
        return false;
    }
    if (!needsPose && hasPose)
    {
        return true;
    }
    // The clip and its fade, the game's writes over it, then its reaches
    // (inverse-kinematics.md D5), and last what hangs on a spring.
    LocalPose(local);
    for (size_t index = 0; index < writes.size(); ++index)
    {
        int node = writeNodes[index];
        if (node >= 0 && static_cast<size_t>(node) < local.size())
        {
            JointWrite write = writes[index].write;
            write.hasRotation = write.hasRotation && !isHeld;
            Animation::ApplyWrite(write, local[static_cast<size_t>(node)]);
        }
    }
    Animation::WorldMatrices(*rig, local, world);
    if (!isHeld)
    {
        ReachHeldJoints();
        SwingJoints();
    }
    else
    {
        RestSprings();
    }
    Animation::Palette(*rig, world, palette);
    TintJoints();
    hasBox = Animation::PaletteBox(*rig, palette, boxMinimum, boxMaximum);
    poseVersion++;
    needsPose = false;
    hasPose = true;
    return true;
}

bool AnimatorState::PoseBox(glm::vec3& outMinimum, glm::vec3& outMaximum) const
{
    if (!hasPose || !hasBox)
    {
        return false;
    }
    outMinimum = boxMinimum;
    outMaximum = boxMaximum;
    return true;
}

float AnimatorState::ClipSeconds() const
{
    if (rig == nullptr || clipIndex < 0)
    {
        return 0.0f;
    }
    return rig->clips[static_cast<size_t>(clipIndex)].seconds;
}
