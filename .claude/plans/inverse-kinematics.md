# Inverse kinematics: a rig's joints held and written by the game

**Status:** done (2026-11-10), merged into master.

## Problem

Since E14 (skeletal-animation.md) a rigged `.glb` plays its clips on an
object with an Animator, and a game reads a joint's world transform
(`SceneService::ReadJoint`) to hang a prop from it. That only goes one way:
the clip moves the joints and the game follows them. Nothing lets a game
turn a joint after the clip has posed it, or put a hand where the game
needs it.

Sands' player is the clerks' figure in blue (its D185), and its arms are to
be seen in first person holding the tool in hand. But the tool is not where
a hand is: it lies where the view meets the sand, 1 to 2 m off (its
D82-D86, `SandsHeldTool.cpp`), and it moves every frame, so no clip can
hold it; the hands must reach it. The figure is Tripo's v3.0 biped
(`assets/models/character-player.glb`, 78 joints, 1.55 m): `R_Clavicle`,
`R_Upperarm`, `R_Forearm`, `R_Hand`, the left the same, with twist joints
beside the arm's bones and not in its line, and every node at scale 1
under an `Armature` of 1.55, uniform. In its A-pose the upper arm is
0.244 m and the forearm 0.211 m: a hand reaches 0.454 m from its shoulder.

## Goal

A game puts an end joint of a rig (a hand) at a point in the world, by
handle, and the two joints above it (the forearm, the upper arm) turn so
that it gets there: the elbow bending toward a point the game names, or as
the clip bent it, and the hand turned as the game says, or as the clip
turned it. It happens after the clip's pose, every time the pose is worked
out, so a hand stays on a tool that moves every frame, and on its point as
the object moves. A game also writes a joint's turn and scale over its
clip: fingers curled round a handle, a first-person head hidden. Agents do
both by command and verify them by numbers: the joint read back where it
was put. Generic: nothing in the engine names a game or a rig; the joints
are the game's to name.

## Decisions

The user's, asked 2026-11-10 before any code:

- **D1 The API a game calls: kept goals by handle** ("Tutamaçla hedef"),
  as `PlayClip` is (E14 D1): `SceneService::ReachJoint(handle, "R_Hand",
  JointReach{target, rotation, pole, weight})` holds the hand on that
  point until it is cleared or set again; `WriteJoint(handle, "Head",
  JointWrite{rotation, scale, weight})` writes a joint over its clip;
  `ClearJoints` lets them go. The engine solves them whenever it works out
  the pose (when it draws, and when anything reads a joint), so the hand
  is on the tool in the frame the tool is drawn. Not chosen: a solver the
  game calls on a pose it reads and writes back itself, the spaces and the
  timing its own.
- **D2 A joint write is a turn and a scale** ("Dönüş + ölçek"): its turn,
  in place of the clip's or added after it, and its scale (0 hides what
  hangs from it, as Unreal's `HideBoneByName` does). Not chosen: a turn
  only; no writes yet.
- **D3 Behaviours now** ("Şimdi"), as E14's D4 gave behaviours their
  clips, against the plan's "later": a behaviour's entity carries its
  reaches and writes in `entity.animator->reaches` and `->writes`, copied
  in before each call and taken back after it as the whole list
  (`AnimatorState::Replace`: one left out is let go, one the rig cannot
  take is refused and logged once); `GHOST_BEHAVIOUR_ABI_VERSION` 8, and
  the Architect's prompt (`kArchitectSystemPrompt`) and the template's
  `src/behaviours/README.md` say so.

Settled here, as the engine's own:

- **D4 The goals are the run's, and the Animator's.** A reach or a write
  lives in the object's `AnimatorState`, by its joint's name. An object
  needs an Animator to be written (that is where its pose is); one with no
  clip stands in its rest, so a rig that plays nothing is given an Animator
  with no clip. Never saved, and gone with the object and with every
  `ApplyScene` (a load, a Stop), as a clip a game played is. A rig read
  again keeps them by name.
- **D5 The order: the clip, the writes, the reaches.** The clip's pose and
  its fade (E14), then each write over it, then the nodes' matrices, then
  each reach in the order it was first set, each seeing the ones before it,
  then the palette and the box (E14 D9: the box follows the reached pose,
  for culling, picking and outlining). A write that bends the spine moves
  the shoulders the reaches start from.
