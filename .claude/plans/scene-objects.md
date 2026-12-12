# Everything in a scene is an object

**Status:** done (2026-11-07).

## Problem

In Sands, a car bought during Play is drawn but is in no Hierarchy row, cannot
be picked, outlined or inspected. It is a copy in an instance batch
(`SceneService::SetInstanceBatch`, `InstanceBatch.h`, sands-engine.md E4),
which the engine documents as "no object of the scene: it is not listed,
picked, outlined or saved". Sands draws everything it derives from its Core
this way — 20+ batches (`SandsVehicles.cpp`, `SandsRobots.cpp`,
`SandsClerks.cpp`, `SandsLogistics.cpp`, `SandsHeldTool.cpp`,
`SandsMemos.cpp`, `SandsParticles.cpp`) and a puff batch (`SandsDust.cpp`,
`PuffBatch.h`, E37). The engine draws things it does not know as objects, so
the editor cannot show what the game shows.

## Goal

As in Unity, nothing is drawn in a scene that is not an object's component.
A car is an object ("Field Vacuum") with children (its wheels, its broom, its
trailers), listed while it exists, pickable, outlined and inspectable; Stop
takes it away as Stop takes a GameObject instantiated during Play. Batching is
the renderer's business, not a scene concept. Mass effects (sand grains,
dust) are ONE object each with a particle component whose particles are data,
as Unity's ParticleSystem.

## Decisions

- **D1 Every thing is an object** (user, 2026-11-07). Each car, robot, clerk,
  bin, silo, belt leg and held tool is an object with a MeshRenderer. The
  renderer instances objects that share a mesh and material by itself (M3).
  `SetInstanceBatch` and `SetPuffBatch` leave the game API (M5).
- **D2 Parenting, in this plan** (user, 2026-11-07). A Transform may name a
  parent; it is then relative to that parent, and the Hierarchy nests.
