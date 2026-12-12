#include "Text/Font.h"

// The runtime's own stb_truetype (game-ui.md D8), static to this file, so it
// meets no other copy in the process: the editor's GUI compiles one of its
// own, which the runtime does not link.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#include <fstream>
#include <iterator>

namespace GhostText
{
    struct Font::Face
    {
        // stbtt_fontinfo points into these bytes, so they live as long as it.
        std::vector<unsigned char> bytes;
        stbtt_fontinfo info;
        int ascent = 0;
        int descent = 0;
    };

    Font::Font() = default;
    Font::~Font() = default;

    bool Font::Load(const std::string& path)
    {
        face.reset();

        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        auto loaded = std::make_unique<Face>();
        loaded->bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        if (loaded->bytes.empty())
        {
            return false;
        }

        int offset = stbtt_GetFontOffsetForIndex(loaded->bytes.data(), 0);
        if (offset < 0 || stbtt_InitFont(&loaded->info, loaded->bytes.data(), offset) == 0)
        {
            return false;
        }

        int lineGap = 0;
        stbtt_GetFontVMetrics(&loaded->info, &loaded->ascent, &loaded->descent, &lineGap);
        if (loaded->ascent - loaded->descent <= 0)
        {
            return false;
        }

        face = std::move(loaded);
        return true;
    }

    bool Font::IsLoaded() const
    {
        return face != nullptr;
    }

    int Font::GlyphIndex(char32_t codepoint) const
    {
        if (face == nullptr)
        {
            return 0;
        }
        return stbtt_FindGlyphIndex(&face->info, static_cast<int>(codepoint));
    }

    float Font::Ascent() const
    {
        return (face != nullptr) ? static_cast<float>(face->ascent) : 0.0f;
    }

    float Font::Descent() const
    {
        return (face != nullptr) ? static_cast<float>(face->descent) : 0.0f;
    }

    float Font::LineUnits() const
    {
        return Ascent() - Descent();
    }

    float Font::UnitsPerEm() const
    {
        if (face == nullptr)
        {
            return 0.0f;
        }
        // unitsPerEm, big-endian, 18 bytes into the head table stb_truetype
        // found.
        const unsigned char* head = face->info.data + face->info.head;
        return static_cast<float>((head[18] << 8) | head[19]);
    }

    float Font::Advance(int glyph) const
    {
        if (face == nullptr)
        {
            return 0.0f;
        }
        int advance = 0;
        int leftSideBearing = 0;
        stbtt_GetGlyphHMetrics(&face->info, glyph, &advance, &leftSideBearing);
        return static_cast<float>(advance);
    }

    float Font::Kerning(int glyph, int nextGlyph) const
    {
        if (face == nullptr)
        {
            return 0.0f;
        }
        // The 'kern' table or, failing that, GPOS pair adjustments: what a
        // modern face like the bundled one keeps its kerning in.
        return static_cast<float>(stbtt_GetGlyphKernAdvance(&face->info, glyph, nextGlyph));
    }

    bool Font::RasterizeSdf(int glyph, float pixelsPerUnit, int padding, unsigned char edgeValue, float distanceScale,
                            GlyphBitmap& outBitmap) const
    {
        outBitmap = GlyphBitmap();
        if (face == nullptr)
        {
            return false;
        }

        int width = 0;
        int height = 0;
        int offsetX = 0;
        int offsetY = 0;
        unsigned char* distances = stbtt_GetGlyphSDF(&face->info, pixelsPerUnit, glyph, padding, edgeValue,
                                                     distanceScale, &width, &height, &offsetX, &offsetY);
        if (distances == nullptr)
        {
            // No outline to measure from: a space, which advances and draws
            // nothing.
            return true;
        }

        outBitmap.width = width;
        outBitmap.height = height;
        outBitmap.offsetX = offsetX;
        outBitmap.offsetY = offsetY;
        outBitmap.distances.assign(distances, distances + static_cast<size_t>(width) * static_cast<size_t>(height));
        stbtt_FreeSDF(distances, nullptr);
        return true;
    }
}
