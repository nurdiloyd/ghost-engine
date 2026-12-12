# P1 — Scene ground truth: inject the real scene into context + incremental edit ops

**Status:** done (2026-07-18).

From `.claude/plans/roadmap-2026-07.md` (P1). Vetted feasible, effort medium
(milestone 1 alone is small). Verified against source 2026-07-15.

## Problem

The model edits blind. `SceneParser::StripSceneBlock` runs before the reply is
pushed to `chatHistory` (AIService.cpp:501), and that stripped history is all
that is replayed as multi-turn context (AIService.cpp:392-415). The persisted
`activeSceneJson` is never injected into the prompt. Since the contract is
full-scene REPLACE ("entities you omit are deleted", kArchitectSystemPrompt),
any entity the model forgets on turn N+1 is silently destroyed.

## Milestone 1 — inject scene ground truth (small, ships alone, commit separately)

All changes in `ghost-engine-source/src/Contexts/Editor/AI/AIService.cpp`.

1. In `ExecuteAIPrompt`, inside the existing `chatMutex` block (lines 352-360,
   where `capturedChatId` / `capturedHistory` are snapshotted), also capture:
   `std::string capturedSceneJson = chatSvc->activeSceneJson;`
   Main-thread capture, worker only reads its copy — no threading change.
2. Pass it into the worker lambda. When building `llmRequest`, replace
   `llmRequest["system"] = kArchitectSystemPrompt;` (line 420) with the prompt
   plus a dynamic suffix:
   - Non-empty scene:
     `\n\nCURRENT SCENE (ground truth — exactly what exists in the 3D world
     right now, including results of all earlier turns):\n```json\n<json>\n```\n
     Base any change on THIS, not on memory of the conversation.`
   - Empty: `\n\nCURRENT SCENE: (empty — no entities exist yet.)`
3. Build & verify (see Verification). Expected: a 10-turn conversation
   ("add a tree… make the ball red… double the tower height") never loses an
   entity — impossible before this change.

~20-30 lines. Do NOT restructure the worker; that comes with P5/P6.

## Milestone 2 — `ghost-scene-edit` incremental ops

### 2a. POD delta types — `ghost-engine-source/src/Contexts/Game/SceneSpec.h`

Add beside `SceneSpec` (keep the file free of entt/sol includes; header comment
explains why):

```cpp
struct EntityEditSpec         // partial fields: std::optional marks presence
{
    std::string op;           // "add" | "update" | "remove"
    std::string name;         // the entity addressed (required)
    std::optional<float> x, y, z, scaleX, scaleY, scaleZ;
    std::optional<std::string> mesh, colorHex;
    std::optional<float> mass, velocityY;
    std::optional<bool> isStatic;
    std::optional<std::string> collider;
    std::optional<std::string> script;
};
struct SceneEditSpec { std::vector<EntityEditSpec> ops; };
```

### 2b. Parser + serializer — `ghost-engine-source/src/Contexts/Game/SceneParser.{h,cpp}`

