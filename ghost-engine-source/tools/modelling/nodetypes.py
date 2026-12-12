"""The types a recipe's nodes are of (combined-modelling.md D13, D16): each a definition, <name>.json, and what
runs it, side by side: the engine's in node_types/ beside this file, a project's in the folder "types" beside its
objects' folder.

    {"format": 1,
     "does": "a skin set on another mesh's surface by rays along its own normals",
     "runs": "blender",
     "script": "lay.py",
     "in": {"skin": {"kind": "mesh"}, "onto": {"kind": "mesh"},
            "within": {"kind": "mesh", "optional": true, "closed": true},
            "reach_mm": {"kind": "number", "over": 0}, "fade_mm": {"kind": "number", "over": 0},
            "passes": {"kind": "whole", "from": 1, "to": 8, "optional": true, "with": "voxel_mm"},
            "voxel_mm": {"kind": "number", "over": 0, "optional": true, "with": "passes"}},
     "out": {"out": {"kind": "mesh"}}}

"runs" says where: blender (a node of the session, session.py: its script a module with Build(node, kit));
parametric, field and python (a process in that method's program, called with a request file nodekit.py reads);
group (a graph used as one node: "nodes", which read the group's own inputs as "in.<name>", and each output's
"from", the inner output it is); built in (file and where: no script, combine.py knows them).

What flows along a wire has a kind (WIRED): a mesh, a solid, an image, or values, anything JSON holds.  A setting
is an input too (D18), of a kind a recipe can write (SET): a number ("over", "from", "to"), a whole number, a
text, a choice ("choices"), a flag, a vector, a place, a file of the project's.  An input says "optional" or a
"default" or neither (then it is asked for), "many" when it takes several wires, "closed" when its mesh must be
one closed skin, "with" for an input given together with it or not at all, and "when" for the values of another
input that ask for it: {"when": {"edge": ["band"]}} is asked for when "edge" is band, and refused otherwise.

Nothing here runs a tool: the rules can be tested alone.
"""
import json
import os
import re

import project
from core import PipelineError

FILE_FORMAT = 1
TOOLS = os.path.dirname(os.path.abspath(__file__))
ENGINE_TYPES = os.path.join(TOOLS, "node_types")
WIRED = ("mesh", "solid", "image", "values")
SET = ("number", "whole", "text", "choice", "flag", "vector", "place", "file")
KINDS = WIRED + SET
PROCESSES = ("parametric", "field", "python")
RUNS = ("blender",) + PROCESSES + ("group", "builtin")
BUILT_IN = ("file", "where", "part")
ENDINGS = {"mesh": ".glb", "solid": ".step", "image": ".png"}      # what a process writes an output as; else .json
FILE_KINDS = {".glb": "mesh", ".gltf": "mesh", ".step": "solid", ".stp": "solid", ".png": "image", ".jpg": "image",
              ".jpeg": "image", ".json": "values"}
NAME = re.compile(r"^[a-z][a-z0-9_]{0,39}$")
TYPE_KEYS = ("format", "does", "runs", "script", "in", "out", "nodes", "cost")
INPUT_KEYS = ("kind", "says", "optional", "default", "many", "closed", "over", "from", "to", "choices", "with",
              "when")
OUTPUT_KEYS = ("kind", "says", "from")
PLACE_KEYS = ("at", "turn", "scale", "mirror")


def Number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def Whole(value):
    return isinstance(value, int) and not isinstance(value, bool)


def Numbers(value, count):
    return isinstance(value, list) and len(value) == count and all(Number(item) for item in value)


def Said(value):
    return isinstance(value, str) and bool(value.strip())


