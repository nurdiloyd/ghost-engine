# Physics things can touch each other in

**Status:** done (2026-09-24).

> **Superseded 2026-10-10:** the floor is gone, by the user's decision. A body
> falls until it lands on an entity with a Collider; a scene that wants a floor
> makes a static box with its top at y = 0. What follows on the floor contact,
> FloorRestHeight and "the ground" describes what was built then.

## Problem

The AI scene's physics is one axis and one surface. `SceneService::StepPhysicsOnce`
integrates gravity into `velocityY`, moves `y`, and bounces the entity's BOTTOM
off `World::FloorY` with a restitution of 0.6 (`WorldConstants.h`). That is the
whole of it:

- Two falling cubes pass straight through each other. Nothing tests one entity
  against another.
- Nothing moves sideways. There is no `velocityX` or `velocityZ` — a ball cannot
  roll, a block cannot be pushed, a script that wants horizontal motion writes
  `transform.x` directly and physics never hears of it.
- `PhysicsComponent::colliderType` ("box", "sphere", "capsule") is parsed from
  every scene, stored on every entity, and read by nothing.
- A script cannot ask what it hit, or what is under it. The roadmap's own
  playable-game example — dodge the falling blocks (P3 in
  `roadmap-2026-07.md`) — cannot be built, because nothing ever tells a block it
  reached the player.
- Stop restores transforms by NAME (`SceneService::OnPlayStop`, `playSnapshot`).
  Velocities are not put back, and anything a run spawns or destroys would
  survive it — harmless today only because nothing spawns.
- There is no way to MEASURE any of this from outside. Every check so far has
  been a screenshot read by eye; a physics change needs numbers.

Two things make a small, honest solution possible now. Transforms carry no
rotation (`scene-authoring.md` D3), so every box is axis-aligned by construction
and AABB tests are exact rather than approximate. And `SceneService::AuthoredScene()`
exists (`scene-authoring.md` M5), which is exactly the "retained spec" P3's vetted
notes wanted Stop to re-apply.

## Goal

Entities collide with each other as well as with the floor: they stack, they
bounce off one another, a moving body pushes a lighter one, and what rests comes
to rest. Velocity is three-dimensional. A script is told when its entity touches
another, and can ask the world what lies along a ray. Stop puts the whole world
back — positions, velocities, and anything a run added or removed. And every one
of these is checked with numbers read from the running engine, not with a
picture.

The AI scene is the customer. Cities has its own simulation — traffic follows
paths, it does not fall — and is not asked to change; the one piece that could
serve it too (a ray query) is built so it may.

## Decisions to take first

**D1 — write it, or bring a library?** Jolt, Bullet or a similar engine, vendored;
or a small solver of our own. **Recommended: our own.** Transforms have no
rotation, so boxes are axis-aligned and the narrow phase is AABB–AABB,
sphere–sphere and sphere–AABB — each a few lines, each exact. Scenes are tens of
entities, not thousands. A vendored physics engine is a very large surface this
repository can never edit (CLAUDE.md "Conventions"), and one whose own notion of
a body, a shape and a step would have to be reconciled with the registry. The
day rotation lands, oriented boxes and angular velocity are where a library
starts to earn its keep — revisit then, not before.
*Decided 2026-09-24: our own solver, as recommended.*

**D2 — what does a contact do?** Positional push-out only, or velocity response
as well. **Recommended: both, the simple way.** Separate the pair along the axis
of least penetration, shared by inverse mass (a static body has none); then
reflect the relative velocity along that normal with restitution, and damp the
tangential part as friction. A few solver iterations per substep let stacks
settle. No angular response, because there is no rotation to respond with.
*Decided 2026-09-24: push-out and velocity response, as recommended.*

**D3 — how does the scene contract grow?** It must, and every sync point moves
in one commit (CLAUDE.md). **Recommended: the minimum that makes the above
expressible** — `velocityX`/`velocityZ` beside `velocityY`, an optional per-body
`restitution` that defaults to the world's, and one Lua callback,
`function onCollision(entity, otherName)`. `colliderType` stays the field it is
and finally means something; "capsule" is treated as a box until a capsule
test is worth writing, and the prompt stops offering it.
*Decided 2026-09-24: the minimum, as recommended — friction stays one world
constant, not a per-body field.*

