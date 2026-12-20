"""A model's volume against its drawing's: the visual hull, and a reference model's (Sands' Sand Officer, 2026-12-10).

The measure compares outlines, view by view; what lies between them, how deep a chest is where the front and the
side both pass, is seen by none. Here the sheet's elevations (and its plan, unless hidden) are carved into a grid
of voxels, each kept only where every view draws it: the visual hull, the most the drawing allows. The model is
filled into the same grid (in Blender, by rays along its depth, counting the faces it enters and leaves), and so
is a reference model when one is given (a mesh another tool made of the same sheet, Tripo's: scaled to the
object's height, turned to whichever quarter fits the hull best). Then, band by band of height as the measure's,
each one's cross-section: its area, its width and its depth, and how much of the model lies outside the hull.

    python volume.py <model.glb> <sheet> <size x y z> [--reference <glb>] [--out <picture>] [--report <json>]

Nothing is judged: the numbers and the picture are told (pipeline.py volume), for the user and the build.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
STEP = 0.005          # metres a voxel
MARGIN = 0.03         # metres round the hull's box in the grid
SECTIONS = [0.12, 0.3, 0.45, 0.6, 0.75, 0.9]   # the heights whose cross-sections the picture shows, as shares


def Axes(direction):
    """A view's picture right and up, in the model's frame (measure.DIRECTIONS, as measure.RenderSilhouettes)."""
    import measure
    toward, up_hint = measure.DIRECTIONS[direction]
    forward = [-value for value in toward]

    def Cross(a, b):
        return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
    right = Cross(forward, up_hint)
    up = Cross(right, forward)
    return right, up


def Hull(sheet_path, size, ends="as named", ground_mm=0.0, step=STEP, **reading):
    """The visual hull: a grid of voxels (x across, y deep, z up, the figure's foot on z 0, its middle at x 0 and
    y 0), each kept where every view the sheet draws covers it.  ends is the measure's: "swapped" when the
    sheet's left draws what a camera on the model's right sees."""
    import numpy
    from PIL import Image
    import measure
    views = measure.Calibrate(Image.open(sheet_path).convert("RGB"), size, ground_mm, **reading)
    half_x = size[0] / 2.0 + MARGIN
    half_y = size[1] / 2.0 + MARGIN
    top_z = size[2] + MARGIN
    xs = numpy.arange(-half_x + step / 2.0, half_x, step)
    ys = numpy.arange(-half_y + step / 2.0, half_y, step)
    zs = numpy.arange(step / 2.0, top_z, step)
    hull = numpy.ones((len(xs), len(ys), len(zs)), dtype=bool)
    used = []
    for view, found in views.items():
        direction = {"left": "right", "right": "left"}.get(view, view) if ends == "swapped" else view
        right, up = Axes(direction)
        mask = found["mask"]
        ppm = found["pixelsPerMetre"]
        box, origin = found["box"], found["origin"]
        middle = (box[0] + box[2]) / 2.0 - origin[0]
        if found["ground"] is not None:
            # An elevation: across is x or y, by its right; up is z.
            axis = 0 if abs(right[0]) > 0.5 else 1
            sign = right[axis]
            along = xs if axis == 0 else ys
            columns = numpy.round(middle + sign * along * ppm).astype(int)
            rows = numpy.round(found["ground"] - zs * ppm).astype(int)
            seen = mask[numpy.clip(rows, 0, mask.shape[0] - 1)[None, :], numpy.clip(columns, 0, mask.shape[1] - 1)[:, None]]
            seen &= ((columns >= 0) & (columns < mask.shape[1]))[:, None] & ((rows >= 0) & (rows < mask.shape[0]))[None, :]
            hull &= seen[:, None, :] if axis == 0 else seen[None, :, :]
        else:
            # A plan: right is -x, up is -y from above and +y from below (measure.DIRECTIONS' top and bottom).
            centre = (box[1] + box[3]) / 2.0 - origin[1]
            columns = numpy.round(middle + right[0] * xs * ppm).astype(int)
            rows = numpy.round(centre - up[1] * ys * ppm).astype(int)
            good_columns = (columns >= 0) & (columns < mask.shape[1])
            good_rows = (rows >= 0) & (rows < mask.shape[0])
            block = mask[numpy.clip(rows, 0, mask.shape[0] - 1)][:, numpy.clip(columns, 0, mask.shape[1] - 1)].T
            seen = block & good_columns[:, None] & good_rows[None, :]
            hull &= seen[:, :, None]
        used.append(view)
    grid = {"x0": float(xs[0]), "y0": float(ys[0]), "z0": float(zs[0]), "step": step,
            "shape": list(hull.shape), "views": used, "ends": ends}
    return hull, grid


# Inside Blender ------------------------------------------------------------------------------------------------

def Fill(tree, grid, turn=0.0, scale=1.0, shift=(0.0, 0.0, 0.0), stride=1):
    """The grid's voxels inside the mesh of the BVH tree, by rays along +y through each column (x, z): a face met
    from its front is entered, from its back left, and a voxel is inside while more are entered than left (shells
    that overlap are one).  The mesh is turned about z by turn, scaled by scale and moved by shift into the grid's
    frame; the rays are carried into the mesh's frame instead.  stride takes every stride-th column."""
    import math
    import numpy
    from mathutils import Vector
    nx, ny, nz = grid["shape"]
    step = grid["step"]
    cosine, sine = math.cos(-turn), math.sin(-turn)

    def ToMesh(point):
        x, y, z = (point[0] - shift[0]) / scale, (point[1] - shift[1]) / scale, (point[2] - shift[2]) / scale
        return Vector((cosine * x - sine * y, sine * x + cosine * y, z))
    direction = ToMesh(Vector((shift[0], shift[1] + scale, shift[2])))
    direction = (direction - ToMesh(Vector(shift))).normalized()
    filled = numpy.zeros((nx, ny, nz), dtype=bool)
    start_y = grid["y0"] - step
    length = (ny + 2) * step / scale
    for i in range(0, nx, stride):
        x = grid["x0"] + i * step
        for k in range(0, nz, stride):
            z = grid["z0"] + k * step
            origin = ToMesh(Vector((x, start_y, z)))
            hits = []
            travelled = 0.0
            point = origin
            while travelled < length:
                location, normal, _, distance = tree.ray_cast(point, direction, length - travelled)
                if location is None:
                    break
                travelled += distance + 1e-6
                hits.append((travelled, 1 if normal.dot(direction) < 0 else -1))
                point = location + direction * 1e-6
            depth, entered = 0, None
            for travelled, change in hits:
                before = depth
                depth = max(0, depth + change)
                if before == 0 and depth > 0:
                    entered = travelled
                elif before > 0 and depth == 0 and entered is not None:
                    low = int((start_y + entered * scale - grid["y0"]) / step + 0.5)
                    high = int((start_y + travelled * scale - grid["y0"]) / step + 0.5)
                    filled[i, max(0, low):min(ny, high), k] = True
    return filled


