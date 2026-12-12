#include "Infrastructure/VideoEncoder.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <chrono>
#include <cstring>
#include <thread>

// macOS's half (screen-recording.md D2, M2): AVFoundation's asset writer,
// handed BGRA frames through a pixel-buffer adaptor and writing H.264, which
// VideoToolbox encodes on the media engine Apple silicon has, into an MP4,
// and the mix as float PCM in sample buffers, which it encodes as AAC (M3).
// AVFoundation ships with macOS, so the engine links its frameworks and
// carries nothing. Compiled under ARC (the CMakeLists), so the writer, its
// input and its adaptor are released with the encoder.
//
// The encoder's thread is a std::thread with no autorelease pool of its own,
// so every call that may autorelease is made inside one.

namespace
{
    // How long a frame waits for the writer's input to take more, at most:
    // a real-time input that stays busy this long has stopped.
    constexpr double kLongestWaitSeconds = 2.0;
    // AAC at 192 kbit/s, as on Windows.
    constexpr int kAacBitsPerSecond = 192000;

    std::string Described(NSError* error)
    {
        if (error == nil)
        {
            return "no reason given";
        }
        return std::string([[error localizedDescription] UTF8String]);
    }

    class AssetWriterEncoder : public VideoEncoder
    {
    public:
        AssetWriterEncoder(int width, int height, int audioSampleRate, int audioChannels)
            : width(width), height(height), audioSampleRate(audioSampleRate), audioChannels(audioChannels)
        {
        }

        ~AssetWriterEncoder() override
        {
            if (audioFormat != nullptr)
            {
                CFRelease(audioFormat);
            }
        }

        bool Open(const std::string& path, int framesPerSecond, int bitsPerSecond, std::string& outWhy)
        {
            @autoreleasepool
            {
                NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
                // The writer refuses a file that is there already.
                [[NSFileManager defaultManager] removeItemAtURL:url error:nil];

                NSError* error = nil;
                writer = [[AVAssetWriter alloc] initWithURL:url fileType:AVFileTypeMPEG4 error:&error];
                if (writer == nil)
                {
                    outWhy = "the file could not be opened for writing (" + Described(error) + ")";
                    return false;
                }

                NSDictionary* compression = @{
                    AVVideoAverageBitRateKey: @(bitsPerSecond),
                    AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
                    AVVideoExpectedSourceFrameRateKey: @(framesPerSecond),
                    AVVideoMaxKeyFrameIntervalKey: @(framesPerSecond * 2)
                };
                NSDictionary* settings = @{
                    AVVideoCodecKey: AVVideoCodecTypeH264,
                    AVVideoWidthKey: @(width),
                    AVVideoHeightKey: @(height),
                    AVVideoCompressionPropertiesKey: compression
                };
                if (![writer canApplyOutputSettings:settings forMediaType:AVMediaTypeVideo])
                {
                    outWhy = "the encoder does not take frames of " + std::to_string(width) + " x " +
                             std::to_string(height);
                    return false;
                }
                input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
                // Frames come as they are drawn: the writer is not to hold
                // them back for its own interleaving.
                input.expectsMediaDataInRealTime = YES;
                if (![writer canAddInput:input])
                {
                    outWhy = "the H.264 stream could not be added";
                    return false;
                }
                [writer addInput:input];
                if (audioSampleRate > 0 && audioChannels > 0)
                {
                    AddAudioInput();
                }

                NSDictionary* bufferAttributes = @{
                    (__bridge NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
                    (__bridge NSString*)kCVPixelBufferWidthKey: @(width),
                    (__bridge NSString*)kCVPixelBufferHeightKey: @(height)
                };
                adaptor = [AVAssetWriterInputPixelBufferAdaptor
                    assetWriterInputPixelBufferAdaptorWithAssetWriterInput:input
                                               sourcePixelBufferAttributes:bufferAttributes];

                if (![writer startWriting])
                {
                    outWhy = "the encoder could not begin (" + Described(writer.error) + ")";
                    return false;
                }
                [writer startSessionAtSourceTime:kCMTimeZero];
                return true;
            }
        }

        bool WriteFrame(const unsigned char* pixels, int64_t timeMicroseconds, int64_t durationMicroseconds,
                        std::string& outWhy) override
        {
            @autoreleasepool
            {
                if (!WaitUntilReady(input, outWhy))
                {
                    return false;
                }

                CVPixelBufferPoolRef pool = adaptor.pixelBufferPool;
                CVPixelBufferRef buffer = nullptr;
                if (pool == nullptr || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &buffer) !=
                                           kCVReturnSuccess)
                {
                    outWhy = "a frame's buffer could not be made";
                    return false;
                }
                CVPixelBufferLockBaseAddress(buffer, 0);
                unsigned char* destination = static_cast<unsigned char*>(CVPixelBufferGetBaseAddress(buffer));
                size_t destinationRowBytes = CVPixelBufferGetBytesPerRow(buffer);
                size_t rowBytes = static_cast<size_t>(width) * 4;
                // Row by row: the pool's rows may be padded past the frame's.
                for (int row = 0; row < height; ++row)
                {
                    std::memcpy(destination + row * destinationRowBytes, pixels + row * rowBytes, rowBytes);
                }
                CVPixelBufferUnlockBaseAddress(buffer, 0);

                BOOL appended = [adaptor appendPixelBuffer:buffer
                                      withPresentationTime:CMTimeMake(timeMicroseconds, 1000000)];
                CVPixelBufferRelease(buffer);
                if (!appended)
                {
                    outWhy = "the encoder refused a frame (" + Described(writer.error) + ")";
                    return false;
                }
                lastEndMicroseconds = timeMicroseconds + durationMicroseconds;
                return true;
            }
        }

