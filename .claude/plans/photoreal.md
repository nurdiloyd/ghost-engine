# A photoreal picture: physical light, real materials, a hybrid frame for M4

**Status:** done (2026-10-25), merged into master; the measurements owed then are in the Log.

Its measuring files (`photoreal-measure.py`, `photoreal-baseline.py`,
`photoreal-m4.sh`, `photoreal-city.patch`) and `path-tracing-city.py` were
taken out on 2026-12-22, the work being done; they are in git at
`cf44d9b`. `photoreal-sky.py` and `photoreal-sky-check.cpp` stay.

## Problem

`path-tracing.md` made a scene that asks for it path traced, in the editor and
in an exported game, at 1 sample a pixel, denoised and upscaled in real time.
It works, and it does not look like a photograph. What we have measured or can
read in the code says why, and most of it is not the tracer's sample count:

- **The light is not physical.** The sun is a normalised `SunStrength`
  (`LightingConstants.h`, 0.879) and the sky one uniform `ambient` colour that
  every escaped ray brings back (D5 there). A real sky is a gradient — deep
  blue overhead, pale at the horizon, bright around the sun — and that is what
  makes shade blue and sunlit faces warm. Exposure is a fixed multiplier, not
  a camera.
- **The sun is a point (D4 there).** Every shadow has a razor edge, at any
  distance from what casts it.
- **The materials are a colour, a roughness and a glow** (`MeshRendererSpec`
  in `SceneSpec.h`): no metalness, no normal maps, no per-pixel roughness, no
  refraction ("see-through" is a blend). Meshes are OBJ (`MeshLibrary.cpp`);
  there is no glTF, so no asset made for a PBR renderer can come in whole.
- **No camera.** No bloom (raster has no HDR buffer; the traced frame has
  one), no auto exposure, a tone curve made for raster (`ToneCurveGlsl`), no
  grading, no lens.
- **Detail is traced at a third of the size.** In real time the controller
  traces at 1/3–1 of the target per axis and MetalFX upscales the *whole*
  picture (M4 there), so a texture and an edge are as sharp as the traced
  size, not the screen.
- **The frame's time goes elsewhere.** The exported Cities player at
  2560×1440 spent 34.7 ms a frame, 21.4 of them outside the tracer: it carries
  the Debug runtime, at `-O0`. The M2 Pro we measured on has no ray-tracing
  hardware; an M4 has it, and nothing here has been measured on one.

## Goal

A scene that asks to be photoreal looks like a photograph of it, on an M4, in
real time:

- sunlight and skylight in physical units under a physical sky, with a sun
  disk's soft shadows, aerial perspective and an exposure a camera would
  choose;
- glTF 2.0 materials — base colour, metallic, roughness, normal and emissive
  maps — and glass that refracts;
- texture and edge detail at the output resolution, lighting from rays at
  whatever resolution the budget allows, denoised against the full-resolution
  surfaces;
- a camera's response: AgX tone mapping, physically based bloom, auto
  exposure;
- at the frame rate D7 sets, measured on an M4, with a Release runtime in
  every exported game;
- judged against a converged reference of the same scene, by numbers.

What stays: the editor is GL and draws its chrome, grid, gizmo, sprites and
text over the picture against its depth (`path-tracing.md` D1's settled
points); raster stays for Windows and for a scene that does not opt in, and a
scene that never names the new fields draws exactly as it does today.

## What we know and what M0 must measure

Known (2026-10-22):

- The M4's GPU has hardware-accelerated ray tracing, mesh shading and Dynamic
  Caching, on the architecture the M3 introduced ([Apple](https://www.apple.com/my/newsroom/2024/05/apple-introduces-m4-chip/)).
  Our kernels use `intersector<triangle_data, instancing>`, which the hardware
  serves with no code change.
- MetalFX on macOS 26 adds a temporal *denoised* scaler and frame
  interpolation (`MTLFXFrameInterpolatorDescriptor`, macOS 26.0+,
  [Apple](https://developer.apple.com/documentation/metalfx/mtlfxframeinterpolatordescriptor.md)).
  The denoised scaler cost 8.6 ms at 1/3 on the M2 Pro, against 3.2 for
  MPSSVGF + the temporal scaler (path-tracing.md M4), and is not used.
  Developers report the Metal 4 interpolator writing nothing on some 26.x
  releases ([forum](https://developer.apple.com/forums/thread/840795)), so it
  is a measured option, not a given.
- The Debug runtime is `-O0` and exported games carry it; modules are `-O1`.
- This development Mac is an M2 Pro. Every M4 number needs an M4 (D8).

M0 measures on an M4, before any design below is fixed: rays a second for
primary, shadow and bounce rays in the city and in an interior; each stage of
today's frame; the denoised scaler and MPSSVGF + scaler at 1/2 and 1/3 of
2560×1440. (A Release runtime's rest of the frame is M1's, which builds one.)

## Decisions

- **D1 (path-tracing.md D1, reopened). The frame is hybrid: surfaces at the
  output resolution, light from rays at a budgeted one.**
  a) *Recommended.* Primary visibility and materials at the full target size
     — a G-buffer: depth, normals, base colour, metallic/roughness, motion,
     emissive — found by rays on the M4 if M0 shows them cheap there, by a
     Metal raster pass otherwise. Light (direct and indirect, diffuse and
     specular apart) is traced at the size the controller picks, denoised and
     upsampled *guided by* the full-size G-buffer, and multiplied by the
     full-size materials. Texture and edge detail is the screen's.
  b) Keep D1 as it is: everything at the traced size, the denoised scaler
     upscaling the lit picture. Least new code; detail stays soft.
  c) Raster for everything, rays for effects only (shadows, reflections, AO).
     Cheapest; furthest from a photograph (no real GI).
  Decided 2026-10-22: as recommended (option a); whether the G-buffer comes
  from rays or from a Metal raster pass is M0's measurement to settle.
  Settled 2026-10-23 without the M4 run, by the user: from GL raster, the
  editor's own pass, handed over as textures (cheap on every Mac; the
  materials kept equal in two places, as they already are at 0 bounces).
- **D2. How a scene asks for it.** a) *Recommended:* `"lighting":
  "pathTraced"` keeps meaning "lit by rays", and the photoreal parts are
  fields of their own a scene opts into — `environment.sky: {"model":
  "physical", ...}`, `environment.camera: {"exposure": "auto" | EV100,
  "toneMapping": "agx"}`, the material fields — so every scene made so far,
  raster or traced, draws as it does today until it names them. b) A third
  lighting mode, `"photoreal"`, that turns them all on at once. Decided 2026-10-22: as recommended (option a).
- **D3. Light in physical units.** a) *Recommended:* under a physical sky the
  sun is an illuminance in lux (≈100,000 at noon) with an angular diameter
  (0.53°), the sky a radiance from the atmosphere model, emitters in nits,
  and the camera an EV100 or auto exposure — so a scene's numbers are a real
  place's. The normalised units stay for every scene that does not opt in.
  b) Keep the normalised units and scale the sky to them. Decided 2026-10-22: as recommended (option a).
- **D4. The sky model.** a) *Recommended:* Hillaire's LUT atmosphere
  (transmittance, multiple scattering, sky-view and aerial-perspective
  lookups; the model Unreal uses), which also gives distance haze — what
  makes a city read at scale — and the sun's colour by the hour.
  b) Hosek–Wilkie, analytic: a sky, no aerial perspective. Decided 2026-10-22: as recommended (option a).
- **D5. Materials and meshes.** a) *Recommended:* glTF 2.0's metallic-
  roughness model (base colour, metallic, roughness, normal, occlusion and
  emissive textures, `KHR_materials_transmission` and `_ior` for glass)
  with a glTF importer beside OBJ (`cgltf`, single-header, MIT, vendored
  under `src/Runtime/Plugins/`), multiple-scattering GGX in the tracer, and
  the same fields drawn by raster as well as it can. A scene contract change:
  `SceneSpec.h`, SceneParser, `kArchitectSystemPrompt`, the template,
  `GHOST_MODULE_ABI_VERSION` (and the behaviour ABI only if `GhostBehaviour.h`
  sees a material). b) Fields only, no importer: textures named one by one. Decided 2026-10-22: as recommended (option a).
- **D6. Light transport.** a) *Recommended:* ReSTIR DI for the sun disk, the
  sky and the glows (one candidate set a pixel, reused across neighbours and
  frames), then one or two bounces of path tracing that end in a world-space
  radiance cache (a hash grid of cells, filled by the paths themselves), and
  specular reflections traced apart; the denoiser gets diffuse and specular
  separately. b) Today's estimator (a light sample by power + MIS, 1–3
  bounces) with more samples on the M4. Decided 2026-10-22: as recommended (option a).
- **D7. The target.** a) *Recommended:* the base M4 (10-core GPU), output
  2560×1440, a median frame ≤ 16.7 ms (60 fps) and p95 ≤ 20 ms in the
  test-city and interior scenes (M0), in an exported Release game; the M4
  Pro and Max then have headroom for a higher traced size. b) The M4 Pro or
  Max as the floor (more GPU, a different budget). c) 30 fps (33 ms).
  And: is MetalFX frame interpolation allowed to count towards it (it adds a
  frame of latency)? Recommended: no — it is an option a game turns on.
  Decided 2026-10-22: as recommended (option a, and interpolation does not
  count).
