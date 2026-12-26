"""The model beside the look, from the look's own angle (the review's first picture).

    python -I lookangle.py --model <glb> --look <picture> --out <side by side.jpg> [--json <answer.json>]
        [--angles '[{"yaw": 40, "pitch": 18, "distance": 5}, ...]'] [--blender <blender>]

The look is one picture of the object, or of several of it side by side (a figure from the front, the side and the
back): each is found on its ground, left to right.  Where each was seen from is found by the model itself: points
of its surface are thrown on the picture from every side, the sides whose outline lies nearest the drawn one are
rendered small, and the one whose colours lie nearest too is taken, then turned little by little to where it fits
best.  The model is rendered from there and laid on a ground of the look's colour, at the place and the size the
look has it, beside the look.

An angle is where the camera stands as seen from the object: "yaw" in degrees from its front (0) toward +X, "pitch"
in degrees up, "distance" in the object's half diagonals (small: strong perspective).  One given by hand (--angles,
object.json's "look_angles", one a figure from the left) is taken as it is.

It judges nothing: "overlap" says how much of the two outlines is shared, for the one who looks.
"""
import argparse
import json
import math
import os
import pathlib
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
WORKING = 480           # the look is read at this many pixels across its longer side
GRID = 96               # an outline is held against another on a grid of this many cells
POINTS = 60000          # points of the model's surface thrown on the picture
YAWS = range(0, 360, 10)
PITCHES = (0, 12, 24, 36, 50)
DISTANCES = (3.0, 7.0)
TRIED = 6               # how many sides are rendered small to tell a front from a back
SMALL = 160             # ... at this many pixels
FIGURE = 0.25           # a second figure of the look is at least this much of the largest


