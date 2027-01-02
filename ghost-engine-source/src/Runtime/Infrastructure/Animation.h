#pragma once
#include "Infrastructure/MeshRig.h"
#include "Infrastructure/MeshVertex.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

// A joint written over its clip (inverse-kinematics.md D2): its turn in its
// parent's space, in place of the clip's or, `isAdded`, after it (turned by
// this from where the clip has it, about its own axes: a finger curled), and
// its scale in place of the clip's (0 gathers what hangs from it to its point:
// a first-person head hidden). `tint` (linear), with `hasTint`, colours what
// the joint itself carries, its material's own colour times it, mixed as the
// skin is where another joint carries some of it, and nothing of what hangs
// from the joint. `weight` mixes the clip's (0), whose tint is none, with the
// write's (1), the turns on the shorter arc.
struct JointWrite
{
    bool hasRotation = false;
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    bool isAdded = false;
    bool hasScale = false;
    glm::vec3 scale = glm::vec3(1.0f);
    bool hasTint = false;
    glm::vec3 tint = glm::vec3(1.0f);
    float weight = 1.0f;
};

// A joint held on a point (inverse-kinematics.md D1, D7): the end joint (a
// hand) put at `target`, the two joints above it turned to get it there, the
// middle one (an elbow) bending toward `pole` when there is one and as the
// clip bent it when not, the end turned to `rotation` when there is one and
// as the clip turned it when not. In the WORLD, as a game knows its tool, and
// carried into the mesh's space by the object's placement whenever the pose
// is worked out (D6). `weight` mixes the clip's turns (0) with the solve's
// (1). The middle and root joints are the end's parent and grandparent
// unless named (D9).
struct JointReach
{
    glm::vec3 target = glm::vec3(0.0f);
    bool hasRotation = false;
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    bool hasPole = false;
    glm::vec3 pole = glm::vec3(0.0f);
    float weight = 1.0f;
    std::string middleJoint;
    std::string rootJoint;
};

// A joint hung on a spring, so that what it carries comes after the rest: a
// belly, a moustache's tip, a hose. Wherever the pose has the joint is where
// its spring rests, so a clip that moves it is followed and not fought; what
// swings it is the joint's own motion in the WORLD, the object's with it, as
// it speeds up, slows down and turns. Going along at one speed it hangs still.
// `swingsPerSecond` is how often it swings by itself, `damping` how much of a
// swing is lost (near 0 it swings on, at 0.99 it only comes back), `share` how
// much of the motion it feels (0 none, 1 all of it).
// `reach` is how far it ever goes along each of the joint's own axes, in the
// mesh's metres: eased to, never passed, 0 for an axis it does not go along.
// With no `tip` the joint is moved; with one, a point in the joint's own space,
// it is TURNED, so that the tip goes as the spring does.
// What hangs off the joint goes with it, but for a joint a reach holds, which
// stays where it is held: a hose swings between the two things it joins.
struct JointSpring
{
    float swingsPerSecond = 2.5f;
    float damping = 0.3f;
    float share = 1.0f;
    glm::vec3 reach = glm::vec3(0.03f);
    glm::vec3 tip = glm::vec3(0.0f);
};

// A write and a reach as an Animator holds them: by the name of the joint
// they write or hold.
struct HeldJointWrite
{
    std::string joint;
    JointWrite write;
};

struct HeldJointReach
{
    std::string joint;
    JointReach reach;
};

// A spring the same, with how far along the joint's own axes it is from where
// the pose has it, as last posed.
struct HeldJointSpring
{
    std::string joint;
    JointSpring spring;
    glm::vec3 offset = glm::vec3(0.0f);
};

// Posing a rigged mesh (MeshRig.h) on the CPU (skeletal-animation.md M2): a
// clip sampled at a time, two blended, the nodes' matrices, the palette the
// vertices are skinned by, and the box the pose fills; and the joints a game
// writes and holds over it (inverse-kinematics.md M1). No GL and no entt, so
// the loader poses a file's rest with it and anything may check a pose.
namespace Animation
{
    glm::mat4 MatrixOf(const RigNodePose& pose);
    // A matrix with no shear as a translation, a rotation and a scale; a
    // mirroring one keeps its mirror in the X scale.
    RigNodePose PoseOfMatrix(const glm::mat4& matrix);

    // Every node at its own transform.
    void RestPose(const MeshRig& rig, std::vector<RigNodePose>& outLocal);

    // Each node the clip moves, at `seconds` into it (held at its first key
    // before it and its last after it), written over `inOutLocal`; the nodes it
    // does not move are left as they are.
    void SampleClip(const RigClip& clip, float seconds, std::vector<RigNodePose>& inOutLocal);

