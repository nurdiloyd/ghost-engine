# Ghost Engine — Post-Pipeline Roadmap (vetted 2026-07-15)

**Status:** closed (2026-09-19): P1, P2 and part of P10 landed; later plans took over.

Produced by a 20-agent audit: 6 subsystem surveys → 3 ideation lenses
(agentic-AI / playable-game / editor-UX) → merge → per-proposal adversarial
feasibility review against the actual source. All 10 proposals below were
judged feasible; efforts are the *corrected* estimates from the vet pass.

## Bugs found during the audit (fix regardless of roadmap)

1. [ ] **OPEN — `/apikey` writes the raw key to disk.** `ExecuteAIPrompt` pushes the user
   message + `SaveCurrentChat()` (AIService.cpp:354-355) *before* the `/apikey`
   intercept, so `​/apikey sk-...` lands in `chat_log.txt` and renders in the
   chat UI. It is only filtered from API replay.
2. [ ] **OPEN — A hung request bricks the AI for the session.** curl has no `--max-time`;
   `isAIGenerating` stays true forever, and there is no cancel/retry. Also,
   prompts sent while a request is in flight are silently dropped (bail at the
   `compare_exchange`, AIService.cpp:343, before the message is added).
3. [x] **FIXED in 7e74b24 — Chat-switch scene hijack.** The worker pushes the parsed SceneSpec to
   `pendingScenes` unconditionally (AIService.cpp:498-499) while the JSON
   routes to the captured chat — a reply landing after a chat switch replaces
   the *visible* scene with another chat's scene.
4. [ ] **OPEN — Truncated replies dump raw half-JSON into chat.** `StripSceneBlock` needs
   a closing fence; `stop_reason` is never checked, so a max_tokens-truncated
   block is displayed verbatim and the scene silently vanishes.
5. [ ] **OPEN — `RunProcessCaptureStdout` ignores the child exit status** — curl network
   failures surface as "Unexpected response format".

## The core architectural finding

**The model edits blind.** `StripSceneBlock` runs *before* the reply enters
`chatHistory` (AIService.cpp:501), and that stripped history is all the model
ever sees. `activeSceneJson` is never injected back into the prompt, so on
turn N+1 the model must reconstruct the scene from its own prose — and the
full-REPLACE contract deletes anything it forgets. Fixing this (inject
`activeSceneJson` into the request; ~20 lines, main-thread capture under the
existing `chatMutex`) is the prerequisite for incremental edits, tools,
vision, and hand-editing. Every other AI feature produces garbage without it.

## Recommended order

**Phase 0 — days:** bug fixes above + scene-context injection (milestone 1 of
P1). Immediately makes 10-turn editing conversations reliable.

**Phase 1 — the playable-game trio (~1.5-2 weeks):** P2 input → P3 collisions
+ spawn/destroy → P4 game state + HUD. Acceptance test: "make a game where I
dodge falling blocks" → press Play → actually play it. Also slot in P9
undo milestone 1 (~1 day) since full-REPLACE makes bad replies destructive.

**Phase 2 — the agentic loop:** P7 error feed (milestone 1) → P6 vision
self-check → P5 tool-use loop (flagship, large). Then P8/P10 editor UX.

## Vetted proposals

| # | Proposal | Effort (vetted) | Wow | Fnd | Depends on |
|---|----------|-----------------|-----|-----|------------|
| P1 | DONE (6060fbd, 7e74b24) — Scene ground truth: inject scene into context + `ghost-scene-edit` ops | medium (M1: small) | 4 | 5 | — |
| P2 | DONE (8d3c72e) — Lua input API (`input.isDown/pressed/axis`) | **small** (vetted down) | 5 | 5 | — |
| P3 | PLANNED (`physics.md`, 2026-09-24: velocityX/Z, collisions, `onCollision`, raycast; spawn/destroy/find not yet) — Collision events + `scene.spawn/destroy/find` + velocityX/Z | **medium** (vetted down) | 5 | 5 | P2 helpful |
| P4 | Game state `game.score/win/lose/restart` + HUD via existing DrawText | medium (heavy end) | 4 | 4 | P3 (onCollision) |
| P5 | Agent tool-use loop (get_scene_state, apply_scene, set_play_mode) + lifecycle hardening | large (1.5-3 wk) | 5 | 5 | P1, P7 |
| P6 | Vision self-check (screenshot → image block → one repair turn) | medium (top of band) | 5 | 4 | curl @tempfile fix |
| P7 | Error ring buffer + console drawer + AI self-repair turn | medium (M1: 2-3 days) | 4 | 4 | — |
| P8 | PLANNED (`scene-authoring.md`, 2026-09-21) — Click-to-select + hierarchy + inspector with round-trip, for every game through `IGame` | large (M1: medium) | 5 | 5 | **P1 + serializer** (both landed) |
| P9 | Scene undo/redo + per-message scene history | medium (M1: ~1 day) | 4 | 4 | — |
| P10 | PARTIAL (8d5b1f4: Scene view orbit/pan/dolly) — Camera orbit/zoom (edit) + `camera.follow` (play) | medium (small if arrow-key demo cut) | 3 | 3 | P2 for follow demo |

