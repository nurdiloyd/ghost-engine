"""The measuring gate (modelling-pipeline.md; made in Sands, its plan D244, G82 b): a model's outlines against its
overall sheet's, in millimetres.

The overall sheet's orthographic views (front, left, back, right, the top plan and, on a sheet drawn since
2026-12-20, the bottom plan) are found on its full-size draft, each one's scale read off its own size (an
elevation's height is the object's height, a plan's width its length).  The bottom plan is judged as the top one
is, by its outer outline: it is the top's footprint seen from below, a second reading of the same outline. The model is rendered in Blender as a flat silhouette from each view's direction at that view's own
scale, laid on it (standing on its ground line, centred, then nudged a few pixels to where it fits best), and
the two outlines are compared point by point: for every point of one outline, the distance to the nearest of
the other's.  A view's deviation is the 95th percentile of those distances, both ways, in millimetres; the
drawing's contact shadow is left out by ignoring a band at the ground.

    python -I ghost-engine-source/tools/modelling/measure.py --model <glb> --sheet <full sheet> --size L D H \
        [--out <overlay.jpg>] [--json <report.json>] [--ground-mm 30]

The overlay shows each view with the model's outline on it, where it lies within the tolerance in magenta and
beyond it in red.  Also `Outline`: half widths of a round part read off one view at heights, for a build
script's lathe (pipeline.py outline).
"""
import argparse
import importlib.util
import json
import math
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
# The views measured, in the sheet's order: the elevations and the plans, the bottom plan on a sheet drawn since
# 2026-12-20 (modelling-pipeline.md D11).
ELEVATIONS = ["front", "left", "back", "right", "top", "bottom"]
PLANS = ("top", "bottom")
# From the model towards the camera and the camera's up, the model facing +Y (north), as review-sheet.py's: the top
# plan with the front at its bottom, the bottom plan with the front at its top, each with the left end on the left.
DIRECTIONS = {
    "front": ((0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
    "left": ((1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
    "back": ((0.0, -1.0, 0.0), (0.0, 0.0, 1.0)),
    "right": ((-1.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
    "top": ((0.0, 0.0, 1.0), (0.0, -1.0, 0.0)),
    "bottom": ((0.0, 0.0, -1.0), (0.0, 1.0, 0.0)),
}
DRAWN = 60            # a pixel differs from the background by more than this (summed over R, G, B): drawn
FLAT = 3.0            # an elevation this many times wider than high takes its scale from its width ...
FEW_ROWS = 150        # ... when it is drawn fewer pixels high than this: a pixel of it is more than 0.7 % of it
CHROMA_PLAN, DARK_PLAN = 20, 250   # the plan's soft shadow on the ground is no part of it
BANDS = 10            # each view's outline is judged in ten bands: by height on an elevation, along the length on
                      # the plan, so a fault in one part (a head, a foot) is not lost in the whole outline
EXTENT = 200          # a view's box is read where it differs this much: its shadows and dust are left out
CHROMA_EXTENT = 40    # ... and, over its top, where it has this much more colour than the background (a lit lamp)
PALE_PLAN = 30        # ... or lighter than the background by this much (R + G + B): a white part (the Sand Kart's
                      # nozzle) is drawn, where the plan's shadow is darker
CLOSE = 3             # pixels an elevation's mask is closed by before its pale holes are filled
HOLE_PALE = 25        # a hole inside an elevation this much lighter, or more coloured, than the background on the
                      # mean is drawn, only pale (a highlight, a glow): filled
SCALES = [0.9 + 0.01 * step for step in range(21)]   # the plan's scale is fitted within these
NUDGE = 0.015         # the most the model is nudged to fit, as a share of the view's size
MARGIN = 40           # pixels round each view's box
MARGIN_PLAN = 100     # ... and round the plan's, whose box can miss a pale end (the Sand Kart's white nozzle)
THIN = 100            # a thin part's pixels differ less than EXTENT: a 6 px antenna's edges are soft
WHOLE_REACH = 0.7     # metres: how far a solid object's strongly drawn parts reach over its pale ones (a
                      # building's screen band, 1.25 m high, between its cap and its walls)
WHOLE_CLOSE = 0.3     # metres: the gaps a solid object's drawing is closed over (its pale band's sky)


# Inside Blender ------------------------------------------------------------------------------------------------

def RenderSilhouettes(model, folder, request_path):
    """Each view a flat white silhouette on transparency, at the pixels a metre and the size asked."""
    import bpy
    from mathutils import Matrix, Vector

    with open(request_path, encoding="utf-8") as file:
        request = json.load(file)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=model)
    scene = bpy.context.scene
    meshes = [obj for obj in scene.objects if obj.type == "MESH"]
    points = [obj.matrix_world @ vertex.co for obj in meshes for vertex in obj.data.vertices]
    low = Vector([min(point[axis] for point in points) for axis in range(3)])
    high = Vector([max(point[axis] for point in points) for axis in range(3)])
    middle = (low + high) / 2.0
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "FLAT"
    scene.display.shading.color_type = "SINGLE"
    scene.display.shading.single_color = (1.0, 1.0, 1.0)
    scene.display.render_aa = "OFF"
    scene.render.film_transparent = True
    scene.view_settings.view_transform = "Standard"
    camera_data = bpy.data.cameras.new("Camera")
    camera_data.type = "ORTHO"
    camera = bpy.data.objects.new("Camera", camera_data)
    scene.collection.objects.link(camera)
    scene.camera = camera
    answer = {"low": list(low), "high": list(high)}
    for name, wanted in request["views"].items():
        toward, up_hint = (Vector(value) for value in DIRECTIONS[wanted["direction"]])
        forward = -toward
        right = forward.cross(up_hint).normalized()
        up = right.cross(forward)
        camera_data.ortho_scale = max(wanted["width"], wanted["height"]) / wanted["pixelsPerMetre"]
        camera_data.clip_end = 100.0
        camera.matrix_world = Matrix.Translation(middle + toward * 20.0) @ Matrix((right, up, -forward)).transposed().to_4x4()
        scene.render.resolution_x = wanted["width"]
        scene.render.resolution_y = wanted["height"]
        scene.render.filepath = os.path.join(folder, name.replace(":", "-") + ".png")
        bpy.ops.render.render(write_still=True)
    with open(os.path.join(folder, "silhouettes.json"), "w", newline="\n") as file:
        json.dump(answer, file)


# Outside -------------------------------------------------------------------------------------------------------

def Blender():
    import project
    return project.Blender()


REVIEW_SHEET = {}


def ReviewSheet():
    """review-sheet.py's functions and names (beside this file), loaded once."""
    if not REVIEW_SHEET:
        spec = importlib.util.spec_from_file_location("review_sheet_views", os.path.join(HERE, "review-sheet.py"))
        with open(spec.origin, encoding="utf-8") as file:
            source = file.read()
        # Only its functions: the file runs Main() when it is loaded.
        namespace = {"__name__": "review_sheet_views"}
        exec(compile(source.replace("\nMain()\n", "\n"), spec.origin, "exec"), namespace)
        REVIEW_SHEET.update(namespace)
    return REVIEW_SHEET


def SheetViews(sheet, hidden=(), layout=None):
    """review-sheet.py's view finding, the boxes in the sheet's order (six or eight, ViewsOf names them), None for
    a view the object's set hides."""
    return ReviewSheet()["SheetViews"](sheet, hidden, layout)


def ViewsOf(boxes):
    """The views of the boxes SheetViews found, in the sheet's order (review-sheet.py's LAYOUTS)."""
    return ReviewSheet()["ViewsOf"](boxes)


LAYOUTS = ("3x2", "4x2")     # review-sheet.py's: six views, and eight with the bottom plan (D11)


def ReadAs(data):
    """How an object's sheet is read, from its object.json: its own "drawn" threshold, "hole_differs", "solid",
    "hidden_views" and "sheet_layout", as Calibrate takes them; the views, the grid and the outline read it as the
    measure does."""
    return {"drawn_threshold": data.get("drawn", DRAWN), "hole_differs": data.get("hole_differs"),
            "whole": data.get("solid", False), "hidden": data.get("hidden_views", []),
            "layout": data.get("sheet_layout")}


def Calibrate(sheet, size, ground_mm, drawn_threshold=DRAWN, hole_differs=None, whole=False, hidden=(), layout=None):
    """Each orthographic view's box, its pixels a metre and its mask of what is drawn.  drawn_threshold is DRAWN unless
    an object says otherwise (object.json's "drawn"): a sheet whose white parts are drawn a shade off its light grey
    background (the Sand Kart's nozzle, stripes and hose, 20 to 30 off) is read at a lower one.  hole_differs
    (object.json's "hole_differs", none unless it says) fills, besides the pale holes, every hole inside an
    elevation that differs from the background by as much on the mean (R + G + B), lighter or darker: such a sheet's
    white paint is 7 to 25 off the background, the background through a real gap 0 to 3.  A solid object (whole,
    object.json's "solid": no gap through it, as a building) is compared by its outer outline on every view, as the
    plan always is: what is drawn pale on it (a screen's sky, a white spoon) reads as background and would open
    holes in its drawing.  A view the object's set hides (hidden, object.json's "hidden_views": the Sand Officer's
    eyes from behind, under its head) has no box and is left out of what it answers.  layout is the sheet's
    (object.json's "sheet_layout"), read by its views' count when None.  The bottom plan, on a sheet that draws
    one, is read as the top plan is."""
    import numpy
    boxes, _ = SheetViews(sheet, hidden, layout)
    pixels = numpy.asarray(sheet.convert("RGB")).astype(int)
    length, depth, height = size
    views = {}
    for view, box in zip(ViewsOf(boxes), boxes):
        if view not in ELEVATIONS or box is None:
            continue
        x0, y0, x1, y1 = box
        plan = view in PLANS
        margin = MARGIN_PLAN if plan else MARGIN
        left, top = max(0, x0 - margin), max(0, y0 - margin)
        right, bottom = min(pixels.shape[1], x1 + margin), min(pixels.shape[0], y1 + margin)
        region = pixels[top:bottom, left:right]
        ring = numpy.concatenate([region[:8].reshape(-1, 3), region[-8:].reshape(-1, 3),
                                  region[:, :8].reshape(-1, 3), region[:, -8:].reshape(-1, 3)])
        background = numpy.median(ring, axis=0)
        difference = numpy.abs(region - background).sum(axis=2)
        if plan:
            # From above the object's soft shadow lies all round it (and from below the one an image draws all the
            # same), grey as the background and darker: there
            # what is drawn is what has colour, or is far darker than any shadow.
            chroma = region.max(axis=2) - region.min(axis=2)
            pale = region.sum(axis=2) - background.sum() > PALE_PLAN
            drawn = (chroma > CHROMA_PLAN) | (difference > DARK_PLAN) | pale
        else:
            ring_chroma = numpy.median(ring.max(axis=1) - ring.min(axis=1))
            drawn = difference > drawn_threshold
        # The view's own box, read again where it differs strongly, opened wide, so a contact shadow or a streak
        # of dust on the ground does not widen it; an elevation's sides read above its ground band.
        solid = Open(difference > EXTENT, 6)
        if not solid.any():
            # A view drawn only pale (the Sand Officer's white eyes seen from the side, a thin dark rim round them)
            # has nothing that differs strongly: its box is read where it is drawn at all.
            solid = Open(drawn, 6)
        # Only the object's own rows: a label written under the view is dropped, and a thin part over or under
        # its body, gone in the wide opening (the crew post's antenna, 6 pixels wide), is kept from a light one
        # (review-sheet.py's ObjectRows, plan G82).
        thin = Open(difference > THIN, 1)
        # The body's rows are its strongly drawn ones, and, for a sheet read at a lower threshold (object.json's
        # "drawn"), its pale ones too: the Sand Kart's white nozzle would otherwise part its body from its wheels.
        body_rows = solid if drawn_threshold >= DRAWN else solid | Open(difference > drawn_threshold, 6)
        # From above, the plan's soft shadow lies round it as a thin part would: no plan is grown.
        # The gap under a floating head (Sands' Sand Officer, D251) is a few per cent of the view and is bridged.
        kept = ObjectRows(body_rows.sum(axis=1), thin.sum(axis=1) if not plan else numpy.zeros(len(thin), int),
                          gap=max(24, int(0.05 * region.shape[0])))
        outside = numpy.ones(solid.shape[0], dtype=bool)
        outside[kept] = False
        solid[outside] = False
        thin_part = numpy.zeros(solid.shape, dtype=bool)
        if len(kept):
            body = numpy.where(solid.any(axis=1))[0]
            beyond = numpy.zeros(solid.shape[0], dtype=bool)
            beyond[kept] = True
            if len(body):
                beyond[body[0]:body[-1] + 1] = False
            thin_part[beyond] = thin[beyond]
            solid |= thin_part
        if plan:
            # A white part reaches out as far as the plan's box: it is lighter than the background, its shadow darker.
            solid = solid | Open(pale, 6)
        rows = numpy.where(solid.any(axis=1))[0]
        if not len(rows):
            raise SystemExit("nothing drawn in the {0} view".format(view))
        first = int(rows[0])
        area = solid
        if not plan:
            # A lit lamp at the top (the plot stake's lens) is pale and strongly coloured, and differs from a light
            # background by less than EXTENT: the box reaches up over what has colour, row by row, as long as each
            # row has some, so the view's top, and with it its scale, is the object's own.
            coloured = Open((region.max(axis=2) - region.min(axis=2)) - ring_chroma > CHROMA_EXTENT, 6)
            reached = first
            while reached > 0 and coloured[reached - 1].any():
                reached -= 1
            if reached < first:
                solid = solid.copy()
                solid[reached:first] |= coloured[reached:first]
                first = reached
            # A rounded top lit pale (the campus tank's dome) fades under EXTENT well inside its drawing, more on one
            # view than another (9 to 25 rows at the top, 27 down its lit shoulder on the tank's four): in the
            # view's upper half, where no shadow or dust lies on the ground, what is drawn and joins the body is
            # the body's, so every elevation's top, and with it its scale, is the drawing's own, and the top's
            # outline is read where it is drawn.  What runs on to the edge of the view's region is no part of the
            # object's, and is left.  Read at DRAWN whatever the sheet's own threshold: a sheet read lower (the Sand
            # Kart's, at 10) has a soft pale halo there that is no part of it.
            upper = (first + int(rows[-1])) // 2
            faint = Open(difference[:upper] > max(drawn_threshold, DRAWN), 2) | solid[:upper]
            joined = solid[:upper].copy()
            for _ in range(256):
                grown = Dilate(joined, 1) & faint
                if (grown == joined).all():
                    break
                joined = grown
            reaches = numpy.where(joined.any(axis=1))[0]
            if len(reaches) and reaches[0] > 0:
                solid = solid.copy()
                solid[:upper] |= joined
                first = min(first, int(reaches[0]))
            # The object's area, where what is drawn is kept, has its coloured parts too, all down the lamp.
            area = solid | coloured
            if drawn_threshold < DRAWN:
                # What is drawn at the lower threshold is the object's too (a pale hose standing off the body).
                area = area | Open(difference > drawn_threshold, 6)
        y0, y1 = top + first, top + int(rows[-1]) + 1
        turned = False
        if plan:
            first, last = Span(solid.sum(axis=0), solid.shape[0])
            x0, x1 = left + first, left + last
            # A plan may be drawn turned a quarter round, its depth across the picture (the Sand Kart's, its
            # nozzle to the right): its box's shape says which, against the object's length and depth.
            aspect = (x1 - x0) / max(1, y1 - y0)
            turned = abs(math.log(aspect * length / depth)) < abs(math.log(aspect * depth / length))
            pixels_per_metre = (x1 - x0) / (depth if turned else length)
        else:
            pixels_per_metre = (y1 - y0) / height
            band = int((y1 - top) - ground_mm / 1000.0 * pixels_per_metre)
            spanned = solid
            if drawn_threshold < DRAWN:
                # Read at a lower threshold, a pale end (the Sand Kart's white nozzle) is the object's too: its sides
                # are read where it is drawn, or the model is centred on less than its whole length.
                spanned = solid | Open(difference > drawn_threshold, 6)
            first, last = Span(spanned[:band].sum(axis=0), band)
            x0, x1 = left + first, left + last
            # A flat object (a forecourt's slab, 9 m by 0.3) is drawn a few pixels high: a pixel of its height is
            # a few per cent of its scale, a pixel of its width a fraction of one.  Where the view is far wider than
            # high and its height is too few pixels to be read true, its width sets the scale (the length on the
            # front and back, the depth on the ends), and its ground band follows.  A long view drawn tall enough
            # keeps its height's: its width may take in what stands off its ends (the archive's doors, 4.6 %).
            wide = length if view in ("front", "back") else depth
            if (x1 - x0) > FLAT * (y1 - y0) and (y1 - y0) < FEW_ROWS and wide > 0:
                pixels_per_metre = (x1 - x0) / wide
                band = int((y1 - top) - ground_mm / 1000.0 * pixels_per_metre)
                first, last = Span(spanned[:band].sum(axis=0), band)
                x0, x1 = left + first, left + last
        # What is drawn, kept only where it joins the object: a streak of shadow or dust beyond it is not drawn.
        # A solid object's pale parts (a screen's sky) run out to its ends, where the background reaches in: its
        # strongly drawn parts are bridged over them before the holes are filled.
        reach = WHOLE_REACH if whole else 0.025
        mask = Open(drawn, 2) & Filled(Dilate(area, int(reach * pixels_per_metre)))
        if whole:
            # A gap left by what is drawn too pale to tell from the background (a band of sky) is closed over
            # before the holes are filled, so the outer outline is the object's.
            close = int(WHOLE_CLOSE * pixels_per_metre)
            mask = Erode(Dilate(mask, close), close)
        if plan or whole:
            # From above the object covers its own inside, lit and shaded in ways no outline follows: the plan
            # is compared by its outer outline alone.
            mask = Filled(mask)
        else:
            lighter = region.sum(axis=2) - background.sum()
            more_coloured = (region.max(axis=2) - region.min(axis=2)) - ring_chroma
            # A crack a few pixels wide across a glow (where its pink meets its lavender) is sealed first, so it is a
            # hole and no notch: closing by CLOSE pixels moves no outline more than a concave corner's few pixels.
            mask = FilledPale(Erode(Dilate(mask, CLOSE), CLOSE), lighter, more_coloured,
                              difference if hole_differs else None, hole_differs)
            # A thin part is narrower than the opening above keeps (the crew post's antenna, 6 px, lost on its left
            # and back views): it is drawn as the light opening read it (Sands' 7ccd2738).
            mask |= thin_part
        views[view] = {"box": (x0, y0, x1, y1), "origin": (left, top), "pixelsPerMetre": pixels_per_metre,
                       "mask": mask, "solid": whole, "turned": turned,
                       "ground": (y1 - top) if not plan else None,
                       "ignoreBelow": (y1 - top - ground_mm / 1000.0 * pixels_per_metre) if not plan else None}
    return views


def ObjectRows(counts, thin_counts, gap=24, tallest_thin=20):
    """The rows of a view the object stands in: the longest run of rows its body is drawn in (counts, of a wide
    opening), gaps under `gap` bridged, so a label written under the view is not of it; grown up and down over
    rows a light opening still draws (thin_counts), as a thin part is, when that part is at least
    `tallest_thin` rows tall, so a view with none keeps the rows it had."""
    import numpy
    runs, start, last = [], None, None
    for index in numpy.where(counts > 0)[0]:
        if start is None:
            start = last = int(index)
        elif index - last > gap:
            runs.append((start, last + 1))
            start = last = int(index)
        else:
            last = int(index)
    if start is not None:
        runs.append((start, last + 1))
    if not runs:
        return numpy.array([], dtype=int)
    first, end = max(runs, key=lambda run: run[1] - run[0])
    top = first
    while top > 0 and thin_counts[top - 1] > 0:
        top -= 1
    if first - top >= tallest_thin:
        first = top
    bottom = end
    while bottom < len(thin_counts) and thin_counts[bottom] > 0:
        bottom += 1
    if bottom - end >= tallest_thin:
        end = bottom
    return numpy.arange(first, end)


def Span(counts, across):
    """The object's run of columns: those drawn over more than 3 % of the view, the run round the fullest,
    gaps under 40 pixels bridged (a sheet's shaded edge or a speck is no part of it), and gaps under an eighth of
    the view's height on a sheet drawn large (Sands' Sand Officer's two eyes, 70 to 90 pixels apart on a 5440-wide
    sheet, one view: read as two, the model was laid over one eye)."""
    import numpy
    full = numpy.where(counts > 0.03 * across)[0]
    if not len(full):
        raise SystemExit("no object found in a view")
    runs, start, previous = [], full[0], full[0]
    for column in full[1:]:
        if column - previous > max(40, across // 8):
            runs.append((start, previous + 1))
            start = column
        previous = column
    runs.append((start, previous + 1))
    fullest = int(numpy.argmax(counts))
    for first, last in runs:
        if first <= fullest < last:
            return int(first), int(last)
    return max(runs, key=lambda run: run[1] - run[0])


def Shift(mask, dy, dx):
    import numpy
    shifted = numpy.zeros_like(mask)
    height, width = mask.shape
    shifted[max(0, dy):height + min(0, dy), max(0, dx):width + min(0, dx)] = \
        mask[max(0, -dy):height + min(0, -dy), max(0, -dx):width + min(0, -dx)]
    return shifted


def Erode(mask, steps):
    for _ in range(steps):
        mask = mask & Shift(mask, 1, 0) & Shift(mask, -1, 0) & Shift(mask, 0, 1) & Shift(mask, 0, -1)
    return mask


def Dilate(mask, steps):
    for _ in range(steps):
        mask = mask | Shift(mask, 1, 0) | Shift(mask, -1, 0) | Shift(mask, 0, 1) | Shift(mask, 0, -1)
    return mask


def Open(mask, steps):
    return Dilate(Erode(mask, steps), steps)


def Filled(mask):
    """The mask with its holes filled: what the background cannot reach from the edge (found at a quarter of
    the size, then laid back)."""
    import numpy
    small = mask[::4, ::4]
    outside = numpy.zeros_like(small)
    outside[0, :] = outside[-1, :] = True
    outside[:, 0] = outside[:, -1] = True
    outside &= ~small
    while True:
        grown = Dilate(outside, 4) & ~small
        if (grown == outside).all():
            break
        outside = grown
    filled = ~numpy.repeat(numpy.repeat(outside, 4, axis=0), 4, axis=1)[:mask.shape[0], :mask.shape[1]]
    return filled | mask


def FilledPale(mask, lighter, coloured, difference=None, hole_differs=None):
    """The mask with those of its holes filled that are drawn, only paler than DRAWN: a highlight on grey steel or a
    lamp's glowing middle, whose edges inside the object would be counted as its outline.  A hole lighter than the
    background by HOLE_PALE or more on the mean (lighter: each pixel's R + G + B less the background's), or more
    coloured by as much (coloured: its chroma less the background's), is filled; one the background shows through,
    as it is or in shadow (a handle's opening, the gaps of a rack), stays."""
    import numpy
    from collections import deque
    # The holes at full size (Filled's quarter size steps over a wall thinner than 16 pixels): what the background
    # cannot reach from the edge, growing a pixel at a time.
    outside = numpy.zeros_like(mask)
    outside[0, :] = outside[-1, :] = True
    outside[:, 0] = outside[:, -1] = True
    outside &= ~mask
    while True:
        grown = outside
        for _ in range(16):
            grown = Dilate(grown, 1) & ~mask
        if (grown == outside).all():
            break
        outside = grown
    holes = ~mask & ~outside
    filled = mask.copy()
    seen = numpy.zeros_like(holes)
    height, width = holes.shape
    for start_y, start_x in numpy.argwhere(holes):
        if seen[start_y, start_x]:
            continue
        seen[start_y, start_x] = True
        queue, members = deque([(int(start_y), int(start_x))]), []
        while queue:
            y, x = queue.popleft()
            members.append((y, x))
            for next_y, next_x in ((y + 1, x), (y - 1, x), (y, x + 1), (y, x - 1)):
                if 0 <= next_y < height and 0 <= next_x < width and holes[next_y, next_x] and not seen[next_y, next_x]:
                    seen[next_y, next_x] = True
                    queue.append((next_y, next_x))
        ys = numpy.array([y for y, _ in members])
        xs = numpy.array([x for _, x in members])
        if lighter[ys, xs].mean() >= HOLE_PALE or coloured[ys, xs].mean() >= HOLE_PALE or                 difference is not None and difference[ys, xs].mean() >= hole_differs:
            filled[ys, xs] = True
    return filled


def Edge(mask):
    return mask & ~Erode(mask, 1)


def Nearest(points, others):
    """Each point's distance to the nearest of the others, in pixels."""
    import numpy
    if not len(others):
        return numpy.full(len(points), numpy.inf)
    found = numpy.empty(len(points))
    others = others.astype(numpy.float32)
    for start in range(0, len(points), 2048):
        chunk = points[start:start + 2048].astype(numpy.float32)
        squared = ((chunk[:, None, :] - others[None, :, :]) ** 2).sum(axis=2)
        found[start:start + 2048] = numpy.sqrt(squared.min(axis=1))
    return found


def Place(view, render_alpha):
    """The model's silhouette on the view's grid: on the ground line and centred, then nudged to where it fits
    best; the plan, drawn at a scale of its own, is fitted in scale too.  Also where it was laid, in the sheet's
    pixels (laid): the review puts the model's picture there, so it shows what the measure judged (Sands' G85 b)."""
    import numpy
    rows, columns = numpy.where(render_alpha)
    whole = render_alpha[rows.min():rows.max() + 1, columns.min():columns.max() + 1]
    if view.get("turned"):
        # The plan drawn turned a quarter round: the model's plan turned either way, whichever fits.
        found = min((PlaceTurned(view, numpy.rot90(whole, turns), turns) for turns in (1, 3)),
                    key=lambda found: found[4])
        return found[:4]
    return PlaceWhole(view, whole)


def PlaceTurned(view, whole, turns):
    placed, nudge, scale, laid = PlaceWhole(view, whole)
    laid["turns"] = turns
    return placed, nudge, scale, laid, int((placed ^ view["mask"]).sum())


def PlaceWhole(view, whole):
    import numpy
    from PIL import Image
    mask = view["mask"]
    height, width = mask.shape
    box = view["box"]
    origin_x, origin_y = view["origin"]
    centre_x = (box[0] + box[2]) / 2.0 - origin_x
    centre_y = (box[1] + box[3]) / 2.0 - origin_y
    plan = view["ground"] is None

    def Scaled(scale):
        if scale == 1.0:
            return whole
        size = (max(1, round(whole.shape[1] * scale)), max(1, round(whole.shape[0] * scale)))
        return numpy.asarray(Image.fromarray(whole.astype(numpy.uint8) * 255).resize(size, Image.NEAREST)) > 127

    def Corner(model, dy, dx):
        x0 = int(round(centre_x - model.shape[1] / 2.0)) + dx
        y0 = (int(round(centre_y - model.shape[0] / 2.0)) if plan else int(round(view["ground"] - model.shape[0]))) + dy
        return x0, y0

    def Put(model, dy, dx):
        laid = numpy.zeros_like(mask)
        x0, y0 = Corner(model, dy, dx)
        ys, xs = max(0, y0), max(0, x0)
        ye, xe = min(height, y0 + model.shape[0]), min(width, x0 + model.shape[1])
        if ye > ys and xe > xs:
            laid[ys:ye, xs:xe] = model[ys - y0:ye - y0, xs - x0:xe - x0]
        return laid

    best = None
    for scale in (SCALES if plan else [1.0]):
        model = Scaled(scale)
        reach = max(2, int(NUDGE * max(model.shape)))
        for dy in (range(-reach, reach + 1, 3) if plan else [0]):
            for dx in range(-reach, reach + 1, 3):
                wrong = int((Put(model, dy, dx) ^ mask).sum())
                if best is None or wrong < best[0]:
                    best = (wrong, scale, dy, dx)
    _, scale, dy, dx = best
    model = Scaled(scale)
    for fine_dy in (range(dy - 2, dy + 3) if plan else [0]):
        for fine_dx in range(dx - 2, dx + 3):
            wrong = int((Put(model, fine_dy, fine_dx) ^ mask).sum())
            if wrong < best[0]:
                best = (wrong, scale, fine_dy, fine_dx)
    _, scale, dy, dx = best
    x0, y0 = Corner(model, dy, dx)
    laid = {"x": int(origin_x + x0), "y": int(origin_y + y0), "width": int(model.shape[1]),
            "height": int(model.shape[0]), "turns": 0}
    return Put(model, dy, dx), (dx, dy), scale, laid


def Compare(view, placed, tolerance_mm, scale=1.0, size=None):
    import numpy
    millimetres = 1000.0 / view["pixelsPerMetre"]
    if view["ground"] is None or view.get("solid"):
        placed = Filled(placed)
    sheet_edge, model_edge = Edge(view["mask"]), Edge(placed)
    if view["ignoreBelow"] is not None:
        cut = int(view["ignoreBelow"])
        sheet_edge[cut:] = False
        model_edge[cut:] = False
    sheet_points = numpy.argwhere(sheet_edge)
    model_points = numpy.argwhere(model_edge)
    from_sheet = Nearest(sheet_points, model_points) * millimetres
    from_model = Nearest(model_points, sheet_points) * millimetres
    both = numpy.concatenate([from_sheet, from_model])
    bands = Bands(view, scale, size, sheet_points, from_sheet, model_points, from_model)
    return {
        "bands": bands,
        "p95_mm": round(float(numpy.percentile(both, 95)), 1),
        "p99_mm": round(float(numpy.percentile(both, 99)), 1),
        "mean_mm": round(float(both.mean()), 1),
        "beyond_share": round(float((both > tolerance_mm).mean()), 3),
        "millimetresPerPixel": round(millimetres, 2),
    }, sheet_points, from_sheet, model_points, from_model


def Bands(view, scale, size, sheet_points, from_sheet, model_points, from_model):
    """The mean deviation in each band, in metres from the ground (an elevation) or from the plan's left end."""
    import numpy
    pixels_per_metre = view["pixelsPerMetre"] * scale
    length, depth, height = size
    if view.get("turned"):
        length = depth
    if view["ground"] is not None:
        along = lambda points: (view["ground"] - points[:, 0]) / pixels_per_metre
        extent = height
    else:
        left = view["box"][0] - view["origin"][0]
        along = lambda points: (points[:, 1] - left) / pixels_per_metre
        extent = length
    places = numpy.concatenate([along(sheet_points), along(model_points)])
    distances = numpy.concatenate([from_sheet, from_model])
    found = []
    for index in range(BANDS):
        start, end = extent * index / BANDS, extent * (index + 1) / BANDS
        inside = (places >= start) & (places < end)
        if inside.sum() >= 20:
            found.append({"from": round(start, 3), "to": round(end, 3), "mean_mm": round(float(distances[inside].mean()), 1)})
    return found


def Accepted(view, band, accepted):
    """Why a band's deviation was accepted (a sheet whose views disagree), or None."""
    for entry in accepted or []:
        if entry.get("view") == view and entry.get("from", 0.0) - 1e-6 <= band["from"] and band["to"] <= entry.get("to", 99.0) + 1e-6:
            return entry.get("why", "accepted")
    return None


def Judge(summary, tolerance_mm, accepted=None):
    """The bands beyond the tolerance that no accepted disagreement covers."""
    problems = []
    for view, numbers in summary["views"].items():
        for band in numbers["bands"]:
            if band["mean_mm"] > tolerance_mm and not Accepted(view, band, accepted):
                problems.append("{0} {1:.2f}-{2:.2f} m: {3} mm".format(view, band["from"], band["to"], band["mean_mm"]))
    return problems


def Measure(model, sheet_path, size, tolerance_mm, ground_mm=50.0, out=None, report=None, blender=None,
            accepted=None, drawn_threshold=DRAWN, hole_differs=None, solid=False, hidden=(), layout=None):
    import numpy
    from PIL import Image
    sheet = Image.open(sheet_path).convert("RGB")
    views = Calibrate(sheet, size, ground_mm, drawn_threshold, hole_differs, solid, hidden, layout)
    with tempfile.TemporaryDirectory() as folder:
        # Each view rendered from its direction and, for the two ends, from the other end's too: a drawn sheet
        # may call either end its left.  Room round each, so a model larger than its drawing is not cut off.
        request = {"views": {}}
        for view, found in views.items():
            height, width = found["mask"].shape
            directions = {"left": ["left", "right"], "right": ["right", "left"]}.get(view, [view])
            for direction in directions:
                request["views"][view + ":" + direction] = {"direction": direction, "width": int(width * 1.5),
                                                            "height": int(height * 1.5),
                                                            "pixelsPerMetre": found["pixelsPerMetre"]}
        request_path = os.path.join(folder, "request.json")
        with open(request_path, "w", encoding="utf-8") as file:
            json.dump(request, file)
        done = subprocess.run([blender or Blender(), "-b", "--factory-startup", "--python-exit-code", "1", "--python",
                               os.path.abspath(__file__), "--", "--render", os.path.abspath(model), folder, request_path],
                              capture_output=True, text=True)
        if done.returncode != 0 or not os.path.exists(os.path.join(folder, "silhouettes.json")):
            raise SystemExit("the silhouettes failed:\n" + (done.stdout + done.stderr)[-2000:])
        renders = {name: numpy.asarray(Image.open(os.path.join(folder, name.replace(":", "-") + ".png"))
                                       .convert("RGBA"))[..., 3] > 127 for name in request["views"]}
    compared = {}
    for name in renders:
        view, direction = name.split(":")
        placed, nudge, scale, laid = Place(views[view], renders[name])
        numbers, sheet_points, from_sheet, model_points, from_model = Compare(views[view], placed, tolerance_mm,
                                                                              scale, size)
        numbers["nudge_px"] = list(nudge)
        numbers["laid"] = laid
        numbers["pixelsPerMetre"] = round(views[view]["pixelsPerMetre"] * scale, 1)
        numbers["seen_from"] = direction
        compared[name] = (numbers, sheet_points, from_sheet, model_points, from_model)
    # Which end the sheet calls its left, judged on the ends it draws (one, where its set hides the other).
    as_named = sum(compared[name][0]["mean_mm"] for name in ("left:left", "right:right") if name in compared)
    swapped = sum(compared[name][0]["mean_mm"] for name in ("left:right", "right:left") if name in compared)
    ends = "swapped" if swapped < as_named else "as named"
    chosen = {"front": "front:front", "back": "back:back", "top": "top:top", "bottom": "bottom:bottom",
              "left": "left:right" if ends == "swapped" else "left:left",
              "right": "right:left" if ends == "swapped" else "right:right"}
    results, strips = {}, []
    for view in ELEVATIONS:
        if view not in views:
            # Hidden by its set: not judged, not drawn.
            continue
        found = views[view]
        numbers, sheet_points, from_sheet, model_points, from_model = compared[chosen[view]]
        results[view] = numbers
        if out:
            strips.append(Strip(sheet, view, found, numbers, sheet_points, from_sheet, model_points, from_model,
                                tolerance_mm, accepted))
    summary = {"views": results, "ends": ends, "tolerance_mm": tolerance_mm, "ground_mm": ground_mm,
               "sheet_size": list(sheet.size), "hidden": list(hidden)}
    summary["problems"] = Judge(summary, tolerance_mm, accepted)
    summary["accepted"] = accepted or []
    if out:
        LayStrips(strips, out)
    if report:
        with open(report, "w", encoding="utf-8", newline="\n") as file:
            json.dump(summary, file, indent=1)
    return summary


def Strip(sheet, view, found, numbers, sheet_points, from_sheet, model_points, from_model, tolerance_mm, accepted):
    """One view of the sheet, paled, its bands beyond the tolerance tinted (red when they fail, yellow when their
    disagreement was accepted), the other outline over it (magenta near, red far) and the sheet's own edge where
    it is far (orange)."""
    import numpy
    from PIL import Image
    x0, y0 = found["origin"]
    height, width = found["mask"].shape
    picture = numpy.asarray(sheet)[y0:y0 + height, x0:x0 + width].copy()
    picture = (picture * 0.75 + 255 * 0.25).astype(numpy.uint8)
    for band in numbers["bands"]:
        if band["mean_mm"] <= tolerance_mm:
            continue
        tint = (255, 236, 140) if Accepted(view, band, accepted) else (255, 170, 170)
        pixels_per_metre = numbers["pixelsPerMetre"]
        if found["ground"] is not None:
            rows = slice(max(0, int(found["ground"] - band["to"] * pixels_per_metre)),
                         max(0, int(found["ground"] - band["from"] * pixels_per_metre)))
            picture[rows] = (picture[rows] * 0.6 + numpy.array(tint) * 0.4).astype(numpy.uint8)
        else:
            left = found["box"][0] - x0
            columns = slice(max(0, int(left + band["from"] * pixels_per_metre)),
                            max(0, int(left + band["to"] * pixels_per_metre)))
            picture[:, columns] = (picture[:, columns] * 0.6 + numpy.array(tint) * 0.4).astype(numpy.uint8)
    for (y, x) in model_points[from_model <= tolerance_mm]:
        picture[max(0, y - 1):y + 2, max(0, x - 1):x + 2] = (230, 0, 180)
    for (y, x) in model_points[from_model > tolerance_mm]:
        picture[max(0, y - 2):y + 3, max(0, x - 2):x + 3] = (230, 20, 20)
    for (y, x) in sheet_points[from_sheet > tolerance_mm]:
        picture[max(0, y - 2):y + 3, max(0, x - 2):x + 3] = (240, 140, 0)
    return Image.fromarray(picture)


def LayStrips(strips, out):
    """The views side by side, 900 pixels high."""
    from PIL import Image
    scale = 900.0 / max(strip.height for strip in strips)
    strips = [strip.resize((round(strip.width * scale), round(strip.height * scale)), Image.LANCZOS) for strip in strips]
    laid = Image.new("RGB", (sum(strip.width for strip in strips) + 16 * (len(strips) + 1), 900 + 32), (255, 255, 255))
    x = 16
    for strip in strips:
        laid.paste(strip, (x, 16))
        x += strip.width + 16
    laid.save(out, quality=90)


def LaidOver(view, other):
    """Another drawing's view of the same thing (other, from Calibrate) laid on this one at this one's scale: its
    foot on this one's and centred (the plan centred both ways), then nudged to where it fits best, as a model's render is
    (PlaceWhole).  Both are read at the part's size, so neither is fitted in scale, the plan neither."""
    import numpy
    from PIL import Image
    rows, columns = numpy.where(other["mask"])
    cut = other["mask"][rows.min():rows.max() + 1, columns.min():columns.max() + 1]
    factor = view["pixelsPerMetre"] / other["pixelsPerMetre"]
    size = (max(1, round(cut.shape[1] * factor)), max(1, round(cut.shape[0] * factor)))
    cut = numpy.asarray(Image.fromarray(cut.astype(numpy.uint8) * 255).resize(size, Image.NEAREST)) > 127
    mask = view["mask"]
    rows, columns = numpy.where(mask)
    plan = view["ground"] is None
    x0 = int(round((columns.min() + columns.max() + 1) / 2.0 - cut.shape[1] / 2.0))
    # On an elevation its foot on this one's foot: each mask's own, read by the same rules (a box's foot is read
    # where the drawing differs more, a pixel or two above a soft chin's).
    y0 = (int(round((rows.min() + rows.max() + 1) / 2.0 - cut.shape[0] / 2.0)) if plan
          else int(rows.max() + 1 - cut.shape[0]))

    def Put(dy, dx):
        laid = numpy.zeros_like(mask)
        top, left = y0 + dy, x0 + dx
        ys, xs = max(0, top), max(0, left)
        ye, xe = min(mask.shape[0], top + cut.shape[0]), min(mask.shape[1], left + cut.shape[1])
        if ye > ys and xe > xs:
            laid[ys:ye, xs:xe] = cut[ys - top:ye - top, xs - left:xe - left]
        return laid

    reach = max(2, int(NUDGE * max(cut.shape)))
    best = None
    for dy in (range(-reach, reach + 1, 3) if plan else [0]):
        for dx in range(-reach, reach + 1, 3):
            wrong = int((Put(dy, dx) ^ mask).sum())
            if best is None or wrong < best[0]:
                best = (wrong, dy, dx)
    _, coarse_dy, coarse_dx = best
    for dy in (range(coarse_dy - 2, coarse_dy + 3) if plan else [0]):
        for dx in range(coarse_dx - 2, coarse_dx + 3):
            wrong = int((Put(dy, dx) ^ mask).sum())
            if wrong < best[0]:
                best = (wrong, dy, dx)
    return Put(best[1], best[2]), 1.0


AGREE = 0.10          # a view's size told when it is off the other views' by more than this share
ACROSS = {"front": "length", "back": "length", "left": "depth", "right": "depth"}   # what an elevation is wide


def ViewName(view):
    return view + (" plan" if view in PLANS else " elevation")


def Whose(views):
    """The views a size is held against, as a problem names them: "right elevation's", "the left elevation, right
    elevation and bottom plan's"."""
    names = [ViewName(name) for name in sorted(views, key=lambda name: (name in PLANS, name))]
    if len(names) == 1:
        return names[0] + "'s"
    return "the {0} and {1}'s".format(", ".join(names[:-1]), names[-1])


def Agreement(found, size, tolerance=AGREE):
    """The sizes a sheet's orthographic views must share, held against one another as soon as it is drawn, for
    nothing (modelling-pipeline.md D13; Sands' Observer, whose parts' plans and side elevations were drawn again
    with Nano Banana 3 for faults a size shows: the foot's plans stubbier than its elevations, the dish's plans a
    full circle where its sides are narrower than its front, the wing's left elevation wider than its right).
    found is Calibrate's.  The elevations stand on one ground line at one scale, the median of their pixels a
    metre: there each one's height is held against the other three's, the front's length against the back's and
    the left's depth against the right's.  The plans share a scale of their own: the top plan's length and depth
    against the bottom plan's.  A plan is often drawn at another scale than the elevations (0.7 to 0.9 of it on
    the Observer's sheets), which the measure fits, so across the rows the proportion is held: each plan's depth
    at the elevations' length against the side elevations' depth and the other plan's.  Each size is held against
    the median of the others that share it, and told when it is off by more than tolerance; every reading is kept
    in "checks".
    The plans' scale beside the elevations' and the size the elevations draw are told, judging nothing."""
    import statistics
    length, depth, height = size
    pixels = {}
    for view, numbers in found.items():
        x0, y0, x1, y1 = numbers["box"]
        if view in PLANS:
            wide, high = x1 - x0, y1 - y0
            turned = numbers.get("turned")
            pixels[view] = {"length": high, "depth": wide} if turned else {"length": wide, "depth": high}
        elif view in ACROSS:
            pixels[view] = {ACROSS[view]: x1 - x0, "height": y1 - y0}
    elevations = [view for view in ("front", "left", "back", "right") if view in pixels]
    plans = [view for view in PLANS if view in pixels]
    told = {"tolerance": tolerance, "scale": {}, "drawn": {}, "drawn_size": None, "checks": [], "problems": []}

    def Hold(what, views, key):
        """Each view's key against the median of the others', in metres at their row's scale."""
        values = {view: told["drawn"][view][key] for view in views if key in told["drawn"].get(view, {})}
        for view, value in values.items():
            others = {name: other for name, other in values.items() if name != view}
            against = statistics.median(others.values()) if others else 0.0
            if against <= 0.0:
                continue
            off = value / against - 1.0
            told["checks"].append({"what": what, "view": view, "metres": round(value, 4),
                                   "against": sorted(others), "against_metres": round(against, 4),
                                   "off": round(off, 3)})
            if abs(off) > tolerance:
                told["problems"].append("{0} {1} {2:.3f} m, {3:.0f} % {4} than {5} {6:.3f} m".format(
                    ViewName(view), what, value, abs(off) * 100, "more" if off > 0 else "less", Whose(others),
                    against))

    if elevations:
        scale = statistics.median(found[view]["pixelsPerMetre"] for view in elevations)
        told["scale"]["elevations"] = round(scale, 1)
        for view in elevations:
            told["drawn"][view] = {key: round(value / scale, 4) for key, value in pixels[view].items()}
        Hold("height", elevations, "height")
        Hold("length", elevations, "length")
        Hold("depth", elevations, "depth")
    shared = {}
    for key in ("length", "depth", "height"):
        values = [told["drawn"][view][key] for view in elevations if key in told["drawn"][view]]
        if values:
            shared[key] = statistics.median(values)
    if len(shared) == 3:
        told["drawn_size"] = [round(shared[key], 4) for key in ("length", "depth", "height")]
    if plans:
        # The plans' own scale, fitted to the elevations' length and depth (or, with no elevation, to the object's
        # size): only for the metres told, the two plans held against each other at it.
        reference = {"length": shared.get("length", length), "depth": shared.get("depth", depth)}
        logs = [math.log(pixels[view][key] / reference[key]) for view in plans for key in ("length", "depth")
                if pixels[view][key] > 0 and reference[key] > 0]
        plan_scale = math.exp(sum(logs) / len(logs)) if logs else None
        if plan_scale:
            told["scale"]["plans"] = round(plan_scale, 1)
            if "elevations" in told["scale"]:
                told["scale"]["plans_to_elevations"] = round(plan_scale / told["scale"]["elevations"], 3)
            for view in plans:
                told["drawn"][view] = {key: round(value / plan_scale, 4) for key, value in pixels[view].items()}
            Hold("length", plans, "length")
            Hold("depth", plans, "depth")
        if "length" in shared and "depth" in shared:
            # Each plan's depth at the elevations' length, against the side elevations' depth and the other plan's
            # read so: the median of three, so that one side drawn wrong moves no plan's reading.
            deeps = {view: pixels[view]["depth"] * shared["length"] / pixels[view]["length"] for view in plans
                     if pixels[view]["length"] > 0}
            sides = {name: told["drawn"][name]["depth"] for name in elevations if "depth" in told["drawn"][name]}
            for view, deep in deeps.items():
                others = dict(sides, **{name: other for name, other in deeps.items() if name != view})
                against = statistics.median(others.values())
                if against <= 0.0:
                    continue
                off = deep / against - 1.0
                told["checks"].append({"what": "depth at the elevations' length", "view": view,
                                       "metres": round(deep, 4), "against": sorted(others),
                                       "against_metres": round(against, 4), "off": round(off, 3)})
                if abs(off) > tolerance:
                    told["problems"].append(
                        "{0} {1:.3f} m deep at the elevations' {2:.3f} m length, {3:.0f} % {4} than {5} {6:.3f} "
                        "m".format(ViewName(view), deep, shared["length"], abs(off) * 100,
                                   "more" if off > 0 else "less", Whose(others), against))
    return told


def AgreementSaid(told):
    """One line of Agreement's answer, for the status and the views command."""
    if told.get("error"):
        return "views not read: " + told["error"]
    said = ("; ".join(told["problems"]) if told["problems"]
            else "sizes agree within {0:.0f} %".format(told["tolerance"] * 100))
    if told["scale"].get("plans_to_elevations"):
        said += " (plans drawn at {0:.2f} of the elevations' scale)".format(told["scale"]["plans_to_elevations"])
    return said


def Against(sheet_path, reference_path, size, tolerance_mm, ground_mm=0.0, out=None, report=None, accepted=None,
            drawn_threshold=DRAWN, hole_differs=None, whole=False, hidden=(), layout=None, reference_layout=None):
    """A part's own sheet against its set's drawing of it, before anything is modelled (Sands' Sand Officer,
    2026-12-10): its body's sheet drew the arms 4 cm short of the set's, found only when the set was measured.
    reference is the set's sheet with only this part kept (a cut by its parts map), the same six views.  Both are
    read at the part's size, each view laid on the other by its foot and middle, and compared as a model is: the
    bands where the two outlines part by more than the tolerance are told, and each view drawn wider or narrower
    than the set draws it by more than the tolerance (both are read at the part's height, so a width is the part's
    proportion: an arm drawn shorter along itself moves its outline little but the hands' reach by its length).
    Either end may be called left, as the measure allows.  Each sheet is read in its own layout (layout, and
    reference_layout the set's): a view only one of them draws (the bottom plan of a part drawn since 2026-12-20,
    held against a set's six-view sheet) is compared with nothing."""
    from PIL import Image
    sheet = Image.open(sheet_path).convert("RGB")
    ours = Calibrate(sheet, size, ground_mm, drawn_threshold, hole_differs, whole, hidden, layout)
    theirs = Calibrate(Image.open(reference_path).convert("RGB"), size, ground_mm, drawn_threshold, hole_differs,
                       whole, hidden, reference_layout)
    compared = {}
    for view, found in ours.items():
        for other in {"left": ["left", "right"], "right": ["right", "left"]}.get(view, [view]):
            if other in theirs:
                placed, scale = LaidOver(found, theirs[other])
                compared[view + ":" + other] = Compare(found, placed, tolerance_mm, scale, size)
    as_named = sum(compared[name][0]["mean_mm"] for name in ("left:left", "right:right") if name in compared)
    swapped = sum(compared[name][0]["mean_mm"] for name in ("left:right", "right:left") if name in compared)
    ends = "swapped" if swapped < as_named else "as named"
    chosen = {"left": "left:right", "right": "right:left"} if ends == "swapped" else {}
    results, strips = {}, []
    for view in ELEVATIONS:
        name = chosen.get(view, view + ":" + view)
        if name not in compared:
            continue
        numbers, sheet_points, from_sheet, model_points, from_model = compared[name]
        numbers["pixelsPerMetre"] = round(ours[view]["pixelsPerMetre"], 1)
        other = theirs[name.split(":")[1]]
        numbers["across_m"] = [round((ours[view]["box"][2] - ours[view]["box"][0]) / ours[view]["pixelsPerMetre"], 3),
                               round((other["box"][2] - other["box"][0]) / other["pixelsPerMetre"], 3)]
        results[view] = numbers
        if out:
            strips.append(Strip(sheet, view, ours[view], numbers, sheet_points, from_sheet, model_points, from_model,
                                tolerance_mm, accepted))
    summary = {"views": results, "ends": ends, "tolerance_mm": tolerance_mm, "reference": reference_path}
    summary["problems"] = Judge(summary, tolerance_mm, accepted)
    for view, numbers in results.items():
        drawn, set_drawn = numbers["across_m"]
        if abs(drawn - set_drawn) * 1000.0 > tolerance_mm:
            summary["problems"].append("{0} {1:.3f} m across, its set {2:.3f} m".format(view, drawn, set_drawn))
    if out and strips:
        LayStrips(strips, out)
    if report:
        with open(report, "w", encoding="utf-8", newline="\n") as file:
            json.dump(summary, file, indent=1)
    return summary


def FitCircle(profile):
    """The circle whose chords are a profile's widths (a gauge's face seen square on): its centre's height and its
    radius, by least squares on r^2 + z^2 = 2 c z + (R^2 - c^2)."""
    import numpy
    radii = numpy.array([radius for radius, _ in profile])
    heights = numpy.array([height for _, height in profile])
    matrix = numpy.stack([2.0 * heights, numpy.ones_like(heights)], axis=1)
    (centre, rest), *_ = numpy.linalg.lstsq(matrix, radii ** 2 + heights ** 2, rcond=None)
    radius = math.sqrt(max(0.0, rest + centre ** 2))
    error = float(numpy.abs(numpy.sqrt(numpy.maximum(0.0, radius ** 2 - (heights - centre) ** 2)) - radii).max())
    return round(float(centre), 4), round(radius, 4), round(error * 1000.0, 1)


def Outline(sheet_path, size, view, axis, heights, ground_mm=0.0, views=None):
    """Half widths of a round part about a vertical axis on one elevation, at heights in metres: the distance
    from the axis to the drawing's edge on each side, averaged; the axis is in metres from the view's middle,
    + to the picture's right.  Heights where the part runs into another, or is not drawn, are skipped."""
    from PIL import Image
    if views is None:
        views = Calibrate(Image.open(sheet_path).convert("RGB"), size, ground_mm)
    found = views[view]
    mask = found["mask"]
    pixels_per_metre = found["pixelsPerMetre"]
    box, (origin_x, _) = found["box"], found["origin"]
    centre = (box[0] + box[2]) / 2.0 - origin_x + axis * pixels_per_metre
    profile, skipped = [], []
    for z in heights:
        row = int(round(found["ground"] - z * pixels_per_metre))
        if row < 0 or row >= mask.shape[0]:
            continue
        line = mask[row]
        middle = int(round(centre))
        if not line[middle]:
            skipped.append(round(z, 4))
            continue
        right = middle
        while right + 1 < len(line) and line[right + 1]:
            right += 1
        left = middle
        while left - 1 >= 0 and line[left - 1]:
            left -= 1
        # A row that runs out to the object's own ends (a rail along the whole row) is no part's width.
        if left <= box[0] - origin_x + 2 or right >= box[2] - origin_x - 3:
            skipped.append(round(z, 4))
            continue
        to_right, to_left = right + 0.5 - centre, centre - left + 0.5
        # A row where the part touches another (a rail across a tank) runs on to one side: it is no radius.
        if abs(to_right - to_left) > 0.1 * max(to_right, to_left):
            skipped.append(round(z, 4))
            continue
        profile.append((round((to_right + to_left) / 2.0 / pixels_per_metre, 4), round(z, 4)))
    return profile, skipped


def Main(argv):
    if "--render" in argv:
        arguments = argv[argv.index("--render") + 1:]
        RenderSilhouettes(arguments[0], arguments[1], arguments[2])
        return
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--model", required=True)
    parser.add_argument("--sheet", required=True, help="the overall sheet at full size")
    parser.add_argument("--size", type=float, nargs=3, required=True)
    parser.add_argument("--tolerance", type=float, default=10.0)
    parser.add_argument("--ground-mm", type=float, default=50.0)
    parser.add_argument("--out")
    parser.add_argument("--solid", action="store_true", help="compare every view by its outer outline")
    parser.add_argument("--layout", choices=LAYOUTS, help="how the sheet lays its views: 3x2 (six) or 4x2 (eight, "
                                                          "with the bottom plan); read by their count when left out")
    parser.add_argument("--json")
    options = parser.parse_args(argv)
    summary = Measure(options.model, options.sheet, options.size, options.tolerance, options.ground_mm,
                      options.out, options.json, solid=options.solid, layout=options.layout)
    print(json.dumps(summary, indent=1))


if __name__ == "__main__":
    Main(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:])
