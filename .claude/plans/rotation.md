# Things that can turn

**Status:** done (2026-09-26).

## Problem

Nothing in the engine can turn. `TransformComponent` (`Components.h`) and
`TransformSpec` (`SceneSpec.h`) are a position and a scale; `ObjectTransform`
(`IGame.h`) is the same two; `SceneRenderer`'s `EntityModel` builds translate ×
scale and says so ("Nothing rotates"). Every plan since has leaned on that
absence and written down that it was waiting:

- `scene-authoring.md` D3 deferred rotation, so the gizmo has Move and Scale and
  no Rotate (`GameHost::GizmoMode`), and the inspector has no row for it.
- `physics.md` chose its own small solver BECAUSE nothing rotates: every box is
  axis-aligned, so AABB–AABB, sphere–AABB and the floor test at `y - scaleY` are
  exact (`ScenePhysics.h`, and CLAUDE.md's decision on floor collision). Its
  D1 named rotation as the moment to reconsider.
- `rendering.md` put animation out of scope until rotation exists.
- `WorldConstants.h` explains friction by the same fact: a ball thrown sideways
  keeps little speed because it cannot roll.

The cost is visible in every scene: no ramp, no tilted roof, no spinning coin,
no door at an angle, no fallen pillar. A glTF model whose file rotates a part
arrives right only because `GltfLoader` bakes node transforms into the
vertices — the entity itself can never be turned.

## Goal

An entity can be turned: by the AI in the scene JSON, by an author in the
inspector and with a rotate gizmo, and by a script each frame. It is drawn
turned, shadowed turned, outlined and picked turned, and it collides as the
shape it now is — a box tilted into a ramp is something another box slides down,
and a box set on its edge rests on its edge. Every one of these is checked with
numbers from `/objects` or sampled pixels, as the last two plans were.

What does NOT change: nothing turns by itself. A body knocked at its corner
slides rather than tips over. Rotation is a POSE here, not a motion the solver
integrates — that is D3, and it is the line past which a physics library earns
its keep.

## Decisions to take first

**D1 — how is a rotation written?** Euler angles in degrees, a quaternion, or
axis-angle. **Recommended: Euler degrees, as flat fields `rotationX`,
`rotationY`, `rotationZ`** — the same flat naming as `x`/`scaleX`, readable in
the JSON, writable by the AI without arithmetic, and what an inspector shows.
Applied in one fixed order, R = Ry · Rx · Rz for column vectors (yaw, then
pitch, then roll — the order Unity uses, so an author's intuition carries over).
Quaternions are for the gizmo's internal arithmetic only, never for anything a
person or the model reads. Euler angles lock at pitch ±90°; the gizmo works in
world axes, so an author is never stuck there, and the scene contract accepts
the known trade.
*Decided 2026-09-26: a QUATERNION, not the recommendation.* What follows from
it, settled with the user the same day:
- JSON: `"rotation": {"x": 0, "y": 0.3827, "z": 0, "w": 0.9239}` inside
  `transform` — named keys, so there is no w-first/w-last order to remember.
  A missing key is its identity component (0, or 1 for `w`); what is read is
  normalised, and one that cannot be (all zeros, or not numbers) is identity.
  The serialiser omits an identity rotation, so a scene that never turns
  anything saves exactly as before.
- Edits: an edit op's `rotation` REPLACES the whole quaternion, never one
  component — a quaternion with one component changed is a different,
  unnormalised rotation, not a small edit of the old one.
- Inspector: three fields in Euler DEGREES, decomposed as R = Ry · Rx · Rz
  (Unity's order), converted to and from the stored quaternion. The order now
  binds only this display and the Lua helper below, not the contract.
- Lua: `entity.transform.rotation` is the quaternion, read as a table
  `{x, y, z, w}` and assigned as a whole; `scene.rotationFromEuler(x, y, z)`
  (degrees, the same order) and `scene.rotationAboutAxis(axis, degrees)` build
  one, so a spinning coin is one line and a script cannot write a broken one.
- There is no gimbal lock anywhere in the contract; Euler angles exist only
  where a person reads or types them.

**D2 — what does physics do with a turned body?** Treat it as its world-space
AABB, ignore its rotation, or collide it as the oriented box it is.
**Recommended: the oriented box.** Box–box by the separating-axis test (fifteen
axes, exact for boxes), box–sphere by the closest point on the box, and the
floor against the body's LOWEST point rather than `y - scaleY`. A world AABB
makes a tilted plank a solid wedge and a ramp impossible; ignoring rotation makes
the picture lie about the collision. The response stays the linear one
`physics.md` built — push-out along the contact normal, restitution, friction —
because the new work is in finding the contact, not in answering it.
*Decided 2026-09-26: the oriented box, as recommended.*

**D3 — does anything spin by itself?** An angular velocity and torque, or not.
**Recommended: not in this plan.** Without angular dynamics a body keeps the
orientation it was given; a script can still spin a coin by writing its
rotation each frame. (Since 2026-09-27 that is a behaviour rather than a script —
`native-behaviours.md` replaced Lua — and it still holds: `entity.transform.rotation`
is a `ghost::Rotation` in `GhostBehaviour.h`, made by `ghost::Scene::RotationAboutAxis`.) Tipping, rolling and toppling need an inertia tensor, contact
torque and a stable integrator — which is precisely the point `physics.md` D1
said a library becomes worth its surface. This plan makes that decision possible
to take later; it does not take it.
*Decided 2026-09-26: not in this plan, as recommended.*

**D4 — how does an author turn something?** **Recommended: a rotate gizmo of three
rings, the E key and a Rotate button** beside Move and Scale — W, E, R is where
every editor puts them, and E was left free on purpose — plus a Rotation row in
the inspector; holding Shift snaps to 15°. The drag, the undo step and the saved
scene go through the path Move and Scale already use.
*Decided 2026-09-26: as recommended, with one addition from reading the code:*
scale is a half-extent along the object's OWN axes, so once it can turn, the
Scale gizmo's handles follow those axes (as Unity's do) — dragging the red
handle of a turned box stretches it along its own x. Move and Rotate stay in
world axes.

## Milestones

### M0 — the pose, drawn

- `TransformComponent` and `TransformSpec` gain a unit quaternion (D1);
  `SceneParser` reads `transform.rotation`, normalises it, replaces it whole in
  `ApplyEdits`, and serialises it only when it is not the identity; the Lua
  usertype (`SceneService::Bind`) exposes it as `transform.rotation` with the
  two `scene` helpers; `kArchitectSystemPrompt` describes it, with the
  quaternions for common turns written out. One commit across every sync point
  (CLAUDE.md), `GHOST_MODULE_ABI_VERSION` bumped, Cities rebuilt.
- `EntityModel` becomes translate × R(q) × scale; the shadow pass uses the same
  matrix, and the normal matrix is already the inverse-transpose
  (`rendering.md` M0), so lighting follows for free.
- `/objects` reports each object's rotation beside its position and scale, and
  CLAUDE.md's description of the route says so.
- The comments that say nothing rotates — `SceneRenderer.cpp`, `GameHost.h` — go.

**Acceptance:** a scene whose cube is turned 45° about Y
(`{"y": 0.3827, "w": 0.9239}`) shows a diamond from above and a sampled shadow of
the same shape; `/objects` reads back that quaternion; a scene that names no
rotation renders pixel-for-pixel as before and saves byte-for-byte as before.

**Landed as** `feat(scene): an entity can be turned` (build 137, ABI 20 → 21).
`Infrastructure/Rotation.h` is the contract's one rotation: a POD `Rotation`
(x, y, z, w; no turn by default) that `TransformComponent` and `TransformSpec`
both hold, and `RotationMath` over glm — `ToQuat`/`FromQuat`, `Normalized`,
`IsIdentity`, `AboutAxis`, `FromEulerDegrees` (Ry · Rx · Rz). `Normalized`
returns a quaternion already unit to float precision UNCHANGED, which makes it
idempotent: without that a turned scene would move an ulp every time it was
saved and read again, and `TryParseJson(SerializeSpec(spec))` would no longer
reproduce the spec. SceneParser reads `transform.rotation` tolerantly (a missing
or wrong-typed component is its identity value; all zeros, or not an object, is
no turn), carries it whole on an edit op (`std::optional<Rotation>`), and writes
it only when it is not exactly the identity. The Lua `Transform` gains a
`rotation` property — a fresh `{x, y, z, w}` table on read, a whole table
normalised on write, anything else ignored — and `scene` gains
`rotationAboutAxis(axis, degrees)` and `rotationFromEuler(x, y, z)`. `EntityModel`
is translate × `mat4_cast(q)` × scale; the identity's matrix is exact, so an
unturned entity is drawn from the same floats as before. One change from the
plan: `ObjectTransform` gained its `glm::quat rotation` HERE rather than in M3,
because `/objects` is built on `ReadTransform`; `WriteTransform` writes it
through, and since the editor edits a copy of what it read, a Move or Scale of a
turned object keeps its turn. `/objects` names the components (`"rotation":
{"x", "y", "z", "w"}`) for the reason the JSON does. The prompt teaches the
quaternion with worked values, the whole-replace rule for edits, the script
property and helpers, and — true until M1/M2 — that physics and
`scene.raycast` still see a turned entity as its UNTURNED box, so a turn is for
looks for now. Comments that said nothing rotates (`SceneRenderer.cpp`,
`GameHost.h`, `IGame.h`, `ScenePhysics.h`, `WorldConstants.h`) were rewritten,
and so was CLAUDE.md's floor decision ("exact because nothing rotates" became
"exact for the unturned box"); CLAUDE.md and BUILD.md describe the new
`/objects` body.

**Verified** 2026-09-26, builds 136 (before) and 137, at 2× (2560×1504). A
scratch C++ test of SceneParser and RotationMath, 36 checks, all passing: no
rotation parses to identity and is not written; a turned one normalises and
round-trips to the same bits and the same text; all zeros, a string component
and an array are identity without losing the rest of the scene; an edit op
replaces the rotation whole, one without a rotation keeps it, an add carries it;
`FromEulerDegrees(20, 35, 50)` equals Ry(35)·Rx(20)·Rz(50) from `glm::rotate` to
1e-5; +30° about z lifts +x; the identity's matrix is exactly `mat4(1)`;
normalising twice changes nothing. The fixture `rotation-test` (debug-data):
two static white cubes of half-extent 0.8 floating at y 1.5, one turned 45°
about Y, under a sun straight overhead (so each shadow IS its top-down
silhouette) and a magenta sky (so the target's rectangle, 628×1360 at
(966, 124), is found in the screenshot). `/objects` read back
(0, 0.3826834, 0, 0.9238795). The fixed Game camera was rebuilt in Python and a
5 cm grid of ground points around each cube predicted against its footprint,
skipping points within 5 cm of the footprint's edge or whose camera ray passes
within 3 cm of either box: the turned cube's shadow matched the DIAMOND at every
point (835 of 835 shadowed, 1608 of 1608 lit), the straight cube's the square
(853 / 853, 1615 / 1615); scored against the swapped shapes the same pixels
mismatch 253 and 200 times, so the test tells them apart. Top faces the same
way at y 2.3: 925 of 925 on and 2144 of 2144 off for the diamond, 961 / 961
and 2160 / 2160 for the square. Without rotation: seven of the eight views
shot on build 136 (the four scene projects, Scene and Game) and both of Cities'
are identical to the pixel on build 137; the eighth, `render-test`'s Game view,
has no baseline — the toggle click on build 136 silently missed and its "Game"
shot is the Scene view, and the bundle was gone before it was noticed (its
Scene view, and the other three Game views, are identical). Every project's
`scene.json` is byte-identical after being opened and left on build 137. The
editor path: Position z of the turned cube typed from 0 to 1 in the inspector —
`/objects` and the `scene.json` the editor wrote both kept the quaternion (the
straight cube got no rotation field); Cmd+Z put z back with the turn intact, on
disk too. Lua, in the fixture `rotation-lua`: a spinner assigning
`scene.rotationAboutAxis({y = 1}, angle)` with `angle += 90 * dt` read back, over
245 `/objects` samples in 3 s of Play, a unit quaternion whose angle was a whole
number of 1.5° substeps every time (worst 3e-5°), 1.5° on the first running frame
and rising monotonically; a prober checking six things once and writing
10 + their bits into its x read 73 (all six: writing a field of the table read
changes nothing, an unnormalised table is normalised, `rotationFromEuler(0, 90,
0)` is 90° about Y, `rotationFromEuler(0, 0, 30)` equals
`rotationAboutAxis(z, 30)`, a number assigned is ignored, a zero axis is no
turn), and its final `rotationFromEuler(20, 35, 50)` matched an independent
Ry·Rx·Rz to 2e-7; Stop put both back to no turn at their authored places.
Cities rebuilt against ABI 21: 155 checks, 0 failed, its repository clean.

### M1 — seeing and picking what is turned

- The selection outline and the collider outlines are ORIENTED boxes:
  `EditorOverlay::DrawBox` takes a rotation, and the authoring surface reports
  one — `ReadBounds` and `ReadColliderBounds` gain it, which is an `IGame`
  change, so the ABI is bumped in the same commit.
- `ScenePhysics::RayHitsBox` and `Raycast` test the oriented box: the ray is
  carried into the box's own frame and the slab test runs there. It stays the one
  ray test in the engine (CLAUDE.md), so the editor's picking and `scene.raycast`
  both learn rotation at once.

**Acceptance:** a plank rotated 45° about Z is outlined along its own edges, not
by the box around it; clicking the empty corner of that surrounding box selects
nothing, and clicking the plank selects it; a script's `scene.raycast` straight
down onto the tilted plank reports it at the distance its face actually is.

**Landed as** `feat(engine): outlines and picking follow the turn` (build 139,
ABI 22 → 23; the 16:9 Game view had taken 21 → 22 in between). `IGame` reports a
box as an `ObjectBounds` — centre, half-extents along its own axes, and a
`glm::quat` rotation that defaults to no turn — through `ReadBounds` and
`ReadColliderBounds`, rather than two loose vectors, so a game that never turns
anything is untouched by it. `EditorOverlay::DrawBox` takes the rotation and
builds its model the way `EntityModel` does (translate, turn, scale); the gizmo
heads pass none. `ScenePhysics::RayHitsBox` takes one too and carries the ray
into the box's own frame; a box with NO turn skips that and runs exactly the
old arithmetic, so picking an unturned object cannot change by a rounding.
`Raycast` passes each entity's rotation, so the editor's picking and
`scene.raycast` learned it together — still one ray test. Two things differ from
the plan. The COLLIDER outlines stay unturned in M1: they exist to show what the
solver sees (`physics.md` M6), and the solver still takes a turned body to be
its unturned box, so `AiSceneGame::ReadColliderBounds` reports no turn until M2
makes the solver read one. And the bounds became a struct rather than one more
out-parameter. The prompt now says `scene.raycast` sees the turn while collisions
do not yet; CLAUDE.md's ray decision says how a turned box is met.

**Verified** 2026-09-26 on build 139. A scratch test of `RayHitsBox` against a
verbatim copy of the old one: 200 000 random rays at unturned boxes, every
answer identical to the bit (6915 hits); 20 000 at randomly turned boxes, every
one agreeing with marching the ray in 2 mm steps — same hit or miss, distance
within the step (324 hits). Picking: a 20-point grid of clicks over the Scene
view of the four scene projects, run on build 138 (M0, before) and on 139 with
the camera reset and a deselect after every hit — 6720 clicks, 906 selections
over 15 objects, 0 differences. The fixture `rotation-pick`: a plank of
half-extents (2, 0.1, 0.5) at y 3 turned 45° about Z, and six static probes.
Clicks, predicted by a Python model of the reset Scene camera and an
independent oriented-box ray test over every entity: the raised end selected the
plank (its unturned box would have missed there), the empty corner of the box
around it selected nothing (that box would have caught it), a point inside only
the unturned box selected nothing; then a 10-point grid over the whole region,
1418 unambiguous clicks (8 within half a point of a boundary skipped), every one
selecting what the turned plank predicts, where an unturned plank would have
disagreed on 76 and the surrounding box on 275. Outline, sampled differentially
against a deselected shot (the plank's #C08040 is close to the selection's
#ff9f4a): 225 of 228 samples along the plank's own edges carry the outline, 0 of
204 along the surrounding box's and 0 of 220 along the unturned box's, and all
1477 selection-orange pixels that appear on selecting lie within 1.3 px of the
plank's own projected edges. Collider outlines, as intended for M1: 194 of 220
samples on the unturned box's edges, 0 of 211 on the turned box's, 728
collider-coloured pixels with the switch on and 0 off. `scene.raycast`, each
probe writing its answer into its own z under Play: straight down at x −1, 0, 1
and 1.45 read 5.858578, 4.858578, 3.858578 and 3.621572 (independent: 5.858578,
4.858579, 3.858579, 3.621573; the unturned box would say 4.9 for all four and
the surrounding box 3.515); through the surrounding box's empty corner, nil (the
surrounding box: 2.5); sideways into the raised end, 4.658579 (unturned: nil);
worst error 1.1e-6 m; Stop put every probe back. Unselected Scene views of three
scene projects are identical to build 137's to the pixel; the fourth
(`add a red cube_…00-46-11`) differs only around its Yellow Sphere, which had
been moved from y 2.0 to 1.695 between the two shots — outside this work: the
project's own export of 19:35 already carries the moved value. Cities rebuilt
against ABI 23: 155 checks, 0 failed, loaded at boot.

### M2 — collisions with the shape that is there

- Box–box by the separating-axis test, giving the contact normal and depth from
  the axis of least overlap; box–sphere by the closest point on the oriented box;
  the floor against the lowest of a box's eight corners (and a sphere's centre
  less its radius, as now).
