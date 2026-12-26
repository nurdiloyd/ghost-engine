"""The modelling pipeline's core: an object made in steps, each with its gate.

An object is a folder beside its build script, <the project's objects>/<name>/ (project.py), and a state file there,
object.json: what the object is (its size), where each of its files lies, and its steps
in order, each with its outputs, its numbers and how it passed.

    design    what the object is, written from the game's documents and     passes on the user's pick
              the user's answers (brief); and candidate looks drawn from
              it, the one the user picks what the model is made to (look)
    model     its shape: its modelling, of however many parts it is made:    passes on the user's words
              one, the look from up to three other sides, those that
              matter for it, drawn from it (views), and the build script
              run at full detail, its maps baked (build); or several,
              each through this same shape; and those put together
              (assemble).  Then the model the game draws, the full one
              or one cut to the triangles its agent asked for, rigged
              and animated where it needs it (prepare)
    place     the model in the game                                         passes on the user's words

The user's word is asked three times, once a step.  Every model is made of parts: one is the object itself, and
several make it a set, each part an object of its own, which may be of several parts too.  A set's parts have their
set's design, cut from its look, and are passed as their set: a part's steps pass once they are made.  What the first two steps are
made of (MAKES) each stands until a file it saw changes; a run makes what does not stand.

A step may be run or passed only when every step before it has passed and is fresh. A step is fresh while its inputs
and outputs are as they were when it passed (their SHA-1s are kept), so running a step again, or editing a file it
read, makes it and the steps after it stale without anything having to remember to say so.

Nothing here runs a tool: the runners are handed in (runners.py), so the rules can be tested alone.
"""
import datetime
import hashlib
import json
import os
import shutil

import placing
import project

STATE = "object.json"
FORMAT = 4
TEXT = {".md", ".txt", ".json", ".py"}


class Step:
    def __init__(self, name, gate, inputs, outputs, says):
        self.name = name
        self.gate = gate            # "user", or "numbers": passed once it is made
        self.inputs = inputs        # names in the object's files; a step of makes has theirs (MAKES)
        self.outputs = outputs
        self.says = says


STEPS = [
    Step("design", "user", [], [], ""),
    Step("model", "user", [], [], ""),
    Step("place", "user", ["game_model"], ["asset"],
         "the model put into the project's models, and seen in the game"),
]
STEP_NAMES = [step.name for step in STEPS]


class Make:
    def __init__(self, step, inputs, outputs, says, are="is"):
        self.step = step
        self.inputs = inputs
        self.outputs = outputs
        self.says = says
        self.are = are


# What a step is made of, in order: what each reads and what it writes.  The views keep the look itself beside those drawn of it (the original), and what comes after them
# reads that and not the look.
MAKES = {
    "brief": Make("design", [], ["brief"],
                  "what the object is, written from the game's documents and the user's answers"),
    "look": Make("design", ["brief", "ideas_prompt"], ["ideas"],
                 "candidate looks drawn from it at 1K, the object alone: the one the user picks is what the model is made to"),
    "views": Make("model", ["look", "sheet_prompt"], ["original", "sheet_full", "sheet"],
                  "the look, and it from up to three other sides, those that matter for the object, drawn from it", "are"),
    "build": Make("model", ["original", "sheet", "measures", "script", "kit", "kit_helpers"],
                  ["build_stats", "build_model"], "the model built at full detail, its maps baked"),
    "assemble": Make("model", ["assembly"], ["build_stats", "build_model"], "its parts' models put together"),
    "prepare": Make("model", ["assembled_model", "script", "kit", "kit_helpers"],
                    ["game_stats", "game_model"],
                    "the model the game draws: the full one itself, or one cut to the triangles object.json's "
                    "\"budget\" asks for, rigged and animated by the project's rig where it needs it"),
}
# What a model's shape is made of, the whole's and each part's alike: its modelling, its parts put together.  Of one
# part it is modelled from views drawn of it; the modelling of an object of several is the shape of each of them, and
# no views are drawn of the whole.
SHAPE = ("views", "build", "assemble")
# The makes a paid model draws: run only when the user has allowed it.
DRAWN = ("look", "views")

# ---- an object.json of the steps before (format 1), carried over as it is read
# Its files' names then and now.
CARRIED_FILES = {"bake": "build_folder", "bake_stats": "build_stats", "bake_model": "build_model",
                 "optimize": "game_folder", "optimize_stats": "game_stats", "optimize_model": "game_model",
                 "parts": "breakdown"}
# What its log says of these steps is kept under the step that does their work now; of the others, dropped.
CARRIED_STEPS = {"ideas": "look", "sheet": "views", "bake": "build", "optimize": "game"}


def Blank():
    return {"status": "pending", "runs": 0}


def Gathered(data, is_set):
    """An object.json of format 2 or 3 as this pipeline reads it: its brief and its look one design; its views, its
    build and what the game draws one model.  What passed stays passed; it had a step of its own where the model was laid
    beside the look, whose word is the model's now, but a part's, which nothing reads; and a set's game model is its
    parts'."""
    steps = data["steps"]
    own = data.get("own_design") or not data.get("parent")

    def Whole(pieces, numbers):
        """The pieces' states as one, each a (state, its makes' prints): passed when all are, by the user's words
        where they gave any, else as the first that is not."""
        states = [state for state, made in pieces]
        said = [state for by in ("history", "user") for state in states if (state.get("passed") or {}).get("by") == by]
        whole = dict(next((state for state in states if state["status"] != "passed"), (said or states)[-1]))
        whole["runs"] = sum(state["runs"] for state in states)
        # What the user wrote on them once stays in the record.
        notes = [note for state in states for note in state.get("notes", [])]
        if notes:
            whole["notes"] = notes
        whole["made"] = {make: prints for state, made in pieces if state["status"] == "passed"
                         for make, prints in made.items() if make in MAKES}
        whole["numbers"] = numbers
        whole.pop("fingerprint", None)
        if whole["status"] == "passed":
            whole["fingerprint"] = {key: digest for state, made in pieces
                                    for key, digest in state.get("fingerprint", {}).items()}
        return whole

    def Piece(name, make):
        state = steps.pop(name, None) or Blank()
        return state, {make: state.get("fingerprint", {})}

    design = [Piece("brief", "brief"), Piece("look", "look")]
    steps["design"] = Whole(design if own else design[1:], dict(design[1][0].get("numbers", {})))
    if data["format"] == 2:
        views, build, review, game = (Piece(name, make) for name, make in (
            ("views", "views"), ("build", "build"), ("review", None), ("game", "prepare")))
        numbers = dict(build[0].get("numbers", {}))
        if views[0].get("numbers"):
            numbers["sheet"] = views[0]["numbers"]
        pieces = [views, build] + ([] if data.get("parent") else [review])
    else:
        model, game = steps.pop("model", None) or Blank(), Piece("prepare", "prepare")
        numbers = dict(model.get("numbers", {}))
        pieces = [(model, model.get("made", {}))]
    if game[0].get("numbers") and not is_set:
        numbers["game"] = game[0]["numbers"]
    steps["model"] = Whole(pieces if is_set else pieces + [game], numbers)
    named = {name: make.step for name, make in MAKES.items()}
    named["game"] = named["review"] = "model"
    data["log"] = [dict(entry, step=named.get(entry.get("step"), entry.get("step"))) for entry in data.get("log", [])]
    data["format"] = FORMAT


