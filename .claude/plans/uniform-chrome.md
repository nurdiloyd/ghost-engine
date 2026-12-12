# One chrome for every project

**Status:** done (2026-09-21).

The editor's top bar is not the same twice. It asks the running game what to draw
around it (`IGame::Chrome`, `IGame::ViewCount`) and asks the project whether it
can be built (`ProjectService::ActiveProjectCanBuild`), so an AI scene gets a
Scene/Game toggle and a Play button and no Export, while Cities gets an Export
button and neither of the other two. Opening a different project rearranges the
editor.

## Goal

Every project, whatever runs in its viewport, is framed by the same bar: Home,
the Scene/Game toggle, the editable title, Play/Stop, Export. Not the same
picture with dead buttons — the same bar, with all five doing their job. Nothing
in `EditorUIProjectScene` asks what kind of thing it is holding.

## Decisions (taken 2026-09-20)

- **D1 — the Scene view's camera is the EDITOR's.** The engine drives a turntable
  camera and hands it to whoever is rendering; a game uses it in the Scene view
  and its own camera in the Game view. This is why the toggle can be universal:
  the editor no longer needs the game's permission to have a second view. The
  fit is better than it looks — `EditorCamera` is focus/yaw/pitch/distance
  (`EditorCamera.h:28-37`) and Cities' renderer already takes exactly those four
  numbers (`CityRenderer::SetCamera`, called from `CitiesGame.cpp:145`).
- **D2 — Play is snapshot and restore, for every game.** Stop puts the world back
  where Play found it. Both games already serialize themselves — the AI scene by
  transform-per-name (`SceneService.h:79`), Cities into `city.json`
  (`CitySave.h`) — so this is a memory-backed variant of what each already does,
  not a new mechanism.
- **D3 — Export builds every project, AI scenes included.** A project whose
  manifest names a `build` argv runs it, as now. A project with none is an engine
  scene, and the engine knows how to ship one: `ghost-player-main` already exists
  as the `main()` a shipped game links (`src/Player/`), so an AI scene exports as
  that player plus the project's `scene.json`.

## Milestones

### M0 — the editor owns the camera, so the toggle is universal

- `IGame.h`: `ViewCount/ViewName/ActiveView/SetActiveView` leave the interface;
  `Render` gains the view it is being drawn for and the camera to draw it with.
  `ViewportShape` stays — it is a real question, and `PhoneFrame` is still only
  the AI scene's Game view. (No longer: see *Settled afterwards* under M3.)
- `GameHost` owns the view mode and the `EditorCamera`, and drives the camera
  from pointer input over the panel — the navigation `AiSceneGame::NavigateSceneView`
  does today (`AiSceneGame.cpp`), moved out of the game.
- `SceneRenderer::Render` takes the camera rather than owning one
  (`SceneRenderer.h:35,39,62`); `AiSceneGame` stops holding `viewMode`.
- `EditorUIProjectScene::DrawViewModeToggle` (`:657-700`) asks the host, not the game.
- Cities renders through the given camera in the Scene view and its own rig in the
  Game view (`CitiesGame::Render`, `project-cities/src/CitiesGame.cpp:141`).
- `GHOST_MODULE_ABI_VERSION` 4 → 5 (`GameModule.h:23`), engine first.

**Acceptance:** both projects open in the Scene view, orbit/pan/dolly the same
way, and switch to their own Game view with the same toggle in the same place.

**Landed as:** `GameView`, `SceneCamera`, `GameFrame` and `SceneFraming` in
`IGame.h`; the view, the `EditorCamera` and the navigation moved into `GameHost`,
which builds one `GameFrame` per frame for the step and the draw alike;
`EditorCamera::Reset` takes a point and a radius, so a 200 m city and a 4 m stage
both open framed; `SceneRenderer` takes the camera instead of owning one; Cities
gained `SetCameraLookAt`, renders through it in the Scene view and leaves its rig
to the Game view. `GHOST_MODULE_ABI_VERSION` is 5.

