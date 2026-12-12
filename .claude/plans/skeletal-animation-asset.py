# The skeletal-animation plan's test asset (skeletal-animation.md M6), made in
# Blender with nothing downloaded: a cylinder 2 m tall and 0.15 m round, two
# bones up its middle ("Lower" then "Upper"), weighted to them by Blender's
# automatic weights, and two clips, each pushed to the armature's NLA so the
# glTF exporter writes both:
#
#   "bend"  2 s: Lower leans 45 degrees about X and Upper 90 more at 1 s,
#           back upright at 2 s.
#   "sway"  2 s: Lower leans 30 degrees about its own Z (to the side, where
#           "bend" leans forward) at 1 s, back at 2 s.
#
# It writes the .glb, and beside it a .json of where Blender puts each bone's
# head and tail in the world at the times the plan checks (glTF's axes: +Y
# up, Blender's -Y is glTF's +Z), which the engine's read_joint is compared
# against.
#
# Run headless:
#   blender --background --factory-startup --python skeletal-animation-asset.py -- <out.glb>
#
# With `--stress` after the path it writes a character's weight instead, to
# price posing and skinning: the cylinder in 400 rings of 64 (25,600 quads,
# as a Tripo model of 25,000 faces), up a chain of 50 bones ("Bone00" to
# "Bone49"), each leaning 1.8 degrees about X at 1 s in its one clip,
# "bend", and no .json.
#
# With `--arm` it writes an arm for the inverse-kinematics plan's checks
# (inverse-kinematics.md M4) instead: three bones in a line along +X at
# 1.5 m up, "Upper" 0.30 m, "Fore" 0.25 m and "Hand" 0.08 m, each the next's
# parent, in a tube of 0.04 m weighted to them, and one clip, "swing", in
# which Upper turns 20 degrees and Fore 40 about Blender's Z by 1 s and
# back by 2 s; beside it a .json of each bone's head at rest.

import bpy
import json
import math
import sys

from mathutils import Quaternion


FRAMES_PER_SECOND = 24
RINGS = 21
AROUND = 16
RADIUS = 0.15
HEIGHT = 2.0


def make_cylinder(rings=RINGS, around=AROUND):
    vertices = []
    faces = []
    for ring in range(rings):
        z = HEIGHT * ring / (rings - 1)
        for step in range(around):
            angle = 2.0 * math.pi * step / around
            vertices.append((RADIUS * math.cos(angle), RADIUS * math.sin(angle), z))
    for ring in range(rings - 1):
        for step in range(around):
            a = ring * around + step
            b = ring * around + (step + 1) % around
            faces.append((a, b, b + around, a + around))
    faces.append(tuple(reversed(range(around))))
    faces.append(tuple(range((rings - 1) * around, rings * around)))

    mesh = bpy.data.meshes.new("Cylinder")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    for polygon in mesh.polygons:
        polygon.use_smooth = True
    material = bpy.data.materials.new("Paint")
    material.use_nodes = True
    principled = material.node_tree.nodes.get("Principled BSDF")
    principled.inputs["Base Color"].default_value = (0.8, 0.25, 0.1, 1.0)
    principled.inputs["Roughness"].default_value = 0.6
    mesh.materials.append(material)
    cylinder = bpy.data.objects.new("Cylinder", mesh)
    bpy.context.scene.collection.objects.link(cylinder)
    return cylinder


