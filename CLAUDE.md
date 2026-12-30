# Ghost Engine — agent guide

Short on purpose. The long-form truth is in the header comments and the docs
this file points at; "Repo map", "Verify without hands" and "Architecture" are
files in `.claude/guide/`. When a doc gives `file:line`, grep the symbol: line
numbers are snapshots.

The plans are gone (2026-12-22, the user's word). A comment that names one
(`sands-engine.md E82`, `jolt-physics.md D4`) means the file in git:
`git show 29ffe46:.claude/plans/<name>.md`.

## What this is

An AI-powered game editor for macOS and Windows. The user describes a game to an
agent outside the editor — a Claude Code session, through the MCP tools
`.mcp.json` gives it (`ghost-mcp.py`) — and the agent builds it by editing the
project's files and driving the editor by command. The editor carries no AI of
its own. See [README.md](README.md).

- A project is a directory whose manifest names its module: C++ the editor builds
  from the project's `src/` (`ProjectBuilder`) into `game.dll` / `game.dylib`.
  There is no catalog and there are no kinds of project.
- Everything in the viewport is an `IGame`, and `GameHost` runs exactly one. A
  project the editor makes is a `Game : SceneGame` in `src/Game.cpp`; a module
  declares itself with `GHOST_GAME_MODULE` (`Contexts/Game/GameModule.h`). The
  runtime links no game and names none.
- The scene is `scene.json`: objects made of components, each behaviour a C++ file
  under `src/behaviours/`, loaded as EnTT entities.
- [Cities](https://github.com/nurdiloyd/project-cities) and Sands are projects
  like any other, in repositories of their own, opened with Open Project.

## Repo map

**In [.claude/guide/repo-map.md](.claude/guide/repo-map.md).**

## Build and run

Every trap is explained in [ghost-engine-source/BUILD.md](ghost-engine-source/BUILD.md).

On a Mac:

```bash
./ghost-engine-source/export-debug.sh        # configures on first use, then builds
./ghost-engine-source/run-debug.sh          # opens the newest Debug bundle
```

On Windows:

```bash
python ghost-engine-source/dev.py doctor     # checks the toolchain
python ghost-engine-source/dev.py build      # stops this checkout's editor, builds (optimised, with the agent server)
python ghost-engine-source/dev.py run        # opens the newest "GE <n> - Dev" in archive/releases
python ghost-engine-source/dev.py open <name> [--project <dir>]  # another window: its own copy of the build, data and port
python ghost-engine-source/dev.py close <name>  # closes that window
python ghost-engine-source/dev.py build --debug  # for the debugger only (run, open take --debug too)
python ghost-engine-source/dev.py release    # the shipping editor, zipped into archive/releases
```

- PARALLEL WORK: one git worktree per session, each with its own build,
  workspace, data folder (`%LOCALAPPDATA%\Ghost Engine Dev (<name>)` on Windows,
  its workspace on a Mac) and editor ("Worktrees" below). It starts with no
  projects: open them by path. Its first build is a full one.
- ALWAYS AN EDITOR OF YOUR OWN: an editor already open is never driven, whoever's
  it is; the main checkout's is the user's. Use a space of your own (`new-space`)
  or a new window (`dev.py open`, the `new-editor-window` skill). Reads
  (`--state`, `/screenshot`, a command that only reads) may go to any editor. A
  tab an agent opened with `new_tab {"background": true}` is that agent's; every
  other tab stays off limits.
- An editor takes port 9090 when it is free and another when not; its endpoint
  file says which, and `dev.py` and the MCP tools find it there.
- TABS: a window is a group of processes of one data folder. The SHELL owns the
  window, draws the tab strip and Home, and answers Home's commands; each tab
  with a project open is a whole editor process that draws into a texture it
  shares with the shell. A tab on Home is no process. A tab's points and
  `/screenshot` begin under the strip. `open_project` sent to the shell answers
  the tab's pid and port (`followAgentPort`, which the MCP tools follow). A
  project is open in one editor at a time. `GHOST_TABS=off` keeps an editor to a
  window of its own. `tabs-test.py`, `shared-folder-test.py` and
  `.claude/tools/editor-tabs-flash-measure.py` check them.
- A new `.cpp`/`.mm` needs no reconfigure (`file(GLOB ... CONFIGURE_DEPENDS)`). A
  file that is one platform's half is listed per platform in the engine's
  CMakeLists.
- On a Mac, `tapi error ... arm64e.x1` means the wrong SDK: `export-debug.sh
  --reconfigure`. LaunchServices `-600` means the old instance is still dying:
  retry.

## Verify without hands

**In [.claude/guide/verify-without-hands.md](.claude/guide/verify-without-hands.md).**
Read it before driving an editor. Its rules: EVERY request names its agent
(`X-Ghost-Agent`); COMMANDS FIRST, clicks only for what has none; read the log by
command (`read_log`); the input tools take the agent lock, so `release` when done;
always pass `curl --max-time`; author a test `scene.json` only while its project
is closed.

## Architecture

**In [.claude/guide/architecture.md](.claude/guide/architecture.md).**
Read it before changing a service, the frame or how a project is stored.

## Threading contract (hard rules)

Long-form comments: SceneSpec.h, SceneService.h, SceneRenderer.h, Input.h,
AgentServer.h, PhysicsWorld.h, AudioService.h, VoiceService.h, PathTracer.h.

- MAIN THREAD ONLY: the EnTT registry, behaviour modules and their instances,
  every OpenGL call, every Metal object of the path tracer, every call into a
  `PhysicsWorld` and every `AudioService` call.
- The exceptions to it: `GLProgram`'s warm-up and compile-ahead threads, on
  hidden contexts of their own; the tracer's kernels and upscalers, made on
  Metal's own queues and published through an atomic or under a mutex. A Metal command buffer's
  completion handler sets only atomics in a block it holds by `shared_ptr`, never
  `this`.
- Workers (`MeshReader`, `TextureDecoder`, `AtmosphereBuilder`, `FrameCapture`,
  `ProjectBuilder`) touch only what they are handed, give results back under
  their mutex, and never call GL.
- The audio thread runs `AudioStream::Read` (a friend's voice is decoded there):
  nothing in one waits, allocates or logs.
- A worker never logs: it queues lines its `Update` logs on the main thread. Every
  thread is joinable and joined in its owner's `Shutdown`. Never `detach()`.
- Jolt's contact callbacks run on Jolt's threads with every body locked: they read
  the two bodies and push an event under a mutex, nothing else. Jolt's headers are
  named in `PhysicsWorld.cpp` alone.
- Bodies are made, moved and read only by `SceneBodies::SyncIn` and `SyncOut`; the
  components stay what everything writes and reads.
- A game that loads over frames (`IGame::ContinueLoading`) has its own threads do
  the work; the main thread asks each frame and never waits.
- The agent server's threads touch no registry: a route queues its request, and the
  main thread answers it at the start of a frame. SceneSpec.h never includes entt.
- Never cache `entt::entity` across `ApplyScene`; entities are re-created. Nothing
  holds a behaviour instance across `ApplyScene` or past its game.
- `ProjectService` fields are guarded by `projectMutex`; read them under the lock.

## Decisions we will not re-litigate

- What is saved is the AUTHORED scene, never the registry. An authored change goes
  through `SceneService`, which writes the entity and the `SceneSpec`; the editor
  saves after every edit, and a `Save` with no unsaved edit writes nothing. What a
  run changes is the world's only, an editor edit made during it included, and Stop
  re-applies the scene Play found.
- Nothing is drawn that is not an object's component. An object is a name and a
  `"components"` array, at most one of each; absent is absent. What a game makes
  while it runs is an object of the run's world (`SceneService::SpawnObject`), its
  UI included ([SCENE-OBJECTS.md](ghost-engine-source/SCENE-OBJECTS.md)).
- BendGUI is the EDITOR's GUI and never a game's: neither the runtime nor a player
  carries any of it.

## Coding rules

@rules.md

`SceneParser.cpp` is the style exemplar. Do not copy the K&R braces in `BendGUI.cpp`
into new code.

## Conventions

- NO WORK ON MASTER. Each piece of work gets a branch in a worktree of its own and
  is merged only when it is finished, verified and the user says so
  (`merge-to-master`, or `project-workflow:merge-all` for several repositories);
  then master is pushed. The main checkout stays on master and clean. The same
  holds for a game project's own repository.
- A new editor action is a COMMAND first: registered in
  `EditorUIProjectSceneCommands.cpp`, its button calling the method the command
  calls, its key a line in `BindKeys` (the `editor-commands` skill).
- Every program the editor starts goes through `Process`
  (`Infrastructure/Process.h`): an argv vector, never a shell string.
- Commits: `type(scope): imperative summary`. Types: feat, fix, refactor, style,
  test, docs, build, chore. Scopes: engine, gui, ai, scene, build, docs. A merge
  into master is `chore(build): merge <branch> (<what it brings>)`. The body says
  why, and how the change was verified. Never repeat a message; amend or squash.
- Never commit `anthropic_api_key.txt`, `ghost-engine-source/cache/`, `.idea/`,
  `.cache/` or anything under `ghost-engine-workspace/`.
- A change that spans the engine and a game lands in the engine first, because the
  game compiles against it.
- POST_BUILD order in the engine's CMakeLists is load-bearing: `bump-version` renames
  the bundle, so nothing may copy into it afterwards.
- Never edit `ghost-engine-source/src/Plugins/**`,
  `ghost-engine-source/src/Editor/Plugins/**` or
  `bend-gui/bend-gui-source/src/stb/**`; a PreToolUse hook blocks it.
- Added, removed or upgraded a library, font or icon set that ships? Change its entry
  in `ghost-engine-source/THIRD_PARTY_NOTICES.txt` in the same commit: it is the
  license compliance of both bundles and every exported game.
- Changed a fact a doc states? Fix the doc in the same commit.
- Changed the scene contract (SceneSpec.h, SceneParser, SCENE-OBJECTS.md, the
  template under `ghost-engine-source/templates/`, `GhostBehaviour.h` and the
  behaviour dispatch in SceneService)? Update every other sync point in the same
  commit. Changed the shape of anything in `GhostBehaviour.h`? Bump
  `GHOST_BEHAVIOUR_ABI_VERSION` too.
- Added a part to the ground's shader? List the uniform that turns it off in
  `GroundProgram.cpp`'s `kSwitches`, or every ground without it pays for it.
- Changed `IGame`, `GameViewport`, `GameFrame` or a runtime service a game calls? Bump
  `GHOST_MODULE_ABI_VERSION` in the same commit.
- End of session: `git status` clean, or one `wip(scope): ...` commit on the work's own
  branch (never master) whose body says what is half-done. Leave no stray files.

## Worktrees

The generic workflow skills come from the shared plugin `project-workflow`
(enabled in `.claude/settings.json`); they read this section for what is the
engine's own.

- **A new worktree** (`project-workflow:new-worktree`): `git worktree add
  --no-track .claude/worktrees/<name> -b <name> origin/master` from the main
  checkout. The name is at most about 35 characters, since MSVC keeps to 260 a path
  (BUILD.md "Windows"). Its `bend-gui/` is empty until its first build fetches it; a
  BendGUI change is made there on a branch from bend-gui's `origin/master`. Building
  it and its editor are the `new-space` skill's.
- **Shown apart** (`project-workflow:check-space-changes`,
  `project-workflow:commit-changes`): a changed `ghost-engine-source/version.txt` is a
  build nobody counted, committed alone as `chore(build): count the editor, built
  again on <branch>`; an `M bend-gui` is the submodule moved, committed only when
  asked for.
- **Before a worktree is removed** (`project-workflow:remove-worktree`), from the main
  checkout:
  1. Stop its editors: `python ghost-engine-source/dev.py stop` in the worktree, and
     `dev.py close <name>` for each window `dev.py open` made there (on a Mac, quit its
     `.app`). One someone else drives means asking.
  2. `git -C .claude/worktrees/<name> status --short --ignored ghost-engine-workspace`,
     and on Windows its data folder in `%LOCALAPPDATA%`: ask about anything the user
     made there, and copy out what they keep.
  3. `git -C .claude/worktrees/<name>/bend-gui status --short` and `git -C
     .claude/worktrees/<name>/bend-gui log --oneline --branches --not --remotes` both
     show nothing, or a GUI change made there goes with the folder: push it or ask.
  4. `--force` on `git worktree remove` is right for `ghost-engine-source/cache/` and
     the fetched `bend-gui`, after the steps above.

## Docs

[README.md](README.md) · [BUILD.md](ghost-engine-source/BUILD.md) ·
[SCENES.md](ghost-engine-source/SCENES.md) (editor scene flow, click coordinates) ·
[SCENE-OBJECTS.md](ghost-engine-source/SCENE-OBJECTS.md) (what each component does) ·
[engine ARCHITECTURE.md](ghost-engine-source/ARCHITECTURE.md) ·
[BendGUI ARCHITECTURE.md](bend-gui/bend-gui-source/ARCHITECTURE.md) · [rules.md](rules.md)
