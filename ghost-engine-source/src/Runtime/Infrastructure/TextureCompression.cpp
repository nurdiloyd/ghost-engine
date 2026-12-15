#include "Infrastructure/TextureCompression.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <utility>

// This file is optimised in every build: a 2048-square texture is 349,525
// blocks with its mip chain, and a project of hundreds of them is encoded
// while its first scene loads. The other compilers take -O2 for it from the
// list in ghost-engine-source/CMakeLists.txt; under cl.exe a Debug tree's
// /RTC1 forbids /O2, so the run-time checks are turned off for the functions
// between these lines and the pair at the foot of the file, stb_dxt's
// among them, and then they are optimised (as HeightfieldFine.cpp is, E58).
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma runtime_checks("", off)
#pragma optimize("gt", on)
#endif

// The runtime's own stb_dxt (sands-engine.md E65), static to this file as
// TextureLoader.cpp's stb_image is to that one, from the header the build
// fetches at a pinned commit (the top CMakeLists).
#define STB_DXT_STATIC
#define STB_DXT_IMPLEMENTATION
#include <stb_dxt.h>

namespace
{
    constexpr int kBlockSide = 4;
    constexpr int kBytesPerTexel = 4;
    constexpr size_t kBc1BlockBytes = 8;
    constexpr size_t kBc3BlockBytes = 16;

    // sRGB's encoding to linear light and back, a byte at a time.
    const float* LinearOfByte()
    {
        static float table[256] = {};
        static bool isMade = false;
        if (!isMade)
        {
            for (int value = 0; value < 256; value++)
            {
                float encoded = static_cast<float>(value) / 255.0f;
                table[value] = (encoded <= 0.04045f) ? encoded / 12.92f
                                                     : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
            }
            isMade = true;
        }
        return table;
    }

    unsigned char ByteOfLinear(float linear)
    {
        linear = std::clamp(linear, 0.0f, 1.0f);
        float encoded = (linear <= 0.0031308f) ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        return static_cast<unsigned char>(std::lround(encoded * 255.0f));
    }

    // The next level down: each texel the rounded mean of the two by two above
    // it, a side of one texel kept at one (its row or column counted twice);
    // a colour's red, green and blue averaged in linear light, so a fine
    // pattern of light and dark keeps its brightness as it shrinks, and its
    // alpha and every other kind's channels as numbers.
    void HalveLevel(const std::vector<unsigned char>& above, int aboveWidth, int aboveHeight,
                    std::vector<unsigned char>& below, int belowWidth, int belowHeight, bool isColour)
    {
        const float* linearOf = LinearOfByte();
        below.resize(static_cast<size_t>(belowWidth) * static_cast<size_t>(belowHeight) * kBytesPerTexel);
        const unsigned char* source = above.data();
        unsigned char* target = below.data();
        for (int row = 0; row < belowHeight; row++)
        {
            int topRow = std::min(row * 2, aboveHeight - 1);
            int bottomRow = std::min(row * 2 + 1, aboveHeight - 1);
            const unsigned char* top = source + static_cast<size_t>(topRow) * aboveWidth * kBytesPerTexel;
            const unsigned char* bottom = source + static_cast<size_t>(bottomRow) * aboveWidth * kBytesPerTexel;
            for (int column = 0; column < belowWidth; column++)
            {
                int left = std::min(column * 2, aboveWidth - 1) * kBytesPerTexel;
                int right = std::min(column * 2 + 1, aboveWidth - 1) * kBytesPerTexel;
                unsigned char* out = target + (static_cast<size_t>(row) * belowWidth + column) * kBytesPerTexel;
                for (int channel = 0; channel < kBytesPerTexel; channel++)
                {
                    if (isColour && channel < 3)
                    {
                        float mean = 0.25f * (linearOf[top[left + channel]] + linearOf[top[right + channel]] +
                                              linearOf[bottom[left + channel]] + linearOf[bottom[right + channel]]);
                        out[channel] = ByteOfLinear(mean);
                        continue;
                    }
                    int sum = top[left + channel] + top[right + channel] + bottom[left + channel] +
                              bottom[right + channel];
                    out[channel] = static_cast<unsigned char>((sum + 2) / 4);
                }
            }
        }
    }

