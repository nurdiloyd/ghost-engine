"""The modelling pipeline (modelling-pipeline.md; made in Sands, its plan D244, G82): AnyMachine's method as steps with gates, one object at a time.

    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] list
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] new <name> --title "the toolbox" --slug toolbox \\
        --asset prop-toolbox --size 0.6 0.3 0.35
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] status <name> [--json]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] prompt <name> look|views [--force]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] run <name> <step> [--spend] [--dry-run]
        [--count 4] [--from idea-NN]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] approve <name> <step> --words "<the user's own words>"
        [--choice idea-NN]
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] check <name> <step> --why "<what was looked at and seen>"
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] reject <name> <step> --note "<what to mend>"
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] file <name> <key> <path>
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] views <name>
    python -I ghost-engine-source/tools/modelling/pipeline.py [--project <folder>] outline <name> --view front --axis 0 --from 0.9 --to 1.11         [--step 0.01] [--save <part>]

The steps, their gates and the state file are core.py's; the tools each step runs are runners.py's.
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import project  # noqa: E402
from core import Object, PipelineError, MAKES, STEP_NAMES, DEFAULT_FILES, Today  # noqa: E402
import runners  # noqa: E402
import spaces  # noqa: E402
import sheetviews  # noqa: E402

TEMPLATES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "templates")
MARKS = {"passed": "ok", "pending": "..", "stale": "!!", "absent": "--", "failed": "XX", "rejected": "no"}


def Metres(value):
    return ("{0:.3f}".format(value)).rstrip("0").rstrip(".")


BUDGET = "the triangles its prepare step cuts it to, when its agent wants fewer; left out, the game draws the full model"
TEXTURE = "its maps' size, when its agent wants to say it here; left out, its build script's own"


def ShowStatus(thing, as_json):
    summary = thing.Summary()
    if as_json:
        print(json.dumps(summary, indent=1, ensure_ascii=False))
        return
    size = " x ".join(Metres(value) for value in summary["size"])
    print("{0} ({1}{2}): {3} m{4}{5}".format(
        summary["name"], "" if summary["kind"] == "prop" else "a " + summary["kind"] + ", ", summary["asset"], size,
        ", {0} triangles in the game".format(summary["budget"]) if summary["budget"] else "",
        ", {0} texture".format(summary["texture"]) if summary["texture"] else ""))
    if summary["parent"]:
        print("  a part of {0}, {1}".format(summary["parent"], "its design its own" if summary["own_design"]
                                            else "its look " + summary["look_source"] if summary["look_source"]
                                            else "cut {0} of its look".format(summary["cut"])))
    if summary["parts"]:
        print("  a set of " + ", ".join(summary["parts"]))
        for part, places in thing.Placed().items():
            print("    {0:<20} {1}".format(part, "; ".join("at {0} m, turned {1} degrees{2}".format(
                place["at"], place.get("turn", 0.0), ", and its mirrored twin" if place.get("mirror") else "")
                for place in Object.Places(places))))
    for row in summary["steps"]:
        line = "  [{0}] {1:<9} {2:<8}".format(MARKS[row["condition"]], row["step"], row["condition"])
        if row["passed"] and row["condition"] == "passed":
            passed = row["passed"]
            line += " {0}".format(passed["date"])
            if passed.get("choice"):
                line += " picked " + passed["choice"]
            if passed.get("by") == "history":
                line += " before the pipeline had this step"
            elif passed.get("by") == "parts":
                line += " each part's own"
            elif passed.get("by") == "check":
                line += " checked: " + passed.get("words", "")
            elif row["numbers"].get("cut"):
                line += " cut {0} of {1}'s look".format(row["numbers"]["cut"], row["numbers"].get("set"))
            elif passed.get("words"):
                line += ' "{0}"'.format(passed["words"])
            elif passed.get("via") in ("app", "panel"):
                line += " approved in the " + passed["via"]
            elif row["numbers"].get("tris") is not None:
                line += " {0} triangles".format(row["numbers"]["tris"])
        elif row["why"]:
            line += " " + row["why"]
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
# set's): a prop is a working piece of equipment with no people near it; a character is a figure, and its parts
# are pieces of it (Sands' D251, the Sand Officer's sheet).
SHEET_SAYS = {
    "prop": {"made": "made as a real, working piece of equipment.",
             "alone": "no people, no floor, no sand, no other objects."},
    "character": {"made": "made as a finished figure of a game character, to be rigged and animated.",
                  "alone": "no other figures, no floor, no sand, no other objects."},
}


VIEWS_UNLESS_SAID = ("front", "left", "back")
COUNTS = {1: "One view", 2: "Two separate views", 3: "Three separate views"}
# What a plan's line says after its name: which way round it lies.
PLAN_LINES = {"top": ": straight down from directly above, its front edge at the bottom of the view, its left end on "
                     "the left",
              "bottom": ": its underside, straight up from directly below, its front edge at the top of the view, its "
                        "left end on the left"}


def SheetViews(look):
    """What the views' prompt says of its views: the look's "views", up to three that matter for the object and that
    the look does not show, each a line with what the look's own word for it says it shows and hides ("left": "the
    panel's thin edge")."""
    views = look.get("views") or VIEWS_UNLESS_SAID
    if not isinstance(views, (list, tuple)) or not all(isinstance(view, str) for view in views):
        raise PipelineError("the look's \"views\" is a list of up to three of " + ", ".join(sheetviews.VIEW_NAMES))
    try:
        sheetviews.LayoutNamed(",".join(views))
    except SystemExit as error:
        raise PipelineError("the look's \"views\": {0}".format(error))
    lines = []
    for view in views:
        said = look.get(view) or ""
        if not isinstance(said, str):
            raise PipelineError("the look's \"{0}\" is what the {0} view shows, in words, not {1!r}".format(view, said))
        said = said.strip().rstrip(".").strip()
        lines.append("- " + sheetviews.VIEW_NAMES[view] + (" ({0})".format(said) if said else "") +
                     PLAN_LINES.get(view, ""))
    return {"count": COUNTS[len(views)], "views": "\n".join(lines),
            "plans": "; a plan stands on no ground and casts no shadow" if set(views) & set(PLAN_LINES) else ""}


