# Shadows any game can cast

**Status:** done (2026-09-27).

## Problem

`rendering.md` gave the AI scene a sun that casts shadows (M3 there), and Cities
none. That was the plan's scope — "the AI scene is the customer for everything
after M1" — because every game draws with its own renderer: the AI scene with
the engine's `SceneRenderer`, Cities with `CityRenderer` in `project-cities/`,
which its own header calls "deliberately not the engine's SceneRenderer". Only
M1 there, GameHost's anti-aliased target, reaches every game, which is why a
Cities screenshot today has smooth edges and no shadows.

Cities' lit shader (`project-cities/src/Rendering/CityRenderer.cpp`,
`kLitFragmentShader`) is where the engine's was before that plan: Lambert from a
fixed direction `(0.35, 1.0, 0.45)`, `shade = 0.55 + 0.45 * lambert`, no shadow
map. A building's footprint does not darken the road beside it, and a car
reads as a coloured box floating over the asphalt at the rig's steeper zooms.

Copying the shadow code into `CityRenderer` would work and would leave two
shadow implementations to keep in step — two sets of bias constants, two region
fittings, two receiver shaders. Everything the shadow needs is already general:
the depth pass draws any vertex array whose position sits at attribute 0 (the
`MeshLibrary::BindVertexAttributes` layout, which Cities' `DynamicMesh` shares),
and the receiver is one GLSL function over a sampler and a matrix. It only lives
inside `SceneRenderer.cpp` because that was the one customer.

## Goal

The shadow machinery lives in the runtime, beside `MeshLibrary`, `DynamicMesh`,
`TextureLoader` and `GLProgram` — the things `CityRenderer`'s header already
lists as what the two renderers share. `SceneRenderer` draws its shadows through
it and looks exactly as it does now. Cities draws its buildings', cars' and end
markers' shadows through it, onto the ground, the roads and the lane paint, in
both views, at every zoom the rig allows — and otherwise looks exactly as it
does now. Every step is accepted on sampled pixels, as `rendering.md`'s were.

## Decisions to take first

**D1 — what does the runtime lend?** A class each renderer owns, a runtime
service with one shared map, or a whole lighting library. **Recommended: a class
each renderer owns** — call it `SunShadowMap` — holding the depth texture and
its framebuffer, the depth program, the region fitting and the receiver GLSL.
One map per renderer costs nothing (one game runs at a time) and needs no
registration, lifecycle or `Contexts` entry; a renderer builds it in its own
`Load`/`EnsureResources` and releases it in its own `Unload`/`Shutdown`, like
`MeshLibrary`. A lighting library — linear light, the tone curve, materials —
is D4's question, not this one's.
*Decided 2026-09-27: a class each renderer owns, as recommended.*

**D2 — where do Cities' casters come from?** `CityRenderer` is immediate: the
game calls `DrawBox`, `DrawGround` and `DrawMesh` during `BeginOpaquePass`, and
each draws at once (`CitiesGame::Render`). A shadow map has to exist BEFORE the
first lit draw. **Recommended: record the opaque pass and replay it** — the
draws are queued (mesh, model, colour, whether it casts), and
`BeginTransparentPass` flushes them: the caster pass, then the lit pass. No call
site in `CitiesGame`, `RoadNetworkRenderer`, `TrafficSpawner`, `BuildingPlacer`
or `GhostPreview` changes. The alternatives: ask every call site to draw twice
(each learns about passes), or shade with LAST frame's map (a frame of lag,
visible under a moving car). What casts: `DrawBox` — buildings, cars, the
highway's end markers. `DrawGround` and `DrawMesh` only receive: they are the
ground, the asphalt and the lane paint (`RoadNetworkRenderer::DrawOpaque` draws
the paint as its own opaque mesh), all lying flat, and a flat surface casting
onto the one under it is acne and nothing else — so a car's shadow crosses the
dashes as it crosses the asphalt, through the lit pass. Nothing in the
transparent pass casts: node marks and tool ghosts.
*Decided 2026-09-27: record the opaque pass and replay it, as recommended.*

