#include "Contexts/Game/SceneParser.h"
#include "Contexts/Game/DefaultCamera.h"
#include "Contexts/Game/GroundLayerLookFields.h"
#include "Contexts/Game/ParticleMotionFields.h"
#include "Contexts/Game/VeilLookFields.h"
#include "Contexts/Game/WorldConstants.h"
#include "Infrastructure/HexColor.h"
#include "Infrastructure/Particles.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

using json = nlohmann::json;
using ordered_json = nlohmann::ordered_json;

namespace
{
    // The two fenced-block language tags. kEditFenceTag is a superset of
    // kFenceTag as a raw substring, so a plain find(kFenceTag) would match an
    // edit block by mistake. LocateBlock guards against that by requiring a
    // boundary character right after the tag (see below).
    // Sets `target` from obj[key] only when that field is present with the
    // expected JSON type — an absent or wrong-typed field leaves the optional
    // empty, so a bad field is skipped rather than aborting the whole parse.
    void ReadOptionalFloat(const json& obj, const char* key, std::optional<float>& target)
    {
        if (obj.contains(key) && obj[key].is_number())
        {
            target = obj[key].get<float>();
        }
    }

    void ReadOptionalString(const json& obj, const char* key, std::optional<std::string>& target)
    {
        if (obj.contains(key) && obj[key].is_string())
        {
            target = obj[key].get<std::string>();
        }
    }

    void ReadOptionalBool(const json& obj, const char* key, std::optional<bool>& target)
    {
        if (obj.contains(key) && obj[key].is_boolean())
        {
            target = obj[key].get<bool>();
        }
    }

    // A whole number. One written with a fraction is rounded, since a model
    // may write 2.0 for 2; one past what an int holds is skipped.
    void ReadOptionalInt(const json& obj, const char* key, std::optional<int>& target)
    {
        if (obj.contains(key) && obj[key].is_number())
        {
            double value = obj[key].get<double>();
            if (std::isfinite(value) && value >= static_cast<double>(std::numeric_limits<int>::min()) &&
                value <= static_cast<double>(std::numeric_limits<int>::max()))
            {
                target = static_cast<int>(std::lround(value));
            }
        }
    }

    // A MeshRenderer's lods (MeshLod.h): each an object naming its mesh and
    // from how far it is drawn. An entry that names no mesh is left out, and
    // a list that is not one leaves the lods as they were.
    void ReadOptionalLods(const json& obj, std::optional<std::vector<MeshLod>>& target)
    {
        if (!obj.contains("lods") || !obj["lods"].is_array())
        {
            return;
        }
        std::vector<MeshLod> lods;
        for (const json& entry : obj["lods"])
        {
            if (!entry.is_object() || !entry.contains("mesh") || !entry["mesh"].is_string() ||
                entry["mesh"].get<std::string>().empty())
            {
                continue;
            }
            MeshLod lod;
            lod.mesh = entry["mesh"].get<std::string>();
            if (entry.contains("fromDistance") && entry["fromDistance"].is_number())
            {
                lod.fromDistance = entry["fromDistance"].get<float>();
            }
            lods.push_back(lod);
        }
        target = lods;
    }

    // The same, for a field that always has a value: set only from a present
    // field of the right type, so a model that writes "0.4" as a string loses
    // that one field rather than the whole scene.
    void ReadFloat(const json& obj, const char* key, float& target)
    {
        if (obj.contains(key) && obj[key].is_number())
        {
            target = obj[key].get<float>();
        }
    }

    void ReadString(const json& obj, const char* key, std::string& target)
    {
        if (obj.contains(key) && obj[key].is_string())
        {
            target = obj[key].get<std::string>();
        }
    }

    // A transform's "rotation": {"x", "y", "z", "w"}, read whole. A missing or
    // wrong-typed component is its value in no turn (0, or 1 for w), and what is
    // read is normalised, so no scene can hand the renderer a quaternion that
    // stretches as well as turns. False when there is no rotation object at
    // all, which leaves `outRotation` as it was.
    bool ReadRotation(const json& transform, Rotation& outRotation)
    {
        if (!transform.contains("rotation") || !transform["rotation"].is_object())
        {
            return false;
        }

        const auto& rotationJson = transform["rotation"];
        Rotation rotation;
        ReadFloat(rotationJson, "x", rotation.x);
        ReadFloat(rotationJson, "y", rotation.y);
        ReadFloat(rotationJson, "z", rotation.z);
        ReadFloat(rotationJson, "w", rotation.w);
        outRotation = RotationMath::Normalized(rotation);
        return true;
    }