def Prompt(thing, which, force):
    look = dict(thing.data.get("look", {}))
    look.setdefault("wear", "")  # asked only when it matters: unsaid, the prompts say nothing of it
    if which == "look":
        # The ideas are drawn from the brief: object.json's "look" says it in the template's words (subject,
        # description, size, front, colours, its wear if one was asked for and, unless the object says its own, its kind's in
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
    look.setdefault("size", "{0} metres long, {1} metres deep and {2} metres high".format(
        *(Metres(value) for value in thing.data["size"])))
    # What it is made as and what else may be in frame are its kind's, a part's its set's (a character's
    # head is a piece of a figure, never a working piece of equipment), unless its "look" says its own.
    whole = thing.Whole()
    kind = (whole.data if whole else thing.data).get("kind", "prop")
    for key, value in SHEET_SAYS.get(kind, SHEET_SAYS["prop"]).items():
        look.setdefault(key, value)
    look.update(SheetViews(look))
    WritePrompt(thing.PathOf("sheet_prompt"), Fill("sheet.txt", look, "the views' prompt"), force)


def MovedOnMap(options, move):
    """A map's boxes moved as its command's words ask: one put somewhere (--id, --at) or given back (--auto), every
    one given back, or several at once (--places)."""
    ways = (options.place is not None) + bool(options.auto) + (options.places is not None)
    if ways != 1 or (options.places is not None and options.moved is not None) or \
            (options.place is not None and options.moved is None):
        raise PipelineError("{0} takes --id <box> --at <across> <down>, or --auto (with no --id, every box) to give "
                            "it back to the layout, or --places <json> for several boxes at once".format(
                                options.command))
    if options.places is None:
        return move(name=options.moved, at=None if options.auto else options.place)
    try:
        places = json.loads(options.places)
    except ValueError:
        raise PipelineError("--places is JSON, each box's name and its [across, down]: {0!r} does not read".format(
            options.places))
    return move(places=places)