**D4 — does Stop re-apply the authored scene?** Instead of restoring transforms by
name. **Recommended: yes.** `OnPlayStop` re-applies `AuthoredScene()` through the
one write path, `ApplyScene`. Velocities, spawned and destroyed entities all go
back with it, and `playSnapshot` goes away — which is what P3's vetted note asked
for, and simpler than what it replaces.
*Decided 2026-09-24: yes, but the scene re-applied is the one PLAY FOUND, not
`AuthoredScene()` as it stands at Stop.* Nothing gates the inspector or the
gizmo on the run, and `WriteAuthoredTransform` writes an edit into the authored
spec as well as the entity — so re-applying the live `AuthoredScene()` would
keep an edit made mid-run, against CLAUDE.md's "Stop puts the world back where
Play found it". `OnPlayStart` copies `AuthoredScene()`; `OnPlayStop` re-applies
that copy. This also closes a divergence the name-keyed restore has today: the
entity snaps back on Stop while the saved spec keeps the mid-run edit.

## Milestones

### M0 — make it measurable

A debug-only agent route, `GET /objects`, returning every object the running game
lists with its position and scale, as JSON. Built from the authoring surface that
already exists — `IGame::ListObjects` and `IGame::ReadTransform` — so it is
generic, and a native game that implements them answers too.

The handler runs on the server thread and the registry is MAIN THREAD ONLY
(CLAUDE.md "Threading contract"), so it must hand the question to the frame the
way `/screenshot` does (`AgentServer.cpp`, `screenshotRequested` /
`screenshotCV`): post a request, let `AgentServer::ProcessEvents` answer it on the
main thread, and wake the handler. Document the route in CLAUDE.md "Verify
without hands" in the same commit.

**Acceptance:** with the AI scene open, `curl --max-time 5 127.0.0.1:9090/objects`
returns every entity's name and position; press Play and the falling ones' `y`
changes between two calls; with Cities open it returns an empty list, not an
error.

**Landed as** `feat(engine): an agent can read where everything is` (build 117).
The body is `{"running":bool,"objects":[{"name","position":[x,y,z],"scale":[x,y,z]}]}`;
`running` is `GameHost::IsRunning`, so a check can tell a stopped read from a
running one. `ProcessEvents` answers it after draining the event queue and
outside its lock, from the world the previous frame's game phase left. Not an
ABI change: no game calls `AgentServer`. Found and fixed on the way: a
`/screenshot` waiting when the app quit would have hung `Shutdown`, because
`listen()` joins httplib's workers before it returns and the waiter was
released only after `serverThread` was joined. Both waiting routes now give up (503) once a `stopping` flag is set, and
`Shutdown` sets it and notifies before it stops the server.

**Verified** 2026-09-24 on build 116 (117 changed comments only), `physics-lab` (a static pedestal, a cube
at y 5, a sphere at y 3): on Home, `{"objects":[],"running":false}`; opened,
all three at their authored positions; Play, two reads 0.3 s apart gave the
cube y 4.850 → 3.734 and the sphere 2.850 → 1.734 with the pedestal fixed at
0.5 and `running` true; Stop gave back the authored positions; Cities gave
`{"objects":[],"running":false}`, HTTP 200 in 4 ms. Cmd-Q exits in about a
second.

### M1 — velocity in three dimensions, and a floor that stops things

- `PhysicsComponent`/`PhysicsSpec` gain `velocityX` and `velocityZ`;
  `SceneParser` reads, merges and serialises them; the Lua usertype
  (`SceneService::Bind`) exposes them; `kArchitectSystemPrompt` describes them.
  One commit across every sync point, and `GHOST_MODULE_ABI_VERSION` bumped,
  because `Components.h` and `SceneSpec.h` changed.
- `StepPhysicsOnce` integrates all three axes.
- A body resting on the floor loses horizontal speed to friction, so a pushed
  block stops instead of sliding out of the fixed camera forever — the failure
  P3's vetted notes warned about.

**Acceptance (via `/objects`):** a sphere given `velocityX = 3` on the floor
travels and comes to rest within a few seconds; one given the same in the air
lands on a parabola; `velocityY` behaviour is unchanged for every scene that
never mentions the new fields.

