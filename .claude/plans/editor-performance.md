# The editor's performance: a test, then what it finds

**Status:** active (2026-12-11): M7's E1, E2 and S3 are merged (a build landing 78-105 ms → 27-33 ms; Sands' open 1.6-1.8 s → 1.2 s); only S4 (a load spread over frames) would meet 50 ms there, and is the user's to choose.

File and line references are snapshots of master at `cd36ae48` (build 1247).
Grep the symbol.

## Goal

Know what the EDITOR costs, on numbers that repeat, and only then change
anything. Three steps, in this order:

1. a test: instruments in the editor and one script that drives an editor of
   its own through fixed scenarios and writes what each cost;
2. a baseline and a ranking: what is slow, how slow, and how often a person is
   in that state;
3. improvements, each accepted on the same script's numbers, and only those
   the ranking says are worth it (the user's "sonrasında gerekiyorsa",
   2026-12-08).

"The editor" here is everything the app does outside the game's own picture:
the UI frame (BendGUI and the editor's scenes: Home, the map, the side panel,
the chat, Modelling, the popups), the editor's overlay on the world (outline,
gizmo, camera outlines, picking), what it does while nobody touches it, the
tabs and their shell, and how long its own actions take (launch, open a
project, Play, Stop, go Home, an edit and its save).

## What we know

Read in the code on 2026-12-08, not yet measured unless a number is given.

**How a frame is made.**

- Nothing skips a frame because nothing changed. `ApplicationContextController::Run`
  draws, swaps and polls for ever; only a tab that is hidden AND idle waits
  (`TabService::IsIdleHidden`, `WaitForEvents(2.0)`, editor-tabs.md D8). An
  editor in front redraws the whole UI and the whole 3D world at the
  display's rate, which on the development machine is 120 Hz at 3840 x 2160.
- Vsync is always on in the editor (`glfwSwapInterval(1)`, `GLBridge.cpp`).
  `GLBridge::SetVsync` is reached only for a window that is the game's
  (`WindowService::ApplyToWindow`, `isWindowTheGame`), so `set_display`'s
  vsync changes nothing here.
- The UI draws the world before the game steps: `UIService` (the scenes,
  `GameHost::RenderActiveGame` inside `DrawGamePanel`) is updated before
  `GameHost::Update`, so the picture shows the step before.
- BendGUI is immediate mode with no batching (`project-gui/bend-gui-source/src/BendGUI.cpp`):
  each panel, text string, icon and curve is its own `glUseProgram`, some
  twenty uniform calls and one draw (`DrawPanelInternal`); a text string and
  a curve orphan a buffer each (`glBufferData`); `DrawTexturedQuad` asks
  `glGetUniformLocation` at every draw. Text is measured and wrapped again at
  every call (`WrapText`, `WrapField` twice for a wrapped field); nothing is
  cached by string. Rounded shapes are an SDF in the fragment shader
  (`SmoothRoundedRectDistance`, a five-point `RampTravel` a fragment before
  its early-outs, twice for a shadow or a glow), so their cost grows with the
  pixels covered: 2.25 times at 150 %, 4 times at 200 %. Only a scroll view
  culls, and only by y.

**What is measured today, and what is not.**

- The game's picture is: `RenderTiming` (`get_state`'s `game.render`,
  `measure_render`), `measure_physics`, `game.render.work`
  (graphics-quality.md M0, sands-engine.md E18, E82).
