#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#include "Contexts/Editor/Builder/ProjectBuilder.h"
#include "Contexts/Game/PictureCompleteness.h"

#include <nlohmann/json.hpp>

extern std::atomic<bool> g_isExporting;
extern std::atomic<float> g_exportProgress;
extern std::string g_exportStatus;
extern std::mutex g_exportMutex;

struct GLFWwindow;
class EditorUI;
class UIService;

#include "Contexts/Editor/UI/Scenes/AEditorUIScene.h"

// The export screen, for either kind of build a project has.
//
// A project whose manifest names a `build` argv is built by running it: the
// editor knows only what the manifest says, an argv to run in the project's
// directory and what to reveal when it finishes. A project the editor builds
// is shipped as the editor's own player with the project's module in it
// (every-project-native.md D9): the module built, GhostPlayer.app (the
// GhostPlayer folder on Windows) copied out of the editor's bundle, the
// project's manifest and data written into it, and on macOS the result signed.
class EditorUIExportScene : public AEditorUIScene {
public:
    EditorUIExportScene(EditorUI& in_ui);
    ~EditorUIExportScene() override;

    void DrawScene(int win_w, int win_h) override;

    // How an export ended, for export_project to answer with
    // (agent-tools.md M5). `run` counts the exports since the editor started,
    // so a command waits on its own and not on one before it.
    struct Outcome
    {
        int run = 0;
        bool isOver = true;
        bool succeeded = false;
        bool wasCancelled = false;
        std::string message;
        // What was made: the application, or what the manifest's build left.
        std::string path;
        uintmax_t bytes = 0;
        // macOS: codesign --verify --deep --strict passed on it.
        bool isSignatureVerified = false;
        // It is the dev one of the project's two exports (ExportSettings).
        bool isDevelopment = false;
        // It carries the development runtime: the agent server, with a token
        // (drive-exports.md M3).
        bool hasAgentServer = false;
        // A Windows export made on a Mac: the folder zipped beside it, to be
        // carried to a Windows PC whole, and its size.
        std::string archivePath;
        uintmax_t archiveBytes = 0;
    };
    static Outcome ReadOutcome();

    // Exports the active project, as the Export button does: the manifest's
    // build run on a worker, or the player, the module and the project put
    // together (StartModuleExport). The number of this export, 0 when one is
    // already running; one that cannot start is over at once, with why.
    // `revealWhenDone` shows the result in Finder or Explorer, which a hand
    // wants and an agent does not: it takes the user's focus. `target`
    // WindowsX64 exports for 64-bit Windows (sands-engine.md E11a) with the
    // Release Windows player the editor carries, the module built for it and
    // the project: on a Mac cross-built, with a zip of the folder; on Windows
    // in place of the Debug editor's own player, whose C runtime only the
    // Build Tools install.
    // `development` makes the dev one of the project's two exports, and false
    // the prod one. What each holds is the project's to say (ExportSettings),
    // and the same where it says nothing; the dev one is named
    // "<title> - Dev" so it never takes the prod one's place.
    int StartProjectBuild(bool revealWhenDone = true,
                          ProjectBuilder::Target target = ProjectBuilder::Target::Host,
                          bool development = IsDevelopmentDefault());

    // The Cancel button: the export stops at its next step and leaves nothing
    // half made. False when none is running.
    bool CancelExport();

    // Where an export of the project in `projectDirectory`, titled `title`,
    // for this machine lands: <project>/export/<title>.app on macOS, the
    // <title> folder on Windows, "<title> - Dev" for a dev one
    // (drive-exports.md M2, run_export), and "<title> <version>" before
    // that when the manifest has a "version" ("Desert Sweepers 12 - Dev").
    static std::filesystem::path HostExportPath(const std::string& projectDirectory, const std::string& title,
                                                bool development);
    // That application's own name, for `platform` as export_project names it,
    // of a game with that title and version (0 for none).
    static std::string ExportFileName(const std::string& title, int version, const std::string& platform,
                                      bool development);
    // The program to start in that application: its Contents/MacOS/GhostPlayer,
    // or its <title>.exe.
    static std::filesystem::path HostExportExecutable(const std::filesystem::path& application,
                                                      const std::string& title);