# ---- a value against what an input asks
def PlaceFault(place):
    """What is wrong with one place, or None: {"at": [x, y, z], "turn": degrees about up or three, "scale": over 0,
    "mirror": "x"}."""
    if not isinstance(place, dict):
        return "is not a place: {\"at\": [across, deep, up], \"turn\", \"scale\", \"mirror\"}"
    extra = sorted(set(place) - set(PLACE_KEYS))
    if extra:
        return "has keys a place does not know: {0} (it knows {1})".format(", ".join(extra), ", ".join(PLACE_KEYS))
    if not Numbers(place.get("at"), 3):
        return "has an \"at\" that is not three numbers in metres, in the object's frame: across, deep, up"
    turn = place.get("turn", 0)
    if not (Number(turn) or Numbers(turn, 3)):
        return "has a \"turn\" that is not degrees about up, or three about x, y and z"
    if not (Number(place.get("scale", 1.0)) and place.get("scale", 1.0) > 0):
        return "has a \"scale\" that is not a number over 0"
    if place.get("mirror", "x") != "x":
        return "has a \"mirror\" that is not \"x\": again, mirrored across the object's middle"
    return None


def ValueFault(spec, value):
    """What is wrong with a value for an input of this spec, in words that follow the input's name, or None."""
    kind = spec["kind"]
    if kind in ("number", "whole"):
        if not (Whole(value) if kind == "whole" else Number(value)):
            return "is {0!r}: a {1}".format(value, "whole number" if kind == "whole" else "number")
        if "over" in spec and not value > spec["over"]:
            return "is {0!r}: a number over {1:g}".format(value, spec["over"])
        if "from" in spec and value < spec["from"] or "to" in spec and value > spec["to"]:
            return "is {0!r}: {1}{2}".format(
                value, "from {0:g}".format(spec["from"]) if "from" in spec else "",
                "{0}to {1:g}".format(" " if "from" in spec else "", spec["to"]) if "to" in spec else "")
    elif kind == "text":
        if not Said(value):
            return "is {0!r}: words".format(value)
    elif kind == "choice":
        if value not in spec["choices"]:
            return "is {0!r}: one of {1}".format(value, ", ".join(str(choice) for choice in spec["choices"]))
    elif kind == "flag":
        if not isinstance(value, bool):
            return "is {0!r}: true or false".format(value)
    elif kind == "vector":
        if not Numbers(value, 3):
            return "is {0!r}: three numbers".format(value)
    elif kind == "place":
        places = value if isinstance(value, list) else [value]
        if not places:
            return "is an empty list: a place, or a list of places"
        for place in places:
            fault = PlaceFault(place)
            if fault:
                return fault
    elif kind == "file":
        if not Said(value):
            return "is {0!r}: a path in the project".format(value)
    elif kind in ("mesh", "solid", "image"):
        return "is written in the recipe: a {0} comes over a wire".format(kind)
    return None


