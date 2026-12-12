#include "Contexts/Editor/UI/ColorField.h"

#include "BendGUI.h"
#include "Contexts/Editor/UI/Theme.h"

#include <algorithm>

namespace
{
    // How far the card stands from its swatch.
    const float CardGap = 8.0f;
    // Frames an Open by name waits for its swatch: the one it is called in,
    // and the one a scroll it asked for lands in.
    const int FramesToWaitForSwatch = 2;
}

ColorField::ColorField(const std::string& layerId) : layerId(layerId)
{
}

bool ColorField::ReadCardRect(float& outX, float& outY, float& outWidth, float& outHeight) const
{
    if (!wasCardDrawn)
    {
        return false;
    }
    outX = cardX;
    outY = cardY;
    outWidth = ColorPicker::Width();
    outHeight = picker.Height();
    return true;
}

void ColorField::DrawSwatch(const std::string& id, float x, float y, float width, float height,
                            const Vector4& swatchColor, bool swatchHasAlpha)
{
    bool isHovered = false;
    // The button draws nothing of its own; the swatch is drawn over it.
    bool clicked = BendGUI::DrawButton(x, y, width, height, glm::vec4(0.0f), glm::vec4(0.0f),
                                       Theme::RadiusButtonSmall, 0.0f, glm::vec4(0.0f), &isHovered);
    BendGUI::DrawColorSwatch(x, y, width, height, swatchColor, Theme::RadiusButtonSmall, Theme::StrokeRegular,
                             Theme::Border);
    if (clicked)
    {
        if (openId == id)
        {
            Close();
        }
        else
        {
            Open(id, swatchColor, swatchHasAlpha);
        }
    }
    // Read after the click, so a card the click opened is placed this frame.
    if (openId == id)
    {
        color = swatchColor;
        swatchX = x;
        swatchY = y;
        swatchHeight = height;
        wasSwatchDrawn = true;
        isSwatchHovered = isHovered;
    }
}

void ColorField::Open(const std::string& id, const Vector4& openColor, bool openHasAlpha)
{
    openId = id;
    hasAlpha = openHasAlpha;
    color = openColor;
    framesToWaitForSwatch = FramesToWaitForSwatch;
    picker.Open(openColor, openHasAlpha);
}

void ColorField::Close()
{
    if (IsOpen() && picker.IsEditing())
    {
        BendGUI::ClearInputFocus();
        didFinishEditing = true;
    }
    openId.clear();
}

bool ColorField::DrawCard(float left, float top, float bottom, Vector4& outColor)
{
    // A Close since the last card keeps its finish for this frame's caller.
    bool closedWhileEditing = didFinishEditing;
    didFinishEditing = false;
    wasCardDrawn = false;
    if (!IsOpen())
    {
        didFinishEditing = closedWhileEditing;
        return false;
    }
    bool isSwatchShown = wasSwatchDrawn && swatchY >= top && swatchY + swatchHeight <= bottom;
    if (!isSwatchShown)
    {
        if (framesToWaitForSwatch > 0)
        {
            --framesToWaitForSwatch;
            return false;
        }
        Close();
        return false;
    }
    framesToWaitForSwatch = 0;
    wasSwatchDrawn = false;

    cardX = std::max(swatchX - CardGap - ColorPicker::Width(), left);
    cardY = std::max(std::min(swatchY, bottom - picker.Height()), top);
    Vector4 pickedColor = color;
    bool changed = picker.Draw(layerId, cardX, cardY, pickedColor);
    wasCardDrawn = true;
    if (changed)
    {
        outColor = pickedColor;
    }
    didFinishEditing = picker.FinishedEditing();

    // A press outside it closes it, as a menu does, and still goes to what
    // it landed on; one on its swatch is left to the swatch, which closes it
    // on release.
    if (picker.WasPressedOutside() && !isSwatchHovered)
    {
        Close();
        didFinishEditing = didFinishEditing || closedWhileEditing;
    }
    return changed;
}
