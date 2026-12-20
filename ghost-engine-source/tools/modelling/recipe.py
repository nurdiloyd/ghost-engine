"""An object's recipe (combined-modelling.md D13): its build as a graph of nodes, each of a type, wired freely,
in place of one build script.

recipe.json, in the object's folder where build.py would be:

    {"format": 2,
     "nodes": [
      {"id": "ball", "type": "file", "set": {"file": "{drafts}/kept/head-sculpt-21.glb", "made": "the live sculpt"}},
      {"id": "smile", "type": "file", "set": {"file": "{object}/smile.json"}},
      {"id": "mouth_at", "type": "where", "set": {"at": [0.0, 0.166, 0.0735]}},
      {"id": "tube", "type": "smile_tube", "in": {"base": "ball", "line": "smile", "where": "mouth_at"}},
      {"id": "cut", "type": "boolean", "in": {"a": "ball", "b": "tube.placed"},
       "set": {"operation": "difference", "edge": "tool"},
       "note": {"feature": "the smile", "needs": ["slot", "curved"], "why": "a slot narrower than the skin's faces"}}],
     "model": "cut"}

A node is its "id", its "type" (nodetypes.py: the engine's types and the project's own), "in" (an input's name to
the output it is wired from: "node" for that node's first output, "node.output" for another, "node.output.key"
for one key of an output that is values; a list where the input takes several), "set" (an input's name to the
value written for it) and, if wanted, "note": "feature", "needs" and "why", words that change nothing made.  An
input is wired or set, never both; one that is neither takes its type's default and is refused when it has none.
A node reads only nodes written before it.  "model" names the mesh that is the object's build.

A set (D37) is built by a recipe too: each of its parts a node of the type `part`, whose two outputs are the
part's checked model and its baked one as the part's own steps made them, wired into an `assemble` that stands
them where assembly.json says; "game" names the mesh that is the set's bake, as "model" names its build.  A set
with no recipe.json has the plain one, reckoned from its parts each time it is read (Reckoned), so nothing need
be written until the graph is to be changed.

Nothing in a type says what its mesh is for: a base, a tool and a guide are what a mesh is wired to, and one type
is used as often as wanted, with other wires and other settings (D16).  A node of a group's type is laid open
when the recipe is read (Laid): the group's nodes become nodes of the graph named "<node>/<inner>", so the run
knows only plain nodes.

A path is the project's: under the object's folder unless it starts from one of the project's ({drafts},
{images}, {object}, {concepts}, {models}, {kit}, {kit_helpers}, {types}); never an absolute one, never out of the
project.

records.json, beside the recipe, is what each build of it taught (D6), appended to and never rewritten: for
each node made anew its type, what it was set and wired to and its note, the whole model's measure before and,
once the measure has run, after (D5), and the user's word at the review.  It is a file of its own because the
build reads the recipe: a file the build read and then wrote would make its own step stale.

Nothing here runs a tool (combine.py does): the rules can be tested alone.
"""
import json
import os

import nodetypes
import placing
from core import DEFAULT_FILES, PipelineError, Today
from nodetypes import Said

FILE_FORMAT = 2
RECIPE_KEYS = ("format", "nodes", "model", "game")
NODE_KEYS = ("id", "type", "in", "set", "note")
# The box the editor's graph shows the object's breakdown step as, first of the build's inside (combined-modelling.md
# D41): no node of a recipe is named so.
BREAKDOWN = "breakdown"
# The reckoned recipe's own nodes, and the breakdown's box, which a part's node is not named as.
RECKONED = ("places", "whole", "sheet", "bands", "game", BREAKDOWN)
NOTE_KEYS = ("feature", "needs", "why")
GIVEN = "in"                 # what a group's nodes call the group's own inputs: "in.<name>"


def A(kind):
    """A kind as a sentence names it: a mesh, an image, values."""
    return "values" if kind == "values" else ("an " if kind[0] in "aeiou" else "a ") + kind


