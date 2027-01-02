# Scene objects

What each component of a scene object does, and what a game can hang on one.
Moved here from CLAUDE.md's "Decisions we will not re-litigate" on 2026-11-15,
where its decision stays in short; the plans each paragraph names hold the
long form. Grep a symbol rather than trusting a name here.

## The components

A scene object is a name and a `"components"` array, Unity-style: a
Transform always, and a MeshRenderer, SpriteRenderer, TextRenderer,
ParticleSystem, Animator, GroundLayer, Collider, Rigidbody, Joint,
CharacterController, Vehicle, Wheel, Camera, Light, Decal and Behaviour only when it
has one, at most one of each (`SceneSpec.h` optionals; `ApplyScene` emplaces
only those). Absent is absent: no MeshRenderer is not drawn, no Collider touches
nothing, no Rigidbody is never moved by the solver (decided
2026-09-27).

## Colliders and Rigidbodies

The bodies are Jolt Physics'. A scene file is
version 3; one written before is read as it was authored (a Collider that named
no restitution bounces by 0.6, gravity is 9.8).

- **Who owns the pose.** An object with a Collider and no Rigidbody is static:
  nothing moves it, and two statics never touch. With a Rigidbody it is dynamic:
  the solver owns where it is and how it is turned, and it tips, rolls and
  spins. With `"isKinematic": true` the game owns it: nothing pushes it, and
  where its Transform is written (or a behaviour's `MovePosition` and
  `MoveRotation` send it) it arrives over the step, pushing what it meets and
  carrying what stands on it. A Transform written to a dynamic body is a
  teleport.
