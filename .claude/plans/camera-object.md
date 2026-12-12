# The camera is an object

**Status:** done (2026-10-11).

## Problem

The AI scene's Game view is shot from a camera nobody can see, select or move.
`SceneRenderer::Render` makes it every frame from constants: it looks at
`(0, World::CameraFrameCenterY, 0)` from along `(0.32, 0.42, 1.0)`, far enough
for a sphere of `World::CameraFrameRadius` to fit both ways of the panel. So:

- A scene cannot choose its shot. A racetrack 40 m long, a close-up of a
  table, a top-down board: every one is framed as a 4 m stage seen 3/4 from
  the front, and whatever lies outside that stage is off screen.
- Nothing in the editor says where the Game view looks from. The Hierarchy
  lists every object but the one that decides what the player sees.
- A behaviour cannot move the camera, because there is no camera entity for
  it to belong to — no pan along a level, no shake on impact.
- It is the one thing left that the scene does not contain but the engine
  makes anyway, after the floor and the ground went on 2026-10-10.

CLAUDE.md's "The AI scene's Game view camera is FIXED" is the decision this
plan replaces. Its reason — every scene got a different zoom when the camera
fitted the scene's box — still holds against fitting; it does not hold against
a camera the scene states, which is as fixed as the scene says.

## Goal

A camera is an object with a **Camera** component, Unity-style: its Transform
places and turns it, the component holds the lens (field of view, near, far),
and the Game view is drawn through it. It is listed, picked, inspected, moved
with the gizmo, saved in `scene.json`, written by the Architect and moved by
a behaviour like any other object.

Native games are untouched: Cities keeps its own RTS camera (CLAUDE.md, the
fixed-camera decision's last sentence). The Scene view keeps the editor's own
camera; this is about the Game view only.

## Decisions

**D1 — Where the camera lives in the JSON.**
- (a) *Recommended.* A component, `{"type": "Camera", "fieldOfView": 50,
  "near": 0.1, "far": 1000}`, on an ordinary object — conventionally
  `"Main Camera"` with just a Transform and a Camera. It rides every path
  components already have: `addComponent`/`removeComponent`, the inspector's
  sections and Add Component, the Hierarchy, undo, Play/Stop. A behaviour on
  the same object moves it through its own Transform with no new API.
- (b) A top-level `"camera"` block beside `"environment"`. Simpler to parse,
  but it is not an object: it is not listed, not picked, not moved by the
  gizmo or a behaviour — which is the request.

*Decided 2026-10-11: (a).*

**D2 — A scene with no camera.**
- (a) *Recommended.* **Converted once, then honest.** A `scene.json` written
  before this plan gets a `"Main Camera"` added as it is read, placed exactly
  where today's fixed camera stands in a 16:9 Game view, so an old project
  opens on the same picture. `SerializeSpec` writes a top-level
  `"version": 2`, and only a file without it is converted — so a camera the
  user deletes stays deleted. A scene with no camera shows an empty Game view
  (the sky, or the panel colour) with "No camera" over it, the way Unity
  shows "No cameras rendering". The Architect is told to give every new scene
  a Main Camera.
- (b) **Fallback.** No conversion; a scene with no Camera is shot from
  today's fixed 3/4 view. Nothing old changes, but the engine again draws
  through something the scene does not contain, and deleting the camera
  silently brings back an invisible one.
- (c) **Strict.** No conversion and no fallback: every old project opens on
  an empty Game view until a camera is added.

*Decided 2026-10-11: (a).*

Today's camera, worked out for the 16:9 Game view: position (3.080, 5.543,
9.625), rotation {x −0.1869, y 0.1515, z 0.0292, w 0.9702} (heading 17.74°,
pitch −21.80°, no roll), field of view 50°. M1 checks the converted picture
against today's pixel for pixel.

**D3 — Which way a camera looks.**
- (a) *Recommended.* Down its own **−Z**, +Y up — what `glm::lookAt`, OpenGL
  and glTF use, so an unturned camera at z = 10 looks at the origin. The
  prompt says so and gives the conversion from a heading and a pitch.
