#include "Infrastructure/GltfLoader.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/Animation.h"

// The implementation is compiled here and nowhere else.
#define CGLTF_IMPLEMENTATION
#include "Plugins/cgltf/cgltf.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#include <unordered_map>

namespace
{
    // What a file had that this reader leaves out, said once when it is done.
    using Skipped = std::set<std::string>;

    // A rigged file as it is read (skeletal-animation.md M1): the rig being
    // filled, where each of the file's nodes went in it, where each skin's
    // joints start in the palette, and the joint each mesh of no skin rides
    // (D7). Null for a file with no skin and no clip, which is read as before.
    struct RigReading
    {
        MeshRig* rig = nullptr;
        std::unordered_map<const cgltf_node*, int> nodeIndex;
        std::unordered_map<const cgltf_skin*, int> skinBase;
        std::unordered_map<int, unsigned short> rigidJointOfNode;
    };

    RigNodePose RestOf(const cgltf_node& node)
    {
        if (node.has_matrix)
        {
            return Animation::PoseOfMatrix(glm::make_mat4(node.matrix));
        }
        RigNodePose pose;
        if (node.has_translation)
        {
            pose.translation = glm::vec3(node.translation[0], node.translation[1], node.translation[2]);
        }
        if (node.has_rotation)
        {
            pose.rotation = glm::normalize(glm::quat(node.rotation[3], node.rotation[0], node.rotation[1],
                                                     node.rotation[2]));
        }
        if (node.has_scale)
        {
            pose.scale = glm::vec3(node.scale[0], node.scale[1], node.scale[2]);
        }
        return pose;
    }

    // A node and everything below it, parents first.
    void AddRigNode(const cgltf_node& node, int parent, RigReading& reading)
    {
        if (reading.nodeIndex.count(&node) > 0)
        {
            return;
        }
        RigNode added;
        added.name = (node.name != nullptr) ? node.name : std::string();
        added.parent = parent;
        added.rest = RestOf(node);
        int index = static_cast<int>(reading.rig->nodes.size());
        reading.rig->nodes.push_back(added);
        reading.nodeIndex[&node] = index;
        for (cgltf_size child = 0; child < node.children_count; ++child)
        {
            AddRigNode(*node.children[child], index, reading);
        }
    }

    std::string ResultText(cgltf_result result)
    {
        switch (result)
        {
            case cgltf_result_data_too_short:
                return "the file is cut short";
            case cgltf_result_unknown_format:
                return "it is not glTF";
            case cgltf_result_invalid_json:
                return "its JSON does not parse";
            case cgltf_result_invalid_gltf:
                return "it breaks the glTF specification";
            case cgltf_result_file_not_found:
                return "a file it names is missing";
            case cgltf_result_io_error:
                return "a file it names cannot be read";
            case cgltf_result_out_of_memory:
                return "it does not fit in memory";
            case cgltf_result_legacy_gltf:
                return "it is glTF 1.0";
            default:
                return "an unknown error";
        }
    }

