#pragma once
#include "Infrastructure/MeshImport.h"
#include "Infrastructure/MeshVertex.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

// Attribute locations, shared by every shader that draws a MeshVertex.
namespace MeshAttribute
{
    constexpr GLuint Position = 0;
    constexpr GLuint Normal = 1;
    constexpr GLuint Uv = 2;
    // A game-made mesh's section colour a vertex (linear), for the screen
    // pass alone (photoreal.md M6c); no other program reads it.
    constexpr GLuint SectionColor = 3;
    // An instanced copy's model matrix, a column a location from here to
    // three past it, and its tint: read once a copy rather than once a
    // vertex (objects drawn together and mesh particles, scene-objects.md M3,
    // M4). A posed mesh, which is never drawn instanced, has the tint its
    // joints give it there, a vertex (SkinningPass).
    constexpr GLuint InstanceModel = 4;
    constexpr GLuint InstanceTint = 8;
    // Which of them a draw gives is a layout, and each a scene is drawn from
    // is listed in GLProgram.cpp (kMeshLayout and those after it), or its
    // first draw holds a frame for up to a second where a driver has not
    // drawn from it before.
}

// A GPU mesh built once and drawn by its indices (DrawMeshIndices): its
// vertices shared, each once however many triangles it is a corner of
// (MeshShare.h, graphics-quality.md M2), and three indices a triangle.
struct Mesh
{
    GLuint vao = 0;
    GLuint vbo = 0;
    // The indices, bound in `vao`. A skinned copy (SkinningPass) reads its
    // source's, which it does not own.
    GLuint ebo = 0;
    // Its shared vertices, and its indices, three a triangle.
    GLsizei vertexCount = 0;
    GLsizei indexCount = 0;
    // Closed and wound outward (IsClosedOutward): drawn opaque and not
    // mirrored, its back faces are left out (graphics-quality.md M2).
    bool isClosed = false;
    // The box its vertices fill, in its own space, for leaving it undrawn
    // where the camera cannot see it (IsBoxOutsideView); none for no vertices.
    bool hasBounds = false;
    glm::vec3 boundsMin = glm::vec3(0.0f);
    glm::vec3 boundsMax = glm::vec3(0.0f);
    // The parts a mesh file drew in materials of its own (a glTF's
    // primitives, photoreal.md M3b), each a range of the indices; none for a
    // mesh drawn whole in its MeshRenderer's material.
    std::vector<MeshSection> sections;
    std::vector<MeshMaterial> materials;
    // A rigged file's nodes, skin and clips (MeshRig.h; its vertices above are
    // its rest pose), and the buffer its bound vertices, joints and weights
    // are uploaded to, read through skinVao, for the GPU to skin an object's
    // pose from (SkinningPass, skeletal-animation.md D5). Null and 0 for any
    // other mesh. A skinned copy whose joints tint it has the colour of each
    // vertex in a buffer of its own, read through its `vao`.
    std::shared_ptr<const MeshRig> rig;
    GLuint skinVao = 0;
    GLuint skinVbo = 0;
    GLuint tintVbo = 0;
    bool hasJointTints = false;
    // A rigged mesh's shared vertices by the place of the rig's skin each was
    // first (MeshImport::sharedFrom): the skin is three a triangle, as read.
    std::vector<unsigned int> sharedFrom;
};

// The bound mesh's triangles from its index `firstIndex` on, `indexCount` of
// its indices: all of them, or a section's (MeshSection's range). Once, or
// once for each of `copies` whose attributes the caller has pointed the bound
// vertex array at (MeshAttribute::InstanceModel).
void DrawMeshIndices(GLsizei firstIndex, GLsizei indexCount);
// Back faces left out of what is drawn next, or drawn (GL_CULL_FACE), which
// every pass but those that ask for it leaves off.
void SetBackFacesCulled(bool isCulled);
// Whether a mesh drawn by `model` may have its back faces left out: closed
// and wound outward, and `model` not mirroring it, which would turn its
// fronts inward.
bool MayCullBackFaces(const Mesh& mesh, const glm::mat4& model);
void DrawMeshIndicesInstanced(GLsizei firstIndex, GLsizei indexCount, GLsizei copies);
// A mesh's shared vertices and indices uploaded into a new vertex array.
Mesh UploadSharedMesh(const std::vector<MeshVertex>& vertices, const std::vector<unsigned int>& sharedIndices,
                      const std::vector<unsigned int>& sharedFrom);

// The box `vertices` fill; false, and nothing written, for none.
bool BoundsOfVertices(const std::vector<MeshVertex>& vertices, glm::vec3& outMin, glm::vec3& outMax);

