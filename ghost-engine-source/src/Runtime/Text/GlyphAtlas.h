#pragma once
#include "Text/Font.h"
#include "Text/GlyphCell.h"

#include <glad/glad.h>

#include <unordered_map>
#include <vector>

namespace GhostText
{
    // One R8 texture of distance-field glyphs for one Font, filled ON DEMAND:
    // the first time a glyph is asked for, its field is rasterised and packed
    // onto a shelf, and its cell kept. No range is chosen up front, so a text
    // in Turkish, Greek or with a € bakes what it uses and nothing else. It
    // starts 1024 across, which holds about a thousand glyphs at the bake size
    // below; when a glyph no longer fits it doubles, up to 4096, and every
    // glyph is packed again from the bitmaps it keeps.
    //
    // A face with Chinese characters or Korean syllables in it is baked at
    // twice the size, a dozen strokes in one glyph being more than the small
    // bake can tell apart: some 200 glyphs to 1024, 3,300 to 4096. Such a glyph
    // takes milliseconds, so a text's worth of new ones is rasterised on as
    // many threads as there are cores, joined before EnsureCells returns.
    //
    // MAIN THREAD ONLY: it is a GL texture. Growing moves every cell, so a
    // caller asks for all the cells of a text before it reads any of them
    // (EnsureCells), and draws before it asks for another text's.
    class GlyphAtlas
    {
    public:
        // Bakes from `font`, which outlives it.
        explicit GlyphAtlas(const Font& font);
        ~GlyphAtlas();
        GlyphAtlas(const GlyphAtlas&) = delete;
        GlyphAtlas& operator=(const GlyphAtlas&) = delete;

        // Bakes every glyph of `glyphs` the atlas does not have yet. Afterwards
        // Cell answers for each of them until the next EnsureCells.
        void EnsureCells(const std::vector<int>& glyphs);

        // A glyph's cell; an empty one for a glyph never baked, or one that did
        // not fit even the largest atlas.
        const GlyphCell& Cell(int glyph) const;

        // Whether a glyph has ever been turned away for want of room, for the
        // caller to say so: this package logs nothing.
        bool HasOverflowed() const { return hasOverflowed; }

        GLuint Texture() const { return texture; }
        int Size() const { return size; }

        // The field's value on a glyph's outline, 0 to 1, which the shader
        // draws the edge at.
        static float EdgeValue();
        // How far the field's value moves over a line's height, so a soft
        // edge given as a share of the line is a span of the field
        // (TextRendererSpec::softness, game-ui.md M7); and the share of the
        // line the field reaches either side of an outline, the softest
        // edge it can draw.
        static float FieldPerLine();
        static float MostSoftness();

        // Gives the texture back. The destructor does it too; on the main
        // thread, inside the frame.
        void Release();

    private:
        struct BakedGlyph
        {
            int glyph = 0;
            GlyphBitmap bitmap;
            int atlasX = 0;
            int atlasY = 0;
        };

        // Finds room for a width x height bitmap on the shelves; false when the
        // atlas at its current size is full.
        bool Place(int width, int height, int& outX, int& outY);
        void Allocate();
        void Upload(const BakedGlyph& baked);
        void UpdateCell(const BakedGlyph& baked);
        // Doubles the atlas and packs every glyph again. False at the largest.
        bool Grow();

        // Rasterises glyphs not baked yet, several at once when there are many.
        std::vector<GlyphBitmap> Rasterize(const std::vector<int>& glyphs) const;

        const Font& font;
        // The bake's line, in pixels, and the pixels of field round an outline:
        // the font's (IsDense), settled when the texture is made.
        int linePixels = 0;
        int padding = 0;
        GLuint texture = 0;
        int size = 0;
        int shelfX = 0;
        int shelfY = 0;
        int shelfHeight = 0;
        std::vector<BakedGlyph> baked;
        std::unordered_map<int, GlyphCell> cells;
        GlyphCell emptyCell;
        bool hasOverflowed = false;
    };
}
