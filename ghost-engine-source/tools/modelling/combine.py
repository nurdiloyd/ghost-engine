"""The run of a recipe (combined-modelling.md, "The run"): its graph laid open, and each node made only when
what it is made from has changed.

    python -I pipeline.py recipe <name> [--json]             the graph's table, each node fresh or not
    python -I pipeline.py recipe <name> adopt [--dry-run]    the places moved in its .blend, into the recipe
    python -I pipeline.py recipe <name> move --id <node> --at <across> <down> | [--id <node>] --auto
                                                             where a node stands on the editor's map
    python -I pipeline.py combine <name> [--node <id>] [--force] [--spend] [--dry-run] [--json]
    python -I pipeline.py types [<name>] [--json]            the types a recipe may use

A node is made by where its type runs (nodetypes.py):

    a process (parametric, field, python)   its script run alone in that method's program, from the project's
                                            folder, as `<program> <script> -- --request <request.json>`, with
                                            $MODELLING_TOOLS naming this folder; the request names each input (a
                                            file's path, or the value) and each output's file, and nodekit.py
                                            reads it.  Its outputs lie in the object's drafts, combine/<node>/.
    the session (blender)                   every stale node that runs in Blender, with every Blender node it
                                            reads, built in one headless Blender (session.py, D19) as objects
                                            and modifiers that read each other; an output a process reads, or
                                            one asked for by name, is written out; the model, its stats and the
                                            .blend are the session's.
    built in                                a file is its file (one that is bought, D9, is run only by name with
                                            --spend, never by a build); a where is what it is set; a part is a
                                            set's part's two models, its checked and its baked one, as the part's
                                            own steps made them (D37): nothing here builds it.

A node's print is its type's definition and script, what is set in it, and the print of each output wired into
it; a file's is its file's SHA-1.  A node is fresh while its print is the one it last ran with and, for a
process, what it wrote is as it wrote it: kept in combine/state.json.  A change so reaches exactly the nodes
downstream of it; a note changes no print.

The model is the mesh the recipe's "model" names, written as the build step's own outputs, the check model and
its stats, which the measure reads as any build's; combine/<slug>.blend is the file to open and look at (D2).
A set's recipe names its "game" too, the mesh that is its bake's: the bake step runs what leads to it and writes
the baked model and its stats (Bake).
"""
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys
import time

import nodetypes
import placing
import project
import recipe
from core import Now, PipelineError

STATE = "state.json"
PICTURE = "picture.png"                          # a mesh node's picture, in the node's folder
STATE_FORMAT = 2
TOOLS = os.path.dirname(os.path.abspath(__file__))
SESSION_TOOLS = ("session.py", "placing.py")     # what builds the session: changed, its nodes are built again
WORST = ("missing", "waits", "new", "stale", "fresh", "kept", "set")     # a group's condition is its worst node's
# A part's outputs, as its own steps' files: as built to its set's joints once matched (Object.AssembledKey).
PART_FILES = {"out": "assembled_check_model", "baked": "assembled_bake_model"}
PART_WORDS = {"out": ("checked model", "build"), "baked": ("baked model", "bake")}
# What the graph is run to: the build's mesh, written as the check model, or the bake's, as the baked one.
TARGETS = {"model": ("check_model", "check_stats"), "game": ("bake_model", "bake_stats")}


def Digest(value):
    return hashlib.sha1(json.dumps(value, sort_keys=True).encode("utf-8")).hexdigest()


def Shown(command):
    return " ".join('"{0}"'.format(part) if " " in part else part for part in command)


# ---- where things lie
def Folder(thing):
    return thing.PathOf("combine")


def BlendOf(thing):
    """The file to open and look at (D2): each node's objects, each Blender node's modifiers."""
    return os.path.join(Folder(thing), thing.data["slug"] + ".blend")


def Relative(thing, path):
    return os.path.relpath(path, thing.root).replace("\\", "/")


def ReadState(thing):
    """What the run kept of its last runs; nothing when there is none, or one of another format."""
    try:
        with open(os.path.join(Folder(thing), STATE), encoding="utf-8") as file:
            state = json.load(file)
    except (OSError, ValueError):
        state = {}
    if state.get("format") != STATE_FORMAT:
        state = {"format": STATE_FORMAT, "nodes": {}}
    state.setdefault("nodes", {})
    return state


def WriteState(thing, state):
    path = os.path.join(Folder(thing), STATE)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".new", "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(state, indent=1) + "\n")
    os.replace(path + ".new", path)


# ---- the graph as the run reads it
class Graph:
    """An object's recipe laid open (recipe.Laid), with each plain node's type, where it runs and its print."""

    def __init__(self, thing):
        self.thing = thing
        self.said = recipe.Read(thing)
        if self.said is None:
            raise PipelineError("{0} has no recipe ({1}): its build is {2} alone".format(
                thing.name, thing.FileOf("recipe"), thing.FileOf("script")))
        self.library = recipe.LibraryOf(thing)
        self.plain, self.model, self.tops, self.game = recipe.Laid(self.said, self.library)
        self.by_id = {node["id"]: node for node in self.plain}
        self.parts, self.runs = {}, {}

    def Type(self, node):
        return self.library[node["type"]]

    def Wire(self, which):
        """The wire that is the build's mesh ("model") or the bake's ("game", None when the recipe names none)."""
        return self.model if which == "model" else self.game

    def Runs(self, name):
        """Where a plain node is made: "file" (a file, and a set's part, which is its own steps' files), "value" (a
        where the run itself reckons), "process" or "session" (a Blender type's node, and a where that reads
        one)."""
        if name not in self.runs:
            node = self.by_id[name]
            found = self.Type(node)
            if found["name"] in ("file", "part"):
                runs = "file"
            elif found["runs"] == "blender":
                runs = "session"
            elif found["runs"] == "builtin":
                behind = [self.Runs(wire["node"]) for wires in node["in"].values() for wire in wires]
                runs = "session" if "session" in behind else "value"
            else:
                runs = "process"
            self.runs[name] = runs
        return self.runs[name]

    def Folder(self, name):
        return os.path.join(Folder(self.thing), name.replace("/", "."))

    def Output(self, name, port):
        """Where a node's output lies as a file: a file node's own file, else in the node's folder, named for the
        output with its kind's ending."""
        node = self.by_id[name]
        found = self.Type(node)
        if found["name"] == "file":
            return self.thing.PathOf("path:" + node["set"]["file"])
        if found["name"] == "part":
            return self.thing.PathOf("part:{0}:{1}".format(node["set"]["object"], PART_FILES[port]))
        return os.path.join(self.Folder(name), port + nodetypes.ENDINGS.get(found["out"][port]["kind"], ".json"))

    def Kind(self, wire):
        node = self.by_id[wire["node"]]
        return recipe.OutputKinds(node, self.Type(node))[wire["output"]]

    def Parts(self, name):
        """What a node is made from, each a SHA-1 by what it is: a file's own (a part's, each of its two models');
        else its type, each setting, each input by the prints wired into it, and for a session's node the
        session's tools and the object's size.  None while something behind it is missing."""
        if name in self.parts:
            return self.parts[name]
        node, thing = self.by_id[name], self.thing
        found = self.Type(node)
        if found["name"] == "file":
            digest = thing.HashOf(self.Output(name, "out"))
            parts = None if digest is None else {"file": digest}
        elif found["name"] == "part":
            parts = {port: thing.HashOf(self.Output(name, port)) for port in found["out"]}
        else:
            parts = {"type": Digest([thing.HashOf(file) for file in nodetypes.Files(found)])}
            for port, value in node["set"].items():
                if found["in"][port]["kind"] == "file":
                    value = [value, thing.HashOf(thing.PathOf("path:" + value))]
                parts["set." + port] = Digest(value)
            for port, wires in node["in"].items():
                behind = [self.WirePrint(wire) for wire in wires]
                if None in behind:
                    parts = None
                    break
                parts["in." + port] = Digest([[one, wire["output"], wire["key"]] for one, wire in zip(behind, wires)])
            if parts is not None and self.Runs(name) == "session":
                parts["session"] = Digest([[thing.HashOf(os.path.join(TOOLS, tool)) for tool in SESSION_TOOLS],
                                           thing.data["size"]])
        self.parts[name] = parts
        return parts

    def Print(self, name):
        parts = self.Parts(name)
        return None if parts is None else Digest(parts)

    def WirePrint(self, wire):
        """The print of what a wire brings: its node's, but a part's, which is the one model the wire takes, so
        that a part baked anew leaves what reads its checked model as it was.  None while it is missing."""
        if self.by_id[wire["node"]]["type"] != "part":
            return self.Print(wire["node"])
        digest = self.thing.HashOf(self.Output(wire["node"], wire["output"]))
        return None if digest is None else Digest({"file": digest})

    def Lacking(self, names):
        """The files these nodes wait for, in words: a file node's file, and a part's model that a wire takes,
        each that is not there."""
        found = []
        for name in sorted(names):
            node = self.by_id[name]
            if node["type"] == "file" and not os.path.isfile(self.Output(name, "out")):
                found.append("{0}'s file is not there".format(name))
            for wires in node["in"].values():
                for wire in wires:
                    other = self.by_id[wire["node"]]
                    if other["type"] == "part" and not os.path.isfile(self.Output(wire["node"], wire["output"])):
                        told = "{0} has no {1}: its {2} has not run".format(
                            other["set"]["object"], *PART_WORDS[wire["output"]])
                        if told not in found:
                            found.append(told)
        return found

    def Forget(self, name):
        """A node was made anew: its print, and those of what reads it, are reckoned again."""
        self.parts = {}

    def Behind(self, names):
        """The nodes these read, and those they read: everything a run of them takes, themselves too."""
        needed, waiting = set(), list(names)
        while waiting:
            name = waiting.pop()
            if name not in needed:
                needed.add(name)
                waiting += [wire["node"] for wires in self.by_id[name]["in"].values() for wire in wires]
        return needed

    def Named(self, only):
        """The plain nodes a name means: a recipe's own node (a group's, every node inside it) or a plain one."""
        found = [node["id"] for node in self.plain if only in (node["of"], node["id"])]
        if not found:
            raise PipelineError("no node '{0}' in the recipe: its nodes are {1}".format(
                only, ", ".join(node["id"] for node in self.said["nodes"])))
        return found