    // What a level's blocks are encoded as.
    enum class BlockFormat
    {
        Bc1,
        Bc3,
        Bc5,
        Bc7
    };

    // Whether the driver takes BC7 (BPTC), as IsAvailable read it on the
    // main thread for the workers that encode.
    std::atomic<bool> g_hasBptc{false};

    // BC7 (graphics-quality.md M5), its mode 6 alone and of the engine's own:
    // one line through colour and alpha a block, its two ends seven bits a
    // channel and a bit each shared by their four channels, sixteen steps
    // along it a texel. Where BC1's four steps of a 5:6:5 line band a smooth
    // ramp and its alpha is BC3's eight, it keeps both, at BC3's size.
    const int kBc7Weights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

    struct Bc7Ends
    {
        int ends[2][4] = {};
        int pBits[2] = {};
    };

    // An end of floats to seven bits a channel and its shared bit, the bit
    // that leaves the least error.
    void QuantizeEnd(const float* end, int* outEnd, int& outPBit)
    {
        float best = 1e30f;
        for (int pBit = 0; pBit < 2; pBit++)
        {
            float error = 0.0f;
            int quantized[4];
            for (int channel = 0; channel < 4; channel++)
            {
                int value = static_cast<int>(std::lround((end[channel] - static_cast<float>(pBit)) * 0.5f));
                quantized[channel] = std::clamp(value, 0, 127);
                float made = static_cast<float>(quantized[channel] * 2 + pBit) - end[channel];
                error += made * made;
            }
            if (error < best)
            {
                best = error;
                outPBit = pBit;
                for (int channel = 0; channel < 4; channel++)
                {
                    outEnd[channel] = quantized[channel];
                }
            }
        }
    }

    // Each texel's step along the quantized line, and the block's squared
    // error so.
    float AssignBc7(const unsigned char* texels, const Bc7Ends& ends, int* outIndices)
    {
        int palette[16][4];
        for (int channel = 0; channel < 4; channel++)
        {
            int first = ends.ends[0][channel] * 2 + ends.pBits[0];
            int second = ends.ends[1][channel] * 2 + ends.pBits[1];
            for (int step = 0; step < 16; step++)
            {
                palette[step][channel] = ((64 - kBc7Weights[step]) * first + kBc7Weights[step] * second + 32) >> 6;
            }
        }
        float total = 0.0f;
        for (int texel = 0; texel < 16; texel++)
        {
            int bestStep = 0;
            int bestError = 1 << 30;
            for (int step = 0; step < 16; step++)
            {
                int error = 0;
                for (int channel = 0; channel < 4; channel++)
                {
                    int difference = palette[step][channel] - texels[texel * 4 + channel];
                    error += difference * difference;
                }
                if (error < bestError)
                {
                    bestError = error;
                    bestStep = step;
                }
            }
            outIndices[texel] = bestStep;
            total += static_cast<float>(bestError);
        }
        return total;
    }