- Of the editor: `window.swaps` over `window.clockSeconds` (frames a second,
  capped by vsync), `editor.hierarchy.cpuMs` and `editor.modelling.cpuMs`
  (two panels' draw), `tabs` counters, the `build` answer's seconds, and log
  lines for the first frame, the program warm-up, a build and the assets.
  From outside, `tabs-spike.py rate` and `tabs-test.py` read a process's CPU
  share and working set.
- `TimeService::NoteSwap` already keeps every frame's work and interval
  (`GLBridge::SwapBuffers`), but only the path tracer reads them. The work
  ends before `TabFrame`'s hand-over and the swap, so what a tab pays to
  publish its frame is inside the interval with the wait for the display,
  told apart by nothing.
- There is NO number for: the whole frame's CPU time, the UI's share of it,
  the UI's draw calls or GPU time, the process's memory, how long opening a
  project took, or anything at all from an optimised editor: the agent
  server is compiled into Debug only (`GHOST_AGENT_SERVER`,
  `CMakeLists.txt:170`), and `dev.py build` configures Debug only.
- BendGUI has no counter, timer or debug group of any kind.

**Earlier numbers** (other plans; each a different day, display and build).

- editor-tabs.md M0 (2026-11-23, 59 Hz, 2560 x 1440): Home 12.4 % of a core
  shown and 15.6 % hidden; a new process to its first frame 275 to 690 ms;
  95 to 156 MB on Home. M3: an idle hidden tab 0.42 to 0.62 % of a core;
  a switch 64.5 ms median.
- editor-tabs-shell.md: a tab's frame reaches the compositor in 17.7 ms
  median (p95 34.4) against 14.2 to 15.1 in a window of its own; "a wake
  costs 15 ms of CPU and more now, not yet understood"; open on Windows: the
  pace (begin-frame) and what an idle tab costs.
- graphics-quality.md (2026-11-29): the same picture costs 2.1 to 3.5 ms of
  GPU in an export and 2.7 to 4.0 in the Debug editor at fewer pixels; "Why
  the editor costs more a pixel was not looked into".
- modelling-pipeline.md (2026-12-05): Modelling's panel 1.1 to 1.7 ms a
  frame, a whole frame 8.3 to 8.5 ms; re-wrapping a card's text had cost
  5.4 ms a frame before it was cached.
- A first look, 2026-12-08, not a baseline (other sessions' Debug editors as
  they stood, their windows' state unknown, ten seconds of process CPU
  time): a window's shell 1.2 to 1.6 % of a core, a tab on Home 1.6 to 3.0 %,
  a tab with Desert Sweepers open 16.1 % and 3.0 GB of private memory
  against a Home tab's 220 to 250 MB.

**Suspects**, from reading the code. Each is a guess until M3 prices it; none
is touched before then.

| # | What | Where | Why it may matter |
|---|---|---|---|
| C1 | Every frame is drawn, changed or not | `ApplicationContextController::Run` | the whole idle cost, at 120 Hz, a process a tab |
| C2 | A draw call and twenty uniforms a primitive; text wrapped every frame | BendGUI `DrawPanelInternal`, `DrawText`, `WrapText` | the UI's CPU share, in every scene |
| C3 | The squircle's SDF on every covered pixel | BendGUI's `fShaderCode` | the UI's GPU share at 4K; dims and shadows |
| C4 | The chat wraps every message every frame, on and off screen | `DrawChatCard`, `DrawChatOnMainWorkspace` | grows with the chat |
| C5 | Once a second the chat card hashes `scene.json` and every file of `src/` on the main thread | `AIService::ReadUndoableTurn` (`Checkpoint::Fingerprint`) | a hitch a second that grows with the project |
| C6 | Disk asked on the main thread every frame | `ProjectBuilder::IsBuiltByEditor` from `AIService::ProcessRequests` and from each row of Home's list | a stat a frame, a row |
| C7 | The overlay lists every object every Scene-view frame | `GameHost::DrawEditorOverlay` (`ListObjects`, `ReadCamera` each) | grows with the objects |
| C8 | The Inspector finds its object by a scan, twice a frame | `SceneService::ReadEntityComponents` | grows with the objects |
| C9 | An edit writes the whole `scene.json` at once on the main thread | `PersistAuthoredScene`, `SceneGame::Save` | a hitch an edit, grows with the scene |
| C10 | The map's facts are built every frame, map shown or not | `UpdateProjectFlow` | JSON a frame |
| C11 | A tab publishes its endpoint's details every frame; the shell lists a folder twice a second | `TabService::PublishEndpointDetails`, `RefreshStrip` | a process a tab |
| C12 | The Debug build itself | MSVC `/Od`, checked iterators | what the user's daily editor pays over an optimised one |

Looked fine in the reading: the Hierarchy (rows cached by `ObjectsVersion`,
only shown rows drawn, already timed), the map's and Modelling's file work
(on worker threads, on timers), the agent server (nothing is built for
`get_state` until it is asked), undo (small deltas, not copies).

## Decisions

All proposed by Claude on 2026-12-08. D4 is the user's since the same day;
the rest stand as proposed, read by the user and not objected to.

- **D1 (proposed). Measure first.** No optimisation lands before M3's
  ranking, however obvious it looks in the table above. M0 to M2 add
  instruments and a script and change no behaviour.
- **D2 (proposed). Scope: the editor outside the game's picture**, as the
  Goal lists it. The game's raster picture, physics, a project's compile
  time and the Architect's own latency have their plans and instruments;
  they are read here only where the editor's frame contains them.
- **D3 (proposed). Windows, the development machine** (Ryzen 7 9850X3D,
  RTX 5080, 3840 x 2160 at 120 Hz). The Mac waits, as it does for the tabs'
  shell and for graphics-quality.md.
- **D4 (the user, 2026-12-08: "D4 önerdiğin gibi yapalım"). Two builds are
  measured: the Debug editor**, which is the
  only one that exists on Windows and the one used every day, **and an
  optimised editor that answers the agent server**, which M1 makes. Without
  the second, a cost cannot be told from Debug's own tax, and a fix may
  chase what no optimised build pays. The cheaper choice is Debug alone.
- **D5 (proposed). Fixtures: generated projects** (objects by the hundred,
  thousand and ten thousand; a long chat; a long Home list), which give a
  curve, **and Desert Sweepers** as the real one, from a worktree of its own
  in Sands at master.
- **D6 (proposed). Targets are set at M3, on the baseline, by the user.**
  The yardstick until then: a frame at this display's rate is 8.33 ms; an
  editor nobody touches should cost close to nothing.
- **D7 (proposed). The weak GPU is not in this plan.** The machine's
  integrated Radeon would price C3 where it hurts, and its measuring is
  parked for a day the user picks (graphics-quality.md). M3 says whether the
  UI's fill is large enough on the RTX 5080 to ask for that day.
- **D8 (the user, 2026-12-10, from M3's ranking). All four groups are
  fixed, in the ranking's order, to the targets Claude proposed:** a real
  project (Desert Sweepers) under 8.33 ms of work a frame in every view in
  the daily editor; an untouched editor under 2 % of a core, and about
  nothing behind another window or minimised; the map's facts and the chat
  about 0 ms a frame while nothing in them changed; no hitch over 50 ms
  when a project opens, a build lands or an edit is saved. The groups:
  (1) the Debug build itself, (2) an untouched editor drawing for ever,
  (3) the map's facts and the chat's wrapping, (4) the rest: the Scene
  view's overlay, the hitches, the whole-scene save, Home's list.

## Milestones

### M0. Instruments

What the editor says about its own frame, in `get_state` and by a command.
Every instrument is read-only and costs nothing a frame can show when
nobody reads it.

- a. **The frame.** `get_state`'s `frame`: the last second's work and
  interval from `TimeService::ReadFrame` (median, p95, largest, mean), the
  frames over 8.3, 16.7 and 33 ms, and the process's CPU time a frame over
  every thread (`GetProcessTimes`: the driver's threads are the process's
  too) with its private bytes. In the runtime, so a player answers it.
- b. **Its parts.** A scope timer a section, nested as `RenderTiming::Pass`
  nests (a new `FrameTiming` in the runtime, the editor naming its own
  sections): the agent's events, `AIService::ProcessRequests`, the active
  scene by part (top bar, Hierarchy, Inspector, chat, the map, Modelling,
  the game's picture, the overlay), `BendGUI::EndFrame`, each service's
  `Update` (`ProjectService`, `ProjectBuilder`, `TabService`,
  `GameHost::Update`, `AssetService`), the tab's hand-over
  (`TabFrame::PresentFrame`) and the swap apart from each other.
  `editor.hierarchy.cpuMs` and `editor.modelling.cpuMs` become two of them.
- c. **BendGUI's counters.** A `FrameStats` the host reads after `EndFrame`:
  draw calls, uniform calls, buffer uploads, text strings, characters
  measured, `WrapText` calls, by layer. A BendGUI change: in the submodule,
  on a branch from project-gui's `origin/master` (repo-map.md).
- d. **The UI's GPU time.** A `GL_TIMESTAMP` at the frame's start and before
  the swap, the game's span taken off (Windows; a Mac's GL gives it no bits).
- e. **`measure_frame {"seconds", "vsync"}`**, as `measure_render` is: a
  window of its own, answered when over, with a to d over it. `"vsync":
  false` turns the swap's wait off for the window measured and puts it back.
- f. **Durations of the editor's own actions**, in their commands' answers
  and the log: `open_project` (to loaded, to the first picture, to the
  assets in), `play`, `stop`, `go_home`, an edit's save.

Verified by: `measure_frame` on Home and on a project answering every
section; the sections' sum within 5 % of the frame's work; the frame's work
with and without the instruments within noise. verify-without-hands.md
gains `frame` and `measure_frame` in the same commit.

Landed 2026-12-08 (build 1247, Debug, this machine, a window of 1280 x 716
points at 100 %), as follows, and where it differs from the list above:

- `FrameTiming` (`Contexts/Services/FrameTiming.{h,cpp}`, the runtime's,
  kept out of every header a module includes), fed by `GLBridge::SwapBuffers`
  (work, present and swap apart, the interval) beside `TimeService::NoteSwap`,
  which is unchanged: `TimeService` is read by modules' inline accessors, so
  its shape stays and no ABI moves. Each service's Update is a section named
  by its class (`ServiceLocator::UpdateAll`, now out of line: no module calls
  it). The editor names `editor: …` (agent events, the AI's requests and
  commands, input and window, the scene drawn, window chrome, pending
  commands, BendGUI's end of frame, screenshots, the agent overlay),
  `project: …` (map, map facts, game picture, chat column, modelling and its
  readings, side panel, Hierarchy, Inspector, top bar, node card, popups,
  chat) and `events`; the game's picture `game: render`, `game: gizmos and
  overlay`, `game: resolve and present`. `editor.hierarchy.cpuMs` and
  `editor.modelling.cpuMs` keep their keys; the Hierarchy is a section too.
- a. The frames over 8.3, 16.7 and 33 ms became the frames over 12.5, 25 and
  50 ms, half again a frame at 120, 60 and 30 Hz: at 120 Hz vsync puts about
  half the frames a hair over 8.33 ms (187 of 361 on Home), so "over 8.3"
  counted jitter, not frames shown twice.
- c. BendGUI's `FrameStats` (`BendGUI::LastFrameStats`, project-gui branch
  `claude/editor-performance-d18e09`): panels, panels a scroll view culled,
  text strings and their bytes, bytes measured, `WrapText` calls and their
  lines, icons, curves, layers. The GL calls themselves (draws, uniforms,
  programs bound, buffer uploads and bytes, texture uploads) are counted by
  the runtime for every section, by counting functions put in glad's table
  for a measurement's window only (they cost each call a little, so never
  outside one), which tells them apart by the editor's part rather than by
  BendGUI's layer: by layer was dropped.
- d. The GPU's time is ELAPSED time on its clock between stamps at the
  frame's start, the game's span (RenderTiming's), the hand-over and the
  swap; it holds whatever the GPU waited for the CPU inside the span, so on
  a CPU-bound frame `uiMs` is nearer the CPU's time than the GPU's work. It
  prices C3 only by how it grows with the pixels (S1 to S9 at two sizes).
- f. Open's three numbers are in its answer (`milliseconds`, to loaded) and
  in `[Timing]` lines (first picture, assets); play, stop and go_home answer
  `milliseconds`; an edit's save is a `[Timing]` line and
  `editor.timing.saveMs`, not in each of the eighteen edit commands' answers.
  All of them are `get_state`'s `editor.timing`.
- `GHOST_FRAME_TIMING=off` turns the sections, counts and stamps off, for
  the check below.

Verified 2026-12-08:

- `measure_frame` answers every section on Home and in a project (the map,
  the Scene view, the Game view playing), with BendGUI's counts and the GL
  calls a frame (Home: 13.6 draws, 158 uniform calls; the template's map:
  143 draws, 1 822 uniform calls), with `"vsync": false` too (Home: 3 287
  frames in 3 s, work median 0.49 ms, the wait put back after).
- The sections' sum against the frame's work: the work outside every
  section is 0.019 to 0.025 ms at the median, 1.8 to 2.4 % of Home's work
  (1.05 ms) and under 1.1 % of the Scene view's (2.2 ms).
- With and without (three alternating rounds each, 5 s, vsync on, the
  template project): Home's work median 1.052 / 1.056 / 1.071 ms on and
  1.138 / 1.013 / 1.052 off; the Scene view's 2.353 / 2.184 / 2.291 on and
  2.286 / 2.189 / 2.230 off. The medians of the rounds differ by 0.4 % and
  2.7 %, inside the rounds' own spread (7 % on the Scene view), and the
  "on" rounds include the GL calls counted by the measurement itself.
- The actions: the template opened (its module cached) in 103.6 ms to
  loaded and 117.7 ms to its first picture; play 0.10 ms, stop 2.8 ms,
  go_home 4.5 ms, an edit's save 0.43 ms. A new project in a new window's
  folder took 19.4 s to loaded while its build took 0.58 s: noted for S12.

Noticed while building it, for M3 (D1: nothing changed): the project's map
costs 6.1 ms of CPU a frame in Debug with the template's one object (131
draw calls, 37 curves), the process 95 % of a core while it is shown; Home
with no projects costs 0.8 to 1.0 ms in its scene for 9 draw calls.

### M1. An optimised editor that answers

`dev.py build --optimized`: the same sources at `RelWithDebInfo` with
`GHOST_AGENT_SERVER`, in a build tree and a `GE <n> - Dev` folder of its
own, opened by `dev.py open --optimized`. To settle here: the C runtime its
project modules are built against (`ProjectBuilder`, `GhostModuleToolchain`:
the export's `/MD` path exists), and whether the Architect's stub
(`GHOST_ARCHITECT_URL`, Debug only) comes with it. Only if D4 stands.

Verified by: it opens, builds and plays the template project and Desert
Sweepers, and answers `measure_frame`.

Landed 2026-12-08 (build 1247), as follows, and where it differs from the
paragraph above:

- **Release, not RelWithDebInfo.** On Windows a Release tree already keeps
  its debug information (`/Z7`, `/DEBUG`, `/OPT:REF`, `/OPT:ICF`, sands-engine.md
  E11), so RelWithDebInfo would differ from the editor that ships only by
  inlining less (`/Ob1` against `/Ob2`). The optimised editor is the shipping
  editor's compiler options with the agent server: `GHOST_OPTIMIZED_EDITOR`
  in the engine's CMakeLists, a Release tree that is a development editor
  (`GHOST_DEVELOPMENT_EDITOR`, `GHOST_DEVELOPMENT_CONFIG`): the agent server
  and the Debug test hooks, `GHOST_ENGINE_SOURCE_DIR`, the workspace and
  branch files, the move into the checkout's export folder, and its own
  folder, `GE <n> - Dev Optimized (<name>)`, whose " - Dev" gives it the
  workspace. Its tree is `ghost-engine-source/cache/optimized`; Jolt in it is
  Release's (no asserts, no debug renderer), as it ships. Windows only (D3);
  configuring it elsewhere, or not Release, is an error.
- **The C runtime of its modules is its own: `/MD` at iterator-debug level
  0.** Nothing had to change: `ProjectBuilder` already builds a module with
  the C runtime and iterator-debug level of the editor it runs in (`_DEBUG`,
  `_ITERATOR_DEBUG_LEVEL`), and `GameModule.h`'s stamp checks it as it loads.
  The template's `game.dll` built by it imports `VCRUNTIME140.dll` and carries
  `MD-idl0`. A module a Debug editor built is built again in it, as its stamp
  differs.
- **The Architect's stub comes with it.** `GHOST_ARCHITECT_URL` is read under
  `GHOST_AGENT_SERVER` (`AIService.cpp`, `MessagesUrl`), not under Debug, so it
  answers to it as a Debug editor does.
- **Its exports ship the carried player**, never its own runtime, whose server
  asks for no token: its tree builds the Windows player kit a Debug tree
  builds (`GHOST_WINDOWS_KIT_WANTED`, the Release sub-build in
  `cache/optimized/windows-x64`), and has no `ghost-engine-runtime-development`
  of its own; configuring it without that kit is an error. Not exported from
  in this milestone.
- `dev.py build --optimized` configures and builds it (stopping only an
  optimised editor of the checkout's export folder, recording nothing as the
  checkout's build, leaving the Desktop's shortcut alone), and `dev.py open
  <name> --optimized` opens a window of it. BUILD.md ("Windows") and
  CLAUDE.md say so. Its first build, the kit's included, took 2 minutes
  43 seconds on this machine.

Verified 2026-12-08 in a window of 1280 x 716 points at 100 %
(`dev.py open perfopt --optimized`): a new project from the template built in
0.55 s, played and stopped (play 0.77 ms), and `measure_frame` in its Game
view, playing, answered work 1.49 ms median (Debug: 2.35 ms), `game: render`
0.47 ms, the top bar 0.17 ms, GPU 0.58 ms. Desert Sweepers, from a worktree of
Sands at master (`C:\Dev\project-sands\.claude\worktrees\editor-perf-fixture`,
detached at `1842cf92`, the fixture M2 uses), was trusted and built in
24.8 s, its 47 meshes and 301 textures loaded, played (172 ms) and stopped;
playing in the Game view, work 5.09 ms median and p95 6.84, the game's GPU
5.17 ms, 860 draw calls a frame, 19 of 341 frames over 12.5 ms, 2.7 GB
private, the process 94 % of a core.

Noticed, for M3: a new project in a new window's folder again took 17.7 s
to loaded against a 0.55 s build, in this build as in Debug (19.4 s), so it
is not Debug's tax.

### M2. The test

`ghost-engine-source/editor-performance.py`, standard library only, as
`tabs-test.py` is: `measure` opens a window of its own (`dev.py open`, its
own data folder), makes the fixtures there while their projects are closed,
sizes the window (`set_window_size`), runs the scenarios (settle, then
`measure_frame`, three rounds, the median round kept) and writes one JSON a
run with the build, the commit, the display and what else was running;
`compare A B` prints the two side by side. It reads the process from
outside too (CPU, private bytes, the `GPU Engine` counters of its pid), and
marks a run whose machine was busy.

| # | Scenario | Varies | Asks |
|---|---|---|---|
| S1 | Home, untouched | 5, 50, 200 projects listed | C1, C6 |
| S2 | The map, untouched; with a run's picture | | C10 |
| S3 | Scene view, nothing selected | 0, 100, 1 000, 10 000 objects | C2, C7 |
| S4 | Scene view, one object selected | the same | C8 |
| S5 | Hierarchy open and scrolled | the same | the Hierarchy's own claim |
| S6 | Game view stopped; playing | template; Desert Sweepers | the editor round a run |
| S7 | Chat open; while an answer streams (the stub) | 5, 50, 500 messages | C4, C5 |
| S8 | Modelling: the objects' map; a step's card | Desert Sweepers | |
| S9 | A popup over the window: palette, Adjust, colour picker, Export | | C3 |
| S10 | Hands: orbit, a gizmo drag, a scroll, typing in a field | 1 000 objects | C2, C7, C8 |
| S11 | A hundred edits, undos and redos by command | 100, 1 000, 10 000 objects | C9 |
| S12 | Launch, open, build (cached), play, stop, go Home, quit | five times each | the durations |
| S13 | Tabs: 1, 2, 4 on Home; a project's tab behind with a run going and idle; a switch to it | | C11, tabs' open items |
| S14 | Sixty seconds untouched, from outside: in front, behind another window, minimised, a tab behind | Home; a project | C1 |
| S15 | Ten minutes of open, play, stop, Home | | memory that never comes back |
| S16 | The longest frames while a build runs, an answer streams, assets arrive | Desert Sweepers | hitches |

S1 to S9 run at 1920 x 1080 and at 3840 x 2160 pixels, in both builds; the
rest at one size.

Verified by: two runs of one build agree within 5 % on every median, or the
scenario is marked noisy with why.

Landed 2026-12-08. What it is, beyond the table:

- `measure` makes its fixtures in its window's own data folder
  (`ghost-engine-workspace/editors/perf-debug/fixtures/`, or `perf-optimized`):
  projects of the template with 0, 100, 1 000 and 10 000 cubes (each a
  MeshRenderer of `cube.obj`), chats of 5, 50 and 500 messages, and the Home
  list padded to 5, 50 or 200; their scenes and chats are written again at
  every run, as S11's edits and S7's answers are saved into them. Desert
  Sweepers is opened from `--sands` (the `editor-perf-fixture` worktree of
  M1). The Architect is a stub on loopback (`GHOST_ARCHITECT_URL`) that
  streams 240 words over 6 s; with no key in the window's folder a
  placeholder one is written, which reaches nothing but the stub.
- A measurement is a settle, then three rounds of `measure_frame` (3 s), the
  round with the median work kept and every round's work listed. Each round
  is read from outside as well: the window's processes' CPU and private
  bytes, the machine's other cores (`GetSystemTimes` less the window's), and
  through PDH in the script's own process every process's share of the GPU's
  3D engine, the window's and the others'. A round is marked `busy` when the
  others use `--busy-cores` (1) more than the machine did before the window
  opened, and `gpu shared N%` when the others hold more than `--busy-gpu`
  (10 %) of the 3D engine.
- S10's gizmo drag first finds where a press takes the gizmo
  (`focus_selection` centres the object in the part of the view the side
  panel leaves), each try undone. S12 reads the launch from the editor's own
  "First frame swapped" line. Before opening, the script deletes its own
  window's agent endpoint files whose process is gone, and counts them
  (`staleEndpointsSwept`; see "Noticed").
- `compare A B` prints each median of the two runs, marks those apart by
  more than 5 % (and 0.05), and shows the outside CPU a frame without
  holding it to the margin (`NOISY_LABELS`).
- A whole run in Debug, both sizes, takes 45 minutes.

Verified 2026-12-08, build 1247 at `fc1a31bc`, Debug:

- Two whole runs, at 11:44 and 12:31 (`ghost-engine-workspace/editor-performance/`),
  answered all sixteen scenarios with no failure, and did not agree: 114 of
  278 medians apart. Within each run the rounds agreed (S3's empty scene:
  1.25, 1.29, 1.49 ms in the first; 2.37, 2.37, 2.37 in the second), but the
  first was about half the second on light scenes (that scene: 1.29 against
  2.37 ms, the extra in `project: game picture` outside `game: render`) and
  slower on the map (16.7 against 10.6 ms) while other processes used 6 to
  15 cores. The GPU's share was not read then.
- Two runs of S1, S3 (with S4 and S5) and S9 at 1920 x 1080, at 13:22 and
  13:26, with the machine as it was (others at 2.0 and 2.2 cores, 63 % of
  the GPU's 3D engine: the engine-physics-plan editor 28 %, the main
  checkout's editor 24 %): 0 of 60 medians apart, every work median within
  3.7 % (S1's 200 projects 9.40 and 9.53 ms, S3's 10 000 objects 82.9 and
  83.1, the palette 12.9 and 13.1).
- So the script repeats; the machine does not. Marked noisy, with why:
  every scenario's numbers taken while other editors hold the GPU (up to 2x
  between machine states, the GPU's share the likely cause, not yet
  confirmed by turning it off), and the outside CPU a frame always (up to
  2x between the two short runs that agreed on work: it counts the driver's
  threads). M3's baseline is taken with the others' share of the GPU under
  10 %, which closing editors of other sessions and the user's would give,
  and is asked for first.

Noticed, for M3 (written down, nothing fixed, D1):

- `dev.py open` took about 34 s, of which about 2 s is each agent endpoint
  file left by a closed tab (`%LOCALAPPDATA%\Ghost Engine\agents`): a
  refused connection on loopback costs about 2 s on Windows. The script
  swept 5 at each run.
- In Debug, from the first whole run (not a baseline): Home with 200
  projects 9.4 to 10.1 ms of work a frame, 50 projects 3.1 to 4.1; the map
  10.6 to 16.7 ms; the chat of 500 messages 21.5 ms; the command palette
  11.8 to 13.1 ms; Modelling's objects' map 18.4 ms; the Scene view with
  1 000 objects 9.4 to 10.3 ms, half of it `game: gizmos and overlay`, and
  with 10 000 objects 83 to 85 ms; Desert Sweepers playing 22 ms of work;
  a save of 1 000 objects 67 ms and of 10 000 388 ms, an edit's round trip
  at 10 000 objects 504 ms; opening Desert Sweepers held a frame 268 ms
  with 14 frames over 50 ms; S14: a window minimised or behind another used
  23 to 46 % of a core; S15: no memory kept (870 to 868 MB over 355 loops);
  a tab switch 51 ms.
- 3840 x 2160 asked of the window gave 3840 x 2137: the desktop keeps the
  taskbar's height. The result's key says what it got.

### M3. The baseline and the ranking

The whole table, both builds, written into Results here; the suspects
confirmed or struck with their numbers; what the reading missed added; each
finding weighed by its cost and by how often a person is in that state.
Then this plan stops for the user: which findings are worth fixing, to what
targets (D6), in what order.

Done 2026-12-10; the numbers, the ranking and what was struck are in
Results below. It stopped there for the user.

### M4. Improvements

One change a finding, each its own commit, in D8's order: (1) the daily
editor's build, which is a choice before it is a change (an optimised build
that answers the agent server as the daily one, or Debug made lighter:
inlining, no checked iterators); (2) drawing only when something changed
or moves, and not at all while unseen; (3) the map's facts and the chat's
wrapped text kept until they change; (4) the rest. Each is accepted on its
scenarios' numbers before and after, alternating, as Acceptance says.

**M4 (1), the daily editor's build.** The user chose the optimised build as
the daily one, with Debug kept for the debugger (2026-12-10, "1 ile başla,
önerdiğin gibi"). On Windows the names were swapped rather than the
defaults alone, so that everything that finds the development editor by its
folder (the Desktop's shortcut, `tabs-test.py`, `shared-folder-test.py`,
the skills) gets the optimised one unchanged:

- `dev.py build` builds `cache/optimized` (Release, `GHOST_OPTIMIZED_EDITOR`)
  into "GE <n> - Dev", records it as the checkout's build and keeps the
  Desktop's shortcut; `build --debug` builds `cache/ghost-engine` into
  "GE <n> - Dev Debug", recording nothing. `run` and `open` take `--debug`;
  `--optimized` is gone. `editor-performance.py measure` measures the daily
  build, and `--debug` the other.
- CMakeLists gives the Debug tree's executable and folder the " Debug" word
  and the optimised tree's the plain name; bump-version numbers both as
  before, the " - Dev" marker in both giving each the checkout's workspace.
- The Mac is unchanged: its development build is still Debug.
- CLAUDE.md, BUILD.md and verify-without-hands.md say so.

Its numbers are M3's two builds: the target for a real project (Desert
Sweepers under 8.33 ms in every view) is met by the optimised build, 1.5 to
2.5 ms stopped and playing, its worst view (Modelling's objects' map) 1.5 to
2.1 ms.

Verified 2026-12-10, build 1256: `dev.py build` made
"GE 1256 - Dev (editor-performance-d18e09)", whose runtime imports
`VCRUNTIME140.dll`, and recorded it; `build --debug` made
"GE 1256 - Dev Debug (…)", importing `VCRUNTIME140D.dll` and `ucrtbased.dll`.
A window of the daily build (`dev.py open perfdaily --project`) opened,
trusted, built and played Desert Sweepers, 3.15 ms of work a frame; a window
of the Debug one (`open --debug`) answered. `shared-folder-test.py` passed on
the daily build (16 projects, four editors closed with 0). `tabs-test.py`
passed 44 of 45 on it, twice: "Ctrl+W closes the tab in front, with exit
code 0" found the tab still running 1.5 s after (exit 259). The Debug build
fails that check the same way (with nine more of its timing checks), so it
is not this change's; it is left for the tabs' plan. Both tests take
`--debug` now.

**M4 (2), drawing only when something changed.** An untouched window drew
at the display's rate for ever, in the shell and the tab in front alike
(M3's second finding). Now the main loop decides after every frame how
long to wait for an event before the next
(`ApplicationContextController::SecondsToWait`):

- At once while something works in the editor (`TabService::WorkingReason`):
  its first five seconds, an agent's request in the last five or its lock,
  a run, an AI turn, a build, an export, a recording, a mesh or texture
  still loading, a command still waiting on a later frame for its answer
  (`CommandRegistry::WaitingCount`, which covers `measure_frame`,
  `capture_frames` and every command that answers later), a tab's reply
  or request.
- At once for a second after the user's touch (`WindowService::NoteUserInput`:
  the window's own pointer, buttons, keys, characters, wheel, focus,
  minimising and size, and a tab's link: an event, or the window it is told
  changing), while a button is held, and for a frame after anything drawn
  asked for one (`WindowService::KeepDrawing`: the map's opening and
  closing transition, the dashes of a running edge).
- Otherwise up to 2 s, or to the caret's half-second beat while a text
  field has it in a window with the keyboard. A minimised window and a tab
  behind wait the 2 s whatever their focus.

What wakes a loop asleep: the agent server and the tabs' channel and worker
(`WakeMainLoop`, as before), `AtmosphereBuilder` when a sky is built, and
the other side of a tab's link: TabLink version 2 carries each side's
window handle, and the shell posts a tab an empty message when the window
it tells it changed or it queues an event, a tab the shell when it hands
over a frame (`TabLink::WakeOtherSide`, `PostMessageW(WM_NULL)`). The
system's repeats of a pointer that did not move are not a touch.
`get_state` says why: `window.touches` counts the touches by where they
came from and `window.secondsSinceTouch` says when the last was;
`tabs.framesByPace` counts the frames by why each came. No game module
sees any of it (`WindowService`'s and `CommandRegistry`'s new functions
are not virtual, their state beside the classes), so no ABI moved.

S14's own reading had to change with it: it now asks the window for its
processes before its wait, which is 7 s (`--untouched-settle`), past the
five an agent's request keeps an editor working; asked after, the shell
drew at full pace for the first five of the sixty seconds, which read as
2 to 6 % of a core.

Verified 2026-12-10, build 1256, the optimised build, alternating not
needed for a change this size (before is M3's run of the same day, the
machine as busy): S14, % of a core, shell and front tab together, before
(M3, two runs) and after:

| S14 | Before | After |
|---|---|---|
| Home in front; behind another window; minimised | 22.5 / 18.0; 21.6 / 23.1; 15.0 / 19.9 | 1.75; 1.43; 1.15 |
| Home, a tab behind another | not measured | 1.51 |
| Scene view in front; behind; minimised | 22.8 / 27.0; 22.7 / 29.3; 18.0 / 24.6 | 0.91; 1.07; 0.94 |
| Scene view, a tab behind another | not measured | 1.64 |

The GPU's 3D engine for the window went from 7 to 15 % to 0.02 to 0.35 %.
What is left, about 1 % minimised, is no loop: a tab draws a frame every
2.0 s exactly (its frame counter read from its link, no request), the
shell wakes about once a second, and the rest is spread thin over the
processes' other threads. A shell's pointer move woke a sleeping tab at
once: 54 frames in the next half second, 52 in the 2.5 s after.
`tabs-test.py` passed 45 of 45, its Ctrl+W check among them this time, an
idle tab behind at 0.62 % of a core and the shell at 120 frames a second
under a hung tab; `shared-folder-test.py` passed. S1 to S9 against M3
moved both ways and by more than the change can: while an agent measures,
the editor draws every frame as before, and a frame's new work is a few
atomics and a counter. S3's empty scene at 1920x1080 read 0.56 ms of work
in one run and 1.57 ms in the next, the same build minutes apart, Desert
Sweepers' GPU frame 4.0 ms against M3's 9.0, S6's template twice M3's at
1920x1080 and the same at 3840x2160: M3's unexplained noise, not this
change. An A/B in alternating rounds is owed before the plan's end (M5).

S7 found a crash on master, fixed on its own (243fabd8): the chat card
asks for the Architect's latest checkpoint every frame, and a checkpoint
folder with no manifest yet (one being taken as a turn begins) threw.

**M4 (3), the map's facts and the chat kept until they change.** The map's
facts (C10) were worked out every frame, twice while the map was drawn,
the Modelling nodes' list copied whole each time. Now
`UpdateProjectFlow` works them out again only when due: a cheap key of
what they are read from (`ProjectFlowKey`: the project, the chat's length,
what the map shows, the Modelling panel's list and presses, the objects
being changed, the workers' readings landing, the Architect, the builder,
the game's run, the export) changed, or they are a second old, or, while
a node works, every frame a map is drawn and a quarter of a second while
none is. A command and `get_state` ask for them fresh
(`UpdateProjectFlow(true)`), so an agent reads them current. The
Modelling list is read in place. `get_state`'s `flow.facts` counts how
often they were built and asked for.

The chat (C4) copied the whole history and wrapped every message every
frame. Now each item's wrap is kept by its id with the text it was made
from (`ChatWrap`), made again only when the text or the width changes,
the history read in place under its lock, and only the items the list
shows are drawn (every one while the left button is down: a press away
from a selected text clears it in that text's own call).
`editor.architect.chatWraps` says how many were made and drawn. The
other chat column (`DrawChatOnMainWorkspace`) is unreachable
(`isChatPanelVisible` is never set) and was left.

Verified 2026-12-10, optimised build 1256, `project: map facts` and
`project: chat` a frame (ms), M3 and after:

| Scenario | Map facts | Chat | Work (median) |
|---|---|---|---|
| S6 Desert Sweepers stopped, 1920 / 3840 | 0.253 / 0.241 → 0.010 / 0.007 | | 1.77 / 1.83 → 1.50 / 1.57 |
| S6 Desert Sweepers playing, 1920 / 3840 | 0.236 / 0.241 → 0.015 / 0.016 | | 2.51 / 3.10 → 2.05 / 2.26 |
| S2 the map, 1920 / 3840 | 0.050 / 0.098 → 0.004 / 0.003 | | |
| S2 the map with a run's picture | 0.055 / 0.106 → 0.044 / 0.049 (a map drawn while a node works: every frame) | | |
| S7 chat of 5, 1920 / 3840 | 0.061 → 0.006 | 0.100 / 0.287 → 0.078 / 0.190 | |
| S7 chat of 50, 1920 / 3840 | | 0.426 / 0.586 → 0.128 / 0.197 | 1.12 / 1.24 → 0.64 / 0.77 |
| S7 chat of 500, 1920 / 3840 | | 2.973 / 3.825 → 0.177 / 0.277 | 3.39 / 3.75 → 0.73 / 0.86 |
| S7 chat of 500 streaming, 1920 / 3840 | | 3.138 / 4.836 → 0.195 / 0.284 | 3.64 / 5.59 → 0.84 / 0.87 |

The chat no longer grows with its length (5 to 500 messages: 0.08 to 0.18
ms at 1920). In a window of its own, Chat 500 wrapped its 500 messages
once and then none, drawing 4 items (its messages are paragraphs);
its screenshot shows the list at its bottom as before. Desert Sweepers'
map drew its 17 Modelling objects, the build waiting on trust and the
project's own nodes. `tabs-test.py` 45 of 45, `shared-folder-test.py`
passed. Two runs of S2, S6 and S7 agreed on every section above.

**M4 (4), the rest.** Four findings, fixed or measured:

- The Scene view's overlay (C7). `GameHost::DrawEditorOverlay` listed every
  object a frame to find the cameras it draws. It keeps their names now
  (`g_overlayCameras`, GameHost.cpp's own, so no game header moves) and
  lists again only when the game changes, its objects' version changes
  (`SceneService::WriteAuthoredComponents` now counts a Camera added or
  taken away as a change of the objects), or a second has passed; each
  frame it reads only those cameras.
- Home's list (C6). A row outside the list's scroll is not drawn, its
  place kept in `get_state`'s rows with `"shown": false`; whether a row's
  project can open is asked of the disk at most every two seconds a row
  (`openableRows`). `AIService::ProcessRequests` no longer asks the disk
  whether a project is built while none is open.
- The save (C9) is 22 to 27 ms in the daily (optimised) build at 10 000
  objects (M3's S11), under the 50 ms target since M4 (1); Debug's 357 ms
  is the debugger's build's only. Left as it is.
- The hitches (S16). `measure_frame` now answers the window's five longest
  frames by their work, a frame held past a second included, with their
  sections and the main thread's CPU (`longestFrames`,
  `framesWorkOver50Ms`): M3's S16 left a frame over a second out as a wait,
  so it never showed the frame a game loads in, and its Desert Sweepers
  open measured ten seconds of a forty-second compile, whose long frames
  were the compilers taking the cores (`events` and `BendGUI end of frame`
  at 55 to 80 ms). S16 now opens Desert Sweepers once first, so it times
  the open of a built project, the one met daily. A sampler of the main
  thread's stacks (dbghelp, a few milliseconds a sample) found the rest:
  - The first picture of a scene. Its clouds' noises waited for the GPU
    (`glFinish`, up to 40 ms; now not), and each embedded image asked for
    was copied for its decoder (`TextureJob::encoded` now shares
    AssetService's bytes). Desert Sweepers' first map picture went from
    about 200 ms to 107. What is left there is its heightfield's first
    copy (about 55 ms in `SceneRenderer::HeightfieldCopyOf`) and the
    driver.
  - **Not met:** the frame a game loads in. Desert Sweepers' is 1.65 s,
    `SandsGame::Load` itself: its dunes (60 %, `MakeDunes`, the terrain)
    and its music (30 %, `MakeSounds`) are made on the main thread. That
    is project-sands' code.
  - **Not met:** the first frame of a new renderer, each build that lands:
    78.5 ms at 1 000 objects (`game: render` 57), its programs linked
    (about 30 ms), its 4 096 x 4 096 shadow map made (about 18 ms) and its
    lamps' shadows. Meeting 50 ms asks for a renderer, or its programs and
    targets, that outlive the game they were made for, or for their
    making spread over frames.

Verified 2026-12-10, optimised build 1256, work a frame (ms), M3 and
after:

| Scenario | M3 | M4 (4) |
|---|---|---|
| S3 `game: gizmos and overlay`, 1 000 / 10 000 objects, 1920 | 0.178 / 1.690 | 0.007 / 0.023 |
| S3 the same at 3840 | 0.212 / 1.673 | 0.006 / 0.021 |
| S3 work, 10 000 objects, 1920 / 3840 | 3.16 / 3.20 | 2.22 / 2.34 |
| S1 `editor: scene home`, 5 / 50 / 200 projects, 1920 | 1.15 / 1.62 / 5.19 | 0.55 / 0.90 / 0.93 |
| S1 the same at 3840 | 0.34 / 1.69 / 5.61 | 0.10 / 0.72 / 0.75 |
| S16 a build lands (1 000 objects), longest frame | 78 / 83 (98 at M4 (3)) | 78.5 |
| S16 Desert Sweepers opens, built: its load; its first map picture | (not seen) | 1 652; 107 |
| S16 an answer streams (chat of 50), longest frame | 9.7 / 42 | 12.7 |

S3's work at 0 to 1 000 objects read 1.3 to 1.7 ms against M3's 0.56 to
1.07: M3's noise, every section of the frame moving together (two runs of
M4 (1)'s one commit read 0.56 and 1.57 at 0 objects); M5 owes the
alternating A/B. `tabs-test.py` 45 of 45, `shared-folder-test.py` passed.

### M5. The guard

`editor-performance.py check` against the kept baseline of this machine,
failing on a median that worsened past a margin M3's noise sets; when it
runs (asked for, or by `merge_all.py --verify` when the editor's or
BendGUI's sources changed) is decided with M4's last change.

**Landed** (2026-12-10). `editor-performance.py check` measures S2, S3,
S6, S7 and S14 at 1920 x 1080 in three launches of a window of its own
(`--launches`), keeps each row's lowest launch, and compares it with this
machine's kept baseline (the main checkout's `ghost-engine-workspace/
editor-performance/baseline-<machine>-<build>.json`, which every
worktree's check reads, since 2026-12-15; the first check, or `--keep`, makes it,
and a check without `--sands` takes the Sands checkout it names). A
row is worse past a share of its baseline with a floor: work median 25 %
and 0.25 ms, draw calls 10 % and 2, an edit or a save 25 % and 2 ms. A
window's share of a core is held to D8's 2 % instead of the baseline.
It exits 0, 1 (a row worse) or 2 (the display off or asleep: Windows
then draws on a 1424 x 725 stand-in screen at about 258 ms a frame, so
`measure` stops on that too, `require_awake_display`). It takes about 25
minutes. When it runs is the user's choice of 2026-12-10, "istenince +
merge adımına --verify ile": when asked for, and as a step of
project-workflow's `merge_all.py --verify`, after the engine's build and
only when what that build reads changed (project-workflow `1c3a07f`, on a
branch of this plan's name; a pass is written down as
`engine-performance` in `verified_trees`).

What M3 had called noise was mostly one thing. NVIDIA's OpenGL driver
runs a worker thread of its own ("threaded optimization", in
`nvoglv64.dll`) by its own judgement. While it runs it spins about 570
million cycles a second and a light frame's work is about 2.5x (S3 with
no objects: 1.45 ms against 0.47), steady for minutes; a stretch of
frames without the display's wait turns it off, and it stays off. A
probe of the threads' start addresses and cycles (`QueryThreadCycleTime`)
showed it the top thread while slow and gone after a free run, with the
work falling from 1.446 to 0.465 ms. The timer's resolution, the window
in front or behind, the agent's environment and the outside readings
changed nothing. So every round of a check draws two seconds without
vsync first (`--free-warmup`, which `measure` takes too), and records the
driver threads' cycles in the measured tab (`glDriverThreadMcycles`, the
shell's left out; "gl driver threaded" past 100 million a second). A
check run before that (13:30) had its launches disagree by 3 % to 600 %
(S7's chat 1.5 against 0.6 ms); with it, a second check against the
baseline kept at 14:11 (build 1256, `fd5960cf`) had every work row within
its margin, most within 10 to 25 %: the map 1.082 → 1.113 ms, no
objects 0.399 → 0.447, a chat of five 0.505 → 0.624, Desert Sweepers
stopped 1.385 → 1.534; draw calls the same but for Desert Sweepers
playing (607 → 593, the game's own run). Its two failures were S14's
share of a core (0.23 → 1.33 %, 1.17 → 2.34 %) on a machine whose
others used two cores, launches from 0.23 to 2.66 %: hence D8's absolute
2 % for that row.

Looking at why an idle window took 1.3 to 2.3 % of a core found two
threads polling: httplib's listen loop asks the socket for a connection
with a timeout and checks for `stop()` between asks, every millisecond
on Windows by default, in the agent server and in the tabs' channel.
Each now asks every 100 ms (`set_idle_interval`, `AgentServer::Bind`,
`TabService::StartChannel`); a connection still wakes it at once, and
only `stop()` waits up to the interval. Those two threads went from 4.8
million cycles a second each to 0.75; S14's eight states measured 0.81
to 1.46 % of a core afterwards (Home in front 0.83, a project's Scene
view a tab behind 1.28), against 1.33 to 2.27 % that afternoon on a
busier machine (others 1.1 to 2.8 cores, then 0.3). Quitting is
unchanged (S12 0.175 s against 0.169). `tabs-test.py` 45/45 and
`shared-folder-test.py` pass.

A third check with the polling change (16:11, against the same baseline)
passed, exit 0: every work row within its margin, most within 0.1 ms (the
map 1.082 → 1.069 ms, Desert Sweepers playing 2.032 → 2.023, no objects
0.399 → 0.515, a chat of five 0.505 → 0.614); the launches of a row
agreed within about 10 %. S14's lowest launches were 0.08 to 1.17 % of a
core; one launch of one state read 2.58 %, which is why the lowest of
three is kept.

Left for the user: why the editor's frames cost 2.5x while the driver's
thread runs is not found. A guess to test is the frame's GL reads that
wait on the driver (`glGet*`, a query read back): with the thread on,
each waits for it. A change of its own, outside M5.

### M6. The driver's thread

Why a frame's work is 2.5x while NVIDIA's threaded optimization runs (M5),
asked for by the user on 2026-12-10 after M5's merge.

**Found** (2026-12-10, build 1260, the empty project `objects-0` in its
Scene view at 1920 x 1080, a window of its own). The slow mode comes
every launch and goes after two seconds without vsync: work 1.46 ms
against 0.48 three times out of three, with the driver's worker thread
at about 570 million cycles a second, then 0.3. Two readings found where
the time goes:

- The main thread's stacks, sampled through a measurement: in the slow
  mode most samples wait inside `nvoglv64.dll` (`WaitForSingleObjectEx`
  and a `GetExitCodeThread` spin) on calls that ASK the GL something,
  `GameRenderTarget::Begin`'s `glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING)`
  alone 30 % of the busy samples. In the fast mode no such wait shows.
- Each call that asks, counted and timed where it is called from (a
  probe in `FrameTiming`'s GL hooks, not kept): 171 a frame, 151 of them
  in the game's render. In the slow mode they take 1.148 ms of the
  frame's 1.317; in the fast mode 0.019. The first of a frame takes
  0.535 ms (`GameRenderTarget::Begin`): it waits for the driver's thread
  to carry out everything the editor's UI queued before it. Then
  `SunShadowMap::BeginCasters` 0.090 (12), `DrawContactShadows` 0.084
  (17), the top bar's and the agent overlay's 7 in BendGUI 0.183,
  `LightTarget::Begin` 0.067 (5), `DrawPost` 0.048 (43, uniform
  locations), `DrawLampShadows` 0.034 (9), `SceneRenderer::Render`
  0.029 (19).

So the slowdown is the waits, not the work: with the threaded mode on,
every `glGet*`, `glIsEnabled`, `glCheckFramebufferStatus` and
`glGetUniformLocation` in a frame stops the main thread until the
driver's thread has caught up. A frame that asks nothing would hand its
calls over and go on; the driver's thread would then do the GL's work
beside it, which could make the threaded mode faster than the other.
`measure_frame`'s `glCalls` now counts them (`stateReads`), in the frame
and in each section.

**Landed** (2026-12-11, the user's "evet, bu dalda başla"). The reads
are hundreds of call sites (save a binding, put it back; a uniform's
location by name), in the runtime, BendGUI and a game's own code, so
they are answered in one place instead: `GLStateShadow`
(`Runtime/Infrastructure/GLStateShadow.h`), installed in glad's table
by `GLBridge::Initialize` right after glad loads. glad.c is compiled
into the runtime alone, so every image calls the GL through that table.
The calls that set what it keeps are passed on and remembered: the
framebuffer, program, vertex array, renderbuffer, buffer and texture
bindings, the active unit, viewport, scissor, clear colour, masks, depth
and blend functions, pixel alignment and every `glEnable`'d switch. The
calls that ask are answered from it, and passed on only for what it does
not know yet. It also keeps context constants (`GL_MAX_*`), uniform
locations by program (forgotten when it is linked or deleted), and a
framebuffer's completeness, attachments and samples. Those last are kept
for the epochs they were asked in: storage (a texture's or a
renderbuffer's, or a deletion) and the framebuffer's own attachments;
attaching the same object again is no change (LightTarget re-attaches
every frame). A deletion unbinds as the GL does. Only the main thread
is shadowed; the warm-up's threads pass through. `GHOST_GL_SHADOW=off`
passes everything through, `=check` asks the driver as well and logs a
difference. `stateReads` now counts only what reached the driver.

Verified:
- In `check` mode, an empty project's Scene view, Play, the Game view
  and Home logged no difference. So did 17 states (Home; the map,
  Scene, a selection and Game view of 100 and 1000 objects, a chat of
  50 and Desert Sweepers) at 1600 x 900.
- Those 17 screenshots were the same, pixel for pixel, with the shadow
  `off`, `check` and on. The one exception is Desert Sweepers' Game
  view, which differs between two `off` runs as much (the game moves).
- `tabs-test.py` 45/45, `shared-folder-test.py` passed.
- Reads reaching the driver: 171 a frame → 9 (the measurement's own
  timer queries).
- The empty project's frame while the driver's thread runs:
  1.46 → 0.20 ms. That is less than the 0.48 without the thread: with
  nothing asked, the driver's thread does the GL's work beside the main
  thread.

`editor-performance.py measure` of S2, S3 to S5, S6, S7 and S14 at
1920 x 1080 (build 1260), the shadow on, then off. "T" marks a
measurement with the driver's thread running; the driver turned it off
during the first run and kept it on through the second:

| Scenario | Shadow on, ms | Shadow off, ms |
|---|---|---|
| S2 map | 0.595 T | 1.944 T |
| S2 map with a run's picture | 0.702 T | 2.033 T |
| S3 0 objects | 0.208 T | 2.251 T |
| S4 0 objects, one selected | 0.488 | 2.382 T |
| S3 100 objects | 0.471 | 1.265 T |
| S3 1000 objects | 0.545 | 1.335 T |
| S3 10 000 objects | 1.345 | 1.936 T |
| S6 template, stopped | 0.344 | 0.366 |
| S6 Desert Sweepers, stopped | 1.349 | 1.405 |
| S6 Desert Sweepers, playing | 1.970 | 1.978 |
| S7 chat of 5 | 0.486 | 0.579 |
| S7 chat of 500 | 0.594 | 0.614 |

Without the driver's thread the two are the same within the noise:
the shadow costs nothing where the reads cost little. With it, the 2.5x
is gone. S14's idle shares of a core were 0.5 to 0.9 % in both, but
for one state of the first run: Home in a tab behind another, at
9.5 % (1.0 off). The day before, without the shadow, one launch of that
state read 36 %. An idle tab behind sometimes stays awake: a finding of
its own, not this change's.

### M7. The two hitches

M4 (4) left two frames over D8's 50 ms; the user asked to look at them
(2026-12-11, "kalan iki takılmaya bakalım"). Measured on build 1261
(master at `70f7a79d`), optimised, in a window of its own, with
`measure_frame`'s `longestFrames` and a sampler of the main thread's
stacks (a sample every 4 ms or so, which slows the thread by about a
quarter; the shares below are the sampler's, the totals
`measure_frame`'s).

**(1) Desert Sweepers opens: one frame of 1 643 ms** (Sands at
origin/master `43385325`, built, opened from Home). Its sections:
`editor: scene project` 1 573 ms, of which the game's first picture
(`game: render`) is 60, and `GameHost` 64, the physics world's first
`SyncIn` (Jolt building the mesh shapes). The rest, about 1.5 s, is
`SandsGame::Load`, project-sands' code, all of it on the main thread:

| Part of `SandsGame::Load` | Share | About |
|---|---|---|
| `MakeDunes`: `Simulation::BuildTerrain` (the `Terrain` made from the world's seed: its megadunes 32 %, `FillToRepose`, `KeepCornersAtRest`; the field's `SetGround`), the road openings, the heightfield's first `WriteGround` | 60 % | 0.9 s |
| `MakeSounds`: every sound synthesised, three pieces of music (`sounds::Music`, 0, 1 and 2) 88 % of it | 30 % | 0.45 s |
| `LaySand` (`WriteSand`, `WriteGround`) | 8 % | 0.12 s |
| `MakeClerks` (a rig read at once) | 1 % | 0.02 s |

The world and the music are the same at every open: made from
constants (`Simulation::WorldSeed`, the scene's pads; the synthesiser's
notes).

**(2) A build lands: one frame of 77 to 130 ms** (1 000 objects, the
template's `Game.cpp` touched, `trust_code`; seven runs). M4 (4) read
78.5; the spread is the driver's, and with `GHOST_GL_SHADOW=off` it read
99 to 130, so M6 did not raise it. Of a 105 ms frame (four sampled):

| Part | About |
|---|---|
| The new renderer's programs linked (`SceneRenderer::EnsureResources`, `GLProgram::LinkProgram`; the driver) | 48 ms |
| Its sun's 4 096 x 4 096 shadow map made (`SunShadowMap::Initialize`, its program among the 48) | 17 ms |
| The module opened (`LoadLibrary`, 10 ms) and its scene parsed and applied (`SceneGame::Load`, 10 ms) | 24 ms |
| The first shadow, contact shadow and lamp passes | 15 ms |

Every one of these is made again for the same window at each build:
the GL context outlives the module, and the programs' sources do not
change with a game's code.

**Options, for the user to choose** (nothing changed yet):

- Engine (2), meets 50 ms most times:
  - E1. `GLProgram` keeps every program it links for the window's life,
    keyed by its sources, and a renderer takes a kept one instead of
    linking it again; renderers stop deleting them. About 35 to 50 ms
    off each build after the first; also the 60 ms of Sands' first
    picture after its first open. Small to medium: `GLProgram`,
    `SceneRenderer`'s and `SunShadowMap`'s making and freeing; no module
    ABI change, since they are the runtime's.
  - E2. The sun's shadow map (and the renderer's other fixed-size
    targets) kept the same way. About 10 to 15 ms more. Small, after E1.
- Sands (1), project-sands' code, a branch in its own repository:
  - S1. The three pieces of music synthesised on a worker thread from
    `Load` (they are pure functions of constants), their clips handed to
    `AudioService` on the main thread when done; music begins later in a
    run anyway. About 0.4 s off. Small, if `sounds::Music` reads no
    shared state.
  - S2. The terrain made once and kept: `Terrain`'s samples written to
    the project's work folder, keyed by the seed, the pads and a version
    of the terrain's code, and read back (a file of a few megabytes).
    About 0.7 s off. Medium: the key must change whenever the dunes'
    code does, or an old world is read.
  - S3. Both on workers at once, joined before the first `Update`: the
    frame becomes the longer of the two, about 0.9 s, with no file kept.
    Small to medium.
  - S4. Only a load spread over frames meets 50 ms: the engine lets a
    game say it is still loading, the editor and a player draw their
    splash meanwhile, and Sands makes its world over several frames or
    on workers. Large: `IGame` and the module ABI, the editor's open,
    the player's splash, and Sands' `Load`.

**E1 and E2 landed** (2026-12-11, the user's "E1 ve E2 ile başla, S3'ü
sonra yaparız"; S3 is next, in project-sands).
- E1: `GLProgram::ReleaseProgram` is what every renderer here calls in
  place of `glDeleteProgram` (SkinningPass, which links its own, aside).
  A program `LinkProgram` or `LinkComputeProgram` linked whole is kept,
  keyed by its label and its stages' sources, and the next link of that
  key takes it back with no work. One owner at a time; it keeps the
  uniforms its last owner set. `EndWarmUp` deletes the kept ones before
  the window goes, and any released after that is deleted at once.
- E2: `GLKeep` (`Runtime/Infrastructure/GLKeep.h`) keeps the other GL
  objects of a renderer by a key the owner names, for five seconds:
  `SunShadowMap` keeps its depth texture, framebuffer and sampler under
  its size. `GameHost::Update` lets go of a set no game took (a project
  closed for Home does not hold 256 MB), and `EndWarmUp` of every set.

Verified, optimised, 1 000 objects, the project open in the Scene view,
`Game.cpp` touched and `build` and `trust_code` run (a build landing on
an open project, six rounds each):

| | Longest frame | Its `game: render` |
|---|---|---|
| master (build 1261) | 78 to 105 ms | 53 to 80 ms |
| E1 and E2 | 27 to 33 ms | 4 to 9 ms |

What is left is the module opened and its scene parsed (about 20 ms).
Opened from Home first, then trusted (S16's order), it read 36 to 67
ms: the shadow map kept from the last game had been let go after five
seconds, and the new framebuffers' completeness waits for the driver's
thread (`glCheckFramebufferStatus`, 9 to 19 ms).
- The pictures are the same: the Scene and Game views shot in a fresh
  process and again after a build landed (kept programs and shadow map)
  differ in no pixel past the threshold for 1 000 objects. For Desert
  Sweepers the Scene view's largest difference is 1, and the Game view
  has 2 pixels of 4, its own motion.
- `tabs-test.py` passed with no failures; `shared-folder-test.py`
  passed. Every process closed with exit code 0.

**S3 landed in project-sands** (2026-12-11, the user's "S3'e başla"), on
its branch `claude/load-workers` (`8360d1cd`). `SandsGame::Load`
synthesises every sound on a thread from its start and makes the
terrain on another once the scene has given the pads; the main thread
waits only when it needs each. The Core owns no thread:
`Simulation::BuildTerrain` is `MakeTerrain` (on any thread) and
`UseTerrain`. Verified in one window of this engine (E1 and E2 in),
Home then open, four opens each:
- The open frame went from 1 610 to 1 776 ms (Sands master
  `43385325`) to 1 185 to 1 259 ms.
- The Scene view is the same as master's, pixel for pixel.
- Play's audio peaks are alike.
- Sands' `tests/run.py`: 455 tests, none failed.

What is left (about 1.2 s) is the terrain the main thread waits for
(about 0.7 s), what is laid after it (`SetGround`, the road, `LaySand`,
about 0.35 s) and the physics' first step. The first open in a process
costs about 2 s more: the wind's dunes are made once in a process
(`WindDunesFor`). Only S4, a load spread over frames, meets 50 ms.

## Results

**The baseline** (M3), build 1256 at `1a18fda8` (origin's master of
2026-12-09 merged into this branch), four whole runs of
`editor-performance.py measure` alternating the builds: Debug at 21:56 and
23:21 on 2026-12-09, optimised at 22:41 and 00:07. Desert Sweepers from
Sands' master at `ae6bdea1` (177 authored objects). The machine was shared,
on the user's word ("Şimdi ölç, işaretle"): other sessions' editors held
33 to 89 % of the GPU's 3D engine at the runs' starts, and Blender 3 to
9 cores; every number is marked as such in its JSON
(`ghost-engine-workspace/editor-performance/2026-12-09_*-1256.json`,
`2026-12-10_00-07-03-optimized-1256.json`, not committed).

Each cell gives the two runs, "first / second"; milliseconds of the main
thread's work a frame (median) unless the measure says otherwise; 1920 x 1080
pixels. A frame at this display's rate is 8.33 ms.

| # | State | Debug | Optimised |
|---|---|---|---|
| S1 | Home, 5 / 50 / 200 projects | 2.24 / 0.95; 2.81 / 2.85; 9.14 / 9.42 | 0.98 / 1.19; 1.54 / 1.70; 4.62 / 5.06 |
| S2 | The map | 10.8 / 10.6 | 1.40 / 0.94 |
| S3 | Scene view, 0 objects | 1.42 / 2.43 | 0.56 / 0.56 |
| S3 | Scene view, 100 objects | 2.44 / 3.03 | 0.62 / 0.66 |
| S3 | Scene view, 1 000 objects | 9.61 / 10.3 | 0.81 / 0.84 |
| S3 | Scene view, 10 000 objects | 82.6 / 84.7 | 3.10 / 3.16 |
| S4 | One selected, 0 / 1 000 / 10 000 objects | 1.81 / 2.75; 10.1 / 11.0; 82.4 / 82.3 | 0.71 / 0.67; 1.01 / 1.01; 3.29 / 3.33 |
| S5 | Hierarchy scrolled, 1 000 / 10 000 | 9.84 / 10.4; 81.2 / 80.3 | 0.81 / 0.91; 3.07 / 3.11 |
| S6 | Template, stopped / playing | 1.37 / 2.24; 1.44 / 2.27 | 0.56 / 0.54; 0.58 / 0.56 |
| S6 | Desert Sweepers, stopped | 10.1 / 11.4 | 1.66 / 1.77 |
| S6 | Desert Sweepers, playing | 17.5 / 17.8 | 2.24 / 2.51 |
| S7 | Chat of 5 / 50 / 500 | 2.10 / 2.09; 4.00 / 4.09; 22.6 / 22.6 | 0.67 / 0.69; 0.96 / 1.12; 3.32 / 3.39 |
| S7 | The same while an answer streams | 2.50 / 2.46; 4.12 / 4.12; 22.9 / 22.7 | 0.74 / 0.73; 0.97 / 1.02; 3.37 / 3.64 |
| S8 | Modelling: objects' map; a step's card | 18.2 / 18.0; 16.4 / 15.8 | 1.53 / 1.49; 1.52 / 1.42 |
| S9 | Command palette; Adjust with a colour picker | 12.5 / 12.4; 3.54 / 3.57 | 1.39 / 1.29; 0.69 / 0.59 |
| S9 | Export; Home's settings | 1.50 / 1.52; 1.21 / 1.23 | 0.58 / 0.54; 0.56 / 0.59 |
| S10 | Hands at 1 000 objects: orbit, gizmo drag, Hierarchy scroll, typing | 9.2 to 10.0 | 0.84 to 1.26 |
| S11 | Edit round trip, 100 / 1 000 / 10 000 objects | 21.6 / 21.0; 54.1 / 55.0; 457 / 488 | 15.8 / 15.2; 10.7 / 17.0; 40.8 / 42.4 |
| S11 | Its save, the same | 3.74 / 3.83; 34.1 / 35.7; 357 / 365 | 0.49 / 0.77; 4.63 / 3.95; 22.4 / 26.8 |
| S12 | Launch s; first frame; open to loaded | 1.22 / 1.26; 579 / 669; 1 204 / 1 272 | 1.20 / 1.22; 512 / 611; 386 / 443 |
| S12 | Play; Stop; go Home; quit s | 0.19 / 0.31; 3.66 / 4.17; 4.37 / 4.71; 0.17 / 0.18 | 0.03 / 0.07; 0.71 / 0.94; 3.22 / 7.58; 0.17 / 0.17 |
| S13 | 1 / 2 / 4 tabs on Home; a switch's round trip | 0.87 / 0.83; 0.89 / 0.84; 0.82 / 1.62; 41.7 / 31.6 | 0.39 / 0.41; 0.45 / 0.44; 0.43 / 0.78; 41.4 / 45.2 |
| S14 | Untouched 60 s, % of a core: Home; Scene view (shell + front tab) | 28.8 / 28.3; 45.8 / 48.5 | 22.5 / 18.0; 22.8 / 27.0 |
| S14 | The same behind another window; minimised | Home 28.3 / 26.9, 24.9 / 22.3; Scene 55.1 / 53.4, 41.6 / 41.8 | Home 21.6 / 23.1, 15.0 / 19.9; Scene 22.7 / 29.3, 18.0 / 24.6 |
| S15 | Ten minutes of open, play, stop, Home: MB a minute | -3.00 / -1.91 | 0.73 / 1.59 |
| S16 | Longest frame: a build's end; an answer streaming; Desert Sweepers opening | 205 / 203; 14.8 / 15.5; 176 / 208 | 78 / 83; 9.7 / 42; 140 / 490 |

At 3840 x 2160 the work is the same within the noise (the UI's work does
not grow with pixels), but for Debug's Desert Sweepers, whose game draws more.
The UI's GPU time at 3840 x 2160, optimised: Home 0.10 ms, Adjust 0.76, the
objects' map 1.47, an empty Scene view 0.72. In Debug the GPU's elapsed time
follows the CPU's (the queries span the CPU's submission), so it is not read.

**Repeatability.** Not met at 5 %: between two runs of one build, 78
(Debug) and 126 (optimised) of 278 medians were apart. Frames of Debug's
heavy states (10 ms and more) mostly agreed within 10 %; light frames moved
by up to 1 ms, all of the frame's sections together (S6's template in Debug:
`game: render` 0.29 to 0.55, the top bar 0.12 to 0.23, Home's draw 2.04 to
0.66), steady across a run's rounds and different between launches. Not the
others' share of the GPU (the slow Debug run had the quieter GPU, and S3
differed at 49 and 56 %), not the processors' clock as `% Processor
Performance` read it (108 to 114 % in both states of a test on Home), not
EcoQoS (M2). Cause unknown. Each round now also records the GPU's clock
(NVML, `gpuClockMhz`). The ranking below is on effects several times that
noise.

**The ranking**, each weighed by how often a person is in that state.

1. **The Debug build itself (C12), confirmed: 2 to 27 times the optimised
   editor's work in every state.** The daily editor is Debug (D4). In it a
   real project misses the display's rate: Desert Sweepers 10 to 11 ms
   stopped and 17.5 ms playing (57 frames a second), the map 10.6 ms, the
   palette 12.4 ms, Modelling 16 to 18 ms, any scene of a thousand objects
   9.6 to 10.3 ms, a chat of 500 messages 22.6 ms. Optimised, every one of
   them is under 3.4 ms. Weight: always. The largest lever, and a build
   decision rather than a code change: what the user's daily editor is
   built as (an optimised build with the agent server, or Debug with
   inlining and without checked iterators).
2. **An untouched editor never stops drawing (C1), confirmed.** A window
   nobody touches costs 18 to 29 % of a core (optimised) or 28 to 55 %
   (Debug), and 7 to 15 % of the GPU's 3D engine, the same behind another
   window, and nearly the same minimised: the front tab draws at 120 Hz in
   all three (12 to 17 % on Home, 37 to 42 % in Debug's Scene view), the
   shell 9 to 11 % but for a minimised window (3 to 6 %). A tab behind is
   idle (0.8 to 2.2 %), as editor-tabs.md D8 meant. Weight: the most common
   state of all, and multiplied: this machine ran four to six editors from
   other sessions through the baseline, and their load was the noise above.
3. **The map's facts every frame (C10), confirmed.** 3.4 to 3.6 ms a
   frame in Debug with Desert Sweepers open (0.5 ms for a small project),
   0.2 ms optimised, in every view of a project, the map shown or not.
   Weight: always while a project is open, Debug.
4. **The chat wraps every message every frame (C4), confirmed.** A chat of
   500 messages measures 451 320 characters and wraps 505 texts a frame:
   21 ms of `project: chat` in Debug, 2.75 optimised; 50 messages 4.1 and
   1.0 ms. Weight: whenever the chat is open, which is the Architect's whole
   use; long projects' chats reach hundreds of messages.
5. **The Scene view's overlay lists every object (C7), confirmed.**
   `game: gizmos and overlay` 3.95 ms at 1 000 objects and 43.5 at 10 000 in
   Debug, 0.16 and 1.61 optimised, about as much as drawing the world.
   Weight: the Scene view is where an editing person is; large only at
   thousands of objects (Desert Sweepers has 177 authored).
6. **Hitches when a project opens and when a build lands (S16).** Opening
   Desert Sweepers holds a frame 140 to 490 ms, with 5 to 9 frames over
   50 ms; the frame a build's module comes in 78 to 83 ms optimised and
   203 to 205 in Debug; Modelling's first readings held one frame 576 ms
   (optimised, once). Weight: each open and each build, several an hour.
7. **An edit saves the whole scene (C9), confirmed, at scale.** The save is
   22 to 27 ms optimised and 357 to 365 in Debug at 10 000 objects, 4 to 5
   and 34 to 36 at 1 000; an edit's round trip at 1 000 objects 52 to 55 ms
   in Debug. Weight: every edit; felt only in large scenes, in Debug.
8. **Home's list costs by the project, drawn or not (C6), confirmed.** 200
   projects 4.6 to 5.1 ms optimised (9.1 to 9.4 Debug) with 25 rows drawn,
   about 20 µs a project a frame. Weight: low, Home is passed through, and
   the user's list is far shorter than 200.

Struck, with their numbers:

- C2, a draw call and a dozen uniforms a primitive: 55 to 260 draws a
  frame; optimised, the UI's whole draw is 1.2 ms or less where no text or
  row work dominates. A cost only as part of Debug's.
- C3, the squircle's fill: at most 1.47 ms of GPU at 3840 x 2160 on the
  RTX 5080. Nothing here asks for the weak GPU's day (D7).
- C5, the chat's fingerprint a second: no frame of S7 over 12.5 ms
  optimised (6.7 ms at most in Debug at 50 messages). Tried on the
  template's `src/` only; a large project's sources were not.
- C8, the Inspector's scan: a selection adds 0.2 to 0.5 ms (Debug), 0.1 to
  0.2 (optimised), flat from 100 to 10 000 objects.
- C11, tabs publishing: a tab behind costs 0.8 to 2.2 % of a core. The
  shell's own 9 to 11 % is in finding 2.
- S12, S13, S15: launch 1.2 s, opening a project 0.4 s (optimised) and
  1.2 to 1.3 s (Debug), quit 0.17 s, a tab switch 32 to 45 ms, and no
  memory kept over ten minutes (-3 to +1.6 MB a minute).

Not re-measured: `dev.py open`'s stale endpoint files (none were left this
time) and a new project's 17.7 s first load in a new window (M1). Both stay
as noted.

## Acceptance

- Every number in Results repeats (M2's 5 %), and says its build, window,
  commit and day.
- The baseline answers every scenario in both builds (in Debug alone if D4
  falls).
- An improvement is accepted on its scenario's numbers before and after,
  from the same script on the same day in alternating rounds
  (`graphics-quality-ab.py`'s way), with no pixel of S1 to S9's screenshots
  moved unless the change says so (`pixels-debug.py diff`), and with
  `tabs-test.py` and `shared-folder-test.py` passing.
- At the end each target of M3 is met, or the plan says which was dropped
  and why.

## Beside other plans

- editor-tabs-shell.md keeps its begin-frame (M3) and its Mac; its open
  "what an idle tab costs" is S13 and S14 here, and a fix goes where the
  finding points.
- graphics-quality.md's "why the editor costs more a pixel" is S6 here.
- modelling-pipeline.md's and the Hierarchy's own timers become M0 b's
  sections; their `get_state` keys stay.

## Out of scope

- The game's picture, physics and a project's compile time, but as parts of
  the editor's frame.
- The Mac, and a weak GPU (D3, D7).
- Latency to the light of the display: it needs the compositor's own
  numbers or a camera (editor-tabs-shell.md S1 has the first).
- The order of the frame (the world drawn before the game steps): noted
  above, measured by nothing here, and a design question of its own.

## Risks

- Other sessions' editors share the machine and the GPU: a measurement is
  only as quiet as the machine. The script records what else ran and marks
  the run; the baseline is taken with the others closed or idle.
- A minimised window draws no frames and a locked screen holds no vsync:
  the script checks `window.visible` and the frames counted before it
  believes a number.
- The instruments move what they measure: M0's own check, and the outside
  reading (process CPU) beside the inside one.
- M1 is a build configuration nobody has run on Windows; if it costs more
  than a session, the baseline starts in Debug and M1 follows.

## Log

- 2026-12-08: written at the user's request ("motor'un editör tarafı için
  performans testi ve sonrasında gerekiyorsa iyileştirmesi planlamak
  istiyorum"). Three read-only sweeps of the code (the editor's frame,
  BendGUI, what is measured today) and a ten-second look at the editors
  that happened to be open gave "What we know". Nothing built, nothing
  measured on purpose.
- 2026-12-08: the user confirmed D4 and asked for the work to begin in a
  session of its own; M0 starts there, on a branch cut from this plan's.
- 2026-12-08: M0 landed and verified (see M0): `FrameTiming` in the runtime,
  the editor's sections, BendGUI's `FrameStats` on project-gui's branch
  `claude/editor-performance-d18e09` (not pushed), `measure_frame`, the
  actions' durations, verify-without-hands.md's `frame`. The frame's
  thresholds moved to 12.5, 25 and 50 ms and BendGUI's counts by layer were
  dropped for the runtime's GL counts by section, both for the reasons M0
  gives. The branch was up to date with origin's master (`cd36ae48`).
- 2026-12-08: M1 landed and verified (see M1): `GHOST_OPTIMIZED_EDITOR`, a
  Release tree that is a development editor, built by `dev.py build
  --optimized` into "GE 1247 - Dev Optimized (editor-performance-d18e09)"
  and opened by `dev.py open --optimized`; Release rather than RelWithDebInfo,
  modules at `/MD` level 0 with no change, the stub with it, exports from the
  carried player. Desert Sweepers' fixture is a detached worktree of Sands'
  master, `editor-perf-fixture`.
- 2026-12-08: M2 landed (see M2): `editor-performance.py measure` and
  `compare`. Two whole Debug runs disagreed (114 of 278 medians); two short
  ones minutes apart agreed (0 of 60, work within 3.7 %), so the script
  repeats and the shared machine does not: other editors held 63 % of the
  GPU's 3D engine. The script now reads that share each round and marks it.
  M3's baseline waits for the user's word on a quiet GPU.
- 2026-12-09/10: the user asked for master's latest and the baseline;
  origin's master (56 commits, build 1256) was merged into the branch
  without conflict, both editors built, Desert Sweepers' fixture moved to
  Sands' master (`ae6bdea1`, ABI 200). The machine was not quiet (another
  session's editor at 54 % of the GPU, Blender at 9 cores); the user chose
  to measure anyway, marked. Four whole runs, alternating builds, answered
  every scenario. GPU sharing was struck as the noise's cause, the
  processors' clock as far as tested; the noise stays unexplained and each
  round now records the GPU's clock. M3 written into Results; the plan
  stops for the user.
- 2026-12-10: the user chose all four groups and the proposed targets (D8).
- 2026-12-10: M4 (1) landed (see M4): the optimised build is the daily
  development editor on Windows, under the name the Debug one had, and the
  Debug build is "GE <n> - Dev Debug". tabs-test.py's Ctrl+W check fails on
  both builds, found here and left to the tabs' plan.
- 2026-12-10: M4 (2) landed (see M4): the pace. S14's first readings
  (2 to 6 %) were the script's: it asked for the tabs after its wait,
  which kept the shell at full pace five seconds of the sixty; it asks
  before now. The counters of touches and paces in `get_state` showed
  it. S7 crashed on a checkpoint without a manifest, a master bug, fixed
  in 243fabd8. tabs-test.py passed whole this time, Ctrl+W included.
- 2026-12-10: M4 (3) landed (see M4): the map's facts by a key of what
  they are read from, the chat's wraps kept by message. The first try
  rebuilt the facts every frame while any node worked (0.22 ms a frame
  playing Desert Sweepers); a quarter of a second unless a map is drawn
  took it to 0.015.
- 2026-12-10: M4 (4) landed (see M4): the overlay's cameras kept, Home's
  rows drawn only where seen, the first picture's waits taken out. S16
  had hidden the longest hitch: a frame over a second was left out as a
  wait, and its open timed a compile. `measure_frame`'s `longestFrames`
  and a sampler of the main thread's stacks found the rest: Desert
  Sweepers' 1.65 s load is `SandsGame::Load` (dunes, music), and a build
  landing holds one frame 78 ms for the new renderer's programs and
  shadow map. Neither meets D8's 50 ms; how is the user's to choose.
- 2026-12-10: M5 landed (see M5). The launches' disagreement was NVIDIA's
  threaded optimization, which a frame's work goes 2.5x under and which a
  stretch of frames without vsync turns off; each round now draws two
  seconds that way first. An idle window's two httplib listen loops woke
  a thousand times a second; now ten. The user chose when the guard runs:
  when asked for, and in `merge_all.py --verify` (project-workflow
  `1c3a07f`). A third check passed against the baseline kept at 14:11.
- 2026-12-10: M5 merged into master (af822e77, with project-gui 0681935
  and project-workflow f039500), on the user's word. M6 started: the
  threaded mode's 2.5x is the frame's 171 GL state reads, each waiting
  for the driver's thread (see M6); `stateReads` counted.
- 2026-12-11: M6 landed (see M6): GLStateShadow in glad's table answers
  the GL state reads from what the main thread set. 171 reads a frame
  reach the driver → 9; with the driver's thread on, an empty scene's
  frame is 1.46 → 0.20 ms; pixels and `check` mode unchanged.
- 2026-12-11: S14's "a tab behind another" read 36 % (2026-12-10 22:05,
  a check's first launch) and 9.5 % (the M6 measurement) of a core, and
  0.2 to 2.7 % in every other of 40 rows since M4. In both, the process
  awake was the tab `new_tab` had just opened, in front (35.3 and 8.9 %),
  not the tab behind it nor the shell (0.2 to 0.5 %). Not reproduced in
  8 rounds of S14's own order (cover, minimise, `new_tab`), 6 runs of
  S3 and S14, and 3 runs of S2, S3, S6, S7 and S14: the new tab calmed
  within 9 s every time. The logs of both had been rotated away. So
  S14 now asks every process for its `framesByPace` and touches before
  the settle and after the span, keeps the difference in each process's
  entry, and names a process past 3 % of a core with them in the row's
  line ("awake, frames by pace"): the next one says what kept it drawing.
- 2026-12-11: M7 measured (see M7): Desert Sweepers' open frame is
  1 643 ms, `SandsGame::Load` 1.5 s of it (terrain 60 %, music 30 %); a
  build's first frame 77 to 130 ms, the new renderer's programs (48) and
  shadow map (17). Options put to the user; nothing changed.
- 2026-12-11: M7's E1 and E2 landed (see M7): programs kept by
  `GLProgram::ReleaseProgram`, the sun's shadow map by `GLKeep`; a build
  landing on an open project went from 78 to 105 ms to 27 to 33 ms,
  pixels unchanged. While measuring, two `dev.py command` calls went to
  the master editor on 9090 (this worktree had no `work/agent-port`, so
  `dev.py` fell back to the main checkout's port) and opened a fixture
  there; the user chose to have it sent Home, which was done.
- 2026-12-11: S3 landed on project-sands' `claude/load-workers` (see M7):
  the sounds and the terrain made on threads while Sands loads; the open
  frame went from 1.6-1.8 s to 1.2 s, pixels and tests unchanged.
- 2026-12-11: S3 merged into master on the user's word (project-sands
  `87d40758`, this plan's record `b9fdbb0a`).
- 2026-12-13: a rebuild of Desert Sweepers froze the editor for 4.9 to 5.3 s,
  the main thread waiting in `SandsGame::Load` for the dunes' thread (S3);
  game-loads-aside.md does S4's engine half (`IGame::ContinueLoading`)
  and Sands' load over frames.
- 2026-12-15: the guard measured nothing since the window's shell
  (editor-tabs-shell.md D10): the launch port is the shell's, and every
  scenario sent its project's commands there. A merge's `--verify` that
  day had S2, S3, S6 and S14 stop ("A tab's project is in front of this
  window"; "Not built: its code is waiting on trust", since the shell's
  open_project answer leaves trustPending out) and kept the run as the
  machine's first baseline, in the worktree's workspace, which went with
  the worktree. On branch `checks-through-tabs`: open_project and go_home
  follow `followAgentPort` and every scenario drives the port they
  answer; trust is read from the tab's state and given there; the window
  is sized in points by the display's scale (at 125 % it had stopped at
  1950 x 1102 for 1920 x 1080); the baseline is kept in the main
  checkout's workspace; `check` fails, keeping nothing, when a scenario
  stopped, and counts a baseline row it did not measure as worse (but
  Desert Sweepers' rows when no Sands checkout is given). Verified on a
  throwaway branch (`checks-trial`, a comment in the engine's and in
  Sands' sources): project-workflow's `merge_all.py --verify` built the
  engine, Sands' module in the branch's own editor's tab ("Built in
  35.53 s"), and ran the guard: three launches, 24 rows each (S2, S3 to
  S5, S6, S14), no note, kept as this machine's baseline (build 1311,
  without `--sands`). Another worktree's editor used 55 % of the GPU's 3D
  engine throughout (the rows marked "gpu shared"), so that baseline is a
  busy machine's: keep a new one on a quiet machine (`check --keep`). A
  check of one launch against it then compared every row: S14 all within
  D8's 2 %, four work medians past their margin (S2's map 0.521 → 0.838
  ms, S3 with 10 000 objects 1.317 → 2.002, S4 with 100 and 1000 objects),
  one launch against the lowest of three on the same build, the GPU
  shared; exit 1, no row missing.
- 2026-12-15: the baseline was kept again on a quiet machine (`check
  --keep`, build 1312, three launches, no other editor running, two rows
  of about seventy marked busy), and `check --keep` over a kept baseline
  now names the one it replaced instead of saying there was none. S13
  still took a tab on Home for a process: since D10 (editor-tabs-shell.md)
  such a tab is the shell's, an id below zero with the shell's port, so
  `new_tab` gave no port to open the project in, the switch went to the
  shell's own pid, and `processes()` and `frames_by_pace()` counted the
  Home tabs as processes. Now S13 measures 1, 2 and 4 tabs on Home, closes
  one of the tabs behind and makes a project's tab behind in its place
  (`new_tab` with the template and `background`), measures it playing and
  stopped, and times the switch between the Home tab in front and it; the
  window's processes leave the tabs on Home out. Verified by `measure
  --scenarios S13` with this branch's script on master's build 1312 (only
  Python changed): every row measured, no note; 1, 2 and 4 tabs on Home
  0.171 / 0.176 / 0.179 ms of work, one behind playing 0.219, behind
  stopped 0.176, a switch 35.9 ms median (60.1 max over 10).
- 2026-12-19: S14's cover stopped hiding the user's own windows. It was a
  tkinter window, borderless and topmost, #202020 and 20 points past the
  shell's frame on each side, so in a check (`merge_all.py --verify`'s
  among them) a plain dark rectangle stood over whatever the user had in
  front, Claude included, for 20 s at Home and again in the Scene view, in
  each of three launches; the user took it for the engine. Now the cover
  (`COVER_SCRIPT`) is a Win32 window made through ctypes, hidden, put
  directly above the shell's window in the desktop's order (at the top of
  the ordinary windows when the shell's is the highest of them) and shown
  without being activated: it still covers the editor whole, and stays
  under every window that was above it. Verified off the screen with a
  stand-in shell window at the bottom of the order and at its top: the
  cover stood directly above it both times, not topmost, the foreground
  window unchanged, painted #202020, DPI-unaware as tkinter's python was
  (the frame's numbers place it as before). Not yet run in a whole check.