**Landed as** `feat(scene): bodies move in three dimensions and stop on the floor`
(build 119, ABI 14; 119 re-wrapped one comment). D3's per-body `restitution` landed here rather than in M2,
because the floor bounce is its first reader and the plan keeps the contract
changes to M1 and M4. Across every sync point: `PhysicsComponent`/`PhysicsSpec`
and `EntityEditSpec` (`velocityX`, `velocityZ`, `restitution`, the last
defaulting to `World::Restitution`), `SceneParser` read / edit-read / merge /
serialise, the Lua `Physics` usertype, `ApplyScene`, `OnPlayStop` (zeroes all
three), and `kArchitectSystemPrompt` (the component line, the schema example, a
PHYSICS rule, the script fields). The serialiser writes the three new fields
only when a scene set them — `velocityX`/`velocityZ` non-zero, `restitution`
off the world's — for the reason it omits an empty `texture`, so a scene that
never used them saves back exactly as before. Friction is Coulomb, one world
constant (`World::Friction` 0.5, D3): a floor contact takes at most that share
of the speed the floor took across it off the speed along it. Resting, that is
a steady `Friction * Gravity`; a hard landing takes more, so a ball thrown
sideways keeps little of its speed past its first bounce — it cannot roll,
because nothing rotates. The old 0.5 rest threshold became
`World::RestingSpeed`; the float operations on `y` are unchanged.

**Verified** 2026-09-24 on build 118 against a float32 re-statement of the step
(one rounding per operation) with `/objects` read every frame for 5 s after
Play, `physics-lab`: a static pedestal given `velocityX = 5` never moved; a
plain faller that names no new field matched the OLD algorithm's trajectory to
2.4e-7 in every sample; a sphere at rest on the floor with `velocityX = 3`
travelled 0.943 m and stopped at x −2.05650, the simulation's value, after
0.62 s simulated; one thrown from y 3 fitted the discrete parabola in x to
5.2e-7 over 34 samples before touchdown and stopped at the simulated
x −0.8500 on it; `restitution = 0` never rose after landing; a script setting
`entity.physics.velocityZ = 3` slid and stopped at the simulated z. Prompt
contract, through `/exec` in a scratch `physics-ai` project: "a small orange
crate … that slides toward +x at 3 metres per second, and a purple ball … that
does not bounce at all" came back with `velocityX: 3` (and a `restitution` of
0.3 the model chose itself) on the crate and `restitution: 0` on the ball; the
saved scene carried the new fields only on those two; under Play the crate
stopped at the simulated x and the ball did not bounce. Cities rebuilt against
ABI 14, 155 checks, 0 failed. Known gap, closed by M3: Stop zeroed velocities
rather than restoring the authored ones, so a second Play of the same scene no
longer slid a body whose scene gave it `velocityX` — the loss `velocityY`
always had. Confirmed then: the second run's slider stayed at x −3.

### M2 — bodies that collide

- Broad phase: every pair, which is right for tens of entities and cheap to
  replace with a uniform grid the day a scene has hundreds — say so in the code
  rather than build the grid now.
- Narrow phase from `colliderType`: AABB–AABB, sphere–sphere, sphere–AABB.
  Scale is a HALF-EXTENT, the reading the floor test already settled.
- Response per D2, with a small fixed number of iterations per substep, and a
  sleep threshold so a settled stack stops jittering.
- Static bodies never move and are never moved.

**Acceptance (via `/objects`):** a cube dropped onto another comes to rest on top
of it, its bottom at the lower one's top within a centimetre; a ball dropped onto
a static box bounces off it and not through it; a moving box meeting a resting
one of half its mass pushes it along; nothing sinks into anything after ten
seconds of rest.