    // The "environment" object of a full scene. Its JSON names are the ones the
    // prompt teaches ("sunDirection", "sunColor", ...), not the member names. A
    // "lighting" the engine does not know is said into `outProblems`, for the
    // build's scene check to tell, and read as raster.
    void ReadEnvironment(const json& environmentJson, EnvironmentSpec& environment,
                         std::vector<std::string>& outProblems)
    {
        if (environmentJson.contains("sunDirection") && environmentJson["sunDirection"].is_object())
        {
            const auto& sunDirection = environmentJson["sunDirection"];
            ReadFloat(sunDirection, "x", environment.sunDirectionX);
            ReadFloat(sunDirection, "y", environment.sunDirectionY);
            ReadFloat(sunDirection, "z", environment.sunDirectionZ);
        }
        // The sun by the hour (photoreal.md M6a), which sunDirection then is not.
        if (environmentJson.contains("sunTime"))
        {
            const json& sunTime = environmentJson["sunTime"];
            if (!sunTime.is_object())
            {
                outProblems.push_back("The environment's \"sunTime\" is " + sunTime.dump() +
                                      "; it is {\"hour\": 16, \"latitude\": 45, \"dayOfYear\": 172, \"north\": 0} "
                                      "(any of them left out keeps its default), and was read as no sun time.");
            }
            else
            {
                environment.hasSunTime = true;
                ReadFloat(sunTime, "hour", environment.sunHour);
                ReadFloat(sunTime, "latitude", environment.sunLatitude);
                ReadFloat(sunTime, "dayOfYear", environment.sunDayOfYear);
                ReadFloat(sunTime, "north", environment.sunNorth);
            }
        }
        ReadString(environmentJson, "sunColor", environment.sunColorHex);
        ReadFloat(environmentJson, "sunIntensity", environment.sunIntensity);
        ReadFloat(environmentJson, "exposure", environment.exposure);
        ReadString(environmentJson, "ambientColor", environment.ambientColorHex);
        ReadString(environmentJson, "skyColor", environment.skyColorHex);
        // The light's colours (Sands E27).
        ReadString(environmentJson, "bounceColor", environment.bounceColorHex);
        ReadString(environmentJson, "shadeColor", environment.shadeColorHex);
        ReadFloat(environmentJson, "shadeAmount", environment.shadeAmount);
        ReadString(environmentJson, "sunEdgeColor", environment.sunEdgeColorHex);
        ReadFloat(environmentJson, "sunEdgeWidth", environment.sunEdgeWidth);
        // A stylised light (Sands E28).
        if (environmentJson.contains("cel"))
        {
            const json& cel = environmentJson["cel"];
            if (!cel.is_object())
            {
                outProblems.push_back("The environment's \"cel\" is " + cel.dump() +
                                      "; it is {\"edge\": 0.1, \"width\": 0.15, \"amount\": 0.7} (any of them "
                                      "left out keeps its default), and was read as no cel.");
            }
            else
            {
                environment.hasCel = true;
                ReadFloat(cel, "edge", environment.celEdge);
                ReadFloat(cel, "width", environment.celWidth);
                ReadFloat(cel, "amount", environment.celAmount);
                ReadFloat(cel, "bands", environment.celBands);
                ReadFloat(cel, "shine", environment.celShine);
                ReadFloat(cel, "near", environment.celNearMetres);
            }
        }
        // The light through a ramp of designed colours (Sands E61b).
        if (environmentJson.contains("lightRamp"))
        {
            const json& ramp = environmentJson["lightRamp"];
            if (!ramp.is_object())
            {
                outProblems.push_back("The environment's \"lightRamp\" is " + ramp.dump() +
                                      "; it is {\"shade\": \"#9A5A50\", \"turn\": \"#E8945A\", \"lit\": "
                                      "\"#FFFFFF\", \"edge\": 0.15, \"softness\": 0.3, \"amount\": 1, "
                                      "\"highlight\": 1} (any of them left out keeps its default), and was read as "
                                      "no ramp.");
            }
            else
            {
                environment.hasLightRamp = true;
                ReadString(ramp, "shade", environment.lightRampShadeHex);
                ReadString(ramp, "turn", environment.lightRampTurnHex);
                ReadString(ramp, "lit", environment.lightRampLitHex);
                ReadFloat(ramp, "edge", environment.lightRampEdge);
                ReadFloat(ramp, "softness", environment.lightRampSoftness);
                ReadFloat(ramp, "amount", environment.lightRampAmount);
                ReadFloat(ramp, "highlight", environment.lightRampHighlight);
                ReadFloat(ramp, "grain", environment.lightRampGrain);
                ReadFloat(ramp, "grainPixels", environment.lightRampGrainPixels);
            }
        }
        // What stands painted (Sands E61d).
        if (environmentJson.contains("meshPaint"))
        {
            const json& paint = environmentJson["meshPaint"];
            if (!paint.is_object())
            {
                outProblems.push_back("The environment's \"meshPaint\" is " + paint.dump() +
                                      "; it is {\"strokes\": 0.1, \"strokeMetres\": 0.12, \"edges\": 0.35, "
                                      "\"flatten\": 0.5, \"reach\": 40} (any of them left out keeps its default), "
                                      "and was read as no paint.");
            }
            else
            {
                environment.hasMeshPaint = true;
                ReadFloat(paint, "strokes", environment.meshPaintStrokes);
                ReadFloat(paint, "strokeMetres", environment.meshPaintStrokeMetres);
                ReadFloat(paint, "edges", environment.meshPaintEdges);
                ReadFloat(paint, "flatten", environment.meshPaintFlatten);
                ReadFloat(paint, "reach", environment.meshPaintReach);
            }
        }
        ReadFloat(environmentJson, "fillStrength", environment.fillStrength);
        // What stands' own light (Sands E107).
        ReadFloat(environmentJson, "standingFill", environment.standingFill);
        ReadString(environmentJson, "standingShadeColor", environment.standingShadeColorHex);
        ReadFloat(environmentJson, "standingShadeAmount", environment.standingShadeAmount);
        // The sunlit ground's light on what stands.
        ReadFloat(environmentJson, "standingBounce", environment.standingBounce);
        ReadString(environmentJson, "standingBounceColor", environment.standingBounceColorHex);
        ReadFloat(environmentJson, "standingBounceSides", environment.standingBounceSides);
        ReadFloat(environmentJson, "standingBounceRise", environment.standingBounceRise);
        if (environmentJson.contains("rim"))
        {
            const json& rim = environmentJson["rim"];
            if (!rim.is_object())
            {
                outProblems.push_back("The environment's \"rim\" is " + rim.dump() +
                                      "; it is {\"color\": \"#FFE0C0\", \"strength\": 0.3, \"power\": 5} (any of "
                                      "them left out keeps its default), and was read as no rim.");
            }
            else
            {
                environment.hasRim = true;
                ReadString(rim, "color", environment.rimColorHex);
                ReadFloat(rim, "strength", environment.rimStrength);
                ReadFloat(rim, "power", environment.rimPower);
            }
        }
        if (environmentJson.contains("weathering"))
        {
            const json& weathering = environmentJson["weathering"];
            if (!weathering.is_object())
            {
                outProblems.push_back("The environment's \"weathering\" is " + weathering.dump() +
                                      "; it is {\"color\": \"#E8BC8E\", \"amount\": 1} (either left out keeps "
                                      "its default), and was read as none.");
            }
            else
            {
                environment.hasWeathering = true;
                ReadString(weathering, "color", environment.weatheringColorHex);
                ReadFloat(weathering, "amount", environment.weatheringAmount);
            }
        }
        if (environmentJson.contains("coat"))
        {
            const json& coat = environmentJson["coat"];
            if (!coat.is_object())
            {
                outProblems.push_back("The environment's \"coat\" is " + coat.dump() +
                                      "; it is {\"amount\": 1, \"roughness\": 0.15} (either left out keeps its "
                                      "default), and was read as none.");
            }
            else
            {
                environment.hasCoat = true;
                ReadFloat(coat, "amount", environment.coatAmount);
                ReadFloat(coat, "roughness", environment.coatRoughness);
            }
        }
        // Ambient occlusion (Sands E29).
        if (environmentJson.contains("ambientOcclusion"))
        {
            const json& occlusion = environmentJson["ambientOcclusion"];
            if (!occlusion.is_object())
            {
                outProblems.push_back("The environment's \"ambientOcclusion\" is " + occlusion.dump() +
                                      "; it is {\"radius\": 1.0, \"strength\": 0.6, \"distance\": 120} (any of "
                                      "them left out keeps its default), and was read as none.");
            }
            else
            {
                environment.hasAmbientOcclusion = true;
                ReadFloat(occlusion, "radius", environment.ambientOcclusionRadius);
                ReadFloat(occlusion, "strength", environment.ambientOcclusionStrength);
                ReadFloat(occlusion, "distance", environment.ambientOcclusionDistance);
            }
        }
        // The shadows' own sun and the sky in what is painted (Sands E30).
        if (environmentJson.contains("shadowAngularDiameter"))
        {
            const json& diameter = environmentJson["shadowAngularDiameter"];
            if (!diameter.is_number())
            {
                outProblems.push_back("The environment's \"shadowAngularDiameter\" is " + diameter.dump() +
                                      "; it is a number of degrees (2.5, say), and was read as none.");
            }
            else
            {
                environment.hasShadowAngularDiameter = true;
                environment.shadowAngularDiameter = diameter.get<float>();
            }
        }
        ReadFloat(environmentJson, "skyReflection", environment.skyReflection);
        // A haze over distance and a layer of clouds (Sands E35).
        if (environmentJson.contains("haze"))
        {
            const json& haze = environmentJson["haze"];
            if (!haze.is_object())
            {
                outProblems.push_back("The environment's \"haze\" is " + haze.dump() +
                                      "; it is {\"color\": \"#F2C9A0\", \"amount\": 0.5, \"start\": 100, "
                                      "\"distance\": 1000, \"degrees\": 8} (any of them left out keeps its default), "
                                      "and was read as none.");
            }
            else
            {
                environment.hasHaze = true;
                ReadString(haze, "color", environment.hazeColorHex);
                ReadFloat(haze, "amount", environment.hazeAmount);
                ReadFloat(haze, "start", environment.hazeStart);
                ReadFloat(haze, "distance", environment.hazeDistance);
                ReadFloat(haze, "degrees", environment.hazeDegrees);
            }
        }
        // A tint over distance (Sands E44).
        if (environmentJson.contains("distanceTint"))
        {
            const json& tint = environmentJson["distanceTint"];
            if (!tint.is_object())
            {
                outProblems.push_back("The environment's \"distanceTint\" is " + tint.dump() +
                                      "; it is {\"color\": \"#FF7A5A\", \"amount\": 0.6, \"start\": 100, "
                                      "\"distance\": 500} (any of them left out keeps its default), and was read "
                                      "as none.");
            }
            else
            {
                environment.hasDistanceTint = true;
                ReadString(tint, "color", environment.distanceTintColorHex);
                ReadFloat(tint, "amount", environment.distanceTintAmount);
                ReadFloat(tint, "start", environment.distanceTintStart);
                ReadFloat(tint, "distance", environment.distanceTintDistance);
                ReadFloat(tint, "flatten", environment.distanceTintFlatten);
            }
        }
        // One air (Sands E89).
        if (environmentJson.contains("air"))
        {
            const json& air = environmentJson["air"];
            if (!air.is_object())
            {
                outProblems.push_back("The environment's \"air\" is " + air.dump() +
                                      "; it is {\"density\": 0.0007, \"heightMetres\": 250, \"start\": 0, "
                                      "\"amount\": 0.9, \"color\": \"#E4EEF0\", \"sky\": 1} (any of them left out "
                                      "keeps its default), and was read as none.");
            }
            else
            {
                environment.hasAir = true;
                ReadFloat(air, "density", environment.airDensity);
                ReadFloat(air, "heightMetres", environment.airHeightMetres);
                ReadFloat(air, "start", environment.airStart);
                ReadFloat(air, "amount", environment.airAmount);
                ReadString(air, "color", environment.airColorHex);
                ReadFloat(air, "sky", environment.airSky);
            }
        }
        // A thin mist lying low (Sands, 2027-01-02).
        if (environmentJson.contains("mist"))
        {
            const json& mist = environmentJson["mist"];
            if (!mist.is_object())
            {
                outProblems.push_back("The environment's \"mist\" is " + mist.dump() +
                                      "; it is {\"density\": 0.03, \"heightMetres\": 2.5, \"start\": 12, "
                                      "\"end\": 600, \"amount\": 0.6, \"color\": \"#FFB592\", \"wisps\": 0.5} "
                                      "(any of them left out keeps its default), and was read as none.");
            }
            else
            {
                environment.hasMist = true;
                ReadFloat(mist, "density", environment.mistDensity);
                ReadFloat(mist, "heightMetres", environment.mistHeightMetres);
                ReadFloat(mist, "start", environment.mistStart);
                ReadFloat(mist, "end", environment.mistEnd);
                ReadFloat(mist, "amount", environment.mistAmount);
                ReadString(mist, "color", environment.mistColorHex);
                ReadFloat(mist, "wisps", environment.mistWisps);
            }
        }
        if (environmentJson.contains("clouds"))
        {
            const json& clouds = environmentJson["clouds"];
            if (!clouds.is_object())
            {
                outProblems.push_back("The environment's \"clouds\" is " + clouds.dump() +
                                      "; it is {\"cover\": 0.3, \"height\": 1500, \"size\": 4000, \"softness\": "
                                      "0.15, \"shadow\": 0.6} (any of them left out keeps its default), and was "
                                      "read as none.");
            }
            else
            {
                environment.hasClouds = true;
                ReadFloat(clouds, "cover", environment.cloudCover);
                ReadFloat(clouds, "height", environment.cloudHeight);
                ReadFloat(clouds, "size", environment.cloudSize);
                ReadFloat(clouds, "softness", environment.cloudSoftness);
                ReadFloat(clouds, "shadow", environment.cloudShadow);
                // Drawn as a picture's (Sands E44).
                ReadFloat(clouds, "detail", environment.cloudDetail);
                ReadString(clouds, "litColor", environment.cloudLitColorHex);
                ReadString(clouds, "shadeColor", environment.cloudShadeColorHex);
                if (clouds.contains("offset"))
                {
                    const json& offset = clouds["offset"];
                    if (offset.is_array() && offset.size() == 2 && offset[0].is_number() && offset[1].is_number())
                    {
                        environment.cloudOffsetX = offset[0].get<float>();
                        environment.cloudOffsetZ = offset[1].get<float>();
                    }
                    else
                    {
                        outProblems.push_back("The clouds' \"offset\" is " + offset.dump() +
                                              "; it is [x, z] in metres, and was read as [0, 0].");
                    }
                }
                // Drawn long (Sands E50).
                ReadFloat(clouds, "stretch", environment.cloudStretch);
                ReadFloat(clouds, "bend", environment.cloudBend);
                ReadFloat(clouds, "thickness", environment.cloudThickness);
                ReadFloat(clouds, "wisps", environment.cloudWisps);
                // As a volume (Sands E51).
                if (clouds.contains("model"))
                {
                    const json& model = clouds["model"];
                    if (model.is_string() && (model.get<std::string>() == "volumetric" ||
                                              model.get<std::string>() == "layer"))
                    {
                        environment.hasCloudVolume = model.get<std::string>() == "volumetric";
                    }
                    else
                    {
                        outProblems.push_back("The clouds' \"model\" is " + model.dump() +
                                              "; it is \"layer\" or \"volumetric\", and was read as \"layer\".");
                    }
                }
                ReadFloat(clouds, "top", environment.cloudTop);
                ReadFloat(clouds, "contrast", environment.cloudContrast);
                ReadFloat(clouds, "weatherSize", environment.cloudWeatherSize);
                ReadFloat(clouds, "detailSize", environment.cloudDetailSize);
                ReadFloat(clouds, "kind", environment.cloudKind);
                ReadFloat(clouds, "density", environment.cloudDensity);
                ReadFloat(clouds, "erosion", environment.cloudErosion);
                ReadFloat(clouds, "cells", environment.cloudCells);
                ReadFloat(clouds, "forward", environment.cloudForward);
                ReadFloat(clouds, "ambient", environment.cloudAmbient);
                ReadFloat(clouds, "paint", environment.cloudPaint);
                ReadFloat(clouds, "paintEdge", environment.cloudPaintEdge);
                ReadFloat(clouds, "paintSoftness", environment.cloudPaintSoftness);
                ReadFloat(clouds, "strokeStretch", environment.cloudStrokeStretch);
                ReadFloat(clouds, "paintCrisp", environment.cloudPaintCrisp);
                ReadFloat(clouds, "heaps", environment.cloudHeaps);
                ReadFloat(clouds, "heapCover", environment.cloudHeapCover);
                ReadFloat(clouds, "heapSize", environment.cloudHeapSize);
                if (clouds.contains("stretchAlong"))
                {
                    const json& along = clouds["stretchAlong"];
                    if (along.is_array() && along.size() == 2 && along[0].is_number() && along[1].is_number() &&
                        (along[0].get<float>() != 0.0f || along[1].get<float>() != 0.0f))
                    {
                        environment.cloudStretchAlongX = along[0].get<float>();
                        environment.cloudStretchAlongZ = along[1].get<float>();
                    }
                    else
                    {
                        outProblems.push_back("The clouds' \"stretchAlong\" is " + along.dump() +
                                              "; it is a direction [x, z], not [0, 0], and was read as [1, 0].");
                    }
                }
            }
        }

        // The scene's lamps (Sands E71).
        if (environmentJson.contains("lights"))
        {
            const json& lights = environmentJson["lights"];
            if (!lights.is_array())
            {
                outProblems.push_back("The environment's \"lights\" is " + lights.dump() +
                                      "; it is a list of {\"position\": [x, y, z], \"color\": \"#RRGGBB\", "
                                      "\"intensity\": candela, \"range\": metres}.");
            }
            else
            {
                for (const json& entry : lights)
                {
                    if (!entry.is_object() || !entry.contains("position") || !entry["position"].is_array() ||
                        entry["position"].size() != 3 || !entry["position"][0].is_number() ||
                        !entry["position"][1].is_number() || !entry["position"][2].is_number())
                    {
                        outProblems.push_back("A light of the environment is " + entry.dump() +
                                              "; it has a \"position\" of three numbers.");
                        continue;
                    }
                    LocalLightSpec light;
                    light.position = glm::vec3(entry["position"][0].get<float>(), entry["position"][1].get<float>(),
                                               entry["position"][2].get<float>());
                    ReadString(entry, "color", light.colorHex);
                    ReadFloat(entry, "intensity", light.intensity);
                    ReadFloat(entry, "range", light.range);
                    environment.lights.push_back(light);
                }
            }
        }

        // The world bent into a dome (WorldBend.h).
        if (environmentJson.contains("worldBend"))
        {
            const json& bend = environmentJson["worldBend"];
            if (!bend.is_object())
            {
                outProblems.push_back("The environment's \"worldBend\" is " + bend.dump() +
                                      "; it is {\"degrees\": 6, \"metres\": 14} (either left out keeps its "
                                      "default), and was read as none.");
            }
            else
            {
                environment.hasWorldBend = true;
                ReadFloat(bend, "degrees", environment.worldBendDegrees);
                ReadFloat(bend, "metres", environment.worldBendMetres);
            }
        }
        // The heat's shimmer (Sands E38).
        if (environmentJson.contains("heatShimmer"))
        {
            const json& shimmer = environmentJson["heatShimmer"];
            if (!shimmer.is_object())
            {
                outProblems.push_back("The environment's \"heatShimmer\" is " + shimmer.dump() +
                                      "; it is {\"amount\": 0.0015, \"start\": 120, \"degrees\": 3} (any of them "
                                      "left out keeps its default), and was read as none.");
            }
            else
            {
                environment.hasHeatShimmer = true;
                ReadFloat(shimmer, "amount", environment.heatShimmerAmount);
                ReadFloat(shimmer, "start", environment.heatShimmerStart);
                ReadFloat(shimmer, "degrees", environment.heatShimmerDegrees);
                ReadFloat(shimmer, "phase", environment.heatShimmerPhase);
            }
        }
        // The heat's mirage (Sands E43).
        if (environmentJson.contains("mirage"))
        {
            const json& mirage = environmentJson["mirage"];
            if (!mirage.is_object())
            {
                outProblems.push_back("The environment's \"mirage\" is " + mirage.dump() +
                                      "; it is {\"amount\": 1, \"degrees\": 2, \"start\": 150, \"patchMetres\": "
                                      "300} (any of them left out keeps its default), and was read as none.");
            }
            else
            {
                environment.hasMirage = true;
                ReadFloat(mirage, "amount", environment.mirageAmount);
                ReadFloat(mirage, "degrees", environment.mirageDegrees);
                ReadFloat(mirage, "start", environment.mirageStart);
                ReadFloat(mirage, "patchMetres", environment.miragePatchMetres);
                ReadFloat(mirage, "phase", environment.miragePhase);
            }
        }
        // The sun's shafts (Sands).
        if (environmentJson.contains("sunShafts"))
        {
            const json& shafts = environmentJson["sunShafts"];
            if (!shafts.is_object())
            {
                outProblems.push_back("The environment's \"sunShafts\" is " + shafts.dump() +
                                      "; it is {\"amount\": 1, \"color\": \"#FFFFFF\", \"start\": 4, \"distance\": "
                                      "50} (any of them left out keeps its default), and was read as none.");
            }
            else
            {
                environment.hasSunShafts = true;
                ReadFloat(shafts, "amount", environment.sunShaftsAmount);
                ReadString(shafts, "color", environment.sunShaftsColorHex);
                ReadFloat(shafts, "start", environment.sunShaftsStart);
                ReadFloat(shafts, "distance", environment.sunShaftsDistance);
            }
        }

        if (environmentJson.contains("lighting"))
        {
            const json& lighting = environmentJson["lighting"];
            if (!lighting.is_string() || !SceneLightingFromName(lighting.get<std::string>(), environment.lighting))
            {
                outProblems.push_back("The environment's \"lighting\" is " + lighting.dump() +
                                      "; it is \"raster\" or \"pathTraced\", and was read as \"raster\".");
            }
        }

        // The physical sky and what goes with it (photoreal.md M2a).
        if (environmentJson.contains("sky"))
        {
            const json& sky = environmentJson["sky"];
            if (!sky.is_object() || !sky.contains("model") || !sky["model"].is_string() ||
                sky["model"].get<std::string>() != "physical")
            {
                outProblems.push_back("The environment's \"sky\" is " + sky.dump() +
                                      "; it is {\"model\": \"physical\"} (with \"groundAlbedo\", \"haze\" and "
                                      "\"distanceScale\" if wanted), and was read as no physical sky.");
            }
            else
            {
                environment.hasPhysicalSky = true;
                ReadFloat(sky, "groundAlbedo", environment.skyGroundAlbedo);
                ReadFloat(sky, "haze", environment.skyHaze);
                ReadFloat(sky, "distanceScale", environment.skyDistanceScale);
                ReadFloat(sky, "grain", environment.skyGrain);
                ReadFloat(sky, "grainPixels", environment.skyGrainPixels);
                // A stylised horizon (Sands E33).
                if (sky.contains("horizon"))
                {
                    const json& horizon = sky["horizon"];
                    if (!horizon.is_object())
                    {
                        outProblems.push_back("The sky's \"horizon\" is " + horizon.dump() +
                                              "; it is {\"color\": \"#AABEE2\", \"amount\": 1, \"degrees\": 30} "
                                              "(any of them left out keeps its default), and was read as none.");
                    }
                    else
                    {
                        environment.hasSkyHorizon = true;
                        ReadString(horizon, "color", environment.skyHorizonColorHex);
                        ReadFloat(horizon, "amount", environment.skyHorizonAmount);
                        ReadFloat(horizon, "degrees", environment.skyHorizonDegrees);
                    }
                }
                // A painted sky (Sands E44).
                if (sky.contains("paint"))
                {
                    const json& paint = sky["paint"];
                    if (!paint.is_object())
                    {
                        outProblems.push_back("The sky's \"paint\" is " + paint.dump() +
                                              "; it is {\"zenith\": \"#2F6FD0\", \"middle\": \"#7DB7EA\", "
                                              "\"middleDegrees\": 20, \"horizon\": \"#F2D6BE\", \"amount\": 1, "
                                              "\"glow\": 0, \"glowDegrees\": 10, \"brightness\": 1} (any of them left out keeps its "
                                              "default), and was read as none.");
                    }
                    else
                    {
                        environment.hasSkyPaint = true;
                        ReadString(paint, "zenith", environment.skyPaintZenithHex);
                        ReadString(paint, "middle", environment.skyPaintMiddleHex);
                        ReadFloat(paint, "middleDegrees", environment.skyPaintMiddleDegrees);
                        ReadString(paint, "horizon", environment.skyPaintHorizonHex);
                        ReadFloat(paint, "amount", environment.skyPaintAmount);
                        ReadFloat(paint, "glow", environment.skyPaintGlow);
                        ReadFloat(paint, "glowDegrees", environment.skyPaintGlowDegrees);
                        ReadFloat(paint, "brightness", environment.skyPaintBrightness);
                    }
                }
                // Stars (Sands E46).
                if (sky.contains("stars"))
                {
                    const json& stars = sky["stars"];
                    if (!stars.is_object())
                    {
                        outProblems.push_back("The sky's \"stars\" is " + stars.dump() +
                                              "; it is {\"amount\": 1, \"density\": 1, \"size\": 1} (any of them left out "
                                              "keeps its default), and was read as none.");
                    }
                    else
                    {
                        environment.hasSkyStars = true;
                        ReadFloat(stars, "amount", environment.skyStarsAmount);
                        ReadFloat(stars, "density", environment.skyStarsDensity);
                        ReadFloat(stars, "size", environment.skyStarsSize);
                    }
                }
                // A Milky Way and a moon.
                if (sky.contains("milkyWay"))
                {
                    const json& milkyWay = sky["milkyWay"];
                    if (!milkyWay.is_object())
                    {
                        outProblems.push_back("The sky's \"milkyWay\" is " + milkyWay.dump() +
                                              "; it is {\"amount\": 1, \"color\": \"#5A619C\", \"heart\": "
                                              "\"#A08CB8\", \"degrees\": 13, \"height\": 50, \"toward\": 180} (any of "
                                              "them left out keeps its default), and was read as none.");
                    }
                    else
                    {
                        environment.hasSkyMilkyWay = true;
                        ReadFloat(milkyWay, "amount", environment.skyMilkyWayAmount);
                        ReadString(milkyWay, "color", environment.skyMilkyWayColorHex);
                        ReadString(milkyWay, "heart", environment.skyMilkyWayHeartHex);
                        ReadFloat(milkyWay, "degrees", environment.skyMilkyWayDegrees);
                        ReadFloat(milkyWay, "height", environment.skyMilkyWayHeight);
                        ReadFloat(milkyWay, "toward", environment.skyMilkyWayToward);
                    }
                }
                if (sky.contains("moon"))
                {
                    const json& moon = sky["moon"];
                    if (!moon.is_object())
                    {
                        outProblems.push_back("The sky's \"moon\" is " + moon.dump() +
                                              "; it is {\"amount\": 1, \"hour\": 0, \"dayOfYear\": 355, \"degrees\": 6, "
                                              "\"color\": \"#F0E4D4\", \"shade\": \"#D2C4C4\", \"brightness\": 1, "
                                              "\"glow\": 0.1, \"glowDegrees\": 9} (any of them left out keeps its "
                                              "default), and was read as none.");
                    }
                    else
                    {
                        environment.hasSkyMoon = true;
                        ReadFloat(moon, "amount", environment.skyMoonAmount);
                        ReadFloat(moon, "hour", environment.skyMoonHour);
                        ReadFloat(moon, "dayOfYear", environment.skyMoonDayOfYear);
                        ReadFloat(moon, "degrees", environment.skyMoonDegrees);
                        ReadString(moon, "color", environment.skyMoonColorHex);
                        ReadString(moon, "shade", environment.skyMoonShadeHex);
                        ReadFloat(moon, "brightness", environment.skyMoonBrightness);
                        ReadFloat(moon, "glow", environment.skyMoonGlow);
                        ReadFloat(moon, "glowDegrees", environment.skyMoonGlowDegrees);
                    }
                }
            }
        }
        ReadFloat(environmentJson, "sunIlluminance", environment.sunIlluminance);
        ReadFloat(environmentJson, "sunAngularDiameter", environment.sunAngularDiameter);
        ReadFloat(environmentJson, "sunDiskBrightness", environment.sunDiskBrightness);
        if (environmentJson.contains("camera") && environmentJson["camera"].is_object())
        {
            const json& camera = environmentJson["camera"];
            if (camera.contains("ev100") && camera["ev100"].is_string() && camera["ev100"].get<std::string>() == "auto")
            {
                environment.cameraAutoExposure = true;
            }
            else
            {
                ReadFloat(camera, "ev100", environment.cameraEv100);
            }
            ReadFloat(camera, "exposureCompensation", environment.cameraExposureCompensation);
            ReadFloat(camera, "ev100Min", environment.cameraEv100Min);
            ReadFloat(camera, "bloom", environment.cameraBloom);
            ReadFloat(camera, "lampBloom", environment.cameraLampBloom);
            ReadFloat(camera, "grain", environment.cameraGrain);
            ReadFloat(camera, "grainSize", environment.cameraGrainSize);
            ReadFloat(camera, "ink", environment.cameraInk);
            ReadFloat(camera, "inkPixels", environment.cameraInkPixels);
            ReadFloat(camera, "inkReach", environment.cameraInkReach);
            ReadFloat(camera, "inkCrease", environment.cameraInkCrease);
            if (camera.contains("frameInterpolation") && camera["frameInterpolation"].is_boolean())
            {
                environment.cameraFrameInterpolation = camera["frameInterpolation"].get<bool>();
            }
            if (camera.contains("toneMapping"))
            {
                if (camera["toneMapping"].is_string() && camera["toneMapping"].get<std::string>() == "agx")
                {
                    environment.cameraToneMapping = "agx";
                }
                else
                {
                    outProblems.push_back("The camera's \"toneMapping\" is " + camera["toneMapping"].dump() +
                                          "; it is \"agx\", or left out for the engine's own curve.");
                }
            }
            // AgX's brightness in the light's own colour (Sands E31).
            ReadFloat(camera, "keepColor", environment.cameraKeepColor);
            // The camera's look (Sands E27).
            if (camera.contains("look"))
            {
                const json& look = camera["look"];
                if (!look.is_object())
                {
                    outProblems.push_back("The camera's \"look\" is " + look.dump() +
                                          "; it is {\"contrast\": 1.2, \"saturation\": 1.2, \"shadows\": "
                                          "\"#5A6CFF\", \"shadowsAmount\": 0.3, \"highlights\": \"#FFD2A0\", "
                                          "\"highlightsAmount\": 0.1} (any of them left out is none), and was "
                                          "read as no look.");
                }
                else
                {
                    ReadFloat(look, "contrast", environment.cameraLookContrast);
                    ReadFloat(look, "saturation", environment.cameraLookSaturation);
                    ReadString(look, "shadows", environment.cameraLookShadowsHex);
                    ReadFloat(look, "shadowsAmount", environment.cameraLookShadowsAmount);
                    ReadString(look, "highlights", environment.cameraLookHighlightsHex);
                    ReadFloat(look, "highlightsAmount", environment.cameraLookHighlightsAmount);
                }
            }
        }
    }

