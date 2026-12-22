# Jolt Physics under the engine's bodies

**Status:** done (2026-12-05): M0 to M4 and the fix found on Sands afterwards are on master (`f32ffd41`, `49debbde`; build 1238, module ABI 192, behaviour ABI 12). The Architect's scenes are set aside by the user; the Log's last entries list what each milestone left open.

Its `jolt-physics-baseline.py`, which measured the solver before Jolt, was
taken out on 2026-12-22; it is in git at `cf44d9b`.

File and line references are snapshots of master at `3b1de0c2` (build 1238,
module ABI 183, behaviour ABI 8). Grep the symbol.

## Problem

The engine's rigid bodies are a solver of our own (`physics.md`, 2026-09-24),
chosen over a library because nothing could turn. Since 2026-09-26 things can
turn (`rotation.md`), but only as a pose: the solver finds a contact between
turned boxes and answers it with a push along one normal, with no contact point,
no inertia and no angular velocity. So today, in a project the Architect builds:

- nothing tips, rolls, topples or spins (`rotation.md` D3; the prompt says so
  twice, `AIService.cpp:161` and `:171`). A ball thrown sideways stops in under a
  second because it cannot roll (`WorldConstants.h:13-21`);
- a collider is the box its Transform's scale spans or the ball round it, and
  nothing else: no capsule (parsed, collided as a box, `Components.h:122`), no
  hull, no mesh, no ground that rises and falls;
- there are no joints, no continuous collision, no triggers, no forces, and a
  ray answers a name and a distance and no point or normal;
- every body is tested against every other, five times a substep. That is
  nothing at 50 bodies and the whole frame at 400 (measured below).

`physics.md` D1 wrote down when to look again: "The day rotation lands,
oriented boxes and angular velocity are where a library starts to earn its
keep — revisit then, not before." `rotation.md` D3 repeated it. This plan is
that look, and proposes Jolt Physics (github.com/jrouwe/JoltPhysics, MIT) in
the solver's place.

