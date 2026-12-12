#include "Behaviour/BehaviourModule.h"

bool BehaviourModule::Use(const ghost::ModuleBehaviours& behaviours, const ghost::HostApi* host,
                          std::string& outProblem)
{
    isLoaded = false;
    first = nullptr;

    if (behaviours.abiVersion != GHOST_BEHAVIOUR_ABI_VERSION)
    {
        outProblem = "the module was built against behaviour ABI " + std::to_string(behaviours.abiVersion) +
                     ", and this engine is " + std::to_string(GHOST_BEHAVIOUR_ABI_VERSION);
        return false;
    }
    if (behaviours.host == nullptr)
    {
        outProblem = "the module gave no place for the engine's table";
        return false;
    }

    *behaviours.host = host;
    first = behaviours.first;
    isLoaded = true;
    return true;
}

int BehaviourModule::Count() const
{
    int count = 0;
    for (const ghost::detail::BehaviourRegistration* registration = first; registration != nullptr;
         registration = registration->next)
    {
        ++count;
    }
    return count;
}

int BehaviourModule::CallbacksOf(const std::string& name) const
{
    const ghost::detail::BehaviourRegistration* registration = Find(name);
    return registration != nullptr ? registration->callbacks() : -1;
}

ghost::Behaviour* BehaviourModule::Create(const std::string& name) const
{
    const ghost::detail::BehaviourRegistration* registration = Find(name);
    return registration != nullptr ? registration->create() : nullptr;
}

void BehaviourModule::Destroy(const std::string& name, ghost::Behaviour* behaviour) const
{
    const ghost::detail::BehaviourRegistration* registration = Find(name);
    if (registration == nullptr || behaviour == nullptr)
    {
        return;
    }
    registration->destroy(behaviour);
}

const ghost::detail::BehaviourRegistration* BehaviourModule::Find(const std::string& name) const
{
    if (!isLoaded)
    {
        return nullptr;
    }
    for (const ghost::detail::BehaviourRegistration* registration = first; registration != nullptr;
         registration = registration->next)
    {
        if (name == registration->name)
        {
            return registration;
        }
    }
    return nullptr;
}
