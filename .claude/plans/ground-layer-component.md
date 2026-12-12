# A ground layer's look as a component

**Status:** active (2026-12-12): M1 to M4 merged into master (engine 2875ea79, Sands 94c5b5a4); the rows' ranges, found while the user tried the Desert's look, built and verified on branch `ground-layer-field-range`, not merged.

## Problem

The sand on Sands' Desert is the engine's ground layer (`GroundLayer.h`,
sands-engine.md E3): its ripples, large ripples, glitter, sheen, grain,
patches, crests and feet, shade colour, scarps, crumbs, the road's paint and
the rest, about 130 numbers and colours of `GroundLayerSpec`. None of them
can be set in the editor:

- The layer is not a component. A game lays it from C++
  (`SceneService::SetGroundLayer(name, spec)`; Sands' `SandsGame::LaySand`
  with `SandSpecOf`, 137 assignments in `SandsGame.cpp`), it is kept by name
  and "never saved" (`SceneService.h`), so the Inspector, which shows an
  object's components (`SceneGame::ReadComponents`), has nothing to show,
  and `scene.json` has nothing to keep.
- What can be tuned is tuned through the game while it runs: `game_sand`
  (an agent's command) and Sands' look page (H in Play, Sands plan G54),
  which writes `look-tuned.json` to the save folder, from where the numbers
  are copied into `SandSpecOf` by hand and the game rebuilt.
- The object it lies on is already selectable and inspectable: "Desert" in
  the Hierarchy, or a click on the sand in the Scene view (the heightfield
  branch of `ScenePicking::Raycast`). Its MeshRenderer, the clay under the
  sand (colour, texture, tiling, stochastic, normal and roughness maps), is
  edited in the Inspector already. Only the layer on it is out of reach.

This breaks scene-objects.md D1 in spirit: something the world draws, on an
object, that the editor does not know as a component.

## Goal

A `GroundLayer` component on an object, Unity-style, holding the layer's
LOOK: shown in the Inspector in groups, every field edited live, one undo
step, saved in `scene.json`, read by the Architect, settable by
`set_component_field` / `add_component` / `remove_component`. A game keeps
laying what only it knows (the grid its data is kept in, where its road
runs, the wind its dunes were blown by) and writes the texels as before;
the component says how the layer looks. A project with no C++ of its own
can put one on a plane and get sand (or snow) on it whole.

## Decisions

**D1: the user wants the desert's shader set from the editor** (the user,
2026-12-12: "çölün shader'ının özelliklerini editor'den ayarlamak
istiyorum"; the plan at their "Evet, plan yaz", after the component was
proposed over a game-exposed Inspector hook).

