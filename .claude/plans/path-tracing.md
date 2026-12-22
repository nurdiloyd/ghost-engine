# A path-traced picture: Metal path tracing for a scene that asks for it

**Status:** done (2026-10-22).

Its `path-tracing-fixtures.py` and `path-tracing-city.py` were
taken out on 2026-12-22, the work being done; they are in git at
`cf44d9b`.

## Problem

`SceneRenderer` rasterises: every MeshRenderer is drawn once, lit by the sun
through a 2048² shadow map covering 12 m around a point ahead of the Game
camera (`World::ShadowFrameRadius`, centred `FormerFixedCameraPose().distance`
along its −Z), plus a constant fill (`ambient`) that reaches every face alike,
occluded by nothing. So:

- a shadow ends 12 m from that point: a city or a long track has none past it;
- the fill knows nothing of the world: the inside of a box, the floor under a
  table and the gap between two buildings are as bright as open ground — no
  contact darkening, no light bounced off a red wall onto the floor beside it;
- an emissive surface glows and lights nothing around it;
- the roughness highlight is a fixed lobe of the sun alone; nothing reflects.

The user wants a game made with the engine to render with path tracing: light
carried by rays from the camera, bounced around the scene, gathered from the
sun, the sky and glowing surfaces.

## Goal

A scene that sets `"environment": {"lighting": "pathTraced"}` is drawn, in the
editor's Game view and in an exported GhostPlayer, by a Metal path tracer on
macOS: every pixel a path, the sun's hard shadow over the whole world, sky
light that is occluded, bounced light, emissive surfaces that light their
neighbours. In real time it is denoised and upscaled; when the camera and the
world stand still it converges to a reference image. A scene that does not ask
is drawn by today's raster renderer, pixel for pixel as now. Where Metal ray
tracing is not there (Windows, an Intel Mac, a build without the Metal half), a
path-traced scene is drawn raster, with one log line and a reason in `/state`.

## What was measured (2026-10-21, this Apple M2 Pro)

From probes in the planning and review sessions' scratchpads (not in the
repository), each rerun at least once; runs differed by 20–45 %:

- **The device.** Apple GPU family 8, `supportsRaytracing` and
  `supportsRaytracingFromRender` YES, no ray-tracing hardware (that begins with
  Apple9: M3, A17 Pro). Metal's intersector runs on the shader cores here; the
  same code runs on the hardware on M3 and later. Argument buffers tier 2.
  OpenGL here is `4.1 Metal`: no compute, no SSBOs, no image load/store, and no
  GL has a ray-tracing extension. So the tracer is Metal and the frame stays GL.
- **Rays** (probe kernel: constant albedo, geometric normals, 1 spp, a sun
  shadow ray at every vertex, sky on a miss):

  | Scene | 1800×1012 direct (primary + sun) | 1800×1012, 2 bounces | 720p, 2 bounces |
  |---|---|---|---|
  | 20 objects, 5.5k triangles, open floor | 1.9–2.3 ms | 11.9–13.0 ms | 5.8–6.9 ms |
  | 4,853 instances, 442k triangles | 9.4–13.7 ms | 52–78 ms | 27–40 ms |

  "2 bounces" counts every ray of the frame. The rays a bounce adds cost about
  150 M/s on the small scene and 80 M/s on the large one. The small scene's
  bounce rays mostly escape its open floor (2.39 rays/px in all); an enclosed
  room issues about 4 extra rays/px, roughly 5× the bounce cost. The large
  scene instanced 7 building prefabs 4,800 times, where Cities gives every
  building its own mesh, so real Cities is slower.
- **Acceleration structures.** The instance structure: 0.2 ms for 20 objects,
  0.72 ms for 4,853 (0.05 ms to refit). Triangle structures of 42 road meshes
  (269k triangles) in one command buffer: 58 ms.
- **Denoise and upscale.** `MPSSVGFDenoiser` (5 iterations, 3 channels) on real
  noisy inputs: 3.8–4.1 ms at 900×506, 16–17 ms at 1800×1012 (the planning
  probe's 0.3 ms ran on textures never written). `MTLFXTemporalScaler`
  900×506 → 1800×1012: 2.0 ms. A scaler is made for fixed input and output
  sizes and formats, synchronously: 330 ms the first, 82–84 ms after; its
  scale range here is 1.0–3.0 (queryable from macOS 14 only); it writes a
  private texture, so its output is copied into the shared surface.
  `MTLFXTemporalDenoisedScaler` (macOS 26) reports `supportsDevice` true here
  and runs in 4.4–8.4 ms, but Apple's tables list denoised upscaling from
  Apple9 and its output was never checked; nothing relies on it (M4 tries it).
  MPSSVGF is documented as incompatible with stochastic visibility, and its
  history is cleared whenever its textures are resized.
- **Metal ↔ GL.** RGBA16F (`'RGhA'`: `GL_RGBA16F`/`GL_RGBA`/`GL_HALF_FLOAT`)
  and R32F (`'L00f'`: `GL_R32F`/`GL_RED`/`GL_FLOAT`) IOSurfaces bind on both
  sides (`newTextureWithDescriptor:iosurface:plane:`,
  `CGLTexImageIOSurface2D` into `GL_TEXTURE_RECTANGLE` in the 4.1 core
  context, once at creation; `glBindTexture` each frame is enough). GL's row 0
  is Metal's row 0. With Metal `commit` + `waitUntilScheduled` (0.1 ms on the
  CPU) and nothing else waiting, 0 of 120 pipelined frames read stale data,
  one surface or two; with `commit` alone, 2–16 of 120 did. A composite that
  samples colour and depth and writes `gl_FragDepth` into the 4x MSAA target:
  0.7–1.2 ms at 1800×1012. A GL timer query around that composite counts the
  GPU's wait for the Metal frame (69 ms beside a 68 ms Metal frame).
- **Metal timing.** `GPUStartTime`/`GPUEndTime` spans overlap when frames are
  pipelined (25.5 ms per buffer where frames took 13.1 ms), so they overstate a
  stage. This GPU samples counters at stage boundaries only
  (`MTLCounterSamplingPointAtStageBoundary`, the timestamp set).
- **Kernels.** A trace kernel compiles under MSL 3.0 (macOS 13) with
  `intersector<triangle_data, instancing>` and `geometry_id`: 412 ms cold,
  39 ms warm; a compute pipeline from it 73 ms, synchronously.
