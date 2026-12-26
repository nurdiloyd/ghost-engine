"""The project the modelling pipeline works in (modelling-pipeline.md M1, D3): its folder and what its
modelling.json says.

A project keeps its objects, pictures and models where it likes; modelling.json, at its root, says where:

    {
     "objects": "art/objects",                           one folder an object: object.json, brief.md, build.py ...
     "images": "art/images",                             {images}/<slug>/: its pictures, kept in git
     "drafts": "art/images/drafts",                      {drafts}/<slug>/: its drafts, out of git
     "concepts": "art/concepts",                         {concepts}/<slug>-parts.md: an older object's breakdown
     "models": "assets/models",                          {models}/<asset>.glb: the model the game loads
     "kit": "art/kit/hs.py",                             the build scripts' modelling kit
     "kit_helpers": "art/kit/_props.py",
     "draw": "art/draw.py",                              the drawing tool: generate / edit, --prompt-file, --out
     "character": "art/character.py",                    optional; a character's game model of its rigged one (below)
     "style": "In the style of ...",                     the ideas' style unless an object says its own
     "palette": "the game's palette (art/STYLE.md)",     what a brief's colours are chosen from
     "blender": "C:/Program Files/.../blender.exe",      optional; else $BLENDER, else the usual place
     "materials": "art/materials.json",                  optional; the material library models are held to (below)
     "interpreters": {"parametric": ".../python.exe"},   optional; the programs a recipe's other methods run on (below)
     "kinds": {"vehicle": {...}},                        optional; what an object of a kind starts with (below)
     "nodes": {"vehicles": {"name": "Vehicles"}}         optional; the project's other Modelling nodes (below)
    }

An object has a kind (pipeline.py new --kind): prop, vehicle, building, tool or character (Sands' D249, G88).
"kinds" may give one what it starts with: "asset", its model's name ({slug} its pictures' folder; prop-{slug}
unless said, vehicle-{slug} for a vehicle, whose place step writes vehicle-<model>-<part>.glb); "brief", a
brief's headings of the project's own (a path in it, {title} and {palette} filled in) in place of
templates/brief.md; "look", what its ideas' prompt says unless the object's own
"look" says otherwise (a vehicle's "style" and "light", the vehicles' language where the props have theirs); and
"place", how the editor's place_model puts it in a scene: "loose" (a set's parts at the top of the scene, each
named after it, not children of one object), "layer" (the collider layer of what it makes), "body" (the shape of
the Collider each model put carries of its own model, "mesh" or "convexHull", so that it is met as it is drawn;
none unless said) and "wallLayer" (the collider layer of the box a wall stands as, where a game keeps those
apart from the bodies; "layer" unless said).

"character" names the project's Blender script that makes a character's model for the game of the model it was
rigged and animated as (the rig is the project's, outside the pipeline: Sands' Tripo, its G88 e): run as
blender -b --factory-startup --python <it> -- --model <animated.glb> --name <slug> --height <metres> --front <axis>
[--texture-size <n>, when object.json has a "texture"] [object.json's "character" "options"], from the project's folder, it writes
{models}/character-<slug>.glb.

"materials" names the project's material library (materials.py, materials.md M1): its named materials, each
with its metallic (0 or 1), its roughness's range, its base colour's luminance, and its coat, sheen, see-through
and glow.  A model's glTF materials name one each in their extras; the build and the game's model are refused whose
materials are named nowhere there or are off its numbers.  None unless said: a project without one is not held.

"interpreters" names the program each of a recipe's methods runs its nodes' scripts on (combined-modelling.md
D10), a machine's own fact, so never the engine's: "parametric", a Python with OpenCASCADE (build123d, OCP), else
$MODELLING_PARAMETRIC, else none, and a parametric node is refused with how to name one; "field", a Python with
numpy, else $MODELLING_FIELD, else the Python the pipeline itself runs on.  The blender method runs on "blender".

"nodes" are the project's other Modelling nodes (project-flow.md D18): each a modelling of its own beside the
project's first, with its own objects, images, drafts and concepts, by default in modelling/<node>/objects,
images, drafts and concepts; it may say any of those four, and a "style" and "palette" of its own, which are
the project's unless it does. The models, kit, drawing tool and kinds are the project's for every node, so the
game loads every node's models from one place. A node's id is lower-case letters, digits and hyphens; the
command line's --node chooses it (pipeline.py --node vehicles list), and pipeline.py new-node makes one.

Every key has a default (below), so a project without the file works in a modelling/ folder of its own.  The
project is the folder given (--project), else $MODELLING_PROJECT, else the nearest folder up from the working
folder that has a modelling.json, else the working folder.
"""
import json
import os
import re
import sys