    // The component types an object may carry, as the "type" of an entry in its
    // "components" array names them.
    const std::string kTransformType = "Transform";
    const std::string kMeshRendererType = "MeshRenderer";
    const std::string kColliderType = "Collider";
    const std::string kRigidbodyType = "Rigidbody";
    const std::string kJointType = "Joint";
    const std::string kCharacterControllerType = "CharacterController";
    const std::string kVehicleType = "Vehicle";
    const std::string kWheelType = "Wheel";
    const std::string kCameraType = "Camera";
    const std::string kLightType = "Light";
    const std::string kDecalType = "Decal";
    const std::string kSpriteRendererType = "SpriteRenderer";
    const std::string kTextRendererType = "TextRenderer";
    const std::string kParticleSystemType = "ParticleSystem";
    const std::string kAnimatorType = "Animator";
    const std::string kGroundLayerType = "GroundLayer";
    const std::string kBehaviourType = "Behaviour";

    // The scene file's format, written into every scene file.
    constexpr int kSceneVersion = 3;
    const std::string kMainCameraName = "Main Camera";

    void Report(std::vector<std::string>* outProblems, const std::string& problem)
    {
        if (outProblems != nullptr)
        {
            outProblems->push_back(problem);
        }
    }

    // One reader per component, into its edit spec: only a present field of the
    // right type is read, so a model that writes "0.4" as a string loses that
    // one field rather than the whole scene. A full scene is read the same way
    // and merged onto the component's defaults, so the two can never disagree
    // about a field's name.
    void ReadTransformEdit(const json& obj, TransformEditSpec& edit)
    {
        ReadOptionalFloat(obj, "x", edit.x);
        ReadOptionalFloat(obj, "y", edit.y);
        ReadOptionalFloat(obj, "z", edit.z);
        ReadOptionalFloat(obj, "scaleX", edit.scaleX);
        ReadOptionalFloat(obj, "scaleY", edit.scaleY);
        ReadOptionalFloat(obj, "scaleZ", edit.scaleZ);
        ReadOptionalString(obj, "parent", edit.parent);
        Rotation rotation;
        if (ReadRotation(obj, rotation))
        {
            edit.rotation = rotation;
        }
    }

    void ReadMeshRendererEdit(const json& obj, MeshRendererEditSpec& edit)
    {
        ReadOptionalString(obj, "mesh", edit.mesh);
        ReadOptionalString(obj, "color", edit.colorHex);
        ReadOptionalString(obj, "texture", edit.texture);
        ReadOptionalFloat(obj, "tilingX", edit.tilingX);
        ReadOptionalFloat(obj, "tilingY", edit.tilingY);
        ReadOptionalBool(obj, "stochastic", edit.stochastic);
        ReadOptionalFloat(obj, "uvOffsetX", edit.uvOffsetX);
        ReadOptionalFloat(obj, "uvOffsetY", edit.uvOffsetY);
        ReadOptionalFloat(obj, "roughness", edit.roughness);
        ReadOptionalString(obj, "emissive", edit.emissive);
        ReadOptionalFloat(obj, "emissiveIntensity", edit.emissiveIntensity);
        ReadOptionalFloat(obj, "opacity", edit.opacity);
        ReadOptionalFloat(obj, "metallic", edit.metallic);
        ReadOptionalString(obj, "normalMap", edit.normalMap);
        ReadOptionalFloat(obj, "normalScale", edit.normalScale);
        ReadOptionalString(obj, "metallicRoughnessMap", edit.metallicRoughnessMap);
        ReadOptionalFloat(obj, "transmission", edit.transmission);
        ReadOptionalFloat(obj, "ior", edit.ior);
        ReadOptionalFloat(obj, "coat", edit.coat);
        ReadOptionalFloat(obj, "coatRoughness", edit.coatRoughness);
        ReadOptionalFloat(obj, "sheen", edit.sheen);
        ReadOptionalFloat(obj, "sheenRoughness", edit.sheenRoughness);
        ReadOptionalString(obj, "detail", edit.detail);
        ReadOptionalFloat(obj, "detailMillimetres", edit.detailMillimetres);
        ReadOptionalFloat(obj, "detailStrength", edit.detailStrength);
        ReadOptionalLods(obj, edit.lods);
        ReadOptionalFloat(obj, "drawDistance", edit.drawDistance);
        ReadOptionalBool(obj, "castsShadows", edit.castsShadows);
        ReadOptionalBool(obj, "showsInFeeds", edit.showsInFeeds);
        ReadOptionalString(obj, "shadowMesh", edit.shadowMesh);
    }

    void ReadColliderEdit(const json& obj, ColliderEditSpec& edit)
    {
        ReadOptionalString(obj, "shape", edit.shape);
        ReadOptionalString(obj, "layer", edit.layer);
        ReadOptionalString(obj, "mesh", edit.mesh);
        ReadOptionalBool(obj, "isTrigger", edit.isTrigger);
        ReadOptionalFloat(obj, "sizeX", edit.sizeX);
        ReadOptionalFloat(obj, "sizeY", edit.sizeY);
        ReadOptionalFloat(obj, "sizeZ", edit.sizeZ);
        ReadOptionalFloat(obj, "centerX", edit.centerX);
        ReadOptionalFloat(obj, "centerY", edit.centerY);
        ReadOptionalFloat(obj, "centerZ", edit.centerZ);
        ReadOptionalFloat(obj, "friction", edit.friction);
        ReadOptionalFloat(obj, "restitution", edit.restitution);
    }

    void ReadRigidbodyEdit(const json& obj, RigidbodyEditSpec& edit)
    {
        ReadOptionalString(obj, "collisionDetection", edit.collisionDetection);
        ReadOptionalFloat(obj, "mass", edit.mass);
        ReadOptionalFloat(obj, "velocityX", edit.velocityX);
        ReadOptionalFloat(obj, "velocityY", edit.velocityY);
        ReadOptionalFloat(obj, "velocityZ", edit.velocityZ);
        ReadOptionalFloat(obj, "angularVelocityX", edit.angularVelocityX);
        ReadOptionalFloat(obj, "angularVelocityY", edit.angularVelocityY);
        ReadOptionalFloat(obj, "angularVelocityZ", edit.angularVelocityZ);
        ReadOptionalFloat(obj, "linearDamping", edit.linearDamping);
        ReadOptionalFloat(obj, "angularDamping", edit.angularDamping);
        ReadOptionalBool(obj, "isKinematic", edit.isKinematic);
        ReadOptionalBool(obj, "useGravity", edit.useGravity);
        ReadOptionalBool(obj, "freezePositionX", edit.freezePositionX);
        ReadOptionalBool(obj, "freezePositionY", edit.freezePositionY);
        ReadOptionalBool(obj, "freezePositionZ", edit.freezePositionZ);
        ReadOptionalBool(obj, "freezeRotationX", edit.freezeRotationX);
        ReadOptionalBool(obj, "freezeRotationY", edit.freezeRotationY);
        ReadOptionalBool(obj, "freezeRotationZ", edit.freezeRotationZ);
        ReadOptionalBool(obj, "interpolate", edit.interpolate);
    }

    void ReadVehicle(const json& obj, VehicleSpec& vehicle)
    {
        for (const SpecNumber<VehicleSpec>& number : VehicleSpec::Numbers())
        {
            ReadFloat(obj, number.name, vehicle.*number.field);
        }
    }

    void ReadWheel(const json& obj, WheelSpec& wheel)
    {
        for (const SpecNumber<WheelSpec>& number : WheelSpec::Numbers())
        {
            ReadFloat(obj, number.name, wheel.*number.field);
        }
        if (obj.contains("steers") && obj["steers"].is_boolean())
        {
            wheel.steers = obj["steers"].get<bool>();
        }
        if (obj.contains("drives") && obj["drives"].is_boolean())
        {
            wheel.drives = obj["drives"].get<bool>();
        }
    }

    void ReadCharacterController(const json& obj, CharacterControllerSpec& character)
    {
        ReadFloat(obj, "slopeLimit", character.slopeLimit);
        ReadFloat(obj, "stepHeight", character.stepHeight);
        ReadFloat(obj, "mass", character.mass);
        ReadFloat(obj, "pushForce", character.pushForce);
        ReadString(obj, "layer", character.layer);
        ReadString(obj, "bodyLayer", character.bodyLayer);
        if (obj.contains("useGravity") && obj["useGravity"].is_boolean())
        {
            character.useGravity = obj["useGravity"].get<bool>();
        }
    }

    void ReadJoint(const json& obj, JointSpec& joint)
    {
        ReadString(obj, "kind", joint.kind);
        ReadString(obj, "connectedTo", joint.connectedTo);
        ReadFloat(obj, "anchorX", joint.anchorX);
        ReadFloat(obj, "anchorY", joint.anchorY);
        ReadFloat(obj, "anchorZ", joint.anchorZ);
        ReadFloat(obj, "axisX", joint.axisX);
        ReadFloat(obj, "axisY", joint.axisY);
        ReadFloat(obj, "axisZ", joint.axisZ);
        ReadFloat(obj, "connectedAnchorX", joint.connectedAnchorX);
        ReadFloat(obj, "connectedAnchorY", joint.connectedAnchorY);
        ReadFloat(obj, "connectedAnchorZ", joint.connectedAnchorZ);
        ReadFloat(obj, "minimum", joint.minimum);
        ReadFloat(obj, "maximum", joint.maximum);
        ReadFloat(obj, "swingAside", joint.swingAside);
        ReadFloat(obj, "swingUp", joint.swingUp);
        ReadFloat(obj, "motorSpeed", joint.motorSpeed);
        ReadFloat(obj, "motorForce", joint.motorForce);
        ReadFloat(obj, "spring", joint.spring);
        ReadFloat(obj, "damping", joint.damping);
        if (obj.contains("hasLimits") && obj["hasLimits"].is_boolean())
        {
            joint.hasLimits = obj["hasLimits"].get<bool>();
        }
    }

    void ReadAnimatorEdit(const json& obj, AnimatorEditSpec& edit)
    {
        ReadOptionalString(obj, "clip", edit.clip);
        ReadOptionalFloat(obj, "speed", edit.speed);
        ReadOptionalBool(obj, "loop", edit.loop);
    }

    void ReadCameraEdit(const json& obj, CameraEditSpec& edit)
    {
        ReadOptionalFloat(obj, "fieldOfView", edit.fieldOfView);
        ReadOptionalFloat(obj, "near", edit.nearPlane);
        ReadOptionalFloat(obj, "far", edit.farPlane);
        ReadOptionalInt(obj, "feedWidth", edit.feedWidth);
        ReadOptionalInt(obj, "feedHeight", edit.feedHeight);
        ReadOptionalString(obj, "feedLook", edit.feedLook);
    }

    void ReadLightEdit(const json& obj, LightEditSpec& edit)
    {
        ReadOptionalString(obj, "kind", edit.kind);
        ReadOptionalString(obj, "color", edit.colorHex);
        ReadOptionalFloat(obj, "intensity", edit.intensity);
        ReadOptionalFloat(obj, "range", edit.range);
        ReadOptionalFloat(obj, "spotAngle", edit.spotAngle);
        ReadOptionalFloat(obj, "innerSpotAngle", edit.innerSpotAngle);
        ReadOptionalBool(obj, "castsShadows", edit.castsShadows);
    }

    void ReadDecal(const json& obj, DecalSpec& decal)
    {
        ReadString(obj, "image", decal.image);
        ReadString(obj, "color", decal.colorHex);
        ReadFloat(obj, "opacity", decal.opacity);
        ReadFloat(obj, "roughness", decal.roughness);
        ReadFloat(obj, "wear", decal.wear);
        ReadFloat(obj, "reach", decal.reach);
        ReadString(obj, "surface", decal.surface);
        std::optional<int> order;
        ReadOptionalInt(obj, "order", order);
        decal.order = order.value_or(decal.order);
    }

    void ReadSpriteRendererEdit(const json& obj, SpriteRendererEditSpec& edit)
    {
        ReadOptionalString(obj, "sprite", edit.sprite);
        ReadOptionalString(obj, "color", edit.colorHex);
        ReadOptionalFloat(obj, "opacity", edit.opacity);
        ReadOptionalFloat(obj, "cornerRadius", edit.cornerRadius);
        ReadOptionalFloat(obj, "startDegrees", edit.startDegrees);
        ReadOptionalFloat(obj, "endDegrees", edit.endDegrees);
        ReadOptionalFloat(obj, "thickness", edit.thickness);
        ReadOptionalFloat(obj, "outlineWidth", edit.outlineWidth);
        ReadOptionalString(obj, "outlineColor", edit.outlineColorHex);
        ReadOptionalBool(obj, "fill", edit.fill);
        ReadOptionalFloat(obj, "softness", edit.softness);
        ReadOptionalFloat(obj, "backdropBlur", edit.backdropBlur);
        ReadOptionalString(obj, "layer", edit.layer);
        ReadOptionalInt(obj, "order", edit.order);
    }

    void ReadTextRendererEdit(const json& obj, TextRendererEditSpec& edit)
    {
        ReadOptionalString(obj, "text", edit.text);
        ReadOptionalString(obj, "color", edit.colorHex);
        ReadOptionalFloat(obj, "size", edit.size);
        ReadOptionalString(obj, "align", edit.align);
        ReadOptionalString(obj, "font", edit.font);
        ReadOptionalFloat(obj, "opacity", edit.opacity);
        ReadOptionalString(obj, "layer", edit.layer);
        ReadOptionalInt(obj, "order", edit.order);
        ReadOptionalFloat(obj, "letterSpacing", edit.letterSpacing);
        ReadOptionalBool(obj, "tabularFigures", edit.tabularFigures);
        ReadOptionalFloat(obj, "softness", edit.softness);
    }

    // A ParticleSystem's motion (sands-engine.md E116) as the file gives it,
    // onto its defaults, by ParticleMotionFields: a number held to its range, a
    // switch, a colour as "#RRGGBB". A field it does not know, or of the wrong
    // kind, keeps its default.
    ParticleMotion ReadParticleMotion(const json& obj)
    {
        ParticleMotion motion;
        for (const auto& item : obj.items())
        {
            const ParticleMotionField* field = ParticleMotionFields::Find(item.key());
            const json& value = item.value();
            if (field == nullptr)
            {
                continue;
            }
            if (field->number != nullptr && value.is_number())
            {
                motion.*(field->number) = std::clamp(value.get<float>(), field->least, field->most);
            }
            else if (field->toggle != nullptr && value.is_boolean())
            {
                motion.*(field->toggle) = value.get<bool>();
            }
            else if (field->color != nullptr && value.is_string())
            {
                GroundLayerLookFields::ParseHex(value.get<std::string>(), motion.*(field->color));
            }
        }
        return motion;
    }

    // And as a scene file writes it: only the fields that are not their
    // default.
    ordered_json WriteVeilLook(const VeilLook& look)
    {
        const VeilLook defaults;
        ordered_json lookJson = ordered_json::object();
        for (const VeilLookField& field : VeilLookFields::All())
        {
            if (VeilLookFields::IsSame(field, look, defaults))
            {
                continue;
            }
            if (field.number != nullptr)
            {
                lookJson[field.name] = look.*(field.number);
            }
            else
            {
                const glm::vec3 shown = glm::clamp(look.*(field.color), glm::vec3(0.0f), glm::vec3(1.0f));
                lookJson[field.name] = HexColor::Format(Vector4(shown.r, shown.g, shown.b, 1.0f));
            }
        }
        return lookJson;
    }

