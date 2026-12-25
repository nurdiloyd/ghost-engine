#pragma once
#include <string>
#include <vector>

class LocalDataService {
public:
    struct SavedProject {
        std::string id;
        std::string title;
        // Where the project's files are. Every project has one, wherever it
        // is: a project the editor made lives in Constants::ProjectsDir(), and
        // is found by this path like a game project in its own source tree.
        std::string directory;
        // The module that runs this project, as a STEM — "game", "cities" — to
        // which Constants::ModuleFileName adds the platform's extension
        // (windows-port.md D4); ProjectService::ResolveModulePath finds it.
        // Never empty: a project made here names Constants::ProjectGameModule,
        // and a manifest naming none is no project's. A manifest naming a file
        // ("game.dylib") is read as its stem, and the next save writes the
        // stem.
        std::string module;
        // How this project builds itself and a shippable application of
        // itself: an argv, run in its own directory. Empty for a project the
        // editor builds (ProjectBuilder). The manifest may give one per
        // platform instead ({"macos": [...], "windows": [...]}, a value either
        // the argv or {"build": [...], "product": "..."}); this is the running
        // platform's, and a save leaves the manifest's own entry as it was.
        std::vector<std::string> build;
        // What that build produces, relative to the directory: what the editor
        // reveals when it finishes.
        std::string product;
        // How hard the editor's compiler optimises the module it builds from
        // src/: "speed" for -O2 (/O2 on Windows), for a game whose own loops
        // are hot (sands-engine.md E2b); empty for the editor's default, -O1
        // (/O1), which builds sooner and debugs better. A save writes it back.
        std::string optimization;
        // What the game keeps — a scene.json, a city.json — is the game's to
        // read and write (IGame::Load, IGame::Save), never the editor's.
    };

    // A new, empty directory for a project inside Constants::ProjectsDir(),
    // named after its title and the moment it was made. Empty when it could
    // not be made.
    static std::string MakeProjectDirectory(const std::string& title);

    // What the manifest says of the game itself beside its title, which only
    // an export reads: the project's own number (0 for none), whose game it
    // is, and its icon, a .ico's path in the project with forward slashes
    // (empty for none).
    struct GameDetails {
        int version = 0;
        std::string company;
        std::string icon;
    };
    static GameDetails ReadGameDetails(const std::string& projectDirectory);

    // Writes the project into its directory, its game's details as they were
    // on disk or, when given, `details`. False with the reason when the
    // manifest could not be written, which leaves it as it was, or for a
    // project with no directory, which is no project.
    static bool SaveProjectToDisk(const SavedProject& project);
    static bool SaveProjectToDisk(const SavedProject& project, const GameDetails* details, std::string& outReason);

    // One project, by its own directory. False when there is nothing there to
    // read, which is what a remembered path pointing at a deleted folder gives.
    static bool LoadProject(const std::string& projectDirectory, SavedProject& outProject);

    // A project directory in the one spelling every list compares: absolute,
    // canonical where it exists (the case on disk, on Windows), normalised.
    static std::string NormalisedDirectory(const std::string& directory);

    // Whether two spellings name the same directory: compared normalised, and
    // without case on Windows, where c:\p and C:/P are one folder.
    static bool SamePath(const std::string& first, const std::string& second);

    // Moves a project's directory to the system's trash — the Trash on macOS,
    // the Recycle Bin on Windows — where the user can still get it back. False,
    // with the reason, when the system would not (LocalDataServiceMacOS.mm,
    // LocalDataServiceWindows.cpp).
    static bool MoveProjectToTrash(const std::string& projectDirectory, std::string& outReason);

    // Hands an https:// address to the browser, or a file to the application
    // the system opens it with, as a double-click would. False, with the
    // reason, when the system has nothing to open it with
    // (LocalDataServiceMacOS.mm, LocalDataServiceWindows.cpp).
    static bool OpenWithSystem(const std::string& target, std::string& outReason);

    // The user's Desktop folder (FOLDERID_Desktop on Windows, the Desktop of
    // the user's home on a Mac), as UTF-8; empty when the system gives none.
    // Where the Game view's screenshots go (save_game_screenshot).
    static std::string DesktopDirectory();

    // A PNG put on the system's clipboard as a picture other applications
    // paste: on Windows as a bitmap (CF_DIB, which every one reads) and as
    // "PNG" (which keeps it exact for those that read it), on a Mac as PNG
    // and TIFF. What was on the clipboard is replaced. False, with why.
    static bool CopyPngToClipboard(const std::vector<unsigned char>& png, std::string& outReason);

    // The system's folder picker, which Home's Open Project button shows: an
    // NSOpenPanel on macOS, the shell's IFileOpenDialog on Windows. It never
    // stops the frame — a modal panel would stop the render loop, and with it
    // the agent server's /screenshot and /input — so it is begun here and its
    // answer taken on a later frame: the panel runs non-modally on the main
    // thread's own event loop on macOS, and the dialog on a joinable thread of
    // its own on Windows, owned by the editor's window. Main thread only
    // (LocalDataServiceMacOS.mm, LocalDataServiceWindows.cpp).
    enum class FolderChoice
    {
        // Still choosing, or nothing was begun.
        None,
        Chosen,
        Cancelled
    };
    // The same picker chooses a file for a game's icon: a .ico, or a picture
    // to make one of. Its answer is then the file's path.
    enum class Choosing
    {
        Folder,
        IconFile
    };
    // Shows it, its prompt saying what to choose. False, with the reason,
    // when one is already up or the system would not show it.
    static bool BeginChoosingFolder(const std::string& prompt, std::string& outReason,
                                    Choosing choosing = Choosing::Folder);
    static bool IsChoosingFolder();
    // The answer once there is one, and only once: Chosen with the folder's
    // path, or Cancelled. None while the picker is still up.
    static FolderChoice TakeFolderChoice(std::string& outFolder);
    // Closes it unanswered, if it is up (leaving Home, quitting).
    static void StopChoosingFolder();
};