FILE = "modelling.json"
HERE = os.path.dirname(os.path.abspath(__file__))

DEFAULTS = {
    "objects": "modelling/objects",
    "images": "modelling/images",
    "drafts": "modelling/drafts",
    "concepts": "modelling/concepts",
    "models": "assets/models",
    "kit": "modelling/kit/hs.py",
    "kit_helpers": "modelling/kit/_props.py",
    "draw": "modelling/draw.py",
    "character": "",
    "style": "",
    "palette": "the project's palette",
    "blender": "",
    "materials": "",
    "interpreters": {},
    "kinds": {},
    "nodes": {},
}

# An object's kinds, and what modelling.json's "kinds" may say of each.
KINDS = ("prop", "vehicle", "building", "tool", "character")
KIND_KEYS = ("asset", "brief", "look", "place")
# A key a kind may still have that nothing reads now: its maps' size, its build script's own since.
RETIRED_KIND_KEYS = ("texture",)
# What a kind's "place" may say of how the editor's place_model puts it in a scene.
PLACE_KEYS = ("loose", "layer", "body", "wallLayer")
PLACE_BODIES = ("mesh", "convexHull")

# The methods of a recipe whose program "interpreters" may name (combined-modelling.md D10), and the environment
# variable that names it when the file does not.  The blender method's is "blender".
INTERPRETERS = {"parametric": "MODELLING_PARAMETRIC", "field": "MODELLING_FIELD"}

# What a node of "nodes" may say: its name, its own four folders, and its own style and palette (D18).
NODE_FOLDERS = ("objects", "images", "drafts", "concepts")
NODE_KEYS = ("name",) + NODE_FOLDERS + ("style", "palette")
NODE_ID = re.compile(r"^[a-z0-9][a-z0-9-]{0,39}$")

# Keys a modelling.json may still have that nothing reads now: "served", the folders the browser app served
# (modelling-pipeline M4 e removed the app), in every checkout cut before.
RETIRED = ("served",)

_ACTIVE = []          # the project chosen by a command line, if one was
_NODE = []            # the node of "nodes" chosen by a command line (--node), if one was
_READ = {}            # folder: ((the file's time, size), what it says)


class ProjectError(Exception):
    pass


def Use(folder):
    """The project a command works in, chosen once by its command line."""
    folder = os.path.abspath(folder)
    if not os.path.isdir(folder):
        raise ProjectError("no project folder " + folder)
    _ACTIVE[:] = [folder]
    return folder


def UseNode(node):
    """The node of the project's "nodes" a command works in (--node), chosen once by its command line."""
    _NODE[:] = [node] if node else []
    return node


def Node():
    """The node chosen, "" for the project's first."""
    return _NODE[0] if _NODE else ""


def Root():
    """The project's folder: the one chosen, else $MODELLING_PROJECT, else the nearest with a modelling.json."""
    if _ACTIVE:
        return _ACTIVE[0]
    if os.environ.get("MODELLING_PROJECT"):
        return os.path.abspath(os.environ["MODELLING_PROJECT"])
    folder = os.path.abspath(os.getcwd())
    while True:
        if os.path.isfile(os.path.join(folder, FILE)):
            return folder
        parent = os.path.dirname(folder)
        if parent == folder:
            return os.path.abspath(os.getcwd())
        folder = parent


def Settings(root=None):
    """What the project's modelling.json says, every key there, its defaults filled in, and the chosen node's
    folders, style and palette over the project's (D18)."""
    root = os.path.abspath(root or Root())
    found = ProjectSettings(root)
    node = Node()
    if not node:
        return found
    if node not in found["nodes"]:
        known = ", ".join(sorted(found["nodes"])) or "none"
        raise ProjectError("no modelling node '{0}' in {1}: its nodes are {2}".format(
            node, os.path.join(root, FILE), known))
    return NodeSettings(found, node)


