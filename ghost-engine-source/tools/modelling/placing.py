"""Where a set's part stands.  The standard library alone: the pipeline's Python reads it, and assemble.py in
Blender's.

A place is "at" (metres, in the set's frame: up +Z, its front +Y), "turn" (degrees about x, y and z, in that order;
one number is about up) and "mirror" ("x": stood again, mirrored across the set's middle; "only": the mirrored one alone); a part stands at one,
or at each of a list of them.
"""
import math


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


def Places(where):
    """A place value's places, each {"index", "mirror", "matrix"}: one for each "at", and one more, mirrored, for
    each that says so (the mirrored one alone, where it says "only")."""
    places = []
    for index, place in enumerate(where if isinstance(where, list) else [where]):
        scale = place.get("scale", 1.0)
        if place.get("mirror") != "only":
            places.append({"index": index, "mirror": False,
                           "matrix": Matrix(place["at"], place.get("turn", 0), scale)})
        if place.get("mirror"):
            places.append({"index": index, "mirror": True,
                           "matrix": Matrix(place["at"], place.get("turn", 0), scale, mirror=True)})
    return places


def PlaceOf(matrix):
    """The place that stands a part at a matrix: Matrix() the other way round.  A mirrored matrix is a place whose
    mirrored one stands alone."""
    rows = [list(row) for row in matrix]
    size = (rows[0][0] * (rows[1][1] * rows[2][2] - rows[1][2] * rows[2][1]) -
            rows[0][1] * (rows[1][0] * rows[2][2] - rows[1][2] * rows[2][0]) +
            rows[0][2] * (rows[1][0] * rows[2][1] - rows[1][1] * rows[2][0]))
    place = {}
    if size < 0.0:
        rows[0] = [-value for value in rows[0]]
        place["mirror"] = "only"
    scale = abs(size) ** (1.0 / 3.0)
    turned = [[rows[row][column] / scale for column in range(3)] for row in range(3)]
    across = math.hypot(turned[0][0], turned[1][0])
    if across > 1e-6:
        turn = (math.atan2(turned[2][1], turned[2][2]), math.atan2(-turned[2][0], across),
                math.atan2(turned[1][0], turned[0][0]))
    else:
        turn = (math.atan2(-turned[1][2], turned[1][1]), math.atan2(-turned[2][0], across), 0.0)
    # Adding 0.0 makes a rounded -0.0 a plain 0.0.
    turn = [round(math.degrees(angle), 4) + 0.0 for angle in turn]
    place["at"] = [round(rows[axis][3], 6) + 0.0 for axis in range(3)]
    place["turn"] = turn if turn[0] or turn[1] else turn[2]
    if abs(scale - 1.0) > 1e-6:
        place["scale"] = round(scale, 6)
    return place


def Within(outer, inner):
    """The places, in the outermost set's frame, of a part that stands at `inner` in a set that itself stands at
    `outer` in it: each of the one at each of the other."""
    return [PlaceOf(Product(one["matrix"], other["matrix"])) for one in Places(outer) for other in Places(inner)]
