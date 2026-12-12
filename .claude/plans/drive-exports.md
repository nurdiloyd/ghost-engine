# Drive an exported game: find it, start it, reach it in Release

**Status:** done (2026-10-31).

## Problem

The agent server is part of the runtime, so a player answers the same routes
the editor does (`AgentServer.h`, the header comment): `/screenshot`, `/input`
(mouse, key, char, scroll, look), `/command`, `/state`, `/objects` and
`/release`. It also offers every runtime command, including `pause`,
`step_frames`, `read_log`, `set_display`, `capture_frames`, `measure_render`
and the game's own `game_*`. A Debug editor's macOS export carries
`ghost-engine-runtime-optimized`, which keeps the Debug defines
(`ghost-engine-source/CMakeLists.txt:115`, `:154`). So a Debug export can be
driven today, but only by an agent that already knows where it is and that has
closed the editor first. What is missing:

1. **The server exists only in Debug builds.** `GHOST_AGENT_SERVER` is set for
   `$<CONFIG:Debug>` alone. A Release editor's export has no server, and
   neither does a Windows export made from a Mac, because that player is
   cross-built Release (`CMakeLists.txt`, `ExternalProject_Add(ghost-windows-player`).
   The binary that ships is the one binary no agent can test.
2. **The port collides.** A player reads `agent-port` from its own data folder
   (`Constants::AgentPortFile`, `Constants.h:224`), which normally has none, so
   it takes 9090. That is the main checkout's editor's port, so one of them
   logs `Could not listen on` and runs without a server
   (`AgentServer.cpp:541`). Two copies of one game collide the same way.
3. **Nothing finds a player.** `ghost-mcp.py` reads the checkout's
   `debug-data/agent-port` or `GHOST_AGENT_PORT` (`agent_port`, `:91`). It
   cannot tell an editor from a player, cannot list what is running, and its
   instructions and "nothing answers" text (`no_editor_text`) talk only about
   editors.
4. **Nothing starts a player for an agent.** The agent runs `open` on the
   `.app` and guesses the port. Nobody sees the player's exit code or crash.
5. **A test writes into the real game's data.** A player keeps its saves, log
   and `display.json` in `~/Library/Application Support/<title>/`
   (`Constants::UseGameDataFolder`, `PlayerSavesDir`), so a test run plays on
   the user's own saves. The player also calls `StartRun` before the first
   frame (`PlayerMain.cpp:423`), so an agent cannot hold the run from frame 0,
   and two runs never give the same numbers.
6. **The user cannot see or stop it.** The player draws no overlay
   (`PlayerMain.cpp:259`: "A player draws no overlay"). It does not refuse the
   user's own keys while an agent drives, which the editor does
   (`EditorUI.cpp`, `IsDriving`). Its server has no authentication and answers
   CORS `*`. That is acceptable for a Debug editor on a developer's machine. It
   is not acceptable for a binary that ships.

## Goal

From a Claude Code session, with the MCP tools alone, an agent can:

- export a project as a development build, on either platform, from either
  editor flavour;
- start that export in an isolated data folder, optionally held at frame 0,
  next to a running editor;
- see the export, together with every other editor and player on the machine,
  and attach to it;
- play it with the same tools it uses on the editor;
- stop it and read how it ended.

A shipping export carries no server code at all.

Not a goal: driving a game on another machine through the engine itself (see
"Later"), OS-level input (CGEvent or SendInput: they need Accessibility rights
and take the user's focus, and the injected input is what the game reads
anyway), and the Architect driving an export (a plan of its own once
`run_export` exists).

## Decisions

