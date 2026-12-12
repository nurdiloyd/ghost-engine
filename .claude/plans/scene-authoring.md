# Authoring in the Scene view

**Status:** done (2026-09-21).

## Problem

The Scene view is a window, not a workbench. `GameHost::NavigateSceneView`
orbits, pans and dollies the editor camera, and that is the whole of what the
editor can do to a world: nothing can be pointed at, nothing can be moved,
nothing can be read. The only way to change an AI scene is to ask the chat for
it; the only way to change a city is to press Play and use the game's own tools.
An editor that cannot select an object is a viewer with a camera.

This is P8 from `roadmap-2026-07.md` — click-to-select, hierarchy and inspector
with round-trip — which was parked behind two things that have since landed. P1
now injects the project's scene JSON into every prompt as ground truth, and
`SceneParser::SerializeSpec` exists (`SceneParser.h:42`). Together they defuse
the trap that made P8 a data-loss risk: a hand edit written back into that JSON
is a hand edit the model is shown rather than one it silently overwrites.

## Goal

In the Scene view, for every project alike: click an object to select it, see it
outlined, read and change its transform in an inspector, drag a gizmo to move it,
undo the drag, and have the change survive going Home and survive the next AI
turn. None of it shows in the Game view, which stays what a player sees.

The uniform chrome holds: the same tools in the same places whatever is running.
A game that cannot answer what is under a ray gets an empty inspector, the same
way it gets an empty HUD — not a different editor.

## Decisions

Taken by the user on 2026-09-21, before any of this was built.

**D1 — the editor authors through `IGame`, not through `SceneService`.** The
editor has to change a world it does not own: the AI scene's entities live in
`SceneService`'s registry, a city's live inside Cities. Reaching into
`SceneService` would have been quicker and would have left Cities' Scene view
dead — exactly the per-project difference three builds of uniform chrome went to
remove. So `IGame` grows a small authoring surface instead (M1). It is five
methods whose defaults answer "nothing here", and a game that has not implemented
them yet gets an empty inspector, the same way it gets an empty HUD.

**D2 — the inspector is the right column.** `isChatPanelVisible` has been false
since c9a3625, so that column is currently drawn for nobody and the viewport
takes the whole window. In the Scene view it becomes the inspector; the Game view
keeps the whole window until the chat comes back to claim the column there. This
is the split `DrawScene` already computes (`EditorUIProjectScene.cpp:44-58`), and a
floating panel had nowhere to sit over a phone frame anyway.

**D3 — rotation waits.** `TransformComponent` is position and scale only
(`Components.h:12-20`), so a rotate gizmo would have nothing to write to. Adding
it is a scene-contract change — `Components.h`, `SceneSpec.h`, `SceneParser`
parse + serialize, `kArchitectSystemPrompt`, the model matrix in `SceneRenderer`
and `playSnapshot`'s restore, all in one commit by CLAUDE.md — and it is worth
taking on its own terms once the gizmo is proven. M4 is translate, then scale.

## Milestones

### M1 — the authoring surface, and picking through it

The whole protocol arrives at once so the ABI is bumped once. Everything below is
`IGame.h`, with defaults that answer "nothing", plus `GHOST_MODULE_ABI_VERSION`
9 → 10 (`GameModule.h:23`), engine first as always.

