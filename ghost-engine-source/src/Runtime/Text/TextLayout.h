#pragma once
#include "Text/Font.h"

#include <string>
#include <vector>

namespace GhostText
{
    // Where a line of text sits about its origin, x = 0: its left end, its
    // middle or its right end.
    enum class TextAlign
    {
        Left,
        Center,
        Right,
    };

    // One glyph of a laid line: which glyph, for which codepoint, and where its
    // pen stands — on the baseline — in LINE units, the space in which the
    // line is 1 high (Font::LineUnits), so a text of size s is this times s.
    // What the glyph covers around its pen is the atlas's to say (GlyphCell),
    // because that is measured from the bake; TextLayout::QuadOf puts the two
    // together.
    struct LaidGlyph
    {
        int glyph = 0;
        char32_t codepoint = 0;
        float penX = 0.0f;
    };

    // A line laid out: its glyphs in order, the y of its baseline, and its
    // width, all in line units. The line's vertical middle is at y = 0, so it
    // spans -0.5 to 0.5; the x it spans is the alignment's.
    struct LaidLine
    {
        std::vector<LaidGlyph> glyphs;
        float baselineY = 0.0f;
        float width = 0.0f;
        // Where the line starts: 0 for left, -width / 2 for centre, -width for
        // right.
        float left = 0.0f;
    };

    // A glyph's rectangle and where in the atlas it is, ready to draw: x and y
    // in line units, y up; u and v in the atlas, the top edge at vTop.
    struct GlyphQuad
    {
        float left = 0.0f;
        float right = 0.0f;
        float bottom = 0.0f;
        float top = 0.0f;
        float uLeft = 0.0f;
        float uRight = 0.0f;
        float vTop = 0.0f;
        float vBottom = 0.0f;
    };

    struct GlyphCell;

    // How a line is spaced past its font's own advances and kerning
    // (game-ui.md M6). The room added between two glyphs, in ems of the font,
    // as CSS's letter-spacing is, but only between them: none after the last,
    // so a centred line is centred on its ink. And whether each figure 0 to 9
    // stands in a cell as wide as the face's widest figure, in the middle of
    // it and kerned with nothing, so a number keeps its width as its digits
    // change: figures of one width made from the face's own, since nothing
    // here reads an OpenType feature (`tnum`).
    struct TextSpacing
    {
        float letterSpacingEms = 0.0f;
        bool tabularFigures = false;
    };

    // UTF-8 in, one line of positioned glyphs out: decoded, one glyph per
    // codepoint (one the font lacks is its .notdef box, glyph 0), advanced by
    // the font's advances, kerned, spaced as asked, and aligned. Pure
    // arithmetic over a Font: no GL, so it is checked without a window. One
    // line only: a newline is a codepoint like any other (multi-line text is
    // out of scope).
    class TextLayout
    {
    public:
        // The codepoints of UTF-8 text. A byte sequence that is not UTF-8
        // decodes to U+FFFD for each byte it spoils, so a bad string still
        // draws, and draws as wrong.
        static std::vector<char32_t> DecodeUtf8(const std::string& text);

        static LaidLine Lay(const Font& font, const std::string& text, TextAlign align,
                            const TextSpacing& spacing = TextSpacing());

        // The line's width in line units, which is what an outline measures.
        static float Width(const Font& font, const std::string& text, const TextSpacing& spacing = TextSpacing());

        // A glyph of a laid line and its cell in the atlas, as the rectangle it
        // is drawn on.
        static GlyphQuad QuadOf(const LaidLine& line, const LaidGlyph& glyph, const GlyphCell& cell);

        // "left", "center" or "right"; anything else is the centre.
        static TextAlign AlignNamed(const std::string& name);
    };
}
