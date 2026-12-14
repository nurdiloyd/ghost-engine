# Ghost Engine — agent guide

Short on purpose. The long-form truth is in the header comments and docs this file
points at, and three of its own sections live in `.claude/guide/` (Repo map,
Verify without hands, Architecture): a section named "CLAUDE.md, '<name>'"
is the one of that name here or the guide file it points to. When a doc gives `file:line`, grep the symbol: line numbers are snapshots.

## What this is

An AI-powered game editor for macOS and Windows. The user describes a game to an
agent outside the editor — a Claude Code session, through the MCP tools `.mcp.json`
gives it (`ghost-mcp.py`, the editor's commands over its agent server) — and the
agent builds it by editing the project's files and driving the editor: the scene in
`scene.json`, each object a Transform plus the MeshRenderer, SpriteRenderer, TextRenderer,
ParticleSystem, Animator, GroundLayer, Collider, Rigidbody, Camera, Light and Behaviour components it has
(components.md, ui-objects.md, scene-objects.md, skeletal-animation.md), and each behaviour a
C++ file under
`src/behaviours/`. Every project is C++ in its own directory that the editor builds
into its module; the scene becomes EnTT entities rendered in 3D with physics and those
behaviours. The editor carries no AI of its own: its Architect, a Claude chat
inside it, was removed on 2026-12-13 (the user's word; architect-agent.md).
See [README.md](README.md).

Everything in the viewport is an `IGame`, and `GameHost` runs exactly one, loading
it from and saving it into the project's own directory. Every game is a C++
MODULE that owns its world, its systems and its renderer, with the editor
lending it the window, the viewport and the clock; its screens are objects of
its own (game-ui.md D1). A project the editor
makes is a `Game : SceneGame` (`Contexts/Game/SceneGame.h`, the runtime's world:
SceneService, physics, SceneRenderer) in `src/Game.cpp`, built by the editor from
`src/` into the project's module, `game` (`game.dylib` on macOS, `game.dll` on
Windows; `ProjectBuilder`). The editor draws the same bar around whichever it holds — Home, the
Scene/Game toggle, the title, Play/Stop (and Pause right of Stop while the game runs), the speaker that mutes the game (Export is the project map's
Export node's) — and asks it only what shape to
give the viewport for the view being shown (`IGame::Shape`). Which game
a project opens with is whatever its manifest names: `GameLoader` opens that module
and runs what it makes, and does nothing else. There is no catalog and there are
no kinds of project — a project is a directory whose manifest names its module:
built by the editor from `src/` into `work/module-cache/`, or by the
manifest's `build` beside the manifest (`ProjectService::ResolveModulePath`). The
editor carries no game module of its own. A module declares itself with
`GHOST_GAME_MODULE` (`Contexts/Game/GameModule.h`); the runtime links no game and
names none.
The one game built with it so far is [Cities](https://github.com/nurdiloyd/project-cities),
a port of the Unity city builder planned in
[.claude/plans/cities-port.md](.claude/plans/cities-port.md). It is not part of
this repository, and it is a project like any other: a `CitiesGame : SceneGame`
whose roads and buildings are objects of its `scene.json`, built by the editor
from its `src/` and edited by the editor as any project is
([.claude/plans/cities-on-scene-game.md](.claude/plans/cities-on-scene-game.md)).
It is opened from the Home screen with Open Project, the system's folder
picker beside New Project (`show_open_project_dialog`; `open_project` takes
the path itself), and stays listed from then on.

## Repo map

**In [.claude/guide/repo-map.md](.claude/guide/repo-map.md).**
Where everything is: `ghost-engine-source/` (`src/Runtime/`, the shared
runtime; `src/Editor/`, the editor), the `bend-gui/` submodule (BendGUI,
changed on a branch from bend-gui's `origin/master`), `project-cities/`
(a repository of its own), the untracked `ghost-engine-workspace/`,
`.claude/plans/`, the development bundle in the checkout's archive/releases (ghost-engine-workspace/export on a Mac) and `version.txt`.

## Build and run

Every trap is explained in [ghost-engine-source/BUILD.md](ghost-engine-source/BUILD.md).

```bash
./ghost-engine-source/export-debug.sh        # configures on first use, then builds
./ghost-engine-source/run-debug.sh          # opens the newest Debug bundle
```

On Windows (the port in progress, `.claude/plans/windows-port.md`; the editor
opens, builds a project's game with MSVC and plays it, and answers the agent
server) the loop is `dev.py`, and the bash
scripts are not used:

```bash
python ghost-engine-source/dev.py doctor     # the toolchain: Build Tools, SDK, cmake, ninja, a sample DLL
python ghost-engine-source/dev.py build      # stops this checkout's editor, configures if needed, builds (optimised)
python ghost-engine-source/dev.py run        # opens the newest "GE <n> - Dev" folder in the checkout's archive/releases
python ghost-engine-source/dev.py open <name> [--project <dir>]  # another window beside it: its own copy of the build, data and port
python ghost-engine-source/dev.py close <name>  # closes that window
python ghost-engine-source/dev.py build --debug  # the Debug tree, for the debugger, "GE <n> - Dev Debug" (run, open take --debug too)
python ghost-engine-source/dev.py release    # the shipping editor, "Ghost Engine <n>", zipped into archive/releases (BUILD.md "Windows release")
python ghost-engine-source/dev.py run --release  # opens it on its own data folder; open, stop, command and screenshot take --release too
```

On Windows the development editor, "GE <n> - Dev", is a Release build with
the agent server and the test hooks (`GHOST_OPTIMIZED_EDITOR`): the Debug one
costs 2 to 27 times its work a frame (editor-performance.md M3, M4). Debug is
built only when a debugger is wanted.

A game project is opened from the editor's Home screen with Open Project (the
system's folder picker, `LocalDataService::BeginChoosingFolder`, which never
stops the frame) or by `open_project {"path"}`, and the editor builds it; a manifest may still name a `build` argv of its own, which Cities no
longer does.

- PARALLEL WORK: one git worktree per session, each running an editor of its own
  (the `project-workflow:new-worktree` skill; this repository's specifics
  are in "Worktrees" below).
  `git worktree add --no-track .claude/worktrees/<name> -b <name> origin/master`
  from the main checkout (inside it, where Claude Code keeps its own
  worktrees, which `.gitignore` leaves out; no-track, so master never becomes
  the branch's upstream), then build and run there as above. A session
  there reads the main checkout's CLAUDE.md and skills above it too: the
  branch's own copy is the one that holds for its work. On Windows the
  build tree is deep and MSVC keeps to 260 characters a path: under
  `C:\Dev\ghost-engine` a worktree's name may be up to about 35
  (BUILD.md "Windows"). The worktree has its own build directory, bundle and `ghost-engine-workspace/`,
  and its own data folder (on Windows `%LOCALAPPDATA%\Ghost Engine Dev (<name>)`,
  the main checkout's `Ghost Engine Dev`; on a Mac the workspace),
  so its own projects, log and behaviour cache, and no projects to start with: open
  Cities by path — a clone of it, beside this repository as `../project-cities`
  like Sands, cloned when it is wanted. On Windows its editor, like every editor, takes agent port
  9090 when it is free and whatever port the system gives when it is not (the user's word,
  2026-12-13), and says which in its endpoint file, where `dev.py` and the MCP tools find it;
  on a Mac the first `run-debug.sh` there gives it one of its own (`work/agent-port`, from
  9091). `run-debug.sh` only ever stops its own
  checkout's editor. The first build of a worktree is a full one.
- ALWAYS AN EDITOR OF YOUR OWN (the user's rule, 2026-11-15): an editor already
  open is never driven, whoever's it is — the user's, another session's, the
  master editor (the main checkout's build of master, `GE <n> - Dev`, whose window
  on 9090 is the user's). To open a project, build it, play or send input, open one of
  your own: a space of your own (the `new-space` skill: a new worktree and its
  editor) or a new window from a copy of the same build: `dev.py open [<name>]` (Windows), always a
  new one and never one already open, runs its own copy of the build (in
  `ghost-engine-workspace/editors/<name>/editor/`, so a build of the master
  editor never closes it: branch and worktree work never runs the master
  editor's program, the user's rule of 2026-12-06) with
  `GHOST_DATA_DIR=ghost-engine-workspace/editors/<name>/` (its own log, projects,
  module cache, trust and Play saves) and an agent port from 9100, and `dev.py
  close <name>` closes it, every tab of it; the `new-editor-window` skill has the rest. Reads
  (`--state`, `/screenshot`, a command that only reads) may be sent to any editor.
  A TAB of a window (editor-tabs.md) is an editor of its own: one an agent
  opened with `new_tab {"background": true, "project": <dir>}` (or
  `"newProject": <title>`) is that agent's (attach the pid it answers), and
  the tab in front and every other tab stay off limits.
- TABS (editor-tabs.md, editor-tabs-shell.md): a window is a group of
  processes of one data folder. The process a launch starts is the window's
  SHELL: it owns the window, draws the tab strip (a row of tabs as tall as a
  button, the window's padding above them and a card's padding below, down
  to the stroke of its bottom edge, 34 points at the theme's defaults and
  100 %, `EditorUIProjectScene::ShellTabStripHeight`: Home
  at its left end, which takes the tab in front back to Home and is dimmed
  while that tab is there, then the tabs, then Settings, which opens Home's
  settings popup and is dimmed while the tab in front has a project open,
  and the window's own buttons at its right end on Windows) and, under it,
  the picture of the tab in front, and opens no project. A TAB ON HOME IS NO
  PROCESS (editor-tabs-shell.md D10, the user's word of 2026-12-13): its id
  is below zero, and the shell draws Home itself under the strip, the one
  Home every such tab shares, so a new tab (`+`, Ctrl+T, `new_tab`, a
  second launch) is shown at once. Opening or making a project there starts
  that tab's process in its place, which opens it, and Home stays drawn
  until it has; going Home from a project (the strip's Home,
  `send_tab_home`, `go_home` in a tab) ends the tab's process, saved as
  close_tab saves, and puts a tab on Home in its place. A tab's own bar has
  no Home, and begins with the view toggle. Every tab with a project is a
  whole editor process (`Contexts/Editor/Tabs/TabService`) whose own window
  is never shown:
  it draws its frame into a framebuffer of its own (`TabFrame`, the
  `IRemoteWindow` GLBridge asks in place of its window), hands it over in
  textures the two share (`SharedSurface`: Direct3D 11 through
  `WGL_NV_DX_interop2`; nothing on a Mac yet), and is told the window's size,
  pointer and keys by the shell through memory they map (`TabLink`). A switch
  (`select_tab`) is the shell drawing another tab's texture once that tab has
  drawn: no window is shown or hidden by it. So a tab's picture, its points
  and its `/screenshot` begin under the strip, at its own top (Play at y 20),
  and the port a launch is given (`GHOST_AGENT_PORT`, `work/agent-port`) is
  the SHELL's (`work/tabs/shell.json`, the endpoint file's `shell`, "front"
  while Home is shown), which answers Home's commands: its `open_project`
  and `new_project` open the project in the tab on Home in front and answer,
  once that tab's process has it open, with its pid and port
  (`followAgentPort`, which the MCP tools follow; `go_home` in a tab answers
  the shell's), and a project's tab takes any port. An agent that drives the
  window: its `/input` on the strip works the tabs, and under the strip
  (34 points down at 100 %) it is handed to the tab in front as the user's
  hand is, which that tab refuses while an agent drives it. A tab behind
  works in full, and sleeps between frames while idle; so do the tab in
  front and the shell, untouched, drawing a frame in two seconds
  (`ApplicationContextController::SecondsToWait`, editor-performance.md
  M4 (2)), each woken at once by the other through the link. The cursor's shape,
  the cursor held for mouse look and the folder picker are asked of the shell
  by the tab. Commands, in the shell and in every tab: `new_tab`,
  `select_tab`, `close_tab`, `move_tab`, `send_tab_home` (the strip's Home),
  `show_tab_settings` (the strip's Settings), `close_window`, `list_tabs`
  (a tab on Home is `home` true), `get_state`'s `tabs`. A second launch on a
  folder becomes a new tab on Home and ends. A project is open in one editor at a time (D6). `GHOST_TABS=off`
  keeps an editor to a window of its own, with no shell, as does a machine
  whose driver cannot share textures; with it, `GHOST_OFFSCREEN_FRAME=1`
  draws the frame through its own framebuffer, to check that detour alone.
  `tabs-test.py`, `shared-folder-test.py` and
  `.claude/plans/editor-tabs-flash-measure.py` check them.
- A new `.cpp`/`.mm` needs no reconfigure: sources are collected with
  `file(GLOB ... CONFIGURE_DEPENDS)`, re-checked by every build. A file that is one
  platform's half (`ProcessPosix.cpp`/`ProcessWin32.cpp`, a `.mm` and its Windows
  twin) is listed per platform in the engine's CMakeLists, and the path tracer's
  by `GHOST_RAY_TRACING_BACKEND` (`metal` on macOS; `-DGHOST_RAY_TRACING_BACKEND=none`
  builds on a Mac the half Windows builds). The script pins the
  Xcode SDK and the CMake policy flag; the raw cmake lines are in BUILD.md.
- `tapi error ... arm64e.x1` means the wrong SDK; run `export-debug.sh --reconfigure`.
  LaunchServices `-600` means the old instance is still dying; retry.

## Verify without hands

**In [.claude/guide/verify-without-hands.md](.claude/guide/verify-without-hands.md).**
How to look at the editor or a game without a person: the agent server
(every Windows editor, the Mac's Debug one, and development exports,
loopback, the checkout's editor's port: 9090 when it was free,
another when not, as its endpoint file says; on a Mac `work/agent-port`
in a worktree), the MCP tools `.mcp.json` gives this session, the routes
(`/input`, `/command`, `/objects`, `/screenshot`), screenshots, pixels and
videos, the lock, Play and Export. Read it before driving an editor. Its
rules, kept here: EVERY request names its agent (`X-Ghost-Agent`); COMMANDS
FIRST, clicks only for what has none; read the log by command
(`read_log`); the input tools take the agent lock, so `release` when done;
always pass `curl --max-time`; author a test `scene.json` only while its
project is closed.

## Architecture in ten lines

**In [.claude/guide/architecture.md](.claude/guide/architecture.md).**
How the editor and the runtime are put together: `main.cpp` and the
contexts, the services, the frame order, authoring, the data flow from a
project's files to a rebuilt module, saves and persistence. Read it before
changing a service, the frame or how a project is stored.

## Threading contract (hard rules)

Long-form comments: SceneSpec.h, SceneService.h, SceneRenderer.h, Input.h, AgentServer.h.

- The EnTT registry, behaviour modules and their instances, and every OpenGL call are
  MAIN THREAD ONLY. So is every Metal object of the path tracer
  (`RayTracingService`, `PathTracer`), with two exceptions (path-tracing.md
  "Threading"): the kernels are made on Metal's own queue and published
  through an atomic, the upscalers on a dispatch queue of their own and
  published under a mutex, and a command buffer's completion handler only
  ever sets atomics in a block it holds by `shared_ptr`, never `this`.
  The one OpenGL work off it is `GLProgram`'s warm-up (BUILD.md): joinable
  threads that compile and link the programs the last run linked on hidden
  contexts of their own (`IGLBridge::CreateBackgroundContext`, sharing
  nothing with the window's), made and destroyed on the main thread
  (`GLProgram::EndWarmUp` before the window goes), touching only their own
  GL objects and atomics, never logging. Their calls pass straight
  through `GLStateShadow`, which keeps the main thread's GL state in
  glad's table and answers its glGets from it (editor-performance.md M6).
  `capture_frames`' PNG writer is a joinable thread that touches only the
  frames it is handed (`FrameCapture`). So is `AtmosphereBuilder`'s, which
  builds a moving sun's sky tables in its own copy of the atmosphere and
  hands them over under its mutex, swapped, never copied, waking the main
  loop (`WindowService::WakeMainLoop`, any thread); it builds a
  scene's first whole atmosphere too (`RequestWhole`), and the world is not
  drawn until that is in. So are the `WorkerPool`s of `MeshReader` and
  `TextureDecoder`, which read a project's mesh files and decode its images
  (stb_image, each thread its own flip) and hand the results back under
  their mutex, never calling GL: `AssetService::Update` uploads them a few a
  frame (4 ms each kind), a mesh being read is drawn as nothing (an empty
  mesh, `IsMeshLoading`) and a texture reads as 0, the mesh in its own
  colour, until it is in; a rig (`RigForName`) is read at once, the Scene
  view is framed again once the meshes are in unless it was moved, a
  `capture_frames` or `render_frames` picture waits for every one, and a
  player holds its splash until they are in. A game may go on loading over
  frames after `Load` (`IGame::ContinueLoading`, game-loads-aside.md D1):
  its own threads make what takes seconds, and the main thread only asks
  each frame whether they are done, never waiting; meanwhile it is neither
  updated nor drawn and its views say "No view". A `PathTracer` waits for its last command buffer before it frees the
  surfaces Metal writes. A command buffer holds about 50 ms of GPU work at most
  (a still picture's later samples are traced a band of rows a frame), and one
  the GPU stops turns the tracer off until the app restarts
  (`RayTracingService::TurnOffForSession`, `rayTracing.reason`).
- The rigid bodies are Jolt Physics' (jolt-physics.md), and every call into a
  `PhysicsWorld` is the MAIN THREAD's, like the registry it mirrors. Jolt's own
  pool of threads (the cores less two, at most eight, one a process:
  `PhysicsRuntime`) works only inside `PhysicsWorld::Step`, while the main
  thread waits in it and works beside them. Its contact callbacks run on those
  threads with every body locked: they read the two bodies and push an event
  under a mutex, nothing else, and the main thread turns the events into the
  touches behaviours are told of after the step. What Jolt traces or asserts
  from any thread is queued and logged by the main one. Jolt's headers are
  named in `PhysicsWorld.cpp` alone (D4): no other source, and no game module,
  sees a Jolt type. Bodies are made, moved and read only by
  `SceneBodies::SyncIn` and `SyncOut`, from the components, which stay what
  everything writes and reads, but for what a game's own C++ asks by handle
  (SCENE-OBJECTS.md, "What a game's own C++ gets"): a placement is applied as
  it is made (`SceneBodies::Place`), and a ground tile is the world's alone,
  with no component (`SceneService::AddGroundTile`). The world is made again
  at every `ApplyScene`.
- AudioService is miniaudio's engine (sands-engine.md E8): every call is the main
  thread's, and miniaudio mixes on its own audio thread and keeps its node graph
  safe across the two. A clip's samples live in a deque, never moved, and are
  freed (`ReleaseClip`) only once no sound reads them; `GameHost::Clear` stops
  every sound (`StopAll`) after the game unloads and before its module goes. A
  loop's volume glides to each new value over 10 ms (miniaudio's gainer,
  sands-engine.md E26), so a level set every frame does not click; a
  one-shot's is applied at once. The output's peak and RMS are measured on the
  audio thread into atomics (`get_state`'s `audio`), and only then faded out
  there while it is muted (`AudioService::SetMuted`, an atomic: the top bar's
  speaker left of Adjust, `set_audio_muted`, Cmd+Shift+M), so the volumes a game
  sets and the meter are untouched by it. The editor opens muted
  (`ApplicationContextController`), a player with its sound.
- The agent server's threads touch no registry: a route queues its request,
  and the main thread answers it at the start of a frame
  (`AgentServer::ProcessEvents`); SceneSpec.h must never include entt, since
  SceneParser reads scenes off the main thread too (the builder's worker).
- The agent-server thread is a joinable member joined in `AgentServer::Shutdown`,
  and `ProjectBuilder`'s worker in its own `Shutdown`. Never `detach()`. A
  worker never logs: it queues lines that its `Update` logs on the main thread.
- Never cache `entt::entity` across `ApplyScene`; entities are re-created.
  Nothing may hold a behaviour instance across `ApplyScene` or past its game either:
  `SceneService` destroys every instance through the registration that made it before
  the registry is cleared and when the game goes (`DestroyBehaviourInstances`,
  `BehaviourModule`). A game's world lives exactly as long as the game.
- `ProjectService` fields are guarded by `projectMutex`; read them under the lock.

## Decisions we will not re-litigate

- The Scene view is the EDITOR's surface, not a second place to play in. The
  world is drawn there, through the editor's camera, its screens' objects
  where they stand, and `Input::IsGameInputAllowed` is false, so no tool, no
  behaviour, no screen and no camera rig reads anything. And the Game view
  hands the game input only while Play is on: a stopped game is on show —
  drawn, screens and all — but deaf, the way Unity's Game view is in edit
  mode. Both are the one gate, and the `Input` reads refuse themselves while
  it is shut, so a game cannot forget it (the first one that did built roads
  in the Scene view); the editor camera reads `Input::Editor`, and a game's
  screens hit-test with `Input`'s mouse, which the gate parks at (-1, -1).
  `IGame::ReadsInputWhenStopped` is gone (decided 2026-09-21), and so is
  `IGame::DrawHud` (game-ui.md M4, 2026-11-08). The gate opens with the run,
  which the next decision gives to `GameHost`.

- The RUN belongs to `GameHost`, not to a flag anyone may write. A game is two
  halves — the world it loaded, which is fixed, and a runtime loop over it — and
  nothing starts the loop by itself. `StartUndoableRun` is the editor's Play: it
  keeps the world first so `StopRun` can put it back. `StartRun` keeps nothing
  and is what a player calls, because no Stop is coming and what it builds is
  what gets saved. `Clear` stops the run before it saves, so leaving a project
  and quitting the app both mean what Stop means. `g_isPlaying` survives only as
  a publication for `Input`'s gate (the decision above), which includes no game
  header and so cannot ask. Consequence: the editor builds a city only during a run and Stop undoes
  it, while a player's city is kept (decided 2026-09-21). An editor edit made during
  a run is the world's only: Stop re-applies the scene Play found
  (`SceneService::OnPlayStop`, through `ApplyScene`), the undo history goes back to
  where Play found it, and a selection outlives Stop when the restored world still
  has that name (decided 2026-09-24).

- What is saved is the AUTHORED scene, never the registry (decided 2026-09-21: the
  registry can have simulated state baked into it). `scene.json` is applied whole
  when its game loads (`ApplyScene`); every later change goes through `SceneService`.
  An authored change — an editor edit (`WriteAuthoredTransform`), or a game's own
  `AddAuthoredEntity`/`ReplaceAuthoredEntity`/`RemoveAuthoredEntity` — is written to
  the ENTITY, which is what is drawn, and to the authored `SceneSpec`, which is what is
  saved. The editor asks the game to save after every edit (`GameHost::SaveActiveGame`
  → `SceneGame::Save` writes scene.json), so a hand edit is on disk and is what the
  next agent reads; a `Save` with no unsaved edit writes nothing, so a reload after
  a rebuild never puts back the scene the old game loaded (decided 2026-10-11). The
  run's own changes (`SpawnEntity`, a `SceneObjectHandle`'s `SpawnObject`/
  `WriteTransform`) are the world's only, and so is an editor edit made during a run
  (the run decision above).
- A scene object is a name and a `"components"` array, Unity-style: a Transform
  always, and a MeshRenderer, SpriteRenderer, TextRenderer, ParticleSystem, Animator, GroundLayer,
  Collider, Rigidbody, Camera, Light and Behaviour only when it has one, at most one of each
  (`SceneSpec.h` optionals; `ApplyScene` emplaces only those). Absent is absent: no
  MeshRenderer is not drawn, no Collider touches nothing, no Rigidbody is never moved
  by the solver (components.md, decided 2026-09-27). Nothing is drawn that is not an
  object's component (scene-objects.md D1, decided 2026-11-07, the user's "sahne'de
  engine'ın tanımadığı herhangi bir obje olamamalı. Unity'deki Object mantığı gibi"),
  a game's UI included (ui-objects.md, game-ui.md D1): what a game derives and draws
  while it runs — a vehicle and its wheels, a robot, a particle system — is an
  object of the run's world (`SceneService::SpawnObject`), listed in the Hierarchy
  as the run's, picked, outlined and inspected, and gone with Stop, never a copy in
  an instance batch the editor cannot see; the engine draws objects of one mesh
  in one instanced call a pass (scene-objects.md M3). What each component does and what a game hangs on
  one — parents, behaviour fields, generated and shared meshes, ground layers,
  heightfields, particles, animators, UI objects — is in
  [ghost-engine-source/SCENE-OBJECTS.md](ghost-engine-source/SCENE-OBJECTS.md).
- BendGUI is the EDITOR's GUI and never a game's (decided 2026-11-08, the
  user's "BendGUI oyunda asla kullanılmasın"; game-ui.md D1, D8): every screen
  of a game — its HUD, menus, counters, map — is objects (the decision above),
  laid out and hit-tested by the game itself with `Input`'s mouse, and drawn
  by the runtime, which carries none of BendGUI, nor does a player. A game
  that wants an immediate-mode shape builds it over its own layer of objects
  (Sands' `src/Ui/`), never over BendGUI.
- The agent server binds loopback only, and only a development export's asks for a
  token ("Verify without hands" has the rest; drive-exports.md M3). The
  shipping Windows editor has it as the development one does, the test
  hooks with it, and no game that ships has either (drive-exports.md D1,
  D5, decided 2026-12-13).
- Every program the editor starts — curl, a project's build, the compiler — goes through `Process`
  (`Infrastructure/Process.h`): an argv vector handed to the OS process API —
  `posix_spawn` on macOS, `CreateProcessW` with the MSVCRT quoting rule on Windows —
  never a shell string the editor built; on Windows a `.bat`/`.cmd`/`.sh`/`.ps1`
  program is refused, because its interpreter would parse the line again.
- A bundle (macOS) or output folder (Windows) whose name contains ` - Dev` is the
  development build and keeps its data in `%LOCALAPPDATA%\Ghost Engine Dev`
  on Windows (a worktree's `Ghost Engine Dev (<name>)`, the user's word of
  2026-12-13; its bundles are in its `archive/releases`, zipped, with their
  `.pdb` beside them, as the shipping editor's) and in
  `ghost-engine-workspace/` on a Mac; every other copy uses
  `~/Library/Application Support/Ghost Engine/` or `%LOCALAPPDATA%\Ghost Engine`, but a
  shipped game's player uses a folder named for its title (E7, E7a), and never the
  workspace, wherever it sits and whatever its name.
- The saved container is a PROJECT (ProjectService, SavedProject). A project
  from before 2026-12-13 may hold `project_log.txt`, the Architect's chat: the
  editor no longer reads or writes it, and an export leaves it out.
- Behaviour is C++ (native-behaviours.md, D1–D7 decided 2026-09-27), and a
  FILE of the project's (every-project-native.md D6, decided 2026-10-11): a struct
  deriving from `ghost::Behaviour` in `src/behaviours/`, registered with
  `GHOST_BEHAVIOUR(Name)` (or `GHOST_BEHAVIOUR_AS(Name, Type)`), compiled into the
  project's module with its game, and named by an object's Behaviour component:
  `{"type": "Behaviour", "name": "Name"}`. There is
  NO sandbox: a behaviour runs with the user's rights inside the editor, can crash or
  hang it. What stands between a shared project and running its code is trust in the
  project's source tree (`ProjectBuilder::SourceTreeHash`), recorded beside the
  project's path in the project list. A behaviour sees only
  `GhostBehaviour.h` — value types copied in and checked on the way out, and the
  engine's functions through a table — so it changes only its own entity, and
  `meshRenderer->color`, `spriteRenderer->color` and `textRenderer->text` and
  `->color` are the render fields it may write, and its `animator`'s clip,
  speed and looping (a clip written crosses to it over `fadeSeconds`,
  `restart` plays it again; skeletal-animation.md D4). It reads keys, the
  pointer on the Game view (`Input::Pointer*`, `Scene::PointerOver`), the Game
  view's camera (`Camera::Transform`) and any object's joint
  (`Scene::JointTransform`). Its entity's components
  beyond the Transform are pointers to those copies, null for one it lacks
  (components.md D4). `OnCollisionEnter`, `OnCollisionStay` and
  `OnCollisionExit` are called as two entities begin touching, go on and part,
  one of them at least with a Rigidbody, copied from the physics world's lists
  and dispatched after the step; a pair is keyed by the world's own body
  numbers, never by entt ids. `Scene::Raycast`, the casts and the overlaps ask
  the physics world, which meets only entities with a Collider, as the shape
  each is, the asking behaviour's own entity left out. The editor's pick is its
  own code and not physics (`ScenePicking::Raycast`, jolt-physics.md D11): it
  selects what is seen where the click lands, a mesh file by its triangles, and
  an object that draws nothing (a marker, a lamp) by the box its scale spans,
  turned as it is, when it stands in front of that; never one whose box the
  camera is inside. Puffs (dust) and invisible walls are clicked through, and
  selected in the Hierarchy or where nothing else is met (2026-12-15: dust
  blown over a whole scene took every click). A turned box is met by carrying the ray into its own frame; one with no
  turn keeps the arithmetic it always had, so picking it cannot change
  (2026-09-26). The editor's outline, and its pick where the triangles are not
  to be had, take an object drawn with a mesh file by the box that mesh is drawn within,
  as its Transform places it (`SceneRenderer::MeshBox`), since a model is built
  at its own size: the cube and the sphere span -1 to 1, so theirs is the
  scale's box as before (scene-objects.md M6).

## Coding rules

@rules.md

`SceneParser.cpp` is the style exemplar. Do not copy the K&R braces in `BendGUI.cpp`
into new code.

## Conventions

- NO WORK ON MASTER (the user's rule, 2026-11-08). `master` is where finished
  work is merged and where releases are taken from, nothing else: a chat never
  edits, commits or builds its work in the main checkout on master. Each piece
  of work gets a branch in a worktree of its own (`git worktree add
  .claude/worktrees/<name> -b <name>`, "Build and run"), is committed there,
  and is merged into master only when it is finished, verified and the user
  says so — then master is pushed. The main checkout stays on master and stays
  clean, but for a merge or a release. The same holds for a game project's own
  repository (Sands: `.claude/worktrees/<name>` inside its folder). The
  `merge-to-master` skill (`.claude/skills/merge-to-master/SKILL.md`) has the steps: the merge,
  the build before the push (skipped when the branch changes nothing a
  build reads: docs, plans, skills), the clean-up; Sands' is its `merge-to-master`. The
  `update-space` skill (`.claude/skills/update-space/SKILL.md`) brings the
  checkout you are in up to its origin, the main checkout's master or a
  worktree's branch alike: what is not committed asked about, a
  fast-forward pull, the submodules moved to what the branch records, and
  the editor built from it at the number it holds (`build-editor`; when a
  `new-version` started it, it stops before that, since its caller builds
  next); Sands' is its own `update-space`, and bend-gui's
  (`bend-gui:update-space`, in the submodule) says how far the project
  you are in is behind bend-gui's `master`, changing nothing.
  The `new-version` skill builds the checkout you are in and counts the
  number, pushes the branch to its own origin, and leaves its editor
  closed.
- A new editor action is a COMMAND first: registered with a name, a description,
  a JSON Schema for its arguments and why it cannot run now
  (`EditorUIProjectScene::RegisterCommands`, `EditorUIProjectSceneCommands.cpp`), its
  button calling the method the command calls, its key a line in
  `EditorUIProjectScene::BindKeys`. A key bound to an unregistered command stops a
  Debug boot. That is what lets the next agent reach it without a screenshot,
  and what puts it in the user's command palette (Cmd+K) with nothing more.
  The `editor-commands` skill (`.claude/skills/editor-commands/SKILL.md`) has
  the steps, the rules for changing one, and how to verify it.
- Commits: `type(scope): imperative summary`, the same in ghost-engine, bend-gui
  and project-sands. Types: feat, fix, refactor, style, test, docs, build, chore.
  Scopes: engine, gui, ai, scene, build, docs. A merge into master is `chore(build):
  merge <branch> (<what it brings>)`. The body says why, and how the change was
  verified. Never repeat a message; amend or squash instead.
- Never commit `anthropic_api_key.txt`, `ghost-engine-source/cache/`, `.idea/`, `.cache/`
  or anything under `ghost-engine-workspace/`.
- `project-cities/` is a separate repository with its own commits and no pointer
  here. A change that spans both — the module contract, a runtime service a game
  calls — lands in the engine first, because the game compiles against it.
- POST_BUILD order in the engine's CMakeLists is load-bearing: `bump-version.sh` renames
  the bundle (`bump-version.cmake` the folder, on Windows), so nothing may copy into it
  afterwards.
- Never edit `ghost-engine-source/src/Plugins/**`, `ghost-engine-source/src/Editor/Plugins/**`
  or `bend-gui/bend-gui-source/src/stb/**`; a
  PreToolUse hook in `.claude/settings.json` blocks it.
- Added, removed or upgraded a library, font or icon set that ships (FetchContent, a
  vendored header, a file under `assets/fonts` or `assets/icons`)? Change its entry in
  `ghost-engine-source/THIRD_PARTY_NOTICES.txt` in the same commit: both bundles
  and every exported game carry that file, and it is their license compliance.
- Changed a fact a doc states (bundle name, path, endpoint body, configure flag)? Fix
  README.md, BUILD.md and this file in the same commit (or the `.claude/guide/`
  file the section moved to).
- This file is read whole by every session, so it keeps what every session
  needs (the user's word, 2026-11-29); a long section of reference goes in
  `.claude/guide/` with a short stub here. A branch cut before 2026-11-29
  that changed "Repo map", "Verify without hands" or "Architecture in ten
  lines" carries that change into the guide file when it is merged.
- Changed the scene contract (SceneSpec.h, SceneParser, SCENE-OBJECTS.md, the
  template under `ghost-engine-source/templates/`,
  `GhostBehaviour.h` and the behaviour dispatch in SceneService)? Update every other
  sync point in the same commit. Changed the shape of anything in `GhostBehaviour.h`?
  Bump `GHOST_BEHAVIOUR_ABI_VERSION` too.
- Changed `IGame`, `GameViewport`, `GameFrame` or a runtime service a game calls?
  Bump `GHOST_MODULE_ABI_VERSION` in the same commit, or an already-built module
  loads against an engine it no longer matches.
- Plans: one shape in ghost-engine, bend-gui and project-sands,
  each under its own `.claude/plans/<name>.md`, for work that takes more than one
  session. Below the title one line, `**Status:** <state> (<date>)<: what is next>`,
  at most two sentences: active, waiting (on the user, a machine), paused, done,
  closed (stopped, the rest dropped) or superseded (by which plan); rewritten,
  never appended to, when work lands. Then `## Goal` (or `## Problem`),
  `## Decisions` (D1 … with who decided and when), `## Milestones` (with file refs
  and how each was verified), `## Acceptance`, and at the bottom `## Log`, what
  happened and when, newest last (the old Status paragraphs went there on
  2026-11-15). A plan named in a commit or the code by its letters (E42,
  M3) keeps them.
- End of session: `git status` clean, or one `wip(scope): ...` commit on the work's
  own branch (never master), and the plan's
  Status says what is half-done. Leave no stray files behind.

## Worktrees

The generic workflow skills are not this repository's: they come from the
shared plugin `project-workflow` (github.com/nurdiloyd/project-workflow,
enabled in `.claude/settings.json`), the same in project-sands —
`project-workflow:check-space`, `project-workflow:check-space-changes`,
`project-workflow:commit-changes`, `project-workflow:continue-if-succeeded`,
`project-workflow:new-worktree` and `project-workflow:remove-worktree`.
They read this section for what is the engine's own.

- **A new worktree** (`project-workflow:new-worktree`): its name is at most
  about 35 characters, since on Windows MSVC keeps to 260 a path under
  `C:\Dev\ghost-engine` (BUILD.md "Windows"). Its `bend-gui/` is empty
  until its first build fetches it (`dev.py build`, `export-debug.sh`); a
  BendGUI change is made in that submodule on a branch from bend-gui's
  `origin/master` ("Repo map"). Building it and its editor are the
  `new-space` skill's (`build-editor`; the first build is a full one); on a
  Mac the loop is `./ghost-engine-source/export-debug.sh` and
  `./ghost-engine-source/run-debug.sh`.
- **Shown apart** (`project-workflow:check-space-changes`,
  `project-workflow:commit-changes`): a changed
  `ghost-engine-source/version.txt` is a build nobody counted, committed
  alone as `chore(build): count the editor, built again on <branch>`; an
  `M bend-gui` is the submodule moved, committed only when asked for.
  `ghost-engine-workspace/`, `ghost-engine-source/cache/` and the API key
  are ignored and never listed.
- **Before a worktree is removed** (`project-workflow:remove-worktree`),
  from the main checkout:
  1. Stop its editors: `python ghost-engine-source/dev.py stop` in the
     worktree, and `dev.py close <name>` for each window `dev.py open`
     made there (on a Mac, quit `GE <n> - Dev (<name>).app`). A running
     editor of it someone else drives (`list_targets`, its endpoint file)
     means asking.
  2. `git -C .claude/worktrees/<name> status --short --ignored
     ghost-engine-workspace`: its projects, saves, screenshots and logs.
     Ask about anything the user made there; copy out what they keep.
  3. `git -C .claude/worktrees/<name>/bend-gui status --short` and
     `git -C .claude/worktrees/<name>/bend-gui log --oneline --branches
     --not --remotes` both show nothing, or a GUI change made there goes
     with the folder: push it or ask.
  4. `--force` on `git worktree remove` is right for
     `ghost-engine-source/cache/` and for the `bend-gui` its build
     fetched, after the steps above.
  5. Its bundle is in its own archive/releases (ghost-engine-workspace/export
     on a Mac) and goes with it; one
     left from before in Desktop/project-engine/exports is deleted after it is removed,
     `GE <n> - Dev (<name>)` (a folder on Windows, a `.app` on a Mac),
     every number of it.

## Docs

[README.md](README.md) · [BUILD.md](ghost-engine-source/BUILD.md) ·
[SCENES.md](ghost-engine-source/SCENES.md) (editor scene flow, click coordinates) ·
[SCENE-OBJECTS.md](ghost-engine-source/SCENE-OBJECTS.md) (what each component does) ·
[engine ARCHITECTURE.md](ghost-engine-source/ARCHITECTURE.md) ·
[BendGUI ARCHITECTURE.md](bend-gui/bend-gui-source/ARCHITECTURE.md) · [rules.md](rules.md) ·
[.claude/plans/](.claude/plans/)
