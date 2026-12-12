# A picture that says where things are

**Status:** done (2026-09-26).

> **Superseded 2026-10-10:** the Scene view's shadow catcher and the Game
> view's ground plane are both gone, by the user's decision: the renderer draws
> nothing a scene did not ask for. A shadow falls only on another entity, and
> never on empty floor. The physics floor went the same day (physics.md); a
> scene that wants a floor makes a floor entity. The passages below on the catcher,
> the ground and "the grid's floor" describe what was built then.

## Problem

`SceneRenderer` draws every entity with one program: Lambert shading from a
fixed light (`vec3(0.4, 1.0, 0.6)`), an ambient of 0.35, and the entity's colour
multiplied by its texture if it has one. That is enough to see WHAT is in a
scene and not enough to see WHERE:

- **Nothing casts a shadow.** A cube five metres up and a cube on the floor look
  the same from the Game view's fixed 3/4 camera — the screenshots of this
  repository's own authoring work show it, a cube at `y = 5` reading as if it
  sat on the grid. Height is the one thing a player of a falling-blocks game
  most needs to read, and the picture does not carry it.
- **Edges are aliased.** No `GLFW_SAMPLES` hint, no multisampled target
  (`GLBridge.cpp` asks for a plain 3.3 core context). On a 1× display every
  silhouette stair-steps.
- **Lighting is done in gamma space.** Colours go from `#RRGGBB` straight into
  the lighting sum and straight out to the framebuffer; falloff is too dark in
  the midtones and a tinted texture shifts hue as it darkens.
- **Normals are wrong under non-uniform scale.** The vertex shader transforms
  them by `mat3(u_model)` (`SceneRenderer.cpp`, the comment says it is adequate
  because there is no rotation). It is adequate for a cube's axis-aligned face
  normals and wrong for everything else: a sphere stretched to `(1, 3, 1)`, or
  any OBJ/glTF mesh the asset pipeline now loads, is lit as if its surface
  leaned the wrong way. The inverse-transpose is what normals need.
- **There are no materials.** Colour and texture are all an entity can say. No
  gloss, no glow, no glass — every surface is matte and opaque, and `HexToColor`
  reads six digits, so there is not even an alpha to be translucent with.
- **The light is not the scene's.** One direction, one colour, one ambient, for
  every scene there will ever be. "Make it night" — the first thing anyone asks
  a scene generator for mood — has nothing to change.
- **The 3D pass draws into the window's own framebuffer**, and each renderer
  restores the full-window viewport itself at the end of its pass
  (`SceneRenderer.cpp`, `bridge->Viewport(0, 0, fullW, fullH)`). That is the
  state leak that put the selection outline a top bar's height off in
  `scene-authoring.md` M2, and it is also why there is nowhere to multisample,
  resolve or post-process.

## Goal

The Game view reads as a place: objects cast soft shadows onto the ground, so
their height is legible from the fixed camera; edges are smooth; light falls off
the way light does. The Scene view shows the same shadows on the grid's floor, so
an author can tell a floating cube from a resting one while placing it. A scene
can set its own sun, sky and ambient, and an entity can be glossy, glowing or
see-through — all of it expressible by the AI in the scene JSON, and all of it
checked by sampling pixels from `/screenshot`, not by eye alone.

The AI scene is the customer for everything after M1. M1 changes where every
game draws, Cities included, and is verified against it.

## Decisions to take first

**D1 — where does the 3D pass render?** Straight into the window as now, or into
an offscreen target that `GameHost` owns, which every game draws into and
`GameHost` then composites into the panel. **Recommended: the offscreen target.**
It is where multisampling, a resolve and any post-process have to live; it gives
every game anti-aliasing at once, Cities included; and it ends the state leak for
good — a renderer cannot restore the window's viewport over a framebuffer it was
never drawing into. The cost is that `GameViewport`'s framebuffer rectangle comes
to describe the TARGET rather than the window, which is an ABI change for
modules; Cities never reads those fields (it lets `GameHost` set the viewport),
so the change is felt in `SceneRenderer`, not in the game.
*Decided 2026-09-25: the offscreen target, as recommended.* Two things the code
adds to it. The AI scene clears depth and never colour — the panel BendGUI drew
underneath is what shows above its horizon and all around the Scene view's grid —
so the target is cleared to THE PANEL'S COLOUR, opaque, which the caller passes
(`Theme::BackgroundDark` in the editor and in the player alike), and the resolved
result is copied over the panel. A transparent clear with a premultiplied
composite was the first idea and does not survive Cities: its transparent pass
calls `glBlendFunc(SRC_ALPHA, ONE_MINUS_SRC_ALPHA)`, which blends the alpha
channel by the same factors, so a half-transparent marking over its opaque sky
leaves alpha at 0.75 and the composite would let the panel through every one.
Blending over the panel's colour inside the target is the same arithmetic as
blending over the panel was. And `PlayerMain.cpp` calls `RenderActiveGame` as the
editor does, so a shipped game is anti-aliased by the same change.

