#include "Contexts/Editor/Builder/ProjectBuilder.h"

#include "Contexts/Contexts.h"
#include "Contexts/Editor/Services/ProjectNodes.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Game/GameLoader.h"
#include "Contexts/Game/GameModule.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/ExecutablePath.h"
#include "Infrastructure/Process.h"

#ifdef _WIN32
#include <windows.h>

#include <nlohmann/json.hpp>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <cctype>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>

namespace fs = std::filesystem;

namespace
{
    // Stepped whenever the way the editor builds a module changes shape, so a
    // module built the old way is never taken for one built the new. 2: the
    // module's file is named from its stem, and MSVC builds on Windows. 3: each
    // file is compiled on its own and the objects linked after.
    const int kBuilderVersion = 3;

    // Above this a command line goes to the compiler as a response file
    // (@args.rsp): Windows' limit is 32,767 characters, and a project with
    // many behaviours under a long path gets near it.
    const size_t kLongestCommandLine = 16000;

    // How many built modules the cache keeps: the ones most recently wanted.
    // One pruned away is built again the next time it is wanted.
    const size_t kKeptModules = 8;

    // How much of a failed build's output the log and the top bar are given:
    // a CMake build says a great deal before the error that matters, which is
    // at the end.
    const size_t kKeptOutputLines = 200;

    // Where a build happens before it is moved into place whole, and where
    // GameLoader puts the copy it opens of a rebuilt module: neither is a
    // module the cache keeps.
    const std::string kBuildingDirectory = "building";
    const std::string kReloadedDirectory = "reloaded";

    // How many modules the cache keeps: kKeptModules, or in a Debug build
    // GHOST_KEPT_MODULES (1 or more), which a test of several editors pruning
    // one cache sets low (editor-tabs.md M1).
    size_t KeptModules()
    {
#ifdef GHOST_DEBUG_HOOKS
        const char* asked = std::getenv("GHOST_KEPT_MODULES");
        if (asked != nullptr && asked[0] != '\0')
        {
            char* end = nullptr;
            long count = std::strtol(asked, &end, 10);
            if (end != nullptr && *end == '\0' && count >= 1 && count <= 1000)
            {
                return static_cast<size_t>(count);
            }
        }
#endif
        return kKeptModules;
    }

    // The process a build directory is of, from its name
    // "<hash>-<pid>-<count>"; 0 when the name is not one of those.
    long BuildOwner(const std::string& name)
    {
        size_t countSeparator = name.rfind('-');
        if (countSeparator == std::string::npos || countSeparator == 0)
        {
            return 0;
        }
        size_t pidSeparator = name.rfind('-', countSeparator - 1);
        if (pidSeparator == std::string::npos)
        {
            return 0;
        }
        std::string processText = name.substr(pidSeparator + 1, countSeparator - pidSeparator - 1);
        if (processText.empty() || processText.size() > 9 ||
            processText.find_first_not_of("0123456789") != std::string::npos)
        {
            return 0;
        }
        return std::stol(processText);
    }

    // Whether a process that still runs, this one included, marked the
    // module in `directory` as in use (GameLoader::LoadedMarkPrefix). The
    // marks of processes that have ended are removed on the way.
    bool IsLoadedByLiveProcess(const fs::path& directory)
    {
        const std::string prefix = GameLoader::LoadedMarkPrefix;
        bool isLoaded = false;
        std::error_code error;
        for (const fs::directory_entry& entry : fs::directory_iterator(directory, error))
        {
            std::string name = entry.path().filename().string();
            if (name.compare(0, prefix.size(), prefix) != 0)
            {
                continue;
            }
            std::string processText = name.substr(prefix.size());
            if (processText.empty() || processText.size() > 9 ||
                processText.find_first_not_of("0123456789") != std::string::npos)
            {
                continue;
            }
            long owner = std::stol(processText);
            if (owner == ProcessId() || IsProcessAlive(owner))
            {
                isLoaded = true;
            }
            else
            {
                std::error_code removeError;
                fs::remove(entry.path(), removeError);
            }
        }
        return isLoaded;
    }

    // The object store (parallel-project-builds.md M2): every object the
    // editor compiled, kept for as long as a kept module was linked from it.
    // objects/<key>/<headers>/ holds one: <key> hashes what it was compiled
    // from but the project's headers, <headers> hashes those headers as they
    // were, listed in kHeadersFile. An entry is written whole and never
    // changed, so two builds can share one without either seeing it move.
    const std::string kObjectsDirectory = "objects";
    const std::string kHeadersFile = "headers.txt";
    // What a module's directory says it was linked from: one entry per line,
    // "<key>/<headers>".
    const std::string kLinkedObjectsFile = "objects.txt";
#ifdef _WIN32
    const std::string kStoredObjectFile = "object.obj";
#else
    const std::string kStoredObjectFile = "object.o";
#endif
    // An entry no kept module names is still kept while it was used this
    // recently: a build running beside the one pruning may have taken it and
    // not yet linked, and its module names nothing until it has.
    const auto kObjectGracePeriod = std::chrono::minutes(10);

    // 64-bit FNV-1a, fed in pieces: the SDK alone is megabytes of headers, and
    // it is hashed without ever being held whole.
    class ContentHash
    {
    public:
        void Add(const std::string& text)
        {
            for (unsigned char character : text)
            {
                state ^= character;
                state *= 1099511628211ULL;
            }
        }

        // A file's bytes, prefixed by its size, so two files can never run
        // together into the same stream as two others.
        void AddFile(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            std::stringstream buffer;
            buffer << in.rdbuf();
            std::string content = buffer.str();
            Add(std::to_string(content.size()) + "\n");
            Add(content);
            Add("\n");
        }

        std::string Hex() const
        {
            char text[17];
            std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(state));
            return text;
        }

