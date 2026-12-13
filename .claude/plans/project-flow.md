# The project as a flow

**Status:** active (2026-12-14): D19 to D26 are on master; D27, Pause right of Stop while the game runs,
and D28, a running game held when its viewport is left, are on `claude/pause-beside-stop`.

## Problem

A project opens on one screen: the viewport, a top bar (the Scene/Game toggle, the title, Play, the
code's status, five icon buttons), and a right column that is the Hierarchy and the Inspector or,
since modelling-pipeline.md M4, the modelling panel in their place. Everything a project has is
reached from that one bar, as a button or a popup: the build is a line of text beside Play, the
export a popup, the Architect's chat a popup, the modelling a panel that takes the column and swaps
the Scene view's world for its stage. Nothing shows what a project is made of, what feeds what, or
what is waiting: a modelling step that waits for the user's word is seen only with the panel open, a
failed build only as a line in the bar.

The user, 2026-12-06: "şimdi yeni bir UI&UX yoluna gidelim istiyorum. bunu seninle öncesinde
tasarlayıp sonra uygulasak güzel olur. Bir proje temelde bir pipeline gibi gözükse diyorum. böylece
oyun ile modelling'i farklı node'larda gösteririz. Modern bir pipeline flow filan, sen ne
önerirsin." A project should read, at its root, as a pipeline, the game and the modelling
different nodes of it.

## Goal

A project's root is a map of its flow: a few nodes, each a part of the project with its live state,
joined by what feeds what. The map says at a glance what is ready, what waits for the user and what
is working; a node opens its workspace, and every workspace knows the way back. The editor loses
nothing it does today, and every action stays a command an agent reaches without a screenshot.

## Decisions

The design was shown as a clickable page of three directions in the editor's own colours, radii and
font (`.claude/plans/project-flow-mockup/index.html`, open it through a local web server from the
checkout's root; commit 0d9ebd42): A, a map the engine lays out; B, the flow as the top bar's
strip; C, a free canvas with a node an object. The user chose by its buttons and by four questions
(2026-12-06); each answer is quoted as given.

- **D1 A map the engine lays out** (the user, 2026-12-06: "A · Harita", of A, B and C). The nodes
  stand where the engine puts them: no dragging, no panning, no zoom, nothing of the layout saved.
  B's strip lives on as the small flow in a workspace's bar (D7); C was the strongest and the most
  work, and what it adds (a node an object, a layout the user keeps) is not wanted now.
- **D2 The project opens on the map** (the user: "Harita (Önerilen)", over opening where it was
  left, and over the map only when something waits). The Game is one click or one key away.
- **D3 Six nodes, the Game one of them** (the user: "Tek Game node'u (Önerilen)", over Scene and
  Play apart): Modelling, Assets, Architect, Build, Game, Export. The Game node is today's screen,
  its Scene/Game toggle and Play inside it. Edges: Modelling to Assets (models), Assets to Game
  (place), Architect to Build (code), Architect to Game (scene), Build to Game (module), Game to
  Export.
- **D4 Modelling is one card** (the user: "Tek kart (Önerilen)", over a node for each object under
  way, and over a count alone): the count of objects, a row with its step dots for each object that
  is under way (waiting, running, failed), and the rest as a number.
- **D5 The look is the mockup's** (the user: "Böyle iyi", over plainer, more pictures, larger): the
  editor's own theme and nothing new in it. A node is a card (`RadiusPanel`, `Background`,
  `Border`) with a title row (icon, name, a state dot and a word), one to three lines of facts, and
  at most one button. A node that waits for the user is ringed in `StatusWaiting`, one that failed
  in `StatusDown`, one that works in `AppSign`; an edge is a hairline curve with a dot at each end
  and a small word, drawn in the ring's colour when what it carries waits, and running while it
  flows. The map's ground is `SceneBackground` with a faint dot grid; its heading is the project's
  title and one line that sums the map up ("3 things wait for you").
- **D6 Big nodes open a workspace, small nodes open in place** (proposed with A and shown in the
  mockup, 2026-12-06). Game and Modelling fill the window. Build, Export and Assets open as a card
  beside their node, with their one action; the Architect's node opens the chat. From a workspace,
  a small node opens over it, as the export and the chat do today.
- **D7 A workspace's bar begins with the way back** (as shown in the mockup): the project's title
  is the button to the map, then the workspace's name (and, in Modelling, the object's); the right
  end carries the small flow, a dot a node in the node's state colour, the one in front named,
  each a button. The modelling cube leaves the bar: it is a node now. The small flow was taken out
  on 2026-12-08 at the user's word ("bu göstergeyi kaldırabiliriz", of it in Modelling's bar):
  the map and the keys 1 to 6 open a node, and a node's card opens under the bar's middle. The
  keys 1 to 6 were taken out the same day ("1-6 tuşlarını da kaldır"): a node opens from the map.
  Modelling's bar lost the gizmos, Mute, Adjust and Export the same day ("model'ing sayfasında bu
  butonlar olmasın"): the map's bar and Game's keep them.
- **D8 Every action is a command** (CLAUDE.md, "Conventions"; proposed 2026-12-06): `show_flow`,
  `open_node {"node"}`, and the flow in `get_state` (`flow`: whether the map is shown, the node in
  front, each node's state, word and facts, each edge and whether it runs), so an agent reads the
  map as the user sees it. Keys: M the map, 1 to 6 a node, in the order of D3 (1 to 6 taken out
  2026-12-08, the user: "1-6 tuşlarını da kaldır").
- **D9 A command that needs a workspace opens it** (proposed 2026-12-06). `play`, `set_view`,
  `select_object` and the rest of today's commands are sent by agents and skills that know nothing
  of the map: one that acts on the game opens the Game workspace first, one that acts on the
  modelling the Modelling workspace, and answers as it did. Nothing that drives the editor today
  changes.
- **D10 A node shows what the editor already knows** (proposed 2026-12-06). M1 and M2 read only
  what is there: `ProjectBuilder` (`IsBusy`, `CompileProgress`, `LastFailure`, `PendingTrust`),
  `GameHost::IsRunning`, the modelling panel's own list (`pipeline.py list`, read every 10 s),
  `AIService` (`ReadTurnProgress`, the chat's last message), the manifest's version and
  `EditorUIExportScene::ReadOutcome`. What the mockup shows and the editor does not know (the past
  exports, "changed since the last export", the assets' counts, the last run's length and frame
  rate) is M4's, each added where it is measured, or left out.
- **D11 BendGUI gains a stroked curve and no more** (proposed 2026-12-06). The map needs one thing
  BendGUI cannot draw: a line that is not horizontal or vertical. A cubic curve of a width and a
  colour, with dashes for the running edge, in project-gui on a branch of its own. No transform
  stack, no pan or zoom, no drag helper (D1).
- **D12 The nodes are the engine's** (proposed 2026-12-06). The six are written in the editor. A
  project naming nodes of its own in its manifest (Sands' tests, its release notes, its design
  page) is left open, to be decided with the user after M3: the user's words were "oyun ile
  modelling'i farklı node'larda", and whatever else a project has is not asked for yet.
- **D13 Modelling's workspace is the object's step map** (the user, 2026-12-07, of three designs
  drawn in the mockup on Sands' real pipeline pictures, its "Modelling (M5)" buttons: after "farklı
  bir tasarım" for the first draft's three columns, "2. adımı geliştirelim"). The chosen object's
  eleven steps are cards as the project's map draws its nodes, each with its first picture, its
  dot and its word, linked in their order in two rows, the step that waits ringed; the objects'
  list stands on the left, each with its look as a small picture and a filter (all, waiting,
  placed; the user's "Süzgeç" answer); the chosen step opens in a drawer on the right with its
  pictures and the user's word. Sahne (the stage the window, the steps a film strip) and Masa (what
  waits as cards, picture and model side by side) stay in the mockup for comparison.
- **D14 A set's part is a model flow of its own** (the user, 2026-12-07: "birden fazla ayrı model
  içerenler için de kırılımları ayrı ayrı görmeliyiz", then of the shot of the water tank's map,
  "bu mantık güzel. her alt parça, ayrı bir model flow'u gibi olur"). On a set's map (the Field
  Office campus) its parts branch from its parts step and join at its build step, a lane a part,
  each with its look, its own step dots and its word; a lane opens that part's own step map, the
  set's name in the bar and on the heading leading back. In the list the set's parts stand under
  it while it or one of them is chosen.

- **D15 Modelling is maps of nodes, one inside another** (the user, 2026-12-08: "modeling sayfası
  da ana sayfa gibi, tamamen node yapısında olsun artık", then "1 · İç içe harita" of three
  directions drawn in the mockup's "Modelling, tamamen node (M6)" buttons: 1 nested maps, 2 a line
  board with the steps as stations, 3 a map that opens an object's steps in place). The list and the
  drawer of D13 go: Modelling opens on the objects' map, every object a node (its look, title, word
  and step dots), those under way large in a row, those placed small under them, a set a stack with
  its count, + New a node, and the placed flowing into an Assets node. An object's node opens its
  own step map across the window (D13's cards and D14's lanes, kept), the bar's crumb (Desert
  Sweepers / Modelling / the set / the part) and Escape going back up. A step's node opens its card
  in place beside it, as Build and Export open on the project's map (D6): its pictures, the model
  for build, bake, review and place, and the user's word. `?design=nested` (and `level`, `object`,
  `step`, `card`) opens it in the mockup.

- **D20 No keys at the map's bottom right** (the user, 2026-12-13: "sağ alttaki kısmı kaldıralım",
  of the project's map). The line "M  the map      Ctrl+K  commands" (Cmd+K on a Mac) is gone; the
  legend stayed at the bottom left until D21. The keys still work, and the command palette lists every
  command with its key.

## Milestones

In stages, one a run: each committed on the work's branch, verified by commands and numbers in an
editor of its own on Windows, reported, and the next only at the user's word. Merges and pushes
only on the user's word.

### M1 The map

- **a, the curve.** Done 2026-12-06. project-gui, a branch of this one's name from its `origin/master`
  (a35ab72, not pushed): `BendGUI::DrawCurve(start, startHandle, endHandle, end, width, color, dashLength,
  gapLength, dashPhase)`, a triangle strip along chords about 3 points long whose vertices carry their
  distance across and along, turned into coverage by a shader of its own (BendGUI's ARCHITECTURE.md,
  "Curves"). The editor's debug command `show_curve_test` draws a black card of white curves and answers
  their points (`EditorUIProjectSceneCurveTest.cpp`); `project-flow-curve-measure.py` beside this plan reads
  a full-size screenshot against that answer. Verified on Windows at 1x, in this branch's editor (port 9098)
  on a new project: every 8-point piece of the level, diagonal and bent strokes 1, 1.4 and 3 points wide
  within 0.2 px of its width (the narrowest 0.945 px of 1, so no gap at a joint), the dashes 5.0 px on the
  level line and at most 5.43 on the bent one, the gaps 6.0 and at least 5.54, the period 11.0 within
  0.14 px. Not yet seen on a 2x display. The engine's branch builds only with the submodule on that
  commit: it is merged into project-gui's master before this branch is merged (Repo map, project-gui).
