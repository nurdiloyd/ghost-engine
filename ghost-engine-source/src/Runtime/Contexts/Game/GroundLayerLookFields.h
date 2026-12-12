#pragma once

#include "Contexts/Game/GroundLayer.h"

#include <glm/glm.hpp>

#include <limits>
#include <string>
#include <vector>

// Every field of a GroundLayerLook by the name a scene file and the Inspector
// give it, in the group the Inspector shows it in, so the parser, the
// Inspector and the Architect read one list and none of them can miss a field
// (ground-layer-component.md D3, D9). A new field of GroundLayerLook is a
// line here.
struct GroundLayerLookField
{
    enum class Kind
    {
        Number,
        Color,
        Toggle
    };

    const char* name = "";
    const char* group = "";
    Kind kind = Kind::Number;
    float GroundLayerLook::*number = nullptr;
    // A number's range, as GroundLayer::Problem bounds it alone: least to
    // most, above least alone when isAboveLeast. What it bounds against
    // another field (a dash no longer than its period, a stone a fifth of
    // its spacing, the flow whole past where it starts) Problem still says.
    float least = -std::numeric_limits<float>::infinity();
    float most = std::numeric_limits<float>::infinity();
    bool isAboveLeast = false;
    glm::vec3 GroundLayerLook::*color = nullptr;
    bool GroundLayerLook::*toggle = nullptr;
};

namespace GroundLayerLookFields
{
    // Every field, group by group, Basic first.
    const std::vector<GroundLayerLookField>& All();
    // The one by that name, or null.
    const GroundLayerLookField* Find(const std::string& name);
    // Whether the field holds the same in both.
    bool IsSame(const GroundLayerLookField& field, const GroundLayerLook& first, const GroundLayerLook& second);
    // A colour as a scene file writes it: "#rrggbb" when its channels are
    // bytes exactly, else none (empty), so a colour that is not one is
    // written as its numbers and read back as it was.
    std::string ExactHex(const glm::vec3& color);
    // "#RRGGBB" (the '#' may be left out) into channels 0 to 1; false, and
    // `outColor` untouched, for anything else.
    bool ParseHex(const std::string& text, glm::vec3& outColor);
}
