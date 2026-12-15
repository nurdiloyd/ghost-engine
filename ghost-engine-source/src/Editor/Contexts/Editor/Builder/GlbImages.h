#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

// A binary glTF's embedded images given other bytes (sands-engine.md E118
// b): an export's models carry, in place of each image its texture-cache
// holds, that image's key stub (TextureCompression::KeyStubOf), and the
// file's binary chunk is laid out again without the image's own bytes.
namespace GlbImages
{
    // Rewrites the .glb at `path`: each image whose index in the file is in
    // `replacements` gets those bytes in place of its own, and every view of
    // the file's own buffer is laid out again in the order it had, each at a
    // multiple of four bytes. An image is given its replacement only when
    // its view lies in the file's own buffer and nothing but images given
    // the same bytes reads that view. Written beside and renamed into place.
    // `outReplaced` is how many images were given theirs: 0, and the file
    // untouched, when none could be. False, with why, when the file is not
    // a binary glTF this can read or it could not be written; the file is
    // then as it was.
    bool Replace(const std::filesystem::path& path, const std::map<int, std::vector<unsigned char>>& replacements,
                 int& outReplaced, std::string& outWhy);
}
