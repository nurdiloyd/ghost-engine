# One project shape

**Status:** done (2026-10-11).

> Changed by windows-port.md (2026-10-11): Home's delete moves the directory to
> the system's trash (the Recycle Bin on Windows), and a project's module is
> named by its stem.

## Problem

`unified-projects.md` made every project a directory with a manifest and every
game an `IGame`. One question still splits projects in two everywhere it is
asked: *does the manifest name a module, and was the directory made by the
editor?*

| Where | Editor-made, no module | Opened by path, names a module |
|---|---|---|
| `GameLoader::CreateGame` | `new AiSceneGame()` from the runtime | `dlopen` of the module |
| `LocalDataService::DirectoryOf`, `ProjectService::ActiveProjectDirectory`, `ActiveProjectModulePath` | derived from `ProjectsDir()/<id>`, `directory` empty | `directory` field |
| `ProjectService::ReloadProjects` | `LoadProjectsFrom(ProjectsDir())` scans the folder | `projects.json` list |
| `ShouldPersistActiveLocked` | written only once the chat is not empty | always written |
| `IsEditorsOwnProject` → `IsCodeTrusted` / `TrustCode` | every behaviour trusted by location | only sources recorded in `projects.json` |
| `DeleteProject` | `remove_all` of the folder | `remove_all` of the folder — the Cities checkout too |
| Export (`StartProjectBuild`) | copy the scene player | run the manifest's `build` |

## Goal

Every project is the same thing, handled by the same code: a directory in one
list, whose manifest names the module that runs it. The editor never asks what
kind of project it holds or where it came from.

## Decisions

**D1 — The engine's scene is a module.** `AiSceneGame` leaves the runtime and is
built as `ghost-scene.dylib` (`GHOST_GAME_MODULE(AiSceneGame, "Scene")`), carried
in the editor's bundle under `Contents/PlugIns/`. Every manifest names a
`module`; `GameLoader` only opens modules. A module name is resolved by one
search, the same for every project: the engine's modules directory, then the
project's directory (M2 turned the order round — see there).
*Decided 2026-10-11: yes (asked again in plain words after the first wording
was not understood).*

**D2 — One list.** `projects.json` lists every project by path. A new project is
created in `ProjectsDir()` and written and listed the moment it is made; nothing
scans `ProjectsDir()` any more, no directory is derived from an id, and
"persist only once the chat is not empty" goes. Trust is recorded per source for
every project alike, so the by-location `IsEditorsOwnProject` goes too.
*Decided 2026-10-11: yes.*

**D2a — Deleting.** Home's delete moves the project's folder to the macOS Trash
and drops it from the list, for every project.
*Decided 2026-10-11: Trash (over "only forget it" and "delete for good").*

