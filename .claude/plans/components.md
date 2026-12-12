# Objects made of components

**Status:** done (2026-09-27).

## Problem

An AI-scene object is not built from parts; it is one fixed bundle. Every
`EntitySpec` (`SceneSpec.h`) carries a `TransformSpec`, a `RenderSpec` and a
`PhysicsSpec` as plain members, and `SceneService::ApplyScene` emplaces a
`RenderComponent` and a `PhysicsComponent` on every entity whatever the scene
said. So:

- Nothing can be invisible. A trigger zone, an invisible wall or a spawn point
  is a drawn cube somebody has to hide.
- Nothing can be without physics. A decoration, a skybox prop or a floating
  label is a body in the solver, colliding with everything, because
  `ScenePhysics::Step` walks `view<TransformComponent, PhysicsComponent>` and
  every entity is in it.
- `physics` is two things with one flag between them. `isStatic` turns a body
  into a wall; Unity says the same with a Collider that has no Rigidbody, and a
  body that only moves itself is a kinematic Rigidbody.
- The JSON already groups by `"transform"` / `"render"` / `"physics"`, but the
  groups cannot be absent: an entity without `"physics"` gets the defaults, a
  falling 1 kg box.

## Goal

An object is a name and a Transform, always; everything else is a component
it has or has not, as in Unity: **MeshRenderer** (what it looks like),
**Collider** (what it collides as), **Rigidbody** (what moves it), and the
**Behaviour** it already has as a component. The scene JSON, the registry, the
solver, the renderer, the behaviour API, the Architect prompt and the editor
all say the same thing: absent means absent.

Native games are untouched: Cities owns its world. The only contract they see
change is `IGame`, in M4.

## Decisions

**D1 — The shape of an object in the JSON.**
- (a) *Recommended then.* One key per component type, each optional:
  `"transform"` (always present in what is saved), `"meshRenderer"`,
  `"collider"`, `"rigidbody"`, `"behaviour"`. At most one of each. An edit op
  adds or merges a component by naming it and removes one with `null`
  (`"rigidbody": null`). Closest to today's JSON, so the Architect's habits and
  `SceneParser::ApplyEdits` carry over.
- (b) A `"components": [{"type": "Rigidbody", ...}]` array. Allows two of a
  kind, but every edit then has to address an element of a list, and a model
  writing it has more to get wrong.

MeshFilter and MeshRenderer are one component here (`mesh` beside the
material), because nothing in this engine has one without the other.

*Decided 2026-09-27: (b), pinned down by three follow-ups.* An object is
`{"name": ..., "components": [...]}`, each entry `{"type": ..., <fields>}` with
the types `Transform`, `MeshRenderer`, `Collider`, `Rigidbody` and `Behaviour`
(`{"type": "Behaviour", "source": "..."}`).
- **One per type for now.** A second entry of a type is a parse error, sent back
  to the Architect as a repair turn. The array leaves room for more later
  without another format change.
- **The Transform is in the array**, Unity-literal. Every object has exactly
  one: the parser adds a default one where it is missing, and the serializer
  writes it first. It cannot be removed.
- **Components have their own edit ops.** Beside `add` / `update` / `remove`
  of objects, `{"op": "addComponent", "name": ..., "component": {"type": ...,
  ...}}` adds one the object lacks (an error if it has it), and
  `{"op": "removeComponent", "name": ..., "type": ...}` takes one away (an
  error for the Transform or one it lacks). `update` carries a `"components"`
  array whose entries merge their fields into components the object already
  has; an entry for one it lacks is an error, so a missing component is never
  made by accident.

**D2 — Splitting physics.**
- (a) *Recommended.* **Collider** `{shape: box|sphere, restitution}` and
  **Rigidbody** `{mass, velocityX/Y/Z, isKinematic}`. A collider with no
  rigidbody is what `isStatic` was: a wall, never moved by the solver, still
  touched and still calling `OnCollision`. A kinematic rigidbody is moved only
  by its behaviour and is never pushed. A rigidbody with no collider falls
  under gravity and passes through everything, the ground included — Unity's
  rule. `Scene::Raycast` hits colliders only, as `Physics.Raycast` does.