        bool HasAudio() const override
        {
            return audioInput != nil;
        }

        std::string AudioUnavailability() const override
        {
            return audioWhy;
        }

        bool WriteAudio(const float* samples, int64_t frameCount, int64_t startFrame, std::string& outWhy) override
        {
            @autoreleasepool
            {
                if (!WaitUntilReady(audioInput, outWhy))
                {
                    return false;
                }
                size_t bytes = static_cast<size_t>(frameCount) * audioChannels * sizeof(float);
                CMBlockBufferRef block = nullptr;
                OSStatus status = CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, bytes,
                                                                     kCFAllocatorDefault, nullptr, 0, bytes,
                                                                     kCMBlockBufferAssureMemoryNowFlag, &block);
                if (status == noErr)
                {
                    status = CMBlockBufferReplaceDataBytes(samples, block, 0, bytes);
                }
                CMSampleBufferRef sample = nullptr;
                if (status == noErr)
                {
                    status = CMAudioSampleBufferCreateReadyWithPacketDescriptions(
                        kCFAllocatorDefault, block, audioFormat, static_cast<CMItemCount>(frameCount),
                        CMTimeMake(startFrame, audioSampleRate), nullptr, &sample);
                }
                if (block != nullptr)
                {
                    CFRelease(block);
                }
                if (status != noErr || sample == nullptr)
                {
                    outWhy = "a block of sound could not be made (" + std::to_string(status) + ")";
                    return false;
                }
                BOOL appended = [audioInput appendSampleBuffer:sample];
                CFRelease(sample);
                if (!appended)
                {
                    outWhy = "the encoder refused a block of sound (" + Described(writer.error) + ")";
                    return false;
                }
                return true;
            }
        }

