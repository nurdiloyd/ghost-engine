#include "Infrastructure/MeshShare.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace
{
    // A vertex's bytes, and its skin's joints and weights, as one key.
    struct VertexBytes
    {
        const std::vector<MeshVertex>* vertices = nullptr;
        const std::vector<RigSkinVertex>* skin = nullptr;

        std::size_t Hash(unsigned int place) const
        {
            std::uint64_t hash = 14695981039346656037ULL;
            auto mix = [&hash](const void* data, std::size_t size)
            {
                const unsigned char* bytes = static_cast<const unsigned char*>(data);
                for (std::size_t index = 0; index < size; ++index)
                {
                    hash ^= bytes[index];
                    hash *= 1099511628211ULL;
                }
            };
            const MeshVertex& vertex = (*vertices)[place];
            mix(&vertex.position, sizeof(vertex.position));
            mix(&vertex.normal, sizeof(vertex.normal));
            mix(&vertex.uv, sizeof(vertex.uv));
            if (skin != nullptr)
            {
                const RigSkinVertex& influence = (*skin)[place];
                mix(influence.joints, sizeof(influence.joints));
                mix(&influence.weights, sizeof(influence.weights));
            }
            return static_cast<std::size_t>(hash);
        }

        bool Equal(unsigned int first, unsigned int second) const
        {
            const MeshVertex& one = (*vertices)[first];
            const MeshVertex& other = (*vertices)[second];
            if (std::memcmp(&one.position, &other.position, sizeof(one.position)) != 0 ||
                std::memcmp(&one.normal, &other.normal, sizeof(one.normal)) != 0 ||
                std::memcmp(&one.uv, &other.uv, sizeof(one.uv)) != 0)
            {
                return false;
            }
            if (skin == nullptr)
            {
                return true;
            }
            const RigSkinVertex& oneInfluence = (*skin)[first];
            const RigSkinVertex& otherInfluence = (*skin)[second];
            return std::memcmp(oneInfluence.joints, otherInfluence.joints, sizeof(oneInfluence.joints)) == 0 &&
                   std::memcmp(&oneInfluence.weights, &otherInfluence.weights, sizeof(oneInfluence.weights)) == 0;
        }
    };

    struct PlaceHash
    {
        const VertexBytes* bytes = nullptr;
        std::size_t operator()(unsigned int place) const
        {
            return bytes->Hash(place);
        }
    };

    struct PlaceEqual
    {
        const VertexBytes* bytes = nullptr;
        bool operator()(unsigned int first, unsigned int second) const
        {
            return bytes->Equal(first, second);
        }
    };
}

void ShareVertices(const std::vector<MeshVertex>& vertices, const std::vector<RigSkinVertex>* skin,
                   std::vector<unsigned int>& outIndices, std::vector<unsigned int>& outFrom)
{
    outIndices.clear();
    outFrom.clear();
    if (skin != nullptr && skin->size() != vertices.size())
    {
        skin = nullptr;
    }

    VertexBytes bytes;
    bytes.vertices = &vertices;
    bytes.skin = skin;
    PlaceHash hash;
    hash.bytes = &bytes;
    PlaceEqual equal;
    equal.bytes = &bytes;
    // Each vertex seen, by its first place; and each place's shared vertex.
    std::unordered_set<unsigned int, PlaceHash, PlaceEqual> seen(vertices.size(), hash, equal);
    std::vector<unsigned int> sharedOfPlace(vertices.size(), 0);
    outIndices.reserve(vertices.size());
    for (unsigned int place = 0; place < static_cast<unsigned int>(vertices.size()); ++place)
    {
        std::pair<std::unordered_set<unsigned int, PlaceHash, PlaceEqual>::iterator, bool> found = seen.insert(place);
        if (found.second)
        {
            sharedOfPlace[place] = static_cast<unsigned int>(outFrom.size());
            outFrom.push_back(place);
        }
        else
        {
            sharedOfPlace[place] = sharedOfPlace[*found.first];
        }
        outIndices.push_back(sharedOfPlace[place]);
    }
}

bool IsClosedOutward(const std::vector<MeshVertex>& vertices)
{
    if (vertices.size() < 12 || vertices.size() % 3 != 0)
    {
        return false;
    }
    // Each position once, by its bits.
    struct PositionHash
    {
        std::size_t operator()(const glm::vec3& position) const
        {
            std::uint32_t bits[3];
            std::memcpy(bits, &position, sizeof(bits));
            return static_cast<std::size_t>(bits[0] * 73856093u ^ bits[1] * 19349663u ^ bits[2] * 83492791u);
        }
    };
    struct PositionEqual
    {
        bool operator()(const glm::vec3& first, const glm::vec3& second) const
        {
            return std::memcmp(&first, &second, sizeof(glm::vec3)) == 0;
        }
    };
    std::unordered_map<glm::vec3, std::uint32_t, PositionHash, PositionEqual> positions;
    positions.reserve(vertices.size() / 2);
    std::vector<std::uint32_t> corners(vertices.size());
    for (size_t place = 0; place < vertices.size(); ++place)
    {
        std::pair<std::unordered_map<glm::vec3, std::uint32_t, PositionHash, PositionEqual>::iterator, bool> found =
            positions.emplace(vertices[place].position, static_cast<std::uint32_t>(positions.size()));
        corners[place] = found.first->second;
    }

    // Each edge gone along one way counts one up, the other way one down,
    // keyed by its corners in order; a closed surface leaves every key at 0.
    std::unordered_map<std::uint64_t, int> edges;
    edges.reserve(vertices.size());
    double enclosed = 0.0;
    for (size_t triangle = 0; triangle + 2 < vertices.size(); triangle += 3)
    {
        std::uint32_t corner[3] = {corners[triangle], corners[triangle + 1], corners[triangle + 2]};
        if (corner[0] == corner[1] || corner[1] == corner[2] || corner[2] == corner[0])
        {
            continue;
        }
        for (int side = 0; side < 3; ++side)
        {
            std::uint32_t from = corner[side];
            std::uint32_t to = corner[(side + 1) % 3];
            bool isForward = from < to;
            std::uint64_t key = isForward ? (static_cast<std::uint64_t>(from) << 32) | to
                                          : (static_cast<std::uint64_t>(to) << 32) | from;
            edges[key] += isForward ? 1 : -1;
        }
        glm::dvec3 first(vertices[triangle].position);
        glm::dvec3 second(vertices[triangle + 1].position);
        glm::dvec3 third(vertices[triangle + 2].position);
        enclosed += glm::dot(first, glm::cross(second, third));
    }
    for (const std::pair<const std::uint64_t, int>& edge : edges)
    {
        if (edge.second != 0)
        {
            return false;
        }
    }
    return enclosed > 0.0;
}
