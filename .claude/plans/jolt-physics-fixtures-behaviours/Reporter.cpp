#include "Behaviour/GhostBehaviour.h"

#include <algorithm>
#include <cstdio>

// Counts its touches into its colour, for jolt-physics-fixtures.py to read:
// red the Enters, green the Stays (to 255), blue the Exits.
struct Reporter : ghost::Behaviour
{
    int enters = 0;
    int stays = 0;
    int exits = 0;

    void Show(ghost::Entity& entity)
    {
        if (entity.meshRenderer == nullptr)
        {
            return;
        }
        char colour[8];
        std::snprintf(colour, sizeof(colour), "#%02X%02X%02X", std::min(enters, 255), std::min(stays, 255),
                      std::min(exits, 255));
        entity.meshRenderer->color = colour;
    }

    void OnCollisionEnter(ghost::Entity& entity, const ghost::Collision&) override
    {
        ++enters;
        Show(entity);
    }

    void OnCollisionStay(ghost::Entity& entity, const ghost::Collision&) override
    {
        ++stays;
        Show(entity);
    }

    void OnCollisionExit(ghost::Entity& entity, const ghost::Collision&) override
    {
        ++exits;
        Show(entity);
    }
};

GHOST_BEHAVIOUR(Reporter)
