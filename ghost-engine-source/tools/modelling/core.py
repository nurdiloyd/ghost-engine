"""The modelling pipeline's core (modelling-pipeline.md; made in Sands, its plan D244, G82): AnyMachine's method as
steps with gates.

An object is a folder beside its build script, <the project's objects>/<name>/ (project.py), and a state file there,
object.json: what the object is (its size, triangle budget, texture and tolerance), where each of its files lies,
and its steps in the method's order, each with its outputs, its numbers and how it passed.

    brief     the design agreed with the user by question and answer      passes on the user's words
    ideas     candidate looks drawn from the brief, one picked by the user passes on the user's pick
    look      the picked idea, the object alone, that the sheet is drawn from  passes on its numbers
    split     one model, or parts each a model of its own (a set)         passes on the user's choice
    sheet     the overall six-view sheet drawn from the look              passes on the user's words
    closeups  close-ups, each drawn from its own cut of the sheet         passes on the user's words
    breakdown the parts breakdown, measured, before any geometry         passes on the user's words
    build     the build script run without the bake and with no triangle  passes on its numbers
              budget, a quick check (or, with a recipe.json, its graph of nodes run to its model:
              recipe.py, combine.py)
    measure   the build's model's outlines over the sheet's views, in mm  passes on its numbers
    bake      the build again with the wear baked, exported, no budget    passes on its numbers
    review    the baked model beside the sheet and beside each close-up   passes on the user's words
    match     a set's part brought to the set's joints (its breakdown's   passes on its numbers, then
              "Joints"), its build script run again with --match, shown    on the user's words
              beside the model as drawn; nothing to match for one model
    optimize  the build script run again at the object's triangle budget  passes on its numbers, then
              (--budget), its maps baked from the full model: the model   on the user's words
              the game draws, shown beside the full one
    place     the optimized model in the game                             passes on the user's words

A set's parts are each drawn on a sheet of their own and built as drawn (the drawings win in form and proportion), so
they come out at sizes that do not meet.  The match (Sands' user, 2026-12-21: "diğer modeller'le eşitleme, için
pipeline'a yeni bir adım ekleyelim"; where, "Review'dan sonra"; to what, "Setin ortak ölçüleri"; how, "Hep Codex'e
düzeltme") makes them agree in a step of its own, the drawings left as they are: the set's joint numbers are written
once in its breakdown, and each part's build script, mended by Codex, builds the part to them when told --match.

Optimization is the last thing done to a model (Sands' user, 2026-12-18: "point optimizasyonu her şeyden sonra
olacak, bunu pipeline'a da kaydedelim"): the model is built, measured, baked and reviewed at full detail with no
budget, and only then cut to its budget.

A step may be run or approved only when every step before it has passed and is fresh. A step is fresh while
its inputs and outputs are as they were when it passed (their SHA-1s are kept), so running a step again, or
editing a file it read, makes it and the steps after it stale without anything having to remember to say so.
A step the user passes needs the user's own words, kept with the date; a step its numbers pass needs them
inside the object's limits.  Notes from a rejection stay open until the step passes again.

Nothing here runs a tool: the runners are handed in (runners.py), so the rules can be tested alone.
"""
import datetime
import hashlib
import json
import os

import project

STATE = "object.json"
FORMAT = 1
TEXT = {".md", ".txt", ".json", ".py"}
OUTLINE_MM = 12.0     # the measure's tolerance: no band of an outline further off its drawing on average (G82 b)
GROUND_MM = 50.0      # the band at the ground the measure leaves out: the drawing's contact shadow


class Step:
    def __init__(self, name, gate, inputs, outputs, says, judged=False):
        self.name = name
        self.gate = gate            # "user" or "numbers"
        self.inputs = inputs        # names in the object's files
        self.outputs = outputs
        self.says = says
        # A step the user passes whose numbers are judged first: a run off its limits fails, and only one inside
        # them waits for the user's words (the optimize).
        self.judged = judged or gate == "numbers"


STEPS = [
    # The design (G82 i, at the user's "tüm pipeline baştan sona burda olsun"): the brief written with the user,
    # candidate looks drawn from it at 1K, the one they pick taken as the look the sheet is drawn from.
    Step("brief", "user", [], ["brief"],
         "the design's brief, agreed with the user by question and answer: what it is, its job in play, its size, "
         "the parts it must have and what to avoid"),
    Step("ideas", "user", ["brief", "ideas_prompt"], ["ideas"],
         "candidate looks drawn from the brief at 1K, the object alone; the user picks one or asks for more"),
    Step("look", "numbers", ["ideas"], ["look"],
         "the picked idea, the object alone, which the overall sheet is drawn from"),
    # The user's choice once the look is chosen (Sands' D249, G88 a: "tasarıma karar verildikten sonraki adımda bir
    # karar adımı olsun, alt modellere bölünsün mü tek model devam mı edilsin diye"): one model, or parts each cut
    # from the look as a model of its own, the object becoming their set.
    Step("split", "user", ["look"], [],
         "one model, or parts each cut from the look as a model of its own, the object their set: the user's "
         "choice before any sheet is drawn"),
    Step("sheet", "user", ["look", "sheet_prompt"], ["sheet_full", "sheet"],
         "the overall sheet: front, left, back, right, plan and three-quarter, drawn from the look"),
    Step("closeups", "user", ["sheet_full", "closeups_spec"], ["closeups"],
         "the close-ups, each an edit of its own cut of the overall sheet, laid as one sheet"),
    # Named "parts" until 2026-12-12, when a set's parts became nodes of its build's graph (combined-modelling.md
    # D37) and the two read as one thing (the user: "Evet, adlandır"): RENAMED takes an older object.json over.
    Step("breakdown", "user", ["sheet", "closeups"], ["breakdown"],
         "the parts breakdown, measured off the sheets, before any geometry"),
    # The build has no triangle budget (Sands' user, 2026-12-17: "bütçe başta her zaman sınırsız olmalı"), and
    # neither has anything after it until the optimize, the last thing done to the model before the game takes it
    # (2026-12-18: "point optimizasyonu her şeyden sonra olacak, bunu pipeline'a da kaydedelim"; of where, after
    # the review and before the place; and of whether the user sees the cut model: "Evet, optimize'ı ayrıca
    # onaylayayım").  From 2026-12-17 to 2026-12-18 the optimize ran straight after the build: an object that
    # passed it then keeps that order until it is built again (OptimizedFirst).
    Step("build", "numbers", ["breakdown", "measures", "script", "kit", "kit_helpers"], ["check_stats", "check_model"],
         "the build script run without the bake and with no triangle budget, a quick check of its box and faces"),
    Step("measure", "numbers", ["check_model", "sheet_full"], ["measure_report", "measure_overlay"],
         "the build's model's outlines over the sheet's five orthographic views, judged in bands by millimetres"),
    Step("bake", "numbers", ["measure_report", "script", "kit", "kit_helpers"], ["bake_stats", "bake_model"],
         "the build again, with no budget, with the wear baked to colour, normal and ORM, and exported"),
    Step("review", "user", ["bake_model", "sheet", "closeups", "panels", "measure_overlay"], ["review", "review_close"],
         "the baked model beside the sheet from its six directions and beside each close-up from its camera"),
    # A set's parts brought to the set's joints (modelling-pipeline.md D12): after each part is reviewed as drawn,
    # before it is cut to its budget.  One model alone has nothing to match and passes it as it is (Own).
    Step("match", "user", ["bake_model", "script", "kit", "kit_helpers"], ["match_stats", "match_model", "match_review"],
         "a set's part brought to the set's joints, the numbers written once in the set's breakdown: its build "
         "script run again with --match and the bake, judged by the joints it reports, then shown beside the "
         "model as drawn for the user's word", judged=True),
    Step("optimize", "user", ["bake_model", "script", "kit", "kit_helpers"],
         ["optimize_stats", "optimize_model", "optimize_review"],
         "the build script run again with the object's triangle budget (--budget), its maps baked from the full "
         "model: the model the game draws, judged by its budget, box and faces, then shown beside the full one "
         "for the user's word", judged=True),
    Step("place", "user", ["optimize_model", "optimize_review"], ["asset"],
         "the optimized model copied into the project's models; the AI puts it in the scene"),
]
STEP_NAMES = [step.name for step in STEPS]