    private:
        unsigned long long state = 14695981039346656037ULL;
    };

    // A dot file, or on Windows one the system marks hidden — Thumbs.db,
    // desktop.ini — none of which is anybody's code.
    bool IsHidden(const fs::path& path)
    {
        std::string name = path.filename().string();
        if (!name.empty() && name[0] == '.')
        {
            return true;
        }
#ifdef _WIN32
        DWORD attributes = GetFileAttributesW(path.wstring().c_str());
        return attributes != INVALID_FILE_ATTRIBUTES &&
               (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
#else
        return false;
#endif
    }

    // Every file under a directory, by its path relative to `base`, sorted so
    // the same tree always hashes the same however the disk lists it. Hidden
    // files and directories are left out: .DS_Store is not code.
    std::vector<fs::path> FilesUnder(const fs::path& directory, const fs::path& base)
    {
        std::vector<fs::path> files;
        std::error_code error;
        if (!fs::is_directory(directory, error))
        {
            return files;
        }

        fs::recursive_directory_iterator iterator(directory, error);
        for (; !error && iterator != fs::recursive_directory_iterator(); iterator.increment(error))
        {
            if (IsHidden(iterator->path()))
            {
                if (iterator->is_directory(error))
                {
                    iterator.disable_recursion_pending();
                }
                continue;
            }
            if (iterator->is_regular_file(error))
            {
                files.push_back(iterator->path().lexically_relative(base));
            }
        }

        std::sort(files.begin(), files.end());
        return files;
    }

    // What beside the manifest a project's own build command reads: the files
    // that say how to build, not the ones it builds into or the world it saves.
    bool IsBuildFile(const fs::path& path)
    {
        std::string name = path.filename().string();
        std::string extension = path.extension().string();
        return name == "CMakeLists.txt" || name == "CMakePresets.json" || name == "Makefile" ||
               extension == ".cmake" || extension == ".sh" || extension == ".py" || extension == ".bat" ||
               extension == ".cmd" || extension == ".ps1";
    }

    bool IsCompiled(const fs::path& path)
    {
        std::string extension = path.extension().string();
        return extension == ".cpp" || extension == ".cc" || extension == ".cxx";
    }

    // Every occurrence of `what` in `text` replaced: a flag naming the bundle's
    // SDK is hashed without the bundle's path, which changes with every build
    // number while the SDK in it may not.
    std::string Replaced(std::string text, const std::string& what, const std::string& with)
    {
        if (what.empty())
        {
            return text;
        }
        for (size_t found = text.find(what); found != std::string::npos; found = text.find(what, found + with.size()))
        {
            text.replace(found, what.size(), with);
        }
        return text;
    }

    // One argument of a response file, quoted by the rule the command line
    // itself follows when it holds a space, a tab or a quote.
    std::string ResponseFileArgument(const std::string& argument)
    {
        if (!argument.empty() && argument.find_first_of(" \t\"") == std::string::npos)
        {
            return argument;
        }
        std::string quoted = "\"";
        size_t backslashes = 0;
        for (char character : argument)
        {
            if (character == '\\')
            {
                ++backslashes;
                continue;
            }
            quoted.append(character == '"' ? backslashes * 2 + 1 : backslashes, '\\');
            backslashes = 0;
            quoted += character;
        }
        quoted.append(backslashes * 2, '\\');
        quoted += '"';
        return quoted;
    }

    // The arguments as they are, or — when the line is too long for the system
    // — the program and `@responseFile`, the rest written into that file. MSVC's
    // `/link` and the linker's options after it stay on the line, after the
    // file: cl takes no `/link` from a response file, and passed every
    // `/LIBPATH` after it to itself, which it ignored, and the linker found
    // no runtime library (a module built under an engine worktree, whose
    // objects' paths are long enough to need the file).
    std::vector<std::string> WithResponseFile(const std::vector<std::string>& arguments, const fs::path& responseFile)
    {
        size_t commandLength = 0;
        for (const std::string& argument : arguments)
        {
            commandLength += argument.size() + 3;
        }
        if (commandLength <= kLongestCommandLine)
        {
            return arguments;
        }

        size_t linkerFrom = arguments.size();
        for (size_t argumentIndex = 1; argumentIndex < arguments.size(); ++argumentIndex)
        {
            if (arguments[argumentIndex] == "/link")
            {
                linkerFrom = argumentIndex;
                break;
            }
        }
        std::ofstream responseOut(responseFile, std::ios::binary);
        for (size_t argumentIndex = 1; argumentIndex < linkerFrom; ++argumentIndex)
        {
            responseOut << ResponseFileArgument(arguments[argumentIndex]) << "\n";
        }
        std::vector<std::string> shortened = {arguments[0], "@" + responseFile.string()};
        shortened.insert(shortened.end(), arguments.begin() + static_cast<std::ptrdiff_t>(linkerFrom), arguments.end());
        return shortened;
    }

    // How many compilers run at once: the machine's cores less the one the
    // editor's own frame keeps (parallel-project-builds.md D2), at least one.
    size_t ParallelCompiles()
    {
        unsigned cores = std::thread::hardware_concurrency();
        return cores > 1 ? cores - 1 : 1;
    }

    // The object a source compiles to, named by its place in the sorted list as
    // well as its stem, so `a/x.cpp` and `b/x.cpp` never write one file.
    std::string ObjectName(size_t sourceIndex, const std::string& source)
    {
#ifdef _WIN32
        const char* extension = ".obj";
#else
        const char* extension = ".o";
#endif
        return std::to_string(sourceIndex) + "-" + fs::path(source).stem().string() + extension;
    }

    // The path of `path` inside the project's directory, `/`-separated, or
    // nothing when it lies outside: the SDK's headers and the system's are
    // covered by the SDK's hash and the compiler's.
    std::optional<std::string> InsideProject(const fs::path& path, const fs::path& projectDirectory)
    {
        fs::path absolute = path.is_absolute() ? path : projectDirectory / path;
        std::string pathText = absolute.lexically_normal().generic_string();
        std::string projectText = projectDirectory.lexically_normal().generic_string();
        if (projectText.empty() || projectText.back() != '/')
        {
            projectText += '/';
        }
#ifdef _WIN32
        // cl names files in whatever case it found them, often lower.
        std::transform(pathText.begin(), pathText.end(), pathText.begin(),
                       [](unsigned char character)
                       {
                           return static_cast<char>(std::tolower(character));
                       });
        std::transform(projectText.begin(), projectText.end(), projectText.begin(),
                       [](unsigned char character)
                       {
                           return static_cast<char>(std::tolower(character));
                       });
#endif
        if (pathText.size() <= projectText.size() || pathText.compare(0, projectText.size(), projectText) != 0)
        {
            return std::nullopt;
        }
        return pathText.substr(projectText.size());
    }

#ifndef _WIN32
    // The words of a make rule, as clang's -MD writes one: a backslash before a
    // line ending continues the line, one before a space or '#' makes it part
    // of a name, and "$$" is a dollar sign.
    std::vector<std::string> MakeRuleWords(const std::string& text)
    {
        std::vector<std::string> words;
        std::string word;
        auto endWord = [&words, &word]()
        {
            if (!word.empty())
            {
                words.push_back(word);
                word.clear();
            }
        };
        for (size_t characterIndex = 0; characterIndex < text.size(); ++characterIndex)
        {
            char character = text[characterIndex];
            char next = characterIndex + 1 < text.size() ? text[characterIndex + 1] : '\0';
            if (character == '\\' && (next == '\n' || next == '\r'))
            {
                endWord();
                continue;
            }
            if (character == '\\' && (next == ' ' || next == '#'))
            {
                word += next;
                ++characterIndex;
                continue;
            }
            if (character == '$' && next == '$')
            {
                word += '$';
                ++characterIndex;
                continue;
            }
            if (character == ' ' || character == '\t' || character == '\n' || character == '\r')
            {
                endWord();
                continue;
            }
            word += character;
        }
        endWord();
        return words;
    }
#endif

    // The project's own headers a compile read, from the file the compiler
    // wrote them into beside the object — clang's make rule (-MD -MF), cl's
    // JSON (/sourceDependencies) — sorted, the source itself left out.
    // Nothing when that file is missing or unreadable: the object is then used
    // for this link and not kept.
    std::optional<std::vector<std::string>> ProjectHeaders(const fs::path& dependencyFile,
                                                           const fs::path& projectDirectory, const std::string& source)
    {
        std::ifstream in(dependencyFile, std::ios::binary);
        if (!in)
        {
            return std::nullopt;
        }
        std::stringstream buffer;
        buffer << in.rdbuf();

        std::vector<std::string> files;
#ifdef _WIN32
        nlohmann::json dependencies = nlohmann::json::parse(buffer.str(), nullptr, false);
        if (dependencies.is_discarded() || !dependencies.contains("Data") ||
            !dependencies["Data"].contains("Includes") || !dependencies["Data"]["Includes"].is_array())
        {
            return std::nullopt;
        }
        for (const nlohmann::json& include : dependencies["Data"]["Includes"])
        {
            if (include.is_string())
            {
                files.push_back(include.get<std::string>());
            }
        }
#else
        std::vector<std::string> words = MakeRuleWords(buffer.str());
        size_t firstPrerequisite = 0;
        while (firstPrerequisite < words.size() && words[firstPrerequisite].back() != ':')
        {
            ++firstPrerequisite;
        }
        if (firstPrerequisite == words.size())
        {
            return std::nullopt;
        }
        files.assign(words.begin() + firstPrerequisite + 1, words.end());
#endif

        std::optional<std::string> sourceInside = InsideProject(source, projectDirectory);
        std::vector<std::string> headers;
        for (const std::string& file : files)
        {
            std::optional<std::string> inside = InsideProject(fs::path(file), projectDirectory);
            if (inside.has_value() && inside != sourceInside)
            {
                headers.push_back(*inside);
            }
        }
        std::sort(headers.begin(), headers.end());
        headers.erase(std::unique(headers.begin(), headers.end()), headers.end());
        return headers;
    }

    using HeaderHash = std::function<std::string(const std::string& header)>;

    // The entry under `keyDirectory` whose recorded headers all hash today as
    // they did when it was compiled, by its name; nothing when none does.
    std::optional<std::string> FindKeptObject(const fs::path& keyDirectory, const HeaderHash& headerHash)
    {
        std::error_code error;
        if (!fs::is_directory(keyDirectory, error))
        {
            return std::nullopt;
        }
        for (const fs::directory_entry& entry : fs::directory_iterator(keyDirectory, error))
        {
            std::ifstream headersIn(entry.path() / kHeadersFile, std::ios::binary);
            if (!headersIn || !fs::is_regular_file(entry.path() / kStoredObjectFile, error))
            {
                continue;
            }
            bool isCurrent = true;
            std::string line;
            while (isCurrent && std::getline(headersIn, line))
            {
                size_t space = line.find(' ');
                if (line.empty())
                {
                    continue;
                }
                isCurrent = space != std::string::npos && headerHash(line.substr(space + 1)) == line.substr(0, space);
            }
            if (isCurrent)
            {
                return entry.path().filename().string();
            }
        }
        return std::nullopt;
    }

    // Moves a freshly compiled object into the store under `keyDirectory`,
    // with the project headers its compile read and their hashes, and says
    // which entry it became. Nothing when its headers cannot be told or the
    // move failed: it is then linked from where it is and not kept, and
    // ioObjectPath says where that is.
    std::optional<std::string> KeepObject(std::string& ioObjectPath, const fs::path& keyDirectory,
                                          const fs::path& projectDirectory, const std::string& source,
                                          const HeaderHash& headerHash)
    {
#ifdef _WIN32
        fs::path dependencyFile = ioObjectPath + ".json";
#else
        fs::path dependencyFile = ioObjectPath + ".d";
#endif
        std::optional<std::vector<std::string>> headers = ProjectHeaders(dependencyFile, projectDirectory, source);
        if (!headers.has_value())
        {
            return std::nullopt;
        }
        std::string listing;
        for (const std::string& header : *headers)
        {
            std::string hash = headerHash(header);
            if (hash.empty())
            {
                return std::nullopt;
            }
            listing += hash + " " + header + "\n";
        }
        ContentHash entryHash;
        entryHash.Add(listing);
        std::string entryName = entryHash.Hex();
        fs::path entryDirectory = keyDirectory / entryName;

        // The same object from the same headers, kept by a build beside this
        // one: an entry is never replaced, so that one is used.
        std::error_code error;
        if (fs::is_regular_file(entryDirectory / kStoredObjectFile, error))
        {
            return entryName;
        }

        // Put together beside the object and moved into place whole.
        fs::path stagingDirectory = ioObjectPath + ".entry";
        fs::create_directories(stagingDirectory, error);
        fs::rename(ioObjectPath, stagingDirectory / kStoredObjectFile, error);
        if (error)
        {
            return std::nullopt;
        }
        ioObjectPath = (stagingDirectory / kStoredObjectFile).string();
        {
            std::ofstream headersOut(stagingDirectory / kHeadersFile, std::ios::binary);
            headersOut << listing;
        }
        fs::create_directories(keyDirectory, error);
        fs::rename(stagingDirectory, entryDirectory, error);
        if (error)
        {
            return fs::is_regular_file(entryDirectory / kStoredObjectFile, error) ? std::optional<std::string>(entryName)
                                                                                 : std::nullopt;
        }
        return entryName;
    }

    std::string Seconds(double seconds)
    {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", seconds);
        return text;
    }

    std::string WithoutTrailingNewline(const std::string& text)
    {
        std::string trimmed = text;
        while (!trimmed.empty() && (trimmed.back() == '\n' || trimmed.back() == '\r'))
        {
            trimmed.pop_back();
        }
        return trimmed;
    }

    // The first line that says "error", which is the one worth a place in
    // the top bar; the first line at all when none does.
    std::string FirstErrorLine(const std::string& diagnostics)
    {
        std::istringstream lines(diagnostics);
        std::string line;
        std::string firstLine;
        while (std::getline(lines, line))
        {
            if (firstLine.empty() && !line.empty())
            {
                firstLine = line;
            }
            if (line.find("error") != std::string::npos)
            {
                return line;
            }
        }
        return firstLine;
    }

    std::string LastLines(const std::vector<std::string>& lines)
    {
        size_t first = lines.size() > kKeptOutputLines ? lines.size() - kKeptOutputLines : 0;
        std::string text;
        if (first > 0)
        {
            text += "(" + std::to_string(first) + " earlier lines left out)\n";
        }
        for (size_t lineIndex = first; lineIndex < lines.size(); ++lineIndex)
        {
            text += lines[lineIndex] + "\n";
        }
        return text;
    }
}

