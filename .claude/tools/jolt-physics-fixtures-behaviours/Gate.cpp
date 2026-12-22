#include "Behaviour/GhostBehaviour.h"

#include <algorithm>
#include <cstdio>
#include <string>

// Counts what enters and leaves it into its colour, for
// jolt-physics-fixtures.py to read: red the OnTriggerEnters, green the
// OnCollisionEnters (which a trigger must never get), blue the OnTriggerExits.
struct Gate : ghost::Behaviour
{
    int entered = 0;
    int touched = 0;
    int left = 0;

    void Show(ghost::Entity& entity)
    {
        if (entity.meshRenderer == nullptr)
        {
            return;
        }
        char colour[8];
        std::snprintf(colour, sizeof(colour), "#%02X%02X%02X", std::min(entered, 255), std::min(touched, 255),
                      std::min(left, 255));
        entity.meshRenderer->color = colour;
    }

    void OnTriggerEnter(ghost::Entity& entity, const std::string&) override
    {
        ++entered;
        Show(entity);
    }

    void OnCollisionEnter(ghost::Entity& entity, const ghost::Collision&) override
    {
        ++touched;
        Show(entity);
    }

    void OnTriggerExit(ghost::Entity& entity, const std::string&) override
    {
        ++left;
        Show(entity);
    }
};

GHOST_BEHAVIOUR(Gate)
