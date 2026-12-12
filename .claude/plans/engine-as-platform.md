# Engine as a platform — one runtime, many game projects

**Status:** done (2026-09-20).

Ghost Engine is one executable with a game compiled into it. `project-cities`
enters the engine's own build through `add_subdirectory`, links statically into
the editor, and is named in the engine's C++ behind an `#ifdef`. That made sense
while there was one game and it was being ported. It is the wrong shape for what
this is meant to be: an engine that games are built *against*, each shipping as
its own application.

## Where we are

- One target: `add_executable(GhostEngine ...)` over a recursive glob of
  `ghost-engine-source/src` (`ghost-engine-source/CMakeLists.txt:4-9`). There is no
  engine library, so "a project built with the engine" cannot exist yet.
- `IGame` is already the right contract: since `unified-projects.md`, everything
  in the viewport is a game and the editor asks it what chrome to draw. The
  engine-to-game boundary exists — it just has no build boundary under it.
- The editor/runtime split is closer than the folders suggest. Four of the eight
  files under `Contexts/Editor/Services` — Window, Time, Platform, Log — are
  runtime services filed under the editor. The genuinely editor-only code is
  `AI/AIService`, `ProjectService`, `LocalDataService`, `EditorContext` and the
  five files under `UI/`.
- Everything Cities uses from the engine is runtime: `IGame`, `Input`,
  `AudioService`, `TextureLoader`, `GLProgram`, `MeshVertex`, `MeshLibrary`,
  `BendGUI`, plus `LogService` and `Theme`, which move into the runtime with the
  rest.
- **The release path is already dead.** `templates/ios/CMakeLists.txt:52` links
  `Contexts/Game/GameExecution/GameLogic.cpp`, which no longer exists, and
  `ViewController.mm:271` reads `world_state.json`, which nothing writes since
  projects started saving `scene.json`. The Export button fails at configure
  time. M4 replaces it rather than repairing it.

## The hosting model (decided 2026-09-20)

**Model B — dynamic modules.** One editor binary. Each game project builds a
module (`lib<kind>.dylib`) that exports a C factory; the editor discovers and
`dlopen`s it. The engine names no game, and a game project owns its own build.

The alternative considered and rejected: a per-project editor binary, where the
game's CMake builds both the player and its own editor (Unreal's shape). Less
machinery — no module ABI at all — but it gives up the single editor that opens
any project, which is the thing that makes this feel like an engine rather than a
game with tools attached.

**This makes the runtime a SHARED library.** The editor, every game module and
every player must share one copy of the runtime's static state — `Contexts`'
service locators, `Input`'s latched keys, `Time`, `g_isPlaying`. Two static
copies across a dylib boundary is the classic way this goes wrong, so
`ghost-engine-runtime` is a dylib that all three link.

## Goal

- `project-engine` holds the engine and nothing else: a runtime library, an
  editor application, and a player entry point. It never mentions Cities.
- `project-cities` is an ordinary project built against the engine: its own
  repository, its own CMake, producing a module the editor can host and a
  `Cities.app` that runs on its own.
- Opening a project in the editor and shipping it are the same code path with the
  editor removed.

## Decisions (taken 2026-09-20, as proposed)

- [x] **D1 — How the editor finds a project.** An AI project lives in
  `Constants::ProjectsDir()`; a C++ game project lives in the user's source tree.
  Options: scan configured roots, or keep a list of known project paths with an
  "Open Project…" row on Home. Proposal: the list plus Open — scanning a source
  tree for `project.json` invites surprises.
- [x] **D2 — How a project finds the engine.** Options: `add_subdirectory` of an
  engine checkout named by a path or environment variable, or an installed
  package found with `find_package(GhostEngine)`. Proposal: `add_subdirectory`
  first, because it needs no install step and keeps one build of the runtime;
  `find_package` when someone other than us builds a game.
- [x] **D3 — Is the AI scene a module too?** Proposal: no. It stays inside the
  runtime as the engine's own game: the editor needs it with no project open, and
  a player shipping an AI scene needs it with no module at all.
- [x] **D4 — Tests after the submodule leaves.** `run-tests.sh` builds
  `ghost-cities-tests` (`run-tests.sh:18`), a target that will not exist here any
  more. Proposal: the script moves to the Cities repository with the tests, and
  the engine grows its own when it has something to check.