def MovedWords(moved):
    return "{0}: {1}".format(moved["map"], ", ".join(moved["moved"]) + " moved" if moved["moved"] else
                             "nothing was moved")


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
    objects_map.add_argument("--of", help="with --auto alone: the boxes of this set's parts, on its own map of them")
    objects_map.add_argument("--auto", action="store_true", help="the box stands where the layout puts it again "
                                                                 "(with no --id, every box)")
    objects_map.add_argument("--places", help="several boxes at once, as JSON, each box's name and its "
                                              "[across, down]")
    objects_map.add_argument("--json", action="store_true")
    detail = commands.add_parser("detail", help="everything the editor's modelling panel shows of one object, as "
                                                "JSON")
    detail.add_argument("name")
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
                      help="as the editor's panel makes one: its name, title and size checked, its slug and "
                           "model following its name and kind")
    Retired(made, "panel")
    made.add_argument("--json", action="store_true", help="answer with the object's status as JSON")
    made.add_argument("--size", type=float, nargs=3, required=True, metavar=("LONG", "DEEP", "HIGH"))
    made.add_argument("--budget", type=int, help=BUDGET)
    made.add_argument("--texture", type=int, help=TEXTURE)
    made.add_argument("--tolerance", type=float, default=5.0,
                      help="millimetres a set's joint may be off")
    part = commands.add_parser("part", help="a part of a set: its own model, its look a cut of the set's look")
    part.add_argument("set", help="the set's name, whose look has passed")
    part.add_argument("name")
    part.add_argument("--title", required=True)
    whence = part.add_mutually_exclusive_group(required=True)
    whence.add_argument("--cut", type=float, nargs=4, metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"),
                        help="the part's box in the set's look, in its pixels")
    whence.add_argument("--look", help="a picture of its own the user approved, relative to the project")
    part.add_argument("--size", type=float, nargs=3, required=True, metavar=("LONG", "DEEP", "HIGH"))
    part.add_argument("--budget", type=int, help=BUDGET)
    part.add_argument("--texture", type=int, help=TEXTURE)
    part.add_argument("--tolerance", type=float, default=5.0,
                      help="millimetres a set's joint may be off")
    part.add_argument("--panel", action="store_true",
                      help="as the editor's panel makes one: a cut of the set's look, its name, title and size "
                           "checked")
    Retired(part, "panel")
    part.add_argument("--json", action="store_true", help="answer with the part's status as JSON")
    adopt = commands.add_parser("adopt", help="an object made on its own, its design its own, taken in as a set's part")
    adopt.add_argument("set")
    adopt.add_argument("name")
    assemble = commands.add_parser("assemble", help="a part put somewhere in its set, when its agent wants it elsewhere than it was "
                                              "built (the set's assembly.json)")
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
    prompt.add_argument("which", choices=["look", "views"])
    prompt.add_argument("--force", action="store_true")
    run = commands.add_parser("run")
    run.add_argument("name")
    run.add_argument("step", choices=STEP_NAMES)
    run.add_argument("--spend", action="store_true", help="allow a drawing (the look's, the model's views) to be made, which costs")
    run.add_argument("--dry-run", action="store_true")
    run.add_argument("--count", type=int, help="look: how many ideas to draw (four unless said)")
    run.add_argument("--from", dest="source", help="look: draw each idea as an edit of this idea (idea-NN), the prompt "
                                                   "saying what to change")
    run.add_argument("--only", choices=list(MAKES), help="model: one of its makes alone: its views (drawn, with --spend), "
                                                         "its build or its review; the build and the review when left out")
    run.add_argument("--angle", type=float, nargs="+", action="append", metavar="DEGREES",
                     help="model: where it is seen from beside the look, turned until it stands as the look "
                          "does: yaw from its front toward its own right, pitch up and, when it matters, the distance "
                          "in its half diagonals; one for each figure of the look, from the left; as the last time "
                          "when left out")
    run.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    Retired(run)
    approve = commands.add_parser("approve")
    approve.add_argument("name")
    approve.add_argument("step", choices=STEP_NAMES)
    approve.add_argument("--words", default="", help="the user's own words, as they said them; only a press in the "
                                                     "editor's panel (--via panel) passes without them")
    approve.add_argument("--date", help="when they said them, YYYY-MM-DD; today when left out")
    approve.add_argument("--choice", help="look: the idea the user picked, idea-NN")
    approve.add_argument("--via", choices=["editor", "panel"], help="where the words were given, kept beside them")
    approve.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    Retired(approve)
    checked = commands.add_parser("check", help="a step the session passes itself once it has looked (prepare): never one "
                                                "the user passes")
    checked.add_argument("name")
    checked.add_argument("step", choices=STEP_NAMES)
    checked.add_argument("--why", required=True, help="what was looked at and what was seen")
    checked.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    reject = commands.add_parser("reject")
    reject.add_argument("name")
    reject.add_argument("step", choices=STEP_NAMES)
    reject.add_argument("--note", required=True)
    reject.add_argument("--date")
    reject.add_argument("--json", action="store_true", help="answer with the step's row and the object's next step")
    Retired(reject)
    placed = commands.add_parser("file")
    placed.add_argument("name")
    placed.add_argument("key", choices=sorted(DEFAULT_FILES))
    placed.add_argument("path", help="relative to the project, forward slashes; may use {images}, {drafts}, "
                                     "{object}, {slug}, {asset}")
    views = commands.add_parser("views", help="the sheet's views, their boxes in its full-size pixels and their scale")
    views.add_argument("name")
    views.add_argument("--layout", type=sheetviews.LayoutNamed,
                       help="record how the sheet lays its views (object.json's \"sheet_layout\"), for a sheet "
                            "placed by hand: their names in one row, front,left,back; the views step records it from "
                            "the prompt it drew with")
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
    steps_map = commands.add_parser("steps-map", help="move boxes of the editor's map of an object's steps "
                                                      "(steps-map.json, beside it)")
    steps_map.add_argument("name")
    steps_map.add_argument("--id", dest="moved", help="the box: a step's name")
    steps_map.add_argument("--at", dest="place", type=float, nargs=2, metavar=("ACROSS", "DOWN"),
                           help="its corner, in the map's units (points at the boxes' own size)")
    steps_map.add_argument("--auto", action="store_true", help="the box stands where the layout puts it again; "
                                                               "with no --id, every box")
    steps_map.add_argument("--places", help="several boxes at once, as JSON, each box's name and its [across, "
                                            "down]: all of them stand there, or none")
    steps_map.add_argument("--json", action="store_true")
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
        where = spaces.Spaces(project.Root())
        moved = MovedOnMap(options, lambda **asked: spaces.MoveOnObjectsMap(where, of=options.of, **asked))
        print(json.dumps(moved, ensure_ascii=False) if options.json else MovedWords(moved))
        return
    if options.command == "detail":
        if options.name not in Object.All():
            raise PipelineError("no object '{0}' in {1}".format(options.name, project.Root()))
        shown = spaces.Shown(spaces.Spaces(project.Root()), Object.Load(options.name))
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
                            count=options.count, source=options.source, angle=options.angle, only=options.only)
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
    elif options.command == "check":
        thing.Check(options.step, options.why)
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
        # Where each view lies on the full-size sheet, and its scale: a set's places are read off them.
        from PIL import Image
        sheet = Image.open(thing.PathOf("sheet_full")).convert("RGB")
        if options.layout:
            thing.data["sheet_layout"] = options.layout
            thing.Log("model", "layout", layout=options.layout)
            thing.Save()
        hidden = thing.data.get("hidden_views", [])
        boxes, _ = sheetviews.SheetViews(sheet, hidden, thing.data.get("sheet_layout"))
        found = sheetviews.Calibrate(sheet, thing.data["size"], **sheetviews.ReadAs(thing.data))
        print("{0}: {1} x {2} pixels, {3} views ({4})".format(
            thing.FileOf("sheet_full"), sheet.width, sheet.height, len(boxes),
            thing.data.get("sheet_layout") or "layout read by their count"))
        for view, box in zip(sheetviews.ViewsOf(boxes, thing.data.get("sheet_layout")), boxes):
            if box is None:
                print("  {0:<12} hidden by its set".format(view))
            elif view in found:
                box = found[view]["box"]
                print("  {0:<12} {1}  {2:.0f} px a metre".format(view, list(box), found[view]["pixelsPerMetre"]))
            else:
                print("  {0:<12} {1}".format(view, list(box)))
    elif options.command == "outline":
        from PIL import Image
        count = int((options.end - options.start) / options.step + 1e-9)
        heights = [round(options.start + options.step * index, 4) for index in range(count + 1)]
        views = sheetviews.Calibrate(Image.open(thing.PathOf("sheet_full")).convert("RGB"), thing.data["size"],
                                  **sheetviews.ReadAs(thing.data))
        readings = {}
        for view in options.view:
            for axis in options.axis:
                profile, _ = sheetviews.Outline(None, thing.data["size"], view, axis, heights, views=views)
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
            centre, radius, error = sheetviews.FitCircle(rows)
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
    elif options.command == "steps-map":
        import maps
        moved = MovedOnMap(options, lambda **asked: maps.MoveSteps(thing, **asked))
        print(json.dumps(moved, ensure_ascii=False) if options.json else MovedWords(moved))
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
