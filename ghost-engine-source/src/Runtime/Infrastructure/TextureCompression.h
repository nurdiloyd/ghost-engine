#pragma once
#include "Infrastructure/TextureLoader.h"

#include <cstdint>
#include <string>
#include <vector>

// A texture's mip chain made and block compressed on the CPU (sands-engine.md
// E65), so that it is kept on the GPU at an eighth (BC1) or a quarter (BC3) of
// RGBA8's bytes and sampled as it is: a project's textures took 6.4 GB of a
// GPU's memory as RGBA8, more than a card of 8 GB can hold beside the rest.
// The encoder is stb_dxt, compiled into TextureCompression.cpp and static to
// it.
//
// Compress touches no GL and may run on any thread (TextureDecoder's workers
// do); IsAvailable reads what the driver said it takes, on the main thread.
namespace TextureCompression
{
    // Whether the driver takes S3TC's BC1 and BC3 (EXT_texture_compression_s3tc,
    // which every GPU since DirectX 10 has, on Windows and in the Mac's GL);
    // RGTC's BC5 is GL 3.0's own, so every GL this runs on has it.
    bool IsAvailable();

    // Whether this process's driver takes BC7 (ARB_texture_compression_bptc,
    // GL 4.2's own), as it said when GL was loaded: what IsAvailable notes
    // for Compress, read without waiting for a texture to be asked for
    // (sands-engine.md E118 a). ANY THREAD once GL is loaded.
    bool DriverTakesBc7();

    // Decoded pixels into their whole mip chain, each level the mean of two by
    // two texels of the one above as glGenerateMipmap makes it, encoded as
    // `kind` says: a colour map BC1 where every texel's alpha is 255 and BC3
    // where any is not; a metal-roughness map's green and blue as BC5's red
    // and green, swizzled back to green and blue, its red and alpha read as
    // one; a normal map's red and green as BC5's, its blue read as zero for
    // a shader to rebuild. A colour map is BC7 instead where the driver takes
    // it (as IsAvailable noted) and BC1 shows, or it has alpha. False for
    // pixels that are not a whole image, or a kind of None.
    bool Compress(const TextureLoader::Pixels& pixels, TextureLoader::CompressionKind kind,
                  TextureLoader::CompressedLevels& outLevels);

    // The same, BC7 where `takesBc7` lets it, for levels encoded for another
    // driver than this process's: an export's, for its player (E118 a).
    bool Compress(const TextureLoader::Pixels& pixels, TextureLoader::CompressionKind kind, bool takesBc7,
                  TextureLoader::CompressedLevels& outLevels);

    // What an image file's bytes encode to as `kind` (E65d): a hash of the
    // bytes, the kind and this encoder's version, so a changed image, a
    // changed use or a changed encoder is another key. A key stub (below)
    // gives the key of the image it stands for. ANY THREAD.
    std::uint64_t KeyOf(const std::vector<unsigned char>& encodedImage, TextureLoader::CompressionKind kind);

    // What an exported model carries in place of an image whose levels its
    // export's texture-cache holds (sands-engine.md E118 b): 32 bytes, a
    // mark no image file begins with, then the hash of the image's bytes
    // and their count, which is all KeyOf reads of them. ANY THREAD.
    std::vector<unsigned char> KeyStubOf(const std::vector<unsigned char>& encodedImage);

    // Whether `bytes` are such a stub, and not an image to decode. ANY
    // THREAD.
    bool IsKeyStub(const std::vector<unsigned char>& bytes);

    // Where a player's application carries its project's images already
    // encoded (E87: `texture-cache` beside the bundled project, written by
    // the export), read before the folder they are kept in and never
    // written; empty in an editor and in an export made without them. Set
    // once as the player starts, before any image is asked for; read on ANY
    // THREAD after that.
    void SetShippedDirectory(const std::string& directory);
    const std::string& ShippedDirectory();

    // Whether `directory` keeps levels under `key`, without reading them.
    // ANY THREAD.
    bool HasKept(const std::string& directory, std::uint64_t key);

    // The levels kept under `key` in `directory`, false when there are none
    // there or they are not a whole chain of this version. ANY THREAD.
    bool ReadKept(const std::string& directory, std::uint64_t key, TextureLoader::CompressedLevels& outLevels);

    // The levels kept under `key` in `directory` (made if it is not there),
    // written beside and then renamed into place, so a reader never meets
    // half a file and two writers of the same key leave one whole. False,
    // and nothing left behind, when it cannot be written. ANY THREAD.
    bool Keep(const std::string& directory, std::uint64_t key, const TextureLoader::CompressedLevels& levels);
}
