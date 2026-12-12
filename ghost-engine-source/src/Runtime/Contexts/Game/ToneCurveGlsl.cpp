#include "Contexts/Game/ToneCurveGlsl.h"

namespace
{
    const char* kSrgb = R"GLSL(// Light is summed in LINEAR units, where twice the light is twice the number.
// A "#RRGGBB" colour and a texel are sRGB-encoded — the numbers people and image
// files use — so they are decoded on the way in, and the lit result is encoded
// once on the way out. Lighting the encoded numbers directly, as this shader
// once did, darkens every midtone the falloff passes through. These are the
// exact piecewise curves (IEC 61966-2-1), not a 2.2 power: the difference is
// the linear toe near black, which a power curve crushes.
vec3 DecodeSrgb(vec3 encoded)
{
    vec3 toe = encoded / 12.92;
    vec3 curve = pow((encoded + 0.055) / 1.055, vec3(2.4));
    return mix(curve, toe, vec3(lessThanEqual(encoded, vec3(0.04045))));
}

vec3 EncodeSrgb(vec3 linear)
{
    vec3 toe = linear * 12.92;
    vec3 curve = 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055;
    return mix(curve, toe, vec3(lessThanEqual(linear, vec3(0.0031308))));
}

)GLSL";

    const char* kToneMap = R"GLSL(// Light past what the screen can show, rolled off instead of clipped. Up to the
// knee nothing changes: a colour whose brightest channel is below 0.8 (231 of
// 255 once encoded) comes out exactly as it did before the curve existed, which
// is most of every scene. Above it the brightest channel eases
// towards 1 and never reaches it, and the other two are scaled with it, so a
// sunlit glow keeps its hue and saturation instead of clipping to white one
// channel at a time. It is applied per fragment, before the target's blend and
// resolve, so no game but the AI scene is touched by it.
const float kToneKnee = 0.8;
vec3 ToneMap(vec3 radiance)
{
    float brightest = max(radiance.r, max(radiance.g, radiance.b));
    if (brightest <= kToneKnee)
    {
        return radiance;
    }
    float beyond = (brightest - kToneKnee) / (1.0 - kToneKnee);
    float rolled = kToneKnee + (1.0 - kToneKnee) * (1.0 - exp(-beyond));
    return radiance * (rolled / brightest);
}

// AgX (Sobotka; this is the widely used minimal form, its sigmoid fitted by a
// sixth-degree polynomial), a camera's response rather than a roll-off: the
// light taken into a slightly desaturated basis, its log2 between -12.47 and
// +4.03 stops around middle grey mapped onto the sigmoid, back out, and
// decoded from the 2.2 power its output is encoded in, so what comes out is
// linear light for EncodeSrgb as ToneMap's is. Bright light desaturates toward
// white, as film does, instead of keeping its hue to the end
// (photoreal.md M2b). Opt-in: "camera": {"toneMapping": "agx"}.
const mat3 kAgxInset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051,
                            0.0784335999999992, 0.878468636469772, 0.0784336,
                            0.0792237451477643, 0.0791661274605434, 0.879142973793104);
const mat3 kAgxOutset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438,
                             -0.0980208811401368, 1.15190312990417, -0.0980434501171241,
                             -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
const float kAgxMinimumEv = -12.47393;
const float kAgxMaximumEv = 4.026069;
vec3 AgxContrast(vec3 x)
{
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 ToneMapAgx(vec3 radiance)
{
    vec3 inset = kAgxInset * max(radiance, vec3(1e-10));
    vec3 logarithm = clamp(log2(inset), kAgxMinimumEv, kAgxMaximumEv);
    vec3 shown = AgxContrast((logarithm - kAgxMinimumEv) / (kAgxMaximumEv - kAgxMinimumEv));
    return pow(max(kAgxOutset * shown, vec3(0.0)), vec3(2.2));
}

// AgX's brightness in the light's own colour (Sands E31): AgX takes a bright
// colour toward white and a warm one toward yellow (a sunlit orange sand's
// hue from 28 to 31 and its saturation from 0.61 to 0.45), which a grade
// after it cannot give back without burning reds. So the pixel keeps
// u_keepColor of the radiance's own hue and saturation at the luminance AgX
// gives it, taken toward its grey only as far as its brightest channel needs
// to stay on the screen: a bright red still goes toward white, but by the
// least it must. 0, every program's unless it is handed one, is AgX's own.
uniform float u_keepColor;
const vec3 kLinearLuminance = vec3(0.2126, 0.7152, 0.0722);
vec3 KeepColor(vec3 radiance, vec3 toned)
{
    vec3 light = max(radiance, vec3(0.0));
    float source = dot(light, kLinearLuminance);
    if (source <= 1e-6)
    {
        return toned;
    }
    float target = dot(toned, kLinearLuminance);
    vec3 kept = light * (target / source);
    float brightest = max(kept.r, max(kept.g, kept.b));
    if (brightest > 1.0)
    {
        kept = vec3(target) + (kept - vec3(target)) * (max(1.0 - target, 0.0) / max(brightest - target, 1e-6));
    }
    return mix(toned, kept, u_keepColor);
}

// The scene's curve: 0, every scene's until it says otherwise, ToneMap; 1 AgX.
vec3 ToneMapWith(vec3 radiance, int curve)
{
    if (curve != 1)
    {
        return ToneMap(radiance);
    }
    vec3 toned = ToneMapAgx(radiance);
    return (u_keepColor > 0.0) ? KeepColor(radiance, toned) : toned;
}

// The camera's look (Sands E27; CameraLook.h): a grade on the picture as the
// screen shows it, after either curve, on each channel's sRGB-encoded value
// (what EncodeSrgb wrote): an S-curve of contrast about the middle, which
// keeps 0, a half and 1 where they are; saturation about the luminance; and
// the dark and the bright tinted by how dark and how bright they are, each
// tint the factor less one it multiplies a channel by at black or at white.
// u_hasLook 0, every scene's unless its camera names a look, hands the value
// back exactly as it came.
uniform int u_hasLook;
uniform float u_lookContrast;
uniform float u_lookSaturation;
uniform vec3 u_lookShadows;
uniform vec3 u_lookHighlights;
const vec3 kLookLuminance = vec3(0.2126, 0.7152, 0.0722);
vec3 Look(vec3 encoded)
{
    vec3 rising = pow(encoded, vec3(u_lookContrast));
    vec3 falling = pow(vec3(1.0) - encoded, vec3(u_lookContrast));
    vec3 contrasted = rising / max(rising + falling, vec3(1e-6));
    float luminance = dot(contrasted, kLookLuminance);
    vec3 graded = max(vec3(luminance) + u_lookSaturation * (contrasted - vec3(luminance)), vec3(0.0));
    float brightness = clamp(luminance, 0.0, 1.0);
    float darkness = 1.0 - brightness;
    vec3 toned = graded * (vec3(1.0) + darkness * darkness * u_lookShadows + brightness * brightness * u_lookHighlights);
    return clamp(toned, 0.0, 1.0);
}

// What every program that writes the scene's colour hands its encoded colour
// through last: the camera's look, if it has one.
vec3 WithLook(vec3 encoded)
{
    return (u_hasLook == 1) ? Look(encoded) : encoded;
}

)GLSL";
}

const char* ToneCurveGlsl::Srgb()
{
    return kSrgb;
}

const char* ToneCurveGlsl::ToneMap()
{
    return kToneMap;
}
