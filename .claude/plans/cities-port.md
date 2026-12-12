# Cities port — run project-cities as a native game on Ghost Engine

**Status:** done (2026-09-20).

> Superseded in part by cities-on-scene-game.md (2026-10-11): Cities is a
> `SceneGame` drawn by the engine's SceneRenderer, its roads and buildings scene
> objects, and the editor builds it; CityRenderer, CMake and the tests are gone.

Source game: `/Users/nurdogan/Development/GitHub/project-cities` (Unity 6, URP, 36 C#
files / 6,198 lines, one namespace `ProjectCities`). A top-down city builder: the
player draws roads that snap to a 15°/1 m grid, the network is re-derived as a
graph with junction geometry and rebuilt as three procedural meshes, cars drive
the graph, and buildings are placed on a roadside cell grid. No economy, no save,
no menus, no touch. Mouse + keyboard only.

## Verdict

Two different "conversions" were considered; only the second is feasible.

1. **The game as a Ghost Engine *project*** (scene.json + per-entity Lua edited
   through chat): not possible today and not worth building toward. The game is
   global systems — `RoadGraph.Build` re-derives the whole network on every change
   (`Core/RoadNetwork.cs:39-50`, `Core/RoadGraph.cs:93-120`) and feeds one full mesh
   rebuild (`Roads/RoadNetworkRenderer.cs:80-134`). That is a C++ system, not an
   `update(entity, dt)` script.
2. **The game as a native C++ game hosted by Ghost Engine**, reusing the engine's
   window, GL, EnTT, Lua, BendGUI, CMake and agent-server infrastructure: feasible
   and unusually well suited. 56% of the C# is pure logic; 1,910 lines
   (`Geometry2D`, `Polyline`, `OccupancyMap`, `RoadGraph`, `RoadNetwork`,
   `RoadsideGrid`, `Settings`, `JunctionGeometry`, `TrafficRouter`) reference no
   Unity object at all. The Unity features it actually leans on fit in one table
   (below). Every gap is a subsystem the engine needs anyway to become a real
   runtime; this port is the excuse to build them.

## Goal

`Ghost Engine N - Debug.app` → Home → "Cities" opens the game in the viewport panel.
The player draws a road with the mouse, hears the unit ticks, watches a car drive
it, and places a building beside it — matching the Unity build frame for frame in
geometry (verified numerically, see Verification), and close enough visually.

## Decisions (taken 2026-09-20, as proposed)

- [x] **Unlock the fixed Game camera.** CLAUDE.md lists "The Game view camera is FIXED"
  under *Decisions we will not re-litigate* (`WorldConstants.h:19-23`,
  `SceneRenderer.cpp:278`). The city needs a spring-arm RTS camera
  (`CameraRig/CityCameraRig.cs:20-114`). Proposed wording: fixed **by default for AI
  scenes**; a native game supplies its own view/projection. Update CLAUDE.md in the
  same commit.
- [x] **A native game mode beside the AI scene mode.** Today the only entity creation
  path is `SceneService::ApplyScene` (`SceneService.cpp:291-336`): `registry.clear()`
  then Name+Transform+Render+Physics on every entity. Roads, ghost previews and the
  HUD do not fit that shape. Proposal: an `IGame` interface hosted by `GameContext`
  with its **own** `entt::registry` and systems; `SceneService` is untouched.
- [x] **Editor-only gizmos: dropped.** The length readout, lane labels ("gidiş"/"geliş"),
  buildable grid and node markers are `Gizmos`/`Handles` and invisible in a Unity
  build already (`Visuals/GizmoDraw.cs:20-30`, `Scripts/README.md:78-80`). They are left
  out of the port; re-implementing them as real geometry is a *feature* to weigh after
  M3, not a port step.

## Gap table (load-bearing Unity features, exhaustively)