**D2: the spec splits into a look and a layout, by inheritance** (the
user's "Evet, başla", 2026-12-12, on the proposal). `struct GroundLayerLook` holds every field that says how the
layer looks; `struct GroundLayerSpec : GroundLayerLook` adds the layout. So
`spec.color`, `spec.rippleMetres` and every other read of a look field, in
the renderer, the shadow map and Sands, compiles unchanged, and the split
costs no churn. The LAYOUT is what a game's data decides about where things
are: `chunksX`, `chunksZ`, `texelsPerChunkSide`, `texelMetres`, `originX`,
`originZ`, `residentChunks`, `coverageTexelsPerChunkSide`, `beyond`,
`markTexelsPerChunkSide`, `residentMarkChunks`, `rippleWind`, the road's
line (`roadHalfWidthMetres`, `roadPoint`, `roadDegrees`), and, found as M1
was built, three numbers Sands takes from its own simulation:
`depthMetres` (its sand's depth, `SandDepthMetres`), `sidesFromMetres`
(where its clay floor is, `SandFootMetres`) and `pressedMarkMetres` (the
depth its tracks are written as a share of); everything else,
the road's colours, wear and dust among it, is the look. (`rippleWind` is
layout because Sands' dunes are blown by the same wind, `Wind.h`: a ripple
turned in the Inspector would lie against its dune. See D8.)

**D3: the component holds the look; absent is absent** (the user,
2026-12-12, after components.md D1 and scene-objects.md D1).
`{"type": "GroundLayer", ...}` in an object's `"components"`, an optional of
`EntitySpec` in `SceneSpec.h`, at most one, written with only the fields
that differ from `GroundLayerLook`'s defaults so the file stays readable.
An object without one has no layer unless a game lays one by name as today.

**D4: who wins when both say something** (the user, 2026-12-12). When an
object has the component, its look is the layer's look, whatever look a
game's `SetGroundLayer` spec carried; the game's spec gives the layout only.
When it has none, a game's spec is drawn whole, as now, so a game not yet
moved over (and every module built against the old ABI's behaviour) draws
the same. When it has the component and no game lays a layer, the engine
lays one on it with a default layout: one chunk over the object's mesh,
`beyond` Full, every texel whole, the wind along +x: the layer whole
everywhere, which is what a project without C++ wants.

**D5: a look is changed in place** (the user, 2026-12-12). A
`GroundLayer::SetLook(const GroundLayerLook&)` replaces the look and keeps
the texels, the marks, the pressed marks, the lines and the wetness, so an
Inspector edit is seen the next frame without the game writing its field
again (Sands' `LaySand` today makes a new layer and rewrites every chunk:
`WriteSand(true)`). The renderer already reads `layer.Spec()` each draw
(`SceneRenderer.cpp`, the layer's uniforms), so nothing there caches it;
M2 checks the shadow map's `SetCastersGroundLayer` the same way. A look
that fails `GroundLayer::Problem` is refused, and the field it came from
says why, as every Inspector field does.

**D6: the run's rule holds** (the run decision of CLAUDE.md, 2026-09-24).
An Inspector edit to the component while stopped is authored: written to the
entity's layer and to the `SceneSpec`, saved. One made during a run is the
world's only and Stop puts the look Play found back.

**D7: what becomes of `game_sand` and Sands' look page** (the user's
"Evet, başla", 2026-12-12, on this proposal): both keep their layout and engine-side numbers (bank,
fine ground, blend), and their look numbers go: the Inspector is where the
look is set, and `set_component_field Desert GroundLayer <field>` is the
agent's way. The look page's sand rows go with them, its scene light rows
(`game_look`) stay. The other way is to keep them as run-only tries that
Stop throws away (D6).

**D8: `rippleWind` is layout** (the user, 2026-12-12, on the proposal):
layout, so Sands' ripples always lie across the wind
its dunes were made by. The other way makes it look, editable, and Sands
writes its wind into the component once (and the two may then disagree).

**D9: the Inspector shows the look in folded groups** (the user,
2026-12-12, on the proposal). 124 rows in one card is a list nobody reads.
`ComponentField` gains a `group`; the GroundLayer card draws a row per
group as `GroundLayerLookFields` gives them (Basic, Light, Ripples, Large
ripples, Colour, Shade, Brush and contours, Scarps, Grain, Stones and
crumbs, Marks, Edge, Road, Wet, Flow), each folded but Basic, as a
component's card folds (`IsComponentCollapsed`), and the fold is
remembered per group as a card's is. Basic: color, roughness, grain,
grainMetres, edgeShade, rippleHeightMetres, rippleMetres.

## Milestones

**M1: the split and the component in the scene contract.** Every sync point
of the scene contract in one commit (CLAUDE.md "Conventions"):
- `GroundLayer.h`: `GroundLayerLook` and `GroundLayerSpec : GroundLayerLook`
  (D2), the comments moved with their fields.
- `SceneSpec.h`: `std::optional<GroundLayerLook> groundLayer` on
  `EntitySpec` (SceneSpec.h must not include entt; `GroundLayer.h` does not).
- `SceneParser.cpp`: read and write `"GroundLayer"`, only non-default fields
  written (D3), colours as `"#RRGGBB"` as `MeshRenderer`'s are.
- `ProjectTools`' scene check, `kArchitectSystemPrompt` (`AIService.cpp`),
  the template under `ghost-engine-source/templates/`, SCENE-OBJECTS.md and
  components.md: the component named and described.
- `GHOST_MODULE_ABI_VERSION` stepped (207 now): `SceneService` and the spec
  a game calls change. `GhostBehaviour.h` is untouched: a behaviour does not
  see the component (it may later, as a pointer like the others).
- Verify: a `scene.json` with a GroundLayer round-trips through
  `SceneParser` byte for byte; one with a bad field is refused by the check
  with its name.
- Built 2026-12-12 (`GroundLayerLookFields.h/.cpp`, the 124 look fields in
  15 groups, checked against `GroundLayerLook`'s members by a script; ABI
  208). Verified in the worktree's editor on a new project, two cubes with
  the component: an edit saved `scene.json` back with each field as given,
  the defaults left out (`grainMetres` 0.05), a colour that is no byte as
  `[0.5, 0.25, 0.125]`, and `rippleWind` and `sheen: "bright"` on the
  second dropped. The check's message for them was not seen: the parser's
  problems reach the Architect's `build` tool only.

**M2: the runtime lays it.** `SceneService::ApplyScene` lays the layer of an
object with the component (D4): with a game's layout kept by name when
`SetGroundLayer` gave one, else the default layout. `SetGroundLayer` with an
object that has the component takes the component's look (D4).
`GroundLayer::SetLook` (D5); `SceneService::SetGroundLayerLook(name, look)`
calls it and writes the authored spec (D6). The shadow map's caster layer
read checked for a cached copy.
- Verify: a new project, a plane with `{"type": "GroundLayer",
  "color": "#E87452", "rippleHeightMetres": 0.006}` and no C++: the sand is
  drawn whole on it, rippled (`/screenshot`). Sands untouched still draws as
  before, picture for picture (`render_frames` before and after, compared
  pixel by pixel with Blender's numpy).
- Built 2026-12-12. The default layout is one chunk of one texel, its
  coverage one cell (the first try, a coverage of 32 over one texel, was
  refused by `GroundLayer::Problem` and drew the bare mesh). Verified: the
  new project's cubes drawn in `#e87452` with ripples, patches and glints,
  no C++ of its own; Play and Stop (ApplyScene again, `SetLook` on the kept
  layer) drew the same. `ReadEntityComponents` falls back to the authored
  component when no layer could be laid, so an edit never drops it. Sands
  was not drawn before and after: it has no component, so its path is
  `SetGroundLayer` as before (D4); M4's comparison covers it.

**M3: the Inspector and the commands.** `SceneGame::ReadComponents` gives the
GroundLayer card's fields (Number, Color, Toggle; the layout's fields not
shown), grouped (D9); `WriteComponent` (the Inspector's and
`set_component_field`'s path) applies one through `SetGroundLayerLook`, one
undo step, saved. `add_component` / `remove_component` take `GroundLayer`
(Add Component's popup offers it). The editor-commands skill's rules for a
changed command's schema and answer.
- Verify: select Desert (`select_object`), `get_object` lists the
  GroundLayer card; `set_component_field Desert GroundLayer
  rippleHeightMetres 0.02` changes the picture the next frame, `undo` puts it
  back, `scene.json` holds it; the same in Play is gone after `stop`. By
  hand: a group unfolds, a number drags, a colour opens the picker.
- Built 2026-12-12: `ComponentField::group` (IGame.h, within ABI 208, which
  this branch stepped already), `SceneGame`'s GroundLayer card, write, Add
  and Remove, `SceneService::GroundLayerLookProblem`, the Inspector's group
  rows (`IsComponentGroupOpen`, `ShownComponentRows`), and `get_object`'s
  `group`. A colour row is written only when it differs from the one shown,
  so an edit of another row does not round a colour that is no byte.
  Verified on the test project (no Desert there; Sands is M4): `get_object`
  lists 124 rows in 15 groups; `set_component_field` of
  `rippleHeightMetres` 0.03 and `color` `#d8c8a0` changed the picture the
  next frame; `roughness` 5 was refused ("cannot use 5", and the log says
  why); two `undo`s put both back and `scene.json` kept `patchColor` as
  `[0.5, 0.25, 0.125]`; a colour set in Play was `#e87452` again after
  Stop; `remove_component` and `add_component` took it off and put a
  default one on (`{"type": "GroundLayer"}` in the file). By hand
  (`/input`): Basic open and the rest folded, Light unfolded by a click,
  the Inspector scrolled to Flow. A number dragged and the colour picker
  were not tried.

**M4: Sands moves over** (in Sands' repository, a branch of its own, after
the engine's M1 to M3 are on master, since the game compiles against them;
its own plan entry written then). Sands' current look, `MadeSandSpec()`'s
look fields, is written into its `scene.json`'s Desert as the component, and
`SandSpecOf` keeps only the layout (D2). `game_sand` and the look page as D7
decides.
- Verify: the Sands pictures (its look-study views, the six ground concept
  views) equal before and after, pixel for pixel; a hand edit in the
  Inspector survives a rebuild and a reopen.
- Built (Sands' G92, branch `sand-look-component`): the Desert holds the 86
  of `SandSpecOf`'s look fields that differ from the defaults, `SandSpecOf`
  the layout, `game_sand` the layout and the game's switches, the look page
  its Sand, Road and "Sand and road" colours gone (D7). Verified in this
  space's editor (GE 1267): five Scene-view stills of the stopped game, the
  project opened fresh each time, the same to the pixel; the six
  look-match play views within the noise of two runs of the master
  (`close` the same to the pixel); a field set by `set_component_field`
  written into `scene.json` at once, kept through a build and a reopen,
  and `undo` writing it back. Found: a still taken after a Play keeps the
  vehicles' and the character's shadows where they stopped, so the stills
  are compared between fresh opens; and an Inspector edit saves the whole
  scene in the writer's form, so Sands' `scene.json`, not in that form,
  changes in some 900 lines at its first (floats as float32's shortest
  text, a field at its default left out) with no value but the edited
  one changed.

## Acceptance

- In the editor, with Sands open: click the sand, or "Desert" in the
  Hierarchy; the Inspector shows a GroundLayer card under the MeshRenderer;
  changing its ripples, colours or glitter is seen at once, undone by
  Ctrl+Z, saved in `scene.json`, kept after a reopen, and gone after Stop
  when made in Play.
- Sands draws exactly as before the move (M4's pixel comparison).
- A project with no C++ gets a whole layer from the component alone.
- The Architect knows the component (prompt, check, template).

## Log

- 2026-12-12: planned at the user's word, after a look at how the Desert is
  drawn (its MeshRenderer in the Inspector, the sand laid by
  `SandsGame::LaySand`, tuned by `game_sand` and the G54 look page) and at
  `GroundLayerSpec`'s fields and `SceneService::SetGroundLayer`.
- 2026-12-12: the user approved D2 to D9 ("Evet, başla"). M1 and M2 built
  and verified on a new project in the worktree's editor (above); found on
  the way: `depthMetres`, `sidesFromMetres` and `pressedMarkMetres` are
  Sands' simulation's, so they joined the layout (D2), and a tab writes its
  own log, `engine_execution-<pid>.log`, where `[Scene]` lines are.
- 2026-12-12: M3 built and verified (above). A tab's log is its own
  (`engine_execution-<pid>.log`).
- 2026-12-12: merged into master (cfbf1828, count ec681183). M4 built and
  verified in Sands (its G92), on branch `sand-look-component` in both
  repositories, not merged.
- 2026-12-12: M4 merged into master (engine 2875ea79, Sands 94c5b5a4).
- 2026-12-12: the user, trying the Desert's look in the master editor, typed
  numbers the layer refuses; the Inspector wrote the box's number every frame
  and each refusal was logged, 850 lines. Built on branch
  `ground-layer-field-range` (module ABI 209): every number of
  `GroundLayerLookFields` carries the range `GroundLayer::Problem` gives it
  alone (101 of the 124 rows; the brush's and the contours' are unbounded),
  copied onto `ComponentField` (`least`, `most`, `isAboveLeast`,
  `IsInRange`); the Inspector writes no typed number outside it, its box
  bordered in the accent with the range at its right, and writes a number
  the game refused once until another is typed; SceneGame logs a refusal
  once while its reason holds; get_object answers `range`, and
  set_component_field refuses a value outside it, saying it. Verified on
  a copy of Sands' master in the worktree's editor (GE 1267): the ranges on
  the card, `grainMetres` 0 and `grain` 1.5 refused with "over 0" and "0 to
  1", `grain` 0.3 set, `roadDashMetres` 50 (past its period) refused twice
  and logged once; in the Inspector, `grain` typed as 1.5 shown with the
  accent's border and "0 to 1" and not written, then 0.3 written, no
  refusal logged.
