# Cities: everything in the scene is an object

**Status:** done (2026-10-10).

> Superseded by cities-on-scene-game.md (2026-10-11): D4 ("look, don't
> touch") is reversed — every road and building is a scene.json object the editor
> edits like any project's — and CityObjects is gone; a junction's surface is now
> its oldest road's (that plan's D3).

## Problem

Cities answers none of the editor's authoring questions. `CitiesGame`
(`project-cities/src/CitiesGame.h`) overrides `Load`, `Save`, `Update`,
`Render`, `DrawHud` and the rest of the running game, and nothing of
`Pick` / `ReadBounds` / `ReadTransform` / `ListObjects` / `ReadComponents`, whose
defaults say "nothing here". So the Scene view's hierarchy reads "No objects"
over a city full of roads, and nothing in it can be selected.

And there is nothing yet to list. A city is not made of objects:

- **Roads** are `Road` structs (`Core/Road.h`: the clicked points and a style)
  in a `RoadNetwork`, resolved into a `RoadGraph` that splits a road wherever
  another joins it. `RoadNetworkRenderer` draws the whole network as THREE
  meshes — asphalt (every road and junction surface), lane paint, node marks —
  rebuilt together. No road owns a mesh.
- **Junctions** (`RoadNode`) belong to no single road; their surface is in the
  shared asphalt mesh.
- **Buildings** are `PlacedBuilding` lists of boxes, **cars** are `Vehicle`s that
  exist only during a run, and the **ground** and the highway's **end markers**
  are constants — all drawn as immediate `DrawBox` / `DrawGround` calls.

## Goal

As in Unity, everything the scene shows is an object in the hierarchy: a name,
a Transform, and the components it has — a road is one object whose
MeshRenderer holds that road's own mesh, and two separate roads are two
objects with two meshes. The Scene view lists, picks, outlines and inspects
them through the `IGame` calls the editor already makes (components.md M4); the
renderer draws each object's own mesh, so what is listed is literally what is
drawn.

## Decisions

**D1 — What one road object is.** The screenshot of 2026-10-10 has a "<" of two
roads joined at a point, and that point on the long highway.
- (a) *Recommended.* **Each road as drawn** (`Road`): what the player built in
  one stroke, whatever it joins later. The highway is one object however many
  roads join it. Stable: it is what the save stores and what the tools make.
- (b) Each connected piece of network: everything joined together is one
  object, and a road drawn to join it merges two objects into one.
- (c) Each graph edge: the highway becomes three objects the moment two roads
  join it, and their names change with every junction.

*Decided 2026-10-10: (a).*

**D2 — Junctions.** A junction's surface belongs to no road.
- (a) *Recommended.* **Its own object** ("Junction 3"), with a MeshRenderer of
  just that surface — as a crossroads prefab would be in Unity. A road object's
  mesh then stops where the junction's starts, exactly where the asphalt is
  already cut today.
- (b) Folded into one of the roads that meet there (the oldest), so there are no
  junction objects, but one road's mesh carries a square of crossing.

*Decided 2026-10-10: (a).*

**D3 — What else becomes an object, in this plan.**
- (a) *Recommended.* **Everything drawn**: roads, junctions, buildings (one
  object per building, a MeshRenderer of its boxes), the ground, the two
  highway end markers, and the cars while a run is on (they appear and vanish
  in the hierarchy as they spawn and leave, as instantiated objects do in
  Unity's Play mode).
- (b) Roads and junctions now; the rest in a later plan.

*Decided 2026-10-10: (a).*

**D4 — Editing.**
- (a) *Recommended.* **Look, don't touch, first**: objects are listed, picked
  in the viewport, outlined and inspected, with their Transform and components
  read-only. Building in Cities stays the job of its own tools (the road and
  building tools in the Game view during Play).
- (b) Editable as well: dragging a road with the gizmo moves its points and
  re-derives the junctions it touches, a building can be moved or deleted. Much
  larger — a moved road changes its neighbours' meshes — and wants its own plan.

*Decided 2026-10-10: (a).*

Assumed unless the user says otherwise: a road's **lane paint** is part of that
road's object, as a second material of its MeshRenderer (it is drawn in the
see-through pass, as now), and the **node marks** — the circles on bends and
ends that show the build tool where it can snap — stay a tool overlay, not
objects.

## Milestones

Each is one commit in the repository it touches, verified with numbers.