| Game needs | Engine today | Work |
|---|---|---|
| Dynamic mesh: pos/normal/uv, UInt32 indices, re-upload on dirty (`Core/MeshBuffers.cs:50-66`) | Two static meshes, pos+normal only (`MeshLibrary.cpp:20-23, 115-135`) | `DynamicMesh` in MeshLibrary; vertex format gains UV |
| 3 PNG textures (`circle`, `squircle`, `squircle-min`; 9-slice borders read from sprite metadata `Tools/RoadTool.cs:99-104`) | stb_image only inside BendGUI for toolbar icons (`BendGUI.cpp:12, 1198, 1224`) | `Infrastructure/TextureLoader` in the engine; borders become config numbers |
| Lit opaque + alpha-blended textured unlit, ZWrite off, opaque→transparent order (`Rendering/MaterialFactory.cs:14-62`) | One Lambert program, no blending (`SceneRenderer.cpp:21-53`) | Second GLSL program; two-pass draw |
| Rotation (cars `Quaternion.LookRotation`, camera yaw) | `TransformComponent` has no rotation (`Components.h:11-18`) | Game-side transform with yaw or quaternion; engine `TransformComponent` unchanged |
| Spring-arm camera: WASD pan, Q/E yaw, wheel dolly 6–50 m, 55° pitch | Fixed 3/4 camera | See decision 1; `SceneRenderer::Render` takes a view/proj from the game |
| Mouse position, buttons, scroll; keyboard (`Input/KeyboardMouseInput.cs:18-103`) | Keyboard facade only (`Input.h`); mouse consumed by BendGUI | Extend `Input` with mouse state fed from GLFW callbacks and `/input {type:"mouse"|"scroll"}` |
| One screen ray vs ground plane (`Input/GroundPointer.cs:35`) | Nothing | Analytic ray/plane, ~5 lines |
| PCM synthesis + `PlayOneShot`, 87 MP3 samples (`Audio/ClipFactory.cs:99-101, 184-186`, `Audio/RoadToolSfx.cs:110`) | No audio at all | Vendor **miniaudio** (single header, mp3 decoder built in) under `src/Plugins/`; `AudioService` with `PlayBuffer(float*, n)` and `PlayFile(path)` |
| HUD: two buttons top-left (`UI/BuildHUD.cs:33-60`) | BendGUI available to editor scenes | Game draws with BendGUI inside the viewport panel |
| Spawn/destroy (cars), a post-update phase (`RoadNetworkRenderer.LateUpdate`) | `ApplyScene` only | Game registry + `Update`/`LateUpdate` in `IGame` |
| `Time.deltaTime`, `Time.unscaledTime` | TimeService exists | none |

## Milestones

### M0 — Skeleton and hosting (engine) — **DONE 2026-09-20**

- New CMake module `ghost-cities-source/` beside the three existing ones
  (`/CMakeLists.txt`, README "Layout"). Own `src/` and `assets/`. Sources gathered
  with `file(GLOB)` like the others; `export-debug.sh --reconfigure` after adding.
- `src/Contexts/Game/IGame.h`: `Load()`, `Update(deltaTime)`, `LateUpdate()`,
  `Render(viewport)`, `DrawHud(viewport)`, `Unload()`, plus a `GameViewport` carrying the
  panel rectangle in BOTH framebuffer pixels and window points.
- Home scene gets a "Cities" entry (`EditorUIHomeScene`, see SCENES.md).
- Acceptance met: the ground plane and the highway end markers render in the panel
  through the new path, the HUD ticks, and Play/Stop still runs the AI scene.

**Three things landed differently from the sketch above. They stand.**

1. **`GameHost` is a service, not a member of `GameContext`.** `Contexts::Get<T>()` only
   reaches services, and the two consumers (`SceneService::Update`, `DrawGamePanel`) both
   find it that way. It is registered first in `GameContext.cpp`, owns the
   `std::unique_ptr<IGame>`, and holds the GL state contract for the 3D pass in
   `RenderActiveGame` so no game has to repeat it.
2. **The game owns its renderer** (`ghost-cities-source/src/Rendering/CityRenderer`),
   rather than driving `SceneRenderer`. `SceneRenderer` draws the AI registry through a
   camera the editor owns, which is not what the city needs; sharing it would have meant
   bending both. **This moves M1 item 3 and retires M1 item 4** — see M1.
3. **`Infrastructure/GLProgram`** (new, not in the plan) holds `CompileShader`/
   `LinkProgram`. Both renderers needed them; `SceneRenderer`'s private copies were
   deleted in favour of it.

### M1 — Engine gaps — **DONE 2026-09-20** (three commits, not six)

1. `MeshLibrary`: vertex struct gains `uv`; `DynamicMesh { Upload(vertices, indices) }`
   using `glBufferData` orphaning, `GL_UNSIGNED_INT` indices.