# ---- whether a node is still what it was made as
def ChangedWords(changed):
    told = []
    for key in changed:
        if key == "type":
            told.append("its type's definition or script changed")
        elif key == "session":
            told.append("the session's tools or the object's size changed")
        elif key == "file":
            told.append("its file changed")
        elif key.startswith("set."):
            told.append("{0} is set anew".format(key[len("set."):]))
        else:
            told.append("what {0} is wired from changed".format(key[len("in."):]))
    return ", ".join(told)


def ConditionOf(graph, name, state):
    """One plain node's condition and why: a file 'kept' or 'missing'; a where 'set'; another 'fresh', 'stale',
    'new' (never run) or 'waits' (something behind it is missing)."""
    node, thing = graph.by_id[name], graph.thing
    runs = graph.Runs(name)
    if runs == "file":
        if os.path.isfile(graph.Output(name, "out")):
            return "kept", ""
        if node["type"] == "part":
            return "missing", "{0} has no {1}: its {2} has not run".format(node["set"]["object"], *PART_WORDS["out"])
        if "script" in node["set"]:
            return "missing", "not bought yet: " + node["set"]["cost"]
        return "missing", thing.Resolve(node["set"]["file"]) + " is not there"
    parts = graph.Parts(name)
    if parts is None:
        behind = graph.Lacking(graph.Behind([name]))
        return "waits", behind[0] if behind else "something it reads is missing"
    if runs == "value":
        return "set", ""
    kept = state["nodes"].get(name)
    if not kept:
        return "new", "never run"
    changed = sorted(key for key in set(parts) | set(kept["parts"]) if parts.get(key) != kept["parts"].get(key))
    if changed:
        return "stale", ChangedWords(changed)
    if runs == "process":
        for port, (where, digest) in sorted(kept.get("wrote", {}).items()):
            found = thing.HashOf(os.path.join(thing.root, *where.split("/")))
            if found != digest:
                return "stale", "its output {0} is {1}".format(port, "not here" if found is None else
                                                               "not as it wrote it")
    return "fresh", ""


def Conditions(thing, graph=None, state=None):
    """Each of the recipe's own nodes' condition and why, a group's the worst of the nodes inside it."""
    graph = graph or Graph(thing)
    state = state or ReadState(thing)
    found = {}
    for node in graph.plain:
        condition = ConditionOf(graph, node["id"], state)
        known = found.get(node["of"])
        if known is None or WORST.index(condition[0]) < WORST.index(known[0]):
            found[node["of"]] = condition if node["of"] == node["id"] or not condition[1] else \
                (condition[0], "{0}: {1}".format(node["id"], condition[1]))
    return found


def ModelPrint(graph, which="model"):
    """What the model (or the game mesh) is written from, as one SHA-1: the mesh its wire names, the object's size
    and budget, and the session's tools; None while something behind it is missing."""
    wire = graph.Wire(which)
    behind = graph.WirePrint(wire)
    if behind is None:
        return None
    thing = graph.thing
    return Digest([behind, wire["output"], thing.data["size"], thing.data["budget"],
                   [thing.HashOf(os.path.join(TOOLS, tool)) for tool in SESSION_TOOLS]])


def ModelCondition(thing, graph=None, state=None, which="model"):
    """Whether the check model is the graph's model as it is now: 'fresh', 'stale', 'new' or 'waits', and why.
    With which "game", the same of the baked model and the graph's game mesh."""
    graph = graph or Graph(thing)
    kept = (state or ReadState(thing)).get(which)
    now = ModelPrint(graph, which)
    if now is None:
        behind = graph.Lacking(graph.Behind([graph.Wire(which)["node"]]))
        return "waits", behind[0] if behind else "something it is made from is missing"
    if not kept:
        return "new", "never written"
    if kept["print"] != now:
        return "stale", "something it is made from, or the object's size, changed"
    for key in TARGETS[which]:
        if thing.HashOf(thing.PathOf(key)) != kept[key]:
            return "stale", thing.FileOf(key) + " is not as it was written"
    return "fresh", ""


def RecordPrints(graph):
    """Each of the recipe's own nodes' SHA-1 of what it was made from: a record is made when it changes (D6)."""
    prints = {}
    for node in graph.plain:
        prints.setdefault(node["of"], []).append(graph.Print(node["id"]))
    return {name: Digest(found) for name, found in prints.items() if None not in found}


# ---- what comes over a wire, outside the session
def ValueOf(graph, wire):
    """The value an output holds, or one key of it: a where's as it is set, another's as its file says."""
    node = graph.by_id[wire["node"]]
    if graph.Runs(wire["node"]) == "value":
        try:
            value = placing.Where(Values(graph, node))
        except ValueError as error:
            raise PipelineError("node '{0}': {1}".format(node["id"], error))
    else:
        path = graph.Output(wire["node"], wire["output"])
        try:
            with open(path, encoding="utf-8") as file:
                value = json.load(file)
        except (OSError, ValueError) as error:
            raise PipelineError("node '{0}': its output {1} does not read ({2}): {3}".format(
                node["id"], wire["output"], Relative(graph.thing, path), error))
    try:
        return recipe.Keyed(value, wire["key"])
    except PipelineError as error:
        raise PipelineError("node '{0}': its output {1} has {2}".format(node["id"], wire["output"], error))


def Arrived(node, port, spec, value, wire):
    """A value that came over a wire, checked as one written in the recipe is."""
    fault = nodetypes.ValueFault(spec, value)
    if fault:
        raise PipelineError("node '{0}': \"{1}\", wired from {2}.{3}{4}, {5}".format(
            node["id"], port, wire["node"], wire["output"], "".join("." + key for key in wire["key"]), fault))
    return value


