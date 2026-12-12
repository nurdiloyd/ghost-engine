"""Measure BendGUI's DrawCurve from a screenshot of the editor's curve test card.

project-flow.md M1 a. The editor draws the card with `show_curve_test {"shown": true}`,
whose answer names the card's rectangle and every curve's points in window points;
this script reads that answer (a JSON file) and a full-size screenshot of the window
(`screenshot {"size": "full", "path": ...}`), and measures each curve's ink:

- its width, piece by piece along its length: the ink of the pixels nearest each
  piece, over the piece's length, in physical pixels, against the width asked;
- its joints: the narrowest piece, where a gap between two chords would show;
- its dashes: the length of each dash and of each gap along the curve, and the
  period, against those asked.

White on black, so a pixel's red over 255 is how much of it the stroke covers.

Usage: python project-flow-curve-measure.py <answer.json> <screenshot.png> [<window width in points>]
Exits 0 when every check passes, 1 when one does not.
"""

import json
import math
import sys

import numpy
from PIL import Image

PIECE_POINTS = 8.0
WIDTH_TOLERANCE_PIXELS = 0.5
DASH_TOLERANCE_PIXELS = 0.75


def cubic(curve, t):
    p0 = numpy.array(curve["start"], dtype=float)
    p1 = numpy.array(curve["startHandle"], dtype=float)
    p2 = numpy.array(curve["endHandle"], dtype=float)
    p3 = numpy.array(curve["end"], dtype=float)
    u = 1.0 - t
    return (u ** 3)[:, None] * p0 + (3 * u * u * t)[:, None] * p1 + (3 * u * t * t)[:, None] * p2 + (t ** 3)[:, None] * p3


def sample(curve, scale, count=20000):
    t = numpy.linspace(0.0, 1.0, count)
    points = cubic(curve, t) * scale
    steps = numpy.linalg.norm(numpy.diff(points, axis=0), axis=1)
    along = numpy.concatenate([[0.0], numpy.cumsum(steps)])
    return points, along


def ink_by_along(coverage, curve, scale):
    """Every inked pixel near the curve, with how far along the curve its nearest point is."""
    points, along = sample(curve, scale)
    reach = curve["width"] * scale * 0.5 + 3.0
    left = int(max(points[:, 0].min() - reach, 0))
    right = int(min(points[:, 0].max() + reach + 1, coverage.shape[1]))
    top = int(max(points[:, 1].min() - reach, 0))
    bottom = int(min(points[:, 1].max() + reach + 1, coverage.shape[0]))
    window = coverage[top:bottom, left:right]
    rows, columns = numpy.nonzero(window > 0.0)
    centres = numpy.stack([columns + left + 0.5, rows + top + 0.5], axis=1)
    inks = window[rows, columns]
    alongs = numpy.empty(len(centres))
    distances = numpy.empty(len(centres))
    for start in range(0, len(centres), 2000):
        chunk = centres[start:start + 2000]
        difference = chunk[:, None, :] - points[None, ::4, :]
        squared = (difference ** 2).sum(axis=2)
        nearest = squared.argmin(axis=1)
        alongs[start:start + 2000] = along[::4][nearest]
        distances[start:start + 2000] = numpy.sqrt(squared[numpy.arange(len(chunk)), nearest])
    keep = distances <= reach
    return alongs[keep], inks[keep], along[-1]


def measure_width(coverage, curve, scale):
    alongs, inks, length = ink_by_along(coverage, curve, scale)
    asked = max(curve["width"] * scale, 1.0)
    piece = PIECE_POINTS * scale
    # The ends are square and fade over a pixel; the pieces start a pixel in.
    edges = numpy.arange(1.0, length - 1.0 - piece + 1e-6, piece)
    widths = []
    for edge in edges:
        inside = (alongs >= edge) & (alongs < edge + piece)
        widths.append(inks[inside].sum() / piece)
    widths = numpy.array(widths)
    worst = float(numpy.abs(widths - asked).max())
    return {
        "name": curve["name"],
        "askedPixels": round(asked, 3),
        "meanPixels": round(float(widths.mean()), 3),
        "narrowestPixels": round(float(widths.min()), 3),
        "widestPixels": round(float(widths.max()), 3),
        "pieces": len(widths),
        "lengthPixels": round(float(length), 1),
        "passes": worst <= WIDTH_TOLERANCE_PIXELS,
    }


def measure_dashes(coverage, curve, scale):
    """Each dash is a cluster of ink along the curve, apart from the next by its gap: its
    length is its ink over the stroke's width, its middle the ink's mean place along."""
    alongs, inks, length = ink_by_along(coverage, curve, scale)
    width = max(curve["width"] * scale, 1.0)
    order = numpy.argsort(alongs)
    alongs = alongs[order]
    inks = inks[order]
    breaks = numpy.nonzero(numpy.diff(alongs) > 2.0)[0] + 1
    lengths = []
    middles = []
    for cluster in numpy.split(numpy.arange(len(alongs)), breaks):
        ink = inks[cluster].sum()
        lengths.append(ink / width)
        middles.append(float((alongs[cluster] * inks[cluster]).sum() / ink))
    # The last dash may be cut by the curve's end.
    whole = lengths[:-1]
    periods = numpy.diff(middles[:-1])
    dashAsked = curve["dashLength"] * scale
    gapAsked = curve["gapLength"] * scale
    gaps = periods - (numpy.array(whole[:-1]) + numpy.array(whole[1:])) * 0.5
    worstDash = max(abs(dash - dashAsked) for dash in whole)
    worstGap = float(numpy.abs(gaps - gapAsked).max())
    worstPeriod = float(numpy.abs(periods - (dashAsked + gapAsked)).max())
    return {
        "name": curve["name"],
        "dashes": len(lengths),
        "dashAskedPixels": dashAsked,
        "dashMeanPixels": round(float(numpy.mean(whole)), 3),
        "dashWorstOffPixels": round(float(worstDash), 3),
        "gapAskedPixels": gapAsked,
        "gapMeanPixels": round(float(gaps.mean()), 3),
        "gapWorstOffPixels": round(worstGap, 3),
        "periodAskedPixels": dashAsked + gapAsked,
        "periodMeanPixels": round(float(periods.mean()), 3),
        "periodWorstOffPixels": round(worstPeriod, 3),
        "firstDashMiddlePixels": round(middles[0], 3),
        "passes": worstDash <= DASH_TOLERANCE_PIXELS and worstGap <= DASH_TOLERANCE_PIXELS
        and worstPeriod <= DASH_TOLERANCE_PIXELS,
    }


def main():
    answer = json.load(open(sys.argv[1], encoding="utf-8"))
    data = answer.get("data", answer)
    image = numpy.asarray(Image.open(sys.argv[2]).convert("RGB"), dtype=float)
    windowPoints = float(sys.argv[3]) if len(sys.argv) > 3 else image.shape[1]
    scale = image.shape[1] / windowPoints
    coverage = image[:, :, 0] / 255.0
    x, y, w, h = [value * scale for value in data["card"]]
    mask = numpy.zeros_like(coverage)
    mask[int(round(y)):int(round(y + h)), int(round(x)):int(round(x + w))] = 1.0
    coverage = coverage * mask
    results = []
    for curve in data["curves"]:
        if curve["dashLength"] > 0.0:
            results.append(measure_dashes(coverage, curve, scale))
        else:
            results.append(measure_width(coverage, curve, scale))
    print(json.dumps({"scale": scale, "results": results}, indent=2))
    sys.exit(0 if all(result["passes"] for result in results) else 1)


if __name__ == "__main__":
    main()
