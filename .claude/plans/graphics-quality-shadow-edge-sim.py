"""How far a shadow's edge strays from straight, for a few filters of a shadow map (graphics-quality.md M3, "the
shadow map's stepped edges").

    python .claude/plans/graphics-quality-shadow-edge-sim.py

A straight silhouette is drawn into a map a texel at a time (a texel casts when its middle is behind the line), and
looked up as SunShadowMap's receiver does: comparisons mixed between the four texels round a tap (the hardware's),
summed over a filter's taps. For each filter and each slope of the line across the map's grid (1:4 is a step every
four texels), it says how far the half-lit contour strays from the line, least to most in texels, and last how wide
the edge is from a tenth lit to nine tenths. No filter a few texels wide straightens steps longer than itself: the
lever is how many texels the map has for a pixel of the screen.
"""
import math


def casts(column, row, normal):
    return (column + 0.5 - 100.3) * normal[0] + (row + 0.5 - 100.7) * normal[1] < 0.0


def compared(point, normal):
    x = point[0] - 0.5
    y = point[1] - 0.5
    left = math.floor(x)
    low = math.floor(y)
    across = x - left
    up = y - low
    lit = 0.0
    for row in range(2):
        for column in range(2):
            weight = (across if column == 1 else 1.0 - across) * (up if row == 1 else 1.0 - up)
            if not casts(left + column, low + row, normal):
                lit += weight
    return lit


def vogel(count, radius, weigh):
    taps = []
    for index in range(count):
        share = math.sqrt((index + 0.5) / count)
        angle = index * 2.39996323
        taps.append((share * radius * math.cos(angle), share * radius * math.sin(angle), weigh(share)))
    return taps


def vogel_warped(count, radius, power):
    """Taps drawn toward the middle (their share of the radius raised to a power), each counting alike."""
    taps = []
    for index in range(count):
        share = math.sqrt((index + 0.5) / count) ** power
        angle = index * 2.39996323
        taps.append((share * radius * math.cos(angle), share * radius * math.sin(angle), 1.0))
    return taps


def grid(side, spacing):
    taps = []
    for row in range(side):
        for column in range(side):
            taps.append(((column - (side - 1) / 2.0) * spacing, (row - (side - 1) / 2.0) * spacing, 1.0))
    return taps


def visibility(point, taps, normal):
    total = 0.0
    weights = 0.0
    for across, up, weight in taps:
        total += weight * compared((point[0] + across, point[1] + up), normal)
        weights += weight
    return total / weights


def crossing(along, direction, normal, taps, level):
    low = -6.0
    high = 6.0
    for _ in range(26):
        middle = 0.5 * (low + high)
        point = (100.3 + along * direction[0] + middle * normal[0], 100.7 + along * direction[1] + middle * normal[1])
        if visibility(point, taps, normal) < level:
            low = middle
        else:
            high = middle
    return 0.5 * (low + high)


FILTERS = [
    ("as it is: 32, flat, 1.5", vogel(32, 1.5, lambda share: 1.0)),
    ("32, flat, 2.0", vogel(32, 2.0, lambda share: 1.0)),
    ("32, flat, 2.5", vogel(32, 2.5, lambda share: 1.0)),
    ("32, cone, 2.5", vogel(32, 2.5, lambda share: 1.0 - share)),
    ("32, cone, 3.0", vogel(32, 3.0, lambda share: 1.0 - share)),
    ("32, hann, 2.5", vogel(32, 2.5, lambda share: 0.5 + 0.5 * math.cos(math.pi * share))),
    ("32, hann, 3.0", vogel(32, 3.0, lambda share: 0.5 + 0.5 * math.cos(math.pi * share))),
    ("32, hann, 3.5", vogel(32, 3.5, lambda share: 0.5 + 0.5 * math.cos(math.pi * share))),
    ("32, warped 1.5, 3.0", vogel_warped(32, 3.0, 1.5)),
    ("32, warped 2.0, 3.5", vogel_warped(32, 3.5, 2.0)),
    ("16, hann, 3.0", vogel(16, 3.0, lambda share: 0.5 + 0.5 * math.cos(math.pi * share))),
    ("nine taps, 1.5 apart", grid(3, 1.5)),
    ("5x5, 1 apart (a tent 2.5)", grid(5, 1.0)),
]


def main():
    slopes = [2.0, 3.0, 4.0, 5.3, 7.0, 10.0]
    print("%-28s %s   edge" % ("filter", "  ".join("1:%-4g" % slope for slope in slopes)))
    for name, taps in FILTERS:
        strays = []
        widths = []
        for slope in slopes:
            angle = math.atan(1.0 / slope)
            direction = (math.cos(angle), math.sin(angle))
            normal = (-math.sin(angle), math.cos(angle))
            found = []
            for index in range(240):
                along = index * 0.25
                found.append(crossing(along, direction, normal, taps, 0.5))
            mean = sum(found) / len(found)
            strays.append(max(found) - min(found))
            tenth = crossing(3.1, direction, normal, taps, 0.1)
            nine = crossing(3.1, direction, normal, taps, 0.9)
            widths.append(nine - tenth)
        print("%-28s %s   %.2f" % (name, "  ".join("%6.3f" % stray for stray in strays), sum(widths) / len(widths)))


main()
