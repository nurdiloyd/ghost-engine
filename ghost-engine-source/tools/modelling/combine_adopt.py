"""Where a recipe's parts stand in the object's combined .blend, read back (combined-modelling.md D2): run by
combine.py in the headless Blender,

    blender -b --factory-startup --python combine_adopt.py -- <object>.blend <places.json>

The .blend is what session.py saved and a person then moved things in.  Each object that stands for a place
of a `place` node (its "recipe_node", "recipe_place" and "recipe_mirror") is answered with where it stands now: its
place in metres, its turn in degrees about x, y and z, and its scale.  Nothing is written but that answer; the
recipe is combine.py's to change.
"""

import json
import math
import sys

import bpy


def Main():
    blend, answer = sys.argv[sys.argv.index("--") + 1:][:2]
    bpy.ops.wm.open_mainfile(filepath=blend)
    bpy.context.view_layer.update()
    places = []
    for thing in bpy.data.objects:
        if "recipe_node" not in thing or "recipe_place" not in thing:
            continue
        where, turn, scale = thing.matrix_world.decompose()
        angles = turn.to_euler("XYZ")
        stood = list(thing.get("recipe_matrix", []))
        now = [value for row in thing.matrix_world for value in row]
        places.append({"node": thing["recipe_node"], "place": int(thing["recipe_place"]),
                       "moved": len(stood) == 16 and max(abs(one - other) for one, other in zip(stood, now)) > 1e-6,
                       "mirror": bool(thing["recipe_mirror"]), "object": thing.name,
                       "at": [round(value, 6) + 0.0 for value in where],
                       "turn": [round(math.degrees(value), 4) + 0.0 for value in angles],
                       "scale": [round(value, 6) for value in scale]})
    with open(answer, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps({"places": places}, indent=1) + "\n")
    print("read {0} place(s) from {1}".format(len(places), blend), flush=True)


Main()
