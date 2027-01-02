#include "Contexts/Game/GroundProgram.h"
#include "Contexts/Game/PictureCompleteness.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"
#include "Infrastructure/GLStateShadow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
    // The gate of a uniform that is a switch: a constant whatever its value.
    constexpr int kAlways = -1;
    // Of a heightfield's fine window's: a constant where it keeps none.
    constexpr int kWithoutFine = -2;

    // What the object program's uniforms leave out of the ground. A gate of
    // 0 to 3 is the part of the uniform that says there is none at 0 or
    // under, and only then is it a constant. A new part of the ground's
    // shader is listed here by the uniform that turns it off, or every ground
    // without it pays for it.
    //
    // Left out on purpose, since they change as a game is played and each
    // change would ask for another variant, which holds a frame for a quarter
    // of a second the first time a machine compiles it: what goes by the hour
    // (the shade's hues, the sun's edge, the night's share, a morning's low
    // mist), how wet the layer is, where it flows, the lamps, the lines (and
    // their look, given only once a game draws some) and the outline, the
    // dust's and the terrain's shadows, the sky cube. The log names the switches a second
    // variant was made for.
    struct Switch
    {
        const char* name;
        int gate;
    };

    const Switch kSwitches[] = {
        // Which draw it is: a heightfield, alone and opaque, and its material.
        {"u_heightfield", kAlways},
        {"u_instanced", kAlways},
        {"u_jointTinted", kAlways},
        {"u_frontFacesOnly", kAlways},
        {"u_doubleSided", kAlways},
        {"u_groundRoadMesh", kAlways},
        {"u_hasTexture", kAlways},
        {"u_opaqueTexture", kAlways},
        {"u_stochastic", kAlways},
        {"u_hasNormalMap", kAlways},
        {"u_hasMetallicRoughnessMap", kAlways},
        {"u_hasEmissiveMap", kAlways},
        {"u_hasOcclusionMap", kAlways},
        {"u_decals", kAlways},
        {"u_ownCoat", kAlways},
        {"u_detailKind", kAlways},
        {"u_metallic", 0},
        {"u_transmission", 0},
        {"u_shine", 0},
        {"u_behindBlur", 0},
        {"u_alphaCutoff", 0},
        {"u_softLight", 0},
        // The scene's light.
        {"u_hasBounce", kAlways},
        {"u_hasCel", kAlways},
        {"u_celBands", kAlways},
        {"u_celNear", 0},
        {"u_hasLightRamp", kAlways},
        {"u_lightRampGrain", 0},
        {"u_hasMeshPaint", kAlways},
        {"u_hasRim", kAlways},
        {"u_weathering", 0},
        {"u_skyReflection", 0},
        {"u_cubeFill", kAlways},
        {"u_alphaIsFillShare", kAlways},
        {"u_materialView", kAlways},
        {"u_hasAerialPerspective", kAlways},
        {"u_hasHaze", kAlways},
        {"u_hasAir", kAlways},
        {"u_hasDistanceTint", kAlways},
        {"u_distanceTintFlatten", 0},
        {"u_hasClouds", kAlways},
        {"u_cloudVolume", kAlways},
        // The heightfield.
        {"u_heightfieldDetail", kAlways},
        {"u_heightfieldCubic", kAlways},
        {"u_heightfieldPixelNormals", kAlways},
        {"u_heightfieldSharpNormals", kAlways},
        {"u_heightfieldSpread", kAlways},
        {"u_heightfieldFine", kWithoutFine},
        {"u_heightfieldFineMarch", kWithoutFine},
        {"u_heightfieldFineBankLight", kWithoutFine},
        {"u_heightfieldRiseShape", 1},
        {"u_heightfieldBeyondBendCount", kAlways},
        // The layer on it.
        {"u_hasGroundLayer", kAlways},
        {"u_groundLayerCoversSides", kAlways},
        {"u_groundLayerOnLevelGround", kAlways},
        {"u_groundLayerLip", kAlways},
        {"u_groundLayerLipMetres", 0},
        {"u_groundLayerLipShadow", 0},
        {"u_groundLayerHasMarks", kAlways},
        {"u_groundLayerHasPressedMarks", kAlways},
        {"u_groundLayerHasFreshMarks", kAlways},
        {"u_groundLayerMarkRelief", 0},
        {"u_groundLayerDeep", 0},
        {"u_groundLayerDeeper", 0},
        {"u_groundLayerStrata", 0},
        {"u_groundLayerRippleHeight", 0},
        {"u_groundLayerRippleVariety", 0},
        {"u_groundLayerRippleCellMetres", 0},
        {"u_groundLayerRippleCrispness", 0},
        {"u_groundLayerLargeRippleHeight", 0},
        {"u_groundLayerLargeRippleFar", 0},
        {"u_groundLayerScarpMetres", 0},
        {"u_groundLayerScarpHeight", 0},
        {"u_groundLayerScarpRippleHeight", 0},
        {"u_groundLayerGrain", 0},
        {"u_groundLayerGrainRelief", 0},
        {"u_groundLayerSpeckle", 0},
        {"u_groundLayerSpeckleReach", 0},
        {"u_groundLayerWorldGrainMetres", 0},
        {"u_groundLayerStoneSpacing", 0},
        {"u_groundLayerPebbleSpacing", 0},
        {"u_groundLayerCrumbMetres", 0},
        {"u_groundLayerCrumbAmount", 0},
        {"u_groundLayerCrumbReach", 0},
        {"u_groundLayerPatchAmount", 0},
        {"u_groundLayerStreakAmount", 0},
        {"u_groundLayerBrushAmount", 0},
        {"u_groundLayerContourAmount", 0},
        {"u_groundLayerFloorAmount", 0},
        {"u_groundLayerCrestAmount", 0},
        {"u_groundLayerFootAmount", 0},
        {"u_groundLayerShadowEdgeAmount", 0},
        {"u_groundLayerDiffuseRoughness", 0},
        {"u_groundLayerSheen", 0},
        {"u_groundLayerGlitter", 0},
        {"u_groundLayerGlow", 0},
        {"u_groundLayerGlowRipples", 0},
        {"u_groundLayerShadeSky", 0},
        {"u_groundLayerShadeRipples", 0},
        // Its bare floor.
        {"u_groundLayerFloorRelief", 0},
        {"u_groundLayerFloorStones", 0},
        {"u_groundLayerFloorPatches", 1},
        {"u_groundLayerFloorLeft", 0},
        {"u_groundLayerFloorPolish", 0},
        {"u_floorHeldToPixel", kAlways},
        // The road on the ground.
        {"u_groundRoadShown", kAlways},
        {"u_groundRoadFarDust", 0},
    };

    // How long switches hold before a second variant is made for them: one
    // that is turned on and off, or a slider drawn through none, makes none.
    // The first is made from the second frame they hold on, so it is in as a
    // game opens.
    constexpr double kHeldSeconds = 1.0;
    // Asked for again after longer than this, switches begin to hold anew.
    constexpr double kAskedWithinSeconds = 0.5;
    // The variants kept, the one longest unused making room for another.
    constexpr size_t kMostVariants = 4;

    double SecondsBetween(std::chrono::steady_clock::time_point from, std::chrono::steady_clock::time_point to)
    {
        return std::chrono::duration<double>(to - from).count();
    }

    // The parts of a type a switch may have, 0 for any other.
    int ComponentsOf(const std::string& type)
    {
        if (type == "int" || type == "float")
        {
            return 1;
        }
        if (type == "vec2")
        {
            return 2;
        }
        if (type == "vec3")
        {
            return 3;
        }
        return (type == "vec4") ? 4 : 0;
    }

    // A line that declares one uniform and nothing else, as every one of the
    // object program's does: "uniform vec3 u_ambient;". No array.
    bool ReadDeclaration(const std::string& source, size_t start, size_t end, std::string& outType, std::string& outName)
    {
        static const std::string kUniform = "uniform ";
        if (source.compare(start, kUniform.size(), kUniform) != 0)
        {
            return false;
        }
        const size_t typeStart = start + kUniform.size();
        const size_t space = source.find(' ', typeStart);
        const size_t semicolon = source.find(';', typeStart);
        if (space == std::string::npos || semicolon == std::string::npos || space > semicolon || semicolon >= end)
        {
            return false;
        }
        outType = source.substr(typeStart, space - typeStart);
        outName = source.substr(space + 1, semicolon - space - 1);
        return outName.find_first_of(" ,[=") == std::string::npos;
    }

    float AsFloat(std::uint32_t word)
    {
        float value = 0.0f;
        std::memcpy(&value, &word, sizeof(value));
        return value;
    }

    std::int32_t AsInteger(std::uint32_t word)
    {
        std::int32_t value = 0;
        std::memcpy(&value, &word, sizeof(value));
        return value;
    }

    // Whether a switch's value is made a constant: known, of the type
    // declared, a number GLSL can be given, and for an amount, none of it.
    bool IsConstant(const GLStateShadow::UniformValue* value, const std::string& type, int gate)
    {
        const int components = ComponentsOf(type);
        if (value == nullptr || value->components != components || value->count != 1)
        {
            return false;
        }
        if (type == "int")
        {
            return value->type == GLStateShadow::UniformValue::Type::Integer &&
                   (gate < 0 || AsInteger(value->words[0]) <= 0);
        }
        if (value->type != GLStateShadow::UniformValue::Type::Float)
        {
            return false;
        }
        for (std::uint32_t word : value->words)
        {
            if (!std::isfinite(AsFloat(word)))
            {
                return false;
            }
        }
        return gate < 0 || AsFloat(value->words[static_cast<size_t>(gate)]) <= 0.0f;
    }

    // "vec2(0, 9)": nine digits, which give a float back exactly.
    std::string ConstantOf(const GLStateShadow::UniformValue& value, const std::string& type)
    {
        std::string text = type + "(";
        for (size_t index = 0; index < value.words.size(); ++index)
        {
            char number[32] = {};
            if (type == "int")
            {
                std::snprintf(number, sizeof(number), "%d", AsInteger(value.words[index]));
            }
            else
            {
                std::snprintf(number, sizeof(number), "%.9g", static_cast<double>(AsFloat(value.words[index])));
            }
            text += (index > 0) ? ", " : "";
            text += number;
        }
        return text + ")";
    }

    // The program in use given a value another was.
    void GiveUniform(GLint location, const GLStateShadow::UniformValue& value)
    {
        using Type = GLStateShadow::UniformValue::Type;
        const GLfloat* floats = reinterpret_cast<const GLfloat*>(value.words.data());
        const GLint* integers = reinterpret_cast<const GLint*>(value.words.data());
        const GLuint* unsignedIntegers = reinterpret_cast<const GLuint*>(value.words.data());
        const GLsizei count = static_cast<GLsizei>(value.count);
        if (value.type == Type::Matrix)
        {
            if (value.components == 4)
            {
                glUniformMatrix2fv(location, count, GL_FALSE, floats);
            }
            else if (value.components == 9)
            {
                glUniformMatrix3fv(location, count, GL_FALSE, floats);
            }
            else
            {
                glUniformMatrix4fv(location, count, GL_FALSE, floats);
            }
            return;
        }
        if (value.type == Type::Float)
        {
            switch (value.components)
            {
                case 1:
                    glUniform1fv(location, count, floats);
                    break;
                case 2:
                    glUniform2fv(location, count, floats);
                    break;
                case 3:
                    glUniform3fv(location, count, floats);
                    break;
                default:
                    glUniform4fv(location, count, floats);
                    break;
            }
            return;
        }
        if (value.type == Type::UnsignedInteger)
        {
            if (value.components == 1)
            {
                glUniform1uiv(location, count, unsignedIntegers);
            }
            else
            {
                glUniform4uiv(location, count, unsignedIntegers);
            }
            return;
        }
        switch (value.components)
        {
            case 1:
                glUniform1iv(location, count, integers);
                break;
            case 2:
                glUniform2iv(location, count, integers);
                break;
            case 3:
                glUniform3iv(location, count, integers);
                break;
            default:
                glUniform4iv(location, count, integers);
                break;
        }
    }
}

