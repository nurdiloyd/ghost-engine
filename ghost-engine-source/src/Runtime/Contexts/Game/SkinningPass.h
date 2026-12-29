#pragma once
#include "Contexts/Game/MeshLibrary.h"
#include "Infrastructure/MeshRig.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <vector>

// The GPU's half of skeletal animation (skeletal-animation.md D5): an object's
// pose skinned once a frame it changed, into a buffer of the object's own in
// MeshVertex's layout, which every pass then draws as any mesh — the colour
// pass, the sun's cascades and the rest — so none of their programs learns
// joints.
//
// The skinning is a vertex program run over the rig's bound vertices as
// points, with the rasterizer off, its three outputs (position, normal, UV)
// caught by transform feedback; the joints are a texture buffer, four texels
// of a matrix's columns a joint, so a rig has no uniform limit. Both are GL
// 3.3 core, and macOS's 4.1 has them.
//
// MAIN THREAD ONLY, as every GL call.
class SkinningPass
{
public:
    // A rig's bound vertices, joints and weights in a buffer of their own,
    // read through a vertex array in this pass's layout: what AssetService
    // uploads beside a rigged mesh's own vertices (Mesh::skinVao), shared as
    // they are: the skin's place each shared vertex was first (`sharedFrom`).
    static void UploadSource(const MeshRig& rig, const std::vector<unsigned int>& sharedFrom, GLuint& outVao,
                             GLuint& outVbo);
    static void ReleaseSource(GLuint& vao, GLuint& vbo);

    // The program and the joints' texture; the context must be current.
    void Initialize();
    void Shutdown();

    // `source`'s rig posed by `palette` (Animation::Palette) into `target`:
    // its buffer made the first time, or again for a mesh of another size, and
    // its vertex array reading it as a MeshVertex, with `source`'s indices,
    // which the target does not own. `tints` (AnimatorState::PaletteTints), a
    // colour a joint, mixed a vertex by the same weights into a buffer of its
    // own; empty for a pose that tints nothing. False, and nothing drawn,
    // for a mesh with no skin buffer or a palette shorter than its joints.
    bool Skin(const Mesh& source, const std::vector<glm::mat4>& palette, const std::vector<glm::vec4>& tints,
              Mesh& target);
    // A target's buffers given back.
    static void ReleaseTarget(Mesh& target);

    // What the GPU wrote into `target` read back and set against the CPU's
    // skin of the same pose (Animation::Skin): the largest distance between
    // a vertex's two positions, in the mesh's units, and between its two
    // normals. False when the target cannot be read. A check for agents
    // (set_raster_debug's checkSkinning): it waits for the GPU.
    static bool CompareWithCpu(const Mesh& source, const std::vector<glm::mat4>& palette, const Mesh& target,
                               float& outPositionDifference, float& outNormalDifference);

private:
    // `source`'s vertices run through `skinProgram` with what the joints' texture
    // reads from `joints`, caught into `caught`.
    void Run(GLuint skinProgram, GLint location, const Mesh& source, const void* joints, GLsizeiptr bytes, GLuint caught);

    GLuint program = 0;
    GLint jointsLocation = -1;
    GLuint tintProgram = 0;
    GLint tintsLocation = -1;
    GLuint jointBuffer = 0;
    GLuint jointTexture = 0;
};
