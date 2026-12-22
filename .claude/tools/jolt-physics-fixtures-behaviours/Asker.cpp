#include "Behaviour/GhostBehaviour.h"

#include <string>
#include <vector>

// Asks one question of the world from where it stands, straight down, in its
// second step, and writes the answer into its own Transform for
// jolt-physics-fixtures.py to read: x the distance (-1 for nothing met), y the
// height of the point, z the normal's y; its scaleX the normal's x. Which
// question is its name's: "Ray", "Ball", "Box", "Count" (how many a ball of
// 0.9 round it overlaps), "Masked" (a ray that asks of the layer "Ghosts"
// alone).
struct Asker : ghost::Behaviour
{
    int steps = 0;

    void Update(ghost::Entity& entity, float) override
    {
        ++steps;
        if (steps != 2)
        {
            return;
        }
        ghost::Vector3 from = entity.world.Position();
        ghost::Vector3 down{0.0f, -1.0f, 0.0f};
        ghost::RayHit hit;
        bool isMet = false;
        if (entity.name.find("Count") != std::string::npos)
        {
            std::vector<std::string> names;
            entity.transform.x = static_cast<float>(ghost::Scene::OverlapSphere(from, 0.9f, names));
            return;
        }
        if (entity.name.find("Ball") != std::string::npos)
        {
            isMet = ghost::Scene::SphereCast(from, 0.25f, down, 100.0f, hit);
        }
        else if (entity.name.find("Box") != std::string::npos)
        {
            isMet = ghost::Scene::BoxCast(from, ghost::Vector3{0.25f, 0.25f, 0.25f}, ghost::Rotation(), down, 100.0f,
                                          hit);
        }
        else if (entity.name.find("Masked") != std::string::npos)
        {
            isMet = ghost::Scene::Raycast(from, down, 100.0f, hit, ghost::Scene::Layer("Ghosts"));
        }
        else
        {
            isMet = ghost::Scene::Raycast(from, down, 100.0f, hit);
        }
        entity.transform.x = isMet ? hit.distance : -1.0f;
        entity.transform.y = hit.point.y;
        entity.transform.z = hit.normal.y;
        entity.transform.scaleX = hit.normal.x;
    }
};

GHOST_BEHAVIOUR(Asker)
