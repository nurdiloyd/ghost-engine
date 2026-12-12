#include "Text/TextLayout.h"
#include "Text/GlyphCell.h"

#include <algorithm>
#include <cmath>

namespace GhostText
{
    namespace
    {
        constexpr char32_t kReplacementCharacter = 0xFFFD;

        // The number of continuation bytes a leading byte announces, and the
        // bits of the codepoint it carries; -1 for a byte that cannot lead.
        int ContinuationCount(unsigned char leading, char32_t& outBits)
        {
            if (leading < 0x80)
            {
                outBits = leading;
                return 0;
            }
            if ((leading & 0xE0) == 0xC0)
            {
                outBits = leading & 0x1F;
                return 1;
            }
            if ((leading & 0xF0) == 0xE0)
            {
                outBits = leading & 0x0F;
                return 2;
            }
            if ((leading & 0xF8) == 0xF0)
            {
                outBits = leading & 0x07;
                return 3;
            }
            return -1;
        }
    }

    std::vector<char32_t> TextLayout::DecodeUtf8(const std::string& text)
    {
        std::vector<char32_t> codepoints;
        size_t index = 0;
        while (index < text.size())
        {
            char32_t codepoint = 0;
            int continuations = ContinuationCount(static_cast<unsigned char>(text[index]), codepoint);
            // A byte that cannot lead, or a sequence the text ends inside.
            if (continuations < 0 || index + static_cast<size_t>(continuations) >= text.size())
            {
                codepoints.push_back(kReplacementCharacter);
                ++index;
                continue;
            }

            bool isWellFormed = true;
            for (int continuation = 1; continuation <= continuations; ++continuation)
            {
                unsigned char byte = static_cast<unsigned char>(text[index + continuation]);
                if ((byte & 0xC0) != 0x80)
                {
                    isWellFormed = false;
                    break;
                }
                codepoint = (codepoint << 6) | (byte & 0x3F);
            }

            // Overlong forms, surrogates and what lies past U+10FFFF are not
            // characters.
            static const char32_t kSmallestOf[] = {0, 0x80, 0x800, 0x10000};
            if (isWellFormed && (codepoint < kSmallestOf[continuations] || codepoint > 0x10FFFF ||
                                 (codepoint >= 0xD800 && codepoint <= 0xDFFF)))
            {
                isWellFormed = false;
            }

            if (!isWellFormed)
            {
                codepoints.push_back(kReplacementCharacter);
                ++index;
                continue;
            }
            codepoints.push_back(codepoint);
            index += static_cast<size_t>(continuations) + 1;
        }
        return codepoints;
    }

    LaidLine TextLayout::Lay(const Font& font, const std::string& text, TextAlign align, const TextSpacing& spacing)
    {
        LaidLine line;
        float lineUnits = font.LineUnits();
        if (!font.IsLoaded() || lineUnits <= 0.0f)
        {
            return line;
        }

        // The room between two glyphs in font units, and, for figures of one
        // width, the cell each stands in: as wide as the widest of the ten.
        float letterSpacing =
            std::isfinite(spacing.letterSpacingEms) ? spacing.letterSpacingEms * font.UnitsPerEm() : 0.0f;
        float figureCell = 0.0f;
        if (spacing.tabularFigures)
        {
            for (char32_t figure = U'0'; figure <= U'9'; ++figure)
            {
                figureCell = std::max(figureCell, font.Advance(font.GlyphIndex(figure)));
            }
        }

        // The pen walks the baseline in font units; everything is divided by
        // the line once, at the end, so a size is a plain multiply.
        float pen = 0.0f;
        int previousGlyph = -1;
        bool wasFigure = false;
        for (char32_t codepoint : DecodeUtf8(text))
        {
            int glyph = font.GlyphIndex(codepoint);
            bool isFigure = spacing.tabularFigures && codepoint >= U'0' && codepoint <= U'9';
            if (previousGlyph >= 0)
            {
                // A figure in its cell is kerned with nothing.
                if (!isFigure && !wasFigure)
                {
                    pen += font.Kerning(previousGlyph, glyph);
                }
                pen += letterSpacing;
            }

            float advance = font.Advance(glyph);
            LaidGlyph laid;
            laid.glyph = glyph;
            laid.codepoint = codepoint;
            // A figure stands in the middle of its cell.
            laid.penX = (pen + (isFigure ? (figureCell - advance) * 0.5f : 0.0f)) / lineUnits;
            line.glyphs.push_back(laid);

            pen += isFigure ? figureCell : advance;
            previousGlyph = glyph;
            wasFigure = isFigure;
        }

        line.width = pen / lineUnits;
        if (align == TextAlign::Center)
        {
            line.left = -line.width * 0.5f;
        }
        else if (align == TextAlign::Right)
        {
            line.left = -line.width;
        }
        for (LaidGlyph& laid : line.glyphs)
        {
            laid.penX += line.left;
        }

        // The middle of the line — halfway between the ascent and the descent —
        // on y = 0: the baseline is that far below it.
        line.baselineY = -(font.Ascent() + font.Descent()) * 0.5f / lineUnits;
        return line;
    }

    float TextLayout::Width(const Font& font, const std::string& text, const TextSpacing& spacing)
    {
        return Lay(font, text, TextAlign::Left, spacing).width;
    }

    GlyphQuad TextLayout::QuadOf(const LaidLine& line, const LaidGlyph& glyph, const GlyphCell& cell)
    {
        GlyphQuad quad;
        quad.left = glyph.penX + cell.left;
        quad.right = glyph.penX + cell.right;
        quad.bottom = line.baselineY + cell.bottom;
        quad.top = line.baselineY + cell.top;
        quad.uLeft = cell.uLeft;
        quad.uRight = cell.uRight;
        quad.vTop = cell.vTop;
        quad.vBottom = cell.vBottom;
        return quad;
    }

    TextAlign TextLayout::AlignNamed(const std::string& name)
    {
        if (name == "left")
        {
            return TextAlign::Left;
        }
        if (name == "right")
        {
            return TextAlign::Right;
        }
        return TextAlign::Center;
    }
}
