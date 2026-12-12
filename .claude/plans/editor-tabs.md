# Editor tabs: several projects in one window, a process each

**Status:** superseded in part (2026-11-24): M0 to M6 stand but for M3's handover and M4's strip in every tab, which `editor-tabs-shell.md` replaces at the user's word (no cloak; one window owned by a shell, as a browser's). What is next is that plan's; M7, the Mac, is its M8.

## Goal

Open several projects at once in one editor window, as tabs, and develop them
in parallel: while the user works in the tab in front, an agent (the tab's own
Architect, or a Claude Code session through the agent server) goes on working
in a tab behind it with every tool it has today: build, play, step, look.

A tab that crashes or hangs takes nothing else with it.

Not a goal:

- Several games in one process. Behaviours run unsandboxed in the editor
  (CLAUDE.md, "Behaviour is C++"), `GameHost` runs exactly one `IGame`, and
  the runtime's static state (Input, the run, audio, time) is one copy a
  process. Weighed and set aside on 2026-11-23 (Log).
- An agent server in a Release editor. Today it is Debug only
  (`GHOST_AGENT_SERVER`), so in a Release editor the agent behind a tab is
  that tab's Architect. Tabs do not change this.
- Several windows, each with tabs, and dragging a tab out into a window of
  its own (Later).

## What stands in the way today

Read from the code on 2026-11-23; symbols, since line numbers move.

1. **Nothing coordinates two editors on one data folder.** Every guard is a
   `std::mutex` of one process.
   - `projects.json`: `WriteProjectList` writes in place, and a read that
     does not parse falls into `ConvertFormerList`, which rebuilds the list
     from `ProjectsDir()` alone and saves it (`ProjectService.cpp`,
     `ReadProjectList`). A read during another process's write drops every
     project opened by path and every `trustedCode`.
   - `ProjectBuilder::Bind` removes `module-cache/building` and
     `module-cache/reloaded` whole, whatever pid their entries name: an
     editor that starts deletes its siblings' builds and loaded copies.
     `PruneCache` keeps `kKeptModules` (8) directories and asks only its own
     process what is loaded (`GameLoader::IsOpen`).
   - `LogService::Bind` opens `engine_execution.log` with `std::ios::trunc`.
   - `theme.json` is read once (`EditorUI`) and saved whole by whoever
     changes it (`Theme::SaveTheme`): the last one to save wins.
   - `work/agent-port` gives every editor of the folder one port; the second
     logs `Could not listen on` and runs without a server.
2. **A hidden window is nobody's case.** The loop is render, swap, poll
   (`ApplicationContextController::Run`), paced by the swap interval alone;
   the UI is drawn straight into the window's default framebuffer, which is
   what `/screenshot` reads (`AgentServer::CaptureScreenshot`,
   `GLBridge::ReadPixels`). No focus, visibility or iconify callback exists.
   The editor's window frame is never saved or set (`WindowService`).
3. **An editor cannot start or stop another.** `Process` blocks its caller
   until the child ends and, on Windows, puts the child in a job with
   `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` (`ProcessWin32.cpp`): a parent that
   crashes takes its children along. `WindowService::RequestQuit` refuses in
   an editor; SIGTERM ends one without saving (`main.cpp`, `EndOnTerminate`);
   on Windows only an outside `WM_CLOSE` closes it in order.
4. **No channel between processes exists in Release.** httplib is compiled
   only into `AgentServer.cpp` under `GHOST_AGENT_SERVER`.
5. **Every editor answers to the same name.** An endpoint file says `editor`,
   `Ghost Engine` and nothing of the open project, and is written once
   (`AgentServer::WriteEndpointFile`); `ghost-mcp.py`'s `attach` by name
   cannot tell two editors apart.

What is already there: `ExecutablePath()`, `IsProcessAlive`,
`ForceProcessToEnd`, `Process::Command`'s environment overrides,
`WindowService::OpenHidden` (the player's), the endpoint directory and
`ghost-mcp.py`'s `list_targets`/`attach`, `ExportRunner`'s whole pattern of
one process supervising another, `CommandRegistry` with its `projectScreens`
availability (Home and a project), and `TopBarCardTop()` as the one seam
that moves the top bar down.

## Decisions

- **D1. A tab is a process** (the user, 2026-11-23). Each tab is a whole
  editor process: its own game, Architect, build worker, undo history, agent
  server and lock. This is what a browser does, for the same reason.
- **D2. One window** (the user, 2026-11-23). The user sees one window with a
  strip of tabs, one taskbar button, one entry in Alt+Tab.
- **D3. The tab behind works in full** (the user, 2026-11-23): its game is
  loaded and steps, its agent builds, plays and looks.
- **D4. Peers, not a shell** (proposed, Claude, 2026-11-23). Every tab's
  process owns a real OS window of its own; exactly one of a group is shown,
  and a switch is a handover: the target shows itself at the front one's
  frame, then the front one hides. Set aside: a shell process that owns the
  window and composites its children's frames (a shared GPU surface, and
  every input, cursor, IME and dialog forwarded, on two platforms), and a
  child window embedded across processes (`SetParent`: Windows has it, macOS
  has no such thing).