- `ScenePhysics::ColliderBounds` gains the body's rotation for a box (a sphere
  is the same ball either way), and `AiSceneGame::ReadColliderBounds` passes it
  on, so the collider outlines turn in the same commit the solver starts to —
  M1 left them unturned because that was what the solver saw.
- The support-contact ordering `physics.md` M2 settled — solved ground-up, the
  lower body standing firm — carries over unchanged.
- CLAUDE.md's decision on floor collision is rewritten to say LOWEST POINT
  rather than `y - scaleY`, in the same commit, since the second is no longer
  what the code does.

**Acceptance (via `/objects`):** a unit cube rotated 45° about Z comes to rest with
its centre at √2 ≈ 1.414 above the floor — on its edge, not sunk into it; a cube
dropped onto a plank tilted 30° slides down it, and onto the same plank tilted
20° stays put — the friction coefficient is 0.5, and tan 30° is above it while
tan 20° is below; two rotated boxes dropped onto each other never interpenetrate
after ten seconds of rest.

**Landed as** `feat(scene): turned bodies collide as the shape they are` (build
140; no ABI change — `IGame`, `Components.h` and `SceneSpec.h` are untouched, and
no game calls `ScenePhysics`). Each `Body` carries its turn's axes, read once a
substep since nothing spins. Box–box: `TurnedBoxAgainstBox`, the separating-axis
test over the fifteen axes (each box's three face normals, and the nine edge
cross products, skipping near-parallel edges), parting along the least overlap;
of two face axes that tie the more vertical wins, as with unturned boxes, and an
edge axis must beat the best face axis by 5 % to be taken, so a resting face
contact does not flip to an edge from substep to substep. Sphere–box:
`SphereAgainstTurnedBox`, the old test run in the box's own frame and its normal
carried back. The floor: `FloorRestHeight` is a box's lowest corner, how far its
three half-extents reach downwards once turned. Two unturned boxes, a sphere
against an unturned box and the floor under an unturned box all keep the code
they had, untouched, so nothing that turns nothing collides any differently. The
response is the one `physics.md` built — push-out along the normal, restitution,
Coulomb friction, support contacts ground-up — and its support test (a normal
at least 0.7 vertical) now also takes in a slope up to about 45°.
`ScenePhysics::ColliderBounds` reports the box's turn (a sphere's cube stays
unturned), so the collider outlines turn in the same commit the solver does.
CLAUDE.md's floor decision says LOWEST POINT; `ScenePhysics.h` says what is
exact; the prompt now offers ramps (slide above about 27°, rest below) and says
a body keeps its turn.