# ---- the recipe read and checked
# Inputs a node type no longer has, dropped from a recipe written before, by type: the measure's band at the
# ground, taken out on 2026-12-21 (modelling-pipeline.md D14).
RETIRED = {"measure": ("ground_mm",)}


def Retire(said):
    """A recipe written before an input was taken out of its node's type, read as if it never had it."""
    for node in said.get("nodes", []) if isinstance(said, dict) else []:
        if isinstance(node, dict) and isinstance(node.get("set"), dict):
            for key in RETIRED.get(node.get("type"), ()):
                node["set"].pop(key, None)


def Read(thing):
    """The object's recipe, checked, or None when it has none: its build is build.py alone.  A set's with no file
    is the plain one, reckoned from its parts (D39 a)."""
    path = thing.PathOf("recipe")
    written = os.path.isfile(path)
    parts = thing.Parts() if thing.IsSet() else None
    if not written and parts is None:
        return None
    where = thing.FileOf("recipe") if written else "{0}'s recipe, reckoned from its parts".format(thing.name)
    library = nodetypes.Library(thing)
    stamp = [(path, os.stat(path).st_mtime_ns, os.stat(path).st_size)] if written else [parts]
    for found in library.values():
        for file in nodetypes.Files(found):
            stamp.append((file, os.stat(file).st_mtime_ns, os.stat(file).st_size))
    known = getattr(thing, "recipe_read", None)
    if known and known[0] == stamp:
        return known[1]
    if written:
        try:
            with open(path, encoding="utf-8") as file:
                said = json.load(file)
        except ValueError as error:
            raise PipelineError("{0} is not JSON: {1}".format(where, error))
        Retire(said)
    else:
        said = Reckoned(thing)
    Check(said, where, thing.Resolve, library, parts, thing.name)
    thing.recipe_read = (stamp, said)
    thing.recipe_library = library
    return said


def IsWritten(thing):
    """Whether the recipe is a file of the object's: a set's may be the reckoned one."""
    return os.path.isfile(thing.PathOf("recipe"))


def PartIds(name, parts):
    """The id of each part's node in a set's reckoned recipe: the part's name less the set's before it
    (sand_officer_head: head), or its whole name where that is no id, another part's, or a node of the reckoned
    recipe's own."""
    ids = {}
    for part in parts:
        short = part[len(name) + 1:] if part.startswith(name + "_") else part
        if not nodetypes.NAME.match(short) or short in RECKONED or short == GIVEN or short in ids.values():
            short = part
        if short in RECKONED or short == GIVEN or short in ids.values():
            short = "part_" + part
        ids[part] = short[:40]
    return ids


def Reckoned(thing):
    """A set's plain recipe (D39 a): a part for each of its parts, its assembly as values, the checked models put
    together as the model and measured against its sheet, and the baked ones put together as the game mesh."""
    ids = PartIds(thing.name, thing.Parts())
    patterns = dict(DEFAULT_FILES, **thing.data.get("files", {}))
    nodes = [{"id": ids[part], "type": "part", "set": {"object": part}} for part in ids]
    nodes += [
        {"id": "places", "type": "file", "set": {"file": patterns["assembly"]}},
        {"id": "whole", "type": "assemble", "in": {"parts": list(ids.values()), "places": "places"}},
        {"id": "sheet", "type": "file", "set": {"file": patterns["sheet_full"]}},
        {"id": "bands", "type": "measure", "in": {"mesh": "whole", "sheet": "sheet"},
         "set": {"tolerance_mm": thing.data["outline_mm"]}},
        {"id": "game", "type": "assemble",
         "in": {"parts": [name + ".baked" for name in ids.values()], "places": "places"}}]
    return {"format": FILE_FORMAT, "nodes": nodes, "model": "whole", "game": "game"}


