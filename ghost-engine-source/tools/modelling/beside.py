"""The model beside the look (the review's first picture).

    python -I beside.py --model <glb> --look <picture> --out <side by side.jpg> --blender <blender>
        --angle <yaw> <pitch> [<distance>]

The look on the left; on the right the model, rendered from the angle given, on a ground of the look's colour.  The
angle is its agent's, who turns the model until it stands as the look does: where the camera is as seen from the
model, "yaw" in degrees from its front toward its own right (+X), "pitch" in degrees up, "distance" in its half
diagonals (small: strong perspective).  A look of several figures takes one --angle each, from the left.
"""
import argparse
import json
import math
import os
import subprocess
import sys
import tempfile

DISTANCE = 6.0          # half diagonals from the model, unless said
FILLS = 0.8             # how much of its place on the picture a figure takes


def InBlender(model, request_path):
    import bpy
    from mathutils import Vector
    with open(request_path, encoding="utf-8") as file:
        shots = json.load(file)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    scene = bpy.context.scene
    corners = [thing.matrix_world @ Vector(corner) for thing in scene.objects if thing.type == "MESH"
               for corner in thing.bound_box]
    low = Vector([min(corner[axis] for corner in corners) for axis in range(3)])
    high = Vector([max(corner[axis] for corner in corners) for axis in range(3)])
    middle, reach = (low + high) / 2.0, (high - low).length / 2.0
    for material in bpy.data.materials:
        for node in material.node_tree.nodes if material.node_tree else ():
            if node.type == "BSDF_PRINCIPLED" and node.inputs["Emission Strength"].default_value > 1.0:
                node.inputs["Emission Strength"].default_value = 1.0
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 96
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 6
    scene.render.film_transparent = True
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_settings.view_transform = "Standard"
    scene.world = world = bpy.data.worlds.new("Beside")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (1.0, 0.98, 0.95, 1.0)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.55
    scene.camera = camera = bpy.data.objects.new("Beside", bpy.data.cameras.new("Beside"))
    scene.collection.objects.link(camera)
    lamps = []
    for energy, size in ((2.6, 14.0), (0.8, 30.0)):
        lamp = bpy.data.objects.new("Beside", bpy.data.lights.new("Beside", "SUN"))
        lamp.data.energy = energy
        lamp.data.angle = math.radians(size)
        scene.collection.objects.link(lamp)
        lamps.append(lamp)
    for shot in shots:
        yaw, pitch = math.radians(shot["yaw"]), math.radians(shot["pitch"])
        toward = Vector((math.cos(pitch) * math.sin(yaw), math.cos(pitch) * math.cos(yaw), math.sin(pitch)))
        right = Vector((-math.cos(yaw), math.sin(yaw), 0.0))
        up = toward.cross(right)
        camera.location = middle + toward * shot["distance"] * reach
        camera.rotation_euler = (-toward).to_track_quat("-Z", "Y").to_euler()
        # Its view takes the ball round the model in, however it is turned.
        camera.data.angle = 2.0 * math.asin(min(0.95, 1.0 / shot["distance"]))
        camera.data.clip_start, camera.data.clip_end = 0.01 * reach, 100.0 * reach
        # A key from the upper left of the picture and a fill from its right, as a studio's.
        for lamp, side, above, before in ((lamps[0], -0.7, 1.0, 0.9), (lamps[1], 1.0, 0.3, 0.6)):
            lamp.rotation_euler = (right * side + up * above + toward * before).to_track_quat("Z", "Y").to_euler()
        scene.render.resolution_x = scene.render.resolution_y = shot["pixels"]
        scene.render.filepath = shot["path"]
        bpy.ops.render.render(write_still=True)


def Beside(model, look_path, out, blender, angles):
    from PIL import Image
    look = Image.open(look_path).convert("RGB")
    # The ground: the middle colour of the look's corners.
    corners = [look.getpixel((x, y)) for x in (2, look.width - 3) for y in (2, look.height - 3)]
    plain = Image.new("RGB", look.size, tuple(sorted(channel)[len(corners) // 2] for channel in zip(*corners)))
    wide, high = look.width / len(angles), look.height
    with tempfile.TemporaryDirectory() as folder:
        shots = [{"yaw": angle[0], "pitch": angle[1], "distance": angle[2],
                  "pixels": int(min(1400, max(wide, high) * 1.3)),
                  "path": os.path.join(folder, "figure-{0}.png".format(index))} for index, angle in enumerate(angles)]
        request = os.path.join(folder, "shots.json")
        with open(request, "w", encoding="utf-8") as file:
            json.dump(shots, file)
        done = subprocess.run([blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                               os.path.abspath(__file__), "--", "--in-blender", os.path.abspath(model), request],
                              capture_output=True, text=True, encoding="utf-8", errors="replace")
        if done.returncode != 0 or not all(os.path.exists(shot["path"]) for shot in shots):
            raise SystemExit("the model could not be rendered:\n" + (done.stdout + done.stderr)[-2000:])
        for index, shot in enumerate(shots):
            picture = Image.open(shot["path"]).convert("RGBA")
            picture = picture.crop(picture.getchannel("A").getbbox())
            scale = FILLS * min(wide / picture.width, high / picture.height)
            picture = picture.resize((max(1, round(picture.width * scale)), max(1, round(picture.height * scale))),
                                     Image.LANCZOS)
            plain.paste(picture, (round(wide * (index + 0.5) - picture.width / 2), round((high - picture.height) / 2)),
                        picture)
    laid = Image.new("RGB", (look.width * 2 + 8, look.height), (200, 40, 40))
    laid.paste(look, (0, 0))
    laid.paste(plain, (look.width + 8, 0))
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    laid.save(out, quality=92)


def Main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--model", required=True)
    parser.add_argument("--look", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--blender", required=True)
    parser.add_argument("--angle", type=float, nargs="+", action="append", required=True)
    options = parser.parse_args(argv)
    if any(len(angle) not in (2, 3) for angle in options.angle):
        parser.error("an angle is its yaw, its pitch and, when it matters, its distance")
    Beside(options.model, options.look, options.out, options.blender,
           [angle if len(angle) == 3 else angle + [DISTANCE] for angle in options.angle])


if __name__ == "__main__":
    if "--in-blender" in sys.argv:
        InBlender(*sys.argv[sys.argv.index("--in-blender") + 1:][:2])
    else:
        Main(sys.argv[1:])