- **b, the flow's state and its commands.** Done 2026-12-06. `EditorUIProjectScene::ProjectFlow`
  (`EditorUIProjectSceneFlow.cpp`): the six nodes, each with its state (ready, waiting, working,
  failed), its word, its facts and whether something runs there now (`busy`), and the six edges,
  each running while its source is busy and in its source's state when that waits or failed;
  worked out every frame and whenever `get_state` reads `flow` (shown, inFront, drawn, waiting,
  failed, summary, nodes, edges). Build reads trust as waiting (one thing for the user), a build
  as working ("compiling n of m"), `LastFailure` as failed with that line; Game playing, paused or
  stopped; Architect its turn and the chat's last message; Export a running export, the last
  outcome and the manifest's version (read every 5 s); Modelling the panel's list, now read while
  the map is shown as well as while the panel is open (the chosen object and its grid stay the
  panel's), with the objects a modelling command is changing (`ModellingObjectsBeingChanged`, the
  commands' own busy list) and Assets the models placed. An object waits on the user when its next
  step is the user's and pending and its outputs are made: `pipeline.py list` rows carry each
  step's `gate` and `made` for it (`core.Summary`'s new `made`). `show_flow {"shown"}` puts the map
  in front or gives the window to the Game; `open_node {"node"}` puts a node in front, Game and
  Modelling in the map's place, the others over it; both answer the flow and say nothing is drawn
  until c. Verified in this branch's editor (port 9098, Windows): on the Curve Test project 17
  checks by commands, all passing: a broken behaviour read waiting on trust ("1 thing waits for
  you", the build edge still), then working with the build edge running, then failed with the
  builder's own `LastFailure` line ("Build failed"), and built again ready; play, pause and stop
  read playing, paused, stopped; a `note_model_step` read the object as being changed and the
  models edge running, then neither; the map's commands set what `get_state` reads and an unknown
  node is refused by the schema. A test object read waiting with its brief (the new object's
  template), ready once the brief passed, and waiting again once its ideas picture was there, as
  `list_models` reads it. With Sands open (worktree nervous-tu-25a198): 17 objects, 17 placed, none
  waiting, as `pipeline.py list --everywhere` and `list_models` say. The pipeline's tests pass (53).
- **c, the map drawn.** Done 2026-12-06. `DrawProjectFlow` (`EditorUIProjectSceneFlowMap.cpp`) is
  drawn by `DrawScene` in place of the viewport and the column while the map is shown: the heading
  (the title, a dot and the summary), a dot grid, six cards laid out for the window (four columns,
  their gaps 28 to 130 points; in a large window the Game card takes what is spare, up to 720
  points and as far as the height lets it), the edges as `DrawCurve` (the scene edge dotted, a
  label each) and the keys (the legend of the states went with D21, the keys with D20). A project opens on it (D2, `ResetProjectFlow` in
  `OpenProjectGame`). `OpenFlowNode` is what a card's click, keys M and 1 to 6 and `open_node` do:
  Game gives the window back as it was, the modelling panel shut; Modelling opens the panel in the
  Scene view; Export opens today's popup, Architect the chat and Build a running build's popup, over
  the map, the overlay letting go when they close; Assets has nothing to open yet. `show_flow
  {"shown": false}` gives the window back to the workspace behind (`flow.workspace`). The Game card's
  picture: the game drawn into the card's rectangle every second while it runs and every five while
  it is stopped, copied on the GPU into a texture (`glBlitFramebuffer`, resolved first when the
  window is multisampled) and drawn from it between; a read back to memory first cost 15 to 20 ms a
  take on the Curve Test, the copy costs 0.6 to 1.2 ms of the CPU (Sands' own frame, drawn into the
  card, 28 ms of CPU once a second). While the map is shown the game takes no input and the pointer
  is parked for the viewports (`EditorUI`, as under a popup); the bare keys of the Scene view are
  muted (chords and Alt pass), and the map's keys are the game's while it is played. D9 is
  `CommandRegistry::SetBeforeRun`, a hook run before every command that can run (kept outside the
  class, so the module ABI is unchanged): a command of the authoring, camera, run, selection, game
  or history category, or one that pictures the Game view, hides the map and keeps the workspace;
  the modelling panel opened or `view_model` opens Modelling. `get_state`'s `flow` gained
  `workspace`, `overlay`, `layout` (each card's rectangle, overlapping cards, shortened texts,
  frames drawn) and `picture` (takes, milliseconds, size, age). Verified in this branch's editor
  (port 9098, Windows): 22 checks by commands and keys on the Curve Test, all passing (the project
  opens on the map, drawn; six cards, none over another, no text shortened; each node by
  `open_node` and by its key; M; a bare W muted over the map; `set_view`, `play` and the modelling
  panel hiding it; a read leaving it; M the game's while it plays). The layout read 0 overlaps and
  0 shortened texts at 1280 x 716 and 2560 x 1436 in both appearances, screenshots looked at. Sands
  (worktree nervous-tu-25a198) opened on the map with "1 thing waits for you" (code to trust),
  built by `trust_code` in 32 s, played, and shown on the map with its game in the card, playing,
  all by commands; its worktree left unchanged. The engine's `tabs-test.py` passes (45 checks): it
  first failed at Ctrl+W, a tab on Home taking more than 1.5 s to end, where M1 b's build passed,
  because the scene's destructor left the `flow` state section (M1 b's) and the hook holding the
  scene; it now takes both away, and the tab ends at once. A picture
  taken before the appearance changed stays until its next take (5 s stopped).

### M2 The workspaces

- **a, the bar.** Done 2026-12-06. D7 in `DrawTopToolbar`: in Game and Modelling the bar begins
  with the way back (`DrawFlowBarCrumb`: the flow's mark and the project's title, a button that
  runs `show_flow`), then the workspace's name, and in Modelling the chosen object's title; Game's
  bar then has the Scene/Game toggle, now a pill of its own as the mockup's so it reads apart from
  the name, and Play in the middle; Modelling's has neither. The right end carries the small flow
  (`DrawFlowBarNodes`: six dots in D3's order in their states' colours, the workspace's named, each
  a button that runs `open_node`), then the gizmos, Mute, Adjust and Export. The modelling cube is
  gone. Over the map a tab had no bar at all from 2026-12-09 (the user's word: Mute, Adjust and Export
  first, then the band, `IsBarDropped`) to 2026-12-13, when the user asked for it back
  (combined-modelling.md D54: its card floats on the map's dots, holding the map's glyph and the
  project's title); a window of its own keeps one holding only Home and
  the code's question: the map's heading carries the title, and the title's field (renaming the
  project, which was in the bar) moved there. `get_state`'s `flow.bar` gives the bar's name and
  each button's rectangle. Verified in this branch's editor (port 9098, Windows): 9 checks on the
  Curve Test, all passing, by clicks at the points `flow.bar` gives (no way back and no flow over
  the map; Game's bar with the way back, its name and six nodes, none over another, the
  workspace's named; Modelling's dot opens Modelling, Game's the Game, Export's its popup over the
  workspace, the title the map), and the object's title in Modelling's bar ("Modelling / Flow test
  crate") once it was chosen in the panel; M1 c's 22 checks still pass, and `tabs-test.py` (45); the project renamed from the
  map's heading by a click and typing, and named back. Screenshots at 1280 x 716 and 2560 x 1436 in
  both appearances. SCENES.md's rows for the bar rewritten. Over the map the bar is a long card
  with three buttons at its right end: the mockup had none there.
- **b, the small nodes in place.** Done 2026-12-06. D6: Build's card (the module, its state, the
  build's last lines, Build or Stop), Export's (the version, the last export's outcome, Export, which opens
  today's popup), Assets' (D10: what is known), the Architect's line on the map (typing there
  opens the chat with the words sent). Verified by commands and one click each.
  Built as `DrawFlowNodeCard`, a card 300 wide in a layer of its own (`editor.flow-card`): on the
  map beside the node's card, on the first side of right, below, left and above where it covers no
  other card, narrowed to 240 when only that frees it (Export's at 1280 x 716), else where it covers
  least; in a workspace
  under the node's dot in the bar, and among the viewport's covers there. A click on the node or
  its dot, its key or `open_node` opens it; a second click, Escape, a press anywhere else or
  `open_node {"open": false}` closes it (`CloseFlowNode`). `flow.card` is the node whose card is
  open and the overlay is that node while it is; Export's action gives the card up for today's
  popup, which keeps the overlay until it closes. Build's card: the module and whether it is
  loaded, the builder's word (or its failure), a bar of the files compiled, the failure's last
  four lines in a well; its action Build, Stop while one runs (a new command, `stop_build`:
  `ProjectBuilder::ForgetProject` with the project kept open, the game that was in kept, and a
  `build` waiting on it answering "stopped"), or Trust and build while its code waits. While it
  is open a build's popup is not shown: the card shows the build. Export's card: the version, the
  last export's outcome (its path, or its message when it failed), a bar while one runs; Export...
  or Stop (`cancel_export`). Assets': the models placed and the first four of them by title, from
  the modelling list (its facts gained `models`); its action opens Modelling. The map's own
  Export button now opens the popup straight away, as a click on the card opens the card. The
  Architect's line is a field (`flow.architectField`); Enter opens the chat and sends the words
  as the chat's field does. Verified in this branch's editor (port 9098, Windows, no API key, so
  nothing was spent: the Architect answered that no key is set): 24 checks on the Curve Test,
  all passing (each card by command, Escape, a click on its node and a second one, a press
  elsewhere; Build's Stop caught by editing the project's code outside the editor, which asked
  for trust: Trust and build clicked, Stop clicked while it compiled, the game still in, the code
  put back and built; Export's action opening the popup; Assets' opening Modelling; a card under
  the bar's dot in the Game and closed by a press in the viewport; words typed on the map's
  Architect line and sent by Enter, the chat shown with them; Build's and Export's cards covering
  no card of the map) — 24 in all. M1 c's 22 and M2 a's 9 still pass (their Export steps now expect
  the card), and `tabs-test.py` (45). Screenshots at 1280 x 716 and 2560 x 1436 in both
  appearances. The Architect's quote on
  the map is cut on purpose and no longer counted among the shortened texts.
- **c, the opening.** Done 2026-12-06. A workspace grows out of its node and goes back into it, 0.2 s, eased; the
  time and the curve are theme values. Verified by `capture_frames` across an opening: the
  workspace's rectangle at each frame on the eased line, no frame of the old screen after the last.
  Built as `StartFlowTransition` and `DrawFlowTransition`: opening a workspace from the map
  (`open_node`, a click, its key) and going back to it (`show_flow`, M, the bar's way back) run a
  rectangle from the node's card to the whole window, or back, in a layer of its own over the map,
  which is drawn under it until it ends (`IsMapDrawn`; the editor treats the map as shown
  meanwhile, so the game takes no input). The Game's grows the card's picture into the viewport,
  its insets in the card going to nothing; Modelling's, which has no picture, turns the card's
  ground into the workspace's; the card's title row fades. The time and the curve are
  `Theme::WorkspaceOpeningSeconds` (0.2) and `Theme::WorkspaceOpeningEase` (an ease out,
  1 - (1 - t)^3), constants of the theme as `PopupWidth` is, not in Home's settings popup. A
  command that only gives the map way to the Game (D9) does so at once, as before.
  `capture_frames` writes the game's picture, not the window's, so it cannot see this; instead
  each frame the transition draws is kept (`get_state`'s `flow.transition.frames`: its time, its
  progress, the eased value, its two ends and its rectangle), with the map's frames counted.
  Verified in this branch's editor (port 9098, Windows): 33 checks, all passing, on the Game and
  Modelling, opening and closing: 13 to 15 frames each, every frame's eased value the curve of its
  time computed apart, every rectangle on the line between the node's card (as the map's layout
  gives it) and the window, time and curve only forward, the last frame the end at 0.20 to 0.22 s,
  no frame of the map drawn after an opening's last, the map kept after a closing, and
  `select_object` from the map giving way at once. Frames caught mid-way by `/screenshot` in
  both ways. The checks of M1 b (17), M1 c (22), M2 a (9) and M2 b (24) still pass (M2 a's now
  waits for the opening before it reads the Game's bar; M1 b's makes its broken file new each run
  and shows the map before it opens a small node, as D9 had made it need), and `tabs-test.py`
  (45). The Game's picture is the card's, so it is soft when stretched to the window for 0.2 s.

### M3 The map alive

- **a, rings and running edges.** D5's rings and the edges' colours from M1 b's states; the dashes
  of a running edge move; the heading's line counts what waits. Verified: a modelling step left
  pending rings Modelling within the list's 10 s; a failed build rings Build and names the file; a
  running build's edge reads `runs: true` in `get_state` and its dashes differ between two frames.
  Done (2026-12-06). M1 had drawn the rings, the edges' colours and the moving dashes; M3 a makes
  them read: each frame the map keeps what it drew, every ringed card's state
  (`flow.layout.rings`) and every edge's colour, dashes and dash phase (`flow.layout.edges`). A
  failed build names its file: the compiler's first error line, MSVC's `path(line): error ...` or
  clang's `path:line:col: error: ...`, is read for the file by its place in the project, the line
  and what it said (the Build node's facts `failedFile`, `failedLine`, `failedSaid`), its word is
  `failed in <file>`, the map's card shows `<file>, line N` in the failed colour and what the
  compiler said under it, the title row keeping the short word `failed`, and the Build card names
  the path. Verified in this branch's editor (port 9098, Windows), 15 checks, all passing: a
  model made by `new_model` and left with its brief rings Modelling `waiting` in 6.1 s, its edge to
  Assets in the waiting colour, the heading "1 thing waits for you", the ring gone once the model
  is taken away; a behaviour edited outside the editor rings Build `waiting` for trust; while it
  builds the Build to Game edge reads `runs: true`, dashed in the working colour, its phase
  moving between frames (4.29, 5.32, 6.14), Build ringed `working`; the failed build rings Build,
  names `src/behaviours/RingBroken.cpp`, line 6, the edge to the Game in the failed colour, the
  heading "Build failed"; built again, no ring. The checks of M1 b (17), M1 c (22), M2 a (9),
  M2 b (24) and M2 c (33) and `tabs-test.py` (45) still pass; a shot of the failed card at 1280.
- **b, the map says so elsewhere.** A project with something waiting or failed shows the ring's
  dot on its tab in the shell's strip and on its row in Home. Verified by `list_tabs` and Home's
  state.
  Done (2026-12-06). The project scene tells the tab's `TabService` what its map sums up to each
  time it works the map out (`TellFlow`: the ring, failed over waiting, the heading's line, the
  counts), and the tab's record carries it as a mark beside `building` and `buildFailed`, only while
  that project is open. The strip draws its dots in the map's colours: red something failed (or the
  tab ended or does not answer), amber something waits, the app's sign pulsing while the Architect
  writes or a build runs (amber before, now the map's working colour), green a turn finished unseen;
  `list_tabs` gives each tab's `flow`. Since 2026-12-13 the strip draws neither of the map's two (the
  user: "bu iki boncuğu artık göstermeyelim"): its red is the tab's own again (ended, not answering, a
  build failed), and what the map sums up is said on the map and in Home's rows alone; `list_tabs`
  still gives `flow`. Home's rows ask `TabService::FlowOfProject` for a project
  open in a tab of this window (the records read at most twice a second) and draw the ring's dot
  and the heading's line at the row's right; `get_state`'s `editor.home.rows` gives each row drawn,
  with its `flow` and the tab's `pid`. A project open in another window, or in none, shows nothing:
  the map is worked out only where it is open. Verified in this branch's editor (port 9098,
  Windows), 12 checks, all passing, with a second tab on Home made for them: the project's tab
  ringed waiting 6.9 s after a model was left at its brief ("1 thing waits for you"), Home's row of
  it ringed waiting naming that tab's pid, the ring gone from the row once the model was taken away;
  a failed build ringing the tab failed in 0.6 s ("Build failed") and the row at once; built again,
  neither ringed; the Home tab's record carrying no map and rows of projects in no tab no sum.
  Shots of the window, waiting and failed. M1 b (17), M1 c (22), M2 a (9), M2 b (24), M2 c (33) and
  M3 a (15) still pass; `tabs-test.py` passed 45 of 45 on its second run, its first lost Ctrl+T
  through the window and the seven steps after it that need that tab.

### M4 What the map does not know yet

Decided with the user when M3 is in, each on its own: a record of past exports (the mockup's
list of versions) and "changed since the last export"; the assets' counts and a card that lists
them; the last run's length and frame rate; D12's nodes of a project's own.

- **a, past exports** (the user, 2026-12-06: "Export history first"). Each export that succeeds
  leaves a line in `<project>/export/history.json`, beside the exports, in the folder a project's
  git leaves out (Sands' among them), so a checkout's exports are its own: the manifest's version,
  the platform, development or not, when it began and ended, its size and where it went, and the
  manifest's key (the manifest but its "version", hashed). The Export node reads it: the last
  export's version large (its number in the history when the manifest has none), its platform and
  kind, how long ago and how large; the node's card the last three, newest first, with Export...
  as its one action. "Changed since": a file the export carries (what it copies, its code too, a
  manifest's `exportLeavesOut` left out) newer than the last export's start, or the manifest's key
  changed, so a version stepped after an export (Sands' new-version) is no change; looked for on a
  worker every 10 s, stopping at the first; the node's word "changed since 52" and the file named.
  It is not a ring: a project worked on is changed most of the time, and a ring that never goes is
  a ring nobody reads (the mockup drew it amber; asked, the user kept it so, 2026-12-06: "Keep it
  unringed"). Verified: an export
  of a test project writes its line and the node reads it ("#1 is current"); a file of the project
  touched after it makes the word "changed since" within the 10 s, naming the file; a manifest
  whose version alone changed does not; a second export lists two, newest first, current again.
  Done (2026-12-06). `EditorUIExportScene` notes what an export began as (directory, version,
  platform, kind, time, the manifest's key) and `FinishOutcome` writes the line once it succeeds,
  before anyone is told it is over; `ReadHistory`, `ManifestKey` and `FindChangeSince` are its
  statics. The flow reads the history with the version every 5 s and at once when an export ends,
  and walks the project for a change on a thread of its own every 10 s, and at once when there is
  a newer export (the reading is let go only after its lock is, and nothing thrown leaves it). The
  node's word is "#1 is current" or "changed since #1"; on the map its title row keeps "current" or
  "changed", and its card shows the version large, "Windows · Dev", then how long ago and how large
  or what changed; the node's card adds the last three. Verified in this branch's editor (port
  9098, Windows) with real exports of the test project (1.3 s each), 10 checks, all passing: the
  line (version 0, windows, development, its times, 18 MB, its path, a 16-digit key) and "#1 is
  current" 0.9 s after the export; src/Game.cpp touched, "changed since #1" naming it in 8.9 s; a
  second export, "#2" and "#1" newest first, "#2 is current"; the manifest's version alone changed,
  still current after 11.5 s; the manifest changed otherwise, "changed since #2" naming
  project.json in 7.5 s; the export folder taken away after. Shots of both cards. M1 b (17), M1 c
  (22), M2 a (9), M2 b (24), M2 c (33), M3 a (15), M3 b (12) and `tabs-test.py` (45) pass. Run a
  second time in the same editor the check's first step finds "exported" (this session's own
  export, the history gone), as it should.
- **b, the assets counted** (the user, 2026-12-06: "Assets list next"). The project's `assets/`
  folder counted by kind on a worker every 10 s: models, textures and fonts by the extensions
  `AssetService` reads them by, sounds (wav, ogg, mp3, flac), and the rest; each kind's files and
  bytes, hidden files left out. Only the project's own folder: a root a game adds when it loads
  (`AddAssetRoot`) is the game's, not the project's. The mockup's clips (a model's animations) and
  "from Modelling this week" are left out (D10): the clips are inside the models and would be read
  model by model, and the pipeline's own line is the placed models' count, which stays. The node's
  word is the files' count ("216 files", "empty", "no assets"); the map's card its first two kinds,
  then the rest and the total size, the size dropped and then the rest counted ("and 3 kinds more")
  when they do not fit; the node's card the count large with the total size, a line a kind with its
  count and size, then the models the pipeline placed, and Show the folder as its one action
  (`show_assets_folder`, the system's file browser; refused while the project has no `assets/`),
  in the place of Modelling, which is the node beside it.
  Done (2026-12-06). `CountAssets` in the flow, its reading let go as the change reading is (after
  its lock) and dropped when the project changed meanwhile. Verified in this branch's editor (port
  9098, Windows) on the test project, 11 checks, all passing: with no `assets/`, "no assets" and
  `show_assets_folder` refusing; Sands' `assets/` copied in, with a sound and hidden files of the
  check's own, every kind's count and bytes equal to an independent count in 7.0 s (138 models,
  66 textures, 5 fonts, 1 sound, 5 others, 476 MB, "215 files"), the hidden files not counted; no
  text shortened on the map or the card; a texture added, "216 files" in 8.6 s; Show the folder
  opening it; the folder taken away, "no assets" in 7.6 s. Shots of the map and the card. M1 b
  (17), M1 c (22), M2 a (9), M2 b (24, its Assets step now Show the folder), M2 c (33), M3 a (15),
  M3 b (12), M4 a (10) and `tabs-test.py` (45) pass.
- **c, the last run** (the user, 2026-12-06: "Last run's length"). A run measured by the frames
  the editor draws while it plays, once a frame (`MeasureGameRun`, beside the flow's update): its
  length from Play to the last frame it ran, the time played (a hold is neither time played nor a
  slow frame), its frames, the frame rate those over that time, and its slowest frame but the
  first. When it ends, its line is kept for the project it began in, in the editor's own
  `work/runs.json` (the last of each project, fifty projects), not the project's: how a run went on
  this machine is no part of the game. A run ended by going Home is kept as well, its end the last
  frame it ran. The Game card's line under the picture is "the last run 6 s, 120 fps" (the
  mockup's), "playing 3 s, 118 fps" while it runs and "held at 3 s" while held, else where it opens
  as before; the node's facts `run` and `lastRun`. The editor's frame rate is what is measured, the
  game's steps drawn as the window draws them, so a screen at 120 Hz reads at most about 120.
  Done (2026-12-06). Verified in this branch's editor (port 9098, Windows) on the test project, 8
  checks, all passing: 3 s played, 355 frames at 118 fps; held 1.5 s, no time played and no frame
  counted; stopped after 6.5 s, its length 6 s, its time played the run less the hold, fps its
  frames over that time (119.7), its slowest frame 17.3 ms, fewer frames than the tab published
  over the run (542 of 777, the hold's drawn but not counted); the line in `work/runs.json`; no text
  shortened; read again after the editor restarted; a run of 2 s ended by going Home kept as 2 s
  (the first try kept it as 3 s, until the project was drawn again; its end is now its last frame).
  Shot of the map. M1 b (17), M1 c (22), M2 a (9), M2 b (24), M2 c (33), M3 a (15), M3 b (12), M4 a
  (10), M4 b (11) and `tabs-test.py` (45) pass.
- **d, a project's own nodes** (D12; the user, 2026-12-06: "Yes, D12", then on four questions:
  both kinds, a row under the six, Sands' Tests, Release notes and Design page, and the code's
  trust). A manifest may name nodes of its own, `"nodes": [{"id", "name", "run" | "open"}]`, at
  most six: `run` an argv (`["python", "tests/run.py"]`) run in the project's folder through
  `Process` (no shell), `open` a path in the project or an http(s) address the system opens. Their
  cards stand in a row under the six, as narrow as Assets', with no edges; on a workspace's bar each
  is a dot after the six, apart from them. A click opens its card, as Build's: the command and its
  last result (passed or failed, how long ago, how long it took, its last lines) and Run, or the
  path and Open. A run's command is part of the project's code: `SourceTreeHash` takes the
  manifest's run commands in when there are any (a project without them keeps its hash), so a
  command added or changed is asked about as code is, and a run is refused while that code is not
  trusted ("Build asks about the project's code first"). One run at a time a node, on a worker; a
  failed run rings the node failed, a running one working, and the map's line names it. The last
  result of each is kept in the editor's `work/node-runs.json`, as a run's line is (M4 c).
  `open_node` opens an own node's card too; `run_project_node {"node"}` runs or opens it.
  Done (2026-12-07). `ProjectNodes` (Editor/Services) reads the manifest; the flow runs a node on a
  worker of its own and takes its result in, let go after its lock as the other readings are. On
  the test project, its manifest given eight entries for the check and put back after, 19 checks,
  all passing: the three bad ones left out, each with its reason; Run refused while untrusted, the
  node waiting "not trusted"; Build asking about the code, trusted; a passing run's two lines (the
  empty one left out) and exit code 0; a failing one's exit code 3, its ring and "Failing failed"
  on the map's line; a slow one refused a second run, stopped in 0.24 s after 8 of its 60 lines;
  the row under the six, nothing overlapping or shortened; the bar's dots after the six; a file
  opened, a path outside the project refused; the results in `work/node-runs.json`; the six alone
  again once the manifest was put back. On Sands (this session's worktree, its `project.json`
  given Tests, Release notes and Design page): the three read, Tests refused until trusted, then
  `python tests/run.py` to its end in 60 s, "465 tests, 0 failed", passed. Shots of the map, a
  failed node's card and Sands' map. `open_node` now refuses an unknown node itself, naming the
  map's nodes (M1 b's check changed to it). M1 b (17), M1 c (22), M2 a (9), M2 b (24), M2 c (33),
  M3 a (15), M3 b (12), M4 a (10), M4 b (11), M4 c (8) and `tabs-test.py` (45) pass.

### M5 Modelling's workspace: the object's step map

D13 and D14, as the mockup's "2 · Adım haritası" draws them (`?design=map&object=field_office_campus`
opens it; `pics/` holds small copies of Sands' pipeline pictures, from its ignored
`tools/art/concepts/images/props/`, and stays out of git as they do). What today's panel shows and
does is M4 of modelling-pipeline.md and stays, every command as it is (`show_modelling_panel
{"object", "step", "picture"}`, `approve_model_step`, `note_model_step`, `run_model_step`,
`view_model`, `new_model`): what changes is where it is drawn. `get_state`'s `editor.modelling`
gains the layout (each card's and lane's rectangle, the filter, the drawer's step), so the stages
are checked by commands and numbers as M1 to M4 were.

- **a, the three parts of the window.** The objects' list on the left (about 260 points): a row an
  object with its title, its word in its state's colour and its step dots, the filter's three
  chips above (all, waiting N, placed; waiting chosen when the workspace opens and something
  waits), + New at the top as today. The step map in the middle on the map's dotted ground: the
  object's title and a line (its name, branch and word), eleven cards in two rows, the first six
  left to right and the last five back under them, each its step's name, dot and word, linked by
  hairlines in the colour of the step they lead into (the waiting step's amber, a failed one's
  red, a step not made yet dashed), the waiting card ringed as a waiting node is (D5). The drawer on
  the right (about 390 points) with what today's detail holds for the chosen step: its line, its
  state, the user's word (Approve, what to mend, Fix with a note), Run, its numbers and its log.
  No pictures yet: a card shows its step's first line of text where its picture will go.
  Done (2026-12-07). `DrawModellingWorkspace` (`EditorUIProjectSceneModelling.cpp`) draws the
  three columns where the panel was: the list 17 % of the window (236 to 290 points), the drawer
  27 % (340 to 440), the map between them, each a card of its own. The list
  (`DrawModellingList`) has the chips (`show_modelling_panel {"filter"}`, a click the same; chosen
  once, it stays chosen), counted on objects that are no set's part, a set's parts going with it;
  each row's word is `ModellingObjectWord`'s, the map's heading's too: changing, "<step> failed",
  "<step> to mend", "<step> waits", placed, or "next: <step>". The workspace opens on waiting when
  the first list read after it is opened has a step on the user's word made and pending (the map
  reads the list while the workspace is shut, and that one may be old). The step map
  (`DrawModellingStepMap`) stands at the middle's top only as tall as it is, the cards centred in
  it, up to 176 points wide: the model stage shows below it until c, the camera's focus moved to
  the stage's middle and stood back by the window's size over the stage's (`stageFit`). A card's
  words: passed, "passed elsewhere" (its drafts in another worktree), failed, "to mend", stale,
  working, "waits for you", next; later cards and links into them dimmed and dashed. The drawer is
  today's detail at the drawer's width without the title and the step pills the map has, its
  assembly's part names without the set's own and cut to their columns. `get_state`'s
  `editor.modelling` gives `filter`, `filterChosen` and `layout` (`list`, `map`, `drawer`, each card's
  `rect`, `state` and `word`, each edge's `color` and `dashed`, `shortened`, `listShown`,
  `stageShift`, `stageFit`). The step's first line on a card is cut with an ellipsis and not
  counted: it stands where b's picture goes.
  Found on the way: going from Sands to another project wrote Sands' `project.json` without its
  `"nodes"` (M4 d): `SaveProjectToDisk` keeps them now, as it keeps `version`.
  Verified in this branch's editor (port 9098, Windows) at 1280 x 720 and 2560 x 1440, the shots
  read in dark and light:
  68 checks on Sands (its campus, a set of seven, its water tank, a part, and its air tanks: three
  columns apart, eleven cards in a six and a five, ten links in the colour of the step they lead
  into, nothing shortened, the chips, a step chosen moving the drawer and the mark, the stage's
  middle), 28 on the test project's `flow_crate` (ideas to mend: a red link and card, the rest
  dashed), 4 on a throwaway object waiting on its brief (the workspace opens on waiting, its card
  "waits for you"); Sands' `project.json` unchanged after the test project is opened; the earlier
  checks (map 22, bar 9, card 24, flow 17, nodes 19 on fresh state, assets 11, run 8, elsewhere
  12, Sands' nodes 2) and `tabs-test.py` (45) pass.
- **b, the pictures.** Each card's first picture as a small picture on the card (the step's text
  where it has none), the drawer's pictures in a grid, and a click on one opens it over the map as
  today's opened picture does, Esc closing it; each object's look a small picture in its row.
  Pictures are read and made small on a worker, as the list is read now, and kept while the
  workspace is open.
  Done (2026-12-07). A card's picture is `ModellingStepPicture`'s: the idea picked (else the first
  drawn, else ideas.jpg), the look, the sheet, the close-ups, the measure's overlay, the review's
  model half; the brief, the parts and the model's steps (build, bake, place, until c) show what the
  step does in the picture's place, cut with an ellipsis on its last line. `DrawModellingThumb`
  fits a picture whole in its box over the scene's colour, read on the panel's picture workers at
  128, 256 or 512 on its long side; the card grows to it (60 % as tall as it is wide, 44 to 96
  points). `pipeline.py list --everywhere` gives each row its `look` (path from the worktree's root
  and version, `spaces.Listing`), shown small at the row's left; the row's title has its first line
  alone and its dots and word the second (where it is read is the map heading's), and what the list
  cuts is counted (`layout.listShortened`). Escape shuts a picture opened over the middle
  (`show_modelling_panel {"picture": ""}`, "key Escape"). Not as written: the drawer keeps its
  pictures across its width (the review's wipe, the look's cuts and the sheet's grid need it; the
  ideas were already two to a row), and a card's click chooses its step (its picture opens from the
  drawer, as today). A picture not drawn for 15 s is let go, as before: a row scrolled away reads
  its look again.
  Verified in this branch's editor (port 9098, Windows) at 1280 x 720 and 2560 x 1440: 92 checks on
  Sands (M5 a's and, for the campus, its water tank and the air tanks: each card with a picture shows
  it within the wait, inside its card; every drawn row's look shown; nothing cut on the map or the
  list; the look opened over the middle and shut by Escape), 34 on the test project's `flow_crate`
  (no picture made: every card's text), M5 a's waiting check (4), `test_pipeline` (53), the earlier
  checks and `tabs-test.py`.
- **c, the model in the drawer.** For a step that has a model (build, bake, review, place) the
  drawer draws the model stage in its picture's place, turned by the Scene camera as today; a
  button lays the stage over the map, the drawer beside it, and Esc puts it back. The game comes
  back when the workspace closes, as today.
  Done (2026-12-07). The workspace no longer draws the game under its cards: the window is the
  editor's ground, and the game is drawn only on the stage (`DrawModellingStage`), the Scene view
  rendered into that rectangle as `DrawGamePanel` renders it into the viewport, its corners masked
  round after it. GameHost reads the pointer against where the game was last drawn, so a drag on
  the stage turns the model and a scroll comes closer, and nothing else in the workspace does; with
  no stage the whole window covers it. The stage stands four to three at the drawer's top (at most
  55 % of its height), the step's drawer below it, for build (`check_model`), bake and review (the
  bake's `bake_model`) and place (its asset, else the bake, or a set's parts assembled); a chip at
  its top left says what stands on it (the file, "the set's parts, assembled", or why nothing
  does). Its button "Over the map" lays it over the middle, the map put away and the drawer at full
  height beside it; "Back  Esc", Escape (a picture open is shut first) or choosing an object or a
  step puts it back, and so does shutting the workspace. `show_modelling_panel {"stage": "drawer" |
  "map"}` does what the button does. The step map's card now fills the middle, as tall as the
  list. `view_model`'s framing is the stage's own, so the stage's shift and fit of M5 a are gone.
  `get_state`'s `editor.modelling.layout` gives `stage`, `stageButton` and `laidOver` in their
  place; `game.viewport` is the stage's rectangle while it is drawn.
  Verified in this branch's editor (port 9098, Windows) at 1280 x 720 and 2560 x 1440, read in dark
  and light: 165 checks on Sands (M5 a's and b's and, for its campus, water tank and air
  tanks, each of build, bake, review and place on the stage at the drawer's top with the game drawn
  in it and nothing over the map or the list; a drag on the stage turning the model and one on the
  map not; a scroll coming closer; the button laying it over the map and Escape putting it back;
  `stage` by command; a step with no model taking it away, after which no drag turns the camera;
  an unknown `stage` refused; the game back across the window when the workspace shuts), 35 on
  the test project's `flow_crate` (no model made: no stage), M5 a's waiting check (4), the earlier
  checks and `tabs-test.py`.
- **d, sets (D14).** A set's parts as lanes between its parts and build cards, each with its look,
  title, step dots and word, the lanes' line saying how many parts; a lane opens the part's own step
  map, the bar's crumb (Modelling / the set / the part) and the heading's "part of" leading back;
  the list's parts under their set while it or one of them is chosen, a set's row saying its
  number of parts otherwise.
  Done (2026-12-07). A set's map (the row's `parts`, as `pipeline.py list` gives them) draws a lane
  a part between its two rows, under the line "N parts, each a model of its own, then put
  together": the part's look, title, eleven step dots and word (`ModellingObjectWord`), ringed in
  its state's colour; the link from the parts card goes down into the lanes and on from them to the
  build card. Lanes narrow down to 24 points when a set's would not fit, and those that still do
  not are counted in `shortened`. A lane's click is `show_modelling_panel {"object"}` for the part.
  A part's heading says "part of" and its set's title, underlined, a click choosing the set; a
  set's says "a set of N parts". The bar's crumb is Modelling / the set / the part, the set a
  button choosing it (`flow.bar.buttons.set`). The list shows a set's parts under it only while it
  or one of them is chosen; otherwise its row's look is drawn as a stack with the number of its
  parts on it (`listShown`' `parts`, `partsShown`, `partsBadge`): not as written, the number in
  words after the row's word did not fit the list at 1280 x 720. `get_state`'s
  `editor.modelling.layout` gives `lanes` (each part's `rect`, `word`, `state`, `look`, `lookShown`,
  `dots`) and `partOf` (the set and the link's `rect`); its `list.objects` give each row's `title`,
  `parent` and `parts`.
  Verified in this branch's editor (port 9098, Windows) at 1280 x 720 and 2560 x 1440: 185 checks
  on Sands (M5 a to c's, and on the campus seven lanes in its parts' order between the rows, inside
  the map, none on another or on a card, each with its look, eleven dots and its word, nothing
  shortened; the list's parts open under it; a lane's click opening the water tank's own map with
  no lanes and "part of" the campus; the bar naming the campus between Modelling and the part; the
  heading's link and the bar's set button each leading back; on the air tanks the campus folded,
  its row a stack with its 7), 37 on the test project's `flow_crate`, M5 a's waiting check
  (4), the earlier checks and `tabs-test.py`.

Each stage is checked on Sands in this branch's editor (its campus a set of seven, its air tanks
and the rest placed) and on the test project's `flow_crate`, with nothing shortened or
overlapping, both appearances, at 1280 x 720 and the user's 2560 x 1440.

### M6 Modelling as maps of nodes

D15, as the mockup's "1 · İç içe harita" draws it. What Modelling shows and does stays (M5's step
map, pictures, stage and sets; modelling-pipeline.md M4's commands, `approve_model_step`,
`note_model_step`, `run_model_step`, `view_model`, `new_model`, `new_model_part`): what changes is
where it is drawn. `show_modelling_panel {"object"}` opens an object's map and `{"object": ""}` the
objects' map; its `filter` goes with the list (refused with a sentence that says so). `get_state`'s
`editor.modelling.layout` says which map is shown (`level`: objects or object) and every node's
rectangle, so each stage is checked by commands and numbers.

