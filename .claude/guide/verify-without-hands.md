# Ghost Engine — Verify without hands

Part of the agent guide, moved out of [CLAUDE.md](../../CLAUDE.md) word for word
on 2026-11-29; CLAUDE.md's "Verify without hands" points here. When the code changes
what this file says, change it here, in the same commit.

The agent server is part of the RUNTIME (`Contexts/Services/AgentServer.cpp`), so a
player built from a game project answers the same routes the editor does — which
is the only way to look at a game that has no editor around it. It is compiled in
for every Windows editor and the Mac's Debug one (`GHOST_AGENT_SERVER`: Debug,
Windows' optimised development editor, `GHOST_OPTIMIZED_EDITOR`, and Windows'
shipping editor, `GHOST_SHIPPING_AGENT_SERVER`, drive-exports.md D5) and the
development runtime a development export carries (drive-exports.md M3), binds
loopback, and has no
authentication but there: the editor's answers any origin (CORS `*`), and a
development export's server answers only the token its endpoint file holds
(`X-Ghost-Token`, 401 otherwise) and lets no web page read it
(`AgentServer.cpp`'s `AllowAnyOrigin`). A shipping export's runtime has none of its code. `/exec` is the exception: the runtime has no answer for it, so the
editor hands it one at boot.

It serves on `127.0.0.1`. On Windows every editor, a worktree's as the main
checkout's and the shipping one's, takes 9090 when it is free and whatever port
the system gives when it is not (the user's word, 2026-12-13), and `dev.py` and
the MCP tools find this checkout's by its endpoint file, the one naming its data
folder (`%LOCALAPPDATA%\Ghost Engine Dev[ (<name>)]`). So whichever editor
opened first has 9090: reach another by the port `dev.py run`, `list_targets` or
`attach` names. On a Mac it is 9090 in the main checkout and in a worktree the one
in `ghost-engine-workspace/work/agent-port` (see "Build and run"); the scripts
read that file. `GHOST_AGENT_PORT` points them at another editor. A player takes whatever port the system gives it (or
`GHOST_AGENT_PORT` in its environment), never the editor's, and every
application whose server listens says where in `<pid>.json` in
`~/Library/Application Support/Ghost Engine/agents/`
(`%LOCALAPPDATA%\Ghost Engine\agents\`; `Constants::AgentEndpointsDir`) —
kind, name, pid, port, data folder — removed when it quits, and `get_state`'s
`agentServer.identity` says the same (drive-exports.md M1). Wait for `Ghost Agent Protocol Listening` in
the data folder's `work/logs/engine_execution.log` (or ask `read_log`), and always pass
`curl --max-time`, because `/screenshot` blocks until the render loop serves it.

- EVERY request names its agent: `-H "X-Ghost-Agent: <your session name>"`; one
  without is refused with 400. The scripts send `$GHOST_AGENT` (default: their
  own name).
- A Claude Code session opened in this repository, or in a folder under it (a
  project in the workspace), has the editor's commands as
  TOOLS of its own: `.mcp.json` registers `ghost-engine-source/ghost-mcp.py`
  (the one in the session's folder or the nearest folder above it), an
  MCP server (pure Python, nothing to install) that lists every command the
  running editor offers as a tool, plus `screenshot` (the frame as an image, in
  window points; `view: "game"` the Game view's picture alone),
  `list_commands`, `run_command` and `wait_for_command`, and
  the input tools that play a game: `press_keys` (key names, `"Cmd+B"`),
  `click` (on the Game view, 0–1 across and down, or window points),
  `type_text`, `scroll`, `look` (mouse look: a frame's motion in window
  points, for a game that asks for the pointer) and `release`, and
  `list_targets` (every editor and exported game on the machine whose server
  listens, from the endpoint files) and `attach` (point every tool at one of
  them by name, pid or port, its own commands listed instead; `attach editor`
  comes back), and `list_project_skills` and `read_project_skill` (the
  Claude Code skills of the attached target's project, kept in its own
  repository's `.claude/skills/`: an editor's those marked
  `ghost-targets: [editor]` or not marked, a development export's those
  marked `player`, which the export carries; project-skills.md). The input tools take the
  agent lock and keep it,
  so the user is shut out until `release` (or 120 s): call it when done. With
  no editor running it lists those and says how to start one; when one
  comes up it tells the session its tools changed. The editor knows it is
  connected: the server sends `X-Ghost-Client: mcp <client>/<version>` and asks
  every 5 s, so `get_state`'s `agentServer.mcpConnected` (and its `agents`
  list) says so, and a dot in the window's bottom-left corner is green while a
  session is connected or any agent is using the editor (one of curl or a
  script of its own too), amber while neither, red when the agent server could
  not listen; hovered, it says who, and a click on it opens the command palette (and
  closes it again). Every editor, the shipping one too, writes beside it the git
  branch it was built from (`Resources/build-branch.txt`, written at every build by
  `write-build-branch.cmake`; `Constants::BuildBranch`), and after
  it the title of the Claude Code chat using it now, `master · <chat>`
  (`AgentServer::ActiveAgent`: ghost-mcp.py and dev.py send their chat's
  `name` from `~/.claude/sessions/<pid>.json` in `X-Ghost-Chat`, and
  `get_state`'s `agentServer.activeChat` and each agent's `chat` say it), or,
  for an agent that names no chat (curl), its `X-Ghost-Agent` name,
  `master · <agent>` (`agentServer.activeAgent`). It
  is drawn after `/screenshot` reads the frame,
  like the glow (`/screenshot?overlay=1` shows it). It runs under
  `$GHOST_PYTHON`, `python3` when that is unset. On Windows, where `python3` is
  the Microsoft Store's stub, set it once for the user (`setx GHOST_PYTHON
  python`) and restart Claude, whose sessions read it when it starts.
- COMMANDS FIRST, clicks for what has none (`.claude/plans/editor-commands.md`).
  Every editor action is a named command: `./ghost-engine-source/command-debug.sh
  --list` shows them with their keys and whether each can run now, `--state`
  shows the selection, view, Scene camera, build and history (and what the
  game's picture costs, `game.render`: GPU and CPU milliseconds from the
  target's clear to its resolve, and the frame interval, over the last
  second, the GPU's of one frame in 32, since timing a frame on Apple's GL
  costs it about 2 ms (sands-engine.md E19c), with the target's rectangle
  in screenshot pixels, and with what does not jitter as milliseconds do
  (sands-engine.md E58): `game.render.heightfield`, the nodes and triangles
  the last frame drew of a heightfield's ground, in the picture and in each
  of the sun's cascades, the same at the same held frame, with its fine
  window's under `fine` (the fine nodes among them, the texels baked and
  sent in that frame and what that took, the detail samples with a share,
  0 while nothing reads the window, the fine nodes' reach),
  `game.render.work`, what a raster frame's setting up has cost the CPU
  since the editor began, a sum a step (the placing of the objects, the
  particles and the heightfields, a heightfield's changed detail baked,
  sent and measured, a ground layer's changed texels straightened and
  sent, the lamps' shadows) with the frames counted, so two reads a
  stretch apart price each step over the frames between
  (sands-engine.md E82),
  `game.render.failedPrograms`, every program `GLProgram` links, and every
  stage it compiles, that this driver refused, empty while it took them
  all, `game.render.programWarmUp`, the programs the last run linked
  being compiled again on a thread of their own while no world is drawn
  (`programs`, `pending`, `refused`, `seconds`; BUILD.md), and
  `game.render.samplers`, the textures each program it linked
  reads, by its label, since a link that succeeds does not say a stage is
  within `game.render.samplerLimit`, what this driver gives one (the
  context is OpenGL 4.6 core on Windows, where a driver gives 32 or more
  and the engine refuses less, and 3.3 core anywhere else,
  graphics-quality.md D2; `GHOST_GL_DEBUG=1` in an app's environment
  asks for a debug context and writes the driver's messages to the log),
  and `game.render.passes`, the last frame pass by pass in the order
  drawn (cloud volume, sky, ground layers, sun shadows and each cascade,
  opaque, instanced, ground, ambient occlusion, mirage, see-through,
  puffs, post, ui layer, gizmos and overlay, resolve and present), each
  with its draw calls and vertices in that frame and its GPU time over
  the frames timed, by a `GL_TIMESTAMP` at each end (`RenderTiming::Pass`;
  each is a `KHR_debug` group too, so a frame captured in RenderDoc reads
  as the same list), with the frame's `drawCalls` and `vertices` in all
  (graphics-quality.md M0; in a window with vsync on, the wait for the
  display falls inside "resolve and present" and so inside the whole
  span: read the passes, or measure with vsync off) — `measure_render`
  measures a window of its own, its last frame's passes with it,
  every frame timed on the GPU, or none with `{"gpu": false}`, the frames
  as a player has them, and where the agent server is,
  `set_raster_debug` leaves parts of a raster frame out to price each
  (sands-engine.md E18; a heightfield's detail too, `heightfieldDetail`,
  E19a, and a ground layer's marks, `groundMarks`, E19b, and its lines,
  `groundLines`, E55, whose cells drawn `game.render.groundLines`
  counts, and an object's shadow mesh in place of its own in the cascades and
  the lamps' maps, `shadowMeshes`, E82, and a heightfield's cascades at the levels drawn, `heightfieldsCastAsDrawn`,
  E19c, and its heights by Catmull-Rom and its lighting a pixel at a
  time, `heightfieldCubic` and `heightfieldPixelNormals`, E22, and its
  light off a cubic spline through its samples in twos,
  `heightfieldSmoothNormals`, E80 (off, half a sample either way, E40's),
  and every opaque mesh as its triangles' edges, `wireframe`, E79, and
  its coarser levels reading the detail spread over their quads,
  `heightfieldSpread`, E49, and its fine window, `heightfieldFine`, E58:
  its tiles near the camera drawn as nodes of their own, every pixel
  reading how much of it is fine ground and how much of that stands, a
  ground layer cut by that, and near the camera a pixel reading the
  fine ground exactly, banked, lit as its layer's lip and in its own
  banks' shadow (off, the picture from the detail alone, the window
  still kept and sent), whose fine nodes `heightfieldFineRepeats` draws
  that many times over to price them (the repeats pass no pixel), and
  `heightfieldFineMarch`, a pixel near a bank following its view ray to
  the banked fine ground (off, two steps from where the mesh is, the
  mesh's own outline), and a
  scene's ambient occlusion, `ambientOcclusion`, E29, which
  `ambientOcclusionOnly` draws alone, white where nothing crowds, and
  its haze and clouds, `haze` and `clouds`, E35, and its heat's mirage,
  `mirage`, E43, which `mirageAlone` draws as its parts, red the share
  mirrored, green the graze against its `degrees`); and the
  GPU's ray
  tracing, `rayTracing`:
  whether this machine traces (`available`, `reason`) and each stage's GPU
  time; `GHOST_RAY_TRACING=off` in an app's environment draws
  everything raster; frame intervals mean nothing while the screen is
  locked — vsync does not hold and the swap waits on the window server — so
  measure them with it unlocked), and
  `command-debug.sh select_object '{"object":"Teapot Body"}'` runs one (on
  Windows `python ghost-engine-source/dev.py command …`). Raw form: `GET
  /commands`, `GET /state`, `POST /command` `{"name":..,"args":{..},
  "timeoutSeconds":60}` → `{"ok":bool,"message":..,"data":{..}}` once it is
  done; `ok: false` is the editor saying it cannot now (nothing selected), 400
  names a bad argument, 404 suggests the nearest names. A game offers commands
  of its own (`IGame::ListCommands`/`RunCommand`, JSON as text across the
  module boundary), which `GameHost` registers as `game_<name>` once the game
  has loaded and drops before it goes (`RegisterGameCommands`), in the editor
  and in a player: Sands' `game_state` is one. One that takes time —
  `build`, `open_project`, `new_project`, `trust_code`, `ask_architect`,
  `render_frames`, `measure_render`, `capture_frames`, `wait_for_assets` —
  answers when it is over (a build's errors, the Architect's reply after the
  rebuilt game is in, the samples the GPU has added); past `timeoutSeconds` (default 60, up to 600) it answers
  202 with an id, and `GET /command?id=<id>&timeoutSeconds=300` waits again.
  Open a project with `list_projects` and `open_project {"path": ...}`, not by
  walking Home's rows. A command runs at the start of the next frame, before
  that frame reads keys.
- WHAT THE WHOLE FRAME COSTS, the editor's UI and everything around the
  game's picture (`FrameTiming`, editor-performance.md M0): `get_state`'s
  `frame` has the last second of frames — `workMs` (from the last swap's end
  to the frame's hand-over), `presentMs` (a tab handing its picture to its
  window's shell), `swapMs` (the swap, with its wait for the display),
  `intervalMs`, each as median, p95, max and mean, the frames over 12.5, 25
  and 50 ms (shown twice at least at 120, 60 and 30 Hz), `sections` (the
  last frame's parts in the order they ran, each with its `depth` and its
  CPU milliseconds over the last frames: each service's Update by its
  class, `events` for the window's events, the editor's parts as
  `editor: …` and `project: …` — the agent's events, the AI's requests and
  the commands, the scene drawn, its top bar, Hierarchy, Inspector, side
  panel, chat, map and its facts, Modelling, popups, the game's picture —
  and the game's as `game: render`, `game: gizmos and overlay`, `game:
  resolve and present`), `sectionsMs` (the top-level ones' sum) and
  `outsideSectionsMs` (the work outside every section, a few hundredths of a
  millisecond), `gpu` (elapsed on the GPU's clock between `GL_TIMESTAMP`s,
  one frame in 32: `frameMs` from the frame's start to its hand-over,
  `gameMs` the game's picture in it, `uiMs` the rest, `presentMs` the
  hand-over; an elapsed span holds whatever the GPU waited for the CPU in
  it), `process` (the process's CPU over every thread, a frame and as a
  share of one core, over the last two seconds, and its private bytes), and
  `counts` (BendGUI's `bendgui.*` a frame: panels, culled panels, text
  strings and their characters, characters measured, wrapped texts and
  lines, icons, curves, layers). `measure_frame {"seconds", "vsync"}`
  measures a window of its own and answers when it is over, with the same
  and, per section, its mean over every frame and its GL calls a frame
  (draw calls, uniform calls, programs bound, buffer uploads and their
  bytes, texture uploads), which only a measurement counts; `"vsync":
  false` lets the swap run without waiting for the display for the window
  and puts the wait back. Its `longestFrames` are the window's five
  longest frames by their work, a frame held past a second included (the
  interval statistics leave those out as waits), each with its sections of
  a millisecond or more and the main thread's CPU over its interval (in
  Windows' 15.6 ms ticks: work far above it is waiting, or the thread put
  aside for a build's compilers), and `framesWorkOver50Ms` counts them all. `GHOST_FRAME_TIMING=off` in an application's
  environment turns the sections, the counts and the GPU's stamps off (the
  frame's own four numbers stay), to price the instruments themselves.
  An editor nobody touches draws a frame in two seconds
  (editor-performance.md M4 (2)), but for five seconds after any agent
  request it draws every frame, so what an agent reads is the editor at
  full pace; an untouched one is priced from outside
  (`editor-performance.py`'s S14, which waits those five seconds out).
  Why one keeps waking is in `get_state`: `window.touches` counts the
  user's touches by where they came from (pointer, button, key, focus,
  size, a tab's link …) and `window.secondsSinceTouch` says when the last
  was; `tabs.framesByPace` counts the frames by why each came (agent,
  run, game loading, touch, moving, caret, idle, unseen …).
  The project's map's facts are worked out again only when what they are
  read from changed, or after a second (a quarter while a node works, every
  frame while a map is drawn), and at once for a command or `get_state`,
  so what an agent reads is current: `flow.facts` counts how often they
  were built and asked for. The chat wraps a message once, until its text
  or width changes, and draws only what its list shows:
  `editor.architect.chatWraps` (`made`, `kept`, `itemsDrawn`).
  `editor.timing` has what the editor's own actions last took
  (`openToLoadedMs`, `openToFirstPictureMs`, `openToAssetsMs`, `playMs`,
  `stopMs`, `goHomeMs`, `saveMs` and `saves`), each also in its command's
  answer (`milliseconds`) and a `[Timing]` line of the log.
  `python ghost-engine-source/editor-performance.py measure [--debug]
  [--sands <dir>] [--scenarios S1,S3]` runs the plan's sixteen scenarios in
  a window of its own and writes one JSON a run to
  `ghost-engine-workspace/editor-performance/`; `compare A B` sets two runs
  side by side (editor-performance.md M2). A measurement is marked when the
  machine's other processes use another core or more than 10 % of the GPU's
  3D engine: other editors' load moves the numbers by up to 2x. `check`
  is the guard (M5): the editor's main states (S2, S3, S6, S7, S14 at
  1920 x 1080) in three launches of its window, the lowest launch kept,
  against this machine's kept baseline
  (`editor-performance/baseline-<machine>-<build>.json`, made by the first
  check or `--keep`); it exits 1 when a row is worse past its margin and 2
  when the display is off or asleep, which a run of `measure` stops on too
  (Windows then draws a window four times a second on a stand-in screen).
  A row's margin is a share of its baseline with a floor (work median a
  quarter and 0.25 ms); a window's share of a core is held to D8's 2 %
  instead, since twenty seconds of an idle window read in 15.6 ms ticks
  move with the machine. It runs when asked for, and as a step of
  project-workflow's `merge_all.py --verify` after the engine's build, when
  what the build reads changed (about 25 minutes, the display awake).
  NVIDIA's OpenGL driver runs a worker thread of its own ("threaded
  optimization", `nvoglv64.dll`) by its own judgement: while it runs, a
  light frame's work is about 2.5x what it is without it, steady for
  minutes, and a run of the window without the display's wait turns it
  off. So a check draws two seconds that way before each round
  (`--free-warmup`, which `measure` takes too), and every round records
  that thread's cycles (`glDriverThreadMcycles`; marked "gl driver
  threaded" past 100 million a second). The 2.5x was the frame's GL state
  reads, each waiting for that thread; `GLStateShadow` answers them now
  (M6), so with the thread on a frame is faster, not slower.
  `GHOST_GL_SHADOW=off` puts the old way back to compare, `=check` asks
  the driver as well and logs any answer that differs, and
  `measure_frame`'s `glCalls.stateReads` counts the questions that still
  reached the driver, in the frame and in each section.
- READ THE LOG BY COMMAND, not the file: `read_log` answers numbered lines (the
  file's own numbering; the last 4000 are kept), and `get_state`'s
  `log.lastLine` says where it stands. Note `lastLine`, act, then
  `read_log {"sinceLine": <it>}` gives exactly what followed, and `contains`
  (`"[Build]"`, `"[AIService]"`) narrows it. A player answers it too.
- The agent that sends `/input` or `/exec` takes the LOCK and holds it until
  `POST /release` or 120 s without any request of its own. While it is held,
  another agent's `/input`, `/exec` and any command that changes something get
  423 with the holder's name (reads — `/screenshot`, `/objects`, `/state`, a
  command that only reads — still work), and NONE of the user's input is
  taken (agent-input-blocking.md): no key, character, wheel, click, hover,
  window drag or gamepad, the chat's layer included. So release the lock when you are done driving, and on a 423 wait or
  ask the holder. A `/command` never takes the lock, but the user's input is
  refused the same whenever an agent DRIVES
  (`AgentServer::IsDriving`: the lock, or an `/input`, an `/exec` or a
  command that changes something in the last 1.5 s, or the Architect playing
  the game), the same span the window's edges glow for. A read (`/state`,
  `/screenshot`, `/objects`, `/frame`, a command that only reads) is not
  driving and shuts the user out of nothing. A player refuses it the same way.
- THE USER TAKES OVER with a DOUBLE ESCAPE (two presses within 0.5 s,
  `AgentServer::DoubleEscape`), the one input of theirs taken while an agent
  drives: the lock becomes the user's (`get_state`'s `agentServer.lockHolder`
  is `user`, logged `[AgentServer] The user took over`), the Architect lets
  go of the game, and an agent's `/input`, `/exec` and every command that
  changes something get 423 with holder `user` (a refused Architect call says
  so) until the user has given no input for 60 s; reads still work and do
  not count as driving. Wait it out, never work around it.
- TWO INPUT LAYERS (input-layers.md): the CHAT layer — the chat card, drawn
  under `BendGUI::BeginInputSource(SecondInputSource)` — is the user's
  whenever no agent drives. It is READ-ONLY to agents: an agent's `/input` (and the
  Architect's) is base-layer only, so no agent click or character reaches it;
  agents reach the Architect by `ask_architect`, `/exec`, `stop_architect`
  instead. To test the user's path, send `/input` with the header
  `X-Ghost-As-User: 1` (Debug only): it takes the user's own path — no lock, no
  activity — and its mouse stands in for the user's cursor for 5 s; two
  `key` 256 presses sent so while an agent drives take the app over.

- `./ghost-engine-source/screenshot-debug.sh [out.png]` waits for the server and saves
  the PNG (default: `ghost-engine-workspace/work/screenshots/`). Raw form:
  `GET /screenshot` → PNG of the framebuffer, in PIXELS: the content scale times the
  window points (2 on a Retina display, the display scale on Windows — 1.5 at 150 % —
  and 1 on a 1× one). On Windows `python ghost-engine-source/dev.py screenshot` does
  what the script does. `--game` (`GET /screenshot?view=game`, the MCP
  `screenshot` tool's `view: "game"`) is the Game view's picture alone, as
  GameHost resolved it (`CaptureGameImage`, what the Architect's `look` sees;
  a project's meshes and textures arrive over the seconds after it opens, so
  `wait_for_assets` first when the picture must have them all, and
  a game may go on making its world over frames after it opens or is
  rebuilt (`get_state`'s `game.loading`, game-loads-aside.md D1), drawing
  nothing and its views saying "No view" until it is done, its `game_`
  commands not there yet and `play` refused meanwhile; and
  `get_state`'s `game.assets` counts them, with the vertices and indices
  their meshes hold on the GPU):
  no panels, cards or rounded corners, at the game target's own pixels, which
  in the editor's Game view are always 1080 down and as many across as the
  panel's shape makes that, 1920 x 1080 in a panel of sixteen to nine,
  stretched to the panel, whatever the window's size (graphics-quality.md M3;
  the Scene view is drawn at the panel's own pixels); 409
  while the editor shows the Scene view (a read never switches it; `set_view`
  first, or `view=scene` for that one), 404 with no game drawn.
- A VIDEO is `start_recording` and `stop_recording` (screen-recording.md;
  `toggle_recording`, Cmd+Shift+R, the user's key, records the window):
  H.264 in an MP4, in real time, of `view` `"window"` (the frame a screenshot
  reads, `overlay` for the glow and pointer), `"game"` or `"scene"` (the
  resolved picture while that view is on show), into `path` or
  `work/recordings/`, with the game's sound as AAC (the mix before the
  editor's mute, `AudioCapture`; `audio: false` leaves it out); frames the
  encoder cannot keep up with are dropped and counted, never waited for
  (`get_state`'s `recording`). Media Foundation writes it on Windows,
  AVFoundation on macOS. While it records, a red frame and "REC m:ss" are
  drawn round what is recorded, in no video and in `/screenshot?overlay=1`
  only. For frames that repeat exactly, `capture_frames`.
- `./ghost-engine-source/pixels-debug.py sample X,Y ... | line A B | find RRGGBB | diff A.png B.png [--crop X,Y,W,H] | stats A B`
  reads colours off that screenshot (or `--file` a saved one), in screenshot pixels. A
  rendering change is accepted on these numbers, not on a look: "the ground under the
  cube is 40 % darker than beside it". Pure Python and zlib — there is no PIL or numpy.
- `POST /input` → `{"type":"mouse","x":640,"y":26,"action":1}` (action 0 move, 1 down,
  2 up; coordinates are window POINTS, not pixels), `{"type":"key","key":<GLFW code>,"action":1}`
  (GLFW's actions, not the mouse's: 1 press, 0 RELEASE, 2 repeat — a key sent
  2 to let go stays held),
  `{"type":"char","char":"a"}`, `{"type":"scroll","xoffset":0,"yoffset":-1}`,
  `{"type":"look","dx":120,"dy":0}` (mouse look, in window points: summed per
  frame and handed to a game that asked for the pointer with
  `Input::RequestPointerCapture`, while it is played in the Game view; a mouse
  move does not turn its view, a look does; a user
  hands their own cursor over with a click on the Game view and takes it back
  with Escape; `get_state`'s `game.pointerCaptured`). A chord
  is the modifier down, the letter down and up, the modifier up; the editor's chord
  key is Command (343) on macOS and Control (341) on Windows, so Cmd+B there is
  Ctrl+B here, and Ctrl+Y is redo too.
- `POST /exec` → `{"cmd":"make a red cube"}`. This is a real Claude call and needs the key.
  It answers "queued" at once; the `ask_architect` command sends the same prompt
  and answers once the turn and its rebuild are over, with its reply and its
  `steps`. During a turn `get_state`'s `editor.architect` has the `steps` so far
  and the `answerSoFar`; `stop_architect` ends it at once (what it wrote is kept
  and built). The chat is a popup at the window's bottom middle, over everything (`PlaceChatPopup`, its own layer `editor.chat`, not modal), opened and closed by `toggle_chat`, its Close (the top bar has no chat button), and the user's own Cmd+L (Ctrl+L) and Escape — read off the user's key events (`EditorUI::TakeChatToggleKey`), not a key binding, so they work with its field focused and while an agent drives, and an agent's keys never toggle it. Requests go to Claude Opus
  5.5, streamed; in a Debug build `GHOST_ARCHITECT_URL` points them at a local
  stub instead (start the app with `open -n --env GHOST_ARCHITECT_URL=…`), and
  `GHOST_ARCHITECT_COMPACT_AT` lowers the compaction threshold (≥ 50 000). Its
  tools beyond the files: `build` (compile, check, load into the editor), `look`
  (the game's last frame as a picture, from `GameHost::CaptureGameImage`, without
  the editor's cards), `play` (held), `step`, `stop`, `objects`, `object`,
  `read_log`, and `press_keys` / `click` (its hands: while it plays, from its
  first key until its turn ends, the game's pointer and keys are its —
  `AIService::IsDrivingGame`, published by `EditorUI::Render` — and the
  developer's reach the editor's cards but not the game; a held run is stepped
  with the keys down, so a press is exact) — run as the editor's commands,
  logged `(architect)`. It drives the EDITOR too (input-layers.md M2):
  `editor_commands` / `run_command` (every command but the project, trust,
  chat, export, theme ones and `build`, `ProjectTools`' `IsOfferedCommand`; one
  that changes something is refused while another agent holds the lock),
  `look` with view `"window"` (the whole window before the overlay, in window
  points, `AgentServer::RequestWindowImage`), and `editor_click` /
  `editor_keys` / `editor_type`, played through `AgentServer::InjectInput`
  under the lock as `architect` — a name no request may take — so the window
  glows, another agent's input gets 423, and the user keeps only the chat
  until the turn ends and `end-drive` releases it. The
  Architect's session — every message of every turn, thinking included — is
  `<project>/.architect/transcript.jsonl`, append-only and never hand-edited; a
  header naming another prompt, tool set or model, or a line that does not read,
  starts a new session (the old file kept as `transcript-<date>.jsonl`). Before
  a turn writes, `scene.json` and `src/` are kept in
  `.architect/checkpoints/<when>/` (the last five turns that changed something);
  `undo_architect_turn` (the chat's "Undo this turn") puts the latest back byte
  for byte, cuts the turn from the transcript and rebuilds — refused when the
  files changed since unless `force` — and a turn the API ends (retries spent, a
  refusal) is put back at once.
- `GET /objects` → `{"running":bool,"objects":[{"name":..,"position":[x,y,z],
  "rotation":{"x":..,"y":..,"z":..,"w":..},"scale":[x,y,z]}]}`, every object the active
  game lists (`IGame::ListObjects` + `ReadTransform`; the rotation is a unit quaternion,
  named as the scene JSON names it; scale is a half-extent along the object's own axes). The numbers to check a physics or authoring change against, rather
  than a picture. Answered by the next frame, like `/screenshot`, so it blocks until
  then; a game that lists nothing, or no game at all (Home), gives an empty list.
  The `list_objects` command answers the same list, an editor's and a player's
  (through an export's ghost-agent.exe too), and takes filters for a game of
  thousands: `contains` (the names holding it, case aside), `near` `[x, z]`
  with `radius` (nearest first, each with its `distance` on the ground) and
  `limit`; `total` says how many matched before the limit.
- Play/Stop button centre is `(win_w / 2, 20)` in an editor's own points, a tab's included, which
  begin under its window's tab strip (an `/input` to the window's shell counts from the window's
  top, the strip's 35 points more); the log prints `Play button toggled: ON|OFF`.
  Every project has one. It calls `GameHost::StartUndoableRun` and `StopRun`,
  which snapshot and restore the game, so Stop puts the world back where Play
  found it — including a road drawn during the run. Pause and Step have no
  buttons in the bar; they are the `pause`, `resume` and `step_frames`
  commands: a held run is drawn but not stepped, a step hands it
  exactly one 1/60 s physics step, and `pause` before `play` starts the run
  held, so `pause`, `play`, `step_frames {"count": 60}` gives the same numbers
  every time (`get_state` `game.simulatedSeconds`). Stop ends the hold. A game reads input only in
  the Game view and only while Play is on, so click Play before driving its
  tools. `run-debug.sh` stops its own checkout's editor before opening the new
  one, and leaves other worktrees' editors running. Two editors of one data
  folder (editor-tabs.md M1) share it safely: the project list, the theme, the
  API key and every manifest are written whole under a lock of the folder's
  (`Infrastructure/FileLock.h`), Home's list and the theme follow a sibling's
  change within a second, the module cache spares what a live sibling has in
  use (`loaded-<pid>`, `GameLoader::MarkInUse`), the second takes a port the
  system gives when the folder's is taken (its endpoint file says which;
  `list_targets`), and writes `engine_execution-<pid>.log`, the first keeping
  `engine_execution.log` (`get_state`'s `log.file`). Drive only an editor you
  started (`dev.py open`), all the same.
- `/input`'s mouse events are queued with its keys and applied in order, and
  a frame never applies a button's press and its release together, so a click
  is down and up sent back to back. Move the pointer a frame before the press
  (any frame-answered request between, `/state` say): a button takes a press
  only where the pointer already was. `get_state`'s `game.viewport` is where
  the game is drawn, in window points.
- The project map's Export node opens the Export popup (`show_export_popup`;
  the top bar has no Export button since 2026-12-13), which asks which platform, macOS or Windows: one this
  editor cannot export for is dimmed with why (`get_state`'s
  `editor.exportPlatforms`), and Cancel, Escape or a click outside closes it. A
  choice is the `export_project` command (`cancel_export` its Cancel), which answers once the export is over: the path, its size and whether `codesign --verify` passed, or why not. One whose manifest names a `build`
  argv has it run. One the editor builds is shipped as `GhostPlayer.app` copied to
  `<project>/export/<title>.app` — `<title> - Dev.app` for a development
  export, and `<title> <version>` before either when the manifest has a
  `"version"` (`Desert Sweepers 12 - Dev`, the player inside still
  `<title>`; `VersionedExportName`), so each version's is a folder of its own (`export_project {"development"}`, the default and the only kind in a
  Debug editor, whose player carries the development runtime; a Release
  editor's carries the shipping one and swaps in
  `Resources/development-runtime/` for a development export; drive-exports.md
  M3) — with the module (built or cached) in
  `Contents/PlugIns/` and the project's manifest and data (everything but `src/`,
  `export/`, `build/`, the chat, hidden files and what the manifest's
  `"exportLeavesOut"` names) in `Contents/Resources/project/`,
  signed ad hoc (`codesign --verify --deep --strict` must pass). On Windows it is a
  `GhostPlayer` folder copied to `<project>/export/<title>/` (the title made a legal
  NTFS name), the player renamed `<title>.exe`, `PlugIns/` and `Resources/project/`
  inside, unsigned: a local export runs
  as it is, and a downloaded copy is stopped by SmartScreen until allowed. The
  player is never the Debug editor's own, which imports the Debug C runtime
  (`VCRUNTIME140D.dll`, `ucrtbased.dll`) that only the Build Tools install: the
  Debug editor's build also builds the engine's Windows half Release with the
  same cl.exe (a sub-build in `cache/ghost-engine/windows-x64/`) and carries it
  in `Resources/windows-x64/` — the player with Microsoft's redistributable
  `vcruntime140.dll`, `vcruntime140_1.dll` and `msvcp140*.dll` beside it, the
  runtime's import library and the development runtime — and an export builds
  the module `/MD` for it (`ProjectBuilder::Target::WindowsX64`), so it runs on
  a PC without the Build Tools; `export_project {"development": false}` makes a
  shipping one there too (BUILD.md "Windows"). A
  Mac exports for 64-bit Windows as well, `export_project {"platform": "windows"}`
  (sands-engine.md E11a): an editor built where clang-cl, lld-link and Microsoft's
  SDK are (`windows-sdk.sh`, `windows-cross-toolchain.cmake`; BUILD.md "Windows
  exports from a Mac") carries the same Release Windows player in
  `Contents/Resources/windows-x64/`, cross-builds the module,
  and writes `<project>/export/<title>/`, Microsoft's C++ runtime DLLs beside
  the `.exe`, and `<title>.zip` beside it (a development one swaps in the
  Windows development runtime the editor carries in
  `windows-x64/development-runtime/`); nothing runs it on the Mac. On
  macOS a Debug editor's export carries the development runtime its build also makes
  (`ghost-engine-runtime-development`: -O2, agent server with a token, asserts
  kept; BUILD.md "Build files"), and every build, module and export requires macOS 26
  (photoreal.md D9). A
  previous export whose player is running is left whole ("Close the running game
  first"). Its code must be trusted first. A Debug editor's export answers the agent
  server like the editor, on a port of its own beside it: `list_targets` and
  `attach` in the MCP server reach it with the editor still open; its data, its log and its game's saves, is in a folder named for its
  title in lower case with dashes for spaces, and `-dev` after it for a
  development export's — `~/Library/Application Support/desert-sweepers-dev/`
  or `%LOCALAPPDATA%\desert-sweepers-dev`, a shipping one's without `-dev`
  (sands-engine.md E7, E7a) — or the one `GHOST_DATA_DIR` names. A Windows
  development export is also a folder an agent elsewhere can work in
  (project-skills.md M2, M3): its `.claude/skills/` holds the project's skills
  marked `ghost-targets: [player]`, copied at export time,
  `.claude/ghost-agent.exe` is an MCP server of the engine's own (C++, no
  Python) that `.mcp.json` names as `ghost-game` and that finds, starts
  (`start_game`), drives and stops (`stop_game`) the export's player, and a
  `CLAUDE.md` says so; a shipping export has none of it. The bridge starts
  the player on a data folder of the agent's own
  (`%LOCALAPPDATA%\Ghost Engine\agent-runs\<project id>`; `start_game`'s
  `data`: `agent`, `fresh` emptied first, or `player`, the tester's own),
  its `screenshot` is a JPEG of the game's frame (`/frame`), and it lets the
  input lock go when its session ends. A player an agent starts — the
  bridge's `start_game`, the editor's `run_export` — is in a window
  (`GHOST_WINDOW_MODE=windowed`, that run's alone, display.json untouched)
  unless `window` asks for `borderless`, `fullscreen` or `saved`: the whole
  display only when the test needs it. To test an export,
  `run_export {"paused": true}` starts it beside the editor with a data folder
  of its own, `work/export-runs/<project id>/` (emptied first unless
  `freshData` is false), held from its first step, and answers its pid and
  port once it listens; `attach` that pid, `step_frames`, and `stop_export`
  asks it to quit (SIGTERM, which a player takes as its Quit, as is its own
  `quit` command; ended outright after 15 s) and answers its exit code and
  how many files it saved (drive-exports.md M2). The editor's SIGTERM
  (run-debug.sh's pkill) takes the run's player along. A player
  traces as the editor does (its `/state` has `rayTracing`, and it has every
  runtime command — `get_state`, `list_objects`, `render_frames`,
  `capture_frames`, `measure_render`, `set_path_tracing_quality`,
  `set_window_size`, and in Debug `set_path_tracing_debug` — but no editor
  ones): measure it with no editor tracing beside it, since an editor's tracing
  shares the GPU (a worktree's editor, on a port of its own, may stay open on
  Home), and size it with `set_window_size`, which makes its window a framed
  one of that size for the session without saving it, since it opens over
  whichever display macOS gives it, whose size and content scale set its
  target's pixels (and `set_display {"renderScale": 1}` if the measurement
  wants every one of them). The `GhostPlayer.app` inside the editor
  is signed by the linker alone and does not verify on its own; an export signs
  the copy it makes.
- An AI turn lands as files and a rebuild: the game is reloaded when the build is in
  (`EditorUIProjectScene::CollectProjectBuild`), which stops a run first. A screenshot is
  one frame behind the reload. The log names every tool call (`[AIService] Tool
  edit_file scene.json`, `Tool build: The build failed:`). The Architect writes only
  `scene.json` and `src/**`; the manifest is never its to change.
- A project with a `src/` and no `build` in its manifest, whose module the engine does
  not carry, is BUILT BY THE EDITOR (`ProjectBuilder`, every-project-native.md): clang++
  on macOS, cl.exe on Windows (the Build Tools `DeveloperTools` finds, linking
  `Resources/sdk/lib/ghost-engine-runtime.lib`), each of `src/**/*.cpp` on its
  own, the cores less one at a time, against the headers in the bundle's
  `Resources/sdk/include`, then linked into
  `work/module-cache/<hash>/<module>` (`game.dylib`, `game.dll`); each object
  is kept in `work/module-cache/objects/` and compiled again only when its source or a
  project header it read changed (BUILD.md "The object store"). Cmd+B (Ctrl+B on Windows) rebuilds the open project (or runs its
  manifest's `build`) and swaps the game in place (`GameHost::Reload`); the log says
  `[Build] ...`. A build at its work (`get_state`'s `build.working`; a kept module never is) shows on
  the Build card and over the game's picture on the Game and Scene cards, its word and a bar
  (parallel-project-builds.md D6); there is no build popup, and the editor answers clicks while it
  builds: wait for the `[Build] Built` line before reading the game. Code not recorded as trusted for that path — any file under `src/`
  edited outside the editor — asks "Build and run it?" in the top bar first; its "Build
  it" button sits where "Run it" does. Until the game exists the middle of the viewport
  says the same in either view, with a button of its own ("Build it", "Ask again",
  "Build again"; `EditorUIProjectScene::DrawUnbuiltNotice`), centred on what the side
  panel leaves of it.
- While an agent drives the app (it holds the lock, or sent input, a prompt or a
  command that changes something in the last 1.5 s; reads do not count) or the chat is writing a reply, the window's edges glow for the user, and while
  the lock is held your pointer is drawn as a white centre with a teal dot trailing it (it shrinks and its shadow moves under it while a button is down).
  A development export's player draws the same two (`AgentOverlay`, the
  runtime's, drawn by its `WindowPainter`; the editor hands it its theme's
  colours each frame) and refuses the user's own keys, wheel, pointer and
  gamepad for as long, a key's release and the double Escape excepted
  (drive-exports.md M4, agent-input-blocking.md).
  Both are drawn after `/screenshot` reads the frame, so they are never in a screenshot
  and never move a pixel you measure. To see them — the glow, the cursor, the status
  dot, as the user's window shows them — ask `GET /screenshot?overlay=1`
  (`screenshot-debug.sh --overlay`, the MCP `screenshot` tool's `overlay`); that
  request is not counted as activity, so it does not light the glow it pictures.
  Never use the OS's screen capture for this: it needs the window in front and takes
  the user's focus.
- Author a test scene by writing its `scene.json` while that PROJECT is closed;
  the editor may be running. Opening a project reads it from disk, the same file
  the game loads, and going Home writes back what the editor holds — so an edit
  made while the project is open is overwritten on the way out.
- `.claude/launch.json` has the `ghost-engine` configuration for the preview tools.
