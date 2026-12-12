# Realistic look

**Status:** active (2026-11-30): M1 to M3 are merged into master (engine 1c0d37a5, Sands fa33010a); M5, the sand, is built on `claude/sand-look` (Sands' sand richer, its lee face softer, by the user's word), not merged; M4, the models' textures, waits on their word for credits.

## Problem

The user finds Sands' materials, shading and rendering "pek güzel değil"
(2026-11-30). Looking at its pictures: every model is one grey or white
colour, untextured, all of one roughness, so nothing sits in the desert;
the look is a hybrid of PBR and a half-hearted cel (four bands, a faint
ink, painted meshes and clouds), neither one thing; the evening turns
pink-magenta, the sky's colour, which no grade takes out; and the sand is
flat beyond its ripples. A study (`claude/look-study`, 4749f080;
`look-study-pictures.py`) drew two directions beside today's: rich
realistic (cel, ink and paint off, a warm bounce and grade, a weathered
surface layer) and stylized (two cel bands, a strong ink, a colour ramp).

## Decisions

- D1 (the user, 2026-11-30, "Rich realistic"): the direction is rich
  realistic. Sands' stylizing (cel, ink, painted meshes, the light ramp)
  goes; what is drawn should read as real materials that have stood in a
  desert.
- D4 (the user, 2026-11-30, "cell shading'ten kurtulalım, daha tatlı,
  shine'lı highlight'lı bir material yönüne gidelim"): no cel; the
  materials sweet and glossy, catching highlights. Read as a clear lacquer
  over what stands (M1b), and the dust of D3 kept light, since dust is
  matte.
- D2 (Claude's, to confirm): the engine's stylizing stays the engine's,
  for other games; Sands turns it off in its scene.
- D3 (Claude's, to confirm): what makes a surface lived-in is the
  engine's, one setting of the scene for every mesh (dust settled on what
  faces up, a film of it over all, worn edges, colour and roughness broken
  up over the world), so a model needs no work of its own to sit in the
  desert. A model's own textures (M4) come on top, not instead.

## Milestones

### M1 — Weathering, and Sands' look turned realistic

- The study's `weathered` switch made a scene setting: the environment's
  `weathering` (`color`, `amount`), saved in scene.json, in the
  Environment inspector and `set_light_style`, read by the object program;
  the raster switch gone.
- Sands' scene: cel, ink, painted meshes and clouds and the light ramp
  off; the bounce warm, the occlusion stronger, the haze and the distance
  tint beige, the grade warmer in the highlights; weathering on in its
  sand's colour.
- Verified by: the study's pictures, today against realistic, at 10:30
  and 17:00.
- **Built (2026-11-30, `claude/look-study`):** the environment's
  `weathering` (`color`, `amount` 0 to 2; SceneSpec, SceneParser, the
  Environment inspector, `set_light_style`, the Architect's prompt;
  module ABI 171), the study's raster switch gone. In the object program,
  for a mesh (never the ground or a road): its colour and roughness broken
  up over the world in lumps of a third of a metre and of three, its edges
  worn lighter and smoother where the face bends fast for the metres it
  spans on screen, a film of dust over all and dust settled on what faces
  up; none within 0.8 m of the camera, whole from 2 m, so the hand and its
  tool stay clean. Sands' scene: cel, the light ramp, painted meshes, the
  rim, the ink and painted clouds off; the bounce warm (#D8B48C), the
  shade lighter and cooler, the occlusion 1.0 over 0.4 m, the sky's
  reflection 0.8, the haze and distance tint beige and thinner, the grade
  1.12 contrast with gold highlights and cool shadows, weathering on in its
  dust's colour; its `look` command takes `weathering`,
  `weatheringColor` and `weatheringAmount`. Looked at: camp, vehicles and
  dunes at 10:30 and 17:00 beside today's (`look-study-pictures.py`):
  dust on tops and tyres, the hand clean; the evening still pink (M2).

### M1b — A gloss coat (D4)

- **Built (2026-11-30, `claude/look-study`):** the environment's `coat`
  (`amount` 0 to 1, `roughness` 0.02 to 1; SceneSpec, SceneParser, the
  Environment inspector, `set_light_style`, the Architect's prompt, Sands'
  `look`; module ABI 172): a clear lacquer laid over a mesh's own light,
  which reflects the sky by Fresnel's share (4 % facing the camera, all
  of it at a grazing edge) and the sun's highlight off its own smooth
  surface; none where weathering's dust has settled, nor on the ground or
  a road. Sands: coat 0.9 at roughness 0.12, weathering down to 0.35, the
  fill 1.25 (softer shadows), the sky's reflection 1.0, bloom 0.35, a
  saturation of 1.08. Tried beside it, "candy" (coat 1.0 at 0.07, no
  weathering) differed little and lost the dust. Looked at: vehicles at
  10:30 and the camp into the sun at 16:00, the glove, the spoon and the
  boxes catching sharp highlights and the sky's blue on their sides.
  The user: "güzel, ama çok noktasal fazla yansımalı" (too pinpoint, too
  reflective): Sands' coat is now 0.55 at a roughness of 0.3, the sky's
  reflection 0.75, so the highlights are broad and soft; 0.45 at 0.42
  with 0.6 (a satin) was shown beside it. The user kept the softer one
  ("Yes, keep it").

### M2 — The evening golden, not pink

- Where Sands' evening sky turns pink-magenta (the sky's paint at a low
  sun, or the physical sky through the haze), and a golden evening in its
  place.
- Verified by: camp and dunes at 16:30, 17:30 and 18:30, before and after.
- **Built (2026-11-30, Sands `claude/look-study`):** the scene's sun sets
  at about 17:04 (day 320, latitude 35), so 15:30 to 16:48 were golden
  already; the pink was the sunset itself, the sun 0.6 degrees up, where
  two things met. The low sun took away all of the light's own colour
  (keepColor to 0, D123's), so the reddened sun lit the sand white and the
  sky's blue fill turned it mauve; and the night's grade (blue shadows,
  less saturation, blue-white highlights) began with the sun two degrees
  up. Now the low sun takes half of the light's colour
  (`kLowSunKeepColorGone`), and the night begins with the sun on the
  horizon, whole six under. Looked at: camp, dunes and the west at 16:00
  to 17:12 before and after: at 17:00 the sand is red-orange, not mauve;
  a sunset's pink is left only in the sky over the sun and on crests the
  last light reddens; 17:12 is a blue dusk.

### M3 — Clouds in front of the dunes

- At 17:00 the clouds are drawn over a dune's top (the study's
  `dunes-1700`): what draws them, and the dune's depth kept.
- Verified by: that view, and a dune against the sky at other hours.
- **Built (2026-11-30, Sands `claude/clouds-dunes`):** not the clouds.
  With the raster switches' `clouds` and `mirage` off the patches stayed;
  with Sands' blown sand off (`game_dust {"blown": false}`) they went.
  They were the sand a gust blows off a crest, which since the dust's
  flipbook (Sands' merge 2815e455) shared the dust's system: its lumpy
  picture, lit across, at twice the opacity, so on a crest in the shade it
  read as small bright clouds lying on the dune. The blown sand has a
  system of its own now ("Blown Sand"): soft round puffs as before the
  picture, lit the same all over, at their own opacity, drawn as streaks
  down the wind as long as they are wide. Looked at: the dunes at 17:00
  with a gust of 0.76, before and after: a soft haze streaming off the
  crest in place of the clouds.

### M4 — The models' own textures

- Each model given colour, roughness and normal maps (Tripo's PBR, or
  textures made for it), so metal, paint, rubber and glass read as such.
  Costs a service's credits: asked of the user before any is spent.
- Verified by: each model beside its old self, near and far.

### M5 — The sand

- Glints in the sun, finer detail near, colour by slope and shade, and
  the swept area's stepped edge made smooth.
- Verified by: the feet and dunes views, before and after.
- **Looked at (2026-11-30):** most of what M5 names is there already, and
  set by the user's own tuning. Up close the sand has its grain speckle,
  crisp ripples and pebbles (G40, E54); a grain in thirty glints (glitter
  0.6, its cell 2 cm, under a pixel past a few metres); a swept strip's
  edge is clean, not stepped. What reads flat is the lee face, a solid
  terracotta (shadeColor #A85030 at 0.85, D227, chosen so the shade was not
  the olive brown the user called "çamur gibi"), and the middle distance's
  one orange (patches, streaks and brush strokes off since the user tuned
  the look by hand, G54). A "rich" variant through game_sand (grain 0.12,
  patches 0.25, streaks 0.15, speckle 0.25, glitter 1.5 at 6 %, the shade
  #B0604A at 0.55, ripple highlight 0.45, sheen 0.1) softened the lee face
  toward brown and added faint variety; not made the default, since it
  undoes the user's own choices: shown to them to decide.
- **Built (2026-11-30, Sands `claude/sand-look`):** the user chose it
  ("Yes, make it default"). Sands' sand spec (`SandSpecOf`) and its dry
  speckle take the variant's numbers, each comment saying which earlier
  choice it replaces. Checked: game_sand answers them on a new game, and
  the lee view draws as the variant did (means within 0.3 of 255).

## Acceptance

The user looks at Sands at morning, afternoon, evening and night and finds
it good; no view slower by more than half a millisecond on the RTX 5080
(a weak GPU waits with graphics-quality.md's).

## Log

- 2026-11-30: the study (4749f080), its pictures shown; the user chose
  rich realistic. Plan written.
