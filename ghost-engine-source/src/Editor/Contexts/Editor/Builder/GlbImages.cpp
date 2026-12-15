#include "Contexts/Editor/Builder/GlbImages.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

namespace
{
    // The binary glTF's own words (glTF 2.0, "GLB File Format").
    constexpr std::uint32_t kGlbMagic = 0x46546C67;    // "glTF"
    constexpr std::uint32_t kGlbVersion = 2;
    constexpr std::uint32_t kJsonChunk = 0x4E4F534A;   // "JSON"
    constexpr std::uint32_t kBinaryChunk = 0x004E4942; // "BIN\0"
    constexpr std::size_t kHeaderBytes = 12;
    constexpr std::size_t kChunkHeaderBytes = 8;

    std::uint32_t ReadWord(const std::vector<unsigned char>& bytes, std::size_t at)
    {
        std::uint32_t word = 0;
        std::memcpy(&word, bytes.data() + at, sizeof(word));
        return word;
    }

    void AppendWord(std::vector<unsigned char>& bytes, std::uint32_t word)
    {
        unsigned char raw[sizeof(word)];
        std::memcpy(raw, &word, sizeof(word));
        bytes.insert(bytes.end(), raw, raw + sizeof(word));
    }

    std::size_t RoundUpToFour(std::size_t count)
    {
        return (count + 3) & ~static_cast<std::size_t>(3);
    }

    // Every view `node` names outside an image's own "bufferView": an
    // accessor's, its sparse parts', an extension's. Those views' bytes
    // are read as they are, so no image sharing one is given others.
    void CollectViewsReadElsewhere(const nlohmann::ordered_json& node, bool isImage, std::set<std::int64_t>& outViews)
    {
        if (node.is_object())
        {
            for (nlohmann::ordered_json::const_iterator entry = node.begin(); entry != node.end(); ++entry)
            {
                if (entry.key() == "bufferView" && entry.value().is_number_integer())
                {
                    if (!isImage)
                    {
                        outViews.insert(entry.value().get<std::int64_t>());
                    }
                }
                else
                {
                    CollectViewsReadElsewhere(entry.value(), false, outViews);
                }
            }
        }
        else if (node.is_array())
        {
            for (const nlohmann::ordered_json& element : node)
            {
                CollectViewsReadElsewhere(element, false, outViews);
            }
        }
    }

    bool ReadFile(const std::filesystem::path& path, std::vector<unsigned char>& outBytes)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in.is_open())
        {
            return false;
        }
        outBytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return !in.bad();
    }
}