void ProjectBuilder::Bind()
{
    // Whatever an editor of this workspace that has ended left half-built
    // belonged to that run alone. A build of an editor still running beside
    // this one, sharing the data folder, is that editor's (editor-tabs.md
    // M1), and so are the copies of modules it opened, which GameLoader
    // sweeps itself by the same rule (SweepDeadCopies).
    std::error_code error;
    for (const fs::directory_entry& entry :
         fs::directory_iterator(fs::path(Constants::ModuleCacheDir()) / kBuildingDirectory, error))
    {
        long owner = BuildOwner(entry.path().filename().string());
        if (owner == 0 || owner == ProcessId() || !IsProcessAlive(owner))
        {
            std::error_code removeError;
            fs::remove_all(entry.path(), removeError);
        }
    }

    worker = std::thread([this]()
    {
        RunWorker();
    });
}

void ProjectBuilder::Update()
{
    std::vector<std::string> lines;
    std::vector<Result> results;
    {
        std::lock_guard<std::mutex> lock(mutex);
        lines.swap(pendingLogLines);
        results.swap(finishedResults);
    }

    for (const std::string& line : lines)
    {
        LogService::Log(line);
    }

    for (const Result& result : results)
    {
        std::string name = fs::path(result.project.directory).filename().string();
        switch (result.outcome)
        {
            case Outcome::Built:
                LogService::Log("[Build] Built " + name + " in " + Seconds(result.seconds) + " s: " +
                                result.modulePath);
                break;
            case Outcome::Cached:
                LogService::Log("[Build] " + name + " is built already; nothing to build: " + result.modulePath);
                break;
            case Outcome::Failed:
                LogService::Log("[Build] Could not build " + name + " (" + Seconds(result.seconds) + " s):\n" +
                                WithoutTrailingNewline(result.diagnostics));
                break;
            case Outcome::NoToolchain:
                LogService::Log("[Build] Not built: " + result.diagnostics);
                break;
            case Outcome::Untrusted:
                LogService::Log("[Build] " + name + " has code (" + result.sourceHash +
                                ") it is not trusted to run; asking first.");
                break;
            case Outcome::Cancelled:
                LogService::Log("[Build] Stopped building " + name + " after " + Seconds(result.seconds) +
                                " s: the project was left.");
                break;
        }

        // One for a request since superseded has nothing to hand over: the
        // newest request's answer is on its way.
        if (result.generation != requestedGeneration)
        {
            continue;
        }

        finishedGeneration = requestedGeneration;
        if (result.outcome == Outcome::Untrusted)
        {
            pendingTrust = TrustQuestion{result.project, result.sourceHash};
        }
        else if (result.Succeeded())
        {
            builtModule = result;
        }
        else
        {
            lastFailure = FirstErrorLine(result.diagnostics);
            lastDiagnostics = result.diagnostics;
            if (lastFailure.empty())
            {
                lastFailure = "the build failed and said nothing";
            }
        }
    }
}

void ProjectBuilder::Shutdown()
{
    // Set under the lock, so the worker cannot check the flag, miss it and
    // then sleep through the notify. A build in progress is stopped
    // (RunStreaming's callback reads the flag) rather than waited out.
    {
        std::lock_guard<std::mutex> lock(mutex);
        isStopping.store(true);
    }
    wakeUp.notify_all();

    if (worker.joinable())
    {
        worker.join();
    }
}

bool ProjectBuilder::IsBuiltByEditor(const Project& project)
{
    std::error_code error;
    if (!project.buildCommand.empty() || project.module.empty() || project.directory.empty())
    {
        return false;
    }
    return fs::is_directory(fs::path(project.directory) / "src", error);
}

ProjectBuilder::Project ProjectBuilder::ActiveProject()
{
    ProjectService* projectService = Contexts::Get<ProjectService>();
    std::lock_guard<std::mutex> lock(projectService->projectMutex);
    Project project;
    project.directory = projectService->activeProjectDirectory;
    project.module = projectService->activeProjectModule;
    project.buildCommand = projectService->activeProjectBuild;
    project.optimization = projectService->activeProjectOptimization;
    return project;
}

std::string ProjectBuilder::SourceTreeHash(const Project& project)
{
    fs::path directory(project.directory);
    ContentHash hash;
    // The module's file name, as the trust was recorded under before manifests
    // named stems: a project trusted on macOS stays trusted there.
    hash.Add("ghost project code 1\nmodule " + Constants::ModuleFileName(project.module) + "\nbuild");
    for (const std::string& argument : project.buildCommand)
    {
        hash.Add(" " + std::to_string(argument.size()) + ":" + argument);
    }
    hash.Add("\n");
    // The manifest's own nodes' commands (project-flow.md M4 d) are code the
    // editor runs, so they are trusted with it; a project with none keeps
    // the hash it had before there were any.
    std::vector<std::string> nodeProblems;
    bool hasRunNodes = false;
    for (const ProjectNodes::Node& node : ProjectNodes::Read(project.directory, nodeProblems))
    {
        if (node.run.empty())
        {
            continue;
        }
        if (!hasRunNodes)
        {
            hash.Add("nodes");
            hasRunNodes = true;
        }
        hash.Add(" " + std::to_string(node.id.size()) + ":" + node.id + " =");
        for (const std::string& argument : node.run)
        {
            hash.Add(" " + std::to_string(argument.size()) + ":" + argument);
        }
    }
    if (hasRunNodes)
    {
        hash.Add("\n");
    }

    std::vector<fs::path> files = FilesUnder(directory / "src", directory);
    if (!project.buildCommand.empty())
    {
        std::error_code error;
        for (const fs::directory_entry& entry : fs::directory_iterator(directory, error))
        {
            if (entry.is_regular_file(error) && !IsHidden(entry.path()) && IsBuildFile(entry.path()))
            {
                files.push_back(entry.path().lexically_relative(directory));
            }
        }
        std::sort(files.begin(), files.end());
    }

    for (const fs::path& file : files)
    {
        hash.Add("file " + file.generic_string() + "\n");
        hash.AddFile(directory / file);
    }
    return hash.Hex();
}