def Write(thing):
    """A set's reckoned recipe written as its recipe.json, to be changed from there (D39 a).  Refused when one
    is written already, and of an object that is one model."""
    if not thing.IsSet():
        raise PipelineError("{0} is one model: a recipe is reckoned of a set, from its parts".format(thing.name))
    if IsWritten(thing):
        raise PipelineError("{0} is written already".format(thing.FileOf("recipe")))
    said = Reckoned(thing)
    Check(said, thing.FileOf("recipe"), thing.Resolve, nodetypes.Library(thing), thing.Parts(), thing.name)
    path = thing.PathOf("recipe")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    lines = ["{", " \"format\": {0},".format(FILE_FORMAT), " \"nodes\": ["]
    lines += ["  " + json.dumps(node, ensure_ascii=False) + ("," if index + 1 < len(said["nodes"]) else "")
              for index, node in enumerate(said["nodes"])]
    lines += [" ],", " \"model\": {0},".format(json.dumps(said["model"])),
              " \"game\": {0}".format(json.dumps(said["game"])), "}"]
    with open(path + ".new", "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")
    os.replace(path + ".new", path)
    return said


def LibraryOf(thing):
    """The types the object's recipe was read with (Read), or read now."""
    return getattr(thing, "recipe_library", None) or nodetypes.Library(thing)


def Check(said, where="recipe.json", resolve=None, library=None, parts=None, whole="the object"):
    """Refuse a recipe that does not read, in a sentence that names the node and the key.  resolve, when given,
    turns a path as written into the project's (core.Object.Resolve) and refuses one that is not the project's.
    parts: a set's parts, when the recipe is a set's (whole, its name); None of one model's, which reads no part
    and names no game mesh."""
    library = nodetypes.Library() if library is None else library

    def Refuse(text):
        raise PipelineError("{0}: {1}".format(where, text))

    if not isinstance(said, dict):
        Refuse("a recipe is an object with \"format\", \"nodes\" and \"model\"")
    unknown = sorted(set(said) - set(RECIPE_KEYS))
    if unknown:
        Refuse("it has keys a recipe does not know: {0} (it knows {1})".format(
            ", ".join(unknown), ", ".join(RECIPE_KEYS)))
    if said.get("format") != FILE_FORMAT:
        Refuse("\"format\" is {0!r}, this pipeline reads {1}{2}".format(
            said.get("format"), FILE_FORMAT,
            ": a recipe of format 1 was a base and its parts, and is written again as a graph" if
            said.get("format") == 1 else ""))
    nodes = said.get("nodes")
    if not isinstance(nodes, list) or not nodes:
        Refuse("\"nodes\" is a list of nodes")
    for name in sorted(library):
        if library[name]["runs"] == "group":
            CheckGroup(name, library, ())
    scope = CheckNodes(nodes, library, Refuse, resolve)
    if BREAKDOWN in scope:
        Refuse("a node is named '{0}', which the graph calls the object's breakdown step by (combined-modelling.md "
               "D41): name it otherwise".format(BREAKDOWN))
    model = said.get("model")
    if not Said(model):
        Refuse("\"model\" names the mesh that is the object's build: a node, or \"node.output\"")
    kind = WireKind(model, scope, None, lambda text: Refuse("\"model\" " + text))[0]
    if kind != "mesh":
        Refuse("\"model\" is '{0}', which is {1}: the object's build is a mesh".format(
            model, A(kind)))
    if "game" in said:
        if parts is None:
            Refuse("\"game\" names a set's baked model; one model's game mesh is not built yet "
                   "(combined-modelling.md M5)")
        game = said["game"]
        if not Said(game):
            Refuse("\"game\" names the mesh that is the set's bake: a node, or \"node.output\"")
        kind = WireKind(game, scope, None, lambda text: Refuse("\"game\" " + text))[0]
        if kind != "mesh":
            Refuse("\"game\" is '{0}', which is {1}: the set's bake is a mesh".format(game, A(kind)))
    CheckParts(said, library, parts, whole, Refuse)
    return said