- **a, the objects' map.** Modelling opens on the objects' map in place of the list
  (`DrawModellingList`), on the map's dotted ground: the heading "Modelling" and its line (N wait
  for you, N working, N failed, N placed in the game, each with its dot); "under way" a row of large
  nodes (look, title, word in its state's colour, eleven dots; ringed as a waiting, failed or
  working node is), then the dashed + New node, which opens `new_model`'s form; "placed in the game"
  rows of small nodes; a set's node its look as a stack with "N parts" on it; an Assets node at the
  right with the edge "placed" from the placed rows and a dashed "on your yes" from the row under
  way. Rows wrap; what still does not fit is counted (`shortened`) and the map scrolls with the
  wheel. A node's click is `show_modelling_panel {"object"}`. While no object is chosen nothing else
  is drawn: the step map and the drawer are b's and c's.
  Done (2026-12-08). `DrawModellingObjectsMap` (`EditorUIProjectSceneModelling.cpp`) draws it in
  place of `DrawModellingList`, which is gone with `DefaultModellingFilter` and the `filter`
  argument; `DrawDottedGround` gives it and the step map the same ground. A node is a top-level
  object; a set's parts are counted into its node, and a part under way lends the set its word
  ("Water: waiting for you"). Under way are the nodes whose state is not "placed", larger
  (a fifth of the width, 200 to 360 points), placed ones an eighth (156 to 230); Assets stands at
  the right, 170 wide, with "placed" from the end of the first placed row and "on your yes" dashed
  from + New to its top. The content scrolls (`objectsScroll`); + New opens the form in the drawer
  at the right with the map narrowed beside it, and again puts it away. Not as written: `filter`
  is refused by the command registry itself, as an argument it does not know ("bad arguments" with
  the schema, which no longer names it), not by a sentence of the command's; and part of b is done
  here, since with the list gone nothing else led back: an object chosen, its step map starts at
  the window's left (the drawer still at its right), the bar's Modelling is a button back to the
  objects' map (`flow.bar.buttons.modelling`, drawn only while an object is chosen), and Escape
  goes up a level (a picture, then the stage, then a part to its set, an object to the objects'
  map, the objects' map to the project's map). `get_state`'s `editor.modelling.layout` gives
  `level` (objects or object) and `objects`: its `rect`, `nodes` (each `name`, `rect`, `group`,
  `state`, `word`, `parts`, `dots`, `look`, `lookShown`, `partsBadge`, `seen`), `summary`,
  `edges`, `new`, `assets`, `contentHeight`, `viewHeight`, `scroll` and `shortened`.
  Verified in this branch's editor (port 9098, Windows) at 1280 x 716 and 2560 x 1436, dark and
  light: 24 checks on Sands (one node a top-level object, the campus a set of seven with its badge
  inside its picture, nothing overlapping, outside the map or shortened, the placed below and
  smaller, the heading's count, both edges, every look shown, `filter` refused, a node's click
  opening its map from the window's left, the bar's Modelling and Escape going back, Escape on the
  water tank going to the campus and on the objects' map to the project's map, + New opening and
  putting away its form beside the map), 22 on the test project's `flow_crate`, and `tabs-test.py`.
  The scripts of m5a to m5d read the list (`listShown`, `filter`) and stop where it went: carrying
  their checks of the step map, pictures, stage and lanes over is b's.
