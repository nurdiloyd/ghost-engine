#include "Contexts/Game/ParticleMotionFields.h"

namespace
{
    constexpr float kNone = std::numeric_limits<float>::infinity();

    ParticleMotionField Number(const char* name, const char* group, float ParticleMotion::*member, float least = 0.0f,
                               float most = kNone)
    {
        ParticleMotionField field;
        field.name = name;
        field.group = group;
        field.number = member;
        field.least = least;
        field.most = most;
        return field;
    }

    ParticleMotionField Color(const char* name, const char* group, glm::vec3 ParticleMotion::*member)
    {
        ParticleMotionField field;
        field.name = name;
        field.group = group;
        field.color = member;
        return field;
    }

    ParticleMotionField Toggle(const char* name, const char* group, bool ParticleMotion::*member)
    {
        ParticleMotionField field;
        field.name = name;
        field.group = group;
        field.toggle = member;
        return field;
    }
}

const std::vector<ParticleMotionField>& ParticleMotionFields::All()
{
    static const std::vector<ParticleMotionField> fields = {
        Number("perSecond", "Birth", &ParticleMotion::perSecond),
        Number("most", "Birth", &ParticleMotion::most, 0.0f, 20000.0f),
        Number("placeMetres", "Birth", &ParticleMotion::placeMetres),
        Number("heightMetres", "Birth", &ParticleMotion::heightMetres, -kNone),
        Number("lifeSeconds", "Life and size", &ParticleMotion::lifeSeconds),
        Number("lifeSecondsMore", "Life and size", &ParticleMotion::lifeSecondsMore),
        Number("startMetres", "Life and size", &ParticleMotion::startMetres),
        Number("startMetresMore", "Life and size", &ParticleMotion::startMetresMore),
        Number("endMetres", "Life and size", &ParticleMotion::endMetres),
        Number("endMetresMore", "Life and size", &ParticleMotion::endMetresMore),
        Number("growth", "Life and size", &ParticleMotion::growth, 0.01f, 8.0f),
        Color("color", "Look", &ParticleMotion::color),
        Color("otherColor", "Look", &ParticleMotion::otherColor),
        Number("opacity", "Look", &ParticleMotion::opacity, 0.0f, 1.0f),
        Number("fadeIn", "Look", &ParticleMotion::fadeIn, 0.0f, 1.0f),
        Number("fadeOut", "Look", &ParticleMotion::fadeOut, 0.0f, 1.0f),
        Number("alongSpeed", "Throw", &ParticleMotion::alongSpeed, -kNone),
        Number("alongSpeedMore", "Throw", &ParticleMotion::alongSpeedMore, -kNone),
        Number("upSpeed", "Throw", &ParticleMotion::upSpeed, -kNone),
        Number("upSpeedMore", "Throw", &ParticleMotion::upSpeedMore, -kNone),
        Number("sideSpeed", "Throw", &ParticleMotion::sideSpeed),
        Number("outSpeed", "Throw", &ParticleMotion::outSpeed, -kNone),
        Number("drag", "Air", &ParticleMotion::drag),
        Number("wind", "Air", &ParticleMotion::wind),
        Number("rise", "Air", &ParticleMotion::rise, -kNone),
        Number("swirlSpeed", "Air", &ParticleMotion::swirlSpeed),
        Number("swirlMetres", "Air", &ParticleMotion::swirlMetres, 0.01f),
        Number("gravity", "Air", &ParticleMotion::gravity, -kNone),
        Toggle("turned", "Turn and frames", &ParticleMotion::turned),
        Number("spinDegrees", "Turn and frames", &ParticleMotion::spinDegrees),
        Number("firstFrame", "Turn and frames", &ParticleMotion::firstFrame),
        Number("firstFrameMore", "Turn and frames", &ParticleMotion::firstFrameMore),
        Number("framesCrossed", "Turn and frames", &ParticleMotion::framesCrossed),
        Number("streakSeconds", "Turn and frames", &ParticleMotion::streakSeconds),
        Number("placeEveryMetres", "Ribbon", &ParticleMotion::placeEveryMetres, 0.02f, 10.0f),
        Number("smoothing", "Ribbon", &ParticleMotion::smoothing, 0.0f, 60.0f),
        Number("endRadii", "Ribbon", &ParticleMotion::endRadii, 0.0f, 10.0f),
        Number("foldMetres", "Ribbon", &ParticleMotion::foldMetres, 0.05f),
        Number("foldsAcross", "Ribbon", &ParticleMotion::foldsAcross),
        Number("fold", "Ribbon", &ParticleMotion::fold, 0.0f, 2.0f),
        Number("foldEnd", "Ribbon", &ParticleMotion::foldEnd, 0.0f, 2.0f),
        Number("foldSpeed", "Ribbon", &ParticleMotion::foldSpeed),
        Number("rollDegrees", "Ribbon", &ParticleMotion::rollDegrees),
    };
    return fields;
}

const ParticleMotionField* ParticleMotionFields::Find(const std::string& name)
{
    for (const ParticleMotionField& field : All())
    {
        if (name == field.name)
        {
            return &field;
        }
    }
    return nullptr;
}

bool ParticleMotionFields::IsSame(const ParticleMotionField& field, const ParticleMotion& first,
                                  const ParticleMotion& second)
{
    if (field.number != nullptr)
    {
        return first.*(field.number) == second.*(field.number);
    }
    if (field.color != nullptr)
    {
        return first.*(field.color) == second.*(field.color);
    }
    return first.*(field.toggle) == second.*(field.toggle);
}
