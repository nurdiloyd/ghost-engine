"""A vehicle's wheels against the rest of it, at rest and steered (plan G85 b).

The measure compares outlines, and a wheel sunk into the body lies inside the outline: the Sand Kart's first
build had its front tyres 2 cm into the cab's wheel housings and through the lower front at rest, and steered
they cut the frame and the floor, and every step passed.  Here, in Blender, each wheel part of the exported
model (a part named wheel_*) is tried against every other part but the glass and the other wheels: at rest, and
the steered ones (object.json's "wheels": {"steered": [...]}, by default those named wheel_f*) turned about the
vertical through their middle to each angle up to the lock ("lock_degrees": the inner wheel's at the game's
tightest turn, atan(wheelbase / (radius - track / 2)); 45 by default), both ways.  A wheel's faces crossing
another part's at any angle is a problem, and the build step fails on it.

    blender -b --factory-startup --python clearance.py -- model.glb answer.json '{"lock_degrees": 43}'
"""
import json
import math
import sys

STEPS = 6             # angles tried each way up to the lock


def Check(model, settings):
    import bpy
    from mathutils import Matrix, Vector
    from mathutils.bvhtree import BVHTree

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    parts = {obj.name: obj for obj in bpy.context.scene.objects if obj.type == "MESH"}

    def Tree(obj, matrix=None):
        vertices = [obj.matrix_world @ vertex.co for vertex in obj.data.vertices]
        if matrix is not None:
            vertices = [matrix @ vertex for vertex in vertices]
        return BVHTree.FromPolygons(vertices, [polygon.vertices[:] for polygon in obj.data.polygons]), vertices

    wheels = sorted(name for name in parts if name.startswith("wheel"))
    steered = settings.get("steered") or [name for name in wheels if name.startswith("wheel_f")]
    lock = float(settings.get("lock_degrees", 45.0))
    others = {name: Tree(obj)[0] for name, obj in parts.items()
              if not name.startswith("wheel") and "glass" not in name}
    answer = {"wheels": wheels, "steered": steered, "lock_degrees": lock, "crossings": {}, "problems": []}
    if not wheels:
        answer["problems"].append("no wheel parts (wheel_*) in the model")
        return answer
    for name in wheels:
        _, vertices = Tree(parts[name])
        middle = sum(vertices, Vector()) / len(vertices)
        angles = [0.0]
        if name in steered:
            angles += [sign * lock * step / STEPS for step in range(1, STEPS + 1) for sign in (-1, 1)]
        crossings = {}
        for angle in angles:
            turn = (Matrix.Translation(middle) @ Matrix.Rotation(math.radians(angle), 4, "Z")
                    @ Matrix.Translation(-middle))
            tree, _ = Tree(parts[name], turn)
            for other, other_tree in others.items():
                count = len(tree.overlap(other_tree))
                if count:
                    crossings.setdefault(other, {})[str(round(angle, 1))] = count
        answer["crossings"][name] = crossings
        for other, by_angle in crossings.items():
            worst = max(by_angle.items(), key=lambda item: item[1])
            answer["problems"].append("{0} crosses {1} (at {2}: {3} face pairs; at {4} angles of {5})".format(
                name, other, worst[0] + " degrees", worst[1], len(by_angle), len(angles)))
    return answer


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:]
    found = Check(arguments[0], json.loads(arguments[2]) if len(arguments) > 2 else {})
    with open(arguments[1], "w", encoding="utf-8", newline="\n") as file:
        json.dump(found, file, indent=1)
