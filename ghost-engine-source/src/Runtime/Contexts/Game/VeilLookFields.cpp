#include "Contexts/Game/VeilLookFields.h"

namespace
{
    constexpr float kNone = std::numeric_limits<float>::infinity();

    VeilLookField Number(const char* name, const char* group, float VeilLook::*member, float least = 0.0f,
                         float most = kNone)
    {
        VeilLookField field;
        field.name = name;
        field.group = group;
        field.number = member;
        field.least = least;
        field.most = most;
        return field;
    }

    VeilLookField Color(const char* name, const char* group, glm::vec3 VeilLook::*member)
    {
        VeilLookField field;
        field.name = name;
        field.group = group;
        field.color = member;
        return field;
    }
}

const std::vector<VeilLookField>& VeilLookFields::All()
{
    static const std::vector<VeilLookField> fields = {
        Color("color", "Look", &VeilLook::color),
        Color("underColor", "Look", &VeilLook::underColor),
        Number("density", "Look", &VeilLook::density),
        Number("softness", "Look", &VeilLook::softness, 0.05f, 4.0f),
        Number("reachMetres", "Shape", &VeilLook::reachMetres, 0.1f),
        Number("thickMetres", "Shape", &VeilLook::thickMetres, 0.01f),
        Number("tongueMetres", "Shape", &VeilLook::tongueMetres, 0.05f),
        Number("foldMetres", "Shape", &VeilLook::foldMetres, 0.05f),
        Number("rise", "Shape", &VeilLook::rise, -kNone),
        Number("fall", "Shape", &VeilLook::fall, -kNone),
        Number("speed", "Motion", &VeilLook::speed, -kNone),
        Number("waveMetres", "Motion", &VeilLook::waveMetres),
        Number("grain", "Look", &VeilLook::grain, 0.0f, 1.0f),
        Color("grainColor", "Look", &VeilLook::grainColor),
        Number("peelMetres", "Shape", &VeilLook::peelMetres),
        Color("skinColor", "Look", &VeilLook::skinColor),
        Number("steps", "Look", &VeilLook::steps, 8.0f, 120.0f),
    };
    return fields;
}

const VeilLookField* VeilLookFields::Find(const std::string& name)
{
    for (const VeilLookField& field : All())
    {
        if (name == field.name)
        {
            return &field;
        }
    }
    return nullptr;
}

bool VeilLookFields::IsSame(const VeilLookField& field, const VeilLook& first, const VeilLook& second)
{
    if (field.number != nullptr)
    {
        return first.*(field.number) == second.*(field.number);
    }
    return first.*(field.color) == second.*(field.color);
}
