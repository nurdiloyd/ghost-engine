#pragma once
#include "Infrastructure/TextureLoader.h"
#include "Infrastructure/WorkerPool.h"

#include <memory>
#include <string>
#include <vector>

// Image files decoded off the main thread (a project's textures, which
// AssetService asks for as a scene first draws them).
//
// A Debug build's stb_image takes the better part of 60 ms a 2048 x 2048
// image, and a scene that names hundreds of them, all asked for by its first
// frame, held that frame for half a minute: the window drew nothing, moved
// nothing and closed nothing until every one was in. Here a WorkerPool
// decodes them, and the main thread takes the finished pixels a few a frame
// and uploads them (TextureLoader::UploadPixels), so every GL call stays the
// main thread's (CLAUDE.md "Threading contract"). The workers never log (a
// failure's reason comes back with the result) and never call GL; at most
// eight decoded images (16 MB each at 2048 x 2048, a quarter or an eighth of
// that compressed) wait to be uploaded.
struct TextureJob
{
    // Who asked, so a result asked for by a request since cancelled is told
    // from the one that replaced it.
    unsigned long long ticket = 0;
    // The name it is asked for by, handed back with its result.
    std::string label;
    // A file to read, or, when empty, the image file's bytes in `encoded`
    // (one a mesh file embeds), shared with AssetService rather than copied:
    // a scene's first frame asks for hundreds of them, and copying their
    // bytes held that frame for tens of milliseconds (editor-performance.md
    // M4 (4)).
    std::string path;
    std::shared_ptr<const std::vector<unsigned char>> encoded;
    // Its mip chain made and block compressed here too, as what a material
    // reads of it asks (TextureCompression, sands-engine.md E65), so the main
    // thread uploads the levels as they are; None, its pixels as decoded.
    TextureLoader::CompressionKind compression = TextureLoader::CompressionKind::None;
    // Where its encoded levels are kept (Constants::TextureCacheDir, E65d):
    // read from there instead of decoding and encoding when they are, and
    // written there when they were encoded here. Empty, neither.
    std::string keptDirectory;
};

struct TextureResult
{
    unsigned long long ticket = 0;
    std::string label;
    bool isDecoded = false;
    // Why not, when it did not decode: stb_image's reason.
    std::string why;
    // The pixels, or, where the job asked for it and the compression took,
    // the compressed levels in their place (the pixels then left empty).
    TextureLoader::Pixels pixels;
    bool isCompressed = false;
    TextureLoader::CompressedLevels compressed;
    // What the compression took of its worker's time, and whether its levels
    // were read as they were kept (E65d) instead.
    double compressMilliseconds = 0.0;
    bool wasKept = false;
};

class TextureDecoder : public WorkerPool<TextureJob, TextureResult>
{
public:
    TextureDecoder();
};
