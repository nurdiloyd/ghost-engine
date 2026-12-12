# Graphics quality: the raster frame's foundations, on Windows

**Status:** waiting (2026-11-30): M0 to M5 are merged into master (bc79c205, Sands 3da874a4) and the user looked and liked them; a weak GPU's numbers (the integrated Radeon, the monitor on the board's output) wait for a day the user picks ("bir ara yaparız").

## Problem

Since September the engine's picture has grown by its LOOK: sands-engine.md
E27 to E81 gave a scene cel bands, a painted sky, volume clouds, haze, a
mirage, ink, a ground in grains. What that look stands on has not moved
since rendering.md (2026-09-26), and the review of 2026-11-29 (the
renderer's source, the plans, and the pictures Sands kept from its G56)
found the same few foundations under most of what is still wrong.

**The frame is 8 bits and tone-mapped a pixel at a time.** The target is a
4x multisampled `GL_RGBA8` (`GameRenderTarget::Build`), and the three
programs that draw the world's light each end in
`WithLook(EncodeSrgb(ToneMapWith(...)))`: the object program, which draws
the ground too, and the sky (`SceneRenderer.cpp`), and the puffs
(`SceneRendererPuffs.cpp`). So bloom thresholds
the picture as the screen shows it (`kBloomFrom` 0.82,
`SceneRendererPost.cpp`), what is seen through, the dust and the ambient
occlusion are mixed in encoded colour, and nothing dithers. Sands' booth
was "blown white" at 600 cd/m² and settled at 120; its clouds clip to
white with a halo; its night sky is a gradient in 8 bits.

**The engine is held to what the Mac's OpenGL has.** The context is 3.3
core (`GLBridge::Initialize`) because macOS stops at 4.1: sixteen samplers
a stage and no compute. The object program stands at exactly 16
(sands-engine.md E58-E0), and since E35 features have been bent round it:
a grid sent as 32 uniforms (E55), flow spots as a 48-entry array (E56),
grain and stones procedural for want of a unit (E62c, E64), the cloud
volume's shadow sharing the pattern's unit (E51).

**Nothing says what a pass costs.** `RenderTiming` times one span, the
clear to the resolve, with one query: macOS gives `GL_TIMESTAMP` no bits.
There is no count of draw calls.

**The cost is far from the game's target.** Sands' plan (G56) records "35
to 43 ms of the GPU in the editor" at 3540x1992, by all signs on the RTX
5080, and 12.2 to 12.6 ms at 2320x1305. Its acceptance is "60 fps at
1080p, on the dev Mac and on a GTX 1650-class PC", and no weaker GPU has
ever run it.
Under that:

- no pass culls back faces (`GL_CULL_FACE` is enabled nowhere but to put
  back what a post pass found), in the picture or in the three cascades;
- Sands' camp is about 60 models of 25k to 90k triangles and its figure
  53k, none with a coarser level: `MeshLod` exists, hand-made levels only;
- `GltfLoader` appears to write three vertices a triangle, sharing none
  (to be counted in M2 before anything is built on it);
- a render scale under 1 is stretched by `glBlitFramebuffer(GL_LINEAR)`,
  the game's UI layer with it, since it is drawn inside the scaled target;
- 4x MSAA, three 2048² cascades and the soft shadow's taps are fixed:
  there is no quality setting.

**Things do not sit in their world.** The user's word for Sands' picture
was "genel olarak kalitesiz, kopuk hissettiriyor". Under it:

- the ambient is one colour, or two by the normal's height
  (`u_ambient`, `u_bounce`): a white wall takes nothing from the orange
  sand beside it, lit or shaded;
- the sun's shadows end at 100 m (`ShadowFarDistance`), cloud shadows
  aside: in a 2 km desert under a low sun no dune shades the next;
- nothing casts a contact shadow: the tool in hand, stones, a crate's foot;
- there is nothing to reflect: no cube map, probe or screen-space
  reflection. A metal reflects the two-colour fill; wet sand cannot read
  as wet ("In a drizzle the sand is wet and the asphalt is not", G59);
- ambient occlusion is SAO at half size, 8 taps (E29).

**The night is flat.** Eight lamps at most (`kMostLocalLights`), points
only, diffuse only, unshadowed, lighting through walls, named in the
environment and not components (E71's own "Left"). No spot light, so no
headlight. An emissive surface lights nothing. Sands' 22:00 frame is one
blue with no form in it.

**The air carries no light.** Haze is by distance alone: no shaft through
a gap in the clouds, no dust lit round a lamp.

**Materials and particles are thin.** `GltfLoader` skips emissive maps,
occlusion maps, alpha modes, `doubleSided`, texture transforms; mips are
averaged on encoded values; puffs are untextured disks lit at their centre.

## Goal

A better picture, on a frame that can carry it: light kept in half floats
until one last pass, room for a program to read what it needs, a number
for every pass, a cost that fits the game's target GPU, and then the
light that ties things to the ground and makes a night. On Windows,
raster. The picture is to get better, not to stay as it is (D3).

## What we know and what M0 must measure

- The vendored glad (`src/Plugins/glad`, 0.1.36, never edited) is
  `gl=3.3` core with every extension: `GLAD_GL_ARB_compute_shader`,
  `ARB_shader_storage_buffer_object`, `ARB_clip_control`, `KHR_debug`,
  `ARB_texture_compression_bptc`, `ARB_multi_draw_indirect` are all in
  it. Whether each is set in a 4.6 core context on both GPUs is M0's to
  see; if one is not, glad must be generated again, which is the user's
  to do or allow (the hook on `src/Plugins`).
- The RTX 5080's driver gives 32 samplers a stage (E58-E0). The
  integrated Radeon's number is not known.
- This machine: RTX 5080 (driver 32.0.16.2140) driving 3840x2160, and the
  Ryzen's integrated "AMD Radeon(TM) Graphics", never tried, far weaker
  than a GTX 1650. How to run an export on it (Windows' per-app GPU
  preference, or a monitor on the board's output) is M0's to find.
- Not known: a whole frame's breakdown by pass at any resolution; the
  cost of the frame on any GPU but the 5080; how much of the 35 to 43 ms
  is the Debug editor's.

## Decisions

- **D1 Windows raster only** (the user, 2026-11-29: "mac ve pathTracing'i
  kapsam dışı tutabiliriz, ignore"). Nothing here is shaped by the Mac's
  OpenGL, and no Mac run or path-traced frame is verified. The Mac's and
  the tracer's code is left standing, not removed. The user was told the
  same day that the Mac build and the traced frame may stop working as
  the foundations change, and said to go on.
- **D2 OpenGL 4.6 core on Windows** (the user, 2026-11-29, as
  proposed: "onaylıyorum"). `GLBridge::Initialize` asks for it under
  `_WIN32`; shaders move to `#version 460 core` as they are touched; the
  sampler check counts against the driver's limit, 32 the least the
  engine takes. The Mac's request stays as it is, so from the first
  shader that needs 4.x the Mac editor draws no raster frame: D1's cost,
  stated here so that it is chosen and not found. A GTX 1650, Intel from
  Skylake and the Radeons of the last ten years are said by their
  vendors to have 4.6; M0 sees it on the two GPUs at hand.
- **D3 Better before the same** (the user, 2026-11-29: "görünüm korunmak
  zorunda değil, iyileşmesi, güzelleşmesi daha önemli"), against the
  proposal that the look be kept. The pictures of Sands' G56 are where
  the work starts from, not what it must match: a milestone may change
  them, and a number of a scene's (`bloom`, a lamp's candela) may come
  to give something else, where the picture is the better for it. How
  it is applied is Claude's reading: each milestone still captures the
  baseline views, old beside new, since "better" is the user's to see
  and say, and since a change nobody meant (a view gone darker, a colour
  drifted) is found that way and mended or shown. Where a milestone
  moves what Sands' numbers give, they are tuned again in its own
  repository.
- **D4 No temporal anti-aliasing by default** (the user, 2026-11-29, as
  proposed). It would end the shimmer the game now fades by hand (E72,
  E73), but the user's direction is "Clean and crisp, never smudged or
  muddy" and their words for a soft picture were "balçık gibi,
  bulanık". MSAA stays; a temporal mode may come later as a setting,
  never as the default.
- **D5 The order below** (the user, 2026-11-29, as proposed): what
  measures first, then the frame, then cost, then light, then night,
  then materials.
- **D6 (Claude's reading of D3, the user's to overrule) What is simply
  more right needs no key.** The half-float frame, the dither, the far
  and the contact shadows are had by every scene, and a key of theirs is
  there to turn one down or off. A choice of look (a tint, a band, a
  grain) stays off unless named, as every key since E27.

## Design: the frame after M1

```
cloud volume, sky, ground layers, sun cascades        (as now)
opaque -> instanced -> heightfield      into 4x MSAA half-float, linear,
ambient occlusion (on the fill's share)  pre-exposed as now
mirage, see-through, puffs
resolve, weighted by each sample's tone  -> half-float, one sample
bloom from that light, heat shimmer
tone curve, keepColor, look, ink, grain, dither -> RGBA8 at render scale
upscale to the window's pixels (M2)
what is authored in screen colour: UI layer, gizmos, the editor's overlay
```

Exposure stays where it is, in the programs (`radianceScale`'s reason:
values that fit half floats). Only the curve, the look and the encode
leave them.

## Milestones

### M0 — What is measured: GL 4.6, a time for each pass, the baseline

- The context (D2): `GLBridge::Initialize`, its comment ("OpenGL 3.3 core
  everywhere"), the boot's refusal, and a log line for each extension the
  plan leans on. `GLProgram`'s sampler count and
  `GameHostCommands.cpp`'s `game.render.samplers` read the driver's limit.
- `RenderTiming`: named passes by `GL_TIMESTAMP` pairs, read back when
  answered, as the one span is now. `get_state`'s `game.render.passes`
  and `measure_render` answer each pass's median and p95: cloud volume,
  sky, ground layers, each cascade, opaque, instanced, heightfield,
  ambient occlusion, mirage, see-through, puffs, post, UI layer, gizmos
  and overlay, resolve and present, with the draw calls and the vertices
  handed to the GPU in each.
- `KHR_debug`: a group round each pass, so a capture in RenderDoc reads
  as the list above, and in Debug the driver's errors in the log.
- The baseline, in a development export of Sands, by its own commands
  (`game_teleport`, `game_time`, `game_weather`) and `capture_frames`:
  the G56 views (dunes at 10:30, 16:30, 17:30, 22:00; the camp; the far
  view; at the feet; a vehicle on the road; a drizzle) at 1920x1080 and
  2560x1440, each with its passes' times, on the RTX 5080 and on the
  integrated Radeon. Written here under Results; the budget for the rest
  of the plan is set from it and written into Acceptance.
- Verified by: the log's `GL_VERSION`; the passes summing to the whole
  span within 5 %; every baseline picture equal to the bit before and
  after the context change.
- Docs in the same commit: CLAUDE.md and BUILD.md where they said 3.3
  and sixteen.
- **Built (2026-11-29).** `GLBridge::Initialize` asks for 4.6 core under
  `_WIN32` (3.3 elsewhere), refuses a driver without it or with under 32
  samplers a stage, and logs the seven extensions; `GHOST_GL_DEBUG=1`
  asks for a debug context and logs the driver's messages.
  `GLProgram::SamplerLimit` is the bar a program is held to
  (`game.render.samplerLimit`). `RenderTiming::Pass` marks a pass: a
  `KHR_debug` group, its draw calls and vertices every frame (the four
  draw calls counted by standing in glad's pointers, so no renderer
  changed), and a `GL_TIMESTAMP` at each end on the frames timed;
  `SceneRenderer::Render`, `DrawShadowMap` and
  `GameHost::RenderActiveGame` mark the list above. `get_state`'s
  `game.render.passes` and `measure_render`'s `passes` answer them.
  `.claude/plans/graphics-quality-views.py` takes the views and times
  them, in an editor or a player. What it found is under Results.
- **Left:** a weak GPU. The integrated Radeon cannot be reached from
  here: with the user's word (2026-11-29) the export was given Windows'
  power-saving graphics preference (`UserGpuPreferences`,
  `GpuPreference=1;`) and still opened on the RTX 5080 (`GL_RENDERER
  NVIDIA GeForce RTX 5080`); the value was removed again. On a desktop
  an OpenGL context is made by the driver of the adapter the display
  hangs on, so the Radeon wants the monitor on the board's own output,
  or another machine.

### M1 — Light kept until the last pass

- `GameRenderTarget`: a half-float multisampled colour. `GL_RGBA16F`
  against `GL_R11F_G11F_B10F` with the fill's share in a second
  attachment is decided by M0's timings at 2560x1440 on both GPUs (the
  alpha is in use: E32's fill share, a blend's coverage).
- The three programs that encode for the screen write linear,
  pre-exposed light instead: the object program (the heightfield and the
  ground layer are drawn by it), the sky, the puffs.
- A resolve of its own in place of `glBlitFramebuffer`: each sample
  weighted by its tone-mapped luminance, read by `texelFetch` from a
  `sampler2DMS`, so an edge against the sun or a lamp stays anti-aliased.
- One last pass (`DrawPost`'s composite grown): bloom from the resolved
  light, so that what is bright blooms by how bright it is and not by
  where the screen clipped it (`bloom` keeps its 0 to 1; what it gives
  is tuned for the better picture, D3), shimmer, `ToneMapWith`,
  `keepColor`, the look, ink, grain, and a triangular dither of one
  step into `RGBA8`.
- What is authored in screen colour and must come out as written: world
  sprites and text, the UI layer, game gizmos, the editor's overlay. The
  UI layer, gizmos and overlay move after the last pass. World sprites
  and text stand in the world and are sorted with what is seen through;
  a spike decides between an 8-bit layer of their own on the same depth,
  laid over after the curve, and the curve's inverse in their program
  (exact for the roll-off, a table for AgX with a look).
- Ambient occlusion and the mirage read and write the half-float target.
  `ReadPresented`, `FrameCapture`, `ScreenRecorder` and
  `CaptureGameImage` keep reading the 8-bit picture.
- Not ported: the path tracer's composite (D1).
- Verified by: the baseline views. Opaque pixels away from an edge within
  1/255, which says nothing moved that was not meant to; edges,
  see-through, dust and bloom, which are meant to change, old beside new
  for the user's eye (D3); the 22:00 sky's steps counted along a line
  before and after (`pixels-debug.py line`); each pass's time against M0.
- **Built (2026-11-29).** `LightTarget` (new): over the host's target, a
  framebuffer of a multisampled `GL_RGBA16F` texture for the light, the
  host's own colour as a display layer and the host's own depth, so
  nothing is copied and `GameRenderTarget` and `GameHost` are as they
  were. The object, sky and puff programs write linear, pre-exposed
  light; its alpha is what covers a sample. `SceneRenderer::DrawPost` is
  the last pass in either view: each sample through the curve, the look
  and the encoding, the samples averaged (one trip where a pixel's
  samples are alike), the host's background where nothing is drawn, a
  step of triangular dither on what is lit, bloom from the resolved
  light and added before the curve, shimmer, ink and grain as before.
  Then the UI layer, the gizmos and the overlay, into the host's target
  as always.
- **Decided in building it** (Claude, 2026-11-29; the user's to overrule):
  - *What is authored in screen colours and stands in the world* (a
    SpriteRenderer, a TextRenderer) is neither drawn after the curve nor
    sent through its inverse. It is laid, premultiplied, on the display
    layer, depth-tested and anti-aliased against the world; what is seen
    through and lit and drawn after it (a pane, a puff of dust) takes
    its share off the layer (`GL_ARB_draw_buffers_blend`, a blend for
    each colour); the last pass puts the lit picture under the layer.
    So a "#FF0000" text is that red to the bit, and a pane in front of a
    sign dims the sign. The inverse of the curve was not taken: AgX with
    a look has none in closed form, and a white sign's light would be as
    bright as anything the screen shows and bloom like a lamp.
  - *The background* (the editor's, or a sky of one colour) is a colour
    of the screen and stays one: the last pass shows it by what the
    light's alpha leaves uncovered. `MarkUncovered` puts that alpha back
    to 0 where nothing was drawn, after ambient occlusion has used it
    for the fill's share.
  - *Ambient occlusion* multiplies the light by its factor to the power
    2.2, so a scene's strength darkens the screen's picture about as it
    did. It is a little weaker in bright sunlit ground than before (a
    pixel there lost 2.1 levels of 255 and now loses 1.0), since the
    curve flattens what is bright.
  - *The format is `GL_RGBA16F`.* `GL_R11F_G11F_B10F`, half the size, was
    run against it back to back at 3840x2161 and bought nothing clear
    (10.9 to 12.5 ms against 12.4 to 12.9, the ground pass alike), and
    has no alpha.
- **Left:** the user's eye on Sands' views;
  `set_raster_debug`'s `ambientOcclusionOnly` and `mirageAlone` and a UI
  part's blurred backdrop were not looked at since the change; a traced
  frame's composite is not ported (D1), so on a Mac a path-traced scene
  now draws wrong; Sands' own numbers (its `bloom`, its lamps' glow) may
  want tuning in its repository now that lamps bloom.

### M2 — The picture's size, and what is drawn for nothing

- The UI layer at the window's own pixels whatever the render scale, its
  `BlurBackdrop` reading the upscaled picture.
- Under a render scale of 1, an edge-following upscale and a sharpening
  pass in place of the bilinear stretch (FSR 1's two passes are the
  model; if its code is taken, its entry goes into
  `THIRD_PARTY_NOTICES.txt` in the same commit), the amount a number in
  `display.json` and `set_display`.
- Quality in `display.json` and `set_display`, for a game's settings
  menu: MSAA samples, cascade size, soft-shadow taps, ambient occlusion,
  the cloud volume's rows. The defaults draw what is drawn today.
- Back faces: count first how many of Sands' meshes are wound one way.
  Those that are get culled in the picture and in the cascades; a mesh
  that is not stays two-sided.
- Shared vertices: count what `GltfLoader` writes for Sands' models; if
  it is three a triangle, weld equal vertices at import.
- Coarser levels made at import for a model that has none, cached beside
  the compressed textures (E65), the cascades drawing a coarser one than
  the picture. A simplifier is a new vendored library or the engine's
  own: decided here, with its notice.
- Reversed depth (`glClipControl`, the 32-bit float depth the target
  already has), every reader of depth moved with it (ambient occlusion,
  mirage, the puffs' soft edge, ink, the fine ground's march).
- Verified by: each pass's time and the vertex counts on both GPUs,
  before and after; the pictures equal where only the cost was meant to
  change (culling, shared vertices, reversed depth), and the UI and the
  upscale at a scale under 1 shown old beside new.
- **Built (2026-11-30): shared vertices.** A mesh file was read three
  vertices a triangle and drawn so (`glDrawArrays`), each corner worked
  out once for every triangle it is a corner of. `ShareVertices`
  (`Infrastructure/MeshShare.h`) makes the vertices equal to the bit one
  vertex, with the skin's joints and weights where there is a skin, on
  the reader's thread (`MeshReader`); a `Mesh` holds the shared vertices
  and an index buffer, three indices a triangle, and every pass draws by
  them (`DrawMeshIndices`, `DrawMeshIndicesInstanced`), a section a run
  of the indices. A skinned copy skins the shared vertices and reads its
  source's indices. The vertices kept on the CPU for the Mac's tracer
  stay three a triangle, so no `.mm` file changed. `get_state`'s
  `game.assets` counts `meshVertices` and `meshIndices`.
  Sands: 2,870,370 vertices are 937,485 (the GPU's copy 92 MB, now 30 MB
  and 11 MB of indices). The skeletal plan's assets: `bend.glb` 2,004
  are 336, `stress.glb` 153,972 are 25,664, and `checkSkinning` reads
  each back from the GPU with differences 0.000000 in position and
  normal from the CPU's skin, both bending as their clips say. Sands'
  ten views (`graphics-quality-views.py`) against the same views before:
  the buildings, fences, canopy, glove and ground the same; what differs
  is the blown sand's puffs, which differ as much between two runs of
  the same build. On the RTX 5080 at 1473 x 829, summed over the ten:
  the far cascade 1.55 ms to 1.10, instanced objects 1.32 to 0.70 (one
  view's 0.62 to 0.14), opaque 2.28 to 2.14; the 5080 is not short of
  vertex work, and a weak GPU, which is, has not been measured. Seen on
  the way: Sands' textures are 1.66 GB on the GPU (BC5 normal maps up
  to 4096 x 4096, 258 of them 1.31 GB), more than a weak GPU's memory;
  their size is M2's next lever.

- **Built (2026-11-30): the quality settings, the textures' size first.**
  At the user's "başla, bu 5 adımı bana sormadan bitirebilirsin". A
  quality block in `DisplaySettings` (`QualitySettings`:
  `textureLargestSide`, `shadowMapSize`, `samples`, `ambientOcclusion`,
  `contactShadows`, `softShadows`, `sharpness`), kept in `display.json`,
  set by `set_display`'s `quality` and shown in `get_state`'s `display`,
  applied in the editor too; the defaults draw as before
  (`DisplaySettings` is what a game hands `WindowService`: module ABI
  166). The textures: a texture larger than the largest side is uploaded
  from the mip level that fits, the levels above left out, and every
  texture is loaded again when the side changes. Sands' textures are
  1,660 MB as authored, 1,340 MB at 2048, 400 MB at 1024, and its views
  at 1024 hard to tell from as authored.
- **Built (2026-11-30): back faces.** A mesh closed and wound outward
  (`IsClosedOutward`) is drawn opaque, unmirrored, with its back faces
  culled, in the picture and the cascades (`cullBackFaces` turns it
  off). Only 3 of Sands' 30 meshes are closed, and the passes cost the
  same with it on and off: little to gain in Sands.
- **Built (2026-11-30): the upscale.** A picture made larger (a render
  scale under 1, an editor Game view over 1080 high) is drawn by an
  upscale of the engine's own, after what FSR 1's two passes do and not
  their code: Catmull-Rom over four by four texels held within its
  neighbours' range, then sharpened by `sharpness` (0.25), less where the
  neighbours span black to white. Looked at with the editor's Game view
  at 3250 x 1945 pixels: crisper than the linear stretch at 0.25, a thin
  halo at 1. Left of the milestone's first bullet: the UI layer at the
  window's own pixels under a render scale.
- **Built (2026-11-30): reversed depth.** `DepthRange`: the picture's
  depth near at 1 and far at 0 by glClipControl's zero-to-one range
  (Windows), a depth step at 1 km some 0.1 mm where it was 60 cm; the
  sun's cascades and the sky cube draw with the GL's own; every reader of
  the picture's depth goes through two uniforms; `reversedDepth` turns it
  off. The test model's views on and off differ in a few hundred edge
  pixels, Sands' by 29 pixels, and the Scene view is master's to 18
  pixels (a first try turned the uncovered mark's test the wrong way,
  which drew nothing in the Scene view: found against a window of
  master's build). Not tried: a game UI's click through the pointer's
  ray.
- **Built (2026-11-30): the UI layer at the window's own pixels.** Where
  the picture is shown larger than it is drawn (a render scale under 1, an
  editor Game view over 1080 high), the host sets `GameFrame`'s
  `isUiLayerDeferred`: `SceneRenderer::Render` keeps the UI layer's parts,
  its camera and the picture before the UI (only when a part blurs what
  is behind it), and `IGame::RenderUiLayer` draws them after the upscale,
  into the window's rectangle at its own pixels, and once more into the
  presented picture at its size, for a screenshot, `capture_frames` and a
  recording (`GameRenderTarget::DrawIntoResolved`). A part's backdrop is
  blurred from the kept picture (`BlurBackdropFrom`) and read where the
  pixel stands in the rectangle (`u_backdropOrigin`), so it does not
  read the upscaled picture, as the bullet above had it: the same blur,
  at the picture's pixels, which a blur hides. Module ABI 167;
  `set_raster_debug`'s `uiAtWindowPixels` turns it off. Looked at in
  Sands with the editor's Game view at 2490 x 1400 pixels (the picture
  1920 x 1080): the HUD's text and the settings menu's crisp where they
  were soft, every part where it was, the menu's blurred backdrop lined
  up, and `/screenshot?view=game` with the HUD in it.
- **What the quality settings save** (Sands, RTX 5080 shared with
  another session's editor, so read the direction, not the digits;
  `graphics-quality-ab.py --quality`, three rounds by turns, the frame's
  GPU milliseconds at camp-1030 / dunes-1630): samples 1, 1.0 / 0.5
  (the ground pass 0.7 / 1.1 of it); samples 2, unclear; ambient
  occlusion off, 0.8 / 2.2 (its pass 0.7 / 0.5); contact shadows off,
  0.3 (its pass 0.12); shadow maps at 2048, the cascades 0.03 / 0.08;
  soft shadows off, nothing clear; textures at 1024, the ground 1.3 in
  the camp and nothing in the dunes, and 1.26 GB less held. On a weak
  GPU the samples, the occlusion and the textures are the levers; it has
  not been measured.

### M3 — Light that ties things to the ground

- **Far shadows of the ground.** For each heightfield a map of how high
  the sun must stand to light each point (one half-float channel, about
  2 m a texel over Sands' 2 km), marched toward the sun in a compute
  pass, again when the sun has moved 0.1° or the ground changed under a
  region. Read past the last cascade, soft by the sun's disk, by the
  object program and the puffs. Then measured against E18's "next
  lever", the heightfield in the cascades (1.7 ms on the M2 Pro then).
- **Contact shadows.** A short march toward the sun in the frame's depth,
  applied as ambient occlusion is, on the sun's share of a pixel's light.
- **The ground's bounce.** In place of `bounceColor`'s constant, the
  light the ground under and beside a thing sends up: its own colour,
  sunlit or shaded, kept in a small map round the camera.
- **An environment cube.** The sky, the clouds and the far ground round
  the camera, a face a frame, its mips blurred by roughness: what a
  metal and `skyReflection` reflect, and, where a scene asks, the
  ambient in place of the two-colour fill.
- **Ambient occlusion**: more taps by quality, and tinted by the surface
  so that crowded sand darkens toward its own colour, "never grey".
- **The cascades' seams** blended; the wide penumbra's smudge (G56 a).
- Scene contract: each of these has its environment key, to turn it
  down or off (D6), with every sync point CLAUDE.md lists in the same
  commit.
- **Built (2026-11-29): the far shadows of the ground.** `TerrainShadow`
  (new) keeps, for the first heightfield a frame places, a map of two
  heights over every point of its ground: above the first a point sees
  all of the sun's disk, below the second none of it. It is the highest
  of the ground toward the sun less the sun's ray's drop over the
  distance, worked out by doubling in ten passes of a fragment program
  over a map as large as the field's samples (2048 a side at the most),
  so no compute pass was needed; the first 6 m toward the sun are left
  to the cascades. `TerrainSunVisibility` in the object program takes
  the lesser of it and the cascades' for every lit pixel, the ground's
  and what stands on it, on texture unit 16, the first past the sixteen
  the program was held to (it reads 17 now). Made again when the sun has
  moved a twentieth of a degree and every 30 frames.
  `set_raster_debug`'s `terrainShadows` turns it off.
- **Built (2026-11-29): the ground's bounce under a shadow, and the
  puffs in the far shadow.** The bounce a scene's `bounceColor` gives was
  the ground's colour times all the light on level ground, the sun's
  with it, wherever a thing stood. It is two parts now (`u_bounce`, the
  fill's; `u_bounceSun`, the sun's), and the sun's is sent up only by
  the share of the sun the ground about the point has: the far shadow
  over it times the clouds' (`g_groundSun`, `GroundBounce`). So a thing
  in a dune's shade or under a cloud is not lit from below as if the
  sand round it were sunlit; where the ground is in the sun nothing
  changes. The puff program reads the far shadow too, at a puff's
  middle, as it reads the cascades. The ground's own colour under a
  thing (sand against a swept floor) is still the scene's one colour.
- **Built (2026-11-29): contact shadows.** `SceneRenderer::DrawContactShadows`,
  once what is opaque is drawn and before the occlusion: from each
  pixel's place twelve steps toward the sun through a copy of the
  frame's depth, 0.4 m near the camera and longer far off, to 60 m; a
  pixel whose ray meets something nearer the camera by less than its
  thickness loses the sun's share of its light, which is what the fill's
  share in the light's alpha leaves, so a pixel a cascade shades already
  loses nothing more. The opaque pass keeps the fill's share for it as
  it does for the occlusion, and the alpha is cleared back to 1 here
  when no occlusion follows. A face the sun grazes is left alone, and so
  is what is held within a metre or two of the camera, where the rays'
  staggered starts showed as a grain on the glove.
  `set_raster_debug`'s `contactShadows` turns it off.
  Its grain taken out since, at the user's "Evet, düzelt" on the test
  model in one colour, where it stood as a checker of dark pixels on the
  ground beside the ball: the rays start at one of four places, by a
  pixel's place in a two by two, what each pixel takes is written to a
  picture of its own (R8, the target's size), and a second pass blurs
  that over three pixels each way, within a surface by the depths and
  each place of the two by two counting alike, onto the light. The
  checker is gone; the pass reads 0.07 ms at 1473x829 in Sands' office
  view, both passes.
- **Built (2026-11-29): the sun's shadow maps at 4096.** At the same
  word. The teeth along a shadow's edge and the comb on the test
  model's plinth were the maps' texels (below, "Seen on the way"): 2048
  across the first cascade's 24 m, 1.17 cm each, two pixels of a picture
  from 7 m and four from 2.5 m. `SunShadowMap::DefaultMapSize` is 4096,
  0.59 cm, and the soft shadow's widest search and penumbra, which are
  counted in texels, are as many more texels in a finer map, the same
  metres. `SunShadowMap::SetMapSize` makes the maps again at another
  size, and `set_raster_debug`'s `shadowMapSize` asks for one (1024 to
  8192; 0, the engine's own), which is how the sizes were compared. On
  the test model the comb on the plinth is there at 2048, nearly gone
  at 3072 and gone at 4096; the edge of the roof's shadow on the wall
  is half as wide and its teeth half as deep, not gone. In Sands'
  office view the three cascades and their placing read 0.56 ms at
  2048, 0.65 at 3072 and 0.76 at 4096, by `measure_render`, on an RTX
  5080; the maps are 201 MB where they were 50. Not measured: a weak
  GPU, where the fill is four times what it was (M2), an export, other
  views. Left: a scene's or a machine's own size (D6, M2).
- **Built (2026-11-30): a cascade for what is near.** At the user's
  "olur". Nearer than some 3 m a texel of the first region, 0.59 cm, was
  still two pixels and more. A fourth cascade comes before the three,
  round what the camera sees within 5 m (`World::ShadowNearDistance`;
  `SunShadowMap::MaximumCascades` is 4), 0.23 cm a texel for a 50-degree
  lens, in either view. On the test model from 2.5 m the edge of the
  roof's shadow on the wall is a third as wide and straight, and a lit
  sliver of wall shows behind the pipe, between it and its shadow,
  which the coarser texels had closed; from 7.5 m not a pixel differs.
  In Sands' office view the cascades and their placing read 1.17 ms
  where three read 0.76, and the opaque pass 0.47 where it read 0.39,
  by `measure_render` on an RTX 5080; the maps are 268 MB. Not
  measured: a weak GPU (M2), an export, other views. Where the near
  cascade ends, 5 m ahead, a shadow's edge is at once two and a half
  times as soft; not seen as a line in the views looked at.
- **Built (2026-11-29): the sky all round, for what reflects it.**
  `SceneRenderer::UpdateSkyCube` draws a physical sky into a cube of
  64-pixel faces with the sky program itself, every twelve frames, as
  light before the camera's exposure, without its clouds (they are a
  picture of the view's, which a face is not), its sun's disk (the
  highlight's to give) or its stars, and makes its coarser levels.
  `SkyLight` in the object program reads it toward where a surface
  looks, a coarser level the rougher it is, times the fill's strength,
  in the two places the fill's one colour stood for the sky: a metal's
  reflection and a `skyReflection`'s. Below the horizon it is the
  ground's bounce, as before. Texture unit 17; the object program reads
  18 textures. `set_raster_debug`'s `skyCube` turns it off. It is not
  the environment cube the milestone names in full: nothing of the world
  is in it, only the sky, and the ambient is still the two-colour fill.
- **Built (2026-11-30): the world in the sky cube.** `UpdateWorldCube`
  draws a second cube of the same size round the camera, a face a frame:
  the sky cube's face copied in, then each heightfield's ground and every
  placed object over it (an object of a group at its coarsest level), lit
  by the sun, the fill and the ground's far shadow and hazed and tinted
  over distance as the picture is, a texture as its mean colour, with no
  shadows of objects; its levels made after each face. Once all six are
  drawn it is what a metal and a sky reflection read in place of the sky
  cube, and under the horizon too where the face under the camera holds
  anything (`ReflectedLight`), so a ball on sand reflects the sand and
  what stands round it rather than the bounce's one colour. A
  heightfield is drawn as a grid of 129 points a side read on the CPU
  (`HeightAt`), made again every sixty faces: drawn by the picture's
  nodes through this program the first try stopped NVIDIA's driver
  (a fail-fast, 0xc0000409, in `nvoglv64.dll`; the ground's part found by turning
  the parts off one at a time). `set_raster_debug`'s `worldCube` turns it
  off. Looked at with a test of a mirror ball and a rough metal ball on
  sand between coloured blocks (`projects/reflect-test`, made by a script
  in the session's scratchpad): the balls showed the sky above and the
  bounce's grey below; now the sand, the red, blue and green blocks behind
  the camera and the white one beside, the rough ball's blurred. In
  Sands the spoon's bowl takes the sand's warmth below (up to 42 levels of
  255 in 19,695 pixels). 0.14 ms a frame (median, RTX 5080) in Sands and
  in the test. Not yet: the ambient from the cube in place of the
  two-colour fill.
- **Built (2026-11-30): the fill from the world cube.** Where the cube
  holds ground, a face's fill is the cube's light over the half of it the
  face looks into (`CubeFill`: five of its coarse levels' taps, the
  normal's and four leaning 60 degrees off it, by the cosine), scaled so
  its mean all round is the scene's own fill: the cube gives the fill its
  way and its colour (the sky's blue from above, the sunlit sand's warmth
  from below and from a dune beside), the scene keeps how strong it is.
  Taken whole, the first try lifted every shade (the cube's ground has no
  shadows) and flattened Sands' camp; scaled, it changes the shaded sides
  a little and keeps the depth. `set_raster_debug`'s `cubeFill` turns it
  off. The views script now starts a new game after Play, since Sands'
  editor Play opens on its test ground (2026-11-28). A slip on the way:
  `CubeFill` read `u_ambient` above where the object program declares it,
  the program did not link, and the world was not drawn at all until the
  ambient was handed in.
- **Built (2026-11-29): the occlusion by horizons.** The occlusion was
  SAO's: a spiral of point taps round each half-size texel, which finds a
  thin thing by luck, so a pipe on a wall near the camera stood in a
  smear of uneven width and a wall's foot in blots (the user's "kaba ve
  çirkin", then "düzensiz, temiz bir şerit şeklinde durmuyor"). It is
  GTAO's now (Jimenez and others, 2016): through each texel six slices
  of the screen, eight steps along each side of one, nearer steps closer
  together, the highest thing found within the radius its horizon, and
  what the two horizons leave open of the half circle over the surface,
  by the cosine to its normal, worked out exactly
  (`AmbientOcclusion::Settings`; `set_raster_debug`'s
  `ambientOcclusionSlices`, `ambientOcclusionSteps`,
  `ambientOcclusionReach`, `ambientOcclusionPower`,
  `ambientOcclusionSun`, `ambientOcclusionHalfSize`). What followed, each
  at a word of the user's on a picture:
  - *Denser* ("daha ince ve yoğun olabilir"): the open share is raised
    to a power (3), which darkens a crease and narrows its band.
  - *A light line along a crease*, stepped two pixels at a time: the
    blur and the last pass told surfaces apart by depth alone, and at a
    crease the two depths are the same. Each texel keeps its normal (the
    occlusion's texture is four half floats), the last pass reads each
    pixel's own off the target's depth, and both weigh a texel by how
    alike it faces, one that faces another way still counting for a
    tenth (a quarter in the blur): at nothing, the texels on the crease,
    which have no sure normal, stood as a dotted black line.
  - *A texel a pixel*, and not at half the target's size
    (`isFullSize`): a band a few texels wide could not follow an eave's
    stepped edge.
  - *The pattern ordered*: the slices are turned and the steps moved by
    a texel's place in a four by four (a Bayer matrix), and the blur is
    a tent of seven taps whose weights over any four texels in a row sum
    the same, so it takes the pattern out whole. Interleaved gradient
    noise repeats on no such grid, and its stripes stayed. (Two by two
    and three taps since, below.)
  - *The sun's share taken too* (`sunShare`, 1): E32 had the occlusion
    take the fill's share of a pixel's light alone, from when it was a
    wide soft shade. A dense band then stood only where the sun's shadow
    fell, black in it and gone beside it, in the shape of every step and
    comb of the shadow's edge. This is the engine's default now for
    every scene, with no key of its own yet (D6).
  - *Thin by its radius in metres, not by the screen*: a first try made
    the band thin by drawing the radius no wider than 0.025 of the
    picture's height, which cut 0.3 m to 2 cm a metre from the camera
    and 9 cm at four. What stands at the radius's end darkens by the
    pixel it falls in, and Sands' eave stands about that far proud of
    its wall, so the band under it came and went every other step of the
    edge (the user's "ızgara, düzensiz"). The cap is 0.05 now, there for
    the steps' sake, and Sands' scene.json asks for 0.2 m at a strength
    of 1 (its branch of this work's name; 0.8 m and 0.6 before): at
    0.15 m the eave still wavered, at 0.2 m it is even.
  - *Thinner and lighter* (the user on the test model's picture, "şerit
    daha ince olsun, ve daha az koyu"): what is crowded by less than a
    cut (`cut`, 0.2 then, 0.3 since; `ambientOcclusionCut`) is left
    alone and the rest spread over the whole range, which takes a band's
    weak outer part, the part that wavers, and leaves its core, with no
    smaller radius. The cut and the power are laid on by the last pass,
    on the blurred open share. Sands' strength is 0.7.
  - *Even along a crease* (the user on the test model's eave, "neden
    hala ızgara (bir açık, bir koyu / düz temiz şerit şeklinde olmayan)
    görünüm hala devam ediyor?"): from 7.5 m the band under the roof slab
    was dark on one step of the slanted crease and light on the next,
    with black dashes on the slab's underside along the wall. Not one
    cause but seven, each found by a measure made for it
    (`graphics-quality-ao-band.py`: the level along lines beside the
    crease, less its own running mean, in levels of 255; Results) and
    mended:
    - *One value a pixel.* A pixel the crease crosses holds samples of
      the wall and of the underside, and both took the pixel's one
      occlusion, the first sample's surface's. The last pass runs a
      sample at a time (`isPerSample`; the target's depth copied a
      sample for a sample into a multisample texture): each sample
      finds its own point from its own depth and takes the occlusion of
      the texel on whose plane it lies, its pixel's or one of the four
      beside it. The planes are read off the linear depth in whole
      floats: the half floats kept beside the occlusion step by 0.4 cm
      from 4 m and 0.8 cm from 8 m, which the test took for another
      surface. Among the texels beside, the one is taken in whose plane
      the line from its own point to the sample most nearly lies, by the
      angle and not the metres: a sample on an underside a few
      millimetres out from the wall is as little off the wall's plane,
      but the line to it from the wall's point stands straight off the
      wall.
    - *A normal read back mirrored.* The normal kept beside the
      occlusion was its across and up in the camera's space, the third
      part taken as facing the camera. A surface away from the picture's
      middle may face the other way along the camera's axis and still be
      seen: the underside of a roof over a camera that looks down 12
      degrees, Sands' office from its yard, was read back 24 degrees off
      its plane, so the blur took its own texels for another surface's
      and the last pass gave its samples the wall's occlusion, a dark
      dot at every step of the crease. The test model, looked at level,
      did not show it. The normal is folded into the two numbers whole
      (an octahedron's faces laid flat).
    - *The blur printing the steps.* It kept to a surface by depth and
      normal, and beside a crease the taps let in are all on one side,
      so the texel's own place in the pattern counted for more than the
      others': the pattern not taken out but halved. A tap counts now by
      how far its point stands off the texel's plane and by how alike
      it faces, and the taps are gathered by their place in the pattern,
      every place counting alike.
    - *A surface seen edge on, missed between steps.* The underside is
      6 or 7 cm a texel from there, and the part of it that crowds the
      wall most is less than a texel long: a slice's steps fell on it
      or beside it. The straight line from each step to the one before is
      weighed at three points between (`between`), where both ends are
      within one and a half radii; each slice's steps begin elsewhere,
      by the golden ratio; and a step reads the depth between texels,
      the four round it mixed where they are one surface (within 8
      texels' width of depth of each other) and the texel it falls in
      where not, since a mix across an edge is a point on neither side
      and drew dots on what stood behind.
    - *A normal from the wrong side.* At a crease seen edge on, the
      neighbour nearer in depth is across the crease. The normal is
      taken on the side whose two texels lie in a line with the texel.
    - *A band too narrow for the screen.* On a surface seen edge on, or
      far away, a band is a texel or two across, dark or not by the row
      it falls in however it is worked out. Where it would be under
      2.4 texels wide (`leastPixels`), by the radius as it lies on the
      screen toward what crowds the point, it fades, gone at three
      quarters of that. (Three texels and gone at half at first; then the
      band stopped half way along the test model's wall, which runs away
      from the camera, and the user asked why: "neden sağ tarafta ao
      devam etmiyor". At 2.4 texels wide, the wall's far end from 7.5 m,
      the band is even with the fade off, and at 1.7, the same eave from
      11.7 m, a row of dashes, a ripple of 5 levels where the wall has
      0.6; so the threshold sits between the two. With it the band runs
      the whole wall from 7.5 m, its rows 2 and 3 straying by 0.77 and
      1.10, and from 11.7 m a faint band is left on the wall's near end,
      2.0 and 1.9 on the crease's row and the next where the edge alone
      has 1.3 and 0.6; from 20 m none. Sands' eave reads as before.)
      So a thin band is not drawn far away: at a radius of 0.2 m and a
      cut of 0.3, at 1473x829, a wall seen face on keeps all of its band
      to 12 m and none past 16 m, and one seen aslant less (the test
      model's, at 45 degrees, has none from 11.7 m); a wider radius
      reaches further.
    - *The pattern* repeats every two texels (`pattern`), with a blur of
      three taps, which spreads a thin band less than four and seven.
    Tried and taken out: the radius widened in metres where it covers
    few texels (a black stepped line on the underside); the fade by the
    slice that found the most (as often one that crossed the band
    aslant); the occlusion opened by its neighbours' least and most (it
    took bands one row wide only); a smaller cut far away, to keep three
    texels (a ripple of 16 from 20 m).
  - *Worked out where there is something* (`hasFirstLook`): the above
    took the pass from 0.40 ms to 1.03. A first look works out one texel
    in two each way, with 3 slices of 6 steps, and the whole is worked
    out only where the four of its texels nearest found more than half
    the cut; the blur leaves a wholly open texel as it is. No pixel of
    the seven test views differs for it.
  Found with a plain model made for it, at the user's word (a wall, a
  plinth, a roof slab and a pipe from Blender, `ao-test` in the
  workspace's projects; `.claude/plans/graphics-quality-ao-test-model.py`
  and `-scene.py` make it again): the model was not the cause, the same
  faults stood on it. It is one colour since, the crate and the ball
  with it, at the user's word ("modelin her bölgesini aynı renk yapsak,
  daha iyi anlaşılmaz mı?"; `--colours` makes the dark roof and plinth
  and the grey pipe again, which the numbers of this entry were read
  on): the edge between two materials read like a shadow's or an
  occlusion's, and its antialiasing was most of what a line along the
  crease measured. In one colour every change of tone is the light's,
  and it showed at once what is not the occlusion's (below).
  Left: a small smudge in the palm of the glove near the camera; a
  pixel in a dozen along Sands' eave still some 8 levels under its
  neighbours (Results); a crease far away or seen edge on has no band
  at all (above), where it had a beaded line; a scene key for the sun's
  share, the cut and the power (D6); the half-size path's picture has
  not been looked at since the last pass went a sample at a time.
  Seen on the way and not the occlusion's: the edge of a sun shadow on a
  wall steps with the shadow map's texels (a roof's on the wall under
  it), and a shadow that grazes a wall combs. The first looked into on
  the test model, where the lower edge of the roof's shadow on the wall
  is a row of small teeth some 5 pixels apart under the band the
  occlusion now draws clean: the first cascade is 24 m across in 2048
  texels, 1.17 cm each, and a pixel of the picture there is 0.8 cm, so
  a texel is some two pixels down that wall under its sun. They are the
  soft shadow's (the nine-tap filter has longer, softer steps) and no
  filter's fault:
  `graphics-quality-shadow-edge-sim.py` draws a straight silhouette into
  a map and looks it up as the receiver does, and the half-lit contour
  strays from straight by 0.24 to 0.65 of a texel where the silhouette
  steps every 4 to 10 texels, with the 32 taps over a disk of 1.5 texels
  it has; a disk of 2.5 leaves 0.13 to 0.48 and an edge half as wide
  again, a tent of 5 by 5 the same. A filter straightens only steps
  shorter than itself. What would: more texels of the map to a pixel of
  the screen near the camera (a larger map, or a nearer first cascade).
  Not built. And the ink (sands-engine.md E66c) draws a slanted crease
  as dots: Sands' eave, the occlusion off, has a black dot at every step
  of it with the ink on and none with it off (`set_raster_debug`'s
  `ink`), the crease read off one depth a pixel. Not built either.
  And two more the one colour showed, from near
  (`--camera -2.5,1.5,2.6,-74.6,-3`), which the dark plinth and roof
  had hidden. The contact shadows, this milestone's, leave a checker of
  dark pixels on the ground beside the ball, where some of the pixels'
  jittered starts meet the ball and some do not: there with
  `contactShadows` on and gone with it off. Each pixel's ray starts at
  its own place so that twelve steps find what is thinner than a step,
  and nothing took that grain out again, no blur and no frame laid
  over the last (D4). And the sun's shadow on the plinth's top beside
  the wall is a comb of lit teeth, the same with the occlusion and the
  contact shadows off and gone with `sunShadows` off: the shadow map
  again. Both built since (above: the contact shadows' blur, the maps
  at 4096).
- **Built (2026-11-30): the editor's Game view at 1920 x 1080.** The
  user saw the occlusion change as the editor's window changed size
  ("editor penceresinin boyutu değiştikçe ao çizimi değişiyor? neden
  böyle?"): a band is drawn or faded by its width in pixels, and so are
  an ink line, a grain and a shadow's edge counted in pixels, and the
  Game view was drawn at the panel's own. At their word ("1920x1080
  yapalım o zaman") `GameHost::RenderActiveGame` draws the editor's Game
  view 1080 pixels high (`DisplaySettings::EditorGameViewHeight`), as
  wide as the panel's shape makes that and exactly 1920 in a panel
  within a hundredth of sixteen to nine, and stretches it to the panel,
  the way a player's render scale already did; the Scene view is the
  panel's pixels as before. With the window at 1280 x 716 points and at
  900 x 620 the test model's Game view is 1920 x 1080 and not a pixel
  differs; Sands' office view differs only where its HUD, laid out in
  the window's points, lands a pixel aside. `/screenshot?view=game` is
  1920 x 1080 now, so pixel coordinates in this plan's earlier commands
  (1473 x 829) are of the picture as it was. Not tried: a click on a
  game's own UI at another window size (a player's render scale takes
  the same path), a panel much larger than 1080 high, where the picture
  is stretched up.
- **Built (2026-11-30): the ink's crease unbroken along a slant.** At
  the user's "devam". The ink (sands-engine.md E66c) drew Sands' eave as
  a line with a black dot at every step of it. The line is on the wall's
  side of the crease and was whole; the dots were on the other side, the
  roof's underside, seen some three degrees from edge on, which read as
  a crease only in the pixels whose edge fell on the crease itself.
  `InkSteepness` (SceneRendererPost.cpp) takes a pixel's own face, on
  each axis the side its nearness runs straight on along, and the
  crease's share fades where that face stands within twelve degrees of
  the view, gone at six, counted in the picture's height so it is the
  same angle at any size; a silhouette's line is as it was. Along the
  eave, the occlusion off, the crease's own row strays by 5.21 where it
  strayed by 6.45 and the edge alone, the ink off, has 5.14; the pixels
  that were 17 levels under their neighbours are 8. Left of it: that 8,
  a taper at each step's end.
- **Mended (2026-11-30): the contact shadows' facing.** Sands' ten views
  (`graphics-quality-views.py`) taken with the branch as it stands, at
  the user's word, to see what the last changes did away from the office
  view: nine sound, and in `vehicles-1030` the underside of the garage's
  canopy stood in grey streaks, there with `contactShadows` on at any
  size of the sun's maps and gone with it off. The pass turned a pixel's
  facing toward the camera by its part along the camera's axis, which
  away from the picture's middle is another way than toward where it is
  seen from (the fault the occlusion's normals had): the cloth's
  underside was taken to face the sun and its rays met the cloth. Turned
  by the pixel's own place, the canopy is clean. Not compared pixel for
  pixel with the pictures kept from before the milestones
  (`work/m0/before-a`), which are 1473 x 829.
- **Left of the far shadows:** an environment key for it (D6: the switch
  is `set_raster_debug`'s alone so far); only
  the first heightfield has one; the heightfield's rise (a road's 12 cm)
  and its detail finer than a sample are not in the map; it is not yet
  weighed against E18's heightfield in the cascades.
- **Seen on the way, and not a defect:** under a low sun the camp's
  shadow lay across the floor with a stair up one side, taken at first
  for the shadow map's texels. Looked at from above (`stairs-soft.png`):
  the other side of the same shadow is a straight, clean edge and its
  top has only small teeth, so the stair is the shape of what casts it
  and the cascades' filtering is not at fault. Nothing was changed.
- Verified by: numbers off the baseline views (a wall's shade beside
  sunlit sand against the same wall over shaded sand; a far dune's lee at
  16:30 against its lit side), the passes' times, and the user's eye on
  the camp and the far view, old beside new.

### M4 — Night and local lights

- A Light component (point or spot; colour, candela, range, cone,
  whether it casts), at most one an object like every component
  (components.md); the environment's `lights` still read. The module ABI
  and, if a behaviour sees it, the behaviour ABI are bumped.
- Lights sorted into clusters of the view in a compute pass, read from a
  buffer: no cap of eight, and a highlight from a lamp as from the sun.
- Shadows for the nearest that ask: a spot one map, a point a cube, in
  one atlas, drawn again only when something in reach has moved; how
  many, by quality.
- Light in the air: a lamp's glow in the haze by the closed form along
  the view ray (no volume), and the sun's shafts by a low march through
  the haze that reads M3's ground map and the clouds' shadow map.
- Verified by: Sands' 22:00 views with its eight lamps as components,
  a wall between a lamp and the sand dark behind it, a vehicle's
  headlight as a spot, the passes' times with 8, 64 and 256 lights.
- **Built (2026-11-30): the Light component and clustered lamps.** A
  Light (`LightSpec`, `LightComponent`): `kind` "point" or "spot" (a cone
  down the object's own -Z, as a camera looks), `color`, `intensity` in
  candela, `range`, `spotAngle` and `innerSpotAngle` (whole angles in
  degrees) and `castsShadows`; parsed, saved, applied, read back after an
  edit, in the Inspector and `set_component_field`, in the Architect's
  prompt and the docs that list the components; module ABI 168, no
  behaviour sees it. Every lamp of a frame, the environment's `lights`
  and every Light's, up to 4096, is in a buffer; a compute pass
  (`ClusterLamps`, GL 4.3 through its extensions) lists for each of 16 x
  9 x 24 clusters of the view (slices growing with the distance, 0.5 to
  600 m) the lamps whose sphere meets it, up to 128; the object program
  reads its pixel's cluster. A lamp now gives a highlight as the sun does
  (`Highlight`, a metal's in its own colour) and a spot its cone. Where
  the GL has no compute (the Mac), the eight nearest are uniforms as
  before. `get_state`'s `game.render.lamps` says how many and whether
  clustered. Looked at with a night test of 8, 64 and 256 Light
  components on sand, every fourth a spot pointing down
  (`projects/lamps-test`, made by a script in the session's
  scratchpad): every lamp lights its pool, the spots' edges clean, a
  mirror ball shows each lamp's highlight. GPU medians (RTX 5080, 1920 x
  1080): the cluster pass 0.006 / 0.016 / 0.016 ms, the opaque pass 0.24 /
  0.20 / 0.20 ms at 8 / 64 / 256. Sands' eight lamps come through the
  clusters (`count` 8). Not yet: shadows (`castsShadows` is kept and not
  drawn), light in the air, Sands' lamps as components.
- **Built (2026-11-30): lamp shadows.** `DrawLampShadows`: one 4096
  square depth atlas of 512-texel tiles, a spot's one tile and a point's
  six (its cube's faces, each drawn a few texels wider than a quarter
  turn so no seam of light runs where two meet), for the casting lamps
  nearest the camera, as many as the quality's new `lampShadows` (0 to
  16, 8 by default; module ABI 169). A lamp keeps its tiles while it
  stands still, and they are drawn again only when an object in its
  reach has moved or been remade, at most twelve tiles a frame taken in
  turn; what holds the lamp inside it (its bulb, its fixture) casts
  nothing. The object program reads a lamp's tile with four filtered
  taps, pushed off the surface by a texel's width at its distance.
  Heightfields do not cast into it. `get_state`'s `game.render.lamps`
  counts the casting lamps and the tiles drawn. The environment gains
  `lampShare`, which a game sets while it runs and which every lamp is
  times, never saved: Sands puts its lamps out by day with it.
  Sands' eight lamps are now objects with a Light each, casting, where
  the environment's list had them (Sands' `scene.json`), and its
  Graphics tab has Lamp shadows (Off, 4, 8, 16; Low none, Medium 4).
  Looked at: the night test's pillars cast clean shadows from every
  lamp, none with lampShadows 0; Sands' camp by night as before, the
  machine under the office's lamp a little darker on its top, which the
  lamp now lights at a grazing angle from just above. Sands' tiles were
  redrawn every frame (something in reach changes), 0.37 ms a frame
  before the budget and 0.09 ms (p95 0.23) after it. Found on the way:
  the pass left the scissor box on its last tile and the colour pass,
  drawn with the target's scissor, drew nothing of the world; it puts
  the box back now.
- **Built (2026-11-30): light in the air.** `DrawAirLight`, a pass over
  the picture's depth before the post pass, adds onto the light what the
  haze between the camera and a pixel sends toward it, by how much a metre
  of it scatters (its amount over its distance): each lamp's glow, by the
  closed form of the inverse square along the ray (an arctangent), a
  spot's by its cone where the ray passes nearest; the ray is cut at the
  view's slices and each slice takes the lamps its cluster lists for its
  own part of the ray, so no lamp is counted twice; and the sun's light
  thrown forward (Henyey-Greenstein, 0.6) by a march of 16 steps over the
  first 150 m that asks the cascades whether each step is lit, thinned
  above the horizon as the sky's haze is. `set_raster_debug`'s
  `lampGlow` and `sunShafts` turn each off. Looked at: the lamps test in
  a thick haze shows each lamp's halo and each spot's cone of light,
  none with lampGlow off; a test of a row of tall posts against a low sun
  (`projects/shafts-test`) shows the glow round the sun broken by the
  posts and the shadowed air before the one in front of the sun; a
  first try brightened the whole sky and was thinned. Sands by day: 0.19
  ms a frame (median, p95 0.37). Sands' own haze is thin (0.5 over 600
  m), so its lamps' glow by night is faint, as it should be in that air.
  Not done of M4's verification: a weak GPU's times. A vehicle's
  headlight as a spot was added on 2026-11-30 (below).
- **Built (2026-11-30, Sands bbfaca97 on `claude/graphics-more`): a
  headlight on each driven vehicle.** A spot Light, the body's child high
  over its front, looking ahead and down (its beam meets the ground about
  halfway to its reach), casting shadows, made while the vehicle is
  driven and removed when it is not; lit by the scene's `lampShare` as
  the camp's lamps are, so none by day. Looked at by night on a new game
  from in front of each: the Sand Kart's, Sand Harvester's and Dune
  Dredger's beams lie on the sand ahead, the nozzle, header or drum
  shadowing the ground just before it, and the body round each lamp
  casting none of its shadow.

### M5 — Materials and particles

- glTF's emissive and occlusion maps, alpha as a cutout (alpha to
  coverage under MSAA) and as a blend, `doubleSided`, texture transforms;
  mips averaged in linear light; BC7 where BC1 shows.
- Puffs with an image or a flipbook, lit across their face, and by lamps.
- Verified by: a test scene of the glTF sample models beside their
  reference pictures; Sands' dust by day and under a lamp.
- **Built (2026-11-30): glTF's other material ways, and lamps on puffs.**
  `GltfLoader` reads a material's emissive map (times its factor and
  strength), occlusion map (its red takes the fill, by its strength; an
  image named as one is compressed as numbers, a new `Data` kind, so the
  red of a map whose green and blue are roughness and metalness survives),
  alpha mode, `doubleSided` (a back face lit as its own side) and the base
  colour's KHR_texture_transform (on the file's UVs, V down, turned round
  for the engine's). A cutout is drawn by alpha to coverage, its alpha
  made a step a pixel wide at the cutoff: a first try with discard put
  the possibility of a discard in the object program and Sands' camp
  paid a third more for its opaque pass (0.61 to 1.85 ms, the frame 9.2
  to 10.3 ms), which the coverage gives back (0.62). A blended part is
  drawn with what is seen through, by its image's alpha. A colour map's
  mips are averaged in linear light (the encoder's version 2, so every
  kept texture is made again once). Puffs take the lamps their cluster
  lists, as dust takes light, from every side. Looked at with a test made
  from nothing (`projects/material-test`, five quads written by a script
  in the session's scratchpad; the sample models were not downloaded):
  the cutout's holes clean, the blend fading across, the emissive map's
  stripes glowing (with an emissive strength of 3000: the engine's light
  is in physical units and glTF's factor of 1 is a nit, nothing in
  daylight), the occlusion's dark middle, the transform's turned and
  repeated letter. The transform's turn is the spec's matrix as best
  remembered and not checked against a reference picture; a double-sided
  part's back was not looked at; the puffs under a lamp were drawn with
  no error and not yet seen. Not done: puffs with an image or a flipbook
  (a ParticleSystem change, the scene contract's), BC7 (stb_dxt has no
  BC7 encoder; a vendored one is a new library and its notice).
- **Built (2026-11-30): cutouts in the sun's shadows.** A part cut out
  by its image's alpha is drawn into the sun's cascades by a program of
  its own (`SunShadowMap::BeginCutout`, its UVs laid on as the picture
  lays them, what is under the cutoff left out), a part at a time for a
  mesh that has one, drawn alone or instanced; every other caster keeps
  the depth program, which has no discard in it. Looked at with the
  material test from above under a low sun: the cutout's shadow on the
  ground is holed where it is. A blended part still casts whole.
- **Built (2026-11-30): BC7 where BC1 shows.** An encoder of the engine's
  own (`TextureCompression`, BC7's mode 6 alone: one line through colour
  and alpha a block, its ends seven bits a channel and a shared bit,
  sixteen steps a texel; the ends from the texels' first axis, then
  fitted to their steps by least squares twice), so no library and no
  notice. A colour or data map with alpha is BC7 in place of BC3, at the
  same size; one without is BC7 where BC1's error over its first level
  passes 3 levels of 255 a texel (root mean square), else BC1 as before.
  Only where the driver takes BPTC; the encoder's version 3, so kept
  textures are made again once. Sands: 8 of its maps went BC7 (38 MB;
  1,062 MB of textures in all), its pictures as before; the material
  test's alpha maps decode as BC3 drew them.
- **Built (2026-11-30): puffs with a picture or a flipbook, lit across.**
  A puff ParticleSystem's `image` is drawn over each puff's square in
  place of the soft dot (its alpha the shape, its colour times the
  puff's), cut into `imageColumns` by `imageRows` cells, a flipbook whose
  cell each `PuffParticle::frame` names, left to right from the top row,
  the fraction blending into the next; a system whose picture is not in
  yet draws nothing. Puffs are drawn in runs of one picture, back to front
  as before, so a frame of dots alone is still one draw. `litAcross`
  lights a round puff facing the camera as a ball: a normal where the
  pixel is on it, and the sun's and each lamp's light by
  0.5 + 1.5 f² of its wrapped cosine f, which is 1 over a ball's whole
  surface. Module ABI 170 (`PuffParticle` grew). Looked at with
  `projects/puffs-test` (dots, dots lit across, a 4×4 smoke flipbook
  whose cells grow with their number, written by its game every frame):
  the cells rise in order; under a sun low on the left, a lit-across
  puff's left half is the brighter (206 to 191 of 255), as bright as a
  plain one's (213) on the whole; at night its half toward a lamp is
  (125 to 93). Sands' dust and rain are as they were (it sets neither).

## Results

### M0 (2026-11-29, Windows, RTX 5080, driver 621.40, build 1228)

**The context.** `GL_VERSION 4.6.0 NVIDIA 621.40`, 32 samplers a stage,
and all seven extensions listed, in the window's shell and in its tab.

**The picture did not move.** A still scene made for it (`M0 Static`:
Sands' environment with a layer of clouds in place of the volume, a
ground, boxes, a metal ball, a glow, a see-through pane, a lamp) gives
the same picture to the bit before and after: 0 of 1,221,117 pixels
differ. Sands' own views do not repeat to the bit from one run to the
next of the same build (its clouds, grains and dust move by the clock):
two runs of the unchanged editor differ in 18,387 pixels of camp-1030,
19,152 of dunes-1030 and 37,127 of camp-2200, and the unchanged against
the changed in 27,412, 15,729 and 49,640, the same order. So a later
milestone's "nothing else has moved" is checked on the still scene, and
Sands' views are for the eye and for the times.

**The passes add up.** Their sum is within 1 to 8 % of the whole span's
GPU time in every view below.

**What the frame costs.** A development export of Sands 34, a new game,
render scale 1, vsync off, the editor idle on Home beside it; GPU
milliseconds, the median of 2 s; the views are
`graphics-quality-views.py`'s.

| view | 1920x1080 | of it ground | 2560x1440 | ground | 3840x2161 | ground | vertices a frame |
|---|---|---|---|---|---|---|---|
| camp-1030 | 3.40 | 1.68 | 4.72 | 2.57 | 8.62 | 5.18 | 10.3 M |
| dunes-1030 | 2.86 | 1.95 | 4.47 | 3.27 | 8.52 | 6.21 | 2.4 M |
| feet-1030 | 2.11 | 1.53 | 3.69 | 2.60 | 7.81 | 5.54 | 1.1 M |
| far-1630 | 2.61 | 1.72 | 3.99 | 2.87 | 7.17 | 5.36 | 3.6 M |
| dunes-1630 | 3.02 | 1.96 | 4.55 | 3.24 | 8.54 | 6.35 | 7.7 M |
| dunes-1730 | 2.99 | 1.85 | 4.50 | 3.13 | 8.29 | 5.82 | 11.4 M |
| camp-2200 | 3.52 | 1.74 | 4.91 | 2.84 | 8.70 | 5.48 | 12.6 M |
| dunes-2200 | 2.83 | 2.01 | 4.41 | 3.38 | 8.43 | 6.55 | 2.3 M |
| vehicles-1030 | 2.86 | 1.59 | 4.35 | 2.66 | 8.23 | 4.94 | 4.7 M |
| camp-drizzle | 3.04 | 1.67 | 4.60 | 2.58 | 8.22 | 5.09 | 10.3 M |

camp-1030 pass by pass, at 1920x1080 and at 3840x2161:

| pass | 1080p ms | 2160p ms | draws | vertices |
|---|---|---|---|---|
| cloud volume | 0.27 | 0.28 | 3 | 9 |
| sky | 0.04 | 0.13 | 1 | 3 |
| sun shadows | 0.30 | 0.31 | 56 | 5.87 M |
| - cascade 0 | 0.06 | 0.06 | 7 | 0.63 M |
| - cascade 1 | 0.07 | 0.07 | 16 | 1.34 M |
| - cascade 2 | 0.17 | 0.18 | 33 | 3.89 M |
| opaque | 0.41 | 0.91 | 99 | 2.31 M |
| instanced | 0.13 | 0.17 | 20 | 1.45 M |
| ground | 1.68 | 5.18 | 5 | 0.60 M |
| ambient occlusion | 0.10 | 0.37 | 6 | |
| mirage | 0.06 | 0.24 | 1 | |
| see-through | 0.02 | 0.02 | 13 | |
| puffs | 0.03 | 0.06 | 1 | |
| post | 0.12 | 0.38 | 8 | |
| ui layer | 0.02 | 0.07 | 172 | |
| resolve and present | 0.03 | 0.10 | 0 | |

**What it says.**

- **The ground is the frame.** The heightfield under its layer, five
  draw calls, is 1.5 to 2.0 ms of 2.1 to 3.5 at 1080p and 4.9 to 6.6 of
  7.2 to 8.7 at 2160p: 55 to 77 % of the picture, and it grows with the
  pixels (3.1 to 3.3 times from 1080p to 2160p). Everything else
  together is under 1.8 ms at 1080p. M2's first lever is what the
  object program does for a pixel of ground, before culling or levels
  of detail.
- **The vertices are in the cascades.** A camp view hands the GPU 10 to
  12.6 million vertices a frame, 5.9 to 9.2 million of them into the
  sun's three cascades and 3.9 to 6.8 million into the far one alone.
  On the RTX 5080 that is 0.3 to 0.45 ms. What it is on a weak GPU is
  not known, and is the first thing the Radeon run is for.
- **The rest is small here.** Post 0.07 to 0.17 ms at 1080p, ambient
  occlusion 0.1, the cloud volume 0.2 to 0.3 at every size (its rows
  are capped), the UI layer's 170 to 200 draw calls 0.02.
- **Vsync hides the cost in a window.** In a framed window with vsync
  on, "resolve and present" took 1.2 ms at 1440p and 3.5 ms at 1080p,
  and the whole span read 7.5 ms in every view at both sizes: the wait
  for the 120 Hz display, inside the span. With vsync off it is 0.03
  ms. Any whole-span number taken in a window with vsync on, before
  this, is suspect.
- **G56's 35 to 43 ms was not met again.** At 3840x2161 the export's
  frame is 7.2 to 8.7 ms. In the Debug editor at 1473x829 the same
  views took 2.7 to 4.0 ms, more a pixel than the export, on the test
  ground the editor's Play starts in and with the window's shell
  drawing beside it. Why the editor costs more a pixel was not looked
  into.

**Not measured:** any GPU but the RTX 5080; a mid-game base (300
robots); Sands with a render scale under 1.

### M1 (2026-11-29, the same machine and build)

**Nothing moved that was not meant to.** The still scene with ambient
occlusion, bloom, mirage and ink off differs from its picture before
only inside the see-through pane (40,483 pixels, all within its box);
with ink alone on, the same; in the Scene view 4 pixels differ, by 8 at
most. A red text added to it is #FF0000 in 3,675 pixels, and a white
text behind the pane is dimmed by it. Two pictures of the same frame are
equal to the bit, the dither with them.

**What was meant to.** A pane is mixed in linear light (brighter and
more of its own colour over bright ground). The mirage mirrors light
(up to 19 levels of 255 in its band). Bloom takes light: by day a white
box under a lamp is no longer washed out, and by night Sands' lamps, its
beacon and its lit window glow, where before they were white shapes with
hard edges (`camp-2200`, old beside new, in
`ghost-engine-workspace/work/m0/`: `before-a/` and `m1-sands/`).

**What it costs.** A development export alone, as M0's was, with the GPU
to itself (0 % before it began, no other editor running), twice over;
GPU milliseconds, M0's beside the better of the two runs:

| view | 1080p M0 | M1 | 1440p M0 | M1 | 2160p M0 | M1 |
|---|---|---|---|---|---|---|
| camp-1030 | 3.40 | 3.40 | 4.72 | 4.91 | 8.62 | 8.88 |
| dunes-1030 | 2.86 | 2.87 | 4.47 | 4.96 | 8.52 | 8.75 |
| feet-1030 | 2.11 | 2.18 | 3.69 | 3.86 | 7.81 | 8.44 |
| far-1630 | 2.61 | 2.64 | 3.99 | 4.09 | 7.17 | 7.29 |
| dunes-1630 | 3.02 | 3.03 | 4.55 | 4.62 | 8.54 | 8.75 |
| dunes-1730 | 2.99 | 3.02 | 4.50 | 4.57 | 8.29 | 8.49 |
| camp-2200 | 3.52 | 3.52 | 4.91 | 5.05 | 8.70 | 8.86 |
| dunes-2200 | 2.83 | 2.85 | 4.41 | 4.61 | 8.43 | 8.63 |
| vehicles-1030 | 2.86 | 2.94 | 4.35 | 4.70 | 8.23 | 8.51 |
| camp-drizzle | 3.04 | 3.03 | 4.60 | 4.52 | 8.22 | 8.30 |

On the mean 0.9 % more at 1080p (-0.3 to +3.1), 3.9 % at 1440p (-1.6 to
+10.9) and 2.9 % at 2160p (+1.0 to +8.1): within the tenth the budget
allows at 1080p in every view. The two runs agree to 0.02 ms in most
views and to 0.3 at the most. The ground pass costs what it did (4.9 to
6.6 ms at 2160p then, 4.8 to 6.3 now): writing half floats is not what
it pays for. What M1 adds is its last pass, 0.07 to 0.12 ms more at
1080p and 0.2 to 0.3 more at 2160p (0.3 to 0.4 became 0.5 to 0.7).

**A run that misled.** The first measurement of M1, the same day, read
14 to 27 % more at 1440p and 30 to 40 % more at 2160p, and three runs
after it 3.1 to 5.1 ms at 1080p. Another session's editor had Sands
open on the same GPU from 23:53 UTC (found by `nvidia-smi` and the
agents' endpoint files), and the first run was taken before the last
pass took alike samples once; which of the two it was is not known. A
measurement is taken with `nvidia-smi` at 0 % first.

### M2, what was priced first (2026-11-29, the same machine and build)

**The ground pass has no one lever.** A development export at 3840x2161,
the GPU to itself, each switch of `set_raster_debug` turned off alone
and the "ground" pass timed (`graphics-quality-price.py`); the pass is
6.1 ms with everything on in both views, and the same again after:

| left out | feet-1030 saves | dunes-1630 saves |
|---|---|---|
| heightfieldDetail | 1.04 ms | 1.38 ms |
| sunShadows | 1.01 | 0.70 |
| groundLines | 0.77 | 0.53 |
| heightfieldPixelNormals | 0.71 | 0.51 |
| softShadows | 0.58 | 0.27 |
| heightfieldsCast | 0.53 | 0.28 |
| meshImages | 0.52 | 0.34 |
| heightfieldSmoothNormals | 0.44 | 0.08 |
| ambientOcclusion (the fill's share kept) | 0.43 | 0.21 |
| groundMarks | 0.42 | 0.12 |
| aerialPerspective, clouds, cubic, spread | 0.26 to 0.37 each | under 0.2 |
| the rest | under 0.2 each | nothing measurable |

Nothing is half of it: the ground is many parts of a quarter to one
millisecond each, a fifth of a millisecond is what two readings of one
frame differ by, and what each saves is not what they save together.
Taking the pass down by a part at a time is a few tenths each against
the look the user tuned. What takes it down by much is fewer pixels: a
render scale under 1 with an upscale worth looking at, and quality
settings that leave parts out. Those are what a weak GPU needs, and no
weak GPU has run the views yet.

**The loader writes three vertices a triangle.** `GltfLoader` builds
`MeshVertex built[3]` for every triangle and pushes all three; a `Mesh`
is drawn by `glDrawArrays` over them. Sands' 65 models are 4.4 million
vertices so, 1.4 million as their files share them; the 27 its scene
names are 2.7 million against 1.0 million, 87 MB of vertices against 31
with 11 of indices. Sharing them is about 45 MB of video memory and 2.7
times fewer vertices through the vertex stage, in the picture and in
each cascade: on the RTX 5080, where the cascades' 6 to 9 million
vertices cost 0.3 to 0.45 ms, a tenth or two of a millisecond.

### M3, the far shadows of the ground (2026-11-29, the same machine and build)

**It is where the cascades stopped.** Sands at 16:30, the sun 6.1° up,
`terrainShadows` off and on (`ghost-engine-workspace/work/m0/`,
`m3-<view>-16.5-off.png` and `-on.png`). Looking at a dune with the sun
behind it, the shade on the slope before it ended in a hard line 100 m
from the camera and the slope past it was sunlit; it now goes on up the
slope and ends softly (78,699 pixels of 1,221,117 differ, below the
sky). In a valley between two dunes the floor the left dune shades is
dark (39,648 pixels). From the camp, whose ground is flat for some
hundreds of metres, little changes (1,700 to 4,700 pixels, the clouds'
own drift among them). No lit slope shows the map's samples.

**What it costs.** The ten passes take 0.35 ms on the frame they run,
fewer than one frame in twenty with the clock running (median and p95
0); the ground pass reads one texture more and costs what it did (1.54
ms against 1.53 at 1473x829).

**The bounce under a shadow.** The still scene differs from its picture
before only on the far box, which stands under a cloud's shadow (9,083
pixels, by 19 levels of 255 at the most, all within its box): its faces
take less from below. Sands' views draw with no program refused, the
ground and puff passes at what they cost.

**Contact shadows.** With the switch off the still scene is its picture
before to the bit. On, 247 of its 1,221,117 pixels change, by up to 84
levels, along where its boxes and its ball meet the ground. In Sands'
camp at 10:30 some 350 to 750 pixels change, by up to 94 levels, at the
feet of what stands there, and none on the hand or the tool; the sunlit
sand and its ripples take no grain from it. It is a small thing in these
views: what stands in Sands is large, and its cascades shade its feet
already. The pass costs 0.07 to 0.08 ms at 1473x829.

**The sky all round.** With the switch off the still scene is its
picture before to the bit. On, its metal ball reflects the sky from a
deep blue overhead to pale at the horizon where it showed one grey-blue
(18,338 pixels, 49 levels of 255 at the most). In Sands, where every
surface has a `skyReflection` of 0.5, 186,000 to 308,000 pixels of a
view change, by up to 53 levels at 10:30 and 80 at 16:30: the swept
floor's sheen is cooler, the sky's blue where it was a warm grey, and
the sand hardly moves. The cube's six faces cost 0.4 ms on the frame
they are drawn, one in twelve. A first build of it drew the stars a
degree and a half wide into the cube, which showed as blotches on the
ball; they are left out.

At the user's word it was looked at by night, at dusk and in the rain
(`m3d-night-*`, `m3d-dusk-*`, `m3d-rain-*`, `-off` and `-on`). At 22:00
4,249 pixels change, by 17 levels at the most: the night's sky is near
one colour. At 17:00 the floor takes the violet overhead where it was a
pinker grey (211,433 pixels, 59 levels). In a drizzle the first build
was wrong: the sky seen is the overcast's warm grey, the cube holds the
painted sky without its clouds, and the wet floor went a cooler, bluer
grey than the sky over it (411,662 pixels, 59 levels). So the cube is
taken by a share that falls from all of it at a cloud cover of 0.5 to
none at 0.85 (`u_skyCubeShare`), the fill standing in as before; Sands'
overcast is a cover of 0.97, and in its drizzle not a pixel changes
now.

**What all of it costs.** A development export alone, the GPU at 0 %
before it began, with everything built so far (M1, the far shadow, the
bounce, contact shadows, the sky cube); GPU milliseconds, M0's and M1's
beside it:

| size | M0 | M1 | M3 so far | against M0, mean | at the most |
|---|---|---|---|---|---|
| 1920x1080 | 2.11 to 3.52 | 2.18 to 3.52 | 2.29 to 3.71 | +8.2 % | +11.7 % |
| 2560x1440 | 3.69 to 4.91 | 3.86 to 5.05 | 4.06 to 5.58 | +9.1 % | +15.8 % |
| 3840x2161 | 7.17 to 8.70 | 7.29 to 8.88 | 8.17 to 9.49 | +9.4 % | +14.8 % |

Of M3's own 0.2 to 0.6 ms, the contact shadows are 0.10 ms at 1080p,
0.17 at 1440p and 0.39 at 2160p, the one pass of it that grows with the
pixels; the far shadow's map and the sky cube are drawn on few frames
and read 0 at the median; the ground pass is where it was (5.07 ms at
2160p in the camp). No program refused in the export.

**The occlusion by horizons.** Its debug view, `ambientOcclusionOnly`,
drew through the tone curve, so nothing in it was white; written at
twice the factor's light it reads near white, and showed SAO's fault in
Sands' office view: black smears some 40 pixels wide beside the pipe on
the wall, darker and wider in places, blots at the wall's foot and on
the glove. At a strength of 1 and no cut (25d45ee4) the pipe, the
plinth and the eave of Sands' office each had one even dark band, in
the picture and alone, and so had the test model's from a metre and
from eight; with it off and on 490,962 pixels of the office view
differed, by 203 levels of 255 at the most, a black band some 8 pixels
wide under the eave. With a cut of 0.2 (69725221; Sands at 0.2 m and
0.7) the same bands were a thin line each: 17,031 pixels of the office
view differed, by 129 levels at the most, and 11,435 of the test
model's far view, by 134, and the pass read 0.40 ms at 1473x829 of a
frame of 2.9 to 3.1 ms (0.09 ms as SAO at half size; 0.14 ms by horizons
at half size, 0.29 ms at full size before the sun's share and the wider
cap, which have more tiles drawn and the steps further apart). What was
left to see at a crease was a row of pixels that stepped dark and light
along it.

**The occlusion's bands, measured.** `graphics-quality-ao-band.py` reads
a picture along lines beside a crease and says how far each strays from
its own running mean over 24 pixels. The test model's eave from 7.5 m
(`--camera -5.5,1.7,6.5,-48,0`), the row above the crease, the crease's
own and the four below it, rms in levels of 255 (and least to most):

| | -1 | 0 | 1 | 2 | 3 | 4 |
|---|---|---|---|---|---|---|
| occlusion off | 2.02 (7.9) | 5.77 (26.4) | 2.06 (7.9) | 0.30 (1.6) | 0.28 (1.7) | 0.26 (1.3) |
| 69725221 | 2.88 (14.1) | 9.39 (38.6) | 4.43 (22.7) | 4.36 (20.8) | 2.80 (12.8) | 0.67 (3.6) |
| as it stands | 1.17 (7.9) | 4.41 (26.9) | 1.88 (9.6) | 0.69 (5.2) | 1.02 (6.7) | 0.27 (1.4) |

The crease's own row and the one each side of it carry the edge's
antialiasing, which the occlusion no longer adds to; the two rows of the
band below them stray by a level where they strayed by three and four.
(Read on the model with its parts' colours, `--colours`. In one colour,
as the model is made now, the same six rows read 0.53, 1.37, 0.51, 0.30,
0.28 and 0.26 with the occlusion off, the dark slab's edge against the
pale wall gone from them, and 1.58, 3.93, 2.22, 0.69, 1.02 and 0.27
with it on: the crease's own row is then the band's upper edge under
the lit underside, 56 levels of contrast where the picture without the
occlusion has 16, antialiased as an edge is.)
The same rows 2 and 3 in the other views: 0.36 and 0.38 from 4.7 m,
0.59 and 0.92 in the mirrored view, 0.30 and 0.32 looking up from
3.5 m, 0.43 and 0.48 from 5.9 m; from 11.7 m and from 20 m the picture
is the same with the occlusion on and off along the eave, its band
there faded. With the first look and without it no pixel of the seven
views differs. Along the eave of Sands' office, looked at from its yard
with the camera 12 degrees down and the ink off, the crease's own row
and the next stray by 1.66 and 2.30 where the edge alone, the occlusion
off, has 5.36 and 4.96, and where they had 3.92 and 3.41 while the
normals were read back mirrored; the band's rows under them 0.87 and
0.80 (0.48 and 0.45 off). Three pixels in forty of that crease still
read some 8 levels under their neighbours. In that view 11,039 pixels
differ with the occlusion off and on, by 106 levels at the most. The
pass reads 0.47 to 0.48 ms at 1473x829 by `measure_render` (0.92 to
1.32 without the first look, 0.24 at half size, 0.23 with one slice of
two steps, which is its copies, blur and tiles). No program refused.
Not measured: an export, 3840x2161
(the pass grows with the pixels), night, rain, the camp and vehicle
views, the still scene's picture against its own before, the half-size
path's picture.

## Acceptance

- On Windows. No Mac run and no traced frame is part of it (D1).
- M0's baseline is in Results. The budget, until a weaker GPU is
  measured: at 1920x1080 on the RTX 5080 a view costs 2.1 to 3.5 ms
  today, and a GTX 1650-class GPU is some eight to ten times slower,
  which puts today's frame near or over its 16.7 ms there. That is an
  estimate and no measurement. So M1 may add no more than a tenth to a
  view's time at 1080p (met: 0.9 % on the mean, 3.1 % at the most), and
  M2 must take the ground pass down; by how much is set once a weaker
  GPU has run the views.
- Every milestone ends with the baseline views captured again, each
  pass's time beside M0's, and the pictures old beside new: what was
  meant to change is the user's to call better (D3), and nothing else
  has moved.
- At the end: Sands' acceptance scene (300 robots, a mid-game base)
  holds 60 fps at 1080p on the weakest GPU at hand at a quality setting
  the game's menu offers, with the number and the setting recorded.
- CLAUDE.md, README.md, BUILD.md, SCENE-OBJECTS.md and the Architect's
  prompt say what changed, in the commit that changed it.

## Beside other plans

- sands-engine.md goes on for Sands' own look (E81's last stage among
  it); this plan is what those looks are drawn on. A look that leans on
  something here (lamps that cast, wet asphalt that reflects) waits for
  its milestone and is turned on in Sands' own repository after the
  engine's merge, as every engine change the game compiles against.
- rendering.md's out of scope (point and spot lights, image-based
  light, screen-space effects) and shared-shadows.md's (contact shadows,
  shadows from more than the sun) are taken up here.

## Out of scope

- The Mac and path tracing (D1); a Windows tracer; another graphics API.
- Deferred shading: the frame stays forward.
- Water and vegetation (Sands plans neither); depth of field, motion
  blur, chromatic aberration (against "clean and crisp").
- Temporal anti-aliasing as the default (D4).

## Risks

- **The look moves under M1, and may (D3).** Everything the user tuned
  in G48 to G56 was tuned through a curve applied a pixel at a time, so
  blends, edges and bloom will differ. The risk left is a change nobody
  meant, hidden among the meant ones: the opaque pixels' check is the
  guard, and the user's eye on the views, so M1 is not merged on numbers
  alone.
- **Half floats cost bandwidth.** At 3540x1992 a 4x `RGBA16F` colour is
  about 225 MB against 113, on a frame already over budget there. M0's
  numbers decide the format, and M2's quality settings are what a 4K
  screen leans on.
- **glad in a 4.6 context.** If an extension the plan needs is not set,
  the loader has to be generated again, in a folder the hook guards.
- **The low-end GPU cannot be reached.** If the integrated Radeon will
  not run an export, the budget is set from the 5080 scaled by pixels,
  and said to be a guess.
- **Size.** Five milestones, each more than a session. Each is merged on
  its own, and the plan may stop after any of them with the picture whole.

## Log

- 2026-11-29: the review (three read-only sweeps: the renderer's source,
  Sands' use of it, the rendering plans; Sands' G56 pictures looked at),
  reported to the user, who put the Mac and path tracing out of scope
  and asked for this plan. Checked in the source that day: the target's
  format and samples, the per-pixel curve and the three programs that
  apply it, the 3.3 request, the eight lamps, the one timer query,
  back-face culling enabled nowhere, the UI layer drawn inside the
  scaled target, glad's extensions, the two GPUs, and the lines quoted
  from Sands' plan. Not checked, taken from the sweeps: the soft
  shadow's taps, glTF's skipped fields, whether imported vertices are
  shared. No editor was run and nothing was measured.
- 2026-11-29, later: the plan committed (90f4b1d0) and pushed on its
  branch at the user's word, then the user's answer to the proposals:
  D2, D4 and D5 as proposed ("onaylıyorum"), D3 turned round ("görünüm
  korunmak zorunda değil, iyileşmesi, güzelleşmesi daha önemli"). The
  Goal, M1, M2, M3, Acceptance and the first risk were rewritten to
  follow it, and D6 with them, which is Claude's reading and not yet
  the user's word.
- 2026-11-29, M0: at the user's "Evet, başla". The worktree's editor
  built (1228), a Sands worktree of the same branch name made for the
  views; the baseline pictures taken with the unchanged editor, then the
  context, the sampler limit, the passes and the counts built, the
  pictures taken again, and the views timed in a development export at
  three sizes (Results). Two things the measuring itself found: Sands'
  pictures do not repeat to the bit between runs, and vsync in a window
  sits inside the whole span's GPU time. The integrated Radeon was not
  run: it needs a graphics preference set in Windows. Committed on the
  branch at the user's word (7cfc314b) and pushed.
- 2026-11-29, M1: at the user's "devam". The design settled on a display
  layer for what is authored in screen colours (above), built, the still
  scene compared with its pictures before, Sands' views taken and timed
  in an export. The narrower light format tried behind a switch and
  taken out again. Later runs shared the GPU with another session's
  editor (`editors/fervent-elion-7fc09d`, Sands open), found by
  `nvidia-smi` and the agents' endpoint files, and are not counted.
  Committed (caf68257) and pushed at the user's word.
- 2026-11-29, M2's first look: at the user's "devam". The ground pass
  priced part by part and the loader's vertices counted (Results), with
  `graphics-quality-price.py`. Nothing built: neither finding is a lever
  on this GPU, and the order of what follows was put to the user.
- 2026-11-29, the Radeon: at the user's "Radeon'u ölç". The graphics
  preference did not move the export off the RTX 5080 (M0's "Left");
  nothing was measured, and the registry is as it was.
- 2026-11-29, M3 begun: at the user's "Evet, M3'e geç", put to them as a
  change of D5's order while no weak GPU can be measured. The far
  shadows of the ground built and looked at in Sands at 16:30 and 07:30;
  committed (e036690c) and pushed at the user's word. Then, at "devam",
  the bounce made to follow the ground's shade and the puffs the far
  shadow (b40d2408, pushed), and then contact shadows (4895371d,
  pushed). The stepped shadow looked into and found to be its caster's
  shape (7570d79d). Then, at "devam" after the user had said they would
  look first, the sky all round as a cube for what reflects it
  (02e36b62, pushed, after a look by night, at dusk and in the rain at
  the user's word found and mended the cube under an overcast). Then all
  of it timed in an export at three sizes, and at the user's "AO'yu
  iyileştir" the occlusion given a wider second look, which the user
  found coarse and ugly ("şuanda AO kaba ve çirkin duruyor"); sixteen
  taps over a narrower disk were still coarse and uneven to them ("hala
  kaba, ayrıca düzensiz"), and the occlusion was made over by horizons,
  then mended a picture at a time at their word: denser, a light line
  at a crease, a grid under an eave, and at last on a plain Blender
  model they asked for, which showed the grid to be the screen's cap on
  the radius and the fill's share alone. Then thinner and lighter at
  their word (a cut; 69725221), and at their "neden hala ızgara (bir
  açık, bir koyu / düz temiz şerit şeklinde olmayan) görünüm hala devam
  ediyor?" the band along a crease measured and made even: six causes
  found and mended one at a time, four mendings tried and taken out,
  the cost brought back by a first look (Built, Results); the seventh,
  a normal read back mirrored, found last, in Sands' eave and not on
  the test model. The teeth along the lower edge of the roof's shadow,
  under that band, looked into and found to be the shadow map's texels,
  which no filter mends, and the dots along Sands' eave that are left
  with the occlusion off found to be the ink's (Built, "Seen on the
  way"); neither built. Then the test model made one colour at the
  user's word, which showed the occlusion's band clean and two more
  patterns that are not its own, a checker in the contact shadows and a
  comb in the sun's shadow on the plinth. At the user's "Evet, düzelt"
  both mended: the contact shadows blurred, the sun's maps at 4096
  after 2048, 3072 and 4096 were looked at and timed side by side.
- 2026-11-29, later: at the user's "gpu boşta", M1 measured again with
  the GPU at 0 % and no other editor running, twice: 1 to 4 % more than
  M0 on the mean at every size, the ground pass as it was. The 30 to
  40 % read before was not M1's.
- 2026-11-30: M0, M1 and M3's branch merged into master at the user's
  word ("bu noktaya kadar yapılanları birleştirelim"): master's move of
  CLAUDE.md's sections into `.claude/guide/` merged into the branch by
  hand, its six passages carried there; merged with `merge_all.py`
  (engine 1bc6b97b, version 1229, Sands d019dd9e), master's editor built
  at 1229 at their word. Then at "devam" M2 begun on a branch of its own:
  the Radeon still has no display (one monitor, on the RTX), so the
  vertices were shared first, which needs no weak GPU to be right.
- 2026-11-30, later: at "başla, bu 5 adımı bana sormadan bitirebilirsin"
  the rest of M2's list built and committed a step at a time: quality
  settings with the textures' size, back faces, the upscale, the
  settings priced, reversed depth. A Scene view that drew nothing, the
  uncovered mark's test turned the wrong way under the reversed depth,
  found against a window of master's build (`dev.py open m2-probe`) and
  mended before the commit. The timings shared the GPU with another
  session's editor (`editors/hand-feedback`, Sands open).
- 2026-11-30, evening: M2 merged into master (11741efc, version 1230) at
  the user's word; the weak GPU put last ("zayıf gpu yu en sona
  bırakalım"). At "şunları ve kalan tüm adımları bana sormadan
  tamamlayalım" the rest begun on `claude/graphics-rest` in the engine and
  Sands: first the UI layer at the window's own pixels (01753596), then
  Sands' settings a Graphics tab for the quality settings (Sands e12a09fe;
  first tried as rows under Display, which did not fit the page), then
  the world in the sky cube.