**D2 — what kind of shadow?** One directional shadow map, or blob shadows under
each object. **Recommended: the shadow map**, with percentage-closer filtering for
a soft edge. Blob shadows are cheaper and lie about shape; a shadow map is still
one extra depth pass for scenes of tens of entities. The Game view's camera is
fixed, so its shadow frustum can be fixed to the stage too; the Scene view's is
fitted around what the editor camera sees.
*Decided 2026-09-25: the shadow map with PCF, as recommended.*

**D3 — how is lighting made linear?** Switch the window to an sRGB framebuffer,
or do it inside the scene shader. **Recommended: inside the shader** — decode the
entity colour and the texture sample to linear, light in linear, encode on the
way out. An sRGB default framebuffer would change the colour of every BendGUI
pixel in the editor; an sRGB internal format in the shared `TextureLoader` would
change Cities' sprites. Neither is this plan's to change.
*Decided 2026-09-25: inside the shader, as recommended.*

**D4 — how far does the scene contract grow?** Every sync point moves in one
commit (CLAUDE.md). **Recommended:** an `environment` block beside `entities` —
sun direction, sun colour, ambient, sky colour — because lighting mood is what
people ask a scene for; and on `render`, `roughness`, `emissive` and `opacity`,
which cover gloss, glow and glass with three numbers. Anything past that — normal
maps, metalness, per-entity lights — waits for a scene that needs it.
*Decided 2026-09-25: the environment block and the three numbers, as
recommended.* Physics landed first (ABI 16), so M4 and M5 are built on its
contract rather than racing it.

## Milestones

### M0 — make it measurable, and fix what is wrong today

- A small script (Python, no PIL on this machine — decode the PNG with `zlib`,
  the way the asset tests generated theirs) that fetches `/screenshot` and
  samples pixels at given points, so every later acceptance is a number: "the
  ground under the cube is at least 40 % darker than the ground beside it", not
  "looks shadowed". Kept beside `screenshot-debug.sh` and named in CLAUDE.md
  "Verify without hands".
- The normal matrix: `transpose(inverse(mat3(model)))`, computed once per entity
  on the CPU and passed as a uniform. The comment that says `mat3(model)` is
  adequate goes with it.

**Acceptance:** a sphere scaled `(1, 3, 1)` is brightest on the face that points
at the light, measured by the script at the top, side and bottom of its
silhouette; before the fix the brightest band sits where a mis-transformed normal
puts it. Every other scene samples the same as before within a couple of levels.

*Landed as* `ghost-engine-source/pixels-debug.py` (`sample`, `line`, `find`,
`diff`; `--file`, `--save`, `--json`; importable by path) and `NormalMatrix` in
`SceneRenderer.cpp`, passed as `u_normalMatrix`. It is built from the model's
COFACTORS — the inverse-transpose times the determinant, which the shader's
renormalize takes out — rather than `transpose(inverse(...))`, because the
parser does not clamp scale and a scene with an axis scaled to zero (a flat
floor) has no inverse; the sign of the determinant keeps a mirrored scale's
normals facing out. Named in CLAUDE.md "Verify without hands" and BUILD.md.

