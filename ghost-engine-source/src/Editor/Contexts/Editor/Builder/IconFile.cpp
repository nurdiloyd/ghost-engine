#include "Contexts/Editor/Builder/IconFile.h"

#include "Infrastructure/SaveFiles.h"
#include <stb/stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
    // An entry: the width and height in a byte each (0 is 256), the colours of
    // a palette, a byte kept at 0, the planes and the bits of a pixel in two
    // bytes each, then the picture's length and offset in four.
    constexpr size_t kLengthInEntry = 8;
    constexpr size_t kOffsetInEntry = 12;
    // A bitmap's own header, and the bits of a row's mask in whole words.
    constexpr size_t kBitmapHeaderSize = 40;

    // Every size Windows asks for at 100 to 200 % scaling, from the title bar
    // to Explorer's largest view.
    const int kSizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    constexpr int kLargest = 256;
    // Smaller than this there is nothing for Explorer's ordinary view, larger
    // is a picture nobody means for an icon.
    constexpr int kSmallestPicture = 64;
    constexpr int kLargestPicture = 4096;

    uint32_t ReadNumber(const std::vector<uint8_t>& bytes, size_t offset, size_t count)
    {
        uint32_t value = 0;
        for (size_t index = 0; index < count; index++)
        {
            value |= static_cast<uint32_t>(bytes[offset + index]) << (8 * index);
        }
        return value;
    }

    void AppendNumber(std::vector<uint8_t>& bytes, uint32_t value, size_t count)
    {
        for (size_t index = 0; index < count; index++)
        {
            bytes.push_back(static_cast<uint8_t>((value >> (8 * index)) & 0xFF));
        }
    }

    size_t MaskRowBytes(int width)
    {
        return static_cast<size_t>((width + 31) / 32) * 4;
    }

    // `source` made `size` across, each pixel the average of what it covers,
    // by its coverage: a clear pixel's colour counts for nothing. A picture
    // that is not square is centred in a clear square.
    IconFile::Picture Shrunk(const IconFile::Picture& source, int size)
    {
        const int side = std::max(source.width, source.height);
        const int marginX = (side - source.width) / 2;
        const int marginY = (side - source.height) / 2;
        const double step = static_cast<double>(side) / size;

        IconFile::Picture result;
        result.width = size;
        result.height = size;
        result.pixels.assign(static_cast<size_t>(size) * size * 4, 0);
        for (int row = 0; row < size; row++)
        {
            const double top = row * step;
            const double bottom = top + step;
            for (int column = 0; column < size; column++)
            {
                const double left = column * step;
                const double right = left + step;
                double colour[3] = {0.0, 0.0, 0.0};
                double alpha = 0.0;
                for (int y = static_cast<int>(top); y < side && y < bottom; y++)
                {
                    const int sourceY = y - marginY;
                    if (sourceY < 0 || sourceY >= source.height)
                    {
                        continue;
                    }
                    const double coveredY = std::min(bottom, y + 1.0) - std::max(top, static_cast<double>(y));
                    for (int x = static_cast<int>(left); x < side && x < right; x++)
                    {
                        const int sourceX = x - marginX;
                        if (sourceX < 0 || sourceX >= source.width)
                        {
                            continue;
                        }
                        const double coveredX = std::min(right, x + 1.0) - std::max(left, static_cast<double>(x));
                        const uint8_t* pixel =
                            &source.pixels[(static_cast<size_t>(sourceY) * source.width + sourceX) * 4];
                        const double weight = coveredX * coveredY * pixel[3];
                        for (int channel = 0; channel < 3; channel++)
                        {
                            colour[channel] += pixel[channel] * weight;
                        }
                        alpha += weight;
                    }
                }
                uint8_t* pixel = &result.pixels[(static_cast<size_t>(row) * size + column) * 4];
                if (alpha > 0.0)
                {
                    for (int channel = 0; channel < 3; channel++)
                    {
                        pixel[channel] = static_cast<uint8_t>(std::lround(colour[channel] / alpha));
                    }
                    pixel[3] = static_cast<uint8_t>(std::lround(alpha / (step * step)));
                }
            }
        }
        return result;
    }

    // A picture as an icon keeps it: a bitmap's header, which counts the mask
    // as as many rows again, its rows from the bottom up, and the mask, a bit
    // for each clear pixel, for a reader that knows no alpha.
    std::vector<uint8_t> BitmapBytes(const IconFile::Picture& picture)
    {
        const size_t maskRowBytes = MaskRowBytes(picture.width);
        std::vector<uint8_t> bytes;
        AppendNumber(bytes, static_cast<uint32_t>(kBitmapHeaderSize), 4);
        AppendNumber(bytes, static_cast<uint32_t>(picture.width), 4);
        AppendNumber(bytes, static_cast<uint32_t>(picture.height * 2), 4);
        AppendNumber(bytes, 1, 2);
        AppendNumber(bytes, 32, 2);
        AppendNumber(bytes, 0, 4);
        AppendNumber(bytes, static_cast<uint32_t>(picture.pixels.size() + maskRowBytes * picture.height), 4);
        bytes.resize(kBitmapHeaderSize, 0);
        for (int row = picture.height - 1; row >= 0; row--)
        {
            for (int column = 0; column < picture.width; column++)
            {
                const uint8_t* pixel = &picture.pixels[(static_cast<size_t>(row) * picture.width + column) * 4];
                bytes.push_back(pixel[2]);
                bytes.push_back(pixel[1]);
                bytes.push_back(pixel[0]);
                bytes.push_back(pixel[3]);
            }
        }
        for (int row = picture.height - 1; row >= 0; row--)
        {
            std::vector<uint8_t> mask(maskRowBytes, 0);
            for (int column = 0; column < picture.width; column++)
            {
                if (picture.pixels[(static_cast<size_t>(row) * picture.width + column) * 4 + 3] == 0)
                {
                    mask[static_cast<size_t>(column) / 8] |= static_cast<uint8_t>(0x80 >> (column % 8));
                }
            }
            bytes.insert(bytes.end(), mask.begin(), mask.end());
        }
        return bytes;
    }

    std::vector<uint8_t> IconOf(const IconFile::Picture& source)
    {
        // The largest first and the others from it: they are averages of the
        // same pixels, and a large picture is gone through once.
        const int side = std::max(source.width, source.height);
        const IconFile::Picture largest = Shrunk(source, std::min(side, kLargest));
        std::vector<IconFile::Picture> pictures;
        for (int size : kSizes)
        {
            if (size <= largest.width)
            {
                pictures.push_back(size == largest.width ? largest : Shrunk(largest, size));
            }
        }

        return IconFile::Make(pictures);
    }

    bool Decode(const uint8_t* bytes, size_t length, IconFile::Picture& outPicture)
    {
        int channels = 0;
        unsigned char* pixels = stbi_load_from_memory(bytes, static_cast<int>(length), &outPicture.width,
                                                      &outPicture.height, &channels, 4);
        if (pixels == nullptr)
        {
            return false;
        }
        outPicture.pixels.assign(pixels, pixels + static_cast<size_t>(outPicture.width) * outPicture.height * 4);
        stbi_image_free(pixels);
        return true;
    }

    // An icon's picture: a PNG, or a bitmap of 24 or 32 bits a pixel. One of
    // 32 bits with no alpha anywhere, and every one of 24, is clear where its
    // mask says.
    bool DecodeEntry(const std::vector<uint8_t>& icon, const IconFile::Entry& entry, IconFile::Picture& outPicture)
    {
        const uint8_t pngSignature[] = {0x89, 'P', 'N', 'G'};
        if (entry.length >= sizeof(pngSignature) &&
            std::memcmp(icon.data() + entry.offset, pngSignature, sizeof(pngSignature)) == 0)
        {
            return Decode(icon.data() + entry.offset, entry.length, outPicture);
        }
        if (entry.length < kBitmapHeaderSize || ReadNumber(icon, entry.offset, 4) != kBitmapHeaderSize)
        {
            return false;
        }
        const int width = static_cast<int>(ReadNumber(icon, entry.offset + 4, 4));
        const int height = static_cast<int>(ReadNumber(icon, entry.offset + 8, 4)) / 2;
        const uint32_t bits = ReadNumber(icon, entry.offset + 14, 2);
        const uint32_t compression = ReadNumber(icon, entry.offset + 16, 4);
        if (width <= 0 || height <= 0 || width > 1024 || height > 1024 || (bits != 24 && bits != 32) ||
            compression != 0)
        {
            return false;
        }
        const size_t pixelBytes = bits / 8;
        const size_t rowBytes = (static_cast<size_t>(width) * pixelBytes + 3) / 4 * 4;
        const size_t maskRowBytes = MaskRowBytes(width);
        if (entry.length < kBitmapHeaderSize + rowBytes * height)
        {
            return false;
        }
        const bool hasMask = entry.length >= kBitmapHeaderSize + (rowBytes + maskRowBytes) * height;

        outPicture.width = width;
        outPicture.height = height;
        outPicture.pixels.assign(static_cast<size_t>(width) * height * 4, 255);
        const uint8_t* rows = icon.data() + entry.offset + kBitmapHeaderSize;
        const uint8_t* mask = rows + rowBytes * height;
        bool hasAlpha = false;
        for (int row = 0; row < height; row++)
        {
            const uint8_t* source = rows + rowBytes * (height - 1 - row);
            for (int column = 0; column < width; column++)
            {
                uint8_t* pixel = &outPicture.pixels[(static_cast<size_t>(row) * width + column) * 4];
                const uint8_t* from = source + column * pixelBytes;
                pixel[0] = from[2];
                pixel[1] = from[1];
                pixel[2] = from[0];
                if (bits == 32)
                {
                    pixel[3] = from[3];
                    hasAlpha = hasAlpha || from[3] != 0;
                }
            }
        }
        for (int row = 0; row < height && !hasAlpha; row++)
        {
            for (int column = 0; column < width; column++)
            {
                const uint8_t maskByte = hasMask ? mask[maskRowBytes * (height - 1 - row) + column / 8] : 0;
                const bool isClear = (maskByte & (0x80 >> (column % 8))) != 0;
                outPicture.pixels[(static_cast<size_t>(row) * width + column) * 4 + 3] = isClear ? 0 : 255;
            }
        }
        return true;
    }
}

