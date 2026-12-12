#include "Text/GlyphAtlas.h"

#include <algorithm>

namespace GhostText
{
    namespace
    {
        // The bake. A glyph is rasterised at a LINE of 32 pixels (ascent to
        // descent), which leaves a lower-case letter about 15 pixels high: enough
        // detail for the shader to rebuild its outline at any size from the
        // field, where a smaller bake rounds off the corners of a bold face.
        constexpr int kLinePixels = 32;
        // Pixels of field around each outline. The shader reads the edge from
        // the field's slope, so at least two pixels are needed either side at
        // the smallest a text is drawn; four leave room for a text seen from
        // far away, where the atlas is sampled coarsely.
        constexpr int kPadding = 4;
        // The outline is mid-grey, and the field reaches 0 (outside) or 255
        // (inside) at the padding's distance: the whole byte spent on the four
        // pixels that matter.
        constexpr unsigned char kEdgeValue = 128;
        constexpr float kDistanceScale = static_cast<float>(kEdgeValue) / static_cast<float>(kPadding);
        // A pixel of nothing between neighbours, so linear filtering at a
        // glyph's border never reads its neighbour's field.
        constexpr int kGutter = 1;

        constexpr int kStartingSize = 1024;
        constexpr int kLargestSize = 4096;
    }

    GlyphAtlas::GlyphAtlas(const Font& font) : font(font)
    {
    }

    GlyphAtlas::~GlyphAtlas()
    {
        Release();
    }

    float GlyphAtlas::EdgeValue()
    {
        return static_cast<float>(kEdgeValue) / 255.0f;
    }

    float GlyphAtlas::FieldPerLine()
    {
        return static_cast<float>(kLinePixels) * kDistanceScale / 255.0f;
    }

    float GlyphAtlas::MostSoftness()
    {
        return static_cast<float>(kPadding) / static_cast<float>(kLinePixels);
    }

    void GlyphAtlas::Release()
    {
        if (texture != 0)
        {
            glDeleteTextures(1, &texture);
            texture = 0;
        }
        size = 0;
        shelfX = 0;
        shelfY = 0;
        shelfHeight = 0;
        baked.clear();
        cells.clear();
    }

    const GlyphCell& GlyphAtlas::Cell(int glyph) const
    {
        auto found = cells.find(glyph);
        if (found == cells.end())
        {
            return emptyCell;
        }
        return found->second;
    }

    void GlyphAtlas::EnsureCells(const std::vector<int>& glyphs)
    {
        if (!font.IsLoaded())
        {
            return;
        }
        if (texture == 0)
        {
            size = kStartingSize;
            Allocate();
        }

        float pixelsPerUnit = static_cast<float>(kLinePixels) / font.LineUnits();
        for (int glyph : glyphs)
        {
            if (cells.count(glyph) > 0)
            {
                continue;
            }

            BakedGlyph glyphToBake;
            glyphToBake.glyph = glyph;
            font.RasterizeSdf(glyph, pixelsPerUnit, kPadding, kEdgeValue, kDistanceScale, glyphToBake.bitmap);

            // A glyph with nothing to draw takes no room, and still has a
            // cell, so it is not rasterised again.
            if (glyphToBake.bitmap.width == 0 || glyphToBake.bitmap.height == 0)
            {
                cells[glyph] = GlyphCell();
                continue;
            }

            bool isPlaced = Place(glyphToBake.bitmap.width, glyphToBake.bitmap.height, glyphToBake.atlasX,
                                  glyphToBake.atlasY);
            while (!isPlaced && Grow())
            {
                isPlaced = Place(glyphToBake.bitmap.width, glyphToBake.bitmap.height, glyphToBake.atlasX,
                                 glyphToBake.atlasY);
            }
            if (!isPlaced)
            {
                hasOverflowed = true;
                cells[glyph] = GlyphCell();
                continue;
            }

            baked.push_back(std::move(glyphToBake));
            Upload(baked.back());
            UpdateCell(baked.back());
        }
    }

    bool GlyphAtlas::Place(int width, int height, int& outX, int& outY)
    {
        int paddedWidth = width + kGutter;
        int paddedHeight = height + kGutter;
        if (paddedWidth > size || paddedHeight > size)
        {
            return false;
        }

        // The next shelf when this one has no room left across.
        if (shelfX + paddedWidth > size)
        {
            shelfY += shelfHeight;
            shelfX = 0;
            shelfHeight = 0;
        }
        if (shelfY + paddedHeight > size)
        {
            return false;
        }

        outX = shelfX;
        outY = shelfY;
        shelfX += paddedWidth;
        shelfHeight = std::max(shelfHeight, paddedHeight);
        return true;
    }

    void GlyphAtlas::Allocate()
    {
        if (texture == 0)
        {
            glGenTextures(1, &texture);
        }
        std::vector<unsigned char> nothing(static_cast<size_t>(size) * static_cast<size_t>(size), 0);
        glBindTexture(GL_TEXTURE_2D, texture);
        GLint previousAlignment = 4;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, size, size, 0, GL_RED, GL_UNSIGNED_BYTE, nothing.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
        // Linear and no mipmaps: the field is meant to be interpolated, and a
        // mip of a distance field is a blurrier distance field the fwidth edge
        // already accounts for.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void GlyphAtlas::Upload(const BakedGlyph& glyph)
    {
        glBindTexture(GL_TEXTURE_2D, texture);
        GLint previousAlignment = 4;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, glyph.atlasX, glyph.atlasY, glyph.bitmap.width, glyph.bitmap.height, GL_RED,
                        GL_UNSIGNED_BYTE, glyph.bitmap.distances.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void GlyphAtlas::UpdateCell(const BakedGlyph& glyph)
    {
        // The bitmap's pixels as line units about the pen: stb_truetype's y
        // runs down from the baseline, the line's runs up. The bitmap's top
        // row was uploaded first, at the texture's lower v.
        const GlyphBitmap& bitmap = glyph.bitmap;
        float linePixels = static_cast<float>(kLinePixels);
        float atlasSize = static_cast<float>(size);

        GlyphCell cell;
        cell.isEmpty = false;
        cell.left = static_cast<float>(bitmap.offsetX) / linePixels;
        cell.right = static_cast<float>(bitmap.offsetX + bitmap.width) / linePixels;
        cell.top = -static_cast<float>(bitmap.offsetY) / linePixels;
        cell.bottom = -static_cast<float>(bitmap.offsetY + bitmap.height) / linePixels;
        cell.uLeft = static_cast<float>(glyph.atlasX) / atlasSize;
        cell.uRight = static_cast<float>(glyph.atlasX + bitmap.width) / atlasSize;
        cell.vTop = static_cast<float>(glyph.atlasY) / atlasSize;
        cell.vBottom = static_cast<float>(glyph.atlasY + bitmap.height) / atlasSize;
        cells[glyph.glyph] = cell;
    }

    bool GlyphAtlas::Grow()
    {
        if (size >= kLargestSize)
        {
            return false;
        }

        size *= 2;
        shelfX = 0;
        shelfY = 0;
        shelfHeight = 0;
        Allocate();
        for (BakedGlyph& glyph : baked)
        {
            // Everything that fitted before fits in twice the room.
            Place(glyph.bitmap.width, glyph.bitmap.height, glyph.atlasX, glyph.atlasY);
            Upload(glyph);
            UpdateCell(glyph);
        }
        return true;
    }
}
