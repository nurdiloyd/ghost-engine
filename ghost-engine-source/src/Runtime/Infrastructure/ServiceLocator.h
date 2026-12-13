#pragma once
#include <vector>
#include <unordered_map>
#include <typeindex>
#include <typeinfo>
#include <memory>

#include "Infrastructure/BootTrace.h"
#include "Infrastructure/GhostApi.h"
#include "Infrastructure/IContextUnit.h"

class ServiceLocator {
public:
    // The templates are compiled into whichever image calls them — the editor,
    // a game module, a player — so they touch the locator only through Add and
    // Find, which are the runtime's own: the map's layout never has to agree
    // across a DLL boundary (windows-port.md D2). A type_index is keyed by the
    // type's decorated name, which is the same from every image.
    template<typename T, typename... Args>
    T* AddService(Args&&... args) {
        auto service = std::make_unique<T>(std::forward<Args>(args)...);
        T* ptr = service.get();
        Add(std::move(service), typeid(T));
        return ptr;
    }

    template<typename T>
    T* GetService() {
        return static_cast<T*>(Find(typeid(T)));
    }

    GHOST_API void Add(std::unique_ptr<IContextUnit> service, const std::type_info& type);
    GHOST_API IContextUnit* Find(const std::type_info& type) const;

    void BindAll() {
        for (auto& service : services) {
            service->Bind();
            BootTrace::NoteBound(typeid(*service).name());
        }
    }

    // Each service's Update a section of the frame of its own, named by its
    // class (FrameTiming, editor-performance.md M0). The runtime's: no game
    // module updates a locator.
    GHOST_API void UpdateAll();

    void ShutdownAll() {
        for (auto it = services.rbegin(); it != services.rend(); ++it) {
            (*it)->Shutdown();
        }
    }

private:
    std::vector<std::unique_ptr<IContextUnit>> services;
    std::unordered_map<std::type_index, IContextUnit*> serviceMap;
};
