# The modelling pipeline in the engine

**Status:** active (2026-12-21): M1 to M4, M5 a, M6 and D9 to D13 (the optimize last, the sheet's
bottom plan, the match step, each sheet view's own words and the views' sizes held together) merged;
M6 came into master with the open-source release of 2026-12-12 (8113823), its branch gone. D14, no
band at the ground, on `claude/no-ground-band`, not merged.

## Problem

Sands makes its props, kit parts and buildings through a modelling pipeline of its own
(Sands' plan D244, G82, `tools/art/anymachine/pipeline/` in project-sands): AnyMachine's method
(github.com/apekshik/anymachine, MIT) made a sequence of steps, each with its files, the SHA-1 of
what it saw, and a gate, the user's word or its numbers:

brief, ideas, look → overall sheet, close-ups, parts breakdown → build, measure, bake → review, place.

The user drives it from a small web app (`app.py`, `app.html`) on their phone; drawings are Nano
Banana's (`tools/art/nano_banana.py`), models are Blender scripts on AnyMachine's kit
(`tools/art/anymachine/hs.py`), the measure compares the model's outlines with the sheet's views in
millimetres, and the review lays the model beside the sheet (`tools/art/review-sheet.py`). A design
of several models is a set whose parts are cut from its look or carry a picture of their own, and
whose build assembles the parts' models where its `assembly.json` puts them (G82 k).

By 2026-12-05 more than fifteen models are going through it at once, each in a sub-session of its
own, and it works. But it is Sands' alone, and the part of it closest to the engine is the weakest:

- Its paths, its style paragraph (the Bureau's Field Kit), its palette and its kit are written into
  its code. No other project (Cities) can use it, and every improvement lands in a game's repository.
- Its last step, place, copies a `.glb` into `assets/models/` and leaves the scene to be edited by
  hand while no editor holds the project.
- Its review and its 3D viewer draw the model in three.js, not with the engine's renderer: the
  user sees it in the game's light only after placing it.
- An agent drives it by Python commands each session has to learn from a skill, not by the editor's
  commands, which every agent already reaches through the agent server and the ghost-engine MCP
  tools (editor-commands.md).

The user, 2026-12-05: "artık bu yapıyı daha ciddi geliştirebileceğimiz şekilde, ghost-engine'in
içine taşıyalım istiyorum" — move it into Ghost Engine so it can be developed in earnest.

## Goal

The modelling pipeline is the engine's: one tool any project uses, its rules and steps the
engine's, a project bringing only its objects, its pictures and a small file saying where they lie
and what its style is. The editor knows it: its actions are editor commands, its place step puts a
model into the open scene, and its models are seen in the engine's own light. The work under way
in Sands is never broken by the move.

## Decisions

- **D1 In stages, the Python kept** (proposed 2026-12-05, the user's "Evet, planı yaz" to a plan
  in three stages). The pipeline's core, runners, measure and app move as they are, Python, and
  are made project-independent first (M1); the editor is joined to them through commands next (M2);
  a native panel in the editor is decided after both (M3). No rewrite in C++ before the tool's
  shape has settled.
- **D2 Where it lives.** `ghost-engine-source/tools/modelling/`: the pipeline (`core.py`,
  `runners.py`, `pipeline.py`, `measure.py`, `assemble.py`, `app.py`, `app.html`, `templates/`,
  its tests), `project.py` (D3) and the review tool, `review-sheet.py`, which the measure's view
  finding reads too. It runs from the engine's checkout, as `dev.py` does; how an installed editor
  carries it is M2's. Revised at M1 a (2026-12-05): the build kit (AnyMachine's `hs.py` and its
  helpers) and the drawing tool (Sands' `nano_banana.py`) stay the project's, named in its
  `modelling.json`: every object's `build.py` imports the kit from beside it, and Sands' other
  skills draw with the same tool, so moving either would break them.
- **D3 What a project owns.** Its objects (each `object.json`, `brief.md`, `build.py`,
  `measures.json`, `assembly.json`, prompts), its pictures and drafts, its models, and one file,
  `modelling.json` at the project's root, saying where those lie (the objects' folder, the
  pictures', the drafts', the models'), the default style paragraph, the palette's file, the
  measure's tolerances and the review's defaults. Nothing of Sands' is in the engine's code.
- **D4 Nothing under way breaks.** Sands keeps `tools/art/anymachine/pipeline/pipeline.py` and
  `app.py` as thin launchers of the engine's for as long as a session or a skill names them; the
  objects' files and `object.json`'s format (FORMAT 1) do not move or change in M1. A format change,
  if one is ever needed, reads the old one.
- **D5 One app for every worktree** stays (Sands' G82 j): it lists a project's objects in every
  worktree of its repository, and listens on 127.0.0.1 unless `--host` names the PC's Tailscale
  address for the user's phone.
  Revised at M4 (2026-12-06): the browser app goes; the editor's panel lists every worktree's
  objects as it did, and the phone is left ("tarayıcı da kalkabilir, şimdilik telefona gerek yok").
  Superseded by D9 (2026-12-09): no worktree but the project's own is read.
- **D6 Costs stay the user's.** A step that draws (ideas, sheet, close-ups) never runs from the app
  or a command without the spend flag, and an editor command for it asks as the CLI does.
- **D7 The editor is the pipeline's one face** (the user, 2026-12-06: "neden hala browser üzerinden
  devam ediyoruz? editor'e taşıyalım demiştim ben", then "olur. tarayıcı da kalkabilir, şimdilik
  telefona gerek yok", to a panel in the editor with the browser app gone). D1 had left the panel to
  M3, where it was offered beside the live view and the live view was chosen; the user's first
  word, "ghost-engine'in içine taşıyalım", meant the editor. Everything the app shows and does is
  the panel's, drawn by the editor's own UI on M2's commands, and the model is seen in the Scene
  view itself, not as a picture of it. A press in the panel is the user's yes, as the app's was.
- **D8 The model on a stage of its own** (the user, 2026-12-06, after trying M4 on master: "modelin
  render'ı ve preview'ı ayrı sahnede olsun, oyun sahnesinde değil"). The panel's model is drawn in a
  scene the editor makes for it, a grey floor under a plain sun and sky with nothing of the
  project's, not in the game's world: the game's world, its Scene camera and its selection stay as
  they were, and come back when the panel lets the model go. `place_model` still puts it into the
  game's scene: placing is what the scene is for.
- **D9 The open project's own objects only** (the user, 2026-12-09, seeing Sands' Sand Officer in
  the panel from a sub-session's worktree: "açılmış projenin, sadece kendi dosyalarındakiler olmalı
  burda, alt worktree'lerde arama yapılmamalı, daha temiz bir düzen"). The panel, the project's map
  and every pipeline command read the objects in the open project's own folder and nowhere else
  (`spaces.py`): no `git worktree list`, no copy chosen by its newest log, no name refused because
  another worktree holds it. An object made in a sub-session's worktree is that worktree's, seen in
  an editor that opens it, and in the main project once its branch is merged. `--everywhere` is
  still taken and changes nothing, for Sands' skills and older editors (`--panel` on `new` and
  `part`); `--here` is gone.
- **D10 Optimization last** (Sands' user, 2026-12-18: "point optimizasyonu her şeyden sonra olacak,
  bunu pipeline'a da kaydedelim"; asked where, "Review'dan sonra, place'ten önce"; asked whether the
  cut model is shown again, "Evet, optimize'ı ayrıca onaylayayım"; asked what becomes of the objects
  already optimized, "Geçtikleri gibi kalsın"). The steps run build → measure → bake → review →
  optimize → place: the model is built, measured, baked and reviewed at full detail with no budget
  (2026-12-17: "bütçe başta her zaman sınırsız olmalı"), and only then cut to its triangle budget,
  the build script run again with `--budget` and the bake, its maps baked from the full model. The
  optimize is judged by its numbers first, then shown beside the full model (`optimize.jpg`) for the
  user's word; the place takes the optimized model. An object optimized under the order of
  2026-12-17 (straight after its build) keeps it until it is built again, nothing turning stale.
  This replaces where 2026-12-17's Log put the optimize ("B", straight after the build).
- **D11 A bottom plan, and true plans** (Sands' user, 2026-12-20, on the Observer body's sheet,
  its top plan drawn wrong three times: "üstten görünüm hatalı, ayrıca alttan çizim de olsun,
  pipeline'a bunu da ekletelim, güncelleyelim"). The overall sheet is eight views in a grid of four
  columns and two rows: the four elevations over the top plan, the bottom plan and three-quarter
  views from the front and the back (a regular grid, which an image model draws more surely than
  rows of four and three; the eighth cell a view of the back for the modeller). The prompt asks the
  plans as true orthographic projections on no ground, straight down and straight up, the front edge
  at the bottom of the top plan and at the top of the bottom plan, the left end on the left: the old
  prompt had the plan "standing on a common ground line" with the elevations, and it came out in
  perspective, standing, its front face seen. The measure judges the bottom plan as the top, by its
  outer outline. A sheet drawn with six views keeps being read as six (object.json's
  `"sheet_layout"`, recorded by the sheet step from its prompt): nothing drawn turns stale.
- **D12 A set's parts matched to its joints** (Sands' user, 2026-12-21, on the floor water channel
  set, whose parts each drawn on their own sheet came out at sizes that do not meet: "diğer
  modeller'le eşitleme, için pipeline'a yeni bir adım ekleyelim, orda olsun"; asked where,
  "Review'dan sonra"; to what, "Setin ortak ölçüleri"; how, "Hep Codex'e düzeltme"). A step of its
  own, `match`, between the review and the optimize: each part is built, measured, baked and
  reviewed as drawn, then built again to the set's joints, the numbers written once in the set's
  breakdown under `Joints` as a JSON block and approved with it. The part's build script, mended by
  Codex, takes `--match <joints.json>` and reports each joint as it made it; the step judges those
  against the set's, then lays the part as drawn beside it as matched (`match.jpg`) for the user's
  word. A part that meets the joints as it is passes as built (`--choice none`). The optimize of a
  matched part runs with `--match` too. A set's match is its parts'; one model alone has nothing to
  match and passes it as it is; an object cut to its budget before the step keeps its match as
  history until it is built again. The drawings are never bent to the joints: the measure stays the
  part against its own sheet. A set's build and bake stand a matched part as matched, its match's
  model (`Object.AssembledKey`), and one passed as built as drawn, so the set's measure, review and
  place show the parts the game takes (Sands' user, 2026-12-21: "Önce pipeline'ı düzelt", when the
  floor channel's set stood its basin as drawn, 15 cm high, where the game takes it matched, 6 cm).
- **D13 Each view its own words, and the views held together** (asked by Sands' Observer session,
  2026-12-21, after every part of the Observer set had its side elevations or plans drawn again or
  mended with Nano Banana 3, about $0.04 a mend and $0.113 a drawing, a cost the user minds). The
  sheet's prompt had one hook for the views, `{front}` inside the front elevation's brackets, so the
  wing's rules for its sides and plans were written there and still misread. `"look"` may now say
  `"left"`, `"back"`, `"right"`, `"top"` and `"bottom"`, each set in brackets beside its own view
  and left out when empty; the template says for every object that a view shows only what is seen
  from its direction, the side elevations share one outline mirrored, the plans stand side by side
  and the bottom plan is the underside, never the top turned over. After a sheet is drawn its views'
  sizes are held against one another for nothing (`measure.Agreement`): heights, lengths and depths
  within the elevations' row, the two plans against each other, and each plan's proportion against
  the elevations' (a plan is often drawn at 0.7 to 0.9 of the elevations' scale, which the measure
  fits, so its scale is told and not judged); one size more than 10 % off the median of the others
  is told with the sheet before the user is asked to pass it. It refuses nothing.
- **D14 No band at the ground** (Sands' user, 2026-12-21, on the Observer lamp's left view, whose box
  stopped short of its glowing face: "tamamen kaldırsak?", then, of testing it on every measure first,
  "ölçümü boşver. direkt kaldıralım"). The views were read, and the measure judged them, above a band
  at the ground (`ground_mm`, 50 mm by default) left out for a drawn contact shadow; on a small part
  it was most of its height (the lamp 70 mm high, the Observer foot 62 mm), and the sessions set it
  by hand to 0 or 5. It is taken out: an elevation's width is read over its whole height and its
  whole outline judged. The view finder already leaves a faint shadow out (on 41 of Sands' drawn
  sheets, reading them with no band moved a width 0.4 % or less on 38, 1.5 to 6.4 % on the outpost,
  the survey cone and the floor grate). A new object has no `ground_mm`; an older one's is left in
  its object.json and read by nothing, and a recipe's measure node that sets it reads without it
  (`recipe.RETIRED`). A measure already passed stays passed; one run again judges the base too.

## Milestones

### M1 The pipeline in the engine, project-independent

In two: **a**, the engine's side (done 2026-12-05): the files here, `project.py`, nothing of Sands'
in the code, tested here and against Sands' objects; **b**, Sands' side: its `modelling.json`, its
`pipeline.py` and `app.py` as launchers, its `review-sheet.py` too, its skill, merged after the
engine's branch.

- Move D2's files from project-sands into `ghost-engine-source/tools/modelling/` with their
  history noted in the commit (a copy at Sands' commit, named).
- `modelling.json` (D3): read once, with a clear error naming the missing key; Sands' written with
  today's paths and the Field Kit paragraph (`pipeline.py`'s `DEFAULT_STYLE`), Cities' left until
  Cities uses it.
- Every Sands path, the style paragraph and `REPOSITORY` replaced by the project's file and the
  project's root (`--project <folder>`, defaulting to the folder the command runs in).
- Sands' `pipeline.py` and `app.py` become launchers of the engine's (D4), found at
  `../project-engine` from its main checkout and `../../../../project-engine` from a worktree (Sands'
  CLAUDE.md, "Build, run, verify"); its `prop-modelle` skill names the engine's tool.
- Verified: the 45 tests pass in the engine against a scratch project; in Sands, `status` of every
  object reads as before it moved, condition for condition, in the main checkout and in two model
  worktrees; the app lists the same objects; a scratch object walked from brief to build with no
  drawing; a set's build of two models assembled in Blender as before.

### M2 The editor knows the pipeline

- Editor commands (editor-commands.md, `CommandRegistry`): list the objects and their steps, read
  one, approve, note, run a free step, place; the drawing steps only with their spend flag (D6).
  They reach agents through the agent server and the ghost-engine MCP tools like any command.
- Place: the step puts the model into the open scene as an object of its own, at a position given
  or beside the object it replaces, through the scene's own commands, so no one edits `scene.json`
  by hand; a set places its parts as its assembly says.
- The editor starts the app for the open project and opens it; how an installed editor carries the
  tool and its Python (PIL, numpy) and finds Blender on macOS and Windows is decided here, with the
  user.
- Verified: each command run through the agent server and its answer checked; a model placed in an
  editor of its own and found in the scene by `list_objects`; the same on Windows.

The way (the user, 2026-12-05, "2", choosing C++ editor commands over MCP tools in Python alone, which
were proposed for being lighter): the commands are the editor's, in `CommandRegistry`, so the
palette, keys, the agent server and the MCP tools all have them. In stages, each committed,
verified in an editor of its own on Windows and reported:

- **a, the way in, and reading.** The editor finds the pipeline (in a development build the
  engine's checkout it was built from; an installed editor carries `tools/modelling/` in its
  Resources, copied at build as the SDK is) and Python 3 (`python3`, then `python`, on PATH, or a
  setting), and runs the pipeline's CLI through `Process` on the open project, reading its JSON.
  Read-only commands: `list_models` (each object, its next step, its steps' conditions, its branch),
  `get_model` (one, as `status --json` reads it). A missing Python, Pillow or pipeline is told in
  the answer, never a crash.
- **b, the user's word and the free steps.** `approve_model_step` and `note_model_step` keep words as
  the CLI and the app do; an approval from the agent server needs the user's own words (an agent
  never approves for the user, the rule the skill keeps). `run_model_step` runs a free step (look,
  build, measure, bake, review, place) without blocking the frame (a `PendingCommand`, the run on a
  thread, its log lines followed); a drawing step is refused without its spend flag (D6).
- **c, place into the scene.** `place_model`: the pipeline's place step copies the model into the
  project's models, then the editor makes the object through `create_object`'s path (one undo step,
  saved at once), a MeshRenderer of the model, at a position given or beside an object named; a set
  places each part where its `assembly.json` says, children of one object of the set's name.
- **d, the app and the docs.** `open_modelling_app` starts the app on the open project (a free
  process, `Process::StartFree`) and opens it in the browser; the palette lists the commands that
  need no argument; the README, the skill in Sands and this plan say how.

### M3 Seen in the engine (decided after M1 and M2)

- The review and the 3D viewer drawn by the engine's renderer in the game's light, in the app or in
  a panel of the editor's own; the choice, and whether the app becomes an editor panel, made with
  the user once M1 and M2 have been used.

The way (the user, 2026-12-05, "2, canlı 3D"): the app's 3D viewer becomes a live picture from the
engine, turned by a finger or the mouse, the model standing in the game's own light, instead of
three.js. (Offered beside it: still pictures shot in the game's light at review, and the pipeline as
a panel of the editor; not chosen.) Measured first, in an editor of its own with Sands open: the
Scene view, its camera turned by `set_editor_camera` (26 ms) and read whole as a PNG from
`/screenshot?view=scene` (261 ms, 1.9 MB), gives 3.5 pictures a second, in the game's light and
shadows but with the editor's grid over the ground: too slow to turn by hand, the PNG of the whole
window the cost. In stages, each committed, measured and reported:

- **a, a frame fit to stream.** The agent server answers a smaller picture fast: JPEG at a width
  asked (`/frame?view=scene&width=960&quality=80`, from the same capture the screenshot reads), and
  the Scene view drawn clean for it when asked (no grid, gizmos or selection outline). Measured:
  pictures a second, bytes, and the time from a camera command to the picture that shows it, against
  10 a second as the goal.
- **b, a model on show.** `view_model`: the object's model shown in the open scene for viewing
  without being saved into `scene.json` (an object of the editor's, drawn by the game's renderer
  with the scene's light, standing where asked or on a clear patch), its camera orbiting it; and
  taken away. Which way the engine lets an editor draw such an object is found first; the scene file
  is checked unchanged after. Done: an object of the run's world (`IGame::ShowObject`), standing where
  asked, beside an object or where the camera looks (Log).
- **c, the app's viewer.** The app's 3D panel shows the engine's pictures when an editor with the
  project is reachable (its port in the app's settings, or found), sends drags and the wheel as
  camera moves and draws each picture as it comes; three.js stays for when there is no editor.
  Measured on the phone over Tailscale as on the PC.
- **d, the docs and the merge.** The README, the skill, this plan; the editor built and the viewer
  tried again on master before the push.

### M4 The pipeline a panel of the editor (D7)

The panel is the browser app's every part, drawn by the editor's UI. What the app has today, which
the panel must have before the app goes: the objects of every worktree, each with its steps as dots
and its next step; a step's view (the brief and the parts breakdown as text; the ideas to pick from;
the look, and a set's look with its parts' boxes, a box dragged over it making a new part; the sheet
with its centimetre grid; the close-ups; the measure's overlay and its table, its accepted
disagreements; the review's wipe, blend, sheet and model with its slider and grid; the build, bake
and place models in 3D); the side (the step's condition and why, how it passed and on whose word,
its numbers, Run for a free step and its running or failed job, Approve with a word, Pick this,
Fix with a note, the notes, a set's parts and assembly, the log); new object and new part forms; and
what Claude does outside it shown within seconds, never while something is being typed.

Where it stands: the Scene view's right column, where the Hierarchy and Inspector are, as the chat
panel takes it, wider and its edge dragged; the Scene view beside it shows the model on its 3D steps
(`view_model`, M3 b), and a picture opens over the viewport when it needs the room (the sheet, the
review). Opened by a button on the top bar, a key and a command (`open_modelling_app` keeps its name,
editor-commands.md, and opens the panel). Pictures are read on a thread and drawn as textures at the
panel's size; the pipeline's status is read through M2's commands on a thread, every few seconds
while the panel is open. In stages, each committed, verified in an editor of its own on Windows with
Sands open and reported; the browser app keeps working until e:

- **a, the panel and its list.** The column, its button, key and command; every worktree's objects
  (the app's reading, D5), each one's steps and next step; an object and a step chosen; the side's
  text: condition, why, passed, numbers, notes, the log. Verified: the panel's objects, steps and
  conditions read the same as `list_models` and the app for every object, and the frame's time with
  it open measured.
- **b, the pictures and text.** Ideas, look, a set's look with its parts' boxes, the sheet and its
  grid, close-ups, the measure's overlay, table and accepted disagreements, the review's wipe and its
  modes, the brief and parts as text (headings, paragraphs, lists, tables, code). Verified: each
  step of a set, a part and a single object shown, a picture opened over the viewport, the memory a
  4K sheet takes measured.
- **c, the user's word and the runs.** Approve with a word, Pick this, Fix with a note, Run with its
  job's state, a new object, a new part dragged on the look, the assembly; each through M2's
  commands as the user's own press. Verified on a scratch object: each press read back in
  `object.json` and its log, as the app's were; a drawing step refused without the spend flag (D6).
- **d, the model in the Scene view.** The build, bake and place steps show their model by
  `view_model` beside the panel, turned by the Scene view's own camera; taken away when the step or
  the panel closes; place from the panel (`place_model`). Verified: the scene file unchanged after,
  the shown model listed and gone.
- **e, the browser gone.** `app.py`, `app.html`, `engine_view.py` and their tests taken out of
  tools/modelling; Sands' `app.py` launcher, its `prop-modelle` skill and art guide naming the panel
  (a Sands branch, merged after the engine's); the README; the app's process stopped. The agent
  server's `/frame` stays (the engine's, not the app's).

### M5 The model on a stage (D8)

One stage, **a**: `GameHost` holds a second game beside the project's, an engine `SceneGame` on a
scene the editor writes in its own folder (`Constants::ModelViewDir()/stage/scene.json`: a grey
floor, a sun, a plain sky and fill), and while it is shown draws it in the Scene view in the game's
place, through a camera of its own; meanwhile the game is not drawn, picked or dragged, and keeps
its own camera. Its state is the host's file's, not members of the class modules compile against
(no ABI step). `view_model` shows into the stage, the model at its middle unless a position is given
(`beside` no longer used: the stage holds nothing else); `shown: false`, the panel letting go and the
project closing hide it. The panel shows its build, bake and place models there during a run too.
Verified in an editor of my own on Windows with Sands open: `scene.json` unchanged, the game's
`list_objects` without any "(viewed)" object, the game's Scene camera where it was before and after,
the stage's frame captured.

### M6 A node shows its model as it is now

The user, 2026-12-09: "burdaki node'larda, modelin referans'ı yerine son halinin bir resimini
göstersek?", and of the ways put to them, the editor's own render. `pipeline.py list` gives each
object its `model`, the bake's `.glb`, else the placed one, with its time (`spaces.ModelOf`). The
editor draws it (`EditorUIProjectSceneModellingRenders.cpp`): one object every 0.3 s while the
objects' map is open and the game is not running, each in one frame on a `SceneGame` of its own
loaded from the stage's scene (D8, `WriteModelStage`), the model copied into
`Constants::ModelViewDir()/renders/` under a name of its version, drawn into a `GameRenderTarget`
of 640 x 340 presented into a framebuffer of its own, until `PictureCompleteness` says it is whole
(the meshes read at once between), once to read its box and once framed on it from the stage's
angles, then written as a PNG beside it (`<object>-<version>.png`, the older versions removed); the
node shows it in the look's place (`get_state`'s node `render`, `renderShown`; `renders` counts).
Nothing of the drawing outlives its frame, and nothing is written into the project.

## Acceptance

- A project other than Sands can make an object with the engine's pipeline and nothing of Sands'.
- Every object Sands has in the pipeline reads, runs and approves as before the move, from every
  worktree, and the editor's panel shows them all (M4; until then the app).
- An agent lists, approves and places through editor commands, and a placed model is in the scene
  without anyone editing `scene.json` by hand.

## Log

- 2026-12-05: planned. The pipeline had grown in Sands since 2026-12-03 (G80 to G82 k): the steps,
  the measure, the app with every worktree's objects, the design steps, sets and parts; about
  4,700 lines of Python, HTML and tests, plus the kit and two tools. More than fifteen models were in
  it at once (the crew post, the pipe junction, the plot stake, the job arrow, the office campus's
  eight buildings, the Sand Kart), which is why D4 holds the move to launchers and unchanged files.
- 2026-12-05, M1 a at "Evet, M1'e başla": the pipeline copied from project-sands at 2361629f
  (`tools/art/anymachine/pipeline/`, with `tools/art/review-sheet.py`) into
  `ghost-engine-source/tools/modelling/`, LF. `project.py` reads a project's `modelling.json`
  (unknown keys refused, defaults under `modelling/`), finds the project (`--project`,
  `$MODELLING_PROJECT`, or up from the working folder) and lets a worktree without its own file read
  with its project's (`Alike`: the app's other worktrees, cut before Sands writes one). Every Sands
  path, the Field Kit's style, the brief's palette line, the drawing tool's path and the Blender
  path now come from it; the app serves the project's modelling folders only. Verified: 50 tests pass
  (45 moved, 5 for the project); in four Sands checkouts (the main one, the pipeline's, the office
  model's, the survey cone's) every object's status, step for step with its whys, next step and
  output paths, read the same through Sands' pipeline and the engine's with a Sands
  `modelling.json` (17 readings); the engine's app over Sands listed the same 17 objects from
  their branches as the user's running app (one had moved on a step between the two reads), served
  the toolbox's review picture and refused a file outside the folders. D2 revised (kit and drawing
  tool stay the project's).
- 2026-12-05, M1 b at "Evet, M1 b'ye geç", in project-sands on `claude/anymachine-pipeline`: its
  `modelling.json`; `tools/art/anymachine/pipeline/pipeline.py`, `app.py` and
  `tools/art/review-sheet.py` launchers of this pipeline through its `engine.py` (`$GHOST_ENGINE`,
  else `project-engine` beside a folder up from it, so the main checkout's sibling from any worktree;
  a clear error naming where it looked when neither has the pipeline); the moved files taken out
  there; its two scripts that imported the pipeline's modules (the depth trial, the plot stake's
  profile) importing these through `engine.Use()`; its skill and art guide pointing here. Verified:
  every object of the Sands checkout read the same through its old pipeline (a copy at its HEAD) and
  through the launcher (6 of 6); `review-sheet.py` through the launcher rendered the toolbox's
  review (29 s); `engine.Use()` loaded `core` and `measure` and read the plot stake's paths; the
  user's phone app restarted through the launcher (17 objects). Until the engine's branch is merged,
  Sands' launchers need `GHOST_ENGINE` pointing at this worktree: hence the engine's merge first.
- 2026-12-05: M1 merged at the user's "birleştir": engine 0e34da7f (no editor build: nothing it
  reads changed), the engine's main checkout fast-forwarded; Sands 108db49d. The phone app runs from
  the engine's master through Sands' launcher.
- 2026-12-05: two measure fixes the models in Sands waited for (c21138b0): a flat object's elevation
  takes its scale from its width (the forecourt's water slab, 80 to 120 mm off at its ends, now
  fits there), and the crew post's view finding (Sands 206a2f30, never on Sands' master) for a thin
  part over a view and a label under it. M2's way chosen by the user ("2": C++ editor commands) and
  split into stages a to d.
- 2026-12-05: the measure fixes left on Sands' model branches ported (the office's "solid", the Sand
  Kart's turned plan and "drawn"/"hole_differs", the crew post's thin part), merged as 375d7587,
  which was pushed onto a master the crew post's session had just moved without checking the
  merge's exit: its markers stood on master three minutes, settled by b37e7b59 (a merge is now
  pushed only when `git merge-tree` exits 0). Then a view's contact shadow no longer joins it to
  the next on the sheet (the outpost's, 87b67f36).
- 2026-12-05, M2 a at "Evet, birleştir ve M2 a'ya başla": `list_models` and `get_model`
  (`EditorUIProjectSceneModelling.cpp`, registered through `RegisterCommands`' own `add`). The
  editor finds the pipeline at `$GHOST_ENGINE`, else, in a Debug build, the checkout it was built
  from (`GHOST_ENGINE_SOURCE_DIR`, so a pipeline fix merged there needs no new build), else its
  Resources' `tools/modelling/`, which every build copies; and a Python 3 with Pillow and numpy:
  `$GHOST_PYTHON`, else `python` and `py -3` on Windows (`python3` and `python` elsewhere). It runs
  `pipeline.py --project <the open project> list --json` (new) or `status <name> --json` on a thread
  of its own and answers from there. Verified in an editor of its own (build 1238, port 9091) on
  the pipeline's Sands worktree, through the agent server: `list_models` listed its 6 objects in
  0.4 s with every step's condition, `get_model toolbox` read its size, budget, 11 steps and its
  review passed in the app; an unknown object answered ok false with the pipeline's own words, a
  missing or extra argument was refused (400); started with no Python on its PATH and a wrong
  `GHOST_PYTHON`, `list_models` answered ok false naming each one tried and `GHOST_PYTHON`. Sands'
  worktree unchanged after.
- 2026-12-05, M2 b at "Evet, M2 b'ye geç": `approve_model_step` (the user's own words required,
  never empty, kept with `"via": "editor"`; a choice for the ideas), `note_model_step` and
  `run_model_step` (`spend` only on the user's go-ahead for a drawing), each answering the step's
  row and the object's next step from `pipeline.py ... --json` (new on run, approve and reject;
  approve gains `--via editor`). A second change of an object while one runs is refused. Verified in
  an editor of its own (build 1238 again, port 9091) on a scratch object in Sands' pipeline worktree,
  removed after: a note put its brief to mend with the note open; empty words were refused; the
  user's words passed it, kept with the date and `via: editor`, next ideas; an approval of the look
  (a numbers' step) was the pipeline's refusal; a step name not in the list was refused (400); the
  ideas without spend were refused for their cost and drew nothing; the build before its turn was
  refused naming the pending ideas; of four notes sent at once one landed and three were refused as
  the object was being changed. test_pipeline.py's 55 tests pass, one new (the CLI's JSON answers).
- 2026-12-05: a long view drawn tall enough keeps its height's scale (the archive: its width took in
  its doors, 4.6 % large), put on master alone as 269b6137 so M2's C++ stays on the branch.
- 2026-12-05, M2 c at "geç": `place_model`. On a thread: the object's status, and its place step run
  (its model copied into the project's models, the step left waiting for the user's word); then, on
  the main thread (a list of work `UpdatePendingCommands` runs every frame, shared so a thread that
  outlives the scene hands its work to nobody), `create_object` run as a front end runs it: a
  Transform at the position, or beside a scene object past its side by the model's length, turned
  about up, and a MeshRenderer of `models/<asset>.glb`; one undo step, saved. A set with `parts`
  is an empty object of its name with each part a child where `assembly.json` puts it, the sheet's
  axes turned to the scene's (along x, up y, across -z), each part's model placed already. Verified
  in an editor of its own (build 1238, Sands built in it by `trust_code`, 159 objects) with scratch
  objects, removed after: a copy of the toolbox put beside Garage Prop 8 (at -53.6, 0, -73.5) landed
  at -52.54, 0, -73.5 turned 90 degrees, its MeshRenderer `models/prop-scratch-box.glb`, the model
  copied into `assets/models/`, its place step pending; a lone object's parts, an object whose
  earlier steps were not through, and position with beside were refused; a scratch set of two
  adopted parts at (-0.5, 0.2, 0) and (0.6, -0.3, 0) turned 90 put at (-50, 0, -70) gave its parts at
  (-50.5, 0, -70.2) and (-49.4, 0, -69.7), the second turned 90; undo took each object back (162 to
  159). The editor saving the scene wrote it anew in its newer format, so `scene.json` was put back
  as committed after.
- 2026-12-05, M2 d at "geç": `open_modelling_app` (port, host, open): when nothing listens at the
  address, the app is started on its own (`Process::StartFree`, it outlives the editor) and waited
  for up to 10 s, then opened in the system's browser (`LocalDataService::OpenWithSystem`, on the
  main thread); 0.0.0.0 refused. Needing no argument, Cmd+K lists it. The README has "In the
  editor"; Sands' `prop-modelle` skill places with `place_model` and names the commands. Verified
  (build 1238, port 9091, Sands open): the commands listed with their arguments; the app started on
  8775 and served the project's 17 objects of every worktree; a second call found it running; 0.0.0.0
  was refused. The started app and the editor were stopped after, Sands' worktree clean. M2 done,
  not merged: the merge builds the editor on master and runs the commands again there first.
