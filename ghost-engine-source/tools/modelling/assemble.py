"""A set's model of its parts' models (plan D244, G82 k c), run by Blender in the background, for a node of the
type `assemble` (node_types/assemble.py, combined-modelling.md D37), which a set's build and bake are:

    blender -b --factory-startup --python assemble.py -- --assembly <assembly.json> --part <name> <part.glb> ...
        --out <set.glb> --stats <stats.json> --size LONG DEEP HIGH --budget N

Each part's model is imported as Blender imports the game's glTF (up is +Z), set where the assembly says (a place
as placing.py reads one: its "at" in metres, its "turn" in degrees about up, or about x, y and z in that order, and
"mirror" "x" for a twin stood again mirrored across the set's middle) under an empty of its name, once for each
place a part has (a list of places: the same model stood more than once; a mirrored twin is one more), and the
whole exported as one glTF binary.  A mirrored twin's meshes are made in place, their faces turned back the right
way, so no node of the set's file is mirrored,
each part's paint and maps as they were.  The stats are a build's: triangles, faces, the box and how far its size is
from the set's, and each part's triangles.
"""
import json
import os
import sys

import bpy
from mathutils import Matrix

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import placing  # noqa: E402


def Arguments():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    found = {"parts": []}
    index = 0
    while index < len(argv):
        key = argv[index]
        if key == "--part":
            found["parts"].append((argv[index + 1], argv[index + 2]))
            index += 3
        elif key == "--size":
            found["size"] = [float(value) for value in argv[index + 1:index + 4]]
            index += 4
        else:
            found[key[2:]] = argv[index + 1]
            index += 2
    return found


def Main():
    options = Arguments()
    with open(options["assembly"], encoding="utf-8") as file:
        placed = json.load(file).get("parts", {})
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    per_part = {}
    for name, path in options["parts"]:
        if not placed.get(name):
            raise SystemExit("{0} has no place in the assembly".format(name))
        # A part that stands more than once (a list of places) is its model imported again for each, its empties
        # named name, name#2, ...
        places = placing.Places(placed[name])
        triangles = 0
        for index, place in enumerate(places):
            before = set(bpy.data.objects)
            bpy.ops.import_scene.gltf(filepath=path)
            imported = [thing for thing in bpy.data.objects if thing not in before]
            holder = bpy.data.objects.new(name if index == 0 else "{0}#{1}".format(name, index + 1), None)
            scene.collection.objects.link(holder)
            for thing in imported:
                if thing.parent is None:
                    thing.parent = holder
            if place["mirror"]:
                # The twin's empty stands where the set's middle is, unturned, and its meshes are made where the
                # mirrored place puts them, so no node is mirrored.
                bpy.context.view_layer.update()
                for thing in imported:
                    if thing.type == "MESH":
                        thing.data.transform(Matrix(place["matrix"]) @ thing.matrix_world)
                        thing.data.flip_normals()
                        thing.matrix_world = Matrix.Identity(4)
            else:
                holder.matrix_world = Matrix(place["matrix"])
            for thing in imported:
                if thing.type == "MESH":
                    thing.data.calc_loop_triangles()
                    triangles += len(thing.data.loop_triangles)
        per_part[name] = triangles
    bpy.context.view_layer.update()

    corners = []
    faces = {"quads": 0, "tri_faces": 0, "ngons": 0}
    triangles = 0
    for thing in scene.objects:
        if thing.type != "MESH":
            continue
        mesh = thing.data
        mesh.calc_loop_triangles()
        triangles += len(mesh.loop_triangles)
        for polygon in mesh.polygons:
            count = len(polygon.vertices)
            faces["tri_faces" if count == 3 else "quads" if count == 4 else "ngons"] += 1
        corners += [thing.matrix_world @ vertex.co for vertex in mesh.vertices]
    if not corners:
        raise SystemExit("the parts' models hold no meshes")
    low = [min(corner[axis] for corner in corners) for axis in range(3)]
    high = [max(corner[axis] for corner in corners) for axis in range(3)]
    box = [high[axis] - low[axis] for axis in range(3)]
    size = options.get("size") or box
    stats = {"tris": triangles, "ngons": faces["ngons"], "quads": faces["quads"], "tri_faces": faces["tri_faces"],
             "min": [round(value, 4) for value in low], "max": [round(value, 4) for value in high],
             "box": [round(value, 4) for value in box], "size": [round(value, 4) for value in box],
             "bbox_err_mm": round(max(abs(box[axis] - size[axis]) for axis in range(3)) * 1000, 1),
             "budget": int(options.get("budget", 0)), "parts": per_part, "missing": []}
    os.makedirs(os.path.dirname(options["out"]), exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=options["out"], export_format="GLB", export_apply=True,
                              export_yup=True, export_extras=True)
    with open(options["stats"], "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(stats, indent=1) + "\n")
    print("assembled {0} parts, {1} triangles, box {2} m".format(len(per_part), triangles,
                                                                 " x ".join("{0:.3f}".format(value) for value in box)))


Main()
