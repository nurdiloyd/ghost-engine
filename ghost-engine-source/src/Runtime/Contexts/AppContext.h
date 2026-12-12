#pragma once
#include "Contexts/AContext.h"

#include "Infrastructure/ServiceLocator.h"

// Everything the application owns that is not the game: the window, the clock,
// the platform shell, the log and the audio device.
//
// It registers the runtime's own services and nothing else. Whoever is running —
// the editor, or a player built from a game project — adds its services to
// `contextLocator` after Contexts::CreateContexts() and before
// Contexts::ActivateContexts(), which is what keeps the runtime free of the
// editor it used to be named after.
class AppContext : public AContext {
public:
    AppContext();
    ~AppContext() override = default;

    void Activate() override;
    void Update() override;
    void Deactivate() override;

    ServiceLocator contextLocator;
};