## Key traps the vet pass found (read before building)

- **P1:** don't build `SerializeScene(registry)` — merge deltas POD-to-POD in
  the worker and keep full-replace as the only registry write path; registry
  serialization can bake simulated state (OnPlayStop restores transforms but
  not Lua-mutated physics fields). `find("```ghost-scene")` prefix-collides
  with `ghost-scene-edit` — dispatch edit tag first. Entity names are the only
  op key and aren't unique — add a uniqueness rule to the prompt.
- **P2:** per-frame `pressed()` edges die on zero-substep frames (~half of all
  frames at 120Hz) — latch until a frame that runs ≥1 substep, consume on the
  first substep. Build state from RecordKey events, *never* glfwGetKey polling
  (agent-server `/input` keys never satisfy polling). Needs a 5-line
  `BendGUI::IsAnyInputActive()` accessor over `s_activeInput`.
- **P3:** replace the transform-only `playSnapshot` with re-applying a retained
  `lastAppliedSpec` on Stop (simpler AND spawn/destroy-safe). Cached
  pointer-userdata aliases after entt swap-and-pop on destroy — prompt must
  forbid caching entity userdata. Collision needs enter/exit pair tracking
  keyed by a new monotonic runtime id. Add X/Z damping or push-out slides
  entities out of the fixed camera forever.
- **P4:** `game.restart()` from inside a Lua callback is a sol2 re-entrancy
  trap — latch a pendingRestart flag, act after the dispatch loop.
- **P5:** worker blocked on a tool CV + `Shutdown()` joining first = deadlock
  at quit; every CV wait needs (result || canceled || shutdown). Tool turns
  can't be persisted in flat {sender,text} chat format. Tool results must be
  frame-latched (scenes apply a game-phase later; frozen during Play). Drop
  apply_scene_edits + streaming from v1.
- **P6:** base64 retina PNG as a curl argv element blows macOS 1 MiB ARG_MAX —
  switch to `--data-binary @tempfile` first. Screenshot must be an ephemeral
  turn (placeholder persisted, substituted at message-build; precedent: the
  /apikey filter). Capture is one frame late (editor phase renders before game
  phase applies). Physics is frozen outside Play — prompt must explain
  authored-position screenshots or the model "fixes" intentional mid-air setups.
- **P7:** repair turns can't call ExecuteAIPrompt from the worker (self-join
  crash) — deferred queue drained only when idle, one attempt per reply.
  System messages need [System]: support in LocalDataService load AND filtering
  from API replay. Instrument unknown-mesh fallback at apply time, not in the
  per-frame MeshLibrary::Get.
- **P8:** shipping the inspector without P1 is a data-loss trap (next AI reply
  clobbers hand edits). Selection must be name-keyed (registry.clear recycles
  ids). No new bend-gui scroll work needed for hierarchy — BeginScrollView is
  caller-owned; drag-number/checkbox/color widgets ARE new hand-built work.
- **P9:** snapshot raw scene-JSON strings, not SceneSpec (no serializer
  exists; JSON is what persistence + reapply already speak). Per-chat stacks,
  cleared on chat switch/new/delete. Cmd mods aren't injectable via /input —
  add 'undo'/'redo' /exec commands for loopback verification.
- **P10:** scroll delta + Alt state + text-focus are all private/missing —
  each needs a small new public API (BendGUI::GetScrollDeltaY,
  IGLBridge::IsKeyDown, IsTextInputActive).

The per-proposal plan sketches from the audit session were not kept; P1 and P2
have their own plan files beside this one.

## Log

### Status until 2026-11-15

> **Status: PARTIALLY DONE** (updated 2026-09-19) — P1 and P2 landed (see their plans),
> P10 partially landed as 8d5b1f4 (Scene view orbit/pan/dolly). Bug 3 is fixed;
> bugs 1, 2, 4 and 5 are still open (a fix sketch is in
> `dev-process-2026-09.md`, Phase 1, unscheduled). File:line references date from 2026-07-15 —
> grep the symbol.
