"""A set's parts against one another where its assembly puts them (Sands' Sand Officer, 2026-12-10).

The measure compares outlines, and a part sunk into another lies inside the outline: the Sand Officer's vest, put
on a body modelled to the vest's own outline, went 52 mm into its chest, and every step passed.  Here, in Blender,
the set's checked model is read part by part (each part's meshes under the empty of its name, as assemble.py puts
them), and each pair of parts is measured: how much of each lies inside the other and how deep, and how near the
two come.  Every pair is told; the pairs object.json's "fit" names are judged:

    "fit": {"pairs": [{"parts": ["sand_officer_vest", "sand_officer_body"], "inside_mm": 2},
                      {"parts": ["sand_officer_head", "sand_officer_body"], "gap_mm": [20, 50]}]}

inside_mm is the deepest the first part may go into the second; gap_mm the nearest the two may come, at least
and at most (a head that floats over its body), less than nothing where one goes into the other (eyes set into a
head: [-30, 2]).  A pair named nowhere is not judged: a campus's forecourt runs under its wings, hidden by their
walls.  A point is inside a part when most rays from it, along the axes and to the cube's corners, first meet one
of the part's faces from behind; the nearest face's side alone reads a point far behind an open shell (an eye's
disc) as deep inside it.

    blender -b --factory-startup --python fit.py -- set.glb answer.json '<object.json's "fit">'
"""
import json
import sys


def Parts(objects):
    """Each part's meshes: those under the empty assemble.py named for it (a part stood twice, "name#2", is a
    part of its own here)."""
    found = {}
    for obj in objects:
        if obj.type != "MESH":
            continue
        top = obj
        while top.parent is not None:
            top = top.parent
        found.setdefault(top.name, []).append(obj)
    return found


def Check(model, settings):
    import bpy
    from mathutils import Vector
    from mathutils.bvhtree import BVHTree

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    depsgraph = bpy.context.evaluated_depsgraph_get()
    points, trees = {}, {}
    for name, meshes in Parts(bpy.context.scene.objects).items():
        vertices, polygons = [], []
        for obj in meshes:
            mesh = obj.evaluated_get(depsgraph).to_mesh()
            start = len(vertices)
            vertices += [obj.matrix_world @ vertex.co for vertex in mesh.vertices]
            polygons += [[start + index for index in polygon.vertices] for polygon in mesh.polygons]
            obj.evaluated_get(depsgraph).to_mesh_clear()
        points[name] = vertices
        trees[name] = BVHTree.FromPolygons(vertices, polygons)

    rays = [Vector(direction).normalized() for direction in
            [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)] +
            [(x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)]]
    boxes = {name: (Vector([min(point[axis] for point in found) for axis in range(3)]),
                    Vector([max(point[axis] for point in found) for axis in range(3)]))
             for name, found in points.items()}

    def Inside(tree, point):
        """Most rays from the point meet the part from behind first (a miss is a vote for outside)."""
        behind = 0
        for ray in rays:
            location, normal, _, _ = tree.ray_cast(point + ray * 1e-5, ray)
            if location is not None and normal.dot(ray) > 0:
                behind += 1
        return behind * 2 > len(rays)

    def Off(first, second):
        """Each of first's points from second's skin, in metres, less than nothing inside it.  Only a point within
        second's box can be inside it."""
        low, high = boxes[second]
        found = []
        for point in points[first]:
            location, normal, _, distance = trees[second].find_nearest(point)
            if location is None:
                continue
            within = all(low[axis] <= point[axis] <= high[axis] for axis in range(3))
            found.append(-distance if within and Inside(trees[second], point) else distance)
        return found

    pairs = []
    names = sorted(points)
    for index, first in enumerate(names):
        for second in names[index + 1:]:
            one, other = Off(first, second), Off(second, first)
            if not one or not other:
                continue
            pairs.append({"parts": [first, second],
                          "inside_share": [round(sum(1 for value in one if value < 0) / len(one), 4),
                                           round(sum(1 for value in other if value < 0) / len(other), 4)],
                          "deepest_mm": [round(max(0.0, -min(one)) * 1000, 1), round(max(0.0, -min(other)) * 1000, 1)],
                          "nearest_mm": round(min(min(one), min(other)) * 1000, 1)})
    return {"pairs": pairs, "problems": Judge(pairs, settings)}


def Judge(pairs, settings):
    """The problems of the pairs settings' "pairs" name: a part deeper into the other than its inside_mm, or two
    nearer or farther apart than their gap_mm."""
    problems = []
    for rule in settings.get("pairs", []):
        wanted = rule["parts"]
        for pair in pairs:
            bases = [name.split("#")[0] for name in pair["parts"]]
            if sorted(bases) != sorted(wanted):
                continue
            # Which of the pair is the rule's first part (the one that may not go in).
            which = 0 if bases[0] == wanted[0] else 1
            label = "{0} and {1}".format(*pair["parts"])
            if "inside_mm" in rule and pair["deepest_mm"][which] > rule["inside_mm"]:
                problems.append("{0} goes {1} mm into {2}, over {3} mm ({4:.1%} of it)".format(
                    pair["parts"][which], pair["deepest_mm"][which], pair["parts"][1 - which], rule["inside_mm"],
                    pair["inside_share"][which]))
            if "gap_mm" in rule:
                low, high = rule["gap_mm"]
                if pair["nearest_mm"] < low or pair["nearest_mm"] > high:
                    problems.append("{0} come {1} mm apart at the nearest, not {2} to {3} mm".format(
                        label, pair["nearest_mm"], low, high))
        if not any(sorted(name.split("#")[0] for name in pair["parts"]) == sorted(wanted) for pair in pairs):
            problems.append("no parts {0} and {1} in the set to fit".format(*wanted))
    return problems


def Main():
    argv = sys.argv[sys.argv.index("--") + 1:]
    model, answer = argv[0], argv[1]
    settings = json.loads(argv[2]) if len(argv) > 2 else {}
    found = Check(model, settings)
    with open(answer, "w", encoding="utf-8", newline="\n") as file:
        json.dump(found, file, indent=1)
    for pair in found["pairs"]:
        print("{0} / {1}: inside {2}, deepest {3} mm, nearest {4} mm".format(
            pair["parts"][0], pair["parts"][1], pair["inside_share"], pair["deepest_mm"], pair["nearest_mm"]))
    for problem in found["problems"]:
        print("problem: " + problem)


if __name__ == "__main__":
    Main()