- (b) Keep one Physics component as it is, made optional. Smaller, but
  `isStatic` stays and the Unity vocabulary does not arrive.

*Decided 2026-09-27: (a).*

**D3 — Scenes saved before this.**
- (a) *Recommended.* `SceneParser` reads the old `"render"` / `"physics"` keys
  once, as a conversion: `render` → `meshRenderer`; `physics` → a `collider`,
  plus a `rigidbody` unless `isStatic`. The next save writes the new shape. The
  existing projects then open and play exactly as they did, which is what M0
  is verified against.
- (b) No conversion: old keys are dropped with a log line, the way Lua scripts
  were. Every saved scene loses its looks and physics.

*Decided 2026-09-27: (a).* The conversion also turns the old
`"transform"` / `"render"` / `"physics"` / `"behaviour"` keys into array
entries, so an old scene is read into exactly what a new one is.

**D4 — What a behaviour sees of a component its entity lacks.**
- (a) *Recommended.* `ghost::Entity` keeps value copies (`entity.rigidbody`,
  `entity.collider`, `entity.meshRenderer`) with a `bool has…` beside each; a
  write to an absent one is ignored and logged once, like a refused write
  today. There is no sandbox, so an AI-written null dereference would crash the
  editor.
- (b) Nullable pointers, `if (entity.rigidbody) …`, as Unity's `GetComponent`
  returns null. More faithful; one forgotten check is a crash.

Neither lets a behaviour add or remove a component at runtime; that is out of
scope.

*Decided 2026-09-27: (b).* `entity.rigidbody`, `entity.collider` and
`entity.meshRenderer` are pointers, null for a component the entity lacks.
They point at copies the dispatcher makes for the one call and writes back
when it returns, so the copy-in, checked-on-the-way-out rule is unchanged; a
behaviour still cannot reach the registry. The crash risk is accepted: the
Architect prompt tells the model to test every pointer but the Transform, and
`BehaviourLint` does not try to prove that it did.

**D5 — The editor.**
- (a) *Recommended.* The inspector draws a section per component under the
  Transform, each field editable, with **Add Component** (a menu of the kinds
  it lacks, added with their defaults) and a remove button on each section but
  the Transform's. Undoable like a transform edit, saved like one
  (`SceneService::WriteAuthoredTransform` grows into a write of the authored
  entity).
- (b) Sections shown read-only, Add/Remove only; fields other than the
  Transform's stay the AI's to change.
- (c) No editor work in this plan: the contract and the engine only.

*Decided 2026-09-27: (a).*

## Milestones

Each is one commit, verified through the agent server with numbers.

**M0 — Components in the registry, nothing visible changes.**
`Components.h`: `RenderComponent` → `MeshRendererComponent`; `PhysicsComponent`
→ `ColliderComponent` + `RigidbodyComponent` (per D2). `SceneSpec.h`:
`std::optional` of each spec on `EntitySpec` (the Transform not optional).
`SceneParser`: the `"components"` array, the one-per-type check, the D3
conversion, the `addComponent` / `removeComponent` ops in `TryParseEdit` and
`ApplyEdits`, and a serializer that writes the Transform first and only what
is present.
`SceneService::ApplyScene` emplaces only what the spec has. `ScenePhysics`
walks colliders and rigidbodies; `SceneRenderer` walks mesh renderers;
`AiSceneGame::ReadColliderBounds` answers only for a collider.
*Verified:* the three debug-data projects, converted, give the same `/objects`
after 3 s of Play as HEAD does, bit for bit (headless harness), and the same
pixels at the first frame (`pixels-debug.py diff`).

