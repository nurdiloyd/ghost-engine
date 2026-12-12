#pragma once

class ServiceLocator;

class IContextUnit {
public:
    virtual ~IContextUnit() = default;
    virtual void Bind() {}
    virtual void Update() {}
    virtual void Shutdown() {}
};