void ProjectBuilder::Request(const Project& project)
{
    ++requestedGeneration;
    pendingTrust.reset();
    builtModule.reset();
    lastFailure.clear();
    lastDiagnostics.clear();
    wasDeclined = false;

    {
        std::lock_guard<std::mutex> lock(mutex);
        pendingJob = Job{project, requestedGeneration};
    }
    wakeUp.notify_one();
}

void ProjectBuilder::ForgetProject()
{
    ++requestedGeneration;
    finishedGeneration = requestedGeneration;
    abandonedGeneration.store(requestedGeneration);
    {
        std::lock_guard<std::mutex> lock(mutex);
        pendingJob.reset();
    }
    pendingTrust.reset();
    builtModule.reset();
    lastFailure.clear();
    lastDiagnostics.clear();
    wasDeclined = false;
}

bool ProjectBuilder::IsAbandoned(std::uint64_t generation) const
{
    return isStopping.load() || (generation != 0 && generation <= abandonedGeneration.load());
}

bool ProjectBuilder::TakeBuiltModule(Result& outResult)
{
    if (!builtModule.has_value())
    {
        return false;
    }

    outResult = *builtModule;
    builtModule.reset();
    return true;
}

void ProjectBuilder::TrustPendingCode()
{
    if (!pendingTrust.has_value())
    {
        return;
    }

    TrustQuestion question = *pendingTrust;
    pendingTrust.reset();
    LogService::Log("[Build] Trusted " + question.sourceHash + " for " + question.project.directory + ".");
    ProjectService::TrustCode(question.project.directory, {question.sourceHash});
    Request(question.project);
}

void ProjectBuilder::DeclinePendingCode()
{
    if (!pendingTrust.has_value())
    {
        return;
    }

    LogService::Log("[Build] Declined " + pendingTrust->sourceHash + "; the project stays unbuilt.");
    pendingTrust.reset();
    wasDeclined = true;
}

void ProjectBuilder::RunWorker()
{
    while (true)
    {
        Job job;
        bool isWarmUp = false;
        {
            std::unique_lock<std::mutex> lock(mutex);
            wakeUp.wait(lock, [this]()
            {
                return isStopping.load() || pendingJob.has_value() || isWarmUpWanted;
            });
            if (isStopping.load())
            {
                return;
            }
            isWarmUp = isWarmUpWanted && !pendingJob.has_value();
            isWarmUpWanted = false;
            if (!isWarmUp)
            {
                job = std::move(*pendingJob);
                pendingJob.reset();
            }
        }
        if (isWarmUp)
        {
            // What the first build would find first (WarmUp): a build
            // already waiting finds them itself, so it is not held up.
            try
            {
                WarmHostTools();
            }
            catch (const std::exception& exception)
            {
                QueueLog(std::string("[Build] Could not look for the compiler ahead: ") + exception.what());
            }
            continue;
        }

        // Nothing may escape this thread: an exception leaving it would end the
        // editor through std::terminate.
        Result result;
        try
        {
            result = Build(job);
        }
        catch (const std::exception& exception)
        {
            result = Result();
            result.project = job.project;
            result.generation = job.generation;
            result.diagnostics = std::string("The build could not be run: ") + exception.what();
        }

        std::lock_guard<std::mutex> lock(mutex);
        finishedResults.push_back(std::move(result));
    }
}

ProjectBuilder::Result ProjectBuilder::Build(const Job& job)
{
    std::string sourceHash = SourceTreeHash(job.project);

    // Nothing built and nothing run until the user says so. Asked of the list
    // on disk each time, so an answer given in another editor counts here too.
    if (!ProjectService::IsCodeTrusted(job.project.directory, {sourceHash}))
    {
        Result result;
        result.outcome = Outcome::Untrusted;
        result.project = job.project;
        result.sourceHash = sourceHash;
        result.generation = job.generation;
        return result;
    }

    return BuildTrusted(job, sourceHash);
}

ProjectBuilder::Result ProjectBuilder::BuildNow(const Project& project, Target target, Kind kind)
{
    Job job{project, 0, target, kind};
    try
    {
        return BuildTrusted(job, SourceTreeHash(project));
    }
    catch (const std::exception& exception)
    {
        Result result;
        result.project = project;
        result.diagnostics = std::string("The build could not be run: ") + exception.what();
        return result;
    }
}

ProjectBuilder::Result ProjectBuilder::BuildTrusted(const Job& job, const std::string& sourceHash)
{
    if (job.project.buildCommand.empty())
    {
        return BuildWithEditor(job, sourceHash);
    }
    if (job.target != Target::Host)
    {
        // A build of its own makes what it makes, for the machine it runs on.
        Result result;
        result.project = job.project;
        result.sourceHash = sourceHash;
        result.generation = job.generation;
        result.diagnostics = "this project is built by its own command, which builds for this machine only.\n";
        return result;
    }
    return BuildWithCommand(job, sourceHash);
}

