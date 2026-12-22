# Sands — what the engine gains for it

**Status:** active (2026-12-21): E125, the floor's variety for Sands' G121, is the last merged into master (module ABI 219), and everything before it is in. What each item left is under it; next is what Sands asks for.

Shortened on 2026-12-22 at the user's word: how each item was verified, the
stages of E58 in full and the Log's text are in git,
`git show cf44d9b:.claude/plans/sands-engine.md`.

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
- **Landed as** the manifest's `"optimization": "speed"`. It is carried by
  `SavedProject` (read and written back by `LocalDataService`) and by
  `ProjectService`'s active project into `ProjectBuilder::Project`, whose
  compile flags take `-O2` (`/O2`) for it. The export builds with the same
  value, so it ships the module that was tested.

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

**E4 — Instanced drawing (landed; superseded 2026-11-07 by
scene-objects.md M3 to M5: objects alike are drawn together and a mass
effect is an object's ParticleSystem, and `SetInstanceBatch` and
`InstanceBatch.h` are gone, module ABI 117).**
- `SceneService::SetInstances(batch, mesh, instances)`: a transform and a
  tint per instance, drawn in one call per batch per pass, shadowed and
  culled (`SceneRenderer.cpp`, `SunShadowMap`).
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
- **Not exercised:** Windows, the editor's Scene view of a heightfield.

**E5 — A big-world raster.**
- **Changes:**
  - View culling in the opaque, shadow and see-through passes.
  - Material state cached per entity.
  - A name index for `FindEntity`.
  - A shadow region the game sets (radius and centre), or two cascades,
    reaching 80 m or more (`WorldConstants.h:71`, `SunShadowMap.{h,cpp}`).

**E6 — A sun that moves (landed).**
- Sky tables are built off the main thread, or a little each frame, and
  swapped in (`Atmosphere.cpp`, `SceneRenderer.cpp:2625-2642`).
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
- **Not exercised:** a disk that is full. Windows ran 2026-11-04
  (windows-recheck.md step 5.7 and 8): a save and its backup written and
  read back in the editor, and a quit from the exported player's pause
  form leaving `slot2.save` and `slot2.save.1`.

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
    (2026-11-18), written out in git: `get_state` counts a heightfield's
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
    (2026-11-18), written out in git: the layer's chunk table and its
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
  - **E2 A node in sixteenths.** In (2026-11-19), written out in git: the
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
  - **E3 The window on the CPU.** In (2026-11-19), written out in git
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
    (2026-11-20), written out in git: the window is one mipmapped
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
  - **E5 The far reading.** In (2026-11-21), written out in git: while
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
    (2026-11-21), written out in git: where a fine sample is wider than a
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
GPU, 12.6 without them at the dunes by day. With a night colour of #707C98 the moonlit sand is a grey slate blue and the pool under a lamp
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
- **c The sea's numbers for a game, its glitter and its grain (built
  2026-12-02, module ABI 179).** `EnvironmentSpec`'s `seaGlitter` (2.5)
  and `seaReflection` (0.8) where they were the shader's own; far off,
  where the waves are under a pixel, the glitter lies as a path under
  the sun as wide as the waves turn the reflection (a fifteenth of a
  radian), broken into glints; the frame is read in eleven taps, each
  moved by a pixel's own share of a tap's spacing, and the sky by the
  horizon across the picture's whole width (with three tenths of it
  read about the pixel), so no upright bands stand in the far water.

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

What happened and when; the text of each entry is in git (above).

