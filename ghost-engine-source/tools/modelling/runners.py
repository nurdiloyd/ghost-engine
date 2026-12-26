"""The tools each step runs (modelling-pipeline.md; made in Sands, its plan D244, G82), handed to core.Object.Run.
The build of an object with a recipe.json is combine.py's (combined-modelling.md).

Each runner takes the object and its options and answers the numbers the step keeps; what it writes are the
step's outputs (core.STEPS).  A drawing costs money (the project's drawing tool, modelling.json's "draw": Sands'
is Gemini's Nano Banana), so what
draws (the look's ideas, the views, a close-up) refuses without spend=True; dry_run prints the commands and runs
nothing.  Every run's output goes to a log in the object's drafts, {drafts}/logs/<step>-<run>.log.
"""
import json
import os
import shutil
import subprocess
import sys
import time

import project
from core import Object, PipelineError

IDEA_SIZE, IDEA_ASPECT = "1K", "1:1"          # each candidate look: cheap, many (G82 i); the picked one is the look
IDEAS_AT_ONCE = 4
SHEET_SIZE, SHEET_ASPECT = "4K", "16:9"      # the overall sheet, drawn whole at 4K, kept in git at half
CLOSEUP_SIZE = "1K"                           # each close-up, drawn from its own cut and kept in git at 1024:
                                              # 2K was only ever in the drafts (the user, for the cost, 2026-12-04)
CLOSEUP_KEPT = 1024
CELL, GAP, BACKGROUND = 900, 20, (226, 226, 226)


def Blender(root=None):
    return project.Blender(root)


def DrawTool(thing):
    """The project's drawing tool (modelling.json's "draw"): generate or edit, --prompt-file, --out, --size."""
    tool = project.PathIn(thing.root, project.Settings(thing.root)["draw"])
    if not os.path.isfile(tool):
        raise PipelineError("no drawing tool at {0}: modelling.json's \"draw\" names it".format(tool))
    return tool


def LogPath(thing, step):
    folder = thing.PathOf("logs")
    os.makedirs(folder, exist_ok=True)
    return os.path.join(folder, "{0}-{1:02d}.log".format(step, thing.StateOf(step)["runs"]))


def Call(thing, step, command, dry_run=False, check=True):
    shown = " ".join('"{0}"'.format(part) if " " in part else part for part in command)
    if dry_run:
        print("would run: " + shown)
        return 0
    log = LogPath(thing, step)
    started = time.time()
    with open(log, "a", encoding="utf-8", newline="\n") as file:
        file.write("$ " + shown + "\n")
        file.flush()
        done = subprocess.run(command, cwd=thing.root, stdout=file, stderr=subprocess.STDOUT)
        file.write("\n[exit {0} after {1:.1f} s]\n".format(done.returncode, time.time() - started))
    if check and done.returncode != 0:
        with open(log, encoding="utf-8", errors="replace") as file:
            tail = file.read()[-1500:]
        raise PipelineError("{0} failed (exit {1}); its log {2}:\n{3}".format(step, done.returncode, log, tail))
    return done.returncode


def NextDraft(folder, stem, extension=".jpg"):
    os.makedirs(folder, exist_ok=True)
    number = 1
    while os.path.exists(os.path.join(folder, "{0}-{1:02d}{2}".format(stem, number, extension))):
        number += 1
    return os.path.join(folder, "{0}-{1:02d}{2}".format(stem, number, extension))


def NeedsSpend(step, spend, dry_run):
    if not spend and not dry_run:
        raise PipelineError("{0} draws with Nano Banana, which costs money: run it again with --spend once the "
                            "user has allowed it".format(step))


def Draw(thing, step, image, prompt, out, size, aspect, dry_run):
    command = [sys.executable, "-I", DrawTool(thing), "edit",
               "--image", image, "--prompt-file", prompt, "--out", out, "--size", size, "--aspect", aspect]
    Call(thing, step, command, dry_run)


