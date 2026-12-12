#include "Infrastructure/VideoEncoder.h"

// Where there is no encoder half (screen-recording.md D3): neither Windows
// (VideoEncoderWin32.cpp) nor macOS (VideoEncoderMacOS.mm).

std::string VideoEncoder::Unavailability()
{
    return "Screen recording is not on this platform: only Windows and macOS write a video.";
}

std::unique_ptr<VideoEncoder> VideoEncoder::Open(const std::string& path, int width, int height, int framesPerSecond,
                                                 int bitsPerSecond, int audioSampleRate, int audioChannels,
                                                 std::string& outWhy)
{
    outWhy = Unavailability();
    return nullptr;
}
