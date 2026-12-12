"""Each close-up's camera fitted to how its drawing framed its cut (plan G85 b).

A close-up is drawn by Nano Banana from its own cut of the overall sheet (runners.Closeups), and the drawing is
framed a little otherwise than the cut: the Sand Kart's were 15 to 25 % larger or smaller and shifted, so the
model rendered from the cut's camera (close/panels.json) stood beside its drawing at another size and place and
the pairs could not be compared by eye.  Here each drawing is laid over its cut, close/cut-<id>.jpg, by a scale
and a shift (the cross-correlation of their edges, which a redraw keeps where its colours and shading change),
and the panel's camera is moved to frame what the drawing frames.

A panels.json whose cameras were read off the cuts says so: "cameras": "cut".  Each panel's camera as read is
kept under "cut" the first time, and its target and width are written again from it each run, with "fit" (the
scale against the cut's framing, the shift and the score).  A panel whose drawing is not found on its cut (a
score under MIN_SCORE) keeps its cut's camera.  A panels.json without "cameras": "cut" (its cameras set by hand
to the drawings, the air tanks', the toolbox's) is left as it is.

    python -I ghost-engine-source/tools/modelling/register.py tools/art/concepts/images/props/sand-kart/close/panels.json
"""
import json
import math
import os
import sys

WORK = 256            # the cut's width while it is compared
RATIOS = [0.6 * 1.02 ** step for step in range(52)]   # the drawing's scale against the cut's framing, 0.6 to 1.67
MIN_SCORE = 0.25      # the normalised correlation under which a drawing is not taken as found on its cut
MIN_OVERLAP = 0.5     # the share of the cut the drawing must cover at its fit


def Blur(values, radius, passes=3):
    """A box blur of a float field, three times over (near a Gaussian), its edges held."""
    import numpy
    for _ in range(passes):
        for axis in (0, 1):
            padded = numpy.concatenate([numpy.repeat(numpy.take(values, [0], axis=axis), radius + 1, axis=axis), values,
                                        numpy.repeat(numpy.take(values, [-1], axis=axis), radius, axis=axis)], axis=axis)
            summed = numpy.cumsum(padded, axis=axis)
            size = values.shape[axis]
            upper = numpy.take(summed, range(2 * radius + 1, 2 * radius + 1 + size), axis=axis)
            lower = numpy.take(summed, range(0, size), axis=axis)
            values = (upper - lower) / (2 * radius + 1)
    return values


def Features(picture, width):
    """A picture's edges as a zero-mean, unit-energy field at a width: the gradient of its blurred grey,
    blurred, so a redraw's edges meet its cut's though its colours and shading differ."""
    import numpy
    from PIL import Image, ImageFilter
    height = max(1, round(picture.height * width / picture.width))
    grey = picture.convert("L").resize((max(1, round(width)), height), Image.LANCZOS).filter(ImageFilter.GaussianBlur(1.2))
    values = numpy.asarray(grey).astype(float)
    gy, gx = numpy.gradient(values)
    edges = Blur(numpy.hypot(gx, gy), 1)
    edges = edges - edges.mean()
    norm = numpy.sqrt((edges ** 2).sum()) or 1.0
    return edges / norm


def Overlap(cut, drawn, dy, dx):
    """The normalised correlation of the cut and the drawing shifted by (dy, dx) over where they overlap, and the
    share of the cut it covers."""
    import numpy
    ch, cw = cut.shape
    dh, dw = drawn.shape
    y0, x0 = max(0, dy), max(0, dx)
    y1, x1 = min(ch, dy + dh), min(cw, dx + dw)
    if y1 - y0 < 8 or x1 - x0 < 8:
        return -1.0, 0.0
    a = cut[y0:y1, x0:x1]
    b = drawn[y0 - dy:y1 - dy, x0 - dx:x1 - dx]
    a = a - a.mean()
    b = b - b.mean()
    denominator = math.sqrt(float((a ** 2).sum() * (b ** 2).sum())) or 1.0
    return float((a * b).sum()) / denominator, (y1 - y0) * (x1 - x0) / float(ch * cw)


