#include "Infrastructure/TextureDecoder.h"
#include "Infrastructure/TextureCompression.h"

#include <chrono>

namespace
{
    constexpr std::size_t kMostWaitingImages = 8;

    TextureResult Decode(TextureJob& job)
    {
        TextureResult result;
        result.ticket = job.ticket;
        result.label = job.label;
        static const std::vector<unsigned char> kNoBytes;
        const std::vector<unsigned char>& bytes = job.encoded ? *job.encoded : kNoBytes;
        const std::vector<unsigned char>* encoded = job.path.empty() ? &bytes : nullptr;
        // An image whose levels were kept is read as they are: no decoding
        // and no encoding (E65d).
        bool isKeyed = job.compression != TextureLoader::CompressionKind::None && job.path.empty() &&
                       !job.keptDirectory.empty();
        std::uint64_t key = 0;
        if (isKeyed)
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            key = TextureCompression::KeyOf(bytes, job.compression);
            // What the application carries encoded first (E87), then what
            // this computer kept of an earlier run.
            if (TextureCompression::ReadKept(TextureCompression::ShippedDirectory(), key, result.compressed) ||
                TextureCompression::ReadKept(job.keptDirectory, key, result.compressed))
            {
                result.isDecoded = true;
                result.isCompressed = true;
                result.wasKept = true;
                result.compressMilliseconds =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
                return result;
            }
        }
        // An image an export left out of its model, whose levels are not
        // where its key says (E118 b): nothing to decode.
        if (encoded != nullptr && TextureCompression::IsKeyStub(*encoded))
        {
            result.why = "the export left this image out of its model, and its encoded levels are not in the "
                         "export's texture-cache";
            return result;
        }
        result.isDecoded = TextureLoader::DecodeQuietly(job.path, encoded, result.pixels, result.why);
        if (result.isDecoded && job.compression != TextureLoader::CompressionKind::None)
        {
            std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
            if (TextureCompression::Compress(result.pixels, job.compression, result.compressed))
            {
                result.isCompressed = true;
                result.pixels = TextureLoader::Pixels();
                if (isKeyed)
                {
                    TextureCompression::Keep(job.keptDirectory, key, result.compressed);
                }
            }
            result.compressMilliseconds =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        }
        return result;
    }
}

TextureDecoder::TextureDecoder()
    : WorkerPool<TextureJob, TextureResult>(&Decode, kMostWaitingImages)
{
}
