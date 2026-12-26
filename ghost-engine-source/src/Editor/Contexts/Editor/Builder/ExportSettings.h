#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

// What a project puts into each of its two exports, dev and prod, as its
// manifest says it. The engine makes no difference between the two of its
// own: a project whose manifest says nothing gets two exports of the same
// files and the same module, told apart by the dev one's name (" - Dev", and
// " Dev" after the title of its window), its data folder ("-dev"), the DEV ribbon
// on its icon (DevRibbon) and the one line in its manifest that names it
// (WriteManifest).
//
// The manifest's "icon", "steamAppId" and "exportLeavesOut" are both exports'.
// What one of them has of its own is in "exports", each key optional:
//
//     "exports": {
//       "dev":  {"developerCode": true, "agentServer": true,
//                "steamAppId": 5973530, "icon": "art/game-dev.ico"},
//       "prod": {"leavesOut": ["assets/text/development"]}
//     }
//
// developerCode  the module is compiled with GHOST_DEVELOPMENT_GAME, as the
//                editor's Play always is (ProjectBuilder::Kind).
// agentServer    the player runs the development runtime, which an agent
//                drives with a token, and on Windows carries the agent's kit.
//                The dev export's alone: a player's game never listens.
// icon,
// steamAppId     in place of the manifest's own; null for none. An icon of the
//                dev export's own goes in as it is, without the DEV ribbon.
// leavesOut      paths left out beside "exportLeavesOut"'s.
//
// A key nobody knows stops the export, and so does the old
// "shippingLeavesOut": one passed over would hand a developer's file to
// players with nothing said.
struct ExportSettings
{
    bool compilesDeveloperCode = false;
    bool carriesAgentServer = false;
    // A .ico in the project; empty for the engine's. Whether it is this
    // export's own and not the manifest's.
    std::string icon;
    bool isOwnIcon = false;
    // As the manifest writes it, a number or its digits; null for no Steam.
    nlohmann::json steamAppId;
    // Relative to the project, a folder or a file, at any depth.
    std::vector<std::filesystem::path> leavesOut;
    // Those of `leavesOut` that are this export's own.
    std::vector<std::filesystem::path> ownLeavesOut;
    // Why nothing can be exported by this manifest; empty when it can.
    std::string problem;

    static ExportSettings Read(const std::filesystem::path& projectDirectory, bool isDevelopment);

    // What the export holds of its own, as the Export popup says it under its
    // button and export_project's popup command answers it: "Developer code",
    // "Agent server", "Steam app 5973530". Empty when nothing sets it apart.
    std::vector<std::string> Describe() const;

    // Writes the export's manifest: the project's, with this export's "icon"
    // and "steamAppId" in place, without "exports" — what the other one holds
    // is nobody's business who is handed this one — and, in a dev one,
    // "exportKind": "dev", which its player names its data folder by. False
    // with why.
    bool WriteManifest(const std::filesystem::path& projectDirectory, const std::filesystem::path& manifestPath,
                       bool isDevelopment, std::string& outReason) const;
};
