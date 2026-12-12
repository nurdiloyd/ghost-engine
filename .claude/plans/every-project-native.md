# Every project a native game

**Status:** done (2026-10-11).

> Changed by windows-port.md (2026-10-11): manifests name the module by its
> stem (`game`), the platform adds `.dylib` or `.dll`, and on Windows the editor
> builds it with MSVC.

## Problem

`one-project-shape.md` made every project a directory in one list whose manifest
names a module. But one module is still not like the others: `ghost-scene.dylib`
is the engine's, prebuilt and carried in the editor's bundle, and the rest of the
editor is built around it.

| Where | The AI scene | A native game (Cities) |
|---|---|---|
| Source | `src/Scene/AiSceneGame.cpp`, in the engine | `project-cities/src/`, in the project |
| Module | `ghost-scene.dylib` in `Contents/PlugIns/` | `cities.dylib` built by the project's `build.sh` |
| World, physics, renderer | `SceneService`, `SceneRenderer` registered in `GameContext.cpp` for every game | the game's own |
| What the AI changes | `scene.json`, through `ghost-scene`/`ghost-scene-edit` blocks (`kArchitectSystemPrompt`, `AIService::ParseReplyScene`) and `AIService::ProcessRequests` → `SceneService::EnqueueScene` | nothing — a chat in Cities still feeds `SceneService` |
| Code | per-entity behaviour source inside `scene.json`, compiled by `BehaviourCompiler` into `behaviour-cache/` | the game's C++ |
| Editor knows its data | `ProjectService::activeSceneJson`, `UpdateActiveScene` | no |
| Export | copy `GhostScenePlayer.app`, write `scene.json` + `behaviours.dylib` (`EditorUIExportScene::StartSceneExport`) | run the manifest's `build` argv |
| Needs to build | nothing (clang for behaviours) | CMake and the engine's source checkout |

## Goal

There is no AI scene. Every project is a native game: its own C++ in its own
directory, built into its own module, opened like Cities. The AI writes that C++
and the project's data files. The engine supplies a world, physics and a renderer
as a library a game may use, the editor builds a project's code itself with
nothing installed but the Command Line Tools, and the editor never knows what a
game keeps in its files.

## Decisions

**D1 — The AI writes the game's code.** A chat turn changes the project's files
(C++ sources and data), the editor builds the module and reloads it. The
`ghost-scene`/`ghost-scene-edit` contract goes.
*Decided 2026-10-11: "AI oyunun C++ kodunu yazar" (over the game offering the AI
a contract of its own, and over both).*

**D2 — The world, physics and renderer stay in the engine, as a library.**
`SceneService`, `SceneRenderer`, `ScenePhysics`, `SceneParser` and the behaviour
dispatch stay in the runtime, but are no longer services registered for every
game: a game that wants them owns an instance, the way it owns a `MeshLibrary`
or a `SunShadowMap`. Today's `AiSceneGame` becomes a runtime class (`SceneGame`)
that a project's game derives from. A fix in the engine reaches every project at
its next build; the AI uses the physics and does not rewrite it.
*Decided 2026-10-11: in the engine (over a copy in every project).*

