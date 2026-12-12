#include "Contexts/Game/MeshLibrary.h"

#include "Contexts/Contexts.h"
#include "Contexts/Game/AssetService.h"
#include "Contexts/Game/RasterDebug.h"
#include "Infrastructure/MeshShare.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

void DrawMeshIndices(GLsizei firstIndex, GLsizei indexCount)
{
    // A mesh still being read has no indices, nor a buffer for them.
    if (indexCount <= 0)
    {
        return;
    }
    const void* offset =
        reinterpret_cast<const void*>(static_cast<std::uintptr_t>(firstIndex) * sizeof(unsigned int));
    glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, offset);
}

void SetBackFacesCulled(bool isCulled)
{
    if (isCulled && RasterDebug().cullBackFaces)
    {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(GL_CCW);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
}

bool MayCullBackFaces(const Mesh& mesh, const glm::mat4& model)
{
    return mesh.isClosed && glm::determinant(glm::mat3(model)) > 0.0f;
}

void DrawMeshIndicesInstanced(GLsizei firstIndex, GLsizei indexCount, GLsizei copies)
{
    if (indexCount <= 0 || copies <= 0)
    {
        return;
    }
    const void* offset =
        reinterpret_cast<const void*>(static_cast<std::uintptr_t>(firstIndex) * sizeof(unsigned int));
    glDrawElementsInstanced(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, offset, copies);
}

Mesh UploadSharedMesh(const std::vector<MeshVertex>& vertices, const std::vector<unsigned int>& sharedIndices,
                      const std::vector<unsigned int>& sharedFrom)
{
    std::vector<MeshVertex> shared(sharedFrom.size());
    for (size_t index = 0; index < sharedFrom.size(); ++index)
    {
        shared[index] = vertices[sharedFrom[index]];
    }
    Mesh mesh;
    mesh.vertexCount = static_cast<GLsizei>(shared.size());
    mesh.indexCount = static_cast<GLsizei>(sharedIndices.size());
    mesh.hasBounds = BoundsOfVertices(shared, mesh.boundsMin, mesh.boundsMax);

    glGenVertexArrays(1, &mesh.vao);
    glGenBuffers(1, &mesh.vbo);
    glGenBuffers(1, &mesh.ebo);
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(shared.size() * sizeof(MeshVertex)), shared.data(),
                 GL_STATIC_DRAW);
    MeshLibrary::BindVertexAttributes();
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(sharedIndices.size() * sizeof(unsigned int)),
                 sharedIndices.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    return mesh;
}

namespace
{
    Mesh UploadMesh(const std::vector<MeshVertex>& vertices)
    {
        std::vector<unsigned int> sharedIndices;
        std::vector<unsigned int> sharedFrom;
        ShareVertices(vertices, nullptr, sharedIndices, sharedFrom);
        Mesh mesh = UploadSharedMesh(vertices, sharedIndices, sharedFrom);
        mesh.isClosed = IsClosedOutward(vertices);
        return mesh;
    }

    void PushVertex(std::vector<MeshVertex>& out, const glm::vec3& position, const glm::vec3& normal, const glm::vec2& uv)
    {
        MeshVertex vertex;
        vertex.position = position;
        vertex.normal = normal;
        vertex.uv = uv;
        out.push_back(vertex);
    }

    // Unit cube spanning [-1, 1] with per-face normals (36 vertices). Each face
    // carries the full 0..1 UV square, so a texture lands once per face.
    std::vector<MeshVertex> BuildCube()
    {
        struct Face { glm::vec3 origin, uAxis, vAxis, normal; };
        const Face faces[] = {
            {{-1,-1, 1}, { 2, 0, 0}, { 0, 2, 0}, { 0, 0, 1}}, // +Z
            {{ 1,-1,-1}, {-2, 0, 0}, { 0, 2, 0}, { 0, 0,-1}}, // -Z
            {{-1,-1,-1}, { 0, 0, 2}, { 0, 2, 0}, {-1, 0, 0}}, // -X
            {{ 1,-1, 1}, { 0, 0,-2}, { 0, 2, 0}, { 1, 0, 0}}, // +X
            {{-1, 1, 1}, { 2, 0, 0}, { 0, 0,-2}, { 0, 1, 0}}, // +Y
            {{-1,-1,-1}, { 2, 0, 0}, { 0, 0, 2}, { 0,-1, 0}}, // -Y
        };
        std::vector<MeshVertex> out;
        for (const Face& face : faces)
        {
            glm::vec3 p00 = face.origin;
            glm::vec3 p10 = face.origin + face.uAxis;
            glm::vec3 p11 = face.origin + face.uAxis + face.vAxis;
            glm::vec3 p01 = face.origin + face.vAxis;
            PushVertex(out, p00, face.normal, glm::vec2(0.0f, 0.0f));
            PushVertex(out, p10, face.normal, glm::vec2(1.0f, 0.0f));
            PushVertex(out, p11, face.normal, glm::vec2(1.0f, 1.0f));
            PushVertex(out, p00, face.normal, glm::vec2(0.0f, 0.0f));
            PushVertex(out, p11, face.normal, glm::vec2(1.0f, 1.0f));
            PushVertex(out, p01, face.normal, glm::vec2(0.0f, 1.0f));
        }
        return out;
    }

