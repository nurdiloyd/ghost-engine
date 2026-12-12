#pragma once

#include "Infrastructure/Vector4.h"

#include <string>

// A colour written as "#RRGGBB", or "#RRGGBBAA" when it is not opaque: how
// the editor's theme file and colour fields write one, and how a manifest's
// studio card names its background (PlayerMain). The '#' may be left out.
namespace HexColor
{
    // False, and `outColor` untouched, for anything but six or eight hex
    // digits.
    bool TryParse(const std::string& text, Vector4& outColor);
    // Lower case, each channel rounded to a byte; the alpha only when it is
    // not 255.
    std::string Format(const Vector4& color);
}