void GroundProgram::Initialize(GLuint linkedProgram, const std::string& vertexShader, const std::string& fragmentShader)
{
    Release();
    if (!GLStateShadow::WatchUniforms(linkedProgram))
    {
        return;
    }
    objectProgram = linkedProgram;
    objectVertexShader = vertexShader;
    objectFragmentShader = fragmentShader;

    std::unordered_map<std::string, std::string> declared;
    for (const std::string* source : {&objectVertexShader, &objectFragmentShader})
    {
        for (size_t start = 0; start < source->size();)
        {
            size_t end = source->find('\n', start);
            end = (end == std::string::npos) ? source->size() : end;
            std::string type;
            std::string name;
            if (ReadDeclaration(*source, start, end, type, name))
            {
                declared.emplace(name, type);
            }
            start = end + 1;
        }
    }
    for (const Switch& listed : kSwitches)
    {
        auto found = declared.find(listed.name);
        if (found == declared.end() || ComponentsOf(found->second) <= listed.gate)
        {
            // A shader's uniform renamed or gone: its part would be compiled
            // into every ground again, and nothing else would say so.
            LogService::Error(std::string("[GroundProgram] The object program declares no switch ") + listed.name +
                              " as GroundProgram.cpp lists it.");
            continue;
        }
        switches.push_back(
            {listed.name, found->second, glGetUniformLocation(objectProgram, listed.name), listed.gate});
    }
}

