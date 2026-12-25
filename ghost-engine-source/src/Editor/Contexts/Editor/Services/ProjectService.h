#pragma once

#include <chrono>
#include <string>
#include <vector>
#include <mutex>
#include "Contexts/Editor/Services/LocalDataService.h"
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/IAppContextUnit.h"

class ProjectService : public IAppContextUnit {
public:
    using SavedProject = LocalDataService::SavedProject;

    ProjectService();
    ~ProjectService() = default;

    void Bind() override;
    void Update() override;
    void Shutdown() override;

    std::string activeProjectId = "";
    std::string activeProjectTitle = "";
    // Where the active project's files are. Every project has a directory;
    // this is empty only while no project is active.
    std::string activeProjectDirectory = "";
    // The module the project names (ResolveModulePath finds it). Carried so
    // that saving a project writes it back: a manifest that lost this on the
    // way out would stop naming the game that runs it.
    std::string activeProjectModule = "";
    // How the active project builds an application of itself, and what that
    // build leaves behind. Carried for the same reason the module is: a save
    // must not strip what the manifest said.
    std::vector<std::string> activeProjectBuild;
    std::string activeProjectProduct = "";
    // The manifest's "optimization" (SavedProject::optimization), carried for
    // the builder and for the same reason.
    std::string activeProjectOptimization = "";
    std::vector<SavedProject> savedProjects;
    std::mutex projectMutex;

    void SaveCurrentProject();

    // The most characters a project's title may have (UTF-8 code points, not
    // bytes, so a Turkish letter counts once).
    static constexpr std::size_t MaxTitleCharacters = 24;
    // The title cut to its first MaxTitleCharacters, never inside a character
    // and with nothing added to say it was cut.
    static std::string LimitTitle(const std::string& title);

    // What a game is called and shown as, which the Project Settings popup and
    // set_project_settings change: the open project's title and its manifest's
    // "version", "company" and "icon" (LocalDataService::GameDetails).
    struct GameSettings
    {
        std::string title;
        int version = 0;
        std::string company;
        // As ReadGameSettings gives it, a path in the project. Given back
        // changed: empty takes the icon away, and another file's path, whole
        // or in the project, makes that one the icon.
        std::string icon;
    };
    static constexpr std::size_t MaxCompanyCharacters = 64;
    GameSettings ReadGameSettings();
    // Writes them into the open project's manifest. An icon in the project is
    // named where it is; one from elsewhere is copied, and a picture is made
    // into one, as assets/icon.ico. False with the reason, a sentence, and
    // nothing is changed.
    bool ChangeGameSettings(GameSettings settings, std::string& outReason);

    // Moves the project in that directory to the system's trash (the Trash, the
    // Recycle Bin) and drops it from the
    // list (one-project-shape.md D2a). A project the system would not move
    // stays listed, with the reason in the log.
    void DeleteProject(const std::string& projectDirectory);

    // Persist whatever is in the active slot, move it into savedProjects and
    // leave the active slot empty.
    void StashActiveProject();
    // Make the project savedProjects[index] names the active one (stashing the
    // current one first) and remove it from savedProjects. What becomes active
    // is read from its directory now, not the entry the list held, so it is the
    // same files the game is about to load. Returns false when the index is out
    // of range, or when the directory no longer holds a project — which drops
    // the entry. Callers still have to rebuild the 3D scene afterwards.
    bool OpenProject(size_t index);
    // Start an empty project in the active slot, stashing whatever was there.
    // Its directory is made in Constants::ProjectsDir(), written and listed
    // now, like any project's from the moment it exists, with the template's
    // game in it (ProjectFiles) and a scene holding a Main Camera.
    void CreateProject(const std::string& title);
    // The same project made, written and listed, but not opened here: its
    // directory, or "" when none could be made. A window's shell makes a new
    // project this way for the tab that is to open it (editor-tabs-shell.md
    // D10).
    std::string MakeProject(const std::string& title);

    // Where the active project's files live, or empty when no project is
    // active. This is what a game is handed to load itself from and save
    // itself into.
    std::string ActiveProjectDirectory();
    // The active project's id, as its manifest names it; empty with none.
    std::string ActiveProjectId();
    // Where the editor's Play keeps the active project's saves (E7, E7a):
    // Constants::GameSavesDir by its manifest's title, the folder its
    // development exports share ("<name>-dev"), or by its id in an editor
    // that keeps its saves apart; empty with no project.
    std::string ActiveGameSavesDirectory();

    // Where a project's module is, as a path GameLoader can open, for a project
    // that builds itself (its manifest's `build`): the file its manifest
    // names, beside the manifest. A project the editor builds is opened from
    // the module cache instead (ProjectBuilder).
    static std::string ResolveModulePath(const std::string& projectDirectory, const std::string& module);
    static std::string ModulePathOf(const SavedProject& project);
    std::string ActiveProjectModulePath();


    // Open a project by its own path, from anywhere on disk. Lists it, loads
    // the game module it names, and makes it active. False when the path holds
    // no project.
    bool OpenProjectAt(const std::string& projectDirectory);

    // Rebuild savedProjects from the project list
    // (Constants::KnownProjectsFile), the one place every project is named,
    // leaving out the active project. Main thread. Update calls it again
    // whenever another editor sharing the data folder has written the list.
    void ReloadProjects();

    // Whether the active project's code may run (native-behaviours.md D6), by
    // the hashes of its source tree (ProjectBuilder::SourceTreeHash). A
    // project runs only code recorded as trusted beside its path in the
    // project list — what the user said yes to, or what this editor wrote —
    // so code that came with the folder, or changed in it behind the editor's
    // back, is asked about first. Takes the lock itself.
    bool IsActiveCodeTrusted(const std::vector<std::string>& sourceHashes);

    // Records that code as trusted for the active project.
    void TrustActiveCode(const std::vector<std::string>& sourceHashes);

    // The same two for a project named by its directory (ActiveProjectDirectory
    // as it was): what the builder's worker asks about the project it builds,
    // which need not be the active one by the time it asks. Safe from any
    // thread; the project list is read and written under a lock
    // of its own, taken before projectMutex wherever both are held.
    static bool IsCodeTrusted(const std::string& projectDirectory, const std::vector<std::string>& sourceHashes);
    static void TrustCode(const std::string& projectDirectory, const std::vector<std::string>& sourceHashes);

private:
    // A new project's directory made, written and listed: CreateProject's and
    // MakeProject's. Takes no lock of projectMutex.
    SavedProject WriteNewProject(const std::string& requestedTitle);

    // All of these assume projectMutex is already held.
    SavedProject ActiveProjectLocked(const std::string& title) const;
    void StashActiveProjectLocked();
    void ActivateLocked(const SavedProject& project);
    void ClearActiveLocked();
    std::string ResolveActiveTitleLocked() const;

    // The project list's write time as last read, and when Update last
    // looked at it (main thread only).
    long long listSeenAt = 0;
    std::chrono::steady_clock::time_point listLookedAt;
};