**D3 — what region does Cities' map cover?** The AI scene's Game view covers a
fixed 12 m around its stage; Cities' ground is 200 m (`CitiesGame::GroundSize`)
under a rig that zooms from a 6 m to a 50 m arm (`CityCameraRig` `MinZoom`,
`MaxZoom`). **Recommended: follow the camera, with a 4096 map for Cities.** The
Game view's region is centred on the rig's focus point with a radius of about
twice its arm length; the Scene view's on the editor camera's focus, 1.5 × its
distance, as the AI scene's Scene view already is. The city is built small —
roads a metre wide, cars 0.4 × 0.3 × 1 m (`assets/config.json`, `CarSize`) — so
the texel has to be measured against a car. At 2048 texels the Game view's
region comes to about 1 cm a texel at the rig's 6 m arm, 5 cm at its starting
25 m and 10 cm at 50 m (a car four texels wide), and about 25 cm at the Scene
view's opening framing of the whole ground, where a car is under two texels and
its shadow would flicker. The map size is a constructor argument (D1), and
Cities asks for 4096 — about 13 cm there, 64 MB of 32-bit depth — while the AI
scene keeps 2048. M3 measures both ends before this is taken as settled.
Cascades are out of scope (below).
*Decided 2026-09-27: follow the camera, 4096 for Cities, as recommended.*

**D4 — does Cities' lighting change?** **Recommended: no — only the shadow is
added.** Cities keeps its own gamma-space `0.55 + 0.45 * lambert`, matched by
eye against the Unity original, and the shadow takes away the Lambert term only:
`0.55 + 0.45 * lambert * visibility`. Moving Cities to the engine's linear light
and tone curve is a look change against that reference, and a decision of its
own if it is ever wanted.
*Decided 2026-09-27: only the shadow is added, as recommended.*

## Milestones

### M0 — baselines, before anything is built

`rendering.md` learned it the hard way: a build deletes the previous numbered
bundle, and the display scale can change mid-session, so a "before" cannot be
re-shot later. Before M1's first build, screenshot at the current scale: the
`render-test` fixture and the three scene projects in `debug-data`, both views;
Cities in both views, stopped, at the rig's starting state. Note the scale
(screenshot width / 1280) in the plan.

**Acceptance:** the files exist, and the log names the build that took them.

*Landed as* 24 screenshots in
`ghost-engine-workspace/debug-data/screenshots/shared-shadows/m0/`, beside the
scripts that took them (`drive.py`, `pass.py`, `diffdirs.py`: open a project by
clicking Home's rows until the log's `Loading game:` and `/objects` names say it
is the one wanted, confirm the view from the toggle's own pixels before every
capture). All nine engine-scene projects in `debug-data` in both views —
`render-test` and the three scene projects the milestone names, and the five
`rotation-*` fixtures besides — and Cities in both views twice: once on the
user's own `city.json` (six roads, no buildings; `cityorig-*`), and once on a
test city (`citytest-*`, the same roads plus ten buildings of the catalogue's
four stacks at scale 1, turned 0 to 0.9 rad, placed so their shadows will
fall on ground, asphalt and lane paint in both opening frames — the trunk, the
roads at z = 17.3 and −16.4, and the ground beside them). The test city is
also shot at the rig's 6 m and 50 m arms, stopped (Play, the wheel, Stop, four
seconds for the easing). The user's `city.json` is kept beside the
screenshots as `city.original.json` and goes back when M3 is done; the test
city is `city.test.json`, written while Cities is closed.

*Verified* 2026-09-27, build 144 (built from 21e2a5e; HEAD was docs only), on
a Retina display: the window is 1280×752 points and every screenshot
2560×1504 pixels, scale 2.00. The whole pass, run a second time on the same
build, diffs at ZERO pixels in all 22 views at an opening camera — so a zero
diff after M1 means the same picture, not a lucky one. The two zoomed views
differ from their repeat in 10 and 24 pixels, all on edges: the rig eases its
arm by `1 − exp(−8 dt)` a frame and stops a few ulps short of its target
along a path the frame times choose, so those two are compared away from
edges only. Going Home from the user's city wrote it back byte for byte; the
test city comes back with its floats at float precision (1.6 →
1.600000023841858), which reads back to the same floats.

