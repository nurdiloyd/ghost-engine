#include "Infrastructure/HexColor.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace
{
    int ChannelByte(float value)
    {
        return static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
    }
}

namespace HexColor
{
    bool TryParse(const std::string& text, Vector4& outColor)
    {
        size_t digitsStart = (!text.empty() && text[0] == '#') ? 1 : 0;
        size_t digitCount = text.size() - digitsStart;
        if (digitCount != 6 && digitCount != 8)
        {
            return false;
        }
        for (size_t index = digitsStart; index < text.size(); ++index)
        {
            if (std::isxdigit(static_cast<unsigned char>(text[index])) == 0)
            {
                return false;
            }
        }

        auto channel = [&text, digitsStart](size_t channelIndex)
        {
            return static_cast<float>(std::stoul(text.substr(digitsStart + channelIndex * 2, 2), nullptr, 16)) / 255.0f;
        };
        outColor = Vector4(channel(0), channel(1), channel(2), digitCount == 8 ? channel(3) : 1.0f);
        return true;
    }

    std::string Format(const Vector4& color)
    {
        char text[16];
        if (ChannelByte(color.a) == 255)
        {
            std::snprintf(text, sizeof(text), "#%02x%02x%02x", ChannelByte(color.r), ChannelByte(color.g),
                          ChannelByte(color.b));
        }
        else
        {
            std::snprintf(text, sizeof(text), "#%02x%02x%02x%02x", ChannelByte(color.r), ChannelByte(color.g),
                          ChannelByte(color.b), ChannelByte(color.a));
        }
        return text;
    }
}
