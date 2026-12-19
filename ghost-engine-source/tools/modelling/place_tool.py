"""A hand tool's baked model as the game holds it (the pipeline's place step for "kind": "tool", Sands' G88 d).

The model is built and baked in its sheet's frame, at its real size; the game holds a tool one of two ways
(Sands' SandsHeldTool.cpp, Hold), each in a frame of its own, so the step finds the tool's lines from its named
objects (object.json's "hold", the objects its build named) and turns and moves the model into that frame, as
Sands' tools/art/tool-from-parts.py did for Tripo's parts:

- **small** (a spoon, a spatula): lying on the sand where the player aims, or held up in the view. Its grip at the
  origin, the tool pointing down -z (the game's) from the grip to its head, the side that touches the sand down
  (-y). The handle's line runs between the middles of the "handle" objects' points at either end (3 % of them
  each, the line found again from those ends; each place counted once, though the texture's seams split it); its end nearer the "head" objects is the head's. Down is "down"
  when said (an axis of the model as built: a spoon's bowl lies in its handle's line), else the way the head stands
  off that line when it does by more than a twentieth of the handle's length (bristles under a brush), else the
  model's -z (the tool lying as its sheet draws it). The grip is the "grip" objects' middle when named, else 37 %
  of the handle's length in from its far end. "along" (an axis of the model as built, the way from its grip to its
  head) sets the line the tool points along instead of the handle's ends: a spatula whose blade lies at a slant to
  the line from its cap to its edge points along its blade, so the blade lies level in the game's frame.
- **broom** (a push broom, a squeegee): its head standing on the sand, its handle rising back towards the player.
  The head's middle at the origin on the ground (the head's lowest point), the handle's ends rising towards +z,
  turned about up alone, so the ground stays level. "rail" reads a grab rail (two arms and a bar across): its
  socket the middle of the handle's points nearest the head (6 % of their spread in distance from it), its grip
  the middle of the farthest, the bar's two ends. "back" (an axis of the model as built) is the way the handle
  leans back towards the player for one built standing straight up, which the game lays back about a knuckle
  (Sands' squeegee): the model is turned about up so that way runs back, and its handle stays upright. "axle"
  names the objects whose middle is the knuckle's axle, written as the hold.json's "axle", where the game tilts
  the handle back.

It writes <asset>.glb (the object's asset) and <asset>.hold.json beside it: the hold, the head's footprint in
millimetres (halfWidthMillimetres across, halfDepthMillimetres along the view: the Core's brush), the tool's size,
and the game's numbers, in the model's metres and the game's axes (x right, y up, z towards the player): a small
tool's tips (the middle of its head's underside) and sole (its head's middle, half width, half length and how far
its lowest point is under the middle), a broom's socket and grip (the handle's ends, the head's first).

"apart" names the pieces the game moves apart from one another (Sands' shovel, its scoop turned to the way it
goes and its handle to the hands, about a swivel between them): {"scoop": ["scoop"], "handle": ["handle"]} also
writes <asset>-scoop.glb and <asset>-handle.glb beside the whole, each of those objects alone in the same frame,
and the hold.json names them under "apart".

    blender -b --factory-startup --python place_tool.py -- <baked.glb> <assets/models/tool-x.glb> '<"hold">'
"""
import json
import math
import os
import sys

HOLDS = ("small", "broom")
AXES = {"x": (1.0, 0.0, 0.0), "-x": (-1.0, 0.0, 0.0), "y": (0.0, 1.0, 0.0), "-y": (0.0, -1.0, 0.0),
        "z": (0.0, 0.0, 1.0), "-z": (0.0, 0.0, -1.0)}


def Named(objects, names):
    """The mesh objects of these names, as the build named them (an importer's .001 aside)."""
    found = [obj for obj in objects if obj.name in names or obj.name.split(".")[0] in names]
    missing = [name for name in names if not any(obj.name == name or obj.name.split(".")[0] == name
                                                 for obj in found)]
    if missing:
        raise SystemExit("place_tool: no object named {0} in the model (it has {1})".format(
            ", ".join(missing), ", ".join(sorted(obj.name for obj in objects))))
    return found


