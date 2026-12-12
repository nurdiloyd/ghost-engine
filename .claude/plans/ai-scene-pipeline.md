# Ghost Engine: Wiring AI Structured Output into a Live 3D Scene

**Status:** done (2026-07-14).

This is a self-contained handoff plan for a fresh Claude Code session. It turns
the AI Architect's text replies into real entities that render in 3D, simulate
physics, and run Lua behavior. Every integration point below is grounded in a
real `file:line` that was read during planning — re-read them before editing.

---

## Current state

### What already works
- **Anthropic backend.** `AIService::ExecuteAIPrompt` (`ghost-engine-source/src/Contexts/Editor/AI/AIService.cpp:397` onward) builds a JSON body (`model = "claude-opus-4-8"`, `max_tokens = 16000`, `system = kArchitectSystemPrompt`, `messages`) and POSTs it to `https://api.anthropic.com/v1/messages` via a shell-free `RunProcessCaptureStdout` (posix_spawn + curl) helper. The API key comes from `ANTHROPIC_API_KEY` or `Constants::AnthropicApiKeyFile`.
- **System prompt.** `kArchitectSystemPrompt` (`AIService.cpp:30-41`) already describes the exact component model (Name/Transform/Render/Physics/Script) and asks for `update(entity, dt)` Lua. It does NOT yet mandate a machine-parseable block — Stage 1 tightens it.
- **Multi-turn history.** The worker replays the full captured chat history into the `messages` array (`AIService.cpp:322-345`), skipping `/apikey` turns and any leading assistant turn (Anthropic requires the first message to be `user`).
- **Response handling.** It concatenates all `content[].type == "text"` blocks into `responseChatText` (`AIService.cpp:395-411`) and pushes `{"AI", responseChatText}` into `ChatService::chatHistory` under `chatMutex` (`AIService.cpp:424-441`).
- **Existing main-thread marshalling.** The agent HTTP server enqueues `AgentEvent`s under `agentEventsMutex` (`AIService.h:36-44`, pushed at `AIService.cpp:170-171,185-186`) and they are drained on the **main thread** in `AIService::ProcessRequests` (`AIService.cpp:229-240`), which is called first thing in `EditorUI::Render` (`EditorUI.cpp:61-62`). **This is the pattern to reuse for scene data.**

### What is missing
- **The reply is never parsed.** `responseChatText` is pure chat text; nothing reads it as structured data.
- **Components are inert data.** `Infrastructure/Components.h:7-39` defines `NameComponent`, `TransformComponent` (x/y/z + scaleX/Y/Z), `PhysicsComponent` (mass/isStatic/colliderType/velocityY), `RenderComponent` (meshName default `"cube.obj"`, colorHex default `"#FFFFFF"`), and `ScriptComponent` (scriptCode + `sol::environment env` + `sol::function updateFunc` + initialized). Nothing instantiates them.
- **No ECS, no Lua, and neither header has ever been compiled.** EnTT and sol2/Lua 5.4 are linked (`CMakeLists.txt:102`) but there is **zero** `entt::` or `sol::` usage in `src`. `Components.h` (which `#include <sol/sol.hpp>`) is included by **no** translation unit, so sol2/entt template + flag compatibility is completely unproven. This is why Stage 0 exists.
- **`GameContext` is an empty shell.** Its ctor registers no services (`GameContext.cpp:4-6`) and `Update()` calls `UpdateAll()` on an empty locator (`GameContext.cpp:13-15`).
- **No 3D rendering.** The whole app is 2D immediate-mode. BendGUI uses `glm::ortho(0, width, height, 0)` (top-left origin, `BendGUI.cpp:398`). There is no perspective, camera, depth clear, or mesh anywhere. The center "Game Panel" is two nested `BendGUI::DrawPanel` rectangles in `EditorUIProjectScene::DrawGamePanel` (`.../ProjectScene/EditorUIProjectScene.cpp:77-114`), the inner rounded panel drawn last at `:112`.
- **Play mode is cosmetic.** `g_isPlaying` (`std::atomic<bool>`, declared `extern` in `EditorUIProjectScene.h:18`) only drives the pulsing border in `DrawGamePanel` (`EditorUIProjectScene.cpp:90-110`); it starts no simulation.

