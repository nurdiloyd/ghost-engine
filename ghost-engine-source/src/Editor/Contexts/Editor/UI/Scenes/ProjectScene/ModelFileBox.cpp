#include "Contexts/Editor/UI/Scenes/ProjectScene/ModelFileBox.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t GlbMagic = 0x46546C67;
    constexpr std::uint32_t JsonChunk = 0x4E4F534A;
    constexpr int FloatComponent = 5126;
    // Deeper than any exporter's: a file whose nodes go round stops here.
    constexpr int MostDepth = 64;

    glm::mat4 TransformOf(const nlohmann::json& node)
    {
        if (node.contains("matrix"))
        {
            std::vector<float> values = node["matrix"].get<std::vector<float>>();
            return values.size() == 16 ? glm::make_mat4(values.data()) : glm::mat4(1.0f);
        }
        std::vector<float> move = node.value("translation", std::vector<float>{0.0f, 0.0f, 0.0f});
        std::vector<float> turn = node.value("rotation", std::vector<float>{0.0f, 0.0f, 0.0f, 1.0f});
        std::vector<float> scale = node.value("scale", std::vector<float>{1.0f, 1.0f, 1.0f});
        if (move.size() != 3 || turn.size() != 4 || scale.size() != 3)
        {
            return glm::mat4(1.0f);
        }
        return glm::translate(glm::mat4(1.0f), glm::vec3(move[0], move[1], move[2])) *
               glm::mat4_cast(glm::quat(turn[3], turn[0], turn[1], turn[2])) *
               glm::scale(glm::mat4(1.0f), glm::vec3(scale[0], scale[1], scale[2]));
    }

    // Takes a node and what hangs from it into the box. False when a mesh's
    // extents cannot be read.
    bool TakeNode(const nlohmann::json& file, size_t index, const glm::mat4& above, int depth, ModelFileBox& box)
    {
        if (depth > MostDepth)
        {
            return false;
        }
        const nlohmann::json& node = file.at("nodes").at(index);
        glm::mat4 transform = above * TransformOf(node);
        if (node.contains("mesh"))
        {
            const nlohmann::json& mesh = file.at("meshes").at(node["mesh"].get<size_t>());
            for (const nlohmann::json& primitive : mesh.at("primitives"))
            {
                const nlohmann::json& positions =
                    file.at("accessors").at(primitive.at("attributes").at("POSITION").get<size_t>());
                std::vector<float> low = positions.at("min").get<std::vector<float>>();
                std::vector<float> high = positions.at("max").get<std::vector<float>>();
                if (positions.at("componentType").get<int>() != FloatComponent || low.size() != 3 || high.size() != 3)
                {
                    return false;
                }
                for (int corner = 0; corner < 8; ++corner)
                {
                    glm::vec4 point((corner & 1) ? high[0] : low[0], (corner & 2) ? high[1] : low[1],
                                    (corner & 4) ? high[2] : low[2], 1.0f);
                    glm::vec3 placed = glm::vec3(transform * point);
                    box.lowest = glm::min(box.lowest, placed);
                    box.highest = glm::max(box.highest, placed);
                }
            }
        }
        for (const nlohmann::json& child : node.value("children", nlohmann::json::array()))
        {
            if (!TakeNode(file, child.get<size_t>(), transform, depth + 1, box))
            {
                return false;
            }
        }
        return true;
    }
}

bool ReadModelFileBox(const std::filesystem::path& file, ModelFileBox& outBox)
{
    std::ifstream in(file, std::ios::binary);
    std::uint32_t header[5] = {};
    if (!in.read(reinterpret_cast<char*>(header), sizeof(header)) || header[0] != GlbMagic || header[4] != JsonChunk)
    {
        return false;
    }
    std::error_code sizeError;
    std::uintmax_t fileSize = std::filesystem::file_size(file, sizeError);
    if (sizeError || header[3] > fileSize)
    {
        return false;
    }
    std::string text(header[3], '\0');
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size())))
    {
        return false;
    }

    // A file that is not what it says it is reads as no box.
    try
    {
        nlohmann::json read = nlohmann::json::parse(text);
        if (!read.value("skins", nlohmann::json::array()).empty() || !read.contains("scenes"))
        {
            return false;
        }
        ModelFileBox box;
        box.lowest = glm::vec3(std::numeric_limits<float>::max());
        box.highest = glm::vec3(std::numeric_limits<float>::lowest());
        const nlohmann::json& scene = read["scenes"].at(read.value("scene", size_t(0)));
        for (const nlohmann::json& root : scene.value("nodes", nlohmann::json::array()))
        {
            if (!TakeNode(read, root.get<size_t>(), glm::mat4(1.0f), 0, box))
            {
                return false;
            }
        }
        if (box.lowest.x > box.highest.x)
        {
            return false;
        }
        outBox = box;
        return true;
    }
    catch (const nlohmann::json::exception&)
    {
        return false;
    }
}