### M1 — the helper, and the AI scene moved onto it (engine)

- `ghost-engine-source/src/Runtime/Contexts/Game/SunShadowMap.{h,cpp}`, beside
  `MeshLibrary`. Moved out of `SceneRenderer.cpp`, not rewritten: the constants
  (`kShadowMapSize` as the default size, `kShadowCasterReach`,
  `kShadowNormalOffsetTexels`, `kShadowSlopeBias`, `kShadowConstantBias`),
  `SunViewProjection` with its texel snapping, the depth program, the texture
  and framebuffer creation, the state save/restore of `DrawShadowMap`, and
  `kShadowLookupGlsl` (`SunVisibility`).
- The shape, to be refined against the code: `BeginCasters(sunDirection, centre,
  radius)` binds the map inside whatever target is bound and hands back the
  light's view-projection; `SetCasterModel(model)` before each of the game's own
  draw calls (so indexed draws, DynamicMesh draws and built-in meshes all work);
  `EndCasters()` puts back the framebuffer, viewport and scissor it found;
  `ReceiverGlsl()` is the function to splice into a fragment shader after its
  `#version` line; `BindReceiver(program, textureUnit)` sets `u_shadowMap`,
  `u_lightViewProjection` and `u_shadowNormalOffset` on it and binds the map.
  Region helpers: a fixed sphere, and one around a camera's focus and distance.
- `SceneRenderer` owns one and draws through it: `DrawShadowMap` becomes a loop
  of `SetCasterModel` and draws between `BeginCasters`/`EndCasters`, the object
  and catcher programs splice `ReceiverGlsl()`. The catcher stays the AI
  scene's — a floor for a view that has none — but uses the helper to receive.
- `GHOST_MODULE_ABI_VERSION` bumped: a runtime API games will call is new, and a
  module built against it must not load into an engine without it. New `.cpp`,
  so `export-debug.sh --reconfigure`.

**Acceptance:** every M0 screenshot of the AI scenes diffs at ZERO pixels
against the same view on the new build — the move changes no arithmetic. Cities
rebuilt against the new ABI, its 155 checks pass, and its two views diff at zero
pixels (it does not use the helper yet).

*Landed as* `SunShadowMap.{h,cpp}` in `src/Runtime/Contexts/Game/`, moved out
of `SceneRenderer.cpp` expression for expression: the receiver GLSL
(`ReceiverGlsl()`, which declares `u_shadowMap`, `u_lightViewProjection`,
`u_shadowNormalOffset` and defines `SunVisibility`), the depth program, the
texture and framebuffer, `SunViewProjection` with its texel snap (now taking
the map size), the four bias and reach constants, and the state
save/restore. The shape is the plan's: `BeginCasters(sunDirection, region)`
works out the light's view-projection and the normal offset, notes the
framebuffer, viewport and scissor it found, binds the map and makes the depth
program current; `SetCasterModel(model)` before each of the renderer's own
draw calls; `EndCasters()` gives the target back; `BindReceiver(program,
unit)` sets the three uniforms on the program in use and binds the map on the
unit; `ReleaseReceiver(unit)` unbinds it. The size is a constructor argument
(`DefaultMapSize` 2048); a region is `Region {center, radius}`, a fixed one
written as such and one that follows a camera from
`AroundCamera(focus, eye, radiusPerDistance, minimumRadius)`. `SceneRenderer`
owns one: `DrawShadowMap(sunDirection, region)` is its caster loop between
Begin and End, the object and catcher programs splice `ReceiverGlsl()` and
call `BindReceiver` on unit 1 (`kShadowTextureUnit`), and the Scene view's
region policy (`kSceneShadowRadiusPerDistance`, the stage radius as the
floor) stays the AI scene's. ABI 23 → 24. Named in CLAUDE.md and
ARCHITECTURE.md.

