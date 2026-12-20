# The modelling pipeline

The engine's (`.claude/plans/modelling-pipeline.md`), made in Sands
(its plan D244, G82), where the `prop-modelle` skill
(`.claude/skills/prop-modelle/` in project-sands) is how an object is
walked through it.

AnyMachine's method (github.com/apekshik/anymachine, `PIPELINE.md` part 2)
as steps with gates, one object at a time. An object is a folder beside
its build script, `<the project's objects>/<name>/`, and its state file
there, `object.json`.

## A project

A project keeps its objects, pictures, drafts, breakdowns and models
where it likes; `modelling.json` at its root says where, with its style
paragraph, its palette, its build kit, its drawing tool, its
character tool and the programs a recipe's methods run on
(`"interpreters"`, "A recipe" below; every key and its default:
`project.py`). The commands work in the project given
with `--project <folder>`, else `$MODELLING_PROJECT`, else the nearest
folder up from the working one with a `modelling.json`. Only that
folder's objects are read: another worktree of the same repository is a
project of its own, and an object made there is seen here once its
branch is merged (modelling-pipeline.md D9). The pipeline's own
tools sit beside it: `review-sheet.py` (the review, and the measure's
view finding), `assemble.py` (a set's parts as one model, in
Blender: the Blender half of the node type `assemble`), and the place
steps of the kinds that need one,
`place_vehicle.py` and `place_tool.py` (in Blender).

