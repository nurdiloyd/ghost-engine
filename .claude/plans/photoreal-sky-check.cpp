// The engine's sky at the points photoreal-sky.py's reference is computed at
// (photoreal.md M2a): built and run by `photoreal-sky.py check`, against the
// runtime's own Atmosphere.cpp. Prints the radiance at the zenith and the two
// horizons for the sun at 5, 30 and 60 degrees, the sun's and the sky's
// illuminance at the ground, and how long the tables took.
#include "Contexts/Game/Atmosphere.h"
#include <chrono>
#include <cmath>
#include <cstdio>
int main()
{
    const float pi = 3.14159265358979f;
    for (float elevation : {5.0f, 30.0f, 60.0f})
    {
        float radians = elevation * pi / 180.0f;
        glm::vec3 sun(std::cos(radians), std::sin(radians), 0.0f);
        Atmosphere atmosphere;
        auto start = std::chrono::steady_clock::now();
        atmosphere.Compute(AtmosphereParameters(), sun);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        float up = 2.0f * pi / 180.0f;
        struct View { const char* name; glm::vec3 direction; } views[] = {
            {"zenith", glm::vec3(0, 1, 0)},
            {"horizonTowardSun", glm::vec3(std::cos(up), std::sin(up), 0)},
            {"horizonAwayFromSun", glm::vec3(-std::cos(up), std::sin(up), 0)}};
        for (const View& view : views)
        {
            glm::vec3 radiance = atmosphere.SkyRadiance(view.direction);
            std::printf("sun %4.0f deg  %-19s rgb %9.1f %9.1f %9.1f\n", elevation, view.name, radiance.x, radiance.y, radiance.z);
        }
        glm::vec3 sunLux = atmosphere.SunIlluminanceAtObserver() * std::sin(radians);
        glm::vec3 sky = atmosphere.SkyIrradiance();
        std::printf("sun %4.0f deg  sun on ground %8.0f %8.0f %8.0f lux, sky %7.0f %7.0f %7.0f lux, %.0f ms\n", elevation,
                    sunLux.x, sunLux.y, sunLux.z, sky.x, sky.y, sky.z, ms);
    }
}