    // Procedural UV sphere, radius 1, centered at origin (normal == position).
    std::vector<MeshVertex> BuildSphere(int sectors, int stacks)
    {
        const float pi = 3.14159265358979323846f;
        auto positionAt = [&](int stack, int sector) {
            float phi = pi * static_cast<float>(stack) / static_cast<float>(stacks);
            float theta = 2.0f * pi * static_cast<float>(sector) / static_cast<float>(sectors);
            float y = std::cos(phi);
            float radiusAtStack = std::sin(phi);
            return glm::vec3(radiusAtStack * std::cos(theta), y, radiusAtStack * std::sin(theta));
        };
        // Equirectangular: longitude across, latitude down from the north pole.
        auto uvAt = [&](int stack, int sector) {
            return glm::vec2(static_cast<float>(sector) / static_cast<float>(sectors),
                             1.0f - static_cast<float>(stack) / static_cast<float>(stacks));
        };

        std::vector<MeshVertex> out;
        for (int stack = 0; stack < stacks; ++stack)
        {
            for (int sector = 0; sector < sectors; ++sector)
            {
                glm::vec3 a = positionAt(stack, sector);
                glm::vec3 b = positionAt(stack + 1, sector);
                glm::vec3 c = positionAt(stack + 1, sector + 1);
                glm::vec3 d = positionAt(stack, sector + 1);
                // Two triangles per quad; normal == position on a unit sphere.
                PushVertex(out, a, a, uvAt(stack, sector));
                PushVertex(out, b, b, uvAt(stack + 1, sector));
                PushVertex(out, c, c, uvAt(stack + 1, sector + 1));
                PushVertex(out, a, a, uvAt(stack, sector));
                PushVertex(out, c, c, uvAt(stack + 1, sector + 1));
                PushVertex(out, d, d, uvAt(stack, sector + 1));
            }
        }
        return out;
    }

    // Unit ground quad in the XZ plane at y=0, facing +Y (scaled at draw time).
    std::vector<MeshVertex> BuildGround()
    {
        std::vector<MeshVertex> out;
        glm::vec3 normal(0.0f, 1.0f, 0.0f);
        PushVertex(out, {-1, 0, -1}, normal, glm::vec2(0.0f, 0.0f));
        PushVertex(out, { 1, 0, -1}, normal, glm::vec2(1.0f, 0.0f));
        PushVertex(out, { 1, 0,  1}, normal, glm::vec2(1.0f, 1.0f));
        PushVertex(out, {-1, 0, -1}, normal, glm::vec2(0.0f, 0.0f));
        PushVertex(out, { 1, 0,  1}, normal, glm::vec2(1.0f, 1.0f));
        PushVertex(out, {-1, 0,  1}, normal, glm::vec2(0.0f, 1.0f));
        return out;
    }

    // Unit sprite quad in the XY plane at z=0, facing +Z, UV (0,0) at its
    // bottom-left, where TextureLoader puts an image's bottom-left.
    std::vector<MeshVertex> BuildQuad()
    {
        std::vector<MeshVertex> out;
        glm::vec3 normal(0.0f, 0.0f, 1.0f);
        PushVertex(out, {-1, -1, 0}, normal, glm::vec2(0.0f, 0.0f));
        PushVertex(out, { 1, -1, 0}, normal, glm::vec2(1.0f, 0.0f));
        PushVertex(out, { 1,  1, 0}, normal, glm::vec2(1.0f, 1.0f));
        PushVertex(out, {-1, -1, 0}, normal, glm::vec2(0.0f, 0.0f));
        PushVertex(out, { 1,  1, 0}, normal, glm::vec2(1.0f, 1.0f));
        PushVertex(out, {-1,  1, 0}, normal, glm::vec2(0.0f, 1.0f));
        return out;
    }
}