- **D5. A group is a data folder** (proposed). All tabs of a window share one
  `UserDataDir`: one project list, key, theme, trust and module cache. There
  is one group a data folder. An editor `dev.py open` starts with its own
  `GHOST_DATA_DIR` is a group of its own, as isolated as today.
- **D6. A project is open in one editor at a time** (proposed). Opening one
  that is open in another tab goes to that tab (the user) or is refused with
  its pid and port (a command). Kept machine-wide, beside `agents/`
  (`<Application Support>/Ghost Engine/open-projects/<hash of the path>.json`,
  pid and start time, believed only while that process lives), so it holds
  across groups too and puts no file in a project's repository.
- **D7. The tab channel is the editor's own, and in Release** (proposed).
  `TabChannel` in `src/Editor/`: loopback HTTP on a port the system gives
  (the vendored httplib, compiled into the editor alone, never the runtime or
  a player), every request carrying a token the tab's registry file holds
  (owner read/write). It takes four things: show, hide, close, and "something
  changed". The registry is files, `work/tabs/<pid>.json` (title, project,
  screen, what it is busy with, who drives it, heartbeat) and
  `work/tabs/window.json` (the front pid, the window's frame, the tabs'
  order), written atomically. Set aside: files alone (a hidden tab would have
  to poll for its orders, so a switch waits on its idle rate) and the agent
  server in Release (CLAUDE.md, "Decisions we will not re-litigate").
- **D8. A hidden tab keeps its loop** (proposed). Working (an agent's request
  in the last seconds, the lock held, a run going, an Architect turn, a
  build, a command or capture pending): full rate, paced by the swap as a
  shown window is (on Windows a hidden window's swap still waits for vsync,
  M0; a 60 Hz timer only where it does not, M7). Idle: `glfwWaitEventsTimeout`, woken at
  once by `glfwPostEmptyEvent` from the agent server's and the channel's
  threads. Its audio is muted while hidden, apart from the speaker's own
  state. If M0 finds a hidden window's default framebuffer unreadable, a
  hidden tab draws its frame into a framebuffer of its own.
- **D9. Tabs are started free** (proposed). A new `Process` call starts a
  child outside the job, its output to the null device, and returns its pid.
  A tab that dies takes none with it. Closing the window closes every tab,
  each by its orderly path (`GameHost::Clear` saves); closing a tab ends its
  process, and a front tab hands over first. The last tab closed ends the
  app. A second launch on a folder whose group is running asks that group
  for a new tab, comes to nothing itself and exits.
- **D10. Home is the new-tab page** (proposed). "+" (Ctrl+T, Cmd+T on a Mac;
  `new_tab`) starts a tab on Home, in front. `new_tab {"project", "background":
  true}` starts one behind, opening that project: an agent's way to a tab of
  its own in the user's window.
- **D11. Windows first** (proposed): this is the machine at hand. The Mac
  half (M7) waits for the Mac, and what it risks is listed there.

## Open questions (the user's)