    // A veil's look as the file gives it, onto its defaults, as a motion's is.
    VeilLook ReadVeilLook(const json& lookJson)
    {
        VeilLook look;
        for (const auto& item : lookJson.items())
        {
            const VeilLookField* field = VeilLookFields::Find(item.key());
            if (field == nullptr)
            {
                continue;
            }
            if (field->number != nullptr && item.value().is_number())
            {
                look.*(field->number) = std::clamp(item.value().get<float>(), field->least, field->most);
            }
            else if (field->color != nullptr && item.value().is_string())
            {
                GroundLayerLookFields::ParseHex(item.value().get<std::string>(), look.*(field->color));
            }
        }
        return look;
    }

    ordered_json WriteParticleMotion(const ParticleMotion& motion)
    {
        const ParticleMotion defaults;
        ordered_json motionJson = ordered_json::object();
        for (const ParticleMotionField& field : ParticleMotionFields::All())
        {
            if (ParticleMotionFields::IsSame(field, motion, defaults))
            {
                continue;
            }
            if (field.number != nullptr)
            {
                motionJson[field.name] = motion.*(field.number);
            }
            else if (field.toggle != nullptr)
            {
                motionJson[field.name] = motion.*(field.toggle);
            }
            else
            {
                const glm::vec3 shown = glm::clamp(motion.*(field.color), glm::vec3(0.0f), glm::vec3(1.0f));
                motionJson[field.name] = HexColor::Format(Vector4(shown.r, shown.g, shown.b, 1.0f));
            }
        }
        return motionJson;
    }

    // Its own fields, and a MeshRenderer's from the same entry: a mesh system
    // names its mesh and material as an object's MeshRenderer does.
    void ReadParticleSystemEdit(const json& obj, ParticleSystemEditSpec& edit)
    {
        ReadOptionalString(obj, "mode", edit.mode);
        ReadOptionalString(obj, "space", edit.space);
        ReadMeshRendererEdit(obj, edit.meshRenderer);
        ReadOptionalFloat(obj, "softMetres", edit.softMetres);
        ReadOptionalFloat(obj, "sunGlow", edit.sunGlow);
        ReadOptionalBool(obj, "crisp", edit.crisp);
        ReadOptionalFloat(obj, "glow", edit.glow);
        ReadOptionalFloat(obj, "brightness", edit.brightness);
        ReadOptionalBool(obj, "flat", edit.flat);
        ReadOptionalBool(obj, "solid", edit.solid);
        ReadOptionalFloat(obj, "seenThroughMetres", edit.seenThroughMetres);
        ReadOptionalFloat(obj, "dustShade", edit.dustShade);
        ReadOptionalFloat(obj, "nearMetres", edit.nearMetres);
        ReadOptionalString(obj, "image", edit.image);
        ReadOptionalInt(obj, "imageColumns", edit.imageColumns);
        ReadOptionalInt(obj, "imageRows", edit.imageRows);
        ReadOptionalBool(obj, "litAcross", edit.litAcross);
        ReadOptionalBool(obj, "litSixWays", edit.litSixWays);
        ReadOptionalBool(obj, "ofGround", edit.ofGround);
        if (obj.contains("veil") && obj["veil"].is_object())
        {
            edit.veil = ReadVeilLook(obj["veil"]);
        }
        if (obj.contains("motion") && obj["motion"].is_object())
        {
            edit.motion = ReadParticleMotion(obj["motion"]);
        }
    }

    template <typename Value>
    void MergeField(Value& target, const std::optional<Value>& edit)
    {
        if (edit.has_value())
        {
            target = edit.value();
        }
    }

    void MergeTransform(TransformSpec& transform, const TransformEditSpec& edit)
    {
        MergeField(transform.x, edit.x);
        MergeField(transform.y, edit.y);
        MergeField(transform.z, edit.z);
        MergeField(transform.rotation, edit.rotation);
        MergeField(transform.scaleX, edit.scaleX);
        MergeField(transform.scaleY, edit.scaleY);
        MergeField(transform.scaleZ, edit.scaleZ);
        MergeField(transform.parent, edit.parent);
    }

    void MergeMeshRenderer(MeshRendererSpec& meshRenderer, const MeshRendererEditSpec& edit)
    {
        MergeField(meshRenderer.mesh, edit.mesh);
        MergeField(meshRenderer.colorHex, edit.colorHex);
        MergeField(meshRenderer.texture, edit.texture);
        MergeField(meshRenderer.tilingX, edit.tilingX);
        MergeField(meshRenderer.tilingY, edit.tilingY);
        MergeField(meshRenderer.stochastic, edit.stochastic);
        MergeField(meshRenderer.uvOffsetX, edit.uvOffsetX);
        MergeField(meshRenderer.uvOffsetY, edit.uvOffsetY);
        MergeField(meshRenderer.roughness, edit.roughness);
        MergeField(meshRenderer.emissive, edit.emissive);
        MergeField(meshRenderer.emissiveIntensity, edit.emissiveIntensity);
        MergeField(meshRenderer.opacity, edit.opacity);
        MergeField(meshRenderer.metallic, edit.metallic);
        MergeField(meshRenderer.normalMap, edit.normalMap);
        MergeField(meshRenderer.normalScale, edit.normalScale);
        MergeField(meshRenderer.metallicRoughnessMap, edit.metallicRoughnessMap);
        MergeField(meshRenderer.transmission, edit.transmission);
        MergeField(meshRenderer.ior, edit.ior);
        MergeField(meshRenderer.coat, edit.coat);
        MergeField(meshRenderer.coatRoughness, edit.coatRoughness);
        MergeField(meshRenderer.sheen, edit.sheen);
        MergeField(meshRenderer.sheenRoughness, edit.sheenRoughness);
        MergeField(meshRenderer.detail, edit.detail);
        MergeField(meshRenderer.detailMillimetres, edit.detailMillimetres);
        MergeField(meshRenderer.detailStrength, edit.detailStrength);
        MergeField(meshRenderer.lods, edit.lods);
        MergeField(meshRenderer.drawDistance, edit.drawDistance);
        MergeField(meshRenderer.castsShadows, edit.castsShadows);
        MergeField(meshRenderer.showsInFeeds, edit.showsInFeeds);
        MergeField(meshRenderer.shadowMesh, edit.shadowMesh);
    }

    void MergeCollider(ColliderSpec& collider, const ColliderEditSpec& edit)
    {
        MergeField(collider.shape, edit.shape);
        MergeField(collider.layer, edit.layer);
        MergeField(collider.mesh, edit.mesh);
        MergeField(collider.isTrigger, edit.isTrigger);
        MergeField(collider.sizeX, edit.sizeX);
        MergeField(collider.sizeY, edit.sizeY);
        MergeField(collider.sizeZ, edit.sizeZ);
        MergeField(collider.centerX, edit.centerX);
        MergeField(collider.centerY, edit.centerY);
        MergeField(collider.centerZ, edit.centerZ);
        MergeField(collider.friction, edit.friction);
        MergeField(collider.restitution, edit.restitution);
    }

    void MergeRigidbody(RigidbodySpec& rigidbody, const RigidbodyEditSpec& edit)
    {
        MergeField(rigidbody.collisionDetection, edit.collisionDetection);
        MergeField(rigidbody.mass, edit.mass);
        MergeField(rigidbody.velocityX, edit.velocityX);
        MergeField(rigidbody.velocityY, edit.velocityY);
        MergeField(rigidbody.velocityZ, edit.velocityZ);
        MergeField(rigidbody.angularVelocityX, edit.angularVelocityX);
        MergeField(rigidbody.angularVelocityY, edit.angularVelocityY);
        MergeField(rigidbody.angularVelocityZ, edit.angularVelocityZ);
        MergeField(rigidbody.linearDamping, edit.linearDamping);
        MergeField(rigidbody.angularDamping, edit.angularDamping);
        MergeField(rigidbody.isKinematic, edit.isKinematic);
        MergeField(rigidbody.useGravity, edit.useGravity);
        MergeField(rigidbody.freezePositionX, edit.freezePositionX);
        MergeField(rigidbody.freezePositionY, edit.freezePositionY);
        MergeField(rigidbody.freezePositionZ, edit.freezePositionZ);
        MergeField(rigidbody.freezeRotationX, edit.freezeRotationX);
        MergeField(rigidbody.freezeRotationY, edit.freezeRotationY);
        MergeField(rigidbody.freezeRotationZ, edit.freezeRotationZ);
        MergeField(rigidbody.interpolate, edit.interpolate);
    }

    void MergeAnimator(AnimatorSpec& animator, const AnimatorEditSpec& edit)
    {
        MergeField(animator.clip, edit.clip);
        MergeField(animator.speed, edit.speed);
        MergeField(animator.loop, edit.loop);
    }

    void MergeCamera(CameraSpec& camera, const CameraEditSpec& edit)
    {
        MergeField(camera.fieldOfView, edit.fieldOfView);
        MergeField(camera.nearPlane, edit.nearPlane);
        MergeField(camera.farPlane, edit.farPlane);
        MergeField(camera.feedWidth, edit.feedWidth);
        MergeField(camera.feedHeight, edit.feedHeight);
        MergeField(camera.feedLook, edit.feedLook);
    }

    void MergeLight(LightSpec& light, const LightEditSpec& edit)
    {
        MergeField(light.kind, edit.kind);
        MergeField(light.colorHex, edit.colorHex);
        MergeField(light.intensity, edit.intensity);
        MergeField(light.range, edit.range);
        MergeField(light.spotAngle, edit.spotAngle);
        MergeField(light.innerSpotAngle, edit.innerSpotAngle);
        MergeField(light.castsShadows, edit.castsShadows);
    }

    void MergeSpriteRenderer(SpriteRendererSpec& spriteRenderer, const SpriteRendererEditSpec& edit)
    {
        MergeField(spriteRenderer.sprite, edit.sprite);
        MergeField(spriteRenderer.colorHex, edit.colorHex);
        MergeField(spriteRenderer.opacity, edit.opacity);
        MergeField(spriteRenderer.cornerRadius, edit.cornerRadius);
        MergeField(spriteRenderer.startDegrees, edit.startDegrees);
        MergeField(spriteRenderer.endDegrees, edit.endDegrees);
        MergeField(spriteRenderer.thickness, edit.thickness);
        MergeField(spriteRenderer.outlineWidth, edit.outlineWidth);
        MergeField(spriteRenderer.outlineColorHex, edit.outlineColorHex);
        MergeField(spriteRenderer.fill, edit.fill);
        MergeField(spriteRenderer.softness, edit.softness);
        MergeField(spriteRenderer.backdropBlur, edit.backdropBlur);
        MergeField(spriteRenderer.layer, edit.layer);
        MergeField(spriteRenderer.order, edit.order);
    }

    void MergeTextRenderer(TextRendererSpec& textRenderer, const TextRendererEditSpec& edit)
    {
        MergeField(textRenderer.text, edit.text);
        MergeField(textRenderer.colorHex, edit.colorHex);
        MergeField(textRenderer.size, edit.size);
        MergeField(textRenderer.align, edit.align);
        MergeField(textRenderer.font, edit.font);
        MergeField(textRenderer.opacity, edit.opacity);
        MergeField(textRenderer.layer, edit.layer);
        MergeField(textRenderer.order, edit.order);
        MergeField(textRenderer.letterSpacing, edit.letterSpacing);
        MergeField(textRenderer.tabularFigures, edit.tabularFigures);
        MergeField(textRenderer.softness, edit.softness);
    }

    void MergeParticleSystem(ParticleSystemSpec& particleSystem, const ParticleSystemEditSpec& edit)
    {
        MergeField(particleSystem.mode, edit.mode);
        MergeField(particleSystem.space, edit.space);
        MergeMeshRenderer(particleSystem.meshRenderer, edit.meshRenderer);
        MergeField(particleSystem.softMetres, edit.softMetres);
        MergeField(particleSystem.sunGlow, edit.sunGlow);
        MergeField(particleSystem.crisp, edit.crisp);
        MergeField(particleSystem.glow, edit.glow);
        MergeField(particleSystem.brightness, edit.brightness);
        MergeField(particleSystem.flat, edit.flat);
        MergeField(particleSystem.solid, edit.solid);
        MergeField(particleSystem.seenThroughMetres, edit.seenThroughMetres);
        MergeField(particleSystem.dustShade, edit.dustShade);
        MergeField(particleSystem.nearMetres, edit.nearMetres);
        MergeField(particleSystem.image, edit.image);
        MergeField(particleSystem.imageColumns, edit.imageColumns);
        MergeField(particleSystem.imageRows, edit.imageRows);
        MergeField(particleSystem.litAcross, edit.litAcross);
        MergeField(particleSystem.litSixWays, edit.litSixWays);
        MergeField(particleSystem.ofGround, edit.ofGround);
        MergeField(particleSystem.veil, edit.veil);
        if (edit.motion.has_value())
        {
            particleSystem.motion = edit.motion;
        }
    }

    // A new scene's camera (DefaultCamera.h), as an object.
    EntitySpec DefaultCameraEntity(const std::string& name)
    {
        DefaultCamera pose = DefaultCameraPose();
        glm::vec3 eye = pose.eyePosition;
        glm::vec3 focus = pose.focusPoint;

        // The turn that looks down -Z at the focus with +Y up: the inverse of
        // the view matrix's rotation, which is what lookAt builds.
        glm::mat3 view(glm::lookAt(eye, focus, glm::vec3(0.0f, 1.0f, 0.0f)));
        glm::quat turn = glm::quat_cast(glm::transpose(view));

        EntitySpec camera;
        camera.name = name;
        camera.transform.x = eye.x;
        camera.transform.y = eye.y;
        camera.transform.z = eye.z;
        camera.transform.rotation = RotationMath::Normalized(RotationMath::FromQuat(turn));
        camera.camera = CameraSpec();
        return camera;
    }

    // A Behaviour component's "fields": each kept as the JSON it is, whatever it
    // holds, for the game's code to read. "name" is the component's own key and
    // the inspector's row for it, so a field may not be called that.
    void ReadBehaviourFields(const json& entry, const std::string& entityName, std::vector<BehaviourField>& outFields,
                             std::vector<std::string>* outProblems)
    {
        if (!entry.contains("fields"))
        {
            return;
        }
        if (!entry["fields"].is_object())
        {
            Report(outProblems, "The Behaviour of \"" + entityName +
                                    "\" has \"fields\" that are not an object of named values; they were skipped.");
            return;
        }

        for (const auto& [fieldName, value] : entry["fields"].items())
        {
            if (fieldName == "name")
            {
                Report(outProblems, "The Behaviour of \"" + entityName + "\" has a field called \"" + fieldName +
                                        "\", which is the component's own key; it was skipped.");
                continue;
            }
            outFields.push_back(BehaviourField{fieldName, value.dump()});
        }
    }

    // The components of one object, read from its "components" array into edit
    // specs — shared by a full scene, whose entities are merged onto defaults,
    // and by an edit's "add" and "update". The Transform is always there; the
    // other optionals are set only for a type the array names. A type named
    // twice keeps its first entry, and an entry with no type or one nobody knows
    // is skipped; each is reported.
    // A GroundLayer's look onto its defaults (ground-layer-component.md D3):
    // each field the file names, by GroundLayerLookFields; a colour as
    // "#RRGGBB" or as its channels [r, g, b], 0 to 1. A field it does not
    // know, or of the wrong kind, is named and skipped.
    void ReadGroundLayer(const json& obj, const std::string& entityName, GroundLayerLook& look,
                         std::vector<std::string>* outProblems)
    {
        for (const auto& item : obj.items())
        {
            const std::string& key = item.key();
            const json& value = item.value();
            if (key == "type")
            {
                continue;
            }
            const GroundLayerLookField* field = GroundLayerLookFields::Find(key);
            if (field == nullptr)
            {
                Report(outProblems, "The GroundLayer of \"" + entityName + "\" has a field \"" + key +
                                        "\", which is not one of its look's (where the layer lies, its grid, "
                                        "its wind and its road's line, is the game's to say); it was skipped.");
                continue;
            }
            bool isRead = false;
            if (field->kind == GroundLayerLookField::Kind::Number && value.is_number())
            {
                look.*(field->number) = value.get<float>();
                isRead = true;
            }
            else if (field->kind == GroundLayerLookField::Kind::Toggle && value.is_boolean())
            {
                look.*(field->toggle) = value.get<bool>();
                isRead = true;
            }
            else if (field->kind == GroundLayerLookField::Kind::Color)
            {
                glm::vec3 color(0.0f);
                if (value.is_string() && GroundLayerLookFields::ParseHex(value.get<std::string>(), color))
                {
                    look.*(field->color) = color;
                    isRead = true;
                }
                else if (value.is_array() && value.size() == 3 && value[0].is_number() && value[1].is_number() &&
                         value[2].is_number())
                {
                    look.*(field->color) = glm::vec3(value[0].get<float>(), value[1].get<float>(), value[2].get<float>());
                    isRead = true;
                }
            }
            if (!isRead)
            {
                const char* wanted = (field->kind == GroundLayerLookField::Kind::Number)   ? "a number"
                                     : (field->kind == GroundLayerLookField::Kind::Toggle) ? "true or false"
                                                                                           : "\"#RRGGBB\" or [r, g, b]";
                Report(outProblems, "The GroundLayer of \"" + entityName + "\" has \"" + key + "\" that is not " +
                                        wanted + "; it keeps its default.");
            }
        }
    }

