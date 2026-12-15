#include "Contexts/Editor/Builder/TextureBake.h"

#include "Contexts/Editor/Builder/GlbImages.h"

#include "Infrastructure/EmbeddedMapUses.h"
#include "Infrastructure/GltfLoader.h"
#include "Infrastructure/MeshImport.h"
#include "Infrastructure/TextureCompression.h"
#include "Infrastructure/TextureLoader.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace
{
    std::string LowerExtension(const std::filesystem::path& path)
    {
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
        return extension;
    }

    bool IsMeshFile(const std::filesystem::path& path)
    {
        const std::string extension = LowerExtension(path);
        return extension == ".glb" || extension == ".gltf";
    }

    // An image of a .glb, as the bake met it: its index in the file (its
    // name's "#image<n>", GltfLoader's), its key, and the stub that stands
    // for it.
    struct ImageOfFile
    {
        int index = -1;
        std::uint64_t key = 0;
        std::vector<unsigned char> stub;
    };

    int ImageIndexOf(const std::string& name)
    {
        const std::string mark = "#image";
        const std::size_t at = name.rfind(mark);
        if (at == std::string::npos || at + mark.size() >= name.size())
        {
            return -1;
        }
        char* end = nullptr;
        const long index = std::strtol(name.c_str() + at + mark.size(), &end, 10);
        return (end != nullptr && *end == '\0' && index >= 0) ? static_cast<int>(index) : -1;
    }

    // Runs `work` on as many threads as the computer has but one, at most
    // one for each of `count` items.
    void OnThreads(std::size_t count, const std::function<void()>& work)
    {
        const unsigned int cores = std::max(std::thread::hardware_concurrency(), 2u);
        const std::size_t threadCount = std::min<std::size_t>(cores - 1, count);
        std::vector<std::thread> threads;
        for (std::size_t each = 0; each < threadCount; each++)
        {
            threads.emplace_back(work);
        }
        for (std::thread& thread : threads)
        {
            thread.join();
        }
    }
}