**Verified** 2026-09-26, builds 139 (before) and 140. Headless first: a scratch
harness stepping `ScenePhysics::Step` on a registry built from a `scene.json`,
compiled once against this solver and once against the committed one. The
fixture `rotation-regress` (fourteen unturned bodies: a faller, a box dropped
on a static one, a tower of three, a ball on a pad, a 2 kg box pushing a 1 kg
one, 10 kg on 1 kg, two balls meeting head-on) comes out identical to the bit
after 37 substeps and after 900. `rotation-physics` (sliders at restitution 0,
so the friction threshold is what is tested — at the default 0.6 a box bounced
off a tilted face along its normal hops a metre down even a 20° slope before it
settles): the 30° slider's distance along the slope fits s₀ + v₀t + at²/2 with
a = 0.6565 m/s² over 125 substeps, residual 7e-7 m, against Coulomb's
g(sin 30° − 0.5 cos 30°) = 0.6565. In the app, `/objects` every frame: every
running sample of the sliders and the ball equals a substep of the headless run
exactly, but the two taken at the authored start (1723 of 1725). Build 139 left
the edge cube at y 1.0 with its corners 0.41 m into the floor and both sliders
level on the ramps' unturned boxes; build 140: the edge cube at 1.4142137 (√2
1.4142136), its lowest corner 1.2e-7 above the floor; `Tilted Drop` (turned 30°
about X) on its lowest corner at 0.5964102 (0.4 cos 30° + 0.5 sin 30°); the 30°
slider slid off its ramp and stopped on the floor 3.25 s after Play; the 20°
slider landed, moved 3.7 cm while the landing's overlap was pushed out along the
ramp's normal, and was still from 1.04 s to the end of the run, 13 s; a box
turned about (1, 0.3, 0) dropped on a box turned about Y rested on it from
2.1 s. The deepest overlap between any two boxes over the last ten seconds,
by an independent Python separating-axis test on the `/objects` poses, was
5.004 mm — the solver's 5 mm resting slop — and nothing moved in the last
second; a ball sliding down a 30° plank was never more than 5.1 mm into it. The
regression scene in the app: all fourteen rest positions identical to the bit
between builds 139 and 140, every body still over the last second, and Stop put
back every authored position. Collider outlines on the turned plank of
`rotation-pick`: 199 of 211 samples on its turned box's edges, 0 of 220 on the
unturned box's (M1 was the reverse). Cities loads on build 140; it does not use
`ScenePhysics`, and nothing it compiles against changed.