def Voxelize(model, grid_path, out, hull_path=None, height=None):
    """The model's voxels in the grid: its box's middle on x 0 and y 0, its foot on z 0.  With a hull, a reference:
    scaled to height first, and turned to whichever quarter about z fits the hull best (read on every third
    column, then filled whole)."""
    import math
    import bpy
    import numpy
    from mathutils import Vector
    from mathutils.bvhtree import BVHTree
    with open(grid_path, encoding="utf-8") as file:
        grid = json.load(file)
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
    low = Vector([min(point[axis] for point in vertices) for axis in range(3)])
    high = Vector([max(point[axis] for point in vertices) for axis in range(3)])
    scale = (height / (high.z - low.z)) if height else 1.0
    answer = {"low": list(low), "high": list(high), "scale": scale, "turn_degrees": 0}

    def Placed(turn):
        # The mesh turned about its box's middle, then its middle put on x 0, y 0 and its foot on z 0.
        middle = (low + high) / 2.0
        cosine, sine = math.cos(turn), math.sin(turn)
        x, y = middle.x * scale, middle.y * scale
        return (-(cosine * x - sine * y), -(sine * x + cosine * y), -low.z * scale)
    if hull_path:
        hull = numpy.load(hull_path)
        tried = {}
        for quarter in range(4):
            turn = quarter * math.pi / 2.0
            coarse = Fill(tree, grid, turn, scale, Placed(turn), stride=3)
            columns = numpy.zeros(hull.shape, dtype=bool)
            columns[::3, :, ::3] = True
            tried[quarter] = float((coarse & hull & columns).sum()) / max(1.0, float(((coarse | hull) & columns).sum()))
        quarter = max(tried, key=tried.get)
        answer["turn_degrees"] = quarter * 90
        answer["turns_tried"] = {str(key * 90): round(value, 4) for key, value in tried.items()}
        filled = Fill(tree, grid, quarter * math.pi / 2.0, scale, Placed(quarter * math.pi / 2.0))
    else:
        filled = Fill(tree, grid, 0.0, 1.0, Placed(0.0))
    numpy.save(out, filled)
    with open(out + ".json", "w", encoding="utf-8", newline="\n") as file:
        json.dump(answer, file)