2. `Infrastructure/TextureLoader`: stb_image is already compiled in bend-gui; move a
   thin loader into the engine (do not edit `bend-gui-source/src/stb/**`).
3. `CityRenderer` (not `SceneRenderer`, see M0 note 2): second program (textured, unlit,
   `u_color` tint, alpha blend, depth test on / write off), opaque pass then transparent
   pass. Its lit program gains the UV attribute the dynamic meshes carry.
4. ~~`SceneRenderer::Render` overload taking explicit view/projection~~ — **retired**. The
   game never calls `SceneRenderer`; `CityRenderer::BeginFrame` already builds its own
   view and projection, and the RTS rig replaces the placeholder there in M3.
5. `Input`: mouse X/Y in window points, three buttons with pressed/released edges,
   scroll delta. Same event-only rule as keys (`Input.h:11-13`) so the agent server can
   drive it. Gate at read time, not record time, as `p2-lua-input-api.md` rule 2.
6. `AudioService` (Editor context, `IContextUnit`): miniaudio device, 32 voices,
   master volume. Init/shutdown on the main thread; mixing on miniaudio's thread,
   over atomics rather than a lock.

**What landed differently.**

- **Items 1–3 went in one commit**, because MeshVertex growing a UV forces the
  renderer change in the same breath; items 5 and 6 are their own. The plan said
  six commits; three is what the work actually separates into.
- **`AudioService` takes clips, not buffers per call.** `PlayBuffer(vector)` would
  copy or alias a buffer the caller may free, and the road tool ticks dozens of
  times a second from the same handful of sounds. So: `CreateClip(samples)` /
  `LoadClip(path)` once, `Play(clip, volume)` thereafter. Clips live until
  shutdown, which is right for a session's worth of tuning changes and would be
  wrong for streaming, which this game does not do.
- **miniaudio is fetched as the single header**, by URL like Lua, because its
  repository ships a CMakeLists that would build tests and examples. Configured
  once in `MiniaudioConfig.h`: device and decoders in, engine and node graph out.
- **The agent server's `/input` gained a `button` field** (0/1/2, default left).
  Not in the plan, but the road tool finishes on right-click, so without it M3
  could never be verified headless.
- **`CityRenderer::GroundPointUnder`** landed here rather than in M3: it is the
  gap table's ray/plane row, and it is what makes the pointer verifiable.
- The three sprites and all 87 ratchet samples came over early, as M1's fixtures
  rather than as M4's assets.

### M2 — Port the pure core — **DONE 2026-09-20** (two commits)

Mechanical translation, file by file, ~3,450 lines. `Vector2/3` → `glm::vec2/vec3`,
`Mathf` → `<cmath>`/glm, `List<T>` → `std::vector`, `ListPool` → local vectors,
`System.Random(seed)` → `std::mt19937` with the same seed semantics (bit-exact output
is not required, determinism is).

| Unity file | Lines | Notes |
|---|---:|---|
| `Core/Geometry2D.cs` | 130 | verbatim |
| `Core/Polyline.cs` | 113 | verbatim |
| `Core/OccupancyMap.cs` | 93 | `std::unordered_map` with a cell hash |
| `Core/RoadGraph.cs` | 291 | verbatim |
| `Core/RoadNetwork.cs` | 93 | static registry → member of the game; keep the `Changed` callback |
| `Core/RoadsideGrid.cs` | 249 | verbatim |
| `Core/Settings.cs` | 336 | drop `[Tooltip]/[Range]`; keep `SnapSettings.Apply`/`ToUnits` (`:251-279`) |
| `Core/JunctionGeometry.cs` | 420 | verbatim |
| `Core/RoadGeometry.cs` | 776 | the four `Mesh`-filling entry points (`:535, 576, 627, 646`) target `MeshBuffers` only |
| `Core/MeshBuffers.cs` | 68 | `Apply(Mesh)` → `Upload(DynamicMesh&)` |
| `Traffic/TrafficRouter.cs` | 285 | verbatim |
| `Audio/ClipFactory.cs` | 206 | returns `std::vector<float>`; `AudioClip.Create` (`:99, 184`) removed |
| `Audio/RoadToolSfx.cs` | 317 | voice cache + variant selection; sample bank = directory listing |
| `Tools/IBuildTool.cs` | 53 | the interface; **`BuildingTool` moved to M3** |
| `Input/IGameInput.cs` | 54 | the port seam; `GameAction` enum, less the gizmo toggles |