    // `from` and `toward` mixed, `weight` of the way to `toward`: the
    // translations and scales straight between, the rotations on the shorter
    // arc, normalised.
    void Blend(const std::vector<RigNodePose>& from, const std::vector<RigNodePose>& toward, float weight,
               std::vector<RigNodePose>& outLocal);

    // Each node's matrix in the mesh's space, its parents' applied.
    void WorldMatrices(const MeshRig& rig, const std::vector<RigNodePose>& local, std::vector<glm::mat4>& outWorld);

    // Each joint's node matrix times its inverse bind: what carries a bound
    // vertex to where the pose puts it.
    void Palette(const MeshRig& rig, const std::vector<glm::mat4>& world, std::vector<glm::mat4>& outPalette);

    // The box the posed mesh lies within (D9): each joint's bound box carried
    // by its palette matrix, joined. False for a rig whose joints move nothing.
    bool PaletteBox(const MeshRig& rig, const std::vector<glm::mat4>& palette, glm::vec3& outMinimum,
                    glm::vec3& outMaximum);

    // The mesh's vertices as the palette poses them, in the skin's order: each
    // bound position and normal carried by its joints' matrices mixed by
    // their weights, the normal by the mixed matrix's turn, normalised; the
    // UV as bound. What the GPU's skinning computes, vertex for vertex.
    void Skin(const MeshRig& rig, const std::vector<glm::mat4>& palette, std::vector<MeshVertex>& outVertices);

    // A clip's or a node's index by its name, -1 for none.
    int FindClip(const MeshRig& rig, const std::string& name);
    int FindNode(const MeshRig& rig, const std::string& name);

    // The matrices of the node `top` and of every node below it worked out
    // again from `local`, its parent's as they stand: what a change to the
    // node's own transform moves. The rest are left as they are.
    void WorldMatricesBelow(const MeshRig& rig, const std::vector<RigNodePose>& local, int top,
                            std::vector<glm::mat4>& inOutWorld);

    // A write mixed into a node's own transform (JointWrite): its turn and
    // its scale, by its weight.
    void ApplyWrite(const JointWrite& write, RigNodePose& inOutLocal);

    // A two-bone chain by its nodes in the rig (inverse-kinematics.md D9):
    // the root (an upper arm), the middle (a forearm) below it and the end (a
    // hand) below that, and every node from the root down to the end, each
    // the parent of the next.
    struct TwoBoneChain
    {
        int root = -1;
        int middle = -1;
        int end = -1;
        std::vector<int> path;
    };

    // The chain that ends at the node named `end`: the nodes named `middle`
    // and `root` above it, or, unnamed, the end's parent and the middle's
    // parent. False, with why, for a name that is no node or a node that is
    // not above the next.
    bool FindChain(const MeshRig& rig, const std::string& end, const std::string& middle, const std::string& root,
                   TwoBoneChain& outChain, std::string& outProblem);

    // The chain's end put at the reach's target (inverse-kinematics.md D7),
    // every number of `reach` in the MESH's space here: the middle turned in
    // the plane its chain bends in until the end is as far from the root as
    // the target (straight toward one out of reach, folded toward one too
    // near), the root swung by the shortest arc to point the end at it, then,
    // with a pole, turned about the root-target line until the middle faces
    // the pole, then, with a turn, the end turned to it; the clip's turns and
    // the solve's mixed by the weight. `inOutWorld` must hold the matrices of
    // `inOutLocal`; both come back the reached pose's.
    void ReachTwoBone(const MeshRig& rig, const TwoBoneChain& chain, const JointReach& reach,
                      std::vector<RigNodePose>& inOutLocal, std::vector<glm::mat4>& inOutWorld);

    // A spring as it swings, in the world: where what it hangs from is and how
    // fast that goes, once each is known, and how far from there the spring is
    // and how fast it comes.
    struct SpringMotion
    {
        bool hasAnchor = false;
        bool hasAnchorVelocity = false;
        glm::vec3 anchor = glm::vec3(0.0f);
        glm::vec3 anchorVelocity = glm::vec3(0.0f);
        glm::vec3 offset = glm::vec3(0.0f);
        glm::vec3 velocity = glm::vec3(0.0f);
    };

    // The spring moved on by `seconds`, in which what it hangs from went to
    // `anchor`; `jointToWorld` carries the joint's own axes into the world.
    // Solved whole and not in steps, so a long frame gives what many short ones
    // do and none can blow it up. A leap no thing that moves makes (an object
    // stood elsewhere) leaves it at rest. Answers how far along the joint's own
    // axes it is drawn, within the spring's reach.
    glm::vec3 MoveSpring(const JointSpring& spring, const glm::mat3& jointToWorld, const glm::vec3& anchor,
                         float seconds, SpringMotion& inOutMotion);