const HeightfieldGlsl::Locations* GroundProgram::Use(bool hasFineWindow)
{
    if (objectProgram == 0)
    {
        return nullptr;
    }
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if (!compilingKey.empty() && !GLProgram::IsCompilingAhead())
    {
        Link(compilingKey, compilingVertexShader, compilingFragmentShader);
        compilingKey.clear();
        compilingVertexShader.clear();
        compilingFragmentShader.clear();
        glUseProgram(objectProgram);
    }

    isFineKept = hasFineWindow;
    const std::string key = KeyNow();
    for (Variant& variant : variants)
    {
        if (variant.key != key)
        {
            continue;
        }
        variant.lastUsed = now;
        if (variant.program == 0)
        {
            return nullptr;
        }
        glUseProgram(variant.program);
        Give(variant);
        return &variant.locations;
    }

    if (!compilingKey.empty() || !IsWanted(key, now))
    {
        return nullptr;
    }
    std::string vertexShader = Folded(objectVertexShader);
    std::string fragmentShader = Folded(objectFragmentShader);
    if (!GLProgram::CanCompileAhead())
    {
        // No second context on this machine: it holds this frame, as every
        // program does there where it is linked.
        Link(key, vertexShader, fragmentShader);
        glUseProgram(objectProgram);
        return nullptr;
    }
    if (GLProgram::BeginCompileAhead(vertexShader.c_str(), fragmentShader.c_str(), Label))
    {
        compilingKey = key;
        compilingVertexShader = std::move(vertexShader);
        compilingFragmentShader = std::move(fragmentShader);
    }
    return nullptr;
}