**M0 — One mesh per object, nothing visible changes.** `RoadNetworkRenderer`
builds a mesh per road and per junction (asphalt and paint), from the same
`RoadGraph` and the same trims, instead of three network-wide meshes; a dirty
road rebuilds its own mesh and the junctions it touches. *Verified:* the city's
Game and Scene views 0 pixels different from before (`pixels-debug.py diff`
over the viewport), for the seeded highway and for a saved city with junctions.

*Landed* as Cities `f54b816`, in a worktree of each repository
(`project-engine-cities-objects` on branch `cities-objects`, with an editor
of its own on port 9092; `project-cities-objects` on branch `objects`), as
CLAUDE.md asks of parallel work. `RoadNetworkRenderer` keeps a `RoadMesh`
(asphalt and paint) per road in the network's order and a `JunctionMesh` per
node whose surface comes out non-empty; a dead end's cap is written into the
road that ends there; the node marks stay one mesh. Two things differ from
the plan's text: **a change still rebuilds every mesh**, as it rebuilt the
three before — the graph is re-derived whole on any change anyway, and a
per-road rebuild is an optimisation nothing needs yet; and `RebuildIfDirty`
takes the network's roads beside its graph, which is how an edge finds its
road's mesh. No engine change.

*Verified* on engine build 222 against the module built from Cities
`a0c3932`: the user's city (6 roads and no junction — its "<" crosses the
highway without joining it, as M1's list showed; this said "one junction"
until then) and a test city (the
highway, a road crossing it, a T, a bent road, dead ends) are 0 pixels
different in the stopped Scene and Game views, largest difference 0, with the
baseline itself repeating to 0; `lsof` shows the editor mapping the new
module, whose `RebuildIfDirty(deque<Road>, RoadGraph)` the old one lacks.
During Play a road drawn from open ground onto the highway finished into a
new T (screenshot), and after Stop the Scene view was 0 pixels from the
baseline and the Game view differed only in the top bar's Play button.
155 checks pass.

**M1 — The city as a list of objects.** A `CityObjects` view in Cities that
names every object (Road 1…, Junction 1…, Building 1…, Ground, End Marker A/B,
Car 1… during a run) with stable names across a rebuild, its Transform, bounds
and components; `CitiesGame` answers `ListObjects`, `ReadTransform`,
`ReadBounds` and `ReadComponents` from it (MeshRenderer: the mesh's name and
triangle count, its material; a Road component: width, points, buildable).
*Verified:* `/objects` lists them with positions that match the city's own
data; the hierarchy shows them.

