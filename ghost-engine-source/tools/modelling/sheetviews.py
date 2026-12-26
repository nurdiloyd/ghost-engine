"""The overall sheet's views read (modelling-pipeline.md; made in Sands, its plan D244, G82 b).

The overall sheet's orthographic views (front, left, back, right, the top plan and, on a sheet drawn since
2026-12-20, the bottom plan) are found on its full-size draft, each one's scale read off its own size (an
elevation's height is the object's height, a plan's width its length): Calibrate, which the
build script's profiles read.  `Outline` reads half widths of a round part off one view at heights, for a build
script's lathe (pipeline.py outline).
"""
import math

# The orthographic views, in the sheet's order: the elevations and the plans, the bottom plan on a sheet drawn since
# 2026-12-20 (modelling-pipeline.md D11).
ELEVATIONS = ["front", "left", "back", "right", "top", "bottom"]
PLANS = ("top", "bottom")
DRAWN = 60            # a pixel differs from the background by more than this (summed over R, G, B): drawn
FLAT = 3.0            # an elevation this many times wider than high takes its scale from its width ...
FEW_ROWS = 150        # ... when it is drawn fewer pixels high than this: a pixel of it is more than 0.7 % of it
CHROMA_PLAN, DARK_PLAN = 20, 250   # the plan's soft shadow on the ground is no part of it
EXTENT = 200          # a view's box is read where it differs this much: its shadows and dust are left out
CHROMA_EXTENT = 40    # ... and, over its top, where it has this much more colour than the background (a lit lamp)
PALE_PLAN = 30        # ... or lighter than the background by this much (R + G + B): a white part (the Sand Kart's
                      # nozzle) is drawn, where the plan's shadow is darker
CLOSE = 3             # pixels an elevation's mask is closed by before its pale holes are filled
HOLE_PALE = 25        # a hole inside an elevation this much lighter, or more coloured, than the background on the
                      # mean is drawn, only pale (a highlight, a glow): filled
MARGIN = 40           # pixels round each view's box
MARGIN_PLAN = 100     # ... and round the plan's, whose box can miss a pale end (the Sand Kart's white nozzle)
THIN = 100            # a thin part's pixels differ less than EXTENT: a 6 px antenna's edges are soft
WHOLE_REACH = 0.7     # metres: how far a solid object's strongly drawn parts reach over its pale ones (a
                      # building's screen band, 1.25 m high, between its cap and its walls)
WHOLE_CLOSE = 0.3     # metres: the gaps a solid object's drawing is closed over (its pale band's sky)
# The older sheets' layouts (modelling-pipeline.md D11): how many columns their two rows have and their views in
# reading order.  A sheet drawn before 2026-12-20 is "3x2", six views; one drawn until 2026-12-26 is "4x2", eight:
# the four elevations over the top and bottom plans and a three-quarter view from the front and one from the back.
# One drawn since is one row of up to MOST_VIEWS orthographic views, its layout their names in order.
LAYOUTS = {
    "3x2": (3, ["front", "left", "back", "right", "top", "threequarter"]),
    "4x2": (4, ["front", "left", "back", "right", "top", "bottom", "threequarter", "rearquarter"]),
}
ORTHOGRAPHIC = [view for view in LAYOUTS["4x2"][1] if view not in ("threequarter", "rearquarter")]
MOST_VIEWS = 3


def Layout(layout):
    """A layout's rows, its columns and its views in reading order."""
    if layout in LAYOUTS:
        return (2,) + LAYOUTS[layout]
    views = layout.split(",")
    if not 1 <= len(views) <= MOST_VIEWS or len(set(views)) != len(views) or not set(views) <= set(ORTHOGRAPHIC) or \
            set(views) <= set(PLANS):
        raise SystemExit("no layout '{0}': one is up to {1} of {2}, an elevation among them, or {3}".format(
            layout, MOST_VIEWS, ", ".join(ORTHOGRAPHIC), " or ".join(LAYOUTS)))
    return 1, len(views), views


def LayoutNamed(layout):
    """The layout as it was named, once it is one."""
    Layout(layout)
    return layout


def ViewsOf(boxes, layout=None):
    """The views of a sheet whose boxes SheetViews found, in its order: its layout's, or, with none said, those of
    the older layout with as many."""
    if layout is not None:
        return Layout(layout)[2]
    for _, views in LAYOUTS.values():
        if len(views) == len(boxes):
            return views
    raise SystemExit("a sheet of {0} views: it is drawn in none of the layouts ({1})".format(
        len(boxes), ", ".join(LAYOUTS)))


