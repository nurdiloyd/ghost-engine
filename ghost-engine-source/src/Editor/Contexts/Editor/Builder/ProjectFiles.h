#pragma once

#include <string>

// What the editor writes into a project's directory so that the project is a
// game of its own (every-project-native.md D2, D6).
//
// A project is C++ in its own directory, built by the editor into its module:
// a `src/Game.cpp` whose Game is a SceneGame, each behaviour a file under
// `src/behaviours/`, and the scene's objects in scene.json naming the
// behaviours they run. This is where the first of those files come from, for
// a project New Project makes.
//
// The editor wrote these files, so the result is recorded as trusted
// (ProjectService::TrustCode) — but only when the project's code as it stood
// already was. A project whose code was waiting on the user is not made
// trusted by the editor adding to it.
//
// Main thread; reads and writes files only.
namespace ProjectFiles
{
    struct Outcome
    {
        // Whether the project's code was recorded as trusted afterwards.
        bool isTrusted = false;
        // Why something could not be written, empty when everything was.
        std::string problem;
    };

    // Makes the project in this directory a game built from `src/`: the
    // template's files where the project has none of its own (never over one
    // that is there). `module` is the one its manifest names, which the trust
    // hash covers.
    Outcome MakeGame(const std::string& projectDirectory, const std::string& module);
}