- **b, the object's map across the window.** An object chosen, its step map (`DrawModellingStepMap`)
  takes the whole window under the bar, its cards grown to it (six to a row, as wide as the window
  allows), D14's lanes between the rows for a set, its heading and "part of" as now. The bar's
  crumb is Desert Sweepers / Modelling / the set / the part, Modelling a button back to the
  objects' map. Escape goes up a level (a part to its set, an object to the objects' map, the
  objects' map to the project's map), unless a card, a picture or the stage laid over is open,
  which it shuts first. The drawer is not drawn yet: a step's click chooses it, as now.
  Partly done in a: the list gone, the step map begins at the window's left with the drawer still
  at its right, and the crumb and Escape lead back. Left for b: the cards grown to the window, the
  drawer kept only until c, and m5a to m5d's checks carried over to the maps.
  Done (2026-12-08). An object opens on its step map across the window, with no drawer and no
  card marked. Its cards are as wide as a row of them fits the map, up to 300 points, and as tall
  as two rows and a set's lanes at their full height let them be, their pictures five to three
  (300 x 223 at 2560 x 1440; at 1280 x 720 the campus's seven lanes hold them lower). Not as
  written: the drawer is not gone in b but opened on demand, so the user's word stays reachable
  until c moves it into a card: a step's click (`show_modelling_panel {"step"}`) opens the step's
  drawer at the right, the map narrowed beside it and the card marked; a click on the card again,
  Escape or `{"step": ""}` shut it (`step`'s schema takes ""), and another object's map, a lane's
  part or a new object's opens with it shut (a new object made opens on its first step, the drawer
  open). The model stage is the drawer's: it stands only while the drawer is open, which `stage`
  and a picture opened also open. Escape now shuts a picture, then a stage laid over the map, then
  the drawer, then goes up. "Six to a row" stays as M5 d left it: the first row runs to the parts
  breakdown, seven of Sands' twelve steps. `get_state`'s `editor.modelling.layout` gains
  `drawerOpen`.
  Verified in this branch's editor (port 9098, Windows) at 1296 x 790 and 2576 x 1479 windows, dark
  and light, by m6b-check.py, which carries m5a to m5d's checks over to the maps: 152 checks on
  Sands (the air tanks, the campus and its water tank, each chosen by its node's click: its map
  across the window with no drawer, twelve cards in their two rows and eleven links in their
  colours, inside the map, none on another, nothing shortened, every picture shown inside its card,
  the cards past 176 points on the big window; a step's click opening the drawer beside the map
  with that card marked, a click again, Escape and `{"step": ""}` shutting it; the look opened over
  the map and Escape shutting it before the drawer; the campus's seven lanes between the rows, each
  with its look, dots and word, a lane's click opening the part with the drawer shut, its heading,
  the bar's set button and Escape leading back; build, bake, review and place on the stage at the
  drawer's top with the game drawn there, a drag turning it, a scroll closer, laid over the map and
  put back by Escape, and the drawer shut taking the stage away with no drag turning the camera),
  26 on the test project's `flow_crate`, m6a-check.py's 24 again and `tabs-test.py`.
- **c, the step's card in place.** A step's node opens its card beside it (right of it, else left;
  never over its own node), as the project's map opens Build's (`DrawFlowNodeCard`): its name, the
  object's title and Esc; what the drawer holds today (`DrawModellingDetail`), its pictures across
  the card, its line, state, numbers and log folded, and the user's word (Approve, what to mend, Fix
  with a note, Run). A card taller than the window scrolls inside. A picture opens over the map as
  now; + New's form and a part's (`new_model_part`) open in the card beside their node. A click
  outside the card or Escape shuts it. The drawer is gone.
  Done (2026-12-08). A step's node opens its card beside it: right of it when it fits, else left,
  else at the window's right, its top at the node's and held in the window, 27 % of the window wide
  (340 to 440 points), as tall as it holds and at most the window. Its head is the step's dot and
  name, the object's title dim ("of" the set for a part's form) and Esc; under it the step's detail
  as the drawer had it, the log folded behind "The log, N entries" (`{"kind": "log"}` unfolds it),
  scrolling with the wheel. The map is not narrowed and the node stays marked. A click on the node
  again or on bare map, Esc, Escape or `{"step": ""}` shut it. + New's form opens in a card beside
  + New, a part's (the split's box, `new_model_part`) beside the split. A picture opens over the
  window's free side beside the card (`layout.picture`). Not as written: d came with it, since the
  drawer the stage stood in is gone, below. The numbers stay unfolded, the log alone folded. An open
  card lies over the nodes beside it, which take no pointer, as the project map's Build card does.
  Esc and Escape cancel a form even from one of its fields, and putting a form away lets go of its
  field's focus, which had kept Escape from every later card. `show_modelling_panel`'s `stage` takes
  "card" where it took "drawer", which is refused. `get_state`'s `editor.modelling.layout` gives
  `card`, `cardOpen`, `cardOf` (the node it is beside), `cardHead`, `cardEscape`, `cardDetail`,
  `logShown`, `cardScroll`, `cardContent`, `picture` and `cardShown` for `drawer`, `drawerOpen` and
  `drawerShown`.
  Verified in this branch's editor (port 9098, Windows) at 1296 x 790 and 2576 x 1479 windows, dark
  and light, by m6c-check.py, which carries m6b's checks over to the card: 283 checks on Sands (the
  air tanks, the campus and its water tank; each of the twelve steps' card beside its node, never
  over it, in the window, the map not narrowed, its head and Esc at its top; shut by the node, Esc,
  Escape, bare map and `{"step": ""}`; a node under the open card taking no click and a bare one
  switching the card; the log folded and unfolded; the campus's bake card, taller than the small
  window, held to it and scrolled; the look over the window beside the card; the lanes and the way
  back; build, bake, review and place on the stage at the card's top, turned, zoomed, laid over the
  map with the card at the window's right and its detail under its head, put back under the stage
  by Escape, taken away with the card; + New's form in a card beside it, put away by Esc and
  Escape), 65 on the test project's `flow_crate`, m6a-check.py's 24, the split's part form in a card
  beside the split node (g88a-split6c-check.py, 16, on a check object made and removed again) and
  `tabs-test.py`.