### Frame model (verified)
- `Contexts::MasterUpdate` runs `_EDITOR->Update()` **then** `_GAME->Update()` (`Contexts.cpp:18-21`).
- `_EDITOR->Update()` → `UpdateAll()` → `UIService`/`EditorUI::Render` (`EditorUI.cpp:53`). Inside `Render`: `ProcessRequests()` runs first (`:62`), then `BendGUI::BeginFrame` (`:83`), then `activeScene->DrawScene` (`:84`, which reaches `DrawGamePanel`), then `EndFrame` (`:85`).
- `BendGUI::BeginFrame` sets `glEnable(GL_BLEND)` + `glDisable(GL_DEPTH_TEST)` (`BendGUI.cpp:357-359`); `EndFrame` sets `glDisable(GL_BLEND)` + `glEnable(GL_DEPTH_TEST)` (`BendGUI.cpp:374-376`). **No `glClear` of depth happens anywhere.**
- `_GAME->Update()` runs AFTER the editor already drew this frame. So a scene enqueued during `ProcessRequests` in frame N is applied by a game-phase service in frame N and first rendered in frame N+1 (~1 frame lag; up to ~2 if a `renderMutex.try_lock()` miss skips a `MasterUpdate`, `ApplicationContextController.cpp:46-51`).
- `ServiceLocator::ShutdownAll` shuts services down in **reverse** registration order (`ServiceLocator.h:41-45`). In `EditorContext` the order is Window, Time, Platform, Log, UI, Chat, AI (`EditorContext.cpp:12-19`), so `AIService::Shutdown` runs **first**, while `ChatService` is still alive. Objects are freed later at `delete _EDITOR` / `delete _GAME` in `DeactivateContexts` (`Contexts.cpp:23-27`).

---

## Scene JSON contract