**D3 — Export.** Not part of this plan. Its build-command-or-scene-player split
stays; M2 changes only the test that picks the scene player (module empty →
module is the engine's scene), so that it keeps working.
*Decided 2026-10-11: leave export alone.*

## Milestones

### M1 — One list (D2, D2a) — DONE (build 248)

- `projects.json` becomes `{"version": 2, "projects": [{path, trustedCode}]}`.
  Reading the old shape (a bare array, or no file) is the one conversion: every
  project directory directly inside `ProjectsDir()` is added, with the sources
  of its current `scene.json` recorded as trusted (they were trusted by
  location until now, so nobody is asked about code they already ran), and the
  file is rewritten in the new shape. The scan never runs again.
- `SavedProject::directory` always set; `DirectoryOf`, `LoadProjectsFrom`, the
  `ProjectsDir()` fallbacks in `ActiveProjectDirectory`/`ActiveProjectModulePath`
  and `OpenProject`'s directory fix-up go.
- `CreateProject` makes the directory (unique name under `ProjectsDir()`),
  writes the manifest and lists it; `ShouldPersistActiveLocked` goes.
- `IsEditorsOwnProject` goes; `IsCodeTrusted`/`TrustCode` read and write the
  list for every project.
- `DeleteProject` (by directory, not id) trashes the folder
  (`NSFileManager trashItemAtURL`) and drops the entry.
- The AI reply worker finds its project by directory, not id.

Acceptance: on the existing workspace Home lists the same six projects and
`projects.json` holds six entries in the new shape, behaviour sources recorded
for the AI projects that have behaviours; a project directory dropped into
`ProjectsDir()` by hand afterwards is NOT listed; New Project creates and lists
its directory before anything is said; deleting a fresh test project puts its
folder in `~/.Trash`; a behaviour scene opens and runs without a trust prompt.

Landed as described. `LocalDataServiceMacOS.mm` holds the Trash call. Home's
order is now the list's order, newest last (shown first), instead of a folder
scan's.

Verified on the live workspace, build 248:
- First launch converted `projects.json` (one entry, Cities) to version 2 with
  six entries; the race track got its one source (`1b2904d9fc64e30a`) as
  trusted. Home shows the same six rows. The sorted path set equals the
  baseline's (Cities + the five folders).
- Opening the race track: `Behaviours from 84eef4fced328322.dylib: 1 made`,
  no trust question; `/objects` lists its 8 objects.
- New Project made `New Project_2026-10-11_03-41-10/project.json` and the list
  went to 7 before anything was said. Its delete removed the folder and the
  entry (back to 6), with no failure in the log. This session cannot read
  `~/.Trash` (TCC), so the move itself was shown with a probe of the same
  `trashItemAtURL` call, which reported `/Users/nurdogan/.Trash/<probe>`.
- A `hand-dropped-probe/project.json` put into `projects/` and a restart: not
  listed, list still 6.
- One `/exec` ("make a red cube on a grey floor") in a new project: its
  `project_log.txt`, `scene.json` and title landed in that directory, and
  `/objects` showed Red Cube, Ground, Main Camera. Deleted after.
- `diff -r` of the five AI projects against the pre-change copy: identical.

### M2 — The scene is a module (D1) — DONE (build 249)

- `src/Scene/` (new): `AiSceneGame.{h,cpp}` moved from `Runtime/Contexts/Game/`,
  `SceneModule.cpp` with `GHOST_GAME_MODULE`. Target `ghost-scene` (MODULE,
  `ghost-engine-api`, `-undefined dynamic_lookup`, as Cities builds), copied into
  the editor bundle's `Contents/PlugIns/` before the version step.
  `GhostScenePlayer` compiles `AiSceneGame.cpp` beside `ScenePlayerGame.cpp`,
  the way Cities' player compiles its game.
- `Constants::SceneModuleFile` and `Constants::EngineModulesDir()`.
- Manifest without `module` reads as `ghost-scene.dylib` (the conversion; written
  back on the next save); `CreateProject` names it.
- `ProjectService::ModulePathOf`/`ActiveProjectModulePath`: the one search.
- `GameLoader`: no `AiSceneGame`, no empty-path case.
- Export: scene player when the module is `SceneModuleFile` (D3).

Acceptance: the log says `Opened game module: Scene (ghost-scene.dylib)` when an
AI project opens; `/objects` lists the same objects with the same transforms as
before; Play runs physics as before; Cities opens and its `/objects` is
unchanged; exporting an AI project still produces an app that passes
`codesign --verify --deep --strict` and runs.

Landed as described, with one change: `ProjectService::ResolveModulePath`
looks in the engine's modules first and the project's directory second. With
the project first, a shared folder holding a file named `ghost-scene.dylib`
would have been loaded in place of the engine's scene — before this plan the
editor never loaded a dylib out of an AI project's folder (native-behaviours.md
D4). A game's module keeps a name the engine does not use, so it is found in
its directory as before. No ABI bump: `IGame` and the runtime services a game
calls are unchanged; the runtime only lost `AiSceneGame`, which no module used.

Verified, build 249 against build 248, through `/objects` after a fresh launch:
- `nm`: the runtime dylib has no `AiSceneGame` symbol; `ghost-scene.dylib` in
  `Contents/PlugIns/` exports the four `Ghost*` entry points. The log says
  `Opened game module: Scene (ghost-scene.dylib)`.
- Rotation physics (11 objects), the race track (8, with its behaviour) and
  Cities (10): `/objects` at load identical to build 248 byte for byte, and
  after Stop identical for both scenes. After a timed Play the same objects
  moved in both builds; the bodies still falling differ by one and the same
  0.498 m (about one frame at their ~30 m/s), which is the `sleep` timing the
  capture uses, not the solver.
- Export of the race track took the scene player path ("Shipping 1
  behaviour"), passed `codesign --verify --deep --strict`, and the app ran:
  `Applied 8 entities`, `Behaviours from behaviours.dylib: 1 made`. The test
  export was deleted after.
- The race track's manifest, saved on the way Home, gained
  `"module": "ghost-scene.dylib"` and nothing else; Cities' manifest is
  unchanged.

## Out of scope

- Export's two paths (D3).
- The AI pipeline feeding `SceneService` directly, whatever game is active.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-11 at the user's request ("tüm projelerin
> yapısını ortaklaştır, dallanma olmamalı"). D1–D3 decided by the user the same
> day (see each "Decided" line). M1 landed as build 248, M2 as build 249.
> Export's two paths remain, as D3 decided. File:line references are snapshots
> of 2026-10-11 — grep the symbol.
>
> **Changed by every-project-native.md (2026-10-11):** the engine's scene module
> (`ghost-scene.dylib`) and the scene player are gone; every project builds its
> own module, and an older manifest naming the scene is converted on open.