def Values(graph, node):
    """A node's value inputs, each as it is set, wired (from outside the session) or defaulted."""
    found = graph.Type(node)
    values = {}
    for port, spec in found.get("in", {}).items():
        if spec["kind"] in ("mesh", "solid", "image"):
            continue
        if port in node["set"]:
            values[port] = node["set"][port]
        elif port in node["in"]:
            wire = node["in"][port][0]
            if spec["kind"] == "values" and len(node["in"][port]) > 1:
                values[port] = [ValueOf(graph, each) for each in node["in"][port]]
            else:
                values[port] = Arrived(node, port, spec, ValueOf(graph, wire), wire)
        elif "default" in spec:
            values[port] = spec["default"]
    return values


# ---- a process's node run
def Request(graph, node):
    """What a process is asked (nodekit.Asked reads it): each input as a file's path, a list of them, or its
    value; each output's file; the object's size; and where its report goes."""
    thing, found = graph.thing, graph.Type(node)
    asked = Values(graph, node)
    wired = {}
    for port, spec in found.get("in", {}).items():
        if spec["kind"] == "file" and port in asked:
            asked[port] = thing.PathOf("path:" + asked[port])
        if spec["kind"] in ("mesh", "solid", "image") and port in node["in"]:
            paths = [graph.Output(wire["node"], wire["output"]) for wire in node["in"][port]]
            asked[port] = paths if spec.get("many") else paths[0]
            wired[port] = []
            for wire in node["in"][port]:
                other = graph.by_id[wire["node"]]
                wired[port].append(dict({"node": wire["node"], "output": wire["output"]},
                                        **({"part": other["set"]["object"]} if other["type"] == "part" else {})))
    folder = graph.Folder(node["id"])
    return {"node": node["id"], "type": node["type"], "in": asked, "wired": wired,
            "out": {port: graph.Output(node["id"], port) for port in found["out"]},
            "size": thing.data["size"], "report": os.path.join(folder, "report.json")}


def Command(graph, node, request):
    found = graph.Type(node)
    script = os.path.join(found["folder"], found["script"])
    if found["runs"] == "python":
        return [sys.executable, "-I", script, "--", "--request", request]
    return [project.Interpreter(found["runs"], graph.thing.root), script, "--", "--request", request]


def Logged(thing, command, log, what, env=None):
    """A program run from the project's folder, its output kept in a log; refused with the log's end.  Answers the
    seconds it took."""
    os.makedirs(os.path.dirname(log), exist_ok=True)
    started = time.time()
    with open(log, "w", encoding="utf-8", newline="\n") as file:
        file.write("$ " + Shown(command) + "\n")
        file.flush()
        done = subprocess.run(command, cwd=thing.root, stdout=file, stderr=subprocess.STDOUT, env=env)
        seconds = time.time() - started
        file.write("\n[exit {0} after {1:.1f} s]\n".format(done.returncode, seconds))
    if done.returncode != 0:
        with open(log, encoding="utf-8", errors="replace") as file:
            tail = file.read()[-1500:]
        raise PipelineError("{0} (exit {1}); its log {2}:\n{3}".format(
            what, done.returncode, Relative(thing, log), tail))
    return round(seconds, 1)


def RunProcess(graph, node, state, process=None):
    """Run a process's node, check what it wrote, and keep what it was made from.  Answers the seconds it took.
    process stands in for a program's run in a test: called with the graph, the node and its request, it answers
    the seconds, or None of a node it does not stand in for."""
    thing, name, found = graph.thing, node["id"], graph.Type(node)
    asked = Request(graph, node)
    folder = graph.Folder(name)
    runs = state["nodes"].get(name, {}).get("runs", 0) + 1
    log = os.path.join(Folder(thing), "logs", "{0}-{1:02d}.log".format(name.replace("/", "."), runs))
    os.makedirs(folder, exist_ok=True)
    for path in list(asked["out"].values()) + [asked["report"]]:
        if os.path.exists(path):
            os.remove(path)
    request = os.path.join(folder, "request.json")
    with open(request, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(asked, indent=1) + "\n")
    stood = process(graph, node, asked) if process is not None else None
    if stood is not None:
        seconds = stood
    else:
        seconds = Logged(thing, Command(graph, node, request), log, "node {0} failed".format(name),
                         dict(os.environ, MODELLING_TOOLS=TOOLS))
    where = "its log {0}".format(Relative(thing, log))
    for port, path in asked["out"].items():
        if not os.path.isfile(path) or not os.path.getsize(path):
            raise PipelineError("node {0}'s script wrote no {1} ({2}); {3}".format(
                name, port, Relative(thing, path), where))
    told = CheckReport(thing, name, found, asked["report"], where)
    state["nodes"][name] = {"parts": graph.Parts(name), "runs": runs, "time": Now(), "seconds": seconds,
                            "wrote": {port: [Relative(thing, path), thing.HashOf(path)]
                                      for port, path in asked["out"].items()},
                            "told": {key: value for key, value in told.items() if key != "unit"}}
    WriteState(thing, state)
    return seconds


def CheckReport(thing, name, found, path, where):
    """A script's report: its unit, metres, when it made a mesh or a solid, and what else it wants told."""
    shapes = [port for port, spec in found["out"].items() if spec["kind"] in ("mesh", "solid")]
    try:
        with open(path, encoding="utf-8") as file:
            told = json.load(file)
    except (OSError, ValueError):
        if not shapes:
            return {}
        raise PipelineError("node {0}'s script wrote no report ({1}: nodekit.Report writes it); {2}".format(
            name, Relative(thing, path), where))
    if shapes and (not isinstance(told, dict) or told.get("unit") != "m"):
        raise PipelineError("node {0}'s report says its unit is {1!r}: a mesh is made in metres (\"m\")".format(
            name, told.get("unit") if isinstance(told, dict) else told))
    return told if isinstance(told, dict) else {}


def Buy(graph, node, state):
    """Run the script that buys a file (D9).  What is bought is written beside the kept file and takes its place
    only when the run is through."""
    thing, name = graph.thing, node["id"]
    part = graph.Output(name, "out")
    folder = graph.Folder(name)
    runs = state["nodes"].get(name, {}).get("runs", 0) + 1
    log = os.path.join(Folder(thing), "logs", "{0}-{1:02d}.log".format(name.replace("/", "."), runs))
    os.makedirs(folder, exist_ok=True)
    os.makedirs(os.path.dirname(part), exist_ok=True)
    if os.path.exists(part + ".new"):
        os.remove(part + ".new")
    request = os.path.join(folder, "request.json")
    with open(request, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps({"node": name, "type": "file", "in": {}, "out": {"out": part + ".new"},
                               "size": thing.data["size"], "report": os.path.join(folder, "report.json")},
                              indent=1) + "\n")
    # What buys a file is a tool of the project's, run as its drawing tool is.
    command = [sys.executable, "-I", thing.PathOf("path:" + node["set"]["script"]), "--", "--request", request]
    seconds = Logged(thing, command, log, "node {0} failed".format(name), dict(os.environ, MODELLING_TOOLS=TOOLS))
    if not os.path.isfile(part + ".new") or not os.path.getsize(part + ".new"):
        raise PipelineError("node {0}'s script wrote no file ({1}); its log {2}".format(
            name, Relative(thing, part + ".new"), Relative(thing, log)))
    os.replace(part + ".new", part)
    state["nodes"][name] = {"runs": runs, "time": Now(), "seconds": seconds}
    WriteState(thing, state)
    graph.Forget(name)
    return seconds


# ---- the session: the graph's Blender nodes built in one headless Blender
# ---- where a node stands on the editor's map
MAP_REACH = 100000.0                             # a place's numbers lie within this of the map's corner