    // A GroundLayer's look as a scene file writes it: only the fields that
    // are not their default, so a file names what was chosen; a colour as
    // "#rrggbb" when its channels are bytes, else as its channels.
    void WriteGroundLayerFields(const GroundLayerLook& look, ordered_json& outJson)
    {
        const GroundLayerLook defaults;
        for (const GroundLayerLookField& field : GroundLayerLookFields::All())
        {
            if (GroundLayerLookFields::IsSame(field, look, defaults))
            {
                continue;
            }
            if (field.kind == GroundLayerLookField::Kind::Number)
            {
                outJson[field.name] = look.*(field.number);
            }
            else if (field.kind == GroundLayerLookField::Kind::Toggle)
            {
                outJson[field.name] = look.*(field.toggle);
            }
            else
            {
                const glm::vec3& color = look.*(field.color);
                std::string hex = GroundLayerLookFields::ExactHex(color);
                if (!hex.empty())
                {
                    outJson[field.name] = hex;
                }
                else
                {
                    outJson[field.name] = {color.r, color.g, color.b};
                }
            }
        }
    }

    void ReadComponentEntries(const json& entries, const std::string& entityName, EntityEditSpec& outEdit,
                              std::vector<std::string>* outProblems)
    {
        std::vector<std::string> seenTypes;
        for (const auto& entry : entries)
        {
            if (!entry.is_object() || !entry.contains("type") || !entry["type"].is_string())
            {
                Report(outProblems, "A component of \"" + entityName + "\" has no \"type\"; it was skipped.");
                continue;
            }

            std::string type = entry["type"].get<std::string>();
            if (std::find(seenTypes.begin(), seenTypes.end(), type) != seenTypes.end())
            {
                Report(outProblems, "\"" + entityName + "\" has two " + type +
                                        " components; an object has at most one of each, so the second was "
                                        "skipped.");
                continue;
            }
            seenTypes.push_back(type);

            if (type == kTransformType)
            {
                ReadTransformEdit(entry, outEdit.transform);
            }
            else if (type == kMeshRendererType)
            {
                outEdit.meshRenderer = MeshRendererEditSpec();
                ReadMeshRendererEdit(entry, outEdit.meshRenderer.value());
            }
            else if (type == kColliderType)
            {
                outEdit.collider = ColliderEditSpec();
                ReadColliderEdit(entry, outEdit.collider.value());
            }
            else if (type == kRigidbodyType)
            {
                outEdit.rigidbody = RigidbodyEditSpec();
                ReadRigidbodyEdit(entry, outEdit.rigidbody.value());
            }
            else if (type == kVehicleType)
            {
                outEdit.vehicle = VehicleSpec();
                ReadVehicle(entry, outEdit.vehicle.value());
            }
            else if (type == kWheelType)
            {
                outEdit.wheel = WheelSpec();
                ReadWheel(entry, outEdit.wheel.value());
            }
            else if (type == kCharacterControllerType)
            {
                outEdit.characterController = CharacterControllerSpec();
                ReadCharacterController(entry, outEdit.characterController.value());
            }
            else if (type == kJointType)
            {
                outEdit.joint = JointSpec();
                ReadJoint(entry, outEdit.joint.value());
            }
            else if (type == kCameraType)
            {
                outEdit.camera = CameraEditSpec();
                ReadCameraEdit(entry, outEdit.camera.value());
                // A feed of a size that can be drawn, shown a way there is.
                for (std::optional<int>* side : {&outEdit.camera->feedWidth, &outEdit.camera->feedHeight})
                {
                    if (side->has_value() && (side->value() < 0 || side->value() > World::MaximumCameraFeedSide))
                    {
                        Report(outProblems, "\"" + entityName + "\"'s Camera has a feed " +
                                                std::to_string(side->value()) +
                                                " pixels a side; it is 0 (none) to " +
                                                std::to_string(World::MaximumCameraFeedSide) +
                                                ", and is held to that.");
                        *side = std::clamp(side->value(), 0, World::MaximumCameraFeedSide);
                    }
                }
                const std::optional<std::string>& look = outEdit.camera->feedLook;
                if (look.has_value() && !look.value().empty() && look.value() != "cctv")
                {
                    Report(outProblems, "\"" + entityName + "\"'s Camera has a \"feedLook\" of \"" + look.value() +
                                            "\"; it is \"\" or \"cctv\", and is read as \"\".");
                    outEdit.camera->feedLook = std::string();
                }
            }
            else if (type == kLightType)
            {
                outEdit.light = LightEditSpec();
                ReadLightEdit(entry, outEdit.light.value());
                const std::optional<std::string>& kind = outEdit.light->kind;
                if (kind.has_value() && kind.value() != "point" && kind.value() != "spot")
                {
                    Report(outProblems, "\"" + entityName + "\"'s Light has a \"kind\" of \"" + kind.value() +
                                            "\"; it is \"point\" or \"spot\", and is read as \"point\".");
                    outEdit.light->kind = std::string("point");
                }
            }
            else if (type == kDecalType)
            {
                outEdit.decal = DecalSpec();
                ReadDecal(entry, outEdit.decal.value());
            }
            else if (type == kSpriteRendererType)
            {
                outEdit.spriteRenderer = SpriteRendererEditSpec();
                ReadSpriteRendererEdit(entry, outEdit.spriteRenderer.value());
            }
            else if (type == kTextRendererType)
            {
                outEdit.textRenderer = TextRendererEditSpec();
                ReadTextRendererEdit(entry, outEdit.textRenderer.value());
            }
            else if (type == kParticleSystemType)
            {
                outEdit.particleSystem = ParticleSystemEditSpec();
                ParticleSystemEditSpec& particleSystem = outEdit.particleSystem.value();
                ReadParticleSystemEdit(entry, particleSystem);
                // A mode or space it does not know is the default's, named.
                ParticleMode mode = ParticleMode::Mesh;
                if (particleSystem.mode.has_value() && !ParticleModeFromName(particleSystem.mode.value(), mode))
                {
                    Report(outProblems, "The ParticleSystem of \"" + entityName + "\" has the mode \"" +
                                            particleSystem.mode.value() +
                                            "\", which is not \"mesh\", \"puff\" or \"veil\"; it is \"mesh\".");
                    particleSystem.mode.reset();
                }
                ParticleSpace space = ParticleSpace::World;
                if (particleSystem.space.has_value() && !ParticleSpaceFromName(particleSystem.space.value(), space))
                {
                    Report(outProblems, "The ParticleSystem of \"" + entityName + "\" has the space \"" +
                                            particleSystem.space.value() +
                                            "\", which is neither \"world\" nor \"local\"; it is \"world\".");
                    particleSystem.space.reset();
                }
            }
            else if (type == kAnimatorType)
            {
                outEdit.animator = AnimatorEditSpec();
                ReadAnimatorEdit(entry, outEdit.animator.value());
            }
            else if (type == kGroundLayerType)
            {
                outEdit.groundLayer = GroundLayerLook();
                ReadGroundLayer(entry, entityName, outEdit.groundLayer.value(), outProblems);
            }
            else if (type == kBehaviourType)
            {
                // The name its code is registered under in the project's
                // module. Code written into the scene runs nothing: the
                // model is told where code goes.
                if (entry.contains("name") && entry["name"].is_string())
                {
                    outEdit.behaviourName = entry["name"].get<std::string>();
                }
                if (entry.contains("source"))
                {
                    Report(outProblems, "The Behaviour of \"" + entityName +
                                            "\" carries its code in scene.json (\"source\"), which nothing runs; "
                                            "put it in a file under src/behaviours/, registered with "
                                            "GHOST_BEHAVIOUR(Name), and give the component that \"name\".");
                }
                else if (!outEdit.behaviourName.has_value())
                {
                    Report(outProblems, "The Behaviour of \"" + entityName +
                                            "\" has no \"name\", so it runs nothing; it was skipped.");
                }
                ReadBehaviourFields(entry, entityName, outEdit.behaviourFields, outProblems);
            }
            else
            {
                Report(outProblems, "\"" + entityName + "\" has a component of type \"" + type +
                                        "\", which is not one the engine knows (Transform, MeshRenderer, "
                                        "SpriteRenderer, TextRenderer, ParticleSystem, Animator, GroundLayer, Collider, Rigidbody, Joint, CharacterController, Vehicle, Wheel, "
                                        "Camera, Light, Decal, Behaviour); it was skipped.");
            }
        }
    }

    // A whole object made from what an "add" (or a full scene's entity)
    // carries: the Transform and exactly the components it names.
    EntitySpec BuildEntity(const EntityEditSpec& edit)
    {
        EntitySpec entity;
        entity.name = edit.name;
        MergeTransform(entity.transform, edit.transform);
        if (edit.behaviourName.has_value())
        {
            entity.behaviourName = edit.behaviourName.value();
        }
        if (!entity.behaviourName.empty())
        {
            entity.behaviourFields = edit.behaviourFields;
        }

        if (edit.meshRenderer.has_value())
        {
            entity.meshRenderer = MeshRendererSpec();
            MergeMeshRenderer(entity.meshRenderer.value(), edit.meshRenderer.value());
        }
        if (edit.collider.has_value())
        {
            entity.collider = ColliderSpec();
            MergeCollider(entity.collider.value(), edit.collider.value());
        }

        if (edit.rigidbody.has_value())
        {
            entity.rigidbody = RigidbodySpec();
            MergeRigidbody(entity.rigidbody.value(), edit.rigidbody.value());
        }

        entity.joint = edit.joint;
        entity.groundLayer = edit.groundLayer;
        entity.decal = edit.decal;
        entity.characterController = edit.characterController;
        entity.vehicle = edit.vehicle;
        entity.wheel = edit.wheel;

        if (edit.camera.has_value())
        {
            entity.camera = CameraSpec();
            MergeCamera(entity.camera.value(), edit.camera.value());
        }

        if (edit.light.has_value())
        {
            entity.light = LightSpec();
            MergeLight(entity.light.value(), edit.light.value());
        }

        if (edit.spriteRenderer.has_value())
        {
            entity.spriteRenderer = SpriteRendererSpec();
            MergeSpriteRenderer(entity.spriteRenderer.value(), edit.spriteRenderer.value());
        }

        if (edit.textRenderer.has_value())
        {
            entity.textRenderer = TextRendererSpec();
            MergeTextRenderer(entity.textRenderer.value(), edit.textRenderer.value());
        }

        if (edit.particleSystem.has_value())
        {
            entity.particleSystem = ParticleSystemSpec();
            MergeParticleSystem(entity.particleSystem.value(), edit.particleSystem.value());
        }

        if (edit.animator.has_value())
        {
            entity.animator = AnimatorSpec();
            MergeAnimator(entity.animator.value(), edit.animator.value());
        }
        return entity;
    }

    // Every parent a Transform names must be another object of the scene, and
    // following parents up from any object must end at a root (scene-objects.md
    // M1). One that does not is named, and the object it was named by stands as
    // a root, its numbers then read as the world's: a scene with a slip in it
    // still loads whole, as one with a field of the wrong type does.
    void CheckParents(SceneSpec& spec, bool isWholeScene, std::vector<std::string>& problems)
    {
        std::map<std::string, size_t> indexByName;
        for (size_t index = 0; index < spec.entities.size(); ++index)
        {
            indexByName.emplace(spec.entities[index].name, index);
        }

        for (EntitySpec& entity : spec.entities)
        {
            const std::string parent = entity.transform.parent;
            if (parent.empty())
            {
                continue;
            }
            if (parent == entity.name)
            {
                problems.push_back(entity.name + " names itself as its parent; it stands as a root.");
                entity.transform.parent.clear();
                continue;
            }
            if (isWholeScene && indexByName.count(parent) == 0)
            {
                problems.push_back(entity.name + " names \"" + parent +
                                   "\" as its parent, which no object of the scene is; it stands as a root.");
                entity.transform.parent.clear();
            }
        }

        // A loop: walking up from an object comes back to it. The first object
        // of a loop in the scene's order is cut from its parent, which opens
        // it; an object above which a loop lies, but which is no part of it,
        // keeps its parent, and is a root's descendant once the loop is open.
        for (EntitySpec& entity : spec.entities)
        {
            std::set<std::string> passed;
            passed.insert(entity.name);
            std::string above = entity.transform.parent;
            while (!above.empty())
            {
                if (above == entity.name)
                {
                    problems.push_back(entity.name + "'s parents lead back to it, a loop; it stands as a root.");
                    entity.transform.parent.clear();
                    break;
                }
                if (passed.count(above) != 0)
                {
                    break;
                }
                passed.insert(above);
                // Past these objects (a parent of the loaded scene's), the
                // walk is the scene's to finish: SceneService cuts a loop
                // that closes there.
                std::map<std::string, size_t>::const_iterator found = indexByName.find(above);
                if (found == indexByName.end())
                {
                    break;
                }
                above = spec.entities[found->second].transform.parent;
            }
        }
    }

    // The scene's "physics": gravity, the layers' names, and the pairs of
    // them that do not meet. A pair naming a layer the scene has not is named
    // and left out; "Default" needs no naming.
    void ReadPhysics(const json& physicsJson, PhysicsSpec& physics, std::vector<std::string>& problems)
    {
        ReadFloat(physicsJson, "gravityX", physics.gravityX);
        ReadFloat(physicsJson, "gravityY", physics.gravityY);
        ReadFloat(physicsJson, "gravityZ", physics.gravityZ);

        if (physicsJson.contains("layers") && physicsJson["layers"].is_array())
        {
            for (const auto& layerJson : physicsJson["layers"])
            {
                if (!layerJson.is_string() || layerJson.get<std::string>().empty())
                {
                    continue;
                }
                std::string layer = layerJson.get<std::string>();
                if (std::find(physics.layers.begin(), physics.layers.end(), layer) == physics.layers.end())
                {
                    physics.layers.push_back(layer);
                }
            }
        }

        auto isLayer = [&physics](const std::string& layer)
        {
            return layer == "Default" ||
                   std::find(physics.layers.begin(), physics.layers.end(), layer) != physics.layers.end();
        };
        if (physicsJson.contains("ignoredPairs") && physicsJson["ignoredPairs"].is_array())
        {
            for (const auto& pairJson : physicsJson["ignoredPairs"])
            {
                if (!pairJson.is_array() || pairJson.size() != 2 || !pairJson[0].is_string() ||
                    !pairJson[1].is_string())
                {
                    problems.push_back("A pair of \"physics\".\"ignoredPairs\" is not two layer names; it is left out.");
                    continue;
                }
                std::string first = pairJson[0].get<std::string>();
                std::string second = pairJson[1].get<std::string>();
                if (!isLayer(first) || !isLayer(second))
                {
                    problems.push_back("\"physics\".\"ignoredPairs\" names \"" + (isLayer(first) ? second : first) +
                                       "\", which is not one of \"physics\".\"layers\"; the pair is left out.");
                    continue;
                }
                physics.ignoredPairs.emplace_back(first, second);
            }
        }
    }

    // A scene file's JSON body. `isWholeScene` is false for objects joining a loaded scene
    // (TryParseObjects), whose parents may be that scene's.
    bool ParseScene(const std::string& jsonText, SceneSpec& out, std::vector<std::string>* outProblems,
                    bool isWholeScene)
    {
        try
        {
            json root = json::parse(jsonText);
            if (!root.contains("entities") || !root["entities"].is_array())
            {
                return false;
            }

            // A whole scene that names no version is one written before
            // there were any; objects joining a loaded scene are of today's.
            int version = isWholeScene ? 2 : kSceneVersion;
            if (root.contains("version") && root["version"].is_number_integer())
            {
                version = root["version"].get<int>();
            }
            bool isBeforePhysicsContract = version < 3;

            SceneSpec spec;
            std::vector<std::string> problems;
            for (const auto& entityJson : root["entities"])
            {
                if (!entityJson.is_object())
                {
                    continue;
                }

                // Read into the fields it carries, then built: what an entity
                // leaves out takes the engine's defaults.
                EntityEditSpec entry;
                entry.name = "Unknown";
                ReadString(entityJson, "name", entry.name);
                if (entityJson.contains("components") && entityJson["components"].is_array())
                {
                    ReadComponentEntries(entityJson["components"], entry.name, entry, &problems);
                }
                else
                {
                    problems.push_back("\"" + entry.name +
                                       "\" has no \"components\" array, so it has nothing but a Transform at "
                                       "the origin.");
                }

                // Before version 3 a Collider that named no restitution
                // bounced by 0.6, and the serialiser left out exactly that
                // value: written in here, the scene bounces as authored.
                if (isBeforePhysicsContract && entry.collider.has_value() && !entry.collider->restitution.has_value())
                {
                    entry.collider->restitution = World::LegacyRestitution;
                }

                spec.entities.push_back(BuildEntity(entry));
            }

            CheckParents(spec, isWholeScene, problems);

            // And its bodies fell at 9.8, unless it says its own gravity now.
            if (isBeforePhysicsContract)
            {
                spec.physics.gravityY = -World::LegacyGravity;
            }
            if (root.contains("physics") && root["physics"].is_object())
            {
                ReadPhysics(root["physics"], spec.physics, problems);
            }

            if (root.contains("environment") && root["environment"].is_object())
            {
                ReadEnvironment(root["environment"], spec.environment, problems);
            }

            out = std::move(spec);
            if (outProblems != nullptr)
            {
                outProblems->insert(outProblems->end(), problems.begin(), problems.end());
            }
            return true;
        }
        catch (const std::exception&)
        {
            // Malformed JSON — skip the block, never crash.
            return false;
        }
    }

