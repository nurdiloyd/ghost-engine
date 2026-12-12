# Cities on SceneGame — one editor behaviour for every project

**Status:** done (2026-10-11); what was left unmerged then is in the Log.

## Problem

Every editor action goes through `IGame`'s authoring virtuals, and whatever a
game answers there is what the editor can do with it. An editor-made project is
a `Game : SceneGame` and answers all of them from its scene. Cities is
`CitiesGame : IGame` (`project-cities/src/CitiesGame.h`) and answers them from
its own model through `CityObjects`, so the same editor behaves differently
there:

| Editor action | Any SceneGame project | Cities |
|---|---|---|
| Rename from the inspector's title | `CanRename` / `RenameObject` | not overridden: plain text |
| Move / turn / scale with the gizmo | every object | the Main Camera only |
| Edit a component | every field | the camera's lens only; the rest `ReadOnly` text |
| Add / remove a component | `AddableComponents` / `Add` / `Remove` | not overridden |
| Collider outline | `ReadColliderBounds` | always false |
| Undo, save to disk | through the scene (`scene.json`) | camera into `city.json`, nothing else |
| Scene view opening framing | the engine's default | `CitiesGame::Framing` |
| Built by | the editor (`ProjectBuilder`) | its manifest's `build` (CMake, `build.py`/`build.sh`) |
| Drawn by | `SceneRenderer` | its own `CityRenderer` (own shaders, gamma lighting, sky) |

## Goal

Cities is a project like any other: `CitiesGame : SceneGame`, its objects in
`scene.json`, built by the editor from `src/`, drawn by `SceneRenderer`. What
stays Cities' own is the game: the road and building tools, the road graph and
its geometry, traffic, the RTS camera rig and the HUD — all running during Play
in the Game view, as any game's code does. `CitiesGame` overrides none of
`IGame`'s authoring virtuals; that is the acceptance test of "no custom editor".

## Decisions

**D1 — Roads, junctions and buildings are scene objects.** Each road is an
object in `scene.json`, edited like any object: renamed, moved, deleted, undone.
`city.json` goes. A moved road moves its points; the network is re-derived from
the Road objects after every change, so junctions follow.
*Decided 2026-10-11: scene objects (over objects the game builds from
`city.json`, which the editor could show but not change for good).*

**D2 — The editor builds Cities.** The manifest loses `build` and `product`;
`ProjectBuilder` compiles `src/**/*.cpp` into `cities` like any project, and
Export ships it as `GhostPlayer` plus the module, like any project.
*Decided 2026-10-11: the editor builds it (over keeping CMake for now).*

**D3 — Junctions.** A junction's surface belongs to no road, and is derived from
the roads that meet; an object of its own would be one the game rewrites
whenever a road changes, losing any edit made to it.
- (a) *Recommended.* **Folded into a road**: the oldest road meeting at a
  junction carries its surface in its own mesh (`cities-objects.md` D2(b)).
  Every object in the hierarchy is then authored and editable, and there are no
  objects the editor cannot keep an edit on.
- (b) Generated objects, not saved: listed and selectable, rebuilt from the
  roads, and an edit to one is lost on the next road change.

*Decided 2026-10-11: (a).*

**D4 — How the city looks.** `SceneRenderer` lights in linear units with a tone
curve and draws the scene's `environment`; `CityRenderer` lights in gamma space
with its own sky and lets only boxes cast shadows.
- (a) *Recommended.* **The engine's look**, with Cities' `scene.json`
  `environment` tuned towards the old sky and sun. The city looks like every
  other project; screenshots will differ from today's.
- (b) Keep Cities' own shader for city geometry — a second renderer, which is
  what this plan removes.

*Decided 2026-10-11: (a).*

**D5 — Cities' tests.** `tests/GoldenGeometryTest.cpp` (155 checks, 24 golden
cases) is an executable with its own `main()`, outside `src/`, which the editor
does not build.
- (a) *Recommended.* **Kept as a developer tool**: `CMakeLists.txt` shrinks to
  the test target only (the core sources plus the test), run by
  `run-tests.sh` / a `build.py test`; the module and the player are no longer
  CMake's.
