# Skeletal animation: glTF skins and clips

**Status:** done (2026-11-09), merged into master.

## Problem

`GltfLoader` reads a glTF's meshes and materials and drops the rest
(`Infrastructure/GltfLoader.cpp`, `AppendNode`'s "skins (drawn in the bind
pose)" and `Load`'s "animations"): a skinned model is drawn still, in the
pose it was bound in, and its clips are lost. Sands' clerk, rigged by Tripo
as a biped with Tripo's preset clips (idle, look about, sit, turn, walk...),
cannot go into the game until the engine plays them, and a stamp cannot be
put in a hand the engine knows nothing of.

## Goal

A `.glb` with a skin and clips is drawn posed by the clip its object plays,
in every raster pass that draws a mesh, with its box following the pose for
culling, picking and outlining. A game plays a clip on an object by its
handle, crosses from one clip to the next over a time, sets the speed and
whether it loops, and reads a joint's world transform to hang a prop from it.
The scene says which clip an object plays; agents read it and play one by
command, and verify it by numbers. Generic: nothing in the engine names a
game or a rig's spec (Tripo's `tripo` and `mixamo` joint names are data).

## Decisions

The user's (asked 2026-11-09, before any code):

- **D1 The API a game calls: calls by handle** ("Tutamaçla çağrılar"), as
  `WriteTransform` and `Particles` are (scene-objects.md M2):
  `SceneService::PlayClip(handle, clip, ClipPlay{fadeSeconds, speed,
  loop})`, `SetClipSpeed`, `SetClipLooping`, `ReadJoint(handle, joint,
  outWorld)`, and `ReadAnimator` (the clip, its time and length, whether
  it ended or fades, and every clip and joint by name). Playing a clip
  again plays it from its start, so a one-off (a stamp) is one call.