    void EncodeBc7Block(const unsigned char* texels, unsigned char* out)
    {
        // The texels' mean and the line through them they spread most along
        // (the covariance's first axis, by a few steps of the power method).
        float mean[4] = {};
        for (int texel = 0; texel < 16; texel++)
        {
            for (int channel = 0; channel < 4; channel++)
            {
                mean[channel] += static_cast<float>(texels[texel * 4 + channel]) / 16.0f;
            }
        }
        float covariance[4][4] = {};
        for (int texel = 0; texel < 16; texel++)
        {
            float centred[4];
            for (int channel = 0; channel < 4; channel++)
            {
                centred[channel] = static_cast<float>(texels[texel * 4 + channel]) - mean[channel];
            }
            for (int row = 0; row < 4; row++)
            {
                for (int column = 0; column < 4; column++)
                {
                    covariance[row][column] += centred[row] * centred[column];
                }
            }
        }
        float axis[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        for (int iteration = 0; iteration < 8; iteration++)
        {
            float next[4] = {};
            for (int row = 0; row < 4; row++)
            {
                for (int column = 0; column < 4; column++)
                {
                    next[row] += covariance[row][column] * axis[column];
                }
            }
            float length = std::sqrt(next[0] * next[0] + next[1] * next[1] + next[2] * next[2] + next[3] * next[3]);
            if (length < 1e-6f)
            {
                break;
            }
            for (int channel = 0; channel < 4; channel++)
            {
                axis[channel] = next[channel] / length;
            }
        }
        float lowest = 1e30f;
        float highest = -1e30f;
        for (int texel = 0; texel < 16; texel++)
        {
            float along = 0.0f;
            for (int channel = 0; channel < 4; channel++)
            {
                along += (static_cast<float>(texels[texel * 4 + channel]) - mean[channel]) * axis[channel];
            }
            lowest = std::min(lowest, along);
            highest = std::max(highest, along);
        }
        float ends[2][4];
        for (int channel = 0; channel < 4; channel++)
        {
            ends[0][channel] = std::clamp(mean[channel] + axis[channel] * lowest, 0.0f, 255.0f);
            ends[1][channel] = std::clamp(mean[channel] + axis[channel] * highest, 0.0f, 255.0f);
        }

        // Quantized, each texel's step found, then the ends that fit those
        // steps best by least squares, twice; the best of the rounds kept.
        Bc7Ends best;
        int bestIndices[16] = {};
        float bestError = 1e30f;
        for (int round = 0; round < 3; round++)
        {
            Bc7Ends candidate;
            QuantizeEnd(ends[0], candidate.ends[0], candidate.pBits[0]);
            QuantizeEnd(ends[1], candidate.ends[1], candidate.pBits[1]);
            int indices[16];
            float error = AssignBc7(texels, candidate, indices);
            if (error < bestError)
            {
                bestError = error;
                best = candidate;
                std::memcpy(bestIndices, indices, sizeof(indices));
            }
            if (error <= 0.0f)
            {
                break;
            }
            float aa = 0.0f;
            float ab = 0.0f;
            float bb = 0.0f;
            float ac[4] = {};
            float bc[4] = {};
            for (int texel = 0; texel < 16; texel++)
            {
                float weight = static_cast<float>(kBc7Weights[indices[texel]]) / 64.0f;
                float other = 1.0f - weight;
                aa += other * other;
                ab += other * weight;
                bb += weight * weight;
                for (int channel = 0; channel < 4; channel++)
                {
                    float value = static_cast<float>(texels[texel * 4 + channel]);
                    ac[channel] += other * value;
                    bc[channel] += weight * value;
                }
            }
            float determinant = aa * bb - ab * ab;
            if (std::abs(determinant) < 1e-6f)
            {
                break;
            }
            for (int channel = 0; channel < 4; channel++)
            {
                ends[0][channel] = std::clamp((bb * ac[channel] - ab * bc[channel]) / determinant, 0.0f, 255.0f);
                ends[1][channel] = std::clamp((aa * bc[channel] - ab * ac[channel]) / determinant, 0.0f, 255.0f);
            }
        }

        // The first texel's step has its top bit implied 0: past half, the
        // ends swap and every step turns round.
        if (bestIndices[0] >= 8)
        {
            Bc7Ends swapped;
            for (int channel = 0; channel < 4; channel++)
            {
                swapped.ends[0][channel] = best.ends[1][channel];
                swapped.ends[1][channel] = best.ends[0][channel];
            }
            swapped.pBits[0] = best.pBits[1];
            swapped.pBits[1] = best.pBits[0];
            best = swapped;
            for (int texel = 0; texel < 16; texel++)
            {
                bestIndices[texel] = 15 - bestIndices[texel];
            }
        }

        // Mode 6's bits, the first lowest: the mode (six 0s and a 1), red's
        // two ends, green's, blue's, alpha's, the two shared bits, then the
        // steps, the first one of three bits.
        std::memset(out, 0, 16);
        int position = 0;
        auto put = [&](unsigned value, int count)
        {
            for (int bit = 0; bit < count; bit++)
            {
                if ((value >> bit) & 1u)
                {
                    out[position >> 3] = static_cast<unsigned char>(out[position >> 3] | (1u << (position & 7)));
                }
                position++;
            }
        };
        put(1u << 6, 7);
        for (int channel = 0; channel < 4; channel++)
        {
            put(static_cast<unsigned>(best.ends[0][channel]), 7);
            put(static_cast<unsigned>(best.ends[1][channel]), 7);
        }
        put(static_cast<unsigned>(best.pBits[0]), 1);
        put(static_cast<unsigned>(best.pBits[1]), 1);
        put(static_cast<unsigned>(bestIndices[0]), 3);
        for (int texel = 1; texel < 16; texel++)
        {
            put(static_cast<unsigned>(bestIndices[texel]), 4);
        }
    }

    // A BC1 block's squared error against its texels' red, green and blue,
    // as a GPU decodes it.
    int Bc1BlockError(const unsigned char* texels, const unsigned char* block)
    {
        int colors[4][3];
        int packed[2] = {block[0] | (block[1] << 8), block[2] | (block[3] << 8)};
        for (int end = 0; end < 2; end++)
        {
            int red = (packed[end] >> 11) & 31;
            int green = (packed[end] >> 5) & 63;
            int blue = packed[end] & 31;
            colors[end][0] = (red << 3) | (red >> 2);
            colors[end][1] = (green << 2) | (green >> 4);
            colors[end][2] = (blue << 3) | (blue >> 2);
        }
        for (int channel = 0; channel < 3; channel++)
        {
            if (packed[0] > packed[1])
            {
                colors[2][channel] = (2 * colors[0][channel] + colors[1][channel]) / 3;
                colors[3][channel] = (colors[0][channel] + 2 * colors[1][channel]) / 3;
            }
            else
            {
                colors[2][channel] = (colors[0][channel] + colors[1][channel]) / 2;
                colors[3][channel] = 0;
            }
        }
        unsigned indices = static_cast<unsigned>(block[4]) | (static_cast<unsigned>(block[5]) << 8) |
                           (static_cast<unsigned>(block[6]) << 16) | (static_cast<unsigned>(block[7]) << 24);
        int error = 0;
        for (int texel = 0; texel < 16; texel++)
        {
            int index = static_cast<int>((indices >> (texel * 2)) & 3u);
            for (int channel = 0; channel < 3; channel++)
            {
                int difference = colors[index][channel] - texels[texel * 4 + channel];
                error += difference * difference;
            }
        }
        return error;
    }

    // A level's blocks, row by row from its first row, each four by four
    // texels; past a side that is not a multiple of four the last texel is
    // repeated, which a block of a level that small samples no further. BC5
    // takes each texel's channel `firstChannel` and the one after it as its
    // two.
    void EncodeLevel(const unsigned char* texels, int width, int height, BlockFormat format, int firstChannel,
                     std::vector<unsigned char>& blocks)
    {
        int blocksAcross = (width + kBlockSide - 1) / kBlockSide;
        int blocksDown = (height + kBlockSide - 1) / kBlockSide;
        size_t blockBytes = (format == BlockFormat::Bc1) ? kBc1BlockBytes : kBc3BlockBytes;
        // BC7's sixteen bytes as BC3's.
        blocks.resize(static_cast<size_t>(blocksAcross) * static_cast<size_t>(blocksDown) * blockBytes);
        unsigned char block[kBlockSide * kBlockSide * kBytesPerTexel];
        unsigned char twoChannels[kBlockSide * kBlockSide * 2];
        unsigned char* out = blocks.data();
        for (int blockRow = 0; blockRow < blocksDown; blockRow++)
        {
            for (int blockColumn = 0; blockColumn < blocksAcross; blockColumn++)
            {
                for (int y = 0; y < kBlockSide; y++)
                {
                    int row = std::min(blockRow * kBlockSide + y, height - 1);
                    for (int x = 0; x < kBlockSide; x++)
                    {
                        int column = std::min(blockColumn * kBlockSide + x, width - 1);
                        std::memcpy(block + (y * kBlockSide + x) * kBytesPerTexel,
                                    texels + (static_cast<size_t>(row) * width + column) * kBytesPerTexel,
                                    kBytesPerTexel);
                    }
                }
                if (format == BlockFormat::Bc7)
                {
                    EncodeBc7Block(block, out);
                }
                else if (format == BlockFormat::Bc5)
                {
                    for (int texel = 0; texel < kBlockSide * kBlockSide; texel++)
                    {
                        twoChannels[texel * 2] = block[texel * kBytesPerTexel + firstChannel];
                        twoChannels[texel * 2 + 1] = block[texel * kBytesPerTexel + firstChannel + 1];
                    }
                    stb_compress_bc5_block(out, twoChannels);
                }
                else
                {
                    stb_compress_dxt_block(out, block, (format == BlockFormat::Bc3) ? 1 : 0, STB_DXT_HIGHQUAL);
                }
                out += blockBytes;
            }
        }
    }

    // Raised whenever what Compress writes for the same image changes (its
    // filter, its encoder, its formats or swizzles), so the levels kept from
    // before are never read again.
    // 2: a colour map's levels averaged in linear light (graphics-quality.md
    // M5), and the Data kind. 3: BC7 where BC1 shows, and for alpha. 4: an
    // export's bake told whether its player takes BC7 (sands-engine.md E118
    // a), where it encoded BC1 unless something had been drawn first, and
    // kept that in the editor's folder too: nothing kept by 3 is read again.
    constexpr std::uint32_t kEncoderVersion = 4;
    constexpr std::uint32_t kKeptMagic = 0x43544547; // "GETC"
    constexpr std::uint32_t kKeptFormatVersion = 1;
    // A key stub (E118 b): its mark, its version, a word kept at zero, the
    // image's hash and its byte count, 32 bytes in all.
    constexpr unsigned char kStubMark[8] = {'G', 'H', 'O', 'S', 'T', 'K', 'E', 'Y'};
    constexpr std::uint32_t kStubVersion = 1;
    constexpr std::size_t kStubBytes = 32;
    constexpr std::uint64_t kHashOffset = 1469598103934665603ULL;
    constexpr std::uint64_t kHashPrime = 1099511628211ULL;

    std::uint64_t HashBytes(const unsigned char* bytes, size_t count, std::uint64_t hash)
    {
        for (size_t index = 0; index < count; index++)
        {
            hash ^= bytes[index];
            hash *= kHashPrime;
        }
        return hash;
    }

    // A level's bytes as its format makes them, for a kept file's check.
    size_t LevelBytes(GLenum internalFormat, int width, int height)
    {
        size_t blockBytes = (internalFormat == GL_COMPRESSED_RGB_S3TC_DXT1_EXT) ? kBc1BlockBytes : kBc3BlockBytes;
        return static_cast<size_t>((width + kBlockSide - 1) / kBlockSide) *
               static_cast<size_t>((height + kBlockSide - 1) / kBlockSide) * blockBytes;
    }

    // How much error a texel of the image may take from BC1 before it is
    // encoded BC7: its colour's root mean square, in levels of 255, over the
    // whole first level.
    constexpr float kBc7FromError = 3.0f;

    bool Bc1Shows(const TextureLoader::Pixels& pixels)
    {
        const int width = pixels.width;
        const int height = pixels.height;
        unsigned char block[kBlockSide * kBlockSide * kBytesPerTexel];
        unsigned char encoded[kBc1BlockBytes];
        double error = 0.0;
        double texels = 0.0;
        for (int blockRow = 0; blockRow * kBlockSide < height; blockRow++)
        {
            for (int blockColumn = 0; blockColumn * kBlockSide < width; blockColumn++)
            {
                for (int y = 0; y < kBlockSide; y++)
                {
                    int row = std::min(blockRow * kBlockSide + y, height - 1);
                    for (int x = 0; x < kBlockSide; x++)
                    {
                        int column = std::min(blockColumn * kBlockSide + x, width - 1);
                        std::memcpy(block + (y * kBlockSide + x) * kBytesPerTexel,
                                    pixels.rgba.data() + (static_cast<size_t>(row) * width + column) * kBytesPerTexel,
                                    kBytesPerTexel);
                    }
                }
                stb_compress_dxt_block(encoded, block, 0, STB_DXT_HIGHQUAL);
                error += static_cast<double>(Bc1BlockError(block, encoded));
                texels += 16.0;
            }
        }
        return std::sqrt(error / std::max(texels * 3.0, 1.0)) > kBc7FromError;
    }

    bool HasAlpha(const std::vector<unsigned char>& rgba)
    {
        for (size_t index = 3; index < rgba.size(); index += kBytesPerTexel)
        {
            if (rgba[index] != 255)
            {
                return true;
            }
        }
        return false;
    }
}

namespace TextureCompression
{
    bool Compress(const TextureLoader::Pixels& pixels, TextureLoader::CompressionKind kind,
                  TextureLoader::CompressedLevels& outLevels)
    {
        return Compress(pixels, kind, g_hasBptc.load(), outLevels);
    }