- **D8. Where it is verified.** This Mac is an M2 Pro. a) *Recommended:*
  everything is built and its correctness verified here (pictures, numbers,
  the reference), with budgets scaled; every timing line is judged on an M4
  the user runs (`measure_render`, the scripts this plan adds), at each
  milestone. b) An M4 this session can reach (a machine with the repository
  and an agent port). Decided 2026-10-22: option a — the user runs the M4
  measurements, so each is a script that builds, runs and writes its numbers
  to one file the user hands back.
- **D9. The minimum macOS for it.** a) *Recommended:* the photoreal path
  needs macOS 26 (the denoised scaler, and Metal 4 if M0 says it pays);
  macOS 13–15 draws such a scene with today's tracer, and `export.sh` stays
  at 13.0 with every newer call behind `@available`. b) Raise the export's
  minimum to 26. Decided 2026-10-22: against the recommendation, option b
  and wider — no macOS 13–15 support is needed at all. The editor, the
  runtime and every export require macOS 26 (`export.sh`'s
  `EXPORT_DEPLOYMENT_TARGET` 26.0, `LSMinimumSystemVersion`, README's
  requirement), so a macOS 26 API needs no `@available` guard, and the guards
  that exist only for 13–25 (the denoised scaler's `@available(macOS 26.0,
  *)` in `RayTracingServiceMacOS.mm`) go. Today's tracer stays as the path
  for an Apple GPU that lacks what the new frame needs, if M0 finds one among
  the Macs macOS 26 runs on.

## Design

### The frame, under D1 (a)

1. **Surfaces.** A full-size G-buffer in Metal (`PathTracerMetal.mm`'s
   surfaces grow from colour, depth and coverage to depth, normal, base
   colour, metallic/roughness, emissive, motion, a material id), by a primary
   ray a pixel or by a Metal raster pass (M0 decides). The depth is still
   what the GL overlay tests against (today's `DrawDepthOnly` stays for raster
   only).
2. **Direct light** at the light size: ReSTIR DI reservoirs over the sun disk
   (cone-sampled), the sky (an importance map built from its sky-view LUT
   each time the sun moves) and the emitters (today's power-ordered list),
   one shadow ray a pixel for the chosen sample.
3. **Indirect light** at the light size: one or two bounces, each ending in
   the radiance cache, written back by the paths; specular rays apart for
   surfaces below a roughness, their hit distance kept for the denoiser.
4. **Denoise and upsample** diffuse and specular separately, guided by the
   full-size G-buffer: the MetalFX temporal denoised scaler where it is
   (macOS 26), today's MPSSVGF + temporal scaler elsewhere, each measured.
5. **Compose** at full size: emissive + albedo × diffuse + specular, then the
   atmosphere's aerial perspective, then the camera (below), then the
   see-through layer, then GL's overlay as today.

The still picture keeps accumulating at full size (today's banded path), and
becomes the reference (below).

### The camera

A chain after the light, in Metal for a traced frame and in GL for raster:
auto exposure from a luminance histogram (or a fixed EV100), bloom as a
mip-chain convolution of the HDR picture (energy-conserving, not a threshold),
AgX tone mapping, an optional grading LUT, vignette. Raster gains the same
chain only for a scene that opts in (D2), so every raster baseline stays.

### The reference

`render_frames` at 4,096–16,384 samples, many bounces, no denoiser, is the
ground truth for a camera pose. A new `pixels-debug.py` subcommand compares
a real-time capture with it: mean and p95 FLIP (or relative MSE, whichever is
pure-Python fast enough), and a sharpness figure (gradient energy in a
textured patch, to catch upsampling blur). Every milestone's acceptance
quotes these numbers.

### Test content

Downloaded assets are untrusted data and a decision each (the user approves
every download): the Khronos glTF sample models (Sponza, the material
test spheres; each under its own licence, read before it is used), Poly Haven CC0 textures, and scenes written by
`path-tracing-fixtures.py`'s successor: an interior lit through a window, a
street of the test city at 4 pm, a glass-and-metal table, a night street of
glows. They live in the worktree's debug projects, never in the repository
unless their licence and size allow it.

## Milestones

Each milestone is one commit, verified with numbers, reported, and waits for
the go-ahead, as `path-tracing.md`'s did.

### M0 — On an M4: what things cost, and the reference

- `measure-m4.sh`: opens each test scene, runs `measure_render` and the
  `rayTracing` stage times at fixed qualities, and writes one JSON; the user
  runs it on the M4 (D8).
- A ray-throughput probe (`set_path_tracing_debug`): primary, shadow and bounce
  rays a millisecond, alone.
- The denoised scaler and MPSSVGF + scaler at 1/2 and 1/3 of 2560×1440.
- The reference mode and the `pixels-debug.py` comparison.
- *Acceptance:* the numbers in this plan, and D1's raster-or-rays choice for
  primary visibility made from them.
- **Landed** 2026-10-22 (builds 762–766), committed so the M4 run has them:
  - `.claude/plans/photoreal-measure.py`: `install` writes four path-traced
    scenes — `pr-interior` (a room lit through one window), `pr-blocks` (900
    buildings at 4 pm, from 25 m over an avenue), `pr-table` (glossy balls, a
    pane, a lamp), `pr-night` (30 lamps, no sun) — each with a "Pacer" a
    behaviour slides under its floor, so a frame of Play is the real-time
    picture of a still view; `measure` times each at the controller's
    choice and six pins (1/3, 1/2, 1 × 1 and 2 bounces) and probes the GPU,
    into one JSON with the machine; `reference` renders each 4,096 samples
    at 3 bounces and compares a real-time frame with it. Nothing in a scene
    has a Collider it does not need: the physics tests every pair, and 900
    buildings with one made the rest of the frame 64 ms.
  - `.claude/plans/photoreal-m4.sh`: the user's M4 run, the whole of it.
  - `set_path_tracing_debug {"probe": true}` (Debug builds): the next frame
    that traces runs, after its own work, five runs each of a primary ray a
    pixel at the target's size, a shadow ray toward the sun from its hit, a
    bounce in a random direction (the `probeRays` kernel), MPSSVGF + the
    temporal upscaler and MetalFX's denoised upscaler from 1/2 and 1/3 of
    the target; `rayTracing.tracer.backend.probe` has each one's least and
    median GPU milliseconds and the rays' millions a second.
  - `pixels-debug.py compare REF TEST [--sharpness BOX]`: relMSE in linear
    light, PSNR, and how much of the reference's fine detail the test keeps
    in a box (its gradients projected on the reference's: noise averages
    out, blur reads below 1; `noise` is the rest, as a share).
- **Measured here** 2026-10-22, the M2 Pro (no ray-tracing hardware), Debug,
  2560×1440 target, screen unlocked, 8 s windows
  (`ghost-engine-workspace/debug-data/screenshots/photoreal/m0-m2pro/`):
  - Rays: primary 304–353 million a second (10.5–12.1 ms for one a pixel at
    2560×1440), shadow 110–198, a random bounce 44–80.
  - Denoisers at 2560×1440 out: MetalFX's denoised upscaler 11.2–13.6 ms
    from 1/2 and 7.6–11.9 from 1/3; MPSSVGF + the temporal upscaler, as the
    real-time frame runs them, 5.9 ms from 1/2 and 3.3 from 1/3 (stage
    times; the probe's own runs of it share the GPU and spread 4–16 ms).
  - Frames (median, the controller's choice, 1/3 and 1 bounce in all four):
    the interior 16.4 ms, the city 18.0, the night street 22.9, the table
    25.3; the rest of the frame 5.0–8.5. At 1/2 and 2 bounces 32–51 ms; at
    full size 68–165 ms, its trace alone 33–139.
  - Against the 4,096-sample reference, the controller's real-time frame:
    relMSE 0.0008–0.0012, PSNR 29.9 (interior) to 41.2 dB; detail kept 0.92
    (city), 0.78 (table), 0.66 (night street, noise 0.95), 1.15 (the rug in
    the sun). The interior's shade is far darker in real time than in the
    reference: at 1 bounce a room lit mostly by bounced light loses most of
    it (D6's radiance cache is for exactly this).
  - Twice, stepping the city from 1/2 to full size in Play, one real-time
    frame's upscaler stage ran ~3.9 s, the GPU stopped it (Timeout) and the
    tracer turned itself off for the session; a third run and a hand run of
    the same steps did not. Not seen at the controller's own steps; the
    hybrid frame (M4) does not upscale at full size.

### M1 — Release runtime in every exported game; the frame's rest; macOS 26

- The deployment target becomes 26.0 everywhere (D9): `export.sh`, the Debug
  build's own (so a Debug build checks it too), `LSMinimumSystemVersion`,
  README and BUILD.md; the 13–25 guards go.

- An export carries a Release runtime (`-O2`) built beside the Debug one
  (CMakeLists, `EditorUIExportScene::StartModuleExport`), its agent server
  kept behind a flag a Debug editor's export sets, so it can still be
  measured.
- Profile what remains of the rest (Cities' gather, physics, the overlay) on
  the Release build.
- *Acceptance:* the Cities player's rest at 2560×1440 at least 3× smaller
  than 21.4 ms, measured here and on the M4; its pictures bit-identical to the
  Debug player's.
- **Landed** 2026-10-23 (builds 767–772):
  - Every Mac build at macOS 26 (D9): the root CMakeLists sets
    `CMAKE_OSX_DEPLOYMENT_TARGET` 26.0 when nothing else does, `export.sh`
    passes 26.0 (`LSMinimumSystemVersion` with it), modules are built with
    `-mmacosx-version-min=26.0` (`DeveloperTools::DeploymentTarget`), README
    says macOS 26; the denoised upscaler's `@available` guards are gone, and
    `ProcessPosix` takes `posix_spawn_file_actions_addchdir` (BUILD.md's
    "Deprecations we are not taking" is gone with the deprecation).
  - A Debug build makes `ghost-engine-runtime-optimized` (the runtime's
    setup is `ghost_configure_runtime`, shared): the same sources and
    defines, agent server and asserts kept, at `-O2`, same file name, and
    `GhostPlayer.app` carries it; the editor still runs the `-O0` one.
  - Profiling the optimised Cities player (`sample`) found what -O2 could
    not: a third of its main thread in the raster depth pre-pass, a draw for
    every one of 2,018 meshes, seen or not; and the asset folder walked twice
    a second, each file resolved by a system call. So the depth pre-pass
    leaves out a mesh whose bounds are wholly outside the view
    (`IsBoxOutsideView`; `Mesh` and `DynamicMesh` keep their bounds), the
    walk takes paths by name (`lexically_relative`), and a player does not
    watch its files (`AssetService::SetWatching`). Module ABI 58 → 59
    (`AssetService`, `Mesh`, `DynamicMesh` grew).
- **Verified** 2026-10-23, this M2 Pro, screen unlocked, the editor on Home,
  exported players at a 2560×1440 target, 20 s of Play
  (`measure-player.py` in the session's scratchpad):
  - Cities (the 2,002-building copy): rest of the frame 20.9 ms with the
    Debug runtime (the same export, its runtime swapped back), 10.9 with the
    optimised one alone, 6.6 with culling and no watching — 3.2× smaller,
    MET; the median frame 35.3 → 25.8 → 19.7 ms (51 fps), p95 41.0 → 22.6;
    1/3 and 1 bounce throughout.
  - pt-mover: rest 6.3 → 4.4 ms, frame median 23.4 → 12.6 (its Debug
    median moved between runs, 11.6 on 2026-10-22).
  - Pictures: pt-white, 256 samples from seed 1 at 1600×900, the optimised
    player's, the Debug-runtime player's and M6's editor picture are the same
    to the last bit (largest difference 0). The culling is exact by
    construction (a box beyond one clip plane in every corner draws no
    pixel); no traced picture reads the depth it leaves out.
  - `export.sh` at 26.0: `minos 26.0` on the editor, its runtime, the nested
    player and its runtime; `LSMinimumSystemVersion` 26.0; the editor
    verifies; 24 MB; one warning in the build, the vendored stb's `sprintf`.
    A Debug build: `minos 26.0` on all of it. The none backend builds.
  - Owed: the same on the M4 (with M0's run).

### M2 — Physical sky, sun disk, physical units, the camera

- `environment.sky`, the sun in lux with a diameter, EV100 and auto exposure,
  AgX, bloom (D2–D4); the LUTs built on the GPU when the sun moves; the sun
  disk sampled by cone in the tracer and as PCSS-softened shadows in raster
  for a scene that opts in.
- *Acceptance:* every existing scene's pictures unchanged (0 px at threshold
  0, raster and traced); against the reference, the sky's luminance at
  zenith and horizon within 5 % of the model's published values at three sun
  heights; a shadow's penumbra width within 10 % of the disk's geometry.
- Split 2026-10-23 into three, each a commit: **M2a** the physical sky and
  physical units, **M2b** the camera (auto exposure, AgX, bloom), **M2c** the
  sun's disk in shadows. The tables are built on the CPU, not the GPU: GL
  here is 3.3 core, with no compute, and one CPU copy serves raster's sky,
  raster's fill and the tracer's escaped rays alike, so they agree. "The
  model's published values" became a brute-force path tracer of the same
  model (`photoreal-sky.py`): there are no published tables to hold a sky to.

### M2a — The physical sky, in physical units

- **Landed** 2026-10-23 (builds 773–777):
  - `Atmosphere` (`Contexts/Game/Atmosphere.h/.cpp`): Hillaire's model —
    Rayleigh, Mie (Cornette-Shanks, g 0.8) and ozone over a 6,360 km planet
    with a 100 km atmosphere and a ground of albedo 0.3 — as three tables on
    the CPU: transmittance (256×64, Bruneton's mapping), multiple scattering
    (32×32, his isotropic term L2 / (1 − f) over 64 directions), and the sky
    as seen from 200 m up (192×108, elevation spread by its square root
    toward the horizon, azimuth from the sun's, folded). The sun is 128,000
    lux above the air; what comes back is cd/m² per channel. Built whole
    when the sky's parameters or the sun change: 68–92 ms, compiled `-O2`
    in every build (at the Debug -O0 it took 943 ms).
  - The scene contract: `"sky": {"model": "physical", "groundAlbedo",
    "haze"}`, `"sunIlluminance"`, `"sunAngularDiameter"`, `"camera":
    {"ev100"}` (`EnvironmentSpec`, SceneParser, written only when not
    default). Module ABI 59 → 60. Under it the sun is the illuminance that
    reaches the ground through the air, onto the same uniforms (its colour
    as illuminance / (π · kSunStrength)), the fill the sky's illuminance / π,
    a glow cd/m² as written, and the exposure 1 / (1.2 · 2^EV100) times the
    scene's own; sunColor and sunIntensity still tint and scale the sun;
    ambientColor and skyColor are not read.
  - Raster: the sky drawn behind the Game view (`SceneRenderer::DrawSky`, a
    triangle over the target sampling the table, RGBA32F on unit 5, the sun's
    disk where the direction falls within it), exposed and tone-curved as a
    lit surface is. The tracer: every light handed to the GPU pre-exposed
    (`PathTracedFrame::radianceScale`), the composite's exposure divided by
    it, so a hundred thousand lux fits the half floats; an escaped ray
    brings back the table (`SkyLight` in the kernels, the table bound as
    `World::skyView`); a real-time frame's missed camera ray shows the sky
    and the sun's disk as raster draws them behind a still picture. Every
    other scene's radianceScale is 1 and its hash the one it was.
  - The editor: the Adjust popup's Sky row (Color / Physical, the Sky color
    row shown only for a colour), `set_sky {"model"}` and
    `set_exposure_value {"ev100"}`; the Architect's prompt describes the
    physical sky, the units and EV100 in prose.
  - Tools: `photoreal-sky.py` (the reference: a volumetric path tracer of
    the same atmosphere, every order of scattering, next-event estimation
    toward the sun, the ground Lambertian) and its `check` (builds
    `photoreal-sky-check.cpp` against Atmosphere.cpp and compares);
    `photoreal-baseline.py` (every project's picture, and a 0-px compare);
    `pr-sky` and `pr-sunset` scenes in `photoreal-measure.py`.
- **Verified** 2026-10-23, this M2 Pro:
  - Unchanged: the 15 projects (11 traced at 64 samples from seed 1, 4
    raster) before and after, 0 pixels differ in every one, on the final
    build too.
  - The sun at the ground against the reference: within 1 % in every
    channel at 5°, 30° and 60° (103,200 lux in green at 60°, a clear noon's).
  - The sky, by luminance, against 6,000 reference paths a view (standard
    error 0.8–2.2 %): within 5 % at 7 of the 9 points (zenith and both
    horizons at three sun heights); NOT at two — the zenith with the sun at
    60°, +9.3 %, and the horizon away from a 5° sun, −7.0 %. Single
    scattering alone agrees within 2 % everywhere (361 against 361 at the
    5° zenith, 1,303 against 1,277 at the 60° one), and finer tables change
    nothing (256 directions and 40 steps, 96 view steps: within 1 %), so
    the difference is Hillaire's multiple-scattering term itself, which
    takes the light scattered twice and more as isotropic: it is up to 28 %
    over the reference's multiple scattering at a high sun, which is 9 % of
    that sky. Raised with the user: keep his model (Unreal's), or make the
    multiple scattering exact (more orders computed, at more cost).
    Decided 2026-10-23, as recommended: his model stays, and the line reads
    within 5 % but at those two points, where the model's own error is.
  - Pictures: `pr-sky` (sun 30° behind, EV100 15) and `pr-sunset` (4° ahead,
    EV100 12) in raster, traced still and in Play: a sky that deepens
    overhead and pales and reddens to the horizon, warm sunlight, the shade
    lit blue by the sky (raster) and by the ground too (traced); the sun's
    disk at the same pixels still and in real time ((1316, 720), 10 pixels
    across where 0.53° at 60° over 1,422 rows is 12.6, its rim below
    white). Commands: set_sky both ways, set_exposure_value 14 and a refused
    30, the scene file holding what they set.

### M2b — The camera: AgX, metered exposure, bloom

- **Landed** 2026-10-23 (builds 778–783):
  - `"camera"` in any scene: `"toneMapping": "agx"` (ToneCurveGlsl's
    `ToneMapAgx`, the minimal AgX — its inset, log2 over -12.47..+4.03
    stops, the sixth-degree sigmoid, outset and 2.2 — chosen per scene
    through `ToneMapWith` in the object shader, the sky and the composite;
    the tracer's background taken back through it on the CPU,
    `UndoAgx`), `"exposureCompensation"` (stops), `"bloom"` (0 to 1), and
    `"ev100": "auto"` under a physical sky: an incident-light meter's
    reading, EV100 = log2(E · 100 / 250) of the sun's and the sky's
    illuminance on the ground, held to -4..17. Module ABI 60 → 61.
  - Metered, not histogrammed, on purpose: it is the same in raster and
    traced frames, steady from frame to frame (a still picture is never
    restarted for it, and a held real-time picture still fades into it),
    and follows the sun's height; it meters the world in the sun, so an
    interior wants exposureCompensation, as a photographer's meter would.
    A reflected-light (histogram) meter waits for M4's full-size frame.
  - Bloom, in a traced frame (raster's target holds no light past white):
    the picture in linear light, halved six times (the first with Karis's
    1 / (1 + luma), so a lone bright sample does not spread as a blob),
    summed back up through a tent filter, mixed into the light by its
    strength before the curve (`PathTracer::BuildBloom`, RGBA16F GL
    textures on unit 6). So that the sky and the sun's disk bloom too, a
    physical sky in the Game view is now traced into the still picture's
    missed camera rays, as it already was into a real-time frame's.
  - The fix of a bug M2a shipped: the sky's tables were compared against
    the atmosphere's own normalised copy of the sun, which can differ by a
    bit, and were made again every frame for some suns (70 ms, and a still
    picture that never settled); they are compared against what was asked.
  - `set_camera {"autoExposure", "exposureCompensation", "toneMapping",
    "bloom"}`; the environment's fields; the Architect's prompt.
- **Verified** 2026-10-23, this M2 Pro:
  - Unchanged: the 15 projects, 0 pixels in every one, on the final build.
  - The traced still picture's sky against raster's over the top 500 rows
    of `pr-sunset`: largest difference 1 level, none above 2.
  - AgX taken back: `pr-blocks` with AgX, its colour sky #A8C8E8 read
    (168, 200, 232) both stopped (raster's clear) and in Play (the
    real-time frame's background through `UndoAgx`).
  - The sky's tables made once per scene and sun (one log line where there
    were 103), the still picture gathering.
  - Bloom: the same Play of `pr-sunset` 4.6–5.2 ms of GPU with it and
    5.4–5.7 without, within the spread of runs — under 0.6 ms. AgX takes a
    sunset's orange light through yellow to white (the glow beside the sun
    reads (148, 147, 106)), as AgX does; at 0.05 the sun's bloom is strong,
    so the Architect is told 0.01 to 0.03.
  - Pictures: `pr-sky` with "auto" and AgX (metered 14.5: 56,000 lux on the ground, by its tables), `pr-sunset`
    with AgX at EV100 12 and bloom, in
    `ghost-engine-workspace/debug-data/screenshots/photoreal/m2b/`.

### M2c — The sun's disk, in every shadow

- **Landed** 2026-10-23 (builds 784–787):
  - Under a physical sky the sun is a disk of `sunAngularDiameter` (0.53°)
    to its shadows too; every other scene's stays the point it was
    (path-tracing.md D4), and draws no random number for it, so its
    picture is the one it was.
  - The tracer: a shadow ray toward a point of the disk, uniform over its
    cone (`TowardSun`); the first point's sun then goes with the rest of
    the path, so a real-time frame's denoiser takes its penumbra's noise.
  - Raster: percentage-closer soft shadows (`SunShadowMap::SetSunCone`, the
    receiver's `SunVisibilitySoft`): what stands between the point and the
    sun found over the widest the penumbra could be, its mean depth giving
    the spread, the distance to the receiver times the cone's tangent, and
    32 comparisons over that disk on Vogel's spiral (16 fixed Poisson taps
    first made the ramp linear and read 42 % wide); the map's raw depth
    through a second, non-comparing sampler object on unit 7, bound only
    when the cone is not 0. Module ABI 61 → 62 (SunShadowMap grew).
- **Verified** 2026-10-23, `pr-penumbra` (a 5° sun 45° up, a wall 4 m
  high, the camera 20 m straight above its top edge's shadow; the disk's
  penumbra there 0.699 m wide on the ground, so 0.480 m between 10 % and
  90 % of its light, and 0.626 m between 2 % and 98 %):
  - Traced still, 1,024 samples: 0.483 m (+0.6 %) and 0.635 m (+1.4 %).
  - Traced in Play (1/2, 2 bounces): 0.487 m (+1.5 %), 0.721 m (+15 %, the
    upscaler's blur at the extremes).
  - Raster: 0.488 m (+1.7 %) and 0.668 m (+6.7 %). MET, within 10 %.
  - `pr-sunset` in raster: shadows harden at the caster and soften with
    distance, with no acne on the grazing ground; the 15 projects
    unchanged to the pixel.

### M3 — glTF and PBR materials

- The importer (D5), mipmapped textures, metallic/roughness/normal/occlusion/
  emissive in the tracer (multiple-scattering GGX) and in raster; transmission
  with IOR (refraction, no caustics); the Architect told the fields; ABI
  bumps.
- *Acceptance:* the Khronos material test spheres within a set FLIP of a
  reference render made with the same model; old scenes unchanged.
- Split 2026-10-23, each a commit. **M3a** the material model on a
  MeshRenderer, whole-mesh: `metallic`, a tangent-space `normalMap` (and
  `normalScale`), a glTF `metallicRoughnessMap` (G roughness, B metallic,
  read linear); in the
  tracer GGX with F0 = mix(0.04, base, metallic), its lost multiple
  scattering given back (Turquin 2019: the specular times 1 + F0 (1/E − 1),
  E the single-scattering directional albedo, a table made once on the
  CPU), the normal map in a per-triangle tangent frame from the UVs; in
  raster the same metallic split on its Blinn-Phong highlight, the normal
  map in a frame built from screen derivatives (Schüler 2013, no vertex
  tangents). **M3b** the glTF importer
  (cgltf v1.15, MIT, vendored in `src/Runtime/Plugins/cgltf/`): a .glb or
  .gltf as a mesh whose every primitive is a section with its own material
  — textures embedded or beside it — in both renderers. **M3c** transmission
  with an `ior`: moved out of M3a while building it, because see-through
  is today raster's blend in both renderers (one layer, a scalar weight,
  the front layer composited after the tone curve), which can carry
  neither a tint nor a bend; glass wants a surface the tracer refracts
  through and a front layer with a colour of its own.
- **M3a landed** (2026-10-23, build 790, module ABI 63; the behaviour ABI
  unchanged, a behaviour sees no material). `MeshRendererSpec`/component/
  parser/inspector gain `metallic` (0–1), `normalMap`, `normalScale` (no
  bound, as glTF's) and `metallicRoughnessMap`. Decisions made while
  building it:
  - Every default keeps today's arithmetic: a dielectric (metallic 0) runs
    the shaders' old branch, untouched, so the 4 % white highlight weighted
    1 − roughness, the diffuse without a (1 − F) and no compensation stay
    as they were. A metal's lobe is weighted mix(1 − roughness, 1,
    metallic), so a rough metal keeps its reflection; its diffuse is
    albedo × (1 − metallic); F0 = mix(0.04, colour, metallic) per channel.
  - Turquin's compensation is applied to the metal share only (1 + metallic
    F0 (1/E − 1)), for the same reason. E is `SpecularAlbedo.h`'s 32 × 32
    table of the kernel's own lobe (separable Smith, width max(r², 0.01)),
    576 stratified VNDF samples a cell, 20 ms at -O2 (forced, as
    Atmosphere.cpp is), compiled into the kernel as a constant array;
    checked against a brute-force integral within 1 %.
  - Raster has no environment to reflect: the fill stands for a uniform
    sky, metallic × F0 × ambient, beside the Blinn-Phong lobe in F0's
    colour. So a metal reads darker in raster than traced; the tracer's
    `ShadeAsRaster` (bounces 0, see-through) repeats raster exactly.
  - A metallic-roughness map multiplies the numbers, as glTF's factors
    are multiplied: a metal map wants `metallic` 1.
  - The denoiser's guide normal is now the shading normal (a normal map's
    included), not the facet's: smooth balls lost their facets in Play and
    bumps their blur.
- *Verified:* the 15 projects 0 px from M2c's pictures (still pictures,
  traced and raster). `pr-furnace` (photoreal-measure.py: no sun, a
  uniform sky, white metal balls at roughness 0–1 beside a white matte
  one) at 3 bounces, 256 samples: every ball within 0.9 levels of the
  sky's 128 (uncompensated, the roughest would have kept 31 %). `pr-
  materials` (silver, gold and red plastic at five roughnesses, a domed
  normal map, a striped metallic-roughness map, physical sky): GL raster
  against the tracer's raster shading within 1.5 levels at 21 points on
  the materials; the domes lit on their sun side in both. Play against
  the 512-sample reference, relMSE: `pr-materials` 0.00721 → 0.00357 with
  the shading-normal guide, `pr-sky` 0.00045 → 0.00042, `pr-table` 0.00089
  unchanged. Seen, not fixed: fireflies where a glossy metal sends a
  diffuse path to the sun (a caustic path), in the still picture; path
  regularisation is M5's to weigh.
- **M3b landed** (2026-10-23, build 793, module ABI 64). `GltfLoader` is
  written again on cgltf (v1.15, MIT, `src/Runtime/Plugins/cgltf/`, its
  LICENSE beside it; the nlohmann reader it replaces read no materials) into
  a `MeshImport` (`Infrastructure/MeshImport.h`): the vertices as before, a
  `MeshSection` a primitive, a `MeshMaterial` a glTF material (base colour,
  metallic, roughness, each times its texture; the normal map and its scale;
  emissive times KHR_materials_emissive_strength), and the images the file
  embeds, which `AssetService` keeps and serves as textures named
  `<mesh>#image<n>` (a reloaded file writes over them in place); an image
  beside the file is named by its path from the assets folder,
  percent-escapes decoded. Decisions made while building it:
  - A part in a material of its own is drawn in it; the MeshRenderer's
    colour tints it, its opacity dims it, its glow adds to it, and the rest
    of its material is the file's. A primitive with no material is drawn in
    the MeshRenderer's, and a file none of whose primitives names one is a
    mesh of no parts, drawn exactly as before.
  - Every part is opaque: a part's texture alpha is not coverage (a new
    `opaqueTexture` flag in both renderers). Alpha modes, occlusion and
    emissive maps, a second UV set, texture transforms, the other material
    extensions, Draco, skins and animation are not read, and each file's
    log line says which of them it had.
  - Raster draws a mesh with parts a part at a time (`glDrawArrays` over
    each range); the tracer gives each part a geometry of its own in the
    mesh's structure (the vertex buffer at the part's offset), whose row
    names its material (`GpuGeometry::materialIndex`, one more than its
    place, 0 for the instance's), so a hit's geometry id is its part. A part
    of a stand-in (a structure still building) is traced in its entity's
    material until its own is in. A part's glow is met by rays, not sampled
    as a light.
- *Verified:* the 15 projects 0 px from M2c's. `pr-spheres`
  (MetalRoughSpheres, 501,776 triangles, 5 parts, its two textures embedded)
  under the physical sky: Play against the 512-sample reference, relMSE
  0.00515, detail kept 0.82; raster and the tracer agree on which balls are
  metal and how rough. `pr-gltf-files`: a material-less .gltf cube draws
  the same pixels as the library cube (142, 33, 33 in both renderers), and
  one whose texture is a file in a folder beside it (its URI escaped, `%20`)
  the same in raster and traced (167, 128, 73).
- **M3c landed** (2026-10-23, build 797, module ABI 65). A MeshRenderer gains
  `transmission` (0–1) and `ior` (1–3, default 1.5), and a glTF part reads
  them from KHR_materials_transmission and KHR_materials_ior. Decisions
  made while building it:
  - Glass is a solid dielectric, not thin-walled: every mesh the engine
    draws is closed, and two interfaces are what a pane is (it moves what is
    behind it sideways and bends nothing). A path meeting glass reflects or
    refracts at a GGX microfacet normal of its roughness by the exact
    dielectric Fresnel (Walter et al. 2007, the normal sampled by the
    visible normals, so the weight is the masking of the way the light
    goes), tinted by its colour as light enters. With probability
    1 − transmission it is the ordinary surface instead.
  - A crossing is not a bounce (up to `kGlassCrossings`, 8), or a ball of
    glass would be dark at the one or two bounces real time affords.
  - Glass takes the sun's glint off its reflection lobe as a light sample
    (a bounce never meets the sun, so nothing is counted twice) and no
    emitter sample; a glow met through it counts whole.
  - Glass is an instance mask of its own (4): every ray that looks for a
    surface meets it, and a shadow ray passes it and is dimmed by what it
    crosses (`ShadowTransmittance`: unbent, 1 − F0 and the square root of
    the tint and transmission a crossing, so a closed body tints once; a
    part of a glass instance that is not glass stops it). No caustics, as
    the plan said: a clear ball's shadow is pale, not focused.
  - With no bounces, and in raster, glass is see-through, its coverage the
    Fresnel share at the angle it is seen (Schlick from its index), and it
    casts no raster shadow. A raster glass therefore shows little but its
    rims: raster has no environment for it to reflect.
  - The real-time frame denoises what is seen through glass with the
    glass's own depth and normal, so a clear pane reads frosted in Play.
    Following the camera ray through smooth glass to guide the denoiser
    with what is behind it (primary surface replacement) belongs with M4's
    specular split, and is left to it.
- *Verified:* the 15 projects 0 px from M2c's. `pr-glass-furnace` (uniform
  sky, no sun) at 3 bounces, 256 samples: clear glass and water balls
  128.0 against the sky's 128.0 (lossless); rough 0.3 within 2 levels and
  rough 0.6 18 levels darker, the microfacet model's own loss, not
  compensated. `pr-glass-objects` (physical sky, a checkerboard): the clear
  ball turns the board over, the green block's shadow is green; at 0
  bounces the tracer and GL raster agree within 8.5 levels at 9 points
  (within 3 at 6 of them); Play against the 512-sample reference relMSE
  0.00719. Found and fixed while measuring: Fresnel's pow on a cosine
  rounded past 1, and the far side of a ball seen from within read as
  opaque at grazing incidence.