def ReadMap(thing, key="recipe_map"):
    """Where the user put nodes on the editor's map of the graph (recipe-map.json, beside the recipe): a node's id,
    one of the recipe's own or a group's inner one, and [across, down], its box's corner in the map's own units
    (points at the boxes' own size, from where the laid-out graph's corner is).  A node not named stands where
    the editor lays it out.  It is no part of the build: nothing reads it but the map, so no node is made again
    for it, and a file that does not read is no places."""
    path = thing.PathOf(key)
    try:
        with open(path, encoding="utf-8") as file:
            said = json.load(file)
    except (OSError, ValueError):
        return {}
    places = said.get("at") if isinstance(said, dict) else None
    if not isinstance(places, dict):
        return {}
    return {name: [float(place[0]), float(place[1])] for name, place in places.items() if IsPlaceOnMap(place)}


def IsPlaceOnMap(place):
    return isinstance(place, list) and len(place) == 2 and all(
        isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value) and
        abs(value) <= MAP_REACH for value in place)


def MapNodes(thing, steps=False):
    """The nodes a place on the map may be of, the recipe's own and its groups' inner ones, and the places kept
    of them; with steps, the boxes of the object's step map (combined-modelling.md D43) and theirs."""
    if steps:
        names = [row["id"] for row in StepsGraph(thing)]
        return names, {node: place for node, place in ReadMap(thing, "steps_map").items() if node in names}
    said = recipe.Read(thing)
    if said is None:
        raise PipelineError("{0} has no recipe ({1}): there is no graph to move a node of".format(
            thing.name, thing.FileOf("recipe")))
    graph = Graph(thing)
    names = [node["id"] for node in said["nodes"]]
    names += [plain["id"] for plain in graph.plain if plain["id"] not in names]
    # The breakdown's box stands on the map as a node does (combined-modelling.md D41).
    names.append(recipe.BREAKDOWN)
    return names, {node: place for node, place in ReadMap(thing).items() if node in names}


def PlaceOnMap(names, name, at):
    """The place asked for of a node, as the map keeps it; what cannot be is said."""
    if name not in names:
        raise PipelineError("no node {0!r} in the recipe: its nodes are {1}".format(name, ", ".join(names)))
    try:
        place = [float(value) for value in at]
    except (TypeError, ValueError):
        place = None
    if not IsPlaceOnMap(place):
        raise PipelineError("a place on the map is two numbers within {0:.0f} of its corner, not {1}".format(
            MAP_REACH, at if isinstance(at, str) else list(at) if isinstance(at, (list, tuple)) else at))
    return [round(place[0], 1), round(place[1], 1)]


def Move(thing, name, at, steps=False):
    """A node put at a place of the editor's map (at: [across, down]) or given back to its layout (at None); with
    no node named, every node given back.  Places of nodes the recipe no longer has are let go as it is
    written.  Answers the nodes moved and every place kept."""
    names, kept = MapNodes(thing, steps)
    if name is None:
        if at is not None:
            raise PipelineError("a place is a node's: say which node stands there")
        moved, kept = sorted(kept), {}
    elif name not in names:
        raise PipelineError("no node {0!r} in the recipe: its nodes are {1}".format(name, ", ".join(names)))
    elif at is None:
        moved = [name] if name in kept else []
        kept.pop(name, None)
    else:
        kept[name] = PlaceOnMap(names, name, at)
        moved = [name]
    return WriteMap(thing, names, kept, moved, steps)


def MoveSeveral(thing, places, steps=False):
    """Several nodes put at places of the editor's map at once (places: each node's id and its [across, down]),
    as nodes dragged together are.  Every one is checked before any is written, so they stand there together or
    none does.  Answers as Move does."""
    names, kept = MapNodes(thing, steps)
    if not isinstance(places, dict) or not places:
        raise PipelineError("places are nodes and where each stands: {\"<node>\": [across, down], ...}")
    asked = {name: PlaceOnMap(names, name, at) for name, at in places.items()}
    kept.update(asked)
    return WriteMap(thing, names, kept, [name for name in names if name in asked], steps)


def WriteMap(thing, names, kept, moved, steps=False):
    """The map's places written whole, in the recipe's order, or its file removed when none is kept."""
    key = "steps_map" if steps else "recipe_map"
    path = thing.PathOf(key)
    if kept:
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps({"format": 1, "at": {node: kept[node] for node in names if node in kept}},
                                  indent=1) + "\n")
    elif os.path.isfile(path):
        os.remove(path)
    return {"object": thing.name, "map": thing.FileOf(key), "moved": moved, "at": kept}


# ---- the step map as a graph (combined-modelling.md D43)
# What flows out of a step, by its file's key, in the graph's kinds: a picture, a mesh, or values (a text, numbers).
STEP_FILE_KINDS = {"brief": "values", "ideas": "image", "look": "image", "sheet_full": "image", "sheet": "image",
                   "closeups": "image", "breakdown": "values", "check_stats": "values", "check_model": "mesh",
                   "measure_report": "values", "measure_overlay": "image", "bake_stats": "values",
                   "bake_model": "mesh", "review": "image", "review_close": "image", "optimize_stats": "values",
                   "optimize_model": "mesh", "optimize_review": "image", "asset": "mesh"}


def StepsGraph(thing):
    """The object's steps as the boxes of its step map, drawn as its build's graph is (combined-modelling.md D43):
    each step's id, what it makes (its outputs in order, each a port of its kind) and what it reads that another step makes
    (each a port wired from that step's output), and where the user put its box (steps-map.json).  The breakdown
    is drawn inside the build (D41): it is no box, and the build reads what it reads."""
    from core import STEPS
    maker = {}
    for step in STEPS:
        for key in step.outputs:
            maker[key] = step.name
    places = ReadMap(thing, "steps_map")
    rows = []
    for step in STEPS:
        if step.name == recipe.BREAKDOWN:
            continue
        inputs = list(step.inputs)
        if step.name == "build":
            folded = next(found for found in STEPS if found.name == recipe.BREAKDOWN)
            inputs = list(folded.inputs) + [key for key in inputs if key not in folded.outputs]
        reads = [{"port": key, "from": maker[key], "kind": STEP_FILE_KINDS.get(key, "values")}
                 for key in inputs if key in maker and maker[key] != recipe.BREAKDOWN]
        rows.append({"id": step.name, "makes": [{"port": key, "kind": STEP_FILE_KINDS.get(key, "values")}
                                                for key in step.outputs],
                     "reads": reads, "at": places.get(step.name)})
    return rows


# ---- a node's picture (the editor's graph shows it in the node's box)
def Pictured(graph, name):
    """The output a plain node's picture is of, as (kind, port): its first mesh, else its first image; None of a
    node that makes neither (a place, values, a solid alone)."""
    node = graph.by_id[name]
    outputs = recipe.OutputKinds(node, graph.Type(node))
    for kind in ("mesh", "image"):
        for port, found in outputs.items():
            if found == kind:
                return kind, port
    return None


def PicturePath(graph, name):
    """Where a plain node's picture lies, there or not: a mesh's is rendered by the session into the node's folder
    (session.py, Pictured), an image's is the image itself.  None of a node with no picture."""
    found = Pictured(graph, name)
    if found is None:
        return None
    kind, port = found
    return os.path.join(graph.Folder(name), PICTURE) if kind == "mesh" else graph.Output(name, port)


def PictureJobs(graph):
    """The pictures to render of meshes that lie as files: a file node's, a process's, and a Blender node's that
    was written out and has no picture yet; each when its picture is not there or is older than the mesh."""
    jobs = []
    for node in graph.plain:
        name = node["id"]
        found = Pictured(graph, name)
        if found is None or found[0] != "mesh":
            continue
        mesh, picture = graph.Output(name, found[1]), PicturePath(graph, name)
        if not os.path.isfile(mesh) or os.path.splitext(mesh)[1].lower() not in (".glb", ".gltf"):
            continue
        if graph.Runs(name) == "session":
            stale = not os.path.isfile(picture)
        else:
            stale = not os.path.isfile(picture) or os.path.getmtime(picture) < os.path.getmtime(mesh)
        if stale:
            jobs.append({"node": name, "file": mesh, "picture": picture})
    return jobs