- **d, the model in the card.** For build, bake, review and place the card's top is the model
  stage (`DrawModellingStage`), turned by the Scene camera as now; "The model, over the map" lays it
  over the map with the card beside it, Escape putting it back. The game comes back when the
  workspace shuts, as now.
  Done in c (2026-12-08): the stage stands at the card's top under its head, four to three and at
  most 45 % of the window's height, the detail under it; laid over, it takes the window's left and
  the card the window's right at full height, its detail under its head. The button keeps its name,
  "Over the map", and "Back  Esc" when laid over.
- **D16 The Game is a map of its own** (the user, 2026-12-09: "Assets ve Build node'larını Game
  node'unun içine alalım. Game node'una girdiğimizde orda da bir node görünümü olsun"). The
  project's map keeps four nodes, Modelling, Architect, Game and Export; Assets and Build go inside
  the Game, beside a third node, the Scene, which is the game itself and opens the viewport. The
  Game's card on the project's map sums the three up (Build's state while Build is not ready, else
  the Scene's) and still shows the game's picture, Scene and Play going straight to the viewport. A
  click on it opens the Game's map, as an object's node opens its step map in Modelling (D15): a
  map across the window under the bar's crumb, Escape and the crumb going back up. Build's and
  Assets' cards open beside their nodes there (D6), and the trust question is Build's alone, so the
  Game's map has no buttons in its bar.
- **D17 The code is a node, and Build stands between it and the game** (the user, 2026-12-09, on
  M7's Game map: "buraya yeni bir node koysak, codes diye. Assets ve Codes, Build node'una
  bağlansa, ve Build node'u da tek başına game node'una bağlansa?"). The Game's map gains Codes,
  the project's `src/` counted as Assets counts `assets/`: Assets and Codes go into Build, and Build
  alone into the Scene. Its card says what the code is (files and lines by kind, the behaviours,
  the file written last) and shows its folder, as Assets' does; its state stays ready, since what
  the code waits for (trust, a failed build) is Build's.
- **D18 Modelling is a kind of node, made as often as wanted** (the user, 2026-12-09: "Modelling
  bir node türü olsa, ve istediğimiz zaman yenisini oluşturabilsek, ve o da game'e bağlansa.
  Böylece farklı bağlamlardaki modelleme işlerini ayrı ayrı yürütebiliriz. kendi klasör yapısını
  açar sadece ordaki modelleri gösterir"; and on the questions asked: under `modelling/<name>/`,
  every model into `assets/models`, style shared unless the node writes its own). The project's
  first Modelling stays as it was, its folders what `modelling.json` says (Sands' under
  `tools/art/`). Every other is an entry of `modelling.json`'s `"nodes"`, made by the map's
  + Modelling (only its name asked) or `new_modelling_node`: its objects, images, drafts and
  concepts in `modelling/<id>/`, its models in the project's one models folder with every node's
  (the game loads them from one place, and Assets counts them all), its style and palette the
  project's unless its entry says its own, the kit, the drawing tool and the kinds the project's.
  Each stands on the project's map with its edge into the Game, and its workspace shows its own
  objects alone; every pipeline command runs in the node it is given, else the one shown.
- **D19 The map's heading has no title** (the user, 2026-12-13: "sol üstteki Desert Sweepers
  başlığını kaldıralım", of the project's map). The bar's first crumb names the project, so the map's
  heading is only the line that sums it up, standing where the title stood, and the map's columns
  begin 24 points higher. The title was renamed by a click on it there (M2 a); nothing else renames a
  project now.
- **D21 No legend of the states on the map** (the user, 2026-12-13: "sol alttaki 4 boncuk
  kısmını kaldıralım", of the project map's ready, waits for you, working and failed under its
  cards). The map draws no legend: every card says its state in words beside its dot. With D20
  nothing stands at the map's foot.
- **D22 No Architect node** (the user, 2026-12-13, architect-agent.md D7: the Architect removed
  from the editor). The project's map has three nodes, Modelling into the Game and the Game into
  Export; the Architect's card, its field and its edge are gone, and `flow.architectField` with
  them.
- **D23 No trust question on the top bar** (the user, 2026-12-14: "bu görünümde sağ üstteki
  build it kısmını kaldıralım", of the project's map, then "burda da", of the viewport). The bar
  never asks "This project has code. Build and run it?" with its Build it and Not now: it only
  says a build under way or a failure. Code not yet trusted is asked about by the viewport's
  middle (`DrawUnbuiltNotice`, Build it) and by the Game's map's Build card, whose button is
  Build it while the code waits (`trust_code`); `decline_code` is the command's alone.
- **D24 No wire from a Modelling node into the Game** (the user, 2026-12-13: "modelling node'ları
  ile game arasındaki bağlantıyı da kaldırabiliriz", after combined-modelling.md D64 left putting a
  model in the scene to the AI). A Modelling node finishes models into the project's models and is
  wired to nothing: D18's edge "models" into the Game is gone from the map and from `flow.edges`;
  the Game into Export is the map's one wire.
- **D25 The Game's map stands as the project's map does** (the user, 2026-12-14: "bu sayfanın grid
  görünümü, yapısı ve topBand görünümü ve yapısı ana sayfa gibi olmalı", of the Game's map). D16's
  card under the bar, its own dots and its heading "Game" are gone: the Game's map is drawn on the
  project's map's ground (`DrawMapGround`: the viewport's colour and the rows of dots 22 points
  apart from the window's top, going on under the bar's card, which floats on them), its heading
  only the summing line at the project's map's place (the name is the bar's last crumb), its
  columns within the project's map's margins.
- **D26 The bar is the screen's being gone to, and stays on top** (the user, 2026-12-14: "bu
  sayfadayken scene node'una girdiğimde, topBand flick'liyor", of entering the Scene from the Game's
  map, then "bar'ın altında durdurmak yerine, bar üstte kalsın, geçiş altından devam etsin"). For the
  0.2 s a card grew into its screen (M2 c) the bar was the map's, and it became the viewport's only at
  the end, its toggle, Play and buttons popping in. It is now the screen's being gone to from the
  frame it is asked for (`flow.isShown`, `IsGameMapShown`, not the maps drawn under the growing card),
  going in and coming back alike; the card still grows over the whole window, under the bar, which
  is drawn after it.
- **D27 Pause right of Stop while the game runs** (the user, 2026-12-14: "oyun play'de iken, stop
  tuşunun sağına pause tuşunu da koyalım"). While the game runs, the Game viewport's bar has a Pause
  button right of Play/Stop (which keeps the bar's middle), filled while the game is held, as Play is
  while it runs; a press runs `pause`, or `resume` when it is held. It is gone when the game stops.
- **D28 Leaving the viewport holds the game** (the user, 2026-12-14: "editor'de bu node'un dışına
  çıkarsak oyun pause olsun"). A running game whose viewport is left, for the Game's map, the
  project's map or Modelling, however it is left, is held there (`pause`, logged as from "leaving the
  viewport"): it waits where it was, and opened again the viewport shows Pause filled, and the game
  goes on with Pause or `resume`. Nothing lets it go on by itself; Stop and leaving the project stop
  it as before.

Each stage is checked on Sands in this branch's editor (its campus a set of seven, its water tank,
its air tanks and the rest placed) and on the test project's `flow_crate`, with nothing shortened
or overlapping, both appearances, at 1280 x 720 and the user's 2560 x 1440; the earlier checks
(m5a to m5d's among them, changed where the list and drawer went) and `tabs-test.py` pass.

### M7 The Game's own map (D16)

Done 2026-12-09, on `claude/remove-top-right-buttons-485f79`.

- The nodes (`EditorUIProjectSceneFlow.cpp`): `Node::in` and `Edge::in` ("" or "game"); a Scene
  node with the Game's old facts and words; the Game a roll-up of Build, Assets and the Scene
  (`facts.build`, `facts.assets`, `stateOf`); the edges modelling→game, architect→game,
  game→export, and inside assets→scene "place" and build→scene "module"; the summary of the
  project's map counts its own four, and `flow.gameSummary`, `gameWaiting`, `gameFailed` the
  Game's three. `flow.gameLevel` (map or view) says where the Game stands, and `OpenFlowNode`
  moves between the levels with a transition from the card it leaves (`Transition::map`,
  `hasPicture`); `open_node` of build or assets from the project's map opens the Game's map
  first; `OpenWorkspaceFor` (D9) opens the viewport from either map.
- The drawing (`EditorUIProjectSceneFlowMap.cpp`): `DrawGameMap`, a side-panel card with dots, a
  heading and the three nodes (Assets over Build in a narrow column, the Scene as large as fits,
  its picture taken again when it changes size); `DrawFlowEdge` shared by both maps;
  `ShownFlowCards` anchors a small node's card on whichever map is shown, never over the Game
  map's heading; the Game card's bottom line "Build: <word>" in Build's colour while Build is
  not ready; the viewport's crumb names Game as a button back to its map (`barButtons["game"]`).
- The frame and the bar (`EditorUIProjectScene.cpp`): the Game's map drawn in the viewport's
  place, its bar the crumb alone (no toggle, no Play, no trust question), the unbuilt notice and
  the object menu kept off it, a small node's card held while a transition runs.
- Commands and docs: `open_node`'s `scene`, `show_flow`'s and `open_node`'s descriptions and
  answers, the key gate on either map, `ghost-mcp.py`'s instructions, SCENES.md's rows.

Checked in this branch's editor (build 1253) on the test project, at 1280 x 720: the project's map
with four nodes and the Game ringed "code to trust" with "Build: code to trust" under its picture;
a click on it grows the Game's map, Build ringed and its edge waiting; Build's card beside its
node with Trust and build; Escape closes the card, a second Escape goes back to the project's map;
Open grows the viewport out of the Scene card, the bar's Game shrinks it back; `trust_code`
builds and the Scene card shows the game; `play` from the Game's map opens the viewport, `show_flow`
and `show_flow false` come back to it; `open_node build` in the viewport opens its card under the
bar; `open_node assets` from the project's map opens the Game's map with Assets' card, which
first covered the heading's line and now stays under it.

### M8 The Codes node (D17)

Done 2026-12-09, on `claude/game-map-codes-node`.

- `EditorUIProjectSceneFlow.cpp`: `CountCode` counts `src/` on the assets' worker every 10 s
  (sources, headers and others by files, lines and bytes, the behaviours under
  `src/behaviours/`, the file written last), into `flow.codeCounts`; a Codes node (`in` game,
  word "N files"), the Game's facts `codes`; the edges assets→build "assets", codes→build "code",
  build→scene "module"; `open_node codes` from the project's map opens the Game's map first.
- `EditorUIProjectSceneFlowMap.cpp`: the Game's map in three columns, Assets over Codes, Build
  level with the Scene's middle, the Scene; Codes' node and its card, with Show the folder.
- `EditorUIProjectSceneCommands.cpp`: `show_code_folder`; `open_node`'s and `show_flow`'s words.

Checked in this branch's editor (build 1253) on a new project, at 1280 x 720 and 2000 x 1300 (the
user's window): the three columns with nothing shortened; Codes "2 files" (Game.cpp and the
behaviours' README), then "3 files", "1 behaviour · 21 lines" and the new file named as written
last within a reading of a behaviour added outside the editor; `open_node codes` from the
project's map opening the Game's map with its card under the node.

### M9 Modelling nodes (D18)

Done 2026-12-09, on `claude/game-map-codes-node`.

- `tools/modelling/project.py`: `"nodes"` in `modelling.json`, checked (an id of lower-case letters,
  digits and hyphens; name, objects, images, drafts, concepts, style, palette), `UseNode` and the
  chosen node's folders, style and palette over the project's in `Settings`, `NodesListed`,
  `MakeNode` (the entry written with the file's keys in their order, the four folders made).
  `pipeline.py`: `--node`, `nodes [--objects] [--json]`, `new-node <id> --name`; `list --json`
  names its node. `test_pipeline.py`: a node's own objects, its folders, its style over the
  project's, the models' folder shared, the refusals (69 tests pass).
- `EditorUIProjectSceneModelling.cpp`: `RunPipeline` takes the node; every pipeline command takes
  `node` (default the node the workspace shows, `PipelineNodeScope`), its busy key the project,
  node and object; `modelling.node` and `ShowModellingNode` (another node starts the readings
  anew); `show_modelling_panel {"node"}`; `new_modelling_node {"name", "id", "open"}`;
  `ReadModellingNodes`, `nodes --objects` on the flow's worker every 10 s, no Python started for a
  project without `"nodes"`; the workspace's heading the node's name.
- `EditorUIProjectSceneFlow.cpp`: a node per Modelling node (`modelling`, `modelling:<id>`), each
  summed from its own list (the panel's for the one shown), each with its edge "models" into the
  Game; Assets counts every node's placed models; `open_node modelling:<id>`, the bar's name.
- `EditorUIProjectSceneFlowMap.cpp`: the Modelling nodes one over another at the left, + Modelling
  under them (a field for the name, Enter makes, Escape lets go), the Architect under that; each
  shows its objects under way while the column has room, then its count, then its title row alone.

Checked in this branch's editor (build 1253) on a new project at 1280 x 720: + Modelling clicked,
"Binalar" typed and Enter made `modelling/binalar/` and its card with an edge into the Game;
`new_modelling_node {"name": "Araçlar Ve Şeyler"}` made `araclar-ve-seyler`; `new_model` in it
listed only there (`list_models` "truck", `list_models {"node": ""}` "crate"); its workspace and
bar named it; the first node's workspace still showed only the crate; Escape let a name go; five
nodes fit with their title rows alone.

## Acceptance

- Opening a project shows the map: four nodes (six before D16, Assets and Build now inside the Game), each state the one `get_state` reads from the
  service that owns it, and Sands' Modelling node agreeing with `list_models`.
- Every node opens by click, by key and by `open_node`, and every workspace goes back by its
  title, by M and by `show_flow`.
- A step waiting for the user, a failed build and a running build each show on the map, without
  opening anything, within the time their source is read.
- Everything the editor does today is still done, and by the same commands: the skills that drive
  it (`new-editor-window`, `export-project`, Sands' `prop-modelle`) run unchanged.
- Both appearances, the window from 1280 x 720 up, Windows; macOS when a Mac builds it.

## Log

- 2026-12-06: the user asked for the design (their words in "Problem"). The editor's project
  screen, its theme and BendGUI were read; a clickable page of three directions was made, with the
  same workspaces behind each and three states of a project (calm, work waiting, working), and
  shown as a private artifact page. The user chose A, then answered four questions with the
  recommended answer each (D2 to D5). This plan written; nothing built.
- 2026-12-06: the user approved the plan as written, D6 to D12 included: "Onayla, başla". M1 a
  begun.
- 2026-12-06: M1 a done: `DrawCurve` in project-gui (a35ab72, not pushed), the `show_curve_test` card and
  its measure, all passing at 1x. Stopped for the user's word before M1 b.
- 2026-12-06: the user: "Evet, M1 b". M1 b done: the flow's state and its two commands, 17 checks by
  commands passing; the pipeline's list rows gained each step's gate and whether it is made, since
  "waiting" in a condition is also a step not made yet. Stopped for the user's word before M1 c.
- 2026-12-06: the user: "Evet, M1 c". M1 c done: the map drawn in place of the viewport, a project
  opening on it, its nodes by click, key and command, D9 by a hook in the command registry, the
  game's picture copied on the GPU (the read back measured a frame and more), the Game card growing
  in a large window (2560 left the map a small island). 22 checks pass; Sands built and played from
  the map; `tabs-test.py` passes once the scene's destructor takes its state section and hook away.
  Stopped for the user's word before M2.
- 2026-12-06: the user: "Yes, M2". M2 a done: the workspaces' bar (the way back, the name, the
  small flow), the cube gone, the title renamed on the map's heading; 9 checks by clicks at the
  bar's points and M1 c's 22 pass. Stopped for the user's word before M2 b.
- 2026-12-06: the user: "Yes, M2 b". M2 b done: Build, Export and Assets open a card beside their
  node or under its dot, each with its one action (`stop_build` new for Build's Stop), and the
  map's Architect line is a field that opens the chat with the words sent. 24 checks by commands
  and clicks, M1 c's 22, M2 a's 9 and `tabs-test.py` pass. Stopped for the user's word before M2 c.
- 2026-12-06: the user: "Yes, M2 c". M2 c done: a workspace grows out of its node and goes back
  into it, 0.2 s on an ease out, both theme constants; each frame kept in `flow.transition` and
  checked against the curve (33 checks), the earlier checks and `tabs-test.py` pass. M2 is done.
  Stopped for the user's word before M3.
- 2026-12-06: the user: "Yes, M3 a". M3 a done: what the map draws alive is kept in
  `flow.layout.rings` and `flow.layout.edges`, and a failed build names its file and line on the
  map and in its card. 15 checks (a waiting model, a running build's moving dashes, a failed
  build), the earlier checks and `tabs-test.py` pass. Stopped for the user's word before M3 b.
- 2026-12-06: the user: "Yes, M3 b". M3 b done: the map's sum travels in the tab's record, the
  strip's dots take the map's colours, `list_tabs` and Home's rows (`editor.home.rows`) carry it.
  12 checks with a second tab on Home, the earlier checks and `tabs-test.py` pass. M3 is done.
  Stopped for the user's word on M4.
- 2026-12-06: the user: "Export history first". M4 a written and done: each export's line in
  `export/history.json`, the Export node's last version, kind, age and size, its card the last
  three, and "changed since" by a walk of what the export carries. 10 checks with real exports, the
  earlier checks and `tabs-test.py` pass. A mutex destroyed while held (the reading let go inside
  its own lock) aborted the Debug editor on the first try; found and mended before the checks.
  Stopped for the user's word on the next of M4.
- 2026-12-06: asked whether "changed since" should ring the Export node amber, as the mockup drew
  it, the user: "Keep it unringed". Kept as built.
- 2026-12-06: the user: "Assets list next". M4 b written and done: `assets/` counted by kind on a
  worker, the node's word the files' count, the map's card its kinds, the node's card a line a kind
  with Show the folder (`show_assets_folder`). 11 checks with Sands' assets copied into the test
  project, the earlier checks and `tabs-test.py` pass. Stopped for the user's word on the next of
  M4.
- 2026-12-06: the user: "Last run's length". M4 c written and done: each run measured by the
  editor's frames, its length, frame rate and slowest frame kept per project in the editor's
  `work/runs.json`, the Game card's line "the last run 6 s, 120 fps". 8 checks with real runs, the
  earlier checks and `tabs-test.py` pass. Stopped for the user's word on D12.
- 2026-12-07: the user: "Yes, D12", then on four questions: both kinds (run and open), a row under
  the six, Sands' Tests, Release notes and Design page, and the code's trust for commands. M4 d
  written and done: 19 checks on the test project, and Sands' Tests run from its node (465 tests
  passed); the earlier checks and `tabs-test.py` pass. M4 is done. Stopped for the user's word.
- 2026-12-07: the user: "Plan M5". Today's Modelling and the mockup's three columns shot and
  compared; on four questions the user chose the filter (all, waiting, placed) and asked for "farklı
  bir tasarım" and something else for the pictures and the word. Three designs were drawn in the
  mockup on Sands' real pipeline pictures (Sahne, Adım haritası, Masa); the user asked that a set's
  parts be seen apart, which was drawn into all three, then chose the step map ("2. adımı
  geliştirelim") and its parts as flows of their own ("bu mantık güzel. her alt parça, ayrı bir
  model flow'u gibi olur"). D13 and D14 written, M5 written in four stages; nothing built.
- 2026-12-07: the user: "Yes, M5 a". M5 a built and verified: the list with its chips, the step
  map over the model stage and the drawer; Sands' `project.json` kept its nodes once an opened
  project's save was mended. Stopped for the user's word on M5 b.
- 2026-12-07: the user: "Yes, M5 b". M5 b built and verified: each step's picture on its card, each
  object's look in its row (`pipeline.py list` gives it), Escape shutting an opened picture; the
  drawer's pictures stay across its width. Stopped for the user's word on M5 c.
- 2026-12-07: the user: "Yes, M5 c". M5 c built and verified: the model on a stage at the drawer's
  top, turned and zoomed there, laid over the map by its button and put back by Escape; the game
  is drawn nowhere else in the workspace. Stopped for the user's word on M5 d.
- 2026-12-07: the user: "geç". M5 d built and verified: a set's parts as lanes between its parts
  and build cards, a lane opening the part's own map, its heading and the bar's crumb leading back
  to the set, the list folding a set's parts while another object is chosen (a stack with its
  number on the row's look). M5 is done. Stopped for the user's word.
- 2026-12-08: the user, of the small flow in Modelling's bar: "bu göstergeyi kaldırabiliriz"
  (relayed by their session, Sands' G88 work going on in this branch). Taken out of the bar in
  Game and Modelling alike (it is one widget, `DrawFlowBarNodes`, removed); the gizmos stand
  where it began, the code's status reaching up to them, and a node's card opened in a workspace
  (`open_node`, keys 1 to 6) is placed under the bar's middle. D7 and SCENES.md say so.
- 2026-12-08: the user: "1-6 tuşlarını da kaldır". The keys 1 to 6 that opened the nodes in D3's
  order are unbound (M stays the map's), and the map's keys line at its bottom right no longer
  names them; `open_node`'s description, the MCP server's instructions, D8 and SCENES.md follow.
- 2026-12-08: the user, of the gizmos, Mute, Adjust and Export at the right of Modelling's bar:
  "model'ing sayfasında bu butonlar olmasın". `DrawTopToolbar` draws none of them in the Modelling
  workspace, only the code's status out to the bar's right end; the map's bar and Game's keep them.
  D7 and SCENES.md say so.
- 2026-12-08: the user: "modeling sayfası da ana sayfa gibi, tamamen node yapısında olsun artık".
  Three directions drawn in the mockup (its "Modelling, tamamen node (M6)" buttons): 1 nested maps
  (the objects' map, an object's own step map, a step's card in place), 2 a line board (the steps
  as stations, an object a line stopping where it is), 3 a map that opens an object's steps under
  it. The user chose "1 · İç içe harita": D15, and M6 in four stages, a to d.
- 2026-12-08: M6 a, on the user's "Evet, M6 a": Modelling opens on its objects' map, the list and
  its `filter` gone; with nothing else leading back, the crumb's Modelling button and Escape going
  up a level, b's, came with it. Checked on Sands (24) and `flow_crate` (22) at both sizes and
  appearances.
- 2026-12-08: M6 b, on the user's "Evet, M6 b": the step map across the window, its cards grown to
  it, the drawer opened by a step's click and shut by Escape, the card again or step "", so the
  user's word stays reachable until c. Checked on Sands (152) and `flow_crate` (26) at both sizes
  and appearances; the m5 checks carried over to the maps.
- 2026-12-08: M6 c, on the user's "Evet, M6 c": a step's card opens beside its node with the model
  stage at its top, so d came with it and the drawer is gone; forms open in cards beside their
  nodes. The first look laid over found the card's detail drawn under the stage that was no longer
  in it, empty; `cardDetail` and a check came with the fix. Checked on Sands (283) and `flow_crate`
  (65) at both sizes and appearances.
- 2026-12-08: at the user's "Merge et", M6 and Modelling's bar without the game's buttons were
  merged into master (`1a3f6928`) and pushed, the version stepped to 1247 and the master editor
  built again; Sands' prop-modelle and bina-tasarla name the split's card where they named its
  drawer (Sands' `963c3dc7`). Every milestone of this plan is done.
- 2026-12-09: at the user's "Assets ve Build node'larını Game node'unun içine alalım. Game
  node'una girdiğimizde orda da bir node görünümü olsun", D16 and M7: the Game a map of its own
  with Assets, Build and the Scene, the project's map four nodes. Built (1253) and checked in this
  branch's editor; Assets' card opened from the project's map covered the Game map's heading line
  at first and was held under it.
- 2026-12-09: M7 merged into master (`7a501850`, build 1253) at the user's "Master'a al". At their
  next word, on M7's Game map, D17 and M8: a Codes node, Assets and Codes into Build, Build alone
  into the Scene. Built and checked in this branch's editor.
- 2026-12-09: at the user's next word, D18 and M9: Modelling a kind of node, made from the map's
  + Modelling or `new_modelling_node`, each with its own folders under `modelling/<id>/` and its
  edge into the Game. Built (1253) and checked in this branch's editor.
- 2026-12-13, on `claude/tab-marks-off`: at the user's word ("bu iki boncuğu artık göstermeyelim", of
  the red and amber dots on a project's tab), the shell's strip no longer draws the map's failed and
  waiting as the tab's marks (`EditorUI::DrawTabStrip`); the tab's own red (ended, not answering, a build
  failed), the working pulse and the green of a turn unseen stay, and so do Home's rows and `list_tabs`'
  `flow`. On the same branch, at the user's next word ("bu görünümde, top band'de export tuşunu
  kaldıralım", of the Game's viewport): the top bar has no Export button, Adjust standing at its right
  end; the map's Export node and `show_export_popup` open the popup.
- 2026-12-13: D19 on `claude/map-without-title`, checked in the worktree's editor (1278) by a
  picture of a new project's map: no title at its top left, "Nothing waits for you" in its place,
  the project's name in the bar's crumb alone.
- 2026-12-13: D20 (first written as D19, renumbered at the merge beside the title's D19), on `claude/angry-turing-19e0b1`: the keys line at the map's bottom right taken
  away; verified by a picture of the project's map in the worktree's editor.
- 2026-12-13: D21 (first written as D19, renumbered at the merge beside the title's D19 and the
  keys' D20), on `claude/vigilant-elion-d4b22d`: the map's legend of the four states taken away;
  verified by a picture of a new project's map in the worktree's editor (1278), its bottom left empty.
- 2026-12-13: D22, on `claude/architect-removal-discussion-57e18e`: the Architect's node taken off
  the map with the Architect itself; verified by a picture of a new project's map in the
  worktree's editor (1285): Modelling, Game and Export, no overlap.
- 2026-12-14: D23, on `claude/confident-newton-29f972`: the top bar's trust question taken out
  (`DrawTrustPrompt` gone), Build it on the Game's map's Build card while the code waits. Verified in
  the worktree's editor (1287) on a new project whose `src/Game.cpp` was edited outside and opened
  again: the project's map, the Game's map and the Scene view pictured with nothing on the bar's
  right but the viewport's own buttons, the viewport's middle saying Build it, and a click on the
  Build card's Build it logged `trust_code (map): Built in 0.55 s`.
- 2026-12-14: D24 (written D23 on its branch), on `claude/modelling-unwired`: the models wires taken off the project's map; verified in the
  worktree's editor (1290) on a copy of the Sand Officer's project: `flow.edges` holds the Game into
  Export and the Game map's three, no `models`, and a picture of the map shows the two Modelling
  nodes wired to nothing.
- 2026-12-14: D25, on `claude/game-map-as-project-map`. Verified in the worktree's editor (1292) on a
  copy of the Sand Officer's project at 1280 x 720: pictures of the Game's map and the project's map
  side by side show the same ground, dots under the bar and heading line; Build's card opened under
  its node, and the Scene's Open went into the viewport and back.
- 2026-12-14: D26, on `claude/scene-enter-still-bar`. A first try that stopped the growing card under
  the bar was undone at the user's word. Verified in the worktree's editor (1293) on a copy of the
  Sand Officer's project: pictures taken as fast as the agent server gives them from the Scene's
  click show the viewport's bar (path, Scene and Game, Play, the four buttons) from the first frame,
  over the card still growing on the Game's map, and going back the map's bar from the first frame.
- 2026-12-14: D27, on `claude/pause-beside-stop`. Verified in the worktree's editor (1295) on a copy
  of the Sand Officer's project, played: the bar pictured with Pause right of Stop; a press on it by
  `/input` logged `pause (click): Paused.` and pictured it filled, `game.paused` true; a second
  logged `resume (click): Resumed.`; stopped, the bar pictured with Play alone.
- 2026-12-14: D28, on `claude/pause-beside-stop`. Verified in the worktree's editor (1295) on the
  same copy, played, by `get_state` after each move: to the Game's map, to the project's map and to
  Modelling each logged `pause (leaving the viewport): Paused.` with `game.paused` true and the run
  kept; back in the viewport it was still held, Pause filled, until `resume`.
- 2026-12-14: the user saw the HUD change on a held game when the Game view was clicked ("oyun
  paused olduğu halde, mouse ile GameView'a focus olduğumda oyunun içeriği değişiyor"). A held run
  is not updated but is drawn, and Sands lays its HUD out while drawing, reading
  `Input::IsPointerCaptured`; the editor handed the user's cursor to a held run on a click, so the
  HUD said the mouse looked while nothing could. Now a held run is never handed the user's cursor,
  and one handed it lets it go when held (`EditorUI.cpp`, `isRunHeld`); an agent's look through
  `step_frames` is as it was. Verified on `claude/no-look-while-paused` (build 1299) in a window of
  the worktree's own, focused, with a project whose game asks for the cursor every update and
  clicks sent as the user's hand (`X-Ghost-As-User`): running, a click captured it; held, a click
  did not; resumed, a click captured it; captured, then paused, it was let go.