# Points closer than this are one place: a baked model's vertices are split along its texture's seams, which need
# not fall alike on its two sides, so a mean of them all would lean to the side with more seams and turn a
# symmetric tool aside (the Issue Spatula's handle line, 0.86 mm off its middle at the blade, 0.14 degrees).
SAME_PLACE = 1e-5


def Points(objects):
    """The objects' places, each once, however many vertices share it."""
    from mathutils import Vector
    places = {}
    for obj in objects:
        for vertex in obj.data.vertices:
            key = tuple(round(value / SAME_PLACE) for value in vertex.co)
            places.setdefault(key, Vector(vertex.co))
    return list(places.values())


def Middle(points):
    from mathutils import Vector
    return Vector([(min(p[i] for p in points) + max(p[i] for p in points)) / 2.0 for i in range(3)])


# A handle's ends: the share of its points along it taken at either end (a cap's points, not one of them); a grab
# rail's, by distance from the head, wider so both arms' feet and both of the bar's ends are in it; a small tool's
# grip, without "grip", this share of the handle in from its far end (Sands' tool-from-parts.py, the same numbers).
END_SHARE = 0.03
RAIL_END_SHARE = 0.06
GRIP_SHARE = 0.37


def Mean(points):
    from mathutils import Vector
    return sum(points, Vector((0.0, 0.0, 0.0))) / float(len(points))


def LineEnds(points):
    """A long part's two ends: the middles of its points at either end along its own line, the line found again
    from those ends, so a handle at a slant is read along itself."""
    from mathutils import Vector
    low = [min(point[axis] for point in points) for axis in range(3)]
    high = [max(point[axis] for point in points) for axis in range(3)]
    longest = max(range(3), key=lambda axis: high[axis] - low[axis])
    direction = Vector([1.0 if axis == longest else 0.0 for axis in range(3)])
    ends = None
    for unused in range(4):
        along = [point.dot(direction) for point in points]
        first, last = min(along), max(along)
        band = (last - first) * END_SHARE
        start = Mean([point for point, value in zip(points, along) if value <= first + band])
        end = Mean([point for point, value in zip(points, along) if value >= last - band])
        ends = (start, end)
        direction = (end - start).normalized()
    return ends


def RailEnds(points, head_middle):
    """A grab rail's two ends: the middle of its points nearest the head (its arms' feet), and of those farthest
    from it, the bar's two ends, whose middle is the bar's."""
    distances = [(point - head_middle).length for point in points]
    nearest, farthest = min(distances), max(distances)
    band = (farthest - nearest) * RAIL_END_SHARE
    feet = Mean([point for point, distance in zip(points, distances) if distance <= nearest + band])
    bar = Mean([point for point, distance in zip(points, distances) if distance >= farthest - band])
    return feet, bar


def Game(point):
    """Blender's frame of the glTF (x right, y forward, z up) as the game's (x right, y up, z back), rounded."""
    return [round(point[0], 4), round(point[2], 4), round(-point[1], 4)]


