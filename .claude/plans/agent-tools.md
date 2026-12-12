# Agent tools: input, objects, the log, the clock, export

**Status:** done (2026-10-23).

## Problem

The commands (`editor-commands.md`, DONE) made the editor reachable by name,
and the `ghost-engine` MCP server made them a Claude Code session's own tools.
What an agent still cannot do through them:

1. **Play the game it built.** `ghost-mcp.py` offers `screenshot`,
   `list_commands`, `run_command`, `wait_for_command` and the commands — no
   keys, no clicks. Play-testing means leaving MCP for `curl` against
   `/input`, with GLFW key codes, a key release that is action 0 where the
   mouse's is 2, and a frame between every press and release by hand. Worse,
   `/input`'s mouse is not queued at all: it writes `remoteMouseX/Y` and the
   button flags straight away (`AgentServer.cpp`, the `/input` route), so a
   down and an up in one frame are lost, and a click cannot be ordered with
   the keys around it. Nor can an agent tell where the Game view is: `get_state`
   names the view but not its rectangle, so a click "on the Start button" is a
   guess from a screenshot.
2. **Make an object.** There is no `create_object` or `duplicate_object`, and
   no way in the editor's own UI either: the Hierarchy's right-click menu holds
   Delete alone. An agent edits `scene.json` with the project closed, or asks
   the Architect — a paid Claude call — for a cube.
3. **Read what happened.** The log is a file (`LogService` tees `std::cout`
   and `std::cerr` into `engine_execution.log`) and nothing serves it. A build
   answers with its errors, but a behaviour that misbehaved, a scene line that
   was ignored, an AI turn's tool calls (`[AIService] Tool …`) are read only by
   opening the file and guessing which lines are new.
4. **Hold time still.** Play runs at the frame rate; nothing pauses or steps
   it. "The ball lands after 1.2 s" is checked by polling `/objects` against a
   wall clock, and two runs never give the same numbers.
5. **Export.** Export is a button and a screen of its own, left out of the
   commands on purpose (`editor-commands.md`, "Not commands, on purpose": long,
   rare). Checking an export — CLAUDE.md asks for `codesign --verify` and a run
   of the player — starts with a click found in a screenshot.

## Goal

An agent in a Claude Code session can, with the MCP tools alone: make and copy
objects, play the game with keys and clicks placed on the Game view, pause and
step it to read exact numbers, read the log lines its own actions caused, and
export the project — every answer checkable with numbers, and every edit one
undo step, as the existing commands are.

Not a goal: new game features, a game's own commands (`game_` stays reserved),
the Architect's tools (the in-editor AI's gaps are a plan of their own).

## Design

### Input (M3)

- **Runtime.** `/input`'s mouse events join the key, char and scroll events
  in `AgentServer`'s queue and are applied in order in `ProcessEvents`. A
  frame never applies a button's press and its release together: a release
  queued behind its own press waits for the next frame, so a click sent as two
  requests back to back works without a `/screenshot` between them. `/input`
  keeps its body and its lock rule.
- **Where the Game view is.** `get_state`'s `game` section gains `viewport`:
  `{x, y, width, height}` in window points, the rectangle `IGame::Shape` gave
  it this frame, and whether it is the view shown.
- **MCP tools** in `ghost-mcp.py` (D1 b), each sending `/input` with the frames
  between its events, and each answering what it did. Sending input takes the
  lock as `/input` always has, and the tools keep it: it lapses after 120 s
  without a request of the agent's, or when the agent calls `release` — a
  tool of its own, `POST /release`. Every answer says the lock is held and how
  to give it back, so an agent that is done testing does not leave the user's
  mouse dead for two minutes.
  - `press_keys` — `keys`: names (`"Space"`, `"Left"`, `"A"`, `"Digit1"`,
    `"Enter"` — the names `ghost::Key` uses), `holdFrames` (default 1); a chord
    as `"Cmd+B"`. The GLFW codes stay inside the tool.
  - `click` — `x`, `y` and `space`: `"game"` (0–1 across and down the Game
    view, as `ghost::Input::PointerX/Y` read it) or `"window"` (points);
    `button` left, middle or right.
  - `type_text` — characters, one event each.
  - `scroll` — `yoffset` notches over a point.
  Each answers whether the game would hear it: a key sent while Play is off
  or the Scene view is shown is still sent (the editor reads keys), and the
  answer says the game ignored it (`Input::IsGameInputAllowed`).

### Objects (M4)

