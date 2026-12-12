#pragma once

#include "Infrastructure/Vector4.h"

#include <string>

// A colour picker card: the saturation-value square of the colour's hue, a
// hue strip and an alpha strip under it, each moved by a press on it and a
// drag that may leave it, as Figma's picker is, and the colour's hex in a
// field at the bottom, drawn as it is typed. It edits a colour the caller
// keeps, so the same card serves a theme colour, a sky and a component's.
// ColorField is what the editor draws a colour with; it opens this card.
//
// The hue, saturation and value are kept here between frames, so a grey or a
// black (which has no hue of its own) keeps the hue the strip was left at; a
// colour changed elsewhere — put back to its default, undone — is read again.
class ColorPicker
{
public:
    // The card's size, so the caller can place it before it is drawn; it is
    // shorter without its alpha strip.
    static float Width();
    float Height() const;

    // Start on this colour: its hue, saturation and value read from it. A
    // colour with no alpha of its own (a sky, a renderer's colour) has no
    // alpha strip, and its hex is "#RRGGBB".
    void Open(const Vector4& color, bool showsAlphaStrip = true);

    // Draws the card with its top-left corner at (cardX, cardY), in the
    // layer `layerId`, which covers it, its shadow and panel as a popup
    // menu's. A drag on a field or a hex typed writes `color` (its alpha
    // kept unless the alpha strip is dragged or the hex names one); true on
    // a frame it did.
    bool Draw(const std::string& layerId, float cardX, float cardY, Vector4& color);

    // A field is being dragged, or the hex typed into.
    bool IsEditing() const;
    // A drag ended, or the hex field let go, this frame: the time to keep
    // the colour.
    bool FinishedEditing() const { return didFinishEditing; }
    // A press began this frame and not on the card: the caller's cue to
    // close it, unless it landed on what opens it.
    bool WasPressedOutside() const { return wasPressedOutside; }

private:
    enum class Drag
    {
        None,
        SaturationValue,
        Hue,
        Alpha
    };

    void ReadColor(const Vector4& color);
    Vector4 WrittenColor(float alpha) const;
    std::string HexOf(const Vector4& color) const;

    Drag drag = Drag::None;
    // 0 to 1 each; the hue goes once round, red to red.
    float hue = 0.0f;
    float saturation = 0.0f;
    float value = 0.0f;
    // What the card wrote last, so a colour changed elsewhere is noticed.
    Vector4 lastColor;
    bool showsAlpha = true;
    std::string hexBuffer;
    bool wasHexActive = false;
    bool didFinishEditing = false;
    bool wasPressedOutside = false;
};