- **Raster today** (M0's `measure_render`, 2 s, Game view 2528×1422 px): GPU
  median 0.8–1.7 ms over the ten test projects; with the GPU waited for around
  each frame, 2.0–2.3 ms wall time against a 1.4–1.9 ms query, so the query is
  the real GPU span. The frame interval measured 2.4–3.3 ms: vsync did not
  hold the editor to the display while these ran.

What that says before anything is built (estimates, ±40 %):

- a small open scene in the Game view, traced at half resolution per axis with
  2 bounces, the full-resolution depth pass, SVGF on the indirect light and the
  temporal scaler: about 12–14 ms (trace 5–6, depth 1.2, SVGF 2.5–4, scaler 2,
  composite 1) — 60 fps with little room; an enclosed room costs more;
- Cities seen whole in the editor: about 28 fps with 2 bounces, 40 with 1; in
  a player at 2560×1440 about 16 fps with 2 bounces, so the quality controller
  (D7) lowers the resolution or the bounces there;
- a still view converges in seconds (about 4 s to 256 samples, small scene).

## Decisions

- **D1. Every pixel is path traced, in real time too.** In a scene that asks
  for it, what the camera sees is found by rays, and so is all of its light:
  there is no raster visibility pass under the tracer. In real time it is
  traced at a resolution the quality controller picks (D7), at 1 sample per
  pixel, denoised and upscaled to the target; still, it accumulates.
  What follows from it, settled with the plan:
  - visibility for depth and coverage is also found by rays: one unjittered
    ray per TARGET pixel, whatever the shading resolution, because everything
    drawn after the world (sprites, text, the editor's grid and gizmo, Cities'
    overlay) depth-tests against it;
  - sprites and text stay what they are: unlit, never shadowed, drawn by the
    raster sprite program after the traced picture, against the traced depth.
    They were never lit, so tracing them would cost and change nothing. One
    difference follows and is accepted: a sprite behind a see-through mesh is
    drawn over it (raster sorted the two together);
  - see-through meshes are traced (see "See-through").
  Recommended was ray-traced lighting over the raster pass, with a still
  path-traced mode. Decided 2026-10-21: full path tracing (option b).

- **D2. Metal on the Mac; raster everywhere else, and no Windows code now.**
  The tracer is Metal (`MTLAccelerationStructure`, compute kernels with
  `intersector<>`), in the runtime, so the editor, every game and GhostPlayer
  share it. Elsewhere a path-traced scene is drawn raster: the `None` halves
  (`RayTracingServiceNone.cpp`, `PathTracerNone.cpp`) answer "unavailable",
  only so the Windows build keeps building — and a Mac configured with
  `-DGHOST_RAY_TRACING_BACKEND=none` compiles them, which is how that is
  checked here. A backend-neutral CPU half (`PathTracer.cpp`: the gather, the
  keys, the material table, the still-hash) keeps a later Vulkan or D3D12
  tracer to its GPU half. Recommended was GL fragment shaders on both
  platforms. Decided 2026-10-21: Metal (option b), and Windows is not coded.

- **D3. A scene opts in with `environment.lighting`.** `"raster"`, the default
  and never written, or `"pathTraced"`. A scene file that never names it is
  byte-for-byte what it was, and so is its picture. The editor gets a command,
  `set_lighting`, which writes the environment and saves it as `set_sky_color`
  does (an environment edit is not an undo step today, and this plan does not
  make it one). The settings popup's switch and the Architect's line come at
  M4, when the picture is a finished one. Decided 2026-10-21: as recommended
  (option a).

- **D4. The sun is hard and traced every frame.** One shadow ray per shading
  point toward `sunDirection`, never accumulated, so a shadow never lags a
  moving body and direct sunlight has no noise (the denoiser is given the
  indirect light alone). No sun cone, no `sunAngle` field. Decided
  2026-10-21: as recommended (option a).

- **D5. A ray that escapes brings back `ambient`; the background stays what
  raster shows; `emissiveIntensity` makes a glow a lamp.**
  - A bounce or reflection ray that hits nothing returns the scene's
    `ambient` colour as a uniform sky. A face that sees the whole open sky
    then receives exactly today's fill, so an opted-in scene keeps its
    calibration; what changes is what the world occludes and bounces.
  - A camera ray that hits nothing leaves the pixel to the background raster
    already drew: the tracer writes coverage, and the composite blends the
    traced colour over the target by it. So the Game view's `skyColor` stays
    encoded as raster writes it (through no exposure and no tone curve), and
    a scene with none shows the host's own background (the editor's and a
    player's differ, and both follow the theme), with antialiased edges.
  - New MeshRenderer field `emissiveIntensity`, ≥ 0, default 1, never written
    at its default: the emitted radiance is `emissive × emissiveIntensity` in
    both renderers. Raster draws a brighter glow (its tone curve rolls it
    off) and lights nothing; the tracer lights the neighbours with it. A lamp
    is an emissive sphere with an intensity of 5–50.
  Recommended was the first two without the new field. Decided 2026-10-21:
  with `emissiveIntensity` (option c).

- **D6. The Scene view stays raster, with a preview switch.** The editor's
  camera view draws raster whatever the scene says, until
  `set_scene_shading {"mode": "pathTraced"}` turns on the path-traced preview,
  as Blender's Solid/Rendered switch does. The flag is the editor's (not
  saved in the scene) and lives in `RayTracingService`, which `SceneRenderer`
  reads, so `GameFrame` does not change. The command lands at M1b (so the
  grid can be tested against traced depth); its toggle beside the Scene/Game
  switch at M6. Decided 2026-10-21: as recommended (option a). Its form
  decided 2026-10-22, as recommended: two icon buttons right of the Scene/Game
  toggle, raster and path traced as Blender's Solid and Rendered, the one in
  use lit as the live view is, drawn for every project in both views and dim
  and deaf wherever the choice changes nothing (the Game view, a raster
  scene, a Mac that cannot trace); the command keeps working everywhere, and
  no key is bound (the palette has both choices).

- **D7. Quality is automatic, with a command; no ABI change.** The renderer
  holds a frame budget, by default 85 % of the display's refresh period
  (14.2 ms at 60 Hz), by moving the traced resolution per axis through a few
  quantised steps between 1/3 and 1 of the target (each step restarts the
  denoiser's history, so it steps with hysteresis), and the bounce count
  between 1 and 3, from Metal's stage timestamps. A runtime command,
  `set_path_tracing_quality {"budgetMs", "resolutionScale", "bounces",
  "samplesWhenStill", "enabled"}`, pins any of them, in the editor and in a
  player; the pins live in `RayTracingService`, so they survive the reload
  after an AI turn. Nothing reaches `IGame` or `GameFrame`. Decided
  2026-10-21: as recommended (option a). Decided again 2026-10-22, on M4's
  numbers (both as recommended): the budget is 85 % of the display's
  refresh period but never of less than 60 Hz's (14.2 ms on a 120 Hz
  display, where 7.1 ms bought the lowest quality and still missed), and it
  covers the WHOLE frame — the tracer's GPU time and the ~6 ms the rest of
  this Debug editor's frame takes — measured as the frame's work, from one
  swap's end to the next swap's call (`TimeService::NoteSwap`), which holds
  the wait for the tracer and leaves out the wait for the display. And the
  silhouette line below full size reads within one traced pixel, at p95 as
  the interval line reads.

- **D8. Small scenes first; Cities at M5, on a copy.** M1–M4 are verified on
  the fixtures below and the copied debug projects. Cities (thousands of
  buildings, each its own generated mesh; roads rebuilt on every edit) comes
  at M5, on a copy of its scene, because its `scene.json` is the user's save.
  Decided 2026-10-21: as recommended (option a).

## Design

### Where it lives

All of it in the runtime (`ghost-engine-runtime`), because a player has no
editor and a game module compiles none of it:

- `Contexts/Services/RayTracingService.h/.cpp`, with
  `RayTracingServiceMacOS.mm` or `RayTracingServiceNone.cpp`
  (`GHOST_RAY_TRACING_BACKEND`). An `IAppContextUnit` added in `AppContext`
  between `CommandRegistry` and `AgentServer`, so it binds after the registry
  its state section goes into, and lives as long as the process: it survives
  `GameHost::Reload` after every AI turn, and the game (with its PathTracer)
  is cleared before it shuts down. It owns what is slow to make and the same
  for every game: the device, the queue, the compiled kernels and pipelines,
  the scaler cache (M4: one fixed scaler per traced size and target size,
  made on a serial dispatch queue of its own, kept for the target size last
  asked for only; `Shutdown` waits up to 5 s for the queue), D6's preview
  flag, D7's
  pins, and a pointer to the active PathTracer (registered and cleared by the
  PathTracer). It registers the runtime commands `set_path_tracing_quality`
  and `render_frames`, answering the latter from its `Update`, and in a Debug
  build `set_path_tracing_debug`, the milestones' levers.
- `Contexts/Game/PathTracer.h/.cpp` (the neutral CPU half) with
  `PathTracerMetal.mm` or `PathTracerNone.cpp` behind a pimpl: the per-game
  half, a member of `SceneRenderer` beside `SunShadowMap shadowMap`. It owns
  what dies with the game: the mesh and texture caches, the per-frame
  buffers, the accumulation and history targets, the IOSurfaces and their GL
  textures, the composite program.
- Kernels in MSL, embedded as raw strings in the `.mm` (as every GLSL program
  is a string in its `.cpp`), compiled at run time with
  `languageVersion = MTLLanguageVersion3_0` (what macOS 13 has) and their
  pipelines made asynchronously, so no Metal toolchain is a build
  prerequisite and nothing new ships. Until the pipelines exist,
  `rayTracing.state` is `"compiling"` and a path-traced scene draws raster.
- The `.mm` files compile with `-fobjc-arc -Werror=unguarded-availability-new`
  (the Debug build's deployment target is the host's, so an unguarded newer
  API would otherwise pass here and crash on macOS 13). MetalFX and
  MetalPerformanceShaders are linked PRIVATE.
- The device is the system default and must be Apple silicon (Apple7 and
  later): an Intel Mac may report `supportsRaytracing` on a GPU none of this
  was measured on, and with two GPUs the Metal device might not be the one GL
  draws on.

### The frame

In `SceneRenderer::Render`, after the camera and `ResolveEnvironment`: when the
scene's lighting is `pathTraced`, the view is the Game view (or the Scene view
with D6's preview on) and the PathTracer is ready, the shadow pass and the
opaque pass are replaced by these steps. GameHost's clear and the Game view's
sky clear stay as they are.

1. **Gather** (main thread). Walk the registry view the opaque pass walks:
   instances (mesh key, 3×4 transform with each scale axis clamped to 1e-4 of
   the largest — an entity scaled to nothing on one axis is a real floor —
   previous transform, material index) and materials (linear albedo, section
   colours, texture, tiling, stochastic, roughness, linear emitted radiance,
   opacity). `SceneRenderer::LastView` stays unjittered: behaviours' pointer
   and Cities' `GroundPointUnder` read it.
2. **Meshes.** A mesh's triangle structure, with vertex normal, UV and index
   buffers beside it, is built once per key: the cube and the sphere from
   exactly the tessellation `MeshLibrary` draws, through static builder
   functions (Cities embeds a `MeshLibrary` by value, so its members do not
   change); a project's mesh from CPU vertices `AssetService` keeps in its
   private loaded-mesh record; a generated mesh with each section a geometry
   (a hit's geometry id picks the section colour; no sections is one white
   section). Keys: a mesh name, a generated mesh's `shared_ptr` + `version`,
   an asset name + the generation `AssetService` bumps when it reloads the
   file. Buffers and structures come from a few `MTLHeap`s, made resident with
   one `useHeap:` each (not done: `useResources:` each frame, and M5 found
   heaps not needed at a city's size); textures go into the material buffer as
   `gpuResourceID`s. Builds are batched into command buffers of at most
   ~50 ms of GPU work; an entry is released once no instance references it and
   the buffers that used it have completed.
3. **Instances.** The instance structure is rebuilt every frame (0.72 ms at
   4,853 instances), so no refit rule is needed.
4. **Depth** is raster's own: before the picture, GL draws the opaque
   MeshRenderers' depth with the colour mask off, exactly as the opaque pass
   would (`SceneRenderer::DrawDepthOnly`), and the composite writes none. (M4: as
   a ray pass, this step cost 2.2–3.8 ms a real-time frame at 2528×1422;
   raster's depth costs about 0.3 ms of CPU and next to nothing on the GPU.) The front layer of a frame with something see-through in it is still
   found by one unjittered ray per pixel centre at the target's size
   (`primary`).
5. **Trace** at the traced size: per pixel a jittered camera ray; at each hit
   the BSDF, the sun by one shadow ray (D4), the emitted radiance (D5); then a
   bounce, up to the bounce count, with Russian roulette; an escaped bounce
   returns `ambient`. Writes noisy HDR light (direct and indirect apart),
   albedo, normal, linear depth, motion.
6. **Still or moving.** When a hash of the camera, the instances, the
   materials, the environment, every structure's generation, the target size,
   the view, the quality and the seed is last frame's, the sample is added to
   the accumulator, and once `samplesWhenStill` are in nothing more is
   dispatched (the last result is composited again). Otherwise MPSSVGF on the
   demodulated indirect light, then the temporal scaler to the target.
   (A hash, not a write counter: Cities' buttons rewrite their colours every
   frame.) The history (the denoiser's and the scaler's) is let go after an
   application frame that showed no real-time picture, on a change of the
   projection, and with a new traced size; a frame whose picture did not
   change shows the last one again, for up to four frames, and keeps it
   (M4). An instance with no previous transform keeps the history, its
   pixels moving with the camera's only.
7. **Resolve** into the shared surfaces at the target's size: RGBA16F linear
   HDR with coverage in alpha, the front layer, and a real-time picture with
   the still picture's share in alpha (M4); an R32F surface carries only the
   stamp and the test pattern's depth. `commit`, `waitUntilScheduled`;
   a `glFlush` comes before Metal writes a surface GL has read (the swap is one
   today; a second traced view in a frame would need its own).
8. **Composite** (GL) into GameHost's bound target: exposure, `ToneMap` and
   `EncodeSrgb` — the GLSL the object shader uses, moved into a shared snippet
   as `SunShadowMap::ReceiverGlsl()` is shared, with `kDefaultAmbient`,
   `kSunStrength` and the specular constant shared with the MSL from one
   header — then blended over the target by coverage (`texelFetch` on
   `sampler2DRect`; the kernel writes bottom-up, so rows match GL's), depth
   written only for the test pattern. GL state goes back as
   `SunShadowMap::EndCasters` puts it; unit 0 is left active.

Then the see-through pass draws sprites and text only, against the traced
depth, and everything after `SceneRenderer` (Cities' `OverlayRenderer`, the
grid, the gizmo, `DrawPanelHole`, the HUD, `/screenshot`) is unchanged.

**Readiness.** Until every mesh in the frame has its first structure, and in
motion until the scaler for the size exists, the frame is drawn raster. After
that, a mesh whose new version is building is traced with its previous
version's structure (M5: structures are built within a budget of each frame,
and the previous one is the last the entity's slot was traced with). A scaler is fixed to one traced size and one target size
(M4): one is made per resolution step, on a dispatch queue of the service's,
the current step's and its neighbours' ahead of a move, and the controller
moves only to a step whose scaler is made. `rayTracing` reports `state`
(`unavailable`, `compiling`, `ready`) and the backend `memoryMB`.

### Lighting the tracer must match

- Direct sun: `kSunStrength × max(N·L, 0) × sunIntensity × sunColor`, the
  shading normal through raster's cofactor normal matrix, the sphere smooth
  (its normal is its position), facing the ray, nothing culled by winding.
- The parity BSDF (`bounces: 0`, M2): raster's own `SunHighlight` (its
  exponent and normalisation, weighted `1 − roughness`) and `ambient` added
  unoccluded. The path BSDF (M3): Lambert plus a GGX dielectric lobe
  (F0 = 0.04) weighted `1 − roughness`, so roughness 1 is pure Lambert and an
  open matte face reads raster's fill exactly.
- Textures: `RGBA8Unorm` (not `_sRGB`), mipmapped, decoded with the same CPU
  decode raster uploads (`TextureLoader` split into a decode and a GL upload),
  sampled at a level from the ray's footprint (ray cones), `DecodeSrgb` after
  filtering, the hex tiling given that footprint for its gradients.

### See-through

Raster draws a see-through mesh's camera-facing side only, one layer, with no
depth write and no shadow. The tracer keeps those rules, deterministically
(SVGF cannot take stochastic visibility): shadow rays ignore instances with
opacity below 1 (an instance mask); at the first front-facing hit on a
see-through entity a bounce adds `opacity ×` that surface's own light
(emitted, sun, and `ambient` as raster lights it) and goes on straight through
with `1 − opacity` of its throughput, once per entity per path; depth, normal
and albedo for the denoiser and the composite come from the first opaque hit.
The camera ray's see-through surfaces (M3) are a front layer of their own,
written beside the picture with their weight
(`αᵢ × Π(1 − αⱼ)` over the ones in front) and blended over it by the
composite after the tone curve, as raster's see-through pass blends a pane:
blended before it, in linear light, pt-glass's blue pane over its white floor
would read 27 levels redder than raster's (worked from raster's own pixels:
pane alone 47, floor 207, raster's blend 127, the linear blend 154).

### Threading and lifetimes

Metal objects are made and used on the main thread, as GL is. The exceptions:
the library compile and the pipelines are made on Metal's own queue and
published through an atomic, and scalers on a dispatch queue of the
service's, published under a mutex, whose group `Shutdown` waits for; a
command buffer's completion handler captures a `shared_ptr` to a small state
block of atomics (never `this`) and stores its status and error code there. The
PathTracer's destructor waits for its in-flight buffers before it frees
anything; `RayTracingService::Shutdown` waits for the compile and joins the
worker. A command buffer holds at most one sample or about 50 ms of GPU work:
a still picture's first sample is traced whole, cut into command buffers by
what a pixel has cost lately, and every later one a band of rows a frame, about
20 ms of them (M3). On a command buffer's error the main thread turns the
tracer off for the session, logs one line and sets `rayTracing.reason`: macOS
revokes a process's GPU access after repeated timeouts, and that would take
the editor down. (Measured at M3: macOS let a 10.6 s dispatch finish and
stopped the next one as `Internal`, not `Timeout`, so every error counts.)

### Timing

M0 built the instruments every later line is accepted on: `game.render` in
`/state` (the last second) and `measure_render {"seconds", "finish"}` (a window
of its own), from `RenderTiming`, which GameHost calls around the game
target. On a traced frame the GL query includes the GPU's wait for the Metal
frame, so `gpuMs` is then the whole picture's cost. The tracer's own stages
are timed by an `MTLCounterSampleBuffer` at stage boundaries
(`sampleBufferAttachments` on each compute pass, empty passes around the MPS
and MetalFX encodes), reported per stage in `rayTracing`, and that is what
D7's controller reads — never `GPUStartTime`/`GPUEndTime` spans. The
composite's own cost is measured by difference:
`set_path_tracing_quality {"enabled": false}` against true on the same still
frame.

### Fixtures

`.claude/plans/path-tracing-fixtures.py install` writes them as projects into
a checkout's (untracked) `ghost-engine-workspace/debug-data/projects/`, and
`shoot OUT [names]` screenshots and times them in the running editor. Every
"diff" below is `pixels-debug.py diff --threshold 0 --crop <game.render.target>`
unless it says otherwise, and every capture waits for `rayTracing.state` =
`ready` and `pendingStructures` = 0, then takes the second of two screenshots.

| Fixture | What it is | For |
|---|---|---|
| `pt-white` | a matte white cube with its top turned to the default sun (raster: 247), a black cube glowing `#404040` (raster: 64 at intensity 1, 125 at 4), a plane scaled to 0 on Y, sky `#87CEEB` | M1a, M2, M6 |
| `pt-room` | a white floor beside a sunlit red wall, a grey box seen from its shaded side | M3 bleed and corner |
| `pt-lamp` | a closed room of six wall boxes, the camera inside, an emissive sphere | M3, M4 enclosed cost |
| `pt-texture` | one checker image plain, tiled 3×3, and tiled stochastically | M2 |
| `pt-glass` | a pane at opacity 0.5 over a floor, a post and a sprite behind it | M3 see-through |
| `pt-mover` | a cube a behaviour slides at 8 m/s across a dark wall (Play) | M4 |

The copied debug projects (`a small wooden table`, `rotation-physics`, `a
straight race track`, `Commands test`) are the "raster unchanged" set. Their
raster baseline from build 669 (before any of this) and every milestone's
captures are kept in the worktree's
`ghost-engine-workspace/debug-data/screenshots/path-tracing/<milestone>-<build>/`.

## Scene contract

- `SceneSpec.h`: `EnvironmentSpec::lighting` (there is no environment edit
  spec; the environment is read whole); `MeshRendererSpec` and
  `MeshRendererEditSpec::emissiveIntensity`.
- `SceneParser`: `ReadEnvironment` gains a problems list, for an unknown
  `lighting` value, which the scene check reports to the Architect; the
  MeshRenderer edit read, merge and write; both omitted at their defaults.
- `SceneService`: `MeshRendererOf` / `MeshRendererSpecOf`, or the field is
  lost on every round trip, Stop included. `Components.h`:
  `MeshRendererComponent::emissiveIntensity`; raster multiplies its emissive.
- `SceneGame`: the MeshRenderer's inspector field (≥ 0, no ceiling) in
  `ReadComponents`/`WriteComponent`, which `set_component_field` shares; a
  `lighting` Choice field in `ReadEnvironment`/`WriteEnvironment`, which
  today answer the sky colour alone.
- `kArchitectSystemPrompt`: `emissiveIntensity` at M1a (it works in raster);
  `pathTraced` at M4, in prose only and kept out of the worked JSON (the
  Architect copies worked examples verbatim), with what it costs and when to
  ask for it, and that under it `ambient` is the sky's light rather than "the
  inside of every shadow".
- No change: the template (a new scene comes from `SceneParser::NewScene`),
  `GhostBehaviour.h` (a behaviour's MeshRenderer carries only `color`), so
  `GHOST_BEHAVIOUR_ABI_VERSION` stays.
- `GHOST_MODULE_ABI_VERSION` + 1 in M1a (57 → 58 as of today): Cities builds a
  `SceneSpec` and its components. Later state is kept inside `SceneRenderer`
  and `PathTracer` (behind `SceneGame`'s `unique_ptr`), `RayTracingService`
  (which no module calls) and private or appended members of `AssetService`;
  `Mesh` and `MeshLibrary` keep their members. Anything else that changes a
  layout a module sees bumps again.

## Milestones

Each lands as one verified commit on `path-tracing`; each is reported and
waits for the go-ahead before the next. Docs change in the milestone whose
facts they state (CLAUDE.md, README.md, BUILD.md, SCENES.md, ARCHITECTURE.md).

### M0 — The instruments

- `RayTracingService` (Metal half, `None` half, `GHOST_RAY_TRACING_BACKEND`),
  registered in `AppContext`; `/state` `rayTracing`: `state`, `available`,
  `reason`, `backend`, `device`, `gpuFamily`, `supportsRayTracing`,
  `supportsRayTracingFromRender`, `hardwareRayTracing` (from the family),
  `svgf`, `temporalScaler`, `denoisedScaler`. `GHOST_RAY_TRACING=off` (a
  player started from a shell; `open -n --env` for the editor) turns it off.
- `RenderTiming`: `/state` `game.render` (`gpuMs`, `cpuMs`, `frameMs` as
  median, p95, max, mean and samples over the last second; `target` in
  screenshot pixels; `measuring`), and `measure_render {"seconds", "finish"}`
  (the same over a window of its own, with `framesOver33Ms` and
  `framesOver83Ms`, answered when the window is over).
- `pixels-debug.py diff --crop` and `stats`; the fixtures script.
- Accept: `rayTracing` reports this M2 Pro; `measure_render` GPU numbers are
  checked against `finish`; the copied debug projects diff to 0 against build
  669; the `none` backend and a macOS 13 deployment target compile;
  `GHOST_MODULE_ABI_VERSION` unchanged.
- **Verified** 2026-10-21, build 672:
  - `rayTracing`: `ready`, Metal on Apple M2 Pro, `apple8`, no hardware;
    SVGF, the temporal scaler and (reported) the denoised scaler supported.
    Started with `GHOST_RAY_TRACING=off`: `unavailable`, its reason, and one
    log line.
  - Raster unchanged: the four copied projects, Game and Scene view, diff to
    0 pixels at threshold 0 against build 669.
  - The timer: a query that stopped after `IGame::Render` read 0.01–0.06 ms
    (the tiled GPU carries the pass out at its end), so the span runs to the
    resolve. Against `finish` (the GPU waited for around each frame): pt-white
    1.43 ms query / 1.98 ms wall, the table 1.74 / 2.30, in the Game view; in
    the Scene view the query reads 2.59 ms without `finish` and 1.95 with it,
    so other GPU work queued around the span is counted when nothing waits.
  - Raster cost, Game view 2528×1422, GPU median: pt-white 1.38, pt-room
    1.48, pt-lamp 1.64, pt-texture 1.47, pt-glass 1.39, pt-mover 1.54, the
    table 1.70, rotation-physics 0.90, the race 0.79, Commands test 1.34 ms;
    frame interval median 2.4–3.3 ms, 0 frames over 33 ms.
  - The fixtures as designed: pt-white's sunward face 247, its glow 64.
  - `-DGHOST_RAY_TRACING_BACKEND=none` builds the runtime, linking no MetalFX
    or MPS; `-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0` builds it with no
    availability error (runtime `minos 13.0`). `GHOST_MODULE_ABI_VERSION` is
    57, as before.

### M1a — The contract, in raster

- The scene contract above, every sync point, the ABI bump; `set_lighting`;
  `emissiveIntensity` in raster and in the inspector; `emissiveIntensity` in
  the Architect's prompt. pt-lamp gets `emissiveIntensity` 20.
- Accept: the raster set and every fixture (pt-lamp before its intensity is
  set) diff to 0 against M0; a scene with `emissiveIntensity` 1 written into
  it diffs to 0 and saves without it; pt-white's glow reads 64 at 1 and 125 ±1
  at 4; `set_lighting pathTraced` saves `"lighting": "pathTraced"` and draws
  raster (no tracer yet) with `rayTracing.state` unchanged; an unknown
  `lighting` value is a scene problem; Stop keeps `emissiveIntensity`.
- **Verified** 2026-10-21, builds 673 and 674 (module ABI 58):
  - Raster unchanged: all ten projects, Game and Scene view, diff to 0 pixels
    at threshold 0 against M0's build 672 (every module rebuilt at ABI 58);
    after the review's fixes, four of them again on 674, also 0.
  - pt-white's glow: 64 at `emissiveIntensity` 1, 125 at 4 (set by
    `set_component_field`), 64 again on undo; the file holds the field at 4
    and not at 1. Play then Stop at 4 keeps 4 (and 125). An intensity of 3000
    survives an edit of another MeshRenderer field (the inspector has no
    ceiling, as the file has none), and two undos put the file back exactly.
  - `set_lighting pathTraced`: the file's environment becomes `{"skyColor":
    "#87CEEB", "lighting": "pathTraced"}`, the picture diffs to 0 against
    raster, `rayTracing.state` stays `ready`; `raster` takes the field out
    again; neither is an undo step. During Play it answers `saved: false`
    ("for this run only") and Stop puts raster back.
  - Written by hand, `"emissiveIntensity": 1.0` and `"lighting": "fancy"`:
    the picture diffs to 0, the log reads `[SceneParser] The environment's
    "lighting" is "fancy"; it is "raster" or "pathTraced", and was read as
    "raster".` (the same list ProjectTools' scene check gives the Architect),
    and the next save writes the file back to exactly its M0 content.
  - pt-lamp at 20: the lamp reads (255, 224, 161) against (250, 224, 170) at 1
    — raster's tone curve keeps the hue — and the walls 78 in both: raster
    lights nothing with a glow. The prompt now says so.
  - The inspector's label column widens past 98 points only for a name that
    needs it ("emissiveIntensity"), with a 10-point gap.
  - An adversarial review of the diff (three lenses, each finding checked by
    a skeptic): seven of ten findings confirmed and fixed (the inspector's
    ceiling, `set_lighting` during a run, three stale comments, the prompt
    line, the label column, the fixtures script's unknown names).

### M1b — A Metal picture in the GL frame

- `PathTracer` (the three files), the IOSurfaces, the shared tone snippet and
  constants header, the composite with coverage and depth, a test kernel in
  place of the tracer (a colour ramp in x and y below the tone curve's knee, a
  constant depth, coverage 0 in one corner, the frame index in one pixel),
  `set_path_tracing_quality {"enabled"}`, the bare `set_scene_shading`
  command, `set_window_size {"points": [w, h]}` (also in a player), and the
  `compiling` state.
- A stale-frame counter on the GPU: after the composite, a 1-pixel draw that
  discards when the frame-index pixel holds the index this frame wrote,
  inside a `GL_SAMPLES_PASSED` query ring read when available, published as
  `rayTracing.tracer.staleFrames` / `framesChecked`; the test kernel can be made to
  run ~10 ms; a Debug switch skips `waitUntilScheduled` as a negative control.
- Accept: the ramp reads `EncodeSrgb(ToneMap(x))` ±1/255, the right way up;
  the corner shows the background exactly; a sprite and the Scene view's grid
  are hidden or shown exactly where the test depth says; 0 stale frames in
  ≥ 3600 checked with the 10 ms kernel, and > 0 with the control; the
  composite's cost by difference ≤ 1.5 ms at a stated window size; with
  `enabled` false a pathTraced fixture diffs to 0 against raster; the `none`
  backend still compiles; 0 errors under `MTL_DEBUG_LAYER=1`.
- **Landed as** described, with these differences:
  - The test pattern draws only while a Debug-only lever asks for it
    (`set_path_tracing_debug {"testPattern": true}`), so nobody who asks for
    path tracing is shown it; the same command holds the other checking
    levers (`busyIterations`, `skipScheduledWait`, `testDepthMeters`, the
    plane the test depth stands for). `set_path_tracing_quality` and
    `set_scene_shading` answer whether a scene is traced now, and why not.
  - The frame's stamp is a row above the picture in the depth surface,
    written by a second dispatch after the picture's in the same serial
    encoder. The counts are `rayTracing.tracer.staleFrames` and
    `.framesChecked`.
  - The kernels' parameter structs are written twice, in the MSL string
    (RayTracingServiceMacOS.mm) and in PathTracerMetal.mm; the shared
    constants header waits for M2, when there are constants to share.
  - A traced frame keeps the generated meshes' GPU copies (raster's
    release-what-was-not-drawn would free them all), and `set_window_size`
    converts points to pixels off macOS, refuses sides past 16384, and says
    that macOS does not hold it to the window's minimum.
- **Verified** 2026-10-21, builds 675–678, window 1280×752 points (Game view
  target 2528×1422 px):
  - Raster unchanged, the tone curve now spliced from ToneCurveGlsl: all ten
    projects, both views, 0 pixels at threshold 0 against M0 (pt-lamp against
    its M1a baseline); a `pathTraced` scene with the lever off, or with
    `enabled` false, 0 pixels against raster.
  - The kernels compile in 495 ms at start-up (`rayTracing.state`
    `compiling` → `ready`).
  - The ramp: 209 sample points across the target equal
    `round(255 · EncodeSrgb(0.7x))`, `(0.7y)` and `(0.35)` exactly (largest
    error 0), green rising upwards; the uncovered corner reads the sky,
    (135, 206, 235).
  - Depth: pt-glass's sprite, 4.6 m ahead, is drawn (27,462 pixels of
    #20C040) with the test plane at 5 m and hidden at 4 m. With the Scene
    view's preview on, the grid shows from rows 941 and 662 with the plane at
    40 and 60 m, where the editor camera's geometry puts them (941.9, 663.6);
    at 50 m the sprite, 49.6 m from that camera, shows above the grid's 775.
  - Stale frames: with `waitUntilScheduled`, 0 of 3,900 over 65 s with the
    kernel at 9.4 ms (`busyIterations` 1200), and 0 of 903 again later. The
    control (no wait, GL flushed at once): 5 of 2,943 with the cheap kernel —
    the check can fail; 0 of 920 with the 9.4 ms kernel. Without the early
    flush the race never ran (0 of 1,200): the frame's own drawing gives
    Metal time to be scheduled first.
  - Cost: a traced frame of the cheap kernel (Metal 0.27 ms) costs 1.78–1.90
    ms of GL GPU time from clear to resolve, against raster's 1.62–2.05 ms
    for the same scene, so the composite is well under 1.5 ms.
  - 2,145 traced frames, two resizes and the Scene preview under
    `MTL_DEBUG_LAYER=1`: no validation message, 0 command buffer errors. One
    GL driver line ("unit 1 GLD_TEXTURE_INDEX_2D is unloadable") is printed
    in a raster-only run as well, so it is older than this plan.
  - `-DGHOST_RAY_TRACING_BACKEND=none` and a 13.0 deployment target still
    build the runtime; the `none` one links no MetalFX, MPS or IOSurface.
  - An adversarial review of the diff (four lenses, each finding checked by a
    skeptic): 3 of 10 findings confirmed and fixed (the generated meshes,
    `set_window_size`, the two answers).

### M2 — Geometry, materials, and direct light that matches raster

- Triangle structures for the library, project and generated meshes (heaps,
  residency, CPU copies, generations), the instance structure, the material
  table, textures, tiling and the stochastic tiling in MSL; the depth and
  coverage pass; the hard sun; accumulation while still, the still-hash, a
  fixed seed, `render_frames {"count", "seed"}` (resets and freezes the
  accumulator at exactly `count`, answers when the samples are in, one
  command buffer per sample) and `set_path_tracing_quality {"bounces",
  "samplesWhenStill"}` with the parity BSDF at `bounces: 0`.
- Accept, at 64 samples with a fixed seed against raster: pt-white's sunward
  face reads 247 ±1; lit faces of the table and pt-white differ by a region
  mean ≤ 2/255 (`stats`), highlights included; inside a shadow within ±3 % of
  raster's filtered value; line profiles across one shadow edge and across the
  edge of raster's 12 m shadow region show raster's shadow stopping there and
  the traced one going on; magnified regions of pt-texture's three faces
  match by region mean within 3/255; the zero-scale plane is drawn; 0 errors
  under `MTL_DEBUG_LAYER=1`; two `render_frames` runs diff to 0.

- **Landed as** described, with these differences:
  - Triangle structures are built in the frame's own command buffer, before
    the instance structure that stands on them, so no frame waits on raster
    for them; building large meshes off the frame is M5's. Residency is
    `useResources:` over every structure, buffer and texture each frame
    (heaps wait for M5, if Cities' thousands of meshes make it cost).
  - Readiness needs no raster frames for that reason; the one case drawn
    raster is a scene with nothing opaque to trace.
  - See-through meshes are left out of the traced picture until M3.
  - The tracer, like the test pattern, draws only behind a Debug lever
    (`set_path_tracing_debug {"tracer": true}`) until M4.
  - Textures: the footprint comes from ray differentials (where the rays
    through the next pixel across and up meet the hit triangle's plane),
    sampled with gradients through an 8× anisotropic sampler, as GL samples;
    the hex tiling's hash uses Metal's fast `sin`, which reproduces GL's
    (with `precise::sin` the cells came out turned differently). A texel's
    alpha is the hit's coverage.
  - The shadow ray leaves from the smooth surface the corners' normals
    describe (Hanika 2021), so a faceted sphere's terminator is smooth.
  - Camera rays end at the far plane; an axis scaled to nothing is kept at a
    millionth of the largest, its normals from that matrix.
  - `render_frames` belongs to the tracer that takes it: it is refused at
    once for a scene with nothing opaque, when the picture changes before its
    samples are in, and while the test pattern is on; it is handed to the next
    tracer across a reload; and it is refused when no sample is added for 3 s.
- **Verified** 2026-10-21, builds 680–683, window 1280×752 points, 64 samples
  from seed 1:
  - Pixels equal to raster, threshold 0 (≤ 3 levels): pt-white 99.65 %
    (99.72), the table 98.96 (99.35), pt-room 99.23 (99.37), pt-texture
    96.09 (98.07), pt-lamp 99.95 (99.98), pt-far 99.69 (99.75), Commands test
    99.88 (99.91), the race 99.60 (99.71), rotation-physics 99.66 (99.80);
    mean difference under 0.08 levels a channel in every one. What differs
    lies along silhouettes and shadow edges (raster's are PCF-soft, the
    traced ones hard) and on grazing textured faces.
  - pt-white's sunward face reads 247 in both, its glow 64; the zero-scale
    plane is drawn (177, 58, 58 in both).
  - Shadow interiors: 253 points of pt-white's ground in shadow read a
    traced/raster ratio of exactly 1.0000.
  - The teapot's highlight (roughness 0.3): three points on it read 152.7 /
    99.1 / 130.2 in raster and 153.4 / 99.1 / 130.3 traced; a box over the
    teapot and its shadow, 86.2 against 84.7 mean.
  - pt-texture's faces by region mean, raster against traced: plain 98.66 /
    98.70, tiled 98.67 / 98.84, stochastic 97.84 / 98.01, the grazing tops
    98.33 / 98.55.
  - Past raster's shadow region (pt-far, a fixture added for it): on row 768,
    15 m and more ahead, raster's floor is lit (118) where the traced one is
    in shadow (45); nearer, both read 45.
  - Two `render_frames` of 64 samples from seed 1 diff to 0 pixels (also on
    pt-texture, 32 from seed 7); seed 2 differs at 7,946 edge pixels, at
    most 26 levels.
  - GPU time a sample at 2528×1422 (three rays a pixel): pt-far 5.3 ms,
    pt-texture 7.0, pt-white 8.1, the table 9.2.
  - `MTL_DEBUG_LAYER=1`: no validation message over pt-texture, the table,
    pt-white and a copy of Cities (its generated road in sections and its
    stochastic grass), 0 command buffer errors.
  - Raster unchanged: the ten projects, both views, 0 pixels against M0.
  - The `none` backend and a 13.0 deployment target still build.
  - An adversarial review of the diff (four lenses, each finding checked by a
    skeptic): 19 of 21 findings confirmed and fixed here (the render_frames
    hangs, colour weighted by coverage twice at edges, textures past 16384
    texels and one-texel mips, the terminator, anisotropy, texel alpha, the
    far plane, the zero-scale normals, and smaller ones).

### M3 — Path tracing

- Bounces with Russian roulette, the escaped-ray sky, emitted light, the GGX
  lobe, see-through as above; command-buffer errors turn the tracer off.
- Accept, at 256 samples with a fixed seed: two runs diff to 0; a flat 16×16
  patch has a standard deviation under 1.5/255; pt-white's open upward floor
  reads raster's value within 2/255; pt-room's floor 0.25 m from the red wall
  shows R − G at least 12 more than open floor; the floor where pt-room's box
  meets it on its shaded side is ≥ 15 % darker than shaded floor away from it
  (encoded levels); pt-lamp's wall facing the lamp is at least twice raster's
  fill there; pt-glass's pane matches raster's within 3/255 over the floor and
  the floor under it is not shadowed; an injected oversized dispatch falls
  back to raster with the reason and the editor keeps running.

- **Landed as** described, with these differences:
  - `bounces` is 0 to 3, 2 by default; 0 is M2's parity mode, kept: on the
    nine projects it is pixel for pixel what it was before M3's last fixes,
    and matches raster as M2 did.
  - The path BSDF's GGX lobe is the plan's (F0 0.04, width roughness²,
    weighted `1 − roughness`), lit consistently with its diffuse half, so a
    glossy surface's sun highlight is π times raster's at its peak (raster's
    `SunHighlight` is π dim beside its own diffuse light): the table's teapot
    shows a smaller, brighter highlight traced. Matte surfaces read raster's
    light (open floor within 0.28 levels). Raised with the user at M3's
    report; decided 2026-10-22: the traced highlight stays physical.
  - Glows are lights: each opaque emitter is sampled by a light sample
    weighed against the bounce (power heuristic). A lamp — the library sphere,
    scaled alike on every axis — is sampled by the cone it fills (by area, half
    the samples fell on its far side: pt-lamp's walls read 4.0–4.5 levels of
    noise at 256 samples, 1.0 by the cone); anything else by area over its
    triangles in the world, 65,536 a frame at most (past that, an instance is
    found by bounces alone). A path's last point takes its light sample whole,
    since no bounce follows it, and a glow reached through glass is not dimmed
    by it, as its light sample, which no see-through surface stops, is not.
  - See-through: the camera's see-through surfaces are a front layer blended
    after the tone curve ("See-through"); bounces cross them by the plan's rule.
  - Sampling: where in the pixel and the first two bounces' directions are a
    point of Roberts' R6 sequence, turned per pixel; Russian roulette starts at
    the third bounce (from the second it ended a quarter of the paths off a
    0.75 floor and doubled the noise in shade, 2.4 against 1.1 levels).
  - Still pictures: the first sample is traced whole, every later one a band of
    rows a frame, about 20 ms of GPU work (`rowsInSample`), so the editor
    keeps about 40 frames a second while one gathers (pt-lamp at 2 bounces,
    about 164 ms a sample: frames 24 ms median, none over 33 ms); command buffers hold
    about 50 ms at most, cut by what a pixel has cost lately; a `resolve`
    kernel writes the picture from the sums; depth is found once, with the
    first sample. `render_frames` answers once the GPU has finished its last
    sample, and refuses the request if a frame of it was stopped.
  - A stopped frame: every command buffer is kept until the main thread sees
    it done and reads its status there (not in the completion handler, whose
    count and code could be read half-written); any error turns the tracer off
    for the session (macOS stopped a 10.6 s dispatch as `Internal`, not
    `Timeout`); a tracer that goes with a reload waits for and reads every frame
    still in flight first. A real stop does not come on demand — this GPU drops
    a write or a read through nothing without a fault, and let eight 10.6 s
    dispatches in a row finish — so the Debug lever `failOnce` has the next
    traced frame taken as stopped, at the same step that reads a real one.
  - `busyIterations` drives the tracer too, its frame dispatched whole.
  - Cost: the parity mode costs about 1.4 times M2's (the kernel now runs
    384 threads a group, M2's 512), a thing for M4's controller and a
    function-constant split to take back.
- **Verified** 2026-10-22, builds 684–703, window 1280×752 points (2528×1422
  pixels), 256 samples from seed 1 at 2 bounces unless it says otherwise:
  - Two `render_frames` runs diff to 0 pixels (pt-room, pt-glass, pt-lamp).
  - Noise, as the deviation of seed 1 against seed 2 over 16×16 patches (the
    largest channel's): 0.00–0.50 levels on sunlit floor (pt-white, pt-room,
    pt-glass), 0.45 in pt-room's bleed, 1.02–1.10 in the box's shadow,
    0.37–0.45 on pt-lamp's walls; the largest 1.10 (limit 1.5).
  - pt-white's open floor: within 0.28 levels of raster at seven points.
  - pt-room: R − G is +14.4 to +14.7 a quarter metre from the red wall and
    +0.5 to +1.7 on open floor, 12.7 apart (limit 12); the shaded floor
    where the box meets it reads 68.3, 15.3 % darker than the shade 0.5 m out
    (80.6; limit 15 %) and 12.9 % than 0.3 m out — raster reads 85 in both.
  - pt-lamp: the walls facing the lamp read 2.63–2.84 times raster's fill in
    luminance (limit 2); the warm lamp gives the blue channel only 1.2–1.3.
  - pt-glass: at `bounces: 0` the pane over the floor, and the post seen
    through it, equal raster's exactly at nine points; at 2 bounces six of
    seven pane points are within 1.4 levels, and one reads +3.4 in red where
    the floor behind the glass is lit by the orange post's bounced light,
    which raster lacks; the floor beside the pane reads 207 like raster's, and
    the pane points over the floor behind it match raster's, so the pane
    shadows nothing.
  - A stopped frame: a real one on build 690 (an injected 10.6 s dispatch
    after one that finished) logged one line, set `rayTracing.reason`, made
    `set_path_tracing_quality {"enabled": true}` say why it stays raster, and
    the path-traced scene was then drawn exactly as raster; the editor ran on
    at 6 ms frames. On build 700, with `failOnce`: a `render_frames` in
    progress was refused with the reason and the scene drawn exactly as
    raster; and with a 3.6 s frame in flight, a reload's old tracer read the
    stop as it went (`Unloading game`, then the turn-off line) and the new
    game's tracer traced nothing.
  - Parity at `bounces: 0`, 64 samples, against raster, pixels equal
    (≤ 3 levels): pt-white 99.64 % (99.72), the table 98.98 (99.34), pt-room
    99.22 (99.38), pt-texture 96.18 (98.06), pt-lamp 99.95 (99.98), pt-far
    99.69 (99.75), Commands test 99.88 (99.91), the race 99.60 (99.69),
    rotation-physics 99.65 (99.80) — M2's numbers within 0.1 %.
  - GPU time a whole sample at 2 bounces: pt-far 12.8 ms, pt-texture 19.2,
    pt-glass 24.6, pt-room 25.9, pt-white 28.9, the table 29.5, pt-lamp
    163.7 (a closed room: every path runs its three points); at `bounces: 0`
    6.0–15.9 ms.
  - Metal API and shader validation: no message over pt-lamp, pt-glass,
    pt-texture and pt-white, 0 command buffer errors.
  - Raster unchanged: ten projects in both views, 20 pictures, 0 pixels
    against M2's (build 690; nothing raster draws changed after it).
  - The `none` backend and a 13.0 deployment target still build.
  - An adversarial review of the diff (four lenses, each finding checked by a
    skeptic): 17 of 20 findings confirmed and fixed here (the last point's
    light sample, a glow through glass, the GPU failures lost on a reload or
    read half-written, `render_frames` answered before the GPU had finished,
    command buffers sized at another width, and comments and names).

### M4 — Real time

- 1 sample per pixel with Halton jitter, motion vectors (the camera and each
  instance's previous transform, kept by name in the PathTracer; a new or
  duplicated name has no history), MPSSVGF on the demodulated indirect light
  (3 iterations against 5 measured), the scaler cache and its resize policy,
  the quality controller and the rest of `set_path_tracing_quality`, per stage
  GPU times from counter samples, `capture_frames {"count", "directory"}`
  (writes N consecutive frames' target pixels) and a fixed-step run for it,
  the settings popup's switch with its state shown beside it, the Architect's
  `pathTraced` line; `MTLFXTemporalDenoisedScaler` tried behind
  `@available(macOS 26)`, used only if its output is right here and it is
  faster.
- Accept, after a 2 s settle, with the window size stated: `measure_render`
  over 60 s of Play on pt-mover, the table and pt-lamp shows p95 frame interval
  ≤ the target period (the refresh period, at least 60 Hz's; D7) + 0.5 ms
  and 0 frames over 83 ms, with the resolution
  and bounces the controller settled at written here; with a still camera the
  resolution changes ≤ 2 times in 60 s; in `capture_frames` of pt-mover the
  wall is back within 4/255 four frames after the cube passes, a static patch
  changes ≤ 3/255 frame to frame, and the cube's silhouette against the wall
  sits within 1 px of raster's at full size and, at p95, within one traced
  pixel below it (D7, 2026-10-22); a converged still view dispatches nothing
  (`rayTracing` stage times 0); `rayTracing.tracer.backend.memoryMB` at
  2560×1440 written here.
- **Landed** 2026-10-22 (builds 704–731):
  - A frame is real time when its picture's hash is not the last frame's and
    an upscaler for the size is made; otherwise it adds a sample to the still
    picture as M3 does, or, with no upscaler yet, is drawn raster. A real-time
    frame traces 1 sample a pixel at the traced size, through a frame-wide
    Halton(2, 3) jitter of period 16 (the footprint of a camera ray's texture
    lookups scaled to the traced size), and writes the first point's direct
    light, the rest over its albedo (demodulated), the albedo, depth and
    normal (two, ping-ponged), motion, and the depth the upscaler reads.
    MPSSVGF denoises the demodulated light (blend 0.2, 3 iterations, log
    depth scaled by 40), `recombine` puts direct + albedo × indirect back,
    `MTLFXTemporalScaler` takes it to the target's size, and the resolve
    writes it into a fourth shared surface.
  - Motion: the camera's previous view-projection, and each instance's
    previous transform kept by its entity (`previousFromCurrent`; by name and
    entity until M5, which keys it by the entity's slot in the registry and
    which entity that was); a new entity has none, and its pixels move with
    the camera only. The history goes after an application frame
    that showed no real-time picture, a projection change, or a new traced
    size. In Play the world moves in whole 1/60 s physics steps, so at a
    faster display a frame now and then changes nothing: such a frame,
    right after a real-time one, shows that picture again with nothing
    dispatched, for up to four frames, before a still picture starts; a
    still picture started there would have taken the history with it the
    next frame (the review found it; at 120 Hz it was every other frame).
  - Still pictures fade in over the last real-time one across their first
    64 samples, blended in display space in the composite, so letting go of
    a moving camera never shows one noisy sample; the background (GL's clear
    colour, taken back through the tone curve into linear light and divided
    by the exposure) is inside the real-time picture, so the upscaler blends
    it like the rest.
  - The controller (D7): resolution steps 1/3, 0.4, 0.5, 0.6, 0.75 and 1 of
    the target, 1–3 bounces. A frame is measured whole: the larger of its
    work from the last swap's end to its swap's call (`TimeService::NoteSwap`,
    paired by the swap's index its stage times come back with, which the
    editor's loop and the player's give alike) and the tracer's GPU time, or
    the latter alone where the work is not known. Down at once when the
    median of the last 4 frames is over the budget, or (unless the budget is
    pinned) the median of their last 8 intervals is a fifth over the target
    period (a step, or at the smallest a bounce; a quality the intervals
    stepped down from is not gone back to for 600 swaps, as vsync can round
    a frame that fits the budget up to two refreshes); up when the median of
    the last 30,
    with the next quality's cost predicted from the stage times (what the
    traced size sets grows with its pixels; a bounce adds 0.6 of a trace),
    is under 0.8 of it — a second bounce first, then the resolution, then a
    third. The budget is 85 % of the target period — the refresh period of
    the display the window is on (read at start and every 2 s), never
    shorter than 60 Hz's — or `budgetMs`; `bounces` and `resolutionScale`
    pin either. A still picture's bands take what the rest of the frame
    leaves of the budget (a third of the budget is taken for the rest until
    8 frames have been timed, then the median of the last 8; a band has a
    fifth of the budget at least).
  - Stage GPU times from an `MTLCounterSampleBuffer` (4 slots of 8 samples,
    read once the frame is retired, never waited on; a one-thread marker
    pass before the denoiser and the upscaler, whose encodes take no sample
    buffer), in `rayTracing.tracer.backend.stages`; `memoryMB` counts the
    tracer's own surfaces, sums, structures and textures, `deviceMemoryMB`
    all the process holds on the device.
  - Depth is raster's (the frame step 4 above); the Metal primary pass runs
    only for a frame with something see-through in it.
  - `capture_frames {"count", "directory"}` (`FrameCapture`): the next N
    frames' target pixels as PNGs, read through two pixel-pack buffers a
    frame behind and written by a joinable thread, while
    `TimeService::HoldFixedStep` steps the game exactly 1/60 s a frame; its
    answer names the first frame drawn while the game ran.
    `measure_render` takes windows up to 120 s.
  - The tracer is the user's: the Debug lever `tracer` is gone. The
    settings popup has a Lighting row above the sky (Raster / Path traced,
    `set_lighting`) with why a path-traced scene is drawn raster when it is;
    the Architect's prompt says what `pathTraced` gives and that a glow
    lights the room only then.
  - Differences from the design: the depth (above); one fixed upscaler per
    resolution step, made ahead, rather than one made once a size has held;
    `MTLFXTemporalDenoisedScaler` (macOS 26) was tried and is not used — at
    1/3 of 2528×1422 it took 8.6 ms (a synthetic test, M4's research), where
    MPSSVGF and the upscaler take 3.2 ms in the engine at the same size.
  - Upscalers are made for one output size, so one made for another target
    is let go when the next is asked for: a window resized through sizes kept
    every size's, 1.3 GB on the device became 2.5 GB.
- **Verified** 2026-10-22, builds 708–731, window 1280×752 points (2528×1422
  target pixels) unless it says otherwise, with the SCREEN LOCKED
  (`CGSSessionScreenIsLocked`), which makes every frame interval below the
  lock's as much as the tracer's (see the last point), but for the points
  marked unlocked, from build 752, which are the ones the interval line is
  judged by:
  - `measure_render` over 60 s of Play after a 2 s settle, at the default
    budget (7.08 ms, 85 % of this display's 8.33 ms): pt-mover settled at
    1/3 (843×474) and 1 bounce after three changes, all in its first
    seconds (0.5 → 0.4 → 1/3, then a bounce); its Metal frame 5.6 ms (trace
    1.8, SVGF 0.9, upscaler 2.2, resolve 0.5, recombine 0.07, structures
    0.08); frame interval median 11.6 ms, p95 17.3, largest 34.1, none over
    83 ms, one over 33. The table and pt-lamp do not move in Play, so they
    gather still pictures: the table reached 256 samples and stopped (median
    6.5, p95 16.5, largest 34.5, none over 83); pt-lamp, 164 ms a sample, had
    170 in 62 s (median 13.9, p95 27.0, largest 30.5, none over 83 or 33).
  - The same at `budgetMs` 14.17 (85 % of 60 Hz): pt-mover settled at 0.4
    and 2 bounces after one change, its Metal frame 8.7 ms (median 15.5,
    p95 26.0, largest 33.9, none over 83); the table median 6.2, p95 19.6;
    pt-lamp, whose bands fill the 14.17 ms, median 20.2, p95 34.4, largest
    48.4, none over 83, 231 over 33.
  - pt-mover again after the reviews' fixes (build 722), where a frame with
    no physics step is held rather than traced: at the default budget 1/3
    and 1 bounce, Metal 5.6 ms, median 12.3, p95 25.2, largest 31.9, none
    over 83 or 33 (3,570 real-time frames of 4,728); at 14.17 it stayed at
    0.5 and 2 bounces, Metal 12.2 ms, median 19.3 — under the Metal budget
    and over the 16.7 ms frame, which is the budget's question below.
  - With D7 as decided again (build 727: 14.17 ms for the whole frame, the
    target period 16.67 ms on this 120 Hz display), 60 s of Play after 2 s:
    pt-mover settled at 1/3 and 1 bounce, its whole frame 10.8 ms (Metal
    5.6, the rest 5.1), interval median 11.3, p95 16.9, largest 33.5, none
    over 83, one over 33 — within the 17.17 ms line even locked; the table
    (still, converged) median 6.3, p95 17.1, largest 33.7, none over 83 —
    within it; pt-lamp (still, its bands sized to what the rest of the frame
    leaves of the budget, 8.4 ms of Metal) median 15.3, p95 26.0, largest
    33.4, none over 83, two over 33 — NOT within it, with the screen locked;
    whether the lock's 26–31 ms frames or the bands' uneven cost (a band is
    sized by the picture's average pixel) make that p95 waits for an
    unlocked run.
  - With the screen UNLOCKED (2026-10-22, this 120 Hz display; target
    16.67 ms, line 17.17), 60 s of Play after 2 s, build 752: pt-mover
    median 11.9 ms, p95 16.7, largest 24.9, none over 83 or 33 (1/3 and 2
    bounces after two changes); the table median 7.7, p95 15.1, largest
    25.8; pt-lamp median 11.9, p95 15.9, largest 27.9 — all three MET. On
    build 750 pt-lamp's still bands had a p95 of 18.0 (median 15.5): what
    the measured rest and the band's own GPU work leave out, GL's work after
    the picture and the trace's spread, made the slowest frames; build 752
    steers the bands' share of the budget by the intervals of the frames
    they were traced in (smaller by 3 % while the slowest in twenty of the
    last 32 is past the target period, larger by 1 % while it is 1.5 ms
    inside it, unless the budget is pinned; `bandScale` in `/state`), at
    the cost of 180–188 samples a minute where it gathered 217–239. The
    rest of an unlocked frame is 4.1–4.7 ms where the lock made it 6.
  - The exported player, unlocked, alone (the editor on Home — open beside
    it the editor's own tracing shared the GPU and doubled the player's
    Metal frame): pt-mover at 2560×1440 median 11.6 ms, p95 14.0, largest
    17.7, none over 83, 1/3 and 1 bounce (whole frame 11.5 ms, Metal
    6.2–8.4); `codesign --verify --deep --strict` passes. Locked, the same
    player paced itself at 60 Hz.
  - The budget change's own review (two lenses, a skeptic each): 5
    confirmed and fixed, 5 refuted. A player draws before it updates
    TimeService, so a frame's note was the frame before's: notes are now
    kept by the swap's index, and an exported pt-mover (build 731) reads its
    rest as 6.1 ms, where it would have read about none; and a quality the
    intervals stepped down from is not gone back to for 600 swaps. Refuted
    among them: making the target a whole number of refreshes (the decision
    itself). The exported player paced itself at 60 Hz with the screen
    locked (intervals 16.8 ms) and its frame work read 15.9 ms — the wait for
    the display may land before its swap there, which would keep the
    controller at its floor (1/3, 1 bounce). Unlocked, the same player's
    whole frame read 11.5 ms and the controller still chose 1/3 and 1 bounce
    at 2560×1440 (above), so the floor was the scene's cost, not the wait.
  - Before that decision: a p95 interval within the refresh period + 0.5 ms
    (8.83 ms at 120 Hz) was not met. Two reasons. The rest of the frame: a
    frame that traces
    nothing (the table, converged) takes 6.2–6.5 ms in this Debug editor,
    and a traced frame takes that plus the Metal frame, because GL's first
    flush after the composite waits for the Metal frame that writes the
    surfaces it reads (Instruments' Metal System Trace: the CPU blocked in
    `glEndQuery`, or in the swap with the query off, for about the Metal
    frame's time; in an ordinary frame the GPU itself is busy end to end).
    The controller budgets the Metal frame alone, so its 85 % leaves the
    other 15 % for 6 ms of work, which at 120 Hz is not there at the
    smallest quality and at 60 Hz is just there. And the lock: runs of
    exactly 16.7 ms intervals, and every ~67 ms a 26–31 ms frame in which the
    main thread is off the CPU in `-[NSIOAccelSurface frontBuffer]` with the
    GPU idle (the window server), so the p95s are the lock's.
  - A still camera: two resolution changes and a bounce in 62 s at the
    default budget, all while it settled; one at 14.17.
  - `capture_frames` of pt-mover, 70 frames, Play pressed during each
    capture and the two lined up by `firstRunningFrame` (6 in both), against
    a raster capture: the wall patch the cube passes is within 0.25 levels
    of its settled value the first frame after it has passed (limit 4, four
    frames after), at every size; a static wall patch changes at most 0.12
    levels frame to frame, one pixel at most 1 (limit 3). The cube's
    silhouette against the wall, along a row where the wall is behind it
    (an edge 35 levels above the wall, so the dimmest face counts): at 1/3
    and 1 bounce median 0.61 px, p95 1.56, largest 2.23; at 0.5 and 2
    bounces 0.29, 0.96, 2.83; at full size 0.16, 0.56, 0.69. Within 1 px at
    full size; below it the upscaler spreads a new edge over about one
    traced pixel (the worst frames have a face seen nearly edge on, near the
    picture's centre), and the line as decided again — within one traced
    pixel at p95 — holds at 1/3 (1.56 against 3) and 0.5 (0.96 against 2);
    0.5's single worst frame, 2.83, is past its 2.
  - A converged still view dispatches nothing: pt-white at 256 samples,
    `commandBuffersCompleted` held at 1067 over 6 s of frames.
  - `memoryMB` at 2560×1440 (window 1296×761 points): 304.5 at 1/3, 331.9 at
    0.5, 478.8 at full size; the process's whole device memory 1005 MB at
    1/3, and 1324 → 1005 → 861 → 990 MB through three sizes and back.
  - Depth: the ray pass's 2.2–3.8 ms is gone (`primaryMs` 0 in a frame with
    nothing see-through).
  - M3 kept: raster 0 pixels in 16 pictures against M3's own; traced at
    `bounces: 0` (64 samples, nine projects) at most 9 pixels by at most 2
    levels, at 2 bounces (256 samples, seven projects) at most 18 by at most
    3 (pt-room), the rest at most 1 by 1 — the first point's direct light is
    summed apart now, for the denoiser, which moves a sum's rounding; two
    `render_frames` runs 0 pixels (pt-room, pt-glass, pt-lamp).
  - Metal API and shader validation: no message over pt-mover (231
    real-time frames), pt-glass, pt-lamp, pt-texture and pt-white in Play,
    and pt-glass in the Scene view's preview while its camera turned (47
    real-time frames through glass); 0 command buffer errors.
  - The `none` backend and a 13.0 deployment target build, with no
    availability warning.
  - The Lighting row: "Path traced" with "Traced on this machine, in the
    Game view.", and "Raster" with "The raster renderer, as every scene has
    been drawn.".
  - Two adversarial reviews (four lenses, then two on the fixes, each
    lens's findings checked by a skeptic): 23 findings confirmed and fixed,
    8 refuted. What the fixes were checked by:
    - The history: in 8 s of Play 297 frames held and no history started
      again but the controller's three upscaler changes (before, every held
      frame's neighbour reset it); a pause of 0.6 s in a Scene-view orbit
      (12 still samples) kept it.
    - Upscalers for a size no longer wanted are not made: nine resizes in a
      row, real time again within about 1.25 s at the last size, 966 MB on
      the device; while one is made, frames like the last are raster rather
      than a whole still sample.
    - A still picture's limit lowered in the middle of its fade: shown whole,
      equal to a fresh picture of its samples (8) to 0 pixels; one raised
      again carries on from it.
    - `capture_frames`: RGB files; a directory that cannot be made is
      refused with why (it threw before, and could take the editor down); a
      capture stopped after 6 frames says 6, and 6 are on disk; one whose
      frames are all read is answered as done; a frame unseen ends it; it is
      no longer `readsOnly`, and takes any absolute path.
    - Also: generated meshes' GL copies released on traced frames, the
      budget read from the display the window is on, real-time frames kept
      out of a still pixel's cost (an untimed band is the thinnest), the
      bounces back to 1–3 once a 0 is let go, a picture traced at another
      exposure neither held nor faded from, `historyResets` counted where
      the GPU does it, the upscaler's output readable by the resolve.
    - The still pictures after them: 0 pixels against this milestone's own
      (pt-room, pt-glass, pt-white at 2 bounces; pt-texture, pt-lamp at 0);
      validation clean over pt-mover and pt-glass; the three builds pass.

### M5 — Cities, on a copy

- Mesh builds batched off the frame (thousands of small building meshes, the
  road network rebuilt on every edit), the instance count, `OverlayRenderer`
  against the traced depth.
- Accept, on a copy of the city: `measure_render` while drawing a road has
  max frame interval ≤ 50 ms; overlay marks hidden by buildings at the same
  pixels raster hides them, at resolution 1/3 as well as 1; the fps the
  controller holds in the editor and at 2560×1440, written here.
- **Landed** 2026-10-22 (builds 732–747), engine-side only (the Cities
  repository is untouched; its copy in the worktree was the test bed):
  - The city: the user's Cities save holds the highway and nothing else, so
    M5's city was written into the copy's `scene.json` while it was closed
    (`.claude/plans/path-tracing-city.py`: Cities' own object shapes and
    BuildingPlacer's arithmetic): 14 buildable roads in a grid north of the
    highway, 2,002 buildings of the catalogue's seven types (4,131 boxes),
    2,020 traced instances on 2,018 meshes, each building its own.
  - `SceneService::SetGeneratedMesh` keeps a mesh handed over again
    unchanged, and its version: Cities makes every road's mesh again on any
    edit of the network and every building's on every Stop, each a new
    version, each a new GL upload and a new structure. A whole road drawing
    now builds 5 structures where it built 15 a click, and a Stop none where
    it built 2,018.
  - Mesh structures are built within a budget of each frame (4 ms of
    estimated GPU time: 0.07 ms a structure, measured on the city, and
    0.22 us a triangle, the plan's measure; one at least): first the meshes
    an instance has nothing to stand in for, then the longest waiting; a
    mesh past it waits. An instance whose new mesh waits is traced with the
    structure its slot (the entity's index) was last traced with, and is no
    light sample meanwhile; one with none leaves the frame to raster while
    the builds go on (Readiness). The picture's hash takes in how many
    frames were not the scene's picture for want of a structure (traced with
    a stand-in, or left to raster), so a picture moves on once its
    structures are its own, and nothing else a build does moves it; a
    render_frames request whose scene did not change starts its samples
    again rather than being refused, and is answered only from a frame with
    no stand-in. The first picture a tracer draws is a moving one too: its
    first sample traced whole was one 100 ms frame for the city.
    `rayTracing.tracer.backend` gives `pendingStructures`,
    `waitingForStructures`, `standIns` and `standInsEver`; the Debug lever
    `set_path_tracing_debug {"buildBudgetMs"}` sets the budget.
  - The gathering keeps what it made of each entity by its slot — the
    matrices, the mesh key, the decoded colour — while its Transform,
    mesh version and colour are the same (they are most of a city frame's
    gathering at -O0); motion history is kept by slot and entity, with no
    inverse for one that has not moved; the frame hash takes eight bytes at
    a time, each folded down after its multiply, so two changes in a word's
    high bits cannot cancel.
  - A still band is as many rows as their own trace cost in the picture's
    last sample fits (each row timed from the stage times; a row not timed
    yet is taken at the median of recent bands at that width), with its
    frame's other GPU work (the instance structure, the resolve) taken out
    of the budget: sized by the command buffer's whole time a pixel, a
    city's band counted that work as its rows' and shrank to the thinnest,
    16 rows, 89 frames a sample; and a row of sky costs a fraction of a row
    of city.
  - The overlay: hidden where raster hides it by construction since M4 —
    a traced frame's depth is raster's own, drawn at the target's size —
    so nothing changed for it.
  - Not needed at this size, and not done: heaps for residency, refitting
    the instance structure, tables kept between frames, compaction.
- **Verified** 2026-10-22, builds 732–747, the copy with the city above,
  window 1280×752 points (2528×1422) unless it says otherwise, screen locked:
  - Drawing a road in Play (the Build Road button, six nodes, a right click,
    the button again, all through `/input`, inside a 9 s `measure_render`):
    path traced, frame interval max 44.0 ms (limit 50), median 29.6, p95
    43.1, none over 83 — 45.0, 29.7 and 43.6 on build 741, and on build 747
    44.5, 45.2 and 45.3 in three runs (medians 26.5–27.0), with one run
    before them at 54.1 in which every GPU stage took about three times its
    time (trace 16.8 ms against 5.3, SVGF 5.1 against 1.1): the GPU's
    clock, which a frame bound by its CPU leaves low; raster the same
    drawing max 44.5, median 30.6.
    Before M5's changes the traced one was max 58.2, median 40.6. (The
    harness's frame barrier must not be `/objects`: it describes every
    object by a linear search each, about 230 ms a call in this city — the
    first measurements' 230 ms frames were that. A `get_state` command is
    the barrier now.)
  - Loading the city path traced: 2,018 structures over about 38 frames of
    raster at about 52 a frame, then traced; before, one 166 ms frame built
    them all. A `render_frames` asked for at the start of the load waited
    through it and was answered (build 740; on build 736 it was refused the
    frame after the load, as the review found).
  - The city still: 18 samples in about 17 s (bands of 35–45 rows, 0.06–0.09
    ms a row, 1.5 ms of other GPU work a frame), frames 19.9 ms median;
    before the band's own cost sized it, 6 samples in 28 s. (Switching `set_lighting` costs one ~160 ms frame raster or
    traced alike: the editor saving the 1.8 MB scene after the edit.)
  - Stand-ins, with a budget of one structure a frame: moving Road 5 changed
    5 meshes, and the frames after it were traced with 3, 2, 1, then 0
    stand-ins, never raster; its undo the same.
  - Overlay marks (made white, opaque and 4× for the test, as the copy's
    config allows), their visible pixels as a frame with them against the
    same frame without, 10 frames into Play, `capture_frames` lined up by
    `firstRunningFrame`: raster 87,783 pixels; traced at 1/3 87,869 with
    87,780 the same (3 only raster's, 89 only traced: 0.10 %), at full size
    87,841 with 87,780 the same (0.07 %); 78 of the 92 and 53 of the 64 that
    differ lie on a mark's own antialiased edge, where the picture under it
    differs.
  - The fps the controller holds, in Play: in the editor at 2528×1422, 1/3
    and 1 bounce, its whole frame 27.2 ms (Metal 9.5: trace 5.2, SVGF 1.1,
    upscaler 2.2; the rest of the frame 17.6), frame median 28.4 ms, about
    35 fps; at 2560×1440 (window 1296×761) 1/3 and 1 bounce, whole frame
    27.4 ms (Metal 9.7), about 36 fps; `memoryMB` 342 and 348. The rest of
    this Debug editor's frame is past the 14.2 ms budget on its own, so the
    controller sits at its floor and a still picture's bands at their least
    (a fifth of the budget). The exported Cities player at 2560×1440,
    unlocked, the editor on Home: median 35.4 ms (about 28 fps), p95 39.8,
    largest 43.6, none over 83; 1/3 and 1 bounce, its whole frame 34.7 ms,
    of which the rest 21.4 (the player runs the Debug runtime the editor
    exported, at -O0) and Metal 13.7; `memoryMB` 348. The plan's estimate
    was about 16 fps at 2 bounces.
  - Drawing the road with the screen unlocked (build 752): largest frame
    41.0 and 40.7 ms in two runs (limit 50), median 33 ms — 27 ms frames
    held to four of this display's refreshes.
  - M4 kept: 28 pictures (raster and traced, 256 samples at 2 bounces and
    64 at 0) 0 pixels against M4's; pt-mover's capture at 1/3 silhouette
    median 0.52 px, p95 1.70, largest 2.62 (M4's same run: 0.54, 1.70,
    2.62), the wall and the static patch unchanged.
  - Metal API and shader validation over the city: the budgeted load and a
    road drawing with stand-ins, no message, 0 command buffer errors.
  - After the review's fixes (build 741): stand-ins as above (4, 3, 2 a
    frame, never raster), its undo the same; still pictures 0 pixels against
    the first M5 run's (pt-room, pt-lamp, pt-glass at 2 bounces, pt-white and
    pt-texture at 0); pt-lamp's still bands in Play median 15.8 ms, p95 26.2,
    213 samples in 62 s (locked); the `none` backend and a 13.0 target build.
  - An adversarial review (three lenses, a skeptic each): 6 confirmed and
    fixed (the stand-in hash above and the refused request it caused, the
    load ending traced, raster, traced; a word hash's high bits cancelling;
    builds starved by order; stand-ins counted on raster frames; the city
    script's names), 1 refuted. Its fixes' review (two lenses): 6 confirmed
    and fixed (a restarted request answered from stale command buffers and
    with stand-ins; a whole still sample after a frame left to raster; a
    band sized by other rows' cost — under a sky, several times its budget;
    row costs kept across pictures; meshes with no stand-in built after
    stood-in ones; two names), 1 refuted.
  - After them (build 747): loading the city path traced, the first traced
    frame real time, then 4 held, then the still picture; the longest frame
    67 ms, none over 83 (100.9 on build 746). A `render_frames` sent during
    stand-ins answered once a frame had none. The still city: median 20.3
    ms, p95 33.4, largest 41.0. Stills 0 pixels against the first M5 run's
    (pt-room, pt-lamp, pt-glass at 2 bounces and their raster; pt-white,
    pt-texture at 0).

### M6 — The Scene view toggle, the player, the docs

- The toggle for `set_scene_shading` (D6).
- An exported game: GhostPlayer carries the runtime, so the kernels come with
  it; `codesign --verify --deep --strict` passes; the player's `/state` shows
  `rayTracing.available`; a player and an editor capture of pt-white (sky set)
  at the same target size and seed (still, 256 samples) diff to ≤ 1/255
  inside the target; an `export.sh` build (deployment 13.0) has 0
  availability warnings in the tracer and `minos 13.0` on the runtime and the
  player.
- `rendering.md`'s "Out of scope", and whatever the milestones before left.
- **Landed** 2026-10-22 (builds 756–761):
  - The Scene view's shading as two icon buttons, 32 points wide and 4 apart,
    10 right of the Scene/Game toggle (`EditorUIProjectScene::DrawSceneShadingToggle`;
    `Constants::IconShadingRaster`, a ball with a band, `icon-new-32`, and
    `IconShadingTraced`, a glossy one, `icon-new-15`), raster first. The one
    in use carries the lit background as the live view does; both are drawn
    for every project in both views. Where the choice changes nothing
    (`SceneShadingUnavailability`: the Game view, a game with no lighting to
    choose — one not built yet —, a scene that asks for raster, or
    `WhyNotTraced`), they are dimmed (the icons at 45 % of `TextGray`), take
    no hover and no click, and the bar drags the window from them. The
    buttons and `set_scene_shading` call one method, `SetSceneShading`
    (logged `[Action] Scene view shading: …` when it changes), and the
    command answers whether the choice is in effect now and why not
    (`inEffect`, `why`; `mode` kept), as `get_state`'s `editor.sceneShading`
    does. The Adjust popup's Lighting line names the Scene view while it
    traces too. No key: the palette has both choices.
  - **Removed** 2026-11-14 (the user's word): the two buttons, `set_scene_shading`,
    `get_state`'s `editor.sceneShading` and `RayTracingService`'s scene preview
    are gone. The Scene view draws as the scene's `lighting` says, as the Game
    view does: path traced wherever the Mac can trace a scene that asks for it.
  - The editor's smallest window is 840 points wide, not 800: at 800 the
    path-traced button ran 9 points under Play on macOS (it ends 389 points
    in; Play starts at (width − 40) / 2).
  - Docs: CLAUDE.md, README.md, BUILD.md (the export's four `minos`, the
    nested player's signature, checking a traced picture), SCENES.md (the
    buttons and their clicks, the Adjust popup as it is), ARCHITECTURE.md,
    the editor-commands skill (a runtime service's own commands),
    rendering.md's "Out of scope", ui-objects.md D4, camera-object.md M1, and
    this plan's own stale lines (the M4 lock note, `memoryMB`'s path, the
    heaps, the glow sampling in "Out of scope").
- **Verified** 2026-10-22, builds 756–761:
  - The buttons, by commands and by clicks through `/input` on pt-white: in
    the Scene view of the path-traced scene a click on the traced button
    sets the preview and `rayTracing.tracer.framesTraced` climbs (~94 a
    second), one on raster stops it (4,513 and 4,513 a second apart); in the
    Game view a click on a dimmed button changes nothing and logs nothing;
    for the raster scene both are dimmed and `why` names the Lighting
    switch. Pictures in `ghost-engine-workspace/debug-data/screenshots/path-tracing/m6/`.
  - The exported pt-white (path traced, sky `#87CEEB`), from the Debug
    editor: `codesign --verify --deep --strict` passes; the runtime it
    carries holds the 8 kernels as source (`strings`), compiled in the
    player in 65 ms; its `/state` has `agentServer`, `game`, `rayTracing` and
    `window`, with `rayTracing.available` true, `state` ready, `backend`
    metal. It opened on a 1× display, so both were sized to a 1600×900-pixel
    target (the player's window 1600×900 points, the editor's 808×600 on the
    2× display): `render_frames {"count": 256, "seed": 1}` then
    `capture_frames` in each, and the two pictures are the same to the last
    bit (largest difference 0; at seed 2 the editor's differs from its own
    in 68,200 pixels, largest 9).
  - `export.sh` (Release, deployment 13.0, build 756): one warning in the
    whole build, the vendored stb's `sprintf` deprecation, none in the
    tracer (whose files fail on an unguarded API); `minos 13.0` (SDK 26.0) on
    the editor, its runtime, the nested `GhostPlayer` and its runtime; the
    editor verifies; 24 MB. Its nested `GhostPlayer.app` is linker-signed and
    does not verify alone — as in the Debug bundle, and an export signs its
    copy. A Release player has no agent server, so the `/state` line above is
    the Debug export's.
  - The `none` backend builds (scratch configuration).

## Out of scope

- Windows (D2): the `None` halves only. A Vulkan or D3D12 tracer is its own plan.
- A soft sun, a sun cone, area lights other than emissive surfaces (D4, D5).
- Glass: refraction, caustics, absorption; opacity stays "see-through".
- ReSTIR, light trees, many-light sampling beyond M3's: each shading point
  samples one glow, chosen by its share of their power and weighted against
  the bounce by multiple importance sampling (cones for spheres).
- An undo step for environment edits (`set_lighting`, `set_sky_color`).
- Path tracing a native game's own renderer: a game that does not draw
  through `SceneRenderer` can own a `PathTracer` later, once it has settled.
- The OpenGL deprecation itself: the editor stays GL; this plan puts a Metal
  picture into the GL frame.

## Log

### Status until 2026-11-15

> **Status: DONE — M0–M6 landed and verified (2026-10-21 and 22, builds
> 672–761; each milestone's Verified line names its own);
> D7's budget decided again (whole frame, at least 60 Hz) and D6's toggle given
> its form the same day** —
> written 2026-10-21; D1–D8 decided by the user the same day (D1 and D2 against the recommendation, D5 with its
> extra field; see each decision's "Decided" line). Reviewed the same day
> against the code, the Metal APIs and its own acceptance lines (74 findings,
> folded in below). Work is on branch `path-tracing` (worktree
> `../project-engine-path-tracing`, agent port 9091); nothing is merged into
> `master` or pushed. M0 (the instruments), M1a (the scene contract, in
> raster), M1b (a Metal picture composited into the GL frame), M2 (the
> tracer: geometry, materials and direct light that match raster), M3
> (paths: bounces, the sky, lamps, glossy reflections, glass), M4 (real
> time: a moving picture traced smaller, denoised and upscaled at the
> quality a controller keeps inside the frame's budget) and M5 (Cities: a
> city of 2,002 buildings, its meshes built within a budget) and M6 (the
> Scene view's shading buttons, the exported player, the docs) are built and
> verified, their numbers under each; a `pathTraced` scene is path traced on
> any Mac that can, in the editor and in a game exported from it. What is
> left is under "Out of scope".
> File:line references are snapshots of 2026-10-21: grep the symbol. ABI
> numbers likewise: read `GHOST_MODULE_ABI_VERSION`, do not trust a number here.
