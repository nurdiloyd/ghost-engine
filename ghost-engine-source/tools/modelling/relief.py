"""A model's relief against its drawing's: a depth map's and a normal map's of the sheet (Sands' Sand Officer,
2026-12-10).

The measure compares outlines; inside them, how a chest swells or a face sinks, nothing is compared. Here each
elevation the measure judged is seen again where it laid the model (measure.json's `laid` and `seen_from`): the
model's depth and its faces' normals are read through each of its pixels (in Blender, a ray a pixel, every SUB-th
pixel), and set against a map of the drawing's:

- a depth map (white nearest; a model's such as Depth Anything's, relative: up to a scale and an offset) is fitted
  to the model's depth over the pixels both draw, and what is left told in millimetres, band by band of height:
  more than nothing where the drawing stands nearer than the model (the model too flat there);
- a normal map (a normal map's colours in the view's frame: red right, green up, blue toward the viewer) is told as
  the angle between the drawing's normal and the model's, in degrees, band by band; green read down if that fits
  better.

    python relief.py <model.glb> <sheet> <size x y z> <measure.json> [--depth <map>] [--normal <map>] [--out <pic>]

Nothing is judged: the numbers and the picture are told (pipeline.py relief).
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
SUB = 3              # every SUB-th pixel of the sheet is read
EDGE = 3             # pixels (read) left out at the outline, where a map's soft edge and the model's part
BANDS = 10


# Inside Blender ------------------------------------------------------------------------------------------------

def Render(model, request_path, folder):
    """Each view's depth (metres from the camera's plane, toward the model) and normal (right, up, toward), a ray a
    read pixel over the model's own box as that view sees it, the box the measure laid."""
    import bpy
    import numpy
    from mathutils import Vector
    from mathutils.bvhtree import BVHTree
    import measure
    with open(request_path, encoding="utf-8") as file:
        request = json.load(file)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    depsgraph = bpy.context.evaluated_depsgraph_get()
    vertices, polygons = [], []
    for obj in bpy.context.scene.objects:
        if obj.type != "MESH":
            continue
        mesh = obj.evaluated_get(depsgraph).to_mesh()
        start = len(vertices)
        vertices += [obj.matrix_world @ vertex.co for vertex in mesh.vertices]
        polygons += [[start + index for index in polygon.vertices] for polygon in mesh.polygons]
        obj.evaluated_get(depsgraph).to_mesh_clear()
    tree = BVHTree.FromPolygons(vertices, polygons)
    for view, wanted in request["views"].items():
        toward, up_hint = (Vector(value) for value in measure.DIRECTIONS[wanted["direction"]])
        forward = -toward
        right = forward.cross(up_hint).normalized()
        up = right.cross(forward)
        across = [vertex.dot(right) for vertex in vertices]
        upward = [vertex.dot(up) for vertex in vertices]
        deepest = max(vertex.dot(toward) for vertex in vertices) + 1.0
        low_right, high_right, low_up, high_up = min(across), max(across), min(upward), max(upward)
        width, height = wanted["width"], wanted["height"]
        depth = numpy.full((height, width), numpy.nan, dtype=numpy.float32)
        normal = numpy.zeros((height, width, 3), dtype=numpy.float32)
        for row in range(height):
            along_up = high_up - (row + 0.5) / height * (high_up - low_up)
            for column in range(width):
                along_right = low_right + (column + 0.5) / width * (high_right - low_right)
                origin = right * along_right + up * along_up + toward * deepest
                location, face_normal, _, distance = tree.ray_cast(origin, forward)
                if location is None:
                    continue
                depth[row, column] = distance
                if face_normal.dot(toward) < 0:
                    face_normal = -face_normal
                normal[row, column] = (face_normal.dot(right), face_normal.dot(up), face_normal.dot(toward))
        numpy.save(os.path.join(folder, view + "-depth.npy"), depth)
        numpy.save(os.path.join(folder, view + "-normal.npy"), normal)


# Outside -------------------------------------------------------------------------------------------------------