def Leading(plain, wire):
    """The plain nodes a wire is made from: its node, and every node that one reads."""
    by_id = {node["id"]: node for node in plain}
    needed, waiting = set(), [wire["node"]]
    while waiting:
        name = waiting.pop()
        if name not in needed:
            needed.add(name)
            waiting += [other["node"] for wires in by_id[name]["in"].values() for other in wires]
    return needed


def CheckParts(said, library, parts, name, Refuse):
    """A part is a set's (D37): a node of the type names one of the set's parts, in a set's recipe alone, and each
    of the set's parts is read by what leads to the model, since the set is placed as every one of them."""
    plain, model, tops, game = Laid(said, library)
    nodes = [node for node in plain if node["type"] == "part"]
    if parts is None:
        if nodes:
            Refuse("node '{0}' is a part, and {1} is one model: a part is a node of a set's recipe".format(
                nodes[0]["id"], name))
        return
    for node in nodes:
        if node["set"].get("object") not in parts:
            Refuse("node '{0}': \"object\" is {1!r}: {2}'s parts are {3}".format(
                node["id"], node["set"].get("object"), name, ", ".join(parts) or "none yet"))
    leading = Leading(plain, model)
    read = {node["set"]["object"] for node in nodes if node["id"] in leading}
    left = [part for part in parts if part not in read]
    if left:
        Refuse("{0} {1} of {2} that nothing leading to the model reads: a set is built and placed as every "
               "one of its parts".format(", ".join(left), "is a part" if len(left) == 1 else "are parts", name))


def OutputKinds(node, found):
    """Each output's kind of a node of this type: as its type says, but a file's, which is its file's ending's."""
    if found["name"] != "file":
        return {port: spec["kind"] for port, spec in found["out"].items()}
    ending = os.path.splitext(str(node.get("set", {}).get("file", "")))[1].lower()
    return {nodetypes.First(found): nodetypes.FILE_KINDS.get(ending)}


def WireKind(written, scope, given, Wrong):
    """The kind a wire carries, and whether it takes a key of it: "node", "node.output", "node.output.key", or in
    a group "in.<name>".  scope is the nodes before it, each its outputs' kinds."""
    if not Said(written):
        Wrong("is wired from {0!r}: a node before it, \"node.output\" for an output that is not its first".format(
            written))
    head, rest = written.split(".")[0], written.split(".")[1:]
    if head == GIVEN and given is not None:
        if not rest or rest[0] not in given:
            Wrong("is wired from '{0}': the group's inputs are {1}".format(written, ", ".join(given) or "none"))
        return given[rest[0]]["kind"], bool(rest[1:])
    if head not in scope:
        Wrong("is wired from '{0}', which is not a node before it{1}".format(
            head, " (the nodes so far: {0})".format(", ".join(scope)) if scope else ""))
    kinds = scope[head]
    output = rest[0] if rest else next(iter(kinds))
    if output not in kinds:
        Wrong("is wired from '{0}': {1}'s outputs are {2}".format(written, head, ", ".join(kinds)))
    return kinds[output], bool(rest[1:])


def CheckNodes(nodes, library, Refuse, resolve=None, given=None):
    """Check a list of nodes, a recipe's or a group's (then given is the group's inputs, which its nodes read as
    "in.<name>").  Answers each node's outputs' kinds, by id."""
    scope = {}
    for index, node in enumerate(nodes):
        if not isinstance(node, dict):
            Refuse("node {0} is not an object".format(index + 1))
        name = node.get("id")
        if not isinstance(name, str) or not nodetypes.NAME.match(name) or name == GIVEN:
            Refuse("node {0}: \"id\" is {1!r}: lower-case letters, digits and _, starting with a letter, at most 40, "
                   "and not \"in\"".format(index + 1, name))
        if name in scope:
            Refuse("node {0}: \"id\" is '{1}', which a node before it has".format(index + 1, name))
        scope[name] = CheckNode(node, name, library, scope, Refuse, resolve, given)
    return scope