    // Whether it hangs still, and so does what it hangs from.
    bool IsSpringStill(const SpringMotion& motion);
}

// One object's playing of its rig (an Animator, Components.h): which clip, how
// far into it, the clip it is crossing over from, and the pose all that
// makes. The run's, never saved. Main thread only, as the registry it hangs
// from is.
class AnimatorState
{
public:
    AnimatorState();

    // The rig the object's mesh carries, null for a mesh with none. A new one
    // (the file read again) keeps playing the clip by its name, from where it
    // was; a rig without that clip shows its rest.
    void UseRig(const std::shared_ptr<const MeshRig>& rig);
    const std::shared_ptr<const MeshRig>& Rig() const { return rig; }

    // Plays `clip` from its start, crossing from what was shown over
    // `fadeSeconds` of the run (0 cuts to it); an empty name shows the rest.
    // False for a name the rig has no clip by, which shows the rest with the
    // name kept, so it is not asked for again every frame. Without a rig yet,
    // the name is kept and played once one comes.
    bool Play(const std::string& clip, float fadeSeconds);
    // The name it plays, as last asked, whether or not the rig has it.
    const std::string& PlayingName() const { return playingName; }

    // The run moving on by `seconds`: the clip by that times `speed`, wrapped
    // round when it loops and held at its end (or its start, played backwards)
    // when not; a fade by the seconds alone.
    void Advance(float seconds, float speed, bool loop);

    // The joints a game writes and holds over the clip (inverse-kinematics.md
    // D4), by their names, kept until they are cleared: posed after the clip,
    // the writes and then the reaches, each in the order it was first set
    // (D5). A rig read again keeps them by name and finds them in it again;
    // one it has no joint by does nothing until a rig has. Set as it already
    // is, one changes nothing, so nothing is posed or skinned again for it.
    // Write and Reach are false, nothing changed, for a number that is not
    // finite, a turn of no length, a rig without the joint or a reach whose
    // chain is not one, `outProblem` saying which; without a rig yet, they
    // are kept.
    bool Write(const std::string& joint, const JointWrite& write, std::string& outProblem);
    bool Reach(const std::string& joint, const JointReach& reach, std::string& outProblem);
    // Lets go of the write and the reach of the joint by that name, or of
    // every one for an empty name. True when one was let go.
    bool Clear(const std::string& joint);
    // Every write and reach at once, in their order, as a behaviour leaves
    // them (D3): what is not among them is let go, and a joint named twice
    // keeps the later. One refused is left out and the rest are taken; false
    // when one was, `outProblem` saying why.
    bool Replace(const std::vector<HeldJointWrite>& newWrites, const std::vector<HeldJointReach>& newReaches,
                 std::string& outProblem);
    const std::vector<HeldJointWrite>& Writes() const { return writes; }
    const std::vector<HeldJointReach>& Reaches() const { return reaches; }
    // A joint hung on a spring (JointSpring), by its name, until it is let go:
    // no part of the pose a game writes, so Clear and Replace leave it. Swung
    // after the clip, the writes and the reaches, in the order the springs were
    // first set: one that hangs from another is set after it. Moved on once an
    // Advance, from where the last pose before it left them, however often it is
    // posed in between. Set as it is it changes nothing, and set otherwise it
    // swings on by the new numbers. Spring is false, nothing changed, for a
    // number that is not finite, no swings a second, or a rig without the joint;
    // without a rig yet, it is kept. A pose given from outside (Hold) has none:
    // they hang at rest until a clip is played again.
    bool Spring(const std::string& joint, const JointSpring& spring, std::string& outProblem);
    // Lets go of the spring of the joint by that name, or of every one for an
    // empty name. True when one was let go.
    bool ClearSpring(const std::string& joint);
    const std::vector<HeldJointSpring>& Springs() const { return springs; }
    // The joints the reach at `index` turns, its root and its middle, as the
    // rig names them; false while the rig has no such chain.
    bool ReachChainJoints(size_t index, std::string& outRoot, std::string& outMiddle) const;

    // The whole pose given from outside, every node's own transform, in the
    // place of the clip's: a limp figure's (Ragdoll.h). Given again it
    // changes, given as it is it changes nothing; and it stays as last given
    // until a clip is played, which crosses over from it. While it does, the
    // turns a game writes and the points it holds are left, since a limp
    // hand holds nothing; what it writes of a joint's scale and tint is not.
    void Hold(const std::vector<RigNodePose>& pose);
    bool IsHeld() const { return isHeld; }