def make_rig():
    data = bpy.data.armatures.new("Rig")
    rig = bpy.data.objects.new("Rig", data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    lower = data.edit_bones.new("Lower")
    lower.head = (0.0, 0.0, 0.0)
    lower.tail = (0.0, 0.0, 1.0)
    upper = data.edit_bones.new("Upper")
    upper.head = (0.0, 0.0, 1.0)
    upper.tail = (0.0, 0.0, 2.0)
    upper.parent = lower
    upper.use_connect = True
    bpy.ops.object.mode_set(mode="OBJECT")
    return rig


def make_chain(count):
    data = bpy.data.armatures.new("Rig")
    rig = bpy.data.objects.new("Rig", data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    parent = None
    for index in range(count):
        bone = data.edit_bones.new("Bone%02d" % index)
        bone.head = (0.0, 0.0, HEIGHT * index / count)
        bone.tail = (0.0, 0.0, HEIGHT * (index + 1) / count)
        if parent is not None:
            bone.parent = parent
            bone.use_connect = True
        parent = bone
    bpy.ops.object.mode_set(mode="OBJECT")
    return rig


def make_stress(out_path):
    count = 50
    cylinder = make_cylinder(rings=401, around=64)
    rig = make_chain(count)
    bpy.ops.object.select_all(action="DESELECT")
    cylinder.select_set(True)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.parent_set(type="ARMATURE_AUTO")
    x_axis = (1.0, 0.0, 0.0)
    keys = []
    for index in range(count):
        name = "Bone%02d" % index
        keys += [(name, 1, x_axis, 0.0), (name, 25, x_axis, 1.8), (name, 49, x_axis, 0.0)]
    rig.animation_data_create()
    rig.animation_data.action = None
    for bone in rig.pose.bones:
        bone.rotation_mode = "QUATERNION"
    for bone, frame, axis, degrees in keys:
        key(rig, bone, frame, axis, degrees)
    rig.animation_data.action.name = "bend"
    bpy.ops.export_scene.gltf(filepath=out_path, export_format="GLB", export_yup=True,
                              export_animation_mode="ACTIVE_ACTIONS", export_anim_slide_to_zero=True,
                              export_apply=False)
    print("Wrote " + out_path)


def key(rig, bone, frame, axis, degrees):
    pose_bone = rig.pose.bones[bone]
    pose_bone.rotation_mode = "QUATERNION"
    pose_bone.rotation_quaternion = Quaternion(axis, math.radians(degrees))
    pose_bone.keyframe_insert("rotation_quaternion", frame=frame)


ARM_BONES = ("Upper", "Fore", "Hand")
ARM_LENGTHS = (0.30, 0.25, 0.08)
ARM_HEIGHT = 1.5
ARM_RADIUS = 0.04


def make_arm_mesh(rings=64, around=12):
    length = sum(ARM_LENGTHS)
    vertices = []
    faces = []
    for ring in range(rings):
        x = length * ring / (rings - 1)
        for step in range(around):
            angle = 2.0 * math.pi * step / around
            vertices.append((x, ARM_RADIUS * math.cos(angle), ARM_HEIGHT + ARM_RADIUS * math.sin(angle)))
    for ring in range(rings - 1):
        for step in range(around):
            a = ring * around + step
            b = ring * around + (step + 1) % around
            faces.append((a, a + around, b + around, b))
    faces.append(tuple(range(around)))
    faces.append(tuple(reversed(range((rings - 1) * around, rings * around))))
    mesh = bpy.data.meshes.new("Arm")
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    for polygon in mesh.polygons:
        polygon.use_smooth = True
    material = bpy.data.materials.new("Paint")
    material.use_nodes = True
    principled = material.node_tree.nodes.get("Principled BSDF")
    principled.inputs["Base Color"].default_value = (0.1, 0.35, 0.8, 1.0)
    principled.inputs["Roughness"].default_value = 0.6
    mesh.materials.append(material)
    arm = bpy.data.objects.new("Arm", mesh)
    bpy.context.scene.collection.objects.link(arm)
    return arm


def make_arm_rig():
    data = bpy.data.armatures.new("Rig")
    rig = bpy.data.objects.new("Rig", data)
    bpy.context.scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode="EDIT")
    parent = None
    x = 0.0
    for name, length in zip(ARM_BONES, ARM_LENGTHS):
        bone = data.edit_bones.new(name)
        bone.head = (x, 0.0, ARM_HEIGHT)
        bone.tail = (x + length, 0.0, ARM_HEIGHT)
        if parent is not None:
            bone.parent = parent
            bone.use_connect = True
        parent = bone
        x += length
    bpy.ops.object.mode_set(mode="OBJECT")
    return rig


def make_arm(out_path):
    arm = make_arm_mesh()
    rig = make_arm_rig()
    bpy.ops.object.select_all(action="DESELECT")
    arm.select_set(True)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.parent_set(type="ARMATURE_AUTO")
    z_axis = (0.0, 0.0, 1.0)
    make_clip(rig, "swing", [
        ("Upper", 1, z_axis, 0.0), ("Upper", 25, z_axis, 20.0), ("Upper", 49, z_axis, 0.0),
        ("Fore", 1, z_axis, 0.0), ("Fore", 25, z_axis, 40.0), ("Fore", 49, z_axis, 0.0),
        ("Hand", 1, z_axis, 0.0), ("Hand", 49, z_axis, 0.0),
    ], ARM_BONES)
    bpy.ops.export_scene.gltf(filepath=out_path, export_format="GLB", export_yup=True,
                              export_animation_mode="ACTIONS", export_anim_slide_to_zero=True,
                              export_apply=False)
    rest = {}
    for name in ARM_BONES:
        rest[name] = to_gltf(rig.matrix_world @ rig.data.bones[name].head_local)
    with open(out_path[:-4] + ".json", "w", encoding="utf-8", newline="\n") as file:
        json.dump({"rest": rest, "lengths": dict(zip(ARM_BONES, ARM_LENGTHS))}, file, indent=2)
    print("Wrote " + out_path)


def make_clip(rig, name, keys, bones=("Lower", "Upper")):
    rig.animation_data_create()
    rig.animation_data.action = None
    for bone in bones:
        rig.pose.bones[bone].rotation_mode = "QUATERNION"
        rig.pose.bones[bone].rotation_quaternion = Quaternion()
    for bone, frame, axis, degrees in keys:
        key(rig, bone, frame, axis, degrees)
    action = rig.animation_data.action
    action.name = name
    action.use_fake_user = True
    track = rig.animation_data.nla_tracks.new()
    track.name = name
    track.strips.new(name, 1, action)
    rig.animation_data.action = None
    return action


def to_gltf(vector):
    return [round(vector.x, 6), round(vector.z, 6), round(-vector.y, 6)]


def main():
    out_path = sys.argv[sys.argv.index("--") + 1]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = FRAMES_PER_SECOND
    if "--stress" in sys.argv:
        make_stress(out_path)
        return
    if "--arm" in sys.argv:
        make_arm(out_path)
        return

    cylinder = make_cylinder()
    rig = make_rig()
    bpy.ops.object.select_all(action="DESELECT")
    cylinder.select_set(True)
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.parent_set(type="ARMATURE_AUTO")

    x_axis = (1.0, 0.0, 0.0)
    z_axis = (0.0, 0.0, 1.0)
    bend = make_clip(rig, "bend", [
        ("Lower", 1, x_axis, 0.0), ("Lower", 25, x_axis, 45.0), ("Lower", 49, x_axis, 0.0),
        ("Upper", 1, x_axis, 0.0), ("Upper", 25, x_axis, 90.0), ("Upper", 49, x_axis, 0.0),
    ])
    sway = make_clip(rig, "sway", [
        ("Lower", 1, z_axis, 0.0), ("Lower", 25, z_axis, 30.0), ("Lower", 49, z_axis, 0.0),
        ("Upper", 1, z_axis, 0.0), ("Upper", 49, z_axis, 0.0),
    ])

    bpy.ops.export_scene.gltf(filepath=out_path, export_format="GLB", export_yup=True,
                              export_animation_mode="ACTIONS", export_anim_slide_to_zero=True,
                              export_apply=False)

    # Where each bone stands at the times the plan checks, clip by clip.
    # The NLA is muted and each action put on the rig with its slot, which
    # Blender 5 does not choose by itself for an action assigned again.
    expected = {}
    for track in rig.animation_data.nla_tracks:
        track.mute = True
    for action in (bend, sway):
        rig.animation_data.action = action
        if hasattr(rig.animation_data, "action_slot") and len(action.slots) > 0:
            rig.animation_data.action_slot = action.slots[0]
        times = {}
        for seconds in (0.0, 0.5, 1.0, 1.5):
            scene.frame_set(1 + int(round(seconds * FRAMES_PER_SECOND)))
            bones = {}
            for name in ("Lower", "Upper"):
                pose_bone = rig.pose.bones[name]
                bones[name] = {"head": to_gltf(rig.matrix_world @ pose_bone.head),
                               "tail": to_gltf(rig.matrix_world @ pose_bone.tail)}
            times[str(seconds)] = bones
        expected[action.name] = times
    rig.animation_data.action = None
    with open(out_path[:-4] + ".json", "w") as file:
        json.dump(expected, file, indent=2)
    print("Wrote " + out_path)


main()
