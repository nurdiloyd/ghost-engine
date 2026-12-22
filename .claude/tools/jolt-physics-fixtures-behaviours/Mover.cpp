#include "Behaviour/GhostBehaviour.h"

#include <cmath>

// A kinematic body sent 2 m along X over 2 s, eased in and out, from its
// thirty-first step.
struct Mover : ghost::Behaviour
{
    int steps = 0;
    float startX = 0.0f;

    void Update(ghost::Entity& entity, float) override
    {
        if (steps == 0)
        {
            startX = entity.world.x;
        }
        ++steps;
        int moving = steps - 30;
        if (entity.rigidbody == nullptr || moving < 1 || moving > 120)
        {
            return;
        }
        float x = startX + 1.0f - std::cos(3.14159265f * static_cast<float>(moving) / 120.0f);
        entity.rigidbody->MovePosition(ghost::Vector3{x, entity.world.y, entity.world.z});
    }
};

GHOST_BEHAVIOUR(Mover)