    bool Compress(const TextureLoader::Pixels& pixels, TextureLoader::CompressionKind kind, bool takesBc7,
                  TextureLoader::CompressedLevels& outLevels)
    {
        if (kind == TextureLoader::CompressionKind::None || pixels.width <= 0 || pixels.height <= 0 ||
            pixels.rgba.size() != static_cast<size_t>(pixels.width) * static_cast<size_t>(pixels.height) * 4)
        {
            return false;
        }
        BlockFormat format = BlockFormat::Bc5;
        int firstChannel = 0;
        if (kind == TextureLoader::CompressionKind::RoughnessMetal)
        {
            outLevels.internalFormat = GL_COMPRESSED_RG_RGTC2;
            outLevels.format = "BC5";
            firstChannel = 1;
            // Its red and green read where the material reads roughness and
            // metalness; red and alpha one, as a map with none of them.
            outLevels.swizzle[0] = GL_ONE;
            outLevels.swizzle[1] = GL_RED;
            outLevels.swizzle[2] = GL_GREEN;
            outLevels.swizzle[3] = GL_ONE;
        }
        else if (kind == TextureLoader::CompressionKind::Normal)
        {
            outLevels.internalFormat = GL_COMPRESSED_RG_RGTC2;
            outLevels.format = "BC5";
            // Its X and Y where they were; the object program rebuilds Z from
            // them, as it does for a normal map of three channels.
            outLevels.swizzle[2] = GL_ZERO;
            outLevels.swizzle[3] = GL_ONE;
        }
        else
        {
            bool hasAlpha = HasAlpha(pixels.rgba);
            format = hasAlpha ? BlockFormat::Bc3 : BlockFormat::Bc1;
            outLevels.internalFormat = hasAlpha ? GL_COMPRESSED_RGBA_S3TC_DXT5_EXT : GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
            outLevels.format = hasAlpha ? "BC3" : "BC1";
            // BC7 (graphics-quality.md M5) where the driver takes it: for an
            // image with alpha, at BC3's size; for one without, where BC1
            // shows, its error over the image past kBc7FromError a texel.
            if (takesBc7 && (hasAlpha || Bc1Shows(pixels)))
            {
                format = BlockFormat::Bc7;
                outLevels.internalFormat = GL_COMPRESSED_RGBA_BPTC_UNORM_ARB;
                outLevels.format = "BC7";
            }
        }
        outLevels.width = pixels.width;
        outLevels.height = pixels.height;
        outLevels.levels.clear();

        int width = pixels.width;
        int height = pixels.height;
        std::vector<unsigned char> level;
        std::vector<unsigned char> next;
        const std::vector<unsigned char>* current = &pixels.rgba;
        while (true)
        {
            outLevels.levels.emplace_back();
            EncodeLevel(current->data(), width, height, format, firstChannel, outLevels.levels.back());
            if (width == 1 && height == 1)
            {
                break;
            }
            int nextWidth = std::max(width / 2, 1);
            int nextHeight = std::max(height / 2, 1);
            HalveLevel(*current, width, height, next, nextWidth, nextHeight,
                       kind == TextureLoader::CompressionKind::Colour);
            level.swap(next);
            current = &level;
            width = nextWidth;
            height = nextHeight;
        }
        return true;
    }
}

// The compiler's own settings again, for whatever is compiled after this
// file's functions.
#if defined(_MSC_VER) && !defined(__clang__) && defined(__MSVC_RUNTIME_CHECKS)
#pragma optimize("", on)
#pragma runtime_checks("", restore)
#endif

namespace TextureCompression
{
    bool IsAvailable()
    {
        g_hasBptc.store(DriverTakesBc7());
        return GLAD_GL_EXT_texture_compression_s3tc != 0;
    }