void GroundProgram::Release()
{
    for (const Variant& variant : variants)
    {
        GLProgram::ReleaseProgram(variant.program);
    }
    variants.clear();
    wanted.clear();
    switches.clear();
    compilingKey.clear();
    compilingVertexShader.clear();
    compilingFragmentShader.clear();
    objectVertexShader.clear();
    objectFragmentShader.clear();
    objectProgram = 0;
}

int GroundProgram::VariantCount() const
{
    return static_cast<int>(std::count_if(variants.begin(), variants.end(),
                                          [](const Variant& variant)
                                          {
                                              return variant.program != 0;
                                          }));
}

bool GroundProgram::IsConstantNow(const SwitchUniform& listed) const
{
    if (listed.gate == kWithoutFine && isFineKept)
    {
        return false;
    }
    return IsConstant(GLStateShadow::WatchedUniform(objectProgram, listed.location), listed.type, listed.gate);
}

// Which switches are constants, and of what value.
std::string GroundProgram::KeyNow() const
{
    std::string key;
    key.reserve(switches.size() * 5);
    for (const SwitchUniform& listed : switches)
    {
        const bool isConstant = IsConstantNow(listed);
        key += isConstant ? '1' : '0';
        if (isConstant)
        {
            const GLStateShadow::UniformValue* value = GLStateShadow::WatchedUniform(objectProgram, listed.location);
            key.append(reinterpret_cast<const char*>(value->words.data()), value->words.size() * sizeof(std::uint32_t));
        }
    }
    return key;
}

// The switches two keys differ by, for the log: what asks for another variant.
std::string GroundProgram::Changed(const std::string& key, const std::string& otherKey) const
{
    std::string names;
    size_t place = 0;
    size_t otherPlace = 0;
    for (const SwitchUniform& listed : switches)
    {
        const size_t bytes = static_cast<size_t>(ComponentsOf(listed.type)) * sizeof(std::uint32_t);
        const size_t length = 1 + ((key[place] == '1') ? bytes : 0);
        const size_t otherLength = 1 + ((otherKey[otherPlace] == '1') ? bytes : 0);
        if (key.compare(place, length, otherKey, otherPlace, otherLength) != 0)
        {
            names += (names.empty() ? "" : ", ") + listed.name;
        }
        place += length;
        otherPlace += otherLength;
    }
    return names;
}

// A stage of the object program with its constant switches declared so.
std::string GroundProgram::Folded(const std::string& source) const
{
    std::unordered_map<std::string, std::string> constants;
    for (const SwitchUniform& listed : switches)
    {
        if (IsConstantNow(listed))
        {
            constants[listed.name] =
                ConstantOf(*GLStateShadow::WatchedUniform(objectProgram, listed.location), listed.type);
        }
    }

    std::string folded;
    folded.reserve(source.size() + 4096);
    for (size_t start = 0; start < source.size();)
    {
        size_t end = source.find('\n', start);
        end = (end == std::string::npos) ? source.size() : end;
        std::string type;
        std::string name;
        if (ReadDeclaration(source, start, end, type, name))
        {
            auto constant = constants.find(name);
            if (constant != constants.end())
            {
                folded += "const " + type + " " + name + " = " + constant->second + ";\n";
                start = end + 1;
                continue;
            }
        }
        folded.append(source, start, end - start);
        folded += '\n';
        start = end + 1;
    }
    return folded;
}