*Verified* 2026-09-27, build 145 against M0's build 144, at 2× (2560×1504),
by the same scripted pass: all nine engine-scene projects in both views — 18
views — diff at ZERO pixels, and the log reads "Shadow map 2048x2048" as
before. Cities rebuilt against ABI 24: 155 checks, 0 failed, and the module
loads. Its opening views diff at ZERO pixels on both cities — the user's
(`cityorig-*`) and the test city (`citytest-*`) — and the test city's 6 m and
50 m views equal build 144's second run at zero pixels too (its first run
differs from both by the 10 and 24 edge pixels M0 put down to the rig's
easing). The two new files and `SceneRenderer.cpp` compile clean under
`-Wall -Wextra`.

### M2 — Cities records its opaque pass (Cities)

`CityRenderer`'s opaque draws are queued instead of issued — the built-in mesh
or `DynamicMesh` they name (by reference, valid for the frame: the road
renderer owns its meshes across frames), the model, the colour, whether it
casts — and flushed at `BeginTransparentPass` exactly as they drew before. No
shadow yet: this milestone is a refactor with its own zero-diff acceptance, so
that M3's picture change is attributable to the shadow and nothing else.

**Acceptance:** Cities' two views diff at zero pixels against M0 (stopped), and
a view during Play — cars moving — matches frame for frame against the same run
on the M1 build, sampled at the same simulation time if the traffic is
deterministic from a seed, or by per-object colour counts if it is not. 155
checks.

*Landed as* a queue in `CityRenderer`: `BeginOpaquePass` empties it and starts
recording; `DrawBox`, `DrawGround` and `DrawMesh` each push an `OpaqueDraw` —
the built-in mesh or the `DynamicMesh` it names (by pointer, valid for the
frame), the model, the colour, and whether it casts (a box does; the ground,
the asphalt and the paint do not) — through `RecordOpaque`, which records only
while the pass is open; `BeginTransparentPass` calls `DrawOpaquePass`, which
makes the lit program current exactly as `BeginOpaquePass` used to and replays
the queue in order, and `EndFrame` does the same for a frame with no second
pass. `Unload` empties it, since it points into the mesh library. No call site
changed. Cities commit "Record the solid pass and draw it when the see-through
one begins".

*Verified* 2026-09-27, engine build 145, at 2×. Stopped: the test city's two
opening views and the user's city's two views diff at ZERO pixels against M0,
and the test city's 6 m and 50 m views at zero against M0's second run (as in
M1). 155 checks, 0 failed.

During Play the traffic is NOT frame-for-frame reproducible, so the second
half of the acceptance was taken by its fallback, made as strict as the
capture allows. The routes and colours are seeded, but the step is the
frame's wall-clock time. `TimeService` clamps any frame over 0.1 s to exactly
0.016 s and a `/screenshot` holds the main thread about 0.76 s at 2×, so a
flood of overlapping screenshot requests (`flood.py`) makes nearly every frame
a clamped one and saves each frame served. Nearly: a frame can reach its
screenshot check before the next request is registered, and step by its real
time, and a frame's picture can go to no one. The panel's Play border (its
phase is summed frame time) shows both — two runs on the same build share the
panel interior exactly until the cars arrive and then drift apart by a
fraction of a frame. So each run was measured instead (`analyze_play.py`):
four runs of about 330 frames, two on the M1 module and two on the M2 one,
every frame from 150 frames after Play, 182–183 frames each. In all four the
same cars come in the same order (yellow, then teal, then blue); every pixel
that differs from the run's own car-free Play frame belongs to a car-sized
blob (3–1483 px), with no trail and nothing left behind by a stale queue —
nothing else in the panel changes in any frame; and 87.9 % (M1) and 88.8 %
(M2) of all blob pixels are EXACTLY one of the lit shader's face colours for
the six palette colours at the shades a car on the trunk shows (0.55,
0.687, 0.726, 0.941), the rest being edges. The only blobs with no exact face
colour are two slivers (6 and 3 px, one M2 run) of cars emerging from behind
a building. Then every frame with cars was matched to the nearest-in-time
frame of another run by where its cars are (`nearest_play.py`), and the
pixels that still differ counted — what is left is a car's leading and
trailing edge, the part of a frame's motion the two did not share: M1 against
M1, median 399 px (max 952); M2 against M1, 342–388 (max 1011–1211); M2
against M2, 399 (max 1418). The M2 frames with no match (37–48 a run) are all
past the end of the M1 captures' time, which ran about 30 frames behind.