*Landed* as Cities `8bec8e6`. `CityObjects` (`src/Systems/CityObjects.h`)
answers from the city's own data on every call — `CitiesGame` hands it a
`Sources` of borrowed references — so it holds nothing that can go stale.
Names: "Ground", "Highway" (the trunk road) and "Highway End A"/"B", then
"Road 1"… for the other roads in drawn order, "Junction 1"… for the
renderer's junction meshes in graph order, "Building 1"… in placed order.
Transforms: a road's and a junction's mesh is built in world space, so its
Transform is a position only — the middle of the road's mesh, the junction's
node — at no turn and a scale of 1; a building's is its base, yaw and scale;
an end marker's its centre and yaw. Bounds are the meshes' boxes (a
building's its boxes in its own frame, turned). Components are read-only
fields: a MeshRenderer (mesh, material, and for a road its paint) and a
Road, Junction or Building component; the ground and the end markers have a
MeshRenderer only. `ReadColliderBounds` answers nothing — the city has no
physics. `RoadNetworkRenderer` gained read accessors (`MeshSummary` per road
and junction, a junction's arm count), and the end markers' placement moved
into `CitiesGame::PlaceEndMarkers`, shared by the draw and the list. Cars
are M3's.

*Verified* on engine build 222:
- The test city lists ten objects, `/objects` putting them where the data
  does: the junctions at the crossing's (0, 0, 0) and the T's (18, 0, 0), the
  highway's ends at x ±50.5, y 0.5 (half a 1 m side past each end) with yaws
  of ∓90°, Road 2 (the T's stem, z −30 to the highway) centred at z −15.75,
  and a building added at (10, 0, 6) turned 30° with the quaternion
  (y 0.2588, w 0.9659).
- Each is selected from the hierarchy ("Selected: Road 2", "Building 1"),
  outlined along what it covers, and inspected: the stem's mesh of 38
  triangles; Junction 2's own 296-triangle mesh, asphalt `#1F1F21`, "3 road
  ends"; the building's "2 boxes", `#B38066`, "4.00 m by 3.00 m", "3.00 m" —
  all as its data says.
- The user's city lists its six roads, the ground and the ends, and no
  junction (see M0).
- Nothing drawn changed: the Game view 0 pixels from M0's baseline, the
  Scene view differing only at x ≥ 1921 px, the inspector's column, where
  "No objects" became the list. 155 checks pass.

**M2 — Picking and outlines.** `Pick` meets roads and junctions by their mesh's
triangles and buildings by their boxes; the selection is outlined.
*Verified:* clicks at computed points select the expected object (log
"Selected: Road 2"), including a junction between two roads.

*Landed* as Cities `52364c5`. `CityObjects::Pick` meets roads and junctions
on their meshes' own triangles (Moller-Trumbore, either side up; a road's
asphalt and paint, which `RoadNetworkRenderer` now hands out as the buffers
it keeps), a building on each of its boxes and an end marker on its box,
turned as they stand (a slab test in the box's frame, written in Cities
rather than borrowed from the AI scene's `ScenePhysics`), and the ground
plane inside its square; nearest wins. The outline was already M1's
`ReadBounds`, so nothing else changed.

*Verified* on engine build 222, the test city with its building, the Scene
camera dollied in six wheel ticks: a click on each junction, the building,
each of the four roads, an end marker and open ground logged "Selected:" that
object, nine of nine, with a click on the sky between each; a click between
the arms of the bent Road 3 — inside its box, off its mesh — selected the
Ground; Junction 2 selected is outlined at the T with the gizmo on it, and a
click on the sky brings the frame back to 0 pixels from the unselected one.
155 checks pass.

**M3 — Cars and the run.** Cars appear in the hierarchy while Play is on and are
gone after Stop, without the list jumping under the selection.
*Verified:* `/objects` during a run lists the spawned cars at their
`Vehicle` positions; after Stop it lists none.

*Landed* as Cities `7a57208`. A `Vehicle` carries an `Id`, numbered from 1
each run by the spawner in the order cars enter; `CityObjects` lists each as
"Car <Id>" after everything built, so a car's name stays with it while the
cars before it leave and no row above it moves. Its Transform is its position
and yaw, its outline the box it is drawn as (`TrafficSettings::CarSize`), its
components a MeshRenderer (that box, its colour) and a Car (speed, route
length and waypoints ahead); `Pick` meets it by its box. Stop drops the cars
as it always did, by building a new spawner.

*Verified* on engine build 222, the test city with its building: before Play
and after Stop, ten objects and no car. During a 30 s run 24 cars appeared,
named in the order they entered, at the highway's ends in opposite lanes
(z −0.25 and +0.25); each was dropped from the list as it reached a far end
(last seen at x ≈ ±50) while the others kept their names — Car 3 left
before Car 1, which had turned down the crossing road — and no name was ever
listed twice. The Scene view's hierarchy shows them during the run (below
the built objects, the list scrolling). Not click-tested: picking a moving
car, which uses the box test the end markers passed in M2. Measured on the
wall clock the cars cover 6.2–6.9 m/s against a configured 8; the editor's
clock clamps slow frames, and nothing here touches their speed.

## Acceptance

- Every thing the Scene view draws of a city is one row in the hierarchy and
  can be selected, by its row or by clicking it.
- A road object's MeshRenderer is that road's mesh and nothing else: removing
  the road from the city removes exactly its object and its mesh.
- The city draws exactly as before (M0's pixels), and Cities' own tests pass
  (`project-cities/run-tests.sh`).

## Out of scope

- Editing a city through the inspector or the gizmo (D4 b).
- Parenting (a road's paint as a child object, a building's boxes as children).
- Moving Cities onto the engine's own scene registry: its systems keep their
  own data, and the objects are what that data is to the editor.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-10. D1–D4 decided by the
> user the same day, all four as recommended (see each "Decided" line); the
> milestones below are written to them. All four landed 2026-10-10 as Cities
> `f54b816`, `8bec8e6`, `52364c5`, `7a57208`, on the Cities branch `objects`
> (a worktree), not yet merged into its master or pushed. What is left is
> under "Out of scope".
> The work is almost all in the Cities repository (`project-cities/`); the
> engine changes only if a milestone below says so.
> File:line references are snapshots — grep the symbol.