def NodeSettings(found, node):
    """The project's settings as one of its nodes sees them: its four folders, style and palette over them."""
    said = found["nodes"][node]
    seen = dict(found)
    for key in NODE_FOLDERS:
        seen[key] = said.get(key, "modelling/{0}/{1}".format(node, key)).replace("\\", "/").strip("/")
    for key in ("style", "palette"):
        if said.get(key):
            seen[key] = said[key]
    return seen


def ProjectSettings(root):
    """What the project's modelling.json says, its defaults filled in, whatever node is chosen."""
    path = os.path.join(root, FILE)
    stamp = None
    if os.path.isfile(path):
        facts = os.stat(path)
        stamp = (facts.st_mtime_ns, facts.st_size)
    known = _READ.get(root)
    if known and known[0] == stamp:
        return known[1]
    found = dict(DEFAULTS)
    if stamp:
        try:
            with open(path, encoding="utf-8") as file:
                said = json.load(file)
        except ValueError as error:
            raise ProjectError("{0} is not JSON: {1}".format(path, error))
        unknown = sorted(set(said) - set(DEFAULTS) - set(RETIRED))
        if unknown:
            raise ProjectError("{0} has keys the pipeline does not know: {1}".format(path, ", ".join(unknown)))
        found.update({key: value for key, value in said.items() if key not in RETIRED})
        Kinds(path, found["kinds"])
        Nodes(path, found["nodes"])
        Interpreters(path, found["interpreters"])
    for key in ("objects", "images", "drafts", "concepts", "models"):
        found[key] = found[key].replace("\\", "/").strip("/")
    _READ[root] = (stamp, found)
    return found


def Kinds(path, kinds):
    """modelling.json's "kinds": each a kind the pipeline knows, saying only what a kind may start with."""
    if not isinstance(kinds, dict):
        raise ProjectError("{0}: \"kinds\" is an object of kinds".format(path))
    for kind, said in kinds.items():
        if kind not in KINDS:
            raise ProjectError("{0}: no kind '{1}': the kinds are {2}".format(path, kind, ", ".join(KINDS)))
        if not isinstance(said, dict):
            raise ProjectError("{0}: kinds.{1} is an object".format(path, kind))
        unknown = sorted(set(said) - set(KIND_KEYS) - set(RETIRED_KIND_KEYS))
        if unknown:
            raise ProjectError("{0}: kinds.{1} has keys the pipeline does not know: {2} (it knows {3})".format(
                path, kind, ", ".join(unknown), ", ".join(KIND_KEYS)))
        place = said.get("place", {})
        wrong_place = not isinstance(place, dict) or bool(set(place) - set(PLACE_KEYS))
        if wrong_place or not isinstance(place.get("loose", False), bool) or \
                not isinstance(place.get("layer", ""), str) or \
                not isinstance(place.get("wallLayer", ""), str) or \
                place.get("body", PLACE_BODIES[0]) not in PLACE_BODIES:
            raise ProjectError("{0}: kinds.{1}.place says only \"loose\" (true or false), \"layer\" and "
                               "\"wallLayer\" (a collider layer's name each) and \"body\" ({2})".format(
                                   path, kind, " or ".join(PLACE_BODIES)))
        if "look" in said and not (isinstance(said["look"], dict) and
                                   all(isinstance(value, str) for value in said["look"].values())):
            raise ProjectError("{0}: kinds.{1}.look is an object of the ideas' fields, each words".format(path, kind))


def Nodes(path, nodes):
    """modelling.json's "nodes": each an id of letters, digits and hyphens, saying only what a node may."""
    if not isinstance(nodes, dict):
        raise ProjectError("{0}: \"nodes\" is an object of nodes".format(path))
    for node, said in nodes.items():
        if not NODE_ID.match(node):
            raise ProjectError("{0}: the node '{1}' is not lower-case letters, digits and hyphens".format(path, node))
        if not isinstance(said, dict):
            raise ProjectError("{0}: nodes.{1} is an object".format(path, node))
        unknown = sorted(set(said) - set(NODE_KEYS))
        if unknown:
            raise ProjectError("{0}: nodes.{1} has keys the pipeline does not know: {2} (it knows {3})".format(
                path, node, ", ".join(unknown), ", ".join(NODE_KEYS)))
        if not all(isinstance(value, str) for value in said.values()):
            raise ProjectError("{0}: nodes.{1} says only words".format(path, node))


