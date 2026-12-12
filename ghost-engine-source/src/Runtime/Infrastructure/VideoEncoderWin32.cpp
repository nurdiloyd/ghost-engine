#include "Infrastructure/VideoEncoder.h"

#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>

// Windows' half (screen-recording.md D2): Media Foundation's sink writer,
// handed BGRA frames as RGB32 and writing H.264 into an MP4, and the mix as
// 16-bit PCM, which its AAC encoder takes (M3). The writer puts
// its own colour converter in front of the encoder, and the encoder is the
// GPU's where the driver offers one (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS),
// Microsoft's software one where it does not or where the GPU's refuses the
// size. Media Foundation ships with Windows, so the engine links its import
// libraries and carries nothing.

namespace
{
    using Microsoft::WRL::ComPtr;

    std::wstring Widened(const std::string& text)
    {
        if (text.empty())
        {
            return std::wstring();
        }
        int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring widened(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), widened.data(), length);
        return widened;
    }

    // "what failed (0x8007...)", for a refusal's why.
    std::string Failure(const char* what, HRESULT result)
    {
        char code[16];
        std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(result));
        return std::string(what) + " (" + code + ")";
    }

    // AAC's bytes a second the encoder takes are 12000, 16000, 20000 and
    // 24000: 192 kbit/s, the most.
    constexpr UINT32 kAacBytesPerSecond = 24000;
    // In Media Foundation's units, 100 nanoseconds, a second.
    constexpr LONGLONG kTicksPerSecond = 10000000;

    class MediaFoundationEncoder : public VideoEncoder
    {
    public:
        MediaFoundationEncoder(int width, int height, int audioSampleRate, int audioChannels)
            : width(width), height(height), audioSampleRate(audioSampleRate), audioChannels(audioChannels)
        {
        }

        ~MediaFoundationEncoder() override
        {
            writer.Reset();
            if (hasStartedMediaFoundation)
            {
                MFShutdown();
            }
            if (hasInitializedCom)
            {
                CoUninitialize();
            }
        }

        // COM and Media Foundation for this thread, which every later call is
        // made from.
        bool Start(std::string& outWhy)
        {
            HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(result))
            {
                outWhy = Failure("COM could not start on the encoder's thread", result);
                return false;
            }
            hasInitializedCom = true;
            result = MFStartup(MF_VERSION, MFSTARTUP_LITE);
            if (FAILED(result))
            {
                outWhy = Failure("Media Foundation could not start", result);
                return false;
            }
            hasStartedMediaFoundation = true;
            return true;
        }

        // The writer for `path`, its H.264 stream and the RGB32 frames it is
        // handed; with `usesHardware`, the GPU's encoder where there is one;
        // with `withAudio`, an AAC stream and the PCM it is handed.
        bool OpenWriter(const std::wstring& path, int framesPerSecond, int bitsPerSecond, bool usesHardware,
                        bool withAudio, std::string& outWhy)
        {
            writer.Reset();
            ComPtr<IMFAttributes> attributes;
            HRESULT result = MFCreateAttributes(&attributes, 3);
            if (SUCCEEDED(result))
            {
                result = attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, usesHardware ? TRUE : FALSE);
            }
            if (SUCCEEDED(result))
            {
                result = attributes->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
            }
            if (SUCCEEDED(result))
            {
                // Frames are handed as they come; none is held back for pace.
                result = attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
            }
            if (FAILED(result))
            {
                outWhy = Failure("the writer's settings could not be made", result);
                return false;
            }
            result = MFCreateSinkWriterFromURL(path.c_str(), nullptr, attributes.Get(), &writer);
            if (FAILED(result))
            {
                outWhy = Failure("the file could not be opened for writing", result);
                return false;
            }

            ComPtr<IMFMediaType> outputType;
            result = MFCreateMediaType(&outputType);
            if (SUCCEEDED(result))
            {
                result = outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(bitsPerSecond));
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            }
            if (SUCCEEDED(result))
            {
                result = SetVideoShape(outputType.Get(), framesPerSecond);
            }
            if (SUCCEEDED(result))
            {
                result = writer->AddStream(outputType.Get(), &streamIndex);
            }
            if (FAILED(result))
            {
                outWhy = Failure("the H.264 stream could not be added", result);
                return false;
            }

            ComPtr<IMFMediaType> inputType;
            result = MFCreateMediaType(&inputType);
            if (SUCCEEDED(result))
            {
                result = inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            }
            if (SUCCEEDED(result))
            {
                // A positive stride: the top row first, as the frames come.
                result = inputType->SetUINT32(MF_MT_DEFAULT_STRIDE, static_cast<UINT32>(width * 4));
            }
            if (SUCCEEDED(result))
            {
                result = SetVideoShape(inputType.Get(), framesPerSecond);
            }
            if (SUCCEEDED(result))
            {
                result = writer->SetInputMediaType(streamIndex, inputType.Get(), nullptr);
            }
            if (FAILED(result))
            {
                outWhy = Failure("the encoder does not take frames of this size", result);
                return false;
            }
            hasAudio = false;
            if (withAudio)
            {
                result = AddAudioStream();
                if (FAILED(result))
                {
                    outWhy = Failure("the AAC stream could not be added", result);
                    return false;
                }
                hasAudio = true;
            }
            result = writer->BeginWriting();
            if (FAILED(result))
            {
                outWhy = Failure("the encoder could not begin", result);
                return false;
            }
            return true;
        }

        bool WriteFrame(const unsigned char* pixels, int64_t timeMicroseconds, int64_t durationMicroseconds,
                        std::string& outWhy) override
        {
            DWORD rowBytes = static_cast<DWORD>(width) * 4;
            DWORD size = rowBytes * static_cast<DWORD>(height);
            ComPtr<IMFMediaBuffer> buffer;
            HRESULT result = MFCreateMemoryBuffer(size, &buffer);
            if (FAILED(result))
            {
                outWhy = Failure("a frame's buffer could not be made", result);
                return false;
            }
            BYTE* destination = nullptr;
            result = buffer->Lock(&destination, nullptr, nullptr);
            if (FAILED(result))
            {
                outWhy = Failure("a frame's buffer could not be written", result);
                return false;
            }
            MFCopyImage(destination, static_cast<LONG>(rowBytes), pixels, static_cast<LONG>(rowBytes), rowBytes,
                        static_cast<DWORD>(height));
            buffer->Unlock();
            buffer->SetCurrentLength(size);

            ComPtr<IMFSample> sample;
            result = MFCreateSample(&sample);
            if (SUCCEEDED(result))
            {
                result = sample->AddBuffer(buffer.Get());
            }
            // In Media Foundation's units, 100 nanoseconds.
            if (SUCCEEDED(result))
            {
                result = sample->SetSampleTime(timeMicroseconds * 10);
            }
            if (SUCCEEDED(result))
            {
                result = sample->SetSampleDuration(durationMicroseconds * 10);
            }
            if (SUCCEEDED(result))
            {
                result = writer->WriteSample(streamIndex, sample.Get());
            }
            if (FAILED(result))
            {
                outWhy = Failure("the encoder refused a frame", result);
                return false;
            }
            return true;
        }

        bool HasAudio() const override
        {
            return hasAudio;
        }

        std::string AudioUnavailability() const override
        {
            return audioWhy;
        }

        void SetAudioUnavailability(const std::string& why)
        {
            audioWhy = why;
        }

        bool WriteAudio(const float* samples, int64_t frameCount, int64_t startFrame, std::string& outWhy) override
        {
            DWORD size = static_cast<DWORD>(frameCount * audioChannels * sizeof(int16_t));
            ComPtr<IMFMediaBuffer> buffer;
            HRESULT result = MFCreateMemoryBuffer(size, &buffer);
            if (FAILED(result))
            {
                outWhy = Failure("a block of sound's buffer could not be made", result);
                return false;
            }
            BYTE* destination = nullptr;
            result = buffer->Lock(&destination, nullptr, nullptr);
            if (FAILED(result))
            {
                outWhy = Failure("a block of sound's buffer could not be written", result);
                return false;
            }
            int16_t* pcm = reinterpret_cast<int16_t*>(destination);
            int64_t sampleCount = frameCount * audioChannels;
            for (int64_t index = 0; index < sampleCount; ++index)
            {
                float clamped = std::clamp(samples[index], -1.0f, 1.0f);
                pcm[index] = static_cast<int16_t>(clamped * 32767.0f);
            }
            buffer->Unlock();
            buffer->SetCurrentLength(size);

            ComPtr<IMFSample> sample;
            result = MFCreateSample(&sample);
            if (SUCCEEDED(result))
            {
                result = sample->AddBuffer(buffer.Get());
            }
            if (SUCCEEDED(result))
            {
                result = sample->SetSampleTime(startFrame * kTicksPerSecond / audioSampleRate);
            }
            if (SUCCEEDED(result))
            {
                result = sample->SetSampleDuration(frameCount * kTicksPerSecond / audioSampleRate);
            }
            if (SUCCEEDED(result))
            {
                result = writer->WriteSample(audioStreamIndex, sample.Get());
            }
            if (FAILED(result))
            {
                outWhy = Failure("the encoder refused a block of sound", result);
                return false;
            }
            return true;
        }

        // A writer that could not begin let go, so its file can be deleted.
        void DropWriter()
        {
            writer.Reset();
        }

        bool Finish(std::string& outWhy) override
        {
            if (writer == nullptr)
            {
                return true;
            }
            HRESULT result = writer->Finalize();
            writer.Reset();
            if (FAILED(result))
            {
                outWhy = Failure("the file could not be finished", result);
                return false;
            }
            return true;
        }

    private:
        // AAC out of the PCM the mix is handed in as.
        HRESULT AddAudioStream()
        {
            ComPtr<IMFMediaType> outputType;
            HRESULT result = MFCreateMediaType(&outputType);
            if (SUCCEEDED(result))
            {
                result = outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, static_cast<UINT32>(audioSampleRate));
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, static_cast<UINT32>(audioChannels));
            }
            if (SUCCEEDED(result))
            {
                result = outputType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kAacBytesPerSecond);
            }
            if (SUCCEEDED(result))
            {
                result = writer->AddStream(outputType.Get(), &audioStreamIndex);
            }
            if (FAILED(result))
            {
                return result;
            }

            ComPtr<IMFMediaType> inputType;
            result = MFCreateMediaType(&inputType);
            UINT32 blockAlignment = static_cast<UINT32>(audioChannels) * sizeof(int16_t);
            if (SUCCEEDED(result))
            {
                result = inputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, static_cast<UINT32>(audioSampleRate));
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, static_cast<UINT32>(audioChannels));
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, blockAlignment);
            }
            if (SUCCEEDED(result))
            {
                result = inputType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
                                              blockAlignment * static_cast<UINT32>(audioSampleRate));
            }
            if (SUCCEEDED(result))
            {
                result = writer->SetInputMediaType(audioStreamIndex, inputType.Get(), nullptr);
            }
            return result;
        }

        HRESULT SetVideoShape(IMFMediaType* type, int framesPerSecond) const
        {
            HRESULT result = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            if (SUCCEEDED(result))
            {
                result = MFSetAttributeSize(type, MF_MT_FRAME_SIZE, static_cast<UINT32>(width),
                                            static_cast<UINT32>(height));
            }
            if (SUCCEEDED(result))
            {
                result = MFSetAttributeRatio(type, MF_MT_FRAME_RATE, static_cast<UINT32>(framesPerSecond), 1);
            }
            if (SUCCEEDED(result))
            {
                result = MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            }
            return result;
        }

        int width = 0;
        int height = 0;
        int audioSampleRate = 0;
        int audioChannels = 0;
        bool hasAudio = false;
        std::string audioWhy;
        DWORD audioStreamIndex = 0;
        bool hasInitializedCom = false;
        bool hasStartedMediaFoundation = false;
        ComPtr<IMFSinkWriter> writer;
        DWORD streamIndex = 0;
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
    auto encoder = std::make_unique<MediaFoundationEncoder>(width, height, audioSampleRate, audioChannels);
    if (!encoder->Start(outWhy))
    {
        return nullptr;
    }
    std::wstring widePath = Widened(path);
    bool asksForAudio = audioSampleRate > 0 && audioChannels > 0;
    // The GPU's encoder first; a driver whose encoder refuses the size or the
    // profile is passed over for Microsoft's software one. A Windows without
    // an AAC encoder (an N edition without its media pack) writes the video
    // alone, and says why.
    std::string audioWhy;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        bool withAudio = attempt < 2;
        bool usesHardware = attempt % 2 == 0;
        if (withAudio && !asksForAudio)
        {
            continue;
        }
        std::string attemptWhy;
        if (encoder->OpenWriter(widePath, framesPerSecond, bitsPerSecond, usesHardware, withAudio, attemptWhy))
        {
            encoder->SetAudioUnavailability(asksForAudio && !withAudio ? audioWhy : std::string());
            return encoder;
        }
        encoder->DropWriter();
        DeleteFileW(widePath.c_str());
        if (withAudio)
        {
            audioWhy = attemptWhy;
        }
        outWhy = attemptWhy;
    }
    outWhy = "The video could not be opened: " + outWhy + ".";
    return nullptr;
}
