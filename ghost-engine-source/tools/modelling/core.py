"""The modelling pipeline's core: an object made in steps, each with its gate.

An object is a folder beside its build script, <the project's objects>/<name>/ (project.py), and a state file there,
object.json: what the object is (its size), where each of its files lies, and its steps
in order, each with its outputs, its numbers and how it passed.

    brief     what the object is, written from the game's documents and     passes once it is written
              the user's answers
    look      candidate looks drawn from the brief; the one the user        passes on the user's pick
              picks is the only reference from here on
    model     the look from up to three other sides, those that matter      passes on the user's words
              for the object, drawn from it (views); the build script run
              at full detail, its maps baked, or a set's parts put
              together (build); and the model beside the look, turned as
              the look is, and beside the views (review)
    prepare   the model the game draws: the full one, or one cut to the     passes on its numbers, then on a
              triangles its agent asked for, its maps baked from it; a      check against the full model
              character's, rigged and animated
    place     the model in the game                                         passes on the user's words

The user's word is asked three times: the look, the model and the place.  A check is the session's own: it looks and
says what it saw (Check).  An object has only the steps it needs (Steps): a set's parts
have their set's brief and are reviewed as their set: a part's model and its place pass on their numbers.

A step may be run or passed only when every step before it has passed and is fresh. A step is fresh while its inputs
and outputs are as they were when it passed (their SHA-1s are kept), so running a step again, or editing a file it
read, makes it and the steps after it stale without anything having to remember to say so.  Notes from a rejection
stay open until the step passes again.

Nothing here runs a tool: the runners are handed in (runners.py), so the rules can be tested alone.
"""
import datetime
import hashlib
import json
import os
import shutil

import project

STATE = "object.json"
FORMAT = 3
TEXT = {".md", ".txt", ".json", ".py"}


class Step:
    def __init__(self, name, gate, inputs, outputs, says, judged=False):
        self.name = name
        self.gate = gate            # "numbers", "check" (the session looks and says what it saw) or "user"
        self.inputs = inputs        # names in the object's files
        self.outputs = outputs
        self.says = says
        # A step whose numbers are judged first: a run off its limits fails, and only one inside them waits for
        # its check (the game's).
        self.judged = judged or gate == "numbers"


STEPS = [
    Step("brief", "numbers", [], ["brief"],
         "what the object is, written from the game's documents and the user's answers: its job in play, the parts "
         "it must have and what to avoid"),
    Step("look", "user", ["brief", "ideas_prompt"], ["ideas", "look"],
         "candidate looks drawn from the brief at 1K, the object alone; the one the user picks is the look, the only "
         "reference from here on"),
    Step("model", "user", ["look", "sheet_prompt", "measures", "script", "kit", "kit_helpers"],
         ["original", "sheet_full", "sheet", "build_stats", "build_model", "review"],
         "the look, and it from up to three other sides, those that matter for the object, drawn from it; the model built at "
         "full detail, its maps baked; and the model laid beside the look, turned as the look is, and beside the views",
         judged=True),
    Step("prepare", "check", ["build_model", "script", "kit", "kit_helpers"],
         ["game_stats", "game_model", "game_review"],
         "the model the game draws, laid beside the full one: the full one itself, or, when object.json's \"budget\" "
         "asks for one of so many triangles, the build script run again for it, its maps baked from the full model", judged=True),
    Step("place", "user", ["game_model"], ["asset"],
         "the model put into the project's models, and seen in the game"),
]
STEP_NAMES = [step.name for step in STEPS]

# What the model step makes, in order, each a run of its own when asked (run <name> model --only <it>): what it reads
# and what it writes.  The views keep the look itself beside those drawn of it (the original), and what comes after them
# reads that and not the look.
MAKES = {"views": (["look", "sheet_prompt"], ["original", "sheet_full", "sheet"]),
         "build": (["original", "sheet", "measures", "script", "kit", "kit_helpers"], ["build_stats", "build_model"]),
         "review": (["build_model", "original", "sheet"], ["review"])}