# ---- in Blender
def InBlender(arguments):
    """points: the model's surface as points, its middle and half diagonal; shots: the model from each angle asked."""
    import bpy
    import numpy
    from mathutils import Vector
    model, request_path = arguments[0], arguments[1]
    with open(request_path, encoding="utf-8") as file:
        request = json.load(file)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    scene = bpy.context.scene
    meshes = [thing for thing in scene.objects if thing.type == "MESH"]
    corners = [thing.matrix_world @ Vector(corner) for thing in meshes for corner in thing.bound_box]
    low = Vector([min(corner[axis] for corner in corners) for axis in range(3)])
    high = Vector([max(corner[axis] for corner in corners) for axis in range(3)])
    middle, reach = (low + high) / 2.0, (high - low).length / 2.0
    if "points" in request:
        found, areas = [], []
        for thing in meshes:
            mesh = thing.data
            mesh.calc_loop_triangles()
            places = numpy.empty(len(mesh.vertices) * 3)
            mesh.vertices.foreach_get("co", places)
            matrix = numpy.array(thing.matrix_world)
            places = places.reshape(-1, 3) @ matrix[:3, :3].T + matrix[:3, 3]
            corners = numpy.empty(len(mesh.loop_triangles) * 3, dtype=numpy.int64)
            mesh.loop_triangles.foreach_get("vertices", corners)
            triangles = places[corners.reshape(-1, 3)]
            found.append(triangles)
            areas.append(numpy.linalg.norm(numpy.cross(triangles[:, 1] - triangles[:, 0],
                                                       triangles[:, 2] - triangles[:, 0]), axis=1))
        triangles, areas = numpy.concatenate(found), numpy.concatenate(areas)
        chance = numpy.random.default_rng(7)
        picked = triangles[chance.choice(len(triangles), POINTS, p=areas / areas.sum())]
        first, second = chance.random(POINTS), chance.random(POINTS)
        over = first + second > 1.0
        first[over], second[over] = 1.0 - first[over], 1.0 - second[over]
        points = picked[:, 0] + (picked[:, 1] - picked[:, 0]) * first[:, None] + \
            (picked[:, 2] - picked[:, 0]) * second[:, None]
        numpy.savez(request["points"], points=(points - numpy.array(middle)) / reach)
    for material in bpy.data.materials:
        for node in material.node_tree.nodes if material.node_tree else ():
            if node.type == "BSDF_PRINCIPLED" and node.inputs["Emission Strength"].default_value > 1.0:
                node.inputs["Emission Strength"].default_value = 1.0
    if not request.get("shots"):
        return
    scene.render.engine = "CYCLES"
    scene.cycles.use_denoising = True
    scene.cycles.max_bounces = 6
    scene.render.film_transparent = True
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_settings.view_transform = "Standard"
    world = bpy.data.worlds.new("Look")
    scene.world = world
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (1.0, 0.98, 0.95, 1.0)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.55
    camera = bpy.data.objects.new("Look", bpy.data.cameras.new("Look"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    lamps = []
    for energy, size in ((2.6, 14.0), (0.8, 30.0)):
        lamp = bpy.data.objects.new("Look", bpy.data.lights.new("Look", "SUN"))
        lamp.data.energy = energy
        lamp.data.angle = math.radians(size)
        scene.collection.objects.link(lamp)
        lamps.append(lamp)
    for shot in request["shots"]:
        toward, right, up = (Vector(axis) for axis in Axes(shot["yaw"], shot["pitch"]))
        camera.location = middle + toward * shot["distance"] * reach
        camera.rotation_euler = (-toward).to_track_quat("-Z", "Y").to_euler()
        camera.data.angle = 2.0 * math.atan(shot["half"])
        camera.data.clip_start, camera.data.clip_end = 0.01 * reach, 100.0 * reach
        # A key from the upper left of the picture and a fill from its right, as a studio's.
        for lamp, side, above, before in ((lamps[0], -0.7, 1.0, 0.9), (lamps[1], 1.0, 0.3, 0.6)):
            lamp.rotation_euler = (right * side + up * above + toward * before).to_track_quat("Z", "Y").to_euler()
        scene.cycles.samples = shot["samples"]
        scene.render.resolution_x = scene.render.resolution_y = shot["pixels"]
        scene.render.filepath = shot["path"]
        bpy.ops.render.render(write_still=True)


def Axes(yaw, pitch):
    """The way from the object to the camera, and the picture's right and up, in the model's frame (its front +Y)."""
    yaw, pitch = math.radians(yaw), math.radians(pitch)
    toward = (math.cos(pitch) * math.sin(yaw), math.cos(pitch) * math.cos(yaw), math.sin(pitch))
    right = (-math.cos(yaw), math.sin(yaw), 0.0)
    up = (toward[1] * right[2] - toward[2] * right[1], toward[2] * right[0] - toward[0] * right[2],
          toward[0] * right[1] - toward[1] * right[0])
    return toward, right, up


# ---- the look read
def Ground(pixels):
    """The look's ground, whatever its shade, as a smooth surface through the picture's edges."""
    import numpy
    height, width = pixels.shape[:2]
    down, across = numpy.mgrid[0:height, 0:width]
    down, across = down / (height - 1.0) * 2 - 1, across / (width - 1.0) * 2 - 1
    terms = numpy.stack([across ** a * down ** b for a in range(4) for b in range(4 - a)], axis=-1)
    edge = numpy.zeros((height, width), dtype=bool)
    rim_down, rim_across = max(2, round(height * 0.05)), max(2, round(width * 0.05))
    edge[:rim_down], edge[-rim_down:], edge[:, :rim_across], edge[:, -rim_across:] = True, True, True, True
    kept = edge.copy()
    for _ in range(3):
        solved = numpy.linalg.lstsq(terms[kept], pixels[kept], rcond=None)[0]
        ground = terms @ solved
        kept = edge & (numpy.abs(pixels - ground).sum(axis=2) < 30)
        if kept.sum() < 200:
            kept = edge.copy()
            break
    return ground


def Drawn(pixels, ground):
    """What of the look is the object: what differs from the ground, but a shadow, which is the ground made darker."""
    import numpy
    import sheetviews
    apart = numpy.abs(pixels - ground).sum(axis=2)
    share = pixels / numpy.maximum(ground, 1.0)
    shadow = (share.max(axis=2) - share.min(axis=2) < 0.07) & (share.mean(axis=2) > 0.42) & (share.mean(axis=2) < 1.0)
    mask = (apart > 42) & ~shadow
    mask = sheetviews.Erode(sheetviews.Dilate(mask, 2), 2)
    return sheetviews.Open(sheetviews.Filled(mask), 1)


def Figures(mask):
    """The object's figures on the look, each its own mask, from the left."""
    import numpy
    labels = numpy.zeros(mask.shape, dtype=numpy.int32)
    found = []
    for row, column in zip(*numpy.where(mask)):
        if labels[row, column]:
            continue
        label, waiting = len(found) + 1, [(row, column)]
        labels[row, column] = label
        count = 0
        while waiting:
            y, x = waiting.pop()
            count += 1
            for down, across in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                if 0 <= down < mask.shape[0] and 0 <= across < mask.shape[1] and mask[down, across] and \
                        not labels[down, across]:
                    labels[down, across] = label
                    waiting.append((down, across))
        found.append((count, label))
    if not found:
        raise SystemExit("nothing stands apart from the look's ground")
    largest = max(count for count, _ in found)
    figures = [labels == label for count, label in found if count >= FIGURE * largest]
    return sorted(figures, key=lambda figure: numpy.where(figure)[1].min())


def BoxOf(mask):
    import numpy
    rows, columns = numpy.where(mask.any(axis=1))[0], numpy.where(mask.any(axis=0))[0]
    return columns[0], rows[0], columns[-1] + 1, rows[-1] + 1


# ---- the angle found
class Fit:
    """A figure's outline on a grid of its own, and the model's points held against it from any side."""

    def __init__(self, figure, points):
        import numpy
        from PIL import Image
        self.points = points
        self.box = BoxOf(figure)
        x0, y0, x1, y1 = self.box
        self.cell = max(x1 - x0, y1 - y0) / (GRID * 0.8)
        self.left = (x0 + x1) / 2.0 - GRID * self.cell / 2.0
        self.top = (y0 + y1) / 2.0 - GRID * self.cell / 2.0
        area = (round(self.left), round(self.top), round(self.left + GRID * self.cell), round(self.top + GRID * self.cell))
        cut = Image.fromarray((figure * 255).astype(numpy.uint8)).crop(area).resize((GRID, GRID), Image.BOX)
        self.mask = numpy.asarray(cut) > 127

    def Thrown(self, yaw, pitch, distance):
        """The points on the picture from an angle, and how they are laid on the figure: a scale and a shift."""
        import numpy
        toward, right, up = (numpy.array(axis) for axis in Axes(yaw, pitch))
        depth = distance - self.points @ toward
        across, above = self.points @ right / depth, self.points @ up / depth
        x0, y0, x1, y1 = self.box
        wide, high = across.max() - across.min(), above.max() - above.min()
        scale = math.sqrt((x1 - x0) / wide * (y1 - y0) / high)
        return across, above, scale, (x0 + x1) / 2.0 - scale * (across.max() + across.min()) / 2.0, \
            (y0 + y1) / 2.0 + scale * (above.max() + above.min()) / 2.0

    def Overlap(self, yaw, pitch, distance, nudge=(1.0, 0.0, 0.0)):
        """The share of the two outlines that both have."""
        import numpy
        across, above, scale, x, y = self.Thrown(yaw, pitch, distance)
        size, right, down = nudge
        columns = ((x + right + scale * size * across - self.left) / self.cell).astype(int)
        rows = ((y + down - scale * size * above - self.top) / self.cell).astype(int)
        inside = (columns >= 0) & (columns < GRID) & (rows >= 0) & (rows < GRID)
        laid = numpy.zeros((GRID, GRID), dtype=bool)
        laid[rows[inside], columns[inside]] = True
        return float((laid & self.mask).sum()) / max(1, int((laid | self.mask).sum()))

    def Sides(self):
        """The angles whose outline lies nearest the figure's, no two within 25 degrees of one another."""
        tried = sorted(((self.Overlap(yaw, pitch, distance), yaw, pitch, distance)
                        for yaw in YAWS for pitch in PITCHES for distance in DISTANCES), reverse=True)
        sides = []
        for overlap, yaw, pitch, distance in tried:
            if all(abs((yaw - other[1] + 180) % 360 - 180) > 25 for other in sides):
                sides.append((overlap, yaw, pitch, distance))
            if len(sides) == TRIED:
                break
        return sides

    def Turned(self, yaw, pitch, distance):
        """The angle turned little by little to where it fits best, with the size and the place."""
        best = [yaw, pitch, distance, 1.0, 0.0, 0.0]
        score = self.Overlap(*best[:3], best[3:])
        steps = [6.0, 5.0, 1.5, 0.04, self.cell * 2, self.cell * 2]
        for _ in range(7):
            for index in range(6):
                for sign in (1, -1):
                    while True:
                        other = list(best)
                        other[index] += sign * steps[index]
                        if not (-20 <= other[1] <= 85 and 1.6 <= other[2] <= 40.0):
                            break
                        found = self.Overlap(*other[:3], other[3:])
                        if found <= score + 1e-4:
                            break
                        best, score = other, found
            steps = [step * 0.55 for step in steps]
        return best, score


def Colours(picture):
    """A small picture's colours on its object, each beside its own middle, so light and shade do not decide."""
    import numpy
    small = numpy.asarray(picture.convert("RGBA").resize((24, 24))).astype(float)
    inside = small[..., 3] > 127
    colours = small[..., :3]
    if inside.sum() < 10:
        return colours * 0.0, inside
    return colours - colours[inside].mean(axis=0), inside


def Alike(first, second):
    """How alike two small pictures' colours are where both have the object, -1 to 1."""
    import numpy
    (one, inside), (other, also) = first, second
    both = inside & also
    if both.sum() < 10:
        return -1.0
    a, b = one[both].ravel(), other[both].ravel()
    return float((a * b).sum() / max(1e-6, math.sqrt((a * a).sum() * (b * b).sum())))


def AskBlender(blender, model, request, folder, name):
    path = os.path.join(folder, name + ".json")
    with open(path, "w", encoding="utf-8") as file:
        json.dump(request, file)
    done = subprocess.run([blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                           os.path.abspath(__file__), "--", "--in-blender", os.path.abspath(model), path],
                          capture_output=True, text=True, encoding="utf-8", errors="replace")
    wanted = [shot["path"] for shot in request.get("shots", [])] + ([request["points"]] if "points" in request else [])
    if done.returncode != 0 or not all(os.path.exists(path) for path in wanted):
        raise SystemExit("the model could not be rendered:\n" + (done.stdout + done.stderr)[-2000:])


def Half(fit, yaw, pitch, distance):
    """Half the camera's view that takes the whole model in, as a tangent."""
    import numpy
    across, above = fit.Thrown(yaw, pitch, distance)[:2]
    return float(max(numpy.abs(across).max(), numpy.abs(above).max())) * 1.03


def Beside(model, look_path, out, blender, angles=None):
    """The look and the model side by side; answers each figure's angle and how much of the outlines is shared."""
    import numpy
    from PIL import Image
    look = Image.open(look_path).convert("RGB")
    factor = WORKING / max(look.size)
    small = look.resize((round(look.width * factor), round(look.height * factor)), Image.LANCZOS)
    pixels = numpy.asarray(small).astype(float)
    ground = Ground(pixels)
    figures = Figures(Drawn(pixels, ground))
    if angles is not None and len(angles) != len(figures):
        raise SystemExit("the look has {0} figure(s), and {1} angle(s) are given".format(len(figures), len(angles)))
    found = []
    with tempfile.TemporaryDirectory() as folder:
        points_path = os.path.join(folder, "points.npz")
        AskBlender(blender, model, {"points": points_path}, folder, "points")
        points = numpy.load(points_path)["points"]
        fits = [Fit(figure, points) for figure in figures]
        if angles is None:
            sides = [fit.Sides() for fit in fits]
            shots = [{"yaw": yaw, "pitch": pitch, "distance": distance, "half": Half(fit, yaw, pitch, distance),
                      "samples": 8, "pixels": SMALL, "path": os.path.join(folder, "side-{0}-{1}.png".format(index, count))}
                     for index, (fit, tried) in enumerate(zip(fits, sides))
                     for count, (overlap, yaw, pitch, distance) in enumerate(tried)]
            AskBlender(blender, model, {"shots": shots}, folder, "sides")
            for index, (fit, figure, tried) in enumerate(zip(fits, figures, sides)):
                x0, y0, x1, y1 = fit.box
                drawn = small.convert("RGBA")
                drawn.putalpha(Image.fromarray((figure * 255).astype(numpy.uint8)))
                colours = Colours(drawn.crop((x0, y0, x1, y1)))

                def Near(count):
                    shot = Image.open(os.path.join(folder, "side-{0}-{1}.png".format(index, count))).convert("RGBA")
                    return Alike(colours, Colours(shot.crop(shot.getchannel("A").getbbox())))

                # The outline says how it stands, the colours which way it faces.
                taken = max(range(len(tried)), key=lambda count: tried[count][0] + 0.5 * Near(count))
                best, score = fit.Turned(*tried[taken][1:])
                found.append((best, score))
        else:
            for fit, angle in zip(fits, angles):
                start = [float(angle["yaw"]), float(angle.get("pitch", 0.0)), float(angle.get("distance", 6.0))]
                found.append((start + [1.0, 0.0, 0.0], fit.Overlap(*start)))
        shots = []
        for index, (fit, (best, score)) in enumerate(zip(fits, found)):
            half = Half(fit, *best[:3])
            scale = fit.Thrown(*best[:3])[2] * best[3] / factor
            shots.append({"yaw": best[0], "pitch": best[1], "distance": best[2], "half": half, "samples": 96,
                          "pixels": int(min(1800, max(64, round(2 * half * scale)))),
                          "path": os.path.join(folder, "figure-{0}.png".format(index))})
        AskBlender(blender, model, {"shots": shots}, folder, "figures")
        plain = Image.fromarray(numpy.clip(ground, 0, 255).astype(numpy.uint8)).resize(look.size, Image.BICUBIC)
        for fit, (best, score), shot in zip(fits, found, shots):
            _, _, scale, x, y = fit.Thrown(*best[:3])
            side = 2 * shot["half"] * scale * best[3] / factor
            picture = Image.open(shot["path"]).convert("RGBA").resize((max(1, round(side)),) * 2, Image.LANCZOS)
            plain.paste(picture, (round((x + best[4]) / factor - side / 2), round((y + best[5]) / factor - side / 2)),
                        picture)
    laid = Image.new("RGB", (look.width * 2 + 8, look.height), (200, 40, 40))
    laid.paste(look, (0, 0))
    laid.paste(plain, (look.width + 8, 0))
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    laid.save(out, quality=92)
    return {"angles": [{"yaw": round(best[0] % 360, 1), "pitch": round(best[1], 1), "distance": round(best[2], 2)}
                       for best, score in found],
            "overlap": [round(score, 3) for best, score in found]}


def Main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--model", required=True)
    parser.add_argument("--look", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--json")
    parser.add_argument("--angles", help="each figure's angle from the left, as JSON: yaw, pitch and distance")
    parser.add_argument("--blender", required=True)
    options = parser.parse_args(argv)
    answer = Beside(options.model, options.look, options.out, options.blender,
                    json.loads(options.angles) if options.angles else None)
    if options.json:
        with open(options.json, "w", encoding="utf-8", newline="\n") as file:
            json.dump(answer, file, indent=1)
    print(json.dumps(answer))


if __name__ == "__main__":
    sys.path.insert(0, HERE)
    if "--in-blender" in sys.argv:
        InBlender(sys.argv[sys.argv.index("--in-blender") + 1:])
    else:
        Main(sys.argv[1:])