### M3 — Cities casts and receives (Cities)

- `CityRenderer` owns a `SunShadowMap`. At the flush: the region (D3) from the
  camera it was handed this frame — the rig's focus and arm in the Game view,
  the editor's focus and eye in the Scene view (`SetCamera` and
  `SetCameraLookAt` already carry both); the caster pass over the queued boxes;
  then the lit pass, with `ReceiverGlsl()` spliced into `kLitFragmentShader`
  and the shade becoming `0.55 + 0.45 * lambert * visibility` (D4). The
  textured program (node marks, ghosts) receives too, so a car's shadow crosses
  a node mark the way it crosses the asphalt.
- Cities' light direction becomes one constant that both its shader and the
  caster pass read, as the AI scene's did in `rendering.md` M3.

**Acceptance (sampled):** in the Scene view — whose camera after opening is
known exactly from `CitiesGame::Framing` (focus at the origin, radius 50 m) and
`EditorCamera`'s defaults — a per-pixel analytic prediction from `city.json`'s
buildings (boxes with a yaw) and Cities' sun matches: ground and road in a
building's shadow read at the predicted `0.55 / (0.55 + 0.45 · cosθ)` of the
same surface lit beside it, every lit road and ground pixel away from a shadow
edge reads as it did in M0 (no acne), and no shadowed ground within 10 cm of a
building's base reads lit (no gap). In the Game view at the rig's starting state
(focus at the origin, yaw 0, pitch 55°, arm 25 m) the same holds for the
buildings in frame. During Play a car's shadow is found beside the car on two
frames a second apart. Zoomed in to the rig's 6 m arm and out to 50 m, shadows
are present and acne-free at both, and a car's shadow is still found at 50 m and
at the Scene view's opening framing — the two places D3's texel is coarsest.
155 checks; the AI scenes still diff at zero pixels against M1.

*Landed as* a `SunShadowMap shadowMap{ShadowMapSize}` in `CityRenderer`,
`ShadowMapSize` = 4096, built in `Load` and released in `Unload`. The sun is
one constant, `kSunTowards` (0.35, 1.0, 0.45) — the lit shader's old literal,
handed to both shaders as `u_sunTowards` and normalised there as it always
was, and normalised on the CPU for the caster pass. The region is worked out
in `BeginFrame` from the camera it drew with: `SetCamera` (the rig) asks for
2 × the arm in radius, `SetCameraLookAt` (the editor) 1.5 × the distance,
both through `SunShadowMap::AroundCamera` with a 10 m floor, by way of a
private `PlaceCamera`. `DrawOpaquePass` runs the caster pass first over the
recorded draws that cast (every `DrawBox`), then the lit pass with the
receiver bound on unit 1. The lit shader carries the world position and
reads `shade = 0.55 + 0.45 * lambert * visibility`, looking the shadow up
only where lambert is above zero. The textured pass gained `u_model`, a
world position and normal, and the receiver: a marking the sun does not
fully reach is multiplied by `(0.55 + 0.45 λ v) / (0.55 + 0.45 λ)` — what the
lit surface under it loses — and one it does reach is not multiplied at all.
Cities commit "Let buildings and cars cast the sun's shadow".

*Verified* 2026-09-27, engine build 145, at 2×, against M0's pictures, by a
per-pixel analytic prediction (`predict.py`, beside the screenshots): the
camera rebuilt from the code (the rig's arm; `EditorCamera`'s reset from
`Framing`, 175 m out; Cities' own 60° projection; the target rectangles
from `DrawGamePanel`'s layout: 2417×1360 at (71, 124) in the Game view,
1920×1400 at (0, 104) in the Scene view), every pixel's centre and four
corners ray-cast into the test city's 22 boxes and the flat ground, a second
ray to the sun from each hit, lifted by the normal offset and repeated around
it by the filter's reach (3.5 texels) and at each height a flat receiver can
be at (the ground at 0, the asphalt at 0.03, the paint at 0.05), and the map's
square modelled as `SunViewProjection` builds it. Only pixels where all of
that agrees are compared; the panel's frame and the HUD are left out.

