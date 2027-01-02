#include "Contexts/Game/GroundLayerLookFields.h"

#include "Infrastructure/HexColor.h"

#include <cmath>
#include <limits>

namespace
{
    // No bound on that side.
    constexpr float kNone = std::numeric_limits<float>::infinity();

    // A number, with the range GroundLayer::Problem gives it alone (none for
    // one it does not bound): least to most, above least alone when
    // isAboveLeast.
    GroundLayerLookField Number(const char* name, const char* group, float GroundLayerLook::*member,
                                float least = -kNone, float most = kNone, bool isAboveLeast = false)
    {
        GroundLayerLookField field;
        field.name = name;
        field.group = group;
        field.kind = GroundLayerLookField::Kind::Number;
        field.number = member;
        field.least = least;
        field.most = most;
        field.isAboveLeast = isAboveLeast;
        return field;
    }

    GroundLayerLookField Color(const char* name, const char* group, glm::vec3 GroundLayerLook::*member)
    {
        GroundLayerLookField field;
        field.name = name;
        field.group = group;
        field.kind = GroundLayerLookField::Kind::Color;
        field.color = member;
        return field;
    }

    GroundLayerLookField Toggle(const char* name, const char* group, bool GroundLayerLook::*member)
    {
        GroundLayerLookField field;
        field.name = name;
        field.group = group;
        field.kind = GroundLayerLookField::Kind::Toggle;
        field.toggle = member;
        return field;
    }
}