# Outside -------------------------------------------------------------------------------------------------------

def Fills(blender, model, grid, folder, hull=None, height=None):
    import numpy
    grid_path = os.path.join(folder, "grid.json")
    with open(grid_path, "w", encoding="utf-8", newline="\n") as file:
        json.dump(grid, file)
    out = os.path.join(folder, "filled-{0}.npy".format(len(os.listdir(folder))))
    command = [blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python", os.path.abspath(__file__),
               "--", "--voxelize", os.path.abspath(model), grid_path, out]
    if hull is not None:
        hull_path = os.path.join(folder, "hull.npy")
        numpy.save(hull_path, hull)
        command += ["--hull", hull_path, "--height", str(height)]
    done = subprocess.run(command, capture_output=True, text=True)
    if done.returncode != 0 or not os.path.exists(out):
        raise SystemExit("filling the model failed:\n" + (done.stdout + done.stderr)[-2000:])
    with open(out + ".json", encoding="utf-8") as file:
        return numpy.load(out), json.load(file)


def Section(filled, step):
    """A cross-section's area (m2), and its width and depth (m) across what it holds."""
    import numpy
    if not filled.any():
        return {"area_m2": 0.0, "across_m": 0.0, "deep_m": 0.0}
    xs = numpy.where(filled.any(axis=1))[0]
    ys = numpy.where(filled.any(axis=0))[0]
    return {"area_m2": round(float(filled.sum()) * step * step, 4), "across_m": round(float(xs[-1] - xs[0] + 1) * step, 3),
            "deep_m": round(float(ys[-1] - ys[0] + 1) * step, 3)}


CLOSE = 0.025         # metres: an envelope closes over gaps narrower than twice this (a vest's open front
                      # leads into the air between it and the body, 2 to 5 cm, which no outline sees)


def Grown(filled, steps, grow=True):
    """Grown (or shrunk) by steps voxels in each cross-section's plane, four ways a step."""
    import numpy
    found = filled.copy()
    for _ in range(steps):
        before = found if grow else ~found
        after = before.copy()
        after[1:, :, :] |= before[:-1, :, :]
        after[:-1, :, :] |= before[1:, :, :]
        after[:, 1:, :] |= before[:, :-1, :]
        after[:, :-1, :] |= before[:, 1:, :]
        found = after if grow else ~after
    return found


def Envelope(filled, step):
    """Each cross-section closed over gaps narrower than twice CLOSE and its holes filled: what the outside
    cannot reach from the grid's sides in its own plane.  A vest over a body is one section so, as a mesh made in
    one piece (Tripo's) is: the air between them is no hollow of the figure's."""
    import numpy
    steps = max(1, int(round(CLOSE / step)))
    closed = Grown(Grown(filled, steps), steps, grow=False) | filled
    outside = numpy.zeros_like(closed)
    outside[0, :, :] = outside[-1, :, :] = True
    outside[:, 0, :] = outside[:, -1, :] = True
    outside &= ~closed
    while True:
        grown = outside.copy()
        grown[1:, :, :] |= outside[:-1, :, :]
        grown[:-1, :, :] |= outside[1:, :, :]
        grown[:, 1:, :] |= outside[:, :-1, :]
        grown[:, :-1, :] |= outside[:, 1:, :]
        grown &= ~closed
        if (grown == outside).all():
            return ~outside
        outside = grown


def Compare(hull, grid, model, reference=None, bands=10):
    """Band by band of height, each one's mean cross-section (the model's as it is and as its envelope), the share
    of the model outside the hull and the share its envelope and the reference's hold in common."""
    import numpy
    step = grid["step"]
    envelope = Envelope(model, step)
    top = max(numpy.where(hull.any(axis=(0, 1)))[0]) + 1 if hull.any() else hull.shape[2]
    found = []
    for band in range(bands):
        start, end = int(top * band / bands), int(top * (band + 1) / bands)
        row = {"from": round(grid["z0"] - step / 2.0 + start * step, 3), "to": round(grid["z0"] - step / 2.0 + end * step, 3)}
        for name, filled in (("hull", hull), ("model", model), ("model_envelope", envelope), ("reference", reference)):
            if filled is None:
                continue
            sections = [Section(filled[:, :, k], step) for k in range(start, end)]
            row[name] = {key: round(float(sum(section[key] for section in sections)) / max(1, len(sections)), 4)
                         for key in ("area_m2", "across_m", "deep_m")}
        part = model[:, :, start:end]
        row["model_outside_hull"] = round(float((part & ~hull[:, :, start:end]).sum()) / max(1.0, float(part.sum())), 3)
        if reference is not None:
            other = reference[:, :, start:end]
            outer = envelope[:, :, start:end]
            row["model_reference_shared"] = round(float((outer & other).sum()) / max(1.0, float((outer | other).sum())), 3)
        found.append(row)
    return found


