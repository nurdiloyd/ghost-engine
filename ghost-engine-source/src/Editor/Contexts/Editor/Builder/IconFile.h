#pragma once

#include <cstdint>
#include <string>
#include <vector>

// A Windows icon file (.ico), read and made, on any platform: its bytes as
// they are on disk. A game's icon is one (the manifest's "icon"), which an
// export puts into the game's executable (ExecutableResources).
//
// Threading: any thread; it keeps nothing and logs nothing.
class IconFile
{
public:
    // One of the pictures an icon file holds: where its entry in the list is
    // (an entry's first twelve bytes are the same in an executable), and
    // where its own bytes are.
    struct Entry
    {
        size_t entryOffset = 0;
        size_t offset = 0;
        size_t length = 0;
    };

    // Pixels as they are drawn: RGBA rows, the top one first, the alpha not
    // multiplied in.
    struct Picture
    {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> pixels;
    };

    static constexpr size_t HeaderSize = 6;
    static constexpr size_t EntrySize = 16;

    // The icon's pictures. False with the reason when the bytes are no icon
    // or one that is cut short.
    static bool ReadEntries(const std::vector<uint8_t>& icon, std::vector<Entry>& outEntries, std::string& outReason);

    // The icon a file gives: its own bytes when it is an icon already, or one
    // made of a picture (PNG or JPEG), at the sizes Windows asks for up to the
    // picture's own, and which of the two it was. A picture that is not square
    // stands in the middle of a clear square. `path` is UTF-8.
    static bool ReadOrMake(const std::string& path, std::vector<uint8_t>& outIcon, bool& outIsMade,
                           std::string& outReason);

    // A PNG or JPEG picture's pixels. `path` is UTF-8.
    static bool ReadPicture(const std::string& path, Picture& outPicture, std::string& outReason);

    // Every picture the icon holds that this reads, in the file's order; false
    // when that is none of them. Make is the way back: an icon of these
    // pictures as they stand, each square and 256 pixels at the most.
    static bool ReadPictures(const std::vector<uint8_t>& icon, std::vector<Picture>& outPictures,
                             std::string& outReason);
    static std::vector<uint8_t> Make(const std::vector<Picture>& pictures);

    // How the icon looks at `size` pixels: its picture of that size, or the
    // next larger one made smaller. False for one kept in a form this does not
    // read (a palette's colours), which Windows shows all the same.
    static bool Draw(const std::vector<uint8_t>& icon, int size, Picture& outPicture);
};