void MeshLibrary::BindVertexAttributes()
{
    const GLsizei stride = sizeof(MeshVertex);
    glVertexAttribPointer(MeshAttribute::Position, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(MeshVertex, position));
    glEnableVertexAttribArray(MeshAttribute::Position);
    glVertexAttribPointer(MeshAttribute::Normal, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(MeshVertex, normal));
    glEnableVertexAttribArray(MeshAttribute::Normal);
    glVertexAttribPointer(MeshAttribute::Uv, 2, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(MeshVertex, uv));
    glEnableVertexAttribArray(MeshAttribute::Uv);
}

bool BoundsOfVertices(const std::vector<MeshVertex>& vertices, glm::vec3& outMin, glm::vec3& outMax)
{
    if (vertices.empty())
    {
        return false;
    }
    outMin = vertices.front().position;
    outMax = vertices.front().position;
    for (const MeshVertex& vertex : vertices)
    {
        outMin = glm::min(outMin, vertex.position);
        outMax = glm::max(outMax, vertex.position);
    }
    return true;
}

bool IsBoxOutsideView(const glm::mat4& modelViewProjection, const glm::vec3& boxMin, const glm::vec3& boxMax)
{
    // Each corner in clip space, and for each plane whether every corner is
    // beyond it: -w < x, y, z < w is the view, for any w.
    bool allBeyond[6] = {true, true, true, true, true, true};
    for (int corner = 0; corner < 8; ++corner)
    {
        glm::vec4 point((corner & 1) ? boxMax.x : boxMin.x, (corner & 2) ? boxMax.y : boxMin.y,
                        (corner & 4) ? boxMax.z : boxMin.z, 1.0f);
        glm::vec4 clip = modelViewProjection * point;
        allBeyond[0] = allBeyond[0] && (clip.x < -clip.w);
        allBeyond[1] = allBeyond[1] && (clip.x > clip.w);
        allBeyond[2] = allBeyond[2] && (clip.y < -clip.w);
        allBeyond[3] = allBeyond[3] && (clip.y > clip.w);
        allBeyond[4] = allBeyond[4] && (clip.z < -clip.w);
        allBeyond[5] = allBeyond[5] && (clip.z > clip.w);
    }
    for (bool beyond : allBeyond)
    {
        if (beyond)
        {
            return true;
        }
    }
    return false;
}

bool DynamicMesh::IsOutsideView(const glm::mat4& modelViewProjection) const
{
    return hasBounds && IsBoxOutsideView(modelViewProjection, boundsMin, boundsMax);
}

void DynamicMesh::Upload(const std::vector<MeshVertex>& vertices, const std::vector<unsigned int>& indices)
{
    hasBounds = BoundsOfVertices(vertices, boundsMin, boundsMax);
    if (vao == 0)
    {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glGenBuffers(1, &ebo);
    }

    indexCount = static_cast<GLsizei>(indices.size());

    glBindVertexArray(vao);

    // glBufferData with the new contents rather than glBufferSubData: handing
    // the driver a whole new store lets it orphan the old one instead of
    // stalling until the frame still reading it has finished.
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(MeshVertex), vertices.data(), GL_DYNAMIC_DRAW);
    MeshLibrary::BindVertexAttributes();

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(unsigned int), indices.data(), GL_DYNAMIC_DRAW);
    if (hasVertexColors)
    {
        glDisableVertexAttribArray(MeshAttribute::SectionColor);
        hasVertexColors = false;
    }

    glBindVertexArray(0);
}

void DynamicMesh::Upload(const std::vector<MeshVertex>& vertices, const std::vector<unsigned int>& indices,
                         const std::vector<glm::vec3>& vertexColors)
{
    Upload(vertices, indices);
    if (vertexColors.size() != vertices.size())
    {
        return;
    }
    if (colorVbo == 0)
    {
        glGenBuffers(1, &colorVbo);
    }
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, colorVbo);
    glBufferData(GL_ARRAY_BUFFER, vertexColors.size() * sizeof(glm::vec3), vertexColors.data(), GL_DYNAMIC_DRAW);
    glVertexAttribPointer(MeshAttribute::SectionColor, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
    glEnableVertexAttribArray(MeshAttribute::SectionColor);
    hasVertexColors = true;
    glBindVertexArray(0);
}

