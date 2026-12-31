#include "Contexts/Game/GroundLayerMarkPairs.h"

#include <cstddef>
#include <cstring>
#include <vector>

namespace
{
    // A mark's 0 to 255 as a signed byte's 0 to 127, the most still 1 (E91).
    std::uint8_t HalvedMark(std::uint8_t mark)
    {
        return static_cast<std::uint8_t>((static_cast<int>(mark) * 127 + 127) / 255);
    }
}

void PairGroundLayerMarks(const std::uint8_t* marks, const std::uint8_t* pressed, int side,
                          const GroundLayerRectangle& rectangle, std::uint8_t* outPairs)
{
    const std::size_t width = static_cast<std::size_t>(rectangle.maxX - rectangle.minX + 1);
    std::uint8_t* to = outPairs;
    for (int row = rectangle.minZ; row <= rectangle.maxZ; row++)
    {
        const std::size_t offset =
            static_cast<std::size_t>(row) * static_cast<std::size_t>(side) + static_cast<std::size_t>(rectangle.minX);
        if (marks != nullptr && pressed != nullptr)
        {
            const std::uint8_t* markRow = marks + offset;
            const std::uint8_t* pressedRow = pressed + offset;
            for (std::size_t column = 0; column < width; column++)
            {
                to[2 * column] = HalvedMark(markRow[column]);
                to[2 * column + 1] = pressedRow[column];
            }
        }
        else if (marks != nullptr || pressed != nullptr)
        {
            // One of the two, the other none.
            const std::uint8_t* kept = (marks != nullptr) ? marks + offset : pressed + offset;
            const std::size_t at = (marks != nullptr) ? 0 : 1;
            std::memset(to, 0, 2 * width);
            for (std::size_t column = 0; column < width; column++)
            {
                to[2 * column + at] = (at == 0) ? HalvedMark(kept[column]) : kept[column];
            }
        }
        else
        {
            std::memset(to, 0, 2 * width);
        }
        to += 2 * width;
    }
}

void WeaveGroundLayerMarks(const std::uint8_t* marks, const std::uint8_t* pressed, const std::uint8_t* fresh,
                           const std::uint8_t* depths, int side, const GroundLayerRectangle& rectangle,
                           std::uint8_t* outFours)
{
    const std::size_t width = static_cast<std::size_t>(rectangle.maxX - rectangle.minX + 1);
    // A grid the chunk keeps none of is read as a row of none.
    const std::vector<std::uint8_t> none(width, 0);
    std::uint8_t* to = outFours;
    for (int row = rectangle.minZ; row <= rectangle.maxZ; row++)
    {
        const std::size_t offset =
            static_cast<std::size_t>(row) * static_cast<std::size_t>(side) + static_cast<std::size_t>(rectangle.minX);
        const std::uint8_t* markRow = (marks != nullptr) ? marks + offset : none.data();
        const std::uint8_t* pressedRow = (pressed != nullptr) ? pressed + offset : none.data();
        const std::uint8_t* freshRow = (fresh != nullptr) ? fresh + offset : none.data();
        const std::uint8_t* depthRow = (depths != nullptr) ? depths + offset : none.data();
        for (std::size_t column = 0; column < width; column++)
        {
            to[4 * column] = HalvedMark(markRow[column]);
            to[4 * column + 1] = pressedRow[column];
            to[4 * column + 2] = HalvedMark(freshRow[column]);
            to[4 * column + 3] = HalvedMark(depthRow[column]);
        }
        to += 4 * width;
    }
}