def PictureTold(graph, name):
    """A plain node's picture as the editor is told it: where it lies from the root and a version that changes
    when the file does; None while there is none."""
    path = PicturePath(graph, name)
    if path is None or not os.path.isfile(path):
        return None
    return {"path": Relative(graph.thing, path), "version": int(os.path.getmtime(path) * 1000),
            "of": Pictured(graph, name)[0]}


def SessionRequest(graph, names, write, model, blend, drawn=(), pictures=()):
    """What session.py is asked: the session's nodes in the recipe's order, each input with what it asks and
    where it comes from (a node of the session, a file, or a value); the outputs to write out; the model to
    write, when this session writes it; and where the answers go.  drawn: the nodes whose picture it renders as
    it builds them; pictures: the pictures of meshes that lie as files (PictureJobs)."""
    thing = graph.thing
    nodes = []
    for node in graph.plain:
        if node["id"] not in names:
            continue
        found = graph.Type(node)
        inputs = {}
        for port, spec in found.get("in", {}).items():
            sources = []
            if port in node["set"]:
                value = node["set"][port]
                sources = [{"value": thing.PathOf("path:" + value) if spec["kind"] == "file" else value}]
            elif port in node["in"]:
                for wire in node["in"][port]:
                    if wire["node"] in names:
                        sources.append({"node": wire["node"], "output": wire["output"], "key": wire["key"]})
                    elif spec["kind"] in ("mesh", "solid", "image"):
                        sources.append({"file": graph.Output(wire["node"], wire["output"]), "node": wire["node"]})
                    else:
                        value = ValueOf(graph, wire)
                        if spec["kind"] != "values":
                            Arrived(node, port, spec, value, wire)
                        sources.append({"value": value})
            elif "default" in spec:
                sources = [{"value": spec["default"]}]
            if sources:
                inputs[port] = {"spec": spec, "from": sources}
        nodes.append({"id": node["id"], "type": node["type"], "of": node["of"],
                      "script": os.path.join(found["folder"], found["script"]) if "script" in found else None,
                      "in": inputs, "out": {port: spec["kind"] for port, spec in found["out"].items()},
                      "picture": PicturePath(graph, node["id"]) if node["id"] in drawn else None})
    folder = Folder(thing)
    request = {"object": thing.name, "size": thing.data["size"], "budget": thing.data["budget"], "nodes": nodes,
               "write": [{"node": name, "output": port, "path": graph.Output(name, port)} for name, port in write],
               "pictures": [job for job in pictures if job["node"] not in names],
               "model": None, "blend": blend, "answer": os.path.join(folder, "session-answer.json"),
               "problems": os.path.join(folder, "refused.json")}
    if model:
        wire = graph.Wire(model)
        source = {"node": wire["node"], "output": wire["output"]} if wire["node"] in names else \
            {"file": graph.Output(wire["node"], wire["output"]), "of": wire["node"]}
        request["model"] = dict(source, path=thing.PathOf(TARGETS[model][0]), stats=thing.PathOf(TARGETS[model][1]))
    return request


def Reported(graph, state, which):
    """A set's model as the `assemble` that made it told it, or None: the numbers a set's build always told
    (triangles, faces, its box, each part's triangles).  Such a model is written by the run from that report: it
    is not measured again in a session, which would judge it against the set's size where it stands, and each
    part was judged against its own in its own build, the set's outlines by its measure."""
    wire = graph.Wire(which)
    told = state["nodes"].get(wire["node"], {}).get("told", {})
    if not graph.thing.IsSet() or graph.by_id[wire["node"]]["type"] != "assemble" or "tris" not in told:
        return None
    return told


def SessionInBlender(thing, request, runs):
    """The session run in the headless Blender (session.py); its answer."""
    asked = os.path.join(Folder(thing), "session.json")
    log = os.path.join(Folder(thing), "logs", "session-{0:02d}.log".format(runs))
    for path in [request["answer"], request["problems"]] + [entry["path"] for entry in request["write"]]:
        if os.path.exists(path):
            os.remove(path)
    for path in [entry["path"] for entry in request["write"]] + [asked]:
        os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(asked, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(request, indent=1) + "\n")
    command = [project.Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
               os.path.join(TOOLS, "session.py"), "--", asked]
    Logged(thing, command, log, "the session could not be built")
    if os.path.isfile(request["problems"]):
        with open(request["problems"], encoding="utf-8") as file:
            problems = json.load(file)
        raise PipelineError("{0}'s graph is refused: {1}".format(thing.name, "; ".join(
            problem["said"] if isinstance(problem, dict) else problem for problem in problems)))
    try:
        with open(request["answer"], encoding="utf-8") as file:
            return json.load(file)
    except (OSError, ValueError):
        raise PipelineError("the session wrote no answer; its log {0}".format(Relative(thing, log)))