- Test models (2026-10-23, the user approved the downloads), in the
  worktree's `ghost-engine-workspace/debug-data/downloads/`, never in the
  repository: Khronos's MetalRoughSpheres (CC BY 4.0, © 2017 Analytical
  Graphics, Inc., Ed Mackey) and TransmissionTest (CC0, Adobe); FlightHelmet
  (CC0) if a showcase is wanted. Not Sponza (Cryengine's licence) nor
  DamagedHelmet (part of it non-commercial).

### M4 — The hybrid frame (D1)

- The full-size G-buffer, light at the budgeted size, guided upsampling,
  diffuse and specular apart, the compose step; the controller now steps the
  light's size and bounces against the whole frame as today.
- *Acceptance:* on the M4, D7's frame rate in the test city and the
  interior; a textured patch's sharpness within 5 % of the reference's at
  any light size (today: the traced size's); mean FLIP against the reference
  no worse than today's at the same time.

- Split 2026-10-23 into three, each a commit. **M4a** the screen's
  texture: GL draws the albedo at the target's size, and the real-time
  picture is multiplied by it over its own albedo scaled up as it was.
  **M4b** diffuse and specular apart, each denoised and scaled on its own,
  the screen's texture put back into the diffuse only, and the camera ray
  followed through smooth glass and mirrors for the denoiser's guides (what
  M3c left: a pane reads frosted in Play). **M4c** the controller against
  the whole frame with these stages in it, and the acceptance on the M4.
- **M4a landed** (2026-10-23, build 802, module ABI 66). Decisions made while
  building it:
  - Not a G-buffer the light is upsampled against, but the albedo ratio:
    the real-time picture as it was (its edges, its sky, the scaler's
    anti-aliasing kept) times the screen's albedo over the traced albedo
    scaled up by a MetalFX scaler of its own, through the same jitter,
    depth and motion. Where the two agree — a flat colour, a texture the
    scaler has gathered whole — the ratio is 1 and nothing changes; where
    the traced size could not hold a texture, it comes back.
  - The screen's albedo is the object shader in an albedo-only mode (as
    `traceRealTime` writes it: colour times texture, a metal's reflection
    colour, at least 0.03), drawn into a 4-sample target of its own and
    resolved. Its depth is copied into GameHost's target in place of the
    depth-only pass, which it equals, so the city does not draw its meshes
    twice.
  - Not at an entity's edge: the pass writes which entity each pixel is
    (its slot, the samples averaged), and a pixel whose number a neighbour
    does not share keeps the picture's colour. The first version had none,
    and drew a dotted dark ring round a white ball: the two albedos blend
    the same two colours by coverages a subpixel apart.
  - `set_path_tracing_debug {"screenDetail": false}` turns it off, for the
    comparison below.
