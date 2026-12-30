#pragma once
#include <glm/glm.hpp>

#include <cmath>

// THE WORLD BENT INTO A DOME (EnvironmentSpec::hasWorldBend, Sands). Seen from
// the camera the ground falls away from it: nothing at its feet, and far off
// by one angle, so that what stands there keeps its size and its place among
// the rest and the whole skyline is seen that much lower. A camera that looks
// at the ground before it then still has the horizon in its picture.
//
// It is of the picture alone. Every program that puts a point of the world in
// the Game view's picture lowers it by DropAt after it is placed, and what is
// worked out about the point (its light, its shadow, its haze) is worked out
// where it truly stands; so no shadow map, no physics and no sound knows of
// it. A game that asks where a point is seen, or what is under a point of the
// picture, reckons with the same numbers.
struct WorldBend
{
    // Where the camera stands, x and z.
    glm::vec2 eye = glm::vec2(0.0f);
    // The tangent of the angle far off, 0 for a world that is flat, and the
    // metres it comes in over: about a quarter of it at that far from the eye.
    float slope = 0.0f;
    float metres = 14.0f;

    bool IsOn() const { return slope > 0.0f; }
    float Radians() const { return std::atan(slope); }
    // How much lower than it stands a point is seen that is so many metres
    // from the eye along the ground.
    float DropAt(float away) const { return slope * (std::sqrt(away * away + metres * metres) - metres); }
    float DropAt(const glm::vec3& point) const { return DropAt(glm::length(glm::vec2(point.x, point.z) - eye)); }
};

namespace WorldBendGlsl
{
    // `u_bend` (eye x and z, slope, metres) and `u_bendUp`, the
    // view-projection's second column, which SceneRenderer::UseBend sets; and
    // what reads them. For a vertex or a fragment stage, after its version line.
    inline const char* Source()
    {
        return R"GLSL(
uniform vec4 u_bend;
uniform vec4 u_bendUp;
float BendDrop(vec2 place)
{
    vec2 away = place - u_bend.xy;
    return u_bend.z * (sqrt(dot(away, away) + u_bend.w * u_bend.w) - u_bend.w);
}
// Where a point of the world is in the picture, from where it would be.
vec4 BendClip(vec4 clip, vec2 place)
{
    return (u_bend.z > 0.0) ? clip - u_bendUp * BendDrop(place) : clip;
}
// The sky goes down with the skyline, less the higher it is, none from sixty
// degrees up: the way that is truly looked along where one is seen, and the
// other way round.
float BendShare(float height)
{
    return pow(clamp((1.0471976 - height) / (1.0471976 + atan(u_bend.z)), 0.0, 1.0), 1.5);
}
vec3 BendTurned(vec3 way, float height)
{
    float flatLength = length(way.xz);
    return (flatLength > 1.0e-5) ? vec3(way.xz / flatLength * cos(height), sin(height)).xzy : way;
}
vec3 BendTrueWay(vec3 seen)
{
    if (u_bend.z <= 0.0)
    {
        return seen;
    }
    float height = asin(clamp(seen.y, -1.0, 1.0));
    return BendTurned(seen, height + atan(u_bend.z) * BendShare(height));
}
vec3 BendSeenWay(vec3 way)
{
    if (u_bend.z <= 0.0)
    {
        return way;
    }
    float height = asin(clamp(way.y, -1.0, 1.0));
    float seen = height - atan(u_bend.z) * BendShare(height);
    seen = height - atan(u_bend.z) * BendShare(seen);
    return BendTurned(way, seen);
}
)GLSL";
    }
}