def Interpreters(path, interpreters):
    """modelling.json's "interpreters": each a method whose program it may name, and that program's path."""
    if not isinstance(interpreters, dict):
        raise ProjectError("{0}: \"interpreters\" is an object of methods, each its program's path".format(path))
    unknown = sorted(set(interpreters) - set(INTERPRETERS))
    if unknown:
        raise ProjectError("{0}: interpreters has methods the pipeline does not know: {1} (it knows {2}; the "
                           "blender method runs on \"blender\")".format(path, ", ".join(unknown),
                                                                          ", ".join(sorted(INTERPRETERS))))
    for method, program in interpreters.items():
        if not isinstance(program, str) or not program.strip():
            raise ProjectError("{0}: interpreters.{1} is its program's path".format(path, method))


def NodesListed(root=None):
    """The project's nodes, its first and then those of "nodes", each its id ("" the first), name and folders."""
    found = ProjectSettings(os.path.abspath(root or Root()))
    listed = [{"node": "", "name": "Modelling", "folders": {key: found[key] for key in NODE_FOLDERS}}]
    for node, said in found["nodes"].items():
        seen = NodeSettings(found, node)
        listed.append({"node": node, "name": said.get("name") or node,
                       "folders": {key: seen[key] for key in NODE_FOLDERS}})
    return listed


def MakeNode(node, name, root=None):
    """A new node in the project's modelling.json (made when there is none), and its four folders made: what
    the editor's new Modelling node does (D18). The file keeps its keys in their order."""
    root = os.path.abspath(root or Root())
    if not NODE_ID.match(node or ""):
        raise ProjectError("a node's id is lower-case letters, digits and hyphens, at most 40: not '{0}'".format(node))
    if node in NODE_FOLDERS + ("kit",):
        raise ProjectError("'{0}' is a folder of the project's first modelling: give the node another id".format(node))
    found = ProjectSettings(root)
    if node in found["nodes"]:
        raise ProjectError("the project has a modelling node '{0}' already".format(node))
    path = os.path.join(root, FILE)
    said = {}
    if os.path.isfile(path):
        with open(path, encoding="utf-8") as file:
            said = json.load(file)
    said.setdefault("nodes", {})[node] = {"name": name or node}
    for key in NODE_FOLDERS:
        os.makedirs(PathIn(root, "modelling/{0}/{1}".format(node, key)), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(said, indent=1, ensure_ascii=False) + "\n")
    return NodesListed(root)[-1]


def Kind(kind, root=None):
    """What modelling.json says an object of this kind starts with ({} when nothing)."""
    if kind not in KINDS:
        raise ProjectError("no kind '{0}': the kinds are {1}".format(kind, ", ".join(KINDS)))
    return Settings(root)["kinds"].get(kind, {})


def PathIn(root, relative):
    return os.path.join(root, *relative.replace("\\", "/").split("/"))


def Tool(name):
    """One of the pipeline's own tools, beside it (review-sheet.py, assemble.py)."""
    return os.path.join(HERE, name)


def Interpreter(method, root=None):
    """The program a recipe's method runs its scripts on (combined-modelling.md D10): what modelling.json's
    "interpreters" names, else its environment variable, else the usual place: the pipeline's own Python for a
    field, none for a parametric node, which is refused with how to name one."""
    if method == "blender":
        return Blender(root)
    if method not in INTERPRETERS:
        raise ProjectError("no program runs the method '{0}': those with one are blender, {1}".format(
            method, ", ".join(sorted(INTERPRETERS))))
    said = Settings(root).get("interpreters", {}).get(method)
    if said:
        return said
    if os.environ.get(INTERPRETERS[method]):
        return os.environ[INTERPRETERS[method]]
    if method == "field":
        return sys.executable
    raise ProjectError("no program for the {0} method: modelling.json's \"interpreters\" names it ({{\"{0}\": "
                       "\"<a Python with build123d or OCP>\"}}), or ${1}".format(method, INTERPRETERS[method]))


def Blender(root=None):
    said = Settings(root).get("blender")
    if said:
        return said
    if os.environ.get("BLENDER"):
        return os.environ["BLENDER"]
    if sys.platform == "win32":
        return r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe"
    return "/Applications/Blender.app/Contents/MacOS/Blender"


def MaterialsPath(root=None):
    """The project's material library (modelling.json's "materials") as a full path, "" when it names none."""
    root = os.path.abspath(root or Root())
    said = Settings(root).get("materials")
    return PathIn(root, said) if said else ""
