#pragma once

// The GLSL the scene's colour goes out through, shared by every program that
// writes it into GameHost's target: the object shader (SceneRenderer) and the
// path tracer's composite (PathTracer), so a traced picture is encoded and
// rolled off by the very curves a raster one is (path-tracing.md, the frame's
// step 8). Without a #version line: splice into a fragment stage after its own,
// as SunShadowMap::ReceiverGlsl is.
namespace ToneCurveGlsl
{
    // DecodeSrgb and EncodeSrgb: the exact piecewise sRGB curves.
    const char* Srgb();

    // kToneKnee and ToneMap: light past what the screen can show, rolled off
    // with its hue kept; ToneMapAgx, AgX; ToneMapWith(radiance, curve), the one
    // a scene chose (0 ToneMap, 1 AgX: photoreal.md M2b); and Look with its
    // uniforms, the camera's grade on the encoded picture (Sands E27,
    // CameraLook.h), in WithLook(encoded), which a program calls on what
    // EncodeSrgb gave it.
    const char* ToneMap();

    // A scene's curve as ToneMapWith takes it, and on the CPU (the inverse
    // the tracer's background needs) as the shaders apply them.
    constexpr int CurveRollOff = 0;
    constexpr int CurveAgx = 1;
}
