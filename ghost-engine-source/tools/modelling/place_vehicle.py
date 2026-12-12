"""A vehicle's baked model as the game's rig takes it (the pipeline's place step for "kind": "vehicle", G85 c).

The game draws a vehicle of parts, each a model of its own (src/SandsVehicles.cpp: ModelPath): its body at the
vehicle's middle, one wheel at its middle (its hub on its left, -x, turned round for the right ones), its broom (a
nozzle) about the ground under the Core's brush, its steering wheel about its hub, and its glass.  The pipeline
bakes one model whose parts share one texture set, and the engine keys a model's images by the model: each part
carrying the whole set would load it four times.  So the body keeps the set, and each small part has its own
maps baked from it: its UV islands packed alone into a map of its own size (as they were, not turned, so its
normal map's tangents hold), the colour, normal and ORM read through the old islands and written through the new.

Every part is moved back by the difference between where the Core sweeps and where the nozzle is drawn, so the
nozzle stands over the swept strip.  The rig's numbers, moved the same, are written beside the parts
(vehicle-<model>.rig.json), for the game's VehicleRig, steering wheel and driver's seat.

    blender -b --factory-startup --python place_vehicle.py -- <baked.glb> <assets/models> '<object.json "rig">'
"""
import json
import math
import os
import sys


def Select(obj):
    import bpy
    bpy.ops.object.select_all(action="DESELECT")
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj


def Images(material):
    """The material's image nodes by what they carry: color, normal, orm."""
    found = {}
    for node in material.node_tree.nodes:
        if node.type != "TEX_IMAGE" or node.image is None:
            continue
        name = node.image.name.lower()
        kind = "normal" if "normal" in name else "orm" if "orm" in name else "color"
        found.setdefault(kind, []).append(node)
    return found


def Rebake(obj, size, label):
    """The part's own maps: its islands packed alone into a size x size map, its colour, normal and ORM baked from
    the shared set through its old islands."""
    import bpy
    mesh = obj.data
    old = mesh.uv_layers.active
    old_name = old.name
    new = mesh.uv_layers.new(name="own")
    mesh.uv_layers.active = new
    Select(obj)
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.select_all(action="SELECT")
    bpy.ops.uv.pack_islands(rotate=False, margin=4.0 / size)
    bpy.ops.object.mode_set(mode="OBJECT")

    material = obj.material_slots[0].material.copy()
    obj.material_slots[0].material = material
    by_kind = Images(material)
    nodes, links = material.node_tree.nodes, material.node_tree.links
    output = next(node for node in nodes if node.type == "OUTPUT_MATERIAL" and node.is_active_output)
    surface = output.inputs["Surface"].links[0].from_socket if output.inputs["Surface"].links else None
    uv_old = nodes.new("ShaderNodeUVMap")
    uv_old.uv_map = old_name
    emission = nodes.new("ShaderNodeEmission")
    target = nodes.new("ShaderNodeTexImage")
    made = {}
    for kind, image_nodes in by_kind.items():
        source = image_nodes[0].image
        image = bpy.data.images.new("{0}_{1}".format(label, kind), size, size, alpha=False)
        image.colorspace_settings.name = source.colorspace_settings.name
        reader = nodes.new("ShaderNodeTexImage")
        reader.image = source
        reader.interpolation = "Cubic"
        links.new(uv_old.outputs["UV"], reader.inputs["Vector"])
        links.new(reader.outputs["Color"], emission.inputs["Color"])
        links.new(emission.outputs["Emission"], output.inputs["Surface"])
        target.image = image
        for node in nodes:
            node.select = False
        target.select = True
        nodes.active = target
        bpy.ops.object.bake(type="EMIT", margin=8, use_clear=True)
        nodes.remove(reader)
        image.pack()
        made[kind] = image
    # The material again as it was, its images the part's own, read through its own islands.
    if surface is not None:
        links.new(surface, output.inputs["Surface"])
    for node in (uv_old, emission, target):
        nodes.remove(node)
    for kind, image_nodes in by_kind.items():
        for node in image_nodes:
            node.image = made[kind]
    mesh.uv_layers.remove(mesh.uv_layers[old_name])
    mesh.uv_layers["own"].active_render = True
    mesh.uv_layers["own"].name = old_name
    return made


