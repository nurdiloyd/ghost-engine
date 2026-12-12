# Cities: the camera is an object

**Status:** done (2026-10-11).

> Superseded by cities-on-scene-game.md (2026-10-11): the Main Camera is a
> scene object with a Camera component, edited like any; the rig picks up its pose
> when a run starts and moves it in the run's world only. Nothing is saved in
> city.json any more.

## Problem

Every AI scene now has a Main Camera in its Hierarchy, outlined in the Scene
view, that can be selected, moved and inspected. Cities has none. Its Game view
is shot from `CityCameraRig` (`src/Systems/CityCameraRig.h`): a focus point on
the ground, a yaw, a pitch of 55° and a spring arm 6–50 m long, driven by WASD,
Q/E and the wheel during Play, with the lens fixed in `CityRenderer.cpp`
(`kCameraFovDegrees` 60, near 0.3, far 2000). So in Cities:

- The Hierarchy lists every road, junction, building and car, and not the one
  thing that decides what the player sees.
- The Scene view shows no camera, so there is no telling where the Game view
  looks from without switching to it.
- Where the game opens is code: focus (0, 0, 0), yaw 0, arm 25 m, every time.
  It is not saved, and Stop leaves the camera wherever the run left it, though
  Stop puts every road back.

## Goal

A "Main Camera" object in Cities, the way the AI scene has one: listed, picked,
outlined in the Scene view (`ReadCamera`), inspected with a Camera section —
and, per D1, moved and turned with the gizmo and the inspector. It stays an RTS
camera: during Play the player's controls drive it from wherever it was left.

## Decisions

**D1 — Editing.** The rest of the city is look-don't-touch (cities-objects.md
D4).
- (a) *Recommended.* **Editable.** A move or turn from the gizmo or the
  inspector is mapped onto the rig: the eye goes where it was put, its heading
  becomes the rig's yaw and its pitch the rig's pitch, the arm keeps its length,
  and the focus is the point that far ahead (a roll is dropped — the rig has
  none). The camera is the first editable thing in Cities, and the one with no
  neighbours a move could break.
- (b) **Read-only**, like every other city object: listed, picked, outlined and
  inspected, but moved only by the player during Play.

*Decided 2026-10-11: (a).*

**D2 — Saved.**
- (a) *Recommended.* `city.json` gains a `"camera"` block (focus, yaw, pitch,
  arm, field of view, near, far), written by `CitySave` with the city. A city
  without one opens exactly where it always did, so every saved city keeps its
  picture. An exported player saves where the player left it, as it keeps the
  roads they built.
- (b) **Not saved.** It always opens at the default; an edit lasts until the
  project closes.

*Decided 2026-10-11: (a).*

**D3 — Stop.**
- (a) *Recommended.* **Stop puts the camera back** where Play found it, in the
  same snapshot as the roads — what Stop means everywhere else, and what the AI
  scene's camera now does.
- (b) Stop leaves the camera where the run left it, as today, so the view the
  player panned to survives.

*Decided 2026-10-11: (a).*

**D4 — What the inspector shows.**
- (a) *Recommended.* **Camera and Camera Rig.** A Camera section with the AI
  scene's names (fieldOfView, near, far) and a Camera Rig section (pitch,
  armLength, minZoom, maxZoom, moveSpeed, rotateSpeed), all editable — the
  tuning the Unity original kept on its rig component.
- (b) **Camera only.** The rig's tuning stays code.

*Decided 2026-10-11: (b).* The inspector shows the Transform and a Camera
section (fieldOfView, near, far), both editable; pitch is set through the
Transform's turn, the arm length by the player's wheel, and the rig's limits
and speeds stay in `CityCameraRig.h`.

## Milestones