def Picture(hull, grid, model, reference, out, title=""):
    """The cross-sections at SECTIONS of the hull's height, seen from above (the figure's front down the page):
    the hull grey, the reference's outline blue, the model's magenta."""
    import numpy
    from PIL import Image, ImageDraw
    step = grid["step"]
    top = max(numpy.where(hull.any(axis=(0, 1)))[0]) + 1
    scale = 3
    tiles = []
    for share in SECTIONS:
        k = min(top - 1, int(top * share))
        width, depth = hull.shape[0], hull.shape[1]
        picture = numpy.full((depth, width, 3), 255, dtype=numpy.uint8)
        # Rows are y from the back (top of the tile) to the front (+y, the bottom): the figure faces down the page.
        picture[hull[:, :, k].T] = (215, 215, 215)

        def Edge(filled):
            inner = filled.copy()
            inner[1:, :] &= filled[:-1, :]
            inner[:-1, :] &= filled[1:, :]
            inner[:, 1:] &= filled[:, :-1]
            inner[:, :-1] &= filled[:, 1:]
            return filled & ~inner
        if reference is not None:
            picture[Edge(reference[:, :, k]).T] = (40, 110, 230)
        picture[Edge(model[:, :, k]).T] = (220, 0, 170)
        tile = Image.fromarray(picture).resize((width * scale, depth * scale), Image.NEAREST)
        canvas = Image.new("RGB", (tile.width, tile.height + 30), (255, 255, 255))
        canvas.paste(tile, (0, 30))
        ImageDraw.Draw(canvas).text((6, 8), "{0:.2f} m".format(grid["z0"] + k * step), fill=(20, 20, 20))
        tiles.append(canvas)
    laid = Image.new("RGB", (max(tile.width for tile in tiles) * 2 + 30, (max(tile.height for tile in tiles) + 10) * 3 + 40),
                     (255, 255, 255))
    ImageDraw.Draw(laid).text((10, 10), title, fill=(20, 20, 20))
    for index, tile in enumerate(tiles):
        laid.paste(tile, (10 + (index % 2) * (tile.width + 10), 40 + (index // 2) * (tile.height + 10)))
    laid.save(out, quality=90)


def Run(model, sheet_path, size, ends="as named", ground_mm=0.0, reference=None, out=None, report=None,
        blender=None, step=STEP, **reading):
    import measure
    hull, grid = Hull(sheet_path, size, ends, ground_mm, step, **reading)
    with tempfile.TemporaryDirectory() as folder:
        filled, placed = Fills(blender or measure.Blender(), model, grid, folder)
        other, other_placed = (Fills(blender or measure.Blender(), reference, grid, folder, hull, size[2])
                               if reference else (None, None))
    summary = {"grid": grid, "bands": Compare(hull, grid, filled, other), "model": placed,
               "hull_m3": round(float(hull.sum()) * step ** 3, 4), "model_m3": round(float(filled.sum()) * step ** 3, 4)}
    if reference:
        summary["reference"] = dict(other_placed, path=reference)
        summary["reference_m3"] = round(float(other.sum()) * step ** 3, 4)
    if out:
        Picture(hull, grid, filled, other, out, "cross-sections from above, the front down: hull grey, "
                + ("reference blue, " if reference else "") + "model magenta")
    if report:
        with open(report, "w", encoding="utf-8", newline="\n") as file:
            json.dump(summary, file, indent=1)
    return summary


def Main():
    if "--" in sys.argv and "--voxelize" in sys.argv:
        argv = sys.argv[sys.argv.index("--") + 1:]
        parser = argparse.ArgumentParser()
        parser.add_argument("--voxelize", nargs=3)
        parser.add_argument("--hull")
        parser.add_argument("--height", type=float)
        options = parser.parse_args(argv)
        Voxelize(*options.voxelize, hull_path=options.hull, height=options.height)
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("model")
    parser.add_argument("sheet")
    parser.add_argument("size", type=float, nargs=3)
    parser.add_argument("--reference")
    parser.add_argument("--ends", default="as named", choices=["as named", "swapped"])
    parser.add_argument("--out")
    parser.add_argument("--report")
    options = parser.parse_args()
    found = Run(options.model, options.sheet, options.size, options.ends, reference=options.reference,
                out=options.out, report=options.report)
    print(json.dumps({key: value for key, value in found.items() if key != "bands"}, indent=1))


if __name__ == "__main__":
    Main()
