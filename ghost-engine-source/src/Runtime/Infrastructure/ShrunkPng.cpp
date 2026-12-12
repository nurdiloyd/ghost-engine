#include "Infrastructure/ShrunkPng.h"

#include "Plugins/stb_image_write.h"

#include <algorithm>
#include <mutex>

namespace
{
    // GL's bottom-up rows shrunk by a whole factor to at most `maxWidth`, each
    // pixel the average of the box it stands for, top row first.
    bool ShrinkRgb(const std::vector<unsigned char>& bottomUpRgb, int width, int height, int maxWidth,
                   std::vector<unsigned char>& outScaled, int& outWidth, int& outHeight)
    {
        if (width <= 0 || height <= 0 || bottomUpRgb.size() < static_cast<size_t>(width) * height * 3)
        {
            return false;
        }

        int factor = std::max(1, (width + maxWidth - 1) / std::max(1, maxWidth));
        outWidth = width / factor;
        outHeight = height / factor;
        outScaled.assign(static_cast<size_t>(outWidth) * outHeight * 3, 0);
        for (int row = 0; row < outHeight; ++row)
        {
            // GL's rows start at the bottom; a picture's at the top.
            int sourceRow = (outHeight - 1 - row) * factor;
            for (int column = 0; column < outWidth; ++column)
            {
                for (int channel = 0; channel < 3; ++channel)
                {
                    int sum = 0;
                    for (int down = 0; down < factor; ++down)
                    {
                        for (int across = 0; across < factor; ++across)
                        {
                            size_t index = (static_cast<size_t>(sourceRow + factor - 1 - down) * width +
                                            column * factor + across) * 3 + channel;
                            sum += bottomUpRgb[index];
                        }
                    }
                    outScaled[(static_cast<size_t>(row) * outWidth + column) * 3 + channel] =
                        static_cast<unsigned char>(sum / (factor * factor));
                }
            }
        }
        return true;
    }

    std::mutex& EncoderLock()
    {
        static std::mutex lock;
        return lock;
    }

    void Append(void* context, void* data, int size)
    {
        auto* buffer = static_cast<std::vector<unsigned char>*>(context);
        auto* bytes = static_cast<unsigned char*>(data);
        buffer->insert(buffer->end(), bytes, bytes + size);
    }
}

bool EncodeShrunkPng(const std::vector<unsigned char>& bottomUpRgb, int width, int height, int maxWidth,
                     std::vector<unsigned char>& outPng, int& outWidth, int& outHeight)
{
    outPng.clear();
    std::vector<unsigned char> scaled;
    if (!ShrinkRgb(bottomUpRgb, width, height, maxWidth, scaled, outWidth, outHeight))
    {
        return false;
    }

    // stb keeps one flip setting for the process, and /screenshot turns it on
    // for GL's bottom-up rows; these rows are already the right way up.
    std::lock_guard<std::mutex> guard(EncoderLock());
    stbi_flip_vertically_on_write(0);
    stbi_write_png_to_func(Append, &outPng, outWidth, outHeight, 3, scaled.data(), outWidth * 3);
    return !outPng.empty();
}

bool EncodeShrunkJpeg(const std::vector<unsigned char>& bottomUpRgb, int width, int height, int maxWidth,
                      int quality, std::vector<unsigned char>& outJpeg, int& outWidth, int& outHeight)
{
    outJpeg.clear();
    std::vector<unsigned char> scaled;
    if (!ShrinkRgb(bottomUpRgb, width, height, maxWidth, scaled, outWidth, outHeight))
    {
        return false;
    }

    // A frame is encoded on the agent server's thread (/frame); stb's flip is one setting for the process, so the
    // two encoders here take turns with it. (/screenshot's own PNG, on the main thread, sets it apart: a frame
    // asked for in the very moment of a whole-window screenshot may come out upside down, once.)
    std::lock_guard<std::mutex> guard(EncoderLock());
    stbi_flip_vertically_on_write(0);
    stbi_write_jpg_to_func(Append, &outJpeg, outWidth, outHeight, 3, scaled.data(), std::clamp(quality, 1, 100));
    return !outJpeg.empty();
}
