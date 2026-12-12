#pragma once

namespace GhostText
{
    // Where a baked glyph is in a GlyphAtlas and what it covers around its pen:
    // its rectangle relative to the pen on the baseline in LINE units (y up),
    // and its corners in the atlas texture. A glyph with nothing to draw (a
    // space) is empty, and is advanced past without a quad. Its own header so
    // TextLayout, which is pure arithmetic, need not include the atlas's GL.
    struct GlyphCell
    {
        bool isEmpty = true;
        float left = 0.0f;
        float right = 0.0f;
        float bottom = 0.0f;
        float top = 0.0f;
        float uLeft = 0.0f;
        float uRight = 0.0f;
        float vTop = 0.0f;
        float vBottom = 0.0f;
    };
}