- 2026-12-05: M2 merged at "birleştir" (engine 39f6a130, built on the branch with master merged in
  and recorded verified, so pushed at once; Sands 579d5a8f for its skill); the main checkout's
  editor built again at "Evet, derle" and opened, the commands in it (it closed a window another
  session had opened from that checkout).
- 2026-12-05, M3 planned at "2, canlı 3D", after measuring the Scene view's whole PNG at 3.5 a
  second.
- 2026-12-05, M3 a at "Evet, başla": `/frame?view=scene&width=&quality=` on the agent server (the
  frame only copies the game's presented pixels, `GameHost::ReadGameRgb`; the server thread shrinks
  them by a whole factor and writes a JPEG, `EncodeShrunkJpeg`, beside `EncodeShrunkPng`, the two
  taking turns with stb's one flip setting), and `set_scene_overlay` (the grid, the selection's box
  and gizmo, colliders, cameras and the game's gizmos hidden or shown; kept for the process,
  `GameHost::SetEditorOverlayShown`, so the class's size stays as modules know it). Measured in an
  editor of its own (its view 1280 x 716) with Sands open, the camera turned by `set_editor_camera`
  before each picture: the whole PNG 3.5 a second (1.7 MB); a frame at width 960 (whole factor: 640 x
  358) 17.5 a second, 24 KB; at 1280, 9.3 a second, 121 KB; still, 21.9 a second. The frame shows
  the world alone in the game's light and shadows, no grid. The goal of 10 a second is met at the
  view's half size.
- 2026-12-05, M3 b at "Evet, b'ye geç": `view_model`. The way found: an object a run spawns
  (`SceneService::SpawnEntity`) lives in the run's world alone, listed dimmed, drawn, never in the
  authored scene and so never saved, gone with the next load or Stop; `IGame` gains `ShowObject` and
  `HideObject` to make one from the editor (read as `CreateObject` reads an object, the reading now
  shared), so the module ABI is 193. The command finds the object's bake in its status on a thread;
  on the main thread copies the baked GLB into the editor's own asset root (`Constants::
  ModelViewDir()`, `work/model-view/shown/<asset>.glb`, rescanned at once by the new
  `AssetService::RescanAssets`, read again when a later bake is copied over it), so nothing is
  written into the project; shows it at position, beside an object or where the Scene camera looks,
  turned; puts the camera on it (a quarter turn off its front, 18 degrees up, 2.2 times its largest
  side back) and answers its focus and distance for orbiting; the model shown before goes first, and
  `shown: false` only takes it away. A set's parts are shown from their bakes where its assembly puts
  them. Verified in an editor of its own with Sands' worktree open: the air tanks shown beside Garage
  Prop 8, its bounds the bake's (1.75 x 1.44 x 0.66 m), `run` true, undo depth 0; orbited by
  `set_editor_camera` and read by `/frame` with the overlay hidden: the model in the scene's light and
  shadows from four sides; `shown: false` took it away; shown again and the editor sent Home (which
  writes back the scene it holds): `scene.json`'s hash unchanged, the worktree clean. Not driven: a
  set's parts, as no set has an assembly yet (the refusal saying so was checked).
- 2026-12-05, M3 c at "Evet, c'ye geç": the app's viewer gains a "game" switch beside clay, wire and
  grid. The app (`engine_view.py`) finds an editor by the endpoint files every agent server writes,
  one with a worktree of the project open, and only the user's own: a window a session opened for
  its work (its data under the workspace's `editors/`, or built in a worktree) is never taken
  unless `--editor <port>` names it, so a session's Scene view and camera are not pulled from under
  it. The page never reaches the editor (its agent server is 127.0.0.1's and wants `X-Ghost-Agent`):
  the app passes on `/api/engine/view` (set_view scene, set_scene_overlay off, `view_model` with
  the file the page shows, from the worktree that holds the object's drafts: `view_model` gains
  `model` and `size` for it, and a model now stands where the one before it stood, not at the
  camera's focus, which is its middle), `/api/engine/frame` (the Scene view as a JPEG, a camera
  move riding in the same request: one round trip a frame, for the phone) and `/api/engine/hide`.
  A drag turns about the model, the wheel or a pinch brings it near; without an editor the switch
  is off with why, and three.js stays. Measured through the app with the editor of its own (view
  1280 x 716): showing a model 0.1 to 0.7 s; a camera move and its frame 12.5 a second (81 ms) at
  640 x 358, 19 KB; standing still 17.7 to 20.4 a second in the page; the page showed the air tanks'
  bake on the sand in the game's light and turned it by a drag. Sands' `scene.json` unchanged. Not
  measured: the phone over Tailscale (needs the user's hand). Found on the way: two pages with the
  switch on take turns with one editor, the later view replacing the earlier.
- 2026-12-05, M3 d at "Evet, d'ye geç": the README's editor table has `view_model` and
  `set_scene_overlay`, `/frame` and the app's **game** button; Sands' `prop-modelle` skill names
  it. origin's master (the measure's fix 17d1718e) merged into the branch; the merged editor
  built (1238) and tried again with Sands' worktree open: a move and its frame 12.6 a second at
  640 x 358, the page's game view 19.3 a second standing still, `scene.json` unchanged after Home.
  Merged into master on the word "Evet, d'ye geç" (d is the merge). The module ABI is 193: every
  project's module is built again on its next open, and the main editor wants building.
- 2026-12-05, Sands' G85 b and c carried in (branch `claude/sand-kart-model-90932d`): what the Sand
  Kart's branch had changed in the pipeline while it lived in Sands, at the user's "Üçünü de yap" and
  "Evet, yerleştir", moved into tools/modelling for its merge. The measure keeps where it laid each
  view (`laid`, `sheet_size`) and review-sheet.py `--measured` lays the model there (a plan drawn
  turned had run off the sheet); a vehicle's build checks its wheels against its body at rest and
  steered to its lock (`clearance.py`, object.json's `wheels`); the review fits each close-up to its
  cut (`register.py`, a panels.json with `"cameras": "cut"`); a vehicle's place step writes the parts
  a game's rig draws with their own small maps and its rig.json (`place_vehicle.py`, object.json's
  `rig`). test_pipeline.py 62 tests OK.
- 2026-12-05, a part stands more than once (the Field Office campus's session, at the user's "Düzeltmeyi
  bekle"): the forecourt's side stands before each wing, one model at (10, 8.83, 0) and at (-10, 8.83, 0)
  turned 180, and assembly.json kept one place a part. `pipeline.py assemble ... --again` adds a place;
  a part's entry is one place as before or, for more, a list (`Object.Places` reads either);
  assemble.py imports the model once a place (its empties name, name#2), and the app's Assembly card,
  `status`, the editor's `place_model` and `view_model` take every place. Verified: 63 tests OK (one
  new); Blender's assemble.py on the air tanks' bake placed twice 10 m apart, one turned: 11,988
  triangles (twice 5,994), its box 11.75 m; the editor built (1240). Not driven: `place_model` of a
  set with a part twice, as no set in a worktree here has an assembly.
- 2026-12-06: the phone's game view tried by the user over Tailscale: "okaydir çalışıyor". Then
  "neden hala browser üzerinden devam ediyoruz? editor'e taşıyalım demiştim ben": the panel D1 had
  left to M3 had been offered there beside the live view and not chosen, and that the browser stayed
  was not said plainly at each stage's end. M4 planned (D7, D5 revised) at "olur. tarayıcı da
  kalkabilir, şimdilik telefona gerek yok".
- 2026-12-06, M4 a at "Evet, a'ya başla": the panel and its list. `spaces.py` holds what the app read
  (every worktree's objects, each read where its work is newest; one object as shown), moved out of
  `app.py`, which uses it until e; `pipeline.py list --everywhere` and `detail <name>` print it. The
  panel (`EditorUIProjectSceneModelling.cpp`) takes the Scene view's right column while open, its
  left edge dragged; the top bar's cube (`icon-new-5`), Ctrl+Shift+O and `show_modelling_panel`
  (`object`, `step`) open it; its readings run on threads every ten and five seconds and wake the
  editor when they land; `get_state`'s `editor.modelling` says what it read and drew. The chosen
  object's card is laid out once and again only when a reading says something new: wrapping its
  forty log lines every frame had cost 5.4 ms. Verified in an editor of its own (1241, port 9100) on
  the pipeline's Sands worktree: its 17 objects, next steps and every step's condition the same as
  `list --everywhere` from the main checkout and the user's running app (two read from this
  worktree's copy on a tie, as the app reads its own checkout's); a row clicked chose the archive, a
  step clicked chose measure, the key shut it; the list read in 3.1 to 3.6 s, an object in 2.8 to
  3.3 s; over 20 s open, four readings and one layout, its drawing 1.1 ms a frame (at most 1.8), the
  frame 8.3 to 8.5 ms open and shut alike; 64 tests (one new); the worktree's files unchanged.
- 2026-12-06, M4 b at "Evet, b'ye geç": the pictures and text. Each step's view is laid out with the
  card (`EditorUIProjectSceneModellingView.cpp`): the brief and parts as text (headings, paragraphs,
  lists, tables with columns sized by their widest cell, code); the ideas two to a row, the picked
  one marked; a part's look over its set's with its cut boxed strong, a set's look with every part's
  box; the sheet with its centimetre grid (`pipeline.py grid <name>`, `spaces.Grid` moved out of
  `app.py`, read on a thread once a sheet, about 7 s); the close-ups; the measure's overlay, its
  table (accepted bands amber, swapped views said) and accepted disagreements; the review's wipe,
  blend, sheet and model, the wipe dragged, the grid over the sheet's half. A picture is decoded on
  a thread (stb, two at once), box-averaged to 2048 on its longest side for the card and 4096 over
  the viewport, uploaded with mipmaps, and let go when not drawn for 15 s. A click on a picture or
  its `open` button opens it over the viewport, with the same buttons and `close`;
  `show_modelling_panel` gained `picture`, `grid`, `review` and `wipe`, and `get_state`'s
  `editor.modelling.pictures` lists every texture, its size and megabytes. Verified in an editor
  of its own (port 9100) on the pipeline's Sands worktree: a set (the campus, its look with its
  parts' boxes, opened over the viewport), a part (the archive: its brief and the set's own text,
  its measure table with two accepted bands, one view swapped) and single objects (the toolbox:
  parts table, sheet with its five views' grid, close-ups, review in wipe with the line dragged
  to 0.25 and 0.35; the crew post's ideas, one clicked open and closed by hand); a part's look on a
  scratch part of the toolbox made and removed. The toolbox's 5504 x 3072 sheet: 1376 x 768 in the
  card, 5.4 MB, and 2752 x 1536 over the viewport, 21.5 MB (the review's two halves 43 MB), each
  read in 0.07 to 0.13 s; with it open and its grid drawn the panel's drawing 1.7 ms a frame (at
  most 2.4), the frame 8.3 ms (at most 9.0); 64 tests.
- 2026-12-06, M4 c at "Evet, c'ye geç": the user's word and the runs. A press in the panel runs the
  same function as its command (`approve_model_step`, `note_model_step`, `run_model_step`, and the
  new `new_model` and `new_model_part`) on a thread, via `panel`, with `everywhere`: the object read
  in the worktree where its work is newest (`pipeline.py ... --everywhere`); it is logged as
  `[Command] <name> (panel)`, and its answer clears the fields, chooses a made object and reads the
  card again. Approve takes a word or none (`--via panel` needs none, as the app's did); Pick this
  on each idea; Fix with a note; Run on a free step, its button resting and counting seconds while
  it runs and every button of that object resting with it; a drawing step has no Run, only the line
  that Claude runs it once the user says so in chat (D6). + New opens the object's form (name,
  title, size, budget), a box dragged over a set's passed look opens the part's form with its cut;
  the forms are `spaces.MakeObject` and `MakePart`, which the app uses too. A set's parts to place
  steps show its assembly (at, turn; unplaced in red). Choosing a row or a step puts a form away.
  `ghost-mcp.py` reads and writes its pipes as UTF-8: on Windows its stdin was read in the code
  page, and a Turkish word typed through it was stored as "onayÄ±". Verified in an editor of its
  own (port 9100) on the pipeline's Sands worktree with a scratch object: + New made scratch_crate
  (0.6 x 0.4 x 0.4 m, 3000) and `object.json` read back; an empty note refused in red, a note kept;
  the brief approved with no word (`via: panel`); idea-02 picked on "ikincisi güzel", both kept;
  ideas run without the spend flag refused ("costs money: run it again with --spend once the user
  has allowed it"); look run, "running... 0 s", passed on its numbers in 0.3 s; a box dragged over
  the look opened the part's form at 359, 268, 601, 470, and "Make the part" made scratch_panel
  (0,5 typed with a comma read as 0.5) with its parent and cut; the assembly listed it at 0.05, 0,
  0.3, turned 90; each press a `[Command] ... (panel)` line; the + New form put away by a row
  chosen. The scratch objects and their pictures removed; 65 tests (one new).
- 2026-12-06, M4 d at "Evet, d'ye geç": the model in the Scene view. While the panel shows a build,
  bake or place step, its model (the build's check model, the bake, the placed model or else the bake
  it places, read in the worktree where the object's work is newest) stands in the Scene view by
  `view_model` (`model`, `size`), never saved; a new object's first showing puts the camera on it,
  and moves the focus right by half the panel's width so the model stands in the middle of what the
  panel leaves; another step of the same object, or its model made again, keeps the camera where the
  user turned it. It is taken away when another step, object or a form is shown, the panel shuts, or
  the game runs (shown again after Stop). The place step has "Place it in the scene" when the object's
  work is in the open project's own checkout (`place_model`, logged as `(panel)`): on the camera's
  left of the shown model, past its length, and the camera drawn back to see both; elsewhere it says
  which branch to place it from. `get_state`'s `editor.modelling.view` says the file shown, the
  scene's objects showing it and why not. Verified in an editor of its own (port 9100) on the
  pipeline's Sands worktree: the toolbox's bake shown and framed beside the panel, build swapped the
  model with the camera kept, review took it away; place showed `assets/models/prop-toolbox.glb`;
  `scene.json`'s SHA-1 the same before and while shown (226a9495); the press made `toolbox` on the
  shown one's left as the camera looked, both in view, its place step waiting for the user's word; undo took it away
  (146 entities, none of the toolbox; the file's other differences are the editor's version-3 writing
  of the committed version-2 scene); the panel shut, `toolbox (viewed)` was gone from the 159
  objects; the crew post (3.5 m) shown and framed from the main checkout (`master`), nothing written there;
  Play took it away and Stop brought it back. The toolbox's `object.json` and the scene put back from
  git after; 65 tests.
- 2026-12-06, M4 e at "Evet, e'ye geç": the browser gone. `app.py`, `app.html` and `engine_view.py`
  removed from `tools/modelling` with their tests (`AppTests`, eleven, and `EngineViewTests`, two), and
  `project.Served`, which only the app read; a `modelling.json`'s `served` is a retired key, still
  read in a checkout cut before and nothing done with it (the first build refused master's, which
  has it: the panel said so, and the retired key mends it, a test with it). `open_modelling_app`
  keeps its name and its `port`, `host` and `open` (described as no longer used) and opens the panel
  as `show_modelling_panel {"show": true}` does; its answer keeps `url` (""), `started` (false) and
  `processId` (0), with `open`. `view_model`'s description names the panel. The README's "The app"
  became "Sets" (the parts and assembly it described) with a line on the app's removal. No app was
  running (8765 was another session's `http.server`, left alone). Sands' side on
  `claude/anymachine-pipeline`: its `app.py` launcher and `.claude/launch.json`'s
  `modelling-pipeline` removed, `modelling.json` without `served`, the `prop-modelle` skill and the
  art guide sending the user to the panel. Verified in an editor of its own (port 9100, build 1241)
  on the Sands worktree: `open_modelling_app` with no arguments, with the old three and with host
  0.0.0.0 each opened the shut panel (`editor.modelling.open` true), started nothing, logged
  `[Command] open_modelling_app`; the build's Resources hold no app files; the panel lists 17 objects
  of every worktree, master's with `served` in it; 52 tests.
- 2026-12-06, after M4, a set placed as its parts (the user, on the campus's place step making an 88 MB
  model of one piece: "tek parça olması yerine, diğer parçaların birleşimi olsun"). A set's place step
  reads its review, its assembly and each part's `asset` (the part's own place), writes nothing and
  answers its parts, their models and places (`runners.PlaceSet`); `place_model` on a set runs it and
  puts the parts under one object (as `parts` true did, which still puts them without the step); the
  panel shows a set's place as its parts' bakes (`view_model` `parts`) with words that say so.
  Verified on the Sands campus: its place run copied nothing (`assets/models/field-office-campus.glb`
  gone with the first try), listed 7 models in 8 places and waits for the user's word; in an editor of
  its own (port 9100) the panel showed the holder and its 8 parts, `place_model` on the campus put 8
  parts under `field_office_campus` (140 to 149 objects), undone to 140 again; the scene's SHA-1 the
  same after (dc140119) and the campus's `object.json` put back to run 1; 53 tests.
- 2026-12-06, M5 a at the user's "modelin render'ı ve preview'ı ayrı sahnede olsun, oyun sahnesinde
  değil" (D8): the model stage. `GameHost` loads an engine `SceneGame` from the editor's
  `model-view/stage/scene.json` (a 400 m grey floor, a sun, sky `#B9BDC1`, which is the stage's clear
  since the Scene view draws no scene's sky) and draws it in the Scene view in the game's place while
  shown, its camera swapped with the game's, no overlay, no pick or drag; the game is updated with its
  own camera meanwhile. `view_model` shows into it at its middle (`beside` kept, not used); the panel
  shows it during a run too; Place takes it away and places where the game's camera looks. Verified in
  an editor of its own (port 9091) with Sands open: the plot stake's bake and the campus's 8 parts on
  the stage, the game's `list_objects` 140 with no "(viewed)" object throughout, the game's camera
  (focus 0, 112.49, 0 at 5083.8 m) back to the digit when the panel shut, the stage still shown
  through Play, the Scene view during the run and Stop, `scene.json` byte for byte the same. Not
  pressed: the panel's Place (it writes the scene).
- 2026-12-08, a step deciding one model or parts, at Sands' G88 a (the user: "ayrıca tasarıma karar
  verildikten sonraki adımda bir karar adımı olsun, alt modellere bölünsün mü tek model devam mı
  edilsin diye"): `split`, after `look` and before `sheet`, the user's, passing on `--choice one` (no
  parts) or `--choice parts` (refused until one is cut); a part made or taken away after it makes it
  stale. A part's is passed by its set as one model; an object past its look before the step keeps a
  choice read from its parts, passed by history. The editor's split card shows the look, its drawer
  the look to drag a part's box over and One model and Parts; the map's first row now ends at the
  parts breakdown (seven and five) and a list row's dots are closer, twelve in eleven's width.
  `layout.drawerShown` gives the drawer's buttons and the cut picture. Verified: 57 tests; Sands'
  seventeen objects read with the same next steps and conditions as master's pipeline; in this
  worktree's editor (port 9098, Windows) at 1280 x 720 and 2560 x 1440, a check object at its look
  (no drawing spent): Parts refused with no part, a box dragged over the look opening the part's form
  at its cut, One model refused with a part, Parts passing, the part a lane, a second part making the
  split stale, 14 checks at each size; M5 d's map check on Sands (185) and the test project (37) and
  M5 a's waiting check (4) with twelve cards.
