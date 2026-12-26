#pragma once

#include "Contexts/IAppContextUnit.h"
#include "Contexts/Editor/Builder/DeveloperTools.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// Builds a project's own module (every-project-native.md D3, D8).
//
// A project is C++ in its own directory, and something has to turn it into
// the module its manifest names. One of two things does, and the manifest says
// which:
//
// - A manifest with a `build` argv is built by running it in the project's
//   directory (Process, no shell). It leaves the module beside the manifest,
//   where the project's module has always been looked for. This is how Cities
//   builds, with CMake and a checkout of the engine.
// - Any other project with a `src/` is built by the editor itself: clang++
//   (cl.exe on Windows) compiles each .cpp under `src/` on its own, against the
//   headers in the editor's own bundle (Constants::ProjectSdkDir) and nothing
//   else, the machine's cores less one at a time (parallel-project-builds.md
//   M1), and one more call links the objects into
//   Constants::ModuleCacheDir()/<hash>/<module>. The hash
//   covers what the module is made from — the sources, the SDK, the flags and
//   the compiler — so an unchanged project, reopened, is never built twice,
//   and a new build never takes the path of a loaded module. Each object is
//   kept too, in ModuleCacheDir()/objects/, and compiled again only when its
//   source, a project header it read (as the compiler listed them), the SDK,
//   the flags or the compiler changed: one file edited compiles one file. An
//   object lives as long as a kept module was linked from it. Nothing needs to
//   be installed for this but the Command Line Tools.
//
// Neither runs code the project has not been trusted with. Before anything is
// built or run, the project's code is hashed (SourceTreeHash) and looked for
// among the hashes recorded as trusted beside its path in the project list
// (ProjectService::IsCodeTrusted). Code that is not there waits for the user to
// answer the question the main scene draws from PendingTrust(); code the
// editor wrote itself is recorded as it is written.
//
// Threading: every build, and the hashing before it, runs on `worker`, a
// joinable member joined in Shutdown. The main thread only queues work
// (Request) and collects what came of it (Update, TakeBuiltModule), both under
// `mutex`; what the worker has to say is logged from Update, on the main
// thread. Everything outside `mutex` below is the main thread's alone.
class ProjectBuilder : public IAppContextUnit
{
public:
    // What is built, as its manifest says.
    struct Project
    {
        std::string directory;
        std::string module;
        // The manifest's `build` argv; empty for a project the editor builds.
        std::vector<std::string> buildCommand;
        // The manifest's "optimization": "speed" compiles the module at -O2
        // (/O2), anything else at the default -O1 (/O1). It is among the
        // flags every module and object is keyed by, so a change rebuilds.
        std::string optimization;
    };

    // Which runtime a module is built for. The editor runs what it builds for
    // its own (Host); for a Windows export it builds one for the Release
    // Windows player it carries (sands-engine.md E11a), which it never loads:
    // /MD at iterator-debug level 0, linked with the import library of that
    // player's runtime (Constants::WindowsSdkLibDir). A Mac compiles it with
    // clang-cl and lld-link against Microsoft's C runtime and Windows SDK
    // (DeveloperTools::FindWindowsCross); a Windows editor, whose own Debug
    // runtime uses the Debug C runtime no player may carry, with its cl.exe.
    enum class Target
    {
        Host,
        WindowsX64
    };

    // Whom a module is built for. A development one, what the editor plays and
    // an export whose project asks for "developerCode" carries
    // (ExportSettings), is compiled with GHOST_DEVELOPMENT_GAME defined: what
    // a game keeps for its own developers (an admin screen, a test level, a
    // free camera) goes between `#ifdef GHOST_DEVELOPMENT_GAME` and its
    // #endif, and is not in any other export at all. A shipping one, every
    // other export's, is compiled without it and linked with nothing that
    // nothing calls. It is the development one that is marked, so a build that
    // forgot to say leaves the tools out rather than hands them out.
    enum class Kind
    {
        Development,
        Shipping
    };