def Opened(path):
    """A map as PIL holds it: a 16-bit grey PNG as 32-bit floats 0 to 1, anything else as RGB."""
    import numpy
    from PIL import Image
    image = Image.open(path)
    if image.mode.startswith("I"):
        return Image.fromarray((numpy.asarray(image).astype(numpy.float32) / 65535.0), mode="F")
    return image.convert("RGB")


def Read(image, box, size, shift=(0, 0)):
    """A map's box (x, y, width, height in the sheet's pixels), moved by shift, at size (width, height), as floats
    0 to 1: grey as rows by columns, colour as rows by columns by three."""
    import numpy
    from PIL import Image
    x, y, width, height = box
    x, y = x + shift[0], y + shift[1]
    crop = image.crop((x, y, x + width, y + height)).resize(size, Image.BILINEAR)
    found = numpy.asarray(crop).astype(float)
    return found if image.mode == "F" else found / 255.0


def Align(image, box, size, hit, reach=15):
    """Where a drawn map lays its figure, against the model's: the shift (sheet pixels) at which the map's figure
    (all but its black background) and the model's pixels differ least.  A drawing tool asked to repaint a sheet
    may move a view a little.  None for a 16-bit map, a depth model's: read off the sheet itself, it needs none."""
    import numpy

    def Figure(shift):
        found = Read(image, box, size, shift)
        grey = found if found.ndim == 2 else found.max(axis=2)
        return grey > 0.06
    if image.mode == "F":
        return (0, 0)
    best = None
    for coarse in (True, False):
        centre = (0, 0) if best is None else best[1]
        span = range(-reach, reach + 1, SUB) if coarse else range(-SUB + 1, SUB)
        for dy in span:
            for dx in span:
                shift = (centre[0] + dx, centre[1] + dy)
                wrong = int((Figure(shift) ^ hit).sum())
                if best is None or wrong < best[0]:
                    best = (wrong, shift)
    return best[1]


def Inner(mask, steps):
    import numpy
    found = mask.copy()
    for _ in range(steps):
        shrunk = found.copy()
        shrunk[1:, :] &= found[:-1, :]
        shrunk[:-1, :] &= found[1:, :]
        shrunk[:, 1:] &= found[:, :-1]
        shrunk[:, :-1] &= found[:, 1:]
        found = shrunk
    return found


def Bands(values, heights, top):
    import numpy
    found = []
    for index in range(BANDS):
        start, end = top * index / BANDS, top * (index + 1) / BANDS
        inside = (heights >= start) & (heights < end)
        if inside.sum() >= 20:
            found.append({"from": round(start, 3), "to": round(end, 3), "mean": round(float(values[inside].mean()), 1),
                          "mean_abs": round(float(numpy.abs(values[inside]).mean()), 1)})
    return found


JUMP = 0.03          # metres: a step in the model's depth this deep parts two pieces (an arm out before the body)
LEAST = 100          # read pixels: a piece smaller is left out of the fit
REACH = 0.2          # metres: what stands nearer or farther than the figure's middle by more is left out (an arm of
                     # an A-pose held toward a side view's camera): a depth map holds its greys over a few
                     # decimetres, never in step over a metre


def Pieces(depth, inside):
    """The model's picture cut where its depth jumps: each piece a number, every pixel of it the same; -1 outside."""
    import numpy
    height, width = depth.shape
    big = height * width
    labels = numpy.where(inside, numpy.arange(big).reshape(depth.shape), big)
    filled = numpy.nan_to_num(depth)
    while True:
        new = labels.copy()
        for axis, step in ((0, 1), (0, -1), (1, 1), (1, -1)):
            shifted = numpy.roll(labels, step, axis=axis)
            near = numpy.roll(filled, step, axis=axis)
            linked = numpy.roll(inside, step, axis=axis) & inside & (numpy.abs(near - filled) < JUMP)
            if axis == 0:
                linked[0 if step == 1 else -1, :] = False
            else:
                linked[:, 0 if step == 1 else -1] = False
            new = numpy.where(linked, numpy.minimum(new, shifted), new)
        if (new == labels).all():
            break
        labels = new
    return numpy.where(inside, labels, -1)