def Carried(data):
    """A format 1 object.json as format 2 had it: its ideas and look one look, its sheet its views, its build
    and bake one build, its optimize its game's model; its split, close-ups, breakdown,
    measure and match no steps of their own.  What passed stays passed."""
    old = data["steps"]
    if "parts" in old and "breakdown" not in old:
        old["breakdown"] = old.pop("parts")
    part = bool(data.get("parent"))

    def Prints(state):
        found = {}
        for key, digest in state.get("fingerprint", {}).items():
            if key.startswith("part:"):
                _, name, inner = key.split(":", 2)
                if inner == "check_model":
                    continue
                inner = {"bake_model": "assembled_model", "match_model": "assembled_model"}.get(inner, inner)
                key = "part:{0}:{1}".format(name, inner)
            found[CARRIED_FILES.get(key, key)] = digest
        return found

    def State(name):
        state = dict(old.get(name) or Blank())
        if "fingerprint" in state:
            state["fingerprint"] = Prints(state)
        return state

    def Joined(first, second):
        """Two steps' states as one: passed when both were, else as the first that was not."""
        whole = dict(second if first["status"] == "passed" else first)
        whole["runs"] = second["runs"] or first["runs"]
        notes = first.get("notes", []) + second.get("notes", [])
        if notes:
            whole["notes"] = notes
        whole["numbers"] = dict(first.get("numbers", {}), **second.get("numbers", {}))
        if whole["status"] == "passed":
            whole["fingerprint"] = dict(first.get("fingerprint", {}), **second.get("fingerprint", {}))
        return whole

    new = {name: Blank() for name in ("brief", "look", "views", "build", "review", "game", "place")}
    new["brief"] = State("brief")
    if "brief" not in old and (old.get("look") or Blank())["status"] == "passed" and not part:
        # Designed before its brief was a step.
        new["brief"] = {"status": "passed", "runs": 0, "why": "", "fingerprint": {},
                        "passed": {"by": "history", "date": (old["look"].get("passed") or {}).get("date", Today())}}
    ideas, look = State("ideas"), State("look")
    if part and not data.get("own_design"):
        new["look"] = look
    elif look["status"] == "passed" and "ideas" not in old:
        new["look"] = look
    else:
        new["look"] = Joined(ideas, look)
        if new["look"]["status"] == "passed":
            new["look"]["passed"] = ideas["passed"] if ideas["passed"].get("by") == "user" else look["passed"]
        new["look"]["runs"] = ideas["runs"]
    new["views"] = State("sheet")
    new["build"] = Joined(State("build"), State("bake"))
    new["review"], new["game"], new["place"] = State("review"), State("optimize"), State("place")
    for key in ("build_model", "match_model"):
        # What the game's model was cut from, whichever file that was.
        if key in new["game"].get("fingerprint", {}):
            new["game"]["fingerprint"]["assembled_model"] = new["game"]["fingerprint"].pop(key)
    built, optimize = old.get("build") or Blank(), old.get("optimize")
    # Built as the game draws it before there was a step for it, or cut before its bake: its build is the game's model.
    if (optimize is None and built["status"] == "passed") or (optimize or {}).get("status") == "passed" and (
            (optimize.get("passed") or {}).get("by") == "history" or "check_model" in optimize.get("fingerprint", {})):
        data["game_is_build"] = True
        new["game"] = {"status": "passed", "runs": (optimize or Blank())["runs"], "why": "",
                       "fingerprint": {}, "numbers": (optimize or {}).get("numbers", {}),
                       "passed": {"by": "history", "date": ((optimize or built).get("passed") or {}).get("date", Today())}}
    # A set's part whose model was made twice, as drawn and then to the set's joints: the second is the one its set
    # and its game took.
    match = old.get("match") or Blank()
    if part and match["status"] == "passed" and (match.get("passed") or {}).get("by") != "history" and \
            (match.get("passed") or {}).get("choice") != "none":
        data["joined"] = True
    data["steps"] = new
    data["format"] = 2
    data["files"] = {CARRIED_FILES.get(key, key): value for key, value in data.get("files", {}).items()}
    for name in ("outline_mm", "accepted", "sheet_reference"):
        data.pop(name, None)
    log = []
    for entry in data.get("log", []):
        name = CARRIED_STEPS.get(entry.get("step"), entry.get("step"))
        if name in ("split", "closeups", "breakdown", "parts", "measure", "match"):
            continue
        log.append(dict(entry, step=name))
    data["log"] = log
    return data


# Where an object's files lie unless its object.json says otherwise.  {object} is its folder, {images} its pictures
# (kept in git), {drafts} its drafts (out of git), {concepts} the project's breakdowns, {models} the game's models,
# {kit} and {kit_helpers} the build scripts' kit, {asset} the model's name in the game: the folders are the
# project's (modelling.json, project.py).
DEFAULT_FILES = {
    "brief": "{object}/brief.md",
    "ideas_prompt": "{object}/prompts/ideas.txt",
    "ideas": "{images}/ideas.jpg",
    "ideas_folder": "{images}/ideas",
    "look": "{images}/look-crop.jpg",
    "sheet_prompt": "{object}/prompts/sheet.txt",
    "sheet_full": "{drafts}/turn.jpg",
    "sheet": "{images}/turn.jpg",
    "views": "{images}/views",
    "breakdown": "{concepts}/{slug}-parts.md",
    "script": "{object}/build.py",
    "steps_map": "{object}/steps-map.json",
    "measures": "{object}/measures.json",
    "kit": "{kit}",
    "kit_helpers": "{kit_helpers}",
    "logs": "{drafts}/logs",
    "check": "{drafts}/check",
    "joints": "{drafts}/check/joints.json",
    "joined_model": "{drafts}/match/{asset}.glb",
    "build_folder": "{drafts}/build",
    "build_stats": "{drafts}/build/stats.json",
    "build_model": "{drafts}/build/{asset}.glb",
    "game_folder": "{drafts}/optimize",
    "game_stats": "{drafts}/optimize/stats.json",
    "game_model": "{drafts}/optimize/{asset}.glb",
    "rigged": "{drafts}/rigged.glb",
    "assembly": "{object}/assembly.json",
    "asset": "{models}/{asset}.glb",
}


# A part's design files, which are its set's (G82 k).
SET_FILES = ("brief", "ideas_prompt", "ideas", "ideas_folder")

# The heading of an older set's breakdown under which its joints are written, as a ```json block (Joints).
JOINTS_HEADING = "Joints"


class PipelineError(Exception):
    pass


def CheckCut(cut, look):
    """A part's cut of its set's look: [left, top, right, bottom] in the look's pixels, inside the picture."""
    try:
        cut = [int(round(float(value))) for value in cut]
    except (TypeError, ValueError):
        raise PipelineError("a cut is four numbers: left, top, right, bottom, in the set's look's pixels")
    if len(cut) != 4 or cut[0] < 0 or cut[1] < 0 or cut[2] <= cut[0] or cut[3] <= cut[1]:
        raise PipelineError("a cut is left, top, right, bottom in pixels, right of left and below top: {0}".format(cut))
    if os.path.isfile(look):
        try:
            from PIL import Image
        except ImportError:
            return cut
        with Image.open(look) as picture:
            width, height = picture.size
        if cut[2] > width or cut[3] > height:
            raise PipelineError("the cut {0} goes past the set's look, {1} x {2}".format(cut, width, height))
    return cut


PARENTS = {}            # each object.json's set, as it was read: {path: ((time, size), parent)}


def ParentOf(path):
    """The set an object.json says its object is a part of, or None; read again only once the file has changed."""
    try:
        facts = os.stat(path)
        stamp = (facts.st_mtime_ns, facts.st_size)
        if PARENTS.get(path, (None,))[0] != stamp:
            with open(path, encoding="utf-8") as file:
                PARENTS[path] = (stamp, json.load(file).get("parent"))
        return PARENTS[path][1]
    except (OSError, ValueError):
        return None


def Today():
    return datetime.date.today().isoformat()


def Now():
    return datetime.datetime.now().replace(microsecond=0).isoformat()


