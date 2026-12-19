# Materials read at a glance

**Status:** active (2026-12-19): M0 (the material view, Sands' board and
baseline) and M1 (the modelling pipeline's material library and its check)
built on branch `claude/materials-d58391`, not merged; M2, shading by
material, waits on the user's word.

## Problem

Sands' user, of the Dune Brush's tyres after its seven parts went into the
game (2026-12-19): "bu fresnel görünütüsünü hala sevmiyorum. başka nasıl bir
çözüm bulabiliriz. shader filan mı değiştirmek lazım", and then the goal:
"ben araç lastiğinin lastik gibi gözükmesini, metal kısımların metal,
plastik kısımların plastik, cam kısımların cam gibi gözükmesini istiyorum".
The look stays stylised (a computer-animated film's), not photoreal: what
is wanted is each material readable at a glance.

What stands in the way, found that day:

- **The scene's coat is on everything.** `EnvironmentSpec`'s coat
  (realistic-look.md M1b) mixes every mesh toward the reflected sky by
  Schlick's Fresnel, `edge^5`, whatever the mesh is made of: rubber gets the
  lacquer a painted panel has. Its share at a grazing edge is not held back
  by its roughness, as `FillReflectance`'s is (Lagarde). With Sands' coat at
  0.15 and 0.8 rough, the lines along a tyre's grooves went away only with
  the coat at 0.
- **Taking the coat off rough parts is not enough.** A trial that scaled
  the coat by `1 - smoothstep(0.5, 0.8, roughness)` and held its edge to
  `max(1 - coatRoughness, 0.04)` took the tyres' lines away, and the whole
  vehicle still read as one satin plastic: steel hubs as grey plastic, the
  cab's glass as a flat pink sheet, a white hood as plastic.
- **Models carry free numbers.** Each part's roughness and metallic are
  written by hand in its build (Codex's work order): a tyre 0.46 rough
  because its order asked for "satin", a steel 0.55 metallic, which is
  neither a metal nor not. The material view (M0) reads the Dune Brush's
  hubs at metallic 0.5 to 0.6 and the Sand Kart's body at 0.3 roughness.
- **The loader drops what a model says of itself.** `GltfLoader.cpp` skips
  `KHR_materials_clearcoat`, `KHR_materials_sheen` and
  `KHR_materials_specular` (the Dune Brush's screens carry the last); it
  reads transmission and IOR. There is no detail normal (a material's
  micro texture).
- **What there is to build on:** the sky cube with the world's ground in it
  (graphics-quality.md M3) for what a metal and a glass reflect; the light
  ramp and the stylised fills (Sands E44 to E66) that a material must still
  read under.

## Decisions

- **D1 Materials, not numbers (Sands' user, 2026-12-19: "evet, yeni alan aç
  ve malzeme tahtasıyla başla", approving the stages below).** A model's
  part names a material from a library (rubber, painted metal, bare steel,
  chrome, hard plastic, soft rubber, glass, screen, ...), each with its
  base colour's range, metallic exactly 0 or 1, its roughness, whether it
  is coated, and its micro detail; the engine draws each by what it is.
  One stage at a time, each shown to the user before the next.
- **D2 Measured on a board first.** A row of samples on Sands' test ground
  beside its vehicles, and a view of each surface's numbers as colours, so
  every later change is judged on the same balls and the same vehicles at
  the same hours, by numbers and then pictures.
- **D3 Stylised stays.** The light ramp, the painted sky and the fills stay
  the game's; each material is made to read under them, not under a
  photograph's light.

## Milestones

- **M0 The material view and the board (2026-12-19; Sands' G120 a).**
  - `set_raster_debug`'s `materialView` (`RasterDebug.h`,
    `GameHostCommands.cpp`): `metallic`, `roughness`, `transmission` or
    `coat`, each in eleven steps of colour a tenth apart (0 black, 0.1
    purple, 0.2 blue, 0.3 sky, 0.4 teal, 0.5 green, 0.6 lime, 0.7 yellow,
    0.8 orange, 0.9 red, 1 white), or `channels` (red the metallic, green
    the roughness, blue the coat); `off` the picture.
  - The object program (`SceneRenderer.cpp`, `MaterialViewStep`) writes the
    number it lights with, a part's numbers times its maps and the scene's
    coat where it falls, shaded a little by how a face turns from the
    camera; a pane is shown whole. The last pass (`SceneRendererPost.cpp`,
    `u_shownAsIs`) shows it with no curve and no look, and the frame leaves
    out its occlusion, contact shadows, bloom, shimmer, mirage, grain and
    ink meanwhile, so a pixel's colour is the number's.
  - Verified in this worktree's editor (GE 1318) with Sands' branch of the
    same name: the board's eight balls read at their numbers in each view
    (the tyre 0.85 red, the paint 0.35 teal, steel and plastic 0.45 green,
    chrome and glass purple, the screen 0.3 sky; metals 253 in red of
    `channels`, every coat 0.15, 38 in blue); the Dune Brush and the Sand
    Kart read off the screen (a cab's side 0.5 rough and not metal, the
    roller's ends 0.6 metallic, its tyres 0.9; the Sand Kart's body 0.3,
    its tyres 0.8). Baseline pictures at 10:00, 17:18 and under an
    overcast sky are Sands' (its G120 a).
- **M1 The material library in the modelling pipeline (2026-12-19; Sands'
  G120 b, stage 1).** Built.
  - **The library is the project's** (`modelling.json`'s `"materials"`, a
    JSON file; `project.MaterialsPath`): named materials, each with its
    metallic (0 or 1), its roughness's range, its base colour's linear
    luminance, its coat, sheen and see-through (null or their weights),
    its glow (none, required, allowed), the material its wear shows (paint
    shows bare steel) and its micro detail; and the tolerance it is read
    with. `materials.Library` refuses a half metal, a range reversed or
    chips of nothing.
  - **The check** (`tools/modelling/materials.py`, Pillow alone): each
    glTF material names one in its extras; its metal and roughness, the
    factor times the ORM map where its own triangles lie (their corners and
    middles, at most 4,000 triangles), and its colour map's luminance are
    the material's for 95 % (90 % for the colour, dust and decals on the
    rest); its `KHR_materials_clearcoat`, `_sheen` (glTF's sheen has no
    weight: the most of its colour) and `_transmission` as the library
    says; its emissive as its glow. `runners.RunScript` reads every bake and
    optimize so (`numbers["materials"]`) and `Object.Judge` refuses what it
    found, and a bake judged against a library changed since; no step's
    fingerprint changed, so nothing made before went stale.
  - **Kept through the place:** `place_vehicle.py`, `place_tool.py` and
    `assemble.py` write extras; a piece a vehicle's rig bakes to maps of
    its own (`Rebake`) holds every slot to the first while baking (a bake
    writes each material's active image, and the others' were the set it
    read, which baked black) and gives each its own material back with the
    new maps.
  - **The project's half** is Sands' (its G120 b): its library of
    eighteen materials, its kit's `library.py` (paint held to a material,
    a bake that gives each its own glTF material, tag, export), and its
    Codex work orders, which name materials, never numbers.
  - **Verified:** `test_pipeline.py`'s `MaterialTests` (a library refused
    for each fault; a model of the library's materials passed and read;
    each fault refused: no name, an unknown one, a half metal, roughness
    and luminance out of range, a coat missing, a wrong weight or one the
    library does not give, a sheen's weight, no see-through, a glow where
    none is let or none where one is asked; chips allowed; Judge refusing
    a bake off it and one of another library); the whole suite passes. In
    Blender 5.3, a scratch build by Sands' `library.py` (painted metal,
    rubber, bare steel and a hand-made glass) baked at 256 and passed the
    check (metal 1.0 and 0.0, roughness 0.41, 0.38, 0.82 in the middle;
    clearcoat 0.5 at 0.15, sheen 0.35, transmission 0.9), and again after
    `place_vehicle.Rebake`. Every model the Dune Brush and the Sand Kart
    are drawn with today is refused: no material names one.