// Whether switches no variant has are to be given one now: they have held,
// in pictures drawn whole. While a ground's images are read it is drawn
// without them, by switches it will not have again.
bool GroundProgram::IsWanted(const std::string& key, std::chrono::steady_clock::time_point now)
{
    wanted.erase(std::remove_if(wanted.begin(), wanted.end(),
                                [now](const Wanted& asked)
                                {
                                    return SecondsBetween(asked.lastAsked, now) > kAskedWithinSeconds;
                                }),
                 wanted.end());
    auto asked = std::find_if(wanted.begin(), wanted.end(),
                              [&key](const Wanted& candidate)
                              {
                                  return candidate.key == key;
                              });
    if (asked == wanted.end())
    {
        Wanted first;
        first.key = key;
        first.since = now;
        first.lastAsked = now;
        wanted.push_back(first);
        return false;
    }
    asked->lastAsked = now;
    if (!PictureCompleteness::WasLastFrameWhole())
    {
        asked->since = now;
        return false;
    }
    if (!variants.empty() && SecondsBetween(asked->since, now) < kHeldSeconds)
    {
        return false;
    }
    return true;
}

void GroundProgram::Link(const std::string& key, const std::string& vertexShader, const std::string& fragmentShader)
{
    if (variants.size() >= kMostVariants)
    {
        auto oldest = std::min_element(variants.begin(), variants.end(),
                                       [](const Variant& first, const Variant& second)
                                       {
                                           return first.lastUsed < second.lastUsed;
                                       });
        GLProgram::ReleaseProgram(oldest->program);
        variants.erase(oldest);
    }
    const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
    Variant variant;
    variant.key = key;
    variant.lastUsed = std::chrono::steady_clock::now();
    variant.program = GLProgram::LinkProgram(vertexShader.c_str(), fragmentShader.c_str(), Label);
    GLint isLinked = 0;
    glGetProgramiv(variant.program, GL_LINK_STATUS, &isLinked);
    if (isLinked == 0)
    {
        // GLProgram has logged the driver's reasons.
        LogService::Error("[GroundProgram] The object program draws the ground: its own did not link.");
        GLProgram::ReleaseProgram(variant.program);
        variant.program = 0;
        variants.push_back(std::move(variant));
        return;
    }

    variant.locations.Find(variant.program);
    GLint uniformCount = 0;
    glGetProgramiv(variant.program, GL_ACTIVE_UNIFORMS, &uniformCount);
    for (GLint index = 0; index < uniformCount; ++index)
    {
        // An array is given whole from its first element, "u_name[0]", whose
        // location is the name's.
        GLchar name[128] = {};
        GLint size = 0;
        GLenum type = 0;
        glGetActiveUniform(variant.program, static_cast<GLuint>(index), static_cast<GLsizei>(sizeof(name)), nullptr,
                           &size, &type, name);
        SharedUniform shared;
        shared.objectLocation = glGetUniformLocation(objectProgram, name);
        shared.location = glGetUniformLocation(variant.program, name);
        if (shared.objectLocation >= 0 && shared.location >= 0)
        {
            variant.uniforms.push_back(shared);
        }
    }
    LogService::Log("[GroundProgram] The ground has a program of its own: " + std::to_string(uniformCount) +
                    " uniforms, linked in " +
                    std::to_string(static_cast<int>(1000.0 * SecondsBetween(begun, std::chrono::steady_clock::now()))) +
                    " ms" +
                    (variants.empty() ? std::string()
                                      : ", another than the last by " + Changed(key, variants.back().key)) +
                    ".");
    variants.push_back(std::move(variant));
}

// What the object program was given, to the variant in use, where it differs
// from what the variant was given last.
void GroundProgram::Give(Variant& variant)
{
    for (SharedUniform& shared : variant.uniforms)
    {
        const GLStateShadow::UniformValue* value = GLStateShadow::WatchedUniform(objectProgram, shared.objectLocation);
        if (value == nullptr || value->words == shared.given)
        {
            continue;
        }
        GiveUniform(shared.location, *value);
        shared.given = value->words;
    }
}
