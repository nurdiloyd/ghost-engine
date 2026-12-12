# P2 — Lua input API: keyboard-driven player during Play

**Status:** superseded (2026-09-27) by native-behaviours.md.

From `.claude/plans/roadmap-2026-07.md` (P2). Vetted feasible, effort SMALL
(~150-200 lines across 6 files + one prompt section). Verified against source
2026-07-15. This is the single biggest playability unlock: there are zero
references to input anywhere in `Contexts/Game/` today, so every generated
scene is look-only.

## Goal

Scripts can read keyboard state during Play:

```lua
input.isDown("right")    -- held
input.pressed("space")   -- edge: went down since last consumed step
input.released("space")  -- edge: went up
input.axis("horizontal") -- -1/0/+1 from left/right (and a/d); "vertical" from up/down (w/s)
```

Acceptance: "make a cube I can move with arrow keys" works end-to-end from
chat, and typing in the chat box never moves the cube.

## Design rules (each one prevents a specific verified failure)

1. **Event-driven only — never `glfwGetKey` polling.** State must be built
   from `RecordKey(key, action)` calls fed by BOTH the GLFW key callback and
   the agent-server key replay (`/input {type:"key"}` events, replayed at
   AIService.cpp:275). BendGUI::ProcessKey already shows the polling failure
   mode: it polls glfwGetKey for modifiers, which remotely injected keys never
   satisfy. If input polled, the AI agent could never play its own game.
2. **Always record raw state; gate at Lua-read time.** Do NOT suppress
   BendGUI::ProcessKey during Play (that would break Cmd+C and text fields)
   and do NOT stop recording when a text field has focus (that causes stuck
   keys when focus changes while a key is held). The Lua closures simply
   return false/0 unless `g_isPlaying && !textInputFocused`.
3. **Edges must survive zero-substep frames.** Scripts run only inside the
   fixed-timestep substep loop (SceneService::StepPhysics, SceneService.cpp:
   126-135, FixedTimestep 1/60). On a 120 Hz display roughly half of render
   frames run zero substeps — a per-render-frame `pressed` flag cleared at
   frame end vanishes before any script sees it. And a frame that runs two
   substeps must not fire `pressed` twice (double-jump bug). Semantics:
   latch edges as they arrive; expose them during the FIRST substep of the
   next frame that runs at least one substep; clear for subsequent substeps
   of that frame; leave held-state (`isDown`) untouched throughout.
4. **Ignore GLFW repeat** (`action == 2`) when recording edges; it would
   re-fire `pressed` on OS key-repeat.

## Implementation steps

### 1. `BendGUI::IsAnyInputActive()` — bend-gui/src/BendGUI.h + BendGUI.cpp

The focused-text-field state is the file-static `std::string* s_activeInput`
(BendGUI.cpp:55). Add a public accessor next to ProcessKey/ProcessChar/
ProcessScroll (BendGUI.h:50-52): `bool IsAnyInputActive();` returning
`s_activeInput != nullptr`. ~5 lines.

### 2. NEW `ghost-engine-source/src/Infrastructure/Input.h` + `Input.cpp`

Static facade in the style of Time.h (main-thread only — producers and the
consumer all run on the main thread, no locking needed; say so in the header
comment). State: `bool keyDown[GLFW_KEY_LAST+1]` (or a fixed-size array using
a plain int cap to avoid including GLFW in the header), latched pressed/
released sets, active-step pressed/released sets, and a `textInputFocused`
flag published by the editor each frame.

API sketch (descriptive names per rules.md):
- `RecordKey(int key, int action)` — press → down + latch pressed; release →
  up + latch released; repeat ignored.
- `PublishTextInputFocus(bool focused)` — called once per frame by EditorUI.
- `BeginScriptStep(bool firstSubstepOfFrame)` — first substep: move latched →
  active; later substeps: clear active.
- Read side used by the Lua closures: `IsKeyDown/WasPressed/WasReleased(int key)`
  + `IsGameInputAllowed()` (= g_isPlaying && !textInputFocused; take the
  playing flag as a parameter or read the same `extern std::atomic<bool>
  g_isPlaying` SceneService.cpp:14 already declares).

CMake globs sources (CMakeLists.txt:69 GLOB_RECURSE), so no build-file edit —
re-run cmake so the glob picks the new .cpp up.

### 3. Producers — two one-line hooks