**Verified** on build 77: Cities opens in the Scene view framed on its whole
ground plane, the toggle switches it to the RTS rig with traffic running, and the
AI scene is unchanged — Scene grid, Play switching to the phone frame, physics
running. Cities' 155 solver checks still pass.

**Settled afterwards (build 86):** M0 left the two views arguing over input, with
only the wheel settled and a note that nothing stopped a game reading keys in the
Scene view. The answer turned out to be simpler than a per-input rule: the Scene
view is the editor's surface and nothing of the game's runs there at all.
`GameHost::DrawActiveGameHud` draws no HUD in it and `Input::IsGameInputAllowed`
is false in it, so tools, scripts and camera rigs are all deaf. The world is
still drawn — looking at it is the point — and the engine enforces this rather
than each game remembering to.

### M1 — Play everywhere

- `IGame::Snapshot()` / `Restore(const std::string&)`; `GameHost` takes the
  snapshot on the Play edge and restores it on Stop, and skips `Update` while
  stopped so a stopped world is frozen rather than merely un-snapshotted.
- `SceneService`'s `playSnapshot` becomes the AI scene's implementation of it;
  Cities implements it over `CitySave` with a string instead of a file.
- `EditorChrome::playButton` goes.

**Acceptance:** drawing a road in Cities, pressing Play, driving the traffic and
pressing Stop leaves the city as it was drawn.

**Landed as:** `IGame::Snapshot()` / `Restore()` — no return value, because there
is no one form a game serializes in and asking for a string would mean the AI
scene inventing the registry serializer it deliberately does not have.
`GameHost::Update` finds the two edges of `g_isPlaying` for every game, calls
them, and shows the game's own view on the way in; `GameFrame` carries
`isPlaying`, so a game gates its own gameplay rather than reading a global.
`SceneService::Step(bool)` stopped finding those edges itself and its
`OnPlayStart`/`OnPlayStop` became the AI scene's two methods. Cities snapshots
through a new `CitySave::ToText` and restores through `CitySave::FromText` over
`RoadNetwork::Clear` and `BuildingPlacer::Clear`, rebuilding the router and the
spawner because both were handed a trunk that no longer exists; its traffic is
the one thing it holds while stopped. `EditorChrome::playButton` is gone, and
with it `AiSceneGame::Chrome`. `GHOST_MODULE_ABI_VERSION` is 6.

The input gate moved rather than disappearing: it used to ask whether a game had
a Play button at all, which stopped being a distinction once every game had one.
`IGame::ReadsInputWhenStopped()` asks the real question — a city's build tools
are how its world is edited and want input either way, an AI scene's Lua is
gameplay and does not.

> Overturned 2026-09-21: no game reads input while stopped, in either view, the
> way Unity's Game view takes none in edit mode. `ReadsInputWhenStopped` is
> gone, the `Input` reads refuse themselves while `IsGameInputAllowed` is false,
> and a stopped HUD is drawn inert. ABI 8. See CLAUDE.md's decisions.

**Verified** on build 81: in Cities, Play switched to the Game view and started
the traffic, a road drawn during the run was there, and Stop took both the road
and the cars away. In the AI scene, Play dropped the entities and Stop put them
back where they were authored.

### M2 — Export everywhere

- A scene player: the runtime plus a `GhostCreateGame` that returns `AiSceneGame`,
  built by the engine and carried inside the editor's bundle.
- `ProjectService`: a project with no `build` argv exports by copying that player
  and its `scene.json` rather than by running a command.
- `ActiveProjectCanBuild` goes; `EditorUIExportScene::StartProjectBuild` gains the
  second path (`:180-205`).

**Acceptance:** exporting an AI-scene project produces a `.app` that opens its
scene with no editor around it.