ProjectBuilder::Result ProjectBuilder::BuildWithEditor(const Job& job, const std::string& sourceHash)
{
    Result result;
    result.project = job.project;
    result.sourceHash = sourceHash;
    result.generation = job.generation;

    // For the Windows player the editor carries to export with (sands-engine.md
    // E11a): linked against its Release runtime's import library, with that
    // runtime's C runtime. From a Mac, clang-cl and lld-link cross-build it; on
    // Windows it is this machine's cl.exe, as for the editor's own.
    bool isForWindowsKit = job.target == Target::WindowsX64;
#ifdef _WIN32
    bool isWindowsCross = false;
#else
    bool isWindowsCross = isForWindowsKit;
#endif

    // Copies, so the rest of the build holds no lock: two builds may run at
    // once, the worker's and BuildNow's.
    DeveloperTools tools;
    std::string sdkContentHash;
    std::error_code error;
    fs::path sdkInclude = fs::absolute(fs::path(Constants::ProjectSdkDir) / "include", error);
    // On Windows a module links the runtime's import library, carried beside
    // the headers; it is part of what a module is built from.
    fs::path sdkLibrary = fs::absolute(fs::path(isForWindowsKit ? Constants::WindowsSdkLibDir
                                                                : Constants::ProjectSdkDir + "/lib"),
                                       error);
    if (isWindowsCross)
    {
        std::lock_guard<std::mutex> lock(toolsMutex);
        if (!windowsCrossTools.has_value())
        {
            windowsCrossTools = DeveloperTools::FindWindowsCross();
        }
        tools = *windowsCrossTools;
        if (tools.isAvailable && windowsSdkHash.empty() && fs::is_directory(sdkInclude, error))
        {
            windowsSdkHash = SdkHash(sdkInclude.string()) + " lib " + SdkHash(sdkLibrary.string());
        }
        sdkContentHash = windowsSdkHash;
    }
    else
    {
        std::lock_guard<std::mutex> lock(toolsMutex);
        // The carried player's import library is another runtime's, so its
        // hash is kept apart from the editor's own.
        std::string& hashOfSdk = isForWindowsKit ? windowsSdkHash : sdkHash;
        FindHostTools(sdkInclude.string(), sdkLibrary.string(), hashOfSdk);
        tools = *developerTools;
        sdkContentHash = hashOfSdk;
    }
    if (!tools.isAvailable)
    {
        result.outcome = Outcome::NoToolchain;
        result.diagnostics = tools.problem;
        return result;
    }
    if (!fs::is_directory(sdkInclude, error))
    {
        // The editor runs inside its own bundle (PlatformService chdirs into its
        // Resources), so an SDK gone together with the working directory is the
        // bundle removed under a running editor: a newer build replaced it.
        std::error_code workingError;
        fs::path workingDirectory = fs::current_path(workingError);
        if (sdkInclude.empty() || workingError || !fs::is_directory(workingDirectory, workingError))
        {
            result.diagnostics = "this editor's own files were removed while it ran (a newer build of the editor "
                                 "replaced it). Close the editor and open it again.\n";
            return result;
        }
        result.diagnostics = "this build of the editor carries no " + sdkInclude.string() + ".\n";
        return result;
    }
#ifdef _WIN32
    bool linksImportLibrary = true;
#else
    bool linksImportLibrary = isWindowsCross;
#endif
    if (linksImportLibrary && !fs::is_regular_file(sdkLibrary / "ghost-engine-runtime.lib", error))
    {
#ifdef _WIN32
        result.diagnostics = isForWindowsKit
                                 ? "this build of the editor carries no Windows player to export with: it was "
                                   "built without the Build Tools' redistributable C++ runtime (BUILD.md, "
                                   "\"Windows\").\n"
                                 : "this build of the editor carries no " +
                                       (sdkLibrary / "ghost-engine-runtime.lib").string() + ".\n";
#else
        result.diagnostics = "this build of the editor carries no Windows player: it was built on a Mac without "
                             "clang-cl, lld-link and the Windows SDK (BUILD.md, \"Windows exports from a "
                             "Mac\").\n";
#endif
        return result;
    }

    fs::path directory(job.project.directory);
    std::string moduleFile = isWindowsCross ? job.project.module + ".dll"
                                            : Constants::ModuleFileName(job.project.module);
    std::vector<std::string> sources;
    for (const fs::path& file : FilesUnder(directory / "src", directory))
    {
        if (IsCompiled(file))
        {
            sources.push_back(file.generic_string());
        }
    }
    if (sources.empty())
    {
        result.diagnostics = "src/ has no .cpp file to build " + moduleFile + " from.\n";
        return result;
    }

    // Relative to the project, which is where the compiler runs: its messages
    // then name `src/Game.cpp:7:9` (`src/Game.cpp(7,9)` from cl), which is
    // what the project calls the file.
    std::vector<std::string> compileFlags;
    std::vector<std::string> linkFlags;
    // What follows the objects and the output: the linker's own options.
    std::vector<std::string> linkerFlags;
    std::vector<std::pair<std::string, std::string>> environment;
    if (isWindowsCross)
    {
        // clang-cl called as cl.exe would be (windows-port.md D1), saying it is
        // the MSVC whose STL it is handed, with the C runtime and the
        // iterator-debug level the Windows runtime the editor carries was built
        // with (Release, windows-cross-toolchain.cmake), which the module must
        // share; the SDK's headers as system headers (/imsvc). No debug
        // information: nothing on the Mac reads it. lld-link links, against the
        // carried runtime's import library and the SDK's libraries.
        compileFlags = {
            "--target=x86_64-pc-windows-msvc", "-fms-compatibility-version=19.44",
            "/nologo", "/c", "/std:c++17", "/EHsc", "/permissive-", "/utf-8", "/Zc:__cplusplus",
            (job.project.optimization == "speed") ? "/O2" : "/O1", "/MD",
            "/D_ITERATOR_DEBUG_LEVEL=0", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN", "/D_WIN32_WINNT=0x0A00",
            "/D_USE_MATH_DEFINES", "/DGLAD_GLAPI_EXPORT",
            "/I" + sdkInclude.string(), "/Isrc",
        };
        for (const std::string& includeDirectory : tools.includeDirectories)
        {
            compileFlags.push_back("/imsvc" + includeDirectory);
        }
        compileFlags.push_back("/clang:-fno-color-diagnostics");
        compileFlags.push_back("/clang:-ferror-limit=20");
        linkFlags = {"/nologo", "/DLL", "/MACHINE:X64", "/INCREMENTAL:NO", "/NOIMPLIB"};
        linkerFlags = {"/LIBPATH:" + sdkLibrary.string(), "ghost-engine-runtime.lib"};
        for (const std::string& libraryDirectory : tools.libraryDirectories)
        {
            linkerFlags.push_back("/LIBPATH:" + libraryDirectory);
        }
    }
    else
    {
#ifdef _WIN32
        // MSVC (windows-port.md D1, M5). The C runtime and the iterator-debug level
        // are those of the runtime the module will be loaded by, which it must
        // share: this editor's own, or for the carried player (an export) its
        // Release runtime's, /MD at level 0, whatever this editor was built
        // with. /X, every include and library directory spelled out, and the
        // environment below keep anything the machine has set out of it. /Z7
        // keeps the debug information in the objects, so no mspdbsrv outlives
        // the build holding a file in the directory about to be moved;
        // /PDBALTPATH has the DLL name only its .pdb. Each file is compiled with
        // /c; cl is called once more with the objects and /LD to link them, the
        // C runtime named again so the DLL's startup code is the one the
        // objects were compiled for.
        std::vector<std::string> runtimeFlags = {"/MD"};
        int iteratorDebugLevel = 0;
        if (!isForWindowsKit)
        {
#ifdef _DEBUG
            runtimeFlags = {"/MDd", "/D_DEBUG"};
#endif
            iteratorDebugLevel = _ITERATOR_DEBUG_LEVEL;
        }
        compileFlags = {
            "/nologo", "/c", "/std:c++17", "/EHsc", "/permissive-", "/utf-8", "/Zc:__cplusplus",
            (job.project.optimization == "speed") ? "/O2" : "/O1", "/Z7", "/X", "/diagnostics:column",
        };
        compileFlags.insert(compileFlags.end(), runtimeFlags.begin(), runtimeFlags.end());
        std::vector<std::string> definesAndIncludes = {
            "/D_ITERATOR_DEBUG_LEVEL=" + std::to_string(iteratorDebugLevel),
            "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN", "/D_WIN32_WINNT=0x0A00", "/D_USE_MATH_DEFINES",
            "/DGLAD_GLAPI_EXPORT",
            "/I" + sdkInclude.string(), "/Isrc",
        };
        compileFlags.insert(compileFlags.end(), definesAndIncludes.begin(), definesAndIncludes.end());
        for (const std::string& includeDirectory : tools.includeDirectories)
        {
            compileFlags.push_back("/I" + includeDirectory);
        }
        linkFlags = {"/nologo", "/LD"};
        linkFlags.insert(linkFlags.end(), runtimeFlags.begin(), runtimeFlags.end());
        // What follows the objects and /Fe: the linker's own options.
        linkerFlags = {"/link", "/DLL", "/DEBUG", "/INCREMENTAL:NO",
                       "/LIBPATH:" + sdkLibrary.string(), "ghost-engine-runtime.lib"};
        for (const std::string& libraryDirectory : tools.libraryDirectories)
        {
            linkerFlags.push_back("/LIBPATH:" + libraryDirectory);
        }
        // The compiler's environment: PATH is its own directory, where link.exe
        // and mspdbsrv.exe are; diagnostics in English; and none of the variables
        // cl and link would add to the command line.
        environment = {
            {"PATH", tools.binDirectory}, {"VSLANG", "1033"}, {"INCLUDE", ""}, {"LIB", ""},
            {"CL", ""}, {"_CL_", ""}, {"LINK", ""}, {"_LINK_", ""}};
#else
        std::vector<std::string> targetFlags = {
            "-arch", DeveloperTools::Architecture(), "-mmacosx-version-min=" + DeveloperTools::DeploymentTarget(),
            "-isysroot", tools.sdkPath,
        };
        // -O1 builds sooner and debugs better; a manifest asking for "speed"
        // gets -O2 for a game whose own loops are hot (sands-engine.md E2b).
        std::string optimizationFlag = (job.project.optimization == "speed") ? "-O2" : "-O1";
        compileFlags = {"-c", "-std=c++17", optimizationFlag, "-g", "-fPIC"};
        compileFlags.insert(compileFlags.end(), targetFlags.begin(), targetFlags.end());
        std::vector<std::string> includeFlags = {
            "-I", sdkInclude.string(),
            "-I", "src",
            "-fno-color-diagnostics", "-ferror-limit=20",
        };
        compileFlags.insert(compileFlags.end(), includeFlags.begin(), includeFlags.end());
        linkFlags = {"-dynamiclib"};
        linkFlags.insert(linkFlags.end(), targetFlags.begin(), targetFlags.end());
        std::vector<std::string> moduleFlags = {
            // Engine symbols are the host's: dyld binds them to the runtime the
            // editor already has loaded, which must stay the only copy of it.
            "-Wl,-undefined,dynamic_lookup",
            "-install_name", "@rpath/" + moduleFile,
        };
        linkFlags.insert(linkFlags.end(), moduleFlags.begin(), moduleFlags.end());
#endif
    }

    // A development module says so to its own code, and a shipping one is
    // linked without what nothing in it calls (Kind): with /DEBUG the linker
    // keeps every function there is unless told, and what only the tools left
    // out called would stay in the file. Functions that came out alike are not
    // folded into one, so a crash's address still names the one it was in.
#ifdef _WIN32
    bool isMicrosoftStyle = true;
#else
    bool isMicrosoftStyle = isWindowsCross;
#endif
    if (job.kind == Kind::Development)
    {
        compileFlags.push_back(isMicrosoftStyle ? "/DGHOST_DEVELOPMENT_GAME" : "-DGHOST_DEVELOPMENT_GAME");
    }
    else if (isMicrosoftStyle)
    {
        linkerFlags.push_back("/OPT:REF");
        linkerFlags.push_back("/OPT:NOICF");
    }
    else
    {
        linkFlags.push_back("-Wl,-dead_strip");
    }

    // Everything the module is made from, and nothing else — not where the
    // bundle or the project is, which are hashed by what is in them.
    ContentHash hash;
    hash.Add("ghost project module builder " + std::to_string(kBuilderVersion) + " abi " +
             std::to_string(GHOST_MODULE_ABI_VERSION) + "\n");
    hash.Add("code " + sourceHash + "\nsdk " + sdkContentHash + "\n");
    hash.Add("compiler " + tools.compilerPath + "\n" + tools.compilerVersion + "\n");
    if (!tools.toolchainIdentity.empty())
    {
        hash.Add("toolchain " + tools.toolchainIdentity + "\n");
    }
    for (const std::string& flag : compileFlags)
    {
        hash.Add(Replaced(Replaced(flag, sdkInclude.string(), "<sdk>"), sdkLibrary.string(), "<sdk lib>") + "\n");
    }
    hash.Add("link\n");
    for (const std::string& flag : linkFlags)
    {
        hash.Add(flag + "\n");
    }
    for (const std::string& flag : linkerFlags)
    {
        hash.Add(Replaced(flag, sdkLibrary.string(), "<sdk lib>") + "\n");
    }
    for (const std::string& source : sources)
    {
        hash.Add("compiles " + source + "\n");
    }
    std::string moduleHash = hash.Hex();

    fs::path cacheDirectory = Constants::ModuleCacheDir();
    fs::path moduleDirectory = cacheDirectory / moduleHash;
    fs::path modulePath = moduleDirectory / moduleFile;
    result.modulePath = modulePath.string();

    if (fs::exists(modulePath, error))
    {
        // Wanted again, so as far as pruning goes it is the newest there is,
        // and about to be opened: a sibling's pruning spares it from now.
        fs::last_write_time(moduleDirectory, fs::file_time_type::clock::now(), error);
        GameLoader::MarkInUse(modulePath.string());
        result.outcome = Outcome::Cached;
        return result;
    }

    // Built where nothing looks and moved into place whole, so a half-written
    // module never has a name anything would open.
    static std::atomic<unsigned> buildCount{0};
    fs::path buildDirectory = cacheDirectory / kBuildingDirectory /
                              (moduleHash + "-" + std::to_string(ProcessId()) + "-" + std::to_string(buildCount.fetch_add(1)));
    fs::remove_all(buildDirectory, error);
    fs::create_directories(buildDirectory, error);

    // What every object of this build is made from but its own source and the
    // project's headers it reads. The project's directory is in it because
    // the object's debug information names it: two projects with the same
    // file never share an object.
    ContentHash objectBase;
    objectBase.Add("ghost project object " + std::to_string(kBuilderVersion) + " abi " +
                   std::to_string(GHOST_MODULE_ABI_VERSION) + "\n");
    objectBase.Add("project " + fs::absolute(directory, error).lexically_normal().generic_string() + "\n");
    objectBase.Add("sdk " + sdkContentHash + "\n");
    objectBase.Add("compiler " + tools.compilerPath + "\n" + tools.compilerVersion + "\n");
    if (!tools.toolchainIdentity.empty())
    {
        objectBase.Add("toolchain " + tools.toolchainIdentity + "\n");
    }
    for (const std::string& flag : compileFlags)
    {
        objectBase.Add(Replaced(flag, sdkInclude.string(), "<sdk>") + "\n");
    }

    // A header's content hash, read once a build; empty for one that is gone,
    // which no recorded hash matches.
    fs::path projectDirectory = fs::absolute(directory, error).lexically_normal();
    std::map<std::string, std::string> headerHashes;
    auto headerHash = [&projectDirectory, &headerHashes](const std::string& header)
    {
        auto found = headerHashes.find(header);
        if (found != headerHashes.end())
        {
            return found->second;
        }
        std::error_code fileError;
        std::string text;
        if (fs::is_regular_file(projectDirectory / header, fileError))
        {
            ContentHash fileHash;
            fileHash.AddFile(projectDirectory / header);
            text = fileHash.Hex();
        }
        headerHashes[header] = text;
        return text;
    };

    // Each source's object: kept from an earlier build when its source and
    // every project header it read last time are unchanged, compiled
    // otherwise. A compile goes in the build directory — in the project's it
    // would be a file under src/ the next hash takes for code — and is moved
    // into the store once it has built.
    fs::path storeDirectory = cacheDirectory / kObjectsDirectory;
    fs::path objectDirectory = buildDirectory / "objects";
    fs::create_directories(objectDirectory, error);
    std::vector<std::string> objects(sources.size());
    std::vector<std::string> objectKeys(sources.size());
    std::vector<std::string> linkedEntries(sources.size());
    std::vector<Compile> compiles;
    std::vector<size_t> compiledSources;
    for (size_t sourceIndex = 0; sourceIndex < sources.size(); ++sourceIndex)
    {
        ContentHash keyHash = objectBase;
        keyHash.Add("source " + sources[sourceIndex] + "\n");
        keyHash.AddFile(directory / sources[sourceIndex]);
        objectKeys[sourceIndex] = keyHash.Hex();

        std::optional<std::string> kept = FindKeptObject(storeDirectory / objectKeys[sourceIndex], headerHash);
        if (kept.has_value())
        {
            fs::path entryDirectory = storeDirectory / objectKeys[sourceIndex] / *kept;
            // Used again: as far as the grace period goes, it is new.
            fs::last_write_time(entryDirectory, fs::file_time_type::clock::now(), error);
            objects[sourceIndex] = (entryDirectory / kStoredObjectFile).string();
            linkedEntries[sourceIndex] = objectKeys[sourceIndex] + "/" + *kept;
            continue;
        }

        std::string objectName = ObjectName(sourceIndex, sources[sourceIndex]);
        fs::path objectPath = objectDirectory / objectName;
        std::vector<std::string> arguments = {tools.compilerPath};
        arguments.insert(arguments.end(), compileFlags.begin(), compileFlags.end());
        if (isWindowsCross)
        {
            // The headers it read as clang++'s make rule, which this Mac reads.
            arguments.push_back("/clang:-MD");
            arguments.push_back("/clang:-MF" + (objectDirectory / (objectName + ".d")).string());
            arguments.push_back("/Fo" + objectPath.string());
        }
        else
        {
#ifdef _WIN32
            arguments.push_back("/sourceDependencies");
            arguments.push_back((objectDirectory / (objectName + ".json")).string());
            arguments.push_back("/Fo" + objectPath.string());
#else
            arguments.push_back("-MD");
            arguments.push_back("-MF");
            arguments.push_back((objectDirectory / (objectName + ".d")).string());
            arguments.push_back("-o");
            arguments.push_back(objectPath.string());
#endif
        }
        arguments.push_back(sources[sourceIndex]);

        Compile compile;
        compile.source = sources[sourceIndex];
        compile.arguments = WithResponseFile(arguments, objectDirectory / (objectName + ".rsp"));
        compiles.push_back(std::move(compile));
        compiledSources.push_back(sourceIndex);
        objects[sourceIndex] = objectPath.string();
    }

    if (compiles.empty())
    {
        QueueLog("[Build] Linking the " + std::to_string(sources.size()) + " kept file(s) of " +
                 directory.filename().string() + " into " + moduleFile + ".");
    }
    else
    {
        QueueLog("[Build] Compiling " + std::to_string(compiles.size()) + " of " + std::to_string(sources.size()) +
                 " file(s) of " + directory.filename().string() + " into " + moduleFile + " (" +
                 std::to_string(sources.size() - compiles.size()) + " kept), " +
                 std::to_string(std::min(ParallelCompiles(), compiles.size())) + " at once.");
    }

    auto startTime = std::chrono::steady_clock::now();
    RunCompiles(compiles, job.project.directory, environment, job.generation);
    auto compiledTime = std::chrono::steady_clock::now();

    // What the compilers said, in the order of the sources, as one compiler
    // given them all would have said it.
    std::string compilerName = fs::path(tools.compilerPath).filename().string();
    std::vector<std::string> outputLines;
    bool compilesFailed = false;
    for (const Compile& compile : compiles)
    {
        outputLines.insert(outputLines.end(), compile.outputLines.begin(), compile.outputLines.end());
        if (compile.exitCode == 0)
        {
            continue;
        }
        compilesFailed = true;
        if (compile.outputLines.empty())
        {
            outputLines.push_back(compilerName + (compile.startFailure.empty()
                                                      ? " failed on " + compile.source + " and said nothing."
                                                      : " did not start: " + compile.startFailure));
        }
    }

    // Every object that built goes into the store, before the link, so the
    // module is linked from — and its debug information names — objects that
    // stay where they are. Kept when another file failed or the build was
    // given up too: each is good on its own, and the next build need not
    // compile it again.
    for (size_t compileIndex = 0; compileIndex < compiles.size(); ++compileIndex)
    {
        if (compiles[compileIndex].exitCode != 0)
        {
            continue;
        }
        size_t sourceIndex = compiledSources[compileIndex];
        std::optional<std::string> entry = KeepObject(objects[sourceIndex], storeDirectory / objectKeys[sourceIndex],
                                                      projectDirectory, sources[sourceIndex], headerHash);
        if (entry.has_value())
        {
            objects[sourceIndex] = (storeDirectory / objectKeys[sourceIndex] / *entry / kStoredObjectFile).string();
            linkedEntries[sourceIndex] = objectKeys[sourceIndex] + "/" + *entry;
        }
    }

    // Its project was left while it compiled: nothing to link for anyone.
    if (IsAbandoned(job.generation))
    {
        result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
        result.outcome = Outcome::Cancelled;
        fs::remove_all(buildDirectory, error);
        return result;
    }

    int exitCode = -1;
    if (!compilesFailed)
    {
        std::vector<std::string> arguments = {isWindowsCross ? tools.linkerPath : tools.compilerPath};
        arguments.insert(arguments.end(), linkFlags.begin(), linkFlags.end());
        arguments.insert(arguments.end(), objects.begin(), objects.end());
        if (isWindowsCross)
        {
            arguments.push_back("/OUT:" + (buildDirectory / moduleFile).string());
            arguments.insert(arguments.end(), linkerFlags.begin(), linkerFlags.end());
        }
        else
        {
#ifdef _WIN32
            arguments.push_back("/Fe" + (buildDirectory / moduleFile).string());
            arguments.insert(arguments.end(), linkerFlags.begin(), linkerFlags.end());
            arguments.push_back("/PDB:" + (buildDirectory / (job.project.module + ".pdb")).string());
            arguments.push_back("/PDBALTPATH:%_PDB%");
#else
            arguments.push_back("-o");
            arguments.push_back((buildDirectory / moduleFile).string());
#endif
        }
        arguments = WithResponseFile(arguments, buildDirectory / "args.rsp");

        size_t linesBeforeLink = outputLines.size();
        exitCode = Process::RunStreaming({arguments, job.project.directory, true, environment},
                                         [this, &outputLines, &job](const std::string& line)
        {
            outputLines.push_back(line);
            return !IsAbandoned(job.generation);
        });
        if (exitCode != 0 && outputLines.size() == linesBeforeLink)
        {
            std::string startFailure = Process::LastStartFailure();
            outputLines.push_back(compilerName + (startFailure.empty() ? " failed to link and said nothing."
                                                                       : " did not start: " + startFailure));
        }
    }

    if (exitCode != 0 || !fs::exists(buildDirectory / moduleFile, error))
    {
        result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
        result.outcome = Outcome::Failed;
        result.diagnostics = outputLines.empty() ? compilerName + " failed and said nothing.\n" : LastLines(outputLines);
        fs::remove_all(buildDirectory, error);
        return result;
    }

    auto linkedTime = std::chrono::steady_clock::now();
#ifndef _WIN32
    // One clang++ call that compiled and linked ran dsymutil itself; a link of
    // objects does not, and the objects are about to go. The debug information
    // is gathered beside the module, where lldb looks for it. A module without
    // it still runs, so a dsymutil that fails is said and not a failure.
    fs::path dsymutilPath = fs::path(tools.compilerPath).parent_path() / "dsymutil";
    if (!isWindowsCross && fs::exists(dsymutilPath, error))
    {
        std::vector<std::string> dsymutilLines;
        int dsymutilExit = Process::RunStreaming({{dsymutilPath.string(), (buildDirectory / moduleFile).string()},
                                                  job.project.directory, true},
                                                 [this, &dsymutilLines, &job](const std::string& line)
        {
            dsymutilLines.push_back(line);
            return !IsAbandoned(job.generation);
        });
        if (dsymutilExit != 0)
        {
            QueueLog("[Build] dsymutil could not gather " + moduleFile + "'s debug information:\n" +
                     WithoutTrailingNewline(LastLines(dsymutilLines)));
        }
    }
#endif
    fs::remove_all(objectDirectory, error);
    {
        // What PruneCache keeps the store's entries for.
        std::ofstream linkedOut(buildDirectory / kLinkedObjectsFile, std::ios::binary);
        for (const std::string& entry : linkedEntries)
        {
            if (!entry.empty())
            {
                linkedOut << entry << "\n";
            }
        }
    }
    auto finishedTime = std::chrono::steady_clock::now();
    result.seconds = std::chrono::duration<double>(finishedTime - startTime).count();
    QueueLog("[Build] Compiled in " + Seconds(std::chrono::duration<double>(compiledTime - startTime).count()) +
             " s, linked in " + Seconds(std::chrono::duration<double>(linkedTime - compiledTime).count()) +
             " s, debug information in " + Seconds(std::chrono::duration<double>(finishedTime - linkedTime).count()) +
             " s.");

    // The whole directory moves, debug symbols and all, so lldb still finds
    // them beside the module. A build of the same code that finished first —
    // the worker's beside BuildNow's, or another editor's sharing this data
    // folder (editor-tabs.md M1) — keeps its place, and this one is Cached:
    // that module may already be loaded. The rename is tried first and the
    // place cleared only when it failed with no module there, so a sibling's
    // module that arrives between a look and a removal is never removed.
    bool isPlacedBySomeoneElse = false;
    if (fs::exists(modulePath, error))
    {
        isPlacedBySomeoneElse = true;
    }
    else
    {
        error.clear();
        fs::rename(buildDirectory, moduleDirectory, error);
        for (int attempt = 0; error && attempt < 2; attempt++)
        {
            if (fs::exists(modulePath, error))
            {
                isPlacedBySomeoneElse = true;
                break;
            }
            // A directory left without its module (a build that died while it
            // was being placed), or on Windows a DLL Windows Defender holds
            // for a moment after it is written.
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            error.clear();
            fs::remove_all(moduleDirectory, error);
            error.clear();
            fs::rename(buildDirectory, moduleDirectory, error);
        }
    }
    if (isPlacedBySomeoneElse)
    {
        fs::remove_all(buildDirectory, error);
        fs::last_write_time(moduleDirectory, fs::file_time_type::clock::now(), error);
        GameLoader::MarkInUse(modulePath.string());
        result.outcome = Outcome::Cached;
        return result;
    }
    if (!fs::exists(modulePath, error))
    {
        result.outcome = Outcome::Failed;
        result.diagnostics = fs::path(tools.compilerPath).filename().string() +
                             " built the module, but it could not be moved into " + moduleDirectory.string() + ".\n";
        fs::remove_all(buildDirectory, error);
        return result;
    }

    // Marked before anything prunes: from here until it is opened, a
    // sibling's pruning would otherwise take it as the oldest it may remove
    // (editor-tabs.md M1, met by four editors on one cache).
    GameLoader::MarkInUse(modulePath.string());
    result.outcome = Outcome::Built;
    PruneCache();
    return result;
}