- Status until 2026-11-15
- 2026-11-17
- 2026-11-18
- 2026-11-19
- 2026-11-25: a game's gizmo lines as wide as it asks (E59)
- 2026-11-25: a ground layer that reads as dry sand (E62), laid out
- 2026-11-25: E62a, slip faces told by their facing
- 2026-11-25: E62b, ripples too fine to draw drawn as their tone
- 2026-11-25: E62c, grains in the world
- 2026-11-25: E62 built
- 2026-11-26: E62, renumbered at master
- 2026-11-25: colour design with painted textures (E61), laid out
- 2026-11-25: far things flattened (E61a)
- 2026-11-25: the light through a ramp (E61b)
- 2026-11-26: painted clouds (E61c)
- 2026-11-26: a painted brush on meshes (E61d)
- 2026-11-26: a painter's brush on a ground layer (E61e)
- 2026-11-26: the sun's disk drawn dimmer than its light (E63)
- 2026-11-26: E64a, dark specks on a ground layer
- 2026-11-26: E64b, pebbles on a ground layer
- 2026-11-26: E64 built
- 2026-11-26: textures kept compressed on the GPU (E65), laid out
- 2026-11-26: the textures counted (E65a)
- 2026-11-26: colour and metal-roughness maps compressed (E65b)
- 2026-11-26: E65b's look approved
- 2026-11-26: normal maps compressed (E65c)
- 2026-11-26: encoded once (E65d)
- 2026-11-26: an export to try on the smaller machine (E65e)
- 2026-11-26: E65 merged into master
- 2026-11-26: grain and ink (E66), laid out
- 2026-11-26: a fine grain over the picture (E66a)
- 2026-11-26: contour lines on a ground layer (E66b)
- 2026-11-26: an ink line round what stands (E66c)
- 2026-11-26: a grain in the shade (E66d)
- 2026-11-26: a grain in the sky (E66e)
- 2026-11-26: grain and ink (E66) merged
- 2026-11-28: a cel material (E67)
- 2026-11-28: the ground out of the cel step, a soft shadow's middle (E68)
- 2026-11-28: a ground layer's own colour in the shade (E69)
- 2026-11-28: one drawing language (E70)
- 2026-11-28: a scene's lamps, a ground layer by night (E71)
- 2026-11-28: the rim on a ground layer by night (E71c)
- 2026-11-28: a ground layer's grain where the ground is seen edge on (E72)
- 2026-11-28: no ripples closer than three and a half pixels (E73)
- 2026-11-28: ripples under a low light and in the layer's shade (E74)
- 2026-11-28: the large ripples calm (E75)
- 2026-11-28: a ripple's lee keeps half its ground's sun (E76)
- 2026-11-28: a ripple's shade in the shade colour's hue (E77)
- 2026-11-28: the ripples' hue near alone (E77, revised)
- 2026-11-28: no crease on ground that lies (E78)
- 2026-11-28: the ground's light a whole sample either way (E79)
- 2026-11-28: the ground lit off a spline, the ink off the ground (E80)
- 2026-11-28: a road under the layer (E81 a)
- 2026-11-28: the road's look (E81 b)
- 2026-11-28: the road's relief (E81 c)
- 2026-11-28: a heightfield's rise (E81 e)
- 2026-11-28: a mesh drawn as the road (E81 f)
- 2026-11-28: the road under a low sun (E81 g)
- 2026-11-28: a rise under what the ground holds (E81 h)
- 2026-12-01: the ground's changes by the rectangle, a shadow mesh (E82)
  Not measured: what a shadow mesh saves on a smaller card (Sands'
  acceptance names a GTX 1650).
- 2026-12-01: the lamps' maps heed castsShadows (E82 d)
  Not measured: Sands' camp while the player walks through it, when a
  lamp that reaches the tool in hand is drawn again as before.