**D3 — The editor builds a project, with an SDK in its bundle.** The bundle
carries the headers a module compiles against (what `ghost-engine-api` names
today: the runtime's, BendGUI's, glad's, and EnTT, nlohmann_json and glm). A
project without a `build` argv is built by the editor calling clang directly on
its `src/**/*.cpp`, the way `BehaviourCompiler` does, into the module its
manifest names. CMake and the engine's checkout are needed only by a project
that asks for them through `build`, as Cities does.
*Decided 2026-10-11: the editor builds, SDK in the bundle (over CMake + build.sh
for everyone).*

**D4 — The five existing projects are converted.** Once, on first open: the
template is written into the directory, the manifest gains its `module`, every
behaviour in `scene.json` becomes a file (D6), and the scene and the chat stay
as they are, so the objects open where they were.
*Decided 2026-10-11: convert (over dropping them from the list).*

**D5 — `scene.json` stays, and the AI writes it as well as the code.** Objects,
their transforms and components live in the data file, Unity's scene-plus-script
split: the inspector and a drag in the Scene view write it, and the AI edits it
as a file beside the C++. Its format is `SceneParser`'s, unchanged.
*Decided 2026-10-11: scene.json stays (over the scene built from code, which
would leave a hand edit nothing to be saved into).*

**D6 — A behaviour is a file in the project.** Each is a `.cpp` under
`src/behaviours/`, compiled into the game's module and registered by name
(`GHOST_BEHAVIOUR(Spinner)`); an object's Behaviour component names it
(`"behaviour": "Spinner"`) instead of carrying its source. `behaviours.dylib`,
`behaviour-cache/` and `BehaviourCompiler` go.
*Decided 2026-10-11: files in the project (over keeping them in scene.json as a
second code path).*

**D7 — How the AI edits files: tool use.** The Messages API request
gains tools scoped to the project directory — `list_files`, `read_file`,
`write_file`, `edit_file` (exact-string replace) — and the reply worker runs the
loop until the model stops calling them, then builds. A fenced block per file
would make the model restate whole files on every turn, which grows with the
game. Paths are resolved under the project directory and refused outside it.
*Decided 2026-10-11: as proposed.*

**D8 — Trust is per project source tree.** What runs is the module the
editor builds, so trust is recorded as the hash of the project's sources
(`src/**`, the manifest), in `projects.json`'s `trustedCode` as today. The AI's
own edits are trusted as they land (the user asked for them); a tree that
changed outside the editor — a shared or pulled project — asks once before it is
built and loaded. A project with a `build` argv asks before it is run, which it
does not today.
*Decided 2026-10-11: as proposed.*

**D9 — Export: one generic player.** `GhostScenePlayer.app` becomes
`GhostPlayer.app`, a player with no game linked in that opens the module in its
own `Contents/PlugIns/`. Exporting a project the editor builds copies it, the
module, and the project's data files beside it, and signs the result ad hoc. A
project with a `build` argv is still exported by running it.
*Decided 2026-10-11: as proposed.*

## Milestones

### M1 — The editor builds a project (D3, D8) — DONE (build 251)

- `Contents/Resources/sdk/include/` in the bundle: the headers `ghost-engine-api`
  names, copied in POST_BUILD before the version step (CMakeLists order is
  load-bearing).
- `ProjectBuilder` (editor service, beside `BehaviourCompiler` and reusing its
  toolchain discovery): a worker that runs `clang++ -dynamiclib -undefined
  dynamic_lookup` over the project's sources into the manifest's module, or the
  manifest's `build` argv when it has one, through `Process`; errors queued as
  text, logged on the main thread.
- `GameHost` can rebuild in place: Save, Clear, build, open the module again,
  Load, keeping the selection by name and the view.
- Trust per source tree (D8) in `ProjectService`.

Acceptance: a hand-written test project (a manifest without `build`, one `src/`
file defining a trivial `IGame` that draws a coloured quad) is built by the
editor on open and shown; changing its colour in the file and pressing a debug
rebuild shows the new colour by `pixels-debug.py sample`; a copy of it with an
untrusted change asks before building; Cities still opens, through its `build`.

Landed as described, with these choices made on the way:

- `Builder/ProjectBuilder.{h,cpp}` (editor service). Which projects it builds is
  one test, `ProjectBuilder::IsBuiltByEditor`: no `build`, a module the engine
  does not carry, and a `src/`. Such a project opens on an `UnbuiltGame`
  (`Builder/UnbuiltGame.h`, so GameHost always holds a game) while it builds;
  Home offers it without opening any dylib. Output goes to
  `Constants::ModuleCacheDir()/<hash>/<module>`, never into the project, so the
  editor loads only a module it built itself (native-behaviours.md D4 again).
- A `build` project (Cities) is NOT built on open: the editor cannot tell
  whether its product is current, and Cities' argv builds the player too. It is
  run on a rebuild, after the trust question.
- The "debug rebuild" is Cmd+B (`EditorUIProjectScene::RebuildProject`), and a
  finished build is swapped in by `CollectProjectBuild`: `Activate` over an
  `UnbuiltGame`, `GameHost::Reload` (new) over a running game, which keeps the
  camera, the view and the selection. The undo history is cleared on a swap.
- `GameLoader` opens a module rebuilt at a path it already opened from a copy
  (`module-cache/reloaded/`), and `GhostResolveModuleDirectory` answers the
  directory it was asked for, not the copy's: without that, Cities' rebuilt
  module looked for its assets in the cache. `CreateGame` takes that directory
  for an editor-built module, which is the project's.
- Toolchain discovery moved out of `BehaviourCompiler` into
  `Builder/DeveloperTools.{h,cpp}`, shared by both. The SDK is copied by
  `copy-project-sdk.cmake`. The top bar's trust prompt became
  `DrawTrustPrompt`, used by both questions.
- The files live in `Contexts/Editor/Builder/`, not `Build/`: the root
  `.gitignore`'s `build/` matches `Build/` on a case-insensitive checkout.
- No ABI bump: `IGame`, `GameFrame`, `GameViewport` and every service a game
  calls are unchanged (`GameHost` gained a method, no field).

Verified on the live workspace, build 250 then 251 (the second only changed
how a declined build is worded):
- A probe project (`project.json` naming `probe.dylib`, one `src/ProbeGame.cpp`
  clearing the viewport to 0.8/0.1/0.1) asked "Build and run it?" on open;
  "Build it" compiled it in 0.41 s and the Game view sampled rgb(204, 26, 26)
  at three points. The colour changed to 0.1/0.2/0.9 in the file and Cmd+B:
  asked again (the file was edited outside the editor), built in 0.38 s, and
  sampled rgb(26, 51, 229), the Game view kept. Reopened from Home: `built
  already; nothing to build`.
- A copy of the probe at another path, same code (hash `bd3891bc446af75e`,
  trusted for the original), asked on open; "Not now" left it unbuilt. A
  missing `;` gave `Build failed: src/ProbeGame.cpp:18:37: error: expected ';'
  after expression` in the top bar and the full clang output in the log.
- Cities opened as before (10 objects). Cmd+B asked, then ran `./build.sh
  --player` (11.8 s); with `cities.dylib` unchanged the same module was reused.
  After `touch src/CitiesModule.cpp` and Cmd+B the log said `Opened game
  module: Cities (cities.dylib), rebuilt`, assets loaded from
  `project-cities/assets`, `/objects` was byte-identical to before the
  rebuilds, and a screenshot diff against the one before was 0 pixels.
- Rotation physics (an AI scene project) opened through `ghost-scene.dylib`
  with its 11 objects.
- Gap: build 249's bundle was replaced before baselines were taken, so the AI
  scene was checked by its object count, not byte for byte against 249.
- The two probe projects were removed after. Cities' entry in `projects.json`
  now carries `918537640dcbdc6e`, the trust given during the test.

### M2 — The scene is a library, and New Project writes a game (D2, D4, D6) — DONE (build 254)

- `AiSceneGame` → `Runtime/Contexts/Game/SceneGame.{h,cpp}`, owning its
  `SceneService` and `SceneRenderer`; `GameContext.cpp` registers neither.
- Behaviours by name: `GHOST_BEHAVIOUR` registers a factory in the module;
  `SceneService` resolves an object's behaviour from the module that made the
  game instead of a separate dylib; the Behaviour component's `source` becomes
  `behaviour` (a name) in `SceneSpec` and `SceneParser`, old files converted as
  they are read.
- `templates/scene-game/` in the engine and the bundle: `project.json`,
  `src/Game.cpp` (`class Game : public SceneGame {}`), `src/Module.cpp`,
  `src/behaviours/`, `scene.json` with a Main Camera. New Project writes it and
  builds.
- The conversion (D4), run when a project whose manifest names
  `ghost-scene.dylib` is opened.
- Until M3 lands the AI still answers in `ghost-scene` blocks: `AIService` writes
  the reply's scene into `scene.json` and each behaviour source through the same
  conversion into `src/behaviours/`, then asks for a rebuild — no longer calling
  `SceneService`.
- `GHOST_MODULE_ABI_VERSION` and `GHOST_BEHAVIOUR_ABI_VERSION` bumped.

Acceptance: the five projects convert, and `/objects` after open is identical to
build 249's for rotation-physics, rotation-test and the race track (whose one
behaviour becomes `src/behaviours/*.cpp` and still runs during Play); a new
project shows its Main Camera; a chat turn ("add a red cube") lands in
`scene.json` and on screen; Cities' `/objects` unchanged.

