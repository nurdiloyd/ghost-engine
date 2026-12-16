#include "Contexts/Game/PuffGlsl.h"

namespace
{
    const char* kLightUniforms = R"GLSL(
uniform vec3 u_cameraPosition;
// The projection's [2][2] and [3][2], which carry a depth back to metres.
uniform vec2 u_depthTerms;
// The picture's depth range (DepthRange.h): 2 and 1, or 1 and 0 reversed.
uniform float u_depthScale;
uniform float u_depthEmpty;
uniform sampler2D u_sceneDepth;
uniform vec3 u_sunDirection;
// The sun's light on a face turned to it, and the fill's.
uniform vec3 u_sunLight;
uniform vec3 u_fillLight;
// What the ground sends up (E115): by the fill on it, and by the sun on it.
uniform vec3 u_groundLight;
uniform vec3 u_groundSunLight;
// What the fill's light is multiplied by (E56, E115): 1 where the scene names
// no shade colour.
uniform vec3 u_fillShade;
uniform float u_exposure;
uniform int u_toneMapping;
// The haze (Sands E35), as the object program takes it.
uniform int u_hasHaze;
uniform vec3 u_hazeRadiance;
uniform float u_hazeAmount;
uniform float u_hazeStart;
uniform float u_hazeDistance;
// The tint over distance (Sands E44), as the object program takes it.
uniform int u_hasDistanceTint;
uniform vec3 u_distanceTint;
uniform float u_distanceTintAmount;
uniform float u_distanceTintStart;
uniform float u_distanceTintDistance;
// The light, and what the puff takes off the display layer behind it
// (LightTarget), as the object program writes them.
layout(location = 0) out vec4 FragColor;
layout(location = 1) out vec4 FragDisplay;
float DepthInMetres(float depth)
{
    return u_depthTerms.y / (depth * u_depthScale + 1.0 - u_depthScale + u_depthTerms.x);
}
)GLSL";

    const char* kCloudLight = R"GLSL(
uniform vec3 u_sunDirection;
// The share of the sun's light a cloud's shadow takes (Sands E35).
uniform float u_cloudShadow;
float DustCloudLight(vec3 place)
{
    if (u_hasClouds == 0 || u_sunDirection.y <= 0.0)
    {
        return 1.0;
    }
    if (u_cloudVolume == 1)
    {
        // A volume's shadow (Sands E51), read off its map.
        return 1.0 - u_cloudShadow * (1.0 - CloudVolumeThrough(place, u_sunDirection));
    }
    vec2 under = place.xz + u_sunDirection.xz * ((u_cloudHeight - place.y) / u_sunDirection.y);
    return 1.0 - u_cloudShadow * CloudShare(under);
}
)GLSL";

    const char* kLamps = R"GLSL(
#ifdef GHOST_CLUSTERED_LAMPS
struct Lamp
{
    vec4 placeRange;
    vec4 color;
    vec4 directionCone;
    vec4 extra;
};
layout(std430, binding = 3) readonly buffer Lamps
{
    Lamp sceneLamps[];
};
layout(std430, binding = 4) readonly buffer ClusterCounts
{
    uint clusterCounts[];
};
layout(std430, binding = 5) readonly buffer ClusterLamps
{
    uint clusterLamps[];
};
uniform int u_puffLampCount;
uniform ivec3 u_clusterGrid;
uniform vec2 u_clusterTile;
uniform vec2 u_clusterDepths;
uniform vec3 u_cameraForward;
const int kMostClusterLamps = 128;
vec3 PuffLamps(vec3 position)
{
    if (u_puffLampCount == 0)
    {
        return vec3(0.0);
    }
    float ahead = max(dot(position - u_cameraPosition, u_cameraForward), u_clusterDepths.x);
    int slice = int(floor(log(ahead / u_clusterDepths.x) / log(u_clusterDepths.y / u_clusterDepths.x) *
                          float(u_clusterGrid.z)));
    if (slice >= u_clusterGrid.z)
    {
        return vec3(0.0);
    }
    ivec2 tile = clamp(ivec2(gl_FragCoord.xy / u_clusterTile), ivec2(0), u_clusterGrid.xy - 1);
    int cluster = tile.x + u_clusterGrid.x * (tile.y + u_clusterGrid.y * max(slice, 0));
    int listed = int(min(clusterCounts[cluster], uint(kMostClusterLamps)));
    vec3 light = vec3(0.0);
    for (int entry = 0; entry < listed; ++entry)
    {
        Lamp lamp = sceneLamps[clusterLamps[cluster * kMostClusterLamps + entry]];
        vec3 toLamp = lamp.placeRange.xyz - position;
        float squared = max(dot(toLamp, toLamp), 0.01);
        float through = sqrt(squared) / max(lamp.placeRange.w, 0.01);
        float reach = clamp(1.0 - through * through * through * through, 0.0, 1.0);
        float cone = 1.0;
        if (lamp.directionCone.w > -1.5)
        {
            cone = smoothstep(lamp.directionCone.w, max(lamp.extra.x, lamp.directionCone.w + 1e-4),
                              dot(-normalize(toLamp), lamp.directionCone.xyz));
        }
        light += lamp.color.rgb * (reach * reach * cone * LampSide(toLamp / sqrt(squared)) / squared);
    }
    return light;
}
#else
vec3 PuffLamps(vec3 position)
{
    return vec3(0.0);
}
#endif
)GLSL";

    const char* kSeen = R"GLSL(
vec3 DustSeen(vec3 albedo, vec3 light, vec3 place)
{
    float fromCamera = length(place - u_cameraPosition);
    if (u_hasDistanceTint == 1)
    {
        float past = max(fromCamera - u_distanceTintStart, 0.0);
        float tinted = u_distanceTintAmount * (1.0 - exp(-past / u_distanceTintDistance));
        light = light * mix(vec3(1.0), u_distanceTint, tinted);
    }
    vec3 seen = AerialPerspective(albedo * light, place, u_cameraPosition);
    if (u_hasHaze == 1)
    {
        float past = max(fromCamera - u_hazeStart, 0.0);
        seen = mix(seen, u_hazeRadiance, u_hazeAmount * (1.0 - exp(-past / u_hazeDistance)));
    }
    // Light, kept as light (graphics-quality.md M1): the curve is the
    // frame's last pass's.
    return min(max(seen * u_exposure, vec3(0.0)), vec3(60000.0));
}
)GLSL";
}

const char* PuffGlsl::LightUniforms()
{
    return kLightUniforms;
}

const char* PuffGlsl::CloudLight()
{
    return kCloudLight;
}

const char* PuffGlsl::Lamps()
{
    return kLamps;
}

const char* PuffGlsl::Seen()
{
    return kSeen;
}
