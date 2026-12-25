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
    // otherwise (Sands G9c). A store that starts the game may know better:
    // the language its user chose for this game (SetStoreLanguage) comes
    // before the system's.
    static std::string PreferredLanguage();
    // A BCP 47 tag, said by the player before the game is made
    // (SteamPlatform); empty for none.
    static void SetStoreLanguage(const std::string& language);

private:
    void SetupWorkingDirectory();
};
