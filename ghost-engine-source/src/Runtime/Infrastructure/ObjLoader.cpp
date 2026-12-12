#include "Infrastructure/ObjLoader.h"

#include "Contexts/Services/LogService.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace
{
    // One corner of a face, as OBJ writes it: indices into the three arrays,
    // any of which may be absent.
    struct FaceCorner
    {
        int positionIndex = 0;
        int uvIndex = 0;
        int normalIndex = 0;
    };

    // OBJ indices are 1-based, and negative ones count back from the end of
    // whatever has been read SO FAR — which is why this takes the current count
    // rather than resolving later.
    bool ResolveIndex(int writtenIndex, size_t available, size_t& outIndex)
    {
        if (writtenIndex > 0)
        {
            outIndex = static_cast<size_t>(writtenIndex - 1);
        }
        else if (writtenIndex < 0)
        {
            long long fromEnd = static_cast<long long>(available) + writtenIndex;
            if (fromEnd < 0)
            {
                return false;
            }

            outIndex = static_cast<size_t>(fromEnd);
        }
        else
        {
            return false;
        }

        return outIndex < available;
    }

    // "12", "12/4", "12//7" and "12/4/7" all appear in the wild, and a corner is
    // free to leave the middle one out.
    FaceCorner ParseCorner(const std::string& text)
    {
        FaceCorner corner;
        size_t firstSlash = text.find('/');
        if (firstSlash == std::string::npos)
        {
            corner.positionIndex = std::atoi(text.c_str());
            return corner;
        }

        corner.positionIndex = std::atoi(text.substr(0, firstSlash).c_str());

        size_t secondSlash = text.find('/', firstSlash + 1);
        if (secondSlash == std::string::npos)
        {
            corner.uvIndex = std::atoi(text.substr(firstSlash + 1).c_str());
            return corner;
        }

        std::string uvText = text.substr(firstSlash + 1, secondSlash - firstSlash - 1);
        if (!uvText.empty())
        {
            corner.uvIndex = std::atoi(uvText.c_str());
        }

        corner.normalIndex = std::atoi(text.substr(secondSlash + 1).c_str());
        return corner;
    }
}

bool ObjLoader::Load(const std::string& filePath, std::vector<MeshVertex>& outVertices)
{
    std::ifstream file(std::filesystem::path(filePath), std::ios::in);
    if (!file.is_open())
    {
        LogService::Log("[ObjLoader] Cannot open: " + filePath);
        return false;
    }

    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<glm::vec2> uvs;
    outVertices.clear();

    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        std::istringstream lineStream(line);
        std::string keyword;
        lineStream >> keyword;

        if (keyword == "v")
        {
            glm::vec3 position(0.0f);
            lineStream >> position.x >> position.y >> position.z;
            positions.push_back(position);
        }
        else if (keyword == "vn")
        {
            glm::vec3 normal(0.0f);
            lineStream >> normal.x >> normal.y >> normal.z;
            normals.push_back(normal);
        }
        else if (keyword == "vt")
        {
            glm::vec2 uv(0.0f);
            lineStream >> uv.x >> uv.y;
            uvs.push_back(uv);
        }
        else if (keyword == "f")
        {
            std::vector<FaceCorner> corners;
            std::string cornerText;
            while (lineStream >> cornerText)
            {
                corners.push_back(ParseCorner(cornerText));
            }

            if (corners.size() < 3)
            {
                continue;
            }

            // A fan from the first corner: OBJ faces are convex by convention,
            // and a quad — the one polygon that actually turns up — is exactly
            // two triangles this way.
            for (size_t corner = 1; corner + 1 < corners.size(); ++corner)
            {
                const FaceCorner* triangle[3] = {&corners[0], &corners[corner], &corners[corner + 1]};

                MeshVertex built[3];
                bool complete = true;
                for (int index = 0; index < 3; ++index)
                {
                    size_t positionIndex = 0;
                    if (!ResolveIndex(triangle[index]->positionIndex, positions.size(), positionIndex))
                    {
                        complete = false;
                        break;
                    }

                    built[index].position = positions[positionIndex];

                    size_t normalIndex = 0;
                    if (ResolveIndex(triangle[index]->normalIndex, normals.size(), normalIndex))
                    {
                        built[index].normal = normals[normalIndex];
                    }

                    size_t uvIndex = 0;
                    if (ResolveIndex(triangle[index]->uvIndex, uvs.size(), uvIndex))
                    {
                        built[index].uv = uvs[uvIndex];
                    }
                }

                if (!complete)
                {
                    continue;
                }

                // No normals in the file: one flat normal for the triangle. A
                // degenerate triangle keeps the default rather than a NaN.
                if (normals.empty())
                {
                    glm::vec3 edgeOne = built[1].position - built[0].position;
                    glm::vec3 edgeTwo = built[2].position - built[0].position;
                    glm::vec3 faceNormal = glm::cross(edgeOne, edgeTwo);
                    if (glm::dot(faceNormal, faceNormal) > 0.0f)
                    {
                        faceNormal = glm::normalize(faceNormal);
                        built[0].normal = faceNormal;
                        built[1].normal = faceNormal;
                        built[2].normal = faceNormal;
                    }
                }

                outVertices.push_back(built[0]);
                outVertices.push_back(built[1]);
                outVertices.push_back(built[2]);
            }
        }
    }

    if (outVertices.empty())
    {
        LogService::Log("[ObjLoader] No triangles in: " + filePath);
        return false;
    }

    LogService::Log("[ObjLoader] Loaded " + filePath + " (" + std::to_string(outVertices.size() / 3) + " triangles)");
    return true;
}
