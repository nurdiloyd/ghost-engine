"""Where a set's part stands.  The standard library alone: the pipeline's Python reads it, and assemble.py in
Blender's.

A place is "at" (metres, in the set's frame: up +Z, its front +Y), "turn" (degrees about x, y and z, in that order;
one number is about up) and "mirror" ("x": stood again, mirrored across the set's middle); a part stands at one, or
at each of a list of them.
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
