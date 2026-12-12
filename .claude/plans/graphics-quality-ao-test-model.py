"""Blender: a plain building to test ambient occlusion on. Metres, Z up here,
exported Y up. Run: blender --background --factory-startup --python this -- out.glb [--colours]

Every part is the wall's one colour (the user's "modelin her bölgesini aynı renk
yapsak, daha iyi anlaşılmaz mı?"): with the roof and the plinth dark and the pipe
a mid grey, as --colours still makes them, the edge between two materials read
like a shadow's or an occlusion's, and its own antialiasing was most of what a
line along a crease measured. In one colour every change of tone in the picture
is the light's."""
import sys

import bpy

arguments = sys.argv[sys.argv.index("--") + 1:]
out_path = arguments[0]
has_colours = "--colours" in arguments
bpy.ops.wm.read_factory_settings(use_empty=True)


def material(name, color, roughness):
    made = bpy.data.materials.new(name)
    made.use_nodes = True
    shader = made.node_tree.nodes["Principled BSDF"]
    shader.inputs["Base Color"].default_value = (color[0], color[1], color[2], 1.0)
    shader.inputs["Roughness"].default_value = roughness
    shader.inputs["Metallic"].default_value = 0.0
    return made


def box(name, centre, size, made):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=centre)
    thing = bpy.context.active_object
    thing.name = name
    thing.scale = size
    thing.data.materials.append(made)
    return thing


wall_material = material("Wall", (0.55, 0.55, 0.57), 0.8)
dark_material = material("Dark", (0.06, 0.07, 0.10), 0.6) if has_colours else wall_material
pipe_material = material("Pipe", (0.35, 0.36, 0.38), 0.5) if has_colours else wall_material

things = []
# The walls: 4 m wide (x), 3 m deep (y), from the plinth's top at 0.3 m to 2.6 m.
things.append(box("Walls", (0.0, 0.0, 1.45), (4.0, 3.0, 2.3), wall_material))
# The plinth: 8 cm proud of the walls all round, 30 cm high.
things.append(box("Plinth", (0.0, 0.0, 0.15), (4.16, 3.16, 0.3), dark_material))
# The roof: a slab 25 cm thick, 30 cm past the walls all round.
things.append(box("Roof", (0.0, 0.0, 2.725), (4.6, 3.6, 0.25), dark_material))
# A box on the front wall (the front is -y here, +z once exported) and a pipe
# down from it, 3 cm off the wall.
things.append(box("Junction", (-0.6, -1.56, 2.0), (0.22, 0.12, 0.3), pipe_material))
bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=0.05, depth=1.55, location=(-0.6, -1.58, 1.075))
pipe = bpy.context.active_object
pipe.name = "Pipe"
pipe.data.materials.append(pipe_material)
for polygon in pipe.data.polygons:
    polygon.use_smooth = len(polygon.vertices) == 4
things.append(pipe)

bpy.ops.object.select_all(action="DESELECT")
for thing in things:
    thing.select_set(True)
bpy.context.view_layer.objects.active = things[0]
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
bpy.ops.object.join()
bpy.context.active_object.name = "AoTest"
bpy.ops.export_scene.gltf(filepath=out_path, export_format="GLB", export_yup=True, export_apply=True,
                          use_selection=True)
print("wrote", out_path)
