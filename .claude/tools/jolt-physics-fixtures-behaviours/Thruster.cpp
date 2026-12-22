#include "Behaviour/GhostBehaviour.h"

// A force of 2 N a kilogram along X, every step.
struct Thruster : ghost::Behaviour
{
    void Update(ghost::Entity& entity, float) override
    {
        if (entity.rigidbody != nullptr)
        {
            entity.rigidbody->AddForce(ghost::Vector3{2.0f * entity.rigidbody->mass, 0.0f, 0.0f});
        }
    }
};

GHOST_BEHAVIOUR(Thruster)
