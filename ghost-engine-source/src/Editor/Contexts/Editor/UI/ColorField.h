#pragma once

#include "Contexts/Editor/UI/ColorPicker.h"
#include "Infrastructure/Vector4.h"

#include <string>

// How the editor shows and edits a colour, wherever one is (a theme colour, a
// scene's sky, a component's Color field): a swatch the size of an input, the
// colour over a checkerboard, and on a click the ColorPicker card beside it,
// which holds the hex. There is no hex field beside the swatch: the card is
// where a colour is typed.
//
// One ColorField draws any number of swatches, each by an id the caller
// gives, and keeps at most one card open. A frame draws the swatches first,
// wherever they are (inside a scroll view too), then the card once, outside
// any scroll view so nothing clips it; the card follows its swatch.
class ColorField
{
public:
    // `layerId` is the card's layer; a surface drawn over another gives its
    // card a layer of its own.
    explicit ColorField(const std::string& layerId);

    // A colour's swatch. A click opens the card on it, and a click while it is
    // open closes it. `hasAlpha` false for a colour that is "#RRGGBB": no
    // alpha strip, and the hex names none.
    void DrawSwatch(const std::string& id, float x, float y, float width, float height, const Vector4& color,
                    bool hasAlpha);

    // Open the card on a field, as a click on its swatch does; it is placed
    // when that swatch is next drawn, and waits a frame or two for it (a list
    // scrolling the row into view).
    void Open(const std::string& id, const Vector4& color, bool hasAlpha);
    void Close();
    bool IsOpen() const { return !openId.empty(); }
    const std::string& OpenId() const { return openId; }
    // The card is being dragged on or typed into.
    bool IsEditing() const { return IsOpen() && picker.IsEditing(); }

    // After every swatch of the frame: the open card, just left of its swatch
    // and top-aligned with it, kept between `top` and `bottom` and right of
    // `left`. True on a frame the colour changed, which is then `outColor`,
    // for the caller to write to the field OpenId() names. Closes the card
    // when its swatch was not drawn or not wholly between `top` and `bottom`
    // (scrolled out of its list), and on a press outside it that is not on
    // its swatch.
    bool DrawCard(float left, float top, float bottom, Vector4& outColor);
    // A drag ended, the hex let go, or the card closed while either went on,
    // this frame: the time to keep the colour.
    bool FinishedEditing() const { return didFinishEditing; }
    // Where the card was drawn this frame, for a caller that keeps what is
    // under it from the pointer (the viewport); false when it was not.
    bool ReadCardRect(float& outX, float& outY, float& outWidth, float& outHeight) const;

private:
    std::string layerId;
    ColorPicker picker;
    std::string openId;
    bool hasAlpha = true;
    // The open field's swatch as this frame drew it.
    Vector4 color;
    float swatchX = 0.0f;
    float swatchY = 0.0f;
    float swatchHeight = 0.0f;
    bool wasSwatchDrawn = false;
    bool isSwatchHovered = false;
    // Frames the card waits for a swatch it was opened on by name.
    int framesToWaitForSwatch = 0;
    bool didFinishEditing = false;
    bool wasCardDrawn = false;
    float cardX = 0.0f;
    float cardY = 0.0f;
};
