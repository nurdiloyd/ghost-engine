#include "Infrastructure/ServiceLocator.h"
#include "Contexts/Services/FrameTiming.h"

void ServiceLocator::Add(std::unique_ptr<IContextUnit> service, const std::type_info& type)
{
    IContextUnit* registered = service.get();
    services.push_back(std::move(service));
    serviceMap[std::type_index(type)] = registered;
}

IContextUnit* ServiceLocator::Find(const std::type_info& type) const
{
    auto found = serviceMap.find(std::type_index(type));
    if (found == serviceMap.end())
    {
        return nullptr;
    }
    return found->second;
}

void ServiceLocator::UpdateAll()
{
    for (auto& service : services)
    {
        IContextUnit& unit = *service;
        FrameTiming::Section section(typeid(unit).name());
        unit.Update();
    }
}