# A step's, and its file's, older name to the one it has now: an object.json written before is read under the new
# name (its step, its files and every fingerprint that names the file), and the command line takes the old name.
RENAMED = {"parts": "breakdown"}


def StepName(name):
    """A step's name as it is now, given its name or an older one."""
    return RENAMED.get(name, name)


def Renamed(data):
    """An object.json's data with every older name in RENAMED taken to its new one, in place: its steps, the files
    it places elsewhere, each step's fingerprint (a step that passed on the old file's print stays passed) and its
    log.  A name already there under its new name is left as it is."""
    for old, new in RENAMED.items():
        for table in [data.get("steps", {}), data.get("files", {})] + \
                [state.get("fingerprint", {}) for state in data.get("steps", {}).values() if isinstance(state, dict)]:
            if old in table and new not in table:
                table[new] = table.pop(old)
        for entry in data.get("log", []):
            if entry.get("step") == old:
                entry["step"] = new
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
    "closeups_spec": "{images}/close/closeups.json",
    "closeups": "{images}/closeups.jpg",
    "breakdown": "{concepts}/{slug}-parts.md",
    "script": "{object}/build.py",
    "recipe": "{object}/recipe.json",
    "recipe_map": "{object}/recipe-map.json",
    "steps_map": "{object}/steps-map.json",
    "records": "{object}/records.json",
    "combine": "{drafts}/combine",
    "measures": "{object}/measures.json",
    "kit": "{kit}",
    "kit_helpers": "{kit_helpers}",
    "logs": "{drafts}/logs",
    "check": "{drafts}/check",
    "check_stats": "{drafts}/check/stats.json",
    "check_model": "{drafts}/check/{asset}.glb",
    "match": "{drafts}/match",
    "match_stats": "{drafts}/match/stats.json",
    "match_model": "{drafts}/match/{asset}.glb",
    "match_joints": "{drafts}/match/joints.json",
    "match_review": "{images}/match.jpg",
    "optimize": "{drafts}/optimize",
    "optimize_stats": "{drafts}/optimize/stats.json",
    "optimize_model": "{drafts}/optimize/{asset}.glb",
    "optimize_review": "{images}/optimize.jpg",
    "panels": "{images}/close/panels.json",
    "measure_report": "{drafts}/check/measure.json",
    "measure_overlay": "{images}/measure.jpg",
    "review": "{images}/review.jpg",
    "review_close": "{images}/review-close.jpg",
    "assembly": "{object}/assembly.json",
    "bake": "{drafts}/build",
    "bake_stats": "{drafts}/build/stats.json",
    "bake_model": "{drafts}/build/{asset}.glb",
    "asset": "{models}/{asset}.glb",
}


# A part's design files, which are its set's (G82 k).
SET_FILES = ("brief", "ideas_prompt", "ideas", "ideas_folder")

# The split step's two choices.
SPLIT_CHOICES = ("one", "parts")