- `IGame::CreateObject(const std::string& entityJson, std::string& outName)`
  and `IGame::DuplicateObject(const std::string& name, std::string& outName)`,
  defaults "nothing here"; `SceneGame` answers both through
  `SceneService::AddAuthoredEntity`, `MarkEdited` and
  `OnAuthoredSceneChanged`, as `RestoreObject` does. The JSON is one entity in
  `scene.json`'s own shape, read by `SceneParser`, so a command and a file can
  never disagree on what an object is. A name already taken gets " (1)",
  " (2)" — the name that landed comes back in `outName`. Module ABI bump.
- `create_object` — `name`, optional `components` (the `scene.json` array;
  default a Transform alone), optional `preset` (`empty`, `cube`, `sphere`,
  `camera`, `text`, `sprite`: the editor's templates of that array), optional
  `position`. `duplicate_object` — `object`? (selected first). Each is one undo
  step, undone by `DeleteObject`'s path; it selects what it made and answers
  `get_object`'s data for it. During a run it is the world's only, as every
  edit is.
- The Hierarchy's right-click menu gains Create (the presets) and Duplicate
  (Cmd+D), calling the methods the commands call.

### The log (M1)

- `LogService` keeps the last 4000 lines in memory as well, each with a
  number that only grows (the line number since the editor started), under a
  mutex: `Log` is main-thread only today, but `std::cerr` writes can come from
  anywhere the tee reaches.
- `read_log` (reads only) — `sinceLine`?, `lines`? (default 200, at most
  2000), `contains`? (a substring); answers `{lines: [{number, text}], last}`.
  `get_state` gains `log.lastLine`, so an agent notes it, acts, and reads what
  followed.
- Behaviours writing to the log (`ghost::Debug::Log`) are D3.

### The clock (M2)

- `GameHost` owns `isPaused` (the run's, cleared by Stop and by `StartRun`)
  and a count of steps owed. Paused, `GameHost::Update` does not call
  `IGame::Update`; a step calls it once with `World::FixedTimestep`.
  `SceneService::StepPhysics` accumulates the delta it is handed instead of
  reading `Time::DeltaTime()` itself, so a step is exactly one physics step
  and a paused world does not catch up when it resumes. `SceneGame::Update`
  passes its `deltaTime` down (`SceneService::Step`).
- `pause`, `resume`, `step_frames` (`count`, 1–600; answers once they ran,
  with the time simulated). No time scale (D4).
  `get_state` gains `run.paused`, `run.simulatedSeconds`.
- Pause and Step buttons right of Play (D4), drawn always, as the rest of
  the bar is ("a bar that rearranges itself is a bar nobody learns"), and
  Play keeps the middle CLAUDE.md gives agents for it. Pause down before
  Play starts the run held; Step is grey with no run.
- `simulatedSeconds` is 0 with no run; `pause` while stopped holds the next
  run from its first step, which is what makes a stepped run repeatable.
- The editor's own frame — the Scene camera, the gizmo, the HUD drawn inert —
  keeps running while paused: only the game's step stops.

### Export (M5)

- `export_project` — answers once the export is over, with the path, the
  size, and for an editor-built project the `codesign --verify --deep
  --strict` result; `ok: false` with the reason when it failed or a running
  player blocked it ("Close the running game first"). The Export button calls
  the same method. Long: 202 and an id past `timeoutSeconds`, as a build is.
- `cancel_export`, as the screen's Cancel.

## Decisions

**D1 — How an MCP agent sends input, and the lock.**
(a) *Named tools that release the lock when they are done* (recommended):
`press_keys`, `click`, `type_text`, `scroll` as above; each takes the lock for
its own events and `POST /release`s at the end, so the user is locked out only
while a tool runs, and two agents can take turns.
(b) Named tools that keep the lock, as `/input` does today: it lapses after
120 s of silence or a `release` tool call. Safer against another agent cutting
in mid-test, but the user's mouse is dead until then.
(c) One raw `send_input` tool mirroring `/input`: least code, and the agent
keeps doing the key codes and the frames itself.
*Decided 2026-10-23: (b), named tools that keep the lock, with a `release`
tool (over releasing it after every call, and over a raw tool).*

**D2 — How an object is made.**
(a) *`IGame::CreateObject` and `DuplicateObject` taking the `scene.json`
entity shape, with presets on top* (recommended). One module ABI bump; a game
that is not a SceneGame answers "nothing here".
(b) The editor builds the string `RestoreObject` takes. No ABI bump, but it
leans on a format `SceneGame` keeps to itself, and duplicate has nothing to
stand on.
(c) Presets only (no `components` argument): smaller, but an agent then needs
four more calls per object.
*Decided 2026-10-23: (a), `CreateObject` and `DuplicateObject` on `IGame`, in
the `scene.json` shape, presets on top.*

**D3 — Can a behaviour write to the log?**
(a) *Yes*, `ghost::Debug::Log(text)` through the host table, its lines named
by the entity (`[Behaviour] Player: …`), at most so many a second so a log in
`Update` cannot flood. Behaviour ABI bump; the Architect's prompt learns it.
(b) *Not in this plan* (recommended): M1 serves what the engine already logs;
a behaviour's own lines are a contract change of their own.
*Decided 2026-10-23: (b), not in this plan.*

**D4 — How much clock control.**
(a) *Pause, resume and step, with Pause and Step buttons beside Play*
(recommended).
(b) (a) and a time scale (`set_time_scale`), with no button for it.
(c) Commands only, no buttons.
*Decided 2026-10-23: (a), pause, resume and step with their buttons; no time
scale.*

**D5 — Export as a command.** It was decided against on 2026-10-13 ("long,
rare, and its own screen").
(a) *Reopen it: `export_project` and `cancel_export`* (recommended): what made
it awkward then — taking long — is what 202 and an id now handle, and an
export is the one place a player is checked from.
(b) Keep it a button; M5 drops out.
*Decided 2026-10-23: (a), reopened: `export_project` and `cancel_export`.*

## Milestones

One commit each, verified, then reported before the next
(the plan-milestone workflow).

### M1 — The log as a command — DONE (build 669)

Verified on the worktree's editor (port 9092): `read_log {"lines": 5}` gave
lines 24–28 word for word as the file has them; `get_state` `lastLine` 28,
`new_project`, then `read_log {"sinceLine": 28, "contains": "[Build]"}` gave
lines 32–34, the three the file holds past 28; paging from 0 by 10 said "More
follow: read again from 10"; `lines` 5000, 0 and 2.5, `sinceLine` -1 and an
argument `since` each refused (400) naming the problem; after 4100 more lines
4000 were kept (148–4147, the file 4147 lines long) and a read from 10 said
lines 11–147 are no longer kept. The registry now holds a schema's `minimum`
and `maximum` for every command (none used them before).

- `LogService` (`src/Runtime/Contexts/Services/LogService.{h,cpp}`): the line
  ring and its numbers, fed from the tee (`TeeBuffer`) so `std::cout` lines
  count too.
- `read_log` in `CommandRegistry::Bind` (the registry's own; a player serves it
  too); `log.lastLine` as a state section.
- Verify: `get_state` → `lastLine` N; `build`; `read_log {"sinceLine": N}`
  holds the `[Build]` lines and nothing before N; `contains` filters; a
  `lines` of 5000 is refused (400).

### M2 — Pause and step — DONE (build 672, module ABI 58)

Verified on the worktree's editor (port 9092), a box dropped from y = 5 onto
a ground: `pause` while stopped, `play` → "Running, held"; 2 s later y still
5.000000000 and `simulatedSeconds` 0; `step_frames 10` → y 4.850277901, the
semi-implicit Euler value 5 − 9.8/3600 × 55, and 50 more → 0.6760556697845459,
unchanged 1 s later; `stop` → y 5, not paused; the same 60 steps from a new
held start gave 0.6760556697845459 again, bit for bit; `resume` ran on
(1.0 → 2.017 s in a second); `count` 601 and 0 refused (400); `stop` during
`step_frames 300` answered `ok: false`, "Stepped 108 of 300"; `step_frames`
with no run "Nothing is running: play first." Clicked through `/input`:
Pause while stopped held the next Play, Step stepped one 1/60 s, Pause again
resumed, each with its `[Action]` line. Clicks through `/input` miss about
one time in three on these buttons and on Play alike (3 of 8 on Play,
untouched by M2): the mouse is not queued, so a `/screenshot` meant as the
frame between can be the frame that began before the press — M3's first
item.
After the ABI bump (build 672) the project was compiled anew and the same
60 steps gave 0.6760556697845459 again; `scene.json` was untouched (Box y 5).

- `GameHost` (`src/Runtime/Contexts/Game/GameHost.{h,cpp}`): `isPaused`,
  steps owed, `Pause`/`Resume`/`StepFrames`, cleared in `StopRun` and
  `StartRun`. `GameHost::Update` as designed.
- `SceneService::Step(float deltaTime, bool playing)` and `StepPhysics` on the
  handed delta (`src/Runtime/Contexts/Game/SceneService.cpp`);
  `SceneGame::Update` passes it. `IGame` and `GameFrame` keep their shape and
  Cities already hands `SceneGame::Update` its `deltaTime`, but
  `SceneService::Step` is a runtime service's signature, so the module ABI
  goes 57 → 58 (and M4's bump is 58 → 59).
- Commands in `RegisterGameHostCommands` (`GameHostCommands.cpp`), so a player
  has them too; buttons per D4 in the top bar.
- Verify on a scene with a box dropped from y = 5: `play`, `pause`, read y;
  wait 2 s, y unchanged to the last digit; `step_frames 60` → y equals the
  headless harness's value after 60 steps (memory: headless-physics-harness)
  to 1e-5; two runs of the same steps agree bit for bit; `stop` restores y = 5
  and clears `paused`.

### M3 — Input for MCP agents — DONE (build 673)

Built as designed, with two findings. `viewport` is where the game was last
drawn — the Game view's 16:9 frame while it is shown, the whole column in the
Scene view — rather than the Game view's alone, so `click` in game space
aims at what is on screen. Frames come at the display's rate (about 120 a
second on a ProMotion screen), so `holdFrames` is not game time:
`press_keys` answers the game time that passed (`gameSeconds`), and `click`
moves the pointer a frame before it presses, since a button takes a press
only where the pointer already was.

Verified through `ghost-mcp.py` itself over JSON-RPC (port 9092): the five
tools listed; a click at (0.1206, 0.1073) on the Game view turned the Start
button's text from "Start" to "Started" during play and did nothing stopped
("the game ignored it: it is not running"); Right held for 30 frames moved
the PlayerController cube 1.25 (15 physics steps at 5 units a second), and
not at all with Play off; an unknown key name was refused with the names;
while the tools held the lock another agent's `play` got 423 naming them,
and after `release` it ran; 20 clicks on Pause through `click` toggled it 20
times, and 20 raw `/input` clicks with down and up back to back and no frame
between toggled it 20 times (before M3, 5 of 8 on Play); `scroll` 3 notches
in the Scene view zoomed 100 % to 146.7 %; `type_text` put "read_l" in the
command palette's field.

- `AgentServer` (`src/Runtime/Contexts/Services/AgentServer.cpp`): mouse into
  the queue, the press-and-release rule, applied in `ProcessEvents`.
- `viewport` in the `game` state section (`GameHostCommands.cpp`, from the
  rectangle `GameHost` was given this frame).
- `ghost-mcp.py`: the D1 tools and `release`, the key-name table,
  `space: "game"` mapped through `viewport`.
- Verify on a project with the UI-objects Start button (ui-objects.md): `play`;
  `click {"x": …, "y": …, "space": "game"}` at the button's centre →
  `get_object` shows its text "Started"; `press_keys ["Right"] holdFrames 30`
  on a PlayerController cube → x grew by 30 × 5 / 60 = 2.5 (± one step); the
  same with Play off answers "the game ignored it" and x is unchanged; after
  the tools the lock is held by this agent (`get_state` `agentServer`) and
  another agent's `play` gets 423; `release` frees it and the user's mouse
  works at once; a lock left alone lapses after 120 s.

### M4 — Create and duplicate — DONE (build 674, module ABI 59)

Verified on the worktree's editor (port 9092): `create_object` cube → "Cube"
(MeshRenderer and Collider, half-extents 0.5) and again "Cube (1)", text
named Score at position [0, 3, 0] → y 3, all three in `scene.json` at once;
"Faller" from a components array with a Rigidbody, held, played and stepped
240 times → rested at 0.295 on the ground (half-height 0.3), Stop put it at
4; `undo` took it out of the game and the file, `redo` back; `duplicate_object`
Box → "Box (1)", then "Box (1)" → "Box (2)", each right after Box on disk with
the same components; a sphere made during a run left the file alone and Stop
took it away; an unknown component type, a preset with components, preset
"cone" (400) and an object nobody has were refused with why; Cmd+D on Player
made and selected "Player (1)" (`[Command] duplicate_object (key Cmd+D)`); the
Hierarchy menu, opened by a right click through `/input`, showed Duplicate,
Delete and the six Create rows, and its Create Sphere and Duplicate each made
one undo step. A copy of Cities built under ABI 59 (7.5 s), opened with its
8 objects and took a `create_object` that `undo` took back. A key binding
reads keys frame by frame, so a chord sent through raw `/input` needs a frame
between its events, as `press_keys` gives them.

- `IGame::CreateObject`, `DuplicateObject` (`src/Runtime/Contexts/Game/IGame.h`),
  `SceneGame` (`SceneGame.cpp`, beside `RestoreObject`), the presets in the
  editor (`EditorUIProjectSceneCommands.cpp`), the undo step (as
  `CommitDeletion`'s, reversed), the Hierarchy menu items, Cmd+D in `BindKeys`.
- `GHOST_MODULE_ABI_VERSION` 58 → 59 (`GameModule.h`); README/CLAUDE.md where
  `IGame`'s virtuals are listed (the "Authoring" line).
- Verify: `create_object {"name": "Box", "preset": "cube"}` → listed, drawn
  (`get_object` bounds), in `scene.json` on disk; again → "Box (1)"; a
  `components` array with a Rigidbody and a Collider → it falls during `play`;
  `undo` → gone from `/objects` and the file; `redo` → back; during a run the
  file is unchanged and `stop` removes it; Cities (rebuilt by the editor)
  opens and runs.

### M5 — Export as a command — DONE (build 676)

Built as designed, with what the code had not said: the export left no
outcome behind, only a status line, so `EditorUIExportScene::Outcome` (run
number, succeeded or cancelled, message, path, size, signature) is written as
it ends and `export_project` waits on its own run; and Cancel never reached
an editor-built export, whose worker went on and finished behind the closed
screen, so it now checks between its steps and takes away what it made. An
export started by the command is not revealed in Finder (it takes the user's
focus). A failed export's screen stays 3 s, during which another is refused
with that reason.

Verified on the worktree's editor (port 9092): with nothing open, "No project
is open."; `export_project` → "Exported and signed …/export/New Project.app",
15 175 321 bytes, `signatureVerified` true, and `codesign --verify --deep
--strict` by hand exit 0; PlugIns held game.dylib and Resources/project only
project.json and scene.json; the exported player, started by hand, answered
on 9090 with module Scene, running, and the scene's 12 objects. A copy of
Cities with the module cache removed: `cancel_export` 1.5 s in answered
"Cancelled; nothing was left behind" once the compile ended (6.4 s), its
`export_project` the same with `cancelled` true, and no Cities.app was left.
With a source edited outside the editor: "This project's code is not trusted
yet"; at once again: "The last export's screen is still up"; 3.5 s later the
export succeeded. Not checked here: Windows (no signature; the running-player
refusal is Windows-only, macOS replaces a running bundle).

- `EditorUIExportScene`: the work behind the button into a method the command
  calls, its outcome kept for the reply; `export_project`, `cancel_export`.
- Verify: `export_project` on a new project → the `.app` path, `codesign`
  passed; open it, its agent server answers `get_state` (close the editor
  first, CLAUDE.md); a second export while that player runs → `ok: false`,
  "Close the running game first"; `cancel_export` mid-way → `ok: false`,
  cancelled, no half-written bundle left.

Docs in the commit that changes them: CLAUDE.md "Verify without hands" (the
MCP input tools, `read_log`, pause), BUILD.md if a script changes,
SCENES.md for the new buttons and Cmd+D, and the skill
(`.claude/skills/editor-commands/SKILL.md`) for `read_log` as the way to check
a command's log line.

## Acceptance

- A Claude Code session with only the `ghost-engine` MCP tools — no `curl`, no
  file edits — makes a ground, a falling box and a Start button, plays the game,
  clicks the button and moves a cube with the arrow keys, pauses and steps to
  read the box's height at a chosen step, reads the log lines its own build
  caused, and exports the project and confirms the signature.
- Every new edit is one undo step and saved as the inspector's are; every new
  command is in the palette (or deliberately not, if it takes an argument
  that is not a choice), in `/commands`, and has its key where it has one.
- Cities builds against the bumped ABI and behaves as before; the existing
  commands' answers keep their keys.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-23 at the user's request ("önce bunları
> planlayalım"), after a review of how well agents can drive the editor found
> five gaps in what the commands and the MCP server offer. Decided by the user
> the same day: D1 (b), the input tools keep the lock; D2 (a), D3 (b), D4 (a)
> and D5 (a) as recommended. M1–M5 DONE on 2026-10-23 in the `ai-chat`
> worktree (`../project-engine-ai-chat`, branch ai-chat, builds 669–676, module
> ABI 59), one commit each; not merged or pushed. File:line references are
> snapshots of 2026-10-23 — grep the symbol.
