# Materials read at a glance

**Status:** active (2026-12-20): M0 to M3 merged into master on 2026-12-20
(GE 1320, module ABI 218) at Sands' user's "master'a birleştir"; M4, the
other models, waits on the user's word.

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
- **M2 Shading by material (2026-12-19; Sands' G120 c, stage 2).** Built,
  but for the light's retune, which is the user's to choose.
  - **What a material is made of, read:** `GltfLoader` reads
    KHR_materials_clearcoat (its factors) and KHR_materials_sheen (its
    colour and roughness), and the extras' `"material"` (a library's name,
    which makes the part's coat its own, none without a clearcoat) and
    `"detail"` (`MeshMaterial::detailKind`, millimetres, strength). A game's
    MeshRenderer says the same (`coat`, -1 the scene's; `coatRoughness`;
    `sheen`; `sheenRoughness`; `detail`, `detailMillimetres`,
    `detailStrength`): SceneSpec, the component, the scene file, the
    Inspector. Module ABI 218 (master took 217 for E123 meanwhile).
  - **The coat** (`CoatWeight`, `CoatRoughness`, `HeldFresnel`): a part's
    own where it says what it is made of; else the scene's, held off what is
    rough itself (`1 - smoothstep(0.5, 0.8, roughness)`); its Fresnel and its
    sun's, Schlick's rise held to `max(1 - roughness, F0)` (Lagarde). The
    Dune Brush's tyres keep no edge line, as the trial of the Problem.
  - **A sheen:** `0.6 * rim * sheenColor * light`, the rim
    `(1 - n.v)^mix(1.5, 4, 1 - sheenRoughness)`: a soft lift at the edge in
    the face's own light, never a line.
  - **Metals:** their Fresnel toward white held by roughness; what they
    reflect drawn toward their up by their roughness and the sky cube
    blurred by 1.5 times it (the square root was tried and blurred a chrome
    too). With a steel's reflectance as a steel's (0.56, not a paint's
    0.26), the board's satin steel reads at a median of 0.36 where it was
    a dark mirror at 0.18, and the chrome stays a mirror.
  - **Glass:** what it reflects at 2.5 times its held Fresnel share over
    what it lets through, its body's colour for what it does not, its
    highlight whole over what it covers.
  - **Micro detail:** a grain (or a brushed one, drawn out along the
    object's X) in the object's frame, laid on the normal by the screen's
    derivatives (Mikkelsen's surface gradient), only where a grain spans
    two to five pixels.
  - **The standing light, measured and not changed:** on the board at
    10:00, `standingFill` 1.8 and `standingShadeAmount` 0.7 (the scene's)
    against 1.4 and 0.5, and 1.2 and 0.4: the painted ball's lit side over
    its shade 5.4, 7.1 and 8.4; the matte plastic's 4.6, 4.8, 4.9. Which,
    if any, is the user's.
  - **Verified** in this worktree's editor with Sands' branch: the board,
    the Dune Brush, its tyre and the Sand Kart at 10:00, 17:18 and
    overcast before and after; the coat view reads the board's paint at
    0.5, its screen at 1 and its rubber and metals at 0; the legacy
    vehicles' tyres lost their edge lines and nothing else of theirs moved
    but their coat on rough parts. Not seen: the path tracer (it reads none
    of it), Cities, a Mac.
- **M3 The vehicles again (2026-12-20; Sands' stage 3, G120 d).** Done.
  The Sand Kart and the Dune Brush's seven parts baked again on Sands'
  library, each in a session of its own (Codex writing each build's
  round), the Dune Brush's set assembled and both placed, passed by the
  user ("evet, ikisini de onaylıyorum"). The engine's side of it:
  - a library changed after a bake has the model checked again against
    it (`Object.MaterialProblems`), so the library could grow a lamp's and
    a screen's glow strength (`"glowStrength"`, the kit's to lay on) and a
    tail lamp without asking eight bakes again;
  - `place_vehicle`'s `Rebake` keeps a piece's several materials and
    `Export` gives them their part's names for the export alone (a copy is
    "<name>.001" in Blender; renaming it in Blender broke the names of a
    material several pieces share).
  - The standing light stays as Sands had it (the user's "A'yi uygula").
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

### 2026-12-19: M2 built

- **Why:** the user's "evet, aşama 2'ye geç".
- **Done:** M2 as its entry says, but the standing light's retune, measured
  and left for the user.
- **Not merged.**

### 2026-12-20: M3 done

- **Why:** the user's "A'yi uygula, aşama 3'e geç", then "evet, ikisini de
  onaylıyorum" for the two vehicles.
- **Done:** M3 as its entry says; engine commits 8cee2aa, 4f73bc6 and
  618e7bc. Not merged.

### 2026-12-20: M0 to M3 merged

- Merged into master at Sands' user's "master'a birleştir", by merge-all,
  with Sands' branch of the same name (GE 1320). Master's E123, which took
  module ABI 217 meanwhile, was merged into the branch first; the ABI is
  218.