    bool DriverTakesBc7()
    {
        return GLAD_GL_ARB_texture_compression_bptc != 0;
    }

    bool IsKeyStub(const std::vector<unsigned char>& bytes)
    {
        std::uint32_t version = 0;
        if (bytes.size() != kStubBytes || std::memcmp(bytes.data(), kStubMark, sizeof(kStubMark)) != 0)
        {
            return false;
        }
        std::memcpy(&version, bytes.data() + 8, 4);
        return version == kStubVersion;
    }

    std::vector<unsigned char> KeyStubOf(const std::vector<unsigned char>& encodedImage)
    {
        std::vector<unsigned char> stub(kStubBytes, 0);
        const std::uint64_t hash = HashBytes(encodedImage.data(), encodedImage.size(), kHashOffset);
        const std::uint64_t size = encodedImage.size();
        std::memcpy(stub.data(), kStubMark, sizeof(kStubMark));
        std::memcpy(stub.data() + 8, &kStubVersion, 4);
        std::memcpy(stub.data() + 16, &hash, 8);
        std::memcpy(stub.data() + 24, &size, 8);
        return stub;
    }

    std::uint64_t KeyOf(const std::vector<unsigned char>& encodedImage, TextureLoader::CompressionKind kind)
    {
        std::uint64_t hash = 0;
        std::uint64_t size = 0;
        if (IsKeyStub(encodedImage))
        {
            std::memcpy(&hash, encodedImage.data() + 16, 8);
            std::memcpy(&size, encodedImage.data() + 24, 8);
        }
        else
        {
            hash = HashBytes(encodedImage.data(), encodedImage.size(), kHashOffset);
            size = encodedImage.size();
        }
        unsigned char tail[16];
        std::uint32_t kindNumber = static_cast<std::uint32_t>(kind);
        std::memcpy(tail, &size, 8);
        std::memcpy(tail + 8, &kindNumber, 4);
        std::memcpy(tail + 12, &kEncoderVersion, 4);
        return HashBytes(tail, sizeof(tail), hash);
    }