- 2026-12-08, an object's kind, at Sands' G88 b (a vehicle designed through the pipeline): `new --kind`
  (prop unless said; vehicle, building, tool, character), the editor's `new_model` taking `kind`. A
  vehicle is named `vehicle-<slug>`, its body the asset, and its place step refuses a rig whose model
  is another. `modelling.json`'s `"kinds"` gives a kind its brief's headings (a file of the project's),
  its ideas' fields under the object's own `"look"`, its model's name and its maps' size; the ideas'
  last sentence is a field, `take`, its default the props' words, so no prompt written before changes.
  The status says the kind. Verified: 62 tests (five new); Sands' seventeen objects read as by master's
  pipeline (with `"kinds"` taken out of its modelling.json for master's, which refuses the key: this
  branch merges before Sands'); in this worktree's editor (port 9098) `new_model` with `kind` vehicle
  made a vehicle with Sands' brief, without a kind a prop, a kind it lacks refused by the schema.
- 2026-12-08, a building placed as the game reads it, at Sands' G88 c (a place designed through the
  pipeline): `modelling.json`'s kinds say how `place_model` puts each (`"place"`: `loose`, `layer`);
  a set put loose stands as its parts at the top of the scene, each `"<name> <Part>"` (its words past
  the set's; the set's namesake part `"<name>"`), where the assembly puts it, turned with the set, not
  children of one object. `pipeline.py wall <name> on` marks a model that stands as a wall: wherever
  `place_model` puts it, `"<its object> Wall"` beside it, a box Collider its size about its middle,
  turned with it, on the kind's layer. `pipeline.py kind <name> <kind>` says an object made before
  kinds again; neither turns anything stale. `list --json` gives each object's kind, wall and size.
  Verified: 64 tests (two new); Sands' seventeen objects with the same next steps; in this worktree's
  editor (port 9098) a scratch project with Sands' campus objects and models, the campus placed loose
  at (-46.67, 0, -40) turned 90 made its eight parts and two walls where Sands' scene has the campus
  placed by hand, to the millimetre, the walls the same boxes turned; with `loose` false the parts
  under one object and the walls beside them.
- 2026-12-08, a hand tool placed as the game holds it, at Sands' G88 d (a hand tool designed through
  the pipeline): a `"kind": "tool"` is named `tool-<slug>`, and its place step (`place_tool.py` in
  Blender) turns and moves the baked model by object.json's `"hold"` (small or broom; its head, handle
  and grip objects; a small tool's `down`, a broom's `rail`) into the frame Sands' `SandsHeldTool.cpp`
  holds it by, writing `tool-<slug>.hold.json` beside it with the head's footprint for the Core's brush
  and a small tool's tips and sole or a broom's socket and grip. A `"hold"` it cannot read is refused.
  Verified: 65 tests (one new); Sands' spoon, spatula, shovel, squeegee, vacuum and auger, each turned
  and moved into a sheet frame and placed, gave back the numbers the game holds them by: four within
  2 mm, the spoon's tips within 7 mm, the auger's socket 13 mm aside and its head 152 mm deep for 147
  (its handle's points read again after a re-export); the others' half widths and depths exactly.
- 2026-12-08, a character placed from its rig, at Sands' G88 e (a character designed through the
  pipeline): a `"kind": "character"` is named `character-<slug>`; it is built and baked as a prop is,
  rigged and animated outside the pipeline by the project's rig (Sands' Tripo, billed, each animation
  the user's), and its place step makes the game's model of the rigged one by the project's character
  tool, `modelling.json`'s new `"character"` (a Blender script: `--model --name --height --front
  --texture-size` and object.json's `"character"` `"options"`). object.json's `"character"` names the
  rigged model and the height; a rig older than the bake is refused. Verified: 66 tests (one new); in a
  scratch project with Sands' `character-from-tripo.py` as its tool, the Desert Sweeper's Tripo
  `animated.glb` placed so gave Sands' `character-desert-sweeper.glb` byte for byte (78 joints, 40,174
  triangles, eight clips), in 9.5 s.
- 2026-12-08, the kinds closed, at Sands' G88 f: the README's kinds table (each kind's model, place step
  and what object.json adds) and a test that walks an object of each kind from its brief through every
  step to its own place step, run dry. Verified: 67 tests (one new); Sands' dry run of each kind below
  its own plan's G88 f.
- 2026-12-08, a building placed met as it is drawn, at Sands' G87 m5 (its buildings' bodies their
  models' own triangles, the boxes kept for its game's rules): a kind's `"place"` may say `"body"`
  (`mesh` or `convexHull`) and `"wallLayer"`. With a body, each model `place_model` puts carries a
  Collider of that shape of its own model on the kind's `layer` (a Collider that names no mesh takes
  its MeshRenderer's), single, loose or under one object; a wall's box goes on `wallLayer` (`layer`
  unless said). The command takes `body` and `wallLayer` too, over the kind's. With neither said it
  puts what it put before. Verified on branch `engine-physics-plan-c36b65`: 67 tests (the place's
  test refuses a body that is no shape and a wallLayer that is no name, and reads the new keys back);
  in that worktree's editor (GE 1247, port 9096) with Sands' kind saying `mesh` and `Footprints`,
  its campus placed loose at (400, 0, 400) made eight parts, each a mesh Collider on `Buildings` of
  its own model, and two walls, each a box on `Footprints` of half size 3 x 2.5 x 8.875 as the
  campus's own in its scene; Sands' check of its scene's bodies passed with them in it (63 meshes
  where 55, 23 boxes where 21); taken out again. A model put alone and a set put under one object
  were built so and not run.
- 2026-12-09, D9: the panel showed Sands' Sand Officer, an object only a sub-session's worktree
  (`nervous-tu-25a198`) had, beside the main checkout's; the user asked for the open project's own
  files only. `spaces.py` reads its own folder (no `git worktree list`, no `Where`, no `Alike` in
  `project.py`); `list` is one listing, `--everywhere` hidden and inert, `new`/`part` take `--panel`;
  the editor's commands lose `everywhere`, the panel's heading and `get_state` their branch, and the
  place step's "placed from that worktree" note goes. Verified: 67 tests (one new: a git worktree's
  object is neither listed, shown nor a taken name); `pipeline.py --project C:/Dev/project-sands list`
  gave Sands' seventeen objects without the Sand Officer, in about 1 s; the editor built.
- 2026-12-09, M6: the user asked for each node to show the model as it is now rather than its look,
  drawn by the editor. `list` gives `model`; the editor draws it offscreen on a stage of its own and
  keeps a PNG a version in its own folder. Verified in this worktree's own editor (9091) with Sands
  open, unbuilt: all seventeen nodes drawn and shown, 640 x 340 PNGs in
  `work/model-view/renders/project-sands-<hash>/`; 68 pipeline tests. Each drawing holds its frame
  140 to 250 ms, and 1.2 to 1.8 s for a model with 2048 textures (the kart, the campus), which are
  block-compressed before the frame goes on: once a version, but a fresh data folder draws all of
  them in its first seconds on the map.
- 2026-12-10, a set's parts against one another and a part's sheet against its set's, at Sands' Sand
  Officer (its two ways of making a part compared, the user's "Oturma kontrolü pipeline'a" and
  "Parça levhası kontrolü"): a set's build runs `fit.py` on its assembled model, each pair of parts
  told (inside share, deepest, nearest) and the pairs object.json's `"fit"` names judged
  (`inside_mm`, `gap_mm`); inside is a majority of fourteen rays meeting the part from behind, within
  its box. A part's object.json may name a `"sheet_reference"` (the set's drawing of it, cut by a
  parts map): its sheet step holds the new sheet against it (`measure.Against`: bands and each view's
  width at the part's size), and `pipeline.py against` does at any time; the measure's overlay is
  shared (`Strip`, `LayStrips`). Verified: 76 tests (four new); on the Sand Officer's assembled set
  the vest 0.3 mm into the body and the head 39.6 mm over it, as the comparison found; on the map
  way's body the vest 51.7 mm into it, failed; the map way's three sheets against their own cuts
  0.0 mm; the first way's body 1.247 m across its hands to its set's 1.307 and its vest 0.29 m deep
  to its set's 0.315 (bands to 52 mm), both before they were modelled.

### 2026-12-10: a model's volume and relief against its drawing

For Sands' Sand Officer, the user's word ("Görsel Kabuk, Derinlik
modeli, Normal haritası, Tripo'dan referans mesh"): `volume.py` (the
sheet's visual hull, the model and a reference mesh in one 5 mm grid,
band by band) and `relief.py` (the model's depth and normals against a
depth map's and a normal map's of its sheet, where the measure laid it),
`pipeline.py volume` and `pipeline.py relief`, judging nothing. Run on
the Sand Officer's set: the head's sections share 94 and 97 % with
Tripo's mesh of the same sheet, the torso 81 to 86 %, the legs 74 %
(the model's 23 % smaller in section than Tripo's, 31 % than the hull's:
legs thinner than drawn); the depth maps read 23 to 30 mm off on the mean
from the front and the back, the side views little (the arm); the
normals 13 to 20 degrees. Verified by `test_pipeline.py` (79 pass: the
hull of a drawn column, an envelope over an open vest, a depth fit piece
by piece).
- 2026-12-13, at the user's word ("dev'de de prod'daki gibi olsun"): a development editor runs the
  pipeline from its Resources' `tools/modelling/` too, as the shipping one does, and no longer from the
  checkout it was built from (`GHOST_ENGINE_SOURCE_DIR` is gone): a pipeline fix reaches an editor with
  its next build. `$GHOST_ENGINE` still points either at a checkout.
- 2026-12-14, at the user's "kaşık modeli neden gözükmüyor?" and "evet, üçünü de yap": small models seen
  on the model stage. The stage's floor had its top at 5 cm, its cube taken for one unit high where the
  engine's is two, so Sands' Issue Spoon (3.2 cm) lay wholly under it and every model stood 5 cm sunk;
  it is at 0 now. A model that goes below the floor is raised onto it (`view_model`'s `lifted`, the
  objects' pictures too): a hand tool placed by its grip goes 2.4 cm below its origin. Its box is read
  from the file (`ModelFileBox`), and the camera looks at that box from 2.2 times its longest side; a
  skinned model is shown by its object's size, as before. Every Scene view's camera comes to 0.1 m (1 m
  before), its near plane coming in with it within a metre. The objects' pictures are drawn again once
  (`RenderRevision`). Verified in an editor of this branch's own with Sands open: the spoon as placed,
  turned 90 degrees, as baked and from 0.2 m, the spatula, the toolbox, the Sand Officer and the campus's
  water wing all whole on the floor; the spoon's picture on the objects' map drawn. Not run: a Mac.
- 2026-12-15, at the user's "bu sayfada mesh'i wired halde görme seçeneği ekleyelim. ayrıca, texture'sız
  görme seçeneği de": two buttons at the model stage's foot, in the card and over the map. Wire draws
  the model's triangles' edges over its surface (the nearest ones, what is behind hidden); Textures,
  on at first, off draws every part in one plain grey with no image, metal or glow. Either alone or
  both, kept from one object to the next while the editor runs; `show_modelling_panel`'s `wire` and
  `textures`, get_state's `layout` the same and the buttons' places. The edges are cyan over the
  model's own colours and dark over the grey, fainter the smaller its triangles are on the screen, so a
  dense model keeps its shape. In the renderer they are RasterDebug's `partEdges` and `plainParts`, set
  by `GameHost::SetModelStageLook` for the stage's picture alone. Verified in an editor of this
  branch's own with Sands open: the buttons clicked on and off, the camera not moved by it; the spoon
  from afar and from 0.2 m, the toolbox and the rigged Sand Officer in the looks. Not run: a Mac.
- 2026-12-17, at Sands' user's "bütçe başta her zaman sınırsız olmalı. model onaylandıktan sonraki adıma,
  build'ten sonraya optimizasyon adımı koyalım. pipeline'da", and of where (asked after the review, or
  straight after the build): "B". A step `optimize` between the build and the measure: the build runs
  the build script with no triangle budget and is judged by its box and faces alone; the optimize runs
  it again with `--budget <object.json's budget>` into `{drafts}/optimize/` and is judged by the budget,
  box and faces; the measure reads the optimized model, and the bake passes `--budget` too and keeps to
  it. A set's or a recipe's optimize takes its build's model as it is (its parts are each cut by their
  own). An object built before the step has its optimize passed as history and its measure reading the
  build's model, so nothing turns stale; its next build asks the optimize again. The editor's panel
  knows the step (its list for the commands, its model on the stage, its history wording). Verified:
  test_pipeline.py, 117 tests, two new; every Sands object on master shows the same conditions under
  this branch as under master, the optimize line apart.
