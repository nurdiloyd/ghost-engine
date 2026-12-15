#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// An export's images, encoded before it leaves (sands-engine.md E87). A
// player block compresses a mesh's images the first time each is shown and
// keeps what it made (E65d), which on a project of some hundreds of images
// is a first start that writes gigabytes while its player waits. This does
// that work where the export is made: every image the project's mesh files
// embed, encoded as the game's loading would encode it (EmbeddedMapUses, so
// the keys are the same), a file each beside the bundled project
// (Constants::BundledTextureCacheDir), which the player reads before it
// encodes anything itself. An image this left out, or one whose encoder has
// changed since, is encoded by the player as before: nothing is lost by a
// miss but its time.
namespace TextureBake
{
    struct Report
    {
        int meshFiles = 0;
        // The images found, each counted once however many files hold it.
        int images = 0;
        // Of those: taken as the editor's own folder kept them, encoded
        // here, and not readable as an image at all.
        int taken = 0;
        int encoded = 0;
        int unreadable = 0;
        // Of the taken and the encoded, those whose levels are BC7.
        int bc7 = 0;
        // Where the images were left out of the models (E118 b): how many
        // were, the .glb files' bytes before and after, and each file that
        // could not be rewritten, with why.
        int leftOut = 0;
        std::uintmax_t modelBytesBefore = 0;
        std::uintmax_t modelBytesAfter = 0;
        std::vector<std::string> notRewritten;
        // What the folder written holds, in bytes.
        std::uintmax_t bytes = 0;
        bool wasCancelled = false;
    };

    // Encodes the images of every .glb and .gltf under `projectDirectory`
    // into `outDirectory`, on as many threads as the computer has but one,
    // a colour map BC7 where it shows BC1 and `takesBc7` says the player's
    // driver takes it (sands-engine.md E118 a). What `keptDirectory` (the
    // editor's Constants::TextureCacheDir) already holds of them is copied,
    // and what is encoded here is kept there too, so a second export of the
    // same images encodes nothing; but only where this editor's driver and
    // the player's agree on BC7, since the editor's folder holds what its
    // own driver takes. With `leavesImagesOut`, every .glb under
    // `projectDirectory` then carries, in place of each image
    // `outDirectory` holds, that image's key stub alone (E118 b): the
    // project there must be the export's copy. `isCancelled` is asked
    // between images; `onProgress` is told a share of 0 to 1 from any of
    // the threads. ANY THREAD but not the main one's GL: it decodes and
    // compresses on the CPU alone.
    Report Bake(const std::filesystem::path& projectDirectory, const std::filesystem::path& outDirectory,
                const std::string& keptDirectory, bool takesBc7, bool leavesImagesOut,
                const std::function<bool()>& isCancelled, const std::function<void(float)>& onProgress);
}