def FitDepth(drawn, nearness, inside):
    """drawn = a nearness + b over the pixels inside, b a piece's own (Pieces) and a the view's: a depth map is
    not linear in depth over a whole figure (a model's is an inverse depth; a drawing's greys are what looks
    right), so the step from an arm to the body behind it is left to the outlines and the hull, and the relief
    within each piece, a chest's swell, is what is fitted.  Twice: the second without the fifth worst of the
    first.  Returns a, the offsets by piece and the pixels used."""
    import numpy
    middle = numpy.median(nearness[inside])
    inside = inside & (numpy.abs(nearness - middle) <= REACH)
    pieces = Pieces(-nearness, inside)
    numbers, counts = numpy.unique(pieces[pieces >= 0], return_counts=True)
    used = numpy.isin(pieces, numbers[counts >= LEAST])
    keep = used.copy()
    a, offsets = None, {}
    for _ in range(2):
        top = bottom = 0.0
        means = {}
        for number in numbers[counts >= LEAST]:
            piece = keep & (pieces == number)
            if piece.sum() < 10:
                continue
            x, y = nearness[piece], drawn[piece]
            means[number] = (x.mean(), y.mean())
            top += ((x - x.mean()) * (y - y.mean())).sum()
            bottom += ((x - x.mean()) ** 2).sum()
        if bottom <= 0 or top <= 0:
            return None, None, None
        a = top / bottom
        offsets = {number: mean_y - a * mean_x for number, (mean_x, mean_y) in means.items()}
        offset = numpy.zeros_like(drawn)
        for number, value in offsets.items():
            offset[pieces == number] = value
        used = used & numpy.isin(pieces, list(offsets))
        left = numpy.abs((drawn - offset) / a - nearness)
        keep = used & (left <= numpy.percentile(left[used], 80))
    offset = numpy.zeros_like(drawn)
    for number, value in offsets.items():
        offset[pieces == number] = value
    return a, offset, used