def Place(model, target, hold):
    import bpy
    from mathutils import Matrix, Vector
    way = hold.get("hold")
    if way not in HOLDS:
        raise SystemExit("place_tool: \"hold\" is one of {0}, not {1!r} (a machine's is the game's work)".format(
            ", ".join(HOLDS), way))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    objects = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
    for obj in objects:
        obj.data.transform(obj.matrix_world)
        obj.matrix_world = Matrix.Identity(4)
    head = Named(objects, hold["head"])
    handle = Named(objects, hold["handle"])
    grip_objects = Named(objects, hold["grip"]) if hold.get("grip") else []

    head_points = Points(head)
    handle_points = Points(handle)
    head_middle = Middle(head_points)
    first, second = RailEnds(handle_points, head_middle) if hold.get("rail") else LineEnds(handle_points)
    nearer = (first - head_middle).length < (second - head_middle).length
    head_end, far_end = (first, second) if nearer else (second, first)
    length = (head_end - far_end).length

    if "along" in hold:
        far_end = head_end - Vector(AXES[hold["along"]]) * length
    if way == "broom":
        rising = far_end - head_end
        rising.z = 0.0
        if "back" in hold:
            rising = Vector(AXES[hold["back"]])
            rising.z = 0.0
            if rising.length < 1e-6:
                raise SystemExit("place_tool: \"back\" is up or down; name the axis the handle leans back along")
        elif rising.length < 1e-6:
            raise SystemExit("place_tool: the handle stands straight up; say which way it leans back (\"back\")")
        # Turned about up so the handle runs back, Blender's -y (the game's +z).
        angle = math.atan2(-rising.x, -rising.y)
        turn = Matrix.Rotation(angle, 4, "Z")
        turned_head = [turn @ point for point in head_points]
        middle = Middle(turned_head)
        ground = min(point.z for point in turned_head)
        move = Matrix.Translation((-middle.x, -middle.y, -ground)) @ turn
    else:
        toward_head = (head_end - far_end).normalized()
        aside = head_middle - head_end
        aside -= toward_head * aside.dot(toward_head)
        if "down" not in hold and aside.length > length / 20.0:
            down = aside.normalized()
            said = "the head's side"
        else:
            down = Vector(AXES[hold.get("down", "-z")])
            down -= toward_head * down.dot(toward_head)
            if down.length < 1e-6:
                raise SystemExit("place_tool: \"down\" runs along the handle; name another axis")
            down = down.normalized()
            said = "down " + hold.get("down", "-z")
        right = toward_head.cross(-down)
        # Columns: where the model's axes go is the inverse; rows say the new x, y, z in the model's frame.
        rows = Matrix((right, toward_head, -down)).to_4x4()
        if grip_objects:
            grip = Middle(Points(grip_objects))
        else:
            grip = far_end + (head_end - far_end) * GRIP_SHARE
        move = rows @ Matrix.Translation(-grip)
    for obj in objects:
        obj.data.transform(move)

    head_points = Points(head)
    lowest = min(point.z for point in head_points)
    middle = Middle(head_points)
    width = max(p.x for p in head_points) - min(p.x for p in head_points)
    depth = max(p.y for p in head_points) - min(p.y for p in head_points)
    every = Points(objects)
    placed = {
        "hold": way,
        "halfWidthMillimetres": int(round(width * 500.0)),
        "halfDepthMillimetres": int(round(depth * 500.0)),
        "sizeMetres": [round(max(p[i] for p in every) - min(p[i] for p in every), 4) for i in (0, 2, 1)],
    }
    if way == "broom":
        placed["socket"] = Game(move @ head_end)
        placed["grip"] = Game(move @ far_end)
        if hold.get("axle"):
            placed["axle"] = Game(Middle(Points(Named(objects, hold["axle"]))))
    else:
        placed["found"] = said
        placed["tips"] = Game(Vector((middle.x, middle.y, lowest)))
        placed["sole"] = {"middle": Game(middle), "halfWidth": round(width / 2.0, 4),
                          "halfLength": round(depth / 2.0, 4), "depth": round(middle.z - lowest, 4)}
    os.makedirs(os.path.dirname(target), exist_ok=True)
    bpy.ops.object.select_all(action="DESELECT")
    for obj in objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]
    bpy.ops.export_scene.gltf(filepath=target, export_format="GLB", use_selection=True, export_apply=True,
                              export_yup=True, export_image_format="AUTO", export_materials="EXPORT",
                              export_texcoords=True, export_normals=True, export_tangents=True,
                              export_extras=True)
    for piece, names in sorted(hold.get("apart", {}).items()):
        bpy.ops.object.select_all(action="DESELECT")
        alone = Named(objects, names)
        for obj in alone:
            obj.select_set(True)
        bpy.context.view_layer.objects.active = alone[0]
        path = "{0}-{1}.glb".format(os.path.splitext(target)[0], piece)
        bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_apply=True,
                                  export_yup=True, export_image_format="AUTO", export_materials="EXPORT",
                                  export_texcoords=True, export_normals=True, export_tangents=True,
                              export_extras=True)
        placed.setdefault("apart", {})[piece] = os.path.basename(path)
    with open(os.path.splitext(target)[0] + ".hold.json", "w", encoding="utf-8", newline="\n") as file:
        json.dump(placed, file, indent=2)
        file.write("\n")
    return placed


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:]
    answer = Place(os.path.abspath(arguments[0]), os.path.abspath(arguments[1]), json.loads(arguments[2]))
    print("PLACED " + json.dumps(answer), flush=True)
