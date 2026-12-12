#pragma once
#include <memory>
#include <string>
#include <vector>

// The runtime's text package (ui-objects.md D8): Font, GlyphAtlas and
// TextLayout, what a TextRenderer is drawn with. It is the WORLD's text —
// glyphs that hold up at any distance through a perspective camera, any
// character a game's author types, measured in units of the line — and has
// nothing to do with the editor's GUI, which is the application's: widgets in
// window points from one bake at one size. It includes glad, glm and
// stb_truetype and nothing of the engine's, so it could be lifted out whole.
// The runtime's painter draws the player's chrome with it too (WindowPainter).
//
// stb_truetype is compiled into Font.cpp, static to that file (game-ui.md D8),
// from the one vendored copy of its header (project-gui/bend-gui-source/src/stb), as
// TextureLoader compiles stb_image: vendored code is never edited or
// duplicated (CLAUDE.md "Conventions"), and the runtime links no GUI whose
// copy it could borrow.
namespace GhostText
{
    // One glyph rasterised as a signed distance field: each pixel says how far
    // it is from the glyph's outline, EdgeValue on it, more inside, less
    // outside, which is what lets one small bake be drawn sharp at any size.
    struct GlyphBitmap
    {
        int width = 0;
        int height = 0;
        // From the pen on the baseline to the bitmap's top-left corner, in
        // pixels, x to the right and y DOWN, as stb_truetype gives it.
        int offsetX = 0;
        int offsetY = 0;
        // width * height distances, rows from the top.
        std::vector<unsigned char> distances;
    };

    // A TrueType face: its metrics, its glyphs by codepoint, and one glyph at a
    // time as a distance field. CPU only, no GL, so it can be measured on any
    // frame and checked without a window. A class, not a singleton: a game's
    // own font is a second instance (out of scope for now).
    //
    // Glyphs are named by their index in the face, not their codepoint, so a
    // codepoint the face lacks is glyph 0 — the face's .notdef box — and is
    // drawn as one rather than dropped.
    class Font
    {
    public:
        Font();
        ~Font();
        Font(const Font&) = delete;
        Font& operator=(const Font&) = delete;

        // Reads a .ttf whole. False (and nothing loaded) for a file that cannot
        // be read or is not a font.
        bool Load(const std::string& path);
        bool IsLoaded() const;

        // The glyph a codepoint is drawn with; 0, the .notdef box, for one the
        // face does not have.
        int GlyphIndex(char32_t codepoint) const;

        // The face's vertical metrics, in font units: the ascent above the
        // baseline (positive) and the descent below it (negative). A LINE is
        // the two together, Ascent() - Descent(): what a text's size measures.
        float Ascent() const;
        float Descent() const;
        float LineUnits() const;
        // The face's em in font units (its head table's unitsPerEm): what a
        // letter spacing in ems is measured in.
        float UnitsPerEm() const;

        // How far the pen moves past a glyph, and the kerning between two
        // that follow each other (negative to pull them together), in font
        // units. The kerning is what stb_truetype reads: a 'kern' table, or
        // GPOS pair adjustments that are not inside an extension lookup. The
        // bundled face keeps all of its pairs in extension lookups, so it lays
        // out unkerned (checked 2026-10-13: 0 of AV, To, Ty, Yo, VA, LT, Te,
        // Wa, P, r. kerned).
        float Advance(int glyph) const;
        float Kerning(int glyph, int nextGlyph) const;

        // One glyph as a distance field, at `pixelsPerUnit` pixels per font
        // unit, with `padding` pixels of field around its outline. `edgeValue`
        // is the value on the outline and `distanceScale` how much the value
        // changes per pixel away from it. A glyph with no outline (a space)
        // gives an empty bitmap and true.
        bool RasterizeSdf(int glyph, float pixelsPerUnit, int padding, unsigned char edgeValue, float distanceScale,
                          GlyphBitmap& outBitmap) const;

    private:
        // stb_truetype's state, kept out of this header so nothing that
        // includes it needs stb.
        struct Face;
        std::unique_ptr<Face> face;
    };
}