# ---- an object.json of the steps before (format 1), carried over as it is read
# Its files' names then and now.
CARRIED_FILES = {"bake": "build_folder", "bake_stats": "build_stats", "bake_model": "build_model",
                 "optimize": "game_folder", "optimize_stats": "game_stats", "optimize_model": "game_model",
                 "optimize_review": "game_review", "parts": "breakdown"}
# What its log says of these steps is kept under the step that does their work now; of the others, dropped.
CARRIED_STEPS = {"ideas": "look", "sheet": "views", "bake": "build", "optimize": "game"}


def Blank():
    return {"status": "pending", "runs": 0, "notes": []}


def Gathered(data):
    """A format 2 object.json as this pipeline reads it: its views, its build and its review one model, its game what
    prepares it.  What passed stays passed; a part was reviewed on its own once, which nothing reads now."""
    steps = data["steps"]
    states = {make: steps.pop(make, None) or Blank() for make in MAKES}
    if data.get("parent"):
        states.pop("review")
    whole = dict(next((state for state in states.values() if state["status"] != "passed"), list(states.values())[-1]))
    whole["runs"] = sum(state["runs"] for state in states.values())
    whole["notes"] = [note for state in states.values() for note in state["notes"]]
    whole["made"] = {make: state.get("fingerprint", {}) for make, state in states.items() if state["status"] == "passed"}
    whole["numbers"] = dict(states["build"].get("numbers", {}))
    if states["views"].get("numbers"):
        whole["numbers"]["sheet"] = states["views"]["numbers"]
    if states.get("review", {}).get("numbers", {}).get("angles"):
        whole["numbers"]["angles"] = states["review"]["numbers"]["angles"]
    whole.pop("fingerprint", None)
    if whole["status"] == "passed":
        whole["fingerprint"] = {key: digest for prints in whole["made"].values() for key, digest in prints.items()}
    steps["model"] = whole
    steps["prepare"] = steps.pop("game", None) or Blank()
    named = dict.fromkeys(MAKES, "model")
    named["game"] = "prepare"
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
        whole["notes"] = list(first["notes"]) + list(second["notes"])
        whole["numbers"] = dict(first.get("numbers", {}), **second.get("numbers", {}))
        if whole["status"] == "passed":
            whole["fingerprint"] = dict(first.get("fingerprint", {}), **second.get("fingerprint", {}))
        return whole

    new = {name: Blank() for name in ("brief", "look", "views", "build", "review", "game", "place")}
    new["brief"] = State("brief")
    if "brief" not in old and (old.get("look") or Blank())["status"] == "passed" and not part:
        # Designed before its brief was a step.
        new["brief"] = {"status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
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
        new["game"] = {"status": "passed", "runs": (optimize or Blank())["runs"], "notes": [], "why": "",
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
    "game_review": "{images}/optimize.jpg",
    "laid": "{drafts}/check/laid.json",
    "review": "{images}/review.jpg",
    "review_look": "{images}/review-look.jpg",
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
        if data.get("format") not in (1, 2, FORMAT):
            raise PipelineError("{0}: format {1}, this pipeline reads {2}".format(path, data.get("format"), FORMAT))
        made = cls(root, name, data)
        is_old = data["format"] == 1
        if is_old:
            Carried(data)
        if data["format"] < FORMAT:
            Gathered(data)
        if is_old:
            made.Kept()
        # A step added to the pipeline since the file was written starts as new.
        data["steps"] = {step.name: data["steps"].get(step.name) or Blank() for step in STEPS}
        return made

    def Kept(self):
        """The prints a carried object's steps keep: those of files the step still reads or writes."""
        for step in STEPS:
            state = self.data["steps"][step.name]
            if "fingerprint" not in state:
                continue
            known = set(self.InputsOf(step) + self.OutputsOf(step)) | {"cut"}
            state["fingerprint"] = {key: digest for key, digest in state["fingerprint"].items()
                                    if key in known or key.startswith("choice:")}
        made = self.data["steps"]["model"].get("made", {})
        for make in made:
            known = [key for keys in self.MadeOf(make) for key in keys]
            made[make] = {key: digest for key, digest in made[make].items() if key in known}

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
    def Create(cls, name, title, slug, asset, size, budget=None, texture=None, tolerance=5.0, root=None, brief=True,
               kind="prop"):
        """A new object at its brief.  Its kind (Sands' D249, G88 b) says what it starts with: its model's name
        when none is given (AssetOf), its brief's headings and its ideas'
        style and light (modelling.json's "kinds"); a vehicle's model is placed as its parts, its body the
        asset (place_vehicle.py).  A budget and a texture are its agent's own choice, written when one is given:
        how many triangles its prepare step cuts it to, and its maps' size, its build script's own unless said."""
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
            "tolerance_mm": float(tolerance),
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
        state = self.StateOf("look")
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
    def CreatePart(cls, set_name, name, title, cut, size, budget=None, texture=None, tolerance=5.0, root=None,
                   look=None):
        """A part of a set: an object of its own, whose look is a cut of the set's look, or (look) a picture of its
        own the user approved outside the pipeline (the office campus's buildings, each drawn and approved alone).
        Its brief is the set's; its look is cut from the set's, or copied from its picture (the look step, by its
        numbers), and turns stale when the set's look, the cut or the picture changes, and every step after it with
        it.  From its views on, it is an object like any other, but that it is reviewed as its set."""
        root = root or project.Root()
        whole = cls.Load(set_name, root)
        if whole.data.get("parent"):
            raise PipelineError("{0} is a part of {1}: a part has no parts".format(set_name, whole.data["parent"]))
        if whole.Condition("look")[0] != "passed":
            raise PipelineError("{0}'s look has not passed: a part's design is the set's".format(set_name))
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
        made = cls.Create(name, title, slug, "prop-" + slug, size, budget, texture, tolerance, root=root,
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
        if whole.data.get("parent"):
            raise PipelineError("{0} is a part of {1}: a part has no parts".format(set_name, whole.data["parent"]))
        if name == set_name:
            raise PipelineError("a set is not its own part")
        if thing.data.get("parent"):
            raise PipelineError("{0} is a part of {1} already".format(name, thing.data["parent"]))
        if thing.Parts():
            raise PipelineError("{0} is a set: a set is not a part".format(name))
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

    def Parts(self):
        """The parts made of this object, in this checkout, in name order (read once an instance)."""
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
        return not self.data.get("parent") and bool(self.Parts())

    # ---- the steps an object has, and who passes each
    def Steps(self):
        """The names of the object's steps, in order.  A part has its set's brief, and is
        placed by its set's place when that takes the parts whole (a vehicle's rig)."""
        if self.data.get("parent"):
            names = ["look", "model", "prepare"]
            if not self.SetsDesign():
                names.insert(0, "brief")
            return names + ([] if self.Whole().data.get("kind") == "vehicle" else ["place"])
        return ["brief", "look", "model", "prepare", "place"]

    # ---- the model step, made in a few runs
    def Makes(self):
        """What the object's model step makes, in order: a part has no review, its set is reviewed whole."""
        return [make for make in MAKES if make != "review" or not self.data.get("parent")]

    def MadeOf(self, make):
        """What one of the model step's makes reads and writes: a set's build reads each part's model."""
        inputs, outputs = MAKES[make]
        if make == "build" and self.IsSet():
            inputs = ["assembly"] + ["part:{0}:assembled_model".format(part) for part in self.Parts()]
        return inputs, outputs

    def MadePrints(self, make):
        """The SHA-1 of each file a make reads and writes, and of the joints a part is built to."""
        inputs, outputs = self.MadeOf(make)
        prints = {key: self.HashOf(self.PathOf(key)) for key in inputs + outputs}
        if make == "build" and self.HasJoints():
            # Built to its set's joints: the joints changed, it is built again.
            prints["joints"] = self.JointsPrint()
        return prints

    def MadeNow(self, make):
        """Whether a make stands as it was made: 'passed', 'pending' (not made yet), 'stale' or 'absent', and why."""
        stored = self.StateOf("model").get("made", {}).get(make)
        if stored is None:
            return "pending", "not made yet"
        return self.Since(stored, self.MadePrints(make))

    def Unmade(self, makes):
        """The first of the makes that does not stand, told in words, or None."""
        for make in makes:
            condition, why = self.MadeNow(make)
            if condition != "passed":
                return "its {0} {1} {2}: {3}".format(make, "are" if make == "views" else "is", condition, why)
        return None

    def IsRigged(self):
        """Whether the object's game model is rigged: a character's, a set of one as a whole."""
        return self.data.get("kind") == "character" and not self.data.get("parent")

    def RigProblem(self):
        """What is wrong with a character's rigged and animated model, told in words, or None: written by the project's
        rig outside the pipeline (Sands' Tripo: each animation the user's choice, each task billed) where
        object.json's "character" says, and made of the game's model as it is now."""
        said = self.data.get("character")
        if not isinstance(said, dict) or not isinstance(said.get("animated"), str):
            return ("a character is rigged by the project's rig: say where it wrote the model, object.json's "
                    "\"character\": {\"animated\": \"<its .glb>\", \"height\": <metres>}")
        animated, made = self.PathOf("rigged"), self.PathOf("game_model")
        if not os.path.isfile(animated):
            return "no rigged model at {0}: rig {1} first".format(said["animated"], self.FileOf("game_model"))
        if os.path.isfile(made) and os.path.getmtime(animated) < os.path.getmtime(made):
            return "{0} is older than the game's model ({1}): it was rigged of another model; rig it again".format(
                said["animated"], self.FileOf("game_model"))
        return None

    def Gate(self, name):
        """What passes a step of this object.  A part's look is cut by its numbers, and its model and its place pass
        on theirs: the user passes its set."""
        if self.data.get("parent") and (name in ("model", "place") or (name == "look" and self.SetsDesign())):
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
        """A step's input files.  A part's look reads the set's look (and is watched for its cut), or its own
        picture.  A set is made of its parts: its build reads each part's model, its game is theirs, and it is
        put in the game as its parts, each where the assembly puts it."""
        name = step.name
        if name == "look" and self.data.get("parent") and self.data.get("look_source"):
            return ["look_source"]
        if name == "look" and self.data.get("parent") and self.data.get("cut"):
            return ["set_look"]
        if name == "model" and self.IsSet():
            return ["look", "sheet_prompt"] + self.MadeOf("build")[0]
        if name == "prepare":
            if self.data.get("game_is_build"):
                return [] if self.IsSet() else ["build_model"]
            if self.IsSet():
                return ["part:{0}:game_model".format(part) for part in self.Parts()]
            return ["assembled_model", "script", "kit", "kit_helpers"]
        if name == "place":
            if self.IsSet():
                placed = "game_model" if self.data.get("kind") == "vehicle" else "asset"
                return ["review", "assembly"] + ["part:{0}:{1}".format(part, placed) for part in self.Parts()]
            if self.data.get("kind") == "character":
                return ["game_model", "rigged"]
        return step.inputs

    def OutputsOf(self, step):
        """A step's output files: a set's game and place are its parts', and a build that is the game's model itself
        (an older object's) makes no other."""
        if step.name == "look" and self.Gate("look") == "numbers":
            return ["look"]
        rigged = ["rigged"] if step.name == "prepare" and self.IsRigged() else []
        if step.name == "model" and self.data.get("parent"):
            return [key for key in step.outputs if key != "review"]
        if self.IsSet() and step.name in ("prepare", "place"):
            return rigged
        if step.name == "prepare" and self.data.get("game_is_build"):
            return rigged
        return step.outputs + rigged

    def Assembly(self):
        """Where each part stands in the set: as it was built, at the set's own origin, unless its agent put it
        somewhere (Placed).  Places() reads one place or several."""
        placed = self.Placed()
        return {part: placed.get(part) or {"at": [0.0, 0.0, 0.0], "turn": 0.0} for part in self.Parts()}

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

    def PartsNotReady(self, step):
        """What a set's step waits for in its parts, told in words: its build, each part's model; its prepare,
        each part's; its place, that no part was made again since it was cut."""
        wanted = {"model": "model", "prepare": "prepare", "place": "prepare"}[step]
        problems = []
        for name in self.Parts():
            part = Object.Load(name, self.root)
            condition, why = part.Own(wanted) if step == "place" else part.Condition(wanted)
            if condition != "passed" and not (step == "place" and condition == "absent"):
                problems.append("{0}'s {1} is {2}".format(name, wanted, condition))
        return problems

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
        if key == "rigged":
            # The model the project's rig wrote (object.json's "character").
            said = self.data.get("character")
            return (said.get("animated") if isinstance(said, dict) else None) or \
                "{drafts}/rigged.glb".format(**self.Folders())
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
        if step.name == "look" and self.data.get("parent") and self.data.get("cut"):
            prints["cut"] = hashlib.sha1(json.dumps(self.data.get("cut")).encode("utf-8")).hexdigest()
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
        return [self.FileOf(key) for key in keys if not os.path.isfile(self.PathOf(key))]

    def Condition(self, name):
        """'pending', 'passed', 'stale', 'absent', 'failed' or 'rejected', and why: a step that passed is stale when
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
            unmade = self.Unmade(self.Makes()) if name == "model" and state["status"] == "pending" else None
            return state["status"], unmade or state.get("why", "")
        # An older object's review passed on close-ups too, which nothing reads now.
        stored = {key: value for key, value in state.get("fingerprint", {}).items() if key != "closeups"}
        return self.Since(stored, self.Fingerprint(step, stored.keys()))

    def Since(self, stored, now):
        """Whether files stand as they were ('passed'), have changed ('stale') or are drafts this worktree lacks
        ('absent'), and why: their prints as stored, and now."""
        # A file it passed on that it reads no more: it passed by another way of making it, and is done again.
        gone = [key for key in stored if key not in now and not key.startswith("part:")]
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

    def OpenNotes(self, name):
        return [note for note in self.StateOf(name)["notes"] if note.get("open")]

    # ---- what changes a step
    def Run(self, name, runners, **options):
        """Run a step's tool, then judge its numbers: a step they pass is passed, one that is checked or that the
        user passes waits."""
        step = STEPS[STEP_NAMES.index(name)] if name in STEP_NAMES else None
        self.IsItsStep(name)
        blocker = self.Blocker(name)
        if blocker:
            raise PipelineError("{0} cannot run: {1}".format(name, blocker))
        if name == "model":
            return self.RunModel(runners, **options)
        if name not in runners:
            raise PipelineError("{0} has no tool to run".format(name))
        if self.IsSet() and name in ("prepare", "place"):
            problems = self.PartsNotReady(name)
            if problems:
                raise PipelineError("the set's {0} waits for its parts: {1}".format(name, "; ".join(problems)))
        if name == "prepare" and self.data.get("parent") and not self.IsSet():
            # The user passes the set whole: its parts are cut for the game once they have.
            whole = self.Whole()
            condition, why = whole.Condition("model")
            if condition != "passed":
                raise PipelineError("{0} is prepared once the user has passed its set: {1}'s model is {2}".format(
                    self.name, whole.name, condition))
        # A set with no assembly.json has no part put elsewhere than it was built.
        missing = self.Missing(step, [key for key in self.InputsOf(step) if key != "assembly"])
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
        # The look's own file is the user's pick, which waits for them; a character's rig comes after its model.
        missing = self.Missing(step, [key for key in self.OutputsOf(step) if key != "rigged" and
                                      not (name == "look" and key == "look" and self.Gate(name) == "user")])
        if missing:
            self.Fail(name, "its run wrote no " + ", ".join(missing))
            return numbers
        gate = self.Gate(name)
        if step.judged or gate == "numbers":
            problems = self.Judge(name, numbers)
            if problems:
                self.Fail(name, "; ".join(problems))
                return numbers
        if gate == "numbers":
            self.Pass(name, by="numbers")
        elif name == "prepare" and self.IsSet():
            # A set's game model is its parts': each was cut, and checked, by its own.  A character's is rigged whole.
            problem = self.RigProblem() if self.IsRigged() else None
            if problem:
                self.Fail(name, problem)
            else:
                self.Pass(name, by="parts")
        else:
            state["status"] = "pending"
            state["why"] = "run {0} waits for {1}".format(state["runs"],
                                                          "its rig and its check" if name == "prepare" and self.IsRigged()
                                                          else "its check" if gate == "check" else "the user's words")
            state.pop("fingerprint", None)
            self.Save()
        return numbers

    def RunModel(self, runners, only=None, **options):
        """The model step's runs: its views drawn (only "views", which costs), its model built and laid beside the
        look (both, unless only one is asked).  Each stands until a file it saw changes; a build off its numbers
        fails the step, a part's in them passes it, and a whole object's waits for the user once all three stand."""
        makes = self.Makes()
        if only is not None and only not in makes:
            raise PipelineError("{0}'s model step makes its {1}{2}".format(
                self.name, " and its ".join(makes), ": its set is reviewed whole" if only in MAKES else ""))
        state, dry_run = self.StateOf("model"), options.get("dry_run")
        for make in [only] if only else makes[1:]:
            if make not in runners:
                raise PipelineError("the model's {0} has no tool to run".format(make))
            before = [earlier for earlier in makes[:makes.index(make)] if not (dry_run and not only and earlier == "build")]
            unmade = self.Unmade(before)
            if unmade:
                raise PipelineError("its {0} cannot run: {1}{2}".format(
                    make, unmade, " (run {0} model --only views --spend)".format(self.name)
                    if unmade.startswith("its views") else ""))
            if make == "build" and self.IsSet():
                problems = self.PartsNotReady("model")
                if problems:
                    raise PipelineError("the set's build waits for its parts: {0}".format("; ".join(problems)))
            # A set with no assembly.json has no part put elsewhere than it was built.
            missing = [self.FileOf(key) for key in self.MadeOf(make)[0] if key != "assembly" and
                       not (dry_run and key == "build_model") and not os.path.isfile(self.PathOf(key))]
            if missing:
                raise PipelineError("its {0} cannot run: missing {1}".format(make, ", ".join(missing)))
            if dry_run:
                runners[make](self, **options)
                continue
            if make == "build" and (self.data.pop("game_is_build", None) or self.data.pop("joined", None)):
                # An older object made again takes these steps like any other.
                self.data.pop("joined", None)
                self.data["steps"]["prepare"] = Blank()
            state["runs"] += 1
            self.Log("model", "run", run=state["runs"], makes=make)
            self.Save()
            answer = runners[make](self, **options) or {}
            held = state.get("numbers", {})
            if make == "views":
                held = dict(held, sheet=answer)
            elif make == "build":
                held = dict(answer, **{key: held[key] for key in ("sheet", "angles") if key in held})
            else:
                held = dict(held, **answer)
            state["numbers"], state["time"] = held, Now()
            state.setdefault("made", {}).pop(make, None)
            missing = [self.FileOf(key) for key in self.MadeOf(make)[1] if not os.path.isfile(self.PathOf(key))]
            problems = ["its {0} wrote no {1}".format(make, ", ".join(missing))] if missing else \
                self.Judge("model", held) if make == "build" else []
            if problems:
                self.Fail("model", "; ".join(problems))
                return held
            state["made"][make] = self.MadePrints(make)
        if dry_run:
            return {"dry_run": True}
        if self.Gate("model") == "numbers" and not self.Unmade(makes):
            self.Pass("model", by="numbers")
            return state["numbers"]
        state["status"] = "pending"
        state["why"] = "run {0} waits for the user's words".format(state["runs"])
        state.pop("fingerprint", None)
        self.Save()
        return state["numbers"]

    def IsItsStep(self, name):
        """Refuses a step that is none, or a part's that is its set's."""
        if name not in STEP_NAMES:
            raise PipelineError("no step '{0}': the steps are {1}".format(name, ", ".join(STEP_NAMES)))
        if name in self.Steps():
            return
        raise PipelineError("{0} has no {1} of its own: it is its set's, {2}".format(
            self.name, name, self.data.get("parent")))

    def MaterialProblems(self, name, numbers):
        """A build's or a game model's materials against the project's library (materials.md M1): what the check
        found; and where the library has changed since, the model checked again against it as it is now, so an edit
        to a material the model does not use (or one it still meets) leaves it as it was, and only a model the new
        library refuses is asked again."""
        held = numbers.get("materials")
        if held is None:
            return []
        problems = ["materials: " + problem for problem in held.get("problems", [])]
        path = project.MaterialsPath(self.root)
        if held.get("library") and path and os.path.exists(path):
            import materials
            if materials.Hash(path) != held["library"]:
                model = self.PathOf("game_model" if name == "prepare" else "build_model")
                if not os.path.exists(model):
                    return problems + ["materials: judged against another library; run it again"]
                try:
                    again = materials.Check(model, materials.Library(path))["problems"]
                except materials.LibraryError as error:
                    again = [str(error)]
                problems = ["materials (the library as it is now): " + problem for problem in again]
        return problems

    def Judge(self, name, numbers):
        if name == "look" and self.data.get("parent") and self.data.get("look_source"):
            return [] if numbers.get("source") == self.data["look_source"] else ["not copied from its picture"]
        if name == "look" and self.data.get("parent") and self.data.get("cut"):
            return [] if numbers.get("cut") == self.data.get("cut") else ["not cut as object.json's cut says"]
        if name == "brief":
            return ["nothing is written yet under: " + ", ".join(numbers["unanswered"])] \
                if numbers.get("unanswered") else []
        if name in ("look", "place") or (name == "prepare" and self.IsSet()):
            return []
        problems = []
        if numbers.get("tris") is None:
            problems.append("no triangle count")
        problems += self.MaterialProblems(name, numbers)
        if numbers.get("ngons") and not (name == "model" and self.IsSet()):
            problems.append("{0} n-gons".format(numbers["ngons"]))
        for missing in numbers.get("missing", []):
            problems.append("no " + missing)
        if name in ("model", "prepare") and self.HasJoints():
            problems += self.JointProblems(numbers)
        # A vehicle's wheels against its body, at rest and steered (clearance.py, runners.Clearance).
        for crossing in numbers.get("clearance", {}).get("problems", []):
            problems.append(crossing)
        return problems

    def JointProblems(self, numbers):
        """A set's part against its set's joints: its build script took them (it reports, under "match", each it
        meets as it is on the model it made) and met each it reports within the object's tolerance."""
        took = numbers.get("match")
        if not isinstance(took, dict):
            return ["its build script took no joints (no \"match\" in its numbers): it is to read --match"]
        joints = self.SetJoints()
        tolerance = self.data["tolerance_mm"] / 1000.0
        return ["{0}: {1} where the set's joints say {2}".format(key, took[key], joints[key]) for key in sorted(joints)
                if isinstance(joints[key], (int, float)) and isinstance(took.get(key), (int, float)) and
                abs(took[key] - joints[key]) > tolerance]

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
        for note in state["notes"]:
            if note.get("open"):
                note["open"] = False
                note["closed"] = "passed at run {0}".format(state["runs"])
        self.Log(name, "passed", by=by, **({"words": words} if words else {}), **({"via": via} if via else {}))
        self.Save()

    def Ready(self, name, choice=None):
        """Refuses to pass a step that has not run, is off its numbers, waits on another or lacks what it makes."""
        step = STEPS[STEP_NAMES.index(name)]
        blocker = self.Blocker(name)
        if blocker:
            raise PipelineError("{0} cannot be passed: {1}".format(name, blocker))
        unmade = self.Unmade(self.Makes()) if name == "model" else None
        if unmade:
            raise PipelineError("{0} cannot be passed: {1}".format(name, unmade))
        if step.judged:
            if not self.StateOf(name).get("numbers"):
                raise PipelineError("{0} cannot be passed: run it first".format(name))
            problems = self.Judge(name, self.StateOf(name)["numbers"])
            if problems:
                raise PipelineError("{0} cannot be passed: {1}".format(name, "; ".join(problems)))
        missing = self.Missing(step, [key for key in self.OutputsOf(step) if not (choice and key == "look")])
        if missing:
            raise PipelineError("{0} cannot be passed: missing {1}".format(name, ", ".join(missing)))

    def Check(self, name, why):
        """The session's own pass of a step that is checked, once it has looked: why says what was looked at and
        what was seen.  Never a step the user passes."""
        self.IsItsStep(name)
        gate = self.Gate(name)
        if gate != "check":
            raise PipelineError("{0} is not checked: it passes on {1}".format(
                name, "the user's words" if gate == "user" else "its numbers"))
        if name == "prepare" and self.IsSet():
            raise PipelineError("a set is prepared as its parts: each is checked on its own, then the set's own prepare is run")
        problem = self.RigProblem() if name == "prepare" and self.IsRigged() else None
        if problem:
            raise PipelineError(problem)
        why = (why or "").strip()
        if not why:
            raise PipelineError("a check says what was looked at and what was seen: --why")
        self.Ready(name)
        self.Pass(name, by="check", words=why)

    def Approve(self, name, words, date=None, via=None, choice=None):
        """The user's yes.  Told in chat (pipeline.py approve, run by Claude), it keeps their own words; pressed
        in the editor's panel (via "panel"), the press is their yes and words are theirs to add or not (the user,
        2026-12-04: "approve için yazı yazmak mecbur olmasın").  The look passes on the idea the user picks (choice),
        which becomes the look."""
        self.IsItsStep(name)
        gate = self.Gate(name)
        if gate != "user":
            raise PipelineError("{0} is not the user's to pass: it passes on {1}".format(
                name, "a check (pipeline.py check)" if gate == "check" else "its numbers: run it"))
        words = (words or "").strip()
        if not words and via not in ("app", "panel"):
            raise PipelineError("an approval told in chat keeps the user's own words: --words")
        if name == "look":
            if not choice:
                raise PipelineError("the look passes on the idea the user picks: --choice idea-NN")
            if choice not in self.Ideas():
                raise PipelineError("no {0}: the ideas are {1}".format(choice, ", ".join(self.Ideas()) or "none yet"))
        elif choice:
            raise PipelineError("only the look is chosen from")
        self.Ready(name, choice)
        if name == "look":
            source, target = self.PathOfKey("choice:" + choice), self.PathOf("look")
            os.makedirs(os.path.dirname(target), exist_ok=True)
            shutil.copyfile(source, target)
            if os.path.exists(source + ".prompt.txt"):
                shutil.copyfile(source + ".prompt.txt", target + ".prompt.txt")
        self.Pass(name, by="user", words=words, date=date, via=via, choice=choice)

    def Reject(self, name, note, date=None):
        """The user's no, with what to mend; it stays open until the step passes again."""
        if not note or not note.strip():
            raise PipelineError("a rejection keeps what to mend: --note")
        self.IsItsStep(name)
        state = self.StateOf(name)
        state["notes"].append({"date": date or Today(), "note": note.strip(), "open": True})
        state["status"] = "rejected"
        state["why"] = note.strip()
        state.pop("fingerprint", None)
        self.Log(name, "rejected", note=note.strip())
        self.Save()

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
                "open_notes": [note["note"] for note in self.OpenNotes(name)],
                "says": step.says.replace("the model built at full detail, its maps baked", "its parts' models put "
                                          "together") if name == "model" and self.IsSet() else
                        step.says.split("; and the model laid")[0] if name == "model" and self.data.get("parent") else
                        step.says + "; then rigged and animated by the project's rig" if name == "prepare" and
                        self.IsRigged() else step.says,
                "outputs": [self.FileOf(key) for key in self.OutputsOf(step)],
                # Its outputs are all written: a step the user passes that is made and pending waits on them.
                "made": not self.Missing(step, [key for key in self.OutputsOf(step)
                                                if not (name == "look" and key == "look")]) and
                        not (name == "model" and condition == "pending" and self.Unmade(self.Makes())),
            })
            if name == "look":
                rows[-1]["ideas"] = self.Ideas()
                rows[-1]["choice"] = self.Chosen()
        following = next((row["step"] for row in rows if row["condition"] != "passed"), None)
        return {"name": self.name, "title": self.data["title"], "kind": self.data.get("kind", "prop"),
                "wall": bool(self.data.get("wall")),
                "place": project.Kind(self.data.get("kind", "prop"), self.root).get("place", {}),
                "asset": self.data["asset"],
                "size": self.data["size"], "budget": self.data.get("budget"), "texture": self.data.get("texture"),
                "tolerance_mm": self.data["tolerance_mm"], "next": following, "steps": rows,
                "parent": self.data.get("parent"), "cut": self.data.get("cut"),
                "look_source": self.data.get("look_source"), "own_design": bool(self.data.get("own_design")),
                "parts": [] if self.data.get("parent") else self.Parts(),
                "assembly": self.Assembly() if self.IsSet() else {}}