### M3 — turning things by hand

- A Rotation row in the inspector, three fields in Euler degrees converted to
  and from the stored quaternion (D1), with the same follow-the-world round trip
  Position and Scale have (`BendGUI::IsInputActive`).
- `GizmoMode::Rotate`: three rings in the axis colours, a drag around one turning
  the object about that world axis, Shift snapping to 15°; the E key and a
  Rotate button beside Move and Scale. The finished drag goes through
  `TakeCompletedDrag` into the same undo step and the same saved scene. The
  Scale gizmo's handles follow the object's own axes (D4).
- `ObjectTransform` carries the rotation since M0, and `WriteTransform` already
  writes it to the entity AND the authored spec
  (`SceneService::WriteAuthoredTransform`), so a hand turn is something the next
  AI turn builds on. What M3 adds is the editor comparing and committing it: the
  inspector's change test and `CloseEditSession`'s "nothing changed" test look
  at position and scale only today. ABI bumped if `IGame` or `GameHost`'s
  game-facing surface changes.

**Acceptance:** dragging the green ring turns a cube about Y and the inspector
reads the angle as it goes; with Shift held it lands on multiples of 15;
`scene.json` holds the new `rotation`; Cmd+Z puts it back; Stop after a turn
made during a run restores the rotation Play found; typing 30 into the Z field
turns it 30° about Z and `/objects` reads `{"z": 0.2588, "w": 0.9659}`.