## Milestones

### M0 — Draw the library boundary — DONE (build 60)

No behaviour change, no new capability: this is the move that everything else
needs, and it should land on its own so a regression has one place to be.

- `src/` reorganises into `src/Runtime/` and `src/Editor/`, so each target globs
  its own tree instead of the two being told apart by a file list.
  Runtime takes `Infrastructure/*`, the four misfiled services, `Contexts`,
  `GameHost`/`IGame`/`GameRegistry`, `MeshLibrary`, and the whole AI scene
  (`SceneService`, `SceneRenderer`, `SceneParser`, `SceneSpec`, `AiSceneGame`,
  `EditorCamera`, `WorldConstants`). Editor takes `AIService`, `ProjectService`,
  `LocalDataService`, `EditorContext` and `UI/`.
- `ghost-engine-runtime` becomes a SHARED library that links bend-gui, glad,
  glfw, glm, EnTT, lua, sol2 and json. `bend-gui` links into it and nowhere else,
  so its statics have one home too.
- `g_isPlaying` is defined in `EditorUIProjectScene.cpp` and read by `SceneService`
  and `Input` — it moves into the runtime with them. It is the clearest example
  of the boundary this milestone is drawing.
- Cities keeps riding along as a submodule, statically linked, exactly as today.

**Acceptance:** the app looks and behaves identically (Home, an AI project, Play,
a city); `ghost-engine-workspace/exports/…app/Contents/Frameworks` holds the
runtime dylib; `run-tests.sh` still passes.

**Landed as:** `src/Runtime/` and `src/Editor/`, each its own include root, so
every existing include spelling still resolves and only the files that changed
meaning changed path. `ghost-engine-runtime` is a SHARED library; the editor
links it and copies it into `Contents/Frameworks` with an
`@executable_path/../Frameworks` rpath. `EditorContext` became `AppContext` and
registers only the runtime's services; the editor adds UI, Project and AI through
the new `Contexts::AppServices()`. `IEditorContextUnit` became `IAppContextUnit`.
`g_isPlaying` moved out of the editor's top bar into `Contexts/Game/PlayMode.h`.
httplib and stb_image_write moved to `src/Editor/Plugins/`, which is who uses them.

**Three leaks the boundary caught, all of them real:**
- `AiSceneGame` was reading the editor's `ProjectService` for its scene. It now
  reads `scene.json` out of the directory `Load` is handed, which is what
  `unified-projects.md` left open at its end.
- `GameRegistry` was reading `ProjectKind` out of the editor's `LocalDataService.h`.
  The vocabulary moved to `Contexts/Game/ProjectKind.h` in the runtime.
- `GameRegistry` named CitiesGame behind a define that only the editor target
  carried, so the split made every city unopenable. The catalog is now filled
  rather than hard-coded: the runtime seeds it with the AI scene, and whoever
  links a game registers it (`GameRegistry::Register`). This is the shape M1
  needs — the module loader will call the same function.

**And one bug, which is the risk this plan names first.** `ghost-cities` linked
`bend-gui` directly, so the static library went into both the runtime dylib and
the editor executable. Two copies of BendGUI's frame state: the city drew, but
the editor's top bar stopped responding to clicks, because the frame it hit-tested
against was not the frame that had been begun. Cities now links
`ghost-engine-runtime` and nothing else, which is the rule for everything that
links the engine.

**Verified** on the live workspace (build 60): Home lists both kinds with their
creation rows; an AI project opens with its scene, Play switches to the Game view
and runs the physics; a city opens with the road and buildings it was saved with,
and Home works from inside it; `run-tests.sh` 155 checks, 0 failed;
`Contents/Frameworks/libghost-engine-runtime.dylib` is in the bundle and the
executable links it through `@rpath`.

### M1 — The module contract — DONE (build 61)

- `Runtime/GameModule.h`: the one header a game includes to be loadable.
  ```c
  extern "C" int         GhostModuleAbiVersion();  // refuses a stale module
  extern "C" const char* GhostModuleName();        // what Home calls it
  extern "C" IGame*      GhostCreateGame();        // ownership passes to the caller
  ```
  plus a `GHOST_GAME_MODULE(CitiesGame, "Cities")` macro that defines all three,
  so a game writes one line.
