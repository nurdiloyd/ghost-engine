"""A project's objects as the editor's modelling panel shows them (modelling-pipeline.md M4 a, D9): the open
project's own, in its own folder.  No other worktree of its repository is searched (the user, 2026-12-09): an object
made in another worktree is that worktree's until its branch is merged.  The panel reads these through pipeline.py
(`list --json`, `detail <name> --json`).
"""
import json
import os
import re
import threading

from core import Object, PipelineError, STATE, STEPS

FREE = {"look", "build", "measure", "bake", "review", "place"}


class Spaces:
    """The project's objects: those in its own folder, root, and nowhere else."""

    def __init__(self, root):
        self.root = os.path.abspath(root)

    def Names(self):
        return sorted(Object.All(self.root))

    def ParentOf(self, name):
        """The set an object is a part of (G82 k); None for a whole object."""
        path = os.path.join(Object.FolderOf(self.root, name), STATE)
        try:
            with open(path, encoding="utf-8") as file:
                return json.load(file).get("parent")
        except (OSError, ValueError):
            return None

    def PartsOf(self, name):
        """A set's parts."""
        return [other for other in self.Names() if other != name and self.ParentOf(other) == name]


def Kind(path):
    extension = os.path.splitext(path)[1].lower()
    return {".jpg": "image", ".jpeg": "image", ".png": "image", ".glb": "model", ".json": "json", ".md": "text",
            ".txt": "text"}.get(extension, "file")


def Detail(thing, jobs=None):
    """Everything the page shows of one object."""
    summary = thing.Summary()
    for row, step in zip(summary["steps"], STEPS):
        files = []
        for key in step.outputs + [key for key in step.inputs if key in ("check_model", "bake_model", "sheet")]:
            path = thing.PathOf(key)
            exists = os.path.isfile(path)
            files.append({"key": key, "path": thing.FileOf(key), "kind": Kind(path), "exists": exists,
                          "version": int(os.path.getmtime(path)) if exists else 0,
                          "role": "output" if key in step.outputs else "input"})
        row["files"] = files
        if row["step"] == "ideas":
            # Each idea drawn, to pick from: its picture and when it was drawn.
            folder = thing.FileOf("ideas_folder")
            row["idea_files"] = []
            for idea in thing.Ideas():
                path = thing.PathOf("ideas_folder") + os.sep + idea + ".jpg"
                row["idea_files"].append({"name": idea, "path": folder + "/" + idea + ".jpg",
                                          "version": int(os.path.getmtime(path))})
        row["notes"] = thing.StateOf(row["step"])["notes"]
        row["free"] = row["step"] in FREE
    report = thing.PathOf("measure_report")
    if os.path.isfile(report):
        with open(report, encoding="utf-8") as file:
            summary["measure"] = json.load(file)
    summary["accepted"] = thing.data.get("accepted", [])
    # Whether its build is a recipe's graph, which the build step's node opens in the editor (combined-modelling.md
    # G3): the recipe's path, or None for a build script alone.  A set's build is one always (D37), its recipe
    # written there or reckoned from its parts.
    summary["recipe"] = thing.FileOf("recipe") if thing.HasGraph() else None
    # The step map's boxes, ports and places, which the editor draws as it draws the build's graph (D43).
    import combine
    summary["steps_graph"] = combine.StepsGraph(thing)
    summary["log"] = thing.data["log"][-40:]
    summary["jobs"] = jobs.Of(thing.name) if jobs else []
    return summary


def WhereOf(spaces):
    """The folder an object is read in, the project's own: its name and path, which a step's files are relative to."""
    return {"folder": os.path.basename(spaces.root), "root": spaces.root}


def Listing(spaces):
    """Every object of the project: its name, title, next step, set, where it is read, its steps' conditions, gates
    and whether each is made (the editor's project map reads which objects wait on the user from them), and its look
    when it has one."""
    found = []
    for name in spaces.Names():
        try:
            thing = Object.Load(name, spaces.root)
            summary = thing.Summary()
        except PipelineError:
            continue
        row = {"name": name, "title": summary["title"], "next": summary["next"], "where": WhereOf(spaces),
               "parent": summary["parent"], "parts": summary["parts"], "asset": summary["asset"],
               "kind": summary["kind"], "wall": summary["wall"], "size": summary["size"],
               "steps": [{"step": row["step"], "condition": row["condition"], "gate": row["gate"],
                          "made": row["made"]} for row in summary["steps"]]}
        # Its look, for the editor's list to show it small (project-flow.md M5 b): the path from the project's
        # folder, as a step's files give it, and when it was written.
        path = thing.PathOf("look")
        if os.path.isfile(path):
            row["look"] = {"path": thing.FileOf("look"), "version": int(os.path.getmtime(path))}
        # Its model as it is now, which the editor draws on its node in the look's place (modelling-pipeline.md
        # M6): the last one its bake wrote, else the one placed in the game, and when it was written.
        model = ModelOf(thing)
        if model is not None:
            row["model"] = model
        found.append(row)
    return found


def ModelOf(thing):
    """The newest model of an object, {path, version}: its bake's, else the one placed in the game; None for an
    object with neither yet."""
    for key in ("bake_model", "asset"):
        try:
            path = thing.PathOf(key)
        except PipelineError:
            continue
        if path.endswith(".glb") and os.path.isfile(path):
            return {"path": thing.FileOf(key), "version": int(os.path.getmtime(path))}
    return None