*Landed (build 165)* as planned, with four things the plan did not say:
- **A static body with a behaviour converts to a kinematic Rigidbody**, not to a
  bare Collider: its behaviour may read its speed or write `isStatic = false`
  to drop it (the old API still offers that until M2), and a Collider with no
  Rigidbody could do neither. A static body with no behaviour loses its
  Rigidbody as D3 says; the solver never read its mass or speed. Old-shape edit
  ops follow the same rule (`ApplyLegacyStatic`), and an old-shape "add" still
  gets the MeshRenderer and Collider every old object had.
- **A converted file is rewritten only when its spec next is** — an edit or an
  AI reply — as a dropped Lua script already was. Opening and leaving a project
  keeps the old text on disk.
- **Problems are reported, not yet sent back.** A duplicate type, an unknown
  type, an `update` or `removeComponent` of a component the object lacks: each
  is skipped and described in the parsers' new `outProblems` (which also carries
  the dropped-Lua sentence that `outDroppedScripts` did). A loaded scene logs
  them; the reply worker does not pass the vector yet — M3 makes them a repair
  turn.
- **`Scene::Raycast` still meets mesh renderers**, as picking always did; D2's
  "colliders only" for a behaviour's ray lands in M1 with the editor's pick.
Also: the solver takes Colliders into the contact loops in the Transform pool's
order (the order of the old `view<Transform, Physics>`), and integrates a
Rigidbody with no Collider on the side, so no loop over contacts changed; the
serializer writes `ordered_json`, so an object reads `name`, then `components`,
each entry `type` first; `EntitySpec::behaviour` stays a string, the Behaviour
component being a non-blank source.

*Verified:*
- Headless (scratch harness, HEAD's parser and solver vs the working tree's,
  each building the registry its `ApplyScene` would): the three debug-data
  projects and a fourth fixture in the old shape (`components-legacy`: a static
  wall with mass and speed, an object with only a transform, a bouncy sphere, two
  static bodies with behaviours, a body whose behaviour writes mass and
  restitution) give byte-identical traces of every body over 600 substeps. Each
  conversion round-trips: `SerializeSpec(TryParseJson(SerializeSpec(x)))` equals
  `SerializeSpec(x)`.
- A scratch test of the edit ops, new and old shape: 21 checks pass, and the
  six skipped ops are the six reported.
- In the app, build 163 before vs 165 after, each project opened, played ~9 s
  and stopped: every `/objects` sample of the three physics-only projects equals
  a substep of HEAD's headless trace (the one miss per run is the authored
  start); for `components-legacy`, whose behaviours the harness cannot run,
  the 47 substeps sampled in both runs are bit-identical for all seven objects,
  and Crate's `OnCollision` fired 5 times in both. The stopped Game and Scene
  views are 0 pixels different in all four; the played view differs only where
  the still-bouncing sphere was caught at another substep.
- The same again with the four scenes written in the new shape (the harness's
  conversions): the same samples, 32 of 32 shared substeps identical for the
  fixture, 0 pixels different.

**M1 — Absent means absent.**
A test scene of an empty object, an invisible collider, a mesh with no physics
and a rigidbody with no collider. *Verified:* a box dropped on the invisible
collider rests on it (its `y` from `/objects`); the mesh without physics does
not move and is passed through; the colliderless rigidbody falls below `y = 0`;
the empty object draws nothing (sampled pixels) yet is listed, selectable from
the object list, and moved by the gizmo (the editor picks by mesh, else
collider, else the transform's box).

*Landed (build 167).* Almost all of it had landed with M0: the registry, the
solver and the renderer already left out what an object lacks. What M1 added
is D2's ray: `ScenePhysics::Raycast` takes `RayTargets` — `Colliders` for a
behaviour's `Scene::Raycast`, `EveryObject` for the editor's pick, which meets
an object by its transform's box whatever it has (the plan's "mesh, else
collider, else the transform" is one box here, since all three are the box
the scale spans). The one ray test is unchanged; `GhostBehaviour.h`'s comment
says colliders (no shape change, so no ABI bump). The Architect prompt still
says a ray "sees every entity" — true of every scene it can write until M3.