- `GameRegistry` stops naming games and starts loading them: `dlopen`, check the
  ABI version, read the name, keep the handle for the process's life (unloading a
  dylib whose objects are still alive is not worth the sharp edge).
- Cities builds as `libcities.dylib` — still in this repo's build tree — and the
  editor loads it instead of linking it.

**Acceptance:** `grep -rn "GHOST_CITIES_AVAILABLE\|CitiesGame" ghost-engine-source`
is empty; Cities still opens, draws roads and saves; moving the dylib aside makes
the Home entry disappear with no crash and no rebuild.

**Landed as:** `Runtime/Contexts/Game/GameModule.h` — five `extern "C"` entry
points and a `GHOST_GAME_MODULE` macro that defines all of them, plus
`GHOST_MODULE_ABI_VERSION`, which a module carries and the loader checks.
`GameRegistry::LoadModulesFrom` dlopens every `.dylib` in a directory, refuses one
built against another ABI with a log line, and never closes a handle — a game's
objects, GL resources and vtables live in the library that made them.
`project-cities` builds a MODULE named `cities.dylib` with one new file,
`CitiesModule.cpp`, holding the macro line; the engine's build copies it into
`Contents/PlugIns` and the editor loads it after ActivateContexts, once the log
exists and the working directory is inside the bundle.

Only the build still knows about Cities, and only to copy what the submodule
produced. Both go in M3, when the project moves out of this tree.

**Verified** on the live workspace (build 61): the log reads `Loaded game module:
cities (Cities)`; Home offers New City and lists cities as openable; a saved city
opens from the module with its roads and buildings and its Build Road tool still
answers, so input, GL, audio and BendGUI all cross the module boundary into the
one shared runtime. With `cities.dylib` moved aside and no rebuild, the creation
row is gone and city projects list dimmed under their raw kind — the same
behaviour D2 asked for, now driven by a file rather than a compile flag.
`run-tests.sh`: 155 checks, 0 failed.

### M2 — A project is a directory, wherever it lives — DONE (build 63)

- A native project's `project.json` names the module its kind needs; the editor
  resolves it relative to the project directory.
- Home gains "Open Project…" and remembers what has been opened (D1). AI projects
  in `Constants::ProjectsDir()` keep working unchanged — they have no module, and
  their kind is served by the runtime's own scene game.

**Acceptance:** Cities opens from a path outside the engine's build tree, with
nothing in the engine naming it.

**Landed as:** `SavedProject` gained a `directory` (empty for a project the editor
made under its id) and a `module` path relative to it, both read from and written
to the manifest. `LoadProjectsFromDisk` split into `LoadProjectsFrom(root)` and
`LoadProject(directory)`, and delete now takes a directory rather than an id.
`Constants::KnownProjectsFile()` holds the paths opened from elsewhere;
`ProjectService::ReloadProjects` reads the editor's own folder plus each of them,
dropping and rewriting any path that no longer holds a project.
`ProjectService::OpenProjectAt` loads the project, loads the module it names, and
remembers it. `GameRegistry::LoadModule` became public for that.

**Open Project is a path field, not a file dialog.** A modal NSOpenPanel runs its
own run loop, which blocks the render loop — the same loop that serves the agent
server's `/screenshot` and `/input`. The editor would stop answering the thing
that drives it, so the row expands into a BendGUI input instead.

**One ordering bug, found by the test.** Loading the known projects was in
ProjectService's constructor, which runs while services are still being
registered: the modules it opened had no log bound yet, and the first launch
listed the remembered project dimmed. It moved to `Bind()`, which runs after the
runtime's services are up.

**Verified** on the live workspace (build 63): with the bundle's `PlugIns` empty,
a project directory in a scratchpad — a `project.json` naming kind `cities` and
`modules/cities.dylib` — was opened by typing its path, loaded its own module and
ran the game; the path was remembered, and the next launch loaded the module from
the project at boot, which brought back the New City row and made every city
project openable again. `run-tests.sh`: 155 checks, 0 failed.

**Noted for M4:** that module's only rpath points at a `Frameworks` folder beside
the project, which does not exist — it loaded because the editor already had the
runtime in the process under the same `@rpath` install name. A player, where
nothing has loaded the runtime first, will need its own answer.

