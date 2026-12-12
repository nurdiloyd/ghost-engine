#include "Infrastructure/TextureLoader.h"
#include "Contexts/Services/LogService.h"

// The runtime's own stb_image (game-ui.md D8), static to this file, so it
// meets no other copy in the process: the editor's GUI compiles one of its
// own, which the runtime does not link.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <map>
#include <unordered_map>

namespace TextureLoader
{
    namespace
    {
        // Samples per texel at the steepest angle, where the driver offers that
        // many: 8 is where the gain stops being visible, at half the cost of 16.
        constexpr float kAnisotropy = 8.0f;

        // Every texture this loader holds, by its GL name (E65). Touched only
        // where GL is, on the main thread.
        std::unordered_map<GLuint, HeldTexture>& Held()
        {
            static std::unordered_map<GLuint, HeldTexture> held;
            return held;
        }

        // SetLargestSide's; main thread, as every upload is.
        int g_largestSide = 0;

        // The levels to leave out of a chain `width` by `height` for its
        // first to fit within the largest side.
        size_t LevelsAbove(int width, int height)
        {
            size_t skipped = 0;
            if (g_largestSide <= 0)
            {
                return 0;
            }
            while (std::max(width, height) > g_largestSide && (width > 1 || height > 1))
            {
                width = std::max(width / 2, 1);
                height = std::max(height / 2, 1);
                skipped++;
            }
            return skipped;
        }

        // A texture's bytes with every level of its mip chain, down to one
        // texel, at `bytesPerTexel`.
        size_t MipChainBytes(int width, int height, size_t bytesPerTexel)
        {
            size_t bytes = 0;
            int levelWidth = std::max(width, 1);
            int levelHeight = std::max(height, 1);
            while (true)
            {
                bytes += static_cast<size_t>(levelWidth) * static_cast<size_t>(levelHeight) * bytesPerTexel;
                if (levelWidth == 1 && levelHeight == 1)
                {
                    break;
                }
                levelWidth = std::max(levelWidth / 2, 1);
                levelHeight = std::max(levelHeight / 2, 1);
            }
            return bytes;
        }
    }

    std::vector<FormatTotal> HeldByFormat()
    {
        std::map<std::string, FormatTotal> byFormat;
        for (const std::pair<const GLuint, HeldTexture>& entry : Held())
        {
            FormatTotal& total = byFormat[entry.second.format];
            total.format = entry.second.format;
            total.textures++;
            total.bytes += entry.second.bytes;
        }
        std::vector<FormatTotal> totals;
        for (const std::pair<const std::string, FormatTotal>& entry : byFormat)
        {
            totals.push_back(entry.second);
        }
        std::sort(totals.begin(), totals.end(),
                  [](const FormatTotal& first, const FormatTotal& second) { return first.bytes > second.bytes; });
        return totals;
    }

    std::vector<HeldTexture> LargestHeld(size_t count)
    {
        std::vector<HeldTexture> textures;
        textures.reserve(Held().size());
        for (const std::pair<const GLuint, HeldTexture>& entry : Held())
        {
            textures.push_back(entry.second);
        }
        std::sort(textures.begin(), textures.end(), [](const HeldTexture& first, const HeldTexture& second)
                  { return (first.bytes != second.bytes) ? first.bytes > second.bytes : first.label < second.label; });
        if (textures.size() > count)
        {
            textures.resize(count);
        }
        return textures;
    }

    Texture Load(const std::string& path)
    {
        Texture texture;
        LoadInto(path, texture);
        return texture;
    }

    // RGBA8, rows flipped, from a file or from its bytes (null `encoded`
    // reads `path`); null when it will not decode.
    static unsigned char* DecodeFlipped(const std::string& path, const std::vector<unsigned char>* encoded,
                                        int& width, int& height)
    {
        // This thread's flip, not stb_image's global one: decodes run on
        // TextureDecoder's workers as well as here, and a flag one of them
        // cleared under another would leave an image upside down. The
        // stb_image this compiles keeps the flag, and its failure reason, a
        // thread's own (STBI_THREAD_LOCAL).
        stbi_set_flip_vertically_on_load_thread(1);
        int channelsInFile = 0;
        unsigned char* pixels = nullptr;
        if (encoded == nullptr)
        {
            pixels = stbi_load(path.c_str(), &width, &height, &channelsInFile, 4);
        }
        else if (!encoded->empty())
        {
            pixels = stbi_load_from_memory(encoded->data(), static_cast<int>(encoded->size()), &width, &height,
                                           &channelsInFile, 4);
        }
        stbi_set_flip_vertically_on_load_thread(0);
        return pixels;
    }

