"""How even a band is along a crease, in a picture (graphics-quality.md M3, the occlusion's bands).

    python .claude/plans/graphics-quality-ao-band.py IMAGE X0,Y0 X1,Y1 [OFFSET ...]
    python .claude/plans/graphics-quality-ao-band.py IMAGE --camera X,Y,Z,YAW,PITCH AX,AY,AZ BX,BY,BZ [OFFSET ...]

Reads the picture between pixels along lines parallel to the one from (X0, Y0) to (X1, Y1), each OFFSET pixels to
its right-hand side looking along it (below it, for a line that runs to the right), and for each says the mean
level and how far the level strays from its own running mean over WINDOW pixels: the ripple a clean band does not
have, in levels of 255. With --camera the line is where the world's line from A to B falls in a picture of
1920 x 1080 taken by a camera of the engine's there (looking down -z, turned YAW degrees about +y and then PITCH
about its own x, a vertical field of view of 50 degrees), a twentieth cut off each end.

The test model's eave (graphics-quality-ao-test-model.py) is the line -2,2.6,1.5 to 2,2.6,1.5, and the view the
bands were measured in is --camera -5.5,1.7,6.5,-48,0. Compare with the same lines of a picture taken with the
occlusion off: an antialiased edge has a ripple of its own on the row it crosses and the next.

Run from the repository's root (it borrows pixels-debug.py's PNG reader).
"""
import importlib.util
import math
import sys

spec = importlib.util.spec_from_file_location("pixels", "ghost-engine-source/pixels-debug.py")
pixels = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pixels)

WINDOW = 24
STEP = 0.5
PICTURE_WIDTH = 1920.0
PICTURE_HEIGHT = 1080.0
FIELD_OF_VIEW = 50.0
END_CUT = 0.05


def project(camera, point):
    x, y, z, yaw, pitch = camera
    yaw = math.radians(yaw)
    pitch = math.radians(pitch)
    forward = (-math.sin(yaw) * math.cos(pitch), math.sin(pitch), -math.cos(yaw) * math.cos(pitch))
    right = (math.cos(yaw), 0.0, -math.sin(yaw))
    up = (right[1] * forward[2] - right[2] * forward[1], right[2] * forward[0] - right[0] * forward[2],
          right[0] * forward[1] - right[1] * forward[0])
    offset = (point[0] - x, point[1] - y, point[2] - z)
    depth = sum(offset[axis] * forward[axis] for axis in range(3))
    across = sum(offset[axis] * right[axis] for axis in range(3))
    rise = sum(offset[axis] * up[axis] for axis in range(3))
    focal = (PICTURE_HEIGHT / 2.0) / math.tan(math.radians(FIELD_OF_VIEW) / 2.0)
    return (PICTURE_WIDTH / 2.0 + focal * across / depth, PICTURE_HEIGHT / 2.0 - focal * rise / depth)


def numbers(text):
    return [float(part) for part in text.split(",")]


def level_at(image, x, y):
    left = int(math.floor(x - 0.5))
    top = int(math.floor(y - 0.5))
    across = x - 0.5 - left
    down = y - 0.5 - top
    total = 0.0
    for row in range(2):
        for column in range(2):
            color = image.pixel(min(max(left + column, 0), image.width - 1), min(max(top + row, 0), image.height - 1))
            weight = (across if column == 1 else 1.0 - across) * (down if row == 1 else 1.0 - down)
            total += weight * (color[0] + color[1] + color[2]) / 3.0
    return total


def main():
    image = pixels.decode_png(open(sys.argv[1], "rb").read())
    if sys.argv[2] == "--camera":
        camera = numbers(sys.argv[3])
        start = project(camera, numbers(sys.argv[4]))
        end = project(camera, numbers(sys.argv[5]))
        x0 = start[0] + (end[0] - start[0]) * END_CUT
        y0 = start[1] + (end[1] - start[1]) * END_CUT
        x1 = end[0] - (end[0] - start[0]) * END_CUT
        y1 = end[1] - (end[1] - start[1]) * END_CUT
        rest = sys.argv[6:]
        print("line %.1f,%.1f to %.1f,%.1f" % (x0, y0, x1, y1))
    else:
        x0, y0 = numbers(sys.argv[2])
        x1, y1 = numbers(sys.argv[3])
        rest = sys.argv[4:]
    offsets = [float(part) for part in rest] or [-1.0, 0.0, 1.0, 2.0, 3.0, 4.0]
    length = math.hypot(x1 - x0, y1 - y0)
    along = ((x1 - x0) / length, (y1 - y0) / length)
    side = (-along[1], along[0])
    count = int(length / STEP)
    half = int(WINDOW / STEP / 2)
    worst = 0.0
    for offset in offsets:
        levels = []
        for index in range(count):
            reach = index * STEP
            levels.append(level_at(image, x0 + along[0] * reach + side[0] * offset,
                                   y0 + along[1] * reach + side[1] * offset))
        strays = []
        for index in range(half, count - half):
            window = levels[index - half:index + half + 1]
            strays.append(levels[index] - sum(window) / len(window))
        mean = sum(levels) / len(levels)
        ripple = math.sqrt(sum(stray * stray for stray in strays) / len(strays))
        peak = max(strays) - min(strays)
        worst = max(worst, peak)
        print("offset %4.1f  mean %6.1f  ripple (rms) %5.2f  peak to peak %5.1f" % (offset, mean, ripple, peak))
    print("worst peak to peak %.1f" % worst)


main()