# ---- a definition read and checked
def CheckType(name, said, where, folder):
    """Refuse a definition that does not read, in a sentence that names the key.  A group's nodes are checked when
    the library is whole (recipe.CheckGroup): they are of types too."""
    def Refuse(text):
        raise PipelineError("{0}: {1}".format(where, text))

    if not NAME.match(name):
        Refuse("a type's name is lower-case letters, digits and _, starting with a letter, at most 40")
    if not isinstance(said, dict):
        Refuse("a type is an object with \"format\", \"does\", \"runs\", \"in\" and \"out\"")
    unknown = sorted(set(said) - set(TYPE_KEYS))
    if unknown:
        Refuse("it has keys a type does not know: {0} (it knows {1})".format(", ".join(unknown), ", ".join(TYPE_KEYS)))
    if said.get("format") != FILE_FORMAT:
        Refuse("\"format\" is {0!r}, this pipeline reads {1}".format(said.get("format"), FILE_FORMAT))
    if not Said(said.get("does")):
        Refuse("\"does\" says what a node of this type does, in words")
    runs = said.get("runs")
    if runs not in RUNS:
        Refuse("\"runs\" is {0!r}: one of {1}".format(runs, ", ".join(RUNS)))
    if runs == "builtin" and name not in BUILT_IN:
        Refuse("\"runs\" is builtin: the pipeline's own types are {0}".format(", ".join(BUILT_IN)))
    scripted = runs in ("blender",) + PROCESSES
    if scripted != ("script" in said):
        Refuse("\"script\" is {0}: a type that runs in {1} {2}".format(
            "missing" if scripted else "given", runs, "is its script" if scripted else "has none"))
    if scripted:
        script = said["script"]
        if not Said(script) or "/" in script or "\\" in script or script.startswith("."):
            Refuse("\"script\" is {0!r}: a file beside the definition".format(script))
        if not os.path.isfile(os.path.join(folder, script)):
            Refuse("\"script\" names {0}, which is not beside it".format(script))
    if (runs == "group") != ("nodes" in said):
        Refuse("\"nodes\" is {0}: {1}".format(*(("missing", "a group is the nodes it holds") if runs == "group" else
                                                ("given", "only a group holds nodes"))))
    if "cost" in said and not Said(said["cost"]):
        Refuse("\"cost\" says what a run of it spends, in words")

    inputs = said.get("in", {})
    if not isinstance(inputs, dict):
        Refuse("\"in\" is an object: each input's name and what it takes")
    for port, spec in inputs.items():
        def Wrong(text, port=port):
            Refuse("input \"{0}\" {1}".format(port, text))

        if not NAME.match(port):
            Refuse("an input is named in lower-case letters, digits and _: {0!r}".format(port))
        if not isinstance(spec, dict) or spec.get("kind") not in KINDS:
            Wrong("says its \"kind\": one of {0}".format(", ".join(KINDS)))
        extra = sorted(set(spec) - set(INPUT_KEYS))
        if extra:
            Wrong("has keys an input does not know: {0} (it knows {1})".format(", ".join(extra), ", ".join(INPUT_KEYS)))
        kind = spec["kind"]
        if kind == "choice" and not (isinstance(spec.get("choices"), list) and spec["choices"]):
            Wrong("is a choice: its \"choices\" lists them")
        for key, kinds in (("choices", ("choice",)), ("over", ("number",)), ("from", ("number", "whole")),
                           ("to", ("number", "whole")), ("closed", ("mesh",)), ("many", WIRED)):
            if key in spec and kind not in kinds:
                Wrong("has \"{0}\", which is a {1}'s".format(key, " or a ".join(kinds)))
        for key in ("over", "from", "to"):
            if key in spec and not Number(spec[key]):
                Wrong("has a \"{0}\" that is not a number".format(key))
        for key in ("optional", "many", "closed"):
            if key in spec and not isinstance(spec[key], bool):
                Wrong("has a \"{0}\" that is not true or false".format(key))
        if "default" in spec:
            if kind in ("mesh", "solid", "image"):
                Wrong("has a default: a {0} comes over a wire".format(kind))
            fault = ValueFault(spec, spec["default"])
            if fault:
                Wrong("has a default that {0}".format(fault))
        if "with" in spec and spec["with"] not in inputs:
            Wrong("is given with \"{0}\", which is not an input".format(spec["with"]))
        when = spec.get("when", {})
        if not isinstance(when, dict) or not all(isinstance(values, list) and values for values in when.values()):
            Wrong("has a \"when\" that is not an input's name and the values that ask for this one")
        for other in when:
            if other not in inputs or other == port:
                Wrong("is asked for by \"{0}\", which is not another input".format(other))

    outputs = said.get("out")
    if not isinstance(outputs, dict) or not outputs:
        Refuse("\"out\" is an object: each output's name and its kind, the first the one a wire means by the node's "
               "name alone")
    for port, spec in outputs.items():
        if not NAME.match(port):
            Refuse("an output is named in lower-case letters, digits and _: {0!r}".format(port))
        by_ending = name == "file" and isinstance(spec, dict) and "kind" not in spec
        if not isinstance(spec, dict) or (spec.get("kind") not in KINDS and not by_ending):
            Refuse("output \"{0}\" says its \"kind\": one of {1}".format(port, ", ".join(KINDS)))
        extra = sorted(set(spec) - set(OUTPUT_KEYS))
        if extra:
            Refuse("output \"{0}\" has keys an output does not know: {1}".format(port, ", ".join(extra)))
        if (runs == "group") != ("from" in spec):
            Refuse("output \"{0}\" {1}".format(port, "says \"from\": the inner output it is" if runs == "group" else
                                               "has \"from\", which is a group's"))
    return said