    enum class Outcome
    {
        // The editor's compiler or the project's own build ran just now.
        Built,
        // The editor had built exactly this before, and nothing ran.
        Cached,
        // It ran and failed.
        Failed,
        // There is nothing to compile with.
        NoToolchain,
        // The code is not recorded as trusted; nothing ran.
        Untrusted,
        // Its project was left while it ran (ForgetProject), and it stopped.
        Cancelled
    };

    // What came of one request.
    struct Result
    {
        Outcome outcome = Outcome::Failed;
        Project project;
        // Where the module is, once it exists: what GameLoader opens.
        std::string modulePath;
        // The hash of the project's code (SourceTreeHash), which is what trust
        // is recorded under.
        std::string sourceHash;
        // Everything the compiler or the build said, whole, when it failed; or
        // what to install, with no compiler.
        std::string diagnostics;
        double seconds = 0.0;
        // Which Request this answers.
        std::uint64_t generation = 0;

        bool Succeeded() const
        {
            return outcome == Outcome::Built || outcome == Outcome::Cached;
        }
    };

    void Bind() override;
    // Collects what the worker finished and logs it.
    void Update() override;
    void Shutdown() override;

    // Whether the editor builds this project itself: it names no `build`, and
    // it has a `src/` to build.
    static bool IsBuiltByEditor(const Project& project);

    // The active project, as the project service holds it.
    static Project ActiveProject();

    // What the project's code hashes to: every file under `src/`, the
    // manifest's module and build argv, and — for a project built by its own
    // command — the build files beside the manifest (CMakeLists.txt and any
    // *.cmake, *.sh, *.py or Makefile). Files whose names start with a dot are
    // left out. Its data (scene.json, a city's save) is not code and is left
    // out too, so saving a world never asks about trust again. Reads the
    // files; safe from any thread.
    static std::string SourceTreeHash(const Project& project);

    // Builds the project now, on the calling thread, and says what came of it,
    // without asking about trust or handing anything to the main thread: the
    // caller has decided the code may be built. For an export, which builds
    // for its own target (every-project-native.md M3). Safe from any thread; a module
    // it builds is what a later Request finds in the cache. For a `target`
    // other than the host only a project the editor builds can be built; its
    // module is kept in the same cache, under a hash of its own, and so is a
    // shipping one beside the development one of the same code. A project
    // built by its own command makes the one module it makes, whatever `kind`.
    Result BuildNow(const Project& project, Target target = Target::Host, Kind kind = Kind::Development);

    // Queues a build of the project, and returns at once. Only the newest
    // request waiting is kept; a result for one since superseded is logged and
    // not handed over.
    void Request(const Project& project);

    // Drops everything about the project it was last asked to build: a build
    // waiting is dropped, one running is stopped — its compilers ended, the
    // objects already compiled kept, the rest given up as Cancelled — and a
    // question waiting or a failure shown goes. For opening a project and
    // leaving one, Home during a build among them.
    void ForgetProject();

    // Whether the newest request is still being built.
    bool IsBusy() const
    {
        return finishedGeneration != requestedGeneration;
    }

    // How far the newest request's compiles have come: the files compiled of
    // those it compiles, kept objects left out. Once its compiles have begun it
    // says so until the build ends, so finished equal to needed (zero of zero
    // when every object was kept) is the link and the debug information after
    // them. False before they begin — hashing — for a project's own build, and
    // for any build but the newest request's (parallel-project-builds.md M3).
    bool CompileProgress(size_t& outFinished, size_t& outNeeded);

    // Whether the newest request has begun work that takes its time: its
    // compiles (or the link after kept objects), or the project's own build
    // command. False while it only asks whether the module it would make is
    // kept already (finding the compiler, hashing the SDK and the sources),
    // which is all a project whose module is kept ever does: the Build and
    // Game cards' bar waits for this, so such a project never shows it.
    bool IsWorking();

    // Has the worker find this machine's compiler and hash the SDK before
    // any build asks for them, so a project opened first answers sooner.
    // Called once at start by an editor that opens projects (not a window's
    // shell); a build already waiting is not held up by it.
    void WarmUp();

    // The newest request's module, once it built, handed over once.
    bool TakeBuiltModule(Result& outResult);

    // What the newest request's failure was, one line long, for the top bar;
    // empty when it did not fail. The whole of what was said is in the log.
    const std::string& LastFailure() const
    {
        return lastFailure;
    }