**What landed differently.**

- **`BuildingTool` moved to M3.** The plan called it a state machine to port
  verbatim, but it reaches for `GroundPointer`, `BuildingCatalog`,
  `BuildingPlacer` and `GhostPreview` — all M3 systems. Porting it here would
  have meant four stubs to throw away. Its interface, `IBuildTool`, is here.
- **`MeshVertex` moved to its own engine header and `MeshBuffers` lost
  `Upload`.** The four whole-mesh builders now fill a buffer and the renderer
  uploads it. That is better layering on its own terms, and it is what lets
  `ghost-cities-core` be a library the test links without a window.
- **The module is two libraries now**: `ghost-cities-core` (the device-free
  solvers, which the test links) and `ghost-cities` (everything that needs the
  engine). Pure files outside `src/Core/` are listed by hand in the CMake rather
  than globbed, because which files are free of the device is a contract.
- **`RoadNetwork` is an object with one callback**, not a static with an event
  list. `TrafficRouter` is told to rescan rather than subscribing.
- **`RoadsideFootprint::Rotation` became `Yaw()`**: a quaternion for a box that
  only ever turns about Y, and the renderer takes an angle.
- **Synthesised clips are not sample-identical to Unity's.** `System.Random` and
  `std::mt19937` differ, so the noise differs. Determinism within the port is
  what the callers actually rely on, and that holds: same seed, same clip.

Acceptance: 155 checks pass (`run-tests.sh`), including all 24 golden cases
against Unity. Nothing skipped.

### M3 — Systems and tools — **DONE 2026-09-20**

- `RoadNetworkRenderer`: three `DynamicMesh` layers — asphalt (lit, `#1F1F21`), lane
  paint (lit, +0.02 m), node marks (unlit textured `circle.png`, +0.04 m) — rebuilt in
  `LateUpdate` when dirty (`RoadNetworkRenderer.cs:112-134, 300-314`).
- `GhostPreview` for the road tail (textured squircle strip + unit bars) and the
  building box; both alpha-blended (`Rendering/GhostPreview.cs`).
- `RoadTool` (`Tools/RoadTool.cs`, 431): snapping and latching (`:125-146, 356-429`), tail
  rebuild per frame, unit-bar ticks through `RoadToolSfx`.
- `BuildToolController`, `BuildingPlacer` (7 prefabs become a JSON table of box stacks;
  fit-to-footprint by AABB as `Buildings/BuildingPlacer.cs:63-79`).
- `TrafficSpawner` + `Vehicle` as entities with a yaw; `Vehicle` self-destroys at route end.
- `CityCameraRig`: `lerp(a, b, 1 - exp(-k·dt))` easing (`CityCameraRig.cs:76`).
- `KeyboardMouseInput` → `IGameInput` over the engine `Input` facade; wheel sign
  normalised as the Unity version does.
- `BuildHud`: two BendGUI buttons; tool state highlight.
- `CitiesGame : IGame` as the composition root, ported from
  `Bootstrap/CityBootstrap.cs` (fixed 100 m highway with two cube end markers `:198-246`).
- `BuildingTool`, which M2 deferred to here because its collaborators live here.

**What landed differently.**

- **`GhostPreview` is the mesh kind only.** The Unity class had a box variant too;
  a box needs no mesh of its own now that the renderer can draw one straight into
  the transparent pass, so the building ghost is one call rather than an object.
- **The HUD lays out before it draws.** Tools run in the update phase and the HUD
  draws after the world, but a click on a button must not also reach the world —
  so the rectangles are worked out from the viewport alone at the top of the
  update, and `PointerOverUi` answers truthfully in the same frame.
- **The road tool's length readout moved into the HUD.** It was a `Handles.Label`
  gizmo in Unity, which never appeared in a player build at all. This is the one
  place the third decision's "drop the gizmos" would have lost something real.
