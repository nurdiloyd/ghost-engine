"""Renders a model from the directions of its reference sheet and sets it
beside the sheet, the gate AnyMachine's PIPELINE.md (part 2, step 4) puts
after every build: a build that ran without errors proves nothing about how
it looks (github.com/apekshik/anymachine, MIT).

    python -I ghost-engine-source/tools/modelling/review-sheet.py --model assets/models/prop-hose-reel.glb \
        --sheet <its pictures>/hose-reel/turn.jpg \
        --out <its pictures>/hose-reel/review.jpg

The sheet is a turnaround as `nano_banana.py` draws one, on a plain light
background, in one of two layouts (LAYOUTS, the modelling pipeline's D11):
since 2026-12-20 eight views in four columns, top row the front, left end,
back and right end elevations, bottom row the top plan, the bottom plan and
three-quarter views from the front and from the back, a little above; before
it six in three columns, top row the front, left end and back elevations,
bottom row the right end elevation, the top plan and the front three-quarter
view. Each view's box is found on the sheet by where it differs from the
background. The model is rendered in Blender (Cycles, a soft grey world and
a soft sun, its own baked maps) from the same directions, the elevations and
the plans orthographic at one scale: the sheet's front view's height is the
model's height, so every other measure shows where the two differ. Each
elevation stands on its view's ground line, centred under it; a plan is
centred on its view; a three-quarter view is fitted to its view's height. The result is the sheet
on the left and the model laid out the same on the right.

The model's front is the game's north (-Z, Blender's +Y; the way
`building-from-parts.py --faces north` turns a prop); the left end is east
(+X), as the sheet's front view has it on the left.

Runs Blender itself (`--blender`, or BLENDER, or Blender 5.3's place on
Windows and /Applications on a Mac) for the renders, then lays them out
with Pillow.
"""

import argparse
import json
import math
import os
import pathlib
import subprocess
import sys
import tempfile

# The sheet's layouts (modelling-pipeline.md D11): how many columns its two rows have and its views in reading
# order.  A sheet drawn before 2026-12-20 is "3x2", six views; one drawn since is "4x2", eight: the four
# elevations over the top and bottom plans and a three-quarter view from the front and one from the back.
LAYOUTS = {
    "3x2": (3, ["front", "left", "back", "right", "top", "threequarter"]),
    "4x2": (4, ["front", "left", "back", "right", "top", "bottom", "threequarter", "rearquarter"]),
}
VIEWS = LAYOUTS["4x2"][1]
PLANS = ("top", "bottom")                       # orthographic, seen from above and from below: no ground line
QUARTERS = ("threequarter", "rearquarter")      # in perspective, fitted to their views, never measured
MEASURED = [view for view in VIEWS if view not in QUARTERS]


def ViewsOf(boxes):
    """The views of a sheet whose boxes SheetViews found, in its order: the layout with as many."""
    for _, views in LAYOUTS.values():
        if len(views) == len(boxes):
            return views
    raise SystemExit("a sheet of {0} views: it is drawn in none of the layouts ({1})".format(
        len(boxes), ", ".join(LAYOUTS)))


def Behind(direction):
    """The three-quarter view from the back on the other side: the front one's turned half round."""
    (x, y, z), up = direction
    return (-x, -y, z), up


