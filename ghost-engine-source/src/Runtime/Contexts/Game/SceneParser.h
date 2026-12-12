#pragma once
#include <string>
#include <vector>
#include "Contexts/Game/SceneSpec.h"

// Reads and writes a project's scene.json: the components shape
// (components.md) and the scene format's version. Pure data work, safe on any
// thread — no entt/GL involvement.
namespace SceneParser
{
    // Parses a scene file's JSON (a project's scene.json) into one EntitySpec
    // per entity, missing fields taking Components.h defaults. False — leaving
    // `out` untouched — when it is not valid JSON with an "entities" array. An
    // object with no "components" array has only a Transform, and is reported
    // as a problem. An environment "lighting" that is neither "raster" nor
    // "pathTraced" is reported as a problem and read as raster.
    bool TryParseJson(const std::string& jsonText, SceneSpec& out,
                      std::vector<std::string>* outProblems = nullptr);

    // TryParseJson for objects that join a scene already loaded — one made,
    // one put back by an undo — in a scene file's shape: a parent named need
    // not be among them, since it is the loaded scene's to have
    // (scene-objects.md M1), so only an object naming itself is cut from it.
    bool TryParseObjects(const std::string& jsonText, SceneSpec& out,
                         std::vector<std::string>* outProblems = nullptr);

    // Serializes a SceneSpec to canonical scene JSON using the SAME field names
    // TryParseJson reads ("mesh"/"color"/"shape", not the member names), so
    // TryParseJson(SerializeSpec(spec)) reproduces `spec`. Always the components
    // shape, the Transform first, and only the components an object has. The
    // "environment" block carries only the fields
    // that differ from EnvironmentSpec's defaults, and is left out when none do.
    std::string SerializeSpec(const SceneSpec& spec);

    // What a new project's scene.json holds: nothing but a "Main Camera",
    // standing where DefaultCamera.h puts it, so the first thing made in it is
    // in the picture.
    SceneSpec NewScene();
}