- `EditorUI.cpp:41-43` key-callback lambda: add `Input::RecordKey(key, action);`
  beside `BendGUI::ProcessKey(key, action);`. Also in `EditorUI::Render`
  (near the ProcessRequests call at line 61) publish focus once per frame:
  `Input::PublishTextInputFocus(BendGUI::IsAnyInputActive());`
- `AIService.cpp:275` agent-event replay: add `Input::RecordKey(ev.key,
  ev.action);` beside the existing `BendGUI::ProcessKey` call. The /input
  endpoint already accepts `{type:"key", key:<glfw code>, action:0|1}`
  (AIService.cpp:189-191) — no server change needed.

### 4. Lua binding — `SceneService::Bind()` (SceneService.cpp:16-39)

Register a global `input` table with isDown/pressed/released/axis closures
plus a key-name → GLFW-code map (left=263, right=262, up=265, down=264,
space=32, enter=257, lshift=340, a–z=65–90, 0–9=48–57). Scripts see the
global through the per-entity env fallback to `lua.globals()` (InitializeScripts,
SceneService.cpp:245). Closures short-circuit to false/0 when game input is
not allowed (rule 2). Unknown key names return false, never error.

Keep SceneService decoupled from bend-gui: the closures consult the Input
facade only — the BendGUI focus query lives in EditorUI (step 3), mirroring
how g_isPlaying is consumed via extern rather than including editor headers
(comment precedent at SceneService.cpp:11-13).

### 5. Substep wiring — `SceneService::StepPhysics()` (SceneService.cpp:116-143)

Inside the while loop, before `RunScripts`: `Input::BeginScriptStep(steps == 0);`
Nothing at frame end — latched edges persist across zero-substep frames by
construction (rule 3).

### 6. Prompt contract — `kArchitectSystemPrompt` (AIService.cpp:32-71)

Add an "Input API" section: exact function names and the key-name list; input
exists ONLY during Play (Play button); keyboard-driven entities should set
physics.isStatic = true; one worked example (arrow-key movement using
input.axis with a speed constant times dt). Budget 1-2 live prompt iterations
before "make a cube I can move with arrow keys" reliably emits a correct
script.

## Verification (loopback agent server; launch config "ghost-engine")

1. Plumbing first, no prompt change: create a test scene by /exec-ing a chat
   prompt that DICTATES the exact script verbatim ("create one entity named
   Player, isStatic true, with exactly this script: …input.axis…"), or
   temporarily enqueue a hardcoded SceneSpec (delete before commit).
2. Click Play via `POST /input` mouse down+up (button center ≈ 640,26 at a
   1280-wide window), then `POST /input {type:"key", key:262, action:1}`,
   `GET /screenshot`, `{... action:0}`, screenshot again — cube moved right.
3. Focus test: click into the chat input, send letter key + char events —
   they must type into the chat and NOT move the cube; then click elsewhere
   (unfocus) and confirm keys move the cube again.
4. Edge test: a script using `pressed("space")` to teleport up once per tap —
   verify single fire per tap (no double-fire, no dropped taps).
5. After the prompt update: /exec "make a cube I can move with arrow keys",
   Play, drive it via /input keys, screenshot. Stop restores the authored
   position (playSnapshot path — unchanged by this feature).

## Coordination note

A parallel session is implementing P1 (scene ground truth), which also edits
AIService.cpp — specifically ExecuteAIPrompt and kArchitectSystemPrompt. This
feature's AIService.cpp changes are small and additive (one RecordKey line at
the event replay; one new prompt section). If P1 lands on master first, rebase
and re-apply the prompt section on top of the revised prompt; both sections
are independent additions.

## Out of scope

Entity-entity collision, spawn/destroy, camera follow, game.score/win/lose
(P3/P4/P10 — this feature deliberately stays input-only), and any /input
server changes. Follow rules.md (Allman braces, descriptive names, no
single-line control blocks) — SceneService.cpp and SceneParser.cpp show the
target style. Commit after verification passes; do not push unless asked.

## Log

### Status until 2026-11-15

> **Status: DONE, then SUPERSEDED** — landed as 8d3c72e. Superseded on 2026-09-27 by
> `native-behaviours.md`: Lua left the build in its M3, and a behaviour reads the
> keyboard through `ghost::Input` in `GhostBehaviour.h` (`IsDown`, `Pressed`,
> `Released`, `Axis`, and `ghost::Key` in place of these key names). File:line
> references are snapshots — grep the symbol.
