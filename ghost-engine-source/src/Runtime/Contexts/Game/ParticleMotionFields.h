#pragma once

#include "Infrastructure/Particles.h"

#include <limits>
#include <string>
#include <vector>

// Every field of a ParticleMotion by the name a scene file and the Inspector
// give it, in the group the Inspector folds it in, so the parser and the
// Inspector read one list (as GroundLayerLookFields does, sands-engine.md
// E116). A new field of ParticleMotion is a line here.
struct ParticleMotionField
{
    const char* name = "";
    const char* group = "";
    // One of the three: a number and its range, a colour or a switch.
    float ParticleMotion::*number = nullptr;
    float least = -std::numeric_limits<float>::infinity();
    float most = std::numeric_limits<float>::infinity();
    glm::vec3 ParticleMotion::*color = nullptr;
    bool ParticleMotion::*toggle = nullptr;
};

namespace ParticleMotionFields
{
    // Every field, group by group.
    const std::vector<ParticleMotionField>& All();
    // The one by that name, or null.
    const ParticleMotionField* Find(const std::string& name);
    // Whether the field holds the same in both.
    bool IsSame(const ParticleMotionField& field, const ParticleMotion& first, const ParticleMotion& second);
}
