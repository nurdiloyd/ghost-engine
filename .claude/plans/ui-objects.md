# UI is objects: SpriteRenderer and TextRenderer

**Status:** done (2026-10-15).

## Problem

A game has no way to say "a label" or "a button". Cities draws its two
buttons from code, every frame, with BendGUI
(`project-cities/src/Systems/BuildHud.cpp`, called from
`CitiesGame::DrawHud`): rectangles in window points that no file names.
Nothing lists them (`SceneGame::ListObjects` walks the registry's
`NameComponent`s), nothing picks or outlines them, the inspector cannot touch
them, scene.json does not hold them, and the Scene view does not draw them —
by decision, not by accident: `GameHost::DrawActiveGameHud` returns before the
Scene view, because a HUD is a player's controls and that view hands the game
no input (CLAUDE.md, "The Scene view is the EDITOR's surface").

The Architect is worse off: it edits `scene.json` and `src/`, and the scene's
vocabulary is Transform, MeshRenderer, Collider, Rigidbody, Camera and
Behaviour. A score, a title, a "Start" button, a sign over a shop — none of
it exists for it. The one route is a `DrawHud` override in `src/Game.cpp`,
which is code the editor cannot see into.

And the runtime cannot draw a letter. The only text in the process is
BendGUI's: a bitmap bake of ASCII 32..126 at one size, laid out in window
points for widgets (`BendGUI::LoadFont`, `DrawText`). It is the editor's
font, for the editor's panels; a game's world is another place, drawn
through a perspective camera at every distance, in any language the game's
author writes.

## Goal

A game's UI is made of ORDINARY OBJECTS. Two renderer components join
MeshRenderer: a `SpriteRenderer` (a flat shape or image) and a
`TextRenderer` (a line of text). They are drawn by `SceneRenderer` in the
world like everything else, so they are listed in the Hierarchy, picked and
outlined in the Scene view, inspected and undone, saved in scene.json,
written by the Architect, and read and written by behaviours. There is no
canvas and no UI event system: a button is a sprite with a Collider and a
Behaviour that asks whether the pointer is over it, the way a clickable crate
would. The text is drawn by a package of the runtime's own — a font, a glyph
atlas and a layout — that includes nothing of BendGUI's. Cities' two buttons
become objects of its scene.json and `BuildHud` goes.

What this plan does not try to do is pixel-exact, screen-anchored UI. That
is what a canvas is for, and D1 says why it is left out.

## Decisions

- **D1. World space only; no canvas, no screen space.** A sprite or a text is
  where its Transform puts it, nothing else. UI that should stay on screen
  sits in front of the camera and moves with it: a game writes its UI's
  transforms right after its camera's (Cities, M5), and a behaviour reads the
  camera's pose (`Camera::Transform`, M3) and follows it. When parenting
  lands (components.md and cities-objects.md both list it as the next thing
  the flat scene lacks; its own plan) a UI object becomes a child of the
  camera and that code goes.
  Rejected: a `"space": "screen"` field on the component. It would make a
  Transform mean two things (metres for one object, points for its
  neighbour), the gizmo drag meaningless on one of them, and put the Scene
  view where Unity's overlay canvas puts it: drawing a screen rectangle in
  world units somewhere near the origin. The engine's rule is that an object
  is a name, a Transform and components, and everything the editor does
  follows from the Transform being a place in the world. Keep that.
  The cost, stated plainly: world-space UI is resampled through a perspective
  camera, never pixel-crisp as BendGUI's HUD is, and its apparent size is set
  by distance and field of view rather than in points. Both are acceptable for
  a game's UI (plenty of 3D games draw theirs in the world) and the Game view
  is always 16:9 (`DefaultViewportShape`, in the editor and in a player), so
  anchoring by arithmetic is stable: at distance `d` in front of a camera of
  vertical field of view `f`, the viewport spans `±d·tan(f/2)` vertically and
  `±d·tan(f/2)·16/9` horizontally. M4 tells the Architect exactly that.

