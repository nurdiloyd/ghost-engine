#include "Contexts/Editor/UI/ColorPicker.h"

#include "BendGUI.h"
#include "Contexts/Editor/UI/Theme.h"

#include <algorithm>
#include <cmath>

namespace
{
    const float CardPadding = 12.0f;
    const float FieldWidth = 216.0f;
    const float SquareHeight = 150.0f;
    const float StripHeight = 12.0f;
    const float FieldGap = 10.0f;
    // A strip's handle: a white-rimmed pill a little taller than the strip.
    const float StripHandleWidth = 6.0f;
    const float StripHandleOverhang = 2.0f;
    // The square's handle: a white-rimmed ring around the colour itself.
    const float SquareHandleSize = 14.0f;
    const float HandleStroke = 2.0f;
    const float ShadowBlur = 14.0f;
    const float ShadowOffsetY = 4.0f;

    float Clamp01(float value)
    {
        return std::min(std::max(value, 0.0f), 1.0f);
    }

    // The colour of hue `hue` (0 to 1) at full saturation and value.
    glm::vec3 HueColor(float hue)
    {
        glm::vec3 hueOffsets(0.0f, 4.0f, 2.0f);
        glm::vec3 color;
        for (int channel = 0; channel < 3; ++channel)
        {
            float position = std::fmod(hue * 6.0f + hueOffsets[channel], 6.0f);
            color[channel] = Clamp01(std::fabs(position - 3.0f) - 1.0f);
        }
        return color;
    }

    bool IsSameColor(const Vector4& first, const Vector4& second)
    {
        return first.r == second.r && first.g == second.g && first.b == second.b && first.a == second.a;
    }
}

float ColorPicker::Width()
{
    return FieldWidth + CardPadding * 2.0f;
}

float ColorPicker::Height() const
{
    int stripCount = showsAlpha ? 2 : 1;
    return CardPadding * 2.0f + SquareHeight + (FieldGap + StripHeight) * (float)stripCount + FieldGap +
           Theme::HeightButtonSmall;
}

bool ColorPicker::IsEditing() const
{
    return drag != Drag::None || BendGUI::IsInputActive(hexBuffer);
}

std::string ColorPicker::HexOf(const Vector4& color) const
{
    Vector4 shown = color;
    if (!showsAlpha)
    {
        shown.a = 1.0f;
    }
    return Theme::ToHex(shown);
}

void ColorPicker::Open(const Vector4& color, bool showsAlphaStrip)
{
    drag = Drag::None;
    showsAlpha = showsAlphaStrip;
    hexBuffer = HexOf(color);
    wasHexActive = false;
    didFinishEditing = false;
    wasPressedOutside = false;
    hue = 0.0f;
    ReadColor(color);
}

void ColorPicker::ReadColor(const Vector4& color)
{
    float maximum = std::max(color.r, std::max(color.g, color.b));
    float minimum = std::min(color.r, std::min(color.g, color.b));
    float chroma = maximum - minimum;
    value = maximum;
    // A grey has no hue and a black no saturation either: both keep theirs.
    if (maximum > 0.0f)
    {
        saturation = chroma / maximum;
    }
    if (chroma > 0.0f)
    {
        float sector = 0.0f;
        if (maximum == color.r)
        {
            sector = std::fmod((color.g - color.b) / chroma + 6.0f, 6.0f);
        }
        else if (maximum == color.g)
        {
            sector = (color.b - color.r) / chroma + 2.0f;
        }
        else
        {
            sector = (color.r - color.g) / chroma + 4.0f;
        }
        hue = sector / 6.0f;
    }
    lastColor = color;
}

Vector4 ColorPicker::WrittenColor(float alpha) const
{
    glm::vec3 pureHue = HueColor(hue);
    glm::vec3 rgb = (glm::vec3(1.0f) + (pureHue - glm::vec3(1.0f)) * saturation) * value;
    return Vector4(rgb.r, rgb.g, rgb.b, alpha);
}