**Chosen Anthropic approach: a fenced ` ```ghost-scene ` block inside the normal text reply** (NOT native tool-use). Rationale: the request/response plumbing (`AIService.cpp:346-350` body build, `:395-411` text extraction) stays exactly as-is; we only parse the text we already receive. Native tool-use would require restructuring the request body and parsing `tool_use` blocks — deferred as an open question.

**Chosen reconciliation: declarative full-scene REPLACE.** On any change the model restates the COMPLETE desired scene; the engine clears and rebuilds the registry. This is the simplest correct contract. Its one hazard — wiping live physics/script state when a reply lands during Play — is resolved by the Stage 4 policy (freeze scene application while `g_isPlaying`).

Schema (all fields optional except `name`; defaults mirror `Components.h:7-39`):

```json
{
  "entities": [
    {
      "name": "Red Cube",
      "transform": { "x": 0, "y": 5, "z": 0, "scaleX": 1, "scaleY": 1, "scaleZ": 1 },
      "render":    { "mesh": "cube.obj", "color": "#FF0000" },
      "physics":   { "mass": 1.0, "isStatic": false, "collider": "box", "velocityY": 0.0 },
      "script":    "function update(entity, dt)\n  entity.transform.y = entity.transform.y + dt\nend"
    }
  ]
}
```

**Lua calling convention (locked, must match the binding in Stage 5):** scripts define `function update(entity, dt)` and access `entity.transform.<field>` / `entity.physics.<field>`. The engine builds a fresh Lua table `entity = { transform = <ref>, physics = <ref> }` each call and invokes `updateFunc(entity, dt)`. The prompt example above and the Stage 5 binding are deliberately identical — do not let them drift.

Prose stays OUTSIDE the fenced block. The parser is tolerant: a missing or malformed block is skipped and never fatal.

---

## Threading model (hard constraints — apply to every stage)

1. **The AI reply runs on a worker thread; the registry, Lua, and GL live on the main thread.** The worker may only produce a plain-POD `SceneSpec` (strings/numbers) and enqueue it under a mutex. It must never touch `entt::registry`, any `sol::state`, GL, or `Contexts::Get<SceneService>()`.
2. **Cross-thread handoff reuses the existing pattern.** Worker enqueues `SceneSpec` into an `AIService`-owned, mutex-guarded queue. `AIService::ProcessRequests` (main thread, `EditorUI.cpp:62`) drains it and forwards to `SceneService`. This mirrors `agentEvents`/`ProcessRequests` (`AIService.cpp:229-240`) and keeps every registry mutation on the main thread.
3. **The worker thread must be joinable, not detached (Stage 0).** `AIService.cpp:443` currently `.detach()`es. Because the worker dereferences `Contexts::Get<ChatService>()` (`AIService.cpp:424`) with no synchronization against shutdown, and `Contexts::Get` only `assert`s non-null (compiled out under `NDEBUG`, `Contexts.h:26-30`), a late reply after `delete _EDITOR` is a latent use-after-free today. Adding a scene path widens it. An atomic "appAlive" gate is a TOCTOU half-measure — the thread must be **joined**. Store it as a member and `join()` in `AIService::Shutdown()` (which runs before any context is freed).
4. **sol2/Lua is single-threaded.** Every `open_libraries`, environment creation, script load, `updateFunc` cache, and `updateFunc` call happens on the main thread only.
5. **BendGUI GL state must be restored.** The 3D pass runs mid-frame after `BeginFrame` set blend-on/depth-off. It must enable+clear depth itself (scissored to the panel), then restore depth-off/blend-on and reset `glViewport` to the full framebuffer, or later UI panels break.

---

## Stages

### Stage 0 — Build/link smoke test + worker-thread lifecycle hardening
**Goal:** prove EnTT + sol2 + `Components.h` actually compile and link in this toolchain, and make the AI worker joinable, BEFORE any feature code depends on them. This isolates first-ever header/flag friction and closes the shutdown UAF up front.

**Files:** new throwaway `ghost-engine-source/src/Contexts/Game/_EcsSmoke.cpp`; `AIService.h`; `AIService.cpp`; `CMakeLists.txt` (reconfigure only).

**Steps:**
1. Create `_EcsSmoke.cpp`: `#include <entt/entt.hpp>`, `#include <sol/sol.hpp>`, `#include "Infrastructure/Components.h"`. In a free function `void EcsSmokeTest()`: instantiate `entt::registry r;` create an entity + `emplace<TransformComponent>`; instantiate `sol::state lua; lua.open_libraries(sol::lib::base, sol::lib::math);` run `int v = lua.script("return 1+1");` and `LogService::Log` the value. Call `EcsSmokeTest()` once from `main.cpp` startup (or `EditorContext::Activate`).
2. **Re-run CMake configure** — `CMakeLists.txt:69` uses `file(GLOB_RECURSE SRC_FILES ...)`, which does NOT pick up new `.cpp` files on a plain `make`/`ninja`. Delete/refresh the CMake cache in `build/` and reconfigure. Repeat this in every later stage that adds a file.
3. In `AIService.h`, add `std::thread replyThread;` as a member (next to `agentApiThread`, `:41`).
4. In `AIService.cpp`, replace `std::thread([...]{...}).detach();` (`:321`/`:443`) with assignment to the member: before launching, `if (replyThread.joinable()) replyThread.join();` (safe — `isAIGenerating` compare-exchange already serializes requests, so a joinable thread here is a finished prior request), then `replyThread = std::thread([...]{...});`.
5. In `AIService::Shutdown()` (`:207-227`), add `if (replyThread.joinable()) replyThread.join();` at the top. This runs during `_EDITOR->Deactivate()` reverse-order shutdown (AIService first, `ChatService` still alive), before `delete _EDITOR`/`delete _GAME`, so no worker can outlive any context.

