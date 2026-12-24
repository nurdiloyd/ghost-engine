#pragma once
#include "Contexts/Game/HeightfieldGlsl.h"

#include <glad/glad.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// THE GROUND DRAWN BY A PROGRAM OF ITS OWN. Everything lit is drawn by one
// object program, whose switches are uniforms, and a pixel pays for a part of
// it that is switched off as well: the parts share one set of registers, and
// the more of them the program holds the fewer pixels a GPU has under way at
// once. The ground fills most of a picture, and it pays the most: at
// 1920x1080 on an RTX 5080 Sands' ground was 6.6 ms by the object program and
// 2.9 ms by the same source with what its scene leaves out compiled out
// (2026-12-23), where switching the same parts off by their uniforms saved
// next to nothing.
//
// So the ground is drawn by a variant of the object program: its own source,
// with the uniforms that say what is on (GroundProgram.cpp's kSwitches) made
// constants of the values they have, a switch's whatever it is and an
// amount's only where it is none. What is on keeps its uniforms, so a look is
// tuned as before and a variant serves every value of it. The values are
// read off what the frame gave the object program (GLStateShadow's
// WatchUniforms) and every other uniform is handed on from there, so the two
// programs cannot be told different things: the picture is the same, whichever
// draws it.
//
// A variant is compiled on a thread (GLProgram::BeginCompileAhead) once its
// switches have held for a while, and until it is in the object program draws
// the ground. What changes as a game is played (the night, the rain, sand
// that runs, an outline) is no switch here, so a game keeps to a variant or
// two and none is compiled in the middle of it.
//
// MAIN THREAD ONLY.
class GroundProgram
{
public:
    // Every variant's (GLProgram's debugLabel).
    static constexpr const char* Label = "SceneRenderer/ground";

    // The object program, just linked and given no uniform yet, and the
    // stages it was linked from. Called again for another one.
    void Initialize(GLuint objectProgram, const std::string& vertexShader, const std::string& fragmentShader);

    // With the object program in use and given all a ground's draw needs:
    // puts that ground's own program in use, given the same, and answers its
    // heightfield's locations. Null, and the object program left in use,
    // while there is none. The caller puts the object program back.
    // `hasFineWindow` is whether the heightfield keeps one (Heightfield's
    // HasFine): it is drawn wherever a game has written near the camera and
    // left out elsewhere, so such a ground's program holds it either way.
    const HeightfieldGlsl::Locations* Use(bool hasFineWindow);

    void Release();

    // For get_state: the variants linked.
    int VariantCount() const;

private:
    // A uniform of the object program and the variant's of the same name.
    struct SharedUniform
    {
        GLint objectLocation = -1;
        GLint location = -1;
        std::vector<std::uint32_t> given;
    };

    struct Variant
    {
        std::string key;
        // 0 where the driver refused it: the object program draws for good.
        GLuint program = 0;
        HeightfieldGlsl::Locations locations;
        std::vector<SharedUniform> uniforms;
        std::chrono::steady_clock::time_point lastUsed;
    };

    // Switches asked for that no variant has yet.
    struct Wanted
    {
        std::string key;
        std::chrono::steady_clock::time_point since;
        std::chrono::steady_clock::time_point lastAsked;
        bool hasHeld = false;
    };

    // A listed uniform as the object program declares it.
    struct SwitchUniform
    {
        std::string name;
        std::string type;
        GLint location = -1;
        int gate = 0;
    };

    bool IsConstantNow(const SwitchUniform& listed) const;
    std::string KeyNow() const;
    std::string Changed(const std::string& key, const std::string& otherKey) const;
    std::string Folded(const std::string& source) const;
    bool IsWanted(const std::string& key, std::chrono::steady_clock::time_point now);
    void Link(const std::string& key, const std::string& vertexShader, const std::string& fragmentShader);
    void Give(Variant& variant);

    GLuint objectProgram = 0;
    std::string objectVertexShader;
    std::string objectFragmentShader;
    std::vector<SwitchUniform> switches;
    // The ground's being drawn now (Use).
    bool isFineKept = false;
    std::vector<Variant> variants;
    std::vector<Wanted> wanted;
    // The one being compiled, none while its key is empty.
    std::string compilingKey;
    std::string compilingVertexShader;
    std::string compilingFragmentShader;
};