def SaveScaled(source, target, longest=None, half=False):
    from PIL import Image
    picture = Image.open(source).convert("RGB")
    if half:
        picture = picture.resize((picture.width // 2, picture.height // 2), Image.LANCZOS)
    elif longest and max(picture.size) > longest:
        scale = longest / max(picture.size)
        picture = picture.resize((round(picture.width * scale), round(picture.height * scale)), Image.LANCZOS)
    os.makedirs(os.path.dirname(target), exist_ok=True)
    picture.save(target, quality=92)
    return picture.size


def CopyRecord(source, target):
    if os.path.exists(source + ".prompt.txt"):
        shutil.copyfile(source + ".prompt.txt", target + ".prompt.txt")


# ---- brief: written, or not yet
def Brief(thing, dry_run=False, **unused):
    """Which of the brief's headings nothing is written under yet (core.Unanswered)."""
    return {"unanswered": thing.Unanswered()}


# ---- look: candidate looks from the brief, drawn at 1K, laid as one gallery; the user picks one
def Ideas(thing, spend=False, dry_run=False, count=None, source=None, **unused):
    """Draw count new ideas (four unless asked) from prompts/ideas.txt, numbered after those drawn before; with
    source (an idea's name) each is an edit of that idea, the prompt saying what to change."""
    NeedsSpend("look", spend, dry_run)
    count = int(count or IDEAS_AT_ONCE)
    folder = thing.PathOf("ideas_folder")
    prompt = thing.PathOf("ideas_prompt")
    if not os.path.exists(prompt):
        raise PipelineError("the look needs its prompt: {0} (pipeline.py prompt {1} look)".format(
            thing.FileOf("ideas_prompt"), thing.name))
    picture = None
    if source:
        picture = os.path.join(folder, source + ".jpg")
        if not os.path.exists(picture):
            raise PipelineError("no idea {0} to draw from".format(source))
    existing = thing.Ideas()
    number = int(existing[-1].split("-")[1]) + 1 if existing else 1
    drawn = []
    for index in range(count):
        out = os.path.join(folder, "idea-{0:02d}.jpg".format(number + index))
        command = [sys.executable, "-I", DrawTool(thing),
                   "edit" if picture else "generate"] + (["--image", picture] if picture else []) + \
                  ["--prompt-file", prompt, "--out", out, "--size", IDEA_SIZE, "--aspect", IDEA_ASPECT]
        if not dry_run:
            os.makedirs(folder, exist_ok=True)
        Call(thing, "look", command, dry_run)
        drawn.append(os.path.basename(out)[:-4])
    if dry_run:
        return {}
    LayIdeas(thing)
    return {"drawn": drawn, "ideas": len(thing.Ideas()), "from": source}


def LayIdeas(thing):
    """Every idea drawn so far, four to a row, each named under it, as the gallery the user picks from."""
    from PIL import Image, ImageDraw
    names = thing.Ideas()
    columns = min(4, max(1, len(names)))
    rows = -(-len(names) // columns)
    cell, label = 512, 40
    laid = Image.new("RGB", (columns * cell + (columns + 1) * GAP, rows * (cell + label) + (rows + 1) * GAP), BACKGROUND)
    pen = ImageDraw.Draw(laid)
    for index, name in enumerate(names):
        picture = Image.open(os.path.join(thing.PathOf("ideas_folder"), name + ".jpg")).convert("RGB")
        picture.thumbnail((cell, cell), Image.LANCZOS)
        column, row = index % columns, index // columns
        x = GAP + column * (cell + GAP)
        y = GAP + row * (cell + label + GAP)
        laid.paste(picture, (x + (cell - picture.width) // 2, y + (cell - picture.height) // 2))
        pen.text((x + 8, y + cell + 10), name, fill=(40, 40, 40))
    laid.save(thing.PathOf("ideas"), quality=90)


def Look(thing, dry_run=False, **options):
    """Candidate looks drawn for the user to pick from; a part's look is its cut of the set's, or its own picture."""
    if thing.data.get("parent") and thing.data.get("look_source"):
        return OwnLook(thing, dry_run)
    if thing.data.get("parent") and thing.data.get("cut"):
        return CutLook(thing, dry_run)
    return Ideas(thing, dry_run=dry_run, **options)


def OwnLook(thing, dry_run=False):
    """A part's look of its own (G82 k e): the picture the user approved for it, copied as its look."""
    source = thing.PathOf("look_source")
    if dry_run:
        print("would copy {0} to {1}".format(thing.FileOf("look_source"), thing.FileOf("look")))
        return {}
    os.makedirs(os.path.dirname(thing.PathOf("look")), exist_ok=True)
    shutil.copyfile(source, thing.PathOf("look"))
    CopyRecord(source, thing.PathOf("look"))
    from PIL import Image
    with Image.open(source) as picture:
        return {"set": thing.data["parent"], "source": thing.data["look_source"], "size": list(picture.size)}


def CutLook(thing, dry_run=False):
    """A part's look (G82 k): its cut of the set's look, kept at the set's pixels."""
    from core import CheckCut
    source = thing.PathOf("set_look")
    cut = CheckCut(thing.data.get("cut"), source)
    if dry_run:
        print("would cut {0} of {1} to {2}".format(cut, thing.FileOf("set_look"), thing.FileOf("look")))
        return {}
    from PIL import Image
    with Image.open(source) as opened:
        picture = opened.convert("RGB")
    os.makedirs(os.path.dirname(thing.PathOf("look")), exist_ok=True)
    picture.crop(tuple(cut)).save(thing.PathOf("look"), quality=95)
    return {"set": thing.data["parent"], "cut": cut, "set_size": list(picture.size),
            "size": [cut[2] - cut[0], cut[3] - cut[1]]}


# ---- views: the look from each side, one draw of it at 4K, each view cut out of it
def SheetLayout(prompt_path):
    """How a sheet drawn from this prompt lays its views (review-sheet.py's LAYOUTS, modelling-pipeline.md D11):
    eight in four columns when it asks for the bottom plan (templates/sheet.txt since 2026-12-20), else six in
    three, as every prompt written before asked."""
    with open(prompt_path, encoding="utf-8") as file:
        return "4x2" if "bottom plan view" in file.read() else "3x2"


def Views(thing, spend=False, dry_run=False, **unused):
    NeedsSpend("views", spend, dry_run)
    draft = NextDraft(os.path.dirname(thing.PathOf("sheet_full")), "turn")
    Draw(thing, "views", thing.PathOf("look"), thing.PathOf("sheet_prompt"), draft, SHEET_SIZE, SHEET_ASPECT, dry_run)
    if dry_run:
        return {}
    # They are read in the layout their prompt asked for, by every reader after it (sheetviews.ReadAs).
    thing.data["sheet_layout"] = SheetLayout(thing.PathOf("sheet_prompt"))
    shutil.copyfile(draft, thing.PathOf("sheet_full"))
    kept = SaveScaled(draft, thing.PathOf("sheet"), half=True)
    CopyRecord(draft, thing.PathOf("sheet"))
    return {"draft": os.path.basename(draft), "kept": list(kept), "layout": thing.data["sheet_layout"],
            "views": CutViews(thing), "views_agree": ViewsAgree(thing)}


def CutViews(thing):
    """Each view cut out of the sheet as a picture of its own, {images}/views/<view>.jpg: their names."""
    import sheetviews
    from PIL import Image
    sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
    folder = thing.PathOf("views")
    try:
        boxes, _ = sheetviews.SheetViews(sheet, thing.data.get("hidden_views", []), thing.data.get("sheet_layout"))
    except SystemExit as error:
        print("the views could not be told apart: {0}".format(error))
        return []
    os.makedirs(folder, exist_ok=True)
    cut = []
    for view, box in zip(sheetviews.ViewsOf(boxes), boxes):
        if box is None:
            continue
        margin = max(8, round(0.04 * max(box[2] - box[0], box[3] - box[1])))
        area = (max(0, box[0] - margin), max(0, box[1] - margin),
                min(sheet.width, box[2] + margin), min(sheet.height, box[3] + margin))
        picture = sheet.crop(area)
        picture.thumbnail((CLOSEUP_KEPT, CLOSEUP_KEPT), Image.LANCZOS)
        picture.save(os.path.join(folder, view + ".jpg"), quality=92)
        cut.append(view)
    return cut


def ViewsAgree(thing):
    """The sizes the sheet's orthographic views must share, held against one another (sheetviews.Agreement,
    modelling-pipeline.md D13), for nothing, told with the sheet before it is checked.  A sheet whose
    views cannot be read is told so: the drawing is paid for and kept whatever the check makes of it."""
    import sheetviews
    from PIL import Image
    try:
        sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
        found = sheetviews.Calibrate(sheet, thing.data["size"], **sheetviews.ReadAs(thing.data))
    except (SystemExit, ValueError, IndexError) as error:
        return {"error": str(error) or type(error).__name__, "problems": []}
    return sheetviews.Agreement(found, thing.data["size"])


# ---- a close-up of a part the views do not say, asked for when the build or the review needs one: each panel an
# edit of its own cut of the views, then laid as one sheet (pipeline.py closeup)
def ReadSpec(thing):
    with open(thing.PathOf("closeups_spec"), encoding="utf-8") as file:
        spec = json.load(file)
    if not spec.get("panels"):
        raise PipelineError(thing.FileOf("closeups_spec") + " lists no panels")
    for panel in spec["panels"]:
        for key in ("id", "cut", "prompt"):
            if key not in panel:
                raise PipelineError("a panel of {0} has no '{1}'".format(thing.FileOf("closeups_spec"), key))
    return spec


def Closeups(thing, spend=False, dry_run=False, only=None):
    from PIL import Image
    spec = ReadSpec(thing)
    panels = spec["panels"]
    wanted = set(only) if only else None
    unknown = (wanted or set()) - {panel["id"] for panel in panels}
    if unknown:
        raise PipelineError("no panel " + ", ".join(sorted(unknown)))
    images = os.path.dirname(thing.PathOf("closeups_spec"))
    drafts = os.path.join(os.path.dirname(thing.PathOf("sheet_full")), "cuts")
    object_folder = os.path.dirname(thing.PathOf("script"))
    sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
    drawn = []
    for panel in panels:
        kept = os.path.join(images, panel["id"] + ".jpg")
        if wanted is None and os.path.exists(kept) or wanted is not None and panel["id"] not in wanted:
            continue
        NeedsSpend("a close-up", spend, dry_run)
        cut = os.path.join(images, "cut-" + panel["id"] + ".jpg")
        x0, y0, x1, y1 = panel["cut"]
        if not dry_run:
            sheet.crop((x0, y0, x1, y1)).save(cut, quality=95)
        draft = NextDraft(drafts, panel["id"])
        prompt = os.path.join(object_folder, *panel["prompt"].split("/"))
        if not os.path.exists(prompt):
            raise PipelineError("panel {0}: its prompt {1} is missing".format(panel["id"], prompt))
        Draw(thing, "views", cut, prompt, draft, CLOSEUP_SIZE, panel.get("aspect", "1:1"), dry_run)
        if not dry_run:
            SaveScaled(draft, kept, longest=CLOSEUP_KEPT)
            CopyRecord(draft, kept)
        drawn.append(panel["id"])
    if dry_run:
        return {}
    missing = [panel["id"] for panel in panels if not os.path.exists(os.path.join(images, panel["id"] + ".jpg"))]
    if missing:
        raise PipelineError("no picture yet for panel " + ", ".join(missing))
    LayCloseups(thing, spec)
    return {"panels": len(panels), "drawn": drawn}


def LayCloseups(thing, spec):
    """The panels in the spec's grid, in its order, each fitted in a square cell."""
    from PIL import Image
    panels = spec["panels"]
    columns = spec.get("grid", [4, 2])[0]
    rows = -(-len(panels) // columns)
    images = os.path.dirname(thing.PathOf("closeups_spec"))
    laid = Image.new("RGB", (columns * CELL + (columns + 1) * GAP, rows * CELL + (rows + 1) * GAP), BACKGROUND)
    for index, panel in enumerate(panels):
        picture = Image.open(os.path.join(images, panel["id"] + ".jpg")).convert("RGB")
        scale = CELL / max(picture.size)
        picture = picture.resize((round(picture.width * scale), round(picture.height * scale)), Image.LANCZOS)
        column, row = index % columns, index // columns
        x = GAP + column * (CELL + GAP) + (CELL - picture.width) // 2
        y = GAP + row * (CELL + GAP) + (CELL - picture.height) // 2
        laid.paste(picture, (x, y))
    laid.save(thing.PathOf("closeups"), quality=92)


# ---- build, assemble and game: the object's build script in Blender, or its graph
def RunScript(thing, step, out_key, stats_key, model_key, bake, dry_run, budget=None, joints=None):
    """The build script run into out_key.  With a budget (the game's model, when object.json asks for
    one) it is told --budget N and makes the model the game draws of about so many triangles, its maps baked from the
    full model; without one (the build) it makes the full model.  With joints (a set's part) it is told --match <the set's
    joints as a JSON file> and builds the part to them where its drawing differs."""
    out = thing.PathOf(out_key)
    stats = thing.PathOf(stats_key)
    command = [Blender(thing.root), "-b", "--factory-startup", "-t", "4", "--python", thing.PathOf("script"), "--",
               "--out", out]
    if budget is not None:
        command += ["--budget", str(int(budget))]
    if joints is not None:
        command += ["--match", joints]
    if bake:
        command += ["--size", str(thing.data["texture"])]
    else:
        command += ["--nobake"]
    if dry_run:
        Call(thing, step, command, dry_run=True)
        return {}
    os.makedirs(out, exist_ok=True)
    for key in (stats_key, model_key):
        if os.path.exists(thing.PathOf(key)):
            os.remove(thing.PathOf(key))
    # The script refuses its own numbers by its exit code after writing them: the numbers are judged here.
    code = Call(thing, step, command, check=False)
    if not os.path.exists(stats):
        raise PipelineError("{0}: the script wrote no {1} (exit {2}); its log {3}".format(
            step, thing.FileOf(stats_key), code, LogPath(thing, step)))
    with open(stats, encoding="utf-8") as file:
        numbers = json.load(file)
    numbers["exit"] = code
    if bake:
        numbers["missing"] = [name for name in ("color", "normal", "orm")
                              if not os.path.exists(os.path.join(out, "{0}_{1}.png".format(thing.data["asset"], name)))]
        held = Materials(thing, model_key)
        if held is not None:
            numbers["materials"] = held
    return numbers


def Materials(thing, model_key):
    """A baked model's materials against the project's library (materials.py, materials.md M1), None when the
    project keeps none or the model was not written."""
    import materials
    path = project.MaterialsPath(thing.root)
    if not path or not os.path.exists(thing.PathOf(model_key)):
        return None
    try:
        return materials.Check(thing.PathOf(model_key), materials.Library(path))
    except materials.LibraryError as error:
        return {"library": None, "read": {}, "problems": [str(error)]}


def JointsOf(thing, dry_run=False):
    """The part's set's joints written where its build script reads them, or None when it has none to meet."""
    if not thing.HasJoints() or thing.HasRecipe() or thing.data.get("joined"):
        return None
    return WriteJoints(thing, dry_run)


def Build(thing, dry_run=False, **unused):
    if thing.HasRecipe():
        # A recipe's build is its graph run to its model (combined-modelling.md D1, D13), and spends nothing
        # whatever the run was allowed (D9).
        import combine
        numbers = combine.Build(thing, dry_run=dry_run)
    else:
        numbers = RunScript(thing, "build", "build_folder", "build_stats", "build_model", True, dry_run,
                            joints=JointsOf(thing, dry_run))
    if thing.data.get("kind") == "vehicle" and not dry_run and os.path.exists(thing.PathOf("build_model")):
        numbers["clearance"] = Clearance(thing)
    return numbers


def Assemble(thing, dry_run=False, **unused):
    """A set's parts' models put together by its graph where its assembly says (combined-modelling.md D37), and held
    against one another there."""
    import combine
    numbers = combine.Build(thing, dry_run=dry_run)
    if dry_run or not os.path.exists(thing.PathOf("build_model")):
        return numbers
    os.makedirs(thing.PathOf("check"), exist_ok=True)
    numbers["fit"] = Fit(thing)
    return numbers


def Clearance(thing):
    """A vehicle's wheels against the rest of it, at rest and steered to its lock (clearance.py): no view
    of the sheet shows a wheel sunk into the body (Sands' Sand Kart, G85 b)."""
    answer = os.path.join(thing.PathOf("check"), "clearance.json")
    os.makedirs(thing.PathOf("check"), exist_ok=True)
    if os.path.exists(answer):
        os.remove(answer)
    Call(thing, "build", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                          project.Tool("clearance.py"), "--", thing.PathOf("build_model"), answer,
                          json.dumps(thing.data.get("wheels", {}))])
    with open(answer, encoding="utf-8") as file:
        found = json.load(file)
    return {"lock_degrees": found["lock_degrees"], "steered": found["steered"], "problems": found["problems"]}


def Fit(thing):
    """A set's parts against one another where its assembly puts them (fit.py): no view of the sheet shows a
    part sunk into another (Sands' Sand Officer's vest, 52 mm into the body).  Every pair is
    told; the pairs object.json's "fit" names are judged."""
    answer = os.path.join(thing.PathOf("check"), "fit.json")
    if os.path.exists(answer):
        os.remove(answer)
    Call(thing, "assemble", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                             project.Tool("fit.py"), "--", thing.PathOf("build_model"), answer,
                             json.dumps(thing.data.get("fit", {}))])
    with open(answer, encoding="utf-8") as file:
        return json.load(file)


def Game(thing, dry_run=False, **unused):
    """The model the game draws, once the user has passed the model at full detail: that model as it is, or, when
    object.json's "budget" says how many triangles its agent wants, its build script run again for them, its maps
    baked from the full model.  The two are laid side by side (game_review) for the check.  A set's is its parts',
    and nothing is run.  A recipe's is its build, taken as it is."""
    if thing.IsSet():
        if dry_run:
            print("would pass on its parts' game: " + ", ".join(thing.Parts()))
            return {}
        return {"parts": thing.Parts()}
    if thing.HasRecipe() or not thing.data.get("budget"):
        if dry_run:
            print("would take {0} as {1}".format(thing.FileOf("assembled_model"), thing.FileOf("game_model")))
            return {}
        os.makedirs(thing.PathOf("game_folder"), exist_ok=True)
        for source, target in (("assembled_model", "game_model"), ("build_stats", "game_stats")):
            shutil.copyfile(thing.PathOf(source), thing.PathOf(target))
        with open(thing.PathOf("game_stats"), encoding="utf-8") as file:
            numbers = json.load(file)
        held = Materials(thing, "game_model")
        if held is not None and not thing.HasRecipe():
            numbers["materials"] = held
    else:
        joints = WriteJoints(thing, dry_run) if thing.HasJoints() else None
        numbers = RunScript(thing, "game", "game_folder", "game_stats", "game_model", True, dry_run,
                            budget=thing.data["budget"], joints=joints)
    if not dry_run and not os.path.exists(thing.PathOf("game_model")):
        return numbers
    # The cut model beside the full one, from the review's directions: the full model's renders on the left, the
    # cut one's on the right, each laid where the review laid it on the sheet.
    full = thing.PathOf("assembled_model")
    Call(thing, "game", [sys.executable, "-I", project.Tool("review-sheet.py"), "--model",
                         thing.PathOf("game_model"), "--against", full,
                         "--sheet", thing.PathOf("sheet"), "--out", thing.PathOf("game_review")] +
         ReviewViews(thing, full, dry_run=dry_run), dry_run)
    if not dry_run and os.path.exists(thing.PathOf("build_stats")):
        with open(thing.PathOf("build_stats"), encoding="utf-8") as file:
            numbers["full_tris"] = json.load(file).get("tris")
    return numbers


def WriteJoints(thing, dry_run=False):
    """The part's set's joints written where its build script reads them, {drafts}/check/joints.json: its path."""
    joints = thing.SetJoints()
    path = thing.PathOf("joints")
    if not dry_run:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(joints, indent=1, sort_keys=True) + "\n")
    return path


# ---- review: review-sheet.py (beside the pipeline), the sheet's views and each close-up beside the model
def Lay(thing, model):
    """Where a model lies on the overall sheet's views (sheetviews.Lay), kept as the drafts' check/laid.json for the
    review to put its pictures there; a sheet whose views cannot be read leaves none, and the review finds them
    itself."""
    import sheetviews
    report = thing.PathOf("laid")
    if os.path.exists(report):
        os.remove(report)
    try:
        return sheetviews.Lay(model, thing.PathOf("sheet_full"), thing.data["size"], report=report,
                              blender=Blender(thing.root), drawn_threshold=thing.data.get("drawn", sheetviews.DRAWN),
                              hole_differs=thing.data.get("hole_differs"), solid=thing.data.get("solid", False),
                              hidden=thing.data.get("hidden_views", []), layout=thing.data.get("sheet_layout"))
    except (SystemExit, ValueError, IndexError) as error:
        print("the model was not laid on the sheet: {0}".format(str(error) or type(error).__name__))
        return None


def ReviewViews(thing, model, again=False, dry_run=False):
    """How review-sheet.py renders and lays the object's views, as its arguments: from where each view sees the
    model, and where it lies there (Lay), found once for the review and read again by what is laid after it."""
    views = []
    if not dry_run and (again or not os.path.exists(thing.PathOf("laid"))):
        Lay(thing, model)
    if os.path.exists(thing.PathOf("laid")):
        views = ["--laid", thing.PathOf("laid")]
    if thing.data.get("kind") == "vehicle":
        views.append("--vehicle")
    if thing.data.get("hidden_views"):
        views += ["--hidden"] + list(thing.data["hidden_views"])
    if thing.data.get("sheet_layout"):
        views += ["--layout", thing.data["sheet_layout"]]
    return views


def Review(thing, dry_run=False, **unused):
    """The model beside the look from the look's own angle (lookangle.py), beside the views, and beside each
    close-up that was drawn, from its camera."""
    tool = project.Tool("review-sheet.py")
    model = thing.PathOf("build_model")
    numbers = {"model": thing.FileOf("build_model")}
    if not thing.data.get("parent"):
        # A part's look is a cut of its set's, other parts in it: the set is what is held beside it.
        numbers["look"] = BesideLook(thing, model, dry_run)
    Call(thing, "review", [sys.executable, "-I", tool, "--model", model, "--sheet", thing.PathOf("sheet"),
                           "--out", thing.PathOf("review")] +
         ReviewViews(thing, model, again=True, dry_run=dry_run), dry_run)
    if thing.IsSet():
        numbers["parts"] = thing.Parts()
    elif thing.Panels():
        # Each close-up's camera fitted to how its drawing framed its cut (register.py), so the pairs compare.
        if not dry_run:
            import register
            numbers["registered"] = register.Register(thing.PathOf("closeups_spec"), thing.PathOf("panels"))
        Call(thing, "review", [sys.executable, "-I", tool, "--model", model, "--sheet", thing.PathOf("closeups"),
                               "--panels", thing.PathOf("panels"), "--out", thing.PathOf("review_close")], dry_run)
    return numbers


def BesideLook(thing, model, dry_run=False):
    """The look and the model from the look's own angle, side by side (review_look): the angles found, or said by
    object.json's "look_angles"."""
    command = [sys.executable, "-I", project.Tool("lookangle.py"), "--model", model, "--look", thing.PathOf("look"),
               "--out", thing.PathOf("review_look"), "--blender", Blender(thing.root)]
    if thing.data.get("look_angles"):
        command += ["--angles", json.dumps(thing.data["look_angles"])]
    answer = os.path.join(thing.PathOf("check"), "look.json")
    if not dry_run:
        os.makedirs(thing.PathOf("check"), exist_ok=True)
        if os.path.exists(answer):
            os.remove(answer)
    Call(thing, "review", command + ["--json", answer], dry_run)
    if dry_run:
        return {}
    with open(answer, encoding="utf-8") as file:
        return json.load(file)


# ---- rig: a character's model as the project's rig wrote it
def Rig(thing, dry_run=False, **unused):
    """The rigged and animated model, written by the project's rig outside the pipeline (Sands' Tripo: each
    animation the user's choice, each task billed) where object.json's "character" says: there, and made of the
    game's model as it is now."""
    said = thing.data.get("character")
    if not isinstance(said, dict) or not isinstance(said.get("animated"), str):
        raise PipelineError("a character is rigged by the project's rig: say where it wrote the model, object.json's "
                            "\"character\": {\"animated\": \"<its .glb>\", \"height\": <metres>}")
    animated = thing.PathOf("rigged")
    if dry_run:
        print("would read " + thing.FileOf("rigged"))
        return {}
    if not os.path.isfile(animated):
        raise PipelineError("no rigged model at {0}: rig {1} first".format(said["animated"], thing.FileOf("game_model")))
    made = thing.PathOf("game_model")
    if os.path.isfile(made) and os.path.getmtime(animated) < os.path.getmtime(made):
        raise PipelineError("{0} is older than the game's model ({1}): it was rigged of another model; rig it "
                            "again".format(said["animated"], thing.FileOf("game_model")))
    return {"rigged": said["animated"], "bytes": os.path.getsize(animated)}


# ---- place: the game's model into the game's assets; the scene is placed by hand, in an editor
def Place(thing, dry_run=False, **unused):
    source, target = thing.PathOf("game_model"), thing.PathOf("asset")
    if thing.data.get("kind") == "vehicle":
        return PlaceVehicle(thing, dry_run)
    if thing.data.get("kind") == "tool":
        return PlaceTool(thing, dry_run)
    if thing.data.get("kind") == "character":
        return PlaceCharacter(thing, dry_run)
    if thing.IsSet():
        return PlaceSet(thing, dry_run)
    if dry_run:
        print("would copy {0} to {1}".format(thing.FileOf("game_model"), thing.FileOf("asset")))
        return {}
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copyfile(source, target)
    return {"bytes": os.path.getsize(target)}


def PlaceSet(thing, dry_run):
    """A set is put in the game as its parts, each its own model where the assembly puts it (the user, 2026-12-06:
    "tek parça olması yerine, diğer parçaların birleşimi olsun"): nothing of one piece is copied, only each
    part's model, placed by its own step, and its places listed."""
    from core import Object
    assembly = thing.Assembly()
    parts = [{"name": name, "asset": thing.FileOf("part:{0}:asset".format(name)),
              "places": len(Object.Places(assembly.get(name)))} for name in thing.Parts()]
    if dry_run:
        for part in parts:
            print("{0}: {1} at {2} place(s)".format(part["name"], part["asset"], part["places"]))
        return {}
    return {"parts": parts, "models": len(parts), "objects": sum(part["places"] for part in parts)}


VEHICLE_PIECES = ("body", "nozzle", "steering", "glass", "wheel")


def VehiclePieces(thing):
    """A vehicle set's pieces for place_vehicle.py (Sands' Dune Brush, D266): the rig's "pieces" says which of the
    set's parts, at which of their places, and which of their objects, each piece of the game's rig is made of, as
    "part", "part#n" (its n-th place, from 1) and "part/object" or "part#n/object"; each part's game model stood
    where the assembly puts it.  Answers {piece: [{"model", "matrix", "objects"}]}, every place of a part without
    #n, its objects all of them without /object."""
    import placing
    pieces = thing.data["rig"].get("pieces")
    if not isinstance(pieces, dict) or not pieces:
        raise PipelineError("a vehicle made of parts is placed by its rig's \"pieces\": which parts make its body, "
                            "nozzle, steering, glass and wheel")
    unknown = sorted(set(pieces) - set(VEHICLE_PIECES))
    if unknown:
        raise PipelineError("the rig's pieces are {0}; not {1}".format(", ".join(VEHICLE_PIECES), ", ".join(unknown)))
    lacking = [piece for piece in ("body", "nozzle", "steering", "wheel") if not pieces.get(piece)]
    if lacking:
        raise PipelineError("the rig's pieces have no {0}".format(", ".join(lacking)))
    assembly = thing.Assembly()
    answer = {}
    for piece, entries in pieces.items():
        for entry in entries if isinstance(entries, list) else [entries]:
            name, _, wanted = entry.partition("/")
            name, _, which = name.partition("#")
            if name not in thing.Parts():
                raise PipelineError("the rig's {0} names {1}, which is no part of {2}".format(piece, name, thing.name))
            places = placing.Places(assembly.get(name)) if assembly.get(name) else []
            if not places:
                raise PipelineError("{0} has no place in the assembly (pipeline.py assemble)".format(name))
            if which:
                if not which.isdigit() or not 1 <= int(which) <= len(places):
                    raise PipelineError("{0} has {1} place(s): #{2} is none of them".format(name, len(places), which))
                places = [places[int(which) - 1]]
            for place in places:
                answer.setdefault(piece, []).append({"model": thing.PathOf("part:{0}:game_model".format(name)),
                                                     "matrix": place["matrix"],
                                                     "objects": [wanted] if wanted else None})
    return answer


def PlaceVehicle(thing, dry_run):
    """A vehicle's parts as a game's rig takes them (place_vehicle.py): body, one wheel, the broom (its nozzle),
    the steering wheel and the glass, each a model of its own beside the asset, moved so the nozzle stands over
    the game's brush, and the rig's numbers beside them (object.json's "rig"; Sands' Sand Kart, G85 c).  A vehicle
    made of parts (a set, Sands' Dune Brush) is placed of its parts' game models, stood as the assembly says and
    gathered into the rig's pieces as its "pieces" says (VehiclePieces), each keeping its own maps."""
    if "rig" not in thing.data:
        raise PipelineError("a vehicle is placed by its rig: object.json has no \"rig\"")
    folder = os.path.dirname(thing.PathOf("asset"))
    model = thing.data["rig"]["model"]
    if thing.FileOf("asset") != "{0}/vehicle-{1}-body.glb".format(project.Settings(thing.root)["models"], model):
        raise PipelineError("the rig's model '{0}' writes vehicle-{0}-body.glb, where the object's asset is {1}: "
                            "its \"rig\".model is its asset's name after vehicle-".format(model, thing.FileOf("asset")))
    source = thing.PathOf("game_model")
    if thing.IsSet():
        pieces = VehiclePieces(thing)
        source = os.path.join(os.path.dirname(thing.PathOf("logs")), "place", "pieces.json")
        if dry_run:
            print("would gather {0} into {1}".format(", ".join(sorted(pieces)), source))
        else:
            os.makedirs(os.path.dirname(source), exist_ok=True)
            with open(source, "w", encoding="utf-8", newline="\n") as file:
                json.dump({"pieces": pieces}, file, indent=1)
                file.write("\n")
    Call(thing, "place", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                          project.Tool("place_vehicle.py"), "--", source, folder,
                          json.dumps(thing.data["rig"])], dry_run)
    if dry_run:
        return {}
    with open(os.path.join(folder, "vehicle-{0}.rig.json".format(model)), encoding="utf-8") as file:
        placed = json.load(file)
    sizes = {}
    for part in ("body", "wheel", "broom", "steering", "glass"):
        path = os.path.join(folder, "vehicle-{0}-{1}.glb".format(model, part))
        if os.path.exists(path):
            sizes[part] = os.path.getsize(path)
    return {"bytes": sizes, "rig": placed}


TOOL_AXES = ("x", "-x", "y", "-y", "z", "-z")


def HoldProblem(hold):
    """What is wrong with a tool's "hold" (place_tool.py reads it), or None."""
    if not isinstance(hold, dict):
        return "it has none"
    if hold.get("hold") not in ("small", "broom"):
        return "\"hold\" is {0!r}".format(hold.get("hold"))
    for key in ("head", "handle", "grip"):
        names = hold.get(key)
        if key == "grip" and names is None:
            continue
        if not isinstance(names, list) or not names or not all(isinstance(name, str) and name for name in names):
            return "\"{0}\" is {1!r}".format(key, names)
    if "down" in hold and (hold["hold"] != "small" or hold["down"] not in TOOL_AXES):
        return "\"down\" is {0!r} (a small tool's, one of {1})".format(hold["down"], ", ".join(TOOL_AXES))
    if "along" in hold and (hold["hold"] != "small" or hold["along"] not in TOOL_AXES):
        return "\"along\" is {0!r} (a small tool's, one of {1})".format(hold["along"], ", ".join(TOOL_AXES))
    if "rail" in hold and (hold["hold"] != "broom" or not isinstance(hold["rail"], bool)):
        return "\"rail\" is {0!r} (a broom's, true or false)".format(hold["rail"])
    if "back" in hold and (hold["hold"] != "broom" or hold["back"] not in ("x", "-x", "y", "-y")):
        return "\"back\" is {0!r} (a broom's, one of x, -x, y, -y)".format(hold["back"])
    if "axle" in hold and (hold["hold"] != "broom" or not isinstance(hold["axle"], list) or not hold["axle"]
                           or not all(isinstance(name, str) and name for name in hold["axle"])):
        return "\"axle\" is {0!r} (a broom's, a list of its build's objects)".format(hold["axle"])
    if "apart" in hold:
        apart = hold["apart"]
        if (not isinstance(apart, dict) or len(apart) < 2
                or not all(isinstance(piece, str) and piece.isalpha() and piece.islower() for piece in apart)
                or not all(isinstance(names, list) and names and all(isinstance(name, str) and name for name in names)
                           for names in apart.values())):
            return "\"apart\" is {0!r} (two or more pieces, each a lower-case word naming a list of its build's " \
                   "objects)".format(apart)
    unknown = sorted(set(hold) - {"hold", "head", "handle", "grip", "down", "along", "rail", "apart", "back", "axle"})
    if unknown:
        return "it says {0}, which the place step does not read".format(", ".join(unknown))
    return None


def PlaceTool(thing, dry_run):
    """A hand tool turned and moved into the frame the game holds it by (place_tool.py, Sands' G88 d): its asset,
    and <asset>.hold.json beside it with the head's footprint for the Core's brush and the game's numbers
    (object.json's "hold": how it is held, small or broom, and which of its build's objects are its head, its
    handle and its grip)."""
    hold = thing.data.get("hold")
    problem = HoldProblem(hold)
    if problem:
        raise PipelineError("a tool is placed by how it is held: object.json's \"hold\" says \"hold\" (small or "
                            "broom), \"head\" and \"handle\" (lists of its build's objects), and may say \"grip\" "
                            "(objects), \"down\" (a small tool's, an axis as built: -z unless said), \"along\" "
                            "(a small tool's, the axis it points along from grip to head), \"rail\" "
                            "(a broom's grab rail) and \"apart\" (pieces the game moves apart, each written alone "
                            "as <asset>-<piece>.glb); " + problem)
    target = thing.PathOf("asset")
    Call(thing, "place", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                          project.Tool("place_tool.py"), "--", thing.PathOf("game_model"), target,
                          json.dumps(hold)], dry_run)
    if dry_run:
        return {}
    with open(os.path.splitext(target)[0] + ".hold.json", encoding="utf-8") as file:
        placed = json.load(file)
    answer = {"bytes": os.path.getsize(target), "hold": placed}
    for piece, name in placed.get("apart", {}).items():
        answer.setdefault("apart_bytes", {})[piece] = os.path.getsize(os.path.join(os.path.dirname(target), name))
    return answer


CHARACTER_FRONTS = ("+x", "-x", "+z", "-z")


def PlaceCharacter(thing, dry_run):
    """A character's model for the game (Sands' G88 e): made of the rigged one (Rig) by the project's character tool
    (modelling.json's "character"). object.json's "character" says which file the rig wrote ("animated", in the
    project), the figure's height in metres, the way it faces as rigged ("front", +x unless said) and the tool's
    other "options"; a rig older than the game's model is refused, since it was made of another model."""
    tool = project.Settings(thing.root).get("character")
    if not tool:
        raise PipelineError("a character is placed by the project's character tool: modelling.json has no "
                            "\"character\"")
    tool = project.PathIn(thing.root, tool)
    said = thing.data.get("character")
    if not isinstance(said, dict) or not isinstance(said.get("animated"), str) or \
            not isinstance(said.get("height"), (int, float)) or isinstance(said.get("height"), bool) or \
            not 0.1 <= said["height"] <= 10.0:
        raise PipelineError("a character is placed from the model it was rigged and animated as: object.json's "
                            "\"character\" says \"animated\" (that file, in the project) and \"height\" (metres), "
                            "and may say \"front\" (+x unless said) and \"options\" (the character tool's)")
    front = said.get("front", "+x")
    if front not in CHARACTER_FRONTS:
        raise PipelineError("the character's \"front\" is one of {0}, not {1!r}".format(
            ", ".join(CHARACTER_FRONTS), front))
    options = said.get("options", [])
    if not isinstance(options, list) or not all(isinstance(option, str) for option in options):
        raise PipelineError("the character's \"options\" are a list of the character tool's words")
    prefix = "{0}/character-".format(project.Settings(thing.root)["models"])
    asset = thing.FileOf("asset")
    if not asset.startswith(prefix) or not asset.endswith(".glb"):
        raise PipelineError("the character tool writes {0}<name>.glb, where the object's asset is {1}".format(
            prefix, asset))
    animated = project.PathIn(thing.root, said["animated"])
    if not dry_run:
        if not os.path.isfile(tool):
            raise PipelineError("no character tool at {0}: modelling.json's \"character\" names it".format(tool))
        if not os.path.isfile(animated):
            raise PipelineError("no rigged model at {0}: rig {1} first".format(
                said["animated"], thing.FileOf("game_model")))
        made = thing.PathOf("game_model")
        if os.path.isfile(made) and os.path.getmtime(animated) < os.path.getmtime(made):
            raise PipelineError("{0} is older than the game's model ({1}): it was rigged of another model; rig it "
                                "again".format(said["animated"], thing.FileOf("game_model")))
    name = asset[len(prefix):-len(".glb")]
    target = thing.PathOf("asset")
    before = os.path.getmtime(target) if os.path.isfile(target) else None
    Call(thing, "place", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python", tool,
                          "--",
                          "--model", animated, "--name", name, "--height", repr(float(said["height"])),
                          "--front", front, "--texture-size", str(thing.data.get("texture", 1024))] + options,
         dry_run)
    if dry_run:
        return {}
    if not os.path.isfile(target) or os.path.getmtime(target) == before:
        raise PipelineError("the character tool wrote no {0}".format(asset))
    return {"bytes": os.path.getsize(target), "rigged": said["animated"]}


RUNNERS = {"brief": Brief, "look": Look, "views": Views, "build": Build, "assemble": Assemble, "review": Review,
           "game": Game, "rig": Rig, "place": Place}