- **D1: how a Release export gets a server. DECIDED (b).**
  (a) One runtime, server compiled into every flavour, started only when the
  export says it is a development build. What an agent tests would be
  byte-for-byte the shipped runtime, which would carry the code with no way to
  start it.
  (b) The shipping runtime stays free of server code. The editor carries a
  second player runtime for development exports (-O2, server on), as the Debug
  build already does with `ghost-engine-runtime-optimized`, and a second
  Windows cross-built runtime. This costs one more runtime in the editor's
  bundle (the optimised macOS runtime is 6.1 MB at build 892) and a second
  compile of the runtime in a Release build. What an agent tests differs from
  what ships by that runtime alone: the same player executable, the same
  module, the same data.
  The user chose (b) over the recommended (a): a shipped game contains no
  server code at all.
- **D2: how the MCP server picks its target. DECIDED (a).**
  (a) One attached target per MCP session. `attach` switches it and the tool
  list is rebuilt from that target's `/commands`.
  (b) Every tool takes an optional `target`.
  The tools stay as they are, and `tools/list_changed` already exists for
  exactly this.
- **D3: where the token is required. DECIDED (a).**
  (a) Only on a development export's server.
  (b) Everywhere, the editor included.
  The editor's scripts, `command-debug.sh`, `screenshot-debug.sh` and `dev.py`,
  stay as they are. (b) is in "Later".
- **D4: a player's default port. DECIDED (a).**
  (a) 0, so the OS picks a free port, and the endpoint file says which.
  (b) 9090 when it is free, as today.
  With (b), a player opened before the editor takes the editor's port, and the
  editor runs without a server. `GHOST_AGENT_PORT` still pins a port for a
  script that wants one.