    // The whole of what that failure said — every compiler error, in source
    // order — for a caller that shows more than a line (the build command).
    const std::string& LastDiagnostics() const
    {
        return lastDiagnostics;
    }

    // The user said no to building the newest request's code, which is not a
    // failure and is not said as one.
    bool WasDeclined() const
    {
        return wasDeclined;
    }

    // Code the project has not trusted, waiting on the user.
    struct TrustQuestion
    {
        Project project;
        std::string sourceHash;
    };
    const std::optional<TrustQuestion>& PendingTrust() const
    {
        return pendingTrust;
    }

    // The two answers. Yes records the code as trusted for the project and
    // builds it; no leaves the project unbuilt until it is opened again.
    void TrustPendingCode();
    void DeclinePendingCode();

private:
    struct Job
    {
        Project project;
        std::uint64_t generation = 0;
        Target target = Target::Host;
        Kind kind = Kind::Development;
    };

    // One source file's compile: its argv, and what came of it.
    struct Compile
    {
        std::string source;
        std::vector<std::string> arguments;
        int exitCode = -1;
        std::vector<std::string> outputLines;
        std::string startFailure;
    };

    void RunWorker();
    // Whether a build should stop: the editor is closing, or the build was for
    // a request ForgetProject has since given up. BuildNow's (generation 0)
    // stops only with the editor.
    bool IsAbandoned(std::uint64_t generation) const;
    Result Build(const Job& job);
    Result BuildTrusted(const Job& job, const std::string& sourceHash);
    Result BuildWithEditor(const Job& job, const std::string& sourceHash);
    Result BuildWithCommand(const Job& job, const std::string& sourceHash);
    // Runs every compile, as many at once as ParallelCompiles says, on threads
    // of its own and the calling one, all joined before it returns. Each stops
    // when the editor does.
    // A build for a Request counts its finished compiles into the progress
    // (`generation`, nonzero); BuildNow's, generation 0, does not.
    void RunCompiles(std::vector<Compile>& compiles, const std::string& workingDirectory,
                     const std::vector<std::pair<std::string, std::string>>& environment,
                     std::uint64_t generation);
    std::string SdkHash(const std::string& includeDirectory);
    // This machine's compiler found and the SDK hashed into hashOfSdk, each
    // once a run; the caller holds `toolsMutex`.
    void FindHostTools(const std::string& sdkInclude, const std::string& sdkLibrary, std::string& hashOfSdk);
    // WarmUp's work, on the worker.
    void WarmHostTools();
    void PruneCache();
    void QueueLog(const std::string& line);

    std::thread worker;
    std::mutex mutex;
    std::condition_variable wakeUp;
    std::atomic<bool> isStopping{false};
    // Every request up to this one was given up by ForgetProject.
    std::atomic<std::uint64_t> abandonedGeneration{0};

    // Everything below is guarded by `mutex`.
    std::optional<Job> pendingJob;
    std::vector<Result> finishedResults;
    std::vector<std::string> pendingLogLines;
    // The compiles of the worker's build: which request it answers, how many
    // it runs and how many have finished.
    std::uint64_t progressGeneration = 0;
    size_t progressNeeded = 0;
    size_t progressFinished = 0;
    // The request whose build has begun its work (IsWorking).
    std::uint64_t workGeneration = 0;
    // WarmUp asked for and not yet done.
    bool isWarmUpWanted = false;

    // Found on the first build that needs them, by the worker or by
    // BuildNow on another thread, under `toolsMutex`.
    std::mutex toolsMutex;
    std::optional<DeveloperTools> developerTools;
    std::string sdkHash;
    // The same for a module built for Windows on a Mac: the cross tools, and
    // the headers' hash with the carried import library's.
    std::optional<DeveloperTools> windowsCrossTools;
    std::string windowsSdkHash;

    // The main thread's.
    std::uint64_t requestedGeneration = 0;
    std::uint64_t finishedGeneration = 0;
    std::optional<Result> builtModule;
    std::optional<TrustQuestion> pendingTrust;
    std::string lastFailure;
    std::string lastDiagnostics;
    bool wasDeclined = false;
};