*Verified* (fixture `components-absent`, new shape, plus a twin without its
three invisible objects):
- Headless and in the app alike, after 5 s of Play: Dropped Box rests on the
  meshless Invisible Shelf at y 1.495 (the solver's usual 5 mm settle; the
  shelf's top is 1.1); Faller Through passes through the physics-less Ghost
  Mesh and rests on the ground at 0.3; Colliderless Body (Rigidbody, no
  Collider) is at y −120.7 and still falling; Ghost Mesh and Decor never move.
- The Prober, a behaviour on an object with no Collider or Rigidbody, casts
  down past the mesh-only Decor and meets the collider-only Pad: it wrote its
  "Pad" answer, y 3.5 (Decor would have been 4, nothing 5).
- The stopped Scene and Game viewports are 0 pixels different from the twin's
  (outside the title and the object list, which name different things): the
  empty object, the shelf and the pad draw nothing, shadows included.
- Empty is listed; a click at the viewport centre (the Scene camera's focus,
  where it stands) logs "Selected: Empty", as does its row in the list; its
  selection outline is its transform's box; dragging the gizmo's Y handle up
  moved it from y 1.5 to 2.598, and going Home saved that in the new shape,
  as `{"name": "Empty", "components": [{"type": "Transform", ...}]}`.
- With Colliders on, exactly the four objects with a Collider are outlined.
- The M0 pass again on build 167: the stopped views of all four old projects
  0 pixels from build 163, every sample on HEAD's trace (bar the authored
  start), the old-shape fixture's 44 shared substeps identical.

**M2 — The behaviour API.**
`GhostBehaviour.h` per D4: `ghost::Entity` holds `Rigidbody*`, `Collider*`
and `MeshRenderer*`, null when absent; `Physics` and `Render` go.
`GHOST_BEHAVIOUR_ABI_VERSION` 2 → 3. Dispatch in
`SceneService` needs only a Transform. `BehaviourSdkCheck` and `BehaviourLint`
follow. *Verified:* a behaviour on a colliderless, bodiless object moves it; one that
tests `entity.rigidbody` finds it null there and non-null on a body, and a
velocity it writes through the pointer moves the body in that step.

*Landed (built into 171, which another session built from the working tree)*
as planned, plus the behaviour half of the prompt:
- `ghost::Entity` is `name`, `transform`, and `Rigidbody* const rigidbody`,
  `Collider* const collider`, `MeshRenderer* const meshRenderer`: `Rigidbody`
  carries the velocity, mass and `isKinematic`, `Collider` the restitution,
  `MeshRenderer` the colour. The pointers are `const`, so a behaviour cannot
  aim one at something of its own; `SceneService::InvokeBehaviour` copies back
  from its own copies, not through them. `GHOST_BEHAVIOUR_ABI_VERSION` 3.
- **The prompt's behaviour paragraph changed in this commit, not M3's**:
  CLAUDE.md makes the prompt a sync point of `GhostBehaviour.h`, and a prompt
  that taught `entity.physics` would have had every new behaviour fail to
  compile. It teaches the pointers and the null test, and says which pointer
  an old-shape object has (a collider and a mesh renderer always, a rigidbody
  unless `isStatic` with no behaviour — kinematic when `isStatic` with one),
  which is true of everything the prompt can still make until M3.
- **Behaviours written against the old API no longer compile**, and nothing
  converts them. None existed outside this plan's own fixtures (behaviours
  arrived the same day; the release data directory has no projects); the
  fixtures were ported by hand. A project that had one gets clang's "no member
  named 'physics' in 'ghost::Entity'", which an AI reply turns into a repair.
- `BehaviourLint` needed nothing: it knows no API names. The SDK check target
  builds the new header alone.

