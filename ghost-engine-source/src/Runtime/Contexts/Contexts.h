#pragma once
#include "Contexts/AppContext.h"
#include "Contexts/Game/GameContext.h"
#include "Contexts/IAppContextUnit.h"
#include "Contexts/Game/IGameContextUnit.h"
#include "Infrastructure/GhostApi.h"
#include <type_traits>
#include <cassert>

// GHOST_API: a module instantiates Get<T> in its own image, so on Windows what
// that template reaches must come from the runtime's (GhostApi.h).
class GHOST_API Contexts {
public:
    static void CreateContexts();
    // The application's own locator, between CreateContexts() and
    // ActivateContexts(): where the editor or a player registers the services
    // that are theirs rather than the runtime's.
    static ServiceLocator& AppServices();
    static void ActivateContexts();
    static void MasterUpdate();
    static void DeactivateContexts();

    // Contract: every context unit is registered at startup, so a lookup for a
    // valid T never returns null. That guarantee is enforced here in one place
    // (static_assert for an invalid T at compile time, assert for a missing
    // registration at runtime) so call sites can dereference the result without
    // repeating null checks.
    template<typename T>
    static T* Get() {
        if constexpr (std::is_base_of_v<IAppContextUnit, T>) {
            T* service = App()->contextLocator.GetService<T>();
            assert(service != nullptr && "Requested editor service is not registered in AppContext");
            return service;
        } else if constexpr (std::is_base_of_v<IGameContextUnit, T>) {
            T* service = Game()->contextLocator.GetService<T>();
            assert(service != nullptr && "Requested game service is not registered in GameContext");
            return service;
        } else {
            static_assert(std::is_base_of_v<IAppContextUnit, T> || std::is_base_of_v<IGameContextUnit, T>,
                          "Contexts::Get<T> requires T to derive from IAppContextUnit or IGameContextUnit");
            return nullptr;
        }
    }

private:
    // The two contexts, through functions rather than the statics themselves:
    // Get<T> is compiled into whichever image calls it, and a function the
    // runtime exports reaches the runtime's one copy from any of them, where a
    // static data member would need importing as data (windows-port.md D2).
    static AppContext* App();
    static GameContext* Game();

    static AppContext* _APP;
    static GameContext* _GAME;
};