- **M2 Shading by material (Sands' stage 2).** In the object program:
  - glTF's clearcoat per material in place of the scene's one coat;
  - a soft sheen for rubber;
  - Fresnel held by roughness everywhere;
  - metals reflecting the sky cube and the ground in their own colour;
  - glass reflecting strongly at its edge and seen through where it faces
    the camera;
  - detail normals from the library;
  - the stylised light's numbers (`standingShade*`, `standingFill`,
    `skyReflection`) retuned so they do not flatten the materials.
  Judged on M0's board and vehicles, at the same hours.
- **M3 The vehicles again (Sands' stage 3).** The Sand Kart and the Dune
  Brush baked again with the library and placed; passed by the user on the
  board and in the game.
- **M4 The other models (Sands' stage 4)**, each in a session of its own.

## Acceptance

- Each of the board's materials reads as what it is at 10:00, at 17:18 and
  under an overcast sky, in the user's eyes, and its numbers read back
  through the material view as the library's.
- Nothing in the engine names Sands; Cities compiles; the docs are true.
- A frame with the material view off is drawn as before.

## Log

### 2026-12-19: the plan, and M0 built

- **Why:** the user's words in the Problem; the stages approved with "evet,
  yeni alan aç ve malzeme tahtasıyla başla".
- **Done:** M0 as its entry says, on branch `claude/materials-d58391`;
  Sands' board and baseline on its branch of the same name.
- **Not merged.** M1 waits on the user's word.

### 2026-12-19: M1 built

- **Why:** the user's "evet, aşama 1'e geç".
- **Done:** M1 as its entry says; Sands' library, kit helper and work
  order on its branch of the same name.
- **Not merged.** M2 waits on the user's word.