### M3 — Cut the submodule — DONE (build 65)

- `project-cities` becomes a standalone CMake project that brings the engine in
  (D2) and builds `libcities.dylib`.
- The engine drops the submodule, the `add_subdirectory` in `CMakeLists.txt:102-109`,
  the link and define in `ghost-engine-source/CMakeLists.txt:39-42`, the asset copy
  at `:67-71`, and every mention in README.md, CLAUDE.md and BUILD.md.
- `run-tests.sh` and `tests/` go with Cities (D4).

**Acceptance:** a clone of `project-engine` with no submodules builds and runs the
editor; a clone of `project-cities` builds its module against an engine checkout;
`grep -rn cities` in the engine repo returns only history.

**Landed as:** the engine grew `GHOST_ENGINE_BUILD_EDITOR` (a game project turns
it off and gets the runtime alone) and `ghost-engine-api`, an INTERFACE target
carrying headers and no libraries. `project-cities` became a top-level CMake
project with its own `build.sh` and `run-tests.sh`; it adds the engine directory,
compiles against `ghost-engine-api` and links with `-undefined dynamic_lookup`.
The submodule, the `add_subdirectory`, the asset copy and
`ghost-engine-source/run-tests.sh` are gone; `project-cities/` is gitignored where
it sits beside the engine.

**A module must not link the runtime.** It was linking `ghost-engine-runtime`,
which in its own build tree is a *different file* from the one the editor loads —
a second copy of every static, the same failure that cost us an afternoon in M0.
A module gets headers only and leaves its engine symbols undefined; dyld binds
them to the host's runtime at dlopen. A player will link the runtime directly,
because there is no host to share with.

**Assets belong to the module, not to the project.** The editor used to copy
Cities' `assets/` into its bundle. Now `GHOST_GAME_MODULE` also defines
`GhostModuleDirectory()` — `dladdr` on the module's own code, resolved by the
runtime — and the game reads `assets/` from beside itself. A project directory
holds one city; the assets are the game, the same for every city it opens. The
ABI version went to 2 for the added entry point.

**One bug, found because the test stopped working.** Opening a project and
leaving it rewrote its manifest without the `module` field: the active-project
record did not carry it, so the save dropped it and the project could no longer
say which game opens it. `ProjectService` carries it now.

**Verified** on the live workspace (build 65): the engine configures and builds
with no Cities target in the tree; `project-cities/build.sh` produces
`cities.dylib` at its repo root, depending on nothing but libc++ and libSystem;
the editor opened that directory by path, loaded the module, read the config,
sprites and catalogue from the project's own `assets/`, ran the game, and the
manifest still named its module after a round trip. `project-cities/run-tests.sh`:
155 checks, 0 failed.

### M4 — The player, and a release that works — DONE (builds 67 and 68)

- `ghost-player-main`: a small runtime-side library with `main()` that boots the
  runtime, calls `GhostCreateGame()` and runs the loop with no editor UI. A
  project's player target is then its own sources plus this, and the project
  writes no boilerplate.
- `project-cities` builds `Cities.app`: runtime + its game + its assets, no AI, no
  editor, no agent server.
- The editor's Export button configures and builds that target instead of the
  dead iOS template. macOS first; iOS is the same shape once a desktop player
  exists, and is where the old template's Objective-C entry point gets reused.

**Acceptance:** `Cities.app` launches outside the editor, shows the city it was
built with, and has no editor chrome. Exporting an AI project builds a player
carrying the runtime's scene game and that project's `scene.json`, which is what
the dead iOS path was trying to do.

**Landed as:** `src/Player/PlayerMain.cpp`, built as `ghost-player-main`: it
creates the contexts, activates the one game `GhostCreateGame` returns — resolved
at link time, because a player has exactly one game and knows which — and runs a
frame that publishes input, draws the game inside a BendGUI frame and updates the
contexts after. `project-cities` builds `Cities.app` from the same sources as its
module, linking the runtime directly this time: there is no host to share statics
with.

**The agent server moved into the runtime**, which was the decision taken before
this milestone started. It was `AIService`'s, and a player has no AIService — and
a game with no editor around it is exactly the thing that cannot otherwise be
looked at. `Contexts/Services/AgentServer` owns the server, the routes, the
injected events and the screenshot capture that used to be `UIService`'s; the
editor drives it from its frame and hands it a `/exec` handler, and the player
drives it from its own. It is compiled in for Debug builds only
(`GHOST_AGENT_SERVER`), because the routes have no authentication.