**Landed as** `feat(engine): turn things by hand` (builds 141 and 142; no ABI
change — `IGame` and `ObjectTransform` are as M0 and M1 left them, and no game
calls `GameHost`). `GizmoMode` is Move, Rotate, Scale — W, E, R, and a Rotate
button between the other two. Rotate draws three rings about the WORLD axes
through `EditorOverlay::DrawRing` (64 segments, `RingPoint` shared with the
picking so what is aimed at is what is drawn), picks the nearest ring by its
nearest projected segment, and turns by the angle between where the pointer's
ray met the ring's plane at the grab and where it meets it now, applied on top
of the turn the drag started from (q = q_axis · q_start); a ring seen within
about 3° of edge-on holds still rather than guess. Shift snaps the turn the
drag MAKES to 15° steps, as Unity's and Blender's do, so from no turn it lands
on multiples of 15. The mode is captured at the grab (`gizmoDragMode`), so a key
pressed mid-drag changes the next drag; a finished drag counts as a step when
position, scale OR rotation changed. Scale handles pull along the object's own
axes (`GameHost::GizmoAxis`), heads turned with it; Move stays world. The
inspector gained a Rotation row in Euler degrees, `RotationMath::
EulerDegreesFromRotation` (Ry · Rx · Rz, pitch by atan2 of its sine and cosine
so it stays accurate at ±90°): while any of its three fields is typed into, the
row is held — none refilled from the quaternion, all three read as typed — so
the other two cannot flip to another Euler triple under the cursor; and fields
still showing what they were filled with are not an edit, so focusing one
without typing makes no step. `FormatNumber` shows "-0" as "0" (no turn's pitch
comes back as −0). SCENES.md names the three modes and the rotation fields.

