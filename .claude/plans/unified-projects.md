# Unified projects — one catalog, one runtime

**Status:** done (2026-09-20).

The editor currently offers two different kinds of thing and treats them
differently at every level: the Home screen, the on-disk format, the way they are
opened and closed, the chrome the top bar draws, and the shape of the viewport.
That was the right shape while there was exactly one native game and it was being
ported. It is the wrong shape now.

## The two shapes today

| | AI project | Cities |
|---|---|---|
| Home | a row per project, open/delete (`EditorUIHomeScene.cpp:96-167`) | one fixed button in `#ifdef` (`:78-94`) |
| Identity | `SavedProject{id,title,history,sceneJson}` (`LocalDataService.h:12-20`) | none — a C++ type |
| Persistence | `ProjectsDir()/<id>/{project_log,title,scene.json}` | **none**; `SeedStartingRoad()` on every Load |
| Runtime | SceneService (EnTT + Lua) + SceneRenderer | its own world inside `IGame` |
| Enter | `OpenProject` → `ApplyActiveProjectScene` (`:181-188`) | `GameHost::Activate(make_unique<CitiesGame>())` (`:170-179`) |
| Leave | `StashActiveProject` | `GameHost::Clear()` (`EditorUIProjectScene.cpp:665-678`) |
| Top bar | view toggle, title, Play, Export | Home + the game's name (`EditorUIProjectScene.cpp:602-613`) |
| Viewport | 1170:2532 phone frame | the whole column (`EditorUIProjectScene.cpp:117-131`) |

The list is the symptom. The fork is in the runtime: `GameHost::HasActiveGame()`
is branched on in three places — the top bar, the viewport shape, and
`SceneService.cpp:157-161`, where the physics/Lua step stands down. Putting Cities
into the project list without touching those leaves the same two behaviours,
one menu level down.

## Goal

One concept on disk and one concept at runtime.

- Home lists one kind of thing. A city is a project; there can be several.
- Opening any project goes through one door: `GameRegistry::Create(kind)` →
  `IGame::LoadFrom(project)`. Leaving goes through `SaveInto` → stash → clear.
- The editor asks the running game what chrome it wants instead of testing
  whether a native game is active. Adding a second native game touches no
  editor file.
- Cities keeps its city between sessions — which it cannot do today — through
  the same door the AI scene keeps its scene.

## Decisions (taken 2026-09-20, as proposed)

- [x] **D1 — What does Play mean for a native game?** Cities runs from the moment it
  loads, so Play is hidden for it today. Options: keep it hidden (a chrome flag,
  M3 handles it); or make it pause/resume the game's simulation, which means
  `IGame::SetPaused(bool)` and a Cities that can stand still. Proposal: hidden in
  M3, revisit when a second game wants it.
- [x] **D2 — A city project on a clone without the submodule.** Its directory is on
  disk, its `kind` names a game the binary does not carry. Options: hide the row;
  or show it disabled with a note. Proposal: show disabled — silently hiding a
  user's saved city is worse than explaining it.
- [x] **D3 — How a project is created.** Options: one "New Project" button that opens
  a type picker; or one creation row per kind ("New Project", "New City").
  Proposal: one row per kind while there are two kinds; a picker is a screen to
  maintain for no gain yet.
- [x] **D4 — Many cities or one?** Once a city is a project with an id, several become
  possible for free. Proposal: yes, many — it is the same code, and "one Cities"
  is the special case we are removing.

## Milestones

### M0 — Manifest-driven project discovery — DONE (build 50)

`LocalDataService::LoadProjectsFromDisk` decides a directory is a project by the
presence of a chat log (`LocalDataService.cpp:87-93`). A city has no chat, so this
test has to go first, before anything else can be a project.

- `SavedProject` gains `kind` (`LocalDataService.h:12-20`); `project.json`
  (`{id, title, kind}`) becomes the manifest and the thing discovery looks for.
- Directories with a log but no manifest are still loaded, as `kind: "ai-scene"`,
  and `SaveProjectToDisk` writes the manifest on the next save — the same
  migration shape the `chat_log.txt` rename already uses (`:47-53`).
- `title.txt` folds into the manifest; keep reading it as the fallback.

**Acceptance:** every existing project in `debug-data/projects/` still lists,
opens and renders its scene; after one save each has a `project.json`.

**Landed as:** `ProjectKind::AiScene` and `SavedProject::kind`
(`LocalDataService.h`), manifest read/write plus a manifest-first discovery loop
(`LocalDataService.cpp`), and `ProjectService::activeProjectKind` with
`ShouldPersistActiveLocked()` — the emptiness test that used to gate every save is
now a question about the kind, so a project without a conversation can persist.
The log is written only when there is one, and `title.txt` is dropped once the
manifest carries the title.

**Verified** on the live workspace (build 50): the three existing projects list
unchanged; opening one rebuilt its scene; returning Home wrote
`{"id","kind":"ai-scene","title"}` and removed `title.txt`; a relaunch listed and
reopened the migrated project from the manifest alone. The `default/` directory,
which has neither log nor manifest, stays unlisted as before.