*Verified:*
- Standalone, before the build: the new header compiles the four fixture
  behaviours and the prompt's two worked examples; the old API fails with
  "no member named 'physics' / 'render' in 'ghost::Entity'", and assigning to a
  pointer fails as a const member.
- In the app, `components-legacy` with its old sources on disk: the compile
  fails with exactly those errors, naming Heavy, Crate and Dropper.
- Fixture `components-api`: Walker (a Transform and a Behaviour) found all
  three pointers null (it wrote scaleZ 0.1 to say so) and walked from x −3 to
  −0.98. Jumper (all components) found all three and wrote
  `rigidbody->velocityY = std::sqrt(19.6f * 2.0f)` and
  `collider->restitution = 0` in its first Update: all 359 samples of its run
  lie on the headless trajectory that applies those writes before substep 1
  (the first sample is substep 1, already risen to 0.6016), it peaks at
  2.4481 and lands dead at 0.5 — so the speed moved it in that same step and
  the bounce was the collider's. Painter (a MeshRenderer) turned the Game
  view's centre pixel from (195, 195, 195) to (0, 195, 0). Bad Writer's mass of
  −1 was refused with the one log line, and its kinematic body never moved.
- Ported fixtures, same build: `components-legacy` is identical to build 163
  at all 60 substeps both runs sampled; the three physics-only projects' samples
  all lie on HEAD's trace; the stopped viewports of all four are 0 pixels from
  163 (the top bar now differs: another session added a Settings button, which
  also moved the Scene toggle to x 221). `components-absent` passes M1 again.

**M3 — The Architect speaks components.**
`kArchitectSystemPrompt` (`AIService.cpp`): the component types and the
array, `addComponent` / `removeComponent` beside `update`'s merge, the
null-pointer rule for behaviours, `isStatic` gone, examples rewritten. A
duplicate type or an `update` of a missing component goes back as a repair
turn, like a compile error. SCENES.md, README.md
and CLAUDE.md in the same commit. *Verified:* real `/exec` turns — "an
invisible wall the ball bounces off", "make the cube stop falling" (expect a
rigidbody removed or made kinematic, not `isStatic`), "remove the physics from
the lamp" — checked on the returned JSON and on `/objects`.

*Landed (build 200)* as planned, plus one thing it did not say: **CURRENT SCENE
is shown to the model re-serialized** (`TryParseJson` then `SerializeSpec`), so
a project still stored in the old shape is shown in the shape the prompt
teaches and the model never sees an example of the old one. The prompt now
opens with the component list and the usual recipes (a body is MeshRenderer +
Collider + Rigidbody, a wall the first two, an invisible wall a Collider alone,
scenery a MeshRenderer alone, a marker a Transform alone); every example is in
the components shape; `update` merges into components the entity has, and the
two component ops are listed beside it; PHYSICS, RAMPS, OnCollision and the
ray speak of Colliders and Rigidbodies, and `isStatic` is gone from it. What
the parser skips of a reply (`ParseReplyScene`'s new `outProblems`: the edit
block's and ApplyEdits', or the full block's) is sent back before its
behaviours are compiled, out of the same `kRepairTurnLimit` turns, with its
own request (`SceneRepairRequest`); if the turns run out the scene is applied
without the skipped parts and the chat says what was skipped. A full block the
parser skipped part of is saved as it was applied rather than as written.
README.md and CLAUDE.md say the same; SCENES.md is about the editor's screens
and needed nothing.

*Verified:*
- All the prompt's example blocks parse with no problem (scratch harness over
  the prompt text); the edit example applied to a scene that has what it names
  gives the components it says.