    // The bound texture repeated and filtered, as every texture here is, its
    // channels read as they are (a compressed one sets its own after, E65).
    static void SetSampling()
    {
        static const GLint kChannelsAsTheyAre[4] = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, kChannelsAsTheyAre);
        // Repeated, so a mesh can tile it past its edge (MeshRendererComponent's
        // tiling); the sprite program, which draws a texture once per quad and
        // would have the opposite edge bleed in under filtering, clamps it at
        // bind, as the object program sets repeat at bind, so a texture both
        // draw is right for each. Mipmapped because the city is seen from a
        // camera that dollies out to 50 m, and filtered anisotropically where
        // the driver has it: a ground seen at a grazing angle keeps its detail
        // into the distance, instead of the blur the isotropic choice of level
        // gives it there.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        if (GLAD_GL_EXT_texture_filter_anisotropic || GLAD_GL_ARB_texture_filter_anisotropic)
        {
            GLfloat largestAnisotropy = 1.0f;
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &largestAnisotropy);
            glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY, std::min(largestAnisotropy, kAnisotropy));
        }
    }

    // A texture's name: only a texture that has none yet gets one; a reload
    // writes over the name it already has.
    static void EnsureName(Texture& texture)
    {
        if (texture.id == 0)
        {
            glGenTextures(1, &texture.id);
        }
    }

    // RGBA8 pixels, rows flipped, into `texture` (its id kept when it has
    // one), filtered and mipmapped as every texture here is.
    static void UploadRgba(const unsigned char* pixels, int width, int height, const std::string& label,
                           Texture& texture)
    {
        texture.width = width;
        texture.height = height;
        EnsureName(texture);

        glBindTexture(GL_TEXTURE_2D, texture.id);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, texture.width, texture.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        SetSampling();
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, 0);

        HeldTexture& held = Held()[texture.id];
        held.label = label;
        held.format = "RGBA8";
        held.width = texture.width;
        held.height = texture.height;
        held.bytes = MipChainBytes(texture.width, texture.height, 4);

        LogService::Log("[TextureLoader] Loaded " + label + " (" + std::to_string(texture.width) + "x" +
                        std::to_string(texture.height) + ")");
    }

    bool UploadCompressed(const CompressedLevels& levels, const std::string& label, Texture& texture)
    {
        // A whole chain: the image's own size down to one texel, a level each.
        int width = levels.width;
        int height = levels.height;
        size_t chainLength = 1;
        while (width > 1 || height > 1)
        {
            width = std::max(width / 2, 1);
            height = std::max(height / 2, 1);
            chainLength++;
        }
        if (levels.width <= 0 || levels.height <= 0 || levels.internalFormat == 0 ||
            levels.levels.size() != chainLength)
        {
            LogService::Error("[TextureLoader] No whole chain of compressed levels to upload for " + label);
            return false;
        }

        // The levels above the largest side left out: the first uploaded is
        // the one that fits, and the chain goes on from it.
        size_t skipped = LevelsAbove(levels.width, levels.height);
        width = levels.width;
        height = levels.height;
        for (size_t level = 0; level < skipped; level++)
        {
            width = std::max(width / 2, 1);
            height = std::max(height / 2, 1);
        }
        texture.width = width;
        texture.height = height;
        EnsureName(texture);
        glBindTexture(GL_TEXTURE_2D, texture.id);
        size_t bytes = 0;
        for (size_t level = skipped; level < levels.levels.size(); level++)
        {
            const std::vector<unsigned char>& blocks = levels.levels[level];
            glCompressedTexImage2D(GL_TEXTURE_2D, static_cast<GLint>(level - skipped), levels.internalFormat, width,
                                   height, 0, static_cast<GLsizei>(blocks.size()), blocks.data());
            bytes += blocks.size();
            width = std::max(width / 2, 1);
            height = std::max(height / 2, 1);
        }
        // A chain uploaded from a later level may be shorter than the GL
        // default's thousand levels: it ends at its own last.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(levels.levels.size() - skipped - 1));
        SetSampling();
        glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, levels.swizzle);
        glBindTexture(GL_TEXTURE_2D, 0);

        HeldTexture& held = Held()[texture.id];
        held.label = label;
        held.format = levels.format;
        held.width = texture.width;
        held.height = texture.height;
        held.bytes = bytes;

        LogService::Log("[TextureLoader] Loaded " + label + " (" + std::to_string(texture.width) + "x" +
                        std::to_string(texture.height) + ", " + levels.format + ")");
        return true;
    }

    static bool UploadInto(const std::string& path, const std::vector<unsigned char>* encoded, Texture& texture)
    {
        int width = 0;
        int height = 0;
        unsigned char* pixels = DecodeFlipped(path, encoded, width, height);
        if (pixels == nullptr)
        {
            LogService::Error("[TextureLoader] Failed to load: " + path);
            texture.width = 0;
            texture.height = 0;
            return false;
        }

        UploadRgba(pixels, width, height, path, texture);
        stbi_image_free(pixels);
        return true;
    }

    bool UploadPixels(const Pixels& pixels, const std::string& label, Texture& texture)
    {
        if (pixels.width <= 0 || pixels.height <= 0 ||
            pixels.rgba.size() != static_cast<size_t>(pixels.width) * static_cast<size_t>(pixels.height) * 4)
        {
            LogService::Error("[TextureLoader] No pixels to upload for " + label);
            return false;
        }
        size_t skipped = LevelsAbove(pixels.width, pixels.height);
        if (skipped == 0)
        {
            UploadRgba(pixels.rgba.data(), pixels.width, pixels.height, label, texture);
            return true;
        }
        // Halved on the CPU, each texel the mean of the four under it, as a
        // mip level is made, until it fits.
        std::vector<unsigned char> halved = pixels.rgba;
        int width = pixels.width;
        int height = pixels.height;
        for (size_t level = 0; level < skipped; level++)
        {
            int halfWidth = std::max(width / 2, 1);
            int halfHeight = std::max(height / 2, 1);
            std::vector<unsigned char> next(static_cast<size_t>(halfWidth) * static_cast<size_t>(halfHeight) * 4);
            for (int row = 0; row < halfHeight; row++)
            {
                for (int column = 0; column < halfWidth; column++)
                {
                    for (int channel = 0; channel < 4; channel++)
                    {
                        int sum = 0;
                        for (int corner = 0; corner < 4; corner++)
                        {
                            int sourceColumn = std::min(column * 2 + (corner & 1), width - 1);
                            int sourceRow = std::min(row * 2 + (corner >> 1), height - 1);
                            sum += halved[(static_cast<size_t>(sourceRow) * static_cast<size_t>(width) +
                                           static_cast<size_t>(sourceColumn)) * 4 + static_cast<size_t>(channel)];
                        }
                        next[(static_cast<size_t>(row) * static_cast<size_t>(halfWidth) + static_cast<size_t>(column)) *
                                 4 + static_cast<size_t>(channel)] = static_cast<unsigned char>((sum + 2) / 4);
                    }
                }
            }
            halved.swap(next);
            width = halfWidth;
            height = halfHeight;
        }
        UploadRgba(halved.data(), width, height, label, texture);
        return true;
    }

    void SetLargestSide(int texels)
    {
        g_largestSide = std::max(texels, 0);
    }

    int LargestSide()
    {
        return g_largestSide;
    }

    bool LoadInto(const std::string& path, Texture& texture)
    {
        return UploadInto(path, nullptr, texture);
    }

    bool LoadIntoFromMemory(const std::vector<unsigned char>& encoded, const std::string& label, Texture& texture)
    {
        return UploadInto(label, &encoded, texture);
    }

    bool DecodeQuietly(const std::string& path, const std::vector<unsigned char>* encoded, Pixels& outPixels,
                       std::string& outWhy)
    {
        int width = 0;
        int height = 0;
        unsigned char* pixels = DecodeFlipped(path, encoded, width, height);
        if (pixels == nullptr)
        {
            const char* reason = stbi_failure_reason();
            outWhy = (reason != nullptr) ? reason : "unknown";
            return false;
        }

        outPixels.width = width;
        outPixels.height = height;
        outPixels.rgba.assign(pixels, pixels + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
        stbi_image_free(pixels);
        return true;
    }

    static bool DecodeInto(const std::string& path, const std::vector<unsigned char>* encoded, Pixels& outPixels)
    {
        std::string why;
        if (!DecodeQuietly(path, encoded, outPixels, why))
        {
            LogService::Error("[TextureLoader] Failed to decode: " + path + " (" + why + ")");
            return false;
        }
        return true;
    }

    bool Decode(const std::string& path, Pixels& outPixels)
    {
        return DecodeInto(path, nullptr, outPixels);
    }

    bool DecodeFromMemory(const std::vector<unsigned char>& encoded, const std::string& label, Pixels& outPixels)
    {
        return DecodeInto(label, &encoded, outPixels);
    }

    void Release(Texture& texture)
    {
        if (texture.id != 0)
        {
            Held().erase(texture.id);
            glDeleteTextures(1, &texture.id);
            texture.id = 0;
        }
        texture.width = 0;
        texture.height = 0;
    }
}
