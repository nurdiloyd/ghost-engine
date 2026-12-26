#pragma once

#include "Infrastructure/ExecutablePath.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Paths the editor uses at runtime.
//
// Everything the user creates (projects, the execution log) lives
// under one user data directory that is resolved from the running executable, so
// a copied or exported bundle never depends on the machine it was built on.
// Asset paths stay relative on purpose: PlatformService chdirs into
// <bundle>/Contents/Resources at startup (the folder's Resources/ on Windows),
// which is where the build drops them.
class Constants
{
public:
    // The development build's data folder: the repository workspace itself,
    // its projects/ and work/ beside the exports/ it was built into.
    inline static const std::string WorkspaceDir = "ghost-engine-workspace";

    // The player the editor carries inside its own bundle and copies out when
    // a project it builds is exported (every-project-native.md D9): a player
    // with no game of its own, which opens the module in its PlugIns. Relative,
    // like every asset path here: PlatformService chdirs into the bundle's
    // Resources (PlayerResourcesSubdir).
#ifdef _WIN32
    inline static const std::string PlayerApp = "GhostPlayer";
#else
    inline static const std::string PlayerApp = "GhostPlayer.app";
#endif

    // The licenses of every library, font and icon that ships, which the
    // post-build copies into the editor's Resources and the player's, from
    // ghost-engine-source/THIRD_PARTY_NOTICES.txt.
    inline static const std::string ThirdPartyNoticesFile = "THIRD_PARTY_NOTICES.txt";

    // How an export of the player is laid out (windows-port.md D8): the name
    // it is given after the project's title, and where in it the project's
    // module and its manifest and data go. ModulePlayerGame reads through the
    // same two, so the exporter and the player cannot disagree.
#ifdef _WIN32
    inline static const std::string ExportedPlayerSuffix = "";
    inline static const std::string PlayerModulesSubdir = "PlugIns";
    inline static const std::string PlayerResourcesSubdir = "Resources";
#else
    inline static const std::string ExportedPlayerSuffix = ".app";
    inline static const std::string PlayerModulesSubdir = "Contents/PlugIns";
    inline static const std::string PlayerResourcesSubdir = "Contents/Resources";
#endif

    // What a Mac editor carries to export for 64-bit Windows (sands-engine.md
    // E11a), when its build found clang-cl, lld-link and the Windows SDK: the
    // Windows player folder — GhostPlayer.exe, the runtime DLL, the C++
    // runtime's DLLs and its resources — and the runtime's import library a
    // module for it links. Relative, like every asset path here. A Windows
    // export made on a Mac is laid out as one made on Windows is.
    inline static const std::string WindowsPlayerDir = "windows-x64/GhostPlayer";

    // A dev export's line in the manifest its player carries, "exportKind":
    // "dev" (ExportSettings::WriteManifest), which names its data folder
    // (UseGameDataFolder). It is the dev one that is marked: a player that
    // finds none is a shipping one.
    inline static const std::string ExportKindKey = "exportKind";
    inline static const std::string DevelopmentExportKind = "dev";

    // The runtime a dev export with the agent server ("agentServer",
    // ExportSettings) carries in place of the player's own
    // (drive-exports.md M3, D1 b): the same sources with the agent server and
    // its token, under the same file name. A Release Mac editor carries the
    // macOS one, which its player lacks (a Debug editor's player carries it
    // already); a Mac that exports for Windows carries the Windows one. Where
    // it goes in an export: PlayerRuntimeSubpath, WindowsPlayerRuntimeSubpath.
    inline static const std::string DevelopmentRuntimeFile = "development-runtime/libghost-engine-runtime.dylib";
    inline static const std::string WindowsDevelopmentRuntimeFile =
        "windows-x64/development-runtime/ghost-engine-runtime.dll";
#ifdef _WIN32
    inline static const std::string PlayerRuntimeSubpath = "ghost-engine-runtime.dll";
#else
    inline static const std::string PlayerRuntimeSubpath = "Contents/Frameworks/libghost-engine-runtime.dylib";
#endif
    inline static const std::string WindowsPlayerRuntimeSubpath = "ghost-engine-runtime.dll";
    inline static const std::string WindowsSdkLibDir = "windows-x64/sdk/lib";
    // The shipping Windows runtime's debug information (its .pdb), which an
    // export lays beside itself with the player's and the module's
    // (sands-engine.md E11); the development runtime's is beside its DLL.
    inline static const std::string WindowsSymbolsDir = "windows-x64/symbols";
    inline static const std::string WindowsPlayerModulesSubdir = "PlugIns";
    inline static const std::string WindowsPlayerResourcesSubdir = "Resources";

