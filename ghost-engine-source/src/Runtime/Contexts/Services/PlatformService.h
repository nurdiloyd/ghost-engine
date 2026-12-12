#pragma once
#include "Contexts/IAppContextUnit.h"

#include <string>

class PlatformService : public IAppContextUnit {
public:
    PlatformService();
    ~PlatformService() override;

    void Bind() override;
    void Update() override;
    void Shutdown() override;

    // The language the person using the machine reads first, as the system
    // keeps it: a BCP 47 tag, "tr-TR" or "en-US", or "en" when the system
    // says none. What a game starts in before its own setting says
    // otherwise (Sands G9c).
    static std::string PreferredLanguage();

private:
    void SetupWorkingDirectory();
};