- *Verified* (1600x900 target, 1024-sample references, Play at two pinned
  bounces, off then on): the 15 projects 0 px from M2c's. relMSE
  unchanged within the frames' own spread in all five scenes at 1/3 and
  1/2. Detail kept rises where a texture is finer than the traced size —
  the interior's rug at 1/2, 0.953 to 1.053 — and nowhere else (the city's
  flat colours, the balls, the street: their detail lost is the light's,
  M4b's). Cost on the M2 Pro, frame median: +0.7 to +2.8 ms. Not met yet:
  the acceptance's sharpness within 5 % at any light size, which the glossy
  scenes miss by their blurred reflections (detail kept 0.55–0.79).

- **M4b landed** (2026-10-24, build 811, module ABI 67). Not what the split
  said — diffuse and specular each denoised and scaled on its own — but what
  the measurements left of it:
  - Mirror images (primary surface replacement): where a camera ray meets
    smooth glass or a smooth metal (roughness below 0.2, transmission or
    metallic 0.5 or more: `IsMirrorLike`), `WalkMirrorImage` carries it on
    as the glass bends it or the metal reflects it to the first surface that
    is not one, and that surface's depth, normal and albedo (tinted by what
    it passed) guide the denoiser and demodulate the light; its point is
    where the image appears to be, along the camera ray, for the motion and
    the scaler's depth. A pane no longer reads frosted, nor a chrome ball
    smeared. GL's albedo pass marks those pixels (a negative entity number)
    and the composite does not put the screen's texture back there.
  - Kept apart from the denoiser (`TracePath`'s `firstSpecular` and
    `specular`, summed beside the total, so a still picture is the bits it
    was): a sharp dielectric's gloss at the first point (its lobe's share of
    the light samples, and all a path that left by it brings), and what
    smooth glass reflects at the first point — demodulated by the albedo of
    what is behind the glass, the bright sky in it was spread by the
    denoiser over the dark squares of a checkerboard into the light ones,
    10 % too bright. The recombine adds it after the denoiser, and it is
    scaled with the rest: a scaler of its own (the plan's "apart") was a
    third MetalFX scaler in the frame, and with three the process died once
    inside MetalFX (an assert in its ANE-backed temporal scaler,
    `_MFXTemporalScalingEffectV4`) and the GPU stopped two frames; with two,
    no stop in any run since. MetalFX keeps no alpha, which ruled out
    carrying the share in it. So the screen's texture is put back into a
    glossy textured surface's gloss too, which was the cost.
  - Smooth glass is sampled down to a GGX width of 1e-4, not LobeWidth's
    0.01 (its glint still LobeWidth's): the floor, refracted twice through
    a pane, spread a ground seen at a grazing angle half a metre at ten,
    and the reference itself read a smooth pane as frosted. And glass
    widens a ray's texture footprint by its own width, not the floor's.
  - `set_path_tracing_debug`'s `mirrorImages` and `specularApart` turn
    each off, for the comparison below.
- *Verified* (1600x900, 1024-sample references, Play at 2 pinned bounces,
  M4a's frame against M4b's on the same build): the 15 projects 0 px from
  M2c's; the glass furnace still lossless (128.0). relMSE at 1/3 and 1/2:
  `pr-glass-objects` 0.0231 → 0.0058 and 0.0172 → 0.0042, detail kept 0.20
  → 0.61 and 0.66; `pr-spheres` 0.0094 → 0.0045 and 0.0049 → 0.0028;
  `pr-materials` 0.0057 → 0.0032 and 0.0033 → 0.0021; the table, the
  interior, the city and the night street unchanged within their spread.
  Frame times as M4a's. Still owed: the night street's detail (0.49–0.77,
  its lamps' noise, M5's), and the GPU stops seen right after a window
  resize with three scalers, not seen since with two but not ruled out.

- **M4c landed** (2026-10-24, build 812). The controller already steered
  by the whole frame (the frame's own time, the rest included), so the
  screen's albedo pass and its scaler were in what it measured; what it
  lacked was the albedo's scaler at the step it moves to: `CanScale` now asks
  for both and answers only when both are made, so a step shows the screen's
  texture from its first frame. `photoreal-measure.py levers` runs every
  measured scene (`MEASURED`: the four of M0, the materials, the glass,
  MetalRoughSpheres when downloaded) at 1/3 and 1/2, two bounces, with M4's
  frame off (`set_path_tracing_debug`: screenDetail, mirrorImages and
  specularApart false) and on, against the references; `photoreal-m4.sh`
  runs it after `reference`. The acceptance's mean FLIP is measured as
  relMSE and detail kept, as every milestone so far was: no FLIP was
  written in M0.
- *Verified:* 159 window resizes in Play over two scenes (glass, city), no
  GPU stop and no crash, with the picture's and the albedo's scalers made
  at every size. The dry run of `levers` on the M2 Pro
  (`ghost-engine-workspace/.../photoreal/m4c-m2pro/levers/`, 1024-sample
  references at the largest target the display holds), M4's frame against
  the frame before it, relMSE at 1/3 and 1/2: glass 0.0198 → 0.0048 and
  0.0128 → 0.0035 (detail kept 0.16 → 0.53, 0.27 → 0.65); MetalRoughSpheres
  0.0048 → 0.0033, 0.0028 → 0.0023; materials 0.0032 → 0.0025, 0.0021 →
  0.0017; the interior, the city, the table and the night street within
  their spread (the interior's rug at 1/2 0.95 → 1.06). Its cost at that
  size on the M2 Pro, frame median: +0 to +9 ms (the albedo's scaler and
  pass grow with the target, not the light), against +1 to +2 ms at
  1600x900. Owed: the user's M4 run (`photoreal-m4.sh`), which now holds
  every part of this, and D7's frame rate there.

### M5 — ReSTIR DI and the radiance cache (D6)

- *Acceptance:* at equal frame time on the M4, the interior's and the night
  street's mean FLIP against the reference at most half of M4's; no
  reservoir-reuse artefacts (a moving light's shadow within one frame of
  raster's, as `path-tracing.md` M4 checked a moving cube).

- Split 2026-10-24 into two, each a commit. **M5a** the radiance cache, for
  the light a room gets from its own walls (the interior far too dark at
  one bounce, M0). **M5b** ReSTIR DI over the glows, for the night
  street's noise.
- **M5a landed** (2026-10-24, build 815, module ABI 68). A hash grid of
  2^20 entries over the world (`RadianceCacheCell`): a cell a cube 1.5 % of
  its distance from the camera wide (10 cm times a power of two), one for
  each side of a surface (the normal's dominant axis and sign), its entry
  found by eight linear probes and a 32-bit key. Decisions made while
  building it:
  - What a cell holds is the incoming radiance a diffuse bounce sampled
    there (what the bounce brought back over the point's throughput times
    its diffuse albedo), so cells shared by a black and a white square hold
    the light, not the colour; a path that has no bounce left adds its last
    point's diffuse albedo times its cell's mean, where it ended before.
    Each frame a bounce learns one more bounce, so the cache holds every
    bounce a room gives, a frame at a time.
  - Every point a real-time path leaves by a diffuse bounce writes (up to
    four a path), the camera's point too, which is what a one-bounce frame
    has; a glossy bounce, glass and the path's last point do not.
  - `resolveRadianceCache` folds a frame's samples into the cell's mean,
    weighted by their count against the mean's, which keeps at most 256
    samples (a light that changes is followed within a few frames); an
    entry nothing reached for 300 frames is freed, and a cut (the
    denoiser's history reset) empties the whole table.
  - Real-time frames only: a still picture is the unbiased reference it
    was, bit for bit. `set_path_tracing_quality`'s pinned bounces now go to
    8, for a reference with a room's light from every bounce (the
    controller keeps to 1–3); a 3-bounce reference would mark the cache
    down for being brighter than it.
  - `set_path_tracing_debug {"radianceCache": false}` turns it off.
- *Verified* (1600x900, 8-bounce 1024-sample references, Play at 1/3,
  cache off then on): the 15 projects 0 px from M2c's. relMSE at 1 and 2
  bounces: the interior 0.00227 → 0.00077 and 0.00108 → 0.00033 (its mean
  linear light 0.0248 → 0.0267 and 0.0262 → 0.0281 against the
  reference's 0.0285); the table 0.00106 → 0.00053 at 1 bounce; the glass
  0.0089 → 0.0064 and 0.0083 → 0.0071; the night street 0.00195 → 0.00152
  at 1 bounce; the city and the materials unchanged within their spread.
  Frame time as before within the measurement's spread (the resolve is a
  thread per entry, a million, every frame). Not measured: how far a moving
  light's bounced light lags (the mean's 256 samples, a few frames).

- **M5b landed** (2026-10-24, build 822, module ABI 69). At a real-time
  frame's first point, the glows' diffuse light comes from a reservoir a
  pixel (`GlowLightFromReservoirs`, Bitterli et al. 2020): 8 points drawn as
  a light sample draws one, one kept by weighted reservoir sampling in
  proportion to the unshadowed light it brings, then last frame's
  reservoirs where the point was and at four points within 16 pixels of it
  (as far from the eye within 10 %, facing within cos 0.9) reweighed and
  taken in, each at most 4 times this frame's candidates; one shadow ray for
  the point kept. Decisions made while building it:
  - A kept point is where it is on its glow (a triangle and two weights, a
    lamp's direction from its centre), so a glow that moves takes it along:
    the moving-lamp check (`pr-moving-lamp`, a lamp at 8 m/s past a post)
    puts the shadow within ±2° of where it is without reservoirs over 32
    frames, a frame's travel being 0.5–2.5° there. A lamp that jumps (the
    fixture's wrap from one end to the other) shows its old shadow one frame
    longer than without them.
  - The reservoirs take the diffuse lobe only: drawn by them, a lamp's small
    highlight in a near-mirror ball doubled the table's relMSE. The glossy
    lobe keeps a light sample weighed against the bounce (EmitterOnPath's
    glossyOnly), and a bounce that meets a glow counts its glossy share,
    so nothing is counted twice.
  - A reservoir whose point was in shadow keeps its count with a weight of
    0, and is reused so: leaving those out made the table 1.6 % too bright,
    and a history of 20 times the candidates made it worse; at 4 times, the
    table is within 0.5 % and the night street 4 % dark, the reuse's own bias.
  - 32 candidates were no better than 8 on the night street.
  - `set_path_tracing_debug`'s `reservoirs` and `reservoirReuse` turn the
    reservoirs and their reuse off.
- *Verified* (1600x900, 8-bounce 1024-sample references, Play at 1/3 and
  2 bounces, relMSE over eight consecutive frames): the 15 projects 0 px
  from M2c's. The night street: without reservoirs 0.00163–0.00187 across
  runs, with them 0.00140–0.00144 (reuse off: 0.00141–0.00148); the table
  0.00043 → 0.00049. The night street's cost about +2 ms a frame on the M2
  Pro. Not met: the night street's relMSE at half of M4's frame — with the
  radiance cache, which did nothing there at 2 bounces, it is some 20 %
  under; what is left is not the glows' noise (32 candidates changed
  nothing) but the denoiser's and the scaler's, for M6 and M7 to weigh.

### M6 — Atmosphere and the city

- Aerial perspective over distance, the sun's colour by the hour, Cities on
  a copy (`path-tracing-city.py`'s city) with PBR materials on its buildings
  and roads.
- *Acceptance:* the city at D7's frame rate on the M4; a building 500 m away
  carries the haze the model gives for that distance (within 5 %).
- Decided 2026-10-24, by the user, each as recommended:
  - **The haze's scale:** physical, and a `"distanceScale"` in the sky (as
    Unreal's aerial-perspective view distance scale) that a small world sets
    to carry a larger one's haze: at a clear day's real scale a building
    500 m away is 1–2 % haze (blue's transmittance 0.979, green's 0.989), so
    Cities' 200 m city shows none unless it asks.
  - **The sun by the hour:** an `"environment": {"sunTime": {"hour",
    "latitude", "dayOfYear", "north"}}` that sets the sun's direction from
    where the sun stands at that solar time; its colour is the atmosphere's
    at that height already (M2a).
  - **Cities' materials:** fields in the copy's `scene.json` (roughness,
    metallic) and a downloaded CC0 asphalt texture with its normal map on
    the roads (their meshes carry UVs), the download named to the user
    first; the files stay in the worktree's debug project.
- Split into two commits: **M6a** the aerial perspective, `distanceScale`
  and `sunTime`, held to the model at 500 m; **M6b** the city on a copy with
  its materials, its haze and its hour, in the M4 run.
- **M6a landed** (2026-10-24, build 823, module ABI 70):
  - `Atmosphere` builds a fourth table with the others: by direction (the
    sky-view's azimuth from the sun and its elevation, 32 by 32) and by
    distance (48 slices out to 64 km, crowded near the observer by the
    square root), the light the air scatters in and the optical depth, each
    PER METRE of the slice's distance — read per metre, a filter between
    slices is right where the values themselves grow with the distance (the
    first try, holding the values, was 4–7 % off at 100 m). Hillaire keeps
    it in the camera's frustum, made each frame; by direction it is made
    only when the sky is, and one copy serves raster and the tracer, as the
    sky-view does. The sky's tables now take 77–101 ms (68–92 before).
  - Applied by the object shader to every lit surface and glow
    (`AerialPerspectiveGlsl`, light times the transmittance plus the light
    scattered in, before the exposure), and by the traced picture's
    composite at the depth raster drew: M4a's albedo pass resolves its
    depth into a texture (one sample a pixel), which the composite turns
    back into each pixel's point, so a still picture, a real-time one and
    the see-through layer all carry it, and the traced light is untouched
    (nothing in the trace changes). The pass now runs for either use. In the
    Game view only, under a physical sky only: every other scene's picture
    is the one it was. Not applied: to light that reaches a point along a
    bounce (a reflection of something far), to the bloom's spread, and to
    sprites and text.
  - `"sky": {"distanceScale"}` (1; `set_sky`'s new optional argument),
    `"sunTime": {"hour", "latitude", "dayOfYear", "north"}` and the
    `set_sun_time` command (`SunPosition`: solar time, Cooper's
    declination; north the world's -Z turned toward +X), the Architect's
    prompt for both.
- *Verified* (this M2 Pro, 2560x1440): `pr-haze` (haze 20, 21 km of
  visibility) and `pr-haze-clear` (haze 1), a black and a white building
  500 m away (502.4 m to the patch measured), each shot with the haze off
  and on, raster and traced (16 samples), against the model's own integral
  for that direction and distance (4,000 steps, not the table):
  - The black building, the light scattered in alone: within 0.5 % in every
    channel at haze 20 and 1.2 % at haze 1, raster and traced alike.
  - The white one, the share of its light that gets through: traced within
    0.2 % of the haze (on less off) at haze 20 and 5.6 % in red at haze 1,
    where the haze is 0.002 of the pixel; raster's flat face lands on one
    8-bit level everywhere, and its haze is the model's to that level (a
    5-level change in red where the model gives 5.5).
  - `distanceScale` 4 at 500 m: within 0.3–0.4 % of the model at 2,010 m.
  - The table alone against the integral (`Atmosphere::AerialPerspective`
    and `IntegrateAerial`): at 500 m within 1 %; worst 3.9 % at 100 m on a
    clear day, toward or away from the sun, where the sky-view's azimuth is
    as coarse; 0.7 % at haze 20.
  - `set_sun_time` at 16:00, latitude 41, the June solstice: 37.4 degrees,
    the almanac's, the sun in the west; out-of-range numbers and `off` with
    numbers refused; the file keeps only what differs from the defaults;
    19:00 is a 4.7-degree sun, warm and low, its sky reddened at the
    horizon. The screen-detail lever off still hazes the traced picture.
  - Unchanged: the 15 projects, 0 px from M2c's.
- Decided 2026-10-24, by the user, while building M6b: the asphalt's
  texture multiplied by Cities' own asphalt colour (encoded 0.12) went near
  black and took the lane paint with it, so a game-made mesh's section may
  name a material of its own (as recommended, against "normal and roughness
  maps only").
- **M6b landed** (2026-10-24, build 824, module ABI 71):
  - `GeneratedMesh` gains `materials` (`MeshMaterial`, a glTF part's) and a
    section its `materialIndex`: such a section is drawn and traced as a
    mesh file's part is (its own colour, maps, roughness, metal and glass,
    the entity tinting it), laid on by the entity's `tilingX`/`tilingY` and
    `stochastic`, since a game's UVs are its object's to repeat
    (`SectionMaterial` in raster; the part's material per entity in
    `GatherTracedWorld`; the Metal geometry names its section, white).
    `SceneService`'s sameness test counts materials too.
  - Cities' side of it, on a copy only (the Cities repository is untouched):
    `photoreal-city.patch` — a `"Road": {"Asphalt": {"Texture",
    "NormalMap", "RoughnessMap"}}` in its config, the asphalt section in that
    material; a Cities without it reads no "Asphalt" and draws its roads as
    before. `photoreal-measure.py city [SOURCE]` writes `pr-city`: a copy of
    a Cities project, the patch applied, Poly Haven's `asphalt_02` (CC0, 1k
    colour, OpenGL normal and roughness; downloaded once, 2026-10-24, with
    the user's approval) in its assets, path-tracing-city.py's 14 roads and
    2,002 buildings, the roads tiled 2 by 4 (a 25 cm square of asphalt, 2.5 m
    at the city's tenth scale) and stochastic, the buildings' roughness 0.8,
    and 16:00 at 41 degrees north in June under the physical sky, haze 2,
    `distanceScale` 10 (its roads are 1 m wide, a tenth of a real one),
    metered exposure, AgX and a bloom of 0.02, seen from a low corner across
    the city. `photoreal-m4.sh` writes it and measures it into
    `measure-city.json`.
- *Verified* (this M2 Pro):
  - The asphalt: raster's and the traced still's road within 6–7 % of each
    other (the traced one's bounce light), the grass beside it the same in
    both; the lane paint white over it.
  - Cost, exported players at a 2560x1440 target, the editor closed, the
    controller's choice (1/3, 1 bounce), three alternating 20 s runs:
    without M6 (`pr-city-plain`: no physical sky, no haze, no asphalt's
    material) a frame median of 30.1–36.4 ms, with it 36.2–37.4; about
    +1.5 ms, most of it outside the tracer (rest 21.4 → 22.6 ms).
  - Unchanged: the 15 projects, 0 px from M2c's.
  - Owed: the frame rate D7 asks of the city, on the M4 (`measure-city.json`
    in the user's run).
- **Found while measuring it:** the city's frame at 2560x1440 is 36 ms here,
  where M1's player made it 19.7. M4a's albedo pass is most of that: in the
  same player, `screenDetail` off takes the frame from 35.7 to 24.3 ms, the
  GPU's 28.5 to 14.0 and the CPU's 34.3 to 22.2 — it draws the city's 4,131
  sections at four samples a pixel through the whole object program, where
  the depth pass it replaces drew 2,018 meshes with a depth-only one; M4a
  measured it on small scenes only (+0.7 to +2.8 ms). Under a physical sky
  the aerial perspective needs the same pass's depth, so turning it off is
  not the answer. Not fixed in M6b: a decision for the user, who chose to
  fix it next (M6c).

### M6c — The screen pass in a city

- **Landed** (2026-10-24, build 832, module ABI 72):
  - What the pass cost, found by sampling the exported player (`sample`):
    half the main thread inside `glDrawElements`, Apple's GL-on-Metal
    setting up each of the city's 4,131 section draws; a draw that skipped
    nothing but the meshes cost as little as no pass at all.
  - The pass has a program of its own (`DrawScreenAlbedo`): the object
    program's albedo branch, which is gone from it, as a vertex stage that
    passes only the UV and a fragment stage that writes the same colour, the
    image laid on as the object program lays it (the hex-tiling text shared,
    `kFragmentShaderLaidOn`), the metal and the mirror test; every value
    handed to GL only when it changes; the meshes drawn nearest first.
  - A game-made mesh whose sections differ in colour alone — each vertex in
    one colour, the sections covering every index once, no materials — is
    uploaded with its colours a vertex (`DynamicMesh`'s third upload,
    `MeshAttribute::SectionColor`, read by this program alone, `flat`), and
    drawn whole: a city's building is one draw, 4,131 draws are 2,018.
    `DynamicMesh` grew: module ABI 71 → 72.
- *Verified* (this M2 Pro):
  - The screen's albedo and object numbers, read back after the resolve,
    against the old pass's, the camera still (a lever that has since gone):
    0 values differing of 14.7 million in pr-interior, pr-materials,
    pr-glass-objects, pr-gltf-files, pr-spheres, pr-table and pr-city, with
    the meshes in the old order; nearest first changes only which of two
    coplanar faces is kept (16 object pixels in pr-interior), as arbitrary as
    the tracer's own choice there.
  - Exported players at a 2560x1440 target, the editor closed, three
    alternating 20 s runs, the controller's choice (1/3, 1 bounce): the city
    without M6 24.5–25.6 ms a frame (30.1–36.4 in M6b), with it 27.2–27.8
    (36.2–37.4): 9.5 ms less, the rest of the frame 15.1–15.8 ms where it was
    21–23. The pass still costs some 3–4 ms over none (`screenDetail` off,
    20.9–21.6 ms): two draws' worth of Apple's per-draw overhead for 2,018
    meshes; fewer draws means the city's meshes in shared buffers, not done.
  - Unchanged: the 15 projects, 0 px from M2c's.
- **M7b landed** (2026-10-25, build 837, module ABI 73):
  - `"camera": {"frameInterpolation": true}` (`set_camera`'s new argument,
    the Architect's prompt: off unless asked, never for a game that needs a
    quick reaction); `IGame::ReadInterpolatedCamera`, which `SceneGame`
    answers with its renderer's last view when its scene asks.
  - `FrameInterpolation` (`FrameInterpolationMetal.mm`, `…None.cpp` for a
    build without Metal), used by the player alone: after each frame the
    game draws, its resolved picture is copied into one of two IOSurfaces,
    its depth resolved out of the samples, and a GL pass writes the depth and
    each pixel's motion back to where the previous frame's camera saw its
    point (the camera's motion only); GL is finished, a Metal kernel packs the
    motion into the two halves MetalFX takes (GL binds no IOSurface of two
    halves), `MTLFXFrameInterpolator` makes the frame between, and the player
    shows it — the window's background, the frame, the HUD over it, as every
    frame has — before drawing and showing the game's own again. GL's rows
    and Metal's are the same memory, so GL's pixel motion is MetalFX's as it
    stands (scale 1).
  - In the player: `set_frame_interpolation {"enabled"}`,
    `capture_frame_interpolation {"directory"}` (before, between and after
    as PNGs) and `get_state`'s `frameInterpolation` (frames made, the GL and
    MetalFX waits, how long each game frame is held back).
- *Verified* (this M2 Pro, exported players, a 2560x1440 target):
  - Right: `pr-pan`, a camera panning past black and white posts at 3 m/s
    (15.7 px between two of the game's frames), three captures, three rows
    each: every post edge in the frame between within 0.21 px of halfway
    (mean −0.06 to +0.01 px).
  - A loss here: MetalFX takes 16.1–16.7 ms a frame at 1440p and the GL
    wait before it 2.2–2.9 ms, run one after the other with the game's
    frame, so each game frame is held back 21.6–25.5 ms. `pr-pan` shows 48–60
    frames a second with it and 113–114 without (8.8 ms a frame); the city
    (`pr-city-interp`) 25.2 with it — its own frame 79 ms — and 25.5–26.0
    without (38–39 ms). Off by default, it costs nothing.
  - `set_camera {"frameInterpolation"}` writes and removes the field; the
    15 projects 0 px from M2c's.
  - Owed: the same on the M4, by hand (this branch's editor has no export
    command: the Export button, then `set_frame_interpolation` in the
    player as above). What could make it pay where it does not: MetalFX's
    frame encoded while the game draws its next one rather than waited for,
    which needs the player to show frames on a clock of its own.

### M7 — Frame interpolation, Metal 4, the docs

- MetalFX frame interpolation as an option a game turns on (D7), measured
  for latency; Metal 4 command buffers and residency sets if M0 showed they
  pay; README, BUILD.md, CLAUDE.md, the Architect's prompt.
- Decided 2026-10-25, by the user, each as recommended: frame
  interpolation in an exported player only, a scene's
  `"camera": {"frameInterpolation": true}`, the finished frame carried to
  Metal and interpolated with the traced picture's motion and depth, two
  frames shown for each the game draws, its latency and its in-between
  frames measured — the editor's GL chrome stays out of it; and of Metal 4,
  a residency set for the tracer's meshes only (the city's player spends
  some 1 ms a frame declaring 2,018 meshes' resources with `useResources`),
  not the Metal 4 command buffers, whose worth no M4 run has shown.
- Split: **M7a** the residency set, **M7b** frame interpolation, **M7c** the
  docs.
- **M7a landed** (2026-10-25, build 834):
  - The backend's `MTLResidencySet`, made with its first traced frame and
    added to the queue: every cached mesh's structure, vertices and indices
    and every cached image goes in when it is made and out when the cache
    lets it go, committed before a frame's passes when it changed. A set
    holds no reference and tracks no hazard, so what a frame itself builds
    or uploads is still declared with `useResources` (its trace must wait
    for its build), and what leaves the caches is kept (`Backend::leaving`)
    until every command buffer committed before it left is done.
  - `set_path_tracing_debug {"residencySet": false}` declares everything
    each frame again, as before, for comparing.
- *Verified* (this M2 Pro):
  - Under the Metal debug layer, 15 rounds of deleting both glTF objects
    of `pr-gltf-files` during a traced run and undoing it: the meshes' 
    structures left the cache and were built again 30 times, 0 command
    buffer errors, the debug layer silent.
  - The city's player, sampled 5 s at a time with the lever each way, two
    rounds: the tracer's share of the main thread 24.1–24.5 % with the set,
    28.4–29.9 % without — `useResources` 0.9–1.7 % against 4.8 % — some
    1.4 ms of CPU a frame. In the frame interval it is within the spread:
    2 ms less in the plain city (26.0–26.6 ms against 28.2–28.7), no
    difference in the city with M6 (30.9–31.8 either way). This machine ran
    slower all day than on M6c's (the same M6c players were 1.5–3 ms
    slower again).
  - Unchanged: the 15 projects, 0 px from M2c's.
- **M7c landed** (2026-10-25): README's environment and materials (the sun's
  disk, the air, metering, `sunTime`, AgX and bloom, frames between in an
  exported game, ReSTIR and the screen's texture over a moving traced
  picture, a game-made mesh's materials), the engine's ARCHITECTURE.md
  (the headers M2–M7 added), BUILD.md (the frame interpolation's two
  halves) and this plan's status. CLAUDE.md and the Architect's prompt were
  kept current by each milestone (M6a, M6b, M6c, M7b).

## Out of scope

- Windows ray tracing (path-tracing.md D2 stands).
- Caustics, volumetric light shafts through participating media other than
  the atmosphere, subsurface scattering, hair.
- Neural denoisers of our own; skinned meshes and animation.
- An offline renderer: the reference is the still picture, not a product.

## Log

### Status until 2026-11-15

> **Status: built whole, M0–M7 (2026-10-22 … 2026-10-25), on branch
> `photoreal` (from `path-tracing`, neither merged into master); every
> milestone's own entry below says what landed and what it measured. Owed:
> the user's M4 run (`.claude/plans/photoreal-m4.sh`: M0's costs, M4c's
> comparison, M6's city at D7's frame rate) and, by hand, M7b's frame
> interpolation on the M4. Not met where measured: M4a's sharpness within
> 5 % in the glossy scenes (their reflections stay soft); M5's night street
> at half of M4's error (some 20–25 % under, the rest the denoiser's and
> the scaler's); M2a's sky at two of nine points (the model's own error,
> accepted); and frame interpolation, right to 0.2 px, is a loss on the M2
> Pro (MetalFX 16 ms a frame at 1440p).** —
> written 2026-10-22, the day
> `path-tracing.md` closed, on branch `photoreal` (from `path-tracing`, in the
> worktree `../project-engine-path-tracing`, agent port 9091). The user set
> the direction the same day: photoreal, the Apple M4 the target, and
> `path-tracing.md` D1 ("every pixel is path traced") open again, and decided
> D1–D9 the same day (each one's "Decided" line). Nothing is built. File:line references are snapshots of 2026-10-22: grep the symbol.