def Export(obj, path):
    import bpy
    Select(obj)
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_apply=True,
                              export_yup=True, export_image_format="AUTO", export_materials="EXPORT",
                              export_texcoords=True, export_normals=True, export_tangents=True)


def Place(model, folder, rig):
    import bpy
    from mathutils import Matrix, Vector
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 1
    bpy.ops.import_scene.gltf(filepath=model)
    parts = {obj.name: obj for obj in scene.objects if obj.type == "MESH"}
    for obj in parts.values():
        # Each part's mesh in the model's frame, no transform left on the object.
        obj.data.transform(obj.matrix_world)
        obj.matrix_world = Matrix.Identity(4)
    # Blender's frame of the glTF: x right, y forward (the game's -z), z up.  Back by the nozzle's difference from
    # the Core's brush.
    back = rig["broomZ"] - rig["nozzleZ"]
    move = Matrix.Translation((0.0, -back, 0.0))
    for obj in parts.values():
        obj.data.transform(move)
    model_name = rig["model"]
    os.makedirs(folder, exist_ok=True)
    written = {}

    def Out(part):
        path = os.path.join(folder, "vehicle-{0}-{1}.glb".format(model_name, part))
        written[part] = os.path.basename(path)
        return path

    # The wheel at its middle.
    wheel = parts[rig["wheel"]]
    points = [vertex.co for vertex in wheel.data.vertices]
    middle = Vector([(min(p[i] for p in points) + max(p[i] for p in points)) / 2 for i in range(3)])
    wheel.data.transform(Matrix.Translation(-middle))
    # The nozzle about the ground under the brush; the steering wheel about its hub.
    nozzle = parts["nozzle"]
    nozzle.data.transform(Matrix.Translation((0.0, -(-rig["broomZ"]), 0.0)))
    steering = parts["steering"]
    hub = rig["steeringMiddle"]
    steering.data.transform(Matrix.Translation((-hub[0], -(-(hub[2] + back)), -hub[1])))
    report = {"back": round(back, 4), "wheelMiddle": [round(value, 4) for value in middle]}
    for part, obj in (("wheel", wheel), ("broom", nozzle), ("steering", steering)):
        size = rig["maps"]["nozzle" if part == "broom" else part]
        Rebake(obj, size, "{0}-{1}".format(model_name, part))
        Export(obj, Out(part))
    Export(parts["body"], Out("body"))
    if "glass" in parts:
        Export(parts["glass"], Out("glass"))
    # The rig moved as the parts were.
    placed = {
        "wheelRadius": rig["wheelRadius"], "wheelWidth": rig["wheelWidth"], "wheelX": rig["wheelX"],
        "axlesZ": [round(z + back, 4) for z in rig["axlesZ"]], "broomZ": rig["broomZ"], "broomHeight": 0.0,
        "broomWidth": rig["nozzleWidth"], "broomDepth": rig["nozzleDepth"], "hubOnLeft": rig["hubOnLeft"],
        "steeringMiddle": [hub[0], hub[1], round(hub[2] + back, 4)], "steeringColumn": rig["steeringColumn"],
        "steeringRadius": rig["steeringRadius"], "seatTop": rig["seatTop"],
        "seatZ": [round(z + back, 4) for z in rig["seatZ"]], "seatBackFront": round(rig["seatBackFront"] + back, 4),
        "floorTop": rig["floorTop"], "roofUnder": rig["roofUnder"], "back": round(back, 4),
        "wheelWhereMeasured": report["wheelMiddle"],
    }
    with open(os.path.join(folder, "vehicle-{0}.rig.json".format(model_name)), "w", encoding="utf-8",
              newline="\n") as file:
        json.dump(placed, file, indent=2)
        file.write("\n")
    return {"files": written, "rig": placed}


if __name__ == "__main__":
    arguments = sys.argv[sys.argv.index("--") + 1:]
    answer = Place(os.path.abspath(arguments[0]), os.path.abspath(arguments[1]), json.loads(arguments[2]))
    print("PLACED " + json.dumps(answer), flush=True)