// Whether a box in a model's own space is wholly outside the view whose
// model-view-projection is given: all eight corners beyond one of the six clip
// planes. Conservative — a box that straddles a corner of the view reads as
// inside — so leaving out what it says is outside changes no pixel.
bool IsBoxOutsideView(const glm::mat4& modelViewProjection, const glm::vec3& boxMin, const glm::vec3& boxMax);

// A GPU mesh whose contents are replaced from the CPU, potentially every frame:
// what a procedural world is made of, where geometry is re-solved rather than
// authored. Indexed, with 32-bit indices, because a road network passes 65k
// vertices long before it looks like a city.
//
// MAIN THREAD ONLY, like every other GL object here. Upload replaces the whole
// contents; there is no partial update, because every caller so far rebuilds
// from scratch when it rebuilds at all.
class DynamicMesh
{
public:
    void Upload(const std::vector<MeshVertex>& vertices, const std::vector<unsigned int>& indices);
    // With a colour a vertex beside them (MeshAttribute::SectionColor), so a
    // mesh whose sections differ only in colour can be drawn whole.
    void Upload(const std::vector<MeshVertex>& vertices, const std::vector<unsigned int>& indices,
                const std::vector<glm::vec3>& vertexColors);
    bool HasVertexColors() const { return hasVertexColors; }
    void Release();

    // Binds and draws. Does nothing while empty, so a caller does not have to
    // guard the first frame before anything has been built.
    void Draw() const;

    // Binds and draws `count` indices from `first` on, clipped to what was
    // uploaded: one section of the mesh, drawn in a colour of its own.
    void DrawRange(GLsizei first, GLsizei count) const;

    // The same in two halves, for a caller drawing many sections in a row:
    // Bind once (false while empty), then DrawBoundRange each section, and
    // unbind the vertex array itself when done.
    bool Bind() const;
    void DrawBoundRange(GLsizei first, GLsizei count) const;
    // The same, once for each of `instanceCount` copies, whose attributes the
    // caller has pointed the bound vertex array at (MeshAttribute::InstanceModel).
    void DrawBoundRangeInstanced(GLsizei first, GLsizei count, GLsizei instanceCount) const;

    bool IsEmpty() const { return indexCount == 0; }
    GLsizei IndexCount() const { return indexCount; }

    // Whether what was uploaded is wholly outside the view (IsBoxOutsideView);
    // false for an empty mesh, which draws nothing anyway.
    bool IsOutsideView(const glm::mat4& modelViewProjection) const;

private:
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLuint colorVbo = 0;
    bool hasVertexColors = false;
    GLsizei indexCount = 0;
    bool hasBounds = false;
    glm::vec3 boundsMin = glm::vec3(0.0f);
    glm::vec3 boundsMax = glm::vec3(0.0f);
};

// The primitives every scene can name without bringing a file: a unit cube, a
// procedurally generated UV sphere, a ground quad, and the quad a sprite is
// drawn on. Any other name is the
// project's, and ForName asks AssetService for it; what the project does not
// have falls back to the cube, with one line in the log. Geometry a game
// generates itself belongs in a DynamicMesh, not here.
class MeshLibrary
{
public:
    void Initialize(); // build GL resources; the context must be current
    void Shutdown();

    // Returns the mesh for a MeshRendererComponent meshName: "cube.obj" / "sphere.obj"
    // for the primitives, otherwise the project's asset of that name; falls back
    // to the cube for anything the project does not have.
    const Mesh& ForName(const std::string& meshName) const;
    const Mesh& Ground() const { return ground; }
    // A unit quad in the XY plane, [-1, 1] on both axes, facing +Z, its UV 0..1
    // with (0, 0) at the bottom-left: what a SpriteRenderer is drawn on.
    const Mesh& Quad() const { return quad; }

    // Points the standard attribute layout at whatever array buffer is bound.
    // Shared with DynamicMesh so the two can never disagree about the stride.
    static void BindVertexAttributes();

    // The cube's and the sphere's triangles exactly as they are drawn, three
    // vertices a triangle: what the path tracer intersects, so its silhouettes
    // are raster's (path-tracing.md M2). Static, so nothing here grows a member
    // that a game embedding a MeshLibrary would have to be rebuilt for.
    static std::vector<MeshVertex> CubeVertices();
    static std::vector<MeshVertex> SphereVertices();

private:
    bool ready = false;
    Mesh cube;
    Mesh sphere;
    Mesh ground;
    Mesh quad;
};