- `struct SceneRay { glm::vec3 origin, direction; }`.
- `virtual bool Pick(const SceneRay&, std::string& outName) const` — the name is
  the handle. Name-keyed because `ApplyScene` calls `registry.clear()` and entt
  recycles ids, so a cached `entt::entity` is a dangling selection by the next
  AI reply (the standing rule in CLAUDE.md's threading contract).
- `virtual bool ReadBounds(const std::string& name, glm::vec3& center, glm::vec3& halfExtents) const`
- `virtual bool ReadTransform(const std::string& name, ObjectTransform&) const`
- `virtual void WriteTransform(const std::string& name, const ObjectTransform&)`
- `virtual void ListObjects(std::vector<std::string>& out) const`

`SceneCamera` gains the projection it is drawn with — `verticalFovDegrees`,
`nearPlane`, `farPlane` — because the editor builds the ray from those numbers
and the two renderers did not agree on them (the AI scene's `World::CameraFov*`,
Cities' own `kCameraFovDegrees`). A game that projects the Scene view its own way
would be selected by a ray that does not match its picture.

`GameHost` builds the ray: it already owns the editor camera, the pointer
navigation and `lastViewport`, so unprojecting the pointer belongs there beside
`NavigateSceneView` (`GameHost.h:96`, `GameHost.cpp`). It also owns the
selection — one `std::string selectedName`, cleared by `Activate`, by `Clear` and
by `StopRun`'s restore — for the same reason it owns the view and the camera: a
game that kept its own selection would keep it differently.

A click selects only when the pointer did not move between press and release;
the existing `ViewportDrag` state already knows.

`AiSceneGame` implements all five against `SceneService::GetRegistry()`:
an AABB per entity from `TransformComponent` position ± scale (scale is a
half-extent, as the floor test in `SceneService.cpp` established), nearest hit
along the ray wins.

**Acceptance:** clicking a cube in the Scene view logs its name; clicking the
ground clears it; dragging still orbits and selects nothing; switching to the
Game view and back keeps the selection; Play → Stop clears it.

**Landed as:** `SceneRay`, `ObjectTransform`, the projection on `SceneCamera` and
the five virtuals in `IGame.h`; `GameHost::ViewportRayAt` / `PickAt` /
`ClearSelection` and a click-versus-drag test inside `NavigateSceneView`;
`AiSceneGame`'s five, answered from the registry with a slab test against each
entity's box. `SceneRenderer` reads the Scene view's projection from the camera
it is handed rather than from `WorldConstants`, so the ray and the picture are
built from one set of numbers. `GHOST_MODULE_ABI_VERSION` is 10.

**Verified** on build 94 through the agent server: clicking the cube logs
`[GameHost] Selected: Red Cube`, clicking the grid logs `Selection cleared`, a
drag that starts on the cube logs neither, Game → Scene keeps the selection and
Stop clears it. Cities, which implements none of this, answers nothing to a click
in its Scene view and carries on; its 155 solver checks still pass after the ABI
bump.

### M2 — the outline

The selection is drawn by the engine, after the game's render pass, inside the
same viewport and depth contract `GameHost::RenderActiveGame` already sets up —
a wireframe box from `ReadBounds`, with its own small program beside the grid's
in `SceneRenderer.cpp`. Not by the game: every project's selection should look
the same, and a game renderer that had to draw it would draw it differently.

**Acceptance:** the box hugs the selected object from every camera angle in both
projects, does not show in the Game view, and disappears with the selection.

**Landed as:** `SelectionOutline` (`Contexts/Game/SelectionOutline.{h,cpp}`) — a
line program and a unit cube of twelve edges, scaled to the reported box — drawn
from `GameHost::DrawSelectionOutline` after the game's pass, through
`GameHost::SceneViewProjection`, which builds the matrix from the same camera the
picking ray comes from. Depth testing is off for the pass, so the whole box shows
rather than the half in front. `Theme::Selection` is its colour, warm on purpose:
the accent beside it is what a running game's border pulses in.

**Verified** on build 97: the box wraps the cube exactly — measured against the
projection computed by hand from the logged camera, corners agreeing to a pixel —
holds through an orbit to a near-overhead angle, is absent from the Game view
while the selection survives it, and vanishes when the grid is clicked.

**What it cost to find:** the first draw landed a top bar's height above the cube.
`RenderActiveGame` sets the viewport for the game's pass, but `SceneRenderer`
restores the FULL-window viewport at the end of its own render — it did that long
before GameHost existed, back when the editor called it directly — so the overlay
drawn afterwards was mapping NDC onto the whole window. `RenderActiveGame` now
re-establishes the viewport, scissor and depth test after the game returns, and
before anything of the editor's is drawn over it.

### M3 — the inspector

The right column in the Scene view (D2): the selected object's name, its
position and its scale, as editable fields. Reads through `ReadTransform` every
frame — there is no "the inspector's copy" to drift — and writes through
`WriteTransform` on change.

BendGUI has `DrawInput` and `BeginScrollView` (`BendGUI.h:53,68`) but no numeric
field, no checkbox and no color swatch. Start with `DrawInput` parsed as a
number; a drag-number widget is real new BendGUI work and can come later.

**Acceptance:** typing a Y moves the cube in the viewport that frame; selecting
another object refills the fields; nothing selected shows the panel with an empty
state rather than removing it.

**Landed as:** `EditorUIProjectScene::DrawInspector`, in a column the Scene view
takes off the right of the window (320 points, or a third of a narrow one); the
Game view still gets the whole window. `BendGUI::IsInputActive(buffer)` is new and
is what makes the round trip work: while a field is focused it is the truth and
the world follows it, and the rest of the time it follows the world — so the
fields have no copy of anything to drift from, and a gizmo drag will show up in
them without being told to. Fields are members, because BendGUI tracks focus by
the buffer's address.

**Verified** on build 99: selecting the cube fills in `Red Cube`, position
(0, 5, 0), scale (1, 1, 1) — exactly its `scene.json`; typing `2` into position Y
drops the cube in the viewport with the outline following it; clicking the sphere
refills the panel with `Yellow Sphere` (0, 10, 0) and moves the outline; clicking
the grid leaves the panel in place reading *Nothing selected*, which is also what
Cities shows, since it reports no transform.

Not yet persisted: the edit lives in the registry, so going Home still loses it.
That is M5, and it is the reason M5 is not optional.

### M4 — the gizmo

Translate handles at the selection: three axis arrows, picked with the same ray,
dragged along the axis projected into the camera plane, writing through
`WriteTransform`. Scale after it, on the same handles with a modifier or a mode
toggle. Rotation waits for D3.

**Acceptance:** the arrow follows the pointer without drift at any camera angle
and any distance; the inspector's numbers move with it; the drag never orbits
the camera.

**Landed as:** `SelectionOutline` grew into `EditorOverlay` — the same line
program, now drawing boxes and segments, which is what the editor puts over a
game's world. `GameHost` draws three axes with a box for a head, sized off the
distance to the eye so a handle is as easy to hit up close as far away, and runs
the drag in `DragSceneGizmo`: a handle is picked in WINDOW POINTS against the
axes as drawn, because what the user aims at is the picture; the drag itself
solves for the closest point between the pointer ray and the axis line, measured
from where the drag began rather than from where the object now is, which is what
stops it running away a little further every frame. A held handle takes the
pointer from `NavigateSceneView`, so a drag that starts on the gizmo neither
orbits nor selects on release. The finished drag is handed over once through
`TakeCompletedDrag`, and the editor turns it into the same undo step and the same
saved scene a typed field produces.

**Verified** on build 101: dragging the green handle moves the cube up its Y
alone, from 2 to 3.72, with the grid and camera unmoved and the inspector reading
3.72 without being told; dragging the red handle moves X alone (1.51) and leaves
Y and Z where they were; two Cmd+Z presses walk both drags back to (0, 2, 0), all
of it persisted to `scene.json`; and a drag started off the gizmo still orbits
the camera and moves nothing.

**Scale, on build 102:** the same handles, under a mode the editor owns —
`GameHost::GizmoMode`, set by two buttons in the inspector and by W and R, which
is where every other editor puts them. A scale drag maps the same axis travel to
a factor: pulling a handle out by its own length doubles that axis, which is the
only mapping that feels the same at every distance, because the handle is a
constant size on screen. No axis can be driven to zero. The heads are drawn
bigger in scale mode, so the two are told apart without reading anything.

**Verified** on build 102: with Scale lit, dragging the green handle takes the
cube's Y scale from 1 to 1.61 and leaves its position at (0, 2, 0); the inspector
reads 1.61 without being told, the outline grows with the object, `scene.json`
gets the new scale, W lights Move again and shrinks the heads back, and Cmd+Z
returns the scale to 1.

### M5 — the edit survives

Two halves, and the milestone is not done with one.

**Persistence.** An edit commits into the project's authored scene, not into the
registry alone: `AiSceneGame` keeps the `SceneSpec` it loaded, applies the same
change to it POD-to-POD by name, and `SceneParser::SerializeSpec`s it into
`scene.json` from `Save()` — which today does nothing, because the scene was the
chat's to author. This is deliberately not a registry serializer (CLAUDE.md, and
P9's note: the registry can have simulated state baked into it). Because P1 feeds
that same JSON back as ground truth, the next AI turn sees the hand edit.

**Undo.** An editor-side stack of before/after transforms keyed by name, Cmd+Z
and Cmd+Shift+Z. Note for verification: modifier chords are not injectable
through `/input`, so the loopback check needs an `/exec` command or a test hook.

**Acceptance:** move a cube, go Home, reopen the project — it is where it was
left; ask the AI for an unrelated change and the moved cube stays moved; Cmd+Z
puts it back; Play → Stop does not resurrect the pre-edit transform.

**Landed as:** `SceneService` now keeps the `SceneSpec` the registry was built
from (`AuthoredScene()`, set by the one write path, `ApplyScene`) and
`WriteAuthoredTransform` writes the entity and that spec together — one is what
is drawn, the other is what is saved, and a write to either alone is an edit that
cannot be seen or cannot be kept. `IGame::SerializeAuthoredScene` hands it out as
text; `AiSceneGame` answers with `SceneParser::SerializeSpec`, and a game that
keeps its own files answers false, which is what Cities does.
`ProjectService::UpdateActiveScene` takes that text, replaces the copy the AI is
shown as ground truth, and writes the project to disk.

The editor commits once per EDIT SESSION — a field holding focus, and later a
gizmo drag — so typing `1`, `2`, `5` into one field is one step and not three.
`EditorUIProjectScene` keeps the undo and redo stacks, keyed by object NAME, reads
Cmd+Z and Cmd+Shift+Z in `ReadUndoChord` (refused outright while a text field has
focus, where the chord is the field's), and closes any open session on the way
Home, while the game is still loaded to be asked what it now says.

`GHOST_MODULE_ABI_VERSION` is 11; Cities was rebuilt and its 155 checks pass.

**Verified** on build 100, end to end: typing `2` into position Y and clicking
away logs `[Editor] Edited Red Cube` and puts `"y": 2.0` in the project's
`scene.json` on disk; Cmd+Z writes 5 back and Cmd+Shift+Z writes 2 again, both
persisted; going Home and reopening brings the cube back at 2; Play → Stop leaves
it at 2. And the whole point of the milestone, through a real `/exec` turn: asked
to *make the sphere green*, the model returned a scene with the sphere `#00FF00`
and the cube still at `y = 2` — the hand edit was in the ground truth it was
shown, so it built on it instead of overwriting it.

**Known edge:** quitting the app with a field still focused loses that last edit,
because the session that would have committed it never closes. Going Home, or
clicking anywhere outside the field, commits it.

### M6 — the list (optional, small)

A flat list of `ListObjects` names above the inspector, click to select. The
scene graph is flat — there is no parent component — so this is the hierarchy,
and it is what makes an object hidden behind another one selectable at all.

**Landed as:** `EditorUIProjectScene::DrawObjectList` in the top of the column, in a
`BeginScrollView` so a long scene scrolls rather than spills, with the selected
row lit; `GameHost::SelectObject` is what a row calls.

**Verified** on build 103: the AI scene lists `Yellow Sphere` and `Red Cube`, and
clicking the sphere — which is off the top of the view, unreachable by any click
in the viewport — selects it and fills the inspector with (0, 10, 0). Cities,
which reports no objects, shows the same list reading *No objects* above the same
empty inspector.

## Verification

The agent server, as always. Play OFF for everything but the Play checks.

1. `./ghost-engine-source/screenshot-debug.sh` after each `/input` click, with a
   frame between press and release (BendGUI triggers on release).
2. Both projects, every milestone: the AI scene project and Cities. Cities
   answers "nothing" until its own repo implements the surface — that is a pass
   for M1–M4, not a failure, and the acceptance for it is that the editor shows
   an empty inspector rather than behaving differently.
3. M5: inspect `ghost-engine-workspace/debug-data/projects/<id>/scene.json`
   between steps, and run a full AI turn through `/exec` afterwards.
4. Cities' own suite (`project-cities/run-tests.sh`) after any ABI bump.

## Out of scope

Creating and deleting objects from the editor, multi-select, copy/paste,
parenting, prefabs, material or script editing in the inspector, and the gizmo's
rotation mode (D3). Each is a plan of its own once selection exists.

## Conventions

`rules.md`: Allman braces, no single-line control blocks, descriptive names —
`SceneParser.cpp` is the exemplar. One commit per milestone after its
verification passes, and the ABI bump rides with M1.

## Log

### Status until 2026-11-15

> **Status: DONE** — written and finished 2026-09-21, the day
> `uniform-chrome.md` closed, with D1–D3 settled by the user the same day, each
> as recommended. M1 landed as build 94, M2 as 97, M3 as 99, M5 as 100, M4 as
> 101 and 102, M6 as 103. M5 was taken before M4, because once an edit was
> possible, losing it was the expensive part. What is left is the *Out of scope*
> list below, each item its own plan. File:line references are snapshots of both
> repos on 2026-09-21 — grep the symbol.