ProjectBuilder::Result ProjectBuilder::BuildWithCommand(const Job& job, const std::string& sourceHash)
{
    Result result;
    result.project = job.project;
    result.sourceHash = sourceHash;
    result.generation = job.generation;

    std::string commandLine;
    for (const std::string& argument : job.project.buildCommand)
    {
        commandLine += (commandLine.empty() ? "" : " ") + argument;
    }
    QueueLog("[Build] Running " + commandLine + " in " + job.project.directory + ".");
    if (job.generation != 0)
    {
        std::lock_guard<std::mutex> lock(mutex);
        workGeneration = job.generation;
    }

    auto startTime = std::chrono::steady_clock::now();
    std::vector<std::string> outputLines;
    int exitCode = Process::RunStreaming({job.project.buildCommand, job.project.directory, true},
                                         [this, &outputLines, &job](const std::string& line)
    {
        outputLines.push_back(line);
        return !IsAbandoned(job.generation);
    });
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    if (IsAbandoned(job.generation))
    {
        result.outcome = Outcome::Cancelled;
        return result;
    }

    std::string startFailure = Process::LastStartFailure();
    if (!startFailure.empty())
    {
        // Never started: a script on Windows, a program that is not there.
        result.outcome = Outcome::Failed;
        result.diagnostics = "build: " + startFailure + "\n";
        QueueLog("[Build] build: " + startFailure);
        return result;
    }
    if (exitCode != 0)
    {
        result.outcome = Outcome::Failed;
        result.diagnostics = outputLines.empty() ? commandLine + " failed (exit code " + std::to_string(exitCode) +
                                                       ") and said nothing.\n"
                                                 : LastLines(outputLines);
        return result;
    }

    result.modulePath = ProjectService::ResolveModulePath(job.project.directory, job.project.module);
    std::error_code error;
    if (!fs::is_regular_file(result.modulePath, error))
    {
        result.outcome = Outcome::Failed;
        result.diagnostics = commandLine + " succeeded but left no " + result.modulePath + ".\n";
        return result;
    }

    result.outcome = Outcome::Built;
    return result;
}