def ViewRows(counts, gap=24, thin=2, tallest_thin=20):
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
    layout is the sheet's (Layout: object.json's "sheet_layout", which the sheet step records from the prompt it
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
        found = len(boxes) == len(Layout(layout)[2])
    else:
        found = len(boxes) == 6 or counts == [4, 4]
    if not found:
        # A shaded background (a studio's falloff) reads as drawn all over:
        # then each cell of the layout's grid is read against the colour
        # round its own edge.  So is a sheet with a view its set hides,
        # whose views the bands of rows cannot tell apart.
        boxes = []
        height, width = drawn.shape
        down, across, views = Layout(layout or "3x2")
        for row in range(down):
            for column in range(across):
                if views[row * across + column] in hidden:
                    boxes.append(None)
                    continue
                top, bottom = row * height // down, (row + 1) * height // down
                left, right = column * width // across, (column + 1) * width // across
                cell = pixels[top:bottom, left:right]
                edge = numpy.concatenate([cell[:12].reshape(-1, 3), cell[-12:].reshape(-1, 3),
                                          cell[:, :12].reshape(-1, 3), cell[:, -12:].reshape(-1, 3)])
                inside = numpy.abs(cell - numpy.median(edge, axis=0)).sum(axis=2) > 60
                # A floating head's gap, a few per cent of the cell, is bridged; a label further under is not.
                rows = ViewRows(inside.sum(axis=1), gap=max(24, int(0.05 * (bottom - top))))
                if len(rows):
                    columns = numpy.where(inside[rows[0]:rows[-1] + 1].sum(axis=0) > 6)[0]
                else:
                    columns = rows
                if not len(rows) or not len(columns):
                    raise SystemExit("an empty cell on the sheet at row {0}, column {1}".format(row, column))
                boxes.append((left + int(columns[0]), top + int(rows[0]), left + int(columns[-1]) + 1,
                              top + int(rows[-1]) + 1))
    return boxes, tuple(int(value) for value in background)


# What the prompt of a sheet calls each view, one a line (templates/sheet.txt).
VIEW_NAMES = {"front": "front elevation", "left": "left side elevation", "back": "back elevation",
              "right": "right side elevation", "top": "top plan view", "bottom": "bottom plan view"}


def ReadAs(data):
    """How an object's sheet is read, from its object.json: its own "drawn" threshold, "hole_differs", "solid",
    "hidden_views" and "sheet_layout", as Calibrate takes them; the views and the outline read it as the
    measure does."""
    return {"drawn_threshold": data.get("drawn", DRAWN), "hole_differs": data.get("hole_differs"),
            "whole": data.get("solid", False), "hidden": data.get("hidden_views", []),
            "layout": data.get("sheet_layout")}


def Calibrate(sheet, size, *, drawn_threshold=DRAWN, hole_differs=None, whole=False, hidden=(), layout=None):
    """Each orthographic view's box, its pixels a metre and its mask of what is drawn, an elevation's width read over
    its whole height (a band at the ground was left out until 2026-12-21, modelling-pipeline.md D14: 50 mm by
    default, it hid most of a small part's height, the Observer lamp's glowing face among it; the readings after
    the size are given by name, so a caller that still passes the band is refused).  drawn_threshold is DRAWN unless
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
    for view, box in zip(ViewsOf(boxes, layout), boxes):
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
        # (ViewRows, plan G82).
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
            band = y1 - top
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
            # front and back, the depth on the ends).  A long view drawn tall enough
            # keeps its height's: its width may take in what stands off its ends (the archive's doors, 4.6 %).
            wide = length if view in ("front", "back") else depth
            if (x1 - x0) > FLAT * (y1 - y0) and (y1 - y0) < FEW_ROWS and wide > 0:
                pixels_per_metre = (x1 - x0) / wide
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
                       "ground": (y1 - top) if not plan else None}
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


def Outline(sheet_path, size, view, axis, heights, views=None):
    """Half widths of a round part about a vertical axis on one elevation, at heights in metres: the distance
    from the axis to the drawing's edge on each side, averaged; the axis is in metres from the view's middle,
    + to the picture's right.  Heights where the part runs into another, or is not drawn, are skipped."""
    from PIL import Image
    if views is None:
        views = Calibrate(Image.open(sheet_path).convert("RGB"), size)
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