    // A MeshRenderer's fields, into its entry or a mesh ParticleSystem's: what
    // it draws and in what colour always, every other field only where it is
    // not the default, for the reason SerializeSpec gives.
    void WriteMeshRendererFields(const MeshRendererSpec& meshRenderer, ordered_json& outJson)
    {
        outJson["mesh"] = meshRenderer.mesh;
        outJson["color"] = meshRenderer.colorHex;
        if (!meshRenderer.texture.empty())
        {
            outJson["texture"] = meshRenderer.texture;
        }
        if (meshRenderer.tilingX != 1.0f)
        {
            outJson["tilingX"] = meshRenderer.tilingX;
        }
        if (meshRenderer.tilingY != 1.0f)
        {
            outJson["tilingY"] = meshRenderer.tilingY;
        }
        if (meshRenderer.stochastic)
        {
            outJson["stochastic"] = true;
        }
        if (meshRenderer.uvOffsetX != 0.0f)
        {
            outJson["uvOffsetX"] = meshRenderer.uvOffsetX;
        }
        if (meshRenderer.uvOffsetY != 0.0f)
        {
            outJson["uvOffsetY"] = meshRenderer.uvOffsetY;
        }
        if (meshRenderer.roughness != 1.0f)
        {
            outJson["roughness"] = meshRenderer.roughness;
        }
        if (!meshRenderer.emissive.empty())
        {
            outJson["emissive"] = meshRenderer.emissive;
        }
        if (meshRenderer.emissiveIntensity != 1.0f)
        {
            outJson["emissiveIntensity"] = meshRenderer.emissiveIntensity;
        }
        if (meshRenderer.opacity != 1.0f)
        {
            outJson["opacity"] = meshRenderer.opacity;
        }
        if (meshRenderer.metallic != 0.0f)
        {
            outJson["metallic"] = meshRenderer.metallic;
        }
        if (!meshRenderer.normalMap.empty())
        {
            outJson["normalMap"] = meshRenderer.normalMap;
        }
        if (meshRenderer.normalScale != 1.0f)
        {
            outJson["normalScale"] = meshRenderer.normalScale;
        }
        if (!meshRenderer.metallicRoughnessMap.empty())
        {
            outJson["metallicRoughnessMap"] = meshRenderer.metallicRoughnessMap;
        }
        if (meshRenderer.transmission != 0.0f)
        {
            outJson["transmission"] = meshRenderer.transmission;
        }
        if (meshRenderer.ior != 1.5f)
        {
            outJson["ior"] = meshRenderer.ior;
        }
        if (meshRenderer.coat != -1.0f)
        {
            outJson["coat"] = meshRenderer.coat;
        }
        if (meshRenderer.coatRoughness != 0.03f)
        {
            outJson["coatRoughness"] = meshRenderer.coatRoughness;
        }
        if (meshRenderer.sheen != 0.0f)
        {
            outJson["sheen"] = meshRenderer.sheen;
        }
        if (meshRenderer.sheenRoughness != 0.5f)
        {
            outJson["sheenRoughness"] = meshRenderer.sheenRoughness;
        }
        if (!meshRenderer.detail.empty())
        {
            outJson["detail"] = meshRenderer.detail;
        }
        if (meshRenderer.detailMillimetres != 1.0f)
        {
            outJson["detailMillimetres"] = meshRenderer.detailMillimetres;
        }
        if (meshRenderer.detailStrength != 0.0f)
        {
            outJson["detailStrength"] = meshRenderer.detailStrength;
        }
        if (!meshRenderer.lods.empty())
        {
            ordered_json lodsJson = ordered_json::array();
            for (const MeshLod& lod : meshRenderer.lods)
            {
                ordered_json lodJson;
                lodJson["mesh"] = lod.mesh;
                lodJson["fromDistance"] = lod.fromDistance;
                lodsJson.push_back(std::move(lodJson));
            }
            outJson["lods"] = std::move(lodsJson);
        }
        if (meshRenderer.drawDistance != 0.0f)
        {
            outJson["drawDistance"] = meshRenderer.drawDistance;
        }
        if (!meshRenderer.castsShadows)
        {
            outJson["castsShadows"] = false;
        }
        if (!meshRenderer.showsInFeeds)
        {
            outJson["showsInFeeds"] = false;
        }
        if (!meshRenderer.shadowMesh.empty())
        {
            outJson["shadowMesh"] = meshRenderer.shadowMesh;
        }
    }
}

bool SceneParser::TryParseJson(const std::string& jsonText, SceneSpec& out, std::vector<std::string>* outProblems)
{
    return ParseScene(jsonText, out, outProblems, true);
}

bool SceneParser::TryParseObjects(const std::string& jsonText, SceneSpec& out,
                                  std::vector<std::string>* outProblems)
{
    return ParseScene(jsonText, out, outProblems, false);
}

SceneSpec SceneParser::NewScene()
{
    SceneSpec scene;
    scene.entities.push_back(DefaultCameraEntity(kMainCameraName));
    return scene;
}