- **Buildings are a box-stack table, not prefabs.** Every Unity building is two to
  five scaled cubes parented to an empty, which is a data table wearing a
  prefab's clothes. A second exporter, `Assets/Editor/BuildingCatalogExporter.cs`
  (Tools ▸ Cities ▸ Export Building Catalog), writes it with each box's centre,
  size and material colour; the placer stretches the stack onto the footprint the
  same way `BuildingPlacer.PlacePrefab` scaled the instance.
- **Cars are a vector of structs, not entities.** The plan said entities; a car is
  a position, a yaw, a colour and a route, and a vector of those is the entity
  store this game needs.
- **Settings are still the code defaults.** M4 loads the config over them.

Acceptance, driven headless through the agent server: road mode draws a capsule
tail with its unit bars and reads "16 u (16.0)"; a second node bends it and a
third latches onto the highway and finishes it as a T-junction with its own paved
surface, kerb bands, node marks and broken paint; cars spawn from both ends,
colour themselves from the palette and turn off into the new branch; build mode
places a 1x1 and a 2x2 from the exported stacks, oriented along the road; W pans,
E rotates and the wheel dollies out to the sky.

### M4 — Assets and config — **DONE 2026-09-20**

The sprites, the 87 ratchet samples and `buildings.json` came over as earlier
milestones needed them; `config.json` closed it.

That last one was not a footnote. The asset runs 1 m roads where the code
defaults say 3, a corner radius of 0.1 where they say 2.5, a junction flare of
0.5 where they say 1.5, 1 m buildable cells where they say 2, and 0.4x0.3x1 cars
where they say 0.8x0.8x2.2 — with 0.2 m dashes in 0.3 m gaps rather than 3 and 3.
A port on the defaults is a different city, and it looked like one.

Three Unity exporters now feed the port, all under `Assets/Editor/` and all
meant to be re-run when the Unity side changes:

| Menu item | Writes |
| --- | --- |
| Tools ▸ Cities ▸ Export Golden Geometry | `tests/fixtures/golden-geometry.json`, the solvers' reference |
| Tools ▸ Cities ▸ Export Building Catalog | `assets/buildings.json`, the box stacks |
| Tools ▸ Cities ▸ Export Game Config | `assets/config.json`, the tuned numbers |

`CityConfig::Load` reads each field over whatever the settings already hold, so a
truncated config leaves a playable game rather than a divide by zero, and it runs
before any system is handed a setting — half a city built to one set of numbers
and half to another is the bug that would be hard to see.

- `ghost-cities-source/assets/`: `circle.png`, `squircle.png`, `squircle-min.png`; 87 MP3s
  under `sounds/`; `buildings.json`; `config.json`.
- `config.json` mirrors `Assets/Resources/GameConfig.asset` (~11 groups: road width 1 m,
  corner radius 0.1, junction flare 0.5, cell 1 m / depth 4 m, traffic 8 m/s, car
  0.4×0.3×1, sfx volumes) via nlohmann_json. Squircle 9-slice borders (45 px and 15 px
  of the sprite height) become explicit numbers here.
- Unity-side one-off exporter (editor script, lives in project-cities, run once):
  dumps `buildings.json` from the 7 prefabs and the golden geometry fixtures below.

### M5 — Lua surface — **DROPPED 2026-09-20**

The idea was to expose the `config` tables and the building catalog to Lua, so
tuning would be scriptable and the chat side could later edit the city. Weighed
after M4 and dropped, for reasons worth keeping:

- **As a tuning surface it earns little.** Changing a number already means
  editing `config.json` and re-entering the game from Home, which is cheap. Lua
  would add expressions and conditionals over JSON, and nothing else; live
  reloading, if it were ever wanted, needs no Lua either.
- **As a route to chat-editing the city it is the small half of the work.** The
  binding is easy. What it would be for — a `ghost-cities` block, a section in
  `kArchitectSystemPrompt`, a parser — all lands in `AIService`, which is the
  most delicate code in the engine and carries four open bugs of its own. That is
  its own plan, not a milestone tacked onto a port.
- **It must not reach the simulation.** The router, the graph and the geometry
  are hot numeric code that the plan keeps in C++ (see the gap table). Cars are a
  struct vector stepped every frame; scripting them would cost time and buy
  nothing.

Two costs it would also have carried, recorded in case the question comes back:
the engine's Lua sandbox is base + math only (`SceneService.cpp`), so the city
would need `table` and `string` and therefore either a wider sandbox or a
`sol::state` of its own; and a mutation API brings the same traps the AI scene
already documents — pointers into deques, rebuild timing, and mutating the
network from inside its own change callback.