const std::vector<GroundLayerLookField>& GroundLayerLookFields::All()
{
    // Grouped as the Inspector folds them (ground-layer-component.md D9):
    // Basic open, the rest folded.
    static const std::vector<GroundLayerLookField> fields = {
        Color("color", "Basic", &GroundLayerLook::color),
        Number("roughness", "Basic", &GroundLayerLook::roughness, 0.0f, 1.0f),
        Number("grain", "Basic", &GroundLayerLook::grain, 0.0f, 1.0f),
        Number("grainMetres", "Basic", &GroundLayerLook::grainMetres, 0.0f, kNone, true),
        Number("edgeShade", "Basic", &GroundLayerLook::edgeShade, 0.0f, 1.0f),
        Number("rippleHeightMetres", "Basic", &GroundLayerLook::rippleHeightMetres, 0.0f, kNone),
        Number("rippleMetres", "Basic", &GroundLayerLook::rippleMetres, 0.0f, kNone, true),
        Number("slopeLight", "Light", &GroundLayerLook::slopeLight, 0.0f, 8.0f),
        Number("shadeSlopeLight", "Light", &GroundLayerLook::shadeSlopeLight, -kNone, 8.0f),
        Number("diffuseRoughness", "Light", &GroundLayerLook::diffuseRoughness, 0.0f, 1.0f),
        Number("sheen", "Light", &GroundLayerLook::sheen, 0.0f, kNone),
        Number("sheenRoughness", "Light", &GroundLayerLook::sheenRoughness, 0.0f, 1.0f),
        Number("glitter", "Light", &GroundLayerLook::glitter, 0.0f, kNone),
        Number("glitterMetres", "Light", &GroundLayerLook::glitterMetres, 0.0f, kNone, true),
        Number("glitterSpreadDegrees", "Light", &GroundLayerLook::glitterSpreadDegrees, 0.0f, 80.0f, true),
        Number("glitterShare", "Light", &GroundLayerLook::glitterShare, 0.0f, 1.0f),
        Number("glow", "Light", &GroundLayerLook::glow, 0.0f, kNone),
        Color("glowColor", "Light", &GroundLayerLook::glowColor),
        Number("glowMetres", "Light", &GroundLayerLook::glowMetres, 0.02f, 5.0f),
        Number("glowRipples", "Light", &GroundLayerLook::glowRipples, 0.0f, 1.0f),
        Number("rippleCrispness", "Ripples", &GroundLayerLook::rippleCrispness, 0.0f, 1.0f),
        Number("rippleRelief", "Ripples", &GroundLayerLook::rippleRelief, 0.0f, 1.0f),
        Number("rippleHighlight", "Ripples", &GroundLayerLook::rippleHighlight, 0.0f, 1.0f),
        Number("rippleVariety", "Ripples", &GroundLayerLook::rippleVariety, 0.0f, 1.0f),
        Number("ripplePatchMetres", "Ripples", &GroundLayerLook::ripplePatchMetres, 0.0f, kNone, true),
        Number("rippleCellMetres", "Ripples", &GroundLayerLook::rippleCellMetres, 0.0f, kNone),
        Number("rippleCellTurnDegrees", "Ripples", &GroundLayerLook::rippleCellTurnDegrees, 0.0f, 90.0f),
        Number("rippleCellSpread", "Ripples", &GroundLayerLook::rippleCellSpread, 0.0f, 0.5f),
        Number("rippleCellSeamMetres", "Ripples", &GroundLayerLook::rippleCellSeamMetres, 0.0f, kNone, true),
        Number("smoothSlopeDegrees", "Ripples", &GroundLayerLook::smoothSlopeDegrees, 0.0f, 85.0f),
        Number("smoothSlopeFadeDegrees", "Ripples", &GroundLayerLook::smoothSlopeFadeDegrees, 0.0f, 45.0f, true),
        Number("smoothLeeDegrees", "Ripples", &GroundLayerLook::smoothLeeDegrees, 0.0f, 180.0f),
        Number("smoothLeeFadeDegrees", "Ripples", &GroundLayerLook::smoothLeeFadeDegrees, 0.0f, 90.0f, true),
        Number("largeRippleHeightMetres", "Large ripples", &GroundLayerLook::largeRippleHeightMetres, 0.0f, kNone),
        Number("largeRippleMetres", "Large ripples", &GroundLayerLook::largeRippleMetres, 0.0f, kNone, true),
        Number("largeRippleCalm", "Large ripples", &GroundLayerLook::largeRippleCalm, 0.0f, 1.0f),
        Number("largeRippleFarMetres", "Large ripples", &GroundLayerLook::largeRippleFarMetres, 0.0f, kNone),
        Number("largeRippleFarShare", "Large ripples", &GroundLayerLook::largeRippleFarShare, 0.0f, 1.0f),
        Color("patchColor", "Colour", &GroundLayerLook::patchColor),
        Number("patchAmount", "Colour", &GroundLayerLook::patchAmount, 0.0f, 1.0f),
        Number("patchMetres", "Colour", &GroundLayerLook::patchMetres, 0.0f, kNone, true),
        Number("streakAmount", "Colour", &GroundLayerLook::streakAmount, 0.0f, 1.0f),
        Number("streakMetres", "Colour", &GroundLayerLook::streakMetres, 0.0f, kNone, true),
        Color("floorColor", "Colour", &GroundLayerLook::floorColor),
        Number("floorAmount", "Colour", &GroundLayerLook::floorAmount, 0.0f, 1.0f),
        Number("floorMetres", "Colour", &GroundLayerLook::floorMetres, 0.0f, kNone, true),
        Number("reliefMetres", "Colour", &GroundLayerLook::reliefMetres, 1.0f, 2000.0f),
        Color("crestColor", "Colour", &GroundLayerLook::crestColor),
        Number("crestAmount", "Colour", &GroundLayerLook::crestAmount, 0.0f, 1.0f),
        Number("crestMetres", "Colour", &GroundLayerLook::crestMetres, 0.0f, kNone, true),
        Color("footColor", "Colour", &GroundLayerLook::footColor),
        Number("footAmount", "Colour", &GroundLayerLook::footAmount, 0.0f, 1.0f),
        Number("footMetres", "Colour", &GroundLayerLook::footMetres, 0.0f, kNone, true),
        Color("shadeColor", "Shade", &GroundLayerLook::shadeColor),
        Number("shadeAmount", "Shade", &GroundLayerLook::shadeAmount, 0.0f, 1.0f),
        Number("shadeEdge", "Shade", &GroundLayerLook::shadeEdge, 0.0f, 1.0f),
        Number("shadeSoftness", "Shade", &GroundLayerLook::shadeSoftness, 0.0f, 2.0f, true),
        Color("shadowEdgeColor", "Shade", &GroundLayerLook::shadowEdgeColor),
        Number("shadowEdgeAmount", "Shade", &GroundLayerLook::shadowEdgeAmount, 0.0f, 1.0f),
        Number("shadowEdgeInside", "Shade", &GroundLayerLook::shadowEdgeInside, 0.0f, 1.0f),
        Number("shadeSky", "Shade", &GroundLayerLook::shadeSky, 0.0f, 2.0f),
        Number("shadeSkyMetres", "Shade", &GroundLayerLook::shadeSkyMetres, 2.0f, 100.0f),
        Number("shadeRipples", "Shade", &GroundLayerLook::shadeRipples, 0.0f, 2.0f),
        Number("brushAmount", "Brush and contours", &GroundLayerLook::brushAmount),
        Number("brushMetres", "Brush and contours", &GroundLayerLook::brushMetres),
        Number("brushLength", "Brush and contours", &GroundLayerLook::brushLength),
        Number("brushContour", "Brush and contours", &GroundLayerLook::brushContour),
        Number("brushCrispness", "Brush and contours", &GroundLayerLook::brushCrispness),
        Number("contourAmount", "Brush and contours", &GroundLayerLook::contourAmount),
        Number("contourMetres", "Brush and contours", &GroundLayerLook::contourMetres),
        Number("contourPixels", "Brush and contours", &GroundLayerLook::contourPixels),
        Number("contourReach", "Brush and contours", &GroundLayerLook::contourReach),
        Number("contourWobbleMetres", "Brush and contours", &GroundLayerLook::contourWobbleMetres),
        Number("scarpMetres", "Scarps", &GroundLayerLook::scarpMetres, 0.0f, kNone),
        Number("scarpWarp", "Scarps", &GroundLayerLook::scarpWarp, 0.0f, kNone),
        Number("scarpLevels", "Scarps", &GroundLayerLook::scarpLevels, 0.0f, kNone, true),
        Number("scarpHeightMetres", "Scarps", &GroundLayerLook::scarpHeightMetres, 0.0f, kNone),
        Number("scarpSharpness", "Scarps", &GroundLayerLook::scarpSharpness, 0.5f, 0.99f),
        Number("scarpSparseness", "Scarps", &GroundLayerLook::scarpSparseness, 0.0f, 1.0f),
        Number("scarpStretch", "Scarps", &GroundLayerLook::scarpStretch, 1.0f, kNone),
        Number("scarpRippleHeightMetres", "Scarps", &GroundLayerLook::scarpRippleHeightMetres, 0.0f, kNone),
        Number("scarpRippleLevels", "Scarps", &GroundLayerLook::scarpRippleLevels, 0.0f, kNone, true),
        Number("scarpRipplePatch", "Scarps", &GroundLayerLook::scarpRipplePatch, 0.0f, 1.0f),
        Number("scarpRippleKeep", "Scarps", &GroundLayerLook::scarpRippleKeep, 0.0f, 1.0f),
        Number("scarpReachMetres", "Scarps", &GroundLayerLook::scarpReachMetres, 0.0f, kNone, true),
        Number("speckle", "Grain", &GroundLayerLook::speckle, 0.0f, 1.0f),
        Number("specklePixels", "Grain", &GroundLayerLook::specklePixels, 1.0f, 16.0f),
        Number("speckleReachMetres", "Grain", &GroundLayerLook::speckleReachMetres, 0.0f, kNone),
        Number("grainRelief", "Grain", &GroundLayerLook::grainRelief, 0.0f, 2.0f),
        Number("worldGrainMetres", "Grain", &GroundLayerLook::worldGrainMetres, 0.0f, 0.1f),
        Number("worldGrainRelief", "Grain", &GroundLayerLook::worldGrainRelief, 0.0f, 2.0f),
        Number("worldGrainVariety", "Grain", &GroundLayerLook::worldGrainVariety, 0.0f, 1.0f),
        Number("stoneSpacingMetres", "Stones and crumbs", &GroundLayerLook::stoneSpacingMetres, 0.0f, 1.0f),
        Number("stoneMetres", "Stones and crumbs", &GroundLayerLook::stoneMetres, 0.0f, 0.05f, true),
        Number("stoneBare", "Stones and crumbs", &GroundLayerLook::stoneBare, 0.0f, 1.0f),
        Number("pebbleSpacingMetres", "Stones and crumbs", &GroundLayerLook::pebbleSpacingMetres, 0.0f, 10.0f),
        Number("pebbleMetres", "Stones and crumbs", &GroundLayerLook::pebbleMetres, 0.0f, 0.2f, true),
        Number("crumbSpacingMetres", "Stones and crumbs", &GroundLayerLook::crumbSpacingMetres, 0.0f, 1.0f, true),
        Number("crumbMetres", "Stones and crumbs", &GroundLayerLook::crumbMetres, 0.0f, 0.25f),
        Number("crumbAmount", "Stones and crumbs", &GroundLayerLook::crumbAmount, 0.0f, 1.0f),
        Number("crumbReachMetres", "Stones and crumbs", &GroundLayerLook::crumbReachMetres, 0.0f, 4.0f),
        Number("markShade", "Marks", &GroundLayerLook::markShade, 0.0f, 1.0f),
        Number("markSmoothing", "Marks", &GroundLayerLook::markSmoothing, 0.0f, 1.0f),
        Number("pressedMarkShade", "Marks", &GroundLayerLook::pressedMarkShade, 0.0f, 1.0f),
        Number("markRelief", "Marks", &GroundLayerLook::markRelief, 0.0f, 2.0f),
        Number("markReliefMetres", "Marks", &GroundLayerLook::markReliefMetres, 0.0f, kNone, true),
        Toggle("lip", "Edge", &GroundLayerLook::lip),
        Number("lipMetres", "Edge", &GroundLayerLook::lipMetres, 0.0f, kNone),
        Number("lipShadow", "Edge", &GroundLayerLook::lipShadow, 0.0f, 1.0f),
        Number("lipShade", "Edge", &GroundLayerLook::lipShade, 0.0f, 1.0f),
        Number("lipCrease", "Edge", &GroundLayerLook::lipCrease, 0.0f, 1.0f),
        Number("lipSwell", "Edge", &GroundLayerLook::lipSwell, 0.0f, 2.0f),
        Toggle("coversSides", "Edge", &GroundLayerLook::coversSides),
        Toggle("standsOnLevelGround", "Edge", &GroundLayerLook::standsOnLevelGround),
        Color("roadColor", "Road", &GroundLayerLook::roadColor),
        Color("roadPaintColor", "Road", &GroundLayerLook::roadPaintColor),
        Number("roadRoughness", "Road", &GroundLayerLook::roadRoughness, 0.0f, 1.0f),
        Number("roadLineMetres", "Road", &GroundLayerLook::roadLineMetres, 0.0f, 2.0f),
        Number("roadEdgeInsetMetres", "Road", &GroundLayerLook::roadEdgeInsetMetres, 0.0f, kNone),
        Number("roadDashMetres", "Road", &GroundLayerLook::roadDashMetres, 0.0f, kNone),
        Number("roadDashPeriodMetres", "Road", &GroundLayerLook::roadDashPeriodMetres, 0.0f, kNone, true),
        Number("roadWear", "Road", &GroundLayerLook::roadWear, 0.0f, 1.0f),
        Number("roadCracks", "Road", &GroundLayerLook::roadCracks, 0.0f, 1.0f),
        Number("roadRelief", "Road", &GroundLayerLook::roadRelief, 0.0f, 4.0f),
        Number("roadSkyTint", "Road", &GroundLayerLook::roadSkyTint, 0.0f, 1.0f),
        Number("roadFarDustMetres", "Road", &GroundLayerLook::roadFarDustMetres, 0.0f, kNone),
        Color("roadFarDustColor", "Road", &GroundLayerLook::roadFarDustColor),
        Number("roadFarDust", "Road", &GroundLayerLook::roadFarDust, 0.0f, 1.0f),
        Color("wetColor", "Wet", &GroundLayerLook::wetColor),
        Number("dropMetres", "Wet", &GroundLayerLook::dropMetres, 0.0f, kNone, true),
        Color("deepColor", "Beneath", &GroundLayerLook::deepColor),
        Number("deepAmount", "Beneath", &GroundLayerLook::deepAmount, 0.0f, 2.0f),
        Number("deepCrustMetres", "Beneath", &GroundLayerLook::deepCrustMetres, 0.0f, 1.0f),
        Number("deepFadeMetres", "Beneath", &GroundLayerLook::deepFadeMetres, 0.0f, 1.0f, true),
        Color("deeperColor", "Beneath", &GroundLayerLook::deeperColor),
        Number("deeperMetres", "Beneath", &GroundLayerLook::deeperMetres, 0.0f, 10.0f),
        Number("strataAmount", "Beneath", &GroundLayerLook::strataAmount, 0.0f, 1.0f),
        Number("strataMetres", "Beneath", &GroundLayerLook::strataMetres, 0.0f, 1.0f, true),
        Number("strataBendMetres", "Beneath", &GroundLayerLook::strataBendMetres, 0.0f, 10.0f),
        Number("strataLevelShare", "Beneath", &GroundLayerLook::strataLevelShare, 0.0f, 1.0f),
        Number("floorReliefMetres", "Floor relief", &GroundLayerLook::floorReliefMetres, 0.0f, 0.5f),
        Number("floorReliefReachMetres", "Floor relief", &GroundLayerLook::floorReliefReachMetres, 0.0f, kNone, true),
        Number("floorReliefShadow", "Floor relief", &GroundLayerLook::floorReliefShadow, 0.0f, 1.0f),
        Number("floorReliefOcclusion", "Floor relief", &GroundLayerLook::floorReliefOcclusion, 0.0f, 1.0f),
        Number("floorFill", "Floor relief", &GroundLayerLook::floorFill, 0.0f, 4.0f),
        Number("floorSun", "Floor relief", &GroundLayerLook::floorSun, 0.0f, 4.0f),
        Number("floorStones", "Floor variety", &GroundLayerLook::floorStones, 0.0f, 256.0f),
        Number("floorCornerStone", "Floor variety", &GroundLayerLook::floorCornerStone, 0.0f, 0.5f),
        Number("floorStoneTone", "Floor variety", &GroundLayerLook::floorStoneTone, 0.0f, 1.0f),
        Number("floorStoneSink", "Floor variety", &GroundLayerLook::floorStoneSink, 0.0f, 1.0f),
        Number("floorNewStones", "Floor variety", &GroundLayerLook::floorNewStones, 0.0f, 1.0f),
        Number("floorNewStoneTone", "Floor variety", &GroundLayerLook::floorNewStoneTone, 0.0f, 1.0f),
        Number("floorPatchMetres", "Floor variety", &GroundLayerLook::floorPatchMetres, 0.0f, kNone, true),
        Number("floorPatchTone", "Floor variety", &GroundLayerLook::floorPatchTone, 0.0f, 1.0f),
        Number("floorSpecialStones", "Floor variety", &GroundLayerLook::floorSpecialStones, 0.0f, 1.0f),
        Number("floorSpecialKinds", "Floor variety", &GroundLayerLook::floorSpecialKinds, 0.0f, 16.0f),
        Number("floorSpecialColumn", "Floor variety", &GroundLayerLook::floorSpecialColumn, 0.0f, 255.0f),
        Number("floorSpecialRow", "Floor variety", &GroundLayerLook::floorSpecialRow, 0.0f, 255.0f),
        Color("floorLeftColor", "Floor variety", &GroundLayerLook::floorLeftColor),
        Number("floorLeftInJoints", "Floor variety", &GroundLayerLook::floorLeftInJoints, 0.0f, 1.0f),
        Number("floorLeftLevel", "Floor variety", &GroundLayerLook::floorLeftLevel, 0.0f, 1.0f),
        Number("floorLeftMetres", "Floor variety", &GroundLayerLook::floorLeftMetres, 0.0f, kNone, true),
        Number("floorLeftDust", "Floor variety", &GroundLayerLook::floorLeftDust, 0.0f, 1.0f),
        Number("floorPolish", "Floor polish", &GroundLayerLook::floorPolish, 0.0f, 3.0f),
        Number("floorPolishRoughness", "Floor polish", &GroundLayerLook::floorPolishRoughness, 0.05f, 1.0f),
        Number("floorPolishVariety", "Floor polish", &GroundLayerLook::floorPolishVariety, 0.0f, 1.0f),
        Number("floorMirror", "Floor polish", &GroundLayerLook::floorMirror, 0.0f, 1.0f),
        Number("floorSkyTint", "Floor polish", &GroundLayerLook::floorSkyTint, 0.0f, 1.0f),
        Number("flowSpeedMetres", "Flow", &GroundLayerLook::flowSpeedMetres, 0.0f, 20.0f),
        Number("flowPeriodSeconds", "Flow", &GroundLayerLook::flowPeriodSeconds, 0.1f, 10.0f),
        Number("flowStreak", "Flow", &GroundLayerLook::flowStreak, 0.0f, 1.0f),
        Number("flowFromDegrees", "Flow", &GroundLayerLook::flowFromDegrees, 0.0f, 89.0f),
        Number("flowWholeDegrees", "Flow", &GroundLayerLook::flowWholeDegrees, 0.0f, 89.0f, true),
    };
    return fields;
}

