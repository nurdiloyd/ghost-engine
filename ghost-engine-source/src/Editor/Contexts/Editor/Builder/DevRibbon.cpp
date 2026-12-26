#include "Contexts/Editor/Builder/DevRibbon.h"

#include "Infrastructure/SaveFiles.h"

// The runtime's own copy is not one it hands out.
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "Plugins/stb_image_write.h"

#include <algorithm>
#include <cmath>

namespace
{
    // The ribbon's height, and how far its middle stands in from the two sides
    // of the corner it crosses, as shares of the picture's shorter side. On an
    // icon it is as large as its word needs to be read at 32 pixels; a cover is
    // seen larger, and has a face or a title to keep clear of. A banner, such as
    // the wide picture of Steam's library, loses its upper and lower edges to
    // the window it is shown in, so its word stands further in.
    struct Proportions
    {
        double height;
        double inset;
    };
    constexpr Proportions kOnIcon = {0.25, 0.23};
    constexpr Proportions kOnCover = {0.20, 0.18};
    constexpr Proportions kOnBanner = {0.20, 0.25};
    // How much longer than its shorter side a picture is that is no icon any
    // more, and one that is a banner.
    constexpr double kCoverRatio = 1.1;
    constexpr double kBannerRatio = 2.5;
    // How many points across and down a pixel are looked at for its share of
    // the ribbon.
    constexpr int kPointsAcrossPixel = 4;
    // A pixel is a part of what is drawn from this much of it on.
    constexpr uint8_t kDrawnAlpha = 128;

    struct Colour
    {
        double channels[3] = {0.0, 0.0, 0.0};
    };

    // The band made `height` high, each pixel the average of what it covers,
    // so that a small icon's ribbon is not a few of the drawing's pixels
    // picked out. One no larger than asked for is left as it is.
    IconFile::Picture BandOfHeight(const IconFile::Picture& band, int height)
    {
        if (height >= band.height)
        {
            return band;
        }
        IconFile::Picture result;
        result.height = height;
        result.width = std::max(1, static_cast<int>(std::lround(static_cast<double>(band.width) * height / band.height)));
        result.pixels.assign(static_cast<size_t>(result.width) * result.height * 4, 255);
        const double stepX = static_cast<double>(band.width) / result.width;
        const double stepY = static_cast<double>(band.height) / result.height;
        for (int row = 0; row < result.height; row++)
        {
            const double top = row * stepY;
            const double bottom = std::min(top + stepY, static_cast<double>(band.height));
            for (int column = 0; column < result.width; column++)
            {
                const double left = column * stepX;
                const double right = std::min(left + stepX, static_cast<double>(band.width));
                Colour colour;
                double weights = 0.0;
                for (int y = static_cast<int>(top); y < band.height && y < bottom; y++)
                {
                    const double coveredY = std::min(bottom, y + 1.0) - std::max(top, static_cast<double>(y));
                    for (int x = static_cast<int>(left); x < band.width && x < right; x++)
                    {
                        const double coveredX = std::min(right, x + 1.0) - std::max(left, static_cast<double>(x));
                        const uint8_t* pixel = &band.pixels[(static_cast<size_t>(y) * band.width + x) * 4];
                        for (int channel = 0; channel < 3; channel++)
                        {
                            colour.channels[channel] += pixel[channel] * coveredX * coveredY;
                        }
                        weights += coveredX * coveredY;
                    }
                }
                uint8_t* pixel = &result.pixels[(static_cast<size_t>(row) * result.width + column) * 4];
                for (int channel = 0; channel < 3; channel++)
                {
                    pixel[channel] = static_cast<uint8_t>(std::lround(colour.channels[channel] / weights));
                }
            }
        }
        return result;
    }

    // The band's colour at a point of it, between its pixels; past either end
    // the end's own, so the ribbon is as long as the corner asks.
    Colour ColourAt(const IconFile::Picture& band, double x, double y)
    {
        const double column = std::clamp(x - 0.5, 0.0, band.width - 1.0);
        const double row = std::clamp(y - 0.5, 0.0, band.height - 1.0);
        const int left = static_cast<int>(column);
        const int top = static_cast<int>(row);
        const int right = std::min(left + 1, band.width - 1);
        const int bottom = std::min(top + 1, band.height - 1);
        const double shareX = column - left;
        const double shareY = row - top;
        const auto pixelAt = [&band](int pixelColumn, int pixelRow)
        {
            return &band.pixels[(static_cast<size_t>(pixelRow) * band.width + pixelColumn) * 4];
        };
        Colour colour;
        for (int channel = 0; channel < 3; channel++)
        {
            const double above = pixelAt(left, top)[channel] * (1.0 - shareX) + pixelAt(right, top)[channel] * shareX;
            const double below =
                pixelAt(left, bottom)[channel] * (1.0 - shareX) + pixelAt(right, bottom)[channel] * shareX;
            colour.channels[channel] = above * (1.0 - shareY) + below * shareY;
        }
        return colour;
    }

    // What is drawn of a picture: the smallest box with every pixel of it that
    // is not clear, the right and bottom sides one past the last.
    struct Box
    {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
    };

    Box DrawnBox(const IconFile::Picture& picture)
    {
        Box box = {picture.width, picture.height, 0, 0};
        for (int row = 0; row < picture.height; row++)
        {
            for (int column = 0; column < picture.width; column++)
            {
                if (picture.pixels[(static_cast<size_t>(row) * picture.width + column) * 4 + 3] < kDrawnAlpha)
                {
                    continue;
                }
                box.left = std::min(box.left, column);
                box.top = std::min(box.top, row);
                box.right = std::max(box.right, column + 1);
                box.bottom = std::max(box.bottom, row + 1);
            }
        }
        return box.right > box.left ? box : Box{0, 0, picture.width, picture.height};
    }