def Shown(spaces, thing, jobs=None):
    """Everything shown of one object, with the folder it was read in; a set with its parts' rows, a part with the
    set's look it is cut from."""
    detail = Detail(thing, jobs)
    detail["where"] = WhereOf(spaces)
    if thing.data.get("parent"):
        path = thing.PathOf("set_look")
        detail["set_look"] = {"path": thing.FileOf("set_look"), "exists": os.path.isfile(path),
                              "version": int(os.path.getmtime(path)) if os.path.isfile(path) else 0}
    else:
        rows = []
        for name in spaces.PartsOf(thing.name):
            try:
                summary = Object.Load(name, spaces.root).Summary()
            except PipelineError:
                continue
            rows.append({"name": name, "title": summary["title"], "next": summary["next"], "cut": summary["cut"],
                         "where": WhereOf(spaces), "budget": summary["budget"], "size": summary["size"],
                         "steps": [{"step": row["step"], "condition": row["condition"]} for row in summary["steps"]]})
        detail["parts"] = [row["name"] for row in rows]
        detail["part_rows"] = rows
    return detail


GRIDS = {}
GRIDS_LOCK = threading.Lock()


def ReadAsKey(data):
    """What of an object.json changes how its sheet is read (measure.ReadAs), as a cache key."""
    return {key: data.get(key) for key in ("drawn", "hole_differs", "solid", "hidden_views")}


def Grid(thing):
    """Each of the overall sheet's five measured views, read as the measure step reads them (measure.Calibrate):
    its box in the full-size sheet's pixels, its pixels a metre and where its metres start (an elevation's
    middle on its ground, the plan's middle), for the page's grid of centimetres.  The plan's scale is the
    elevations': its length is the front view's, whatever length was asked.  Kept until the sheet changes."""
    path = thing.PathOf("sheet_full")
    if not os.path.isfile(path):
        raise PipelineError("no overall sheet yet: " + thing.FileOf("sheet_full"))
    key = (path, os.path.getmtime(path), tuple(thing.data["size"]), thing.data["ground_mm"],
           json.dumps(ReadAsKey(thing.data), sort_keys=True))
    with GRIDS_LOCK:
        if key in GRIDS:
            return GRIDS[key]
    import measure
    from PIL import Image
    sheet = Image.open(path).convert("RGB")
    try:
        views = measure.Calibrate(sheet, thing.data["size"], thing.data["ground_mm"], **measure.ReadAs(thing.data))
    except SystemExit as failure:
        raise PipelineError("the sheet's views could not be read: {0}".format(failure))
    # The plan's length is the front's, or the back's where its set hides the front, else the length asked.
    front = views.get("front") or views.get("back")
    length = (front["box"][2] - front["box"][0]) / front["pixelsPerMetre"] if front else thing.data["size"][0]
    found = {}
    for view, numbers in views.items():
        x0, y0, x1, y1 = (int(value) for value in numbers["box"])
        pixels_per_metre = (x1 - x0) / length if view == "top" else numbers["pixelsPerMetre"]
        found[view] = {"box": [x0, y0, x1, y1], "pixelsPerMetre": round(pixels_per_metre, 1),
                       "origin": [(x0 + x1) / 2, y1 if view != "top" else (y0 + y1) / 2]}
    grid = {"size": list(sheet.size), "views": found}
    with GRIDS_LOCK:
        GRIDS[key] = grid
    return grid


NAME = re.compile(r"[a-z][a-z0-9_]{1,31}")


def Sized(size):
    """A real size: three numbers in metres, long, deep, high."""
    try:
        size = [float(value) for value in size or []]
    except (TypeError, ValueError):
        size = []
    if len(size) != 3 or not all(0.01 <= value <= 50.0 for value in size):
        raise PipelineError("its size is three numbers in metres: long, deep, high")
    return size


def MakeObject(spaces, name, title, size, budget, kind="prop"):
    """A new object, as the editor's panel's New object makes one: in the project, its name its
    folder's (a-z, 0-9, _) and no object's of the project already, its pictures' folder and its model following it (the
    toolbox's: toolbox, prop-toolbox; a vehicle's vehicle-<slug>), its brief's headings waiting for the user's
    answers."""
    name, title = str(name or "").strip(), str(title or "").strip()
    if not NAME.fullmatch(name):
        raise PipelineError("a name is 2 to 32 of a-z, 0-9 and _, starting with a letter")
    if not title:
        raise PipelineError("say what it is, as its title (\"the survey cone\")")
    size = Sized(size)
    budget = int(budget or 3000)
    if not 200 <= budget <= 20000:
        raise PipelineError("its triangle budget lies between 200 and 20000")
    if name in spaces.Names():
        raise PipelineError("object '{0}' exists already".format(name))
    slug = name.replace("_", "-")
    return Object.Create(name, title, slug, None, size, budget, root=spaces.root, kind=kind)


def MakePart(spaces, set_name, name, title, cut, size, budget):
    """A part of a set, its box dragged on the set's look (G82 k), made beside it."""
    name, title = str(name or "").strip(), str(title or "").strip()
    if set_name not in spaces.Names():
        raise PipelineError("no object '{0}' in {1}".format(set_name, spaces.root))
    whole = Object.Load(set_name, spaces.root)
    if not NAME.fullmatch(name):
        raise PipelineError("a name is 2 to 32 of a-z, 0-9 and _, starting with a letter")
    if not title:
        raise PipelineError("say what the part is, as its title (\"the office's roof\")")
    if name in spaces.Names():
        raise PipelineError("object '{0}' exists already".format(name))
    size = Sized(size)
    budget = int(budget or 3000)
    if not 200 <= budget <= 40000:
        raise PipelineError("a part's triangle budget lies between 200 and 40000")
    return Object.CreatePart(set_name, name, title, cut, size, budget, root=whole.root)