*Verified* 2026-09-25, builds 127 (before) and 128 (after), on a 1× display
(1280×752 screenshots). A fixture project `render-test` in debug-data holds one
static white sphere at `y = 3` scaled `(1, 3, 1)`, looked at in the Game view.
A ray-traced prediction rebuilds the fixed camera exactly, fits the viewport
from the silhouette's box (fitted aspect 0.459 against the phone's 0.462), and
shades every interior pixel both ways. Mean |measured − predicted| over 8920
pixels: build 127 is 0.65 levels from the `mat3(model)` prediction and 43.1
from the correct one; build 128 is 0.45 from the correct one and 43.2 from
`mat3(model)`. Down the centre column the brightest row moved from 34 % of the
height (where `mat3(model)` puts it, 34.5 %) to 2.5 % (correct: 2.0 %); the
bottom sample went from the flat ambient 89.0 to 137.8 (predicted 138.4) — the
hard terminator at the equator is gone. The three other scene projects in
debug-data (uniform spheres, non-uniform cubes, a textured non-uniform glTF
slab, a slanted glTF tetrahedron) diff at ZERO pixels between the two builds in
the Game view, and their `scene.json` files are byte-for-byte unchanged.

### M1 — a target of the engine's own

- `GameHost` owns a multisampled framebuffer the size of the panel, recreated
  when the panel changes size. `RenderActiveGame` binds it, clears colour and
  depth, lets the game draw, resolves it, and composites the result into the
  panel rectangle; the phone frame's `DrawPanelHole` mask is drawn over that as
  it is today.
- The editor overlay (`GameHost::DrawEditorOverlay`) draws into the same target
  before the resolve, so the outline and the gizmo are anti-aliased too and share
  the scene's depth if they ever want it.
- `SceneRenderer` stops setting and restoring the window viewport: it draws into
  what it is handed. `GameViewport` documents its framebuffer rectangle as the
  target's. `GHOST_MODULE_ABI_VERSION` bumped; Cities rebuilt and its 155 checks
  run.

**Acceptance:** screenshots of the AI scene and of Cities, before and after,
match in layout pixel for pixel away from edges — nothing has moved by a bar's
height or a pixel of offset — while a sampled silhouette edge shows intermediate
values where it used to jump from object to background in one step.