namespace GlbImages
{
    bool Replace(const std::filesystem::path& path, const std::map<int, std::vector<unsigned char>>& replacements,
                 int& outReplaced, std::string& outWhy)
    {
        outReplaced = 0;
        std::vector<unsigned char> file;
        if (!ReadFile(path, file))
        {
            outWhy = "it could not be read";
            return false;
        }
        if (file.size() < kHeaderBytes + kChunkHeaderBytes || ReadWord(file, 0) != kGlbMagic ||
            ReadWord(file, 4) != kGlbVersion || ReadWord(file, 8) != file.size())
        {
            outWhy = "it is not a glTF 2.0 binary file";
            return false;
        }
        const std::size_t jsonStart = kHeaderBytes + kChunkHeaderBytes;
        const std::size_t jsonLength = ReadWord(file, kHeaderBytes);
        if (ReadWord(file, kHeaderBytes + 4) != kJsonChunk || jsonStart + jsonLength > file.size())
        {
            outWhy = "its first chunk is not its JSON";
            return false;
        }
        const std::size_t binaryHeader = jsonStart + jsonLength;
        if (binaryHeader + kChunkHeaderBytes > file.size() || ReadWord(file, binaryHeader + 4) != kBinaryChunk)
        {
            // No binary chunk: no image of its own to give other bytes.
            return true;
        }
        const std::size_t binaryStart = binaryHeader + kChunkHeaderBytes;
        const std::size_t binaryLength = ReadWord(file, binaryHeader);
        if (binaryStart + binaryLength > file.size())
        {
            outWhy = "its binary chunk runs past its end";
            return false;
        }

        // Its JSON, without the spaces (or zeros) it is padded with.
        std::size_t jsonEnd = jsonStart + jsonLength;
        while (jsonEnd > jsonStart && (file[jsonEnd - 1] == ' ' || file[jsonEnd - 1] == 0))
        {
            jsonEnd--;
        }
        nlohmann::ordered_json document =
            nlohmann::ordered_json::parse(file.begin() + static_cast<std::ptrdiff_t>(jsonStart),
                                          file.begin() + static_cast<std::ptrdiff_t>(jsonEnd), nullptr, false);
        if (document.is_discarded() || !document.is_object())
        {
            outWhy = "its JSON does not parse";
            return false;
        }
        if (!document.contains("images") || !document["images"].is_array() || !document.contains("bufferViews") ||
            !document["bufferViews"].is_array())
        {
            return true;
        }
        // The file's own buffer is its first, the one with no URI.
        if (!document.contains("buffers") || !document["buffers"].is_array() || document["buffers"].empty() ||
            !document["buffers"][0].is_object() || document["buffers"][0].contains("uri"))
        {
            return true;
        }

        nlohmann::ordered_json& images = document["images"];
        nlohmann::ordered_json& views = document["bufferViews"];
        const std::int64_t viewCount = static_cast<std::int64_t>(views.size());
        std::set<std::int64_t> readElsewhere;
        for (nlohmann::ordered_json::iterator entry = document.begin(); entry != document.end(); ++entry)
        {
            if (entry.key() == "images")
            {
                for (const nlohmann::ordered_json& image : entry.value())
                {
                    CollectViewsReadElsewhere(image, true, readElsewhere);
                }
            }
            else
            {
                CollectViewsReadElsewhere(entry.value(), false, readElsewhere);
            }
        }

        // The bytes each view gets: an image's replacement, where every image
        // reading the view is given the same bytes and nothing else reads it.
        std::map<std::int64_t, const std::vector<unsigned char>*> viewBytes;
        std::set<std::int64_t> refused = readElsewhere;
        for (std::size_t index = 0; index < images.size(); index++)
        {
            const nlohmann::ordered_json& image = images[index];
            if (!image.is_object() || !image.contains("bufferView") || !image["bufferView"].is_number_integer())
            {
                continue;
            }
            const std::int64_t view = image["bufferView"].get<std::int64_t>();
            std::map<int, std::vector<unsigned char>>::const_iterator replacement =
                replacements.find(static_cast<int>(index));
            if (view < 0 || view >= viewCount || replacement == replacements.end())
            {
                refused.insert(view);
                continue;
            }
            std::map<std::int64_t, const std::vector<unsigned char>*>::iterator given = viewBytes.find(view);
            if (given != viewBytes.end() && *given->second != replacement->second)
            {
                refused.insert(view);
                continue;
            }
            viewBytes[view] = &replacement->second;
        }
        for (std::int64_t view : refused)
        {
            viewBytes.erase(view);
        }

        // The views of the file's own buffer, in the order their bytes lie.
        std::vector<std::int64_t> order;
        for (std::int64_t view = 0; view < viewCount; view++)
        {
            const nlohmann::ordered_json& each = views[static_cast<std::size_t>(view)];
            if (!each.is_object() || !each.contains("byteLength") || !each["byteLength"].is_number_integer())
            {
                outWhy = "a buffer view has no length";
                return false;
            }
            if (each.value("buffer", -1) == 0)
            {
                order.push_back(view);
            }
            else
            {
                viewBytes.erase(view);
            }
        }
        if (viewBytes.empty())
        {
            return true;
        }
        std::stable_sort(order.begin(), order.end(), [&views](std::int64_t first, std::int64_t second)
        {
            return views[static_cast<std::size_t>(first)].value("byteOffset", std::int64_t{0}) <
                   views[static_cast<std::size_t>(second)].value("byteOffset", std::int64_t{0});
        });

        std::vector<unsigned char> binary;
        binary.reserve(binaryLength);
        for (std::int64_t view : order)
        {
            nlohmann::ordered_json& each = views[static_cast<std::size_t>(view)];
            const std::int64_t offset = each.value("byteOffset", std::int64_t{0});
            const std::int64_t length = each["byteLength"].get<std::int64_t>();
            if (offset < 0 || length < 0 || static_cast<std::size_t>(offset + length) > binaryLength)
            {
                outWhy = "a buffer view runs past its buffer";
                return false;
            }
            binary.resize(RoundUpToFour(binary.size()), 0);
            const std::size_t start = binary.size();
            std::map<std::int64_t, const std::vector<unsigned char>*>::const_iterator given = viewBytes.find(view);
            if (given != viewBytes.end())
            {
                binary.insert(binary.end(), given->second->begin(), given->second->end());
                each["byteLength"] = given->second->size();
            }
            else
            {
                const std::size_t from = binaryStart + static_cast<std::size_t>(offset);
                binary.insert(binary.end(), file.begin() + static_cast<std::ptrdiff_t>(from),
                              file.begin() + static_cast<std::ptrdiff_t>(from + static_cast<std::size_t>(length)));
            }
            each["byteOffset"] = start;
        }
        document["buffers"][0]["byteLength"] = binary.size();
        for (const nlohmann::ordered_json& image : images)
        {
            if (image.is_object() && image.contains("bufferView") && image["bufferView"].is_number_integer() &&
                viewBytes.count(image["bufferView"].get<std::int64_t>()) > 0)
            {
                outReplaced++;
            }
        }

        std::string json = document.dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace);
        json.resize(RoundUpToFour(json.size()), ' ');
        binary.resize(RoundUpToFour(binary.size()), 0);
        std::vector<unsigned char> written;
        written.reserve(kHeaderBytes + 2 * kChunkHeaderBytes + json.size() + binary.size());
        AppendWord(written, kGlbMagic);
        AppendWord(written, kGlbVersion);
        AppendWord(written, static_cast<std::uint32_t>(kHeaderBytes + 2 * kChunkHeaderBytes + json.size() +
                                                       binary.size()));
        AppendWord(written, static_cast<std::uint32_t>(json.size()));
        AppendWord(written, kJsonChunk);
        written.insert(written.end(), json.begin(), json.end());
        AppendWord(written, static_cast<std::uint32_t>(binary.size()));
        AppendWord(written, kBinaryChunk);
        written.insert(written.end(), binary.begin(), binary.end());

        std::filesystem::path partPath = path;
        partPath += ".part";
        std::error_code error;
        {
            std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open())
            {
                outReplaced = 0;
                outWhy = "it could not be written";
                return false;
            }
            out.write(reinterpret_cast<const char*>(written.data()), static_cast<std::streamsize>(written.size()));
            if (!out)
            {
                out.close();
                std::filesystem::remove(partPath, error);
                outReplaced = 0;
                outWhy = "it could not be written";
                return false;
            }
        }
        std::filesystem::rename(partPath, path, error);
        if (error)
        {
            std::error_code removeError;
            std::filesystem::remove(partPath, removeError);
            outReplaced = 0;
            outWhy = "it could not be put in place: " + error.message();
            return false;
        }
        return true;
    }
}