bool IconFile::ReadEntries(const std::vector<uint8_t>& icon, std::vector<Entry>& outEntries, std::string& outReason)
{
    outEntries.clear();
    const bool isIcon = icon.size() >= HeaderSize && ReadNumber(icon, 0, 2) == 0 && ReadNumber(icon, 2, 2) == 1;
    const size_t count = isIcon ? ReadNumber(icon, 4, 2) : 0;
    if (count == 0 || icon.size() < HeaderSize + count * EntrySize)
    {
        outReason = "the file is not a Windows icon (.ico)";
        return false;
    }
    for (size_t index = 0; index < count; index++)
    {
        Entry entry;
        entry.entryOffset = HeaderSize + index * EntrySize;
        entry.length = ReadNumber(icon, entry.entryOffset + kLengthInEntry, 4);
        entry.offset = ReadNumber(icon, entry.entryOffset + kOffsetInEntry, 4);
        if (entry.length == 0 || entry.offset > icon.size() || entry.length > icon.size() - entry.offset)
        {
            outReason = "the icon file is cut short";
            outEntries.clear();
            return false;
        }
        outEntries.push_back(entry);
    }
    return true;
}

bool IconFile::ReadOrMake(const std::string& path, std::vector<uint8_t>& outIcon, bool& outIsMade,
                          std::string& outReason)
{
    outIsMade = false;
    std::string text;
    if (!SaveFiles::Read(path, text))
    {
        outReason = "the file is not there";
        return false;
    }
    std::vector<uint8_t> bytes(text.begin(), text.end());

    // By what it holds, not by its name: a PNG is often called .ico.
    int width = 0;
    int height = 0;
    int channels = 0;
    if (stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels) == 0)
    {
        std::vector<Entry> entries;
        if (!ReadEntries(bytes, entries, outReason))
        {
            const bool isIcon = bytes.size() >= HeaderSize && ReadNumber(bytes, 0, 4) == 0x00010000;
            if (!isIcon)
            {
                outReason = "it is neither an icon (.ico) nor a PNG or JPEG picture";
            }
            return false;
        }
        outIcon = std::move(bytes);
        return true;
    }
    const std::string measured = std::to_string(width) + " by " + std::to_string(height) + " pixels";
    if (std::max(width, height) < kSmallestPicture)
    {
        outReason = "the picture is " + measured + ", and an icon needs " + std::to_string(kSmallestPicture) +
                    " or more";
        return false;
    }
    if (std::max(width, height) > kLargestPicture)
    {
        outReason = "the picture is " + measured + ", larger than " + std::to_string(kLargestPicture);
        return false;
    }
    Picture picture;
    if (!Decode(bytes.data(), bytes.size(), picture))
    {
        outReason = "the picture could not be read";
        return false;
    }
    outIcon = IconOf(picture);
    outIsMade = true;
    return true;
}