**M1 — Listed, picked, outlined, inspected.** `CityObjects` lists "Main
Camera", first; its Transform is the rig's eye and the turn its yaw and pitch
make (looking down −Z, as the engine's cameras do); `CitiesGame::ReadCamera`
answers with the renderer's lens and `isRendering` true; it is picked by a
small box around the eye. Read-only here. *Acceptance:* the Scene view outline
lands within a pixel of an independent projection from two editor angles, the
rectangle's corners on the Game view's corner rays; the Game and Scene views
are otherwise pixel-identical to before; Cities' tests pass.

*Landed as:* Cities 5e92cb5. The rig gained `EyePosition()`/`Rotation()` and
the lens (`FieldOfView` 60, `NearPlane` 0.3, `FarPlane` 2000 — moved here from
M2, because the Camera section reads it); `CityRenderer::SetCamera` now takes
an eye, a focus point and the lens; the arm's eye formula moved to
`CityMath::ArmEyePosition`, so the object and the picture share it.
`CityObjects` has `Kind::Camera`, listed first, picked and outlined by a box
1 m about the eye; `CitiesGame::ReadCamera` answers with `isRendering` true.
No engine change.

*Verified (engine build 243, 2×):* the Game view is pixel-identical to a
baseline from the code before; the Scene view differs only at the outline and
the Hierarchy rows that moved down one. 16 outline points (corners, up mark,
eye), 8 from the editor's opening view and 8 orbited 45° and dollied to
48.7 m, land within 0.79 px of a projection from the rig's own numbers.
Selected: (0, 20.479, −14.339), −55 / 180 / 0, fieldOfView 60. 155 checks
pass; `city.json` unchanged. (The first baselines were shot at 1× and the
editor reopened at 2×; they were re-shot at 2× from the stashed old code.)

**M2 — Edited (D1, D4).** `WriteTransform` on the camera writes the rig, and
`WriteComponent` its Camera section; the lens moves from renderer constants
onto the rig, so the inspector's fieldOfView is what draws. *Acceptance:* a move of 10 m along +X
in the inspector moves a known road end in the Game view by the pixels the
projection predicts; a turn of 30° heading likewise; undo puts both back; the
player's WASD/Q/E/wheel start from the edited pose.

*Landed as:* Cities "Move, turn and re-lens the camera from the editor".
`CityCameraRig::SetPose(eye, rotation)`: forward from the turn, pitch from its
tilt (clamped to ±89°), yaw from its heading (kept when looking straight
down), arm unchanged, focus that far ahead. `CitiesGame::WriteTransform` and
`WriteComponent` write only the camera; the Camera section's fields became
Number fields. (The lens itself moved to the rig in M1.)

*Verified (engine build 243, 1×):* through the inspector, the camera set to
(−42.5, 6.5, 0), heading 90°, pitch −36.87° — read back exactly — looking at
Highway End A (−50.5, 0.5, 0); the marker's centroid in the Game view against
a projection from the read-back pose: 1.1 px; after 10 m along +X 1.7 px
(the marker rises 196 px); after heading +30° 1.3 px (329 px right); after
fieldOfView 40, 2.3 px. Three undos: pose and lens back, the frame
pixel-identical to the first. Play, W for about a second: 20.3 m along the
camera's own facing (−X). Stop left it there — M3's to fix. 155 checks pass.

**M3 — Saved and restored (D2, D3).** The `"camera"` block in `city.json`;
`Snapshot`/`Restore` carry the rig. *Acceptance:* an edited camera survives
Home and reopening, byte for byte; a `city.json` without the block opens on
the same picture as before (pixel diff); Play, pan and zoom, Stop: the rig is
back where Play found it, to the float.

*Landed as:* Cities "Save the camera with the city and put it back on
Stop". `CityCameraRig::State` (focus, yaw, pitch, arm, lens) with
`ReadState`/`WriteState` (the arm set at rest, not eased); `CitySave` writes
it as a `"camera"` block and reads it before the roads, so a file whose roads
are no use keeps it; `Load`, `Save`, `Snapshot` and `Restore` pass it. The
format version stays 1: an old file is incomplete, not wrong.

*Verified (engine build 243, 1×):* the original `city.json`, which has no
camera block, opens pixel-identical to the Game view shot before M1; a camera
set in the inspector (fieldOfView 45) is written on the way Home and reopens
at the same pose to the float, the frame pixel-identical; Play, W, Q and four
wheel notches took it to (−72.8, 1.8, 51.2), and Stop put it back to the
float, the frame pixel-identical. 155 checks pass; the user's `city.json` was
put back byte for byte afterwards.

*Not checked:* an exported Cities player keeping its camera across quit and
relaunch (D2's last sentence); it goes through the same `Save` and `Load`.

## Out of scope

- The AI-scene path is untouched; nothing in the engine changes unless a
  milestone finds it must (and then the module ABI goes up).
- A second camera in Cities, or switching between cameras.
- Editing anything else in the city (cities-objects.md D4 b).

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-11 at the user's request, after
> `camera-object.md` made the AI scene's camera an object and left Cities' out
> of scope. D1–D3 decided the same day as recommended, D4 NOT: the inspector
> shows a Camera section only (see each "Decided" line). M1–M3 landed the same
> day as Cities 5e92cb5, baf262d and the M3 commit below, on engine build 243
> with no engine change (module ABI 30). What is left is under "Out of scope".
> The work is in the Cities repository (`project-cities/`). File:line
> references are snapshots of 2026-10-11 — grep the symbol.