- **Collider.** `shape` is `"box"`, `"sphere"` (the ball of the largest half
  extent), `"capsule"` or `"cylinder"` (each along the object's own Y, as wide
  as the larger of X and Z). The unit shape spans -1 to 1, times `sizeX/Y/Z` (1), times the
  Transform's scale, about `centerX/Y/Z` (0, in the object's space). `friction`
  (0.5; a touch takes the geometric mean of its two), `restitution` (0; a touch
  takes the larger), `layer` (a name of the scene's, or none for "Default").
- **Rigidbody.** `mass`, `velocityX/Y/Z` (m/s), `angularVelocityX/Y/Z` (rad/s
  about the world's axes), `isKinematic`, `useGravity` (true), `linearDamping`
  (0) and `angularDamping` (0.05), `freezePositionX/Y/Z` and
  `freezeRotationX/Y/Z`, `interpolate` (true: drawn between its last two steps,
  smooth at any frame rate and one step behind; false draws it where the last
  step left it).
- **The scene's `"physics"`**, beside `"entities"`: `gravityX/Y/Z` (0, -9.81,
  0), `layers` (names; "Default" is always one) and `ignoredPairs` (pairs of
  layers that do not meet).
- **The step.** 1/60 s, at most five a frame, behaviours first; Jolt collides
  and solves twice within each (1/120 s), which is what lets a tower of ten
  boxes stand. A body at rest sleeps. Bodies exist from the load, not from
  Play: a stopped scene's colliders are where its objects are.
- **What a behaviour gets** is in `GhostBehaviour.h`: `AddForce`, `AddImpulse`,
  `AddTorque`, `MovePosition`, `MoveRotation`; `OnCollisionEnter`, `Stay` and
  `Exit` with the point, the normal and the closing speed; `Scene::Raycast`,
  `SphereCast`, `BoxCast`, `OverlapSphere`, `OverlapBox`, each with a layer
  mask. A question sees bodies where the last step left them.
- **In the editor.** The selection's collider is outlined as its shape.
  The Scene view's Physics button, left of Untextured (`toggle_physics_debug`),
  draws every body as Jolt holds it, yellow awake and red asleep, with the
  last step's contacts, in every editor. `get_state`'s
  `game.physics` has the step's cost and `measure_physics` measures it.
- **A body of several shapes.** An object with a Collider and no Rigidbody,
  below an object with a Rigidbody, is a shape of that nearest one's body and
  has no body of its own: a table is an object with the Rigidbody and five
  children with Colliders, and tips as one thing. The parts take the body's
  friction, restitution and layer (its own Collider's, or the defaults when
  it has none), and a touch or a ray that meets a part names the body's
  object. Below an object with no Rigidbody, each Collider is its own static.
- **A hull or a mesh.** `"shape": "convexHull"` is the hull of a mesh's
  corners and `"mesh"` its triangles, of the Collider's own `"mesh"` (a file
  of the project's, for a simpler shape than what is drawn) or, when it names
  none, the MeshRenderer's, a file's or one the game made. In the mesh's own
  space, times `size`, times the scale. Triangles are for what nothing moves
  and for a kinematic body; a dynamic body asked to be its mesh is its hull.
  Until the file is read it collides as nothing. A triangle is met from its
  front, the side its corners run counter-clockwise on. Cooked once a
  process for each mesh (`PhysicsWorld.cpp`), on the main thread, the first
  time a body needs it. A part of a compound body is one of the four simple
  shapes: a hull or a mesh there collides as its box.
- **A heightfield.** `"shape": "heightfield"` is the ground of the samples of
  the heightfield a game gave the object (`SceneService::SetHeightfield`): two
  triangles a square of samples, where the heightfield says it is, whatever
  the Transform; nothing until the game has given one. What the game writes
  into the samples (`WriteSamples`) is taken in by its rectangle at the next
  step, and what rested there is woken. It is the samples ALONE: not the
  detail, the fine window, the rise or what lies beyond the sides, so where a
  game keeps those the collider is the coarse ground under what is drawn
  (decided 2026-12-05). Rays and casts meet it like any Collider.
- **A trigger.** A Collider with `"isTrigger": true` touches and pushes
  nothing: bodies pass through it, and both it and what enters are told
  (`OnTriggerEnter`, `OnTriggerExit`), never `OnCollision*`. One of the two
  needs a Rigidbody.
- **A fast body.** A Rigidbody's `"collisionDetection": "continuous"` sweeps
  its path each step, so a ball at 100 m/s stops at a 5 cm wall it would
  otherwise pass. For the few bodies that need it.
- **A Joint** holds the object's body (it needs a Rigidbody) to
  `connectedTo`'s, or to the world when it names none: `kind` `"fixed"`,
  `"hinge"`, `"slider"`, `"distance"` or `"ball"`; `anchorX/Y/Z` (the object's space,
  scaled) and `axisX/Y/Z` (0, 1, 0); with `hasLimits`, `minimum` and
  `maximum` (a hinge's degrees, a slider's and a distance's metres);
  `motorSpeed` and `motorForce` for a hinge (degrees a second) and a slider
  (metres a second); a distance joint's `connectedAnchorX/Y/Z`, `spring` and
  `damping`. A `"ball"` is a trailer's hitch: `anchor` is held on the other's
  `connectedAnchor` and the two turn every way about it, with `hasLimits` no
  further than `swingAside` and `swingUp` degrees (45) and twisting about
  `axis` between `minimum` and `maximum`, held against turning by
  `motorForce` newton metres; the two do not meet each other. Made where the
  two stand when the scene is applied, which is its rest (a ball's is the
  two turned alike); made again when the component, or either body, changes. One
  Joint an object: a chain is objects each jointed to the one above.
- **A CharacterController** makes the object a character that walks: an
  upright capsule of its own (as wide as the larger of its X and Z scale, as
  tall as its Y), with no Collider and no Rigidbody (it has neither's body if
  it has them). Its behaviour writes `entity.character->velocityX` and
  `velocityZ` each step; it slides along walls, climbs to `slopeLimit`
  degrees (45) and `stepHeight` metres (0.3), stands on and rides what is
  under it, pushes bodies with `pushForce` newtons (100) and weighs `mass`
  (70) on them, and falls with `useGravity`. A body its push moves (a
  dynamic one lighter than that force holds up, about 10 kg at 100 N) is no
  step to it: it pushes such a body along and does not walk up onto it,
  though it stands on one it comes down on. `isGrounded` and `groundNormal`
  are read; a jump is `velocityY` set while grounded. Other bodies, rays and
  touches meet it as a kinematic capsule, on its own `layer` or on
  `bodyLayer` where that is named: a body whose layer meets `layer` and not
  `bodyLayer` is met by the character and does not meet it, so it shoves the
  character out of its way and is not stopped by it.
  It is moved once a step, after the behaviours and before the solver, by
  what it asks across what it stands on, which stands still for that move,
  and after the solver it is put where the place it stood at on that body
  went and set down on it, so it is carried through a start, a turn and a
  deck that tips without sliding; what it stands on is never the body that
  shoves it. It leaves what it stands on
  only for a `velocityY` written that step, not for the one a pitching deck
  left it with; in the air it keeps the velocity across the ground of what
  it last touched; and standing on ground it can stand on it is not pulled
  down the slope. It is drawn between steps as a
  dynamic body is, its place alone (its turn is the game's). `slopeLimit`
  and `stepHeight` written while it runs are taken where it stands, the
  character not made again. A module moves and reads it by its handle:
  `SceneService::MoveCharacter` (the velocity across the ground, held until
  written again), `LaunchCharacter` (an upward speed, once),
  `SetCharacterClimb` and `ReadCharacter` (`CharacterReading`: where the
  last step left it, the velocity it went by, whether it stands and on what,
  an object or a ground tile, with that ground's velocity, and the moving
  body that came at it fastest in the frame's steps, with how fast).
- **A Vehicle** is on an object with a Rigidbody and a Collider, its chassis,
  and drives along that object's own -Z: `maxEngineTorque` (500 N m),
  `maxBrakeTorque` (1500), `maxSteerAngle` (30 degrees). Its wheels are its
  child objects with a **Wheel** and no Collider: `radius` (0.3), `width`
  (0.2), `suspensionLength` (0.3), `suspensionFrequency` (1.5),
  `suspensionDamping` (0.5), `steers`, `drives` (true). Where a wheel object
  stands under the chassis when the scene is applied is where its suspension
  hangs from; each step the engine places it at the wheel's centre, turned
  as it rolls and steers about its own X. The driven wheels are paired
  across the vehicle into differentials. A behaviour on the chassis writes
  `entity.vehicle->throttle`, `steering`, `brake` and `handbrake` and reads
  `speed`. A wheel is a cylinder cast down from the chassis, so it drives on
  any Collider, a heightfield's samples and a game's ground tiles included.
  What it meets steeper than 80 degrees is no ground of its (a wall, the
  side of a kerb: the chassis' own Colliders meet those), but on a
  heightfield, where a cut in the ground is ground however steep.
  While its vehicle sleeps a wheel is cast four times a second, not at
  every step, and stands between two casts as the last one found it;
  what is written into the ground under the vehicle wakes it. Awake, a
  wheel is cast once in as many of a step's two halves as the vehicle
  at `topSpeed` takes to roll a quarter of its smallest wheel's
  radius, four at the most and every one for most vehicles (a wheel
  of 0.5 m at 16 m/s); between two casts its contact stays on the
  plane the last one found.
  As it is made nothing stops it rolling over; the numbers below do, each as a vehicle always was when the
  scene names none.
  - **Its weight** (the Vehicle): `centerOfMassX/Y/Z`, metres along the
    chassis' own axes from where its Collider and mass put its centre of
    mass (a Y below 0 lowers it), and `inertiaScale` (1), how hard it is to
    turn times what they give. `maxLeanAngle` (180 degrees: none) is the
    furthest it leans or pitches from upright.
  - **Its steering** (the Vehicle): `ackermann` (0), how far each steered
    wheel goes from the one angle the steering asks to its own. At 1 each stands on a circle round one centre,
    on the line of the wheels that do not steer: the inner wheel is turned
    further than the asked angle and the outer less, so neither is dragged
    sideways through a turn. At 0 all turn alike. The asked angle, a share
    of `maxSteerAngle`, is then the one a wheel on the vehicle's middle
    line would have, so the inner wheel passes `maxSteerAngle` at the lock.
    A vehicle whose wheels all steer, or none, turns them alike whatever
    it says.
  - **A bar against roll** (a Wheel): `antiRoll` (0), between this wheel
    and the one across the vehicle from it, as a share of the wheel's own
    spring: at 1 it leans about half as far. The mean of the two wheels'.
    Past 2 or so the wheels hop on rough ground.
  - **A tyre's grip** (a Wheel), against the friction of what it stands on
    (the geometric mean of the two, so ground of friction 1 leaves the
    tyre's own): `gripAlong` (1.2) and `slideAlong` (1.0), at its best and
    once it spins or locks; `gripAcross` (1.2) at `gripAngle` (3 degrees
    between where it points and where it goes) and `slideAcross` (1.0) from
    `slideAngle` (20) on. A game scales a wheel's grip while it runs
    (`SetWheelGrip`, below), which is how the ground's kind reaches a tyre.
  - **Its motor** (the Vehicle). `topSpeed` 0 is the solver's own engine and
    five gears. Above 0 it is the speed, metres a second, it does not pass
    under its own pedal on the level, and the pedal is a PUSH:
    `maxEngineTorque` is then the torque at the driven wheels in all (the
    push in newtons is that over the wheel's radius), full up to
    `fullTorqueTo` (0.5) of the top speed and falling to `torqueAtTopSpeed`
    (0.3) of itself just short of it, then to none; backing tops at
    `reverseSpeed` (0.3) of it. Each driven wheel pushes where it stands,
    the way it points, by no more than its tyre grips with there, and
    nothing in the air. The solver's own engine is not used then: it turns
    a light wheel to its fastest within a step and what reaches the ground
    is the wheel's inertia, not the torque. A vehicle whose drag is more
    than its last push stops short of its top.
  - **What slows it** (the Vehicle): `drag` (0), the share of its speed
    along its own facing lost a second, and `rollingDrag` (0), the metres a
    second squared its wheels lose rolling free. **Its brakes** (a Wheel):
    `brake` (1), the share of `maxBrakeTorque` its brake holds it with, and
    `handBrake` (-1: twice that on a wheel that does not steer and none on
    one that does; 0 or more is its own share).
  - A vehicle is a dynamic body's: while its chassis is kinematic it has
    none, its wheels are the game's to place, and it is made again when the
    chassis is dynamic again.
- **What a game's own C++ gets** (`SceneService.h`, by `SceneObjectHandle`), each the run's world only and false for a
  dead handle:
  - `PlaceBody(handle, position, rotation, velocity, angularVelocity)`: a
    placement, a world read from a save. The Transform and the Rigidbody's
    velocities are written and the body is there before the call returns,
    with no sweep for a kinematic one and nothing pushed on the way, and it
    is not drawn between where it was and where it was put. `ReadBody` is
    the body as the world has it after its last step (position, turn,
    velocities, whether it is awake), not the pose a frame is drawn at
    between two steps, which is what the Transform holds meanwhile.
  - `AddImpulse` (a change of velocity of impulse over mass, at once),
    `AddImpulseAt` (at a point of the world, turning it too) and
    `AddAngularImpulse`, `AddForce` and `AddTorque` (for every step the
    NEXT `Step` takes and none after: given each frame, the push is the
    same at any frame rate; a frame of no step drops them), `WakeBody`,
    `SleepBody` (it stands where it is until something meets it) and
    `SetBodyKinematic`.
  - `DriveVehicle(chassis, throttle, steering, brake, handbrake)`, held
    until written again, as a behaviour's `entity.vehicle` is;
    `SetWheelGrip(wheel, along, across)`, a scale on one wheel's grip, 1
    as made, written as often as a game likes with the vehicle never made
    again; and `ReadVehicle(chassis, reading)`: its speed along and across
    its facing, the number of the vehicle the world holds for it, and each
    wheel's handle, whether it touches and what (an object or a ground
    tile), where and the ground's normal, `ride` (metres its suspension is
    pressed), its slip along (a share of the ground's speed) and across
    (degrees), how fast it turns and how far it is steered.
  - A Rigidbody's `isKinematic` changed, by that call or any other write,
    keeps the same body where Jolt allows it, with its joints and touches,
    and is made again where it does not (a shape of a mesh's triangles, a
    body frozen on every axis).
  - `Raycast`, `SphereCast`, `BoxCast`, `OverlapSphere`, `OverlapBox`: a
    behaviour's questions, answered with a `BodyHit` (the object's handle or
    the ground tile's, the distance, the point, the normal), among the
    layers of a mask (`LayerMask(name)`) and with one handle's body left
    out. Against the bodies where the last step or sync left them: an object
    made this frame has no body yet.
  - `TouchesBegun()`, read after `SceneGame::Update`: the pairs that began
    touching in that frame's steps, each once, as two handles (or a handle
    and a ground tile), the point, the direction from the first towards the
    second, the speed they closed at and whether one is a trigger. Empty
    for a frame of no step.
  - `HoldBodies(true)`: the game's own menu over its world. While held,
    `Step` moves no body, runs no behaviour and takes no time into its
    fixed steps, so nothing is owed when they are let go; the clips advance
    and the frames are drawn where the bodies stood. `get_state`'s
    `game.physics.held` says so. Held until the game lets go.
- **Ground tiles** (`SceneService::AddGroundTile`, `WriteGroundTile`,
  `WriteGroundTiles`, `RemoveGroundTile`, by `GroundTileHandle`): a still ground of a game's own
  heights that is no object and is not drawn. `samplesX` by `samplesZ`
  16-bit samples at their own spacing and origin over a `lowest` and a
  `range`, with a friction, a restitution and a layer; made and let go while
  the game runs, tens at a time; a rectangle written again wakes what rested
  there. The engine keeps a copy of the samples, so a write hands over the
  rectangle alone, and of it only the squares of 16 samples in which a
  sample differs from the copy reach the physics world, a run of them
  along a row at a time: a write that changes none is nothing, and wakes
  nothing. `WriteGroundTiles` takes a frame's writes at once (each with its
  tile's whole grid, which it reads before it returns), and the tiles'
  shapes are written side by side on the physics world's threads, most of
  a write's cost; a game that writes many tiles a frame hands them over
  so. Bodies, characters, wheels, rays, casts and overlaps meet
  a tile like any Collider, and a hit or a touch names the tile. Tiles of one
  layer, friction and restitution are ONE still body of Jolt's, each a shape
  of it, made with Jolt's enhanced removal of internal edges: where two
  tiles share a row of samples a box slides and a ball rolls across as over
  one ground (two bodies side by side trip it on the second one's border),
  and a touch with that ground begins once, whichever tile it goes on to.
  Two tiles keep a shared sample each in its own blocks, a part of a
  millimetre apart on a steep ground, so to that removal two vertices
  within 2 mm are one (`kSharedVertexMetres`; Jolt's own is 0.1 mm, at
  which a ball sliding fast down a dune was knocked up at a tile's edge). A
  write to one tile costs every awake body resting on that ground its kept
  contacts for a step. A tile dies with every `ApplyScene`, as a handle
  does. A behaviour is not told of a touch with a tile (it has no name).
  `game.physics.groundTiles` counts them.

## Parents

A Transform may name a `"parent"` (decided 2026-11-07): its
numbers are then in the parent's space, as Unity's local ones, and the object
moves, turns and grows with its parent. An entity's `TransformComponent` is
always the WORLD's — what the renderer, the solver, rays and the editor read —
and a child's own Transform is its `ParentComponent::local`, from which
`SceneService::PlaceChildren` works the world one out (`TransformHierarchy.h`,
Unity's lossy scale), for every child when a scene is applied and, after
that, only for what hangs below what was written or moved (a physics step
places children under the bodies it moved and nowhere else, E98); `IGame::ReadTransform`/`WriteTransform` are the world's
(the gizmo, `/objects`), `ReadLocalTransform`/`WriteLocalTransform` the object's
own (the Inspector), a behaviour's `entity.transform` its own and `entity.world`
the world's. Deleting or duplicating an object takes its children with it;
`set_parent` and a Hierarchy row dragged onto another reparent, keeping the
world place.

## Behaviour fields

A Behaviour may carry `"fields"`: named JSON values that are the game's own data
(a road's points), kept and saved as written, edited in the inspector as
numbers, switches and text, a list shown by its size (`BehaviourField`).

## Generated meshes

A MeshRenderer whose mesh is `"generated"` is drawn, shadowed, outlined and
picked (by its triangles) by the mesh its game made for it
(`SceneService::SetGeneratedMesh`, `GeneratedMesh.h`: sections, each in its own
colour times the entity's, or in one of the mesh's `materials`, a `MeshMaterial`
as a glTF part's, laid on by the entity's tiling), kept by
name across `ApplyScene` and never saved (M2); one handed over again unchanged
keeps the one before and its version, so nothing that draws it makes it again.

## Shared meshes

A mesh named `"generated:<name>"` is one its game made once for many objects
(`SceneService::SetSharedMesh`, as Unity's objects share a Mesh), carried by each object that names it as if it were its
own.

## Levels of detail and drawing together

A MeshRenderer may name `"lods"` (coarser meshes from a distance on,
`MeshLod.h`), a `"drawDistance"` and `"castsShadows"`, raster only; one
that does not cast shadows neither the sun's light nor a lamp's, and a
lamp's shadow map is drawn again only when something that casts moves
in its reach. Objects
whose MeshRenderers differ in nothing but their colour, opaque, with no mesh of
their own and no ground layer, are drawn together when there are two or more
(the renderer's `PlaceObjects`): culled a pass at a time and drawn in one
instanced call as a batch's copies are, each colour its copy's tint; any other
object is drawn alone, as before (`get_state`'s `game.render.objects` says how
the last raster frame drew them).

A MeshRenderer may also name a `"shadowMesh"`: a mesh
file the sun's cascades and the lamps' shadow maps draw in place of its own
mesh, which the picture still draws. A level by distance is chosen by the
camera for the colour pass and the shadow passes alike, so it does nothing
for a dense mesh the camera stands beside, a building or a prop of a
million triangles; a coarse copy of it, geometry only and laid just inside
its surface, casts the same shadow. It stands in for the object's own mesh
alone (one of its `lods` casts itself), is cast whole and opaque, and until
it is read, or where the project has no such file, the mesh casts its own.

## Ground layers

A game may lay a layer it takes away on an object's ground
(`SceneService::SetGroundLayer`, `GroundLayer.h`): a grid of
byte thicknesses in chunks over the world's X and Z, each chunk Full, Bare or
Partial, and whole or bare past the grid as its spec says; every Partial chunk
keeps a coarse coverage, and only the `residentChunks` nearest the camera keep
their texels (`FocusOn`, the renderer's each frame), a chunk that comes near
being asked of the game again (`TakeWantedChunks`), and far ground is read from
the coverage alone (E3c); writes more than a coverage cell apart in a chunk
reach the GPU as rectangles of their own (E3d); drawn by the object program on
the MeshRenderer's faces that look up — so the sun, its shadows, the air and the
exposure light it as they light the mesh, its edge cut at half a pixel and lit
as a lip (`lip: false` for ground that draws its own edge), its wind ripples
(`ripple*`, E16, drawn anew by E48: winding, forking and breaking off, round
crests over narrow troughs, `rippleVariety` and `ripplePatchMetres` dense in
some places, sparse or calm in others, `rippleRelief` the fill light taken from
their troughs, `rippleHighlight` the share of their turn toward the sun that
lights them) lit by their slope, its own light (E34: `slopeLight`, how much the
turn of its shape toward or from the sun counts, softer below 1, and
`shadeSlopeLight` its turn from the sun apart, E39; `diffuseRoughness`, its
matte light a rough one's, brighter with the sun behind the eye and darker
toward it; `sheen`, the sun's glare across it; `glitter*`, its grains'
glints; `glow*`, the sun through its crests, a cut's rim and, by `glowRipples`,
its large ripples' edges, seen looking toward the sun and by day; `shadeSky`
over `shadeSkyMetres` and `shadeRipples`, form in the layer's shade, the open
sky's light on what stands out and its large ripples, level ground and what
the sun reaches as they were), its detail at every distance (E36:
`largeRipple*`, a second set of ripples seen farther, `largeRippleCalm` how
calm it lies, at 1 long even lines and toward 0 winding as the first set (E106),
and `largeRippleFar*` how far off it is handed to its tone, so a view from
above is not a field of stripes (E110); `smoothSlopeDegrees`, slip
faces smooth, over `smoothSlopeFadeDegrees`, E48, and only those turned
down the wind with `smoothLeeDegrees`, E62; `patch*`, `streak*` and
`floor*`, its colour in patches, in streaks along the wind and on the floor
between dunes), the edge of a shadow that falls on it painted (`shadowEdge*`: its
hue up to an amount toward a colour's where the light gives way to the shadow of
what stands or of a dune, and a share of that on under the shadow's middle, no
ripple's and no cloud's, by day), its small ripples
given back what its scarps (E93) take from them
as the game says (E110: `GroundLayer::SetSmallRippleLift`, as a sun goes
down), wet as the game says (E45: `GroundLayer::SetWetness` each frame,
its colour toward `wetColor` and matte where it is wet, laid out as drops'
stains `dropMetres` wide or as its ripples' crests drying first), dry to the eye
(E54: `grainRelief`, a roughness at the size of a pixel wherever it is seen
from, lit, its lattice doubling with the ground a pixel spans, fading out on a
heightfield's fine ground read exactly from 35 degrees, none by 45 (E58's
E7b; the spread reading farther off keeps it), and `speckle`,
its colour's tooth on the same lattices, both out to `speckleReachMetres`;
`rippleCrispness`, the ripples' crests edges and not round; `markRelief`, a
mark's loose sand in lumps `markReliefMetres` across), its grains in the
world (E62c: `worldGrainMetres` across, `worldGrainRelief`, `worldGrainVariety`
their tones), dark specks on it (E64a: one at most in each square
`stoneSpacingMetres` a side, the largest `stoneMetres` across, `stoneBare`
of the ground with none, none on a mark) and pebbles (E64b: in seven squares
of ten `pebbleSpacingMetres` a side, the longest `pebbleMetres`, lit as domes
with a shadow), crumbs of it on the bare ground beside its edge (E106: in squares
`crumbSpacingMetres` a side, `crumbAmount` of them holding one right at the edge
and fewer out to about two texels from it, or strewn out to `crumbReachMetres`
from it, thinner and smaller farther out (E109), the largest `crumbMetres`
across, the layer's own stuff lit as domes with a shadow, fading out under two
and a half pixels across), a road on the ground under it (E81: a straight band of asphalt
`roadHalfWidthMetres` to either side of a line through `roadPoint` along
`roadDegrees`, with a painted line along each side and a dashed one down its
middle, worn by `roadWear` and cracked over `roadCracks` of its length, each
crack holding a line of the layer, and a surface the sun lights and shades,
its stones, grooves, raised paint and edge slopes in its normal, `roadRelief`
times, and from `roadFarDustMetres` off to twice that drawn `roadFarDust` of
the way toward its dust's colour, `roadFarDustColor`, under its paint, a road
under fine dust paler from afar, E111; none at 0), flowing where the game
says it slides (E56: `GroundLayer::SetFlow` each frame, spots on the ground and
the seconds; within them, on faces from `flowFromDegrees`, its grain, its glints
and streaks along the way, `flowStreak`, run down the ground's broad slope at
`flowSpeedMetres` a second in turns of `flowPeriodSeconds`, its lumps gone),
and, for a layer that is what the ground is made of (`coversSides`, E19d), on
its faces too steep for it as well, above `sidesFromMetres`, its grain read
across each face, and, for one that stands on level ground
(`standsOnLevelGround`, E52), on all of the ground drawn above that, by its
height and not its texels, so a bank is the layer's down to its foot and the
bare ground, lit level, does not climb to meet it; and such a layer's edge may
be round, with a lip (E57: `lipMetres`; near the camera the edge is read off
the layer's own texels by a cubic B-spline, cut at half, their stairs along a
slant made lines first, `GroundLayerStraight`, and a lone texel a round hole;
a heightfield's finest points under it are drawn to that edge in the picture
and in the sun's depth pass alike, `GroundLayerGlsl`; the lip is the layer
rounded down to the bare ground over that width, `depthMetres` high, lit by
its slope within `lipShade` and three tenths of the layer beside it, its foot
with `lipCrease` less of the fill light, the bare ground beside it in its
shade, `edgeShade`, and in its shadow from the sun, `lipShadow`) — kept by name across
`ApplyScene` as a generated mesh is, never saved, written by the game from its
own data into the `GroundLayer` it keeps, and raster only. It may have marks
(E19b): where the ground was disturbed, a grid of its own finer than its texels
(`markTexelsPerChunkSide`) kept for the `residentMarkChunks` nearest the camera
(`TakeWantedMarkChunks`, `WriteMarks`, `ClearMarks`), read between their centres
and cut at half, drawn as fresh sand — no ripples, `markShade` darker, its grain
calmer — and faded out before `MarkReachMetres`; a mark, read between their
centres before it is cut, may say how far the ground changed there (E119:
`markFullMetres` at 255), and the layer is then drawn under a dry crust
`deepCrustMetres` thick in a colour of its own beneath, `deepColor` taken up
to `deepAmount` over `deepFadeMetres`, on its steep faces too, none where it
is wet, going on to `deeperColor` the deeper the ground was dug, whole
`deeperMetres` down (where the game writes how deep, `WriteMarkDepths`, up to
`markDepthMetres`), all of it drying away with the marks (`hasFreshMarks`: the
game writes how much of each is fresh, `WriteFreshMarks`, and the colour
beneath and `markShade` are drawn by that alone, so ground cut long ago has the
layer's own colour again and ground cut anew stands out on it), and with its
strata: the layers the wind laid it in, `strataMetres`
thick and up to `strataAmount` lighter or darker, told by the height in the
world and bent `strataBendMetres`, ruled across a cut's steep faces and
`strataLevelShare` as strong where it is level; the bare floor under it may stand in relief (E123: `floorReliefMetres`
deep at most, its height the blue of the floor's metal-roughness map, 1 a
stone's top at the floor's level): the eye's ray marched through it near the
camera, out to `floorReliefReachMetres`, the sun's from where it met it
(`floorReliefShadow`), and the fill taken by its depth (`floorReliefOcclusion`), and where
a pixel spans more of the floor than a joint is wide, its mean over the pixel in place of the ray's;
that floor's stones may each be their own and the layer may have left some of
itself on it (E125: the floor's image laid in `floorStones` stones a tile with
a `floorCornerStone` at each one's corner, each stone told by where it lies in
the world, its tone by `floorStoneTone` and its height by `floorStoneSink`, a
few `floorNewStones` paler, the floor paler or deeper in patches
`floorPatchMetres` wide by `floorPatchTone`; and in `floorLeftColor`,
`floorLeftInJoints` of the joints still holding the layer up to
`floorLeftLevel` of the relief, and `floorLeftDust` of it over the stones, in
drifts `floorLeftMetres` wide; and E125 c: `floorSpecialKinds` special stones
its image holds along a row from stone `floorSpecialColumn` of row
`floorSpecialRow`, each shown on `floorSpecialStones` of the stones, picked by
their place);
that floor may be polished (`floorPolish`, 0 none, 1 a sealed stone's, to 3): each clean stone's top
reflects the sky and the ground round it out of the world's cube by Fresnel's
share, and, `floorMirror` of it, what stands on it and round it as the picture
holds it (the "floor mirror" pass, `SceneRendererFloorMirror.cpp`, half the
picture's size, the floor taken level), blurred by `floorPolishRoughness`, the
stones differing in both and leaning a little by `floorPolishVariety` so it is no
glass; joints, what the layer left and its dust are matte; `floorSkyTint` is how
much of the sky's colour the bare floor takes, in its polish and in the shade;
none of the polish where the player's quality has no ground detail;
and its marks may be pressed
(E19e): a second byte a mark, how deep the ground is pressed there (255 at
`pressedMarkMetres`), written as the marks are (`WritePressedMarks`,
`ClearPressedMarks`), read between their centres and not cut, the depth's slope
lighting the groove a tyre left, its floor smooth and up to `pressedMarkShade`
darker, the ground not lowered. It may have one outline (E114): a rectangle
with round corners, or a circle, drawn on the ground as one line however fine,
with a dark edge and a light inside it, where a tool will touch it
(`GroundOutlineSpec`, `GroundLayer::SetOutline`, said again as it moves). It may
have lines (E55): painted on all of its
object's ground, the layer and the bare ground alike, between the cells of a
grid of their own (`GroundLinesSpec`, `GroundLayer::SetLines`), each cell two
bytes the game writes (`SetLineCell`: how strongly its edges are drawn, an edge
as strongly as the stronger of the two cells it parts, and how strongly it is
filled), dashed as many whole dashes as fit an edge (`roundDashes`, capsules), a
dot at each corner, lit as the ground is or by their own light (`glow`,
`brightness`), blurred over `softMetres` (a dark one a soft shadow laid under
something that stands over the ground), faded out on a face steeper than 53
degrees, gone at 70; only the `LineWindowCells` (16) a side round the camera are
drawn, handed to the object program as uniforms, since every texture unit it has
is taken, and raster only.

The layer's LOOK is a component of the object it lies on, `GroundLayer`: `GroundLayerSpec` is a `GroundLayerLook`, every
field of how it looks (its colour, ripples, light, colours by height and in
shade, grain, stones, marks' shade, lip, road paint, wetness and flow), and the
layout a game's own data decides (its grid, what is resident, what lies past
it, `rippleWind`, `depthMetres`, `sidesFromMetres`, `pressedMarkMetres` and the
road's line). The component names only the look, each field by its name in
`GroundLayerLookFields` (the parser's and the Inspector's one list), written only where it is not the default, a colour as `"#rrggbb"` when
its channels are bytes and as `[r, g, b]` when not. An object with it has its
layer in that look whatever look a game's `SetGroundLayer` spec carries; with
no layer a game laid, the engine lays one with a default layout, whole
everywhere, which goes with the component (`SceneService::PutGroundLayerLook`).
A changed look is put on the layer in place (`GroundLayer::SetLook`), its
texels, marks, lines, wetness and flow kept; one that turns its round edge on
or off has the renderer's copy made again (`CopyVersion`). The Inspector shows
it as a card of 124 rows in 15 groups (`ComponentField::group`), Basic open and
the rest folded until clicked, and a look `GroundLayer::Problem` refuses is not
written (`SceneService::GroundLayerLookProblem`), logged once for as long as the
same reason holds. A number's own bounds are its row's range
(`GroundLayerLookField::least`, `most`, `isAboveLeast`, onto
`ComponentField`'s): the Inspector writes no typed number outside it, its box
taking the accent's border and saying the range ("0 to 1", "over 0"), get_object
answers it as `range`, and set_component_field refuses a value outside it,
saying it. What bounds one field by another (a dash no longer than its period)
`Problem` still says. Raster only, as the layer is.

## Decals

A `Decal` is a picture painted on a surface: a stamp on a floor, an arrow, a
number on a wall. It lies in its object's own XY plane as a sprite does,
spanning twice the scale's x by twice its y and seen from its own +Z (on a
floor, turned -90 about X), and its fields are:

- `image`: an image file of the project's, painted where its alpha says, its
  colour kept under the alpha's 0 too so no dark rim shows; empty paints the
  whole rectangle.
- `color` (times the image), `opacity`, `roughness` (the paint's own, 0.9).
- `wear`: how much is worn off in spots, 0 new to 1 mostly gone.
- `reach`: how far before and behind its plane a surface is painted, in metres
  (0.05). A floor that is not level wants more.
- `surface`: the one thing it is on, an object by its name or, empty, the
  ground (every Heightfield). Whatever else is there, feet on a painted floor
  or a crate against a painted wall, is not painted.
- `order`: where two lie over each other the higher is on top.

It is not drawn over the picture: it is the surface's own colour there, mixed
in before the surface is lit (`SceneDecals.h`). So the sun's shadow, a lamp,
the night, a floor's relief, joints and polish are on it as on the rest of the
surface; a ground layer lies over it and bares it as it is taken away; and it
stops at the surface's own edge, with none on a face turned from it.

As many as a scene likes: a map of the ground round the camera, 256 m each
way in cells of two metres, says which lie over a point (sixteen a cell at
most, the 255 nearest in all). Their images are layers of one array: give them
one square size, a power of two and with alpha, and they stay compressed there;
any others are drawn to one size of 1024 at most. Raster and the Game and Scene
views alone: none in a traced picture, a camera's feed or a reflection. A mesh
painted on is drawn by itself and not with others like it.

A game makes them in its run as any object (`SpawnObject` with an `EntitySpec`'s
`decal`) and writes one whole with `SceneService::WriteDecal`.
`set_raster_debug {"decals": false}` leaves them out, and `get_state`'s
`game.render.decals` counts them.

## Heightfields

A game may give an object ground that rises and falls
(`SceneService::SetHeightfield`, `Heightfield.h`): 16-bit
heights over the world's X and Z, drawn in place of the object's mesh in its
material and under its ground layer, after every other opaque draw so what
stands on it hides it before it is shaded (E5c), as CDLOD (one grid laid
instanced over squares that grow with the distance, its points read from an R16
texture in the vertex shader and slid onto the next level's, so no seam opens;
`HeightfieldGlsl`, shared with the sun's depth program, so it casts the ground
drawn), its normal worked out where it is lit, culled a node at a time in every
pass, picked where its ground is, kept by name and never saved, and raster only
(a traced frame has nothing there). It may have detail (E19a): chunks of finer
samples, each over a finest node, which the game writes for the
`residentDetailChunks` nearest the camera (`FocusOn`, `TakeWantedDetailChunks`,
`WriteDetail`, as a ground layer's texels); near the camera it is drawn by
levels finer than its samples, down to the detail's own spacing, every point of
the finest on a detail sample, the heights between the samples by Catmull-Rom
and the ground lit a pixel at a time from the rises baked beside each sample
(E22), a level coarser than the detail reading its heights spread over a quad
either way, so a wall across its grid is a slope and not a zigzag (E49), each of
the sun's cascades at the levels the picture draws the ground it shadows (E19c),
and every changed rectangle is sent apart (`TakeChanges`). With detail it may
have a fine window (E58, `fineWindowSamples`): a square of samples a quarter of
a detail sample across, kept round the camera and laid over the world as a
torus, so that no sample moves when the window follows the camera a square of
64 samples at a time (the renderer's `FocusOn` each frame; a game places it
itself only at a jump, `FocusFineOn`). The game writes it a detail sample at a
time, sixteen heights and a share, how much of that detail sample is drawn from
them (`WriteFine`; `TakeWantedFine` hands out the squares that came in,
`ForgetFine` lets ground go). Where a share is given the ground is the fine
samples', smoothed by a cubic B-spline and drawn with a bank (`SetBank`,
`HeightfieldBank`: the floor at or under the bank's foot, a crease there and a
round shoulder up to its top), once the sample and every detail sample within
two of it are written; a fine sample past the heightfield's side is the nearest
one on it, the edge's beyond, as the detail's are. `HeightAt` answers that
ground, and what a write changes is noted a square at a time
(`TakeFineChanges`) and baked into a texture's texels and their levels
(`BakeFine`, in `HeightfieldFine.cpp`, optimised in every build), which the
renderer keeps in one mipmapped texture laid over the world as the window is,
sending what changed each raster frame. A tile of 40 fine samples a side that
holds a share, within `fineReachMetres` of the camera and in its view, is drawn
as a node of its own, a fine sample a quad, in a sixteenth's place of the node
of the detail's own level, the `mostFineNodes` nearest (`SetFineNodes` tunes
both), in the picture and in the sun's first cascade; where the share ends,
past that reach and beside a tile that is no such node its points give way to
the detail's own, so no seam opens (`set_raster_debug`'s `heightfieldFine` off
draws it from its detail as before). A pixel reads the window's spread: how
much of it is drawn from the fine samples and how much of that stands over the
bank's foot, a mean over what the pixel spans, out to the window's rim; a
ground layer that stands on level ground is cut by that in place of its own
texels, so a groove thinner than a pixel is its share of one and fades into the
detail's picture toward the rim. Where a fine sample is wider than a pixel the
pixel reads the sixteen samples round it, the fine ground's own height and slope
banked, and where a bank is near follows its view ray to that ground (eight
steps, three halvings; `set_raster_debug`'s `heightfieldFineMarch` off reads it
from where the mesh is), and a layer is cut there by the height it meets,
within half a pixel; where that reading fades into the spread, the two are read
at one place, where a ray falling the more steeply from the mesh as the spread
weighs more meets the ground, from where the view ray meets it to straight under
the mesh, so a groove is drawn once, and its far bank as a bank. Under a layer
that stands on level ground a
bank is the layer's lip to the light, held to the sand beside it as the bank's
`faceShade` and `faceGain` say; and wherever the fine ground read so stands
steeper than 35 degrees, a layer on it is smooth: its grain's relief and its
ripples, which a bank that is its lip would keep, fade from there and are
gone by 45. There too fine ground is in its own shadow,
twelve steps over its banked heights toward the sun, out to five samples (12 cm
for 2.5 cm samples), as much of the sun as the bank's `shadow` takes, and
taken with the cascades' by the lesser and dimmed by a cloud's shadow as the
rest is; a face turned from the sun is left as its layer holds it.

## Weather on the screen

A game lays weather on the screen itself, as if it were seen through a pane, by
handing the world a `ScreenWeather` each frame (`SceneService::SetScreenWeather`):
a run's own, never the scene's file, and gone with the world. `mist` is a light
mist all round the frame that running drops wipe clear in streaks; `sand` a veil
of blown sand at the sides and the bottom, `strikes` how many of its fine
grains fly at the screen and glance off it. It is drawn over the finished Game view and under
the UI layer (`SceneRendererScreenWeather.cpp`, the "screen weather" pass), in
the bands along the edges alone, so the middle stays clear; a frame with none of
it does nothing. Its colours are the screen's own and its clock the game's.
Raster only; `set_raster_debug`'s `screenWeather` leaves it out.

## A line round an object

A game points out an object (the thing a key would take up) by writing an
`OutlineComponent` on it (`SceneService::WriteOutline`, taken off by
`ClearOutline`): a run's own, never the scene's file. The renderer draws a line
round what is seen of its mesh over the finished Game view and under the UI
layer (`SceneRendererOutlines.cpp`), in the colour as the screen shows it, with
a soft dark edge beyond it, widths in points of a view 1,080 high. The ground
at its foot does not hide the line; what stands in front of it by more than
`inFrontMetres` does. Its own mesh alone, not its children's; raster only.

Objects written with the same `group` have one line round all of them together
and none where their parts meet. `isInWorld` draws the line into the world, as
a dark edge of the thing itself: before what is seen through, the dust, the
glow and the curve, its colour a matt surface's in the sky's light.
`mostMetres` is the widest it is in the world, so far off it thins and fades.
Where two of the world's groups meet one line is drawn: on the farther of the
two, and where they are as near as one another on that of the lower `group`.
An object of no opacity is outlined and not drawn: one laid over a part of
another's mesh takes that part for its own group.

## Waves of colour

A game makes what stands on a square of the ground more richly coloured for a
moment (`SceneService::SetColorWaves`, each a `ColorWave`): richest at the
wave's `front`, as it was again at its `back`, both so many metres out from the
square's middle, which the game moves on each frame. It is drawn in the frame's
last pass (`SceneRendererPost.cpp`) by where each pixel stands in the world, so
a sprite, a text and the UI layer, which are laid over that, never have it.
Only a colour's distance from the grey it is as light as grows, as far as the
screen can show: nothing is lighter for it, so no wave is a flash. Up to
`MostColorWaves` at once, in either view, gone with the world; raster only.

## Particles

Nothing is drawn that is not an object's component (decided
2026-11-07): the instance and puff batches a game once drew with, no objects,
are gone (M5, module ABI 117). Many of a thing a game derives from its own data
are objects of the run's world written by handle, which the renderer draws
together when alike (above), and a mass effect is ONE object with a
ParticleSystem (`Particles.h`): a mode, `"mesh"` (each
particle a copy of the MeshRenderer its entry names, a file or a
`"generated:<name>"`, culled a pass at a time and drawn in one instanced call a
level, a copy drawn with a coarser mesh past each of its `lods` and not at all
past its `drawDistance`, opaque) or `"puff"` (round, soft puffs facing the
camera, each a position, radius, colour and opacity, lit by the sun (its shadow
and a cloud's looked up at each centre) and the fill, seen through the air and
the haze, faded where they meet what is drawn behind them over `softMetres` (a
copy of the frame's depth), brighter toward the sun by `sunGlow`, drawn after
what is seen through, back to front; one given a `stretch`
is a streak along it, as rain is, round at its ends and no thinner than about a
pixel, as much fainter as it was drawn wider, E45; a `"crisp"` system's are 2D
sprites, whole to their edges and cut there over about a pixel, lit by their own
light by `"glow"`, `"brightness"` times level ground's in the sun, and a
`"flat"` one's lie flat instead of facing the camera, a streak along the ground
under its line and a round one level, E55; a `"solid"` one's are bits of the
ground and not dust in the air, lit by the sun's light whole and the fill's in
the scene's shade colour, as a surface is, E56, and, when not `"flat"`, in a
GroundLayer's own shade and night where one is drawn; a `"seenThroughMetres"` one's are
drawn whole through what stands no farther in front of them than that, a mark on
the ground a tool lying on it must not hide, E60; a `"dustShade"` one's (0 to
0.98) take that much of the sun's light, through a whole puff's middle, from the
ground, from what stands in them and from each other, `DustShadow`, and within
`"nearMetres"` of the camera they fade away, E121; an `"image"` one's are that
picture of the project's over each puff's square in place of the soft dot, its
alpha the shape and its colour times the puff's, cut into `"imageColumns"` by
`"imageRows"` cells as a flipbook whose cell each particle's `frame` names, left
to right and top to bottom, the fraction blending into the next, and none drawn
until the picture is in; a `"litAcross"` one's round puffs are lit as a ball
is, brighter on the side toward the sun and each lamp;
a `"litSixWays"` one's picture is twice as wide and holds the light that
reaches the eye from six ways, which the sun, the sky, the ground and each lamp
light it by, and each puff may be `turn`ed; every puff is lit by the sky from
above and the ground's bounce from below, in the scene's shade colour, E115;
an `"ofGround"` one's are dust off the ground, in the hue of its GroundLayer's
own shade out of the sun and of its night, as bright as they were) or `"veil"`
(sand blown off a crest: a volume along the crest's line, marched a ray at a
time, one soft cloth that leaves the brink thin, swells in broad folds and ends
in rounded tongues down the wind, paler above than under; `peelMetres` before
the brink it is a skin in strips that slides up over the ground, `skinColor`,
close to the ground's own, and `grain` of
its thin edges are grains, each a pixel or two wide and long down the wind; its
look a
`"veil": {...}` in the entry, VeilLookFields' names, with the system's
`sunGlow`, `ofGround` (by night it is then lit as level ground is, or it stood
out of the dark sand) and `nearMetres`; where the crest runs, and how hard each place of it
blows, the game writes every frame as the set's `veils`, `veilWay` and
`veilSeconds`),
a `"space"`, `"world"` or
`"local"` (the object's, moving with it), and a `drawDistance`, saved; and its
particles, a `ParticleSet` the game writes through
`SceneService::Particles(handle)`, never saved and gone with the object. The
object is listed, picked and outlined by the box round its particles, and
inspected (its mode and how many there are); its particles are not objects, and
raster only; `get_state`'s `game.render.particles` counts the systems, mesh
particles and puffs the last raster frame drew, and the streaks among the puffs.
A puff system with a `"motion"` (E116, `ParticleMotion`, its fields folded in
the Inspector in groups) has its puffs moved by the engine each frame of a run:
the game throws them (`SceneService::EmitParticles` with a `ParticleThrow`:
where, along what, which way, carried how fast, how many, how hard, how large),
or the system throws so many a second at its object, and they grow, rise,
drift on the wind the game sets (`SetParticleWind`), swirl, turn, cross their
flipbook and fade as its numbers say; `ClearParticles` empties it. Selected
in a stopped Scene view it shows itself moving, so its numbers are set by what
they do and saved with the scene. Two more (E121): `longer` draws each puff as a ball
drawn long along the way it was thrown, as wide as it is from every side and
still lit from six ways, where a streak is a line; and `books` of `bookFrames`
cells each cut the flipbook into several lumps, a puff keeping to one.

## Animators and joints

An Animator names the clip of its MeshRenderer's
rigged `.glb`/`.gltf` the object plays, its `speed` and whether it `loop`s,
saved; a game plays one by handle (`SceneService::PlayClip` with a `ClipPlay`
fade, speed and loop, `SetClipSpeed`, `SetClipLooping`, `ReadAnimator`, and
`ReadJoint`, a joint's world transform for a prop in a hand), the run's world
only; `play_clip` and `read_animator` are its commands, `get_state`'s
`game.render.animation` counts the posed objects, their joints and the vertices
skinned and prices posing and skinning, and `set_raster_debug`'s `skinning`
draws every rigged mesh at rest and `checkSkinning` reads a pose back from the
GPU against the CPU's skin. Over the clip a game holds and writes joints by
handle: `SceneService::ReachJoint` holds an end
joint (a hand) on a point in the world by a two-bone solve of its parent and
grandparent (`JointReach`: the target, a pole the elbow bends toward, the hand's
world turn, a weight; `Animation::ReachTwoBone`), `WriteJoint` writes a joint's
turn (in place of the clip's or added after it), its scale (0 hides what hangs
from it) and the colour of what it carries itself (`JointWrite`: a tube coloured
where something goes through it), `ClearJoints` lets go; kept in the object's
`AnimatorState` by name, the run's world only, solved whenever the pose is
worked out against where the object is then (writes, then reaches); a
behaviour's through `entity.animator->reaches` and `->writes`; `reach_joint`,
`write_joint` and `clear_joints` are their commands, `read_animator` lists them,
and `game.render.animation` counts them.

A joint hangs on a spring by handle too, so that what it carries comes after the
rest (a belly, a moustache, a hose): `SceneService::SpringJoint` takes a
`JointSpring` (`Animation.h`: its swings a second, its damping, how much of the
motion it feels, how far it ever goes along each of the joint's own axes, and a
tip when the joint is turned and not moved), `ClearSprings` lets go, which
`ClearJoints` does not. It rests where the clip, the writes and the reaches have
the joint and is swung by the joint's own motion in the world, solved whole over
a frame however long that is; a limp figure's hang still. What hangs off it goes
with it, but for a joint a reach holds, which stays where it is held, so that a
hose swings between its two ends. The run's world only;
`spring_joint` is its command, and `read_animator` lists them with how far each
is out.

A figure goes limp by handle too (`Ragdoll.h`): `SceneService::StartRagdoll`
takes a `RagdollSpec`, the figure's limbs by its rig's joints (each a capsule
along its bone, its weight, and a ball or a hinge on the limb above with how far
it turns, in the mesh's own metres and axes at rest), and a `RagdollThrow`, how
it sets out; from the pose it is drawn in, each limb is then a body of the
physics world's and the figure is drawn as they lie. They are met on the spec's
layer, named by a cast and a touch as the figure, and no match for what weighs
more than all of them: a vehicle that runs into a limp figure, or over it, is
neither slowed nor lifted. `ReadRagdoll` says where its root is, how fast it goes
and whether it still moves, `PushRagdoll` changes its speed, and `StopRagdoll`
takes the bodies away and leaves it in the pose it lay in, which the next
`PlayClip` crosses over from: put the object where it gets up, stop it, play the
clip. The run's world only; `physics_selftest` throws one.

## Pictures a game makes

A game that works a picture out itself while it runs (a map, a graph, a film
of its own) hands its pixels to `AssetService::SetMadePicture` under a name
that begins `"made:"`, and a SpriteRenderer's `"sprite"` or a MeshRenderer's
`"texture"` shows it by that name, as a camera's feed is shown by its own. It
is uploaded whole at each call and kept until it is given others or the
project closes; until the first call the name is no picture.

## Camera feeds

A Camera with a `"feedWidth"` and a `"feedHeight"` above zero (pixels, each at
most 2048, `World::MaximumCameraFeedSide`) draws a picture of its own every
frame, apart from the Game view's, which is still the first Camera's of the
scene file: a security camera's monitor, a mirror, a scope. The picture is a
texture under the name `"camera:<the Camera's object's name>"`, and whatever
names a picture shows it by that name: a SpriteRenderer's `"sprite"`, a
MeshRenderer's `"texture"`. Its rows are laid as a loaded image's, so UVs and
sprites show it the way up they show a file. Two feed cameras of one name are
one feed, the first's. A name no camera feeds is no picture: a sprite of it is
the flat square, a texture of it none.

A feed is a plain picture, cheap enough for several at once, and not the Game
view over again (`SceneRenderer::DrawCameraFeeds`): the opaque MeshRenderers as
the frame placed them, posed skins and objects drawn together included, each
part in its colour and base image, lit by the sun, the fill and the sixteen
lamps nearest the camera on whichever side faces it, glowing as its material
glows, hazed and tinted over distance, then exposed and written as an image is.
It has no shadows, no sky (where nothing is drawn it is the sky's colour under
the haze), no see-through or glass parts, no sprites, text, particles or
heightfield ground, no normal or metallic maps and no post effects. A surface
that shows a feed is drawn in its colour alone in that same feed, so a monitor
in view of its own camera does not feed back. A traced frame draws none, and
the feeds stay as they last were.

A MeshRenderer with `"showsInFeeds": false` is left out of every feed and drawn
in the Game view as ever: a thing the eye sees and a monitor does not. The
default is `true`, and only `false` is saved.

`"feedLook": "cctv"` puts the picture through a security camera's signal before
it is shown: grey with a shade of green, the blacks lifted, scan lines, noise,
dark corners and a band of rows that slips sideways and wanders. `""`, the
default, shows it as drawn. Any other value is reported and read as `""`.

The feed is made, resized and let go by the renderer as the Camera's fields
say (`AssetService::SetLivePicture` hands the name over and takes it back);
either side at zero is no feed.

## UI objects

A game's UI is objects as well (decided 2026-10-13): a
SpriteRenderer (a shape the shader draws, "square", "circle", "rounded", "arc",
or a picture of the project's, with its corner radius, an outline and a soft
edge as shares of its shorter half side, and on the UI layer a `backdropBlur`,
the blur in world units of what was drawn behind it within its shape, as CSS's
backdrop-filter) and a TextRenderer (a line of UTF-8 text sized
by its own `size`, not the Transform's scale, in a font of the project's or the
runtime's own, with an opacity, a `letterSpacing` in ems and, with
`tabularFigures`, its figures in cells of one width, and a
`softness`, its letters' edges faded over that share of the line either side of
their outlines, up to the glyphs' field's 0.125, M7), both in the WORLD, facing
their own +Z, drawn unlit in the see-through pass and never shadowed. There is
no canvas and no screen space: UI that stays on screen sits in front of the
camera, on the `"ui"` layer, which the Game view draws after everything else
(the puffs, the bloom and the shimmer) in each part's `order`, with no depth
test, so nothing hides it (in the Scene view it is drawn as the
world's). A game writes such objects whole by handle
(`SceneService::WriteSpriteRenderer`, `WriteTextRenderer`) and lays text out by
`SceneService::MeasureText`. BendGUI is the editor's alone,
never a game's: the SDK carries no `BendGUI.h`, so a module that
names it does not compile, and `IGame` has no `DrawHud` (M4); the runtime and a
player link none of it, and the editor's theme (`Theme`,
`Contexts/Editor/UI/Theme.h`) is the editor's, handing the runtime the Scene
view's colours (`SceneViewColors`) and the agent overlay's every frame (M5). A
button is a sprite, a label, a Collider and a behaviour that reads
`Input::PointerPressed` and `Scene::PointerOver`, both behind Input's gate.