def RunSession(graph, state, targets, write, model, last, session=None, pictures=()):
    """Build a session: these Blender nodes with every Blender node they read, live from the first to the last;
    `write` the outputs wanted as files, `model` what is written of the graph's two meshes ("model", the build's,
    or "game", the bake's; nothing when it is neither), `last` whether the .blend is saved,
    `pictures` the pictures of meshes that lie as files.  A node it builds anew has its picture rendered, and so
    has one it only builds on the way whose picture is not there.  session stands in for the Blender run in a
    test.  Answers the nodes built and the session's answer."""
    thing = graph.thing
    wanted = set(targets) | {name for name, port in write}
    if model and graph.Runs(graph.Wire(model)["node"]) == "session":
        wanted.add(graph.Wire(model)["node"])
    names = {name for name in graph.Behind(wanted) if graph.Runs(name) == "session"}
    runs = state.get("sessions", 0) + 1
    drawn = {name for name in names if Pictured(graph, name) and Pictured(graph, name)[0] == "mesh"
             and (name in targets or not os.path.isfile(PicturePath(graph, name)))}
    reported = Reported(graph, state, model) if model else None
    request = SessionRequest(graph, names, write, None if reported else model, BlendOf(thing) if last else None,
                             drawn, pictures)
    if model:
        for key in TARGETS[model]:
            os.makedirs(os.path.dirname(thing.PathOf(key)), exist_ok=True)
            if os.path.exists(thing.PathOf(key)):
                os.remove(thing.PathOf(key))
    started = time.time()
    if names or write or request["model"] or request["pictures"]:
        answer = (session or SessionInBlender)(thing, request, runs)
        state["sessions"] = runs
    else:
        answer = {"nodes": {}}
    for name in names:
        told = answer.get("nodes", {}).get(name, {})
        kept = {"parts": graph.Parts(name), "runs": state["nodes"].get(name, {}).get("runs", 0) + 1, "time": Now(),
                "seconds": told.get("seconds", 0.0), "told": told.get("told", {}), "wrote": {}}
        for port, value in told.get("values", {}).items():
            # A value a session's node answered is kept as a file, as a process's is: a process may read it.
            path = graph.Output(name, port)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8", newline="\n") as file:
                file.write(json.dumps(value, indent=1) + "\n")
        for written, port in write:
            if written == name:
                path = graph.Output(name, port)
                if not os.path.isfile(path):
                    raise PipelineError("the session wrote no {0} of {1} ({2})".format(
                        port, name, Relative(thing, path)))
                kept["wrote"][port] = [Relative(thing, path), thing.HashOf(path)]
        state["nodes"][name] = kept
    if reported:
        # A set's parts put together: the file as it lies, with the numbers its assemble told.
        wire, size = graph.Wire(model), thing.data["size"]
        shutil.copyfile(graph.Output(wire["node"], wire["output"]), thing.PathOf(TARGETS[model][0]))
        answer["stats"] = dict(reported, box=reported["size"], budget=thing.data["budget"], missing=[],
                               bbox_err_mm=round(max(abs(reported["size"][axis] - size[axis])
                                                     for axis in range(3)) * 1000, 1))
        with open(thing.PathOf(TARGETS[model][1]), "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(answer["stats"], indent=1) + "\n")
    elif model:
        source = request["model"]
        if "file" in source:
            # A mesh a file or a process made is the model as it lies, byte for byte.
            shutil.copyfile(source["file"], source["path"])
        for key in ("path", "stats"):
            if not os.path.isfile(source[key]):
                raise PipelineError("the session wrote no {0} ({1})".format(
                    "model" if key == "path" else "stats", Relative(thing, source[key])))
    if model:
        state[model] = {"print": ModelPrint(graph, model), "time": Now(), "seconds": round(time.time() - started, 1)}
        state[model].update({key: thing.HashOf(thing.PathOf(key)) for key in TARGETS[model]})
    WriteState(thing, state)
    return names, answer


# ---- the run
def Run(thing, only=None, force=False, spend=False, dry_run=False, session=None, whole=True, which="model",
        process=None):
    """Run the recipe's graph: each node that is not fresh (with force, fresh ones too), a process alone, the
    Blender nodes in a session.  With only, that node and what it reads, its outputs written out, and no model;
    else every node (whole) or what leads to the model, and the model.  With which "game" it is the bake's: what
    leads to the game mesh, and the baked model.  A file that is bought runs only when it is the node asked for
    and spend is given (D9).  session and process stand in for Blender's run and a program's in a test.  Answers
    a row a plain node, {"node", "type", "did", "why", "seconds"}, and what was done of the model."""
    graph = Graph(thing)
    state = ReadState(thing)
    named = graph.Named(only) if only is not None else None
    if named is not None:
        targets = named
    elif whole and which == "model":
        targets = [node["id"] for node in graph.plain]
    else:
        targets = [graph.Wire(which)["node"]]
    needed = graph.Behind(targets)
    # A part's model that nothing on the way takes is not waited for: the build reads the checked ones, and a
    # run of every node makes what it can, leaving what waits on a part's bake as waiting.
    everything = named is None and whole and which == "model"
    on_the_way = graph.Behind([graph.model["node"]]) if everything else needed
    lacking = graph.Lacking(on_the_way)
    rows, waiting = [], []

    def Session(wanted, write, model, last, pictures=()):
        """Build what waits in Blender, and tell it in the rows."""
        if dry_run:
            names = {name for name in graph.Behind(set(wanted) | {name for name, port in write}
                                                   | ({graph.Wire(model)["node"]} if model else set()))
                     if graph.Runs(name) == "session"}
            if names or model:
                print("would build in Blender: {0}{1}".format(
                    ", ".join(node["id"] for node in graph.plain if node["id"] in names) or "nothing",
                    ", and write the model" if model else ""))
            return None
        names, answer = RunSession(graph, state, wanted, write, model, last, session, pictures)
        for row in rows:
            if row["node"] in names and row["did"] == "waits for the session":
                told = answer.get("nodes", {}).get(row["node"], {})
                row.update(did="built", seconds=told.get("seconds", 0.0))
        waiting[:] = [name for name in waiting if name not in names]
        return answer

    for node in graph.plain:
        name = node["id"]
        if name not in needed:
            continue
        runs = graph.Runs(name)
        condition, why = ConditionOf(graph, name, state)
        row = {"node": name, "type": node["type"]}
        asked = force and (named is None or name in named)
        if runs == "file" and node["type"] == "part":
            # A part is its own steps' (D39): nothing here makes it, and what is taken of it must be there.
            taken = [told for told in lacking if told.startswith(node["set"]["object"] + " has no ")]
            if taken:
                raise PipelineError("node {0}: {1}".format(name, taken[0]))
            rows.append(dict(row, did="kept"))
            continue
        if runs == "file":
            bought = "script" in node["set"]
            buy = bought and named is not None and name in named and spend and (condition == "missing" or force)
            if condition == "missing" and not buy:
                if bought:
                    raise PipelineError(
                        "node {0} is bought, and nothing is bought by a build: {1}. Once the user has allowed it, "
                        "pipeline.py combine {2} --node {0} --spend".format(name, node["set"]["cost"], thing.name))
                raise PipelineError("node {0}'s file is not there: {1}".format(
                    name, thing.Resolve(node["set"]["file"])))
            if not buy:
                rows.append(dict(row, did="kept"))
                continue
            if dry_run:
                print("would buy {0}: {1}".format(name, node["set"]["cost"]))
                rows.append(dict(row, did="would buy", why=node["set"]["cost"]))
                continue
            print("buying {0}: {1}".format(name, node["set"]["cost"]), flush=True)
            rows.append(dict(row, did="bought", why=node["set"]["cost"], seconds=Buy(graph, node, state)))
            continue
        if runs == "value":
            rows.append(dict(row, did="set"))
            continue
        if condition == "fresh" and not asked:
            rows.append(dict(row, did="fresh"))
            continue
        if condition == "waits" and name not in on_the_way:
            rows.append(dict(row, did="waits", why=why))
            continue
        if runs == "session":
            waiting.append(name)
            rows.append(dict(row, did="waits for the session", why=why))
            continue
        # A process reads files: what it takes from Blender nodes is written out by a session first.
        taken = sorted({(wire["node"], wire["output"]) for wires in node["in"].values() for wire in wires
                        if graph.Runs(wire["node"]) == "session"})
        behind = [(other, port) for other, port in taken
                  if other in waiting or not os.path.isfile(graph.Output(other, port))]
        if behind:
            # A mesh is written out when asked; a value a session's node answers is always kept (RunSession).
            Session([other for other, port in behind],
                    [(other, port) for other, port in behind
                     if graph.Type(graph.by_id[other])["out"][port]["kind"] in nodetypes.ENDINGS], False, False)
        if dry_run:
            print("would run {0} ({1}): {2}".format(name, why or "asked again", Shown(Command(
                graph, node, os.path.join(graph.Folder(name), "request.json")))))
            rows.append(dict(row, did="would run", why=why))
            continue
        seconds = RunProcess(graph, node, state, process)
        rows.append(dict(row, did="ran", why=why, seconds=seconds))

    done = {"object": thing.name, "nodes": rows}
    if named is not None:
        # A node asked for by name: its outputs written out, to look at and to measure.
        write = [(name, port) for name in named if graph.Runs(name) == "session"
                 for port, spec in graph.Type(graph.by_id[name])["out"].items() if spec["kind"] == "mesh"]
        lacking = [(name, port) for name, port in write if not os.path.isfile(graph.Output(name, port))]
        if waiting or lacking:
            Session(waiting, write, False, False, PictureJobs(graph))
        elif not dry_run and PictureJobs(graph):
            Session([], [], False, False, PictureJobs(graph))
        for row in rows:
            if row["did"] == "waits for the session":
                row["did"] = "would build"
        return done
    condition, why = ModelCondition(thing, graph, state, which)
    if waiting or condition != "fresh" or force:
        # The .blend to open and look at is the build's: a bake leaves it as it is.
        if dry_run:
            Session(waiting, [], which, which == "model")
            done[which] = {"did": "would write", "why": why}
        else:
            answer = Session(waiting, [], which, which == "model", PictureJobs(graph))
            done[which] = {"did": "written", "why": why, "seconds": state[which]["seconds"],
                           "stats": answer.get("stats") or ReadStats(thing, which)}
    else:
        done[which] = {"did": "fresh", "stats": ReadStats(thing, which)}
        if not dry_run and PictureJobs(graph):
            # Nothing to build, and a mesh that lies as a file has no picture yet: a session for those alone.
            Session([], [], False, False, PictureJobs(graph))
    for row in rows:
        if row["did"] == "waits for the session":
            row["did"] = "would build"
    return done


# ---- places moved in the .blend, read back into the recipe (D2)
def PlacesInBlend(thing):
    """Where each place of each `place` node stands in the object's .blend now (combine_adopt.py)."""
    blend = BlendOf(thing)
    if not os.path.isfile(blend):
        raise PipelineError("{0} has no .blend yet ({1}): pipeline.py combine {0} builds it".format(
            thing.name, Relative(thing, blend)))
    answer = os.path.join(Folder(thing), "places.json")
    if os.path.exists(answer):
        os.remove(answer)
    command = [project.Blender(thing.root), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
               os.path.join(TOOLS, "combine_adopt.py"), "--", blend, answer]
    Logged(thing, command, os.path.join(Folder(thing), "logs", "adopt.log"), "the .blend could not be read")
    with open(answer, encoding="utf-8") as file:
        return json.load(file)["places"]


def SamePlace(place, read):
    """Whether an object stands where its place says, to a hundredth of a millimetre."""
    written = placing.Matrix(place["at"], place.get("turn", 0), place.get("scale", 1.0))
    found = placing.Matrix(read["at"], read["turn"], read["scale"][0])
    return max(abs(written[row][column] - found[row][column]) for row in range(3) for column in range(4)) < 1.0e-5


def Adopt(thing, dry_run=False, read=None):
    """Write where the places stand in the .blend into the recipe: the one tool that writes it (D18).  A place is
    read back where the recipe itself writes it: set on its `place` node, or on the `where` node wired to it.
    One a node found (a fit's), or one inside a group, is told and left.  A mirrored twin follows its place and
    is not read.  read stands in for the Blender run in a test.  Answers the changes, each a sentence."""
    graph = Graph(thing)
    said = json.loads(json.dumps(graph.said))
    by_id = {node["id"]: node for node in said["nodes"]}
    found = {}
    for entry in (read or PlacesInBlend)(thing):
        if not entry["mirror"]:
            found.setdefault(entry["node"], {})[entry["place"]] = entry
    changes, left = [], []
    for plain in graph.plain:
        if plain["type"] != "place" or plain["id"] not in found:
            continue
        node = by_id.get(plain["id"])
        holder = None
        if node is not None and "where" in node.get("set", {}):
            holder, value = node, node["set"]["where"]
        elif node is not None:
            source = by_id.get(str(node.get("in", {}).get("where")))
            if source is not None and source["type"] == "where" and not source.get("in"):
                holder, value = source, placing.Where(source.get("set", {}))
        places = [dict(place) for place in (value if isinstance(value, list) else [value])] if holder else []
        moved = False
        if holder is None:
            # Where it stood is what the session was handed: told only when it no longer stands there.
            if any(entry.get("moved") for entry in found[plain["id"]].values()):
                left.append(plain["id"])
            continue
        for index, entry in sorted(found[plain["id"]].items()):
            if index >= len(places) or SamePlace(places[index], entry):
                continue
            scale = entry["scale"]
            if max(scale) - min(scale) > 1.0e-5 or min(scale) <= 0.0:
                raise PipelineError("{0} is scaled unevenly in the .blend ({1}): a place has one scale".format(
                    entry["object"], ", ".join("{0:g}".format(value) for value in scale)))
            place = places[index]
            place["at"] = entry["at"]
            turn = entry["turn"]
            place["turn"] = turn[2] if max(abs(turn[0]), abs(turn[1])) < 1.0e-3 else turn
            if place["turn"] == 0 or place["turn"] == 0.0:
                place.pop("turn")
            if abs(scale[0] - 1.0) > 1.0e-5 or "scale" in place:
                place["scale"] = scale[0]
            moved = True
            changes.append("{0}: {1} stands at {2}{3}{4}".format(
                holder["id"], entry["object"], ", ".join("{0:g}".format(value) for value in place["at"]),
                ", turned {0}".format(place["turn"]) if "turn" in place else "",
                ", scaled {0:g}".format(place["scale"]) if "scale" in place else ""))
        if not moved:
            continue
        if holder["type"] == "place":
            holder["set"]["where"] = places if isinstance(value, list) else places[0]
        elif "places" in holder["set"]:
            holder["set"]["places"] = places
        else:
            for key in placing.PLACE_KEYS:
                holder["set"].pop(key, None)
            holder["set"].update(places[0])
    if changes and not dry_run:
        recipe.Check(said, thing.FileOf("recipe"), thing.Resolve, graph.library)
        path = thing.PathOf("recipe")
        with open(path + ".new", "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps(said, indent=1, ensure_ascii=False) + "\n")
        os.replace(path + ".new", path)
    return changes, sorted(set(left))


def ReadStats(thing, which="model"):
    with open(thing.PathOf(TARGETS[which][1]), encoding="utf-8") as file:
        return json.load(file)


def Bake(thing, dry_run=False, session=None, process=None):
    """The bake step of an object whose recipe names its game mesh (a set's, D39 c; one model's is M5's): what
    leads to it, and the baked model with a bake's numbers and what each node did."""
    graph = Graph(thing)
    if graph.game is None:
        raise PipelineError("{0} is built by a recipe: its bake is its game mesh node's, which is not built yet "
                            "(combined-modelling.md M5)".format(thing.name))
    done = Run(thing, dry_run=dry_run, session=session, whole=False, which="game", process=process)
    if dry_run:
        return {}
    numbers = dict(done["game"]["stats"])
    numbers["recipe"] = done["nodes"]
    return numbers


def Build(thing, dry_run=False, session=None, process=None):
    """The build step of an object with a recipe (D1), and of a set (D37): what leads to its model, spending
    nothing (D9), and the build's numbers as a build script's are (triangles, box, n-gons), with what each node
    did; a record for each of the recipe's nodes made anew (D6), with the whole's last measure as what it was
    before."""
    done = Run(thing, dry_run=dry_run, session=session, whole=False, process=process)
    if dry_run:
        return {}
    graph = Graph(thing)
    numbers = dict(done["model"]["stats"])
    numbers["recipe"] = done["nodes"]
    before = (thing.StateOf("measure").get("numbers") or {}).get("views")
    numbers["recorded"] = recipe.Built(thing, graph.said, RecordPrints(graph), before)
    return numbers


def LastLog(thing, name, runs):
    """The newest log a plain node's last run left: its own (a process's, a bought file's), else the session's it
    was built in; None when there is none."""
    folder = os.path.join(Folder(thing), "logs")
    try:
        logs = sorted(os.listdir(folder))
    except OSError:
        return None
    own = [log for log in logs if log.startswith(name.replace("/", ".") + "-") and log.endswith(".log")]
    shared = [log for log in logs if log.startswith("session-") and log.endswith(".log")] if runs == "session" else []
    found = own or shared
    return Relative(thing, os.path.join(folder, found[-1])) if found else None


def Refusal(thing, graph):
    """What the last session refused, while its refused.json stands (a session that is built takes it away): the
    sentence, the plain node it was building and the recipe's own node that is or holds it."""
    try:
        with open(os.path.join(Folder(thing), "refused.json"), encoding="utf-8") as file:
            problems = json.load(file)
    except (OSError, ValueError):
        return None
    if not isinstance(problems, list) or not problems:
        return None
    first = problems[0] if isinstance(problems[0], dict) else {"node": None, "said": str(problems[0])}
    name = first.get("node")
    of = graph.by_id[name]["of"] if name in graph.by_id else None
    return {"said": first.get("said", ""), "node": name if of else None, "of": of}


def Told(thing, inside=(), breakdown=True):
    """The recipe as pipeline.py recipe --json answers it: each of its own nodes with its type, what it is wired
    to and set, its outputs' kinds, its condition and why, the plain nodes it is (a group's are those inside it)
    with what each is wired to and set and last told, and its last log; a group's outputs as the plain outputs
    they are; each wire, of the recipe's own nodes and of the plain ones; the model; the last session's refusal;
    and the records.  The editor draws its graph from this alone (combined-modelling.md G3).  Of a set (D37,
    D38): whether its recipe is written or reckoned, the game mesh as the model is told, how many of its parts
    are built, and on each part's node the part itself (PartTold); inside: the part nodes whose own recipe is
    told too, as this answer is of it, under the part's "graph": the ones the editor shows open.  Last of the
    nodes, the object's breakdown step as the first of the build's inside (D41, BreakdownTold), but in a part's
    graph told inside its set's: the part's own breakdown is one of its steps, its box's dots."""
    said = recipe.Read(thing)
    if said is None:
        return {"object": thing.name, "recipe": None, "script": thing.FileOf("script")}
    graph = Graph(thing)
    state = ReadState(thing)
    conditions = Conditions(thing, graph, state)
    nodes, wires = [], []
    places = ReadMap(thing)
    said_by = {node["id"]: node for node in said["nodes"]}
    for node in said["nodes"]:
        found = graph.library[node["type"]]
        row = {"id": node["id"], "type": node["type"], "does": found["does"], "runs": found["runs"],
               "of": found["of"], "in": node.get("in", {}), "set": node.get("set", {}), "note": node.get("note", {}),
               "inputs": {port: spec["kind"] for port, spec in found.get("in", {}).items()},
               "outputs": recipe.OutputKinds(node, found), "at": places.get(node["id"])}
        # The inputs and outputs in the order the type declares them, as a box draws them (a JSON object's order
        # is not kept by every reader).
        row["ports"] = {"in": list(found.get("in", {})), "out": list(row["outputs"])}
        row["condition"], row["condition_why"] = conditions[node["id"]]
        if node["type"] == "part":
            row["part"] = PartTold(thing, node["set"]["object"])
            if node["id"] in inside and row["part"]["recipe"]:
                from core import Object
                row["part"]["graph"] = Told(Object.Load(node["set"]["object"], thing.root), breakdown=False)
        if found["runs"] == "group":
            row["exposes"] = {port: {"node": wire["node"], "output": wire["output"]}
                              for port, wire in graph.tops[node["id"]].items()}
        row["plain"] = []
        for plain in graph.plain:
            if plain["of"] != node["id"]:
                continue
            kept = state["nodes"].get(plain["id"], {})
            condition, why = ConditionOf(graph, plain["id"], state)
            inner = graph.Type(plain)
            runs = graph.Runs(plain["id"])
            row["plain"].append({"id": plain["id"], "type": plain["type"], "does": inner["does"], "runs": runs,
                                 "condition": condition, "condition_why": why,
                                 "in": [{"input": port, "from": wire["node"], "output": wire["output"],
                                         "key": wire["key"]}
                                        for port, laid in plain["in"].items() for wire in laid],
                                 "set": plain["set"], "note": plain["note"],
                                 "inputs": {port: spec["kind"] for port, spec in inner.get("in", {}).items()},
                                 "outputs": recipe.OutputKinds(plain, inner),
                                 "ports": {"in": list(inner.get("in", {})),
                                           "out": list(recipe.OutputKinds(plain, inner))},
                                 "ran": {key: kept[key] for key in ("runs", "time", "seconds", "told") if key in kept},
                                 "wrote": {port: where for port, (where, digest) in kept.get("wrote", {}).items()},
                                 "picture": PictureTold(graph, plain["id"]),
                                 "at": places.get(plain["id"]),
                                 "log": LastLog(thing, plain["id"], runs)})
        # The node's own picture: its plain node's; a group's, the picture of the node its first output is.
        if found["runs"] == "group":
            shown = next(iter(row["exposes"].values()), {}).get("node")
            row["picture"] = PictureTold(graph, shown) if shown else None
        else:
            row["picture"] = row["plain"][0]["picture"] if row["plain"] else None
        for port, value in node.get("in", {}).items():
            for written in (value if isinstance(value, list) else [value]):
                parts = written.split(".")
                # port: the output it reads, named even where the wire leaves it to be the first.
                first = next(iter(recipe.OutputKinds(said_by[parts[0]], graph.library[said_by[parts[0]]["type"]])))
                wires.append({"from": parts[0], "output": parts[1] if len(parts) > 1 else None,
                              "port": parts[1] if len(parts) > 1 else first,
                              "key": parts[2:], "to": node["id"], "input": port})
        nodes.append(row)
    if breakdown:
        nodes.append(BreakdownTold(thing, places))
    plain_wires = [{"from": wire["node"], "output": wire["output"], "key": wire["key"], "to": plain["id"],
                    "input": port}
                   for plain in graph.plain for port, laid in plain["in"].items() for wire in laid]
    condition, why = ModelCondition(thing, graph, state)
    told = {"object": thing.name, "recipe": thing.FileOf("recipe"), "nodes": nodes, "wires": wires,
            "plain_wires": plain_wires,
            "model": {"wire": said["model"], "node": graph.model["node"], "output": graph.model["output"],
                      "condition": condition, "why": why, "file": thing.FileOf("check_model"),
                      "blend": Relative(thing, BlendOf(thing)) if os.path.isfile(BlendOf(thing)) else None},
            "refused": Refusal(thing, graph),
            "records": recipe.Records(thing)}
    if thing.IsSet():
        told["written"] = recipe.IsWritten(thing)
        parts = [row["part"] for row in nodes if "part" in row]
        told["parts"] = {"of": len(parts), "built": sum(1 for part in parts if part["built"]),
                         "baked": sum(1 for part in parts if part["baked"])}
    if graph.game is not None:
        condition, why = ModelCondition(thing, graph, state, "game")
        told["game"] = {"wire": said["game"], "node": graph.game["node"], "output": graph.game["output"],
                        "condition": condition, "why": why, "file": thing.FileOf("bake_model")}
    return told


def BreakdownTold(thing, places):
    """The object's breakdown step as the graph's box shows it (combined-modelling.md D41): the first of the build's
    inside, though a step and no node of the recipe, nothing wired into it or out of it.  Its condition is the
    step's (passed, pending, stale, failed, rejected, absent), "turn" says it is the step the object waits on and
    "made" that its file is written, so its box asks for the user's yes; its card is the step's own, with Approve
    and Fix."""
    from core import STEPS
    step = next(step for step in STEPS if step.name == recipe.BREAKDOWN)
    condition, why = thing.Condition(step.name)
    turn = condition not in ("passed", "absent") and thing.FirstBlocking(step.name) is None
    made = not thing.Missing(step, thing.OutputsOf(step))
    return {"id": recipe.BREAKDOWN, "type": "step", "does": step.says, "runs": "step", "of": "step", "in": {},
            "set": {"file": thing.FileOf(step.name)}, "note": {}, "inputs": {}, "outputs": {},
            "ports": {"in": [], "out": []}, "at": places.get(recipe.BREAKDOWN), "condition": condition,
            "condition_why": why, "step": {"name": step.name, "gate": step.gate, "turn": turn, "made": made},
            "plain": [], "picture": None}


def PartTold(thing, name):
    """A set's part as its node shows it (combined-modelling.md D38): its title, its look, each of its steps
    with its condition, the step it is at, whether its build is a recipe of its own (the node then opens into
    it), whether its build and its bake have passed, as the set's own build and bake ask of it, and whether it
    has a place in the assembly."""
    from core import STEPS, Object
    part = Object.Load(name, thing.root)
    steps = []
    for step in STEPS:
        steps.append({"step": step.name, "condition": part.Condition(step.name)[0], "gate": step.gate})
    passed = {row["step"] for row in steps if row["condition"] == "passed"}
    look = part.PathOf("look")
    return {"object": name, "title": part.data["title"],
            "look": {"path": part.FileOf("look"), "version": int(os.path.getmtime(look) * 1000)}
            if os.path.isfile(look) else None,
            "steps": steps, "next": next((row["step"] for row in steps if row["condition"] != "passed"), None),
            "recipe": part.FileOf("recipe") if part.HasRecipe() else None,
            "built": "build" in passed, "baked": "bake" in passed, "placed": name in thing.Assembly()}