    // A module's file is its stem and this platform's extension
    // (windows-port.md D4): ModuleFileName is the one place a name is formed.
#if defined(_WIN32)
    inline static const std::string ModuleExtension = ".dll";
#elif defined(__APPLE__)
    inline static const std::string ModuleExtension = ".dylib";
#else
    inline static const std::string ModuleExtension = ".so";
#endif

    static std::string ModuleFileName(const std::string& stem)
    {
        return stem + ModuleExtension;
    }

    // The stem of a module name a manifest from before stems gives as a file
    // ("cities.dylib" is "cities"), on any platform; a stem is its own.
    static std::string ModuleStemOf(const std::string& moduleName)
    {
        for (const char* extension : {".dylib", ".dll", ".so"})
        {
            std::string ending(extension);
            if (moduleName.size() > ending.size() &&
                moduleName.compare(moduleName.size() - ending.size(), ending.size(), ending) == 0)
            {
                return moduleName.substr(0, moduleName.size() - ending.size());
            }
        }
        return moduleName;
    }

    // The stem of the one module the engine names: what a project made from
    // the template builds.
    inline static const std::string ProjectGameModule = "game";

    // What building a module leaves beside it, on any platform: the library,
    // its debug symbols, an import library and the linker's leftovers. A file
    // like this is build output, never a project's data.
    static bool IsModuleArtefact(const std::filesystem::path& path)
    {
        std::string extension = path.extension().string();
        for (char& character : extension)
        {
            if (character >= 'A' && character <= 'Z')
            {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
        return extension == ".dylib" || extension == ".dll" || extension == ".so" || extension == ".pdb" ||
               extension == ".lib" || extension == ".exp" || extension == ".ilk" || extension == ".obj";
    }

    // The PlugIns of the running bundle (PlayerModulesSubdir), beside the
    // Resources PlatformService chdirs into: where an exported player finds
    // the project's module.
    static std::string BundleModulesDir()
    {
        return (std::filesystem::current_path() / ".." / "PlugIns").lexically_normal().string();
    }

    // Where a player looks for the project it was shipped with, inside its own
    // Resources. An export writes the project's manifest and data in here,
    // which is what makes the copied application that project rather than an
    // empty one.
    inline static const std::string BundledProjectDir = "project";
    // Beside it, the project's models' images block compressed by the
    // export (sands-engine.md E87), a file each as TextureCacheDir keeps
    // them, which the player reads before it encodes anything itself.
    inline static const std::string BundledTextureCacheDir = "texture-cache";
    // And the programs the editor drew the game with, a file each as
    // GLProgram remembers them, which the player's first start compiles
    // behind its splash (GLProgram::BeginWarmUp).
    inline static const std::string BundledGlProgramsDir = "gl-programs";

    // The headers a project's own module is compiled against
    // (every-project-native.md D3): what `ghost-engine-api` names in the
    // engine's build — the runtime's, glad's, EnTT, nlohmann_json, glm and
    // miniaudio, and no GUI's (game-ui.md D1) — copied into the editor's
    // Resources by the build, in `include/` beneath this. Relative, like every
    // asset path here.
    inline static const std::string ProjectSdkDir = "sdk";

    // The files every project the editor makes starts from — a game that is
    // the engine's world (SceneGame) — copied into the editor's Resources by
    // the build from ghost-engine-source/templates/. Relative, like every
    // asset path here.
    inline static const std::string ProjectTemplateDir = "templates/scene-game";

    // The module a project made from that template builds into
    // (ProjectBuilder) is ProjectGameModule above, as its manifest names it.

    // UI Icons
    // The face a TextRenderer is drawn in: the runtime's own copy of the one
    // the editor's panels use, so the world and the panels agree, but loaded by
    // the runtime's text package and not by the editor's GUI (ui-objects.md
    // D8).
    inline static const std::string WorldFont = "ghost-engine-source/assets/fonts/GoogleSansFlex_9pt-Regular.ttf";
    inline static const std::string IconNewProject = "ghost-engine-source/assets/icons/icon-new-35.png";
    // Drawn for the editor by assets/make-folder-icon.py.
    inline static const std::string IconOpenProject = "ghost-engine-source/assets/icons/icon-folder-1.png";
    inline static const std::string IconDeleteProject = "ghost-engine-source/assets/icons/icon-delete-12.png";
    inline static const std::string IconHome = "ghost-engine-source/assets/icons/icon-home-2.png";
    inline static const std::string IconAgentCursor = "ghost-engine-source/assets/icons/icon-cursor-2.png";
    inline static const std::string IconAgentCursorShadow = "ghost-engine-source/assets/icons/icon-cursor-2-shadow.png";
    inline static const std::string IconSettings = "ghost-engine-source/assets/icons/icon-settings-1.png";
    inline static const std::string IconAdjust = "ghost-engine-source/assets/icons/icon-adjust-4.png";
    inline static const std::string IconPlay = "ghost-engine-source/assets/icons/icon-play-1.png";
    inline static const std::string IconMove = "ghost-engine-source/assets/icons/icon-move-1.png";
    inline static const std::string IconRotate = "ghost-engine-source/assets/icons/icon-rotate-3.png";
    inline static const std::string IconScale = "ghost-engine-source/assets/icons/icon-scale-1.png";
    inline static const std::string IconStop = "ghost-engine-source/assets/icons/icon-stop-1.png";
    inline static const std::string IconPause = "ghost-engine-source/assets/icons/icon-pause-1.png";
    inline static const std::string IconSoundOn = "ghost-engine-source/assets/icons/icon-sound-on.png";
    inline static const std::string IconSoundOff = "ghost-engine-source/assets/icons/icon-sound-off.png";
    inline static const std::string IconChat = "ghost-engine-source/assets/icons/icon-send-2.png";
    inline static const std::string IconExport = "ghost-engine-source/assets/icons/icon-export-1.png";
    inline static const std::string IconCopy = "ghost-engine-source/assets/icons/icon-copy-3.png";
    // A Hierarchy row's children, folded away and shown (scene-objects.md M1).
    inline static const std::string IconChevronRight = "ghost-engine-source/assets/icons/icon-chevron-right.png";
    inline static const std::string IconChevronDown = "ghost-engine-source/assets/icons/icon-chevron-down.png";
    // The game's gizmos (sands-engine.md E53), as Unity's Gizmos button: a
    // triangle, a square and a circle.
    inline static const std::string IconGizmos = "ghost-engine-source/assets/icons/icon-new-7.png";
    // A cube in wireframe: Jolt's drawing of the physics bodies (toggle_physics_debug).
    inline static const std::string IconPhysicsDebug = "ghost-engine-source/assets/icons/icon-physics-1.png";
    // The top bar's modelling panel (modelling-pipeline.md M4): a cube.
    inline static const std::string IconModelling = "ghost-engine-source/assets/icons/icon-new-5.png";

    // The directory every user owned file is written to. Resolved once, on the
    // first call, and created if it does not exist yet.
    static const std::string& UserDataDir()
    {
        static const std::string userDataDirectory = ResolveUserDataDirectory();
        return userDataDirectory;
    }

    // What the editor writes for itself beside the user's own files — its
    // log, its builds, the theme, the project list, its agent
    // port, the saves of a Play that keeps them apart (KeepsGameSavesApart),
    // the requests it hands curl, run_export's folders and the scripts'
    // screenshots — so that the top of UserDataDir holds only the projects
    // New Project made.
    // A shipped game's folder keeps its own layout (logs/, saves/).
    static std::string WorkDir()
    {
        return UserDataDir() + "/work";
    }

    static std::string ProjectsDir()
    {
        return UserDataDir() + "/projects";
    }

    // Every project there is, by its directory, with the behaviour sources
    // each may run: the ones New Project made in ProjectsDir() and the ones
    // opened by path alike. Nothing else names a project.
    static std::string KnownProjectsFile()
    {
        return WorkDir() + "/projects.json";
    }

    // Where the modules the editor builds out of projects are kept, each in a
    // directory named by what it was built from (ProjectBuilder), and where
    // GameLoader puts the copy it opens of a module rebuilt at a path it had
    // already opened. In the user's data for the same reason the behaviour
    // cache is: the only module the editor builds and loads for a project is
    // one it built itself.
    static std::string ModuleCacheDir()
    {
        return WorkDir() + "/module-cache";
    }

    // Where a project's textures are kept block compressed once they were
    // encoded (sands-engine.md E65d), a file each named by what it was
    // encoded from, so a load after the first reads them instead of decoding
    // and encoding again. Shared by every project of this workspace or
    // player: the same image encodes the same.
    static std::string TextureCacheDir()
    {
        return WorkDir() + "/texture-cache";
    }

    // Where view_model copies a model it shows before it is placed
    // (modelling-pipeline.md M3 b), an asset root of the editor's own, so a
    // model is looked at in the scene with nothing written into the project.
    static std::string ModelViewDir()
    {
        return WorkDir() + "/model-view";
    }

    // The agent server's port for this workspace: one number in a text file.
    // Every checkout has a workspace of its own, so a worktree that names a
    // port here runs an editor that agents can reach beside the main
    // checkout's. run-debug.sh writes it (dev.py run on Windows); without it
    // the port is 9090.
    static std::string AgentPortFile()
    {
        return WorkDir() + "/agent-port";
    }

    // Where every application with a listening agent server says so, one
    // <pid>.json each (drive-exports.md M1): a folder per user, the same for
    // every checkout, editor and game, whatever folder each keeps its own data
    // in, so an agent can find all of them in one place.
    static std::string AgentEndpointsDir()
    {
        return (ApplicationSupportDirectory("Ghost Engine") / "agents").string();
    }

    // The editor's colours that differ from where they start (Theme.h,
    // Home's settings popup). Absent while none does.
    static std::string ThemeFile()
    {
        return WorkDir() + "/theme.json";
    }

    // A shipped game keeps everything it writes, its saves and its log, in a
    // folder of its own named for it (sands-engine.md E7, D13): the player
    // names it from its manifest's title before anything asks for
    // UserDataDir, and a call after that changes nothing. A dev export's
    // (ExportKindKey, whichever runtime it carries) is the one the editor's
    // Play keeps the project's saves in, "<name>-dev" (E7a, D18), so it goes
    // on from the game the developer played and never touches a player's
    // saves; a prod one's is "<name>". The editor never calls it and keeps
    // "Ghost Engine".
    static void UseGameDataFolder(const std::string& title, bool isDevelopment)
    {
        GameDataFolderName() = GameFolderName(title, isDevelopment);
        if (isDevelopment && !IsDataDirectoryGiven())
        {
            CopyFormerGameData(ApplicationSupportDirectory(LegalFolderName(title)),
                               ApplicationSupportDirectory(GameDataFolderName()));
        }
    }

    // The folder a game's data is kept in, named for its title (E7a, D18):
    // the title made a legal folder name, in lower case with a dash for each
    // space, and "-dev" after it for a development build's, so "Desert
    // Sweepers" keeps "desert-sweepers" and "desert-sweepers-dev". Only
    // ASCII letters are lowered.
    static std::string GameFolderName(const std::string& title, bool isDevelopment)
    {
        std::string name = LegalFolderName(title);
        for (char& character : name)
        {
            if (character == ' ')
            {
                character = '-';
            }
            else if (character >= 'A' && character <= 'Z')
            {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
        return isDevelopment ? name + "-dev" : name;
    }

    // A name made a legal folder on every system the engine runs on: what
    // NTFS refuses and control characters become '-', and leading and
    // trailing spaces and dots go. Empty becomes "Ghost Engine Game".
    static std::string LegalFolderName(const std::string& name)
    {
        std::string legal;
        for (char character : name)
        {
            bool isRefused = static_cast<unsigned char>(character) < 32 ||
                             std::string("<>:\"/\\|?*").find(character) != std::string::npos;
            legal += isRefused ? '-' : character;
        }
        size_t first = legal.find_first_not_of(" .");
        size_t last = legal.find_last_not_of(" .");
        legal = (first == std::string::npos) ? std::string() : legal.substr(first, last - first + 1);
        return legal.empty() ? std::string("Ghost Engine Game") : legal;
    }

    // Where the editor's Play keeps a project's saves (E7, D15, E7a, D18): the
    // saves/ of the folder the project's development exports keep their data
    // in, "<name>-dev" by its title, so a game played in the editor goes on in
    // a development export and back, never in the project, and kept from one
    // Play to the next until clear_game_saves. An editor that keeps its saves
    // apart (KeepsGameSavesApart) keeps them beside its own data, by the
    // project's id, as every editor did before (D14). UTF-8, as GameHost reads
    // it. The first time, the saves its Play kept beside its data are moved
    // there (MoveFormerGameSaves).
    static std::string GameSavesDir(const std::string& projectId, const std::string& title)
    {
        std::filesystem::path formerDirectory = FormerGameSavesDir(projectId);
        if (KeepsGameSavesApart())
        {
            return formerDirectory.u8string();
        }

        std::filesystem::path savesDirectory = ApplicationSupportDirectory(GameFolderName(title, true)) / "saves";
        MoveFormerGameSaves(formerDirectory, savesDirectory);
        return savesDirectory.u8string();
    }

    // Whether this editor keeps its games' saves beside its own data rather
    // than in the folders its projects' development exports share (E7a): one
    // started with a data folder of its own (GHOST_DATA_DIR: an editor window
    // of an agent's, dev.py open), and the development build of a git
    // worktree, which another session drives, so neither reads nor clears the
    // saves the developer plays.
    static bool KeepsGameSavesApart()
    {
        if (IsDataDirectoryGiven())
        {
            return true;
        }

        std::filesystem::path bundlePath = BundlePath();
        if (bundlePath.empty() || !IsDevelopmentBundle(bundlePath))
        {
            return false;
        }

        // A worktree's checkout has a .git FILE that names the repository's;
        // the main checkout has the folder itself.
        std::filesystem::path checkoutDirectory = DevelopmentCheckoutDirectory(bundlePath);
        std::error_code checkError;
        return !checkoutDirectory.empty() &&
               std::filesystem::is_regular_file(checkoutDirectory / ".git", checkError);
    }

    // Whether whoever started this process gave it a data folder of its own
    // (GHOST_DATA_DIR): run_export does, and an editor window of an agent's.
    static bool IsDataDirectoryGiven()
    {
        const char* givenDirectory = std::getenv("GHOST_DATA_DIR");
        return givenDirectory != nullptr && givenDirectory[0] != '\0';
    }

    // Where a player keeps its game's saves: its own data folder's saves/.
    static std::string PlayerSavesDir()
    {
        return UserDataDir() + "/saves";
    }

    // The git branch the editor was built from, as its build wrote it into
    // its resources (write-build-branch.cmake), the shipping editor's too;
    // empty outside a bundle, or when git could not say.
    static std::string BuildBranch()
    {
        if (BundlePath().empty())
        {
            return {};
        }

        std::ifstream branchFile(BundleResourcesPath() / "build-branch.txt");
        std::string branchLine;
        if (!branchFile || !std::getline(branchFile, branchLine))
        {
            return {};
        }
        while (!branchLine.empty() && (branchLine.back() == '\r' || branchLine.back() == ' '))
        {
            branchLine.pop_back();
        }
        return branchLine;
    }

    // The engine's build number, version.txt's first line as the build that
    // made this bundle wrote it into its resources (bump-version.cmake,
    // bump-version.sh; export.sh for an export): the number its name carries,
    // read once. Empty outside a bundle, or when the file is missing or holds
    // anything but a whole number.
    static std::string BuildVersion()
    {
        static const std::string buildVersion = []()
        {
            std::filesystem::path resourcesPath = BundleResourcesPath();
            if (resourcesPath.empty())
            {
                return std::string();
            }

            std::ifstream versionFile(resourcesPath / "build-version.txt");
            std::string versionLine;
            if (!versionFile || !std::getline(versionFile, versionLine))
            {
                return std::string();
            }
            while (!versionLine.empty() && (versionLine.back() == '\r' || versionLine.back() == ' '))
            {
                versionLine.pop_back();
            }
            bool isWholeNumber = !versionLine.empty() &&
                                 versionLine.find_first_not_of("0123456789") == std::string::npos;
            return isWholeNumber ? versionLine : std::string();
        }();
        return buildVersion;
    }

    // A bundle's own resources: Contents/Resources on macOS, Resources beside
    // the executable on Windows. PlatformService makes it the working folder,
    // but only once the contexts exist; this is for before. Empty outside a
    // bundle.
    static std::filesystem::path BundleResourcesPath()
    {
        std::filesystem::path bundle = BundlePath();
        if (bundle.empty())
        {
            return {};
        }
#if defined(_WIN32)
        return bundle / "Resources";
#else
        return bundle / "Contents" / "Resources";
#endif
    }

    static std::string LogFile()
    {
        // The editor's in WorkDir, a shipped game's in its own folder's logs/.
        std::filesystem::path logDirectory = GameDataFolderName().empty()
                                                 ? std::filesystem::path(WorkDir()) / "logs"
                                                 : std::filesystem::path(UserDataDir()) / "logs";
        std::error_code createError;
        std::filesystem::create_directories(logDirectory, createError);
        return (logDirectory / "engine_execution.log").string();
    }

private:
    // The runtime's one copy (ExecutablePath.h), never a static here.
    static std::string& GameDataFolderName()
    {
        return ProcessDataFolderName();
    }

    // The Debug configuration builds "GE <build number> - Dev.app"
    // (see the engine CMakeLists and bump-version.sh) — on Windows the folder
    // "GE <build number> - Dev" — and carrying this in the name is
    // what marks a bundle as the development build.
    inline static const std::string DevelopmentBundleMarker = " - Dev";

    // The running .app bundle, empty when the executable is not inside one. On
    // Windows the application is the folder the executable sits in.
    static std::filesystem::path BundlePath()
    {
#if defined(_WIN32)
        return ExecutablePath().parent_path();
#elif defined(__APPLE__)
        std::filesystem::path executablePath = ExecutablePath();
        if (executablePath.empty())
        {
            return {};
        }

        std::string executableString = executablePath.string();
        size_t bundlePosition = executableString.find(".app/Contents/MacOS");
        if (bundlePosition == std::string::npos)
        {
            return {};
        }

        return std::filesystem::path(executableString.substr(0, bundlePosition) + ".app");
#else
        return {};
#endif
    }

    static bool IsDevelopmentBundle(const std::filesystem::path& bundlePath)
    {
        // Not a suffix check: the build number follows the marker in the name.
        return bundlePath.stem().string().find(DevelopmentBundleMarker) != std::string::npos;
    }

    // The repository workspace the development build was built for: the one its
    // resources name (the build writes development-workspace.txt there, since
    // the bundle itself is moved to the checkout's ghost-engine-workspace/export), else the one found by walking
    // up from the bundle. Empty when neither is there.
    static std::filesystem::path DevelopmentWorkspaceDirectory(const std::filesystem::path& bundlePath)
    {
        std::filesystem::path workspaceDirectory = NamedWorkspaceDirectory();
        std::error_code directoryError;
        if (!workspaceDirectory.empty() && std::filesystem::is_directory(workspaceDirectory, directoryError))
        {
            return workspaceDirectory;
        }

        return FindWorkspaceDirectory(bundlePath.parent_path());
    }

    // The checkout the development build was built in, the folder its
    // workspace is in, whether the workspace is there or not: a Windows
    // build lies in the checkout's archive/releases and keeps its data
    // elsewhere, so a fresh worktree has no workspace. Empty when neither
    // the build's resources nor the folders above the bundle name one.
    static std::filesystem::path DevelopmentCheckoutDirectory(const std::filesystem::path& bundlePath)
    {
        std::filesystem::path checkoutDirectory = NamedWorkspaceDirectory().parent_path();
        std::error_code directoryError;
        if (!checkoutDirectory.empty() && std::filesystem::is_directory(checkoutDirectory, directoryError))
        {
            return checkoutDirectory;
        }

        return FindWorkspaceDirectory(bundlePath.parent_path()).parent_path();
    }

    // The workspace the build wrote into the bundle's resources
    // (development-workspace.txt), there or not; empty when it names none.
    static std::filesystem::path NamedWorkspaceDirectory()
    {
        std::ifstream workspaceFile(BundleResourcesPath() / "development-workspace.txt");
        std::string workspaceLine;
        if (workspaceFile && std::getline(workspaceFile, workspaceLine))
        {
            return std::filesystem::path(workspaceLine);
        }
        return std::filesystem::path();
    }

    // The data folder a Windows development build names in its resources
    // (development-data.txt, written by the build), or empty where it names
    // none, a Mac's, whose data is its workspace.
    static std::filesystem::path DevelopmentDataDirectory()
    {
        std::ifstream dataFile(BundleResourcesPath() / "development-data.txt");
        std::string dataLine;
        if (dataFile && std::getline(dataFile, dataLine) && !dataLine.empty())
        {
            return std::filesystem::path(dataLine);
        }
        return std::filesystem::path();
    }

    // The repository workspace above a directory, found by walking up from it.
    static std::filesystem::path FindWorkspaceDirectory(std::filesystem::path directory)
    {
        while (!directory.empty())
        {
            if (directory.filename() == WorkspaceDir)
            {
                return directory;
            }

            std::filesystem::path parentDirectory = directory.parent_path();
            if (parentDirectory == directory)
            {
                break;
            }

            directory = parentDirectory;
        }

        return {};
    }

    // Anything that is not the development build keeps its data next to the user
    // instead of inside the bundle: an exported bundle is signed and read only, and
    // writing into it invalidates the signature. On Windows that is
    // %LOCALAPPDATA%\Ghost Engine, or a shipped game's own folder by its title
    // (UseGameDataFolder).
    static std::filesystem::path ApplicationSupportDirectory()
    {
        return ApplicationSupportDirectory(GameDataFolderName().empty() ? std::string("Ghost Engine")
                                                                        : GameDataFolderName());
    }

    // The user's application data folder by that name, wherever this
    // application keeps its own.
    static std::filesystem::path ApplicationSupportDirectory(const std::string& folder)
    {
#ifdef _WIN32
        std::filesystem::path localApplicationData = LocalApplicationDataDirectory();
        if (!localApplicationData.empty())
        {
            return localApplicationData / folder;
        }
#endif
        const char* homeDirectory = std::getenv("HOME");
        std::filesystem::path baseDirectory;
        if (homeDirectory != nullptr)
        {
            baseDirectory = std::filesystem::path(homeDirectory);
        }
        else
        {
            baseDirectory = std::filesystem::current_path();
        }

        return baseDirectory / "Library" / "Application Support" / folder;
    }

    static std::string ResolveUserDataDirectory()
    {
        // Whoever started this process may give it a folder of its own:
        // run_export does, so a test run of a game never touches the saves a
        // player of it keeps (drive-exports.md M2).
        if (IsDataDirectoryGiven())
        {
            const char* givenDirectory = std::getenv("GHOST_DATA_DIR");
            std::error_code givenError;
            std::filesystem::create_directories(givenDirectory, givenError);
            return std::filesystem::path(givenDirectory).string();
        }

        // The development build reads and writes the workspace it was built for,
        // so the projects already on disk stay where the developer left them. A
        // release bundle may sit anywhere too, which is why the name decides and
        // not the location. Never a game's player: a development export is
        // named "<title> - Dev" too, and one opened where it was exported,
        // inside the workspace, put its saves and its log at the workspace's
        // top (E7a).
        std::filesystem::path bundlePath = BundlePath();
        std::filesystem::path resolvedDirectory;
        if (!bundlePath.empty() && GameDataFolderName().empty() && IsDevelopmentBundle(bundlePath))
        {
            // A Windows development editor's is a folder of its own beside the
            // shipping one's, "Ghost Engine Dev" or "Ghost Engine Dev (<the
            // worktree>)", which its build names (development-data.txt; the
            // user's word, 2026-12-13); a Mac's is the workspace.
            resolvedDirectory = DevelopmentDataDirectory();
            if (resolvedDirectory.empty())
            {
                resolvedDirectory = DevelopmentWorkspaceDirectory(bundlePath);
                if (!resolvedDirectory.empty())
                {
                    MoveUpFormerDebugData(resolvedDirectory);
                }
            }
        }

        if (resolvedDirectory.empty())
        {
            resolvedDirectory = ApplicationSupportDirectory();
        }

        std::error_code createError;
        std::filesystem::create_directories(resolvedDirectory, createError);
        if (GameDataFolderName().empty())
        {
            MoveIntoWorkDirectory(resolvedDirectory);
        }

        return resolvedDirectory.string();
    }

    // A workspace from before kept its data in debug-data/: everything in it
    // is moved up into the workspace the first time a newer editor opens it
    // (MoveChildrenInto), and the project list's paths that named a
    // directory in it are rewritten to name where it went.
    static void MoveUpFormerDebugData(const std::filesystem::path& workspaceDirectory)
    {
        std::filesystem::path formerDirectory = workspaceDirectory / "debug-data";
        std::error_code listError;
        if (!std::filesystem::is_directory(formerDirectory, listError))
        {
            return;
        }

        MoveChildrenInto(formerDirectory, workspaceDirectory);

        // The list was in work/ or, older still, at the top; MoveIntoWorkDirectory
        // moves the latter after this.
        for (const std::filesystem::path& listPath :
             {workspaceDirectory / "work" / "projects.json", workspaceDirectory / "projects.json"})
        {
            RenameInFile(listPath, (formerDirectory / "").string(), (workspaceDirectory / "").string());
        }
    }

    // Everything in one directory moved into another: an entry the other
    // lacks is renamed into it, a directory both have is merged the same way,
    // and a file both have is left where it was (Finder's .DS_Store
    // dropped). The first goes once empty.
    static void MoveChildrenInto(const std::filesystem::path& fromDirectory, const std::filesystem::path& toDirectory)
    {
        // Listed first: a directory is not renamed out of while it is read.
        std::vector<std::filesystem::path> children;
        std::error_code listError;
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(fromDirectory, listError))
        {
            children.push_back(entry.path());
        }

        for (const std::filesystem::path& child : children)
        {
            std::filesystem::path target = toDirectory / child.filename();
            std::error_code statusError;
            if (!std::filesystem::exists(target, statusError))
            {
                std::error_code renameError;
                std::filesystem::rename(child, target, renameError);
            }
            else if (std::filesystem::is_directory(child, statusError) &&
                     std::filesystem::is_directory(target, statusError))
            {
                MoveChildrenInto(child, target);
            }
            else if (child.filename() == ".DS_Store")
            {
                // Finder's, remade wherever it shows a folder: not the user's.
                std::error_code removeError;
                std::filesystem::remove(child, removeError);
            }
        }

        std::error_code removeError;
        std::filesystem::remove(fromDirectory, removeError);
    }

    // Every place a file's text names one path, as it is and as JSON writes
    // it (a backslash doubled), named as the other.
    static void RenameInFile(const std::filesystem::path& filePath, const std::string& oldText,
                             const std::string& newText)
    {
        std::ifstream input(filePath, std::ios::binary);
        if (!input.is_open())
        {
            return;
        }

        std::stringstream contents;
        contents << input.rdbuf();
        input.close();
        std::string text = contents.str();
        bool changed = false;
        auto escape = [](const std::string& raw)
        {
            std::string escaped;
            for (char character : raw)
            {
                escaped += (character == '\\') ? std::string("\\\\") : std::string(1, character);
            }
            return escaped;
        };
        for (const auto& [from, to] : {std::make_pair(oldText, newText), std::make_pair(escape(oldText), escape(newText))})
        {
            size_t position = 0;
            while ((position = text.find(from, position)) != std::string::npos)
            {
                text.replace(position, from.size(), to);
                position += to.size();
                changed = true;
            }
        }

        if (changed)
        {
            std::ofstream output(filePath, std::ios::binary | std::ios::trunc);
            output << text;
        }
    }

    // An editor's data from before WorkDir kept these at its top: each is
    // moved into work/ the first time a newer editor opens the folder, so the
    // saves and the builds are where they were. One already in work/ is left,
    // and so is the old one beside it.
    static void MoveIntoWorkDirectory(const std::filesystem::path& dataDirectory)
    {
        static const char* const movedNames[] = {"agent-port",    "anthropic_api_key.txt", "export-runs",
                                                 "game-saves",    "logs",                  "module-cache",
                                                 "projects.json", "requests",              "screenshots",
                                                 "theme.json"};
        std::filesystem::path workDirectory = dataDirectory / "work";
        std::error_code createError;
        std::filesystem::create_directories(workDirectory, createError);
        for (const char* name : movedNames)
        {
            std::filesystem::path oldPath = dataDirectory / name;
            std::filesystem::path newPath = workDirectory / name;
            std::error_code existsError;
            if (std::filesystem::exists(oldPath, existsError) && !std::filesystem::exists(newPath, existsError))
            {
                std::error_code renameError;
                std::filesystem::rename(oldPath, newPath, renameError);
            }
        }
    }

    // Where every editor's Play kept a project's saves before E7a, and where
    // one that keeps them apart still does: beside its own data, by the
    // project's id (D14).
    static std::filesystem::path FormerGameSavesDir(const std::string& projectId)
    {
        return std::filesystem::path(WorkDir()) / "game-saves" / LegalFolderName(projectId);
    }

    // The saves an editor's Play kept beside its data, moved once into the
    // folder its Play keeps them in now, while that has none; copied where
    // they cannot be moved (another volume), the old ones then left as they
    // were.
    static void MoveFormerGameSaves(const std::filesystem::path& formerDirectory,
                                    const std::filesystem::path& savesDirectory)
    {
        std::error_code checkError;
        if (std::filesystem::exists(savesDirectory, checkError) ||
            !std::filesystem::is_directory(formerDirectory, checkError))
        {
            return;
        }

        std::error_code moveError;
        std::filesystem::create_directories(savesDirectory.parent_path(), moveError);
        std::filesystem::rename(formerDirectory, savesDirectory, moveError);
        if (moveError)
        {
            std::error_code copyError;
            std::filesystem::copy(formerDirectory, savesDirectory, std::filesystem::copy_options::recursive,
                                  copyError);
        }
    }

    // A development export's data from before E7a, in the folder named for
    // its title as it was ("Desert Sweepers"), copied once into its folder of
    // now ("desert-sweepers-dev") while that does not exist: its saves and
    // its display settings, so a tester's game goes on. Copied, not moved, so
    // a shipping build that keeps that folder later loses nothing.
    static void CopyFormerGameData(const std::filesystem::path& formerDirectory,
                                   const std::filesystem::path& dataDirectory)
    {
        std::error_code checkError;
        if (formerDirectory == dataDirectory || std::filesystem::exists(dataDirectory, checkError) ||
            !std::filesystem::is_directory(formerDirectory, checkError))
        {
            return;
        }

        std::error_code copyError;
        std::filesystem::create_directories(dataDirectory, copyError);
        if (std::filesystem::is_directory(formerDirectory / "saves", checkError))
        {
            std::filesystem::copy(formerDirectory / "saves", dataDirectory / "saves",
                                  std::filesystem::copy_options::recursive, copyError);
        }
        if (std::filesystem::is_regular_file(formerDirectory / "display.json", checkError))
        {
            std::filesystem::copy_file(formerDirectory / "display.json", dataDirectory / "display.json", copyError);
        }
    }
};