## Verification

- **Invariants (done).** `ghost-cities-tests`, built with everything else and run by
  `ghost-engine-source/run-tests.sh`, checks 131 properties computed from first
  principles: fillet tangency and radius, straight-road rung coordinates and area, tick
  counts, end-cap extents at three exponents, ear-clip triangle count and area, junction
  splitting and trim symmetry, band construction, snapping, roadside footprints and
  occupancy, traffic routes and detours, and clip normalisation and determinism.
- **Golden geometry (done).** `Assets/Editor/GoldenGeometryExporter.cs` in the game's
  repository (Tools ▸ Cities ▸ Export Golden Geometry) writes, for a fixed set of shapes,
  the vertex/uv/index arrays each `RoadGeometry` entry point produces, plus the trims and
  kerb bands a two-road graph resolves to. The fixture is committed at
  `tests/fixtures/golden-geometry.json`, and the test compares all 24 cases within 1e-4.
  **The port matches Unity on every one of them.** Regenerate the fixture to bless a
  deliberate change; a surprise diff there is the test working.
- **Loopback.** With the game active: `POST /input` mouse moves/clicks draw a road,
  `screenshot-debug.sh` captures it; compare side by side with a Unity screenshot of the
  same clicks. Log lines: `Cities: road committed (N nodes)`, `Cities: car spawned`.
- **Audio.** Tick fires per unit bar crossed, rate-limited to 30 ms
  (`RoadToolSfx.cs:78-80`); listen, and count `Cities: tick` lines against bars drawn.
- AI scene mode regression: `./ghost-engine-source/run-debug.sh`, make a red cube,
  Play, Stop — unchanged.

## Risks and traps

- **Panel-only rendering.** The game renders inside the editor panel like AI scenes; a
  standalone window is out of scope. Mouse coordinates therefore need the panel offset
  subtracted (same trap SCENES.md documents for click coordinates).
- **BendGUI owns the mouse.** Clicks on the HUD buttons must not also reach the road
  tool. Route through `BendGUI::IsAnyInputActive()`-style hit testing before the game
  reads `Input`.
- **Frame order.** Geometry rebuild belongs after every tool's `Update` (Unity
  `LateUpdate`); keep `IGame::LateUpdate` distinct or the ghost lags a frame.
- **Vertex count.** A big network exceeds 65k vertices; UInt32 indices from day one.
- **Static state.** `RoadNetwork` is static in C#; make it a game member or two game
  instances (Home → Cities → Home → Cities) share roads.
- **iOS template is broken** (`templates/ios/CMakeLists.txt:52` references the deleted
  `GameExecution/GameLogic.cpp`). Desktop macOS only for this plan; the game is
  mouse-wheel and right-click driven anyway.

## Out of scope

- Touch, gamepad, iOS/Android, a standalone game window.
- Gizmo re-implementation (decision 3), economy, save/load, menus — none exist in Unity.
- Running the city as a chat-editable AI scene (verdict 1).
- Removing project-cities' dead packages (AI Navigation, Timeline, Visual Scripting);
  cosmetic, belongs to that repo.

## Effort (rough, sequential)

| Milestone | Size |
|---|---|
| M0 | small — **done** |
| M1 | medium — **done**. Audio and the camera unlock both went in without trouble |
| M2 | medium-large by volume — **done**, ~3,000 lines, 155 checks passing |
| M3 | medium — **done** |
| M4 | small — **done** |
| M5 | dropped |

## Log

### Status until 2026-11-15

> **Status: DONE** — the three decisions were taken as proposed on 2026-09-20 and
> M0 through M4 all landed the same day. M5 was dropped by the user's decision
> ("buna gerek yok"); the port is complete without it. File:line references are
> snapshots of both repos on 2026-09-20 — grep the symbol.
>
> **Where the game lives now.** After the port closed, `ghost-cities-source/` moved
> into the game's own repository and came back as a submodule, which was then
> renamed to **`project-cities/`** after the repository it mounts. The Unity project
> was deleted from that repository's working tree (its history keeps it, exporters
> and all). The milestones below still say `ghost-cities-source` because that is
> what the module was called while they were being done; read it as
> `project-cities` throughout.