    // An image's name, and its bytes when the file carries them: in its binary
    // chunk or a buffer, or as a data URI. One beside the file is named by its
    // path from the assets folder, which the asset service resolves as any
    // other texture.
    bool NameImage(const cgltf_data* data, const cgltf_image& image, const std::string& assetName,
                   std::vector<MeshImport::EmbeddedImage>& images, std::string& outName)
    {
        std::string embeddedName = assetName + "#image" + std::to_string(cgltf_image_index(data, &image));
        if (image.buffer_view != nullptr)
        {
            const cgltf_buffer_view* view = image.buffer_view;
            const unsigned char* bytes = nullptr;
            if (view->data != nullptr)
            {
                bytes = static_cast<const unsigned char*>(view->data);
            }
            else if (view->buffer != nullptr && view->buffer->data != nullptr)
            {
                bytes = static_cast<const unsigned char*>(view->buffer->data) + view->offset;
            }
            if (bytes == nullptr)
            {
                return false;
            }
            images.push_back({embeddedName, std::vector<unsigned char>(bytes, bytes + view->size)});
            outName = embeddedName;
            return true;
        }
        if (image.uri == nullptr)
        {
            return false;
        }

        std::string uri = image.uri;
        if (uri.compare(0, 5, "data:") == 0)
        {
            size_t comma = uri.find(";base64,");
            if (comma == std::string::npos)
            {
                return false;
            }
            const char* base64 = uri.c_str() + comma + 8;
            size_t length = std::strlen(base64);
            size_t padding = 0;
            while (padding < 2 && length > padding && base64[length - 1 - padding] == '=')
            {
                ++padding;
            }
            size_t size = length / 4 * 3 - padding;
            cgltf_options options = {};
            void* decoded = nullptr;
            if (size == 0 || cgltf_load_buffer_base64(&options, size, base64, &decoded) != cgltf_result_success)
            {
                return false;
            }
            const unsigned char* bytes = static_cast<const unsigned char*>(decoded);
            images.push_back({embeddedName, std::vector<unsigned char>(bytes, bytes + size)});
            std::free(decoded);
            outName = embeddedName;
            return true;
        }

        // A relative URI, percent-escapes and all.
        std::vector<char> decodedUri(uri.begin(), uri.end());
        decodedUri.push_back('\0');
        cgltf_decode_uri(decodedUri.data());
        std::filesystem::path beside = std::filesystem::path(assetName).parent_path() / decodedUri.data();
        outName = beside.lexically_normal().generic_string();
        return true;
    }

    std::string TextureName(const cgltf_texture_view& view, const std::vector<std::string>& imageNames,
                            const cgltf_data* data, Skipped& skipped)
    {
        if (view.texture == nullptr)
        {
            return "";
        }
        if (view.texcoord != 0)
        {
            skipped.insert("textures on a second UV set");
            return "";
        }
        if (view.texture->image == nullptr)
        {
            skipped.insert("images in a format of an extension (Basis, WebP)");
            return "";
        }
        return imageNames[cgltf_image_index(data, view.texture->image)];
    }