**Landed as** `feat(scene): bodies collide with each other` (build 123; no ABI
change — `Components.h` and `SceneSpec.h` are untouched, and the solver's
per-body state is `BodyStateComponent`, internal to `ScenePhysics.h`). The
solver is `ScenePhysics::Step`, called per substep from `SceneService`:
integrate, then contacts (the floor under every moving body, and all pairs —
AABB–AABB, sphere–sphere, sphere–AABB from `colliderType`, anything else a
box; sphere radius is the largest half-extent), sorted ground-up; 8 velocity
iterations of accumulated normal impulses aiming at a bounce decided once from
the approach speed (M1's `RestingSpeed` threshold), with Coulomb friction
limited by `World::Friction` of the accumulated normal impulse; a static body
contributes no restitution, like the floor, and two moving bodies average
theirs; then 4 position passes (floor exact, pairs beyond a 5 mm slop at 0.8).
The floor is now one contact among the rest; M1's `ApplyFriction` and floor
code in `SceneService` are gone, and a lone body's trajectory is M1's to 6e-8.
Found in verification and fixed before landing: with a 10 kg ball on three 1 kg
crates (an `/exec` scene), sharing corrections by inverse mass squeezed the
crates 6 cm into each other, because the heavy body barely moves and the
Gauss-Seidel passes cannot carry a 10:1 ratio down a chain. Support contacts
(normal at least `World::SupportNormal` vertical) now use shock propagation:
the body on top takes all of a position correction, and one last velocity pass
ground-up removes what is still sinking into its support, while the iterations
before it still share momentum normally. Sleep: slower than 0.02 m/s for 0.5 s
and a body is pinned where it slept, still stepped and solved, and woken by a
push over 0.25 m/s or a drift over 1 cm — a script's write, a drag, or losing
its support, which lets gravity gather speed past the wake threshold within two
substeps. The prompt describes collisions and stops offering "capsule" (the
parser still accepts it, as a box).

**Verified** 2026-09-24 on build 123, `physics-lab` (21 bodies in lanes),
`/objects` read every frame for 13 s from the first running frame: a cube
dropped on a cube and on a static plinth rest with bottom 5.0 mm into the top
(within the centimetre); a ball dropped on a static box never went below 5 mm
into it, rebounded to y 2.37 and came to rest on it; a 2 kg box sliding into a
1 kg one pushed it 0.740 m (a 1D impulse estimate with e 0.6 and floor
friction says 0.72) and the heavy one stopped at x −1.843 (estimate −1.86);
two balls meeting head-on touched (closest centres 0.9949) and parted back the
way they came; a tower of three stood with 5.0 mm gaps; a 10 kg box on two 1 kg
boxes and a 10 kg ball on a 1 kg pad held at 5.0 mm; a rider asleep on a static
platform was held at exactly y 1.49500 until a script slid the platform away,
then fell to the floor; the deepest box-box overlap after the run was 5.01 mm;
all 21 bodies were bit-for-bit still over the last second; a lone faller
matched M1's trajectory to 6e-8; and Stop after the scattered run read back
exactly the authored scene (M3's open item). Through `/exec` in `physics-ai`:
"stack three wooden crates … and drop a heavy steel ball onto the top" came
back as box-collider crates at y 0.5/1.5/2.5 and a sphere-collider ball of
mass 10, no capsule; under Play the stack held at 5.0 mm with the ball on top
and everything still. Cities is untouched by M2 (no ABI change, no
`GameHost` change).

### M3 — Stop means the authored scene

`OnPlayStart` copies `AuthoredScene()` and `OnPlayStop` re-applies that copy
(D4); `playSnapshot` and the name-keyed restore go away. Mind the one constraint that comes with it: re-applying rebuilds
the registry, so nothing may hold an `entt::entity` or Lua userdata across a Stop
— which CLAUDE.md already forbids across `ApplyScene`, and the editor's
selection is already name-keyed.

**Acceptance:** Play a scene where bodies collide and scatter, Stop, and
`/objects` reads back exactly the authored positions; velocities are zero again
(a second Play starts the same way the first did); the inspector's selection
survives the Stop if the object still exists; an object moved with the
inspector DURING the run is back where Play found it after Stop, both in
`/objects` and in the `scene.json` written on the way Home.

**Landed as** `feat(scene): Stop puts back the scene Play found` (build 120; no
ABI change — no game calls `SceneService`, and `GameHost` changed behaviour, not
layout). Built out of order, before M2, at the user's choice: it is independent
of M2 and closes M1's gap. `OnPlayStart` copies `AuthoredScene()` into
`sceneAtPlayStart`; `OnPlayStop` moves it out and re-applies it through
`ApplyScene`; `playSnapshot` is gone. That alone would not keep D4's promise,
because an inspector or gizmo edit is persisted the moment it is committed
(`PersistAuthoredScene` → `ProjectService::UpdateActiveScene` saves to disk at
once), so three editor-side rules came with it:
`PersistAuthoredScene` does nothing while a run is on — an edit made during a
run is the world's only; `StopPlayMode` (which the Stop half of Play now also
goes through) drops an open inspector session and puts both undo stacks back as
`PlayClicked` saved them, so undoing a mid-run edit cannot author a place the run
had moved something to; and `PlayClicked` commits an inspector session still
open before the run starts, so an edit typed before Play is saved, not swallowed
by the run. Re-persisting at Stop instead was rejected: an AI reply that lands
mid-run is written to the project record and queued, and would have been
overwritten. `GoHome` now stops the run before it drops the history. The plan's
"selection survives" clashed with `GameHost::StopRun`, which cleared the
selection by design; the user chose to keep it when the restored world still
answers `ReadTransform` for that name, and `StopRun` also ends any gizmo drag
held or finished but not yet collected. CLAUDE.md's editor-edit decision and
SCENES.md's Play paragraph say all of this.

**Verified** 2026-09-24 on build 120 with `/objects`. `physics-lab` (M1's
scene), Ground Slider selected: Play 3 s, Stop, Play 3 s, Stop — both Stops read
back EXACTLY the authored positions; every body's final position in the second
run equalled the first run's to the bit (the slider and the scripted push move
again, so velocities and script state came back); no `Selection cleared` at
either Stop. `physics-ai`, Orange Crate selected: a mid-run inspector edit
(scale z 2; later position z 1) showed in `/objects` during the run and never
reached `scene.json`; after Stop the crate read back its authored transform;
Cmd+Z after Stop undid nothing (the history was empty at Play); Cmd+Shift+Z then
redid a pre-Play step the mid-run edit had cleared from the redo stack; a stopped
edit (x −2.5) was saved at once and Cmd+Z took it back, on disk too; on the way
Home `scene.json` was byte-identical to the file before the tests. Cities: Play,
Stop, Home — `/objects` empty, `project-cities` clean. Not yet covered: the
plan's "bodies collide and scatter" — there are no collisions until M2, whose
verification re-runs Stop against a scattered scene.