    // Whether an export is a dev one unless asked otherwise: in a Debug
    // editor, whose own player carries the agent server already, yes; in any
    // other, no (drive-exports.md M3).
    static bool IsDevelopmentDefault();
    // Why this editor cannot make that one of the active project's two exports
    // for `platform`, or empty: a manifest that says it wrongly
    // (ExportSettings::problem), a prod export of a Debug editor's own player,
    // which carries the server, or one that asks for the agent server where
    // this editor carries no development runtime for that platform. Looks at
    // files only.
    static std::string KindUnavailability(const std::string& platform, bool development);
    // Whether a dev export of the project in `projectDirectory` for `platform`
    // has the agent server, and so can be run and driven by run_export: its
    // manifest asks for it, or this editor's own player carries it anyway.
    static bool CarriesAgentServer(const std::string& projectDirectory, const std::string& platform);
    // The platforms an export is for, as export_project's `platform` and the
    // Export popup's choices name them: "macos" and "windows". HostPlatform
    // is this machine's, what an export is for when none is named.
    static const char* HostPlatform();
    // The build an export for `platform` is: this machine's, or the carried
    // Windows player's (sands-engine.md E11a) — "windows" on a Mac, and every
    // export on Windows when the editor carries that player.
    static ProjectBuilder::Target PlatformTarget(const std::string& platform);
    // Why this editor cannot export the active project for `platform`, or
    // empty when it can: a Mac export asked of Windows, and a Windows one of
    // a Mac that carries no Windows player, has no clang-cl, lld-link and
    // Windows SDK (DeveloperTools::LocateWindowsCross), or holds a project
    // whose own build command builds for this machine only. It looks at files
    // and runs nothing, so the main thread may ask it.
    static std::string PlatformUnavailability(const std::string& platform);

    // THE EXPORTS' HISTORY (project-flow.md M4 a). Each export that succeeds
    // leaves a line in <project>/export/history.json, beside the exports, in
    // the folder a project's git leaves out: {"version" (the manifest's, 0
    // when none), "platform", "development", "startedAt" and "finishedAt"
    // (Unix milliseconds), "bytes", "path", "manifestKey"}, oldest first, the
    // last fifty kept.
    static std::filesystem::path HistoryPath(const std::string& projectDirectory);
    // Its lines, oldest first; an empty array when there are none.
    static nlohmann::json ReadHistory(const std::string& projectDirectory);
    // The manifest but its "version", hashed: what a version stepped after an
    // export does not change.
    static std::string ManifestKey(const std::string& projectDirectory);
    // What changed since an export that began at `sinceMilliseconds`, under
    // `manifestKey`: "project.json" when the manifest's key differs, else the
    // first file the export carries (its code too, `exportLeavesOut` left
    // out) written after it, by its place in the project; "" when nothing
    // has. It walks the project, so a worker asks it.
    static std::string FindChangeSince(const std::string& projectDirectory, long long sinceMilliseconds,
                                       const std::string& manifestKey);

private:
    // Ships a project the editor builds: its module built (or taken from the
    // cache), the player copied to <project>/export/<title>.app (<title>/ on
    // Windows, and for Windows from a Mac as well), the module into its
    // PlugIns, the project's manifest and data into its Resources/project,
    // and the bundle signed ad hoc and verified on macOS; for Windows the
    // player named <title>.exe, its files checked (windows-port.md D8), and
    // from a Mac the folder zipped.
    void StartModuleExport(const ProjectBuilder::Project& project, const std::string& title, bool revealWhenDone,
                           bool development,
                           ProjectBuilder::Target target);

    // The programs the game is drawn with, for the export under way
    // (GLProgram::FilesOfProgramsInUse, Constants::BundledGlProgramsDir). The
    // export's screen stands where the game's picture did, so the game is
    // drawn under it, in the view a player shows, until its picture has
    // settled: one just opened has linked none of them yet. Once a frame, on
    // the main thread; the export's thread waits for them where it puts them
    // in (WaitForPrograms).
    void GatherPrograms(int windowWidth, int windowHeight);

    // The game drawn under this screen and since when, while its programs
    // are gathered.
    PictureSettling programsSettling;
    std::chrono::steady_clock::time_point programsAskedAt;

    // Say why nothing is going to happen, on the screen the user was just sent
    // to, and let it go again. The Export button is drawn for every project, so
    // refusing has to be something the user can see rather than a return.
    void FailExport(const std::string& message);


    // Joinable, not detached: a build outliving the editor would be writing to
    // the status line of a scene that no longer exists.
    std::thread buildThread;
};
