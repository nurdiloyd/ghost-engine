#include "Contexts/Game/SpecularAlbedo.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    // Stratified over the unit square, the same points for every cell.
    constexpr int kSamplesPerSide = 24;
    // A cosine of 0 sees the lobe edge-on and returns nothing; the first
    // column is taken just off it, where the light still meets the surface.
    constexpr float kSmallestCosine = 1.0f / 256.0f;

    float LobeWidth(float roughness)
    {
        return std::max(roughness * roughness, 0.01f);
    }

    float SmithMasking(float cosine, float width)
    {
        float widthSquared = width * width;
        return 2.0f * cosine / (cosine + std::sqrt(widthSquared + (1.0f - widthSquared) * cosine * cosine));
    }

    glm::vec3 SampleVisibleNormal(const glm::vec3& outgoing, float width, float first, float second)
    {
        glm::vec3 stretched = glm::normalize(glm::vec3(width * outgoing.x, width * outgoing.y, outgoing.z));
        float lengthSquared = stretched.x * stretched.x + stretched.y * stretched.y;
        glm::vec3 axis1 = (lengthSquared > 0.0f)
                              ? glm::vec3(-stretched.y, stretched.x, 0.0f) / std::sqrt(lengthSquared)
                              : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 axis2 = glm::cross(stretched, axis1);
        float radius = std::sqrt(first);
        float angle = 2.0f * 3.14159265f * second;
        float along1 = radius * std::cos(angle);
        float along2 = radius * std::sin(angle);
        float blend = 0.5f * (1.0f + stretched.z);
        along2 = (1.0f - blend) * std::sqrt(std::max(1.0f - along1 * along1, 0.0f)) + blend * along2;
        glm::vec3 normal = along1 * axis1 + along2 * axis2 +
                           std::sqrt(std::max(1.0f - along1 * along1 - along2 * along2, 0.0f)) * stretched;
        return glm::normalize(glm::vec3(width * normal.x, width * normal.y, std::max(normal.z, 0.0f)));
    }

    // E for one cosine and roughness. Sampled by the visible normals, the
    // lobe's value times the cosine over the density is the masking of the
    // light's direction alone, so E is its mean, 0 where the reflection goes
    // under the surface.
    float Albedo(float cosine, float roughness)
    {
        float width = LobeWidth(roughness);
        glm::vec3 outgoing(std::sqrt(std::max(1.0f - cosine * cosine, 0.0f)), 0.0f, cosine);
        double sum = 0.0;
        for (int row = 0; row < kSamplesPerSide; ++row)
        {
            for (int column = 0; column < kSamplesPerSide; ++column)
            {
                float first = (static_cast<float>(row) + 0.5f) / kSamplesPerSide;
                float second = (static_cast<float>(column) + 0.5f) / kSamplesPerSide;
                glm::vec3 halfway = SampleVisibleNormal(outgoing, width, first, second);
                glm::vec3 incoming = 2.0f * glm::dot(outgoing, halfway) * halfway - outgoing;
                if (incoming.z > 0.0f)
                {
                    sum += SmithMasking(incoming.z, width);
                }
            }
        }
        return static_cast<float>(sum / (kSamplesPerSide * kSamplesPerSide));
    }
}

std::vector<float> SpecularAlbedo::Table()
{
    std::vector<float> table(Size * Size);
    for (int roughnessIndex = 0; roughnessIndex < Size; ++roughnessIndex)
    {
        float roughness = static_cast<float>(roughnessIndex) / (Size - 1);
        for (int cosineIndex = 0; cosineIndex < Size; ++cosineIndex)
        {
            float cosine = std::max(static_cast<float>(cosineIndex) / (Size - 1), kSmallestCosine);
            table[roughnessIndex * Size + cosineIndex] = Albedo(cosine, roughness);
        }
    }
    return table;
}

std::string SpecularAlbedo::KernelSource()
{
    std::vector<float> table = Table();
    std::string source = "constant int kSpecularAlbedoSize = " + std::to_string(Size) +
                         ";\nconstant float kSpecularAlbedo[" + std::to_string(Size * Size) + "] = {";
    char number[32];
    for (size_t index = 0; index < table.size(); ++index)
    {
        std::snprintf(number, sizeof(number), "%s%.7g", (index == 0) ? "" : ",", table[index]);
        source += number;
    }
    source += "};\n";
    return source;
}
