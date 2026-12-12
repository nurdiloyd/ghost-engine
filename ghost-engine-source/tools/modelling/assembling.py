"""The rules of an `assemble` node without Blender (combined-modelling.md, "A set's build"): which name each
mesh is placed by, and where.  The standard library alone; node_types/assemble.py reads it, and a test."""


def Assembled(names, wired, placed, count):
    """A set's parts as an `assemble` stands them (combined-modelling.md, "A set's build"): the name each of its
    `count` meshes is placed by, and each name's place or places.  names is what the node was given, or None:
    then each mesh is the part its wire comes from (wired: a mesh's {"node", "output"} and, of a part, "part").
    placed is the assembly: a part's name to its place, or to a list of them; assembly.json's own {"parts": ...}
    is read too.  A fault is a ValueError, in a sentence."""
    if names is None:
        names = []
        for index in range(count):
            wire = wired[index] if index < len(wired) else {}
            if not wire.get("part"):
                raise ValueError("mesh {0} of \"parts\" is wired from {1}, which is no part: \"names\" says the name "
                                 "each mesh is placed by".format(index + 1, wire.get("node", "a node")))
            names.append(wire["part"])
    elif not isinstance(names, list) or len(names) != count or not all(isinstance(name, str) for name in names):
        raise ValueError("\"names\" is a list of {0} name{1}, one for each mesh wired into \"parts\"".format(
            count, "" if count == 1 else "s"))
    doubled = sorted(name for name in set(names) if names.count(name) > 1)
    if doubled:
        raise ValueError("two meshes are placed by one name ({0}): a part that stands more than once has a list of "
                         "places".format(", ".join(doubled)))
    if isinstance(placed, dict) and isinstance(placed.get("parts"), dict):
        placed = placed["parts"]
    if not isinstance(placed, dict):
        raise ValueError("\"places\" is a part's name to its place, or its places: assembly.json's")
    lacking = [name for name in names if not placed.get(name)]
    if lacking:
        raise ValueError("{0} {1} no place in the assembly".format(", ".join(lacking),
                                                                   "has" if len(lacking) == 1 else "have"))
    return names, {name: placed[name] for name in names}
