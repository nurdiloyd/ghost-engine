"""Where a mesh stands and whether it may be used (combined-modelling.md, "One frame").  The standard library
alone: combine.py reads it in the pipeline's Python and session.py in Blender's.

A mesh is made about an origin of its own (D7) and stood in the object's frame by a place: "at" (metres, in the
object's frame), "turn" (degrees about x, y and z, in that order; one number is about up), "scale" (a
reference's alone: a mesh another tool made comes at a size of its own) and "mirror" ("x": stood again, mirrored
across the object's middle).  A place value is one such, or a list of them.

The object's frame is its sheet's: metres, up +Z, its front +Y, its box's middle over the origin and its lowest
point on it.
"""
import math

FAR_LARGER = 20.0                       # a mesh this many times the object's longest side is not this object's
SMALLEST = 1.0e-4                       # metres: a mesh smaller than this across was made at another unit
MARGIN = 0.05                           # of the object's longest side: how far outside its size the model may be
PLACE_KEYS = ("at", "turn", "scale", "mirror")


def Product(one, other):
    return [[sum(one[row][index] * other[index][column] for index in range(4)) for column in range(4)]
            for row in range(4)]


def Matrix(at, turn=0, scale=1.0, mirror=False):
    """A place as a matrix of four rows: the part scaled, turned about x, then y, then z, moved to `at`, and,
    mirrored, all of that seen in the mirror across the object's middle (x = 0)."""
    angles = [math.radians(float(value)) for value in (turn if isinstance(turn, (list, tuple)) else (0.0, 0.0, turn))]
    matrix = [[float(scale) if row == column and row < 3 else float(row == column) for column in range(4)]
              for row in range(4)]
    for axis, angle in enumerate(angles):
        one, other = (axis + 1) % 3, (axis + 2) % 3
        about = [[float(row == column) for column in range(4)] for row in range(4)]
        about[one][one], about[one][other] = math.cos(angle), -math.sin(angle)
        about[other][one], about[other][other] = math.sin(angle), math.cos(angle)
        matrix = Product(about, matrix)
    for axis in range(3):
        matrix[axis][3] = float(at[axis])
    if mirror:
        across = [[float(row == column) for column in range(4)] for row in range(4)]
        across[0][0] = -1.0
        matrix = Product(across, matrix)
    return matrix


def Where(values):
    """The place a `where` node answers from what it is set: its own "at", "turn", "scale" and "mirror", or
    "places", a list of such.  Refuses, as a ValueError, the two said together and neither said."""
    if values.get("places") is not None:
        beside = [key for key in PLACE_KEYS if values.get(key) is not None]
        if beside:
            raise ValueError("\"{0}\" stands beside \"places\": where a mesh stands is said one way".format(beside[0]))
        return values["places"]
    if values.get("at") is None:
        raise ValueError("\"at\" is neither wired nor set, and \"places\" is not: where does it stand?")
    return {key: values[key] for key in PLACE_KEYS if values.get(key) is not None}


def Places(where):
    """A place value's places, each {"index", "mirror", "matrix"}: one for each "at", and one more, mirrored, for
    each that says so."""
    places = []
    for index, place in enumerate(where if isinstance(where, list) else [where]):
        scale = place.get("scale", 1.0)
        places.append({"index": index, "mirror": False,
                       "matrix": Matrix(place["at"], place.get("turn", 0), scale)})
        if place.get("mirror"):
            places.append({"index": index, "mirror": True,
                           "matrix": Matrix(place["at"], place.get("turn", 0), scale, mirror=True)})
    return places


def PlacedBox(low, high, matrix):
    """The box that holds a part's own box once it stands at a place: its lowest and highest corner."""
    corners = [[matrix[row][0] * x + matrix[row][1] * y + matrix[row][2] * z + matrix[row][3] for row in range(3)]
               for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])]
    return [min(corner[axis] for corner in corners) for axis in range(3)], \
        [max(corner[axis] for corner in corners) for axis in range(3)]


def Unfit(what, facts, size):
    """Why a mesh as measured cannot be this object's, in a sentence, or None: it holds no triangles, or is far
    larger than the object (made in millimetres) or too small to be anything."""
    if not facts or not facts.get("triangles"):
        return "{0} holds no triangles".format(what)
    across, longest = max(facts["size"]), max(size)
    if across > longest * FAR_LARGER:
        return "{0} is {1:.4g} m across where the object is {2:g} m: {3}".format(
            what, across, longest, "made in millimetres, where a mesh is made in metres?"
            if across > longest * 200.0 else "it is not this object's size")
    if across < SMALLEST:
        return "{0} is {1:.3g} mm across: made a thousand times too small? A mesh is made in metres".format(
            what, across * 1000.0)
    return None


def NotClosed(what, facts, why):
    """Why an open mesh cannot stand where a closed one is asked, or None."""
    if facts.get("closed"):
        return None
    return "{0} is not one closed skin ({1} open edge{2}, {3} that more than two faces share): {4}".format(
        what, facts.get("open_edges", 0), "" if facts.get("open_edges") == 1 else "s", facts.get("shared_edges", 0),
        why)


def Apart(one, other):
    """How far two meshes' boxes stand apart, in metres: over 0, they do not meet."""
    return max(max(one["min"][axis] - other["max"][axis], other["min"][axis] - one["max"][axis]) for axis in range(3))


def Outside(facts, size):
    """Why a model as measured is not the object's size, or None: how far its box stands outside the size the
    object says, when that is more than the margin."""
    longest = max(size)
    edge = [(-0.5 * size[0], 0.5 * size[0]), (-0.5 * size[1], 0.5 * size[1]), (0.0, size[2])]
    outside = max(max(edge[axis][0] - facts["min"][axis], facts["max"][axis] - edge[axis][1]) for axis in range(3))
    if outside <= MARGIN * longest:
        return None
    return "stands {0:.1f} mm outside the object's size ({1}), more than the {2:.1f} mm it may".format(
        outside * 1000.0, " x ".join("{0:g}".format(value) for value in size), MARGIN * longest * 1000.0)