def CheckNode(node, name, library, scope, Refuse, resolve, given):
    def Wrong(key, text):
        Refuse("node '{0}': \"{1}\" {2}".format(name, key, text))

    unknown = sorted(set(node) - set(NODE_KEYS))
    if unknown:
        Refuse("node '{0}' has keys a recipe does not know: {1} (it knows {2})".format(
            name, ", ".join(unknown), ", ".join(NODE_KEYS)))
    if node.get("type") not in library:
        Wrong("type", "is {0!r}: the types are {1} (pipeline.py types lists them)".format(
            node.get("type"), ", ".join(sorted(library))))
    found = library[node["type"]]
    note = node.get("note", {})
    if not isinstance(note, dict) or set(note) - set(NOTE_KEYS):
        Wrong("note", "is words about the node: {0}".format(", ".join(NOTE_KEYS)))
    for key in ("feature", "why"):
        if key in note and not Said(note[key]):
            Wrong("note", "says its \"{0}\" in words".format(key))
    if not (isinstance(note.get("needs", []), list) and all(Said(word) for word in note.get("needs", []))):
        Wrong("note", "lists its \"needs\" as words for what the shape needs (outline, smooth, slot ...)")

    inputs = found.get("in", {})
    wired, written = node.get("in", {}), node.get("set", {})
    for key, value in (("in", wired), ("set", written)):
        if not isinstance(value, dict):
            Wrong(key, "is an object: an input's name and {0}".format(
                "the output it is wired from" if key == "in" else "the value written for it"))
        unknown = sorted(set(value) - set(inputs))
        if unknown:
            Wrong(key, "names {0}, which {1} has no input of (its inputs are {2})".format(
                ", ".join(unknown), found["name"], ", ".join(inputs) or "none"))
    both = sorted(set(wired) & set(written))
    if both:
        Wrong(both[0], "is wired and set: an input is one or the other")

    for port, value in wired.items():
        spec = inputs[port]
        if spec["kind"] == "file":
            Wrong(port, "is wired: a file's path is written in the recipe")
        wires = value if isinstance(value, list) else [value]
        if isinstance(value, list) and not spec.get("many"):
            Wrong(port, "is wired from {0}: it takes one".format(len(value)))
        if not wires:
            Wrong(port, "is wired from nothing")
        if len(set(str(wire) for wire in wires)) != len(wires):
            Wrong(port, "is wired from one output twice")
        for wire in wires:
            kind, keyed = WireKind(wire, scope, given, lambda text, port=port: Wrong(port, text))
            if kind is None:
                Wrong(port, "is wired from '{0}', a file whose ending says no kind (its \"file\" ends in one of "
                            "{1})".format(wire, ", ".join(sorted(nodetypes.FILE_KINDS))))
            if keyed and kind != "values":
                Wrong(port, "is wired from '{0}': a key is taken of an output that is values, and this is {1}".format(
                    wire, A(kind)))
            wanted = spec["kind"]
            fits = kind == wanted or (kind == "values" and wanted in nodetypes.SET) or (keyed and wanted == "values")
            if not fits:
                Wrong(port, "takes {0}, and '{1}' is {2}".format(
                    A(wanted), wire,
                    A(kind)))

    for port, value in written.items():
        spec = inputs[port]
        fault = nodetypes.ValueFault(spec, value)
        if fault:
            Wrong(port, fault)
        if spec["kind"] == "file" and resolve:
            try:
                resolve(value)
            except PipelineError as error:
                Wrong(port, "is {0!r}: {1}".format(value, error))

    if found["name"] == "where" and not wired:
        # A where that is all written is reckoned now, as the run would: where it stands is said one way.
        try:
            fault = nodetypes.ValueFault({"kind": "place"}, placing.Where(written))
        except ValueError as error:
            Refuse("node '{0}': {1}".format(name, error))
        if fault:
            Refuse("node '{0}': its place {1}".format(name, fault))

    def Known(port):
        """An input's value when the recipe itself says it: written, or its default; else nothing is known."""
        if port in written:
            return True, written[port]
        if port not in wired and "default" in inputs[port]:
            return True, inputs[port]["default"]
        return False, None

    for port, spec in inputs.items():
        there = port in wired or port in written
        asked, told = True, ""
        for other, values in spec.get("when", {}).items():
            known, value = Known(other)
            if known and value not in values:
                asked, told = False, "{0} is {1}".format(other, value)
            elif not known and other not in wired:
                asked, told = False, "{0} is not said".format(other)
            elif not known:
                asked = None                    # its asker comes over a wire: the node's run checks it
        if asked is False and there:
            Wrong(port, "is given, and {0}: it is asked for when {1}".format(told, " and ".join(
                "{0} is {1}".format(other, " or ".join(str(value) for value in values))
                for other, values in spec["when"].items())))
        if asked and not there and "default" not in spec and not spec.get("optional"):
            Wrong(port, "is neither wired nor set{0}".format(
                ": {0} asks for it".format(found["name"]) if not spec.get("when") else ", and {0}".format(" and ".join(
                    "{0} is {1}".format(other, Known(other)[1]) for other in spec["when"]))))
        if "with" in spec and there != (spec["with"] in wired or spec["with"] in written):
            Wrong(port if there else spec["with"], "is given without \"{0}\": the two are said together".format(
                spec["with"] if there else port))
    if found["name"] == "file" and OutputKinds(node, found)[nodetypes.First(found)] is None:
        Wrong("file", "is {0!r}: its ending says what it is, one of {1}".format(
            written.get("file"), ", ".join(sorted(nodetypes.FILE_KINDS))))
    return OutputKinds(node, found)


