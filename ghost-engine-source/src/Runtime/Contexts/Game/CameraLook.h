#pragma once

#include <glm/glm.hpp>

struct EnvironmentSpec;

// The camera's look (Sands E27) as the programs that write the scene's colour
// take it — the object program, the physical sky's and the tracer's composite,
// through ToneCurveGlsl's WithLook, on the sRGB-encoded colour last — made
// from a scene's "camera": {"look"} once a frame. A look that is off, every
// scene's that names none, leaves the picture exactly as it was.
struct CameraLook
{
    bool isOn = false;
    // The S-curve's power about the middle of the screen's range (1: none).
    float contrast = 1.0f;
    // About each pixel's luminance (1: none, 0: grey).
    float saturation = 1.0f;
    // Each tint as the shader multiplies by it at black (shadows) or at white
    // (highlights), less one: its amount times the colour over its own
    // luminance, less one. Zero is no tint.
    glm::vec3 shadows = glm::vec3(0.0f);
    glm::vec3 highlights = glm::vec3(0.0f);
};

namespace CameraLooks
{
    // The scene's look, each number held to what the shader can take.
    CameraLook From(const EnvironmentSpec& environment);

    // An sRGB-encoded colour as the screen shows it after the look, taken
    // back to what it was before it: the tracer's background, which its
    // composite then shows through the look again (PathTracer.cpp,
    // BackgroundLight). The look off, unchanged.
    glm::vec3 Undo(const glm::vec3& encoded, const CameraLook& look);

    // Where a program keeps the look's uniforms (-1 where it has none), found
    // once it is linked, and the look handed to it while it is in use.
    struct Locations
    {
        int isOn = -1;
        int contrast = -1;
        int saturation = -1;
        int shadows = -1;
        int highlights = -1;
    };
    Locations Find(unsigned int program);
    void Upload(const Locations& locations, const CameraLook& look);
}
