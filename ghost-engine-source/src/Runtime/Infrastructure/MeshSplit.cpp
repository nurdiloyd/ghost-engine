#include "Infrastructure/MeshSplit.h"

#include <array>
#include <utility>
#include <vector>

namespace
{
    // A triangle a hundred metres across is in twos twelve times over at a
    // metre or two an edge; what is larger is left as it then is.
    constexpr int kMostSplits = 24;

    float AlongGroundSquared(const MeshVertex& first, const MeshVertex& second)
    {
        const float x = second.position.x - first.position.x;
        const float z = second.position.z - first.position.z;
        return x * x + z * z;
    }

    MeshVertex MiddleOf(const MeshVertex& first, const MeshVertex& second)
    {
        // The sums, so that it is the same whichever way round the edge runs.
        MeshVertex middle;
        middle.position = 0.5f * (first.position + second.position);
        const glm::vec3 normal = first.normal + second.normal;
        const float length = glm::length(normal);
        middle.normal = (length > 1.0e-6f) ? normal / length : first.normal;
        middle.uv = 0.5f * (first.uv + second.uv);
        return middle;
    }

    struct Waiting
    {
        std::array<MeshVertex, 3> corners;
        int splits = 0;
    };

    void SplitRun(const std::vector<MeshVertex>& vertices, std::size_t first, std::size_t count, float longestSquared,
                  std::vector<MeshVertex>& out)
    {
        std::vector<Waiting> waiting;
        for (std::size_t corner = first; corner + 2 < first + count; corner += 3)
        {
            waiting.push_back({{vertices[corner], vertices[corner + 1], vertices[corner + 2]}, 0});
            while (!waiting.empty())
            {
                const Waiting triangle = waiting.back();
                waiting.pop_back();
                int longestEdge = 0;
                float most = -1.0f;
                for (int edge = 0; edge < 3; ++edge)
                {
                    const float length = AlongGroundSquared(triangle.corners[edge], triangle.corners[(edge + 1) % 3]);
                    if (length > most)
                    {
                        most = length;
                        longestEdge = edge;
                    }
                }
                if (most <= longestSquared || triangle.splits >= kMostSplits)
                {
                    out.insert(out.end(), triangle.corners.begin(), triangle.corners.end());
                    continue;
                }
                const MeshVertex& from = triangle.corners[longestEdge];
                const MeshVertex& to = triangle.corners[(longestEdge + 1) % 3];
                const MeshVertex& across = triangle.corners[(longestEdge + 2) % 3];
                const MeshVertex middle = MiddleOf(from, to);
                waiting.push_back({{middle, to, across}, triangle.splits + 1});
                waiting.push_back({{from, middle, across}, triangle.splits + 1});
            }
        }
    }
}

void SplitLongEdges(MeshImport& import, float longest)
{
    // A skin is a vertex's own, and a figure has no edge as long.
    if (!(longest > 0.0f) || import.rig != nullptr || import.vertices.empty())
    {
        return;
    }
    const float longestSquared = longest * longest;
    std::vector<MeshVertex> split;
    split.reserve(import.vertices.size() + import.vertices.size() / 8);
    if (import.sections.empty())
    {
        SplitRun(import.vertices, 0, import.vertices.size(), longestSquared, split);
    }
    for (MeshSection& section : import.sections)
    {
        const std::size_t begins = split.size();
        SplitRun(import.vertices, section.firstVertex, section.vertexCount, longestSquared, split);
        section.firstVertex = static_cast<unsigned int>(begins);
        section.vertexCount = static_cast<unsigned int>(split.size() - begins);
    }
    import.vertices = std::move(split);
}