def CheckGroup(name, library, holding):
    """A group's own nodes, checked as a recipe's are; each of its outputs an inner output of its kind."""
    found = library[name]

    def Refuse(text):
        raise PipelineError("{0}: {1}".format(found["where"], text))

    if name in holding:
        Refuse("the group holds itself ({0})".format(" holds ".join(holding + (name,))))
    nodes = found["nodes"]
    if not isinstance(nodes, list) or not nodes:
        Refuse("\"nodes\" is a list of nodes")
    for node in nodes:
        inner = library.get(node.get("type")) if isinstance(node, dict) else None
        if inner and inner["runs"] == "group":
            CheckGroup(inner["name"], library, holding + (name,))
    scope = CheckNodes(nodes, library, Refuse, None, found.get("in", {}))
    for port, spec in found["out"].items():
        kind, keyed = WireKind(spec["from"], scope, None,
                               lambda text, port=port: Refuse("output \"{0}\" {1}".format(port, text)))
        if kind != spec["kind"] and not (keyed and kind == "values"):
            Refuse("output \"{0}\" is {1}, and '{3}' is {2}".format(
                port, *(A(one) for one in (spec["kind"], kind)),
                spec["from"]))


# ---- the graph laid open: plain nodes only
def Keyed(value, keys):
    """One key of a value, and the next of that: what "node.output.key" takes."""
    for key in keys:
        if isinstance(value, dict) and key in value:
            value = value[key]
        elif isinstance(value, list) and key.isdigit() and int(key) < len(value):
            value = value[int(key)]
        else:
            raise PipelineError("no key '{0}' in {1}".format(key, json.dumps(value)[:120]))
    return value


def Laid(said, library):
    """The recipe as plain nodes, its groups laid open, in an order each reads only what is before it:

        {"id", "type", "of": the recipe's own node it is or is inside, "in": {input: [wire, ...]}, "set": {input:
         value}, "note"}

    a wire {"node": a plain node's id, "output", "key": [...]}.  Also the model's wire, each of the recipe's
    own nodes' outputs as wires (a group's are its inner nodes'), and the game mesh's wire, None when the recipe
    names none."""
    plain = []
    scope = Open(said["nodes"], library, "", None, None, plain)
    game = Wire(said["game"], scope, None)[0] if "game" in said else None
    return plain, Wire(said["model"], scope, None)[0], {name: entry["out"] for name, entry in scope.items()}, game