Landed as described, with these choices made on the way:

- `SceneGame` (`Contexts/Game/SceneGame.{h,cpp}`, moved from `src/Scene/`)
  holds its `SceneService` and `SceneRenderer` by `unique_ptr`, so the header a
  project compiles forward-declares both and pulls in no EnTT. Neither is a
  service any more (`GameContext` registers GameHost and AssetService); the
  behaviour raycast reaches the scene whose behaviour is running through a
  pointer set for the call.
- Behaviours by name: `GHOST_BEHAVIOUR(Type)` / `GHOST_BEHAVIOUR_AS(Name, Type)`
  file a registration in a per-module list (`ghost::detail::RegisteredBehaviours`,
  hidden visibility, so a rebuilt module beside the old one keeps its own — dyld
  merges same-named weak definitions across images). `GHOST_SCENE_GAME_MODULE`
  hands the list and the host-table slot (`ghost::ModuleBehaviours`) to the game
  as it makes it; `BehaviourModule` became a lookup over that list, with no
  `dlopen` of its own. `GHOST_GAME_MODULE` is now `GHOST_GAME_MODULE_MADE_BY`
  over a factory, which the scene macro reuses.
- `EntitySpec::behaviourName` (`{"type": "Behaviour", "name": ...}`) beside the
  old `behaviour` source, which the parser still reads (and edit ops still
  carry) and the runtime never runs. A scene with an unconverted source logs it.