def Run(model, sheet_path, size, report_path, depth_map=None, normal_map=None, out=None, report=None, blender=None):
    import numpy
    from PIL import Image
    import measure
    with open(report_path, encoding="utf-8") as file:
        measured = json.load(file)
    views = {view: numbers for view, numbers in measured["views"].items()
             if view not in measure.PLANS and numbers.get("laid")}
    request = {"views": {}}
    for view, numbers in views.items():
        laid = numbers["laid"]
        request["views"][view] = {"direction": numbers.get("seen_from", view), "width": max(1, laid["width"] // SUB),
                                  "height": max(1, laid["height"] // SUB)}
    with tempfile.TemporaryDirectory() as folder:
        request_path = os.path.join(folder, "request.json")
        with open(request_path, "w", encoding="utf-8", newline="\n") as file:
            json.dump(request, file)
        done = subprocess.run([blender or measure.Blender(), "-b", "--factory-startup", "--python-exit-code", "1",
                               "--python", os.path.abspath(__file__), "--", "--render", os.path.abspath(model),
                               request_path, folder], capture_output=True, text=True)
        if done.returncode != 0:
            raise SystemExit("the model's relief failed:\n" + (done.stdout + done.stderr)[-2000:])
        rendered = {view: (numpy.load(os.path.join(folder, view + "-depth.npy")),
                           numpy.load(os.path.join(folder, view + "-normal.npy"))) for view in views}
    maps = {"depth": Opened(depth_map) if depth_map else None, "normal": Opened(normal_map) if normal_map else None}
    found, strips = {}, []
    for view, numbers in views.items():
        laid = numbers["laid"]
        box = (laid["x"], laid["y"], laid["width"], laid["height"])
        depth, normal = rendered[view]
        shape = (depth.shape[1], depth.shape[0])
        hit = ~numpy.isnan(depth)
        inside = Inner(hit, EDGE)
        # Height of each read pixel over the model's foot, in metres: its box's bottom row is its foot.
        metres = laid["height"] / max(1, numbers["pixelsPerMetre"])
        heights = numpy.repeat(((depth.shape[0] - numpy.arange(depth.shape[0]) - 0.5) / depth.shape[0] * metres)[:, None],
                               depth.shape[1], axis=1)
        answer = {}
        tiles = []
        if depth_map:
            shift = Align(maps["depth"], box, shape, hit)
            drawn = Read(maps["depth"], box, shape, shift)
            if drawn.ndim == 3:
                drawn = drawn.mean(axis=2)
            nearness = -numpy.nan_to_num(depth)
            a, offset, used = FitDepth(drawn, nearness, inside)
            if a is None:
                answer["depth"] = {"fits": False}
            else:
                left = ((drawn - offset) / a - nearness) * 1000.0
                left[~used] = 0.0
                answer["depth"] = {"fits": True, "scale": round(float(a), 3), "shift_px": list(shift),
                                   "mean_abs_mm": round(float(numpy.abs(left[used]).mean()), 1),
                                   "bands": Bands(left[used], heights[used], metres)}
                picture = numpy.full(left.shape + (3,), 255, dtype=numpy.uint8)
                value = numpy.clip(left / 30.0, -1.0, 1.0)
                # Blue where the drawing stands nearer than the model (the model too flat), red where farther.
                picture[inside] = (200, 200, 200)
                picture[used] = numpy.stack([255 * (1 - numpy.clip(value[used], 0, 1)),
                                             255 * (1 - numpy.abs(value[used])),
                                             255 * (1 - numpy.clip(-value[used], 0, 1))], axis=1).astype(numpy.uint8)
                tiles.append(Image.fromarray(picture))
        if normal_map:
            shift = Align(maps["normal"], box, shape, hit)
            drawn = Read(maps["normal"], box, shape, shift)
            vectors = drawn * 2.0 - 1.0
            lengths = numpy.linalg.norm(vectors, axis=2, keepdims=True)
            vectors = vectors / numpy.maximum(lengths, 1e-6)
            best = None
            for green in (1.0, -1.0):
                turned = vectors * numpy.array([1.0, green, 1.0])
                angles = numpy.degrees(numpy.arccos(numpy.clip((turned * normal).sum(axis=2), -1.0, 1.0)))
                mean = float(angles[inside].mean())
                if best is None or mean < best[0]:
                    best = (mean, green, angles)
            mean, green, angles = best
            answer["normal"] = {"green": "up" if green > 0 else "down", "mean_degrees": round(mean, 1),
                                "shift_px": list(shift),
                                "bands": Bands(angles[inside], heights[inside], metres)}
            picture = numpy.full(angles.shape + (3,), 255, dtype=numpy.uint8)
            value = numpy.clip(angles / 45.0, 0.0, 1.0)
            picture[inside] = numpy.stack([255 * numpy.ones_like(value[inside]), 255 * (1 - value[inside]),
                                           255 * (1 - value[inside])], axis=1).astype(numpy.uint8)
            tiles.append(Image.fromarray(picture))
        found[view] = answer
        if tiles:
            strip = Image.new("RGB", (sum(tile.width for tile in tiles) + 8 * (len(tiles) - 1), tiles[0].height),
                              (255, 255, 255))
            x = 0
            for tile in tiles:
                strip.paste(tile, (x, 0))
                x += tile.width + 8
            strips.append(strip)
    if out and strips:
        measure.LayStrips(strips, out)
    summary = {"views": found, "depth_map": depth_map, "normal_map": normal_map}
    if report:
        with open(report, "w", encoding="utf-8", newline="\n") as file:
            json.dump(summary, file, indent=1)
    return summary


def Main():
    if "--" in sys.argv and "--render" in sys.argv:
        argv = sys.argv[sys.argv.index("--") + 1:]
        Render(argv[1], argv[2], argv[3])
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("model")
    parser.add_argument("sheet")
    parser.add_argument("size", type=float, nargs=3)
    parser.add_argument("measure_report")
    parser.add_argument("--depth")
    parser.add_argument("--normal")
    parser.add_argument("--out")
    parser.add_argument("--report")
    options = parser.parse_args()
    found = Run(options.model, options.sheet, options.size, options.measure_report, options.depth, options.normal,
                options.out, options.report)
    print(json.dumps(found, indent=1))


if __name__ == "__main__":
    Main()