### M4 — scripts hear about contacts

- Contact pairs tracked across substeps, keyed by a monotonic runtime id handed
  out at spawn — entt ids are recycled and would alias (P3's vetted note).
- `function onCollision(entity, otherName)` dispatched on the substep a pair
  BEGINS touching, after the solver and outside every registry iteration: a
  callback that moves or deletes something must not do it mid-loop. Latch, then
  dispatch.
- The prompt learns the callback, with the rule that a script must not keep the
  entity it is handed beyond the call.

**Acceptance:** the dodge game — a static player cube and blocks dropped over it,
each block's script turning the player's colour red in `onCollision` — plays
through `/exec` authoring and `/input` driving, and the player turns red on the
first hit, once per hit, not once per frame of contact.

*Decided 2026-09-24, by the user:* no script can reach another entity, so it is
the PLAYER's own `onCollision` that turns it red, through one new field,
`entity.render.color`, on the script's own entity; D3's signature stands.

**Landed as** `feat(scene): scripts are told when they touch something` (build
125, ABI 15 — `ScriptComponent` gained the cached `collisionFunc`). Every body
gets `BodyStateComponent::bodyId` from a monotonic counter the first time the
solver sees it; `ScenePhysics::Step` reports the pairs that overlapped in the
substep (after moving, before being pushed apart), lower id first; `SceneService`
keeps the last substep's set of id pairs (emptied by `ApplyScene` and at Play,
so what already touches begins on the first substep), latches the pairs that
are new, replaces the set, and only then calls each side's `onCollision` with
a fresh entity table and the other's name — outside every registry iteration.
The floor is not an entity and raises nothing. Each call is logged
(`[SceneService] onCollision: A touched B`). A script may now define
`update`, `onCollision`, or both. Found in verification and fixed before
landing: the Architect wrote the dodge game's falling blocks as `isStatic`
script-driven bodies — as the prompt has always told it to for scripted motion
— and static pairs were never tested, so nothing ever hit the static player.
Static pairs are now tested for touches (the solver already does nothing for a
pair with no inverse mass, and the position pass still skips them), and the
prompt says two `isStatic` entities touch and then pass through each other.

