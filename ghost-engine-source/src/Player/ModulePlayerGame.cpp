// The player an editor-built project ships as (every-project-native.md D9): a
// player with no game linked into it, which opens the game's module from its
// own bundle.
//
// PlayerMain resolves GhostCreateGame at link time. A game project's own
// player links its game there; this one answers with whatever module the
// project inside its bundle names. An export copies this application, puts
// the project's manifest and data in its Constants::PlayerResourcesSubdir
// under project/ (Constants::BundledProjectDir) and its built module in its
// Constants::PlayerModulesSubdir (Constants::BundleModulesDir), and on macOS
// signs the result — so exporting needs no build of a player, only the module
// the editor already built. On macOS that is GhostPlayer.app with
// Contents/Resources and Contents/PlugIns; on Windows the GhostPlayer folder,
// GhostPlayer.exe with Resources/ and PlugIns/ beside it.
//
// The module leaves the engine's symbols for dyld to bind, or on Windows links
// the runtime's import library, and this application carries the runtime they
// bind to, as the editor does.

#include "Contexts/Game/GameLoader.h"
#include "Contexts/Game/IGame.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/TextureCompression.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <memory>

#ifdef _WIN32
// A laptop with two graphics cards starts a program on the weak one unless it
// says otherwise, and these two words, read from the executable itself by
// NVIDIA's driver and by AMD's, are how it does.
extern "C"
{
    __declspec(dllexport) unsigned long NvOptimusEnablement = 1;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

extern "C" IGame* GhostCreateGame()
{
    // The module is what the export shipped: nobody builds another over it.
    GameLoader::OpenModulesInPlace();
    std::error_code error;
    std::filesystem::path projectDirectory = std::filesystem::absolute(Constants::BundledProjectDir, error);
    // The project's images, encoded by the export (E87), lie beside it.
    std::filesystem::path shippedTextures =
        std::filesystem::absolute(Constants::BundledTextureCacheDir, error);
    if (std::filesystem::is_directory(shippedTextures, error))
    {
        TextureCompression::SetShippedDirectory(shippedTextures.string());
    }
    std::ifstream manifestIn(projectDirectory / "project.json");
    nlohmann::json manifest = nlohmann::json::parse(manifestIn, nullptr, false);
    std::string module =
        (manifest.is_object() && manifest.contains("module") && manifest["module"].is_string())
            ? manifest["module"].get<std::string>()
            : std::string();
    if (module.empty())
    {
        LogService::Log("[Player] This application carries no project naming a module.");
        return nullptr;
    }

    std::filesystem::path modulePath =
        std::filesystem::path(Constants::BundleModulesDir()) / Constants::ModuleFileName(Constants::ModuleStemOf(module));
    std::unique_ptr<IGame> game = GameLoader::CreateGame(modulePath.string(), projectDirectory.string());
    if (game == nullptr)
    {
        LogService::Log("[Player] The game's module could not be opened: " + modulePath.string());
    }
    return game.release();
}