def Wire(written, scope, bound):
    """What a wire as written means once groups are laid open: a list of wires, or ("set", value) when it reads a
    group's input the group's node wrote a value for, or nothing when that input was left out."""
    head, rest = written.split(".")[0], written.split(".")[1:]
    if head == GIVEN and bound is not None:
        how, value = bound.get(rest[0], (None, None))
        if how == "wire":
            return [dict(wire, key=wire["key"] + rest[1:]) for wire in value]
        if how == "set":
            return ("set", Keyed(value, rest[1:]))
        return []
    outputs = scope[head]["out"]
    wire = outputs[rest[0]] if rest else next(iter(outputs.values()))
    return [dict(wire, key=wire["key"] + rest[1:])]


def Open(nodes, library, prefix, bound, of, plain):
    scope = {}
    for node in nodes:
        found = library[node["type"]]
        wired, written = {}, dict(node.get("set", {}))
        for port, value in node.get("in", {}).items():
            for wire in (value if isinstance(value, list) else [value]):
                meant = Wire(wire, scope, bound)
                if isinstance(meant, tuple):
                    written[port] = meant[1]
                elif meant:
                    wired.setdefault(port, []).extend(meant)
        name = prefix + node["id"]
        top = of or node["id"]
        if found["runs"] != "group":
            plain.append({"id": name, "type": found["name"], "of": top, "in": wired, "set": written,
                          "note": node.get("note", {})})
            scope[node["id"]] = {"out": {port: {"node": name, "output": port, "key": []} for port in found["out"]}}
            continue
        given = {port: ("wire", wires) for port, wires in wired.items()}
        given.update({port: ("set", value) for port, value in written.items()})
        for port, spec in found.get("in", {}).items():
            if port not in given and "default" in spec:
                given[port] = ("set", spec["default"])
        inner = Open(found["nodes"], library, name + "/", given, top, plain)
        scope[node["id"]] = {"out": {port: Wire(spec["from"], inner, None)[0] for port, spec in found["out"].items()}}
    return scope


def Watched(thing):
    """The files the recipe's build reads beside the recipe itself, as the recipe writes them: each file a node
    is set, and the project's own types (a definition and its script).  A recipe that does not read watches
    nothing: the build says its fault when it runs.  A file not there is not waited for: the chain says so."""
    try:
        said = Read(thing)
    except PipelineError:
        return []
    if said is None:
        return []
    library = LibraryOf(thing)
    watched = []
    for node in Laid(said, library)[0]:
        found = library[node["type"]]
        patterns = [value for port, value in node["set"].items()
                    if found["in"][port]["kind"] == "file" and os.path.isfile(thing.PathOf("path:" + value))]
        if found["of"] == "project":
            patterns += ["{types}/" + os.path.basename(file) for file in nodetypes.Files(found)]
        watched += [pattern for pattern in patterns if pattern not in watched]
    return watched


# ---- the recipe told
def Shown(value):
    if isinstance(value, float):
        return "{0:g}".format(value)
    if isinstance(value, str):
        return value
    return json.dumps(value)


def NodeWords(node):
    """What a node is wired to and set, in one line."""
    wired = ", ".join("{0} from {1}".format(port, " and ".join(value) if isinstance(value, list) else value)
                      for port, value in node.get("in", {}).items())
    written = ", ".join("{0} {1}".format(port, Shown(value)) for port, value in node.get("set", {}).items())
    return "; ".join(words for words in (wired, written) if words)


