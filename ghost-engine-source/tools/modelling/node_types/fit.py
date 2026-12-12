"""The type `fit` (combined-modelling.md, "One frame"): where a mesh another tool made stands in the object's frame.

A reference (Tripo's, Meshy's) comes at a size and a turn of its own.  It is made the object's height, its box's
middle put over the object's middle and its foot on the ground, and turned by the quarter about the upright that
lays it nearest `onto`'s skin: which way it faces, and nothing finer.  The answer is that place ("scale", "turn",
"at"), for a `place` to stand the reference at; told with it, each quarter's mean distance and how far the
reference then lies from `onto` (the median, nine in ten, the most).
"""
import math

import numpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

TRIED, TOLD = 4000, 20000        # points of the reference measured to choose the quarter, and to tell the fit


def Build(node, kit):
    points, triangles, _ = kit.GeometryOf(node.inputs["reference"])
    if not len(triangles):
        kit.Refuse("{0}'s reference holds no triangles".format(node.id))
    onto, faces, _ = kit.GeometryOf(node.inputs["onto"])
    tree = BVHTree.FromPolygons(onto.tolist(), faces.tolist())

    low, high = points.min(axis=0), points.max(axis=0)
    scale = float(node.size[2]) / float(high[2] - low[2])
    chosen = numpy.random.default_rng(7).permutation(len(points))[:TOLD]
    sample = points[chosen] * scale

    def Turned(quarter, of):
        angle = quarter * math.pi / 2.0
        return numpy.stack([of[:, 0] * math.cos(angle) - of[:, 1] * math.sin(angle),
                            of[:, 0] * math.sin(angle) + of[:, 1] * math.cos(angle), of[:, 2]], axis=1)

    def Placed(quarter, of):
        """The points turned by quarters about the upright, their box's middle over the origin, its foot on it."""
        corners = Turned(quarter, points * scale)
        shift = numpy.array([-(corners[:, 0].min() + corners[:, 0].max()) / 2.0,
                             -(corners[:, 1].min() + corners[:, 1].max()) / 2.0, -corners[:, 2].min()])
        return Turned(quarter, of) + shift, shift

    def Off(placed):
        return numpy.array([tree.find_nearest(Vector(point))[3] for point in placed])

    tried = {quarter: float(Off(Placed(quarter, sample[:TRIED])[0]).mean()) for quarter in range(4)}
    quarter = min(tried, key=tried.get)
    placed, shift = Placed(quarter, sample)
    off = numpy.sort(Off(placed))
    node.Value("out", {"at": [round(float(value), 6) for value in shift], "turn": quarter * 90,
                       "scale": round(scale, 6)})
    node.Tell(quarters_mean_mm={str(key * 90): round(1000.0 * value, 2) for key, value in tried.items()},
              off_mm={"median": round(1000.0 * float(off[len(off) // 2]), 2),
                      "nine_in_ten": round(1000.0 * float(off[int(len(off) * 0.9)]), 2),
                      "most": round(1000.0 * float(off[-1]), 2)},
              reference_triangles=int(len(triangles)))