Taken as proposed on 2026-11-23 (Claude), the user having said to go on to
the end without waiting for their word ("sonraki adımlar için benim komutumu
bekleme, tüm işi bitirene kadar devam edebilirsin"); each is the user's to
change, and each is one place in the code: Q1 and Q2
`EditorUIProjectScene::UseTabStrip` and `EditorUI::DrawTabStrip`, Q3
`TabService::CloseWindow`, Q4 `TabService::Bind`. The strip came out 34
points tall, not 28, to hold the window's own buttons at its right on
Windows.

- **Q1. Where the strip goes.** Proposed: a row of its own above the top
  bar, on every screen, with "+" at its end, the window's buttons at its
  right on Windows and the traffic lights at its left on a Mac. It costs
  about 28 points of height. The other way: tabs inside the bar's card, in
  place of the title, which costs no height and leaves little room.
- **Q2. One tab.** Proposed: the strip is always drawn, as a browser's is,
  since "+" lives there. The other way: no strip until there is a second tab.
- **Q3. Closing the window while a tab is busy** (a turn, a build, an agent
  driving). Proposed: ask once, naming the busy tabs.
- **Q4. Tabs at the next launch.** Proposed: the app opens on Home with one
  tab, and restoring the last session's tabs is Later.

## Milestones

- **M0. Spike: can a hidden editor serve, and can two swap cleanly
  (Windows).** Two Debug commands, `set_window_visible` and
  `set_window_frame` (`GLBridge`, `WindowService`, registered with the
  runtime's commands), and two editors from this worktree's build (`dev.py
  open`, a data folder each: the questions are the window's, not the data's).
  To answer, in numbers:
  - hidden with `glfwHideWindow`: frames a second and CPU with vsync left as
    it is; `step_frames {"count": 600}` advances `game.simulatedSeconds` by
    10; `/screenshot` and `?view=game` equal the shown window's
    (`pixels-debug.py diff`);
  - handover by hand (show B at A's frame, then hide A): milliseconds from
    the request to B's first shown frame, off the log; and by eye, since no
    command sees it: a flash of the desktop, the taskbar button, Alt+Tab;
  - a second process from start to its first frame, and its working set;
  - `taskkill /PID` without `/F` closes a hidden editor in order (its scene
    saved, exit code 0).
  Ends with one of: go as planned; hidden tabs draw offscreen (D8); or hide
  is replaced by another way of keeping a window out of sight (DWM cloak).

  **Results (2026-11-23, Windows 11, one 2560 × 1440 display at 59 Hz and
  100 %, two editors of build 1218 from `dev.py open`, a template project
  with a floor and a falling box in each).** The levers:
  `set_window_visible {"visible"}` and `set_window_frame {"frame": [x, y,
  width, height]}`, Debug only (`GHOST_DEBUG_HOOKS`, `CommandRegistry::Bind`),
  through `WindowService` to non-virtual `GLBridge` methods, so `IGLBridge`
  and the module ABI are untouched; `get_state`'s `window` gained `visible`,
  `focused` (GLFW's: its thread's active window), `foreground` (the system's
  `GetForegroundWindow`), `frame`, `swaps` and `clockSeconds`. The log gained
  `[Window] First frame shown, <ms> ms after the request to show` and
  `[GLBridge] First frame swapped, <ms> ms after the process was created`.
  `ghost-engine-source/tabs-spike.py` drives two editors by their ports
  (`swap`, `rate`).
  - **A hidden window keeps drawing, at vsync.** Frames a second over 5 s
    (swaps over the editor's clock), shown / hidden: Home 59.95 / 59.94, a
    run 59.94 / 59.95 (and 59.14 to 59.95 in later readings). DWM still
    paces a hidden window's swap, so it neither spins nor stalls. CPU, the
    share of one core: Home 12.4 % shown, 15.6 % hidden; a run 10.9 %
    shown, 14.0 % hidden (12.7 % in a second reading): the same, give or
    take noise, and all of it the frame loop D8's idle rate would cut.
  - **Stepping is exact hidden.** `stop`, `pause`, `play`, `step_frames
    {"count": 600}` with the window hidden: `game.simulatedSeconds` 0 →
    10.0000005 (float), the box from y 4 to 1.095 on the floor.
  - **Readback of a hidden window is exact.** With the run stopped,
    `/screenshot` and `?view=scene` / `?view=game`, shown, hidden and shown
    again, a second apart: 0 pixels differ in each view and in the whole
    window, but for 98 pixels in the window's own minimise, maximise and
    close buttons (1160..1261 × 12..21), which the editor dims while its
    window is not focused, as it does for any window behind another. (With
    a run going the Game view panel's outline pulses, so two shots of a
    shown window differ there too; that is not the hiding.) So D8's
    fallback, a framebuffer of a hidden tab's own, is not needed on Windows.
  - **The handover works, and is one frame.** B set to A's frame, B shown,
    A hidden, 20 times back and forth, a second apart: every time exactly
    one window shown, B's frame equal to A's, and B the system's foreground
    window (`GetForegroundWindow`), with no `AllowSetForegroundWindow`
    (the front window's process was the foreground one; M3 still grants it,
    since a front tab may not be). From the show reaching B to B's first
    frame swapped: 16.6 to 18.0 ms in all 21 (one frame at 59 Hz); the
    three requests from the script, each served at the start of a frame,
    took 52 ms in most and up to 102 ms. One trap found: on Windows a frame
    set through GLFW (`glfwSetWindowPos`/`Size`) came back 31 points higher
    and taller each time, since GLFW adds the system's caption and the
    editor's window draws its own (BendGUI's `UseOwnTitleBar`), so the
    frame is the HWND's own `GetWindowRect`/`SetWindowPos` rectangle,
    invisible resize edges included (1296 × 759 for a 1280 × 751 client).
    Not tried: a maximised window, two displays, a scale other than 100 %.
  - **A new editor process:** created to first frame swapped 275 to 690 ms
    (8 starts: 690, 541, 518 for the first of a pair, 313 to 478 for the
    second, and 502, 275, 291 for a third beside two); working set 95 to
    156 MB on Home, 110 MB with the small project open.
  - **`taskkill /PID` without `/F` closes a hidden editor in order.** B
    hidden, its game running: ended in 161 ms with exit code 0, the log
    ending `[SceneService] Applied 3 entities` (Stop putting the authored
    world back), `[GameHost] Unloading game`, `[GLBridge] Shutting down
    window system...`, `[LogService] Shutting down logging pipeline...`;
    `scene.json` byte for byte as before, the box at its authored y 4, not
    the run's 1.095.
  - **By eye: the user's** (a flash of the desktop, the taskbar button,
    Alt+Tab), set up for them with `python ghost-engine-source/tabs-spike.py
    swap 9100 9101 --times 10 --every 2`.

  **Verdict: go as planned**, unless the user sees a flash, which would
  bring in the DWM cloak. D8 changes in one place: on Windows a hidden
  window's swap still waits for vsync, so no 60 Hz timer is needed there
  (the Mac may differ, M7).
- **M1. Several editors on one data folder.** Useful by itself, tabs or not.
  - `Infrastructure/FileLock` (a lock file held across processes) and
    `SaveFiles::WriteAtomically` with a temp name of the process's own.
  - `ProjectService`: the list read and written under the lock, atomically;
    a read that does not parse is retried and never converts; `ReloadProjects`
    drops a project only when its directory is gone; Home's list is read
    again when the file changes. `LocalDataService::SaveProjectToDisk`
    atomic. `MakeProjectDirectory` exclusive.
  - `ProjectBuilder`: `Bind` sweeps only entries whose pid is dead;
    `PruneCache` spares what a live sibling marks as loaded; a finished
    module that finds its hash already placed is `Cached`, nothing removed.
  - `LogService`: an editor that finds a live sibling on its folder writes
    `engine_execution-<pid>.log`, the first keeps today's name; dead pids'
    logs swept at start; `get_state`'s `log.file` says which.
  - `Theme`: read again when `theme.json` changes under a tab that did not
    write it. API key written atomically.
  - `AgentServer`: the configured port if it is free, else one the system
    gives, the endpoint file saying which.
  - `ExportRunner`: `freshData` refuses while that run folder's player lives.
  - Verified by a script: four editors on one `GHOST_DATA_DIR`, each looping
    `new_project`, `trust_code`, `build` and a theme change; afterwards the
    list holds every project and every trust, no tab lost a module it had
    loaded (with `kKeptModules` forced low), each has its own log and port.

  **Done (2026-11-23, Windows, build 1218).** As built, where it differs from
  the list above:
  - `Infrastructure/FileLock.{h,cpp}` (runtime): `LockFileEx` on Windows,
    `flock` elsewhere, gone with the process however it ends; `Lock` gives
    up after a timeout (5 s for the list) rather than hang behind a sibling
    that hangs, and the caller goes on unlocked, as before M1.
    `SaveFiles::WriteAtomically` writes `<path>.writing-<pid>-<n>`; on
    Windows its rename waits out a reader for up to a second, and
    `SaveFiles::Read` opens with `FILE_SHARE_DELETE` so it never blocks one.
  - `ProjectService`: the list under `ProjectListLock` (the process's mutex,
    then `projects.json.lock`), written whole with one backup
    (`projects.json.1`). A list that does not read is read again three
    times, then its backup is taken; only when neither reads is it set
    aside as `projects.json.unreadable` and made anew, so a damaged file is
    kept to look at rather than converted over. `ReloadProjects` leaves out
    the active project, keeps those Home showed in their places, and drops
    a listed project only when its directory is gone. `Update` reads the
    list again once a second when its bytes differ from those Home's list
    stands for (`ListBytesShown`; bytes, not times: the first try by time
    missed a sibling's write that landed between an editor's own write and
    its look at the time). `LocalDataService`: the manifest (CRLF kept on
    Windows) and the chat written whole, `MakeProjectDirectory` takes the
    first name whose directory it made itself.
  - `ProjectBuilder`: `Bind` removes only the builds of ended processes
    (`<hash>-<pid>-<n>`), and leaves `reloaded/` to `GameLoader`'s own
    sweep. A module in use is marked `loaded-<pid>` (`GameLoader::MarkInUse`),
    ONE mark a process, moved to each module it builds, finds cached or
    opens, so a long session protects only its current module;
    `PruneCache` spares a directory with a live process's mark. The mark at
    the open alone was not enough: the four-editor test caught a sibling
    pruning a module between its build placing it and the editor opening it
    ("Could not copy the rebuilt module to open it"), 1 to 3 builds in 48
    each run, so the builder marks at placement. A finished module whose
    place a sibling took first is `Cached`, and the rename is tried before
    anything is cleared. `GHOST_KEPT_MODULES` (Debug) sets how many are kept.
  - `LogService`: the first editor holds `engine_execution.log.lock` for its
    life and writes `engine_execution.log`; one that finds it held writes
    `engine_execution-<pid>.log`; ended processes' logs are removed at start;
    `LogService::FilePath()` is `get_state`'s `log.file`.
  - `Theme`: written whole; `ReloadThemeIfChanged` (from `EditorUI::Render`,
    once a second) puts everything back where it starts and reads the file
    when its bytes differ from what this editor last read or wrote. The API
    key is written whole in both places that write it.
  - `AgentServer`: when the configured port is taken it binds one the system
    gives (after httplib's `stop()`, which clears the state a failed bind
    leaves) and logs which; the endpoint file says it.
  - `ExportRunner`: `run_export` is refused, fresh data or not, while a live
    player another editor started keeps its data in that run's folder (its
    endpoint file's `dataDirectory`).
  - Verified by `ghost-engine-source/shared-folder-test.py`: 4 editors on one
    fresh folder, `GHOST_KEPT_MODULES=2`, 6 rounds each at once (24
    projects, 48 builds, about 7 s). Checks: every project in the list with
    at least two trusted hashes; every editor plays and steps its game and
    its marked module is in the cache; four log files and four ports; every
    editor lists all 24 projects within 2.5 s; every editor shows the theme
    colour the file holds; `taskkill` without `/F` ends all four with exit
    code 0. Ten runs after the last fix: 0 failures (240 projects, 480
    builds). Before the fixes the same script found the three problems
    above (the pruned module, the theme read by time, Home's list read by
    time). `run_export` by hand: editor B refused while A's player ran
    (`pid` named), let through once A's `stop_export` ended it with exit 0.
  - Not tried: the macOS half (`flock`, a module opened in place), two
    editors making a project of the same title in the same second, a list
    damaged on disk, and the old code against the new test (the list's
    `ConvertFormerList` loss was read from the code, not reproduced).
- **M2. The group: registry, channel, start and close, by command.**
  `TabService` (an `IContextUnit` of the editor's) and `TabChannel` (D7);
  `Process::StartFree` (D9) in both platform halves; a child told what it is
  by environment (`GHOST_TAB`, `GHOST_TAB_OPEN`, `GHOST_AGENT_PORT=0`; the
  editor reads no argv), opened with `WindowService::OpenHidden`; an orderly
  quit for an editor (`RequestQuit` in a tab, SIGTERM setting a flag rather
  than re-raising); the open-project record (D6); the endpoint file carrying
  the open project and rewritten when it changes; the second launch's
  hand-off. Commands, with `projectScreens` availability so Home has them:
  `new_tab`, `close_tab`, `select_tab`, `list_tabs`; `get_state`'s `tabs`.
  Verified: `new_tab {"project", "background": true}` answers a pid and port;
  attached to it, the project builds, plays and steps while the front tab is
  driven too; `close_tab` ends it with exit code 0 and its scene on disk.
- **M3. The handover.** The hidden loop (D8) in `ApplicationContextController::Run`
  and `GLBridge`; the protocol: front sends show with its frame and
  maximised state and lets the target take the foreground
  (`AllowSetForegroundWindow`), the target sizes itself, draws a frame,
  shows, takes `window.json` and answers, and only then the front hides; no
  answer in a second leaves the front where it is and marks the target as
  not responding. A platform half for the window calls GLFW lacks
  (`TabWindowWin32.cpp`). Verified: `select_tab` back and forth 100 times
  leaves exactly one window shown each time (every tab's `get_state`), at
  one frame; p95 of a switch under 100 ms off the log; an idle hidden tab
  under 1 % of a core, a working one stepping 60 times a second.
- **M4. The strip.** Drawn by `EditorUI` on every screen in a layer of its
  own, as `DrawWindowControls` is; the bar moved down through
  `TopBarCardTop()`; a tab's title, its close, its marks (a turn running, a
  turn finished unseen, a build failed, playing, an agent driving and its
  chat's name, not responding), drag to reorder; keys in
  `EditorUI` so Home has them (Ctrl+T, Ctrl+W, Ctrl+Tab, Ctrl+1 to 9; Cmd on
  a Mac). Every action a command first (the `editor-commands` skill). The
  Windows caption test (`EditorUI::IsWindowCaption`) takes the strip's empty
  part as the drag area. Verified by commands and by `pixels-debug.py` on
  the strip; SCENES.md and CLAUDE.md's click coordinates (Play's centre)
  corrected in the same commit.
- **M5. Crashes and hangs.** The front tab dies: the next tab in order takes
  `window.json` under the lock and shows itself at the last frame, with a
  notice naming the tab that went. A hidden tab dies: its tab stays, marked,
  and a click opens the project again. A heartbeat stale for 5 s with the
  process alive: "not responding", with End tab (`ForceProcessToEnd`). Q3's
  question. A hidden tab that finds no live front and no taker for 3 s shows
  itself, so none is left unseen. Verified: the front killed, another is
  shown within a second at the same frame; a behaviour that never returns in
  a hidden tab is marked within 5 s and ended from the strip, the front tab's
  frame interval unchanged throughout (`game.render`).
- **M6. Agents and docs.** `ghost-mcp.py`: `list_targets` shows each tab's
  project and whether it is in front, `attach` by project title; `dev.py`:
  `stop` and the port rule for a group. CLAUDE.md's "ALWAYS AN EDITOR OF YOUR
  OWN" gains the tab an agent opened with `new_tab` as its own, the front tab
  and anyone else's staying off limits; README, BUILD, SCENES, the
  `new-editor-window` skill.
  **M2 to M6 done (2026-11-23, Windows, build 1218, module ABI 141).** As
  built:
  - `Contexts/Editor/Tabs/TabService.{h,cpp}`: the records (`work/tabs/<pid>.json`,
    a heartbeat a second written beside itself and renamed over, without a
    flush; `window.json` under `work/tabs/window.lock`), the channel
    (httplib in the editor, a token a tab, routes `/show`, `/hide`,
    `/close`, `/changed`, `/new-tab`; the server thread queues and the main
    thread answers; this tab's own requests go out on a worker thread whose
    answers come back through a queue), the commands `new_tab`,
    `select_tab`, `close_tab`, `move_tab`, `close_window`, `list_tabs` and
    `get_state`'s `tabs`. `TabWindow.{h,cpp}`: the window's placement
    (`GetWindowPlacement`/`SetWindowPlacement`, maximised kept), show with
    the foreground, hide, `AllowSetForegroundWindow`, a process's start time
    (GLFW and `sysctl` on a Mac, untried).
  - `Process::StartFree`: `CreateProcessW` with no handle inherited and
    `CREATE_BREAKAWAY_FROM_JOB` (without it where the job forbids it);
    `posix_spawn` with `POSIX_SPAWN_SETSID` and `ReapFreeProcesses` on a Mac.
    A tab is told what it is by environment: `GHOST_TAB_CHILD`,
    `GHOST_TAB_FRONT`, `GHOST_TAB_OPEN`, `GHOST_TAB_AFTER`,
    `GHOST_AGENT_PORT=0`. The orderly quit is the window's close
    (`IGLBridge::RequestClose`), whose `GameHost::Clear` saves; SIGTERM was
    left as it is (M7).
  - A second launch: `main()` asks `TabService::HandOffToRunningGroup`, which
    posts `/new-tab` to the front tab's channel and ends with 0. A group with
    no tab alive is begun anew at launch (Q4).
  - D6: `open-projects/<FNV-1a of the path>.json` beside `agents/`, with the
    pid, its start time and its agent port; `open_project`, Home's rows,
    Open Project and `new_tab` refuse, or show the tab that has it.
  - D8: `IsIdleHidden` (hidden, no agent request for 5 s, no lock, run,
    turn, build, export run or pending command) makes the loop
    `WindowService::WaitForEvents(1.0)`; every agent request
    (`AgentServer`'s pre-routing handler) and channel request wakes it
    (`WindowService::WakeMainLoop`, `glfwPostEmptyEvent`). Its sound is
    muted while hidden and given back when shown. The endpoint file carries
    `project` and `tab` (`AgentServer::SetEndpointDetails`), which added
    members to `AgentServer`, a service Sands uses, hence ABI 141.
  - M3's handover: the target applies the placement, draws a frame hidden,
    shows (`SW_SHOW` or `SW_SHOWMAXIMIZED`, `SetForegroundWindow`), writes
    itself front and tells the others, and only then does the old front hide
    (on `/changed`, or its own once-a-second look). One bug found on the
    way: a tab asked to show itself counted its frame down and never showed
    (the 3 s takeover covered it); a flag of its own fixed it.
  - M4: `EditorUIProjectScene::UseTabStrip` (the bar's card moved down by
    the strip, the window's own buttons into it), `EditorUI::DrawTabStrip`
    (title, dots for a turn unseen, the Architect or a build, a failed build
    or an ended or hung tab, ▶ playing, an agent's name and border, ×, drag
    to reorder, +), `EditorUI::ReadTabKeys` (Ctrl+T, Ctrl+W, Ctrl+Tab,
    Ctrl+Shift+Tab, Ctrl+1 to 9, Ctrl+9 the last), `DrawTabQuestion` (Q3's
    question, and the notice). The close button runs `close_window`.
  - M5: in `WatchGroup`, a front that ended, or that is hidden for 3 s with
    no taker, is replaced by the first live tab in order under the window
    lock, with a notice naming it; an ended tab stays marked and, selected,
    opens its project again in its place; a heartbeat 5 s old marks a tab
    not responding, and `close_tab {"force": true}` ends it.
  - M6: `ghost-mcp.py`'s `list_targets` says each editor's project and
    whether it is the tab in front, and `attach` takes a project's title;
    `dev.py`'s `open` finds a window by any of its tabs and `close` closes
    every tab (`close_window` with force, `taskkill` after); CLAUDE.md (a
    tab an agent opened behind is its own; TABS), README, BUILD, SCENES
    (the bar at y 52 below the strip) and the `new-editor-window` skill.
  - Verified by `ghost-engine-source/tabs-test.py` (one editor and the tabs
    it makes, a fresh folder), four runs clean: 100 switches each with
    exactly one window shown at one frame, from the command to its answer
    median 64.5 ms, p95 85.5 ms, most 102.4 ms (20-switch runs: p95 70 to
    77 ms); a tab behind played and stepped 120 frames to 2.0000001 s and
    gave a picture while the front kept 59.9 to 60.0 fps; an idle tab behind
    0.42 to 0.62 % of a core (2.08 % before the idle wait went to 1 s and
    the heartbeat lost its flush); a second launch ended with 0 and its tab
    was in front; `close_tab` of the front handed over and ended with 0;
    the front killed outright was replaced in 0.32 to 0.33 s, marked ended,
    and reopened its project when selected; a suspended tab was marked not
    responding within 7 s and ended by force; `close_window` asked while a
    tab was busy and with force ended every tab with 0. The strip by input
    on the front tab: a click on a tab, +, Ctrl+T, Ctrl+Tab,
    Ctrl+Shift+Tab, Ctrl+1, a drag from the first slot to the third, × and
    Ctrl+W each did what it says (`list_tabs` after each). `dev.py open`
    and `close` with three tabs; `list_targets` and `attach "Tab 9100"` by
    loading `ghost-mcp.py`'s functions (a session's MCP server reads the
    file it started with). `shared-folder-test.py` with `GHOST_TABS=off`:
    0 failures.
  - Not tried: macOS at all (M7); a maximised window or two displays in a
    switch; the Release editor (the channel is built for it, untested);
    the user's eyes on a switch (a flash, the taskbar, Alt+Tab).

- **M7. macOS** (waits for the Mac). To settle there: one Dock icon for the
  group (a hidden tab's activation policy), handing activation from one
  process to the next, App Nap kept off a working hidden tab
  (`beginActivity`), the system's full screen Space, the traffic lights over
  the strip, SIGPIPE ignored in the editor, one Sparkle updater a group and
  an update that needs every tab closed.
- **Later.** A spare tab started ahead so "+" is instant; the last session's
  tabs restored at launch (Q4); a tab dragged out into a window of its own
  and several windows a data folder.

## Acceptance

On Windows, in one window with one taskbar button: Sands open in one tab and
Cities in another; an agent builds, plays and looks in the tab behind while
the user edits and plays in the one in front, never locked out of it and
with its frame interval unchanged; a switch shows no flash; the process of
the tab behind killed outright, the front tab goes on and the strip says
what happened; after an hour of both tabs building, the project list holds
every project and every trust.

## Log

- 2026-11-23: the user asked for browser-like tabs, to develop several
  projects in parallel. Three ways were weighed: every tab live in one
  process (the game side is behind one pointer, `Contexts::Game()`, 78 call
  sites in 12 files, so a current tab could be swapped on the main thread;
  set aside because the tabs would share one main thread and one death, and
  the likeliest crash in this editor is a behaviour an agent just wrote); one
  live tab in one process (set aside by D3: a tab behind would have no game
  for its agent to play or look at); a process a tab. The user chose the
  last, with one window. `dev.py open` was compared: Windows only, started
  from a command line, a data folder of its own each time, unknown to the
  editor. The code was surveyed (the shared data folder, the window and the
  loop, starting processes and the agent tooling) and this plan written;
  nothing built or run.
- 2026-11-23: M0 on Windows, in the worktree `priceless-grothendieck-5fb9b0`
  (branch `claude/priceless-grothendieck-5fb9b0`; the plan copied there from
  `adoring-burnell-5b94ba`, whose copy is still untracked). The two Debug
  commands, the window's state and two log lines added; build 1218; two
  `dev.py open` editors measured (results under M0). A hidden editor draws
  at vsync, steps exactly, reads back exactly and closes in order on
  `taskkill`; 20 handovers each took one frame, at the same frame, with the
  foreground following. GLFW's window position and size proved wrong for the
  editor's own-caption window on Windows, so the frame is the HWND's. D8
  reworded: no timer for a hidden window on Windows. Verdict go as planned,
  with the handover's look by eye left to the user.
- 2026-11-23: the user answered M0's report with "güzel, devam" (good, go
  on), without saying what the eye test showed; M1 was started on that.
  M1 built and verified the same day (results under M1): a cross-process
  `FileLock`, atomic writes for the list, manifests, chat, theme and key,
  Home's list and the theme following a sibling, the module cache sparing a
  live sibling's module, a log and a port per editor, and `run_export`
  guarded. `shared-folder-test.py` found three races on the way, each fixed
  and run clean ten times after.
- 2026-11-23: the user said to go on to the end without waiting for their
  word. Q1 to Q4 taken as proposed (Open questions), and M2 to M6 built and
  verified the same day (results under M6): a tab a process, the handover,
  the strip, crashes and hangs, and the agents' tools. `tabs-test.py` found
  a tab that never showed itself when asked by itself, and a project open
  in the asking tab let into a new one; both fixed. The module ABI went to
  141 for `AgentServer`'s new members.
- 2026-11-23: the user's look at a switch: keys, strip, drag, close, a game
  playing behind and a maximised window all right, but a switch flickered
  "as if a new window opened". DWM's own show and hide animations were
  turned off for every tab's window (`TabWindow::DisableTransitions`,
  `DWMWA_TRANSITIONS_FORCEDISABLED`, set in `TabService::Bind`);
  `tabs-test.py --switches 40` clean after (median 51.9 ms, p95 69.5 ms).
  If the user still sees a flicker, the next step is the DWM cloak in place
  of hiding (M0's fallback); a shell window like a browser's is D4's
  set-aside and the user's to call.
- 2026-11-24: the user still saw a white flash. Measured off the screen (a
  sampler of the window's middle at 60 a second): one wholly white frame
  (mean 255 against the editor's 92) in 12 of 16 switches and 2 of 2 new
  tabs. The user asked for a Chrome-style shell to be studied in a session
  of its own: `editor-tabs-shell.md` (commit `1a886098` on
  `claude/vigorous-shannon-39919e`) finds the white is a framed window shown
  before its first swap lands, removed by a cloak held until it has drawn
  (0 of 40 in its spike) as well as by a shell, and recommends the cloak
  here with the Mac settled by spikes first; its Q1 to Q4 are the user's.
  The cloak was begun here and put back unbuilt: the user said not now.
- 2026-11-24: the user chose the shell over the cloak ("cloak istemiyorum.
  chrome gibi benzer mantıkta yapalım, eğer uygunsa"). M3's handover and
  the strip drawn by every tab were taken out for a shell that owns the
  window (`editor-tabs-shell.md`, M1 to M4, on
  `claude/vigorous-shannon-39919e`); M1's shared folder, M2's records,
  channel and open-project record, D8's idle tab and M5's marks stand, and
  M5's watching is the shell's now.