def Table(thing, said, conditions=None, model=None):
    """The recipe as text, a row a node: its type, what it is wired to and set, its note, and its condition when
    it is given (conditions: by the recipe's own nodes' ids)."""
    nodes = said["nodes"]
    library = LibraryOf(thing)
    lines = ["{0} ({1}): a recipe of {2} node{3}, {4}".format(
        thing.name, thing.data["asset"], len(nodes), "" if len(nodes) == 1 else "s",
        thing.FileOf("recipe") if IsWritten(thing) else "reckoned from its parts")]
    for index, node in enumerate(nodes):
        found = library[node["type"]]
        line = "  {0}. {1:<14} {2:<11} {3}".format(index + 1, node["id"], node["type"], NodeWords(node))
        if conditions:
            condition, why = conditions[node["id"]]
            line += "   [{0}{1}]".format(condition, (": " + why) if why else "")
        lines.append(line.rstrip())
        if found["runs"] == "group":
            lines.append("       group    {0} nodes: {1}".format(
                len(found["nodes"]), ", ".join(inner["id"] for inner in found["nodes"])))
        note = node.get("note", {})
        if "feature" in note:
            lines.append("       feature  " + note["feature"])
        if note.get("needs"):
            lines.append("       needs    " + ", ".join(note["needs"]))
        if "why" in note:
            lines.append("       why      " + note["why"])
    lines.append("  the model is {0}{1}".format(
        said["model"], ": {0}{1}".format(model[0], (": " + model[1]) if model[1] else "") if model else ""))
    if "game" in said:
        lines.append("  the game mesh is {0}".format(said["game"]))
    return "\n".join(lines)


# ---- the records: what each build of the recipe taught
def Records(thing):
    path = thing.PathOf("records")
    if not os.path.isfile(path):
        return []
    with open(path, encoding="utf-8") as file:
        return json.load(file).get("records", [])


def WriteRecords(thing, records):
    path = thing.PathOf("records")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".new", "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps({"format": FILE_FORMAT, "records": records}, indent=1, ensure_ascii=False) + "\n")
    os.replace(path + ".new", path)


def Built(thing, said, prints, before):
    """A build of the recipe: a record for each of its nodes made anew since its last record (prints: each node's
    SHA-1 of what it was made from; combine.RecordPrints), with the whole's measure before it.  An older record
    of the same node that still waits for its measure or its review is closed with none: that node was made
    again before it was judged.  Answers the nodes recorded."""
    records = Records(thing)
    last = {}
    for record in records:
        last[record["node"]] = record.get("print")
    recorded = []
    for node in said["nodes"]:
        name = node["id"]
        if name not in prints or last.get(name) == prints[name]:
            continue
        for record in records:
            if record["node"] == name:
                if "after" not in record:
                    record["after"] = None
                    record["measure"] = "none"
                record.setdefault("word", None)
        record = {"date": Today(), "node": name, "type": node["type"]}
        for key in ("in", "set", "note"):
            if node.get(key):
                record[key] = json.loads(json.dumps(node[key]))
        record.update({"print": prints[name], "before": before})
        records.append(record)
        recorded.append(name)
    if recorded:
        WriteRecords(thing, records)
    return recorded


def Measured(thing, views, problems):
    """The measure's answer after a build (D5: the whole's, each view's mean and worst band in millimetres), kept
    on each record that waits for one."""
    records = Records(thing)
    waiting = [record for record in records if "after" not in record]
    for record in waiting:
        record["after"] = views
        record["measure"] = "failed" if problems else "passed"
    if waiting:
        WriteRecords(thing, records)
    return [record["node"] for record in waiting]


def Reviewed(thing, words, date=None, via=None):
    """The user's word at the review, kept on each measured record that waits for one."""
    records = Records(thing)
    waiting = [record for record in records if "after" in record and "word" not in record]
    for record in waiting:
        record["word"] = {"words": words or "", "date": date or Today()}
        if via:
            record["word"]["via"] = via
    if waiting:
        WriteRecords(thing, records)
    return [record["node"] for record in waiting]
