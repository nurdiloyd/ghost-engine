#pragma once

#include "Infrastructure/Particles.h"

#include <limits>
#include <string>
#include <vector>

// Every field of a VeilLook by the name a scene file and the Inspector give
// it, in the group the Inspector folds it in, so the parser and the Inspector
// read one list, as ParticleMotionFields does. A new field of VeilLook is a
// line here.
struct VeilLookField
{
    const char* name = "";
    const char* group = "";
    // One of the two: a number and its range, or a colour.
    float VeilLook::*number = nullptr;
    float least = 0.0f;
    float most = std::numeric_limits<float>::infinity();
    glm::vec3 VeilLook::*color = nullptr;
};

namespace VeilLookFields
{
    // Every field, group by group.
    const std::vector<VeilLookField>& All();
    // The one by that name, or null.
    const VeilLookField* Find(const std::string& name);
    // Whether the field holds the same in both.
    bool IsSame(const VeilLookField& field, const VeilLook& first, const VeilLook& second);
}