### M1 — GameRegistry: one factory, one `#ifdef` — DONE (build 51)

- New `Contexts/Game/GameRegistry.{h,cpp}`: kind id → display name → `Create()`.
  This becomes the **only** `GHOST_CITIES_AVAILABLE` in the engine; the three in
  `EditorUIHomeScene.cpp` (`:18-20`, `:78-94`, `:172-178`) go.
- Home draws one list. Creation rows per D3; a city project is created with an id
  and a directory like any other.
- Delete works on a city project the same way it works on an AI project.

**Acceptance:** Home has a single list; a city can be created, reopened and
deleted; a clone without the submodule lists AI projects, offers no city
creation, and handles an orphaned city project per D2.

**Landed as:** `Contexts/Game/GameRegistry.{h,cpp}` (kind → display name →
creation label → `Create()`), `ProjectService::CreateProject(kind, title)`, and a
Home screen that draws one creation row per registry entry and one list for every
kind. `EditorUIHomeScene::EnterEditor`/`EnterCities` collapsed into
`EnterProject()`, which asks the registry what to build: a game goes to
`GameHost::Activate`, `nullptr` means the AI scene and takes
`ApplyActiveProjectScene()`. A new project is named after the row that created
it. Every `#ifdef GHOST_CITIES_AVAILABLE` in the engine is now in GameRegistry.cpp.

**Verified** on the live workspace (build 51): New City created
`{"kind":"cities","title":"New City"}` on disk and opened the game; Home listed it
beside the AI projects with a "Cities" label; reopening it loaded the game again;
an AI project still opened with its scene and full chrome. A hand-written project
of kind `spaceships` — standing in for a city on a build without the submodule —
listed dimmed, ignored clicks, and was still deletable from its hover button.

### M2 — AiSceneGame: the AI scene becomes an `IGame` — DONE (build 55, with M3)

- New `Contexts/Game/AiSceneGame.{h,cpp}` implementing `IGame` by delegating to
  the existing `SceneService` and `SceneRenderer` services. A thin wrapper on
  purpose: the services stay registered in `GameContext.cpp:9-13`, so
  `AIService::ProcessRequests` (`AIService.cpp:357-372`) and its mutex contract
  are untouched.
- `GameHost` always hosts a game. The three `HasActiveGame()` branches go:
  `EditorUIProjectScene.cpp:117-131`, `:602-613`, `SceneService.cpp:157-161` — the
  step gate is replaced by `AiSceneGame::Update` calling the step itself.
- CLAUDE.md says the AI scene and a native game are exclusive and that whichever
  is active owns the game phase. After this they are the same mechanism; update
  that wording and the frame-order section in the same commit.

**Acceptance:** an AI project opened before and after this milestone renders the
same screenshot; Cities still runs; `HasActiveGame` appears nowhere outside
GameHost.

**Done together with M3.** Removing the `HasActiveGame` test from the top bar
needs something to replace it with, and that something is M3's chrome; splitting
them would have meant building a scaffold and deleting it in the next commit.

**Landed as:** `Contexts/Game/AiSceneGame.{h,cpp}`, which drives the registered
`SceneService` and `SceneRenderer` rather than owning them — `AIService`'s
main-thread handoff to `SceneService` is untouched. It also absorbed what the
editor used to decide for the AI scene: the view mode, the Scene camera's
navigation (now reading the `Input` facade in the game phase, as Cities does,
instead of `UIService` in the editor phase), the rule that starting a run shows
the run, and `ApplyActiveProjectScene`, which became `Load()`.
`SceneService::Update()` is empty and its body moved to a `Step()` that only
`AiSceneGame` calls. `HasActiveGame()` is gone from GameHost entirely.

**Verified** on the live workspace (build 55): an AI project opened with its
scene, full chrome and a Scene/Game toggle in that order; Play switched to the
Game view by itself, drew the phone frame and ran the physics; Stop restored the
scene; orbiting the Scene camera worked from the game phase; a city opened with
Home and its project title only, and its Build Road tool still responded — the
input-liveness flag now follows `Chrome().playButton`.

### M3 — Editor chrome as a game capability — DONE (build 55, with M2)

- `IGame` gains `virtual EditorChrome Chrome() const`:
  `{bool playButton; bool exportButton; bool viewModeToggle; bool chatColumn;
  bool editableTitle; ViewportShape shape;}` with `ViewportShape = Column |
  PhoneFrame`.
- The top bar and `DrawGamePanel` read it. Both hard-coded branches disappear;
  the phone frame becomes what the AI scene asks for rather than what a native
  game is excluded from.

**Acceptance:** the AI scene's chrome is pixel-identical to today's; Cities shows
Home + its name; a hypothetical third game needs no edit under `Scenes/ProjectScene/`.

**Landed as:** `EditorChrome` (play button, export button, editable title) and
`ViewportShape` in IGame.h, plus a generic view list (`ViewCount`/`ViewName`/
`ActiveView`/`SetActiveView`) that the top bar's toggle draws from. Both branches
in `DrawGamePanel` and the whole native-game early return in `DrawTopToolbar` are
gone. `Input::PublishNativeGameActive` became `PublishGameAlwaysLive`, fed by
`!Chrome().playButton` — a game with a Play button is live only while it is on.