| view | lit ground and road: exact | shadowed ground and road: within 1 level of M0 × 0.5845 | shadowed faces | lit faces the sun reaches |
|---|---|---|---|---|
| Game, rig start (25 m) | 2 630 962 of 2 630 963 (one pixel 1 level) | 104 790 of 104 790, worst 0.5, median ratio 0.5840 | 8 703, worst 0.6 | 119 970 of 123 994 exact, worst 2 |
| Game, 6 m arm | 1 876 618 of 1 876 618 | 262 717 of 262 717, worst 0.5 | 11 092, worst 0.3 | 324 024 of 340 658 exact, worst 4 |
| Game, 50 m arm | 2 943 381 of 2 943 381 | 38 353 of 38 353, worst 0.5 | 2 594, worst 0.6 | 29 391 of 29 597 exact, worst 4 |
| Scene, opening | 1 243 140 of 1 243 140 | 272 of 272, worst 0.1 | — | 7 745 of 9 686 exact, worst 4 |

The sky and every face the sun does not reach are exact in all four. The
shadowed ground reads 0.5840 of lit against 0.55 / (0.55 + 0.45 × 0.8687) =
0.5845 predicted. No gap: all 4 051 unambiguous Game-view ground pixels within
10 cm of a building's base on its shadow side read exactly 0.5840 of M0, the
closest 9 mm from the wall (303 more lie on the shadow's own side edge and
were left out as penumbra). At the 50 m arm, 30 pixels the model calls a face
turned from the sun are darker: they are the trunk's end node mark at the
+x marker's foot (x = 50.0 at the mark's height), which the model does not
have — the textured pass receiving the marker's shadow. The user's own city
(no buildings) reads exactly as before in both views but for its two end
markers' own shadows.

Cars, during Play (`carplay.py`, `carpcf.py`): each car's box fitted to its
exact face-colour pixels, and its shadow predicted with the filter itself
modelled — the depth pass's texels as the nearest caster through each
texel's centre less the slope bias, the nine taps 1.5 texels apart, each a
bilinear 2×2 comparison, four sample rays a pixel — on the surface each
sample lands on. At the rig's start, two frames a second apart, four cars
each: 78–577 shadow pixels a car, 78–100 % within 1 level of the model
(92–100 % within 2), the darkest 0.585 predicted and 0.584 measured, and
all but a handful of the pixels around each car that its box leaves lit
exactly unchanged. At the 50 m arm (texel 4.9 cm) the sliver is never full
shadow: 36–191 px a car, 72–96 % within 1 level, the darkest 0.65–0.72 as
predicted within 0.05. The Scene view's opening camera stands on the sun's
side, so a car hides its own shadow there; the editor camera was orbited 180°
by a drag of 400 points, which keeps its distance and so the region and the
12.8 cm texel, and there every car has a shadow beside it — 4 to 24 darkened
pixels, the darkest 0.76–0.87 — matching the model to a level for the cars
nearest the eye (0.843 / 0.843, 0.896 / 0.900, 0.910 / 0.912) and a pixel row
off it for the two farthest, 9×5-pixel cars. 155 checks, 0 failed. The nine
engine-scene projects, both views, diff at ZERO pixels against M1.