- **D6 Targets in the world, met in the mesh.** A reach's target, pole and
  turn are in the world, where the game knows its tool. They are carried
  into the mesh's space by the object's placement when the pose is worked
  out (its Transform as it is drawn), so the hand meets the point however
  the object moved since the game set it. An object holding a reach is
  posed again whenever its placement changes; one without is not (its skin
  is in its own space, as now), and a goal set again unchanged changes
  nothing, so nothing is skinned again for it.
- **D7 The two-bone solve.** In the mesh's space, from the joints as the
  clip and the writes put them (a and b the bones' lengths there, kept):
  the elbow (the middle) turns in the plane its arm already bends in, to
  the angle that puts the hand (the end) as far from the shoulder (the
  root) as the target is (the law of cosines, a hair short of straight);
  then the shoulder swings by the shortest arc to point the hand at the
  target; then, with a pole, it turns about the shoulder-target line until
  the elbow faces the pole; then, with a turn, the hand is turned to it.
  A target out of reach leaves the arm straight toward it, one nearer than
  |a - b| folds it the same way. The elbow keeps its hinge and both bones
  their twist as the clip had them. A `weight` mixes the clip's turns (0)
  and the solve's (1) joint by joint, on the shorter arc. Exact where the
  rig's scales are uniform, as Tripo's, Mixamo's and Blender's exports
  are; a scale that is not uniform up the chain only approximates the
  turns.
- **D8 Raster only, as E14's D3.** A traced frame traces the rest pose;
  nothing changes in the tracer.
- **D9 The chain named or found.** A reach names its end joint; its middle
  and root are the end's parent and grandparent unless the reach names
  them (a rig whose hand hangs from a twist joint names its forearm), each
  above the next; the joints between ride along, unturned.

## Milestones

- **M1 The solve and the writes on the CPU** (`Infrastructure/Animation.h`,
  `.cpp`; no GL and no entt): `Animation::ReachTwoBone(rig, chain, goal,
  inOutLocal, inOutWorld)` per D7 in the mesh's space, its chain found or
  checked by `Animation::FindChain`, and a write's turn and scale mixed
  into a local pose. A node's local turn is worked from a turn in the
  mesh's space through its parent's (`PoseOfMatrix`); the shortest arc is
  the engine's own (no glm `gtx`).
- **M2 The Animator's goals and the game's API** (D1, D4-D6).
  `AnimatorState` keeps the writes and the reaches by joint (their nodes
  found again when the rig changes), poses them in D5's order, takes the
  object's placement before a pose (posed again when it moved while a
  reach is held), and moves its pose version only when the pose changed.
  `SceneService` (`SceneService.h`, `.cpp`): `ReachJoint(handle, joint,
  JointReach)`, `WriteJoint(handle, joint, JointWrite)` and
  `ClearJoints(handle, joints)`, each false with nothing changed for a
  dead handle, no Animator, no rig, no joint by that name, a chain too
  short or a number that is not finite; `PoseAnimator` hands the placement
  over; `ReadAnimator` lists what is held and written.
  `GHOST_MODULE_ABI_VERSION` 130 (129 on the branch).