    static std::filesystem::path KeptPath(const std::string& directory, std::uint64_t key)
    {
        char name[32];
        std::snprintf(name, sizeof(name), "%016llx.levels", static_cast<unsigned long long>(key));
        return std::filesystem::path(directory) / name;
    }

    template <typename Value>
    static bool ReadValue(std::ifstream& in, Value& value)
    {
        in.read(reinterpret_cast<char*>(&value), sizeof(Value));
        return static_cast<bool>(in);
    }

    template <typename Value>
    static void WriteValue(std::ofstream& out, const Value& value)
    {
        out.write(reinterpret_cast<const char*>(&value), sizeof(Value));
    }

    namespace
    {
        std::string g_shippedDirectory;
    }

    void SetShippedDirectory(const std::string& directory)
    {
        g_shippedDirectory = directory;
    }

    const std::string& ShippedDirectory()
    {
        return g_shippedDirectory;
    }

    bool HasKept(const std::string& directory, std::uint64_t key)
    {
        if (directory.empty())
        {
            return false;
        }
        std::error_code error;
        return std::filesystem::is_regular_file(KeptPath(directory, key), error);
    }

    bool ReadKept(const std::string& directory, std::uint64_t key, TextureLoader::CompressedLevels& outLevels)
    {
        if (directory.empty())
        {
            return false;
        }
        std::ifstream in(KeptPath(directory, key), std::ios::binary);
        if (!in.is_open())
        {
            return false;
        }
        std::uint32_t magic = 0;
        std::uint32_t version = 0;
        std::uint32_t internalFormat = 0;
        std::uint32_t nameLength = 0;
        std::int32_t width = 0;
        std::int32_t height = 0;
        std::uint32_t levelCount = 0;
        std::int32_t swizzle[4] = {};
        if (!ReadValue(in, magic) || !ReadValue(in, version) || magic != kKeptMagic || version != kKeptFormatVersion ||
            !ReadValue(in, internalFormat) || !ReadValue(in, nameLength) || nameLength > 8)
        {
            return false;
        }
        std::string format(nameLength, '\0');
        in.read(format.data(), nameLength);
        if (!in || !ReadValue(in, width) || !ReadValue(in, height) || width <= 0 || height <= 0 ||
            width > 65536 || height > 65536)
        {
            return false;
        }
        for (std::int32_t& channel : swizzle)
        {
            if (!ReadValue(in, channel))
            {
                return false;
            }
        }
        if (!ReadValue(in, levelCount) || levelCount == 0 || levelCount > 32)
        {
            return false;
        }
        TextureLoader::CompressedLevels levels;
        levels.internalFormat = internalFormat;
        levels.format = format;
        levels.width = width;
        levels.height = height;
        for (int channel = 0; channel < 4; channel++)
        {
            levels.swizzle[channel] = swizzle[channel];
        }
        int levelWidth = width;
        int levelHeight = height;
        levels.levels.resize(levelCount);
        for (std::uint32_t level = 0; level < levelCount; level++)
        {
            std::uint64_t byteCount = 0;
            if (!ReadValue(in, byteCount) || byteCount != LevelBytes(internalFormat, levelWidth, levelHeight))
            {
                return false;
            }
            levels.levels[level].resize(static_cast<size_t>(byteCount));
            in.read(reinterpret_cast<char*>(levels.levels[level].data()), static_cast<std::streamsize>(byteCount));
            if (!in)
            {
                return false;
            }
            bool isLast = (levelWidth == 1 && levelHeight == 1);
            if (isLast != (level + 1 == levelCount))
            {
                return false;
            }
            levelWidth = std::max(levelWidth / 2, 1);
            levelHeight = std::max(levelHeight / 2, 1);
        }
        outLevels = std::move(levels);
        return true;
    }