**Verified** 2026-09-26 on builds 141 and 142, `rotation-test`, with `/objects`
as the frame barrier. A scratch test of the decomposition: 100 000 triples in
range read back to 0.001°, and 100 000 arbitrary ones (pitch past 90 too) read
back a triple that builds the same turn (worst 1 − |q·q'| 4.8e-7); pitch 90,
heading 30, roll 10 reads (90, 20, 0), the same turn. In the app: E lit Rotate
and drew the three rings; dragging the Y ring 37° along its circle (grab and
path computed from a model of the reset Scene camera) turned the straight cube
25.0° mid-drag — the inspector's Y field read 25 in the screenshot, the ring
drawn in the held colour — and 37.0° on release, position untouched, one
`Edited` step, `scene.json` holding (0, 0.31730, 0, 0.94832); Cmd+Z put it back
to no turn and took the rotation out of `scene.json`; with Shift held the same
drag read 0, 15, 30, 45 as it went and released at 45.0°; typing 30 into the Z
field gave (0, 0, 0.2588190, 0.9659258) in `/objects` and on disk; during a run,
a 40° Y-ring turn on top of that read (0.08852, 0.33037, 0.24321, 0.90767) —
q_y(40°) · q_z(30°) by hand — and Stop put back exactly the rotation Play found,
`scene.json` never touched; on the cube turned 45° about Y, a Scale drag of the
red handle from 0.8 to 1.3 of its length along the cube's OWN x took scaleX from
0.8 to 1.2 (factor 1.5) with position and rotation untouched, and a Move drag
along world x moved it by exactly 0.5 in x. On build 142 the Rotate button
worked by mouse, no turn reads "0 0 0", and a Position edit still made one step
and kept the turn. Found on the way, in the test harness rather than the app:
a key's release over `/input` is action 0 — 2 is a repeat — and a harness that
sent 2 left Cmd and Z held, so a later Shift made Cmd+Shift+Z and redid a step.
Cities loads; it does not call `GameHost`.

### M4 — the AI builds with it

Prompt work, measured: the Architect is shown how rotation composes and what it
is for, and asked for things that need it.

**Acceptance (through `/exec`):** "make a ramp and slide a box down it" returns a
tilted plank the box actually slides down, read from `/objects` over a run;
"add a spinning coin" returns a script that writes its `rotation` from `dt`
(through a `scene` helper or its own arithmetic) and `/objects` reads it turning;
and a scene asked for without any turned object carries no rotation at all.

**Landed as** `feat(ai): the Architect builds ramps that work` (builds 143 and
144; no ABI change — the prompt is the editor's). Measured first: on build 142,
with M0's description of the quaternion and M2's "a plank turned about Z is a
ramp", "make a ramp and slide a box down it" came back as a 30° plank turned the
right way about Z and a box pre-turned to lie flush on it — dropped at the LOW
end, which the reply called the high one; under Play it landed wedged between
the ramp's foot and the floor (y 0.683, its turned corner on the ground) and
never slid. The prompt stated which end a turn about +Z lifts, and the model
still reversed it. So the ROTATION rule gained a RAMPS line: a positive turn
about Z rises towards +X, where its high and low ends are (x ± scaleX cos A,
height y ± scaleX sin A), the friction threshold (about 27°; 30 to 40 slides),
where to drop a body (over the high end, a metre up) and where the low end
belongs (at the ground, so a body runs off rather than into the floor), a
worked 30° example with its numbers — run through the headless solver before it
went in: dropped unturned or flush, the box slides the whole plank onto the
floor — and that a bouncy body hops down even a gentle slope as it lands, so one
meant to stay should have restitution 0 (build 144, from the next measurement).
The coin and the plain scene needed nothing: M0's `scene.rotationAboutAxis` and
its worked spin already produced them.

**Verified** 2026-09-26 through `/exec`, each prompt in a New Project (all
replies kept, the scratch projects removed afterwards). Builds 143 and 144,
"make a ramp and slide a box down it", four times: 30°, rising towards +X, the
box over the high end — each time the worked example's own numbers, so two
variants were asked that it does not answer. "A ramp that goes down towards +X":
−30° (z −0.2588), the box over the −X end, sliding onto the floor at x 4.05.
"A gentle ramp that a box stays on, and a steep ramp next to it that a box
slides down": 15° and 35°, either side of the friction angle; on build 143 the
gentle box, at the default restitution, hopped 0.9 m down its ramp before
staying, and on 144 the reply gave both boxes restitution 0 — the gentle one
stayed within 3 cm of where it landed, the steep one slid to the floor. Every
slide read from `/objects` over 7 s of Play, the box ending on the floor past
the ramp's foot (x −4.06, y 0.55 = its turned corner's height). "Add a spinning
coin", as an edit, twice: `angle = angle + 180 * dt` and
`entity.transform.rotation = scene.rotationAboutAxis({x = 0, y = 1, z = 0}, angle)`;
`/objects` read it turning at 180°/s (half a turn at 0.99 s, 300° at 1.67 s),
about Y alone. "Stack three wooden crates and drop a heavy steel ball onto the
top" and "make a red cube next to a blue sphere" (twice): no `rotation` anywhere
in the model's raw block, which a full-scene reply is saved as verbatim.

## Verification

`/objects` (with rotation from M0 on) and the pixel-sampling script, as in the
last two plans. Author test scenes by writing `scene.json` while the EDITOR IS
NOT RUNNING, not merely while the project is closed (`rendering.md`
"Verification", found 2026-09-26): the editor keeps each project's scene as it
was at boot and writes that copy back on the way Home. `/exec`
for M4. After every ABI bump, `project-cities/` rebuilt and its suite run;
Cities stores no `TransformComponent` and should not change.

## Out of scope

Angular velocity, torque, tipping and rolling (D3 — the point at which a physics
library is reconsidered), Euler angles or axis-angle in the scene contract,
interpolated or keyframed rotation (an animation plan's), rotating the Game view
camera, and anything in Cities. Each is its own plan when a scene needs it.

Known limits of what landed, each fine for AI scenes today: a body keeps its
turn, so a box knocked at a corner slides rather than tips, and one balanced on
an edge stays balanced (D3); a resting contact sits 5 mm deep, as before; a box
landing on a slope with any bounciness hops down it along the slope's normal
(physically so, and now in the prompt); a non-uniform "sphere" still collides as
a ball of its largest half-extent and rests on the floor by its scaleY, turned or
not; the inspector shows one of the Euler triples that name a turn, and at a
pitch of ±90° folds the roll into the heading; a rotate ring seen within about 3°
of edge-on holds still rather than guess an angle; and Shift snaps the turn a
drag makes, not the object's absolute angle.

## Conventions

`rules.md`: Allman braces, no single-line control blocks, descriptive names —
`SceneParser.cpp` is the exemplar. One commit per milestone after its
verification passes. M0 changes the scene contract and M1 and M3 change `IGame`:
every sync point in the same commit, ABI bumped each time.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-26, after `physics.md` and `rendering.md`
> closed, and built the same day. D1–D4 decided by the user on 2026-09-26 (see
> each decision's "Decided" line): D2–D4 as recommended, D1 NOT — the contract
> carries a quaternion, and the milestones below were rewritten to it. Every
> milestone landed and verified, M0 to M4 in order (builds 137 to 144, ABI 23).
> What is left is under "Out of scope" and the known limits beside it.
> File:line references are snapshots of 2026-09-26 — grep the symbol.