    bool ReadBand(IconFile::Picture& band, std::string& outReason)
    {
        if (!IconFile::ReadPicture(DevRibbon::BandFile, band, outReason))
        {
            outReason = "this editor's DEV ribbon (" + std::string(DevRibbon::BandFile) + ") cannot be used: " +
                        outReason;
            return false;
        }
        return true;
    }

    const Proportions& ProportionsFor(double longer, double shorter)
    {
        if (longer > shorter * kBannerRatio)
        {
            return kOnBanner;
        }
        return longer > shorter * kCoverRatio ? kOnCover : kOnIcon;
    }

    void LayBandOver(IconFile::Picture& picture, const IconFile::Picture& wholeBand)
    {
        const Box box = DrawnBox(picture);
        const double width = box.right - box.left;
        const double height = box.bottom - box.top;
        const double shorter = std::min(width, height);
        const Proportions& proportions = ProportionsFor(std::max(width, height), shorter);
        const double ribbonHeight = shorter * proportions.height;
        const double middleX = box.right - shorter * proportions.inset;
        const double middleY = box.bottom - shorter * proportions.inset;

        const IconFile::Picture band = BandOfHeight(
            wholeBand, std::max(1, static_cast<int>(std::ceil(ribbonHeight * kPointsAcrossPixel / 2.0))));
        const double scale = band.height / ribbonHeight;
        const double slant = std::sqrt(0.5);
        constexpr int kPoints = kPointsAcrossPixel * kPointsAcrossPixel;
        for (int row = box.top; row < box.bottom; row++)
        {
            for (int column = box.left; column < box.right; column++)
            {
                Colour colour;
                int covered = 0;
                for (int point = 0; point < kPoints; point++)
                {
                    const double x = column + (point % kPointsAcrossPixel + 0.5) / kPointsAcrossPixel - middleX;
                    const double y = row + (point / kPointsAcrossPixel + 0.5) / kPointsAcrossPixel - middleY;
                    // The ribbon climbs to the right: along it is right and up,
                    // down across it is right and down.
                    const double along = (x - y) * slant * scale + band.width / 2.0;
                    const double across = (x + y) * slant * scale + band.height / 2.0;
                    if (across < 0.0 || across >= band.height)
                    {
                        continue;
                    }
                    const Colour at = ColourAt(band, along, across);
                    for (int channel = 0; channel < 3; channel++)
                    {
                        colour.channels[channel] += at.channels[channel];
                    }
                    covered++;
                }
                if (covered == 0)
                {
                    continue;
                }
                uint8_t* pixel = &picture.pixels[(static_cast<size_t>(row) * picture.width + column) * 4];
                const double share = static_cast<double>(covered) / kPoints;
                const double kept = pixel[3] / 255.0 * (1.0 - share);
                for (int channel = 0; channel < 3; channel++)
                {
                    const double mixed =
                        (colour.channels[channel] / covered * share + pixel[channel] * kept) / (share + kept);
                    pixel[channel] = static_cast<uint8_t>(std::lround(std::min(mixed, 255.0)));
                }
                pixel[3] = static_cast<uint8_t>(std::lround((share + kept) * 255.0));
            }
        }
    }

    void Append(void* context, void* data, int size)
    {
        static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size));
    }
}

bool DevRibbon::LayOver(IconFile::Picture& picture, std::string& outReason)
{
    IconFile::Picture band;
    if (!ReadBand(band, outReason))
    {
        return false;
    }
    LayBandOver(picture, band);
    return true;
}

bool DevRibbon::MarkIcon(const std::vector<uint8_t>& icon, std::vector<uint8_t>& outIcon, std::string& outReason)
{
    IconFile::Picture band;
    std::vector<IconFile::Picture> pictures;
    if (!ReadBand(band, outReason) || !IconFile::ReadPictures(icon, pictures, outReason))
    {
        return false;
    }
    for (IconFile::Picture& picture : pictures)
    {
        LayBandOver(picture, band);
    }
    outIcon = IconFile::Make(pictures);
    return true;
}

bool DevRibbon::MarkFile(const std::string& path, const std::string& outPath, std::string& outReason)
{
    std::string text;
    if (!SaveFiles::Read(path, text))
    {
        outReason = "the file is not there";
        return false;
    }
    std::string marked;
    const std::vector<uint8_t> bytes(text.begin(), text.end());
    std::vector<IconFile::Entry> entries;
    std::string noIcon;
    if (IconFile::ReadEntries(bytes, entries, noIcon))
    {
        std::vector<uint8_t> icon;
        if (!MarkIcon(bytes, icon, outReason))
        {
            return false;
        }
        marked.assign(icon.begin(), icon.end());
    }
    else
    {
        IconFile::Picture picture;
        if (!IconFile::ReadPicture(path, picture, outReason) || !LayOver(picture, outReason))
        {
            return false;
        }
        if (stbi_write_png_to_func(Append, &marked, picture.width, picture.height, 4, picture.pixels.data(),
                                   picture.width * 4) == 0)
        {
            outReason = "the picture could not be written as a PNG";
            return false;
        }
    }
    return SaveFiles::WriteAtomically(outPath, marked, 0, outReason);
}