    MeshMaterial MaterialOf(const cgltf_material& material, const std::vector<std::string>& imageNames,
                            const cgltf_data* data, Skipped& skipped)
    {
        MeshMaterial converted;
        if (material.has_pbr_metallic_roughness)
        {
            const cgltf_pbr_metallic_roughness& pbr = material.pbr_metallic_roughness;
            converted.baseColor = glm::vec3(pbr.base_color_factor[0], pbr.base_color_factor[1],
                                            pbr.base_color_factor[2]);
            converted.metallic = pbr.metallic_factor;
            converted.roughness = pbr.roughness_factor;
            converted.baseColorTexture = TextureName(pbr.base_color_texture, imageNames, data, skipped);
            // KHR_texture_transform: the base colour's, which every image of
            // the part is laid on by.
            if (pbr.base_color_texture.has_transform)
            {
                const cgltf_texture_transform& transform = pbr.base_color_texture.transform;
                converted.uvOffset = glm::vec2(transform.offset[0], transform.offset[1]);
                converted.uvScale = glm::vec2(transform.scale[0], transform.scale[1]);
                converted.uvRotation = transform.rotation;
            }
            converted.metallicRoughnessTexture = TextureName(pbr.metallic_roughness_texture, imageNames, data,
                                                             skipped);
        }
        else if (material.has_pbr_specular_glossiness)
        {
            skipped.insert("specular-glossiness materials (drawn in the defaults)");
        }
        if (material.normal_texture.texture != nullptr)
        {
            converted.normalTexture = TextureName(material.normal_texture, imageNames, data, skipped);
            converted.normalScale = material.normal_texture.scale;
        }
        float strength = material.has_emissive_strength ? material.emissive_strength.emissive_strength : 1.0f;
        converted.emissive = glm::vec3(material.emissive_factor[0], material.emissive_factor[1],
                                       material.emissive_factor[2]) * strength;
        if (material.alpha_mode == cgltf_alpha_mode_mask)
        {
            converted.alphaMode = MeshMaterial::AlphaMode::Mask;
            converted.alphaCutoff = material.alpha_cutoff;
        }
        else if (material.alpha_mode == cgltf_alpha_mode_blend)
        {
            converted.alphaMode = MeshMaterial::AlphaMode::Blend;
            if (material.has_pbr_metallic_roughness)
            {
                converted.opacity = material.pbr_metallic_roughness.base_color_factor[3];
            }
        }
        converted.isDoubleSided = material.double_sided;
        if (material.extras.data != nullptr)
        {
            nlohmann::json extras = nlohmann::json::parse(material.extras.data, nullptr, false);
            auto readNumber = [&extras](const char* name, float most, float& outNumber)
            {
                if (extras.is_object() && extras.contains(name) && extras[name].is_number())
                {
                    outNumber = std::clamp(extras[name].get<float>(), 0.0f, most);
                }
            };
            readNumber("softLight", 1.0f, converted.softLight.x);
            readNumber("softLightBelow", 8.0f, converted.softLight.y);
            readNumber("softLightAbove", 8.0f, converted.softLight.z);
            // A material named from a project's library (materials.md M2):
            // what it is made of says its coat, none unless the file gives one.
            if (extras.is_object() && extras.contains("material") && extras["material"].is_string())
            {
                converted.hasOwnCoat = true;
            }
            if (extras.is_object() && extras.contains("shine") && extras["shine"].is_object())
            {
                const nlohmann::json& shine = extras["shine"];
                auto readShine = [&shine](const char* name, float least, float most, float& outNumber)
                {
                    if (shine.contains(name) && shine[name].is_number())
                    {
                        outNumber = std::clamp(shine[name].get<float>(), least, most);
                    }
                };
                readShine("strength", 0.0f, 4.0f, converted.shine.x);
                readShine("across", -16.0f, 16.0f, converted.shine.y);
                readShine("up", -16.0f, 16.0f, converted.shine.z);
            }
            if (extras.is_object() && extras.contains("detail") && extras["detail"].is_object())
            {
                const nlohmann::json& detail = extras["detail"];
                std::string kind = detail.value("kind", std::string());
                converted.detailKind = kind.empty() ? 0 : (kind == "brushed" ? 2 : 1);
                if (detail.contains("millimetres") && detail["millimetres"].is_number())
                {
                    converted.detailMillimetres = std::clamp(detail["millimetres"].get<float>(), 0.05f, 100.0f);
                }
                if (detail.contains("strength") && detail["strength"].is_number())
                {
                    converted.detailStrength = std::clamp(detail["strength"].get<float>(), 0.0f, 1.0f);
                }
            }
        }
        if (material.has_clearcoat)
        {
            converted.hasOwnCoat = true;
            converted.coat = std::clamp(material.clearcoat.clearcoat_factor, 0.0f, 1.0f);
            converted.coatRoughness = std::clamp(material.clearcoat.clearcoat_roughness_factor, 0.0f, 1.0f);
            if (material.clearcoat.clearcoat_texture.texture != nullptr ||
                material.clearcoat.clearcoat_roughness_texture.texture != nullptr ||
                material.clearcoat.clearcoat_normal_texture.texture != nullptr)
            {
                skipped.insert("clearcoat maps (its factors are used alone)");
            }
        }
        if (material.has_sheen)
        {
            converted.sheenColor = glm::clamp(glm::vec3(material.sheen.sheen_color_factor[0],
                                                        material.sheen.sheen_color_factor[1],
                                                        material.sheen.sheen_color_factor[2]),
                                              glm::vec3(0.0f), glm::vec3(1.0f));
            converted.sheenRoughness = std::clamp(material.sheen.sheen_roughness_factor, 0.0f, 1.0f);
            if (material.sheen.sheen_color_texture.texture != nullptr ||
                material.sheen.sheen_roughness_texture.texture != nullptr)
            {
                skipped.insert("sheen maps (its factors are used alone)");
            }
        }
        if (material.occlusion_texture.texture != nullptr)
        {
            converted.occlusionTexture = TextureName(material.occlusion_texture, imageNames, data, skipped);
            converted.occlusionStrength = material.occlusion_texture.scale;
        }
        if (material.emissive_texture.texture != nullptr)
        {
            converted.emissiveTexture = TextureName(material.emissive_texture, imageNames, data, skipped);
        }
        if (material.has_transmission)
        {
            converted.transmission = material.transmission.transmission_factor;
            if (material.transmission.transmission_texture.texture != nullptr)
            {
                skipped.insert("transmission maps (the factor is used alone)");
            }
        }
        if (material.has_ior)
        {
            converted.ior = material.ior.ior;
        }
        if (material.has_volume)
        {
            skipped.insert("volumes (a transmissive part is clear inside, tinted where light enters)");
        }
        if (material.has_specular || material.has_iridescence || material.has_anisotropy ||
            material.has_dispersion || material.unlit)
        {
            skipped.insert("material extensions other than emissive strength, transmission, IOR, clearcoat and sheen");
        }
        return converted;
    }