        bool Finish(std::string& outWhy) override
        {
            @autoreleasepool
            {
                if (writer == nil || writer.status != AVAssetWriterStatusWriting)
                {
                    if (writer != nil && writer.status == AVAssetWriterStatusFailed)
                    {
                        outWhy = "the file could not be finished (" + Described(writer.error) + ")";
                        return false;
                    }
                    return true;
                }
                [input markAsFinished];
                if (audioInput != nil)
                {
                    [audioInput markAsFinished];
                }
                // The last frame shown for its whole duration, as Media
                // Foundation's sample duration has it on Windows.
                [writer endSessionAtSourceTime:CMTimeMake(lastEndMicroseconds, 1000000)];
                dispatch_semaphore_t finished = dispatch_semaphore_create(0);
                [writer finishWritingWithCompletionHandler:^{
                    dispatch_semaphore_signal(finished);
                }];
                dispatch_semaphore_wait(finished, DISPATCH_TIME_FOREVER);
                if (writer.status != AVAssetWriterStatusCompleted)
                {
                    outWhy = "the file could not be finished (" + Described(writer.error) + ")";
                    return false;
                }
                return true;
            }
        }

    private:
        // Waits until `writerInput` takes more, for kLongestWaitSeconds at
        // most; false with why when it does not.
        bool WaitUntilReady(AVAssetWriterInput* writerInput, std::string& outWhy)
        {
            using Clock = std::chrono::steady_clock;
            Clock::time_point waitStarted = Clock::now();
            while (!writerInput.readyForMoreMediaData)
            {
                if (writer.status != AVAssetWriterStatusWriting)
                {
                    outWhy = "the encoder stopped (" + Described(writer.error) + ")";
                    return false;
                }
                if (std::chrono::duration<double>(Clock::now() - waitStarted).count() > kLongestWaitSeconds)
                {
                    outWhy = "the encoder took nothing for two seconds";
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return true;
        }

        // AAC out of interleaved float PCM. Without it the video is written
        // alone, and audioWhy says why.
        void AddAudioInput()
        {
            AudioStreamBasicDescription description = {};
            description.mSampleRate = audioSampleRate;
            description.mFormatID = kAudioFormatLinearPCM;
            description.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
            description.mChannelsPerFrame = static_cast<UInt32>(audioChannels);
            description.mBitsPerChannel = 32;
            description.mBytesPerFrame = static_cast<UInt32>(audioChannels) * sizeof(float);
            description.mFramesPerPacket = 1;
            description.mBytesPerPacket = description.mBytesPerFrame;
            OSStatus status = CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &description, 0, nullptr, 0,
                                                             nullptr, nullptr, &audioFormat);
            if (status != noErr)
            {
                audioWhy = "the sound's format could not be described (" + std::to_string(status) + ")";
                return;
            }
            NSDictionary* settings = @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                AVSampleRateKey: @(audioSampleRate),
                AVNumberOfChannelsKey: @(audioChannels),
                AVEncoderBitRateKey: @(kAacBitsPerSecond)
            };
            if (![writer canApplyOutputSettings:settings forMediaType:AVMediaTypeAudio])
            {
                audioWhy = "the encoder does not take AAC at this rate";
                return;
            }
            AVAssetWriterInput* candidate = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio
                                                                               outputSettings:settings];
            candidate.expectsMediaDataInRealTime = YES;
            if (![writer canAddInput:candidate])
            {
                audioWhy = "the AAC stream could not be added";
                return;
            }
            [writer addInput:candidate];
            audioInput = candidate;
        }

        int width = 0;
        int height = 0;
        int audioSampleRate = 0;
        int audioChannels = 0;
        std::string audioWhy;
        CMAudioFormatDescriptionRef audioFormat = nullptr;
        AVAssetWriterInput* audioInput = nil;
        int64_t lastEndMicroseconds = 0;
        AVAssetWriter* writer = nil;
        AVAssetWriterInput* input = nil;
        AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    };
}

std::string VideoEncoder::Unavailability()
{
    return std::string();
}

std::unique_ptr<VideoEncoder> VideoEncoder::Open(const std::string& path, int width, int height, int framesPerSecond,
                                                 int bitsPerSecond, int audioSampleRate, int audioChannels,
                                                 std::string& outWhy)
{
    auto encoder = std::make_unique<AssetWriterEncoder>(width, height, audioSampleRate, audioChannels);
    if (!encoder->Open(path, framesPerSecond, bitsPerSecond, outWhy))
    {
        outWhy = "The video could not be opened: " + outWhy + ".";
        return nullptr;
    }
    return encoder;
}