void DynamicMesh::Draw() const
{
    if (indexCount == 0 || vao == 0)
    {
        return;
    }

    glBindVertexArray(vao);
    glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}

void DynamicMesh::DrawRange(GLsizei first, GLsizei count) const
{
    if (vao == 0 || first < 0 || first >= indexCount)
    {
        return;
    }
    count = std::min(count, indexCount - first);
    if (count <= 0)
    {
        return;
    }

    glBindVertexArray(vao);
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT,
                   reinterpret_cast<const void*>(static_cast<size_t>(first) * sizeof(unsigned int)));
    glBindVertexArray(0);
}

bool DynamicMesh::Bind() const
{
    if (vao == 0 || indexCount == 0)
    {
        return false;
    }
    glBindVertexArray(vao);
    return true;
}

void DynamicMesh::DrawBoundRange(GLsizei first, GLsizei count) const
{
    if (first < 0 || first >= indexCount)
    {
        return;
    }
    count = std::min(count, indexCount - first);
    if (count <= 0)
    {
        return;
    }
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT,
                   reinterpret_cast<const void*>(static_cast<size_t>(first) * sizeof(unsigned int)));
}

void DynamicMesh::DrawBoundRangeInstanced(GLsizei first, GLsizei count, GLsizei instanceCount) const
{
    if (first < 0 || first >= indexCount || instanceCount <= 0)
    {
        return;
    }
    count = std::min(count, indexCount - first);
    if (count <= 0)
    {
        return;
    }
    glDrawElementsInstanced(GL_TRIANGLES, count, GL_UNSIGNED_INT,
                            reinterpret_cast<const void*>(static_cast<size_t>(first) * sizeof(unsigned int)),
                            instanceCount);
}

void DynamicMesh::Release()
{
    if (colorVbo != 0)
    {
        glDeleteBuffers(1, &colorVbo);
        colorVbo = 0;
    }
    hasVertexColors = false;
    if (ebo != 0)
    {
        glDeleteBuffers(1, &ebo);
        ebo = 0;
    }
    if (vbo != 0)
    {
        glDeleteBuffers(1, &vbo);
        vbo = 0;
    }
    if (vao != 0)
    {
        glDeleteVertexArrays(1, &vao);
        vao = 0;
    }
    indexCount = 0;
}

void MeshLibrary::Initialize()
{
    if (ready)
    {
        return;
    }
    cube = UploadMesh(CubeVertices());
    sphere = UploadMesh(SphereVertices());
    ground = UploadMesh(BuildGround());
    quad = UploadMesh(BuildQuad());
    ready = true;
}

std::vector<MeshVertex> MeshLibrary::CubeVertices()
{
    return BuildCube();
}

std::vector<MeshVertex> MeshLibrary::SphereVertices()
{
    return BuildSphere(24, 16);
}

const Mesh& MeshLibrary::ForName(const std::string& meshName) const
{
    if (meshName == "sphere.obj" || meshName == "sphere")
    {
        return sphere;
    }

    if (meshName == "cube.obj" || meshName == "cube")
    {
        return cube;
    }

    // Anything else is the project's to answer: a name that is not a primitive
    // is a file in its assets folder. The service loads it on the first ask and
    // says so once if it cannot, which is what the silent cube used to hide.
    const Mesh* projectMesh = Contexts::Get<AssetService>()->MeshForName(meshName);
    if (projectMesh != nullptr)
    {
        return *projectMesh;
    }

    return cube;
}

void MeshLibrary::Shutdown()
{
    for (Mesh* mesh : {&cube, &sphere, &ground, &quad})
    {
        if (mesh->vbo != 0)
        {
            glDeleteBuffers(1, &mesh->vbo);
        }
        if (mesh->ebo != 0)
        {
            glDeleteBuffers(1, &mesh->ebo);
        }
        if (mesh->vao != 0)
        {
            glDeleteVertexArrays(1, &mesh->vao);
        }
        mesh->vao = 0;
        mesh->vbo = 0;
        mesh->ebo = 0;
        mesh->vertexCount = 0;
        mesh->indexCount = 0;
    }
    ready = false;
}