- (b) Down its own **+Z**, as in Unity. Familiar to the model from Unity
  code, but an unturned camera then looks away from a scene placed in front of
  it at z > 0, and it disagrees with every other direction in the renderer.

*Decided 2026-10-11: (a).*

**D4 — Several cameras.**
- (a) *Recommended.* The first object in scene order with a Camera draws the
  Game view; the inspector marks the others "Not rendering". No new field,
  and moving a camera up the list (or removing one) is how to switch.
- (b) A `"depth"` field, the highest drawing, as in Unity. Room for
  switching cameras from a behaviour later, at the cost of a field every
  camera carries for the one scene in a hundred that has two.

*Decided 2026-10-11: (a).*

## Milestones

**M0 — The component, end to end in data.** `CameraSpec` (+ `CameraEditSpec`)
as an optional on `EntitySpec` (`SceneSpec.h`); `SceneParser` reads, writes and
add/removes `"Camera"` and converts per D2; `CameraComponent` in
`Infrastructure/Components.h`, emplaced by `SceneService::ApplyScene` only when
present; `AiSceneGame::ReadComponents`/`AddableComponents`/`WriteComponent`/
`AddComponent`/`RemoveComponent` know it. Nothing draws through it yet.
*Acceptance:* an old `scene.json` round-trips with the Main Camera at the
pose above; a scene without one, saved with `"version": 2`, round-trips
without; the inspector shows Field of view / Near / Far and edits them.

*Landed as:* `CameraSpec`/`CameraEditSpec` and `CameraComponent` (fields
`fieldOfView`, `near`, `far` in the JSON); the conversion is
`GiveFormerFixedCamera` in `SceneParser.cpp`, run only by `TryParseJson` (a
scene FILE) and never by `TryParse` (a reply), on a file whose `"version"` is
missing or below 2. It builds the pose from the renderer's own constants and
`glm::lookAt`, and picks "Main Camera 2" (and on) when the name is taken.
`SerializeSpec` writes `"version": 2` first. `AIService`'s `ParseReplyScene`
now always stores a full reply as `SerializeSpec` wrote it, never the model's
own text, which has no version and would be "converted" when read back.

*Verified:* a headless harness over `SceneParser.cpp` — an old file gets the
Main Camera at (3.0801, 5.5426, 9.6252), rotation (−0.1869, 0.1515, 0.0292,
0.9702), the hand-computed pose; save → read → save is byte-identical; a
version-2 file without a camera stays without; a reply gets none; a scene that
already has a "Main Camera" object gets "Main Camera 2"; `addComponent`
(fieldOfView 70, far 50), `update` (near 0.5), `removeComponent` and a second
`addComponent` (reported) all do what they say. In the editor (build 239)
Rotation test opens with Main Camera in the Hierarchy and logs the conversion;
its inspector shows Camera with 50 / 0.1 / 1000 and the Transform's Euler reads
−21.802, 17.745, 0; typing 65 into fieldOfView and going Home saves
`"version": 2`, the Main Camera first, `{"type": "Camera", "fieldOfView": 65}`.
The test edit was put back. Game-view baselines of the three engine-scene
projects (and Cities) were shot at 1× with this build, before M1 changes the
drawing, from their original files.

