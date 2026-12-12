#include "Contexts/Game/CameraLook.h"
#include "Contexts/Game/SceneSpec.h"
#include "Infrastructure/GLProgram.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <exception>
#include <string>

namespace
{
    // The luminance the look's saturation keeps and its tints are weighed by,
    // of the screen's encoded values (ToneCurveGlsl's kLookLuminance).
    const glm::vec3 kLuminance(0.2126f, 0.7152f, 0.0722f);

    // What the shader is handed at most and at least: an S-curve past these
    // powers is a cliff, and a saturation past this one a smear.
    constexpr float kLeastContrast = 0.25f;
    constexpr float kMostContrast = 4.0f;
    constexpr float kMostSaturation = 3.0f;

    float FiniteOr(float value, float otherwise)
    {
        return std::isfinite(value) ? value : otherwise;
    }

    // "#RRGGBB" (the '#' optional) as three encoded channels, 0 to 1; false
    // for anything else.
    bool ReadColor(const std::string& hex, glm::vec3& outColor)
    {
        std::string digits = (!hex.empty() && hex[0] == '#') ? hex.substr(1) : hex;
        if (digits.size() != 6)
        {
            return false;
        }
        try
        {
            outColor.r = std::stoi(digits.substr(0, 2), nullptr, 16) / 255.0f;
            outColor.g = std::stoi(digits.substr(2, 2), nullptr, 16) / 255.0f;
            outColor.b = std::stoi(digits.substr(4, 2), nullptr, 16) / 255.0f;
            return true;
        }
        catch (const std::exception&)
        {
            return false;
        }
    }

    // A tint as the shader multiplies by it, less one: the colour over its own
    // luminance (so a tint moves the hue, not the brightness) less one, times
    // its amount. None for no amount, or a colour that cannot be read or is
    // black.
    glm::vec3 TintOf(const std::string& hex, float amount)
    {
        float share = std::clamp(FiniteOr(amount, 0.0f), 0.0f, 1.0f);
        glm::vec3 color(1.0f);
        if (share <= 0.0f || !ReadColor(hex, color))
        {
            return glm::vec3(0.0f);
        }
        float luminance = glm::dot(color, kLuminance);
        if (luminance <= 1e-4f)
        {
            return glm::vec3(0.0f);
        }
        return share * (color / luminance - glm::vec3(1.0f));
    }

    // The look's S-curve on one value, 0 to 1, at a power: the shader's with
    // the look's contrast, and its undoing with the reciprocal.
    float Contrasted(float value, float power)
    {
        float rising = std::pow(value, power);
        float falling = std::pow(1.0f - value, power);
        return rising / std::max(rising + falling, 1e-6f);
    }
}

CameraLook CameraLooks::From(const EnvironmentSpec& environment)
{
    CameraLook look;
    look.contrast = std::clamp(FiniteOr(environment.cameraLookContrast, 1.0f), kLeastContrast, kMostContrast);
    look.saturation = std::clamp(FiniteOr(environment.cameraLookSaturation, 1.0f), 0.0f, kMostSaturation);
    look.shadows = TintOf(environment.cameraLookShadowsHex, environment.cameraLookShadowsAmount);
    look.highlights = TintOf(environment.cameraLookHighlightsHex, environment.cameraLookHighlightsAmount);
    look.isOn = look.contrast != 1.0f || look.saturation != 1.0f || look.shadows != glm::vec3(0.0f) ||
                look.highlights != glm::vec3(0.0f);
    return look;
}

glm::vec3 CameraLooks::Undo(const glm::vec3& encoded, const CameraLook& look)
{
    if (!look.isOn)
    {
        return encoded;
    }
    glm::vec3 toned = glm::clamp(encoded, glm::vec3(0.0f), glm::vec3(1.0f));
    // The tints scaled each channel by the luminance before them, which the
    // saturation kept, so that luminance is found again by repeating the
    // division from the toned one: each tint is a small factor that changes
    // slowly with it, and a few steps settle it.
    glm::vec3 graded = toned;
    for (int step = 0; step < 8; ++step)
    {
        float brightness = std::clamp(glm::dot(graded, kLuminance), 0.0f, 1.0f);
        float darkness = 1.0f - brightness;
        glm::vec3 factor =
            glm::vec3(1.0f) + darkness * darkness * look.shadows + brightness * brightness * look.highlights;
        graded = toned / glm::max(factor, glm::vec3(1e-4f));
    }
    float luminance = glm::dot(graded, kLuminance);
    glm::vec3 contrasted = (look.saturation > 1e-4f)
                               ? glm::vec3(luminance) + (graded - glm::vec3(luminance)) / look.saturation
                               : glm::vec3(luminance);
    glm::vec3 before;
    for (int channel = 0; channel < 3; ++channel)
    {
        before[channel] = Contrasted(std::clamp(contrasted[channel], 0.0f, 1.0f), 1.0f / look.contrast);
    }
    return before;
}

CameraLooks::Locations CameraLooks::Find(unsigned int program)
{
    Locations locations;
    locations.isOn = glGetUniformLocation(program, "u_hasLook");
    locations.contrast = glGetUniformLocation(program, "u_lookContrast");
    locations.saturation = glGetUniformLocation(program, "u_lookSaturation");
    locations.shadows = glGetUniformLocation(program, "u_lookShadows");
    locations.highlights = glGetUniformLocation(program, "u_lookHighlights");
    return locations;
}

void CameraLooks::Upload(const Locations& locations, const CameraLook& look)
{
    glUniform1i(locations.isOn, look.isOn ? 1 : 0);
    glUniform1f(locations.contrast, look.contrast);
    glUniform1f(locations.saturation, look.saturation);
    glUniform3fv(locations.shadows, 1, glm::value_ptr(look.shadows));
    glUniform3fv(locations.highlights, 1, glm::value_ptr(look.highlights));
}
