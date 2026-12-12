#pragma once
#include "../AContext.h"
#include "Infrastructure/ServiceLocator.h"

class GameContext : public AContext {
public:
    GameContext();
    ~GameContext() override = default;

    void Activate() override;
    void Update() override;
    void Deactivate() override;

public:
    ServiceLocator contextLocator;
};
