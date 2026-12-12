#pragma once
#include <glm/glm.hpp>

// Where the sun stands at an hour of the day (photoreal.md M6a), for a
// scene's "sunTime": a unit vector pointing AT it, in the world's frame, y
// up. The hour is solar time, noon the sun's highest (no time zone, no
// equation of time); the declination is Cooper's, -23.44 degrees times the
// cosine of the year's angle from the December solstice — within a degree
// of the almanac's, which is what a picture can tell. North is the world's
// -Z turned by `northDegrees` toward +X, and east a quarter turn on from it.
// Below the horizon the vector points below it too.
namespace SunPosition
{
    glm::vec3 DirectionAt(float hour, float latitudeDegrees, float dayOfYear, float northDegrees);
}