- **Fix the fence-tag prefix collision first**: `LocateSceneBlock` uses
  `reply.find("```ghost-scene")` (SceneParser.cpp:24), which also matches
  `​```ghost-scene-edit`. Generalize to `LocateBlock(reply, tag, bounds)` that
  requires the char after the tag to be `\n`, `\r`, space, or end — and have
  the ghost-scene lookup skip matches that are actually `ghost-scene-edit`.
- `TryParseEdit(reply, SceneEditSpec&)` + `ExtractEditBlock` +
  `StripSceneBlock` extended to strip whichever block type is present
  (edit tag checked FIRST).
- `SerializeSpec(const SceneSpec&) -> std::string`: canonical JSON using the
  SAME field names `TryParseJson` reads — note the asymmetry: JSON `mesh` /
  `color` / `collider`, NOT the component names meshName/colorHex/colliderType
  (SceneParser.cpp:111-121). Round-trip property: TryParseJson(SerializeSpec(s))
  reproduces s. nlohmann handles script-string escaping.
- `ApplyEdits(SceneSpec& base, const SceneEditSpec&)` POD-to-POD:
  - `add` = upsert (replace existing entity with the same name, else append)
  - `update` = merge present fields into the FIRST name match; no-op if absent
  - `remove` = erase ALL name matches
  (Prompt mandates unique names, but the merger must be total anyway —
  `playSnapshot` already shows models emit duplicates.)

### 2c. Worker dispatch — `AIService.cpp` reply lambda (around lines 486-502)

- Check for an edit block BEFORE the full-scene path. On edit: parse
  `capturedSceneJson` → base `SceneSpec` (empty spec if empty/invalid),
  `ApplyEdits`, `SerializeSpec` → merged JSON. Set `replySceneJson` = merged
  JSON and push the merged FULL `SceneSpec` through the existing
  `pendingScenes` path. Full-replace stays the only registry write path — do
  NOT touch `SceneService::ApplyScene`, do NOT build a registry serializer
  (it can bake simulated state: OnPlayStop restores transforms only).
- **Fix the chat-switch hijack while here**: today the worker pushes to
  `pendingScenes` unconditionally (AIService.cpp:498-499) while the JSON
  routes to the captured chat (520-537) — a late reply replaces the VISIBLE
  scene with a backgrounded chat's scene. Move the push decision into the
  final `chatMutex` block: push to `pendingScenes` only when
  `activeChatId == capturedChatId`; the JSON still persists to the owning
  chat either way. (Nested pendingScenesMutex-inside-chatMutex is safe — no
  path takes them in reverse order — but keep scopes tight.)

### 2d. Prompt contract — `kArchitectSystemPrompt` (AIService.cpp:32-71)

- Keep the full ghost-scene block for NEW scenes / total rework.
- For CHANGES to an existing scene, mandate exactly one `ghost-scene-edit`
  block: `{ "ops": [ { "op": "update", "name": "Red Cube", "transform": {...} }, ... ] }`
  (schema mirrors entity fields; only present fields change).
- Rules to state: entity names MUST be unique; never emit both block types in
  one reply; never emit an edit block when the CURRENT SCENE is empty; the
  ground-truth scene in context is the base all edits apply to.
- Expect prompt iteration — the dominant cost of milestone 2 is contract
  reliability, not C++. Budget live re-testing.

## Verification (both milestones — do not skip)

Launch via `.claude/launch.json` config "ghost-engine" (starts the app +
loopback agent server on 127.0.0.1:9090). Scene apply is frozen during Play —
run tests with Play OFF.

1. `POST /exec` to inject prompts; `GET /screenshot` to read the framebuffer;
   inspect `<Constants::ProjectsDir()>/<id>/scene.json` after each turn
   (`ghost-engine-workspace/debug-data/projects/` for the development build).
2. M1 acceptance: 10-turn cumulative-edit conversation, zero forgotten entities.
3. M2 acceptance: "add a tree" → edit block with one add op; "remove the tree"
   → remove op; scene.json is always full canonical JSON that TryParseJson
   accepts; reopening the chat rebuilds the merged scene.
4. Chat-switch race: send a prompt, switch chats before the reply lands,
   confirm the visible scene is NOT replaced and the owning chat's scene.json
   IS updated.
5. Legacy: an old chat with a full-scene contract still loads and full-replace
   replies still work (fallback path untouched).

## Out of scope (separate roadmap items)

Registry serializer / inspector round-trip (P8), tool-use loop (P5), streaming,
and Phase-0 bugs not touched here: /apikey persisted to chat_log.txt, curl
--max-time/cancel, stop_reason/truncation surfacing, exit-status checking.

## Conventions

Follow `rules.md`: Allman braces, no single-line control blocks, descriptive
names. Match SceneParser.cpp's existing style (it complies); don't import
AIService.cpp's K&R style into new files. Commit each milestone separately
after its verification passes.

## Log

### Status until 2026-11-15

> **Status: DONE** — Milestone 1 landed as 6060fbd, Milestone 2 as 7e74b24 (2026-07-18).
> File:line references are snapshots — grep the symbol.