- `ProjectFiles::MakeGame` (editor, `Builder/`) is the one writer: the template's
  missing files (`templates/scene-game/` → `Resources/templates/`), each distinct
  source as `src/behaviours/<EntityName>.cpp` (includes hoisted, code in a
  namespace of the name, `GHOST_BEHAVIOUR_AS(Name, Name::Behaviour)`), and the
  entities renamed to it. It trusts the new tree only when the old tree (or none)
  and every source were trusted. New Project, the conversion
  (`ProjectService::MakeActiveProjectAGame`, run by `OpenProjectGame`) and the AI
  shim (`AIService::ProcessRequests`, which then saves `scene.json` and requests a
  build) all go through it. A new project's scene is `SceneParser::NewScene()`:
  one Main Camera where the old fixed camera stood. The module is `game.dylib`.
- `BehaviourCompiler` keeps only `CompileNow` for the AI's repair turns; its
  request/attach path, its trust prompt and Play's wait on it are gone.
- Export of a project the editor builds is refused with a sentence until M4; the
  scene player is a bare `SceneGame` with no behaviours.
- The prompt gained one line: a Behaviour with a `"name"` is carried forward as
  it is, and a new `"source"` replaces it.
- `GHOST_MODULE_ABI_VERSION` 33 and `GHOST_BEHAVIOUR_ABI_VERSION` 4. Cities was
  rebuilt with `./build.sh` (no source change).