# From the model towards the camera, in Blender's axes, and the camera's up.  The top plan has the front at its
# bottom and the bottom plan at its top, each with the left end on the left as the front view has it: the object
# seen from above as if tipped forward, from below as if tipped onto its back.
DIRECTIONS = {
    "front": ((0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
    "left": ((1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
    "back": ((0.0, -1.0, 0.0), (0.0, 0.0, 1.0)),
    "right": ((-1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
    "top": ((0.0, 0.0, 1.0), (0.0, -1.0, 0.0)),
    "bottom": ((0.0, 0.0, -1.0), (0.0, 1.0, 0.0)),
    "threequarter": ((math.sin(math.radians(35.0)) * math.cos(math.radians(22.0)),
                      math.cos(math.radians(35.0)) * math.cos(math.radians(22.0)),
                      math.sin(math.radians(22.0))), (0.0, 0.0, 1.0)),
}
DIRECTIONS["rearquarter"] = Behind(DIRECTIONS["threequarter"])
# A vehicle's sheet (--vehicle): its left side is its own left (-X, its front
# to the left of the picture), its right side its right, its plan with its
# front at the top, and the three-quarter view from its front left.
VEHICLE_DIRECTIONS = {
    "front": ((0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
    "left": ((-1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
    "back": ((0.0, -1.0, 0.0), (0.0, 0.0, 1.0)),
    "right": ((1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
    "top": ((0.0, 0.0, 1.0), (0.0, 1.0, 0.0)),
    "bottom": ((0.0, 0.0, -1.0), (0.0, 1.0, 0.0)),
    "threequarter": ((-math.sin(math.radians(35.0)) * math.cos(math.radians(22.0)),
                      math.cos(math.radians(35.0)) * math.cos(math.radians(22.0)),
                      math.sin(math.radians(22.0))), (0.0, 0.0, 1.0)),
}
VEHICLE_DIRECTIONS["rearquarter"] = Behind(VEHICLE_DIRECTIONS["threequarter"])
RENDER_SIZE = 1400


def DefaultBlender():
    if os.environ.get("BLENDER"):
        return os.environ["BLENDER"]
    if sys.platform == "win32":
        return r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe"
    return "/Applications/Blender.app/Contents/MacOS/Blender"


# Inside Blender ----------------------------------------------------------------

def ViewingGlow():
    """A lit part's emissive strength is the game's, in candelas a square metre
    (KHR_materials_emissive_strength: a lamp hundreds, STYLE.md's Glow), which
    Cycles renders as a blinding white over the part and its neighbours: the
    review shows it at its own emissive colour and a strength of 1."""
    import bpy

    for material in bpy.data.materials:
        if not material.use_nodes:
            continue
        for node in material.node_tree.nodes:
            if node.type == "BSDF_PRINCIPLED" and node.inputs["Emission Strength"].default_value > 1.0:
                node.inputs["Emission Strength"].default_value = 1.0


def MeasuredDirections(measured):
    """The five views from the directions the modelling pipeline's measure judged them from (its report's
    seen_from), and the three-quarter view from the front on the side the left view sees.  A view the measure
    left out (one the object's set hides, its "hidden": the Sand Officer's eyes from behind) keeps its own
    direction, rendered and laid nowhere; with the left view left out, the right one says which side is which."""
    directions = dict(DIRECTIONS)
    directions.update({view: DIRECTIONS[numbers.get("seen_from", view)]
                       for view, numbers in measured["views"].items()})
    (x, y, z), up = DIRECTIONS["threequarter"]
    if "left" in measured["views"] or "right" not in measured["views"]:
        side = 1.0 if directions["left"][0][0] > 0 else -1.0
    else:
        side = 1.0 if directions["right"][0][0] < 0 else -1.0
    directions["threequarter"] = ((side * abs(x), y, z), up)
    directions["rearquarter"] = Behind(directions["threequarter"])
    return directions


def RenderViews(model, folder, vehicle=False, swap_ends=False, measured_path=None, views=None):
    import bpy
    from mathutils import Matrix, Vector

    directions = dict(VEHICLE_DIRECTIONS if vehicle else DIRECTIONS)
    if swap_ends:
        # A sheet that names its ends the other way round (the modelling pipeline's measure finds which).
        directions["left"], directions["right"] = directions["right"], directions["left"]
        (x, y, z), up = directions["threequarter"]
        directions["threequarter"] = ((-x, y, z), up)
        directions["rearquarter"] = Behind(directions["threequarter"])
    if measured_path:
        with open(measured_path, encoding="utf-8") as file:
            directions = MeasuredDirections(json.load(file))
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    ViewingGlow()
    meshes = [obj for obj in bpy.context.scene.objects if obj.type == "MESH"]
    corners = [obj.matrix_world @ Vector(corner) for obj in meshes for corner in obj.bound_box]
    low = Vector([min(corner[axis] for corner in corners) for axis in range(3)])
    high = Vector([max(corner[axis] for corner in corners) for axis in range(3)])
    middle = (low + high) / 2.0
    extent = max(high - low)

    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 48
    scene.cycles.use_denoising = True
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        for kind in ("OPTIX", "CUDA"):
            try:
                preferences.compute_device_type = kind
                preferences.get_devices()
                if any(device.type == kind for device in preferences.devices):
                    for device in preferences.devices:
                        device.use = device.type == kind
                    scene.cycles.device = "GPU"
                    break
            except TypeError:
                continue
    except KeyError:
        pass
    scene.render.film_transparent = True
    scene.render.resolution_x = RENDER_SIZE
    scene.render.resolution_y = RENDER_SIZE
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.look = "None"
    world = bpy.data.worlds.new("Studio")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.75, 0.75, 0.75, 1.0)
    world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.9
    scene.world = world
    sun_data = bpy.data.lights.new("Sun", "SUN")
    sun_data.energy = 2.2
    sun_data.angle = math.radians(25.0)
    sun = bpy.data.objects.new("Sun", sun_data)
    scene.collection.objects.link(sun)
    sun.rotation_euler = (math.radians(40.0), 0.0, math.radians(150.0))

    camera_data = bpy.data.cameras.new("Camera")
    camera = bpy.data.objects.new("Camera", camera_data)
    scene.collection.objects.link(camera)
    scene.camera = camera
    pixels_per_metre = {}
    # Only the views the sheet draws (its layout's): a six-view sheet has no bottom plan to lay a render on.
    for view in views or VIEWS:
        toward, up_hint = (Vector(value) for value in directions[view])
        toward.normalize()
        forward = -toward
        right = forward.cross(up_hint).normalized()
        up = right.cross(forward)
        rotation = Matrix((right, up, -forward)).transposed()
        if view in QUARTERS:
            camera_data.type = "PERSP"
            camera_data.lens = 50.0
            distance = extent * 2.6
        else:
            camera_data.type = "ORTHO"
            camera_data.ortho_scale = extent * 1.15
            distance = extent * 3.0
            pixels_per_metre[view] = RENDER_SIZE / camera_data.ortho_scale
        camera_data.clip_end = distance * 4.0
        camera.matrix_world = Matrix.Translation(middle + toward * distance) @ rotation.to_4x4()
        scene.render.filepath = os.path.join(folder, view + ".png")
        bpy.ops.render.render(write_still=True)
    with open(os.path.join(folder, "views.json"), "w", newline="\n") as file:
        json.dump({"pixelsPerMetre": pixels_per_metre, "height": high.z - low.z}, file)


def RenderPanels(model, folder, spec_path):
    """The model from each close-up panel's place (AnyMachine: a big object
    is rendered from the camera of each close-up panel too): each panel a
    target in the model's metres, the way from it to the camera, the width
    seen and what to hide (a part's name in the model, as "glass")."""
    import bpy
    from mathutils import Matrix, Vector

    with open(spec_path, encoding="utf-8") as file:
        spec = json.load(file)
    panels = spec["panels"]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    ViewingGlow()
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 48
    scene.cycles.use_denoising = True
    try:
        preferences = bpy.context.preferences.addons["cycles"].preferences
        preferences.compute_device_type = "OPTIX"
        preferences.get_devices()
        if any(device.type == "OPTIX" for device in preferences.devices):
            for device in preferences.devices:
                device.use = device.type == "OPTIX"
            scene.cycles.device = "GPU"
    except Exception:
        pass
    scene.render.film_transparent = True
    # Each panel the shape of the sheet's cells (a 2752 by 1536 sheet's are
    # 1.19 wide to high), so what fills a cell on the sheet fills it here.
    scene.render.resolution_x = round(1000 * spec.get("aspect", 1.19))
    scene.render.resolution_y = 1000
    scene.view_settings.view_transform = "Standard"
    world = bpy.data.worlds.new("Studio")
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs["Color"].default_value = (0.75, 0.75, 0.75, 1.0)
    world.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.9
    scene.world = world
    sun_data = bpy.data.lights.new("Sun", "SUN")
    sun_data.energy = 2.2
    sun_data.angle = math.radians(25.0)
    sun = bpy.data.objects.new("Sun", sun_data)
    scene.collection.objects.link(sun)
    sun.rotation_euler = (math.radians(40.0), 0.0, math.radians(150.0))
    camera_data = bpy.data.cameras.new("Camera")
    camera_data.type = "ORTHO"
    camera = bpy.data.objects.new("Camera", camera_data)
    scene.collection.objects.link(camera)
    scene.camera = camera
    meshes = [obj for obj in scene.objects if obj.type == "MESH"]
    for index, panel in enumerate(panels):
        for obj in meshes:
            obj.hide_render = any(part in obj.name for part in panel.get("hide", []))
        toward = Vector(panel["toward"]).normalized()
        forward = -toward
        up_hint = Vector(panel.get("up", (0.0, 0.0, 1.0)))
        right = forward.cross(up_hint).normalized()
        up = right.cross(forward)
        rotation = Matrix((right, up, -forward)).transposed()
        # A panel may have a shape of its own (the toolbox's 4:5, 16:9, 3:2), its
        # width always across the picture.
        scene.render.resolution_x = round(1000 * panel.get("aspect", spec.get("aspect", 1.19)))
        camera_data.sensor_fit = "HORIZONTAL"
        camera_data.ortho_scale = panel["width"]
        camera_data.clip_end = 200.0
        camera.matrix_world = Matrix.Translation(Vector(panel["target"]) + toward * 40.0) @ rotation.to_4x4()
        scene.render.filepath = os.path.join(folder, "panel-{0}.png".format(index))
        bpy.ops.render.render(write_still=True)
    with open(os.path.join(folder, "views.json"), "w", newline="\n") as file:
        json.dump({"panels": len(panels)}, file)


# Outside ---------------------------------------------------------------------------

def ComposePairs(spec_path, folder, out):
    """Close-ups drawn one a picture (the air tanks', plan G81): each panel's
    own picture (the spec's "image", beside the spec) and the model rendered
    from its camera, side by side, the pairs in two columns."""
    from PIL import Image

    with open(spec_path, encoding="utf-8") as file:
        panels = json.load(file)["panels"]
    side = 640
    gap = 16
    columns = 2
    rows = (len(panels) + columns - 1) // columns
    review = Image.new("RGB", (columns * (2 * side + gap) + (columns + 1) * 3 * gap, rows * (side + gap) + gap),
                       (200, 200, 202))
    for index, panel in enumerate(panels):
        left = 3 * gap + (index % columns) * (2 * side + 4 * gap)
        top = gap + (index // columns) * (side + gap)
        drawn = Image.open(os.path.join(os.path.dirname(spec_path), panel["image"])).convert("RGB")
        drawn.thumbnail((side, side))
        review.paste(drawn, (left + (side - drawn.width) // 2, top + (side - drawn.height) // 2))
        render = Image.open(os.path.join(folder, "panel-{0}.png".format(index))).convert("RGBA")
        render.thumbnail((side, side))
        review.paste(render, (left + side + gap + (side - render.width) // 2, top + (side - render.height) // 2), render)
    review.save(out, quality=90)
    print(json.dumps({"saved": str(out), "panels": len(panels)}))


def ComposePanels(sheet_path, folder, out):
    """The close-up sheet on the left, and on the right the model's panels
    laid in its three-by-two cells, each fitted to its cell."""
    from PIL import Image

    sheet = Image.open(sheet_path).convert("RGB")
    # A plain studio grey: a sheet's corner may be a part of the machine.
    laid = Image.new("RGB", sheet.size, (200, 200, 202))
    cell_width, cell_height = sheet.width // 3, sheet.height // 2
    for index in range(6):
        path = os.path.join(folder, "panel-{0}.png".format(index))
        if not os.path.exists(path):
            continue
        render = Image.open(path).convert("RGBA")
        scale = min((cell_width - 24) / render.width, (cell_height - 24) / render.height)
        render = render.resize((round(render.width * scale), round(render.height * scale)), Image.LANCZOS)
        left = (index % 3) * cell_width + (cell_width - render.width) // 2
        top = (index // 3) * cell_height + (cell_height - render.height) // 2
        laid.paste(render, (left, top), render)
    review = Image.new("RGB", (sheet.width * 2 + 8, sheet.height), (200, 40, 40))
    review.paste(sheet, (0, 0))
    review.paste(laid, (sheet.width + 8, 0))
    review.save(out, quality=90)
    print(json.dumps({"saved": str(out), "panels": 6}))

def ObjectRows(counts, gap=24, thin=2, tallest_thin=20):
    """The rows of a view's cell the object stands in, given how many pixels each row has drawn: the longest run
    of rows over 6 pixels, gaps under `gap` bridged, so a label written under the view (the crew post's sheet,
    plan G82) is no part of it; then grown up and down over rows drawn thinner, as a thin part is (the crew
    post's antenna is 6 pixels wide), when that thin part is at least `tallest_thin` rows tall, so a sheet with
    none keeps the box it had."""
    import numpy

    def Runs(flags):
        found, start, last = [], None, None
        for index in numpy.where(flags)[0]:
            if start is None:
                start = last = int(index)
            elif index - last > gap:
                found.append((start, last + 1))
                start = last = int(index)
            else:
                last = int(index)
        if start is not None:
            found.append((start, last + 1))
        return found

    runs = Runs(counts > 6)
    if not runs:
        return numpy.array([], dtype=int)
    first, last = max(runs, key=lambda run: run[1] - run[0])
    drawn = counts > thin
    top = first
    while top > 0 and drawn[top - 1]:
        top -= 1
    if first - top >= tallest_thin:
        first = top
    bottom = last
    while bottom < len(counts) and drawn[bottom]:
        bottom += 1
    if bottom - last >= tallest_thin:
        last = bottom
    return numpy.arange(first, last)


def SheetViews(sheet, hidden=(), layout=None):
    """The views' boxes on the sheet, in its order (ViewsOf names them), and its background.  A view the object's
    set hides (Sands' Sand Officer's eyes from behind, under its head: object.json's "hidden_views") has no box,
    None in its place: its cell is read by the layout alone, empty or not, and every other cell as it would be.
    layout is the sheet's (LAYOUTS: object.json's "sheet_layout", which the sheet step records from the prompt it
    drew with); with none, a sheet whose views are found apart is read by their count, six or eight, and one read
    by its cells is read as the six-view sheets drawn before the bottom plan was asked for."""
    import numpy

    pixels = numpy.asarray(sheet.convert("RGB")).astype(int)
    background = numpy.median(pixels[5:40, 5:40].reshape(-1, 3), axis=0)
    drawn = numpy.abs(pixels - background).sum(axis=2) > 45

    def Runs(flags, shortest):
        runs, start = [], None
        for index, flag in enumerate(list(flags) + [False]):
            if flag and start is None:
                start = index
            if not flag and start is not None:
                if index - start >= shortest:
                    runs.append((start, index))
                start = None
        return runs

    # A figure whose head floats over its body (Sands' Sand Officer, D251) is drawn with a band of background
    # across its views between the two, the heads of a row of views level: a gap of rows that narrow is no gap
    # between two rows of views, which lie far further apart, and is bridged.
    bands = []
    for top, bottom in Runs(drawn.any(axis=1), 20):
        if bands and top - bands[-1][1] < max(24, int(0.02 * drawn.shape[0])):
            bands[-1] = (bands[-1][0], bottom)
        else:
            bands.append((top, bottom))
    boxes, counts = [], []
    for top, bottom in (bands if not hidden else []):
        columns = []
        # A column is a view's where more than a few of the row's pixels are drawn: a view's contact shadow on the
        # ground, a thin band a few pixels high, reaches out to its neighbour's (the office campus's outpost, its
        # front's shadow running into its left view's) and would join them into one.
        least = max(6, int(0.03 * (bottom - top)))
        for left, right in Runs(drawn[top:bottom].sum(axis=0) > least, 20):
            if columns and left - columns[-1][1] < 60:
                columns[-1] = (columns[-1][0], right)
            else:
                columns.append((left, right))
        for left, right in columns:
            rows = numpy.where(drawn[top:bottom, left:right].any(axis=1))[0]
            boxes.append((left, top + int(rows[0]), right, top + int(rows[-1]) + 1))
        counts.append(len(columns))
    # Found apart, the views are the layout's when there are as many as it has; with no layout given, six in any
    # rows are the six-view sheet's, as they always were, and eight in two rows of four the eight-view sheet's.
    if layout is not None:
        found = len(boxes) == len(LAYOUTS[layout][1])
    else:
        found = len(boxes) == 6 or counts == [4, 4]
    if not found:
        # A shaded background (a studio's falloff) reads as drawn all over:
        # then each cell of the layout's grid is read against the colour
        # round its own edge.  So is a sheet with a view its set hides,
        # whose views the bands of rows cannot tell apart.
        boxes = []
        height, width = drawn.shape
        across, views = LAYOUTS[layout or "3x2"]
        for row in range(2):
            for column in range(across):
                if views[row * across + column] in hidden:
                    boxes.append(None)
                    continue
                top, bottom = row * height // 2, (row + 1) * height // 2
                left, right = column * width // across, (column + 1) * width // across
                cell = pixels[top:bottom, left:right]
                edge = numpy.concatenate([cell[:12].reshape(-1, 3), cell[-12:].reshape(-1, 3),
                                          cell[:, :12].reshape(-1, 3), cell[:, -12:].reshape(-1, 3)])
                inside = numpy.abs(cell - numpy.median(edge, axis=0)).sum(axis=2) > 60
                # A floating head's gap, a few per cent of the cell, is bridged; a label further under is not.
                rows = ObjectRows(inside.sum(axis=1), gap=max(24, int(0.05 * (bottom - top))))
                if len(rows):
                    columns = numpy.where(inside[rows[0]:rows[-1] + 1].sum(axis=0) > 6)[0]
                else:
                    columns = rows
                if not len(rows) or not len(columns):
                    raise SystemExit("an empty cell on the sheet at row {0}, column {1}".format(row, column))
                boxes.append((left + int(columns[0]), top + int(rows[0]), left + int(columns[-1]) + 1,
                              top + int(rows[-1]) + 1))
    return boxes, tuple(int(value) for value in background)


def Compose(sheet_path, folder, out, given_boxes=None, fit_top=False, measured_path=None, hidden=(), against=None,
            layout=None):
    """The sheet on the left and the model's renders (in folder) laid the same on the right; with `against`, a
    folder of another model's renders, that model's laid in the sheet's place on the left: the full model beside
    the one cut from it (the modelling pipeline's optimize)."""
    from PIL import Image

    sheet = Image.open(sheet_path).convert("RGB")
    boxes, background = SheetViews(sheet, hidden, layout) if given_boxes is None else (given_boxes, None)
    if background is None:
        background = tuple(int(value) for value in sheet.getpixel((10, 10)))
    measured = None
    if measured_path:
        with open(measured_path, encoding="utf-8") as file:
            measured = json.load(file)
    laid = Lay(sheet, boxes, background, folder, fit_top, measured)
    left = sheet if against is None else Lay(sheet, boxes, background, against, fit_top, measured)
    review = Image.new("RGB", (sheet.width * 2 + 8, sheet.height), (200, 40, 40))
    review.paste(left, (0, 0))
    review.paste(laid, (sheet.width + 8, 0))
    review.save(out, quality=90)
    print(json.dumps({"saved": str(out), "views": dict(zip(ViewsOf(boxes), boxes)),
                      "against": bool(against)}))


def Lay(sheet, boxes, background, folder, fit_top, measured):
    """The renders in folder laid on a picture the sheet's size, each where its view is on the sheet."""
    from PIL import Image

    with open(os.path.join(folder, "views.json")) as file:
        measures = json.load(file)
    # The front's height is the object's, or, where its set hides the front, the first elevation's that is drawn.
    named = dict(zip(ViewsOf(boxes), boxes))
    front_box = next(named[view] for view in ("front", "back", "left", "right") if named[view] is not None)
    sheet_pixels_per_metre = (front_box[3] - front_box[1]) / measures["height"]
    laid = Image.new("RGB", sheet.size, background)
    for view, box in named.items():
        if box is None:
            # A view its set hides is drawn on neither side.
            continue
        render = Image.open(os.path.join(folder, view + ".png")).convert("RGBA")
        render = render.crop(render.getchannel("A").getbbox())
        placed = (measured or {}).get("views", {}).get(view, {}).get("laid")
        if placed:
            # Where the measure laid the model's silhouette on the full-size sheet, at its scale and nudge, turned
            # as it turned a plan drawn turned: the picture shows what was judged (a plan drawn turned and laid
            # upright at the front's scale ran off the sheet into the views over it, the Sand Kart's, G85 b).
            factor = sheet.width / measured["sheet_size"][0]
            for _ in range(placed.get("turns", 0) % 4):
                render = render.transpose(Image.ROTATE_90)
            render = render.resize((max(1, round(placed["width"] * factor)), max(1, round(placed["height"] * factor))),
                                   Image.LANCZOS)
            laid.paste(render, (round(placed["x"] * factor), round(placed["y"] * factor)), render)
            continue
        if view in QUARTERS or (view in PLANS and fit_top):
            scale = min((box[3] - box[1]) / render.height, (box[2] - box[0]) / render.width)
        else:
            scale = sheet_pixels_per_metre / measures["pixelsPerMetre"][view]
        render = render.resize((max(1, round(render.width * scale)), max(1, round(render.height * scale))),
                               Image.LANCZOS)
        centre_x = (box[0] + box[2]) // 2
        if view in PLANS or view in QUARTERS:
            place = (centre_x - render.width // 2, (box[1] + box[3]) // 2 - render.height // 2)
        else:
            place = (centre_x - render.width // 2, box[3] - render.height)
        laid.paste(render, place, render)
    return laid


def Main():
    if "--render" in sys.argv:
        arguments = sys.argv[sys.argv.index("--") + 1:]
        if "--panels" in arguments:
            RenderPanels(arguments[1], arguments[2], arguments[arguments.index("--panels") + 1])
        else:
            measured_path = arguments[arguments.index("--measured") + 1] if "--measured" in arguments else None
            views = arguments[arguments.index("--views") + 1].split(",") if "--views" in arguments else None
            RenderViews(arguments[1], arguments[2], "--vehicle" in arguments, "--swap-ends" in arguments,
                        measured_path, views)
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--model", required=True)
    parser.add_argument("--sheet", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--vehicle", action="store_true",
                        help="the sheet is a vehicle's: its left side its own left, its plan's front at the top")
    parser.add_argument("--panels", help="a close-up sheet's panels (a JSON file: each panel's target, the way "
                                         "to the camera, the width seen, what to hide): the model rendered from "
                                         "each, laid in the sheet's three-by-two cells")
    parser.add_argument("--boxes", help="the views' boxes on the sheet in its order, six or eight, read by hand "
                                        "where the background is too shaded to find them: x0,y0,x1,y1;... in its "
                                        "pixels")
    parser.add_argument("--layout", choices=sorted(LAYOUTS),
                        help="how the sheet lays its views (object.json's \"sheet_layout\"): 3x2, six views, or "
                             "4x2, eight, the bottom plan and a back three-quarter view among them; read by the "
                             "views' count when left out")
    parser.add_argument("--swap-ends", action="store_true",
                        help="the sheet calls the other end its left: its left view is rendered from the right")
    parser.add_argument("--measured", help="the modelling pipeline's measure report (measure.json): the five views "
                                           "rendered from the directions it judged them from and laid where it "
                                           "laid the model, at its scale, a plan drawn turned turned the same")
    parser.add_argument("--hidden", nargs="*", default=[], choices=MEASURED,
                        help="views the object's set hides (object.json's \"hidden_views\"): no box, nothing laid")
    parser.add_argument("--against", help="another model, the full one --model was cut from: rendered the same and "
                                          "laid in the sheet's place on the left, the two side by side")
    parser.add_argument("--blender", default=DefaultBlender())
    options = parser.parse_args()
    if options.against and options.panels:
        raise SystemExit("--against lays the sheet's views, not a close-up sheet's panels")
    boxes = None
    if options.boxes:
        boxes = [tuple(int(value) for value in box.split(",")) for box in options.boxes.split(";")]
        if len(boxes) not in [len(views) for _, views in LAYOUTS.values()]:
            raise SystemExit("--boxes needs six boxes or eight")
    with tempfile.TemporaryDirectory() as folder, tempfile.TemporaryDirectory() as against:
        extra = (["--vehicle"] if options.vehicle else []) + (["--swap-ends"] if options.swap_ends else [])
        if options.measured:
            extra += ["--measured", str(pathlib.Path(options.measured).resolve())]
        if options.panels:
            extra = ["--panels", str(pathlib.Path(options.panels).resolve())]
        else:
            # Only the views the sheet draws are rendered: read its layout first.
            from PIL import Image
            found = boxes or SheetViews(Image.open(options.sheet).convert("RGB"), options.hidden, options.layout)[0]
            extra += ["--views", ",".join(ViewsOf(found))]
        for model, into in [(options.model, folder)] + ([(options.against, against)] if options.against else []):
            done = subprocess.run([options.blender, "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                                   str(pathlib.Path(__file__).resolve()), "--", "--render",
                                   str(pathlib.Path(model).resolve()), into] + extra,
                                  capture_output=True, text=True)
            if done.returncode != 0 or not os.path.exists(os.path.join(into, "views.json")):
                sys.stderr.write(done.stdout[-3000:] + done.stderr[-3000:])
                raise SystemExit("the renders failed")
        if options.panels:
            with open(options.panels, encoding="utf-8") as file:
                paired = all("image" in panel for panel in json.load(file)["panels"])
            # Panels drawn one a picture are laid each beside its own.
            if paired:
                ComposePairs(options.panels, folder, options.out)
            else:
                ComposePanels(options.sheet, folder, options.out)
        else:
            # A vehicle's sheet draws its plan smaller than its elevations:
            # fitted.
            Compose(options.sheet, folder, options.out, boxes, options.vehicle, options.measured, options.hidden,
                    against if options.against else None, options.layout)


Main()