**The Export button builds the project now** (build 68). The editor does not know
how to build a game and should not: a game project is a CMake project of its own.
What it knows is what the manifest says — a `build` argv to run in the project's
directory and the `product` that argv leaves behind. It runs it with posix_spawn
and no shell, streams the output into the progress line, and reveals the result.
`EditorChrome::exportButton` went with it: whether a project can be built is a
fact about the project, not about the game that opens it, so the top bar asks
`ProjectService::ActiveProjectCanBuild()`. ABI 3.

The dead iOS template is no longer copied into the bundle. Its Objective-C entry
point stays in the repository for when a player is built for iOS, which is the
same shape with a different `main`.

An AI project has no `build`, so it has no Export button — honest, where the old
one was a button that always failed. Giving the AI scene a player of its own means
a template project in the engine that links `ghost-player-main` against
`AiSceneGame` and ships the project's `scene.json`; that is the next thing worth
doing, not a loose end of this one.

**Verified** on the live workspace (builds 67 and 68): the Export button appears
for the Cities project and not for an AI one; pressing it ran `./build.sh
--player` in the project's directory, streamed `[ 81%] Built target
ghost-player-main` into the progress line, finished, and revealed
`build/player/Cities.app`. `Cities.app` runs with no editor anywhere — the game owns the whole window, its HUD in the corner, cars driving —
and answers `/screenshot` and `/input` through the runtime's server, where a
click on Build Road turned Road Mode on. The editor still answers the same routes
after the move, and still opens projects and games.

## After it closed: kinds went too

Home still offered "New Project" and "New City" as separate rows, and labelled
every project with its kind. That is the distinction this whole plan was written
to remove, wearing a different hat: the engine was still a place where you chose
what kind of thing to make.

So `kind` is gone. A project names the `module` that runs it, or names none and is
run by the scene the engine carries. `GameRegistry` — a catalog of kinds with
creation labels — became `GameLoader`, which opens a module by path and caches it.
`GHOST_GAME_MODULE` lost its kind and its creation label and takes a display name
only (ABI 4). Home has one creation row and no type column, and
`Constants::GameModulesDir` is gone with the folder-of-games it named.

What a project of the old shape loses: the two cities made by the old "New City"
had a kind and no module, so nothing tells the engine what runs them any more and
the scene opens instead. They were made while testing this plan; a project made by
a game project's own build names its module and is unaffected.

## Risks

- **Two copies of a static.** The whole reason the runtime is shared. Anything
  that ends up linked into both the editor and a module — bend-gui most of all —
  breaks in ways that look like corrupted input or a missing service. Link each
  dependency into the runtime and nowhere else.
- **ABI drift.** A module built against an older `IGame` will load and then
  misbehave. `GhostModuleAbiVersion` is the guard; bump it in the same commit as
  any change to `IGame`, `GameViewport`, `EditorChrome` or the runtime services a
  game calls.
- **Verification loses its instrument.** The agent server lives in `AIService`,
  which the player does not have, so `/screenshot` and `/input` stop working the
  moment we are testing a player rather than the editor. Either the runtime grows
  a build-flagged agent server or players are checked by hand; decide before M4,
  not during it.
- **The reorganisation in M0 is a large diff.** It is mechanical, but it moves
  nearly every file. Land it alone, verify by screenshot against the build before
  it, and do not let a behaviour change ride along.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-20, the day `unified-projects.md` closed.
> The hosting model was decided (Model B, below), D1–D4 were taken as proposed,
> and M0 through M4 all landed (builds 60, 61, 63, 65, 67 and 68, each verified
> on the live workspace). File:line references are snapshots of both repos on
> 2026-09-20 — grep the symbol.
>
> **The iOS template is gone (build 74).** M4 replaced the export path instead of
> repairing it, and `templates/ios/` stayed behind with nothing pointing at it:
> its CMakeLists still linked a `GameLogic.cpp` deleted long before, and no code
> read `Constants::iOSTemplatesDir`. Both were removed once the Export button had
> been running the manifest's `build` argv for good.