**Verification:** app boots; log shows the smoke result (`2`) and a successful `entt`/`sol` init with no build errors. AI chat still replies normally. Stress test: send a prompt and immediately quit while the reply is in flight — clean exit, no crash (previously a latent UAF).

**Risks:** sol2 is notorious for heavy template errors and RTTI/exception flag requirements — surfacing them here (not mid-feature) is the whole point. Joining in `Shutdown` blocks briefly on an in-flight curl; acceptable at quit. Remove `_EcsSmoke.cpp` (or gate it behind a flag) once Stage 2 lands.

### Stage 1 — AI emits `ghost-scene` JSON; parse on worker, log on main thread
**Goal:** prove the AI→data contract end to end with no registry, GL, or Lua. Keep the worker to string+enqueue only; do all logging on the main thread (LogService's `TeeBuffer` is unlocked, `LogService.cpp:6-8`, so worker-side `Log` could garble output).

**Files:** new `Contexts/Game/SceneSpec.h`, `Contexts/Game/SceneParser.h/.cpp`; `AIService.h`; `AIService.cpp`.

**Steps:**
1. `SceneSpec.h`: plain-POD `EntitySpec` (name; optional transform/render/physics fields with the `Components.h` defaults; `std::string script`) and `SceneSpec { std::vector<EntitySpec> entities; }`. **No `entt`/`sol` includes** — this type crosses the thread boundary.
2. `SceneParser::TryParse(const std::string& reply, SceneSpec& out)`: locate the ` ```ghost-scene ` fence, `nlohmann::json::parse` the inner text in `try/catch`, map fields into `EntitySpec` filling defaults. Return false (skip) on any failure.
3. Tighten `kArchitectSystemPrompt` (`AIService.cpp:30-41`): require exactly one ` ```ghost-scene ` fenced block containing the schema above; require that **on any change the model restates the COMPLETE desired scene, including unchanged entities**; keep prose outside the block; keep the `update(entity, dt)` / `entity.transform` convention explicit.
4. In `AIService.h` add a mutex-guarded queue: `std::mutex pendingScenesMutex; std::vector<SceneSpec> pendingScenes;`.
5. In the worker, right after `responseChatText` is assembled (`AIService.cpp:407`, still inside the `try`), call `SceneParser::TryParse`; on success push the `SceneSpec` onto `pendingScenes` under `pendingScenesMutex`. Optionally strip the fenced block from `responseChatText` before the chat push (`:424`) so users see only prose (see open question 6).
6. In `AIService::ProcessRequests` (`:229-240`, main thread), after the `agentEvents` loop, drain `pendingScenes` under lock and `LogService::Log` each entity's name/pos/color/hasScript.

**Verification:** launch; type "make a red cube at height 5" → a main-thread log line with the parsed name/position/color. "hello" → no error, no scene log. "make two cubes" → two entities logged (deterministic within one reply).

**Risks:** model formatting drift → tolerant parser + explicit schema. Count regressions if the model forgets to restate the full scene → mitigated by the prompt mandate in step 3; use the single-reply "make two cubes" prompt as the deterministic check.

### Stage 2 — `SceneService` (EnTT registry) applies scenes on the main thread
**Goal:** stand up the entity store and the main-thread apply path. Full-scene replace. Log applied count. Still no rendering, no Lua.

**Files:** new `Contexts/Game/SceneService.h/.cpp`; `GameContext.cpp`; `AIService.cpp`.

**Steps:**
1. `class SceneService : public IGameContextUnit`. **Member declaration order (locked for Stage 5 safety): `sol::state lua;` FIRST, then `entt::registry registry;`.** Members are destroyed in reverse order, so `registry` (holding `ScriptComponent`s that reference `lua`) is destroyed before `lua`. Also keep `std::vector<SceneSpec> pendingScenes;` (drained in `Update`). Include `<entt/entt.hpp>` and `<sol/sol.hpp>`.
2. `EnqueueScene(SceneSpec spec)`: append to the service's `pendingScenes`. This is called only from the main thread (`ProcessRequests`), so no mutex is needed here — document that invariant.
3. `SceneService::Update()` (main thread via `GameContext::Update` → `UpdateAll`, `Contexts.cpp:20`): if `pendingScenes` non-empty, take the LAST spec (newest full scene), `registry.clear()`, then for each `EntitySpec` create an entity and `emplace` `NameComponent`/`TransformComponent`/`RenderComponent`/`PhysicsComponent` (skip `ScriptComponent` until Stage 5). Clear `pendingScenes`. Log the applied entity count.
4. Register in `GameContext` ctor (`GameContext.cpp:3-5`): `contextLocator.AddService<SceneService>();` (mirrors `EditorContext.cpp:12-19`). `Contexts::Get<SceneService>()` then routes to `_GAME` via `is_base_of_v<IGameContextUnit>` (`Contexts.h:22-25`).
5. Change `AIService::ProcessRequests` (Stage 1 step 6): instead of only logging, forward each drained `SceneSpec` via `Contexts::Get<SceneService>()->EnqueueScene(std::move(spec))`. This is main-thread and editor-phase — safe. **Re-run CMake configure** for the new files.

**Verification:** "make two cubes" → game-phase log "Applied 2 entities". A follow-up "make a red cube and a blue sphere" → log "Applied 2 entities" (full replace). No crash on repeated prompts or on quit-with-reply-in-flight (Stage 0 join still holds).

**Risks:** registry mutated only in `Update` (main, game phase). `EnqueueScene` must never be reachable from the worker. `Contexts::Get<SceneService>` asserts registration — register in the ctor (step 4) before any lookup. Full replace resets any future simulation — addressed by the Stage 4 play-mode policy.

### Stage 3a — Isolated 3D GL pass (hardcoded cube, state hygiene only)
**Goal:** prove a depth-tested 3D draw can live inside the Game Panel without corrupting any other BendGUI panel. NO camera math and NO registry dependency yet — isolate the shared-GL-state and coordinate-mapping risk.

**Files:** new `Contexts/Game/SceneRenderer.h/.cpp`; `Bridges/GLBridge.h/.cpp`; `EditorUIProjectScene.cpp`; `GameContext.cpp`.

**Steps:**
1. `class SceneRenderer : public IGameContextUnit`, registered in `GameContext` ctor. Its GL resources (shader program with `u_mvp` + `u_color`, a 36-vertex cube VAO/VBO) are created **lazily on the first `Render()` call** — guaranteed main-thread with the GL context current. Keep ALL GL calls out of any worker path.
2. Add scissor to `GLBridge` (it already wraps `glViewport` at `GLBridge.cpp:114-116`): `EnableScissor(x,y,w,h)` (`glEnable(GL_SCISSOR_TEST)` + `glScissor`) and `DisableScissor()`.
3. `SceneRenderer::Render(int fbX, int fbY, int fbW, int fbH)` for now draws ONE hardcoded cube with a fixed MVP (identity or a trivial fixed matrix — a self-occluding orientation so depth is observable). Sequence: save nothing fancy; `Viewport(fbX,fbY,fbW,fbH)`; `EnableScissor(fbX,fbY,fbW,fbH)`; `glEnable(GL_DEPTH_TEST)`; `glClear(GL_DEPTH_BUFFER_BIT)` (honors scissor); draw the cube via `glDrawArrays(GL_TRIANGLES,0,36)`.
4. **Restore state before returning:** `DisableScissor()`; `glDisable(GL_DEPTH_TEST)`; `glEnable(GL_BLEND)` (match BendGUI mid-frame state, `BendGUI.cpp:357-359`); reset `Viewport(0,0,fullFbW,fullFbH)` (else later panels are squished). BendGUI re-binds its own program+VAO on every `DrawPanel` (`BendGUI.cpp:396,413`), so leaving a foreign VAO/program bound is safe — only blend/depth/scissor/viewport matter.
5. Hook at the end of `DrawGamePanel` after the inner panel (`EditorUIProjectScene.cpp:112`): compute the inner-panel rect in framebuffer pixels. BendGUI uses top-left ortho and scales by `scaleX = fbWidth/width, scaleY = fbHeight/height` (`BendGUI.cpp:382-383`; grab `fb`/`win` sizes as done in `EditorUI::Render:77-79`). Convert: `x = innerX*scaleX; w = innerW*scaleX; h = innerH*scaleY;` and **Y-flip** for glViewport's bottom-left origin: `y_gl = fbHeight - (innerY + innerH)*scaleY`. Call `Contexts::Get<SceneRenderer>()->Render(x, y_gl, w, h)`.
6. Depth buffer: `GLBridge::Initialize` (`GLBridge.cpp:15-27`) sets no `GLFW_DEPTH_BITS`, but GLFW defaults it to 24, so a depth buffer exists. Verify empirically with the self-occluding cube; only add `glfwWindowHint(GLFW_DEPTH_BITS, 24)` if `glGetIntegerv(GL_DEPTH_BITS)` reports 0. **Re-run CMake configure** for new files.

**Verification:** the hardcoded cube appears inside the Game Panel and is visibly depth-correct (near faces occlude far). Crucially: the sidebar, chat panel, and toolbar still render intact after the 3D pass, across window resize and on a Retina display (state fully restored, viewport reset). If nothing shows OR other panels corrupt, the failure is localized to this stage's GL/coordinate code — no camera or registry variables involved.

**Risks:** depth management; viewport/scissor leak corrupting later panels; DPI/Y-flip mapping. All isolated here on purpose.

### Stage 3b — Camera + registry-driven rendering
**Goal:** replace the hardcoded cube with one cube per `RenderComponent`+`TransformComponent` entity, viewed through a real perspective camera. This is the app's first `glm::perspective`/`glm::lookAt` (only `glm::ortho` existed, `BendGUI.cpp:398`).

**Files:** `SceneRenderer.cpp`.

**Steps:**
1. Build MVP = `perspective(fov, aspect, near, far) * lookAt(eye, target, up) * model`, where `aspect = fbW/fbH` of the panel rect and `model` = translate(transform.x,y,z) · scale(scaleX,Y,Z). Pick a fixed eye/target for now (e.g. looking at the origin from `(0, 3, 10)`).
2. Add a `colorHex` → `vec4` helper; pass per-entity color to `u_color`.
3. In `Render`, iterate the registry **fresh every frame** — `registry.view<TransformComponent, RenderComponent>()` — and draw a cube per entity. **Never cache an `entt::entity` handle across frames**; `registry.clear()` (Stage 2) recycles ids and invalidates handles.
4. Keep the exact save/restore sequence from Stage 3a.

**Verification:** "make a red cube" → a red cube in the panel; "make two cubes" → two cubes at their authored positions/scales. Resize + Retina still correct; other panels intact. Note the ~1-frame apply/render lag (enqueue in editor phase, apply in game phase, render next frame) — cosmetically negligible; document it.

**Risks:** perspective/aspect math; stale-handle hazard (mitigated by fresh `view` each frame); one-frame lag.

### Stage 4 — Physics in play mode (fixed timestep, name-keyed snapshot, freeze-on-apply)
**Goal:** "make it fall / bounce" works under Play, with deterministic-ish stepping and correct Play/Stop semantics that survive AI replies.

**Files:** `SceneService.h/.cpp` (reads `extern std::atomic<bool> g_isPlaying;` from `EditorUIProjectScene.h:18`).

**Steps:**
1. **Play/Stop policy (resolves the REPLACE-vs-simulation conflict):** while `g_isPlaying.load()` is true, `SceneService::Update` does NOT apply pending scenes — hold them in `pendingScenes` and apply on the next Stop (falling edge). This prevents an AI reply from wiping a running simulation mid-play.
2. **Snapshot keyed by name, not entity id.** On the Play rising edge, snapshot each entity's `TransformComponent` into a `std::unordered_map<std::string /*NameComponent.name*/, TransformComponent>`. Name is stable across `registry.clear()`; `entt::entity` ids are recycled and would dangle. On the falling edge, restore transforms by name and zero every `velocityY`.
3. **Fixed timestep accumulator.** `Time::DeltaTime()` is clamped to `0.016f` whenever it exceeds `0.1f` (`TimeService.cpp:17-19`) and `MasterUpdate` is skipped entirely on a `renderMutex.try_lock()` miss (`ApplicationContextController.cpp:46-51`), so raw dt fed into integration is framerate-dependent and jumpy. Accumulate real dt and step physics in fixed `1.0/60.0` substeps, clamping max substeps per frame (e.g. 5) as a spiral-of-death guard.
4. Per fixed step, for each non-static `PhysicsComponent` entity: `velocityY -= GRAVITY*h; transform.y += velocityY*h;` with a floor bounce at `floorY` (`velocityY = -velocityY * restitution`). GRAVITY/floorY/restitution are constants (see open question 5).
5. Leave the cosmetic border (`EditorUIProjectScene.cpp:90-110`) and the play/stop button (`PlayClicked`) untouched — they already toggle `g_isPlaying`.

**Verification:** cube at height 8 → Play → falls and bounces → Stop → snaps back to height 8 with zero velocity. **Play-during-edit test:** while playing, type "make it red" → the running simulation is NOT reset mid-air; the new scene applies only after Stop.

**Risks:** integration determinism (mitigated by fixed step); name collisions in the snapshot map (document that names should be unique; last-writer-wins otherwise); floor/gravity tuning.

### Stage 5 — Lua `update(entity, dt)` via sol2 (main-thread only)
**Goal:** compile and run per-entity Lua behavior that mutates the live components, matching the locked `update(entity, dt)` / `entity.transform` contract.

**Files:** `SceneService.h/.cpp`.

**Steps:**
1. `SceneService` already owns `sol::state lua` declared BEFORE `registry` (Stage 2 step 1). In `Bind()`: `lua.open_libraries(sol::lib::base, sol::lib::math)`; register usertypes **by member pointer** so field writes propagate: `lua.new_usertype<TransformComponent>("Transform", "x",&TransformComponent::x, "y",&TransformComponent::y, "z",&TransformComponent::z, "scaleX",..., ...)` and `lua.new_usertype<PhysicsComponent>("Physics", "velocityY",&PhysicsComponent::velocityY, "mass",..., "isStatic",...)`.
2. Scene apply (extend Stage 2 step 3): for an `EntitySpec` with non-empty `script`, `emplace<ScriptComponent>` with `scriptCode = script`, `initialized = false`. **Never compile on the worker** — only store text.
3. In `Update`, **before** dispatch: for each `ScriptComponent` with `initialized == false`, create `env = sol::environment(lua, sol::create, lua.globals())`, load `scriptCode` into `env` inside `try/catch(const sol::error&)` (log + skip on failure, never crash), cache `updateFunc = env["update"]`, set `initialized = true`. `sol::environment`/`sol::function` are Lua-registry handles and survive `entt` component pool relocation, so caching them is safe.
4. Dispatch: if `g_isPlaying` and `updateFunc.valid()`, per entity, **fetch the component references fresh right before the call** — `auto& t = registry.get<TransformComponent>(e); auto& p = registry.get<PhysicsComponent>(e);` (never cache a component reference across any `emplace`, which can relocate pools). Build a table matching the contract: `sol::table entity = lua.create_table(); entity["transform"] = &t; entity["physics"] = &p;` — **pass POINTERS** (`&t`/`&p`), because sol2 pushes a pointer as reference-userdata over the live object, whereas passing a value/`T&` pushes a COPY and mutations are lost. Then call as a `sol::protected_function`: `updateFunc(entity, dt)` inside `try/catch`, logging and continuing on error. Drive `dt` from the same fixed substep as physics (Stage 4 step 3).
5. `Shutdown()`: call `registry.clear()` explicitly before the state is torn down (belt-and-suspenders on top of the member-order guarantee), so no `ScriptComponent` destructor ever unrefs a dead `lua_State`.

**Verification:** "add a cube that spins" (script rotates/moves it) → Play animates it, Stop resets it. A deliberately broken script (e.g. `entity.nope.x = 1`) logs an error and the app keeps running. Confirm a script that sets `entity.transform.y` actually moves the rendered cube (proves pointer-userdata mutation reaches the registry).

**Risks:** value-vs-pointer userdata (the classic sol2 trap — pointers are mandatory); calling-convention drift vs the prompt (locked in the contract section); component-reference dangling across `emplace` (fetch fresh each call); lifetime/destruction order (locked by member order + `registry.clear()` in `Shutdown`).

### Stage 6 — Multiple meshes / colors / camera polish
**Goal:** sphere mesh, distinct per-entity colors, a ground plane, simple lighting, and a camera that frames the scene.

**Files:** `SceneRenderer.cpp`; new `Contexts/Game/MeshLibrary.h/.cpp`.

**Steps:**
1. `MeshLibrary`: a hardcoded table of built-in meshes — `cube.obj` (Stage 3) plus a procedurally generated UV-sphere for `sphere.obj`; unknown `meshName` falls back to cube. Add a minimal `.obj` loader ONLY if real asset files are introduced (scope guard).
2. Add vertex normals + a single-directional Lambert term in the shader.
3. Draw a ground plane at `floorY` (shared with Stage 4) for spatial reference; optional grid.
4. Camera: fit an AABB over all entity positions and place an orbit/framing camera; keep all draws inside the panel scissor.

**Verification:** "make a red cube and a blue bouncing ball" → two distinct meshes and colors, both simulate under Play; camera frames both.

**Risks:** asset-pipeline scope creep (stay cube+sphere unless `.obj` assets are added); keep the camera within the panel scissor.

---

## Open questions

1. **Contract mechanism:** fenced ` ```ghost-scene ` JSON (chosen — no request/response plumbing changes) vs Anthropic native tool-use (more robust, but requires restructuring the body at `AIService.cpp:346-350` and parsing `tool_use` blocks instead of text at `:395-411`).
2. **Reconciliation:** full-scene REPLACE (chosen) vs incremental upsert-by-name. REPLACE + the Stage 4 "freeze while playing" policy is sufficient for the planned demos; upsert-by-name would allow live editing during Play but needs stable identity + add/modify/remove reconciliation.
3. **Play/Stop persistence:** snapshot+restore transforms on Stop (chosen, name-keyed) vs persisting simulated positions back into the authored scene.
4. **Depth buffer:** assumed present (GLFW default 24-bit; `GLBridge::Initialize` sets no hint). Confirm empirically in Stage 3a via a self-occluding cube / `glGetIntegerv(GL_DEPTH_BITS)`; add `GLFW_DEPTH_BITS` only if a driver reports 0.
5. **World/camera constants:** default entity scale, `floorY`, GRAVITY, restitution, FOV/eye distance, fixed vs orbitable camera.
6. **Show or hide the `ghost-scene` block in chat:** strip it before the chat push (`AIService.cpp:424`) for clean prose, or leave it visible for debugging.
7. **Timestep:** fixed `1/60` accumulator (chosen, Stage 4) vs raw clamped `Time::DeltaTime()` (`TimeService.cpp:17-19`) — resolved in favor of fixed step.
8. **Native tool-use migration:** if reliability of the fenced block proves insufficient in practice, revisit question 1 as a follow-up.

## Log

### Status until 2026-11-15

> **Status: DONE** — all stages landed 2026-07-14 as e064992, a26fbfa, aec8c04, 5632e2b,
> d66183d, 54c8498, ff1b8d7, 770eeb4, a29e7de. Kept as the design record; the
> "Current state" section below describes the code *before* this work, and
> file:line references are snapshots — grep the symbol.