*Resolved afterwards* (2026-09-27, builds 146–147, engine only): a wall the
sun grazes — lambert 0.30 (a face along +x) or 0.39 (along +z) — lost one or
two of the filter's nine taps to its own steep depth slope on part of its
pixels, up to 2 levels at the rig's start and 4 at the coarser texels: the
taps a texel and a half towards the sun met the wall itself nearer the sun
than the point being lit. The AI scene had the same speckle, on every cube
face and sphere band the sun grazes, below the four levels its own M3 was
accepted at. `SunVisibility` now lets each tap on a steep receiver compare
against where the receiver's own plane lies under it (its normal carried into
the map by `u_lightNormalMatrix`, the inverse-transpose of the light's 3×3,
set by `BindReceiver`), and only where that plane is nearer the sun than the
point, so a tap can be lit by following it and never darkened; the following
fades in between 45° and 63° from the sun (the sun's direction read from the
light matrix's depth row), so the ground, the roads, the roofs and the Scene
view's catcher are looked up exactly as before. No ABI change: the class's
interface and layout are untouched, and a module built against ABI 24 gets
the new receiver from `ReceiverGlsl()` and `BindReceiver` at run time.

Chosen by modelling first (`shadowmodel.py`, `variants.py`: the depth pass's
texels with `glPolygonOffset`'s larger-axis slope, the nine bilinear taps).
On the test city's lit walls the model had 50 % (Game) and 33.5 % (Scene) of
points reading a failing texel today; a slope bias of 2.5 or 3 left 4–5 % in
the Scene view and opened light at building bases (57–77 of 1480 base points
seeing up to 36 % sun); following the plane both ways left 1–4 %; following it
one way only, 0 %. Built that way first (146), it also lifted thin contact
shadows on flat ground at coarse texels (one car's darkest shadow pixel at
the 50 m arm 0.69 → 0.76), which is why flat receivers are left out (147).

Verified on build 147 against build 145, at 2×: in all nine engine-scene
projects, both views, and all four Cities views, not one pixel got darker —
the invariant a one-way correction must keep — and the pixels that got
brighter (up to 6 levels in the AI scenes, 16 in one Scene view; up to 4 in
Cities) lie on sun-facing cube faces, posts and sphere bands, with none on a
floor. Cities through the predictor: lit walls and roofs now EXACT — 123 994
of 123 994 at the rig's start (was 119 970), 9 686 of 9 686 in the Scene view
(was 7 745); every flat and shadowed class unchanged (in both opening views
every changed pixel is a lit face or an edge); no gap at any base (4 051
pixels, all 0.5840 of lit); the cars' shadows as at M3 (darkest at the 50 m
arm 0.720 / 0.692 / 0.663 / 0.704 against 0.719 / 0.702 / 0.664 / 0.707
modelled). What the predictor still does not match: about 30 pixels at the 6 m
arm, the row 2 mm above a lower box's roof where an upper box stands on it —
a concave corner, where the filter reads the roof beside the wall — the same
before the fix and after, and the end markers' node marks (not modelled).

## Verification

`/screenshot` and `ghost-engine-source/pixels-debug.py`, with per-pixel analytic
predictions built the way `rendering.md` M3–M6 built theirs (ray-cast the scene,
a second ray towards the sun for the shadow, compare only where the prediction
is unambiguous). A test scene's `scene.json` may now be written while its
project is closed, even with the editor running — `8d2baa8` made opening a
project read it from its files — and a Cities test city is written the same way
to its `city.json`. After every ABI bump, Cities rebuilt (`project-cities/build.sh`)
and its suite run (`project-cities/run-tests.sh`, 155 checks).

## Out of scope

Cascaded shadow maps (the zoomed-out Scene view over the whole city is where
they would first earn their keep), contact shadows, shadows from see-through
geometry (tool ghosts, lane paint), Cities adopting the engine's linear light,
tone curve or materials (D4), a sun that moves through the day, and point or
spot lights. Each is a plan of its own.

## Conventions

`rules.md`: Allman braces, no single-line control blocks, descriptive names. The
engine lands first, because Cities compiles against it; M1 is one engine commit
with the ABI bump. M2 and M3 are commits in `project-cities/`, in that
repository's own style (plain imperative sentences, e.g. "Let the engine own
the sprites"). One commit per milestone after its verification passes, and each
milestone's "Landed as" and "Verified" notes written into this plan.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-27, the day after `rendering.md` closed,
> and built the same day. D1–D4 decided by the user, all four as recommended
> (see each decision's "Decided" line). M0's baselines on build 144; M1 (the
> engine's `SunShadowMap`, ABI 24) on build 145; M2 (Cities records its solid
> pass) and M3 (Cities casts and receives) against that same engine build.
> The one finding M3 left open — sun-grazed walls losing up to 2–4 levels to
> the shared bias — was resolved afterwards in the receiver (builds 146–147,
> see M3's last note). The user's `city.json` is back as it was. File:line references are snapshots of
> 2026-09-27 — grep the symbol.