**Landed as:** `src/Player/ScenePlayerGame.cpp` — sixteen lines answering
`GhostCreateGame` with an `AiSceneGame` — and a `GhostScenePlayer` bundle built
beside the editor and copied into its Resources, so exporting a scene is a copy
and never a compile. `PlayerMain` runs the project its own bundle carries when it
carries one, which is what makes the copy that project. `StartSceneExport()` and
`FailExport()` in the export scene; `ActiveProjectCanBuild()` is gone and the
Export button is drawn for every project, which is the M3 line for that button
taken early.

**Verified** on build 79: the button appears on an AI-scene project, exporting
writes `<project>/export/<title>.app`, and that application opens on its own —
`[GameHost] Loading game: Scene`, `[SceneService] Applied 2 entities` — with the
scene on screen and no editor anywhere.

**Fixed afterwards (build 85):** the exported application took the whole window,
so the AI scene's Game view was stretched to the desktop's aspect rather than the
1170:2532 it asks for — a player never looked at `Shape()`. It does now, centring
the shape it is given and filling the rest of the window behind it.

Two things that were not cosmetic came out with it. A player never set
`g_isPlaying`, so after M1 a shipped game opened permanently stopped: no physics,
no traffic, every system that asks whether the game is running told no. A player
IS the run, and says so at boot. And with that true from the first frame, a
queued scene would never have been applied — `Step` holds scene application while
Play is on — so `AiSceneGame::Load` applies its scene rather than queueing it.
That is what the queue was always for: the reply worker's handoff, not the write
path. A game loading its own project is already on the main thread and already
inside the frame, and has nothing to wait for.

### M3 — the bar is the bar

Mostly done on the way through M1 and M2: the toggle, Play and Export are already
drawn unconditionally, and `EditorChrome` is down to its last field.

- `EditorChrome` is deleted and `IGame::Chrome` with it; `DrawTopBarOnMainWorkspace`
  (`:557-625`) draws five things unconditionally.
- `editableTitle` is the last field, and no game sets it false — but a game
  project's title is its manifest's, and renaming Cities from the top bar writes
  a `project.json` in someone else's repository. Deciding what an editable title
  means there is the whole of what is left.

**Acceptance:** `EditorUIProjectScene.cpp` contains no branch on what game is running.

**Landed as:** a deletion. `EditorChrome` and `IGame::Chrome` are gone, the title
is drawn like everything else beside it, and the only thing left in that file
that asks the game anything is `Shape()` — which is not chrome but the shape of
the viewport itself, and stays by D1. `GHOST_MODULE_ABI_VERSION` is 7.

`editableTitle` turned out never to have been false: every game took the default,
so removing the question changed no behaviour. The thing it was standing in front
of is real but older than this plan — a project opened by path keeps its title in
its own `project.json`, so renaming Cities from the top bar writes a file in
another repository on the next save. That is worth deciding on its own terms; it
was not this plan's to decide, and pretending the field guarded it would have
been fiction, since nothing ever set it.

**Verified** on build 82: Cities and an AI-scene project draw the same five
things in the same places — Home, Scene/Game, the title, Play/Stop, Export — and
Cities' 155 solver checks still pass.

**Settled afterwards:** `Shape()` was the last thing in that file that asked the
game anything, and it was still enough to make two projects look like two
editors — one viewport inset in a rounded phone frame that pulses orange while it
runs, the other square to the window with no border at all. So the answer moved
to the engine: `DefaultViewportShape` (`IGame.h`) gives the Game view the phone
frame and the Scene view the column, `IGame::Shape` returns it, and
`AiSceneGame`'s override is gone. The question stays asked, because a game the
phone aspect would letterbox is real — but until one exists, every project is
framed the same way.

## Verification

The loopback agent server, as always: `/screenshot` of both projects' top bars
side by side, `/input` to work the toggle and Play, and for M2 the exported
bundle opened by hand.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-20 and finished 2026-09-21, as builds 77
> (M0), 79 (M2), 81 (M1) and 82 (M3). D1–D3 were decided by the user on the first
> day, in the shape below. M2 and then M1 were taken out of order, each time
> because the missing button was what got noticed. File:line references are
> snapshots of both repos on 2026-09-20 — grep the symbol.
