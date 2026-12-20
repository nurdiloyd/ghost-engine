"""The tools each step runs (modelling-pipeline.md; made in Sands, its plan D244, G82), handed to core.Object.Run.
The build of an object with a recipe.json is combine.py's (combined-modelling.md).

Each runner takes the object and its options and answers the numbers the step keeps; what it writes are the
step's outputs (core.STEPS).  A drawing costs money (the project's drawing tool, modelling.json's "draw": Sands'
is Gemini's Nano Banana), so the three
steps that draw (ideas, sheet, closeups) refuse without spend=True; dry_run prints the commands and runs nothing.  Every run's output
goes to a log in the object's drafts, {drafts}/logs/<step>-<run>.log.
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


# ---- ideas: candidate looks from the brief, drawn at 1K, laid as one gallery; the user picks one
def Ideas(thing, spend=False, dry_run=False, count=None, source=None, **unused):
    """Draw count new ideas (four unless asked) from prompts/ideas.txt, numbered after those drawn before; with
    source (an idea's name) each is an edit of that idea, the prompt saying what to change."""
    NeedsSpend("ideas", spend, dry_run)
    count = int(count or IDEAS_AT_ONCE)
    folder = thing.PathOf("ideas_folder")
    prompt = thing.PathOf("ideas_prompt")
    if not os.path.exists(prompt):
        raise PipelineError("ideas need their prompt: {0} (pipeline.py prompt {1} ideas)".format(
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
        Call(thing, "ideas", command, dry_run)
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


# ---- look: the picked idea copied as the look the sheet is drawn from (free)
def Look(thing, dry_run=False, **unused):
    if thing.data.get("parent") and thing.data.get("look_source"):
        return OwnLook(thing, dry_run)
    if thing.data.get("parent") and thing.data.get("cut"):
        return CutLook(thing, dry_run)
    chosen = thing.Chosen()
    if not chosen:
        raise PipelineError("no idea picked yet: the user picks one in the editor's modelling panel (or pipeline.py approve {0} ideas "
                            "--choice idea-NN --words ...)".format(thing.name))
    source = os.path.join(thing.PathOf("ideas_folder"), chosen + ".jpg")
    if dry_run:
        print("would copy {0} to {1}".format(source, thing.FileOf("look")))
        return {}
    os.makedirs(os.path.dirname(thing.PathOf("look")), exist_ok=True)
    shutil.copyfile(source, thing.PathOf("look"))
    CopyRecord(source, thing.PathOf("look"))
    from PIL import Image
    with Image.open(source) as picture:
        return {"chosen": chosen, "size": list(picture.size)}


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


# ---- sheet: the overall sheet, one draw of the look at 4K
def SheetLayout(prompt_path):
    """How a sheet drawn from this prompt lays its views (review-sheet.py's LAYOUTS, modelling-pipeline.md D11):
    eight in four columns when it asks for the bottom plan (templates/sheet.txt since 2026-12-20), else six in
    three, as every prompt written before asked."""
    with open(prompt_path, encoding="utf-8") as file:
        return "4x2" if "bottom plan view" in file.read() else "3x2"


def Sheet(thing, spend=False, dry_run=False, **unused):
    NeedsSpend("sheet", spend, dry_run)
    draft = NextDraft(os.path.dirname(thing.PathOf("sheet_full")), "turn")
    Draw(thing, "sheet", thing.PathOf("look"), thing.PathOf("sheet_prompt"), draft, SHEET_SIZE, SHEET_ASPECT, dry_run)
    if dry_run:
        return {}
    # Its views are read in the layout its prompt asked for, every reader after it (measure.ReadAs).
    thing.data["sheet_layout"] = SheetLayout(thing.PathOf("sheet_prompt"))
    shutil.copyfile(draft, thing.PathOf("sheet_full"))
    kept = SaveScaled(draft, thing.PathOf("sheet"), half=True)
    CopyRecord(draft, thing.PathOf("sheet"))
    numbers = {"draft": os.path.basename(draft), "kept": list(kept), "layout": thing.data["sheet_layout"]}
    numbers["views_agree"] = ViewsAgree(thing)
    if thing.data.get("sheet_reference"):
        numbers["against_set"] = AgainstSet(thing)
    return numbers


def ViewsAgree(thing):
    """The sizes the sheet's orthographic views must share, held against one another (measure.Agreement,
    modelling-pipeline.md D13), for nothing, told with the sheet before the user is asked to pass it.  A sheet whose
    views cannot be read is told so: the drawing is paid for and kept whatever the check makes of it."""
    import measure
    from PIL import Image
    try:
        sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
        found = measure.Calibrate(sheet, thing.data["size"], thing.data["ground_mm"], **measure.ReadAs(thing.data))
    except (SystemExit, ValueError, IndexError) as error:
        return {"error": str(error) or type(error).__name__, "problems": []}
    return measure.Agreement(found, thing.data["size"])


def AgainstSet(thing):
    """A part's sheet against its set's drawing of it (object.json's "sheet_reference", a picture of the set's
    sheet with only this part kept, as a parts map cuts it), before anything is modelled (measure.Against): Sands'
    Sand Officer's body drew its arms 4 cm short of the set's, found only when the set was measured.  Told with
    the sheet, for the user who passes it; its overlay beside its build's drafts, against.jpg."""
    import measure
    reference = os.path.join(thing.root, thing.data["sheet_reference"])
    if not os.path.exists(reference):
        raise PipelineError("no " + thing.data["sheet_reference"] + " to hold the sheet against")
    # Beside its build's drafts: a part whose sheet was cut from its set's shares that sheet's folder.
    out = os.path.join(os.path.dirname(thing.PathOf("check")), "against.jpg")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    reading = measure.ReadAs(thing.data)
    # The views its set leaves out leave its drawing of the part out too (the Sand Officer's plan, in perspective).
    # The set's sheet is read in its own layout: a part drawn with the bottom plan may be held against a set drawn
    # with six views.
    if thing.data.get("parent"):
        whole = Object.Load(thing.data["parent"], thing.root).data
        reading["hidden"] = sorted(set(reading["hidden"]) | set(whole.get("hidden_views", [])))
        reading["reference_layout"] = whole.get("sheet_layout")
    found = measure.Against(thing.PathOf("sheet_full"), reference, thing.data["size"], thing.data["outline_mm"],
                            thing.data["ground_mm"], out=out, **reading)
    return {"reference": thing.data["sheet_reference"], "ends": found["ends"],
            "views": {view: {"mean_mm": numbers["mean_mm"],
                             "worst_band_mm": max([band["mean_mm"] for band in numbers["bands"]] or [0.0]),
                             "across_m": numbers["across_m"]}
                      for view, numbers in found["views"].items()},
            "problems": found["problems"], "overlay": os.path.relpath(out, thing.root).replace(os.sep, "/")}


# ---- closeups: each panel an edit of its own cut of the overall sheet, then laid as one sheet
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


def Closeups(thing, spend=False, dry_run=False, only=None, **unused):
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
        NeedsSpend("closeups", spend, dry_run)
        cut = os.path.join(images, "cut-" + panel["id"] + ".jpg")
        x0, y0, x1, y1 = panel["cut"]
        if not dry_run:
            sheet.crop((x0, y0, x1, y1)).save(cut, quality=95)
        draft = NextDraft(drafts, panel["id"])
        prompt = os.path.join(object_folder, *panel["prompt"].split("/"))
        if not os.path.exists(prompt):
            raise PipelineError("panel {0}: its prompt {1} is missing".format(panel["id"], prompt))
        Draw(thing, "closeups", cut, prompt, draft, CLOSEUP_SIZE, panel.get("aspect", "1:1"), dry_run)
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


# ---- build, optimize and bake: the object's build script in Blender
def RunScript(thing, step, out_key, stats_key, model_key, bake, dry_run, budget=None, joints=None):
    """The build script run into out_key.  With a budget (the optimize, the last step before the place) it is
    told the object's triangle budget, --budget N, and makes the model the game draws within it, its maps baked
    from the full model; without one (the build and the bake) it makes the model with no budget at all.  With
    joints (a set's part's match, and its optimize after it) it is told --match <the set's joints as a JSON file>
    and builds the part to them in place of the drawing's sizes where they differ."""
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


def Build(thing, dry_run=False, **unused):
    if thing.HasGraph():
        # A recipe's build is its graph run to its model (combined-modelling.md D1, D13), and spends nothing
        # whatever the run was allowed (D9).  A set's is too (D37): its parts' checked models, put together by
        # its recipe's assemble where its assembly says (G82 k c), the recipe written or reckoned from its parts.
        import combine
        numbers = combine.Build(thing, dry_run=dry_run)
        # A set's parts against one another, where the assemble put each under the empty of its name.
        if thing.IsSet() and not dry_run and os.path.exists(thing.PathOf("check_model")):
            numbers["fit"] = Fit(thing)
    else:
        numbers = RunScript(thing, "build", "check", "check_stats", "check_model", False, dry_run)
    if thing.data.get("kind") == "vehicle" and not dry_run and os.path.exists(thing.PathOf("check_model")):
        numbers["clearance"] = Clearance(thing)
    return numbers


def Clearance(thing):
    """A vehicle's wheels against the rest of it, at rest and steered to its lock (clearance.py): the outline
    measure cannot see a wheel sunk into the body (Sands' Sand Kart, G85 b)."""
    answer = os.path.join(thing.PathOf("check"), "clearance.json")
    if os.path.exists(answer):
        os.remove(answer)
    Call(thing, "build", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                          project.Tool("clearance.py"), "--", thing.PathOf("check_model"), answer,
                          json.dumps(thing.data.get("wheels", {}))])
    with open(answer, encoding="utf-8") as file:
        found = json.load(file)
    return {"lock_degrees": found["lock_degrees"], "steered": found["steered"], "problems": found["problems"]}


def Fit(thing):
    """A set's parts against one another where its assembly puts them (fit.py): the outline measure cannot see a
    part sunk into another (Sands' Sand Officer's vest, 52 mm into a body modelled to its outline).  Every pair is
    told; the pairs object.json's "fit" names are judged."""
    answer = os.path.join(thing.PathOf("check"), "fit.json")
    if os.path.exists(answer):
        os.remove(answer)
    Call(thing, "build", [Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                          project.Tool("fit.py"), "--", thing.PathOf("check_model"), answer,
                          json.dumps(thing.data.get("fit", {}))])
    with open(answer, encoding="utf-8") as file:
        return json.load(file)


def Volume(thing, reference=None):
    """The model's cross-sections against its sheet's visual hull and a reference model's (volume.py), told and
    drawn, judging nothing: what lies between the views, a chest's depth where its front and its side both pass.
    Its sheet's ends are read as its measure read them.  Into its build's drafts: volume.json and volume.jpg."""
    import measure
    import volume
    model = thing.PathOf("check_model")
    if not os.path.exists(model):
        raise PipelineError(thing.name + " has no checked model: run its build")
    ends = "as named"
    if os.path.exists(thing.PathOf("measure_report")):
        with open(thing.PathOf("measure_report"), encoding="utf-8") as file:
            ends = json.load(file).get("ends", ends)
    reading = measure.ReadAs(thing.data)
    if thing.data.get("parent"):
        hidden = Object.Load(thing.data["parent"], thing.root).data.get("hidden_views", [])
        reading["hidden"] = sorted(set(reading["hidden"]) | set(hidden))
    folder = os.path.dirname(thing.PathOf("check"))
    found = volume.Run(model, thing.PathOf("sheet_full"), thing.data["size"], ends, thing.data["ground_mm"],
                       reference=os.path.join(thing.root, reference) if reference else None,
                       out=os.path.join(folder, "volume.jpg"), report=os.path.join(folder, "volume.json"),
                       blender=Blender(thing.root), **reading)
    found["overlay"] = os.path.relpath(os.path.join(folder, "volume.jpg"), thing.root).replace(os.sep, "/")
    return found


def Relief(thing, depth=None, normal=None):
    """The model's relief against a depth map's and a normal map's of its sheet (relief.py), each view where its
    measure laid it: told and drawn, judging nothing.  Into its build's drafts: relief.json and relief.jpg."""
    import relief
    model = thing.PathOf("check_model")
    if not os.path.exists(model) or not os.path.exists(thing.PathOf("measure_report")):
        raise PipelineError(thing.name + " has no measure: run its build and its measure")
    if not depth and not normal:
        raise PipelineError("give a depth map, a normal map or both")
    folder = os.path.dirname(thing.PathOf("check"))
    found = relief.Run(model, thing.PathOf("sheet_full"), thing.data["size"], thing.PathOf("measure_report"),
                       depth_map=os.path.join(thing.root, depth) if depth else None,
                       normal_map=os.path.join(thing.root, normal) if normal else None,
                       out=os.path.join(folder, "relief.jpg"), report=os.path.join(folder, "relief.json"),
                       blender=Blender(thing.root))
    found["overlay"] = os.path.relpath(os.path.join(folder, "relief.jpg"), thing.root).replace(os.sep, "/")
    return found


def Optimize(thing, dry_run=False, **unused):
    """The last thing done to the model (Sands' user, 2026-12-18: "point optimizasyonu her şeyden sonra olacak"):
    reviewed at full detail, it is cut to the object's triangle budget by its build script run again with
    --budget and the bake, so its maps are baked from the full model, and shown beside the full model it was cut
    from for the user's word (optimize_review).  A set's is its parts': each is cut by its own, and nothing is
    run.  A recipe's game mesh is its bake's (combined-modelling.md D39 c), taken as it is."""
    if thing.IsSet():
        if dry_run:
            print("would pass on its parts' optimize: " + ", ".join(thing.Parts()))
            return {}
        return {"parts": thing.Parts()}
    if thing.HasRecipe():
        if dry_run:
            print("would take {0} as {1}".format(thing.FileOf("bake_model"), thing.FileOf("optimize_model")))
            return {}
        os.makedirs(thing.PathOf("optimize"), exist_ok=True)
        for source, target in (("bake_model", "optimize_model"), ("bake_stats", "optimize_stats")):
            shutil.copyfile(thing.PathOf(source), thing.PathOf(target))
        with open(thing.PathOf("optimize_stats"), encoding="utf-8") as file:
            numbers = json.load(file)
    else:
        # A part matched to its set's joints is cut as matched (modelling-pipeline.md D12).
        joints = WriteJoints(thing, dry_run) if thing.Matched() else None
        numbers = RunScript(thing, "optimize", "optimize", "optimize_stats", "optimize_model", True, dry_run,
                            budget=thing.data["budget"], joints=joints)
    if not dry_run and not os.path.exists(thing.PathOf("optimize_model")):
        return numbers
    # The cut model beside the full one, from the review's directions: the full model's renders on the left, the
    # cut one's on the right, each laid where the review laid it on the sheet.
    Call(thing, "optimize", [sys.executable, "-I", project.Tool("review-sheet.py"), "--model",
                             thing.PathOf("optimize_model"), "--against", thing.PathOf("matched_model"),
                             "--sheet", thing.PathOf("sheet"), "--out", thing.PathOf("optimize_review")] +
         ReviewViews(thing), dry_run)
    if not dry_run and os.path.exists(thing.PathOf("bake_stats")):
        with open(thing.PathOf("bake_stats"), encoding="utf-8") as file:
            numbers["full_tris"] = json.load(file).get("tris")
    return numbers


def WriteJoints(thing, dry_run=False):
    """The part's set's joints written where its build script reads them, {drafts}/match/joints.json: its path."""
    joints = thing.SetJoints()
    path = thing.PathOf("match_joints")
    if not dry_run:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(joints, indent=1, sort_keys=True) + "\n")
    return path


def Match(thing, dry_run=False, **unused):
    """A set's part brought to its set's joints (Sands' user, 2026-12-21: "diğer modeller'le eşitleme, için
    pipeline'a yeni bir adım ekleyelim"; how, "Hep Codex'e düzeltme"): its build script, mended by Codex to take
    --match, run again with the set's joints and the bake, at full detail, into {drafts}/match/; then the matched
    model laid beside the model as drawn (the bake), the drawn on the left, the matched on the right (match.jpg),
    for the user's word.  A set's is its parts': each is matched by its own, and nothing is run."""
    if thing.IsSet():
        if dry_run:
            print("would pass on its parts' match: " + ", ".join(thing.Parts()))
            return {}
        return {"parts": thing.Parts()}
    joints = WriteJoints(thing, dry_run)
    numbers = RunScript(thing, "match", "match", "match_stats", "match_model", True, dry_run, joints=joints)
    if not dry_run and not os.path.exists(thing.PathOf("match_model")):
        return numbers
    Call(thing, "match", [sys.executable, "-I", project.Tool("review-sheet.py"), "--model",
                          thing.PathOf("match_model"), "--against", thing.PathOf("bake_model"),
                          "--sheet", thing.PathOf("sheet"), "--out", thing.PathOf("match_review")] +
         ReviewViews(thing), dry_run)
    if not dry_run:
        numbers["joints"] = thing.SetJoints()
    return numbers


def Bake(thing, dry_run=False, **unused):
    if thing.HasGraph():
        # The bake of a graph is its game mesh's (combined-modelling.md D39 c): a set's is its parts' baked
        # models put together; one model's is refused until M5 builds it.
        import combine
        return combine.Bake(thing, dry_run=dry_run)
    # At full detail, with no budget, for the review; at the budget only when it was optimized first (BakeBudget).
    return RunScript(thing, "bake", "bake", "bake_stats", "bake_model", True, dry_run, budget=thing.BakeBudget())


# ---- measure: the model's outlines over the sheet's views (measure.py)
def Measure(thing, dry_run=False, **unused):
    import measure
    if dry_run:
        print("would measure {0} against {1}".format(thing.MeasuredModel(), thing.FileOf("sheet_full")))
        return {}
    summary = measure.Measure(thing.MeasuredModel(), thing.PathOf("sheet_full"), thing.data["size"],
                              thing.data["outline_mm"], thing.data["ground_mm"], out=thing.PathOf("measure_overlay"),
                              report=thing.PathOf("measure_report"), accepted=thing.data["accepted"],
                              drawn_threshold=thing.data.get("drawn", measure.DRAWN),
                              hole_differs=thing.data.get("hole_differs"),
                              solid=thing.data.get("solid", False), hidden=thing.data.get("hidden_views", []),
                              layout=thing.data.get("sheet_layout"))
    views = {view: {"mean_mm": numbers["mean_mm"],
                    "worst_band_mm": max([band["mean_mm"] for band in numbers["bands"]
                                          if not measure.Accepted(view, band, thing.data["accepted"])] or [0.0])}
             for view, numbers in summary["views"].items()}
    if thing.HasGraph():
        # The whole's measure is what each node made anew is judged by (combined-modelling.md D5, D6).
        import recipe
        recipe.Measured(thing, views, summary["problems"])
    return {"problems": summary["problems"], "ends": summary["ends"], "views": views}


# ---- review: review-sheet.py (beside the pipeline), the sheet's views and each close-up beside the model
def ReviewViews(thing):
    """How review-sheet.py renders and lays the object's views, as its arguments.  The measure found which end the
    sheet calls its left and where the model lies on each view: the five views are rendered from where it judged
    them and laid where it laid them (a report from before it said where falls back to the ends alone)."""
    views = []
    if os.path.exists(thing.PathOf("measure_report")):
        with open(thing.PathOf("measure_report"), encoding="utf-8") as file:
            report = json.load(file)
        if report.get("views") and report.get("sheet_size") and \
                all("laid" in numbers for numbers in report["views"].values()):
            views = ["--measured", thing.PathOf("measure_report")]
        elif report.get("ends") == "swapped":
            views = ["--swap-ends"]
    if thing.data.get("kind") == "vehicle":
        views.append("--vehicle")
    if thing.data.get("hidden_views"):
        views += ["--hidden"] + list(thing.data["hidden_views"])
    if thing.data.get("sheet_layout"):
        views += ["--layout", thing.data["sheet_layout"]]
    return views


def Review(thing, dry_run=False, **unused):
    if not thing.IsSet() and not thing.NoCloseups() and not os.path.exists(thing.PathOf("panels")):
        raise PipelineError("review needs each close-up's camera: {0} is missing".format(thing.FileOf("panels")))
    tool = project.Tool("review-sheet.py")
    model = thing.PathOf("bake_model")
    Call(thing, "review", [sys.executable, "-I", tool, "--model", model, "--sheet", thing.PathOf("sheet"),
                           "--out", thing.PathOf("review")] + ReviewViews(thing), dry_run)
    if thing.IsSet():
        # A set has no close-ups of its own: each part's review holds its own.
        return {"model": thing.FileOf("bake_model"), "parts": thing.Parts()}
    if thing.NoCloseups():
        # A part whose close-ups the user passed with none is reviewed beside its sheet alone.
        return {"model": thing.FileOf("bake_model"), "closeups": "none"}
    # Each close-up's camera fitted to how its drawing framed its cut (register.py), so the pairs compare.
    registered = {}
    if not dry_run:
        import register
        registered = register.Register(thing.PathOf("closeups_spec"), thing.PathOf("panels"))
    Call(thing, "review", [sys.executable, "-I", tool, "--model", model, "--sheet", thing.PathOf("closeups"),
                           "--panels", thing.PathOf("panels"), "--out", thing.PathOf("review_close")], dry_run)
    return {"model": thing.FileOf("bake_model"), "registered": registered}


# ---- place: the optimized model into the game's assets; the scene is placed by hand, in an editor
def Place(thing, dry_run=False, **unused):
    # The optimized model, or the bake of an object whose optimize is history or ran first (GameModelKey).
    source, target = thing.PathOf(thing.GameModelKey()), thing.PathOf("asset")
    if thing.data.get("kind") == "vehicle":
        return PlaceVehicle(thing, dry_run)
    if thing.data.get("kind") == "tool":
        return PlaceTool(thing, dry_run)
    if thing.data.get("kind") == "character":
        return PlaceCharacter(thing, dry_run)
    if thing.IsSet():
        return PlaceSet(thing, dry_run)
    if dry_run:
        print("would copy {0} to {1}".format(thing.FileOf(thing.GameModelKey()), thing.FileOf("asset")))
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
    source = thing.PathOf(thing.GameModelKey())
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
                          project.Tool("place_tool.py"), "--", thing.PathOf(thing.GameModelKey()), target,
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
    """A character's model for the game (Sands' G88 e): the optimized figure is rigged and animated outside the
    pipeline, by the project's rig (Sands' Tripo: each animation the user's choice, each task billed), and the
    place step makes the game's model of that rigged one by the project's character tool (modelling.json's
    "character"). object.json's "character" says which file the rig wrote ("animated", in the project), the
    figure's height in metres, the way it faces as rigged ("front", +x unless said) and the tool's other
    "options"; a rig older than the game's model (the optimize's, GameModelKey) is refused, since it was made of
    another model."""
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
                said["animated"], thing.FileOf(thing.GameModelKey())))
        made = thing.PathOf(thing.GameModelKey())
        if os.path.isfile(made) and os.path.getmtime(animated) < os.path.getmtime(made):
            raise PipelineError("{0} is older than the game's model ({1}): it was rigged of another model; rig it "
                                "again".format(said["animated"], thing.FileOf(thing.GameModelKey())))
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


RUNNERS = {"ideas": Ideas, "look": Look, "sheet": Sheet, "closeups": Closeups, "build": Build, "match": Match,
           "optimize": Optimize,
           "measure": Measure, "review": Review, "bake": Bake,
           "place": Place}