- **M3 Agents** (`IGame.h`, `SceneGame.h`, `.cpp`, `GameHostCommands.cpp`;
  the `editor-commands` skill): runtime commands `reach_joint {"object",
  "joint", "target", "rotation", "pole", "weight", "middle", "root"}`
  (answers where the joint landed, how far from the target, the chain's
  reach and the target's distance from its root), `write_joint {"object",
  "joint", "rotation", "added", "scale", "weight"}` and `clear_joints
  {"object", "joints"}`; `read_animator` gains `reaches` and `writes`;
  `get_state`'s `game.render.animation` counts the reaches and writes
  posed. IGame's defaults answer that the game reaches no joints.
- **M4 Verified,** in the worktree's own editor: a test asset made in
  Blender with nothing downloaded (`.claude/plans/skeletal-animation-asset.py
  --arm`: three bones of 0.30, 0.25 and 0.08 m up a cylinder, a clip that
  swings the shoulder), and Sands' player figure copied into a test
  project; the numbers go in "Results".
- **M5 Written down.** CLAUDE.md (the Animator's paragraph), this plan's
  Results and Status, sands-engine.md's E47, skeletal-animation.md's
  pointer to it. Sands' module (its master) builds against it and
  loads; Cities is not built (it has not built since scene-objects.md).

## Acceptance

- `reach_joint` on the figure's `R_Hand` at a point it can reach:
  `read_animator`'s placed `R_Hand` within 0.1 mm of it; the upper arm and
  the forearm (between `R_Upperarm`, `R_Forearm` and `R_Hand`) as long as
  they were, within 0.1 mm; with a pole, the elbow in the plane of the
  shoulder, the target and the pole, within 0.1 mm, on the pole's side;
  with a turn, the hand's world turn within 0.01 degrees of it.
- Out of reach, the hand on the line from the shoulder to the target at
  the arm's whole length, within 0.1 mm; nearer than |a - b|, on that line
  folded.
- On the test arm, whose numbers are known by hand: a target 0.40 m from
  the shoulder puts the elbow at the law of cosines' angle, within 0.01
  degrees.
- Weight 0 is the clip's pose (every placed joint within 1e-6 m of where
  it is with no reach); `clear_joints` gives the clip's pose back; weight
  0.5 lies between.
- A run playing a clip, its target moved every frame (`reach_joint`, then
  `step_frames` 1): the hand on each frame's target. The object moved
  (`set_transform`), its target not: the hand stays on it.
- A write: `Head` at scale 0 gathers what only the head carries to its
  point (read back at scale 0, and gone from the Game view); a turn added
  to `R_Index1` turns it by that, within 0.01 degrees; cleared, the clip's
  again. (Planned as "the object's box shrinks" too, which was wrong for
  this rig: Results.)
- `set_raster_debug {"checkSkinning": true}` with both hands held: the
  GPU's skin within 1e-4 m of the CPU's.
- A still pose with a reach held is skinned once, not every frame
  (`game.render.animation`'s `skinned` 0 on the frames after); the cost of
  posing the figure with both hands reaching (`poseMilliseconds`) is
  written in Results.
- With no reach and no write, every number is master's (`read_animator`
  on E14's test asset, to the digit).
- Works on Windows, this machine; no `.mm` and no GL changes, so the Mac
  is not broken.

## The first user: Sands (its own work, after this is merged)

For the engine's API it is enough that the game can: place the figure
under the first-person camera each frame; hide its head with a write; hold
its right hand on the tool's grip and the left lower on the handle (a
broom), or one hand on a small tool, the elbows' poles down and out; curl
the fingers with added turns; and let go (`ClearJoints`) in a vehicle.
Where a grip lies past the arm's 0.45 m (the figure is 1.55 m tall, the
first-person eye higher), the arm points straight at it: the game moves
its grips or the figure, not the engine. Sands' D56 (the tool alone, no
hand) holds until that work is done.

## Risks

- **The wrist's twist.** A hand turned far from its forearm twists the
  wrist's skin (a "candy wrapper"): the solve turns the hand alone. Tripo's
  rig carries `ForearmTwist01` and `02` beside the forearm; a later step
  could share the turn with them, if the picture shows it.
- **Two bones only.** No shoulder (clavicle) shrug and no spine: a target
  far out of reach leaves the arm straight. A longer chain (FABRIK, CCD), a
  look-at, a foot on the dunes are later work, each its own E.
- **Other branches move the module ABI** (master and `ripples` at 128): the merge
  takes the larger number plus one. It did: `ripples` reached master first
  at 129, so this merged at 130.
- **The Mac.** Nothing new on the GPU and no `.mm`; the CPU's math is the
  same.

## Results (Windows, 2026-11-10, build 1101)

Measured in the worktree's own Debug editor (port 9096) on a test project
(`IK Test`, in the worktree's workspace): "Figure", Sands' player figure
(`character-player.glb`, 80 nodes, 78 joints, 8 clips) playing `idle`;
"Holder", the same with a behaviour, `HandOnCircle`; "Arm", the asset
script's `--arm` (3 joints, 1 clip) with an Animator and no clip; and
"Bender", E14's `bend.glb` playing `bend`. Numbers from the agent server
(a scratch driver of the commands), not looks; the figure's right arm
reaches 0.4674 m (upper arm 0.2438, forearm 0.2236; the left forearm is
0.2106).

- **The solve on the CPU first** (a scratch MSVC build of `Animation.cpp`
  on the player rig's 80 nodes, a turned and scaled placement): every
  check below already held there, to the same digits.
- **A reach** (`reach_joint` on Figure's `R_Hand`, idle's first frame, a
  point 0.328 m from the shoulder): the hand 1.6e-7 m from it, the upper
  arm and forearm as long as before within 4e-8 and 1.3e-7 m, the
  shoulder unmoved (0.0); the answer names `R_Upperarm` and `R_Forearm`,
  the chain's 0.467434 m and the target's 0.327872 m, and `read_animator`
  lists the reach with its chain.
- **A pole**: the hand 1.7e-7 m from the target, the elbow 4.7e-8 m off
  the plane of shoulder, target and pole, on the pole's side. **A turn**:
  the hand's world turn 0.000017 degrees from the one asked, still on the
  target.
- **Out of reach** (3 m off): the hand 1.2e-7 m off the line, 4.3e-6 m
  short of the arm's whole length. **Too near**: folded on the line, 4.8e-6
  m from |a - b|.
- **Weight**: 0 is the clip's pose (every one of the 80 joints, largest
  difference 0.0 m); 0.5 puts the hand 0.175 m from the target where the
  clip's is 0.348 m; `clear_joints` gives the clip's pose back (0.0 m).
- **The object moved** (`set_transform`, 6 cm and 10 degrees), the target
  not: the hand 1.7e-7 m from it.
- **Writes**: `Head` at scale 0 reads back at scale 0 and is gone from the
  Game view; this hood is also weighted to the neck joints, so it folds
  into a cone at the head joint rather than vanishing, and the object's
  box does not shrink (the neck joints' boxes already hold the head's
  vertices: E14's box is the joints' boxes carried, never smaller than
  the mesh). A turn of 60 degrees added to `R_Index1`: 0.000013 degrees
  from it, the hand still on its target. Cleared by name, the writes go
  and the reach stays.
- **Refusals** say why: no such joint, a target of two numbers, a middle
  not above the end (`"L_Forearm" is not above "R_Hand"`), an object
  with no Animator, no such object.
- **The test arm**: its bones read 0.30 and 0.25 m; straight at rest, so
  with no plane of its own, held 0.40 m from its shoulder with a pole: the
  elbow at the law of cosines' 92.8660 degrees within 0.000015, the hand
  7e-8 m from the target, the elbow toward the pole.
- **A run** (`pause`, `play`, `step_frames`): E14's `Upper` at 0.5, 1.0
  and 1.5 s 5.8e-7, 2.9e-7 and 3.1e-7 m from E14's results (no reach and
  no write: as before). The figure's target moved every frame for 12
  frames of idle, `reach_joint` then `step_frames` 1: the hand on each
  frame's target, the largest 3.5e-7 m.
- **A behaviour** (D3): Holder's `HandOnCircle` sets its right hand's
  reach each step on a circle of 0.08 m, half a turn a second, and writes
  its head away from its first second: the hand 1.7e-7, 1.2e-7 and 1.6e-7
  m from the circle's point at 0.5, 1.0 and 1.5 s, the head at scale 0 by
  1.5 s, both listed by `read_animator`. (A first circle put for the rest
  pose lay 0.491 m from idle's shoulder at 1.5 s, past the arm: the hand
  stopped 2.4 cm short, straight at it, as out of reach should.)
- **The GPU's skin** with both of Figure's hands and Holder's held:
  151,977 vertices, the largest differences 0.000000 in position and the
  normal.
- **Skinned only when it changes**: a held run with three reaches and one
  write held, `game.render.animation` `skinned` 0 on the frames after.
- **Cost.** A two-bone solve, with the matrices below the shoulder made
  again, on the 80-node rig: 1.35 us in a Release build of
  `Animation.cpp`, 40 us unoptimised (the Debug editor's), against 3.1 and
  87 us for the 80 nodes' matrices alone. In the Debug editor, a run with
  four posed objects (both figures, the arm and Bender) prices its posing
  at 0.8-1.0 ms a frame (`poseMilliseconds`, medians of 20 frames with and
  without Figure's reaches, 0.79 and 0.99 ms: noise larger than the
  solves).
- **Sands**: its master (9592dcb, copied with `git archive` into the
  worktree's workspace) built against this SDK, 55 of 55 files in 19 s,
  and its game loaded.
- **The picture**: from in front, Figure's arms come forward onto their
  targets, the elbows out to the sides toward their poles, and its head is
  gone; Holder beside it stands in idle.

## Log

### Status until 2026-11-15

> **Status: DONE ON WINDOWS (2026-11-10), merged into master** at the
> user's "Merge it" (the `inverse-kinematics` branch, built 1101 in its
> worktree, removed after it). sands-engine.md E47, module ABI 130 (master
> went to 128 with `night-sky` while this was planned, and `ripples` took
> 129 on master before this merged), behaviour ABI 8. Out of Sands' D185
> ("Ayrı iş, motora IK"): the player's arms in first person, holding the
> tool in hand wherever it lies. D1-D3 are the user's, answered before any
> code. M1-M5 are done and every acceptance number below holds but one,
> which was wrong (the head hidden does not shrink this rig's box;
> Results). Not done: a Mac build and run (no `.mm` and no GL changed);
> Sands' own use of it, which is its work now that this is merged.