void ProjectBuilder::RunCompiles(std::vector<Compile>& compiles, const std::string& workingDirectory,
                                 const std::vector<std::pair<std::string, std::string>>& environment,
                                 std::uint64_t generation)
{
    if (generation != 0)
    {
        std::lock_guard<std::mutex> lock(mutex);
        progressGeneration = generation;
        progressNeeded = compiles.size();
        progressFinished = 0;
        workGeneration = generation;
    }

    // The largest sources first, so the longest compile is not the one left
    // running alone at the end: Cities, 9 at once, 4.0 s against 4.7 s in name
    // order. Size stands in for the time a file takes.
    std::vector<size_t> order(compiles.size());
    std::vector<std::uintmax_t> sizes(compiles.size(), 0);
    for (size_t compileIndex = 0; compileIndex < compiles.size(); ++compileIndex)
    {
        std::error_code error;
        order[compileIndex] = compileIndex;
        std::uintmax_t size = fs::file_size(fs::path(workingDirectory) / compiles[compileIndex].source, error);
        sizes[compileIndex] = error ? 0 : size;
    }
    std::stable_sort(order.begin(), order.end(),
                     [&sizes](size_t first, size_t second)
                     {
                         return sizes[first] > sizes[second];
                     });

    // Every thread takes the next compile no other has taken, until none is
    // left; a compile writes only its own entry, read after the join.
    std::atomic<size_t> nextCompile{0};
    auto compileUntilDone = [this, &compiles, &order, &workingDirectory, &environment, &nextCompile, generation]()
    {
        for (size_t orderIndex = nextCompile.fetch_add(1); orderIndex < order.size();
             orderIndex = nextCompile.fetch_add(1))
        {
            Compile& compile = compiles[order[orderIndex]];
            if (IsAbandoned(generation))
            {
                continue;
            }

            // Nothing may escape a thread: it would end the editor.
            try
            {
                compile.exitCode = Process::RunStreaming({compile.arguments, workingDirectory, true, environment},
                                                         [this, &compile, generation](const std::string& line)
                {
                    compile.outputLines.push_back(line);
                    return !IsAbandoned(generation);
                });
                compile.startFailure = Process::LastStartFailure();
            }
            catch (const std::exception& exception)
            {
                compile.exitCode = -1;
                compile.startFailure = exception.what();
            }

            if (generation != 0)
            {
                std::lock_guard<std::mutex> lock(mutex);
                ++progressFinished;
            }
        }
    };

    // The calling thread is one of them. A thread the system will not start
    // leaves its share to the others.
    size_t threadCount = std::min(ParallelCompiles(), compiles.size());
    std::vector<std::thread> threads;
    for (size_t threadIndex = 1; threadIndex < threadCount; ++threadIndex)
    {
        try
        {
            threads.emplace_back(compileUntilDone);
        }
        catch (const std::system_error&)
        {
            break;
        }
    }
    compileUntilDone();
    for (std::thread& thread : threads)
    {
        thread.join();
    }
}