*Seen on the way:* the Hierarchy lists objects in the reverse of scene order
(the registry's view iterates newest first), so the converted Main Camera is
listed last though it is first in the file. Older than this plan; D4's "first"
means the file's order, which M1 must take from the authored scene, not from
the registry's iteration.

**M1 — The Game view is shot through it.** `SceneRenderer::Render` takes the
camera from the registry (D4's pick), builds the view from its Transform (D3)
and the projection from its lens and the target's aspect; the Game view's
shadow region follows it (`SunShadowMap::AroundCamera`, as the Scene view's
does) instead of the fixed stage. (That region is raster's: a path-traced
scene's sun shadows are rays and have none, and its camera rays end at the
lens's `far`; path-tracing.md M2.) With no camera, the sky or panel colour and
"No camera". `World::CameraFrame*` stay for `SceneFraming` and the converted
pose only. *Acceptance:* an old project's Game view is identical to a
screenshot taken before the change (`pixels-debug.py diff`); moving the
camera 2 m along +X moves a known object's centre by the pixels the
projection predicts; a behaviour that turns the camera turns the picture
during Play and Stop puts it back.

*Landed as:* `SceneService::GameCamera()` walks the AUTHORED scene's order for
the first object with a Camera and finds its entity; `SceneRenderer::Render`
builds the Game view from its Transform (`glm::lookAt` from the eye towards a
point down its −Z, its own +Y up) and its lens. The pose an old scene is
given moved into `FormerFixedCamera.h`, which both the parser and the renderer
read: the Game view's shadow is centred `FormerFixedCameraPose().distance`
ahead of the camera, `ShadowFrameRadius` around — exactly the old fixed
region for a converted camera. With no camera the renderer clears to the sky
(if any) and draws nothing, and `AiSceneGame::DrawHud` writes "No camera". The
inspector's Camera section gained a read-only `status`: "Rendering" or "Not
rendering" (a longer sentence was clipped by the column).

*Verified (build 240, label change in 241, display at 1×):* the three old
projects, opened from their original files, against baselines shot with build
239 before the change: Rotation test identical, add a red cube and Rotation
physics 3 pixels each over the threshold (largest 18 and 16 levels, polygon
edges). A fixture with a red marker at (0, 0.5, 0), a blue one at (−2, 1, −3),
a black sky and the camera at (2, 3, 8), heading 15°, pitch −15°: the markers'
centroids are 1.2 and 1.3 px from a hand projection; with the camera at x 4
1.6 and 1.7 px, and the red marker's shift is 155.2 px against 154.8
predicted. A behaviour turning the camera 10°/s: `/objects` read heading 45.5°
about 3 s into Play and the picture moved; after Stop the heading is 15.0° and
the viewport is identical to the frame before Play (the only pixels that
differ, by at most 4, are in the Play/Stop icon). Two cameras: with Main
(x 2) first the picture equals the one-camera shot from x 2 pixel for pixel,
with Second (x 4) first it equals the shot from x 4, and the inspector says
"Rendering" / "Not rendering" of them. No camera: no marker pixel anywhere and
"No camera" in the middle of the frame. The projects' files were put back.

*Not checked:* the exported scene player, which links the same runtime and
draws through the same renderer.

*Seen on the way:* the Hierarchy's reversed order now matters: with two
cameras the one listed at the top is the one NOT rendering. Listing objects in
the scene's order would make "first" mean what it shows; not done here, since
it changes the Hierarchy for every project.

**M2 — The editor shows it.** In the Scene view a camera object is drawn as
its frustum's outline out to a few metres (EditorOverlay lines, the way
collider outlines are), brighter when selected, so it can be found and
aimed. That needs a new `IGame` read (`ReadCameraFrustum`), so
`GHOST_MODULE_ABI_VERSION` goes up and Cities is rebuilt. *Acceptance:* the
outline's corners project to where the Game view's edges are, to a pixel, from
two editor angles.

*Landed as:* `ObjectCamera` (position, rotation, vertical field of view,
`isRendering`) and `IGame::ReadCamera`, defaulting to "none";
`GHOST_MODULE_ABI_VERSION` 29 → 30, and Cities rebuilt (`build.sh`, its 155
checks pass, it opens and lists its objects). `AiSceneGame::ReadCamera`
answers from the Camera component and its Transform. `GameHost::DrawEditorOverlay`
outlines every camera, selected or not, before the collider and selection
outlines: the four rays from the eye to a rectangle 3 m in front of it (the
Game view's 16:9 at its field of view), and a triangle over the rectangle's
+Y edge for which way is up. `Theme::CameraOutline` (#e6e6e6) for the camera
that renders, `Theme::CameraOutlineIdle` (#808080) for one that does not, the
selection's orange for a selected one.

*Verified (build 243):* the fixture camera at (2, 3, 8), heading 15°, pitch
−15°, seen from the reset editor camera (yaw 17.7°) and after a 100-point
orbit drag (yaw −27.3°): each of the rectangle's corners, the up mark's three
points and the eye that are not under the side panel — 8 in the first view,
4 in the second — has an outline pixel within 0.72 px of an independent
projection through the editor camera's pose. With two cameras the one not
rendering is drawn #808080 and the same pixel is #ff9f4a once it is selected.
Cities, its `city.json` byte-identical afterwards, and the projects' files put back.

*Seen on the way:* a selected camera also gets the orange box its scale spans
(2 m across at scale 1), as every object does; it crowds the frustum near the
eye. Picking, which uses that box, is why it was left alone.

**M3 — The Architect writes it.** A CAMERA rule in `kArchitectSystemPrompt`:
every scene has a "Main Camera"; D3's direction; a heading/pitch → quaternion
recipe with today's pose as the worked example; frame the subject (a long
scene, a close-up, top-down). README, components.md, CLAUDE.md's fixed-camera
decision rewritten. *Acceptance:* through `/exec`, "a new scene" gets a Main
Camera; "look at it from straight above" and "show the whole 30 m track" move
it so the subject is in frame, checked on `/objects` and the screenshot.

*Landed as:* Camera in the prompt's component list and recipes; a "Main
Camera" first in the full-scene example, at the converted pose; a CAMERA rule
after GROUND — first camera draws, every full scene lists one first with
nothing but a Transform and a Camera, −Z forward, the heading/pitch →
quaternion recipe and its inverse for aiming at a point, the default pose and
straight-down as worked values, the 16:9 / vertical-fieldOfView framing rule
(R / sin(fov/2) × 1.15) with a 20 m field as its example — not the 30 m track
the acceptance asks about, so the test is not answered by copying — and that a
behaviour can move the camera but cannot follow another entity. README and
CLAUDE.md name Camera among the components.

*Verified (build 242, through `/exec`):* "a small wooden table with a teapot
on it" in a new project gives a Main Camera, first in the file, at the default
pose (the table is about 2 m tall, so the stage framing fits). "look at the
table from straight above" is an edit of the camera alone: it moves to
(0, 8, 0) with its forward exactly (0, −1, 0), the table centred. "a straight
race track 30 m long along the x axis, with a red car at one end and a blue
car at the other end" in another new project: camera at (0, 18, 24), pitch
−39°, fieldOfView 55; every corner of every object projects inside the frame,
NDC x −0.64..0.64, y −0.08..0.22 — all of it in view with room to spare.
"make the camera slowly orbit around the middle of the track" gives the camera
a behaviour that compiles: during Play it stands 28.0 m from the axis at two
samples 3 s apart, its view axis meeting y = 0 at the origin each time, and
Stop puts it back at (0, 18, 24).

*Not done:* a reply whose full scene has no camera is not sent back as a
repair turn: the prompt asks for one, and a developer may want none.

## Out of scope

- A follow camera: a behaviour cannot read another entity's position yet
  (`ghost::Scene` has only `Raycast` and rotations). A `Scene::Find` is its
  own plan, and a behaviour ABI bump.
- A behaviour changing the lens (`ghost::Entity` gains no Camera pointer, so
  the behaviour ABI stays at 3).
- Orthographic cameras, several viewports, render-to-texture.
- "Align with view" (put the camera where the editor camera is).
- Cities' camera as an object.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-11 at the user's request ("kamera da bir
> obje olmalı"). D1–D4 decided by the user the same day, each as recommended
> (see each "Decided" line). M0, M1, M3 and M2 landed the same day, in that
> order (builds 239, 241, 242, 243) — M3 before M2 at the user's word, because
> until the Architect knew of cameras every scene it wrote had none. What is
> left is under "Out of scope". File:line references are snapshots of
> 2026-10-11 — grep the symbol.
