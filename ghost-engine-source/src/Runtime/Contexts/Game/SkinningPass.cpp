#include "Contexts/Game/SkinningPass.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/Animation.h"
#include "Infrastructure/GLProgram.h"

#include <algorithm>
#include <cstddef>
#include <string>

namespace
{
    // A bound vertex as the skinning program reads it: its position, normal and
    // UV as the rig keeps them, its four joints and their weights.
    struct SourceVertex
    {
        float position[3];
        float normal[3];
        float uv[2];
        unsigned short joints[4];
        float weights[4];
    };

    namespace SourceAttribute
    {
        constexpr GLuint Position = 0;
        constexpr GLuint Normal = 1;
        constexpr GLuint Uv = 2;
        constexpr GLuint Joints = 3;
        constexpr GLuint Weights = 4;
    }

    // The joints' texture is bound on its own target, which no program of the
    // renderer's samples, so the unit's 2D texture is left as it was.
    constexpr GLint kJointsUnit = 0;

    // Each vertex as its joints carry it: the matrices mixed by the weights,
    // the normal turned by the mixed matrix and normalised, as
    // Animation::Skin does on the CPU.
    const char* kVertexShader = R"GLSL(#version 330 core
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in uvec4 a_joints;
layout(location = 4) in vec4 a_weights;

uniform samplerBuffer u_joints;

out vec3 o_position;
out vec3 o_normal;
out vec2 o_uv;

mat4 JointMatrix(uint joint)
{
    int first = int(joint) * 4;
    return mat4(texelFetch(u_joints, first), texelFetch(u_joints, first + 1), texelFetch(u_joints, first + 2),
                texelFetch(u_joints, first + 3));
}

void main()
{
    mat4 mixed = a_weights.x * JointMatrix(a_joints.x) + a_weights.y * JointMatrix(a_joints.y) +
                 a_weights.z * JointMatrix(a_joints.z) + a_weights.w * JointMatrix(a_joints.w);
    o_position = (mixed * vec4(a_position, 1.0)).xyz;
    vec3 normal = mat3(mixed) * a_normal;
    float normalLength = length(normal);
    o_normal = (normalLength > 0.0) ? normal / normalLength : a_normal;
    o_uv = a_uv;
}
)GLSL";

    // The colour its joints give each vertex, mixed by the same weights: a
    // texel a joint.
    const char* kTintVertexShader = R"GLSL(#version 330 core
layout(location = 3) in uvec4 a_joints;
layout(location = 4) in vec4 a_weights;

uniform samplerBuffer u_joints;

out vec3 o_tint;

void main()
{
    o_tint = a_weights.x * texelFetch(u_joints, int(a_joints.x)).rgb +
             a_weights.y * texelFetch(u_joints, int(a_joints.y)).rgb +
             a_weights.z * texelFetch(u_joints, int(a_joints.z)).rgb +
             a_weights.w * texelFetch(u_joints, int(a_joints.w)).rgb;
}
)GLSL";

    // Nothing is drawn (the rasterizer is off); a program is linked whole.
    const char* kFragmentShader = R"GLSL(#version 330 core
out vec4 o_color;
void main()
{
    o_color = vec4(0.0);
}
)GLSL";

    // A program of `vertexSource` alone, `outputs` caught in their order with
    // nothing between, and where its joints' texture is asked for.
    GLuint LinkCatching(const char* vertexSource, const std::vector<const char*>& outputs, GLint& outJointsLocation)
    {
        GLuint vertexShader = GLProgram::CompileShader(GL_VERTEX_SHADER, vertexSource, "SkinningPass");
        GLuint fragmentShader = GLProgram::CompileShader(GL_FRAGMENT_SHADER, kFragmentShader, "SkinningPass");
        GLuint program = glCreateProgram();
        glAttachShader(program, vertexShader);
        glAttachShader(program, fragmentShader);
        glTransformFeedbackVaryings(program, static_cast<GLsizei>(outputs.size()), outputs.data(),
                                    GL_INTERLEAVED_ATTRIBS);
        glLinkProgram(program);
        GLint linked = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked)
        {
            char infoLog[512];
            glGetProgramInfoLog(program, 512, nullptr, infoLog);
            LogService::Error(std::string("[SkinningPass] Program link failed: ") + infoLog);
        }
        glDeleteShader(vertexShader);
        glDeleteShader(fragmentShader);
        outJointsLocation = glGetUniformLocation(program, "u_joints");
        return program;
    }
}