- **D3 Derived objects are run objects.** What a game makes from its own
  state (Sands' Core) is spawned (`SpawnEntity`, never saved) in
  `OnAuthoredSceneChanged`, which every load, edit, undo and Stop calls, so a
  stopped editor shows them too and Stop puts them back as the state says. They
  are listed, picked and inspected; they are not deleted, renamed or saved by
  the editor (`SceneGame::CanDeleteObject` already refuses them).
- **D4 A game writes a run object by a handle, not by name.** A name lookup a
  copy a frame (hundreds of them) is a hash per write; a handle
  (`SceneObjectHandle`: entity plus a generation, checked) is an index. A
  handle dies with its object and is refused after `ApplyScene`, never reused
  (the registry's ids are, so the generation is what makes it safe).
- **D5 Unity's lossy scale** (settled in M1). A child's world scale along
  each of its own axes is its own times that axis's length once the parent's
  scale has stretched it (`TransformHierarchy::Compose`): exact unless the
  child is turned against a parent scaled unevenly, the nearest box then.
  Physics and picking keep boxes. Scale composes as any scale does, so a
  parent of scale 2 doubles its children's offsets and sizes; an empty of
  scale 1 is the usual root of a group (the Architect's PARENTS rule).
- **D9 A ParticleSystem is settings in the scene and particles in the
  game** (settled in M4). The scene's entry says how particles are drawn:
  `"mode"` `"mesh"` (each a copy of the mesh the entry names with a
  MeshRenderer's fields, its lods, castsShadows and colour, which a
  particle's tint multiplies) or `"puff"` (each a soft puff, with
  `softMetres` and `sunGlow`), `"space"` `"world"` or `"local"` (Unity's
  simulation space), and a `drawDistance` for either; it is saved. The
  particles are a `ParticleSet` (`Particles.h`) the game writes through
  `SceneService::Particles(handle)`, never saved, made empty with the object
  and kept when its settings are edited. The engine simulates nothing, as
  the batches did not: the game moves its particles, as Sands does. A mesh
  system draws a file or a shared mesh, never `"generated"` (no particle is
  the object). The object is picked and outlined by the box round its
  particles (each a box of its largest half-extent, a puff its radius), its
  Transform's own when it has none; a behaviour does not see the component.
- **D6 A Rigidbody may be a child's** (settled in M1, replacing "only a
  root"). The solver moves a body in the world; a non-kinematic child body's
  own Transform is worked back from where it was left after each substep
  (`SceneService::FollowMovedBodies`), as Unity simulates a child Rigidbody in
  the world. A kinematic one is moved only by its behaviour, in its parent's
  space. A Collider on a child is placed at its world transform.
- **D7 A game shares a mesh among objects by name** (settled in M3). A
  MeshRenderer, or a lod, that names `"generated:<name>"` draws the mesh the
  game handed `SceneService::SetSharedMesh` under that name, as Unity's
  objects share one Mesh; nothing is drawn by it until then. The object
  carries it as its `GeneratedMeshComponent`, so picking, outlines and the
  tracer find it as they find a mesh made for the object alone. The prefix
  keeps the name from ever being looked for as a file.
- **D8 What is drawn together** (settled in M3). Objects whose
  MeshRenderers differ in nothing but their colour (every other field,
  lods, drawDistance and castsShadows included), opaque, with no mesh of
  their own (`"generated"`) and no ground layer, are a group; a group of two
  or more is drawn as an instance batch's copies are, its material white and
  each object's colour its copy's tint, which the shader multiplies in the
  same order, so 1000 objects draw the batch's picture to the pixel. Any
  other object, and a group of one, is drawn alone exactly as before.

## Milestones

### M1 Parenting (engine, module ABI and behaviour ABI bump) — DONE

Built: `TransformSpec::parent` and `TransformEditSpec::parent`, read and
written before the numbers; `SceneParser`'s `CheckParents` (a missing parent,
the object itself, a loop: named, the object a root) and `TryParseObjects` for
objects joining a loaded scene; `TransformHierarchy.h` (`ParentComponent`,
`Compose`, `Relative`); `SceneService`'s `ResolveParents`, `PlaceChildren`,
`PlaceChildrenOf`, `SetAuthoredParent`, `ReadLocalTransform`, `WorldToLocal`,
`ReadParent`, `AuthoredSubtreeOf`, `FollowMovedBodies`, a subtree destroyed
with its parent and renamed parents followed; `IGame::ReadLocalTransform`,
`WriteLocalTransform`, `ReadParent`, `SetParent`; `SceneGame`'s delete,
restore and duplicate of a subtree; `ghost::Entity::world`; the Hierarchy as a
tree with fold chevrons (`icon-chevron-*.png`, the engine's own) and a row
dragged onto another; `set_parent`, `set_transform {"local"}`,
`create_object {"parent"}`, `get_object`'s `parent`, `localTransform`,
`children` and `list_objects`' `parent`; the Inspector on the local Transform;
the Architect's PARENTS rule, UI on a moving camera as its child (FollowCamera
dropped from the prompt).

Verified (Windows, build 1046, a throwaway project): Car at (2,0,0) turned
90° about Y, Wheel at local (1,0,0) → world (2, 0, −1.0000000); Car moved to
(5,0,0) → Wheel (5, 0, −1); Car made a child of Wheel refused; Wheel made a
root kept (5, 0, −1) and undo gave back local (1,0,0) exactly; delete of Car
took Wheel, undo put both back with the parent; duplicate made Car (1) with
Wheel (1) under it; Car (1) given a Rigidbody fell 1.2658 m in 30 held steps
and Wheel (1) with it to the bit; Main Camera dragged onto the Car row kept
its world place to 3e-6 and undo restored it to the bit; Wheel set to world
(0,0,0) became local (0, 0, −5); a scene listing a child before its parent
(scale 2: child at x 12), a loop with a child under it, a missing parent and
a self-parent loaded with three `[SceneParser]` lines and the expected roots.
- `TransformSpec::parent` (a name; `"parent": "Car"` in the Transform's JSON,
  left out when none) — `SceneSpec.h`, `SceneParser.cpp`, its writer.
- `TransformComponent` stays local; a `WorldTransformComponent` (matrix plus
  position, rotation, lossy scale) is worked out once a frame, parents first
  (`SceneService::UpdateWorldTransforms`, after behaviours and physics), and
  on demand after an edit. A cycle or a missing parent is a scene problem
  (`ProjectTools`' scene check) and loads as a root with a log line.
- Every reader of where a thing is reads the world transform: SceneRenderer
  (every `view<TransformComponent, MeshRendererComponent>`, sprites, text,
  the traced world), ScenePhysics (colliders, raycast, pick), the camera,
  `SceneGame::ReadTransform`/`ReadBounds`/`ReadColliderBounds`, `/objects`.
  `WriteTransform` from the gizmo converts world to local.
- Delete, duplicate, rename, undo carry the subtree; a renamed parent renames
  its children's `parent`.
- Editor: Hierarchy rows nest with a fold arrow, children under parents, the
  folded state per project; `set_parent {"object", "parent"}` command (null
  makes a root, keeping its world place), drag a row onto another row
  (`EditorUIProjectScene`, `EditorUIProjectSceneCommands.cpp`; the
  `editor-commands` skill).
- `GhostBehaviour.h`: a behaviour's Transform stays local; `Transform::World`
  reads its world one. Bump `GHOST_BEHAVIOUR_ABI_VERSION` and
  `GHOST_MODULE_ABI_VERSION`.
- Scene contract sync: `kArchitectSystemPrompt`, the template, components.md.
- Accept: a scene with a parent turned 90° and a child at local (1,0,0):
  `/objects` gives the child at the parent's world point plus (0,0,-1) to
  1e-5; moving the parent by the gizmo moves the child's world point by the
  same; Stop restores both; a cycle loads both as roots and the check names
  it; Cities and Sands open and play with unchanged screenshots
  (`pixels-debug.py diff`, 0 changed pixels).

### M2 Run objects for games (engine, module ABI bump) — DONE
- `SceneService::Spawn(const EntitySpec&, SceneObjectHandle parent = {})`
  → handle; `WriteTransform(handle, local)`, `Write…(handle, …)`,
  `Despawn(handle)`; the name forms stay. Spawn names are unique per run
  (`Field Vacuum`, `Robot 12`); a taken name is refused as today.
- `IGame::ListObjects` gains the parent of each name, and a flag for run
  objects, which the Hierarchy draws dimmed with a run mark, as Unity draws
  nothing different but its scene is not saved either.
- The Hierarchy draws only the rows in view (a list of hundreds of objects
  costs no more a frame than one of twenty); children start folded.
- Accept: a test game spawns 1000 objects and writes each a frame: the
  writes cost under 0.5 ms more than writing 1000 instance copies (as
  first written this said `measure_render`, which times the drawing, not
  the writes: 1000 objects drawn one by one is M3's to bring down); the
  Hierarchy's frame cost with 1000 rows under 0.2 ms.

Built: `SceneObjectHandle` (the entity and its world's number, new with
every ApplyScene and never repeated in the process) and `SceneService`'s
`SpawnObject` (under a parent handle), `FindObject`, `IsAlive`, `NameOf`,
`Despawn`, `WriteTransform`, `ReadTransform`, `ReadLocalTransform`,
`WriteText`, `WriteSpriteColor`, `WriteMeshColor`, the name forms now
through them; an index of children (`childrenByParent`, with
`waitingChildren` for a parent not made yet), so a write places only what
hangs below it; `SpawnedComponent` and `IsSpawned`; `ObjectsVersion`, a
process-wide counter moved by every make, destroy, rename and reparent.
`IGame::IsRunObject` and `ObjectsVersion` (module ABI 114). The Hierarchy
reads the objects only when the version moves, builds its rows only then
or when the folding does, draws the rows the card shows, starts every
parent folded (`expandedObjects`), opens the selection's parents and
scrolls its row into the card, and dims a run object with "run" at the
row's right; `get_state`'s `editor.hierarchy` says its objects, rows,
drawn rows and CPU milliseconds over 60 frames; `list_objects` and
`get_object` say `run`.

Verified (Windows, a throwaway project whose game spawns `count` cubes and
writes each every frame, timed around the writes alone over 60 frames):
in the development runtime (-O2) of its export, 1000 copies of an instance
batch 0.006 ms, 1000 objects by handle 0.021 ms, by name 0.062 ms, and
1000 parents by handle with two children each (3000 placings) 0.147 ms; in
the Debug editor 0.006, 2.50, 3.81 and 8.56 ms. Drawing the same 1000 in
the player (`measure_render`, 2560 x 1441): CPU median 0.87 ms one by one
against 0.15 ms as a batch, M3's baseline. The Hierarchy with 1001 objects
drew 14 rows at 0.149 ms mean, 0.236 ms max, in the Debug editor. Stop
took the 151 run objects of 50 parents away and the game made them again
in OnAuthoredSceneChanged, the selection kept; a selected child of a folded
parent opened it and was scrolled into the card.

### M3 The renderer instances objects (engine) — DONE
- Objects whose MeshRenderer draws the same mesh in the same material (a key
  of mesh name or generated-mesh id plus every material field) are drawn
  instanced in every pass — colour, each shadow cascade, depth, the screen
  albedo — culled an object at a time, as `CullInstanceBatches` culls copies.
- What a batch had moves onto the MeshRenderer: `lods` (InstanceDetail:
  mesh and fromDistance), `drawDistance`, `castsShadows`, the per-object
  `tint` already being its colour. Parsed, written, inspected, offered to the
  Architect.
- Path tracing traces them as it traces objects (batches were raster only).
- Accept: Sands' scene with every batch copy turned into objects (a branch
  of it, M6 early) costs within 5 % of today's `game.render` GPU and CPU ms
  at the same camera (`measure_render`, three cameras named in the commit).
  As done: the Sands comparison is M6's, whose acceptance already holds it
  to this 5 %, since Sands' objects are made there; M3 was accepted on a
  test game's 1000 objects against 1000 batch copies (Verified below).

Built: `MeshLod.h` and the MeshRenderer's `lods`, `drawDistance` and
`castsShadows` in `MeshRendererSpec`, `MeshRendererComponent`, the parser
(read, merged, written when not the default), the Inspector (`lods` a
read-only row of its JSON, handed back whole so undo restores it) and the
Architect's prompt; `SharedMeshPrefix`, `IsSharedMeshName`, `IsMadeMeshName`
and `SceneService::SetSharedMesh`/`ClearSharedMesh`/`SharedMesh`, an
object's mesh component kept by `PutMadeMesh` (D7), and every reader of a
game-made mesh (raster, traced, depth, screen albedo, picking, outlines)
asking `IsMadeMeshName`; `SceneRenderer::PlaceObjects` (run by the shadow
pass, for it and the colour pass): an object's group found by
`IsSameLook`, the last object's first and a hash after, its level picked
by its distance, past its draw distance hidden, and the groups of two or
more appended to the placed batches, which the batches' own culling and
instanced draws now take as a MeshRenderer and a colour (D8); the colour
pass draws an object alone only as placed, in the level's mesh; a hex
colour of six digits read without copying or `std::stoi`;
`get_state`'s `game.render.objects` (alone, instanced, hidden, groups,
objects at each level, the last raster frame's). Module ABI 115. Left
as they were: a traced frame draws every object at its nearest mesh,
whatever its distance and castsShadows; the depth-only and screen-albedo
passes of a traced frame still draw an object at a time.

Verified (Windows, builds 1049-1052, a throwaway project whose game spawns
1000 cubes on a grid and moves them every frame): drawn as 1000 objects of
one look and as an instance batch of 1000 copies, the held frame is the
same to the pixel inside the Game view (0 of 838,000 differ, with the
sun's shadows and without); `game.render.objects` 1000 instanced in 1
group, 8 colours 1 group, a roughness each 1000 alone, a shared
`generated:` box 1000 instanced (its outline box from the shared mesh,
0.4 half extents at scale 0.4), and with a sphere lod from 20 m and a draw
distance of 40 m 117, 499 and 384 hidden, the numbers worked out from the
camera's place by hand. CPU ms a frame in the development runtime (-O2)
of its export at 2560 x 1440, medians of two runs: nothing 0.36-0.38,
the batch 0.46, 1000 objects of one look 0.53-0.55, in 8 colours 0.54, of
a shared mesh 0.55, with lods 0.52, a look each (every one alone, as all
were before) 1.13-1.15; GPU ms the same for the batch and the objects
(about 2.45). So an object drawn with its group costs about 80 ns more
than a batch's copy and a fifth of what it cost alone. A floor and two
pillars of one look were one group of 3; castsShadows off on one took it
out (alone, its shadow gone, 523 pixels), on the other too made the two a
group again (2,059 more), and two undos gave back the first picture to the
pixel. Sands' stopped Game view against the build before M3: 1 pixel of
961,000 differs, by 12 of 255, at an edge of its 4 windows or 2 collection
points, which are now drawn as two groups (the model matrix multiplied on
the GPU); its Scene view, 1 pixel by 7 (build 1049).

### M4 Particle systems (engine) — DONE
- A `ParticleSystem` component on an object: a mesh particle mode (what
  `InstanceBatch` gave grains and memo marks: mesh, material, copies as
  position, rotation, scale, tint) and a puff mode (what `PuffBatch` gives),
  the particles data the game writes through `SceneService::Particles(handle)`,
  in the object's space or the world's. Drawn by the code that draws batches
  and puffs today. Listed, picked by its bounds, outlined, inspected (count,
  mode); never its particles.
- Accept: Sands' grains and dust as two objects draw the same picture as
  today (`pixels-debug.py diff` with the simulation held and seeded: 0
  changed pixels) at the same cost. As done: Sands' grains and dust become
  objects in M6, as its vehicles do; M4 was accepted on a test game that
  draws the same grains and dust both ways from the same numbers (Verified
  below).

Built: `Particles.h` (`ParticleMode`, `ParticleSpace`, `MeshParticle`,
`PuffParticle`, `ParticleSet`, `ParticleBox`, `ParticleCount`);
`ParticleSystemComponent` and `ParticleSystemSpec`/`ParticleSystemEditSpec`,
read from the entry with a MeshRenderer's fields (a mode or space it does
not know named and the default's), written by mode (a mesh system's
MeshRenderer fields through `WriteMeshRendererFields`, shared with the
MeshRenderer's entry; a puff system's drawDistance, softMetres and
sunGlow); `SceneService` makes it with an empty set, keeps the set when
`WriteAuthoredComponents` writes its settings, reads it back, and answers
`Particles(handle)`; `SceneGame`'s card (mode and space as choices, the
particles a read-only count, a mesh system's MeshRenderer rows without
opacity, transmission and ior, a puff system's three), Add Component,
remove, write-back, and `ReadBounds` by `ScenePhysics::ParticleBounds`,
which the editor's pick uses too; `SceneRenderer::PlaceCopies` (a batch's
copy loop, now a template over anything with a position, rotation, scale
and tint, times the object's matrix for a local system) and
`PlaceParticleSystems` after `PlaceObjects`, its meshes found by
`ResolveObjectLevels` (MakeObjectGroup's levels); `DrawPuffs` gathering
every puff system's too, each puff held by value, run on every raster
frame; `get_state`'s `game.render.particles` (systems, meshParticles,
puffs); the Architect's ParticleSystem line and `ProjectTools`' problem
for a mesh system drawing `"generated"`. Module ABI 116. Raster only, as
the batches were.

Verified (Windows, builds 1054-1057, a throwaway project whose game writes
`count` grains, spheres turned and scaled each its own way and tinted, and
`count` puffs from the run's time, into an instance batch and a puff batch
or into two run objects' ParticleSystems; a held run stepped 30 frames each
time): grains alone, 600 as a batch and as a system draw the same Game
view to the pixel (`pixels-debug.py diff --threshold 0`: largest
difference 0), and puffs alone too (0); with both on screen, two shots of
the batches differ by 1 of 255 at 27 pixels and the batches against the
systems by 1 at 30 to 34, all of it the puffs' (none without them), so
the systems are the batches' picture within the batches' own noise; and
local systems whose objects are at the origin within the same. CPU ms a frame in the development runtime of its export at
2560 x 1441, 1200 grains and 1200 puffs, medians of the two steady rounds
(the first ran at another clock): nothing 0.113-0.121, the batches
0.236-0.245, the systems 0.238-0.242; GPU 2.47-2.50 against 2.47-2.49. The
card says 600 particles; an edit of castsShadows with the game writing
nothing kept the 600; Dust turned to "mesh" drew none and undo gave back
its 600 puffs; the outline is the particles' box (6.50 x 0.42 x 6.56
half extents about (-0.04, 0.45, -0.01)), 3 m higher for the local systems
3 m up; a click in the Scene view beside the dust's empty object picked
Grains, and one on nothing picked nothing; an authored puff system was
saved as `{"type": "ParticleSystem", "mode": "puff", "space": "local",
"drawDistance": 100, "softMetres": 0.9, "sunGlow": 2}` and loaded by the
export, a mesh one with its mesh, colour, roughness, lods and castsShadows,
a mode of "smoke" refused by name, and Add Component and remove on a cube
left its MeshRenderer's outline as it was. Sands rebuilt against ABI 116:
its stopped Game view is M3's to the pixel but 5 pixels by at most 3 near
the horizon, where it is the picture from before M3 to the pixel (M3's
shots were taken after a run of it was played; not traced further), so
nothing M4 drew differs from what the engine drew before.

### M5 The batch APIs go (engine, module ABI bump) — DONE (after M6)
- `SetInstanceBatch`, `ClearInstanceBatch`, `InstanceBatches`,
  `SetPuffBatch`, `ClearPuffBatch`, `PuffBatches` leave `SceneService`;
  `InstanceBatch.h` and `PuffBatch.h` become the renderer's own.
- CLAUDE.md: the batch sentences in "Decisions" rewritten to this plan's;
  sands-engine.md E4 and E37 say they are superseded here.
- Accept: the engine builds with no game-facing batch symbol; grep finds none
  in Cities.

Built: the six calls and their members gone from `SceneService`;
`InstanceBatch.h`, `InstanceBatch.cpp` and `PuffBatch.h` deleted rather than
kept as the renderer's, since nothing draws a batch any more: the renderer's
placed batches are the groups of objects and the mesh particle systems,
`PlaceCopies` takes a system's particles alone, `kMaximumInstanceLevels` is
`1 + MaximumMeshLods`, and `DrawPuffs` gathers the puff systems alone; the
batches' GPU cache (`instanceBatchCache`, `ReleaseUnheldInstanceBatches`)
went with them. `SceneRenderer.h` includes the component headers it used to
get through `InstanceBatch.h`. Module ABI 117. Done after M6 at the user's
word ("M6 first"), so Sands never stood unbuildable on its branch.

Verified (Windows, build 1060): the engine builds; no `InstanceBatch`,
`PuffBatch`, `SetInstanceBatch` or `SetPuffBatch` is left in its sources or
in the bundle's SDK headers, nor in Cities' `src/`; Sands on objects built
against ABI 117 draws the three views of M6 as it did on build 1059, to
the pixel but one by 1 of 255 in the dust (0, 0 and 1 pixels; the same
object, group and particle counts).

### M6 Sands on objects (project-sands repository, after M1–M4 land) — DONE
- Vehicles: an object a vehicle owned ("Field Vacuum"), its Wheel, Broom and
  Trailer children (a trailer's wheels its children), placed by
  `PlaceVehicles` through handles. Robots, clerks, logistics pieces, memo
  marks and the held tool (a child of the camera) as objects; grains and dust
  as two ParticleSystem objects. A D-entry in Sands' plan (sands.md) and its
  E4 uses rewritten.
- Accept: buy a car during Play (`game_vehicle`), `list_objects` names it
  and its children, `select_object` outlines it at its place, Stop takes it
  away; the frame's cost within M3's 5 %.

Built, in Sands (`4cf4022` on its `scene-objects`, its D157 and G27;
numbered D157 since another session's D156 took the number first):
`SandsObjects.cpp` (`EnsureObject` with a lambda that makes the spec, so a
name is built only when an object is made; `PlaceObject`, `RemoveObject`)
and every file that drew a batch. A robot or a piece is an object at its
place in the Core's list, made again for another model or kind; a child is
placed in its parent's space; the meshes the batches were handed are shared
meshes; the grains and the dust write `SceneService::Particles`. As done:
the held tool is a root placed in the world, not the camera's child, since
it lies on the sand where the player aims for most of its life (Sands'
D82); Sands' plan keeps its landed G items as they were and gains D157 and
G27, D9 pointing to D157. In the engine, for "outlines it at its place": a
model is built at its own size, so the editor's pick and outline take an
object drawn with a mesh file by that mesh's box (`SceneRenderer::MeshBox`,
`ScenePhysics::Raycast` with a `MeshBoxLookup`, `SceneGame::ReadBounds`),
the cube and the sphere spanning -1 to 1 as their scale did (`0c1703e4`).

Verified (Windows, build 1059; the details in Sands' G27): a Field Vacuum
bought with `game_vehicle ask` in a held run with saves off is listed with
its four wheels and its broom under it, outlined by its model's box (1.49
x 1.27 x 1.94 m half extents) and picked by a click on its body or its
tank; Stop takes it away. Three views of a seeded test-ground run against
master's batches: 27, 33 and 9 pixels differ by more than 2 of 255, at
most 52, at edges of what is drawn alone now; render cost in each one's
development export at 2560 x 1441 within 5 % (CPU 0.90-1.07 ms against
0.88-1.09, GPU 2.36-2.47 against 2.36-2.45).

## Acceptance

Sands, played: every drawn thing is a row of the Hierarchy or a particle of a
row's ParticleSystem; a car bought in Play is listed, pickable and inspectable
with its wheels nested under it; Stop removes it. No game-facing API draws
anything that is not an object's component.

Met 2026-11-07 (M6's and M5's Verified), but for the heightfield, the ground
layer and the sky, which are an object's components already (the Desert's).

## Risks

- Cost: hundreds of entities written a frame and walked by every pass. M2
  and M3 have numbers to meet before Sands moves.
- Parenting touches every transform reader; a missed one draws a child at its
  local place. M1's test scene and the 0-pixel diffs of Cities and Sands are
  the guard.
- Sands is another repository: M6 lands there only after the engine's ABI
  bumps are in, as CLAUDE.md requires.

## Out of scope

- Prefabs; a run object saved into the scene; joints between bodies.

## Log

### Status until 2026-11-15

> **Status: DONE (2026-11-07)**, M1 to M6, both `scene-objects` branches
> merged into their masters at the user's "Merge both" (not pushed): the
> engine's by a fast-forward, project-sands' as `cb237d6` once that
> checkout's D156 (another session's vehicle design, the number this
> branch first took) was committed, the plan keeping both decisions:
> parenting (module
> ABI 113, behaviour ABI 6), handles, run objects and the cached Hierarchy
> (114), objects alike drawn together with lods, draw distance,
> castsShadows and shared game-made meshes (115), the ParticleSystem (116),
> a mesh file's object picked and outlined by its mesh's box, Sands drawn as
> objects (its D157, G27, done before M5 at the user's "M6 first"), and
> the batch APIs gone (117). D1 and D2 chosen by the user 2026-11-07; D5
> and D6 settled in M1, D7 and D8 in M3, D9 in M4, as written below.
> Sands' master built against the merged engine (build 1060) and played,
> its saved Field Vacuum listed with its wheels and broom; the worktrees it
> was made and measured in are gone. Not checked: a behaviour reading
> `entity.world` (no test behaviour was built); a traced frame (this
> Windows machine has no tracer); a memo's square in Sands (none is open
> before its tutorial's sixth form); Cities, which does not build against
> the engine since before this plan (`Theme::TextWhite` and
> BendGUI::DrawText's old signature, gone from the SDK), though no batch
> symbol is in it.