- **D5: the shipping editor's server. DECIDED 2026-12-13, by the user.**
  The shipping Windows editor ("Ghost Engine <n>", `dev.py release`) has the
  agent server exactly as the development one does ("direkt dev'deki ile
  aynı olsun"), against the recommendation of a server off by default,
  turned on in Home's settings and always behind a token: no token, any
  origin (CORS `*`), port 9090 when free. Widened the same day, at the
  user's word ("prod'da da bunlar olsun"): the test hooks too
  (`GHOST_DEBUG_HOOKS`: `X-Ghost-As-User`, `set_window_visible`,
  `physics_selftest`, `set_path_tracing_debug`, `GHOST_KEPT_MODULES`), so
  the export's default asks `GHOST_DEVELOPMENT_EDITOR`, the editor's own
  marker. D1 holds: no game that ships carries server
  code, so the shipping editor, like the optimised development one, carries
  the Windows player its exports ship, built apart with
  `GHOST_SHIPPING_AGENT_SERVER=OFF`, and its exports are shipping ones by
  default (`EditorUIExportScene::IsDevelopmentDefault`). So are a Windows
  development editor's since, the user's word again ("ikisi de aynı olsun",
  the shipping default chosen over the development one): every editor that
  carries the server-free Windows player exports a shipping game unless
  `development` is asked for; a Mac's Debug editor, whose own player has
  the server, still makes development exports alone. `dev.py release`
  refuses a build whose editor runtime lacks the server or the hooks, or
  whose carried player has either. The Mac's Release editor is unchanged until its release
  path works again (auto-update.md).

## Design

### Endpoints (M1)

Every application whose server listens writes one file, after the bind
succeeds and before it logs `Listening`:
`Constants::AgentEndpointsDir()/<pid>.json`. That directory is a per-user
folder shared by every checkout and every game:
`~/Library/Application Support/Ghost Engine/agents/` on macOS and
`%LOCALAPPDATA%\Ghost Engine\agents\` on Windows, whatever the app's own data
folder is. The file is written atomically through `SaveFiles`, mode 0600, and
holds:

```json
{"kind": "editor" | "player", "name": "<title>" | "Ghost Engine",
 "projectId": "..." | "", "pid": 1234, "port": 51234,
 "dataDirectory": "<the app's UserDataDir>", "startedAt": "2026-10-31T12:00:00Z"}
```

As built (M1): no `build` field (the runtime knows no build number), and no
`development` field, since under D1 (b) only a development runtime has a server
at all. `token` joins in M3. The MCP server tells this checkout's editor by its
`dataDirectory`, the checkout's `ghost-engine-workspace/debug-data`. A player
says what it is with `AgentServer::UseIdentity("player", title, id)` before
its contexts are made; everything else is an editor.

`AgentServer::Shutdown` removes it. A file whose pid is gone is stale, and
whoever reads it next removes it. `/state` gains the same identity as an
`agentServer.identity` section (kind, name, projectId, pid, endpointFile), so
an agent with only a port can ask what it is talking to.

Port selection: `GHOST_AGENT_PORT` first, then the workspace's `agent-port`
file (only the editor has one), then the default. The default is 9090 for the
editor and 0 for a player (D4).

### Launch options for a player (M2)

These are environment variables, not argv. `main()` takes none, `Process`
already sets environment variables (`Command::environmentOverrides`), and the
engine already reads `GHOST_RAY_TRACING` and `GHOST_ARCHITECT_URL` this way.

- `GHOST_DATA_DIR`: the player's data folder (saves, log, `display.json`) in
  place of `~/Library/Application Support/<title>/`.
  `Constants::ResolveUserDataDirectory` honours it before
  `UseGameDataFolder`.
- `GHOST_START_PAUSED=1`: `PlayerMain` calls `GameHost::Pause` before
  `StartRun`. A run started while paused is held from frame 0, the same rule as
  the editor's `pause` before `play`.
- `GHOST_AGENT_PORT`: as above.

The player also handles SIGTERM, and `CTRL_CLOSE_EVENT` on Windows, the way
its window's close button is handled: through `WindowService::RequestQuit`, so
`Clear` saves and the endpoint file goes. It registers a `quit` command of its
own, for an agent attached to it. The editor never registers one.

### `run_export` and `stop_export` (M2)

These are editor commands (command first, `editor-commands` skill). They live
in a new editor service, `ExportRunner`
(`src/Editor/Contexts/Editor/Builder/`, beside `ProjectBuilder`), registered
in `ApplicationContextController`.

- `run_export {"paused": false, "freshData": true}` starts the open project's
  last development export for this machine,
  `<project>/export/<title> - Dev.app` (M3's name; until M3 lands, a
  Debug editor's `<title>.app`, whose runtime has the server). Before
  starting it, it refuses:
  - when there is none (the answer names `export_project {"development": true}`);
    a shipping export is never run, since it has no server to answer;
  - when a run is already going.

  It runs the player's executable through `Process::Run` on a joinable worker,
  never detached. The environment is `GHOST_DATA_DIR=debug-data/export-runs/<project id>/`
  (emptied first unless `freshData` is false), plus `GHOST_START_PAUSED`.
  It answers once the player's endpoint file appears with its pid:
  `{pid, port, dataDirectory, logFile}`. It answers ok false, with the player's
  last lines, if the player exits first. The worker keeps the player's last 200
  lines and its exit code, and never logs them itself (threading contract).
- `stop_export` makes the worker's callback return false, so `Process` sends
  SIGTERM, which the player now handles as Quit. It waits for the exit and
  answers `{exitCode, lastLines, savesWritten}`.
- `get_state` gains `exportRun`: `{running, pid, port, exitCode}`.
- `ExportRunner::Shutdown` stops a run that is still going and joins its
  worker. `export_project` already refuses while the previous export is open
  ("Close the running game first"), and its answer will name `stop_export`.

### MCP targets (M1, D2)

`ghost-mcp.py`:

- `list_targets` reads the endpoints directory, drops stale files, and lists
  each target as `{kind, name, pid, port, development}`. It marks the attached
  one.
- `attach {"target": "<name>" | <pid> | <port> | "editor"}` sets the session's
  target. The tool list is rebuilt from that target's `/commands`, the client
  gets `notifications/tools/list_changed`, and the answer says what it is now
  talking to.
- The default target is this checkout's editor, chosen as today: the
  workspace's `agent-port`, or `GHOST_AGENT_PORT`. Nothing changes for a
  session that never calls `attach`.
- When the target has a token, every request sends `X-Ghost-Token`.
- When the attached target goes away, a call says so with its kind and name
  and points at `list_targets`. It does not fall back to the editor on its
  own.
- The instructions and the "nothing answers" text say what a player is: no
  Play button, the run is already going, and the Game view is the whole
  window.

### Development exports and the token (M3, D1, D3)

**Two player runtimes.** The player executable links the runtime by its
install name (`@rpath` on macOS, `ghost-engine-runtime.dll` on Windows), and
the module links the runtime's exports through dyld or the import library.
So a development export is the same `GhostPlayer` with a different runtime
file under the same name, swapped in when the export copies the player.
Today's `optimized-runtime` copy step (`CMakeLists.txt`, `GHOST_PLAYER_RUNTIME`)
already works this way.

- **CMake.** `ghost_configure_runtime` keeps `GHOST_AGENT_SERVER` for the
  editor's own Debug runtime. It gains a second target,
  `ghost-engine-runtime-development`, built in every macOS build: -O2, with
  `GHOST_AGENT_SERVER` and `GHOST_AGENT_TOKEN` set explicitly, whatever the
  configuration.
  - In a Debug build it replaces `ghost-engine-runtime-optimized` (same flags,
    plus the token), so a Debug build compiles nothing more than it does today.
  - In a Release build it is the second compile of the runtime, and the
    editor's own `ghost-engine-runtime` stays the shipping one, with no server
    code.
  - The Windows cross-build (`ghost-windows-player`) builds both DLLs in its one
    Release tree, so both carry the same `GhostModuleToolchain` stamp (`/MD`,
    iterator debug level 0) and load the same module.
  - The bundle carries them as `Resources/player-runtimes/{shipping,development}/`
    and `Resources/windows-x64/runtimes/{shipping,development}/`.
- **Which a Debug editor ships.** A Debug editor carries the development
  runtime alone, so all its exports are development ones, as they are today.
  A shipping export is made by a Release editor; a Debug editor's
  `export_project {"development": false}` answers ok false and says so.
- **`export_project` takes `development`.** It defaults to true in a Debug
  editor and false in a Release one. The export copies the matching runtime
  into the player before signing, and the answer names which one it carried.
  The export screen gets the switch in a Release editor. A development export
  is named `<title> - Dev.app` (`<title> - Dev\` on Windows; it was `<title> (Development)` until 2026-11-01),
  so the two never overwrite each other and nobody ships the wrong one.
- **Debug-only hooks.** `X-Ghost-As-User` and `set_path_tracing_debug` stay
  Debug-only. They move from `GHOST_AGENT_SERVER` to a `GHOST_DEBUG_HOOKS`
  define that the Release development runtime does not set.
- **Token.** Wherever `GHOST_AGENT_TOKEN` is set, which means a development
  export's runtime and never the editor's: 32 random bytes, hex, made at Bind
  and written to the endpoint file. Every route requires it in
  `X-Ghost-Token` and answers 401 otherwise. Such a server sends no
  `Access-Control-Allow-Origin`. No browser client exists, and a page must not
  reach a game on the player's machine.
- **The Windows editor (`dev.py`).** Its Debug exports carry its Debug runtime
  and server, as today. A Release Windows editor gets the same two-runtime
  scheme when one is built; that is not this plan's.

### The user sees and keeps the window (M4)

- The player refuses the user's own keys, wheel and clicks while
  `AgentServer::IsDriving`, as `EditorUI` does, so what the agent sees is what
  it did.
- The glow and the agent's cursor move from `EditorUI`
  (`DrawActivityGlow`, `DrawAgentCursor`) into the runtime, so a player draws
  them too. `/screenshot?overlay=1` then shows something different from the
  plain frame in a player as well.
- Escape is not taken from the game. The user takes the window back by closing
  it, or when the lock lapses.

## Milestones

### M1: Endpoints and targets

`AgentServer.cpp` and `.h` (endpoint file, identity in `/state`, port order);
`Constants.h` (`AgentEndpointsDir`); `ghost-mcp.py` (`list_targets`, `attach`,
instructions).

- **Landed** (build 894), verified with Rotation physics rather than Sands (a
  small project, same path): the editor on 9090, its fresh Debug export opened
  beside it with `open -n` listened on 62093 and wrote
  `{kind: player, name: "Rotation physics", projectId: rotation-physics}`. Over
  ghost-mcp.py's stdio, `attach "rotation PHYSICS"` sent `tools/list_changed`
  and listed 28 tools (no `open_project`, with `step_frames`) against the
  editor's 90; `get_state` named the player, `list_objects` gave 11 objects,
  `screenshot` an image, `press_keys Space` "The game heard it", `release`
  released; `attach editor` listed the 90 again; an unknown name was refused
  with the running list. Quitting the player removed its file; after `kill -9`
  its file stayed until the next `list_targets`, which removed it.
- Verify: with the main checkout's editor on 9090, open a Debug export of
  Sands by hand. It listens on another port and its file is in `agents/`.
  `list_targets` shows both. `attach Sands`, then `game_state`, `screenshot`
  and `press_keys` reach the player. `attach editor` comes back. Quitting the
  player removes its file. `kill -9` on a player leaves a file that the next
  `list_targets` removes.

### M2: Start, hold, stop

`PlayerMain.cpp` (`GHOST_DATA_DIR`, `GHOST_START_PAUSED`, SIGTERM, the `quit`
command); `Constants.h`; `ExportRunner` and its commands;
`EditorUIProjectSceneCommands.cpp` (the `export_project` answer).

- Verify: `run_export {"paused": true}`, `attach`, `step_frames 60`, and
  `list_objects` twice from fresh data give the same positions to the last
  digit and the same `game.simulatedSeconds`. `stop_export` answers exit code
  0. The saves are in `debug-data/export-runs/<id>/`, and
  `~/Library/Application Support/Sands/` is not touched (compare mtimes
  before and after).

- **Landed** (build 900), with what building it found:
  - `Process::Command::onStarted` hands the runner the child's pid at once,
    so it can always be asked to end. Stopping through `RunStreaming`'s
    callback would have made Process count the exit as its own stop (-1),
    and only on the player's next line.
  - Windows' `CTRL_CLOSE_EVENT` was not added: a program with a window gets
    none. On Windows the ask is the player's `quit` command through curl,
    and the job object ends the player with the editor. Not run on Windows.
  - The editor dies on SIGTERM (run-debug.sh's pkill) without shutting down,
    which left a run's player orphaned and the editor's endpoint file
    behind. `main.cpp`'s handler now asks the player to quit and removes
    the file (async-signal-safe calls only), then dies as before.
  - With its editor gone, a player writing to the dead pipe died of SIGPIPE.
    Once that was ignored, its log stopped because `TeeBuffer::sync` failed
    on the console half. The player now ignores SIGPIPE from its first line,
    and the tee's file decides `sync` as it already decided `overflow`.
  - Verified with Rotation physics through ghost-mcp.py:
    - `run_export {"paused": true}`, `attach <pid>`, `step_frames 60` and
      `list_objects`, twice from fresh data: the same file byte for byte
      (simulatedSeconds 1.0000000521540642), and the same as on build 897.
    - `stop_export` answered exit 0, not forced.
    - `~/Library/Application Support/Rotation physics/` was untouched (its
      file mtimes compared before and after).
    - Restarting the editor with run-debug.sh mid-run ended the player, its
      log through `Shutting down logging pipeline`.
    - The player's `quit` answered and the player closed.
    - Not exercised: the 15 s forced end, and Windows.

### M3: A development runtime beside the shipping one, with a token

`CMakeLists.txt` (`ghost-engine-runtime-development`, the Windows cross-build's
second DLL, the bundle layout); `AgentServer.cpp` (token, CORS,
`GHOST_DEBUG_HOOKS`); `EditorUIExportScene.cpp` (which runtime is copied, the
name, the switch); `export_project`'s argument; BUILD.md "Build files".

- Verify, in a Release editor:
  - The shipping export holds no server code: `strings` on its runtime finds
    no `Ghost Agent Protocol`, and running it, `lsof -nP -iTCP -sTCP:LISTEN -p
    <pid>` lists nothing and no endpoint file appears.
  - The development export listens, a request without a token gets 401, and
    the MCP drives it through `attach`.
  - Both exports share the same `game.dylib` (`shasum`) and the same player
    executable. Only the runtime file differs.
  - `codesign --verify --deep --strict` passes on both.
- Verify on the Windows PC: a development Windows export made on the Mac
  answers `python dev.py command get_state` once given its port and token from
  the endpoint file, and the shipping one does not listen.
- Verify in a Debug editor: build time is unchanged against the build before
  M3, its export behaves as before plus the token, and
  `export_project {"development": false}` answers ok false.

- **Landed** (builds 902 and 903), with what building it changed:
  - Layout, simpler than the plan's: a Debug Mac editor's `GhostPlayer.app`
    carries the development runtime and so makes development exports only.
    A Release editor's player carries the shipping runtime, and the
    development one sits beside it in `Resources/development-runtime/`. The
    Windows one sits in `Resources/windows-x64/development-runtime/`.
  - No `development.json`: under D1 (b) the runtime file is the switch.
  - The endpoint file has no `development` field (only a development
    runtime has a server).
  - `/state`'s identity says `tokenRequired`.
  - The Export popup makes the editor's default kind. A Release editor makes
    a development export through `export_project {"development": true}` only:
    the popup's switch is left for later.
  - A Windows editor (dev.py) still exports with its own runtime: Debug with
    the server and no token, Release with none. A development export is
    refused in a Release Windows editor.
  - Verified in Debug (902) with Rotation physics:
    - `export_project {"development": false}` is refused with the reason.
    - The default export wrote `Rotation physics (Development).app`
      (signature verified).
    - A Windows development export wrote `Rotation physics
      (Development)-Windows/` and its zip, with the token in its DLL. The
      Windows shipping export's DLL has no `Ghost Agent Protocol`.
    - A request to the running export without a token, or with a wrong one,
      got 401 and the hint. With the token it got 200, with no
      Access-Control-Allow-Origin. The editor still answers without a token,
      with CORS.
    - The endpoint file is mode 0600.
    - Two held MCP runs (attach reads the token) gave identical files, the
      same as M2's.
  - Verified in Release (903, export.sh, universal), by the files:
    - Both shipping runtimes, the editor's own and the player's, and the
      Windows player's DLL hold no `Ghost Agent Protocol`, `X-Ghost-Token` or
      `X-Ghost-As-User`.
    - Both development runtimes hold the server and the token, but not the
      Debug test hook.
    - The bundle verifies.
  - Not driven: an export made by a Release editor, which has no agent
    server. Its runtime swap is the same `copy_file` the Windows development
    export ran. Nothing ran on Windows.

### M4: The user sees it

`PlayerMain.cpp`; the overlay moved from `EditorUI.cpp` into the runtime.

- Verify: `screenshot?overlay=1` of a driven player differs from the plain
  frame at the window's edge and agrees with it inside, measured with
  `pixels-debug.py diff`. A real key pressed while an agent drives does not
  reach the game (`read_log` shows no `game_*` reaction).

- **Landed** (build 904):
  - The glow and the agent's pointer are the runtime's `AgentOverlay`
    (`Advance` once a frame, `DrawGlow`, `DrawCursor`), which `EditorUI`
    draws around its status dot as before.
  - The player draws them after its plain screenshot is served, and in a
    frame interpolation's frame between (with no second `Advance`). It
    carries the two cursor icons it was missing on macOS.
  - The player's keys, characters and wheel are refused while
    `AgentServer::IsDriving`, a key's release excepted.
  - Its pointer is the agent's only while it holds the lock and parked off
    the window while it drives by commands. It used to follow
    `remoteInputActive`, which one agent click set for good, the bug the
    editor fixed earlier.
  - Verified with Rotation physics:
    - In the editor, the plain frame is unchanged under the agent's pointer
      and at the edge. The overlay frame has the teal dot at (400,300) points
      and the glow at the edge.
    - In a development export's player, with the agent holding the lock:
      - the overlay frame against the plain one differs at the edge (glow,
        level 38 to 76) and at the pointer (teal), and is identical inside
        (`pixels-debug.py diff --crop`, 0 pixels);
      - after `release` and the driving window, the overlay frame equals the
        plain one at those points.
  - Not exercised: a real key refused in the player. `X-Ghost-As-User` has no
    handler there, and nothing reports keys held, so the gate stands on the
    code, which mirrors `EditorUI::HandleUserKey`.

## Acceptance

A Claude Code session with the main checkout's editor open does all of the
following with MCP tools alone, and the numbers match between two runs:

- `export_project {"development": true}` on Sands;
- `run_export {"paused": true}`, then `list_targets`, then `attach`;
- `step_frames`, `list_objects`, `press_keys`, `screenshot`;
- `attach editor`, then `stop_export`.

A Release editor's shipping export carries no server code and opens no
socket.

## Sync points

- Docs: CLAUDE.md "Verify without hands" ("on 9090 when nothing else holds
  it", "close the editor to drive an export") and the export paragraph;
  BUILD.md "Build files" (which runtimes carry the server); README.md where it
  names the agent server; the `ghost-mcp.py` docstring and instructions.
- New commands go through the `editor-commands` skill.
- If a header a module compiles changes shape (`Constants.h`), bump
  `GHOST_MODULE_ABI_VERSION`.

## Later

- Reaching a player on another machine: an SSH tunnel to its loopback port,
  plus `attach {"address": "127.0.0.1:<local port>", "token": ...}`.
- The Architect driving an export through `run_export` and `attach`.
- A token on the editor's own server (D3 b).

## Log

### Status until 2026-11-15

> **Status: DONE.** Written 2026-10-31 at the user's request
> ("ai agent'lar, export edilmiş oyunu da drive edebilmeli", then "Planı
> yaz"), after a review of how an agent reaches a player today. Decided by the
> user the same day: D1 (b), a separate development runtime, overriding the
> recommended (a); D2 (a), D3 (a) and D4 (a) as recommended. **M1 DONE**
> 2026-10-31 (build 894): endpoint files, a player's system-picked port,
> `list_targets` and `attach`. **M2 DONE** 2026-10-31 (build 900):
> `run_export`/`stop_export`, `GHOST_DATA_DIR`, `GHOST_START_PAUSED`, a
> player's SIGTERM as Quit and its `quit` command. **M3 DONE** 2026-10-31
> (builds 902 Debug, 903 Release): a development runtime beside the shipping
> one, `export_project {"development"}`, the token. **M4 DONE** 2026-10-31
> (build 904): the overlay and the input gate in a player. The plan is built
> whole; what was not exercised (Windows, a Release editor's own export, the
> forced end, a real key refused) is listed under each milestone. File:line references are
> snapshots of master at 75182b15. Grep the symbol.

### 2026-12-13, the shipping editor's server

D5: the shipping Windows editor built with the agent server and the
carried server-free player, at the user's word. Verified by `dev.py release`'s
own check of the two runtimes and by driving the staged editor on its port.