def Fit(cut_picture, drawn_picture):
    """The scale k and the shift t, in pixels, with which a cut's pixel p lies at k p + t on its drawing, and the
    score of the fit."""
    import numpy
    scale_cut = WORK / cut_picture.width
    cut = Features(cut_picture, WORK)
    ch, cw = cut.shape
    same = drawn_picture.width / cut_picture.width          # the drawing framed as its cut
    best = None
    for ratio in RATIOS:
        k = same * ratio
        # The drawing brought to the cut's working pixels: it is then the cut shifted by tau.
        drawn = Features(drawn_picture, drawn_picture.width * scale_cut / k)
        dh, dw = drawn.shape
        height, width = ch + dh, cw + dw
        spectrum = numpy.fft.rfft2(drawn, (height, width)) * numpy.conj(numpy.fft.rfft2(cut, (height, width)))
        correlation = numpy.fft.irfft2(spectrum, (height, width))
        # The peaks of the cross-correlation, each judged by its normalised correlation where the two overlap.
        for index in numpy.argsort(correlation, axis=None)[-5:]:
            ty, tx = numpy.unravel_index(index, correlation.shape)
            ty = ty - height if ty > height // 2 else ty
            tx = tx - width if tx > width // 2 else tx
            # The drawing's pixel q lies at the cut's q + tau: it starts at -tau on the cut.
            score, covered = Overlap(cut, drawn, -int(ty), -int(tx))
            if covered >= MIN_OVERLAP and (best is None or score > best[0]):
                best = (score, k, int(ty), int(tx))
    if best is None:
        return None
    score, k, ty, tx = best
    # tau in the cut's working pixels; t in the drawing's: q_d = q_c + tau, p_d = k (q_d / scale_cut).
    return {"scale": k, "shift": [tx * k / scale_cut, ty * k / scale_cut], "score": round(score, 3)}


def Axes(panel):
    """The camera's right and up, as review-sheet.py's RenderPanels sets them."""
    def Normalised(v):
        length = math.sqrt(sum(c * c for c in v)) or 1.0
        return [c / length for c in v]

    def Cross(a, b):
        return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]

    toward = Normalised(panel["toward"])
    forward = [-c for c in toward]
    right = Normalised(Cross(forward, panel.get("up", [0.0, 0.0, 1.0])))
    up = Cross(right, forward)
    return right, up


def Register(spec_path, panels_path):
    """Fit every panel of a panels.json whose cameras were read off the cuts; answer each panel's fit."""
    from PIL import Image
    with open(panels_path, encoding="utf-8") as file:
        spec = json.load(file)
    if spec.get("cameras") != "cut":
        return {}
    folder = os.path.dirname(panels_path)
    answer = {}
    for panel in spec["panels"]:
        if "image" not in panel:
            continue
        stem = os.path.splitext(panel["image"])[0]
        cut_path = os.path.join(folder, "cut-" + stem + ".jpg")
        if not os.path.exists(cut_path):
            answer[stem] = "no cut"
            continue
        if "cut" not in panel:
            panel["cut"] = {"target": panel["target"], "width": panel["width"]}
        cut_camera = panel["cut"]
        cut_picture = Image.open(cut_path).convert("RGB")
        drawn_picture = Image.open(os.path.join(folder, panel["image"])).convert("RGB")
        fit = Fit(cut_picture, drawn_picture)
        if fit is None or fit["score"] < MIN_SCORE:
            panel["target"], panel["width"] = cut_camera["target"], cut_camera["width"]
            panel["fit"] = {"score": fit["score"] if fit else None, "kept": "the cut's camera"}
            answer[stem] = panel["fit"]
            continue
        k, (tx, ty) = fit["scale"], fit["shift"]
        cut_pixels_per_metre = cut_picture.width / cut_camera["width"]
        # The drawing's middle, on the cut, and the drawing's width, in metres.
        middle_x = (drawn_picture.width / 2.0 - tx) / k
        middle_y = (drawn_picture.height / 2.0 - ty) / k
        right, up = Axes(panel)
        across = (middle_x - cut_picture.width / 2.0) / cut_pixels_per_metre
        down = (middle_y - cut_picture.height / 2.0) / cut_pixels_per_metre
        panel["target"] = [round(cut_camera["target"][i] + right[i] * across - up[i] * down, 4) for i in range(3)]
        panel["width"] = round(drawn_picture.width / k / cut_pixels_per_metre, 4)
        panel["aspect"] = round(drawn_picture.width / drawn_picture.height, 4)
        panel["fit"] = {"scale": round(k / (drawn_picture.width / cut_picture.width), 3),
                        "shift_px": [round(tx, 1), round(ty, 1)], "score": fit["score"]}
        answer[stem] = panel["fit"]
    with open(panels_path, "w", encoding="utf-8", newline="\n") as file:
        json.dump(spec, file, indent=1, ensure_ascii=False)
        file.write("\n")
    return answer


if __name__ == "__main__":
    print(json.dumps(Register(None, sys.argv[1]), indent=1))
