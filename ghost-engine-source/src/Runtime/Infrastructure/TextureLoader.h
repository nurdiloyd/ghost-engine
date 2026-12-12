#pragma once
#include <glad/glad.h>

#include <string>
#include <vector>

// Loads image files into GL textures.
//
// The decoder is stb_image, compiled into TextureLoader.cpp and static to it
// (game-ui.md D8), from the one vendored copy of its header: vendored code is
// never edited or duplicated (CLAUDE.md "Conventions").
//
// MAIN THREAD ONLY: every call here touches GL, but for DecodeQuietly, which
// any thread may call (TextureDecoder's workers do).
namespace TextureLoader
{
    struct Texture
    {
        GLuint id = 0;
        int width = 0;
        int height = 0;

        bool IsValid() const { return id != 0; }
    };

    // Loads an RGBA texture from any path the process can open. A relative one
    // resolves against the bundle's Resources directory, because PlatformService
    // chdirs there at startup (as Constants explains); a project's own assets
    // live outside the bundle and are passed absolute.
    //
    // Rows are flipped on load, so UV (0,0) is the image's BOTTOM-left, which is
    // what GL sampling and every UV this engine generates expect. A failed load
    // is logged and returns an invalid Texture rather than throwing: a missing
    // decoration should not take the frame down.
    Texture Load(const std::string& path);

    // Loads into a texture that may already have an id, and KEEPS that id: the
    // pixels are replaced in place, so anything that copied the id — a renderer
    // told once at load — sees the new image instead of a deleted name. This is
    // what makes a texture reloadable while a game is running. False leaves the
    // texture as it was.
    bool LoadInto(const std::string& path, Texture& texture);

    // The same from an image file's bytes in memory — one a mesh file embeds
    // (photoreal.md M3b) — named `label` in the log.
    bool LoadIntoFromMemory(const std::vector<unsigned char>& encoded, const std::string& label, Texture& texture);

    void Release(Texture& texture);

    // An image's pixels on the CPU, RGBA8, rows flipped as Load flips them, so
    // row 0 is the image's bottom and a UV means the same texel to anything
    // that samples these as to GL (the path tracer's textures, path-tracing.md
    // M2).
    struct Pixels
    {
        int width = 0;
        int height = 0;
        std::vector<unsigned char> rgba;
    };

    // False, logged, when the file will not decode. Touches no GL.
    bool Decode(const std::string& path, Pixels& outPixels);
    bool DecodeFromMemory(const std::vector<unsigned char>& encoded, const std::string& label, Pixels& outPixels);

    // The same from a file (null `encoded`) or its bytes, logging nothing,
    // with stb_image's reason in `outWhy` when it fails: ANY THREAD. The
    // flip is the calling thread's own, so decodes on several threads at
    // once never meet.
    bool DecodeQuietly(const std::string& path, const std::vector<unsigned char>* encoded, Pixels& outPixels,
                       std::string& outWhy);

    // Decoded pixels into `texture`, as Load would have put the file they
    // came from (its id kept when it has one), logged as `label`. False, and
    // the texture as it was, for pixels that are not a whole image.
    bool UploadPixels(const Pixels& pixels, const std::string& label, Texture& texture);

    // How an image is block compressed as it loads (TextureCompression,
    // E65), by what a material reads of it: a colour map as BC1 or BC3; a
    // metal-roughness map's green (roughness) and blue (metalness) as BC5's
    // two channels, each its own, handed back to a shader as green and blue;
    // a normal map's red and green (its X and Y) as BC5's, the shader
    // rebuilding its Z; or not at all.
    enum class CompressionKind
    {
        None,
        Colour,
        RoughnessMetal,
        Normal,
        // Numbers in every channel, such as an occlusion map (often red of a
        // map whose green and blue are roughness and metalness): BC1 or BC3
        // as a colour, its levels averaged as numbers, not as light.
        Data
    };

    // A texture's whole mip chain block compressed (TextureCompression, E65):
    // each level's blocks, the image's own size first, down to one texel,
    // the GL format they are in, named as the counts below name it, and
    // which of its channels a shader reads as red, green, blue and alpha.
    struct CompressedLevels
    {
        GLenum internalFormat = 0;
        std::string format;
        int width = 0;
        int height = 0;
        std::vector<std::vector<unsigned char>> levels;
        GLint swizzle[4] = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
    };

    // Compressed levels into `texture`, as UploadPixels puts pixels (its id
    // kept when it has one, filtered and repeated as every texture here is),
    // with no mipmap generated: the levels are the chain. False, and the
    // texture as it was, for levels that are not a whole chain.
    bool UploadCompressed(const CompressedLevels& levels, const std::string& label, Texture& texture);

    // The longest side UploadPixels and UploadCompressed put a texture on the
    // GPU at (QualitySettings::textureLargestSide): a larger image is uploaded
    // from the mip level that fits, halved on the CPU for pixels, and the
    // levels above it are left out. 0, every texture whole. What is uploaded
    // already stays as it was; AssetService loads it again.
    void SetLargestSide(int texels);
    int LargestSide();

    // What the textures this loader holds take on the GPU (sands-engine.md
    // E65): each one counted from its upload to its Release, by the format it
    // was uploaded in, with every mip level's bytes, so a project's texture
    // memory is a number. A texture loaded again into its own id is counted
    // once, as it is now.
    struct HeldTexture
    {
        std::string label;
        std::string format;
        int width = 0;
        int height = 0;
        size_t bytes = 0;
    };

    struct FormatTotal
    {
        std::string format;
        size_t textures = 0;
        size_t bytes = 0;
    };

    // Every format held, the most bytes first.
    std::vector<FormatTotal> HeldByFormat();

    // The `count` textures that take the most bytes, the most first.
    std::vector<HeldTexture> LargestHeld(size_t count);
}
