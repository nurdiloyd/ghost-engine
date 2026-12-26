"""A project's objects as the editor's modelling panel shows them (modelling-pipeline.md M4 a, D9): the open
project's own, in its own folder.  No other worktree of its repository is searched (the user, 2026-12-09): an object
made in another worktree is that worktree's until its branch is merged.  The panel reads these through pipeline.py
(`list --json`, `detail <name> --json`).
"""
import json
import os
import re

from core import Object, PipelineError, STATE, STEPS, STEP_NAMES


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
    for row in summary["steps"]:
        step = STEPS[STEP_NAMES.index(row["step"])]
        files = []
        # What it makes, and the model and pictures it reads.
        keys = list(thing.OutputsOf(step))
        keys += [key for key in thing.InputsOf(step)
                 if key in ("look", "sheet", "build_model", "game_model") and key not in keys]
        if step.name == "model" and "original" not in keys:
            # No views are drawn of an object of several parts: the look it is made to is shown with it all the same.
            keys.append("original")
        made = len(thing.OutputsOf(step))
        for index, key in enumerate(keys):
            path = thing.PathOf(key)
            exists = os.path.isfile(path)
            files.append({"key": key, "path": thing.FileOf(key), "kind": Kind(path), "exists": exists,
                          "version": int(os.path.getmtime(path)) if exists else 0,
                          "role": "input" if index >= made and key in ("look", "original", "sheet", "build_model",
                                                                                   "game_model") else "output"})
        row["files"] = files
        if row["step"] == "design" and row["gate"] == "user":
            # Each idea drawn, to pick from: its picture and when it was drawn.
            folder = thing.FileOf("ideas_folder")
            row["idea_files"] = []
            for idea in thing.Ideas():
                path = thing.PathOf("ideas_folder") + os.sep + idea + ".jpg"
                row["idea_files"].append({"name": idea, "path": folder + "/" + idea + ".jpg",
                                          "version": int(os.path.getmtime(path))})
        # What a press may run, for nothing: a design only until its brief stands, since its ideas are drawn.
        row["free"] = row["step"] != "design" or row["gate"] == "numbers" or thing.MadeNow("brief")[0] != "passed"
    # The step map's boxes, ports and places.
    import maps
    summary["steps_graph"] = maps.Steps(thing)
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


# ---- the objects' map
# Where the user put the boxes of the Modelling node's map of its objects: beside the objects, in their folder.
OBJECTS_MAP = "objects-map.json"
# The map's boxes that are no object: + New and Assets.
MAP_BOXES = ("new", "assets")


def ObjectsMapPath(root):
    import project
    return os.path.join(project.PathIn(root, project.Settings(root)["objects"]), OBJECTS_MAP)


def ObjectsMapNames(spaces):
    """The boxes of the objects' map: every object, a set's parts among them (they stand on the set's own map of its
    parts), then + New and Assets."""
    return list(spaces.Names()) + list(MAP_BOXES)


def ReadObjectsMap(root):
    """Where the user put the objects' map's boxes ({box: [across, down]}, in the map's units)."""
    import maps
    return maps.Read(ObjectsMapPath(root))


def MoveOnObjectsMap(spaces, places=None, name=None, at=None, of=None):
    """Boxes of the objects' map moved (maps.Move); every one given back is that map's own, or, with of, the ones of
    that set's parts, on the set's map of them."""
    import maps
    path = ObjectsMapPath(spaces.root)
    names = ObjectsMapNames(spaces)
    if places is None and name is None and at is None:
        parts = {box for box in names if box not in MAP_BOXES and spaces.ParentOf(box) in names}
        back = [box for box in maps.Read(path)
                if (box in parts and spaces.ParentOf(box) == of if of else box not in parts)]
        moved = {"moved": sorted(box for box in back if box in names), "at": maps.Read(path)}
        for box in back:
            moved["at"] = maps.Move(path, names + back, name=box)["at"]
        return dict(moved, map=os.path.relpath(path, spaces.root).replace(os.sep, "/"))
    return dict(maps.Move(path, names, places, name, at),
                map=os.path.relpath(path, spaces.root).replace(os.sep, "/"))


def ModelOf(thing):
    """The newest model of an object, {path, version}: the game's, else its build's, else the one placed in the
    game; None for an object with none yet."""
    for key in ("game_model", "build_model", "asset"):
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
    parts = spaces.PartsOf(thing.name)
    if parts or not thing.data.get("parent"):
        rows = []
        for name in parts:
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


def MakeObject(spaces, name, title, size, budget=None, kind="prop"):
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
    if name in spaces.Names():
        raise PipelineError("object '{0}' exists already".format(name))
    slug = name.replace("_", "-")
    return Object.Create(name, title, slug, None, size, budget, root=spaces.root, kind=kind)


def MakePart(spaces, set_name, name, title, cut, size, budget=None):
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
    return Object.CreatePart(set_name, name, title, cut, size, budget, root=whole.root)