- Real Architect turns (`/exec`, build 200), in a new project:
  - "a red ball rolling towards an invisible wall … bounces back": a full
    block; the wall is `[Transform, Collider]` with no MeshRenderer, the ball
    MeshRenderer + sphere Collider + Rigidbody (velocityX 4). Friction stopped
    that ball at x −1.33, short of the wall — asked to make it reach, the model
    started it at −2 with 8 m/s, and in Play it peaked at x 2.2717 (the wall's
    face 2.8 less the ball's 0.5) and came back to 0.418.
  - "add a white cube that falls, and a lamp things bump into": the cube got
    Collider + Rigidbody and fell from 6 to 0.5; the lamp MeshRenderer +
    Collider, no Rigidbody, and stayed at y 3.
  - "make the white cube stop falling": `removeComponent` Rigidbody — its
    prose says so — and in Play it held y 6.0 throughout.
  - "remove the physics from the lamp": the Collider removed, the look kept.
  - Asked to paste an `update` of a Rigidbody the Lamp lacked, the model
    refused and sent the `addComponent` instead, saying why; asked again,
    framed as a test of the error reporting, it pasted one for the White Cube
    (whose Rigidbody was gone): the log shows "not wholly applied … repair turn
    1 of 2", only the repaired scene was applied, and it is right — blue, and a
    mass-2 Rigidbody under which it fell to 0.5.
  - The saved scene has no `isStatic`, `"render"` or `"physics"`.
- An old-shape project (`components-legacy`, restored afterwards): "make the
  Wall a bit bouncier and paint the Plain cube orange" came back as a
  component edit (Wall's Collider restitution 0.7, Plain's MeshRenderer
  `#FF8800`), its four behaviours were carried over and compile, and the file
  was saved in the components shape.
- The model's project from these turns, "Make a red ball o____2026-09-28_01-28-17",
  is left in debug-data for the user to delete.

**M4 — The inspector (per D5).**
`IGame` gains the virtuals the inspector needs to list, read, write, add and
remove an object's components (defaults answer "none");
`GHOST_MODULE_ABI_VERSION` bumps. `EditorUIProjectScene::DrawInspector` draws the
sections. *Verified:* add a Rigidbody to a static cube through `/input`, Play,
and its `y` falls; undo removes it; going Home and back keeps what was saved.

*Landed (build 201)* as planned, with these choices of its own:
- **The contract is generic.** `IGame` gains `ReadComponents`,
  `AddableComponents`, `WriteComponent`, `AddComponent` and `RemoveComponent`
  over `ObjectComponent` (a type and its `ComponentField`s, each a Number,
  Text, Toggle, Choice or ReadOnly value), with defaults that answer "none", so
  a native game's inspector is its transform alone until it answers.
  `GHOST_MODULE_ABI_VERSION` 28; Cities was rebuilt against it (its own build,
  nothing committed there) and opens.
- **Edits go to the entity and the authored spec**, as a transform edit does
  (`SceneService::WriteAuthoredComponents`, beside `WriteAuthoredTransform`),
  not through ApplyScene: so an edit is allowed during a run, is the world's
  only while it lasts, and Stop puts back what Play found, as for transforms.
  What the inspector reads is the registry's (`ReadEntityComponents`), so a
  run's speeds are the live ones.
- **A Behaviour is shown, not edited**: its source reads "C++, N lines", it
  has Remove, and it is not in the Add menu — C++ is the Architect's to write.
  An undo of its removal writes the source back, and it runs once the
  recompile that the change set off has landed.
- **One undo history**: the old `TransformEdit` became `AuthoringEdit`, a
  transform pair or the object's components before and after; an undo of a
  component edit plays the before list back (removing, adding, writing). Typing
  into a component field is a session and one step, as for the transform's
  fields; a switch, a choice, Add and Remove are a step each.
- **The details scroll** between the object list and the Colliders switch.

*Verified* (build 201, fixture `components-inspector`: a Crate with a
MeshRenderer and a Collider and no Rigidbody, standing at y 3, and a bare
Marker; restored afterwards):
- Marker shows its transform and Add Component alone; Crate shows its
  MeshRenderer's six fields and its Collider's shape and restitution, each
  with Remove, and Add Component offers exactly Rigidbody.
- Add → Rigidbody is one step ("Edited the components of Crate"); in Play the
  Crate fell from 3.0 to 0.5. Cmd+Z ("Undo Crate") took it away: in Play it
  held 3.0 throughout. Cmd+Shift+Z put it back, and Add Component went, the
  Crate having every kind it offers.
- velocityY typed to 6 was one step, and in Play the Crate rose to 4.787
  (3 + 36/19.6 = 4.837, less the integrator's usual few cm).
- isKinematic On: the Crate held 3.0; undone, it fell and bounced (0.5 at the
  lowest). Remove on the Collider: it fell through the ground to −12.5 in
  2.5 s; undone, it rested on the ground again.
- Going Home wrote `Crate: MeshRenderer, Collider, Rigidbody {mass 1,
  velocityY 6}` and `Marker: Transform only`; reopened, the inspector showed
  the same and the run was the same (peak 4.787).
- `components-api`'s Walker (a Transform and a Behaviour): its section read
  "C++, 12 lines"; Remove, and in Play it stood at x −3; undo, and once the
  recompile had landed (a run started before it holds the old module until
  Stop, as any compile does) it walked from −3 to −0.98 again, which the
  reopened project also does.

## Acceptance

- A saved `scene.json` names only the components an object has; an object with
  only a transform round-trips as `{"name", "components": [{"type":
  "Transform", ...}]}`.
- Old projects open and play as before (M0's numbers).
- `isStatic`, `"render"` and `"physics"` appear nowhere in the prompt, the
  behaviour header or what the engine writes; they are read only by the D3
  conversion.

## Out of scope

- Adding or removing components from a behaviour at runtime.
- Collider size and centre apart from the transform (a collider is still the
  box or ball the scale spans).
- More than one component of a kind (D1 leaves the array room for it); a
  hierarchy of objects (parenting).
- Triggers (`isTrigger`), `useGravity`, physics materials as assets.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-27. D1–D5 decided by the
> user the same day (see each "Decided" line): D2, D3 and D5 as recommended, D1
> and D4 NOT — objects are a `"components"` array with the Transform in it, a
> component is added and removed by its own edit ops, and a behaviour sees an
> absent component as a null pointer. M0 to M2 landed the same day (builds 165,
> 167, 171), M3 and M4 the next (builds 200, 201). What is left is under "Out of
> scope". File:line references are snapshots of 2026-09-27 — grep the symbol.
>
> **Extended by ui-objects.md (2026-10-13):** two renderer components join
> MeshRenderer — SpriteRenderer (sprite, color, opacity) and TextRenderer (text,
> color, size, align) — and a behaviour sees them as `spriteRenderer` and
> `textRenderer`, null when absent, as D4 has it for the rest.
>
> **Extended by game-ui.md M1 (2026-11-08):**
> - SpriteRenderer gains `cornerRadius`, the shape `"arc"` (`startDegrees`,
>   `endDegrees`, `thickness`), `outlineWidth`, `outlineColor`, `fill` and
>   `softness`.
> - TextRenderer gains `font` and `opacity`.
> - Both gain `layer` (`"world"` or `"ui"`) and `order`.
> - A behaviour's view of them is unchanged.
>
> **Extended by scene-objects.md M4 (2026-11-07):** a ParticleSystem (mode,
> space, a MeshRenderer's fields for mesh particles, softMetres and sunGlow
> for puffs) whose particles the game's C++ writes; a behaviour does not see
> it.
>
> **Extended by skeletal-animation.md (2026-11-09):** an Animator (clip,
> speed, loop) plays the clips of its MeshRenderer's rigged glTF; a behaviour
> sees it as `entity.animator` (behaviour ABI 7).
>
> **Changed by every-project-native.md (2026-10-11):** a Behaviour component
> names its behaviour (`{"type": "Behaviour", "name": "Spinner"}`) instead of
> carrying its source, and the ghost-scene-edit ops (add/update/addComponent/
> removeComponent) are gone with the block contract: the AI edits scene.json as
> a file.