- **D2 The scene's shape: an Animator component** ("Animator bileşeni"),
  Unity's: `{"type": "Animator", "clip": "idle", "speed": 1, "loop":
  true}`. Absent is absent: an object without one plays nothing and is
  drawn in its mesh's rest pose.
- **D3 Nothing extra for a path-traced frame** ("Path-trace için ekstra
  bir şey yapma, onu şuan kullanmayacağız"): a traced frame traces a
  rigged mesh's own vertices, its rest pose (D5), and its depth-only and
  albedo passes draw the same, so the traced picture and its raster
  passes agree; only raster draws the pose. No tracer code changes.
- **D4 Behaviours play clips now** ("Evet, şimdi"): a behaviour's entity
  carries its Animator (`entity.animator`, null without one) to read and
  write — the clip (another crosses to it over `fadeSeconds`), its speed,
  whether it loops, `restart` to play it again from its start, and its
  time, length and end read only — and `ghost::Scene::JointTransform`
  reads any object's joint in the world. `GHOST_BEHAVIOUR_ABI_VERSION`
  went to 7, and the Architect's prompt and the template say so.

Settled here, as the engine's own:

- **D5 Pre-skinned once a frame, drawn as any mesh.** A posed object's
  vertices are skinned on the GPU once a frame its pose changed, by a small
  transform-feedback program into a buffer of the object's own in
  `MeshVertex`'s layout; every raster pass then draws that buffer as it
  draws any mesh — the colour pass and the sun's cascades — so no program
  of theirs learns joints, and a pass added later cannot forget them (a
  traced frame's depth-only and albedo passes draw the rest pose, D3). The joints are a texture buffer
  (`samplerBuffer`, four texels a joint), so a rig has no uniform limit.
  GL 3.3 core and macOS's 4.1 both have transform feedback and texture
  buffers.
- **D6 The mesh's own vertices stay its rest pose.** The loader poses the
  file at its nodes' rest transforms into the vertices it draws today, and
  keeps the skin beside them (bind-space vertices, four joints and weights a
  vertex, the inverse bind matrices, the nodes, the clips). So an object
  that plays nothing, a lod, a mesh particle and a group drawn together
  draw as before, and only a posed object pays.
- **D7 Every mesh of a rigged file rides the rig.** In a file with a skin
  or a clip, a mesh that is not skinned is skinned to its own node with
  weight 1, so a clip that moves the node (a lid, a part held by a joint
  in the file) moves it. Several skins are one palette, each skin's joints
  after the last's.
- **D8 Clips advance with the run, before the behaviours.** A clip's time
  moves in `SceneService::Step` by the time the game was handed, so a held
  run stands still and `step_frames` moves it by exactly 1/60 s; it moves
  before the behaviours run, so a behaviour or a game reading a joint that
  frame reads the pose the frame draws (advanced after, a held ball trailed
  its joint by a frame, 0.02 m). A stopped world shows each object at its
  clip's first frame, as Play's first frame will, and Stop puts every clip
  back there.
- **D9 The box follows the pose.** Each palette joint keeps the box of the
  bind-space vertices it moves; a pose's box is those boxes carried by
  their joints, joined: never smaller than the posed mesh, and what culls,
  picks and outlines the object.

## Milestones

- **M1 Reading the file.** `Infrastructure/MeshRig.h` (new, no GL): the
  nodes (name, parent, rest translation, rotation and scale), the palette
  (a node and its inverse bind matrix each), a vertex's four joints and
  weights (normalised), its bind-space position and normal, each joint's
  bind box, and the clips (name, seconds, channels: a node, translation,
  rotation or scale, step, linear or cubic spline, times and values).
  `GltfLoader.cpp` reads them (JOINTS_0, WEIGHTS_0, the skins' inverse
  bind matrices, every node, `cgltf_animation`'s samplers), says in its log
  line how many joints and clips, and stops listing skins and animations
  as not read. `MeshImport` and `Mesh` (`MeshLibrary.h`) carry the rig;
  `AssetService::UploadMesh` uploads the skin's source buffer beside the
  rest-pose one.
- **M2 Posing on the CPU.** `Infrastructure/Animation.h/.cpp` (new, no
  GL): a clip sampled at a time into each node's local transform, two
  clips blended by a weight (translation and scale lerped, rotation
  nlerped on the shorter arc), the nodes' world matrices, the palette and
  the box; and a CPU skin of the mesh by a palette, for the tracer and to
  check the GPU's against.
- **M3 The Animator and the scene contract** (shape per D2).
  `Components.h`, `SceneSpec.h` (the spec), `SceneParser.cpp` (read, write,
  refuse a bad field by name), `SceneService` (made with the entity, posed
  at its clip's start; `Step` advances and poses; a clip the mesh lacks
  logged once), `SceneGame.cpp` (`ReadComponents`, `AddableComponents`,
  `WriteComponent`, `AddComponent`, `RemoveComponent`: the inspector's
  section, its clip chosen from those its mesh has, its time shown; Add
  Component starts it on the mesh's first clip),
  `ProjectTools.cpp`'s scene check (an Animator needs a MeshRenderer), the
  Architect's prompt (`kArchitectSystemPrompt`, AIService.cpp) and the
  template under `templates/scene-game` if it names components. The game
  API per D1 on `SceneService`. `GHOST_MODULE_ABI_VERSION` up.
- **M4 Drawing.** `SceneRenderer`: `Render` poses every Animator first
  (`SceneService::PoseAnimators`); `PlacePosedObject`, from `PlaceObjects`,
  skins each posed object whose pose changed (D5, `SkinningPass`) into its
  own `Mesh`, kept by its state's id and freed when no object places it,
  and places it alone (never in a group), in that mesh at every distance
  (a rig's lods are not skinned), hidden and not skinned past its draw
  distance; the casters and the colour pass draw it, culled by the pose's
  box. The pick and the outline take that box (`ScenePhysics::PoseBoxOf`,
  `SceneGame::ReadBounds`). `get_state`'s `game.render.animation` counts
  the posed objects, their joints, those skinned this frame and their
  vertices, and the CPU milliseconds of posing and of the skinning's
  dispatch; `set_raster_debug`'s `skinning` draws every rigged mesh at
  rest, to price it, and `checkSkinning` reads the next skin back from the
  GPU against the CPU's (`SkinningPass::CompareWithCpu`).
- **M5 Agents and the traced frame.** Runtime commands (GameHost, through
  `IGame::PlayClip`, `ReadAnimator` and `ReadJoint`, whose defaults answer
  that the game plays no clips): `play_clip {"object", "clip",
  "fadeSeconds", "speed", "loop"}`, and `read_animator {"object",
  "joints"}` (what it plays, its clips and joints, and each named joint's
  world position, rotation and scale). The traced frame per D3: nothing
  changed, so it traces the rest pose; no `.mm` changes. The Architect is
  shown each rigged mesh's clips and joints beside it under PROJECT
  ASSETS.
- **M6 Verified and written down.** A test asset made in Blender with
  nothing downloaded (`.claude/plans/skeletal-animation-asset.py`: a
  cylinder, two bones, automatic weights, a "bend" and a "sway" clip,
  exported `.glb`, with Blender's own bone positions beside it as `.json`;
  and with `--stress`, 25,600 quads up 50 bones);
  a scene with it in the worktree's editor; the numbers below; Cities'
  and Sands' modules still build; CLAUDE.md, README.md, ARCHITECTURE.md
  and this plan true.

## Acceptance

- The test `.glb` loads with 2 joints and its 2 clips named in the log
  line, and nothing about skins or animations under "not read".
- After `pause`, `play` and `step_frames`, `read_animator` gives the tip
  bone's world position at 0, 0.5 and 1 s of the clip within 1 mm of what
  Blender's own evaluation of the same frames prints.
- Two screenshots of the Game view a pose apart differ where the
  cylinder bends and nowhere else (`pixels-debug.py diff`); a still pose's
  Game view is the same to the pixel in two frames.
- The GPU-skinned buffer read back equals the CPU skin of M2 within
  1e-4 m a vertex.
- The object's outline and pick follow the bent cylinder (its box in
  `get_object` grows as it bends); a posed object past its draw distance
  is not skinned, and one outside the view is not drawn.
- A crossfade from one clip to another over 0.5 s moves the tip
  continuously (no step larger than a frame's motion of either clip).
- `game.render`'s posing and skinning cost for the test asset, and for a
  25,000-quad character if one is to hand, is written here.
- The stopped Game view of a scene without a rigged mesh is the same to
  the pixel as master's.
- Works on Windows (this machine); the macOS build is not broken: no
  `.mm` file changes, and every new GL call is in 3.3 core.

## Results (Windows, 2026-11-09, builds 1084-1086)

Measured in the worktree's own Debug editor (port 9093) on a test project
with the asset script's `bend.glb` (Bender, Animator "bend"; Still, no
Animator) and `stress.glb`; numbers from the agent server, not looks.

- **Reading.** `[GltfLoader] Loaded ... bend.glb (668 triangles, 1 part(s),
  1 material(s), 4 node(s), 2 joint(s), 2 clip(s): "bend" 2.000 s, "sway"
  2.000 s)`, nothing under "not read"; `stress.glb`: 51,324 triangles, 52
  nodes, 50 joints, its clip "Animation".
- **Against Blender.** `pause`, `play`, `step_frames` 30 at a time,
  `read_animator {"joints": ["Upper"]}`: the Upper joint at 0.5 s (0,
  0.923879, 0.382684), at 1.0 s (0, 0.707107, 0.707107), at 1.5 s (0,
  0.923879, 0.382684); Blender's own evaluation of the same frames (0,
  0.92388, 0.382683), (0, 0.707107, 0.707107), (0, 0.92388, 0.382683):
  within 1e-6 m. The tail worked from the joint's turn, (0, 1.306563,
  1.306563) at 0.5 s, is Blender's to the digit. "sway" 0.5 s into it:
  (-0.25882, 0.96593, 0), Blender's (-0.258819, 0.965926, 0).
- **Pixels.** The Game view at 1.0 s twice: 0 pixels differ. At 0.5 s
  against 1.0 s: 13,674 differ, all in [355, 328]-[563, 488], the bending
  cylinder and its shadow; the still cylinder's region 0.
- **GPU against CPU.** `checkSkinning`: bend.glb, 2,004 vertices, and
  stress.glb, 153,972 vertices, each read back with the largest
  differences under 1e-6 in position and in the normal (logged 0.000000).
- **Box.** At 1.5 s Bender's outline box is centred (0, 0.694, 0.613),
  half-extents (0.15, 0.751, 0.751), against the rest's (0, 1, 0) and
  (0.15, 1, 0.15).
- **Crossfade.** "bend" then `play_clip` "sway" over 0.5 s, read a frame
  at a time: no jump when it is played (0.0 m), the largest step of the
  Upper tail during the fade 0.065 m against "bend"'s own largest of
  0.077 m; 29 frames fading, as asked.
- **Stop** put back "bend" at 0 s, the joint upright at (0, 1, 0).
- **Scene round trip.** Add Component on Still gave it an Animator on
  "bend"; the Inspector's clip "sway" and loop off were saved as
  `{"type": "Animator", "clip": "sway", "loop": false}`.
- **Behaviours** (`ClipSwitcher`, `JointHolder` in the test project): one
  wrote `entity.animator->clip = "sway"` at 1 s with a 0.5 s fade (fading
  at 1.25 s, "sway" 0.48 s in at 1.5 s); the other put a ball on
  `Scene::JointTransform("Bender", "Upper")` each step: 0.0 m from the
  joint at 0.5, 1.0, 1.25, 1.5 and 2.0 s (0.02 m, a frame behind, before
  D8 moved the clips ahead of the behaviours).
- **Cost** (`measure_render`, 3 s each, a running clip, a 1262x710 Game
  view, the Debug editor, `skinning` on against off): the test asset
  alone, GPU median 2.262 against 2.183-2.264 ms (noise), CPU median
  0.277 against 0.259 ms; posing 0.038 ms, the skinning's dispatch
  0.012 ms. With the stress asset as well (155,976 vertices skinned a
  frame, 52 joints): GPU median 2.295-2.317 against 2.178-2.184 ms (+0.12
  ms), CPU median 0.52 against 0.475-0.479 ms (+0.045 ms); posing 0.23 ms
  (both objects, a Debug build), dispatch 0.05 ms.
- **Games.** Sands' master (4d1f4c5), its `src/` copied out, built against
  this SDK (ABI 124): 53 of 53 files, and its game loaded. Cities was not
  built: it has not built against the engine since before scene-objects.md.

## Risks

- **Transform feedback on macOS's GL** is supported (4.1) but untested
  here; a Mac run is owed before Sands ships a character on macOS.
- **Tripo's rig** (joint count, its four-weight limit, its clips' names
  and whether its maps survive) is learnt from the first character, on
  Sands' branch; this plan reads any glTF 2.0 skin.
- **Other branches move the module ABI** (rozet, sharp-brinks): the
  merge takes the larger number plus one.

## Log

### Status until 2026-11-15

> **Status: DONE ON WINDOWS (2026-11-09), merged into master** at the
> user's "Merge it" (merge `8c8ef6ed`, master's editor built again as
> 1087, `5aed3227`, pushed; the `skeletal-animation` branch, built
> 1082-1086, and its worktree are gone): M1 to M6, module ABI 124,
> behaviour ABI 7. The plan for sands-engine.md E14, brought forward from
> co-op by Sands' D173 (its characters are rigged and animated by Tripo).
> D1-D4 are the user's, asked before any code. "Results" below has the
> numbers. Not done: a run on a Mac (transform feedback and the texture
> buffer on macOS's GL, and the macOS build itself, are unchecked; no
> `.mm` file changed); a click in the Scene view on a bent object (its
> pick shares the pose's box with its outline, which was checked); Tripo's
> own rig, which comes with Sands' first character. A game holding and
> writing joints over a clip (a hand on a point) is E47's,
> [inverse-kinematics.md](inverse-kinematics.md).