One deliberate change rather than a pure move: a city's top bar now shows its
**project title**, editable, instead of the game's name. With several cities
possible since M1, the name of the game is the one thing that does not tell them
apart, and the Home row already says which game a project belongs to.

### M4 — One save door — DONE (build 57)

- `IGame` gains `LoadFrom(const ProjectPaths&)` / `SaveInto(const ProjectPaths&)`,
  handed its own project directory so each game owns its format.
- `AiSceneGame` routes `scene.json` through it; `ProjectService::activeSceneJson`
  keeps working as the in-memory carrier.
- `CitiesGame` writes `city.json`: roads as the point lists behind
  `RoadNetwork::Roads()` (`project-cities/src/Core/RoadNetwork.h:38`), placed
  buildings as `{typeId, base, yaw, scale}` from `BuildingPlacer::Placed`
  (`src/Buildings/BuildingPlacer.h:43-50`). The stretched `Boxes` are derived, not
  saved — they are re-derived from the type and the footprint on load.
- Enter: `OpenProject` → `Create(kind)` → `LoadFrom`. Leave (`GoHome`,
  `EditorUIProjectScene.cpp:665-678`): `SaveInto` → `StashActiveProject` → `Clear`.
- `SeedStartingRoad()` runs only for a city with no `city.json`.

**Acceptance:** draw two roads and place three buildings in a city, go Home,
reopen it — same roads, same buildings, same count. Quit and relaunch the app —
still there. Existing AI projects are byte-identical on disk apart from the
manifest.

**Landed as:** `IGame::Load(projectDirectory)` and `IGame::Save(projectDirectory)`
— the door, called by `GameHost::Activate` and by `GameHost::Clear` just before
`Unload`, which is what makes quitting the app save as reliably as going Home.
GameHost keeps the directory it was activated with.
`ProjectService::ActiveProjectDirectory()` is where the editor gets it, and
`CreateProject` now writes a kind that persists-while-empty to disk immediately,
so a brand new city has a directory before its game is activated.
In project-cities, `CitySave` writes `city.json` (road centrelines, the trunk's
index, and each building as placed) and `BuildingPlacer::Restore` puts a saved
building back without consulting the roadside grid. `AiSceneGame::Save` is empty
on purpose: its entities come from a reply the chat already persists.

**Verified** on the live workspace (build 57): a new city got its directory the
moment it was created; a road drawn across the highway and two buildings placed
beside it came back after going Home, and again after quitting and relaunching
the app — same geometry, same junction, same buildings. `run-tests.sh`: 155
checks, 0 failed.

## Risks

- **AIService's thread contract.** The reply worker hands `SceneSpec`s over
  `pendingScenesMutex` to a main-thread drain. M2 keeps `SceneService` a
  registered service precisely so this path does not move. Do not "finish the
  job" by moving registry ownership into `AiSceneGame` in the same milestone.
- **Cities' derived state.** `Placed` holds boxes stretched onto a footprint; a
  v1 save that re-derives them can drift from what was on screen. Verify by
  screenshot before/after a reopen, not by reading the JSON.
- **Chrome flags growing into a config object.** If M3's struct starts carrying
  layout numbers, stop: it describes what the editor offers, not how it draws.
- **Doc sync.** CLAUDE.md's *Decisions we will not re-litigate* and *Architecture
  in ten lines* both describe today's two-path shape. M2 and M3 each change one
  of them; fix them in the same commit, per the repo's own rule.

## Whole-plan acceptance — met

From a clean launch: Home shows one list holding both AI projects and cities.
Each opens through the same door, keeps its own state across a relaunch, and gets
exactly the chrome it asks for. `grep -rn "CitiesGame" ghost-engine-source/src`
returns only `GameRegistry`, and `HasActiveGame` no longer exists.

## What this left open

- Two cities created in the same minute are both called "New City", and the Home
  list has no way to tell them apart until one is renamed. The title is editable
  in the top bar, so this is a naming default, not a data problem.
- The Home list's order comes from `fs::directory_iterator`, so "newest first"
  holds within a session but not across a relaunch.
- The AI scene still reaches into `ProjectService` for its scene rather than
  reading `scene.json` out of the directory it is handed. Moving it would mean
  deciding who owns the file while the reply worker is updating it mid-session —
  worth doing when something else needs that ownership settled.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-20 right after the Cities port closed, and
> finished the same day. D1–D4 were taken as proposed; M0, M1, M2+M3 and M4
> landed as builds 50, 51, 55 and 57, each verified on the live workspace. M2 and
> M3 landed together — see M2's note for why. File:line references are snapshots
> of both repos on 2026-09-20 — grep the symbol.
>
> **The migration paths are gone (build 72).** M0 kept `chat_log.txt`, `title.txt`
> and the manifest-less load alive so an unmigrated workspace would still open.
> Once every project in `debug-data/projects/` carried a manifest, they were
> removed: the manifest is now the only thing that makes a directory a project,
> and a directory without a readable one does not list and does not open.