- 2026-12-18, D10, at Sands' user's "point optimizasyonu her şeyden sonra olacak, bunu pipeline'a da
  kaydedelim": the optimize moved from straight after the build to after the review, before the place,
  and made a step the user passes once its numbers are inside its limits. The measure reads the
  build's model; the bake has no budget; the optimize runs the build script with `--budget` and the
  bake into `{drafts}/optimize/` and lays the full model's renders beside the cut one's
  (`review-sheet.py --against`, `{images}/optimize.jpg`); the place (and a character's rig) takes the
  optimized model (`GameModelKey`). A set's optimize is its parts', run and passed when each part's
  has; a recipe's takes its bake. An object optimized straight after its build keeps that order
  (`OptimizedFirst`: its measure on the optimized model, its bake at the budget and the game's model,
  its optimize not run again) until its next build; a history optimize watches nothing. A step that
  passed on a file it reads no more is told stale for it. The editor's panel lists the steps in the new
  order, shows `optimize.jpg` and the optimized model, and places it. Verified: test_pipeline.py, 119
  tests (three new: optimize last, an object optimized first, a set's optimize); every object of
  Sands' master and of the seven Dune Brush part worktrees shows the same conditions under this branch
  as under master.
- 2026-12-20, D11, at Sands' user's "üstten görünüm hatalı, ayrıca alttan çizim de olsun, pipeline'a
  bunu da ekletelim, güncelleyelim": the sheet is eight views, four by two, the bottom plan and a back
  three-quarter view added and the plans asked as true orthographic views on no ground
  (`templates/sheet.txt`). review-sheet.py keeps the layouts (`LAYOUTS`, `ViewsOf`) and finds either;
  the sheet step records an object's (`"sheet_layout"`); the views, grid, measure, volume, relief,
  review and a part held against its set read it, the bottom plan as a plan; `hide` and `accept` take
  it; the editor's grid draws it as a plan. Verified: test_pipeline.py, 132 tests (seven new); twelve
  of Sands' objects drawn as six views (four with hidden views) give the same views and grid under
  this branch as under master, and the plot stake's measure report and review picture are the same;
  a sheet of eight laid from the toolbox's own renders measures within 1.5 mm in every view (the
  bottom plan 0.4 mm) and its review lays all eight.
- 2026-12-21, D12, at Sands' user's "diğer modeller'le eşitleme, için pipeline'a yeni bir adım
  ekleyelim, orda olsun" ("Review'dan sonra", "Setin ortak ölçüleri", "Hep Codex'e düzeltme"): the
  `match` step after the review and before the optimize (`core.py`: `Joints`, `SetJoints`,
  `Matched`, `MatchesNothing`, `MatchProblems`; `runners.Match`, `WriteJoints`, `RunScript(...,
  joints=)`). A part's match is watched for its set's joints alone (`JointsPrint`); its optimize
  reads and cuts the matched model; `--choice none` passes it as built; a set's passes on its parts';
  one model alone passes it by "alone" (neither run nor approved); an object whose optimize passed
  before the step has it as history, asked again at its next build. The editor's panel lists the
  step, shows its model on the stage and `match.jpg`, words its passes, hides Run and Approve for
  one model alone and offers **As built** beside **Approve** for a part. Verified:
  test_pipeline.py, 137 tests (five new, two updated for the new step); all 45 objects of Sands'
  master show the same conditions under this branch as under master, the match line apart (13
  alone, 28 history, the floor channel set's four pending); the worktree's editor (GE 1321) built
  and its panel shown with the toolbox's match ("one model alone: nothing to match") and the floor
  channel basin's (Run match, As built, Approve).
- 2026-12-21, D13, asked by Sands' Observer session after its parts' sheets were mended with Nano
  Banana 3 for faults in the side elevations and the plans: `templates/sheet.txt` gives the left,
  back, right, top and bottom views their own hooks beside them (`pipeline.SheetViewWords`, empty
  ones left out, `"front"` as it was) and says for every object what a view may not show; the sheet
  step tells `numbers["views_agree"]` (`runners.ViewsAgree`, `measure.Agreement`), the status line
  and `pipeline.py views` with it. Checked on the Observer's eight-view sheets of 2026-12-21 in their
  part worktrees, before and after each mend: the foot's stubby plans (turns 2 and 3: 34 to 42 %),
  the dish's round plans (turn 4: 30 %) and the wing's left elevation drawn with its hidden arm and
  hub (run 7: 39 %) are told; the sheets the user passed, the foot's turn 4, the dish's turn 5 and
  the lens's, agree. Not told, being no fault of size: the set's wing cells on its plans, the lens's
  top plan in perspective, the wing's bottom plan drawn as its top turned over (the words' to
  prevent). Told though passed: the set's bottom plan, whose thin wings are drawn too faint for the
  view's box, and the body's plans, 11 to 20 % off where its bottom plan's box takes in more than
  the body. Verified: test_pipeline.py, 145 tests (seven new, one updated); no drawing made.
- 2026-12-21, D12, a set stands its matched parts as matched, at Sands' user's "Önce pipeline'ı
  düzelt": the floor channel set's build, assembled of its four parts, stood the basin as drawn
  (0.149 m high), not as its match built it to the set's joints (0.06 m), the model the game takes.
  A set's build and bake now read a matched part's match model (`Object.AssembledKey`,
  `PartModelKey`; the recipe graph's part node, `combine.PART_FILES`, through the keys
  `assembled_check_model` and `assembled_bake_model`) and watch it, so a part matched again turns
  its set stale; a part passed as built, or with no match, is read as before, its fingerprint keys
  unchanged. Verified: test_pipeline.py, one test new.
- 2026-12-21, D14, at Sands' user's "direkt kaldıralım": the band at the ground taken out of
  `measure.Calibrate` (its readings after the size given by name, so a caller still passing the band
  is refused), `Compare`, `Measure`, `Against`, `Outline`, `volume.Hull` and `Run`, the measure node
  type, the step's runners, the grid's cache and the objects' defaults; `recipe.Retire` drops it from a
  recipe written with it. Verified: test_pipeline.py, 150 tests (four new: a part wide at its foot read
  whole, which master's band read 20 px wide of 60; a caller giving the band refused; no band on a new
  object, an old one's left; a recipe with it read without); all 45 objects of Sands' master show the
  same conditions under this branch as under master. Not done, at the user's word: each measure run
  again without the band.
