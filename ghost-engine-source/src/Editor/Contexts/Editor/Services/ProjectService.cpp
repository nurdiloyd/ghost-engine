#include "ProjectService.h"
#include "Contexts/Editor/Builder/IconFile.h"
#include "Contexts/Editor/Builder/ProjectFiles.h"
#include "Contexts/Game/GameLoader.h"
#include "Contexts/Game/SceneParser.h"
#include "Contexts/Game/SceneSpec.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/FileLock.h"
#include "Infrastructure/SaveFiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace
{
    // A project as the project list remembers it: where it is, and which
    // code it may run (IsActiveCodeTrusted).
    struct ListedProject
    {
        std::string path;
        std::vector<std::string> trustedCode;
    };

    // The shape the project list is written in. A file without it is from
    // before every project was in the list (ConvertFormerList).
    const int kProjectListVersion = 2;

    // Enough for any scene's behaviours, many times over; beyond it the
    // oldest are forgotten, and asked about again if they come back.
    const size_t kLargestTrustedCodeList = 256;

    // The project list is read and rewritten by the main thread, and by every
    // other editor sharing this data folder (editor-tabs.md M1): every
    // read-modify-write of it holds ProjectListLock, this process's mutex and
    // then the folder's file lock. Taken BEFORE projectMutex wherever both
    // are held.
    std::mutex& ProjectListMutex()
    {
        static std::mutex projectListMutex;
        return projectListMutex;
    }

    // One for the process, used under ProjectListMutex only, so by one thread
    // at a time (FileLock's rule).
    FileLock& ProjectListFileLock()
    {
        static FileLock projectListFileLock(Constants::KnownProjectsFile() + ".lock");
        return projectListFileLock;
    }

    // A sibling that hangs holding the list must not hang this editor: after
    // this long the list is read and written as it was before there was a
    // lock, which is no worse than that.
    const int kProjectListLockMilliseconds = 5000;

    class ProjectListLock
    {
    public:
        ProjectListLock() : mutexLock(ProjectListMutex()), fileLock(ProjectListFileLock(), kProjectListLockMilliseconds)
        {
        }

    private:
        std::lock_guard<std::mutex> mutexLock;
        FileLockGuard fileLock;
    };

    // The list as this process last read or wrote it, for whatever reason.
    // Under ProjectListMutex.
    std::string& ListBytesLastRead()
    {
        static std::string listBytesLastRead;
        return listBytesLastRead;
    }

    // The list savedProjects (Home's) stands for: what ReloadProjects read, or
    // what this process wrote over that and nothing else, since its own
    // writes change savedProjects themselves. ProjectService::Update reads the
    // list again when the file says otherwise: a sibling wrote it. Bytes, not
    // a time: a sibling's write landing between this process's write and a
    // look at the file's time would be taken for this one's. A read for
    // another reason (a trust check) that meets a sibling's change leaves
    // this as it was, so Home still follows it. Under ProjectListMutex.
    std::string& ListBytesShown()
    {
        static std::string listBytesShown;
        return listBytesShown;
    }

    long long ListFileTime()
    {
        std::error_code error;
        std::filesystem::file_time_type time =
            std::filesystem::last_write_time(std::filesystem::u8path(Constants::KnownProjectsFile()), error);
        return error ? 0 : static_cast<long long>(time.time_since_epoch().count());
    }

    ListedProject ReadListedProject(const nlohmann::json& entry)
    {
        ListedProject project;
        if (entry.is_string())
        {
            project.path = entry.get<std::string>();
            return project;
        }

        if (!entry.is_object() || !entry.contains("path") || !entry["path"].is_string())
        {
            return project;
        }

        project.path = entry["path"].get<std::string>();
        if (entry.contains("trustedCode") && entry["trustedCode"].is_array())
        {
            for (const nlohmann::json& sourceHash : entry["trustedCode"])
            {
                if (sourceHash.is_string())
                {
                    project.trustedCode.push_back(sourceHash.get<std::string>());
                }
            }
        }
        return project;
    }

    void WriteProjectList(const std::vector<ListedProject>& projects)
    {
        nlohmann::json entries = nlohmann::json::array();
        for (const ListedProject& project : projects)
        {
            nlohmann::json entry;
            entry["path"] = project.path;
            entry["trustedCode"] = project.trustedCode;
            entries.push_back(entry);
        }

        nlohmann::json stored;
        stored["version"] = kProjectListVersion;
        stored["projects"] = entries;

        // Whole or not at all, with the one before kept as projects.json.1:
        // a sibling reading it mid-write once read half a list, took it for
        // a list from before (ConvertFormerList) and lost every trust.
        std::string bytes = stored.dump(2) + "\n";
        std::string error;
        if (SaveFiles::WriteAtomically(Constants::KnownProjectsFile(), bytes, 1, error))
        {
            if (ListBytesLastRead() == ListBytesShown())
            {
                ListBytesShown() = bytes;
            }
            ListBytesLastRead() = bytes;
        }
    }

    // What a stored list holds, or false when it is not a list of the current
    // shape.
    bool ReadCurrentList(const std::string& bytes, std::vector<ListedProject>& outProjects)
    {
        nlohmann::json stored = nlohmann::json::parse(bytes, nullptr, false);
        bool isCurrent = stored.is_object() && stored.value("version", 0) == kProjectListVersion &&
                         stored.contains("projects") && stored["projects"].is_array();
        if (!isCurrent)
        {
            return false;
        }
        outProjects.clear();
        for (const nlohmann::json& entry : stored["projects"])
        {
            ListedProject project = ReadListedProject(entry);
            if (!project.path.empty())
            {
                outProjects.push_back(std::move(project));
            }
        }
        return true;
    }

    // The list as it was before every project was in it — an array of the
    // projects opened by path, or no file at all — made whole. Every project
    // directly inside ProjectsDir() is added, its code not yet trusted. Its result
    // is written back in the current shape, so this runs once — at Bind, on
    // the main thread, before any worker can ask. It does not log, because a
    // worker reading the list must not.
    std::vector<ListedProject> ConvertFormerList(const nlohmann::json& stored)
    {
        std::vector<ListedProject> projects;
        if (stored.is_array())
        {
            for (const nlohmann::json& entry : stored)
            {
                ListedProject project = ReadListedProject(entry);
                if (!project.path.empty())
                {
                    projects.push_back(std::move(project));
                }
            }
        }

        std::error_code error;
        std::filesystem::path projectsDirectory(Constants::ProjectsDir());
        if (std::filesystem::is_directory(projectsDirectory, error))
        {
            for (const std::filesystem::directory_entry& entry :
                 std::filesystem::directory_iterator(projectsDirectory, error))
            {
                if (!entry.is_directory(error) || !std::filesystem::exists(entry.path() / "project.json", error))
                {
                    continue;
                }

                ListedProject project;
                project.path = entry.path().string();
                projects.push_back(std::move(project));
            }
        }

        WriteProjectList(projects);
        return projects;
    }

    // Every project there is, as the list on disk has them. Hold
    // ProjectListLock.
    //
    // Only a list that is not there, or one from before (an array), is
    // converted. One that does not read is read again, since a lock given up
    // on may have met a write; then its backup is taken; and only a file that
    // neither reads is set aside (projects.json.unreadable) and the list made
    // anew, so whatever broke it can still be looked at.
    std::vector<ListedProject> ReadProjectList()
    {
        const std::string path = Constants::KnownProjectsFile();
        std::error_code error;
        if (!std::filesystem::exists(std::filesystem::u8path(path), error))
        {
            return ConvertFormerList(nlohmann::json::array());
        }

        std::vector<ListedProject> projects;
        for (int attempt = 0; attempt < 3; attempt++)
        {
            std::string bytes;
            if (SaveFiles::Read(path, bytes))
            {
                if (ReadCurrentList(bytes, projects))
                {
                    ListBytesLastRead() = bytes;
                    return projects;
                }
                nlohmann::json stored = nlohmann::json::parse(bytes, nullptr, false);
                if (stored.is_array())
                {
                    return ConvertFormerList(stored);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        std::string backup;
        if (SaveFiles::Read(SaveFiles::BackupPath(path, 1), backup) && ReadCurrentList(backup, projects))
        {
            WriteProjectList(projects);
            return projects;
        }

        std::filesystem::rename(std::filesystem::u8path(path), std::filesystem::u8path(path + ".unreadable"), error);
        return ConvertFormerList(nlohmann::json::array());
    }

    // Adds a directory to the list unless it is there already. A row naming
    // the same directory another way — another case or separator, from before
    // paths were normalised — is re-keyed to this spelling with its trust
    // kept, rather than listed twice and asked about again. Hold
    // ProjectListMutex.
    void ListProject(const std::string& projectDirectory)
    {
        std::vector<ListedProject> projects = ReadProjectList();
        auto listed = std::find_if(projects.begin(), projects.end(),
                                   [&projectDirectory](const ListedProject& candidate)
                                   {
                                       return LocalDataService::SamePath(candidate.path, projectDirectory);
                                   });
        if (listed == projects.end())
        {
            projects.push_back({projectDirectory, {}});
            WriteProjectList(projects);
        }
        else if (listed->path != projectDirectory)
        {
            listed->path = projectDirectory;
            WriteProjectList(projects);
        }
    }
}

ProjectService::ProjectService() {
}

// Not in the constructor: reading the projects opens the game modules they name,
// and a module wants the log bound and the working directory settled before it
// says anything about itself. Bind runs after both.
void ProjectService::Bind() {
    ReloadProjects();
}

// Every project in the list but the active one. One whose directory is gone
// is dropped from the list quietly: the folder was moved or deleted, and
// there is nothing to tell the user they did not already do. One whose
// directory is there but whose manifest does not read now is left in the
// list and not shown: a sibling may be writing it, or the user mending it.
// Those shown before keep their places, and new ones come after them.
void ProjectService::ReloadProjects()
{
    std::vector<SavedProject> loaded;
    {
        ProjectListLock listLock;
        std::vector<ListedProject> listedProjects = ReadProjectList();
        std::vector<ListedProject> stillThere;
        std::string activeDirectory = ActiveProjectDirectory();
        for (const ListedProject& listed : listedProjects)
        {
            std::error_code error;
            if (!std::filesystem::is_directory(std::filesystem::u8path(listed.path), error))
            {
                continue;
            }
            stillThere.push_back(listed);
            SavedProject project;
            if (LocalDataService::SamePath(listed.path, activeDirectory) ||
                !LocalDataService::LoadProject(listed.path, project))
            {
                continue;
            }
            loaded.push_back(std::move(project));
        }

        ListBytesShown() = ListBytesLastRead();
        if (stillThere.size() != listedProjects.size())
        {
            WriteProjectList(stillThere);
        }
        listSeenAt = ListFileTime();
    }

    std::vector<SavedProject> ordered;
    std::lock_guard<std::mutex> lock(projectMutex);
    for (const SavedProject& shown : savedProjects)
    {
        auto again = std::find_if(loaded.begin(), loaded.end(), [&shown](const SavedProject& candidate)
        {
            return LocalDataService::SamePath(candidate.directory, shown.directory);
        });
        if (again != loaded.end())
        {
            ordered.push_back(std::move(*again));
            loaded.erase(again);
        }
    }
    for (SavedProject& added : loaded)
    {
        ordered.push_back(std::move(added));
    }
    savedProjects = std::move(ordered);
}

// A project that builds itself leaves its module beside its manifest, under
// the stem the manifest gives it and this platform's extension.
std::string ProjectService::ResolveModulePath(const std::string& projectDirectory, const std::string& module)
{
    return (std::filesystem::path(projectDirectory) / Constants::ModuleFileName(module)).string();
}

std::string ProjectService::ModulePathOf(const SavedProject& project)
{
    return ResolveModulePath(project.directory, project.module);
}

bool ProjectService::OpenProjectAt(const std::string& projectDirectory)
{
    SavedProject project;
    if (!LocalDataService::LoadProject(projectDirectory, project))
    {
        return false;
    }

    ProjectListLock listLock;
    ListProject(project.directory);

    std::lock_guard<std::mutex> lock(projectMutex);
    StashActiveProjectLocked();

    // Drop the copy the list may already hold: it is the active project now.
    auto newEnd = std::remove_if(savedProjects.begin(), savedProjects.end(),
        [&project](const SavedProject& candidate)
        { return LocalDataService::SamePath(candidate.directory, project.directory); });
    savedProjects.erase(newEnd, savedProjects.end());

    ActivateLocked(project);
    return true;
}

// Home's list follows the file: another editor sharing this data folder that
// makes, opens or deletes a project changes it, and so does Home here a
// moment later (editor-tabs.md M1). Looked at once a second, and read again
// only when someone else wrote it.
void ProjectService::Update()
{
    auto now = std::chrono::steady_clock::now();
    if (now - listLookedAt < std::chrono::seconds(1))
    {
        return;
    }
    listLookedAt = now;
    long long writtenAt = ListFileTime();
    if (writtenAt == 0 || writtenAt == listSeenAt)
    {
        return;
    }
    listSeenAt = writtenAt;
    std::string bytes;
    SaveFiles::Read(Constants::KnownProjectsFile(), bytes);
    {
        std::lock_guard<std::mutex> listLock(ProjectListMutex());
        if (bytes == ListBytesShown())
        {
            return;
        }
    }
    ReloadProjects();
}

void ProjectService::Shutdown() {
}

void ProjectService::SaveCurrentProject()
{
    std::string title = activeProjectTitle;
    if (title.empty())
    {
        title = "New Project";
    }

    activeProjectTitle = title;

    if (!activeProjectDirectory.empty())
    {
        LocalDataService::SaveProjectToDisk(ActiveProjectLocked(title));
    }
}

namespace
{
    std::string TrimmedText(const std::string& text)
    {
        const char* const blanks = " \t\r\n";
        const size_t first = text.find_first_not_of(blanks);
        return first == std::string::npos ? std::string()
                                          : text.substr(first, text.find_last_not_of(blanks) - first + 1);
    }

    bool HasControlCharacter(const std::string& text)
    {
        return std::any_of(text.begin(), text.end(),
                           [](char character)
                           {
                               const unsigned char byte = static_cast<unsigned char>(character);
                               return byte < 0x20 || byte == 0x7F;
                           });
    }

    // UTF-8 characters, as LimitTitle counts them.
    std::size_t CharacterCount(const std::string& text)
    {
        return static_cast<std::size_t>(
            std::count_if(text.begin(), text.end(),
                          [](char character) { return (static_cast<unsigned char>(character) & 0xC0) != 0x80; }));
    }

    // `file`'s path in `directory`, with forward slashes; empty for one that
    // is not in it.
    std::string PathInProject(const std::filesystem::path& directory, const std::filesystem::path& file)
    {
        std::error_code error;
        const std::filesystem::path relative =
            std::filesystem::relative(std::filesystem::weakly_canonical(file, error),
                                      std::filesystem::weakly_canonical(directory, error), error);
        const bool isInside = !error && !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
        return isInside ? relative.generic_u8string() : std::string();
    }

    // The file at `chosen` as the project's icon: where it is when it is an
    // icon in the project, else written into it. `current` is the icon the
    // project has: a new assets/icon.ico takes its place, and no other file's.
    bool BringIconIn(const std::filesystem::path& directory, const std::string& chosen, const std::string& current,
                     std::string& outIcon, std::string& outReason)
    {
        const std::filesystem::path given = std::filesystem::u8path(chosen);
        const std::filesystem::path file = given.is_absolute() ? given : directory / given;
        std::vector<uint8_t> icon;
        bool isMade = false;
        std::string reason;
        if (!IconFile::ReadOrMake(file.u8string(), icon, isMade, reason))
        {
            outReason = "The icon, " + chosen + ", could not be used: " + reason + ".";
            return false;
        }
        const std::string inProject = PathInProject(directory, file);
        if (!isMade && !inProject.empty())
        {
            outIcon = inProject;
            return true;
        }

        std::error_code error;
        std::string name = "assets/icon.ico";
        for (int number = 2; name != current && std::filesystem::exists(directory / name, error); number++)
        {
            name = "assets/icon-" + std::to_string(number) + ".ico";
        }
        std::filesystem::create_directories(directory / "assets", error);
        if (!SaveFiles::WriteAtomically((directory / name).u8string(), std::string(icon.begin(), icon.end()), 0,
                                        reason))
        {
            outReason = "The icon could not be written into the project: " + reason + ".";
            return false;
        }
        outIcon = name;
        return true;
    }
}

ProjectService::GameSettings ProjectService::ReadGameSettings()
{
    GameSettings settings;
    std::string directory;
    {
        std::lock_guard<std::mutex> lock(projectMutex);
        directory = activeProjectDirectory;
        settings.title = activeProjectTitle;
    }
    if (!directory.empty())
    {
        const LocalDataService::GameDetails details = LocalDataService::ReadGameDetails(directory);
        settings.version = details.version;
        settings.company = details.company;
        settings.icon = details.icon;
    }
    return settings;
}

bool ProjectService::ChangeGameSettings(GameSettings settings, std::string& outReason)
{
    settings.title = TrimmedText(settings.title);
    settings.company = TrimmedText(settings.company);
    settings.icon = TrimmedText(settings.icon);
    if (settings.title.empty())
    {
        outReason = "The game needs a name.";
        return false;
    }
    if (CharacterCount(settings.title) > MaxTitleCharacters)
    {
        outReason = "The name is longer than " + std::to_string(MaxTitleCharacters) + " characters.";
        return false;
    }
    if (CharacterCount(settings.company) > MaxCompanyCharacters)
    {
        outReason = "The company is longer than " + std::to_string(MaxCompanyCharacters) + " characters.";
        return false;
    }
    if (HasControlCharacter(settings.title) || HasControlCharacter(settings.company))
    {
        outReason = "The name and the company are one line of text each.";
        return false;
    }
    if (settings.version < 0)
    {
        outReason = "The version is a whole number from 1, or none.";
        return false;
    }

    std::lock_guard<std::mutex> lock(projectMutex);
    if (activeProjectDirectory.empty())
    {
        outReason = "No project is open.";
        return false;
    }
    LocalDataService::GameDetails details = LocalDataService::ReadGameDetails(activeProjectDirectory);
    if (!settings.icon.empty() && settings.icon != details.icon &&
        !BringIconIn(std::filesystem::path(activeProjectDirectory), settings.icon, details.icon, settings.icon,
                     outReason))
    {
        return false;
    }
    details.version = settings.version;
    details.company = settings.company;
    details.icon = settings.icon;
    std::string reason;
    if (!LocalDataService::SaveProjectToDisk(ActiveProjectLocked(settings.title), &details, reason))
    {
        outReason = "The project's manifest could not be written: " + reason + ".";
        return false;
    }
    activeProjectTitle = settings.title;
    return true;
}

void ProjectService::DeleteProject(const std::string& projectDirectory)
{
    std::string reason;
    if (!LocalDataService::MoveProjectToTrash(projectDirectory, reason))
    {
        LogService::Log("[ProjectService] Could not move " + projectDirectory + " to the trash: " + reason);
        return;
    }

    ProjectListLock listLock;
    std::vector<ListedProject> listedProjects = ReadProjectList();
    auto listEnd = std::remove_if(listedProjects.begin(), listedProjects.end(),
        [&projectDirectory](const ListedProject& listed) { return LocalDataService::SamePath(listed.path, projectDirectory); });
    listedProjects.erase(listEnd, listedProjects.end());
    WriteProjectList(listedProjects);

    std::lock_guard<std::mutex> lock(projectMutex);
    auto newEnd = std::remove_if(savedProjects.begin(), savedProjects.end(),
        [&projectDirectory](const SavedProject& project) { return LocalDataService::SamePath(project.directory, projectDirectory); });
    savedProjects.erase(newEnd, savedProjects.end());

    if (LocalDataService::SamePath(activeProjectDirectory, projectDirectory))
    {
        ClearActiveLocked();
    }
}

void ProjectService::StashActiveProject()
{
    std::lock_guard<std::mutex> lock(projectMutex);
    StashActiveProjectLocked();
}

bool ProjectService::OpenProject(size_t index)
{
    std::lock_guard<std::mutex> lock(projectMutex);

    if (index >= savedProjects.size())
    {
        return false;
    }

    // Lift the project out of the list BEFORE stashing, so the stash pushing a
    // new entry cannot shift what this index refers to.
    SavedProject listedProject = savedProjects[index];
    savedProjects.erase(savedProjects.begin() + index);

    // The list says which directory, not what is in it: it was read at launch,
    // or when the project was last stashed. Read it again, the way OpenProjectAt
    // does. The game loads itself from this directory a moment from now, and
    // the editor's copy has to be the one it loads — otherwise the AI is shown
    // a scene that is not on screen, and the next save writes that copy back
    // over a file edited since.
    SavedProject projectToOpen;
    if (!LocalDataService::LoadProject(listedProject.directory, projectToOpen))
    {
        // Its manifest went away behind the editor's back. It is no longer a
        // project, so it leaves the list the way a remembered path does.
        return false;
    }

    StashActiveProjectLocked();
    ActivateLocked(projectToOpen);
    return true;
}

// A project is one from the moment it is made: it gets its directory, its
// manifest, its place in the list and its game's files now, before anything
// has been said to it, because the game is built out of that directory the
// moment it is activated.
void ProjectService::CreateProject(const std::string& requestedTitle)
{
    SavedProject createdProject = WriteNewProject(requestedTitle);
    std::lock_guard<std::mutex> lock(projectMutex);
    StashActiveProjectLocked();
    ActivateLocked(createdProject);
}

std::string ProjectService::MakeProject(const std::string& requestedTitle)
{
    return WriteNewProject(requestedTitle).directory;
}

ProjectService::SavedProject ProjectService::WriteNewProject(const std::string& requestedTitle)
{
    std::string title = LimitTitle(requestedTitle);
    std::string projectDirectory = LocalDataService::MakeProjectDirectory(title);
    if (projectDirectory.empty())
    {
        LogService::Log("[ProjectService] Could not make a directory for a new project in " + Constants::ProjectsDir());
    }

    SavedProject createdProject;
    createdProject.id = std::filesystem::path(projectDirectory).filename().string();
    createdProject.title = title;
    createdProject.directory = projectDirectory;
    createdProject.module = Constants::ProjectGameModule;
    LocalDataService::SaveProjectToDisk(createdProject);

    // Listed before its files are written: what the editor writes is recorded
    // as trusted against the project's place in the list.
    if (!projectDirectory.empty())
    {
        ProjectListLock listLock;
        ListProject(projectDirectory);
    }

    // The template's game, and a scene holding the camera it is seen through.
    if (!projectDirectory.empty())
    {
        SceneSpec scene = SceneParser::NewScene();
        ProjectFiles::Outcome made = ProjectFiles::MakeGame(projectDirectory, createdProject.module);
        if (!made.problem.empty())
        {
            LogService::Log("[ProjectService] The new project's game could not be written: " + made.problem);
        }
        std::string failure;
        if (!SaveFiles::WriteAtomically((std::filesystem::path(projectDirectory) / "scene.json").u8string(),
                                        SceneParser::SerializeSpec(scene), 0, failure))
        {
            LogService::Log("[ProjectService] The new project's scene could not be written: " + failure);
        }
    }
    return createdProject;
}

std::string ProjectService::ActiveProjectModulePath()
{
    std::lock_guard<std::mutex> lock(projectMutex);
    return ResolveModulePath(activeProjectDirectory, activeProjectModule);
}

std::string ProjectService::ActiveProjectDirectory()
{
    std::lock_guard<std::mutex> lock(projectMutex);
    return activeProjectDirectory;
}

std::string ProjectService::ActiveProjectId()
{
    std::lock_guard<std::mutex> lock(projectMutex);
    return activeProjectId;
}

std::string ProjectService::ActiveGameSavesDirectory()
{
    std::string id;
    std::string title;
    {
        std::lock_guard<std::mutex> lock(projectMutex);
        id = activeProjectId;
        title = activeProjectTitle;
    }
    return id.empty() ? std::string() : Constants::GameSavesDir(id, title);
}

void ProjectService::StashActiveProjectLocked()
{
    if (!activeProjectDirectory.empty())
    {
        SavedProject projectToStash = ActiveProjectLocked(ResolveActiveTitleLocked());
        LocalDataService::SaveProjectToDisk(projectToStash);
        savedProjects.push_back(projectToStash);
    }

    ClearActiveLocked();
}

void ProjectService::ActivateLocked(const SavedProject& project)
{
    activeProjectId = project.id;
    activeProjectTitle = project.title;
    activeProjectDirectory = project.directory;
    activeProjectModule = project.module;
    activeProjectBuild = project.build;
    activeProjectProduct = project.product;
    activeProjectOptimization = project.optimization;
}

void ProjectService::ClearActiveLocked()
{
    activeProjectId.clear();
    activeProjectTitle.clear();
    activeProjectDirectory.clear();
    activeProjectModule.clear();
    activeProjectBuild.clear();
    activeProjectProduct.clear();
    activeProjectOptimization.clear();
}

// The active slot as a project record. The module comes along, so a save
// writes back the module the manifest named.
ProjectService::SavedProject ProjectService::ActiveProjectLocked(const std::string& title) const
{
    SavedProject project;
    project.id = activeProjectId;
    project.title = title;
    project.directory = activeProjectDirectory;
    project.module = activeProjectModule;
    project.build = activeProjectBuild;
    project.product = activeProjectProduct;
    project.optimization = activeProjectOptimization;
    return project;
}

std::string ProjectService::ResolveActiveTitleLocked() const
{
    if (!activeProjectTitle.empty())
    {
        return activeProjectTitle;
    }

    return "New Project";
}

std::string ProjectService::LimitTitle(const std::string& title)
{
    // Counts the bytes that start a character: every one but 10xxxxxx.
    std::size_t characterCount = 0;
    for (std::size_t byteIndex = 0; byteIndex < title.size(); ++byteIndex)
    {
        if ((static_cast<unsigned char>(title[byteIndex]) & 0xC0) != 0x80)
        {
            if (characterCount == MaxTitleCharacters)
            {
                // A cut between two words leaves no space at the end.
                std::string limited = title.substr(0, byteIndex);
                while (!limited.empty() && std::isspace(static_cast<unsigned char>(limited.back())))
                {
                    limited.pop_back();
                }
                return limited;
            }
            ++characterCount;
        }
    }
    return title;
}

bool ProjectService::IsActiveCodeTrusted(const std::vector<std::string>& sourceHashes)
{
    std::string directory;
    {
        std::lock_guard<std::mutex> lock(projectMutex);
        directory = activeProjectDirectory;
    }
    return IsCodeTrusted(directory, sourceHashes);
}

void ProjectService::TrustActiveCode(const std::vector<std::string>& sourceHashes)
{
    std::string directory;
    {
        std::lock_guard<std::mutex> lock(projectMutex);
        directory = activeProjectDirectory;
    }
    TrustCode(directory, sourceHashes);
}

bool ProjectService::IsCodeTrusted(const std::string& projectDirectory, const std::vector<std::string>& sourceHashes)
{
    ProjectListLock listLock;
    for (const ListedProject& listed : ReadProjectList())
    {
        if (!LocalDataService::SamePath(listed.path, projectDirectory))
        {
            continue;
        }

        return std::all_of(sourceHashes.begin(), sourceHashes.end(),
                           [&listed](const std::string& sourceHash)
                           {
                               return std::find(listed.trustedCode.begin(), listed.trustedCode.end(), sourceHash) !=
                                      listed.trustedCode.end();
                           });
    }

    return false;
}

// Recorded against a listed project only: one that has left the list since
// the code was written — deleted while its reply was on the way — has nothing
// to record it against, and recording would list it again.
void ProjectService::TrustCode(const std::string& projectDirectory, const std::vector<std::string>& sourceHashes)
{
    if (sourceHashes.empty())
    {
        return;
    }

    ProjectListLock listLock;
    std::vector<ListedProject> listedProjects = ReadProjectList();
    auto listed = std::find_if(listedProjects.begin(), listedProjects.end(),
                               [&projectDirectory](const ListedProject& candidate)
                               {
                                   return LocalDataService::SamePath(candidate.path, projectDirectory);
                               });
    if (listed == listedProjects.end())
    {
        return;
    }

    for (const std::string& sourceHash : sourceHashes)
    {
        auto existing = std::find(listed->trustedCode.begin(), listed->trustedCode.end(), sourceHash);
        if (existing != listed->trustedCode.end())
        {
            listed->trustedCode.erase(existing);
        }
        // Newest last, so the oldest are what a full list forgets.
        listed->trustedCode.push_back(sourceHash);
    }

    if (listed->trustedCode.size() > kLargestTrustedCodeList)
    {
        listed->trustedCode.erase(listed->trustedCode.begin(),
                                  listed->trustedCode.end() - kLargestTrustedCodeList);
    }

    WriteProjectList(listedProjects);
}