Verified on the live workspace, build 253 then 254 (the second only hoists a
behaviour's `#include` lines out of its namespace), against `/objects` captured
from build 252 before any change (`m2-baseline`, the projects copied too):
- All five projects converted on first open (`Made ... a game of its own`,
  trusted) and built (0.35 s; four reused the same cached `game.dylib`, the race
  track's 0.61 s with its behaviour). `/objects` at load was byte-identical to
  build 252 for all five — matched by object names, since Home's row order had
  changed under the script.
- The race track (restored from the copy and converted again on 254) got
  `src/behaviours/MainCamera.cpp` and `{"type": "Behaviour", "name":
  "MainCamera"}`; the log said `carries 1 behaviour`, `Behaviours: 1 made`; during
  Play the Main Camera orbited at an xz radius of 28.000 m and height 16, the
  behaviour's own numbers, and Stop gave `/objects` equal to load.
- New Project: `/objects` held one Main Camera at (3.08, 5.54, 9.63), built from
  the cache with no trust question.
- `/exec` "Add a grey floor and a red cube … that spins slowly": the worker's
  check compiled the reply's behaviour (306 ms), `Wrote 1 behaviour file(s)`,
  `src/behaviours/RedCube.cpp` and a scene of Main Camera, Ground and Red Cube
  naming `RedCube`; rebuilt in 0.59 s and reloaded; during 2 s of Play the cube
  turned 90° about Y (quaternion y 0.7071), and Stop put it back.
- Cities: `/objects` identical to the capture from build 250.
- Gap: `SceneGame::Name()` says "Scene" for every such game, so the log reads
  `Loading game: Scene` for a project's own `Game`; the script waited on another
  line and simply timed out each time, which cost time and nothing else.

### M3 — The AI writes code (D1, D5, D7) — DONE (build 256)

- `AIService`: tools of D7, the loop, then a build; compile errors go back as a
  repair turn, as behaviour errors do today; `scene.json` parse problems
  likewise.
- `kArchitectSystemPrompt` rewritten: the project's file tree, the SDK (what
  `SceneGame`, the components and `GhostBehaviour.h` offer), `scene.json`'s
  format, the GROUND and CAMERA rules kept.
- Gone: `ParseReplyScene`, `SceneParser::TryParseEdit`/`ApplyEdits`/
  `StripSceneBlock`, `pendingScenes`, M2's scene-block shim.
- A chat in a project with a `build` argv (Cities) edits its files and runs it.

Acceptance: from an empty new project, "a red cube that spins" produces a
behaviour file and an object naming it, and `/objects` shows its rotation
changing during Play; a deliberate compile error in the first answer is repaired
within the turn (log); `edit_file` outside the directory is refused; a turn in
Cities builds and reopens it.

Landed as described, with these choices made on the way:

- `AI/ProjectTools.{h,cpp}`: list_files, read_file, write_file, edit_file
  (exact, unique match), delete_file and build, all `strict`. Paths are
  lexically normalised and refused when absolute, with a `..`, through a hidden
  directory, or — after `weakly_canonical`, so a link counts — outside the
  project; writes and deletes only to `scene.json` and `src/**` (scene.json
  cannot be deleted). `build` is `ProjectBuilder::BuildNow` (new: synchronous,
  any thread, no trust check; the tools state and `buildCount` made safe for two
  builds at once, and a module the same code already put in place is kept) plus
  a scene check: it parses, names are unique, every Behaviour it names is
  registered by a `GHOST_BEHAVIOUR`/`GHOST_BEHAVIOUR_AS` in `src/`, and no
  `"source"` is left in it.
- The worker's loop (`AIService::ExecuteAIPrompt`): the request carries the tools
  and a top-level `cache_control`; every `tool_use` in a response is run and all
  results go back in one message; when the model stops having changed files, the
  editor runs the same check, and its problems go back as a repair turn (at most
  2); 40 requests at most. The chat shows the final text. After the turn: a
  `"source"` the model left in scene.json is moved into a file
  (`ProjectFiles::MakeGame`), the new tree is trusted if the old one was (D8),
  `activeSceneJson` is brought up to the file before the chat is saved (the
  editor's save writes it back), and the project's directory goes to the main
  thread (`pendingBuilds`), which requests the rebuild.
- The prompt (`kArchitectSystemPrompt`) keeps every rule about components,
  light, material, rotation, ramps, ground, camera, physics and the behaviour
  API, and replaces the block contract with THE PROJECT, TOOLS and THE SCENE FILE
  sections and a worked example as a file plus its entity. The system prompt
  gets the file list and scene.json verbatim (so edit_file can match it).
  BehaviourLint's header list is now advice, not enforcement: the code is the
  project's, and there was never a sandbox.
- Gone: the ```ghost-scene/```ghost-scene-edit contract, `ParseReplyScene` and
  the repair-sentence helpers, `SceneParser::TryParse`, `TryParseEdit`,
  `ApplyEdits`, `StripSceneBlock`, both `Extract*Block`, `SceneEditSpec` and
  `EnvironmentEditSpec`, and M2's shim; AIService no longer calls
  `BehaviourCompiler`.
- The model stays `claude-opus-4-8`, as it was: changing it was not part of the
  plan.

Verified on the live workspace, build 256:
- A new project and `/exec` "Add a grey floor and a red cube … that spins
  slowly … in your FIRST version … leave out one semicolon, call build, and then
  fix it": the log shows `Tool write_file src/behaviours/Spinner.cpp`, two
  `Tool edit_file scene.json`, `Tool build: The build failed:`,
  `Tool edit_file src/behaviours/Spinner.cpp`, `Tool build`, `The project
  builds.`, then the editor's build (`built already`) and `carries 1 behaviour`,
  `Behaviours: 1 made`. The files were `Spinner.cpp` (`struct Spinner`,
  `GHOST_BEHAVIOUR(Spinner)`, 45°/s) and a scene of Main Camera, Ground and Red
  Cube naming `Spinner`; during 2 s of Play the cube turned 90° about Y, and Stop
  put it back.
- Path rules: asked twice to call the tools on `../escape-test.txt`,
  `project.json` and `src/../../escape-test2.txt`, the model refused to call
  them at all, so the tool layer was checked directly (a harness linking
  `ProjectTools.cpp` against the runtime, 13 cases on a scratch project): `..`,
  `src/../..`, an absolute path, a write through a symlink out of the project, a
  hidden directory, `assets/`, editing or deleting `project.json`, deleting
  `scene.json` and reading `../../../../etc/hosts` were all refused, nothing was
  created outside, the manifest was unchanged, and writing `src/behaviours/Ok.cpp`,
  editing `scene.json` and reading `project.json` worked.
- Cities: `/exec` "Add one comment line … as the very first line of
  src/CitiesModule.cpp, then build": `Tool read_file`, `Tool edit_file`, the
  `build` tool ran `./build.sh --player`, the editor built again and opened
  `cities.dylib, rebuilt`; `/objects` identical to before the turn. The change,
  the `project_log.txt` the chat left in the Cities checkout and the extra trusted
  hash were removed after, and `cities.dylib` rebuilt from the clean tree.
- Noted, not changed: a turn in a `build` project runs its argv three times
  (the tool, the editor's check, the rebuild), each incremental; and chatting in
  Cities writes a `project_log.txt` into its repository, which Cities'
  `.gitignore` does not cover.

### M4 — Removal and export (D9) — DONE (build 258)

- Gone: `src/Scene/`, `ghost-scene.dylib`, `Constants::SceneModuleFile`,
  `GhostScenePlayer`/`ScenePlayerGame.cpp`, `BehaviourCompiler`,
  `behaviour-cache/`, `ProjectService::activeSceneJson`/`UpdateActiveScene`
  (the editor reads no data file of a game's), `StartSceneExport`.
- `GhostPlayer.app` and the export of D9.
- README, BUILD, CLAUDE.md, SCENES.md, components.md and native-behaviours.md
  brought up to the new shape; native-behaviours.md marked superseded where it
  is.

Acceptance: `nm` and the bundle hold none of the removed names; exporting the
race track gives an app that passes `codesign --verify --deep --strict` and runs
with its behaviour (agent server `/objects` from the player); Cities' export
unchanged.

Landed as described, with these choices made on the way:

- `Constants::SceneModuleFile` became `FormerSceneModuleFile` rather than going:
  a project on another machine may still name `ghost-scene.dylib` (or no
  module), and opening it is what converts it. Nothing builds or loads that
  module; `src/Scene/` and the `ghost-scene` target are gone, and the editor's
  bundle has no `PlugIns`.
- The editor keeps no copy of a game's files. `IGame::SerializeAuthoredScene`
  is gone (module ABI 34; Cities rebuilt with `./build.sh`, no source change):
  an authoring edit calls `GameHost::SaveActiveGame` (new), and
  `SceneGame::Save` writes scene.json — only when an edit outside a run is
  unsaved, so the Save that `GameHost::Clear` makes before a rebuilt game
  replaces this one never puts back the scene this one loaded over a file the
  AI's tools rewrote. `ProjectService::activeSceneJson`/`UpdateActiveScene`,
  `SavedProject::sceneJson` and LocalDataService's scene.json read and write
  went with it; the conversion, New Project and the AI turn read and write the
  file themselves.
- `ProjectService::ResolveModulePath` is the project's directory alone, and
  `ProjectBuilder::IsBuiltByEditor` is "no `build`, has `src/`".
  `Constants::EngineModulesDir` became `BundleModulesDir`, the player's.
- `GhostPlayer` (`src/Player/ModulePlayerGame.cpp`): `GhostCreateGame` reads
  `Resources/project/project.json`'s `module` and opens it from
  `Contents/PlugIns/` with GameLoader, the project's directory as its module
  directory. Export (`StartModuleExport`) is as D9 says, the data being every
  top-level entry but `src/`, `export/`, `build/`, `cache/`, `project_log.txt`,
  hidden files and `*.dylib`; untrusted code is refused.
- Gone besides: `GhostScenePlayer`/`ScenePlayerGame.cpp`, `BehaviourCompiler`,
  `BehaviourLint` (ProjectFiles hoists `#include` lines itself; `SourceHashesOf`
  moved to ProjectFiles), `Resources/behaviour-sdk`,
  `Constants::BundledBehavioursFile`/`BehaviourSdkDir`/`BehaviourCacheDir`,
  `StartSceneExport`. `ghost-behaviour-sdk-check` stays: a behaviour still
  includes GhostBehaviour.h and nothing else of the engine's.
- README, BUILD, CLAUDE.md, SCENES.md and ARCHITECTURE.md describe the new
  shape; native-behaviours.md, components.md and one-project-shape.md carry a
  note on what this plan changed.

Verified on build 258:
- `nm -gU` of the runtime has no `AiSceneGame`/`ScenePlayer`; the bundle has no
  `ghost-scene*`, `GhostScenePlayer*` or `behaviour-sdk`, and carries
  `GhostPlayer.app`.
- All five converted projects reopened with `/objects` byte-identical to build
  252's capture; Cities opened.
- Rotation test: typing 2.5 into Straight Cube's Position Y wrote y 2.5 to
  scene.json (SceneGame::Save, `[Editor] Edited Straight Cube`); Cmd+Z put it
  back and scene.json was byte-identical to before the edit.
- A new project's `/exec` ("a grey floor and a blue sphere … that bobs"): the
  AI wrote `Bobber.cpp` and scene.json, built, and after the reload scene.json
  and `/objects` both held Main Camera, Ground and Blue Sphere — the old game's
  Save on the way out wrote nothing over them.
- Export of that project: `Exported and signed …/export/Add a grey floor
  ....app`, holding `Contents/PlugIns/game.dylib` and
  `Resources/project/{project.json, scene.json}`; `codesign --verify --deep
  --strict` passed. With the editor closed the app ran on its own: its log said
  `Opened game module: Game (game.dylib)`, `carries 1 behaviour`, `Applied 3
  entities`, `Behaviours: 1 made`; its agent server's `/objects` said running,
  and the Blue Sphere's y went 2.293 → 2.411 a second apart; a screenshot shows
  the sphere over the grey floor with its shadow. Deviation: the race track was
  not the project exported, because a fresh project with a fresh behaviour
  tested the same path end to end; the race track's behaviour was verified in
  the editor in M2.
- Cities' Export ran `./build.sh` and produced `build/player/Cities.app` in
  8 s; its checkout stayed clean.
- Left behind: `debug-data/behaviour-cache/` from before is on disk and unused.
  Running the exported player restarted the release data directory's log
  (`~/Library/Application Support/Ghost Engine/logs/engine_execution.log`).
  The test project was deleted.

## Out of scope

- Hot reload that keeps a running game's state across a rebuild: a rebuild is a
  Save, a reopen and a Load.
- A sandbox for project code: there is none today (native-behaviours.md) and
  this plan adds none; trust (D8) is what stands in front of it.
- Cities moving onto `SceneGame`.

## Log

### Status until 2026-11-15

> **Status: DONE** — M1 (build 251), M2 (254), M3 (256) and M4 (258) all landed — written 2026-10-11 at the user's
> request ("AI sahnesi diye bir şey kalmasın, hepsi native oyun tarzında
> olsun"), the day `one-project-shape.md` closed. D1–D9 decided by the user the
> same day (see each "Decided" line). File:line references are snapshots of
> 2026-10-11 — grep the symbol.
