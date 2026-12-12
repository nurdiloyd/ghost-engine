#include "Contexts/Game/AerialPerspectiveGlsl.h"
#include "Contexts/Game/Atmosphere.h"

namespace
{
    const char* kAerialPerspective = R"GLSL(uniform int u_hasAerialPerspective;
uniform sampler3D u_aerialScattering;
uniform sampler3D u_aerialExtinction;
uniform vec3 u_aerialSunDirection;
// Times every distance, so a small world can carry a larger one's haze
// ("distanceScale" in the sky).
uniform float u_aerialDistanceScale;
uniform float u_aerialRadianceScale;

// Atmosphere::AerialCoordinates: the sky-view table's azimuth and elevation,
// and the slice, by the square root of the distance.
vec3 AerialCoordinates(vec3 direction, float distance)
{
    float elevation = asin(clamp(direction.y, -1.0, 1.0));
    float v = 0.5 + 0.5 * ((elevation < 0.0) ? -1.0 : 1.0) * sqrt(abs(elevation) / (0.5 * kAerialPi));
    vec2 sunward = (length(u_aerialSunDirection.xz) > 1e-6) ? normalize(u_aerialSunDirection.xz) : vec2(1.0, 0.0);
    float horizontalLength = length(direction.xz);
    float azimuthCosine = (horizontalLength > 1e-6) ? clamp(dot(direction.xz / horizontalLength, sunward), -1.0, 1.0)
                                                    : 1.0;
    float slice = sqrt(clamp(distance / kAerialFarthest, 0.0, 1.0)) * (kAerialSlices - 1.0);
    return vec3(acos(azimuthCosine) / kAerialPi, v, (slice + 0.5) / kAerialSlices);
}

vec3 AerialPerspective(vec3 light, vec3 worldPosition, vec3 camera)
{
    if (u_hasAerialPerspective == 0)
    {
        return light;
    }
    vec3 toPoint = worldPosition - camera;
    float distance = length(toPoint);
    if (distance <= 0.0)
    {
        return light;
    }
    float scaled = distance * u_aerialDistanceScale;
    vec3 at = AerialCoordinates(toPoint / distance, scaled);
    // Both tables are per metre (Atmosphere.h): multiplied back here.
    vec3 transmittance = exp(-scaled * texture(u_aerialExtinction, at).rgb);
    return light * transmittance + scaled * texture(u_aerialScattering, at).rgb * u_aerialRadianceScale;
}

)GLSL";
}

std::string AerialPerspectiveGlsl::Source()
{
    return "const float kAerialPi = 3.14159265358979;\nconst float kAerialFarthest = " +
           std::to_string(Atmosphere::AerialFarthest) + ";\nconst float kAerialSlices = " +
           std::to_string(Atmosphere::AerialDistanceSize) + ".0;\n" + kAerialPerspective;
}