A project may have more than one modelling (the editor's Modelling
nodes, project-flow.md D18): `modelling.json`'s `"nodes"` names the
others, each `{"name": "Vehicles"}` and, if it wants, its own
`"objects"`, `"images"`, `"drafts"`, `"concepts"`, `"style"` and
`"palette"`. A node's folders are `modelling/<id>/objects` and the rest
unless it says them, its style and palette the project's unless it says
its own; its models go to the project's `"models"`, and its kit, drawing
tool and kinds are the project's. `--node <id>` runs any command in it
(`pipeline.py --node vehicles list`), `nodes --json` lists them (with
`--objects`, each one's objects as `list --json` gives them), and
`new-node <id> --name <name>` makes one, its folders with it.

An object has a kind, given when it is made (`new --kind`, the editor's
`new_model`'s `kind`): `prop` unless said, `vehicle`, `building`, `tool`
or `character` (Sands' D249, G88). A vehicle's model is named
`vehicle-<slug>` and placed as its parts ("A vehicle placed", below); a
hand tool's `tool-<slug>`, turned into the frame the game holds it by ("A
hand tool placed"); a character's `character-<slug>`, made of the model
it was rigged and animated as ("A character placed"); a prop and a
building are copied as they are.
`modelling.json`'s `"kinds"` may give a kind what it starts with: its
brief's headings (`"brief"`, a file of the project's in place of
`templates/brief.md`), its ideas' `"style"` and `"light"` and any other
of the template's words (`"look"`, under what the object's own
`"look"` says), its model's name (`"asset"`, `{slug}` filled in) and its
maps' size (`"texture"`), and how `place_model` puts it in a scene
(`"place"`: `"loose"`, a set's parts at the top of the scene each named
after it, `"<name> <Part>"`, and not children of one object; `"layer"`,
the collider layer of what it makes; `"body"`, `mesh` or `convexHull`,
a Collider of its own model's shape on each model put, so that it is met
as it is drawn; `"wallLayer"`, the collider layer of the box a wall
stands as, `"layer"` unless said). Sands gives its vehicles the
vehicles' language and a brief that asks their rung on the ladder and
their way of taking sand, and its buildings the campus's style, placed
loose, since the game takes only the scene's top objects as walls and
sites (its G88 c), each part its own triangles on its `Buildings` layer
and each wall's box on `Footprints`, which its rules read and nothing
meets (its G87 m5).
An object made before kinds is said one again by `pipeline.py kind
<name> <kind>`, which turns nothing stale. `pipeline.py wall <name>
on` marks a model that stands as a wall: wherever `place_model` puts it,
it makes beside it `"<its object> Wall"`, a box Collider its size
(long, deep and high, about its middle, its foot on the model's), turned
with it.

| Kind | Its model | Its place step | What object.json adds |
|---|---|---|---|
| `prop` | `prop-<slug>.glb` | copies the optimized model; a set places its parts | |
| `vehicle` | `vehicle-<model>-body.glb` and its parts | `place_vehicle.py`: the parts the game's rig draws and `vehicle-<model>.rig.json` | `"rig"`, `"wheels"` |
| `building` | as a prop's | as a prop's; `place_model` puts it loose, each part with its body and its walls' boxes (its kind's `"place"`) | `"wall"` on a part |
| `tool` | `tool-<slug>.glb` | `place_tool.py`: turned as the game holds it, and `tool-<slug>.hold.json` | `"hold"` |
| `character` | `character-<slug>.glb` | the project's character tool, of the model the project's rig made of the optimized model | `"character"` |

Every kind passes through every step; `test_pipeline.py`'s
`test_each_kind_goes_from_its_brief_to_its_place` walks one of each to
its place step (Sands' G88 f).

| Step | What it makes | Passes on |
|---|---|---|
| brief | the design, written with the user by question and answer (`brief.md`, by hand from `templates/brief.md`) | the user's words |
| ideas | candidate looks drawn from the brief at 1K, four at a time (`ideas/idea-NN.jpg`, laid as `ideas.jpg`) | the user's pick of one |
| look | the picked idea copied as the look (`look-crop.jpg`) | its numbers: an idea was picked |
| split | nothing: one model, or a set of parts each cut from the look (below, "Sets") | the user's choice, `one` or `parts` |
| sheet | the eight-view sheet ("The sheet's views", below), one Nano Banana edit of the look at 4K | the user's words |
| closeups | each close-up an edit of its own cut of the sheet at 1K, laid as one sheet | the user's words |
| breakdown | the parts breakdown, measured off the sheets (by hand, `{concepts}/<slug>-parts.md`); the step was named `parts` until 2026-12-12, and an older object.json and the command line's `parts` are read as it | the user's words |
| build | the build script without the bake and with no triangle budget: a quick check; with a `recipe.json`, its nodes' parts applied to its base ("A recipe", below) | its numbers: box, n-gons (its triangles told, not judged) |
| measure | the build's model's outlines over the sheet's orthographic views, the elevations and the plans (`measure.py`) | its numbers: no band off by more than `outline_mm` |
| bake | the build again with no budget, the wear baked to colour, normal, ORM, exported | its numbers and its maps |
| review | the baked model beside the sheet and each close-up (`review-sheet.py`) | the user's words |
| match | a set's part brought to its set's joints ("A set's joints", below): the build script again with `--match <the joints as JSON>` and the bake, at full detail, into `{drafts}/match/`, and `match.jpg`, the part as drawn beside it as matched (`review-sheet.py --against`); passed as built (`--choice none`) by a part that meets them as it is; a set's is its parts'; one model alone has nothing to match and passes it as it is | its numbers first (the joints it reports within the object's tolerance, n-gons, maps), then the user's words |
| optimize | the last thing done to the model: the build script again with `--budget <the object's budget>` (and `--match`, for a part matched to its set's joints) and the bake, its maps baked from the full model, the model the game draws ("The budget", below), and `optimize.jpg`, the full model beside the cut one (`review-sheet.py --against`); a set's is its parts', a recipe's takes its bake as it is | its numbers first (triangles within the budget, box, n-gons, maps), then the user's words |
| place | the optimized model copied into the project's models, finished: putting it in the scene is the AI's, in the chat (`place_model`; the engine's D64) | the user's words |

### The budget

Optimization is the last thing done to a model (Sands' user, 2026-12-18:
"point optimizasyonu her şeyden sonra olacak, bunu pipeline'a da
kaydedelim"; of where, after the review and before the place; and of
whether the cut model is shown: "Evet, optimize'ı ayrıca onaylayayım").
The build has no triangle budget (2026-12-17: "bütçe başta her zaman
sınırsız olmalı"), and neither has anything after it until the optimize:
the model is built, measured, baked and reviewed at full detail. The
optimize runs the same build script with `--budget N`, `object.json`'s
`"budget"`, and the bake, into `{drafts}/optimize/`: the model the game
draws, its maps baked from the full model, judged by that budget, its box
and faces. A run inside its limits lays the full model's renders beside
the cut one's (`optimize.jpg`) and waits for the user's words; one off
them fails and cannot be approved. The place step puts the optimized
model into the game; a character is rigged from it. A build script reads
`--budget` (absent at the build and the bake: no cap) and, given one,
makes the model within it, fewer segments where they do not show and
detail moved to the bake.

A set's parts are each cut, and shown, by their own optimize; the set's
is run, not approved, and passes when every part's has. A recipe's game
mesh is its bake's: its optimize takes the bake as it is.

What an older object keeps, so that nothing turns stale by the move:

- **Built before the optimize step** (before 2026-12-17): it was built
  within its budget; its optimize is passed as history and watches
  nothing, its bake is the game's model, until it is built again.
- **Optimized straight after its build** (2026-12-17 to 2026-12-18): its
  measure read the optimized model and its bake was made at the budget.
  It keeps that order (`OptimizedFirst`): its measure, bake, review and
  optimize stay passed, its bake is the game's model, and its optimize
  cannot be run again; its next build sets its optimize pending and takes
  the new order, its measure, bake and review done again at full detail.

A step that passed on a file it no longer reads (the order moved under
it) is stale, told so: "it passed on ..., which it reads no more".

- A step runs or passes only when every step before it has passed and is
  fresh. A step is fresh while the files it read and wrote are as they
  were when it passed (their SHA-1s are kept), so an edit or a run again
  makes it and every step after it stale by itself. A draft that is
  not there at all (git keeps no drafts, so another worktree of the
  branch has none) makes its step *absent*, a green ring in the
  modelling panel, not stale: copy `images/props/drafts/<slug>/` in from the
  worktree that made it.
- An approval is the user's: pressed in the editor's modelling panel it
  needs no words (the user, 2026-12-04, "approve için yazı yazmak mecbur
  olmasın"), kept as `"via": "panel"` with any words they add (`"app"` in
  the records of the browser app before M4 e); told in chat, Claude records it
  with their own words (`approve --words`). A rejection keeps what to
  mend, open until the step passes again. Never approve for the user.
- The three drawing steps (ideas, sheet, closeups) cost money and refuse
  without `--spend`.
- The design steps came last (G82 i): an object whose look passed before
  them (the air tanks, the toolbox) has its brief and ideas passed as
  history, so nothing after them turns stale. More ideas drawn after a
  pick (`run <name> ideas --spend [--count N] [--from idea-NN]`) ask for
  a pick again; the picked idea drawn again makes the look stale.
- Each run's output is a log in the object's drafts (`logs/<step>-NN.log`).

```
python -I ghost-engine-source/tools/modelling/pipeline.py list
python -I ghost-engine-source/tools/modelling/pipeline.py list --json                # as the editor's panel reads it
python -I ghost-engine-source/tools/modelling/pipeline.py detail toolbox             # all the editor's panel shows
python -I ghost-engine-source/tools/modelling/pipeline.py grid toolbox               # the sheet's centimetre grid, as the panel draws it
python -I ghost-engine-source/tools/modelling/pipeline.py new toolbox --title "the toolbox" --slug toolbox \
    --asset prop-toolbox --size 0.6 0.3 0.35 --budget 3000
python -I ghost-engine-source/tools/modelling/pipeline.py new tool_chest --title "the tool chest" --size 0.6 0.4 0.4 \
    --budget 2500 --panel --json                                                       # slug and asset from the name, as the panel makes one
python -I ghost-engine-source/tools/modelling/pipeline.py new dune_brush --title "the Dune Brush" --kind vehicle \
    --size 3.4 6.2 3.1 --budget 20000 --panel                                          # vehicle-dune-brush, the vehicles' brief and style
python -I ghost-engine-source/tools/modelling/pipeline.py kind field_office_campus building   # an object made before kinds, said again
python -I ghost-engine-source/tools/modelling/pipeline.py wall field_office_campus_archive on  # a box its size beside it where it is placed
python -I ghost-engine-source/tools/modelling/pipeline.py status toolbox
python -I ghost-engine-source/tools/modelling/pipeline.py approve cone brief --via panel   # a panel press: no word needed
python -I ghost-engine-source/tools/modelling/pipeline.py approve cone brief --words "tamam"
python -I ghost-engine-source/tools/modelling/pipeline.py prompt cone ideas          # from object.json's "look"
python -I ghost-engine-source/tools/modelling/pipeline.py run cone ideas --spend     # four at 1K
python -I ghost-engine-source/tools/modelling/pipeline.py approve cone ideas --choice idea-03 --words "üçüncüsü"
python -I ghost-engine-source/tools/modelling/pipeline.py run cone look              # the pick copied, free
python -I ghost-engine-source/tools/modelling/pipeline.py prompt toolbox sheet       # from object.json's "look"
python -I ghost-engine-source/tools/modelling/pipeline.py run toolbox sheet --spend
python -I ghost-engine-source/tools/modelling/pipeline.py views toolbox              # the sheet's views, for cuts, and their sizes held together
python -I ghost-engine-source/tools/modelling/pipeline.py approve toolbox sheet --words "onaylıyorum"
python -I ghost-engine-source/tools/modelling/pipeline.py reject toolbox review --note "başlık aynı değil"
python -I ghost-engine-source/tools/modelling/pipeline.py file toolbox sheet_full "{drafts}/turn-02.jpg"
python -I ghost-engine-source/tools/modelling/pipeline.py recipe head                # its recipe's graph, each node fresh or not
python -I ghost-engine-source/tools/modelling/pipeline.py types                      # the node types, the engine's and the project's own
python -I ghost-engine-source/tools/modelling/pipeline.py combine head               # its graph run outside the build step
python -I ghost-engine-source/tools/modelling/pipeline.py combine head --node tube   # one node of its recipe, and what it reads
python -I ghost-engine-source/tools/modelling/pipeline.py recipe head adopt          # the places moved in its .blend, into the recipe
python -I ghost-engine-source/tools/modelling/pipeline.py recipe head move --steps --places '{"measure": [64, 32]}'  # a box of its step map, in steps-map.json
python -I ghost-engine-source/tools/modelling/pipeline.py objects-map --id new --at 416 160   # a box of the objects' map, in objects-map.json
python -I ghost-engine-source/tools/modelling/test_pipeline.py                      # the rules, no Blender
```

`--everywhere`, which read every worktree of the repository until D9, is
still taken from a caller written before and changes nothing (on `new`
and `part` it is `--panel`'s old name); `detail` and `grid` lost `--here`.

`object.json`'s `"look"` fills the prompt templates (`templates/`): the
subject, its description, its joints, its size, which way its front
faces, its colours, its wear and its scale. The close-ups' spec,
`<images>/close/closeups.json`, lists each panel: its id, its cut in the
4K sheet's pixels, its aspect and its prompt (under the object's
`prompts/`); `prompt <name> closeups` writes each prompt from the template
and the panel's own `shows`, `draw`, `seen` and `rules`.

## In the editor

The editor runs this pipeline on the project it has open
(`EditorUIProjectSceneModelling.cpp`, `.claude/plans/modelling-pipeline.md`
M2), so its commands reach agents through the agent server and the
ghost-engine MCP tools like any other:

| Command | What it does |
|---|---|
| `list_models` | every object, its next step and every step's condition, gate and whether its outputs are made (`pipeline.py list --json`) |
| `new_modelling_node` | a new Modelling node, by its name (`new-node`); every command of this table takes `node`, the node the Modelling workspace shows when left out (`--node`) |
| `get_model` | one object, as `status --json` reads it |
| `approve_model_step` | a step the user passes, on their own words for it, never empty (`approve --via editor`); the panel's press needs none (`--via panel`) |
| `note_model_step` | what to mend (`reject`) |
| `run_model_step` | a free step, or a drawing one with `spend` on the user's go-ahead (`run`) |
| `new_model` | a new object: its name, title, size in metres, triangle budget and kind (prop unless said); its slug and asset from the name and kind (`new --panel`), as the panel's + New makes it |
| `new_model_part` | a new part of a set: the set, the part's name, title, its cut of the set's look in pixels, size and budget (`part --cut --panel`), as a box dragged over the set's look makes it |
| `place_model` | the place step, then the model made in the open scene as `create_object` makes it (one undo step), at a position or beside an object, turned; a set as its parts where its assembly puts them (a part's `turn` one number about up or three about x, y and z, and a `"mirror": "x"` twin stood mirrored, its scale's x negative), under one object or with `loose` at the top of the scene each named after it (`parts` true puts them without running its place step); a model marked a wall gets a box Collider its size beside it, on `layer` (both default from its kind's `place` in `modelling.json`) |
| `open_modelling_app` | the modelling panel opened, as `show_modelling_panel` with `show: true`; the name of the browser app's command, kept since M4 e removed the app (its `port`, `host` and `open` are no longer used) |
| `view_model` | a model shown to be looked at, never saved, on the model stage: a scene of the editor's own (a grey floor, a plain sun and sky) drawn in the Scene view in the game's place, so the game's world, selection and Scene camera stay as they were (modelling-pipeline.md D8); the object's bake, or a `model` GLB with its `size`; at the stage's middle or a position; the stage's camera put on it, its focus and distance answered; `shown: false` takes it and the stage away |
| `set_scene_overlay` | the editor's grid, gizmos and outlines over the world hidden or shown, for a clean picture |
| `show_modelling_panel` | the modelling panel opened or shut, as the top bar's cube and Cmd+Shift+O (Ctrl+Shift+O) do; `object` and `step` choose what it shows; `picture` opens one of the step's pictures over the viewport (`""` closes it), `grid`, `review` (wipe, blend, sheet, model) and `wipe` (0 to 1) set how the sheet and review are drawn; `graph`, `graphCard`, `group` and `groupOpen` show an object's build graph, a node's card and a group open or shut (below) |

The modelling panel (M4, which took the browser app's place) stands in the Scene
view's right column where the Hierarchy and the Inspector are, its left
edge dragged to widen it. Its upper card lists the open project's own
objects (its folder's, no other worktree's: D9), a set's parts under it,
each with its steps as dots (green passed, amber stale, red failed or to
mend, grey waiting, a green ring passed where the drafts are not) and its
next step; a click chooses one. Its lower card is the chosen
object: its steps as buttons, and the step shown with its condition and
why, how it passed and on whose words, its numbers, its notes, the step's
own view and the object's log. The view is the step's text (the brief and
parts with their headings, lists, tables and code) and its pictures: the
ideas, a look with its parts' boxes, the sheet with its centimetre grid
(`pipeline.py grid`), the close-ups, the measure's overlay and table, the
review's wipe, blend, sheet and model. A picture is read on a thread,
made no larger than 2048 on its longest side for the card, and opens over
the viewport at 4096 when clicked; one not drawn for fifteen seconds is
let go. It reads `pipeline.py list --json` every ten seconds and
`detail <name>` every five while it is open (about 1 s each on Sands'
seventeen objects, on threads of their own), and `get_state`'s
`editor.modelling` says what it read and drew. The list is read while the
project's map is shown too (the engine's `.claude/plans/project-flow.md`):
its Modelling node counts the objects and those whose next step the user
passes and is made, which wait on the user.

Each object's node on the objects' map shows its model as it is now
(M6): the game's (its optimize's), else the last one its bake wrote, else the one placed in the game
(`list`'s `model`), drawn by the editor in the model stage's light from
a little to its right and above, and its look until there is one. A
model is drawn once a version, one object every 0.3 s while the objects'
map is open and the game is not running, each whole in one frame on a
stage of its own, into a PNG of the editor's own data folder
(`model-view/renders/<project>-<hash>/<object>-<version>.png`, never the
project's); a newer version takes the older's place, and `get_state`'s
`editor.modelling.renders` counts them.

The lower card takes the user's word (M4 c): under a step on their yes, a
field for a word and Approve (or Pick this on each idea), and a field for
what to mend with Fix with a note; Run on a step that costs nothing, its
button counting seconds while it runs and the object's other buttons
resting meanwhile. A drawing step has no Run: it costs money, and Claude
runs it once the user says so in chat. + New, a node of the objects'
map (project-flow.md M6 a), opens a new object's form; a box dragged over a set's passed look opens a new
part's, with its cut. A set's steps from its breakdown to place show its assembly.
Each press runs its command's own function on a thread, via `panel`, is
logged as `[Command] <name> (panel)`,
and `get_state`'s `editor.modelling.presses` lists them with their answers.

The build, bake and place steps show their model on the model stage beside
the panel (M4 d, D8), by `view_model` with the model's file from the open
project's folder: a scene of the editor's own,
drawn in the Scene view in the game's place, never saved, turned with the
stage's own camera, put on it once for a new object and moved so it stands
in the middle of what the panel leaves. The game, its objects and its
Scene camera come back as they were when another step, object or form is
shown or the panel shuts; `get_state`'s `editor.modelling.view` says what
is shown. The place step puts nothing in the game's scene since the
engine's D64: its card has no "Place it in the scene", and the AI does it
in the chat (`place_model`).

An object built by a recipe has its build's graph (the engine's
`.claude/plans/combined-modelling.md` G3, D15): a double click on its
build step's box (D57) shows it in the step map's place
(`show_modelling_panel` `graph: true`), read only, from `pipeline.py
recipe <name> --json` read every five seconds while it is shown. A box
for each of the recipe's nodes with its id, its type and its state as
`recipe` tells it (`new`, `fresh`, `stale`, `kept`, `set`, `missing`, and
`refused` for the node the last session refused at, red, the refusal at
the card's top left), its inputs on its left (each a wire carries, and a setting
only when one does) and its outputs on its right, the model's node
marked; a wire for each `in`, from an output's dot to an input's,
coloured by its kind and dashed into a setting, a legend of the kinds
at the card's bottom right, left of its buttons. The boxes stand by the wires: each to the right of what it
reads, as late as what reads it lets it, a column a depth, the columns
ordered to cross few wires. Every box is as wide as the widest, and
every box's corner stands on the map's grid, 16 units a cell (a unit a
point at the boxes' own size), which the ground's dots are; a box is a
whole number of cells across and down, as tall as the cells that hold
what it shows, the same number at every zoom (each box's `cells` in
`layout.graph`): a column a box's width and three cells from the one
before, a box a cell under the one above. The boxes are as
large as lets the whole map stand in its area, down and across, up to a
quarter over their own size, so nothing of it is cut. That size is zoom 1, and the map is zoomed
from 0.4 to 4 of it: by the wheel over it, a step of 1.25 a notch about
the point under the pointer, by the `-` and `+` at the card's bottom
right with the percent between them (a press on it goes back to 1), and by
`show_modelling_panel`'s `graphZoom`. The grid's dots are zoomed and
moved with the boxes: a cell's points while they stand twenty points
apart or more, fading as they near ten, where every second one is all
that is left. The map is moved by a drag of the right or the middle
button begun on it, at any size, or by `graphAt` (`[across, down]`, 0 to 1: the point of
the boxes to stand at the map's middle), until a strip of the boxes 48
points wide is all that is left in it; `graphZoom` 1 with no `graphAt`
(the percent's press) puts the whole graph back in the map's middle.
The boxes are cut by the card alone: zoomed or moved they go on under
the bottom right's row (the legend, `tidy`, the zoom) and what the top
left holds, to the card's edges, each of the two on the card's colour so
its words stay read, and a box under either takes no press there
(`layout.graph`'s `heading`, `legendRect` and `zoomRect`). The graph has
no title of its own: the top bar's path names the object, and the top
left holds only an open group's `shut` and a refusal. At zoom 1,
unmoved, the whole graph stands between the two.
A graph shown anew starts at 1. A box dragged puts its node where it is
let go (`move_graph_node`: `graphNode` and `at`, its box's corner in
the map's units, points at the boxes' own size from the laid-out
graph's corner, taken to the grid's nearest point, as a place the
file holds is); a node so placed stands there whatever its column,
the others where the layout puts them, and `tidy`, left of the zoom's
buttons at the card's bottom right while a node is so placed,
(`auto` true) gives every one back to the layout. A drag of the left
button begun on the map outside the boxes draws a rectangle, and the
boxes it touches are chosen together (with Shift, added to those chosen
before; a Shift click on a box puts it among them or takes it out; a
click on the map or Escape chooses none; `show_modelling_panel`'s
`graphSelected`, `layout.graph`'s `selected` and each box's). A chosen
box's drag moves every chosen one as far, written at once
(`move_graph_node`'s `places`, each node's id and its `[across, down]`:
all of them, or none when one cannot be). A press let go
without a drag is still the box's click. A group is one box drawn as a stack; its
open (`group`) lays its inner nodes out in its place, marked down their
left edge, and its `shut` at the card's top left (`groupOpen: false`) folds them again.
A node that makes something to look at shows it in its box, under its
name and over its ports: a mesh as the session rendered it, an image
(a sheet, a measure's overlay) itself, small; a place, values or a
solid alone has none, and a group shows its first output's.
A click on a box opens its card beside it (`graphCard`): what is wired
and set, its note, a group's inner nodes, what its last run told and
wrote, and its log's last forty lines. Escape shuts the card, then the
graph. The top bar's path ends `<object> / build` while the graph is
shown, the name of the node entered (the engine's D55), and the object
goes back to its steps' map (`flow.bar.buttons.object`).
The node's map of its objects is drawn as a graph too (the engine's D45):
a box each object that is no set's part, and + New. Where the user
put them is kept in `objects-map.json` in the objects' folder, told by
`list --json` as `map` and moved by `objects-map` (`--id <box> --at`,
`--places`, `--auto`), as `recipe <obj> move` moves a recipe's nodes.
An object's step map is drawn as its build's graph is (the engine's
combined-modelling.md D43): `detail`'s `steps_graph` (`combine.StepsGraph`)
tells each step but the breakdown, what it makes (`makes`, each file's port
and kind: values, image or mesh) and what it reads of another step's
(`reads`, the port, the step it comes from and the kind; the build reads
the breakdown's too), and `at`, where a box was put. `recipe <obj> move
--steps` moves its boxes as `move` does a recipe's, into the object's
`steps-map.json`; the breakdown is refused, since it has no box.
A set's build is a graph too ("A set's recipe", below; the engine's
combined-modelling.md D37, D38), and its step map is the two rows every
object has: its build's node says how many of its parts are built and
opens the graph, and its build's and bake's cards list each part's steps
as a row of dots with the step it is at. In the graph a part is a box:
its model's picture (its look until it has one), the step it is at, its
steps as dots, and its two outputs, the checked and the baked model. A
part is not opened in its set's graph (the engine's D60): its box's
double click enters the part, into its steps (the engine's D62), where
a part whose build is a recipe of its own opens that recipe from its
build's box, as any object does. The part's card says where its work
stands and has no buttons since the engine's D44. `recipe <set> --json
--inside <part's node>,...` still tells a part's recipe under its
`graph`, which the editor no longer asks for.

Nothing there edits the recipe or runs a node. `get_state`'s
`editor.modelling.layout.level` is `graph` while it is shown, and
`layout.graph` holds each box (its id, type, kind, state, rect, ports and
where they stand, its `at` in the map's units and whether it was
`placed` there, and its `picture`: the file, its square, what it is
of and whether it is drawn yet), each wire, the groups open, the card and its
rectangle, the scale, its `zoom`, how far it is moved from the map's middle (`pan`) and the
point of the boxes at the map's middle (`at`), and the texts cut and
boxes overlapping (0 and 0 when it reads whole). Asked for before the object's detail is read,
the graph is not shown on a guess: the command answers that it is asked
for (`layout.graph.asked` true, the level still `object`), and the
detail, once read, shows it when it names a recipe and lets it go when
it names none. `recipe --json` gives it what it draws: each inner
node's wires, settings, ports in their order and last log, each group's
outputs as the inner outputs they are (`exposes`), every plain wire
(`plain_wires`), each node's `picture` (its path, a version that
changes with the file, and `of`: `mesh` or `image`), the model's plain
node, and the last session's refusal
with the node it was building (`refused`); `detail` says whether an
object has a recipe (`recipe`).

The breakdown is drawn inside the build (the engine's
`.claude/plans/combined-modelling.md` D41): it stays a step of its own,
passed on the user's yes before any geometry, and the build still waits
on it, but it has no node on the step map. Eleven nodes stand there, the
first row ending at the close-ups, and the build's node says the
breakdown's state in its words and ring while it waits on the user,
fails or is stale ("breakdown waits for you"). `show_modelling_panel
{"step": "breakdown"}` opens its card beside the build's node (that
node's `holds` in `layout.cards`). In the build's graph the breakdown is
a box over the first column, a cell above its first box and in no column
of its own, so a map laid by hand keeps its places; unwired, its type
`step` and its state the step's words
(`recipe --json` tells it last of the nodes, `runs` and `of` `step`, its
`step` the name, gate, whether it is the object's turn and whether its
file is written; a part's graph inside its set's has none, the part's
breakdown being one of its box's dots). A click on it opens the step's
own card over the graph, with Approve and Fix, and a click again, Esc or
Escape shuts it (`graphCard` refuses it); it is moved and kept on the
map as a node is. A build's card on the step map holds the breakdown
too: at its top while it waits, under the build's own once it has
passed. No node of a recipe is named `breakdown`.

The agent server's `/frame?view=scene&width=&quality=` answers the Scene
view as a small JPEG fit to stream (M3 a): about 17 a second at 640 wide.

It finds this folder at `$GHOST_ENGINE`, else, in a Debug build, the
checkout it was built from (a fix here needs no new build), else the copy
every build puts in its Resources; and a Python 3 with Pillow and numpy at
`$GHOST_PYTHON`, else `python` / `py -3` (Windows), `python3` / `python`
(macOS). The pipeline runs on a thread of its own; a second change of one
object while one runs is refused.

## Sets

A set is one look made of several models (G82 k): each part is an object
whose look is a box cut from the set's look, its brief and ideas the
set's (`pipeline.py part <set> <name> --cut ...`, or a box dragged over
the look in the split step's card). Whether an object is one model or
a set is the user's choice once its look is chosen, the split step
(Sands' G88 a: "tasarıma karar verildikten sonraki adımda bir karar
adımı olsun, alt modellere bölünsün mü tek model devam mı edilsin
diye"), before any sheet: `approve <name> split --choice one`, refused
while it has parts, or `--choice parts`, refused until one is cut; a
part cut or taken away after the choice makes the split stale, and
every step after it. A part is one model: its split passed by its set.
An object past its look before the step was added keeps a choice read
from whether it has parts, passed by history. Its parts stand under it in the
list. A set is built of its parts: `assembly.json` (`pipeline.py
assemble <set> <part> --at along across up --turn deg`) says where each
sits (with `--again`, one more place for a part that stands more than
once, as the campus's forecourt side before each wing: its entry becomes
a list, and the build, bake, `place_model` and `view_model` put its model
at each), and the set's build and bake put its parts' checked and baked
models there as one (a part matched to the set's joints as matched, its
match's model), once every part's own has passed: they are the
set's recipe run (below, "A set's recipe"), each part a node of it, put
together by an `assemble` (`assemble.py`, in Blender); it draws no close-ups and its review is against its sheet
alone. It is placed as its parts (the user, 2026-12-06: "tek parça
olması yerine, diğer parçaların birleşimi olsun"): its place step reads
its review, its assembly and each part's model in the game (each placed
by the part's own step), copies no model of one piece and lists the
parts and their places; `place_model` puts the parts under one object
(or loose, at the top of the scene) where the assembly says, and the panel shows the parts' bakes there.

### A set's joints

Each part of a set is drawn on a sheet of its own and built as drawn (the
drawings win in form and proportion), so the parts come out at sizes that
do not meet: Sands' floor channel's end stone was built with kerbs 6 cm
high and a bed 2 cm high, its basin's sheet reads 15 cm high with its
spouts' bed 9.4 cm up. The match step makes them agree, the drawings
left as they are (Sands' user, 2026-12-21: "diğer modeller'le eşitleme,
için pipeline'a yeni bir adım ekleyelim"; asked where, "Review'dan
sonra"; to what, "Setin ortak ölçüleri"; how, "Hep Codex'e düzeltme";
the engine's plan D12):

- **The joints** are written once, in the set's breakdown, under a
  heading `Joints`, as a ```json block of named numbers in metres (a
  scale, a kerb's height, a bed's level, a width): what every part meets
  where it joins another. They are the set's design: the set's breakdown
  passes on the user's words before a part is matched (its sheet and
  close-ups, none drawn, passed first).
- **A part's match** runs its build script again with `--match
  {drafts}/match/joints.json` (the joints, written there by the step)
  and the bake, at full detail, into `{drafts}/match/`. The script is
  mended by Codex to take `--match`: without it the script builds the
  part as drawn, for the build, the measure, the bake and the review;
  with it, the part to the joints where they differ, and it reports each
  joint as it measured it on the model it made, under `"match"` in its
  numbers. A run with no `"match"` fails (its match mode is a mend for
  Codex), as does a joint off the set's by more than the object's
  `tolerance_mm`; one inside lays the part as drawn beside it as matched
  (`match.jpg`, the drawn on the left) and waits for the user's words.
- **As built**: a part that meets the joints as it is passes its match on
  the user's word with `--choice none` (the panel's **As built**): no
  model is made, its optimize cuts the bake.
- **The optimize** of a matched part runs its script with `--match` and
  `--budget`, and lays its cut model beside the matched one.
- **Watched**: a part's match is watched for its set's joints alone: the
  set's breakdown's other words changed leave it as it was; a joint
  changed makes it stale, and its optimize and place after it.
- **A set's match** is its parts': run, not approved, it passes when
  every part's has, as its optimize does. **One model alone**, neither a
  part nor a set, has nothing to match: its match passes as it is, by
  "alone", and is neither run nor approved.
- **An older object**: one whose optimize passed before the step existed
  (2026-12-21) has its match passed as history, watching nothing; its
  next build asks it again.

Until M4 e the user worked in a local web page, `app.py` and `app.html`
(with `engine_view.py` for its game view), served on 127.0.0.1:8765 and
opened in a browser; the panel does all it did, and it was removed.

## A recipe

An object may be built by a recipe in place of one build script (the
engine's `.claude/plans/combined-modelling.md`; G1 and G2 of it are
built), and a set is always built by one ("A set's recipe", below): a
free graph of nodes, each a use of a type, each taking what it
is wired and set and answering outputs another node may read.
`recipe.json`, in the object's folder where `build.py` would be
(`recipe.py` has every key):

```
{"format": 2,
 "nodes": [
  {"id": "ball", "type": "file", "set": {"file": "{drafts}/kept/head-sculpt-21.glb", "made": "the live sculpt"},
   "note": {"feature": "the head's ball", "needs": ["outline", "smooth"]}},
  {"id": "mouth_at", "type": "where", "set": {"at": [0.0, 0.166, 0.0735]}},
  {"id": "smile", "type": "file", "set": {"file": "{object}/smile.json"}},
  {"id": "tube", "type": "smile_tube", "in": {"base": "ball", "line": "smile", "where": "mouth_at"}},
  {"id": "tube_stood", "type": "place", "in": {"mesh": "tube", "where": "mouth_at"}},
  {"id": "mouth", "type": "boolean", "in": {"a": "ball", "b": "tube_stood"},
   "set": {"operation": "difference", "edge": "volume", "radius_mm": 2.0, "voxel_mm": 1.3},
   "note": {"feature": "the smile", "needs": ["slot", "curved"], "why": "a slot narrower than the skin's faces"}}],
 "model": "mouth"}
```

A node has an `id`, a `type`, what is wired into it (`in`), what is set
in it (`set`) and a `note` (its feature, needs and why: for the reader
and the records, never for the run). Nodes are written before the nodes
that read them. `model` names the output that is the object's model.

- **A wire** is `"node"` (its output `out`), `"node.output"`, or
  `"node.output.key"` (one key of an output that is values); an input
  its type calls `many` takes a list of them. The node it names is
  written before it, and the output's kind is the input's.
- **Kinds.** Wired: `mesh`, `solid`, `image`, `values`. Set: `number`,
  `whole`, `text`, `choice`, `flag`, `vector`, `place`, `file`. A
  setting is an input too: it may be wired from a `values` output (or a
  key of one) in place of being set, and is checked against its kind
  and bounds when the value arrives. An input is wired or set, never
  both.
- **A place** is `{"at": [across, deep, up], "turn": degrees or
  [x, y, z], "scale": n, "mirror": "x"}`, metres in the object's frame
  (its middle over the origin, standing on z 0, its front +Y), or a
  list of them.

### Types

A type is a definition, `<name>.json`, with its script beside it:
the engine's in `tools/modelling/node_types/`, a project's own in the
folder `types` beside its objects' folder (`{types}`). A project's type
may not take an engine's name. `pipeline.py types [<name>] [--json]`
lists them with every input and output.

```
{"format": 1, "does": "a ball stood on a mesh and made one with it",
 "runs": "blender" | "parametric" | "field" | "python" | "group",
 "script": "stud.py",
 "in": {"onto": {"kind": "mesh", "closed": true},
        "radius_mm": {"kind": "number", "over": 0, "default": 50.0, "says": "..."},
        "edge": {"kind": "choice", "choices": ["tool", "band"], "default": "tool"},
        "band_mm": {"kind": "number", "over": 0, "when": {"edge": ["band"]}}},
 "out": {"out": {"kind": "mesh"}, "told": {"kind": "values"}}}
```

An input says its `kind` and may say `says`, `optional`, `default`,
`many` (several wires), `closed` (a mesh refused unless it is one closed
skin), `over`, `from` and `to` (a number's bounds), `choices`, `with`
(given only together with another) and `when` (asked for only when a
choice is one of these).

| Runs | Its script | On |
|---|---|---|
| `blender` | a module with `Build(node, kit)`, building Geometry Nodes | the object's one headless Blender session (below) |
| `parametric` | a program | a Python with OpenCASCADE: `modelling.json`'s `"interpreters"` `{"parametric": ...}`, else `$MODELLING_PARAMETRIC`; refused when neither names one |
| `field` | a program | a Python with numpy: `"interpreters"` `{"field": ...}`, else `$MODELLING_FIELD`, else the pipeline's own |
| `python` | a program | the Python the pipeline runs on |
| `group` | none: its `nodes`, a graph of its own | whatever its nodes run on |

**A program** (`parametric`, `field`, `python`) is called
`<program> <script> -- --request <request.json>` with `$MODELLING_TOOLS`
naming this folder, and imports `nodekit.py`: `asked = nodekit.Asked()`,
`asked.inputs[name]` (a mesh, solid or image its file's path, a value
the value), `asked.out[name]` (where each output is written: a mesh a
glTF binary in metres, up +Z, front +Y; a solid a STEP; an image a PNG;
values a JSON file), `asked.size`, then `nodekit.Report(asked)`.

**A Blender type**'s `Build(node, kit)` builds a Geometry Nodes tree and
gives it: `tree, given, answer, identifiers = kit.Tree(name)` a tree and
its output, `kit.Taken(tree, node.inputs["a"])` the geometry wired into
`a`, `node.inputs[name]` a setting, `node.Object(tree)` the object that
carries the tree and is the node's mesh, `node.Tell(...)` what it tells,
`node.Value(port, value)` a values output (`node_types/join.py` is the
smallest; `boolean.py`, `lay.py` and `fit.py` show the rest).

**A group** is a graph with a face: its `nodes` read its inputs as
`"in.<name>"`, and each `out` says `from` which inner output it comes. A
node of a group's type is laid open when the recipe is read, into plain
nodes named `<node>/<inner>`; a group may hold groups, never itself.

The engine's types:

| Type | Does |
|---|---|
| `file` | a file of the project's as it lies: a mesh (`.glb`), a solid (`.step`), a picture, or values (`.json`); one that is bought says the `script` that buys it and its `cost` |
| `where` | a place, or `places`, as an output: one place wired to every node that stands or is made there |
| `place` | a mesh made about its own origin stood at a place, or once at each of several |
| `fit` | where a mesh another tool made stands in the object's frame (the object's height, over its middle, the quarter turn nearest `onto`): a place, wired into a `place` |
| `boolean` | `b` (one or several closed meshes) taken from, added to or kept within `a`: `difference`, `union`, `intersect`; its `edge` the `tool`'s own, evened in a `band` (`band_mm`, `passes`), or rounded in `volume` (`radius_mm`, `voxel_mm`) |
| `lay` | a `skin`'s points set on another mesh's surface by rays along its own normals, within `reach_mm`, fading over `fade_mm`, kept `within` a closed mesh if one is wired; `passes` with `voxel_mm` lays the skin out anew between layings |
| `join` | meshes kept together as one mesh, each a piece of its own |
| `remesh` | a closed mesh's whole skin laid out anew at `voxel_mm` |
| `measure` | a mesh's outlines against the overall sheet, as the measure step measures: each view's mean and worst band, the problems, and the overlay |
| `part` | a part of the set as its own steps made it: `out`, its checked model, and `baked`, its baked one; it runs nothing, and is a node of a set's recipe alone |
| `assemble` | parts' models stood where `places` says (assembly.json's: a name to its place, or its places) as one model, each part's paint and maps as they were; a mesh is placed by the part it is wired from, or by `names`, in the order wired, when it comes through another node |

A `boolean` whose `b` stands apart from its `a`, a mesh asked for as
closed that is not, a file far larger or smaller than the object, and a
model outside the object's size by more than a twentieth of its largest
side are refused, each with the node, the input and the millimetres.

### A set's recipe

A set's build and bake are a recipe's run too (combined-modelling.md
D37 to D39). A set with no `recipe.json` has the plain one, reckoned
from its parts each time it is read, so nothing need be written:

```
{"format": 2,
 "nodes": [
  {"id": "body", "type": "part", "set": {"object": "sand_officer_body"}},
  {"id": "head", "type": "part", "set": {"object": "sand_officer_head"}},
  {"id": "places", "type": "file", "set": {"file": "{object}/assembly.json"}},
  {"id": "whole", "type": "assemble", "in": {"parts": ["body", "head"], "places": "places"}},
  {"id": "sheet", "type": "file", "set": {"file": "{drafts}/turn.jpg"}},
  {"id": "bands", "type": "measure", "in": {"mesh": "whole", "sheet": "sheet"}},
  {"id": "game", "type": "assemble", "in": {"parts": ["body.baked", "head.baked"], "places": "places"}}],
 "model": "whole",
 "game": "game"}
```

A part's node is named for the part less the set's name before it.
`"model"` is the build's mesh and `"game"` the bake's: the build step
runs what leads to the first, the bake step what leads to the second.
A model an `assemble` made is written as it lies, with the numbers a
set's build always told (triangles, its box, each part's triangles); it
is not judged against the set's size, since each part was against its
own. A `part` is kept as a file is: nothing here builds it, a part is
made and passed by its own steps, and one whose model a wire takes and
is not there is told with the part and its step. A wire takes one of a
part's two models, so a part baked anew leaves the set's build fresh.

`pipeline.py recipe <set> write` writes the reckoned recipe as the
set's `recipe.json`, to change from there: a node between a part and
the `assemble`, another `assemble` with places of its own and its own
`measure`. Written, it is one of the build's inputs (the build is stale
once, until it has run by it), each of the set's parts must be read by
what leads to the model (the set is placed as every one of them), and a
part's `object` must be one of the set's. One model's recipe reads no
part, and its `"game"` is refused until its game mesh is built (M5).

### The run

`pipeline.py combine <name>` makes every node of the graph and the
model; the build step of an object with a recipe makes only what leads
to the model. Of a set, a node that waits on a part's bake is left
waiting by `combine`, and made by the bake step.

- **Fresh or stale.** A node's print is its type's definition and
  script, what is set in it, and the print of each output wired into
  it (a file's is its SHA-1). A node is run again when its print is no
  longer the one it ran with or what it wrote is gone: a change reaches
  the nodes downstream of it and no other. A note changes no print.
- **Programs** run alone, their outputs under
  `{drafts}/combine/<node>/` with the request, the report and a log.
- **The session.** Every stale Blender node, with every Blender node it
  reads, is built live in one headless Blender (`session.py`): a node's
  mesh is a collection named for it, each node that reads it an object
  whose modifier takes that collection. A mesh a program reads, or one
  asked for by name, is written out as a file; the model is written
  (holes mended, measured, refused when outside the object's size),
  with its stats and the object's `.blend`.
- **`--node <id>`** runs that node and what it reads, writes its mesh
  out, and writes no model. `--force` runs what is fresh too;
  `--dry-run` tells what would run.
- **Nothing is bought** by a build: a `file` that is bought is run by
  `combine <name> --node <id> --spend`, on the user's word, its cost
  said first, and from then on is its file.

`pipeline.py recipe <name>` prints the graph: each node, its type, what
is wired and set, and `new`, `fresh`, `stale` (and why), `kept`, `set`
or `missing` (`--json`: the same with each output's path, what its last
run took and told, each inner node of a group wired and set with its
last log, every plain wire, the last session's refusal and the records:
what the editor's graph draws, "In the editor").

A node whose first mesh output there is has a picture,
`{drafts}/combine/<node>/picture.png`: clay, 256 pixels square, seen
from in front of it, to its right and above, framed to its own box, the
ground clear. The session renders it as it builds the node (a node
built anew always, one only built on the way when it has none), of
copies of what it has reckoned already, in a scene of its own that is
not kept in the `.blend` (a tenth to half a second a node; taking the
mesh through the session's own scene again cost as long as the node
itself); a mesh that lies as
a file (a file node's, a process's) is rendered by the run's last
session when its picture is not there or is older than it, and by a
session for pictures alone when nothing else is to be built. A picture
is never a reason to build a node again, and one that cannot be made is
told in the session's log and stops nothing.

Where a node stands on the editor's map is the object's too, beside
the recipe: `{object}/recipe-map.json`, `{"format": 1, "at": {"<node>":
[across, down]}}`, a node not named standing where the editor lays it
out. `pipeline.py recipe <name> move --id <node> --at <across> <down>`
writes a place, `--places '{"<node>": [across, down], ...}'` several at
once (all of them, or none when one cannot be), `--id <node> --auto`
gives the node back to the layout and `--auto` alone every node (the
file goes with its last place);
`recipe --json` tells each node's `at`, an inner node's on its plain
row. It is no part of the build: no node is made again for it, a place
of a node the recipe no longer has is let go as the file is written,
and a file that does not read is no places.

The `.blend` (`{drafts}/combine/<slug>.blend`) is the graph, live: the
model's collection shown, every other hidden and still feeding it. A
number changed on a modifier there, or a `place`'s object moved, shows
what the graph would make. The recipe stays the truth:
`pipeline.py recipe <name> adopt` (`--dry-run` says what would change)
reads each `place`'s objects back and rewrites `recipe.json` where the
place is written (set on the `place`, or on the `where` wired into it);
a mirrored twin follows its place, one scaled unevenly is refused, and
a place a node found (a `fit`'s) or one inside a group is told and
left. The next build makes again what reads the change.

`records.json`, beside the recipe, is what each build of it taught,
appended to and never rewritten: for each node made anew its type, what
was wired and set, its note, the whole's measure before, the measure after
once it has run, and the user's word at the review. A record whose node
is made again before it was measured or reviewed is closed with none.

## The sheet's views

Since 2026-12-20 (the engine's plan, D11) the overall sheet is eight
views in four columns (`templates/sheet.txt`): top row the front, left,
back and right elevations, standing on a common ground line; bottom row
the top plan, the bottom plan, and three-quarter views from the front
and from the back, a little above. The plans are asked for as true
orthographic projections standing on no ground, the top looking straight
down with the front edge at the bottom of the view, the bottom looking
straight up at the underside with the front edge at the top, the left
end on the left in both, as in the front view (the Observer body's top
plan, asked as one of five views "standing on a common ground line", was
drawn three times in perspective, on the ground, its front face showing).

A sheet drawn before is six views in three columns (the top plan and the
front three-quarter view under the right elevation) and is read as it
always was. The sheet step records which a sheet is from the prompt it
drew with (object.json's `"sheet_layout"`, `3x2` or `4x2`), and every
reader (the views, the grid, the measure, the volume, the review, a
part held against its set, each sheet in its own) reads it so; a sheet
with none recorded is read by how many views are found apart, and by its
cells as a six-view sheet. `pipeline.py views <name> --layout 4x2`
records it for a sheet placed by hand. An object whose prompt was
written before keeps it until `prompt <name> sheet --force`.

### What each view shows, and the views held together

Since 2026-12-21 (the engine's plan, D13) each view has its own words.
`object.json`'s `"look"` says the front elevation's in `"front"`, as it
always did, and may say any of `"left"`, `"back"`, `"right"`, `"top"`
and `"bottom"`: what that view shows and what it hides, set in brackets
beside its own view in the prompt (`left side elevation (the panel's thin
edge; the arm and hub are hidden behind it)`). A view the look says
nothing of is left out, with no brackets. `"front"` holds what the front
elevation is and nothing else: the Observer's wing wrote its side and
plan views' rules into it, inside the front elevation's brackets, and its
two drawings after that still misread them. The template also says, for every object, that a
view shows only what is seen from its own direction, that the two side
elevations have the same outline mirrored, that the plans stand side by
side, and that the bottom plan is the underside, never the top plan turned
over.

A drawn sheet's views are held against one another for nothing, as soon
as the sheet step has drawn it (`numbers["views_agree"]`, told on the
sheet's status line) and by `pipeline.py views <name>`, which reads the
sheet as it is now (after a mend laid over it by hand): `measure.Agreement`
over the boxes the measure finds. The elevations share one scale, the
median of their pixels a metre: each one's height is held against the
others', the front's length against the back's, the left's depth against
the right's. The plans share a scale of their own: the top plan's length
and depth against the bottom plan's. Across the rows the proportion is
held, each plan's depth at the elevations' length against the sides' and
the other plan's, since a plan is often drawn at another scale than the
elevations (0.7 to 0.9 of it on the Observer's sheets), which the measure
fits; the plans' scale beside the elevations' is told and judges nothing.
Each size is held against the median of the others that share it, and one
more than 10 % off (`measure.AGREE`) is told, with its metres; nothing is
refused, the user still passes the sheet. A sheet whose views cannot be
read is told so, and the drawing is kept.

What it catches, on the Observer's sheets of 2026-12-21: the foot's
plans stubbier than its elevations (34 to 42 %, passing once mended),
the dish's plans drawn as full circles (30 %, passing once mended) and
the wing's left elevation drawn with the arm and hub it hides (39 %).
What a size cannot show is the words' to prevent: a face drawn on a plan
that has the same footprint (the set's wings' cells, the lens's glass in
a top plan in perspective), the bottom plan drawn as the top turned over,
a lamp in the wrong place. A plan whose thin parts are drawn too faint
to be read (the set's bottom plan, its wings a thin dark line) is told
too: the measure reads it the same way.

## The measure

`measure.py` finds the orthographic views on the full-size sheet, the
elevations and the plans (each one's scale from its own height, a plan's
fitted), renders the
model as a flat silhouette from each view's direction at that scale, lays
it on its ground line and nudges it to fit, then measures each outline
point's distance to the other outline, both ways. Each view is judged in
ten bands (by height on an elevation, along the length on a plan): a
band whose mean is over `outline_mm` (12 mm unless object.json says
otherwise) fails the step, so a fault in one part, a head or a crown, is
not averaged away in the whole outline. The whole outline is judged,
down to the ground, and an elevation's width is read over its whole
height: until 2026-12-21 a band at the ground (`ground_mm`, 50 mm unless
object.json said less) was left out for the drawing's contact shadow,
and on a small part it hid most of its height (the Observer lamp's left
view stopped short of its glowing face). The view finder leaves a faint
shadow out by itself, and an older object.json's `ground_mm` is read by
nothing (the engine's plan, D14); a plan is compared by its outer outline, the bottom one as the top: the
same footprint read a second time, from below. A drawn sheet may call either end
its left: both are tried, and the answer says which (`ends`).

A sheet drawn by a model can disagree with itself (the air tanks' end
views draw the end frames narrower than their front and plan allow).
Such a band is accepted with why, `pipeline.py accept <name> <view>
<from> <to> --why ...`, which sends the measure round again; the overlay
(`<images>/measure.jpg`) tints a failing band red and an accepted one
yellow, the model's outline magenta within the tolerance and red beyond,
the drawing's orange where it is far from the model's.

The report (`measure.json`) keeps where each view's model was laid on
the full-size sheet (`laid`: its corner and size in the sheet's pixels,
and how many quarter turns a plan drawn turned took) and the sheet's
size, and the review lays the model's picture there, rendered from the
direction the measure judged it from: the review shows what was judged
(laid upright at the front's scale, the Sand Kart's turned plan ran off
the sheet into the views over it).

Checked on the air tanks (`measure-versions.jpg`): the model the user
took passes; the two the user corrected fail where the user saw the
fault, the crowns (2fb8b4a9: front bands 12 to 20 mm) and the head
(73c6eed8: the end views' top bands 20 mm).

`pipeline.py outline <name> --view front --axis 0 --from 0.9 --to 1.11
--step 0.02 [--save <part>]` reads a round part's half widths off an
elevation for a lathe profile, skipping rows where it meets another part;
`--save` keeps it in the object's `measures.json` for its build script.
Several `--view`s and `--axis` values (the same part drawn more than
once) are averaged height by height, with how far the readings lie
apart; `--fit circle --wider-than <m>` fits a disc seen square on (a
gauge's face) to its rows. `measures.json` is an input of the build, and
`_props.measures` and `_props.simplify` (thinning a profile to within a
tolerance) are how a build script reads it (the air tanks' `build.py`).

Files: `core.py` the rules and the state, `runners.py` the tools each step
runs, `measure.py` the measure, `pipeline.py` the command line,
`spaces.py` the project's objects (its own folder, D9) and what the panel
shows of one, `project.py` a project's `modelling.json`, `templates/` the
method's prompts; `recipe.py` a recipe's rules and records,
`nodetypes.py` the node types read and checked, `node_types/` the
engine's own, `combine.py` the graph's run, `session.py` its Blender
nodes built live in one file (in Blender), `placing.py` where a mesh
stands and the frame checks, `combine_adopt.py` the places read back
from its `.blend` (in Blender), `nodekit.py` what a program's script
imports.

## A model's materials

A project may keep a library of named materials (`modelling.json`'s
`"materials"`, a JSON file of its own; `materials.py`, materials.md M1,
Sands' D270): each with its metallic, exactly 0 or 1, the range its
roughness may move in, its base colour's linear luminance, and whether it
has a clear coat, a sheen, a see-through and a glow, and the material the
wear shows through it (paint's chips, bare steel). A model's glTF
materials each name one in their extras (`{"material": "rubber"}`); a
build names materials, never numbers, through the project's kit (Sands'
`library.py`, which bakes each library material into a glTF material of
its own, the baked maps shared). The bake and the optimize read each
material back, the ORM map's metal and roughness and the colour map's
luminance where its triangles lie, and its coat, sheen and see-through
off its glTF extensions, and refuse a model whose materials name nothing
in the library or stand off it (`"materials"` in their numbers); a bake
judged against a library changed since is checked again against it as it
is now, so only one the new library refuses is asked again. A material's
`"glowStrength"` is the kit's to lay on, not read back. A project with no
library is not held. `python -I materials.py <model.glb>` tells what it
reads of any model. The place steps (`place_vehicle.py`, `place_tool.py`,
`assemble.py`) keep the names: they write extras, and a part a vehicle's
rig bakes to maps of its own keeps each of its materials, given the new
maps.

## A vehicle's wheels

The measure compares outlines, and a wheel sunk into the body lies
inside the outline. For an object of `"kind": "vehicle"` the build step
also runs `clearance.py` on the model: each part named `wheel_*` against
every other part but the glass, at rest, and the steered ones turned
both ways to the lock in six steps each way; a wheel's faces crossing
another part's fails the step. object.json's `"wheels"` names the
steered parts (by default `wheel_f*`) and `lock_degrees` (by default
45): the inner wheel's at the game's tightest turn, atan(wheelbase /
(radius - track / 2)) from the game's tightest turn (Sands' Core's `tightTurnRadiusMillimetres`).

## A set's parts against one another

The measure compares outlines, and a part sunk into another lies inside
the set's outline too: Sands' Sand Officer's vest, put on a body modelled
to the vest's own outline, went 52 mm into its chest, and every step
passed. A set's build also runs `fit.py` on the assembled model: each
part (the meshes under the empty of its name) against each other, how
much of each lies inside the other and how deep, and how near the two
come. A point is inside a part when most rays from it, along the axes
and to the cube's corners, first meet the part from behind; a point
outside the part's box is outside it (the nearest face's side alone read
a body's points far below an eye's open shell as 716 mm inside it).
Every pair is told in `fit.json` beside the check model, and the status
line gives the deepest; the pairs object.json's `"fit"` names are judged:

```json
"fit": {"pairs": [{"parts": ["sand_officer_vest", "sand_officer_body"], "inside_mm": 2},
                  {"parts": ["sand_officer_eyes", "sand_officer_head"], "gap_mm": [-30, 2]},
                  {"parts": ["sand_officer_head", "sand_officer_body"], "gap_mm": [18, 42]}]}
```

`inside_mm` is the deepest the first part may go into the second;
`gap_mm` the nearest the two may come, at least and at most, less than
nothing where one goes into the other (eyes set into a head). A pair
named nowhere is not judged (a campus's forecourt runs under its wings).

## A part's sheet against its set's

A part whose sheet is drawn on its own can be drawn to proportions its
set's sheet does not have: the Sand Officer's body drew its arms 6 cm
short across the hands, found only when the set was measured, after its
build, bake and review. object.json's `"sheet_reference"` names the set's
drawing of the part: the set's sheet with only this part kept, as a
parts map cuts it (Sands' `parts-map-sheets.py`), and for a part another
covers, a drawing of the set without the covering part, cut so (the
body under its vest). The sheet step then holds its new sheet against
it (`measure.Against`): both read at the part's size, each view laid on
the other's foot and middle and nudged as a render is, compared as a
model is, band by band, and each view's width against the set's (an
arm drawn shorter along itself moves its outline little but the hands'
reach by its length). What parts is told on the sheet's status line,
for the user who passes it, and drawn in `against.jpg` beside its
build's drafts; the views the set hides are left out.
`pipeline.py against <name> [--reference <picture>]` holds the sheet it
has against it, at any time.

## A model's volume and relief against its drawing

The measure compares outlines, view by view; what lies between them (how
deep a chest is where its front and its side both pass) and what lies
inside them (a face's relief, a vest's swell) none sees. Two commands
tell them, judging nothing (Sands' Sand Officer, 2026-12-10):

- `pipeline.py volume <name> [--reference <glb>]` (`volume.py`): the
  sheet's views carved into a grid of 5 mm voxels, each kept only where
  every view draws it (the visual hull, the most the drawing allows, its
  sides read as the measure read them); the checked model filled into
  the same grid by rays in Blender, and a reference model when one is
  given (a mesh another tool made of the same sheet, Tripo's: scaled to
  the object's height, turned to whichever quarter fits the hull best).
  Band by band of height: each one's cross-section (area, width, depth),
  the model's as it is and as its envelope (each section closed over
  gaps under 5 cm and its holes filled, so a vest over a body is one
  section, as a mesh made in one piece is), the share of the envelope
  the reference shares and the share of the model outside the hull.
  `volume.jpg` draws the sections at six heights from above.
- `pipeline.py relief <name> [--depth <map>] [--normal <map>]`
  (`relief.py`): each elevation the measure judged, seen again where it
  laid the model, a ray a third of a pixel: the model's depth set
  against a depth map of the sheet (white nearest; a drawing's, or a
  depth model's 16-bit PNG, such as Sands' `depth-anything.py`), fitted
  with one scale a view and an offset a piece (the model's picture cut
  where its depth jumps 3 cm; what stands 20 cm or more from its middle
  left out, an A-pose's arm toward a side camera), the rest told in
  millimetres band by band; and its faces' normals against a normal
  map's (red right, green up, blue toward), told in degrees. A drawn
  map is laid on the model's figure first, a drawing tool asked to
  repaint a sheet moving a view a little. `relief.jpg` draws each
  view's depth left (blue where the drawing stands nearer) and its
  angle right (red to 45 degrees).

A depth map is not linear in depth (a model's is an inverse depth; a
drawing's greys are what looks right), so its numbers are a fit's, and
the side views of an A-pose read little: the hull and a reference model
are the firmer of the two.

## A vehicle placed

The place step of a vehicle (`place_vehicle.py`) writes the parts the
game's rig draws (`src/SandsVehicles.cpp`, `ModelPath`), each a model of
its own in `assets/models/`: `vehicle-<model>-body.glb` at the
vehicle's middle, `-wheel` (one wheel, its hub on its left) at its
middle, `-broom` (the nozzle) about the ground under the Core's brush,
`-steering` about its hub, and `-glass`; and
`vehicle-<model>.rig.json`, the numbers for its `VehicleRig`, steering
wheel and seat. Every part is moved back by the difference between the
Core's brush (`"broomZ"`) and the nozzle's middle (`"nozzleZ"`), so the
nozzle stands over what is swept. The engine keys a model's images by
the model, so the small parts get maps of their own: their UV islands
packed alone (not turned) and the colour, normal and ORM baked from the
shared set through the old islands. object.json's `"rig"` holds what
the build's measures say of the wheels, the nozzle, the steering wheel
and the seat, with why; its `"files"` names the body as the step's
`asset`, and its `"rig"`'s `"model"` is the asset's name after
`vehicle-` (the step refuses another). An object made with `new --kind
vehicle` starts so. The build names the model's objects as the step
reads them: `body`, `nozzle`, `steering`, `glass` (if it has one) and
each wheel `wheel_*`, the rig's `"wheel"` the one written.

## A hand tool placed

A hand tool is built and baked in its sheet's frame at its real size;
the place step of a `"kind": "tool"` (`place_tool.py`) turns and moves
the optimized model into the frame the game holds it by (Sands'
`src/SandsHeldTool.cpp`, `Hold`), as Sands' `tool-from-parts.py` did for
Tripo's parts, and writes `tool-<slug>.glb` and `tool-<slug>.hold.json`
beside it. object.json's `"hold"` says how: `"hold"`, `small` (a spoon,
a spatula: lying on the sand, its grip at the origin, pointing down -z
to its head, the side that touches the sand down) or `broom` (a broom, a
squeegee: its head's middle on the ground at the origin, the handle
rising back towards +z, turned about up alone); `"head"` and `"handle"`,
lists of the build's objects (the handle's line runs between its two
ends, the end nearer the head the head's); and may say `"grip"` (objects
whose middle is a small tool's grip, else 37 % of the handle in from its
far end), `"down"` (a small tool's, an axis of the model as built, when
the head lies in the handle's line: else the way the head stands off
it, else -z) and `"rail"` (a broom's grab rail: two arms and a bar, read
by distance from the head). The step refuses a `"hold"` it cannot read.
The `.hold.json` gives the head's footprint in millimetres
(`halfWidthMillimetres`, `halfDepthMillimetres`: the Core's brush), the
tool's size, and in the game's axes a small tool's `tips` and `sole`, a
broom's `socket` and `grip`: the numbers the game's held-tool look takes
by hand. Checked on Sands' six tools turned and moved into a sheet's
frame: the shovel, the squeegee, the vacuum and the spatula came back to
their numbers within 2 mm, the spoon's tips within 7 mm, the auger's
socket 13 mm aside and its head 5 mm deeper (its handle's points read
again after a re-export).

## A character placed

A character (Sands' people) is built and baked as a prop is, the whole
figure standing in an A-pose, its hands open; then its optimized model
is rigged and animated outside the pipeline, by the project's rig (Sands
rigs it by Tripo's API, `tools/art/tripo.py` rig-check, rig and
retarget, each animation the user's choice and each task billed), so no
run of the pipeline spends. The place step of a `"kind": "character"`
makes the game's model of that rigged one with the project's character
tool, which `modelling.json`'s `"character"` names (Sands':
`tools/art/character-from-tripo.py`): `blender -b --factory-startup
--python <it> -- --model <animated.glb> --name <slug> --height <metres>
--front <axis> --texture-size <the object's maps> [options]`, run from
the project's folder, writing `{models}/character-<slug>.glb`.
object.json's `"character"` says `"animated"` (the rigged model, in the
project), `"height"` (metres), and may say `"front"` (`+x`, Tripo's,
unless said; `-x`, `+z`, `-z`) and `"options"` (the tool's other words,
a list). The step refuses a project without the tool, a `"character"`
it cannot read, an asset the tool does not write, a rigged model
missing or older than the optimized model (it was rigged of another
model), and a
run that wrote nothing. Checked on Sands' Desert Sweeper: its Tripo
`animated.glb` placed so gave the game's `character-desert-sweeper.glb`
byte for byte.

## The close-ups' cameras

A close-up is drawn from its cut and framed a little otherwise, now and
then (the Sand Kart's back lower panel 16 % wider than its cut). A
`close/panels.json` whose cameras were read off the cuts says
`"cameras": "cut"`; the review then fits each drawing over its cut,
`close/cut-<id>.jpg`, by a scale and a shift (`register.py`, the
cross-correlation of their edges), keeps the cut's camera under `cut`
and writes the panel's target and width to frame what the drawing
frames, with the fit and its score (under 0.25 the cut's camera is
kept). `python -I register.py <panels.json>` runs it alone.

