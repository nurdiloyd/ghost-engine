#pragma once

#include <cstdint>
#include <memory>
#include <string>

// A video file being written, frame by frame: H.264 in an MP4, with an AAC
// stream of sound beside it when one is asked for (screen-recording.md M3), by the
// system's own encoder (screen-recording.md D2), so the engine carries no
// codec of its own. Each platform has its half: Media Foundation's sink
// writer on Windows (VideoEncoderWin32.cpp), AVFoundation's asset writer on
// macOS (VideoEncoderMacOS.mm), and none anywhere else (VideoEncoderNone.cpp,
// whose Open says so).
//
// One thread only, the one that opened it: ScreenRecorder's encoder thread,
// never the main thread, since a frame's encode and a file's finish take
// time the frame does not have.
class VideoEncoder
{
public:
    virtual ~VideoEncoder() = default;

    // Whether this platform can write a video at all: empty when it can,
    // otherwise why not, as a sentence.
    static std::string Unavailability();

    // Opens `path` (UTF-8, made anew) for frames of `width` by `height`
    // pixels, both even, at a nominal `framesPerSecond` and `bitsPerSecond`,
    // and, when `audioSampleRate` is not 0, a stream of sound of
    // `audioChannels` channels at that rate; null with why when it cannot. An
    // encoder that cannot take the sound opens without it (HasAudio).
    static std::unique_ptr<VideoEncoder> Open(const std::string& path, int width, int height, int framesPerSecond,
                                              int bitsPerSecond, int audioSampleRate, int audioChannels,
                                              std::string& outWhy);

    // Whether the file has a stream of sound, and if not, why not (empty when
    // none was asked for).
    virtual bool HasAudio() const = 0;
    virtual std::string AudioUnavailability() const = 0;

    // A frame of `width` * 4 bytes a row, top row first, each pixel blue,
    // green, red and a byte that is not read (BGRA as GL reads it), shown
    // from `timeMicroseconds` after the video's start for
    // `durationMicroseconds`. Times only ever grow. False with why when the
    // encoder refused it; the file is then to be finished as it is.
    virtual bool WriteFrame(const unsigned char* pixels, int64_t timeMicroseconds, int64_t durationMicroseconds,
                            std::string& outWhy) = 0;

    // `frameCount` frames of sound, float, interleaved, the first of them the
    // `startFrame`th since the video's start, at the rate Open was given.
    // Places only ever grow. False with why when the encoder refused them.
    // Called only when HasAudio.
    virtual bool WriteAudio(const float* samples, int64_t frameCount, int64_t startFrame, std::string& outWhy) = 0;

    // Writes what is left and closes the file, which plays from here on.
    // Called once; false with why when the file could not be finished.
    virtual bool Finish(std::string& outWhy) = 0;
};
