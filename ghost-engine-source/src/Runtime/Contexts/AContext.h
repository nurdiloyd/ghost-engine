#pragma once

class AContext {
public:
    virtual ~AContext() = default;

    virtual void Activate() = 0;
    virtual void Update() = 0;
    virtual void Deactivate() = 0;
};
