#include "Behaviour/GhostBehaviour.h"

// One impulse of 3 kg m/s a kilogram along X, in its first step.
struct Kicker : ghost::Behaviour
{
    bool hasKicked = false;

    void Update(ghost::Entity& entity, float) override
    {
        if (hasKicked || entity.rigidbody == nullptr)
        {
            return;
        }
        hasKicked = true;
        entity.rigidbody->AddImpulse(ghost::Vector3{3.0f * entity.rigidbody->mass, 0.0f, 0.0f});
    }
};

GHOST_BEHAVIOUR(Kicker)
