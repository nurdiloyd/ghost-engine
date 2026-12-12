#pragma once

#include "Behaviour/GhostBehaviour.h"

#include <string>

// The behaviours a game's module carries, as the engine reaches them
// (every-project-native.md D6).
//
// A project's behaviours are compiled into its own module with the rest of
// its game, and each one registers itself there under a name
// (GHOST_BEHAVIOUR). When the module makes its game it hands the list over
// (ghost::ModuleBehaviours), and this is what the scene finds an object's
// behaviour in, by the name its Behaviour component gives. Nothing is opened
// or closed here: the list lives in the game's module, which GameLoader keeps
// open for as long as the editor runs, so it outlives every instance made from
// it. What it asks in return is that every instance is destroyed through the
// registration that made it, by the code that knows its type.
//
// Main thread only, like the registry whose components hold the instances.
class BehaviourModule
{
public:
    // Takes the module's list, checks it was built against this
    // GhostBehaviour.h, and hands it the engine's half of the table. False,
    // with the reason, when the header does not match, and nothing is kept.
    bool Use(const ghost::ModuleBehaviours& behaviours, const ghost::HostApi* host, std::string& outProblem);

    bool IsLoaded() const
    {
        return isLoaded;
    }

    // How many behaviours the module registered.
    int Count() const;

    // The ghost::detail callback bits of the behaviour with this name, or -1
    // when the module has none by it.
    int CallbacksOf(const std::string& name) const;

    // A new instance of the behaviour with this name, or null when the module
    // has none. May throw: the behaviour's constructor runs here.
    ghost::Behaviour* Create(const std::string& name) const;

    // Through the registration that made it, whose delete matches its new.
    void Destroy(const std::string& name, ghost::Behaviour* behaviour) const;

private:
    const ghost::detail::BehaviourRegistration* Find(const std::string& name) const;

    bool isLoaded = false;
    const ghost::detail::BehaviourRegistration* first = nullptr;
};