# The heading of a set's breakdown under which its joints are written, as a ```json block (Joints).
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
        if data.get("format") != FORMAT:
            raise PipelineError("{0}: format {1}, this pipeline reads {2}".format(path, data.get("format"), FORMAT))
        Renamed(data)
        # An object whose look passed before the pipeline had its design steps (G82 i) was designed outside it:
        # its brief and ideas are history, passed with nothing to watch, so nothing after them turns stale.
        look = data["steps"].get("look", {})
        if look.get("status") == "passed" and "brief" not in data["steps"] and not data.get("parent"):
            for design in ("brief", "ideas"):
                data["steps"][design] = {"status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
                                       "passed": {"by": "history", "date": look.get("passed", {}).get("date", Today()),
                                                  "why": "designed before the pipeline had its design steps"}}
        # An object that went past its look before the pipeline asked one model or parts (G88 a) was split, or
        # not, by hand: its choice is history, read from whether it has parts, with nothing to watch.  A part is
        # one model.  One still at its look is asked.
        later = [step.name for step in STEPS[STEP_NAMES.index("split") + 1:]]
        undecided = "split" not in data["steps"] and (
            data.get("parent") or any(data["steps"].get(step, {}).get("status") == "passed" for step in later))
        # An object built before the pipeline had its optimize step (2026-12-17) was built within its budget: its
        # optimize is history, passed with nothing to watch, and its place takes its bake's model as it did, so
        # nothing after it turns stale.  Its next build asks the optimize again (Run).
        if "optimize" not in data["steps"] and data["steps"].get("build", {}).get("status") == "passed":
            data["steps"]["optimize"] = {"status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
                                         "passed": {"by": "history",
                                                    "date": data["steps"]["build"].get("passed", {}).get("date", Today()),
                                                    "why": "built within its budget before the pipeline had its "
                                                           "optimize step"}}
        # An object cut to its budget before the pipeline had its match step (2026-12-21) went on as drawn: its match
        # is history, passed with nothing to watch, so nothing after it turns stale.  Its next build asks it again.
        if "match" not in data["steps"] and data["steps"].get("optimize", {}).get("status") == "passed":
            data["steps"]["match"] = {"status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
                                      "passed": {"by": "history",
                                                 "date": data["steps"]["optimize"].get("passed", {}).get("date", Today()),
                                                 "why": "cut to its budget before the pipeline had its match step"}}
        # A step or a setting added to the pipeline since the file was written starts as new.
        for step in STEPS:
            data["steps"].setdefault(step.name, {"status": "pending", "runs": 0, "notes": []})
        data["steps"] = {step.name: data["steps"][step.name] for step in STEPS}
        data.setdefault("outline_mm", OUTLINE_MM)
        data.setdefault("ground_mm", GROUND_MM)
        data.setdefault("accepted", [])
        made = cls(root, name, data)
        if undecided:
            choice = "one" if data.get("parent") or not made.Parts() else "parts"
            data["steps"]["split"] = {"status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
                                      "passed": {"by": "history", "choice": choice,
                                                 "date": data["steps"].get("look", {}).get("passed", {}).get("date", Today()),
                                                 "why": "past its look before the pipeline asked one model or parts"}}
        return made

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
    def Create(cls, name, title, slug, asset, size, budget, texture=None, tolerance=5.0, root=None, brief=True,
               kind="prop"):
        """A new object at its brief.  Its kind (Sands' D249, G88 b) says what it starts with: its model's name
        when none is given (AssetOf), its maps' size when none is given, its brief's headings and its ideas'
        style and light (modelling.json's "kinds"); a vehicle's model is placed as its parts, its body the
        asset (place_vehicle.py)."""
        root = root or project.Root()
        if kind not in project.KINDS:
            raise PipelineError("no kind '{0}': the kinds are {1}".format(kind, ", ".join(project.KINDS)))
        said = project.Kind(kind, root)
        asset = asset or cls.AssetOf(kind, slug, root)
        if kind == "vehicle" and not asset.startswith("vehicle-"):
            raise PipelineError("a vehicle's model is vehicle-<its name>, as its place step writes its parts "
                                "(vehicle-<name>-body.glb ...): not '{0}'".format(asset))
        if texture is None:
            texture = said.get("texture", 1024)
        template = os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates", "brief.md")
        if said.get("brief"):
            template = project.PathIn(root, said["brief"])
            if not os.path.isfile(template):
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
            "budget": int(budget),
            "texture": int(texture),
            "tolerance_mm": float(tolerance),
            "outline_mm": OUTLINE_MM,
            "ground_mm": GROUND_MM,
            "accepted": [],
            "files": {},
            "steps": {step.name: {"status": "pending", "runs": 0, "notes": []} for step in STEPS},
            "log": [],
        }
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
            with open(template, encoding="utf-8") as file:
                text = file.read().replace("{title}", title).replace("{palette}", project.Settings(root)["palette"])
            with open(made.PathOf("brief"), "w", encoding="utf-8", newline="\n") as file:
                file.write(text)
        return made

    def Ideas(self):
        """The candidate looks drawn so far, in the order drawn: idea-01, idea-02, ..."""
        folder = self.PathOf("ideas_folder")
        if not os.path.isdir(folder):
            return []
        return sorted(name[:-4] for name in os.listdir(folder) if name.startswith("idea-") and name.endswith(".jpg"))

    def Chosen(self):
        """The idea the user picked, while the ideas step stands passed on it.  A part whose design is its set's
        passed its ideas as the set's, and so its pick is the set's: its ideas are the set's own pictures."""
        state = self.StateOf("ideas")
        if state.get("status") != "passed":
            return None
        if self.SetsDesign() and state.get("passed", {}).get("by") == "set":
            if self.whole is None:
                self.whole = Object.Load(self.data["parent"], self.root)
            return self.whole.Chosen()
        return state.get("passed", {}).get("choice")

    # ---- a set and its parts (G82 k): one look, several models
    @classmethod
    def CreatePart(cls, set_name, name, title, cut, size, budget, texture=1024, tolerance=5.0, root=None,
                   look=None):
        """A part of a set: an object of its own, whose look is a cut of the set's look, or (look) a picture of its
        own the user approved outside the pipeline (the office campus's buildings, each drawn and approved alone).
        Its brief and its ideas are the set's (passed "by set"); its look is cut from the set's, or copied from its
        picture (the look step, by its numbers), and turns stale when the set's look, the cut or the picture
        changes, and every step after it with it.  From its sheet on, it is an object like any other."""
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
        for design in ("brief", "ideas"):
            made.data["steps"][design] = {
                "status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
                "passed": {"by": "set", "date": Today(), "why": "the set's, " + set_name}}
        # A part is one model: it has no parts of its own.
        made.data["steps"]["split"] = {
            "status": "passed", "runs": 0, "notes": [], "why": "", "fingerprint": {},
            "passed": {"by": "set", "date": Today(), "choice": "one", "why": "a part of " + set_name + " is one model"}}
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
        """An object made on its own, its design its own (brief, ideas and look passed in it), taken in as a part of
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
        """A part whose brief and ideas are its set's (made as a part), not one taken in with a design of its own."""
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
            path = os.path.join(Object.FolderOf(self.root, name), STATE)
            try:
                with open(path, encoding="utf-8") as file:
                    if json.load(file).get("parent") == self.name:
                        found.append(name)
            except (OSError, ValueError):
                continue
        self.parts = found
        return list(found)

    def IsSet(self):
        return not self.data.get("parent") and bool(self.Parts())

    def MatchesNothing(self):
        """One model alone, neither a part nor a set: it has no joints to meet, and its match passes as it is."""
        return not self.data.get("parent") and not self.IsSet()

    def MatchChoice(self):
        """How its match passed: "none" when the user passed it as built (the part meets its set's joints as it
        is), else None."""
        state = self.data["steps"].get("match", {})
        return (state.get("passed") or {}).get("choice") if state.get("status") == "passed" else None

    def MatchHistory(self):
        state = self.data["steps"].get("match", {})
        return state.get("status") == "passed" and (state.get("passed") or {}).get("by") == "history"

    def Matched(self):
        """A part built to its set's joints: its match passed on a model built with --match (not as built, and not
        history), which its optimize then cuts."""
        state = self.data["steps"].get("match", {})
        return bool(self.data.get("parent")) and state.get("status") == "passed" and not self.MatchHistory() and \
            self.MatchChoice() != "none"

    def Joints(self):
        """A set's joints: the numbers every part meets where it joins another (a scale, a kerb's height, a bed's
        level, in metres), written once in its breakdown as a ```json block under a heading "Joints".  None when its
        breakdown has none."""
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
        """A part's set's joints, which its match builds it to; refused while the set has none."""
        whole = self.Whole()
        if whole is None:
            raise PipelineError("{0} is no part of a set: it has no joints to meet".format(self.name))
        joints = whole.Joints()
        if joints is None:
            raise PipelineError("{0} has no joints: write them in its breakdown, {1}, as a ```json block under a "
                                "heading \"{2}\"".format(whole.name, whole.FileOf("breakdown"), JOINTS_HEADING))
        return joints

    def JointsPrint(self):
        """The set's joints as one SHA-1, which a part's match is watched for: the set's breakdown's other words
        changed leave it as it was."""
        try:
            joints = self.SetJoints()
        except PipelineError:
            joints = None
        return hashlib.sha1(json.dumps(joints, sort_keys=True).encode("utf-8")).hexdigest()

    def NoCloseups(self):
        """A part whose close-ups the user passed with none (approve closeups --choice none; Sands' Sand Officer's
        eyes, 2026-12-10: a part too small and plain to need one): its parts breakdown and its review read its
        sheet alone, as a set's do."""
        state = self.StateOf("closeups")
        return bool(self.data.get("parent")) and state.get("status") == "passed" and \
            (state.get("passed") or {}).get("choice") == "none"

    def InputsOf(self, step):
        """A step's input files.  A part's look reads the set's look (and is watched for its cut), not ideas.  A
        set (G82 k c) is built of its parts: its build reads the assembly and each part's checked model, its bake
        each part's baked model, and its review has no close-ups of its own (each part has its own).  A set is put
        in the game as its parts (the user, 2026-12-06: "tek parça olması yerine, diğer parçaların birleşimi
        olsun"): its place reads each part's model in the game where the assembly puts it."""
        if step.name == "look" and self.data.get("parent") and self.data.get("look_source"):
            return ["look_source"]
        if self.OptimizedFirst():
            # Optimized straight after its build, as the pipeline ran from 2026-12-17 to 2026-12-18: its measure read
            # the optimized model and its place takes its bake, made at the budget, as they did then.
            if step.name == "optimize":
                return ["check_model"] if self.HasGraph() else ["check_model", "script", "kit", "kit_helpers"]
            if step.name == "measure":
                return ["optimize_model", "sheet_full"]
            if step.name == "place" and not self.IsSet():
                return ["bake_model", "review"]
        if self.OptimizedBefore():
            # Built within its budget before the pipeline had an optimize step: its optimize watches nothing, and its
            # bake is the game's model.
            if step.name == "optimize":
                return []
            if step.name == "place" and not self.IsSet():
                return ["bake_model", "review"]
        if step.name == "optimize" and self.IsSet():
            # A set's parts are each cut by their own optimize, and the set is placed as its parts.
            return ["part:{0}:game_model".format(name) for name in self.Parts()]
        if step.name == "match":
            if self.IsSet():
                # A set's parts are each matched, and shown to the user, by their own match.
                return ["part:{0}:matched_model".format(name) for name in self.Parts()]
            if self.MatchesNothing():
                return []
            if self.MatchChoice() == "none":
                # Passed as built: the user saw the baked model meet the joints.
                return ["bake_model"]
        if step.name == "optimize" and self.Matched():
            # Cut from the part as matched: its build script run with --match and the budget.
            return ["match_model", "script", "kit", "kit_helpers"]
        if step.name == "optimize" and self.HasRecipe():
            # A recipe's game mesh is its bake's (combined-modelling.md D39 c): no script of its own to run again.
            return ["bake_model"]
        if step.name == "look" and self.data.get("parent") and self.data.get("cut"):
            return ["set_look"]
        if self.IsSet():
            # Its build and bake are its recipe's graph run (combined-modelling.md D37).  A recipe that is
            # reckoned from its parts reads what a set's build always read; one that is written is watched too,
            # with each file a node of it is set and the project's own types.
            written = []
            if step.name in ("build", "bake") and os.path.isfile(self.PathOf("recipe")):
                import recipe
                written = ["recipe"] + ["path:" + pattern for pattern in recipe.Watched(self)]
            if step.name == "build":
                return ["breakdown", "assembly"] + \
                    ["part:{0}:{1}".format(name, self.PartModelKey(name, "check_model")) for name in self.Parts()] + \
                    written
            if step.name == "bake":
                return ["measure_report", "assembly"] + \
                    ["part:{0}:{1}".format(name, self.PartModelKey(name, "bake_model")) for name in self.Parts()] + \
                    written
            if step.name == "closeups":
                return ["sheet_full"]
            if step.name == "review":
                return ["bake_model", "sheet", "measure_overlay"]
            if step.name == "place":
                if self.data.get("kind") == "vehicle":
                    # A vehicle set is placed of its parts' game models, gathered into the rig's pieces
                    # (runners.VehiclePieces), not of assets each part placed.
                    return ["review", "assembly"] + ["part:{0}:game_model".format(name) for name in self.Parts()]
                return ["review", "assembly"] + ["part:{0}:asset".format(name) for name in self.Parts()]
        if self.NoCloseups():
            if step.name == "closeups":
                return ["sheet_full"]
            if step.name == "breakdown":
                return ["sheet"]
            if step.name == "review":
                return ["bake_model", "sheet", "measure_overlay"]
        if step.name in ("build", "bake") and self.HasRecipe():
            # An object with a recipe (combined-modelling.md D1, D13) is built by its graph, not by build.py: its
            # build reads the recipe, each file a node is set and the project's own types ("path:<as the recipe
            # writes it>"), so an edit of any makes it stale.  Its bake is its game mesh node's (M5).
            if step.name == "bake":
                return ["measure_report", "recipe"]
            import recipe
            return ["breakdown", "recipe"] + ["path:" + pattern for pattern in recipe.Watched(self)]
        return step.inputs

    def OptimizedBefore(self):
        """Whether its optimize is history: built within its budget before the pipeline had an optimize step, its
        bake the model the game takes."""
        state = self.data["steps"].get("optimize", {})
        return state.get("status") == "passed" and (state.get("passed") or {}).get("by") == "history"

    def OptimizedFirst(self):
        """Whether it was optimized straight after its build, as the pipeline ran from 2026-12-17 until the optimize
        became the last step (2026-12-18): its optimize passed reading the build's model, its measure read the
        optimized model and its bake was made at the budget.  It keeps that order, nothing turning stale, until it
        is built again (Run)."""
        state = self.data["steps"].get("optimize", {})
        return state.get("status") == "passed" and "check_model" in state.get("fingerprint", {})

    def MeasuredModel(self):
        """The model its measure reads: the build's, or the optimized one when it was optimized first."""
        return self.PathOf("optimize_model" if self.OptimizedFirst() else "check_model")

    def BakeBudget(self):
        """The budget its bake is made at: none, the model baked at full detail for its review, unless it was
        optimized first, when its bake kept to the budget."""
        return self.data["budget"] if self.OptimizedFirst() else None

    def GameModelKey(self):
        """The file the game takes, the place step's model: the optimized one, or the bake when its optimize is
        history or was run first (its bake then made within the budget)."""
        return "bake_model" if self.OptimizedBefore() or self.OptimizedFirst() else "optimize_model"

    def HasRecipe(self):
        """Whether the object is one model built by a recipe (recipe.json in its folder) in place of build.py
        alone."""
        return os.path.isfile(self.PathOf("recipe")) and not self.IsSet()

    def HasGraph(self):
        """Whether its build is a graph's run: one model's with a recipe, and every set's (combined-modelling.md
        D37), whose recipe is written or reckoned from its parts."""
        return self.IsSet() or self.HasRecipe()

    def OutputsOf(self, step):
        """A step's output files: a set draws no close-ups, reviews no close-ups of its own and places no model of
        its own (its parts' are the game's)."""
        if step.name == "optimize" and self.OptimizedFirst():
            return ["optimize_stats", "optimize_model"]
        if step.name == "optimize" and self.OptimizedBefore():
            return []
        if self.IsSet() and step.name in ("closeups", "place", "optimize", "match"):
            return []
        if step.name == "match" and (self.MatchesNothing() or self.MatchHistory() or self.MatchChoice() == "none"):
            return []
        if self.IsSet() and step.name == "review":
            return ["review"]
        if self.NoCloseups() and step.name in ("closeups", "review"):
            return [] if step.name == "closeups" else ["review"]
        return step.outputs

    def Assembly(self):
        """Where each part sits in the set: {part: {"at": [x, y, z] metres, "turn": degrees about up, or about x, y
        and z, and "mirror": "x" for a twin stood again mirrored across the set's middle (placing.py)}}, the set's
        axes as its sheet's (long, deep, high, its foot at the origin); a part that stands more than once (the
        campus's forecourt side, before each wing) has a list of such places.  Places() reads either."""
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
        parts = self.Assembly()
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
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps({"parts": {name: parts[name] for name in sorted(parts)}}, indent=1) + "\n")
        self.Log("assembly", ("placed again " if again else "placed ") + part, at=place["at"], turn=place["turn"],
                 mirror=bool(mirror), places=len(places))
        self.Save()

    def PartsNotReady(self, step):
        """A set's parts whose own step (build or bake) has not passed fresh, or that have no place in the
        assembly, told in words."""
        problems = []
        placed = self.Assembly()
        for name in self.Parts():
            condition, why = Object.Load(name, self.root).Condition(step)
            if condition != "passed":
                problems.append("{0}'s {1} is {2}".format(name, step, condition))
            if name not in placed:
                problems.append("{0} has no place in the assembly (pipeline.py assemble {1} {0} --at ...)".format(
                    name, self.name))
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
        brief, its ideas and, as set_look, the set's look it is cut from."""
        if (self.SetsDesign() and key in SET_FILES) or (self.data.get("parent") and key == "set_look"):
            if self.whole is None:
                self.whole = Object.Load(self.data["parent"], self.root)
            return self.whole.FileOf("look" if key == "set_look" else key)
        if key == "look_source" and self.data.get("look_source"):
            return self.data["look_source"]
        if key.startswith("part:"):
            # A set's part's file: "part:<name>:<key>".
            _, name, inner = key.split(":", 2)
            if name not in self.loaded:
                self.loaded[name] = Object.Load(name, self.root)
            return self.loaded[name].FileOf(inner)
        if key.startswith("path:"):
            # A path a recipe writes: "path:<as written>".
            return self.Resolve(key[len("path:"):])
        if key == "game_model":
            # The model the game takes, whichever file that is (GameModelKey).
            return self.FileOf(self.GameModelKey())
        if key == "matched_model":
            # The model its match passed on: built to the joints, or the bake as built.
            return self.FileOf("match_model" if self.Matched() else "bake_model")
        if key in ("assembled_check_model", "assembled_bake_model"):
            # What its set's build or bake stands where the assembly says (AssembledKey).
            return self.FileOf(self.AssembledKey(key[len("assembled_"):]))
        pattern = self.data["files"].get(key, DEFAULT_FILES.get(key))
        if pattern is None:
            raise PipelineError("no file named '{0}'".format(key))
        return pattern.format(**self.Folders())

    def AssembledKey(self, key):
        """Which of a part's models its set's build ("check_model") or bake ("bake_model") stands in the set: the
        model built to the set's joints once its match passed on it (Matched; Sands' user, 2026-12-21: "Önce
        pipeline'ı düzelt", when the floor channel's set showed its basin as drawn, 15 cm high, where the game takes
        it matched, 6 cm), else the model as drawn.  The match's model is baked at full detail, so it stands for
        both."""
        return "match_model" if self.Matched() else key

    def PartModelKey(self, name, key):
        """The file key, of a set's part named name, its set's build or bake reads (AssembledKey)."""
        if name not in self.loaded:
            self.loaded[name] = Object.Load(name, self.root)
        return self.loaded[name].AssembledKey(key)

    def Folders(self):
        """What a file's pattern may name: the object's folders and the project's, its slug and its asset."""
        settings = project.Settings(self.root)
        return {"object": settings["objects"] + "/" + self.name,
                "images": settings["images"] + "/" + self.data["slug"],
                "drafts": settings["drafts"] + "/" + self.data["slug"],
                "concepts": settings["concepts"], "models": settings["models"],
                "kit": settings["kit"], "kit_helpers": settings["kit_helpers"],
                # Where the project's own node types lie (combined-modelling.md D16): beside its objects' folder.
                "types": (os.path.dirname(settings["objects"]) + "/types").lstrip("/"),
                "slug": self.data["slug"], "asset": self.data["asset"]}

    def Resolve(self, pattern):
        """A path as a recipe writes it (a node's script, its file, a file it reads), relative to the project,
        forward slashes: under the object's folder unless it starts from one of the project's ({drafts}/...,
        {images}/..., {object}/...).  Never an absolute path and never one that climbs out of the project."""
        written = str(pattern).replace("\\", "/").strip()
        if not written:
            raise PipelineError("a path is empty")
        if "{" not in written:
            written = "{object}/" + written
        try:
            found = written.format(**self.Folders())
        except (KeyError, IndexError, ValueError):
            raise PipelineError("it may start from {0}, and from nothing else in braces".format(
                ", ".join("{" + name + "}" for name in sorted(self.Folders()))))
        if found.startswith("/") or ":" in found or ".." in found.split("/"):
            raise PipelineError("a recipe's path lies in the project: not an absolute one, and none with ..")
        return found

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
        if step.name == "match" and self.data.get("parent") and self.MatchChoice() != "none" and \
                not self.MatchHistory():
            # Built to its set's joints: the joints changed, it is built again.
            prints["joints"] = self.JointsPrint()
        if step.name == "split" and not self.data.get("parent"):
            # The choice was made of these parts: one made or taken away since asks it again.
            prints["split"] = self.SplitPrint()
        return prints

    def SplitPrint(self):
        """The parts the split was chosen with, as one SHA-1: their names and their cuts or pictures."""
        parts = []
        for name in self.Parts():
            path = os.path.join(Object.FolderOf(self.root, name), STATE)
            with open(path, encoding="utf-8") as file:
                data = json.load(file)
            parts.append([name, data.get("cut"), data.get("look_source")])
        return hashlib.sha1(json.dumps(parts).encode("utf-8")).hexdigest()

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
        if key == "split":
            return "its parts"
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
        has none until they are copied in), and either when a step before it is so."""
        if name == "match" and self.MatchesNothing():
            return self.Own(name)
        condition, why = self.Own(name)
        # A part's split is its set's (a part is one model), not something its own look waits on.
        if name == "split" and (self.StateOf(name).get("passed") or {}).get("by") == "set":
            return condition, why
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
        if name == "match" and self.MatchesNothing():
            return "passed", ""
        state = self.StateOf(name)
        step = STEPS[STEP_NAMES.index(name)]
        if state["status"] != "passed":
            return state["status"], state.get("why", "")
        stored = state.get("fingerprint", {})
        now = self.Fingerprint(step, stored.keys())
        # A file it passed on that it reads no more: it passed by another order of the steps (the optimize moved
        # to the end, 2026-12-18) or another way of making it, and is done again.
        gone = [key for key in stored if key not in now and not key.startswith("part:")]
        if gone:
            return "stale", "it passed on {0}, which it reads no more".format(
                ", ".join(self.FileOfKey(key) for key in gone))
        changed = [key for key, digest in stored.items() if now.get(key) != digest]
        # A set's parts are its inputs: a part made or taken away since is a change too.
        joined = sorted(set(key for key in now if key.startswith("part:")) ^ set(key for key in stored if key.startswith("part:")))
        if joined:
            return "stale", "its parts changed since it passed: " + ", ".join(key.split(":")[1] for key in joined)
        if "recipe" in now and "recipe" not in stored:
            # It passed by another build: a script's, or a set's graph reckoned from its parts.
            return "stale", "its recipe was written since it passed: " + self.FileOf("recipe")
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
        """The first earlier step that has not passed fresh, as (step, condition, why), or None.  An optimize that is
        history, or ran straight after the build (OptimizedFirst), stood after the build when it passed: it waits on
        the steps up to the build alone, not on a review that came after it."""
        last = STEP_NAMES.index(name)
        if name == "optimize" and (self.OptimizedBefore() or self.OptimizedFirst()):
            last = STEP_NAMES.index("build") + 1
        for step in STEPS[:last]:
            condition, why = self.Own(step.name)
            if condition != "passed":
                return step.name, condition, why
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
        """Run a step's tool, then, for a step its numbers pass, judge them."""
        step = STEPS[STEP_NAMES.index(name)]
        self.NotTheSets(name)
        if name == "match" and self.MatchesNothing():
            raise PipelineError("{0} is one model alone: it has no set's joints to meet, and its match passes as it "
                                "is".format(self.name))
        blocker = self.Blocker(name)
        if blocker:
            raise PipelineError("{0} cannot run: {1}".format(name, blocker))
        if name not in runners:
            raise PipelineError("{0} has no tool to run: its outputs are made by hand ({1}), then approved"
                                .format(name, ", ".join(self.FileOf(key) for key in step.outputs)))
        if name == "match" and not self.IsSet():
            self.JointsReady()
        if self.IsSet() and name in ("build", "bake", "optimize", "match"):
            problems = self.PartsNotReady(name)
            if problems:
                raise PipelineError("the set's {0} is its parts': {1}".format(name, "; ".join(problems)))
        if name == "optimize" and self.OptimizedFirst():
            raise PipelineError("{0} was optimized straight after its build, as the pipeline ran from 2026-12-17 to "
                                "2026-12-18, and its bake is its game's model: build it again to take the order "
                                "where the optimize comes last".format(self.name))
        missing = self.Missing(step, self.InputsOf(step))
        if missing:
            raise PipelineError("{0} cannot run: missing {1}".format(name, ", ".join(missing)))
        if name == "build" and (self.OptimizedBefore() or self.OptimizedFirst()) and not options.get("dry_run"):
            # Built again, it is cut to its budget by the optimize step like any other, after its review.
            self.data["steps"]["optimize"] = {"status": "pending", "runs": 0, "notes": []}
        if name == "build" and self.MatchHistory() and not options.get("dry_run"):
            # Built again, a part meets its set's joints by the match step like any other.
            self.data["steps"]["match"] = {"status": "pending", "runs": 0, "notes": []}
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
            return numbers
        if step.judged:
            problems = self.Judge(name, numbers)
            if problems:
                self.Fail(name, "; ".join(problems))
                return numbers
        if step.gate == "numbers":
            self.Pass(name, by="numbers")
        elif name in ("optimize", "match") and self.IsSet():
            # A set's optimize and match are its parts': each was cut, or matched, and shown to the user, by its own.
            self.Pass(name, by="parts")
        else:
            state["status"] = "pending"
            state["why"] = "run {0} waits for the user's words".format(state["runs"])
            self.Save()
        return numbers

    def JointsReady(self):
        """A part's match needs its set's joints, approved with the set's breakdown."""
        if self.HasRecipe():
            raise PipelineError("{0} is built by a recipe, which has no match mode yet: pass its match as built "
                                "(--choice none) when it meets its set's joints".format(self.name))
        whole = self.Whole()
        self.SetJoints()
        condition, why = whole.Condition("breakdown")
        if condition != "passed":
            raise PipelineError("{0}'s joints are its breakdown's, which is {1}{2}: the user approves them there "
                                "first".format(whole.name, condition, (": " + why) if why else ""))

    def NotTheSets(self, name):
        """A part's brief and ideas are its set's: they are written, drawn and approved there."""
        if self.SetsDesign() and name in ("brief", "ideas"):
            raise PipelineError("{0}'s {1} is its set's: {1} {2} on {2}".format(
                self.name, name, self.data["parent"]))
        if self.data.get("parent") and name == "split":
            raise PipelineError("{0} is a part of {1}: a part is one model".format(self.name, self.data["parent"]))

    def MaterialProblems(self, name, numbers):
        """A bake's or an optimize's materials against the project's library (materials.md M1): what the check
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
                model = self.PathOf({"optimize": "optimize_model", "match": "match_model"}.get(name, "bake_model"))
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
        if name == "look":
            return [] if numbers.get("chosen") else ["no idea picked"]
        if name == "measure":
            # measure.py judged its bands against outline_mm and the accepted disagreements.
            if "problems" not in numbers:
                return ["no judgement of the outlines"]
            return ["off its drawing: " + problem for problem in numbers["problems"]]
        if name in ("optimize", "match") and self.IsSet():
            # A set's parts are each cut, or matched, and judged, by their own.
            return []
        if name == "match":
            return self.MatchProblems(numbers)
        problems = []
        if numbers.get("tris") is None:
            problems.append("no triangle count")
        elif (name == "optimize" or (name == "bake" and self.BakeBudget() is not None)) and \
                numbers["tris"] > self.data["budget"] and not self.IsSet():
            # Nothing has a budget until the optimize, the last step before the place, cuts to it; a bake made when
            # the optimize ran first keeps to it.
            problems.append("{0} triangles over its budget of {1}".format(numbers["tris"], self.data["budget"]))
        problems += self.MaterialProblems(name, numbers)
        if self.IsSet():
            # Each part's box was judged in its own build; the set's outlines are judged by its measure, and its
            # parts against one another by the pairs its "fit" names (fit.py, runners.Fit).
            for missing in numbers.get("missing", []):
                problems.append("no " + missing)
            for misfit in numbers.get("fit", {}).get("problems", []):
                problems.append(misfit)
            return problems
        if numbers.get("bbox_err_mm") is None:
            problems.append("no box error")
        elif numbers["bbox_err_mm"] > self.data["tolerance_mm"]:
            problems.append("its box {0} mm off, over {1} mm".format(numbers["bbox_err_mm"], self.data["tolerance_mm"]))
        if numbers.get("ngons"):
            problems.append("{0} n-gons".format(numbers["ngons"]))
        for missing in numbers.get("missing", []):
            problems.append("no " + missing)
        # A vehicle's wheels against its body, at rest and steered (clearance.py, runners.Clearance).
        for crossing in numbers.get("clearance", {}).get("problems", []):
            problems.append(crossing)
        return problems

    def MatchProblems(self, numbers):
        """A matched part's numbers: its build script took the joints (it reports them, as measured on the model it
        made, under "match") and met each it reports within the object's tolerance; its faces and maps as a bake's.
        Its box is the joints', not the drawing's, so it is not judged against the object's size."""
        problems = []
        took = numbers.get("match")
        if not isinstance(took, dict) or not took:
            problems.append("its build script took no joints (no \"match\" in its numbers): its match mode is a "
                            "mend for Codex")
        else:
            try:
                joints = self.SetJoints()
            except PipelineError as error:
                joints = {}
                problems.append(str(error))
            tolerance = self.data["tolerance_mm"] / 1000.0
            for key in sorted(joints):
                wanted, made = joints[key], took.get(key)
                if isinstance(wanted, (int, float)) and isinstance(made, (int, float)) and \
                        abs(made - wanted) > tolerance:
                    problems.append("{0}: {1} where the set's joints say {2}".format(key, made, wanted))
        if numbers.get("tris") is None:
            problems.append("no triangle count")
        if numbers.get("ngons"):
            problems.append("{0} n-gons".format(numbers["ngons"]))
        for missing in numbers.get("missing", []):
            problems.append("no " + missing)
        return problems + self.MaterialProblems("match", numbers)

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
        # What it passed on first, so its fingerprint watches what the pass reads (a part's close-ups passed with
        # none watch its sheet alone).
        state["passed"] = {"by": by, "date": date or Today()}
        if words:
            state["passed"]["words"] = words
        if via:
            state["passed"]["via"] = via
        if choice:
            state["passed"]["choice"] = choice
        state["fingerprint"] = self.Fingerprint(step)
        if choice and name == "ideas":
            # The picked idea is watched too: drawn again, it is another picture.
            state["fingerprint"]["choice:" + choice] = self.HashOf(self.PathOfKey("choice:" + choice))
        for note in state["notes"]:
            if note.get("open"):
                note["open"] = False
                note["closed"] = "passed at run {0}".format(state["runs"])
        self.Log(name, "passed", by=by, **({"words": words} if words else {}), **({"via": via} if via else {}))
        self.Save()

    def Approve(self, name, words, date=None, via=None, choice=None):
        """The user's yes.  Told in chat (pipeline.py approve, run by Claude), it keeps their own words; pressed
        in the editor's panel (via "panel", or "app" in the browser app's records before modelling-pipeline M4 e), the press is their yes and words are theirs to
        add or not (the user, 2026-12-04: "approve için yazı yazmak mecbur olmasın").  The ideas pass on the one
        the user picks (choice)."""
        step = STEPS[STEP_NAMES.index(name)]
        self.NotTheSets(name)
        if step.gate != "user":
            raise PipelineError("{0} passes on its numbers, not on words: run it".format(name))
        if name in ("optimize", "match") and self.IsSet():
            raise PipelineError("a set's {0} is its parts': each part's is approved on its own, then the set's "
                                "is run".format(name))
        if name == "match" and self.MatchesNothing():
            raise PipelineError("{0} is one model alone: its match passes as it is".format(self.name))
        asBuilt = name == "match" and choice == "none"
        if step.judged and not asBuilt:
            # Its numbers first: only a run inside its limits is shown for the user's word.
            if not self.StateOf(name).get("numbers"):
                raise PipelineError("{0} cannot be approved: run it first".format(name))
            problems = self.Judge(name, self.StateOf(name)["numbers"])
            if problems:
                raise PipelineError("{0} cannot be approved: {1}".format(name, "; ".join(problems)))
        words = (words or "").strip()
        if not words and via not in ("app", "panel"):
            raise PipelineError("an approval told in chat keeps the user's own words: --words")
        if name == "ideas":
            if not choice:
                raise PipelineError("the ideas pass on the one the user picks: --choice idea-NN")
            if choice not in self.Ideas():
                raise PipelineError("no {0}: the ideas are {1}".format(choice, ", ".join(self.Ideas()) or "none yet"))
        elif name == "split":
            if choice not in SPLIT_CHOICES:
                raise PipelineError("the split passes on the user's choice: --choice one (one model) or --choice "
                                    "parts (a set of the parts cut from its look)")
            parts = self.Parts()
            if choice == "parts" and not parts:
                raise PipelineError("no parts cut from {0}'s look yet: cut each first (pipeline.py part {0} <name> "
                                    "--cut ..., or a box dragged over the look in the editor)".format(self.name))
            if choice == "one" and parts:
                raise PipelineError("{0} has parts ({1}): one model has none".format(self.name, ", ".join(parts)))
        elif name == "closeups" and choice:
            # A part's close-ups may pass with none, on the user's word: the part is drawn whole on its sheet.
            if choice != "none":
                raise PipelineError("the close-ups pass on their pictures, or with --choice none: none drawn")
            if not self.data.get("parent"):
                raise PipelineError("only a part's close-ups pass with none: {0} is not a part".format(self.name))
        elif name == "match" and choice:
            # A part that meets its set's joints as it is passes on the user's word with none built to them.
            if choice != "none":
                raise PipelineError("the match passes on its run, or with --choice none: the part as built")
        elif choice:
            raise PipelineError("only the ideas, the split, a part's close-ups (none) and its match (none) are "
                                "chosen from")
        blocker = self.Blocker(name)
        if blocker:
            raise PipelineError("{0} cannot be approved: {1}".format(name, blocker))
        outputs = [] if (name == "closeups" and choice == "none") or asBuilt else self.OutputsOf(step)
        missing = self.Missing(step, outputs)
        if missing:
            raise PipelineError("{0} cannot be approved: missing {1}".format(name, ", ".join(missing)))
        self.Pass(name, by="user", words=words, date=date, via=via, choice=choice)
        if name == "review" and self.HasGraph():
            # What the user said of the model is kept with what each node was made by (combined-modelling.md D6).
            import recipe
            recipe.Reviewed(self, words, date, via)

    def Reject(self, name, note, date=None):
        """The user's no, with what to mend; it stays open until the step passes again."""
        if not note or not note.strip():
            raise PipelineError("a rejection keeps what to mend: --note")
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
        for step in STEPS:
            condition, why = self.Condition(step.name)
            state = self.StateOf(step.name)
            rows.append({
                "step": step.name,
                "gate": step.gate,
                "condition": condition,
                "why": why,
                "runs": state["runs"],
                "passed": state.get("passed"),
                "numbers": state.get("numbers", {}),
                "open_notes": [note["note"] for note in self.OpenNotes(step.name)],
                "says": step.says,
                "outputs": [self.FileOf(key) for key in self.OutputsOf(step)],
                # Its outputs are all written: a step the user passes that is made and pending waits on them.
                "made": not self.Missing(step, self.OutputsOf(step)),
            })
            if step.name == "ideas":
                rows[-1]["ideas"] = self.Ideas()
                # A part made as its set's shows the set's pick, which its own record does not hold.
                passed = state.get("passed") or {}
                rows[-1]["choice"] = self.Chosen() if passed.get("by") == "set" else passed.get("choice")
            if step.name == "split":
                rows[-1]["choice"] = (state.get("passed") or {}).get("choice")
            if step.name == "match" and self.MatchesNothing():
                # One model alone: nothing to match, passed as it is.
                made = self.data["log"][0]["time"][:10] if self.data.get("log") else Today()
                rows[-1]["passed"] = {"by": "alone", "date": made}
        following = next((row["step"] for row in rows if row["condition"] != "passed"), None)
        return {"name": self.name, "title": self.data["title"], "kind": self.data.get("kind", "prop"),
                "wall": bool(self.data.get("wall")),
                "place": project.Kind(self.data.get("kind", "prop"), self.root).get("place", {}),
                "asset": self.data["asset"],
                "size": self.data["size"], "budget": self.data["budget"], "texture": self.data["texture"],
                "tolerance_mm": self.data["tolerance_mm"], "next": following, "steps": rows,
                "parent": self.data.get("parent"), "cut": self.data.get("cut"),
                "look_source": self.data.get("look_source"), "own_design": bool(self.data.get("own_design")),
                "parts": [] if self.data.get("parent") else self.Parts(),
                "assembly": self.Assembly() if self.IsSet() else {}}