class Object:
    """One object's state, read from and written to its object.json under a repository root."""

    def __init__(self, root, name, data):
        self.root = root
        self.name = name
        self.data = data
        self.hashes = {}          # a file's SHA-1 while its time and size stay as they were
        self.whole = None         # a part's set, read when first needed
        self.parts = None         # a set's parts' names, read when first needed
        self.loaded = {}          # a set's parts, read when their files are first needed

    # ---- where things are
    @staticmethod
    def FolderOf(root, name):
        root = root or project.Root()
        return os.path.join(project.PathIn(root, project.Settings(root)["objects"]), name)

    @classmethod
    def Load(cls, name, root=None):
        root = root or project.Root()
        path = os.path.join(cls.FolderOf(root, name), STATE)
        if not os.path.exists(path):
            raise PipelineError("no object '{0}': {1} is missing (pipeline.py new)".format(name, path))
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
        if data.get("format") not in (1, 2, 3, FORMAT):
            raise PipelineError("{0}: format {1}, this pipeline reads {2}".format(path, data.get("format"), FORMAT))
        made = cls(root, name, data)
        was = data["format"]
        if was == 1:
            Carried(data)
        if was < FORMAT:
            Gathered(data, made.IsSet())
            made.Kept(was)
        # A step added to the pipeline since the file was written starts as new.
        data["steps"] = {step.name: data["steps"].get(step.name) or Blank() for step in STEPS}
        for state in data["steps"].values():
            if state["status"] == "rejected":
                # Sent back with a note, which was a state of its own once: it is to be made again.
                state["status"] = "pending"
        return made

    def Kept(self, was):
        """The prints a carried object's steps and makes keep: those of files they still read or write."""
        for step in STEPS:
            state = self.data["steps"].get(step.name) or Blank()
            if "fingerprint" in state and was == 1:
                known = set(self.InputsOf(step) + self.OutputsOf(step)) | {"cut"}
                state["fingerprint"] = {key: digest for key, digest in state["fingerprint"].items()
                                        if key in known or key.startswith("choice:")}
            for make, prints in state.get("made", {}).items():
                known = [key for keys in self.MadeOf(make) for key in keys] + ["cut"] + (["joints"] if was > 1 else [])
                state["made"][make] = {key: digest for key, digest in prints.items() if key in known}

    @classmethod
    def AssetOf(cls, kind, slug, root=None):
        """An object's model's name in the game unless it is given one: its kind's in modelling.json ("kinds"), else
        vehicle-<slug> for a vehicle (its place step writes vehicle-<model>-<part>.glb, place_vehicle.py),
        tool-<slug> for a hand tool (place_tool.py), character-<slug> for a character (its project's character
        tool writes it), else prop-<slug>."""
        pattern = project.Kind(kind, root).get("asset")
        if pattern:
            return pattern.replace("{slug}", slug)
        return {"vehicle": "vehicle-", "tool": "tool-", "character": "character-"}.get(kind, "prop-") + slug

    @classmethod
    def Create(cls, name, title, slug, asset, size, budget=None, texture=None, root=None, brief=True,
               kind="prop"):
        """A new object at its brief.  Its kind (Sands' D249, G88 b) says what it starts with: its model's name
        when none is given (AssetOf), its brief's headings and its ideas'
        style and light (modelling.json's "kinds"); a vehicle's model is placed as its parts, its body the
        asset (place_vehicle.py).  A budget and a texture are its agent's own choice, written when one is given:
        how many triangles the game's model is cut to, and its maps' size, its build script's own unless said."""
        root = root or project.Root()
        if kind not in project.KINDS:
            raise PipelineError("no kind '{0}': the kinds are {1}".format(kind, ", ".join(project.KINDS)))
        said = project.Kind(kind, root)
        asset = asset or cls.AssetOf(kind, slug, root)
        if kind == "vehicle" and not asset.startswith("vehicle-"):
            raise PipelineError("a vehicle's model is vehicle-<its name>, as its place step writes its parts "
                                "(vehicle-<name>-body.glb ...): not '{0}'".format(asset))
        template = cls.BriefTemplate(kind, root)
        if said.get("brief") and not os.path.isfile(template):
            raise PipelineError("modelling.json's kinds.{0}.brief names {1}, which is not there".format(
                kind, said["brief"]))
        folder = cls.FolderOf(root, name)
        if os.path.exists(os.path.join(folder, STATE)):
            raise PipelineError("object '{0}' exists already".format(name))
        data = {
            "format": FORMAT,
            "name": name,
            "title": title,
            "kind": kind,
            "slug": slug,
            "asset": asset,
            "size": [float(value) for value in size],
            "files": {},
            "steps": {step.name: Blank() for step in STEPS},
            "log": [],
        }
        if budget:
            data["budget"] = int(budget)
        if texture:
            data["texture"] = int(texture)
        if kind == "vehicle":
            # The game draws a vehicle of parts (body, wheel, broom, steering, glass): its body is its asset.
            data["files"]["asset"] = "{models}/{asset}-body.glb"
        made = cls(root, name, data)
        made.Log("new", "made", **({"kind": kind} if kind != "prop" else {}))
        made.Save()
        # What pipeline.py outline reads off the sheet for the build; empty until then.
        with open(made.PathOf("measures"), "w", encoding="utf-8", newline="\n") as file:
            file.write("{}\n")
        # The brief's headings, for the answers the user gives (templates/brief.md, or the kind's own).
        if brief and os.path.exists(template):
            with open(made.PathOf("brief"), "w", encoding="utf-8", newline="\n") as file:
                file.write(cls.BriefText(template, title, root))
        return made

    def Ideas(self):
        """The candidate looks drawn so far, in the order drawn: idea-01, idea-02, ..."""
        folder = self.PathOf("ideas_folder")
        if not os.path.isdir(folder):
            return []
        return sorted(name[:-4] for name in os.listdir(folder) if name.startswith("idea-") and name.endswith(".jpg"))

    def Chosen(self):
        """The idea the user picked, while the look stands passed on it; a part's is its set's."""
        if self.SetsDesign():
            return self.Whole().Chosen()
        state = self.StateOf("design")
        return (state.get("passed") or {}).get("choice") if state.get("status") == "passed" else None

    def Unanswered(self):
        """The brief's headings nothing is written under yet: each still as its kind's template has it."""
        path = self.PathOf("brief")
        if not os.path.isfile(path):
            return ["(no brief)"]

        def Sections(text):
            found, heading = {}, None
            for line in text.replace("\r\n", "\n").split("\n"):
                if line.startswith("## "):
                    heading = line[3:].strip()
                    found[heading] = []
                elif heading is not None:
                    found[heading].append(line.strip())
            return {heading: " ".join(line for line in lines if line) for heading, lines in found.items()}

        with open(path, encoding="utf-8") as file:
            written = Sections(file.read())
        template = self.BriefTemplate(self.data.get("kind", "prop"), self.root)
        asked = Sections(self.BriefText(template, self.data["title"], self.root)) if os.path.isfile(template) else {}
        return [heading for heading, body in asked.items()
                if heading in written and body and written[heading] == body]

    @staticmethod
    def BriefTemplate(kind, root):
        said = project.Kind(kind, root)
        if said.get("brief"):
            return project.PathIn(root, said["brief"])
        return os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates", "brief.md")

    @staticmethod
    def BriefText(template, title, root):
        with open(template, encoding="utf-8") as file:
            return file.read().replace("{title}", title).replace("{palette}", project.Settings(root)["palette"])

    # ---- a set and its parts (G82 k): one look, several models
    @classmethod
    def CreatePart(cls, set_name, name, title, cut, size, budget=None, texture=None, root=None,
                   look=None):
        """A part of a set: an object of its own, whose look is a cut of the set's look, or (look) a picture of its
        own the user approved outside the pipeline (the office campus's buildings, each drawn and approved alone).
        Its brief is the set's; its look is cut from the set's, or copied from its picture (the design step,
        by itself), and turns stale when the set's look, the cut or the picture changes, and every step after it with
        it.  From its views on, it is an object like any other, and may have parts itself, but that it is passed as its
        set."""
        root = root or project.Root()
        whole = cls.Load(set_name, root)
        if whole.Condition("design")[0] != "passed":
            raise PipelineError("{0}'s design has not passed: a part's is cut from it".format(set_name))
        if (cut is None) == (look is None):
            raise PipelineError("a part's look is either its cut of the set's look or a picture of its own, one of them")
        if look is not None:
            look = look.replace("\\", "/")
            if os.path.isabs(look):
                look = os.path.relpath(look, root).replace("\\", "/")
            if look.startswith("..") or not os.path.isfile(os.path.join(root, *look.split("/"))):
                raise PipelineError("no picture {0} in the repository for the part's look".format(look))
        else:
            cut = CheckCut(cut, whole.PathOf("look"))
        slug = name.replace("_", "-")
        made = cls.Create(name, title, slug, "prop-" + slug, size, budget, texture, root=root,
                          brief=False)
        made.data["parent"] = set_name
        if look is not None:
            made.data["look_source"] = look
        else:
            made.data["cut"] = cut
        made.Log("new", "part of " + set_name, **({"look": look} if look is not None else {"cut": cut}))
        made.Save()
        return made

    def SetKind(self, kind):
        """What the object is, said again (an object made before kinds, the office campus a building): nothing
        it made changes, and nothing turns stale; only what is done with it from now (its place)."""
        if kind not in project.KINDS:
            raise PipelineError("no kind '{0}': the kinds are {1}".format(kind, ", ".join(project.KINDS)))
        if kind == "vehicle" and not self.data["asset"].startswith("vehicle-"):
            raise PipelineError("a vehicle's model is vehicle-<its name>: {0}'s is {1}".format(
                self.name, self.data["asset"]))
        was = self.data.get("kind", "prop")
        self.data["kind"] = kind
        self.Log("kind", "{0}, where {1}".format(kind, was))
        self.Save()

    def SetWall(self, wall):
        """Whether the model stands as a wall where it is placed: the editor's place_model makes a box the size of
        it beside it, which a game may take as a wall (Sands' G88 c: the campus's archive and water wings).  A
        mark on the object, read by nothing it makes, so nothing turns stale."""
        self.data["wall"] = bool(wall)
        self.Log("wall", "a wall" if wall else "no wall")
        self.Save()

    @classmethod
    def Adopt(cls, set_name, name, root=None):
        """An object made on its own, its design its own (brief and look passed in it), taken in as a part of
        a set: nothing of it changes but that the set's build puts its model where the assembly says.  The office
        campus's building was modelled before its campus became a set."""
        root = root or project.Root()
        whole = cls.Load(set_name, root)
        thing = cls.Load(name, root)
        if thing.data.get("parent"):
            raise PipelineError("{0} is a part of {1} already".format(name, thing.data["parent"]))
        if whole.Top().name == name:
            raise PipelineError("a set is not its own part" if name == set_name else
                                "{0} is a part of {1}: it cannot hold it too".format(set_name, name))
        thing.data["parent"] = set_name
        thing.data["own_design"] = True
        thing.Log("new", "taken in as a part of " + set_name)
        thing.Save()
        return thing

    def SetsDesign(self):
        """A part whose brief and look are its set's (made as a part), not one taken in with a design of its own."""
        return bool(self.data.get("parent")) and not self.data.get("own_design")

    def Whole(self):
        """The set this object is a part of, or None."""
        parent = self.data.get("parent")
        return Object.Load(parent, self.root) if parent else None

    def Top(self):
        """The outermost set this object is a part of, however deep; itself, of none."""
        whole = self
        while whole.data.get("parent"):
            whole = whole.Whole()
        return whole

    def Parts(self):
        """The parts made of this object, in this checkout, in name order (read once an instance): none, when it is of
        one part, itself."""
        if self.parts is not None:
            return list(self.parts)
        found = []
        for name in Object.All(self.root):
            if name == self.name:
                continue
            if ParentOf(os.path.join(Object.FolderOf(self.root, name), STATE)) == self.name:
                found.append(name)
        self.parts = found
        return list(found)

    def IsSet(self):
        """Whether the object is made of several parts, each an object of its own; a part may be."""
        return bool(self.Parts())

    # ---- the steps an object has, and who passes each
    def Steps(self):
        """The names of the object's steps, in order.  A part is placed by its set's place when that takes the parts
        whole (a vehicle's rig)."""
        if self.data.get("parent") and self.Top().data.get("kind") == "vehicle":
            return ["design", "model"]
        return list(STEP_NAMES)

    # ---- what a step is made of
    def Makes(self, step):
        """What one of the object's steps makes, in order.  A part has its set's brief; an object of one part is built
        from its views, one of several is its parts put together, each through its own shape first, and then prepared
        for the game: its game model is theirs.  What passed on views drawn of the whole before it had parts keeps
        them until it is made again."""
        none = {"brief"} if self.SetsDesign() else set()
        none |= {"build"} if self.IsSet() else {"assemble"}
        state = self.data["steps"]["model"]
        if self.IsSet() and not (state["status"] == "passed" and "views" in state.get("made", {})):
            none.add("views")
        return [name for name, make in MAKES.items() if make.step == step and name not in none]

    def IsDrawn(self, make):
        """Whether a make is drawn by a paid model: a part's look is cut from its set's, for nothing."""
        return make in DRAWN and not (make == "look" and self.SetsDesign())

    def MadeOf(self, make):
        """What a make reads and writes.  A part's look reads the set's look (and is watched for its cut), or its own
        picture; a set is put together of each part's model, and rigged as it stands so; an older object's build
        may be the game's model itself.  The rigged model is made outside the pipeline, once the game's model is
        there, and named in object.json: prepare takes it in."""
        inputs, outputs = MAKES[make].inputs, MAKES[make].outputs
        rigged = ["rigged"] if self.IsRigged() else []
        if make == "look" and self.SetsDesign():
            return ["look_source" if self.data.get("look_source") else "set_look"], ["look"]
        if make == "assemble":
            return inputs + ["part:{0}:assembled_model".format(part) for part in self.Parts()], outputs
        if make == "prepare" and (self.IsSet() or self.data.get("game_is_build")):
            return ["build_model"], rigged
        return inputs, outputs + rigged if make == "prepare" else outputs

    def MadePrints(self, make):
        """The SHA-1 of each file a make reads and writes, of the cut a part's look is and of the joints a part is
        built to."""
        inputs, outputs = self.MadeOf(make)
        prints = {key: self.HashOf(self.PathOf(key)) for key in inputs + outputs}
        if make == "look" and self.SetsDesign() and self.data.get("cut"):
            prints["cut"] = self.CutPrint()
        if make == "build" and self.HasJoints():
            # Built to its set's joints: the joints changed, it is built again.
            prints["joints"] = self.JointsPrint()
        if make == "prepare" and self.data.get("budget") and not self.IsSet():
            prints["budget"] = str(self.data["budget"])
        return prints

    def CutPrint(self):
        return hashlib.sha1(json.dumps(self.data.get("cut")).encode("utf-8")).hexdigest()

    def MadeNow(self, make):
        """Whether a make stands as it was made: 'passed', 'pending' (not made yet), 'stale' or 'absent', and why."""
        made = self.StateOf(MAKES[make].step).get("made", {})
        if make == "prepare" and self.IsSet():
            waiting = self.PartsWithout("prepare")
            if waiting or not self.IsRigged():
                return ("pending", "not made yet for " + ", ".join(waiting)) if waiting else ("passed", "")
        # A set's parts were put together by its build once.
        stored = made.get("build" if make == "assemble" and make not in made else make)
        if stored is None:
            return "pending", "not made yet"
        now = self.MadePrints(make)
        condition, why = self.Since(stored, now)
        if condition == "passed" and make == "assemble":
            waiting = self.PartsWithout("build")
            if waiting:
                return "stale", "modelled again first: " + ", ".join(waiting)
        if condition == "passed" and "rigged" in now and now["rigged"] != stored.get("rigged", ""):
            return "stale", "its rigged model, {0}, is not taken in yet: run it once the game's model is rigged".format(
                self.FileOf("rigged"))
        return condition, why

    def Shaped(self):
        """Whether the object's shape stands: its build, or its parts put together."""
        return self.MadeNow("assemble" if self.IsSet() else "build")

    def WaitsForItsSet(self, make):
        """Whether a part's make waits for its set to be put together, and the sets that one is a part of, of its shape
        as it is now: what the game draws of it is made once the whole has been seen to fit."""
        whole = self.Whole() if make == "prepare" else None
        while whole:
            if whole.MadeNow("assemble")[0] != "passed":
                return True
            whole = whole.Whole()
        return False

    def GameStands(self):
        """Whether the model the game draws stands as it was made, whatever is said of its rig: a set's is its parts'."""
        stored = self.StateOf("model").get("made", {}).get("prepare")
        return self.IsSet() or stored is not None and self.Since(
            {key: digest for key, digest in stored.items() if key != "rigged"}, self.MadePrints("prepare"))[0] == "passed"

    def Unmade(self, makes):
        """The first of the makes that does not stand, told in words, or None."""
        for make in makes:
            condition, why = self.MadeNow(make)
            if condition != "passed":
                return "its {0} {1} {2}: {3}".format(make, MAKES[make].are, condition, why)
        return None

    def Says(self, step):
        """What one of the object's steps is, in words: what each of its makes is."""
        said = {"look": "the part's look: its cut of its set's, or a picture of its own"} if self.SetsDesign() else {}
        return "; ".join(said.get(make, MAKES[make].says) for make in self.Makes(step.name)) or step.says

    def IsRigged(self):
        """Whether a rigged model is named for the object: a character's in its "character", any other's among its
        files (pipeline.py file <name> rigged <path>).  A part has none, its set is rigged whole."""
        return not self.data.get("parent") and bool(self.data["files"].get("rigged") or self.Animated())

    def Animated(self):
        """The file object.json's "character" says its rig wrote, or None."""
        said = self.data.get("character")
        return said.get("animated") if isinstance(said, dict) else None

    def Gate(self, name):
        """What passes a step of this object: the user, but for a part of a set, whose steps pass once they are made."""
        if self.data.get("parent") and (name != "design" or self.SetsDesign()):
            return "numbers"
        return STEPS[STEP_NAMES.index(name)].gate

    def HasJoints(self):
        """Whether the object is a part of a set that has joints: its build script is told them (--match)."""
        if not self.data.get("parent"):
            return False
        return self.Whole().Joints() is not None

    def Joints(self):
        """A set's joints: the numbers every part meets where it joins another (a scale, a kerb's height, a bed's
        level, in metres), written once in its assembly.json under "joints" (an older set's, in its breakdown as a
        ```json block under a heading "Joints").  None when it has none."""
        path = self.PathOf("assembly")
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as file:
                joints = json.load(file).get("joints")
            if joints is not None:
                if not isinstance(joints, dict) or not joints:
                    raise PipelineError("{0}'s joints are a JSON object of named numbers: {1}".format(
                        self.name, self.FileOf("assembly")))
                return joints
        path = self.PathOf("breakdown")
        if not os.path.isfile(path):
            return None
        with open(path, encoding="utf-8") as file:
            lines = file.read().splitlines()
        heading = None
        for number, line in enumerate(lines):
            stripped = line.strip()
            if stripped.startswith("#") and stripped.lstrip("#").strip().split(" ")[0].rstrip(":") == JOINTS_HEADING:
                heading = number
                break
        if heading is None:
            return None
        block = None
        for number in range(heading + 1, len(lines)):
            stripped = lines[number].strip()
            if stripped.startswith("#") and not stripped.startswith("#!"):
                break
            if stripped.startswith("```"):
                if block is None:
                    block = []
                    continue
                break
            if block is not None:
                block.append(lines[number])
        if block is None:
            raise PipelineError("{0}'s breakdown has a \"{1}\" heading with no ```json block under it: {2}".format(
                self.name, JOINTS_HEADING, self.FileOf("breakdown")))
        try:
            joints = json.loads("\n".join(block))
        except ValueError as error:
            raise PipelineError("{0}'s joints are not JSON ({1}): {2}".format(self.name, error, self.FileOf("breakdown")))
        if not isinstance(joints, dict) or not joints:
            raise PipelineError("{0}'s joints are a JSON object of named numbers: {1}".format(
                self.name, self.FileOf("breakdown")))
        return joints

    def SetJoints(self):
        """A part's set's joints, which it is built to; refused while the set has none."""
        whole = self.Whole()
        joints = whole.Joints() if whole else None
        if joints is None:
            raise PipelineError("{0} is no part of a set with joints: they are written in the set's assembly.json, "
                                "under \"joints\"".format(self.name))
        return joints

    def JointsPrint(self):
        """The set's joints as one SHA-1, which a part built to them is watched for."""
        try:
            joints = self.SetJoints()
        except PipelineError:
            joints = None
        return hashlib.sha1(json.dumps(joints, sort_keys=True).encode("utf-8")).hexdigest()

    def InputsOf(self, step):
        """A step's input files: what its makes read that none of them writes.  A set is put in the game as its parts,
        each where the assembly puts it; a character as it was rigged."""
        makes = self.Makes(step.name)
        if makes:
            made, inputs = self.OutputsOf(step), []
            for make in makes:
                inputs += [key for key in self.MadeOf(make)[0] if key not in inputs and key not in made]
            return inputs
        rigged = ["rigged"] if self.IsRigged() else []
        if self.IsSet():
            placed = "game_model" if self.Top().data.get("kind") == "vehicle" else "asset"
            return ["assembly"] + ["part:{0}:assembly".format(name) for name in self.SetsWithin()] + \
                ["part:{0}:{1}".format(part, placed) for part in self.Stood()] + rigged
        return step.inputs + rigged

    def OutputsOf(self, step):
        """A step's output files: what its makes write, and the design's look, which the user's pick makes.  A set is
        placed as its parts."""
        outputs = [key for make in self.Makes(step.name) for key in self.MadeOf(make)[1]]
        if step.name == "design":
            return outputs + [key for key in ("look",) if key not in outputs]
        if step.name == "place":
            return [] if self.IsSet() else step.outputs
        return outputs

    def Assembly(self):
        """Where each part stands in the set: as it was built, at the set's own origin, unless its agent put it
        somewhere (Placed).  Places() reads one place or several."""
        placed = self.Placed()
        return {part: placed.get(part) or {"at": [0.0, 0.0, 0.0], "turn": 0.0} for part in self.Parts()}

    def SetsWithin(self):
        """The parts of a set, however deep, that are of several parts themselves."""
        return [name for part in (Object.Load(name, self.root) for name in self.Parts()) if part.IsSet()
                for name in [part.name] + part.SetsWithin()]

    def Stood(self):
        """Where each model a set is made of stands in it, however deep: {part: its places}, a part that is of several
        parts told as those, each where it stands there, moved as that part is."""
        stood = {}
        for name, places in self.Assembly().items():
            part = Object.Load(name, self.root)
            if not part.IsSet():
                stood[name] = places
                continue
            for inner, held in part.Stood().items():
                within = placing.Within(places, held)
                stood[inner] = within[0] if len(within) == 1 else within
        return stood

    def Placed(self):
        """The places written in the set's assembly.json: {part: {"at": [x, y, z] metres, "turn": degrees about up,
        or about x, y and z, and "mirror": "x" for a twin stood again mirrored across the set's middle
        (placing.py)}}, the set's axes long, deep and high, its foot at the origin; a part that stands more than
        once (the campus's forecourt side, before each wing) has a list of such places."""
        path = self.PathOf("assembly")
        if not os.path.isfile(path):
            return {}
        with open(path, encoding="utf-8") as file:
            return json.load(file).get("parts", {})

    @staticmethod
    def Places(entry):
        """A part's places in an assembly, as a list, whether it stands once ({"at", "turn"}) or more ([...])."""
        if not entry:
            return []
        return list(entry) if isinstance(entry, list) else [entry]

    def PlacePart(self, part, at, turn=0.0, again=False, mirror=False):
        """A part's place in this set's assembly, written to assembly.json: its only one, or with `again` one more
        beside those it has (the same model stood twice).  `turn` is degrees about up, or three about x, y and z in
        that order (a part tilted to a face it sits on, the Sand Officer's eyes in their hollows); `mirror` stands
        the part again, mirrored across the set's middle (a pair of one model, a left of a right)."""
        if part not in self.Parts():
            raise PipelineError("{0} is not a part of {1}: its parts are {2}".format(
                part, self.name, ", ".join(self.Parts()) or "none yet"))
        at = [float(value) for value in at]
        if len(at) != 3:
            raise PipelineError("a part's place is three numbers in metres: along, across, up")
        parts = self.Placed()
        if isinstance(turn, (list, tuple)):
            if len(turn) == 1:
                turn = turn[0]
            elif len(turn) != 3:
                raise PipelineError("a part's turn is one number, degrees about up, or three, about x, y and z")
        turned = [round(float(value), 3) for value in turn] if isinstance(turn, (list, tuple)) \
            else round(float(turn), 3)
        place = {"at": [round(value, 4) for value in at], "turn": turned}
        if mirror:
            place["mirror"] = "x"
        places = (self.Places(parts.get(part)) if again else []) + [place]
        parts[part] = places[0] if len(places) == 1 else places
        path = self.PathOf("assembly")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        held = {}
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as file:
                held = json.load(file)
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            joints = {"joints": held["joints"]} if "joints" in held else {}
            file.write(json.dumps(dict({"parts": {name: parts[name] for name in sorted(parts)}}, **joints), indent=1) +
                       "\n")
        self.Log("assembly", ("placed again " if again else "placed ") + part, at=place["at"], turn=place["turn"],
                 mirror=bool(mirror), places=len(places))
        self.Save()

    def PartsWithout(self, make):
        """The parts of a set one of whose makes does not stand ("build": its shape, a part of several put together);
        one that passed before stands as it passed, with the parts it has itself."""
        def Stands(part):
            if part.Condition("model")[0] == "passed":
                return not part.PartsWithout(make)
            return (part.Shaped() if make == "build" else part.MadeNow(make))[0] == "passed"

        return [name for name in self.Parts() if not Stands(Object.Load(name, self.root))]

    @classmethod
    def All(cls, root=None):
        root = root or project.Root()
        folder = project.PathIn(root, project.Settings(root)["objects"])
        names = []
        if os.path.isdir(folder):
            for name in sorted(os.listdir(folder)):
                if os.path.exists(os.path.join(folder, name, STATE)):
                    names.append(name)
        return names

    def Save(self):
        folder = self.FolderOf(self.root, self.name)
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, STATE)
        text = json.dumps(self.data, indent=1, ensure_ascii=False) + "\n"
        with open(path + ".new", "w", encoding="utf-8", newline="\n") as file:
            file.write(text)
        os.replace(path + ".new", path)

    def FileOf(self, key):
        """A file's path relative to the repository, forward slashes.  A part's design files are its set's: its
        brief, its ideas and, as set_look, the set's look it is cut from, as its views keep it."""
        if key == "original":
            # An object whose views were drawn before they kept it has the look alone.
            kept = self.FileOf("views") + "/original.jpg"
            return kept if os.path.isfile(os.path.join(self.root, *kept.split("/"))) else self.FileOf("look")
        if (self.SetsDesign() and key in SET_FILES) or (self.data.get("parent") and key == "set_look"):
            if self.whole is None:
                self.whole = Object.Load(self.data["parent"], self.root)
            return self.whole.FileOf("original" if key == "set_look" else key)
        if key == "look_source" and self.data.get("look_source"):
            return self.data["look_source"]
        if key.startswith("part:"):
            # A set's part's file: "part:<name>:<key>".
            _, name, inner = key.split(":", 2)
            if name not in self.loaded:
                self.loaded[name] = Object.Load(name, self.root)
            return self.loaded[name].FileOf(inner)
        if key == "game_model" and self.data.get("game_is_build"):
            # An older object's build is the model the game takes.
            return self.FileOf("build_model")
        if key == "assembled_model":
            # What its set puts together and its game is cut from: its build, or an older part's model made again
            # to its set's joints.
            return self.FileOf("joined_model" if self.data.get("joined") else "build_model")
        if key == "rigged" and self.Animated():
            return self.Animated()
        pattern = self.data["files"].get(key, DEFAULT_FILES.get(key))
        if pattern is None:
            raise PipelineError("no file named '{0}'".format(key))
        return pattern.format(**self.Folders())

    def Folders(self):
        """What a file's pattern may name: the object's folders and the project's, its slug and its asset."""
        settings = project.Settings(self.root)
        return {"object": settings["objects"] + "/" + self.name,
                "images": settings["images"] + "/" + self.data["slug"],
                "drafts": settings["drafts"] + "/" + self.data["slug"],
                "concepts": settings["concepts"], "models": settings["models"],
                "kit": settings["kit"], "kit_helpers": settings["kit_helpers"],
                "slug": self.data["slug"], "asset": self.data["asset"]}

    def PathOf(self, key):
        return os.path.join(self.root, *self.FileOf(key).split("/"))

    # ---- the record
    def Log(self, step, event, **more):
        entry = {"time": Now(), "step": step, "event": event}
        entry.update(more)
        self.data["log"].append(entry)

    def StateOf(self, name):
        if name not in STEP_NAMES:
            raise PipelineError("no step '{0}': the steps are {1}".format(name, ", ".join(STEP_NAMES)))
        return self.data["steps"][name]

    # ---- fingerprints: what a step saw when it passed
    def Fingerprint(self, step, keys=()):
        """The SHA-1 of each of a step's files, and of the extra keys asked (a picked idea, "choice:idea-NN").  A
        part's look is watched for its cut too: cut again, it is another part."""
        prints = {key: self.HashOf(self.PathOf(key)) for key in self.InputsOf(step) + self.OutputsOf(step)}
        for key in keys:
            if key.startswith("choice:"):
                prints[key] = self.HashOf(self.PathOfKey(key))
        if step.name == "design" and self.SetsDesign() and self.data.get("cut"):
            prints["cut"] = self.CutPrint()
        if step.name == "model" and self.HasJoints():
            prints["joints"] = self.JointsPrint()
        return prints

    def PathOfKey(self, key):
        """A fingerprint's key as a path: a file of the object's, or a picked idea."""
        if key.startswith("choice:"):
            return os.path.join(self.PathOf("ideas_folder"), key.split(":", 1)[1] + ".jpg")
        return self.PathOf(key)

    def FileOfKey(self, key):
        if key.startswith("choice:"):
            return self.FileOf("ideas_folder") + "/" + key.split(":", 1)[1] + ".jpg"
        if key == "cut":
            return "its cut of " + self.data.get("parent", "the set") + "'s look"
        if key == "joints":
            return "its set's joints"
        if key == "budget":
            return "its budget"
        return self.FileOf(key)

    def HashOf(self, path):
        if not os.path.isfile(path):
            return None
        facts = os.stat(path)
        known = self.hashes.get(path)
        if known and known[0] == (facts.st_mtime_ns, facts.st_size):
            return known[1]
        with open(path, "rb") as file:
            content = file.read()
        # Git may check a text file out with CRLF on Windows: its line endings are not a change.
        if os.path.splitext(path)[1].lower() in TEXT:
            content = content.replace(b"\r\n", b"\n")
        digest = hashlib.sha1(content).hexdigest()
        self.hashes[path] = ((facts.st_mtime_ns, facts.st_size), digest)
        return digest

    def Missing(self, step, keys):
        """The files among these that are not there."""
        return [self.FileOf(key) for key in keys if not os.path.isfile(self.PathOf(key))]

    def Condition(self, name):
        """'pending', 'passed', 'stale', 'absent' or 'failed', and why: a step that passed is stale when
        a file it saw has changed, absent when only its drafts are missing (git keeps no drafts, so another worktree
        has none until they are copied in), and either when a step before it is so.  A step the object does not have
        stands as passed."""
        if name not in self.Steps():
            return "passed", ""
        condition, why = self.Own(name)
        if condition == "passed":
            found = self.FirstBlocking(name)
            if found:
                step, blocking, reason = found
                if blocking == "absent":
                    return "absent", "an earlier step's drafts are not in this worktree: " + reason
                return "stale", "an earlier step is not through: {0} is {1}{2}".format(
                    step, blocking, (": " + reason) if reason else "")
        return condition, why

    def Own(self, name):
        """The step's condition by its own files alone."""
        state = self.StateOf(name)
        step = STEPS[STEP_NAMES.index(name)]
        if state["status"] != "passed":
            unmade = self.Unmade(self.Makes(name)) if state["status"] == "pending" else None
            return state["status"], unmade or state.get("why", "")
        return self.Since(state.get("fingerprint", {}), self.Fingerprint(step, state.get("fingerprint", {}).keys()))

    def Since(self, stored, now):
        """Whether files stand as they were ('passed'), have changed ('stale') or are drafts this worktree lacks
        ('absent'), and why: their prints as stored, and now."""
        # Pictures older objects passed on too, which nothing makes or reads now.
        stored = {key: digest for key, digest in stored.items()
                  if key not in ("closeups", "review", "game_review", "optimize_review")}
        # A file it passed on that it reads no more: it passed by another way of making it, and is done again.
        gone = [key for key, digest in stored.items() if digest is not None and key not in now and
                not key.startswith("part:")]
        if gone:
            return "stale", "it passed on {0}, which it reads no more".format(
                ", ".join(self.FileOfKey(key) for key in gone))
        changed = [key for key, digest in stored.items() if now.get(key) != digest]
        # A set's parts are its inputs: a part made or taken away since is a change too.
        joined = sorted(set(key for key in now if key.startswith("part:")) ^ set(key for key in stored if key.startswith("part:")))
        if joined:
            return "stale", "its parts changed since it passed: " + ", ".join(key.split(":")[1] for key in joined)
        if not changed:
            return "passed", ""
        # A draft that is not here at all has not changed: this worktree never had it (drafts are not in git).
        drafts = project.Settings(self.root)["drafts"] + "/"
        absent = [key for key in changed if now.get(key) is None and self.FileOfKey(key).startswith(drafts)]
        if len(absent) == len(changed):
            return "absent", "copy {0}/ from the worktree that made them (not in git): {1}".format(
                drafts + self.data["slug"], ", ".join(self.FileOfKey(key) for key in absent))
        return "stale", "changed since it passed: " + ", ".join(self.FileOfKey(key) for key in changed if key not in absent)

    def FirstBlocking(self, name):
        """The first earlier step that has not passed fresh, as (step, condition, why), or None."""
        steps = self.Steps()
        for earlier in steps[:steps.index(name)]:
            condition, why = self.Own(earlier)
            if condition != "passed":
                return earlier, condition, why
        return None

    def Blocker(self, name):
        """The first earlier step that has not passed fresh, told in words, or None."""
        found = self.FirstBlocking(name)
        if not found:
            return None
        step, condition, why = found
        return "{0} is {1}{2}".format(step, condition, (": " + why) if why else "")

    # ---- what changes a step
    def Run(self, name, runners, **options):
        """Run a step's tool, or what it is made of (RunMakes), then judge what it answers: a step it passes is passed, one
        the user passes waits."""
        step = STEPS[STEP_NAMES.index(name)] if name in STEP_NAMES else None
        self.IsItsStep(name)
        blocker = self.Blocker(name)
        if blocker:
            raise PipelineError("{0} cannot run: {1}".format(name, blocker))
        if self.Makes(name):
            return self.RunMakes(name, runners, **options)
        if name not in runners:
            raise PipelineError("{0} has no tool to run".format(name))
        # A set with no assembly.json has no part put elsewhere than it was built.
        missing = self.Missing(step, [key for key in self.InputsOf(step) if key.split(":")[-1] != "assembly"])
        if missing:
            raise PipelineError("{0} cannot run: missing {1}".format(name, ", ".join(missing)))
        state = self.StateOf(name)
        state["runs"] += 1
        self.Log(name, "run", run=state["runs"])
        self.Save()
        numbers = runners[name](self, **options) or {}
        if options.get("dry_run"):
            state["runs"] -= 1
            self.data["log"].pop()
            self.Save()
            return {"dry_run": True}
        state["numbers"] = numbers
        state["time"] = Now()
        missing = self.Missing(step, self.OutputsOf(step))
        if missing:
            self.Fail(name, "its run wrote no " + ", ".join(missing))
        else:
            self.Settle(name)
        return numbers

    def Settle(self, name):
        """A step that ran: passed when that is all it needs, else waiting for the user, unless
        nothing they passed changed."""
        state = self.StateOf(name)
        if self.Own(name)[0] == "passed":
            self.Save()
            return
        if self.Gate(name) == "numbers" and not self.Unmade(self.Makes(name)):
            self.Pass(name, by="numbers")
            return
        state["status"] = "pending"
        state["why"] = "run {0} waits for the user's {1}".format(state["runs"], "pick" if name == "design" else "words")
        state.pop("fingerprint", None)
        self.Save()

    def RunMakes(self, name, runners, spend=False, shape=False, **options):
        """A step made of several: what a paid model draws of it (spend), or what the pipeline makes for nothing, each
        that does not stand, or all of them again when all do; or its shape alone.  One that writes no model fails
        the step."""
        makes = [make for make in self.Makes(name) if make in SHAPE or not shape]
        state, dry_run = self.StateOf(name), options.get("dry_run")
        wanted = [make for make in makes if self.IsDrawn(make) == bool(spend)]
        if not wanted:
            raise PipelineError("{0}'s {1} draws nothing: {2}".format(
                self.name, name, "the views are its parts', drawn by each one's own run ({0})".format(
                    ", ".join(self.Parts())) if self.IsSet() and name == "model" else "run it without --spend"))
        again, ran = bool(spend) or not self.Unmade(wanted), []
        for make in wanted:
            if not again and not self.Unmade([make]):
                continue
            if self.WaitsForItsSet(make):
                if not ran:
                    raise PipelineError("its {0} waits: its set, {1}, is put together first (run {1} model)".format(
                        make, self.Top().name))
                continue
            if make not in runners:
                raise PipelineError("the {0}'s {1} has no tool to run".format(name, make))
            needed = set(self.MadeOf(make)[0]) | ({"build_model"} if "assembled_model" in self.MadeOf(make)[0] else set())
            before = [earlier for earlier in makes[:makes.index(make)] if needed & set(self.MadeOf(earlier)[1]) and
                      not (dry_run and earlier in wanted)]
            unmade = self.Unmade(before)
            if unmade:
                raise PipelineError("its {0} cannot run: {1}{2}".format(
                    make, unmade, " (run {0} {1} --spend)".format(self.name, name)
                    if unmade.startswith("its views") else ""))
            if make == "assemble":
                self.ShapeParts(runners, **options)
            # A set with no assembly.json has no part put elsewhere than it was built.
            missing = [self.FileOf(key) for key in self.MadeOf(make)[0] if key != "assembly" and
                       not (dry_run and key.split(":")[-1] in ("build_model", "assembled_model")) and
                       not os.path.isfile(self.PathOf(key))]
            if missing:
                raise PipelineError("its {0} cannot run: missing {1}".format(make, ", ".join(missing)))
            # The model stands and was rigged since: its rigged one is taken in, and it is not made again.  One made in
            # this very run is another than the rig is of, which is taken in by the next.
            takes_rig = make == "prepare" and self.IsRigged() and not ran and self.GameStands()
            is_made = not takes_rig and not (make == "prepare" and self.IsSet())
            if takes_rig and not os.path.isfile(self.PathOf("rigged")):
                raise PipelineError("its rigged model, {0}, is not there: rig the game's model first".format(
                    self.FileOf("rigged")))
            ran.append(make)
            if dry_run:
                if is_made:
                    runners[make](self, spend=spend, **options)
                continue
            if make in ("build", "assemble") and (self.data.pop("game_is_build", None) or self.data.pop("joined", None)):
                # An older object made again is made like any other.
                self.data.pop("joined", None)
                state.get("made", {}).pop("prepare", None)
            state["runs"] += 1
            self.Log(name, "run", run=state["runs"], makes=make)
            self.Save()
            held = state.get("numbers", {})
            if make == "prepare" and self.IsSet():
                answer = self.PrepareParts(runners, **options)
            else:
                answer = runners[make](self, spend=spend, **options) or {} if is_made else held.get("game", {})
            if make in ("views", "prepare"):
                held = dict(held, **{"sheet" if make == "views" else "game": answer})
            elif make in ("build", "assemble"):
                held = dict(answer, **{key: held[key] for key in ("sheet", "game") if key in held})
            else:
                held = dict(held, **answer)
            state["numbers"], state["time"] = held, Now()
            state.setdefault("made", {}).pop(make, None)
            if make == "assemble":
                state["made"].pop("build", None)
            missing = [self.FileOf(key) for key in self.MadeOf(make)[1] if key != "rigged" and
                       not os.path.isfile(self.PathOf(key))]
            problems = ["its {0} wrote no {1}".format(make, ", ".join(missing))] if missing else self.Judge(make, answer)
            if problems:
                self.Fail(name, "; ".join(problems))
                return held
            state["made"][make] = self.MadePrints(make)
            if make == "prepare" and not takes_rig:
                state["made"][make].pop("rigged", None)
        if dry_run:
            return {"dry_run": True}
        self.Settle(name)
        return state["numbers"]

    def ShapeParts(self, runners, **options):
        """The modelling of an object of several parts: the shape of each that does not stand, its look cut first.  What
        a part still waits for (its views drawn, its build script written, its drafts, which another worktree has) is
        told of all of them at once."""
        waiting = []
        for name in self.PartsWithout("build"):
            try:
                part = Object.Load(name, self.root)
                for condition, why in (part.Condition("model"), part.Shaped()):
                    if condition == "absent":
                        raise PipelineError(why)
                if part.Gate("design") == "numbers" and part.Condition("design")[0] != "passed":
                    part.Run("design", runners, **options)
                    part = Object.Load(name, self.root)
                part.Run("model", runners, shape=True, **options)
            except PipelineError as problem:
                waiting.append("{0}: {1}".format(name, problem))
                continue
            condition, why = part.Shaped()
            if condition != "passed" and not options.get("dry_run"):
                waiting.append("{0}: {1}".format(name, part.StateOf("model").get("why") or why))
        if waiting:
            raise PipelineError("{0} is put together once its parts are modelled; {1}".format(
                self.name, "; ".join(waiting)))
        self.loaded = {}

    def PrepareParts(self, runners, **options):
        """A set's prepare: each part's own that does not stand.  Answers how many triangles the game draws of the whole,
        each part as often as it stands in the set, beside the full models'."""
        for name in self.PartsWithout("prepare"):
            part = Object.Load(name, self.root)
            part.Run("model", runners, **options)
            condition, why = part.Condition("model")
            if condition != "passed":
                raise PipelineError("{0}'s model is {1}: {2}".format(name, condition, why))
        drawn = [(Object.Load(name, self.root).StateOf("model").get("numbers", {}).get("game", {}).get("tris"),
                  len(placing.Places(places))) for name, places in self.Stood().items()]
        if any(tris is None for tris, _ in drawn):
            return {}
        return {"tris": sum(tris * places for tris, places in drawn),
                "full_tris": self.StateOf("model").get("numbers", {}).get("tris")}

    def IsItsStep(self, name):
        """Refuses a step that is none, or a part's that is its set's."""
        if name not in STEP_NAMES:
            raise PipelineError("no step '{0}': the steps are {1}".format(name, ", ".join(STEP_NAMES)))
        if name in self.Steps():
            return
        raise PipelineError("{0} has no {1} of its own: it is its set's, {2}".format(
            self.name, name, self.data.get("parent")))

    def Judge(self, make, numbers):
        """What a make lacks: a part's look not cut as its cut says, a brief's heading left open.  A model is judged by
        nothing here: its agent looks after it, and the user passes it."""
        if make == "look" and self.SetsDesign():
            if self.data.get("look_source"):
                return [] if numbers.get("source") == self.data["look_source"] else ["not copied from its picture"]
            return [] if numbers.get("cut") == self.data.get("cut") else ["not cut as object.json's cut says"]
        if make == "brief":
            return ["nothing is written yet under: " + ", ".join(numbers["unanswered"])] \
                if numbers.get("unanswered") else []
        return []

    def Fail(self, name, why):
        state = self.StateOf(name)
        state["status"] = "failed"
        state["why"] = why
        state.pop("fingerprint", None)
        self.Log(name, "failed", why=why)
        self.Save()

    def Pass(self, name, by, words=None, date=None, via=None, choice=None):
        step = STEPS[STEP_NAMES.index(name)]
        state = self.StateOf(name)
        state["status"] = "passed"
        state["why"] = ""
        # What it passed on first, so its fingerprint watches what the pass reads.
        state["passed"] = {"by": by, "date": date or Today()}
        if words:
            state["passed"]["words"] = words
        if via:
            state["passed"]["via"] = via
        if choice:
            state["passed"]["choice"] = choice
        state["fingerprint"] = self.Fingerprint(step)
        if choice:
            # The picked idea is watched too: drawn again, it is another picture.
            state["fingerprint"]["choice:" + choice] = self.HashOf(self.PathOfKey("choice:" + choice))
        self.Log(name, "passed", by=by, **({"words": words} if words else {}), **({"via": via} if via else {}))
        self.Save()

    def Ready(self, name, choice=None):
        """Refuses to pass a step that has not run, waits on another or lacks what it makes."""
        step = STEPS[STEP_NAMES.index(name)]
        blocker = self.Blocker(name)
        if blocker:
            raise PipelineError("{0} cannot be passed: {1}".format(name, blocker))
        # An idea is picked however it was drawn, and whatever was written since: only the brief must stand.
        unmade = self.Unmade(["brief"] if name == "design" else self.Makes(name))
        if unmade:
            raise PipelineError("{0} cannot be passed: {1}".format(name, unmade))
        missing = self.Missing(step, [key for key in self.OutputsOf(step) if not (choice and key == "look")])
        if missing:
            raise PipelineError("{0} cannot be passed: missing {1}".format(name, ", ".join(missing)))

    def Approve(self, name, words, date=None, via=None, choice=None):
        """The user's yes: told in chat (pipeline.py approve, run by Claude), in their own words; or pressed in the
        editor's panel (via "panel").  The design passes on the idea the user picks (choice),
        which becomes the look."""
        self.IsItsStep(name)
        gate = self.Gate(name)
        if gate != "user":
            raise PipelineError("{0}'s {1} is not the user's to pass: it passes once it is made, run it".format(
                self.name, name))
        words = (words or "").strip()
        if not words and via != "panel":
            raise PipelineError("an approval told in chat keeps the user's own words: --words")
        if name == "design":
            if not choice:
                raise PipelineError("the design passes on the idea the user picks: --choice idea-NN")
            if choice not in self.Ideas():
                raise PipelineError("no {0}: the ideas are {1}".format(choice, ", ".join(self.Ideas()) or "none yet"))
        elif choice:
            raise PipelineError("only the design is chosen from")
        self.Ready(name, choice)
        if name == "design":
            source, target = self.PathOfKey("choice:" + choice), self.PathOf("look")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            shutil.copyfile(source, target)
            if os.path.exists(source + ".prompt.txt"):
                shutil.copyfile(source + ".prompt.txt", target + ".prompt.txt")
            self.StateOf(name).setdefault("made", {})["look"] = self.MadePrints("look")
        self.Pass(name, by="user", words=words, date=date, via=via, choice=choice)

    # ---- a summary
    def Summary(self):
        rows = []
        for name in self.Steps():
            step = STEPS[STEP_NAMES.index(name)]
            condition, why = self.Condition(name)
            state = self.StateOf(name)
            rows.append({
                "step": name,
                "gate": self.Gate(name),
                "condition": condition,
                "why": why,
                "runs": state["runs"],
                "passed": state.get("passed"),
                "numbers": state.get("numbers", {}),
                "says": self.Says(step),
                "outputs": [self.FileOf(key) for key in self.OutputsOf(step)],
                # Its outputs are all written: a step the user passes that is made and pending waits on them.
                "made": not self.Missing(step, [key for key in self.OutputsOf(step)
                                                if not (name == "design" and key == "look")]) and
                        not (condition == "pending" and self.Unmade(self.Makes(name))),
            })
            if name == "design":
                rows[-1]["ideas"] = self.Ideas()
                rows[-1]["choice"] = self.Chosen()
        following = next((row["step"] for row in rows if row["condition"] != "passed"), None)
        return {"name": self.name, "title": self.data["title"], "kind": self.data.get("kind", "prop"),
                "wall": bool(self.data.get("wall")),
                "place": project.Kind(self.data.get("kind", "prop"), self.root).get("place", {}),
                "asset": self.data["asset"],
                "size": self.data["size"], "budget": self.data.get("budget"), "texture": self.data.get("texture"),
                "next": following, "steps": rows,
                "parent": self.data.get("parent"), "cut": self.data.get("cut"),
                "look_source": self.data.get("look_source"), "own_design": bool(self.data.get("own_design")),
                "parts": self.Parts(),
                "assembly": self.Stood() if self.IsSet() else {}}
