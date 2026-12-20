# Sands — what the engine gains for it

**Status:** E125, a ground layer's floor whose stones are each their own and on which the layer left some of itself (a, b) and whose image's special stones show only where a stone is picked (c), for Sands' varied paving (G121), is merged into master (2026-12-21, module ABI 219); E124, materials read at a glance (a material view, a project's material library the modelling pipeline holds every bake to, and shading by material: a part's own coat, a sheen, Fresnel held by roughness, metals and glass), for Sands' G120, is merged into master (2026-12-20, GE 1320, module ABI 218); E123, a ground layer's bare floor drawn in relief (the eye's ray marched through a height kept in its metal-roughness map's blue, its own shadow, its fill by depth) and lit by its own share of the fill and the sun, for Sands' paving (G115), is merged into master (2026-12-19, module ABI 217); E121, dust that shades the ground and itself and puffs that are long balls, for Sands' wheel dust (G105), is merged into master (2026-12-16, module ABI 216); E119, a ground layer's colour beneath its dry crust read off its marks, for Sands' damp sand under its cuts (G101), is merged into master (2026-12-16, GE 1314, module ABI 215); E118, a smaller export (BC7 where it belongs, its models' images left in the texture cache alone), is merged into master (2026-12-15, GE 1312, module ABI 214 kept): Sands' export 304 MB zipped where 696; its meshes' compression (c) was measured and dropped; E117, a vehicle's wheels turning as it goes under its rolling drag, for Sands' Sand Kart whose wheels stood still, is merged into master (2026-12-15, GE 1311, module ABI 214 kept); E115 and E116, a ParticleSystem's puffs turned, lit from six ways and moved by their own motion, for Sands' G96, are merged into master (2026-12-15, GE 1310, module ABI 214), and everything before them is told in the Log.

## Problem

Sands is a first-person game about removing sand from a big desert. It
shows thousands of moving things (robots, belt items), has saves and menus
of its own, and later has Steam co-op. One big game has been built on the
engine so far: Cities, a `SceneGame` in its own repository. Sands needs a
dozen things the engine does not have:

- first-person input;
- ground you can paint away;
- instanced drawing;
- shadows past 23 m;
- a sun that moves without a hitch;
- real audio;
- saves that belong to a shipped game;
- HUD text beyond ASCII;
- a player window that fills a 16:10 screen;
- Windows release packaging;
- Steam;
- networking.

## Goal

Each lands in the engine as a feature any game can use:
- behind an ABI bump;
- measured against numbers;
- with the docs it changes kept true (CLAUDE.md "Conventions");
- with Cities still building, since engine renames broke Cities' build
  twice.

The order follows the game's phases (its P0–P8). Each item lands in the
engine before the game uses it.

## What the engine gives today

Audited 2026-10-30, build 846. Line numbers are snapshots; grep the symbol.
C: is the Cities checkout. Paths are relative to `ghost-engine-source/src/Runtime/`
unless they start otherwise.

| Need | Today | Gap | Item |
|---|---|---|---|
| Game structure | A `SceneGame` composition root, as Cities is: `Update`, `LateUpdate`, `Render`, `DrawHud`, `OnAuthoredSceneChanged` (`Contexts/Game/IGame.h`, `SceneGame.h`; C:`src/CitiesGame.cpp:489-556`) | — | — |
| Own GL pass | Override `Render`, call `SceneGame::Render`, then draw with GL 3.3. glad is exported to modules (`ghost-engine-source/CMakeLists.txt:123-129`); Cities does this (C:`src/Rendering/OverlayRenderer.cpp:164-178`) | None of the engine's lighting, shadows, aerial perspective or picking reaches such a draw | (the game's spike only) |
| First-person input | Keys, the absolute pointer, buttons and the wheel (`Infrastructure/Input.h`) | No cursor capture, no relative motion, no gamepad | E1a, E1b |
| Terrain | None. A generated mesh is re-uploaded whole on any change (`SceneRenderer.cpp:2394-2396`). Colliders are boxes or spheres (`Infrastructure/Components.h:96`). Textures are image files by name only (`Contexts/Game/AssetService.h:80-88`) | No heightfield, displacement, layer blend or runtime texture | E3 |
| Many objects | One draw per entity (per section), with about 15 uniforms each and colours re-parsed every frame (`SceneRenderer.cpp:1196-1314, 1490-1571`). No view culling in raster. The shadow pass draws every opaque entity again (`:2268-2304`). `FindEntity` is a linear scan (`SceneService.cpp:848-859`). Cities' 2,018-mesh copy runs about 35 fps in editor Play, and the optimised player's median frame is 19.7 ms (`path-tracing.md:1119-1216`, `photoreal.md:331-346`) | No instancing, culling or name index | E4, E5 |
| Shadows | One 2048² map over a 12 m radius, about 11 m ahead of the camera (`Contexts/Game/WorldConstants.h:71`, `SunShadowMap.h:39`), so roughly 23 m of reach, fixed | Reach and placement | E5 |
| Sky and sun | Physical sky, `sunTime`, aerial perspective, EV100 and AgX all work in raster (`SceneRenderer.cpp:813-818, 1067-1103`) | Moving the sun rebuilds the sky tables, 77–101 ms each time (`photoreal.md:388-391, 929`) | E6 |
| Physics | An all-pairs solver for boxes and spheres (`Contexts/Game/ScenePhysics.h:31-39`) | Not for terrain, vehicles or thousands of items | (the game's own kinematics) |
| Audio | 2D one-shots, 32 voices (`Infrastructure/Audio/AudioService.h:11-20, 68`) | No loops or handles, no 3D, no buses, no music stream | E8 |
| HUD | BendGUI in `DrawHud`; world sprites and text (`ui-objects.md`) | BendGUI's font is ASCII 32–126 only; there is no screen-space canvas | E9 |
| Saves | `IGame::Save` writes into the project directory (`IGame.h`). A player's bundled project is read-only, and its saves go to `<UserDataDir>/project` (`ghost-engine-source/src/Player/PlayerMain.cpp:64-86`). Every non-Debug bundle shares `Application Support/Ghost Engine` (`Infrastructure/Constants.h:320-344`) | No per-game directory, slots, atomic writes or backups | E7 |
| Player window | The 16:9 frame, letterboxed (`IGame.h`, `DefaultViewportShape`); the camera's aspect is fixed (`ObjectCamera`) | Letterboxed on 16:10 Macs and ultrawides; no fullscreen or settings | E10 |
| Animation | glTF skins and clips are skipped (`Infrastructure/GltfLoader.cpp:353-355, 432-434`) | No skeletal animation | E14 |
| Agent testing | Commands, `pause` and `step_frames`, `measure_render`, `capture_frames` (`Contexts/Game/GameHost.h`); a game's own `game_<name>` commands since E2 | No per-system timing | (the game's own timings) |
| Build | Game modules compile at -O1 (`ghost-engine-source/src/Editor/Contexts/Editor/Builder/ProjectBuilder.cpp:987, 1021`) | Hot loops want -O2 | E2b |
| Windows | Done at build 266 (`windows-port.md:3`), but exports carry the Debug runtime and need the Build Tools (`windows-port.md:673-677`). The optimised runtime is macOS-only (`ghost-engine-source/CMakeLists.txt:147-158`). Not re-verified since build 266 | Re-verification and Release packaging | E11 |
| Steam, network | Nothing; only the Debug loopback agent server | Steamworks and a transport | E12, E13 |
| macOS floor | Every build, module and export needs macOS 26 (photoreal D9) | Narrows the Mac audience | (the game's Q5) |

## Decisions that bind the engine

These are from the game's plan, where they are numbered.

- **D6 Raster only.** The terrain is not traced. Windows draws raster
  anyway, and every traced feature would double the testing.
- **D7 The sand layer becomes an engine feature (E3)** once the game's spike
  (its G1) has found the feel. Lighting, shadows and picking belong to the
  renderer, and any game can use ground it paints away.
- **D9 Many things are data.** A game keeps its thousands of things in its
  own arrays. The engine draws them by instancing (E4), not as one entity
  each.
- **D10 First person with mouse look (E1a).** The gamepad (E1b) comes before
  the Windows release.
- **D11 Robots of rigid parts; characters rigged and animated** (E14, the
  game's D173, 2026-11-09).
- **D12 The shipped window fills the screen at any aspect (E10).** The
  editor's Game view keeps its 16:9 frame; that decision stands.

The user's, answered 2026-10-30 for E7:

- **D13 A shipped game keeps its data in a folder named for its title:**
  `~/Library/Application Support/<title>/`, `%LOCALAPPDATA%\<title>`, with
  its saves and its log. A new title is a new folder, which is no matter
  before release.
- **D14 The editor's Play saves beside the editor's data,** by the
  project's id, never in the project, so a project and its repository stay
  clean.
- **D15 Test saves stay from one Play to the next;** a command clears them.
- **D16 The engine's save writer is atomic, verified and keeps backups,**
  and reads the newest whole copy back, so every game gets the game's L6
  without writing it.

The user's, answered 2026-10-30 for E10:

- **D17 A shipped game opens borderless over the whole display,** at the
  display's own resolution; macOS's own full screen and a window are
  settings.

The user's, answered 2026-11-07 for E7a:

- **D18 A game's data folder is its title in lower case with dashes for
  spaces, and a development build's has `-dev` after it:**
  `~/Library/Application Support/desert-sweepers/` for a shipping export,
  `desert-sweepers-dev/` for a development export, and the editor's Play
  keeps the project's saves in the `-dev` one too, so the two share them.
  It replaces D14's folder by the project's id beside the editor's data,
  which an editor keeps only where its saves are kept apart (a data folder
  given with `GHOST_DATA_DIR`, a git worktree's build).

## Milestones

Each item gets one verified commit on master (on `sands` until
2026-10-31), then a report, then a wait
for the user's go-ahead. Nothing is pushed unasked. Each item also checks
that Cities' sources still compile against the new SDK. Windows cannot be
compiled here (R5).

### P0

**E2 — A game's own commands.** Landed as `5883a2cd` (module ABI 74 → 75).
- **What it is.** The design `editor-commands.md` recorded and deferred:
  - `IGame::ListCommands` and `IGame::RunCommand(name, argumentsJson,
    outMessage, outDataJson)`, with JSON as text across the module
    boundary.
  - `GameHost` registers each as `game_<name>`, category `game`, after
    `Load`, and drops them first thing in `Clear` (`RegisterGameCommands`
    in `Contexts/Game/GameHostCommands.cpp`).
  - A listed command with a bad name, a schema that is not an object, or a
    repeated name is logged and left out.
  - Anything the game throws becomes a failed reply.
- **Verified** with Sands' `game_state` in this worktree's editor (build
  846):
  - It is listed (category `game`, read-only).
  - 60 held steps give 30 ticks.
  - Each of 10 `build`s unloads, loads and registers again, and the
    command answers after each.
  - A probe module listing `Bad-Name`, a schema `[1, 2]` and a duplicate
    registers only the good one, with three log lines.
  - After `go_home` it is a 404, and the editor answers.
  - All 35 Cities sources compile.

### P1

**E1a — Mouse look.**
- **For the game** (`Infrastructure/Input.h`):
  - A game asks for the pointer each frame it wants it, with
    `Input::RequestPointerCapture()` in its `Update`.
  - It reads `Input::IsPointerCaptured()` and the motion since the last
    frame, `Input::LookDeltaX()`/`LookDeltaY()`, in window points. All of
    these are behind Input's gate, like every read.
- **The host** (the editor, a player) decides each frame:
  - It takes the request (`TakePointerCaptureRequest`) and publishes the
    capture and the motion (`PublishPointerCapture`).
  - **In the editor,** capture needs: the Game view, Play, no popup, the
    chat closed, the window focused, and no agent driving. It engages only
    after the user clicks the Game view, and lets go on the user's Escape,
    on focus loss, when the game stops asking, or when any of those ends.
  - **A player** engages whenever its game asks and the window has focus;
    Escape is the game's.
  - While engaged, the cursor is hidden and locked (`IGLBridge::
    SetCursorCaptured`, GLFW's disabled cursor with raw motion where
    supported). Nothing in the window reacts to the cursor; the buttons
    still reach the game.
- **Agents.** `/input` takes `{"type":"look","dx","dy"}`, queued and summed
  per frame like the wheel (`AgentServer`). While an agent holds the lock
  and the game asks, the pointer counts as captured, without touching the
  user's real cursor. MCP gets a `look` tool (`ghost-mcp.py`).
- **State.** `get_state`'s `game` section adds `pointerCaptured` and
  `pointerCaptureRequested`.
- Module ABI → 76. Behaviours get no mouse look yet (`GhostBehaviour.h` is
  unchanged).
- **Acceptance:**
  - In Play, the mouse turns the game's camera, and Escape gives the cursor
    back.
  - An agent's `look` of a known `dx` turns Sands' camera by the angle its
    sensitivity says, to the degree.
  - The Scene view's navigation is unchanged.
- **Landed as** `Input`'s capture calls, `Infrastructure/PointerCapture.
  {h,cpp}` (the shared host half), `IGLBridge::SetCursorCaptured` and
  `IsWindowFocused`, the decision in `EditorUI::Render` and in the player's
  frame, `/input` "look" (`AgentServer::TakeLookDelta`), the MCP `look`
  tool, and `get_state`'s `game.pointerCaptureRequested` and
  `pointerCaptured`. Module ABI 76.
  - While the game has the pointer, its `MouseX`/`MouseY` are the Game
    view's centre (a crosshair).
  - BendGUI's pointer is parked, so a click is the game's and never presses
    the editor's buttons.
- **Verified** in this worktree's editor (builds 847–848) with Sands:
  - While Sands plays, `get_state` says requested, and not captured until
    the pointer is handed over.
  - With an agent's lock it is captured. `look` dx 900 turned the camera
    to −90.0000° at 0.1°/point, and dx −450, dy 100 to −45° yaw and −15°
    pitch.
  - In the Scene view the game still asks, and it is not captured.
  - An agent's held left button swept sand and filled the sack, and no
    editor button was pressed.
  - Cities' 35 sources compile against the new SDK.
  - **Fixed after landing:** a held run lost mouse look.
    - The game is not stepped while held, so it could not renew its request,
      and an agent's `look` sent between `step_frames` was spent on a frame
      the game never saw.
    - Now `GameHost::DidUpdateGameLastFrame`/`WillUpdateGame` tell the
      host. A held run keeps what its game last asked, and an agent's look
      waits in the server for the step that reads it (editor and player
      alike). Module ABI 77.
    - Verified: in a held run, 40 looks of dx −25, each followed by
      `step_frames 4`, turned Sands' camera exactly 100° (90° to −170°)
      while it swept an arc. Cities' 35 sources compile.
  - **Not exercised:**
    - The user's own click, Escape and focus path, which takes the real
      cursor and needs the window in front (the game's P1 gate covers
      it).
    - The MCP `look` tool (it parses; its call is not run).
    - A player.
    - Windows.

**E2b — The module's optimisation level** (moved from E2).
- A manifest field asks for `-O2`/`/O2` instead of `-O1`/`/O1`
  (`ProjectBuilder.cpp:987, 1021`). The object store keys on it, so a
  change recompiles.
- **Acceptance:** the game's stamping timed in the module at both levels.
- **Landed as** the manifest's `"optimization": "speed"`. It is carried by
  `SavedProject` (read and written back by `LocalDataService`) and by
  `ProjectService`'s active project into `ProjectBuilder::Project`, whose
  compile flags take `-O2` (`/O2`) for it. The export builds with the same
  value, so it ships the module that was tested.
- **Verified** with Sands' `game_benchmark`: 20,000 push-broom strokes
  along a fixed path, on a copy of the field.
  - Adding the field rebuilt the module (2.57 s, not cached, under a module
    hash of its own); the `build` after it was cached.
  - Going Home wrote the field back.
  - At `-O1`: median 0.292 µs a stroke, p95 0.417, mean 0.313–0.330.
  - At `-O2`: median 0.291–0.292, p95 0.334–0.375, mean 0.301–0.315.
  - The same 96,012,345 units at both levels.
  - So about 5 % on the mean and 10–20 % on the p95 today. The clock ticks
    in 41.7 ns, so the medians tie. Stamping is cheap either way.
  - `/O2` on Windows is not compiled here.

### P2

**Order** (proposed when E3a landed): E3a, the layer the game's sand needs
now; then E5, which every big view needs and Cities gains from too; then E4
and E6; then E3b, the heightfield, when the game's 2 × 2 km desert (its G2)
needs it.

**E3a — The removable ground layer (landed).** The layer part of E3, on
any MeshRenderer, before any heightfield.
- **What it is** (`Contexts/Game/GroundLayer.{h,cpp}`): a grid of byte
  thicknesses over the world's X and Z, in square chunks of square texels.
  Each chunk is Full, Bare or Partial; only a Partial one keeps texels, and
  at most `residentChunks` (up to 256) are Partial at once. Past the grid
  the layer is whole or bare, as `beyond` says, so a grid can be the part of
  a wider layer that can be taken away. Its material: a colour, a
  roughness, a world-space grain that fades out under a pixel, the depth its
  edge is lit by, and how dark bare ground is beside it.
- **How a game uses it:** `SceneService::SetGroundLayer(name, spec)` lays it
  on the object by that name and answers the `GroundLayer`, which the game
  keeps and writes into: `WriteTexels(chunk, rectangle, grid)` from its own
  copy of the chunk, and `SetChunkState(chunk, Full | Bare)`. It is kept by
  name across `ApplyScene` as a generated mesh is (`GroundLayerComponent`),
  and never saved. `ClearGroundLayer` takes it off.
- **How it draws:** the object program draws it on the faces of the mesh
  that look up, so the sun, its shadows, the fill light, the air, the
  exposure and the tone curve light it exactly as they light the mesh, and
  picking, outlines and the Scene view are the object's as ever. The
  renderer keeps a GPU copy a layer: an R16UI texel a chunk (Full, Bare or
  its slot) and an R8 array texture of slots, fed each frame with the
  rectangles that changed (`UpdateGroundLayers`). The shader reads twelve
  texels by hand and blends them, so chunk edges have no seam; a point
  whose texels are all in one Full or Bare chunk costs one read. The edge
  is cut at half a pixel, its slope is the normal's tilt (the lip), and the
  lip and the shade fade out where a texel is under a pixel.
- **Where it parts from E3 as written above,** decided while building it:
  - No `"terrain"` block in the scene contract and no `TerrainRenderer`:
    the layer is runtime data a game derives from its own, as a generated
    mesh is, and it lies on whatever mesh the scene authors.
  - No vertex displacement: the layer is centimetres, and its edge's
    shading shows them (the spike's finding).
  - The heightfield, the far chunks' coarse coverage and the 2 × 2 km
    acceptance move to E3b.
- **Verified** on the dev Mac, build 855, with the game's sand moved onto it
  (`game_sand` tunes the look and can take the layer off):
  - **Lighting:** the layer's sand with its grain off against a box of the
    same colour and roughness, at the same rows either side of their
    border: (175, 155, 125) in all 8 patches, deviation 0.
  - **The look against the spike's:** the cut, its lip and the grain are
    the spike's. The sand's colour is the scene's light on it now: the spike
    drew past the exposure and the tone curve, so its sand was brighter and
    yellower than the Desert Beyond box beside it, which this sand matches.
    So E3's "no visible difference" holds for the shape, not the colour.
  - **Shadows:** the Collection Point's shadow falls on the sand, level 50
    against 152 beside it; the spike's sand took none.
  - **The edge:** a push-broom cut seen from 1.4 m changes from sand to clay
    in one pixel at each edge (level 159 to 115, and 89 to 131). It crosses
    a chunk's edge (x = 0) without a seam.
  - **Stop** puts the layer back: the cut's pixel goes from clay (104.8)
    back to sand (151.2), and the field's units to 2,611,200,000.
  - **The Scene view** draws the layer and the cuts, and a click on the sand
    selects the Desert.
  - **GPU time** for the game's picture (2528 × 1422, 4× MSAA): +0.26 to
    0.37 ms in the opening view (Full chunks); +1.27 to 1.36 ms with Partial
    chunks filling the view (8.1–8.2 against 6.8 ms). Before the one-chunk
    fast path it cost 2.0–2.7 ms in the opening view. While the sand
    changed every frame: GPU median 7.8 ms, frame median 10.1 ms, no frame
    over 33 ms.
  - **Writes** from the game: median 0.6 µs a frame, p95 4.9 µs; once
    3.9 ms, the first write into whole chunks, which allocates their grids.
  - Cities' 35 sources compile against the new SDK.
- **Not exercised:** a player (export), Windows, a layer past 16 chunks,
  and running out of `residentChunks` (`WriteTexels` refuses the chunk,
  and the renderer would keep drawing what it had).

**E3b — The heightfield, and a big layer.** What is left of E3 (below,
as it was planned before E3a):
- A heightfield the game's dunes are drawn from (the game's T2: 16-bit at
  1 m), in levels of detail, carrying the ground layer as any mesh does;
  whether it is authored in the scene contract or made by the game, as a
  generated mesh is, is decided then.
- A layer past `residentChunks`: far chunks drawn from a coarse coverage
  instead of a slot.
- The 2 × 2 km acceptance below.
- **The user's decisions** (2026-10-30): the heightfield is made by the
  game, as a generated mesh and a ground layer are, not authored in the
  scene; it is drawn as CDLOD on the GPU rather than as chunk meshes on the
  CPU; and past `residentChunks` the engine keeps fine texels only for the
  nearest chunks, asking the game to write a chunk again when it comes near,
  so the masks are kept once. Built in two steps: the heightfield here, and
  the big layer as E3c.
- **The heightfield, landed as:**
  - `Heightfield` (`Contexts/Game/Heightfield.{h,cpp}`): 16-bit samples over
    the world's X and Z, `sampleMetres` apart from an origin, standing for
    `lowest` to `lowest + range` metres. The game writes rectangles from its
    own grid (`WriteSamples`), and the renderer takes what changed.
    `HeightAt` reads it as the GPU does; `RayHit` walks a ray half a sample
    at a time for the editor's pick.
  - `SceneService::SetHeightfield(name, spec)` / `ClearHeightfield`: on the
    object by that name, drawn in place of its mesh, in its MeshRenderer's
    material and under its ground layer. Kept by name across `ApplyScene`
    and never saved, as a ground layer is (`HeightfieldComponent`).
  - CDLOD (`HeightfieldGlsl`, shared by the object program and the sun's
    depth program): one grid of 32 × 32 quads, drawn instanced over nodes
    of 32 samples at level 0, each level's nodes twice the size. Level l is
    drawn out to 2.5 × 2^l nodes from the camera, and its points slide onto
    the next level's from 85 % of that, so a node's far side never reaches
    the next slide and no seam opens. A node partly near the next level down
    is drawn a quarter at a time. The heights are an R16 texture read in the
    vertex shader; the normal is worked out from them where the ground is
    lit, so it does not change as the grid coarsens. The texture is laid on
    as on a box's top face over the same square.
  - Each pass culls the chosen nodes by the boxes their heights span, and
    draws them in five instanced calls at most. The shadow pass casts the
    same nodes into every cascade, and their heights take part in cutting
    the slices.
  - The editor picks it where its ground is and outlines the box its range
    spans. A traced frame has nothing where it lies (D6).
  - Module ABI 83 → 84.
- **Verified** on the dev Mac, build 874, with a test project of 2 × 2 km
  of noise dunes up to 12 m at 1 m (`e3b-dunes`, made in 88 ms):
  - From the ground and from 120 m, at 10:00 and at a 6° sun, the dunes are
    drawn to the field's edge with no seam between levels. A box's shadow
    falls on them, and their slopes shade.
  - A sand layer laid on the dunes, its stripes cut, follows them; its edge
    and lip are drawn as on a flat box.
  - Clicks in the Scene view select the Ground on the dunes and the Field
    Office on its box.
  - The player at 1920 × 1080, one session: from the ground, GPU 6.3–6.4 ms
    and a frame of 9.2–9.3 ms with the dunes, 5.1 and 6.7 ms with the flat
    box; from 120 m, 3.9 and 5.7 ms with the dunes, 4.2 and 6.0 ms with the
    box. No frame over 33 ms.
  - A pit 15 m across and up to 6 m deep, written as a rectangle after the
    first upload, is drawn at once and shaded.
  - A path-traced frame draws without the dunes and logs no error.
  - Sands and the city draw as before (0 px). Cities' 35 sources compile
    against the new SDK.
  - **Not exercised:** a heightfield beside a big layer (E3c's
    acceptance), Windows.

**E3c — A layer past `residentChunks` (landed).** The rest of E3b.
- **What changed** (`GroundLayer.{h,cpp}`, the renderer's layer copy and
  shader):
  - Any number of chunks may be Partial. `WriteTexels` no longer refuses
    one past `residentChunks`.
  - Every Partial chunk keeps a coverage, `coverageTexelsPerChunkSide`
    cells a side (32 by default, 1 m for the game's 32 m chunks), each cell
    the mean of the texels it spans, worked out from the game's grid on
    every write.
  - Only the `residentChunks` Partial chunks nearest the camera keep
    texels (`FocusOn`, which the renderer calls each frame). It chooses
    again once the camera has moved half a chunk, or a chunk became or
    stopped being Partial, and costs 14 µs at `-O2` with 600 Partial
    chunks. While no more are Partial, every one keeps its texels, as in
    E3a.
  - A chunk that stops being chosen lets its texels go. One that is chosen
    is drawn from its coverage until the game writes it again: the game
    gets these from `TakeWantedChunks(most)`, nearest first, as many a call
    as it asks for, so it can spread them over frames. A write of any
    rectangle reads the whole grid in.
  - **On the GPU:** every chunk's coverage is one R8 texture, the chunks
    side by side (Full 255, Bare 0), filtered between cells. A Partial
    chunk with no slot has the entry 65535 in the chunk table and is read
    from it, its thickness only.
  - **Far ground is read from the coverage alone,** in one read, wherever a
    coverage cell is six pixels across or fewer along the narrower axis.
    Without it, the 40 mm texels of the far chunks that kept them were read
    twelve at a time, unfiltered, far under a pixel. They thrashed the
    cache (+2.9 ms of GPU from the ground at 1080p) and shimmered, and
    their lip had faded out there anyway.
  - The object program's units stay under 16: the coverage is on unit 6,
    which only the traced composite's bloom otherwise uses.
  - Module ABI 84 → 85.
- **Verified** on the dev Mac, builds 875–876, with the test project's
  dunes and a layer over the whole 2 km: 64 × 64 chunks of 32 m at 40 mm,
  600 of them cut in 4 m stripes, 256 keeping texels.
  - From 60 m up, the stripes are drawn to the field's edge. With one slot
    instead of 256, every chunk but the nearest drawn from its coverage, the
    picture differs in 6,003 edge pixels: the same shapes, rounder at the
    corners.
  - A jump to the field's corner let 125 chunks go at once. The game wrote
    the 125 chosen in their place two a frame, and four seconds later 256
    kept texels again.
  - **The layer's own cost at `-O2`:** a whole chunk's write 0.16 ms, a
    50 × 50-texel stroke under 1 µs, kept or not.
  - **E3's acceptance,** the player at 1920 × 1080, one session:

    | View | GPU median | Frame median | Frame p95 | Over 33 ms |
    |---|---|---|---|---|
    | Dunes, no layer, from the ground | 6.6 ms | 9.4 ms | 11.8 ms | 0 |
    | Dunes and the layer, from the ground | 7.5 ms | 10.6 ms | 12.3 ms | 0 |
    | Dunes and the layer, from 60 m | 6.3 ms | 9.7 ms | 11.9 ms | 0 |
    | The layer, flying 40 m/s at 20 m | 7.5 ms | 10.8 ms | 13.2 ms | 0 |
    | The layer, flying 40 m/s at 2 m | 7.9 ms | 11.0 ms | 13.3 ms | 0 |
    | No layer, flying 40 m/s at 2 m | 7.3 ms | 10.4 ms | 11.9 ms | 0 |

    Before the far ground was read from the coverage alone, the layer cost
    2.9 ms from the ground (frame p95 16.2 ms), and flying while the game
    wrote every wanted chunk in one frame gave 1 to 3 frames over 33 ms.
  - Sands' field and the city draw as before (0 px against build 870).
    Cities' 35 sources compile against the new SDK.
  - **Not exercised:** Windows; the game itself on a 2 × 2 km field (its
    G2).

**E3d — A chunk's changes kept apart (landed).** Found by the game's G5:
300 robots, two or three to a chunk at its two ends, made frames of 118 ms
in the Debug editor.
- **Why:** every write to a chunk grew one rectangle. Two strokes 20 m apart
  sent the 20 m between them: 3 to 7 MB a tick to measure into the
  coverage again (`MeasureCoverage`) and to upload. The game's budget is
  1 MB a frame.
- **What changed** (`GroundLayer.{h,cpp}`, `SceneRenderer.cpp`):
  - A chunk keeps up to `MaximumChangeRectangles` (8) rectangles. A write
    within a coverage cell of one joins it, again for what it has grown
    to; one farther off stays apart; past eight it joins the one it grows
    least.
  - `GroundLayer::Change` carries `rectangles`, and the renderer uploads
    each, or the whole chunk when it gets a slot.
  - Module ABI 85 → 86.
- **Verified** on the dev Mac, build 877, the Debug editor, 300 robots
  sweeping Region 1 (the game keeps its own writes apart the same way):
  - Before: 14 of 43 frames over 83 ms, frame p95 120 ms, 3 to 7 MB
    written a tick.
  - After: none over 33 ms in 3 s, frame p95 13.1 ms, GPU median 5.3 ms,
    8.6 KB written a tick.
  - **Not exercised:** Windows; a player export.

**E3 — Terrain with a removable layer, in `SceneRenderer` (D7).**
As planned before E3a, which built its layer part another way (above).
- **Changes:**
  - A `TerrainRenderer`.
  - A `"terrain"` block in the scene contract: heightmap, size and layer
    materials (`SceneSpec.h`, `SceneParser`, the scene check, the template).
  - `SceneService::SetTerrainLayer` and `WriteTerrainLayer(chunk, rect,
    bytes)`.
- **How it draws:**
  - Each chunk's layer is an R8 texture fed dirty rectangles with
    `glTexSubImage2D`. Chunks beyond about 150 m fall back to a 32 × 32
    coverage texture.
  - A vertex grid is displaced by height plus thickness × layer depth.
  - The crisp edge is made in the fragment shader: the mask, its gradient
    as a normal, and a darker lip.
  - GL 3.3 has no compute and no tessellation
    (`Infrastructure/Bridges/GLBridge.cpp:54-57`), so it is vertex texture
    fetch, with the game stamping on the CPU.
- The terrain casts and receives shadows, is lit as the object shader
  lights, is drawn and picked in the Scene view, and is not traced (D6).
- **Acceptance:**
  - The game's spike moved onto it shows no visible difference.
  - Its lighting matches a MeshRenderer box with the same material.
  - A 2 × 2 km terrain holds 60 fps at 1080p on the dev Mac.

**E4 — Instanced drawing (landed; superseded 2026-11-07 by
scene-objects.md M3 to M5: objects alike are drawn together and a mass
effect is an object's ParticleSystem, and `SetInstanceBatch` and
`InstanceBatch.h` are gone, module ABI 117).**
- `SceneService::SetInstances(batch, mesh, instances)`: a transform and a
  tint per instance, drawn in one call per batch per pass, shadowed and
  culled (`SceneRenderer.cpp`, `SunShadowMap`).
- **Acceptance:** 10,000 instances of a 500-triangle mesh in ≤ 2 ms of GPU
  time on the dev Mac.
- **Landed as** `SceneService::SetInstanceBatch(name, spec)`, answering the
  `InstanceBatch` the game keeps (`Contexts/Game/InstanceBatch.{h,cpp}`):
  - The spec is a MeshRenderer's mesh and material (a library or asset
    mesh, or a mesh the game hands the batch with `SetGeneratedMesh`, drawn
    a section at a time) and whether it casts shadows.
  - Each copy is a position, rotation, scale and tint, which the game writes
    in place in `Instances()`.
  - A batch is no object of the scene: not listed, picked, outlined or
    saved, and `ApplyScene` leaves it be. Opaque, raster only.
- **How it draws:** each frame the renderer places every copy (a matrix and
  a bounding sphere, which count towards the heights the shadow's slices
  are cut to), culls the copies for each pass by their spheres, and writes
  the survivors into one stream (20 floats a copy) uploaded once. Each pass
  then draws a batch in one `glDraw*Instanced` call, a section at a time
  for a mesh in sections. The object program and the shadow's depth program
  read a copy's matrix and tint as vertex attributes 4–8 with a divisor of
  one (`MeshAttribute::InstanceModel`), behind `u_instanced`.
- **Shadow casters, tighter:** a slice cascade also drops a caster that is
  wholly behind one of the slice's planes the sunlight does not cross
  inwards (`SunShadowMap::IsCasterOutside`), so a copy or an entity whose
  shadow cannot reach what the slice sees is not drawn into it. In the test
  grid the far cascade drew 4,200 copies, not 10,000. The pictures of the
  grid, the city and Sands stayed the same to the pixel.
- Module ABI 80 → 81 (`SceneService`, `DynamicMesh`, `SunShadowMap`).
- **Verified** on the dev Mac, builds 863–868, with a test project
  (`e4-instances` in the development build's projects: a grid of copies of a
  500-triangle sphere, `game_instances` sets the count, size, mesh,
  shadows and motion), its exported player at 2560 × 1440, each comparison
  within one player session (sessions differ by up to 3 ms):
  - **The acceptance:** 10,000 copies of the 500-triangle sphere, colour
    pass and shadows, at a size that covers no pixel: +1.9 ms of GPU time
    (8.3 against 6.4 with none). MET.
  - **Against objects:** 10,000 cubes of 0.4 m, shadowed: frame median
    17.9 ms as one batch, 36.1 ms as 10,000 objects.
  - **What it does not cover:** 10,000 spheres of 0.4 m seen from 70 to
    150 m are about 10 pixels across each, so their 500 triangles are
    smaller than a pixel, and the GPU shades every one as a 2 × 2 block:
    +27 ms. The same count of cubes costs +9.6 ms. That is pixel work, not
    instancing; levels of detail (fewer triangles for a far copy) are what
    would fix it (E4b, below).
  - Moving every copy every frame costs no more than still copies.
  - The copies are lit, tinted and shadowed, onto the ground and onto each
    other.
  - The object program's new inputs cost normal draws nothing: an A/B of
    the city's player with and without them, three alternating runs, gave
    the same frame medians (13.7–13.9 ms).
  - Cities' 35 sources compile against the new SDK.
  - **Not exercised:** a path-traced scene (a batch is raster only), a
    batch of a glTF mesh in parts, Windows.

**E4b — Levels of detail (landed).** A batch with more than one mesh, each
used past a distance, so a far copy draws a few dozen triangles rather than
hundreds. Built at the user's word ("Önce E4b (LOD)").
- **Landed as** `InstanceBatchSpec::details`: up to four coarser meshes
  (`InstanceDetail`: a mesh named as a MeshRenderer names one, and the
  distance from the camera, in metres, from which it is used), kept nearest
  first, and `drawDistance`, past which a copy is not drawn at all (0 for
  no limit). A generated mesh is handed over a level at a time
  (`SetGeneratedMesh(mesh, level)`). Every level is in the MeshRenderer's
  material.
- **How it draws:** each frame a copy's level is picked once from its
  distance to the camera, and a copy casts the shadow of the mesh it is
  drawn with. The copies are grouped by level, so a pass draws a batch in
  one instanced call a level. The culling sphere holds every level's box.
  No blending between levels: a copy changes mesh at its distance.
- **Distance, not screen size:** a level is picked by metres, which a game
  author can reason about and which is the same at any resolution; a
  wider or narrower lens does not move the switch.
- Module ABI 81 → 82 (`InstanceBatch`).
- **Verified** on the dev Mac, build 869, the test project's player at
  2560 × 1440, one session (GPU 4.8 ms with no copies):
  - 10,000 spheres of 0.4 m, 72–152 m away, shadowed: GPU 27.7 ms and a
    frame of 31.8 ms with the 500-triangle mesh only; 9.9 ms and 12.8 ms
    with levels of 120 triangles from 20 m and 24 from 50 m; 8.2 ms and
    10.6 ms with a draw distance of 110 m too. The same count of 12-triangle
    cubes takes 13.9 ms.
  - Copies nearer than the first level's distance draw exactly as before
    (0 px in the nearer half of the grid with the levels at 95 and 120 m);
    the far copies at 24 triangles, about 10 px across, look almost the
    same.
  - A draw distance of 110 m cuts the grid along an arc 110 m from the
    camera.
  - A batch without levels draws as E4 did, and Sands and the city as
    before (0 px). Cities' 35 sources compile against the new SDK.
  - **Not exercised:** levels of a mesh in sections, Windows.

**E5a — Culling and the name index (landed).** The first half of E5.
- **Culling:** the colour pass leaves out a mesh whose box is wholly
  outside the camera's view, before any of its material is worked out, and
  the shadow pass one wholly outside the sun's box of the region
  (`IsMeshOutsideView`, on `IsBoxOutsideView`; a game-made mesh by the box
  SceneService keeps for it). A game-made mesh's GPU copy is now kept while
  any entity holds its version, not only while it is drawn, so a building
  the view leaves out is not uploaded again when it comes back.
- **The name index:** `SceneService::FindEntity` answers from a map kept by
  `CreateEntity`, `DestroyEntity`, `RenameAuthoredEntity` and the clears
  (the only places an entity is made, goes or is renamed), and checks the
  entity it answers; SceneGame's lookups (`ReadTransform`, `ReadBounds` and
  the rest, once per object `/objects` lists) and SceneService's own go
  through it. Module ABI 78 → 79 (SceneService's layout).
- **Not done: the material cache.** A `sample` of the city's player after
  culling put 1.4 % of the main thread in setting materials and most of
  the rest in GL's draw calls (`glDrawElements`, a building's sections one
  draw each), so caching materials would buy little; fewer draws (E4) is
  what is left.
- **Verified** on the city copy (`e5-city` in the development build's projects:
  Cities, path-tracing-city.py's 14 roads and 2,002 buildings, raster under
  the physical sky), its exported player at a 2560 × 1440 target, 20 s,
  the editor on Home, two runs each:
  - Frame median 20.9 → 9.5 ms (−55 %), p95 24.4–25.2 → 14.6–14.7; GPU
    median 17.3 → 6.4 ms; CPU 19.8 → 8.5 ms. MET (25 % asked).
  - `/objects` (2,034 objects): 28–41 → 13–33 ms in the player; 238 →
    96–121 ms in the Debug editor, whose `-O0` frame of 25 ms it waits
    for. MET in the player (50 ms asked).
  - The editor's city: GPU 25.0 → 7.1 ms, frame 33.5 → 25.0 ms, and its
    picture the same to the pixel (0 px); Sands' too.
  - Cities' 35 sources compile against the new SDK.

**E5b — Shadows to 100 m (landed).** The second half of E5.
- **Cascades** (`SunShadowMap`, a layer of one depth array a cascade): the
  first is the region the shadow always had (the stage round the point
  ahead in the Game view, the editor camera's in the Scene view), drawn as
  it always was; then the smallest spheres round two slices of the view,
  0–30 m and 30–100 m ahead (`AroundViewSlice`; World::ShadowSplitDistance
  and ShadowFarDistance), about 3 and 11 cm a texel for a 60° lens. A
  sphere's size does not change as the camera turns, so its shadows do not
  shimmer.
- **A receiver** takes the first cascade that shadows its view depth and
  whose map holds it with room for its widest lookup; the farthest fades
  out over its last tenth, so the shadows end without a line.
- **A slice's casters** are culled to what can cast onto that slice: the box
  round it in the sun's view, after cutting it to the heights everything
  that can take a shadow lies between (the scene's MeshRenderers' boxes),
  widened by a lookup's reach. In the city the far cascade drew 1,726
  casters without the cut and 683 with it, the picture the same to the
  pixel. Each entity is placed and culled once for all three.
- Module ABI 79 → 80 (`SunShadowMap`'s calls).
- **Verified** on the dev Mac, builds 858–862:
  - **The city's player** at 2560 × 1440, 20 s, three runs: frame median
    12.8–12.9 ms against 20.9 before E5 (−38 %; 25 % asked), p95
    16.2–16.4 against 24.4–25.2, GPU 9.3 ms. MET with the shadows to 100 m.
    Before the cut it was 16.1 ms (−23 %), and with the slices'
    spheres uncut by the view 19 ms of GPU in the editor.
  - **Shadows at 80 m:** the city copy's camera set across the city (30 m
    up, 20° down); grass a building shadows, worked out from the scene's
    own boxes, against lit grass: level 15.8 against 61.0 at 60–75 m, 17.6
    against 60.5 at 75–90 m, 22.7 against 62.3 at 90–100 m, where they
    fade. MET.
  - **Sands:** at the player's feet the picture is the same to the pixel as
    E5a's; from the start the Field Office's shadow is whole where the old
    region's edge cut its tip (113 px); from 84 m the office's and the
    Collection Point's shadows are drawn, which were not (58 px).
  - Cities' 35 sources compile against the new SDK.
  - **Not exercised:** a path-traced scene (it draws no raster shadow), a
    player of Sands, Windows.

**E5c — The ground shaded once (landed).** Found by the game's G6: 640
belt tiles and 2,000 crates, on a third of a 1080p frame, cost 6 to 10 ms
of GPU time, as if the ground under them were shaded as well. It was.
- **No discard in the object program** (`SceneRenderer.cpp`): the
  see-through pass left a back face out with `discard`, and a program that
  may discard keeps Apple's GPUs from skipping what opaque surfaces hide,
  for every draw it makes. That pass blends and writes no depth, so a back
  face is now drawn with an alpha of 0: the same picture.
- **The ground last:** a heightfield, with its layer the dearest surface, is
  drawn after every other opaque entity and instance batch, so the depth
  test passes over the ground they hide before it is shaded.
- No module ABI change: the shader and the order are the renderer's own.
- **Verified** on the dev Mac, builds 878–879, Sands' player at
  1920 × 1080, among eight 40 m belt loops (a third of the frame), and at
  the field office:

  | View | Before | No discard | And the ground last |
  |---|---|---|---|
  | 640 belts, GPU median | 13.6 ms | 10.8 ms | 9.3 ms |
  | The field office, GPU median | 7.8 ms | 5.9 ms | 5.9 ms |

  - The same picture: a fixture of see-through spheres (the worktree's
    `g6-seethrough`, a copy of a project of the user's) differs in one
    pixel by one level. Sands' views differ in 0.13–0.33 % of the pixels by
    1–2 levels, far sand that the program without the discard rounds
    another way, and in 199 single pixels along far rails' lower edges,
    where a rail meets the ground at equal depth and the order decides.
  - With the game's own changes (G6), 300 robots and 2,000 crates went
    from a frame p95 of 29–31 ms to 17.3–18.0 ms (GPU p95 12.1–12.6 ms).
  - **Not exercised:** Windows, the editor's Scene view of a heightfield.

**E5 — A big-world raster.**
- **Changes:**
  - View culling in the opaque, shadow and see-through passes.
  - Material state cached per entity.
  - A name index for `FindEntity`.
  - A shadow region the game sets (radius and centre), or two cascades,
    reaching 80 m or more (`WorldConstants.h:71`, `SunShadowMap.{h,cpp}`).
- **Acceptance:**
  - On Cities' 2,002-building copy, the optimised player's median frame
    improves by 25 % or more, and `/objects` answers in under 50 ms.
  - Shadows are visible 80 m from the camera.

**E6 — A sun that moves (landed).**
- Sky tables are built off the main thread, or a little each frame, and
  swapped in (`Atmosphere.cpp`, `SceneRenderer.cpp:2625-2642`).
- **Acceptance:** with the sun moving 1°/s for 60 s, frame p95 ≤ 16.7 ms
  and no frame over 33 ms.
- **What it cost before:** every frame the sun moved, the main thread
  built every table again, 75–90 ms at `-O2`. Measured by stage on the dev
  Mac: transmittance 4–6 ms and multiple scattering 37–48 ms, which depend
  on the sky's parameters alone; the sky-view table 27 ms and the aerial
  perspective's 7.6 ms, which follow the sun.
- **The user's decisions** (2026-10-30): the sun's tables are built on a
  thread of their own rather than a slice a frame; and while the sun
  moves, once each 0.1° it rises or sets rather than without a break.
- **Landed as:**
  - `Atmosphere` builds its air's tables (`ComputeAir`, inside `Compute`)
    apart from the sun's (`ComputeSun`, 34 ms). The sun's are kept in its
    own frame, so only its elevation changes them. `SunIlluminanceAtObserver`
    and `SunDiskRadiance` also take a sun, read off the air's table.
  - `AtmosphereBuilder`: a joinable thread, started by the first request
    and joined when the renderer goes, that builds the sun's tables in its
    own copy of the atmosphere. The newest request replaces one not begun.
    The finished tables are swapped into the renderer's atmosphere under
    its mutex, never copied, and dropped if the sky's parameters changed
    meanwhile. New parameters discard every build asked for before them
    (`Discard`), so one over parameters the sky has since gone back to is
    never taken for a sun long gone.
  - `SceneRenderer::UpdateSky`: new parameters still build everything there
    and then. A sun that moves gets a build each 0.1° of elevation
    (`kSkySunStepDegrees`) and one more for exactly where it stops. Until a
    build is in, the frame draws the tables it has. The sun's own light and
    disk are the current sun's, and the sky's lookups turn with its
    azimuth, so only the sky's light trails, by under 0.1° plus a build.
  - `capture_frames` waits for each build (`FrameCapture::IsRunning`), so
    its frames stay the same every time.
  - When the sun stops, the log says `[SceneRenderer] The sky followed the
    sun in N builds of at most M ms.`
  - Module ABI 82 → 83 (`SceneRenderer`).
- **Verified** on the dev Mac, builds 870–873:
  - The tables are bit for bit the old code's: a whole `Compute`, and
    `ComputeSun` over air already built, for three suns.
  - **Before**, in the test project's player at 2560 × 1440, the sun moving
    1°/s from 15:00: a median frame of 80.7 ms and every frame over 33 ms
    (752 of 752). A still sun: 6.7 ms.
  - **After**, one player session, the sun moving 1°/s from 13:42 to sunset
    (the sun up all the way), twice: frame p95 10.05 and 9.29 ms, longest
    frame 26.8 and 17.1 ms, none over 33 ms. A still sun in the same
    session: p95 10.84 and 10.93 ms. CPU median 4.9–5.0 ms moving and
    5.1–5.4 still.
  - An earlier session had one frame of 107 ms with the sun moving, and
    three over 33 ms (one of 268 ms) with it still. Their CPU time was
    at most 27 ms, so the spikes are the session's own swaps, not the sky.
  - At 10°/s in the editor the sky followed in 94 builds of at most 35 ms.
  - A sun turning 10°/s from 16:00, the haze set to 2 and back to 1 while
    it moved, then stopped at 17:00: the sky it settles on is the one the
    scene opened at 17:00 gets (0 px inside the view's frame, whose border
    is tinted while Play is on).
  - Two `capture_frames` of a sun turning 30°/s through sunset, Play pressed
    during each: 40 of 40 frames the same, while the sky changes across
    them.
  - Sands and the city with a still sun draw the same as the old code
    (0 px, against a build of the old code at the same scale).
  - A path-traced scene with a moving sun draws, with no errors logged.
  - Cities' 35 sources compile against the new SDK.
  - **Not exercised:** Windows; a game moving the sun in a player outside
    the test project (Sands' G11). A game moves it today by writing the
    authored scene's `sunTime` during a run (`WriteAuthoredEnvironment`),
    which Stop puts back.

### P3

**E7 — Saves that belong to a game (landed).**
- **A folder for a game's saves** (`IGame::UseSaveDirectory`, `GameHost`):
  `GameHost::Activate` takes it beside the project's directory, makes it
  and hands it to the game just before `Load`; a rebuild keeps it.
  `SceneGame::SaveDirectory()` has it for a game built on it, and
  `get_state`'s `game.saveDirectory` reports it.
  - **A player's** (D13) is `saves/` in the game's own data folder, which
    the player names from its manifest's title before anything asks for
    `UserDataDir` (`Constants::UseGameDataFolder`, the title made a legal
    folder name): `~/Library/Application Support/<title>/`, its log in
    `logs/` there too. A shipped game no longer shares `Ghost Engine/`
    with the editor and every other game.
  - **The editor's Play** (D14, D15) saves in
    `<UserDataDir>/game-saves/<project id>/` (`Constants::GameSavesDir`),
    kept from Play to Play; `clear_game_saves` empties it.
- **`Infrastructure/SaveFiles.h`** (D16), plain functions any thread may
  call, which never log:
  - `WriteAtomically(path, bytes, backups, error)`: the bytes into
    `path.writing`, flushed (`F_FULLFSYNC` on Apple, `FlushFileBuffers` on
    Windows), read back and compared, then the backups each one older,
    the current file kept as `path.1` by a hard link (a copy where there
    is none), and the temporary renamed over `path`, the folder flushed.
    The file is never missing on the way.
  - `ReadNewestValid(path, backups, isValid, bytes)`: the first of `path`,
    `path.1`, … that reads whole and that the game's check accepts.
- Module ABI 86 → 87 (`IGame`, `GameHost::Activate`).
- **Verified** on the dev Mac, build 880:
  - **1,000 `kill -9`s** of a writer saving 1 MB versions with three
    backups, killed 0–30 ms in: the newest whole version never went back,
    and the file itself was always whole. With it damaged the reader took
    `.1`; with that cut short too, `.2`.
  - **The editor:** the test project `e3b-dunes` gained `game_save_probe`.
    Its folder was `debug-data/game-saves/e3b-dunes`; the count rose
    1, 2, 3, then 4 during a Play and 5 after Stop, with two backups kept;
    `clear_game_saves` removed the 3 files; a rebuild kept the folder;
    nothing was written in the project. Sands builds against ABI 87, its
    folder `game-saves/project-sands`.
  - **The player:** `E3b Dunes.app`'s folder was
    `~/Library/Application Support/E3b Dunes/` with `saves/` and `logs/`;
    two probes, quit, open again: the third read 2 and wrote 3. The bundle
    was not written, and its signature still verifies. (The test folder
    went to the Trash after.)
  - **Not exercised:** a disk that is full. Windows ran 2026-11-04
    (windows-recheck.md step 5.7 and 8): a save and its backup written and
    read back in the editor, and a quit from the exported player's pause
    form leaving `slot2.save` and `slot2.save.1`.
  - **Since, in the game's G8:** Sands writes its 3 MB save from a copy on
    a thread of its own every five minutes, and 1,000 `kill -9`s of a
    writer saving real Sands worlds lost nothing.

**E7a — One development folder for Play and the development export
(2026-11-07, D18; no module ABI change).** A development export opened
from the folder it was exported to, inside the workspace, put its
`saves/` and `logs/` at the workspace's top: the player's bundle is named
`<title> - Dev`, which `ResolveUserDataDirectory` took for the editor's
development build, and walking up from it found the workspace. It read
the editor's `work/agent-port` there too, and could not listen.
- **`Constants::GameFolderName(title, isDevelopment)`**: the title made
  a legal folder name, ASCII letters lowered, a dash for each space, and
  `-dev` after it for a development build.
- **A player** names its folder by it (`UseGameDataFolder`), asking the
  runtime it runs on whether it is a development one
  (`IsDevelopmentRuntime`, `ExecutablePath.cpp`: the agent server compiled
  in), since an export hands one player executable either runtime. A
  game's player never resolves to the workspace.
- **The editor's Play** (`Constants::GameSavesDir(id, title)`,
  `ProjectService::ActiveGameSavesDirectory`) keeps the project's saves in
  `<title>-dev/saves/`, by the manifest's title, which `clear_game_saves`
  empties for both. An editor started with `GHOST_DATA_DIR` (an agent's
  window, `dev.py open`) or built from a git worktree (its checkout's
  `.git` a file) keeps them apart in `work/game-saves/<project id>/`
  (`KeepsGameSavesApart`), so another session's Play never reads or clears
  the developer's. The checkout is the one the build names, whether its
  `ghost-engine-workspace` is there or not (2026-12-14, the Log). `run_export` still gives its run a folder of its own.
- **What was there before** is kept: the first time, the editor moves its
  Play's `work/game-saves/<project id>/` into `<title>-dev/saves/` while
  that does not exist (`MoveFormerGameSaves`), and a development player
  copies `saves/` and `display.json` from the folder named for its title
  as it was (`Desert Sweepers/`) while `<title>-dev/` does not exist
  (`CopyFormerGameData`), so a tester's game goes on in the next build;
  copied, not moved, so a shipping build later loses nothing.

**E10 — The player's window (D12, D17) (landed).** The first of P4 (the
game's plan, "P4's order").
- **The whole window, at any aspect (D12).** A player hands its game the
  window from edge to edge, whatever `IGame::Shape` tells the editor; the
  editor's Game view keeps its 16:9 frame (`PlayerMain.cpp`).
- **Three modes** (`DisplaySettings.h`, `WindowService`, `GLBridge`):
  - `borderless`, the default (D17): a window with no frame over the whole
    display it is on, at the display's own resolution, and the menu bar
    and Dock hidden while the game is in front. It is an ordinary window
    in every other way, so another app comes in front of it at once.
    (GLFW's own full screen raises its window above every app's, and with
    auto-iconify off it would stay above them.) On Windows it is a row
    taller (or wider) than the display, past an edge no other display
    touches (`GLBridge.cpp`'s `BorderlessRect`): a GL window that covers
    its display exactly is taken off the compositor by the driver, and the
    Snipping Tool and anything else recording through
    Windows.Graphics.Capture got a black or still video (2026-11-05, RTX
    5080 at 2560x1440: 1 captured frame in 1.5 s exactly over the display,
    90 with the row, the taskbar still hidden).
  - `fullscreen`: macOS's own full screen, a Space of its own; the same as
    borderless where there is none.
  - `windowed`: a framed window of a size, in points, centred on its
    display, which the player may resize.
- **vsync** on or off.
- **Render scale:** the game's 3D drawn into a target that many times the
  window's pixels and stretched to the window (linear), the HUD still at
  the window's own pixels. `auto`, the default, keeps the target at no
  more pixels than 1920 × 1080; 0.5 to 1.0 by hand. The path tracer picks
  its own resolution inside the target as before; frame interpolation
  (photoreal M7b) is made at 1.0 only.
- **Kept** in the player's data folder (`display.json`, written
  atomically by `SaveFiles`), read before the window is shown, so a game
  opens as it was left.
- **The editor's window is its own:** there a game's display settings are
  kept, so a settings menu reads back what it set, but they change neither
  the window nor the target.
- **Reached by** a game's settings menu (G9) through `WindowService`: the
  settings, applying new ones, and the display's resolution and refresh
  rate. Agents use `set_display` and `get_state`'s `display`.
  `set_window_size` in a player makes the window `windowed` for the
  session without saving it, so measurements keep their sizes.
- The window takes the game's title.
- Module ABI 87 → 88: a runtime service a game calls.
- **Found on the way:** leaving macOS's full screen, AppKit puts back the
  menu bar and the window's old frame a few frames after the window says it
  is out, over the borderless window asked for meanwhile. A borderless
  window is now kept so every frame (`GLBridge::UpdateDisplayMode`).
- **Verified** on the dev Mac, build 883, with Sands exported (ABI 88):
  - **No settings:** the player opened borderless over the 2560 × 1440
    display it was on, at (0, 0), the menu bar hidden (`get_state`'s
    `display.menuBarHidden`), its game the whole window, and `auto` drew
    the 3D at 1920 × 1080 (0.75). On the 1512 × 982-point Retina display
    another time, the same.
  - **Render scale,** the same view: 1 (2560 × 1440) 8.7 ms of GPU, `auto`
    (1920 × 1080) 5.7 ms, 0.5 (1280 × 720) 3.8 ms.
  - **Aspects:** windows of 1200 × 900 and 1680 × 720 points were filled by
    the game edge to edge, the HUD at its corners and the camera's view
    wider, not stretched.
  - **macOS's full screen** from a window and back to borderless: in it
    `systemFullscreen` was true; back, the menu bar was hidden again 0.2 s
    after the window was out (before the fix it stayed shown).
  - **Kept:** quit in full screen, the player opened in it; switched to a
    1280 × 720 window and quit, it opened as that window. `set_window_size`
    made a framed window for the session and left `display.json` as it was.
  - **The editor:** its window and Game view as before (`windowIsTheGame`
    false, render scale 1). Cities builds against ABI 88 and loads.
  - **Since, for the game's G9a:** `WindowService::RequestQuit`, a game's
    Quit, which ends a player's main loop as its close button does (the
    game saved on the way out) and does nothing in the editor (module ABI
    89). Verified with Sands' pause menu: the player quit and its slot was
    written.
  - **Since, for the game's G9b:** BendGUI draws in more than one face
    (`AddFont`, `UseFont`, `CurrentFontIndex`; every frame starts in the
    default, and `GameHost::DrawActiveGameHud` puts it back after a game's
    HUD), each baked once however often a game asks (module ABI 90).
    Verified with Sands' forms in Courier Prime, in the editor across
    rebuilds and in an exported player, the editor's own text unchanged.
  - **Not exercised:** vsync off (on a 360 Hz
    display this game's frames take longer than a refresh either way, so
    the two measured the same), a window resized by hand being remembered,
    and frame interpolation at a scale below 1 (it is turned off there by
    design). Windows ran 2026-11-04 (windows-recheck.md step 8): borderless
    by default over a 2560x1440 display, full screen (a plain full-screen
    window, `systemFullscreen false`, the item offered rather than dimmed),
    a 1280x720 window and back without a restart and none black,
    `display.json` holding each choice, vsync and the render scale taking
    effect at once.

### P4

**E8 — Audio (landed).** After the game's G9, at "Sese geç" (the game's
D50, D51: its sounds and its music are made in code).
- **On miniaudio's engine** (`Infrastructure/Audio/AudioService.{h,cpp}`,
  `MiniaudioConfig.h`): the engine, its node graph and its resource
  manager are compiled in; the hand-made mixer goes. miniaudio mixes on its
  own thread and its calls may come from the main thread, which is the
  only one that makes them here.
- **Clips** as before (`CreateClip`, `LoadClip`), now at any sample rate
  (a long piece made at 22,050 Hz takes half the memory), and freed with
  `ReleaseClip` once nothing plays them.
- **One-shots** as before (`Play(clip, volume)`, which Cities uses), and on
  a bus, at a pitch, or at a point in the world (`PlayAt`).
- **Loops with handles:** `StartLoop`, then their volume, pitch and place
  while they play, and `StopLoop`.
- **3D:** a sound given a place is heard from it by the listener the game
  puts where its camera is (`SetListener`): panned, and quieter with
  distance (inverse from 3 m, a fiftieth of its loudness by 150 m).
- **Buses:** effects, music and interface, each with its volume under the
  master's, for a settings menu.
- **Streamed music:** `StartMusic(path)` plays a file from disk as it is
  read, looped, on the music bus. A piece made in code is a clip.
- **A game's sounds end with it:** `StopAll` at `GameHost::Clear`, before
  the module is unloaded.
- **Seen by numbers:** `get_state`'s `audio` (the device, how many sounds
  play and how many are loops or placed, each bus's volume, and the
  output's peak and RMS over the last second), and `set_audio_volume`.
- Module ABI 91 → 92.
- **Verified** on the dev Mac, build 888, with the game's T9 in Sands (at
  a master volume of 0.15, so the user's room stayed quiet):
  - The engine started with the editor (`running`, nothing playing). A
    Play started three loops (wind, music, the brush at 0); the music bus
    alone measured an RMS of 0.0049, the effects alone 0.0065.
  - Sweeping raised the RMS from 0.0059 to 0.0140, and it fell back when
    the sweeping stopped; a weigh-in played its bell (six sounds at once).
  - A vehicle issued added a placed loop, silent while parked; driven at
    4 m/s it was heard 2D, the RMS from 0.0051 at idle to 0.0250.
  - Robots spread: the nearest within 60 m were given loops.
  - Stop, and a game's end, left nothing playing.
  - The exported player played its title's wind and music. Cities builds
    against ABI 92 and loads (its one-shots are the same calls).
  - **Not exercised:** `StartMusic` from a file (the game's music is a
    clip), and a device lost while playing. Windows ran 2026-11-04
    (windows-recheck.md step 5.5): in the editor the wind and the music
    played (`get_state.audio` peak 0.229, 5 loops), and the brush and a
    vehicle were heard; whether a loop's volume change clicks was not
    listened for.

**E9 — HUD text beyond ASCII (met for Turkish).**
- BendGUI has drawn and typed UTF-8 up to U+017F (Latin Extended-A) since
  `6d25484b`: Turkish and most of Europe's Latin, which is all the game's
  D45 asks of P4.
- What is left waits for the game's P8: scripts past that (Cyrillic,
  Greek, CJK), which need fonts and a glyph cache, through GhostText or a
  text call of the HUD's own (`bend-gui-source/`,
  `ghost-engine-source/src/Runtime/Text/`).
- **For the game's G9c:** `PlatformService::PreferredLanguage()`, the
  language the system lists first as a BCP 47 tag (CoreFoundation's
  preferred languages on macOS, the user's locale on Windows), which a
  game starts in until its own setting says otherwise (module ABI 91).
  On the dev Mac it answered "en-TR", so Sands started in English.

**E15 — A floor under the camera's meter (landed).** Out of the game's
G11 (its night).
- **The problem:** `"ev100": "auto"` meters the light on the ground and
  was held only to EV100 -4. A game whose night is the one sun made dim
  (a moon) has the meter open the camera as wide for a low moon as for
  the day, so the dusk looks like noon and every glow, which is in
  cd/m² and does not follow the meter, burns white.
- **`"camera": {"ev100Min"}`** (`EnvironmentSpec::cameraEv100Min`,
  SceneParser, written only when not -4): the least light the meter opens
  the camera for; under it the picture darkens with the light, as a
  camera at its widest would. The renderer holds the meter's reading to
  it (`SceneRenderer`, where "auto" is metered), between -4 and 17.
- **Reachable:** `set_camera {"ev100Min"}` (and in its answer), the
  environment's fields (`ReadEnvironment`/`WriteEnvironment`), and the
  Architect's prompt (a night at 3 to 5). Module ABI 92 → 93.
- **Verified** on the dev Mac, build 889, by the game's G11: Sands raises
  it to 3.3 by night and the windows stayed at 217-244 of 255 where they
  were 255 without it; Stop put it back to -4 (`set_camera`'s answer).
  A scene that names none meters as before, the floor being the old
  clamp. Cities rebuilt against ABI 93 and opened (8 objects).
  - **Not exercised:** a path-traced scene with a floor (the exposure is
    the one the raster draw and the tracer share), and Windows.

**E16 — Wind ripples on a ground layer (landed).** Out of the game's G10c
(the sand's material).
- **The problem:** a ground layer was a colour, a roughness and a grain of
  noise; a desert's sand reads by its wind ripples, which no texture of the
  Desert's can give, since the layer lies over it.
- **`GroundLayerSpec::rippleHeightMetres`, `rippleMetres`, `rippleWind`:**
  crests about `rippleMetres` apart lying across the wind, bent by two slow
  noises so they wander and fork, higher in some patches than others, the
  height along the wind a sine and its second harmonic (a long windward
  side, a short lee); only their slope is drawn, into the normal where the
  layer covers, so the sun's angle shows them. They fade out where a crest
  is under two pixels from the next. None at height 0, the default, so a
  layer that names none is drawn as before (`SceneRenderer`'s
  `GroundLayerRippleSlope`, checked by `GroundLayer.cpp`). Raster only, as
  the layer's grain is. Module ABI 93 → 94.
- **Verified** on the dev Mac, build 892, by the game's G10c (crests 11 cm
  apart, a centimetre high, across the dunes' wind): strong at 07:12,
  faint at noon, gone to smooth sand some tens of metres off; none on the
  swept clay.
  - **Not exercised:** a path-traced frame (the tracer's ground has no
    ripples), Windows.

**E17 — A tap seen once, in its frame (landed).** Found testing the game's
admin form (F1), 2026-10-31.
- **The problem:** a game reads keys in its Update with `Input::WasPressed`,
  Sands after `SceneGame::Update` has stepped its world. Each substep's
  `Input::BeginBehaviourStep` wrote the behaviours' edges into the same set
  WasPressed reads: the first substep of a frame put back the edges kept
  for it, the second cleared them. So a frame of two substeps (one longer
  than 16.7 ms) lost its taps, and a frame of none left them to be seen
  again on the next frame that stepped. An exported Sands at 21-28 ms a
  frame answered 12 of 20 presses of Tab.
- **The fix** (`Infrastructure/Input`): the step's key edges are a set of
  their own, as the mouse's already were. `BeginBehaviourStep` writes and
  clears `s_pressedInStep`/`s_releasedInStep` and never the frame's; a
  behaviour reads them through `Input::WasPressedInStep`/
  `WasReleasedInStep` (`SceneService`'s host table), and `WasPressed`/
  `WasReleased` are the frame's edges alone. What a behaviour sees is
  unchanged; a game's Update sees each tap once, in the frame it was made.
  No module ABI change: no type or signature changed, and a module built
  before reads the frame's edges through the same call.
- **Verified** on the dev Mac, build 893:
  - A harness of `Input.cpp` alone, 30 taps a frame apart under five
    patterns of substeps: before, a game's Update saw 30, 0, 60, 20 and 30
    of them (one substep a frame; two; 120 Hz's none-one; a slow none,
    none, two; mixed); after, 30 every time. Behaviours saw the same
    before and after (30, 30, 30, 20, 30: a step that comes after two
    taps fires once, as it did).
  - An exported Sands pressed Tab 20 times a quarter of a second apart:
    12 answered on build 891's runtime (23.6 ms a frame), 20 on build
    893's (27.9 ms a frame).
  - **Not exercised:** the AI scene's behaviours in the editor (the
    harness stands in for them), Windows, Cities.

**E18 — What a raster frame costs, and a cheaper sun shadow (landed).** At
the game's "Start performance": P3's frame p95 of 16.7 ms with 300 robots
and 2,000 crates, which G6 left at 17.3-18.0 ms.
- **`set_raster_debug`** (`RasterDebug.h`, `GameHostCommands.cpp`; only
  where the agent server is, a Debug editor or a development export): turn
  off the sun's shadow lookups (`sunShadows`, the cascades still drawn),
  the soft shadow (`softShadows`, the point sun's nine taps instead), the
  aerial perspective, every material's images (`meshImages`), or what is
  drawn into the cascades (`objectsCast`, `instancesCast`,
  `heightfieldsCast`). Measured with `measure_render` before and after.
- **What it found** in Sands' P3 view (a development export beside the
  editor through `run_export`, borderless on the M2 Pro's built-in display,
  auto render scale 0.5, so a 1800 × 1169 target; GPU medians): the sun's
  shadow lookups 3.2 ms of 12.6, the soft shadow 2.0 of those over the
  nine-tap filter, the heightfield into the three cascades 1.7, the images
  1.2, the belts and crates 2.2, the aerial perspective 0.3; robots and
  objects in the cascades next to nothing.
- **The soft shadow's search** (`SunShadowMap.cpp`, `SunVisibilitySoft`):
  eight depths in place of sixteen, and a point none of them shades is lit
  and one all of them shade is in the shadow's middle, so only a point in a
  penumbra pays for the thirty-two-tap filter.
- **No images under a whole layer** (`SceneRenderer.cpp`, the object
  program): the ground layer's cover is found first; where it is whole the
  mesh's own texture, normal map and metal-roughness map are not read,
  which changes nothing there. The derivatives they are read with are taken
  before that branch (`SampleLaidOnGrad`, `MappedNormal`'s new arguments),
  since a derivative in a branch is undefined.
- **Verified** on the dev Mac (builds 904-912):
  - P3's view, three or four measures of 4-5 s: frame p95 18.5-23.9 ms at
    build 904; 16.6-16.8 ms at build 907 (the same session's conditions,
    nothing changed yet); 15.6-15.9 ms at build 910 and 16.1-16.2 ms in
    three of four runs at build 912 (one 17.2), GPU median 12.6 -> 11.1-11.4
    ms. An ordinary view at the field office: 14.5-14.7 ms. The main thread
    waits on the GPU (`sample`): the frame is the GPU's.
  - The picture: two fixed views of a held world, old soft shadow against
    new, 954 and 1,373 pixels of 8.4 million differ (PSNR 56 and 72 dB, a
    penumbra's edge); with and without the images skipped, no pixel more
    than 2 levels.
  - **Not done:** the heightfield into the cascades (1.7 ms) is the next
    lever. **Seen, not fixed:** the point sun's nine-tap filter
    (`softShadows` off, and every scene without a physical sky) drops most
    of a building's long shadow at 08:00, which the soft shadow draws; it
    predates this work.
  - **Not exercised:** Windows, a path-traced frame (untouched), a scene
    other than Sands.

**E19 — Ground that changes (E19a-E19e landed).** Out of the game's G13 (its
D59-D62, 2026-10-31): the dunes become sand a player digs down to the
clay, its heights every 10 cm, piling at the angle of repose. The sand's
flow and what a brush does are the game's (its D61); the engine draws the
ground as it changes.
- **E19a A heightfield that deforms, at 10 cm near the camera**
  (`Heightfield.h`, the heightfield program in `SceneRenderer.cpp`,
  `HeightfieldGlsl`):
  - The 1 m heightfield stays the whole field, written in place with
    `WriteSamples`, which keeps every rectangle written (`TakeChanges`)
    rather than one around them all, so two robots far apart upload two
    strips.
  - A detail level: chunks of 10 cm samples (the spec's
    `detailSampleMetres` and `detailChunkSamples`), kept on the GPU for the
    `residentDetailChunks` nearest the camera as the ground layer's texels
    are (E3c's `FocusOn` and wanted chunks, E3d's rectangles), the rest
    drawn from the 1 m heights.
  - CDLOD's finest levels go down to 10 cm where a detail chunk is
    resident: the vertex shader reads it, the normal is worked from it where
    the ground is lit, the sun's cascades cast it (the shared
    `HeightfieldGlsl`), and `HeightAt` and `RayHit` (the editor's pick) read
    it.
  - **Acceptance:** a 10 cm groove and a 33-degree pile drawn where the
    game wrote them, the next frame; no seam between detail and base or
    between levels; the game's P3 view at 16.7 ms p95 with the detail on;
    uploads <= 1 MB a frame with 300 robots at work.
  - **Landed** at the game's "Start E19a" (module ABI 95):
    - `Heightfield`: `detailChunkSamples`, `detailSampleMetres` and
      `residentDetailChunks` (a chunk over a finest node, its
      `NodeSamples` samples a side; a detail sample the middle of its
      square); `FocusOn`, `TakeWantedDetailChunks`, `WriteDetail`,
      `ClearDetail` and `TakeDetailChanges`, as a ground layer's texels;
      `TakeChanges` keeps every rectangle written (those within a node
      joined, sixteen at most); `HeightAt` reads the detail as the GPU
      does.
    - The renderer: every chunk's entry (R16UI) and the resident chunks'
      samples (an R16 array) on units 2 and 3, the composite's, so the
      object program stays under 16. A height is read between four detail
      samples, the chunk looked up once where all four lie in it, the
      samples' where a chunk has none, so the detail blends into them.
      Levels below 0 until a quad is about the detail's spacing (12.5 cm
      within 10 m, 25 cm within 20 m, 50 cm within 40 m), their boxes the
      level 0 node's, which takes its chunk's detail in; lit by the
      detail's normal at their vertices, a quad either way, and coarser
      levels by the samples' per pixel as before; the sun's cascades draw
      no finer than level -1.
    - `set_raster_debug {"heightfieldDetail"}` draws a heightfield from
      its samples alone, to price and to compare.
    - **Verified** on the dev Mac (editor builds 916-918): with the detail
      on, a toothbrush groove 20 cm deep and a trough with 33-degree sides
      (twelve walk-behind passes a cell apart, 6.5 cm each) drawn where
      they were cut, and with it off not (screenshots and their
      difference); below the horizon in three directions, no sky through
      the ground; 300 robots at work wrote at most 13 KB of heights a
      frame (p95 240 bytes). P3's view in a development export: frame p95
      14.5-15.0 ms with the detail on against 13.9-14.1 off, GPU median
      10.4-10.6 against 9.6-9.7. The first try lit every pixel from the
      detail and drew the finest levels into the cascades: 20.5-20.9 ms
      (+2.4 ms the pixels, +1.2 ms the cascades).
    - **Not exercised:** the editor's pick on the detail (`RayHit` reads
      `HeightAt`, no click tried); Windows.
    - **Seen, not this milestone's:** a robot's first cut into a chunk
      near the camera makes the whole chunk dirty, and one frame in 80 s
      where several did took 5.7 ms of the game's sand writing (the
      layer's whole chunks, G13a's path).
- **E19b Marks on a ground layer** (`GroundLayer.h`, the object program):
  - A second byte a texel that the game writes, its marks (0 untouched,
    255 just swept): a marked texel is drawn without the wind's ripples, a
    shade darker and smoother, as fresh sand is.
  - A layer over a heightfield that deforms may drop its lip (`lip:
    false`), since the ground's own edge is drawn now.
  - **Acceptance:** a toothbrush's 5 cm stroke a crisp mark at 4 cm over
    its 10 cm groove; the ripples gone where swept and kept where not.
  - **Landed** at the game's "Start E19b", with its D66-D67 (marks kept,
    plain and smooth; module ABI 96):
    - Not a second byte of the texels: a 5 cm stroke is narrower than a
      10 cm texel, so the marks are a grid of their own,
      `markTexelsPerChunkSide` a chunk's side (Sands: 800, 4 cm), a byte
      each, kept for the `residentMarkChunks` nearest the camera as a
      heightfield's detail is (`FocusOn` chooses them with the texels'
      chunks; `TakeWantedMarkChunks`, `WriteMarks`, `ClearMarks`,
      `TakeMarkChanges`), an R8 array on the composite's units 4 and 12
      with its chunk map, so the object program stays at 15 units. Read
      between four marks' centres (the texture's own filter inside a
      chunk, four reads beside its edge) and cut at half within half a
      pixel: a straight edge is drawn where the game's distance-coded
      marks put it. A marked spot has no ripples, is `markShade` darker
      and keeps `1 - markSmoothing` of the grain's variation; the marks
      fade out over the last fifth of `MarkReachMetres`, how far every
      chunk keeps them for sure (to the nearest that keeps none, less the
      half chunk the camera may move before they are chosen again).
    - The grids are made with the layer, one a chunk that may keep marks,
      and passed from chunk to chunk: one made while the game is played
      cost its first touch of every page, 2.0-2.6 ms a chunk in the
      editor, against 0.02 ms written into one kept.
    - `lip: false` leaves the layer's edge unlit and the bare ground
      beside it unshaded.
    - `set_raster_debug {"groundMarks"}` draws a layer unmarked, to price
      and to compare.
    - **Verified** on the dev Mac (editor builds 919-924), with the game's
      marks (G13 below): a toothbrush's 5 cm stroke drawn as a band 5.4 cm
      wide with one-pixel edges over its groove (41 pixels at 1.33 mm a
      pixel, looked at straight down), the ground in it flat at level 144
      where the ripples beside it run 149-155; three push broom lanes and
      their windrows drawn as fresh sand, the same after the save is read
      again; the game's marks a frame median 0.001 ms, p95 0.05, most 0.67
      while a sweeper drives across chunks; and the marks' price on the
      GPU in the editor's Game view over those lanes (2528 x 1422) 0.40 ms
      (median 11.69 against 11.28 unmarked, three pairs).
    - **Seen, not this milestone's:** with the ripples gone a windrow's
      32-degree slope shows fine terraces, the flow's steps drawn by the
      detail's normals; and the game's other writes of a chunk that comes
      near (its cover and its detail) still make fresh grids, the ~2 ms
      frames E19a saw, which the same reuse would take away.
- **E19c The picture of ground that changes** (landed with the game's
  G13d, at its "Start G13d", 2026-10-31; module ABI 97):
  - **Each sun cascade at the levels drawn** (`SceneRenderer::
    PlaceHeightfields`, `castingNodes` a cascade): a cascade draws a
    heightfield from the level the picture draws the nearest ground it
    shadows at, the first level whose nodes are drawn out that far
    (`shadowedFrom`: the first region's from the camera, a slice's from
    where it starts or where the first region ends). Cast no finer than
    50 cm, as E19a did, a pile's foot curving up under the 50 cm chords
    stood below them and was shadowed in dark patches round every pile,
    on the side facing the sun too; drawn at 12.5 cm and cast so near the
    camera, none. In P3's view it costs 0.03 ms of GPU over E19a's one set
    (`set_raster_debug {"heightfieldsCastAsDrawn": false}` casts as E19a
    did, to compare).
  - **Cheaper to cast:** a heightfield's nodes go into a slice's cascade
    only where their shadow can reach the slice (its caster planes, as an
    object's); the heightfield program reads the detail by the sampler's
    own filter where the four samples round a point are in one chunk (one
    read for four), measures how far a point slides onto the next level
    to the samples' height (one read for five), and a level of the
    samples or coarser, and a point of the level under it slid all the
    way onto it, reads the samples only, in every pass alike, so the
    passes still draw the same ground and no seam opens where levels
    meet. The heightfield's part of P3's frame (`heightfieldsCast` off):
    2.35 ms of GPU before, 2.0 after; most of it is the soft shadow's
    search on the ground it shadows, not the casting.
  - **Kept grids:** a heightfield's detail and a ground layer's texels are
    made with them, one a chunk that may keep them, and passed from chunk
    to chunk as E19b's marks are: a sweeper driven 14 s across new chunks
    in the editor, the game's sand writing took a frame at most 1.19 ms
    (p95 0.07).
  - **One frame in 32 timed on the GPU** (`RenderTiming`): ending a
    GL_TIME_ELAPSED query makes Apple's GL hand the GPU the frame's work
    so far and wait for room in its queue, which kept the CPU and the GPU
    from working at once; with every frame timed the player's main thread
    waited 40 % of the time inside that query, and Sands' P3 frame took
    16.3 ms median, 14.2 untimed. Every player paid it, shipped ones too.
    Now one frame in 32 is timed, which get_state's `game.render` reads;
    `measure_render` times every frame of its window as before, or none
    with `{"gpu": false}`, the frame as a player has it, and says which
    (`gpu`).
  - **Verified** on the dev Mac (editor builds 925-932, development
    exports beside the editor on Home, 1800 x 1169 at render scale 0.5,
    120 Hz, vsync): the pile's foot without patches at 10:00 and its
    shadow at 07:30 (screenshots; a test pile laid by the game's
    `game_pile`); the editor's GPU time at two views unchanged by the
    cascades' levels (9.66 -> 9.55 and 9.95 -> 9.85 ms); the pile drawn
    the same after the cheaper reads, 1 % of its pixels a few levels off,
    the most at its outline (a sub-pixel shift); P3's view, measured
    untimed: frame median 14.0-14.1 ms, p95 16.7-17.1, and with the game
    digging (a push broom sweeping side to side, 4 t piles laid every 4 s
    to slide, grains rolling) median 14.2-14.4, p95 16.8-17.4 (every frame
    timed, as before this: median 16.9-17.0, p95 18.7-19.3); GPU median
    12.8 while digging, and the game's tick p95 1.2 ms of its 1.5.
  - **Not done:** P3's p95 is 0.1-0.7 ms over 16.7 ms while digging; the
    frame is the GPU's (the main thread waits for it at the swap). The
    levers measured: the ground's own shadow (2.0 ms, most of it the soft
    shadow's search), the detail (0.6 ms), the marks (0.2 ms); the game's
    survey map in the HUD is 1.2 ms of the main thread, which waits anyway.
    Left for a performance step of its own (the user's word, 2026-10-31),
    which E21 is: the main thread waited for the GPU because the GPU waited
    for it. The flow's terraces on a slope were not taken on: faint on piles
    at rest, they were judged not worth a smoothing of the detail's normals,
    which would blur a toothbrush's groove.
  - **Not exercised:** Windows; a path-traced frame (untouched).
- **E19d Walls of the layer's own** (landed with the game's G13h, at its
  "conveyorları yerleştirdiğimde, bu şekilde dik yamaçlar oluşuyor. Ayrıca
  dik yamacın duvarları zemin olarak gözüküyor", 2026-11-01; module ABI
  98): a ground layer lay only on the faces that look up (a normal's y
  from 0.5 to 0.7), so a wall cut in Sands' sand showed the Desert's own
  material, its clay, its texture stretched up the wall by the X and Z it
  is laid by. A layer may now be what the ground is made of
  (`GroundLayerSpec::coversSides`): then the faces too steep for it are
  drawn in it too wherever they stand higher than `sidesFromMetres` (cut
  at half a pixel, adding to its cover where the two meet), in its colour
  and roughness, its grain read across each face (on the two upright
  planes, by which way the face turns) and with no ripples and no marks.
  The side's grain is worked out only where there is a side, from the
  spans taken where every pixel of a quad runs (E18's rule). Sands sets
  it from 1.5 cm over the clay, half its 3 cm sheet, where its cover ends.
  - **Verified** on the dev Mac (editor builds 946-947): a pit 6 m wide
    cut 3 m deep in Sands' dunes with straight walls, held at 10:00, seen
    from outside: its lit walls rgb(168-174, 149-155, 119-125) as the sand
    round it (161-168, 142-148, 113-118), and with the sides off
    (`game_sand {"sides": false}`) rgb(156, 125, 96), the clay floor's
    colour (150-158, 115-125, 86-97); the floor, the rim and the sand round
    it the same either way, and build 947's pictures the same as 946's to
    the pixel. Its cost in the editor's Game view at the start (1264 x 711,
    six rounds of 3 s, on and off in turn): GPU median 14.18 ms on, 14.10
    off; worked out on every pixel of the sand, as first written, the side's
    grain measured about 0.7 ms more.
  - **Not exercised:** Windows; a path-traced frame (raster only, as the
    layer is); a player.
- **E19e Pressed marks** (landed with the game's G16, at its "arabalar
  kumda iz bıraksın", 2026-11-01, with its D92-D93; module ABI 99): a
  layer's marks are where it was disturbed, drawn as fresh sand, but a
  tyre's track in sand is more: a groove whose walls the sun lights from
  one side, a darker, smooth floor, a tread across it, on swept sand as on
  the dunes. A layer's marks may now be pressed
  (`GroundLayerSpec::pressedMarkMetres`, `pressedMarkShade`): a second grid
  at the marks' spacing, kept and let go with them, a byte a mark from 0
  (not pressed) to 255 (pressed `pressedMarkMetres` deep), written as the
  marks are (`WritePressedMarks`, `ClearPressedMarks`, `PressedMarksOf`).
  The object program reads it between the marks' centres and does not cut
  it: the depth's slope, from the marks half a mark to either side and
  read only where the ground is pressed, tilts the normal, so the groove is
  its light; there are no ripples where it is pressed (a fifth of the
  depth smooths them whole), the grain is calmer as a mark's and the floor
  up to `pressedMarkShade` darker; the slope fades out as a mark shrinks
  under a pixel. The ground is not lowered. Such a layer's marks are an
  RG8 array, a chunk keeping its slot while it keeps either grid, each
  rectangle paired for it (`GroundLayerMarkPairs.cpp`, optimised in every
  build as `Atmosphere.cpp` is: at -O0 a chunk coming near was 13 ms of a
  Debug editor's frame, and the pairs' buffer only grows, since a vector
  shrunk at -O0 lets its elements go one at a time, another 4 ms). It takes
  no texture unit of its own: the object program's 16 are all in use.
  - **Verified** on the dev Mac (worktree editor builds 979-982): Sands'
    sweeper truck driven over the dunes presses two 34 cm tracks, 2.5 cm
    (128) under its tread blocks every 31 cm and 0.65 of that between,
    drawn smooth and darker where the ripples run beside them, and seen
    from above, a sweeping turn's rear tracks on the swept strip with one
    wall lit and one in shade. The same view, held: GPU median 12.52 ms
    with the tracks, 12.56 without, 12.58 with the marks one byte each
    (`game_sand {"pressedMetres": 0}`), within the noise. Frame CPU while
    driving across new chunks, three rounds: max 7.5-8.0 ms paired, 6.7-7.8
    one byte each (25.4 ms paired before its pairing was optimised and its
    buffer kept); the first drive after an editor starts has a frame of
    60-65 ms either way.
  - **Not exercised:** Windows; a player; a path-traced frame (raster
    only, as the layer is).
- Module ABI raised by each. Raster only, as the heightfield is (D6).

**E20 — The studio's card in the player's opening (landed).** The user's
word (2026-10-31): after the Ghost Engine splash, the studio's. A
project's manifest names it, `"studioSplash": {"logo": "<a PNG in the
project>", "background": "#RRGGBB"}` (black where none is named); the
player (`PlayerMain`'s `UseStudioCard`, `PlayerSplash`) cuts to the card
once the engine's has played, no crossfade (the user's word), its logo
centred and fitted to 30 % of the window's shorter side (120 to 340
points), and holds it for 2.4 s and while the game loads behind it.
Sands' card is black. A key or a click ends the whole opening. The logo
is drawn in its own colours by BendGUI's new `DrawImage` (an icon is a
template drawn in its tint alone). The editor keeps the key when it
writes the manifest (`LocalDataService::SaveProjectToDisk`, as
`exportLeavesOut`). Nothing in the module contract changed: no ABI
raised.
- **Verified** on a development export of Sands (build 937, the card's
  first, faded form: the engine's card, the card, the game's first frame)
  and on that export with build 938's player and the black card:
  screenshots about 0.1 s apart go from the ghost whole (10,255 white
  samples, no red) to the logo whole (no white, 5,322 red), no frame
  between holding both.
- **Not exercised:** Windows.

**E21 — A frame handed to the GPU sooner (landed).** Out of the game's
G13j, P3's frame with digging under way (its "bu adımı yapalım",
2026-11-01), whose p95 was a few tenths over 16.7 ms (E19c).
- **What held it:** sampled with macOS's `sample` in a development export
  at P3's scene (300 robots at work, 2,000 crates, 4 t piles sliding),
  the player's main thread waited for the GPU at the swap (27 % of it) and
  in the two blits that present the picture (13 %), drew the game's HUD
  (17 %) and set the scene up (27 %). Apple's GL hands the GPU a frame's
  commands only when the picture is presented, and lets one frame wait,
  so the GPU drew nothing of a frame while the CPU set it up: held still,
  a frame took the CPU's part and the GPU's one after the other, 15.0 ms
  for the GPU's 11.8 and the CPU's 3.2.
- **The flush:** `SceneRenderer::Render` hands the GPU the sun's cascades
  (`glFlush`) as soon as they are drawn, so it draws them while the colour
  pass is set up. Nothing drawn changes, and the flush is in the raster
  branch only. Held still, the frame takes 12.8 ms for the GPU's 12.1, the
  CPU's setting up now 1.4.
- **Verified** on the dev Mac (editor builds 983-984, development exports
  beside the editor on Home, 1800 x 1169 at render scale 0.5, 120 Hz,
  vsync), at the game's P3 scene with its robots kept at work (its
  `game_build` `empty`), three windows of 5 s each, untimed; p95 before
  and after: quiet 16.1-16.3 and 15.3-15.6 ms; a 4 t pile laid ahead every
  4 s 16.67-16.88 and 15.6-16.2; every 2 s 17.05-17.36 and 15.9-16.4; the
  player sweeping with a push broom, the view tipped to -52 degrees,
  15.1-15.2 after. The medians fell about 0.3 ms.
- **Not done:** the HUD's survey map (1.3 ms of the main thread) and the
  one frame in 32 timed on the GPU (its query's end still waits for the
  GPU, 2 % of the main thread) are left as they are: the target holds
  without them.
- **Not exercised:** Windows (a flush is GL's own); a path-traced frame.

**E22 — A heightfield's detail drawn at its own spacing, lit a pixel at a
time (landed).** Out of the game's G18, the sand's gradient flow (its D104,
"Hepsi", 2026-11-02): with it a pile is within 4 % of a cone and a tool's
groove is a cell wide and a centimetre or two deep, and the picture did not
show it. The finest level's quad was 12.5 cm over 10 cm cells (a node of 32
samples drawn as 32 quads, three levels down), so a one-cell groove was drawn
at half to all of its depth by where it lay between the quad's points; the
ground was lit by the detail's normal at the vertices, a quad apart and
blended between them, so a groove's wall and its floor shared a shade; and
the heights between the detail's samples were the sampler's bilinear, so a
slope was facets with a crease at every sample.
- **Every point of the finest level on a sample:** `HeightfieldGlsl::PatchQuads`
  is 40 (it was `NodeSamples`, 32). A node still spans 32 samples, so a
  level-0 quad is 0.8 m, and the finest level is the first whose quad is no
  wider than the detail's spacing: with 10 cm detail under 1 m samples,
  level -3, whose quad is exactly a detail sample. With detail on, the grid
  is offset by half a detail sample, so every point of that level stands on a
  detail sample's middle and reads its height exactly; a level of the samples'
  or coarser, and a point slid all the way onto one, read the samples as
  before (E19c).
- **Catmull-Rom between the samples:** `HeightfieldCubicValue` reads the
  sixteen detail samples round a point — off one chunk's slot where they all
  lie in it, a texel at a time across a chunk's edge, the samples' where the
  chunk has none — and holds the result within the sixteen's lowest and
  highest, so a step does not ring. The surface passes through every sample
  and bends between them: a slope is one surface. `Heightfield::HeightAt`
  does the same on the CPU, so the editor's pick meets the ground drawn.
- **Lit a pixel at a time:** the detail array is RGBA16 now: a texel's height
  and, beside it, its sample's rise over a cell east and south ((h[x+1] -
  h[x-1]) / 2, offset by 32768), baked on the CPU as a rectangle is uploaded
  (`UploadHeightfieldDetail`, the rectangle grown by a sample, a neighbour's
  samples read across a chunk's edge) and a neighbour's edge strip baked
  again when a rectangle reaches the edge or a chunk gains or loses its
  detail (`UploadHeightfieldDetailEdges`). `HeightfieldPixelNormal` lights
  every pixel of the ground from the rises under it; where there is no
  detail, from the samples' normal, as before.
- **The morph band:** `kHeightfieldMorphStart` is 0.8 of a level's range (it
  was 0.85), so a level's points slide onto the next's over a fifth of the
  range; 0.78 is the least that leaves no seam, since a node's far side must
  be nearer than where the next level's slide starts.
- **Switches:** `set_raster_debug` has `heightfieldCubic` and
  `heightfieldPixelNormals`; off, the heights are the sampler's bilinear and
  the light the vertices', as E19a drew them. The sun's cascades read the
  heights as the picture does (`SunShadowMap::SetCastersHeightfield` takes
  `isCubic`), or a seam opens between a slope and its shadow. No ABI change:
  the renderer's own and the GLSL's.
- **Verified** on the dev Mac (editor build 985): a plateau of 8 x 1 m laid
  in the editor (the game's `game_pile`) and two grooves cut in it
  (`game_stroke`: a toothbrush's, 400 units, and a hand broom's, 200), seen
  from 3 m at pitch -32 at 10:00. With every switch on the grooves are drawn
  at their depth wherever they lie and the plateau's slopes are one surface;
  each switch off changes the picture where it should and nowhere else
  (pixel normals off: 13.6K pixels, at most 19 of 255, on the grooves'
  walls; Catmull-Rom off: 9.3K pixels, at most 27, on the plateau's slopes;
  detail off: 1.06M pixels, the whole plateau).
- **The cost, measured** the day after (a development export of build 985,
  started by hand with no editor beside it, 1800 x 1169 at render scale
  auto, 120 Hz, vsync; `measure_render` windows of 5 s, untimed, two or
  three a configuration, interleaved; the game's scene as G17 leaves it:
  the inner regions' permits bought, 63 Bins where their sectors meet
  (`game_build bins`), 300 medium robots spread by them and every Bin
  filled so that they haul (`game_robot spread`, `game_build fill` with
  2,000 crates at each Bin), 2,002 crates on seven 20 m belt loops round the
  field's centre, the player at (0, 0) facing north at pitch -12, 10:00,
  saving off; the game's G19 took the belts out the day after, so P3' since
  has none). The frame's p95 with every switch on: 14.5-14.8 ms (median
  13.5-13.8); `heightfieldCubic` off 14.2-14.7 (13.2-13.6);
  `heightfieldPixelNormals` off 13.9 (12.7-13.0); the detail off, median
  11.5. With a 4 t pile laid 8 m ahead every 4 s as the robots haul:
  14.6-14.7 (13.6-13.7), Catmull-Rom off 14.6-14.8, both switches off 13.8
  (12.9). Timed on the GPU, every frame: 12.4 ms with everything on, 12.4
  with Catmull-Rom off, 11.9 with the per-pixel light off, 11.6 with both
  off, 10.75 with the detail off, so E22 costs 0.85 ms of GPU at this view
  (0.5 of it the per-pixel light, Catmull-Rom under 0.1) and the detail
  costs 1.7 ms with it. Tipped to -52 degrees, the near sand filling the
  picture: medians 10.4 with everything on, 9.9 with both off. P3's 16.7 ms
  holds by about 2 ms, so every switch stays on (the game's D104). E21's
  scene is not this one (its robots dug; since the game's G17 they haul,
  and wait at an empty Bin), so the two sets of numbers are not compared.
- **Seen, not fixed:** at the tipped view, and at the ordinary one with the
  detail off, about one frame in twenty takes 25 ms (three refresh periods)
  in every configuration, E19a's drawing included, while the frames between
  stay short; the ordinary view with the detail on shows none. Not E22's;
  likely the frame timed on the GPU one in 32 (E21 "Not done") or the swap,
  to be looked at with P3's next measurement. And the game's: with a 4 t
  pile every 4 s its tick is 2.2-2.4 ms median and 2.6 p95, over its 1.5 ms
  budget (E19c measured 1.2 with the automaton); G18a's flow budget is the
  game's to tune (its G18b).
- **Not exercised:** Windows (the GLSL is shared, and RGBA16 is GL 3.3's);
  `HeightAt` against the GPU's height (it mirrors the shader's arithmetic;
  the pick was not measured on a slope); a heightfield whose detail is not a
  tenth of its samples (its finest level is still the first whose quad is no
  wider than the detail's spacing, and only an exact tenth puts every point
  on a sample).

**E23 — A job system in the runtime (planned; gated by the game's G20d).**
Out of the game's G18 and G20, the sand's gradient flow at scale (its D102,
D109, D110; the user's "DOTS, Jobs" word, 2026-11-03). The game's Core
steps the sand as a Jacobi relaxation over awake tiles: every tile reads
the standing heights and writes its own block, order-free by construction
(its G20b makes the two shared writes data). What it lacks is threads to
read the tiles beside each other, and the renderer has the same shape in
two places (E22's detail bake, E19e's mark pairing: rows into a staging
buffer, one GL call after). One pool, the runtime's, so a game's
simulation and the renderer never oversubscribe the cores between them.
- **Goal:** `ParallelFor(count, batchSize, function, context)` for the
  main thread: batches handed out to worker threads and the caller alike,
  the fence the return, nothing scheduled and nothing outliving the call.
  A job touches no EnTT registry, behaviour instance, GL, Metal, BendGUI,
  `LogService` or agent server (CLAUDE.md "Threading contract"), allocates
  nothing that outlives it, takes no lock the caller holds, never calls
  `ParallelFor` itself, never throws. Determinism is the caller's: outputs
  by index into storage sized before the fork, reductions added by the
  caller in a fixed order, never "whichever batch finished first".
- **Design** (`Contexts/Services/JobService.{h,cpp}`, `class GHOST_API
  JobService : public IAppContextUnit`; `GHOST_API` for the vtable and the
  inline template another image instantiates, `GhostApi.h:8-16`):
  - Registered in `AppContext.cpp` after `CommandRegistry` and before
    `RayTracingService` (so its state section and command have a registry;
    `ServiceLocator::ShutdownAll` runs in reverse, so it is shut down after
    the agent server and the tracer).
  - Workers = min(performance cores − 2, hardware threads − 3), at least 1:
    4 on this 6 P + 4 E M2 Pro as a starting point only — under today's
    load 5-7 measured equal or better; the count is set by measurement in
    a development export, through `set_job_workers`, never from the bench.
    P-cores from `sysctlbyname("hw.perflevel0.physicalcpu")`, 0 where the
    platform does not say.
  - `JobServicePlatform.h` with `JobServicePosix.cpp`
    (`pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE)`,
    `pthread_setname_np`) and `JobServiceWin32.cpp` (`SetThreadPriority`
    ABOVE_NORMAL, `SetThreadDescription`), listed per platform in the
    engine's CMakeLists beside `ProcessPosix.cpp`/`ProcessWin32.cpp`.
    Under load the QoS is what keeps a worker off the E-cores while the
    main thread waits on it; idle it changed nothing measurable.
  - Idle: a worker spins at most 50 µs for the next fork, then parks on a
    condition variable (a tick comes every fourth frame at 120 Hz, so the
    workers are parked almost always). Measured empty fork-join: 3.5-5 µs
    median spinning, 5-10 parked, p95 8-20.
  - Serial on the caller after `Shutdown` and at 0 workers, so nothing
    that calls it has a second path. Load-bearing: `DeactivateContexts`
    shuts the APP context before the GAME context (`Contexts.cpp:39-40`);
    the controller and the player call `GameHost::Clear` first
    (`PlayerMain.cpp:695`), but the fallback stays.
  - Only the main thread calls it, one at a time, never nested; Debug
    asserts both. Workers are joinable members started in `Bind`, joined
    in `Shutdown`, never detached (`AtmosphereBuilder.cpp:6-16`,
    `FrameCapture.cpp:388` are the pattern).
  - Across the module boundary: a function pointer and a `void*` context;
    the functor template in the header is instantiated in the caller's
    image, so no `std::function` crosses.
  - Instruments: `get_state`'s `jobs` (`workers`, `default`,
    `performanceCores`, `hardwareThreads`, `forksLastSecond`,
    `forkMedianUs`, `forkP95Us`, `longestForkUs`) and `set_job_workers
    {"count": n}` (0..16, −1 the default), registered in `Bind` and
    removed in `Shutdown` as `RayTracingService` does
    (`RayTracingService.cpp:97, 141, 206-209`); a `GHOST_DEBUG_HOOKS`-only
    `test_jobs {"forks", "count"}` running empty forks and index-slotted
    partial sums, so the pool is verified by numbers with no game.
  - `JobService.cpp` on the `-O2`-in-Debug list (`CMakeLists.txt:91-95`),
    as `GroundLayerMarkPairs.cpp` is, so a Debug editor's fork costs what a
    player's does. The background threads — `AtmosphereBuilder` (35 ms a
    build every 0.4 s of Sands' day), `FrameCapture`'s writer — drop to
    `QOS_CLASS_UTILITY`, one line each, checked that the sun's tables
    still arrive before the sun moves 0.1°.
  - Module ABI 99 → 100 (CLAUDE.md: a runtime service a game calls); the
    header reaches the SDK by itself (`copy-project-sdk.cmake:37`).
- **Milestones** (one commit each; land the engine first, the game's G20e
  follows):
  - **E23a The service.** Files:
    `ghost-engine-source/src/Runtime/Contexts/Services/JobService.{h,cpp}`,
    `JobServicePlatform.h`, `JobServicePosix.cpp`, `JobServiceWin32.cpp`,
    `Contexts/AppContext.cpp`, `Contexts/Game/GameModule.h`,
    `ghost-engine-source/CMakeLists.txt`, `version.txt`, engine
    `CLAUDE.md` (the service list, the threading contract's thread list,
    "Verify without hands"), `ARCHITECTURE.md`, this plan. Acceptance: the
    Debug editor boots logging `[Jobs] 4 workers (6 performance cores, 10
    hardware threads)` and `get_state.jobs.workers == 4`; `test_jobs
    {"forks": 1000, "count": 1000000}` answers the same sum at 0, 1, 4 and
    8 workers, an empty fork-join median ≤ 10 µs and p95 ≤ 25 µs at 4;
    `set_job_workers {"count": 0}` then `{"count": -1}` returns to 4;
    quitting logs `[Jobs] joined 4 workers` with no 15 s wait; Cities and
    Sands rebuild against ABI 100 and open; a development export's player
    answers `get_state.jobs`; the Windows half compiles at the next
    `dev.py build` (owed, flagged in "Not exercised").
  - **E23b The renderer's whole-chunk bakes** — only if the game's G20g
    measurement shows the driving frames' CPU still over the GPU's frame
    after `WantedSandChunksPerFrame` 4 → 2. `SceneRenderer::
    UploadHeightfieldDetail` (`SceneRenderer.cpp:4682-4740`: rows into
    `heightfieldDetailStaging`, sized before the fork; `glBindTexture` and
    `glTexSubImage3D` after the fence) and `UploadGroundLayerMarks` through
    a row-range form of `PairGroundLayerMarks` (`GroundLayerMarkPairs.h`),
    both `ParallelFor(height, 16, bake)`. The game's `WriteSand` runs before
    `SceneGame::Render` on the same thread, so neither the heightfield nor
    the layer is written while a job reads it. Files: `SceneRenderer.{h,cpp}`,
    `GroundLayerMarkPairs.{h,cpp}`, `version.txt`, this plan. Acceptance: in
    a development export, `measure_render` over 5 s while `game_drive`
    crosses new chunks, `cpuMs.max` at 4 workers ≥ 1.5 ms below its value
    at 0 in the same session, `cpuMs.median` within 0.1 ms; the same held
    frame (pause, step_frames) screenshotted at 0 and 4 workers differs in
    0 pixels (`pixels-debug.py diff`); frame median unchanged (GPU-bound);
    Cities compiles and its editor frame is unchanged.
- **Risks:** the need is not yet measured (the frame is GPU-bound; the
  pool's whole-step gain on the flow is ×1.0-1.8 under load), which is why
  the game's gate comes first; E-core placement is invisible idle and
  verified only under the GPU-bound frame by `get_state.jobs`' fork times;
  the game must not grow a pool of its own (its autosave thread stays a
  single thread); the ABI bump refuses every built module until rebuilt
  (Cmd+B); the Windows half is unverified until `dev.py build` runs; a
  throw on a worker is `std::terminate` and a nested call deadlocks the
  fence (asserted in Debug, written in the header); a future game writing
  the heightfield from `Update`'s end would race E23b's job (the fence
  inside `Render` is what keeps today's order true).
- **Not now:** instance culling (`CullInstanceBatches`) — with the belts'
  2,002 crates and 640 belts gone it is ~700 copies, under a fork's worth;
  a library (enkiTS is the one to take if dependency graphs are ever
  wanted; ~300 lines of our own suffice for a parallel-for with a fence).

**E24 — A player's frames untimed unless measuring (next; small, no ABI
change).** Out of E21's "Not done" and E22's "Seen, not fixed".
- **Today:** `kSparseTimedFrames` = 32 (`RenderTiming.cpp:28, :331`) times
  one frame in 32 on the GPU in every application, the editor and a
  player alike; ending that query makes Apple's GL hand the GPU the frame
  so far and wait, about 2 ms of that frame (E19c). An untimed
  `measure_render` window issues no query at all (`:330-331`:
  `measuringThisFrame ? measurement.timesGpu : drawsBegun % 32 == 0`), so
  E22's p95 numbers never contained it, and the one frame in twenty at
  25 ms seen there was not its. The gain is a player's ordinary frames:
  3 % of them carry a 2 ms stall today.
- **Design:** `RenderTiming::TimeIdleFrames(bool)`; `PlayerMain` turns it
  off at boot, the editor keeps it on for `get_state`'s `game.render`;
  `measure_render {"gpu": true}` still times every frame of its window.
  A player's `game.render` says `gpu` null and why.
- **Files:** `Contexts/Game/RenderTiming.{h,cpp}`, `Player/PlayerMain.cpp`,
  `Contexts/Game/GameHostCommands.cpp`, engine `CLAUDE.md` ("the GPU's of
  one frame in 32" → the editor's; a player's when measuring), this plan
  (E19c's paragraph amended), `version.txt`.
- **Acceptance:** in a development export at the game's P3' scene, over
  60 s of ordinary frames read from `get_state.game.render` (its frame
  intervals' `max` and a count over 20 ms, added if missing), before and
  after: the share of frames over 20 ms falls from about 3 % to under
  0.5 % and the `max` by ≥ 1.5 ms; an untimed `measure_render` window's
  median within 0.2 ms of before (unchanged, as expected); the editor's
  `game.render` still answers GPU numbers; `measure_render {"gpu": true}`
  in the player still answers them. If the ordinary frames do not move,
  the change is kept (it costs nothing) and the plan says so.

**E25 — A detail chunk's bounds from the rectangles it changed in (gated,
not taken).** Out of the game's G18b-1: the renderer measures a changed
detail chunk whole each frame it changes (`std::minmax_element` over
102,400 heights, `SceneRenderer.cpp` `UpdateHeightfieldDetail`), which the
blend now pays every frame instead of once a tick. Taken only if
`measure_render`'s `cpuMs` rises by more than 0.3 ms with one or two chunks
blending; G18b-1's numbers (the frame's p95 within four rounds' noise) say
not yet. No header, no ABI.

**E26 — A loop's volume glides over 10 ms (landed 2026-11-04, build 986;
no ABI change).** Out of the game's G18b-3, at the user's word ("Motor
E26"): a loop's volume is set again and again while it plays (the brush,
the motors, the slide, the robots' 0.4/1.0), and miniaudio applies each
set as a flat step at a 10 ms block's edge, a click an ear can catch.
`AudioService::StartVoice` now makes every sound as
`ma_sound_init_from_data_source` did, through `ma_sound_init_ex`, and gives
a LOOP `volumeSmoothTimeInPCMFrames` of a hundredth of the engine's rate,
so each set goes through miniaudio's gainer and glides over 10 ms; its
first volume is applied at once (`ma_gainer_reset_smoothing_time`), so a
loop started at 0 is silent from its first frame. A one-shot keeps no
smoothing, so its first frame is at its volume. Verified in the editor
(build 986, master 0.15): the game's five loops started at 0, the output's
RMS 0 over the run's first 0.3 s.

**E27 — A camera's look and the light's colours (landed on branch `look`
2026-11-04, build 991; module ABI 100).** Out of the game's G21a, at the
user's words ("çöl, kum görsel olarak yeterince tatlı durmuyor...", then
"Güzel, A+B ile, yeni bir worktree'de başlayalım"; the game's D113-D114).
The raster sand read flat for three of the engine's reasons, found in the
code: AgX's base curve, which leaves a pale sand grey-beige; a fill the
same from every side (`u_ambient`, the sky's irradiance over pi), so a
face in the shade is the sky's blue times the sand's orange, a grey-brown
of the lit sand's own hue; and nothing to colour the sun's light where it
ends. Two parts, each a scene field that is off unless named:
- **A, the camera's look:** `"camera": {"look": {"contrast", "saturation",
  "shadows", "shadowsAmount", "highlights", "highlightsAmount"}}`, a grade
  on the sRGB-encoded picture, the last thing every program that writes
  the scene's colour does (`ToneCurveGlsl`'s `WithLook`: the object
  program, the physical sky's, the tracer's composite): contrast an
  S-curve about the middle (0, a half and 1 kept), saturation about the
  luminance, and the dark and the bright tinted by how dark and how bright
  they are, each tint its colour over its own luminance (`CameraLook.h`).
  The tracer's background is taken back through it first
  (`CameraLooks::Undo`, exact: a round trip over 100,000 colours that do
  not clip comes back to within float rounding).
- **B, the light's colours** (raster; a traced frame carries its own
  bounce): `"bounceColor"`, the ground's colour, makes the fill a sky above
  and a sunlit ground below (`mix(u_bounce, u_ambient, 0.5 + 0.5 n.y)`, the
  ground's light its colour times the fill and the sun at its height),
  and a metal reflects the one it faces; `"shadeColor"`/`"shadeAmount"`
  tint the fill's share of a surface's light by that colour over its
  luminance (a multiply, so a red wall's shade stays red: a turn to the
  colour at the light's own luminance was tried first and greyed red walls
  to lavender); `"sunEdgeColor"`/`"sunEdgeWidth"` tint the sun's light over
  that much of its lit share (`diffuse * visibility`), at a face's turn
  from the sun and in a penumbra.
- **Editor:** `set_camera` takes `look`, `set_light_style` the three (both
  through `SetCameraFields`, as `set_sky` and `set_sun_time` are); the
  game's environment fields (`SceneGame::ReadEnvironment`) list them; the
  Architect's prompt names them (a new prompt starts new Architect
  sessions).
- **Verified** (build 991, the game's worktree on branch `look`): with no
  field named, the Game view (stopped, 10:00) and the Scene view of
  Desert Sweepers diff to 0 pixels against build 987 of master's code, the
  look moved onto the encoded picture included. Named, Desert Sweepers'
  golden hour (16:18, a dune face in shade): the lit sand from hue 35°,
  saturation 0.31, value 0.73 to 30°, 0.42, 0.84, and the shaded face from
  the lit sand's own hue (34°, 0.20, 0.44) to a cool 228° (0.20, 0.47).
  Cost in the editor's Game view (2528 × 1422, 4 rounds alternated, held
  run): A 0.24 ms of GPU (mean 14.06-14.12 against 13.78-13.88 off), B
  within the rounds' noise; about 0.14 ms at 1080p. Its cost is mostly the
  object program's: two vector powers per pixel in a large shader (four
  before the look was moved onto the encoded picture: 0.31 ms).
- **Not exercised:** a traced frame with a look (its composite and the
  background's undoing are built but not shot), a comparison with Windows
  (the shaders are shared GLSL; nothing platform's own changed). Windows
  drew Sands' look 2026-11-04 (windows-recheck.md step 5.3, an RTX 5080),
  not yet compared with a Mac screenshot of the same spot.

**E28 — A stylised light: cel bands, fill strength and a rim (landed on
branch `look` 2026-11-04, build 995; module ABI 101).** Out of the game's
G21b, at the user's words on E27's picture ("güzel, ama yeterince iyi
değil. hala çok gerçekçi duruyor, daha oyuncaksı, tatlı durması lazım"),
then "v5" of three toy looks shot with it (the game's D115). A grade and
coloured light still drew the desert as a photograph does, because its
light falls off as a real one: a smooth turn from lit to shade, and
shadows as dark as the sky's light leaves them. Three scene fields, raster
(a traced frame has its own light), each off unless named:
- **`"cel": {"edge", "width", "amount"}`:** the sun's lit share
  (`diffuse * visibility`, so a shadow is stepped as a turn is) through a
  smoothstep `width` wide at `edge`, mixed in by `amount`: a toon's bands.
  The lit band is held at the light level ground gets (times
  `max(sunDirection.y, 0)`), which is what the camera meters; a first try
  that lit the band at the full sun lit every face as if it faced the sun
  and washed the picture out.
- **`"fillStrength"`:** the fill and its bounce times it, on the CPU
  (`u_ambient`, `u_bounce`): lighter, softer shadows, a toy's under a
  bright room's light. 1, the default, multiplies by exactly 1.
- **`"rim": {"color", "strength", "power"}`:** a face's own colour lit by
  `(1 - N·V)^power`, the colour times `strength` times the luminance of
  the light on level ground, so it follows the day and the night.
- **Editor:** `set_light_style` takes `cel`, `celEdge`, `celWidth`,
  `celAmount`, `fillStrength`, `rim`, `rimColor`, `rimStrength` and
  `rimPower`; the game's environment fields list them; a `"cel"` or
  `"rim"` that is not an object is said as the scene's problem; the
  Architect's prompt names them for a cute, toy-like or cartoon look.
- **Verified** (build 994, the game's worktree on branch `look`): with no
  field named (master's scene.json of the game), the Game view (stopped,
  10:00) and the Scene view of Desert Sweepers diff to 0 pixels against
  build 987 of master's code. The game's V5 (cel 0.1/0.15/0.7, fill 1.8,
  rim #FFE0C0 0.3 at power 5, with E27's grade and colours) read from its
  scene draws its 10:00, 08:00 and 16:18 frames as the prototype's live
  commands did: the sand and the sky unchanged, the pixels that differ the
  held brush's sway, the panel's border and a few dozen at the buildings. Cost in the editor's Game view
  (2528 × 1422, the golden-hour dune, 4 rounds alternated, held run):
  0.13 ms of GPU (mean 14.21-14.36 against 14.16-14.20 off), about 0.07 ms
  at 1080p.
- **Not exercised:** a comparison with Windows (shared GLSL, as E27).
  Windows drew Sands' cel bands and rim 2026-11-04 (windows-recheck.md
  step 5.3), not yet compared with the Mac's.

**E29 — A scene's ambient occlusion (landed on branch `look` 2026-11-04,
build 1014; module ABI 102).** Out of the game's G21d, at the user's "olur
ekleyelim" to soft shadows under things, the last of G21c's toy look that a
texture could not give: with the fill at 1.8 times, a robot, a vehicle or a
Bin stood on the sand without darkening it, and read as pasted on. One
scene field, raster (a traced frame has its own occlusion), none unless
named: `"ambientOcclusion": {"radius", "strength", "distance"}`, defaults
1 m, 0.6 and 120 m.
- **What it draws** (`AmbientOcclusion.h`): screen-space ambient
  obscurance (McGuire, Mara and Luebke 2012, its smoother falloff) between
  the opaque pass and the see-through one. The target's 4x depth is
  blitted into a texture of one sample a pixel (as the frame
  interpolation's is); a half-size pass takes each texel's nearest depth
  in metres; eight taps on a spiral of two turns, turned a texel by
  interleaved gradient noise, within the radius on the screen (cut at a
  tenth of the height near the camera), find what stands over each
  texel's surface, its normal from the nearer neighbour on each axis; a
  9-tap blur across and up weighs each tap by depth (15 %); the last pass
  lays it back on at full size from the four nearest half-size texels by
  depth (10 %), as a multiply of the encoded colour by `mix(1, occlusion,
  strength)`, alpha kept, faded to nothing over the second half of
  `distance`. A pixel behind an edge, whose half-size texels took the
  nearer side's depth, is left alone (it was given the front's occlusion
  at first, a dark rim on the far side of every silhouette). Sprites,
  text and what is seen through are drawn after, over it, and the
  editor's overlay after them.
- **What it costs, and why it is drawn in tiles:** Apple's GPUs keep the
  target a tile at a time and load and store every tile a draw covers, 4
  samples a pixel: a full-screen pass that discarded every pixel cost 0.75
  ms of the editor's 2528 × 1422 frame. So the last pass draws, instanced,
  only the 16-pixel tiles whose least occlusion (one 4.10 gather pass,
  the tile and a ring) darkens something, into the target's colour alone
  (its depth not loaded). Depth mipmaps (SAO's) for the far taps were
  tried and saved nothing; 8 taps cost 0.1 ms less than 12 and look the
  same after the blur. Measured in the editor's Game view (2528 × 1422,
  Desert Sweepers at 10:00, 3 rounds alternated, held run): 0.88 ms
  looking down at the sand by the robots, 0.81 ms at the robots, 0.13 ms
  at the ride-on sweeper on the garage's pad, so about 0.05-0.5 ms at
  1080p; the depth blit is 0.17-0.19 ms of it, the occlusion 0.4, the blur
  0.1, the tiles 0.1 and the multiply 0.1.
- **Editor:** `set_ambient_occlusion {"enabled", "radius", "strength",
  "distance"}` (one undo step, saved; a run's world only during a run);
  the game's environment fields list them; set_raster_debug's
  `ambientOcclusion` leaves it out to price it and `ambientOcclusionOnly`
  draws the occlusion alone; an `"ambientOcclusion"` that is not an object
  is the scene's problem; the Architect's prompt names it for things that
  should sit on the ground.
- **Verified** (build 1014): see the game's G21d for the pictures. The
  stopped Game view is the same frame to frame (0 pixels), the occlusion
  changes 55,763 of its pixels, and off again it is 0 pixels from before
  it was on: nothing it does is left behind. Open sand, dunes and ripples
  draw unoccluded (255 in `ambientOcclusionOnly`).
- **Not exercised:** a comparison with Windows (GLSL 3.30 and one 4.10
  pass, which Windows' GL 4.6 drivers take). Windows drew the occlusion
  under Sands' buildings 2026-11-04 (windows-recheck.md step 5.3, NVIDIA's
  GL 3.3 context), not yet compared with the Mac's.

**E30 — The shadows' own sun and the sky in what is painted (landed
2026-11-06 on master, on Windows; module ABI 103).** Out of the game's
G21h, the first two of D133's engine part, at the user's "Güneş diski +
yansıma": its concept art's light (G21g) wanted shadows soft away from
what casts them, which a 2.5° sun gave and drew in the sky as a white disk
80 pixels across, and painted surfaces that take the sky as a rendered
picture's do, which raster gave only metals. Two scene fields, raster (a
traced frame has its own sun and reflections), each none unless named:
- **`"shadowAngularDiameter"`** (degrees, 0.01 to 20): the disk the raster
  shadows are cast from (`SunShadowMap::SetSunCone`), under any sky; the
  sun is drawn and traced by `sunAngularDiameter` as before. Unnamed, a
  physical sky's shadows are its sun's disk's and every other's a
  point's, the same code path as before.
- **`"skyReflection"`** (0 to 4): what is not a metal takes
  `min(skyReflection × F, 1)` of the fill in place of as much of its
  diffuse light (`FillReflectance`, `ReflectedFill` in the object
  program), F Schlick's from 4 % with its rise held to max(1 − roughness,
  4 %) (Lagarde) and faded out toward a roughness of 1 as the sun's
  highlight is, so sand, clay and fabric take none of it; the fill is
  `u_ambient` from above and, with a `bounceColor`, `u_bounce` from below,
  by the reflection's height drawn toward the face's own up by roughness²,
  their horizon a smoothstep 0.02 + roughness² wide. 1 is a dielectric's
  own share, which satin paint (roughness 0.46, the Field Vacuum's) shows
  only at its silhouette; up to 4 a lacquer's or a rendered picture's.
- **Editor:** `set_light_style` takes `shadowAngularDiameter` (which names
  it), `shadowDisk` (false gives the shadows back to the sun's) and
  `skyReflection`; the game's environment fields list them (`shadowDisk`,
  `shadowAngularDiameter`, `skyReflection`); a `"shadowAngularDiameter"`
  that is not a number is the scene's problem; the Architect's prompt names
  both for a look like a rendered or concept picture.
- **Verified** (build 1024, the main checkout's editor on Windows, Desert
  Sweepers at 10:00 on the test ground, the run held, saving off): with
  `skyReflection` 0 and `shadowAngularDiameter` 2.5, the garage view is
  build 1023's with `sunAngularDiameter` 2.5 to within 2 and 5 pixels
  (largest difference 15 and 29) outside the held toothbrush's sway; at
  16:00 the sun in the sky is 76 white pixels where it was 959. With
  `skyReflection` from 0 to 1, 2 and 3 (build 1025), a grey sphere of
  roughness 0.1 at its foot (130, 67, 74), (136, 71, 73), (142, 75, 72),
  (147, 78, 71), the sand's light, and at its centre bluer, (104, 85, 149)
  to (104, 95, 158); the sand and the clay 2 levels at most. See the
  game's G21h for the scene's.
- **Not exercised:** the Mac (shared GLSL, the traced path untouched).

**E31 — AgX's brightness in the light's own colour (landed 2026-11-06 on
master, on Windows; module ABI 104).** Out of the game's G21i, at the
user's "Kumun doygunluğu": under AgX the concept art's sunlit sand came
out (232, 182, 128), hue 31 and saturation 0.45, where the picture has
(254, 173, 100), 28 and 0.61. AgX takes a bright colour toward white and
a warm one toward yellow (its inset basis and per-channel sigmoid), and
no grade after it gives that back: the look's saturation and one inside
AgX's own space (Blender's Punchy look's kind, tried off the engine's
formulas in Python first) both reached 0.51 at most and kept the hue at
31, and the engine's roll-off, which keeps the sand's colour, made the
shadows and the sky darker and the reds neon (saturation 0.76). One
camera field, raster, none unless named:
- **`"camera": {"keepColor"}`** (0 to 1, with `"toneMapping": "agx"`):
  `ToneCurveGlsl`'s `KeepColor` mixes AgX's result toward the radiance's
  own colour scaled to AgX's luminance (Rec. 709), taken toward that
  grey only as far as its brightest channel needs to stay at 1, so a
  bright red still goes toward white by the least it must. The object and
  sky programs take it (`u_keepColor`); the tracer's composite keeps
  AgX's own (its background undo inverts AgX alone).
- **Editor:** `set_camera` takes `keepColor`; the game's environment
  fields list it; the Architect's prompt names it for a stylised or
  concept-art look.
- **Verified** (build 1026, the main checkout's editor on Windows, Desert
  Sweepers held at 10:00 on its test ground, saving off): with
  `keepColor` 0 the frame is G21h's (the sand (232, 182, 129)); with 1 and
  the look's saturation 1.2 the sunlit sand is (255, 168, 96), hue 27,
  saturation 0.62 (the concept's (254, 173, 100), 28, 0.61), the sky's
  top (100, 148, 218) (the concept's (102, 155, 220)), the shade on the
  sand (121, 95, 97) as it was, and a red toothbrush 0.73 where AgX
  alone gave 0.64 and the roll-off 0.76. See the game's G21i for its
  hours.
- **Not exercised:** the Mac (shared GLSL).

**E32 — The occlusion takes the fill's light, not the sun's (landed
2026-11-06 on master, on Windows; no module ABI change).** Out of the
game's G21j (its D141), at the user's "AO yalnız gölgeye": E29
multiplied the whole opaque picture, so sunlit sand beside a vehicle or
along a cut kept a dark halo the concept art does not have, where its
occlusion shuts out only the sky's light. With the sand made a bright
orange (E31) the halo showed more.
- **The fill's share in the target's alpha:** while a scene's occlusion is
  on (and `set_raster_debug`'s `ambientOcclusion`), the object program
  draws the opaque pass unblended and writes, for alpha, the share of the
  pixel's light the fill gave it, `lum(fill) / lum(light)`, times what is
  left of what it shows once its glow is taken out (`u_alphaIsFillShare`);
  the see-through pass writes its coverage as before. Nothing reads the
  target's alpha in between: no blend reads the destination's, the window
  is opaque and captures read RGB.
- **The occlusion takes that share:** `AmbientOcclusion::Apply` blits the
  target's colour into a texture of one sample a pixel beside its depth's,
  and the last pass multiplies by `mix(1, occlusion, strength × share)`;
  then, whether it drew or not, a clear masked to the alpha sets the
  target's alpha back to 1 (`ResetAlpha`), so the window and a recording
  see an opaque picture as before. The renderer is held by a pointer in
  `SceneGame`, so the game modules' ABI is unchanged.
- **Verified** (build 1027, the main checkout's editor on Windows, Desert
  Sweepers held at 10:00 on its test ground, saving off), against
  `set_raster_debug`'s `ambientOcclusion` off and build 1026's frame: on
  the sunlit sand along the test ground's cut, where the occlusion is
  0.93, 0.88 and 0.81, the level from 184 with none to 175, 168 and 157
  with E29's and 183, 182 and 179 with E32's; in the Field Vacuum's
  nozzle's shadow, where it is 0.70, 97 to 75 with either. Its whole cost
  in the editor's 1262 × 710 Game view (an RTX 5080, two rounds): 0.06 to
  0.09 ms of GPU.
- **Not exercised:** the Mac, where the colour blit and the masked clear
  touch every tile of the target (E29's measure of what that costs there).

**E33 — A stylised horizon for the physical sky (landed 2026-11-06 on
master, on Windows; module ABI 105).** Out of the game's G21k (its D142),
at the user's "Gök": the concept art's sky pales toward the horizon, its
saturation from 0.54 at the top to 0.25 at the horizon at nearly the same
brightness, where the atmosphere's clear air kept 0.36 to 0.42 there; its
`haze` greys and darkens the whole sky (8 gave (132, 169, 210)) rather
than paling the horizon, and `groundAlbedo` only brightens it. One field
inside the physical sky, raster (a traced frame's escaped rays keep the
atmosphere's own), none unless named:
- **`"sky": {"horizon": {"color", "amount", "degrees"}}`:** the sky
  program takes the sky-view's radiance toward the colour over its own
  luminance, times the radiance's luminance, by `amount` (0 to 1) times
  `1 - smoothstep(0, sin(degrees), direction.y)`: all of it at and below
  the horizon, none `degrees` (0.5 to 90) above, before the sun's disk.
  Defaults #AABEE2, 1 and 30.
- **Editor:** `set_sky` takes `horizon`, `horizonColor`, `horizonAmount`
  and `horizonDegrees` (any of the last three names it) and answers the
  horizon; the game's environment fields list them (`skyHorizon`,
  `skyHorizonColor`, `skyHorizonAmount`, `skyHorizonDegrees`); a
  `"horizon"` that is not an object is the scene's problem; the
  Architect's prompt names it for a stylised, rendered picture's sky.
- **Verified:** see the game's G21k (build 1028). With none named the
  sky is the frame before to the unit (16:00 and 16:30 there).
- **Not exercised:** the Mac (shared GLSL).

**E34 — The ground layer's own light (landed 2026-11-06 on master, on
Windows; module ABI 106).** Out of the game's G21n (its D147), the sand's
material, at the user's "c" (G21's C: a contrasted diffuse, a sheen,
glitter, after Journey's sand). Measured first: the game's level sand is
the concept's (saturation 0.61 to 0.63 for 0.59 to 0.64), but a dune's
face turned to the sun, lit 1.8 times as level ground, goes pale ((255,
192, 151), saturation 0.40, where the concept's stay at 0.55), since the
camera puts sunlit level sand near the top of the range. So the slope's
term goes both ways. Three groups of fields on `GroundLayerSpec`, raster,
each none at its default:
- **`slopeLight`** (0 to 8): the sun's share of the layer is
  `N.y L.y + slopeLight (N.xz . L.xz)` of the ground's shape (its normal
  before its ripples and marks), clamped, with what the ripples and marks
  turn added whole (`GroundLayerSunShare`): level ground as lit as before,
  below 1 softer faces, above 1 Journey's sharper ones. Counting the
  ripples in it too took them away at 0.35 (they are lit by their slope
  alone), so they are left out of it.
- **`sheen`, `sheenRoughness`:** a second highlight off the layer
  (`GroundLayerSheen`): SunHighlight's Blinn-Phong at the sheen's
  roughness, times Schlick's Fresnel on the half vector rising from 4 %
  to all of it at a glancing angle, times the sun's light on the face;
  the ripples break it into a column of lit crests toward the sun, as on
  water.
- **`glitter`, `glitterMetres`, `glitterSpreadDegrees` (up to 80),
  `glitterShare`:** a grain a cell, at its own place in it, its facet
  turned from the normal evenly over the spread's cone (by hashes of the
  cell, `GroundLayerHash`), glinting softly as it comes within the angle
  that holds `glitterShare` of the cone's solid angle (1 - cos) of the
  sun's half vector; a spot a fifth of a cell across, never under about
  a pixel (wider and dimmer by as much), faded out as a cell comes under
  a pixel; times the sun's light on a face turned to it, on the cover
  only (not the sides), none in a shadow.
- **The shader's literals:** the ground layer's and the after-tone-map
  pieces went past MSVC's 16 KB a literal (C2026); each is two adjacent
  literals now.
- **Verified** in the main checkout's editor on Windows (build 1030),
  Sands at the scene's 10:00, held, saving off: with every field at its
  default the sand is the frame before to within one unit; the game's
  numbers (G21n) take the sunward face to saturation 0.53 to 0.54 and
  leave the ripples' step 5.4 for 6.3; the glints about 1.5 in 10,000
  pixels looking down, and under the moon. The frames' GPU time with the
  fields on and off was the same (252 ms either way), but the window drew
  4 frames a second (its screen likely locked), so its cost is not known.
- **Cost** (measured with E36, the screen unlocked, an RTX 5080 drawing
  the editor's Game view at 1262 x 710 in 3.8 to 3.9 ms of GPU): with the
  fields on and off the medians differ by 0.02 to 0.12 ms either way,
  looking ahead and looking down toward the sun, within the noise.
- **Not exercised:** the Mac (shared GLSL).

**E35 — A haze over distance and a layer of clouds (landed 2026-11-06
on master, on Windows; module ABI 107).** Out of the game's G21o (its
D149), G21's F, at the user's "F". Measured first: the far sand was not
grey (saturation 0.56 at the horizon), but every dune at every distance
was the same orange, its red past white, so the ridges behind one
another merged into one, and the line between the sand and the sky was
hard. Two fields of `EnvironmentSpec`, raster, each none unless named
(a scene naming neither is drawn as before: build 1032's sky and sand
are build 1030's to the pixel):
- **`"haze": {"color", "amount", "start", "distance", "degrees"}`**
  (`set_haze`): what the Game view sees past `start` metres is taken
  toward the light a level surface of `color` gives back under the
  scene's sun and fill (`HazeAndClouds::hazeRadiance`, on the CPU a
  frame), `amount` of the way at most, 63 % of that `distance` past the
  start, after the air's own aerial perspective; a physical sky the whole
  amount at the horizon and below, none `degrees` above. Lit as the
  ground is, it follows the sun's colour at dusk and the moon by night
  by itself. The occlusion (E32) darkens only the share the haze leaves.
- **`"clouds": {"cover", "height", "size", "softness", "shadow",
  "offset"}`** (`set_clouds`): one layer at `height` over y = 0, a
  pattern of the engine's (`MakeCloudPatternTexels`: five octaves of
  gradient noise on lattices that wrap, 512 texels a side, R8 with mips,
  made once the first time a scene asks, 144 ms in the Debug editor)
  repeating every `size` metres, its values replaced by their rank so
  `cover` is the share of the sky that is cloud, its edges `softness`
  of the values wide; one GLSL piece both programs read (`kCloudGlsl`),
  so a shadow lies under its cloud. The sky draws them where the view
  meets the layer, lit as a white surface (0.8 of the sun and the fill)
  on the side the sun reaches and in their own shade (0.25 of the sun)
  where more cloud lies 3 % of the size toward the sun, over the sun's
  disk, thinned out from 17 degrees above the horizon to 3 (from 7 to 1
  they smeared into rows of streaks); the object program takes `shadow`
  of the sun's light where the sun's ray from a point meets a cloud,
  held down as the sun sinks below 8 degrees (`sin` 0.15 to 0.02), and
  in either view. `offset` moves the pattern: a game's wind
  (`SandsGame::MoveClouds`), kept within one repeat on the CPU.
- **Units:** the object program's sixteenth texture unit was free (5,
  the sky table's, which it does not read), so the pattern is there, and
  on 6 in the sky program, unbound after the sky; bound again before the
  see-through pass, since the occlusion's pass uses 5.
- **The Architect's prompt** names both (split in two literals: it grew
  to 16,355 bytes in one); `set_raster_debug` takes `haze` and
  `clouds`.
- **Verified** in the main checkout's editor on Windows (build 1032),
  Sands held at 10:00, saving off: without either the sky and sand to
  the pixel as before (the HUD's clock and map aside); with the game's
  numbers (G21o) the farthest ridges at saturation 0.41 to 0.48 for 0.56
  before and the horizon a warm pale band; a cloud's shadow takes the
  sand from (255, 166, 98) to (214, 136, 99) at 0.7; the pattern moves
  24 and 18 m in 300 frames at the game's 4.8 and 3.6 m/s. The GPU's
  time was 253 ms a frame with them and without, the window drawing 4
  frames a second (its screen likely locked), so their cost is not
  known: a texture read a pixel on what is drawn, two in the sky.
- **Cost** (measured with E36, the screen unlocked, an RTX 5080 drawing
  the editor's Game view at 1262 x 710 in 3.9 ms of GPU): with both on
  and off (`set_raster_debug`) the medians differ by 0.01 to 0.02 ms,
  within the noise.
- **Not exercised:** the Mac (shared GLSL); a traced frame (raster only:
  its picture has neither).

**E36 — The ground layer's detail at every distance (landed 2026-11-06
on master, on Windows; module ABI 108).** Out of the game's G21p (its
D150), G21's D, at the user's "D: sand detail". Built in a worktree of
the engine (branch `sand-detail`), since a build of the main checkout
closes every editor of it and the user had one open. Measured first, on
G25's dunes at 10:00: the sunlit sand in the middle distance one colour,
its brightness varying 2 to 3 levels across a band of rows and 0.5 from
a pixel to the next; and its red at 255 in 99 to 100 % of it, so detail
can show only by darkening (the camera's exposure does not move that:
it is E31's colour kept at AgX's brightness, at the screen's edge, red
at 255 down to 0.9 stops under). The concept art's sand is as even
(spread 1.5 to 3.6, detail 0.6 to 0.9), but its ripples show far up a
dune. Fields of `GroundLayerSpec`, raster, each none at its default:
- **`largeRippleHeightMetres`, `largeRippleMetres`:** a second set of
  ripples across the same wind, by the same function as E16's
  (`GroundLayerRipplesOf`, its noise moved by a seed so it wanders its
  own way) and the same rule, none where a crest is under four pixels
  from the next, so larger they are seen as much farther.
- **`smoothSlopeDegrees`:** both sets fade out over five degrees where
  the ground's shape (its normal before the ripples) is steeper, as a
  slip face is smooth; the cosines handed over, -3 and -2 for none.
- **`patchColor`, `patchAmount`, `patchMetres`; `streakAmount`,
  `streakMetres`; `floorColor`, `floorAmount`, `floorMetres`:** the
  layer's colour (`GroundLayerColorAt`) taken toward a colour in soft
  patches (two octaves of value noise), darker or lighter in streaks
  along the wind ten times as long as wide (faded out under two pixels
  across), and toward a colour where the ground is lower than
  `floorMetres` above y = 0, over its last fifth.
- **Verified** in the worktree's editor on Windows (build 1034), Sands
  held at 10:00, clouds off for the comparison, saving off: with the
  game's numbers (G21p) the middle distance's spread across a band 3.3
  to 3.5 for 2.1 and its detail 0.6 for 0.5, the large ripples seen up a
  dune's face to its crest, and none on the giant's slip face (smoothed
  off, its faint lines showed); the floor between dunes, at about a
  metre, duller (saturation 0.44 for 0.50 in a cloud's shade); a fresh
  run draws the tuned frames to the pixel; at 16:30 and 22:00 the
  ripples hold, without noise. Each field at none adds nothing and
  multiplies by 1, so the sand is as before (not compared against build
  1032 to the pixel: the game's code needs ABI 108). **Cost:** the
  screen unlocked, an RTX 5080 drawing 1262 x 710 in 3.9 ms of GPU, the
  medians with it on and off differ by under 0.06 ms, within the noise.
- **Not exercised:** the Mac (shared GLSL).

**E37 — Soft particles: a puff batch (landed 2026-11-07 on master, on
Windows; module ABI 109; its puffs drawn since by a ParticleSystem's
"puff" mode, and `SetPuffBatch` and `PuffBatch.h` gone, scene-objects.md
M4 and M5).** Out of the game's G21q (its D151), G21's G,
at the user's "G: dust and wind": dust behind the vehicles and sand
blown off the crests are soft and seen through, which an instance batch
(E4, opaque) cannot draw. Built in the engine's worktree, as E36 was.
- **`SceneService::SetPuffBatch`/`ClearPuffBatch`/`PuffBatches`,
  `PuffBatch.h`:** a batch by a name of its own, as an instance batch
  is (not listed, picked or saved; ApplyScene leaves it be), its spec
  `softMetres`, `sunGlow` and `drawDistance`, its puffs a position, a
  radius, a colour and an opacity the game writes in place each frame.
- **Drawn** (`SceneRendererPuffs.cpp`) after the see-through pass, in
  either view, raster only: every batch's puffs gathered, those behind
  the camera or past their draw distance left out, sorted farthest
  first and drawn in one instanced call, a quad facing the camera each,
  blended over, without a depth test. Each is round and soft
  (`(1 - r^2)^2`), faded against a copy of the frame's depth (blitted
  from the target into a texture of its format, one sample a pixel)
  over its batch's `softMetres` and where the camera is within half its
  radius; lit by 0.6 of the sun on a face turned to it, brighter seen
  toward the sun by `sunGlow` (the fourth power of the angle's cosine),
  and the fill; the sun's shadow and a cloud's (E35, `CloudGlsl()`, now
  the three programs' one piece) looked up once a puff, at its centre,
  in the vertex stage, since puffs overlap many times over; then the
  air, the haze, the exposure, the curve and the look, as an object.
- **Verified** in the worktree's editor on Windows (builds 1035 and
  1036), Sands held, saving off: the Field Vacuum's dust a soft trail
  that fades where it meets the sand, without a line; in a cloud's
  shadow the dust shaded as the sand under it is (in 1035, without the
  cloud's shadow, it glowed over the shaded sand); the blown sand a
  thin veil off a crest against the sky. With no puff, nothing is drawn
  and nothing is copied, so a game without one draws as before.
  **Cost:** about 1,000 puffs (115 of dust, 860 to 900 blown) move the
  GPU's median by -0.05 to +0.19 ms against 3.7 to 3.9 ms, on an RTX
  5080 at 1262 x 710.
- **Not exercised:** the Mac (shared GLSL).

**E38 — A pass over the finished Game view: bloom and the heat's
shimmer (landed 2026-11-07 on master, on Windows; module ABI 110).** Out
of the game's G21r (its D152), G21's H and G's last part, at the user's
"Shimmer and bloom", built in the engine's worktree. The camera's
`"bloom"` was a traced frame's alone; a raster frame tone-maps each
pixel as it is drawn and keeps no HDR picture to spread.
- **`SceneRendererPost.cpp`**, after the puffs, in the Game view,
  raster only, and only when the scene asks: the target's colour
  blitted into a texture of its own format, one sample a pixel; the
  bloom's levels at half to a sixteenth of the size (RGBA16F), the first
  a box of four taps keeping what the screen shows past a luminance of
  0.82 (all of it at 1), each next a box from the one above, then each
  spread onto the one above by a tent of nine taps, added; one last
  pass writing the picture back over the target, every sample of a
  pixel alike, read off its place where the heat shimmers and the bloom
  added times the camera's `"bloom"`.
- **`"heatShimmer": {"amount", "start", "degrees", "phase"}`**
  (`set_heat_shimmer`): ground farther than `start` metres (all of it
  at twice that), wherever it stands in the picture, and the sky within
  `degrees` of the horizon read up to `amount` of the picture's height
  off their place, by two value noises in screen space finer up than
  across that climb with `phase` (seconds, a game's clock), read off
  the copy of the frame's depth the puffs make (E37). First weighted
  by the height over the horizon alone, it moved nothing among the
  dunes, whose near ridges stand ten degrees over it.
- `set_raster_debug` takes `bloom` and `heatShimmer`; the Architect's
  prompt says bloom for raster (0.2 to 0.5) and the shimmer.
- **Verified** in the worktree's editor on Windows (builds 1037, 1038),
  Sands held, saving off: at 16:30 toward the sun, bloom 0.4 a warm
  glow over the dune line and the clouds by the sun; at 10:00, 0.4
  leaves the sunlit sand to the level and softens only the brightest
  cloud tops (the sky's top rows 2 to 3 levels); at 22:00, 0.3 a soft
  halo round the office's lit windows. The shimmer at 0.004 from 150 m:
  the far ridges' line, 270 pixels of it, moves by up to 44 levels
  between two moments, the near ground not at all. Neither named, the
  pass is not drawn. **Cost:** both on and off move the GPU's median
  by -0.2 to +0.1 ms of 3.8 to 4.0, within the noise, on an RTX 5080
  at 1262 x 710.
- **Not exercised:** the Mac (shared GLSL; a full-screen pass over a
  multisampled target is what E29 found dear on Apple's tiles).

**E39 — The ground layer's shade light (2026-11-07, module ABI 111).**
Out of the game's G26 (its D153), at the user's "Add the light too":
the dunes' brinks are sharp now, and E34's soft slope (the game's 0.35)
lit a slip face turned from the sun nearly as a face turned to it, so
a brink did not read as the line between light and shade that a
photograph of a dune shows.
- **`GroundLayerSpec::shadeSlopeLight`**: how many times a face's turn
  from the sun counts, `slopeLight` then counting only its turn toward
  it (`GroundLayerSunShare`, the object shader); below 0, the default,
  as `slopeLight`, so a layer that names none draws to the bit as
  before. Level ground keeps its light either way, and the two halves
  meet where a face is turned neither way, so no seam is drawn.
- Validated with the slope light: 8 at most, below 0 for the slope
  light's own.
- **Verified** in the worktree's editor on Windows (build 1039), Sands
  held at 10:00 (the sun 29 degrees up) in Region 4, its slope light
  0.35: a slip face turned from the sun reads levels 112 to 124 with the
  shade light at 1 against 138 to 147 at -1 (19 % darker, a mauve where
  it was orange), and the sunlit dune beyond 187.6 and 184.7 in both, so
  only the faces turned from the sun change.
- **Not exercised:** the Mac (shared GLSL).

**E40 — A heightfield's brink lit as a line (2026-11-08, no ABI change).**
Out of the game's G29 (its D162), at the user's "kum sırtları keskin bir
hat gibi durmuyor": where a heightfield has no detail, its normal is read
from its samples half a sample either way, not a whole one
(`HeightfieldNormal`, `HeightfieldGlsl.cpp`). The ground between the
samples is bilinear, so a brink the samples turn within one is now lit as
turning there; a whole sample either way spread every turn over two, the
light and the shade meeting in a soft band. Each read is the samples' own
filter, so the normal stays whole between them.
- **`set_raster_debug`'s `heightfieldSharpNormals`** (on by default) puts
  the whole sample back, to compare; the uniform is
  `u_heightfieldSharpNormals`, set by `HeightfieldGlsl::Locations::Use`
  (its `isLitSharply`; the sun's depth program, which lights nothing,
  passes false).
- **Verified** in the worktree's editor on Windows (build 1062), Sands
  from above its giant at 13:00: the switch moves 3,795 pixels of the
  picture by up to 23 levels. The game's own change
  (G29, the brinks of its tall dunes made again) is what turns that
  dune's light within 10 pixels where it took 140.
- **Not exercised:** the Mac (shared GLSL).

**E41 — The game's UI as objects, BendGUI the editor's (2026-11-08,
module ABI 120).** This came out of the game's G28 (its D160, "C · Rozet"):
the next rank is a medal inside an arc for each part of its quota, and
BendGUI draws no arcs. An arc was first added to BendGUI (`DrawArc`,
module ABI 118). The user turned that way down before it was committed:
"A olsun, fakat BendGUI oyunda asla kullanılmasın, bir çözüm üretelim.
BendGUI sadece editor için kalmalı" (the game's D166). The work is planned
in `game-ui.md`:
- sprites that draw arcs, chosen corners, outlines and soft edges;
- text in a project's font, with an opacity and a measure;
- a UI layer drawn last in the Game view, in its own order;
- the game's screens on objects under its camera;
- an SDK, a runtime and a player without BendGUI.
- **Built and verified** as `game-ui.md`'s M1 to M5 (build 1066): the
  game's medal (its G28) and every screen of it (its G32) are objects,
  and neither the SDK, the runtime nor a player carries any of BendGUI.
  Not exercised on a Mac.
- **Then `game-ui.md`'s M6** (build 1068, module ABI 121): a
  TextRenderer's `letterSpacing` and `tabularFigures`, for the game's
  labels in capitals and its counts (its G28). On master at build 1074,
  module ABI 122.
- **Then its M7 and M8** (build 1076, module ABI 123): a TextRenderer's
  `softness` and a SpriteRenderer's `backdropBlur`, for the game's text
  shadows and its menus' blurred veils, the last of its Rozet boards (its
  G28). Built and verified on branch `rozet`.

**E42 — A sun's light changed without building the sky again
(2026-11-09, no ABI change).** Out of a playtest of the game ("Gündoğumu ve
günbatımında performans problemi", 18:07–18:47 and 05:10–05:54): by night
the game's sun is a moon that is up to three times brighter while it is low
(its `SandsDayNight.cpp`, `kMoonRisingBoost`), so its `sunIlluminance`
changed with every sky step for the first 15 degrees of the moon's climb
and the last 15 of its fall. `SceneRenderer::UpdateSky` took any new
parameters for new air and built every table on the main thread, about
0.5 s each in a Windows Debug editor.
- Every radiance in the tables is the sun's illuminance times what the air
  makes of one lux, and the disk is read off that light by its size. So a
  change of those two alone is the same air (`Atmosphere::IsSameAir`), and
  the tables are scaled to it (`SetSunLight`, `ScaleSunTables`), not built.
  A sun build asked for at one light and taken at another is scaled as it
  is taken (`AtmosphereBuilder::TakeFinished`), and a change of light no
  longer copies the air to the builder's thread.
- A sun more than `kSkyLightJumpDegrees` (1) from the one its tables were
  asked for is another sun, as the moon is when it takes the sky over: its
  tables are built at once, as before, so its sky does not wait a build.
- **Verified** in the worktree's editor on Windows (build 1079) against
  master's (1077), Sands played, its hour held and walked 0.004 h a step:
  dusk (17.9 to 19.0) built the sky 112 times before, about 62 s of
  builds, the frames' 95th percentile 579 ms; once after, at the moon's
  turn (564 ms), its 95th percentile 43 ms. Dawn (4.9 to 6.6): 192 times
  before, once after (501 ms), 95th percentiles 578 and 41 ms. Noon is
  unchanged (no build either way, 42 ms). The Game view at 18:35 and 05:36,
  walked to in those steps, has the same mean in both builds to the
  hundredth; what differs is the drifting clouds alone, the ground and
  buildings not a pixel.
- **Left:** the one build at the moon's turn.
- **Not exercised:** the Mac.

**E43 — The heat's mirage (2026-11-10, module ABI 126; built on branch
`mirage`, merged into master the same day at the user's "Yes, merge").**
Out of the game's G21s (its D181), at the user's "çölde uzağa
baktığımızda, yer yer, gerçekte olduğu gibi yerde yansıma görsek nasıl
olur?": an inferior mirage. Made beside E44 (branch `stylized-sky`), which
raised the module ABI from 124 to 125 as this branch did; merged after it,
this is 126. Over hot ground the air is
thinner the lower it lies, so a ray that meets the ground at less than a
critical angle is turned back up before it reaches it and leaves as
steeply as it came: far flat ground shows the sky over the horizon, and a
far ridge upside down under itself, as a lake would.
- **`"mirage": {"amount", "degrees", "start", "patchMetres", "phase"}`**
  (`set_mirage`, `EnvironmentSpec::hasMirage`): ground the view meets at
  less than `degrees` (2 by default; 0.05 to 5) shows what stands over it
  mirrored, `amount` (0 to 1) of the way at most, from `start` metres
  (150; all of it at twice that), in patches `patchMetres` across (300; 0
  for an even layer) where the layer is thicker (the critical angle times
  0.15 to 1 by two octaves of value noise over the world's X and Z, so
  they stay put as the view moves); `phase` (seconds) moves its shimmer,
  which a game sets by its clock. Raster, in the Game view, none unless
  named; a scene that names none draws as before, nothing being run.
- **`SceneRenderer::DrawMirage`** (`SceneRendererPost.cpp`), once what is
  opaque is drawn (the sky, the ground, the occlusion) and before what is
  seen through, so a puff, a sprite or a pane in front of it is drawn over
  it, and the heat's shimmer and the bloom after it wobble and spread it
  too: the picture and its depth copied as the post pass and the puffs
  copy them (the puffs' depth texture), then one pass over the target
  that discards wherever nothing mirrors, so only the band it writes
  loses its multisampled edges. Per pixel: the point in view space from
  the depth; the graze, the angle between the ray and the ground through
  the points two pixels up the picture and two down (the chord through
  both where the two sides turn by under 2 degrees, so a dip does not
  break a pool into strips; the larger side where they turn more, since
  across a ridge's edge one side lies along the ray, which is no graze);
  none over the view's own level (a ridge's top, a far slope); the turned
  ray up out of the ground by twice the graze in its upright plane,
  projected back to the picture, swayed by a climbing noise, and read
  there only where what it shows is farther than the ground it turned
  over (smoothstep of the two depths, 0.9 to 1), so a near object is
  never in it.
- **First measured** from the field office's pad (the camera 1.7 m up):
  0.5 degrees, a real desert's, mirrors nothing in the game's view. The
  interdune floors undulate half a metre over 50 m, so the far ground a
  ray reaches is mostly ground turned toward it, at a degree or so; and
  the floor past 50 m fills only the 2 degrees under the horizon. First
  read from a pixel either way, the pools came in strips, a dip's face
  turned toward the view breaking each; the chord through two either way
  joined them. A far slope over the view's level speckled at 3 degrees;
  hence none over it.
- **`set_raster_debug`'s `mirage`** turns it off, and **`mirageAlone`**
  draws its parts on the ground: red the share mirrored, green the graze
  against `degrees` (1 at it and past it), blue whether what is mirrored
  there is farther than the ground. The Architect's prompt names it (2 to
  3 degrees).
- **Verified** in the worktree's editor on Windows (builds 1090 to 1093),
  Sands held at 13:00 (the sun 34 degrees up): along the floor of a
  corridor 600 m long (x -50 to -650, z -250, looking west) a pale line
  where the far ridges stand, their feet mirrored; from a 9 m dune at its
  west end, looking east, silver pools over the middle distance with the
  far ridges upside down in them (2, 2.5 and 3 degrees compared: 2.5
  chosen for the game); from the giant (31 m) looking south, flecks of
  sky between the far dunes by the rim. Its phase moves 6,000 to 9,000
  pixels of the band by up to 53 levels in a tenth of a second of play,
  nothing else. At 17:30 (the sun under the horizon) the game draws none.
  **Cost:** an RTX 5080 drawing 1262 x 710, the GPU's median 5.00 and
  5.08 ms with it, 4.94 and 5.00 without.
- **Not exercised:** the Mac (shared GLSL; a full-screen pass over a
  multisampled target, as E29 and E38).

**E44 — A painted sky, clouds drawn as a picture's and a tint over
distance (2026-11-10, module ABI 125, branch `stylized-sky`).** Out of the
game's G34 (its D180), at the user's "Oyunda şuan gökyüzü biraz realistic
duruyor, onu biraz daha bizim oyunun dünyasına özgü bir hale getirebilir
misin? … çöl renkleri uzağa bakınca kırmızıya dönse nasıl olur". E43 is
the parallel branch `mirage`'s, so this is E44. Measured first, Sands from
its giant's crest at 10:00: the sky was the atmosphere's (68, 101, 150)
over a pale blue-grey band (191, 197, 223), its clouds five octaves of
noise lit as a white surface, a photograph's cumulus whatever their
softness; the far ridges the haze's pale cream ((254, 186, 142)). Three
things, raster and in the Game view, each none unless named, and a scene
that names none drawn as before:
- **`"sky": {"paint": {"zenith", "middle", "middleDegrees", "horizon",
  "amount", "glow", "glowDegrees"}}`** (`set_sky_paint`): the sky program
  draws a painter's gradient instead of the sky-view table, the horizon's
  colour at and below the horizon, the middle's `middleDegrees` up, the
  zenith's straight up, smoothstepped between them by the sine of the
  height; each colour is lit as a level surface of it is under the frame's
  sun and fill (the haze's light), so the exposure, the dusk and the moon
  carry it; round the sun its own light, `glow` of a white face's turned
  to it at the sun, falling to a third `glowDegrees` away. `amount` mixes
  it over the atmosphere's. Resolved on the CPU with the haze
  (`SceneRenderer::ResolveSkyPaint`), handed over by `DrawSky`; the stylised
  horizon (E33), the sun's disk, the clouds and the haze are drawn over it
  as over the atmosphere, which still lights the scene.
- **The clouds' `"detail"`, `"litColor"` and `"shadeColor"`** (`set_clouds`):
  the pattern sums `detail` octaves (1 to 5, 5 as before), made again when
  it changes (`cloudPatternOctaves`), its values still ranked so `cover`
  holds; the lit side is `litColor` times the light it had; and a named
  `shadeColor`, lit as the lit side is, lies along each cloud's edge
  farthest from the camera, a twentieth of `size` wide
  (`kCloudUndersideShare`, `u_cloudUnderside`), which a layer seen from
  below draws as the cloud's lowest edge: a white body over a lilac
  underside. A shade toward the sun's side, then away from it, were tried
  first: on a flat layer either put the band on the clouds' tops in half
  the views, or the body in shade.
- **`"distanceTint": {"color", "amount", "start", "distance"}`**
  (`set_distance_tint`): what is lit past `start` metres has its light
  (sun, fill and shade alike, not its glow) multiplied by `color`, up to
  `amount`, 63 % of that `distance` past the start, as the haze comes,
  before the air and the haze; in the object program and the puffs'
  (`HazeAndClouds::distanceTint`). Unlike the haze it keeps the far
  dunes' light and shade, so a ridge stays a ridge as it reddens.
- **Editor:** the environment fields `skyPaint*`, `distanceTint*`,
  `cloudDetail`, `cloudLitColor`, `cloudShadeColor`; `set_raster_debug`'s
  `skyPaint` and `distanceTint`; the Architect's prompt names all three
  for a stylised, game-like sky.
- **Verified** in the worktree's editor on Windows (build 1093). Sands'
  master, none of them named, against master's editor (build 1088), held
  at 10:00 after the same steps: three views (the giant's crest north and
  toward the sun, the start) identical, largest difference 0. With the
  game's numbers (G34), the same crest view: the sky at 32 degrees
  (59, 111, 177), at 20 (85, 164, 253), the band over the horizon a warm
  (220, 186, 186) to (251, 188, 155); the far ridge (254, 134, 105) for
  (254, 186, 142), (255, 144, 104) for (231, 172, 138) below it; a cloud's
  body (226 to 232 grey-white) over its underside (227, 203, 234); the
  sand within 80 m the same to the unit with the tint on or off. Raster
  debug off for the clouds put the start's sand back to (255, 163, 99), so
  its dimming in one view was a cloud's shadow, not the tint.
- **Cost:** an `acos`, an `exp` and a few mixes a sky pixel, a `length`
  and an `exp` a lit fragment. `measure_render` with both on and off
  (RTX 5080, the Game view at 1262 x 710, other editors drawing on the
  same GPU): medians of 3.4 to 5.3 ms either way, the noise larger than
  any difference.
- **Not exercised:** the Mac (shared GLSL); a traced frame (raster only:
  its sky stays the atmosphere's and its far world untinted).
- **Merged** into master on 2026-11-10 at the user's "Evet, birleştir"
  (`85cac20f`, build 1095).

**E46 — A sky's stars (2026-11-10, module ABI 127, branch `night-sky`).**
Out of the game's G34 (its D184), at the user's "gökyüzü çok daha karanlık
olsun, ve yıldızlar olsun" after its moon was drawn large. E43 is branch
`mirage`'s and E45 branch `drizzle`'s, both with module ABI 126 unmerged,
so this is E46 at 127. One field inside the physical sky, raster and in
the Game view, none unless named:
- **`"sky": {"stars": {"amount", "density"}}`** (`set_sky_stars`): the
  sky program cuts each side of a cube round the camera into 64 x 64
  cells (some 1.4 degrees across at a side's middle); a cell holds a star
  by a hash of it (Jarzynski and Olano's PCG3D, the same every frame),
  `kStarShare` 0.17 times `density` of them, some 4,000 round the whole
  sky at 1, each at a place of its own kept off the cell's edges, so a
  pixel looks in its own cell alone. A star is a soft dot whose radius
  is 0.55 to 1.15 of the angle a pixel spans (`u_pixelAngle`, from the
  Game view's field of view and the target's height, handed to
  `DrawSky`), so it is a pixel or two at any size; its brightness a hash
  to the fifth power, most faint and a few bright, the brightest
  `kStarBrightest` six times a white level surface's light (the paint's
  light, `ResolveSkyPaint`) times `amount`, so the moon and the exposure
  carry them and they stand out white on a dark sky; its tint between a
  cool blue and a warm white; faded out over the lowest 15 degrees.
  Drawn over the paint or the atmosphere's sky, under the sun's disk, the
  clouds and the haze. As bright as a white surface they read as dim
  blue dots under the game's night grade, so six times.
- **Editor:** the environment fields `skyStars`, `skyStarsAmount`,
  `skyStarsDensity`; `set_raster_debug`'s `stars`; the Architect's prompt
  names them for a stylised night.
- **Verified** in the worktree's editor on Windows (build 1098). Sands'
  master, no stars named, against master's editor (build 1095), held
  after the same steps: five views at 10:00 and at 22:00 (the crest north
  and toward the sun, the start, the night west and up toward the moon)
  identical, largest difference 0. With the game's night (G34): stars
  over the whole sky at 22:00, faint to white, none by day, the dusk
  bringing them in at 17:30.
- **Cost:** a cube face, two hashes, a `normalize`, a `length` and an
  `exp` a sky pixel while there are stars; nothing by day, whose amount
  the game holds at 0.
- **Not exercised:** the Mac (shared GLSL); a traced frame (its sky has
  none).

**E45 — Rain: puffs drawn as streaks, and a ground layer that wets
(2026-11-10, module ABI 128, branch `drizzle`; merged 2026-11-10).** Out
of the game's D189 and G36 (D181 and G35 on its branch, renumbered at
the merge, where the mirage and the HUD had taken them; its ABI was 126
there, raised past E46's 127 at the merge), a light drizzle now and
then, at the user's "oyunda, ara ara hafif
çiseleyen yağmur yağsa nasıl olur" and, its look agreed as the concept's
first drops (the game's `tools/art/concepts/drizzle.md`), "Evet, motordan
başla". Two things, raster, each none until a game asks, so a game that
asks for neither draws as before:
- **Streaks:** a `PuffParticle`'s `stretch` (metres from its centre to
  either end, in its system's space) draws it as a quad along that line,
  turned about it to face the camera, as wide as its radius across it,
  soft across it all along and round at its ends
  (`SceneRendererPuffs.cpp`: a fourth attribute, sixteen floats a puff).
  It is drawn no thinner than three quarters of a pixel either side, and
  as much fainter as it was drawn wider than it is (`u_pixelMetres`, from
  the projection's [1][1] and the target's height), so a fine streak far
  off fades instead of flickering; seen end on it is a dot. `ParticleBox`
  and the culling take its length; `get_state`'s
  `game.render.particles.streaks` counts those drawn. A puff without a
  stretch runs the expressions it ran.
- **A wet ground layer:** `GroundLayer::SetWetness(wetness, drying)`,
  which the game writes whenever it changes and the next frame draws,
  takes the layer's colour (its grain, patches, streaks, floor and marks
  alike) toward `GroundLayerSpec::wetColor` in proportion, channel by
  channel (every channel below 0, the default: 0.6 times as light, a damp
  sand's), and takes its sheen and its grains' glints away where it is
  wet, so damp sand is matte. `drying` lays it out: at 0 as drops falling,
  stains `dropMetres` wide (0.025) on a lattice a drop and a half a side,
  each coming in once the wetness passes its cell's own share (all by
  five eighths) and soaking a third wider, the ground between them wetting
  from halfway (`GroundLayerDropsAt`); at 1 as it dries, the small
  ripples' crests first and their troughs last (`GroundLayerRippleHeight`,
  the height whose slope the ripples are lit by; since E48 the height's
  share of the ripples as they are drawn, `GroundLayerRipples`'s
  `crest`), in noise patches two
  dozen drops across where no ripple is seen (`GroundLayerDryingAt`), what
  is drying a fifth of a ripple's height either side of where the water
  stands; between, a mix, the two being one when it is wet all over. Where
  a stain is under two pixels across it fades into the share of the ground
  the stains cover, and a drying patch under four into its mean, so far
  ground dries evenly. `GroundLayer::Problem` checks the colour and the
  drop. (The drying's edge was a twelfth of a ripple and its patches six
  drops across until the game's drizzle was looked at whole: its crests
  came out of the wet as hard stripes, and its patches, unfaded, speckled
  the far dunes; build 1099.)
- **Verified** in the worktree's editor on Windows (build 1097, RTX 5080,
  the Game view at 1262 x 710) with the game's `drizzle` branch and its
  `game_weather` (D189's first step: a "Rain" object of 2,500 streaks
  within 14 m of the camera falling 4.5 m/s down the wind, 6 mm wide, and
  the sand's wetness), the start held at 10:00: 1,238 streaks drawn of the
  2,500 (those in front), slanted down the wind, plainest near the camera;
  the first drops' stains on the near sand, gone by about 20 m; the sand
  box (300, 400)-(700, 470) at a level of 172.9 dry, 156.5 wet all over
  ((255, 164, 99) to (237, 145, 87) at the default shade: the dry sand's
  red is at the top of the tone curve, so the game names a wet colour of
  its own) and 164.9, deviating 8.0, half dried, the ripples' crests dry
  in stripes. The wetness put back to 0 at the same tick drew the frame
  identical to the one before it was set. Master's Sands under master's
  editor (build 1095) and under this one (both windows of their own,
  `dev.py open`, saves cleared, held, 32 steps, 10:00): identical, largest
  difference 0, three blown-sand puffs among what both drew.
- **Cost:** the drizzle and its first drops against the same view dry,
  `measure_render` for 3 s twice, with the first try's streaks (1.2 mm
  wide within 22 m, 1,239 drawn): GPU medians 5.11 and 5.06 ms against
  4.80 and 4.91 (about 0.2 ms); the game's moving the 2,500 streaks on
  the CPU, 0.28 ms. The 6 mm ones within 14 m were not measured: the
  editor's window was minimized by then, and a minimized window draws no
  frame to time.
- **Not exercised:** the Mac (shared GLSL); a traced frame (raster only).
- **The game's** (its G36, built beside it on its own `drizzle` branch):
  when it drizzles, by the tick; its sky over the day's while it does;
  its wet colour (#C57F40) and its streaks tuned to the concept; no dust
  from wet sand; and the drizzle's sound.

**E47 — A rig's joints held and written by the game (2026-11-10,
module ABI 130, behaviour ABI 8, branch `inverse-kinematics`; merged
2026-11-10).** Out of
the game's D185 (its
player, the clerks' figure in blue, as arms in first person: "Ayrı iş,
motora IK"). A game holds a rig's end joint (a hand) on a point in the
world that moves every frame, by handle, after E14's clip: a two-bone
solve turns the two joints above it, the elbow toward a pole; and it
writes a joint's turn and scale over the clip. Agents by `reach_joint`,
`write_joint` and `clear_joints`, verified with `read_animator`'s placed
joints; behaviours through `entity.animator->reaches` and `->writes`.
E45 and E46 were the parallel branches `drizzle`'s and `night-sky`'s
(both on master since, at module ABI 128), and E48, `ripples`', took
129 on master first, so this is E47, at 130. Its
own plan, [inverse-kinematics.md](inverse-kinematics.md), with the
user's D1-D3 and its results. Built and verified on Windows (build 1101,
the player's own rig: a hand within 0.2 um of its target, a solve 1.35 us
in Release; Sands' master builds against it).

**E48 — The ground layer's ripples drawn anew (2026-11-10, module ABI
129, branch `ripples`; merged 2026-11-10).** Out of the game's G21t (its D188), at the
user's "kumun yüzeyinin deseni, daha bu tarz bir şey olsa, fazla ızgara
görünümündense. Ve bazı yerlerde daha yoğun, bazı yerlerde daha az olsun.
Ve belli bir eğimden sonra olmasa. Ayrıca hafif kabarma da olabilir.",
with a picture of sand: soft rounded crests that wind, fork, break off
and lie closer in some places than in others. E45 is `drizzle`'s and
E46 `night-sky`'s (both on master), E47 `inverse-kinematics`'
(planned), and module ABI 126 to 128 `mirage`'s, `night-sky`'s and
`drizzle`'s, so this is E48 at 129. Measured first, Sands
held at 10:00 from its start and on a dune 16 m high: E16's crests lay
evenly spaced and equally strong over the whole field, bent by value
noise in straight runs between its lattice's lines (what read as a
grating), lit along the wind alone however they turned, the windward
side the short one (the sine and its harmonic rise over 38 % of the
way), and on the windward faces up to E36's 24 degrees.
- **The crests** (`SceneRenderer`'s `GroundLayerRipplesOf`): a phase,
  the distance along the wind in crests, warped by two octaves of
  gradient noise (`GroundLayerGradientNoise`, Perlin's with the quintic,
  its gradient worked out with it, after Quilez), one 5 crests deep over
  16 by 22 (across and along the crests), which bends them and draws
  them closer together or farther apart, and one 1.4 deep over 6 by 9,
  which wobbles them, each lattice turned off the crests' axes. The
  slope is the profile's times the phase's own gradient, so a crest is
  lit as it turns. Its share along the wind stays above 0.165 over
  60,000 points measured (0.46 at the hundredth least), so no crest
  folds back. A second field of crests 1.4 times as far apart, warped
  as broadly, takes over in patches 8 by 14 crests across, so the crests
  fork and merge where the two meet; and each crest's strength runs from
  a fifth to whole along it, over 2.5 by 6 crests, so it breaks off and
  starts again.
- **The profile** (`GroundLayerRippleProfile`): the windward side rises
  over 68 % of the way and the lee falls over the rest, each a
  smoothstep, round at the crest and the trough, then half puffed
  (toward 1 - (1 - h)^2), the crest broad and the trough narrow. A
  plain sine with its crest in the same place where crests are 4 to 12
  pixels apart, so a narrow lee does not shimmer, and none under two,
  as before; the spacing measured from the phase's gradient across the
  pixel's span of the ground rather than by `fwidth`, so a pixel works
  out nothing where none is drawn: not past the slip faces' slope, under
  a mark or off the layer, and not a set whose sparsest crests (the
  forked field's, drawn up to 8.5 times its spacing apart) would be
  under two pixels from the next.
- **`GroundLayerSpec::rippleVariety`, `ripplePatchMetres`** (0 to 1, and
  10 m unless named): two octaves of gradient noise over the ground,
  0.5 on the whole and 0.227 either way (its tenths measured), share the
  ground out: the small set whole above 0.6 (about two places in five),
  the large set from 0.3 to 0.5 (about three in ten), the two together
  between, and calm sand below 0.15 (one in fourteen), fading in from
  0.3; `rippleVariety` mixes that over whole sets everywhere.
- **`rippleRelief`** (0 to 1): the fill light times one less it times how
  far down each set's trough the point is where it is drawn (0 on a
  crest, 1 at the bottom), so the ripples stand up as soft swells under a
  high sun and in a shadow, where the sun's slope light alone drew them
  as thin lines, and a crest keeps the fill level sand has. First the
  crests gained as much as the troughs lost, which drew them pale (the
  fill is the sky's blue) under a cloud's shadow: the user's "highlight'lar
  çok patlamış".
- **`rippleHighlight`** (0 to 1, 1 unless named): the share of the
  ripples' own turn toward the sun that lights them (the normal's light
  with them less without them, kept apart from a pressed mark's); their
  turn from it darkens them whole. Sunlit sand in Sands is at the top of
  the screen already (red 255 over the whole box measured, (255, 164,
  99)), so a face turned to the sun could only grow paler: its brightest
  twentieth (255, 172, 113) for level sand's (255, 167, 102).
- **`smoothSlopeFadeDegrees`** (more than 0 to 45, five unless named): the
  width of E36's fade past `smoothSlopeDegrees`.
- **Not kept as before:** E16's crests are replaced, not drawn beside the
  new ones. The only layer with ripples is Sands', and what E16 drew is
  what the user called a grating; a layer that names none of the new
  fields draws the new crests, alike everywhere, with no relief and
  E36's five degrees' fade. E45's drying, which found the small
  ripples' crests by a copy of E16's layout (`GroundLayerRippleHeight`,
  gone), is handed the ripples as they are drawn: `GroundLayerRipples`
  answers both sets' height share by how strongly each is drawn, and
  how strongly, which `GroundLayerDryingAt` follows, so the crests that
  dry first are the ones on screen, the large set's too, and nothing is
  worked out twice.
- **Verified** in the worktree's editor on Windows (builds 1096, master's
  shader, to 1099, and 1100 on master's E43 and E46, the ground the same
  to 2 levels), Sands held at 10:00, saving off, the same six places
  before and after: from the start toward the giant the ground's level
  varies by 2.84 for 1.53 (its mean 146.4 for 146.2), looking down 35
  degrees by 5.24 for 2.54, the crests winding and forking as the
  picture's, broad swells where the large set lies and dense lines where
  the small one does; with the game's G21t numbers the windward face of
  23 to 25 degrees is smooth (its level varies by 1.78, for 2.92 with the
  old 24 degrees' limit), the slip face and the steepest windward face
  too, the apron and the floor between rippled. At 13:00 the relief
  draws them as swells, which without it are thin dark lines; at 16:30
  they hold with long shades, and at 22:00 under the moon, without noise.
  Those views lay under a cloud's shadow; measured again in the sun
  (`set_raster_debug`'s clouds off) and in the shadow, the same place and
  frame for each look (build 1101): with the game's relief 0.5 and
  highlight 0.3 the brightest twentieth of the ground is level sand's,
  (255, 167, 100) for (255, 167, 102) in the sun and (208, 134, 102) for
  (208, 134, 104) in the shadow, where the crests gaining fill drew
  (215, 137, 103) and the ripples lit whole (255, 172, 113); the mean
  1 % darker in the sun and 2.4 % in the shadow; and in the sun the
  ripples read as shade lines where before nothing showed but a flat
  orange.
  **Cost:** `measure_render` on the start's view with the ripples on and
  off, alternately five times (RTX 5080, the Game view at 1262 x 710,
  other editors drawing on the same GPU): medians of 3.2 to 4.1 ms either
  way, the noise larger than any difference.
- **Not exercised:** the Mac (shared GLSL); a traced frame (raster only,
  as the layer is).
**E49 — A heightfield's coarser levels read the detail spread over their
quads (2026-11-10, module ABI 131, branch `low-light`; merged 2026-11-10).**
At the user's "kumun gölgeleri tırtıklı gözüküyor, neden?", a picture of
Sands' dug sand at 18:00 from the Sand Harvester, then "Evet, dene". E47
is branch `inverse-kinematics`'s and E48 `ripples`', so this is E49; it
and E47 both raised the module ABI from E48's 129, so E47, merged first,
is 130 and this, merged after it, 131.
- **The cause, measured.** At 18:00 the game's light is the moon 10.9
  degrees up, so a step of height h casts a shadow 5.2 h long, from a disk
  of 0.53 degrees, which softens nothing. The ground is drawn with 10 cm
  quads only within 10 m of the eye, 20 cm to 20 m and 40 cm to 40 m
  (`kHeightfieldFirstRangeInNodes`), and a vehicle's camera stands 16 m
  and more from what it looks at; each point of those grids read the
  detail at its own place, one sample of several, so a wall that crosses
  the grid at a slant was drawn as a zigzag, each point of its rim on the
  wall's top or its foot by where it fell, and the low light cast every
  tooth of it five times its height along the ground. With the sun's
  shadows off the edge is clean: the teeth are the cast shadow's.
- **`HeightfieldSpreadValue`** (`HeightfieldGlsl`): a level whose quads
  are `cells` detail samples across (2 at 20 cm over 10 cm detail, 4 at
  40 cm) reads the mean of `cells` by `cells` bilinear reads about each
  point, a sample apart: the heights within a quad either way, most of
  the nearest. The finest level reads as before (a groove a sample wide
  keeps its depth, E22). A point sliding onto the next level's grid reads
  the two levels' heights by how far it has slid, and the level that
  meets the samples' slides onto theirs, so no step opens where two
  levels meet (before, that level stepped onto the samples at the end of
  its slide). The sun's depth program reads the same, so the shadow is
  still of the ground drawn (E19c). The lighting is the detail's, a pixel
  at a time, as before: a wall is shaded as sharp as it is and drawn as a
  slope a quad wide.
- **`set_raster_debug`'s `heightfieldSpread`**: off, each point its own
  sample, as before.
- **Tried first and dropped:** a wider shadow disk under a low light
  (the game's `shadowAngularDiameter` from 0.53 to 10 degrees). It hides
  the teeth (2.2 to 1.0 pixels) but level ground the light grazes shadows
  itself in a weave from 8 degrees (a flat patch 6.6 % darker, its noise
  four times), since the soft shadow's taps towards the sun meet the
  ground itself. Taps that follow the receiver's plane cure that on a
  level floor, and on the dunes, where the ground turns within a tap's
  reach (two metres along the ground at 11 degrees), let light into a
  vehicle's shadow in patches. A disk wide across the light only, an
  ellipse lying level, is sound and averages little: the teeth run along
  the light (2.2 to 1.9 pixels at 12 degrees).
- **Verified** in the worktree's editor on Windows (build 1103), Sands'
  master in it, three cuts 25 and 40 cm deep by `game_stroke` in level
  sand, the hour held, the game paused, the same camera for each pair.
  How far a shadow's edge strays from a line (its 50 % crossing a row at
  a time, rms, pixels), a wall's seen from 18 m at 18:00: 2.23 off, 0.58
  on, 0.33 to 0.41 with no shadows at all. Level sand and the cut's floor
  are the same to the level (74.5 and 66.81 of 255). Untouched dunes
  from 30 m: 5 pixels of 961,280 differ. No gap between levels in four
  views by day. The frame's GPU time, five 2 s windows each way,
  alternating: median 6.15 ms off, 6.05 ms on, the machine's other
  editors drawing beside it. Again with master's E45 and E48 brought in
  (build 1104) and Sands' master of that day: 2.24 off, 0.58 on.
- **Cost:** a level of 20 cm quads reads 4 bilinear texels a point where
  it read 16 for Catmull-Rom; one of 40 cm reads 16, as before; a point
  sliding reads the next level's too.
- **Not exercised:** the Mac (shared GLSL); a heightfield whose detail is
  not a power of two finer than its levels' quads (none is: the levels
  halve down to the detail's spacing).

**E50 — Clouds drawn long, and as cloud is (2026-11-10, module ABI 132,
branch `toy-clouds`; merged 2026-11-10).** Out of the game's D192: the
user's "bulutların dağılımlarını ve çizimlerini beğenmedim — Daha hacimli
hissettirecek, ve oyunun stiline uygun bulutlar lazım", then, on each try,
"fazla çocuksu", "çok yapay, nokta nokta duruyor. uzun sünmüş bulutlar
olabilir" and "güzel ama fazla yapay cartoonish hissettiriyor", and
"push master" on the last. E49 is `low-light`'s, so this is E50, and its
module ABI one past E49's 131.
- **Tried first and dropped.** The game's own toy clouds, lumps of mesh
  over the desert, which wanted a `groundCeiling` in the environment
  (above it no bounce, no far tint and no layer's shadow) and an
  `opacity` for the layer: "fazla çocuksu". Then cumulus heaped of soft
  puffs (E37), in the game: "nokta nokta". Neither is in the engine; the
  layer drawn long took their place. A far cloud's contrast kept by a
  sharper read of the pattern's mipmaps (by its derivatives, since GLSL
  330 has no `textureQueryLod`) changed 2 % of the sky's pixels and was
  dropped.
- **Long: `stretch`, `stretchAlong` and `bend`.** The pattern is read
  through a frame, `u_cloudFrame`, a 2 × 2 matrix from the world's X and Z
  to the pattern's length and width: along the length it repeats every
  `size` × `stretch` (1 to 50), across it every `size`, the length lying
  along `stretchAlong`, an [x, z] (the world's X unless named; [0, 0] is
  a problem, read as [1, 0]). `bend` (0 to 1) moves each place across by
  a read of the pattern four times coarser across, so a long cloud winds
  along its length rather than running straight. The offset is turned
  into the frame's repeats in double precision and kept within one each
  way, as it was kept within one repeat. A stretch of 1 along X is the
  frame there always was.
- **As cloud is: `thickness` and `wisps`.** With `thickness` (0 to 20)
  over 0, a cloud's depth is the pattern over the cover's threshold,
  eased up to 1 (`smoothstep(threshold, 1, value)`); it hides the sky
  behind it by Beer's law, 1 − e^(−thickness × depth), so thin cloud is
  seen through and an edge fades into the sky with no line, and its light
  is its shade colour mixed toward its lit colour by e^(−thickness ×
  spent), spent the mean of its depth there and 0.03 of `size` toward the
  sun (`u_cloudSunward`), so a thick core is its shade and an edge toward
  the sun its lit colour; a picture's band along the lowest edge (E44)
  and `softness` are not used. `wisps` (0 to 1) adds 0.4 × wisps of the
  swing of a read twice as fine along and seven times across (whole
  multiples, so the fibres move and repeat with the cloud), fraying its
  edges into fibres along its length. Its shadow on the ground is the
  same cover (`CloudShare`), so a thin cloud's is faint.
- **Where:** `kCloudGlsl` (`CloudPlace`, `CloudValue`, `CloudDepth`,
  `CloudOfValue`, `CloudShare`), which the sky, the object program's
  shadows and the puffs read as before; `ResolveHazeAndClouds` makes the
  frame and clamps the rest; the scene's `clouds` (`SceneParser`;
  `SceneSpec.h`'s `cloudStretch`, `cloudStretchAlongX` and `Z`,
  `cloudBend`, `cloudThickness` and `cloudWisps`, written only when
  named), `set_clouds`, the Inspector's environment fields and the
  Architect's prompt.
- **Verified** in the worktree's editor on Windows (build 1110), Sands'
  `toy-clouds` in it (cover 0.3 at 3000 m, size 5000, stretch 4 along
  [5, 1], bend 0.08, thickness 2, wisps 0.25, a #D3D9E6 shade), held at
  each hour by the game's own sky, from the giant's crest, in pictures the
  user judged: at 10:00 north and north-east, long clouds lie across the
  view in winding, breaking bands, seen through at their edges, frayed,
  their cores a pale grey-blue; overhead, streets of cloud; at 16:00 and
  16:30 cream and gold toward the sun; at 21:00 thin and dark; the
  drizzle's overcast of 0.5 and 1 closes them into soft grey bands. The
  game's drift is wrapped along their length and across it, each by its
  own repeat, so it has no jump by construction; not watched across one.
- **Inherent:** looked at along their length (west and east, there) long
  clouds fan out from the horizon in perspective, as cloud streets do.
- **Cost:** the sky reads the pattern up to six times a pixel where it
  read it twice, the ground's shadows up to three times where once; not
  measured.
- **Not exercised:** the Mac (shared GLSL); a scene naming none of them
  against master's picture (the frame is then the old one by
  construction); a traced frame.

**E51 — Clouds as a volume (2026-11-10, module ABI 133, branch
`volume-clouds`; merged 2026-11-10).** Out of the game's D195: the user's "güzel ama gerçek
hayattaki gibi bulutlar sanat eseri gibi olmalı bazen, bunun için kaliteli
bir shader araştırmayı deneyebiliriz", a prototype in the browser pane
laid over the game's own frames (the same camera and sun), and "Evet,
motora geçir". E50 is the last, so this is E51, its module ABI one past
E50's 132.
- **The model** (`CloudVolume`, after Schneider's Nubis, 2015 and 2017,
  and Hillaire's Frostbite clouds, 2016): `"clouds": {"model":
  "volumetric"}` is a shell from `height` to `top` over the planet's
  curve (6371 km, the ground y = 0 under the origin, heights worked so a
  float keeps them). A weather (512², repeating every `weatherSize`,
  drawn long by `stretch` along `stretchAlong`) says where cloud may be
  (sharpened by `contrast` round `cover`), its kind (± 0.4 round `kind`)
  and small cells (`cells`); a 128³ Perlin-Worley noise every `size`
  shapes it within the profile its kind rises to, and a 32³ Worley noise
  every `detailSize` wears its edges by `erosion`, wispy in its lowest
  500 m and billowed above (a share of the shell before, which hung a
  tall shell's clouds in long vertical streaks). The noises are drawn on
  the GPU a slice a draw the first time (19 ms on the RTX 5080).
- **Light:** each step's light integrated over its length (Hillaire's
  energy-conserving form); the sun's through the cloud toward it by six
  growing steps, scattered on by six of Wrenninge's octaves (extinction
  0.35, share 0.8, eccentricity 0.5 each time: four of 0.4 and 0.6 left
  a sunlit side at a fifth of a white face's light, grey and muddy), a
  phase of two Henyey-Greenstein lobes (`forward`, and −0.25 at 0.3) and
  the powder of an edge seen from the sun's side; the sun's light at
  every kilometre to 12 km through the atmosphere's transmittance
  (`Atmosphere::Transmittance`), so a sun just set still lights them
  from below, red; the sky's light from above (the fill) and the
  ground's from below (the bounce colour, or the sky's ground albedo,
  lit as the ground is) times `ambient`; `litColor` and `shadeColor`
  tint the sun's light and the two. A cloud fades into the sky behind it
  (63 % at 40 km), none past 100 km.
- **The picture:** half the target's size, 360 rows at most, a ray a
  texel of 64 steps of at least 20 m, jittered within the texel (the
  Halton sequence's first sixteen) and along the ray (interleaved
  gradient noise), laid into a history (all of the first frame, 1/n of
  the next, then a tenth), carried as directions at infinity through
  last frame's view and held to this frame's 3 × 3 neighbours, scaled by
  the exposure's change; started again when the clouds jump (a change
  under 0.02 of cover, 50 m of height or 2 % of a size carries it, so a
  game's sky turning a little at a time stays smooth), the sun turns 2°
  or the camera leaps 100 m. Its texels are the light times the exposure
  (half floats) and the share of the sky behind that shows, the fading
  counted; a second target beside it is the true transmittance, which
  the sky program shows the sun's disk through (through the fading the
  disk showed as a white coin behind a drizzle's deck). The sky program
  lays it over the sky under the haze; `u_cloudVolume` 2 is a frame with
  no picture.
- **Shadows:** 256² over 4.5 km round the Game view's camera (the Scene
  view's focus), its corner on whole texels, 24 steps toward the sun of
  the coarse density; `CloudLight` (the object program) and the puffs
  read it where the sun's ray through a point meets the ground, on the
  layer's pattern's unit (the object program has no other), faded with
  the sun as the layer's.
- **Where:** `CloudVolume.h/.cpp`; `SceneRenderer`'s `kCloudGlsl`, the
  sky program, `ResolveHazeAndClouds` (the pattern's frame through
  `CloudFrameFor`, shared), `UseHazeAndClouds` (`CloudVolumeImage`) and
  `Render`; the puffs; `SceneSpec.h`'s `hasCloudVolume`, `cloudTop`,
  `cloudContrast`, `cloudWeatherSize`, `cloudDetailSize`, `cloudKind`,
  `cloudDensity`, `cloudErosion`, `cloudCells`, `cloudForward` and
  `cloudAmbient` (a volume's written whole, a layer's when named);
  `set_clouds` (`volumetric` and the rest), the Inspector's environment
  fields and the Architect's prompt.
- **Verified** in the worktree's editor on Windows (builds 1113-1118,
  RTX 5080), Sands' `volume-clouds` in it, held at each hour from the
  prototype's views: white-topped cumulus with blue-grey sides at 10:00,
  silver-lined toward the sun, gold at 16:30, lit red from below at
  17:06 after sunset, at dawn and under the moon; towering, streets, a
  clear sky and the drizzle's grey deck through the game's own sky of
  the day. Turning the view 3° a frame left no trail (a still view and
  a turning one match). The ground under a sky of 0.6 at full shadow is
  up to 124 levels darker, in patches. **Cost:** within the frame's
  noise on the RTX 5080: GPU 1.81-1.89 ms a finished frame with them and
  1.85-1.91 ms without, over three rounds of 5 s each (under 0.1 ms).
- **Not exercised:** the Mac (shared GLSL 330, the noises drawn into 3D
  textures' slices, two targets drawn at once); its GPU's cost; a
  Retina target; a traced frame (the volume is raster's, as the layer).

**E52 — A ground layer stands on level ground (2026-11-12, module ABI
134, branch `sand-foot`; merged 2026-11-12).** Out of the user's "kum ile zeminin birleştiği
kısımda, zemin kuma doğru yükselti yapıyor, bu güzel durmuyor, kum zemine
oturuyor gibi değil", with a picture of the game's test ground: the bare
ground's tiles climbing the foot of every lane and pile of sand. E51 is
the last, so this is E52, its module ABI one past E51's 133.
- **Cause:** the ground is one surface, the heightfield's, and the
  layer's cover was cut where its texels say, half way between a whole
  one and a bare one. Within 10 m the two agree: a bank at rest ends in a
  cell shallower than the layer's sheet, whose cover is its height. Past
  that the heightfield draws a bank as a slope a quad wide (E49's spread:
  20 cm quads to 20 m, 40 cm to 40 m, the samples' metre beyond) while
  the cut stays on the texels' line, so the lower part of that slope was
  drawn as the bare ground, in its texture and lit by the slope: the
  ground climbing to meet the layer. Near, too, the bare ground at a
  cut's edge was lit by the slope drawn there and swelled.
- **`GroundLayerSpec::standsOnLevelGround`** (it needs `coversSides`):
  what the layer lies on is level, at `sidesFromMetres`. The layer is
  then all of the ground drawn higher than that, whichever way it faces,
  by the height drawn and not by its texels (`u_groundLayerOnLevelGround`
  in the object program: its cover and its side share one `standing`),
  and what is left bare is lit as level ground, its normal straight up
  under its normal map. The edge's pixel is blended below that height and
  not about it: a pixel's span of heights is its slope's, so a blend
  about it drew a line of bare ground where a thin sheet of the layer
  meets a slope far off. On flat ground the blend is a fifth of a
  millimetre, so ground a hair under the cut is bare whole. Its texels
  are read only for a lip: a layer with none reads twelve fewer a pixel.
- **Verified** in the worktree's editor on Windows (build 1128, RTX
  5080), Sands' `sand-foot` in it, whose `game_sand {"level"}` turns it
  off and on; on the game's test ground (lanes 3 to 40 cm deep, piles at
  rest), the hour held at 13:00, clouds off, the run held, each pair from
  one camera with the marks written again between. From the test
  ground's start, the lanes 5 to 20 m off, the sand drawn green: 122,737
  sand pixels before and 130,144 after in the lanes' band (6.0 % more,
  the banks' feet), a lane's edge 6 to 14 pixels farther out on a row.
  Looking straight down on a 12 cm lane from 1.7 m, the finest level:
  718 pixels across before and 720 after, its edges where they were.
  Untouched dunes: 0 of 896,020 pixels differ. A shovel's cut to the
  clay from 2 m: its floor flat to its edges, where it swelled at them.
  At night, a dark floor under pale sand: the banks clean. **Cost:** the
  frame's GPU time over four 2 s windows each way, alternating, other
  editors drawing beside it: 4.87 to 5.57 ms off, 4.77 to 5.00 ms on.
- **Not exercised:** the Mac (shared GLSL); a layer with a lip that
  stands on level ground (none has both); a traced frame (the layer is
  raster's); watched in motion, where the layer's foot follows the
  levels' slide as the camera nears a bank.

**E53 — A game's gizmos (2026-11-12, module ABI 135, branch `gizmos`;
not merged).** Out of the user's "şuan kumları gizmos olarak çizdirebilir
misin?", after the sand's mechanics were explained to them: they chose,
by question and answer, the flow's tiles, the chunks' states and the
brush's wall drawn (the game's G39), and the engine's own gizmos over a
game drawing them itself as objects. E52 is the last, so this is E53, its
module ABI one past E52's 134.
- **`IGame::DrawGizmos(GameGizmos&, const GameFrame&)`**, as Unity's
  OnDrawGizmos: called after `Render` with the same frame, only while
  gizmos are on for the view drawn, into an empty list. `GameGizmos`
  (`Contexts/Game/GameGizmos.h`, header only, so neither side calls the
  other's code through it) holds lines in world space with a colour a
  vertex, and makes polylines, boxes and arrows of them; 400,000 lines a
  frame at most, the rest counted as dropped.
- **`IGame::ReadDrawnCamera`**: the view and projection the last Render
  drew through, in either view (`SceneGame`: its renderer's `LastView`),
  which the Game view's gizmos are drawn through; the Scene view's are
  drawn through the editor's camera, as its overlay is.
- **Drawn** by `GameHost::DrawGameGizmos` between the game's pass and the
  editor's overlay, in one call (`EditorOverlay::DrawGizmoLines`: a
  stream buffer orphaned each frame), against the world's depth, each
  point pulled 0.4 % of its distance towards the eye so a line laid on
  the ground wins against it near and far: whole in front, a quarter of
  its alpha behind (two passes, `GL_GREATER` then `GL_LEQUAL`), writing
  no depth.
- **Shown** per view (`GameHost::ShowGizmos`, `AreGizmosShown`): on in
  the Scene view, off in the Game view until asked, kept for the
  session. The top bar's Gizmos button beside the view toggle
  (`EditorUIProjectScene::DrawGizmosToggle`, `icon-new-7`, a triangle, a
  square and a circle) toggles the view shown, as `toggle_gizmos` does;
  `set_gizmos {"sceneView", "gameView"}` sets either, and both answer
  where they are shown and the lines the last frame drew;
  `get_state`'s `game.gizmos` says the same. They are runtime commands,
  so a player has them too, its Game view's off until asked.
- **Verified** in the worktree's editor on Windows (build 1131, RTX
  5080) with Sands' G39: the chunks round the camera outlined along the
  dunes (3,200 lines), a pile's sliding tiles red with one arrow each,
  the Sand Harvester's broom a band of 1,149 cells, in the Scene view and
  the Game view; the button's click turned the Scene view's off and
  `toggle_gizmos` on again; no GL error in the log. **Cost:** with 3,200
  lines, the Scene view's frame over 2 s each: CPU median 3.08 and 3.07
  ms on, 2.87 off; GPU 3.74 and 3.83 on, 3.68 off.
- **Not exercised:** the Mac (GLSL 330, the same as the overlay's); a
  game with no camera in the Game view (it answers false and nothing is
  drawn); the line cap.

**E54 — A ground layer dry to the eye (2026-11-12, module ABI 136 on
its branch `dry-sand`; merged into master 2026-11-13 with E56, module
ABI 138, build 1146).** Out of the user's "oyunda kumların
görsellerinde bir değişiklik istiyorum. Şuanda kumlar, fazla oyuncaksı,
balçık gibi hissettiriyor ... Akışları da öyle." E53 is the gizmos', so
this is E54, its module ABI one past E53's 135 (it was built as 135 on
its branch, before the gizmos were merged). `plot-lines` took the same
136 for its E55 and reached master first, so the branch that holds E54,
E55 and E56 is module ABI 138. The game's half is its D209
and G40 (the law its sand slides by, its grains and its dust).
- **Cause:** the layer was one smooth colour (the game's `grain` 0, its
  choice of 2026-11-04, a toy's sand), its ripples round swells and a
  mark a smooth, darker band: nothing in it at the size of a grain, and
  nothing with an edge. That is what clay looks like. `game_sand`'s
  knobs did not mend it: the grain of E3 fades under a pixel within a
  metre, and sunlit sand is at the top of the screen (red 255), so
  nothing that only lightens shows.
- **`grainRelief`:** the layer is rough at the size of a pixel wherever
  it is seen from. Gradient noise whose gradient is a slope, on lattices
  that are whole powers of two of a millimetre: the one whose cell is
  nearest under `specklePixels` pixels, mixed with the next one up by how
  far between them the pixel's span is, so the roughness is about as
  many pixels across at any distance and no lattice is finer than the
  picture (`GroundLayerGrainSlope`). Its slope goes into the normal with
  the ripples', so it is lit as they are, a face to the sun no paler
  than the ripples' highlight share lets it be; its hollows lose that
  much of the fill light, so it shows in a shadow too; none where the
  ground is pressed (a track). Faded out between half of
  `speckleReachMetres` and all of it.
- **The low sun's share (`GroundLayerLowSunShare`):** a slope turns a
  face by the same angle at any hour, but a low sun's light on level
  ground is little and nearly all of it lies along the ground, so the
  grain that takes a fifth off a noon's light took all of an evening's:
  the sand at 16:30 was a leopard's skin of violet specks. The grain's
  slopes, and the lumps', are multiplied by 1.3 times the sun's height
  over its length along the ground, between 0.15 and 1.
- **`speckle`:** the layer's colour up to that much darker or lighter in
  a tooth on the same lattices (two value noises, one nearly twice as
  fine). First tried as specks cut out of the noise by a threshold: at
  0.3 they read as flakes of paint, at 0.45 as terrazzo, and at 0.1 not
  at all, the tone curve's shoulder taking the contrast out of sunlit
  sand; the lit roughness is what reads as grains, and the speckle is
  kept faint beside it.
- **`rippleCrispness`:** each side of a ripple steepens up to its crest
  (its height the way up it to the power of one and a half) and the
  slope breaks there, the trough round, mixed in over E48's round
  profile; the break spread over the share of a crest a pixel spans, so
  it is an edge and never a stair, and the plain sine still takes over
  where crests are a few pixels apart.
- **`markRelief`, `markReliefMetres`:** a mark is loose sand in lumps:
  two octaves of gradient noise at a size in the world, their slopes
  into the normal where the ground is marked and not pressed. At 0.3 the
  lumps were dark pocks; the game's 0.08 is a roughness a shade coarser
  than the sand round it.
- Each is none at its default: a layer that names none draws as before.
  The object program's literal that holds the layer's shading in
  `main` was 15,625 bytes of MSVC's 16,380 and is split in two.
- **Verified** in the worktree's editor on Windows (builds 1131 to 1134,
  RTX 5080), Sands' `dry-sand` in it, whose `game_sand {"dry"}` turns
  the three off and on; the run held, clouds off, each pair from one
  camera. **As before with them off:** against master's build 1129 with
  master's Sands in a window of its own, the same commands: 0 of 358,800
  pixels of rippled sand differ (the frames differ only at the horizon,
  where the heat's shimmer moves with the tick, and in the hand held).
  **The grain is the ground's:** two frames a centimetre of sideways
  walking apart, their fine detail (each pixel less the mean of the 5 x
  5 round it) correlated over shifts: 0.97 to 0.99 at the shift the
  camera made (0.11 unshifted, near the feet), so it moves with the
  ground and does not shimmer; its fine detail is 6.1 of 255 rms where
  the smooth layer's was 0.6. **By the hour:** 07:18, 10:00, 16:30 and
  23:00 from one view, with the low sun's share the grain a tooth at
  each (and 13:00 before it); wet all over and drying (the game's
  `game_weather`),
  the wet sand darker with its grain and the crests drying first, as
  E45 has them. **Cost:** the frame's GPU time at 1262 x 710 over twelve
  windows of `measure_render`, off and on alternating, from three
  views: 4.61 to 4.88 ms off, 4.33 to 4.96 ms on, inside the noise of
  another editor drawing beside it.
- **Not exercised:** the Mac (shared GLSL 330); a Retina or 1440p
  target's cost; watched in motion walking forward, where one lattice
  fades into the next; a traced frame (the layer is raster's). **Left
  as it is:** a pile's foot on bare ground is a saw's edge, the contour
  of the heightfield's 10 cm cells where E52 cuts the layer, which the
  grain makes easier to see; and a cut's brink is lit as smoothly as the
  heights between two cells are read.

**E55 — Lines on a ground layer (2026-11-13, module ABI 136, branch
`plot-lines`; not merged).** Out of the user's "oyunda section'ları böyle
gösterebilir miyiz?", with a city builder's field being laid out: a dashed
white line on the ground round it and a dot at each corner. Asked whether
to draw it in the game alone (dashes as mesh particles on the sand) or in
the engine, they chose "Motorda çiz". E53 is the last on master and the
`dry-sand` branch already names an E54, so this is E55, its module ABI one
past E53's 135 (the game's D210, G41).
- **`GroundLinesSpec`** (`GroundLayer.h`): a grid of square cells over the
  world's X and Z, apart from the layer's texels (`cellsX`, `cellsZ`,
  `cellMetres`, an origin); the lines' colour, opacity, width in metres
  and least width in pixels (widened past their width, as much fainter);
  dashes and gaps in metres, fitted to a whole number on an edge with half
  a gap at each end; a dot at each corner; a fill colour and opacity; a
  glow (their own light's share: at 1 a line is its colour as lit as
  level ground in the sun, unshadowed, however the ground turns); and a
  reach from the camera, faded over its last quarter.
  `GroundLayer::SetLines` sets them, keeping the cells when the grid is
  the same; `SetLineCell` writes a cell's two bytes, how strongly its
  edges are drawn and how strongly it is filled; `ClearLineCells`,
  `ClearLines`, `LineCellAt`; `LinesProblem` says what a spec cannot be.
  1,024 cells a side at most.
- **Drawn** by the object program wherever it draws a layer's object
  (`kFragmentShaderGroundLines`, `GroundLinesAt`): the nearest edge each
  way, as strongly as the stronger of the two cells it parts, and the
  nearest corner's dot, as strongly as the strongest of the four round
  it, painted over what the ground is there, the layer or the bare
  ground, after its marks, wetness and colour, so it lies on every ripple
  and groove the ground draws and is lit as the ground is; faded out on a
  face steeper than 53 degrees and gone at 70, where a line in X and Z
  would paint a wall. Where a dash and its gap are under eight pixels the dashes fade
  into their share of a solid line. Every one of the object program's 16
  texture units is taken, so the window of cells round the camera,
  `GroundLayer::LineWindowCells` (16) a side, goes to it as 32 `uvec4`
  uniforms, two cells to a word (`SceneRenderer::UseGroundLines`, laid
  round where the camera stood as the layers were updated). Raster only.
- **Measured by** `set_raster_debug {"groundLines"}` and `get_state`'s
  `game.render.groundLines.outlinedCells`, the cells outlined in the
  windows drawn.
- **Verified** in the worktree's editor on Windows (build 1134, RTX
  5080), Sands' `plot-lines` in it (its G41): on foot the plots round the
  start dashed white along the sand with a dot under each stake; with the
  run held, `groundLines` off changed 21,594 of 896,020 pixels, a near
  dash's middle rgb(193, 169, 177) against the sand's (189, 116, 79)
  beside it. A plot swept to the clay keeps its edges on the stone and
  on the bank of its cut; at the Field Vacuum's wheel the sectors' 3 m
  dashes and 1 m dots lie on the test ground's stone and on the sand
  beyond; at 22:00 they read in the moonlight; over the giant dune they
  follow its brink and its slip face, fading to solid far off; a closed
  region has none; Stop takes them away. No GL error in the log.
  **Cost:** the frame's GPU time over three 2 s windows each way,
  alternating, other editors drawing beside it: 10.12, 9.99, 9.99 ms on
  and 9.69, 10.20, 10.03 ms off, within the noise.
- **Raised, then drawn by the game (the same day).** Having played it,
  the user said "güzel ama, çizgiler biraz yukarda olmalı, daha tatlı ve
  hoş kaliteli bir görsel istiyorum". The lines were first stood over the
  ground in the shader: each pixel read them where its view met a height
  over the ground it showed, with their shadow cast along the sun's way
  (build 1135: a white dash rgb(255, 249, 241) on sand of (255, 164, 98),
  its shadow a band 20 pixels off). The user turned that down: "gerçekten
  yüksekte değiller, o kötü duruyor, gerçekten yükste çizildikleri bir
  yöntemle yapalım. Ayrıca, gölgeleri de tam altlarına düşsün,
  fakeshadow olabilir". So the height and the sun's shadow are gone from
  the engine again, and what stands over the ground is real geometry the
  game lays, as everything it draws is an object's (Sands' capsules, a
  mesh ParticleSystem's copies, its G41); the layer's lines paint the soft
  shadow right under each. For that a line may be blurred
  (`GroundLinesSpec::softMetres`: its edges, its dashes' ends and its dots
  over that many metres besides half a pixel, its middle no longer whole
  once that is more than half its width), and a dash may be round at its
  ends (`roundDashes`, a capsule as long as the dash, its edge
  antialiased by the pixel's span along and across as it turns); a line's
  own light is `brightness` times level ground's in the sun at its glow's
  share, and at glow 0 it is lit as the ground is, so a dark line is a
  shadow laid on it. **Verified** in the worktree's editor (build 1136)
  with Sands: the shadows soft and dark under each capsule, the painted
  shadows' cost within the noise (GPU median 11.04 and 11.72 ms without
  them, 11.02 and 10.59 ms with them, the capsules drawn in both).
- **2D sprites (the same day).** Of the capsules: "3D olmasın, 2d sprite
  olsun". A puff ParticleSystem may now draw its puffs as 2D sprites
  (`ParticleSystemComponent`, `ParticleSystemSpec`: `crisp`, `glow`,
  `brightness`, read, merged and written by SceneParser, inspected by
  SceneGame, named in the Architect's prompt): `crisp` draws each whole to
  its edge, cut there over about a pixel (the edge's derivative taken
  before any pixel of the quad is discarded, where it still holds; taken
  after, the edge was a staircase), where a puff is soft from its middle
  out; `glow` (0 to 1) is how much of its light is its own, at 1
  `brightness` times its colour on level ground in the sun, whatever
  shades it. A streak of one (a puff with a stretch, E45) is a flat strip
  along its line, round at its ends and turned about the line to face the
  camera, a 2D dash seen the same from any side; one without, a round dot
  facing the camera. They go to the GPU in the floats a puff had spare.
  **Verified** in the worktree's editor (build 1138) with Sands' sprites:
  1,640 pixels of the frame within 12 of white, the edges antialiased; at
  the Field Vacuum's wheel the sectors' strips and a round corner; no GL
  error. **Cost:** the frame's GPU median over 2 s windows, alternating,
  9.53 and 9.38 ms with the lines and 9.44 and 9.28 ms without (a first
  pair, 16.1 and 13.3, taken while something else held the GPU), 615
  strips drawn.
- **Flat (the same day).** Of the sprites facing the camera: "çizgiler
  yere yüzeye paralel olsun, kameraya bakmasına gerek yok". A puff system
  may lay its puffs flat (`flat`, through every sync point as `crisp`
  is): a streak lies in the plane of its line and the level across it, so
  a dash along a slope lies along it, and a round one lies level; drawn
  no thinner than three quarters of a pixel as it is seen, however slant
  (the width it is widened to over the cosine of the view against its
  face, held to 0.05 at least), and as much fainter. Crisp and flat go
  to the GPU as 1 and 2 of one whole number in the float crisp had.
  **Verified** in the worktree's editor (build 1139) with Sands: 3,109
  pixels within 12 of white looking down at the plots round the player,
  the strips flat along the sand with their shadows under them, the
  sectors' flat on the test ground's stone at the Field Vacuum's wheel;
  no GL error. **Cost:** GPU median over three 2 s windows each way,
  alternating: 9.39, 9.47, 9.41 ms with the lines and 9.42, 9.47, 9.32 ms
  without. Then, at the user's "neden uzaklaştıkça yokoluyor" and "ikisini
  de yap, 100 m olsun", a flat sprite widened to its least pixels is
  fainter by only the root of how much wider it was drawn, so far lines
  seen slant stay (build 1140). The user found that worse: "çizgi uzakta
  genişleyerek ve saydamlaşarak kayboluyor, kötü duruyor". A flat sprite
  is now drawn no thinner than a pixel and not fainter for it, and the
  width it keeps is measured across its line as the line is seen (its
  face's share of the view over its line's): before, it was widened by
  its face alone, so a line running away from the camera was drawn many
  pixels wide far off and faded with it (build 1143: the far plots a grid
  of crisp lines a pixel wide, those running away from the camera dotted
  by their own dashes).
- **Not exercised:** the Mac (GLSL 330, uint uniforms and shifts, as the
  layer's own `usampler2D` reads are); a fill (Sands draws none); a mesh
  with a layer and no heightfield; raised lines over a crest seen from
  low, where the ground they are read over falls away.

**E56 — A ground layer that flows where it slides (2026-11-13, module
ABI 138, branch `dry-sand`; merged into master 2026-11-13, build
1146).** Out of the user's look at
E54 in a dig: "field vacuum ile, dig mode'da bir kumullu derinlemesine
kazarken, yanlardan akan kumun yüzeyi, bir texture aşağı doğru
eziliyormuş gibi duruyor. bunun yerine, yamaçlara kum akması shader'ı
tarzı bir şey uygulayabiliriz, belki". E54 was the last on its branch,
so this was E55 there, with module ABI 137; `plot-lines` reached master
first with that number for its lines, and with the 136 E54 had taken
too, so this is E56, and the branch that holds the three is module ABI
138, one past the higher. It changes `GroundLayerSpec`, `GroundLayer`
and the ParticleSystem's fields.
- **Cause:** E54's grain is laid on the ground from above. On a bank
  that slides, the ground sinks and the grain goes straight down with
  it, each speck staying over its own point of the ground: a picture
  pressed down the face, which is how it read. Nothing in it went down
  the slope.
- **`GroundLayer::SetFlow(spots, seconds)`** (each frame, as
  `SetWetness`): where the layer flows now, each a
  `GroundLayerFlowSpot` (x, z, radius, how far it flows, 0 to 1), and
  the seconds its grain runs by. The renderer hands the object program
  the `MaximumFlowSpots` (48) nearest the camera as a uniform array:
  the program has no texture unit left (all sixteen of GL's guaranteed
  ones are taken), so a flow map as a texture was not to be had. A spot
  is whole within two thirds of its radius and none at it
  (`GroundLayerFlowAt`: the most of the spots that reach a point).
- **The grain runs (`GroundLayerGrainAt`):** where the layer flows, on a
  face steeper than `flowFromDegrees` (whole from `flowWholeDegrees`),
  the roughness and the speckle are read where they were before they
  ran down the face to here, `flowSpeedMetres` a second: twice, a turn
  that is part of the way through a period of `flowPeriodSeconds` and
  one half a period ahead, mixed so each is all of the picture half way
  through its own period and none as it starts again (a flow map's two
  phases). Two unlike turns mix to less than either, which is made up
  for (the mix is divided by the root of its weights' squares), so the
  face is as rough between two turns as in one and does not breathe.
- **Its way down is the broad shape's.** First taken from the normal a
  pixel is lit by: on a face that is sliding that normal differs from
  one pixel to the next, every pixel read its grain from somewhere
  else, and the face boiled. A heightfield's way down is read off its
  samples a sample either side, and nothing runs where that slope is
  under about a twelfth (the floor of a cut, a heap's top).
- **`flowStreak`:** streaks along the way down
  (`GroundLayerFlowStreaks`): value noise taken at four places along it
  and averaged, on the speckle's lattices a size up, so what is long
  lies down the face and what is across it stays fine; on the grain as
  it has run, so they run with it.
- **Its glints run too** (E34's, read at the two turns' places and
  mixed as the grain is): glints that stood still on a face that ran
  said it did not. A mark's lumps (E54) fade out where it flows.
- **A puff system's `"solid"`:** its puffs are bits of the ground and
  not dust in the air: the sun's light whole on them (dust takes 0.6 of
  it), and the fill's in the scene's shade colour (E27), as the object
  program tints the fill's share of a surface's light; false by
  default, so dust is lit as it was. The game's pouring grains are
  streaks (E45) of such a system now: as small meshes each drew the
  ambient occlusion's blot round it (E29 reads the depth they write),
  and a shaded bank was dark spots. Lit as dust, a streak of the sand's
  colour stood out green on a face in the violet shade; with a colour
  made paler to be seen, yellow in the sun and blue in the shade.
  Solid, it is the sand's own hue in either light and a little paler
  than the face it runs down, having the sun whole. It was a number on
  each puff at first (`PuffParticle::solid`); E55 had filled a puff's
  sixteen floats with its systems' `crisp`, `flat`, `glow` and
  `brightness`, a system's fields, saved, so `solid` is one of them: a
  bit beside `crisp` and `flat` in the puff's one whole number, read,
  written, inspected and told to the Architect as they are.
- Each is none at its default (`flowSpeedMetres` 0, no spots, `solid`
  false): a layer that is told of no flow takes the path it took, and a
  frame with no spots never enters the new code.
- **Verified** in the worktree's editor on Windows (builds 1135 to 1141,
  RTX 5080) with Sands' `dry-sand`, whose `game_sand {"flowing"}` tells
  the layer of its slides or of none; the run held at 10:00, the clouds
  off, the grains and the dust off for the first. **The grain runs
  down the face:** a 2 m column laid by `game_pile`, 40 frames into its
  slide, two frames one apart, their fine detail (each pixel less the
  mean of the 5 x 5 round it) correlated over shifts: on the flank
  turned from the sun the later frame matches best 2 px left and 3 px
  down, the way down that flank (0.57; 0.37 unshifted), and with no
  flow told at no shift (0.92). On the flank turned to the sun the
  detail stays where it is either way (0.88, 0.95): what shows there is
  the heap's own cells' shading, the roughness being next to nothing on
  a face that looks at the sun, where the streaks and the glints carry
  the flow. With the flow told and not, the frame differs on the heap
  alone (blocks of 20 px: none elsewhere over 0.05 of 255). **A dig:**
  the test ground's Field Vacuum driven into
  a dune and dug east 20 m (bite 6.5 m, 45 tiles in the flow's step,
  694,367 units a tick), 44 to 49 spots told: the banks' sand runs down
  them in fine streaks, the sunlit bank and the shaded one alike. The
  game's pouring grains as solid streaks: the sand's hue on both banks,
  pale in the sun and next to nothing in the shade; as meshes the
  shaded bank was dark blots, gone with `ambientOcclusion` off or the
  grains off. **Cost:** the frame's GPU time at 1262 x 710 where the
  dig ended, over four pairs of `measure_render`, the flow untold and
  told alternating: 5.64 to 6.40 ms untold, 5.24 to 6.39 ms told, inside
  the noise of another editor drawing beside it. 4,297 streaks: 4.70
  and 4.74 ms with them, 4.11 and 4.07 ms without.
- **With E55 in (2026-11-13).** `plot-lines` was merged into the branch
  before the branch reached master (build 1145), the two having met in
  the layer's shading and in the puffs' program: no literal over MSVC's
  limit and no program failing to link. Sands' dig again, by commands:
  both banks as before (4,395 streaks, a frame's grains 1.40 ms at the
  median); on foot with 256 cells of the plots' lines outlined and a
  slide told to the layer in the same frames, nothing in the log. The
  cost was not measured again with the lines' uniforms beside the
  flow's.
- **Not exercised:** the Mac (shared GLSL 330: a loop over a uniform
  array, bounded by a uniform); more slides at once than 48 spots,
  where the farthest are not told; a ground layer on a mesh that is no
  heightfield (its way down is its face's normal); watched by a person
  in motion, which the numbers above stand in for; a traced frame (the
  layer and the puffs are raster's).

**E57 — A ground layer's round edge and its lip (2026-11-17, module
ABI 141, branch `claude/sand-texture-ground-edge-b8b28f`; not merged).**
Out of the user's picture of a spoon's slanted line scraped to the floor:
"kumu zemine kazıyorum, fakat kumlar böyle köşeli gözüküyor, bunu nasıl
düzeltebilir miyiz? kaliteli, iyi hissettirecek, tatlı bir görünüş olması
lazım. Ayrıca, kumun zemin ile birleşimine bir dudak payı koysak güzel
olur". It changes `GroundLayerSpec`, `GroundLayer`, the object program
and the sun's depth program; the game's half is its D215 and G43.
- **Cause:** a layer that stands on level ground (E52) is cut where the
  ground drawn stands above where it begins, and a heightfield's ground
  is drawn between the middles of its detail's cells (E22). A game that
  takes the layer away a cell at a time leaves heights that are a stair
  along every slant, so the cut was a zigzag there, a hexagon round a
  lone cell and a saw's edge at a pile's foot; and it had no thickness to
  the eye, a 3 cm sheet's edge being a slope 10 cm wide.
- **`lipMetres`** (above 0, on a layer that `standsOnLevelGround`): near
  the camera the edge is read off the layer's own texels, round
  (`GroundLayerGlsl`, `GroundLayerSixteen` and `GroundLayerRound`): the
  cover between the sixteen texels round a point by a cubic B-spline,
  with how it changes a texel, cut at half within half a pixel by that
  change. A texel that would lose, a lone bare one (the smooth cover at
  its very middle is 0.56) or a lone one of the layer, shows itself
  round its middle, as strongly as it takes, so it is a round hole about
  three quarters of a texel across. A point whose chunk is whole or bare,
  or whose coverage says every texel near is, answers in one read and
  takes E52's cut, which says the same there. Ground that stands higher
  than twice the layer's depth above where it begins is the layer
  whatever its texels say (a wall just cut, before it slides).
- **The texels are sent straightened (`GroundLayerStraight`).** Read
  smoothly, a stair of one texel a step is a line, but one of longer runs
  is a wave, a bend at every step: a line a spoon drew 20 degrees off the
  cells was a snake. Each run of a stair is made the slanted line it
  stands for, as morphological antialiasing does for a picture's pixels
  (Reshetov 2009): where a run ends in a step of one texel the line
  stands half a texel off the edge there and is back on it half way
  along the run (8 texels at the most), and the texels it cuts through
  are given the share beyond it. Only an edge between a whole texel and
  a bare one is read; a corner, a run that ends in no step and a lone
  texel are left as they are; where both ways cut the same corner (a
  stair of one a step) the larger share counts and not their sum. The
  renderer straightens what it uploads (`UploadGroundLayerTexels`): a
  changed rectangle with the straightening's reach round it (18 texels),
  read across the chunks' edges (`GroundLayer::ReadTexels`), and the
  strips of the chunks beside it that the reach crosses into
  (`UploadGroundLayerTexelsBeside`). The layer's own grids, its coverage
  and what a game reads back are as the game wrote them.
- **The ground under the edge is drawn to it
  (`GroundLayerRoundedHeight`).** Painting the edge alone left the
  ground's own stair in its outline and its shadow: from 0.6 m up, 3 cm
  of relief shifts the edge 7 cm, and the zigzag was back as teeth along
  the painted line. A heightfield's finest points, a detail sample apart,
  are drawn to what the layer is cut by where the layer is no thicker
  than its depth and its edge is near: where the layer begins at the
  cut, half its depth under that where it is bare and half over it where
  it is whole; a point sliding onto the next level leaves it as it
  slides. `HeightfieldGlsl::Source()` begins with the layer's grid
  (`GroundLayerGlsl::GridSource()`, which took the grid's uniforms and
  readers out of the object program's fragment stage), so the object
  program's points and the sun's depth program's read the same edge
  (`SunShadowMap::SetCastersGroundLayer`, the layer's three textures on
  the grid's units), and the layers' copies are brought up to date
  before the shadow pass. `Heightfield::HeightAt` answers the ground's
  own heights still: up to half the layer's depth off what is drawn,
  within a texel of the edge.
- **The lip:** the layer is rounded down to the bare ground over
  `lipMetres`, steepest at its foot (a slope of 1.5 times its depth over
  its width there) and `depthMetres` high, its slope added to the
  ripples' so it is lit as they are. Its face turned from the sun loses
  at most `lipShade` of the sun the layer beside it has (1, a wall's own
  shade, was a dark plum line round every edge at noon); its face turned
  to the sun gains at most three tenths, and the layer's sheen and
  glints are worked out without it (a lip looking at a low sun was a red
  line that glowed); its foot has `lipCrease` less of the fill light.
  Where the layer is thin beside the edge it is lit by the smooth
  cover's own slope (`lipSwell`), not by the detail's rises, which are
  the stair's. The bare ground beside it lies in its shade (`edgeShade`
  times how much of the layer stands round it: all of it in a lone hole)
  and in its shadow from the sun (`lipShadow`): where the smooth cover
  half way to where a wall that high would throw it is the layer's, and
  half as dark where only the far end is, no farther than twice the
  depth.
- **How far:** whole to where the heightfield's finest level starts
  sliding onto the next (0.8 of its range: 8 m with 10 cm detail under
  1 m samples) and gone at its range, where E49's spread draws the rim a
  line already; and gone where a texel is under a pixel. On a mesh that
  is no heightfield, wherever a texel is wider than a pixel.
- Each is none at its default (`lipMetres` 0): a layer that names no lip
  is uploaded and drawn as before, and a heightfield under none takes
  the path it took.
- **Verified** in the worktree's editor on Windows (build 1214's number,
  RTX 5080, 1262 x 710) with Sands' branch, whose `game_sand {"round":
  false}` draws the edge as before; the hour held at 13:42, the clouds
  off, strokes laid by `game_stroke` as a spoon's ticks lay them. **The
  edge is straight:** a spoon's line on the diagonal seen along its
  length from the player's eye, each row's first and last floor pixel
  against the straight line through them, over 240 rows: 7.6 px root
  mean square and 15 px at the most on both edges before; 0.9 px (3.9)
  and 0.4 px (1.0) round. With the texels painted round but the ground
  left as it is, the shadowed edge was 5.8 px (11.4): the ground's own
  stair in its shadow. `GroundLayerStraight` alone (a test program
  beside it, MSVC `/W4`): a half plane cut texel by texel under a line
  of 1 in 2 comes back within 0.2 of 255 of the line's own cover of
  each texel; 2 in 5 within 17, 1 in 7 within 18, 1 in 3 within 40
  (the stair is the same for every line half a step either way) and 1
  in 20, whose runs are longer than the ramp, within 58. **Seen:** lines
  at 0, 10, 20, 30 and 45 degrees, single cells, a patch scraped at a
  slant, a curve; from the eye, from 0.45 m up along a line (no teeth),
  from 6, 9 and 12 m (lines at 6 m, the same picture as before at 12);
  at 6:30, 8:00, 13:42, 17:00, 19:00 and 22:00; the test ground's lanes
  (3 to 12 cm on bare floor: their corners round) and piles (a sliding
  column's foot no longer a saw); a second player's spoon sweeping a
  slanted line, a frame at a time: the hole grows round under it.
  **Cost:** the frame's GPU time over four pairs of `measure_render`,
  round and not alternating: 5.18 ms round against 5.44 on a floor
  scraped in lines, 5.22 against 5.12 over the test ground's lanes,
  inside each other's spread. Straightening a chunk of 320 by 320
  texels: 0.19 ms untouched and 0.72 ms scraped in lines every eighth
  texel with `/O2`, 0.84 and 3.4 ms with `/Od`, once as the chunk comes
  near; a spoon's tick is a rectangle of some 40 texels a side.
- **Not exercised:** the Mac (shared GLSL 330: arrays of sixteen floats
  handed between functions, texel reads in a vertex stage); a layer with
  a lip on a mesh that is no heightfield; a heightfield whose detail's
  cells and the layer's texels are not the same grid (the edge is read
  at each point's own place, so it should hold); more than one
  heightfield under round layers in a frame; a traced frame (raster
  only); watched by a person in motion, which the frames above stand in
  for.
- **Left as it is:** a layer's marks (E19b) still end on the cells'
  lines where they come from the cells' heights, which a low sun shows
  as a stair in the ripples' edge beside a scraped patch.

**E58 — A heightfield's fine window (begun 2026-11-17, branch
`claude/sand-texture-ground-edge-b8b28f`; not merged). Status: E0 to E8
in (2026-11-23): the window is drawn as nodes of its own near the
camera, a ground layer on it is cut by the fine ground out to the
window's rim, and near the camera a pixel reads that ground exactly
along its view ray, its bank lit as the layer's lip, smooth from 35
degrees, all of it by 45, and the ground in the shadow of its own banks,
a groove drawn once where the two readings mix; its price is measured
(1.29 to 1.34 ms of the picture's GPU time at 2560 by 1441 on an RTX
5080, up to 2.6 where the GPU's memory is over-committed) and its words
are whole; the rest of the look is the user's, and the merge waits for
the game's G5 and the user's word.** The engine's
half of the game's G44 and D216, free scraping: a hand tool cuts the
sand on cells of 2.5 cm under its own footprint, and the picture draws
that as ground with a bank, its floor the clay, out of a window of fine
samples a heightfield keeps round the camera. It is built in
stages, a commit each, walked one at a time in the order the game's
plan gives (its G44, where the Core's and the game's stages stand
between these): a stage is built, read by eyes that did not build it,
its gate run again by another and committed; then a report, and a wait
for the user's go-ahead. Each stage is written out here as it lands;
nothing is drawn differently before E4. The build spec the stages are
built from is kept with the game's concept drafts, out of git
(`tools/art/concepts/images/sand-edge/drafts/free-scraping-design/spec-picture.md`
in the Sands worktree).
- **What it is.** A heightfield may keep, beside its detail, a window
  of fine samples a quarter of a detail sample across (Sands: 2,048 a
  side of 2.5 cm, 51.2 m round the camera), laid over the world as a
  torus so that no sample moves when the window follows the camera 64
  samples at a time. The game writes it a detail sample at a time,
  sixteen raw heights and a share, how much of that detail sample is
  drawn from them; the engine smooths them by a cubic B-spline, banks
  them (the floor at or under the bank's foot, a crease there, a round
  shoulder up to its top), bakes them into one mipmapped `RGBA16`
  texture on unit 4 (44.7 MB) and sends what changed each raster frame.
  The picture reads it three ways, nearest first: a 1 m tile with a
  share within the nodes' reach is drawn as a node of 2.5 cm quads, into
  the picture and the sun's first cascade (E4); every heightfield pixel
  reads the window's spread, how much of it is fine and how much of that
  stands, and a ground layer standing on level ground is cut by that out
  to the window's rim, faded out between 17.8 and 22.2 m (E5); and where
  a fine sample is wider than a pixel the pixel reads the sixteen samples
  round it, follows its view ray to the banked ground, is cut there
  within half a pixel and lit as its layer's lip (E6), in the shadow of
  its own banks (E7), smooth where it stands steeper than 35 degrees,
  and drawn once where the two readings mix (E7b). `HeightAt` answers
  the banked ground as the mesh draws it, the two triangles between
  banked corners (E3). Behind `set_raster_debug`'s `heightfieldFine`
  (off: the picture from the detail alone, the window still kept and
  sent) and `heightfieldFineMarch` (off: two steps from where the mesh
  is); `heightfieldFineRepeats` draws the fine nodes again to price
  their vertex stage.
- **Why the cut is on the ground's own height, not the height drawn.**
  The bank pulls the drawn height down toward the floor all the way
  from its top to its foot, where it is the floor: sand that stands at
  the foot is drawn there at no height at all. A layer cut by the height
  drawn would be cut where the bank had pulled the ground under the
  foot, not where the sand ends: with Sands' bank (foot 15.25 mm, top 30)
  everything that stands under about 22 mm would be drawn as floor, a
  groove drawn wider by all of its bank's lower half. The game's Core
  calls a cell's sand floor by its smoothed height against its own foot
  (`FootHalfUnits`, 15.25 mm, which the game hands over as the bank's
  foot); so the picture cuts where the smoothed fine height `s` stands
  over that foot, within half a pixel, and what the player sees as bare
  is what the Core counts as bare. The bank shapes the ground; it never
  decides where the sand is.
- **Why the pixel follows its ray.** A mesh of 2.5 cm points cannot hold
  a bank 2.5 to 4 cm wide: under the bank's shoulder it is a chamfer, so
  a ray that should meet the shoulder passes over it and lands on the
  floor behind; over the foot it is a wedge whose pixels lie over a face
  of the true bank turned from the ray; and past the fine nodes the mesh
  is the detail's, drawn to the layer's round edge 18 to 23 mm over a
  hand's groove's floor. Two steps of Newton on the ground taken as a
  plane, the first build spec's, left the near edge of every groove seen
  from the side sawing by 2.7 to 5.2 px (a model; the approved toy's own
  renderer 1 to 1.5) and from a low eye floor drawn in beads where none
  shows. So where a bank is near the pixel finds the first place its
  view ray meets the banked spline itself (eight steps over the reach a
  bank's height gives the ray, four samples either way, three halvings,
  a straight line, each step on the sixteen samples), and is cut, lit
  and shadowed there: both edges within half a pixel in the model, and
  in the engine the far foot within 0.47 px and the near edge within
  1.07 px of the cells' own foot line (E6).
- **The stages.**
  - **E0 Counters, the limits, a loud link, the baseline.** In
    (2026-11-18), written out below: `get_state` counts a heightfield's
    nodes and triangles in the picture and in each cascade, names the
    programs the driver refused and counts the textures each program
    reads (the object program sixteen, the sun's depth program six), the
    driver's five limits stand at the log's head,
    `GroundLayerStraight.cpp` optimises itself under cl.exe (2.5 ms a
    chunk to 1.6, the same texels to the bit), and six held scenes, equal
    to the bit against E57's build, are the baseline of the stages after
    it with their counts. It left: what the six pictures do not see, said
    with the scenes; and three faults older than E58, named under *Left*.
  - **E1 A ground layer's two chunk tables in one texture.** In
    (2026-11-18), written out below: the layer's chunk table and its
    marks' table, two `R16UI` textures on units 13 and 4, are one
    `RG16UI` on 13, a chunk's entry its first number and its marks'
    slot the second. The object program reads fifteen textures where it
    read sixteen and none on unit 4, which is free for the window; the
    sun's depth program reads its six. The six scenes are E0's to the
    bit, and of what is counted at them that one number alone differs.
    It left: the object program a texture short of its sixteen until E4
    takes the unit, which three sentences on its units do not say (one
    in SCENE-OBJECTS.md and two in the code's comments, named under
    *Left as it is*); and a fault of the Windows build older than E58,
    found in the stage's own bundle and named under *Left*.
  - **E2 A node in sixteenths.** In (2026-11-19), written out below: the
    patch that draws a node holds its indices a sixteenth of the grid
    after another, the four of a quarter together, so a node is drawn
    whole, a quarter or a sixteenth at a time (`HeightfieldNode::part`),
    and `SplitHeightfieldNodes` leaves a node of the detail's own level
    as the quarters and sixteenths of it that hold no fine node, each
    with a box that reaches as far as it draws, between the heights of
    every level 0 node it is drawn from. No frame calls it yet, so
    nothing is split and a heightfield drawn opaque is drawn as it was:
    the six scenes are E1's to the bit and every number counted at them
    the same, the triangles as E0 counted them. By two checks that are
    not committed, the node under the eye split by made-up lists of fine
    nodes is the same picture to the bit (as sixteen sixteenths, fifteen
    nodes more and the same triangles, seen whole from above; and from
    the eye on the ground at the six scenes and 208 other poses), and
    the indices in E1's order against E2's cost a frame the same. Its
    review found that a part left out of a pass by a box that stopped at
    its square left ground undrawn at the picture's rim (12,348 pixels
    at the review's pose), and the mend made the box reach what the part
    draws along X and Z. A second look at that mend found the box's
    heights still the node's, which are one level 0 node's, so that a
    part on that node's side would be left out with the foot of a bank
    just past it in the picture (in a model: 7,971 pixels at one pose),
    and a second mend joined them with the heights of every level 0 node
    the part is drawn from. It left: 21 groups a pass where the build
    spec counts 22, the fine nodes' own being E4's; and a fault older
    than E58, seen in the game's own pictures and named under *Left*: a
    node's box does not hold all that the node draws.
  - **E3 The window on the CPU.** In (2026-11-19), written out below
    (module ABI 142 on its branch, E58's only step; 143 at its merge
    with master's 141): `HeightfieldSpec`'s window and
    `HeightfieldBank`; a torus of fine samples, a quarter of a detail
    sample across, which a game writes a detail sample at a time with a
    share and which follows the camera 64 samples at a time, no sample
    moving; what a write notes for the renderer, a box a square; the
    bake of a texel and of the six levels over it, in a file that
    optimises itself as E0's does (5.4 ns a texel in a Debug tree, 23.1
    without its pragmas, 5.3 at `/O2`); and `HeightAt` on the banked
    ground. Nothing reads the window but `HeightAt`, so a heightfield is
    drawn as it was: the six scenes are E2's to the bit and every number
    counted at them the same, and Sands' copy builds against 142 and
    plays. A scratch program beside the tree holds it to the build
    spec's table and the bank's numbers, to the torus, to a tile's
    counts through 47 scrolls along a swept line, to when a share is
    drawn and to `HeightAt` on the two triangles (3.3 micrometres at the
    most); and, walked at random against a model with the renderer's
    part done as E4 will do it, new copies of its texture among it, the
    texture kept by what was noted is the bake of all of it made anew,
    no number apart over 16.2 billion samples. Its three reviews found
    eight things, one of them serious: ground with a share on the
    heightfield's own side was smoothed against none past that side and
    stood up to half low, and the texels there held no height for E6's
    pixel to read. A sample past the heightfield's side is now the
    nearest one on it, the edge's beyond, to the bake, to `HeightAt` and
    in the texels, which are kept two detail samples out; a forgotten
    sample has no height; and a new copy starts the kept levels from
    none. It left: a sample outside the window is none to the bake; the
    renderer's queue holds a square once; one paragraph in
    `Heightfield.h`'s head, which goes with E7; and what *Left as it is*
    names.
  - **E4 The texture, the uploads, the mesh, the switch.** In
    (2026-11-20), written out below: the window is one mipmapped
    `RGBA16` texture on unit 4, sent a changed rectangle at a time each
    raster frame; a 1 m tile of it that holds a share, within 5 m of the
    camera and in its view, is drawn as a node of 2.5 cm quads in a
    sixteenth's place of the node of the detail's own level, the 64
    nearest (80 while the reach is drawn in), into the picture and the
    sun's first cascade alone, its points giving way to the detail's own
    where the share ends, past the reach and beside a tile that is no
    such node; `set_raster_debug`'s `heightfieldFine` and
    `heightfieldFineRepeats`, and eight counts under
    `game.render.heightfield.fine`. The object program reads sixteen
    textures again and the sun's depth program seven. Lit and cut as the
    detail's still. With the switch off ten held scenes of the game are
    E3's build's to the bit and every number counted at them the same,
    and with it on the eight that have no share are too. With the game's
    demo laid: 9 fine nodes on the field office's pad, 8 on a dune's
    flank and 8 on a face of 22 degrees, none 10 m and 40 m off, none in
    the later cascades, the reach whole through a full turn of the
    camera, on untouched ground and on chunks that keep detail, where a
    tile's box is its own; no pixel of what is behind the ground, in the
    Game view through the game's stage camera, in 600 stepped frames of
    walks across the demo from 1.7 m and from 0.4 m, the sun 3.4 degrees
    up, that the same frame with the switch off does not have (and none
    in 240 through the Scene view's camera); the rim of the share on the
    face within 0.91 mm of the Core's surface and no line along its
    cells; a fine node's points, read back from the GPU in a scratch
    program, within 0.26 mm of `HeightAt` where the ground is wholly its
    own and within 1.2 mm at a share's rim on faces of 20 and 30
    degrees, a banked groove's floor at 0 and its sheet at 30 mm from
    75 mm out; a tile coming into the reach and leaving it no step in
    the stepped walks; a groove's floor in no shadow at 13:00 and 15 per
    cent of it in the bank's at 16:45, where the detail's ground cast in
    the fine nodes' place shadows 46 per cent of it at 13:00. It left:
    the first cascade casts fine nodes the picture culls, so its count
    of them can pass the picture's (a parting from the build spec's bar,
    named below, which was ruled on 2026-11-20 to give: the bar is the
    first cascade's fine nodes at most the nodes chosen, those at most
    80, the later cascades' none); a tile's box is its 32 m
    node's span on ground nobody has cut; the price of a fine node at
    64 of them and the counts at other caps and reaches, which the demo
    cannot give and E8 owes; and `heightfieldFineMarch`, which is E6's.
  - **E5 The far reading.** In (2026-11-21), written out below: while
    the window holds a share every heightfield pixel reads its texture
    once, between its levels: how much of the pixel is drawn from the
    fine samples and how much of that stands over the bank's foot,
    weighed down to none between 17.8 and 22.2 m from the eye; a ground
    layer that stands on level ground is cut by that in place of its own
    texels, which a pixel that is all fine no longer reads. With the
    switch off fourteen held scenes of the game are E4's build's to the
    bit, and with it on the twelve in which the fine ground bares
    nothing are too (the eight with no share and the demo on deep sand);
    every number counted at them is E4's, the samplers 16 and 7. With
    the demo on the field office's pad, through the game's stage camera:
    a groove is the floor's colour across each of six sections from 3, 6
    and 10 m, and from 20 m, where the window weighs a half, 0.06 to
    0.89 of the way to it; nothing differs from the switch off farther
    than a bank's reach from a stroke at 6, 10 and 20 m, and against
    E4's build nothing beyond 16 pixels of a groove's edge near the
    camera; walked back to 30 m a stepped frame at a time the grooves
    fade from where the nearest is 17.8 m off and are gone with it 22.2
    m off, no frame's change over 1.06 times its neighbours'; under a
    sun 3.4 degrees up, with no fine node drawn, nothing differs from
    the switch off outside the grooves, and where a lone cell of the
    Core's sand is cut beside a share or on one, E57's thin shape is
    gone as far as 5 cm from the share and as it was past 12 (between 5
    and 12 a few pixels by three levels at the most, one of them past
    8). The bar held at 20 m (some pixel of each groove moved toward the
    floor's colour) is the builder's own, the build spec's fade leaving
    half of the window there, and was ruled on 2026-11-21 to stand: at
    20 m a groove must still show and no more is asked. It left: near
    the camera a groove's edge is a fine sample soft and stepped where
    E4 cut it crisp by the mesh, until E6 reads it exactly; fine ground
    is lit as the detail's still; and of the build spec's gate "E57's
    thin shape gone within half a cell of a share: no outline along the
    cells" the part no demo can lay, a share that follows the Core's own
    cut (the demo's stand over sand the Core has whole): that is first
    seen at the game's G2 and is a gate there, as ruled on 2026-11-21
    (G2 writes it into the game's list of stages).
  - **E6 The exact reading, the ray and the bank's light.** In
    (2026-11-21), written out below: where a fine sample is wider than a
    pixel (to 4.5 m from an eye 1.7 m up at 1080 rows, gone by 6.3) the
    pixel reads the sixteen samples round it, the cubic B-spline's
    height and slope, banked, and where a bank is near follows its view
    ray to that ground, eight steps, three halvings and a straight line,
    each step on the sixteen (`set_raster_debug`'s
    `heightfieldFineMarch` off: two steps from where the mesh is); the
    layer is cut by the height met within half a pixel, and under a
    layer that stands on level ground the bank is the layer's lip to the
    light, held by the bank's own `faceShade` and `faceGain`. Against
    the demo's ground worked out again exactly, at 1080 rows: the far
    foot within 0.47 px of the cells' own foot line at twenty places
    along a 7 degree groove 2 m off; the near edge within 1.07 px across
    the line from both of the toy's eyes at 7, 15 and 30 degrees (1.4 to
    2.6 px with the march off, the saw it mends, though from the low eye
    at 15 and 30 degrees that is under the bar of 1.5 too); from the low
    eye the floor along the 30 degree groove 2 to 7 px narrower than the
    toy's still, as the build spec asks, and its drawn less true 1.28 px
    from least to most where the build spec asks it "steady within a
    pixel along it", which holds only read as each place within a pixel
    and is left to the lead's ruling; a groove across the view straight
    within 0.77 px from 4 to 6.5 m by its floor band's middle, standing
    and walked, the march on and off, and by its far foot within 0.51
    where the true floor is two pixels wide (to 5 m) and as drawn within
    0.56 where it reads (0.71 with the march off); but from about 4.8 to
    5.6 m, where the exact reading fades, the march on draws its floor
    at 0.54 to 0.82 of its colour (the exact reading and the far one
    each at its weight, 3 px apart; whole with the march off), and there
    the far foot read as drawn is that mixed band's contour, from 5.2 m
    the far reading's 3 px over the true foot, so from 5.2 to 5.6 m the
    build spec's foot line was not read; a bank toward the sun at most
    1.01 times the sand beside it, one turned away at least 0.48, the
    crease along a foot within 9 per cent of its mean; named pictures
    beside the toy's stills. It left: the four filtered reads the build
    spec stepped by, which this driver's filter held up to 0.24 mm off
    the spline (its bar 0.1), so each step reads the sixteen, four times
    the reads; past the exact reading a groove is painted where the mesh
    is, up to 3 px off at 5.4 to 6.4 m, and where the reading fades a
    groove across the view is drawn pale, the two readings each in part
    (half its floor's colour at 5.2 m), the lead's to rule; the bar of
    1.3 on a bank toward the sun, which the pixels cannot reach with the
    bank's hold or without it, since the hold is on the sun's share of
    the light alone; the march's reach of four samples, which on the
    detail's mesh, where no fine node is drawn, draws the floor up to
    2.6 px into a bank that faces a low eye; a bank's face in shade
    drawn with the layer's ripples and grain as dark tufts, the demo
    leaving no fresh sand's mark; no shadow of its own (E7).
  - **E7 The fine ground's own shadow.** In (2026-11-21), written out
    below: where a pixel reads the fine ground exactly it steps twelve
    times toward the sun over the heights the ground is drawn at, out to
    12 cm, starting no lower than its own sample corner reads, softer the
    farther what casts it, leaving out a face turned from the sun; the
    bank's `shadow` (Sands 0.85) says how much of the sun that takes, the
    lesser of it and the cascades' is drawn, and a cloud's shadow dims
    both. Twelve of the sixteen held scenes (those with no share, the
    demo from 10 and 20 m and on the face) are E6's to the bit and every
    count is E6's; with the shadow left out (`bankShadow` 0) all sixteen
    are. Against the same frame with it left out: the floor on the side
    from the sun 0.57 and 0.58 of open floor at 15 and 30 degrees, and
    0.88 and 0.93 without the shadow, the cascades and the occlusion
    darkening it (1.01 with both off too); under a cloud's shadow over
    the demo the bank's as deep as in the clear; at 60 degrees no bank
    casts on the floor (the sun is steeper than the banks); a sun-facing
    foot and the floor before it at 20 and 7 degrees not one pixel
    darker for it; a face turned from the sun the same pixels; no acne
    at 60 degrees; the occlusion dims a groove's floor by 6 to 7 per
    cent and open floor by 5 to 7, and the floor in a bank's shadow by a
    quarter to a third. The ridge between two grooves is one shadow
    square to a sun 12 and 20 degrees up; 30 degrees off it, under 12,
    the 4 cm ridge's shadow thins at one end and its far edge breaks
    into teeth. It left: those teeth, which the build spec names a
    remedy for; the occlusion past the build spec's 5 per cent, most in
    a bank's shadow; the shadow fading with the exact reading, through
    the pale band of 4.8 to 5.6 m.
  - **The look**, the user's, after E7: the demo beside the toy's
    stills. Nothing after it is called final before it. Its first
    answer (2026-11-21): the user, shown E7's pictures, asked for the
    two plainest faults mended before anything else, the dark streaks
    on steep fine ground and the groove drawn pale where the two
    readings mix (E7b); the rest of the look is not ruled.
  - **E7b The look's first mends.** In (2026-11-22), written out
    below: where the fine ground read exactly stands steeper than 35
    degrees, all of it by 45, a ground layer on it loses its grain's
    relief and its ripples, so a bank is no longer drawn in dark
    streaks down its fall; and a pixel that follows its view ray where
    the exact reading fades reads the ground, and the spread, at one
    place, where a ray falling the more steeply from the mesh as the
    spread weighs more meets the ground, so a groove across the view
    is drawn once (0.97 to 0.98 of its floor's colour from 4.5 to 6 m,
    0.52 to 0.98 before), but from 5.2 to 6 m wider than either
    reading it blends, by no more than 0.62 px walked and 0.56
    standing over the mesh's. Its first run built the fade from 45
    and did not commit; the lead ruled (decisions-2, 92 to 102) and it
    is from 35. The place then moved by the exact reading's weight,
    and the band turned back 0.109 px from 4.4 to 4.6 m, which the
    amended gate 3 bars; it moves by the pixel's width now and does
    not turn back. It left: that width, taken by the lead, for the
    user at the look; three lone pixels of gate 4 in each of two
    pad scenes, a level each, which the amended bar takes; and the
    crease along a bank's foot at 10:00, E7's own shadow, its bar
    read without it; each parted or under *Left as it is*.
  - **E8 The numbers and the words.** In (2026-11-23), written out
    below, no code: what a fine node, a pixel and a changed square cost,
    measured with the GPU's own work at whatever clock the driver held
    (`measure_render`'s `finish`, since without it this GPU's frame
    spans told nothing), the counts at other caps and reaches, the
    walks, a jump, the bake three ways and the memory, with Sands at its
    C5, where every hand tool cuts fine; and this entry's what it is,
    why the cut and the ray, its Verified, Not exercised and Left as it
    is, whole. At the display's full size in an export the window costs
    1.29 to 1.34 ms of the picture's 6.7 to 6.8 ms on the GPU over a pad
    cut in lines with the GPU's memory the export's (three runs), and
    1.23 to 2.60 where an editor holding the game behind it over-commits
    that memory (ten runs, the higher level coming and going between
    runs and within one), the march 0.8 to 0.9 of it, and the vertex stage
    of the 64 fine nodes the cap allows 0.06 to 0.08 ms at 710 rows in
    the Debug editor. It left: the points a fine node draws read in the
    engine's own frame and every frame's texels, which no counter of the
    engine gives, and a weaker GPU, none of them measured; a first cut
    beside a slide and the build spec's teleport capture, `game_stage`,
    a guest's view and Stop and Play again, not run (the last four the
    game's G5's).
- **E0: counters, the limits, a loud link, the baseline** (no ABI
  change; the picture equal to the bit).
  - **Counts.** `get_state`'s `game.render.heightfield`
    (`RasterObjectCounts`, written by
    `SceneRenderer::DrawHeightfieldNodes`): `nodes` and `triangles`, what
    the picture drew of a heightfield's ground after its cull, a quarter
    of a node drawn alone counted as a node, and `castNodes` and
    `castTriangles`, each of the sun's cascades'. A count is the same at
    the same held frame, where one scene's milliseconds lay up to 0.08 ms
    apart on the GPU and 0.35 ms on the CPU between two runs of one build
    (below): so the bars of the stages to come are counts.
  - **The limits.** `GLBridge` logs once, after `GL_VENDOR`,
    `GL_MAX_TEXTURE_IMAGE_UNITS`, `GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS`,
    `GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS`, `GL_MAX_TEXTURE_SIZE` and
    `GL_MAX_ARRAY_TEXTURE_LAYERS`. The stages to come have both of a
    heightfield's programs read a texture more: what a machine allows a
    stage is in its log now, beside what a program was refused for. They
    are five lines at the log's head and nowhere else: `read_log` keeps
    the last 4,000 lines and each set-up of a scene writes some 450, so
    after nine or so they are read in the log's file (`get_state`'s
    `log.file`), or by `read_log` in an editor just started.
  - **A loud link.** `GLProgram` logs the whole of what a driver says of
    a stage or a program (`GL_INFO_LOG_LENGTH`; it kept the first 512
    bytes, seven of the forty errors when the object program was made to
    fail) and keeps the label of every program it links, and of every
    stage it compiles, that the driver refused, each once
    (`GLProgram::FailedPrograms`, `get_state`'s
    `game.render.failedPrograms`, empty while the driver took them all).
    A label leaves again when `LinkProgram` makes its program anew and
    it is whole, so a game's own program that `LinkProgram` links,
    mended and built again in the same editor, is named no longer. A
    stage compiled alone and linked elsewhere, as `SkinningPass`'s
    are, stays named until the process ends once the driver has
    refused it, though it is made again and compiles whole: a whole
    stage does not say that its program is whole, and taking the
    label out for it would take the other stage's failure out too.
    Where the object program is among the refused,
    `SceneRenderer::EnsureResources` logs "The object program did not
    link: nothing of the scene is drawn right." Before, a program a
    driver refused drew nothing, or the wrong thing, with one line far up
    the log to say why. What the list cannot say: that a stage is within
    the driver's texture units. The GL specification has a driver refuse
    a program over them where it finds that out, and NVIDIA's here links
    a stage that reads 33 textures against its limit of 32, and 200
    against a combined 192. So on this machine `failedPrograms` stays
    empty past the sixteen GL 3.3 promises a fragment stage, which the
    design sits on exactly and a Mac's driver may hold it to.
  - **The samplers counted.** What a link cannot say, a count does.
    `GLProgram` counts the textures each program it links reads: its
    active uniforms of a sampler type, an array by its size, both stages'
    together (GL 3.3 does not say which stage reads a uniform, so the
    count bounds each), under the program's label, the last link's count
    standing (`GLProgram::SamplerCounts`, `get_state`'s
    `game.render.samplers`). A program that reads more than sixteen is
    logged as an error when it links, with its label and its count, the
    line saying that the count is its two stages' together; it is not
    put among the failed, which stays what the driver refused. Sixteen
    is all GL 3.3 promises a stage. This driver gives 32, and what a
    Mac's gives was measured nowhere in this work, so the bar is what is
    promised; and it lies on the two stages together, the stricter
    reading, under which a program over it may still have each stage
    within its sixteen. Of the twenty-five programs linked with Sands in
    and its six scenes shot, the object program's sixteen is the most:
    the sun's depth program and the puffs' read six, the sky's, the
    clouds' resolve and the occlusion's apply four, the rest three or
    fewer. The numbers the stages are held to are the build spec's:
    sixteen for the object program (fifteen from E1, sixteen again from
    E4) and six for the sun's depth program (seven from E4). Until now
    they were a scratch program's, run when someone thought of it; the
    scenes' script writes the two into every shoot's counts.
  - **A file that optimises itself under cl.exe.** The Windows Debug
    tree compiles the runtime `/Od /RTC1`, the CMakeLists' `-O2` list is
    the other compilers' alone, and cl.exe refuses `/O2` beside `/RTC1`
    (D8016). So `GroundLayerStraight.cpp`'s functions stand between
    `#pragma runtime_checks("", off)` with `#pragma optimize("gt", on)`
    and the pair that undoes them, compiled only where
    `__MSVC_RUNTIME_CHECKS` is defined (under `/RTC`: a Release tree and
    clang-cl take their own `/O2` and see no pragma). It is what E3's
    bake of the window's texels will stand on, proved here on a file that
    had the need already.
  - **The scenes** every stage is shot at, each set by commands so that
    it can be set again (the script is kept with the build's scratch
    work, not in the repository; this is all of it). The game is Sands at
    `4342e1e`, the Game view 1262 by 710. Every scene: the game made anew
    (`build`), `clear_game_saves`, `pause` and then `play` (a run held
    from its first step), `game_save {"action": "off"}`, `game_time
    {"hour": 10}`, `game_sky {"kind": "clear"}`, `game_weather` held dry,
    `game_dust` and `game_grains` off, every `set_raster_debug` switch
    written with `clouds` off; from there `step_frames` alone, and the
    picture taken every half second until four in a row are the same
    bytes. (a) untouched dunes on foot: `game_teleport` to (-100, -75),
    yaw 45, pitch -30, a dune's east flank 6.27 m up, and 30 steps (tick
    15). (a far): the same place at yaw -45, pitch -8, over the flats to
    the far dunes and the horizon. (b) the test ground's lanes: 2 steps,
    `game_test_ground`, (-17.5, -54), yaw 0, pitch -20, 58 steps (tick
    30). Marked: at (a)'s place with pitch -40, after 2 steps three
    shovel lines side by side 1.7 to 3.3 m ahead, a spoon's slanted line
    beside them and a squeegee's stroke across their far end, laid by
    `game_stroke` 0.4 m at a time, and 28 steps. Pressed: the test
    ground, the Field Vacuum entered at its stand and driven north for
    four seconds with its brush up (`game_vehicle`, `game_drive`; 11 m,
    onto its lane), left, and its tracks seen from (-57, -68.2), yaw 100,
    pitch -40 (tick 140). (d): (a) and one spoon stroke 15 m behind the
    camera. What each hold is for, found by a diff that was not 0 without
    it: with `clouds` on a held picture with sky in it never stands still
    (the volume is marched and laid into the frames before a drawn frame
    at a time, whether the game steps or not: 17,012 pixels of 896,020
    differed, by up to 8 levels, between two pictures of one held frame);
    soft puffs in view flicker by a level or two in a few pixels (the
    Field Vacuum's dust, a slide's pouring grains); and the game keeps
    some of its picture from one run to the next (how far the tool in
    hand has glided, how far a wheel has rolled), so (a) shot after the
    pressed patch differed from (a) shot after (d) in 28,390 pixels until
    each scene began with a game made anew. The pictures are taken in the
    window as the editor opens it (1280 by 751 points); one that was
    resized is brought back by the script, which allows for
    `set_window_size` on Windows making the window 31 points higher than
    it is asked for. And `build` only swaps the game in while its module
    is in the editor's cache: that the game compiles is read in the log
    ("Compiling 71 of 71"), which the first set-up after an engine build
    that changed the SDK gives. What the six pictures read, found by
    throwing one `set_raster_debug` switch at each held frame and diffing
    the picture against the scene's own (pixels changed at (a), (a far),
    (b), marked, pressed, (d)): `sunShadows` 0, 12,776, 10,537, 1,650,
    188,619, 0; `heightfieldsCast` 0, 1,890, 2,909, 1,650, 48,263, 0;
    `heightfieldsCastAsDrawn` 0, 2, 18,858, 50,923, 92,534, 0;
    `groundMarks` 0, 0, 155,397, 143,187, 539,683, 0; `groundLines` 0 in
    all six; `heightfieldDetail` 183,019 at the least. So (a) and (d)
    hold no shadow at all, and equal to the bit there says nothing of
    what is drawn into the cascades: a stage that changes that (E2, E4)
    is held by (b), the marked and the pressed patch, and by the counts.
    No scene reads a layer's lines. The bared edges in them run along the
    grid, so what `Straighten` does to a stepped run is held by its hash
    and by no picture: a scene with bared lines at a slant is added when
    the round edge's texels are next touched. And with `ambientOcclusion`
    off no scene stands still (two pictures in a row differ by one level
    in 24 to 308 pixels), which E7's check of the occlusion has to allow
    for.
  - **Verified** in the worktree's editor on Windows (build 1214's
    number, RTX 5080, `GL_VERSION 3.3.0 NVIDIA 621.24`). **The scenes
    repeat:** on E57's build each of the six set up twice, the second
    time in the opposite order, and once more in a new editor process:
    `pixels-debug.py diff --threshold 0`, 0 pixels differ. **Equal to the
    bit:** E0's build against E57's at all six, 0 pixels differ, largest
    difference 0. **The limits** in the log: 32, 32, 192, 32768, 2048.
    **`failedPrograms`** empty at every scene; and, not committed, the
    object program's fragment stage given forty undeclared names: the
    log held all forty of the stage's errors (2,689 characters) and the
    link's (2,764), then `SceneRenderer`'s line, and `failedPrograms`
    was `["SceneRenderer/object"]`, once though the game was loaded
    twice. **`Straighten`** by a scratch program beside the tree, built
    with the flags `build.ninja` gives the file (MSVC 14.44.35207), a
    chunk of 320 by 320 texels: lanes at slants 2.50 to 2.53 ms as E57
    had it, 1.62 to 1.66 ms with the pragmas, 0.55 to 0.56 ms with the
    Release tree's `/O2 /Ob2`; a floor scraped in lines every eighth
    texel 3.77 to 3.80, 2.29 to 2.31 and 0.78 to 0.80 ms; untouched 0.88
    to 0.89, 0.58 and 0.18 ms; what it wrote hashed the same all three
    ways on each ground. Called in the engine's own Debug runtime DLL:
    1.66 to 1.67, 2.36 to 2.38 and 0.58 to 0.60 ms, the same hashes, and
    its object file calls `_RTC_CheckStackVars` nowhere (E57's source at
    the same flags: twice). A Debug build still inlines nothing (`/Ob0`),
    so the calls between its functions stay, which is what it is short of
    `/O2` by. Sands (the copy at `4342e1e`) built in the editor, 71 of 71
    files. **After its review** (2026-11-18: three readers, then a mend
    of the words, of `GLProgram`'s list and of the scenes' script, and
    the samplers' count; then a second reading, which put two of its
    claims right in the words alone, and the gates once more, every
    count the same). On the tree before the mend, by its break
    review and again in an editor just started: the six scenes 0 pixels
    from E57's pictures and the counts the baseline's in every field;
    `Straighten`'s three hashes the same from E57's source, with the
    pragmas and at `/O2` (2.48 to 2.57, 1.60 to 1.66 and 0.55 to 0.57 ms
    on the slanted lanes), and, by the break review, on 36,000 and 90,000
    seeded grounds the same hash from all three and from the engine's own
    DLL. The mended `GLProgram.cpp`, compiled with the Debug tree's flags
    and run in a 3.3 core context beside the engine: forty errors logged
    whole, and two thousand (141,853 characters); a label named once, and
    gone when `LinkProgram` makes its program again whole, where the file
    as it stood before kept it; a stage compiled alone that the driver
    refused still named after it was made again and compiled whole; a
    link made beside `GLProgram` named nowhere; and its count of
    samplers on programs made for it: an array by its size, one declared
    and never read not counted, seven kinds of sampler, the two stages'
    together, sixteen with no word, and a seventeenth logged with its
    label and its count and not among the failed, whether the fragment
    stage reads all seventeen or the vertex stage the one more. And the
    mended tree, built and run in its editor: the six scenes 0 pixels
    from the baseline's and from E57's, the files the same bytes, and
    their counts the same in every field; `game.render.samplers` sixteen
    for the object program and six for the sun's depth program at every
    scene, and no program logged over the bar; the five limits by
    `read_log` in the editor just started, lines 14 to 18, and at the
    head of the log's file after the scenes; `failedPrograms` empty at
    Home and after the scenes, with no `[GLProgram]` line in the log;
    `Straighten`'s three hashes the same three ways once more (2.47 to
    2.50, 1.59 to 1.61 and 0.54 to 0.55 ms on the slanted lanes); Sands'
    copy compiled whole, 71 of 71 files with none kept. And, not
    committed, the object program given a seventeenth texture in the
    engine: it linked, `samplers` answered 17 for it, the log held the
    error ("SceneRenderer/object reads 17 textures, its two stages
    together, more than the 16 GL 3.3 promises a stage"), and
    `failedPrograms` stayed empty. **By its verifier**, who neither
    built nor mended it, before the commit: the tree built once more,
    its eight changed source files and what includes them compiled
    anew, and every gate run again on that build. The six scenes the
    baseline's and E57's files to the byte and their counts the
    baseline's in every field, sixteen and six among them, of
    twenty-five programs none over sixteen; each scene set up once
    more, the same bytes, and what its picture reads the numbers above
    to the pixel; the five limits by `read_log` in the editor just
    started, lines 14 to 18, and at the head of the log's file thirteen
    set-ups later, when `read_log` had lost them; `failedPrograms`
    empty at Home and at the end, with no `[GLProgram]` line and no
    error in the log's 6,362 lines; Sands' copy compiled whole, 71 of
    71 files with none kept; `Straighten`'s three hashes the same three
    ways (2.50, 1.61 and 0.55 ms on the slanted lanes), and no call of
    `_RTC_CheckStackVars` in the build's own object file; the three
    scratch programs on `GLProgram.cpp` as the tree holds it, 32, 27
    and 16 checks with none failed, a seventeenth logged with its label
    and its count and not among the failed. Neither change that is not
    committed (the forty undeclared names, the seventeenth texture in
    the engine) was made again for it.
  - **The baseline**, counted at the held frame of each scene and the
    same each time the scene was set up again, twice in one editor
    process of E0's build and once more in another: nodes and triangles
    in the picture, then in the cascades.

    | Scene | Nodes | Triangles | Cascades' nodes | Cascades' triangles |
    |---|---|---|---|---|
    | (a) | 74 | 181,600 | 54, 71, 51 | 158,400, 198,400, 129,600 |
    | (a far) | 73 | 185,600 | 38, 37, 38 | 112,000, 111,200, 92,800 |
    | (b) | 76 | 185,600 | 60, 64, 44 | 160,800, 161,600, 121,600 |
    | marked | 36 | 103,200 | 56, 76, 31 | 164,800, 214,400, 82,400 |
    | pressed | 17 | 47,200 | 53, 32, 0 | 145,600, 85,600, 0 |
    | (d) | 74 | 181,600 | 54, 71, 51 | 158,400, 198,400, 129,600 |

    A whole node is 3,200 triangles and a quarter 800. The baseline's
    counts hold the samplers too, the same at every scene: sixteen for
    the object program, six for the sun's depth program. And the frame's
    time, the medians of four `measure_render {"seconds": 2}` at each
    held scene, GPU then CPU, in milliseconds: on E57's build (a) 5.43 to
    5.45 and 6.09 to 6.14, (a far) 5.40 to 5.42 and 6.17 to 6.22, (b)
    3.91 to 3.93 and 7.29 to 7.34, marked 5.43 to 5.45 and 6.11 to 6.16,
    pressed 4.89 to 4.90 and 6.82 to 6.86, (d) 5.43 and 6.12 to 6.16; on
    E0's (a) 5.45 to 5.46 and 6.09 to 6.13, (a far) 5.43 to 5.44 and 6.15
    to 6.19, (b) 3.97 to 3.98 and 7.23 to 7.27, marked 5.46 to 5.47 and
    6.08 to 6.12, pressed 4.93 and 6.78 to 6.82, (d) 5.44 to 5.46 and
    6.07 to 6.11; and E0's again in another process of the same build,
    (a) 5.47 to 5.50 and 6.32 to 6.41, (b) 4.02 to 4.05 and 7.50 to 7.55,
    pressed 4.94 to 4.96 and 7.05 to 7.13. The two builds were measured
    minutes apart and not in alternating pairs, and one build's two
    processes lie as far apart as the two builds: these milliseconds say
    only that nothing large moved.
  - **Cities** does not build in this editor, nor would it have in
    E57's: its checkout (`59a28d8`, a copy of it opened by path) compiles
    32 of its 35 files, and the other three stop at `CitiesGame::DrawHud`
    overriding nothing and at `BendGUI.h`, both gone from a game's reach
    since 2026-11-08 (game-ui.md M4 and D8). Nothing of E0 is in what
    they name. So "Cities compiles", this plan's Acceptance, is no gate
    of any stage of E58 and is not tried again; what a stage adds to a
    header a game reads stays additive, with a default, so that Cities
    is no worse for it.
  - **Not exercised:** a failed link on a driver that fails one by
    itself (it was made to fail here), and the object program made to
    fail in the engine after `GLProgram`'s mend (the mended file was run
    beside the engine for that); a driver that holds a stage to sixteen
    textures; a second heightfield in a scene (the counts add them up);
    `/RTC` under another toolset than 14.44. Not run on a Mac.
  - **Left**, each a piece of work of its own to propose to the user and
    none of them E58's. `SkinningPass` compiles its stages through
    `GLProgram` and links them itself, its transform feedback's outputs
    named in between: a link of it that fails is logged under its own
    name, the first 512 bytes, and named in no list. Eight older answers
    to a refused program (the puffs', the post pass's, the mirage's, the
    ambient occlusion's, the window painter's, the sky's in `DrawSky`,
    and on a Mac alone the path tracer's and the frame interpolation's)
    test the name `LinkProgram` returns against 0, which a refused
    program's is not: the lines the first four have to say that their
    programs did not link, and what each of the eight falls back to,
    never run, and only `failedPrograms` and `GLProgram`'s lines tell of
    them. And `set_window_size` on Windows makes the window 31 points
    higher than it is asked for (asked 1280 by 751 it becomes 1280 by
    782).
- **E1: a ground layer's two chunk tables in one texture** (no ABI
  change; the picture equal to the bit).
  - **One texture.** A layer's GPU copy kept two `R16UI` textures, a
    texel a chunk each: which chunk is Full, Bare or in which slot of
    its texels (unit 13, read by both stages of the object program and
    by the sun's depth program), and in which slot a chunk keeps its
    marks (unit 4, read by the object program's fragment stage alone).
    They are one `RG16UI` texture on unit 13: a chunk's entry is the
    first number of its texel and its marks' slot the second
    (`CachedGroundLayer::chunkTexture`, both numbers of every chunk kept
    beside it in `chunkEntries`). `MakeGroundLayer` fills the first of
    every chunk and `MakeGroundLayerMarks` the second, before the
    texture is made of the two; `UpdateGroundLayerChunk` and
    `UpdateGroundLayerMarks` each write their own and send the pair. The
    fragment stage reads a mark's slot as the second number of
    `u_groundLayerChunks`; the three readers of the first, and the depth
    program, are as they were. `u_groundLayerMarkChunks`, its unit, its
    texture and their bind, unbind and release are gone.
  - **Why.** The object program read sixteen textures, all that GL 3.3
    promises a stage, and the window is one more: E4 puts it on unit 4.
    From here to E4 the object program reads fifteen.
  - **Verified** in the worktree's editor on Windows (build 1214's
    number, RTX 5080, `GL_VERSION 3.3.0 NVIDIA 621.24`), the game Sands'
    copy at `4342e1e`. **The build before**, E0's as committed, shot
    once more before anything was changed: the six scenes the
    baseline's files to the byte, and its counts. **Equal to the bit:**
    E1's build against the baseline at all six scenes, `pixels-debug.py
    diff --threshold 0`: 0 pixels differ, largest difference 0, the
    files the same bytes; each scene set up a second time, the same
    bytes again. **The counts:** of the 46 numbers counted at each
    scene one differs, the object program's samplers, 16 to 15. The
    heightfield's nodes and triangles in the picture and in each
    cascade are the baseline's, and so are the game's own of its layer
    (`game_state`'s `layer`): at the pressed patch 19 chunks with marks
    written, 20 cut and 2 pressed by tracks; at the marked patch 1 and
    1. **The samplers:** `game.render.samplers` with Sands in and the
    six scenes shot, twenty-five programs: fifteen for the object
    program, the one count that differs from the build before's list,
    six for the sun's depth program, none over sixteen; `failedPrograms`
    empty at Home, with Sands in, after the scenes and at the end; no
    `[GLProgram]` line and no error in the log's 8,585 lines, eighteen
    set-ups of a scene in. **Unit 4**, by a check that is not committed
    (every program's active samplers logged with the unit each reads,
    `glGetUniformiv`): on E0's build the object program's sixteen,
    `u_groundLayerMarkChunks` on 4; on E1's its fifteen, on units 0 to
    3 and 5 to 15; the depth program's six on 2, 3, 6, 13, 14 and 15 on
    both; and no texture bound on unit 4 as a frame begins. **A copy
    made anew**, by the same check. The six scenes make a layer's copy
    at the game's first frame, with no chunk cut and no mark in it (no
    slot given, as logged), and feed it a change at a time from there:
    no scene fills both numbers of a marked chunk at once. So at the
    held frame of (b), of the marked and of the pressed patch every
    copy was let go and made anew, twice (20 chunks given a slot of
    texels and 13 a slot of marks; 1 and 1; 20 and 19): the same picture
    to the bit each time, on E0's build with the same check in it and
    on E1's. **What the pictures read:** one `set_raster_debug` switch
    thrown at each held frame of E1's build changes the pixels it
    changed on E0's, every number of E0's table but the ambient
    occlusion's, which never stands still: `groundMarks` 0, 0, 155,397,
    143,187, 539,683, 0. **Sands' copy** compiled whole in E1's editor,
    71 of 71 files with none kept (`SceneRenderer.h` is one of the
    SDK's headers). **`measure_render`**, the medians of four sets of
    two seconds at each held scene, GPU then CPU, in milliseconds, E0's
    build and twenty minutes later E1's, each in an editor process of
    its own: (a) 5.51 to 5.52 and 5.96 to 6.01, then 5.51 and 6.00 to
    6.01; (a far) 5.49 to 5.51 and 5.99 to 6.10, then 5.49 to 5.50 and
    6.04 to 6.07; (b) 4.06 to 4.07 and 7.04 to 7.08, then 3.99 to 4.02
    and 7.11 to 7.18; marked 5.51 to 5.52 and 5.97 to 6.03, then 5.51
    to 5.52 and 6.01 to 6.03; pressed 4.98 to 5.00 and 6.69 to 6.75,
    then 4.98 to 4.99 and 6.73 to 6.76; (d) 5.51 and 5.97 to 6.01, then
    5.49 to 5.50 and 6.03 to 6.05; no frame over 33 ms in any set. Not
    alternating pairs: as at E0, they say only that nothing large
    moved. **After its review** (2026-11-18: three readers, five
    findings on three things, none of them serious, and a mend of one
    comment and of these words). The comment over the marks' unit in
    `SceneRenderer.cpp` now says only what lasts: it had gone on to say
    that the object program reads nothing from unit 4, which is so until
    E4 and no longer. The mended tree was built with both players linked
    again (*Left*, below) and every gate run on that build. The six
    scenes the baseline's files to the byte, and each set up a second
    time the same; of the 46 numbers counted at each scene the object
    program's samplers alone differ, 16 to 15, and the game's own of its
    layer are the baseline's (at the pressed patch 19 chunks with marks
    written, 20 cut and 2 pressed by tracks); `game.render.samplers`
    fifteen for the object program and six for the sun's depth program,
    of twenty-five programs none over sixteen; `failedPrograms` empty at
    Home, with Sands in, after the scenes and at the end, with no
    `[GLProgram]` line and no error in the log's 8,581 lines, eighteen
    set-ups of a scene in; Sands' copy compiled whole, 71 of 71 files
    with none kept; one switch thrown at each held frame changes the
    pixels it changed before the mend, every number but the ambient
    occlusion's; and `measure_render` as above, in a third process: (a)
    5.50 to 5.52 and 5.96 to 6.00, (a far) 5.48 to 5.49 and 6.09 to
    6.11, (b) 4.01 to 4.04 and 7.12 to 7.19, marked 5.51 to 5.53 and
    5.97 to 6.03, pressed 4.99 to 5.00 and 6.65 to 6.68, (d) 5.51 to
    5.52 and 5.97 to 6.00, no frame over 33 ms. Unit 4 by reading this
    time: no source file names the table, its unit or its uniform, the
    one unit numbered 4 left is the path tracer's composite's, and each
    of the four runtimes the bundle carries holds the fragment stage's
    two reads of a mark's slot from `u_groundLayerChunks` and no uniform
    of the table's own. The check that is not committed (the units as
    the driver answers them, a copy made anew) was not made again: the
    mend changed a comment and no code. **By its verifier**, who neither
    built nor mended it, before the commit. First that check, made again
    after all, on the mended tree: as the driver answers them the object
    program's fifteen samplers are on units 0 to 3 and 5 to 15 and the
    depth program's six on 2, 3, 6, 13, 14 and 15, no sampler of any
    program reads unit 4 and no texture is bound there as a frame
    begins; and at the held frame of (b), of the marked and of the
    pressed patch every copy let go and made anew, twice (20 and 13, 1
    and 1, 20 and 19 chunks given a slot), drew the same picture to the
    bit each time. Then, the check out of the tree again and the tree
    the mended one to the byte, it was built once more, its three
    changed source files and what includes them compiled anew (five
    files a runtime, no warning) and both players linked again, and
    every gate run on that build. The six scenes the baseline's files to
    the byte, each set up twice more and the same picture; of the 46
    numbers counted at each the object program's samplers alone differ,
    16 to 15, and the game's own of its layer are the baseline's (at the
    pressed patch 19 chunks with marks written, 20 cut and 2 pressed by
    tracks); `game.render.samplers` fifteen and six, of twenty-five
    programs none over sixteen and none but the object program's moved
    from E0's list; `failedPrograms` empty at Home, with Sands in, after
    the scenes and at the end, with no `[GLProgram]` line and no error
    in the log's 8,585 lines, eighteen set-ups of a scene in; Sands'
    copy compiled whole, 71 of 71 files with none kept; one switch
    thrown at each held frame changes the pixels it changed on E0's
    build, every number but the ambient occlusion's; each of the four
    runtimes the bundle carries with the two reads of the chunks' second
    number and none with the table's own uniform or the check; and
    `measure_render` in a fourth process: (a) 5.49 to 5.52 and 5.92 to
    6.03, (a far) 5.47 to 5.48 and 6.09 to 6.13, (b) 4.01 to 4.07 and
    7.00 to 7.19, marked 5.50 to 5.52 and 5.96 to 6.06, pressed 5.00 to
    5.01 and 6.60 to 6.67, (d) 5.50 to 5.52 and 5.94 to 5.99, no frame
    over 33 ms.
  - **Not exercised:** a layer that has no marks (the second number of
    its chunks stays 0 and nothing reads it; Sands' layer has them); a
    layer whose copy is first made with marks in it, outside the check
    that is not committed; a second layer in a frame; a traced frame,
    which is a Mac's alone (its composite reads its real-time picture
    from unit 4, a rectangle texture, and the object pass no longer
    binds or unbinds a texture there). Not run on a Mac.
  - **Left as it is:** three sentences that say every texture unit of
    the object program's is taken. SCENE-OBJECTS.md's "Ground layers"
    says so of why a layer's lines are handed over as uniforms ("since
    every texture unit it has is taken"); `GroundLayer.h`, a header a
    game reads, gives the lines' window the same reason over
    `LineWindowCells` ("every texture unit it has being taken"); and
    `SceneRenderer.cpp`, over `kObjectCloudPatternUnit`, calls the
    clouds' pattern's unit the object program's "sixteenth". From E1 to
    E4 the program reads fifteen of its sixteen, and the one to spare is
    the window's from E4: the three stand as they are and are true again
    there, where E4 reads each again as it gives the unit to the window.
  - **Left**, a piece of work of its own to propose to the user and not
    E58's, found by this stage's review in the stage's own bundle: on
    Windows a player the editor's bundle carries keeps the runtime of
    the last build that linked that player. The runtime is copied beside
    a player by the player's own `POST_BUILD` (`GhostPlayer`, in the
    engine's CMakeLists), which runs when `GhostPlayer.exe` is linked
    and at no other time; and the player is linked again when the
    runtime's import library changes, not when its DLL alone does. So a
    change inside the runtime that leaves the import library as it was
    links no player again, and the editor's build then copies the
    players' folders into the bundle as they stand. In the build the
    builder's gates ran in, the editor's runtime and the development
    runtime were E1's, the Debug player's was that of the build with the
    check that is not committed in it, and the Release player's, the one
    a shipping Windows export copies, was E0's, reading the two tables.
    No gate of E1 reads a player: each ran in the editor, and a
    development export puts the development runtime in place of the
    player's. But a shipping export taken from an editor built that way
    runs a runtime older than the SDK its module was compiled against,
    and while the ABI number stands nothing refuses it. For the mend's
    build both `GhostPlayer.exe` were taken out of the build tree first,
    so that both linked again: the four runtimes the bundle carries are
    then this tree's, each with the fragment stage's reads of the
    chunks' second number and none with the table's own uniform or the
    check. Until the copy is a step of its own that depends on the
    runtime's file, a stage that tries a player or a shipping export
    builds that way, or looks at the player's DLL first. Not looked at
    on a Mac.
- **E2: a node in sixteenths** (no ABI change; the picture equal to the
  bit).
  - **The patch.** Every node is drawn with one grid of 40 by 40 quads,
    whose indices were laid a quarter of the grid after another, so that
    a quarter of a node, drawn where a child is chosen from in another
    quarter's place, is a quarter of the range. They are laid a
    sixteenth of the grid after another now, ten quads by ten, the four
    of a quarter together (`MakeHeightfieldPatch`): sixteenth k is
    indices 600 k to 600 (k + 1), quarter q still 2,400 q to 2,400 (q +
    1), and all 9,600 are every quad once, the triangles they were in
    another order. The quarters, and a quarter's sixteenths, are each
    counted along X and then along Z. `HeightfieldGlsl::PatchQuads` is
    asserted a multiple of four.
  - **The parts.** `HeightfieldNode::quarter` is `part`: -1 all of the
    node, 0 to 3 a quarter, 4 to 19 a sixteenth (4, and four times its
    quarter, and which of that quarter's four). `DrawHeightfieldNodes`
    draws a pass's nodes in a group for each part, one instanced call a
    group, the whole ones and then a quarter after another and a
    sixteenth after another: 21 groups at the most where there were 5. A
    group the list holds no node for is not looked for, so a frame in
    which nothing is split reads the list at most once more than it did.
    A whole node is 3,200 triangles, a quarter 800, a sixteenth 200;
    `get_state`'s counts take every part drawn as a node, as they took a
    quarter.
  - **The split.** `SplitHeightfieldNodes` is handed a pass's list and a
    list of fine nodes (`HeightfieldFineNode`: the node of the detail's
    own level a fine node lies in, by its corner, and which of that
    node's sixteen it is along X and Z, with what E4 will draw it by). A
    node that holds one, which the list has whole, is left as the parts
    of it that hold none: a quarter with no fine node in it as a
    quarter, and of a quarter that holds one each sixteenth that is not
    a fine node. A part's box is the node's, cut to the part's square
    and grown toward +X and +Z by the half detail sample a node's grid
    stands over from its corner (E22: 5 cm in Sands), so that it reaches
    as far as the part draws: a pass leaves a part out by its box. Its
    heights are the node's, which are its level 0 node's alone (in Sands
    a chunk of 32 m), joined with those of every level 0 node within two
    of the node's quads of where the part's points stand: on that node's
    side a part's last column and row stand on the next node's ground,
    and the vertex stage reads a point's height from the detail round it
    (Catmull-Rom's sixteen samples and, for a point sliding onto the
    next level, that level's spread). A part whose corner is off the
    heightfield is left out, as a child that is not there is. No frame
    makes a fine node and nothing calls the split: both are E4's, with
    the fine nodes' own group in the draw.
  - **Why.** E4 draws a 1 m tile of the fine window as one more node of
    this patch, a quad 2.5 cm, in the place of a sixteenth of the 4 m
    node over it: that node has to be drawn round it, in parts as small
    as the tile.
  - **Verified** in the worktree's editor on Windows (build 1214's
    number, RTX 5080, `GL_VERSION 3.3.0 NVIDIA 621.24`), the game Sands'
    copy at `4342e1e`. **The build before**, E1's as committed, shot
    once more before anything was changed: the six scenes the baseline's
    files to the byte, and its counts. **Equal to the bit:** E2's build
    against E1's at all six scenes, `pixels-debug.py diff --threshold
    0`: 0 pixels differ, largest difference 0, the files the same bytes;
    each scene set up twice more, the same picture. **The counts:** all
    46 numbers counted at each scene are E1's, the file that holds them
    the same bytes: the heightfield's nodes and triangles in the picture
    and in each cascade as E0 counted them (the table above), fifteen
    textures for the object program and six for the sun's depth program.
    `game.render.samplers` with Sands in and the six scenes shot:
    twenty-five programs, none over sixteen and none moved from E1's
    list; `failedPrograms` empty at Home, with Sands in, after the
    scenes and at the end, with no `[GLProgram]` line and no error in
    the log's 8,581 lines, eighteen set-ups of a scene in. **What the
    pictures read:** one `set_raster_debug` switch thrown at each held
    frame changes as many pixels as it changed on E1's build, by the
    same largest difference and in the same box, every number of E0's
    table but the ambient occlusion's, which never stands still. That is
    as far as this goes toward saying that the samples' own level and
    the coarser ones, drawn with `heightfieldDetail` off, and the
    cascades cast with `heightfieldsCastAsDrawn` off are drawn as they
    were: the thrown pictures of E1's build were not kept to set beside
    these. **Sands' copy** compiled whole in E2's editor, 71 of 71 files
    with none kept (`SceneRenderer.h` and `HeightfieldGlsl.h` are the
    SDK's). **A made-up split**, by a check that is not committed: while
    a file names a list, `PlaceHeightfields` hands
    `SplitHeightfieldNodes` made-up fine nodes in the node of the finest
    level under the eye, for the picture's list and for the first
    cascade's. No list leaves a node as all sixteen of its sixteenths,
    since a quarter that holds a fine node has a sixteenth that is one
    and is left for it; so the function is handed two lists, the node
    round one sixteenth of each quarter, which leaves the other twelve,
    and a copy of the node round those twelve, which leaves the four,
    standing in for the fine nodes nothing draws yet. With the test
    ground's lanes seen from 6.5 m over the middle of a node, all of it
    in the picture: the node as sixteen sixteenths, whichever sixteenth
    of a quarter was listed (four lists), 0 pixels from the picture with
    nothing split, the picture's nodes 15 to 30, its triangles 48,000 as
    before, the first cascade's nodes 55 to 70 and its triangles as
    before; as its four quarters (a quarter's four listed, four lists) 0
    pixels and three nodes more; as three quarters and four sixteenths
    (one sixteenth listed, sixteen lists) 0 pixels and six more. That
    the picture reads what the parts draw: with one sixteenth left out,
    each of the sixteen in turn, 9,228 to 15,424 pixels differ, fourteen
    nodes more and 200 triangles fewer, and the sixteen holes lie across
    and down the picture as their sixteenths lie along X and Z; with the
    node left out, 151,172 pixels. And at the six scenes, the eye on the
    ground, where parts of the node behind the eye are culled: 0 pixels
    from the scene's own picture, which is the baseline's, for each of
    six lists a scene, the picture's nodes up by none to ten and its
    triangles down by as many as 2,600 (thirteen of the sixteen culled
    at (a)), the first cascade's nodes up by fifteen, three and six with
    its triangles as before. **The order's price**, by a second check
    that is not committed: the indices as E1 laid them kept in a buffer
    of their own and drawn from while a file says so, the two orders
    timed in turn in one process, five alternating pairs of
    `measure_render {"seconds": 2}` at each held scene. The picture is
    the same to the bit either way at all six. E2's order less E1's, the
    median of a scene's five differences, at (a), (a far), (b), marked,
    pressed and (d): +0.02, +0.02, -0.05, -0.01, +0.01 and +0.04 ms on
    the GPU and -0.07, -0.12, -0.03, +0.08, -0.01 and +0.03 ms on the
    CPU, a pair's own difference within 0.08 ms on the GPU and 0.24 on
    the CPU; but at (b), where the frame held 120 a second in some sets
    and not in others whichever the order, 3.9 ms of GPU against 6.3.
    **`measure_render`**, the medians of four sets of two seconds at
    each held scene, GPU then CPU, in milliseconds, E2's build: (a) 5.15
    to 5.16 and 6.35 to 6.37, (a far) 5.14 to 5.15 and 6.42 to 6.44, (b)
    6.15 to 6.22 and 7.52 to 7.56, marked 5.13 to 5.14 and 6.33 to 6.37,
    pressed 4.66 to 4.74 and 6.91 to 7.08, (d) 5.13 to 5.15 and 6.33 to
    6.38; no frame over 33 ms, and at (b) a frame every 11.1 ms where
    every other scene held 8.33. They are not E1's numbers of two hours
    before (5.5 and 6.0 at (a), 4.0 and 7.1 at (b)) and say nothing
    against them: the machine was in use that evening. E1's own build,
    measured again before anything was changed, gave 5.39 to 7.26 and
    6.05 to 7.00 at (a), a frame every 8.34 to 10.87 ms, and 6.12 to
    6.44 and 7.65 to 8.66 at (b); and E1's order of the indices timed in
    E2's process, above, gives E2's numbers. **After its review**
    (2026-11-18: three readers, seven findings, one of them serious, and
    a mend of the split's boxes, of two names and three comments, and of
    these words). The serious one is the split's: a part's box was the
    node's cut to the part's square, and a part draws half a detail
    sample further toward +X and +Z, so a part left out of a pass by its
    box while that strip was in the picture left ground undrawn that the
    node, whole, drew. No frame splits, so no picture E2 draws was
    wrong: it is what E4 would have begun with. Seen first on the tree
    as it was built, by the check that is not committed: on the test
    ground, the eye 59.5 degrees down and looking along +Z, walked 7 cm
    a centimetre a step, the node under the eye as sixteen sixteenths
    against the node whole: 23,423, 18,505, 12,348 and 6,179 pixels of
    the colour behind the ground along the picture's lowest rows at four
    of the eight places, eight of the sixteen parts drawn where twelve
    reach into the picture; and of 80 poses drawn from a seed, anywhere
    on the test ground with the eye 25 to 60 degrees down, three with 3,
    138 and 285 pixels undrawn at the picture's rim. Mended, a part's
    box reaches as far as the part draws, and on that tree the same walk
    is 0 pixels at all eight places and the same 80 poses 0 at every one
    (at three of them one pixel of the HUD's map differed by a level
    under the sweep's shorter wait, as at two of the three on the tree
    as built: 0 with the full wait), as are 70 more on the test ground
    and 50 on untouched dunes, where a node's box is metres tall, each
    with a list drawn with its pose (sixteen sixteenths, four quarters,
    or three quarters and four sixteenths). The made-up split above, run
    again whole on the mended tree, gave its numbers again: from over
    the node 0 pixels for all 24 lists, with fifteen, three and six
    nodes more, and the sixteen holes and the node left out as before;
    at the six scenes 0 pixels for each of six lists, the counts those
    above. The other six findings: two comments in `SceneRenderer.h`
    said that no frame makes a fine node or splits yet, which E4 ends,
    and stop now at what lasts; the comment over the parts' numbers says
    that the split leaves a quarter too; two names said "a" where the
    file's others say `Per`; the loop over a node's two attributes calls
    its variable `column`, `part` being the member's word now; and two
    things were these words' to say, under *Not exercised* (a
    heightfield that is not opaque) and under *Left* (the fault of a
    node's own box, which the builder had read and not seen). The mended
    tree, the check out of it, was built with both players linked again
    and every gate run on that build: the six scenes the baseline's
    files to the byte, each set up twice more and the same picture; all
    46 numbers counted at each E1's, the file that holds them the same
    bytes; `game.render.samplers` fifteen and six, of twenty-five
    programs none over sixteen and none moved from E1's list;
    `failedPrograms` empty at Home, after the scenes and at the end,
    with no `[GLProgram]` line and no error in the log's 9,078 lines,
    nineteen set-ups of a scene in; Sands' copy compiled whole, 71 of 71
    files with none kept; one switch thrown at each held frame changes
    the pixels it changed on E1's build, every number but the ambient
    occlusion's; the four runtimes the bundle carries that build's, none
    with the check; and `measure_render` in another process, two hours
    on: (a) 5.34 to 5.36 and 6.27 to 6.29, (a far) 5.34 to 5.36 and 6.25
    to 6.34, (b) 5.95 to 6.24 and 7.32 to 7.69, marked 5.31 to 5.33 and
    6.23 to 6.36, pressed 4.97 to 7.04 and 7.10 to 7.27, (d) 5.19 to
    5.29 and 6.27 to 6.41; no frame over 33 ms, a frame every 10.7 to
    11.0 ms at (b) and every 8.5 to 10.9 at the pressed patch, the
    machine still in use. The order's price was not timed again: of the
    lines a frame runs the mend changes a loop variable's name and no
    more. **After its recheck** (2026-11-19: the mend read by other
    eyes, one finding, not a serious one, and a second mend of the
    split's boxes and of these words). The first mend left a part's
    heights the node's, which are its level 0 node's alone: that node's
    samples with its edges, and its chunk's detail. A part on that
    node's far side has its last column or row on the next node's
    ground, half a detail sample over, and where that ground stands over
    the node's highest or under its lowest the part would be left out of
    a pass by its box with those triangles in the picture, where the
    node, whole and kept by its 4 m box, drew them. No frame splits, so
    no picture E2 draws was wrong, and it was not seen in the engine: by
    the recheck's reading the chunk of the test ground that ends at x
    -32 holds piles of 1.5 and 3 m, so its nodes' boxes are tall. It was
    seen in the recheck's model, which runs the tree's own choice, split
    and view's test and cuts to the view every triangle of a part that
    test leaves out, run again by the mender on the tree as it was. Over
    level ground with a bank a detail sample wide just past a level 0
    node's far side, the eye within 4 m before it and looking across,
    100,000 poses a bank: ground the split leaves undrawn beside the
    whole node's picture in 90 poses, 190 pixels at the most, for a bank
    of 3 cm; in 384, 1,122 at the most, for 10 cm; in 1,176, 15,126 at
    the most, for 30 cm; over a plane rising 20 degrees toward +X in 67,
    365 at the most; over dunes in one, 6 pixels; and of 20,000 pictures
    from anywhere, in none over level ground or dunes and in 5 at the
    most over the plane. One of those poses was worked out again by
    hand: the part left out by the picture's lower edge, 7,971 pixels of
    the bank's foot in the picture. Reading the vertex stage for what
    else a point's height is read from found the same toward -X and -Z:
    Catmull-Rom reads the sixteen detail samples round a point, and a
    point sliding onto the next level reads that level's spread, a
    sample either way, so a point of a part's first column on its level
    0 node's near side, slid whole, takes a quarter of its height from
    the node before. A second model reads every point of a part as the
    vertex stage does, from texels that each lie somewhere between their
    own level 0 node's lowest and highest, every such node a terrace of
    its own: on the tree as it was, the 7,287 of 51,473 parts with a
    side on their level 0 node's side each read a node whose heights
    their box did not hold, and 253,674 of 21.9 million points stood
    outside their box's heights, 134,698 of them on the next node's
    ground and 118,976 on their own, reading another's, by as much as
    0.52 m of a 2.4 m step. Mended, a part's heights are the node's
    joined with those of every level 0 node within two of the node's
    quads of where its points stand. On that tree both models find
    nothing: no picture with ground undrawn beside the whole node's in
    any row, the hand-worked pose's part drawn, no read of a node whose
    heights the box does not hold and no point outside its box among
    100.8 million. The first mend's harness, its rule for a part's box
    given those heights a level 0 node at a time, holds the split to it
    in 7,463,188 checks, of which the tree as it was fails 84,429. In
    the engine, by the check that is not committed, on the mended tree:
    from over the node 0 pixels for all 24 lists, with fifteen, three
    and six nodes more and the sixteen holes as before, line for line
    what the first mend's tree printed; the review's walk, whose node
    lies on the chunk's side at x -32, 0 pixels at all eight places,
    with one part more drawn at one of them than before (eight nodes
    more where there were seven); at the six scenes 0 pixels for each of
    six lists, the counts those above. The 200 poses swept on the first
    mend's tree were not shot again: a part's box holds all that it
    held, so a part drawn then is drawn now. The tree, the check out of
    it, was built with both players linked again and every gate run on
    that build: the six scenes the baseline's files to the byte; all 46
    numbers counted at each E1's, the file that holds them the same
    bytes; `game.render.samplers` fifteen and six, of twenty-five
    programs none over sixteen and none moved from E1's list;
    `failedPrograms` empty at Home, after the scenes and at the end,
    with no `[GLProgram]` line and no error in the log's 8,590 lines;
    Sands' copy compiled whole, 71 of 71 files with none kept; one
    switch thrown at each held frame changes the pixels it changed on
    E1's build, every number but the ambient occlusion's; the four
    runtimes the bundle carries that build's, none with the check; and
    `measure_render`: (a) 5.25 to 5.26 and 6.26 to 6.28, (a far) 5.25 to
    5.26 and 6.33 to 6.37, (b) 3.77 to 3.83 and 7.37 to 7.45, marked
    5.22 to 5.23 and 6.26 to 6.27, pressed 4.77 to 4.80 and 6.90 to
    6.94, (d) 5.24 to 5.31 and 6.18 to 6.29; no frame over 33 ms, and a
    frame every 8.33 to 8.36 ms at all six, (b) holding 120 a second
    this time. **By its verifier**, who neither built nor mended it,
    before the commit. First the check that is not committed, put into
    the tree as it stands and built once more: from over the node 0
    pixels for all 24 lists, the node as sixteen sixteenths fifteen
    nodes more in the picture (15 to 30) and in the first cascade (55 to
    70) with the triangles of both as before, three and six more for the
    other lists, the sixteen holes in their places and the node left out
    as before; at the six scenes each scene's own picture the baseline's
    and 0 pixels for each of six lists; the review's walk 0 pixels at
    all eight places, eight nodes more at the seventh. At the walk's
    fifth place a second picture of the node whole differed from the
    first in one pixel by one level: with nothing split one picture in
    61 of that held frame does, so a held frame can flicker by a pixel
    there whatever is split, which was not looked into. Then the three
    programs on the CPU, made anew from the tree: the harness 7,463,188
    checks and none wrong, under the Debug editor's flags and at `/O2`,
    and both models nothing in any row. Then, the check out of the tree
    again and the tree's diff the bytes it was, both players were taken
    out of the build tree, the tree built once more (no warning; the
    four runtimes the bundle carries that build's, none with the check)
    and every gate run on that build. The six scenes the baseline's
    files to the byte; all 46 numbers counted at each E1's, the file
    that holds them the same bytes; `game.render.samplers` fifteen and
    six, of twenty-five programs none over sixteen and none moved from
    E1's list; `failedPrograms` empty at Home, with Sands in, after the
    scenes and at the end, with no `[GLProgram]` line and no error in
    the log's 8,585 lines, eighteen set-ups of a scene in; Sands' copy
    compiled whole, 71 of 71 files with none kept; one switch thrown at
    each held frame changes the pixels it changed on E1's build, every
    number but the ambient occlusion's; and `measure_render` in another
    process: (a) 5.38 to 5.45 and 5.97 to 6.46, (a far) 5.28 to 5.40 and
    6.10 to 6.58, (b) 6.38 to 6.46 and 7.33 to 7.72, marked 5.35 to 5.39
    and 6.32 to 6.53, pressed 5.28 to 7.34 and 6.74 to 7.25, (d) 5.35 to
    5.38 and 6.24 to 6.47; no frame over 33 ms, a frame every 11.1 ms at
    (b) and every 8.8 to 11.1 at the pressed patch, the machine in use.
    E1's build was not run again: it is the baseline's files, which the
    builder's shoot of it before anything was changed is to the byte.
  - **Not exercised:** a split by fine nodes a frame chose, which none
    does before E4; two nodes split in one list; a node at the
    heightfield's far side, whose parts off the heightfield are left out
    (read, not run: the node under the eye was never one); a part on its
    level 0 node's side beside ground that stands outside that node's
    heights (on the CPU alone, as *Verified* says after its recheck); a
    second heightfield in a scene; a heightfield whose MeshRenderer has
    an opacity under 1, which is still drawn in the opaque pass, blended
    unless the scene has ambient occlusion, in the order of a node's
    triangles: that order is another now, so where such ground lies over
    itself on screen within one node its pixels need not be E1's (read,
    not run: no game has such a ground, and Sands' is opaque under
    ambient occlusion); a traced frame, which is a Mac's alone. Not run
    on a Mac: nothing of the GLSL changed, and the draws are the
    instanced ranges of one index buffer they were.
  - **Left as it is:** the fine nodes' own group in
    `DrawHeightfieldNodes`, which the build spec counts with these (22
    groups): it is E4's, with what draws a fine node.
  - **Left**, a piece of work of its own to propose to the user and not
    E58's, older than E58 and seen by this stage's review in the game's
    own pictures: a node's box does not hold all that the node draws.
    With detail a node's grid stands half a detail sample over from its
    corner (E22: 5 cm in Sands) and its box (`boxOf`, in
    `ChooseHeightfieldNodes`) stops at its square, so a node left out of
    a pass by its box while the strip past its +X or +Z side is in the
    picture leaves that ground undrawn, with nothing split, as it has
    since the grid was stood over. Seen on this stage's build before its
    mend and after it: on the test ground, the player at x -17.5 looking
    along +Z, 59.5 degrees down, walked across z -56 a centimetre a
    step: the nodes drawn go from 5 to 3, and for three centimetres a
    band of the colour behind the ground stands along the picture's
    bottom, 4,285, then 2,532, then 1,029 pixels, twelve rows high at
    the first. The review that found it has more: a notch at a node's
    corner at a slant, a wedge of 460 pixels at the picture's right rim
    from an ordinary pose (the eye 43.5 degrees down; 461 when shot
    again on the mended build), and a model of the choice, the view's
    test and the vertex stage's half sample that leaves ten pixels or
    more undrawn at the rim in 0.5 to 1.9 % of pictures over level
    ground. The split's parts are mended here, since E2 makes them and a
    part's box does nothing but keep it in a pass or out of one. A
    node's is not: its box also chooses the levels (`isNear`), so moving
    it can move which nodes are chosen, and the baseline's counts with
    them. Its mend is a box for the view's test apart from the choice's,
    and that box should hold, as a part's does since this stage's
    recheck, the heights of every level 0 node the node is drawn from: a
    box's are its own level 0 node's alone, and on that node's sides the
    node's points stand on the next one's ground or read it (seen in the
    recheck's models and not in the engine: of 7,652 nodes of the finest
    level left whole round the sides of level 0 nodes that are each a
    terrace of its own, 426,932 points stood outside their box's
    heights). Until then a part's box holds more than its node's would,
    so a split node can draw ground that the node, whole, leaves
    undrawn, and in those models never less; and on Sands' test ground,
    where a chunk ends at x -32, a node on that side, whole, holds the
    next chunk's ground only while its own chunk stands as tall. No box,
    a node's or a part's, holds what a ground layer's round edge (E57)
    makes of a finest point's height, which is drawn within half the
    layer's depth of where the layer's sides begin, whatever the
    ground's own heights there (read, not seen). And E4's gate, no pixel
    of the sky's colour under the horizon, can trip at a node that is
    not split, on something that is not E4's.
- **E3: the window on the CPU** (module ABI 142 on its branch, 143 at
  its merge with master's 141; nothing reads the
  window but `HeightAt`, and the picture is equal to the bit).
  - **The window.** `HeightfieldSpec` gains `fineWindowSamples` (0,
    none; else a power of two from 512 to 4,096, and it needs detail)
    and, for the nodes E4 draws, `fineReachMetres` and `mostFineNodes`.
    A fine sample is a quarter of a detail sample across and has its
    place across the heightfield, counted from the origin as the
    detail's are: the window keeps sample (X, Z) at `(Z & (N - 1)) * N +
    (X & (N - 1))`, a torus laid over the world, so that it follows the
    camera without a sample moving. Beside the heights it keeps a share
    and a written flag a detail sample, and for each square of 64
    samples how many of its detail samples have a share and how many are
    written, whether it is wanted, and what changed in it. For Sands'
    2,048 samples of 2.5 cm that is 8.4 MB of heights, 0.5 MB of shares
    and flags and 2.8 MB of the texture's coarse levels, made once with
    the heightfield. `Problem` refuses a window that is no power of two
    from 512 to 4,096, one without detail, and one too small for its
    nodes: a window reaches half its side less a rim of 136 samples and
    is whole within eight tenths of that (22.2 m and 17.76 m for 2,048
    samples), and its nodes may reach that less a tile, so 512 samples
    (3 m) with a reach of 5 m is refused and 1,024 (9.4 m) is not.
  - **Following the camera.** `FocusOn`, which the renderer calls with
    the drawn camera's place every raster frame, begins with
    `FocusFineOn`, before the detail's own early return; a game calls
    `FocusFineOn` itself only at a jump, since `FocusOn` would choose
    the detail's chunks again round a point that is not the camera's.
    Within 64 samples of the window's middle nothing happens. Past that
    the window moves a square at a time: the strip that left is let go
    by its own samples (shares, flags, heights, its squares' counts,
    coarse texels and changed boxes, and each tile's count: a tile is
    counted off the sample that left, never off the one that came in at
    its place in the torus, which belongs to another tile), its squares
    are listed as cleared, and the squares of the strip that came in are
    wanted where they lie on the heightfield; what of that strip lies
    past the heightfield's sides, within two samples of them, is noted
    where a share is near (the bake, below). A whole side off it is a
    jump: everything cleared and all of it wanted. `TakeWantedFine`
    hands wanted squares out nearest the last focus first, 16 by 16
    detail samples each; `WantFineAgain` wants the squares a rectangle
    touches again; `ClearFine` empties the window.
  - **A write, and what it notes.** `WriteFine` takes a rectangle of
    detail samples, sixteen heights and a share each, and leaves out
    what lies outside the window or the heightfield; `ReadFine` answers
    the same back, with whether each sample was written. A share is
    drawn, to the bake and to `HeightAt` alike, only where its sample
    and every detail sample within two of it that the window and the
    heightfield hold are written: its ground is smoothed with the ring
    round it, and E6's pixel follows its view ray over the ring past
    that, so nothing is read where nothing was written. What is to be
    baked again is worked out once every share of a call is in place, so
    the order its samples are walked in changes nothing: a share that
    changed, or heights that changed within two of a share, with the
    ring round them; a share that came, or a sample first written within
    two of a share, with the two rings round it. Ground with no share
    within two of it notes nothing, and neither does a write of what the
    window holds already. What is noted is kept as a box a square, never
    a list of joined rectangles, so a frame bakes at the most the
    squares it wrote and their neighbours' edges; a box that holds one
    of the heightfield's outermost detail samples reaches two samples
    past that side with it, where the texels hold the edge's heights
    (the bake, below). `ForgetFine` makes a rectangle unwritten, of no
    share and of no height, and notes the two rings round it where a
    share lay within two; `SetBank` notes every square that holds a
    share; and `RepeatFineChanges`, for a renderer whose copy is new and
    holds nothing, notes every square that holds a written sample and
    makes the levels the bake keeps none. `TakeFineChanges` hands out
    the boxes, the squares cleared and whether every square is.
  - **The bake.** `BakeFine` makes a box's texels for the texture of
    seven levels E4 keeps, four 16-bit numbers a fine sample: its
    height; the height its ground is drawn at at its square's corner of
    least X and Z, times its share; how much of its square stands over
    the bank's foot, times its share; and its detail sample's share as
    drawn. The corner's height is the cubic B-spline of the heights
    there (weights 1, 23, 23, 1 a way over 2,304, summed in whole
    numbers) taken through the bank, and the standing share the spline
    at the sample's middle (1, 4, 1 a way over 36) set against the foot
    over a ramp one and a half times the slope there, no narrower than
    six units. A sample with no share drawn is its height and three
    zeros. The two levels over the first are halved from it, each number
    `(a + b + c + d + 2) / 4`, and the third level, a texel a detail
    sample, is kept; the four over that are halved from what is kept and
    kept in turn, so no level is stale and none is baked twice, and a
    new copy starts them from none, as its texture is. A sample the
    window does not hold is none to the smoothing, never the torus' far
    side. A sample past the heightfield's own side is the nearest sample
    on it, the edge's beyond, as the detail is read there: to the
    smoothing, so that ground with a share on the outermost samples is
    not smoothed against none, and in its own texel, which is that
    height and three zeros. Such texels are kept two detail samples out
    from the side, which is as far as a share's ground is read (the
    spline's two fine samples, and the six E6's pixel follows its view
    ray over): E6's GLSL reads heights off the texture by the torus
    alone, and so reads the edge's on past the side as the bake's own
    sums do. All of the window but its making is
    `HeightfieldFine.cpp`'s, and that file is optimised in every build
    as E0's `GroundLayerStraight.cpp` is: two pragmas under cl.exe's
    `/RTC1`, the `-O2` list elsewhere.
  - **The bank** (`HeightfieldBank`, `SetBank`; not the spec's, since a
    game tunes it): ground whose smoothed height is at or under the foot
    is drawn as the floor, from the top up it is its own, and between
    them it is `floor + (s - floor) (1 - under^2)` with `under = (top -
    s) / (top - foot)`, a crease at the foot and a round shoulder. The
    top is asked first, as the spec's rule and its GLSL have it, so a
    bank whose top is at or under its foot has no shoulder: ground under
    that top is the floor and all of it from the top up its own, also
    under the foot, while how much of it stands is measured at the foot
    still. Its other four numbers (`shadow`, `shade`, `faceShade`,
    `faceGain`) are the light E6 and E7 give it and are only kept.
    `SetFineNodes` keeps a reach and a count for E4's nodes, the spec's
    until a game tunes them.
  - **`HeightAt`** answers the banked ground where a share is drawn
    round the point: the two triangles a quad of the patch is (corner,
    below, right and right, below, across) between the four banked
    corners round it, a sample past the heightfield's side read as the
    nearest on it as the bake reads it, weighed against the detail's
    height by `1 - smoothstep(0.02, 0.98, 1 - share)`, the share read
    between the four detail samples' middles round the point by the rule
    E4's points are to slide by. Everywhere else it is the value it was,
    to the bit: where no detail sample round the point has a share,
    outside the window (never the torus' far side) and with no window.
    `RayHit`, the editor's pick, follows by calling it. Until E4 to E6
    draw the window it is ahead of the picture wherever a game gives a
    share.
  - **The tiles**, for E4's choice of nodes: a tile is 40 fine samples a
    side from the origin, standing half a detail sample over as the
    renderer's grid does, and touches eleven detail samples a way.
    `FineTilePresent` counts those with a share, a sample on a tile's
    side in both tiles and one on a corner in all four;
    `FineTileHeights` gives the heights a tile's ground lies between,
    its detail samples' and its fine samples' that have a share, and
    nothing where a chunk the tile touches keeps no detail.
  - **Why whole.** A game's module is compiled against `Heightfield.h`,
    so everything of the class is in this stage and the module ABI moves
    once, to 142: the spec's three fields, the bank with all seven
    numbers, and the class's fine half, the renderer's part of it too
    (`TakeFineChanges`, `BakeFine`, the tiles), which nothing calls
    before E4.
  - **Parted from the build spec**, each for a thing found while
    building or by the stage's reviews. (1) The bake reads a sample the
    window does not hold as none, where the spec unwraps the torus there
    too: a share on the heightfield's first column was baked across the
    seam while the window's side stood on it, and was never baked again
    once the window reached past the heightfield, where nothing is
    written and so nothing noted (329 numbers of 60 million in the first
    walk against the model). (2) A byte a square says which of the
    renderer's two lists hold it, so that neither grows while nothing
    takes them, which nothing does before E4 while the game has a window
    from G1. (3) A place of the torus that was wanted for a square that
    left is not wanted for one that came in off the heightfield. (4)
    Where the squares' counts say that everything round a box is
    written, the bake and `HeightAt` take the shares as they are: the
    same answers, a count a square in place of 25 flags a sample (the
    bake's short way; *Verified* times both ways). (5) `Problem` has
    words of its own for a reach under 0 and a count outside 0 to 256,
    for which the spec has the rule and no words, and the 256 has a
    name, `MaximumFineNodes`. (6) The banked height is held to what a
    texel can say (a floor under `lowest`), a focus that is no number is
    ignored and one a world away is held to what an `int` counts. (7)
    **Past the heightfield's own side a fine sample is the nearest
    sample on it**, where the spec's 4.2 and 4.5 read the torus, which
    there holds none: the stage's reviews found ground with a share on
    the heightfield's outermost samples smoothed against that none
    (level ground at 2,000 units baked at 1,000 on the first column's
    side, and `HeightAt` 1.5 m under level ground at 6 m on the last),
    and Sands' walker is held only 10 cm inside its field's edge. The
    spec's own aim is that nothing is smoothed against ground that is
    not there, it has a share on the heightfield's side drawn, and the
    engine reads the edge's beyond there everywhere else (`HeightAt`,
    the detail, a tile's heights), so the bake's block and `HeightAt`'s
    read the nearest sample on the heightfield; and the texel of a
    sample past the side holds that height, kept two detail samples out
    (`NoteFineChange`'s reach, `NoteFineBeyond` at a scroll), so that
    E6's GLSL can stay the spec's. The spec's reviewer called such a
    change the lead's to rule: it is this stage's one parting of
    substance, taken by a mender who could not ask, and undoing it is
    those four places and nothing else. (8) `ForgetFine` empties a
    sample's sixteen heights with its flag and its share, and
    `RepeatFineChanges` empties the levels the bake keeps, neither of
    which the spec's 4.1 and 4.2 ask: as first built a forgotten
    sample's height was never sent to a new copy, and after one a level
    above the third was halved from what the copy before had been sent.
    (9) The header's comments are the build spec's own, which say how
    the window is drawn, and one paragraph in the header's head says
    that the renderer's half comes with E58's later stages, that until
    the first of them `HeightAt` is ahead of the picture, and that until
    the last the comments say what those stages build. That paragraph
    goes with E7, and nothing else of `Heightfield.h` waits on a later
    stage (as first built some ten of its sentences said that nothing
    draws the window yet, each to be worded again by the stage that
    ended it, and every such wording moves every game's module key). The
    documents say what holds at this commit: the window is kept and
    `HeightAt` reads it; nothing draws it.
  - **Verified** on Windows (cl.exe 19.44; build 1214's number, RTX
    5080, `GL_VERSION 3.3.0 NVIDIA 621.24`), the game Sands' copy at
    `4342e1e`; every number here is of the tree as the stage's reviews
    left it, each gate run again on it. **By a scratch program beside
    the tree**, not committed: `Heightfield.cpp` and
    `HeightfieldFine.cpp` as they stand, compiled with the Debug tree's
    flags and with the Release tree's (`/O2 /Ob2`), both read from the
    two `build.ninja`, at `/W4` with no warning, beside E2's
    `Heightfield` in a namespace of its own for today's `HeightAt`: 356
    checks, none wrong, either way, and none under AddressSanitizer,
    which had nothing to report. *The bake's table*, the spec's groove
    laid across the torus' seam under a bank of floor 0, foot 30.5 and
    top 60: g 60, 60, 47, 0, 0, 0, 47, 60, 60 and b 65535, 65535, 49370,
    0, 0, 49370, 65535, 65535, 65535 at samples 2 to 10; 30 everywhere g
    0 and b 27306, 31 everywhere g 1 and b 38229; a share's number 257
    times its byte for all 256. *The bank's numbers*, through `HeightAt`
    over level fine ground: a height of 35 drawn at 9.8635, 45.25 at
    33.9375, 55 at 53.4200; steepness 2.0678 at the foot, 2.3789 at 40,
    2.2839 half way, 1.6033 at 55, 1.0000 at the top; 521 level grounds
    within 0.00001 of a unit of the rule. *A bank with no shoulder*
    (floor 0, foot 30, top 20): ground at 15 and 19 is the floor and at
    20, 25, 29 and 31 its own, in the bake and to `HeightAt` alike, its
    standing share the foot's still (none at 25, a third at 29); with
    the top at the foot 29 is the floor and 30 its own. *The bake
    against the rule in doubles*, six banks over 884,736 texels: the
    heights and the shares the rule's own, the banked height never more
    than one off (the bake sums in whole numbers and then works in
    floats, as the spec's own does), the standing share one off at the
    most for a floor at or near the heightfield's lowest, as Sands' is,
    and up to 12 of 65535 off for a bank standing 20,000 units over it,
    where a float keeps 0.002 of a unit. *The torus*: a write at X and
    at X + N lands in the same sixteen places of the heights, the same
    place of the shares and the same texels at all seven levels. *The
    arrays*: all sixteen of the window's lie where the constructor made
    them after three rounds of the window written whole, baked,
    scrolled, forgotten and cleared, a write's marks with room for the
    window whole. *Following*: 258 focuses within 64 samples of the
    middle move nothing; 65 samples on, the corner moves 64, one strip
    of eight squares is cleared and wanted, the strip that came in reads
    unwritten, of no share and of no height (0 of its 2,048 detail
    samples otherwise) and the other 14,336 are as they were; N - 1
    samples on every square leaves and comes in by the scroll's own
    path; N on it is a jump; a window a quarter off the heightfield
    wants only the squares on it (48 of 64); a place a world away and
    back leaves it sound. `FocusOn` 130 m off moves the window and
    changes 46 of 64 chunks' residency; `FocusFineOn` moves the window
    alone. *Wanted squares*: all 64 handed out nearest the focus first,
    each a square of the window; two wanted again handed out again,
    their samples as they were; of 64 wanted and then scrolled 200
    samples on before any is taken, each handed out lies inside the
    window as it then is. *What a write notes* (boxes in detail
    samples): nothing for a first write, other heights or the same
    values with no share within two; a share that comes at (487, 487),
    485 to 489 a side; changed to 100, 486 to 488; heights changed
    beside it and two from it, their samples and one ring; a sample
    first written two from a share, the two rings round it, and three
    from it nothing; a row of five with its share at the sample walked
    first and at the one walked last, each other's mirror; every box
    inside one square (a share on a square's corner is four boxes, a
    write of 81 by 61 samples thirty); 500 scrolls with the window
    written whole after each and nothing taken leave 64 squares in the
    changed list and 16 in the cleared one. *The tiles*: a share inside
    a tile counts in one, on a side in two, on a corner in four, and in
    none when it goes; of six shares, the two in a strip that scrolls
    out take their three tiles' counts from 1 to 0 and no other tile's
    changes; and over a walk of 60 steps along a swept line in a window
    of 2,048 samples, 47 scrolls and 866,816 samples written as squares
    came in, up to 340 tiles with a share at once, no tile ever counted
    other than what it held. *When a share is drawn*: with its sample
    and 23 of the 24 round it written the bake's a is 0 and `HeightAt`
    the detail's; with the last written the change noted holds the
    share's sample, a is 65535 and `HeightAt` the banked ground;
    `ForgetFine` of a sample two from it takes that away again, noted,
    the share itself kept and the forgotten sample of no height; on the
    heightfield's side and on the window's a share waits only for
    samples that are held. *Past the window's sides*: a share on the
    window's first and last column and on its first and last row bakes
    the same 100 numbers whether the torus' far side is unwritten or
    written at 60000, the sample on the side smoothed against none (g
    150 and 294, where the rule gives 150 and 293.75). *Past the
    heightfield's sides*, each of the four, on a plane level across the
    side and rising along it with shares on the three outermost columns
    or rows: the sixteen texels of the outermost detail sample are the
    plane's (on the side itself g 12405, the plane's corner), and all
    100 numbers of its seven levels the same whether the window reaches
    past the side or ends on it; each of the sixteen texels of the
    sample past the side is the edge's height and three zeros; and
    `HeightAt` is level across the side, 6.0000 m at 57 points from 10
    cm outside to 25 cm inside. *Those texels kept*, on each of the four
    sides, step by step: a share on the side with the window's own side
    on it; the window then a square further out, which notes two boxes,
    both past the side, after which the texels one fine sample and eight
    out hold the edge's height and the ninth none; the outermost samples
    a thousand units higher, which those texels follow; a new copy,
    which holds them again; no number apart from a heightfield made anew
    after any of the four; and with no share within forty samples of the
    side, neither ground written on it nor the window coming to reach
    past it notes anything. *A new copy*, the break review's case step
    by step (a share beside a square's side, two columns of its ring
    forgotten, a new copy, a share in the next square): a forgotten
    sample holds no height in the window or in the texture, the texel of
    level 5 over the second share holds 156 where its four give 156 (235
    as first built), and nothing is apart from a heightfield made anew;
    a square written whole, forgotten whole with no share near and so
    not noted, leaves nothing in the kept levels after a new copy.
    *`HeightAt`*: at 200,000 points where the share is whole, over
    ground that lies under the bank's foot, on it and over its top,
    within 3.3e-6 m of the two triangles of the four banked corners
    worked out in doubles (the mean 5e-7); the same bits as E2's at
    400,000 points of a heightfield with no window, at 200,000 with a
    window and nothing written, at 399,853 points where no detail sample
    round the point has a share and 70,288 within eight detail samples
    of swept ground, and at 12,000 points one to three samples outside a
    window swept to its rim (three samples inside, all 4,000 differ: the
    fine ground is read there). *`Problem`*: 256, 1,000, 8,192 and -512
    samples refused, and 512 with a reach of 5 m; 512 with no nodes and
    1,024 with 5 m not. **Against a model**: the window walked at random
    (the camera's steps, runs and jumps, over the heightfield and off
    its sides; writes, forgets, squares wanted and taken, banks, clears)
    with the renderer's part done as E4 will do it (boxes taken, baked
    and copied into a texture of seven levels, cleared squares zeroed,
    and now and then the copy made anew): over 6,000 steps, 600 on
    Sands' own 2,048 samples and 3,000 over a heightfield whose far
    sides fall inside a square of the window, the window is the model's
    in every sample, count, tile and wanted square; once the squares
    that came in are filled, the texture kept by what was noted is, from
    four detail samples in from the window's sides, the bake of all of
    it by a heightfield made anew (all four numbers of every sample
    within two of a share, those past the heightfield's side among them,
    and g, b and a at every level); and every texel above the first
    level is the mean of its four. So too on 78 more walks, of other
    seeds over windows of 512, 1,024, 2,048 and 4,096 samples and
    heightfields of 640 to 1,920 detail samples a side, of 660 and 750,
    which are no multiple of a square's sixteen, and of 320 under a
    window of 2,048 samples, which is wider than the heightfield and
    held all four of its sides at once for part of each of its four
    walks: 93,683 scrolls, 13,100 jumps, 334,352 writes, 20,803 new
    copies, no number apart over 16.2 billion samples held, 11.5 million
    of them past the heightfield's side and within two of a share.
    **That the program can fail**: of 58 faults put into a copy of the
    file one at a time (a ring too few noted, a strip that keeps its
    heights, a tile counted off the sample that came in, the torus' far
    side read past each side of the window, none read past each side of
    the heightfield, a box that does not reach past a side, the scroll's
    note left out, a forgotten sample that keeps its heights, a new copy
    that keeps the levels, the bank's shoulder straight, its foot asked
    before its top, a corner's weights 22, and the like), each built and
    run as the gate is, after the file unchanged had passed the same
    way, it saw 57, one of them by stopping on an access violation; the
    one it did not takes out a test in `HeightAt` that the lines after
    it repeat. **The bake's time**, a vacuum's tick of 10,816 texels
    with its levels in a window written whole, medians of five runs turn
    about: 23.1 ns a texel with the Debug tree's flags, 5.4 with the
    file's pragmas, 5.3 with the Release tree's (1.02 times); and 5.5 in
    the engine's own Debug runtime, the program linked against its
    import library and run on the DLL the editor loads. That is the
    bake's short way, where the squares' counts say that all round a box
    is written. A game forgets every square with nothing fine in it, and
    beside such ground the bake asks a sample at a time (the break
    review's timing, taken again): with three grooves and 818 of 1,024
    squares forgotten a tick's box is 10.6, 2.95 and 2.68 ns a texel the
    same three ways (1.10 times) and the fill's own bake 11.4, 3.62 and
    2.92 (1.24); with every share whole and one sample of every square
    forgotten, 24.6, 6.66 and 5.80 (1.15). The whole window baked, 4.19
    million texels with their levels, 30 ms (30 at `/O2`); `HeightAt`
    over swept ground 125 ns a call (66 at `/O2`, `Heightfield.cpp`
    itself being a Debug file; 208 beside forgotten samples); a scroll
    of one strip 0.13 ms; a jump 0.32 ms. **In the editor.** The build
    before, E2's as committed, shot once more before anything was
    changed: the six scenes the baseline's files to the byte, and its
    counts. The tree built with both players taken out of the build tree
    first: no warning from the compiler, and the bundle's four runtimes
    this build's by their sums and their times, each holding `Problem`'s
    new words. **Equal to the bit**: the six scenes against E2's build,
    `pixels-debug.py diff --threshold 0`: 0 pixels differ, largest
    difference 0, the files the same bytes; all 46 numbers counted at
    each scene the same and the file that holds them the same bytes, the
    heightfield's nodes and triangles in the picture and in each cascade
    as E0 counted them, fifteen textures for the object program and six
    for the sun's depth program, twenty-five programs and none over
    sixteen, `failedPrograms` empty; this stage adds no counter to
    `get_state`. The same on four earlier builds of the tree, three made
    before its reviews and one after; a fifth, the first mend's, was cut
    off before its shoot. **Module ABI 142**, read where it is written:
    `GameModule.h` in the tree and in the bundle's SDK are the same
    bytes and say 142; Sands' copy compiled whole in the editor, 71 of
    71 files with none kept, and the module it built answers 142
    (`GhostModuleAbiVersion`: `mov eax,8Eh`); it loads and plays, its
    clock and the Core's ticks going on over three seconds of a free
    run. **`measure_render`**, four sets of two seconds at each held
    scene, the range of their medians in GPU and CPU milliseconds, for
    E2's build before the stage was begun and then for this tree ten
    hours later: (a) 5.51 to 5.52 and 6.00 to 6.03, then 5.49 to 5.50
    and 5.96 to 6.01; (a far) 5.50 to 5.53 and 5.96 to 6.09, then 5.47
    to 5.48 and 6.04 to 6.09; (b) 4.04 to 4.09 and 7.01 to 7.19, then
    3.95 to 3.98 and 7.13 to 7.23; marked 5.52 to 5.54 and 5.94 to 6.03,
    then 5.49 and 6.03 to 6.04; pressed 4.99 to 5.02 and 6.63 to 6.75,
    then 4.95 to 4.97 and 6.67 to 6.75; (d) 5.51 and 6.01 to 6.04, then
    5.49 to 5.50 and 5.95 to 6.00; no frame over 33 ms in either, a
    frame every 8.33 ms at all six. The GPU's medians are 0.01 to 0.11
    ms under E2's, and the CPU's inside E2's own ranges or under them
    but at (b) and at the marked patch, where the highest are 0.04 and
    0.01 ms over E2's highest: less than E2's own build moved from one
    process to the next (at (a), between 5.25 and 5.52 and between 5.97
    and 6.46 over its four), and less than this tree's own two builds
    differ at (b) (4.03 to 4.04 on the first, 3.95 to 3.98 on the last,
    which a comment apart is the same code). For a heightfield with no
    window the stage adds one test to `FocusOn` a frame and one to
    `HeightAt` a call. **By its verifier**, who neither built nor mended
    it, before the commit. The scratch program made anew from the tree
    as it stands: 356 checks and none wrong under the Debug tree's flags
    and under the Release tree's, at `/W4` with no warning, and under
    AddressSanitizer; its output, the 78 walks' and the 58 faults' (57
    seen) are the menders' to the byte. Then a probe of the verifier's
    own, written from the build spec, on the same two files through the
    class's public functions (one clause reads where a write landed):
    292 checks and none wrong, under either set of flags and under
    AddressSanitizer. The table's nine texels and its two level grounds,
    along X, along Z and across a square's side; the bank's three
    heights, its steepness at five places, and 5,001 level grounds; a
    write a window's side on, along X, along Z and both, in the same 400
    places of the heights and 25 of the shares; each of four ways, 1,290
    focuses within 64 samples moving nothing, 65 samples one strip of
    eight squares that reads unwritten with the other 14,336 samples as
    they were, N - 1 a scroll of all 64 and N a jump; `FocusOn` 3 m on
    moving the window alone, and 130 m off changing 18 of 64 chunks'
    residency where `FocusFineOn` changed none; the wanted squares
    nearest first, a few at a time, wanted again, and none outside a
    window that moved before they were taken; 22 writes and forgets
    noted as the spec's rule gives, 23 rectangles each in one square; a
    tile's count for a share inside it, on a side and on a corner; eight
    tiles' counts after four of seven shares scrolled out and no
    other's; none of 229,044 tiles wrong over two walks of 47 scrolls
    along a swept line; a share drawn by neither the bake nor `HeightAt`
    until the last of its 25 is written, whichever that is (24 of 24,
    and 60 orders of 60), and taken back by `ForgetFine` of any of the
    24; over three windows written, forgotten and moved at random, in
    the heightfield's middle and over its sides, 18,000 shares drawn or
    held back as a table kept beside them says; `HeightAt` within 3.2
    micrometres of the two triangles at 200,000 points, and E2's bits at
    300,000 points with no window, 200,000 with nothing written, 383,046
    with no share round them and 80,000 up to three samples outside the
    window's four sides; and the stage's two partings at a side: none
    past the window's (g 150 and 294), the nearest sample past the
    heightfield's (the plane's 12,705 on the side, where none would give
    6,352). Of the 58 faults that probe sees 45, every one that touches
    a clause of the build spec's list. The bake's time taken again,
    medians of five: 23.3, 5.6 and 5.4 ns a texel (1.03 times) and 5.6
    in the engine's own runtime; the long way 10.3, 3.03 and 2.71
    (1.12), the fill's own bake 11.5, 3.78 and 2.94 (1.29), and 25.0,
    6.80 and 5.84 (1.16); by the probe's own timing 17.3, 4.89 and 4.65
    on the short way (1.05) and 19.9, 6.30 and 5.37 on the long (1.17),
    the same check sum in all thirty runs. Then the thirty objects that
    read `Heightfield.h` and both players were taken out of the build
    tree and the tree built once more: no warning, the three runtimes
    linked anew, the bundle's four that build's by their sums and their
    times. Every gate on that build: Sands' copy compiled whole, 71 of
    71 files with none kept, its module answering 142, `GameModule.h`
    the same bytes in the tree and in the bundle's SDK; a free run's
    clock and ticks going on; the six scenes the baseline's files to the
    byte, each set up twice; all 46 numbers counted at each E2's, the
    file that holds them the same bytes; fifteen and six textures, of
    twenty-five programs none over sixteen and none moved from E2's
    list; `failedPrograms` empty at Home, with Sands in, after the
    scenes and at the end, and no error in the log's 5,789 lines; and
    `measure_render`: (a) 5.50 to 5.51 and 5.96 to 6.04, (a far) 5.48 to
    5.50 and 5.99 to 6.08, (b) 4.03 to 4.04 and 7.06 to 7.11, marked
    5.49 to 5.50 and 5.98 to 6.07, pressed 4.95 to 4.98 and 6.72 to
    6.79, (d) 5.46 to 5.49 and 5.94 to 6.08; none of 5,718 frames over
    33 ms, a frame every 8.33 ms at all six. E2's build was not run
    again: it is the baseline's files, which the builder's shoot of it
    before anything was changed is to the byte.
  - **Not exercised:** the window inside the engine. No game has one
    before G1 (Sands' copy has none), so in the editor nothing called
    it: the fine code ran in the scratch program and, for the bake's
    time, in the engine's own runtime, and nowhere else. A heightfield
    with a window drawn at all; the texels past the heightfield's side
    read by a shader (E6's: here they are held to the bake of a
    heightfield made anew, and nothing reads them); two heightfields
    with windows; a window of 4,096 samples beyond one walk of 300
    steps; clang, with the `-O2` list and the pragmas compiled out (not
    built); a Mac. Not run on a Mac: nothing of the GLSL changed and
    nothing new is drawn.
  - **Left as it is:** between a scroll and the game's write or forget
    of a square that came in, a share within two of that square is still
    drawn in what a texture would hold and no longer to `HeightAt`; a
    share within two samples of the window's own side, where that lies
    inside the heightfield, is smoothed against none past it; and one
    whose unwritten neighbours have left the window is drawn to
    `HeightAt` from then on. All three lie in the rim that is never
    drawn (34 detail samples), and the game's fill settles the first.
    The heightfield's own side is not in that rim, and is no longer
    among them (parting 7). The texels past it are kept two detail
    samples out and no further: a reader that goes further past the side
    than a share's two rings reads none. `HeightAt` knows neither the
    rim nor `set_raster_debug`: it answers the fine ground out to the
    window's side, whatever a switch says. The bake works in floats
    after its whole-number sums, as the spec's own: to the unit for
    Sands, whose floor is the heightfield's lowest, and the standing
    share up to 12 of 65535 off for a floor 20,000 units over it. The
    time measured is the whole of `BakeFine`, the levels and the shares
    as drawn with the texels, where the spec timed the first level alone
    (4.5 ns) and reckoned a window scraped all over at 19 ms. A bank's
    four numbers of light bake nothing, yet a change of one notes every
    square with a share as a change of its heights does (the spec's
    rule). For the stages that follow: the paragraph in
    `Heightfield.h`'s head that says the renderer's half is to come goes
    with E7, the last stage that builds it; E4's own walk makes new
    copies of its texture, as this stage's does since its reviews;
    `HeightfieldGlsl.h`'s assertion that a patch is a tile's samples a
    side is E4's, with the rest of that header; and so are the three
    sentences that call every texture unit of the object program taken
    (E1's *Left as it is*).
- **E4: the window drawn as nodes of its own** (no ABI change; behind
  `set_raster_debug`'s `heightfieldFine`; the pixels do not read the
  window yet, so fine ground is lit, and a ground layer on it cut, as
  the detail's).
  - **The texture.** A heightfield with a fine window has one more
    texture in its GPU copy (`CachedHeightfield::fineSamples`):
    `GL_RGBA16`, a texel a fine sample, the window's side across (2,048
    for Sands), with the six levels over it, `GL_REPEAT` both ways so
    that it lies over the world as the window does, read between its
    levels and with anisotropy of 8 at the most. It is made of zeros the
    first raster frame the heightfield is drawn in (44.7 MB sent once)
    and stands on unit 4 (`HeightfieldGlsl::FineSamplesUnit`), the unit
    E1 freed. `HeightfieldCopyOf` brings it up to date in both of its
    paths, in the frame the detail's own changes are taken, so the sun's
    depth pass and the picture read the same frame's ground
    (`UpdateHeightfieldFine`): the squares the window let go of are sent
    as zeros at every level, those alone that something was sent into
    (`fineSquareSent`), then each rectangle `TakeFineChanges` hands out
    is baked (`BakeFine`) and its seven pieces sent, one
    `glTexSubImage2D` a level. A copy that is new asks for all of it
    again first (`RepeatFineChanges`). A machine whose largest texture
    is smaller than the window, or whose vertex stage reads fewer than
    seven textures, is told once in the log and draws the heightfield
    from its detail; what changed is still taken from the window there,
    so that its queue does not grow. With the switch off the window is
    still kept and sent. `ReleaseHeightfieldCopy` deletes the texture
    and the object pass unbinds unit 4 at its end.
  - **The fine nodes** (`ChooseHeightfieldFineNodes`, called by
    `PlaceHeightfields`, which is handed the camera's matrix for it).
    Nothing is chosen and no pass is handed the window with the switch
    or `heightfieldDetail` off, on a machine that refused the texture,
    or while no detail sample has a share: the heightfield is then drawn
    by the path it was drawn by before. Otherwise every pass that draws
    it is handed the same `FineUse`: a sample's width, the texture's
    side, the world's X and Z of the first texel's corner (a whole
    window under the window's own corner, so a place counted from it is
    never under zero), the window's reach, the bank, the nodes' reach
    and the finest level's own slide. A tile is 40 fine samples a side
    (1 m for Sands), counted from the heightfield's origin and standing
    half a detail sample over as the grid does. It is drawn as a node
    where it touches a detail sample with a share (`FineTilePresent`),
    the node of the detail's own level it is a sixteenth of is there,
    its box grown a metre along X and Z is in the camera's view, and
    that box is within the reach: the game's (`FineReachMetres`, 5 m),
    held half a metre inside where the finest level's own points begin
    to slide (7.5 m for Sands) and a tile inside what the window holds
    whole. The box is the tile's own, the heights its detail samples and
    its fine samples with a share lie between (`FineTileHeights`), a
    bank's height lower and a centimetre higher: with a 32 m node's span
    for a box, tiles beside and behind the eye on a dune's flank would
    pass the view's test. That span is still the box where a chunk the
    tile touches keeps no detail, which is ground nobody has cut (the
    game's demo laid on untouched sand): `FineTileHeights` answers
    nothing there. Nearest first. With more of them than
    `MostFineNodes` (64) the reach is drawn in to the distance of the
    last there is room for, a fiftieth of the reach a frame, and let out
    the same way, so at most a quarter more than that are drawn (80); it
    never stands past the limit, so a reach a game lowers holds from the
    next frame.
    Each carries a mask, a bit for each of the eight tiles round it that
    is no node. All of this needs the finest level's quad to be a detail
    sample across; where it is not, the passes are handed the window and
    no node is drawn.
  - **The split and the passes.** Where a frame has fine nodes,
    `SplitHeightfieldNodes` (E2's, called here for the first time)
    leaves the picture's nodes of the detail's own level as the quarters
    and sixteenths of them that hold none, and the first cascade's too
    where that cascade casts at that level, as it does on foot. The fine
    nodes are then cast into the first cascade alone, the picture's own
    with the picture's masks, so a tile is cast fine or as the detail's
    ground and never both; a later cascade casts the detail's ground
    under every tile. `DrawHeightfieldNodes` draws the fine nodes as a
    group of their own before the other twenty-one: the stream's first,
    all of the patch each (3,200 triangles), a node's eight numbers its
    parent's corner, size and level and, where another node brings its
    slide, its place among the parent's sixteen and its mask.
    `Locations::UseFineNodes` tells the program that is current which
    draws bring them, so the function is handed the pass's `Locations`
    (`SunShadowMap::CastersHeightfieldLocations` for a cascade). A fine
    node is left out of a pass as any node is, by its own box.
  - **The vertex stage** (`HeightfieldGlsl.cpp`: the build spec's 3.3 to
    the byte, its three files spliced in and compared again after; the
    literal is three now, of 12,189, 7,950 and 6,959 bytes, since MSVC
    takes 16 KB in one). `HeightfieldVertex` is
    `HeightfieldLevelVertex`, the function as it was under a new name,
    or for a draw of fine nodes `HeightfieldFineVertex`. That forms a
    point in the parent's quads from the parent's corner, so a point on
    both lattices is the same to the bit, and reads the height baked for
    its corner (the texel's second number over its fourth) where the
    ground is drawn from the fine samples. It gives way by one number,
    the largest of three: how little of the ground there has a share,
    read between the four detail samples' middles as two flat triangles
    and not by the sampler's filter, so that the points sliding by it
    turn no triangle over; the distance from the eye against the nodes'
    reach; and nearness to a neighbour that is no node, over one detail
    quad. Giving way, its odd points slide onto the lattice twice as
    wide and those onto the detail's, it reads the texture's level whose
    texels are as wide as its quads have become, and its own corner
    where the share ends beside it, and its height goes over to the
    detail's; given way whole, it is formed by `HeightfieldLevelVertex`,
    so ground with no share inside a fine node is the triangles that
    level draws. Neither the object program's vertex shader nor the
    depth program's changed: both call `HeightfieldVertex`. The fragment
    stage reads nothing of the window. **A point's reads of a texture**
    (the build spec's table, read off the text; a level's own point
    reads 18, and up to 18 more under a layer's round edge): with a
    whole share, inside the nodes' reach and away from a tile that is no
    node, 6 (four for the share, one for the eye's distance, one for its
    corner); where none of the four detail samples round it has a share,
    4 and then the level's own, 22 to 40; giving way in part, 34 to 52;
    given way whole by its distance or its mask, 33 to 51. A tile
    crossed by one groove has about nine of its 41 rows at 6 and the
    rest at 22 to 40.
  - **The switch and the counts.** `set_raster_debug`'s
    `heightfieldFine` (off: the heightfield is drawn from its detail, as
    before E58, the window still kept and sent) and
    `heightfieldFineRepeats` (1 to 64: the fine nodes drawn that many
    times over, the repeats failing the depth test, to price a node's
    vertex stage; counted once). `get_state`'s
    `game.render.heightfield.fine`: `nodes` and `castNodes`, the fine
    nodes among the nodes counted beside it, after the cull; `texels`
    and `squares`, the first level's texels baked and sent in the frame
    and the rectangles they lay in; `bakeMicroseconds` and
    `sendMicroseconds`; `present`, the detail samples with a share (0
    while the window is not read); and `reachMetres`.
    `game.render.samplers` answers 16 for `SceneRenderer/object` (15
    from E1 to here) and 7 for `SunShadowMap/depth` (6 until here), and
    of the 25 programs none reads more than 16. The three sentences that
    call the object program's texture units all taken
    (SCENE-OBJECTS.md's "Ground layers", `GroundLayer.h` over
    `LineWindowCells`, `SceneRenderer.cpp` over
    `kObjectCloudPatternUnit`; E1's *Left as it is*) were read again
    against that count: each is true again and stands as it is.
    `HeightfieldGlsl.h` has the assertion that a patch is a tile's
    samples a side, and its head says what a fine node is.
  - **Parted from the build spec**, each said here so that a later stage
    does not take it for a fault. (1) *The first cascade's fine nodes
    can be more than the picture's*, where the spec's section 6 holds
    them to "at most `heightfieldFineNodes`". By the spec's own 4.4 the
    tiles chosen are those whose box, grown a metre, the view holds; the
    picture counts a fine node after its own cull by the box as it is;
    and the first cascade casts every node chosen that its own cull
    keeps. Turned through a full circle in 24 turns the cascade cast
    more than the picture drew at 20 turns on the pad, 17 on the flank
    and 18 on the face with the demo on cut chunks, where a tile's box
    is its own (up to 4, 2 and 3 cast where the picture drew none), and
    at 19, 13 and 15 on untouched chunks, where the box is the 32 m
    node's span (up to 5). The bar cannot be met beside 4.4's two rules:
    a cascade that left out what the picture culls would cast neither
    the fine node nor the detail's ground there, since the cascade's own
    nodes are split round every node chosen. What is held instead is
    the cap, the first cascade's at most the nodes chosen and those at
    most 80, and the later cascades' 0. Nothing was changed for it: a
    tile just outside the view is ground whose shadow can fall into it.
    It was ruled so on 2026-11-20, after the commit: section 6's
    sentence gives and the code stands, since a caster is not held to
    what the camera sees; the bar is the first cascade's fine nodes at
    most the nodes chosen, those at most 80 (64 and a quarter), the
    later cascades' none. (2)
    *`heightfieldFineMarch` is not built.* The spec's section 5 names it
    for E4 and E6 and its list of stages has it in E6, with the pixel's
    march it switches; `FineUse::isFollowed` and the uniform are there
    and keep their defaults. (3) *The reach starts at its target* not
    only in a heightfield's first frame but in the first frame after
    one in which the window was not read (the switch off, no share) or
    had no room for nodes: `isFineReachSet` is let go there, and not in
    a frame whose view merely held no tile to choose, after which the
    reach still moves a fiftieth a frame. (4) *The nodes' reach is
    never handed to a shader as none* (a millimetre at the least, also
    in a frame that hands the passes the window and chooses no node),
    which the shader divides by, and the repeats are held to 64
    (`RasterDebugSettings::MostHeightfieldFineRepeats`, the command's
    bound and the renderer's). (5) *The reach is held to the limit
    before it moves.* The spec moves it toward its target by a fiftieth
    of the limit a frame whatever the limit has become; candidates are
    cut at the limit at once, so when a game lowered its reach
    (`game_sand`'s `fineReach`) the nodes ended at the new limit with no
    giving way by distance, and `reachMetres` said more than was drawn,
    until the reach had come down (thirteen seconds for a reach lowered
    from 5 m to 0.3 m). Held to the limit first, a lowered reach is the
    reach from the next frame (1.2 m and 0.3 m read back at once) and a
    raised one is let out as before. (6) *"While a slanted stroke is
    first set down"* (section 6) was not run: a demo's shares are whole
    at once, and a share on its way in is the game's G3. (7) *The price
    of a fine node "with `fineNodes` 64", and the counts at caps of 0,
    16, 32 and 64 and reaches of 3, 5 and 7.5 m* (section 6's
    "Reported") are not taken: the demo gives a view 9 fine nodes at the
    most. They are owed by the stage that first has ground with more,
    E8 with the game's free scraping in, and are not to be taken as done
    here.
  - **Verified** on Windows (cl.exe 19.44, build 1214's number, RTX
    5080, NVIDIA 621.24; the Debug editor), the game the Sands worktree
    at `ac55be9` (G1), which compiled whole against this tree (73 of 73
    files, 27.7 s). The build before, E3's committed one, was shot with
    that game before anything was changed: ten held scenes, 0 pixels
    from the game's own shoot of them at G1. On the tree as left, after
    its review's mend (dev.py's key `e2ca5862cfd6`, both players linked
    again and the bundle's four runtimes that build's): *the switch
    off*, the ten scenes 0 pixels from that baseline and every number
    counted at them the same; *on with no share*, the eight scenes
    without a demo the same; `failedPrograms` empty. *With the demo*
    (the approved toy's strokes laid into the window by the game's
    `game_fine`, the Core's sand untouched): 9 fine nodes on the pad, 8
    on the flank, 8 on the face, as many in the first cascade and none
    in the later two; the picture's triangles 210,200 against 185,600
    with the switch off (the bar: no more than 3,000 a fine node over
    that, 212,600), the first cascade's 187,000 against 160,000, the
    later cascades' as with the switch off; no texel sent in a held
    frame; 0 fine nodes 10 m back, where the demo is still in the
    window, and 40 m back, where it has left it, and 9 again at the
    stand. *On chunks that keep detail.* The demo changes no sand, so on
    untouched ground the chunks under it keep no detail and a tile's box
    is its 32 m node's span: every count above is that path's. Three
    scenes more lay a spoon's stroke in each of the nine chunks round
    the stand first, so that a tile's box is its own, which is the path
    play takes (`demo_cut`, `demo_flank_cut`, `demo_face_cut`): at the
    held frames the same counts, to the number. *Turned through a full
    circle* in 24 turns, on the pad, the flank and the face, on
    untouched chunks and on cut ones: at most 9, 8 and 8 fine nodes
    drawn and as many cast, the later cascades' 0 and the reach 5 m at
    every turn; turned away from the demo on the face the picture draws
    none and the first cascade casts 1 to 3 on cut chunks, where with a
    32 m span for a box the picture drew 4 or 5 and the cascade cast 7
    or 8. With
    `mostFineNodes` 4 the reach is drawn in (to 1.65 m and 4 nodes on
    the pad, 1.95 m and 5 on the flank) and with 0 none is drawn. *No
    hole*, in the Game view, through the game's own stage camera
    (`game_stage`'s `eye` and `target`): walked across the demo in 60
    stepped frames from 1.7 m and from 0.4 m, the sun 3.4 degrees up,
    each frame shot with the switch on and off, and the same sixty turns
    shot from 5 km outside the field, where there is no ground, which is
    the picture behind the ground pixel for pixel. On the pad and the
    flank on untouched chunks and on the pad, the flank and the face on
    cut ones, 600 frames: in none has the picture with the switch on a
    pixel within 3 levels of the picture behind that the one with it off
    has not, outside the HUD's four boxes (inside them the rims of its
    letters are, by what ground lies under them: up to 23 pixels a walk
    with the switch on and not off, up to 46 the other way); the
    detector found 200 pixels of 200 painted into a frame's ground, and
    the pad's two walks shot twice gave the same pixels. With the switch
    off and
    not on there are some: on the flank from 0.4 m, in the walk's last
    three frames, 5, 25 and 39 pixels along the dune's own line against
    the sky (1 and 2 on cut chunks), where the fine ground stands a
    pixel higher than the detail's. That is the skyline and no hole, and
    it is what an earlier trial's 1, 20 and 56 pixels were. And through
    the Scene view's camera, the first way it was shot (the pad and the
    flank, 240 frames): no pixel of the background under the horizon in
    either picture that the other has not; the patches both have were
    looked at one by one and are sky cut off by the field office or a
    figure, and single pixels inside dark things. *The face*
    (21.8 degrees on the mean over the demo's square): along the 124
    sides where a cell with a share faces one with none, `game_ground`'s
    drawn height within 0.91 mm of the Core's surface from the rim
    cell's middle to the next cell's; the picture with the switch on
    against off differs in 111,844 pixels, the grooves themselves, and
    outside them (grown 16 pixels every way) by one level in 19,578, by
    two in 3,774, by three in 1,524 and by more in 1,516 scattered ones,
    never more than 25 of those in a row or a column of the picture: no
    line along the cells. *A groove's section* (`game_ground`, which is
    `HeightAt`): 0 within the middle 3 cm, within 0.04 mm of the sheet's
    30 mm at 100 mm from the middle and beyond, rising between and never
    over it, at three places of the first stroke. *The points
    themselves*, read back from the GPU by transform feedback in a
    scratch program (not the engine: no command answers them): the
    engine's own `Heightfield` holds a ground of Sands' shape with two
    grooves cut into its window by the Core's rule (a 6 cm brush, a fade
    of 25 mm, one pass of 30 mm), one about 8 degrees off the grid
    across the texture's seam and one 30; what it notes is baked by its
    `BakeFine` and sent as `UpdateHeightfieldFine` sends it; the tiles
    in reach are nodes with their masks; and the two vertex stages as
    they stand in the sources (the object program's and the depth
    program's, put together from the literals) place 28,577 to 30,258
    points of 17 or 18 fine nodes, each set against `HeightAt` where it
    is drawn. On the pad, banked: the 2,767 points of ground wholly its
    own (a whole share, within eight tenths of the nodes' reach, over
    four quads from a tile that is no node) within 0.25 mm of `HeightAt`
    (half a unit), none over the sheet's top; across each groove 0 to
    25 mm from its middle line, 30.000 mm from 75 mm on and rising
    between; the rim's 2,758 points on `HeightAt` to the micrometre. On
    faces of 20 degrees along X, along Z and across the grid, and of 30
    degrees: ground wholly its own within 0.26 mm of `HeightAt`; the
    rim's points within 0.68, 0.88, 1.00 and 1.19 mm of it and within
    0.78, 0.85, 1.12 and 1.30 mm of the ground as made (the bar on the
    rim: 3 mm). The depth program places every point as the object
    program does, to the bit. *The shadow*, on the
    grooves' own pixels: none in the ground's shadow at 13:00 and 15:00,
    1.0 per cent at 16:00 and 15.4 per cent at 16:45 (the sun 11.4 and
    3.4 degrees up); with the first cascade cast a level coarser, so
    that no fine node is cast and the detail's ground stands in the
    grooves, 45.7 per cent at 13:00, 30.9 at 15:00 and 26.8 at 16:00. *A
    tile coming into reach and leaving it*: 8.5 m before the demo to 4.5
    m and back, 2.5 cm a stepped frame, 320 frames on the pad and on the
    flank with the switch on and off: the count of fine nodes changes at
    12 and at 8 frames, no frame's change from the one before is over
    1.052 times the larger of the two beside it, and the switch adds at
    most 0.076 levels to a frame's change (through the Scene view's
    camera). The same walk in the Game view through the stage camera, on
    untouched chunks and on cut ones: the count changes at 12 and 10
    frames on the pad and at 8 and 10 on the flank, no frame with a fine
    node in it steps over 1.066 times the larger of the two beside it,
    and at the frames where the count changes the switch adds under
    0.002 levels. *The game's own switch*
    (`game_sand`'s `fine` false, which leaves 1,024 squares wanted and
    unanswered): no fine node, the picture the switch off's to the bit,
    nothing refused; on again, the demo is written again and its ground
    is the first picture's to the bit. *Reported, no bar*
    (`measure_render`, 2 s, under the machine lock): the fine nodes
    drawn 9 and 33 times against once, ten pairs each, move the GPU's
    time by -0.000 and -0.003 ms on the median (-0.011 to 0.008), which
    is nothing this machine can see; 64 nodes allowed against none, six
    pairs, 0.122 ms more of CPU (0.064 to 0.156) and 0.087 ms less of
    GPU; at two scenes with no share the GPU's medians with the switch
    off and on are within 0.02 ms of each other. **By its verifier**,
    who neither built nor mended it, before the commit. The tree built
    once more, the 24 objects that read a file the stage changed and
    both players taken out of the build tree first (dev.py's key
    `e2ca5862cfd6` again, the bundle's four runtimes that build's by
    their bytes and their times), the game compiled whole against it
    again (73 of 73 files, 27.6 s), and every gate above run again on
    that build. With the switch off the ten scenes are 0 pixels from the
    baseline, and with it on the eight with no share are; all fourteen
    scenes, on and off, are the mended build's shoots to the bit and
    their counts the same, the samplers 16 and 7 in each, and of the 25
    programs none reads more than 16. Near and far, the six circles, the
    face's rim (0.91 mm) and its line, the groove's section, the
    shadow's five hours and the game's own switch came out as above,
    their logs the mend's to the byte. So did the 600 frames of the
    Game view's walks across the demo: no pixel as the picture behind
    the ground with the switch on that the one with it off has not, and
    the flank's 5, 25 and 39 the other way again, looked at once more,
    the dune's line against the sky standing a pixel higher with the
    switch on. So did the 240 frames through the Scene view's camera
    and the four stepped walks in the Game view (the count changing at
    12, 10, 8 and 10 frames, no step over 1.066 times the larger beside
    it, the switch adding under 0.002 levels). The scratch program of
    the points was made anew from the tree and gave the mend's five
    outputs to the byte. The repeats again: 9 and 33 times against once
    move the GPU's time by 0.000 ms on the median either way (-0.010 to
    0.008); 64 nodes allowed against none, 0.121 ms more of CPU and
    0.084 ms less of GPU. What does not hold is what the mend left, the
    bar of *Parted* (1): the first cascade cast more fine nodes than the
    picture drew at 19, 13 and 15 of 24 turns on untouched chunks and at
    20, 17 and 18 on cut ones, never more than the 9 or 8 chosen. The
    verifier did not rule on it; it was ruled on 2026-11-20, after the
    commit, as *Parted* (1) says. The GLSL was read for
    what Apple's GL 4.1 would refuse, and nothing was found beyond what
    the build spec's section 8 lists as untried there. Not run on a Mac.
  - **Not exercised:** the points a fine node draws were read back in a
    scratch program and not in the engine, so what that reading leaves
    out is not held by a number: a ground layer on the heightfield (a
    point giving way reads the layer's round edge), a chunk that keeps
    detail under the points (the probe's ground is planes, where the
    detail's reading and the samples' are one), the view's cull, and the
    game's own demo in place of the probe's two grooves. More than 9
    fine nodes in a view, so the cap of 64, the reach drawn in at it
    (drawn in at 4) and the price of a node there (*Parted*, 7); a reach
    other than 5 m held for a picture (1.2 m and 0.3 m were set and read
    back, not shot); a share blended in over a tick; a machine
    that refuses the texture; a scroll of the window with fine nodes in
    view beyond the walks' 4 m; a path-traced frame; the Scene view's
    later cascade under fine ground; two heightfields with windows; a
    development export; a Mac.
  - **Left as it is:** fine ground is lit and cut as the detail's, so a
    groove is a dent of the right shape, lit by the detail's normals,
    its layer cut as the detail's is: E5 to E7. Past the nodes' reach a
    share changes nothing in the picture. With `heightfieldsCastAsDrawn`
    off no fine node is cast and the detail's ground shadows the
    grooves' floors (the shadow's numbers above): a switch to compare
    with. `present` is 0 with the switch off though the window holds
    shares, as the spec's order has it (BUILD.md and the counts' own
    comment say so). On ground nobody has cut a tile's box is its 32 m
    node's span, so there fine nodes beside and behind the eye pass the
    view's test and the first cascade takes them, as the build spec's
    first draft had it everywhere; ground a player has worked keeps
    detail and is not so. The node's own box, older than E58 (E2's
    *Left*), was not seen to leave ground undrawn in this stage's
    pictures, with the switch on or off: the pixels one walk has with
    the switch off alone are the skyline's (*Verified*). For the stages
    that follow: where no node is chosen the nodes' reach a pass is
    handed is a millimetre, a number to divide by and no distance, so a
    later stage's pixels do not read it for one; `FineUse` already
    carries the window's reach, the bank and its light for E5 to E7's
    pixels; `heightfieldFineMarch` is E6's, in its six places; and the
    paragraph in `Heightfield.h`'s head still goes with E7.
- **E5: the far reading** (no ABI change; behind `set_raster_debug`'s
  `heightfieldFine`; the object program's fragment stage alone,
  `SceneRenderer.cpp`, and words in four files).
  - **The spread.** `kFragmentShaderHeightfieldFine` is a new literal of
    the object program's fragment source, after the ground lines', with
    `HeightfieldFineWithin`: how much of the window is drawn at a point
    of the ground, all of it within eight tenths of the window's reach
    from the eye and none at the reach (17.8 and 22.2 m for Sands). In
    `main`, right after the screen derivatives are taken and before the
    layer's block (the literal is split there, each piece under MSVC's
    16 KB), a heightfield's pixel reads the window's texture once while
    the window holds a share (`u_heightfieldFine`), by the sampler's own
    filter between the levels: `fineShare`, how much of the pixel is
    drawn from the fine samples (the texel's fourth number, times the
    window's weight), and `fineStanding`, how much of that stands over
    the bank's foot (the third over the fourth), a mean over what the
    pixel spans, so a groove thinner than a pixel is its share of one.
    The standing share is steepened across the view where it changes
    from pixel to pixel that way, up to eight times, and left as it is
    along it. The read is in no branch but two uniforms', so its
    derivatives are the pixel's own. The build spec's other declarations
    of that block are there and stand at none (`fineExact`, `fineUnder`,
    `fineBeside`, `fineBankSlope`, `fineSunlit`): what a pixel near the
    camera reads off the sixteen samples round it is E6's and E7's.
  - **The layer's cut.** In the block of a layer that stands on level
    ground: E57's texel block (its eighteen reads, and the lip's
    shadow's) is not entered for a pixel whose `fineShare` is 0.999 or
    more; and where there is a share the layer is `(1 - fineShare)` of
    what it was and `fineStanding` beside it, its lip's slope, crease,
    shade and shadow and its thin shape scaled by the same rest, so the
    layer is cut by the fine ground and has no painted lip there. Where
    there is no share but the window is read, its thin shape goes over a
    quarter of a share at the level whose texels are detail samples,
    since that shape reads the layer's cover two texels round and would
    lean toward a cut the layer does not draw. With no share and the
    window not read every one of these is the arithmetic it was. A layer
    of another kind, and ground with no layer, are not touched: the
    spread is read and nothing takes it.
  - **Past either side.** A sample past the window's side is none to
    this reading as it is to the bake: the window's weight is none at
    the reach, which stops 136 samples short of the window's side, and
    the levels were baked with none past it. Past the heightfield's own
    side the texels E3 keeps hold the edge's height and no share, so on
    the outermost half sample the filter mixes none in and a far-read
    groove thins over the last centimetres before the world's side, more
    at the coarser levels; nothing was built for it and no picture was
    taken there.
  - **Parted from the build spec.** (1) Of its F1 the lines that work
    out `fineExact` (the pixel's span against a sample's width) are left
    to E6 with the block they gate; until then it is none, and F2's two
    lines that read it take the rest alone. (2) The comment over the
    block and the one over the layer's cut say what the pixel reads now
    and that the nearer reading, and the bank that takes the painted
    lip's place, are not read yet, where the spec's say both (the second
    was the spec's until the stage's review); and the gate has two lines
    of comment of its own. (3) The engine's `CLAUDE.md` still says of
    `heightfieldFine` only that the window is drawn as nodes of its own:
    the builder was an agent of a workflow, which may not change that
    file on a script's word; the sentence is true and short of the
    pixels' reading, and is the user's or the lead's to bring up to
    date. (4) The spec's 17:30 for the rim is 16:45 and 16:00 here: at
    17:00 this day's sun stands 0.6 degrees up and lights nothing (E4).
  - **Verified** on Windows (cl.exe 19.44, build 1214's number, RTX
    5080, NVIDIA 621.24; the Debug editor, built with both players taken
    out of the build tree first, dev.py's key `c2ea07399dc5`, and built
    so again after the review's mend, key `2580d40d2495`, every gate run
    again on that build with the numbers below; the bundle's four
    runtimes each build's by their bytes and times), the
    game the Sands worktree at `ac55be9`, which compiled whole against
    the tree (73 of 73 files, 30.6 s; the fixed copy of the game before
    G44 too, 71 of 71). *The build before*, E4's committed one, was shot
    again before anything was built: fourteen scenes 0 pixels from its
    baseline and the counts the same; and shot with the switch off, for
    this stage's own pair. *The switch off:* fourteen scenes 0 pixels
    from E4's build with it off. *On:* a, a_far, b, the marked and the
    pressed patch, d, c, c_back, and the demo on the dune's flank and on
    the face of 22 degrees, on untouched chunks and on cut ones, 0
    pixels from E4's build with it on (on deep sand all of the fine
    ground stands, and the reading comes out the layer as it was to the
    bit); the demo on the pad, untouched and cut, 4,372 pixels (the most
    95 levels), of which 3,361 differ by over 12 levels and none lies
    farther than 16 pixels from those: the grooves' edges and nothing
    round them, no ring where the share stops. Every count at the
    fourteen scenes is E4's, on and off, the object program's samplers
    16 and the depth program's 7, `failedPrograms` empty; the fine nodes
    9 at the stand, none 10 m and 40 m back, and through a full turn on
    cut chunks E4's row to the number, never over 80 drawn or cast and
    none in the later cascades. *From 3, 6, 10 and 20 m* (the Game view
    through the game's stage camera, the eye 1.7 m up looking at the
    demo's middle, the player parked behind it; from the north on cut
    and on untouched chunks and from the east on cut ones; each pose
    shot with the switch on and off at one held frame, and on twice: 0
    pixels apart at all twelve): across the slanted line at three
    places, the bared patch and the curve at two, the pixel that has
    gone farthest from the sand the switch off draws there toward the
    floor's colour (taken at the patch's middle from 3 m) is 1.02 to
    1.21 of the way at 3, 6 and 10 m in all three runs; at 20 m, where
    the window's weight at the demo's middle is 0.49 and a groove across
    the view is a fifth of a pixel high, 0.06 to 0.89 (the bar there,
    0.03, something of each groove seen, is the builder's: the spec asks
    the floor's colour at 20 m and fades the window to half by then);
    from 16 m, from the north on cut chunks, the window whole and no
    fine node in view, 0.65 to 1.15, the least where the curve runs
    across the view under a pixel high. Farther than 7.5
    cm and two pixels from every stroke's middle line no pixel differs
    between on and off at 6, 10 and 20 m; at 3 m, with nine fine nodes
    in view, what differs there is E4's (the nodes' own ground a level
    or two apart, 18 levels at the most past 10 cm). *Walked* from 3 m
    to 30 m, 10 cm a stepped frame, each frame on and off, from the
    north on cut chunks and from the east on untouched ones: from the
    north the pixel that differs most does so by 99 to 126 levels with
    the eye 3 to 11 m before the demo's middle and by 95 to 101 from
    there until the nearest stroke is 18 m from the eye (over every
    frame), by 80 with it 18.9 m off, 53 at 19.9, 18 at 20.9 and 2 at
    21.9, and the last frame that differs at all has it 22.15 m off
    (from the east 96 to 124 and then 91 to 100, then 80, 35, 9 and
    none, the last 21.75 m off); none of the 135 frames past 22.2 m
    differs in a pixel, also where the window lets the demo go (25 to 28
    m); the
    largest change of a frame against the larger of the two beside it is
    1.050 and 1.055 times, and the grooves' sum of levels never moves by
    a sixth of its most from one frame to the next. *The rim under a low
    sun* (the player's own camera at the stand, 25 and 50 degrees down,
    the sun 3.4 degrees up at 16:45, on against off): outside the
    grooves grown 16 pixels the two pictures are a level apart in 16,835
    pixels, two in 7,254, three in 2,830 and four or more in 64 (10 at
    the most), never over 40 of those in a row or a column; at 16:00,
    the sun 11.4 degrees up, 2,284 by one level and 15 by more. Looked
    at: grooves with soft edges and the ripples' low shadows fraying
    them, no outline along the cells. Those pixels are E4's nodes' and
    none of this stage's: with the game told to draw no fine node
    (`game_sand`'s `fineNodes` 0), the same two poses under the same
    sun, on against off, differ in no pixel outside the grooves grown 16
    pixels (12,633 and 14,730 differ in all, each picture shot twice the
    same). *E57's thin shape beside a share*, as far as a demo stages it
    (after the stage's review; no fine node drawn, the stage camera 3, 5
    and 7 m off, at 16:45 and at 10:00): before any cell is cut nothing
    differs outside the grooves (7.5 cm and two pixels from a stroke's
    middle line) at any of the six poses. Then twelve lone cells of the
    Core's sand are cut with the spoon, five that have no share and lie
    beside a cell that has one, four that have a share at the share's
    rim, 12 cm or more from every stroke, and three with no share within
    four cells. Round the three nothing differs. By the nine, at 3 m
    under the low sun, 7,782 pixels differ inside cells with a share
    (the layer there is the fine ground's whole sand, its painted lip
    and thin shape gone), 1,104 within 1.5 cm outside them, 2,259 from
    1.5 to 5 cm outside, where near the camera no share is read and only
    the line that takes the thin shape away near one can change a pixel
    (35 levels at the most), 2 by one level from 5 to 8 cm and none
    past; at 5 and 7 m the same shape (528 and 150 in that band, 10 and
    4 past 5 cm, none past 12), and at 10:00 1,382, 337 and 86. So both
    of the lines that take the thin shape away run, and reach half a
    cell from a share and no farther. A cell the Core has cut under a
    share that stands is drawn as whole sand over the dip the detail
    still has there: the demo's shares do not follow the Core, which is
    why the clause as the spec means it waits for G2. *Reported, no bar*
    (`measure_render`, 2 s, four pairs off then on, the machine lock):
    the GPU's median with the switch on less off -0.005 ms at (a),
    -0.002 at (b) and -0.002 at (d) (-0.017 to 0.013 over all twelve
    pairs); with the demo in view -0.07 and -0.09 ms of GPU and 0.11 and
    0.14 ms more of CPU, which are E4's nodes (the pairs again on the
    mend's build, the machine less still: 0.04, -0.07 and -0.06 ms, from
    -0.26 to 0.79 over the twelve; -0.05 and -0.04 with the demo in
    view). The GLSL was read for what Apple's GL 4.1 would refuse: one
    `texture` and two screen
    derivatives under conditions that are uniforms alone, one
    `textureLod` at a whole level; nothing beyond the sixteen samplers
    the spec's section 8 already names. **By its verifier**, who neither
    built nor mended it, before the commit. The tree built once more,
    the 24 objects that read a file the stage changed and both players
    taken out of the build tree first (dev.py's key `2580d40d2495`
    again, the bundle's four runtimes that build's by their bytes and
    their times), the game compiled whole against it again (73 of 73
    files, 27.9 s), and every gate above run again on that build. With
    the switch off the fourteen scenes are 0 pixels from E4's build with
    it off; with it on eleven are 0 pixels from E4's baseline, the demo
    on the pad, untouched and cut, differs in the same 4,372 pixels
    (3,361 over 12 levels, none farther than 16 pixels from those), and
    a_far came out with one pixel a level apart, in the map of the
    game's HUD, and 0 pixels in six set-ups more: a held frame a pixel
    out with nothing changed, which E2 found. The counts, the two new
    scenes' three set-ups, the three runs from 3 to 20 m, both walks,
    the thin shape's two hours, the rim with no node drawn, the nodes
    near and far and through the full turn came out as above, their
    logs the mend's to the byte; of the rim's three with the nodes drawn
    one counts a pixel more by one level (18,051). The walks' bar,
    nothing differing past 22.2 m, held here and in three of the four
    runs before: in one run of the second mend's a frame at 25.9 m came
    out three pixels a level apart, and shot again 200 times those same
    three pixels came so four times, twice with the switch on and twice
    with it off, so that is the same held frame a pixel out and not the
    reading. The pairs once more (no bar): the GPU's median on less off
    -0.15, -0.08 and -0.10 ms where nothing has a share (-2.21 to 0.26
    over the twelve, the machine not still) and -0.06 and 0.14 ms with
    the demo in view. Not run on a Mac.
  - **Not exercised:** E57's thin shape beside a share that follows the
    Core's own cut. The demo leaves the Core's sand as it was, so the
    layer's texels are whole under it and the thin shape has nothing to
    lean to; with lone cells cut beside its shares the two lines that
    take the shape away were seen to run and how far they reach
    (*Verified*), but a cell cut under a share is then whole sand in the
    fine ground and bare in the Core, which no game will lay. The build
    spec's "no outline along the cells" is seen as it is meant first
    where a hand's cut is the Core's own (the game's G2), and is a gate
    of that stage, as ruled on 2026-11-21. Ruled the same day: past the
    heightfield's own side this reading stands as the shader's letter
    has it, no share mixed in, with no picture asked for, since the
    game's window never stands at the field's side, and E8 writes that
    under *Left as it is* (*Past either side*); at 20 m a groove must
    still show and no more is asked (*Verified*).
    Nor: a share blended in over a tick; a window whose side is the
    heightfield's own; a heightfield with a window under a layer that
    does not stand on level ground, or under none; the Scene view; a
    path-traced frame; a Game view of other than 710 rows; the
    steepening across the view judged by more than these pictures (the
    spec's own fallback is the share as it is); a machine that refuses
    the texture; a development export; a Mac.
  - **Left as it is:** near the camera a groove's edge is drawn softer
    than E4 drew it. E4 cut the layer by the height of the fine mesh,
    crisp at every edge; a pixel that is all fine is now cut by the
    spread, a ramp a fine sample wide where the edge lies across the
    view's way and stepped by the samples where it is slanted, which the
    demo's pictures on the pad show (the 4,372 pixels). That is the
    reading the build spec gives a pixel until E6 reads the sixteen
    samples and cuts within half a pixel out to 4.5 m. The far reading
    is painted where the mesh is, the detail's past the fine nodes. Fine
    ground has no bank's light and no shadow of its own: E6 and E7. Two
    held scenes more are in the scenes' script for the stages after
    this, the demo from 10 m and from 20 m, which a stage that changes
    only the nearer reading leaves to the bit.
- **E6: the exact reading, the view ray and the bank's light** (no ABI
  change; behind `set_raster_debug`'s `heightfieldFine`, the ray behind
  its new `heightfieldFineMarch`; the object program's fragment stage,
  `SceneRenderer.cpp`, the switch in `RasterDebug.h` and
  `GameHostCommands.cpp`, and words in two files).
  - **The exact reading.** `kFragmentShaderHeightfieldFine` gains
    `HeightfieldBanked` (the bank's height drawn and its steepness),
    `HeightfieldFineGround` (the sixteen samples round a point by the
    cubic B-spline: its height and slope) and `HeightfieldFineMeets`
    (where a view ray meets the banked ground). A pixel whose share of
    the window is over none weighs the exact reading by how much wider
    than the pixel a fine sample is (`fineExact`: whole while a sample
    spans two pixels, none once it spans one); there it reads the
    sixteen, and where its share is near whole and a bank is near (the
    mesh more than 0.3 mm off the banked ground at the pixel, or ground
    standing toward the eye within the reach a bank's height gives the
    ray) it follows its view ray from where the ray is as high as the
    bank's top to where it is down at the floor, eight even steps, three
    halvings and a straight line, and reads the sixteen again where it
    met the ground; elsewhere two steps of Newton, the ground taken as a
    plane. The layer is cut there by the height met, within half a pixel
    (the far reading's standing share and this cut weighed by
    `fineExact`); the normal is that ground's; under a layer that stands
    on level ground its shape is level under a bank's top and all of the
    bank's slope is handed to the layer as its lip's (`fineBankSlope`),
    so E57's own light lights and holds it, the crease is the bank's
    foot's (`fineUnder`) and the bare ground's beside it (`fineBeside`),
    and E57's hold takes the bank's `faceShade` and `faceGain` where
    there is a share (with none, the two `mix` are their first
    arguments, and E57's lip is held as before). The heightfield's own
    shadow, `fineSunlit`, stays at none (E7).
  - **Parted from the build spec.** (1) The build spec stepped the march
    on four filtered reads of the window's texture
    (`HeightfieldFineHeight`: the sampler's filter between two samples
    set to weigh them as the spline weighs each pair), and asked them
    within 0.1 mm of the sixteen; its section 8 named the remedy if a
    driver's filter is coarser: the steps read the sixteen, four times
    the reads. On this machine (NVIDIA 621.24, an RTX 5080) a debug
    build drew the difference at every pixel that reads exactly, from
    the toy's two eyes and from 2 m square to a line: 0.017 mm on
    average, 4.2 per cent of 735,000 pixels at 0.1 mm or more, 0.24 mm
    at the most (the build spec's model held weights to 8 bits and found
    0.07). So each step reads the sixteen, and `HeightfieldFineHeight`,
    left with no caller, is not in the tree; a following pixel reads
    about 144 texels for its steps where the build spec counted 36. (2)
    The engine's `CLAUDE.md` switch list is not brought up to date (as
    at E5: the builder is a workflow's agent); it is E8's, with
    `heightfieldFine`'s, as ruled on 2026-11-21. (3) The spec's 17:30
    and 19:00 are after sunset on Sands' day (the sun 5.1 and 22.9
    degrees under the horizon at latitude 35, day 320): both are shot as
    they are, and a low sun as at E5, 16:45 (3.4 degrees) and 16:00
    (11.4). (4) "Against E57's own pictures": a 10 cm spoon stroke of
    the Core's own laid beside the demo in the same picture, its lip
    read the same way. (5) The build spec's gate on the low eye's floor
    along a 30 degree groove has it "no more than 1.5 px over the
    prototype's still, and steady within a pixel along it". The first
    half holds. The second, read as its words most plainly go, the drawn
    floor less the true one from place to place within a pixel from
    least to most, fails: 1.28 px over the 44 places (-0.63 to +0.65),
    and the gate's own log says so. Read as each place within a pixel of
    the true floor (0.65 at the most), of the places' mean (0.69) or of
    the mean of the two places beside it (0.99), it holds. Those
    readings were taken after the first one failed. The builder's reason
    for them: each of the two edges is read to about 0.3 px (the three
    readings part by that much where a bank is in shade), and drawn less
    true has a standard deviation of 0.34 px over the places, two
    neighbours up to 1.17 px apart; a spread of that size from the
    measure alone would give a range of over a pixel across 44 places.
    Whether it is the measure's or the picture's was not told apart.
    Which reading the build spec meant is the lead's to rule, and until
    then the gate is not counted as held.
  - **Verified** on Windows (cl.exe 19.44, RTX 5080, NVIDIA 621.24; the
    Debug editor built with both players taken out of the build tree
    first, dev.py's key `9b2a401932cf`, and after the review the same
    with its two comments more, `ed05d84c977d`, on which every gate was
    run again, and after a recheck once more in an editor of that build
    started anew; the bundle's four runtimes each build's by their bytes
    and times; the game the Sands worktree at `ac55be9`, compiled whole
    against the tree, 73 of 73 files). *The build before*, E5's, was
    shot again before anything was built: sixteen scenes 0 pixels from
    its baseline, the counts the same bytes. *The switch off:* sixteen
    scenes 0 pixels from E5's build with it off. *On:* the eight scenes
    with no share and the demo from 10 and 20 m 0 pixels from E5's build
    (no exact reading there); the demo near the camera on the pad 14,251
    pixels apart (64 of them outside the grooves grown 16 pixels, 8
    levels at the most), on the dune's flank and the face 40,868 to
    51,600 (its ring cells now lit by the fine ground's own slope:
    outside the grooves grown 16 pixels mostly by a level or two, 6,154
    to 10,508 pixels, and by 4 levels or more at 1 to 101, up to 11 on
    the flank and 12 on the face); each of the six the same bytes in two
    set-ups more; every count E5's, on and off, the samplers 16 and 7,
    `failedPrograms` empty. On the build after the review the same,
    every picture build 3's but a_far's, a pixel apart by one level in
    the game's HUD (at 1232, 79, on the white ring round its map, green
    232 where the baseline has 231) with the switch on and off. Set up
    and shot twice more, as ruled on 2026-11-21 for a held scene that
    differs: with the switch on one shot apart and one 0; with it off
    both apart, so by that ruling's letter the scene's gate failed on
    this build with the switch off, and the three shots taken after them
    (one 0) do not undo it. In an editor of the same build started anew
    after a recheck, every gate run again, the chain's shoot had a_far 0
    pixels apart with the switch on and off, so on that shoot its gate
    holds as ruled. It is the held frame a pixel out (ruled on
    2026-11-19 not to be E58's to chase), at E5's own pixel: the scene
    has no share, with the switch off no fine code runs, and the pixel
    is the HUD's, so it is not taken for E6's reading. But on this build
    it came in 18 of 33 shots, 14 of 21 in the editor the review's mend
    started (7 of 9, then 4 of 6 and 3 of 6 hours later) and 4 of 12 in
    the one started anew (3 of its first 6, then 1 of 6), where E5's
    build showed it once in seven and build 3 in neither of its two;
    each a set-up of its own, the same pixel by one level each time,
    while every other scene and every gate's log but the timing pairs'
    came out the same from one editor to the other (one named picture
    apart by one pixel, in the HUD's map too). Why it comes so often now
    is the lead's to look into. *Measured against the demo's ground
    worked out again* (the game's demo, integer for integer, in a script
    beside the tree, 320 of its fine samples read back through
    `game_ground` and none apart; each view ray cast exactly onto the
    banked spline; a drawn edge read where a pixel's colour, as a sum of
    the sand's and the floor's beside it, is half of each; two other
    readings beside it, which part from it by up to 0.3 px where a bank
    is in shade), at 1080 rows, the stage camera: *the foot line*,
    twenty places along a 7 degree line 2 m off and 1.73 m up, from each
    side: the drawn far foot less the cells' own within 0.47 and 0.34 px
    (0.45 and 0.30 with the march off: a foot that faces the eye was
    drawn right before); *the near edge*, across the line at fifty
    places from the toy's two eyes, at 7, 15 and 30 degrees to the
    cells: within 1.07, 0.92 and 0.85 px from the high eye and 0.89,
    0.69 and 0.69 from the low, where with the march off it is 2.20,
    2.61 and 1.78 and 1.90, 1.44 and 1.37 off at the most, the last two
    under the bar of 1.5, so from the low eye at 15 and 30 degrees the
    bar alone would not catch the saw (the build spec's model of its
    first design, which did not follow the ray, put the near edge 4.45
    to 5.19 px off from the high eye; the pictures give about half
    that). Fitted along the line at the period a slanted edge steps
    across a row of samples (2.5 cm over the slant's sine), the near
    edge with the march off swings by 1.23, 1.12 and 0.24 px from the
    high eye and 0.36, 0.11 and 0.06 from the low, with it on by 0.30,
    0.19 and 0.11 and 0.08, 0.07 and 0.05: the measure sees the saw at 7
    and 15 degrees from the high eye and at 7 from the low, hardly at 30
    from the high and not at 15 and 30 from the low, where the march off
    shows as the edge drawn 0.69 and 0.44 px off on average (0.14 and
    0.12 with it on). The far edge within 0.80; *the low eye's floor*
    along the 30 degree line, 44 places: 2.1 to 6.7 px narrower than the
    toy's own still (kazima-serbest-alcak.png, its pixels times 1.268
    for ours), so nowhere over it, as the build spec asks; drawn less
    true across the line (the true floor 6.4 to 12.0 px there) -0.63 to
    +0.65 px, 1.28 px from least to most, which does not hold the build
    spec's "steady within a pixel along it" read as that range and holds
    it read as each place within a pixel of the true floor (0.65 at the
    most), of the places' mean (0.69) or of the mean of the two beside
    it (0.99): *Parted* (5), not counted as held; *a groove across the
    view*, the 7 degree line square to the eye from 2 to 9 m, standing
    and walked toward it 20 cm a stepped frame, the march on and off:
    across 4 to 6.5 m the drawn floor band's middle off a straight line
    by 0.77 px at the most (0.54 off); its far foot, read by the true
    foot's place where the true floor is two pixels wide or more (to 5
    m), by 0.51; and the far foot as drawn, read with no model from the
    band itself, so also from 5 m on where the true floor is under two
    pixels, by 0.56 at the most where it reads (0.71 with the march off,
    every pose), the two readings within 0.06 px of each other where
    both read and the band is two pixels or more (0.61 at one column at
    5 m). But from about 4.8 to 5.6 m, where the exact reading fades,
    the march on draws the groove's floor at part of its colour at every
    pose shot standing, and walked the same (0.53 at 5.2 m by the
    recheck's reading): its palest pixel, as a share of the way from the
    sand to the floor against the same at 2 m, 0.81 at 4.8 m, 0.67 at
    5.0, 0.54 at 5.2, 0.68 at 5.4 and 0.82 at 5.6, whole at 4.5 m and
    from 6 m, and whole at every pose with the march off. The cause,
    measured: F1 mixes the exact reading's cut, at the true place, with
    the far reading's, where the mesh is, 2.7 to 3.0 px higher in the
    picture, by `fineExact`, whose weight by F1's own lines is 0.81,
    0.68, 0.53, 0.38 and 0.23 at those five poses (in the stage camera's
    field of 60 degrees the exact reading is whole to 4.2 m and none
    from 6.1 m); so the floor is drawn twice, each in part: the palest
    pixel is within 0.06 of the larger weight, and a column as drawn is
    the weight times the true floor and the rest times the picture with
    the march off within 0.03 to 0.09 (root mean square of the floor's
    shares down the column), where the better of the two alone is 0.10
    to 0.25 off. With the march off both readings land where the mesh is
    and coincide. Walked toward, the groove pales and comes back across
    that stretch; at 5.2 m it is a stripe 6 px tall at half the floor's
    colour with no edge to read, its middle straight within 0.41. There
    the far foot read as drawn is that mixed band's upper contour: at
    the true foot while the exact reading weighs over half (to 5.0 m,
    where it agrees with the reading by the true foot's place), and from
    5.2 m the far reading's, about 3 px above it, with the true floor
    drawn below it in part. So from 5.2 to 5.6 m the build spec's foot
    line, the edge of a floor drawn whole, was not read, and the gate is
    not counted as held there (*Left as it is*). The band's middle less
    the true one's is -0.06 to -0.39 px on average a pose to 4.6 m
    (single columns -1.06 to +1.01), then up to 3 px high by 5.4 m as
    the far reading takes the exact one's weight; *the bank's light*
    (the line laid square to the sun, seen along it from 1 m before it):
    a face toward the sun 0.99, 0.96 and 0.64 of the level sand beside
    it at 13:00, 16:00 and 16:45 (1.01 at the most over any 5 cm of the
    line), one turned away 0.67, 0.55 and 0.53 (0.48 at the least over 5
    cm; 0.25 by decoded luminance), after sunset 0.43 to 0.97, the same
    within 0.03 with the clouds drawn (the fair sky); E57's lip on the
    Core's stroke beside it, read across its band, 0.90 to 1.24 at its
    brightest and 0.62 to 1.01 at its darkest, the bank's 0.90 to 1.12
    and 0.32 to 0.90; the hold seen to work, on the demo's patch from
    the toy's high eye with the sun's shadow left out, the bank's hold
    taken off (`game_sand`'s `bankFaceGain` -1, `bankFaceShade` 1)
    against the game's own (0.3 and 0.75): at 16:00 a face toward the
    sun 1.07 of the lit sand without it and 1.01 with it (1.22 and 1.06
    by decoded luminance), one turned away 0.36 and 0.55 (0.13 and
    0.27); at 13:00 0.99 and 0.98 toward, 0.46 and 0.67 away; *the
    crease*, along the far foot of the 7 degree line in thirteen steps
    of 5 cm against the sand beside it, within 3.5 per cent of its mean
    at 13:00 and 8.5 at 10:00. The named pictures are with the game's
    concept drafts (`build/look/e6-*`): the demo beside the toy's two
    stills at the Core's fade and the toy's, the near edge with the
    march on and off, a groove across the view from 6 m and from 4.5 to
    6 m with the march on and off (`e6-across-fade-on-off.png`, seven
    distances a row, the march on at the left), grooves running away
    from 4, 5.5 and 8 m, a camera 0.3 m up, after sunset and dusk, the
    bank's light at the five hours. The timing pairs (the march and the
    switch, off against on) ran with the frame at some 260 ms of GPU,
    the machine not drawing at speed, and give no figure. The GLSL was
    read for what Apple's GL 4.1 would refuse: loops with a `return`
    inside another's, `texelFetch` with `&` in a loop, one `textureLod`
    at a fractional level, an `out` argument; nothing beyond section 8's
    list. *By its verifier*, on a build of the tree as committed (the 24
    objects that read a changed file and both players taken out of the
    build tree first, dev.py's key `ed05d84c977d`, the bundle's four
    runtimes that build's, Sands compiled whole against it, 73 of 73
    files): every gate above run again, each log the second mend's to
    the byte, every picture on and off the second mend's but a_far with
    the switch off, the HUD's pixel at (1232, 79) by one level, which
    set up and shot twice more each way came out 0 pixels all four
    times, so its gate holds as ruled; the twenty-two named pictures the
    same bytes. The four reads against the sixteen drawn again by the
    debug build (`HeightfieldFineHeight` put back for it and taken out
    after): at 3,000 places from the toy's two eyes and 2 m square to
    the line 0.2 mm at the most, the scale's end, and 3.9 to 4.2 per
    cent of the 735,000 pixels that read exactly at 0.1 mm or more, so
    the bar fails again and the remedy stands. The tree built again
    after it, the same key and runtimes, draws the sixteen scenes with
    the switch on as the chain's shoot to the bit, its counts the same
    bytes. And the low eye's floor along the 30 degree groove read the
    same way off the toy's own still: off a smooth curve along the
    groove (a quadratic in the place along it, since the floor narrows
    with distance) ours wanders by 1.62 px from least to most and 0.84
    at the most, the true floor by 0.93 and 0.53, the still's by 2.27
    and 1.26, so the approved page is not steady within a pixel by the
    range either: for the lead's ruling on *Parted* (5). Not run on a
    Mac.
  - **Not exercised:** the bar of 1.3 on a bank toward the sun as the
    pixels read it. The hold is on the sun's share of a face's light,
    which the build spec's model held to 1.3 times the level sand's; the
    pixel also holds the fill's light and is read after the tone curve,
    so a face the hold takes from 1.07 of the sand beside it down to
    1.01 (1.22 to 1.06 by decoded luminance; the patch at 16:00, the
    sun's shadow left out) comes nowhere near 1.3 with the hold or
    without it, and that bar cannot fail on pixels here. With the sun's
    shadow drawn, the line's far wall lies in its near wall's shadow
    under a sun of 11 degrees and less, and on the patch the faces
    toward the sun are shaded by the cascades (0.56 of the lit sand).
    Nor: a share blended in over a tick; the Scene view; a path-traced
    frame; a Game view of other than 1080 rows but the scenes' 710; a
    driver with a finer filter, where four reads would do; a Mac.
  - **Left as it is:** past where the exact reading ends (4.5 to 6.3 m
    from an eye 1.7 m up at 1080 rows by the build spec's figures; 4.2
    to 6.1 m in the stage camera's field of 60 degrees) a groove is
    painted where the mesh is, the detail's past the fine nodes, up to 3
    px off its true place, and from 8 m a groove that shows no floor
    draws 2 px of it (the build spec's section 8); across the stretch
    where the reading fades the far reading is not eased in but drawn
    beside the exact one, each at its weight in `fineExact` and about 3
    px apart, so a groove across the view is drawn twice in part and
    pale, half its floor's colour at its palest (5.2 m from an eye 1.73
    m up at 1080 rows, 0.54; 0.67 to 0.82 at 4.8 to 5.6 m), and pales
    and comes back as one walks toward it; with the march off, both
    readings where the mesh is, it is whole; there the build spec's foot
    line was not read from 5.2 to 5.6 m. F1's mix is the build spec's to
    the letter, and how to mend it is the lead's to rule: the build
    spec's section 8 names one remedy, not built (the exact reading
    faded by the pixel's span across the edge, the two spans weighed by
    the ground's own gradient, which costs the sixteen reads on more
    pixels), and another would move the far reading toward the exact
    one's place as it fades; the march follows a ray no further than
    four samples either way, the build spec's number, so where the mesh
    under a pixel is the detail's (no fine node there: fewer allowed
    than the view holds tiles, which is the setting section 6 of the
    build spec names to lower on a weaker GPU, or past their reach) and
    it stands higher over the floor than the ray falls in 10 cm, the ray
    stops short of the floor and the floor is drawn into a bank that
    faces the eye: from the toy's low eye with `game_sand {"fineNodes":
    0}` the far edge up to 2.60 px off across the 7 degree groove (5 of
    50 places not found within the measure's window) and 2.25 across the
    30 degree one, where with the game's 64 nodes it is within 0.80 and
    0.51, the high eye within 0.47 and 0.52 either way; a model of the
    march over a level mesh at the sheet's top gives up to 2.55 px with
    four samples and 0.27 with eight. From an eye 1.73 m up the ray
    falls less than 3 cm in 10 cm past 5.8 m, where at 1080 rows the
    exact reading is fading out (gone by 6.3 m) and at 2160 rows still
    whole. Whether the march is to reach further (eight samples, or
    `ahead` taken down to the floor where the mesh is not a fine node)
    is the lead's; a bank's face in shade draws the layer's ripples and
    grain as dark tufts, plain from the low eye, since the demo leaves
    no fresh sand's mark on its cuts (a cut of the Core's will, which
    stops the ripples and not the grain); the bank's own shadow and the
    shadow it throws are E7's; the spec's `float drawn` is worked out
    and read by nothing until E7's block.
- **E7: the fine ground's own shadow** (no ABI change; behind
  `set_raster_debug`'s `heightfieldFine` and the bank's `shadow`, which
  a game sets, Sands at 0.85 and 0 to leave it out; the object
  program's fragment stage, `SceneRenderer.cpp`, and words in
  `Heightfield.h`, `HeightfieldGlsl.h`, `RasterDebug.h`,
  `GameHostCommands.cpp` and `SCENE-OBJECTS.md`).
  - **The shadow.** `kFragmentShaderHeightfieldFine` gains
    `HeightfieldFineSunlit`, to the build spec's letter: from the point
    the pixel's view ray met (E6's `travel`), at the height the ground is
    drawn there, twelve even steps of 1 cm toward the sun, each reading
    the height baked for a sample's corner (the texel's g over its a),
    where a share is drawn; the point starts no lower than that same read
    has it at the point itself, so a hollow foot that looks at the sun
    is not shaded by the ground it stands on; what a step clears by is
    softened over 0.3 of the sun's rise there and a millimetre, so level
    ground is lit whole; a face whose drawn slope turns from the sun is
    left out (it is in its own shade, held by its layer as E6 holds it).
    F1's last block weighs it by `fineExact` while the bank's `shadow` is
    over none and the sun over 0.02 up, and F3 takes the lesser of the
    cascades' and the bank's shadow times `shadow`, a cloud's shadow and
    E57's lip's multiplied in after it (parted, (7)). `SetBank` holds
    the bank's `shadow`, `shade` and `faceShade` to 0 to 1, one that is
    no number none (the review's: past 1 the mix took the sun below
    none; every value a game passes today is kept). A pixel reads 13
    texels more for it. `Heightfield.h`'s head loses its paragraph that
    said the renderer's half was to come (ruled 2026-11-19 to go with
    this stage); every comment there and in `HeightfieldFine.cpp` that
    says how the window is drawn was read against the code as it stands
    and holds (the shares' rule and the ramp the nodes give way by,
    E4's; the two rings a view ray is followed over, E6's; the bank's
    `shadow` "as far as five fine samples can throw it", this one's).
  - **Parted from the build spec.** (1) Its 60 degrees: a bank stands
    52 to 61 degrees over its lower half, so a sun 60 degrees up casts
    no shadow on the floor beside it (the demo's ground worked out
    again: no floor pixel whose ray toward the sun passes even half a
    millimetre under it); there the gate's first half is empty and was
    read at 15 and 30 degrees, and 60 degrees reads the acne. (2) The
    ridge: the game's demo lays no two grooves side by side, so a copy
    of the game at `ac55be9` with four strokes added to its demo (two
    pairs, their ridges 40.5 and 61 mm across at the foot line, out of
    git, in the stage's scratch) was opened in the editor for that gate
    alone. (3) "No pixel darker than open floor by over a twentieth" was
    read as each pixel against itself with the shadow left out: against
    open floor's mean the foot and the floor before it read 0.76 to 1.06
    by grain and E6's crease, with the shadow and without it alike. (4)
    The occlusion's 5 per cent: the scene's ambient occlusion dims a
    groove's floor by 6.1 to 6.7 per cent, and dims open floor by 4.6 to
    6.7 per cent in the same pictures, so against open floor the groove
    is within 1.7 per cent; the build spec's bar, read on the groove
    alone, is not held. Those grooves' floors are mostly sunlit, and
    the occlusion takes only the fill's light (E32): read on the floor
    this stage puts in shade (the floor gate's pose and classes, the
    shadow at 0.85), it dims that floor to 0.656 and 0.741 of itself at
    15 and 30 degrees while it dims open floor in the same pictures to
    0.940 and 0.961, so a bank's shadow is a quarter to a third darker
    for the occlusion; whether that blots a 3 cm bank is the lead's. (5)
    The sun at each elevation is put by `set_sun_time` during a held run
    (noon, at the latitude that gives it), the run's world only. (6) A
    picture against itself with the shadow left out is two runs, each
    with the bank handed over as it begins: `game_sand` in the middle of
    a run lays the sand again and the picture is not the one before
    (42,138 pixels apart). (7) F3: the build spec takes the lesser of
    the fine shadow and `visibility`, which the line before has made the
    cascades' times a cloud's shadow; under a cloud the lesser was the
    cloud's and the bank's shadow was lost (the review's arithmetic: at
    a cloud's 0.4 every pixel that keeps half the sun or more drawn as
    open floor). The build spec's reason for the lesser is the
    cascades alone, so the lesser is taken with the cascades' and a
    cloud's shadow, and E57's lip's after it, are multiplied in
    (`min(SunVisibility, fineSun) * cloudLight`; a face turned from the
    sun keeps `fineSun`, as the lesser with 1 gave it). With `bankShadow`
    0 `fineSun` is 1 exactly and the line is E6's to the bit. Under a
    painted cloud's shadow over the whole demo (`set_clouds` in the run,
    cover 1, the scene's 0.6), each shadowed pixel at 0.85 over itself
    at 0 has a median of 0.70 and 0.60 at 15 and 30 degrees (0.82 and
    0.82 before the change; 0.65 and 0.63 in the same frame with the
    clouds off), and as many of them untouched as in the clear (2.7 and
    0.6 per cent, where the cascades shade them as much already; 3.9
    and 0.6 before). (8) The floor gate's second half, "not with 0": with
    `bankShadow` 0 and every switch as shipped the floor on the side
    from the sun is still 0.88 and 0.93 of open floor at 15 and 30
    degrees, the cascades taking 4 to 7 per cent there (0.946 and 0.968
    with them off) and the occlusion 5 to 10 (0.968 and 0.976 with it
    off); it is open floor's (1.007 and 1.006) only with both off, and
    that is how the half was read. (9) The ridge: of the eight cases the
    gate script fails four. 30 degrees off square under 12 degrees, the
    4 cm ridge: 60 of 453 points under half the median depth (0.297),
    down to 0.014, a run of five along the middle line at one end, the
    far edge in teeth: the bar is not held there (56 points and 0.026
    with the cascades off, so it is the fine shadow's own). Square to
    the sun at 20 degrees, the 4 cm ridge: one piece (0.094 to 0.126),
    but a tenth deep, under the script's own floor of 0.15 for a shadow
    that shows (0.124 to 0.157 with the cascades off): the build spec's
    bar is one piece, which holds, and the shadow is that shallow by its
    soft law, the ray a few millimetres under a ridge 4 to 5 cm off
    softened over 5 to 7 mm (read off the law, not measured). 30 degrees
    off at 20 degrees, the 6 cm ridge: one point under half (0.167
    against 0.373) on the middle line at the shadow's end, where the
    model has the ray 3.1 mm under the ground, against the 3 mm the
    model counts a point in the shadow from: the shadow's soft edge
    crossing the line, not a hole. 30 degrees off at 20 degrees, the
    4 cm ridge: the model has no point of the three lines in its shadow
    at all, so it is not shown.
  - **Verified** on Windows (cl.exe 19.44, RTX 5080, NVIDIA 621.24;
    build 1214's number, dev.py's key `94f0a4ba97ac` as committed, the
    verifier's (`51569d7e196a` after the review's mend, its F3 comment
    worded otherwise; `e30f1beb17d9` before it, every gate's picture the
    same but under a cloud), built with both players taken out first, the
    bundle's four runtimes that build's, Sands at `ac55be9` compiled
    whole against it, 73 of 73 files, `failedPrograms` none, the
    samplers 16 and 7): the build before (E6's,
    `ed05d84c977d`) shot again first, sixteen scenes 0 pixels from its
    baseline and its counts the same bytes. The sixteen scenes: with the
    switch on, a, a_far, b, marked, pressed, d, c, c_back, demo_face,
    demo_face_cut, demo_far and demo_fade 0 pixels from E6's, demo and
    demo_cut 2,760 (at 10:00, the shadow along the grooves), demo_flank
    and demo_flank_cut 131; with `bankShadow` 0 handed over as each run
    begins, all sixteen 0 pixels and the counts the same bytes; with the
    switch off fifteen 0 pixels from E6's own off shoot and a_far the
    HUD's pixel at (1232, 79) by one level, set up and shot twice more
    the same (ruling 2026-11-21 on a held scene that differs), each of
    the three 0 pixels from E6's build shot this day: E6's off shoot
    holds that pixel's other value; every count E6's; the six demo
    scenes 0 pixels in two set-ups more. At poses of the demo worked out
    again, 1080 rows, each picture against the same frame shot again
    with the shadow left out and a third with it in again (0 pixels from
    the first, every time): the floor in a bank's shadow on the side
    from the sun (the model's ray toward the sun 3 mm and more under the
    banked ground within 11 cm) against open floor, 15 degrees 0.574
    (0.876 without the shadow; 0.821 and 1.007 with the cascades and the
    occlusion both off), 30 degrees 0.581 (0.927; 0.753 and 1.006), each
    shadowed pixel 0.47 to 1.00 of itself without (median 0.65 and
    0.63; 1.00 where the cascades shade it as much already); a bank
    facing the sun 20 and 7 degrees up, its foot (574 and 124 px) and
    the floor before it (333 and 62) 1.0000 of themselves without the
    shadow at every pixel; faces turned from the sun (556 px) the same
    pixels at every sun, but two at a face's edge, where a pixel's ray
    can meet other ground within a pixel; a lit face toward a 60 degree
    sun, sunShadows on against off, its mean 1.0000 of itself, its
    deviation 3.806 against 3.805, the difference's 0.027; the occlusion
    off against on, the groove's floor from 2 m and from the toy's high
    eye 0.939 and 0.933 of itself, open floor 0.954 and 0.933, and the
    floor in a bank's shadow 0.656 and 0.741 at 15 and 30 degrees (open
    floor 0.940 and 0.961); under a cloud's shadow, parted (7). The ridge
    between two grooves (the probe's copy), on the floor of the groove
    it shades, every 2 mm on three lines: square to a sun 12 degrees up
    the 4 cm ridge's shadow 0.28 deep (median; 0.26 to 0.30) and the 6
    cm's 0.33 (0.29 to 0.38), at 20 degrees 0.10 and 0.42, no point under
    half its median; 30 degrees off square, the 6 cm ridge's 0.33 and
    0.37 (one point at the edge under half at 20), and under 12 the 4 cm
    ridge's 0.30 but 60 of 453 points under half of it at one end of the
    stretch, down to 0.014, a run of 10 mm along the middle, where the
    model has the ray 5 to 6.5 mm under the ridge, and the shadow's far
    edge broken into light teeth about a sample apart; at 20 degrees
    that ridge's shadow does not reach the floor (each case, parted
    (9)). The shadow on a groove
    across the view, a sun 15 degrees up: each shadowed floor pixel 0.72
    of itself without it at 3 m (the exact reading whole), 0.88 at 4.5 m
    (0.94), 0.92 at 5.2 m (0.53), none seen at 6 m (0.02): it fades with
    the exact reading, across the pale band ruled on 2026-11-21. Named
    pictures for the look, `build/look/e7-*.png`, shot again on the
    mended build: the toy's two eyes at 13:00, 17:30 and 19:00, clouds
    off and on, beside its stills; the fade at 25 and 30 mm; the line
    running away from 5.5 and 8 m and a camera 0.3 m up, at 13:00 and
    16:45; the ring's rim on the 20 degree face at 16:45, 17:30 and
    19:00. **Time** (the first figures of E6's march too), on the build
    before the mend, the GPU drawing a frame in about 5 ms (the pairs'
    own gpuMs 4.2 to 5.5), `measure_render` four pairs of 2 s each way:
    at (a), demo and demo_cut at 710 rows and from the toy's low eye at
    1080, `heightfieldFineMarch` on less off -0.05 to +0.03 ms (median),
    `heightfieldFine` -0.21 to +0.11, the shadow (`bankShadow` 0.85 less
    0) -0.01 to +0.10, every pair's spread -0.3 to +0.5 ms (one pair
    2.1, the first after the sand was laid again): none is told from
    nothing on this GPU. On the build as committed, scene (a) drawn in
    a GPU median of 5.5 ms with nothing changed, the same pairs: the
    march -0.03 to +0.04 ms, `heightfieldFine` -0.17 to +0.08, the
    shadow -0.18 to -0.02, every pair's spread -0.5 to +0.7 (two pairs
    -1.6 and -1.9, each a slow frame with the shadow left out): none
    told from nothing either. Not run on a Mac.
  - **Not exercised:** a share blended in; the Scene view; a path-traced
    frame; a Game view of other than 1080 and 710 rows; the shadow on a
    face of a dune (the demo on the face was shot at 10:00 and the ring's
    rim at dusk only); a weaker GPU; a Mac.
  - **Left as it is:** the steps read the heights baked at sample
    corners, so where a thin ridge's shadow falls at a slant under a low
    sun its far edge breaks into teeth about a sample apart and a narrow
    ridge's shadow thins at one end (the build spec's model gave the
    same, its longest run 10 mm; its named next step is to step on the
    banked spline itself, four reads a step, which is the lead's to
    rule); the scene's ambient occlusion dims a groove's floor by 6 to 7
    per cent, about as much as it dims open floor, and the floor in a
    bank's shadow by a quarter to a third, where the fill is most of its
    light (the lead's to rule whether that blots the bank); the shadow
    fades with the exact reading and is gone by 6 m from an eye 1.73 m
    up at 1080 rows, through the pale band ruled on 2026-11-21, where it
    is drawn at the exact reading's weight on the exact reading's place.
- **E7b: the look's first mends** (no ABI change; the object program's
  fragment stage, `SceneRenderer.cpp`, and words in `GroundLayer.h`,
  `HeightfieldGlsl.h` and `SCENE-OBJECTS.md`; behind no switch of its
  own). Asked for by the user at the look on 2026-11-21, and built from
  the lead's spec of another kind (`spec-look-mends.md`, the pad's):
  what is seen and measured, a mend suggested, and bars that bind.
  - **Steep fine ground drawn smooth (M1).** F1 keeps the slope the
    fine ground is drawn at where it is read exactly, banked
    (`fineSlope`, the length of what `HeightfieldFineSunlit` is
    handed). In the layer's block `fineSmooth`, the exact reading's
    weight times a ramp from 35 degrees (a slope of 0.7002) to 45 (1),
    takes away the grain's relief, its slope and its hollow both, and
    the ripples by the same ramp: from 35 degrees, none by 45, the
    spec's suggested fade, as the lead ruled on 2026-11-22 after the
    stage's first run (decisions-2, 95). The streaks were E54's grain,
    laid flat, lit on a bank of 52 to 61 degrees: drawn out down the
    fall, and on a face turned from the sun, held near its least
    light, lifted a pixel at a time. On the pad a bank is the layer's
    lip, its shape under it level, so the slip face's rule never saw
    it and its ripples stayed whole; in deep sand the ripples went by
    that rule already, and the grain did not. No dune is drawn steeper
    than 32.4 degrees, and no sand stands steeper than 35 but where it
    is cut or about to slide, so no untouched face loses its grain.
    The factor is applied only where it is over none. A pixel it
    reaches in none of its four samples is drawn as before but for a
    few lone pixels of a pad scene, a level each and within a pixel or
    two of one it reaches (21 in demo, 1 and 2 on the flank and the
    face; parted, 5). The speckle, the colour and the
    glints are not touched, nor E57's painted lip on the 10 cm ground.
  - **A groove drawn once (M2).** Where a pixel follows its view ray
    (E6's march) the place it reads slides from where the ray meets
    the banked ground to straight under the mesh as the exact
    reading's weight falls: the march follows a ray from the mesh
    that falls `fall` over `placeWeight`, the more steeply the more
    the spread weighs, so the cut, the normal, the lip's slope and
    E7's shadow are that place's. `placeWeight` falls in step with
    the pixel's width, from half a sample to a whole one, where the
    exact reading's weight falls by a smoothstep over the same span;
    the two are 1 together (parted, 4). And where the weight is under 1 the
    spread is read again at that same place, as finely as at the mesh
    (`textureGrad` with the mesh's own steps) and as crisp, before the
    two are mixed. A pixel whose weight is 1, or that follows no ray,
    is drawn as before. Before it the far reading painted the groove
    where the mesh is, 2.7 to 3 px above where the exact one painted
    it, and the two mixed were two pale bands (E6's measure).
  - **Parted from the spec.** (1) The ripples: the spec suggested a
    lip's ripples faded by the layer's own rule for a slip face (14
    to 20 degrees in Sands); they go by the grain's ramp, from 35
    degrees, since the streaks are the grain's and one ramp draws no
    second line. The stage's first run built the fade from 35 first,
    then left it for one from 45, none by 47, because gate 4 as the
    spec first wrote it classed M1 as ground over 45 degrees, and that
    fade kept a fringe of short streaks on a bank's shoulder; the lead
    amended the gate (decisions-2, 94 and 95) and the fade is from 35
    again. The tries are side by side in
    `e7b-grain-fade-tries-*.png`. Read beside gate 1 with no bar, the
    middle band (fine ground of 35 to 45 degrees, 3 px or more from
    steep ground, by the masks) on demo_face is 1.36 times the level
    class's roughness at 13:00 (2.22 on the build before, 0.96 there
    with the grain's relief 0), 0.78 at 10:00 (1.08) and 0.47 at 16:00
    (0.59); from the pad's high eye 2.07, 1.73 and 1.22 (2.09, 1.74 and
    1.24 before) and from its low eye 1.12, 1.54 and 1.05 (1.13, 1.54
    and 1.05), the pad's own shading there (2.95 at 13:00 from the
    high eye with the grain's relief 0 on the build before). (2) Gate
    1 at demo_face's pose: no fine ground on a face of 20 degrees
    stands under 10, so its level class is the
    face's own sand, under 25 degrees, 47 px or more from any steep
    pixel (6 cm at 1.2 m, more than the nearest ground of that pose
    needs); and its classes are the engine's own reading, painted by a
    scratch build (below), there being no model of the face's ground
    or of the player's camera. The same masks read gates 4 and 5,
    which the spec reads "by the model" (the pad's model has no flank
    or face either). (3) The lumps of a mark were not touched: the demo
    lays no mark, so no pose shows one on steep fine ground. (4) The
    slide: the spec suggested `travel` times the weight, the place slid
    back along the view ray itself. Built so (build 5), it held gates 2
    and 3, but the rows that see a far bank then read the floor under
    it, and the groove was drawn up to 2.8 times as wide as it is seen
    and 1.5 px wider than the mesh draws it (5.7 px a column at 5 m,
    where the model sees 2.0 and the march off 4.6), swelling and
    shrinking as one walks; its two reviews asked for a bar of no wider
    than the mesh draws it plus a pixel. A ray falling the more
    steeply from the mesh meets what a ray meets, a far bank as a
    bank, and holds that bar (built after the reviews). That ray fell
    `fall` over the exact reading's weight itself at first, and so
    the place hardly moved where the weight begins to fall (0.94 at
    4.5 m by doubled.py), while the exact reading's own band
    drifted toward its true place there: the band's middle turned back
    0.109 px from 4.4 to 4.6 m, which the amended gate 3 bars (A4).
    By the pixel's width the place moves from where the weight first
    falls, and the band runs on toward the mesh's without turning back
    (built after the third verifier; the place by the weight squared,
    tried, turned back 0.065 px and drew the groove 1.14 px wider
    than the mesh). But the width is not mended whole. From 5.2 to
    6 m walked, and at 5.5 and 6 m standing, the floor is still drawn
    wider than either reading it blends, the mesh's (the march off)
    and E7's exact one: by up to 0.62 px walked (5.6 m) and 0.56
    standing (5.5 m: 4.35 px against 3.80 and 2.63, where the model
    sees 1.30). That is up to 3.3 times as wide as it is seen
    standing, and 3.7 walked at 5.6 m (4.4 at 6 m, where the mesh's
    own is 4.0). It still swells as one walks in: from 5.6 to 5 m it
    narrows by 0.48 px while the width seen grows from 1.19 to 2.03
    px, less than E6's own dip (0.77 px, 5.6 to 5.2 m; 1.46 with the
    spec's slide). The bar it holds is the reviews', against the mesh
    alone; the spec's gate 3 sets none on the width. Against the break
    review's other bar, no wider than at a nearer pose, it fails at
    5.2, 5.4 and 5.6 m walked (4.08, 4.27 and 4.38 px against 3.90 at
    5 m), by less than 0.16 px at 4.4 and 4.6 m, and at 5.5 m
    standing (4.35 against 3.90 at 5 m).
    What is left is the spread's own blur over the rows that see the
    far bank. The lead took the width as built, for the user at the
    look (decisions-2, 96): the groove is one band where E7 drew two
    pale ones; if the user sees it swell there, that blur is mended in
    a stage of its own. (5) Gate 4's and
    gate 5's classes and bar, as the lead amended them (decisions-2,
    94 and 95): M1's class is where the fade is at work, fine ground
    read exactly over 35 degrees, and 2 px round it; M2's a followed
    pixel under weight 1; a pixel in neither class is taken when a
    scene has no more than 24, each a level at most and within 6 px
    of M1's or M2's class, each listed. The amendment named the first
    run's scratch mask for M1's class, its 1.8, and that mask is wider
    than the class: it was painted for the first build, whose ripples
    on a lip bank went by the slip face's rule, so it paints every lip
    bank steeper than 14 degrees too (Sands' `smoothSlopeDegrees`),
    and M2's pixels. So the class is read off a mask of this build's
    own reach, painted by a scratch build of its code (taken out
    after): white wherever `fineSmooth` is over none, a pixel counted
    when any of its four samples is. By it, in demo and in demo_cut,
    three pixels are in neither with the march on, (572, 417), (397,
    574) and (360, 602), and four with it off, those and (500, 495):
    a level each, 1 to 1.41 px from the class, on fine ground of 0 to
    17 degrees by the scratch build's probe; the flank and the face
    none. Read off mask 1.8 one is, (572, 417). A class read off a
    probe's resolved colour, the slope over 35 degrees by its green,
    leaves more, some of 2 and 3 levels and up to 9 px off; each of
    those is a pixel at an edge, the fade at work in part of its
    samples, which the mask of the reach paints and the resolved
    colour hides. The first run, with the fade from 45, had six in
    neither: (572, 417) and five on fine ground of 14 to 33 degrees
    (the probe's green is the slope's half), which mask 1.8 takes by
    its lip banks, not by the fade; by this build's reach (397, 574)
    is still in neither, and (500, 495) with the march off. What was
    shown of them: gone with the grain's
    fade alone taken out; the same to the bit with it written three
    other ways; E7's picture with both mends behind a condition never
    taken; there with the bloom off, and on this build the bloom off
    changes the same pixels as it on. What carries them was not
    found; the lead read the bloom's shaders, the occlusion's apply
    and the target and found no pass that carries a colour to a
    neighbour but the bloom. Taken as harmless, not as understood.
    (6) Gate 6's crease along the foot at 10:00: its bar,
    a tenth of its mean, is read with the bank's shadow 0, as the lead
    ruled (decisions-2, 97), since the tenth was E6's, set when a bank
    cast no shadow. With the shadow on the crease is E7's shadow of the
    bank along its foot, which wanders with the cells' foot line: E7's
    own picture reads 0.198 of 0.708, 0.190 with the grain's relief 0,
    and with the bank's shadow 0 E6's own 0.085 of 0.782 to the digit;
    this build 0.212 of 0.718 with it on, the figure said, and with it
    0 0.063 of 0.792 (0.053 at 13:00), within the bar. It belongs to
    the look with how deep a bank's shadow is (spec-look-mends.md,
    section 6).
  - **Verified** on Windows (cl.exe 19.44, RTX 5080, NVIDIA 621.24;
    build 1214's number, dev.py's key `aa1c67d7d252`, built with both
    players taken out first, the bundle's four runtimes that build's,
    Sands at `ac55be9` compiled whole against it, 73 of 73 files,
    `failedPrograms` none, the samplers 16 and 7, the largest GLSL
    piece 11,935 bytes): the build before (E7's, `94f0a4ba97ac`) shot
    again first, sixteen scenes 0 pixels from its baseline and its
    counts the same bytes. Gate 1, the streaks, by a measure that sees
    them (each pixel's luma less its own class's mean in the five by
    five round it, root mean square; the steep class, fine ground over
    45 degrees and no floor, over the level class, under 10 degrees and
    6 cm from it, by the demo's model at the toy's two eyes, 1080 rows,
    clouds off): on the build before 2.03 at 13:00 from the high eye
    (the bar asked 2), 2.23 from the low, 1.89 on the face, 1.14 to
    1.30 at 10:00 and 16:00, and with the grain's relief 0 the steep
    class's own roughness 8.1 to 3.5 (the level class's 3.98 to 1.25
    with it, so the ratio rises to 2.80 there: the steep class's own
    3.48 is what says the banks are smooth then, beside 3.34 on this
    build); on this build 0.63 to 0.92 at the toy's eyes and 0.27 to
    0.60 on the face at 10:00, 13:00 and 16:00, each under 1.5 and
    under half of what it was where that was over 1.5; the middle band
    beside it (parted, 1). Gate 2, doubled.py's palest
    pixel of the groove's floor from 4.5 to 6 m: 0.970, 0.974, 0.974,
    0.979, 0.978, 0.982, 0.981 and 0.982 (0.962, 0.779, 0.643, 0.519,
    0.650, 0.787, 0.906 and 0.977 on the build before). Gate 3, the
    groove across the view: its band's middle off its own line at most
    0.61 px standing and walked across 4 to 6.5 m, the largest step
    between walked frames 0.52 px (5.8 to 5.6 m); its middle less the
    true one -0.48 to -0.86 px from 2 to 4.2 m walked (E6's -0.13 to
    -0.39, and E7's within 0.02 px of it by the first run's probe
    build: M1 relights the banks, which the measure's chroma reads; no
    bar there, decisions-2, 98), then -0.73 at 4.4, -0.74 at 4.6,
    -1.15 at 4.8, -1.43 at 5, -1.54 at 5.2, -1.64 at 5.4, -1.80 at
    5.6, -2.32 at 5.8, -2.70 at 6, -2.90 at 6.2, and from 6.4 m back as
    the groove shrinks under a pixel, as at E6 to the hundredth.
    Across 4 to 6.13 m, where the exact reading still weighs, it does
    not turn back between any two walked frames (the least step on,
    0.005 px from 4.4 to 4.6 m), the same to the digit in two shoots
    on two builds of this code; E6's own build turns back 0.060 px
    from 4.4 to 4.6 m (and 0.043 from 5.6 to 5.8 m), and this stage
    0.109 there while its place went by the weight itself (parted,
    4). Past 6.13 m it turns back 0.18 px from 6.2 to 6.4 m, as E6
    does. Its floor as drawn no more than 0.62 px a column wider than
    the march-off band, the mesh's place, walked, and 0.56 standing
    (the reviews' bar, 1 px, against the mesh alone; 1.47 walked
    with the slide the spec suggested): at 5 m 3.90 px where the
    model sees 2.03 and the march off 4.63, at 5.6 m 4.38 against
    1.19 and 3.76, and from 5.2 to 6 m wider than both readings it
    blends (parted, 4). Gate 4: a,
    a_far, b, marked, pressed, d, c, c_back, demo_far and demo_fade 0
    pixels from E7's; counts.json the same bytes; of the six others'
    differing pixels, read against a scratch build's masks of this
    build's own reach, where `fineSmooth` is over none, and of a
    followed pixel under weight 1: demo_flank 6,180, demo_face 13,423,
    demo_flank_cut 6,178 and demo_face_cut 13,422, all M1's; demo and
    demo_cut 5,109 each, 4,772 M1's, 64 M2's, 270 both and 3 in
    neither (parted, 5), within the amended bar (off mask 1.8, the
    first run's, 1 in neither). The six demo scenes 0 pixels in two
    set-ups more.
    Gate 5: with `heightfieldFine` off sixteen scenes 0 pixels from
    E7's verifier's off shoot; with `heightfieldFineMarch` off, against
    the build before's own (shot first: demo and demo_cut 5,071 from
    its march on), the ten 0 pixels, demo and demo_cut 4,909 each, all
    M1's but 4, the march on's three and (500, 495), and the other
    four all M1's. Gate 6, what E6
    and E7 held: the near edge within 0.66 to 1.07 px from both of the
    toy's eyes at 7, 15 and 30 degrees, the foot line within 0.39 px;
    a bank toward the sun at 13:00 1.005 of the sand beside it (1.016
    at most over 5 cm), one turned away 0.674 (0.646 at least); the
    crease along the foot, read with the bank's shadow 0, within 0.063
    of its mean at 10:00 and 0.053 at 13:00, and as shipped 0.212 of
    its mean 0.718 at 10:00, E7's shadow (parted, 6); E7's floor at
    15 and 30 degrees 0.574 and 0.581 of open floor, as at E7; a
    sun-facing foot and the floor before it 1.0000 of themselves
    without the shadow; no acne (the difference's deviation 0.020);
    the shadow through the band 0.724, 0.881 and 0.931 at 3, 4.5 and
    5.2 m (E7's 0.724, 0.876, 0.924); under a
    cloud's shadow each shadowed floor pixel's median 0.699 and 0.597
    of itself without the bank's shadow, as at E7. Named pictures for
    the user, `build/look/e7b-*.png`: the toy's two eyes at 13:00 and
    16:00, clouds off and on, beside its stills; the build before
    beside this one, three times enlarged, from the high eye, the low
    camera and demo_face; the groove across the view from 4.5 to 6 m;
    the fades tried (the first run's). **Time**, the GPU at 5.4 ms a
    frame with nothing changed, `heightfieldFineMarch` on less off over
    four pairs of 2 s (median, and the pairs' spread): at the across
    pose at 5.2 m -0.00 ms (-0.04 to +0.03) on this build and +0.04
    (-0.01 to +0.32) on the build before; from the toy's low eye +0.00
    (-0.01 to +0.04) and +0.00 (-0.03 to +0.14): nothing told from the
    spread. Not run on a Mac.
  - **Not exercised:** a mark on steep fine ground; a share blended
    in; the Scene view; a path-traced frame; Game views other than
    1080 and 710 rows; a weaker GPU; a Mac.
  - **Left as it is:** whether a fade from 35 degrees to 45 is the
    look the user wants, theirs on the pictures; the crease along a
    bank's foot at 10:00, E7's shadow wandering with the cells' foot
    line (parted, 6), seen from a low camera as soft scallops along
    the pad's rim, with how deep a bank's shadow is; where the two
    readings mix, from 5.2 to 6 m, the groove's floor drawn wider
    than either reading it blends, by up to 0.62 px walked and 0.56
    standing, up to 3.3 times as wide as it is seen standing, and
    narrowing by 0.48 px as one walks in from 5.6 to 5 m as E6's did,
    the spread's own blur over the rows that see the far bank
    (parted, 4: taken by the lead as built, for the user at the look;
    its numbers this build's); gate 4's three pixels in each of
    demo and demo_cut, and gate 5's four, a level each (parted, 5);
    and the lumps of a mark, untouched.
- **E8: the numbers and the words** (no code; no ABI change). Measured
  on Windows (cl.exe 19.44, RTX 5080, NVIDIA 621.24) with E7b's build
  (`aa1c67d7d252`) and Sands at its C5 (`e6d5783`, every hand tool cut
  on the fine cells), every pair read by the pairs' own differences (on
  less off: the median, then the least and the most) and turned about,
  the order changed each pair, but in the one run of three pairs the
  price of the pixels names below.
  - **How the GPU was timed.** On this build the Debug editor's
    `measure_render` read 13.2 to 13.8 ms of GPU a frame where E7 had
    read 4.8 to 5.5. Read beside `nvidia-smi`, the GPU stood at P3 then
    (1.6 to 1.9 GHz of 3.1, its memory at 7 GHz of 15, 12 to 23 per cent
    busy), and the span from the target's clear to its resolve is drawn
    out over the time the Debug editor's CPU takes to hand the frame in.
    With `finish` (each frame waits for the GPU before and after) the
    same frame is 2.1 to 3.5 ms. Every GPU pair below is with `finish`;
    it times the work at whatever clock the driver holds, which nothing
    here sets (a system setting, not touched): the Debug editor's first
    pairs were read beside no clock, the GPU at P3 just before them; its
    second moved between P3 and P0 within a run (1.2 to 2.8 GHz, the
    memory at 7 or 15 GHz); the export's runs stood at P0 with the
    memory at 15 GHz wherever their clock was read (all but the
    builder's), the graphics clock 2.68 to 2.87 GHz through the window's
    pairs and lower through some later ones (2.5 to 2.7 GHz, once about
    2.1 and once 1.6 to 1.7, in the march's and (d)'s pairs of the last
    runs). Other editors were open
    and drawing on the GPU through every run (the main checkout's took
    about 6 per cent of a core through the first pairs); closing them
    was not this stage's to do. The main checkout's editor and this
    worktree's, each holding Sands, take some 6 to 7 GB each of the
    GPU's 16, so an export run beside them over-commits it, and Windows
    keeps gigabytes of the three in the system's memory and moves them
    while they run (its counters, read every 2 s through the last
    runs); the price of the pixels below shows what that does. So a
    figure's spread within one run is a few microseconds to a tenth of a
    millisecond, and between runs it is wider: a figure taken more than
    once is given run by run. Without `finish` the pairs resolve nothing
    here (in the export at the display's size every frame's span is the
    vsync's 16.2 ms, ±0.08);
    E6 to E7b, timed without it at about 5.5 ms, told nothing from -0.18
    to +0.08 ms, likely for the same reason, which was not shown.
  - **The counts at (c)**, the field office's pad cut fine in spoon lines
    20 cm apart at two slants (8,730 kept cells, 10,715 detail samples
    with a share), each stepped a second before it was read: `fineNodes`
    0, 16, 32 and 64 draw 0, 15, 25 and 31 fine nodes and cast 0, 16, 32
    and 40 into the first cascade, the reach drawn 0, 3.08, 4.59 and 5 m,
    the picture's triangles 185,600, 225,200, 253,200 and 271,200, the
    first cascade's 160,000, 208,000, 256,000 and 280,000, the later
    cascades' 159,200 and 122,400 every time (taken twice, the same to
    the unit); `fineNodes` 0 is the switch off's counts exactly.
    `fineReach` 3, 5 and 7.5 at 64 draw 13, 31 and 51 (cast 14, 40 and
    64), the reach 3, 5 and 6.65 m: at 7.5 the cap binds. Section 6's
    bars hold: 271,200 against the switch off's 185,600 and 3,000 a fine
    node (278,600), the first cascade 280,000 against its 280,000, the
    later cascades the switch off's, the first cascade's fine nodes no
    more than those chosen and never over 80.
  - **The price of a fine node's vertex stage, by the repeats**
    (`heightfieldFineRepeats` 1 against 9 and against 33, ten pairs each,
    in the Debug editor's Game view of 1262 by 710, with `finish`, two
    runs, other editors open and drawing beside them): a repeat passes
    none of its pixels (the depth test), so its slope is the nodes'
    vertex stage in the picture and the first cascade together, not
    their pixels. At (c) with the game's 5 m (31 nodes drawn, 40 cast),
    the first run +0.324 ms (0.284 to 0.389) and +1.439 (1.392 to 1.492),
    0.040 and 0.045 ms a repeat; the second +0.085 (0.067 to 0.109) and
    +1.464 (1.387 to 1.504), 0.011 and 0.046. At the cap, `fineReach` 7.5
    (64 chosen and cast, 51 drawn), the first +0.618 ms (0.606 to 0.625)
    and +2.397 (2.332 to 2.468), 0.077 and 0.075 ms a repeat; the second
    +0.504 (0.476 to 0.519) and +2.526 (2.501 to 2.537), 0.063 and 0.079.
    So the slope at 33 repeats came the same in both runs and the slope
    at 9 did not, each run's spread far narrower than the gap between
    them: **the vertex stage of the 64 nodes the cap allows is 0.06 to
    0.08 ms of this GPU a frame at 710 rows**, about 1.45 to 1.55
    microseconds a node drawn, with its cast, by the slope at 33 (1.2
    by the 64 the cap casts). Their whole price, pixels
    too, in place of the coarse nodes they stand in for, is the choice's
    GPU figure below.
  - **The CPU of the choice**: `fineNodes` 0 against 64 at (c), the choice,
    the split, the masks and the nodes' draws, in the Debug editor, ten
    pairs: +0.47 ms (0.43 to 0.50) without `finish`, +0.49 (0.43 to 0.53)
    and +0.47 (0.44 to 0.49) in two runs with it. The GPU's in those two,
    the 31 nodes' pixels in place of the coarse nodes' and their vertex
    stage together, +0.10 ms (0.06 to 0.12) and +0.08 (0.05 to 0.09).
  - **The price of the pixels**, in a development export at the display's
    full size (2560 by 1441, `set_display` borderless at a render scale of
    1), at (c), with `finish`, a new game each run, the GPU at P0 (2.68 to
    2.87 GHz through the window's pairs, the memory at 15 GHz) wherever its
    clock was read. It came out
    at two levels, and which one a run read went with the GPU's memory, not
    with the window. With this worktree's editor at Home and the export
    started by hand as `run_export` starts it, so that it shared the GPU
    with the main checkout's editor alone and kept its own 6.8 to 7.1 GB in
    the GPU's memory (33 or 34 MB in the system's, by Windows' counters, the
    runs' medians), `heightfieldFine` (the whole window) read +1.29 ms (1.24
    to 1.33), +1.34 (1.25 to 1.47) and +1.33 (1.24 to 1.43), three runs of
    ten pairs, the picture 5.38 to 5.43 ms without it and 6.70 to 6.77 with
    it. Started by `run_export` from that editor with the same game open in
    it, as every other run was (the builder's, the break review's, the first
    mend's, the verifier's four and three taken beside the three at Home),
    the GPU's 16 GB were over-committed, as the counters showed in the three
    read by them (14.7 to 15.0 GB of the GPU's own in use and 5.7 to 6.0 of
    the system's lent to it, the player 1.4 to 2.5 GB of its own in the
    system's, the runs' medians); the picture without the window was 6.50 to
    8.65 ms, and the window +1.40, +1.23, +1.34, +2.60, +1.23, +2.33, +2.34,
    +1.31, +1.30 and +1.24 ms by the runs' medians (ten pairs each but the
    break review's three, each read off before on), the picture with it 7.89
    to 11.23. In two of the last three the window went from about 1.3 to 2.2
    to 2.5 within the run, for three of the last four pairs in one and the
    last four in the other, while the picture without it did not move (8.08
    to 8.19 and 7.84 to 8.22). So **the window costs 1.29 to 1.34 ms of the
    picture's 6.7 to 6.8 ms on the GPU** over a pad cut in lines when the
    export's memory is the GPU's own, and 1.23 to 2.60 of 7.9 to 11.2 where
    it shares an over-committed GPU, the higher level coming and going
    between runs and within one. That the higher level is the window's own
    data, its 44.7 MB texture among it, moved by Windows into the system's
    memory fits all of this and was not seen: the counters give a process's
    memory, not a texture's, and the pairs were not timed against them. Of
    it `heightfieldFineMarch` +0.84, +0.87 and +0.91 ms at Home (0.80 to
    1.19 a pair), and +0.80 to +0.89 by the medians of seven runs behind the
    editor (+1.14 and +1.44 in two more, whose pairs straddled the two
    levels); and the one read every heightfield pixel pays where the window
    holds a share and nothing fine is in view, (d) against (a) (a spoon
    stroke 15 m behind the camera, `game_sand {"fine": false}` against
    true), +0.10 and +0.11 ms at Home, and +0.07 to +0.15 in six runs behind
    the editor; one run at Home and three behind it told nothing there,
    their pairs spread over more than 2 ms. In the Debug editor at 1080 rows
    over the demo, two runs of ten pairs, the first's clocks not read, the
    second's moving between P3 and P0 (1.2 to 2.3 GHz): at E7b's across pose
    at 5.2 m the march +0.021 ms (0.017 to 0.025) and +0.011 (-0.021 to +0.075),
    the window +0.081 (0.073 to 0.087) and +0.079 (0.018 to 0.154);
    from the toy's low eye the march +0.063 (0.060 to 0.064) and +0.058
    (0.031 to 0.240), the window +0.188 (0.184 to 0.190) and +0.248
    (0.221 to 0.262). At (a) and (b), where nothing has a share, the
    switch -0.03 ms (-0.18 to +0.002) and +0.004 (-0.012 to +0.039) over
    four pairs, and -0.017 (-0.030 to +0.028) and -0.010 (-0.092 to
    +0.039) again: nothing.
  - **(e), the Field Vacuum driven along its lane** on the test ground over
    5 by 12 m scraped in 79 spoon lines (5,298 kept cells), sweeping, not
    paused, read as fast as the state answers (some frames, not all: the
    engine keeps the last drawn frame's counts alone): in the Debug editor
    at most 18,208 texels a frame over 12 squares (no square over 4,096,
    no frame near 204,800), the bake 44 microseconds at the median and 73
    at the most, the send 25 and 44; in the export 18,336 texels over 12
    squares, the bake 37 and 68, the send 2 and 11. The game's own (its
    `milliseconds`): the fill 2.7 ms at the most in the Debug editor and
    0.79 in the export, the blend 0.37 and 0.14, the grains 2.4 and 0.41
    against 2.4 and 0.32 with `game_sand {"fine": false}`, their p95 0.285
    against 0.283: no price told; the layer's upload, the marks' writing
    among it, 15.9 and 4.6 at the most, with the window or without it.
    The frame intervals, read off the same samples: in the Debug editor
    the median 25.9 ms and the p95 40.2 (at most 40.4), and 25.9, 39.8 and
    40.2 with `fine` false; in the export the median 17.3, the p95 20.3
    and at most 21.4, and 17.4, 20.2 and 20.9 with `fine` false, no frame
    over 33 ms. The frames over 33 ms in the Debug editor were not
    counted (its p95 says more than one in twenty). Each run was 6 s over
    the 11 m driven, not the build spec's twenty seconds.
  - **The walks** (the Debug editor but where the export is named;
    frame intervals by `measure_render {"gpu": false}` over the whole
    walk). Each was taken twice over, by the builder and again by the
    verifier on the same build, two walks a take, with other sessions'
    editors (the main checkout's at up to a fifth of the GPU at times),
    a game and another session's program on the GPU beside them; each
    figure below is the four walks', and a walk the machine spoiled is
    said. Along a spoon line 60 m long on open dunes at a walk (63 m in
    45 s): at most 3,456 texels a frame over 4 squares, the bake 16 to
    44 microseconds and the send 24 to 34, the interval's median 16.69
    to 16.72 ms, 22, 25, 14 and 27 frames of some 2,640 over 33 ms, and
    one frame of 101 ms in the verifier's first walk, the rest at most
    35.4. On the diagonal across 50 by 50 m scraped in spoon lines 50 cm
    apart (1,000 strokes of 5 m, 50,200 kept cells), 42 m in 30 s:
    56,448 to 60,768 texels a frame at the median, 74,880 at the most
    over 36 squares, the bake 225 and 228 microseconds at the median and
    326 to 338 at the most, the send 111 to 113 and 138 to 149, 62, 87
    and 53 frames of some 1,650 to 1,690 over 33 ms (at most 36.2), none
    over 83; the verifier's other walk was spoiled by the machine (575
    frames in the 30 s, their median 34.3 ms, 65 over 83, at most 417,
    the bake 363 at the median). In the export at 2560 by 1441 the same
    walk, six times (the builder's two and the verifier's four): the
    bake 193 to 218 microseconds at the median and 287 to 426 at the
    most, the send 14 to 20 and 28 to 90, **no frame over 33 ms in five
    of the six** (at most 19.1); the sixth, with the verifier's editor
    drawing the march's demo at 1080 rows behind it, 321 of 1,202. A
    teleport onto the middle of that ground from 200 m off bakes and
    sends the whole window in one frame, as section 8 of the build spec
    has it: 4,136,960 texels (44.1 MB) over 1,024 squares, the bake 14.7
    to 15.4 ms and the send 4.2 to 4.4 in the Debug editor (once 25.2
    and 6.6, after the spoiled walk), 13.8 to 15.0 and 1.6 to 1.8 in the
    export, the game's own fill of the window 75 to 77 ms (that once
    136) and 51 to 52; nothing wanted after it. Across thirty cut chunks
    with 25 resident (G0's walk, 240 m at the test ground's sprint in 20
    s, twice each way, rested), the builder's take and the verifier's:
    46, 51, 51 and 39 frames over 33 ms going west, 52, 57, 62 and 65
    east, none over 83, at most 34.2 ms; with `game_sand {"fine":
    false}` 36, 32, 46 and 49, with the switch off 38, 33, 44 and 45,
    where G0's verifier had none. The walks with the window were all
    taken before those without it, the order never turned about, so
    whether the window adds any of those frames is not resolved; the 32
    to 49 frames left without the window are newer than G0, not the
    window's, and were not looked into.
  - **The bake three ways** (E3's scratch program again, its flags read
    from `build.ninja`, five runs each turn about, the machine lock held):
    23.42 ns a texel under the Debug tree's flags, 5.53 with the file's
    pragmas, 5.33 under the Release tree's (1.04, the bar 1.5); a tick's
    chain 0.48, 0.19 and 0.14 ms; `HeightAt` over swept ground 209, 126
    and 67 ns; a scroll 0.26, 0.14 and 0.055 ms; a jump 0.53, 0.33 and
    0.18 ms. No warning in the build.
  - **The memory**: the texture 44.7 MB (2,048 squared and six levels over
    it, 5,592,064 texels of 8 bytes), against the 23.7 MB of the layer's
    texels the game gave back at its G0; on the CPU about 12 MB (the
    heights 8.4, the coarse levels 2.8, the shares, what is written and a
    write's marks 0.8).
  - **The first cut in an untouched chunk** (the game's fill, the Debug
    editor): 0.42 ms for a stroke of 3 m (1,280 cells, five squares'
    worth), 0.26 for one of 40 cm and one of 5 cm (512 cells).
  - **What else was looked at.** E8 changes no code, so the build before
    it is its own and E58's gate "0 pixels from the build before, with
    the switch on at (a) and (b)" holds by that alone; at (a) and (b)
    nothing has a share (`present` 0), so the choice of fine nodes
    returns at once and the heightfield is drawn by the switch off's
    path. The held scenes were shot again on this build with Sands' C5
    (the new baseline the next stage compares against): eleven of the
    seventeen are 0 pixels from G4's, (a) and (b) among them, and the six
    that differ are those whose spoon or shovel strokes C5 cuts fine
    (`marked`, c, c_back, and the far strokes of demo_cut, demo_far and
    demo_fade). Both shoots were taken on this one engine, so the eleven
    compare C5's game with G4's and say nothing of the engine. G2's first
    touch again, a spoon's stroke of a metre on the pad, one shot each:
    8,667 pixels move by more than two levels, 2,883 of them farther than
    5 cm from the footprint (G2: 75) and as far as 21 cm; with
    `grainRelief` 0, 14, none past 7 cm; on the face of 20 degrees none
    past 5 cm. They are gone with E54's grain relief at 0, as G2's were;
    how far they lie from the nearest cell with a share, which is how G2
    read its bar, was not measured, nor why the band is wider than G2's
    (C5's stroke and its ring, likely). A few levels in a band about 20 cm
    wide, they do not read in the picture beside the stroke's own marks.
    A ridge of two fine cells between two spoon lines: `drawnMetres` 28.5
    mm at its middle where the cells hold 30 (60 units), and 15.6 mm where
    they hold 23 (46 units); a ridge of one cell, the case C5 found
    reading 0, was not laid (spoon lines 85 and 90 mm apart cut it away,
    97.5 left two cells) and is worked out under *Left as it is*.
  - **Not resolved on this machine:** the points a fine node draws read
    in the engine's own frame (E4's debt: no read back of a drawn frame's
    points exists and E8 adds no code; E4's scratch program's 0.26 mm and
    E6's foot lines within half a pixel of the picture stand for it);
    every frame's texels (the engine keeps the last drawn frame's, and a
    held frame sends none, so G3's and these are some frames'); a
    weaker GPU.
  - **Not run**, though this machine could: a first cut's fill beside a
    slide (`game_pile` beside a groove); of the build spec's "E8 and G5"
    list, a capture of a teleport's first frame against the next (only
    `groundFine.wanted` 0 after it was read), `game_stage` and the Scene
    view over swept ground, a guest's view in a loopback room
    (`game_room`) and Stop and Play again, which are left to the game's
    G5 (a played save of an older format beside a new hand cut is moot:
    the game reads none since its C3b); and the frames of an export
    looked at (exports were run for times alone).
  - **Taken again at the commit** (2026-11-24, the second verifier, the
    same source built again with both players linked anew, a new export
    from it; most of the other editors had closed by then, the GPU's
    memory 0.7 to 8 GB in use through the runs at Home): the seventeen
    held scenes 0 pixels from the first verifier's and the counts at (c)
    the same to the unit. The window +1.29 and +1.28 ms at Home (every
    pair 1.27 to 1.30), the picture 4.5 ms without it and 5.8 with, and
    +1.30 and +1.28 behind the editor (8.7 with it); the march +0.82 to
    +0.85; (d) against (a) +0.09 twice at Home and +0.12 behind the
    editor, once nothing. In the Debug editor the slope at 33 repeats
    0.045 and 0.075 ms (1.46 and 1.47 microseconds a node drawn), the
    choice +0.49 ms of CPU, (a) and (b) nothing, the march +0.023 and
    +0.062 and the window +0.069 and +0.192 ms at E7b's two poses. (e):
    at most 18,432 texels, the bake 45 and 74 microseconds, in the
    Debug editor; 18,112, 37 and 64 in the export, where one frame took
    33.2 ms. The line 15 and 40 frames over 33 ms (at most 51.2), the
    diagonal 47 and 44, none over 83; the export's diagonal twice with
    none over 33; the teleport's bake 14.6 to 15.1 ms; thirty chunks 44,
    34, 8 and 6 with the window and 8, 6, 6 and 5 without, the window's
    walks first again. The bake 23.51, 5.61 and 5.35 ns (1.05).
  - Not run on a Mac.
- **Verified, the whole of it** (each stage's own numbers are under it,
  above). On Windows (cl.exe 19.44, RTX 5080, NVIDIA 621.24), Sands the
  game, nine stages and their reviews: every stage's held scenes equal
  to the bit where it changed nothing drawn (E0 to E3 against E57's
  build; E4 to E7b with the switch off against the build before, and
  with it on wherever nothing had a share; E8, which changes no code, by
  that alone, its new baseline with C5's game eleven of seventeen equal
  to G4's on the same engine, the rest the strokes C5 cuts fine); no
  program refused, the object program at its sixteen samplers and the
  sun's depth program at seven; the bake and the bank to the build
  spec's table, the torus and `HeightAt` (3.3 micrometres of the two
  triangles) in a scratch program; no hole in 600 walked frames; the far
  foot within 0.47 px and the near edge within 1.07 px of the cells' own
  foot line (E6); the floor in a bank's shadow 0.57 of open floor (E7);
  steep fine ground smooth and a groove across the view drawn once
  (E7b); and E8's numbers: **on this GPU (at P0 where it was read) in a
  development export at 2560 by 1441 the whole window costs 1.29 to 1.34
  ms of the picture's 6.7 to 6.8 ms on the GPU over a pad cut in lines
  with the GPU's memory the export's (three runs), and 1.23 to 2.60 of
  7.9 to 11.2 where an editor holding the game behind it over-commits
  that memory (ten runs, the higher level coming and going between runs
  and within one), the march 0.8 to 0.9 of it, the read every
  heightfield pixel pays 0.07 to 0.15; the vertex stage of the 64 fine
  nodes the cap allows 0.06 to 0.08 ms at 710 rows in the Debug editor;
  a vacuum's tick's changed squares 18,000 texels baked in 68
  microseconds at the most in the export (73 in the Debug editor); a
  walk over ground scraped all over 75,000 texels a frame at the most,
  0.2 to 0.4 ms of bake, and no frame over 33 ms in five walks of six
  in the export; a jump onto it 44 MB in one frame, 13.8 to 15.4 ms of
  bake but once.** Each with the method that resolved it, and where it
  was held, under E8, other editors drawing beside every run. Not run
  on a Mac.
- **Not exercised:** a Mac, where Apple's GL 4.1 has compiled none of it
  (`textureLod` at fractional levels of a mipmapped `RGBA16` in a vertex
  stage, `texelFetch` at a level over 0 and in a loop with `&`, seven
  vertex samplers, sixteen fragment samplers exactly, a loop that returns
  from inside another), nor the uploads' count there (seven
  `glTexSubImage2D` a changed square; if they cost, a frame's pieces of
  levels 3 to 6 go as one box a level); a weaker GPU (this machine lists
  an integrated Radeon beside the RTX 5080; not tried), where the cap,
  the reach and the march's switch are the numbers to lower; a machine
  that refuses the texture; a path-traced frame (raster only); the Scene
  view's picture over fine ground and a later cascade's caster under it
  there; Game views other than 710 and 1080 rows (and 1441 for the time
  alone); the folds while a share is blended in, counted by probes and
  not drawn; the shadow on a dune's face under a low sun; a volumetric
  cloud's shadow over a bank; a mark on steep fine ground; two
  heightfields with windows; the points a fine node draws read back in
  the engine's own frame (E4's scratch program read them); every frame's
  texels; an export's picture (exports were run for times alone); the
  file's pragmas under another toolset than cl.exe 19.44's; Cities,
  never built against any of it (every change to a struct is additive,
  with a default of none).
- **Left as it is:**
  - **Where it ends.** 10 cm edges (vehicles, slides) keep E57's round
    edge and painted lip; where a hand's cut meets one, a jog of up to 5
    cm and E57's lip stopping there; drawing every 10 cm edge through the
    same bank is what comes next. A ring cell at a step of the 10 cm
    ground has no share, so the last 1 to 2 mm of a cut's shoulder there
    are the detail's; an edge on a cell's border keeps no cell and is
    E57's. A chunk the Core still reads as made is drawn from the 1 m
    samples, a ring cell in one up to 2 cm off beside a brink. Past 22.2
    m a groove is its mark's trace on the 10 cm picture; no second ring.
  - **The Core's line and the picture's.** The picture cuts the Core's
    surface, which lays a cell's stored heights on the made ground's
    shape, while the Core's sweep-up judges the heights as stored: on
    thin sand at a dune's foot the two lines part by up to three eighths
    of a cell's rise. The Core's probes found the picture hiding nothing
    it holds as shown; the other way, sand the picture shows and the
    Core's line calls floor, is what the game's G2 counts. Closing it is
    the Core's.
  - **A crease or a brink in a ring.** A crease or a brink of the made
    ground inside a hand cut's ring is rounded by the spline at the ring
    cell's middle (4.9 mm on a brink of 10 degrees up and 30 down),
    where the 10 cm picture beside it is sharp; the game's G2 pictures
    on a brink show it.
  - **The bank's light.** A bank is lit as its layer's lip only under a
    layer that stands on level ground, and by its own normal where there
    is no layer; under a layer of another kind a bank has no floor to
    stand on and is not meant.
  - **The mesh and the readers.** The mesh is 2.5 cm where the approved
    toy's was 1.25: the pixel follows its ray, so what is painted is
    right, but the depth written is the mesh's, up to a centimetre off at
    a bank and 2 cm in a groove past the fine nodes, where a grain or a
    friend's tool lying more than 5 m from the eye stands up to 2 cm into
    the drawn ground (within 5 m, a few millimetres, at a bank's foot).
    Half-tile nodes are not planned. `HeightAt` answers the mesh's two
    triangles between banked corners, not the spline the pixel reads, so
    a ridge one fine cell wide among cuts can be floor to `HeightAt` and
    the mesh and a thin line of sand to the pixel. Worked out from the
    spline and the bank, not laid or shot (spoon lines 85 and 90 mm apart
    cut it away, 97.5 left two cells): C5's ridge of 48 units stands at
    32 by the spline at its middle, 1.5 over the bank's foot at 30.5, a
    line about 9.5 mm wide, and at its corners at 23, under it, so its
    `drawnMetres` is 0 where the picture shows the line; 60 units stand
    at 40 and 28.75, a line about 22 mm wide; under 46 the pixel draws
    none either. Two cells wide such a ridge reads 15.6 to 28.5 mm. The
    mend is the engine's, since `HeightAt` is: reading the banked spline
    where the exact reading paints would stand things on what is
    painted. It is not built, and is work of its own to propose.
    `HeightAt` does not read `set_raster_debug`, so with `heightfieldFine`
    off grains still stand on the fine ground, and so they would on a
    machine that refuses the texture. The aim, the eye, feet, vehicles,
    robots, legs and flags stand on the Core's 10 cm surface.
  - **Past the exact reading** (4.5 to 6.3 m from an eye 1.7 m up at
    1080 rows; 3.6 to 5.1 at 710; 6.3 to 8.9 at 2160; 2.3 to 3.3 m from
    the low eye): no bank's normal, no shadow and no crease; the far
    reading is painted where the mesh is, up to 3 px off at 5.4 to 6.4
    m; a groove that runs away from the eye is still several pixels wide
    there and reads as a flat stripe; where the readings mix (5.2 to 6
    m) the groove's floor is drawn wider than either by up to 0.62 px
    walked and 0.56 standing (E7b, taken). The remedy named, not built:
    the exact reading faded by the pixel's span across the edge. A film
    27.5 to 33.5 units thick is drawn partly as sand there.
  - **Past either side.** Past the heightfield's own side the far
    reading stands as the shader's letter has it: the texels E3 keeps
    hold the edge's height and no share, so the filter mixes none in on
    the outermost half sample and a far-read groove thins over the last
    centimetres before the world's side. It was shot by no stage, since
    the game's window never stands at the field's side (ruled
    2026-11-21).
  - **The march** reaches four samples either way: where no fine node is
    drawn and the detail's mesh stands higher over the floor than the ray
    falls in 10 cm, the far edge is drawn up to 2.6 px into a bank facing
    a low eye (`fineNodes` 0; within 0.8 with the game's 64). The bank's
    hold of 1.3 toward the sun is reached by no pixel (1.01 at the most):
    the hold is on the sun's share alone.
  - **The shadow.** The lesser of the cascades' shadow and the fine one,
    a cloud's and the lip's multiplied in after (F3 as the mender left
    it, ruled 2026-11-21: the build spec took the lesser with the cloud's
    in, which lost a bank's shadow under a cloud). With the bank's shadow
    0 the floor beside a bank is still 0.88 and 0.93 of open floor, by the
    cascades and the occlusion; at 60 degrees no bank casts on the floor
    (the banks stand 52 to 61), so that gate is 15 and 30 degrees'. Under
    a 12 degree sun 30 degrees off square the shadow of a 4 cm ridge thins
    at one end and its edge breaks into teeth a sample apart: the named
    next step, march steps on the banked spline, four reads each, is the
    user's at the look. The scene's occlusion takes a quarter to a third
    of the floor in a bank's shadow (0.57 of open floor with it, 0.82
    without, at 15 degrees): how deep is the user's (`bankShadow`).
  - **The grain.** E54's grain relief lit on a bank's face in dark streaks
    under a high sun (gone at `grainRelief` 0): E7b fades it from 35
    degrees, none by 45, and short tufts stay on fine ground under 35, the
    user's at the look; the first touch moves the grain's relief by a few
    levels in a band about 20 cm round the footprint, which does not read.
    E7b's three lone pixels a pad scene, a level each within 1.41 px of
    the mend's class, carried by nothing found (no pass after the object
    program reads a neighbour's colour but the bloom, and they stay with
    it off): lone one-level pixels beside fine ground are known.
  - **The window.** Its size (`fineWindowSamples`) is fixed for a
    heightfield's life; the nodes' reach and count and the bank are tuned
    live. A jump bakes and sends all that is scraped within it in one
    frame (44 MB, 13.8 to 15.4 ms of bake, once 25.2 in the Debug
    editor beside a spoiled walk); a walk never does. Where the GPU's
    memory is over-committed the window's price came out at up to twice
    its own (E8's price of the pixels), and the engine asks nothing of
    where Windows keeps its texture. A sample
    outside the window is none to the bake; the renderer's queue holds a
    square once.
    On ground nobody has cut a tile's box is its 32 m node's span; the
    first cascade casts fine nodes the picture culls (its bar: no more
    than those chosen, never over 80, ruled 2026-11-20). The counts are
    the last drawn frame's alone. 1,024 samples (9.4 m drawn) is the
    size to fall back to, in a build of the game, should 2,048 cost too
    much; nothing falls back by itself.
  - **Older than E58**, each work of its own to propose: a node's box
    does not hold all the node draws (E2); the bundle's players keep the
    runtime of the last build that linked them (E1); `SkinningPass`'s own
    link and four checks of a program's name against 0 (E0).

**E59 — A game's gizmo lines as wide as it asks (2026-11-25, module ABI
144, branch `claude/sand-mechanics-simulation-540775`; not merged).** Out
of the user's question, after Sands drew its cells three and then five
lines side by side to make one wide ("bu şekilde çizmek pahalı bir yöntem
değil mi peki? daha ucuz, sektör standartı bir yöntem bulamaz mıyız?"):
the way engines draw wide lines, each segment a band expanded on the
screen in the vertex shader, and "Yes, start". E58 is the last, so this is
E59, its module ABI one past 143.
- **`GameGizmos`** (`Contexts/Game/GameGizmos.h`): `GizmoVertex` carries
  `widthPoints` (window points, the same at both ends, 1 by default), and
  `Line`, `Polyline`, `Box` and `Arrow` take it as a last argument, so a
  game that names none draws as it did. The vertex grew from 16 bytes to
  20.
- **Drawn** (`EditorOverlay::DrawGizmoLines`): a line is an instance, its
  two vertices one step of the stream buffer, read with a divisor of one;
  four corners from `gl_VertexID` make a strip. The vertex shader pulls
  both ends towards the eye as before, brings an end behind the near plane
  to it along the line (a line wholly behind is drawn nowhere), projects
  them, and pushes the band out from the line's way on the screen by half
  its width in pixels and a pixel more, and past each end by half its
  width, so lines meeting at a corner close it; the fragment shader covers
  a pixel by how far it is from the middle, whole inside the width and
  fading over the pixel at the edges. Under 1 pixel a line is drawn 1
  pixel wide. The two passes, faint behind the world and whole before it,
  are as they were.
- **Points to pixels** (`GameHost::DrawGameGizmos`): the target's height
  in pixels over the view's in points, so the render scale and the
  display's scale are both in it; `glLineWidth` over 1 is not drawn by
  every driver (macOS' core profile among them), which is why the band.
- **Verified** in the worktree's editor on Windows (build 1225, RTX 5080)
  with Sands' G46, its cells drawn 2.5 points wide in one line each
  where it drew five copies half a pixel apart: on the test ground two
  spoon strokes before the player drew 26,828 lines a frame (99,132 with
  the copies) as solid bands with soft edges, the lines over the clay,
  the lane's cells and the strokes' fine cells, and the picture with the
  gizmos off as it was. With the cells on and off five times each, the
  CPU's median 7.41 ms against 6.64 (with the copies, in the master
  editor's window, 9.1 against 6.07, about 3 ms); the GPU's was too noisy
  beside another editor to read a difference from. No GL error in the
  log.
- **Not exercised:** the Mac (GLSL 330, `gl_VertexID` and instancing in
  its core profile); a line crossing the near plane, worked out and not
  seen; the Scene view's lines at its own scale; another game's gizmos
  at width 1, drawn now as bands one pixel wide.

**E60 — Puffs seen through what lies on them (2026-11-25, module ABI
145, branch `claude/alerts-range-increase-37a155`; merged into master
2026-11-25).** For the
game's outline of where the tool in hand will cut, its D218: "aletlerin
kazacağı alanı izdüşüm olarak highlight'layalım", and, shown that a
spoon, a squeegee or an auger lying on the sand hides the outline under
it, "Aletin üstünden çizilsin".
- **Cause:** a puff is drawn with no depth test and hidden in its program
  wherever the frame's depth stands nearer the camera than it (E37), so a
  flat sprite lying on the sand (E55) is hidden under whatever lies on it.
- **Fix:** a puff system's `seenThroughMetres` (0 by default,
  `ParticleSystemComponent`, the scene's `"seenThroughMetres"`, the
  Inspector's field): a puff of it is drawn whole through what stands no
  more than that far in front of it, fading over the last tenth of it,
  and hidden behind what stands farther (a dune, a hand near the
  camera). A puff hands the GPU a fifth attribute, its system's distance
  and three spare floats. Module ABI 143 to 144 (the component's layout) on its branch; 145 at its
  merge, since master's E59 (a game's gizmo lines) took 144 the same day,
  and so E60, not E59 as the branch named it.
- **Verified:** the game's "Brush Outline" and its fill drawn with 0.6 m
  over each hand tool on the test ground, in this branch's editor.

**E61 — A picture drawn as colour design with painted textures, in a
dusty air (begun 2026-11-25, branch
`claude/game-shader-render-settings-20f937`; stages, a to d built).** For
Sands' G48 (D220), out of the user's "Şuanda fazla gerçekçi, sıkıcı
duruyor": of four directions drawn on the game's own frame, colour
design with painted textures ("b ve d'yi kombinlesek"), in hot, dusty
air ("b+d 2"; Sands'
`tools/art/concepts/images/art-direction/drafts/render-bd-p2-01.jpg`,
git-ignored). What draws Sands as a photograph today:
- **A physical light.** The sun's lit share is Lambert's and the fill a
  hemisphere's, tinted toward a shade colour by a share (E27), through
  AgX and a metered exposure: every turn of a face is a smooth
  gradient, and colour comes only from what the surface is.
- **The far world keeps its shading.** The distance tint (E44) and the
  haze (E35) change a far dune's colour and leave its light and shade,
  so the distance has no steps.
- **The clouds scatter light as real ones do** (E51's octaves and
  powder), the most photographic thing in the frame.
- **What stands is lit as plastic:** the sky in its sheen (E30), the
  sun's highlight, its maps' photographic detail.

Every new part is a scene number, none unless named, so a scene that
names none is drawn as it was, to the bit. Drawn where the light is
worked out, never as a filter on the finished frame. The stages, one at
a time (verified, one commit each, a report and a wait), each with
Sands' G48 stage of the same letter:
- **a. The air flattens what is far.** The distance tint (E44) takes a
  `flatten` share: by the tint's own curve, a point's light (its sun,
  its own shadow, its fill, its sheen) is drawn that share of the way
  toward the light a level face of its colour gets there, a cloud's
  shadow kept, so each row of dunes is a flatter shape than the one
  before it; the haze's and the sky's colours stay the scene's
  numbers. Done when Sands' far dunes read as steps into the haze in
  its three views, nothing within 60 m changed.
  **Built 2026-11-25** (module ABI 145, for the field in
  `EnvironmentSpec`): `distanceTintFlatten` in the spec, read and
  written as the tint's `"flatten"` (written only when above 0, so a
  scene without it is written as it was), an inspector field, a
  `set_distance_tint` argument and `u_distanceTintFlatten`; in the
  object program the far light is drawn toward `surface * (ambient +
  the sun on a level face * the cloud's light)` by
  `flatten * (1 - exp(-past / distance))`, before the tint. Verified in
  the worktree's editor (GE 1225) with Sands' G48 a at 0.6: the far
  dunes flatter and the near ground as it was, GPU median 8.27 ms
  against 8.22 without it over four rounds (within the noise); at 1.0
  the far rows of dunes merge into one band. Not exercised: the Mac.
- **b. The light through a ramp.** The sun's lit share, its shadow and
  the fill read through a ramp of three designed colours (shade, turn,
  lit) with a softness between them, which takes the place of the
  shade's tint where named; the sky's reflection and the sun's highlight
  each with a share for a matte look. Done when Sands' camp in the shade
  is drawn in the ramp's shade colour over the surface's own, its
  sunlit sand no paler than today's.
  **Built 2026-11-25** (module ABI 146): `EnvironmentSpec`'s
  `lightRamp...`, read and written as `"lightRamp"`, inspector
  fields, `set_light_style`'s `lightRamp...` and its uniforms; in the
  object program, after the cel step, the light (its fill and its
  sun) times `mix(1, ramp, amount)`, where the ramp is the shade's
  hue to the turn's by `smoothstep(0, edge, share)` and the turn's to
  the lit's by `smoothstep(edge, edge + softness, share)`, the share
  the face's `diffuse * visibility` over level ground's
  (`max(u_sunDirection.y, 0.1)`), each hue its colour over its
  luminance; the shade's tint off while it is named; the dielectric's
  sun highlight times `highlight`. Lambert's share alone, first,
  meant a different edge at every hour. Verified in the worktree's
  editor (GE 1225) with Sands' G48 b: the shade rose-brown where it
  was lilac, the sunlit sand as it was, GPU within the noise. Not
  exercised: the Mac; the puffs (dust, grains) keep their own light.
- **c. Painted clouds.** The volume's light gathered toward a lit side
  and a shade side with a soft edge, its edges worn by a stroke noise
  along the wind, in the sky's colours. Done when the clouds read as
  painted masses at noon and at dusk in Sands' views and a frame costs
  no more than 0.3 ms more on the GPU.
  **Built 2026-11-26** (module ABI 147): the clouds' `"paint"`,
  `"paintEdge"`, `"paintSoftness"` and `"strokeStretch"` in the
  spec (written only when named), the inspector, `set_clouds` and
  `CloudVolume::Settings` (with `strokeAlong`, the stretch's way or
  X), which the history's nearness check compares too. In the march
  each octave's sunlight that reaches a point, `exp(-depth * k)`, is
  drawn `paint` of the way toward `smoothstep(edge - softness, edge +
  softness, it)`, and the powder's darkening fades with `paint`; in
  the density the erosion's noise is read at a point whose length
  along the clouds is divided by the stretch, so it costs no fetch
  more. Verified in the worktree's editor (GE 1225) with Sands' G48 c
  under a towering sky: the lit sides brighter and the clouds' spread
  of light wider, GPU within the noise. Not exercised: the Mac; the
  layer's clouds (E35, E50), which keep their own light.
- **d. A painted brush on meshes.** A brush texture laid on each face
  in the world by its own way (triplanar, its scale in metres, fading
  with distance), highlights painted where a face turns (from its
  normal against the camera's and the light's), and the maps'
  photographic detail drawn toward the surface's mean colour by a
  share. Done when Sands' props read as painted from 5 m and as clean
  shapes from 40 m, nothing shimmering as the camera moves.
  **Built 2026-11-26** (module ABI 148 on its branch, 149 at its merge with master's 146): `"meshPaint"` in the spec,
  the inspector, `set_light_style`'s `meshPaint...` and the light
  style's uniforms. In the object program, on a mesh alone (not a
  heightfield nor a ground layer) and fading between half the reach
  and the reach: strokes as value noise five times longer than wide,
  two sizes, on three planes blended by the normal to the fourth
  (a hash without a sine), the colour times `1 + strokes * (2n - 1)`,
  gone where a stroke is under 1.5 to 4 pixels; a painted light,
  `edges` times the level ground's, where the normal's turn across a
  pixel against its span (the derivatives taken with the rest, where
  every pixel runs) bulges 4 to 20 a metre, more on the sun's side;
  the texture toward its mip three levels over the one the pixel
  reads (its smallest turned an atlas's islands into its mean, a
  glove green), the normal map toward the face's. Verified in the
  worktree's editor (GE 1225) with Sands' G48 d: painted from 5 m,
  gone by 40, no more change from frame to frame while moving than
  without it, GPU within the noise. Not exercised: the Mac; a
  mesh's edges in the shadow pass, where nothing of it is drawn.
- **e. The ground layer in the same language** (after E62): its light
  through b's ramp, its ripples and grain (E62's) drawn as strokes, as
  the user says now that E62 has landed.
  **Built 2026-11-26** (module ABI 150; Sands' user chose a wind brush
  over the ripples, "3 Wind brush"): `GroundLayer::Spec`'s
  `brushAmount`, `brushMetres`, `brushLength`, `brushCrispness` and
  `brushContour`, and their uniforms. In `GroundLayerColorAt`, after the
  streaks: value noise in two sizes (the second 2.3 times the first),
  `brushLength` times as long as wide along the ripples' wind, bent
  along its length by a slower noise, stepped by `smoothstep` as
  crisply as asked, each size faded out where a stroke is under two
  pixels across, the colour times `1 + amount * strokes`; across the
  strokes the ground's height counts `brushContour` times its metres,
  so on a slope they follow its contours and on the flats the wind,
  continuous, with nothing turned about a point. Verified in the
  worktree's editor (build 1226) with Sands' G48 e: the strokes round a
  dune's contours and along the wind on the flats, the frames moving 5
  cm a step differing steadily (2.6 against 2.4), the GPU within the
  noise. Not exercised: the Mac.

**E62 — A ground layer that reads as dry sand: ripples on every face
but the slip faces, kept as tone far off, and a grain in the world
(built 2026-11-25, branch `claude/sand-texture-game-2894b5`; all four
stages, module ABI 146; not merged). Numbered E60 and module ABI 145 on its
branch, and E62 and 146 at its merge: master's E60 (puffs seen through)
took both the same day, and the render look's branch holds E61.** For Sands' G49, out of the user's "oyunda kum yeterince
kumsu durmuyor, balçık gibi duruyor": the surface first ("Yüzeyle
başla"), toward the picture they chose of the game's own frames with
the sand alone painted again ("Evet, buna doğru"; Sands'
`tools/art/concepts/images/sand-surface/drafts/`, git-ignored). What the
layer does today and why it reads as clay:
- **No ripples on a dune.** Every face steeper than the layer's smooth
  slope (Sands' 14 degrees, gone at 20) is drawn smooth, which was
  meant for the slip faces and takes the windward faces too, so a dune
  is one smooth orange hump.
- **The ripples go flat where they are fine.** A field of crests under
  two pixels apart is not drawn and nothing stands for it, so past a
  few metres the sand is a plain colour.
- **No grain in the world.** E54's grain is at the picture's own size,
  the same speck at any distance, so near the camera it reads as a
  plaster's tooth rather than as grains.

The stages, one at a time (verified, one commit each, a report and a
wait), each with Sands' G49 stage of the same letter:
- **a. Slip faces by their facing.** A face is drawn smooth where it is
  steep and turned down the wind (its downhill way along
  `u_groundLayerRippleWind`), so a windward face keeps its ripples at
  any slope a dune has. The smooth slope stays for the faces the wind
  does not face; a lee fraction and its fade are the spec's. Done when
  Sands' dunes are rippled up their windward faces to the brink and
  smooth down their slip faces, in the same views before and after.
  **Built (2026-11-25):** `GroundLayerSpec::smoothLeeDegrees` (0, every
  steep face as before; up to 180) and `smoothLeeFadeDegrees` (20 unless
  named), checked by `GroundLayer`'s spec check; the shader's steep share
  times `smoothstep` of the face's way downhill (its shape normal's
  horizontal part) against the wind between the two cosines
  (`u_groundLayerSmoothLeeFrom`, `u_groundLayerSmoothLeeWhole`; -3 and
  -2 when off, so nothing changes for another game). Module ABI 146.
  Verified in the worktree's editor (build 1225) with Sands' 60 and 25:
  a windward face of 19 degrees north of Sands' start drawn smooth with
  the rule off and rippled with it on, the slip face behind the same
  dune's brink the same both ways; the rest is Sands' G49a.
- **b. Ripples as tone where they are too fine.** Where a field of
  crests is under two pixels apart, what its crests do to the light on
  the whole (the fill its troughs lose and the sun its lee faces lose,
  by the sun's way against the wind) is drawn in its place, faded in as
  the crests fade out, so the sand keeps its ripples' tone and grain of
  light to the horizon with no band where they stop. Done when no
  frame shows an edge where the crests end, and the brightest of level
  sand in the sun is no paler than today's (sunlit sand is at red 255).
  **Built (2026-11-25):** `GroundLayerRipplesOf` answers its set's
  `tone`, the share of its strength its fields do not show (all of it
  where it stopped drawing them before), and `GroundLayerRippleTone`
  works out what a set does to the light at twelve places along a plain
  crest on the ground's own shape: the sun's share gained (a lee face's
  turn whole, a face to the sun's at the highlight's share, each place
  held from 0 to 1 about the ground's own share as a pixel's is) and
  the fill its troughs lose, the slope at 0.57 of a drawn crest's (0.66
  for the crests that break off, half of them the forked field's 1.4
  times as far apart). The main pass adds the sun's to the layer's
  detail (`groundRippleToneSun`) and multiplies the fill. No spec
  field: a layer without ripples has no tone. Verified in the worktree's
  editor (build 1225) with Sands' G49a numbers, against stage a, the
  same views, saving off, clear sky: at 11:00 the far sand past the
  crests 174.8 and 172.1 in luma where it was 182.5 and 176.2, the
  rippled sand before it 172.8 (174.5); at 16:30 the flats north of the
  pad 104 to 114 row by row where they were 117 to 128, the rippled
  rows near the camera 97 to 115 both times; the brightest of level
  sand lower, never higher. No GL error in the log. What it costs is
  G49d's to measure.
- **c. A grain in the world.** Grains of a few millimetres laid on the
  ground (cells, not the picture's pixels), each a tone of its own
  (the sand's own colour, a paler and a darker share, a few reddish and
  brown), lit by a small relief of their own, and drawn as their mean
  where a pixel spans several of them, so nothing shimmers; in place of
  E54's speckle, which stays to compare. Procedural: no texture unit,
  of which the object program has none to spare. Done when a frame a
  metre from the sand reads as grains and one at 20 m as an even tone,
  with no shimmer moving the camera.
  **Built (2026-11-25):** `GroundLayerSpec::worldGrainMetres` (0, none),
  `worldGrainRelief` and `worldGrainVariety`. Grains on the ground's own
  cells, the nearest of nine jittered middles (`GroundLayerWorldGrainOf`):
  a dome six tenths of a cell wide and a tone of its kind (60 % the
  layer's, 22 % dull 0.84, 8 % reddish, 10 % brown, none paler, each up to
  8 % darker), and clumps four times as large under them, a quarter as
  strong and their tones 0.15 as far apart; each size drawn as its mean
  (the sampled hollow 0.50, the kinds' mean tone) as it shrinks from three
  pixels across to one, run down a face where the layer flows as E54's
  grain does, flat where it is pressed or a fine bank too steep. **Not as
  the stage first said:** E54's speckle and roughness stay. With them off
  the sand read as a paste again at the picture's size, and grains of 3
  to 5 mm are under two pixels from a player's eyes, so they add nothing
  there; domes a centimetre across read as bubbles. Sands takes 8 mm
  grains of colour alone (relief 0), the user's choice of three.
  Verified in the worktree's editor (build 1225): the view moved 1.5 cm
  changes the picture as much with the grains as without them (1.30
  against 1.39 far, 4.56 against 5.11 near, in mean luma), the sand's
  brightest twentieth lower, never higher (177.6 against 184.8 near). No
  GL error in the log.
- **d.** Sands' to tune (G49d); nothing of the engine's but what its
  numbers need. **Done (2026-11-25)** with no engine change. What a, b
  and c cost was measured there, in this worktree's editor (build 1225,
  RTX 5080, the game view 1179 by 663 beside other editors): the GPU's
  median 7.8 to 8.1 ms on the pad's view and 8.6 to 8.8 on the dune's
  with everything on, with the grains off and with the ripples off as
  well, three runs each, the differences under the runs' own spread.

Each stage adds its numbers to `GroundLayerSpec` with defaults that draw
as before, so another game sees nothing change, and its module ABI goes
up once for the stages together.

**E63 — The sun's disk drawn dimmer than its light (2026-11-26, branch
`claude/moon-size-brightness-shadow-dac3c2`, module ABI 151; merged
into master).** For Sands' G50 (its D221: "ayın büyüklüğünü yarıya indir ve
parlaklığını da azalt"). A physical sky's disk is drawn at its light over
its solid angle, so a moon drawn small and lit as the game lights it was
many times white, and halving it made it four times brighter.
`EnvironmentSpec::sunDiskBrightness` (scene.json's environment
`"sunDiskBrightness"`, 0 to 1, 1 by default) scales the disk drawn in
the sky, through a volume of clouds and in a traced frame's, and nothing
of its light on the world; a scene that names none is drawn as before.

**E64 — Stones on a ground layer: dark specks, then a few pebbles
(built 2026-11-26, branch `claude/sand-texture-game-2894b5`; all three
stages, module ABI 152, one past E63's 151 at the merge; merged
into master 2026-11-26).** For Sands' G51 (its D222): the user brought two photographs
of sand with dark specks and a few pebbles on it ("kumda, burdakilere
benzer ekstra parçacıklar bulunabilir"), and of three drawn on the
game's own frame chose specks with a few small pebbles ("2 - benek +
çakıl"). Drawn by the ground layer in the world, as E62c's grains are,
no object each. The stages, one at a time with Sands' of the same
letter:
- **a. Dark specks.** `GroundLayerSpec::stoneSpacingMetres` (0, none),
  `stoneMetres` (the largest's width, at most a fifth of the spacing)
  and `stoneBare` (the share of the ground with none), checked by the
  spec check. `GroundLayerStonesAt` reads the one square of that side
  holding a point: a speck at most, in its inner four fifths, a third
  to the whole of the width (most of them small), a little long and
  turned its own way, near-black, dark brown or dark grey, its colour
  itself and not a multiplier of the layer's; the squares kept by a
  value noise nine squares across, so they lie in patches. A speck
  narrower than 1.2 pixels is drawn that wide and as faint as it is
  smaller, so it keeps its share of the pixel as it shrinks and far
  off there is nothing to see. The main pass lays them over the
  layer's colour by its cover, none on a mark and none where E58's
  fine bank is smooth; `GroundLayerStonesFlowing` runs them down a face
  that flows (E56). **Built (2026-11-26):** module ABI 152. Verified
  in the worktree's editor (build 1226) with Sands' 7 cm, 12 mm and
  0.2: specks where the Sands' option drew them, unevenly, the far
  ground the same with them and without, strokes clean, nothing
  flickering; the rest is Sands' G51a.
- **b. Small pebbles.** A sparser lattice of dark pebbles of 5 to
  15 mm, lit as low domes, half sunk, each with a soft shadow on the
  ground away from the sun; none past where they are under a few
  pixels.
  **Built (2026-11-26):** `GroundLayerSpec::pebbleSpacingMetres` (0,
  none) and `pebbleMetres` (the longest, at most a tenth of the
  spacing), checked by the spec check. `GroundLayerPebbleAt` reads the
  one square holding a point: seven in ten hold a pebble in their middle
  three fifths, half its length to the whole, a third longer than wide,
  turned its own way, standing out by a third of its width: its slope
  (held to 2 at its rim) is added to the layer's as its ripples' are, so
  the sun lights it as a dome; the layer round its foot loses up to 0.45
  of the fill; its shadow, itself moved away from the sun by its height
  over the sun's height (no farther than its length), takes up to 0.85 of
  the sun from the layer beside it, through the pass's `visibility`
  (`groundPebbleShadow`); its colour its own, near-black, dark brown or
  dark grey. Drawn from two pixels wide, whole from two and a half; none
  on a mark, on a smooth fine bank, nor where the layer flows. Module ABI
  152 still, the stages together. Verified in the worktree's editor
  (build 1226) with Sands' 1 m and 4.5 cm: lit as stones with their
  shadows at 11:00 and 16:30, the far ground the same with them and
  without; the rest is Sands' G51b.
- **c.** Sands' to tune together, with the frame's cost. **Done
  (2026-11-26)** with no engine change: in this worktree's editor (build
  1226) the GPU's median 8.8 to 9.5 ms with the stones and without, on
  Sands' feet view and dune view, three to six runs each, the
  differences under the runs' own spread.

**E65 — Textures kept compressed on the GPU (laid out 2026-11-26,
branch `claude/game-stuttering-other-computers-0c0330`; stages a to d
built; merged into master on 2026-11-26 at module ABI 153, renumbered
from its branch's E63 and ABI 151, which master's sun disk (E63, ABI
151) and stones (E64, ABI 152) had taken).**
For Sands, out of the user's "oyun başka bilgisayarlarda kasıyor şuanda",
and their choice of this way over smaller maps ("2 ile başlayalım").
Measured on Sands' v28 development export on the RTX 5080 (16 GB): the
player held 7.6 GB of the GPU's own memory and 9.2 GB of private memory,
where its frames cost 2.8 to 6.5 ms of the GPU at 1920 by 1080 and its
ticks under 2 ms. Every texture is uploaded as RGBA8 and mipmapped by
the driver (`TextureLoader::UploadRgba`); Sands' models carry 406 maps,
most of them 2048 square, 7,663 MB so, the garage's blower alone 656 MB
and the garage 648. A card with 8 GB or less cannot hold that, and its
driver moves textures in and out across the bus while the game draws,
which is a stutter; a machine with 16 GB of memory pages as well. It was
about 9 GB from Sands' v19 on, so it is not new, only not tried on a
smaller machine before. Block compression keeps a map a quarter (BC3,
BC5) or an eighth (BC1) of that on the GPU and as it is drawn, and is
what every GPU since DirectX 10 samples natively; S3TC (BC1 to BC3) and
RGTC (BC4, BC5) are in GL 3.3 on Windows and in the Mac's GL 4.1, BPTC
(BC7) not on the Mac, so BC7 is not used.

The stages, one at a time (verified, one commit each, a report and a
wait):
- **a. What the textures hold, counted.** The runtime counts every
  texture it uploads, by format, with its bytes on the GPU (its levels
  together), and `get_state`'s `game.assets` gives them (`textures`,
  `textureBytes`, by format), so each stage after it is a number. Done
  when Sands' v28 scene reads about 7.6 GB there, as the Windows
  counter `\GPU Process Memory(...)\Dedicated Usage` said of the
  player.
  **Built (2026-11-26):** `TextureLoader` keeps what it holds by GL
  name, from an upload to its `Release`, with its format and its mip
  chain's bytes (`HeldByFormat`, `LargestHeld`), and `get_state`'s
  `game.assets.textureMemory` gives the textures, their bytes and
  megabytes, each format's and the twelve largest. It counts a
  project's images and the runtime's own alike. Verified in the
  worktree's editor (build 1226) with Sands' worktree at master's v28:
  371 textures and 6,377 MB once its first scene was in, 375 and 6,388
  with the test ground laid, all RGBA8, the largest the field office's
  and the garage's 4096-square maps (85.3 MB each), where Windows
  counted 6,861 and 6,901 MB of the GPU's own memory for the whole
  editor; none at Home, the project closed. The player's 7.6 GB was
  after a drive had drawn the vehicles' maps as well. No module ABI
  change: no service a game calls changed.
- **b. BC1 and BC3 made on the decoding workers.** After a texture is
  decoded (`TextureDecoder`, off the main thread), its worker makes its
  mip chain on the CPU, as `glGenerateMipmap` does, and encodes every
  level, BC1 where no alpha is under 255 and BC3 where some is, with a
  vendored single-header encoder (stb_dxt, public domain or MIT, in
  THIRD_PARTY_NOTICES.txt); the main thread uploads the levels with
  `glCompressedTexImage2D` and generates none. Only a project's own
  textures, a mesh's maps and its image files; the editor's icons, the
  UI's sprites and the glyph atlas stay RGBA8, so text and UI stay
  crisp. Where the driver has no S3TC the texture is RGBA8 as today; a
  raster debug switch draws every texture RGBA8, to compare. Done when
  Sands' scene reads under 1.5 GB of textures in a, the player's
  counter agrees, the load's seconds are measured against today's, and
  the user has looked at the buildings, the vehicles and the figure
  side by side with and without it and approved.
  **Built (2026-11-26), and the look approved by the user ("uygun",
  at the board of four views side by side):** a mesh file's own
  images are compressed on the decoding workers as what its materials
  read of them asks (`TextureLoader::CompressionKind`,
  `TextureCompression::Compress`, stb_dxt 1.13 fetched at a pinned
  commit by its hash): a colour map BC1, or BC3 where any alpha is under
  255; a metal-roughness map BC5, its green (roughness) and blue
  (metalness) each a channel of its own, swizzled back to green and blue
  (`CompressedLevels::swizzle`), so no shader changed; a normal map
  RGBA8 as before, for c. Images beside the meshes (the UI's, the
  sprites', the sand's) are not compressed. The main thread uploads the
  levels (`TextureLoader::UploadCompressed`, counted in a's numbers by
  their format); `set_raster_debug`'s `textureCompression` false loads
  every texture from then on RGBA8, to compare; the asset service's
  load line says what the compression took of the workers' time. BC5
  for metal-roughness rather than BC1: on three of Sands' maps BC1 was
  within one step of 255 on the whole and 19 to 28 steps out at its
  worst texels, BC5 4 to 12, for 265 MB more. Module ABI 153 (151 on its branch; master's E63 and E64 took 151 and
  152 first)
  (`RasterDebugSettings` grew). Verified in the worktree's editor
  (build 1226) with Sands' worktree at master's v28, saving off, 10:00
  held, clouds off: its first scene 371 textures and 2,931 MB (RGBA8
  125 normal maps 2,135, BC5 123 at 530, BC1 123 at 265) where it was
  6,377 MB, and with the test ground's vehicles 396 and 3,073 MB;
  Windows counted 2,248 MB of the GPU's own memory and 3,608 committed
  for the whole editor, where it was 6,861 resident. The encoding takes
  about 76 ms of a worker a 2048-square map with its chain (17 to 19 s
  of the workers' time together for the first scene's 232 to 234
  maps; 74 ms on one core of the Ryzen 9850X3D outside the engine): in
  the Debug editor the first scene came in in 5.9 and 8.0 s compressed
  and 11.1 s as RGBA8, its uploads 1.4 to 1.6 s against 2.6 (the
  longest 36 to 59 ms against 84). A Release player was not measured:
  this worktree's build folder had its carried Windows player turned
  off (`GHOST_WINDOWS_PLAYER=OFF`, its cache alone), since the player's
  sub-build's objects lie 263 characters deep under a worktree of this
  name and cl.exe stops at 260. Four views side by side with and
  without it (the office's counter, the office, the garage, the
  Dredger's trailers): the buildings and vehicles differ by 0.5 to 1.8
  steps of 255 on the whole, the larger differences on the clerks, the
  spoon and the hand, which move between runs.
- **c. Normal maps as BC5.** (2,135 of b's 2,931 MB; 530 as BC5, the
  first scene 1.3 GB.) A mesh's normal map is asked for as one
  (the material's slot goes with the request into the decoder), kept in
  its red and green as BC5, and the object program rebuilds its blue
  from them; BC1 bends a normal map's light in blocks. Done when the
  same views with and without it differ in their light by no more than
  b's colour maps do.
  **Built (2026-11-26):** a normal map is BC5 of its red and green
  (`CompressionKind::Normal`), its blue swizzled to zero, and the
  object program reads X and Y from any normal map and rebuilds Z as
  the square root of one less their squares, so a map kept RGBA8 (the
  switch off, or a driver without S3TC) is read the same way and glTF's
  tangent-space normals need nothing more. Verified in the worktree's
  editor (build 1226), saving off, 10:00 held, clouds off, the same
  four views: Sands' first scene 371 textures and 1,341 MB (BC5 243 at
  1,060, BC1 123 at 265, RGBA8 5 at 16: none of a mesh's), from b's
  2,931 and a's 6,377; 348 maps encoded in 23.8 s of the workers' time
  together, the first scene in in 6.7 s. Compressed against RGBA8 under
  the same program the garage, the Dredger's trailers and the office
  differ by 0.6 to 1.0 steps of 255 on the whole; Z rebuilt against Z
  as stored, both RGBA8, by 0.01 to 1.1. The view of the office's
  counter differs by 6.6 in both, the camera's exposure settling
  otherwise two seconds after the jump, not the maps. While the
  trailers' maps came in the RGBA8 run had 21 frames over 83 ms in 15
  s (the longest 600 ms) and the compressed one 1 (216 ms): the
  compressed maps come with their chain made. No GL error, no program
  that failed.
- **d. Encoded once.** The levels a worker encoded are kept on disk,
  keyed by the source's bytes and the encoder's version, in the
  editor's work folder for a project and in a player's local data
  folder, and an export carries them, so neither a second load nor a
  player's first one encodes anything. Done when a second load is as
  fast as today's or faster, and an export's first run encodes nothing.
  **Built (2026-11-26), without the export's part:** the levels a
  worker encoded are kept in `Constants::TextureCacheDir()` (the
  workspace's `work/texture-cache`, a player's own data folder's), a
  file each named by a hash of the image's bytes, its kind and the
  encoder's version (`TextureCompression::KeyOf`, `ReadKept`, `Keep`:
  written beside and renamed into place, read only when it is a whole
  chain of its version), and a worker that finds an image's reads them
  instead of decoding and encoding. The export does not carry them:
  Sands' are 1.3 GB, where its whole export is a 509 MB zip, so a
  player encodes on its first run instead (about 24 to 37 s of the
  workers' time on the Ryzen 9850X3D, so a few seconds; more on a
  machine of fewer and slower cores) and never again. Verified in the
  worktree's editor (build 1226), the cache empty at first: the first
  load encoded 366 maps and kept 348 files, 1.3 GB, no part left (14
  maps read back already, one image in more than one model); the next
  load read all 364 back in 2.0 s of the workers' time together,
  textures in in 6.5 s and 5.0 s (the longest upload 61 and 12 ms),
  1,341 MB as before; the garage drawn from them differs from c's by
  2.1 steps of 255 on the whole, within two identical runs' spread (the
  clerk and the hand move); the largest kept file cut to half its bytes
  was encoded again and kept whole at the next load (363 read back),
  with no GL error.
- **e. On a smaller machine.** Its export needs this worktree's
  carried Windows player, which is off here (b): an export from
  master's editor after the merge, or from a build folder of a shorter
  path.
  **Its export made (2026-11-26), the run on the smaller machine
  awaited:** the Windows player built Release in a build folder of a
  short path (the scratchpad's, as the editor's sub-build is
  configured) and laid into this worktree's editor bundle as its build
  lays it; Sands' development export from that editor, 562 MB,
  `Desert Sweepers 28 - Dev (E65 compressed textures)` on the
  Desktop's `exports` with its zip. Measured on this machine (RTX 5080,
  Ryzen 9850X3D) against v28's export, each alone beside other
  sessions' editors: the GPU's own memory 1,890 MB where v28 held
  7,626, private memory 2,899 MB where it held 9,199; the first run's
  350 textures in 3.0 s (346 encoded, 15.2 s of the workers' time),
  the next run's in 0.66 s (all read back, the longest upload 7 ms)
  where v28's took 2.1 s (the longest 29 to 34 ms); the picture's cost
  the same, 6.71 and 8.02 ms of the GPU at 1920 by 1080 in two views
  where v28's was 6.33 and 7.99 under the same load (this build has
  master's E61e besides). Quit cleanly (exit code 0). The user's other computer, where the game
  stutters: an export run there, its GPU memory and its frames' spikes
  counted against v28's. Done when the user says it no longer stutters,
  or what is left is named.

**E66 — Grain and ink: a picture drawn as an illustration (begun
2026-11-26, branch `claude/game-shader-render-settings-20f937`;
stages).** For Sands' G52 (D223), out of the user's "oyuna grain post
process mi eklesek, veya contour'lu shader" and, of the looks drawn on
the game's own frames, "mix 1 + A + D": a fine grain over the picture,
an ink line round what stands, the sand's height drawn in contour
lines, a grain anchored to the surfaces in their shade, and a grain in
the sky (Sands' `tools/art/concepts/images/art-direction/drafts/
render-grain-kinds-board-01.jpg` and its close-up, git-ignored). E61
drew everything where the light is worked out; the grain and the ink
are the first parts drawn over the finished picture, in the post pass
(E38), before the UI, so the HUD has neither. Every new part is a
scene number, none unless named, so a scene that names none is drawn as
it was. The stages, one at a time (verified, one commit each, a report
and a wait), each with Sands' G52 stage of the same letter:
- **a. A fine grain over the picture.** The camera's `"grain"`, the
  noise's spread in the screen's range (0 to 0.2), and `"grainSize"`,
  a grain's size in the pixels of a picture 1080 high: in the post
  pass's composite, a noise of one tone for the three channels, new
  every frame, near a normal one, most in the middle tones and a third
  of it in the darkest and brightest, so the sand at red 255 is not
  turned grey; the post pass drawn whenever it is named.
  `set_raster_debug`'s `grain` turns it off to price it. Done when
  Sands' frames show it at 1:1 as the board's fine grain does, and a
  frame costs no more than 0.1 ms more on the GPU.
- **b. Contour lines on a ground layer.** `GroundLayer::Spec`'s
  `contour...`: a line every so many metres of the ground's height, a
  given width in pixels whatever its distance (from the height's
  change across a pixel), a share darker, faded where the lines crowd
  closer than a few pixels and past a reach, each height moved a
  little by a slow noise so the lines are not ruled. Done when Sands'
  dunes show their contours from the start and from a dune's top, none
  shimmering as the camera moves.
- **c. An ink line round what stands.** In the post pass, from the
  frame's depth: where the distance jumps (a silhouette) and where the
  face's turn, read off the depth's slope, breaks (a crease), a line a
  given width in pixels, the picture there drawn a share toward a dark
  ink of its own colour, fading with distance; the sky and the clouds,
  which have no depth, never inked; the ground's soft turns under the
  crease's threshold. Done when Sands' camp has its buildings and props
  outlined from 5 to 40 m, the dunes' ridges a fainter line against
  the sky, nothing crawling along an edge as the camera moves, and a
  frame costs no more than 0.3 ms more.
- **d. A grain in the shade.** In the object program and a ground
  layer: where a face's light falls toward the ramp's shade (E61b), a
  grain anchored to the surface, its cells a pixel's footprint rounded
  to a power of two of metres and blended across the step, so it does
  not swim as the camera moves nor shimmer far off; a share, darkening
  and lightening. Done when Sands' shaded walls and a dune's shaded
  face read as grained at 1:1 and its sunlit faces as clean.
- **e. A grain in the sky.** In the sky's pass and the clouds': a grain
  fixed to the view's direction, not to the screen, so it stays on the
  sky as the camera turns, a share, more in the sky's and the clouds'
  shade than in their light. Done when Sands' sky reads as fine grain
  at 1:1 and not as dots from across the room, the clouds no darker.

Stage a, **built 2026-11-26** (module ABI 152): `EnvironmentSpec`'s
`cameraGrain` and `cameraGrainSize`, read and written as the camera's
`"grain"` and `"grainSize"` (written only when named), inspector
fields, `set_camera`'s `grain` and `grainSize`, `set_raster_debug`'s
`grain`, and `PostFrame`'s grain, its size in the target's pixels (the
size times the target's height over 1080, a pixel at least) and the
frame's seed, so the post pass is drawn when any of the bloom, the
shimmer or the grain is. In the composite, after the bloom: four
integer hashes of the cell and the frame summed, near a normal noise,
blended smoothly between cells where a grain is wider than a pixel and
brought back to its spread, added to the three channels alike, times
`0.35 + 0.65 * (1 - (2L - 1)^2)` of the pixel's luminance. Verified in
the worktree's editor (build 1226) with Sands' G52 a at 0.045, the game
paused and the grain toggled on one frame: its spread in the middle
tones 9.1 to 9.6 of 255 in three views (11 asked, less where the sand's
red stands at 255), 2.6 to 3.6 in the brightest, the mean moved by 0.5,
the frames 9.1 to 9.7 apart from one to the next, the HUD untouched;
the GPU's median 4.705 ms with it and 4.703 without over eight
alternating rounds of 2 s at 1179 by 663 (the bloom already draws the
pass). Not exercised: the Mac.

Stage b, **built 2026-11-26** (module ABI 153): `GroundLayer::Spec`'s
`contourAmount`, `contourMetres`, `contourPixels`, `contourReach` and
`contourWobbleMetres`, their uniforms, and `set_raster_debug`'s
`groundContours`. `GroundLayerContours`, in a literal of its own, is
what the layer's colour is multiplied by: the height, moved by up to
the wobble by a noise 17 m across, in lines' units; how many pixels a
point is from the nearest line, from that over the length of its
derivatives; a line as wide as asked, its edge a pixel's soft; faded
where the lines come closer than 8 pixels (gone at 4), on a face
flatter than a rise of 0.05 (none under 0.025, the face from the
position's derivatives, so the pads and the clay floor have none), and
from six tenths of the reach to all of it. Verified in the worktree's
editor (build 1226) with Sands' G52 b (1 m, 2 pixels, 0.5, 250 m, 0.4
m): the dunes' faces lined and a dune's top seen from above in closed
rings, the camp's flat ground bare; moving 5 cm a frame up a dune, the
frames 0.97 to 0.99 apart with the lines and 0.90 to 0.92 without, the
same at every step (nothing crawls); the GPU's median 4.04 ms with them
and 4.00 without over eight alternating rounds. Not exercised: the Mac.

Stage c, **built 2026-11-26** (module ABI 154): `EnvironmentSpec`'s
`cameraInk`, `cameraInkPixels`, `cameraInkReach` and `cameraInkCrease`,
read and written as the camera's `"ink"`, `"inkPixels"`, `"inkReach"`
and `"inkCrease"` (written only when named), inspector fields,
`set_camera`'s four, `set_raster_debug`'s `ink`, and `PostFrame`'s
four, the width in the target's pixels (times its height over 1080, a
pixel at least); the post pass is drawn when the ink is named, and the
frame's depth copied for it as for the shimmer. In the composite, after
the bloom and before the grain, read where the picture was read from
(so a shimmering edge keeps its line): one over the distance, which
changes evenly across a flat face in the picture, at the pixel and at
its neighbours the width away along four directions; a silhouette
where the pixel stands nearer than the line through two of them by 3 %
to 8 % of its own nearness (so only the nearer side is inked, and the
sky, at no depth, never), a crease where the slope on one side is not
the other's by 35 % to 65 % of the two while neither jumps by 1.5 %;
between two whole widths blended; faded from half the reach to all of
it; the picture taken that share toward `0.45 * colour * colour`, a
dark ink of its own colour. Verified in the worktree's editor (build
1226) with Sands' G52 c (0.8, 2 pixels, 150 m, crease 0.6): of three
tries (0.6 to 0.8, 1.5 to 2.5 pixels, 150 to 200 m) the camp's
buildings, props, fences and the first-person arms and spoon outlined
from 5 to 40 m, the windows' and the boxes' edges as creases, the
ripples, the contour lines and the clouds not inked; a dune's ridge
against the sky inked as darkly as a building up to 75 m, then fading;
moving 5 cm a frame, the frames 1.20 to 1.23 times as far apart with
the line as without, the same at every step (nothing crawls); the
GPU's median 9.54 ms with it and 9.46 without over eight alternating
rounds of 2 s at 1179 by 663 (the bloom already draws the pass). Not
exercised: the Mac, a vehicle seen from outside.

Stage d, **built 2026-11-26** (module ABI 155): `EnvironmentSpec`'s
`lightRampGrain` and `lightRampGrainPixels`, read and written as the
light ramp's `"grain"` and `"grainPixels"` (written only when named),
inspector fields, `set_light_style`'s two, `set_raster_debug`'s
`shadeGrain`. The object program, the ground layer's and the
heightfield's with it, carries each point in its object's own frame
(`vObjectPosition`: a mesh's own vertex, an instance's before its
matrix, the ground's world point), so the grain goes with a vehicle or
the tool in hand rather than swimming over them. Where the ramp is
drawn, a face's shade is how far its lit share falls under `edge +
softness` (all of it where no sun reaches); there the light is
multiplied by one plus the grain times its share, times the ramp's own
amount (so a night or an overcast sky that draws the ramp out, as
Sands' does, draws the grain out with it), times the shade. The grain is
a cell's integer hash, its cells a power of two of the object's units,
the one no wider than the pixel's footprint times `grainPixels` and the
one twice that, blended by where the footprint falls between them and
brought back to its spread, so it is as many pixels wide at every
distance and grows by halves without a jump. Verified in the
worktree's editor (build 1226) with Sands' G52 d (0.4, 3 pixels): of
four tries (0.15 to 0.4, 2 to 3 pixels) the garage's booth walls,
the fences, the tank's legs, the generator's side, the glove and the
spoon's turned side read as grained at 1:1 and the sunlit faces as
clean; a dune's face turned from the sun grained lightly; moving 5 cm
a frame the frames as far apart with it as without but for a steady
share at every step (4.36 against 4.34, 10.57 against 10.10 on a dune
face), so nothing swims; under a held overcast sky the whole picture
is in shade and grained (the post pass's grain is the stronger there),
at 22:00 none (the ramp drawn out); the GPU's median 9.266 ms with it
and 9.274 without over eight alternating rounds. Not exercised: the
Mac, a vehicle driving.

Stage e, **built 2026-11-26** (module ABI 156): `EnvironmentSpec`'s
`skyGrain` and `skyGrainPixels`, read and written as the physical sky's
`"grain"` and `"grainPixels"` (written only when named), inspector
fields, `set_sky_paint`'s `grain` and `grainPixels` (which name no
paint), `set_raster_debug`'s `skyGrain`. The volume clouds' picture is
laid over the sky in the sky's own pass (E51), so the grain is drawn
once, at the end of that pass, over the sky and its clouds as they are
drawn, painted or not: one tone for the three channels added to the
encoded colour, a cell's integer hash of the view's direction in a
grid a power of two of radians wide, the one no wider than the pixel's
angle times the size (in the pixels of a picture 1080 high, a pixel at
least) and the one twice that, blended and brought back to a spread of
one, so it keeps its place on the sky as the view turns; all of the
spread up to a luminance of 0.3, a third of it at white, and faded out
under 0.12, so the clouds' lit tops are grained least and a night's
dark sky is not lifted. Verified in the worktree's editor (build 1226)
with Sands' G52 e (0.04, 3 pixels): of four tries (0.025 to 0.06, 2
to 3 pixels) 0.025 hid under the picture's own grain and 0.06 read as
dots; with the picture's grain off and the sky's toggled over one
paused frame, its spread 4.4 to 5.2 of 255 in the sky's middle tones
and 4.8 in the clouds' bright ones at 10:30, the mean moved by +0.2 at
most (the clouds no darker); under a held overcast sky 8.1 on the
grey deck; at night none on the dark sky and 7.6 on the dimly lit
clouds, the stars kept; turning the view a degree at a time, the grain
alone (each frame with it less the same frame without) correlates 0.34 from
one frame to the next at the sky's own shift of 9 pixels and 0.02
unshifted (0.63 and 0.05 at 8 pixels' size: a part of a pixel's shift
blurs a small grain), so it turns with the sky; the GPU's median 9.32
ms with it and 9.30 without over eight alternating rounds. Not
exercised: the Mac, the old (not volume) clouds, a traced frame (whose
sky has none).

**Merged into master 2026-11-26** on the user's word ("birleştir"), as
E66: it was E64 on its branch, and master had taken E64 (stones on a
ground layer) and E65 (textures kept compressed) meanwhile, and module
ABI 152 and 153 with them, so the merge is module ABI 157. The contour
lines (b) are drawn over the layer's stones and pebbles as over its
sand.

**E67 — A cel material for what stands (2026-11-28, branch
`claude/game-shader-render-settings-20f937`; Sands' G55, D226).** The
user asked for every object to use a cel shading material. E28's
`cel` steps the sun's lit share once, its lit band held at level
ground's light. At noon that changes little. Under a low sun it dims
every face turned to it, so the evening's warm walls went grey. E67
adds two numbers to the scene's `cel`, written only when named, so a
scene without them draws as before:
- `"bands"` (1 to 4; 0 keeps E28's step) steps the face's own lit
  share into that many flat bands. The first is at `edge`, the rest
  evenly above it, each band the next level of the share. A face
  turned to a low sun keeps its light, and the bands follow the shape
  as the light does.
- `"shine"` (0 to 1) is the share of the sun's highlight and the sky's
  reflection that what stands keeps, its metal's sun lobe too.

Both go through `EnvironmentSpec::celBands` and `celShine`, the
inspector, `set_light_style`'s `celBands` and `celShine`, and the
look's numbers (`game_look` in Sands). The ground layer's own light
(E34) is untouched, so the sand draws as before. Module ABI 158.

**Built 2026-11-28** in the worktree's editor (build 1228), with
Sands' camp at 12:00 and 17:00 shot with cel off and in three settings.
At 17:00, E28's step had turned the shed's sunlit wall lavender-grey.
With 2 bands, edge 0.15, softness 0.04 and shine 0.3, the wall keeps
its warm light as one flat band, its shade one flat lavender band, and
the line between them is crisp. At noon the change is a mean 6 to 9 of
255, less under Sands' strong fill (1.5). A scene written back by the
editor keeps the numbers. Not exercised: the Mac.

**E68 — The ground out of the cel step, and a soft shadow's middle
(2026-11-28, branch `claude/game-visuals-quality-00eac4`; Sands' G56 a,
D227).** Found while Sands' picture was looked over for defects. No
module ABI change: both are in the shaders.
- **a, a heightfield is not stepped.** E67 said the ground layer's own
  light was untouched, and its numbers were, but the cel step itself
  was applied to every surface the object program draws, a heightfield
  with them. On Sands' sand each ripple's face fell to one side of a
  band's edge or the other: dark flecks all over the sand, a soft
  shadow's edge on it broken up along the ripples, a dune's turn from
  the sun a jagged band. The step and the cel's share of the shine are
  now for `u_heightfield == 0` alone.
- **b, a soft shadow's middle is settled by its penumbra.**
  `SunVisibilitySoft` answered 0 wherever all eight depths of its
  search stood in the way. The search and the penumbra are not the same
  disk: their caps differ (24 and 32 texels), and the search reads the
  nearest texel's raw depth where the comparison is filtered and
  biased. So the shadow's middle had a hard, jagged edge inside its
  soft one, and dark islands stood in a wide penumbra. Where all eight
  stand in the way, eight comparisons over the penumbra's own width now
  decide: none lit is the middle, any lit pays for the thirty-two.

**Built 2026-11-28** in the worktree's editor (build 1228), Sands' camp
at 10:30, the game view at 2320x1305, the same views before and after
(`quality-stage0-before-after-01.jpg` in Sands' drafts, git-ignored).
The sand's flecks and the broken shadow edges are gone with the cel
material on, as they were with `game_look`'s `cel` off on master, which
is how a was found. The median of luma's spread within 32-pixel blocks
fell from 6.7 to 4.4 at the camp and from 7.5 to 5.4 underfoot. The
hard islands in the portal's penumbra are gone. Not done or not
measured: that wide penumbra is still smudged at its edge; what b's
eight comparisons cost in a shadow's middle; a point none of the eight
depths block is still answered lit, so a thin caster's soft shadow can
still break; the Mac.

**E69 — A ground layer's own colour in the shade (2026-11-28, branch
`claude/game-visuals-quality-00eac4`; Sands' G56 b, D227).** Sands'
orange sand in the shade was a grey olive-brown, about (110, 96, 72)
on the screen beside (225, 151, 91) in the sun: lit by the sky's fill
alone, a saturated orange keeps little of its colour. The scene's shade
tint (E27) multiplies the surface, so a blue shade on that sand is a
grey brown, and no number of the game's reached it.
- `GroundLayer::Spec` takes `shadeColor`, `shadeAmount` (0 to 1; 0, the
  default, draws as before) and `shadeEdge` (0 to 1, 0.6).
- Where the sun does not reach the layer (a shadow on it, a cloud's, a
  face turned from the sun), it is drawn `shadeAmount` of the way
  toward `shadeColor` under the luminance level ground has in the open,
  its ripples' troughs with it. So the colour is read against the
  layer's own `color` as the two are drawn side by side. All of it
  where no sun reaches, none from `shadeEdge` of level ground's sun up,
  by the sun's share against level ground's, as the ramp reads it
  (E61b).
- `GroundLayer::SetShadeShare` (0 to 1, 1 until called) is how much of
  it is drawn now: a colour made for the day's sun is none for a moon's
  shadow, so a game with a night turns it down through the dusk.

Module ABI 159.

**Built 2026-11-28** in the worktree's editor (build 1228), Sands' camp
at 10:30, the game view at 2320x1305. With `shadeColor` #A85030 at
0.85, a shadow on the sand reads (134, 65, 40) beside the sunlit
(228, 149, 85), and a dune's face turned from the sun is that
terracotta. Lit by the fill's luminance first, the same colour came out
near black, and the colour chosen said nothing of the one drawn, which
is why it is read against level ground's light. At 22:00 with the share
at 0 a shadow on the sand is the night's own. Not exercised: the Mac; a
layer with marks or wetness under the shade was not looked at apart.

**E70 — One drawing language: a cloud's outline, the shade's edge, what
is held (2026-11-28, branch `claude/game-visuals-quality-00eac4`; Sands'
G56 c, D227).** With a cel material on what stands (E67), Sands' frame
still had three other ways of drawing in it: clouds as a mist, the sand's
shade as a soft turn, and a hand before the camera in blotches. Each is a
number, none at its default.
- **a, a cloud's outline as an edge.** The scene's clouds take
  `"paintCrisp"` (0 to 1): where a volume covers under about a third of
  what is behind it, it is not drawn, and from a little over that it
  covers it whole, its light and its fading into the far sky scaled with
  it. It is done where the volume's picture is laid over the sky, which
  is filtered as it is read, so the edge is a smooth line across its
  texels. Through `EnvironmentSpec::cloudPaintCrisp`, the inspector and
  `set_clouds`.
- **b, the shade's edge by the ground's shape.** E69's shade was read
  off the lit share with its ripples and grains in it, soft over the
  first six tenths. A ground layer's `shadeEdge` is now where the shade
  ends and `shadeSoftness` how wide, by the share the ground's own shape
  takes of the sun. A narrow one is a clean line along a dune's brink
  and round a shadow; read off the ripples it would be flecks along
  every one, as the cel step's were (E68). 0.3 and 0.6, the defaults,
  are a soft turn.
- **c, what is held is not stepped.** The scene's `cel` takes `"near"`
  (metres): nearer the camera than that a surface has none of the step,
  and all of it from 2.4 times as far; an ink line's creases (E66c)
  fade with it, its outline kept. A cel's bands say a shape at a
  distance. On a hand or a tool that fills a quarter of the picture
  they were blotches, and every edge of the model's faces was an inked
  crease. Through `EnvironmentSpec::celNearMetres`, the inspector,
  `set_light_style`'s `celNear` and the look's numbers.

Module ABI 160.

**Built 2026-11-28** in the worktree's editor (build 1228), Sands' camp
at 10:30, the game view at 2320x1305, each first as constants in the
shaders and looked at before it was wired
(`quality-stage2-before-after-01.jpg` in Sands' drafts, git-ignored).
With `paintCrisp` 1 the clouds are shapes with edges; some thin wisps
come out as drips. With the shade's edge 0.08 wide the line was
blotched by the ground's own bumps; at 0.16 it is clean. With `near`
0.9 the first-person glove and spoon are shaded smoothly inside their
outline. The frame's tones did not move (the camp's 5th to 95th
percentile of luma 93 to 218, then 94 to 221). The frame at the dunes
took a median 12.6 ms on the GPU, as before it. Not exercised: the Mac;
a path-traced frame, which has none of the three.

**E71 — A scene's lamps, and a ground layer's colour by night
(2026-11-28, branch `claude/game-visuals-quality-00eac4`; Sands' G56 d,
D227).** The engine had one light, the sun, a moon by night. Sands' camp
had lamps that glowed and lit nothing, and its night was one flat dark
mauve: an orange sand under a moon's blue light.
- **a, lamps.** A scene's environment takes `"lights"`: a list of
  `{"position": [x, y, z], "color", "intensity", "range"}`
  (`EnvironmentSpec::lights`, `LocalLightSpec`). A lamp lights what
  faces it by the square of the distance, brought smoothly to none at
  its range; the same to every side, no shadow. Its intensity is in
  candela, what it gives a face a metre away in lux, in the units the
  sun's lux are in, so it stands in the frame as a lamp of that
  strength would beside that sun or moon. The eight nearest the camera,
  by how far past their range it stands, are drawn, on everything the
  object program draws, the ground with it. They are laid over a
  surface's light after a cel's step and a ground layer's shade, which
  are the sun's. A game with a night turns their intensity with the
  hour by writing the environment, as it writes the rest.
- **b, a ground layer's colour by night.** `GroundLayer::SetNight(color,
  share)`: that share of the way, the layer is drawn in the colour's hue
  at the brightness it has, so its light and shade are as they were and
  only its colour is the night's; before the lamps, so under one the
  layer is its own colour.

Module ABI 161.

**Built 2026-11-28** in the worktree's editor (build 1228), Sands' camp
at 22:00 and 17:30, the game view at 2320x1305
(`quality-stage3-before-after-01.jpg` in Sands' drafts, git-ignored).
With eight lamps of 1,200 to 7,000 cd the Field Office's front at 22:00
has a 95th percentile of luma of 116 where it was 56, and 12.3 % of the
frame is warm where none was; the frame took a median 12.2 ms on the
GPU, 12.6 without them at the dunes by day. With a night colour of
#707C98 the moonlit sand is a grey slate blue and the pool under a lamp
orange. Not done: a lamp casts no shadow and lights through a wall; a
lamp is not a component of an object, so it is not in the Hierarchy or
the inspector and the scene's file is where it is set; no inspector
field or command names the list. Not exercised: the Mac; a path-traced
frame, which has neither.

**E71c, the rim and a lamp's faint light on a ground layer by night
(2026-11-28).** The user, of Sands' night: the far sand still muddy.
The rim (E28) is `surface * rim * (1 - facing)^power`, for what stands;
level ground far off is seen edge on, so all of it lay on the far
ground, in the layer's own colour: over a night colour, a mauve-brown
haze on the far sand and a brown stain in every shadow on it. Where a
layer is drawn in its night colour the rim on it is that hue too
(`GroundLayerNightHue`, which b's and the lamps' use as well), and a
lamp's light on it is the night's hue until it outshines what level
ground has in the open, so a pool has an edge and no thin wash of the
layer's own colour round it. Shaders only; module ABI 161 still.
Verified in the worktree's editor on Sands' camp at 22:00: the far sand
reads (57, 69, 117) beside the near sand's (50, 62, 109), where it was
(65, 67, 109) beside (52, 61, 107); the stains under the props are
gone; the day's frame is as it was. Not done: by day the rim still
lies whole on far ground.

**E72, a ground layer's grain gone where the ground is seen edge on
(2026-11-28).** The user, of Sands' sand some way off by night: still
dirty. E54's grain and speckle are on lattices sized to the longer of a
pixel's two spans of the ground, so that none shimmers; on level ground
seen across, the pixel spans ten or twenty times as far along the view
as across it, and each tooth was a streak two pixels high and tens
wide: the sand from ten metres to the speckle's reach was scratched
across. The grain's slope and hollow and the speckle fade where the
longer span is over four times the shorter (the longer squared over the
area the two spans make), gone by ten: on level ground from about four
eye heights off to ten, and not on a face turned to the camera. In the
object shader where the grain is read, no number of the layer's; found
by turning Sands' `grainRelief` to 0 in a run. Shaders only; module ABI
161 still. Verified in the worktree's editor on Sands' dunes, crops of
the sand ten to forty metres off, the mean of each pixel's luma less
its neighbourhood's: 1.73 for 4.15 at 22:00, 2.18 for 5.28 at 10:30;
the frames' tones as they were. Not done: the ripples, which where
their crests are two to four pixels apart on a far face are a stipple
under a low light. Not exercised: the Mac.

**E73, no ripples closer than three and a half pixels (2026-11-28).**
E48 drew a field of crests down to two pixels apart, fading from four,
"where it would only shimmer". But its crests wind, fork and break
off, and two to four pixels apart that is a stipple of short marks and
whorls, which a low light drew all over a far face, and more so with
Sands' ripples at 6.5 mm (its G56 g). A field is drawn whole to seven
pixels a crest and is gone at three and a half
(`GroundLayerRippleField`'s `shown`); E62b's tone takes its place as
before. Shaders only; module ABI 161 still. Verified in the worktree's
editor on Sands' dunes at 17:30, a crop of a far face, the mean of each
pixel's luma less its neighbourhood's: 3.50 for 4.44; by day the near
ripples are as they were. Not exercised: the Mac.

**E74, ripples under a low light, a far face with no marks or blots,
and the large ripples in the layer's shade (2026-11-28).** The user, of
Sands' G56 g: the ripples' troughs black at dusk, the far sand still
blurred and cheap. Four things in the object shader, no number of the
layer's new:
- `GroundLayerRippleLowShare`: a ripple's slope and its trough's loss
  of the fill light are drawn whole with the light over about 12
  degrees and down with its height over its length along the ground,
  to 0.35 and 0.5 at the horizon, in the drawn fields and in their tone
  (E62) alike. A slope turns a face by the same angle whatever the
  hour, so under a light along the ground every lee face lost all of
  it, and a trough then most of the fill light, which was all there
  was.
- A field of crests is shown by its own spacing as well as by the
  warp's at the point (`GroundLayerRippleField`): the few crests the
  warp draws farther apart outlived the field, short marks scattered
  on a far face.
- A set too fine to draw is drawn as its tone at the set's strength on
  the whole, not the patch's at the point (`GroundLayerRipples`): the
  patches the ripples lie denser in were soft blots on a far face.
- The layer's shade (E69) is read off the ground's shape with the
  large set's slope on it (`groundLargeSlope`): a rib metres across
  whose lee turns from the sun is in the shade's colour with the
  shade's edge, as the dune it lies on is. The small set's stays out,
  as E70 found it must.
Shaders only; module ABI 161 still. Verified in the worktree's editor
on Sands' dunes: the near ripples' darkest fiftieth at 17:30 at luma 65
for 39, the same crop at 10:30 126 for 128; a far face by day with
neither marks nor blots; with Sands' large ripples at 3 m and 9 cm the
far dunes ribbed, their lee faces the shade's terracotta at 16:30. A
frame costs about 3 ms more of 43 at 3540x1992 with the large set on.
Not exercised: the Mac.

**E75, the large ripples calm, and only past the small ones
(2026-11-28).** The user, of Sands' ribs: they may stay but must feel
more graceful and make no chaos. E48 draws a set of ripples winding,
forked and broken off, which is what makes crests a hand's width apart
sand; ribs metres apart drawn so were a tangle of creases over a whole
dune. `GroundLayerRipplesOf`, `GroundLayerRippleField` and
`GroundLayerRipplePhase` take a `calm`, 0 to 1: at 1 no wobble and
under half the bend (2.2 for 5), no forked field, no crest that breaks
off, so the crests are long even lines that sweep one way and then the
other. The small set is drawn at 0, as it was, and the large at 1. And
the large set's strength is times how far the small set is too fine to
draw at the point (its tone's share): one pattern lies at a place, the
ripples near and the ribs past them, where both at once were whorls
over bands and a rib's lee a dark band on ground a player stands on.
Shaders only; module ABI 161 still, and no number of the layer's says
how calm (the large set is, the small is not). Verified in the
worktree's editor on Sands' dunes at four hours: ripples alone to some
fifteen metres from a standing eye, even unbroken lines past them; a
frame costs under a millisecond more than with no large set, one field
worked out for it and not two. Not exercised: the Mac.

**E76, a ripple's lee keeps half its ground's sun (2026-11-28).** The
user, of Sands' ripples in the afternoon and at dusk: their shadows too
hard and black. E34 adds the ripples' and grains' slopes to the ground's
own share of the sun whole, so a face turned from the sun lost all of
it: under a sun at twenty degrees every lee was a hard dark line and a
field of ripples a black hatching. The layer's share of the sun is no
less than half its shape's own (`layerShare`, before the lip's own
hold, E57): a ripple is a few millimetres high and stands in the light
the sand round it throws back, not in a wall's shade. In the object
shader, a constant; no number of the layer's. Shaders only; module ABI
161 still. Verified in the worktree's editor on Sands' two frames with
its `rippleRelief` at 0.5: the darkest fiftieth of the near ripples at
luma 91 for 78 at 16:30 and 77 for 71 at 17:30, the medians within
three levels. Not exercised: the Mac.

**E77, a ripple's shade in the layer's shade colour's hue
(2026-11-28).** The user, of Sands' ripples: their shadows in yellow or
red tones, not black. A ripple's lee and trough in the sun were the
layer's colour under less light and the sky's fill, a dull brown beside
the layer's own shade colour (E69) on a dune. In E69's block, where the
layer is not in that shade already, the lit colour is taken to the
shade colour's hue at the luminance it has, as far as a ripple's face
turns from the sun (of the half of its ground's sun it may lose, E76)
or lies down a trough (of half the fill light), times the shade's
amount, so it goes with the day as E69 does. Read off the ripples'
slope and trough alone (`groundRippleSlope`, `groundRippleSunk`): off
every slope of the layer's, its grain's too, the whole layer went
toward the shade's colour. Shaders only; module ABI 161 still; the
object shader's literal split once more for MSVC's 16 KB. Verified in
the worktree's editor on Sands: the darkest tenth of the near ripples
(145, 82, 51) for (138, 86, 54) at 16:30 and (191, 112, 66) for
(182, 118, 68) at 10:30, the crop's whole colour within eight levels a
channel, the night to the digit as it was. Not exercised: the Mac.

Revised the same day, at the user's "çok sevmedim, uzakta pembeye
çalıyor": the hue is read off the small set alone (`smallSunk`, an out
of `GroundLayerRipples`, and the ripples' slope less the large set's),
since the large set lies over whole far faces and took them toward the
shade's red under a far tint; and it is the hue three quarters of the
way from the layer's colour to its shade colour, in RGB, where the
layer's colour is the brighter of the two, so half way is hardly a
change and the shade's own a strong red. Looked at on the way and
left: half way (the brown again) and the layer's own hue an eighth
lighter (a mustard so dark). Far faces to the digit as with no hue; the
near ripples' darkest tenth (139, 86, 51) at 16:30 for (138, 86, 54)
with none.

**E78, the ink draws no crease on ground that lies (2026-11-28).** The
user, of a dune's ridge in Sands: what is this jaggedness? E66c's
crease is read off the frame's depth alone, and a heightfield's faces
meet at a brink in the steps of its lattice, a metre or so each: the
line drew every step and its riser, a jagged stair along the ridge,
over a shade's edge that is smooth (it is read off the normals). The
composite pass has the inverse view-projection already, so where a
crease would be drawn it reads where the pixel and its four neighbours
stand in the world (`InkPlace`), and how level the least level of the
four faces between them is (`InkLies`): within 37 degrees of level no
crease is drawn, fading in to 42, read at the line's reach and at four
times it, so a riser a few pixels wide is looked past. Sand rests at 32
to 35 degrees, so a dune's faces and brink are ground that lies; a
wall, a crate's side and a cut's side in the sand are not. A silhouette
is untouched. No number: a roof pitched under 37 degrees would lose its
ridge's crease too, and Sands has none. Shaders only; module ABI 161
still. Verified in the worktree's editor on Sands at 10:30 and 16:30:
the stair gone from a dune's brink, the Field Office's and the garage's
lines as they were; a faint dotted line a pixel wide is left in places.
Not exercised: the Mac.

Tried at the user's word to solve it at the root, and left: a level's
points reading the samples spread to its own quads (nine reads half a
quad apart, weighed 1, 2, 1, the next level's by the morph, so two
levels met at one height; `HeightfieldLevelValue` in
`HeightfieldLevelVertex`). The thought was that a level's forty quads
to a node of thirty-two samples beat with the samples along a brink.
Built with the ink's ground rule off: the stair as it was. With Sands'
`inkCrease` at 0 the brink is clean, so what the crease test read was
the triangles' own edges along a ridge that runs away from the camera,
some 17 pixels a quad there. The rule above is the fix for the ink. That
the light never shows the lattice was wrong: E79.

**E79, a heightfield lit from its samples a whole sample either way,
and a wireframe view (2026-11-28).** The user, of the same ridge with
the ink off: the steps are still there, the edge does not go down as a
clean line; and proposed drawing a mesh's topology to check it. The
steps were the light's. A heightfield with no detail is lit a pixel at
a time from its samples (`HeightfieldNormal`); the ground between them
is bilinear, so its slope jumps at every line of their lattice, and
read half a sample either way (E40, so that a brink was lit as a line)
the normal jumped with it. A ground layer's shade has ended in an edge
since E70, read off that normal, so the edge went down a ridge that
lies across the lattice in steps a sample long. Found by turning
`set_raster_debug`'s switches one at a time with the ink off: the
sun's shadows, Sands' ripples, its wind ribs and its dunes rounded in
its Core each left the steps, and the normals read a whole sample
either way took them away.
- The picture's normals are a whole sample either way: the slope is
  one that does not jump, a turn is spread over two samples, and it is
  the shade's edge that draws a brink's line. The switch is
  `heightfieldWholeNormals` now, on in the picture; off is E40's half
  sample (`heightfieldSharpNormals` before, on for the half).
- `set_raster_debug`'s `wireframe` draws all that is opaque as its
  triangles' edges, lit as it is, over the sky (`glPolygonMode` round
  the opaque pass; off in the picture): what a surface is drawn in, a
  heightfield's levels among it. At Sands' ridge it shows quads some
  40 pixels across, the ridge along rows of them.
No ABI change (`RasterDebug.h` is the runtime's own). Verified in the
worktree's editor on Sands at 10:30 and 16:30, the ridge enlarged
twofold with the ink off: the shade's edge one line, a slight wave left
in it; 0.6 to 2.7 % of a frame's pixels change by over eight levels,
at brinks, each frame's mean colour within a level. Not exercised: the
Mac; a heightfield with no ground layer, whose brink is lit softer
than E40 had it.

**E80, a heightfield lit off a cubic spline through its samples, and
the ink's crease kept off the ground (2026-11-28).** The user, of E79:
still stepped; a more professional answer. The edge was measured before
anything was built: Sands' dunes written to a file by a scratch tool on
its Core's terrain, lit in plan as E69 and E70 light them, and the
shade's edge's stray from its own mean over three metres taken, by each
way of reading the slope. Half a sample either way (E40): 15 cm at the
most, in steps where a brink goes from one row of samples to the next.
A whole sample (E79): 11 cm. A cubic B-spline whose knots are the
samples' means in twos: 6 cm, the brink's own bends, and no step. The
dunes rounded first, any way read: no better.
- `HeightfieldNormal` is that spline's slope, exact: sixteen reads,
  each between four samples (the sampler's filter is the mean), the
  knots two samples apart, weighed by the spline's weights and their
  slopes. `set_raster_debug`'s `heightfieldSmoothNormals`, on in the
  picture, takes E79's `heightfieldWholeNormals`' place; off is E40's
  half sample. A turn is spread over three metres or so.
- The ink (E66c, E78) draws no crease on the ground itself: the post
  pass is handed the first heightfield's samples (`PostFrame`'s
  `ground...`), and a pixel that stands at their height, within 12 cm
  or six thousandths of its distance, is ground (`InkIsGround`). E78's
  read of the lie from the depth alone was thrown where a brink hides
  a little of the face behind it, and left a dotted line along it;
  that read stays, for ground the samples do not hold (a cut's floor
  between samples, a detail finer than they are).
No ABI change (the renderer's own headers). Verified in the worktree's
editor on Sands at 10:30, 16:30 and 22:00, a ridge enlarged twofold:
the shade's edge one line with no step, with the ink off and on, no
dotted line on it; the Field Office's and the garage's lines as they
were; the GPU's median for a frame 32.4 ms with the spline for 33.3
with the half sample. Not done: a crease at the foot of what stands is
half as wide, its ground side gone, which did not show at Sands'
buildings. Not exercised: the Mac; a scene with more than one
heightfield, whose first alone the ink knows.

**E11 — Windows release.**
- Re-verify the Windows build since build 266. Done 2026-11-04 at build
  1016 (windows-recheck.md): the MSVC Debug editor, Sands built in it,
  played, saved and exported, and its Core tests under `/W4 /WX`.
- Release packaging: the optimised runtime, the redistributable C runtime,
  and code signing (`windows-port.md:673-677, 1728-1740`). The first two
  landed on 2026-11-05 (BUILD.md, "What an export ships":
  `export_project {"development": false}` makes a shipping export of
  the Release player with Microsoft's C++ runtime beside it). Signing is
  not done: it wants a certificate, which is the publisher's to buy, and
  a game handed out through Steam is not asked for one.
- **Crash reports (built 2026-12-01, branch
  `claude/game-review-completion-7c84d5`; Sands' G62 h).**
  `Infrastructure/CrashReports`: a player takes the process's last-chance
  handlers once its log is open (`CrashReports::Install`, from
  `PlayerMain`). An exception nothing handled, an abort (an uncaught C++
  exception ends in one), a pure call and the C runtime's invalid
  parameter each leave `crashes/crash-<UTC date>-<time>-<pid>.dmp`, a
  minidump of every thread's stack with no heap, and a `.txt` of the
  same name in the game's data folder: the game and its version, the
  exception's name, code and address, the module it was in and how far
  into it, the address read or written, and where the log is. The
  newest ten are kept. Nothing is sent anywhere. The handler allocates
  nothing and takes no lock.
- **The debug information of what is shipped.** A Windows Release build
  is compiled `/Z7` and linked `/DEBUG /OPT:REF /OPT:ICF`, so the
  shipping and the development runtime and the player each have a
  `.pdb`; the editor carries the runtimes' in `windows-x64/symbols/` and
  beside the development DLL. An export of the carried player lays the
  player's, its runtime's and the module's in `<export>-symbols/` beside
  itself, and none inside it. `ghost-engine-source/crash-address.py
  <image> <symbols folder> <offset>` turns a report's module and offset
  into a function and a line with Windows' DbgHelp.
- `GHOST_CRASH_TEST=<frames>` makes a player fault on purpose after so
  many frames, for checking the above.
- **Not done:** the same for the editor; macOS (its own crash reporter
  writes a report of a crashed application, not looked at here); a
  game telling its player that the last run left a report; sending a
  report anywhere; an installer.

**E11a — Windows exports from a Mac (landed, run on Windows).**
Pulled forward at "engine'a windows'a oyun export özelliği de ekle", with
the user's answers: cross-built on the Mac (not a CI runner, not a Windows
PC), x64 only, and tried by the user on a Windows PC.
- **The toolchain:** Homebrew's llvm (clang-cl, llvm-lib, llvm-rc, llvm-mt)
  and lld (lld-link), and Microsoft's C runtime and Windows SDK laid out by
  xwin, fetched once per machine by `windows-sdk.sh --accept-license` (the
  user accepting Microsoft's terms) into
  `~/Library/Application Support/Ghost Engine/toolchains/windows-sdk`, with
  the C++ runtime's redistributable DLLs of the same version (14.44) taken
  from the same Visual Studio manifest, checked by its SHA-256.
- **The Windows half:** `windows-cross-toolchain.cmake` configures this
  source tree for x86_64-pc-windows-msvc. The Mac editor's build, where the
  tools are (`GHOST_WINDOWS_PLAYER` AUTO), builds its `GhostPlayer` target in
  Release as an ExternalProject and carries the player folder, the
  redistributable DLLs and the runtime's import library in
  `Contents/Resources/windows-x64/` (`Constants::WindowsPlayerDir`,
  `WindowsSdkLibDir`). The engine's Windows code, last built at build 266,
  compiled as it was; the root CMakeLists gives clang-cl the flags it gave
  cl.exe.
- **The module:** `ProjectBuilder::Target::WindowsX64` compiles a
  project's `src/` with clang-cl as cl.exe is called (`/MD`, an
  iterator-debug level of 0, `-fms-compatibility-version=19.44`, the SDK as
  `/imsvc`), reads its headers from clang's make rule as on the Mac, and
  links with lld-link against the carried import library, into the module
  cache under a hash of its own (`DeveloperTools::FindWindowsCross`).
- **The export:** `export_project {"platform": "windows"}` writes
  `<project>/export/<title>/` (`<title>-Windows/` until 2026-11-01), laid out as a Windows export is, the
  player renamed `<title>.exe` (Windows exports made on Windows are renamed
  too now), and zips it beside it with ditto. The Mac export is unchanged.
- **Verified** on the dev Mac, build 891: Sands' 32 files compiled for
  Windows in 5.9 s and linked in 0.1 s; the export is 14.9 MB, its zip
  5.6 MB. Read with llvm-readobj: `Sands.exe`, the runtime and `sands.dll`
  are x64, the exe a GUI one with its icon, version and manifest; every name
  the three import from the runtime and the C++ runtime's DLLs (58, 93, 78,
  26, ...) is one those export; everything else they import is Windows' own
  (KERNEL32, USER32, GDI32, SHELL32, ADVAPI32, ole32, dwmapi and the
  universal C runtime's api-ms-win-crt sets). `GhostModuleAbiVersion`
  returns 93 and the module's toolchain stamp matches the runtime's
  (`msvc-stl143-MD-idl0-x64`). The Mac export still signs and verifies.
  - **Run on Windows** by the user, on their own PC, from
    `Sands-Windows.zip` (build 891): "It works". No numbers came back from
    it: what of E10's window modes, E7's saves and E8's audio a run there
    touched is not known.
  - **Not exercised:** Windows on ARM. A Windows editor's own export ran
    2026-11-04 (windows-recheck.md step 7): `Desert Sweepers - Dev\` with
    the `.exe`, the runtime DLL, `PlugIns\sands.dll` and the project, run
    held, stepped and quit with 0.

**E1b — Gamepad (built 2026-12-01, branch
`claude/game-review-completion-7c84d5`; Sands' G62 d).**
- **`Input`** gains a gamepad beside the keys and the mouse:
  `GamepadButton` and `GamepadAxis` in the order of GLFW's standard
  mapping (an Xbox pad's names), `GamepadState` (connected, fifteen
  buttons, six axes: a stick from -1 to 1 with right and down positive
  and no dead zone taken off, a trigger from 0 to 1), published once a
  frame by the host as the mouse is (`PublishGamepadState`, the
  buttons' edges computed there) and read behind the same gate as the
  keys (`IsGamepadConnected`, `IsGamepadButtonDown`,
  `WasGamepadButtonPressed`, `WasGamepadButtonReleased`,
  `GamepadAxisValue`). Module ABI 174.
- **The device** (`IGLBridge::ReadGamepad`, `GLBridge`): the first
  joystick GLFW has a standard mapping for. The editor reads it while
  its window is in front and no popup is up, a player while its window
  is in front.
- **An agent's** (`AgentServer`): `/input {"type":"gamepad","buttons":
  {"a":true},"axes":{"leftX":0.5},"release":false}` holds buttons and
  axes as given until given again; a second change in one frame waits
  for the next, so a press and its release sent back to back are a
  frame each. `AgentServer::PublishGamepad` lays what the agent holds
  over the device while the lock is held and lets it go with the lock.
  `get_state`'s `game.gamepad` has what the last frame published
  (connected, the buttons down, the axes off their rest); the MCP
  server's `gamepad` tool sends it, with `holdFrames` for a press.
- **Not done:** more than one pad (the first is the game's); a pad's
  own names and glyphs (PlayStation's, Nintendo's); rumble; a pad in
  the editor's own interface. **Not exercised:** a pad in a hand, the
  Mac, a Steam Deck.

**E81 — A road on the ground under a layer (2026-11-28, branch
`claude/desert-highway-design-bb3138`; Sands' G56, D227).** The user
asked what a highway on the desert's floor would be like, saw concept
pictures, asked for it in the game and kept it ("Kalsın, planla"). The
floor under Sands' sand is one material, the Desert's own, and the
layer is laid over it in the object shader. A road is drawn there, in
the material's place and under the layer, so the layer lies on it as
it lies on the ground: its edge, lip, bank and shade are untouched.
In stages, one a run:

- **a The band (built 2026-11-28).** `GroundLayerSpec` gains a road,
  none at its default (`roadHalfWidthMetres` 0): a straight band
  through `roadPoint` along `roadDegrees` without end, `roadColor` its
  asphalt and `roadRoughness` its roughness, the ground's normal map
  not read on it. Its paint, `roadPaintColor`, is a solid line
  `roadLineMetres` wide `roadEdgeInsetMetres` in from each edge and a
  dash `roadDashMetres` long every `roadDashPeriodMetres` down the
  middle. `roadWear` (0 to 1) rubs the paint thin in patches, pales
  the asphalt in others and leaves a little of the layer's colour on
  it as dust; 6 mm stones show near. A line under a pixel wide is
  drawn by the share of the pixel it covers, the dashes as their mean
  where one is a pixel or two long, the wear's patches as their mean
  under a pixel. It is drawn on the faces that look up, where the
  layer is not whole. `GroundLayer::SetSpec` refuses numbers out of
  range. The shader's part is `kFragmentShaderGroundRoad` and
  `GroundRoadAt` (`SceneRenderer.cpp`). Module ABI 159.
  - **Built 2026-11-28** in the worktree's editor (build 1228), three
    times, the last two to add the stones and the dust and to make the
    dust fainter: at a fifth of its share the layer's colour reads as
    dust; at the whole share it read as orange clouds.
  - **Verified** in Sands' test ground at 11:00, game view 1179x663
    (Sands' `tools/art/concepts/images/desert-highway/drafts/game-*.png`,
    git-ignored): the road lies under the lanes of sand and shows
    where a lane is swept, the layer's bank standing on it; its lines
    and dashes hold at 60 m along it; `game_sand` answers its numbers.
    With the road on and off, three times each over 4 s from one
    place, the GPU's median frame was 11.58, 11.75 and 11.62 ms on and
    11.91, 11.56 and 11.41 ms off: no difference above the noise, in a
    debug editor with other editors running.
  - **Not done:** only the object program draws it. Whether the
    program after it in `SceneRenderer.cpp` (its `albedo` at
    `SampleLaidOn`) and the path tracer need it was not looked at. Not
    shot at the user's screen size, under a low sun, by night or wet.
- **b The look (built 2026-11-28).** Seen at 2318x1304 the first
  road's asphalt was one flat tone with soft brown clouds of dust on
  it. So:
  - **Cracks:** `roadCracks` (0 to 1, 0.4 at its default) is how much
    of its length is cracked. The cracks are the borders of cells
    about 3.2 m across, each with a point of its own
    (`GroundRoadBorder`: the second nearest point's distance less the
    nearest's), bent by two noises so they wind, 1.2 to 3.6 cm wide,
    over the stretches a slow noise picks. Each holds a line of the
    layer's colour. Not drawn where one is under a pixel.
  - **Dust:** the layer's colour left in long thin streaks down the
    layer's wind (`rippleWind`) and along the road's two edges, in the
    clouds' place.
  - **Wheel paths:** the asphalt a little paler 0.9 m to either side
    of each lane's middle.
  - **Paint:** chipped away in flakes by three sizes of noise, more
    where the wheels ran, in the soft patches' place.

  All of it is `roadWear`'s but the cracks. Module ABI 160.
  - **Built and verified 2026-11-28** in the worktree's editor (build
    1228) in a new game of Sands, 120 m of the road swept, game view
    2318x1304 (Sands' `drafts/game-6-look-close.png` to
    `game-10-look-drizzle.png`, git-ignored): the cracks, the streaks
    and the chipped lines show by day from 2 m; the lines and dashes
    hold at 11:00, at 16:00 with the sun 11 degrees up, at 22:00 and
    under an overcast sky; `SetSpec` takes `roadCracks`. From the
    close view, the road over most of the frame, the GPU's median
    frame over 4 s was 16.90, 16.67 and 16.31 ms with the road and
    17.01, 16.34 and 15.99 ms without: no difference above the noise,
    in a debug editor.
  - **Not done:** the road is not wet when the layer is (E45): in a
    drizzle it draws as dry. The user has not tuned or approved the
    look yet.
- **c The relief (built 2026-11-28).** Shown the look, the user said
  "kabartmalı olmalı, image gibi değil": the road was a colour on a
  level face, so it read as a picture laid on the ground. It is a
  surface now. `GroundRoadAt` answers its surface's slope with its
  colour, each part's worked out with the part and not by differences,
  and the slope goes into the normal, so the sun lights and shades it:
  - the asphalt's stones a centimetre across, its grit of 3 cm, low
    lumps and an unevenness half a metre long (gradient noise, each
    gone where it is under a pixel); the stones and the grit carry it,
    since lumps of 8 cm alone read as hammered metal;
  - a crack is a groove 12 mm deep, its walls darker toward their
    foot, the line of the layer on its floor (`GroundRoadBorder`
    answers the way out of the groove);
  - the paint stands 6 mm off the asphalt with bevels 2 cm wide at a
    line's sides and a dash's ends, a flake's rim where it is chipped,
    and is smoother than the asphalt (roughness 0.6);
  - the road's own edge stands 4 cm off the ground, a bevel 10 cm
    wide, and the ground beside it is in its shade for 14 cm.

  `roadRelief` (0 to 4, 1 as built) is how many times the slopes
  count; 0 draws the flat picture. Module ABI 161.
  - **Built and verified 2026-11-28** in the worktree's editor (build
    1228) in a new game of Sands, 120 m of the road swept, game view
    2318x1304 (Sands' `drafts/game-12-relief-compare.jpg`, native
    crops of the flat road and the relief side by side, and
    `game-13-relief-low-sun.png`): at 11:00 the asphalt reads rough,
    the cracks as grooves with a dark wall, the side line raised with
    chipped rims, and the road's edge away from the sun dark with the
    ground beside it shaded; at 15:00, the sun 21 degrees up, more so.
    With the game held, from the close view where the road fills most
    of the frame, the GPU's median frame over 3 s, five times each:
    13.10 ms with the relief, 13.07 ms flat (`roadRelief` 0) and
    11.90 ms with no road. So the road costs about 1.2 ms there in a
    debug editor, and the relief nothing over the flat road, whose
    slopes are worked out all the same. Stage b's "no difference"
    was measured while the sand slid, inside its noise.
  - **Not done:** the relief is in the normal alone: nothing of it
    casts a shadow, and the layer's edge does not follow it. Not wet
    when the layer is.
- **d Every way it is drawn, its cost and its words.** The other
  program and the path tracer looked at and either given the road or
  written down as not needing it; the road wet when the layer is; the
  GPU's cost in a development export at 2560x1440, and whether its
  1.2 ms wants a cheaper far road; `SCENE-OBJECTS.md` and the header
  say what was built.

- **e A heightfield's rise (built 2026-11-28; Sands' G56 d2).** The
  user asked for the road to stand 12 cm off the floor, physical.
  The game's Core raises its floor there, its field still holding the
  sand over that floor. So a heightfield has a rise
  (`HeightfieldSpec`'s `rise...`, `Heightfield::SetRise`): a straight
  band its ground stands higher along, sloping down to its samples'
  own height over an edge within each side. Every pass that draws the
  ground lifts its points by it (`HeightfieldRise` in
  `HeightfieldGlsl`: the object program and the sun's shadow map),
  the object program tells its pixels by how much
  (`vHeightfieldRise`), and the eight places a pixel reads the
  ground's own height take it off again, so a ground layer's level
  (E52), its lip (E57) and the fine bank (E58) work on the rise as on
  the rest. `HeightAt` answers the lifted ground, `UnraisedHeightAt`
  the samples'. Module ABI 162. Not as first laid out: the bare
  ground in the band is still drawn.
  - **Verified 2026-11-28** in the worktree's editor (build 1228) in
    a new game of Sands at 2318x1304: the road stands off the floor
    with the layer lying on it, its kerb lit and shaded, and Sands'
    `game_ground` answers the drawn ground 0.12 m on the swept road
    and 0.0 m beside it, as its Core has it.
  - **Not done:** the rise's slope is drawn between the ground's own
    points, so on a line that slants across them it is a sawtooth.
    The ground's normals do not turn with the slope (a road's own do,
    E81 c). Its cost was not measured.

- **f A mesh drawn as the road (built 2026-11-28; Sands' G56 d3).**
  The user asked for the road as an object of its own. A MeshRenderer
  has `groundRoad` (a game's code sets it; a scene's file does not
  hold it): its faces that look up are drawn as the road a ground
  layer has under it, colour, slope and roughness by where each point
  is in the world, and its sides as the road's asphalt, darker. A
  slab laid where the road runs is then one surface with the ground's
  own road beside the layer. And a rise is narrower by the spacing of
  the points it is asked for (`HeightfieldRise`'s `inset`), so the
  ground drawn between a lifted point and the next one out never
  stands past the rise's own edge, however coarse the level: it stood
  out of the slab's side as teeth. Module ABI 163.
  - **Verified 2026-11-28** in the worktree's editor (build 1228) in
    a new game of Sands at 2318x1304: the slab's side is straight and
    upright to the end of the cleared stretch, nothing of the ground
    stands out of it, and its top is the road, lines, cracks and
    relief.
  - **Not done:** the road's numbers reach a mesh only because the
    program keeps them from the layer's own draw; a frame that drew
    the mesh with no layer drawn before it was not tried. The path
    tracer and the other program draw the mesh by its own material.
    Its cost was not measured.

- **g The road under a low sun (built 2026-11-28; Sands' G56 d5).**
  The user's pictures showed the asphalt a near-black navy in the
  evening. `GroundLayerSpec::roadSkyTint` (0.3; 1, as any surface) is
  the share of the fill's colour, and of the shade's hue, the road
  keeps: a grey level face lit by the sky's fill alone is the sky's
  blue. And a mesh drawn as the road is not lit in the cel material's
  bands: a low sun's share on a level face is under the first band's
  edge, which left the slab no sun and no relief. Module ABI 164.
  - **Verified 2026-11-28** in the worktree's editor (build 1228) in
    a new game of Sands at 2902x1632: at 16:12 (the sun at 9 degrees)
    the asphalt is a warm grey with its relief lit where it was navy
    and flat; at 10:00 it is as before.
  - **Not done:** the night, where it is near black as before; the
    other programs.

- **h A rise under what the ground holds (built 2026-11-28; Sands'
  G56 h).** The user saw the buried road's edges as a line across
  unswept sand, and asked for no rise in the sand's top. The game
  now makes its sand thinner over the road by the road's height, so
  its samples hold a trough the shape of the rise; the rise is added
  back between the same samples the height is read between
  (`HeightfieldRiseUnder`, `HeightfieldRiseBetween`: the detail's
  where the point's chunk keeps them, the samples' where it keeps
  none), for the points of the picture and of the sun's shadow map,
  and its own slope is added to the samples' where the ground is lit
  (`HeightfieldRiseSlope`), so the two cancel to the top the game
  means. A point of the lattice that holds nothing counts for no
  rise, and bare ground is lifted as before, by the rise made
  narrower by the points' spacing. And g's fill is the road's alone:
  it had taken the sky's colour off a layer's sand over the road
  too, which showed as a band in the evening. No module ABI change.
  - **Verified 2026-11-28** in the worktree's editor (build 1228) in
    a new game of Sands at 2902x1632: over the road under unswept
    sand there is no ridge, no line of shade and no band, at 10:00
    and at 16:12; `game_ground` answers the Core's height and the
    drawn alike on it.
  - **Not done:** the fine window's samples are lifted by the
    detail's lattice; `Heightfield::HeightAt` adds the rise as it
    stands, not between samples, so it is a few centimetres off
    within a sample of an edge; its cost was not measured.

A bend, a junction and a second road are out of scope: the game asks
for one straight road.

**E82 — The ground's changes by the rectangle, and a mesh of its own for the
shadow passes (2026-12-01, branch `claude/strange-jang-0bb58f`; Sands' G62
e).** Sands' late game has crews of robots that cut the sand, and the sand
slides into their cuts, so the ground's heights change in a dozen chunks
near the camera every tick. A frame with sixteen Dune eaters in sight was
41.8 ms against 16.7 with none (Sands' plan, G62 e), and its "sun shadows"
pass 11.9 ms on the GPU's clock against 3.5. Two things were asked for:
what that frame pays in the engine found and reduced, and a lighter mesh
for the shadow passes of a dense one.

- **a What a changed ground costs, found (2026-12-01).** A pass's GPU
  time is the difference of two `GL_TIMESTAMP`s, so it counts whatever
  the CPU does between them, and `DrawShadowMap` places the objects, the
  particles and the heightfields before it draws a cascade: the 11.9 ms
  was the CPU's. `RasterWorkTotals` (`RasterDebug.h`, `get_state`'s
  `game.render.work`) sums each step's microseconds over every frame,
  so two reads price a stretch of frames. With sixteen Dune eaters, a
  frame's mean: a heightfield's changed detail baked into its texels
  4.75 ms (136,000 texels, 35 ns each in a Debug build's own loop),
  its heights measured again 2.23 ms (`std::minmax_element` over each
  changed chunk's 102,400 samples, and every node of every level made
  again whatever changed), a ground layer's changed texels 2.06 ms
  (straightened for its round edge, 254,000 a frame), the layer's
  coverage measured as the game wrote 0.27 ms. The sending itself
  (`glTexSubImage3D`) was 0.07 ms: no texture in use stalls.
- **b Mended, the picture bit for bit the same (2026-12-01).**
  - The detail's bake is `HeightfieldDetailTexels::Bake`
    (`HeightfieldDetailTexels.cpp`, optimised in every build as
    `HeightfieldFine.cpp` is): a sample inside its chunk reads its four
    neighbours as whole numbers and rounds half their difference as
    `lround` does, one on the chunk's edge goes the old way. 3 ns a
    texel.
  - A chunk's heights are kept a block of 32 samples at a time
    (`CachedHeightfield::detailBlockBounds`, `MeasureHeightfieldDetail`):
    a change reads the blocks its rectangles touch, and the chunk's
    least and most are the blocks'.
  - `MeasureHeightfieldLevels` makes again only the nodes over the level
    0 nodes measured since its last call (`measuredNodes`,
    `MeasureHeightfieldLevelsOver`).
  - `GroundLayerStraight::Straighten` copies a row as it is where it and
    the rows beside it hold no bare texel, or no whole one, and tells a
    texel with none of the other kind beside it without a call: 1.3 ns
    a texel where it was 7.6.
  - `GroundLayer::MeasureCoverage` finds a cell's texels once a cell.
- **c A shadow mesh (2026-12-01).** `MeshRendererSpec::shadowMesh`
  (`"shadowMesh"` in a scene's file, the Inspector's row,
  `MeshRendererComponent::shadowMeshName`): a mesh file, or the cube or
  the sphere, that the sun's cascades and the lamps' shadow maps draw
  in place of the object's own mesh, alone or in a batch of copies, a
  mesh ParticleSystem's too. It stands in for the nearest level only (a
  level by distance casts itself), is cast whole and opaque, and until
  it is read, or where the project has no such file, the mesh casts its
  own; a posed object casts its skin. `set_raster_debug`'s
  `shadowMeshes` off casts every object's own mesh, to price them and
  to compare a shadow at one held frame, and a lamp's tiles are drawn
  again when the mesh that casts changes. Module ABI 173.
- **d The lamps' maps heed `castsShadows` (2026-12-01, at the user's
  "Evet, düzelt").** A MeshRenderer's `castsShadows` was the sun's
  alone: `DrawLampShadows` cast every opaque object. An object that
  does not cast is now left out of a lamp's map, and so out of what
  says the lamp's tiles must be drawn again, drawn alone or in a batch
  of copies. A game marks a small thing it moves every frame not to
  cast, and the lamps round it keep their tiles. No ABI change.

**E83 — A ground layer's colour by its height over the ground round it
(2026-12-01, branch `claude/uzun-genis-paralel-cizgiler-a9c710`; Sands'
G64).** Sands' far sand was one orange once its wind ribs were gone (the
user: "uzak kum şuan yeterince iyi hissettirmiyor, biraz renk geçişi
veya leke tarzı şeyler yapmak güzel olur mu?"). The layer's floor
colour is by height over y = 0, and on Sands' desert the flats and a
dune's foot are the same height, so it darkened every flat with the
feet. Asked for: a dune's crest one colour and its foot another, the
flats their own.

- **The layer** (`GroundLayerSpec`): `reliefMetres`, `crestColor`,
  `crestAmount`, `crestMetres`, `footColor`, `footAmount`,
  `footMetres`, none at amounts of 0. On a heightfield, a point's
  samples' height against their mean on two rings, six points half of
  `reliefMetres` out and ten all of it (`GroundLayerReliefAt`): higher,
  the colour taken up to `crestAmount` of the way toward `crestColor`,
  all of it `crestMetres` higher; lower, toward `footColor`. Fixed to
  the ground, read off the samples alone (a hand's cut does not move
  it). The ground layer's program is in three literals now, the second
  near MSVC's 16 KB. Module ABI 175 (174 on its branch; E1b took 174
  first).
- **The module builder** (`ProjectBuilder.cpp`, `WithResponseFile`): a
  command line over 16,000 characters goes to cl as a response file,
  and cl takes no `/link` from one: it read every `/LIBPATH` after it
  as its own option, ignored it, and the linker found no
  `ghost-engine-runtime.lib`. A module built in an editor of an engine
  worktree, whose objects' paths are long, failed so. `/link` and what
  follows it now stay on the line after the file.
- **Verified** in this branch's editor (GE 1233) with Sands' branch
  `claude/far-sand-colour`: Sands' module, 78 files, built there where
  it failed to link before; at 200 m with a white crest and a dark red
  foot at full amount every crest is white and every foot's band dark,
  the flats between them their own colour; the ground pass 2.42 ms with
  it off and 2.47 on (`measure_render`, four seconds each, the game
  view 1920 by 1080); at 16:48 no artefact.

**E84 — The heat's mirage drawn anew (2026-12-02, branch
`mirage-polish`; Sands' G67).** The user, at E43's mirage: "şuanda
uzakta yerdeki sıvı gibi olan yansıma çok çirkin ve bozuk gibi duruyor,
daha polish, hoş, bir görsel oluşmalı, gerekiyorsa motor güncellemesi
de yapabiliriz." E43 turned each pixel's ray by the ground's slope read
two pixels up and down, against the critical angle (Sands' 2.5 degrees)
alone: the far floors' slope, half a metre over 50 m with ripples on
it, and the depth's steps put that reading on either side of the angle
from pixel to pixel, so a pool came out as hard white flecks and
strips with dark stepped edges, sharp where it met the sand, and its
edge flickered with a noise in screen pixels.

- **The pool** follows how far the ray dips under the view's level,
  against the critical angle (in its patches over the world, its edge
  wavering slowly in world metres, no longer in screen pixels): all of
  it from 0.35 of that angle in, so the mirage lies along the horizon
  in whole pools that grow toward it, and less the lower the view looks
  (0.65 at the angle). The ground's own slope only shuts it where a far
  dune's face turns to the view, softly from 1.5 times the angle to 3.5,
  read three pixels apart (at 1080 rows), the middle of three columns
  side by side, over three rows weighed 1, 2, 1 (`FlatAt`), the side
  across an edge left out by how far its depth steps.
- **What it shows** is the picture mirrored about the view's level by
  the dip, in five taps up the picture weighed 1 to 3, each only where
  what it shows is farther than the ground; wavering in bands 26 pixels
  across and 3.5 high that climb, 1.5 and 3 pixels at most; a little
  paler (0.15 toward its own grey) and thinned in faint bands across.
- **`set_raster_debug`**: `mirageAlone` draws red the share, green how
  flat the ground reads, blue how much of the mirrored taps is farther.
  A `mirageE43` switch drew E43's shader in its place while the two were
  compared, and was taken out at the user's word to merge ("Birleştir").
  No ABI change (the shader alone; `RasterDebug.h` is not the SDK's).
- **Verified** in this branch's editor (GE 1234) with Sands' branch
  `mirage-polish` at 13:00, the game view 1920 by 1080, the same frame
  with the mirage off, E43's and E84's: from (-650, -250) looking south
  E43 laid white broken strips over the middle distance's floors left
  of the view, E84 one soft pale pool there, the far ridge's foot in
  it; from the start of the world looking south neither draws any. The
  pass 0.09 ms (its median over 60 frames, both shaders, a GPU
  another six editors held at 97 to 100 per cent); between two frames
  three ticks apart, 2,794 pixels of the horizon's band changed by
  more than 30 with E84, 3,911 with E43.

**E86 — A heightfield's detail and fine window over a base a chunk
(2026-12-02, branch `claude/megadunes`; Sands' G78 c, module ABI 176).**
Sands' megadunes (G78: "çölde çok daha yüksek kumul tepeleri olmalı, çok
uzaklardan bile görünebilmeli", dunes 60 to 100 m tall in the field) stand
over what 16 bits of half millimetres hold, 32.7 m. A heightfield's
samples, detail and fine window were all one unit, `range / 65535`: a
range of 225 m would have drawn the ground at the feet in 3.4 mm steps,
which a fine cell of 2.5 cm lights in bands. So the samples keep their
`range` (coarse, far, under a pixel a step) and the detail and the fine
window have a unit of their own.

- **`HeightfieldSpec::detailUnitMetres`**, 0 for the samples' own unit
  (`Heightfield::DetailRangeOf`, `DetailRange`, `SampleToDetail`, which
  is exactly 1 where the two are one). A detail chunk's 16-bit samples
  count from a base of its own: `WriteDetail(chunk, rectangle, grid,
  baseUnits)` (the old form is a base of 0), `DetailBaseOf`. A write over
  another base counts the rest of the chunk from it too, each sample held
  where it stood as far as 16 bits over the new base hold it, and sends
  the whole chunk again. `DetailValue`, `HeightAt`, the detail's texels'
  rises across a chunk's edge (`HeightfieldDetailTexels::ValueAt` reads
  over the clay, `ValueNear` over the chunk's own base) and the
  renderer's bounds read over the base.
- **The fine window's heights are 32-bit** (`fineHeights`, a tile's
  lowest and highest; `WriteWideFine`, `ReadWideFine`, beside the 16-bit
  `WriteFine` and `ReadFine`, which keep their callers: a form of the
  same name would leave a call with no heights, `nullptr`, ambiguous, as
  Sands' gizmos make one). Its texture's heights count from one base for
  the whole window (`FineBaseUnits`), placed where the window is
  (`PlaceFineBase`, from `FocusFineOn`): the ground 10 m up and down from
  the samples' at the focus (`FineBaseReachMetres`), within the lowest
  and what the samples reach, must lie within 16 bits over it, or it is
  put 32,768 under that ground and every written square is baked again
  (`RepeatFineChanges`), in the frame it moved in. A heightfield whose
  ground all fits over 0 keeps 0. A base a square was not taken: the
  texture is read between texels across squares, by the sampler's filter
  and its levels.
- **On the GPU** the detail's chunk table is `GL_RG32UI` (the slot plus 1,
  the base's bits) where it was `GL_R16UI`; the detail is read as a value
  of the detail's units over 65535, its base added, and the samples' read
  into it (`u_heightfieldSampleScale`) where it meets them;
  `u_heightfieldDetailRange` turns it to metres, the rises with it; the
  fine window's heights stand on `u_heightfieldFineBase`
  (`FineUse::base`). The samples' own paths are as they were.
- **Verified.** The editor built (GE 1235 on this branch), and Sands'
  `claude/megadunes` built against its SDK unchanged. A check of the
  three CPU files outside the engine (`Heightfield.cpp`,
  `HeightfieldFine.cpp`, `HeightfieldDetailTexels.cpp`, with glm, MSVC
  /W4), built once on master's sources and once on these: driving nine
  detail chunks, the fine window's 256 squares and a cut 5 cm deep, the
  hash over the rises, the fine texels' shares and standing and 4,000
  `HeightAt` readings to 0.1 mm is the same (`8839cc5306437124`) on both,
  and the same again through `WriteWideFine`; ground 120 m up over
  samples of 225 m with the detail in half millimetres reads the same
  over every chunk's base and over each 3,000 units lower
  (`5ab48333c0a6d192`); a part of a chunk written over a base 500 lower
  moved no sample; the window's base was 220,182 with the ground at
  252,951 units, and 23 m up a slope of 0.3 it moved to 233,449 and its
  32 written squares baked again, all 131,072 texels their height over
  it. On the GPU, Sands' test ground in an editor of master's build and
  one of this branch's, the same run (10:30, a spoon's stroke of eight
  fine cells, paused, 1920 by 1080): outside the HUD's soft scrim, which
  differs between any two runs, 27 and 32 pixels of 2,073,600 differ, by
  3 at the most, where two runs on this branch differ in 7. Bases other
  than 0 and a unit of their own are drawn first by Sands' G78 d.

**E90 — The ground past a heightfield's sides, and the sea (2026-12-02,
branch `claude/megadunes`; Sands' G79, module ABI 177).** Sands' desert
is an island at the user's word ("haritanın bitimi okyanus olsun", the sea
just past the field on every side). A heightfield's mesh ended at its
samples' edge: its node boxes were held to the grid and every vertex
clamped onto it, so nothing was drawn past it, and what a megadune's top
showed past Sands' field was the sky's haze below the horizon (G78 f took
it for a level plain). In stages:

- **a The ground past the sides (built 2026-12-02).**
  `HeightfieldBeyond` (`Heightfield.h`), none by default, set by
  `Heightfield::SetBeyond` into `HeightfieldSpec::beyond`: past the
  sides a point stands where a face falling from the side's nearest
  point (level there, turning over `crestMetres` to fall `faceSlope` a
  metre) and a shore (`shoreMetres` at the side, up to eight bends each
  changing its slope over a half width, a parabola) meet, the higher,
  rounded over `footMetres`. `Heightfield::BeyondHeight` (CPU) and
  `HeightfieldBeyondHeight` (GLSL) are one formula with its slope;
  `HeightAt` answers it past the sides, `BeyondLowest` (found once) is
  its lowest. The renderer chooses nodes past the sides out to one
  top-level node's width on every side (`ChooseHeightfieldBeyondNodes`,
  the eight round the heightfield's own, CDLOD as the rest, no level
  finer than the samples'), their boxes from that lowest to the highest;
  `HeightfieldLevelVertex` keeps a point past the sides where it is and
  stands it on the fall from its side's height, so the picture and the
  cascades draw it alike; `HeightfieldNormal` lights it by the fall's
  own slope; the rise ends at the sides; a ground layer past the sides
  covers the ground at any height (a seabed under the floor's level is
  sand where its `beyond` is Full). The uniforms (`u_heightfieldBeyond`,
  `...Foot`, `...BendCount`, `...Bends[8]`) go out in `Locations::Use`
  with the rise's; the beyond's GLSL is a literal of its own (MSVC's
  16 KB).
  - **Verified.** The editor built (GE 1235 on this branch), Sands'
    `claude/megadunes` against it (G79 a). `game_ground` past the field
    reads the engine's `HeightAt` the Core's coast within a millimetre
    (6, 26, 56, 106, 276 and 976 m out from a side 22.03 m up, and 76 m
    out from a corner). Shot in wireframe and without haze from the
    field's edge: the face, the beach and the seabed are drawn out to
    the camera's far plane, seamless with the field's nodes; with the
    seabed under the floor's level first drawn bare (the layer's
    `sidesFrom`), now sand. From Sands' tallest megadune looking north
    over the coast, GPU 13.1 ms and 249,600 of the heightfield's
    triangles (224,800 at stage G78 f's comparable view, 13.6 ms).
  - **Left:** the drawn ground ends at the camera's far plane, about
    a kilometre past the edge from it; the sea (b) is to reach the
    horizon.
- **b The sea (built 2026-12-02, module ABI 178).** `EnvironmentSpec`'s `hasSea`,
  `seaLevel`, `seaDeepColor`, `seaShallowColor`, `seaClearMetres`,
  `seaFoamMetres`, `seaWaveMetres` and `seaPhase`, set by a game (not read
  from a scene's file). A pass of its own after the mirage
  (`SceneRenderer::DrawSea`, `kSeaShader` in `SceneRendererPost.cpp`),
  over the frame and its depth as the mirage reads them: a pixel whose ray
  meets the level before the ground the depth holds, or under the sky, is
  water, to the horizon with no mesh and no far plane. What the frame drew
  under it is seen through as much water as the ray goes through, toward
  the deep's colour; four trains of waves and a fine roughness tilt it,
  calmed where a wave is under a couple of pixels, where on the mean it is
  as rough and reflects the sky its slopes turn the ray up to; the
  reflection is read off the frame over a spread (seven taps, wider
  across), each tap held under 1.6 times the picture's top, going over to
  the top's colour before a tap reaches it, by Schlick's Fresnel times
  0.8; the sun's glitter while it is up; foam where the ground lies within
  the foam's depth, broken and moving; the haze as far as the water is,
  toward the sky by the horizon read wide across. Its colours are shares
  of that sky's light, so it darkens with the day. It writes its depth,
  so what is seen through after it is hidden behind it.
  - **Tried and dropped, by shots:** the reflection read at one point made
    the far sea a mirror of the pale horizon and, from high up, striped
    it in columns (each column read its own column of sky, and past the
    picture's top its top row); the horizon's colour read at one point
    put a low sun's disk into seven columns of light; a glitter six times
    the sky's light bloomed into a pillar at dusk.
  - **Verified.** In Sands (G79 b) at 7:30, 9:30, 17:00 and 21:00, from
    the field's edge and the tallest megadune's top: a blue sea to the
    horizon, turquoise over the shallows, foam along the beach, the
    megadunes' faces and the clouds reflected, pink at dusk, dark at
    night. The pass costs 0.08 ms on the GPU (median of 60 frames, 1920 by
    1080), the mirage beside it 0.13.
- **c The sea's numbers for a game, its glitter and its grain (built
  2026-12-02, module ABI 179).** `EnvironmentSpec`'s `seaGlitter` (2.5)
  and `seaReflection` (0.8) where they were the shader's own; far off,
  where the waves are under a pixel, the glitter lies as a path under
  the sun as wide as the waves turn the reflection (a fifteenth of a
  radian), broken into glints; the frame is read in eleven taps, each
  moved by a pixel's own share of a tap's spacing, and the sky by the
  horizon across the picture's whole width (with three tenths of it
  read about the pixel), so no upright bands stand in the far water.
  - **Verified.** In Sands (G79 c) from the tallest megadune at 7:30 and
    9:30, no bands; a glitter path under the sun at 8:00; `game_look`
    raising the glitter to 6 at 17:00.

**E85 — The painted sky's crossing kept clear, and no stars by day
(2026-12-02, branch `claude/horizon-image-quality-21981b`; Sands'
G70).** The user: "oyunun ufuktaki görüntüsü biraz kirli, çirkin
duruyor", then "çok daha iyi bi görüntü için motor güncellemesi
gerekiyorsa onu da yapabiliriz". E44's paint eased its three colours
into each other in linear light: Sands' cream horizon (#F4E6D2) and the
clear blue over it (#8CC8E4) are complementary, so the mix lost its
colour on the way (Oklab chroma 0.031 to 0.007 to 0.073) and the band
over the far dunes was a grey-green beige, the same under a low sun
(gold #FFCB86 into #86B6E4 drew a lavender sky at 16:48). Mixed in
Oklab alone the dip is the same; a hue path goes through green or pink.
And a scene's stars were drawn by day wherever the game does not scale
them by the night itself (the editor before Play).

- **The paint's mix** (`PaintMix`, the sky program): the two colours
  eased in Oklab, and the share of the straight path's chroma the mix
  loses given back as lightness, up to the lighter colour's, so where
  two hues cancel the crossing is a pale glow. Both of the paint's
  segments, horizon to middle and middle to zenith. Offline, gold into
  blue so mixed passes through cream and a pale blue-white
  (scratch `mix_proto.py`).
- **The stars** are hidden by the sky behind them as it is shown (its
  luminance times the exposure), fading from 0.06 to gone by 0.2
  (`kStarsGoneFrom`, `kStarsGoneBy`): a night's sky is under the first,
  a day's over the second. Sands' sun is the moon by night, so the
  sun's height could not be the test.
- No ABI change (the sky program alone).
- **Verified** in this branch's editor (GE 1235) with Sands' G70 (its
  horizon #C8E2EE), the game view 1920 by 1080, the camp from (-50, -2)
  facing north at 10:06, 13:00, 16:12, 16:48, 17:24, 18:12 and 22:00
  beside master's: the day's band over the dunes blue to the ridge; at
  16:48 the lavender sky a pale blue over the gold; the stars' bright
  pixels by night 727 where they were 723, at 18:12 864 for 853, at
  17:24 1,629 for 1,828 (the faintest gone in the dusk's still bright
  sky); in the editor before Play at 10:06, 0 where they were 348;
  `failedPrograms` empty.

### P7

- **E12 Steamworks:** an optional `SteamService` for the overlay,
  achievements, cloud saves, rich presence and lobbies. Its SDK goes in
  `THIRD_PARTY_NOTICES.txt`.
- **E13 Transport:** Steam Networking Sockets, plus a loopback for tests.
  Replication is the game's.
- **E14 Skeletal animation:** glTF skins and clips (D11). Brought forward
  from co-op by the game's D173 (2026-11-09: its characters are rigged and
  animated by Tripo, the Field Office's clerk first): its own plan,
  [skeletal-animation.md](skeletal-animation.md). Done on Windows and
  merged into master 2026-11-09 (`8c8ef6ed`, build 1087; module ABI 124,
  behaviour ABI 7): a rigged `.glb` plays its
  clips on an object with an Animator, crossfaded, skinned on the GPU in
  every raster pass, and a game reads a joint by handle
  (`SceneService::ReadJoint`) to put a prop in a hand.

**E87 — An export carries its models' images encoded (2026-12-02).**
Built on branch `claude/game-review-completion-7c84d5`, not merged. No
ABI change.

- **Why.** A player block compresses a mesh's images the first time
  each is shown and keeps what it made (E65d). Sands' first start
  wrote 372 files, 1.6 GB, after its title alone, while its player
  waited, and 2.2 GB once every model had been seen (Sands' G62 h). Its
  user, told what the choice was: "Küçült, sonra hazır gönder" (make
  them smaller, then ship them ready). The smaller images are Sands'
  own; shipping them ready is this.
- **What an export does.** After the project is copied, every image
  its `.glb` and `.gltf` files embed is encoded into
  `texture-cache` beside the bundled project
  (`Constants::BundledTextureCacheDir`), a file each under the same key
  the player would keep it under (`TextureCompression::KeyOf`: the
  image's bytes, its kind, the encoder's version). What the editor's
  own folder holds of them is taken as it is, and what is encoded is
  kept there too, so a second export encodes nothing. The work is
  `TextureBake::Bake` (`Editor/Contexts/Editor/Builder/TextureBake.cpp`),
  on every core but one, with the export's progress and Cancel. A
  manifest's `"exportEncodesTextures": false` leaves the images to the
  player.
- **What a player does.** It names that folder as it starts
  (`ModulePlayerGame.cpp`, `TextureCompression::SetShippedDirectory`),
  and the decoder reads it before the folder it keeps its own in
  (`TextureDecoder.cpp`); it never writes there. A key that is not
  there (an image this left out, an encoder since changed) is encoded
  by the player as before: a miss costs its time and nothing else.
- **One reading of a mesh's maps.** What a material makes of an image
  (a normal map, a metal-roughness map, an occlusion map, or colour)
  says how it is compressed, and so its key. That reading was in
  `AssetService` alone; it is `EmbeddedMapUses`
  (`Runtime/Infrastructure/EmbeddedMapUses.h`) now, used by the
  game's loading and by the export, so the two cannot disagree.
  `AssetService`'s reset now forgets the occlusion maps with the other
  two, which it had left.
- **Verified** (2026-12-02): the editor built with it; Sands exported
  from it ("Encoded 540 image(s) of 100 mesh file(s) into the export:
  134 as kept, 406 encoded now, 0 left to the player; 720 MB"), the
  export 1.1 GB; run from the editor for 45 s it reached its title and
  left with 0, and its data folder had no `texture-cache` of its own,
  where the export before this wrote 372 files there by its title.
- **Not done:** a shipping (non-development) export made with it; the
  time the encoding adds to an export, not measured; a project's loose
  images (a sprite, a UI picture), which are drawn as they are and
  never were compressed; a Mac's export.

**E88 — A ground layer's grain finer far away, not larger (2026-12-02).**
Built on branch `claude/kumun-tanecik-buyumesi-1b83a4`, not merged. No
ABI change.

- **Why.** Sands' user, at a shot of the sand seen across a few tens of
  metres: "kumun ilerdeki kısımlarında tanecikler büyüyerek
  bulanıklaşıyor, tam tersi olmalı daha küçük taneler gibi gözükmeli"
  (far off, the grains grow and blur; it should be the opposite, they
  should look like smaller grains).
- **What it was.** E54's grain and speckle (`GroundLayerGrainSlope`,
  `GroundLayerSpeckle`, E56's streaks) are laid on a lattice sized in
  pixels by `groundMetresPerPixel`, the larger of the position's
  `fwidth`s: the pixel's longer span on the ground. Ground seen across
  is stretched, so a tooth sized to the longer span was as many pixels
  wide across the view as the stretch, 3 to 4 pixels and soft (value
  noise) at a few tens of metres: blots that grew with distance. E72
  only faded it past a stretch of four.
- **What it is now.** The lattice is sized to the pixel's shorter
  span, the footprint's area over its longer side, so a tooth stays
  about a pixel across the view at any distance; along the longer span
  a pixel then covers several, which would average to less, so the
  grain is taken down by the square root of the stretch. E72's fade is
  kept. The ripples, E62c's grains in the world, the stones and the
  glints are as they were.
- **Verified** (2026-12-02): the editor built; Sands in a window of its
  own and in master's build 1237 beside it, the same place and view
  ((30, -110), yaw 0, pitch -14, 10:00, clouds off), 1920x1080. Across
  the sand 20 to 60 m off (rows 420 to 720, columns 500 to 1100), the
  correlation of a pixel with its neighbour across the view fell from
  0.72 to 0.89 to 0.23 to 0.50, and with the third from 0.15 to 0.45
  to 0.20 to 0.47 (what is left the ripples' and the light's): the
  grain is a pixel wide where it was three or four. Its spread fell
  from 7.5 to 11.8 grey levels to 3.7 to 7.6.
- **Not done:** the look is the user's to pass; a slow turn of the
  view, to see whether the finer grain shimmers along the stretched
  span, not watched; E66d's shade grain (off in Sands) sizes its cells
  by the longer span too and was left.

**E91 - A ground layer's marks raised as well as pressed (2026-12-03).**
Built on branch `claude/desert-surface-vehicle-tracks-997d74` for Sands'
G76 a, merged into master on 2026-12-03. Module ABI 181 (180 on master before it): the pressed bytes'
meaning changed under the same calls.

- **Why.** Sands' user, at a Three.js desert whose tyre tracks run
  between two raised berms: "bizim çölün yüzeyini ve araçların teker
  izlerini de burdaki gibi yapabilir miyiz?". E19e's pressed marks
  could only sink, so a track had no rim.
- **What it is.** A pressed mark is a signed byte: 0 flat, 1 to 127
  pressed down (127 `pressedMarkMetres` deep), -1 to -127 (bytes 255 to
  129) raised as far. The renderer's mark array is RG8_SNORM (sent as
  GL_BYTE), so a chunk without a pressed grid still reads 0 and the
  filter runs from a groove to a rim through flat; the marks' own
  channel is halved to 0 to 127 as it is paired
  (`GroundLayerMarkPairs.cpp`), still cut at half. In the object
  program the slope is read wherever the value is not 0, so a rim is
  lit as the ridge it is; a rim is smoothed as a groove is (no
  ripples, a calmer grain, by the depth's size) and only a pressed
  floor is darker.
- **Verified:** as G76 a's entry in Sands' plan says.
- **E91b** (2026-12-03, for G76 b): where a heightfield's fine ground is
  drawn (its share at the pixel), the layer's pressed slope is left out,
  since the game presses its tracks into the fine ground itself and the
  groove would be lit twice; past the window's rim the slope comes back
  with the share's fade. A game that keeps its marks out of the fine
  ground loses their slope there (Sands is the only one). No ABI change.
  Verified as G76 b's entry says.

**E92 - A ground layer's small ripples in cells, each its own way
(2026-12-03).** Built on branch `claude/desert-surface-vehicle-tracks-997d74`
for Sands' G76 f, merged into master on 2026-12-03. Module ABI 182 (181 before): four fields
on `GroundLayerSpec`.

- **Why.** Sands' user, after its sand was set beside a Three.js
  desert's whose ripples lie in patches, broken and scribbled:
  "Dalgaları yamalara böl". The layer's ripples ran one way over all
  (E48's patches only change how strongly they lie).
- **What it is.** `rippleCellMetres` (0, none, the default),
  `rippleCellTurnDegrees` (0 to 90), `rippleCellSpread` (0 to 0.5) and
  `rippleCellSeamMetres` (more than 0). The object program cuts the
  ground into cells round points scattered one to a square
  (`GroundLayerRippleCells`, Voronoi's nearest two of nine), each
  turning the small set's wind by its hash up to the turn either way,
  scaling its spacing by up to the spread and seeding its noises; a
  point within half the seam of the line between its two nearest cells
  draws both fields mixed, a half each on the line, so their crests
  cross and break off there. `GroundLayerRipplesOf` and
  `GroundLayerRippleField` take their wind as an argument; the large
  set and the far tone (E62) keep the layer's.
- **Verified:** as G76 f's entry in Sands' plan says.

**E93 - Scarps on a ground layer (2026-12-03).** Built on branch
`claude/desert-surface-vehicle-tracks-997d74` for Sands' G76 g, merged
into master on 2026-12-03. Module ABI 183 (182 before): twelve fields on `GroundLayerSpec`.

- **Why.** Sands' user, of E92's patches beside a Three.js desert:
  "yeterince benzemiyor". That sand is mostly smooth, crossed by sparse
  sharp scarps that wind and curl, with clusters of fine ripples beside
  them. A WebGL prototype of contours of one warped field was shown,
  and "Evet, motora geç".
- **What it is.** `scarpMetres` (0, none, the default), `scarpWarp`,
  `scarpLevels`, `scarpHeightMetres`, `scarpSharpness`,
  `scarpSparseness`, `scarpRippleHeightMetres`, `scarpRippleLevels`,
  `scarpRipplePatch`, `scarpReachMetres`, `scarpRippleKeep` and
  `scarpStretch`. In the object program `GroundLayerScarps` reads a
  field of three octaves of gradient noise, its point pushed by two more
  readings (`GroundLayerScarpField`) and stretched across the ripples'
  wind, at the point and a pixel (5 mm at least) either way: along each
  level a terrace rises slowly and drops sharply (`GroundLayerTerrace`),
  where a second field leaves them; in clusters a third field picks,
  E48's ripple profile along the same contours, none where the field is
  nearly level; each drawn only where its steps are four pixels apart,
  the drop never under a pixel and a half, none past the reach. Their
  slope is added to the ripples' in `GroundLayerRipples`, so slip faces,
  marks and fine banks smooth them as they do the ripples, and the small
  set is kept at `scarpRippleKeep` beside them, none in a cluster.
- **Verified:** as G76 g's entry in Sands' plan says.

**E89 — One air between the eye and what it sees (2026-12-02, branch
`claude/sky-ground-depth-tuning-f4e543` over `claude/megadunes`;
Sands' G73).** The user, of Sands: "oyunda gökyüzü ve yerin birleşimi
sanki hatalı hissettiriyor, ayrıca uzaklara bakınca da derinlik hissi
bozuk hissettiriyor. Şuanda bunlar sektör standartlarına göre ayarlı
mı?" A raster frame's air is three tricks: the haze (E35, a constant
colour by distance from its start), the distance tint (E44, a
multiplied colour, so it can only darken) and the sky's lowest band
taken toward the haze by a sum of its own; the physical aerial
perspective (photoreal.md M6a) is drawn only at the real air's
distances. Measured in Sands (G73): the ground meets the sky in a
step of 0.14 to 0.19 in Oklab, far sand keeps 84 to 91 % of the near
sand's chroma, and a far shade is as dark as a near one.
- **What it is to be.** As games draw it (Hillaire 2020; the
  height fog of the big engines): a point's light times the air's
  transmittance, plus the air's in-scattered light; that light's
  colour the sky's own as drawn in the point's direction (a painted
  sky's horizon and the sun's glow), its amount by the distance
  through air thicker near the ground (an exponential falloff with
  height); the same sum drawn into the sky's lowest band at the far
  plane's distance, so ground and sky meet by construction. One set
  of numbers in `EnvironmentSpec`, read and written by `SceneParser`,
  shown in the inspector, a `set_*` command; the haze and tint kept
  behind a switch (`set_raster_debug`) for the comparison, and used
  by a scene that names no air. The sea (E88 b) takes it.
- **Measured by** Sands' G73 targets: the step at the skyline under
  0.04, the near sand within 50 m changed by under 0.01, the frame's
  cost within its noise.
- **Built (2026-12-02).** `EnvironmentSpec`'s `air` (density, height,
  start, amount, colour, sky share), read and written by `SceneParser`,
  in the inspector (`air`, `airDensity`, ...), `set_air`, and
  `set_raster_debug`'s `air` (off: the haze and tint as named). The
  renderer resolves it after the sky's paint (`ResolveAir`), turning the
  haze and tint off while it is on; `AirGlsl` (AirDepth, AirTaken,
  AirLight, ThroughAir) is spliced into the object program and the
  world's cube, mixed in Oklab so a far orange pales by its own hue; the
  far plane takes all, from 0.85 of it. No band over the sky: a painted
  sky is itself the air's light. Module ABI 178 (`EnvironmentSpec`
  grew). Measured in Sands (G73 a): the seam from a 160 m dune's top
  0.100 to 0.025 in Oklab, near sand unchanged, the frame's cost within
  its noise.
- **The sea (2026-12-03, Sands' G73 d).** Master's E90 merged in (module
  ABI 180 over its 179). The sea's pass read the scene's haze whatever
  the frame drew; it now takes `frameHazeAndClouds`' haze (none while
  the air is on) and the air: `AirGlsl` after its `#version` line,
  `UseAirIn`, the water taken toward the horizon's sky it reads off the
  frame by `AirTaken` and eased in Oklab. From a 160 m dune's top the
  sea meets the sky with a step of 0.015 in Oklab (0.054 before).

**E94 to E98 - The bodies for a game's own C++ (2026-12-05).** Built on
branch `claude/engine-physics-plan-c36b65` (the game's branch's name) for
stage b of Sands' G87 (`engine-physics.md` in Sands: its R1 to R4 and the
waste its stage a found), merged into master on 2026-12-05. Module ABI 194 (193 before); the
behaviour ABI stays 12. Jolt is in none of it (jolt-physics.md D4): the
calls are `SceneService`'s, by `SceneObjectHandle` and `GroundTileHandle`
(`SceneService.h`), and `SCENE-OBJECTS.md` "What a game's own C++ gets" and
"Ground tiles" say what each does.

- **Why.** Sands moves onto the engine's bodies as far as they serve (the
  user, 2026-12-05). Its game is a `SceneGame` with no behaviours, and a
  game's own C++ had no ground of its own heights, no way to hold the
  bodies under its menu, no impulse, cast or touch by handle.
- **E94, ground tiles.** `AddGroundTile(spec, grid)`, `WriteGroundTile(tile,
  grid, rectangle)`, `RemoveGroundTile(tile)`, `IsAlive(tile)`,
  `GroundTileCount()`. A tile is no object: a grid of 16-bit heights at its
  own spacing and origin over a lowest and a range, a friction, a
  restitution and a layer's name; the engine keeps a copy of the samples
  (the world takes whole blocks of them, so a rectangle is written with the
  samples round it). **Tiles of one layer, friction and restitution are one
  still body of Jolt's** (`PhysicsWorld::AddGroundTile`: a
  `MutableCompoundShape` of `HeightFieldShape`s, the body made with
  `mEnhancedInternalEdgeRemoval`). They were a body each at first, as
  `AddGround` is, and that failed the seam: a box slid across the row two
  level tiles share left the plane by 61 mm at 0.97 m/s upward, a ball by
  8.5 mm at 0.48 m/s (Jolt keeps a heightfield's border edges active, and a
  body coming onto one from outside is tripped by it), and with 10 cm
  between samples a ball jittered by 4 mm inside ONE tile and rested 5.9 mm
  deep in a bowl. Jolt's enhanced edge removal mends all three, and works
  within one pair of bodies, so the tiles had to be one body. A hit and a
  touch still name the tile (`PhysicsWorld::Hit::body`, `Contact::firstTile`
  and `secondTile`, from the shape's id).
- **E95, the hold.** `HoldBodies(bool)`, `AreBodiesHeld()`. Held, `Step`
  advances the clips, makes the registry and the world agree
  (`SceneBodies::SyncIn` with no step) and nothing else: no behaviour, no
  step, nothing taken into the accumulator. `SyncIn` now knows a Transform
  that holds a pose drawn between two steps, so the picture stands where it
  stood and is not taken for a teleport. `game.physics.held`.
- **E96, a body and the questions by handle.** `PlaceBody` (applied as it is
  made, `SceneBodies::Place`: a kinematic body is put there, not sent
  there), `ReadBody` (`BodyReading`), `AddImpulse`, `AddForce`, `AddTorque`
  (a force is for every step the next `Step` takes and none after, so a
  push given each frame is the same at any frame rate), `WakeBody`,
  `SleepBody`, `SetBodyKinematic`; `Raycast`, `SphereCast`, `BoxCast`,
  `OverlapSphere`, `OverlapBox` answering `BodyHit`, with `LayerMask(name)`
  and a handle to leave out. A Rigidbody's `isKinematic` changed by any
  write keeps the same body of Jolt's where it can
  (`PhysicsWorld::SetMotion`; `SceneBodies.cpp` `SyncOne`), where it was
  made again before, joints and touches lost.
- **E97, a frame's touches.** `TouchesBegun()`: `BodyTouch` (two handles, or
  a handle and a tile; the point; the normal from the first to the second;
  the closing speed; `isTrigger`), for the steps the last `Step` took. A
  substep copies its began contacts; the handles are found when asked.
- **E98, the follow.** `FollowMovedBodies` placed every child of the scene
  every substep (`PlaceChildren`). It now places what hangs below the
  bodies the step moved (`SyncOut` and `ReadVehicles` say which) and
  returns at once when none did.
- **Verified** in this worktree's Debug editor (GE 1240 of the branch, Jolt
  5.7.0, AVX2, asserts on, 8 threads), by
  `.claude/plans/jolt-physics-fixtures.py` (`tile-rest`, `tile-pit`,
  `tile-seam`, `tile-walk`, `tile-costs`, `tile-churn`, `hold`, `place`,
  `push`, `sleeper`, `casts`, `touches`, `parents`) driving the commands of
  the fixtures project's `Game.cpp` beside it. The Log's entry of
  2026-12-05 has every number.
- **Open.** Measured in the Debug editor alone, no development export. A
  character's own edge removal (`CharacterVirtual`'s) is not asked for: it
  crosses a seam with a 1.7 mm rise and one step at 1.989 of its 2 m/s. The
  `"heightfield"` Collider is still a body of its own without the edge
  removal. Tiles of two frictions are two grounds, with a border between
  them. A write to one tile costs every awake body on that ground its kept
  contacts for a step. A game is told what began touching, not what ended.
  A behaviour is not told of a touch with a tile. A vehicle on a body made
  kinematic was not tried. A force over a frame of two steps is as built,
  not measured (a held run steps one step a frame). Nothing on a Mac.

**E99 to E102 - A vehicle that can be tuned, driven and read (2026-12-05).**
Built on branch `claude/engine-physics-plan-c36b65` for stage d of Sands'
G87 (its R5), merged into master on 2026-12-05. Module ABI 195 (194 before); the behaviour ABI
stays 12. A scene that names none of the new numbers has the vehicle it
always had: the fixtures of jolt-physics.md M4 b give the numbers their
table has.

- **Why.** In Sands' stage e the user drives a jeep that is the engine's
  Vehicle and judges it against the game's own ("doğal, rahat bir fiziksel
  arcade araç"). The Vehicle had three numbers and a Wheel seven, a game's
  own C++ could neither drive nor read one, and on dunes at full throttle
  it rolls over within seconds.
- **E99, its weight.** `VehicleSpec::centerOfMassX/Y/Z` and `inertiaScale`
  are its chassis' body's (`PhysicsBody::centerOfMass`, `inertiaScale`:
  Jolt's `OffsetCenterOfMassShape`, and the inertia given whole);
  `maxLeanAngle` is Jolt's limit on pitch and roll. A Wheel's `antiRoll`
  is a bar across its axle AS A SHARE OF ITS OWN SPRING: Jolt's own number
  is not newtons a metre as its header says but is added to the spring's
  bias, so what it does depends on the spring and the step (1000, its
  default, is about one spring's worth for a spring of 1.5 Hz; 5000 made a
  parked car hop about). `PhysicsWorld::AddVehicle` turns the share into
  Jolt's number.
- **E100, a tyre's grip.** A Wheel's `gripAlong`, `slideAlong`,
  `gripAcross`, `slideAcross`, `gripAngle`, `slideAngle` are the points of
  Jolt's two friction curves; its `brake` and `handBrake` are shares of the
  Vehicle's `maxBrakeTorque`. A scale on each wheel's grip along and across
  is written while it runs (`SceneService::SetWheelGrip`,
  `WheelComponent::gripAlongScale`; never the spec's, so the vehicle is not
  made again), through the constraint's own combine function, which still
  takes the geometric mean of the tyre's and the ground's friction.
- **E101, its motor.** `topSpeed` above 0 makes the pedal a PUSH at the
  driven wheels (`PhysicsWorld::DriveVehicle`): `maxEngineTorque` at the
  wheels in all, full to `fullTorqueTo` of the top, down to
  `torqueAtTopSpeed` just short of it and none at it, each wheel's share
  applied where it stands, the way it points, by no more than its tyre's
  grip there; `reverseSpeed` backing. Jolt's own engine was tried first,
  in one gear geared to the top speed, and does not serve: its engine and
  clutch are solved against the LAST step's push from the ground, so a
  light wheel (0.9 kg m2) under a strong torque is turned to the engine's
  fastest within a step, and what reaches the ground is the wheel's
  inertia over the step and not the torque. A jeep asked 18 m/s with a
  drag of 0.45 a second stood at 13.5, its wheels turning for 18. `drag`
  is a force against its speed along its facing, `rollingDrag` a touch of
  every brake. `topSpeed` 0 is Jolt's engine and five gears, untouched.
- **E102, by handle.** `SceneService::DriveVehicle`, `ReadVehicle`
  (`VehicleReading`, `WheelReading`: speed along and across, the vehicle's
  number in the world, each wheel's touch (an object or a ground tile, the
  point, the normal), ride, slip along and across, turn speed, steer
  angle), `SetWheelGrip`, and `AddImpulseAt` and `AddAngularImpulse`
  (applied to the body itself, its velocities handed over and read back:
  `SceneBodies::GiveVelocities`, `TakeVelocities`). A vehicle is a dynamic
  body's: `SyncVehicles` lets it go while its chassis is kinematic and
  makes it again after.
- **The scene's numbers in one place.** `VehicleSpec::Numbers()` and
  `WheelSpec::Numbers()` (`SpecNumber`, `SceneSpec.h`) are what the parser
  reads, the writer leaves out at its default and the inspector shows, so
  a number is added once. The Architect's prompt names the new ones; it has
  not run in a turn (set aside by the user, jolt-physics.md).
- **Verified** in this worktree's Debug editor by
  `jolt-physics-fixtures.py` (`circle`, `grip-scale`, `top-speed`,
  `wheel-read`, `tile-corners`, `vehicle-kinematic`, `kick`, `jeep`), every
  vehicle driven by its handle from the fixtures project's `Game.cpp`. The
  Log's entry has every number, the jeep's among them.
- **Open.** Both steered wheels turn the same angle (no Ackermann): at the
  lock a jeep scrubs its speed off (2.3 m/s at a fifth pedal where the
  game's own goes 3.6). A wheel under the motor's push does not spin: its
  slip along reads the brake's and the ground's, not the pedal's, so dust
  by wheelspin is the game's to work out from the push and the grip. The
  push does not take from the tyre's grip across. Nothing rights a vehicle
  on its roof (the game's, by `AddAngularImpulse` or `AddTorque`). The
  Architect's prompt untried. Debug editor alone; nothing on a Mac.

- **E103 A MeshRenderer's pictures slid (2026-12-06, for Sands' G86 e5c,
  branch `claude/office-redesign-c93cfd`).** The Field Office's screen
  band shows a parade of tools that should march round it; a picture
  could only be tiled, never moved. `uvOffsetX` and `uvOffsetY`
  (`MeshRendererSpec`, `MeshRendererComponent`; 0, as drawn) slide its
  texture and a model file's own images by that share of one repeat,
  after the tiling and the file's own KHR_texture_transform
  (`SceneRenderer`'s `UvOffsetOf`, the material's `uvTransform`), held
  within one repeat so a float keeps its precision; raster only, and not
  under a stochastic texture. Read and written by the scene's file (left
  out at 0), shown in the Inspector, named in the Architect's prompt, and
  two objects that differ in it are not drawn together (`IsSameLook`). A
  game moves it each frame by handle, `SceneService::WriteMeshUvOffset`
  (the run's world only, as every write by handle; module ABI 196).

- **E104 Each steered wheel on its own circle (2026-12-06, for Sands' G87,
  branch `engine-physics-plan-c36b65`).** A vehicle's steered wheels were
  all turned the one angle its steering asked (Jolt's
  `WheeledVehicleController::PreCollide`). On a short, narrow vehicle at a
  tight lock the two front wheels then ask for two different circles and
  scrub against each other: Sands' Sand Kart, its axles 1.36 m apart, its
  front wheels 1.03 m, at a lock of 34 degrees, lost about 0.5 m/s2 of its
  push and crept round its lock at 0.27 m/s on a fifth of its pedal.
  `VehicleSpec::ackermann` (0, as before; to 1) is how far each steered
  wheel goes from the asked angle to its own: the asked angle, a share of
  `maxSteerAngle`, is a wheel's on the vehicle's middle line, which puts
  the turn's centre on the line of the wheels that do not steer, and at 1
  each steered wheel is turned to stand on its circle round that centre,
  the inner one further than asked and the outer less
  (`PhysicsWorld.cpp`'s `SteeredController`, a
  `WheeledVehicleController` whose `PreCollide` sets each wheel after
  Jolt's own; `SteeredWheelRadians`). A vehicle whose wheels all steer,
  or none, has no such line and turns them alike. Read and written by the
  scene's file and shown in the Inspector by `VehicleSpec::Numbers`,
  named in SCENE-OBJECTS.md and the Architect's prompt. A wheel's
  `steerAngle` read by `ReadVehicle` is its own. Module ABI 197 on this
  branch; master took 197 for another change on the same day (its
  `f41b172d`), so the merge makes it 198.
- **E105 A character for a first-person game and a host (2026-12-07, for
  Sands' G87 j, its R6; branch `engine-physics-plan-c36b65`).** The
  CharacterController of jolt-physics.md's M4 was a behaviour's alone,
  drawn where the last step left it, and a kinematic capsule to whatever
  met it, so a vehicle that ran into a walker stopped dead. Now:
  - *by its handle,* for a module: `SceneService::MoveCharacter` (the
    velocity across the ground, held until written again),
    `LaunchCharacter` (an upward speed, once: a jump),
    `SetCharacterClimb` (the slope limit and the step) and
    `ReadCharacter` (`CharacterReading`: the world's number of it, where
    the last step left it, the velocity it went that step by, whether it
    stands and the ground's normal, what it stands or slides on, an
    object's handle or a ground tile's, with that ground's velocity, and
    the moving body that came at it fastest in the frame's steps, with
    that body's velocity where they met and how much of it was towards
    the character).
  - *its slope and step taken as it runs:* a `slopeLimit` or `stepHeight`
    written, by anyone, is given to the character where it stands
    (`PhysicsWorld::SetCharacterClimb`); only another mass, push, gravity
    or layer makes it again (`CharacterControllerSpec::IsSameButClimb`).
  - *drawn between steps* (`SceneBodies::ShowBetween`, `RestoreSimulated`):
    its place alone, from where it was before the step that last moved
    it; its turn is the game's, and a turn written while it is shown is
    kept and is no placement. `PlaceBody` puts it at once and it is not
    drawn on the way.
  - *shoved, not a wall:* `CharacterControllerSpec::bodyLayer` (empty, its
    own `layer`, as before) names the layer of the capsule others meet it
    as. A body whose layer meets `layer` and not `bodyLayer` is met by the
    character and does not meet it: it pushes the character before it and
    loses nothing. `CharacterReading::shovedBy`, `shoveVelocity` and
    `shoveSpeed` tell the fastest of the frame's steps.
  - *carried:* it was moved by the velocity its ground had before the
    step, which leaves it behind a deck that gathers speed or turns
    (0.11 m in the first second of a Dune Brush's pull, 0.17 in two).
    `PhysicsWorld::Step` now puts it where the place it stood at on that
    body went (`carriedBy`, `carriedLocal`), `SceneBodies::ReadCharacters`
    writes that into its Transform, and in the air it keeps the velocity
    across the ground of what it last touched (`inherited`).
    Mended the same day (the Log, Sands' j4): its own move is made
    across the body that carries it, which is told to it as standing
    still for that move (`StillCarrier`, Jolt's
    `CharacterContactListener::OnAdjustBodyVelocity`), and the step
    gives it that body's motion whole and sets it down on what is within
    0.1 m under it (`RefreshContacts`, `StickToFloor`); read as off the
    ground after its move, it is still told as standing on its carrier.
    What it stands on is never the body that shoved it.
  - *standing:* it leaves what it stands on only for a `velocityY`
    written that step (`MoveCharacter`'s `isLaunched`), not for the one a
    deck that pitches left it with; and on ground it can stand on it is
    given no step of gravity, which the ground turned down the slope: one
    standing on a face of 31 degrees crept down it at 7 cm a second.
  Module ABI 198 on this branch; master was at 197 for another change, so
  the merge took one past the higher: 199 (2026-12-07).
- **E106 The sand's ripples and crumbs toward Sands' ground concept
  (2026-12-09, for Sands' G89 b, its D250; branch
  `claude/game-ground-concept-403a0e`).** The user's round-5 pictures of
  the ground show the sand rippled as far as the eye goes and loose crumbs
  of it on the bare floor beside its edge. A ground layer drew its large
  ripples as long even lines (E75), the look the user turned down on
  2026-12-01 for wind ribs, and nothing beside its edge.
  - *The large set may wind:* `GroundLayerSpec::largeRippleCalm` (0 to 1;
    1, as before) is the calm E75 gave it at 1 alone, so a set a few
    hand's widths apart winds, forks and breaks off as the small one does
    where the small one is too fine to draw.
  - *Crumbs:* `crumbSpacingMetres`, `crumbMetres` (0, none) and
    `crumbAmount` lay round crumbs of the layer on the bare ground within
    about two texels of where it lies, by its smooth cover (E57) at each
    square's middle, so they lie thickest at the edge and thin out away
    from it (`GroundLayerCrumbAt` in `SceneRenderer.cpp`). A crumb is the
    layer's own where it lies (its colour, a little lighter or darker,
    its grain and its light, and none of its ripples, lip, stones or
    pebbles), lit as a dome by its slope, with its shadow and its foot
    darkening the ground round it; fading out under two and a half
    pixels across and gone under one, so near the camera only.
  Module ABI 200 on its branch (`GroundLayerSpec` grew); E106 to E108
  came into master at 204, where Sands' G87 p7 had taken 200 meanwhile.
- **E107 What stands lit apart from the ground (2026-12-09, for Sands'
  G89 c, its D250; branch `claude/game-ground-concept-403a0e`).** In the
  user's round-5 pictures what stands is a clay model's: its shade lifted
  and warm, under a ledge and on a round's far side alike. A scene's fill
  and shade's hue are the ground's too, and Sands' ground is tuned to
  those pictures (its G89 a and b): raising them for the walls took the
  evening's sand from #B53B2D to #E9412C, against the picture's #A43928.
  `bounceColor` could not do it either, since the fill on a mesh is the
  world cube's (`cubeFill`, graphics-quality.md M5): a black one changed
  no pixel.
  - `EnvironmentSpec::standingFill` (1, none): the fill on what stands
    times this over the scene's. What stands is every mesh but the
    ground: not a heightfield, not under a ground layer, not drawn as the
    road (the shader's `standing`).
  - `standingShadeColor` with `standingShadeAmount` (0, none): its shade's
    hue at a luminance of 1 in place of `shadeColor`'s on what stands, the
    ground keeping the scene's. The light's ramp takes the place of both,
    as it did of the one.
  Named nowhere, the picture is as it was to the bit. `set_light_style`
  and the game's environment fields carry them; module ABI 201
  (`EnvironmentSpec` grew).
- **E108 The hours' brightness (2026-12-09, for Sands' G89 d, its D250;
  branch `claude/game-ground-concept-403a0e`).** The user's round-5
  evening (r5-25) has a pale sky far brighter than the sand under it, and
  its night (r5-26) a plum sand lighter than the clay floor beside it.
  Neither could be drawn: a painted sky is lit as a level face of its
  colour (E44), which a low sun lights little, so a paint near white
  stayed dim over a bright sand (0.51 overhead against lit sand of 0.15,
  the picture's 0.69 against 0.11); and a ground layer's night colour
  (E71) keeps the light's luminance, so the fill strong enough for the
  floor in the moon's shadow drew the sand lighter than the picture's
  as well, where the picture's is lighter than its floor by half again
  and no more.
  - `GroundLayer::SetNight`'s `brightness` (1, as lit; 0 to 4): the
    night colour times this over the light's luminance it keeps
    (`u_groundLayerNightBrightness`).
  - The sky's `"paint"`'s `"brightness"` (`skyPaintBrightness`, 1; 0 to
    8): each colour lit as a level face of it, this many times over; the
    air's light at the horizon, which is the paint's, with it.
  At 1 the picture is as it was to the bit. `set_sky_paint`'s
  `brightness`, the game's environment fields and look table, the
  Architect's prompt and architecture.md carry the paint's; module ABI
  203 (202 for the layer's alone, never released).
- **E109 A ground layer's crumbs strewn out from its edge (2026-12-10, for
  Sands' G90 c, its D250; branch `claude/ground-concept-match`).** The
  user's round-5 pictures spill sand from a bank onto the clay round its
  foot, in heaps that thin out half a metre away. E106's crumbs lie only
  within about two texels of the edge, a dotted line along it, and spread
  any wider by their numbers they would be dots spread evenly.
  - `GroundLayerSpec::crumbReachMetres` (0, E106's two texels; 0 to 4): a
    square past the edge's own texels holds one by the nearest of four
    rings round its middle, a quarter of the reach apart, that meets
    where the layer lies (four plain coverage reads a ring, turned by the
    square's own turn and each ring half a step from the last), as many
    as at the edge within the first ring, then 0.56, 0.25 and 0.06 of
    them, none past the reach, smaller farther out (0.6 of their size at
    the reach).
  - With a reach, they lie in drifts half the reach across (value noise):
    past the edge only in a drift, and along it half as many between.
  At reach 0 the picture is as it was. `GroundLayer::Problem` checks it,
  SCENE-OBJECTS.md says it; module ABI 205.
- **E110 A ground layer's ripples by distance and by the sun (2026-12-10,
  for Sands' G90 d, its D250; branch `claude/ground-concept-match`).** The
  user's round-5 view from above (r5-30) has calm sand with a few wind
  lines on it, and its evening (r5-25) the near sand ribbed in relief.
  From above, E106's large set was drawn whole as far as its crests were
  pixels apart, a field of even stripes to the horizon; and beside E93's
  scarps a game keeps the small set faint (`scarpRippleKeep`), as it should
  be under a high sun, which left a low one nothing to show.
  - `GroundLayerSpec::largeRippleFarMetres` (0, none) and
    `largeRippleFarShare` (0 to 1): from that far from the camera to twice
    as far, all of the large set but the share is handed to its tone, as
    if too fine to draw, so the ground keeps its light on the whole.
  - `GroundLayer::SetSmallRippleLift` (0, as until called; 0 to 1): how
    much of what the scarps take from the small set is given back, from
    the next frame on, as a game's sun goes down.
  At far 0 and lift 0 the picture is as it was. `GroundLayer::Problem`
  checks the far pair, SCENE-OBJECTS.md says both; module ABI 206.
- **E111 A ground layer's road dusted from afar (2026-12-10, for Sands'
  G90 f, its D250; branch `claude/ground-concept-match`).** The user's
  round-5 pictures draw the old road dark near, its stones and cracks
  showing (r5-28), and a paler, warm grey from above some 75 m off
  (r5-30), as a road under fine dust reads; E81 drew it the same at
  every distance, dark with thin streaks of the layer down the wind.
  - `GroundLayerSpec::roadFarDustMetres` (0, none), `roadFarDust` (0 to 1)
    and `roadFarDustColor`: from that far from the camera to twice as
    far, the asphalt is drawn that share of the way toward the dust's
    colour, under its paint, lit as the asphalt is. The shader's
    `GroundRoadAt` takes the point's distance for it.
  At 0 the picture is as it was. `GroundLayer::Problem` checks the three,
  SCENE-OBJECTS.md says them; module ABI 207.

- **E112 A ground layer's smooth cover read with no array (2026-12-10, for
  Sands' G87 p8; branch `engine-physics-plan-c36b65`).** On an RTX 2070
  SUPER, Sands' version 50 drew its ground pass in 28 to 33 ms at 2,560 by
  1,441 where version 48 had 18, and no part of the picture turned off
  answered for it: every part cost 1.5 to 1.75 times what it had. With
  the crumbs' block (E106) taken out of the object program the pass was
  18.7 to 20, and with the crumbs' smooth cover read bilinearly as well;
  carrying fewer of their values, or dropping any one of their uses, was
  no cheaper. `GroundLayerSmoothCover` read the sixteen texels round a
  point into an array before summing them, and the crumbs inlined a
  second copy of it where the object program holds most: an array of
  sixteen there took registers the whole program paid for.
  - `GroundLayerSixteenWhere` answers where the sixteen are read from (or
    that no edge is near), and `GroundLayerSixteen` fills its array from
    it as before; `GroundLayerSmoothCover` sums each texel as it reads
    it, with no array, in the same order.
  The picture is the same (below); no field, no ABI.

- **E113 A model material's own soft light (2026-12-14, for Sands' D251;
  branch `claude/unruffled-archimedes-a748e0`).** Sands' figure, a vivid
  blue one, was half as bright in the desert as in the studio light it was
  drawn and modelled in: the desert's sun is warm and its shade warmer,
  and a blue surface gives little of either back. Paint alone cannot
  answer it, since white paint is the brightest there is.
  - A glTF material's extras say it: `softLight` (0 to 1, the share),
    `softLightBelow` and `softLightAbove` (0 to 8, how bright a face turned
    down and one turned up is). `GltfLoader` reads them into
    `MeshMaterial::softLight`, and the object shader gives that share of
    what the scene's light made of the part up for a light from above.
  - The light is as strong as the scene's on level ground, so it falls
    with the day, and keeps a quarter of its colour. The part still casts
    and takes no less shadow on others; its own shadowed side is what the
    share hides.
  A material that says none is drawn as it was; module ABI 212.

- **E114 An outline on a ground layer's ground (2026-12-15, for Sands'
  G94; branch `highlight-quality-improvement-f729ab`).** Sands drew where
  a tool will cut as a ring of crisp flat puffs (E55), 32 strips and more.
  A line a pixel wide broke into dots there: a crisp puff is cut inside
  its own edge, so one half a pixel either side of its middle covers a
  pixel by half at the most and by nothing where the middle passes
  between two; and the strips met beside a square corner and not on it.
  - `GroundOutlineSpec` and `GroundLayer::SetOutline`, `ClearOutline`,
    `OutlineProblem`: a rectangle with round corners, a circle where they
    are as wide as its halves, about a place and a way on the ground. The
    object program draws it on the ground by each pixel's distance from
    its edge: a line, a dark edge beside it and a light fading inward
    from it, their widths points of a view 1,080 high, so they are as
    wide near the camera as far from it. Its light is its own, put on
    after the ground's shade, tint and occlusion. One side may be
    brighter (`sideAcross`, `sideAlong`, `sideMore`).
  - What stands on the ground hides it, or shows `throughOpacity` of the
    line where it stands no farther than `throughMetres` before the
    ground, taken there as a plane the game gives.
  - It is worked out last in `main`, from the point alone, and nothing of
    it is held while the ground is lit (E112). A road laid as a mesh is
    ground to it. `set_raster_debug`'s `groundLines` turns it off too.
  A layer with no outline is drawn as it was; module ABI 213.

- **E115 Puffs turned, lit from six ways, in a surface's light (2026-12-15,
  for Sands' G96; branch `claude/particle-fx-evaluation-a4a270`).** The
  user: "particle'lar genel olarak güzel durmuyor". Measured in Sands: its
  dust's picture was sixteen unrelated blots, every puff of a system the
  same way up, and dust lit by the sky's fill alone stood grey and khaki
  over red sand at 16:36, which the sand beside it was not.
  - `PuffParticle::turn`, radians about the way it is looked along. A
    round puff's quad, picture and light across turn with it; a streak and
    a flat one do not.
  - `ParticleSystem.litSixWays`: its picture twice as wide as its
    flipbook, the left half's red, green and blue the light that reaches
    the eye from the right, above and behind, the right half's from the
    left, below and the front, alpha the shape. Each way is read off the
    sun's, the sky's, the ground's and each lamp's way as the turned
    picture has it, so a puff is lit as the volume it was baked from;
    its colour is the puff's.
  - Every puff is lit by the sky from above and the ground's bounce from
    below (the scene's `bounceColor`, by the sun where the ground has it),
    as the object program lights a surface, half and half where it is lit
    the same all over, and both in the scene's shade colour (E27). A
    solid puff keeps its light from above.
  - Up to four pictures are bound at once, each puff saying which is its
    own, so puffs of that many systems among each other, back to front,
    are one draw and not one each (Sands' dust and blown sand were 150
    draws in a frame, now one).
  A system that names none of it is drawn as before, its dust lit by the
  bounce too; module ABI 214.

- **E116 A ParticleSystem that moves its own puffs (2026-12-15, for
  Sands' G96; the same branch).** Every effect of Sands' was C++: where
  each puff is born, how it grows, rises, drifts and fades, tuned by
  rebuilding the game. As Unity's modules:
  - `ParticleMotion` (Particles.h), `"motion": {...}` in a puff
    system's entry and a folded group of the Inspector's rows a field
    (`ParticleMotionFields`, one list for the parser and the Inspector):
    birth (so many a second at the object, the most at once, a spread),
    life and size (grown by its age to a power), look (two colours, an
    opacity, its fade in and out), throw (along, up, to the sides, out
    round), air (drag toward the wind's share, rise, a swirl of eddies of
    a size that bunch nothing, gravity), turn and frames (a spin slowing
    with age, the flipbook's first cell and cells crossed), and a streak
    along its way.
  - `SceneService::EmitParticles(handle, ParticleThrow)`: a game says
    where, along what, which way, carried how fast, how many, how hard,
    how large and how thick; the engine moves them each frame of a run
    (`ParticleMover`, on the system's data alone), not while a game holds
    its bodies, in a wind the game sets (`SetParticleWind`), and writes
    the puffs. `ClearParticles` empties a system.
  - A stopped world's selected system shows itself moving in the Scene
    view (`IGame::PreviewObject`), as many a second as it throws or about
    thirty at once, so its numbers are set by what they do and saved with
    the scene.
  Module ABI 214, with E115.

- **E117 Wheels that turn under the rolling drag (2026-12-15, for Sands'
  vehicles; branch `sand-kart-wheels-issue-5d8c0b`).** The user: "sand
  kart'ın tekerleri dönmüyor?". Measured in Sands: the Sand Kart driven
  19 m at up to 7 m/s, its wheel's roll 0 degrees all the way, its steer
  and its spring written. A vehicle's rolling drag (`rollingDrag`) was a
  touch of every brake, always on, and Jolt locks a wheel whose brake is
  more than its turning's worth in a step: a standing wheel has none, so
  no wheel of any vehicle with a motor of its own ever turned, and every
  one slid. With the drag at 0 the Sand Kart's wheel turned.
  - Rolling at `kRollsFreeFrom` (0.3 m/s) or faster with no foot on the
    brake, the drag is a force at each wheel on the ground, against the
    way the ground goes by under it, the torque its brake share was over
    its radius, by no more than its tyre grips with there
    (`PhysicsWorld::DriveVehicle`); Jolt's brake is given nothing, and the
    wheels turn with the ground. Slower, or under the foot brake, the drag
    is the brake's touch as before, which holds a vehicle standing on a
    slope; a wheel the hand brake holds takes none of the force.
  - A wheel's inertia is a share of the vehicle's mass
    (`kWheelsInertiaShare`, all its wheels a thousandth of it) and not
    Jolt's 0.9 kg m2 for any wheel. With Jolt's, the Sand Kart (450 kg)
    took 2.93 s to nine tenths of its top where 2.53, its wheels a load
    the motor spun up.
  - Measured by Sands' motion sheet (its four vehicles, the same game,
    master's engine against this one): every row within about 1 % (the
    Sand Kart's pull 31.30 m and 31.28, its roll 10.50 and 10.49, its
    stop 4.48 and 4.52; the Dune Brush's stop 16.08 and 16.16; the Dune
    Auger's roll 20.82 and 20.79); its wheels' rims at the vehicle's
    speed, their slip along 0. No header changed; module ABI 214 stays.
- **E118 A smaller export: its images left in the texture cache alone,
  its meshes compressed (2026-12-15, for Sands' download; branch
  `claude/funny-torvalds-1dc8bb`).** The user asked what OpenUSD,
  meshoptimizer and glTF 2.1 would do for the engine, then to measure
  KTX2's quality first; told the measures, "evet, başla" to the three
  things below. Measured on Sands' export 54 (1.4 GB, ~676 MB zipped):
  its models are 466 MB, 408 MB of it the PNG and JPEG images they
  embed (530 of them), and the export carries the same images again
  encoded (E87's `texture-cache`, 845 MB, 229 MB zipped). A player
  reads an embedded image only to hash it into its cache key once the
  cache holds it. KTX2 was measured against it on all 529 images
  that could be compared (PSNR against the source, median / worst):
  ETC1S fell below today's encoding on 519 of them (colour 40.2 / 25.3
  dB where 43.4 / 31.6, normals 38.3 / 19.9 where 51.6 / 38.2) and is
  seen in a close look; UASTC is as good (colour 50.5 / 40.6) but its
  download, ~322 MB, is larger than leaving the images out (~240 MB),
  so KTX2 is not taken. Three stages, one commit each:
  - **a) BC7 where it belongs in an export.** E65's rule encodes a
    colour map BC7 where BC1's error over it passes 3 levels a texel,
    when the driver takes BC7. In export 54, 29 of its 212 colour and
    data images pass it and all 29 were shipped BC1, where the editor
    that drew them keeps 19 of them BC7. Whether the driver takes BC7
    was read only when a texture was asked for
    (`TextureCompression::IsAvailable`, from `AssetService`), so a
    bake in a process that had asked for none encoded BC1, and kept
    that in the editor's own folder, from which later bakes and loads
    copied it. Now the bake is told it by the export, for its player
    (`TextureBake::Bake`'s `takesBc7`: a Windows player asks for GL 4.6,
    of which BC7 is a part; a Mac's, what the Mac's driver says,
    `TextureCompression::DriverTakesBc7`), takes from the editor's
    folder only where the editor's driver agrees, and says how many it
    made BC7; `kEncoderVersion` is 4, so nothing kept before is read
    again. Done: Sands exported from this branch's editor (GE 1311)
    encoded its 530 images in 61 s with 30 of them BC7 (export 54: 0;
    BC1 183, BC5 317), and its player, run, read every image it drew as
    shipped (317, 13 of them BC7) and encoded none.
  - **b) The images left out of an exported model.** After the bake,
    every exported `.glb` whose image the export's `texture-cache`
    holds under its key gets, in that image's place, a key of 32 bytes
    (the hash of the image's bytes and their count), and `KeyOf` reads
    such a stub as the image it stands for, so the player finds the
    same file. An image the cache does not hold (one no material reads
    as a map, one that did not decode) stays. A player that cannot
    read a stub's levels draws without it and says why
    (`TextureDecoder`); the tracer draws without it, and a model loaded
    again keeps the texture it drew (`AssetService`). The rewrite is
    `GlbImages::Replace` (`Editor/Contexts/Editor/Builder/GlbImages.cpp`):
    the JSON kept as it was but for the views' offsets and lengths, an
    image's view given its stub only where nothing but images given the
    same stub reads it, every view of the file's own buffer laid out
    again at a multiple of four bytes, written beside and renamed into
    place; `TextureBake::Bake` runs it on every core once every image
    is in, so an image two files share is left out of both. A
    manifest's `"exportKeepsModelImages": true` keeps the images, for a
    game that reads them itself. Done: Sands' export from this branch's
    editor (38 s, the whole export) left 563 images out of its 144
    models, 72 MB where 461, the export 1.00 GB where 1.41 and 304 MB
    deflated where 696 (export 54); every model read against
    its source (`check_stripped.py`, the scratchpad's): its JSON the same
    but for the layout, its other 6704 views byte for byte, each stub
    the hash and count of its image. Run, its player read all 320 images
    it drew as shipped (a new game started, the Issue Spoon drawn), with
    no error, and quit with exit code 0.
  - **c) Meshes compressed (EXT_meshopt_compression), dropped.**
    Measured with gltfpack 1.3 on the 144 models b leaves (76 MB,
    39.9 MB deflated): compressed without loss (`-noq`, its vertices
    reordered as well) they deflate to 34.6 MB, 5 MB off a download of
    304; with KHR_mesh_quantization's 8 to 16 bit normals, tangents and
    weights (positions and UVs kept float, gltfpack's `-vpf -vtf`), to
    15.1 MB, 25 MB off it (8 %). Without loss is not worth a decoder; the
    25 MB needs meshoptimizer's decoder and its filters in the runtime's
    glTF loader, quantized attributes read there, and an encoder at the
    export (gltfpack's work, or the editor's own), and a look that the
    quantized normals shade as before. Asked which, the user: "c'yi
    bırak, a ve b'yi master'a birleştir".
- **E119 A ground layer's colour beneath its dry crust, read off its marks
  (2026-12-16; branch `claude/sand-color-layers-516fa6`; Sands' G101,
  D258).** Sands asked what if the sand under where it is dug were
  another colour, and its user chose damp sand beneath, set on a
  prototype: a 1.75 cm dry crust, a 1.75 cm fade, #D97A3A 0.7 of the way.
  - A mark already says how far the ground changed (Sands writes a
    sheet's 3 cm as 229 of 255), so the layer needs no new data: the
    game says how far a whole mark is (`GroundLayerSpec::markFullMetres`,
    0 none), and the look says the colour (`deepColor`, `deepAmount` 0
    to 2, `deepCrustMetres`, `deepFadeMetres`; the Inspector's
    "Beneath").
  - The shader reads the mark as read between its texels before it is
    cut at half (`GroundLayerMarkAt`'s `changed`), faded with it, on the
    layer's steep faces too, where it is not multiplied by the cover: a
    cut's wall is then its own depth under the ground as it stood, dry at
    its top. The colour is multiplied by `deepColor` against `color`,
    channel by channel, raised to the share (`smoothstep` from the crust
    to the crust and the fade, times `deepAmount`), as `wetColor`'s shade
    is worked out; none where it is wet, which is its wet colour then.
  - What a mark cannot say: changes past a whole mark are all as deep,
    a raised change is as deep as a cut one, and none is drawn past
    where the marks fade.
  - Module ABI 215 (the look and the spec grew).

- **E121 Dust with a body: it casts shade, and a puff may be a long ball
  (2026-12-16; branch `claude/awesome-tereshkova-105954`; Sands' G105,
  D261).** Sands' user gave a video of a stylised desert drive and asked for
  its dust. What ours lacked was not a particle's numbers: the video's dust
  darkens the ground under it and between its ropes, and its lumps are long
  and solid from every side.
  - **The shade** (`DustShadow`, as `TerrainShadow` is made and read): the
    dust near the camera seen from the sun, 768 texels a side over 16 to
    192 m, each puff adding its optical depth, that times how far toward the
    sun it lies, and times the square of that. A point takes the share of it
    nearer the sun, as if it were spread evenly about its mean: all of it on
    the ground, half in the cloud's middle, none on its lit side. Whole
    floats, since the spread is the small difference of two squares. Read by
    the object program with the clouds' light (unit 21) and by the puffs at
    each corner, so a cloud has a lit side across its puffs; their share of
    the sky's light goes half as far down with it. A system's `dustShade` (0
    none) is how much a whole puff's middle takes; dust in a thing's shadow
    is lit by as much of the sun as it takes, from the dust beside it, since
    by the ground's bounce alone it was red on orange sand.
  - **A long ball** (the motion's `longer`): an ellipse as wide as the puff
    and as long as its axis is seen, lying the way it was thrown for as long
    as it lives, its picture laid along it, turned about or over and a
    little aslant by its turn, and lit from six ways. A streak (E45) seen
    along its line is a thin card, and six-way light had no way on it.
  - **Books** (`books`, `bookFrames`): several lumps in one flipbook.
  - **`nearMetres`**: a puff fades within so far of the camera.
  - `set_raster_debug`'s `dustShadows`. Module ABI 216 (the component, the
    motion and the spec grew). E120 is another branch's.
  - Raster only; a system in an object's own space casts none.
- **E124 Materials read at a glance: the material view first (2026-12-19;
  branch `claude/materials-d58391`; Sands' G120, D270; its plan
  [materials.md](materials.md)).** Sands' user wants a tyre to look like
  rubber, metal like metal, plastic like plastic and glass like glass,
  in the game's stylised look. The scene's one coat lacquers everything
  and the models carry free numbers; the plan goes by stages, each shown
  first.
  - **M0, built:** `set_raster_debug`'s `materialView` draws each surface
    as its metallic, roughness, transmission or coat in eleven steps of
    colour, or the three as red, green and blue, past the tone curve, the
    frame's occlusion, bloom, shimmer, mirage, grain and ink left out
    meanwhile. Sands lays a board of eight materials beside its vehicles
    to measure against. No module ABI change (a debug switch and the
    renderer's own).
  - **M1, built:** a project's material library (`modelling.json`'s
    `"materials"`) and `tools/modelling/materials.py`, which reads every
    bake and optimize back (each glTF material named from the library in
    its extras, its ORM's metal and roughness where its triangles lie, its
    colour's luminance, its clearcoat, sheen, see-through and glow) and
    has `Judge` refuse what is off it; the place steps keep the names.
  - **M2, built:** shading by material: a part's own coat (glTF's
    clearcoat, or a library's name) in place of the scene's, which is held
    off rough parts; every coat's and metal's Fresnel held to its roughness;
    a soft sheen; metals' reflections blurred by their roughness; glass
    reflecting 2.5 times its Fresnel share; a micro detail relief; a game's
    MeshRenderer's `coat`, `sheen` and `detail` fields. Module ABI 218 (master took 217 for E123 meanwhile).
  - **M3, done:** Sands' two vehicles baked again on its library and
    passed by its user; a bake re-checked against a changed library, and
    a vehicle piece's material names kept through its place.
  - Next, on the user's word: the other models (M4).

- **E123 The floor in relief (2026-12-19; branch `elegant-hofstadter-f710d5`;
  Sands' G115).** Sands' user, of a stylised octagon paving made as a
  Substance material (a height, then the material, then a sphere in relief):
  "bu tarz bi şey yapsak", then of the paving in the game: "kalite çok kötü.
  burdaki gibi hoş, kaliteli, lezzetli gözükmeli. gerekiyorsa motor update'i
  de yapalibilirz". The bare floor was drawn level with a normal map alone:
  no joint hid behind a stone, no stone shaded its joint, and the scene's
  occlusion and contact shadows, reading depth, could not see it.
  - A ground layer's look gains `floorReliefMetres` (0 none, to 0.5),
    `floorReliefReachMetres` (20), `floorReliefShadow` (1) and
    `floorReliefOcclusion` (0.5), in its Inspector's "Floor relief" group.
    The height is the blue of the floor's metal-roughness map (BC5 keeps
    green and blue; the floor has no metal), 1 a stone's top at the floor's
    level.
  - The object program, for a heightfield under a layer: the eye's ray
    marched down through that height, 10 to 32 steps by how flat it lies,
    the crossing halved down five times between the last two, and the floor's images read
    there (the derivatives the floor's own, so no seam); the sun's ray
    from the crossing up through it in 16 steps, softened toward the top,
    taking the sun on the bare floor; the fill taken by how deep the
    crossing lay. How the images move a metre across the level floor comes
    from the position's and the coordinates' derivatives, so no tangent is
    kept. Faded out from three fifths of the reach; the road and the
    layer's cover take none of it.
  - **b** The floor's own light: `floorFill` and `floorSun` (1 each, 0 to 4),
    its share of the scene's fill and of its sun on the bare floor alone, so
    it may stand in a harder light than the calm scene round it.
  - Module ABI 216 to 217 (GroundLayerLook grew).

- **E125 The floor's variety (2026-12-19; branch `claude/floor-variety`;
  Sands' G121).** Sands' user, of its paving: "güzel, şimdi daha da nasıl
  çeşitlendiririz, çok tek düze duruyor şuanda?", and of the ways drawn,
  "A-B-D-F-M bunları uygulayabiliriz, doğal bir şekilde". A floor laid of
  one image is the same every tile: here every stone is told by where it
  lies in the world, so nothing repeats.
  - **a Each stone its own, and patches.** Look fields in the Inspector's
    "Floor variety": `floorStones` (stones across one tile of the floor's
    image, 0 none) and `floorCornerStone` (the reach of a smaller stone at
    each one's corner, a share of a stone's width); `floorStoneTone` (each
    stone lighter or darker and a little warmer or cooler by a hash of its
    place), `floorStoneSink` (each stone lower than its image has it, by
    the hash's square: most hardly, a few plainly; in the relief's march,
    its shadow and its fill), `floorNewStones` and `floorNewStoneTone` (a
    share of them paler, laid later); `floorPatchMetres` and
    `floorPatchTone` (the floor paler and greyer or deeper in patches of
    value noise over the world).
  - **b What the layer left.** `floorLeftColor`, `floorLeftInJoints`,
    `floorLeftLevel`, `floorLeftMetres`, `floorLeftDust`: in drifts of
    value noise the layer still lies in the floor's joints up to a level,
    which the relief's height is not allowed under (so the joint is
    shallower, shades less and takes more fill), level and matte there;
    and a dust of it over the stones in drifts of its own, thicker toward
    their edges.
  - The object program gains two functions before its main
    (`GroundLayerFloorStone`, `GroundLayerFloorHeight`, in a literal of
    their own) and the colour's part in another; the relief reads its
    height through the second. Module ABI 217 to 218 (GroundLayerLook
    grew).
  - **c Special stones (2026-12-20).** Sands' user, of a seal stone and
    a drain cover designed as models: "evet, zemin oturumuna ilet, doku
    yoluyla yapalım". The floor's image holds them side by side along
    one of its rows of stones: `floorSpecialKinds` of them from stone
    `floorSpecialColumn` of row `floorSpecialRow` (counted in the
    image's coordinates, up from the picture's bottom). A stone picked
    by a hash of its place, `floorSpecialStones` of them, is read from
    one of them; a stone the image has as one but not picked, from a
    plain stone three over and three along; a corner stone where it
    lies. `GroundLayerFloorRead` gives where the images are read, and
    the colour, the normal map, the roughness and the relief's height
    read there, while a stone is still told by where it lies; no new
    image and no new memory. Module ABI 219: master's E124 had taken
    218 meanwhile.
  - To come with Sands' stages d and e, if the engine is where they
    belong: channels, things lying on the floor.

**E12a — The player joins Steam (landed).** The first of E12, for
Sands' roadmap item "Steamworks SDK oyuna
bağlı" (2026-12-21, the user's "Evet, başla" to the SDK and the service).

- **What.** A game names its Steam app in its manifest, `"steamAppId"`.
  Its player (`src/Player/SteamPlatform`) opens Steam's own
  `steam_api64.dll` from beside its `.exe` and calls Steam's flat C
  functions found by name (`SteamAPI_RestartAppIfNecessary`,
  `SteamAPI_InitFlat`, `SteamAPI_RunCallbacks`, `SteamAPI_Shutdown`), so
  no SDK header or import library is needed to build, and nothing changes
  for a game that names no app or a machine without Steam: the log says
  why (`[Steam]`). A shipping player started outside Steam asks Steam to
  start it and ends; a development one never does (run_export starts it)
  and tells Steam its app by `SteamAppId`/`SteamGameId`, as a
  `steam_appid.txt` would. Callbacks run once a frame, the splash's
  included; Steam is let go of after the game has saved. No ABI change: a
  game module asks nothing of Steam yet (achievements, cloud and lobbies
  are the next parts, and will).
- **The library.** The Steamworks SDK is not in the repository (Valve's
  agreement, coop.md G12f). The Windows build copies
  `redistributable_bin/win64/steam_api64.dll` beside the player from the
  SDK that `GHOST_STEAMWORKS_SDK`, `STEAMWORKS_SDK` or the newest
  `C:/tools/steamworks_sdk_*/sdk` gives (SDK 1.65 on this PC); the editor
  carries the player's folder whole. An export keeps it only for a project
  that names a Steam app, and refuses one from an editor built without it.
  `THIRD_PARTY_NOTICES.txt` 16. The editor's manifest save keeps
  `steamAppId` (it writes back only the keys it knows).
- **Verified (2026-12-21):** the engine worktree built (GE 1321 - Dev
  (ekranda-alan-olusmas-c898be)), configure saying "Carrying Steam's library
  beside the player, from C:/tools/steamworks_sdk_165/sdk"; Sands opened
  and built in it kept `steamAppId` in its manifest; its development
  export carries `steam_api64.dll`. Run with no Steam client: "[Steam]
  Could not connect ... Steam is probably not running", the game ran and
  quit with exit code 0. Run with Steam open: "[Steam] Connected to Steam
  for app 4835480", at quit "[Steam] Let go of Steam" and exit code 0; the
  user saw Steam's overlay open on Shift+Tab and "playing" in Steam
  ("katman açıldı, oynuyor görünüyor"). Merged into master 2026-12-21
  (GE 1323). The shipping export, uploaded as BuildID 27556233 and set
  live on Sands' default branch, was started from Steam (the overlay,
  "playing") and its .exe opened by hand was started again by Steam; the
  user: "İkisi de çalıştı". Steam then counted five minutes played.

## Acceptance

- Every item is generic: nothing in the engine names Sands.
- Each item meets its own numbers.
- After every item, Cities compiles and the docs are true.

## Risks

- **R2 The engine work is large** (E1–E14). Mitigation: it is phased behind
  the game's need, and every item is generic and measured.
- **R3 The terrain's scale** (texture memory, uploads). Mitigation: the
  game's P1 spike measures both before E3 is written.
- **R5 Windows was not verified from build 266 to 1015.** Mitigation: E11
  comes before any Windows promise. Re-verified 2026-11-04 at build 1016
  (windows-recheck.md); the release packaging is still E11's.
- **R6 The macOS 26 floor** narrows the Mac audience (the game's Q5).

## Out of scope

- Tracing the terrain (D6).
- Replication and any other game logic: the engine gives the transport,
  and the game builds on it.
- Behaviours reading mouse look (`GhostBehaviour.h`), until a behaviour
  needs it.

## Log

### Status until 2026-11-15

> **Status: P4 started (2026-10-30): E10, the player's window, landed
> (module ABI 88)** at the game's "P4'e geç", with D17 (a shipped game opens
> borderless over its display). E9 is met for Turkish (BendGUI has drawn it
> since `6d25484b`); its other scripts wait for P8. E8, audio on
> miniaudio's engine, landed after the game's G9 (module ABI 92). E15, a
> floor under the camera's meter, came out of the game's G11 (module ABI
> 93), and E16, wind ripples on a ground layer, out of its G10c (module ABI
> 94). E18, a cheaper sun shadow and switches to measure a raster frame
> with, came out of P3's frame target (no ABI change). E17 fixed key presses a game lost or saw twice on frames of two
> substeps or none (found testing the game's admin form, 2026-10-31). E11a, Windows exports from a Mac, was pulled forward from P6 at the
> user's word (2026-10-31): the Mac editor cross-builds the Windows player
> and a game's DLL with clang-cl, and Sands exported for Windows ran on the
> user's Windows PC ("It works"). E19, ground that changes at 10 cm and
> marks on a ground layer, is planned for the game's G13, deep sand
> (2026-10-31, its D59-D62): E19a, a heightfield's detail at 10 cm near the
> camera, landed at the game's "Start E19a" (module ABI 95); E19b, marks
> on a ground layer, landed at the game's "Start E19b" (module ABI 96): a
> 4 cm grid of its own near the camera where the ground was disturbed,
> drawn as fresh sand. E19c, the picture of it (each sun cascade at the
> levels drawn, kept grids) and a frame no longer held up by its GPU
> timing, landed with the game's G13d (module ABI 97). E19 is done. E19d,
> walls cut in a ground layer drawn as the layer, came out of the game's
> G13h (module ABI 98), and E19e, a layer's marks pressed, out of its G16,
> the vehicles' tracks (module ABI 99). E21, a frame's cascades handed to
> the GPU before its colour pass is set up, came out of the game's G13j and
> met P3's frame target with digging under way (no ABI change). E22, a
> heightfield's detail drawn at its own spacing, its heights by Catmull-Rom
> and its light a pixel at a time, came out of the game's G18, the sand's
> gradient flow (its D104; no ABI change), and holds P3's frame target with
> every switch on: a p95 of 14.5-14.8 ms, measured the day after it landed.
> E23, a job system in the runtime, is planned behind the game's G20d gate
> (its D110, 2026-11-03: the game's step is made order-free first, and a
> pool comes as the runtime's one JobService when a measured number asks),
> and E24, a player's frames untimed unless measuring, is next. E26, a
> loop's volume gliding over 10 ms so a level set every frame does not
> click, came out of the game's G18b-3 (no ABI change); E25, a detail
> chunk's bounds from its changed rectangles, waits behind a number. E27, a
> camera's look and the light's colours, came out of the game's G21a, the
> desert's look (its D113-D114; module ABI 100), E28, a stylised
> light (cel bands, fill strength, a rim), out of its G21b, the candy look
> (its D115; module ABI 101), and E29, a scene's ambient occlusion (soft
> shadows under and round what stands on the ground), out of its G21d
> (module ABI 102), all made on branch `look` and merged into master on
> 2026-11-04 at the user's "Merge to master". E30, the shadows' own sun
> and the sky in what is painted, came on master out of the game's G21h
> (its D134; module ABI 103), and E31, AgX's brightness in the light's own
> colour, out of its G21i (its D135; module ABI 104), and E32, the
> occlusion taking the fill's light and not the sun's, out of its G21j
> (its D141; no ABI change), and E33, a stylised horizon for the
> physical sky, out of its G21k (its D142; module ABI 105), and E34, the
> ground layer's own light (a softer slope, a sheen, glints), out of its
> G21n (its D147; module ABI 106), and E35, a haze over distance and a
> layer of clouds with their shadows, out of its G21o (its D149; module
> ABI 107), and E36, the ground layer's detail at every distance (a
> second set of ripples, smooth slip faces, patches, streaks and a floor
> colour), out of its G21p (its D150; module ABI 108), and E37, soft
> particles a game keeps as data, a puff batch, out of its G21q (its
> D151; module ABI 109), and E38, a pass over the finished Game view (the
> camera's bloom in a raster frame and the heat's shimmer), out of its
> G21r (its D152; module ABI 110), and E39, the ground layer's shade
> light (a face's turn from the sun counted apart from its turn toward
> it), out of its G26 (its D153; module ABI 111), and E40, a
> heightfield's slope read half a sample either way where it is lit, so
> a brink is a line, out of its G29 (its D162; no ABI change). E44, a
> painted sky, clouds drawn as a picture's and a tint over distance, came
> out of its G34 (its D180; module ABI 125) on branch `stylized-sky`, and
> E43, the heat's mirage (far flats that mirror the sky by the horizon, in
> patches), out of its G21s (its D181; module ABI 126) on branch
> `mirage`, made side by side; both were merged into master on
> 2026-11-10. E46, a sky's stars, came out of the same G34 (its D184;
> module ABI 127) on branch `night-sky`, and was merged into master on
> 2026-11-10 as well. E45, rain (puffs drawn as streaks, and a ground
> layer that wets), came out of its G36 (its D189, a light drizzle now and
> then) on branch `drizzle`, and was merged into master on 2026-11-10
> with module ABI 128, one past E46's, since both had raised it from 125.
> E48, the ground layer's ripples drawn anew (winding, forking, dense in
> some places and sparse in others, gone past a slope, standing up as
> soft swells and drawn by their shade), came out of its G21t (its
> D188) on branch `ripples`, and was merged into master on 2026-11-10
> with module ABI 129, one past E45's, since both had raised it from
> 127; E45's drying reads E48's ripples since. E49, a heightfield's
> coarser levels reading the
> detail spread over their quads, so a cut's wall casts no teeth under a
> low light, came of the user's "kumun gölgeleri tırtıklı gözüküyor,
> neden?" on branch `low-light`, and was merged into master on 2026-11-10
> with module ABI 131, one past E47's, since both had raised it from 129.
> E50, the clouds drawn long (`stretch` along `stretchAlong`, `bend`)
> and as cloud is (`thickness`, `wisps`: seen through where thin, lit
> through their depth, frayed), came out of the game's D192 on branch
> `toy-clouds`, and was merged into master on 2026-11-10 with module
> ABI 132. E51, clouds as a volume marched by rays (`"model":
> "volumetric"`, `CloudVolume`), came out of the game's D195 on branch
> `volume-clouds`, and was merged into master on 2026-11-10 with module
> ABI 133; not yet run on a Mac. E52, a ground layer that stands on
> level ground (`standsOnLevelGround`: the layer is all of the ground
> drawn above where it begins, and the bare ground is lit level), came of
> the user's "zemin kuma doğru yükselti yapıyor" on branch `sand-foot`,
> and was merged into master on 2026-11-12 with module ABI 134 (build
> 1129); not yet run on a Mac. E53, a game's gizmos (`IGame::DrawGizmos`,
> the top bar's Gizmos button, `set_gizmos`), came of the user's "kumları
> gizmos olarak çizdirebilir misin" on branch `gizmos` with module ABI
> 135 (build 1131); not merged, not yet run on a Mac. E54, a ground layer
> that is dry to the eye (a roughness at the size of a pixel, lit, with a
> faint speckle; ripples whose crests are edges; fresh sand in lumps),
> came of the user's "kumlar fazla oyuncaksı, balçık gibi hissettiriyor"
> on branch `dry-sand`, with the game's D209, and was merged into master
> with E56 on 2026-11-13 (module ABI 138, build 1146); not run on a Mac.
> E55, lines
> painted
> on a ground layer between the cells of a grid of their own (dashed, a
> dot at each corner; `GroundLinesSpec`, `GroundLayer::SetLines`), came of
> the user's "oyunda section'ları böyle gösterebilir miyiz?" and "Motorda
> çiz" on branch `plot-lines` with module ABI 136 (build 1134); not
> merged, not yet run on a Mac; the same day the user had them stand over
> the ground, and the game now draws that itself, as 2D sprites a puff
> system draws `crisp`, lit by its own `glow` and lying `flat`, the
> layer's lines their soft shadows (`softMetres`, `roundDashes`). E56, a
> ground layer whose grain runs down a face where the game says it slides
> (`GroundLayer::SetFlow`, `flow*`) and puff systems whose puffs are bits
> of the ground (`"solid"`), came of the user's look at E54 in a dig ("bir
> texture aşağı doğru eziliyormuş gibi ... yamaçlara kum akması shader'ı")
> on branch `dry-sand`, and was merged into master on 2026-11-13 at their
> "şimdilik iyi gibi, master'a birleştirelim. ama sonra tekrar
> iyileştirmemiz gerekicek" (build 1146); not run on a Mac. E54 and E56
> took module ABI 136 and 137 on their branch while `plot-lines` took 136
> on its own and reached master first, so master with all three is 138,
> and E56 was E55 on its branch until then.
>
> **P2 started (2026-10-30): E3a, the removable ground layer,
> landed (module ABI 78).** The game's P1 gate passed at the user's word
> ("güzel gayet iyi. P2'ye geçelim"), and the game draws its sand with E3a.
> Before it: E2 is `5883a2cd` (module ABI 75); E1a (mouse look) is
> `ad5e2a0d` (module ABI 76), with a fix for held runs in `9cfa2a5e`
> (module ABI 77); E2b (the module's `-O2`) is `58919274`. All are verified
> on the dev Mac; see each item for what was not exercised. Next, on the
> user's go-ahead: the rest of P2 (E5, E4, E6, then E3b; see P2's order).
> E5 landed at the user's word ("E5'e geç"): E5a, culling and the name
> index (module ABI 79), and E5b, shadows to 100 m (module ABI 80). E4,
> instance batches, landed at "E4'e geç" (module ABI 81), and E4b, their
> levels of detail and draw distance, at "Önce E4b (LOD)" (module ABI 82).
> E6, a sun that moves, landed at "E6'ya geç" (module ABI 83). E3b landed
> at "E3b'ye geç" in two steps: the heightfield (module ABI 84) and the big
> layer, E3c (module ABI 85), which met E3's 2 × 2 km acceptance. P2's
> engine items are all in. E3d (module ABI 86), a layer's changes kept
> apart within a chunk, came out of the game's G5 (300 robots), and E5c,
> the ground drawn last and an object program that never discards, out of
> G6 (belts and crates). P3's E7, saves that belong to a game, landed at
> "Start E7" with D13-D16 (module ABI 87).
> It was worked on branch `sands`, in the worktree
> `../project-engine-sands`, until 2026-10-31, when that branch was merged
> into master through E15 (build 890) and deleted with its worktree. The
> engine's work for the game goes on on master.
>
> This plan holds only what the engine gains, and every item is generic.
> The game itself (its design, decisions D1–D14 and milestones) is in its
> own repository, `ghost-engine-workspace/debug-data/projects/project-sands/`,
> at `.claude/plans/sands.md`. It was split that way on 2026-10-30 at the
> user's word ("engine'la ilgili geliştirmeleri engine tarafına; oyunla
> ilgili olanları oyun tarafına"). Before the split this file was
> `sands-game.md` (`9065c2bf`).

### 2026-11-17

E57, a ground layer's round edge and its lip (`lipMetres`: the edge read
smooth off the layer's texels, their stairs straightened, the ground under
it drawn to it in the picture and in the sun's depth pass, and a lip lit by
its own slope), came of the user's "kumlar böyle köşeli gözüküyor ...
kumun zemin ile birleşimine bir dudak payı koysak güzel olur" on branch
`claude/sand-texture-ground-edge-b8b28f`, with the game's D215 and G43:
module ABI 141, built at 1214's number; not merged, not run on a Mac.

E58, a heightfield's fine window, was begun on the same branch for the
game's G44 and D216 (free scraping: a hand tool's cut on cells of 2.5 cm,
drawn as ground with a bank), and laid out in nine stages (E58's
entry), walked one at a time at the user's "kalan aşamaları güzelce
plana dökelim, ve sonrasında plandan aşama aşama yürüyelim". Its stage
E0 is built and waits for its review and its commit: `get_state`'s
`game.render.heightfield` counts the nodes and triangles a frame drew of a
heightfield's ground, in the picture and in each cascade; the driver's
five texture limits are logged at start-up; a program that does not
compile or link is logged whole and named in `game.render.failedPrograms`,
the object program by `SceneRenderer` too; `GroundLayerStraight.cpp`
optimises itself under cl.exe by two pragmas (2.5 ms a chunk to 1.6); and
six held scenes were shot on E57's build as the baseline every later stage
is set against, E0's build equal to it to the bit. No ABI change; not
merged, not run on a Mac.

### 2026-11-18

E58's stage E0 landed on its branch, the first of nine: what the paragraph
above says it builds, read by three reviewers (against its spec, to break
it, against the house's rules) and mended by their fifteen findings, none
of them serious; the mend was then read once more, and two of its
claims put right; and a verifier built the tree anew and ran every gate
again before the commit. The mend: the words say what `failedPrograms`
holds (every program `GLProgram` links and every stage it compiles, not
`SkinningPass`'s own link) and where the limits are read (the log's head:
`read_log` keeps 4,000 lines); a label leaves the list when `LinkProgram`
makes its program again whole; BUILD.md counts the four files optimised in
every build; and E58's entry says once that Cities is no gate of it, what
the six pictures do not see, and what was found on the way and left as
work of its own (`SkinningPass`'s link, the eight older checks of a
program's name against 0, `set_window_size`'s 31 points on Windows). And
one thing more than a mend: on this driver a link that succeeds does not
say a stage is within its texture units, so `GLProgram` now counts the
textures each program reads, its two stages together
(`game.render.samplers`: the object program sixteen, the sun's depth
program six, of twenty-five programs none over the object program's), and
logs one that reads more than the sixteen GL 3.3 promises a stage; every
engine stage after it is held to its count. E1 is next, on the user's
go-ahead. No ABI change; not merged, not run on a Mac.

E58's stage E1 landed on its branch the same day, the second of nine: a
ground layer's chunk table and its marks' table, two textures on two
units, are one `RG16UI` texture on unit 13, a chunk's entry its first
number and its marks' slot the second, so that the object program reads
fifteen textures and none on unit 4, which E4's window takes. Nothing is
drawn differently: the six scenes are E0's to the bit, and of what is
counted at them the object program's samplers alone differ
(`game.render.samplers`: fifteen, the sun's depth program's six); and a
copy made anew from a layer that already holds cut chunks, marks and
pressed tracks, which no scene does, draws the same picture too (a check
that is not committed). Its three reviewers (against its spec, to break
it, against the house's rules) had five findings on three things, none
of them serious; the mend put the first right and wrote the other two
down. A comment said of unit 4 what holds only until E4. Three
sentences, one in SCENE-OBJECTS.md and two in the code's comments, call
the object program's texture units all taken: they are left as they are
until E4, which reads each again. And a fault of the Windows build older
than E58 was found in the stage's own bundle and left as work of its
own: a player the editor's bundle carries keeps the runtime of the last
build that linked that player, so the bundle the stage's gates first ran
in held one player's runtime from E0 and the other's from a build that
is not committed. The mended tree was built with both players linked
again and every gate run on that build. Its verifier made the check that
is not committed again on the mended tree (the units as the driver
answers them, a copy made anew: both as before), then built the tree
once more and ran every gate again before the commit. E2 is next, on the
user's go-ahead. No ABI change; not merged, not run on a Mac.

E58's stage E2, the third of nine, was built, reviewed and mended the
same day, and landed the day after (below): the patch that draws a
heightfield's node holds its indices a sixteenth of the grid after
another, the four of a quarter together, so that a node is drawn whole,
a quarter or a sixteenth at a time, and
`SplitHeightfieldNodes` leaves a node of the detail's own level as the
quarters and sixteenths of it that hold no fine node. Nothing makes a
fine node or calls the split before E4, so an opaque heightfield is
drawn as it was: the six scenes are E1's to the bit, and every number
counted at them the same, the triangles as E0 counted them. Two checks
that are not committed stand in for what E4 will do and for what a
frame's time could not say that evening, the machine being in use. A
node split by made-up lists of fine nodes into sixteen sixteenths, four
quarters, or three quarters and four sixteenths is the same picture to
the bit with fifteen, three and six nodes more and the same triangles,
in the picture and in the first cascade, seen whole from above; with a
sixteenth left out there is a hole in its place. And E1's order of the
indices against E2's, timed in turn in one process, costs a frame the
same: the medians of their differences lie within 0.05 ms on the GPU and
0.12 on the CPU, inside the pairs' own spread. Its three reviewers
(against its spec, to break it, against the house's rules) had seven
findings, one of them serious, and the mend took all seven. A part of a
split node was left out of a pass by a box that stopped at its square,
while the part, like every node since E22, draws half a detail sample
past it: from the eye on the ground the node under the eye, split, left
as many as 23,423 pixels undrawn along the picture's rim for a few
centimetres of walking, and three of 80 poses drawn from a seed left
some. A part's box now reaches as far as the part draws, and the same
walk, the same 80 poses and 120 more are the whole node's picture to the
bit. The same reading found that fault in today's game, with nothing
split, where the builder had read it and not seen it: a node's own box
stops at its square too, and at the pose the review gives a band of
ground along the picture's bottom goes undrawn for three centimetres of
walking. That one is older than E58 and is left as work of its own,
since a node's box also chooses its level. The rest were names, comments
and these words. The mended tree was built with both players linked
again and every gate run on that build.

### 2026-11-19

E58's stage E2 landed on its branch, the third of nine, after its mend
was read by other eyes and mended once more. The first mend had made a
part's box reach what the part draws along X and Z and left its heights
the node's, which are one level 0 node's (in Sands a chunk's): a part on
that node's side stands its last column or row on the next node's
ground, and with a bank just past the side it would be left out of a
pass by its box while the bank's foot is in the picture, where the node,
whole, drew it. Nothing splits before E4, and the test ground's chunks
are tall, so it was seen in models alone: over level ground with a bank
of 30 cm just past a level 0 node's side, one pose in 85 of those that
look across the side left ground undrawn, 15,126 pixels at the most;
over dunes one pose in 100,000. A part's heights are now its node's
joined with those of every level 0 node it is drawn from, those a
sliding point reads its height from among them, and the models, the
harness that holds the split to its rule and the made-up split in the
engine find nothing undrawn. A node's own box has the same gap, older
than E58, and stays with the work named under *Left*. The tree, mended
twice, was built with both players linked again and every gate run on
that build. Its verifier made the check that is not committed and the
three programs on the CPU again on the tree as it stands (all as
before), then built the tree once more and ran every gate again before
the commit. E3 is next, on the user's go-ahead. No ABI change; not
merged, not run on a Mac.

E58's stage E3 landed on its branch the same day, the fourth of nine and
the module ABI's one step (142): a heightfield's fine window on the CPU.
`HeightfieldSpec` has the window's three fields and a `HeightfieldBank`
shapes its ground; the fine samples lie over the world as a torus that
follows the camera 64 samples at a time without a sample moving; a game
writes sixteen heights and a share a detail sample, and what that
changes is noted a box a square for a renderer to bake, in a file that
optimises itself under cl.exe as E0's does; `HeightAt` answers the
banked ground. Nothing draws the window yet, so the six scenes are E2's
to the bit and every number counted at them the same; Sands' copy builds
against 142 and plays. What holds the stage is a scratch program beside
the tree, 356 checks on the engine's own two files under the Debug
tree's flags and the Release tree's: the build spec's table and the
bank's numbers, the torus, a tile's counts through 47 scrolls along a
swept line, when a share is drawn, `HeightAt` within 3.3 micrometres of
the two triangles and to the bit where nothing fine is near. Walked at
random against a model, with the renderer's part done as E4 will do it,
it found the one place where the spec's words were wrong for the code as
built: a share on the heightfield's side was baked across the torus'
seam while the window ended there, and never again when the window
reached past the heightfield, so the bake reads a sample the window does
not hold as none. The stage's three reviews then found eight things, one
of them serious and of the same place: with that none, ground with a
share on the heightfield's own outermost samples was baked at half its
height on the side, and `HeightAt` stood 1.5 m under level ground at 6 m
there, where Sands' walker can reach. A sample past the heightfield's
side is now the nearest one on it, to the bake, to `HeightAt` and in the
texels kept two samples out for E6's pixel, a parting from the build
spec's 4.2 and 4.5 that the plan's entry lays before the lead; a
forgotten sample has no height and a new copy starts the kept levels
from none, so that a texture made anew is the bake of the window's state
level for level; the header's comments are the spec's, with one
paragraph that goes with E7. A first mend of those findings was cut off
by a server error in the middle of its gates; a second took it up, kept
its code but for the texels past the side, which the first had made
none, and ran every gate again. Over 78 walks the texture kept by what
was noted is the bake of all of it made anew, and of 58 faults put into
the file on purpose the program saw 57, the other being no fault. Its
verifier ran that program again, and a probe of its own written from the
build spec (292 checks, none wrong), then built the tree once more and
ran every gate again before the commit. E4, which draws the window, is
the engine's next, after the game's G0 and G1 and on the user's
go-ahead. Not merged, not run on a Mac.

E58's stage E4 was built on its branch on 2026-11-20, the fifth of nine
and the first that draws the window: the window's texture on unit 4,
sent a changed rectangle at a time; its tiles that hold a share, near
the camera and in its view, drawn as nodes of 2.5 cm quads in a
sixteenth's place of the detail's own level, into the picture and the
sun's first cascade; the vertex stage of the build spec to the byte;
`set_raster_debug`'s `heightfieldFine` and `heightfieldFineRepeats`, and
eight counts under `game.render.heightfield.fine`. The pixels do not
read the window yet. Its first engineer built it and was cut off by the
account's limit before its last run of the gates; a second took the tree
over as it stood, read the whole of it against the build spec, changed
no line of the code, and ran every gate on the build of that tree: with
the switch off ten held scenes of the game are E3's build's to the bit,
with it on the eight with no share are too, and with the game's demo
laid the fine nodes are 9, 8 and 8 at three places, none in the later
cascades, with no hole in 480 pictures of two walks, the rim of a share
on a face of 22 degrees within a millimetre of the Core's surface, and
the bank's shadow on a groove's floor where the detail's ground cast in
their place shadows nearly half of it at 13:00. The object program reads
sixteen textures again. One bar of the build spec does not hold as
written and is named in the entry: the first cascade casts fine nodes
that the picture culls. Three reviews then found thirteen things, four
of them major and all four in what the gates had shown and not in what
was drawn: every gate had run on ground nobody had cut, where a tile's
box is its 32 m node's span and not its own; the walks had gone through
the Scene view's camera on the ground that the game had no stage
camera, which it has; the points a fine node draws had been read
nowhere; and the bar above has no ruling. The mend ran the counts, the
circle, the holes and the walks again with the demo on chunks that keep
detail and in the Game view through `game_stage`, read the points back
from the GPU in a scratch program against `HeightAt`, and changed the
code in small things only: the nodes' reach is held to a reach a game
has lowered, and is never none also where no node is chosen; the
repeats' bound is one constant; comments and three documents say what
is so. A recheck of the mend found the code as it should be and three
things in the words, of which one was the plan's: when the reach starts
at its target is said here as the code has it. The bar was left to its
author. Its verifier then built the tree once more and ran every gate
again on that build before the commit, with the mend's numbers; the bar
was committed as it stood, named, and was ruled the same day, after the
commit: the build spec's sentence gives and the code stands, the bar
being the first cascade's fine nodes at most the nodes chosen, those at
most 80, the later cascades' none. E5, the far reading, was the
engine's next, on the user's go-ahead. No ABI change; not merged, not
run on a Mac.

E58's stage E5, the far reading, was built on its branch on 2026-11-21,
the sixth of nine and the first whose pixels read the window: one read
of its texture between its levels while the window holds a share, for
how much of the pixel is fine ground and how much of that stands over
the bank's foot, weighed down to none between eight tenths of the
window's reach and all of it; a ground layer that stands on level ground
is cut by that, E57's texels left unread where a pixel is all fine. So a
groove a hand cuts is bare floor from any distance inside the window and
not only where a fine node draws it. The code is the build spec's
fragment stage as far as this stage goes (the spread and the layer's
cut), in the object program's fragment source alone. On the build of the
tree: with the switch off fourteen held scenes of the game are E4's
build's to the bit; with it on the twelve in which the fine ground bares
nothing are too, and the demo on the field office's pad differs in the
grooves' edges alone; the counts and the samplers are E4's. Through the
game's stage camera the demo's grooves are the floor's colour from 3, 6
and 10 m and half faded at 20 m, with nothing round them, and walked
back to 30 m they fade between 17.8 and 22.2 m with no step. Near the
camera an edge is softer than E4's until E6. Its review (three readers;
two findings major, one matter: the gate on E57's thin shape beside a
share was not shown) was mended the same day in words, one comment and
one measure more: with no fine node drawn and lone cells of the Core's
sand cut beside the demo's shares, the lines that take the thin shape
away were seen to run and to reach half a cell, and the rim's pixels
under a low sun were shown to be E4's nodes' alone; the clause as the
build spec means it, a share that follows the Core's cut, waits for the
game's G2 and the lead's word, as do the bar at 20 m and none past the
heightfield's own side. A recheck found the stage's line in the list
saying that gate was G2's already, on the lead's word, which is not
given yet, and it was reworded. E4's bar on the first cascade's fine
nodes, ruled on 2026-11-20, is worded as ruled in E4's entry. Its
verifier then built the tree once more and ran every gate again on that
build before the commit, with the mend's numbers; one held scene came a
pixel out once, in the game's HUD, and not in six set-ups more. E6, the
exact reading, the ray and the bank's light, is the engine's next, on
the user's go-ahead. No ABI change; not merged, not run on a Mac.

E58's stage E6, the exact reading, the view ray and the bank's light,
was built on its branch on 2026-11-21, the seventh of nine: near the
camera a pixel reads the sixteen fine samples round it, follows its view
ray to the banked ground where a bank is near, and is cut, turned and
shaded by what it meets, and under a layer on level ground a bank is
that layer's lip to the light. The code is the build spec's but in one
place, the build spec's own remedy: the four filtered reads it stepped
the ray by came out up to 0.24 mm off the spline on this machine's
driver, where it asked under 0.1, so each step reads the sixteen
samples. Its pictures were measured against the demo's ground worked out
again exactly and a view ray cast onto it: the foot line within half a
pixel, the near edge within 1.1 px from the toy's two eyes where with
the ray not followed it saws by up to 2.6, a groove across the view
straight within a pixel as the reading changes, though drawn pale where
it fades, a bank's light held to the sand beside it; the scenes with no
share and the far demo are E5's to the bit and every count is E5's. What
it left is in its entry: a groove past the exact reading painted where
the mesh is and, where the reading fades, drawn pale, the exact reading
and the far one each in part, a bar of 1.3 on a bank's light that the
pixels cannot reach with the hold or without it, the march's reach of
four samples falling short where no fine node is drawn, a shaded bank's
tufts where the demo leaves no fresh sand. Its review (three readers;
thirteen findings, four of them major on two matters: the build spec's
gate on the low eye's floor along a 30 degree groove, "steady within a
pixel along it", fails read as a range, and the words had it held; and a
groove across the view was read straight past 5 m by its band's middle
alone and walked with the march on alone) was mended the same day in
words, two comments in the shader and measures more: that gate is a
parting from the build spec left to the lead's ruling; a groove across
the view is also read by its far foot as drawn past 5 m, and walked with
the march off as well; the bank's hold, taken off, is seen to move the
pixels it holds; the march's short reach was seen with no fine node
drawn and is named; one picture more runs away from 5.5 m; E5's words on
what waited for the lead's word say what was ruled on 2026-11-21; and
every gate ran again on the mended build, with the builder's numbers. A
recheck found two things the words still had wrong. Walking toward a
groove across the view, from about 4.8 to 5.6 m, the march on draws its
floor at half to four fifths of its colour: F1 mixes the exact reading,
at the true place, with the far one, where the mesh is 3 px higher, by
the exact reading's weight, so each is drawn in part (with the march off
the two coincide and it is whole); the mend had called it one walked
frame and read a far foot there that is the mixed band's contour. And
a_far's pixel in the HUD, with the switch off apart in the chain's shot
and in both shots after it, which by the ruling on a held scene that
differs is a gate failed, had been counted passed on a later 0. Both
were mended in words the same day: the pale groove measured (the palest
pixel within 0.06 of the larger of the two weights F1 gives), named and
left to the lead's ruling with the build spec's foot line not read from
5.2 to 5.6 m, a_far stated as ruled, and its pixel's rate on this build,
18 of 33 shots, named for the lead; every gate ran again on the same
build in an editor started anew, each gate's log but the timing pairs'
the same as before. Its verifier built the tree again and ran every
gate on it, each log the same to the byte, and drew the four reads'
debug picture again, which failed its bar again, so the remedy stands.
E7, the fine ground's own shadow, is the engine's next, on the user's
go-ahead. No ABI change; not merged, not run on a Mac.

E58's stage E7, the fine ground's own shadow, was built on its branch on
2026-11-21, the eighth of nine and the last that draws the window: where
a pixel reads the fine ground exactly it steps twelve times toward the
sun over the heights the ground is drawn at, out to 12 cm, and the
lesser of that, times the bank's `shadow`, and the cascades' shadow is
drawn, a cloud's shadow multiplied in after it; and the paragraph in
`Heightfield.h`'s head that said the renderer's half was to come went
with it. The floor beside a bank on the side from the sun is 0.57 to
0.58 of open floor at 15 and 30 degrees; with the shadow left out it is
0.88 and 0.93, the cascades and the occlusion darkening it, and 1.01
only once both are off too; under a cloud's shadow the bank's shadow is
as deep as in the clear; a sun-facing foot, the floor before it and a
face turned from the sun are untouched by it; no acne at 60 degrees,
where no bank casts on the floor; a ridge between two grooves casts one
shadow square to the sun, but 30 degrees off it under a 12 degree sun
the 4 cm ridge's shadow thins at one end and its far edge breaks into
teeth a sample apart, which the build spec's model foresaw and names a
remedy for, the lead's to rule; and the scene's occlusion dims a
groove's floor by 6 to 7 per cent, about as it dims open floor, past the
build spec's 5, and the floor in a bank's shadow by a quarter to a
third, also the lead's. The scenes with no share and the far demo are
E6's to the bit, all sixteen with the shadow left out, every count
E6's. GPU time was measured for the first time on E6's march and on
this stage's shadow: on this GPU, at about 5 ms a frame, the march, the
whole window and the shadow are each within the pairs' own spread. The
review's mend (the lesser taken with the cascades' alone, the bank's
shares held to 0 to 1, the words) changed no gate's picture but under a
cloud; on the build as committed, timed at 5.5 ms a frame, the three
are within the pairs' spread too. The look, the demo beside the approved toy's stills with its named
pictures in the pad, is the user's next. No ABI change; not merged, not
run on a Mac.

2026-11-22 — E58's E7b, the look's first mends, asked for by the user
at the look: where the fine ground read exactly stands steeper than 35
degrees, all of it by 45, a ground layer on it loses its grain's relief
and its ripples, so a bank is no longer drawn in dark streaks down its
fall (the steep class's roughness at the toy's eyes 0.63 to 0.92 of the
level sand's, 1.14 to 2.23 before; on the 20 degree face 0.27 to 0.60,
0.52 to 1.89 before); and a pixel that follows its view ray reads the
ground and the spread at one place, where a ray falling the more
steeply from the mesh as the exact reading's weight falls meets the
ground, so a groove across the view is drawn once where the readings
mix (0.97 to 0.98 of its floor's colour from 4.5 to 6 m, half of it at
5.2 m before). The spec suggested the grain's fade from 35 degrees;
the stage's first run built it, then, since gate 4 as first written
classed M1 as ground over 45 degrees, left it for a fade from 45, none
by 47, held every other bar, and did not commit on gate 4's letter
(six pixels in each of two pad scenes, a level each). The lead ruled
(decisions-2, 92 to 102, amending the spec): the fade is from 35, gate
4's class for M1 is where it is at work and a few lone pixels of a
level near the mends are taken, the groove's width is taken as built,
and the crease's bar is read without the bank's shadow; this
continuation built the fade from 35 and ran every gate again. The
spec's slide back along the view ray itself drew the groove up to 1.5
px wider than the mesh does, the rows that see a far bank reading the
floor under it; its reviews found it, and the steeper ray keeps it
within 0.62 px walked and 0.56 standing, though from 5.2 to 6 m still
wider than either reading it blends, for the user at the look. That
ray fell more steeply by the exact reading's weight at first, which
hardly moved the place where the weight begins to fall, and the band
turned back 0.109 px from 4.4 to 4.6 m, over the amended gate 3's
bar: the third verifier did not commit on it, and the place now
moves in step with the pixel's width, the band running on toward the
mesh's without turning back. Ten
scenes E7's to the bit, the six with the demo near changed only where
the fade is at work or the readings mix, read off a scratch build's
mask of this build's own reach (the first run's mask, named by the
amendment, also paints lip banks over 14 degrees), but three pixels
of demo and of demo_cut by a level, within 1.41 px of it; the
crease along a bank's foot at 10:00 varies by a fifth along it, as
it did on E7's build (E7's shadow), and by 0.063 of its mean with
the bank's shadow 0. The
march's price is still within the pairs' spread. No ABI change; not
merged, not run on a Mac.

2026-11-23 — E58's E8, the numbers and the words, the last of its
stages: no code. With Sands at its C5, where every hand tool's stroke is
cut on the fine cells, the window's price was measured on this machine's
RTX 5080 by `measure_render` with `finish`, which times the GPU's own
work at whatever clock the driver holds: without it this build's frames
read 13 to 16 ms of GPU spread over a low clock and the vsync, and no
pair told anything, as E6 to E7b had found. At 2560 by 1441 in a
development export, the GPU at P0 where it was read, the whole window
costs 1.29 to 1.34 ms of the picture's 6.7 to 6.8 ms on the GPU over the
field office's pad cut in lines with the GPU's memory the export's (three
runs, this worktree's editor at Home), and 1.23 to 2.60 of 7.9 to 11.2
with that editor holding the game behind it (ten runs), where the GPU's
16 GB are over-committed and the higher level came and went between runs
and within one, the picture without the window unmoved; that it is the
window's data moved into the system's memory fits and was not seen. The
march is 0.8 to 0.9 of it, and the one read every heightfield pixel pays
where nothing fine is in view 0.07 to 0.15; the vertex
stage of the 64 fine nodes the cap allows 0.06 to 0.08 ms at 1262 by 710
in the Debug editor (two runs), a node drawn 1.45 to 1.55 microseconds
with its cast (1.2 by the 64 the cap casts); their
choice 0.47 ms of the Debug editor's CPU. Other editors drew on the GPU
beside every run. A vacuum's tick sends at most 18,336 texels over 12
squares, baked in 68 microseconds in the export (73 in the Debug
editor); a walk over ground scraped all over 74,880 a frame, 0.2 to 0.4
ms of bake, and no frame over 33 ms in five walks of six in the export;
a jump onto it the whole window, 44 MB in one frame, 13.8 to 15.4 ms of
bake but once. The walks were taken twice over, by the builder and the
verifier: the verifier's line had one frame of 101 ms, and one walk in
the Debug editor and one in the export were spoiled by the machine. The
bake is 5.53 ns
a texel with its pragmas in the Debug tree, 5.33 at `/O2`, 23.42
without. The counts at other caps and reaches hold section 6's bars, and
at a reach of 7.5 m the cap of 64 binds. The entry gained what the
window is, why a ground layer is cut on the ground's own height and not
the height drawn, why the pixel follows its ray, and its Verified, Not
exercised and Left as it is whole, among them a ridge one fine cell
wide, worked out from the spline (a line of sand to the pixel and floor
to `HeightAt`, which reads the mesh's banked corners: the mend is the
engine's, not built), and section 8's Core's line against the picture's,
a crease rounded in a ring and the bank lit as a lip only under a
level-ground layer; CLAUDE.md's switches name `heightfieldFine` as built
and `heightfieldFineMarch`. Not measured: a weaker GPU, the points a
fine node draws in the engine's own frame, every frame's texels. No ABI
change; not merged, not run on a Mac.

E57 and E58 were merged into master on 2026-11-24: the branch
`claude/sand-texture-ground-edge-b8b28f` at `0d575a68` with origin's
master at `7094a4ff`, the merge made in the branch's worktree and pushed
from it. The one conflict was `GHOST_MODULE_ABI_VERSION`: master took 140
to 141 (meshes and the first sky read off the main thread) and the branch
141 to 142, so the merge takes 143. The editor was built from the merge
at 1220, and Sands built and played in it.

### 2026-11-25: a game's gizmo lines as wide as it asks (E59)

From the user's question whether Sands' cells, drawn five lines side by
side to look wide, could be drawn the cheaper, standard way: on branch
`claude/sand-mechanics-simulation-540775`, `GameGizmos`' lines carry a
width in points and the editor draws each as a band expanded on the
screen in the vertex shader, instanced, its edges smoothed (module ABI
144). Sands' G46 draws its cells 2.5 points wide in one line each:
26,828 lines a frame where it drew 99,132, its CPU cost about 0.8 ms where
it was about 3. Not merged.

### 2026-11-25: a ground layer that reads as dry sand (E62), laid out

From the user's "oyunda kum yeterince kumsu durmuyor, balçık gibi
duruyor", the surface first, toward a picture of the game's own frames
with the sand painted again, which they chose: on branch
`claude/sand-texture-game-2894b5`, E62's four stages (ripples up the
windward faces, ripples as tone far off, a grain in the world, Sands'
tuning) are laid out with Sands' G49. None built.

### 2026-11-25: E62a, slip faces told by their facing

A ground layer's steep faces are smooth only where they look down the
wind when it names `smoothLeeDegrees`, so Sands' windward faces keep
their ripples to the brink. Module ABI 146. Verified in the worktree's
editor with Sands' G49a; not merged.

### 2026-11-25: E62b, ripples too fine to draw drawn as their tone

Where a ground layer's crests close up under two pixels, what they do
to the light on the whole is drawn in their place, so the sand past
them is no paler than the rippled sand before it. Verified in the
worktree's editor with Sands' G49; not merged.

### 2026-11-25: E62c, grains in the world

A ground layer can lay grains on the ground itself, each of a tone of
its own and drawn as their mean under a pixel. E54's grain stays: at a
player's distance only grains of about a centimetre show, and only as
colour. Verified in the worktree's editor with Sands' G49c; not merged.

### 2026-11-25: E62 built

Its last stage, Sands' tuning, needed nothing of the engine. What a, b
and c cost is under the measurement's spread in the worktree's editor.
Not merged; the merge waits for the user's word with Sands' G49.

### 2026-11-26: E62, renumbered at master

Master took E60 (puffs seen through what lies on them) and module ABI
145 the same day, and the render look's branch holds E61, so this
branch's E60 is E62 and its module ABI 146; Sands' G47 is its G49.

### 2026-11-25: colour design with painted textures (E61), laid out

From the user's word that Sands looks too real and dull ("Şuanda fazla
gerçekçi, sıkıcı duruyor"), and their choice of colour design with
painted textures in hot, dusty air: on branch
`claude/game-shader-render-settings-20f937`, E61's five stages (the air
flattening what is far, the light through a ramp, painted clouds, a
painted brush on meshes, and the ground layer after E60, since numbered E62) are laid out
for Sands' G48, none built.

### 2026-11-25: far things flattened (E61a)

The distance tint takes a `flatten` share: by its own curve, the light
and shade of what is far drawn toward a level face's, a cloud's shadow
kept (module ABI 145). Sands' G48 a uses it at 0.6 under its dusty air.

### 2026-11-25: the light through a ramp (E61b)

A `lightRamp` tints the light on a face by its sun's share against
level ground's: three designed hues at the light's own luminance, in
place of the shade's tint, and a share of the sun's highlight kept
(module ABI 146). Sands' G48 b uses a rose-brown shade and a warm turn.

### 2026-11-26: painted clouds (E61c)

A volume of clouds can be painted: its sunlight stepped into a lit and a
shade side, its powdered edges with them, and its erosion drawn long
along the clouds as a brush's strokes, at no fetch more (module ABI
147). Sands' G48 c paints its clouds cream and a warm grey.

### 2026-11-26: a painted brush on meshes (E61d)

A mesh near the camera can be painted: a brush's strokes laid on in the
world, a painted light along its bulging edges, and its maps drawn
toward their mean round the point, all fading out by a reach (module ABI
148). Sands' G48 d paints its props quietly.

### 2026-11-26: a painter's brush on a ground layer (E61e)

A ground layer can carry a painter's strokes over its ripples and grain:
two sizes, as long and as crisp as asked, along the wind on the flats and
round the contours on a slope by the ground's height counted across them
(module ABI 150). Sands' G48 e lays them on its sand.

### 2026-11-26: the sun's disk drawn dimmer than its light (E63)

`sunDiskBrightness` scales the sun's disk as it is drawn and not its
light (module ABI 151), so Sands draws its moon pale (G50).

### 2026-11-26: E64a, dark specks on a ground layer

A ground layer can lay dark specks on itself, one at most in each square
of a side the game names, in patches, of their own colour, faint as
they shrink under a pixel, none on a mark, running where it flows
(module ABI 152). Sands' G51a lays them 7 cm apart, up to 12 mm.

### 2026-11-26: E64b, pebbles on a ground layer

A ground layer can lay a pebble in seven squares of ten of a side the
game names, lit as a dome by its own slope, the ground round its foot
with less fill and its soft shadow cast away from the sun. Sands' G51b
lays them a metre apart, up to 4.5 cm.

### 2026-11-26: E64 built

Sands' G51c tuned nothing; the stones cost nothing measurable on the
GPU in this worktree's editor.

### 2026-11-26: textures kept compressed on the GPU (E65), laid out

Sands stutters on other computers (the user's words). Its v28 export
held 7.6 GB of the GPU's memory on the RTX 5080, every texture RGBA8,
where its frames cost under 7 ms of the GPU and its ticks under 2 ms.
E65's five stages: count the textures, BC1 and BC3 made on the decoding
workers, normal maps as BC5, encoded once and carried by an export, and
a run on the smaller machine.

### 2026-11-26: the textures counted (E65a)

`get_state`'s `game.assets.textureMemory` says what the image textures
take on the GPU, by format and the largest of them. Sands' first scene:
371 textures, 6,377 MB, all RGBA8.

### 2026-11-26: colour and metal-roughness maps compressed (E65b)

A mesh file's colour maps load as BC1 or BC3 and its metal-roughness
maps as BC5, encoded on the decoding workers; its normal maps wait for
c. Sands' first scene: 2.9 GB of textures where it was 6.4. Module ABI
151.

### 2026-11-26: E65b's look approved

The user looked at the four views side by side, with and without the
compression, and said "uygun".

### 2026-11-26: normal maps compressed (E65c)

A mesh file's normal maps load as BC5 of their X and Y, and the object
program rebuilds Z from them for any normal map. Sands' first scene:
1.3 GB of textures where it was 6.4.

### 2026-11-26: encoded once (E65d)

A project's encoded textures are kept in the work folder, a file each
named by what it was encoded from, and read back at the next load. The
export does not carry them (Sands' 1.3 GB against its 509 MB zip): a
player encodes once, on its first run.

### 2026-11-26: an export to try on the smaller machine (E65e)

Sands' export with E65 holds 1.9 GB of the GPU's memory and 2.9 GB of
private memory where v28's held 7.6 and 9.2, draws at the same cost and
loads its textures in 0.66 s from its second run. It waits for the
user's other computer.

### 2026-11-26: E65 merged into master

On the user's word ("Merge now"), before the run on the smaller
machine: textures kept block compressed on the GPU (stages a to d),
renumbered E65 and module ABI 153 at the merge since master's E63 (the
sun's disk, ABI 151) and E64 (stones on a ground layer, ABI 152) had
taken those numbers.

### 2026-11-26: grain and ink (E66), laid out

For Sands' G52 (D223): of a fine grain, an ink line, contour lines, a
grain anchored to surfaces in their shade and a grain in the sky drawn
on its frames, the user chose all five ("mix 1 + A + D"). Five stages,
walked one at a time on `claude/game-shader-render-settings-20f937`: a
grain over the picture, contour lines on a ground layer, an ink line
from the depth, the shade's grain and the sky's.

### 2026-11-26: a fine grain over the picture (E66a)

The camera's `grain` and `grainSize` lay a fine grain of one tone over a
raster Game view in the post pass, new every frame, most in the middle
tones and none on the UI (module ABI 152). Sands' G52 a draws it at
0.045; it costs nothing measurable where the bloom already draws the
pass.

### 2026-11-26: contour lines on a ground layer (E66b)

A ground layer can draw its ground's height in contour lines, as wide
in pixels at any distance, drawn by hand, none on flat ground nor where
they crowd, faded by a reach (module ABI 153). Sands' G52 b draws one a
metre on its dunes.

### 2026-11-26: an ink line round what stands (E66c)

The post pass draws an ink line where the frame's depth jumps or a face
turns sharply, a dark ink of the picture's own colour, never on the sky
(module ABI 154). Sands' G52 c outlines its camp with it at 0.8, two
pixels wide, gone by 150 m, for 0.09 ms of the GPU.

### 2026-11-26: a grain in the shade (E66d)

A light ramp's `grain` lays a grain on the faces in its shade, fixed to
the surface in its object's own frame, a few pixels wide at every
distance, drawn out with the ramp at night (module ABI 155). Sands' G52
d grains its shaded walls and fences at 0.4, three pixels.

### 2026-11-26: a grain in the sky (E66e)

A physical sky's `grain` lays a grain over the sky and its clouds,
fixed to the view's directions so it turns with the sky, least on
white and none on a night's black (module ABI 156). Sands' G52 e lays
it at 0.04, three pixels. E66 is built in all five stages, not merged.

### 2026-11-26: grain and ink (E66) merged

E66's five stages, built as E64 on their branch, merged into master as
E66 after master's E64 and E65, module ABI 157; the contour lines lie
over the ground layer's stones too.

### 2026-11-28: a cel material (E67)

The scene's `cel` takes `bands`, flat bands of a face's own lit share,
and `shine`, the share of the highlight and the sky's reflection kept,
so a cel look keeps a low sun's warm light (module ABI 158). It is built
on its branch for Sands' G55 and not merged.

### 2026-11-28: the ground out of the cel step, a soft shadow's middle (E68)

E67's step was applied to heightfields too, which flecked Sands' sand
and broke the shadows on it; it is now for what stands alone. A soft
shadow's middle is no longer answered from the blocker search alone, so
it has no hard edge inside its soft one. Built on its branch for Sands'
G56 a and not merged.

### 2026-11-28: a ground layer's own colour in the shade (E69)

A ground layer takes a colour for where the sun does not reach it,
read against its own under level ground's light, and a share of it for
the hour (module ABI 159): Sands' sand in the shade is a terracotta in
place of the grey olive-brown the sky's fill left of its orange. Built
on its branch for Sands' G56 b and not merged.

### 2026-11-28: one drawing language (E70)

Three numbers so the rest of a frame can be drawn as a cel material
draws what stands: a volume's outline as an edge (the clouds'
`paintCrisp`), a ground layer's shade ending in a line by the ground's
own shape (`shadeEdge`, `shadeSoftness`), and nothing stepped or creased
within a distance of the camera (the cel's `near`). Module ABI 160.
Built on its branch for Sands' G56 c and not merged.

### 2026-11-28: a scene's lamps, a ground layer by night (E71)

A scene's environment takes a list of lamps, each a light at a point in
candela with a range, the eight nearest drawn, no shadows; and a ground
layer takes a colour for the night at the brightness it has. Module ABI
161. Built on its branch for Sands' G56 d and not merged.

### 2026-11-28: the rim on a ground layer by night (E71c)

The rim lay whole on level ground seen edge on, in the layer's own
colour over its night colour: Sands' far sand was a mauve-brown by
night. On a layer in its night colour the rim is that hue, and a lamp's
faint light too. Shaders only.

### 2026-11-28: a ground layer's grain where the ground is seen edge on (E72)

The grain's lattice is sized to a pixel's longer span of the ground, so
level ground seen across drew each tooth as a long streak: Sands' sand
some way off was scratched all over. The grain and the speckle fade
where the longer span is over four times the shorter. Shaders only.

### 2026-11-28: no ripples closer than three and a half pixels (E73)

Crests that wind and break off, two to four pixels apart, were a
stipple on a far face under a low light. A field of crests fades from
seven pixels a crest and is gone at three and a half. Shaders only.

### 2026-11-28: ripples under a low light and in the layer's shade (E74)

A dusk's ripples were black bars: their relief follows the light's
height now. A far face had scattered marks and soft blots, the warp's
widest crests and the ripples' patches: a field is shown by its own
spacing and a hidden set's tone is the set's on the whole. And the
layer's shade is read off the large ripples too, so Sands' wind ribs
have their lee in its terracotta. Shaders only.

### 2026-11-28: the large ripples calm (E75)

Ribs metres apart that wind, fork and break as ripples do were a tangle
of creases. A calm set has no wobble, fork or break and under half the
bend; the large set is calm, and lies only where the small one is too
fine to draw. Shaders only.

### 2026-11-28: a ripple's lee keeps half its ground's sun (E76)

A ripple's face turned from the sun lost all of it, a hard dark line
under an afternoon's sun. It keeps half of what its ground has. Shaders
only.

### 2026-11-28: a ripple's shade in the shade colour's hue (E77)

A ripple's shade in the sun was a dull brown beside the layer's shade
colour on a dune. It takes that colour's hue at its own luminance, read
off the ripples alone. Shaders only.

### 2026-11-28: the ripples' hue near alone (E77, revised)

The hue lay on the large ripples too and took far faces toward the
shade's red. It is the small set's alone and three quarters of the way
to the shade colour.

### 2026-11-28: no crease on ground that lies (E78)

The ink's crease drew the steps of a heightfield's lattice along a
brink, a jagged stair. Where the ground under a would-be crease is
within 37 degrees of level, none is drawn. Shaders only.

### 2026-11-28: the ground's light a whole sample either way (E79)

A ground layer's shade went down a ridge in steps: the ground's slope,
read half a sample either way, jumps at the samples' lattice. It is
read a whole sample either way, and `set_raster_debug` has a
`wireframe`.

### 2026-11-28: the ground lit off a spline, the ink off the ground (E80)

Measured in plan from Sands' dunes, a shade's edge strayed 15 cm in
steps by E40's normals, 11 by E79's and 6 with none by a cubic spline
through the samples in twos, which is the picture's now. The ink knows
the ground by the heightfield's samples and draws no crease on it.

### 2026-11-28: a road under the layer (E81 a)

At the user's "Kalsın, planla" the road tried for Sands' G56 is kept
and laid out in three stages. The first is built on its branch: a
straight band of asphalt with its painted lines on the ground under a
layer, a ground layer's own numbers (module ABI 159). The look and the
other ways the ground is drawn are the stages left.

### 2026-11-28: the road's look (E81 b)

Seen at the user's screen size the road was flat, with soft clouds of
dust. It has cracks that hold a line of the layer (`roadCracks`), dust
in streaks down the wind and along its edges, paler wheel paths and
chipped paint (module ABI 160). It is not wet when the layer is.

### 2026-11-28: the road's relief (E81 c)

The user said the road should be in relief and not like an image. Its
surface's slope is worked out with its colour and goes into the normal:
the asphalt's stones, the cracks' grooves, the paint standing off it
and the road's edge standing off the ground are lit and shaded by the
sun (`roadRelief`, module ABI 161). Measured with the game held, the
road costs about 1.2 ms where it fills the frame.

### 2026-11-28: a heightfield's rise (E81 e)

A heightfield's ground can stand higher along a straight band, lifted
in every pass that draws it, with a pixel's reads of the ground's own
height taking the rise off again (module ABI 162). Sands' Desert
stands 12 cm higher along its road. The slope at its edge is a
sawtooth where the line slants across the ground's points.

### 2026-11-28: a mesh drawn as the road (E81 f)

A MeshRenderer's `groundRoad` draws its mesh as the road a ground
layer has under it, so a slab a game lays there is one surface with
the ground's own road; and a rise is narrower by the spacing of the
ground's points, so the ground never stands out of the slab's side
(module ABI 163).

### 2026-11-28: the road under a low sun (E81 g)

The road keeps a share of the fill's colour (`roadSkyTint`) and a mesh
drawn as the road is lit as ground, not in cel bands, so asphalt in
the evening is a lit warm grey and not a flat navy (module ABI 164).

### 2026-11-28: a rise under what the ground holds (E81 h)

The rise is added between the samples the ground's height is read
between, for its points, its shadow and its light, so a game whose
sand is thinner over the rise draws a smooth top; and the road's fill
is the road's alone.

### 2026-12-01: the ground's changes by the rectangle, a shadow mesh (E82)

- **Measured** in the worktree's editor (GE 1233 built from this
  branch), Sands' branch `claude/intelligent-cannon-e2a8bc` (the tip of
  its `claude/game-review-completion-fc0d84`), the game view 1473 by
  829 on a display of 120 Hz, whose intervals a frame lands on (16.7,
  25, 33.3, 41.7 ms; `set_display`'s vsync is not the editor window's):
  a new game, eight Bins, the camera at (-150, -125) looking west,
  `measure_render` over four seconds, medians.
  - **No robots:** 16.7 ms a frame, CPU 6.7 to 6.9, the GPU's span
    10.2 to 12.0, the "sun shadows" pass 3.4 to 3.6, before and after.
  - **Sixteen Dune eaters, before** (this build with the sums and none
    of the mends): 41.2 ms, CPU 21.6, GPU 28.7, "sun shadows" 12.4; a
    frame's mean of the sums: detail baked 4.75 ms, measured 2.23, sent
    0.07; a ground layer's changes 2.25, of which its texels 2.06; the
    coverage 0.27 (measured in the build after).
  - **After:** 25.5 ms, CPU 10.7, GPU 16.7, "sun shadows" 5.0; detail
    baked 0.35 ms, measured 0.14, sent 0.05; a ground layer's changes
    0.68, of which its texels 0.52 (straightened 0.29); the coverage
    0.09. A frame is shorter, so fewer ticks fall in one: 116,000
    detail texels a frame where there were 136,000.
  - **What is left** of the 4 ms of CPU over a frame with no robots is
    mostly the game's own writing of its ground (Sands' `upload` 1.9 ms
    and `marks` 1.2 ms a frame by its own timers, its tick 3.0 ms).
- **Checked:** a build that worked each of the four mended steps out
  the old way beside the new and compared them, over 2,054 frames of
  the same scene, the camera moved across five places: 1,063,601,109
  numbers compared (170 million detail texels of four numbers, 374
  million straightened texels, 15,691 chunks' heights, every node of
  every level a frame), none different. That code is not in the commit.
- **A shadow mesh in Sands' camp** (its G62 e; twenty models of 13,806
  to 57,056 triangles given copies of an eighth of them): at four
  places in the camp a frame's vertices go from 12.2 to 24.5 million to
  7.0 to 9.7 million (the sun's cascades from 4.0 to 9.7 million to 1.8
  to 3.0, the lamps' maps from 3.1 to 10.8 million to 0.86 to 1.3). The
  frame does not change on this machine: 16.7 ms with them and without;
  measured with the GPU waited for (`finish`), the span's mean 13.0 to
  13.7 ms without and 12.7 to 13.3 with, inside what one run differs
  from the next by, and the frame 24.9 ms both ways. The open desert
  measured the same way is a span's mean of 11.9 to 13.1 ms and a
  frame of 21.7 to 24.9: the 25.1 ms Sands' plan has for the camp is
  three of the display's intervals under `finish`, anywhere, and not
  the camp's meshes, which are under a millisecond of this card's
  time. What a
  shadow mesh saves is for a smaller card (Sands' acceptance names a
  GTX 1650) and was not measured on one.
- **Its shadows:** twelve views of the camp, the game paused, shot with
  `shadowMeshes` on and off: the pixels that differ by more than 24 of
  255 are 0 to 0.32 % of a view (most on the Garage's store, in what
  its shelves' stacks shade of each other), by more than 8, 0.002 to
  1.7 %.
- **Found:** the lamps' maps are drawn again every frame in Sands'
  camp, twelve tiles a frame, the most: each clerk's headband is an
  object that follows its head, so what stands in a lamp's reach
  changes every frame and all six of its faces are drawn with every
  caster in reach. Mended the same day (the entry below).
- **The engine has no test suite:** its check is its build (Debug,
  cl.exe, no warning in the files changed) and the comparison above.

### 2026-12-01: the lamps' maps heed castsShadows (E82 d)

- **At the user's word** ("Evet, düzelt"), after the entry above found
  the camp's lamps drawn again every frame.
- **Measured** in the worktree's editor (GE 1233, this branch), Sands'
  camp at rest at three places, each clerk's headband switched to cast
  and not by `set_component_field`: the lamps' tiles drawn a frame 12
  with the headbands casting and 0 without, in every one of twelve
  reads; the lamps' pass 1.2 to 1.5 million vertices a frame and none;
  its CPU 0.69 to 0.70 ms a frame and 0.13; the frame's CPU 6.6 to 7.1
  ms and 6.2 to 6.5. The frame is 16.7 ms both ways, and its GPU span
  moves within what two runs differ by (its mean 11.7 to 12.2 ms and
  11.3 to 11.8).
- **What changes in a picture:** an object marked not to cast no longer
  shadows a lamp's light. In Sands that is a Bin's sand, the build
  ghost and now the figure's headband.
- **Not measured:** the camp while the player walks through it, when a
  lamp that reaches the tool in hand is drawn again as before.

### 2026-12-01: a gamepad in Input (E1b)

- **Why.** Sands' road to a release (its G62 d) wants the game played
  with a pad, and the engine had no pad at all: E1b stood as one line
  since the plan was written.
- **What.** As E1b's entry above says: the state in `Input`, read from
  GLFW by the bridge and published by the editor and the player once a
  frame, an agent's `/input "gamepad"` laid over it, `get_state`'s
  `game.gamepad`, the MCP server's `gamepad` tool. Module ABI 174.
- **Verified** in this worktree's editor (GE 1233, built from this
  branch), Sands built against
  its SDK and played by injection alone: with nothing sent
  `game.gamepad` read not connected; `leftY` -1 held a second walked
  the player 1.92 m and the pad read connected; `rightX` 1 for half a
  second turned the view 81.7 degrees; `rightTrigger` 1 swept (0.176
  kg in two seconds); `a` held eight frames jumped (0.495 m); `start`,
  `dpadDown` and `b` sent as a press and a release back to back each
  did their one thing in the game's menus (the pause menu opened, its
  choice moved one row a press, the menu closed).
- **Not exercised:** a pad in a hand, so `GLBridge::ReadGamepad`'s
  mapping of GLFW's state is read from GLFW's documentation and not
  from a device; a tab's process reading the pad; the player (an
  export); the Mac.

### 2026-12-02: crash reports, and the debug information of what is shipped (E11)

- **Why.** Sands' road to a release (its G62 h) asks for crash reports,
  and a game that died left nothing behind. Looking for them found the
  other half missing: the Release Windows player an export ships was
  built with no debug information at all, so a dump of it could name
  an address and nothing else.
- **What.** As E11's entry above says: `CrashReports` in the runtime,
  installed by the player; `/Z7` and `/DEBUG` for a Windows Release
  build; the `.pdb` files of what an export ships laid beside it;
  `crash-address.py`; `GHOST_CRASH_TEST`.
- **Verified** on this Windows machine, in a shipping export of Sands
  made by this branch's editor (GE 1233; `export_project
  {"development": false}`, "Desert Sweepers 36", 610 MB): its three
  images import no debug C runtime (dumpbin: no name ending in
  `D.dll`), the runtime holds none of the agent server's words, and no
  `.pdb` is inside it; run with a data folder of its own
  (`GHOST_DATA_DIR`) it showed its window and closed with 0 on the
  window's close. With `GHOST_CRASH_TEST=240` it ended with 0xC0000005
  and left a 529 KB `.dmp` (the `MDMP` header) and a `.txt`: "access
  violation (0xC0000005) ... in ...\ghost-engine-runtime.dll +
  0x2B5E94, writing address 0x0". `crash-address.py` with the export's
  `-symbols` folder (the player's 5 MB, the runtime's 68 MB, the
  module's 40 MB) answered `CrashReports::FaultForTest + 0x4
  (CrashReports.cpp:265)`.
- **Found:** a shipped game's first run encodes every texture it shows
  into its data folder (E65's cache): 372 files, 1.6 GB, after 25
  seconds of Sands' title. An export carries none of it.
- **Not exercised:** an abort, a pure call and an invalid parameter
  (the access violation alone was made); a fault on a thread other
  than the main one; a fault inside the game's module (its `.pdb` is
  kept, its address was not looked up); the dump opened in a
  debugger; a Mac's cross-built Windows kit (clang-cl and lld-link are
  given the same flags and were not run).
### 2026-12-02: a ground layer's colour by its height (E83)

- **Why.** Sands' far sand, its ribs gone, read as one orange; of three
  ideas the user chose a dune's colour by its height over the ground
  round it ("1 ile başla"). The floor colour by height over y = 0
  darkened every flat with the dunes' feet.
- **Found on the way:** a module built in an editor of an engine
  worktree failed to link (`LNK1181`), cl ignoring the `/LIBPATH`s
  inside a response file; `/link` and its options stay on the line.
- **Verified** as E83's entry says.

### 2026-12-02: the heat's mirage drawn anew (E84)

- **Why.** The user found the far mirage "çok çirkin ve bozuk"; E43's
  per-pixel slope against 2.5 degrees broke it into white flecks.
- **Found on the way:** `flat` is a GLSL keyword (an interpolation
  qualifier): a variable of that name failed the program's compile and
  the pass drew nothing, `get_state`'s `failedPrograms` naming it and
  the work folder's log the error. The game view in an editor ran at
  0.4 frames a second while six other editors held the GPU, and its
  first seconds of play are white until the HUD has appeared: a shot
  waits for the game's ticks to move, not for seconds.
- **Verified** as E84's entry says.

### 2026-12-02: a heightfield's detail over a base a chunk (E86)

- **Why.** Sands' megadunes (G78) stand up to 200 m; one 16-bit unit for
  the samples, the detail and the fine window would have drawn the ground
  at the feet in 3.4 mm steps.
- **How it went.** Numbered E86: E85 was taken by the horizon's sky paint
  on another branch, merged into master the same day. The 32-bit fine
  forms were first overloads of `WriteFine` and `ReadFine`; Sands' gizmos
  read shares alone with `nullptr` heights, which the two made ambiguous,
  so they have names of their own. The first comparison of pictures
  differed along the survey's dashed lines, which the game lays every
  half second by the clock: a third run of master's build without them
  matched this branch's.
- **Verified** as E86's entry says.

### 2026-12-02: the ground past a heightfield's sides (E90 a)

- **Why.** Sands' desert is an island (G79); a heightfield drew nothing
  past its samples.
- **How it went.** Numbered E90: E85 to E89 are taken on other
  branches. The beyond's GLSL first went into the heightfield's first
  literal, which then passed MSVC's 16 KB (C2026). Shot first, the
  seabed under the floor's level was bare: a ground layer covers only
  what stands over its `sidesFrom`, so past the sides it covers all.
- **Verified** as E90 a says.

### 2026-12-02: the sea (E90 b)

- **Why.** Sands' island needs its sea (G79 b, the user's "Geç").
- **How it went.** A pass over the frame, as the mirage is, rather than
  a mesh: it reaches the horizon with no far plane and reads the seabed
  the frame drew. Its reflection and its horizon's colour were read at
  one point first, which striped the sea in columns and put a low sun's
  disk into pillars; they are read over spreads, capped under the
  picture's top.
- **Verified** as E90 b says.

### 2026-12-02: the sea's numbers and its grain (E90 c)

- **Why.** Sands' look panel tunes the sea (G79 c), and from a
  megadune's top at a low sun the far water stood in faint upright bands.
- **How it went.** The glitter off each wave's own slope died out far off
  where the waves calm under a pixel: a path under the sun stands for
  them there. The bands were where one tap of the frame's read met a
  cloud's edge and the next did not: more taps, each moved by a pixel's
  own share, and the horizon's sky read across the whole picture.
- **Verified** as E90 c says.

### 2026-12-02: the painted sky's crossing kept clear, no stars by day (E85)

- **Why.** The user found the horizon "kirli, çirkin": the paint's
  complementary colours crossed through a grey, and the stars showed by
  day in the editor.
- **Found on the way:** the haze and the distance tint were not the
  dirt: set to red and green they left the far dunes orange (Sands' far
  ridge is inside their reach's start). After a run stopped at night
  the editor's picture keeps the night's slate sand until the next Play:
  not this change's, left.
- **Verified** as E85's entry says.

### 2026-12-02: an export carries its models' images encoded (E87)

- **Why and what:** E87's entry. Sands' user chose to ship the images
  ready ("Küçült, sonra hazır gönder"), after being told a first start
  wrote 1.6 GB while the player waited.
- **Built:** `TextureBake` (the export's encoding), `EmbeddedMapUses`
  (one reading of what a mesh's materials make of each image, for the
  game's loading and the export), a shipped folder the decoder reads
  first, the player naming it, and the export's step with its
  manifest switch.
- **Found on the way:** `AssetService`'s reset cleared the normal and
  the metal-roughness maps' names and left the occlusion maps'; an
  image named so by a mesh since unloaded kept being read as numbers.
  It clears all three now.
- **Verified** as E87's entry says.

### 2026-12-02: far grain finer, not larger (E88)

- **Why and what:** E88's entry. Sands' user saw the far sand's grain
  grow and blur.
- **Built:** the ground layer's E54 grain sized by the pixel's shorter
  span and taken down by the stretch's root (`SceneRenderer.cpp`).
- **Found on the way:** the GLSL literal it is in holds 16,136 bytes of the
  16,384 MSVC takes in one; a long comment there failed the build.
- **Verified** as E88's entry says.

### 2026-12-02: one air laid out (E89)

- **Why.** Sands' G73: the ground meets the sky in a hard step and the
  far world keeps its colour; the user asked whether it is drawn as
  the industry draws it.
- **What.** E89 written; the branch cut from `claude/megadunes` (E86,
  E88 a) with master merged (E85, E87, the far grain's E88). Nothing
  built. Note for the merges: master's E88 (far grain) and
  `claude/megadunes`' E88 (the ground past a heightfield's sides) share
  a number; that branch renumbers at its merge.
- **Verified:** the editor built on this branch (GE 1237, ABI 177)
  draws Sands over the megadunes.

### 2026-12-02: one air built (E89)

- **What.** As E89 says; ABI 178.
- **Verified:** this worktree's editor built (GE 1237); Sands built in
  it, every program linked (`failedPrograms` empty), and G73 a's
  measurements.

### 2026-12-03: the sea in the air (E89)

- **What.** Master merged in (E86, E90; ABI 180 over 179); the sea's
  pass takes the air.
- **Verified:** this worktree's editor built (GE 1238); Sands built in
  it, every program linked, G73 d's measurements.

### 2026-12-05: the Status before E94

Moved here as it stood, since a Status is rewritten and not added to:

> active (2026-12-03): E91, a ground layer's pressed marks signed so a mark can be raised as well as pressed (a tyre's rim beside its groove), for Sands' G76 a, E91b, the layer's pressed light left out where a heightfield's fine ground is drawn, for G76 b, E92, a layer's small ripples in cells each its own way, for G76 f, and E93, scarps on a ground layer with ripple clusters along them, for G76 g (module ABI 183), are merged into master on 2026-12-03 (branch `claude/desert-surface-vehicle-tracks-997d74`); E89, one air between the eye and what it sees for Sands' G73, built on branch `claude/sky-ground-depth-tuning-f4e543` over `claude/megadunes` (module ABI 180) and not merged; E90, the ground past a heightfield's sides (a face, a beach and a seabed from the side's own height, drawn out to the far plane) and the sea (a pass over the frame to the horizon: seen through to the seabed, the sky reflected, glitter, waves and foam) for Sands' G79 a to c (module ABI 179; c: its glitter and reflection a game's numbers), merged into master on 2026-12-03 (branch `claude/megadunes`); E86, a heightfield's detail and fine window in units of their own over a base a chunk, so ground 200 m tall is drawn at the feet to the half millimetre while its samples reach the top (module ABI 176), for Sands' G78 c, is merged into master on 2026-12-03 with it, today's ground drawn as before; E88, a ground layer's grain sized to a pixel's shorter span so far sand looks finer and not blotted (no ABI change), is built on branch `claude/kumun-tanecik-buyumesi-1b83a4` and not merged; E87, an export that carries its project's models' images already block compressed, so a player's first start encodes none (no ABI change), is built on branch `claude/game-review-completion-7c84d5` and not merged; E85, the painted sky's crossing between two colours kept a pale glow and not a grey, and a scene's stars hidden by a bright sky, for Sands' G70 (no ABI change), is built on branch `claude/horizon-image-quality-21981b` and not merged; E84, the heat's mirage drawn anew as whole soft pools along the horizon for Sands' G67 (no ABI change), is merged into master at the user's word; E83, a ground layer's colour by its height over the ground round it for Sands' G64 (module ABI 175 at its merge, 174 on its branch, E1b's 174 before it), with the module builder's link under a long path mended, is merged into master; E11's crash reports, a minidump and its words in a game's data folder with the debug information of what an export ships kept beside it, are built on branch `claude/game-review-completion-7c84d5` and not merged, checked in a shipping export of Sands on Windows; E1b, a gamepad's state in Input with an agent's injection of it, for Sands' G62 d (module ABI 174), is built on branch `claude/game-review-completion-7c84d5` and not merged, checked by injection alone, no pad in a hand; E82, the ground's changes by the rectangle and a MeshRenderer's shadow mesh for Sands' G62 e (module ABI 173), is built on branch `claude/strange-jang-0bb58f` and not merged: a frame with sixteen Dune eaters in sight is 25.5 ms where it was 41.2; E81, a road drawn on the ground under a layer for Sands' G56 (module ABI 159), has three of its four stages built on its branch, the band with its paint and wear, its look (cracks, dust down the wind, wheel paths, chipped paint) and its relief (a surface the sun lights and shades, not a picture), and a heightfield's rise, a band its ground stands higher along, a mesh drawn as the road, the road's own fill under a low sun, and a rise added between the ground's own samples (module ABI 165 at its merge with master's 161; 162 to 164 on its branch, as its stages below say), not merged; E80, a heightfield lit off a cubic spline through its samples and the ink's crease kept off the ground (no ABI change), is built on its branch for Sands' G56 q and not merged; E79, a heightfield lit from its samples a whole sample either way and a wireframe view (no ABI change), is built on its branch for Sands' G56 p and not merged; E78, the ink draws no crease on ground that lies (no ABI change), is built on its branch for Sands' G56 o and not merged; E77, a ripple's shade in the layer's shade colour's hue (no ABI change), is built on its branch for Sands' G56 m and not merged; E76, a ripple's lee keeps half its ground's sun (no ABI change), is built on its branch for Sands' G56 l and not merged; E75, the large ripples calm and only past the small ones (no ABI change), is built on its branch for Sands' G56 i and not merged; E74, ripples under a low light, a far face with no marks or blots and the large ripples in the layer's shade (no ABI change), is built on its branch for Sands' G56 h and not merged; E73, no ripples closer than three and a half pixels (no ABI change), is built on its branch for Sands' G56 g and not merged; E72, a ground layer's grain gone where the ground is seen edge on (no ABI change), is built on its branch for Sands' G56 f and not merged; E71, a scene's lamps and a ground layer's colour by night (module ABI 161), is built on its branch for Sands' G56 d and not merged; E70, a cloud's outline as an edge, the ground's shade ending in a line and what is held not stepped (module ABI 160), is built on its branch for Sands' G56 c and not merged; E69, a ground layer's own colour in the shade (module ABI 159), is built on the same branch for Sands' G56 b and not merged; E68, the ground out of the cel step and a soft shadow's middle settled by its penumbra (no ABI change), is built on the same branch for Sands' G56 a and not merged; E67, a cel material for what stands (module ABI 158), is built on its branch for Sands' G55 and not merged; E66, grain and ink for Sands' G52, is built in all five of its stages and merged into master (module ABI 157 at the merge, one past E65's 153; the stages' own numbers below were its branch's): a (a fine grain over the picture, module ABI 152), b (contour lines on a ground layer, module ABI 153), c (an ink line round what stands, module ABI 154), d (a grain in the shade, module ABI 155) and e (a grain in the sky, module ABI 156); E65, textures kept compressed on the GPU so that Sands fits a card of 8 GB or less (its v28 holds 7.6 GB of textures), in five stages, a (the textures counted, `get_state`'s `game.assets.textureMemory`) b (colour maps BC1 and BC3, metal-roughness maps BC5, on the decoding workers; module ABI 153; its look approved by the user) c (normal maps BC5, their Z rebuilt in the object program: Sands' first scene 1.3 GB of textures where it was 6.4) and d (the encoded levels kept in the work folder, a load after the first reading them in 2 s of the workers' time) merged into master (module ABI 153) on the user's word; e's export made (a player of 1.9 GB on the GPU where v28's held 7.6), its run on the smaller machine the user's; E64, stones on a ground layer for Sands' G51 (dark specks, then a few pebbles), built in three stages on branch `claude/sand-texture-game-2894b5` and merged into master (module ABI 152, one past E63's 151); E63, the sun's disk drawn dimmer than its light (module ABI 151), merged into master; E61, a picture drawn as colour design with painted textures in a dusty air, built on its branch for Sands' G48 in four of its five stages, a (far things flattened), b (the light through a ramp), c (painted clouds) and d (a painted brush on meshes), merged into master (module ABI 149), and its e, a painter's brush on a ground layer (module ABI 150), built on its branch and not merged; E62, a ground layer that reads as dry sand, built in four stages for Sands' G49 and merged into master (slip faces told by their facing; ripples too fine to draw drawn as their tone; grains in the world; module ABI 146); E59, a game's gizmo lines drawn as wide as it asks (module ABI 144), and E60, a puff system seen through what lies on its puffs (module ABI 145), merged into master; E0 to E8 in, and E57 and E58 merged into master (build 1220, module ABI 143); the engine's side of Sands, E1–E57 so far and E58, a heightfield's fine window, in stages walked one at a time, of which all ten, E0 (counters, the limits, a loud link, the baseline), E1 (a ground layer's two chunk tables in one texture, which leaves a texture unit for the window), E2 (a node drawn in sixteenths, so that it can be drawn round a fine node), E3 (the window kept on the CPU, with its bake and `HeightAt`; module ABI 142 on its branch, 143 at its merge with master's 141), E4 (the window's texture, its uploads, and its tiles near the camera drawn as nodes of their own, behind `set_raster_debug`'s `heightfieldFine`), E5 (the far reading: every heightfield pixel reads how much of it is fine ground and how much of that stands, and a ground layer on it is cut by that out to the window's rim), E6 (the exact reading: near the camera a pixel reads the sixteen fine samples round it, follows its view ray to the banked ground and is cut within half a pixel of the cells' own foot line, its bank lit as its layer's lip), E7 (the fine ground's own shadow: near the camera a pixel steps twelve times toward the sun over the banked heights, out to 12 cm, and takes the lesser of that and the cascades', a cloud's shadow over both) and E7b (the look's first mends, asked for by the user at the look: fine ground steeper than 35 degrees drawn with less of its grain's relief and its ripples, none by 45, and a groove drawn once where the two readings mix, one place read for both, where a ray falling the more steeply as the spread weighs more meets the ground) and E8 (the numbers and the words: at the display's full size on an RTX 5080 (at P0 where its clock was read) the window costs 1.29 to 1.34 ms of the picture's 6.7 to 6.8 ms on the GPU over a pad cut in lines where the export has the GPU's memory to itself, and 1.23 to 2.60 where an editor holding the game behind it over-commits that memory, the higher level coming and going between runs and within one, the vertex stage of the 64 fine nodes 0.06 to 0.08 ms at 710 rows in the Debug editor; the entry whole), are in: a groove is drawn as ground with a bank and its own shadow near the camera and is bare floor from any distance within the window, fading into the 10 cm picture between 17.8 and 22.2 m, whole across the view where the exact reading fades; the rest of the look is the user's, and the merge waits for the game's G5 and the user's word. Each E entry says what landed.

### 2026-12-05: the bodies for a game's own C++ (E94 to E98)

- **What.** As the milestone says; ABI 194. One branch,
  `claude/engine-physics-plan-c36b65`, merged into master the same day
  on the user's word as `c22aa847`: master had not moved, so E94 to E98
  and ABI 194 stand as built; master's editor built from the merge at
  1241.
- **Verified,** every row from `jolt-physics-fixtures.py` in this
  worktree's Debug editor (GE 1240, Jolt 5.7.0, AVX2, asserts on):

| Check | Result | Asked |
|---|---|---|
| 400 rays down onto a bowl of 161 by 161 and dunes of 321 by 321, 10 cm between samples | each within 0.33 mm of the samples' ground | within 1 mm |
| a ball of 30 cm set down, and one dropped 1.7 m, on level tiles (10 cm and 50 cm) | 0.0 mm in | on the ground |
| the same in a bowl and on a slope, 10 cm | -0.05 to 0.17 mm | within 1 mm |
| a box dropped 1.7 m: level, bowl, slope | 0.0; 1.2 to 1.7 mm over the bowl under its middle (its corners carry it); 6.4 mm into the slope | as `rest`'s box on a box, 4.3 mm in |
| a box at rest on a level tile at 2 m, asleep; the rectangle under it lowered 1.5 m | at 2.25, then 0.7453 | falls into it |
| two level tiles sharing a row: a ball rolled and a box slid across at 3 m/s, read every step | the ball 0.0 mm off the plane and 0.0 m/s up; the box 0.005 mm | no bump |
| the same on one slope of 1 in 20 | at the seam 0.16 mm and 0.023 m/s (the ball), 0.16 mm and 0.0006 m/s (the box); before it 0.42 mm, 0.041 m/s and 0.09 mm, 0.006 m/s | no worse than before the seam |
| the same seam with a tile a body (the first build) | the box 61 mm and 0.97 m/s, the ball 8.5 mm and 0.48 m/s | what made the tiles one body |
| a character at 2 m/s across the seam; a car at full throttle across one | 1.989 m/s for one step and 1.7 mm up, grounded throughout; the car 1.1 mm up and down at the seam, 7.2 mm before it | recorded |
| a tile of 321 by 321 made; written whole; written by 10 by 10; let go (median of 20) | 2,564; 2,032; 6.4; 9 to 55 microseconds | recorded |
| a substep's step with a ball and a box on it: landing; at rest; forty tiles standing and the ball rolling | 134; 58; 77 microseconds (the sync 24) | recorded |
| forty such tiles made and let go a thousand times | 103 s; the process's private bytes 1,104.0 MB before, 1,102.8 after the first round, 769.3 after the last; 1,125.9 with forty standing (0.55 MB a tile) | level |
| the bodies held at a falling box's 30th step, 60 frames | 60 frames, 0 substeps, 0.0 mm moved, drawn where it is; let go, the next step within 0.0005 mm of the fall's 31st | still, then no jump |
| the same hold with the run at the frame rate, 2 s | 243 frames, 0 substeps, 0.0 mm; then within 0.0015 mm of the 32nd | no backlog |
| a body placed at (5, 3, 0) with (2, 0, 0.5) m/s and 1.5 rad/s | there and at them at once; a second on at (7.0, 3.0, 0.5), 1.5 rad/s | goes on at them |
| a kinematic platform placed 2.2 m on, past a box; one sent 30 cm into a box by its Transform | the first box at 0.0; the second struck, 15.5 m off | put, not sent |
| 6 kg m/s on 2 kg; 8 N on 4 kg and 0.5 N m on its box, each frame for a second | 3.0 m/s; 2.0 m/s and 3.0 rad/s; 2.0 m/s half a second after | J/m; F t/m; no more after |
| a falling box put to sleep; woken | asleep, 0.0 mm in half a second; then 1.2454 m in the next half | stands; 1.2454 |
| a box at rest made kinematic and dynamic again | its touch with the ground told once at first and not again | the same body |
| a box in the air made kinematic, then dynamic | 0.0 mm while kinematic; falling after | stands, then falls |
| a ray, a ball and a box cast down 5 m onto a box's top at 1.5 | the box's handle; 3.5, 3.25, 3.25; point (0, 1.5, 0); normal (0, 1, 0) | 3.5, 3.25, 3.25 |
| the ray with that box's handle left out; a ray of an empty layer | the ground at 5.0; nothing | the ground; nothing |
| a ray onto a tile sloped 1 in 2 | the tile; 7.9498; normal (-0.4462, 0.8949, 0) | 7.95; (-0.4472, 0.8944, 0) |
| a ball's overlaps; with the box left out; a box's on the tile | the box; none; the tile | the same |
| two boxes sent at each other at 3 and 2 m/s | told once: 5.0 m/s, normal (1, 0, 0) from the first to the second | once, 5.0 |
| a ball dropped 2 m onto a tile | told once, with the tile: 6.295 m/s, normal (0, -1, 0) | once; 6.264 (the touch begins a step early) |
| 3,000 objects parented three deep, 26 walls, a box asleep: a substep's follow, before and after | 8,658 and 0.0 microseconds (the substep 8,692 and 25) | gone |
| the same with one box falling | 8,869 and 5.4 | gone |
| the fixtures of jolt-physics.md, every one | each number as its table has it; `twice` 09a4c61e077611e5 both runs | unchanged |

- **Sands** (`C:\Dev\project-sands\.claude\worktrees\engine-physics-plan-c36b65`,
  `fed73558`, opened by its path in this worktree's editor, nothing written
  in its folder): built against ABI 194 in 23.2 s with no change to its
  source; played 65 s, its ticks at 30 a second, 2,705 substeps in 45 s, 26
  colliders, no line of complaint in the log. A substep's follow 0.1
  microseconds at the median (651 on master the same day), the whole
  substep 42.7 (695): the step 11.4, the sync 27.3.

### 2026-12-05: a vehicle tuned, driven and read (E99 to E102)

- **What.** As the milestone says; ABI 195. Branch
  `claude/engine-physics-plan-c36b65`, brought up to master (`faa3ea32`)
  first; merged into master the same day on the user's word as
  `4cdf7cef`: master had not moved, so E99 to E102 and ABI 195 stand as
  built. The merge's content was the branch's last build, so it was
  pushed at once and master's editor built from it after, at the 1241 it
  held.
- **Verified,** every row from `jolt-physics-fixtures.py` in this
  worktree's Debug editor (GE 1241 of the branch, Jolt 5.7.0, AVX2,
  asserts on), every vehicle driven by its handle from the fixtures
  project's `Game.cpp` (`game_drive`, `game_vehicle`, `game_grip`):

| Check | Result | Asked |
|---|---|---|
| the car of `drive` (1,200 kg), full throttle and half steering on level ground, a minute | as made: leans 17.8 degrees, two wheels in the air at worst; its centre of mass 40 cm lower and a bar of 1 across each axle: 4.1 degrees, never fewer than four wheels down | a minute on its wheels |
| the same on dunes (a ground tile, the heights of `drive-dunes`) | as made on its side at 16 s (at 4 s on a finer tile); lowered and barred the same, off a crest; with `maxLeanAngle` 45 as well: a minute, never past 45.5 degrees | said |
| braked from 12 m/s; again with every wheel's grip scaled to a half while it runs | 13.64 m, then 26.53 m: 1.945 times as long; the world's vehicle number 1 throughout | about twice, not made again |
| `topSpeed` 15, full throttle on the level, a minute | 14.985 m/s from the tenth second on (0.1 % under) | within 2 % |
| backing at full, `reverseSpeed` 0.3 | -4.499 m/s | -4.5 |
| at rest: each wheel's ride | 0.1294 to 0.1296 m | 0.1296: a quarter of the weight over the spring Jolt makes of 1.5 Hz with the mass the chassis has at the wheel |
| at rest: what it stands on, the normal there | the ground's handle, (0, 1, 0) | the same |
| rolling free and straight at 10 m/s | slip along 0.0017, across 0.09 degrees; each wheel turning 28.36 rad/s | none; 28.77 (speed over radius) |
| steered to its lock | 30.0 degrees on the two that steer, 0 on the others, right positive | 30 |
| along the row two tiles share, a wheel on the seam, over the corner where four meet, at 20 m/s | the body's height changes 0.43 mm a step at most (0.30 mm across one seam 60 m away); one wheel reads no touch for a step there | no jump |
| its chassis made kinematic while driven, and dynamic again 2 s on | kinematic: no vehicle, 0.0 m moved; then vehicle number 2, driving, four wheels down; no line from Jolt in the log | tried and said |
| 2 kg m/s at a point 25 cm off a 2 kg box's middle; 0.25 N m s on another | 1.0 m/s and 6.0 rad/s at once; 3.0 rad/s | 1.0, 6.0; 3.0 |
| `drive`, `drive-dunes`, `walker`, `twice` and the rest of jolt-physics.md's | each number as its table has it | unchanged |

- **The jeep** (the row that says whether Sands' stage e can succeed). A
  chassis 3.9 by 1.9 m (a box 1.2 m high), 1,500 kg, four driven wheels
  of 0.4 m, 1.6 m apart and 2.56 m along, on a level ground tile of
  friction 1, tuned by the new numbers alone toward the game's own jeep's
  rows (`tools/motion-sheet/core-2026-12-05.json` in Sands, `test_jeep.*`):
  `centerOfMassY` -0.55, `topSpeed` 18, `maxEngineTorque` 6,900,
  `fullTorqueTo` 0, `torqueAtTopSpeed` 0.78, `drag` 0.45, `rollingDrag`
  0.57, `maxBrakeTorque` 470, `maxSteerAngle` 33; each wheel `gripAlong`
  2.5, `slideAlong` 2.0, `gripAcross` 3.2, `slideAcross` 3.0, `gripAngle`
  5, `antiRoll` 1 (`JEEP` in the script).

| The game's row | The engine's jeep | Asked | Off | What moved it |
|---|---|---|---|---|
| top speed | 17.66 m/s | 18.0 | -1.9 % | `topSpeed`; it settles inside the last 2 %, where the push ends |
| speed at 1, 2, 3 and 5 s | 8.03, 12.69, 15.27, 17.46 | 8.22, 12.69, 15.06, 17.22 | -2.3 to +1.4 % | `maxEngineTorque`, `torqueAtTopSpeed`, `drag`; and `gripAlong` (at 1.6 the launch was held by the tyres: 7.37 at 1 s) |
| nine tenths of the top | 3.6 s | 3.87 | -6.9 % | the same |
| 17.2 m/s to a stop | 18.97 m from 17.46 | 18.02 from 17.22 | +5.3 % | `maxBrakeTorque` (the drag and the rolling drag brake with it) |
| a roll from 14.1 m/s | 24.08 m from 14.17 | 24.07 from 14.07 | 0.0 % | `drag` 0.45 and `rollingDrag` 0.57 |
| the circle with the pedal down | 17.53 m across at 12.05 m/s | 17.64 at 11.28 | -0.6 %, +6.8 % | `gripAcross` (at 2.4 the front tyres let go and it ran 23.8 m wide), the steering a half of the lock (16.5 degrees, where the game's rule turns its wheels 17.4 and 14.6) |
| its slide there | 4.3 degrees at its middle | 6.1 | -29 % | not reached: softer tyres (`gripAngle` 7) widened the circle instead |
| the circle at a crawl, at the lock | 9.18 m across | 9.00 | +2.0 % | `maxSteerAngle` 33 |
| its speed there, a fifth pedal | 2.29 m/s | 3.6 | -36 % | not reached: both front wheels turn 33 degrees (no Ackermann) and scrub it off; more pedal reaches it |
| its lean in either circle | 1.5 degrees at most, four wheels down | 0.0 | | `centerOfMassY`, `antiRoll` |

- **Found on the way.** Jolt's engine cannot be the motor of a top speed
  (the milestone, E101). Jolt's anti-roll number is not newtons a metre
  (E99). A wheel's turn speed read after a step is 1.4 % under speed over
  radius in a free roll while its slip reads 0.002: the slip is taken at
  the step's start, the turn speed at its end, after the wheel's own
  damping (0.2 a second).
- **Sands** (its worktree at `569fc28c`, stage c: ground tiles, kinematic
  followers, the hold, casts; opened by its path in this worktree's
  editor, nothing written in its folder): built against ABI 195 in 25.7 s
  with no change to its source and played 55 s, its ticks at 30 a second,
  two ground tiles and six kinematic bodies standing, a substep 46
  microseconds at the median (the follow 0.2), no line of complaint in
  the log. The 34 fixtures of E94 to E98 and of jolt-physics.md that are
  not timings give, to the digit, the rows they gave before this work.

### 2026-12-06: a MeshRenderer's pictures slid (E103)

- **Why:** Sands' Field Office has a screen band round its office whose
  picture, a parade of tools, the user wants moving ("Hareketli olsun",
  its G86 e5c); a picture could only be tiled.
- **Done:** `uvOffsetX`, `uvOffsetY` on the MeshRenderer (spec, component,
  file, Inspector, Architect's prompt, `IsSameLook`), folded into the
  material's `uvTransform` after a file's own (`UvOffsetOf`), and
  `SceneService::WriteMeshUvOffset` by handle; module ABI 196. Branch
  `claude/office-redesign-c93cfd`, from master at `825f55e8`.
- **Verified:** this worktree's editor built (1241, Debug, its first
  build); Sands' branch `claude/office-redesign-a5e383` built against it
  (98 files, no error) and played: the band's object read `uvOffsetX`
  -0.395 and then -0.897 four seconds later at 0.12 copies a second, and
  the band's picture in two shots four seconds apart moved 80 pixels
  (the sign the game's to choose: its first try walked the tools
  backwards; turned, it moved 84 pixels the tools' way). The clerk
  screens beside it, another object, did not move. Not tried: a
  stochastic texture (left alone, as written), path tracing, a Mac.

### 2026-12-06: a parked vehicle sleeps (E100 mended)

- **Why:** Sands' jeep on a body (its G87 e5) stood awake for good: 15 s
  with no one at its wheel and still awake, a step about what a driven
  one costs. With its `drag` written 0 it slept in six seconds.
- **Found:** `PhysicsWorld::DriveVehicle` adds the drag by
  `BodyInterface::AddForce`, whose activation is `Activate` when none is
  given, and Jolt's `ActivateBodyInternal` resets the sleep timer of a
  body that is already awake. The drag is added every step to an awake
  vehicle, so its timer never ran out. Whether the fixtures' parked
  vehicle of E99 to E102, which slept, had a drag was not looked at.
- **Done:** the drag is added with `EActivation::DontActivate` (it was
  already left out for a body asleep). Nothing of the interface changes;
  the module ABI stays 196. Branch `engine-physics-plan-c36b65`, the
  engine space of Sands' worktree of that name, from master at
  `076f921e`.
- **Verified** in this worktree's editor (GE 1241, Debug) with Sands'
  branch `claude/engine-physics-plan-c36b65` built against it: the jeep,
  its drag 0.45, is asleep two seconds after it is stood; awake at
  8 m/s under the pedal; asleep again 12 s after the pedal is let go;
  kicked onto its roof it is put back by the game and asleep after. Its
  rows on the game's motion sheet, which the drag makes (its top speed,
  its roll), are in Sands' plan's Log of the day. Not run: the fixtures'
  own rows (`jolt-physics-fixtures.py`); a Mac.

### 2026-12-06: each steered wheel on its own circle (E104)

- **Why:** Sands' user, asked whether the two front wheels turned alike
  were to be mended, said the steering is to be whatever a good drive
  needs ("iyi hissettiren araç fiziği için ne gerekiyorsa o"). Sands'
  plan had kept the request since its G87 g1: the Sand Kart crept round
  its lock at 0.27 m/s on a fifth of its pedal, where straight ahead the
  same pedal gave 1.62.
- **Done:** `VehicleSpec::ackermann` (0 to 1, 0 by default so no scene
  changes), carried to `PhysicsWorld::Vehicle`, and a controller of the
  engine's own over Jolt's (`SteeredController`) that turns each steered
  wheel to its own angle each step after Jolt has set them all alike. The
  centre is where the asked angle, taken on the middle line at the
  steered wheels' mean place, meets the line of the wheels that do not
  steer; a wheel is never asked nearer to it than 5 cm. SCENE-OBJECTS.md
  and the Architect's prompt name the number; module ABI 197 here (198 at
  the merge, master having taken 197 since). Branch
  `engine-physics-plan-c36b65`, on its mend of E100.
- **Verified** in this worktree's editor (GE 1241, Debug, built twice
  with no error) with Sands' branch `claude/engine-physics-plan-c36b65`
  built against it, its four vehicles at `ackermann` 1, read by its
  `game_body` and its motion sheet: the Sand Kart at rest at its left
  lock of 34 degrees has its inner wheel at 42.2 degrees and its outer at
  28.2 (what the two circles ask, 42 and 28); round its lock on a fifth
  of its pedal it goes at 1.95 m/s where 0.27, on a circle of 5.06 m
  where 4.85; with its pedal down, its steering at the share of the lock
  the game keeps at speed, its circle was 10.47 m where 10.25, the wheels
  at 16.95 and 13.9 degrees where 15.47 both (the game then asked a
  little more of the lock, and the circle is 9.98 m). Its hand-brake
  turn at the lock swings 66 degrees where 54. Its 22 other rows (pull,
  brake, roll, tops, sweep, dig, flights) the same to the last digit.
  Not run: a vehicle at `ackermann` 0 beside its rows of before
  (the default path returns the asked angle untouched, by reading); a
  share between 0 and 1; a vehicle that steers its rear; the fixtures'
  own rows (`jolt-physics-fixtures.py`); a Mac.

### 2026-12-07: a character for a first-person game and a host (E105)

- **Why:** Sands' stage j (G87, its plan's R6): each walker a character of
  the engine's on the machine that moves the bodies, stopped by what
  stands, carried on a vehicle's deck and shoved by a vehicle, drawn
  between steps for a first-person eye. Sands' user gave the word for the
  stage on 2026-12-06 ("geçelim").
- **Done:** the entry E105 above: the four calls by handle and
  `CharacterReading`; `bodyLayer`; the climb taken where it stands; the
  picture between steps; the carrying, the kept velocity in the air, the
  launch by a written `velocityY` alone and no gravity while it stands.
  SCENE-OBJECTS.md and the Architect's prompt say it; module ABI 198.
- **Verified** in this worktree's editor (GE 1241, Debug, built five
  times with no error) with Sands' branch
  `claude/engine-physics-plan-c36b65` built against it, by a test walker
  of Sands' (`game_body`'s `walker`: a capsule 0.6 m wide and 1.8 m tall,
  `layer` "Walkers", `bodyLayer` "WalkerBodies", which Sands' scene has
  ignore "Vehicles"), a step being a sixtieth of a second:
  - *by its handle:* dropped from 1 m it lands with its feet on the ground
    (0.000 m over it), on a tile; told 3 m/s east for 120 steps it goes
    6.000 m; 1.5 m/s north for 60, 1.500 m; launched at 5 m/s it rises
    1.233 m and is 60 steps in the air (1.27 m and 61 by the numbers).
  - *between steps:* running, going at 3 m/s, its Transform is 0.01 to
    0.05 m behind where the last step left it (a step is 0.05 m), another
    amount each frame; stepped by hand, 0.0000.
  - *its climb:* at a pile of sand at rest, its face 31 to 32 degrees,
    with a limit of 25 it stops at the foot and stands there four
    seconds; the limit written to 45, it climbs to the top, the world's
    number of it the same before and after. Up the face it goes 1.48 to
    1.52 m/s across where 2 is asked (Jolt slides the asked velocity
    along the ground), down it 2.00 with every step on the ground.
    Stopped half way up, it is where it stopped ten seconds on, to a
    tenth of a millimetre (before, it crept 0.036 m in half a second).
  - *shoved:* Sands' Sand Kart (450 kg) driven at it at 7.97 m/s goes on
    at 7.96, with no knock counted, pushing it before it 1.2 m ahead of
    its middle for the rest of the drive; `shoveSpeed` 7.96 to 7.97,
    `shovedBy` the kart. Before, on its own layer, the kart stopped dead.
  - *carried:* three dropped on a parked Dune Brush (9 t) stand on it,
    1.65 m over the ground. Its pedal down, straight, to 16 m/s over
    73 m: each is within 0.05 m of where it stood (0.17 m behind after
    two seconds, and falling further, before the carrying). At its full
    lock and full pedal for 30 s and 340 m, the truck sliding to 4 m/s
    sideways and thrown to 6 degrees at the site's edge: all three are
    within 0.17 m at 2 s and on it at 4 s; at 8 s, the truck just thrown,
    two stand on it and one is in the air over it; at the end two are on
    it, 1.2 and 2.7 m from where they stood, and the one that stood 2 m
    behind its middle is off. With the carrying alone and no velocity
    kept in the air, one was off at 4 s and all three by 22 s.
  Not run: a behaviour's character beside its rows of before (the
  fixtures of jolt-physics.md's M4, `jolt-physics-fixtures.py`: it now
  stands still on a slope it can stand on and keeps a deck's speed in the
  air, which those rows may tell differently); a character under a
  parent; two characters meeting; a character with `bodyLayer` empty
  beside one of before (by reading, its body is on `layer` as it was); a
  Mac. Nobody has walked with it: Sands' own walkers are its stages j2
  to j4.

### 2026-12-07: a carried character on a deck that tips (E105's mend)

- **Why:** Sands' stage j4 (G87): a player set down on a Dune Brush's
  deck and driven over dunes at 10 to 13 m/s, the truck tipping to 8
  degrees, slid off it in 4 to 8 seconds, and what the game did with a
  shove (its own, a throw aside) threw a rider off a deck that rose under
  them. On the flat, to 16 m/s, E105's carrying held.
- **Found,** each read by numbers in the run:
  - a character moved by its ground's velocity before the step is left
    over a deck that then rises or tips: the capsule stays upright, so on
    a deck tipped by an angle it stands `L(1 - cos)` over it, more than
    the millimetre Jolt counts as touching, reads as in the air, and falls
    back every second step, carried by nothing in between;
  - Jolt sweeps a character's move against every body where it is before
    the step (`CharacterVirtual::MoveShape`). A move at the deck's own
    velocity over a deck that slopes up ahead is stopped by the deck
    itself: from about 7 degrees at 10 m/s the character moved 0.000 m in
    its step, with one contact, the deck, and was left a step behind it,
    every step (the one-off slides of about a metre);
  - what a character stands on, rising under it, came at it along the
    contact's normal and was told as the body that shoved it.
- **Done** (`PhysicsWorld.cpp`): the body that carries a character is told
  to it as standing still while it makes its move (`StillCarrier`, set on
  every character as its listener; `still` names the carrier for the one
  move), and the move asked is the walk across that body alone; after the
  step the character is put where the place it stood at went, the whole
  of it and no longer the difference from a move already made, its
  contacts are asked again there and, not on the ground, it is set down
  on what is within 0.1 m under it (`kCarriedDownMetres`; walked off a
  deck's edge there is nothing, and it falls). One carried and read as
  off the ground after its move is told as grounded on its carrier, with
  the carrier's velocity as its ground's and its own velocity told in the
  world (across the carrier and with it). The fastest body that came at
  it is never the one it stands on. `carriedMove` is gone. No header
  changed: module ABI 198 as it was.
- **Verified** in this worktree's editor (GE 1241, Debug, no error), with
  Sands' branch built against it, a player's character (0.6 m wide,
  1.8 m tall) set down on the Dune Brush's deck, 1.649 m over the ground:
  - half pedal and 0.4 of its lock for 20 s, 157.5 m, off the flat site
    and over dunes at 10 to 13 m/s, tipped to 8 degrees: in the truck's
    own space the rider is at (0.000, 2.544 to 2.549, 0.001 to 0.002)
    throughout, and reads as standing on the truck every half second;
  - a walk on the deck, 2.91 m/s asked: 1.238 m across it in half a
    second from standing; a jump at 3.2 m/s rises 0.496 m, is 38 frames
    off the deck and comes down 0.115 m from where it left at a crawl,
    1.04 m with the truck turning at 10 m/s under it;
  - the truck braked to rest: the rider moved 0.013 m on it; walked off
    its edge: falls, and stands on the ground a second on;
  - a shove as before: Sands' Sand Kart at 7.97 m/s reads as what shoves
    a walker in its way and keeps 7.96 to 7.97 m/s.
  - Sands' whole motion sheet after it: a walker's five rows as before
    the mend to the digit; of forty-six vehicle rows twenty-one to the
    digit and the rest in a last digit or two (the most, a speed off a
    crest 7.65 m/s where 7.59), as those rows have differed between runs
    before.
  Not run: the fixtures of jolt-physics.md's M4; a character under a
  parent; two characters on one deck walking into each other; a carrier
  that is itself carried; a Mac. Nobody has ridden a deck by hand.

### 2026-12-08: a wheel takes no wall for its ground (the vehicle's wheel cast mended)

- **Why:** Sands' stage m4 (G87): its buildings met as they are drawn,
  the Sand Kart (450 kg, front wheels driven by the engine's push)
  driven at 7 m/s at a forward outpost's back wall, which stands on a
  rounded skirt, reared to 93 degrees and stood on its tail while its
  pedal was held, and came down to rest at 23 on two wheels. At flat
  walls it stopped level.
- **Found:** a wheel is `JPH::VehicleCollisionTesterCastCylinder`, and
  that cast answers the nearest thing the cylinder meets whichever way
  it faces. Jolt's ray and sphere testers pass by what is steeper than
  80 degrees (`mCosMaxSlopeAngle`); its cylinder's has no such limit.
  So a wheel run into a wall took the wall for its ground: its spring
  pushed the vehicle off the wall, the wheel's grip was along it, and
  the pedal drove the vehicle up it.
- **Done** (`PhysicsWorld.cpp`): `WheelCast`, that tester's own cast
  with a collector that passes by a hit whose normal is steeper than 80
  degrees from up (`CosSteepest`), unless the shape met is a
  heightfield (the engine's grounds, `AddGround`: a game's ground tiles
  among them): a cut in the ground is ground however steep, and is
  driven as it was. Every
  vehicle is made with it (`AddVehicle`). What a vehicle's own
  Colliders meet at the wall stops it, as before. No header changed:
  the module ABI as it was.
- **Verified** in this worktree's editor (Debug, no error), with Sands'
  branch built against it:
  - the Sand Kart driven with its pedal held at thirteen things of the
    test ground before and after: twelve rows at rest where they were
    within 0.03 m and a degree or two (a kerb of 0.2 m taken as before,
    -44.06 m at 6.2 m/s);
  - at the outpost's back it leans 39 degrees at most where 93, and
    stays so, nose up on the skirt and on its back wheels: the skirt's
    top, 0.4 m up and less steep than the limit, is a wheel's ground as
    a kerb's is. Half a second of reverse has it down. Kept open in
    Sands' plan;
  - Sands' whole motion sheet (66 rows: a walker's, four vehicles'
    pulls, brakes, circles, sweeps and digs, the board's) against the
    rows kept before the mend: 60 the same to the digit, and the six
    other the ones that differ between any two runs of one build (the
    board's tucked face, one of two ways; five of the heaviest
    vehicle's in their last digits). Run again at Sands' m5 on the
    editor built with master merged: the same six, four of the
    heaviest vehicle's five reading as in the first run (7 mm in a
    roll of 20.8 m the most of them), so those four may be the mend's
    or that vehicle's own second way; not traced.
  Not run: the fixtures of jolt-physics.md's M4; a vehicle on a mesh or
  a box Collider steeper than 80 degrees (a wheel now finds no ground
  there, where it stood on it before); a Mac.

### 2026-12-08: a character steps onto no body its push moves (E105's mend)

- **Why:** Sands' stage n2 (G87): its loose things made bodies (a cone
  of 2 kg and 0.4 m, crates, a barrel), a walker (E105's character: a
  capsule 0.6 m wide, `stepHeight` 0.35, `pushForce` 100) walked into
  a cone went up onto it and over, the cone not moved: the character's
  weight held it where it stood.
- **Found:** two things. `JPH::CharacterVirtual::ExtendedUpdate` tries
  a step up a stair whenever the character is stopped by a steep face,
  whatever body it is of, so a light dynamic body was a stair. And with
  that taken out, the capsule's round foot still rode up a thing it had
  tipped: a contact's solve turns its speed along the face, upward.
- **Done** (`PhysicsWorld.cpp`): a body the character's push moves is
  a dynamic one lighter than its `pushForce` holds up (`IsMovedByPush`:
  its inverse mass more than gravity over that force; 10.2 kg at
  100 N).
  `MoveCharacterWithStairs` is Jolt's `ExtendedUpdate` made of its own
  parts (the update, the step down that keeps it on a floor it walks
  off, the step up a stair) with one change: a steep contact with such
  a body makes no stair, and the step up is cast against everything
  but such bodies (`NotMovedByPush`). `StillCarrier::OnContactSolve`:
  what a contact with such a body leaves of the character's velocity
  keeps no more upward speed than it came with, but for the body it
  stands on. So it pushes the thing along, as the update's push did
  already, and stands on one it comes down on. `SCENE-OBJECTS.md`'s
  Character says so. No header changed: the module ABI as it was.
- **Verified** in this worktree's editor (GE 1247, no error), with
  Sands' branch built against it:
  - a walker walking 1.5 s into one of each of Sands' twelve loose
    kinds: a cone (2 kg) kicked 3.1 to 3.6 m at about 3.1 m/s, crates
    of 5 and 8 kg shoved 1.6 to 2 m, a barrel of 9 kg 2.7 m, the walker
    never on top of one; a crate of 30 kg stops it; a pallet of 18 kg
    and 0.14 m is stepped onto as a kerb is. A barrel of 12 kg and a
    drum of 14, over what the push moves, were climbed once tipped:
    Sands set them under ten kilograms;
  - Sands' whole motion sheet (66 rows) against the rows kept at its
    l5: 61 the same to the digit, the walker's five among them (its
    walk, its sprint, its walk in sand, its jump standing and
    walking), and the five other the heaviest vehicle's in their last
    digits, which differ between any two runs of one build.
  Not run: the fixtures of jolt-physics.md's M4; a character whose
  `pushForce` a game changes while it stands on a light body; a Mac.

### 2026-12-08: two tiles' shared edge is an internal edge (E94's mend)

- **Why:** Sands' stage o3 (G87), a line kept open since its stage l:
  its sandboard, a ball of 0.3 m slid by the game's forces, left the
  sand in short hops down a megadune's face of 20 degrees, 51 ticks of
  a ride's 360, where the ground falls at one slope.
- **Found:** every hop began a metre or two past a multiple of 32 m
  along the ride, on five lines: where one ground tile ends and the
  next begins. The tiles are one body made with Jolt's enhanced
  removal of internal edges (E94), which tells a shared edge by its
  vertices being the same within `mInternalEdgeRemovalVertexToleranceSq`,
  0.1 mm by default. Two tiles are two heightfield shapes, each
  keeping a sample in 16 bits over its own `lowest` and `range` and
  then in 8 bits within its own block of samples: the samples of a
  shared edge come out a part of a millimetre apart on a steep ground
  (a megadune's tiles have ranges of 20 to 28 m), so the second tile's
  border was a real edge to the ball, which it knocked up off the
  slope. On level ground the two agree and nothing was seen.
  Continuous detection was not it: the same ride with the ball's
  turned off was the same to the centimetre.
- **Done** (`PhysicsWorld.cpp`): the world's physics settings take
  `kSharedVertexMetres`, 2 mm, for that tolerance. It is read only
  where a body has enhanced removal on, which is the ground tiles'
  alone, and a tile's samples are no nearer each other than a game
  sets them (Sands' are 10 cm). A centimetre was tried and read the
  same as 2 mm. No header changed: the module ABI as it was.
  `SCENE-OBJECTS.md`'s Ground tiles says so.
- **Verified** in this worktree's editor (GE 1247, no error), with
  Sands' branch: the board's tucked ride of 12 s from the megadune's
  top on five lines 6 m apart, ticks off the sand before and after:
  51 and 11, 23 and 0, 60 and 12, 5 and 0, 10 and 0, each ride 1 to
  6 m longer; half a metre to either side of the first line, none
  (163.4 and 163.5 m). The two hops left are not at a tile's edge (one
  begins 0.45 m past it on a slope that does not change, one 9 m past)
  and were not traced further.
  Sands' whole motion sheet, twice and the same to the digit both
  times, against its rows of before: 56 of 66 the same. The board's
  upright ride down the megadune has no tick off the sand where 30
  (182.14 m where 182.17) and its tucked ride 11 where 55 (161.70 m
  where 160.06; 20.76 m/s at twelve seconds where 19.88), its carve's
  row another by its skid; the Sand Kart sweeps 0.1 % less a metre
  (423.9 kg where 424.4), and six rows differ in their last digits.
  Not run: the fixtures of jolt-physics.md's M4; a Mac.

### 2026-12-09: a sleeping vehicle's wheels are not cast at every step

- **Why:** Sands' stage p (G87, its costs). In a development export
  its test ground, four vehicles standing and three of them asleep,
  stepped the engine in 2.5 ms a substep where a world with no
  vehicle steps in 0.06, and seventy-two more bodies at rest added
  nothing to tell.
- **Found:** Jolt's vehicle (`VehicleConstraint::OnStep`) tests every
  wheel at every collision step whether its body is awake or asleep
  (`mNumStepsBetweenCollisionTestInactive` is 1 unless set), and the
  engine's test (`WheelCast`) is a cylinder the wheel's size cast
  down the suspension: at a game's ground of 10 cm samples, a few
  hundred cells under a wheel 3.4 m across. Nothing such a test finds
  wakes the vehicle, the ground being a still body.
- **Done** (`PhysicsWorld.cpp`): a vehicle is made with thirty
  collision steps between two tests of a wheel while its body sleeps
  (`kSleepingWheelTestSteps`; a quarter of a second, Jolt taking a
  wheel a step in turn), and `WheelCast::PredictContactProperties`
  leaves a sleeping vehicle's wheel as its last test found it. Jolt's
  own prediction for a step with no test puts the contact on the last
  test's plane under the edge of the wheel's width and reads the
  spring from there, another point and length than the cast's though
  nothing moved, and a game reads both (`ReadVehicle`). Awake, every
  wheel is tested at every step as before. No header changed: the
  module ABI as it was. `SCENE-OBJECTS.md`'s Vehicle says so.
- **Verified** in this worktree's editor (GE 1249, no error), with
  Sands' branch, its test ground standing, `measure_physics` over 240
  steps: 0.18 to 0.19 ms a substep at the median (0.64 to 0.73 at the
  95th, a step that holds a big wheel's test) where 2.75 to 2.91
  (3.27 to 3.36). Each vehicle driven in a circle while the others
  sleep, which could not be read apart before: the Sand Kart 0.35,
  the Dune Brush 0.55, the Dune Auger 0.99, the Dune Drinker 2.8 to
  2.9 ms.
  A sleeping Dune Drinker woke when the sand by its wheel was swept
  on foot. Sands' whole motion sheet against its kept rows
  (`o3-2026-12-08.json`): 63 of 66 the same to the digit. The three
  that differ are the Dune Drinker's, whose rows do not repeat from
  run to run with the mend or without it (its seven rows four times
  each way: five of them came out two or three ways without, six
  with; its sweep's was one four times without and four with, 314,299
  to 316,532 kg). It stands for some three seconds after the test
  ground is laid before it sleeps, its tracks pressed under it.
  Without the prediction left out, fourteen rows differed, the
  sandboard's among them, which no vehicle touches: a sleeping
  vehicle's wheels read another spring and place every step, and the
  game hands those to its Core.
  Not run: an export (Sands' stage p reads it there); a vehicle
  asleep on a body that is taken from under it; a Mac.

### 2026-12-09: an awake vehicle's wheels are cast by how far they roll

- **Why:** with the sleeping vehicles' casts out of the step (the
  entry above), each of Sands' vehicles driven alone could be read:
  the Sand Kart 0.35 ms a substep, the Dune Brush 0.55, the Dune
  Auger 0.99, the Dune Drinker 2.8 to 2.9, in this worktree's editor.
  The Dune Drinker's six wheels are 3.4 m across and 1.7 wide, twelve
  casts a substep at some twelve hundred triangles of the game's
  ground each; sixteen may drive at once in a room, which the host
  steps.
- **Done** (`PhysicsWorld.cpp`, `AddVehicle`): a vehicle with a
  `topSpeed` is made with as many collision steps between two tests
  of a wheel, awake, as it takes at that speed to roll a quarter
  (`kAwakeWheelTestRadii`) of its smallest wheel's radius, one at the
  least and four at the most (`kMostAwakeWheelTestSteps`), Jolt
  taking a wheel a step in turn and keeping the contact between two
  tests on the plane the last one found. A wheel is tested by how
  far it rolls for its size: a Sand Kart's of 0.2 to 0.29 m at 16 m/s
  rolls half its radius in one collision step and is tested at every
  one as before, as are the Dune Brush's and the Dune Auger's; the
  Dune Drinker's of 1.69 m at 14 m/s is tested every third. No header
  changed: the module ABI as it was. `SCENE-OBJECTS.md`'s Vehicle
  says so.
- **Verified** in this worktree's editor (GE 1249, no error), with
  Sands' branch, `measure_physics` over 180 steps, each vehicle driven
  in a circle on its test ground: the Dune Drinker 1.2 to 1.75 ms a
  substep at the median where 2.8 to 2.9; the Sand Kart 0.35 to 0.39,
  the Dune Brush 0.54 to 0.62, the Dune Auger 0.91 to 1.0, as before.
  The Dune Drinker's seven rows of Sands' motion sheet, four times
  (they do not repeat from run to run, the entry above): its pull
  36.30 to 36.33 m where 36.32 to 36.33, its circle 50.28 to 50.29 m
  across where 50.29 to 50.30, its crawling circle 40.76 where 40.74
  to 40.75, its brake 13.36 m and its speeds the same, its sweep
  313,734 to 314,279 kg where 314,299 to 316,532, its dig 222,635 to
  222,648 kg where 222,602. Sands' whole sheet against its kept
  rows (`o3-2026-12-08.json`): 57 of 66 the same to the digit. The
  Dune Drinker's seven differ as above. Two more take the other of
  the two values each has been seen to give (the sandboard's carve
  5.09 m/s after it where 5.17, the Sand Kart's sweep 424.4 kg a
  metre where 423.9, the pair the entry of 2026-12-08 has the other
  way round; the first try at the entry above gave the same two):
  neither is a vehicle this changes. How the Dune Drinker comes to
  rest on a test ground just laid reaches them by a way not traced,
  Sands' to look into (its stage p3).
  In a development export, with both mends: the test ground standing
  0.09 ms a substep, the Sand Kart driven 0.20, the Dune Brush 0.40,
  the Dune Auger 0.78, the Dune Drinker 1.4 to 1.6.
  Not run: the Dune Drinker driven by a person; a vehicle faster
  than its `topSpeed` down a slope; a Mac.

### 2026-12-09: a character's inner body is not counted awake

- **Why:** Sands' stage p3 (G87, its costs). Its test ground, four
  vehicles standing, read one body always awake (`game.physics.bodies`:
  3 asleep of 4 moving), taken for a vehicle that never sleeps.
- **Found:** every vehicle sleeps within three seconds of the ground
  being laid (each one's own `awake`, `game_body`). The body awake was
  the player's character: Jolt's `CharacterVirtual` keeps an inner body,
  a kinematic one, that never sleeps, and `AwakeBodyCount` counted every
  active rigid body.
- **Done** (`PhysicsWorld.cpp`, `AwakeBodyCount`): the active bodies
  that are dynamic are counted. No header changed: the module ABI as it
  was.
- **Verified** in this worktree's editor (GE 1249), Sands' test ground
  standing: 4 asleep of 4 after three seconds, where 3 of 4; each
  vehicle's own flag as before. Not run: a Mac.

### 2026-12-09: a pass's CPU time beside its GPU time

- **Why:** Sands' stage p4: with sixteen sweeping, the draw's CPU was
  9.9 ms at the median and 37.7 at the 95th in a development export,
  and nothing said where; the passes had GPU times only.
- **Done** (`RenderTiming.cpp`): each pass's CPU time, from its
  `BeginPass` to its `EndPass`, every frame. `measure_render`'s and
  `get_state`'s `passes` have `cpuMs` beside `gpuMs`, and
  `cpuOutsidePassesMs` is the draw's CPU that no outermost pass held:
  what a game's own `Render` does before and after the renderer's
  passes, and the driver's waits outside them. `measure_render`'s
  description says so (`GameHostCommands.cpp`). No header changed.
- **Verified** in a development export of Sands (GE 1249 with it, its
  window 3,840 by 2,161, sixteen driving and sweeping): every pass's CPU
  under 3 ms together; outside them 15.6 ms of the draw's 19.1 with
  vsync and 7.2 of 10.0 without, most of it Sands' own writing of its
  sand before the passes (its stage p4). Not run: a Mac, where the GPU's
  passes are not timed and the CPU's are.

### 2026-12-09: a ground tile's write hands over what changed

- **Why:** Sands' stage p4. With sixteen sweeping, its draw's CPU had
  spikes of 20 to 75 ms (`cpuOutsidePassesMs`, the entry above), and
  most of the 95th was the game's ground tiles following the sand:
  32 writes a frame at the median and 95 to 140 at the 95th, 1.9 ms at
  the median and 9.6 to 14.8 at the 95th, in a development export.
- **Found** (the game counting, for one run, what it handed over): a
  frame's rectangles held 26,000 to 58,000 samples at the median and
  300,000 to 540,000 at the 95th, of which 40 per cent changed at the
  median and a quarter at the 95th, the rest the rectangle round
  changes scattered in a chunk (sand flowing here and there). A write's
  cost is its area: Jolt's `SetHeights` quantizes the samples again and
  works out their edges.
- **Done** (`SceneService::WriteGroundTile`): the samples are compared
  with the engine's copy as they are taken, and only the squares of 16
  samples in which one changed are handed to the physics world, a run
  of them along a row at a time; a write that changes none is nothing
  and wakes nothing. `SCENE-OBJECTS.md`'s ground tiles say so. No
  header changed.
- **Verified** in a development export (GE 1249 with it, Sands' branch,
  3,840 by 2,161, sixteen sweeping, the same run as before it): the
  tiles' writes 1.6 ms at the median and 7.2 at the 95th where 1.8 and
  9.9 with vsync, 0.9 and 10.6 where 0.9 and 12.3 without, for as many
  samples changed (some 70,000 and 100,000 at the 95th): a quarter less
  for each one changed. What is left is the changed samples themselves.
  Sands' motion sheet whole, twice, against its kept rows
  (`o3-2026-12-08.json`): four rows moved in their last digits, the
  same way both times, each a vehicle on sand a tile followed (the Sand
  Kart's climb of a ledge 0.020 m aside where 0.019, its dig 11,643.4 kg
  where 11,643.2, the Dune Brush's sweep 133,891.6 kg where 133,890.8,
  the Dune Auger's 202,146.0 where 202,153.5): a sample quantized again
  at another edge of a write, and a body no longer woken by a write that
  changed nothing. The rest as before (the rows that differ from run to
  run, Sands' p3). Not run: a Mac.

### 2026-12-09: a vehicle set down anew is as it was made

- **Why:** Sands' motion sheet gave the Dune Drinker's seven rows
  otherwise on every run (its stage p3), and with them the step's
  number its wheels were tested on: since its p2 a vehicle awake tests
  its wheels by how far they roll, the Dune Drinker every third step,
  by Jolt's own count of the constraint's steps
  (`VehicleConstraint::mCurrentStep`).
- **Found:** a placement (`SceneBodies::Place`, a game's teleport or
  its righting) set the body down and left the constraint as it was:
  how fast each wheel turned, how far each spring was out and what it
  touched, the engine's and the gearbox's turn, and the count of
  steps. So a vehicle set down for a row went on from whatever it did
  before. The count itself begins at a hash of the body's index
  (`Hash64(GetIndex())`), wherever Jolt's list of bodies had room when
  the vehicle was made, so the same vehicle made again tested its
  wheels on other steps. Mending the count alone at a placement left
  the rows as unrepeatable as before (four runs, four ways).
- **Done** (`PhysicsWorld`): the vehicle's constraint state is written
  when it is made (Jolt's `SaveState`), its count of steps, the last
  thing in it, set to nought and read back at once; `SetVehiclesDownAnew`
  reads that state back into the constraint, the keys held kept, and
  `SceneBodies::Place` calls it after `SetPose`. A body that is no
  vehicle's is nothing to it. One function added to `PhysicsWorld.h`
  (not the SDK's); the module ABI as it was.
- **What it changes for a game:** a vehicle set down at a place starts
  with its wheels still and its springs out, as on the step it was
  made, and an awake vehicle that tests its wheels every few steps
  tests them on the same steps after the same placement. A vehicle
  driven and never set down is as it was but for which steps its
  wheels are tested on (the count's beginning).
- **Verified** with Sands' branch of this work's name (GE 1253, the
  space's editor): the Dune Drinker's rows alone, five runs, roll,
  circle, sweep and dig the same to the digit in all five, the pull,
  brake and crawling circle within 1 to 13 mm of each other (four
  runs before it: all seven rows differed, the sweep's hopper by
  2,500 kg); the sheet whole twice, its 66 rows the same both times
  but the two that take one of two values by the run before them
  (Sands' p3), the Dune Drinker's seven among the same. Against the
  whole sheet before it, only the Dune Drinker's seven rows moved.
  Not run: a Mac.

### 2026-12-09: a frame's ground tiles written side by side

- **Why:** Sands' bodies' ground tiles follow the sand (its G87 p7):
  with sixteen sweeping in a development export at 3,840 by 2,161 the
  tiles took 15.8 to 18.9 ms of the draw's CPU at the 95th, the
  engine's part of it (`WriteGroundTile`) 9.3 to 11.3 ms. Timed inside
  the engine (a probe, taken out), 2 s of that: the compare with the
  copy 14 ms, the heights filled 8 ms, Jolt's `SetHeights` 220 ms
  (7.3 million samples in 12,000 runs), the compound and the body
  told 3 ms. So the cost is Jolt's writing of the shape, sample by
  sample, not the calls: handing a tile's runs over in one call, tried
  first (the compound and the body told once for them), changed
  nothing measurable.
- **Done** (`PhysicsWorld::UpdateGroundTiles`, `SceneService::
  WriteGroundTiles`): a game hands a frame's writes over at once, each
  with its tile's whole grid; the engine compares each with its copy
  as before (only the squares of 16 that changed), and writes each
  tile's runs into its own shape as a job of the physics pool's (each
  with memory of its own; one tile's shape is no other's, and no step
  runs meanwhile), then tells each changed shape's compound, each
  ground's body once, and wakes what rests where each changed.
  `WriteGroundTile` is a batch of one. A tile named twice is one
  update. `GroundTileWrite` and `WriteGroundTiles` are new in
  `SceneService.h`, so the module ABI is 200 (199).
- **What it changes for a game:** nothing a body meets: the shapes end
  as they did, and the same bodies are woken. Sands' motion sheet,
  its 66 rows, the same as before to the digit, twice.
- **Verified** with Sands' branch of this work's name (the space's
  editor, a development export of it at 3,840 by 2,161, sixteen
  sweeping, five runs against four before): the engine's part at the
  95th 2.4 to 3.0 ms where 9.3 to 11.3, the tiles' 8.5 to 10.3 where
  15.8 to 18.9, the draw's CPU 18.6 to 22.7 where 27.3 to 31.7 and the
  frame 41.8 to 44.6 where 51.4 to 57.0. Not run: a Mac.

### 2026-12-09: a ground layer's ripples winding far off, and its crumbs (E106)

- **Why:** Sands' G89 b (its D250): the game drawn toward the user's
  round-5 pictures of the ground ("biz direkt, oyunda burdaki görümlere
  yaklaştıralım ... ışıklandırma, shader, material, texture vs vs"), the
  user's "devam, b aşamasına geç" for its stage b. The pictures' sand is
  rippled as far as the eye goes and sheds crumbs on the clay beside its
  edge. The large set could only lie as long even lines (E75), the look
  the user turned down on 2026-12-01, and nothing lay beside an edge.
- **Done:** the entry E106 above. `GroundLayerSpec::largeRippleCalm`
  (1, as before) is handed to the large set's `GroundLayerRipplesOf` in
  the place of its fixed 1; `crumbSpacingMetres`, `crumbMetres` (0, none)
  and `crumbAmount` lay `GroundLayerCrumbAt`'s crumbs in the ground
  layer's main pass, where it does not lie, by its smooth cover at each
  square's middle, and are taken off the layer's ripples, lip, stones
  and pebbles (`laid`, the cover less the crumbs). Checked by
  `GroundLayer::IsValid`. The main pass's last literal was 16,642 bytes
  and is two now (MSVC's limit, the largest 14,617). SCENE-OBJECTS.md
  says them; module ABI 200 on its branch, 204 at the merge (master's
  G87 p7 took 200 meanwhile).
- **Verified** in this worktree's editor (GE 1250, no error) with Sands'
  branch `claude/game-ground-concept-4d760f` built against it, its
  `game_sand` carrying the four numbers, shot from the six views of its
  G89 and two by a sand edge at 1920 by 1080: at calm 1 the large set
  (50 cm, 3 cm) is straight parallel ribs past ten metres, at 0.3 to
  0.35 it winds and breaks off as the small set does; crumbs of 1.25 cm
  in 5 cm squares lie along the edge a few to a metre, each lit with a
  shadow, and none farther than the shots' few metres; at 6 cm squares
  and 1.5 cm, fewer. Sands' values written in its `SandSpecOf`, then the
  project opened again with two of them set otherwise by hand: the
  spec's came back. The clay floor's and the road's colours, sampled at
  fixed points, the same as before to the digit.
  Not run: a Mac; a layer at a texel other than Sands'; the frame's
  cost (Sands' rule: performance near the end).

### 2026-12-09: what stands lit apart from the ground (E107)

- **Why:** Sands' G89 c (its D250), at the user's "Evet, c'ye geç": what
  stands shaded softly and warm, as in the round-5 pictures. Measured
  from the office view at 11:00 against r5-29 (luminance of the picture,
  game against picture): the chimney's shade side 0.036 against 0.097,
  the shadow under the left block's ledge 0.016 against 0.045, the sand
  0.279 against 0.277. So the walls' shade wanted two and a half times
  the light and the ground none. `fillStrength` 1.9 with a warm
  `shadeColor` lifted the walls but took the evening's sand from #B53B2D
  to #E9412C (the picture's #A43928) and the noon floor from #8B3B31 to
  #9A3C2C; `bounceColor` black or #FFA070 changed no pixel, the fill on a
  mesh being the world cube's (`cubeFill`, on by default); a wide soft
  `cel` step dimmed the walls, a wall turned to an 11 o'clock sun having
  more of it than level ground.
- **Done:** the entry E107 above: three fields in `EnvironmentSpec`, read
  and written by `SceneParser`, listed and set by `SceneGame`'s
  environment fields and look table, `set_light_style`'s three, the
  Architect's prompt and architecture.md; in the shader the fill times
  `u_standingFill` and the shade's tint and amount the standing ones on
  `standing`; `ResolveLightStyle` resolves them as it does the shade's,
  and the ramp turns both shades off. The literals stay under MSVC's
  16 KB (the largest 14,617; the prompt's 15,265). Module ABI 201.
- **Verified** in this worktree's editor (GE 1250, no error) with Sands'
  branch `claude/game-ground-concept-4d760f` built against it, at 1920 by
  1080 from the same office view: unnamed, every sampled point equal to
  the build before to the digit; Sands' values (`standingFill` 1.8,
  `#E8784A` at 0.7) take the chimney's shade side to 0.072, the ledge's
  shadow to 0.040 and the plinth to 0.089 (the picture's 0.089), its hue
  #843028 (the picture's #913E2D; the scene's warm tint everywhere had
  made it a pinkish #864446), while the sand, the floor, the road and the
  asphalt in all six of G89's views are the same as before to the digit.
  An edit by `set_light_style` with the run stopped saved the three and
  read them back (1.8, #E8784A, 0.7). Not run: a Mac; Cities.

### 2026-12-09: the hours' brightness (E108)

- **Why:** Sands' G89 d (its D250), at the user's "Evet, d'ye geç": the
  evening and the night toward round 5's r5-25 and r5-26. Measured at
  16:36 from G89's evening view with the paint near white (luminance,
  game against picture): the sky overhead 0.51 against 0.69, the lit
  sand 0.15 against 0.11; drawing the exposure down to the picture's
  sand left the sky darker still, and the paint could go no whiter. By
  night at 20:00 the clay floor in the low moon's shadow wanted the fill
  three times the sky's to reach the picture's 0.027, which lit the
  sand past the picture's too.
- **Done:** the entry E108 above: `GroundLayer::SetNight` takes a
  brightness and the ground layer's night hue is drawn times it; the
  paint's `brightness` in `EnvironmentSpec`, read and written by
  `SceneParser`, listed and set by `SceneGame`'s environment fields and
  look table, `set_sky_paint`'s argument, the Architect's prompt (its
  literal 15,393 bytes, under MSVC's 16 KB) and architecture.md; in
  `ResolveSkyPaint` the three colours times it, so the air's horizon,
  which is the paint's, follows. Module ABI 203 on its branch, 204 at
  its merge into master.
- **Verified** in this worktree's editor (GE 1250, no error) with Sands'
  branch `claude/game-ground-concept-4d760f` built against it, at 1920 by
  1080: with both at 1, the four day views of G89 at 11:00 against the
  build before differ in under 1 % of their pixels (the dust and the
  flag moving; the close view in none). Sands' values (the sky 5 times
  under a low sun, the night's sand 0.6) take the evening's sky
  overhead to 0.69 (the picture's 0.69) over lit sand of 0.13 (0.11),
  and the night's sand to 0.061 (0.056) beside a floor of 0.023 (0.027).
  Not run: a Mac; Cities.
- 2026-12-10: E109 on branch `claude/ground-concept-match`, for Sands'
  G90 c: `crumbReachMetres` strews a ground layer's crumbs out from its
  edge, thinning by four rings of coverage reads and lying in drifts.
  Built in this worktree (GE 1257, Debug, the log with no error) with
  Sands' branch against it; shot by a dune's foot at 11:00 from the clay
  side and from G90's close view at reaches 0.6 and 1 m, crumbs of 1.5
  to 2.5 cm in squares of 6 to 12 cm: thinning out to the reach, in
  heaps after the drifts were added, where before they stood in a grid.
  Sands' six measured views under a held sky: no region of the 33 moved
  past its noise but the one the clouds' noise already moves (the far
  sand from above). Not run: a Mac; Cities; the frame's cost.
- 2026-12-10: E110 on branch `claude/ground-concept-match`, for Sands'
  G90 d: `largeRippleFarMetres` and `largeRippleFarShare` hand a layer's
  large ripples to their tone from afar, and `SetSmallRippleLift` gives
  the small ones back what the scarps take. Built in this worktree (GE
  1257, Debug, Recorded as built 0711419e9f2f) with Sands' branch against
  it; Sands' six measured views under a held sky: from above the sand's
  fine and middle detail 2.83 and 1.68 times the picture's to 1.34 and
  1.01 (far 30 m, share 0), the evening's near sand 0.42, 0.39, 0.64 to
  0.87, 1.16, 1.24 (lift 1 under a low sun), the noon's views as they
  were. Not run: a Mac; Cities; the frame's cost.
- 2026-12-10: E111 on branch `claude/ground-concept-match`, for Sands'
  G90 f: a ground layer's road drawn toward its dust's colour from afar
  (module ABI 207). Verified in this worktree's editor (GE 1257, Debug,
  Recorded as built ad7ee1d5b842) with Sands' branch against it, its six
  measured views under a held sky: from above the asphalt's dE00 9.0 to
  4.0 and its fine and middle detail 1.38 and 1.56 times the picture's to
  1.04 and 1.15 (15 m, three quarters, `#59564F`); the near asphalt as it
  was (3.8). Not run: a Mac; Cities; the frame's cost.

### 2026-12-10: a ground layer's smooth cover read with no array (E112)

- **Why:** Sands' G87 p8, at the user's "buna başlayalım" (2026-12-10)
  of the ground pass on a lesser machine: on the second PC (RTX 2070
  SUPER, Ryzen 5 3600), version 50's ground pass in a new game's first
  view was 30 to 33 ms of a GPU frame of 40 to 41, version 48's 18.
- **Found** (each read in a development export on that machine, the
  whole display, 2,560 by 1,441, three readings of 3 s each, two rounds):
  Sands' G89 values set back to version 48's took off 2.7 ms (the large
  ripples), and every `set_raster_debug` switch, flipped alone, took off
  in version 50 1.5 to 1.75 times what it took off in version 48 (the
  heightfield's detail 6.8 against 4.2, the sun's shadows 1.3 against
  0.9). A build with the crumbs' block of E106 compiled out drew the pass
  in 18.7 to 20.0 ms; one with the large set's calm a constant again, 1
  to 1.5 ms less, as calm 1 is; one carrying the crumbs' values to their
  uses no further (each read again where used), 30.5 to 33.0; one with
  any one use of them dropped, 28.8 to 30.7. NVIDIA's program binary
  (read on an RTX 5080) declared 29 local blocks in the object program
  without the array of sixteen where 35 with it.
- **Done:** the entry E112 above, in `GroundLayerGlsl.cpp`.
- **Verified** in this worktree's editor (GE 1257, no error) with Sands'
  branch of the same name built against it, then in a development export
  of it: on the 2070 the ground pass 12.8 and 16.3 ms in two rounds where
  version 50's export, read between them, drew it in 30.5 and 33.0; the
  GPU's frame 21.0 and 23.6 where 40.4 and 41.1. On this PC, the hour
  held at 13:00, the player stood where a vacuum's three strokes had cut
  to the highway under the sand, its cracks holding sand and crumbs, the
  frame with what moves by itself turned off: against the program before,
  in its own export, 19 of 518,400 pixels differ, by at most 2 of 255
  (the JPEG's), besides the hint's words at the bottom; two runs of each
  the same. Not run: a Mac; Cities; a GPU of another maker.

### 2026-12-14: a worktree's Play kept out of the developer's saves (E7a)

- **What was wrong:** a worktree's editor played in the developer's
  `%LOCALAPPDATA%\desert-sweepers-dev\saves`, found while a Sands tool was
  tried in one. `KeepsGameSavesApart` looked for the checkout's `.git`
  beside `ghost-engine-workspace`, and took a build whose workspace was not
  there for the main checkout's; since Windows builds lie in
  `archive/releases` with their data elsewhere (2026-12-13), a fresh
  worktree has no workspace.
- **Done:** `Constants::DevelopmentCheckoutDirectory`, the checkout the
  build's resources name, there with or without its workspace. Where a
  Mac's data is (`DevelopmentWorkspaceDirectory`) is as it was.
- **Verified:** `Constants.h` before and after, compiled into a program in
  a made-up bundle: of a worktree and a main checkout, each with the
  workspace and without, only the worktree without one changed, from
  shared to apart; the main checkout shares in both, and `GHOST_DATA_DIR`
  keeps apart in all. In this worktree's own editor, built with no
  workspace beside it, Sands' Play names a save under
  `Ghost Engine Dev (<name>)/work/game-saves/`, and the developer's
  folder is as it was, file for file. Not run: a Mac.

### 2026-12-14: a model material's own soft light (E113)

- **Why:** the user, of Sands' Sand Officer beside Meshy's picture of it:
  "hala referansdaki gibi berrak, aydınlık durmuyor", and of the trial
  with this light: "anladım, güzel. merge and push".
- **Done:** the entry E113 above.
- **Verified** in this worktree's editor (GE 1301, Debug) with Sands'
  branch against it, the figure held at one place and hour: the head's
  side, top to bottom, within about 15 of 255 of Meshy's preview where it
  had been about half as bright; the side in the shade as clear as the one
  in the sun; by night brighter than before and still of the night. Not
  run: a Mac; Cities; the frame's cost (one uniform, a branch on it).

### 2026-12-15: an outline on a ground layer's ground (E114)

- **Why:** the user, of the ring Sands drew where a tool will cut:
  "highlight çok kalitesiz duruyor"; of three drawn on its frames, the
  line with a thin light inside it ("B, ince ışıklı").
- **Done:** the entry E114 above.
- **Verified** in this worktree's editor (GE 1307) with Sands' branch
  against it: the line whole on sand, clay and a road's mesh, round a
  6 cm circle and a 1.6 m one, from 1.7 to 4.5 m, by day and by night,
  before and behind what stands on it. On an RTX 5080 at 1,920 by 1,080
  the ground's pass differs by at most 0.02 ms with the outline and
  without it; a build with its GLSL taken out drew the pass in 2.25 ms
  where this one drew it in 2.29, less than two runs of one build differ.
  Not run: a Mac; Cities; a slower GPU, where the object program's
  registers told before (E112).

### 2026-12-15: puffs turned, lit from six ways, and moved by their own motion (E115, E116)

- **Why:** the user, of Sands' particles: "particle'lar genel olarak
  güzel durmuyor" and whether the engine's system was up to the
  industry's; after a trial in the game against Effekseer and the
  others, "Evet, başla".
- **Done:** the entries E115 and E116 above.
- **Verified** in this worktree's editor (GE 1309) with Sands' branch
  against it, driving the Sand Kart over the dunes: the wheels' dust a
  lit, turning lump at 10:30 and the sand's own red at 16:36, where the
  fill alone had drawn it khaki; the puffs' pass 0.06 ms on the GPU and
  one draw for two pictures and the blown sand (it had been one a
  picture between them); the Wheel Kick selected in the stopped Scene
  view throwing about thirty puffs that move from frame to frame. Not
  run: a Mac (four picture units from 12, which a Mac's sixteen hold);
  Cities. Merged into master at the user's "Evet, merge et", with Sands'
  G96 (GE 1310); the performance guard kept its first baseline on this
  machine and compared nothing.

### 2026-12-15: wheels that turn under the rolling drag (E117)

- **Why:** the user, of Sands' Sand Kart: "sand kart'ın tekerleri
  dönmüyor?"; of two fixes offered (the game turning the drawn tyre by
  the speed, or the engine's drag made a force), "2".
- **Done:** the entry E117 above.
- **Verified** in this worktree's editor (GE 1310) with Sands' master
  against it: the Sand Kart's wheel turning and its rim at the kart's
  speed (2.66 m/s and 2.66 backing, 5.80 and 5.80 ahead); the motion
  sheet of the four vehicles, master's engine and this one, every row
  within about 1 %. Two tries before it are told in the entry: the drag
  as a torque against each wheel's turning (a heavy vehicle lost most of
  its drag through Jolt's light wheel, the Dune Auger rolling 91 m where
  21), and the force on a wheel the hand brake held as well (the Dune
  Brush stopping in 14.1 m where 16.1). Not run: a Mac; Cities; a
  guest's view in a room, whose wheels the game turns by the speed.
  Merged into master at the user's "devam et" (GE 1311).

### 2026-12-15: BC7 where it belongs in an export (E118 a)

- **Why:** measuring KTX2 against the engine's own encoding for Sands'
  download, 29 of export 54's colour and data images were found past
  E65's BC7 rule and shipped BC1, where the editor that drew them keeps
  19 of them BC7. The user, told the three things E118 does: "evet,
  başla".
- **Done:** the entry E118 a above.
- **Verified** in this worktree's editor (GE 1311) with Sands'
  `claude/funny-torvalds-1dc8bb` (its master): a Windows development
  export, its bake's report ("530 encoded now, 30 BC7 (taken by the
  player)"), its `texture-cache` read file by file (BC1 183, BC5 317,
  BC7 30; export 54's held no BC7), and the export run from the editor
  (`run_export`): "317 read as they were kept", no folder of its own
  written, `stop_export` exit 0. Not run: a Mac, and a Mac's export for
  Windows (whose bake now encodes everything itself).

### 2026-12-15: the images left out of an exported model (E118 b)

- **Why:** the user's "evet, başla" to E118; of Sands' export 54, 408 MB
  of its models' 466 MB were images the player only hashes once its
  `texture-cache` holds them.
- **Done:** the entry E118 b above; BUILD.md's "An export's images".
- **Verified** in this worktree's editor (GE 1311) with Sands: a Windows
  development export (38 s, its bake taking all 530 images as kept),
  its models checked against their sources file by file, and the export
  run from the editor through its title into a new game: every image
  read as shipped, none encoded, no error, exit code 0. Not run: a Mac;
  a `.gltf` (left as it is); a project with `"exportKeepsModelImages"`.

### 2026-12-15: E118 merged, its meshes' compression dropped

- **Why:** the user, told c's measure (5 MB off a 304 MB download
  without loss, 25 MB with quantized normals, for a decoder, an encoder
  and a look at the shading): "c'yi bırak, a ve b'yi master'a
  birleştir".
- **Done:** E118 c dropped; a and b merged into master (GE 1312).
  Every editor's `texture-cache` is encoded again once, as an editor
  first draws a project after it (`kEncoderVersion` 4); the files kept
  by 3 stay on disk, unread, until deleted by hand.

### 2026-12-16: a ground layer's colour beneath its dry crust (E119)

- **Why:** Sands' user: "oyunda kazıdığımız yerin altındaki kum farklı
  renkte olsa?", then "A'yı dene" (damp sand beneath) and the numbers
  they set on its prototype.
- **Done:** the entry E119 above; SCENE-OBJECTS.md's marks.
- **Verified** in this worktree's editor (GE 1313, ABI 215) with Sands'
  `claude/sand-color-layers-516fa6`: spoon passes, a shovel's lane of
  one and two passes, a hole to the clay and a vacuum's crater cut by
  `game_stroke`, shot with `deepAmount` 0 and 0.7 from the same place at
  10:00 in the sun, close and from further, and at 17:18 in a dune's
  shade: the cuts' floors and walls a deeper warm orange, a thin dry band
  at the walls' tops; wet all over (`game_weather` wetness 1) the two
  pictures differ by at most 6 of 255. Not measured: its cost, a few
  operations a pixel on marked sand alone; not seen: a Mac.

### 2026-12-16: E119 merged

- **Why:** Sands' user, shown the cuts with and without it: "Evet,
  birleştir".
- **Done:** merged into master with Sands' G101 by merge-all (GE 1314,
  module ABI 215); its verify built the editor, Sands' module and passed
  the performance guard (nothing worse than the baseline).

### 2026-12-16: dust that casts shade, and long balls (E121)

- **Why:** Sands' user, of the wheels' dust: "videodaki hissiyattan çok çok
  uzak. [...] ciddi profesyonel bir şekilde mimik'leyelim, gerekirse motor
  update'i de yapalım".
- **Done:** the entry E121 above; SCENE-OBJECTS.md, architecture.md.
- **Verified** in this worktree's editor (GE 1314, ABI 216) with Sands'
  branch of the same name: the Sand Kart and the three big sweepers driven
  and slid on sand from the driver's camera and from above, at 10:00, 16:24,
  17:48 and 22:30: the ground dark under the dust and between its ropes, the
  far side of a rope darker, no shade after the sun is down but the moon's.
  Cost on an RTX 5080 at 1473 x 829 (mean, 1,250 puffs): the map 0.24 to
  0.30 ms of the GPU and 0.03 of the CPU. Not measured: a slower graphics
  card; not seen: a Mac, whose GL must blend RGBA32F.

### 2026-12-16: ribbons of dust tried and taken out (E121)

- **Why:** Sands' user found puffs too much in pieces, then drove every
  version made and chose the long balls of the entry before this.
- **Done:** a third particle mode, whole ribbons of dust marched through
  (d2c796c, 44e3731), and a puff's `longerEnd` (c56f59d), made and taken out
  again, since nothing uses them; they are in this branch's history. The
  engine is what E121's entry says.

### 2026-12-16: E121 merged

- Merged into master at the user's "evet, ikisini de master'a birleştirip gönder", with Sands' branch of the same name.

### 2026-12-19: the floor in relief (E123)

- Built on branch `elegant-hofstadter-f710d5` for Sands' paving (G115): parallax occlusion, its own shadow and its fill by depth for a ground layer's bare floor, its height in the metal-roughness map's blue; module ABI 217.
- The first march showed a saw's teeth along a joint's edge: the crossing is now halved down five times between the last two steps, and the shadow takes 16 steps. An 8-bit height drew streaks on a stone's level top under a low sun; the game's map keeps its tops level or gently tilted.
- `floorFill` and `floorSun` (b) change little at noon under the scene's auto exposure, the floor being lit from above; they are kept at 1 in Sands.
- Verified in this worktree's editor with Sands' branch of the same name: the editor built three times with no error (the last with b), the object program's longest literal 15,291 bytes of MSVC's 16,384; Sands' module built against ABI 217; its paving shot from the same places with `floorReliefMetres` 0 and 0.03 at 11:00, 16:36 and 20:00: at 0.03 a stone's edge hides its joint, a higher stone shades its neighbour, and the joints are darker; at 0 the paving lies level, lit by its normal map alone (the two differ by 16, 15 and 10 of 255 on average over the floor).
- Merged into master on 2026-12-19 at Sands' user's "master'a merge et ve push et", before Sands' G115. Verified by merge-all on the branch brought up to master: the editor built, and its performance guard found nothing worse than this machine's baseline past its margin.

### 2026-12-19: materials read at a glance, the material view (E124)

- **Why:** Sands' user: "ben araç lastiğinin lastik gibi gözükmesini, metal
  kısımların metal, plastik kısımların plastik, cam kısımların cam gibi
  gözükmesini istiyorum"; the stages approved with "evet, yeni alan aç ve
  malzeme tahtasıyla başla".
- **Done:** the entry E124 above, M0 of [materials.md](materials.md).
- **Verified** in this worktree's editor (GE 1318) with Sands' branch of the
  same name: the board's balls and the vehicles read at their numbers in
  each view, read off the screen's pixels. Not merged.

### 2026-12-19: a project's material library held by the pipeline (E124 M1)

- **Why:** Sands' user: "evet, aşama 1'e geç".
- **Done:** the entry E124 above, M1 of [materials.md](materials.md).
- **Verified:** `test_pipeline.py` whole; a Blender build by Sands' kit
  baked, checked and rebaked as a vehicle's piece. Not merged.

### 2026-12-19: shading by material (E124 M2)

- **Why:** Sands' user: "evet, aşama 2'ye geç".
- **Done:** the entry E124 above, M2 of [materials.md](materials.md);
  module ABI 218 (master took 217 for E123 meanwhile).
- **Verified** in this worktree's editor with Sands' branch of the same name
  (its board and vehicles, three lights, before and after). Not merged.

### 2026-12-20: E124 merged

- Merged into master at Sands' user's "master'a birleştir", with Sands'
  branch of the same name (GE 1320). Master's E123 was merged into the
  branch first; both had raised the module ABI to 217, so this one is 218.

### 2026-12-21: E12a begun

- Sands' Steam app exists (4835480, its store page public); the
  Steamworks SDK 1.65 was downloaded to C:/tools at the user's word. E12a
  (the player joins Steam) written on branch `steam-sdk`, with Sands'
  branch of the same name naming the app.

### 2026-12-21: E12a merged and tried on Steam

- Merged into master at the user's "Evet, ikisini de yap" (GE 1323), with
  Sands' branch of the same name. Its shipping build, live on Sands'
  default branch, joined Steam and was restarted by Steam when opened by
  hand ("İkisi de çalıştı").

### 2026-12-21: a crash report names the engine build

- Sands' roadmap item "Sürüm numarası oyunda görünsün" said crash reports
  lacked the version; they had the game's own ("Desert Sweepers 58", E11)
  but not the engine build whose runtime's symbols read the dump, nor the
  runtime's kind. An export now writes the editor's build number into the
  game's `Resources/build-version.txt` (Constants::BuildVersion), and the
  player writes both into its reports: "Desert Sweepers 58 (Ghost Engine
  1323, development)". Verified with Sands' development export and
  GHOST_CRASH_TEST=200 in a data folder of its own (branch crash-version).

### 2026-12-19: the floor's variety (E125 a, b)

- Built on branch `claude/floor-variety` for Sands' G121: each stone of a ground layer's floor told by where it lies (tone, sink, a few paler), patches over the world, and what the layer left in the joints and as dust; module ABI 218.
- A first try let the layer stand 0.7 of the relief high in the joints: it drowned the floor, whose stones' tops lie from 0.27 to 1 of the relief; the level is a low one (0.2 in Sands), under the lowest stone.
- Verified in this worktree's editor (GE 1319 by its own count, built with no error; the object program's longest literal still 15,291 bytes of MSVC's 16,384) with Sands' branch of the same name: its module built against ABI 218 in 44.7 s; a block of 81 swept plots shot from four views at 11:00 with the variety off and on (the floor's pixels 7 to 10 of 255 apart on average from the close and the low views), and on at 16:36 and 20:00.

### 2026-12-20: the floor's special stones (E125 c)

- Built on branch `claude/floor-variety` for Sands' G121 c: special stones held in the floor's own images, each shown only on stones picked by their place (`floorSpecialStones`, `floorSpecialKinds`, `floorSpecialColumn`, `floorSpecialRow`), the stones the images hold read from plain ones elsewhere; module ABI 218 kept.
- Verified in this worktree's editor (GE 1319, built with no error; the object program's longest literal still 15,291 bytes) with Sands' branch: every stone made special to find the row the engine reads (the picture's bottom row is row 0; the joints run on round each special stone), then shares of 0.006, 0.01 and 0.015 at 11:00 and 0.015 at 17:30 on the swept plots. Its cost (a hash and a remap more for each of the relief's height reads) not measured.

### 2026-12-21: E125 merged

- Merged into master at Sands' user's "master'a merge et ve push et", with Sands' branch of the same name. Master (E124, E12a, the crash report's build) was merged into the branch first; only this plan conflicted, and as both had raised the module ABI to 218, this one is 219.