void ProjectBuilder::FindHostTools(const std::string& sdkInclude, const std::string& sdkLibrary, std::string& hashOfSdk)
{
    if (!developerTools.has_value())
    {
        developerTools = DeveloperTools::Find();
    }
    std::error_code error;
    if (developerTools->isAvailable && hashOfSdk.empty() && fs::is_directory(sdkInclude, error))
    {
        hashOfSdk = SdkHash(sdkInclude);
#ifdef _WIN32
        hashOfSdk += " lib " + SdkHash(sdkLibrary);
#endif
    }
}

void ProjectBuilder::WarmHostTools()
{
    // The editor's own build's: what BuildWithEditor finds for Target::Host.
    auto startTime = std::chrono::steady_clock::now();
    std::error_code error;
    fs::path sdkInclude = fs::absolute(fs::path(Constants::ProjectSdkDir) / "include", error);
    fs::path sdkLibrary = fs::absolute(fs::path(Constants::ProjectSdkDir + "/lib"), error);
    bool isAvailable = false;
    {
        std::lock_guard<std::mutex> lock(toolsMutex);
        FindHostTools(sdkInclude.string(), sdkLibrary.string(), sdkHash);
        isAvailable = developerTools->isAvailable;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    QueueLog(std::string("[Build] ") + (isAvailable ? "Found the compiler and hashed the SDK" : "Looked for the compiler") +
             " ahead of the first build, in " + std::to_string((int)std::lround(seconds * 1000.0)) + " ms.");
}

bool ProjectBuilder::IsWorking()
{
    std::lock_guard<std::mutex> lock(mutex);
    return IsBusy() && workGeneration == requestedGeneration;
}

void ProjectBuilder::WarmUp()
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        isWarmUpWanted = true;
    }
    wakeUp.notify_all();
}

bool ProjectBuilder::CompileProgress(size_t& outFinished, size_t& outNeeded)
{
    std::lock_guard<std::mutex> lock(mutex);
    if (!IsBusy() || progressGeneration != requestedGeneration)
    {
        return false;
    }
    outFinished = progressFinished;
    outNeeded = progressNeeded;
    return true;
}

std::string ProjectBuilder::SdkHash(const std::string& includeDirectory)
{
    ContentHash hash;
    for (const fs::path& file : FilesUnder(includeDirectory, includeDirectory))
    {
        hash.Add("file " + file.generic_string() + "\n");
        hash.AddFile(fs::path(includeDirectory) / file);
    }
    return hash.Hex();
}

void ProjectBuilder::PruneCache()
{
    std::error_code error;
    std::vector<std::pair<fs::file_time_type, fs::path>> modules;
    for (const fs::directory_entry& entry : fs::directory_iterator(Constants::ModuleCacheDir(), error))
    {
        std::string name = entry.path().filename().string();
        // A directory a loaded module came from is not pruned: on Windows a
        // mapped DLL cannot be deleted (GameLoader opens copies there, so this
        // is insurance; on macOS the first open of a module is in place). Nor
        // is one a live sibling editor sharing this data folder has loaded.
        if (!entry.is_directory(error) || name == kBuildingDirectory || name == kReloadedDirectory ||
            name == kObjectsDirectory || GameLoader::IsOpen(entry.path().string()) ||
            IsLoadedByLiveProcess(entry.path()))
        {
            continue;
        }
        modules.push_back({entry.last_write_time(error), entry.path()});
    }

    size_t keptModules = KeptModules();
    if (modules.size() > keptModules)
    {
        std::sort(modules.begin(), modules.end(),
                  [](const auto& first, const auto& second)
                  {
                      return first.first > second.first;
                  });
        for (size_t moduleIndex = keptModules; moduleIndex < modules.size(); ++moduleIndex)
        {
            fs::remove_all(modules[moduleIndex].second, error);
        }
    }

    // The store keeps what a module still here was linked from — the open
    // ones' too — and what was used too recently to tell
    // (parallel-project-builds.md D3).
    std::set<std::string> linkedEntries;
    for (const fs::directory_entry& entry : fs::directory_iterator(Constants::ModuleCacheDir(), error))
    {
        std::ifstream linkedIn(entry.path() / kLinkedObjectsFile, std::ios::binary);
        std::string line;
        while (std::getline(linkedIn, line))
        {
            linkedEntries.insert(line);
        }
    }
    fs::path storeDirectory = fs::path(Constants::ModuleCacheDir()) / kObjectsDirectory;
    auto oldestKept = fs::file_time_type::clock::now() - kObjectGracePeriod;
    for (const fs::directory_entry& keyEntry : fs::directory_iterator(storeDirectory, error))
    {
        std::error_code keyError;
        for (const fs::directory_entry& objectEntry : fs::directory_iterator(keyEntry.path(), keyError))
        {
            std::string id = keyEntry.path().filename().string() + "/" + objectEntry.path().filename().string();
            std::error_code entryError;
            if (linkedEntries.count(id) == 0 && objectEntry.last_write_time(entryError) < oldestKept)
            {
                fs::remove_all(objectEntry.path(), entryError);
            }
        }
        // Removed only when empty.
        fs::remove(keyEntry.path(), keyError);
    }
}

void ProjectBuilder::QueueLog(const std::string& line)
{
    std::lock_guard<std::mutex> lock(mutex);
    pendingLogLines.push_back(line);
}