- **D2. SpriteRenderer is its own component**, not a MeshRenderer with a quad
  and a flag. A sprite is unlit, drawn from both sides, casts and receives no
  shadow, is alpha-blended, and names shapes the engine draws itself; a mesh
  is lit, one-sided, shadowed and opaque. Four differences are four flags on
  MeshRenderer, or one component the Architect already knows the name of.
  Fields: `sprite` (`"square"`, the default; `"circle"`; `"rounded"`; or one
  of the project's image files, as a MeshRenderer's `texture` is), `color`
  (`"#RRGGBB"`, multiplies the image, white leaves it alone), `opacity`
  (1 default). The quad spans `2·scaleX × 2·scaleY` in the object's own XY
  plane and faces its own +Z, so a sprite given the camera's rotation faces
  the camera (a camera looks down its own −Z; the sprite's +Z points back at
  it). The three built-in shapes are drawn by the shader as signed-distance
  shapes over the quad, anti-aliased with `fwidth`: crisp at any size and any
  aspect, where a 256² texture of a rounded rectangle would stretch its
  corners on a 4:1 button. `"rounded"` rounds by a quarter of the shorter
  side. An image the project does not have draws as the flat shape and is
  complained about once, as a missing mesh is (`AssetService::reportedMissing`).
  Its box for picking, outline and Collider is the box its scale spans, as
  every object's is (`ScenePhysics::Raycast`, `SceneGame::ReadBounds`), so a
  sprite is authored with a small `scaleZ` (0.01): a slab, not a plane, which
  keeps the ray test's arithmetic as it is.