def ReadFolder(folder, shown):
    """The types defined in a folder, by name: each its definition with where it lies ("name", "folder", "where")."""
    found = {}
    if not os.path.isdir(folder):
        return found
    for entry in sorted(os.listdir(folder)):
        if not entry.endswith(".json"):
            continue
        name, where = entry[:-len(".json")], shown + "/" + entry
        try:
            with open(os.path.join(folder, entry), encoding="utf-8") as file:
                said = json.load(file)
        except ValueError as error:
            raise PipelineError("{0} is not JSON: {1}".format(where, error))
        CheckType(name, said, where, folder)
        found[name] = dict(said, name=name, folder=folder, where=where)
    return found


def ProjectFolder(root):
    """Where a project's own types lie, as the project writes paths: the folder "types" beside its objects'."""
    return (os.path.dirname(project.Settings(root)["objects"]) + "/types").lstrip("/")


def Library(thing=None, root=None, engine=ENGINE_TYPES):
    """Every type a recipe may use, by name: the engine's, and the project's own (D16; the project an object's,
    or the one at root).  A project's type of an engine's name is refused: a name means one thing."""
    library = ReadFolder(engine, "tools/modelling/node_types")
    for found in library.values():
        found["of"] = "engine"
    root = thing.root if thing is not None else root
    if root is not None:
        shown = ProjectFolder(root)
        own = ReadFolder(os.path.join(root, *shown.split("/")), shown)
        for name, found in own.items():
            if name in library:
                raise PipelineError("{0}: the engine has a type '{1}' ({2}): a project's type takes a name of its "
                                    "own".format(found["where"], name, library[name]["where"]))
            found["of"] = "project"
        library.update(own)
    return library


def Files(found):
    """The files a type is: its definition, and its script."""
    files = [os.path.join(found["folder"], found["name"] + ".json")]
    if "script" in found:
        files.append(os.path.join(found["folder"], found["script"]))
    return files


def First(found):
    """The output a wire means by the node's name alone: the first written."""
    return next(iter(found["out"]))


def Words(spec):
    """An input as the types' list tells it."""
    kind = spec["kind"]
    words = kind
    if kind == "choice":
        words = " | ".join(str(choice) for choice in spec["choices"])
    if spec.get("many"):
        words += ", several"
    if "over" in spec:
        words += " over {0:g}".format(spec["over"])
    if "from" in spec or "to" in spec:
        words += " {0}{1}".format("from {0:g}".format(spec["from"]) if "from" in spec else "",
                                  " to {0:g}".format(spec["to"]) if "to" in spec else "")
    if spec.get("closed"):
        words += ", closed"
    if "default" in spec:
        words += ", {0} unless said".format(json.dumps(spec["default"]))
    elif spec.get("optional"):
        words += ", if wanted"
    if "when" in spec:
        words += ", when " + " and ".join("{0} is {1}".format(other, " or ".join(str(value) for value in values))
                                          for other, values in spec["when"].items())
    return words


def Table(library):
    """The types as text: each with what it does, where it runs, and its inputs and outputs."""
    lines = []
    for name in sorted(library, key=lambda name: (library[name]["of"] != "engine", name)):
        found = library[name]
        lines.append("{0}  ({1}, runs {2}{3}): {4}".format(
            name, "the engine's" if found["of"] == "engine" else "the project's", found["runs"],
            ", " + found["cost"] if "cost" in found else "", found["does"]))
        for port, spec in found.get("in", {}).items():
            lines.append("    in   {0:<12} {1}{2}".format(port, Words(spec),
                                                           ("  " + spec["says"]) if "says" in spec else ""))
        for port, spec in found["out"].items():
            lines.append("    out  {0:<12} {1}{2}".format(port, spec.get("kind", "by the file's ending"),
                                                           ("  " + spec["says"]) if "says" in spec else ""))
    return "\n".join(lines)