bool IconFile::ReadPicture(const std::string& path, Picture& outPicture, std::string& outReason)
{
    std::string text;
    if (!SaveFiles::Read(path, text))
    {
        outReason = "the file is not there";
        return false;
    }
    if (!Decode(reinterpret_cast<const uint8_t*>(text.data()), text.size(), outPicture))
    {
        outReason = "the file is neither a PNG nor a JPEG picture";
        return false;
    }
    return true;
}

bool IconFile::ReadPictures(const std::vector<uint8_t>& icon, std::vector<Picture>& outPictures,
                            std::string& outReason)
{
    outPictures.clear();
    std::vector<Entry> entries;
    if (!ReadEntries(icon, entries, outReason))
    {
        return false;
    }
    for (const Entry& entry : entries)
    {
        Picture picture;
        if (DecodeEntry(icon, entry, picture))
        {
            outPictures.push_back(std::move(picture));
        }
    }
    if (outPictures.empty())
    {
        outReason = "the icon's pictures are kept in a form this editor does not read";
        return false;
    }
    return true;
}

std::vector<uint8_t> IconFile::Make(const std::vector<Picture>& pictures)
{
    std::vector<uint8_t> icon;
    AppendNumber(icon, 0, 2);
    AppendNumber(icon, 1, 2);
    AppendNumber(icon, static_cast<uint32_t>(pictures.size()), 2);
    std::vector<uint8_t> bodies;
    const size_t bodiesOffset = HeaderSize + pictures.size() * EntrySize;
    for (const Picture& picture : pictures)
    {
        const std::vector<uint8_t> body = BitmapBytes(picture);
        AppendNumber(icon, static_cast<uint32_t>(picture.width % 256), 1);
        AppendNumber(icon, static_cast<uint32_t>(picture.height % 256), 1);
        AppendNumber(icon, 0, 2);
        AppendNumber(icon, 1, 2);
        AppendNumber(icon, 32, 2);
        AppendNumber(icon, static_cast<uint32_t>(body.size()), 4);
        AppendNumber(icon, static_cast<uint32_t>(bodiesOffset + bodies.size()), 4);
        bodies.insert(bodies.end(), body.begin(), body.end());
    }
    icon.insert(icon.end(), bodies.begin(), bodies.end());
    return icon;
}

bool IconFile::Draw(const std::vector<uint8_t>& icon, int size, Picture& outPicture)
{
    std::vector<Entry> entries;
    std::string reason;
    if (!ReadEntries(icon, entries, reason))
    {
        return false;
    }
    // The smallest that is large enough, else the largest there is.
    bool isFound = false;
    Picture best;
    for (const Entry& entry : entries)
    {
        Picture picture;
        if (!DecodeEntry(icon, entry, picture))
        {
            continue;
        }
        const bool isEnough = picture.width >= size;
        const bool isBestEnough = isFound && best.width >= size;
        const bool isBetter = !isFound || (isEnough && (!isBestEnough || picture.width < best.width)) ||
                              (!isEnough && !isBestEnough && picture.width > best.width);
        if (isBetter)
        {
            best = std::move(picture);
            isFound = true;
        }
    }
    if (!isFound)
    {
        return false;
    }
    outPicture = best.width > size || best.width != best.height ? Shrunk(best, std::min(size, best.width))
                                                                : std::move(best);
    return true;
}