    const cgltf_attribute* FindAttribute(const cgltf_primitive& primitive, cgltf_attribute_type type)
    {
        for (cgltf_size index = 0; index < primitive.attributes_count; ++index)
        {
            if (primitive.attributes[index].type == type && primitive.attributes[index].index == 0)
            {
                return &primitive.attributes[index];
            }
        }
        return nullptr;
    }

    bool ReadFloats(const cgltf_accessor* accessor, cgltf_size components, std::vector<float>& out)
    {
        if (accessor == nullptr || cgltf_num_components(accessor->type) != components)
        {
            return false;
        }
        out.resize(accessor->count * components);
        return cgltf_accessor_unpack_floats(accessor, out.data(), out.size()) == out.size();
    }

    // A primitive's four joints and weights a vertex, its joints made the
    // palette's: a skinned node's from JOINTS_0 and WEIGHTS_0 after its skin's
    // first, the weights made to add up to 1; any other node's its own joint,
    // whole. False when a skinned primitive's skin cannot be read.
    bool ReadInfluences(const cgltf_node& node, const cgltf_primitive& primitive, size_t vertexCount,
                        RigReading& reading, std::vector<RigSkinVertex>& outInfluences, Skipped& skipped)
    {
        outInfluences.assign(vertexCount, RigSkinVertex());
        if (node.skin == nullptr)
        {
            int nodeIndex = reading.nodeIndex[&node];
            std::unordered_map<int, unsigned short>::const_iterator found = reading.rigidJointOfNode.find(nodeIndex);
            unsigned short joint = 0;
            if (found != reading.rigidJointOfNode.end())
            {
                joint = found->second;
            }
            else
            {
                RigJoint rigid;
                rigid.node = nodeIndex;
                joint = static_cast<unsigned short>(reading.rig->joints.size());
                reading.rig->joints.push_back(rigid);
                reading.rigidJointOfNode[nodeIndex] = joint;
            }
            for (RigSkinVertex& influence : outInfluences)
            {
                std::fill(influence.joints, influence.joints + 4, joint);
                influence.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            }
            return true;
        }

        const cgltf_attribute* joints = FindAttribute(primitive, cgltf_attribute_type_joints);
        const cgltf_attribute* weights = FindAttribute(primitive, cgltf_attribute_type_weights);
        std::vector<float> weightValues;
        if (joints == nullptr || weights == nullptr || joints->data->count < vertexCount ||
            !ReadFloats(weights->data, 4, weightValues) || weightValues.size() < vertexCount * 4)
        {
            LogService::Log("[GltfLoader] A skinned primitive has no readable JOINTS_0 and WEIGHTS_0");
            return false;
        }
        for (cgltf_size index = 0; index < primitive.attributes_count; ++index)
        {
            if ((primitive.attributes[index].type == cgltf_attribute_type_joints ||
                 primitive.attributes[index].type == cgltf_attribute_type_weights) &&
                primitive.attributes[index].index > 0)
            {
                skipped.insert("joints past four a vertex (the first four kept)");
            }
        }

        int base = reading.skinBase[node.skin];
        cgltf_size skinJoints = node.skin->joints_count;
        for (size_t vertex = 0; vertex < vertexCount; ++vertex)
        {
            cgltf_uint read[4] = {0, 0, 0, 0};
            cgltf_accessor_read_uint(joints->data, vertex, read, 4);
            RigSkinVertex& influence = outInfluences[vertex];
            float total = 0.0f;
            for (int slot = 0; slot < 4; ++slot)
            {
                float weight = std::max(weightValues[(vertex * 4) + static_cast<size_t>(slot)], 0.0f);
                if (read[slot] >= skinJoints)
                {
                    weight = 0.0f;
                    read[slot] = 0;
                }
                influence.joints[slot] = static_cast<unsigned short>(base + static_cast<int>(read[slot]));
                influence.weights[slot] = weight;
                total += weight;
            }
            if (total > 0.0f)
            {
                influence.weights /= total;
            }
            else
            {
                influence.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        return true;
    }

    bool AppendPrimitive(const cgltf_data* data, const cgltf_node& node, const cgltf_primitive& primitive,
                         const glm::mat4& worldTransform, RigReading* reading, MeshImport& outImport,
                         Skipped& skipped)
    {
        if (primitive.type != cgltf_primitive_type_triangles)
        {
            skipped.insert("primitives of lines or points");
            return true;
        }
        if (primitive.has_draco_mesh_compression)
        {
            LogService::Log("[GltfLoader] A primitive is Draco-compressed, which this reader cannot read");
            return false;
        }
        if (primitive.targets_count > 0)
        {
            skipped.insert("morph targets");
        }

        std::vector<float> positions;
        const cgltf_attribute* position = FindAttribute(primitive, cgltf_attribute_type_position);
        if (position == nullptr || !ReadFloats(position->data, 3, positions))
        {
            return false;
        }
        std::vector<float> normals;
        const cgltf_attribute* normal = FindAttribute(primitive, cgltf_attribute_type_normal);
        bool hasNormals = normal != nullptr && ReadFloats(normal->data, 3, normals);
        std::vector<float> uvs;
        const cgltf_attribute* texcoord = FindAttribute(primitive, cgltf_attribute_type_texcoord);
        bool hasUvs = texcoord != nullptr && ReadFloats(texcoord->data, 2, uvs);

        size_t vertexCount = positions.size() / 3;
        std::vector<size_t> indices;
        if (primitive.indices != nullptr)
        {
            indices.resize(primitive.indices->count);
            for (cgltf_size index = 0; index < primitive.indices->count; ++index)
            {
                indices[index] = cgltf_accessor_read_index(primitive.indices, index);
            }
        }
        else
        {
            indices.resize(vertexCount);
            for (size_t index = 0; index < vertexCount; ++index)
            {
                indices[index] = index;
            }
        }

        // The node's transform is baked in: nothing downstream carries a
        // hierarchy, and a mesh placed by its node would otherwise arrive at
        // the origin at the wrong size. In a rigged file the vertices are kept
        // as bound instead, their joints beside them, and posed at rest once
        // the whole file is read (GltfLoader::Load).
        std::vector<RigSkinVertex> influences;
        glm::mat4 placement = worldTransform;
        if (reading != nullptr)
        {
            if (!ReadInfluences(node, primitive, vertexCount, *reading, influences, skipped))
            {
                return false;
            }
            placement = glm::mat4(1.0f);
        }
        glm::mat3 normalTransform = glm::mat3(glm::transpose(glm::inverse(placement)));
        unsigned int firstVertex = static_cast<unsigned int>(outImport.vertices.size());
        for (size_t triangle = 0; (triangle + 2) < indices.size(); triangle += 3)
        {
            MeshVertex built[3];
            bool complete = true;
            for (int corner = 0; corner < 3; ++corner)
            {
                size_t index = indices[triangle + corner];
                if (index >= vertexCount)
                {
                    complete = false;
                    break;
                }

                glm::vec4 point(positions[(index * 3) + 0], positions[(index * 3) + 1], positions[(index * 3) + 2],
                                1.0f);
                built[corner].position = glm::vec3(placement * point);
                if (hasNormals)
                {
                    glm::vec3 direction(normals[(index * 3) + 0], normals[(index * 3) + 1], normals[(index * 3) + 2]);
                    built[corner].normal = glm::normalize(normalTransform * direction);
                }
                if (hasUvs)
                {
                    // glTF's V runs down from the top; the engine's meshes and
                    // TextureLoader agree on the bottom, so it is flipped here
                    // rather than in the sampler.
                    built[corner].uv = glm::vec2(uvs[(index * 2) + 0], 1.0f - uvs[(index * 2) + 1]);
                }
            }
            if (!complete)
            {
                continue;
            }

            if (!hasNormals)
            {
                glm::vec3 faceNormal = glm::cross(built[1].position - built[0].position,
                                                  built[2].position - built[0].position);
                if (glm::dot(faceNormal, faceNormal) > 0.0f)
                {
                    faceNormal = glm::normalize(faceNormal);
                    built[0].normal = faceNormal;
                    built[1].normal = faceNormal;
                    built[2].normal = faceNormal;
                }
            }
            outImport.vertices.push_back(built[0]);
            outImport.vertices.push_back(built[1]);
            outImport.vertices.push_back(built[2]);
            if (reading != nullptr)
            {
                for (int corner = 0; corner < 3; ++corner)
                {
                    RigSkinVertex skin = influences[indices[triangle + corner]];
                    skin.bound = built[corner];
                    reading->rig->skin.push_back(skin);
                }
            }
        }

        unsigned int count = static_cast<unsigned int>(outImport.vertices.size()) - firstVertex;
        if (count > 0)
        {
            MeshSection section;
            section.firstVertex = firstVertex;
            section.vertexCount = count;
            section.materialIndex = (primitive.material != nullptr)
                                        ? static_cast<int>(cgltf_material_index(data, primitive.material))
                                        : -1;
            outImport.sections.push_back(section);
        }
        return true;
    }

    bool AppendNode(const cgltf_data* data, const cgltf_node& node, RigReading* reading, MeshImport& outImport,
                    Skipped& skipped)
    {
        if (node.mesh != nullptr)
        {
            glm::mat4 worldTransform(1.0f);
            cgltf_node_transform_world(&node, glm::value_ptr(worldTransform));
            for (cgltf_size index = 0; index < node.mesh->primitives_count; ++index)
            {
                if (!AppendPrimitive(data, node, node.mesh->primitives[index], worldTransform, reading, outImport,
                                     skipped))
                {
                    return false;
                }
            }
        }
        for (cgltf_size index = 0; index < node.children_count; ++index)
        {
            if (!AppendNode(data, *node.children[index], reading, outImport, skipped))
            {
                return false;
            }
        }
        return true;
    }

    // The file's nodes, parents first, and each skin's joints into the
    // palette, before any mesh is read.
    void BeginRig(const cgltf_data* data, RigReading& reading)
    {
        for (cgltf_size index = 0; index < data->nodes_count; ++index)
        {
            if (data->nodes[index].parent == nullptr)
            {
                AddRigNode(data->nodes[index], -1, reading);
            }
        }
        for (cgltf_size skinIndex = 0; skinIndex < data->skins_count; ++skinIndex)
        {
            const cgltf_skin& skin = data->skins[skinIndex];
            reading.skinBase[&skin] = static_cast<int>(reading.rig->joints.size());
            std::vector<float> inverseBinds;
            bool hasInverseBinds = skin.inverse_bind_matrices != nullptr &&
                                   ReadFloats(skin.inverse_bind_matrices, 16, inverseBinds) &&
                                   inverseBinds.size() >= skin.joints_count * 16;
            for (cgltf_size joint = 0; joint < skin.joints_count; ++joint)
            {
                RigJoint added;
                added.node = reading.nodeIndex[skin.joints[joint]];
                if (hasInverseBinds)
                {
                    added.inverseBind = glm::make_mat4(inverseBinds.data() + joint * 16);
                }
                reading.rig->joints.push_back(added);
            }
        }
    }

    // Every animation's translation, rotation and scale channels, as clips.
    void ReadClips(const cgltf_data* data, RigReading& reading, Skipped& skipped)
    {
        for (cgltf_size animationIndex = 0; animationIndex < data->animations_count; ++animationIndex)
        {
            const cgltf_animation& animation = data->animations[animationIndex];
            RigClip clip;
            clip.name = (animation.name != nullptr && animation.name[0] != '\0')
                            ? std::string(animation.name)
                            : "clip" + std::to_string(animationIndex);
            for (cgltf_size channelIndex = 0; channelIndex < animation.channels_count; ++channelIndex)
            {
                const cgltf_animation_channel& source = animation.channels[channelIndex];
                if (source.target_node == nullptr || source.sampler == nullptr)
                {
                    continue;
                }
                RigChannel channel;
                cgltf_size width = 3;
                if (source.target_path == cgltf_animation_path_type_translation)
                {
                    channel.path = RigChannelPath::Translation;
                }
                else if (source.target_path == cgltf_animation_path_type_rotation)
                {
                    channel.path = RigChannelPath::Rotation;
                    width = 4;
                }
                else if (source.target_path == cgltf_animation_path_type_scale)
                {
                    channel.path = RigChannelPath::Scale;
                }
                else
                {
                    skipped.insert("clips of morph target weights");
                    continue;
                }
                const cgltf_animation_sampler& sampler = *source.sampler;
                if (sampler.interpolation == cgltf_interpolation_type_step)
                {
                    channel.interpolation = RigInterpolation::Step;
                }
                else if (sampler.interpolation == cgltf_interpolation_type_cubic_spline)
                {
                    channel.interpolation = RigInterpolation::CubicSpline;
                }
                cgltf_size valuesAKey = (channel.interpolation == RigInterpolation::CubicSpline) ? 3 : 1;
                if (!ReadFloats(sampler.input, 1, channel.times) || channel.times.empty() ||
                    !ReadFloats(sampler.output, width, channel.values) ||
                    channel.values.size() != channel.times.size() * valuesAKey * width)
                {
                    skipped.insert("clip channels whose keys do not read");
                    continue;
                }
                channel.node = reading.nodeIndex[source.target_node];
                clip.seconds = std::max(clip.seconds, channel.times.back());
                clip.channels.push_back(std::move(channel));
            }
            reading.rig->clips.push_back(std::move(clip));
        }
    }

    // Once every mesh is read: each joint's box of the vertices it moves, and
    // the vertices drawn put at the rest pose (D6).
    void FinishRig(MeshRig& rig, std::vector<MeshVertex>& vertices)
    {
        for (const RigSkinVertex& skin : rig.skin)
        {
            for (int slot = 0; slot < 4; ++slot)
            {
                if (skin.weights[slot] <= 0.0f || skin.joints[slot] >= rig.joints.size())
                {
                    continue;
                }
                RigJoint& joint = rig.joints[skin.joints[slot]];
                if (!joint.hasBox)
                {
                    joint.boxMinimum = skin.bound.position;
                    joint.boxMaximum = skin.bound.position;
                    joint.hasBox = true;
                }
                joint.boxMinimum = glm::min(joint.boxMinimum, skin.bound.position);
                joint.boxMaximum = glm::max(joint.boxMaximum, skin.bound.position);
            }
        }
        std::vector<RigNodePose> local;
        std::vector<glm::mat4> world;
        std::vector<glm::mat4> palette;
        Animation::RestPose(rig, local);
        Animation::WorldMatrices(rig, local, world);
        Animation::Palette(rig, world, palette);
        Animation::Skin(rig, palette, vertices);
    }
}

bool GltfLoader::Load(const std::string& filePath, const std::string& assetName, MeshImport& outImport)
{
    outImport = MeshImport();
    cgltf_options options = {};
    cgltf_data* data = nullptr;
    cgltf_result result = cgltf_parse_file(&options, filePath.c_str(), &data);
    if (result == cgltf_result_success)
    {
        result = cgltf_load_buffers(&options, data, filePath.c_str());
    }
    if (result == cgltf_result_success)
    {
        result = cgltf_validate(data);
    }
    if (result != cgltf_result_success)
    {
        LogService::Log("[GltfLoader] Cannot read " + filePath + ": " + ResultText(result));
        cgltf_free(data);
        return false;
    }

    Skipped skipped;
    std::vector<std::string> imageNames(data->images_count);
    for (cgltf_size index = 0; index < data->images_count; ++index)
    {
        if (!NameImage(data, data->images[index], assetName, outImport.images, imageNames[index]))
        {
            skipped.insert("images it could not find the bytes of");
        }
    }
    for (cgltf_size index = 0; index < data->materials_count; ++index)
    {
        outImport.materials.push_back(MaterialOf(data->materials[index], imageNames, data, skipped));
    }

    // A file with a skin or a clip is rigged: its nodes, skins and clips are
    // read into a rig, and its meshes ride it (skeletal-animation.md M1).
    std::shared_ptr<MeshRig> rig;
    RigReading reading;
    RigReading* rigReading = nullptr;
    if (data->skins_count > 0 || data->animations_count > 0)
    {
        rig = std::make_shared<MeshRig>();
        reading.rig = rig.get();
        rigReading = &reading;
        BeginRig(data, reading);
    }

    // The default scene, or every root node if the file names none.
    bool isRead = true;
    const cgltf_scene* scene = (data->scene != nullptr) ? data->scene
                                                        : ((data->scenes_count > 0) ? &data->scenes[0] : nullptr);
    if (scene != nullptr)
    {
        for (cgltf_size index = 0; index < scene->nodes_count && isRead; ++index)
        {
            isRead = AppendNode(data, *scene->nodes[index], rigReading, outImport, skipped);
        }
    }
    else
    {
        for (cgltf_size index = 0; index < data->nodes_count && isRead; ++index)
        {
            if (data->nodes[index].parent == nullptr)
            {
                isRead = AppendNode(data, data->nodes[index], rigReading, outImport, skipped);
            }
        }
    }
    if (rig != nullptr && isRead)
    {
        ReadClips(data, reading, skipped);
        if (rig->joints.size() > 65535)
        {
            LogService::Log("[GltfLoader] More than 65535 joints in " + filePath + ", which this reader cannot index");
            isRead = false;
        }
        else
        {
            FinishRig(*rig, outImport.vertices);
            outImport.rig = rig;
        }
    }
    cgltf_free(data);

    if (!isRead || outImport.vertices.empty())
    {
        LogService::Log("[GltfLoader] No triangles read from: " + filePath);
        outImport = MeshImport();
        return false;
    }

    // A file none of whose parts names a material is one part, drawn in the
    // MeshRenderer's, as before files could carry one.
    bool hasMaterial = false;
    for (const MeshSection& section : outImport.sections)
    {
        hasMaterial = hasMaterial || section.materialIndex >= 0;
    }
    if (!hasMaterial)
    {
        outImport.sections.clear();
        outImport.materials.clear();
        outImport.images.clear();
    }

    std::string summary = "[GltfLoader] Loaded " + filePath + " (" + std::to_string(outImport.vertices.size() / 3) +
                          " triangles, " + std::to_string(outImport.sections.size()) + " part(s), " +
                          std::to_string(outImport.materials.size()) + " material(s)";
    if (outImport.rig != nullptr)
    {
        summary += ", " + std::to_string(outImport.rig->nodes.size()) + " node(s), " +
                   std::to_string(outImport.rig->joints.size()) + " joint(s), " +
                   std::to_string(outImport.rig->clips.size()) + " clip(s)";
        for (const RigClip& clip : outImport.rig->clips)
        {
            char seconds[32];
            std::snprintf(seconds, sizeof(seconds), "%.3f", clip.seconds);
            summary += (&clip == &outImport.rig->clips.front()) ? ": " : ", ";
            summary += "\"" + clip.name + "\" " + seconds + " s";
        }
    }
    summary += ")";
    if (!skipped.empty())
    {
        summary += "; not read:";
        for (const std::string& what : skipped)
        {
            summary += " " + what + ";";
        }
        summary.pop_back();
    }
    LogService::Log(summary);
    return true;
}
