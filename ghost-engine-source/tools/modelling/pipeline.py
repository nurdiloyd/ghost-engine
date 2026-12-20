"""The modelling pipeline (modelling-pipeline.md; made in Sands, its plan D244, G82): AnyMachine's method as steps with gates, one object at a time.

    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] list
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] new <name> --title "the toolbox" --slug toolbox \\
        --asset prop-toolbox --size 0.6 0.3 0.35 --budget 3000
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] status <name> [--json]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] prompt <name> ideas|sheet|closeups [--force]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] run <name> <step> [--spend] [--dry-run] [--only <panel> ...]
        [--count 4] [--from idea-NN]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] approve <name> <step> --words "<the user's own words>"
        [--choice idea-NN | --choice one|parts | --choice none]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] reject <name> <step> --note "<what to mend>"
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] file <name> <key> <path>
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] views <name>
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] accept <name> <view> <from> <to> --why "<the sheet's own disagreement>"
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] outline <name> --view front --axis 0 --from 0.9 --to 1.11         [--step 0.01] [--save <part>]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] recipe <name> [adopt|move|write] [--dry-run] [--json [--inside <part node>,...]]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] combine <name> [--node <id>] [--force] [--spend] [--dry-run] [--json]

    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] types [<name>] [--json]

The steps, their gates and the state file are core.py's; the tools each step runs are runners.py's; a recipe (an
object's build as a graph of nodes) is recipe.py's, its nodes' types nodetypes.py's and its run combine.py's.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import project  # noqa: E402
from core import Object, PipelineError, STEP_NAMES, StepName, DEFAULT_FILES, Today  # noqa: E402
import runners  # noqa: E402
import spaces  # noqa: E402
import measure  # noqa: E402

TEMPLATES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates")
# The views a sheet's measure reads, the bottom plan on a sheet drawn since 2026-12-20 (modelling-pipeline.md D11).
MEASURED_VIEWS = measure.ELEVATIONS
MARKS = {"passed": "ok", "pending": "..", "stale": "!!", "absent": "--", "failed": "XX", "rejected": "no"}
SEEN = "Seen from exactly the same direction as this picture, square-on and orthographic, with no perspective."


def Metres(value):
    return ("{0:.3f}".format(value)).rstrip("0").rstrip(".")


def ShowStatus(thing, as_json):
    summary = thing.Summary()
    if as_json:
        print(json.dumps(summary, indent=1, ensure_ascii=False))
        return
    size = " x ".join(Metres(value) for value in summary["size"])
    print("{0} ({1}{2}): {3} m, {4} triangles, {5} texture, {6} mm".format(
        summary["name"], "" if summary["kind"] == "prop" else "a " + summary["kind"] + ", ", summary["asset"], size,
        summary["budget"], summary["texture"], summary["tolerance_mm"]))
    if summary["parent"]:
        print("  a part of {0}, {1}".format(summary["parent"], "its design its own" if summary["own_design"]
                                            else "its look " + summary["look_source"] if summary["look_source"]
                                            else "cut {0} of its look".format(summary["cut"])))
    if summary["parts"]:
        print("  a set of " + ", ".join(summary["parts"]))
        for part in summary["parts"]:
            places = Object.Places(summary["assembly"].get(part))
            print("    {0:<20} {1}".format(part, "; ".join("at {0} m, turned {1} degrees{2}".format(
                place["at"], place.get("turn", 0.0), ", and its mirrored twin" if place.get("mirror") else "")
                for place in places) if places
                else "no place yet (pipeline.py assemble)"))
    for row in summary["steps"]:
        line = "  [{0}] {1:<9} {2:<8}".format(MARKS[row["condition"]], row["step"], row["condition"])
        if row["passed"] and row["condition"] == "passed":
            passed = row["passed"]
            line += " {0}".format(passed["date"])
            if passed.get("choice") and row["step"] == "split":
                line += " one model" if passed["choice"] == "one" else " a set of parts"
            elif passed.get("choice") == "none" and row["step"] == "match":
                line += " as built, meeting its set's joints"
            elif passed.get("choice"):
                line += " picked " + passed["choice"]
            if passed.get("by") == "history" and row["step"] == "split":
                line += " before the pipeline asked"
            elif passed.get("by") == "history" and row["step"] == "optimize":
                line += " built within its budget before the pipeline had this step"
            elif passed.get("by") == "history" and row["step"] == "match":
                line += " cut to its budget before the pipeline had this step"
            elif passed.get("by") == "alone":
                line += " one model alone: nothing to match"
            elif passed.get("by") == "history":
                line += " before the pipeline's design steps"
            elif passed.get("by") == "set":
                line += " the set's"
            elif passed.get("by") == "parts":
                line += " each part's own"
            elif row["numbers"].get("cut"):
                line += " cut {0} of {1}'s look".format(row["numbers"]["cut"], row["numbers"].get("set"))
            elif passed.get("words"):
                line += ' "{0}"'.format(passed["words"])
            elif passed.get("via") in ("app", "panel"):
                line += " approved in the " + passed["via"]
            elif row["numbers"].get("tris") is not None:
                line += " {0} triangles, box {1} mm off".format(row["numbers"]["tris"], row["numbers"].get("bbox_err_mm"))
                if row["numbers"].get("fit", {}).get("pairs"):
                    # A set's parts against one another: the deepest any goes into another, and the nearest pair.
                    pairs = row["numbers"]["fit"]["pairs"]
                    deepest = max(pairs, key=lambda pair: max(pair["deepest_mm"]))
                    line += "; parts in one another {0} mm at most ({1})".format(
                        max(deepest["deepest_mm"]), " and ".join(deepest["parts"]))
            elif row["numbers"].get("views"):
                worst = max(row["numbers"]["views"].items(), key=lambda item: item[1]["worst_band_mm"])
                line += " outlines {0}; worst band not accepted {1} mm ({2}); {3} disagreement(s) accepted".format(
                    ", ".join("{0} {1}".format(view, numbers["mean_mm"]) for view, numbers in row["numbers"]["views"].items()),
                    worst[1]["worst_band_mm"], worst[0], len(thing.data["accepted"]))
        elif row["why"]:
            line += " " + row["why"]
        agree = row["numbers"].get("views_agree")
        if agree:
            # The sheet's views against one another, as it was drawn (measure.Agreement, D13).
            line += "; its views: " + measure.AgreementSaid(agree)
        against = row["numbers"].get("against_set")
        if against:
            # A part's sheet against its set's drawing of it (runners.AgainstSet), told for the user who passes it.
            line += "; against its set's drawing: {0}".format(
                "; ".join(against["problems"]) if against["problems"] else "within its outline's tolerance")
        print(line)
        for note in row["open_notes"]:
            print("        to mend: " + note)
    print("  next: " + (summary["next"] or "nothing; every step has passed"))


def ShowStep(thing, name, numbers=None):
    """One step's row after a run, an approval or a note, as JSON: its condition, why, how it passed, its open
    notes and numbers, and the object's next step (the editor's commands read it, modelling-pipeline M2 b)."""
    summary = thing.Summary()
    row = next(row for row in summary["steps"] if row["step"] == name)
    print(json.dumps({"object": thing.name, "step": name, "condition": row["condition"], "why": row["why"],
                      "passed": row["passed"], "open_notes": row["open_notes"],
                      "numbers": numbers if numbers is not None else row["numbers"], "outputs": row["outputs"],
                      "next": summary["next"]}, ensure_ascii=False))


def Fill(template, fields, what):
    with open(os.path.join(TEMPLATES, template), encoding="utf-8") as file:
        text = file.read()
    try:
        return text.format(**fields)
    except KeyError as missing:
        raise PipelineError("{0} needs '{1}' (object.json's \"look\", or the panel's own)".format(what, missing.args[0]))


def WritePrompt(path, text, force):
    if os.path.exists(path) and not force:
        print("kept " + os.path.relpath(path, project.Root()) + " (--force writes it again)")
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    print("wrote " + os.path.relpath(path, project.Root()))


# The ideas' light unless the object's "look" says its own (the survey cone asked for vehicle 1's film light).
DEFAULT_IDEAS_LIGHT = "Soft even diffuse studio light, no cast shadows on the background, sharp focus."
# What each idea is asked to be beside the others, unless the object's "look" or its kind says its own (Sands'
# vehicles are caricatures of machines, never taken for a real product).
DEFAULT_IDEAS_TAKE = ("This is one of several takes on the same brief: make it a reading of your own, believable as a "
                      "real thing in daily use.")


# What the sheet asks an object to be made as and what else may stand in its frame, by its kind (a part's are its
# set's): a prop is a working piece of equipment with no people near it; a character is a figure, standing as it
# will be rigged, and its parts are pieces of it (Sands' D251, the Sand Officer's sheet).
SHEET_SAYS = {
    "prop": {"made": "made as a real, working piece of equipment.",
             "alone": "no people, no floor, no sand, no other objects."},
    "character": {"made": "made as a finished figure of a game character, to be rigged and animated; where the "
                          "whole figure is shown it stands in an A-pose, its arms held well out from its sides, its "
                          "hands open with the fingers apart.",
                  "alone": "no other figures, no floor, no sand, no other objects."},
}


# The sheet's views besides the front that an object's "look" may say what each shows and hides of it, each set in
# brackets beside its own view in templates/sheet.txt, and left out when it says nothing (modelling-pipeline.md
# D13): the Observer's wing wrote its side and plan views' rules into "front", inside the front elevation's
# brackets, and its two drawings after that still misread the side and plan views.
SHEET_VIEWS = ("left", "back", "right", "top", "bottom")


def SheetViewWords(look):
    """The look's words for the sheet's views besides the front, each " (what it shows)" or nothing."""
    words = {}
    for view in SHEET_VIEWS:
        said = look.get(view) or ""
        if not isinstance(said, str):
            raise PipelineError("the look's \"{0}\" is what the {0} view shows, in words, not {1!r}".format(view, said))
        said = said.strip().rstrip(".").strip()
        words[view] = " ({0})".format(said) if said else ""
    return words


def Prompt(thing, which, force):
    look = dict(thing.data.get("look", {}))
    if which == "ideas":
        # The ideas are drawn from the brief: object.json's "look" says it in the template's words (subject,
        # description, size, front, colours, wear and, unless the object says its own, its kind's in
        # modelling.json's "kinds" (a vehicle's style and light, the vehicles' language), else the project's
        # style, modelling.json's "style").
        for key, value in project.Kind(thing.data.get("kind", "prop"), thing.root).get("look", {}).items():
            look.setdefault(key, value)
        look.setdefault("style", project.Settings(thing.root)["style"])
        look.setdefault("light", DEFAULT_IDEAS_LIGHT)
        look.setdefault("take", DEFAULT_IDEAS_TAKE)
        look.setdefault("size", "{0} metres long, {1} metres deep and {2} metres high".format(
            *(Metres(value) for value in thing.data["size"])))
        WritePrompt(thing.PathOf("ideas_prompt"), Fill("ideas.txt", look, "the ideas' prompt"), force)
        return
    if which == "sheet":
        look.setdefault("size", "{0} metres long, {1} metres deep and {2} metres high".format(
            *(Metres(value) for value in thing.data["size"])))
        # What it is made as and what else may be in frame are its kind's, a part's its set's (a character's
        # head is a piece of a figure, never a working piece of equipment), unless its "look" says its own.
        whole = thing.Whole()
        kind = (whole.data if whole else thing.data).get("kind", "prop")
        for key, value in SHEET_SAYS.get(kind, SHEET_SAYS["prop"]).items():
            look.setdefault(key, value)
        look.update(SheetViewWords(look))
        WritePrompt(thing.PathOf("sheet_prompt"), Fill("sheet.txt", look, "the sheet's prompt"), force)
        return
    spec = runners.ReadSpec(thing)
    folder = os.path.dirname(thing.PathOf("script"))
    for panel in spec["panels"]:
        fields = dict(look)
        fields.update({"seen": SEEN, "rules": ""})
        fields.update({key: value for key, value in panel.items() if isinstance(value, str)})
        if fields["rules"] and not fields["rules"].endswith(" "):
            fields["rules"] += " "
        text = Fill("closeup.txt", fields, "panel " + panel["id"])
        WritePrompt(os.path.join(folder, *panel["prompt"].split("/")), text, force)


def Retired(parser, dest="everywhere"):
    """--everywhere, which read every worktree of the project's repository until the pipeline kept to the project's
    own folder (modelling-pipeline.md D9, 2026-12-09): still taken from a caller written before, hidden, and changing
    nothing; on new and part it is --panel's old name."""
    parser.add_argument("--everywhere", dest=dest, action="store_true", help=argparse.SUPPRESS)