    // Where the object is drawn: the matrix its mesh is placed by, through
    // which a reach's numbers are carried from the world into the mesh's
    // space (D6) and a spring's out of it. Posed again when it moved while a
    // reach is held or a spring hung; an object with neither is not, its skin
    // being in its own space.
    void UsePlacement(const glm::mat4& objectModel);

    // The pose, worked out again if anything above changed it since. False
    // with no rig.
    bool Pose();

    // What the last Pose made. The id is this state's for the whole of its
    // life, and the version goes up with every new pose, so the renderer keeps
    // a skinned copy by the one and skins it again when the other moves.
    unsigned long long Id() const { return id; }
    unsigned long long PoseVersion() const { return poseVersion; }
    const std::vector<glm::mat4>& NodeMatrices() const { return world; }
    const std::vector<glm::mat4>& PaletteMatrices() const { return palette; }
    // The colour each joint of the palette gives what it carries, white where
    // no write tints it; empty while none does.
    const std::vector<glm::vec4>& PaletteTints() const { return paletteTints; }
    // The posed mesh's box in its own space; false without a pose.
    bool PoseBox(glm::vec3& outMinimum, glm::vec3& outMaximum) const;

    // Where the clip is: its index in the rig (-1 for none), the seconds into
    // it and its length, whether it ended (one that does not loop), and
    // whether a fade is under way.
    int ClipIndex() const { return clipIndex; }
    float Seconds() const { return seconds; }
    float ClipSeconds() const;
    bool IsFinished() const { return isFinished; }
    bool IsFading() const { return fadeSeconds > 0.0f; }

private:
    // Where a clip stands after `delta` more seconds of it.
    static float Moved(float position, float delta, float length, bool loop, bool& outFinished);
    // The local pose the clip, the fade and the rest make now.
    void LocalPose(std::vector<RigNodePose>& outLocal);
    // What the writes tint, into `paletteTints`.
    void TintJoints();
    // Each write's node and each reach's chain found in the rig by its name
    // again, -1 and an empty chain for those it has not.
    void FindHeldJoints();
    // The reaches solved over `local` and `world`, in the mesh's space the
    // placement carries them into.
    void ReachHeldJoints();
    // The springs moved on and laid over `local` and `world`.
    void SwingJoints();
    // Everything under a joint that has swung, gone with it, but for the ends
    // the reaches hold, which stay where they are held.
    void PlaceSwung(int node);
    // Every spring at rest, where it hangs from not known.
    void RestSprings();

    std::shared_ptr<const MeshRig> rig;
    unsigned long long id = 0;
    unsigned long long poseVersion = 0;
    bool needsPose = true;
    bool hasPose = false;

    std::string playingName;
    int clipIndex = -1;
    float seconds = 0.0f;
    bool isFinished = false;

    // The pose given from outside (Hold), while it is what is shown.
    bool isHeld = false;
    std::vector<RigNodePose> held;

    // The fade: from another clip, still playing, or from a pose held as it
    // was when a fade was cut short by another. fadeSeconds 0 is none.
    int fromClipIndex = -1;
    float fromSeconds = 0.0f;
    bool fromFinished = false;
    std::vector<RigNodePose> fromHeld;
    float fadeSeconds = 0.0f;
    float fadeElapsed = 0.0f;

    // What the game writes and holds, and where each is in the rig: a
    // write's node, a reach's chain, each beside its own in the same order.
    std::vector<HeldJointWrite> writes;
    std::vector<int> writeNodes;
    std::vector<HeldJointReach> reaches;
    std::vector<Animation::TwoBoneChain> reachChains;
    glm::mat4 placement = glm::mat4(1.0f);

    // The springs, each one's node, and how each swung as the last Advance
    // found it and as it was last posed, which the next Advance takes up; and
    // the seconds between the two.
    std::vector<HeldJointSpring> springs;
    std::vector<int> springNodes;
    std::vector<Animation::SpringMotion> springsBefore;
    std::vector<Animation::SpringMotion> springsPosed;
    bool areSpringsPosed = false;
    float springSeconds = 0.0f;

    std::vector<RigNodePose> local;
    std::vector<RigNodePose> fromLocal;
    std::vector<glm::mat4> world;
    std::vector<glm::mat4> palette;
    std::vector<glm::vec4> paletteTints;
    bool hasBox = false;
    glm::vec3 boxMinimum = glm::vec3(0.0f);
    glm::vec3 boxMaximum = glm::vec3(0.0f);
};