namespace TextureBake
{
    Report Bake(const std::filesystem::path& projectDirectory, const std::filesystem::path& outDirectory,
                const std::string& keptDirectory, bool takesBc7, bool leavesImagesOut,
                const std::function<bool()>& isCancelled, const std::function<void(float)>& onProgress)
    {
        Report report;
        // The editor's folder, where its driver takes BC7 as the player's
        // does; none where they differ (a Mac's export for Windows).
        const std::string kept = (TextureCompression::DriverTakesBc7() == takesBc7) ? keptDirectory : std::string();
        std::vector<std::filesystem::path> meshFiles;
        std::error_code error;
        for (std::filesystem::recursive_directory_iterator entry(projectDirectory, error), end; entry != end;
             entry.increment(error))
        {
            if (error)
            {
                break;
            }
            if (entry->is_regular_file(error) && IsMeshFile(entry->path()))
            {
                meshFiles.push_back(entry->path());
            }
        }
        std::sort(meshFiles.begin(), meshFiles.end());
        report.meshFiles = static_cast<int>(meshFiles.size());
        if (meshFiles.empty())
        {
            return report;
        }

        const std::string out = outDirectory.string();
        std::atomic<std::size_t> nextFile{0};
        std::atomic<int> filesDone{0};
        std::atomic<bool> isStopped{false};
        std::mutex guard;
        // The keys met so far: an image two files share is done once.
        std::unordered_set<std::uint64_t> met;
        // Each .glb's images, where they are to be left out: each file's
        // written by the one thread that read it.
        std::vector<std::vector<ImageOfFile>> imagesOfFile(meshFiles.size());
        // How much of the progress the encoding is, the rest the rewriting.
        const float encodingShare = leavesImagesOut ? 0.85f : 1.0f;

        auto work = [&]()
        {
            while (!isStopped.load())
            {
                const std::size_t index = nextFile.fetch_add(1);
                if (index >= meshFiles.size())
                {
                    return;
                }
                MeshImport import;
                const std::string name = meshFiles[index].filename().string();
                const bool isLeftOut = leavesImagesOut && LowerExtension(meshFiles[index]) == ".glb";
                if (GltfLoader::Load(meshFiles[index].string(), name, import))
                {
                    // Each file read alone: an image's name is its own
                    // file's, so no other file's materials say what it is.
                    EmbeddedMapUses uses;
                    uses.Add(import);
                    for (const MeshImport::EmbeddedImage& image : import.images)
                    {
                        if (isCancelled && isCancelled())
                        {
                            isStopped.store(true);
                            break;
                        }
                        const TextureLoader::CompressionKind kind = uses.KindOf(image.name);
                        const std::uint64_t key = TextureCompression::KeyOf(image.encoded, kind);
                        const int imageIndex = ImageIndexOf(image.name);
                        if (isLeftOut && imageIndex >= 0 && !TextureCompression::IsKeyStub(image.encoded))
                        {
                            imagesOfFile[index].push_back(
                                {imageIndex, key, TextureCompression::KeyStubOf(image.encoded)});
                        }
                        {
                            std::lock_guard<std::mutex> lock(guard);
                            if (!met.insert(key).second)
                            {
                                continue;
                            }
                            report.images++;
                        }
                        if (TextureCompression::HasKept(out, key))
                        {
                            std::lock_guard<std::mutex> lock(guard);
                            report.taken++;
                            continue;
                        }
                        TextureLoader::CompressedLevels levels;
                        if (TextureCompression::ReadKept(kept, key, levels))
                        {
                            const bool isWritten = TextureCompression::Keep(out, key, levels);
                            std::lock_guard<std::mutex> lock(guard);
                            (isWritten ? report.taken : report.unreadable)++;
                            report.bc7 += (isWritten && levels.format == "BC7") ? 1 : 0;
                            continue;
                        }
                        TextureLoader::Pixels pixels;
                        std::string why;
                        const bool isMade = TextureLoader::DecodeQuietly(std::string(), &image.encoded, pixels, why) &&
                                            TextureCompression::Compress(pixels, kind, takesBc7, levels) &&
                                            TextureCompression::Keep(out, key, levels);
                        if (isMade && !kept.empty())
                        {
                            TextureCompression::Keep(kept, key, levels);
                        }
                        std::lock_guard<std::mutex> lock(guard);
                        (isMade ? report.encoded : report.unreadable)++;
                        report.bc7 += (isMade && levels.format == "BC7") ? 1 : 0;
                    }
                }
                const int done = filesDone.fetch_add(1) + 1;
                if (onProgress)
                {
                    onProgress(encodingShare * static_cast<float>(done) / static_cast<float>(meshFiles.size()));
                }
            }
        };
        OnThreads(meshFiles.size(), work);
        report.wasCancelled = isStopped.load();

        // The models given their images' stubs, where the folder written
        // holds those images' levels (E118 b): once every image is in, so an
        // image two files share is left out of both.
        if (leavesImagesOut && !report.wasCancelled)
        {
            nextFile.store(0);
            filesDone.store(0);
            auto rewrite = [&]()
            {
                while (!isStopped.load())
                {
                    const std::size_t index = nextFile.fetch_add(1);
                    if (index >= meshFiles.size())
                    {
                        return;
                    }
                    if (isCancelled && isCancelled())
                    {
                        isStopped.store(true);
                        return;
                    }
                    std::map<int, std::vector<unsigned char>> stubs;
                    for (const ImageOfFile& image : imagesOfFile[index])
                    {
                        if (TextureCompression::HasKept(out, image.key))
                        {
                            stubs[image.index] = image.stub;
                        }
                    }
                    std::error_code sizeError;
                    const std::uintmax_t before = std::filesystem::file_size(meshFiles[index], sizeError);
                    int replaced = 0;
                    std::string why;
                    const bool isRewritten = stubs.empty() || GlbImages::Replace(meshFiles[index], stubs, replaced, why);
                    const std::uintmax_t after = std::filesystem::file_size(meshFiles[index], sizeError);
                    {
                        std::lock_guard<std::mutex> lock(guard);
                        if (LowerExtension(meshFiles[index]) == ".glb")
                        {
                            report.modelBytesBefore += before;
                            report.modelBytesAfter += after;
                        }
                        report.leftOut += replaced;
                        if (!isRewritten)
                        {
                            report.notRewritten.push_back(meshFiles[index].filename().string() + ": " + why);
                        }
                    }
                    const int done = filesDone.fetch_add(1) + 1;
                    if (onProgress)
                    {
                        onProgress(encodingShare + (1.0f - encodingShare) * static_cast<float>(done) /
                                                       static_cast<float>(meshFiles.size()));
                    }
                }
            };
            OnThreads(meshFiles.size(), rewrite);
            report.wasCancelled = isStopped.load();
        }

        for (std::filesystem::directory_iterator entry(outDirectory, error), end; !error && entry != end;
             entry.increment(error))
        {
            std::error_code sizeError;
            const std::uintmax_t size = entry->file_size(sizeError);
            if (!sizeError)
            {
                report.bytes += size;
            }
        }
        return report;
    }
}