void SkinningPass::UploadSource(const MeshRig& rig, const std::vector<unsigned int>& sharedFrom, GLuint& outVao,
                               GLuint& outVbo)
{
    std::vector<SourceVertex> vertices(sharedFrom.size());
    for (size_t index = 0; index < sharedFrom.size(); ++index)
    {
        const RigSkinVertex& skin = rig.skin[sharedFrom[index]];
        SourceVertex& vertex = vertices[index];
        for (int axis = 0; axis < 3; ++axis)
        {
            vertex.position[axis] = skin.bound.position[axis];
            vertex.normal[axis] = skin.bound.normal[axis];
        }
        vertex.uv[0] = skin.bound.uv.x;
        vertex.uv[1] = skin.bound.uv.y;
        for (int slot = 0; slot < 4; ++slot)
        {
            vertex.joints[slot] = skin.joints[slot];
            vertex.weights[slot] = skin.weights[slot];
        }
    }

    glGenVertexArrays(1, &outVao);
    glGenBuffers(1, &outVbo);
    glBindVertexArray(outVao);
    glBindBuffer(GL_ARRAY_BUFFER, outVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(SourceVertex)), vertices.data(),
                 GL_STATIC_DRAW);
    const GLsizei stride = sizeof(SourceVertex);
    glVertexAttribPointer(SourceAttribute::Position, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(SourceVertex, position)));
    glEnableVertexAttribArray(SourceAttribute::Position);
    glVertexAttribPointer(SourceAttribute::Normal, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(SourceVertex, normal)));
    glEnableVertexAttribArray(SourceAttribute::Normal);
    glVertexAttribPointer(SourceAttribute::Uv, 2, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(SourceVertex, uv)));
    glEnableVertexAttribArray(SourceAttribute::Uv);
    glVertexAttribIPointer(SourceAttribute::Joints, 4, GL_UNSIGNED_SHORT, stride,
                           reinterpret_cast<void*>(offsetof(SourceVertex, joints)));
    glEnableVertexAttribArray(SourceAttribute::Joints);
    glVertexAttribPointer(SourceAttribute::Weights, 4, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(SourceVertex, weights)));
    glEnableVertexAttribArray(SourceAttribute::Weights);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void SkinningPass::ReleaseSource(GLuint& vao, GLuint& vbo)
{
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
}

void SkinningPass::Initialize()
{
    if (program != 0)
    {
        return;
    }
    // Caught in MeshVertex's order and nothing between: position, normal, UV.
    program = LinkCatching(kVertexShader, {"o_position", "o_normal", "o_uv"}, jointsLocation);
    tintProgram = LinkCatching(kTintVertexShader, {"o_tint"}, tintsLocation);

    glGenBuffers(1, &jointBuffer);
    glBindBuffer(GL_TEXTURE_BUFFER, jointBuffer);
    glBufferData(GL_TEXTURE_BUFFER, sizeof(glm::mat4), nullptr, GL_STREAM_DRAW);
    glGenTextures(1, &jointTexture);
    glBindTexture(GL_TEXTURE_BUFFER, jointTexture);
    glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, jointBuffer);
    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
}

void SkinningPass::Shutdown()
{
    if (jointTexture != 0)
    {
        glDeleteTextures(1, &jointTexture);
        jointTexture = 0;
    }
    if (jointBuffer != 0)
    {
        glDeleteBuffers(1, &jointBuffer);
        jointBuffer = 0;
    }
    if (program != 0)
    {
        glDeleteProgram(program);
        program = 0;
    }
    if (tintProgram != 0)
    {
        glDeleteProgram(tintProgram);
        tintProgram = 0;
    }
}

void SkinningPass::Run(GLuint skinProgram, GLint location, const Mesh& source, const void* joints, GLsizeiptr bytes,
                       GLuint caught)
{
    // The joints', the buffer's old store let go so a frame still drawing
    // from it is not waited on.
    glBindBuffer(GL_TEXTURE_BUFFER, jointBuffer);
    glBufferData(GL_TEXTURE_BUFFER, bytes, joints, GL_STREAM_DRAW);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);

    glUseProgram(skinProgram);
    glActiveTexture(GL_TEXTURE0 + kJointsUnit);
    glBindTexture(GL_TEXTURE_BUFFER, jointTexture);
    glUniform1i(location, kJointsUnit);

    glEnable(GL_RASTERIZER_DISCARD);
    glBindVertexArray(source.skinVao);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, caught);
    glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, source.vertexCount);
    glEndTransformFeedback();
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
    glBindVertexArray(0);
    glDisable(GL_RASTERIZER_DISCARD);

    glBindTexture(GL_TEXTURE_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
}

