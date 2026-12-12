#pragma once
#include "Infrastructure/MeshVertex.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

// What a rigged mesh file carries besides its triangles (skeletal-animation.md
// M1): its nodes, the skin that ties its vertices to them, and its clips, as
// glTF writes them. CPU data only, with no GL, so the loader fills it far
// from the device and the poser (Animation.h) reads it anywhere.
//
// A mesh's vertices are drawn in its REST pose: every node at its own
// transform, the skin applied (D6), so an object that plays nothing draws
// what it drew before the engine read rigs. The skin beside them is what a
// pose moves: each vertex as it was bound, with four joints into the palette
// and their weights. A mesh of the file that no skin names is skinned to its
// own node with weight 1 (D7), so a clip that moves the node moves it too.

// Where a node is in its parent's space: glTF's translation, rotation and
// scale.
struct RigNodePose
{
    glm::vec3 translation = glm::vec3(0.0f);
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 scale = glm::vec3(1.0f);
};

// One node of the file's hierarchy. Parents come before their children, so a
// pass in order sees a parent's world matrix before it needs it.
struct RigNode
{
    std::string name;
    int parent = -1;
    RigNodePose rest;
};

// One entry of the palette the vertices name: the node that carries them,
// and the matrix that takes a vertex as it was bound into that node's space.
// Its box is that of the bound vertices it moves at all, so a pose's box is
// these carried by their joints (D9); none when it moves no vertex.
struct RigJoint
{
    int node = -1;
    glm::mat4 inverseBind = glm::mat4(1.0f);
    bool hasBox = false;
    glm::vec3 boxMinimum = glm::vec3(0.0f);
    glm::vec3 boxMaximum = glm::vec3(0.0f);
};

enum class RigChannelPath
{
    Translation,
    Rotation,
    Scale
};

enum class RigInterpolation
{
    Step,
    Linear,
    CubicSpline
};

// One property of one node over time. Its values are three numbers a key for
// a translation or a scale and four (x, y, z, w) for a rotation, and three
// times as many for a cubic spline, glTF's in-tangent, value and out-tangent.
struct RigChannel
{
    int node = -1;
    RigChannelPath path = RigChannelPath::Translation;
    RigInterpolation interpolation = RigInterpolation::Linear;
    std::vector<float> times;
    std::vector<float> values;
};

// One clip, by the name its file gives it, as long as its last key.
struct RigClip
{
    std::string name;
    float seconds = 0.0f;
    std::vector<RigChannel> channels;
};

// A vertex as it was bound, and the four joints that move it with their
// weights, which add up to 1. One for each of the mesh's vertices, in their
// order (three a triangle).
struct RigSkinVertex
{
    MeshVertex bound;
    unsigned short joints[4] = {0, 0, 0, 0};
    glm::vec4 weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
};

struct MeshRig
{
    std::vector<RigNode> nodes;
    std::vector<RigJoint> joints;
    std::vector<RigClip> clips;
    std::vector<RigSkinVertex> skin;
};