std::string SceneParser::SerializeSpec(const SceneSpec& spec)
{
    // Ordered, so an object reads name first and each component type first:
    // the file is read by the model as well as by the parser.
    ordered_json entities = ordered_json::array();
    for (const auto& entity : spec.entities)
    {
        ordered_json components = ordered_json::array();

        // The Transform first, always: every object has one.
        ordered_json transform;
        transform["type"] = kTransformType;
        // Before the numbers, which are in its space; only a child has one.
        if (!entity.transform.parent.empty())
        {
            transform["parent"] = entity.transform.parent;
        }
        transform["x"] = entity.transform.x;
        transform["y"] = entity.transform.y;
        transform["z"] = entity.transform.z;
        // Only a turn is written, for the reason an empty texture is not: a
        // scene that never turned anything saves back exactly as it was.
        const Rotation& rotation = entity.transform.rotation;
        if (!RotationMath::IsIdentity(rotation))
        {
            transform["rotation"] = {{"x", rotation.x}, {"y", rotation.y}, {"z", rotation.z}, {"w", rotation.w}};
        }
        transform["scaleX"] = entity.transform.scaleX;
        transform["scaleY"] = entity.transform.scaleY;
        transform["scaleZ"] = entity.transform.scaleZ;
        components.push_back(std::move(transform));

        // Every other field below is written only where it differs from the
        // component's default, for the reason texture always was: a default in
        // every entity is noise the model reads past, and a scene that never
        // used a field saves back exactly as it was.
        if (entity.meshRenderer.has_value())
        {
            const MeshRendererSpec& meshRenderer = entity.meshRenderer.value();
            ordered_json meshRendererJson;
            meshRendererJson["type"] = kMeshRendererType;
            WriteMeshRendererFields(meshRenderer, meshRendererJson);
            components.push_back(std::move(meshRendererJson));
        }

        // The look of the layer on its ground, beside what it lies on.
        if (entity.groundLayer.has_value())
        {
            ordered_json groundLayerJson;
            groundLayerJson["type"] = kGroundLayerType;
            WriteGroundLayerFields(entity.groundLayer.value(), groundLayerJson);
            components.push_back(std::move(groundLayerJson));
        }

        // Beside the other renderer, and like it: what it draws and in what
        // colour always, every other field only where it is not the default
        // (a corner radius only when one is named).
        if (entity.spriteRenderer.has_value())
        {
            const SpriteRendererSpec& spriteRenderer = entity.spriteRenderer.value();
            const SpriteRendererSpec defaults;
            ordered_json spriteRendererJson;
            spriteRendererJson["type"] = kSpriteRendererType;
            spriteRendererJson["sprite"] = spriteRenderer.sprite;
            spriteRendererJson["color"] = spriteRenderer.colorHex;
            if (spriteRenderer.opacity != defaults.opacity)
            {
                spriteRendererJson["opacity"] = spriteRenderer.opacity;
            }
            if (spriteRenderer.cornerRadius >= 0.0f)
            {
                spriteRendererJson["cornerRadius"] = spriteRenderer.cornerRadius;
            }
            if (spriteRenderer.startDegrees != defaults.startDegrees)
            {
                spriteRendererJson["startDegrees"] = spriteRenderer.startDegrees;
            }
            if (spriteRenderer.endDegrees != defaults.endDegrees)
            {
                spriteRendererJson["endDegrees"] = spriteRenderer.endDegrees;
            }
            if (spriteRenderer.thickness != defaults.thickness)
            {
                spriteRendererJson["thickness"] = spriteRenderer.thickness;
            }
            if (spriteRenderer.outlineWidth != defaults.outlineWidth)
            {
                spriteRendererJson["outlineWidth"] = spriteRenderer.outlineWidth;
            }
            if (spriteRenderer.outlineColorHex != defaults.outlineColorHex)
            {
                spriteRendererJson["outlineColor"] = spriteRenderer.outlineColorHex;
            }
            if (spriteRenderer.fill != defaults.fill)
            {
                spriteRendererJson["fill"] = spriteRenderer.fill;
            }
            if (spriteRenderer.softness != defaults.softness)
            {
                spriteRendererJson["softness"] = spriteRenderer.softness;
            }
            if (spriteRenderer.backdropBlur != defaults.backdropBlur)
            {
                spriteRendererJson["backdropBlur"] = spriteRenderer.backdropBlur;
            }
            if (spriteRenderer.layer != defaults.layer)
            {
                spriteRendererJson["layer"] = spriteRenderer.layer;
            }
            if (spriteRenderer.order != defaults.order)
            {
                spriteRendererJson["order"] = spriteRenderer.order;
            }
            components.push_back(std::move(spriteRendererJson));
        }

        // The words and their colour always; every other field only where it
        // differs from the default.
        if (entity.textRenderer.has_value())
        {
            const TextRendererSpec& textRenderer = entity.textRenderer.value();
            const TextRendererSpec defaults;
            ordered_json textRendererJson;
            textRendererJson["type"] = kTextRendererType;
            textRendererJson["text"] = textRenderer.text;
            textRendererJson["color"] = textRenderer.colorHex;
            if (textRenderer.size != defaults.size)
            {
                textRendererJson["size"] = textRenderer.size;
            }
            if (textRenderer.align != defaults.align)
            {
                textRendererJson["align"] = textRenderer.align;
            }
            if (textRenderer.font != defaults.font)
            {
                textRendererJson["font"] = textRenderer.font;
            }
            if (textRenderer.opacity != defaults.opacity)
            {
                textRendererJson["opacity"] = textRenderer.opacity;
            }
            if (textRenderer.layer != defaults.layer)
            {
                textRendererJson["layer"] = textRenderer.layer;
            }
            if (textRenderer.order != defaults.order)
            {
                textRendererJson["order"] = textRenderer.order;
            }
            if (textRenderer.letterSpacing != defaults.letterSpacing)
            {
                textRendererJson["letterSpacing"] = textRenderer.letterSpacing;
            }
            if (textRenderer.tabularFigures != defaults.tabularFigures)
            {
                textRendererJson["tabularFigures"] = textRenderer.tabularFigures;
            }
            if (textRenderer.softness != defaults.softness)
            {
                textRendererJson["softness"] = textRenderer.softness;
            }
            components.push_back(std::move(textRendererJson));
        }

        // Its mode always; its space when it is the object's; then what its
        // mode draws by, each field only where it is not the default.
        if (entity.particleSystem.has_value())
        {
            const ParticleSystemSpec& particleSystem = entity.particleSystem.value();
            const ParticleSystemSpec defaults;
            ordered_json particleSystemJson;
            particleSystemJson["type"] = kParticleSystemType;
            particleSystemJson["mode"] = particleSystem.mode;
            if (particleSystem.space != defaults.space)
            {
                particleSystemJson["space"] = particleSystem.space;
            }
            if (particleSystem.mode == "puff")
            {
                if (particleSystem.meshRenderer.drawDistance != 0.0f)
                {
                    particleSystemJson["drawDistance"] = particleSystem.meshRenderer.drawDistance;
                }
                if (particleSystem.softMetres != defaults.softMetres)
                {
                    particleSystemJson["softMetres"] = particleSystem.softMetres;
                }
                if (particleSystem.sunGlow != defaults.sunGlow)
                {
                    particleSystemJson["sunGlow"] = particleSystem.sunGlow;
                }
                if (particleSystem.crisp)
                {
                    particleSystemJson["crisp"] = true;
                }
                if (particleSystem.glow != defaults.glow)
                {
                    particleSystemJson["glow"] = particleSystem.glow;
                }
                if (particleSystem.brightness != defaults.brightness)
                {
                    particleSystemJson["brightness"] = particleSystem.brightness;
                }
                if (particleSystem.flat)
                {
                    particleSystemJson["flat"] = true;
                }
                if (particleSystem.solid)
                {
                    particleSystemJson["solid"] = true;
                }
                if (particleSystem.seenThroughMetres > 0.0f)
                {
                    particleSystemJson["seenThroughMetres"] = particleSystem.seenThroughMetres;
                }
                if (particleSystem.dustShade > 0.0f)
                {
                    particleSystemJson["dustShade"] = particleSystem.dustShade;
                }
                if (particleSystem.nearMetres > 0.0f)
                {
                    particleSystemJson["nearMetres"] = particleSystem.nearMetres;
                }
                if (!particleSystem.image.empty())
                {
                    particleSystemJson["image"] = particleSystem.image;
                    if (particleSystem.imageColumns > 1)
                    {
                        particleSystemJson["imageColumns"] = particleSystem.imageColumns;
                    }
                    if (particleSystem.imageRows > 1)
                    {
                        particleSystemJson["imageRows"] = particleSystem.imageRows;
                    }
                }
                if (particleSystem.litAcross)
                {
                    particleSystemJson["litAcross"] = true;
                }
                if (particleSystem.litSixWays)
                {
                    particleSystemJson["litSixWays"] = true;
                }
                if (particleSystem.ofGround)
                {
                    particleSystemJson["ofGround"] = true;
                }
                if (ordered_json veilJson = WriteVeilLook(particleSystem.veil); !veilJson.empty())
                {
                    particleSystemJson["veil"] = std::move(veilJson);
                }
                if (particleSystem.motion.has_value())
                {
                    particleSystemJson["motion"] = WriteParticleMotion(particleSystem.motion.value());
                }
            }
            else
            {
                WriteMeshRendererFields(particleSystem.meshRenderer, particleSystemJson);
            }
            components.push_back(std::move(particleSystemJson));
        }

        // Its clip always; its speed and whether it loops where they are not
        // the default.
        if (entity.animator.has_value())
        {
            const AnimatorSpec& animator = entity.animator.value();
            const AnimatorSpec defaults;
            ordered_json animatorJson;
            animatorJson["type"] = kAnimatorType;
            animatorJson["clip"] = animator.clip;
            if (animator.speed != defaults.speed)
            {
                animatorJson["speed"] = animator.speed;
            }
            if (animator.loop != defaults.loop)
            {
                animatorJson["loop"] = animator.loop;
            }
            components.push_back(std::move(animatorJson));
        }

        if (entity.collider.has_value())
        {
            const ColliderSpec& collider = entity.collider.value();
            ordered_json colliderJson;
            colliderJson["type"] = kColliderType;
            colliderJson["shape"] = collider.shape;
            if (!collider.mesh.empty())
            {
                colliderJson["mesh"] = collider.mesh;
            }
            if (collider.sizeX != 1.0f)
            {
                colliderJson["sizeX"] = collider.sizeX;
            }
            if (collider.sizeY != 1.0f)
            {
                colliderJson["sizeY"] = collider.sizeY;
            }
            if (collider.sizeZ != 1.0f)
            {
                colliderJson["sizeZ"] = collider.sizeZ;
            }
            if (collider.centerX != 0.0f)
            {
                colliderJson["centerX"] = collider.centerX;
            }
            if (collider.centerY != 0.0f)
            {
                colliderJson["centerY"] = collider.centerY;
            }
            if (collider.centerZ != 0.0f)
            {
                colliderJson["centerZ"] = collider.centerZ;
            }
            if (collider.friction != World::DefaultFriction)
            {
                colliderJson["friction"] = collider.friction;
            }
            if (!collider.layer.empty())
            {
                colliderJson["layer"] = collider.layer;
            }
            if (collider.isTrigger)
            {
                colliderJson["isTrigger"] = true;
            }
            // Omitted at the world's value so the scene keeps following the world's.
            if (collider.restitution != World::DefaultRestitution)
            {
                colliderJson["restitution"] = collider.restitution;
            }
            components.push_back(std::move(colliderJson));
        }

        if (entity.rigidbody.has_value())
        {
            const RigidbodySpec& rigidbody = entity.rigidbody.value();
            ordered_json rigidbodyJson;
            rigidbodyJson["type"] = kRigidbodyType;
            rigidbodyJson["mass"] = rigidbody.mass;
            if (rigidbody.velocityX != 0.0f)
            {
                rigidbodyJson["velocityX"] = rigidbody.velocityX;
            }
            if (rigidbody.velocityY != 0.0f)
            {
                rigidbodyJson["velocityY"] = rigidbody.velocityY;
            }
            if (rigidbody.velocityZ != 0.0f)
            {
                rigidbodyJson["velocityZ"] = rigidbody.velocityZ;
            }
            if (rigidbody.angularVelocityX != 0.0f)
            {
                rigidbodyJson["angularVelocityX"] = rigidbody.angularVelocityX;
            }
            if (rigidbody.angularVelocityY != 0.0f)
            {
                rigidbodyJson["angularVelocityY"] = rigidbody.angularVelocityY;
            }
            if (rigidbody.angularVelocityZ != 0.0f)
            {
                rigidbodyJson["angularVelocityZ"] = rigidbody.angularVelocityZ;
            }
            if (rigidbody.isKinematic)
            {
                rigidbodyJson["isKinematic"] = true;
            }
            if (!rigidbody.useGravity)
            {
                rigidbodyJson["useGravity"] = false;
            }
            if (rigidbody.linearDamping != World::DefaultLinearDamping)
            {
                rigidbodyJson["linearDamping"] = rigidbody.linearDamping;
            }
            if (rigidbody.angularDamping != World::DefaultAngularDamping)
            {
                rigidbodyJson["angularDamping"] = rigidbody.angularDamping;
            }
            if (rigidbody.freezePositionX)
            {
                rigidbodyJson["freezePositionX"] = true;
            }
            if (rigidbody.freezePositionY)
            {
                rigidbodyJson["freezePositionY"] = true;
            }
            if (rigidbody.freezePositionZ)
            {
                rigidbodyJson["freezePositionZ"] = true;
            }
            if (rigidbody.freezeRotationX)
            {
                rigidbodyJson["freezeRotationX"] = true;
            }
            if (rigidbody.freezeRotationY)
            {
                rigidbodyJson["freezeRotationY"] = true;
            }
            if (rigidbody.freezeRotationZ)
            {
                rigidbodyJson["freezeRotationZ"] = true;
            }
            if (!rigidbody.interpolate)
            {
                rigidbodyJson["interpolate"] = false;
            }
            if (rigidbody.collisionDetection != "discrete")
            {
                rigidbodyJson["collisionDetection"] = rigidbody.collisionDetection;
            }
            components.push_back(std::move(rigidbodyJson));
        }

        if (entity.vehicle.has_value())
        {
            const VehicleSpec& vehicle = entity.vehicle.value();
            ordered_json vehicleJson;
            vehicleJson["type"] = kVehicleType;
            for (const SpecNumber<VehicleSpec>& number : VehicleSpec::Numbers())
            {
                if (vehicle.*number.field != number.standard)
                {
                    vehicleJson[number.name] = vehicle.*number.field;
                }
            }
            components.push_back(std::move(vehicleJson));
        }

        if (entity.wheel.has_value())
        {
            const WheelSpec& wheel = entity.wheel.value();
            ordered_json wheelJson;
            wheelJson["type"] = kWheelType;
            for (const SpecNumber<WheelSpec>& number : WheelSpec::Numbers())
            {
                if (wheel.*number.field != number.standard)
                {
                    wheelJson[number.name] = wheel.*number.field;
                }
            }
            if (wheel.steers != false)
            {
                wheelJson["steers"] = wheel.steers;
            }
            if (wheel.drives != true)
            {
                wheelJson["drives"] = wheel.drives;
            }
            components.push_back(std::move(wheelJson));
        }

        if (entity.characterController.has_value())
        {
            const CharacterControllerSpec& character = entity.characterController.value();
            const CharacterControllerSpec defaults;
            ordered_json characterJson;
            characterJson["type"] = kCharacterControllerType;
            if (character.slopeLimit != defaults.slopeLimit)
            {
                characterJson["slopeLimit"] = character.slopeLimit;
            }
            if (character.stepHeight != defaults.stepHeight)
            {
                characterJson["stepHeight"] = character.stepHeight;
            }
            if (character.mass != defaults.mass)
            {
                characterJson["mass"] = character.mass;
            }
            if (character.pushForce != defaults.pushForce)
            {
                characterJson["pushForce"] = character.pushForce;
            }
            if (!character.useGravity)
            {
                characterJson["useGravity"] = false;
            }
            if (!character.layer.empty())
            {
                characterJson["layer"] = character.layer;
            }
            if (!character.bodyLayer.empty())
            {
                characterJson["bodyLayer"] = character.bodyLayer;
            }
            components.push_back(std::move(characterJson));
        }

        if (entity.joint.has_value())
        {
            const JointSpec& joint = entity.joint.value();
            ordered_json jointJson;
            jointJson["type"] = kJointType;
            jointJson["kind"] = joint.kind;
            if (!joint.connectedTo.empty())
            {
                jointJson["connectedTo"] = joint.connectedTo;
            }
            if (joint.anchorX != 0.0f)
            {
                jointJson["anchorX"] = joint.anchorX;
            }
            if (joint.anchorY != 0.0f)
            {
                jointJson["anchorY"] = joint.anchorY;
            }
            if (joint.anchorZ != 0.0f)
            {
                jointJson["anchorZ"] = joint.anchorZ;
            }
            if (joint.axisX != 0.0f)
            {
                jointJson["axisX"] = joint.axisX;
            }
            if (joint.axisY != 1.0f)
            {
                jointJson["axisY"] = joint.axisY;
            }
            if (joint.axisZ != 0.0f)
            {
                jointJson["axisZ"] = joint.axisZ;
            }
            if (joint.connectedAnchorX != 0.0f)
            {
                jointJson["connectedAnchorX"] = joint.connectedAnchorX;
            }
            if (joint.connectedAnchorY != 0.0f)
            {
                jointJson["connectedAnchorY"] = joint.connectedAnchorY;
            }
            if (joint.connectedAnchorZ != 0.0f)
            {
                jointJson["connectedAnchorZ"] = joint.connectedAnchorZ;
            }
            if (joint.minimum != 0.0f)
            {
                jointJson["minimum"] = joint.minimum;
            }
            if (joint.maximum != 0.0f)
            {
                jointJson["maximum"] = joint.maximum;
            }
            if (joint.swingAside != 45.0f)
            {
                jointJson["swingAside"] = joint.swingAside;
            }
            if (joint.swingUp != 45.0f)
            {
                jointJson["swingUp"] = joint.swingUp;
            }
            if (joint.motorSpeed != 0.0f)
            {
                jointJson["motorSpeed"] = joint.motorSpeed;
            }
            if (joint.motorForce != 0.0f)
            {
                jointJson["motorForce"] = joint.motorForce;
            }
            if (joint.spring != 0.0f)
            {
                jointJson["spring"] = joint.spring;
            }
            if (joint.damping != 0.0f)
            {
                jointJson["damping"] = joint.damping;
            }
            if (joint.hasLimits)
            {
                jointJson["hasLimits"] = true;
            }
            components.push_back(std::move(jointJson));
        }

        if (entity.camera.has_value())
        {
            const CameraSpec& camera = entity.camera.value();
            ordered_json cameraJson;
            cameraJson["type"] = kCameraType;
            cameraJson["fieldOfView"] = camera.fieldOfView;
            if (camera.nearPlane != World::CameraNear)
            {
                cameraJson["near"] = camera.nearPlane;
            }
            if (camera.farPlane != World::CameraFar)
            {
                cameraJson["far"] = camera.farPlane;
            }
            if (camera.feedWidth > 0 && camera.feedHeight > 0)
            {
                cameraJson["feedWidth"] = camera.feedWidth;
                cameraJson["feedHeight"] = camera.feedHeight;
                if (!camera.feedLook.empty())
                {
                    cameraJson["feedLook"] = camera.feedLook;
                }
            }
            components.push_back(std::move(cameraJson));
        }

        if (entity.light.has_value())
        {
            const LightSpec& light = entity.light.value();
            const LightSpec defaults;
            ordered_json lightJson;
            lightJson["type"] = kLightType;
            lightJson["kind"] = light.kind;
            lightJson["color"] = light.colorHex;
            lightJson["intensity"] = light.intensity;
            lightJson["range"] = light.range;
            if (light.kind == "spot" || light.spotAngle != defaults.spotAngle)
            {
                lightJson["spotAngle"] = light.spotAngle;
            }
            if (light.kind == "spot" || light.innerSpotAngle != defaults.innerSpotAngle)
            {
                lightJson["innerSpotAngle"] = light.innerSpotAngle;
            }
            if (light.castsShadows)
            {
                lightJson["castsShadows"] = true;
            }
            components.push_back(std::move(lightJson));
        }

        // Its picture and its colour always, every other field only where it
        // is not the default.
        if (entity.decal.has_value())
        {
            const DecalSpec& decal = entity.decal.value();
            const DecalSpec defaults;
            ordered_json decalJson;
            decalJson["type"] = kDecalType;
            decalJson["image"] = decal.image;
            decalJson["color"] = decal.colorHex;
            if (decal.opacity != defaults.opacity)
            {
                decalJson["opacity"] = decal.opacity;
            }
            if (decal.roughness != defaults.roughness)
            {
                decalJson["roughness"] = decal.roughness;
            }
            if (decal.wear != defaults.wear)
            {
                decalJson["wear"] = decal.wear;
            }
            if (decal.reach != defaults.reach)
            {
                decalJson["reach"] = decal.reach;
            }
            if (!decal.surface.empty())
            {
                decalJson["surface"] = decal.surface;
            }
            if (decal.order != defaults.order)
            {
                decalJson["order"] = decal.order;
            }
            components.push_back(std::move(decalJson));
        }

        // No entry when there is no behaviour, so the round-trip through
        // TryParseJson reproduces the same empty value.
        if (!entity.behaviourName.empty())
        {
            ordered_json behaviourJson;
            behaviourJson["type"] = kBehaviourType;
            behaviourJson["name"] = entity.behaviourName;
            if (!entity.behaviourFields.empty())
            {
                ordered_json fieldsJson = ordered_json::object();
                for (const BehaviourField& field : entity.behaviourFields)
                {
                    // A value that is not JSON (a game wrote it wrong) is left
                    // out rather than written as something it never was.
                    ordered_json value = ordered_json::parse(field.valueJson, nullptr, false);
                    if (!value.is_discarded())
                    {
                        fieldsJson[field.name] = std::move(value);
                    }
                }
                behaviourJson["fields"] = std::move(fieldsJson);
            }
            components.push_back(std::move(behaviourJson));
        }

        ordered_json entityJson;
        entityJson["name"] = entity.name;
        entityJson["components"] = std::move(components);
        entities.push_back(std::move(entityJson));
    }

    // The version first, so a file says what it is before anything else.
    ordered_json root;
    root["version"] = kSceneVersion;
    root["entities"] = std::move(entities);

    // What the scene's physics changed from the engine's, and no block when
    // it changed nothing.
    const PhysicsSpec physicsDefaults;
    ordered_json physicsJson = ordered_json::object();
    if (spec.physics.gravityX != physicsDefaults.gravityX)
    {
        physicsJson["gravityX"] = spec.physics.gravityX;
    }
    if (spec.physics.gravityY != physicsDefaults.gravityY)
    {
        physicsJson["gravityY"] = spec.physics.gravityY;
    }
    if (spec.physics.gravityZ != physicsDefaults.gravityZ)
    {
        physicsJson["gravityZ"] = spec.physics.gravityZ;
    }
    if (!spec.physics.layers.empty())
    {
        physicsJson["layers"] = spec.physics.layers;
    }
    if (!spec.physics.ignoredPairs.empty())
    {
        ordered_json pairsJson = ordered_json::array();
        for (const std::pair<std::string, std::string>& ignored : spec.physics.ignoredPairs)
        {
            pairsJson.push_back(ordered_json::array({ignored.first, ignored.second}));
        }
        physicsJson["ignoredPairs"] = std::move(pairsJson);
    }
    if (!physicsJson.empty())
    {
        root["physics"] = std::move(physicsJson);
    }

    // Only what a scene changed from the engine's light is written, and no
    // block at all when it changed nothing: a scene that never named an
    // environment saves back exactly as it was, and keeps following the
    // engine's defaults if those ever move.
    const EnvironmentSpec defaults;
    const EnvironmentSpec& environment = spec.environment;
    ordered_json environmentJson = ordered_json::object();
    if (environment.sunDirectionX != defaults.sunDirectionX || environment.sunDirectionY != defaults.sunDirectionY ||
        environment.sunDirectionZ != defaults.sunDirectionZ)
    {
        environmentJson["sunDirection"] = {{"x", environment.sunDirectionX},
                                           {"y", environment.sunDirectionY},
                                           {"z", environment.sunDirectionZ}};
    }
    if (environment.hasSunTime)
    {
        ordered_json sunTime = {{"hour", environment.sunHour}};
        if (environment.sunLatitude != defaults.sunLatitude)
        {
            sunTime["latitude"] = environment.sunLatitude;
        }
        if (environment.sunDayOfYear != defaults.sunDayOfYear)
        {
            sunTime["dayOfYear"] = environment.sunDayOfYear;
        }
        if (environment.sunNorth != defaults.sunNorth)
        {
            sunTime["north"] = environment.sunNorth;
        }
        environmentJson["sunTime"] = std::move(sunTime);
    }
    if (environment.sunColorHex != defaults.sunColorHex)
    {
        environmentJson["sunColor"] = environment.sunColorHex;
    }
    if (environment.sunIntensity != defaults.sunIntensity)
    {
        environmentJson["sunIntensity"] = environment.sunIntensity;
    }
    if (environment.exposure != defaults.exposure)
    {
        environmentJson["exposure"] = environment.exposure;
    }
    if (environment.ambientColorHex != defaults.ambientColorHex)
    {
        environmentJson["ambientColor"] = environment.ambientColorHex;
    }
    if (environment.skyColorHex != defaults.skyColorHex)
    {
        environmentJson["skyColor"] = environment.skyColorHex;
    }
    if (environment.bounceColorHex != defaults.bounceColorHex)
    {
        environmentJson["bounceColor"] = environment.bounceColorHex;
    }
    if (environment.shadeColorHex != defaults.shadeColorHex)
    {
        environmentJson["shadeColor"] = environment.shadeColorHex;
    }
    if (environment.shadeAmount != defaults.shadeAmount)
    {
        environmentJson["shadeAmount"] = environment.shadeAmount;
    }
    if (environment.sunEdgeColorHex != defaults.sunEdgeColorHex)
    {
        environmentJson["sunEdgeColor"] = environment.sunEdgeColorHex;
    }
    if (environment.sunEdgeWidth != defaults.sunEdgeWidth)
    {
        environmentJson["sunEdgeWidth"] = environment.sunEdgeWidth;
    }
    if (environment.hasCel)
    {
        environmentJson["cel"] = {{"edge", environment.celEdge},
                                  {"width", environment.celWidth},
                                  {"amount", environment.celAmount}};
        if (environment.celBands != 0.0f)
        {
            environmentJson["cel"]["bands"] = environment.celBands;
        }
        if (environment.celShine != 1.0f)
        {
            environmentJson["cel"]["shine"] = environment.celShine;
        }
        if (environment.celNearMetres != 0.0f)
        {
            environmentJson["cel"]["near"] = environment.celNearMetres;
        }
    }
    if (environment.hasLightRamp)
    {
        environmentJson["lightRamp"] = {{"shade", environment.lightRampShadeHex},
                                        {"turn", environment.lightRampTurnHex},
                                        {"lit", environment.lightRampLitHex},
                                        {"edge", environment.lightRampEdge},
                                        {"softness", environment.lightRampSoftness},
                                        {"amount", environment.lightRampAmount},
                                        {"highlight", environment.lightRampHighlight}};
        if (environment.lightRampGrain != defaults.lightRampGrain)
        {
            environmentJson["lightRamp"]["grain"] = environment.lightRampGrain;
        }
        if (environment.lightRampGrainPixels != defaults.lightRampGrainPixels)
        {
            environmentJson["lightRamp"]["grainPixels"] = environment.lightRampGrainPixels;
        }
    }
    if (environment.hasMeshPaint)
    {
        environmentJson["meshPaint"] = {{"strokes", environment.meshPaintStrokes},
                                        {"strokeMetres", environment.meshPaintStrokeMetres},
                                        {"edges", environment.meshPaintEdges},
                                        {"flatten", environment.meshPaintFlatten},
                                        {"reach", environment.meshPaintReach}};
    }
    if (environment.fillStrength != defaults.fillStrength)
    {
        environmentJson["fillStrength"] = environment.fillStrength;
    }
    if (environment.standingFill != defaults.standingFill)
    {
        environmentJson["standingFill"] = environment.standingFill;
    }
    if (environment.standingShadeColorHex != defaults.standingShadeColorHex)
    {
        environmentJson["standingShadeColor"] = environment.standingShadeColorHex;
    }
    if (environment.standingShadeAmount != defaults.standingShadeAmount)
    {
        environmentJson["standingShadeAmount"] = environment.standingShadeAmount;
    }
    if (environment.standingBounce != defaults.standingBounce)
    {
        environmentJson["standingBounce"] = environment.standingBounce;
    }
    if (environment.standingBounceColorHex != defaults.standingBounceColorHex)
    {
        environmentJson["standingBounceColor"] = environment.standingBounceColorHex;
    }
    if (environment.standingBounceSides != defaults.standingBounceSides)
    {
        environmentJson["standingBounceSides"] = environment.standingBounceSides;
    }
    if (environment.standingBounceRise != defaults.standingBounceRise)
    {
        environmentJson["standingBounceRise"] = environment.standingBounceRise;
    }
    if (environment.hasRim)
    {
        environmentJson["rim"] = {{"color", environment.rimColorHex},
                                  {"strength", environment.rimStrength},
                                  {"power", environment.rimPower}};
    }
    if (environment.hasWeathering)
    {
        environmentJson["weathering"] = {{"color", environment.weatheringColorHex},
                                         {"amount", environment.weatheringAmount}};
    }
    if (environment.hasCoat)
    {
        environmentJson["coat"] = {{"amount", environment.coatAmount}, {"roughness", environment.coatRoughness}};
    }
    if (environment.hasAmbientOcclusion)
    {
        environmentJson["ambientOcclusion"] = {{"radius", environment.ambientOcclusionRadius},
                                               {"strength", environment.ambientOcclusionStrength},
                                               {"distance", environment.ambientOcclusionDistance}};
    }
    if (environment.hasShadowAngularDiameter)
    {
        environmentJson["shadowAngularDiameter"] = environment.shadowAngularDiameter;
    }
    if (environment.skyReflection != defaults.skyReflection)
    {
        environmentJson["skyReflection"] = environment.skyReflection;
    }
    if (environment.hasHaze)
    {
        environmentJson["haze"] = {{"color", environment.hazeColorHex},
                                   {"amount", environment.hazeAmount},
                                   {"start", environment.hazeStart},
                                   {"distance", environment.hazeDistance},
                                   {"degrees", environment.hazeDegrees}};
    }
    if (environment.hasDistanceTint)
    {
        environmentJson["distanceTint"] = {{"color", environment.distanceTintColorHex},
                                           {"amount", environment.distanceTintAmount},
                                           {"start", environment.distanceTintStart},
                                           {"distance", environment.distanceTintDistance}};
        // Written only when named, so a scene without it is written as it was.
        if (environment.distanceTintFlatten > 0.0f)
        {
            environmentJson["distanceTint"]["flatten"] = environment.distanceTintFlatten;
        }
    }
    if (environment.hasAir)
    {
        environmentJson["air"] = {{"density", environment.airDensity},
                                  {"heightMetres", environment.airHeightMetres},
                                  {"start", environment.airStart},
                                  {"amount", environment.airAmount},
                                  {"color", environment.airColorHex},
                                  {"sky", environment.airSky}};
    }
    if (environment.hasMist)
    {
        environmentJson["mist"] = {{"density", environment.mistDensity},
                                   {"heightMetres", environment.mistHeightMetres},
                                   {"start", environment.mistStart},
                                   {"end", environment.mistEnd},
                                   {"amount", environment.mistAmount},
                                   {"color", environment.mistColorHex},
                                   {"wisps", environment.mistWisps}};
    }
    if (environment.hasClouds)
    {
        ordered_json clouds = {{"cover", environment.cloudCover},
                               {"height", environment.cloudHeight},
                               {"size", environment.cloudSize},
                               {"softness", environment.cloudSoftness},
                               {"shadow", environment.cloudShadow}};
        // Drawn as a picture's (Sands E44), each written only when named, so
        // clouds from before are written as they were.
        if (environment.cloudDetail != defaults.cloudDetail)
        {
            clouds["detail"] = environment.cloudDetail;
        }
        if (!environment.cloudLitColorHex.empty())
        {
            clouds["litColor"] = environment.cloudLitColorHex;
        }
        if (!environment.cloudShadeColorHex.empty())
        {
            clouds["shadeColor"] = environment.cloudShadeColorHex;
        }
        if (environment.cloudOffsetX != 0.0f || environment.cloudOffsetZ != 0.0f)
        {
            clouds["offset"] = {environment.cloudOffsetX, environment.cloudOffsetZ};
        }
        // Drawn long (Sands E50), likewise only when named.
        if (environment.cloudStretch != defaults.cloudStretch)
        {
            clouds["stretch"] = environment.cloudStretch;
        }
        if (environment.cloudStretchAlongX != defaults.cloudStretchAlongX ||
            environment.cloudStretchAlongZ != defaults.cloudStretchAlongZ)
        {
            clouds["stretchAlong"] = {environment.cloudStretchAlongX, environment.cloudStretchAlongZ};
        }
        if (environment.cloudBend != defaults.cloudBend)
        {
            clouds["bend"] = environment.cloudBend;
        }
        if (environment.cloudThickness != defaults.cloudThickness)
        {
            clouds["thickness"] = environment.cloudThickness;
        }
        if (environment.cloudWisps != defaults.cloudWisps)
        {
            clouds["wisps"] = environment.cloudWisps;
        }
        // As a volume (Sands E51): its model and every one of its numbers,
        // and a layer's none of them but what was named.
        struct VolumeNumber
        {
            const char* name;
            float value;
            float fallback;
        };
        if (environment.hasCloudVolume)
        {
            clouds["model"] = "volumetric";
        }
        for (const VolumeNumber& number : {VolumeNumber{"top", environment.cloudTop, defaults.cloudTop},
                                           VolumeNumber{"contrast", environment.cloudContrast, defaults.cloudContrast},
                                           VolumeNumber{"weatherSize", environment.cloudWeatherSize,
                                                        defaults.cloudWeatherSize},
                                           VolumeNumber{"detailSize", environment.cloudDetailSize,
                                                        defaults.cloudDetailSize},
                                           VolumeNumber{"kind", environment.cloudKind, defaults.cloudKind},
                                           VolumeNumber{"density", environment.cloudDensity, defaults.cloudDensity},
                                           VolumeNumber{"erosion", environment.cloudErosion, defaults.cloudErosion},
                                           VolumeNumber{"cells", environment.cloudCells, defaults.cloudCells},
                                           VolumeNumber{"forward", environment.cloudForward, defaults.cloudForward},
                                           VolumeNumber{"ambient", environment.cloudAmbient, defaults.cloudAmbient}})
        {
            if (environment.hasCloudVolume || number.value != number.fallback)
            {
                clouds[number.name] = number.value;
            }
        }
        // Painted (E61c): written only when named, so a scene without it is
        // written as it was.
        if (environment.cloudPaint != defaults.cloudPaint)
        {
            clouds["paint"] = environment.cloudPaint;
            clouds["paintEdge"] = environment.cloudPaintEdge;
            clouds["paintSoftness"] = environment.cloudPaintSoftness;
        }
        if (environment.cloudStrokeStretch != defaults.cloudStrokeStretch)
        {
            clouds["strokeStretch"] = environment.cloudStrokeStretch;
        }
        if (environment.cloudPaintCrisp != defaults.cloudPaintCrisp)
        {
            clouds["paintCrisp"] = environment.cloudPaintCrisp;
        }
        if (environment.cloudHeaps != defaults.cloudHeaps)
        {
            clouds["heaps"] = environment.cloudHeaps;
        }
        if (environment.cloudHeapCover != defaults.cloudHeapCover)
        {
            clouds["heapCover"] = environment.cloudHeapCover;
        }
        if (environment.cloudHeapSize != defaults.cloudHeapSize)
        {
            clouds["heapSize"] = environment.cloudHeapSize;
        }
        environmentJson["clouds"] = std::move(clouds);
    }
    if (!environment.lights.empty())
    {
        json lights = json::array();
        for (const LocalLightSpec& light : environment.lights)
        {
            lights.push_back({{"position", {light.position.x, light.position.y, light.position.z}},
                              {"color", light.colorHex},
                              {"intensity", light.intensity},
                              {"range", light.range}});
        }
        environmentJson["lights"] = std::move(lights);
    }
    if (environment.hasWorldBend)
    {
        environmentJson["worldBend"] = {{"degrees", environment.worldBendDegrees}, {"metres", environment.worldBendMetres}};
    }
    if (environment.hasHeatShimmer)
    {
        ordered_json shimmer = {{"amount", environment.heatShimmerAmount},
                                {"start", environment.heatShimmerStart},
                                {"degrees", environment.heatShimmerDegrees}};
        if (environment.heatShimmerPhase != 0.0f)
        {
            shimmer["phase"] = environment.heatShimmerPhase;
        }
        environmentJson["heatShimmer"] = std::move(shimmer);
    }
    if (environment.hasMirage)
    {
        ordered_json mirage = {{"amount", environment.mirageAmount},
                               {"degrees", environment.mirageDegrees},
                               {"start", environment.mirageStart},
                               {"patchMetres", environment.miragePatchMetres}};
        if (environment.miragePhase != 0.0f)
        {
            mirage["phase"] = environment.miragePhase;
        }
        environmentJson["mirage"] = std::move(mirage);
    }
    if (environment.hasSunShafts)
    {
        environmentJson["sunShafts"] = {{"amount", environment.sunShaftsAmount},
                                        {"color", environment.sunShaftsColorHex},
                                        {"start", environment.sunShaftsStart},
                                        {"distance", environment.sunShaftsDistance}};
    }
    if (environment.lighting != defaults.lighting)
    {
        environmentJson["lighting"] = SceneLightingName(environment.lighting);
    }
    if (environment.hasPhysicalSky)
    {
        ordered_json sky = {{"model", "physical"}};
        if (environment.skyGroundAlbedo != defaults.skyGroundAlbedo)
        {
            sky["groundAlbedo"] = environment.skyGroundAlbedo;
        }
        if (environment.skyHaze != defaults.skyHaze)
        {
            sky["haze"] = environment.skyHaze;
        }
        if (environment.skyDistanceScale != defaults.skyDistanceScale)
        {
            sky["distanceScale"] = environment.skyDistanceScale;
        }
        if (environment.skyGrain != defaults.skyGrain)
        {
            sky["grain"] = environment.skyGrain;
        }
        if (environment.skyGrainPixels != defaults.skyGrainPixels)
        {
            sky["grainPixels"] = environment.skyGrainPixels;
        }
        if (environment.hasSkyHorizon)
        {
            sky["horizon"] = {{"color", environment.skyHorizonColorHex},
                              {"amount", environment.skyHorizonAmount},
                              {"degrees", environment.skyHorizonDegrees}};
        }
        if (environment.hasSkyPaint)
        {
            sky["paint"] = {{"zenith", environment.skyPaintZenithHex},
                            {"middle", environment.skyPaintMiddleHex},
                            {"middleDegrees", environment.skyPaintMiddleDegrees},
                            {"horizon", environment.skyPaintHorizonHex},
                            {"amount", environment.skyPaintAmount},
                            {"glow", environment.skyPaintGlow},
                            {"glowDegrees", environment.skyPaintGlowDegrees},
                            {"brightness", environment.skyPaintBrightness}};
        }
        if (environment.hasSkyStars)
        {
            sky["stars"] = {{"amount", environment.skyStarsAmount}, {"density", environment.skyStarsDensity}};
            if (environment.skyStarsSize != defaults.skyStarsSize)
            {
                sky["stars"]["size"] = environment.skyStarsSize;
            }
        }
        if (environment.hasSkyMilkyWay)
        {
            sky["milkyWay"] = {{"amount", environment.skyMilkyWayAmount},
                               {"color", environment.skyMilkyWayColorHex},
                               {"heart", environment.skyMilkyWayHeartHex},
                               {"degrees", environment.skyMilkyWayDegrees},
                               {"height", environment.skyMilkyWayHeight},
                               {"toward", environment.skyMilkyWayToward}};
        }
        if (environment.hasSkyMoon)
        {
            sky["moon"] = {{"amount", environment.skyMoonAmount},
                           {"hour", environment.skyMoonHour},
                           {"dayOfYear", environment.skyMoonDayOfYear},
                           {"degrees", environment.skyMoonDegrees},
                           {"color", environment.skyMoonColorHex},
                           {"shade", environment.skyMoonShadeHex},
                           {"brightness", environment.skyMoonBrightness},
                           {"glow", environment.skyMoonGlow},
                           {"glowDegrees", environment.skyMoonGlowDegrees}};
        }
        environmentJson["sky"] = std::move(sky);
    }
    if (environment.sunIlluminance != defaults.sunIlluminance)
    {
        environmentJson["sunIlluminance"] = environment.sunIlluminance;
    }
    if (environment.sunAngularDiameter != defaults.sunAngularDiameter)
    {
        environmentJson["sunAngularDiameter"] = environment.sunAngularDiameter;
    }
    if (environment.sunDiskBrightness != defaults.sunDiskBrightness)
    {
        environmentJson["sunDiskBrightness"] = environment.sunDiskBrightness;
    }
    ordered_json camera = ordered_json::object();
    if (environment.cameraAutoExposure)
    {
        camera["ev100"] = "auto";
    }
    else if (environment.cameraEv100 != defaults.cameraEv100)
    {
        camera["ev100"] = environment.cameraEv100;
    }
    if (environment.cameraExposureCompensation != defaults.cameraExposureCompensation)
    {
        camera["exposureCompensation"] = environment.cameraExposureCompensation;
    }
    if (environment.cameraEv100Min != defaults.cameraEv100Min)
    {
        camera["ev100Min"] = environment.cameraEv100Min;
    }
    if (!environment.cameraToneMapping.empty())
    {
        camera["toneMapping"] = environment.cameraToneMapping;
    }
    if (environment.cameraKeepColor != defaults.cameraKeepColor)
    {
        camera["keepColor"] = environment.cameraKeepColor;
    }
    if (environment.cameraBloom != defaults.cameraBloom)
    {
        camera["bloom"] = environment.cameraBloom;
    }
    if (environment.cameraLampBloom != defaults.cameraLampBloom)
    {
        camera["lampBloom"] = environment.cameraLampBloom;
    }
    if (environment.cameraGrain != defaults.cameraGrain)
    {
        camera["grain"] = environment.cameraGrain;
    }
    if (environment.cameraGrainSize != defaults.cameraGrainSize)
    {
        camera["grainSize"] = environment.cameraGrainSize;
    }
    if (environment.cameraInk != defaults.cameraInk)
    {
        camera["ink"] = environment.cameraInk;
    }
    if (environment.cameraInkPixels != defaults.cameraInkPixels)
    {
        camera["inkPixels"] = environment.cameraInkPixels;
    }
    if (environment.cameraInkReach != defaults.cameraInkReach)
    {
        camera["inkReach"] = environment.cameraInkReach;
    }
    if (environment.cameraInkCrease != defaults.cameraInkCrease)
    {
        camera["inkCrease"] = environment.cameraInkCrease;
    }
    if (environment.cameraFrameInterpolation)
    {
        camera["frameInterpolation"] = true;
    }
    ordered_json look = ordered_json::object();
    if (environment.cameraLookContrast != defaults.cameraLookContrast)
    {
        look["contrast"] = environment.cameraLookContrast;
    }
    if (environment.cameraLookSaturation != defaults.cameraLookSaturation)
    {
        look["saturation"] = environment.cameraLookSaturation;
    }
    if (environment.cameraLookShadowsHex != defaults.cameraLookShadowsHex)
    {
        look["shadows"] = environment.cameraLookShadowsHex;
    }
    if (environment.cameraLookShadowsAmount != defaults.cameraLookShadowsAmount)
    {
        look["shadowsAmount"] = environment.cameraLookShadowsAmount;
    }
    if (environment.cameraLookHighlightsHex != defaults.cameraLookHighlightsHex)
    {
        look["highlights"] = environment.cameraLookHighlightsHex;
    }
    if (environment.cameraLookHighlightsAmount != defaults.cameraLookHighlightsAmount)
    {
        look["highlightsAmount"] = environment.cameraLookHighlightsAmount;
    }
    if (!look.empty())
    {
        camera["look"] = std::move(look);
    }
    if (!camera.empty())
    {
        environmentJson["camera"] = std::move(camera);
    }
    if (!environmentJson.empty())
    {
        root["environment"] = std::move(environmentJson);
    }
    // Text that is not UTF-8 — a label's half a character, left by an editor
    // that edits bytes — is written as U+FFFD rather than refused: refusing
    // throws, and a scene that cannot be written is lost with the file it
    // was about to replace. Valid text is written exactly as before.
    return root.dump(2, ' ', false, ordered_json::error_handler_t::replace);
}