- **D3. TextRenderer** draws one line of text through the runtime's own text
  package (D8). Fields: `text` (UTF-8, as the JSON holds it), `color`
  (`"#FFFFFF"` default), `size` (the line height in world units, 0.5
  default), `align` (`"center"` default, `"left"`, `"right"`: where the
  object's origin sits on the line). The text lies in the object's XY plane
  facing +Z, its line centred vertically on the origin, and is NOT scaled by
  the Transform's scale: a label on a wide button must not stretch with the
  button, and a text's size is its own number. So a text-only object's scale
  is only the box it is picked by, the rule a Camera's scale already follows
  (SceneSpec.h, `CameraSpec`). `ReadBounds` outlines the measured rectangle of
  the text instead of the scale's box, the way a generated mesh is outlined by
  its own bounds — what is drawn is what is outlined.
  Every character the font has is drawn, Turkish letters included: the text
  is decoded from UTF-8 and glyphs are baked on demand (D8), so there is no
  range to run out of. A codepoint the font lacks draws its `.notdef` box,
  which is how a missing glyph is noticed rather than silently dropped.

- **D4. Both are drawn in the see-through pass, by one unlit program.** The
  pass exists (`SceneRenderer::Render`, `seeThrough`: alpha-blended,
  depth-tested, not depth-written, farthest first) and the rules are the
  ones Cities' `OverlayRenderer` already draws its ghosts by. Sprites and
  texts join that list with the same distance key, so the opaque world hides
  them and they layer over each other by distance; within one object the
  sprite is drawn before the text. (In a path-traced frame see-through meshes
  are the tracer's, so a sprite behind one is drawn over it: path-tracing.md
  D1 accepts that.) That makes ONE object a button:
  SpriteRenderer (background) + TextRenderer (label) + Collider (its area)
  + Behaviour (what it does). Neither casts a shadow (`DrawShadowMap` skips
  them as it skips what has opacity below 1) nor receives one. A second,
  small GLSL program (position, uv; colour, shape or texture or glyph
  distance) rather than the lit one with its lighting switched off: the lit
  program's inputs — normals, the shadow map, the material — are all things
  a sprite has not got. Text is the same program's third mode, reading the
  glyph atlas's distance field (D8) and thresholding it with a `fwidth`
  smoothstep, which is what makes a letter crisp at every distance from one
  bake. Opaque rendering does not change: the acceptance has a pixel diff on
  the existing fixture scenes to prove it.

- **D5. No Button component, no event system; the pointer reaches a
  behaviour.** The behaviour API today reads keys only (`ghost::Input`, keys
  through `HostApi::isKeyDown` and friends) and a ray from a point
  (`Scene::Raycast`, which never meets the asking entity). M3 adds:
  `Input::PointerX()`/`PointerY()` (the pointer as fractions of the Game
  view, 0..1 left to right and top to bottom; off the view or gate shut:
  −1), `Input::PointerDown()`/`PointerPressed()`/`PointerReleased()` (the
  left button, with the same edge rules as keys), `Scene::PointerOver(outName)`
  (the first entity with a Collider under the pointer, the ASKING ENTITY
  INCLUDED — it is not a ray from inside a body, so the self-exclusion of
  `Raycast` has no reason here; false with no camera, off the view, or
  while the gate is shut), and `Camera::Transform(outTransform)` (the pose of
  the camera the Game view is drawn through, false with none). A button's
  behaviour is then four lines: pressed, over, is it me, do it; hover is the
  same without the press. Every read goes through `Input`'s gate exactly as
  keys do, so a stopped game's buttons are as deaf as an inert HUD and the
  Scene view's are too — the decision that started this stays whole.
  Writable from a behaviour: `entity.spriteRenderer->color` and
  `entity.textRenderer->text` and `->color`, pointers null when absent, as
  `meshRenderer` is (components.md D4). `GHOST_BEHAVIOUR_ABI_VERSION` 4 → 5.
  A game that is a `SceneGame` subclass (Cities) gets the same two writes as
  run-time methods beside `WriteEntityTransform`: `SceneService::WriteEntityText`
  and `WriteEntitySpriteColor`, the run's world only.

- **D6. The Architect learns the two components and three recipes**: a
  label; a button (one object, four components, the behaviour sketched);
  and "UI that stays on screen": placed in front of `Main Camera` by D1's
  arithmetic, with a `FollowCamera` behaviour (fields: the offset in camera
  space) for a camera that moves. `ProjectTools::SceneProblems` adds one
  line: a sprite naming an image the project does not have. No check on
  text content.

- **D7. `IGame::DrawHud` stays.** It draws the "No camera" notice
  (`SceneGame::DrawHud`), and a game that wants a crisp, code-drawn HUD may
  keep one. What changes is that nothing a project AUTHORS needs it.
  *Reversed 2026-11-08 by game-ui.md D1 (the user's): BendGUI is the
  editor's alone, so no game draws a HUD with it, `DrawHud` goes in that
  plan's M4, and "No camera" becomes the editor's.*

- **D8. Text is a package of the runtime's own, and BendGUI is not touched.**
  BendGUI is the application's GUI — widgets in window points, one bake at
  one size, as a toolkit for panels should be. The world needs the opposite
  of each: glyphs that hold up at any distance through a perspective camera,
  any character a game's author types, measured in world units. So the
  runtime gets `ghost-engine-source/src/Runtime/Text/`, three classes and
  nothing else:
  - `Font` — opens a TTF, answers metrics (ascent, descent, line gap, the
    advance and kerning of a codepoint pair) and rasterises one glyph as a
    SIGNED DISTANCE FIELD (`stbtt_GetCodepointSDF`). CPU only; no GL.
  - `GlyphAtlas` — one R8 GL texture that glyphs are packed into ON DEMAND:
    the first time a codepoint is laid out, its distance field is rasterised
    and shelf-packed into the texture, and its cell remembered. No range is
    chosen up front; a text in Turkish, Greek or with a € bakes what it
    uses. One atlas per font; 1024² to start, grown by re-packing when it
    fills (rare: a few hundred glyphs fit). MAIN THREAD ONLY.
  - `TextLayout` — UTF-8 in, positioned glyph quads out: each with its
    rectangle in a space where the LINE HEIGHT IS 1 (so `size` is a plain
    multiply), its uv in the atlas, kerning applied, aligned left, centre or
    right about x = 0, the line's vertical centre at y = 0. Also the measure
    the outline needs (`Width`). Pure arithmetic over `Font` and
    `GlyphAtlas`; what draws it is `SceneRenderer`'s business.
  The package includes glad, glm and stb_truetype — no `Contexts/`, no
  `BendGUI.h` — so a second consumer could lift it out whole. It sits inside
  the runtime rather than beside BendGUI as a repository-level package
  because it has one consumer and the runtime is a shared library already;
  a `ghost-text-source/` with its own CMake target and bundle step is the
  alternative, taken when something outside the runtime wants it.
  stb_truetype is the ONE vendored copy, `bend-gui-source/src/stb/
  stb_truetype.h` (v1.26, which has the SDF rasteriser), declared here and
  linked against the one implementation BendGUI compiles — the arrangement
  `Infrastructure/TextureLoader.h` already has with `stb_image`, under the
  rule that vendored code is never edited or duplicated (CLAUDE.md
  "Conventions"). That is a link to a public-domain rasteriser, not to
  BendGUI: no BendGUI symbol, header, atlas or font is used. (The other
  route, a second copy compiled `STBTT_STATIC` in the package, is what to do
  if the package ever leaves the repository.)
  The font is the runtime's own file, `ghost-engine-source/assets/fonts/
  GoogleSansFlex-Regular.ttf` — a copy of the face the editor draws with, so
  the world and the panels agree, but owned and loaded by the runtime, and
  copied into both bundles' Resources beside the icons (the editor's
  POST_BUILD and `GhostPlayer`'s, CMakeLists.txt) where `PlatformService`'s
  chdir makes it a relative path. All four bundled faces cover Latin
  Extended-A (checked 2026-10-13: ş ğ ı İ Ş Ğ ö ü ç € are all in GoogleSans
  Flex, Roboto and Gabarito). A `font` field naming a project's own TTF is
  out of scope but the package is shaped for it: `Font` is a class, not a
  singleton.

## Milestones

Each lands as one verified commit; engine milestones before Cities' (the
module contract rule, CLAUDE.md "Conventions"). The engine's existing
fixture scenes under `ghost-engine-workspace/debug-data/` are screenshotted
before M1 as the baseline for the opaque-unchanged diff.

### M0 — Decisions

The user confirms or overrides D1–D8, D1 and D3 above all (no screen space;
text not scaled by the Transform), and D8's placement (inside the runtime
versus a repository-level package). Nothing is written before that.

### M1 — SpriteRenderer end to end

- `SceneSpec.h`: `SpriteRendererSpec` (sprite, colorHex, opacity) and
  `SpriteRendererEditSpec`; `EntitySpec::spriteRenderer`,
  `EntityEditSpec::spriteRenderer` (optionals, like `camera`).
- `SceneParser.cpp`: `kSpriteRendererType`, read (`ReadSpriteRendererEdit`),
  merge, write (fields omitted at their defaults, as a Collider's restitution
  is), and the unknown-component problems path unchanged.
- `Infrastructure/Components.h`: `SpriteRendererComponent`;
  `SceneService::ApplyScene` emplaces it (`SpriteRendererOf`, beside
  `CameraOf`); `WriteAuthoredComponents` round-trips it.
- `SceneRenderer`: the unlit program (`EnsureResources`), a unit XY quad in
  `MeshLibrary` (beside `BuildGround`, facing +Z, uv 0..1), the built-in
  shapes in the fragment shader, and the entries in `seeThrough` (a draw
  kind beside mesh and generated). `DrawShadowMap` skips sprites. GL state
  after the pass as it is now (nothing to put back; GameHost does).
- `SceneGame`: `kSpriteRendererType` in `ReadComponents` (sprite as a Text
  field, like a mesh's name; colour; opacity), `AddableComponents`,
  `WriteComponent` (opacity clamped as a MeshRenderer's is), `AddComponent`,
  `RemoveComponent`. Picking and outline need nothing: the scale's box.
- `GHOST_MODULE_ABI_VERSION` bumped (Components.h and SceneService changed).
- Verify, with a test scene written while the project is closed: three
  sprites (square, circle, rounded in three colours) and one from a PNG in
  `assets/`, in front of the Main Camera. `/screenshot` + `pixels-debug.py`:
  the circle's corner pixels are the sky colour and its centre the sprite's;
  the rounded one's corner is the sky and its edge midpoint the sprite's;
  the PNG's pixel matches the file. The Scene view shows the four; `/objects`
  lists them; the inspector changes a colour and Cmd+Z puts it back; the
  saved scene.json names only the fields set. The baseline fixtures diff to
  zero pixels.

### M2 — The text package, then TextRenderer

Two commits: the package alone, proven without a scene, then the component
on top of it.

- `src/Runtime/Text/Font.{h,cpp}`, `GlyphAtlas.{h,cpp}`, `TextLayout.{h,cpp}`
  as D8 describes; `Font.cpp` declares stb_truetype as `TextureLoader.cpp`
  declares stb_image. The SDF parameters (glyph height in the atlas, padding,
  `pixel_dist_scale`) are constants in `GlyphAtlas.cpp` with the reasoning
  beside them; 32 px glyphs with 4 px of padding is the starting point, and
  a 1024² atlas then holds about a thousand.
- `ghost-engine-source/assets/fonts/GoogleSansFlex-Regular.ttf`, copied into
  both bundles (CMakeLists.txt POST_BUILD for the editor, and for
  `GhostPlayer`, before the version step — the order rule). The runtime
  loads it lazily, on the first text drawn, on the main thread.
- A headless check, in the shape of the physics harness
  (headless-physics-harness memory): compile `Font` and `TextLayout` alone
  against the TTF and assert the numbers — "Build Road" laid out at line
  height 1 measures what the font's advances and kerning say it should; a
  UTF-8 "Yol Yap — ş ğ ı" decodes to the right codepoints and the layout
  has one quad per glyph; centre alignment puts the midpoint at x = 0; an
  unknown codepoint yields the `.notdef` quad. `GlyphAtlas` is GL and is
  checked by the component's pixels below.
- Then the component: `TextRendererSpec` beside the sprite's in SceneSpec,
  parser, `TextRendererComponent`, apply, inspector (text, colour, size,
  align as a Choice), add/remove — as M1.
- `SceneRenderer`: a text's quads come from `TextLayout`, scaled by `size`,
  placed by the Transform's position and rotation only, through the unlit
  program's glyph mode (distance from the atlas, smoothstep around the edge
  value widened by `fwidth`); one draw per text. A text's distance key is
  its origin's, and it is drawn after its own object's sprite.
- `SceneGame::ReadBounds`: a text-only object's outline is its measured
  rectangle (`TextLayout::Width` by `size`), turned and placed by the
  Transform; an object with a sprite keeps the sprite's box.
- `SceneService::WriteEntityText` / `WriteEntitySpriteColor` (run-time,
  world only, like `WriteEntityTransform`).
- Verify: a label "SKOR 0" over a sprite and a second label "Yol Yap ş ğ ı
  İ ö ü ç". Pixels: the text's colour is present inside the measured box
  and absent in a row just above it; every letter of the Turkish label has
  ink (a column sample through each glyph's cell); the same label at four
  times the distance still has sharp edges (the transition from text colour
  to background spans at most two pixels, `pixels-debug.py line`); the
  Scene view outline follows the measured width when the text is edited in
  the inspector.

### M3 — The pointer and the camera reach a behaviour

- `GhostBehaviour.h`: `Input::Pointer*`, `Scene::PointerOver`,
  `Camera::Transform`, `ghost::SpriteRenderer` / `ghost::TextRenderer` on
  `Entity`; `GHOST_BEHAVIOUR_ABI_VERSION` 5.
- `SceneService.cpp`: the host table (`kBehaviourHost`) gains the pointer
  functions, implemented from `Input::MouseX/Y` (window points, gated),
  the viewport the game was last drawn into and `SceneRenderer::LastView`
  — the same unproject Cities' `OverlayRenderer::GroundPointUnder` does,
  then `ScenePhysics::Raycast` with `RayTargets::Colliders` and no ignored
  entity. `GameFrame` (IGame.h) carries the window-point viewport to get it
  there; module ABI bumped again. The dispatch copies the two new
  components in and checks the writes out (a colour that does not parse is
  refused, as `meshRenderer->color` is).
- Verify: a test project with a button whose behaviour turns it green and
  writes "CLICKED" into a label. `/input` click on it while playing does
  both (`/objects` cannot read colours: pixels can); the same click while
  stopped does nothing; the same click in the Scene view does nothing.
  `POST /release` after.

### M4 — The Architect, the template, the docs

- `kArchitectSystemPrompt` (AIService.cpp): the two components in the
  COMPONENTS list, the three recipes of D6 with a worked example (a button
  0.9 wide at the top-left of a 50° camera at 1 m: the arithmetic written
  out, since worked examples are what the model copies — rotation plan
  lesson), and a FollowCamera behaviour source the model can paste.
- `ProjectTools::SceneProblems`: the missing-image line.
- `templates/scene-game/src/behaviours/README.md`: the pointer API.
- components.md (the components list), CLAUDE.md ("An AI-scene object is a
  name and a components array": add the two; the repo map's runtime line
  gains the text package), README.md, ARCHITECTURE.md, and
  `GhostBehaviour.h`'s header comment. Same commit as the prompt (CLAUDE.md
  "Changed the scene contract?").
- Verify with `/exec`: "add a Start button at the top left that turns green
  when clicked" lands as objects in scene.json and a behaviour file, builds,
  and the click works as in M3.

### M5 — Cities' buttons are objects

- `scene.json`: "Build Road" and "Build Building", each SpriteRenderer +
  TextRenderer + Collider, placed where `BuildHud::Layout` put them, in
  front of the camera's authored pose.
- `CitiesGame::Update`: after `WriteCameraToScene`, the two objects are
  written to their camera-space offsets (`Scene().WriteEntityTransform`), in
  the same Update, so there is no frame of lag behind the camera; labels
  through `WriteEntityText` ("Road Mode: ON"), the active one's colour
  through `WriteEntitySpriteColor`. Hover as a colour too.
- `pointerOverUi` becomes "the pointer's ray meets one of the two" (the
  same unproject `GroundPointer` uses, then `ScenePhysics::Raycast` over
  colliders), and a click on one toggles its tool. `BuildHud` is deleted;
  the status readout under the buttons either becomes a third TextRenderer
  object written each frame or stays in `DrawHud` — decided at M5 on how it
  looks.
- Cities' `city.json`/`CitySave` must carry the two objects or regenerate
  them: whichever `CityScene` does for the camera object, the same for these.
- Verify: the Hierarchy lists both; the Scene view shows them as two slabs
  in front of the camera outline; Play, click "Build Road", draw a road
  across the screen through the button's rectangle: the road starts beside
  the button, not under it; Stop puts the labels back.

## Acceptance

- A scene.json with SpriteRenderer and TextRenderer objects draws them in
  both views, lists, picks, outlines, inspects, undoes and saves them; one
  without them saves byte-identical to before.
- The baseline fixture screenshots diff to zero pixels after M1 and M2.
- A Turkish label draws every letter, and stays sharp-edged at four times
  the distance of a readable one.
- `src/Runtime/Text/` includes no `BendGUI.h` and no `Contexts/` header, and
  BendGUI's sources are unchanged by this plan.
- A sprite button with a behaviour answers the pointer only in the Game view
  while playing.
- The Architect makes a working button from one sentence.
- Cities' two buttons are in the Hierarchy, `BuildHud.cpp` is gone, and a
  road cannot be started through a button.

## Out of scope

- Screen-space UI, anchors, layout groups, a canvas of any kind (D1).
- Parenting (its own plan; the thing that will retire M5's follow code).
- 9-slice sprites, sprite sheets, animation, sorting-order fields.
- A `font` field (a project's own TTF), bold or italic faces, wrapping,
  multi-line text, right-to-left scripts, colour emoji.
- Input fields, sliders, toggles; drag and drop.
- Lit sprites, sprites that cast shadows.
- Replacing BendGUI's own text drawing with the package: the editor's panels
  are BendGUI's and stay so.

## Log

### Status until 2026-11-15

> **Status: DONE (2026-10-15)** — D1–D8 confirmed by the user 2026-10-13 as
> recommended, D8 inside the runtime at `src/Runtime/Text/`. Engine branch
> `ui-objects` (worktree `../project-engine-ui-objects`): M1 4c67d67
> (SpriteRenderer, module ABI 40), M2 f612aa8 + a97a104 (the text package,
> namespace `GhostText`, then TextRenderer, module ABI 41), M3 a36ff2c
> (pointer and camera reads, behaviour ABI 5, module ABI 42), M4 66de6ed (the
> Architect, the scene check, the template, the docs). Cities branch
> `ui-objects`: M5 3807da2 (CityButtons replaces BuildHud). Neither branch is
> merged or pushed. Every acceptance line below was verified (each commit's
> body has the numbers).
>
> Where it differs from the text below: the font is the bundled
> `GoogleSansFlex_9pt-Regular.ttf`, which lays out unkerned because its pairs
> are in GPOS extension lookups stb_truetype 1.26 does not read (Font.h); the
> window-point viewport reaches SceneService from `IGame::Render`
> (`SceneService::UsePointerView`), not a new `GameFrame` field, and Input
> gained a step latch for the left button; FollowCamera takes no fields (a
> behaviour cannot read them) and keeps the placement the scene authored; the
> Cities buttons are found by the engine's pointer ray
> (`SceneService::PointerOverForBehaviour`) and the status line is a third
> object, "Build Status". Left open: BendGUI's inspector cannot show non-ASCII
> text (its own ASCII bake), and the editor grid draws over sprites in the
> Scene view (they write no depth, as D4 has it).
