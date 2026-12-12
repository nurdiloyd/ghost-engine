#include "Behaviour/GhostBehaviour.h"

#include <string>

// Walks a CharacterController along +X at 2 m/s, for
// jolt-physics-fixtures.py. One whose name has "Jumper" in it stands still
// and jumps at 5 m/s in its sixtieth step. Whether it is grounded is
// written into its colour: green on ground, red in the air.
struct Walker : ghost::Behaviour
{
    int steps = 0;

    void Update(ghost::Entity& entity, float) override
    {
        if (entity.character == nullptr)
        {
            return;
        }
        ++steps;
        if (entity.name.find("Jumper") != std::string::npos)
        {
            if (steps == 60 && entity.character->isGrounded)
            {
                entity.character->velocityY = 5.0f;
            }
        }
        else
        {
            entity.character->velocityX = 2.0f;
            entity.character->velocityZ = 0.0f;
        }
        if (entity.meshRenderer != nullptr)
        {
            entity.meshRenderer->color = entity.character->isGrounded ? "#00FF00" : "#FF0000";
        }
    }
};

GHOST_BEHAVIOUR(Walker)
