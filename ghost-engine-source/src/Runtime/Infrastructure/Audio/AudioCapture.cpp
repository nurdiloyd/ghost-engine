#include "Infrastructure/Audio/AudioCapture.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

namespace
{
    // A block holds at most this many frames; a longer callback is split. The
    // engine mixes a period of about 10 ms (441 frames) at a time.
    constexpr uint64_t kBlockFrames = 1024;
    // The ring: 2 s of the mix at least, more when blocks are short, which is
    // what the encoder may fall behind by before a block is dropped. 2 MB,
    // allocated with the process.
    constexpr uint64_t kBlockCount = 256;

    struct Block
    {
        uint32_t session = 0;
        uint64_t startFrame = 0;
        uint64_t frameCount = 0;
        std::array<float, kBlockFrames * AudioCapture::Channels> samples;
    };

    std::array<Block, kBlockCount> blocks;
    // Blocks written, by the audio thread, and read, by the consumer; the
    // ring holds head - tail of them.
    std::atomic<uint64_t> head{0};
    std::atomic<uint64_t> tail{0};
    // The session being written, 0 for none.
    std::atomic<uint32_t> activeSession{0};
    std::atomic<uint32_t> lastSessionStarted{0};
    std::atomic<uint64_t> droppedFrames{0};

    // The audio thread's own: the session it last wrote and how many of its
    // frames it has passed, written or dropped.
    uint32_t writtenSession = 0;
    uint64_t sessionFrames = 0;
}

uint32_t AudioCapture::Begin()
{
    uint32_t session = lastSessionStarted.load(std::memory_order_relaxed) + 1;
    if (session == 0)
    {
        session = 1;
    }
    lastSessionStarted.store(session, std::memory_order_relaxed);
    droppedFrames.store(0, std::memory_order_relaxed);
    activeSession.store(session, std::memory_order_release);
    return session;
}

void AudioCapture::End()
{
    activeSession.store(0, std::memory_order_release);
}

void AudioCapture::Write(const float* frames, uint64_t frameCount)
{
    uint32_t session = activeSession.load(std::memory_order_acquire);
    if (session == 0)
    {
        return;
    }
    if (session != writtenSession)
    {
        writtenSession = session;
        sessionFrames = 0;
    }
    uint64_t done = 0;
    while (done < frameCount)
    {
        uint64_t count = std::min(kBlockFrames, frameCount - done);
        uint64_t written = head.load(std::memory_order_relaxed);
        if (written - tail.load(std::memory_order_acquire) >= kBlockCount)
        {
            droppedFrames.fetch_add(count, std::memory_order_relaxed);
        }
        else
        {
            Block& block = blocks[written % kBlockCount];
            block.session = session;
            block.startFrame = sessionFrames;
            block.frameCount = count;
            std::memcpy(block.samples.data(), frames + done * Channels, count * Channels * sizeof(float));
            head.store(written + 1, std::memory_order_release);
        }
        sessionFrames += count;
        done += count;
    }
}

bool AudioCapture::Read(uint32_t session, uint64_t& outStartFrame, std::vector<float>& outSamples)
{
    uint64_t read = tail.load(std::memory_order_relaxed);
    while (read < head.load(std::memory_order_acquire))
    {
        const Block& block = blocks[read % kBlockCount];
        bool isOurs = block.session == session;
        if (isOurs)
        {
            outStartFrame = block.startFrame;
            outSamples.assign(block.samples.begin(), block.samples.begin() + block.frameCount * Channels);
        }
        ++read;
        tail.store(read, std::memory_order_release);
        if (isOurs)
        {
            return true;
        }
    }
    return false;
}

uint64_t AudioCapture::DroppedFrames()
{
    return droppedFrames.load(std::memory_order_relaxed);
}