*Landed as* `GameRenderTarget.{h,cpp}`: a 4x multisampled RGBA8 colour and
32-bit float depth pair (the window's depth has 32 bits, so fewer would have been
a precision change), resolved into a single-sampled RGBA8 buffer and blitted into
the window at the viewport — two blits, no shader, because a multisampled
framebuffer may only be blitted into one of exactly its own format, which the
window's is not promised to be. `GameHost::RenderActiveGame(viewport,
backgroundColor)` owns it, lends it to the game and then to the overlay, and
hands BendGUI back its state (blend function included, which it had not been).
A game's `Render` is handed the target's rectangle — `framebufferX`/`Y` zero,
the width and height the target's — as `GameViewport` and `IGame::Render` now
document. `SceneRenderer::Render(targetWidth, targetHeight, …)` sets and restores
no viewport, scissor or depth; its default-framebuffer depth query went with it.
ABI 16 → 17.

*Verified* 2026-09-25, builds 128 (before) and 129 (after), on a 1× display
(1280×752), by one scripted pass of clicks run on each build: `render-test` in
the Scene view plain, with the sphere selected (outline and gizmo), and with the
Colliders switch on; its Game view; the three other scene projects in the Game
view (and one in the Scene view); Cities in both views — ten pairs. Every pixel
that differs by more than two levels lies within two pixels of an edge in the
BEFORE image, in all ten (547 to 9334 such pixels a pair, none off an edge).
Edges taken from the before image alone are what make that a test of layout: an
outline that had moved would land on flat before-image background and count.
Across the tall sphere's silhouette, 316 crossings (both sides, the middle 80 %
of its rows) all went from object to background in one step before; after, 67 %
carry an intermediate value at that boundary — row 349's 136 → 72.3 became
136 → 83.3 → 72.3, one sample in four. Hard steps (neighbours over 40 levels
apart) that now carry an intermediate value: 36 % in Cities' Game view and 46 %
in its Scene view, 13–92 % in the others — diluted by BendGUI text, which is not
multisampled. The log reads "4x multisampled target, 960x700". The player,
exported from `render-test` and run on its own, lands its 332×720 target at
x = 473…804 (PlayerMain's 473.6-point phone origin, truncated) with the sky
exactly the window's (40, 38, 37). Cities rebuilt against ABI 17: 155 checks,
0 failed, and its repository unchanged.

### M2 — light in linear space

Colour and texture decoded to linear in the fragment shader, lighting summed in
linear, the result encoded once. The ambient and the light's strength are
re-tuned so a mid-grey entity reads as mid-grey at the same place it did before.

**Acceptance:** a white cube's three visible faces, sampled, step down in the
ratios the light's cosines predict once decoded; a textured face keeps its hue
from its lit side to its shaded side.

*Landed as* `DecodeSrgb`/`EncodeSrgb` in the object shader (`SceneRenderer.cpp`),
the exact piecewise sRGB curves rather than a 2.2 power, applied to the entity
colour and the texel separately before they multiply; lighting summed in linear;
the result clamped and encoded once. The ambient is 0.12058 and the sun 0.87942,
chosen so a mid-grey (#808080) entity reads as before at BOTH ends of the falloff
— 44.8 unlit, 128 facing the light — which is where "the same place" was pinned;
what changes is the middle (a mid-grey face at the front face's cosine goes from
85.3 to 96.6). White's unlit level moves from 89 to 97, because of the sRGB
curve's linear toe. The texture stays an ordinary RGBA8 texture, as D3 decided,
so filtering still happens on encoded texels.

*Verified* 2026-09-25, builds 129 (before) and 130 (after), in the Game view of
`render-test`, now holding the tall sphere in mid-grey, a white cube and a cube
tinted #FFE0C0 over a uniform (40, 150, 130) texture, sampled at face centres
projected through the fitted fixed camera. White cube, top/front/right: build 129
reads 224/170/143 (the gamma model's 223.7/169.9/143.0), whose decoded ratios
0.450 and 0.247 are not the cosines' 0.600 and 0.400; build 130 reads 235/195/171
(the linear model's 235.4/195.5/170.7), decoded ratios 0.5986 and 0.4036. The
tinted crate's hue is 156.7°–157.2° across its three faces (unshaded surface:
157.06°), every channel within half a level of the linear model — build 129 kept
its hue as well (157.4°–158.1°), since scaling all three channels by one factor
keeps hue in either space, so this acceptance guards against a decoding mistake
rather than showing a change. Over 8863 interior pixels of the mid-grey sphere,
build 130 is 0.31 levels from the linear model (9.65 from the gamma one) and
build 129 the reverse (0.31 and 9.56); its brightest pixel is 128.0 in both.

### M3 — shadows

- A depth pass from the sun into a shadow map before the colour pass; the colour
  shader compares against it with PCF and a slope-scaled bias.
- The Game view's shadow frustum is fixed to the stage region the camera is
  already fixed to (`WorldConstants.h`, `CameraFrame*`); the Scene view's is fitted
  around the editor camera's focus and distance.
- Receivers: the ground quad in the Game view, and in the Scene view an invisible
  plane at `y = 0` that draws only the shadow onto the grid — the thing that makes
  a floating cube look floating while it is being placed.

**Acceptance (sampled):** the ground directly beneath a cube is darker than the
ground a metre beside it, in both views; raising the cube by the gizmo leaves the
shadow where it is while the cube separates from it; a cube resting on the floor
shows no bright gap between its base and its shadow, and its own flat faces show
no acne.

*Landed as* a depth pass and a lookup in `SceneRenderer.cpp`. `DrawShadowMap`
draws every entity (not the ground) from the sun into a 2048² 32-bit float depth
texture, with `glPolygonOffset(1.5, 2)`, and hands GameHost's target back — its
framebuffer, viewport and scissor; the scissor is off meanwhile because the
target's would clip the map to the panel. `SunVisibility` (shared GLSL, linked
into the object shader and the catcher) pushes the receiver out 1.5 texels along
its normal and averages nine hardware-compared taps 1.5 texels apart; the shadow
takes away the sun term only. `SunViewProjection` is an orthographic box around a
sphere of the world, reaching 100 m further towards the sun so a high caster
still casts, snapped to whole texels so a moving region does not shimmer. The
Game view's sphere is fixed: the stage centre, `World::ShadowFrameRadius` = 12 m
(about 1.2 cm a texel). The Scene view's is the editor camera's focus, 1.5 × its
distance in radius. `DrawShadowCatcher` is the Scene view's floor: a plane at
`FloorY`, over the region, drawing black at 0.55 × the shadow, under the grid so
the lines read across it. The sun direction became one C++ constant,
`kSunDirection`, uniform to the shader, so the lighting and the depth pass
cannot disagree — the hook M4's environment block will feed.

*Verified* 2026-09-25, build 131, in both views of `render-test` (the tall
mid-grey sphere, a white cube and the tinted crate, all resting), by predicting
every other pixel with an analytic ray cast into the scene as `/objects` reports
it — the first thing hit, then a second ray from that point towards the sun for
its shadow — and comparing against the screenshot within four levels a channel.
A pixel is compared only where the prediction is unambiguous: its neighbours
agree, the sun test agrees a few centimetres around it (no penumbra), it is not
on a Scene view grid line, and not under the phone frame's border or corners.
Resting, Game view: lit ground 41 403 of 41 403 match, shadowed ground 279 of
279, the cubes' lit faces 776 and 815 of the same, the sphere 99.75 % (6 pixels,
at most 5.5 levels, at its base where the 24×16 mesh parts from the smooth
ellipsoid). Scene view: lit panel 72 968, shadowed floor 459, cubes 2167 and
2355, all matching; the sphere 99.6 %. Shadowed ground within 10 cm of a resting
base: 51 and 74 pixels, none lit — no gap; the cubes' flat faces match to the
pixel — no acne. The white cube was then raised by DRAGGING its Y gizmo handle
through `/input`, to y = 2.436 (`/objects`): shadowed ground grew to 613 (Game)
and 1007 (Scene) pixels and every one of them is still where the analytic shadow
is — on the floor, displaced as the sun direction predicts, while the cube
separates from it. Its shadow centre samples 26.0 against 75.3 a metre past the
shadow's edge in the Game view (65 % darker) and 17.3 against 38.3 on the Scene
view's catcher (55 %); the ground directly under the raised cube is lit, as a
slanted sun makes it. Shadow edges carry one to six intermediate pixels across
a boundary, depending on its angle to the row. The three other scene projects,
looked at in both views, show a floating cube's shadow on the floor away from
it and no artefacts on the textured glTF slab or the tetrahedron.

### M4 — the scene sets the light

`SceneSpec` gains an `environment` block — sun direction, sun colour, ambient,
sky colour — parsed, merged by edit ops, serialised only when it differs from
the default, and described in `kArchitectSystemPrompt`, all in one commit with
`GHOST_MODULE_ABI_VERSION` bumped. The sun drives both the lighting and the
shadow pass; the sky colour is what the Game view clears to.

**Acceptance:** through `/exec`, "make it sunset" returns a scene whose
environment block the renderer shows — a warm low sun, long shadows pointing
away from it, an orange-leaning sky — and a scene without the block renders
exactly as after M3.

*Landed as* `EnvironmentSpec` beside `entities` in `SceneSpec` — sun direction
(three floats, a direction pointing at the sun, default 0.4/1.0/0.6), `sunColorHex`
("#FFFFFF"), `ambientColorHex` and `skyColorHex`. The last two default to EMPTY,
meaning "the engine's": the default fill (0.12058 linear) and the editor's panel
behind the viewport are not any "#RRGGBB", and an exact default is what lets a
scene without the block render bit for bit as before. `EnvironmentEditSpec`
(optionals) rides on `SceneEditSpec`, and an edit block may carry an
`environment` beside `ops` or instead of it. SceneParser reads both forms (a
wrong-typed field loses only itself), merges in `ApplyEdits`, and writes only the
fields that differ from the defaults, no block when none do. The renderer reads
`SceneService::AuthoredScene().environment` each frame (the spec the registry was
built from; no script can reach it, so a run leaves it where Play found it),
decodes the colours once on the CPU, and hands the sun direction to the shadow
pass as well as the lighting; the light is `u_ambient + kSunStrength * diffuse *
visibility * u_sunColor`, the multiplication order of M3's so white changes no
float. A sky clears the Game view's target; the Scene view keeps the panel. The
prompt teaches the block and says to leave it out unless asked. No Lua binding:
a script changes only its own entity. ABI 17 → 18.

*Verified* 2026-09-25, build 132. A scratch C++ test of SceneParser (22 checks):
defaults parse and serialize with no block; a full environment round-trips; a
partial one writes only its fields; a wrong-typed field loses only itself; an
edit with only an environment parses, merges field by field and keeps the
entities; ops and environment together; an edit back to the defaults drops the
block. Without the block: `render-test` and the three other scenes in both views
diff at ZERO pixels against build 131, and every `scene.json` is byte-for-byte
unchanged. Through `/exec`, "make it sunset" on `render-test` came back as an
edit with an environment only — sun (−1, 0.18, 0.3), 9.8° above the horizon,
#FF7A3C; ambient #4A3A55; sky #E8975A — merged with the three entities
untouched. The per-pixel checker, now reading the scene's own environment and
modelling where the shadow map ends, matches every unambiguous pixel of the Game
view — lit and shadowed ground, the faces lit and the faces the side sun leaves
in shade, the sphere, and 3797 sky pixels at exactly (232, 151, 90) — and 99.94–
100 % of the Scene view (five pixels, at long shadow edges). Shadows run towards
(+0.96, −0.29), away from the sun, 5.80 m per metre of height against the
default sun's 0.72: the tall sphere's reaches 34.8 m, and every sample along it
that is in view reads shadow while its lit side reads lit. Cities rebuilt
against ABI 18: 155 checks, 0 failed. The window moved to a Retina display
before its picture could be taken at 1×; averaged back down, both of its views
match M1's within three levels everywhere but a sub-pixel road marking.

### M5 — materials

`render` gains `roughness` (a Blinn-Phong highlight whose size follows it),
`emissive` (colour added after lighting, unaffected by shadow) and `opacity`. An
entity below full opacity is drawn in a second pass after every opaque one,
sorted back to front, depth-tested but not depth-written. One commit across every
sync point, ABI bumped.

**Acceptance (sampled):** a glossy sphere shows a highlight that moves across it
as the Scene view camera orbits; an emissive cube in shadow samples as bright as
in light; a half-opaque cube in front of a red one samples as a blend of the two.

*Landed as* `roughness` (default 1), `emissive` (default "", none) and `opacity`
(default 1) on `RenderSpec`, `RenderComponent` and the edit ops, parsed
tolerantly, merged, and written only when they differ from the default — one
commit with the prompt and ABI 18 → 19; the Lua binding is unchanged
(`render.color` stays the one render field a script may write). The highlight is
normalised Blinn-Phong off a dielectric's 4 % — exponent 2 / w² − 2 with
w = roughness², times (n + 8) / 8π, times (1 − roughness) so 1 is exactly matte —
white whatever the surface colour, and shadowed with the sun. The glow is added
after lighting and shadow. What can be seen through is kept aside, drawn after
the opaque pass and the Scene view's catcher and grid, farthest centre first,
depth-tested but not written, blended over; only the side whose NORMAL faces the
camera is drawn, one layer per entity, because the meshes do not agree on a
winding (the cube winds counter-clockwise from outside, the UV sphere the other
way, so back-face culling would have deleted the sphere's outside). It casts no
shadow. A default material takes the same arithmetic as before: the highlight is
skipped, a zero glow uniform is added (exact), nothing is discarded, alpha is 1.

*Verified* 2026-09-25, build 133 — at 2× this time: the window was on a Retina
display, and the build had deleted build 132's bundle, so there was no 2×
baseline to diff against. The scratch parser test grew to 32 checks, all passing
(materials omitted at their defaults, round trips, edit merges, a wrong-typed
field losing only itself). Without materials, the eight views M4 was checked in,
averaged 2×2 back to 1×, match M4's shots within three levels everywhere but the
Scene view's grid (its lines are a pixel wide at any resolution, so half as wide
in points at 2×) and at most 26 pixels around textured objects. The fixture
(`render-test`, rewritten): a blue ball at roughness 0.3, a red block with a
0.5-opaque white block floating in front of it, and two black cubes glowing
#FF8800, one under a floating canopy's shadow and one in the sun. Predicted
pixel by pixel — the highlight, the glow and the blend included — the Game view
matches everywhere but 13 ball pixels (≤ 6.9 levels, the mesh's facets): Lamp
Shade in shadow and Lamp Sun in the sun both read exactly (255, 136, 0) over
185 and 262 pixels; the glass over the red block reads (183.9, 111.4, 111.4)
against a predicted (184.3, 111.1, 111.1), 290 pixels, the red block alone
(184.3, 24.6, 24.6). The Scene view the same (the ball 98.0 %). Orbiting the
Scene view by dragging through `/input` — +60 points to yaw −9.3°, then −120 to
44.7° — the ball's highlight is found within 0.7 px of where N = H puts it at
all three yaws, sliding across the ball from +9 px right of its centre to +23.5
and to −6.4 while the ball itself stays put, and the whole ball matches the
model at each (97.4–98.8 % lit, 100 % shaded). Cities rebuilt against ABI 19:
155 checks, 0 failed.

### M6 — tone and exposure (optional)

If M1's target is made half-float, the scene can be lit past 1.0 and tone-mapped
back, which is what lets a bright sun and a glowing emissive coexist without
clipping; a bloom on emissive surfaces becomes a small step from there.

**Acceptance:** a scene with a strong sun and an emissive object shows detail in
both the lit ground and the glow, where M5 clipped one of them to white.

*Landed as* a tone curve in the AI scene's own shader, per fragment, NOT a
half-float target in GameHost as the milestone first had it: GameHost's target
is every game's, and a curve there would reshape Cities' display-referred
colours and the panel behind the viewport, which D3 already ruled out touching.
Per fragment it lands before the target's blend and MSAA resolve (which also
keeps bright edges from haloing), and no other game is touched. The curve is
the identity up to a knee of 0.8 in the brightest channel (231 of 255 encoded),
then an exponential shoulder towards 1 that scales all three channels together,
so a colour keeps its hue and saturation rather than clipping to white a channel
at a time. The environment gained `sunIntensity` and `exposure` (both 1 by
default, omitted when 1, parsed tolerantly, merged by edits, taught by the
prompt; ABI 19 → 20): intensity multiplies the sun's light and its highlight,
exposure all the light, glow included, before the curve. The user chose to apply
the curve to EVERY scene rather than only to scenes that ask (2026-09-26): one
pipeline, nothing clips, and only the brightest pixels of existing scenes move —
a white face lit head-on goes from 255 to about 247, M5's pure #FF8800 glow from
(255, 136, 0) to about (247, 132, 0). Bloom is not built: it needs an HDR buffer
this approach deliberately does not have, and is a plan of its own.

*Verified* 2026-09-26, builds 133 (before) and 134, at 2×. The scratch parser
test grew to 39 checks, all passing. Existing content — the fixture under the
default sun and the three other scene projects, both views, eight pairs: every
pixel whose brightest channel was at most 230 under build 133 is unchanged under
134 away from edges, in all eight (0 pixels); the only such pixels that moved
(41–183 a view) sit on the silhouettes of bright objects, where the resolve
averages in samples above the knee. The fixture: a sand-coloured slab, a white
cube glowing #FF8800, a near-white glossy pearl and a post throwing a shadow on
the sand. Under the default sun M5 drew the glow block's sunlit face as
(255, 232, 200); M6 draws (254, 191, 162), its orange intact. Then
`sunIntensity` 3: per-pixel predictions through the curve match both views —
the sand (255, 228, 164) against a predicted (254.7, 227.6, 164.4), the glow
block (255, 216.6, 201.8) against (255, 216.7, 201.9), ground, post and sky
exactly, the pearl 91–94 % (its faceting, magnified by the stronger light).
The same scene through M5's clamp — a model that reproduced build 133 to the
pixel — would pin two or more channels on 25 558 of 26 608 sampled sand pixels
and all 1774 of the glow block's; M6 pins none, predicted or measured. The pearl,
a white object in a sun three times the default, still reaches white where the
curve saturates (927 pixels measured, 940 predicted, against the clamp's 1334);
`exposure` 0.5 takes that to 5 (6 predicted), its gradient back, and matches its
model as well. Cities rebuilt against ABI 20: 155 checks, 0 failed, and both of
its views diff at zero pixels against build 132's at the same scale.

## Verification

`/screenshot` and, from M0 on, the pixel-sampling script against known points.
Author test scenes by writing `scene.json` while that project is closed; the
editor may be running. Until 2026-09-26 that was not enough: the editor opened a
project with the scene it had at boot while the game loaded the file, and wrote
that stale copy back on the way Home, so an edit made with the editor up
rendered once and was then lost. `ProjectService::OpenProject` now reads the
project again when it opens (build 135); an edit made while the project is OPEN
is still overwritten on the way Home. `/exec` for the M4 and M5
prompt-contract checks. After every ABI bump, Cities rebuilt, its suite run, and
its picture compared before and after.

## Out of scope

Skinned meshes and animation (they wait for rotation, `scene-authoring.md` D3),
particles, point and spot lights, more than one shadow-casting light, normal and
metalness maps, image-based lighting, screen-space effects, deferred shading, and
a Metal port. Each is a plan of its own once this one has made the picture
legible.

Since then (2026-10-22) `path-tracing.md` has built, for a scene whose
`environment.lighting` is `"pathTraced"`, on an Apple silicon Mac, what some of
these were for: a glow with an `emissiveIntensity` of 5–50 is a lamp that
lights and shadows its neighbours, where raster still has the sun alone; bounced
light, contact shade and reflections come from rays rather than from screen-space
effects; escaped rays bring back the uniform `ambient` sky, not an environment
map; and the picture is traced by Metal and composited into the GL frame, so the
editor and this renderer stay GL. Raster gains none of it: its shadow map
(and the 12 m region the M3 note describes) is raster's alone, and a scene that
never names `lighting` draws as before. The one thing the two share is
`emissiveIntensity` (path-tracing.md D5): raster multiplies its glow by it too,
brighter and rolled off by the tone curve, and still lights nothing with it. The raster and traced
shaders read one set of lighting constants and one tone curve
(`LightingConstants.h`, `ToneCurveGlsl.h`), which is what keeps a `{"bounces":
0}` traced frame equal to raster's.

## Conventions

`rules.md`: Allman braces, no single-line control blocks, descriptive names —
`SceneParser.cpp` is the exemplar. One commit per milestone after its
verification passes. M4 and M5 change the scene contract, and M1 changes
`GameViewport`: every sync point in the same commit, ABI bumped.

## Addendum 2026-10-19 — texture tiling and stochastic sampling

**Problem.** A texture was clamped at its edge (`TextureLoader`, written when
every texture was a sprite), so a mesh could show it exactly once per UV
range: a 200 m ground under a 512 px picture. Cities tiled its lawn by the
mesh instead — a grid of quads each showing the tile, then mirrored at every
edge to keep the UV continuous — and every version of that showed the grid:
shade patches stepped at quad edges, a hairline along every UV jump (the
sampler sees the jump in its derivatives and fetches the coarsest level), and
mirror symmetry read as a kaleidoscope from above.

**Decision.** Tiling is the renderer's. `MeshRendererComponent` gains
`tilingX`, `tilingY` (how many times the texture repeats across the mesh's UV
range, default 1) and `stochastic` (default false). Textures load with
`GL_REPEAT` and anisotropic filtering (8×, where the driver has it); the
object program sets repeat at bind and the sprite program clamp, so a texture
both draw is right for each. With `stochastic`, the fragment shader samples by
Mikkelsen's hex-tiling (JCGT 2022): the UV plane cut into a hexagonal lattice
a third of a tile across, each hex showing the texture turned and shifted by
its own hash, the three samples where hexes meet blended with weights
sharpened (`pow 7`) and leaning towards the brighter sample, every sample
taken with `textureGrad` from the unbroken UV's derivatives so no seam gets a
hairline. The fields pass through SceneSpec, SceneParser (written only when
not the default), SceneService, the inspector (two numbers and a switch) and
the Architect prompt (TILING). `GHOST_MODULE_ABI_VERSION` 54 → 55: the
component's layout changed and game modules include it.

**Verified** in Cities: its ground is a plain cube again, `textures/grass.jpg`
tiled 25 × 25 and stochastic; no grid, seam, hairline or symmetry in the Game
view, from the Scene view at 220 m, or straight down from above; blades at
the editor camera's closest.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-09-24, beside `physics.md`, which has since
> landed, and built 2026-09-25/26. D1–D4 decided by the user on 2026-09-25, all
> four as recommended (see each decision's "Decided" line); M6's one open choice
> (which scenes the tone curve applies to) decided 2026-09-26: every scene.
> Every milestone landed and verified, M0 to M6 in order; bloom, which M6 named
> as a later step, and everything under "Out of scope" are what is left — some
> of it now answered, for a scene that asks to be path traced, by
> `path-tracing.md` (see "Out of scope").
> File:line references are snapshots of 2026-09-24 — grep the symbol.