- 2026-12-01: a gamepad in Input (E1b)
  Not exercised: a pad in a hand (`GLBridge::ReadGamepad`'s mapping is
  from GLFW's documentation), a tab's process reading the pad, a player,
  the Mac.
- 2026-12-02: crash reports, and the debug information of what is shipped (E11)
  Not exercised: an abort, a pure call, an invalid parameter; a fault on
  another thread or inside the game's module; the dump in a debugger; a
  Mac's cross-built Windows kit.
- 2026-12-02: a ground layer's colour by its height (E83)
- 2026-12-02: the heat's mirage drawn anew (E84)
- 2026-12-02: a heightfield's detail over a base a chunk (E86)
- 2026-12-02: the ground past a heightfield's sides (E90 a)
- 2026-12-02: the sea (E90 b)
- 2026-12-02: the sea's numbers and its grain (E90 c)
- 2026-12-02: the painted sky's crossing kept clear, no stars by day (E85)
- 2026-12-02: an export carries its models' images encoded (E87)
- 2026-12-02: far grain finer, not larger (E88)
- 2026-12-02: one air laid out (E89)
- 2026-12-02: one air built (E89)
- 2026-12-03: the sea in the air (E89)
- 2026-12-05: the Status before E94
- 2026-12-05: the bodies for a game's own C++ (E94 to E98)
- 2026-12-05: a vehicle tuned, driven and read (E99 to E102)
- 2026-12-06: a MeshRenderer's pictures slid (E103)
  Not tried: a stochastic texture, path tracing, a Mac.
- 2026-12-06: a parked vehicle sleeps (E100 mended)
- 2026-12-06: each steered wheel on its own circle (E104)
- 2026-12-07: a character for a first-person game and a host (E105)
- 2026-12-07: a carried character on a deck that tips (E105's mend)
- 2026-12-08: a wheel takes no wall for its ground (the vehicle's wheel cast mended)
- 2026-12-08: a character steps onto no body its push moves (E105's mend)
- 2026-12-08: two tiles' shared edge is an internal edge (E94's mend)
- 2026-12-09: a sleeping vehicle's wheels are not cast at every step
- 2026-12-09: an awake vehicle's wheels are cast by how far they roll
- 2026-12-09: a character's inner body is not counted awake
- 2026-12-09: a pass's CPU time beside its GPU time
- 2026-12-09: a ground tile's write hands over what changed
- 2026-12-09: a vehicle set down anew is as it was made
- 2026-12-09: a frame's ground tiles written side by side
- 2026-12-09: a ground layer's ripples winding far off, and its crumbs (E106)
- 2026-12-09: what stands lit apart from the ground (E107)
- 2026-12-09: the hours' brightness (E108)
- 2026-12-10: a ground layer's smooth cover read with no array (E112)
- 2026-12-14: a worktree's Play kept out of the developer's saves (E7a)
- 2026-12-14: a model material's own soft light (E113)
- 2026-12-15: an outline on a ground layer's ground (E114)
- 2026-12-15: puffs turned, lit from six ways, and moved by their own motion (E115, E116)
- 2026-12-15: wheels that turn under the rolling drag (E117)
- 2026-12-15: BC7 where it belongs in an export (E118 a)
- 2026-12-15: the images left out of an exported model (E118 b)
- 2026-12-15: E118 merged, its meshes' compression dropped
- 2026-12-16: a ground layer's colour beneath its dry crust (E119)
  Not measured: its cost. Not seen: a Mac.
- 2026-12-16: E119 merged
- 2026-12-16: dust that casts shade, and long balls (E121)
  Not measured: a slower graphics card. Not seen: a Mac, whose GL must
  blend RGBA32F.
- 2026-12-16: ribbons of dust tried and taken out (E121)
- 2026-12-16: E121 merged
- 2026-12-19: the floor in relief (E123)
- 2026-12-19: materials read at a glance, the material view (E124)
- 2026-12-19: a project's material library held by the pipeline (E124 M1)
- 2026-12-19: shading by material (E124 M2)
- 2026-12-20: E124 merged
- 2026-12-21: E12a begun
- 2026-12-21: E12a merged and tried on Steam
- 2026-12-21: a crash report names the engine build
- 2026-12-19: the floor's variety (E125 a, b)
- 2026-12-20: the floor's special stones (E125 c)
- 2026-12-21: E125 merged