- (b) Dropped.

*Decided 2026-10-11: (b), dropped — `tests/`, `run-tests.sh`, `CMakeLists.txt`,
`build.py` and `build.sh` go with the module's CMake build.*

**D6 — Where the Scene view opens.** Cities opens on its 100 m highway through
`CitiesGame::Framing`; without it the editor camera starts 4 m from the origin,
inside the road.
- (a) *Recommended.* **The editor frames the authored scene** for every
  SceneGame: `SceneGame::Framing` from the authored objects' bounds (the Game
  view's camera is still never fitted — that decision stands). A small scene
  opens as close as today's default.
- (b) The Scene view opens looking where the Main Camera looks.
- (c) Keep a per-project override (custom, which this plan removes).

*Decided 2026-10-11: (a).*

Assumed unless the user says otherwise:
- A road's lane paint is part of its mesh, by vertex colour, not a second
  object or material.
- A road's points are stored relative to its Transform, so the gizmo moves and
  turns the whole road; points are not edited one by one in the inspector (a
  read-only summary), only by the road tool.
- The highway's end markers become plain authored objects where they stand
  today; they no longer follow the trunk.
- The Ground is an authored static box, top at y = 0 (the GROUND rule every
  project follows).
- Cars are spawned into the run's world during Play and gone on Stop, like
  objects instantiated during Play in Unity; they are listed while they exist.
- The camera rig moves the Main Camera object during Play only, in the run's
  world; in edit mode the camera is moved like any object, and the rig starts
  from its pose. `city.json`'s `camera` block becomes that object's Transform and
  Camera component.
- Roads drawn during the editor's Play are undone by Stop (as today); a
  player's are kept (`GameHost::StartRun`), because they are added to the
  authored scene.

## Milestones

Engine milestones land first: Cities compiles against them. Each is one commit,
verified with numbers.

### M1 — A behaviour's fields in the scene (engine) — DONE (build 267)