def Main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--project", help="the project's folder (its modelling.json); else $MODELLING_PROJECT, else "
                                          "the nearest folder up from here with a modelling.json")
    parser.add_argument("--node", help="one of the project's other Modelling nodes (modelling.json's \"nodes\"): "
                                       "its own objects, images, drafts and concepts; the project's first when "
                                       "left out")
    commands = parser.add_subparsers(dest="command", required=True)
    nodes = commands.add_parser("nodes", help="the project's Modelling nodes, its first and those of \"nodes\"")
    nodes.add_argument("--objects", action="store_true", help="each node's objects too, as list --json lists them "
                                                               "(the editor's project map reads them)")
    nodes.add_argument("--json", action="store_true")
    new_node = commands.add_parser("new-node", help="a new Modelling node in modelling.json, and its folders")
    new_node.add_argument("node", help="its id: lower-case letters, digits and hyphens")
    new_node.add_argument("--name", required=True, help="its name, as the editor's map shows it")
    new_node.add_argument("--json", action="store_true")
    listing = commands.add_parser("list")
    listing.add_argument("--json", action="store_true",
                         help="each object, its title, its set, its next step, its steps' conditions and its look, "
                              "as JSON")
    Retired(listing)
    objects_map = commands.add_parser("objects-map", help="move boxes of the editor's map of the node's objects, "
                                                           "kept in objects-map.json beside them")
    objects_map.add_argument("--id", dest="moved", help="the box: an object's name, new or assets")
    objects_map.add_argument("--at", dest="place", type=float, nargs=2, metavar=("ACROSS", "DOWN"),
                             help="its box's corner, in the map's units (points at the boxes' own size)")
    objects_map.add_argument("--auto", action="store_true", help="the box stands where the layout puts it again "
                                                                 "(with no --id, every box)")
    objects_map.add_argument("--places", help="several boxes at once, as JSON, each box's name and its "
                                              "[across, down]")
    objects_map.add_argument("--json", action="store_true")
    detail = commands.add_parser("detail", help="everything the editor's modelling panel shows of one object, as "
                                                "JSON")
    detail.add_argument("name")
    gridded = commands.add_parser("grid", help="the overall sheet's measured views (its elevations and plans) as "
                                               "the measure reads them, for the "
                                               "editor's centimetre grid, as JSON")
    gridded.add_argument("name")
    made = commands.add_parser("new")
    made.add_argument("name")
    made.add_argument("--title", required=True)
    made.add_argument("--slug", help="its pictures' folder in the project's images (modelling.json); its name "
                                     "with - for _ when left out")
    made.add_argument("--kind", choices=project.KINDS, default="prop",
                      help="what it is: prop unless said; a vehicle is placed as the game's rig takes it, and "
                           "modelling.json's \"kinds\" may give a kind its brief's headings, its ideas' style and "
                           "light, its model's name and its maps' size")
    made.add_argument("--asset", help="its model's name in the project's models, without .glb; its kind's when "
                                      "left out (prop-<slug>, vehicle-<slug>, tool-<slug>, character-<slug>)")
    made.add_argument("--panel", action="store_true",
                      help="as the editor's panel makes one: its name, title, size and budget checked, its slug and "
                           "model following its name and kind")
    Retired(made, "panel")
    made.add_argument("--json", action="store_true", help="answer with the object's status as JSON")
    made.add_argument("--size", type=float, nargs=3, required=True, metavar=("LONG", "DEEP", "HIGH"))
    made.add_argument("--budget", type=int, required=True)
    made.add_argument("--texture", type=int, help="its maps' size; its kind's, else 1024, when left out")
    made.add_argument("--tolerance", type=float, default=5.0, help="millimetres")
    part = commands.add_parser("part", help="a part of a set: its own model, its look a cut of the set's look")
    part.add_argument("set", help="the set's name, whose look has passed")
    part.add_argument("name")
    part.add_argument("--title", required=True)
    whence = part.add_mutually_exclusive_group(required=True)
    whence.add_argument("--cut", type=float, nargs=4, metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"),
                        help="the part's box in the set's look, in its pixels")
    whence.add_argument("--look", help="a picture of its own the user approved, relative to the project")
    part.add_argument("--size", type=float, nargs=3, required=True, metavar=("LONG", "DEEP", "HIGH"))
    part.add_argument("--budget", type=int, required=True)
    part.add_argument("--texture", type=int, default=1024)
    part.add_argument("--tolerance", type=float, default=5.0, help="millimetres")
    part.add_argument("--panel", action="store_true",
                      help="as the editor's panel makes one: a cut of the set's look, its name, title, size and "
                           "budget checked")
    Retired(part, "panel")
    part.add_argument("--json", action="store_true", help="answer with the part's status as JSON")
    adopt = commands.add_parser("adopt", help="an object made on its own, its design its own, taken in as a set's part")
    adopt.add_argument("set")
    adopt.add_argument("name")
    assemble = commands.add_parser("assemble", help="where a part sits in its set: the set's assembly.json")
    assemble.add_argument("set")
    assemble.add_argument("part")
    assemble.add_argument("--at", type=float, nargs=3, required=True, metavar=("ALONG", "ACROSS", "UP"),
                          help="metres from the set's foot, its axes as its sheet's (long, deep, high)")
    assemble.add_argument("--turn", type=float, nargs="+", default=[0.0], metavar="DEGREES",
                          help="degrees about up, or three: about x, y and z, in that order")
    assemble.add_argument("--mirror", action="store_true",
                          help="stand the part again, mirrored across the set's middle (a pair of one model)")
    assemble.add_argument("--again", action="store_true",
                          help="one more place for the part beside those it has (the same model stood twice); "
                               "without it the part's places are this one alone")
    kinded = commands.add_parser("kind", help="what an object is, said again: an object made before kinds")
    kinded.add_argument("name")
    kinded.add_argument("kind", choices=project.KINDS)
    walled = commands.add_parser("wall", help="whether its model stands as a wall where the editor places it: a box "
                                              "its size beside it")
    walled.add_argument("name")
    walled.add_argument("state", choices=["on", "off"])
    status = commands.add_parser("status")
    status.add_argument("name", nargs="?")
    status.add_argument("--json", action="store_true")
    prompt = commands.add_parser("prompt")
    prompt.add_argument("name")
    prompt.add_argument("which", choices=["ideas", "sheet", "closeups"])
    prompt.add_argument("--force", action="store_true")
    run = commands.add_parser("run")
    run.add_argument("name")
    run.add_argument("step", type=StepName, choices=STEP_NAMES)
    run.add_argument("--spend", action="store_true", help="allow the drawing steps to call Nano Banana, which costs")
    run.add_argument("--dry-run", action="store_true")
    run.add_argument("--only", nargs="+", help="closeups: draw these panels again, keep the rest")
    run.add_argument("--count", type=int, help="ideas: how many to draw (four unless said)")
    run.add_argument("--from", dest="source", help="ideas: draw each as an edit of this idea (idea-NN), the prompt "
                                                   "saying what to change")
    run.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    Retired(run)
    approve = commands.add_parser("approve")
    approve.add_argument("name")
    approve.add_argument("step", type=StepName, choices=STEP_NAMES)
    approve.add_argument("--words", default="", help="the user's own words, as they said them; only a press in the "
                                                     "editor's panel (--via panel) passes without them")
    approve.add_argument("--date", help="when they said them, YYYY-MM-DD; today when left out")
    approve.add_argument("--choice", help="ideas: the one the user picked, idea-NN; split: one (one model) or parts "
                                          "(a set of the parts cut from its look); a part's closeups: none, passed "
                                          "with none drawn; a part's match: none, the part as built meeting its "
                                          "set's joints")
    approve.add_argument("--via", choices=["editor", "panel"], help="where the words were given, kept beside them")
    approve.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    Retired(approve)
    reject = commands.add_parser("reject")
    reject.add_argument("name")
    reject.add_argument("step", type=StepName, choices=STEP_NAMES)
    reject.add_argument("--note", required=True)
    reject.add_argument("--date")
    reject.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    Retired(reject)
    placed = commands.add_parser("file")
    placed.add_argument("name")
    placed.add_argument("key", choices=sorted(DEFAULT_FILES))
    placed.add_argument("path", help="relative to the project, forward slashes; may use {images}, {drafts}, "
                                     "{object}, {slug}, {asset}")
    views = commands.add_parser("views", help="the overall sheet's views (six, or eight with the bottom plan), their "
                                              "boxes in its full-size pixels")
    views.add_argument("name")
    views.add_argument("--layout", choices=measure.LAYOUTS,
                       help="record how the sheet lays its views (object.json's \"sheet_layout\"), for a sheet "
                            "placed by hand: 3x2, six views, or 4x2, eight with the bottom plan; the sheet step "
                            "records it from the prompt it drew with")
    accept = commands.add_parser("accept", help="a band of a view where the sheet disagrees with itself")
    accept.add_argument("name")
    accept.add_argument("view", choices=MEASURED_VIEWS)
    accept.add_argument("start", type=float, help="metres: from the ground on an elevation, from the left end on a plan")
    accept.add_argument("end", type=float)
    accept.add_argument("--why", required=True)
    hide = commands.add_parser("hide", help="the views of the overall sheet left out of the views, the measure and "
                                            "the review: those a part's set hides, or one drawn untrue (a plan "
                                            "drawn in perspective)")
    hide.add_argument("name")
    hide.add_argument("views", nargs="*", choices=MEASURED_VIEWS,
                      help="none to hide no view")
    hide.add_argument("--why", required=True)
    against = commands.add_parser("against", help="a part's sheet against its set's drawing of it, before it is "
                                                  "modelled: the bands where the two outlines part")
    against.add_argument("name")
    against.add_argument("--reference", help="the set's sheet with only this part kept (a parts map's cut), from "
                                             "the project's folder; kept in object.json as its sheet_reference")
    volumed = commands.add_parser("volume", help="its checked model's cross-sections against its sheet's visual "
                                                 "hull and a reference model's, band by band of height")
    volumed.add_argument("name")
    volumed.add_argument("--reference", help="a model of the same sheet made otherwise (Tripo's), from the "
                                             "project's folder: scaled to its height and turned to fit the hull")
    relieved = commands.add_parser("relief", help="its checked model's depth and normals against a depth map's "
                                                  "and a normal map's of its sheet, view by view")
    relieved.add_argument("name")
    relieved.add_argument("--depth", help="a depth map of its sheet, white nearest (a drawing's, or a depth "
                                          "model's 16-bit PNG), from the project's folder")
    relieved.add_argument("--normal", help="a normal map of its sheet (red right, green up, blue toward)")
    outline = commands.add_parser("outline", help="half widths of a round part off one elevation, for a lathe")
    outline.add_argument("name")
    outline.add_argument("--view", nargs="+", default=["front"], choices=["front", "left", "back", "right"],
                         help="the views read; more than one are averaged height by height")
    outline.add_argument("--axis", type=float, nargs="+", required=True,
                         help="the part's axis in metres from the view's middle, + to the picture's right; several "
                              "(the same part drawn more than once) are averaged")
    outline.add_argument("--fit", choices=["circle"], help="circle: the part is a disc seen square on (a gauge's "
                                                            "face): its centre's height and radius")
    outline.add_argument("--wider-than", type=float, default=0.0,
                         help="with --fit: only the rows wider than this (metres), above what it stands on")
    outline.add_argument("--from", dest="start", type=float, required=True)
    outline.add_argument("--to", dest="end", type=float, required=True)
    outline.add_argument("--step", type=float, default=0.01)
    outline.add_argument("--save", help="keep it in the object's measures.json under this name")
    told = commands.add_parser("recipe", help="an object's recipe (recipe.json): its build as a graph of nodes, a "
                                              "row a node, each fresh or not")
    told.add_argument("name")
    told.add_argument("action", nargs="?", choices=("adopt", "move", "write"),
                      help="adopt: write where the places stand in the object's .blend into the recipe; move: put "
                           "a node at a place of the editor's map of the graph, or give it back to its layout; "
                           "write: a set's recipe, reckoned from its parts, written as its recipe.json to change")
    told.add_argument("--id", dest="moved", help="with move: the node, a recipe's own or a group's inner one")
    told.add_argument("--at", dest="place", type=float, nargs=2, metavar=("ACROSS", "DOWN"),
                      help="with move: its box's corner, in the map's units (points at the boxes' own size)")
    told.add_argument("--auto", action="store_true", help="with move: the node stands where the layout puts it "
                                                          "again; with no --id, every node")
    told.add_argument("--places", help="with move: several nodes at once, as JSON, each node's id and its "
                                       "[across, down]: all of them stand there, or none")
    told.add_argument("--steps", action="store_true", help="with move: the boxes of the object's step map "
                                                           "(steps-map.json), not the recipe's nodes")
    told.add_argument("--dry-run", action="store_true", help="with adopt: say what would change, write nothing")
    told.add_argument("--inside", help="with --json, of a set: the part nodes, comma separated, whose own recipe "
                                       "is told too, under the part's \"graph\"")
    told.add_argument("--json", action="store_true", help="the nodes with their types, wires and conditions, the "
                                                          "model, and the records")
    kinds = commands.add_parser("types", help="the types a recipe's nodes may be of: the engine's and the "
                                              "project's own, each with its inputs and outputs")
    kinds.add_argument("name", nargs="?", help="one type alone")
    kinds.add_argument("--json", action="store_true")
    chained = commands.add_parser("combine", help="run a recipe's graph outside the build step: each node that is "
                                                  "not fresh, then the model")
    chained.add_argument("name")
    chained.add_argument("--node", dest="only", help="that node alone, and what it reads, its outputs written "
                                                     "out; no model is written")
    chained.add_argument("--force", action="store_true", help="run what is fresh too (with --node, that node)")
    chained.add_argument("--spend", action="store_true",
                         help="with --node: buy a file that costs money, once the user has allowed it")
    chained.add_argument("--dry-run", action="store_true")
    chained.add_argument("--json", action="store_true")
    options = parser.parse_args(argv)
    if options.project:
        project.Use(options.project)
    if options.command in ("nodes", "new-node"):
        # The project's nodes are the project's, whichever --node is given.
        if options.command == "new-node":
            made = project.MakeNode(options.node, options.name)
            if options.json:
                print(json.dumps(made, ensure_ascii=False))
            else:
                print("made the node {0} ({1}): its objects in {2}".format(made["node"], made["name"],
                                                                         made["folders"]["objects"]))
            return
        listed = project.NodesListed()
        if options.objects:
            for row in listed:
                project.UseNode(row["node"])
                row["objects"] = spaces.Listing(spaces.Spaces(project.Root()))
            project.UseNode("")
        if options.json:
            print(json.dumps({"project": project.Root(), "nodes": listed}, ensure_ascii=False))
        else:
            for row in listed:
                print("{0:<16} {1:<24} {2}".format(row["node"] or "(first)", row["name"], row["folders"]["objects"]))
        return
    project.UseNode(options.node or "")
    project.Settings()        # a modelling.json that does not read is said now, not halfway through a step

    if options.command == "list":
        found = spaces.Listing(spaces.Spaces(project.Root()))
        if options.json:
            print(json.dumps({"project": project.Root(), "node": project.Node(), "objects": found,
                              "map": spaces.ReadObjectsMap(project.Root())}, ensure_ascii=False))
        else:
            for row in found:
                print("{0:<16} {1:<28} next: {2}".format(row["name"], row["title"], row["next"] or "done"))
        return
    if options.command == "objects-map":
        ways = (options.place is not None) + bool(options.auto) + (options.places is not None)
        if ways != 1 or (options.places is not None and options.moved is not None) or \
                (options.place is not None and options.moved is None):
            raise PipelineError("objects-map takes --id <box> --at <across> <down>, or --auto (with no --id, every "
                                "box) to give it back to the layout, or --places <json> for several boxes at once")
        where = spaces.Spaces(project.Root())
        if options.places is not None:
            try:
                places = json.loads(options.places)
            except ValueError:
                raise PipelineError("--places is JSON, each box's name and its [across, down]: {0!r} does not "
                                    "read".format(options.places))
            moved = spaces.MoveOnObjectsMap(where, places=places)
        else:
            moved = spaces.MoveOnObjectsMap(where, name=options.moved, at=None if options.auto else options.place)
        if options.json:
            print(json.dumps(moved, ensure_ascii=False))
        else:
            print("{0}: {1}".format(moved["map"], "nothing was moved" if not moved["moved"] else
                                    ", ".join(moved["moved"]) + " moved"))
        return
    if options.command == "types":
        import nodetypes
        library = nodetypes.Library(root=project.Root())
        if options.name:
            if options.name not in library:
                raise PipelineError("no type '{0}': the types are {1}".format(options.name, ", ".join(sorted(library))))
            library = {options.name: library[options.name]}
        if options.json:
            print(json.dumps({"types": [{key: value for key, value in found.items() if key != "folder"}
                                        for name, found in sorted(library.items())]}, ensure_ascii=False))
        else:
            print(nodetypes.Table(library))
        return
    if options.command in ("detail", "grid"):
        if options.name not in Object.All():
            raise PipelineError("no object '{0}' in {1}".format(options.name, project.Root()))
        thing = Object.Load(options.name)
        if options.command == "detail":
            shown = spaces.Shown(spaces.Spaces(project.Root()), thing)
        else:
            shown = spaces.Grid(thing)
        print(json.dumps(shown, ensure_ascii=False))
        return
    if options.command == "new":
        if options.panel:
            thing = spaces.MakeObject(spaces.Spaces(project.Root()), options.name, options.title, options.size,
                                      options.budget, kind=options.kind)
        else:
            slug = options.slug or options.name.replace("_", "-")
            thing = Object.Create(options.name, options.title, slug, options.asset, options.size,
                                  options.budget, options.texture, options.tolerance, kind=options.kind)
        if options.json:
            ShowStatus(thing, True)
            return
        print("made " + os.path.relpath(os.path.join(Object.FolderOf(None, options.name), "object.json"),
                                        project.Root()))
        ShowStatus(thing, False)
        return
    if options.command == "part":
        if options.panel:
            if options.look is not None:
                raise PipelineError("a part made as the panel makes one is a cut of its set's look: --cut")
            thing = spaces.MakePart(spaces.Spaces(project.Root()), options.set, options.name, options.title,
                                    options.cut, options.size, options.budget)
        else:
            thing = Object.CreatePart(options.set, options.name, options.title, options.cut, options.size,
                                      options.budget, options.texture, options.tolerance, look=options.look)
        if options.json:
            ShowStatus(thing, True)
            return
        print("made {0}, a part of {1}, its look {2}".format(options.name, options.set, thing.data.get("look_source")
                                                            or "cut {0} of the set's".format(thing.data["cut"])))
        ShowStatus(thing, False)
        return
    if options.command == "adopt":
        thing = Object.Adopt(options.set, options.name)
        print("{0} is a part of {1} now, its design its own".format(options.name, options.set))
        ShowStatus(thing, False)
        return
    if options.command == "assemble":
        whole = Object.Load(options.set)
        whole.PlacePart(options.part, options.at, options.turn, again=options.again, mirror=options.mirror)
        places = Object.Places(whole.Assembly()[options.part])
        print("{0} in {1}: {2}".format(options.part, options.set, "; ".join(
            "at {0} m, turned {1} degrees{2}".format(place["at"], place.get("turn", 0.0),
                                                     ", and its mirrored twin" if place.get("mirror") else "")
            for place in places)))
        return
    if options.command == "kind":
        thing = Object.Load(options.name)
        thing.SetKind(options.kind)
        ShowStatus(thing, False)
        return
    if options.command == "wall":
        thing = Object.Load(options.name)
        thing.SetWall(options.state == "on")
        print("{0} {1}".format(options.name, "stands as a wall where it is placed" if options.state == "on"
                               else "is no wall"))
        return
    if options.command == "status":
        for name in ([options.name] if options.name else Object.All()):
            ShowStatus(Object.Load(name), options.json)
        return
    root = project.Root()
    thing = Object.Load(options.name, root)
    if options.command == "prompt":
        Prompt(thing, options.which, options.force)
    elif options.command == "run":
        numbers = thing.Run(options.step, runners.RUNNERS, spend=options.spend, dry_run=options.dry_run,
                            only=options.only, count=options.count, source=options.source)
        if options.json:
            ShowStep(Object.Load(options.name, root), options.step, numbers)
        elif not options.dry_run:
            print(json.dumps(numbers, ensure_ascii=False)[:600])
            ShowStatus(Object.Load(options.name, root), False)
    elif options.command == "approve":
        thing.Approve(options.step, options.words, options.date, via=options.via, choice=options.choice)
        if options.json:
            ShowStep(Object.Load(options.name, root), options.step)
        else:
            ShowStatus(thing, False)
    elif options.command == "reject":
        thing.Reject(options.step, options.note, options.date)
        if options.json:
            ShowStep(Object.Load(options.name, root), options.step)
        else:
            ShowStatus(thing, False)
    elif options.command == "views":
        # The boxes a close-up's cut is taken from (closeups.json's "cut", in the full-size sheet's pixels).
        from PIL import Image
        sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
        if options.layout:
            thing.data["sheet_layout"] = options.layout
            thing.Log("sheet", "layout", layout=options.layout)
            thing.Save()
        hidden = thing.data.get("hidden_views", [])
        boxes, _ = measure.SheetViews(sheet, hidden, thing.data.get("sheet_layout"))
        found = measure.Calibrate(sheet, thing.data["size"], thing.data["ground_mm"], **measure.ReadAs(thing.data))
        print("{0}: {1} x {2} pixels, {3} views ({4})".format(
            thing.FileOf("sheet_full"), sheet.width, sheet.height, len(boxes),
            thing.data.get("sheet_layout") or "layout read by their count"))
        for view, box in zip(measure.ViewsOf(boxes), boxes):
            if box is None:
                print("  {0:<12} hidden by its set".format(view))
            elif view in found:
                box = found[view]["box"]
                print("  {0:<12} {1}  {2:.0f} px a metre".format(view, list(box), found[view]["pixelsPerMetre"]))
            else:
                print("  {0:<12} {1}".format(view, list(box)))
        # The sizes the views must share, held against one another (measure.Agreement, D13): told before the
        # user is asked to pass the sheet, after a draw and after a mend laid over it by hand.
        told = measure.Agreement(found, thing.data["size"])
        if told["drawn_size"]:
            print("  drawn {0} x {1} x {2} m by the elevations (its size {3} x {4} x {5} m)".format(
                *(told["drawn_size"] + [Metres(value) for value in thing.data["size"]])))
        if told["scale"].get("plans_to_elevations"):
            print("  plans drawn at {0:.2f} of the elevations' scale".format(told["scale"]["plans_to_elevations"]))
        if told["problems"]:
            print("  {0} size(s) off the other views' by more than {1:.0f} %:".format(
                len(told["problems"]), told["tolerance"] * 100))
            for problem in told["problems"]:
                print("    " + problem)
        else:
            print("  the views' sizes agree within {0:.0f} %".format(told["tolerance"] * 100))
    elif options.command == "accept":
        entry = {"view": options.view, "from": options.start, "to": options.end, "why": options.why.strip(),
                 "date": Today()}
        thing.data["accepted"].append(entry)
        # The measure judged without it: it runs again before anything after it.
        state = thing.StateOf("measure")
        if state["status"] == "passed" or state["status"] == "failed":
            state["status"] = "pending"
            state["why"] = "a disagreement was accepted since it ran: run it again"
            state.pop("fingerprint", None)
        thing.Log("measure", "accepted", **entry)
        thing.Save()
        ShowStatus(thing, False)
    elif options.command == "hide":
        # A part its set hides from a view (Sands' Sand Officer's eyes, under its head from behind) is drawn there
        # by nothing: its sheet cut from the set's has that view empty, and nothing reads it.  So is a view the
        # sheet draws untrue (the Sand Officer's plan, drawn in perspective from in front).
        thing.data["hidden_views"] = sorted(set(options.views), key=MEASURED_VIEWS.index)
        state = thing.StateOf("measure")
        if state["status"] == "passed" or state["status"] == "failed":
            state["status"] = "pending"
            state["why"] = "the views its set hides changed since it ran: run it again"
            state.pop("fingerprint", None)
        thing.Log("measure", "hidden", views=thing.data["hidden_views"], why=options.why.strip())
        thing.Save()
        ShowStatus(thing, False)
    elif options.command == "against":
        if options.reference:
            thing.data["sheet_reference"] = options.reference.replace(os.sep, "/")
            thing.Log("sheet", "held against", reference=thing.data["sheet_reference"])
            thing.Save()
        if not thing.data.get("sheet_reference"):
            raise PipelineError(thing.name + " has no sheet_reference: give --reference")
        found = runners.AgainstSet(thing)
        for view, numbers in found["views"].items():
            print("  {0:6s} mean {1} mm, worst band {2} mm, {3} m across to its set's {4}".format(
                view, numbers["mean_mm"], numbers["worst_band_mm"], *numbers["across_m"]))
        for problem in found["problems"]:
            print("  apart: " + problem)
        print("  ends {0}; overlay {1}".format(found["ends"], found["overlay"]))
    elif options.command == "volume":
        found = runners.Volume(thing, options.reference)
        print("  m3: hull {0}, model {1}{2}".format(found["hull_m3"], found["model_m3"],
              ", reference {0} (turned {1})".format(found["reference_m3"], found["reference"]["turn_degrees"])
              if options.reference else ""))
        for band in found["bands"]:
            line = "  {0:.2f}-{1:.2f} m  area m2: model {2} (envelope {3}), hull {4}".format(
                band["from"], band["to"], band["model"]["area_m2"], band["model_envelope"]["area_m2"],
                band["hull"]["area_m2"])
            if options.reference:
                line += ", reference {0}; shared {1:.0%}".format(band["reference"]["area_m2"],
                                                               band["model_reference_shared"])
            print(line + "; outside the hull {0:.1%}".format(band["model_outside_hull"]))
        print("  picture " + found["overlay"])
    elif options.command == "relief":
        found = runners.Relief(thing, options.depth, options.normal)
        for view, answer in found["views"].items():
            told = []
            if answer.get("depth", {}).get("fits"):
                told.append("depth {0} mm off on the mean".format(answer["depth"]["mean_abs_mm"]))
            elif "depth" in answer:
                told.append("depth not fitted")
            if "normal" in answer:
                told.append("faces {0} degrees off on the mean".format(answer["normal"]["mean_degrees"]))
            print("  {0}: {1}".format(view, "; ".join(told)))
        print("  picture " + found["overlay"])
    elif options.command == "outline":
        from PIL import Image
        count = int((options.end - options.start) / options.step + 1e-9)
        heights = [round(options.start + options.step * index, 4) for index in range(count + 1)]
        views = measure.Calibrate(Image.open(thing.PathOf("sheet_full")).convert("RGB"), thing.data["size"],
                                  thing.data["ground_mm"], **measure.ReadAs(thing.data))
        readings = {}
        for view in options.view:
            for axis in options.axis:
                profile, _ = measure.Outline(None, thing.data["size"], view, axis, heights, views=views)
                for radius, height in profile:
                    readings.setdefault(height, []).append(radius)
        profile = []
        for height in heights:
            found = readings.get(round(height, 4), [])
            if found:
                profile.append((round(sum(found) / len(found), 4), round(height, 4)))
                print("  z {0:.3f}  r {1:.4f}  ({2} readings, {3:.1f} mm apart)".format(
                    height, profile[-1][0], len(found), (max(found) - min(found)) * 1000.0))
            else:
                print("  z {0:.3f}  skipped (another part, or nothing drawn)".format(height))
        kept_value = {"views": options.view, "axes": options.axis, "date": Today(), "sheet": thing.FileOf("sheet_full"),
                      "profile": [list(pair) for pair in profile]}
        if options.fit == "circle":
            rows = [pair for pair in profile if pair[0] > options.wider_than]
            centre, radius, error = measure.FitCircle(rows)
            print("  a circle: its centre at z {0:.4f}, radius {1:.4f}, {2} mm off its rows at most".format(centre, radius, error))
            kept_value["circle"] = {"z": centre, "r": radius, "error_mm": error, "rows": len(rows)}
        if options.save:
            path = thing.PathOf("measures")
            kept = {}
            if os.path.exists(path):
                with open(path, encoding="utf-8") as file:
                    kept = json.load(file)
            kept[options.save] = kept_value
            with open(path, "w", encoding="utf-8", newline="\n") as file:
                file.write(json.dumps(kept, indent=1) + "\n")
            print("kept as '{0}' in {1}".format(options.save, thing.FileOf("measures")))
    elif options.command == "recipe":
        import combine
        import recipe
        if options.action == "adopt":
            changes, left = combine.Adopt(thing, dry_run=options.dry_run)
            if options.json:
                print(json.dumps({"object": thing.name, "changes": changes, "left": left,
                                  "written": bool(changes) and not options.dry_run}, ensure_ascii=False))
                return
            for change in changes:
                print("  " + change)
            for name in left:
                print("  {0}: where it stands is found by a node, or it is inside a group: not read back".format(name))
            print("{0}: {1}".format(thing.FileOf("recipe"), "nothing moved in the .blend" if not changes and not left else
                                    "nothing written" if not changes else
                                    "would be written" if options.dry_run else "written"))
            return
        if options.action == "write":
            said = recipe.Write(thing)
            if options.json:
                print(json.dumps({"object": thing.name, "recipe": thing.FileOf("recipe"), "nodes": len(said["nodes"])},
                                 ensure_ascii=False))
                return
            print("{0}: written, {1} nodes; its build reads it from now on".format(
                thing.FileOf("recipe"), len(said["nodes"])))
            return
        if options.action == "move":
            ways = (options.place is not None) + bool(options.auto) + (options.places is not None)
            if ways != 1 or (options.places is not None and options.moved is not None):
                raise PipelineError("move takes --id <node> --at <across> <down>, or --auto (with no --id, every "
                                    "node) to give it back to the layout, or --places <json> for several nodes "
                                    "at once")
            if options.places is not None:
                try:
                    places = json.loads(options.places)
                except ValueError:
                    raise PipelineError("--places is JSON, each node's id and its [across, down]: {0!r} does not "
                                        "read".format(options.places))
                moved = combine.MoveSeveral(thing, places, options.steps)
            else:
                moved = combine.Move(thing, options.moved, None if options.auto else options.place, options.steps)
            if options.json:
                print(json.dumps(moved, ensure_ascii=False))
                return
            print("{0}: {1}".format(thing.FileOf("steps_map" if options.steps else "recipe_map"),
                                    "nothing was moved" if not moved["moved"] else
                                    "{0} stand where they were put".format(", ".join(moved["moved"]))
                                    if options.places is not None else
                                    "{0} stand{1} where the layout puts {2}".format(
                                        ", ".join(moved["moved"]), "s" if len(moved["moved"]) == 1 else "",
                                        "it" if len(moved["moved"]) == 1 else "them") if options.auto else
                                    "{0} stands at {1}".format(options.moved, moved["at"][options.moved])))
            return
        if options.json:
            inside = tuple(name for name in (options.inside or "").split(",") if name)
            print(json.dumps(combine.Told(thing, inside), ensure_ascii=False))
            return
        said = recipe.Read(thing)
        if said is None:
            print("{0} has no recipe ({1}): its build is {2} alone".format(
                thing.name, thing.FileOf("recipe"), thing.FileOf("script")))
            return
        graph = combine.Graph(thing)
        print(recipe.Table(thing, said, combine.Conditions(thing, graph), combine.ModelCondition(thing, graph)))
    elif options.command == "combine":
        import combine
        done = combine.Run(thing, only=options.only, force=options.force, spend=options.spend,
                           dry_run=options.dry_run)
        if options.json:
            print(json.dumps(done, ensure_ascii=False))
            return
        for row in done["nodes"]:
            print("  {0:<14} {1:<11} {2}{3}{4}".format(
                row["node"], row["type"], row["did"],
                " in {0} s".format(row["seconds"]) if "seconds" in row else "",
                " ({0})".format(row["why"]) if row.get("why") else ""))
        model = done.get("model")
        if model and "stats" in model:
            stats = model["stats"]
            # A set's model is its parts put together: its numbers tell each part's triangles, and no skin.
            print("  the model {0}: {1} triangles, box {2} mm off, {3}".format(
                model["did"], stats.get("tris"), stats.get("bbox_err_mm"),
                "{0} parts".format(len(stats["parts"])) if "pieces" not in stats and "parts" in stats else
                "one closed piece" if stats.get("closed") and stats.get("pieces") == 1 else
                "{0} piece(s), {1} open edge(s)".format(stats.get("pieces"), stats.get("open_edges"))))
    elif options.command == "file":
        thing.data["files"][options.key] = options.path
        thing.Log("files", "set", key=options.key, path=options.path)
        thing.Save()
        print("{0} is {1}".format(options.key, thing.FileOf(options.key)))


if __name__ == "__main__":
    # Piped, Windows writes the locale's code page; the words kept are the user's, often Turkish.
    for stream in (sys.stdout, sys.stderr):
        if not stream.isatty():
            stream.reconfigure(encoding="utf-8")
    try:
        Main(sys.argv[1:])
    except (PipelineError, project.ProjectError) as error:
        sys.stderr.write("pipeline: {0}\n".format(error))
        sys.exit(2)