The plan was first written inside the brief's own frame: the old behaviour
rebuilt on Jolt first, the two solvers side by side behind a switch, Sands left
out. The user then set that frame aside ("ilk mesajımdaki tüm filtrelemelerimi
yoksay, sektör standardı bir entegrasyon nasıl olması gerekirse o şekilde
düşünelim") and approved what follows: Jolt comes in the way engines bring a
physics library in. One cutover and no second solver; a Collider and a
Rigidbody of the shape Unity, Unreal and Godot have taught everyone; bodies
that turn from the first day; and the engine offering a character and a
vehicle of its own. The analysis below stands as it was read and measured;
where the first frame shaped an answer, the answer is rewritten.

Sands' vehicles, sand, digging, walking and robots are its Core's today, in
integer millimetres at 30 Hz, and the Core may include no engine header
(`project-sands/CLAUDE.md:60-65`, `tests/run.sh:14-15`). This plan changes none
of that: it says what the engine will offer, and whether the game moves onto it
is the game's own plan's decision (D13).

## Analysis

Nine questions, each answered from the code and from what was measured on
2026-12-04 (Windows, Ryzen 7 9850X3D, 8 cores and 16 threads, RTX 5080, the
Debug editor of build 1238 in a worktree of its own).

### 1. What the physics does today

**The code.** `ScenePhysics.cpp` is 1,141 lines, of which the solver is lines
13 to 872 and the rest rays and boxes for the editor. `WorldConstants.h:9-53`
holds its 16 constants.

| Part | Where | What |
|---|---|---|
| Bodies | `GatherBodies`, `ScenePhysics.cpp:356-424` | Made afresh every substep from the registry: every entity with a Collider or a Rigidbody, in the Transform pool's order. Nothing is kept but `BodyStateComponent` (`ScenePhysics.h:16-31`): a monotonic `bodyId`, the sleep clock and the sleep position. |
| Shapes | `ShapeOf` `:68-78`, `SphereRadius` `:82-85` | Two: the box the scale spans (a HALF-EXTENT, `Components.h:28-40`), turned as the entity is, and a ball of the LARGEST half-extent. `"capsule"` is a box. |
| Narrow phase | `:95-348` | Unturned box pair by least overlap, ties to Y (`:95-118`); turned boxes by 15 separating axes with an edge axis taken only at 5 % less overlap (`:147-212`); ball and ball (`:225-238`); ball and box by nearest point (`:244-326`). The answer is a normal and a depth. There is NO contact point. |
| Broad phase | `FindContacts` `:501-546` | None: every pair, static against static included (`:503-508`), then sorted by the lower body's height. |
| Integration | `Integrate` `:426-438` | Semi-implicit Euler: `velocity.y -= 9.8 * step`, then `position += velocity * step`. No damping, no speed limit, no angular term. |
| Velocity solve | `:554-587`, `Step` `:860-866` | 8 passes of accumulated normal impulses toward a bounce speed fixed once from the approach speed (`:536-545`, zero under 0.5 m/s), with Coulomb friction, one coefficient 0.5 for every contact. |
| Support | `:459-492`, `:594-624` | A contact whose normal is at least 0.7 vertical is solved bottom up with the lower body standing firm (shock propagation), found when a 10 kg ball squeezed three 1 kg crates 6 cm (`physics.md` M2). |
| Position solve | `CorrectPositions` `:638-701` | 4 passes, every pair tested again in each, 80 % of what is past a 5 mm slop pushed out. |
| Sleep | `UpdateSleep` `:709-757` | Slower than 0.02 m/s for 0.5 s pins the position; a push over 0.25 m/s or a drift over 1 cm wakes it. A sleeper is still stepped and solved. |
| Write back | `WriteBack` `:759-777` | Position and velocity of every non-static body, into `TransformComponent` and `RigidbodyComponent`. Rotation is never written. |
| Step | `SceneService::StepPhysics`, `SceneService.cpp:2098-2132` | A fixed 1/60 s accumulator, at most 5 substeps a frame, the backlog dropped at the cap. Each substep: `Input::BeginBehaviourStep`, `RunBehaviours`, `ScenePhysics::Step`, `FollowMovedBodies`, `DispatchCollisionBegins` (`:2113-2121`). |
| Touches | `Step` `:842-859`, `DispatchCollisionBegins` `SceneService.cpp:2562-2585` | Every pair that overlapped after moving, keyed by `bodyId`; the pairs not in the last substep's set are begins, latched, then each side's `OnCollision` is called. |
| Rays | `RayHitsBox` `:874-944`, `Raycast` `:1040-1141` | One slab test. A behaviour's ray meets only Colliders, each as its scale's box, a ball as the box round it (`SceneService.cpp:3052-3075`, `PointerOverForBehaviour` `:2998-3039`). The editor's pick meets every object, by mesh boxes, game-made triangles, heightfields, particles and poses (`SceneGame.cpp:565-586`). |

**What a substep costs, counted.** With N colliders, `FindContacts` runs
N(N-1)/2 overlap tests and `CorrectPositions` runs them again in each of its 4
passes (less the static pairs), so about 5 x N(N-1)/2 a substep, plus three
vectors allocated a substep (`:829-830`, `:839`, `:640`). At 400 bodies that is
399,000 tests a substep, 23.9 million a second.

**The scene contract.** `ColliderComponent` is a shape string and a restitution
(`Components.h:121-125`); `RigidbodyComponent` is mass, three velocities and
`isKinematic` (`:130-137`). The specs mirror them (`SceneSpec.h:115-130`), and
the serialiser always writes `shape` and `mass` and leaves out a restitution of
0.6, a velocity of 0 and a false `isKinematic` (`SceneParser.cpp:1761-1798`).
The parser validates nothing (any shape string, any mass); the inspector takes
only box or sphere, restitution 0 to 1, mass above 0 (`SceneGame.cpp:1453`,
`:1812-1853`). The collider has no size, centre, friction or layer of its own:
it IS the Transform's box.

**The behaviour API** (`GhostBehaviour.h`, behaviours are C++ since 2026-09-27;
the Lua `scene.raycast` and `onCollision` of `physics.md` are gone):
`ghost::Rigidbody` is three velocities, mass, `isKinematic` (`:95-102`);
`ghost::Collider` is restitution (`:105-109`, its default a literal 0.6);
`Update` runs before the step so a velocity set is integrated in it
(`:244-249`); `OnCollision(entity, otherName)` once per begin (`:251-255`);
`Scene::Raycast` and `Scene::PointerOver` through the host table (`:322`,
`:492-529`). On the way out velocities must be finite, mass finite and above 0,
`isKinematic` is taken as it is, restitution only finite, not clamped
(`SceneService.cpp:2855-2873`).

**Who else writes what the solver reads.** A Transform is written by a
behaviour's copy-out (`SceneService.cpp:2827-2851`), by a handle
(`WriteTransform`, `:1177-1187`), by the gizmo and the inspector
(`WriteAuthoredTransform`, `:740-759`), by a parent placing its children
(`PlaceChildren`, `:994-1036`), and by any game directly, since
`GetRegistry()` is public (`SceneService.h:448`). None of them tells the solver:
it reads everything again next substep. Components are added, replaced and
removed during a run by the inspector (`WriteAuthoredComponents`,
`:1948-1964`). A child may have a Rigidbody: it is simulated in the world and
its own Transform worked back (`FollowMovedBodies`, `:2134-2154`,
`scene-objects.md` D6).

**Save and Stop.** Nothing of the solver is saved: the file is the authored
scene. `OnPlayStart` copies it and clears the touching pairs
(`SceneService.cpp:2081-2086`); `OnPlayStop` re-applies the copy through
`ApplyScene` (`:2088-2096`), which clears the registry, so every body, id,
velocity and sleep state goes with it (`:2529-2560`). `physics.md` M3 verified
that a second Play equals the first to the bit.

**Who depends on it.**

| Project | Objects | Collider | Rigidbody | Uses |
|---|---|---|---|---|
| Sands (`project-sands/scene.json`) | 143 | 26, all box | 0 | Reads the 26 from the AUTHORED scene once, as 2D rectangles for its Core (`SandsGame.cpp:641-669`): a tag for "a building stands here". No behaviour, no ray, no touch. |
| Cities | 5 | 1 (Ground) | 0 | Nothing: its ground pointer is analytic (`src/Input/GroundPointer.h:12-14`). |
| `New Project_2026-10-11` (main workspace) | 3 | 2 | 1 | One box that falls and one `OnCollision` that logs. |
| `New Project_2026-11-27` | 1 | 0 | 0 | Nothing. |

Both games call `SceneGame::Update`, so the solver steps for them anyway:
for Sands that is 325 box tests a substep over walls that never move. In every
scene on this machine there is ONE Rigidbody. The lab scenes the two plans
verified on (`physics-lab`, `contact-lab`, `ray-lab`, `rotation-physics`,
`rotation-regress`) are not on this machine or in any repository; they are
known only from the plans' text. The real customer is what the Architect
builds next, and its prompt, which states the solver's behaviour in numbers
(`AIService.cpp:58-59`, `:67`, `:161`, `:165`, `:166`, `:171`, `:176-184`:
friction 0.5, slides above about 27 degrees, restitution 0.6, gravity 9.8,
"nothing tips over or spins by itself").

**What was measured.** No counter times the step: `get_state` has
`game.render` and nothing for the update (`GameHostCommands.cpp:979-1180`), and
`measure_render` is the picture's. So the baseline is in whole frames
(`jolt-physics-baseline.py`: half-metre boxes in 5 by 5 columns on a ground,
restitution 0, a held run stepped 60 substeps four times, then let go for 2 s).
The editor's window keeps a 120 Hz vsync, so a frame is a multiple of 8.33 ms.

| Bodies | Stopped frame | Held, a stepped frame | Running, median / p95 |
|---|---|---|---|
| 0 | 8.39 ms | 8.49 to 8.78 ms | 8.36 / 10.87 ms |
| 50 | 8.30 | 8.33 to 8.72 | 8.31 / 10.84 |
| 100 | 8.40 | 8.34 to 8.70 | 8.41 / 10.83 |
| 200 | 8.45 | 15.18 to 16.21 | 15.91 / 17.33 |
| 400 | 8.51 | 25.06 to 26.97 | 64.85 / 107.81 |

At 100 bodies a substep hides inside the frame. At 200 it no longer fits in
what a frame has left beside its drawing, and the frame takes two intervals. At
400 a substep is two to three intervals, about 15 to 24 ms, and a run that is
not held falls into the accumulator's cap: up to five substeps a frame, 9 to 15
frames a second, and slower than the clock. This is a Debug build (`/Od`,
`/RTC1`); a Release player's step is several times cheaper and climbs by the
same square. The towers stood: at 400 the lowest box rested at y 0.24500, 5 mm
into the ground (the slop), and the highest at 7.668, sixteen boxes each 5 mm
into the one below.

### 2. Does D1's reasoning still hold?

D1 gave three reasons (`physics.md:56-65`).

- *"Transforms have no rotation."* No longer true: rotation is in the contract
  as a quaternion and the solver collides turned boxes. What is missing is
  exactly what D1 named as the library's ground: angular velocity, inertia,
  contact points and a solver that stacks bodies that turn. Today's contact
  has a normal and no point (`ScenePhysics.cpp:54-66`), so none of it can be
  added to this solver without writing manifolds first.
- *"Scenes are tens of entities, not thousands."* Still true of every scene
  that exists (one Rigidbody). Not a ceiling anyone chose: 200 bodies cost a
  Debug editor its frame and 400 its run.
- *"A vendored physics engine is a very large surface this repository can
  never edit, and one whose own notion of a body, a shape and a step would
  have to be reconciled with the registry."* Still true, and the real cost. It
  is what D2, D4 and D7 below are about.

**What Jolt gives** (v5.7.0, read from its repository on 2026-12-04):

| | Today | Jolt |
|---|---|---|
| Angular dynamics | none | inertia, torque, a sequential-impulse solver with warm starting, bodies that tip, roll and stack |
| Shapes | box, ball | sphere, box, capsule, tapered capsule, cylinder, tapered cylinder, convex hull, triangle, plane, mesh, height field, static and mutable compounds, scaled, rotated-translated and offset-centre-of-mass decorators |
| Joints | none | fixed, point, hinge, slider, distance, cone, swing-twist, six-DOF, path, gear, rack-and-pinion, pulley; motors and springs |
| Fast bodies | tunnel | `EMotionQuality::LinearCast` (with "time stealing", and not for sensors) |
| Broad phase | every pair | a quad tree a layer; static and sleeping bodies cost almost nothing |
| Sleep | per body, pinned | per island |
| Queries | one ray, name and distance | ray, shape cast, overlap, collide-point, with point, normal and sub-shape |
| Triggers | none | sensors |
| Controllers | none | `Character`, `CharacterVirtual`, `VehicleConstraint` with wheeled, tracked and motorcycle controllers |
| Cores | one | a job system; the step spreads over a thread pool |
| Determinism | to the bit on one build | to the bit on one binary, always on since 5.7.0; across platforms with a build flag at about 8 % |

**What it costs.**

- Build time: not known until it is built here. Today the Debug tree is 157
  build steps (90 runtime sources, 31 editor, the fetched libraries) and a
  worktree's first build took about three minutes. Jolt is some hundreds of
  sources more, compiled once per tree: twice on Windows (the Debug tree and
  the Release sub-build for exports, `ghost-engine-source/CMakeLists.txt:666-683`).
  M0 measures it.
- Binary size: the runtime DLL is 22.7 MB Debug, 11.5 MB shipping and 13.3 MB
  development today. M0 measures what Jolt adds to each.
- Code we cannot edit: all of it. A bug in it is worked round in our wrapper or
  waited for upstream. Its API moves: its notes from 5.4 to 5.7 list 16
  changes, three of them to a collision estimate our wrapper would not call,
  one to custom job systems, one removing an option (`JPH_USE_STD_VECTOR`).
- A second model of the world to keep in step with the registry (question 6),
  and behaviour that is no longer ours to state to the last rounding: the
  prompt's numbers become tolerances.
- A CPU floor, if its defaults are kept (question 3).

**Recommendation: yes.** The alternative is to write contact manifolds, inertia,
a warm-started solver, islands, a broad phase, CCD and joints ourselves; that is
the multi-month part of a physics engine and the part most often wrong. But the
honest size of the win today is what the Architect can build, not what any
existing game needs: no game on this machine uses a single moving body.

### 3. How it comes in

**FetchContent, a pinned tag, not vendored.** The four large libraries are
fetched the same way (`CMakeLists.txt:52-88`: EnTT, json, GLM, GLFW by
`GIT_TAG` and `GIT_SHALLOW`); what is vendored under `src/Plugins` is single
files (glad, httplib, cgltf, stb), and a hook forbids editing them. Jolt is a
library with its own CMake, so:

```cmake
FetchContent_Declare(
    jolt
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        v5.7.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  Build
)
```

named `jolt` and not `JoltPhysics`, because the name is in every object's path
and MSVC stops at 260 characters (question 9, risk 3). The Windows sub-build is handed
each fetched source so that it downloads nothing; Jolt's goes on that list
(`ghost-engine-source/CMakeLists.txt:674-679`). Jolt asks for CMake 3.20; the
root file asks for 3.17 (`CMakeLists.txt:3`) and is raised.

**Linked into the runtime, privately.** `Jolt` is a static library linked
`PRIVATE` in `ghost_configure_runtime` (`ghost-engine-source/CMakeLists.txt:142-203`),
so both runtimes carry it and nothing else can include it. The runtime is the
one image that owns static state (`:1-9`), which is what Jolt's allocator,
factory and type registry need.

**Options**, set before `FetchContent_MakeAvailable`. Jolt's CMake applies most
of these unguarded when it is a subdirectory, and its compile definitions are
`PUBLIC`: whatever includes its headers must be compiled with the same ones, or
`RegisterTypes` aborts.

| Option | Jolt's default | Here | Why |
|---|---|---|---|
| `USE_STATIC_MSVC_RUNTIME_LIBRARY` | ON on MSVC | OFF | Every image shares the dynamic C runtime (`CMakeLists.txt:27-31`); Jolt would set `/MT`. |
| `DOUBLE_PRECISION` | OFF | OFF | Transforms are floats (`Components.h:31-40`). |
| `CROSS_PLATFORM_DETERMINISTIC` | OFF | OFF (D3) | Nothing leans on bodies matching across machines: Sands' co-op is its Core's integers, and "does not lean on" even that (`coop.md:238-241`). One binary is deterministic without it. On, it costs about 8 % and gives `/fp:precise`. |
| `CPP_EXCEPTIONS_ENABLED`, `CPP_RTTI_ENABLED` | OFF, OFF | ON, ON | The engine's `/EHsc` reaches fetched targets already (`CMakeLists.txt:37-42`), and our classes derive from Jolt's (a contact listener, the layer filters) in sources compiled with RTTI. |
| `INTERPROCEDURAL_OPTIMIZATION` | ON | OFF | Nothing else here is link-time optimised; a consumer would have to be. |
| `ENABLE_ALL_WARNINGS` | ON (`/Wall /WX`) | OFF | A newer compiler must not stop our build on a warning in code we cannot edit. |
| `FLOATING_POINT_EXCEPTIONS_ENABLED` | ON | OFF | It traps in Debug and Release on MSVC; a game's own float in the same process is not Jolt's to trap. |
| `DEBUG_RENDERER_IN_DEBUG_AND_RELEASE` | ON | ON in the Debug tree, OFF in a Release tree | The editor draws what Jolt sees (its shapes, contacts, sleepers) from M0; an export carries none of it. |
| `PROFILER_IN_DEBUG_AND_RELEASE` | ON | OFF | The step is timed by our own counters. |
| `USE_ASSERTS` | OFF | ON in the Debug tree | Jolt's asserts name a wrong call (a body touched during the step) at once. |
| `OBJECT_LAYER_BITS` | 16 | 16 | Two object layers at first (still, moving); 16 bits leave room for a game's layers. |
| `USE_AVX2`, `USE_AVX`, `USE_FMADD`, `USE_F16C`, `USE_LZCNT`, `USE_TZCNT`, `USE_SSE4_1`, `USE_SSE4_2` | all ON | all ON (D3) | Jolt's own default, and how most engines ship it: every export then needs a CPU with AVX2 and FMA (Intel from 2013, AMD from 2015), where today the engine sets no `/arch` and runs on any x64 CPU. A player says so at its start and does not die on an illegal instruction. All OFF keeps today's floor. Apple's arm64 uses NEON either way. |
| `GENERATE_DEBUG_SYMBOLS` | ON (`/Zi`) | OFF, `/Z7` added in Release | As the engine's own Release objects are (`:77-88`), so a crash's minidump names Jolt's functions and no `mspdbsrv` is shared. |

**Optimised in the Debug tree.** The editor a developer runs is a Debug build,
and Jolt at `/Od` with `/RTC1` is several times slower than itself. The engine
already optimises its hot files in Debug (`ghost-engine-source/CMakeLists.txt:110-137`).
Jolt is its own target, so its Debug flags lose `/Od` and `/RTC1` and gain
`/O2`, keeping `/MDd`; `-O2` on a Mac. M0 measures both and keeps the faster
unless a debugger session needs the other.

**To check in M0, not known from reading:** whether Jolt's x86 flags and
`JPH_USE_*` definitions are emitted under Ninja at all (they are written behind
`CMAKE_VS_PLATFORM_NAME`, which only the Visual Studio generators set); and
the note in 5.7.0 that MSVC Build Tools
14.52 with `/fp:fast` needed a fix (this machine has 14.44).

**THIRD_PARTY_NOTICES.txt.** Entry 16, in the commit that adds the fetch (it is
copied into both bundles and every export, `ghost-engine-source/CMakeLists.txt:515`):
`Jolt Physics 5.7.0 - MIT License`, github.com/jrouwe/JoltPhysics, "Copyright
2021 Jorrit Rouwe", the MIT text, and its line in the list at
`THIRD_PARTY_NOTICES.txt:8-22`.

### 4. Where the line is

**A module never sees Jolt.** A game compiles against the headers under
`src/Runtime` (`ghost-engine-api`, `ghost-engine-source/CMakeLists.txt:257-264`,
copied into the bundle's SDK, `:530-539`) with flags `ProjectBuilder` picks.
Jolt's definitions are `PUBLIC` and must match to the last one, its statics must
be one per process, and its API moves with its versions. If a module included
it, every Jolt upgrade would be a break in every game, and a wrong flag a crash
in `RegisterTypes`. So:

- No header under `src/Runtime` includes `<Jolt/...>`. Jolt is named only in
  `.cpp` files of the runtime (`PhysicsWorld.cpp` and what it needs beside it).
  Its include directory is the runtime target's `PRIVATE`, so a header that
  leaked would stop a module's build: `new_project` builds the template against
  the SDK in half a second, and that build is the check, run in every
  milestone.
- `Contexts/Game/PhysicsWorld.h` is the engine's own surface: glm and entt
  types, a class with a pointer to what is behind it. `SceneService` holds one
  by `std::unique_ptr`, as `SceneGame` holds its `SceneService`
  (`SceneGame.h:169`).
- A game reaches physics as it does now: components in the registry, and
  functions on `SceneService`. A behaviour reaches it through `ghost::Entity`'s
  copies and the `HostApi` table. Each new ability is one more component field,
  function or table entry, and each is a milestone below.
- The editor's pick (`RayTargets::EveryObject`), `ParticleBounds` and
  `PoseBoxOf` are not physics: they answer for every object, drawn or not, and
  stay our code, in a file named for what they do (`ScenePicking`), unchanged
  to the bit. `ColliderBounds` goes: a collider is drawn as the shape Jolt
  holds (question 6).

**When the numbers go up.** `GHOST_MODULE_ABI_VERSION` (`GameModule.h:28`, 183)
whenever `Components.h`, `SceneSpec.h`, `SceneService.h`, `ScenePhysics.h` (a
module includes it through `SceneService.h:6`) or `IGame` changes shape: a
member added to `SceneService` counts, because its inline accessors
(`SceneService.h:139`, `:339`, `:377`, `:448`) bake its layout into a module.
`GHOST_BEHAVIOUR_ABI_VERSION` (`GhostBehaviour.h:28`, 8) whenever
`ghost::Rigidbody`, `ghost::Collider`, `ghost::Entity` or `HostApi` does. Adding
the library alone changes neither. Each milestone below says which.

### 5. Threads

**The step runs where it runs now.** `PhysicsSystem::Update` is called on the
main thread from `SceneService::StepPhysics`, in the game phase, after
`BendGUI::EndFrame` and before the swap (`architecture.md`, "Frame order"). The
registry stays main thread only. Nothing of Jolt is touched from any other
thread of ours: the reply worker, the agent server, the asset pools.

**Jolt's thread pool, from the first day.** Jolt's step takes a `JobSystem`,
and the one it is written and tested with is `JobSystemThreadPool`: N threads
that sleep between steps, the main thread blocked in `Update` and working
beside them. That is how the library is shipped everywhere, and a step that is
deterministic on one thread is deterministic on eight (since 5.7.0 always). So
there is no single-threaded stage to grow out of. What it asks of the engine,
and what goes into CLAUDE.md's threading contract with it:

- the contact listener is called "from multiple threads at the same time when
  all bodies are locked", may only read, and deadlocks if it takes a body lock.
  Ours only appends to a buffer under a mutex, read after `Update` returns;
  every behaviour callback is dispatched on the main thread, after the step,
  outside every registry loop, where `OnCollision` is dispatched now;
- Jolt's `Trace` and assert hooks may fire on a worker. They queue a line and
  the main thread logs it, as every worker here does ("The worker never logs");
- the threads are Jolt's own, joined in the pool's destructor, never detached.
  The pool, Jolt's allocator, its factory and its registered types are one a
  process (`PhysicsRuntime`), made on the main thread before the first world
  and torn down after the last, and they outlive every world;
- the pool's size follows `WorkerPool::WorkerCount` (`WorkerPool.h:129-137`:
  the cores less two, at most eight), since the asset pools are idle while a
  game plays. Every tab is a whole editor, so a pool a tab; its threads sleep
  unless that tab's game plays.

The engine's `WorkerPool` is a queue of jobs to results for the main thread to
take; Jolt's jobs have dependencies and barriers. Writing a `JobSystem` over it
buys nothing.

**A fixed step, and a picture between steps.** One substep stays
`World::FixedTimestep`, 1/60 s (`WorldConstants.h:52`), one `Update` with one
collision step, the rate Jolt's own notes call stable. The accumulator and its
cap of 5 stay (`SceneService.cpp:2098-2132`). A behaviour's `deltaTime`,
`step_frames` (`GameHost.cpp:390`), `capture_frames` (`FrameCapture.cpp:75`)
and the path tracer's held frames (`PathTracer.cpp:123-128`) count on a substep
being exactly that.

What is new is the standard second half of a fixed step: the frame is drawn
BETWEEN the last two steps, by how much of a step the accumulator still holds.
Today a body is drawn where its last substep left it, so on this machine's
120 Hz display a body moves every other frame. Each moving body keeps its last
two poses; after a frame's substeps the pose between them is what its Transform
holds for the draw, and the step's own pose is put back before anything of the
next frame reads it (a behaviour, a ray, a game). A frame that was handed
exactly one step (a held run stepped, a capture) shows the step itself, so
`step_frames` and `/objects` read the same numbers every time, as now. A
Rigidbody may turn it off (`interpolate`).

### 6. The registry and the bodies

Today there is no mapping: bodies are read out of the registry every substep
and written back. Jolt's bodies live from one step to the next, so there is a
map, and it follows the rule every engine with a scene and a physics library
has settled on: **the motion type says who owns the pose.**

| An object with | Is | Its pose is |
|---|---|---|
| Colliders and no Rigidbody | static | The scene's. A Transform written during a run re-places the body, with no sweep and no touch between two statics, and a Debug build says once which object it was: something moved by hand wants a kinematic Rigidbody. |
| a Rigidbody, `isKinematic` | kinematic | The game's. A Transform written, or `MovePosition` and `MoveRotation`, is where it arrives over the next step, so what it meets is pushed and what stands on it is carried. It is told of what it touches, static and kinematic bodies included. |
| a Rigidbody | dynamic | The solver's, position and rotation. A Transform written from outside is a teleport; a velocity written is set; the usual way to move it is a force or an impulse. |

**How a change reaches a body.** Every writer of question 1 writes a component
and tells nobody, and a game may write the registry directly. So the
components stay what is authored and read, and are reconciled:

- `SyncIn`, before a step and whenever a query follows a write. For every
  entity with a Collider or a Rigidbody, against what `PhysicsWorld` remembers
  of it: a body is made for one that has none; a pose, velocity, shape,
  material, layer, mass or motion type that is not what was last seen or
  written is applied as the table says; a remembered entity that is gone has
  its body removed. One walk and a few compares a body. It is Unity's
  `SyncTransforms`, and linear where everything after `GatherBodies` is the
  square today.
- `SyncOut`, after it. For every body that moved: position, rotation, velocity
  and angular velocity into the entity's components, and remembered.
  `FollowMovedBodies` then works a child body's own Transform back, as now.

Nothing else calls Jolt's `BodyInterface`. The gizmo, the inspector, a handle,
a behaviour's copy-out and a game's own registry code keep working unchanged.

**Bodies exist from the load, not from Play.** `SyncIn` runs when a scene is
applied and after an edit, so a stopped world has its bodies: the editor draws
a collider as the shape Jolt holds (not a box of our own beside it,
`GameHost.cpp:733`), and a question asked of a stopped world has an answer.
Only the step waits for Play. Each body carries our own monotonic id as its
user data, since entt ids are recycled (`ScenePhysics.h:18-22`) and so are
Jolt's body indices.

**Stop.** `ApplyScene` clears the registry (`SceneService.cpp:2540`); in the
same place the Jolt world is destroyed and a new one made and filled. No body,
contact cache, sleep state or id survives, as none does today, and a fresh
world filled in the scene's order and stepped by the same calls is the same
run: two Plays equal to the bit (`physics.md` M3's check, kept).

**The contract, in the shape everyone knows.** Scene version 3; each field is
in `Components.h`, `SceneSpec.h`, the parser, the inspector, the commands, the
prompt and `SCENE-OBJECTS.md` in one commit.

- *Collider*: `shape` (`"box"`, `"sphere"`, `"capsule"`; M2 adds
  `"cylinder"`, `"convexHull"`, `"mesh"`, `"heightfield"`), its own `size` and
  `center` in the object's space, `friction`, `restitution`, `layer`, and from
  M3 `isTrigger`. The unit shape spans -1 to 1 as the library's cube and
  sphere do, times `size`, times the Transform's scale, so a Collider that
  names no size is exactly the box or ball it is today. A sphere under an
  uneven scale stays the ball of the largest, which is all Jolt scales a
  sphere by.
- *Rigidbody*: `mass`, `velocity` and `angularVelocity`, `isKinematic`,
  `useGravity`, `linearDamping`, `angularDamping`, `freezePosition` and
  `freezeRotation` by axis, `interpolate`, and from M3 `collisionDetection`.
- *The scene's `"physics"`*: `gravity`, the named `layers` and which meets
  which.
- *Defaults, the industry's where today's are not*: restitution 0 (today 0.6),
  friction 0.5 (today's one constant), linear damping 0, angular damping 0.05,
  gravity 9.81 down (today 9.8). A version 2 scene is migrated as it is read:
  a Collider that wrote no restitution gets 0.6 written, since the serialiser
  left out exactly that value (`SceneParser.cpp:1767-1771`), and its
  `"physics"` gets gravity 9.8, so an old scene bounces and falls as it was
  authored to. Nothing else in a version 2 scene changes meaning but that its
  bodies now turn.

One component of a kind stays the rule (CLAUDE.md, "A scene object is a
name..."). A body of several shapes is, as in Unity, a Rigidbody whose child
objects have Colliders and no Rigidbody of their own: from M2 they are one
compound body. Until then a child's Collider is its own static, as today
(`scene-objects.md` D6).

**What a behaviour and a game call.** `GhostBehaviour.h` keeps its copies and
gains the calls every physics API has, on `ghost::Rigidbody` (collected in the
copy and applied on the way out, so a behaviour still reaches only its own
entity): `AddForce`, `AddImpulse`, `AddTorque`, `MovePosition`,
`MoveRotation`. Its events are `OnCollisionEnter(entity, collision)`,
`OnCollisionStay` and `OnCollisionExit`, the collision naming the other
entity, a point, a normal and the speed they met at, and from M3
`OnTriggerEnter` and `OnTriggerExit`; `OnCollision(entity, otherName)` goes,
and one behaviour in one project on this machine uses it. Only a behaviour
that overrides `Stay` is called every substep (`behaviour.callbacks`,
`SceneService.cpp:2667-2668`). `Scene::Raycast` answers a hit: name, distance,
point, normal; it takes a layer mask; `Scene::SphereCast`, `Scene::BoxCast`,
`Scene::OverlapSphere` and `Scene::OverlapBox` join it. A game's own code has
the same through `SceneService`, by handle.

**Still ours.** The editor's pick (`RayTargets::EveryObject`) answers for
every object, drawn or not, by mesh boxes, game-made triangles, heightfields,
particles and poses. It is not physics, moves to a file named for what it does
(`ScenePicking`) and does not change by a rounding: `physics.md` M5's 420
clicks are its check.

### 7. The way over

**One cutover.** Engines do not ship two solvers, and nothing here needs
protecting by one: every scene on this machine holds one Rigidbody between
them. M0 lands the library, the counters and the last numbers the old solver
will give; M1 replaces it, contract and all, on one branch, and deletes it in
the same merge. There is no switch. Going back is reverting that merge.

**What breaks at the cutover, all of it counted.**

| What | How many | What happens |
|---|---|---|
| Scenes with a Rigidbody | 1 (`New Project_2026-10-11`, one box) | Its box may now tip. Migrated to version 3 with its 0.6 written out. |
| Scenes with only static Colliders | Sands (26), Cities (1) | Nothing: 26 static bodies never tested against each other, where today they are 325 tests a substep. |
| Behaviours using `OnCollision` | 1 (`Announcer.cpp:8`) | Does not compile until it is `OnCollisionEnter`; the build says where. |
| Behaviours using `Raycast` or `rigidbody` | 0 | |
| Games reading `ColliderSpec` | Sands (`SandsGame.cpp:645`, shape and the Transform's box) | Reads what it read: its Colliders name no size. |
| Modules | every one | Rebuilt by the editor at open, as after every ABI bump. |
| The Architect's prompt | 12 paragraphs with physics in them | Rewritten in the cutover's commit: bodies turn, the new fields, the new events, kinematic for what is moved by hand. |

**Accepted on physics, not on the old solver.** Each row is a fixture and a
number read from a held run.

| Check | Accepted |
|---|---|
| A lone faller, 2 s | within 0.1 mm of v = v - g dt, x = x + v dt at every substep |
| A box at rest on a box; a tower of ten half-metre boxes | no body more than 20 mm into another (Jolt's slop), nothing sinking or drifting over 10 s, asleep within 2 s |
| 10 kg on 1 kg; a 10 kg ball on three crates | the same |
| A box on a ramp, friction 0.5, rotation frozen | stays at 20 degrees; at 30 slides with a = g(sin - 0.5 cos) = 0.657 m/s2 within 3 % |
| A ball on a 10 degree ramp | rolls, with a = 5/7 g sin within 5 % |
| A box pushed half past a ledge | tips and falls; its rotation read |
| A ball dropped from 3 m, restitution 0.6 | first rebound 0.36 of the drop within 10 % |
| An impulse J on mass m | velocity changes by J/m to rounding |
| A kinematic platform moved 2 m | the box on it arrives with it, within 20 mm |
| Enter, Stay, Exit on a bounce and on a rest | one Enter a landing, Stay while resting, one Exit a parting |
| Rays, casts, overlaps | each against a hand-computed distance, point and normal, to 0.1 mm on boxes |
| Play, Stop, Play | the authored scene back; the two runs' hashes equal; equal again on one thread and on the pool |
| 400 and 4,000 boxes | the step's microseconds beside M0's for the old solver; a Debug editor holds its frame at 400 |
| The editor's pick, 420 clicks | 61 selections, 0 different |

Beside them: the Architect asked for a stack and a ball, a ramp, a dodge game
and a bowling lane through `ask_architect`, each built, played and read by
numbers; Sands and Cities opened, played, stopped and exported with their own
suites; a development export of a fixture stepped beside the editor
(`run_export`, `stop_export`); and the user plays one and says so.

(Jolt's numbers in this section and the last, the 20 mm slop and the damping
defaults, are from memory of its `PhysicsSettings.h` and
`BodyCreationSettings.h`, not from the pages read for this plan: M1 reads them
from the fetched source.)

### 8. Measuring

`physics.md` M0 gave `/objects`; `get_object` has since given live velocities
(`EditorUIProjectSceneCommands.cpp:195-258`), and `pause`, `play`,
`step_frames` give exact substeps (`GameHostCommands.cpp:786-863`). What is
missing is M0's first half, and it lands while the old solver still runs, so
its last numbers are on record:

1. **A counter round the step.** `get_state`'s `game.physics`: bodies by motion
   type, how many are awake, the pairs touching, the substeps in the last
   frame, each of the world's fixed sizes against its limit, and the
   microseconds of `SyncIn`, the step, `SyncOut` and the dispatch, as a sum and
   a count since the game loaded (two reads price the stretch between, as
   `game.render.work` does) and as median, p95 and max over the last second.
2. **`measure_physics {"steps": N}`.** Holds the run, steps N substeps, and
   answers their timings, the counts, and a hash of every body's position,
   rotation and velocities in name order after the last. Twice on one build,
   the hashes are equal or the step is not deterministic.
3. **Fixtures in the repository.** `.claude/plans/jolt-physics-fixtures.py`
   writes each scene of question 7's table into a project of the caller's own
   editor, runs it held, and prints one row a check with its number and its
   band. The labs of `physics.md` and `rotation.md` exist nowhere now; these
   replace them and are kept.
4. **Jolt's own eyes.** Its debug renderer through `EditorOverlay`:
   `toggle_physics_debug` draws every body's real shape, its contacts and
   which sleep, in the Scene view. A sphere that sinks into a box is then a
   picture of what the solver holds, which is what `physics.md` M6 wanted and
   could only draw as boxes.

The old solver against Jolt is two tables on one machine, M0's and M1's, on the
piles: there is no build with both.

### 9. Risks and open questions

1. **The Mac.** Out of this plan for now (D12): nothing here is built or
   checked there, and a Mac that builds master after M0 may not build. When the
   Mac comes back, Jolt's build under AppleClang (it lists macOS arm64) and
   under the clang-cl that cross-builds the Windows half
   (`windows-cross-toolchain.cmake`) are the first two checks.
2. **The CPU floor.** By D3 an export needs AVX2 and FMA. One started on an
   older CPU must say so, not crash, and the engine's docs and a game's store
   page must say what it needs.
3. **Path length.** With a worktree name of 35 characters,
   `C:\Dev\project-engine\.claude\worktrees\<35>\ghost-engine-source\cache\ghost-engine\windows-x64\_deps\`
   is 133 characters before the library's own. Fetched as `joltphysics`, the
   object of `Jolt\Physics\Collision\BroadPhase\BroadPhaseBruteForce.cpp` is
   at 236 of MSVC's 260; as `jolt`, at 229. That is one long source picked by
   hand, not the longest proven. M0 measures the longest path the build makes
   and, if it must, lowers the 35 in CLAUDE.md and BUILD.md.
4. **Build time and size.** Unknown until M0, which records clean and
   incremental seconds and the three DLLs before and after. If a clean build
   more than doubles, M0 says so before anything is built on it.
5. **The cutover is one large merge.** A contract, a solver, an API and a
   prompt change together, because half of them is a world that does not
   run. It is walked in five stages on one branch, each built and checked by
   its own rows, and M0 lands everything that can land before it.
6. **The Debug editor against the export.** Today's solver is the same
   arithmetic in both, so a run in the editor is very likely the run in the
   export. Jolt with `/fp:fast` in two trees need not be. Nothing depends on
   it; a game that wants it gets `CROSS_PLATFORM_DETERMINISTIC` (D3).
7. **Fixed sizes.** A Jolt world is made for a largest number of bodies, body
   pairs and contact constraints, and past them it drops contacts with a
   trace. `game.physics` shows each against its limit; the first sizes are
   65,536 bodies, 65,536 pairs, 10,240 constraints and 32 MB of step memory,
   priced empty in M0.
8. **Events from Jolt's callbacks.** It reports a contact per pair of
   sub-shapes and stops reporting a pair that sleeps, so Enter and Exit are
   counted per pair of bodies from its added and removed callbacks, and Stay is
   every substep between them, asleep or not. A body removed mid-contact
   reports its end one step later, with the body already gone.
9. **A picture between steps.** A free run's `/objects` reads the drawn pose,
   between two steps. Every number in this plan is read from a held run, where
   the two are one.
10. **The dodge game.** It was built on two static boxes "touching"
    (`ScenePhysics.cpp:503-508`, prompt `:177`). Its recipe becomes a kinematic
    player and kinematic hazards, which is what the prompt will say and what
    the Architect's check plays.
11. **A flat collider.** A sprite's Collider may be a box of no thickness
    (`AIService.cpp:248`); Jolt's box cannot be flat, so a half-extent is held
    to a millimetre. Jolt also rounds a box's corners by a "convex radius", 5 cm
    by default and shrunk to fit: M1 picks the one that keeps a cube on its
    edge within a centimetre of root two.
12. **Two plans.** Another session made the worktree `jolt-physics-plan` the
    same day, with the same brief. Two files named `.claude/plans/jolt-physics.md`
    on two branches conflict at the second merge; the user picks one.

## Decisions

Taken by the user on 2026-12-04 unless it says otherwise: asked whether a
second solver beside the first was a good thing, the answer and the table of
what an industry-standard integration changes were put to them, and they
approved it ("onaylıyorum, dediğin gibi yapalım").

**D1 — Jolt in place of our own solver?** This reopens `physics.md` D1.
**Recommended: yes.** The reason D1 gave (nothing turns) is gone, D1 itself
named this moment, and what is missing is the part of a physics engine not
worth writing twice. Against: no existing game needs it, and it is the largest
dependency the engine would have.
*Decided: yes.*

**D2 — How is it brought in?** **Recommended: `FetchContent` at tag v5.7.0,
named `jolt`, as EnTT, GLM and GLFW are**, a static library linked privately
into the runtime, its notice in `THIRD_PARTY_NOTICES.txt` in the same commit. A
version is raised on purpose, in a commit of its own, with the fixtures run on
both sides of it.
*Decided: as recommended.*

**D3 — Which Jolt is built?** **Recommended:** single precision; cross-platform
determinism OFF; exceptions and RTTI as the engine has them; no link-time
optimisation, no warnings as errors, no floating-point traps; asserts and the
debug renderer in the Debug tree; optimised in every tree; and **Jolt's own
instruction set, AVX2 and FMA**, with a player that says at its start when the
CPU has neither. That last line is the one that was weighed: it is how the
library is shipped and measured, and it ends the engine running on any x64 CPU.
M0 still times the step with AVX2, with SSE4.2 and with neither, as a number to
have on record.
*Decided 2026-12-04, by the user: as recommended, Jolt's defaults ("Jolt
varsayılanını kullanabiliriz").*
*Kept 2026-12-05, by the user, with M0's table before them (the step the same
built as AVX2 and as SSE2): "böyle kalalım, dönmeyelim".*
*Widened 2026-12-13, by the user: the debug renderer in every tree that
builds an editor, the Debug, the optimised development and the shipping
one alike (`GHOST_JOLT_DEBUG_RENDERER`, on by default), and its drawing a
Scene view button, Physics, left of Gizmos, rather than a Debug build's
test hook ("Evet, taşı"). The Windows player a development editor carries,
which its exports ship, is built without it. Asserts stay the Debug
tree's.*

**D4 — Does a game module see Jolt?** **Recommended: never.** A module and a
behaviour see the engine's own components, functions and table; Jolt is named
in the runtime's `.cpp` files only. It is what Unity, Unreal and Godot do with
theirs, and what keeps a Jolt upgrade from breaking every game.
*Decided: as recommended.*

**D5 — Where does the step run, and on how many threads?** **Recommended: on
the main thread, where it runs now, over Jolt's own thread pool (the cores less
two, at most eight) from the first day.** Contact callbacks only fill a buffer;
every behaviour callback stays on the main thread after the step.
*Decided: as recommended* (the first draft's single thread first is dropped).

**D6 — Fixed or variable step?** **Recommended: fixed 1/60 s, one collision
step, the accumulator capped at 5, behaviours before the step, and the frame
drawn between the last two steps.**
*Decided: as recommended.*
*Changed in M1 b, 2026-12-05, by measurement, and approved by the user the
same day ("iki çarpışma adımı onaylı"): two collision steps a step (1/120 s
each), not one. With one, ten half-metre boxes
set exactly on one another sway and fall within ten seconds (the Log's table).*

**D7 — How do the registry and the bodies stay in step?** **Recommended: the
motion type says who owns the pose (question 6's table); components are what
is written and read, reconciled by `SyncIn` and written back by `SyncOut`, the
only two places Jolt's bodies are touched; bodies exist from the load; the
world is made again at every `ApplyScene`.**
*Decided: as recommended.*

**D8 — One step, or side by side?** **Recommended: one cutover.** No switch, no
second solver, no parity with the old one's rounding or its limits; accepted on
physics (question 7).
*Decided: one cutover* (the first draft's switch and bands are dropped).

**D9 — What is the scene contract?** **Recommended: question 6's**: a Collider
with its own shape, size, centre, friction, restitution and layer; a Rigidbody
with angular velocity, damping, gravity, frozen axes; the scene's gravity and
layers; bodies turn from the first day; scene version 3, an old scene migrated
as it is read so that it bounces and falls as authored. The defaults there
(restitution 0, friction 0.5, damping 0 and 0.05, gravity 9.81) are this
plan's reading of "the industry's" and were not put to the user one by one:
any of them is theirs to change before M1.
*Decided: the shape. The defaults stand unless changed.*

**D10 — What does a behaviour call?** **Recommended: forces, impulses and
moves as calls; `OnCollisionEnter`, `Stay` and `Exit` with the point and the
normal; triggers from M3; `OnCollision(entity, otherName)` removed rather than
kept beside them.**
*Decided: as recommended.*

**D11 — What does a question meet, and what does the editor draw?**
**Recommended: rays, casts and overlaps against Jolt's shapes, with a hit's
point and normal and a layer mask; the editor's pick stays our own code and
does not change; a collider is drawn as the shape Jolt holds.**
*Decided: as recommended.*

**D12 — The Mac.** **Recommended: Windows first, as the graphics work was
(2026-11-29). The Mac's build and the Mac's cross-build of the Windows half are
checked on the user's Mac before M1 merges, and until then the Status line
says they are not.** If the Mac must build master at every merge, M0 waits for
that check instead.
*Decided 2026-12-04, by the user, NOT the recommendation: the Mac is ignored
for now and the work is Windows' alone ("mac'i ignore'layalım. şimdilik sadece
windows a odaklanalım"). No milestone builds or checks on a Mac; risk 1 says
what is owed the day it comes back.*

**D13 — Sands.** In a standard integration a game's vehicle and character run
on the engine's physics and its ground is a heightfield collider; Sands' are
its Core's, in integers, tied to its saves, its co-op stream and its tests.
**Recommended: the engine offers a character and a vehicle of its own (M4) and
a collider from the heightfield (M2); whether Sands moves onto them is a
decision of Sands' own plan, and nothing here asks it to.**
*Decided: as recommended.*

## Milestones

One branch and one worktree a milestone, merged on the user's word. Each ends
with its table in the Log. "Fixtures" is `jolt-physics-fixtures.py`, in the
Debug editor and in a development export.

### M0 — Jolt builds, a world stands, the numbers and the drawing are in

The old solver still steps every scene when this merges.

- **a. The numbers.** `game.physics`, `measure_physics` and the fixtures
  script (question 8), run on today's solver: its last table.
- **b. Jolt builds.** The fetch and the options of D3, the static library
  linked into both runtimes, the sub-build's source list, CMake 3.20,
  `THIRD_PARTY_NOTICES.txt`, BUILD.md, a player's CPU check.
- **c. A world stands.** `PhysicsRuntime` (allocator, factory, types, the
  thread pool, the trace and assert hooks) and `PhysicsWorld.h/.cpp`: a world
  made and destroyed with each `SceneService`, empty. `physics_selftest`, a
  Debug command, fills a world of its own with a pile and steps it: a box
  falls with no scene involved.
- **d. The drawing.** Jolt's debug renderer through `EditorOverlay`, and
  `toggle_physics_debug`, shown on the self-test's world.

**Verified by:** the old solver's step in microseconds at 50 to 4,000 boxes;
`physics_selftest`'s faller within 0.1 mm of the discrete parabola, its pile of
4,000 timed on one thread and on the pool, with AVX2, SSE4.2 and neither, its
hash equal twice; clean and incremental build seconds and the three DLL sizes
before and after; the longest object path; Jolt's compile commands showing the
instruction set D3 chose; the process's thread count the same before and after
a thousand worlds made and destroyed; a quit mid-step exits in about a second;
`new_project` builds its template (no Jolt header reached a module); Sands and
Cities open, play and pass their suites.
**ABI:** module 183 to 184 (`SceneService` gains its counters and its world).
Behaviour ABI unchanged.

### M1 — the cutover

Five stages on one branch, each built and checked by its own rows of question
7's table, merged once.

- **a. The contract.** Collider and Rigidbody as question 6 has them (box,
  sphere, capsule), the scene's `"physics"`, version 3 and the migration,
  through `Components.h`, `SceneSpec.h`, the parser, the inspector and the
  component commands.
- **b. The bodies.** `SyncIn` and `SyncOut` by motion type, bodies from the
  load, rotation written back, child bodies, spawned and despawned objects,
  materials and layers, the world made again at `ApplyScene`, the picture
  between steps.
- **c. What a behaviour calls.** Forces, impulses and moves; Enter, Stay and
  Exit with a collision; `GhostBehaviour.h`, the host table, the dispatch.
- **d. Questions.** `Raycast` with a hit and a mask, the casts and overlaps,
  `PointerOver`; the editor's pick moved to `ScenePicking` untouched; a
  collider drawn as Jolt's shape.
- **e. The old solver goes.** `ScenePhysics::Step`, `BodyStateComponent` and
  the solver's constants deleted; the prompt's physics rewritten; README,
  `SCENE-OBJECTS.md`, BUILD.md, `ARCHITECTURE.md`, the template's README and
  CLAUDE.md's threading and decisions paragraphs say what is now true.

**Verified by:** every row of question 7's table, in the Debug editor and in a
development export; the Architect's four scenes; Sands and Cities opened,
played, stopped, exported, their suites passing, Sands' `game.physics` showing
26 static bodies and a step under M0's; the step at 400 and 4,000 boxes beside
M0's; a grep finding no caller of what went; the user plays a scene and says
so.
**ABI:** module and behaviour both bumped, once, at the merge.

### M2 — more shapes

Cylinder; a convex hull or a static mesh from the object's own mesh, cooked
where the mesh is read (the asset workers), the body made when its shape is in;
the engine's `Heightfield` as a collider, a game's changed heights taken in by
the rectangle; a Rigidbody's child Colliders as one compound body.

**Verified by:** a fixture a shape (a hull rests on its faces, a ball follows
a heightfield's dunes within a centimetre of `HeightAt`, a table of five boxes
tips as one body); the step with a 512 by 512 heightfield; a rectangle of it
lowered under a resting box, which falls into it; a mesh that is still loading
collides as nothing and then as itself.
**ABI:** module bumped.

### M3 — joints, fast bodies, triggers

A Joint component (fixed, hinge, slider, distance with a spring, each with
limits and a motor), a Rigidbody's `"collisionDetection": "continuous"`, a
Collider's `isTrigger` with `OnTriggerEnter` and `OnTriggerExit`.

**Verified by:** a hinged door swings within its limits; a chain of ten links
hangs at rest; a ball at 100 m/s meets a 5 cm wall with the flag and passes it
without; a trigger reports and pushes nothing.
**ABI:** module and behaviour both bumped.

### M4 — a character and a vehicle

Engine features, as every engine's are: a CharacterController component over
Jolt's `CharacterVirtual` (move by a velocity, grounded, a slope limit, a step
height, pushed by and pushing bodies), and a Vehicle on a Rigidbody with Wheel
children over `VehicleConstraint` (suspension, engine, brakes, steering, on
whatever the ground's collider is, a heightfield included).

**Verified by:** a capsule walked up a 30 degree ramp and stopped by a 50
degree one, up a 20 cm step and not a 60 cm one, by `press_keys`; a car driven
round a heightfield for a minute without leaving it, its wheels' contact
heights within a centimetre of `HeightAt`; the Architect asked for "a car on
hills" builds one that drives.
**ABI:** module and behaviour both bumped.

### Later, each a plan of its own

Soft bodies, ragdolls on a rig, a physics material as an asset shared between
objects, networked rollback (`SaveState`).

## What Sands gets

What the engine offers. Nothing is asked of the game, and nothing in its Core
changes by this plan (D13).

- **At the cutover: nothing to do.** Its 26 box Colliders become 26 static
  bodies that are never tested against each other. `PlaceWalls` reads the
  authored scene and reads what it read. Each ABI bump rebuilds its module.
- **A game with no moving body pays for none**: with nothing awake the step is
  an empty broad phase, and M1's acceptance holds Sands' step under today's.
- **On offer, when its own plan wants them:** bodies that tumble for its
  picture (M1); a collider from the heightfield it already writes, with rays
  and casts against it (M2); a character and a vehicle on that ground (M4).
  `sands.md:17698-17706` wrote down what engine physics would be for there (a
  vehicle that rolls over). Moving the Core's driving or walking onto them
  would change its saves, its co-op stream and its tests, and is that plan's
  to weigh.

## Acceptance

- There is one solver, Jolt, and no line of the old one or of a doc that
  described it.
- A Collider, a Rigidbody, a force, an event and a question each have the
  shape a developer from another engine expects, and the Architect builds with
  them: a stack that falls over, a ball that rolls, a door on a hinge, a car on
  hills.
- Every row of question 7's table holds in the Debug editor and in an export;
  two Plays of one scene are equal to the bit; Stop puts the authored scene
  back.
- No header a module or a behaviour compiles against names Jolt; Sands and
  Cities build, play and export unchanged.
- The step's cost is read from `game.physics`, and at 400 bodies a Debug
  editor holds its frame where today it runs at 9 to 15 frames a second.
- `THIRD_PARTY_NOTICES.txt` names Jolt and its license in every bundle and
  export.

## Log

### 2026-12-04

Written, with no engine code. Read: `physics.md`, `rotation.md`,
`architecture.md`, `ScenePhysics.h/.cpp`, `SceneService.h` and the parts of
`SceneService.cpp`, `SceneGame.cpp`, `GameHost.cpp`, the CMake files and the
prompt that the references above name; Sands' and Cities' use of colliders;
Jolt's repository at v5.7.0 (its release notes, `Build/CMakeLists.txt`,
`Jolt/Jolt.cmake`, `Build/README.md`, `Docs/Architecture.md`,
`Docs/APIChanges.md`, `ContactListener.h`, the two job systems' headers, the
HelloWorld project's fetch). Measured: the baseline table of question 1 with
`jolt-physics-baseline.py`, in the editor of a worktree of its own
(`jolt-physics-9157fd`, build 1238, port 9091). `physics.md`'s Log notes that
its D1 is reopened here.

The first draft (commit `a51c544c`) stayed inside the brief: the old behaviour
rebuilt on Jolt behind a Debug switch, rotation locked until parity, one thread
first, the collider still the Transform's box, twelve decisions open and ten
milestones. The user then asked whether a second solver beside the first was a
good thing and set the brief's constraints aside for an industry-standard
integration. The answer (no, and a table of what changes) was approved the
same day, and the plan was rewritten to it: one cutover, a standard contract
and API, bodies that turn and Jolt's thread pool from the first day, a picture
between steps, five milestones. D1, D2, D4 to D11 and D13 are the user's by
that approval; D3's CPU floor and D12 are open.

Later the same day the user took the two that were open: D3 as recommended,
Jolt's own build with AVX2 and FMA, and D12 not as recommended, the Mac left
out for now and Windows alone. Every decision is taken; M0 waits for the word
to start.

### 2026-12-04, M0 a to c

Built here, on the plan's own branch, at the user's word ("burda yazalım.
burdaki plan geçerli olsun"). Module ABI 184; behaviour ABI unchanged.

**a. The numbers.** `PhysicsTiming` times each part of a substep and counts
what it stepped; `get_state`'s `game.physics` has the last second and the sums;
`measure_physics {"steps"}` steps a held run at once through
`GameHost::StepNow`, with no frame between, and answers the timings, the counts
and a hash of every object's pose. It was first written a step a frame, as
`step_frames` is, and that could not be measured with: this worktree's editor
came up on the processor's own Radeon graphics, not the RTX 5080 the first
baseline's editor had, where the object shader does not compile (`'half' :
Reserved word`) and a Game view frame of 100 boxes is 3.5 s, so a hundred
frames is minutes. `jolt-physics-fixtures.py` runs the scenes; it stays in the
Scene view for the same reason.

The old solver's last table (Debug editor, Ryzen 7 9850X3D, a substep's
`ScenePhysics::Step` in microseconds, median / p95 / max):

| Fixture | Read | Physics says |
|---|---|---|
| faller, 120 substeps | 0.0086 mm off the parabola at worst | under 0.1 |
| rest | 5.004 mm into the ground, still | |
| tower of ten | 5.139 mm at the deepest, no drift, still | |
| 10 kg on 1 kg | 5.004 and 5.014 mm | |
| ramp at 30 degrees | a = 0.6565 m/s2 | 0.6565 |
| ramp at 20 degrees | 2.8 cm, then stays | stays |
| ball, restitution 0.6 | rebound 0.346 of the drop | 0.36 |
| the same 120 steps twice | one hash | one hash |
| pile of 50 | 511 / 623 / 1,100 | |
| pile of 200 | 4,915 / 5,774 / 7,647 | |
| pile of 400 | 16,773 / 17,716 / 17,944 | |

The piles of 1,000 and 4,000 and the 10,000 walls did not open on that GPU in
ten minutes; they are below, measured once the editor was on the NVIDIA card.

**b. Jolt builds.** Fetched as `jolt` at v5.7.0 (`cf16769`), a static library
linked privately into both runtimes, its source handed to the Windows
sub-build, its entry in `THIRD_PARTY_NOTICES.txt`, CMake 3.20 in the root file,
README and BUILD.md. What question 3 said to check, checked: under Ninja
Jolt's CMake emits no `/arch` and no `JPH_USE_*` at all, since it reads
`CMAKE_VS_PLATFORM_NAME`, so the root file names the platform while Jolt's is
read; the build then has `/arch:AVX2`, and `game.physics.library` says AVX2
with FMA. That flag is PUBLIC on Jolt's target, so every source of the RUNTIME
is compiled with it too, not Jolt's alone: the whole runtime needs AVX2 from
this commit on. In the Debug tree Jolt is `/O2 /Ob2 -MDd` with its asserts and
its debug renderer; in the Release sub-build `/O2 /Z7 -MD` with neither.

| | Before | After |
|---|---|---|
| Debug runtime DLL | 22.67 MB | 25.29 MB |
| Shipping runtime DLL | 11.54 MB | 12.66 MB |
| Development runtime DLL | 13.32 MB | 14.42 MB |
| Build steps, a tree | 157 | 245 |
| The build that first fetched and compiled Jolt, both trees | | 85 s |
| Longest object path, worktree name of 22 characters | | 183 (196 at 35) |

A clean build's seconds before and after were not timed apart: the 85 s is the
incremental build that added Jolt to a tree already built.

**c. A world stands.** `PhysicsWorld.h` names no Jolt type; `PhysicsWorld.cpp`
is the only source that includes Jolt. `PhysicsRuntime` makes the allocator,
factory, types, 32 MB of step memory and the pool (8 threads here) with the
first world and gives them back at `GameHost`'s shutdown; Jolt's trace and
asserts are queued and logged by the main thread, an assert answered false so
that it is said and not stopped at. Every `SceneService` holds an empty world.
`physics_selftest` (Debug) steps a pile in a world of its own:

| Boxes | On | A step, microseconds, median / p95 / max | Hash |
|---|---|---|---|
| 400 | the pool | 381 / 433 / 1,341 | `8c3b1946f97b3267` |
| 400 | the pool, again | 374 / 446 / 508 | `8c3b1946f97b3267` |
| 400 | one thread | 704 / 920 / 1,102 | `8c3b1946f97b3267` |
| 4,000 | the pool | 3,935 / 5,552 / 6,943 | `9a849e58a2b91357` |
| 4,000 | one thread | 8,271 / 18,669 / 48,174 | `9a849e58a2b91357` |

One hash twice over, and the same hash on the pool and on one thread. A lone
box strays 0.011 mm from the parabola in 120 steps. At 400 boxes Jolt's step
is 0.38 ms where the old solver's is 16.8 ms, both in this Debug editor: 44
times less, 24 on one thread. (50 and 200 boxes fall asleep before 240 steps
end, so their medians read 1 microsecond and say nothing.)

**The large scenes, the same evening**, once the user had put this editor on
the NVIDIA card (its log: `GL_RENDERER NVIDIA GeForce RTX 5080`, no shader
refused). The old solver, a substep's step, median:

| Fixture | The old solver | Jolt's self-test, the pool |
|---|---|---|
| pile of 1,000, the first 10 steps | 99.9 ms | |
| pile of 4,000, the first 3 steps | 1,470 ms | 3.9 ms over 240 steps |
| 10,000 walls and one faller, 3 steps | 2,428 ms | |

The two columns of the 4,000 are not the same steps (the old solver's are the
first three, before anything touches; Jolt's are all 240, the pile landing and
settling), so the row says thousands of boxes are out of the old solver's
reach and inside Jolt's, not a ratio. Ten thousand walls that never move cost
the old solver 2.4 s a substep, every one tested against every other.

**Part d and the rest, the same night.** `toggle_physics_debug` (Debug builds,
`show` to set it) draws Jolt's debug renderer in the Scene view: a
`DebugRendererSimple` whose lines go into `GizmoVertex`es and through
`EditorOverlay::DrawGizmoLines`, as a game's gizmos do, every standing world's
bodies in wireframe by `SleepColor` and the contacts the last step drew
(`GameHost::DrawPhysicsDebug`, `PhysicsRuntime::CollectDebugLines`).
`physics_selftest`'s `keep` leaves its pile standing to be drawn. Seen: 200
boxes 45 steps in, yellow with their contact arrows, 15,760 lines; the same
pile 600 steps in, every box red, asleep, 7,236 lines.

An executable asks the processor first (`Infrastructure/CpuCheck.h`, header
only, in the editor's and the player's `main`): AVX2, FMA, F16C, LZCNT, BMI1
and the system keeping the wide registers, or a box and exit 1. With
`GHOST_PRETEND_OLD_CPU=1` the editor showed the box (a `#32770` window, 4
threads, no engine started). What it cannot cover is the runtime library's own
static initialisers, which run before `main`; no machine without AVX2 was
there to try.

| Check | Result |
|---|---|
| 1,000 worlds made and destroyed (500 self-tests) | the editor's threads 71 before and 71 after, its memory 226 MB before and 217 MB after |
| The window closed while a game played and a kept pile stood | closed in order, no "Not shut down", no crash recorded. A quit cannot land inside a step: the main thread is in it |

The step by instruction set, the Debug tree's Jolt (`/O2`), the self-test's
pile, 240 steps, the median of three medians, microseconds a step:

| Built as | 400, pool | 400, one thread | 4,000, pool | 4,000, one thread |
|---|---|---|---|---|
| AVX2 and FMA | 403 | 741 | 4,061 | 8,662 |
| AVX, no FMA | 408 | 741 | 4,123 | 8,675 |
| SSE4.2 | 403 | 755 | 4,014 | 8,678 |
| SSE2 alone | 407 | 768 | 4,116 | 8,872 |

No difference that is not noise: at most 2 to 4 % on one thread. The hash
changes with FMA on (it rounds differently) and is one hash for the three
without it. So on piles of boxes AVX2 buys nothing measurable, and what D3
gave for it, running on any x64 processor, was given for nothing these scenes
show. D3 stands as decided until the user says otherwise; a scene of meshes
and casts was not measured.

**Not done:** Sands' and Cities' suites against ABI 184, left for M1, where
what a game calls first changes (a new project's module builds and loads
against 184, which is what ran the fixtures).

### 2026-12-05, M1 a: the contract

The user kept D3 as it is and gave the word for M1. Stage a: `ColliderSpec`
and `ColliderComponent` gain `size`, `center`, `friction`, `layer` and the
capsule; `RigidbodySpec` and its component gain angular velocity,
`useGravity`, the two dampings, the six frozen axes and `interpolate`;
`SceneSpec` gains `physics` (gravity, layers, ignored pairs); the parser
reads, merges and writes them, a scene file is version 3, and a whole scene
of an earlier version has 0.6 written into every Collider that named no
restitution and 9.8 into its gravity (`SceneParser.cpp` `ParseScene`). The
inspector and `set_component_field` show and take every field. The
Architect's prompt names version 3 and the new fields. The old solver still
steps and reads none of them but restitution: the fields mean what they say
from stage b.

Verified: a version 2 file with one Collider naming no restitution and one
naming 0.2, opened, edited by `set_component_field` (angularVelocityY, shape
capsule, freezeRotationX) and read back from disk: version 3, the first
Collider 0.6, the second 0.2, `physics.gravityY` -9.8, the three edits in.

### 2026-12-05, M1 b: the bodies

Every scene steps on Jolt. `PhysicsWorld` is the whole of what holds a body
(`Add`, `Replace`, `Remove`, `SetPose`, `MoveTo`, `SetVelocity`, materials,
impulses, layers, the three contact lists); `SceneBodies::SyncIn` and
`SyncOut` are the only callers (`SceneBodies.cpp`), with a
`PhysicsBodyComponent` on each entity holding its body's number and what its
components said last. The world is made again at every `ApplyScene`, filled
there, and kept current every frame of a stopped world. A body's leaving is
entt's `on_destroy`. `OnCollision` is called from the world's `Began()`. The
old `ScenePhysics::Step` is still in the tree and no longer called.

**Two collision steps.** Ten half-metre boxes set exactly on one another,
the top box's sideways drift after 2, 6 and 10 s:

| Jolt's settings | 2 s | 6 s | 10 s | Asleep |
|---|---|---|---|---|
| as it ships, one collision step | 54 mm | 55 mm | 276 mm | no |
| penetration slop 5 mm | 58 | 105 | 334 | no |
| 20 velocity and 4 position iterations | 19 | 78 | 246 | no |
| speculative distance 0 | 54 | 55 | 124 | no |
| Baumgarte 0.1; manifold reduction off; convex radius 1 cm | 54 | 55 | 276 | no |
| **two collision steps** | **4** | **4** | **4** | **yes** |

Five boxes stand either way, and so do ten set 2 mm apart. So D6's one
collision step became two (`kCollisionSteps`, `PhysicsWorld.cpp`); Jolt's own
slop, iterations and convex radius stand.

**The step's memory.** 65,536 contact constraints asked more than the 32 MB a
step is given and Jolt aborted in the first step; it is 20,480 constraints and
64 MB now.

**The fixtures on Jolt** (`jolt-physics-fixtures.py`, the Debug editor, scenes
of version 2, so gravity 9.8):

| Fixture | Result | Accepted |
|---|---|---|
| faller, 2 s | 0.014 mm from the discrete parabola of 1/120 s | under 0.1 mm |
| rest | 4.3 mm into the ground, still | under 20 mm, still |
| tower of ten | 1.0 mm deepest, 4.6 mm sideways, still, asleep | standing, still |
| heavy on light | 0.5 mm and 0.04 mm | held |
| ramp 30 | a = 0.6565 | 0.6565 within 3 % |
| ramp 20 | 0.7 mm down the slope | stays |
| bounce, 0.6 | 0.354 of the drop | 0.36 within 10 % |
| roll, 10 degrees | a = 1.1955 | 1.2155 within 5 % |
| tip over a ledge | 51 degrees in half a second, 179 at rest on the ground | turns and falls |
| kinematic platform, 2 m | the rider 0.0 mm behind, at its height | within 20 mm |
| twice | the two runs' hashes equal | equal |

**The cost of a substep, the median, microseconds**, beside M0's for the old
solver in the same scenes:

| Scene | Old solver | Jolt's step | The sync | Whole |
|---|---|---|---|---|
| 400 boxes | 16,800 | 959 | 222 | 1,207 |
| 4,000 boxes | 1,470,000 | 6,875 | 2,424 | 9,312 |
| 10,000 walls and a faller | 2,428,000 | 153 | 1,173 | 1,339 |

The sync was 15 to 18 ms in those last two until it stopped asking the
registry for a component's pool at every call (the pools are taken once,
`SceneBodies::SyncIn`) and passed over an entity whose three components are
what they were; `SceneBodies.cpp` is also inlined and optimised in the Debug
tree (the engine's CMakeLists).

**Not in b:** the picture between steps (`interpolate` is read and kept, and
nothing draws by it yet); a child Collider under a Rigidbody as one compound
body (M2); a Debug line for a static moved during a run.

### 2026-12-05, M1 c and d: what a behaviour calls, and the questions

`GhostBehaviour.h`, behaviour ABI 9, module ABI 185. A `ghost::Rigidbody` has
its angular velocity and `useGravity`, and collects `AddForce`, `AddImpulse`,
`AddTorque`, `MovePosition` and `MoveRotation`, applied as the callback
returns (`SceneService::ApplyBehaviourPhysics`: an impulse into the velocity,
a force and a torque onto the body for the step, a move into the world
Transform). `OnCollision` is gone; `OnCollisionEnter`, `Stay` and `Exit` take
a `ghost::Collision` (the other's name, the point, the normal out of the
other, the closing speed), told from the world's `Began`, `Touching` and
`Ended`; the touches standing are walked only when some behaviour defines
`Stay`. `Scene::Raycast` answers a `RayHit` with point and normal and takes a
layer mask; `SphereCast`, `BoxCast`, `OverlapSphere`, `OverlapBox` and
`Scene::Layer` are new, all through `PhysicsWorld`'s narrow phase.
`PointerOver` asks the world too. A question sees bodies where the last step
left them. The editor's pick is untouched. The selection's collider is
outlined as its shape: a box, a ball's three rings, a capsule's ends and
sides, by the Collider's size and centre (`GameHost.cpp`
`DrawColliderOutline`). The Architect's prompt says all of it.

| Fixture (the project's `src/behaviours`) | Result | Accepted |
|---|---|---|
| events: a ball of 0.6 dropped a metre | 1 Enter and 1 Exit after the first bounce; at rest 5 Enters, 4 Exits, Stay counting while it sleeps | one Enter a landing, one Exit a parting, Stay at rest |
| impulse: 3 kg m/s a kilogram on 2 kg | velocity 3.0 | 3.0 to rounding |
| force: 2 N a kilogram for a second | velocity 1.999999 | 2.0 |
| mover: a kinematic platform by `MovePosition`, 2 m | the rider 0.0 mm behind | within 20 mm |
| questions: ray, ball and box cast onto a box | 3.5, 3.25, 3.25; point 1.5; normal (0, 1, 0) | the same, to 0.1 mm |
| a ray onto a plank at 30 degrees | 2.8845; point 2.1155; normal (-0.5, 0.866) | the same |
| a ray of an empty layer; a ball's overlaps | nothing met; 1 | nothing; 1 |

Seen: a capsule's outline on Jolt's own wireframe of it in a stopped scene,
and the capsule fallen on its side after a second of Play.

### 2026-12-05, M1 e: the old solver goes

`ScenePhysics::Step`, its 760 lines of bodies, contacts and sleep,
`BodyStateComponent`, `ColliderBounds`, `RayTargets` and the solver's
constants in `WorldConstants.h` are deleted. What was left of the file is the
editor's pick and its boxes, renamed for what it does: `ScenePicking.h/.cpp`
(`Raycast`, `RayHitsBox`, `RayHitsGeneratedMesh`, `ParticleBounds`,
`PoseBoxOf`), its arithmetic untouched. `SceneService` no longer keeps the
touching pairs. CLAUDE.md's threading contract has Jolt's paragraph and its
behaviour paragraph the new events and questions; README, the engine's
ARCHITECTURE.md and SCENE-OBJECTS.md ("Colliders and Rigidbodies") say what is
now true.

Verified: a grep for `ScenePhysics`, `BodyStateComponent`, `OnCollision(`
with the old signature, `World::Gravity`, `World::Restitution` and
`World::Friction` finds nothing in `src`; the build is clean; all sixteen
fixture rows as in b, c and d, to the digit. Not run: the 420 clicks of
`physics.md` M5 (its lab is gone; the pick's code lost only the branch a
behaviour's ray took).

### 2026-12-05, Sands and Cities on the branch

Sands (`C:\Dev\project-sands`, master, opened by path in this worktree's
editor, nothing written to its folder): its module built against ABI 185 in
24.9 s with no change to its source, it plays, `game.physics` shows 26
colliders and no Rigidbody, a substep's physics 11.5 microseconds in Jolt and
8.9 in the sync, no line from Jolt in the log. Its own suites were not run.

Cities does not build, and not because of this branch: `CitiesGame::DrawHud`
overrides nothing and `BendGUI.h` is not found, both gone from the engine with
`game-ui.md` M4 (2026-11-08). It builds against no engine since then.

**Still owed before M1 is offered for merging:** the picture between steps;
the Architect's four scenes through `ask_architect` (they spend the user's API
key, so on their word); a development export of a fixture stepped beside the
editor; Sands' own suites; the fixtures' cost in a development (optimised)
runtime; D6's two collision steps put to the user; the user playing a scene.

### 2026-12-05, the picture between steps

After a frame's steps every dynamic body that moved in the last one, has
`interpolate` and no parent is written into its Transform `alpha` of the way
from where it was before that step to where it is (`SceneBodies::ShowBetween`,
`alpha` the accumulator over the step); the true pose goes back before the
next step's behaviours and before any SyncIn (`RestoreSimulated`,
`SceneService::RestoreSimulatedBodies`), children placed again both times. A
frame handed exactly one step of time (`StepNow`, `capture_frames`) is drawn
where the bodies are, so numbers read after a held step are the step's.

Verified: nine boxes tipping off a ledge, played in real time for 2.5 s (151
substeps over some 3,000 frames, each drawn between steps) and the same 151
substeps held: one hash, twice. With `interpolate` false the same. Before the
one-step rule the two hashes differed, which is the drawn pose being read:
that it is drawn between. The fixtures' rows unchanged. Not judged by eye
here: whether it looks smooth is the user's to see.

**The Architect's four scenes were not run:** this machine has no Anthropic
API key, in the workspace or the environment ("API Key not found").

### 2026-12-05, a development export

The fixtures project with 400 boxes, exported (`export_project`, development)
and run held beside the editor (`run_export`), asked through its own agent
server: Jolt 5.7.0, AVX2, no asserts and no debug renderer, two collision
steps, 8 threads.

| 400 boxes, a substep, the median | Jolt's step | The sync | Whole |
|---|---|---|---|
| the Debug editor | 872 | 195 | 1,207 |
| the development export | 248 | 31 | 274 |

The first 60 steps' hash is `7a4a3a9fa20687ea` in the export and in the Debug
editor alike: the optimised runtime and the Debug one step to the same bits.
`stop_export` ended it in order.

### 2026-12-05, Sands' suite, and D6

The user approved two collision steps and asked for Sands' tests.
`python tests/run.py` in `C:\Dev\project-sands` (master, `7ed99a73fac8`):
447 tests pass; one, `TheDesertsSandIsItsDunes`, failed among sixteen at once
and passed run again alone, as the runner itself does. Its working tree is as
it was. These build Sands' Core alone, with no engine header, so they say
nothing of this branch either way; what does is the earlier entry: its module
built against ABI 185 unchanged, and it plays.

### 2026-12-05, merged

The user played the fixtures project's show scene (a wall of crates and a
wrecking ball, a ramp, a plank that tips, bouncing balls), said it looked
good and gave the word. Merged into master as `c1584bf8` and pushed; the
merge's content was built already on the branch, so master's editor was built
from it afterwards at 1238. The build-only worktree `jolt-physics-9157fd`,
its branch and its Desktop folder are removed.

The behaviours the fixtures need (`Reporter`, `Kicker`, `Thruster`, `Mover`,
`Asker`) were only in the fixtures project's `src/behaviours`, in an ignored
workspace; they are kept beside the script now, in
`.claude/plans/jolt-physics-fixtures-behaviours/`: copy them into the
`src/behaviours` of the project the script is pointed at.

### 2026-12-05, M2 a: the cylinder and compound bodies

The user gave the word for M2. `"cylinder"` is a Collider's fourth shape
(Jolt's `CylinderShape`, along the object's Y), in the inspector and
outlined as two rings and four lines. A `PhysicsBody` has `parts`: the
Colliders of the objects below a Rigidbody's that have no Rigidbody of their
own, gathered each SyncIn (`SceneBodies.cpp` `GatherParts`) by composing the
objects' own Transforms down the chain, never the world's, so a part's place
is the same bits every step and the body is not made again; they are one
`StaticCompoundShape` with the body's own shape. A part has no body of its
own. Module ABI 186.

| Fixture | Result | Accepted |
|---|---|---|
| cylinder lying on a plank at 10 degrees | a = 1.1127 | 2/3 g sin = 1.1345 within 5 % |
| cylinder standing | at 0.5, still | stands |
| table (an empty Rigidbody, a top and four legs as children), dropped 1.15 m | lands on its legs, 14 mm into the ground, each leg 0.9233 from the parent | on its legs, within 20 mm; 0.9233 |
| the same with two legs past a ledge | turned 180 degrees, lying on its top, the legs still 0.9233 | tips as one body |
| tower, twice | as before | unchanged |

### 2026-12-05, M2 b: a hull or a mesh

A Collider's `shape` may be `"convexHull"` or `"mesh"`, of its own `"mesh"`
or the MeshRenderer's (a file through `AssetService::MeshVerticesForName`,
or the game's `GeneratedMeshComponent`): `SceneService::ColliderPoints` hands
the corners and a key to `SceneBodies::SyncIn`, which describes such a body
anew each time, so a mesh that arrives or changes is taken up with no
component written; `PhysicsWorld.cpp` cooks a `ConvexHullShape` or a
`MeshShape` once a process for each key and scales it. Module ABI 187.

Not as the plan had it: the cooking is on the main thread at the first
body, not on the asset workers. A part of a compound body is not a hull or
a mesh. The selection's outline of such a collider is still its scale's box.

| Fixture (`wedge.obj`, beside the script) | Result | Accepted |
|---|---|---|
| a ball on the wedge's slope, 26.6 degrees, the wedge a still `"mesh"` three times its size | a = 3.1045 | 5/7 g sin = 3.1305 within 5 % |
| the wedge with a Rigidbody as its `"convexHull"`, dropped a metre | on its base, 10.6 mm into the ground, unturned | rests on its face, within 20 mm |
| the file read after the scene is applied | the ball lands on it | nothing, then itself |
| table, tower, twice | as before | unchanged |

### 2026-12-05, the heightfield collider: a choice before it is built

Read for it: `Heightfield.h`. The ground a heightfield draws, and `HeightAt`
answers, is not its samples alone: over them lie the detail chunks nearest
the camera (10 cm, Catmull-Rom), the fine window round a focus (a quarter of
that, banked), a rise, and the ground beyond its sides. The plan's line ("the
engine's `Heightfield` as a collider, a game's changed heights taken in by the
rectangle") did not say which.

- **The samples alone.** One Jolt `HeightFieldShape` of `samplesX` by
  `samplesZ`, updated by rectangle (`SetHeights`). General, cheap, exact for
  a heightfield with no detail. Where a game keeps detail (Sands, at the
  feet) a body rests on the coarse ground, which can be decimetres from the
  one drawn.
- **What is drawn, near the bodies.** A window of `HeightAt` sampled finely
  round each moving body and re-made as bodies move. Matches the picture;
  a design of its own (how fine, how wide, how often), and costlier.

Also found: `Heightfield::TakeChanges` is the renderer's and empties as it is
read, so physics needs its own record of what was written, either way.
Nothing of this part is written yet.

### 2026-12-05, M2 c: the heightfield's samples as a collider

The user chose the samples alone ("önerdiğin gibi yapalım, yalnızca
örnekler"). A Collider of shape `"heightfield"` on an object a game gave a
heightfield is a still body of one Jolt `HeightFieldShape`
(`PhysicsWorld::AddGround`: padded to an even square, blocks of 2, every
height the samples can stand for allowed for), placed by the heightfield's
origin and not the Transform. `Heightfield` keeps a record of what was
written for the collider, apart from the renderer's (`TakeColliderChange`);
`SceneBodies::SyncIn` takes it and `UpdateGround` writes that rectangle
(`SetHeights`) and wakes what rested there. Module ABI 188.

| Fixture (the fixtures project's `Game.cpp`, beside the script) | Result | Accepted |
|---|---|---|
| four balls dropped on 129 by 129 samples of dunes, 16 s | each within 0.53 mm of the samples' ground under it | within 10 mm |
| a box at rest on level ground at 2 m | at 2.25 | 2.25 |
| the ground under it lowered 1.5 m by its rectangle at step 120 | the box at 0.75 | falls into it, 0.75 |
| 513 by 513 samples and one ball | a substep's step 72 microseconds, the sync 16 | recorded |

**M2 against its own line:** done as written but for three things said
where they were built: hulls and meshes are cooked on the main thread, not
the asset workers; a compound's parts are the four simple shapes; the
heightfield collider is the samples alone.

### 2026-12-05, M2 merged

On the user's word, merged into master as `8d89cd7d` and pushed; the content
was built already on the branch, and master's editor was built from it
afterwards at 1238 and opened. No editor of the main checkout was running to
be closed.

### 2026-12-05, M3: triggers, fast bodies, joints

The user gave the word for M3. A Collider's `isTrigger` is Jolt's sensor, and
its touches are told as `OnTriggerEnter` and `OnTriggerExit(entity,
otherName)` to both entities, never as a collision or a Stay. A Rigidbody's
`collisionDetection: "continuous"` is Jolt's `LinearCast`. A `Joint` is a
component of its own (`JointSpec`, `JointComponent` in `SceneBodies.h`,
through the parser, the inspector and the component commands): fixed, hinge,
slider, distance, with limits, a motor and a spring; `SceneBodies.cpp`
`SyncJoints` makes each after the bodies and again when its component, either
body or the world's record of it changes, and `PhysicsWorld::AddJoint` builds
Jolt's constraint in the world's space where the two stand. A hinge and a
slider are made with the other body first, so that the angle, the limits and
the motor are this object's (found by the fixture: made the other way the
motor ran backwards). Module ABI 190, behaviour ABI 10.

| Fixture | Result | Accepted |
|---|---|---|
| a ball 10 cm across at 100 m/s and a 5 cm wall, continuous | stops at -0.063 | stops at the wall |
| the same, discrete | at 15.0 after 12 steps | passes |
| a ball falling through a trigger | 1 `OnTriggerEnter`, 1 `OnTriggerExit`, 0 collisions; the ball on the ground | reports, pushes nothing |
| a door on a hinge limited to 90 degrees, kicked at 6 rad/s | widest 89.99; its hinge 0.27 mm from its place | within its limits |
| ten links, each hinged to the one above | the bottom at 5.2483 where 5.25 is hanging straight; 0.0 mm sideways, still | hangs at rest |
| a hinge's motor at 90 degrees a second | 1.5708 rad/s | 1.5708 |
| a slider's motor up to its limit of 2 m | at 3.0 from 1.0 | 3.0 |
| a bob on a distance joint of 3 m, swinging | within 1.33 mm of 3 m | keeps its length |
| tower, events, twice | as before | unchanged |

### 2026-12-05, M3 merged

On the user's word, merged into master as `919068ad` and pushed; its content
was built already on the branch. The master editor, open with no project and
the MCP servers of fifteen other sessions attached, was closed, built from
the merge at 1238 and opened again, on the user's word for that too.

### 2026-12-05, M4 a: the CharacterController

The user gave the word for M4. A `CharacterController` component (its spec
in `SceneSpec.h`, the component and the world's character in
`SceneBodies.h`) is Jolt's `CharacterVirtual`: a capsule from the object's
scale, with an inner body so that bodies, rays and touches meet it
(`PhysicsWorld::AddCharacter`). `SceneBodies::StepCharacters` moves each one
a step after SyncIn and before the solver (`MoveCharacter`: on ground it
takes the ground's velocity and the game's X and Z, off it the Y it holds,
then `ExtendedUpdate` with the step height). A behaviour has
`entity.character` (velocity, `isGrounded`, `groundNormal`). An object with
one has no body of a Collider's or a Rigidbody's. Module ABI 191, behaviour
ABI 11.

Walked by a behaviour at 2 m/s, not by `press_keys` as the plan had it: the
keys reach a behaviour the same way and the fixture needs no window in
front.

| Fixture | Result | Accepted |
|---|---|---|
| up a 30 degree ramp, 2.5 s | at 2.4 m | climbs |
| at a 50 degree ramp | stopped at its foot, x -0.23, height 0.9 | stopped |
| at a 20 cm step | over it and down the far side, x 3.44 | walks up |
| at a 60 cm step | stopped at x 0.68 | stopped |
| into a 1 kg box | the box pushed from 0.5 to 4.29 | pushes |
| standing | at 0.9, grounded | stands |
| a jump of 5 m/s | 2.02 m a third of a second on, not grounded; back at 0.9 | jumps and lands |

**Not in it:** a character is not drawn between steps; it has no
`OnCollision*` of its own yet beyond what its inner body's touches name.

### 2026-12-05, M4 b: the Vehicle and its Wheels

A `Vehicle` component on a chassis (a Rigidbody and a Collider) and a `Wheel`
on each child object that is one of its wheels, over Jolt's
`VehicleConstraint` with a wheeled controller and a cast cylinder for each
wheel (`PhysicsWorld::AddVehicle`): forward is the chassis' -Z, the driven
wheels are paired into differentials by how far along the vehicle they are.
`SceneBodies.cpp` `SyncVehicles` makes it after the bodies and again when its
spec, its body or a wheel changes; `DriveVehicles` hands the driver's
throttle, steering and brakes over before the step and `ReadVehicles` places
each wheel object where its wheel is after it. A behaviour has
`entity.vehicle`. Module ABI 192, behaviour ABI 12.

| Fixture (Driver, the fixtures project's `src/behaviours`) | Result | Accepted |
|---|---|---|
| full throttle on level ground, 2 s | 11.47 m ahead along -Z at 12.6 m/s, 0.0 m sideways, each wheel's centre at 0.35 | drives, straight, on its wheels |
| braked from there | stopped 13 m on; 9 mm in its last second | stops |
| circling at 4 m/s on the dunes' heightfield, a minute | 290.7 m driven, within 16.4 m of the middle of a field 32 m to its sides, never less than 0.87 upright, the chassis 0.75 to 1.02 m above the samples' ground | stays on it, upright |
| its wheels' centres against the ground under them | within 236 mm of a radius above it | see below |
| walker, joints, tower, twice | as before | unchanged |

**Against the plan's line.** "Its wheels' contact heights within a centimetre
of `HeightAt`" was not measured: a wheel's contact is not readable from
outside yet, and a wheel's centre is a radius from the ground only on level
ground. What is shown is that it drives the field for a minute and stays on
it. Driven by a behaviour, not `press_keys`. The first run, at half steering
and no speed held, rolled the car over after 12 s; nothing prevents that
(Jolt's limit on pitch and roll is not offered). "The Architect asked for a
car on hills" waits for an API key with the other four scenes.

### 2026-12-05, M4 merged, and what the plan leaves open

On the user's word, merged into master as `f32ffd41` and pushed; the master
editor, idle with other sessions' MCP servers attached, was closed, built
from it at 1238 and opened again, on the user's word for that too.

Every milestone is on master. Left open, each said where it was built:

- The Architect's prompt (rewritten for bodies that turn, forces, the new
  events and questions, joints, triggers, the character and the vehicle) has
  never run in a turn: the five scenes of M1 and M4 wait for an API key.
- A character is not drawn between steps. A vehicle can roll over; a wheel's
  contact is not readable.
- Hulls and meshes are cooked on the main thread; a compound's parts are the
  four simple shapes; the heightfield collider is the samples alone.
- The selection's outline of a hull or a mesh is its scale's box.
- M2 to M4 were verified in the Debug editor alone: no development export
  since M1's, and Sands not opened since ABI 185.
- Cities builds on no engine since `game-ui.md` M4.
- The Mac (D12): nothing of this was built or run there.

### 2026-12-05, the Architect's scenes set aside

The user: "mimar sahnelerini es geçelim şimdilik". The five scenes are not
owed now; the prompt stays as rewritten and untried in a turn, which is the
first thing to look at the day the Architect is asked for something that
moves.

### 2026-12-05, Sands on ABI 192, its export, and a regression found there

On the user's word: Sands (`C:\Dev\project-sands`, master `0b0a96ac`)
opened in this worktree's editor. Its module built against ABI 192 in 35 s
with no change to its source; it plays, 26 colliders and no Rigidbody.

Its sync read 685 microseconds a substep where M1 had 8.9: M4's
`StepPhysics` called `PlaceChildren` after `StepCharacters` whether or not a
character had moved, and Sands has many parented objects. `StepCharacters`
now says whether it moved one and the children are placed only then
(`SceneService.cpp`): 46 microseconds in the Debug editor, 9.1 in the
export. The walker, drive and two-run fixtures unchanged after it. The 46,
five times M1's, is `GatherParts` walking the colliders of a scene that has
parents; not looked into further.

Its development export from that build: `export/Desert Sweepers 42 - Dev`,
1.33 GB, in Sands' own (ignored) export folder. Run beside the editor
(`run_export`): at its main menu, Jolt 5.7.0, AVX2, no asserts, two
collision steps, 26 colliders, a substep's physics 7.3 microseconds and the
sync 9.1; `stop_export` exit 0, not forced. Not played past the menu.

### 2026-12-05, a game's own C++ on the bodies

Not this plan's work, and said here so it is found: what a game's own C++
asks of the bodies (ground tiles it hands over, the bodies held at its word,
a body and the questions by `SceneObjectHandle`, a frame's touches) and
`FollowMovedBodies` placing children only under a body that moved are
`sands-engine.md` E94 to E98, on branch `claude/engine-physics-plan-c36b65`
(module ABI 194), not merged. Of what this plan left open it takes up none
of the list above; it adds two things that are this plan's to know:
`PhysicsWorld::SetMotion` (a dynamic body made kinematic, or back, is the
same body where Jolt allows it, where `SyncOne` made it again) and that
ground handed over in tiles is one compound body with Jolt's enhanced
removal of internal edges, which the `"heightfield"` Collider's own body
does not ask for (a ball on 10 cm samples jitters on it by millimetres, as
the tiles did before they were one body). The fixtures, `tile-rest` to
`parents`, are in `jolt-physics-fixtures.py` with this plan's.

### 2026-12-05, the Vehicle tuned and read

Also `sands-engine.md`'s (E99 to E102, the same branch, module ABI 195, not
merged), and of this plan's open list it closes two lines of M4 b's: a
wheel's contact IS readable now (`SceneService::ReadVehicle`: what it
stands on, the normal, its ride and slip), and a vehicle need not roll over
(`centerOfMassY`, a Wheel's `antiRoll`, and Jolt's limit on pitch and roll
as `maxLeanAngle`). Two things about Jolt's vehicle learnt there and kept
in that plan: its engine and clutch cannot hold a top speed against a drag
(a light wheel is turned to the engine's fastest within a step), so a
Vehicle with a `topSpeed` is pushed at its driven wheels by the engine's own
code; and its anti-roll bar's number is not a stiffness in newtons a metre.

### 2026-12-13, the debug drawing an editor's own

The optimised development editor (the daily one since 2026-12-10) and the
first shipping Windows editor (b1272) were Release trees, so neither had
Jolt's debug renderer and `toggle_physics_debug`, a test hook, answered
"This build has no Jolt debug renderer" in both. At the user's word it is
now an editor feature (D3's note): Jolt is built with its debug renderer in
every tree but the carried Windows player's, the command is registered in
every build that has it, and the Scene view's top bar has a Physics button
left of Gizmos (`DrawPhysicsDebugToggle`, `icon-physics-1.png`, a wireframe
cube drawn in the icons' style) that does what the command does.