bool SkinningPass::Skin(const Mesh& source, const std::vector<glm::mat4>& palette, const std::vector<glm::vec4>& tints,
                        Mesh& target)
{
    if (program == 0 || source.skinVao == 0 || source.rig == nullptr || palette.size() < source.rig->joints.size() ||
        palette.empty() || source.vertexCount <= 0)
    {
        return false;
    }

    // The target: as many MeshVertex as the source has vertices.
    GLsizeiptr targetBytes = static_cast<GLsizeiptr>(source.vertexCount) * static_cast<GLsizeiptr>(sizeof(MeshVertex));
    if (target.vbo == 0 || target.vertexCount != source.vertexCount || target.ebo != source.ebo)
    {
        ReleaseTarget(target);
        glGenVertexArrays(1, &target.vao);
        glGenBuffers(1, &target.vbo);
        glBindVertexArray(target.vao);
        glBindBuffer(GL_ARRAY_BUFFER, target.vbo);
        glBufferData(GL_ARRAY_BUFFER, targetBytes, nullptr, GL_DYNAMIC_COPY);
        MeshLibrary::BindVertexAttributes();
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, source.ebo);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        target.vertexCount = source.vertexCount;
        target.ebo = source.ebo;
        target.indexCount = source.indexCount;
        target.isClosed = source.isClosed;
    }

    Run(program, jointsLocation, source, palette.data(),
        static_cast<GLsizeiptr>(palette.size() * sizeof(glm::mat4)), target.vbo);

    target.hasJointTints = tints.size() >= source.rig->joints.size();
    if (!target.hasJointTints)
    {
        return true;
    }
    if (target.tintVbo == 0)
    {
        glGenBuffers(1, &target.tintVbo);
        glBindVertexArray(target.vao);
        glBindBuffer(GL_ARRAY_BUFFER, target.tintVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(source.vertexCount * sizeof(glm::vec3)), nullptr,
                     GL_DYNAMIC_COPY);
        glVertexAttribPointer(MeshAttribute::InstanceTint, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
        glEnableVertexAttribArray(MeshAttribute::InstanceTint);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    Run(tintProgram, tintsLocation, source, tints.data(), static_cast<GLsizeiptr>(tints.size() * sizeof(glm::vec4)),
        target.tintVbo);
    return true;
}

bool SkinningPass::CompareWithCpu(const Mesh& source, const std::vector<glm::mat4>& palette, const Mesh& target,
                                  float& outPositionDifference, float& outNormalDifference)
{
    if (source.rig == nullptr || target.vbo == 0 || target.vertexCount != source.vertexCount)
    {
        return false;
    }
    std::vector<MeshVertex> gpu(static_cast<size_t>(target.vertexCount));
    glBindBuffer(GL_ARRAY_BUFFER, target.vbo);
    glGetBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(gpu.size() * sizeof(MeshVertex)), gpu.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    // The CPU skins the skin as it was read, three a triangle; each shared
    // vertex is set against the place it was first.
    std::vector<MeshVertex> cpu;
    Animation::Skin(*source.rig, palette, cpu);
    if (source.sharedFrom.size() != gpu.size())
    {
        return false;
    }
    outPositionDifference = 0.0f;
    outNormalDifference = 0.0f;
    for (size_t vertex = 0; vertex < gpu.size(); ++vertex)
    {
        size_t place = source.sharedFrom[vertex];
        if (place >= cpu.size())
        {
            return false;
        }
        outPositionDifference = std::max(outPositionDifference, glm::length(gpu[vertex].position - cpu[place].position));
        outNormalDifference = std::max(outNormalDifference, glm::length(gpu[vertex].normal - cpu[place].normal));
    }
    return true;
}

void SkinningPass::ReleaseTarget(Mesh& target)
{
    if (target.vbo != 0)
    {
        glDeleteBuffers(1, &target.vbo);
        target.vbo = 0;
    }
    if (target.tintVbo != 0)
    {
        glDeleteBuffers(1, &target.tintVbo);
        target.tintVbo = 0;
    }
    target.hasJointTints = false;
    if (target.vao != 0)
    {
        glDeleteVertexArrays(1, &target.vao);
        target.vao = 0;
    }
    // Its source's indices, not its own to delete.
    target.ebo = 0;
    target.vertexCount = 0;
    target.indexCount = 0;
}
