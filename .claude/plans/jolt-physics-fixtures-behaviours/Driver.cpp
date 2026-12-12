#include "Behaviour/GhostBehaviour.h"

#include <string>

// Drives a Vehicle for jolt-physics-fixtures.py: full throttle ahead. One
// whose name has "Circler" in it steers right and holds 4 m/s;
// one with "Braker" in it brakes from its 120th step on.
struct Driver : ghost::Behaviour
{
    int steps = 0;

    void Update(ghost::Entity& entity, float) override
    {
        if (entity.vehicle == nullptr)
        {
            return;
        }
        ++steps;
        entity.vehicle->throttle = 1.0f;
        if (entity.name.find("Circler") != std::string::npos)
        {
            entity.vehicle->throttle = (entity.vehicle->speed < 4.0f) ? 0.4f : 0.0f;
            entity.vehicle->steering = 0.6f;
        }
        if (entity.name.find("Braker") != std::string::npos && steps >= 120)
        {
            entity.vehicle->throttle = 0.0f;
            entity.vehicle->brake = 1.0f;
        }
    }
};

GHOST_BEHAVIOUR(Driver)
