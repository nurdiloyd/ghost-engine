#include "Contexts/Editor/Builder/TextureBake.h"

#include "Infrastructure/EmbeddedMapUses.h"
#include "Infrastructure/GltfLoader.h"
#include "Infrastructure/MeshImport.h"
#include "Infrastructure/TextureCompression.h"
#include "Infrastructure/TextureLoader.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace
{
    bool IsMeshFile(const std::filesystem::path& path)
    {
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
        return extension == ".glb" || extension == ".gltf";
    }
}

namespace TextureBake
{
    Report Bake(const std::filesystem::path& projectDirectory, const std::filesystem::path& outDirectory,
                const std::string& keptDirectory, bool takesBc7, const std::function<bool()>& isCancelled,
                const std::function<void(float)>& onProgress)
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
                    onProgress(static_cast<float>(done) / static_cast<float>(meshFiles.size()));
                }
            }
        };

        const unsigned int cores = std::max(std::thread::hardware_concurrency(), 2u);
        const std::size_t count = std::min<std::size_t>(cores - 1, meshFiles.size());
        std::vector<std::thread> threads;
        for (std::size_t each = 0; each < count; each++)
        {
            threads.emplace_back(work);
        }
        for (std::thread& thread : threads)
        {
            thread.join();
        }
        report.wasCancelled = isStopped.load();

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