**Verified** 2026-09-24 on build 125. `contact-lab`, each script counting its
calls into its own z (1 mm a call) so `/objects` reads the count: a
restitution-0 block landing on a static player — 1 call each side, the block's
gated on `otherName == "Player A"`; a default-restitution block bouncing on a
static player — 5 calls, equal to the 5 landings in its trajectory, then no
more while it rested for 3.7 s; a body resting on a static one from the start —
1 call each, on the first substep, never again. The players turned red; Stop put
back white and every authored position. The dodge game through `/exec` (New
Project, "three blocks that fall … when a block hits the player, the player
turns red"): the Architect gave the player `onCollision` → `render.color`, and
under Play, standing still, Block 1 hit it (red in the screenshot); the right
arrow through `/input` carried it from x 0 to 4, where Block 2 hit it; Block 3
missed — 2 dispatches for 2 overlap episodes in `/objects`, each lasting about
6 frames. Re-authored against the final prompt, a second dodge game played the
same way (hit, left arrow to x −3.2, hit, one dodged: 2 dispatches, 2
episodes). `physics-lab` (M2's 11 checks) unchanged. Cities rebuilt against ABI
15: 155 checks, 0 failed, and it opens, plays and stops in the editor.

### M5 — asking the world

`scene.raycast(origin, direction, maxDistance)` for scripts, returning the name
and distance of the first hit or nil; and the same query offered on the engine
side so the editor's picking can use it. `AiSceneGame::Pick` already carries a
slab test (`AiSceneGame.cpp`, `RayHitsBox`) — it moves into the physics code
and both callers share it, so there is one ray test in the engine, not two.

**Acceptance:** a script that raycasts down from its entity reads the name of the
box beneath it; clicking objects in the Scene view still selects exactly what it
did before the move.

**Landed as** `feat(scene): scripts can ask what a ray meets` (build 126; no ABI
change — `IGame`, `Components.h` and `SceneSpec.h` are untouched, and no game
calls `SceneService`). `ScenePhysics::RayHitsBox` is `AiSceneGame.cpp`'s slab
test, moved verbatim onto a plain origin and direction; `ScenePhysics::Raycast`
is Pick's loop — every drawn entity (name, transform, render) by the box its
scale spans, nearest first, ties to the first found — plus a `maxDistance` and
an entity to leave out. `AiSceneGame::Pick` is now one call to it. Scripts get
a global `scene` table with `raycast(origin, direction, maxDistance)` → name,
distance, or nil: origin and direction are `{x, y, z}` tables or a Transform
(so `entity.transform` is an origin), the direction is normalised, a missing
limit is none, and the entity whose `update` or `onCollision` is running is left
out (`SceneService::scriptEntity`, set around both calls), so a ray from inside
one's own box finds what is beyond it. A sphere is met through its bounding box,
as it has always been picked: one ray test, and picking exactly as it was. The
prompt gains a SCENE QUERY section.

**Verified** 2026-09-24 on build 126. `ray-lab`, six static probers each casting
once and writing the answer into themselves: straight down onto a box at 3.0
(with the direction given as y −5, so normalised); nothing below → nil; a limit
of 2 → nil and a limit of 5 → the box at 3.0; two stacked boxes → the upper at
4.0; a sphere → through its bounds at 3.0; sideways onto a wall's face at 2.5 —
6/6, every distance exact. Picking: 420 clicks over the objects of
`physics-ai` in the Scene view (20 px grid, selection cleared between hits),
recorded on build 125 before the move and on build 126 after, with the same
scene and the freshly reset camera: 61 selections over all 7 objects both times,
0 differences. Prompt contract through `/exec`: "a drone … raycasts straight
down … keeps its bottom 1.5 metres above the top of whatever that is" came back
as `scene.raycast(entity.transform, {x = 0, y = -1, z = 0}, 100)` with
`topBelow = y − dist`; under Play it held its bottom 1.5000 m above the steel
ball resting on the crate stack beneath it.

### M6 — seeing the colliders (optional)

Collider outlines in the Scene view through `EditorOverlay`, which already draws
boxes: a sphere collider as a box that bounds it is enough to show what the
solver thinks is there.

**Acceptance:** toggling the outlines shows every collider hugging its mesh,
and a sphere that sinks into a box is visibly a solver bug rather than a guess.

**Landed as** `feat(engine): the Scene view can show what the physics sees`
(build 127, ABI 16 — `IGame` gained a virtual). `IGame::ReadColliderBounds`
defaults to `ReadBounds`, so any game that answers one answers the other;
`AiSceneGame` answers from `ScenePhysics::ColliderBounds`, the same definition
the solver's bodies are built from (a sphere: the cube around a ball of its
largest half-extent), so a squashed "sphere" shows the ball the solver really
uses rather than its flat mesh. `GameHost` owns the switch
(`ShowsColliders`/`SetShowsColliders`, off by default) and, in the Scene view
only, draws every listed object's collider box in `Theme::ColliderOutline`
(#e070ff, unlike the selection's orange and every gizmo axis) under the
selection outline and the gizmo. The editor draws a Colliders button at the foot
of the inspector column, there whether or not anything is selected.

**Verified** 2026-09-24 on build 127, `physics-lab` (22 bodies, one a squashed
sphere of scale 0.8 × 0.3 × 0.8), counting #e070ff pixels in `/screenshot`: 0
with the switch off, 12,245 on, 0 off again; in the Game view with the switch on
and the run going, 0; back in the Scene view mid-run, 11,645, the boxes moving
with the bodies. By eye: every box's outline on its edges, every sphere in the
cube around it, and the squashed sphere in a cube 1.6 tall around a disc 0.6
tall. Cities rebuilt against ABI 16: 155 checks, 0 failed, and loaded at boot.

## Verification

The agent server, and from M0 on, numbers. Author a scene by writing
`scene.json` while the project is CLOSED (opening reads the file; going Home
writes the editor's copy back over it — and before build 135 that copy was the
one read at launch, so the editor had to be closed too), open it, press Play at `(win_w / 2, 26)`, and
read `/objects` twice with frames between. `/exec` for the prompt-contract
checks in M1 and M4. Cities' own suite after every ABI bump, and a look at it to
confirm nothing of its simulation moved.

## Out of scope

Rotation and angular velocity (they wait for `scene-authoring.md` D3), oriented
boxes, meshes as colliders, joints, continuous collision detection for fast
bodies, a real capsule test, and a spatial structure beyond all-pairs. Known
limits of M2's solver, each fine for AI scenes today: a resting contact sits
5 mm deep (the slop); a body slower than 2 cm/s for half a second is pinned, so
a script creeping a body along by velocity alone below that speed stalls; and
a non-uniform "sphere" collides as a ball of its largest half-extent but rests
on the floor by its scaleY; and `scene.raycast` meets a sphere through its
bounding box, so a ray that clips the box's corner reports a hit the ball
itself would not. Each is a
plan of its own when a scene needs it.

## Conventions

`rules.md`: Allman braces, no single-line control blocks, descriptive names —
`SceneParser.cpp` is the exemplar. One commit per milestone after its
verification passes. M1 and M4 change the scene contract: every sync point in
the same commit, ABI bumped.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-24, after `scene-authoring.md` and
> `asset-pipeline.md` closed, and built the same day. D1–D4 decided by the user
> (see each decision's "Decided" line; D4 was refined from the proposal). Every
> milestone landed and verified, in the order M0, M1, M3, M2, M4, M5, M6 (M3
> before M2 by the user's choice). What is left is in "Out of scope" and the
> known limits beside it. File:line references are snapshots of 2026-09-24 —
> grep the symbol.

### 2026-12-04

D1 (our own solver, not a library) is reopened by
[jolt-physics.md](jolt-physics.md). D1 said to look again the day rotation
landed; it landed as a pose on 2026-09-26 (`rotation.md`), and that plan
proposes Jolt Physics in this solver's place, with its own decisions still the
user's to take. Nothing built here changes until they are, and this plan stays
done.
