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
        Color("color", "Curtain", &VeilLook::color),
        Number("density", "Curtain", &VeilLook::density),
        Number("speed", "Curtain", &VeilLook::speed, -kNone),
        Number("reachMetres", "Curtain", &VeilLook::reachMetres, 0.05f),
        Number("thickMetres", "Curtain", &VeilLook::thickMetres, 0.01f),
        Number("spread", "Curtain", &VeilLook::spread),
        Number("rise", "Curtain", &VeilLook::rise, -kNone),
        Number("fall", "Curtain", &VeilLook::fall, -kNone),
        Color("hazeColor", "Haze", &VeilLook::hazeColor),
        Number("hazeDensity", "Haze", &VeilLook::hazeDensity),
        Number("hazeReachMetres", "Haze", &VeilLook::hazeReachMetres, 0.05f),
        Number("hazeThickMetres", "Haze", &VeilLook::hazeThickMetres, 0.01f),
        Number("hazeSpread", "Haze", &VeilLook::hazeSpread),
        Number("hazeRise", "Haze", &VeilLook::hazeRise, -kNone),
        Number("hazeFall", "Haze", &VeilLook::hazeFall, -kNone),
        Number("threadMetres", "Threads", &VeilLook::threadMetres, 0.01f),
        Number("threadLongMetres", "Threads", &VeilLook::threadLongMetres, 0.01f),
        Number("threads", "Threads", &VeilLook::threads, 0.0f, 1.0f),
        Number("steps", "Threads", &VeilLook::steps, 8.0f, 96.0f),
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