    bool Keep(const std::string& directory, std::uint64_t key, const TextureLoader::CompressedLevels& levels)
    {
        if (directory.empty() || levels.levels.empty())
        {
            return false;
        }
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        std::filesystem::path finalPath = KeptPath(directory, key);
        // A name of this thread's own beside it, so two workers writing the
        // same key never write into one file.
        std::filesystem::path partPath = finalPath;
        partPath += "." + std::to_string(std::hash<std::thread::id>()(std::this_thread::get_id())) + ".part";
        {
            std::ofstream out(partPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open())
            {
                return false;
            }
            std::uint32_t nameLength = static_cast<std::uint32_t>(levels.format.size());
            WriteValue(out, kKeptMagic);
            WriteValue(out, kKeptFormatVersion);
            WriteValue(out, static_cast<std::uint32_t>(levels.internalFormat));
            WriteValue(out, nameLength);
            out.write(levels.format.data(), nameLength);
            WriteValue(out, static_cast<std::int32_t>(levels.width));
            WriteValue(out, static_cast<std::int32_t>(levels.height));
            for (int channel = 0; channel < 4; channel++)
            {
                WriteValue(out, static_cast<std::int32_t>(levels.swizzle[channel]));
            }
            WriteValue(out, static_cast<std::uint32_t>(levels.levels.size()));
            for (const std::vector<unsigned char>& level : levels.levels)
            {
                WriteValue(out, static_cast<std::uint64_t>(level.size()));
                out.write(reinterpret_cast<const char*>(level.data()), static_cast<std::streamsize>(level.size()));
            }
            if (!out)
            {
                out.close();
                std::filesystem::remove(partPath, error);
                return false;
            }
        }
        std::filesystem::rename(partPath, finalPath, error);
        if (error)
        {
            std::error_code removeError;
            std::filesystem::remove(partPath, removeError);
            return false;
        }
        return true;
    }
}