A game needs per-object data the engine does not know (a road's points, a
building's boxes). Unity's answer is a script's serialized fields.
- `SceneSpec.h`: `BehaviourSpec` gains `fields` (name → JSON value: number,
  bool, string, or array). `SceneParser` reads and writes them; an entity's
  fields survive a save untouched.
- `SceneGame::ReadComponents` / `WriteComponent`: the Behaviour section lists
  each field (Number, Toggle, Text; an array as `ReadOnly` summary) and writes
  edits back to the authored scene.
- `SceneService`: a game reads an entity's fields by name.
- Scene contract sync points (CLAUDE.md "Conventions"): `kArchitectSystemPrompt`,
  `ProjectTools`' scene check, `templates/scene-game/`, SCENES.md; bump
  `GHOST_MODULE_ABI_VERSION` (SceneSpec is in SceneGame's interface).
- Acceptance: a scene with `"fields": {"speed": 2, "points": [[0,0,0],[1,0,0]]}`
  round-trips byte-identical through open, an inspector edit of `speed` and
  Home; the inspector shows both.

Landed as described. A field's value is kept as its compact JSON
(`BehaviourField{name, valueJson}`), so SceneSpec.h stays free of a JSON
library; fields are read in nlohmann's key order (sorted), which is the order
they are saved in. A field called `name` or `source` is refused (the
component's own keys). An inspector edit rewrites only the row that changed, so
a number a float cannot hold exactly survives edits of its neighbours, and a
whole number is written as one (`2`, not `2.0`). A list or object is a
`ReadOnly` row carrying the whole JSON, shown as "2 items", so an undo of
removing the component puts it back whole. The game reads the fields through
`SceneService::AuthoredScene()`; behaviours do not see them (no
`GhostBehaviour.h` change). `GHOST_MODULE_ABI_VERSION` 35 → 36.

Verified on build 267 in the worktree's editor (port 9091), with a test
project whose "Road 1" carries `buildable: true, label: "north", points:
[[0,0,0],[10,0,0]], speed: 2`: the inspector showed On / north / 2 items / 2;
`speed` typed to 3.5 and `buildable` switched off were in scene.json at once,
`points` and `label` untouched; two Ctrl+Z gave back `speed: 2` (an integer)
and `buildable: true`; removing the Behaviour (two clicks) dropped it from the
file and Ctrl+Z put it back with all four fields; Home, open, Home again left
the file byte-identical (`cmp`).

### M2 — Meshes a game generates (engine) — DONE (build 268)

- `SceneService`: a game sets an entity's generated mesh (positions, normals,
  per-vertex colour, indices); `SceneRenderer` draws it in place of the named
  mesh, with the MeshRenderer's material multiplied in, casting and receiving
  the sun's shadow. A generated mesh is not saved — it is derived — and is
  dropped with its entity.
- Picking (`ScenePhysics::Raycast` for the editor's targets) and `ReadBounds`
  use a generated mesh's triangles and box, not the box its scale spans.
- Acceptance: a test game generating an L-shaped strip: a click inside the L's
  corner picks it, a click in the empty part of its box does not
  (`/objects` + `/input`); the strip's shadow on a box under it measured with
  `pixels-debug.py`.

Landed with sections instead of per-vertex colour: `MeshVertex` keeps its
layout, and a game hands over `GeneratedMesh{vertices, indices, sections}`
(`Infrastructure/GeneratedMesh.h`), each section a run of indices with a colour
multiplied (as linear reflectances) with the MeshRenderer's — a road's asphalt
and paint, a building's storeys. The object's MeshRenderer names the mesh
`"generated"` (`GeneratedMeshName`), which is what the file says and all it
says. `SceneService::SetGeneratedMesh` / `ClearGeneratedMesh` keep the mesh by
object name, put it on the entity as a `GeneratedMeshComponent` (shared,
immutable, with its local box and a version), and put it back on every entity
`ApplyScene` makes, so a load or a Stop needs nothing from the game; a rename
carries it. `SceneRenderer` uploads a version once into a `DynamicMesh`
(`DrawRange` new) and releases a version no entity drew that frame; it casts
and receives the sun's shadow and takes the see-through pass like any entity.
The editor's ray (`RayTargets::EveryObject`) meets such an entity by its
triangles (`ScenePhysics::RayHitsGeneratedMesh`, after its box); a behaviour's
ray meets Colliders, which stay their scale's box. `SceneGame::ReadBounds`
outlines the mesh's box. Module ABI 36 → 37.

Verified on build 268 with the test project's `Game` building an L strip
(grey, then yellow) from "Road 1"'s `points` field at y = 1 over a floor box:
both sections drawn in their colours, rgb(235, 200, 0) on the yellow; the
shadow under the strip level 22.7 against 72.1 beside it; a click in the L's
empty inner corner selected Floor (twice), clicks on each leg selected Road 1;
the outline is the L's box; renamed to "Road A", Play and Stop, the strip was
still drawn in the Game view; dragged −1.95 m along x with the gizmo, the
strip, its shadow and its outline moved with it.

### M3 — What a derived game may do with its scene (engine) — DONE (build 269)

- `SceneGame`, protected: add, replace and remove authored entities one at a
  time (no full `ApplyScene`, so a run's physics and spawned objects survive),
  and mark the scene edited (today private `MarkEdited`).
- Run-only entities: spawn and despawn into the registry, never in the authored
  scene, listed while they exist (cars).
- A virtual called after every change to the authored scene — an editor edit,
  an undo, a game's own add — so a game can re-derive what it builds from it.
- The view and projection of the last `SceneGame::Render`, for a game's own
  overlays (Cities' road ghost, node marks, building preview) drawn after it in
  the same target.
- `SceneGame::Framing` (D6): the Scene view opens on the authored objects'
  bounds, for every project; an empty scene or one smaller than today's default
  keeps the default.
- `GHOST_MODULE_ABI_VERSION` bump.
- Acceptance: a test game adding an object during Play keeps a falling body's
  velocity across the add (`/objects` before and after); Stop removes the
  object; the virtual fires once per gizmo drag release and per undo (log).

Landed as described, on `SceneService` rather than on `SceneGame` (a game
reaches it through the protected `Scene()`, now with a const overload):
`AddAuthoredEntity` / `ReplaceAuthoredEntity` / `RemoveAuthoredEntity` write
the registry and the authored scene one object at a time (`ApplyScene`'s body
became `CreateEntity`, shared); `SpawnEntity` / `DespawnEntity` touch the
registry only; `WriteEntityTransform` moves an entity in the registry only (the
camera rig). `SceneGame::MarkEdited` is protected; `OnAuthoredSceneChanged()`
is a protected virtual called after each of the five editor edits (and so every
undo and redo), after `Load` and after `Restore`. It fires for every write the
inspector or the gizmo makes, not once per release: a drag calls it each frame
it moves. `LastSceneView()` gives the view, projection and eye of the last
`SceneRenderer::Render` (`SceneViewMatrices.h`), invalid while the Game view has
no camera. `SceneGame::Framing` (D6) is the box around every drawn object's
outline, or the default stage when that fits inside it. Module ABI 37 → 38.

Verified on build 269, the test project's `Game` adding an authored "Added Box"
and spawning a run-only "Spark" half a second into Play: `/objects` every
0.15 s gave the falling Ball y 10.895 → 9.983 → 8.799 → 7.342 across the add,
still accelerating (an `ApplyScene` would have put it back at 12); both drawn
(screenshot); the log said added, spawned, view valid; Stop left `Ball, Road A,
Floor, Main Camera` and the hook fired; scene.json never held the box. An
inspector edit of Road A's x fired the hook twice (a write per change and one
on Return), Ctrl+Z once, and put x back. The project opened framed on the floor
and the Ball 12 m above it, not on the 4 m default.

### M4 — Cities on SceneGame (Cities repository) — DONE (Cities `59a28d8`, engine build 269)

- `CitiesGame : SceneGame`, `GHOST_SCENE_GAME_MODULE(CitiesGame, "Cities")`.
  Removed overrides: `Pick`, `ListObjects`, `ReadTransform`, `ReadBounds`,
  `ReadColliderBounds`, `ReadComponents`, `ReadCamera`, `WriteTransform`,
  `WriteComponent`, `Framing`, `Load`/`Save`'s city file. `CityObjects` goes.
- Objects: `Road` and `Building` behaviours (registered, no Update) carrying
  their fields (M1); `RoadNetwork` is rebuilt from the Road objects on load and
  on every authored change (M3); each road's mesh (asphalt, paint by colour, its
  dead-end caps and — D3(a) — the junctions it owns) and each building's boxes
  are generated meshes (M2).
- Tools add Road and Building objects through M3; traffic spawns run-only cars;
  the rig moves the Main Camera's run-world transform; the HUD is unchanged.
- `CityRenderer` shrinks to the overlay pass (ghosts, node marks) drawn with
  M3's matrices; ground picking intersects y = 0 with the same matrices.
- A one-time conversion: a project with `city.json` and no `scene.json` gets
  one written from it (roads, buildings, camera, Ground, end markers), and
  `city.json` is kept beside it untouched until the user deletes it.
- Acceptance below.

Landed as described, with these choices made on the way:

- `Systems/CityScene` maps the city to objects and back: `RoadObject` /
  `ReadRoad` (a Transform at the road's first point, `fields: {buildable,
  points}` relative to it, so the gizmo moves and turns the road),
  `BuildingObject` / `ReadBuilding` (Transform = base, yaw, stretch; `boxes`),
  their meshes (`RoadMesh` carries the network's world-space buffers into the
  object's space, asphalt and paint as two sections; `BuildingMesh` a box per
  section), and `NewCityScene` for a new or converted city (Main Camera, Ground
  as a 200 m box with its top at y = 0, the roads with the trunk named Highway
  and its end markers after it, the buildings, `environment` with the old sky
  `#6B7887` and sun direction).
- Two ways round, kept apart: `OnAuthoredSceneChanged` → `BuildCityFromScene`
  (tools deactivated, network and placer rebuilt from the objects, traffic
  rebuilt, road meshes set at once so the first framing sees them); and in
  `LateUpdate`, `WriteBuiltRoads` / `WritePlacedBuildings` turn what the tools
  built into objects — a changed road keeps its object's Transform and other
  components and gets new points, a road the tool gave up on loses its object —
  then `UpdateRoadMeshes` and `UpdateCarObjects`.
- Cars are `SpawnEntity` objects named "Car <id>", moved with
  `WriteEntityTransform`, despawned when they leave; Stop's `ApplyScene` takes
  the rest.
- The rig picks up the Main Camera's authored pose on the frame a run starts
  and writes the run-world transform each frame it flies (Game view, playing).
- `RoadNetworkRenderer` keeps world-space buffers per road (the junction folded
  into the oldest road meeting there, D3) and only the node-mark mesh on the GPU;
  `CityRenderer` became `Rendering/OverlayRenderer` — unlit, see-through, the
  ghosts and the marks, Game view only, through `LastSceneView()` — plus
  `GroundPointUnder`. `BuildingPlacer::Draw`, `TrafficSpawner::Draw`,
  `CityObjects` and `CitySave`'s writing half are gone.
- `src/behaviours/CityObjects.cpp` registers the `Road` and `Building`
  behaviours (no callbacks), so every object names one the module carries.
- scene.json is gitignored in Cities as city.json was (the player's roads are
  not the repository's); a project without one writes a new city's.

Verified on engine build 269 (Windows, the worktree's editor on port 9091),
the module built by the editor (35 files, 18 s): the user's city.json (the
seeded highway) became scene.json with Main Camera, Ground, Highway, Highway
End A/B, the log saying so; the Game view showed the highway and its paint
through the Main Camera with the HUD. Highway renamed to "Main Road" from the
inspector's title (`[Editor] Renamed Highway to Main Road`, in scene.json at
once) — the request this plan came from. Its z typed to 10: the road moved on
screen (rgb 28,28,31 at y 236, the ground's 77,101,72 at y 386) and Ctrl+Z
reversed both samples, scene.json back at z 0. During Play a road drawn from
open ground onto the highway made a paved T with node marks and the tool's
cursor over it, "Road 1" and "Car 1–3" were listed; another run's road and a
building placed beside it became "Road 1" and "Building 1", drawn with a
shadow, a car visible on the highway; Stop left the five objects each time and
scene.json never held the run's.

### M5 — Built by the editor (Cities repository, engine if needed) — DONE (Cities `59a28d8`)

- `project.json`: `{id, title, module: "cities"}`. `CMakeLists.txt`, `build.py`,
  `build.sh`, `run-tests.sh` and `tests/` deleted (D5).
- Assets found through the project directory for an editor-built module (check
  `GhostModuleDirectory()` answers the project's, not the module cache's).
- Acceptance: Ctrl+B logs `[Build]` through `ProjectBuilder` into
  `module-cache/`, and Export writes `export/Cities/` with `PlugIns/cities.dll`
  that opens and plays.

Landed with no engine change: `GhostModuleDirectory()` answers the project's
directory for a module the editor built, and the player's `Resources/project`
for an exported one, so `CityAssets` needed nothing. Verified: opening the
project asked to trust its code, "Build it" logged `Compiling 35 file(s) of
project-cities into cities.dll` and `Built project-cities in 18.00 s` into
`module-cache/8b22b3759d8a5cee/`; Export wrote `export/Cities/` (GhostPlayer.exe,
`PlugIns/cities.dll`, `Resources/project/`), and that player, started on its
own, loaded its assets from `Resources/project/assets` and applied the 5-object
scene (its agent server stayed off: the main checkout's editor held 9090).
`export/` is gitignored in Cities. Gap: the exported player was looked at
through its log only, not driven.

### M6 — Docs — DONE

CLAUDE.md, README.md, BUILD.md (Cities no longer builds itself),
`cities-port.md`, `cities-objects.md`, `cities-camera.md` marked superseded
where they state the old shape.

Done as listed, plus SCENES.md (how a project's game loads) and the Cities
README (the city as a scene; building it is opening it).

## Open

- **Merging.** Both branches, engine first (Cities compiles against M1–M3).
  The user's main checkout still has the old Cities and an editor of build 266.
- **The look (D4).** Only the sky and the sun's direction were carried over;
  the fill light and exposure are the engine's defaults, and the city reads
  darker than it did (lane paint greyer). Tuning `environment` is a scene edit.
- **The Scene view opens far out.** D6 frames everything drawn, and the
  ground is 200 m across (radius ~141 m); the highway is a hairline until the
  camera is flown in. Cities' old framing used a quarter of the ground.
- **Undo of a run's road.** As before, a road drawn in Play is the run's; the
  editor's undo covers editor edits only.

## Acceptance (the whole plan)

- `grep` of `CitiesGame.h`: none of `Pick`, `ListObjects`, `ReadTransform`,
  `WriteTransform`, `ReadBounds`, `ReadColliderBounds`, `ReadComponents`,
  `WriteComponent`, `AddComponent`, `RemoveComponent`, `CanRename`,
  `RenameObject`, `ReadCamera`, `Framing` is overridden.
- In Cities, through `/input`: "Highway" renamed from the inspector's title;
  a road moved with the gizmo — `/objects` shows the new position and the
  junction it left is gone from the picture (`pixels-debug.py`); Ctrl+Z puts it
  back; reopening the project shows the rename (it is in `scene.json`).
- During Play a road drawn onto the highway makes a T; Stop removes it; the
  stopped Scene view is 0 pixels from before Play.
- The user's own city (`city.json`) opens converted with
  the same roads and buildings.

## Risks

- **Pointers into the network.** `RoadGraph` holds pointers into
  `RoadNetwork`'s deque, which is why only `RemoveLastRoad` exists; rebuilding
  the network from objects on every change replaces "append a road" with
  "rebuild all", which the graph already does on any change anyway.
- **Undo granularity.** A road drawn in Play is one authored add; the editor's
  undo history covers editor edits, and a run's history is dropped at Stop as
  today.
- **Shadow acne** on road meshes lifted 0.02 m over the ground, now that every
  opaque entity casts (D4). Measured in M4; a MeshRenderer "casts shadow" field
  is the fallback, and would be a scene contract change of its own.

## Log

### Status until 2026-11-15

> **Status: DONE, NOT MERGED** — written 2026-10-11 at the user's request ("cities'de
> editör'de custom bir şey olmamalı, tüm projeler aynı yapıyı ve davranışı
> kullanmalı"), after noticing that an object in Cities cannot be renamed from
> the inspector's title. D1–D6 decided by the user the same day (see each
> "Decided" line). M1 landed as build 267, on the branch `cities-scene` (a
> worktree, `../project-engine-cities-scene`), M2 as build 268, M3 as build 269; M4–M6 the same day, M4 and M5 as Cities
> `59a28d8` on its branch `scene-game` (a worktree of the Cities repository at
> `../project-engine-cities-scene/ghost-engine-workspace/debug-data/projects/project-cities`).
> Neither branch is merged: the engine's `cities-scene` into master, Cities'
> `scene-game` into its master — the user's own Cities checkout and editor still
> run the old shape until both are. Left open: see "Open" at the end. The work spans both repositories, engine first.
> Supersedes `cities-objects.md` D4 ("look, don't touch") and its "Out of scope:
> moving Cities onto the engine's own scene registry", and the M0 note in
> `cities-port.md` that Cities owns its renderer. File:line references are
> snapshots — grep the symbol.