const GroundLayerLookField* GroundLayerLookFields::Find(const std::string& name)
{
    for (const GroundLayerLookField& field : All())
    {
        if (name == field.name)
        {
            return &field;
        }
    }
    return nullptr;
}

bool GroundLayerLookFields::IsSame(const GroundLayerLookField& field, const GroundLayerLook& first,
                                   const GroundLayerLook& second)
{
    switch (field.kind)
    {
    case GroundLayerLookField::Kind::Number:
        return first.*(field.number) == second.*(field.number);
    case GroundLayerLookField::Kind::Color:
        return first.*(field.color) == second.*(field.color);
    case GroundLayerLookField::Kind::Toggle:
        return first.*(field.toggle) == second.*(field.toggle);
    }
    return true;
}

std::string GroundLayerLookFields::ExactHex(const glm::vec3& color)
{
    for (int channel = 0; channel < 3; ++channel)
    {
        float bytes = color[channel] * 255.0f;
        if (bytes < 0.0f || bytes > 255.0f || std::abs(bytes - std::round(bytes)) > 1.0e-3f)
        {
            return "";
        }
    }
    return HexColor::Format(Vector4(color.r, color.g, color.b, 1.0f));
}

bool GroundLayerLookFields::ParseHex(const std::string& text, glm::vec3& outColor)
{
    // Six digits only: a layer's colours have no alpha.
    size_t digitCount = text.size() - ((!text.empty() && text[0] == '#') ? 1 : 0);
    Vector4 parsed;
    if (digitCount != 6 || !HexColor::TryParse(text, parsed))
    {
        return false;
    }
    outColor = glm::vec3(parsed.r, parsed.g, parsed.b);
    return true;
}