bool ColorPicker::Draw(const std::string& layerId, float cardX, float cardY, Vector4& color)
{
    bool isHexActive = BendGUI::IsInputActive(hexBuffer);
    if (!IsSameColor(color, lastColor) && drag == Drag::None && !isHexActive)
    {
        ReadColor(color);
    }

    float cardWidth = Width();
    float cardHeight = Height();
    float fieldX = cardX + CardPadding;
    float squareY = cardY + CardPadding;
    float hueY = squareY + SquareHeight + FieldGap;
    float alphaY = hueY + StripHeight + FieldGap;
    float lastStripY = showsAlpha ? alphaY : hueY;
    float hexY = lastStripY + StripHeight + FieldGap;
    float stripRadius = StripHeight / 2.0f;

    BendGUI::BeginLayer(layerId);
    BendGUI::OccupyRect(cardX, cardY, cardWidth, cardHeight);

    // BendGUI's pointer, not Input's: under a popup the editor parks Input's
    // off the window, and the card is drawn with BendGUI.
    float pointerX = (float)BendGUI::PointerX();
    float pointerY = (float)BendGUI::PointerY();
    bool isMouseDown = BendGUI::IsLeftMouseDown();
    bool isPressed = BendGUI::WasLeftMousePressed();

    // A press takes the field it lands on, a little past each strip's ends
    // so its handle can be caught at 0 and 1; the drag keeps it until the
    // button is let go, wherever the pointer goes.
    didFinishEditing = false;
    wasPressedOutside = isPressed && !BendGUI::IsPointerOver(cardX, cardY, cardWidth, cardHeight);
    if (isPressed && !wasPressedOutside)
    {
        float catchMargin = FieldGap / 2.0f;
        if (BendGUI::IsPointerOver(fieldX, squareY, FieldWidth, SquareHeight))
        {
            drag = Drag::SaturationValue;
        }
        else if (BendGUI::IsPointerOver(fieldX - catchMargin, hueY - catchMargin, FieldWidth + catchMargin * 2.0f,
                                        StripHeight + catchMargin * 2.0f))
        {
            drag = Drag::Hue;
        }
        else if (showsAlpha && BendGUI::IsPointerOver(fieldX - catchMargin, alphaY - catchMargin, FieldWidth + catchMargin * 2.0f,
                                        StripHeight + catchMargin * 2.0f))
        {
            drag = Drag::Alpha;
        }
    }
    if (!isMouseDown && drag != Drag::None)
    {
        drag = Drag::None;
        didFinishEditing = true;
    }

    bool changed = false;
    float alpha = color.a;
    if (drag != Drag::None)
    {
        float across = Clamp01((pointerX - fieldX) / FieldWidth);
        if (drag == Drag::SaturationValue)
        {
            saturation = across;
            value = 1.0f - Clamp01((pointerY - squareY) / SquareHeight);
        }
        else if (drag == Drag::Hue)
        {
            hue = across;
        }
        else
        {
            alpha = across;
        }
        Vector4 written = WrittenColor(alpha);
        if (!IsSameColor(written, color))
        {
            color = written;
            changed = true;
        }
        lastColor = color;
    }

    BendGUI::DrawDropShadow(cardX, cardY, cardWidth, cardHeight, Theme::MenuShadow, ShadowBlur, ShadowOffsetY,
                            Theme::RadiusButton);
    BendGUI::DrawPanel(cardX, cardY, cardWidth, cardHeight, Theme::Background, Theme::RadiusButton,
                       Theme::StrokeRegular, Theme::Border);

    glm::vec3 pureHue = HueColor(hue);
    glm::vec4 opaqueColor(color.r, color.g, color.b, 1.0f);
    BendGUI::DrawSaturationValueField(fieldX, squareY, FieldWidth, SquareHeight, glm::vec4(pureHue, 1.0f),
                                      Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border);
    BendGUI::DrawHueStrip(fieldX, hueY, FieldWidth, StripHeight, stripRadius, Theme::StrokeRegular, Theme::Border);
    if (showsAlpha)
    {
        BendGUI::DrawAlphaStrip(fieldX, alphaY, FieldWidth, StripHeight, opaqueColor, stripRadius,
                                Theme::StrokeRegular, Theme::Border);
    }

    // The handles, inside the fields' ends so none hangs past the card's
    // padding: the square's centred on the colour, each strip's on its value.
    glm::vec4 handleRim(1.0f);
    float squareHandleX = fieldX + saturation * FieldWidth;
    float squareHandleY = squareY + (1.0f - value) * SquareHeight;
    BendGUI::DrawPanel(squareHandleX - SquareHandleSize / 2.0f, squareHandleY - SquareHandleSize / 2.0f, SquareHandleSize,
                       SquareHandleSize, opaqueColor, SquareHandleSize / 2.0f, HandleStroke, handleRim);

    float stripTravel = FieldWidth - StripHandleWidth;
    float handleHeight = StripHeight + StripHandleOverhang * 2.0f;
    float handleRadius = StripHandleWidth / 2.0f;
    BendGUI::DrawPanel(fieldX + hue * stripTravel, hueY - StripHandleOverhang, StripHandleWidth, handleHeight,
                       glm::vec4(pureHue, 1.0f), handleRadius, HandleStroke, handleRim);
    if (showsAlpha)
    {
        BendGUI::DrawPanel(fieldX + color.a * stripTravel, alphaY - StripHandleOverhang, StripHandleWidth,
                           handleHeight, opaqueColor, handleRadius, HandleStroke, handleRim);
    }

    // The hex, as the colour is while it is not being typed into, and what
    // is typed while it is: each colour the typing reaches drawn at once, as
    // a drag's is. Without an alpha strip the hex names none, and one typed
    // is dropped.
    if (!isHexActive)
    {
        hexBuffer = HexOf(color);
    }
    BendGUI::DrawInput(fieldX, hexY, FieldWidth, Theme::HeightButtonSmall, hexBuffer, Theme::Button,
                       Theme::TextLightGray, Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border,
                       showsAlpha ? "#RRGGBBAA" : "#RRGGBB", Theme::LabelScale);
    isHexActive = BendGUI::IsInputActive(hexBuffer);
    Vector4 typed;
    if (isHexActive && Theme::TryParseHex(hexBuffer, typed))
    {
        if (!showsAlpha)
        {
            typed.a = 1.0f;
        }
        if (!IsSameColor(typed, color))
        {
            color = typed;
            ReadColor(color);
            changed = true;
        }
    }
    if (wasHexActive && !isHexActive)
    {
        didFinishEditing = true;
    }
    wasHexActive = isHexActive;

    BendGUI::EndLayer();
    return changed;
}
