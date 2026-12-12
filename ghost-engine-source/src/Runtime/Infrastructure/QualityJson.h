#pragma once
#include "Infrastructure/DisplaySettings.h"

#include <nlohmann/json.hpp>

// The quality block of display.json and of set_display (QualitySettings,
// graphics-quality.md M2): written whole, and read over what is given, the
// rest left as it was. Defined in WindowService.cpp, beside the rest of
// display.json.
nlohmann::json QualityJson(const QualitySettings& quality);
void ReadQualityJson(const nlohmann::json& json, QualitySettings& quality);
