# Intelligence Combined Modelling

**Status:** active (2026-12-14): G1 to G12, S1 to S4 and D40 to D65 are on master; D66 and D67, the stage laid
over the map with no card beside it and no Back, are on `claude/stage-without-card`; the head's own next step stays set aside.

## Problem

A model in the pipeline (modelling-pipeline.md) is built by one script in one method: `build.py`, a
Blender script on the project's kit. That suits a toolbox. It did not suit Sands' main character. Between
2026-12-09 and 2026-12-11 the Sand Officer was made seven ways, one a session, each measured on its
sheet by the pipeline's own measure (Sands' `tools/art/concepts/sand-officer.md`, on its branch
`claude/redesign-main-character-97927b`; mean distance between the outlines, front, left, back, right;
the head's on the head's sheet, but the field's row, which is the body's on its own):

| Method | On the sheet (mm) | Good at | Bad at |
|---|---|---|---|
| polygons, a lathe (the set's head) | 1.0, 1.2, 1.1, 1.5 | a game mesh at once | no smile in its shape, soft dents for sockets |
| voxels over Tripo's mesh (OpenVDB) | 2.5, 3.0, 2.6, 2.8 | joining volumes, cutting parts by a map | fitted to the volume, not the drawing |
| a signed distance field, fitted (the body) | 1.9, 1.9, 2.7, 1.6 | smooth limbs, fitted to the outlines by itself | simple shapes only: a flat palm, round cones |
| NURBS in OpenCASCADE | 0.7, 0.7, 0.8, 0.8 | exact outlines, exact cuts (sockets, a lofted groove), a smooth skin, `.step` | features crisper than the drawing's clay; fillets between free surfaces a lottery; no game mesh |
| Tripo H3.5 of four grey views (45 credits) | 0.5, 0.8, 0.6, 1.1 | the face's relief, read from shading | a rough skin, five million triangles, paid |
| sculpted in a live Blender by scripted strokes | 0.4, 1.1, 0.5, 1.2 | broad forms, a file a person can go on with | fine soft shapes came only with a shape to aim at; strokes need a window |
| Meshy (the user's own reference) | 1.1, 1.5, 1.2, 1.9 | the face the user wants: lids, bridge, a smile that is an open slot | outlines further from the sheet |

Each method was good at one kind of feature, and the best head so far is already a mix made by hand: the
sculpt's ball, the ears wrapped onto Tripo's, the face laid to Meshy's relief. But the mixing is 22 one-off
step files in a game's repository, run in a live Blender, and nothing says which method a feature should
take or why.

The user, 2026-12-11: "şimdi, ghost engine'de modelling bölümü için şöyle bir şey düşünüyorum. Intelligence
Combined Modelling; bu bir kaç farklı modelleme yöntemini gereksinimlere kombinleyerek kullanabilecek. Bunun
için temelde bir 3d model base'imiz olucak, bu muhtemelen poligon temelli olabilir ve blender tarafında
tutulabilir. Sonrasında başka node'lardan ona bazı gerekli parçalar gelebilecek. Mesela başka bir node'da,
parametrik modelling yöntemi ile ağızın eğimli şeklinde bir tüp modeli gelicek. Ve blender'daki base
model'den boolean difference ile ağız kısmına uygulancak. Bu mantıkla, şeklin gereksinimini ve en iyi hangi
yöntemle üretilebileceğini hesaplayıp uygulayabileceğiz."

## Goal

A model is a base and the features it needs. The base is polygons, kept on Blender's side. Each feature is
a part made by a node in the method that suits it, and an operation applies the part to the base. The whole
chain is scripts and rebuilds by one command. The result is judged against the drawing in millimetres as
the pipeline judges every model. For each feature, what the shape needs and which method makes it are
proposed, agreed with the user and recorded, so that the choice can later be reckoned from the records.

Since D13 the build is no longer one base and what is applied to it. It is a graph: nodes of types, each
with inputs and outputs, wired freely, so that each model and each region of a model can take the chain
that suits it, and a chain that proved itself is used again as one node. Making the product (the head, its
game mesh) waits until that structure stands; the head is then its first test, a pipeline built in it.

The first case is the user's own: the Sand Officer's mouth. Meshy's smile is an open slot 14.5 mm deep and
4 to 5 mm high; the sculpt's was a crease of 1.5 to 3.5 mm. A curved tube is made parametrically in one
node and taken out of the base by a boolean difference.

## Decisions

Taken with the user on 2026-12-11, one question at a time; each quotes the answer chosen.

- **D1 It lives inside the build step** (the user: "Build adımının içi (Önerilen)", over a node kind of
  its own on the project's map and over features as a set's parts). An object's steps stay as they are;
  only its build changes, from one `build.py` to a small map of nodes: a base, the nodes that make parts,
  and the operations. Sheet, measure, bake, review and place work as before. An object with a plain
  `build.py` is a recipe of one node, so nothing under way breaks (modelling-pipeline.md D4).
- **D2 Scripts build it, and the `.blend` is an output** (the user: "Script kurar, .blend çıktıdır
  (Önerilen)", over a `.blend` edited by hand as the source and over no `.blend` at all). Every node is a
  script and the chain rebuilds from nothing. What it writes is a `.blend` to open and look at: the base
  an object, each part an object of its own, each operation a modifier on the base, in order. A lasting
  change is written into a script or the recipe, never only into the `.blend`. A base made by hand or in a
  live Blender (the sculpted head) enters as a kept file, its SHA-1 and its maker recorded.
- **D3 Three ways to finish a cut's edge, chosen for each operation** (the user: "önerdiğin 3 yöntem de
  ayrı ayrı bulunabilir, modelin ihtiyacına göre seçeriz"). `volume`: base and part become signed distance
  grids, the boolean is taken there and the edge rounded by a radius in millimetres, then a mesh again.
  `band`: Blender's exact boolean, then smoothing only in a band round the seam that fades to nothing.
  `tool`: the roundness is the part's own shape, and the boolean stays exact. Which one an operation takes
  is proposed and agreed with its method (D4).
- **D4 Claude proposes, the user passes the table** (the user: "Claude önerir, tabloyu sen onaylarsın
  (Önerilen)", over no gate and over every feature built two ways). A new step, `recipe`, after `breakdown` (then `parts`, D40)
  and before `build`, on the user's words. Its table has a row a node: the feature, what its shape needs,
  the method, the operation and its edge, and why. Claude proposes each row from the engine's method
  knowledge (D6); the user passes the table or changes rows. Where a row is in doubt, two methods may be
  built and compared before it is passed.
- **D5 The judge is the whole model's measure** (the user: "Yalnız bütünün ölçümü", over each feature's
  own targets in millimetres and over numbers told with no gate). A combined model passes as every model
  does: the measure step's outline bands against the sheet, with volume and relief told. No feature carries
  a gate of its own. What lies inside the outlines (a mouth's depth) is the user's eye at review, as today.
- **D6 Records first, reckoning later** (the user: "Önce kayıt, hesap sonra (Önerilen)", over a scoring
  table from the start and over every feature raced by the system). The intelligence in this plan is two
  things: a method knowledge file in the engine (what each method is good and bad at, with the measure that
  showed it) and each recipe's records (a feature's needs, the method taken, why, the whole's numbers, the
  user's word). Claude reads both to propose. A reckoner that scores methods from a feature's needs is a
  milestone of its own (M6), started on the user's word once there are records to found it on.
- **D7 Each part in its own frame, placed by the recipe** (the user: "Her parça kendi düzeninde +
  yerleştirme", over every node writing in the object's frame in place). A node makes its part about an
  origin of its own, in metres, up +Z, its front +Y. Where it stands on the base and how it is turned is
  written in the recipe, as a set's `assembly.json` writes `at` and `turn`. A part can be moved without
  touching its script, stand more than once, and be used by another model.
- **D8 The tool, then the map, then the game mesh** (the user: "Araç → harita → oyun mesh'i (Önerilen)",
  over the editor's map first and over the game mesh before the map). The Python side first, proven on the
  mouth at the dense head's accuracy (the user, of the NURBS head: "üçgen sayısı şuan önemli değil, ilk
  hedefimiz accuracy"); then the build's map in the editor; then the node that makes the game's mesh; the
  reckoner last.

Proposed with the design on 2026-12-11, following from the above; the user's to change:

- **D9 A paid node is never bought again by a rebuild** (from modelling-pipeline.md D6). A node whose
  method costs money (Tripo, Meshy, a drawing) runs only with the spend flag, on the user's word, its cost
  said first. What it bought is kept as a file; a rebuild reads the file.
- **D10 A method is an interpreter the machine names.** `modelling.json` may name each method's program
  (`"interpreters"`), else an environment variable, else the usual place, as `"blender"` is found today
  (`project.py`). No path of this machine is written into the engine.
- **D11 Every run is headless.** The chain never needs a Blender with a window. Sculpt Mode's brush
  strokes need one, so a base made by strokes is a kept file (D2); what the trials found to work better
  than strokes (points set straight by a field, a remesh, a shrinkwrap) runs headless.
- **D12 A node shaped to the base is handed the base and its own place.** The mouth's tube follows the
  ball. Its script is given the base's model and the `at` and `turn` the recipe writes for it, so the place
  is written once, in the recipe, and a part moved there is shaped again to where it now stands.

Taken with the user on 2026-12-11, after M2, when the user turned the plan (the message is D13's):

- **D13 The build is a free graph of in-out nodes** (the user: "şuanda ürün çıkarmaya çalışmayalım. yeni
  yapı kurulunca, farklı modeller için, farklı bölgeleri için, farklı çözümler gerekecek. O yüzden
  öncelikler, in-out node'lar olarak çalışan, bir node türünü birden çok şekilde kullanabileceğimiz,
  birçok node ile serbest şekilde istediğimiz pipeline'ı kurabileceğimiz bir yapı kuralım. Sonrasında bu
  modeli orda bir pipeline oluşturarak test ederiz."). A node has a type, inputs and outputs; an output
  goes to any input of its kind, of any number of nodes. There is no one base and no fixed order of
  operations: which mesh is cut, which cuts and which only guides is said by the wires. This replaces
  the recipe's shape of M1 and M2 (a base first, then parts each with one operation), whose booleans,
  edges, lay, placing and fit become node types. D1 holds for where it lives; D2, D3, D5, D7 and D9 to
  D11 hold as they are; D12's "handed the base and its place" is two wires.
- **D14 It is the build's inside, and the measure is a node too** (the user: "Build'in içi + ölçüm node'u
  (Önerilen)", over every step of an object becoming a node and over a graph of geometry alone). The
  object's steps and their gates stay. Inside the build the measure can be asked of any mesh, so a region
  or a half-made model is told in millimetres and two ways of making it are laid side by side. D5 stands:
  what passes the object is still the measure step, of the whole.
- **D15 Built in files, shown in the editor** (the user: "Dosya + editörde salt görüntü", over files
  alone with the editor later, and over building it in the editor now). The graph is `recipe.json`, written
  by Claude and by hand. The editor's Modelling map draws it under the build step, boxes and wires, each
  node's type and state, read only. Editing it in the editor is not planned yet. This puts a read-only
  map before D8's "then the map" and leaves D8's order otherwise.
- **D16 What a node type is** (the user chose "Aynı tür, farklı yer ve ayar", "Pipeline'ın kendisi bir
  node" and "Projenin kendi türleri"; not "Bir türün birden çok yöntemi"). A type is used as often as
  wanted in one graph, with other wires and other settings, and what its mesh is for (a base, a tool, a
  guide) is the wire's to say. A graph that proved itself is a type of its own, a group, used as one node
  in other models and regions. A project adds its own types beside the engine's. A type does not hide
  several methods behind one name: a part made parametrically and one made in Blender are two types.
- **D17 The structure first, the product after** (D13's first sentence). The head's recipe is not landed
  in Sands, no mouth is chosen and no game mesh made until the graph stands and the head is built in it
  as its test. M3 (the method knowledge and the gate), M5 and M6 wait behind G1 to G3. The questions left
  open after M2 (which mouth, the dense head's budget, landing in Sands) are set aside with it.

Proposed with the graph on 2026-12-11, following from D13 to D17; the user's to change:

- **D18 A setting is an input.** A type declares its inputs: meshes and solids, and values (a number, a
  choice, a place, a line read from a file). An input is either wired from another node's output or
  written in the node; a value another node found (where a reference fits, what a measure read) is wired
  as a mesh is. So nothing a node finds is written back into the recipe by a tool: `fit` is a node whose
  output is a place.
- **D19 Blender's nodes are live in one file.** Every node whose type runs in Blender is built in one
  headless session as objects and modifiers that read each other, and that file is the `.blend` D2 names:
  open it, change a node's number, and what follows it changes. A node of another program (OpenCASCADE,
  numpy) is a process of its own, its outputs files.
- **D20 `recipe.json` format 2 takes format 1's place.** No object in any project has a format 1 recipe
  (the trials ran in scratch folders), so nothing reads the old shape on. A node's words (`feature`,
  `needs`, `why`) become its `note`, asked for again when M3 builds the gate.
- **D21 The graph is the step map's level below, opened by the build step.** (The G3 session proposed; the user
  confirmed all four, D21 to D24, on 2026-12-11: "Evet, kalsın".) An object with a recipe shows "graph" on its build node, and the
  node's click opens the graph in the step map's place (`layout.level` `graph`); an object without one
  keeps its build step's card. Escape shuts the node's card, then the graph; the heading's chip
  "the build step: <word>" goes back to the build step's card.
- **D22 No new command: `show_modelling_panel` takes the graph.** (As D21.) `graph`
  (true shows it, false shuts it), `graphCard` (a box's id, "" shuts the card), `group` with `groupOpen`
  (open or shut a group's box in place; no `groupOpen` toggles). Refused, with what it shows, for an object
  with no recipe, an unknown group or a node not drawn. `get_state`'s `editor.modelling.layout.graph`
  gives every box (id, type, kind, condition, word, rect, ports with where they stand), every wire (from,
  output, to, input, kind, setting), the model's box, the refusal, the open groups, the card, `shortened`
  and `overlaps`.
- **D23 The layout is reckoned from the wires each time, and nothing of it is kept.** (As D21.) A node's column is its longest path from a node that reads nothing, pulled right to just
  before its first reader; four barycenter sweeps order each column; columns are centred on the tallest.
  The boxes are as large as lets every column stand side by side and whole (scale 0.8 to 1.25), and below
  0.8 the width still fits and the map scrolls up and down (until D31: the whole map fits, on a grid, the
  boxes of one width). A box shows its wire-kind inputs always and a
  setting's port only when it is wired; a wire is drawn in its kind's colour (mesh, solid, image, values,
  place) and dashed into a setting. `recipe.json` holds no positions.
- **D24 A group opens in place.** (As D21.) Its inner nodes (`<group>/<inner>`) take its
  box's place among the columns, wired as `recipe --json`'s plain wires say, each marked by a bar down its
  left edge; no frame is drawn round them (a frame across columns would stand over other nodes). The
  heading gets "shut <group>"; a group inside a group opens whole, as plain nodes.
- **D25 The head's pipeline starts from the NURBS head, its face by nodes.** (The user, 2026-12-12, of
  three bases put to them: "NURBS kafa, yüz node'larla".) The base is Sands' NURBS trial up to its ears, the
  method that held the outlines best; the eyes, the lids, the face's relief and the mouth each come from
  nodes after it. The sculpt made by hand stays in the graph unwired, to measure and to look at beside it.
- **D26 More than one way to the same feature stays in the graph, side by side.** (The user, 2026-12-12,
  of the mouth: "İkisi de dursun".) Each way is a chain of its own with a measure on it; `model` names
  the one the build writes, and which it is is decided on the pictures once the other regions are in.
- **D27 The head's recipe lives on the engine's side while the pipeline is tried.** (The user, 2026-12-12:
  "Motor tarafında deneme".) A scratch project in the engine's workspace, Sands read and never written;
  carrying the recipe and its types into Sands is a step of its own, asked for when the pipeline holds.
- **D28 A node shows what it makes, in its box.** (The user, 2026-12-12, watching the graph in the editor:
  "Node'larda o anki görsel gösterebildiklerimizde görsel gösterelim".) A node whose output is a mesh shows
  a small picture of it, one whose output is an image shows the image; a place, values or a solid alone
  shows none. The picture is the tools' (a file beside the node's output, made as the node is), so the
  editor only draws it and stays read only (D21); a picture is never a reason to build a node again.
- **D29 The graph is zoomed and moved.** (The user, 2026-12-12: "şimdi, harita'ya zoom in-out yapabilelim".)
  The size that fits the map stays where a graph starts (zoom 1); from there the wheel zooms about the
  pointer, the heading has a step out, the percent and a step in, and a drag begun outside the boxes moves
  a graph larger than its map. Each is `show_modelling_panel`'s (`graphZoom`, `graphAt`), so an agent
  reaches it without a hand. How the wheel and the drag are shared out is this session's choice, as node
  maps usually have it; the wheel no longer scrolls a tall graph, the drag does.
- **D30 A node stands where the user puts it.** (The user, 2026-12-12: "node'ları da istediğimiz gibi
  taşıyabilelim".) A box dragged stays where it is let go; the others stay where the layout puts them.
  Where the places are kept is this session's choice: beside the recipe, in the object's own
  `recipe-map.json`, written by the tools (`recipe <name> move`) and told with the graph, so the recipe
  itself is still never written by the editor (D21), the map is the same in every window and for whoever
  opens the project next, and no node's print reads it. The editor's part is a command, `move_graph_node`.
- **D31 The whole map is seen, its boxes on a grid and of one width.** (The user, 2026-12-12: "map, altta ve
  üstte kesiliyor, kesilmesin. ayrıca, node'lar grid based pozisyonlansın, ve tüm node'lar aynı genişlikte
  olsun".) At zoom 1 the boxes are as large as lets the whole map stand in its area, down as well as
  across, with no least size (D23's 0.8 is gone): a large graph is small at 1 and the zoom brings it near.
  The cell, 16 units, the gaps (three cells between columns, half a cell at least between rows) and that
  the ground's dots are the grid's points are this session's choices.
- **D32 The grid is zoomed with the map, and the map is moved until it leaves.** (The user, 2026-12-12:
  "zoom grid ile beraber yapılmalı", and "haritayı kaydırırken çok erken cap'leniyor, ekrandan çıkana
  kadar kaydırabilelim".) The ground's dots keep to the grid at every size, with no jump in how far apart
  they stand; the map is moved at any size, whether it fits or not, and D29's "along a way they fit in
  they stay centred" is gone. That a strip of 48 points is kept in the map, so the graph cannot be lost,
  and that the percent's press brings the whole graph back to the middle are this session's choices.
- **D33 The map is the whole card.** (The user, 2026-12-12, with a screenshot of a map zoomed to 131% and
  moved down, its boxes ending at a line above the legend: "hariata hala alt kısımda kesiliyor".) The
  boxes were cut to the band between the heading and the legend, so a map moved or zoomed ended at a
  line inside the card, top and bottom. They are cut by the card alone now, and the heading and the
  legend are drawn over them. D31's fit is kept as it was: at zoom 1, unmoved, the whole graph stands
  in the band between the two. That each has the card's colour behind it, and that a box under one takes
  no press, are this session's choices.
- **D34 The zoom at the bottom right, the parent in the path bar.** (The user, 2026-12-12, with a
  screenshot: "zoom button'larını sağ alta alalım. parent buton'unu path bar'ına ekleyelim".) The heading's
  `-`, percent and `+` stand at the card's bottom right, and its "the build step: ... Esc" chip is gone:
  the top bar's path goes on past the object with the build step and the graph. That the object there is
  a button too (back to its steps' map) and that the step is said with its state's word are this
  session's choices. `tidy` was left in the heading at first; the user, the same day: "tidy butonunu da sağ
  alta taşı". It stands left of the zoom's three, while a node is placed. Then, with a picture of the
  legend: "bunları da sağ alta taşı". The legend stands on the same row, left of the buttons. Then, with a picture of
  the heading's title and count: "bu kısımı kaldır". The graph has no title and no count: the path bar
  names the object. That an open group's `shut` and a refusal's words still stand at the card's top left,
  only while there is one, is this session's choice.

- **D35 Nodes chosen by a rectangle, and moved together.** (The user, 2026-12-12: "mouse ile rectangle
  çizerek birkaç node birden seçebilmeli ve istersem onları taşıyabilmeliyim".) A drag of the left button
  begun on the map outside the boxes draws a rectangle, and the boxes it touches are chosen; a chosen
  box's drag moves every chosen one as far. This session's choices, said to the user: the map is moved by
  the right or the middle button from now on, since the left button's drag on the map is the rectangle's
  (as in Blender's and Unreal's node editors); Shift adds to the chosen, a Shift click puts a box in or
  out, a click on the map or Escape chooses none; a box that is not chosen is dragged alone, the chosen
  left as they are; the move of several is one write, all of them or none.

- **D36 A box is a whole number of cells tall.** (The user, 2026-12-12: "node'ların yüksekliği, birim
  cellGrid'in katları olabilir sadece".) A box is as tall as the grid's cells that hold what it shows;
  what is over is left under its ports. The number is reckoned at the boxes' own size, so it is the same
  at every zoom.
- **D37 A set's build is a graph, and its parts are nodes of it.** (The user, 2026-12-12, looking at the
  set `sand_officer`, whose four parts stood as lanes between the step map's two rows: "burda alt modelleri
  builds node'unun içine alsak nasıl olur?"; passed on with "Evet, ilet"; then chose "Gerçek recipe" over a
  graph only drawn from today's files.) A set has a recipe as one model has: a node for each part, wired
  into a node that puts them together, and whatever else is wired between. The set's build and bake are
  that graph run, and `assemble.py` becomes a node type's script. `recipe.Read` no longer refuses a set.
- **D38 A part's node opens in place into the part's own recipe, and carries the part's other steps as
  dots.** (The user, 2026-12-12: "Kutuda nokta, kartta bağlantı (Önerilen)", over the part's every step a
  node of the graph too.) Opened, the box shows the part's build graph alone (the head's 29 nodes). The
  part's whole work (its sheet, close-ups, measure, bake, review, place) is a row of dots on its box, one a
  step, and its card leads to the part's own step map in one click. With the lanes gone from the set's
  step map, its build step's node says how many parts are ready and its card lists each part's dots (the
  user, 2026-12-12: "Sayı kutuda, noktalar kartta (Önerilen)", over the dots on the node itself, and none).
- **D39 What follows from D37.** (Proposed by this session; (c) the user's, 2026-12-12: "Grafikte ayrı node
  (Önerilen)", over a graph of the build alone with the bake run outside it; the rest held until the user
  says otherwise.)
  (a) A set with no `recipe.json` has the plain graph, reckoned and not written: a `part` for each part,
  `assembly.json` as a `file`, an `assemble`, the sheet and a `measure`, and an `assemble` of the baked
  models. So every set there is builds as it did, and a recipe is written only to change the graph
  (`pipeline.py recipe <set> write`). (b) Where a part sits stays in `assembly.json`, wired in as values:
  the place step, `place_model`, `view_model` and the panel read that file, and a node that finds a place
  may be wired in its stead. (c) The bake is a node of the graph: a `part` has two outputs, its checked
  model and its baked one, and the recipe's `"game"` names the mesh that is the bake's, as `"model"` names
  the build's. (d) The set's build runs no part's build: a part is made and passed by its own steps, and a
  part whose step has not passed holds the set's back with a sentence, as today.
- **D40 The parts step is named `breakdown`.** (The user, 2026-12-12, asking of the Sand Officer's step
  map whether the parts node should go inside the build's too: "parts node'unu da build node'unun içine mi
  alsak"; told it is the parts breakdown, a text the user passes before any geometry, not the set's parts
  D37 put in the graph, and that D1 and D14 keep the steps and their gates outside the build, they chose
  to rename it: "Evet, adlandır".) The step stays where it is and does what it did; only its name and its
  file's key change, from `parts` to `breakdown`, so "parts" on the step map means the set's parts alone.
  The file keeps its path (`{concepts}/<slug>-parts.md`). An object.json written before is read under the
  new name (`core.Renamed`: its step, its files, its fingerprints, its log), so nothing passed turns
  stale, and `pipeline.py` takes `parts` for it still (`core.StepName`).
- **D41 The breakdown is drawn inside the build.** (The user, 2026-12-12: "breakdown'ı build node'unun içine
  yedirsek"; offered it as a change of the drawing alone, the step and its gate kept, they said "Evet, al".)
  `core.STEPS` keeps `breakdown` where it is, with its gate, its file and its fingerprints, and the build
  waits on it as before; only the editor draws it otherwise. The step map has no node of its own for it
  (eleven, the first row ending at the close-ups): the build's node says its state in its words and ring
  while it waits, fails or is stale, and its card opens beside the build's node, which `holds` it. In the
  build's graph it is a box over the first column, a cell above its first box and in no column, so a map
  laid by hand keeps its places. It is `recipe --json`'s last row (`combine.BreakdownTold`: type, `runs` and
  `of` `step`, the step's condition, whether it is the object's turn and whether its file is written),
  unwired and on the map as a node is; its click opens the step's own card, with Approve and Fix, over the
  graph, and `graphCard` refuses it. A part's graph inside its set's has none. A build's card on the step
  map lays the breakdown out too, at its top while it waits and under the build's own once passed. No node
  of a recipe may be named `breakdown` (`recipe.BREAKDOWN`). The `recipe` step of M3 is left for later.
- **D42 A set's part is entered from the set's graph.** (The user, 2026-12-13: "burdaki model node'larının
  içine de girebilmeliyiz"; asked whether entering opens it in place or goes to the part, they chose the
  part itself.) Every part's box has `enter` at the right of its first line, and its double click (two
  presses within 400 ms; the first opens its card, as any box's) does the same: the part is chosen, its
  graph shown when its build is a recipe and its step map when it is a build script alone
  (`show_modelling_panel {"enter": "<part's node>"}`; `layout.graph`'s part box gives `enter`, the
  chip's rectangle). The bar's path is the part's, under its set. Escape at the part's top level (no
  card, picture or choice open) comes back to the set's graph as it was zoomed and moved (`{"leave":
  true}`); choosing anything else forgets the way back, and Escape climbs as before. `open` stays: it
  shows a recipe's nodes in place, beside the part's box.
- **D43 The step map is drawn as the build's graph is.** (The user, 2026-12-13: "burdaki node sistemi de
  build'in içindeki node sistemi gibi olsun, görünümü de"; asked, they chose all of the graph's ways, the
  wires by what each step makes, and the graph's small pictures.) An object's eleven steps are boxes of
  the graph, laid in columns by what they read: each step's inputs at its left and what it makes at its
  right, the files of `STEPS` (brief → `brief`, sheet → `sheet_full` and `sheet`, build →
  `check_model` and `check_stats`), wired from the step that makes a file to every step that reads it,
  in the kind's colour (values, image, mesh: `combine.STEP_FILE_KINDS`). The breakdown has no box: the
  build's box reads what both read and says the breakdown's state while it waits, fails or is stale,
  as its card does (D41). A box shows its step's picture, small, under its head; its line of text is
  the card's. The graph's ways are all the step map's: the wheel and the zoom's buttons, the right or
  middle drag, a box dragged onto the grid (`move_graph_node` with `steps`, kept in the object's
  `steps-map.json`, its `recipe-map.json` left alone), the band and Shift choice, `tidy`. A box's click
  opens the step's card beside it as before (`{"step"}`), the build's holding the breakdown's; the
  build's box has `graph` when its build is a recipe, opening the recipe's graph, and Escape comes back
  (D57: no chip since, its double click).
  The tools tell the map as `detail`'s `steps_graph` (`combine.StepsGraph`), and the two-row map
  (`DrawModellingStepMap`) is gone.
- **D44 A graph's card has no buttons.** (The user, 2026-12-13: "esc ve its steps tuşlarını kaldıralım",
  of a part's card in the set's graph.) A box's card on the graph is its dot, its id and its lines:
  Esc is gone from its head, and a part's "its steps" and "its graph" with it, since `enter` (D42)
  leads to the part and the bar's path back to its steps. Escape, a click on the box again or on the
  bare map shut it (`layout.graph` keeps `card` and `cardRect`, and no `cardEscape` or `cardButtons`).
- **D45 The objects' map is drawn as the build's graph is.** (The user, 2026-12-13: "burdaki node sistemi de
  build'in içindeki node sistemi gibi olsun, görünümü de", of a Modelling node's map of its objects, after D43;
  D43's answers, all of the graph's ways and its small pictures, taken for it too.) Each object that is no
  listed set's part is a box: its title, "object" or "set of N parts" and its word in its state's colour,
  its steps as dots, its model drawn (its look until it has one) and a `model` output. Assets is a box
  with `placed` and `on your yes` inputs: a placed object's model is wired into the first, one under way
  into the second, dashed (the legend's "on your yes"). + New object is a box whose click opens the new
  object's form beside it. An object's click opens its own map, Assets' its node on the project's map. The
  graph's ways are all the map's: zoom, pan, a box dragged (`move_graph_node` with `objects`, kept in
  `objects-map.json` in the node's objects folder, `pipeline.py objects-map`, and told by `list --json`'s
  `map`), the band and Shift choice (Escape lets go of it), `tidy`. The heading and its counts and the two
  groups' labels are gone, as the graph has none; the old map (`DrawModellingObjectsMap`) is removed.
- **D46 The objects' map stands on the project map's ground.** (The user, 2026-12-13: "bu sayfanın grid
  görünümü de ana sayfadaki grid görünümü gibi olsun", of the objects' map beside the project's map.) No
  card around it: the viewport's colour from edge to edge under the bar, and the project map's dots, 22
  points apart at 100 % and in its colour (the viewport's mixed 13 % towards the text's), zoomed and
  moved with the boxes. The step map and the recipe's graph keep their card and their grid's dots.
- **D47 The objects' map's ground goes on under the top bar.** (The user, 2026-12-13: "topBand'in arkasında
  grid gözükmüyor", of the objects' map after D46.) Its ground and dots reach the tab's top in the same
  rows, the bar draws no band of its own there, and its card and its crumb's buttons have no fill at rest
  (`BarFill`), only the card's border, so the dots show through them as on the project's map, which has
  no bar. Every other screen keeps the bar as it was.
- **D48 The objects' map's boxes are whole cells of its dots, and only a placed model is wired.** (The
  user, 2026-12-13: "bir node'un genişliği ve yüksekliği, sadece birim cell'in katları olabilmeli" and
  "burda onYourEyes diye bir input alanına gerek yok, placed olmayanların bağlantısı gözükmesin", of the
  objects' map at 244 %.) The objects' map's cell is its dots' spacing, 22 points (`ObjectsGrid`; the
  build's and step map's stay 16, `GraphGrid`, whose dots they already are): every box is as wide and
  as tall as whole cells and its corner stands on a dot, laid out, dragged or moved by
  `move_graph_node`. Assets has one input, `placed`; a model under way has no wire, and Assets keeps a
  column of its own right of the objects even when nothing is wired into it. The legend's "on your
  yes" went with it. This takes back D45's `on your yes` input and its dashed wires.
- **D49 The top bar floats over the objects' map as a solid card.** (The user, 2026-12-13: "topBand'in
  yüzeyi normal eskisi gibi tek renk olsun. yüzen bir container olsun dışında grid gözüksün", after
  D47.) The card and its crumb's buttons have their fill again, as on every other screen; the ground
  and dots still go on under the bar with no band, so they show around the card. This takes back
  D47's unfilled card (`BarFill` is gone).
- **D50 No Esc on a step's card or the new object's form.** (The user, 2026-12-13: "burdaki esc
  tuşlarını kaldıralım", of a step's card on the step map, as D44 took it off the graph's card.) The
  card the two share (`DrawModellingCard`) has no Esc button, and `layout.cardEscape` is gone: Escape,
  a click on its node again or on the map outside it shut a step's card, and Escape or the form's
  Cancel the form.
- **D51 Never the game's world in Modelling.** (The user, 2026-12-13: "burda neden oyun dünyası
  yükleniyor. modeling kısmında asla yüklenmesin", of place's card showing the game's ground.) The
  model stage card drew the Scene view whatever it held, so until the stage was up (its scene and
  models still being read, or a view refused) it showed the game's world. It draws only while
  `GameHost::IsModelStageDrawn` (now public): until then the card is empty, with its chip saying
  what it shows or why not, and the whole window keeps the pointer from the Scene camera.
- **D52 The objects' map's boxes and wires under the top bar too.** (The user, 2026-12-13:
  "topBand'in arkasında grid ve kartlar gözükmüyor", of the objects' map scrolled up.) D47 carried
  only the dots under the bar: the boxes and wires were still cut at the bar's bottom. They are cut
  at the window's top now, so they go on under the bar and show around its card, as the dots do; the
  card (D49) stays solid over them.
- **D53 An object's step map stands on the objects' map's ground.** (The user, 2026-12-13: "model'in
  içine girdiğimizdeki sayfanın yapısı ve görünümü de modeling sayfasındaki ile aynı olsun", of the
  Sand Officer's step map beside the objects' map.) The step map is drawn as the objects' map is: no
  card around it, the viewport's colour edge to edge, the project map's dots and its cell, 22 points
  (`ObjectsGrid`, `move_graph_node` with `steps` snapping to it), every box whole cells of them, and
  its ground, boxes and wires going on under the top bar, whose card floats on them (D46 to D49, D52).
  A step placed by hand before this keeps where it was put until it is moved again. The recipe's graph
  keeps its card and its 16-point grid. This takes back D46's "the step map keeps its card".
- **D54 The project's map has the top bar too.** (The user, 2026-12-13: "bu sayfada da diğerlerindeki
  gibi topBand olsun", of the project's map in a tab, which had no bar since 2026-12-09.) Its card
  floats on the map's dots as on the objects' and step maps (D49), with no band: the dots go on
  under it in the same rows. It holds the map's glyph and the project's title (`DrawMapBarCrumb`,
  `flow.bar.name`), where the path starts, and the code's question; no right end. The map's heading
  stays under it, where the title is renamed. `IsBarDropped` is gone, and `BarBottom` is the card's
  bottom everywhere. This takes back project-flow.md's "over the map a tab has no bar at all".
- **D55 The build graph's path ends in the node's name.** (The user, 2026-12-13: "direkt … / the Sand
  Officer / Build olsun. içine girdiğimiz node'un adı", asking why the graph chip seemed to open two
  steps at once.) G10's path, `<object> / build: <state> / graph`, read as two levels, since D43 opens
  the graph from the step map's build box with no card between. It ends `<object> / build` now, the
  node entered by its name as its box says it; the object is still the way back to the step map, and
  `flow.bar.buttons.step` is gone. The build's state is on its box and the breakdown's in the graph.
- **D56 The top bar has no band on any screen.** (The user, 2026-12-13: "modelling sayfasından, bir
  node'un içine girdiğimizde, topBand'de flick oluyor, arkasında, gri bir alan beliriyor. neden?
  topBand daha yapısal, genel bir band olmalı".) The bar drew a band of the panels' grey around its
  card unless the screen under it had said, that frame, that its ground went on under the bar
  (`isGroundUnderBar`, D47); a step map still being read said nothing, so entering an object showed
  the grey band for its first frames. The bar is now its card alone everywhere (`DrawTopToolbar`
  takes only the window's width): the frame draws the window's own ground first, the panels' grey,
  and every screen draws over it what stands under the bar, a viewport that fills its column, the
  maps' ground and dots from the window's top, the frames before a map is read included. The flag is
  gone, and no screen's look under the bar depends on the frame.
- **D57 The build's box opens its graph by a double click.** (The user, 2026-12-13: "build node'undan
  graph butonunu kaldır, çift tıklayınca içine girelim".) The `graph` chip on the step map's build
  box is gone; the box pressed twice within 400 ms opens the recipe's graph, as a set's part is
  entered (D42), the first press opening and the second shutting its card as a click does. Its box
  tells `opensGraph` in `layout.graph.boxes` (the map's `cards` too) in place of the chip's rect.
- **D58 The build's graph stands on the maps' ground.** (The user, 2026-12-13: "build node'unun grid
  görünümü, yapısı ve topBand görünüm ve yapısı, diğerleri ile aynı olsun".) The recipe's graph was
  the last map in a card, inset under the bar, on a 16-point grid. It is drawn as the step map is
  (D53): across the window from its top, no card, the project map's ground and dots under the bar
  too, its cell theirs, 22 points. `GraphGrid` and `ObjectsGrid` are one, `ModellingPanel::MapGrid`,
  and `move_graph_node` snaps every map to it. A node's card and the breakdown's stay where they
  were. Boxes placed by hand on the old grid snap to the new one and may touch; `tidy` lays them out
  again.
- **D59 A set's part's path goes through its set's build.** (The user, 2026-12-13: "burdaki path'te
  neden build node'u gözükmüyor?", of a part's step map entered from its set's graph, then "Evet,
  düzelt".) A part is one box of its set's build graph (D42), but the path read `<set> / <part>`,
  as if the part stood beside the set's steps. It reads `<set> / build / <part>` now, and
  `… / <part> / build` with the part's own graph shown; the set's build is a button
  (`flow.bar.buttons.setBuild`) back to the set's graph, as Escape is (`leave`) for a part entered
  from it, the set's graph opened anew otherwise.
- **D60 A set's part is entered, never opened in its set's graph.** (The user, 2026-12-13: "bu
  sayfada open tuşunu kaldıralım, ve graph'ı gösterme özelliğini kaldıralım", of the Sand Officer's
  build graph with the head opened beside its box.) D38's `open` on a part whose build is a recipe
  of its own, and what it showed (that recipe's nodes left of the box on a ground named for the
  part, moved on the part's own map, read with `--inside`), are gone: the part's box has only
  `enter` (D42), which shows that recipe as the part's own graph. `show_modelling_panel`'s `group`
  takes only a group now and says to enter a part; `layout.graph` has no `openParts` or `grounds`,
  a part's box no `open` or `isOpen` (its `recipe` stays), and `move_graph_node` no
  `<part's node>/<its node>`.
- **D61 Entering a part keeps the bar still.** (The user, 2026-12-13: "bu sayfadan enter'a basıp
  bir node'un içine girdiğimizde tobBand flick'liyor", of a set's build graph.) The bar's path was
  built from the part's detail, which is read on a thread: for its first frames it read `<node> /
  <part's id>`, with no set and no `build`, then the whole path, and the map showed the part's steps
  being read and then its recipe. The path takes the part's title and set from its row in the
  objects' list until its detail is read, and a graph asked for is drawn as the graph, read as it
  is; so the path is whole and the map in one waiting state from the frame the part is entered on.
- **D62 A set's part is entered by a double click, into its steps.** (The user, 2026-12-13: "burda
  enter tuşunu kaldır, çift tıklayınca girelim. ve girdiğimiz yer bu node'un içi olsun, içindeki
  build node'u değil", of a set's build graph.) A part's box has no `enter` chip (D42's): its double
  click enters it (`layout.graph`'s part box says `entersByDoubleClick`). Entering shows the part's
  step map, its inside, whether its build is a recipe or not; its build's graph is one double click
  on its build box further in (D57), as any object's. Escape on the part's step map, nothing open,
  goes back to the set's graph (`leave`); from the part's build graph it goes to the part's steps
  first.
- **D63 A port sits half a cell between the grid's rows.** (The user, 2026-12-13: "bir node'un
  input/output noktalarının pozisyonları unitCell'in katları - 0.5 unitCell olabilmeli sadece", of the
  step map.) A box's corners were on the grid's points (D48) but its ports were 15 points apart under a
  head of its own height, so they fell anywhere between the rows. On every map of the grid (the objects',
  the steps', a build's graph) a box's head is now whole cells and each port a cell of its own, so every
  port's dot is at (n + 0.5) cells from the box's top: a box is its head's cells and one a port, and one
  with no port as tall as its head and its padding need.
- **D64 Modelling finishes the model; the AI puts it in the scene.** (The user, 2026-12-13: "bu
  adımdaki oyuna yerleştirme görevini kaldırsak? onu biz kendimiz, ai oturumunda yapsak. modelling'in
  işi modeli tamamlaması olsa", of the place step's card.) The place step still copies the finished
  model into the project's models (a set: lists its parts' models and places), and passes on the
  user's word; its card's "Place it in the scene", which took the stage away and ran `place_model`
  where the Scene camera looked, is gone, and so is the framing of the camera on what it placed.
  `place_model` stays a command, for the AI in the chat (an agent's, or the Architect's when it has
  one).
- **D65 No Assets on the objects' map.** (The user, 2026-12-14: "o node'u kaldıralım, zaten
  session'da ai ile birlikte biz kendimiz yerleştiriyoruz. modelling sadece model üreten bir bölüm",
  of the Assets box D45 and D48 put at the objects' map's right.) Following D64, the objects' map has
  no Assets box, no column for it and no wires, and an object's box no `model` output: its boxes are the objects and + New. The Game's map
  keeps its Assets node; `objects-map --id assets` and `layout.objectsMap.assets` are gone.
- **D66 The stage laid over the map has no card beside it.** (The user, 2026-12-14: "bu sayfada,
  sağdaki panel'i kaldıralım", of a part's review laid over the map, the step's card at the right.)
  Laid over the map (its "Over the map" button, `show_modelling_panel {"stage": "map"}`), the model
  stage is the whole page under the bar, with its file and its "Back  Esc" at its top, and the step's
  card is not drawn; Back, Escape or `{"stage": "card"}` gives the card back with the stage at its top
  (project-flow.md M6 c's layout, its card at the window's right, is gone).
- **D67 The stage laid over the map has no Back.** (The user, 2026-12-14: "sağ üstteki back tuşunu da
  kaldıralım", of the stage laid over by D66.) Laid over, the stage shows only its file at its top
  left; Escape or `show_modelling_panel {"stage": "card"}` gives the card back, and `layout`'s
  `stageButton` is none. In the card the stage keeps its "Over the map".
- **D68 An objects' map's boxes are of one width in every map.** (The user, 2026-12-14: "neden bu iki
  yerde node genişlikleri farklı?", of two Modelling nodes' maps, then "evet, sabitle".) They were as
  wide as the map's widest (G7), so a long title in one widened all of its boxes: 8 cells beside
  another map's 7. A box is 8 cells (176 units) now, which holds every title there is, and a longer
  title or word is cut with an ellipsis. The step maps (D69) and the
  build's graphs (D70) followed.
- **D69 A step map's boxes are of one width in every object.** (The user, 2026-12-14: "adım
  haritasındaki kutuları da sabitle".) 10 cells (220 units), what all of Sands' 24 objects' step maps
  came to by G7, so nothing looks different today; a longer word no longer widens an object's map, and
  is cut with an ellipsis.
- **D70 A build's graph's boxes are of one width in every graph.** (The user, 2026-12-14: "yapım
  grafiğindeki kutuları da sabitle".) 7 cells (154 units), what every graph there is came to by G7; a
  longer name is cut with an ellipsis, its whole on its card. No map reckons its widest box any more.

## The design

### The graph

`recipe.json` in the object's folder, beside `build.py`: the object's build as a graph. The head's mouth,
both ways M2 made it, as one graph might write them (file names and numbers for show):

```json
{
 "format": 2,
 "nodes": [
  {"id": "ball", "type": "file", "set": {"file": "{drafts}/kept/head-sculpt-21.glb", "made": "the live sculpt"}},
  {"id": "smile", "type": "file", "set": {"file": "{object}/smile.json"}},
  {"id": "mouth_at", "type": "where", "set": {"at": [0.0, 0.166, 0.0735]}},
  {"id": "tube", "type": "smile_tube", "in": {"base": "ball", "line": "smile", "where": "mouth_at"}},
  {"id": "tube_stood", "type": "place", "in": {"mesh": "tube", "where": "mouth_at"}},
  {"id": "zone_line", "type": "file", "set": {"file": "{object}/zone.json"}},
  {"id": "zone_tube", "type": "smile_tube", "in": {"base": "ball", "line": "zone_line", "where": "mouth_at"}},
  {"id": "zone", "type": "place", "in": {"mesh": "zone_tube", "where": "mouth_at"}},
  {"id": "meshy", "type": "file", "set": {"file": "{drafts}/kept/meshy-head.glb", "made": "Meshy"}},
  {"id": "meshy_at", "type": "fit", "in": {"reference": "meshy", "onto": "ball"}},
  {"id": "meshy_stood", "type": "place", "in": {"mesh": "meshy", "where": "meshy_at"}},
  {"id": "laid", "type": "lay", "in": {"skin": "ball", "onto": "meshy_stood", "within": "zone"},
   "set": {"reach_mm": 30.0, "fade_mm": 8.0, "passes": 3, "voxel_mm": 1.3}},
  {"id": "cut", "type": "boolean", "in": {"a": "ball", "b": "tube_stood"},
   "set": {"operation": "difference", "edge": "tool"}},
  {"id": "sheet", "type": "file", "set": {"file": "{drafts}/turn.jpg"}},
  {"id": "laid_bands", "type": "measure", "in": {"mesh": "laid", "sheet": "sheet"}},
  {"id": "cut_bands", "type": "measure", "in": {"mesh": "cut", "sheet": "sheet"}}
 ],
 "model": "laid"
}
```

- A node is `id`, `type`, `in` (an input's name to the output it is wired from: `"node"` for that node's
  first output, `"node.output"` for another; a list where the input takes several), `set` (an input's name
  to the value written for it) and, if wanted, `note` (words: `feature`, `needs`, `why`; they change
  nothing that is made). An input is wired or set, never both; one neither wired nor set takes its type's
  default, and is refused when it has none.
- A node reads only nodes written before it, so the file reads from top to bottom and cannot loop. Beyond
  that the order means nothing: a node runs when something asks for an output of it.
- `"model"` names the mesh that is the object's build: the check model the measure, the bake and the review
  read. A recipe may hold nodes that do not lead to it (another way of making a region, a measure): they
  are made when asked for by name, and by `combine` with no name, which makes everything; the build step
  makes only what leads to the model.
- The same type twice is two nodes: `tube` and `zone_tube` above are one type handed other lines, one wired
  to cut, the other to keep a lay within. Nothing in a type says what its mesh is for.
- Paths, unknown keys and ids are held as format 1 held them: a path is the project's, a key the format
  does not know is refused with the node and the key named.
- `records.json` is kept as M1 made it, a row for each node made anew: the date, the node, its type, what
  was set and wired, its note, the whole's measure before and after (D5) and the user's word at review.

### Kinds

What flows along a wire has a kind, and an input takes only its own:

| Kind | Is | Kept as |
|---|---|---|
| `mesh` | triangles, in metres, in the frame its node says | a `.glb`, or an object in the session (D19) |
| `solid` | an exact solid | a `.step` |
| `image` | a picture: a sheet, a view | a `.png` or `.jpg` |
| `values` | anything JSON holds: a line read off a sheet, a measure's table | a `.json` |
| `number`, `whole`, `text`, `choice`, `flag`, `vector` | one value | written in the recipe, or one key of a `values` |
| `place` | where a mesh stands: `at`, `turn`, `scale`, `mirror`; a list of them for several | the same |

A value's input may be wired from a `values` output, or from one key of it (`"node.output.key"`), and is
checked against what the type asks (a number over 0, a whole number from 1 to 8, one of its choices) when
it is written in the recipe, and when it arrives over a wire, since what a node will answer is not known
before it runs.

### Node types

A type is a definition and what runs it, two files side by side: `tools/modelling/node_types/<name>.json`
and its script in the engine, `<name>.json` in the folder `types` beside a project's objects' folder
(`{types}`, D16). A project's type of an engine's name is refused: a name means one thing. An input may
also say `default`, `many` (several wires), `choices`, `with` (given only together with another) and
`when` (asked for only when a choice is one of these).

```json
{
 "format": 1,
 "does": "a skin set on another mesh's surface by rays along its own normals, fading at the edge of the reach",
 "runs": "blender",
 "script": "lay.py",
 "in": {
  "skin": {"kind": "mesh", "says": "the mesh that is moved"},
  "onto": {"kind": "mesh", "says": "the surface it is set on"},
  "within": {"kind": "mesh", "optional": true, "closed": true, "says": "a solid the laying is kept inside"},
  "reach_mm": {"kind": "number", "over": 0},
  "fade_mm": {"kind": "number", "over": 0},
  "passes": {"kind": "whole", "from": 1, "to": 8, "optional": true},
  "voxel_mm": {"kind": "number", "over": 0, "optional": true}
 },
 "out": {"out": {"kind": "mesh"}}
}
```

`runs` says where:

| `runs` | Is | Its script |
|---|---|---|
| `blender` | a node of the session (D19) | a module the session loads, with `Build(node, kit)`: given its inputs as the collections and values wired and set, it builds its Geometry Nodes tree on an object of its own and answers its outputs |
| `parametric`, `field`, `python` | a process in that method's interpreter (D10) | called `<interpreter> <script> -- --request <file>`: the request names each input (a file, or the value) and each output's file; `nodekit.py` reads it |
| `group` | a graph used as one node | none: the definition holds `nodes`, which read the group's own inputs as `in.<name>`, and says which inner output each of its outputs is |
| `builtin` | `file`, a file of the project's, kept or bought (D9), and `where`, a place | none, but the script that buys a file |

A group is laid open when the recipe is read: its nodes become nodes of the graph named
`<node>/<inner>`, so the run, the freshness and the `.blend` know only plain nodes, and the table and the
editor fold them back into one. A group may hold groups; one that holds itself is refused.

The engine's first types, which are M1's and M2's work taken apart:

| Type | In | Out | From |
|---|---|---|---|
| `file` | `file`, `made`; `script` and `cost` when bought | `out`: a mesh, solid, image or values, by the file's ending | `kept`, `reference` |
| `where` | `at`, `turn`, `scale`, `mirror`, or `places` | `out`: a place | the recipe's placing keys |
| `place` | `mesh`, `where` | `out`: the mesh standing there, once for each place | D7 |
| `fit` | `reference`, `onto` | `out`: the place (`at`, `turn`, `scale`) that makes the reference the object's height, over its middle, by the quarter turn nearest `onto`, wired into a `place`; it tells each quarter's distance | `recipe fit` |
| `boolean` | `a`, `b` (several), `operation`, `edge` and its numbers | `out` | difference, union, intersect; D3 |
| `lay` | `skin`, `onto`, `within`, `reach_mm`, `fade_mm`, `passes`, `voxel_mm` | `out` | `lay`, `guide` |
| `join` | `meshes` (several) | `out`: the pieces in one mesh, each still its own | `attach` |
| `remesh` | `mesh`, `voxel_mm` | `out`: the skin laid out anew | the lay's and the volume edge's laying out, by itself |
| `measure` | `mesh`, `sheet` (a `file` node's), `tolerance_mm`, `solid` (its `ground_mm` taken out on 2026-12-21, modelling-pipeline.md D14) | `out`: each view's mean and worst band in millimetres and the problems; `overlay`: the picture | the measure step's reckoning (D14), run as a process |

A project's type is how a part made for one model enters: Sands' `smile_tube` (`runs`: `parametric`; in
`base`, `line` (the smile's line and the slot's numbers, a values file) and `where`; out `out`, the tube
about its own origin, and `solid`, its STEP), stood by a `place` wired from the same `where`.
`base`, `guide` and `attach` are no longer things a node is: they are what a mesh is wired to.

### The booleans' edges and the lay

What M2 built and found holds for the `boolean` and `lay` types as it did for the operations.

A lay is a Geometry Nodes modifier: a ray from `reach_mm` outside each point back along its normal (evened
twice over its neighbours) for twice the reach, the point set where it meets `onto`. The move fades over
`fade_mm` from `onto`'s open rim, where it has one, and outside `within` (a distance grid, sampled where
the point stood). `passes` with `voxel_mm` lays it that many times and lays the whole skin out anew after
each (Mesh to SDF Grid and Grid to Mesh in a repeat zone): step 22's three layings. Where a lay happens is
so the graph's own to say, by a mesh wired for it (the smile's zone is the mouth's tube made wider), not a
weight written into a script.

The three edges of a boolean:

- `volume` (`radius_mm`, `voxel_mm`): Blender 5.3's Mesh to SDF Grid for `a` and for `b`, the rounded
  boolean reckoned between the two through Field to Grid, and Grid to Mesh, as a Geometry Nodes modifier.
  The whole skin is laid out again at `voxel_mm`, as the sculpt's voxel remesh does. SDF Grid Fillet was
  M2's first trial and is not used: it has no radius (a grid and a count of iterations) and rounds hollow
  edges only, where a cut's lip stands out. The rounding is hg_sdf's: with a and b the two distances and r
  the radius, union `max(r, min(a, b)) - length(max(r - a, 0), max(r - b, 0))`, intersect
  `min(-r, max(a, b)) + length(max(r + a, 0), max(r + b, 0))`, difference the intersect of a and -b; away
  from the seam it is a itself. Field to Grid answers a grid of plain numbers, so Grid to Mesh draws the
  skin facing inwards and a second skin where the numbers end inside the model: the second is taken out by
  where it lies, the first turned.
- `band` (`band_mm`, `passes`): the exact solver, then smoothing within `band_mm` of the seam, its share
  fading to nothing at the band's edge, each pass drawn in and pushed back out so the band does not sink.
  Outside the band `a` is point for point as it was. The trials' rule holds: never a hard cut in a weight,
  and evening only where the skin bends sharply.
- `tool`: the exact solver and nothing after. `b` brings its own rolled lip (it was handed `a`).

Found in M2 a: the exact solver cuts the head's 979 thousand triangles in about a second (the manifold
solver in half that, with the same result), so nothing faster is needed. A boolean's faces of more than
four sides are cut to triangles and its crisp edges shaded apart, or the cut is drawn with teeth. An
intersect takes one `b`, standing once. The exact solver, cutting a skin an earlier cut left slivers in,
may drop a triangle a fiftieth of a millimetre wide: holes of at most eight sides are filled when the
model is written and counted in the stats (`mended`). The seam's slivers defeat the `band` on a crisp cut:
evened, they hardly move, and welding them by distance opened the skin, so the band is honest only where
`b`'s own mesh is as fine as the skin (`nodekit.Refined`) and still leaves the cut ragged up close.

### One frame

The object's frame is its sheet's, as the measure and the sculpted head have it: metres, up +Z, the face
towards +Y, the lowest point under the middle on the origin. A mesh a node makes about an origin of its own
(D7: metres, up +Z, front +Y) is stood in the object's frame by a `place` node, from a `where`: `at`
(metres), `turn` (degrees about x, y and z; one number is about up), `mirror` (`"x"`: once more, mirrored
across the object's middle), or `places`, a list. No place scales a mesh but a reference's, whose `scale`
a `fit` finds. A type whose shape follows another mesh (D12) takes that mesh and the `where` as inputs and
answers its mesh about its own origin; a `place` wired from the same `where` stands it.

The session refuses with a sentence, the node and its input named: a file's mesh with no triangles, or one
twenty times the object's size or more (said to be millimetres past two hundred times) or under a tenth of
a millimetre; an open mesh at an input that asks for a closed one (a boolean's `b`, a lay's `within`, a
remesh's); a boolean whose `b` does not meet its `a`, with the millimetres between them; the model outside
the object's size by more than a twentieth of its largest side. A place fully written is checked when the
recipe is read.

### The run

`combine.py` reads the recipe, lays its groups open, and makes what is asked for: the model, or a node by
name with what it reads.

- **A node's print** is its type's definition and script, what is set in it, and the print of each output
  wired into it; a `file`'s is its file's SHA-1. A node is fresh while its print is the one it last ran
  with and what it wrote is still there. A change so reaches exactly the nodes downstream of it, and a
  node that reads none of it is not run again. A note changes no print.
- **A node of a process** runs alone and its outputs are files under `combine/<node>/`. A bought `file`
  runs only by name with the spend flag, its cost said first, and never by a build (D9).
- **The session** (D19): every stale node that runs in Blender, with every Blender node it reads, is built
  in one headless Blender, in the order written. A node's mesh output is a collection named for it,
  holding an object for each place it stands at; a node that reads it takes the collection, so the file is
  live from its first object to its model. An output a process reads, or one asked for by name, is written
  out as a file. The session ends by writing the model (holes mended, as M2), the stats, and the `.blend`.
  A session is so re-run whole when one of its nodes is stale. A graph where a process reads a Blender
  node's output and a Blender node reads that process is two sessions: the first builds what the process
  reads and writes it out, the second builds every Blender node again, live, with the process's answer.
  A value a session node answers is kept as a JSON file beside its logs, so a process may read it.
- `pipeline.py recipe <name> [--json]` prints the graph: each node, its type, what is wired and set, its
  state and why; `pipeline.py combine <name> [--node <id>] [--force] [--spend]` runs it outside the build
  step; `pipeline.py types [--json]` lists the types the project has, the engine's and its own, each with
  its inputs and outputs; `pipeline.py recipe <name> adopt [--dry-run]` reads each `place`'s objects back
  from the `.blend` after the user moved them there and rewrites the recipe where that place is written:
  set on the `place`, or on the `where` wired into it. A place a node found (a `fit`'s) or one inside a
  group is told and left: adopt is the one tool that writes the recipe, and it writes only what a person
  wrote there (D18). `recipe <name> fit` goes: the fit is a node.

### A set's build

D37 to D39. The Sand Officer's, as its reckoned recipe reads (and as `recipe sand_officer write` would write
it):

```json
{
 "format": 2,
 "nodes": [
  {"id": "body", "type": "part", "set": {"object": "sand_officer_body"}},
  {"id": "eyes", "type": "part", "set": {"object": "sand_officer_eyes"}},
  {"id": "head", "type": "part", "set": {"object": "sand_officer_head"}},
  {"id": "vest", "type": "part", "set": {"object": "sand_officer_vest"}},
  {"id": "places", "type": "file", "set": {"file": "{object}/assembly.json"}},
  {"id": "whole", "type": "assemble", "in": {"parts": ["body", "eyes", "head", "vest"], "places": "places"}},
  {"id": "sheet", "type": "file", "set": {"file": "<the set's overall sheet>"}},
  {"id": "bands", "type": "measure", "in": {"mesh": "whole", "sheet": "sheet"}},
  {"id": "game", "type": "assemble",
   "in": {"parts": ["body.baked", "eyes.baked", "head.baked", "vest.baked"], "places": "places"}}
 ],
 "model": "whole",
 "game": "game"
}
```

- **`part`** (`runs`: `builtin`, the third beside `file` and `where`). In: `object`, the part's name, one
  of this set's parts. Out: `out`, the part's checked model, and `baked`, its baked one, each the file the
  part's own step made. It runs nothing (D39 d): it is kept, as a `file` is, and missing while the part's
  build (for `out`) or bake (for `baked`) has not passed, said with the part and the step named. Its print
  is told for each output (the file's SHA-1), so a part baked anew makes the set's bake stale and not its
  build. A node's id in the reckoned recipe is the part's name less the set's name before it
  (`sand_officer_head`: `head`). A set's part that no node leading to the model reads is refused, since the
  place step puts every part in the game.
- **`assemble`** (`runs`: `python`, its script starting Blender in the background as the build of a set
  did). In: `parts` (meshes, several), `places` (values: `assembly.json`'s, a part's name to its place or
  places), `names` (optional: the name each mesh is placed by, in the order wired). Out: `out`, the parts
  as one glTF, each part's paint and maps as they were, and its report the numbers a set's build told
  (triangles, box, each part's triangles). A mesh wired straight from a `part` is placed by that part's
  name; the run tells a process what each input is wired from. One that comes through another node (a
  seam mended, a part cut by another) is named in `names`, or refused with the wire named.
- **The model and the game mesh.** `"model"` is the build's mesh and `"game"` the bake's. A model a
  process made is its file as it lies: it is copied to the check model with its report's numbers, and no
  session mends its holes (that stays a session's model's). The bake step of a set runs what leads to
  `"game"` and copies it to the baked model. `"game"` in one model's recipe is M5's, and refused until
  then.
- **Nothing between is needed, and anything may stand there.** A boolean that cuts the vest's collar by the
  head, a lay at a seam, a second `assemble` that tries other places with its own `measure`: nodes like
  any (D13), wired between the parts and the `assemble`, or beside it.

In the editor (D38), the set's graph is its build step's level below, as any recipe's (D21):

- A `part`'s box shows the part's model as its node pictures it (its look until it has one), the step it
  is at, and a dot for each of its steps in the step map's colours. `recipe <set> --json` tells each part
  node its object, its steps' states, its look and whether it has a recipe of its own.
- A part with a recipe opens in place (D24), by the chip a group has, and its box stays: it is the part
  as its own steps made it, both models its outputs. The nodes of its recipe are drawn as
  `<node>/<inner>`, told with the set's own reading (`--inside`), each in the state the part's own run
  left it, on a ground named for the part, left of its box, the model's wired into the box. They stand
  as the part's own map lays them (`recipe-map.json` in the part's folder: the head's 29, as the user
  placed them, the rest in the part's own columns), that map's corner kept as far from the box as it was
  when the part was opened, so a node moved there moves nothing else, the box takes them with it, and
  the move is written to the part's map. A part built by `build.py` alone has no chip.
- A part's card names its object and each step with its word, and holds two buttons: its steps
  (`show_modelling_panel {"object": "<part>"}`) and, with a recipe, its graph (`{"object": "<part>",
  "graph": true}`). No new command.
- The set's step map is the plain two rows every object has: the lanes leave it. Its build step's card
  lists the parts, each a row of its dots, and the step's node says how many are built.

### The `.blend`

D2's file, now the graph's: a collection for each node, the node's objects in it, each Blender node's
modifiers on its own object reading the collections wired into it; the model shown, the rest hidden but
there. A setting is a number on its node's modifier; a place is where its `place`'s object stands. What
a process made stands in it as a plain mesh. Changing a number in it shows what the graph would make; the
lasting change is written in the recipe, a moved place by `adopt`.

### The method knowledge

`tools/modelling/methods.md`: each method, what it runs on and costs, what it is good and bad at with the
numbers that showed it, and its traps. Its first content is the Sand Officer's trials (the table above, and
the hand-over notes' gotchas: a fillet valid by OpenCASCADE's own check may not triangulate; a voxel remesh
beads a sharp crease at its own step; a smoothing wider than the thing it smooths keeps its ridges; a
nearest point bridges a narrow crevice where a ray along the normal reaches in; a mesh for the game wants
its quads along the surface's own lines). Claude reads it before proposing a row (D4) and adds to it when a
record teaches something new.

## Milestones

Each a stage of its own, started on the user's word, committed on its branch, verified and reported.
Merges and pushes only on the user's word.

### M1 The recipe and the chain

- `tools/modelling/recipe.py`: the recipe read and checked (format, the keys, one base first, ids unique,
  a node reading only nodes before it), the table printed, records appended.
- `tools/modelling/combine.py`: the order, each node's fingerprint, the interpreters (D10), the parts'
  reports and their checks, logs. Operations are M2's: here a recipe of one `blender` node, and of a `kept`
  base alone, builds a check model and stats.
- `runners.Build` runs the chain when the object has a `recipe.json`, and `build.py` as before when not.
  `pipeline.py recipe` and `combine`. The build step reads the recipe and its nodes' scripts, so an edit
  makes it stale.
- To verify: `test_pipeline.py` (the rules, no Blender: a recipe refused for each fault with the key
  named; a node's script edited makes it and those after it stale and no other runs again; a kept file
  changed is seen; a paid node refused without spend); every object of Sands reading as before, condition
  for condition; a scratch object built from a one-node recipe to the same stats as its `build.py`.

Built 2026-12-11, in `ghost-engine-source/tools/modelling/`: `recipe.py` (the recipe read and checked, its
table, `records.json`), `combine.py` (the chain: the order, each node's SHA-1s, the call, the report's
check, the parts' judgement, logs), `combine_apply.py` (in the headless Blender: each part measured from
its own triangles, the build's stats), `nodekit.py` (what a node's script imports); `core.py` (a recipe's
build reads the recipe and what its nodes read; `Resolve`, a recipe's path), `project.py`
(`"interpreters"`, `Interpreter`), `runners.py` (Build runs the chain, the measure and the review fill
the records, the bake of a recipe is refused until M5), `pipeline.py` (`recipe`, `combine`), `README.md`
("A recipe"). Verified:

- `test_pipeline.py`: 84 tests pass, 15 of them new (`RecipeTests`): 38 faults each refused with its node
  and key; a node handed what it reads; a script edited runs its node and those that read it and no
  other, and so a read file, a moved place (D12) and a part taken away, while a row's words run nothing;
  one node by name with nothing applied; a dry run; a kept file changed seen by the node that reads it, by
  the applying and by the build step; a bought reference refused four ways without `--node` and `--spend`,
  bought once with them, never by a build; a report in millimetres or by another method refused, a failed
  script told with its log's end; the build step stale on a node's script, a read file and the recipe, and
  build.py's again once the recipe is taken away; records made, measured, closed and given the user's word;
  a set refused; a method's program from the file, the environment, the usual place or refused.
- Every object of Sands reads as before: `status --json`, `list --json` and `nodes --objects --json` with
  master's tools (9ebf4111) and with the branch's are byte for byte the same, in its main checkout (17
  objects, 204 steps' conditions) and in the head's worktree (24 objects, 288). Neither was written to.
- A scratch project, in a headless Blender 5.3 through the real gates: a crate (a rounded box, 0.6 x 0.3
  x 0.35 m) by `build.py` and by a recipe of one `blender` node, both 108 triangles, 56 points, the same
  box, 0.0 mm off its size, both builds passed; the recipe's also told one closed piece. Built again with
  nothing changed: the node fresh, nothing applied, the step passed. By a recipe of a `kept` file alone:
  the same numbers, and the check model the kept file byte for byte. The node's script edited to add a
  second box with a face taken off: the step stale by the script's name, the node run again (1.4 s), 214
  triangles, not closed, 4 open edges, 2 pieces, and the build failed on its box (250 mm off). Made a
  thousand times too large: refused, "made in millimetres".
- Not the same: the recipe's stats count faces from the part, and a part is a glTF, which holds triangles
  alone: 54 quads read as 108 triangles, and an n-gon would not be seen ("Open").

### M2 Operations, edges and placing: the mouth

- **a** `difference` and `union` with the three edges (D3), placing (`at`, `turn`, `mirror`, `places`),
  the frame checks, the combined `.blend`, `adopt`. The `parametric` method on the OpenCASCADE Python.
- **b** `lay`; the `reference` method and its placing fit. (`attach` came with a; `guide` with b.)
- The first case, in Sands on a branch of its own (the engine's lands first): the head's recipe, its base
  the sculpt as step 21 left it (before step 22 laid the slot by rays), `nodes/mouth_tube.py` a tube swept
  along the smile's line read off the sheet, taken out of it.
- To verify: the mouth built with each of the three edges and laid side by side on one board with step
  22's slot and Meshy's; each measured on the head's sheet (the outline as the base's within 0.1 mm in
  every band but the mouth's on the side views; one closed piece; its two sides one another's mirror); the
  slot's depth and height told beside Meshy's 14.5 and 4 to 5 mm, not judged (D5); the tube moved 2 mm in
  the recipe and rebuilt, the time told, the base not read again; a rebuild from nothing giving the same
  measures; the `.blend` opened headless and its objects and modifiers listed; how long and how much memory
  a 1.3 mm grid of the head takes.

Built (a): `placing.py` (a place as a matrix: scaled, turned about x, y, z, moved, mirrored across x = 0; the
frame checks), `combine_apply.py` (each part measured and welded, the parts judged, `refused.json`; the
`.blend` laid out, a collection a node, each place an object, each operation a modifier on the base: a
Boolean modifier and a small node group for `tool`, a node group for `band` and for `volume`; `attach`
kept; the model exported, the sliver holes mended), `combine_adopt.py` and `combine.Adopt`
(`pipeline.py recipe <name> adopt [--dry-run]`), `nodekit.py`'s mesh helpers, the recipe's rule that an
intersect stands once. `lay` is read, told and refused at the applying.

Verified (a), 2026-12-11, on a scratch project and on a copy of the head in the session's scratch folder
(Sands only read: its step-21 `.blend` exported headless):

- `test_pipeline.py`: 89 tests pass (5 new: a place's matrix and a part's places, each frame check, the
  request and what is refused before Blender, adopt with every refusal, the kit's mesh read, written, welded
  and refined).
- A scratch crate of five nodes through the real chain: an intersect with a great ball (`volume`), a pin
  taken out at a place and its mirror (`tool`), a ball joined at two places, one mirrored (`band`), a bar
  attached. One closed skin and the bar, box 0.0 mm off, 39 s (the two exact booleans 9 s each on the
  grid's mesh). A knob standing 50 mm outside the object's size was refused by name before anything was
  applied. A part moved and one turned in the `.blend` by a script, as a person would: `adopt --dry-run`
  told both and wrote nothing, `adopt` wrote them, the next build applied them; a mirror dragged alone was
  told and left.
- The head (step 21, 978,870 triangles) with `nodes/mouth_tube.py` on the OpenCASCADE Python: 33 sections
  lofted along the smile's line (read off the NURBS head's `outlines.json`), each shaped to the base's skin
  where the recipe stands the tube; a valid solid of 18.2 cm3, its triangles cut to 1.3 mm (71,340), made in
  1.4 s. Each edge, whole chain, wall time: `tool` 11 s from nothing (the node 1.4, the base read in Blender
  1.9, the boolean 1.2), `band` 9 s, `volume` at 1.3 mm 7 s (the grids and the mesh 0.8). Each one closed
  piece; box 0.1 mm off (`volume` 0.2).
- Against the base, by distance from the base's points to each model's triangles, away from the mouth:
  `tool` and `band` 0.000 mm everywhere; `volume` at 1.3 mm median 0.004, 99 % within 0.100, most 0.93 mm
  (its sharpest edges); at 0.65 mm 99 % within 0.041, most 0.52 mm, 4.5 M triangles. So the `volume` edge
  does not keep "the outline as the base's within 0.1 mm" at the head's sharp places; step 22 (rays) reads
  most 0.24 mm, Meshy's own head 8.2 mm.
- Its two sides: each model's mirror lies off its own skin as the base's does (99 % 0.19 to 0.20 mm at the
  mouth; the base is that far from its own mirror). No cut added a side.
- The slot, read off five sections as the deepest pocket under a line laid lip to lip and its width half
  way in: `tool` and `band` 20.3 to 21.9 mm deep and 4.3 to 4.5 high (2.5 at 90 mm), `volume` 19.5 to 21.9
  and 3.1 to 3.9; step 22 21.0 to 21.6 and 2.6 to 3.0, Meshy 21.5 to 22.3 and 2.9 to 3.3 (this measure is
  not the one that read Meshy's 14.5: it counts from a line across both lips). Told, not judged (D5): the
  tube leaves the base's own step above the slot, where step 22 and Meshy roll both lips in.
- The tube moved 2 mm up in the recipe: the node ran again in 1.4 s (its row changed), the parts were
  applied, 10 s in all. The base's node was not run; its file is read again by the node (numpy) and by the
  applying (1.9 s).
- A rebuild from nothing (the object's `combine/` and check folders deleted): the same triangles, points,
  box and closedness for each edge.
- The head's `.blend` (29 MB) opened headless: `ball` with a Boolean modifier (difference, exact) and its
  faces' node group, the collection `mouth_tube` with its one object at 0, 0.166, 0.0735. The crate's: four
  collections, seven place objects, the mirrors named `.mirror`.
- Time and the most memory of one applying of the head: `volume` at 1.3 mm 7.3 s and 1.3 GB, at 0.65 mm
  18 s and 3.4 GB; `tool` 8.6 s and 2.5 GB.

Built (b): the recipe's `lay` object and the `guide` operation (`recipe.py`, each fault named),
`combine_apply.py`'s lay tree, a guide laid out and left out of the model, what a lay moved told in the stats;
`combine_fit.py` and `combine.Fit` (`pipeline.py recipe <name> fit <node> [--dry-run]`).

Verified (b), 2026-12-11, as a was:

- `test_pipeline.py`: 90 tests pass (the lay's and the guide's faults among the recipe's, the request and
  the guide's closedness judged, the fit written, told and refused).
- The scratch crate: its top laid on a patch with a hump and a dent (593 of 10,088 points moved, 19.6 mm at
  most, nothing at the patch's rim) and its front on a ball within a drum (256 points); one closed piece,
  the same 20,172 triangles. The `.blend` holds the two lay modifiers and the guide in wire.
- The fit on Meshy's head as it came (1.9 M triangles, 1.9 m wide, facing backwards): 8 s; scale 0.280043,
  turned 180, at -0.00004, -0.00002, 0.215238; the quarters' mean distance 3.38, 4.17, 1.43, 4.18 mm; as
  fitted, median 0.99 mm off the sculpt, nine in ten within 2.88. Sands' own `tripo_place.py` found scale
  0.28004 and 180.
- Meshy's mouth laid on the head (step 21) within a guide swept along the smile's line (the tube's script,
  20 mm high and 30 deep), reach 30 mm, fade 8. Once: 12 s for the chain, 8,538 of 489,437 points moved,
  17.4 mm at most; the skin away from the mouth 0.000 mm off the base; the points at the mouth on Meshy's
  skin (median 0.00, 99 % within 0.11 mm) and the slot's walls pitted, as step 22 found. Three passes at
  1.3 mm: 17 s (the lay 2.0, reading Meshy 5.0), one closed piece of 1.13 M triangles, 2.1 GB at most; at
  the mouth median 0.09 mm off Meshy's skin, nine in ten within 0.76, 99 % within 4.2 (the walls and the
  ends); the slot 21.9 to 23.8 mm deep and 3.3 to 4.1 high at 0, 30 and 60 mm beside Meshy's 21.5 to 22.3
  and 2.9 to 3.3 and step 22's 21.0 to 21.6 and 2.6 to 3.0; away from the mouth 99 % within 0.28 mm of the
  base, 1.46 at most (three layings-out of the skin). Applied again, the same numbers.
- On the board the laid mouth is Meshy's shape, both lips rolled in, where the cut (a) is a slot under the
  sculpt's own step; a few bumps stay on the lower lip and a nick at each end. Step 22 evened those by hand
  (its BEADS); the lay has no such evening.

Not done: the head's recipe is not in Sands (this session only reads Sands: a Sands session lands it,
on a branch of its own); the sheets as backdrops in the `.blend`; the measure on the head's own sheet by
Sands' `readings.py` (the distances above stand in for it).

### G1 The graph, its types and its run

The Python side of D13, D16, D18 and D20, with stand-ins where Blender would run.

- `nodetypes.py`: a type's definition read and checked (its keys, each input's kind and bounds, its outputs,
  its `runs` and script), the engine's and the project's found, a project's type of an engine's name
  refused; `pipeline.py types`.
- `recipe.py`, format 2: nodes, `in`, `set`, `note`, `model`; each wire checked (the node before it, the
  output it names, the kind against the input's, one wire where one is taken); each value against its
  type; groups laid open, nested, never in themselves; the table.
- `combine.py`: prints by what is wired in; the processes' request files and `nodekit.py` reading them;
  the sessions cut from the graph; `--node`; the records.
- The built-in `file` and `where`; a project's process type end to end.
- To verify: tests for each fault with its node and key named, for a change reaching only what is
  downstream of it, for a group used twice and nested, for a value wired from one node's output to
  another's setting; a scratch graph run by the real command.

**Built** (2026-12-11, on the branch): `nodetypes.py` (the definitions, the library of the engine's and a
project's types, the table), `recipe.py` rewritten for format 2 (the checks, groups laid open, the table,
the records), `combine.py` rewritten as the graph's run (prints, processes, the sessions' requests,
`--node`, the build step), `nodekit.py`'s request (`Asked`, `Report`, `WriteValues`), `placing.py`
(`Where`, `Places`, the frame's sentences), `pipeline.py types`, `recipe` and `combine`. Format 1 is read
no longer (D20).

**Verified:** `python -I test_pipeline.py`, 94 tests, 25 of them the graph's: each fault of a type and of a
recipe with its node and key named; a library of the engine's and a project's types; a change reaching
only what is downstream; one node by name; a kept file; nothing bought without the spend flag; one type
used twice; a group laid open, used twice and nested; a value wired into another node's setting; the
build step, the records, the command line.

### G2 The session and the engine's types

D19, and M2's operations as types.

- `session.py` (Blender): the graph's Blender nodes built as collections, objects and modifiers; the
  refusals of "One frame"; outputs written where a process or a name asks; the model, the stats, the
  `.blend`; `adopt` for `place` and `where`.
- The types `place`, `fit`, `boolean`, `lay`, `join`, `remesh` from `combine_apply.py` and
  `combine_fit.py`, which go; `measure` from `measure.py`'s reckoning, as a process.
- To verify: M2's crate and the head's two mouths written as graphs give the numbers M2 wrote down
  (triangles, closedness, the slot, the distances), in the times it wrote down or told where not; a
  group ("lay within a zone, three passes") used on two regions of one model; the `.blend` opened, a
  number changed in it, and what follows seen to change; a `measure` node's table beside the measure
  step's own for the same mesh.

**Built** (2026-12-11, on the branch): `session.py` (a mesh a collection, a node an object whose Geometry
Nodes tree takes the collections wired into it; the kit a type's `Build` is handed; the model mended,
measured and refused outside the object's size; the `.blend` with all but the model hidden),
`node_types/` (`file`, `where`, `place`, `fit`, `boolean`, `lay`, `join`, `remesh`, `measure`),
`combine.Adopt` with `combine_adopt.py`. `combine_apply.py` and `combine_fit.py` are gone.

**Verified,** each by the real command in a headless Blender 5.3 of its own, in scratch projects:

- M2 b's crate as a graph of nine nodes: 593 of 10,088 points moved, 19.55 mm at most, by the first lay,
  256 by the second, 20,172 triangles, one closed piece, the numbers M2 wrote down; 2 s. Run again, every
  node fresh and nothing run.
- A crate of every engine type but `fit` and `remesh`, with a project's group (`stud`: a ball made, placed
  and joined with a band) used twice with other settings: 223,892 triangles, the crate and its handle two
  closed pieces, no open edge; 6 s.
- Its `.blend` opened: 24 collections, the model's alone shown. A `place`'s object moved 20 mm, and a
  lay's reach changed on its modifier, each changed the model, the hidden collections still feeding it.
- Places moved in that `.blend` by a script, as a person would: `adopt --dry-run` told a hole turned to 45
  degrees (written into the `where` wired to it) and the handle moved (written into the `place`), wrote
  nothing; `adopt` wrote them; the next run made again the nodes downstream of each and no other, and a
  second `adopt` found nothing moved. A mirrored twin moved was not read, and a place inside a group,
  moved, was told and left.
- A process that reads a Blender node's mesh and whose answer sets a number and a place of later Blender
  nodes (a ball a tenth of the body's width, stood on its top): two sessions, the model as reckoned.
  `--node` on a Blender node wrote its mesh and no model. `remesh` at 5 mm: 82,876 triangles, one closed
  piece, read by a process after it.
- The refusals, each a sentence with the node and input named: an open patch as a boolean's tool (180
  open edges), a tool 170.0 mm from what it cuts, a model 60.0 mm outside the object's size.
- The head's mouth cut by the parametric tube (a project type, `smile_tube`, on the OpenCASCADE Python;
  `boolean`, edge `tool`): 1,025,846 triangles, one closed piece, the box of M2 a's own; 12 s.
- Meshy's mouth laid on the sculpt (`fit`, `place`, `lay` within the zone, three passes at 1.3 mm): the
  fit scale 0.280043, turn 180, at (-0.000042, -0.00002, 0.215238), median 0.99 mm off, as M2 b's;
  1,127,512 triangles, one closed piece, as M2 b's; 21 s.
- `measure` as a node on Sands' campus tank and its sheet (read from Sands, nothing written there): means
  2.7, 17.2, 3.4, 5.6, 3.5 mm on the front, left, back, right and plan, the same as the measure step's own
  report of it; 10 s.

Not done in G2: a group "lay within a zone" used on two regions of one model (the group used twice was a
stud); a node's seconds in the session are its building's, not its evaluating's, which falls to whichever
node first measures the mesh.

### G3 The graph in the editor, read only

D15. The build step's node on an object's map opens the graph: a box for each node with its type, its
inputs on its left and outputs on its right, a wire for each `in`, a group folded into one box that opens,
each node's state as the steps show theirs, the model's node marked. A node's card shows what is set, its
note, what it last told and its log. Nothing is edited there. Each action a command first (CLAUDE.md,
"Conventions"): named and planned with the user when G3 starts. To verify: in an editor of its own, the
commands' answers against `pipeline.py recipe --json`, the map at 1280 x 720 and 2560 x 1440 with nothing
shortened or overlapping, a group opened and shut.

**Built** (2026-12-11, on the branch, commit `dad75ad5`, by a session of its own): `pipeline.py recipe <name>
--json` tells the editor everything it draws (`combine.Told`): each row's `ports` in declared order, a
group's `exposes`, every inner node whole (`does`, `in` as wires, `set`, `note`, `inputs`, `outputs`, `ran`,
`wrote`, `log`), each wire's resolved `port`, the laid-open `plain_wires`, the model's `node` and `output`,
and `refused` (`session.py` writes which node it was building into `refused.json`; `LastLog` finds a node's
newest log, or the session's). `detail` gives `recipe`, which puts "graph" on the build node. The editor
reads `recipe --json` every 5 s while the graph is shown, off the main thread like the detail
(`ModellingReadings`), and draws it in `EditorUIProjectSceneModellingGraph.cpp` (D21 to D24); the card is a
layer of its own beside its box, right of it else left, with its log's last 40 lines, scrolling.

**Verified** in an editor window of its own (build 1262, `dev.py open`, a copy of the scratch project):
`crate_g`'s graph by command and `get_state` equal to `recipe crate_g --json`: 21 boxes with the same types
and states (top, front and whole stale after `fade_mm` 20 to 22, holes_at set, the rest fresh), 20 wires
the same (from, port, to, input), the model's box `whole`; `crate_l` 9 and 8, `crate_open` 4 and 3. At
1280 x 720 scale 0.93, shortened 0, overlaps 0; at 2560 x 1440 scale 1.25, 0 and 0; both groups open (25
boxes, 24 wires, a card open) 0 and 0. `front_stud` opened and shut by command and by its chips; `stud`
refused with the groups named. A card opened by command and by a click (`top`: Wired, Set, Note, Last told,
its session log; `back_studs/joined` inside an open group). `crate` without a recipe: `graph` refused, its
build step's card as before. `crate_open`'s refusal on its `cut` box, red, and its words under the heading.
Clicks: the build node opens the graph, a box its card, open and shut chips, the build chip back to the
step's card, Escape twice. `test_pipeline.py`: 95 tests. Checked again by the session that built G1 and G2,
in a window of its own: `get_state`'s 21 boxes, types, states and 20 wires against `recipe --json`, a group
opened (23 boxes, 22 wires) and a card, shortened 0 and overlaps 0.

Not done: a process node (OpenCASCADE, numpy) that fails is not yet marked as the session's refusal is; the
chosen box's stroke is close to the stale one's amber; nested groups open whole, never one level at a time.
Found in the second check and fixed (`0cb007d8`): `graph` asked for before the editor has read the chosen
object's detail was answered ok and shown on a guess, even with no recipe. It is now asked for, as a step's
card is (`layout.graph.asked`, the level still `object`), and shown once the detail names a recipe or let go
when it names none. Checked in fresh windows by both sessions: `crate` asked, then let go and refused;
`crate_g` asked, then shown with its 21 boxes.

### The head's first graph (2026-12-12, branch `combined-head`)

The first real test, as D13 says, built with the user (D25 to D27) in a scratch project in the engine's
workspace (`ghost-engine-workspace/combined-modelling/head-project`, not in git; its types, object and
the scripts that make it are kept in the sessions' shared notes, `combined-modelling-head/`). Sands was
read, never written.

The graph, 29 nodes and 41 wires, one command, about a minute:

- **The base**: `nurbs_head`, a type of the project's own, parametric: Sands' NURBS trial
  (`sand_officer_head_nurbs/build.py`) ported by a script that swaps what it reads and writes for the
  node's inputs and outputs and changes nothing else. Its readings (`outlines.json`, `ears.json`) come by
  wires from file nodes; `stage` (ball, ears, sockets, smile) is a setting, here `ears`. 11.6 s.
- **The face**: `lay`, the base's skin onto Meshy's head (`fit` then `place`), within a box that holds
  the eyes alone.
- **The mouth, three ways**: `mouth_cut` (the smile's tube taken out of the face by `boolean`),
  `mouth_laid` (Meshy's slot laid within a tube round the smile; the model), `face_whole` (the eyes and
  the mouth laid from Meshy in one node, on the base).
- **Six measures** on the head's sheet, and the sculpt made by hand as a file node wired to a measure
  alone.

| mean / worst band, mm | front | left | back | right |
|---|---|---|---|---|
| the sculpt made by hand | 0.5 / 0.9 | 1.1 / 2.0 | 0.5 / 1.0 | 1.1 / 2.0 |
| `base` | 0.7 / 1.4 | 0.9 / 1.3 | 0.6 / 1.4 | 0.5 / 1.4 |
| `face` | 0.7 / 1.5 | 0.9 / 1.8 | 0.7 / 1.5 | 0.8 / 1.8 |
| `mouth_cut` | 0.7 / 1.5 | 0.9 / 1.7 | 0.7 / 1.5 | 0.7 / 1.8 |
| `mouth_laid` | 0.7 / 1.5 | 1.0 / 2.3 | 0.7 / 1.5 | 0.9 / 2.0 |
| `face_whole` | 0.7 / 1.5 | 1.3 / 3.2 | 0.7 / 1.5 | 1.1 / 2.9 |

All within the head's 5 mm. The sheet's top view reads 11.7 to 12.7 mm on every one of them, the sculpt
too, so it says nothing between them; why is not looked into.

What the structure did well: a base swapped for another (the sculpt for the NURBS head) by rewiring; a
method of another program (OpenCASCADE) as a node beside Blender's; one type used many times (`lay` three,
`measure` six, `place` five, `smile_tube` two); ways kept side by side and measured alike; a setting
changed and only what follows it run again.

What the pictures show, none of it mended yet:

- **The lay wrinkles on steep relief.** Round each eye's rim the laid skin has fine radial folds, more
  with three passes than with two; the sculpt has none.
- **A zone's edge shows where the base and the reference differ.** The eyes' box leaves a faint line
  across the face at its lower edge, and the mouth laid alone sits in a band: Meshy's lower face and the
  base's are millimetres apart there (the fit: 0.97 mm median, 7.4 mm nine in ten). Laid with the face
  (`face_whole`) the mouth has no band.
- **The tube cut is a thin slot**, 4.5 mm high, with no lips: exact, and not the mouth the look draws.

Found in the tools on the way:

- `measure` could not take a sheet with no floor nor the object's hole setting; fixed (`26dd9606`).
- A part swept with sections higher than its line's bend folds on itself; OpenCASCADE still calls it valid
  and tessellates it closed, with thousands of triangles under 10 µm, and the session's weld at a micron
  then opens it. The refusal ("not one closed skin") was right and named the node, not the cause. The zone's
  tube had folded on the sculpt too and passed by chance.
- On a ball, OpenCASCADE's mesher takes its triangles' size from the angle, not the deflection: 17 mm at
  4.6 degrees, which a lay then keeps as facets. A fine angle alone spent ten minutes on the ears' rims;
  with a smallest edge (`IMeshTools_Parameters.MinSize`) one degree takes 11.6 s. A process node has no
  time limit and tells nothing while it runs.
- A measure standing between two Blender nodes in the recipe's order ends the session: this graph took
  three, each reading Meshy's 1.9 million triangles again.
- The graph's `.blend` holds the last session's nodes only, so after a run that built a part of the graph
  the other ways are not in it; each node's own mesh file is.
- In the editor's view some wires pass behind boxes at this size (29 nodes).

### G4 A node's picture in its box (2026-12-12, branch `combined-head`)

D28. In the tools (`tools/modelling/`):

- `session.py`: `Pictured` renders meshes in a scene of its own ("pictures": Workbench, the clay matcap,
  cavity, 256 pixels square, the ground clear, an orthographic camera in front of the object, to its right
  and above, framed to what is seen). `PictureOfNode` gives it copies of what a node's objects are reckoned
  to already; `PictureOfFile` a `.glb` imported for the picture alone. `Built` pictures a node the request
  gives a `picture`; `Main` pictures the request's `pictures`, a file no node of this session reads at its
  start and one they read once it is read. `Saved` takes the scene out before the `.blend` is written.
- `combine.py`: `Pictured` (a node's first mesh output, else its first image output), `PicturePath`
  (`{drafts}/combine/<node>/picture.png` for a mesh, the image itself for an image), `PictureJobs` (the
  meshes that lie as files whose picture is not there or is older), carried by the run's session or by a
  session for pictures alone when nothing is to be built; `Told` gives each node and each plain node its
  `picture` (path, version, `of`), a group its first output's.
- The editor (`EditorUIProjectSceneModellingGraph.cpp`): a box with a picture is taller by a square of 72
  points at the map's size, under its two lines and over its ports, drawn with the modelling panel's own
  small-picture reader (`DrawModellingThumb`); `layout.graph`'s boxes tell their `picture` (rect, path,
  `of`, `drawn`). No command is new: the view reads, as before.

Verified: `python -I test_pipeline.py`, 96 OK (one new: the session asked for the built node's picture
and the file meshes', `Told`'s pictures, a picture gone made again alone, an older one made again). The
head's graph run in Blender 5.3: 16 pictures (every mesh node), each looked at on one sheet; in the
session they cost 0.0 to 0.5 s a node (the first way, the mesh joined through a modifier in the session's
scene, cost 0.5 to 12 s and nearly doubled the run). The five file meshes' cost 8 s in the run's last
session (Meshy's 1.9 million triangles 3.4 s); with the graph fresh and two of them taken away, a session
for pictures alone made them and the whole command took 2.7 s. In a window of its own (`headgraph`, the
worktree's editor built again at 1262) `get_state` reads 29 boxes, 23 with a picture (16 meshes, the
sheet, six measures' overlays), every one `drawn`, texts cut 0, boxes overlapping 0, scale 0.8; the
screenshot shows them.

Open: a Blender node whose picture is lost has none until it is built again, unless its mesh was written
out for a process to read (a file's is made again alone). `meshy`'s picture is its back: the file is in
Meshy's own frame until `meshy_at` fits it. The column of boxes is taller, so the graph scrolls sooner.

### G5 The graph zoomed and moved (2026-12-12, branch `combined-graph-zoom`)

D29. In the editor (`EditorUIProjectSceneModellingGraph.cpp`, the command in
`EditorUIProjectSceneModelling.cpp`, the state in `EditorUIProjectScene.h`):

- The size that fits is reckoned as before and is zoom 1; `graphZoom` (0.4 to 4) multiplies it and the
  boxes are laid out again at that size, so text, pictures and gaps all follow.
- The wheel over the map (the frame's notches, `UIService::frameScrollDelta`, an agent's among them) takes
  the zoom a step of 1.25 a notch about the point under the pointer; within 4 % of 1 it lands on 1.
- Boxes larger than the map along a way are moved along it (`graphPan` across, `graphScroll` down), held
  within their edges; along a way they fit in they stay centred. A press on the map outside the boxes
  takes hold of it (`isGraphDragged`) until the button is let go; a press on a box still opens its card.
- The map is cut to its area by a scroll view handed a place of its own, since the wheel is the zoom's.
- The heading has `-`, the percent (a press goes back to 1) and `+`, each `show_modelling_panel`'s
  `graphZoom`; `graphAt` `[across, down]` puts a point of the boxes at the map's middle. A zoom by command
  or button keeps the point at the map's middle. A graph shown anew starts at 1 (`ResetModellingGraphView`).
- `layout.graph` tells `zoom`, `zoomRange`, `pan`, `at`, `origin`, `dragged`, and the three buttons among
  its `chips`.

Verified in a window of its own (`headgraph`, the worktree's editor built at 1263), on the head's graph,
by `get_state` and two screenshots: `graphZoom` 2.5 with `graphAt` [0.72, 0.35] draws at scale 2.0 with
the point asked for at the middle down and the right edge holding it across (0.708); 0.5 draws the whole
graph centred, nothing cut, no boxes overlapping; 9 is held at 4, a `graphAt` of three numbers refused.
Through `/input`: three notches in over `mouth_laid` gave 1.953 with the pointer still at 0.403 down the
box (0.4 before), and across the map's edge held it; a drag of [60, 45] begun on the map outside the
boxes moved it by [60, 45]; a press on a box opened its card and took no hold; the buttons gave 1.5625,
1.25, 1 and 1.25; twelve notches out stopped at 0.4, and the wheel over the heading did nothing.

Open: the middle button does not move the map (not tried: `/input` sends the left one). A wire's
width does not follow the zoom. Zoomed, the point under the pointer is kept only as far as the boxes'
edges let it, so at a zoom where the boxes are narrower than the map they stay centred across.

### G6 A node moved on the map (2026-12-12, branch `combined-graph-zoom`)

D30. In the tools: `core.py` names `{object}/recipe-map.json` (`recipe_map`); `combine.py` `ReadMap`
(`{"format": 1, "at": {"<node>": [across, down]}}`, a file that does not read is no places), `Move` (a
node put at a place, given back, or every node given back; a node the recipe has not is refused, a place
of one it no longer has let go, the file removed with its last place) and `Told`'s `at` on each node and
each plain row; `pipeline.py recipe <name> move --id <node> --at <across> <down> | [--id <node>] --auto`.
A place is a box's corner in the map's units: points at the boxes' own size, from the laid-out graph's
corner.

In the editor: `move_graph_node` (`graphNode`, `at` | `auto`; `EditorUIProjectSceneModelling.cpp`) lays
the move over the reading at once and runs the tools on a thread, one write at a time; the move is let go
when the reading holds it, or at once when the tools refuse it, and the graph is read again as soon as it
is written. In the graph (`EditorUIProjectSceneModellingGraph.cpp`) a placed box stands at its place
times the scale whatever its column, and the map is as large as all the boxes need. A press on a box takes
hold of it; past four points it is dragged, and counts where it stood for the map's extent so the map
stays still under it; let go, it is `move_graph_node`'s, and the let go is no click. The heading shows
`tidy` while a node is placed: every node back to the layout. `layout.graph` tells each box's `at` and
`placed`, and `placed`, `held`, `boxDragged`, `moves`.

Verified: `python -I test_pipeline.py`, 97 OK (one new: a place written and told, an inner node's, nothing
made again for it, what is refused, a place let go, the file removed, one that does not read). From the
command line a negative place is taken. In a window of its own on the worktree's build (1263), the head's
graph: `move_graph_node` put `sculpt` at [0, 620], no other box moved, nothing cut or overlapping, the
file held it, and after the next reading no move waited; through `/input` a drag of [150, -60] window
points on `mouth_laid` at scale 0.8 moved it from [786.9, 93.1] to the place asked, the map's corner
still under the drag, no card opened, the file holding both; a press let go without a drag opened
`face`'s card and placed nothing; a node the recipe has not and a move with neither place nor auto were
refused and left nothing waiting; the heading's `tidy` put every box back where it was laid out and the
file was gone.

### G7 The whole map, a grid, one width (2026-12-12, branch `combined-graph-zoom`)

D31. `ModellingPanel::GraphGrid` (16 units). The layout (`layOut`, `EditorUIProjectSceneModellingGraph.cpp`)
is reckoned in the map's units: every box as wide as the widest, taken up to a cell; a column a box's
width and three cells from the one before; a box on the grid's next line that leaves half a cell under
the one above; the columns centred on the tallest, to a cell. The scale is the one at which the whole
map fits its area both ways, up to 1.25, with no floor. A place read from the file, a place asked of
`move_graph_node` and a box dragged are taken to the grid's nearest point. The ground
(`DrawGraphGround`) is drawn once the boxes' origin is known: its dots are the grid's points, every
second or fourth when a cell is under 16 points on the screen. `layout.graph` tells `grid` and
`boxWidth`, and a box's `at` is its place in units, exact.

Verified in a window of its own on the worktree's build (1263), the head's graph, by `get_state`: at
zoom 1 scale 0.636, the 29 boxes all inside the map's area (826 by 568 in 1253 by 579), not scrolling,
every `at` a multiple of 16, one width (92 points), nothing cut or overlapping; `move_graph_node` with
[-37, 621] kept [-32, 624]; a drag through `/input` ended on a grid point and opened no card; at zoom 2
the map is larger than its area and moved, at 1 whole again; a press with no drag opened the box's card;
`tidy` gave every node back. A screenshot was sent. The tools were not changed (97 tests as before).

The user had put two nodes by hand in that window before this (`base`, `meshy_stood`); the test's `tidy`
removed them and they were put back by command, on the grid ([80, -32], [464, 352]).

Open: at 1 this graph's boxes are small (0.64 of their size), the map's height deciding it while a third
of its width stands empty; a layout that used the width would let them be larger. A wire's width does
not follow the scale.

### G8 The grid zoomed, the map moved freely (2026-12-12, branch `combined-graph-zoom`)

D32. The ground (`DrawGraphGround`, now with an alpha) is drawn at two sizes: a spacing that is the
cell's at the scale, doubled while under ten points, faded in from ten points to twenty, and twice that
spacing faded out the same way, so its dots are always the grid's and nothing jumps as the map is zoomed
(before, the spacing was doubled at once under sixteen points, and the dots stood about as far apart at
every zoom). `graphPan` and `graphScroll` are how far the boxes are moved from standing in the map's
middle, held so that 48 points of them stay in the map (`heldIn`); the map's drag starts at any size;
the boxes are always cut to the map; `show_modelling_panel {"graphZoom": 1}` with no `graphAt` sets both
to 0, and the percent chip is lit while the map is moved.

Verified in a window of its own on the worktree's build (1263), the head's graph, through `/input` and
`get_state`: at zoom 1, where the map fits, a drag of [200, 90] moved it by exactly that; dragged far
each way it stopped with 47.5 points of the boxes left in the map (pan 978.5 across, 520.5 down); the
percent's press put pan back to [0, 0] with the whole graph in the map; three notches in over `face`
kept the point under the pointer ([0.647, 0.411] before and after, across now too, G5's open end) and
eight out reached 0.4 with it at [0.646, 0.413]; the ground's dots found in screenshots at zoom 0.4, 1
and 1.95, 16 to 20 points apart, on the grid. The places the user had given four nodes by hand were not
touched.

### G9 The map to the card's edges (2026-12-12, branch `combined-graph-edges`)

D33. In `EditorUIProjectSceneModellingGraph.cpp` the graph's own scroll view is gone: the card's rounded
clip (`BeginSidePanelCard`) is the only cut. The heading (its words and chips) is drawn after the boxes,
and the legend already was; each has a panel of the card's colour behind it where it stood the frame
before (`graphHeadingRect`, `graphLegendRect`). The pointer is the map's (`isPointerOverArea`: a box's
press and hold, the map's drag, the wheel) all over the card but on those two and on a node's card.
`layout.graph` tells `heading` and `legendRect`.

Verified in a window of its own on the worktree's build (1264), the head's graph, through `/input` and
`get_state`, with two screenshots: at zoom 1 every box stands between the heading and the legend; at
131%, moved down by 330, eighteen boxes' bottoms are past the band's old end and are drawn to the card's
bottom edge under the legend; moved up, twenty-three boxes' tops are above the band and are drawn to the
card's top under the heading; a press on a box where the heading's words stand opened no card and took
hold of nothing, the heading's `+` there zoomed (1.312 to 1.641), and a box in the open opened its card.

### G10 The zoom in the corner, the parent in the path (2026-12-12, branch `combined-graph-bar`)

D34. In `EditorUIProjectSceneModellingGraph.cpp` the three zoom chips are drawn after the legend, at the
card's bottom right over the map (`graphZoomRect`, where the map takes no pointer and before which the
legend stops), the percent as wide as its widest so the other two stand still; the heading's build chip
is gone. In `DrawFlowBarCrumb` (`EditorUIProjectSceneFlowMap.cpp`), while the graph is shown, the object
is a button (`show_modelling_panel {"graph": false}`), then `build: <state>` a button (`{"graph": false,
"step": "build"}`, red when the step failed or was rejected), then `graph`; the object's title is cut
before the two are. `flow.bar` tells `buttons.object` and `buttons.step`, and its name ends
` / build / graph`.

Verified in a window of its own on the worktree's build (1265), the head's graph, through `/input` and
`get_state`, with a screenshot: the zoom's three at the card's bottom right ([1161.5, 680.5] on), nothing
cut; `+` twice gave 1.562 with `-` and `+` standing where they stood, `-` 1.25, the percent 1 and the pan
[0, 0]; the path read "Modelling / the Sand Officer's head / build / graph"; its build step left the
graph for the build step's card (level `object`, the card open), its object left it for the steps' map
with no card, and the path lost the two each time.

`tidy` moved there too (the same branch): drawn first in the corner's group, six points before the `-`,
the group that much wider while it shows, so the zoom's three stand where they stand without it.
Verified in the window on the build after it: with the user's one placed node, `tidy` at [1120.5, 682.5]
left of `-` at [1167.5, 682.5] (where `-` stood before), the heading ending at the count's words, nothing
cut; not pressed, since the place is the user's (the chip's press is the code that ran in G6 and G7).

The legend moved there too (the same branch): the buttons' group is measured first, the kinds that fit
left of it are laid out to end sixteen points before it, and one ground of the card's colour is drawn
under the legend and the buttons. `legendRect` is the legend's own part and `zoomRect` the buttons'.
Verified in the window on the build after it, by `get_state` and a screenshot: the legend at
[848.8, 680.5], 265.7 wide, ending where the buttons' corner begins (1114.5), its four kinds shown,
`tidy` and the zoom's three where they stood, the card's bottom left empty, nothing cut.

The heading's title ("<object> - its build, a graph") and its count ("N nodes, M wires; the model is
...") are gone (the same branch): the heading is as tall as what it holds, an open group's `shut` row
and a refusal's lines, nothing with neither, and the map's area begins at the card's top.
Verified in the window on the build after it, by `get_state` and a screenshot: `heading`
[0, 0, 0, 0], the area from 45.5 (it began at 101.5), 635 tall, the 29 boxes from 51 to 676, no overlap,
nothing cut. Not tried: a group open or a refusal, since the head's graph has neither.

### G11 Nodes chosen by a rectangle and moved together (2026-12-12, branch `combined-graph-bar`)

D35. The tools: `combine.MoveSeveral` and `pipeline.py recipe <name> move --places <json>` put several
nodes at once, every one checked before the map is written (`MapNodes`, `PlaceOnMap` and `WriteMap` are
what `Move` shares with it). The editor (`EditorUIProjectSceneModellingGraph.cpp`): `graphSelected` in
`ModellingPanel`; a left press on the map outside the boxes begins the rectangle (kept in the map's
units, so it holds while the map is zoomed or moved), which chooses the boxes it touches while it is
drawn and by `show_modelling_panel {"graphSelected"}` when let go; a press on a chosen box holds every
chosen one from where it stands, its drag lays them all out moved as far, and its let go is
`move_graph_node {"places"}`; the map's own drag is the right or the middle button's
(`Input::Editor::IsMouseDown`). Escape lets go of the chosen before it leaves the graph. `layout.graph`
tells `selected`, `band` and each box's `selected`.

Verified: the tools' 97 tests pass (the move test now covers `--places`, what it refuses, and that a
refusal writes nothing). In a window of its own on a copy of the head's project, on the worktree's
build (1265), through `/input` and `get_state`, with screenshots: a rectangle drawn round `laid_bands`
and `cut_bands` held those two while drawn and chose them when let go, no card opened; one of them
dragged [70, -90] points at scale 0.697 moved both by [96, -128] units, on the grid, the file holding
both, no move left waiting; a Shift click put `whole_bands` among them and a second took it out; a right
drag moved the map by exactly [120, -60] and a middle drag as well, the chosen unchanged; a click on the
map chose none and a click on a box still opened its card; by command, `graphSelected` kept the two
nodes the graph shows of three named, `places` moved two nodes to the grid points nearest those asked,
and a place for a node the recipe has not, a place of one number, no places, and places with
`graphNode` or `auto` were refused with nothing moved; Escape let go of the chosen and the graph stayed.
The test's places were given back and its window and project copy removed; the user's window was
reopened on the build, its places as they were.

### G12 A box a whole number of cells tall (2026-12-12, branch `combined-graph-bar`)

D36. `MeasureBox` (`EditorUIProjectSceneModellingGraph.cpp`) takes a box's height up to the grid's cells
that hold it: its own height in units (the header, its picture, its ports' rows, the padding) over the
grid, taken up, times the cell at the scale drawn. Down a column the next box is therefore a cell under
the one above. `layout.graph` tells each box's `cells`, across and down.

Verified in windows of its own on the worktree's build (1265), by `get_state` and a screenshot. On a
copy of the head's project, laid out: nine cells across, and 4, 5, 9, 10 or 11 down (4, 2, 5, 13 and 5
boxes), the same numbers at zoom 1, 1.7 and 0.55, every height within half a point of its cells at the
scale drawn, every corner on the grid, a cell (16 units) under each laid-out box, no overlap, nothing
cut, the whole map in its area at zoom 1. In the user's window, every node placed by hand: the same
numbers down, no overlap, the places unchanged. Seen there and not changed: at a very small scale
(0.131) the boxes measured ten cells across, where they are nine at the others, since the width is
measured from the words at the scale drawn.

Open (G6): a wire does not go round a box put in its way. A group's inner nodes keep their places only while
the group is open (shut, the group's own box has its own). Two windows moving the same node at once: the
last write stands. Nothing snaps to a grid or lines boxes up.

### S1 A set's recipe and its run (branch `combined-set-graph`)

D37, D39. `part` and `assemble` as types (`node_types/part.json`, `assemble.json` and `assemble.py`, the
old tool its Blender half), a wire's print told by output, the request telling what an input is wired
from, a model and a game mesh that a process made, the reckoned recipe of a set and `recipe <set> write`,
the set's build and bake through `combine` (`runners.Assemble` goes), `core.py`'s inputs of a set's build
and bake as a recipe's are. To verify: `test_pipeline.py`, with a set built by the reckoned recipe (the
numbers a set's build told before), a written one with a node between, a part not passed, a part no node
reads, a part baked anew leaving the build fresh; and a copy of Sands' `sand_officer` and its four parts,
built by its graph, its model the same triangles and box as the one `assemble.py` made.

Built (2026-12-12). `node_types/part.json` (the third built-in), `assemble.json` and `assemble.py`, whose
rules of names and places are `assembling.py`'s; `recipe.py` (`Reckoned`, `Write`, `CheckParts`, `"game"`,
`Laid` answering the game's wire too); `combine.py` (a part is a file's kind of node with two outputs, a
wire's print its one model's, `Lacking`, `Reported`, the run to `"model"` or `"game"`, `Bake`, a stand-in
for a process as for the session); `core.py` (`HasGraph`, a written recipe among a set's inputs, a recipe
written since a pass makes the step stale); `runners.Assemble` is gone; `pipeline.py recipe <set> write`.
What changed from the design: a set's model that an `assemble` made is written by the run from that node's
report and not measured again in a session, so the numbers are the ones a set's build always told, no
second Blender starts, the whole is not judged against the set's size where it stands, and `session.py`
and `placing.py` are untouched, which keeps every Blender node of every recipe there is fresh.

Verified: `python -I test_pipeline.py`, 100 tests (two new: the yard's build and bake by its reckoned
recipe, a part built and baked anew, every node run with the bake's left waiting, the recipe written and
changed with a node between, each refusal). On a copy of Sands' `sand_officer` and its four parts
(`ghost-engine-workspace/combined-modelling/officer-copy`, 732 MB, Sands only read), with Blender itself:
`recipe sand_officer` tells nine nodes reckoned from its parts; `combine` ran `whole` in 3.6 s, `bands` in
18.8 s and `game` in 1.7 s; the bake's model is 19,332 triangles in a box of 1.2651 x 0.4381 x 1.55 m with
9,800, 828, 4,928 and 3,776 a part, the numbers `assemble.py` told of the same four models in Sands; the
build's model holds the head as its own graph now makes it (1,139,428 triangles, so 1,153,832 in all, over
the set's budget: the head's game mesh is M5's), the other three parts' triangles and the 14.9 mm of the
box as before; `whole`'s picture shows the officer whole. Not tried: the set's build and bake as steps of
the pipeline on that copy (its parts step is stale there, as it is in Sands), which the tests cover.

### S2 A part told to the editor

D38. `recipe <set> --json` tells a part node's object, title, look, steps and states, and whether it has
a recipe; `recipe <part> --json` is read for what is inside. To verify: the tests, and the JSON of the
Sand Officer's copy.

Built (2026-12-12). `combine.Told` and `PartTold`: a part's node carries `part` (`object`, `title`, `look`,
`steps` with each one's condition and gate, `next`, `recipe` when its build is a recipe of its own,
`built` and `baked` as the set's gate asks them, the part's own step passed, and `placed`); the answer
tells a set's `written`, `parts` (`of`, `built`, `baked`) and `game` as `model` is told. One model's answer
is as it was. Verified: the tests (the yard's two parts as told), and the copy's JSON in 0.46 s: four
parts, three built and baked, the head at its build with its own recipe named, model and game fresh.

### S3 The part's box, opened in place

D38. `EditorUIProjectSceneModellingGraph.cpp`: the box (look, dots, word), the chip, the part's graph
drawn inside from its own map, a move there written to the part's map, the card and its two buttons;
`show_modelling_panel`'s `group` and `groupOpen` take a part's node. To verify, in a window of its own on
a copy: the set's graph shut and open by `get_state` and a picture, an inner node moved and found in the
part's map, both buttons, no overlap.

Built (2026-12-12), with S4 in one commit. `EditorUIProjectSceneModellingGraph.cpp`: a part's `GraphBox`
(`isPart`, `dots`, `canOpen`, `isOpenPart`) and a node of an open part's recipe (`canvas`, `ownAt`); the
columns reckoned a map at a time (`columnsOf`: the set's own boxes, and each open part's among
themselves), laid from each map's own corner (`layColumns`), an open part's map put left of its box and
level with it when opened, under an open part's above it, and kept that far from the box
(`graphInnerOffsets`); a drag there reckoned on the part's map (`originOf`); the ground, the chip (open,
shut), the dots, the card's part lines and its buttons (`cardButtons`). `EditorUIProjectSceneModelling.cpp`:
the reading asks `--inside` for the nodes shown open and is asked again at once for an open part it
lacks; `show_modelling_panel`'s `group` takes a part's node whose build is a recipe, `graphCard` a node
inside it; `move_graph_node` writes a node inside a part to the part's own map (`ownerOf`), several at
once an object at a time. `combine.Told(thing, inside)` and `recipe --json --inside`. What changed from
the design: the part's box stays when it is open (its two models are the part's, not its recipe's), so
the inner nodes stand beside it and not in its place. Inside an open part a group is drawn shut, and
its place is given back only by its own id (auto with no node is the set's own).

Verified in a window of its own (`setgraph`, the worktree's build 1267, on the copy of `sand_officer`),
by `get_state` and pictures. Shut: nine boxes in three columns, the four parts each with its model, the
step it is at and twelve dots, only the head with `open`, no overlap, nothing cut. Opened by the
command: 38 boxes and 54 wires, the head's 29 on a ground of their own left of the parts' column,
`mouth_laid` marked the model and wired into the head's box, no overlap, nothing cut. A node of the
head moved by the command (`head/sheet` to 0, 400) and one dragged by the pointer (`head/base`, 64 by 40
points at scale 0.652: 96 and 64 units) are in `sand_officer_head/recipe-map.json` and nowhere else, no
other box moved; the head's box moved 96 down took its nodes 96 down, their own places as they were;
`places` and `head/smile` moved at once landed in the set's map and the head's; all given back, both
files empty. The head's card says its object, title, where it stands and what has not passed, and its
"its steps" button, pressed by the pointer, shows the head's own step map. `group: body` is refused
(its build is a script). Shut again: nine boxes. The head's own graph: 29 boxes, as before.

### S4 The set's step map without lanes

D38. The lanes and their wires leave `EditorUIProjectSceneModelling.cpp`; the build step's card lists the
parts' dots. README ("Sets", the panel), SCENES.md and the guide say so. To verify: a set's and a plain
object's step maps by `get_state` and a picture.

Built (2026-12-12), in S3's commit. The lanes, their wires, their room and `layout.lanes` are gone from
`DrawModellingStepMap`; the build's node adds "N of M parts built" to its word (the list's rows), and the
build's and the bake's cards list each part, a row of its steps' dots and the step it is at (the
detail's `part_rows`). SCENES.md, the tools' README, ghost-mcp.py and `show_modelling_panel`'s own words
say so. Verified in the same window: the Sand Officer's map is two rows of six, its build's node "stale -
3 of 4 parts built" and "graph", no `lanes` in `layout`; its build's card lists "3 of 4 parts built" and
four rows of dots; the head's own map as it was, "part of" the set.

### M3 The method knowledge and the recipe's gate

Waits behind G1 to G3 (D17).


- `methods.md` (D6), written from the trials.
- The step `recipe` (D4) in `core.STEPS` after `breakdown` (D40), the user's: it reads the parts breakdown and
  writes `recipe.json` and its table as text. An object past its parts before the step has it passed by
  history as one node, as `split` was added; the build reads the recipe. The editor's step list and map
  gain the card (the table as text, Approve and Fix as any step of the user's).
- To verify: tests for the step and its history; Sands' objects with the same next steps as before; in an
  editor of its own, the card shown, an approval kept with the user's words, an edit of the recipe turning
  the step and those after it stale; the head's table proposed from `methods.md` and passed by the user.

### M4 The build's map in the editor

G3 draws the map read only; M4 is what it leaves: a node run from its card, "Open in Blender", and, if
the user then wants it, building the graph there. As first written:

The build step's node opens a map of its own, nested as the others are (project-flow.md D15): the base,
each node with its method and whether it is fresh, each edge named for its operation and edge, the combined
model last. A node's card shows its part on the model stage, its script or file, its log, and Run when it
costs nothing (a paid node has none, modelling-pipeline.md D6). "Open in Blender" opens the combined
`.blend` in the system's Blender. Every action a command first (CLAUDE.md, "Conventions"), named and
planned with the user when M4 starts. To verify: in an editor of its own with Sands open, the commands'
answers against `pipeline.py recipe --json`, the map at 1280 x 720 and 2560 x 1440 with nothing shortened
or overlapping, a node run from its card.

### M5 The game's mesh

The last node of a recipe whose model is over its budget: the dense model brought to the budget with its
quads laid evenly (QuadriFlow held for the SDF body; Blender's collapse tore the NURBS head's smile into
teeth), unwrapped, and the dense model's relief baked into its normal map; the bake step is this node's.
Which features stay geometry at 5,000 triangles and which become the normal map's is decided with the user
when M5 starts. To verify: the head through build, measure, bake and review at its budget.

### M6 The reckoner

On the user's word, once the records hold enough features to found it on (twenty or thirty): a feature's
needs scored against each method from the records, the answer a proposed method with how sure it is,
shown in the recipe's table beside Claude's own proposal. Planned then, from what the records say.

## Acceptance

Of the graph (D13 to D17), before the rest:

- A recipe is nodes wired freely: one type used twice with other settings and other wires, a mesh that
  cuts in one place and guides in another, two ways of making one region side by side, each measured.
- A graph kept as a group is used as one node, in another model, with nothing copied.
- A project adds a type of its own by two files, and `pipeline.py types` lists it with its inputs and
  outputs.
- A value one node finds reaches another node's setting by a wire, and no tool writes into the recipe
  but `adopt`.
- A change to a node runs what is downstream of it and nothing else; the `.blend` is live from its first
  object to the model.
- The editor shows the graph as it is in the file.

Of the plan as first written:

- The Sand Officer's head rebuilds from its recipe by one command: a kept base and a parametric mouth
  taken out of it, its edge finished as the recipe says, passing the measure as the sculpted head does.
- A change to one node runs that node and what follows it, and nothing else.
- The combined `.blend` opens in Blender with the base, the cutter and the operations to be seen.
- The table the user passed is on record, each row with its why, and `methods.md` holds each method's
  evidence.
- Every object without a recipe reads, runs and approves as before.
- No rebuild spends money.

## Open

- D5 leaves what lies inside the outlines to the eye: a crease of 3.5 mm and a slot of 14.5 pass the
  measure alike. The records can tell the whole's numbers only.
- The live sculpt gave the head Meshy's slot on 2026-12-11 by rays (its step 22: three layings, a few
  bumps left on the lower lip). The first case is the same mouth made the combined way, to lay beside it.
- The `volume` edge lays the whole skin out again, so the base's sharp edges round with the cut's (0.9 mm
  at 1.3 mm on the head). Keeping the base's own points away from the seam and the grid's only near it
  would give `volume` the `band`'s exactness; not built.
- The `band` on a crisp cut is ragged up close ("Operations and edges"). A re-mesh of the band alone, or a
  bevel of the seam, would mend it; not built. For the mouth the choice is the user's on the board.
- A lay of several passes leaves beads on a slot's lips, which Sands' step 22 evened where the skin bends
  sharply. An evening of the lay's own (within its fade, where the skin bends past a limit) is not built.
- The fit turns by quarters and scales by height: a reference that leans, or one of a part and not of the
  whole object, is placed by hand in the `.blend` and adopted.
- A recipe's build is judged as any build is (M1): its triangles against the object's budget, its box
  against its size. The dense head is over any game budget until M5 makes its game mesh: how its build is
  judged until then (a budget of its own for the dense model, or the budget left to the bake) is M2's
  first question to the user.
- A part is a glTF, which holds triangles alone, so a recipe's stats cannot see quads or n-gons (M1). They
  matter for the game's mesh, which M5 makes; until then `ngons` reads 0 whatever a script modelled.
- A kept base is imported by Blender each time the parts are applied (M1 measures every part there): the
  head's 979 thousand triangles take 1.9 s. Five million were not tried.

- The session is re-run whole when one of its nodes is stale (D19): a late setting changed on the head
  costs the whole 17 s again. Each node's mesh kept in a fast file of its own, and read frozen when fresh,
  would spare that at the cost of a `.blend` that is live only from the change on; not built in G2.
- A `values` wire is checked when it arrives, not when it is written: what a node will answer is not
  known before it runs. A type could declare each key of a `values` output; not planned.
- `adopt` leaves a place inside a group and a place a node found where they are: the first would have to
  be written into the group's node as an input of it, the second has no written place to change.
- Regions (D13's "farklı bölgeleri için") are meshes so far: a solid a lay is kept within, a tool a
  boolean cuts by. A region painted on a mesh, or cut out of it, worked alone and joined back with its
  seam closed, is a type to plan when the head's pipeline asks for it.

## Log

- 2026-12-11: designed with the user in eight questions (D1 to D8), after reading modelling-pipeline.md
  and project-flow.md, the pipeline's code with the volume, relief and fit of branch
  `claude/redesign-main-character-ebd261`, and Sands' record of the head's trials with their scripts. One
  fact checked in a headless Blender 5.3: it has the SDF grid nodes D3's `volume` edge names, and the
  Boolean modifier's `EXACT` and `MANIFOLD` solvers. Nothing built, nothing spent.
- 2026-12-11: M1 built on the user's word ("Önce M1'e başla", over a prototype of the mouth's cut first),
  D9 to D12 standing as proposed. Four things of the design were settled in building it, each written into
  "The design" above: the records are a file of their own, `records.json`, since the build reads the
  recipe; a part's triangles, box and closedness are measured by the pipeline from the part, not told by
  its script; a changed node makes stale the nodes that read it, not every node after it; and what is
  bought is a reference's script, run by name with the spend flag and never by a build. Verified as M1
  says; nothing spent, the user's Blender on 9876 not used, Sands not written to.
- 2026-12-11: M2 a built on the user's word ("başla"). The first trial settled the `volume` edge: SDF Grid
  Fillet has no radius, so the rounding is reckoned through Field to Grid. The mouth was cut on a copy of
  the head with each edge and laid on a board beside step 22's slot and Meshy's; the measures are M2's
  "Verified". The budget question was not put before building: the scratch head was given a budget of two
  million, and the question stands in "Open". Nothing spent, the user's Blender not used, Sands not written
  to.
- 2026-12-11: M2 b built on the user's word ("Evet, başla"). Two things settled in building it: where a lay
  happens is said by a part (its own open rim, or a `guide` node it is kept `within`), so `guide` is a new
  operation; and a deep relief needs the skin laid out again between layings, so a lay may say `passes`
  with `voxel_mm`. Meshy's head, bought earlier for Sands' sculpt, was read from Sands as a file; nothing
  was bought.
- 2026-12-11: after M2 b the user turned the plan (D13): no product for now, the structure first, a free
  graph of in-out nodes; three questions settled its reach (D14: the build's inside, the measure a node),
  where it is built (D15: files, shown read only in the editor) and what a type is (D16: used many ways by
  its wires and settings, a pipeline itself a node, a project's own types). D18 to D20 were proposed with
  it. The design, G1 to G3 and the graph's acceptance were written in; M3, M5 and M6 wait (D17).
- 2026-12-11: G1 and G2 built on the user's word (the turn of D13: "in-out node'lar olarak çalışan ...
  bir yapı kuralım"). Settled in building them, each written into "The design": the engine's types live
  in `node_types/` and are read by `nodetypes.py`, since a module named `types` would hide Python's own; a
  type answers its mesh about its own origin and a `place` stands it, so no type has a `placed` output
  and `fit` answers a place, not a mesh; `measure` takes its sheet by a wire; a session always builds its
  Blender nodes live, a process's answer between two of them making two sessions; `adopt` writes a place
  only where a person wrote it. Sands' tank and sheet, and the two heads M2 used, were read as files;
  nothing was bought, the user's Blender on 9876 not used, Sands not written to.
- 2026-12-11: G3 built and verified by a session of its own on Opus 5.5 (the user's word: "g3. ama bunu alt
  oturumda opus 5.5 High ile yap"), in an editor window of its own (build 1262): the graph opened from the
  build step, `recipe --json` telling it whole, groups opened in place, a node's card with its log. A card
  read pointers into a copy of the reading and crashed its tab; fixed before verifying. D21 to D24 are that
  session's, proposed, and confirmed by the user on 2026-12-11 ("Evet, kalsın"). Its hook refused `.claude/`, so this text was written into
  the plan by the session that built G1 and G2, after checking the graph in a window of its own.
- 2026-12-12: G1 to G3 merged into master (`122e5561`) on the user's word, given in the G3 session, which
  then removed the branch and its worktree; the head's work goes on in a new worktree, `combined-head`.
  The user's "Evet, başla" began the head's pipeline; of the choices put to them they took the NURBS head
  as the base with the face by nodes, both mouths kept, the recipe on the engine's side (D25 to D27). The
  first graph on that base was built, run and measured, shown in an editor window of its own (build 1262)
  and in clay pictures; what it showed is under "The head's first graph". `measure` was let take a sheet
  with no floor and the object's hole setting. Nothing was bought, the user's Blender on 9876 not used,
  Sands read and not written.
- 2026-12-12: the user, shown the graph in the editor, asked for the window to stay open to watch the map
  change and for a node to show what it makes where that can be shown (D28). G4 built it on `combined-head`:
  the session renders a node's mesh, `recipe --json` tells each node's picture, the graph's box draws it.
  The first way (the mesh taken through the session's scene again) nearly doubled a run and was replaced
  the same day. The window `headgraph` is left open on the head's graph.
- 2026-12-12: asked which of the lay or the eyes' own chain goes first, the user set it aside ("şimdilik o
  dursun"), then said "merge, push": `combined-head` was merged into master by merge-all (`d82da8f4`, the
  editor counted at 1263, `52985624`) and pushed; its worktree was kept, since this session and its window
  work in it, and the branch deleted. The user then asked for the map to zoom (D29): G5, on a new branch
  in the same worktree, `combined-graph-zoom`; and then for the nodes to be moved as they wish (D30): G6,
  on the same branch; and then for the map not to be cut, the nodes on a grid and of one width (D31): G7;
  and then for the grid to zoom with the map and the map to be moved until it leaves (D32): G8. On the
  user's "Merge, push" the branch was merged into master by merge-all (580920dd, count 25b72d0d, version
  1264) and pushed. The user then showed the map still ending at a line above the legend (D33): G9, on a
  new branch in the same worktree, `combined-graph-edges`, merged and pushed on the user's "Merge, push"
  (8109d669, count eb97253f, version 1265). The user then asked for the zoom's buttons at the bottom
  right and the parent's in the path bar (D34): G10, on `combined-graph-bar`; then, one after another,
  for tidy and the legend at the bottom right too and the heading's title and count gone (D34, G10), and
  for nodes to be chosen by a rectangle and moved together (D35): G11, on the same branch; and for the
  nodes' heights to be whole cells of the grid (D36): G12. On the user's "Merge, push" the branch was merged into master by merge-all (93f9d811, count
  fafbd658, version 1266) and pushed. The user then asked, of the set `sand_officer` and its four lanes,
  for the parts to stand inside the build's node (D37): passed on by the session that started this one,
  and designed here by question and answer (a real recipe; a part's other steps as dots, its card leading
  to its steps: D38), with what follows proposed (D39) and S1 to S4 planned on `combined-set-graph`. The
  user then chose the bake as a node of the graph and the parts' summary as a count on the build's node
  with the dots in its card, and said to start from S1: built and verified the same day. S2 (the parts
  told on their nodes), S3 (the part's box, opened in place) and S4 (the step map without lanes)
  followed the same day, verified in a window of this session's own on a copy of the Sand Officer; not
  merged.
- 2026-12-12, on `claude/node-parts-build-structure-6fed71`: the user asked whether the parts node should go
  inside the build's as the set's parts had (D37); told it is the breakdown, a gate of its own, they chose to
  rename it (D40). `core.STEPS`, the file's key, `core.Renamed` for older object.json files and `StepName` for
  the command line; the editor's step list, its row break and the step card's text; tests (113, one new for an
  older object.json) pass; checked on Sands' objects and in an editor of this session's own.
- 2026-12-13, on `claude/node-parts-build-structure-6fed71` again (the rename merged, bd774ed): the user asked
  for the breakdown inside the build's node; offered as a drawing alone, they said "Evet, al" (D41). The
  step map's eleven nodes, the build's node and card holding the breakdown, the graph's first box and its
  card over the graph, `recipe --json`'s row for it and `recipe.BREAKDOWN` refused as a node's id; tests
  (113, three of them told of the new row and one more refusal) pass. Checked in this worktree's own editor
  (1273) on a copy of the Sand Officer: eleven nodes, the build's saying "breakdown stale - 0 of 4 parts
  built", the breakdown's card beside it and inside the build's card; in the set's graph its box over the
  first column, none overlapping (a box put first in the column had moved the hand-placed ones, so it
  stands outside the columns), a click on it opening its card over the graph, Escape shutting the card
  and keeping the graph, a click on a part's box swapping the cards, and its Approve reaching the pipeline
  as the breakdown's press (refused there for the set's sheet drafts, left out of the copy).
- 2026-12-13: D42, on `claude/tab-marks-off`: a set's part is entered from the set's graph, by its box's `enter` or its double click. Verified in the worktree's editor (1274) on the Sand Officer copied in: the chips drawn on the four parts' boxes, head's `enter` clicked into its own graph (the path naming it; this copy's head recipe names a node type its pipeline lacks, so its graph says so), Escape back to the set's graph, body's double click into its step map, Escape back to the set's graph at the zoom (1.3) and place it was left at, and `leave` and `enter` on a non-part refused with why.
- 2026-12-13: D43, on `claude/step-map-graph`: the step map drawn as the build's graph. In the tools
  `core.py` names `{object}/steps-map.json` (`steps_map`), `combine.StepsGraph` tells each step's files
  read and made, `detail` gives it as `steps_graph`, and `recipe <obj> move --steps` moves its boxes
  (`test_the_step_map_is_told_as_a_graph_and_its_boxes_are_moved`; 114 tests pass). Verified in the
  worktree's editor (1274) on the Sand Officer copied in: eleven boxes and sixteen wires, no overlap,
  the look, ideas, split, sheet and measure pictures in their boxes, measure red and build amber with
  "step, its breakdown"; measure's click opened its card beside it and Escape shut it; bake dragged
  down 400 units was written to `steps-map.json` and `tidy` (`move_graph_node {"auto": true}`) put it
  back and removed the file; the build's `graph` chip opened the recipe's graph and Escape came back;
  the wheel zoomed it to 244 %. The first build's tab fell when the map was shown: the steps were
  pointed at inside a copy `value()` made, and an unread detail was read as an object.
- 2026-12-13: D44, on `claude/step-map-graph`: the graph card's Esc and a part's "its steps" and "its graph"
  taken off. Verified in the worktree's editor (1274): eyes' card in the Sand Officer's graph drawn with its
  head alone and its lines under it, and Escape shut it (`layout.graph.card` empty after).
- 2026-12-13: D45, on `claude/step-map-graph`: the objects' map drawn as the build's graph. In the tools
  `spaces.py` keeps the boxes' places in the objects folder's `objects-map.json` (`MoveOnObjectsMap`), `list --json`
  tells them as `map`, and `pipeline.py objects-map` moves them (`test_the_objects_map_keeps_its_boxes_places`;
  115 tests pass). Verified in the worktree's editor (1274) on the Sand Officer node: three object boxes (the set
  red with its look and 4 parts, the two trials amber), + New and Assets, three dashed wires into `on your yes`,
  no overlap; Assets dragged and written to `objects-map.json`, `tidy` gave it back and removed the file; + New's
  click opened the form beside its box; the set's click opened its own map and Escape came back. Clicks sent
  while the project's map was in front went to it: `open_node modelling:<id>` first.
- 2026-12-13: D46, on `claude/step-map-graph`: the objects' map drawn with no card on the project map's
  ground. Verified in the worktree's editor (1274) by pictures of the two maps: the same ground colour
  (33, 31, 30), dots 22 points apart and as bright at their peak (141 against 141, the RGB summed).
- 2026-12-13: D43 to D46 merged into master (7094a0d), built at 1274 and pushed. D47, on
  `claude/objects-ground-under-bar`: the objects' map's ground and dots under the top bar, its card and crumb
  left unfilled there. Verified in the worktree's editor (1274) by pictures: the dots seen inside the bar's
  card over the objects' map, the step map's bar unchanged; the crumb's map button still took the tab back
  to the project's map (`show_flow (button)` in the log).
- 2026-12-13: D48, on `claude/objects-ground-under-bar`: the objects' map laid on a cell of 22 points and
  wired only where a model is placed. Verified in the worktree's editor (1274) on the Sand Officer node,
  with nothing placed: no wire and no legend, Assets alone in the right column with its `placed` input;
  at 244 % (scale 3.05, dots 67.1 points apart) the boxes 17 cells wide and 7, 4, 4 and 3 high
  (1141 by 470, 268 and 201 points), the two columns 20 cells apart, Assets' edge on a column of dots.
- 2026-12-13: D47 and D48 merged into master (4192907). D49, on `claude/build-popup-compiles`: the bar's
  card solid again over the objects' map. Verified in the worktree's editor (1274) by a picture: the card
  one colour, the dots around it and under the map.
- 2026-12-13: D47 to D49 and the build popup's D5 merged into master (4192907, 4bb3941). D50, on
  `claude/cards-without-esc`: verified in the worktree's editor (1274) by pictures of bake's card and the
  new object's form, neither with Esc; Escape shut each (`cardOpen` false, `form` none after it).
- 2026-12-13: D51 on the same branch: place's card for the Sand Officer pictured on its first frame
  (the stage empty, no game ground) and a moment later (the set's parts on the grey stage).
- 2026-12-13: D52 on the same branch: the objects' map at 160 % moved up until the Sand Officer's
  box crossed the bar, pictured: its border and text show above and beside the bar's card.
- 2026-12-13: D53 and D54 on `claude/step-map-like-objects`, verified in the worktree's editor (1275) on a
  copy of the Sand Officer's project: the step map pictured with no card, the map's dots and the bar's
  card floating on them; the project's map pictured with the bar's card over its dots, holding its glyph
  and title, the heading under it.
- 2026-12-13: D55 on `claude/graph-path-node-name`, verified in the worktree's editor (1277) on the copy
  of the Sand Officer's project: with the build graph shown, `flow.bar.name` read "Sand Officer / the Sand
  Officer / build", its buttons `map`, `modelling` and `object`, and the picture's path ended in build.
- 2026-12-13: D56 on `claude/bar-band-by-screen`, verified in the worktree's editor (1277) on the copy of
  the Sand Officer's project: entering the object from the objects' map pictured 24 times in 1.5 s; the
  three frames reading its steps and every one after showed the map's ground, (33, 31, 30), left of the
  bar's card and under it, and the card its own grey, (40, 38, 37).
- 2026-12-13: D57 on `claude/build-box-double-click`, verified in the worktree's editor (1278) on the copy
  of the Sand Officer's project: the step map's build box drawn with no chip and `opensGraph` true; one
  click opened the build's card (`cardOpen`, `chosenStep` build); two presses 60 ms apart by `/input`
  showed the graph (`level` graph, card shut, the path ending in build).
- 2026-12-13: D58 on `claude/build-box-double-click`, verified in the worktree's editor (1278) on the copy
  of the Sand Officer's project: the build's graph drawn on the ground with no card, the pixels left of
  the bar and under it the ground's (33, 31, 30), the bar's card (40, 38, 37); its boxes placed on the
  16 grid touched once snapped to 22 (one overlap), and `move_graph_node {"auto": true}` laid them out
  with none.
- 2026-12-13: D59 on `claude/friendly-gauss-41bbd9`. Verified in the worktree's editor (1278) on a copy
  of the Sand Officer's project: the eyes entered from the set's graph read "Sand Officer / the Sand
  Officer / build / the Sand Officer's eyes" (pictured); a click on that build went back to the set's
  graph, and so did one with the eyes chosen without entering.
- 2026-12-13: D60 on `claude/parts-without-open`. Verified in the worktree's editor (1283) on a copy
  of the Sand Officer's project: the set's graph pictured with each part's box carrying only
  `enter`, the head's too (`recipe` true, no `open` in `layout.graph`); `show_modelling_panel
  {"group": "head"}` refused, saying to enter it; `{"enter": "head"}` entered the head and read
  its own graph (which that copy's tools could not read: its `nurbs_head` type is Sands' own).
- 2026-12-13: D61 on `claude/enter-without-flicker`. Verified in the worktree's editor (1283) on
  the Sand Officer: screenshots taken back to back as `enter` ran for head (its graph) and body (its
  steps) showed the path whole from the first changed frame to the last, where before it went
  through `Sand Officer / sand_officer_head` first, and the map in one reading state.
- 2026-12-13: D62 on `claude/enter-by-double-click`.
- 2026-12-13: D63 on `claude/ports-on-half-cells`. Verified in the worktree's editor (1287) on the
  Sand Officer by `layout.graph`'s ports: on the step map at 45 % and 100 % (31 ports), the build graph
  (22) and the objects' map (4), every port at n + 0.5 cells below its box's top; a picture of the
  step map at 100 % enlarged shows brief's two ends halfway between two rows of points.
- 2026-12-13: D64 (written D62 on its branch) on `claude/place-without-scene`. The pipeline's tests passed (115). Verified in the
  worktree's editor (1287) on a copy of the Sand Officer's project: the body's place card shows Run
  place, Approve and Fix with a note (`layout.cardShown`'s buttons), no "Place it in the scene"
  (pictured).
- 2026-12-14: D65 on `claude/objects-map-without-assets`: the objects' map's Assets box, its
  column, its wires, its click and each object's `model` output taken out. Verified in the worktree's
  editor (1293) on a test project with two new objects: the map pictured with their boxes and + New
  only, `layout.graph` three boxes and no wire.
- 2026-12-14: D66 on `claude/stage-without-card`: the stage laid over the map drawn alone across
  the page, the step's card not drawn. Verified in the worktree's editor (1295) on a test object with
  a cube as its bake: laid over, the page pictured with the model, its file and Back only, `layout`
  saying the stage 1272 points wide and the card none; a click on Back gave the card back with the
  stage at its top.
- 2026-12-14: D67 on the same branch: no Back on the stage laid over. Verified in the worktree's
  editor (1295) on the same cube: laid over, the page pictured with the model and its file only,
  `layout.stageButton` none; Escape gave the card back, its stage with "Over the map".
- 2026-12-14: D68 on `vigilant-lederberg-0b08ea`: an objects' map's boxes 8 cells wide in every map.
  Verified in the worktree's editor (1302) on Sands: the Modelling map's 13 boxes and the Sand
  Officer map's 2 all 8 cells, no overlap and no text cut; a title of 47 letters was shortened, its
  box still 8.
- 2026-12-14: D69 on the same branch name: a step map's boxes 10 cells wide in every object. Verified
  in the worktree's editor on Sands: the step maps of all 24 objects measured before and after, 11
  boxes each, 10 cells in both, no text cut.
- 2026-12-14: D70 on the same branch name: a build's graph's boxes 7 cells wide in every graph, and the
  reckoning of a map's widest box gone. Verified in the worktree's editor (1305) on Sands: the Field
  Office campus's and the Sand Officer's graphs and the head's kept recipe (30 boxes, put back in its
  place for the test) 7 cells before and after, no text cut, at zoom 0.4, 1 and 2.5; two names of that
  recipe made long were cut, their boxes still 7, the whole name on the card. The 24 step maps as they
  were. Not tried: a graph with a group in it, since no recipe has one.
