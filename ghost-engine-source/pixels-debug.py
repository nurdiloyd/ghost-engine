#!/usr/bin/env python3
"""Samples pixels from the running development build's framebuffer.

A rendering change is checked by numbers, not by eye: "the ground under the cube
is 40 % darker than the ground beside it", not "looks shadowed". This fetches
/screenshot from this checkout's agent server (127.0.0.1, at the port in
ghost-engine-workspace/work/agent-port, 9090 without one), or reads a saved PNG, and
reports the colour at the points it is given.

    pixels-debug.py sample X,Y [X,Y ...]           colour at each point
    pixels-debug.py line X0,Y0 X1,Y1 [--steps N]   colour profile along a segment
    pixels-debug.py find RRGGBB [--tolerance T]    box around every pixel near a colour
    pixels-debug.py diff A.png B.png               how two screenshots differ
                    [--crop X,Y,W,H]               ...inside one rectangle only
    pixels-debug.py stats X0,Y0 X1,Y1              mean, deviation, least and
                                                   most of each channel in a box
    pixels-debug.py compare REF.png TEST.png       how far a picture is from a
                    [--crop X,Y,W,H]               converged reference: relMSE
                    [--sharpness X,Y,W,H]          in linear light, PSNR, and
                    [--step N]                     the fine detail kept in a box

    --file PNG     sample a saved screenshot instead of asking the server
    --save PNG     keep the screenshot that was sampled
    --radius R     average the (2R+1)^2 box around each point (default 1)
    --scale S      multiply every coordinate given by S: the content scale turns
                   window points into screenshot pixels (2 on Retina, 1.5 at
                   150 % on Windows)
    --json         print JSON instead of text

Coordinates are screenshot PIXELS with a top-left origin, the way an image
viewer counts them. That is the content scale times the window points /input
takes: twice them on a Retina display, the display scale on Windows, the same
on a 1x one. "level" is the mean of R, G and B, for comparing brightness.

There is no PIL or numpy on this machine, so the PNG is decoded here with zlib.
The same functions are importable from a verification script:

    spec = importlib.util.spec_from_file_location("pixels", ".../pixels-debug.py")
"""

import argparse
import json
import math
import os
import struct
import sys
import urllib.request
import zlib
from itertools import accumulate

def _agent_port():
    """The editor built in this checkout, on the port run-debug.sh (dev.py run on
    Windows) gave it
    (work/agent-port in its data folder: %LOCALAPPDATA%\\Ghost Engine Dev[ (<worktree>)]
    on Windows, ghost-engine-workspace on a Mac); GHOST_AGENT_PORT reaches
    another one, and 9090 is the port of a workspace that names none."""
    if os.environ.get("GHOST_AGENT_PORT"):
        return os.environ["GHOST_AGENT_PORT"]
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import importlib
    devTools = importlib.import_module("ghost-mcp")
    portFile = os.path.join(devTools.checkout_data_directory(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "work", "agent-port")
    try:
        with open(portFile) as handle:
            return handle.read().strip() or "9090"
    except OSError:
        return "9090"


SERVER = "http://127.0.0.1:" + _agent_port()
# Every request names its agent (AgentServer.h). A screenshot only reads, so it
# is served whoever holds the lock; set GHOST_AGENT to be told apart in the log.
AGENT_NAME = os.environ.get("GHOST_AGENT", "pixels-debug")
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"

# Channels per pixel for the PNG colour types this reads: grey, RGB, grey + alpha, RGBA.
CHANNELS_BY_COLOR_TYPE = {0: 1, 2: 3, 4: 2, 6: 4}


class Image:
    """Decoded 8-bit pixels, one bytes object per row, top row first."""

    def __init__(self, width, height, channels, rows):
        self.width = width
        self.height = height
        self.channels = channels
        self.rows = rows

    def pixel(self, x, y):
        """(r, g, b) at a pixel. Grey images answer the grey level three times."""
        row = self.rows[y]
        offset = x * self.channels
        if self.channels < 3:
            grey = row[offset]
            return (grey, grey, grey)
        return (row[offset], row[offset + 1], row[offset + 2])

    def average(self, x, y, radius):
        """Mean (r, g, b) over the box of the given radius, clipped to the image."""
        totals = [0, 0, 0]
        count = 0
        for sampleY in range(max(0, y - radius), min(self.height, y + radius + 1)):
            for sampleX in range(max(0, x - radius), min(self.width, x + radius + 1)):
                color = self.pixel(sampleX, sampleY)
                totals[0] += color[0]
                totals[1] += color[1]
                totals[2] += color[2]
                count += 1
        if count == 0:
            raise ValueError("point ({}, {}) is outside the {}x{} image".format(x, y, self.width, self.height))
        return tuple(total / count for total in totals)


def level(color):
    """Brightness as the mean of the three channels, 0..255."""
    return (color[0] + color[1] + color[2]) / 3.0


def _add_bytes_modulo(first, second):
    """Byte-wise (first + second) mod 256 over two equal-length byte strings.

    Done on two big integers at once rather than byte by byte: the low seven
    bits of every byte are added in parallel, which can carry into the eighth
    bit but never past it, and the eighth bit is then that carry exclusive-or
    the two inputs' own eighth bits.
    """
    length = len(first)
    lowMask = int.from_bytes(b"\x7f" * length, "big")
    highMask = int.from_bytes(b"\x80" * length, "big")
    firstValue = int.from_bytes(first, "big")
    secondValue = int.from_bytes(second, "big")
    total = ((firstValue & lowMask) + (secondValue & lowMask)) ^ ((firstValue ^ secondValue) & highMask)
    return total.to_bytes(length, "big")


def _unfilter_row(filterType, filtered, prior, bytesPerPixel):
    """One scanline back to raw bytes (PNG spec, section 9.2)."""
    length = len(filtered)

    if filterType == 0:
        return bytes(filtered)

    if filterType == 1:
        # Sub: each byte adds the one a pixel to its left, so every channel is
        # a running sum on its own.
        restored = bytearray(length)
        for channel in range(bytesPerPixel):
            restored[channel::bytesPerPixel] = bytes(map((255).__and__, accumulate(filtered[channel::bytesPerPixel])))
        return bytes(restored)

    if filterType == 2:
        return _add_bytes_modulo(filtered, prior)

    restored = bytearray(length)
    if filterType == 3:
        # Average of the left and the upper byte, left already restored.
        for channel in range(bytesPerPixel):
            left = 0
            for index in range(channel, length, bytesPerPixel):
                left = (filtered[index] + ((left + prior[index]) >> 1)) & 255
                restored[index] = left
        return bytes(restored)

    if filterType == 4:
        # Paeth: predict from left, up and upper-left, whichever is nearest
        # to left + up - upper-left.
        for channel in range(bytesPerPixel):
            left = 0
            upperLeft = 0
            for index in range(channel, length, bytesPerPixel):
                up = prior[index]
                distanceLeft = abs(up - upperLeft)
                distanceUp = abs(left - upperLeft)
                distanceUpperLeft = abs(left + up - upperLeft - upperLeft)
                if distanceLeft <= distanceUp and distanceLeft <= distanceUpperLeft:
                    predicted = left
                elif distanceUp <= distanceUpperLeft:
                    predicted = up
                else:
                    predicted = upperLeft
                left = (filtered[index] + predicted) & 255
                restored[index] = left
                upperLeft = up
        return bytes(restored)

    raise ValueError("unknown PNG filter type {}".format(filterType))


def decode_png(data):
    """An Image from the bytes of an 8-bit, non-interlaced PNG."""
    if data[:8] != PNG_SIGNATURE:
        raise ValueError("not a PNG")

    offset = 8
    width = height = channels = None
    compressed = []
    while offset < len(data):
        chunkLength, chunkType = struct.unpack(">I4s", data[offset:offset + 8])
        chunkData = data[offset + 8:offset + 8 + chunkLength]
        offset += 12 + chunkLength
        if chunkType == b"IHDR":
            width, height, bitDepth, colorType, _, _, interlace = struct.unpack(">IIBBBBB", chunkData)
            if bitDepth != 8 or colorType not in CHANNELS_BY_COLOR_TYPE or interlace != 0:
                raise ValueError("only 8-bit, non-interlaced grey/RGB/RGBA PNGs are read "
                                 "(bit depth {}, colour type {}, interlace {})".format(bitDepth, colorType, interlace))
            channels = CHANNELS_BY_COLOR_TYPE[colorType]
        elif chunkType == b"IDAT":
            compressed.append(chunkData)
        elif chunkType == b"IEND":
            break

    if width is None:
        raise ValueError("PNG has no IHDR")

    raw = zlib.decompress(b"".join(compressed))
    stride = width * channels
    rows = []
    prior = bytes(stride)
    for rowIndex in range(height):
        start = rowIndex * (stride + 1)
        restored = _unfilter_row(raw[start], raw[start + 1:start + 1 + stride], prior, channels)
        rows.append(restored)
        prior = restored
    return Image(width, height, channels, rows)


def fetch_screenshot(timeoutSeconds=10):
    """PNG bytes of the running build's framebuffer. /screenshot blocks until the
    render loop serves it, so the request always carries a timeout."""
    request = urllib.request.Request(SERVER + "/screenshot", headers={"X-Ghost-Agent": AGENT_NAME})
    with urllib.request.urlopen(request, timeout=timeoutSeconds) as response:
        data = response.read()
    if data[:8] != PNG_SIGNATURE:
        raise ValueError("the agent server answered, but not with a PNG")
    return data


def load_image(filePath=None, savePath=None):
    """Decode the given file, or fetch and decode a fresh screenshot."""
    if filePath:
        with open(filePath, "rb") as handle:
            data = handle.read()
    else:
        data = fetch_screenshot()
    if savePath:
        with open(savePath, "wb") as handle:
            handle.write(data)
    return decode_png(data)


def sample_line(image, start, end, steps, radius):
    """[(x, y, color)] at evenly spaced points from start to end inclusive."""
    samples = []
    for step in range(steps):
        fraction = step / (steps - 1) if steps > 1 else 0.0
        x = int(round(start[0] + (end[0] - start[0]) * fraction))
        y = int(round(start[1] + (end[1] - start[1]) * fraction))
        samples.append((x, y, image.average(x, y, radius)))
    return samples


def find_color(image, target, tolerance):
    """Bounding box, centre and count of every pixel within `tolerance` of `target`
    in each channel, or None when nothing matches."""
    minimumX = minimumY = None
    maximumX = maximumY = -1
    count = 0
    totalX = totalY = 0
    for y in range(image.height):
        for x in range(image.width):
            color = image.pixel(x, y)
            if (abs(color[0] - target[0]) <= tolerance and abs(color[1] - target[1]) <= tolerance
                    and abs(color[2] - target[2]) <= tolerance):
                minimumX = x if minimumX is None else min(minimumX, x)
                minimumY = y if minimumY is None else min(minimumY, y)
                maximumX = max(maximumX, x)
                maximumY = max(maximumY, y)
                totalX += x
                totalY += y
                count += 1
    if count == 0:
        return None
    return {
        "box": [minimumX, minimumY, maximumX, maximumY],
        "centre": [totalX / count, totalY / count],
        "count": count,
    }


def diff_images(first, second, threshold, crop=None):
    """How many pixels differ by more than `threshold` in any channel, the largest
    difference, and the box around the differing pixels. With `crop`, an
    (x, y, width, height) rectangle, only the pixels inside it are compared, so
    two screenshots whose editor chrome differs can still be compared where the
    game is drawn (get_state's game.render.target is that rectangle)."""
    if (first.width, first.height) != (second.width, second.height):
        raise ValueError("sizes differ: {}x{} and {}x{}".format(first.width, first.height, second.width, second.height))
    left, top, right, bottom = 0, 0, first.width, first.height
    if crop is not None:
        left = max(0, crop[0])
        top = max(0, crop[1])
        right = min(first.width, crop[0] + crop[2])
        bottom = min(first.height, crop[1] + crop[3])
    count = 0
    largest = 0
    box = None
    for y in range(top, bottom):
        firstRow = first.rows[y]
        secondRow = second.rows[y]
        if firstRow == secondRow:
            continue
        for x in range(left, right):
            firstColor = first.pixel(x, y)
            secondColor = second.pixel(x, y)
            difference = max(abs(firstColor[channel] - secondColor[channel]) for channel in range(3))
            if difference > threshold:
                count += 1
                if box is None:
                    box = [x, y, x, y]
                else:
                    box = [min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y)]
            largest = max(largest, difference)
    return {"differing": count, "largest": largest, "box": box}


# sRGB 8-bit levels as the linear light they encode (IEC 61966-2-1).
_LINEAR = [(level / 255.0) / 12.92 if level <= 10 else (((level / 255.0) + 0.055) / 1.055) ** 2.4
           for level in range(256)]


def _box(image, crop):
    if crop is None:
        return 0, 0, image.width, image.height
    return (max(0, crop[0]), max(0, crop[1]), min(image.width, crop[0] + crop[2]),
            min(image.height, crop[1] + crop[3]))


def _gradients(image, box):
    """Each pixel's level less its right and its lower neighbour's, inside the
    box: what fine detail there is, and what noise."""
    left, top, right, bottom = box
    gradients = []
    for y in range(top, bottom - 1):
        for x in range(left, right - 1):
            here = level(image.pixel(x, y))
            gradients.append((here - level(image.pixel(x + 1, y)), here - level(image.pixel(x, y + 1))))
    return gradients


def _detail(reference, test, box):
    """How much of the reference's fine detail the test keeps, inside the box:
    the test's gradients projected on the reference's, over the reference's
    own, sum(gt . gr) / sum(gr . gr). Noise the reference does not have is
    uncorrelated with its detail and averages out of it, so a blurred picture
    reads below 1 and a noisy one does not read as sharp; `noise` is what of
    the test's gradients is neither, as a share of the reference's detail."""
    referenceGradients = _gradients(reference, box)
    testGradients = _gradients(test, box)
    own = sum(gx * gx + gy * gy for gx, gy in referenceGradients)
    if own == 0:
        return {"kept": None, "noise": None, "referenceEnergy": 0.0}
    projected = sum(tx * rx + ty * ry for (tx, ty), (rx, ry) in zip(testGradients, referenceGradients))
    kept = projected / own
    residual = sum((tx - kept * rx) ** 2 + (ty - kept * ry) ** 2
                   for (tx, ty), (rx, ry) in zip(testGradients, referenceGradients))
    return {"kept": kept, "noise": residual / own, "referenceEnergy": own / len(referenceGradients)}


def compare_images(reference, test, crop=None, sharpnessBox=None, step=1):
    """How far `test` is from `reference` (a converged picture of the same
    view): the relative mean squared error in linear light, sum((t - r)^2 /
    (r^2 + 0.01)) / n, as offline renderers are compared; the PSNR and the mean
    absolute difference of the 8-bit levels; and, with `sharpnessBox`, how
    much of the reference's fine detail the test keeps there (`_detail`).
    Every `step`-th pixel in each direction, for a quicker figure."""
    if (reference.width, reference.height) != (test.width, test.height):
        raise ValueError("sizes differ: {}x{} and {}x{}".format(reference.width, reference.height,
                                                              test.width, test.height))
    left, top, right, bottom = _box(reference, crop)
    relative = 0.0
    squared = 0.0
    absolute = 0.0
    values = 0
    for y in range(top, bottom, step):
        referenceRow = reference.rows[y]
        testRow = test.rows[y]
        for x in range(left, right, step):
            offsetReference = x * reference.channels
            offsetTest = x * test.channels
            for channel in range(3):
                first = referenceRow[offsetReference + channel]
                second = testRow[offsetTest + channel]
                linearFirst = _LINEAR[first]
                relative += (_LINEAR[second] - linearFirst) ** 2 / (linearFirst * linearFirst + 0.01)
                squared += (second - first) ** 2
                absolute += abs(second - first)
                values += 1
    if values == 0:
        raise ValueError("the box holds no pixel")
    meanSquared = squared / values
    result = {"pixels": values // 3, "relMSE": relative / values,
              "psnr": float("inf") if meanSquared == 0 else 10.0 * math.log10(255.0 * 255.0 / meanSquared),
              "meanAbsolute": absolute / values}
    if sharpnessBox is not None:
        result["detail"] = _detail(reference, test, _box(reference, sharpnessBox))
    return result


def region_stats(image, start, end):
    """The mean, standard deviation, least and most of each channel over the box
    from `start` to `end` (both corners included), and of the level."""
    left, right = sorted((start[0], end[0]))
    top, bottom = sorted((start[1], end[1]))
    left, top = max(0, left), max(0, top)
    right, bottom = min(image.width - 1, right), min(image.height - 1, bottom)
    channels = [[], [], []]
    for y in range(top, bottom + 1):
        for x in range(left, right + 1):
            color = image.pixel(x, y)
            for channel in range(3):
                channels[channel].append(color[channel])
    count = len(channels[0])
    if count == 0:
        raise ValueError("the box holds no pixel")
    levels = [sum(channel[index] for channel in channels) / 3.0 for index in range(count)]

    def describe(values):
        mean = sum(values) / len(values)
        variance = sum((value - mean) ** 2 for value in values) / len(values)
        return {"mean": mean, "std": variance ** 0.5, "min": min(values), "max": max(values)}

    return {"box": [left, top, right, bottom], "pixels": count,
            "r": describe(channels[0]), "g": describe(channels[1]), "b": describe(channels[2]),
            "level": describe(levels)}


def _parse_rect(text):
    parts = text.split(",")
    if len(parts) != 4:
        raise argparse.ArgumentTypeError("expected X,Y,W,H, got '{}'".format(text))
    return tuple(int(round(float(part))) for part in parts)


def _parse_point(text, scale):
    parts = text.split(",")
    if len(parts) != 2:
        raise argparse.ArgumentTypeError("expected X,Y, got '{}'".format(text))
    return (int(round(float(parts[0]) * scale)), int(round(float(parts[1]) * scale)))


def _parse_hex(text):
    digits = text.lstrip("#")
    if len(digits) != 6:
        raise argparse.ArgumentTypeError("expected RRGGBB, got '{}'".format(text))
    return tuple(int(digits[index:index + 2], 16) for index in (0, 2, 4))


def _format_color(color):
    return "rgb({:6.1f} {:6.1f} {:6.1f})  level {:6.1f}".format(color[0], color[1], color[2], level(color))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--file", help="read this PNG instead of fetching /screenshot")
    parser.add_argument("--save", help="write the sampled screenshot here")
    parser.add_argument("--radius", type=int, default=1, help="average a (2R+1)^2 box (default 1)")
    parser.add_argument("--scale", type=float, default=1.0, help="multiply every coordinate given by this")
    parser.add_argument("--json", action="store_true", help="print JSON")
    commands = parser.add_subparsers(dest="command", required=True)

    sampleCommand = commands.add_parser("sample", help="colour at each point")
    sampleCommand.add_argument("points", nargs="+")

    lineCommand = commands.add_parser("line", help="colour profile along a segment")
    lineCommand.add_argument("start")
    lineCommand.add_argument("end")
    lineCommand.add_argument("--steps", type=int, default=11)

    findCommand = commands.add_parser("find", help="box around every pixel near a colour")
    findCommand.add_argument("color", type=_parse_hex)
    findCommand.add_argument("--tolerance", type=int, default=8)

    diffCommand = commands.add_parser("diff", help="how two screenshots differ")
    diffCommand.add_argument("first")
    diffCommand.add_argument("second")
    diffCommand.add_argument("--threshold", type=int, default=2, help="ignore differences up to this (default 2)")
    diffCommand.add_argument("--crop", type=_parse_rect, help="compare only inside X,Y,W,H (screenshot pixels)")

    compareCommand = commands.add_parser("compare", help="how far a picture is from a converged reference")
    compareCommand.add_argument("reference")
    compareCommand.add_argument("test")
    compareCommand.add_argument("--crop", type=_parse_rect, help="compare only inside X,Y,W,H (screenshot pixels)")
    compareCommand.add_argument("--sharpness", type=_parse_rect,
                                help="also measure how much of the reference's fine detail inside X,Y,W,H the test keeps")
    compareCommand.add_argument("--step", type=int, default=1, help="every N-th pixel each way (default 1)")

    statsCommand = commands.add_parser("stats", help="mean, deviation, least and most in a box")
    statsCommand.add_argument("start")
    statsCommand.add_argument("end")

    arguments = parser.parse_args()

    if arguments.command == "diff":
        result = diff_images(load_image(arguments.first), load_image(arguments.second), arguments.threshold,
                             arguments.crop)
        if arguments.json:
            print(json.dumps(result))
        else:
            print("{differing} pixels differ by more than the threshold, largest difference {largest}, box {box}".format(**result))
        return 0

    if arguments.command == "compare":
        result = compare_images(load_image(arguments.reference), load_image(arguments.test), arguments.crop,
                                arguments.sharpness, max(arguments.step, 1))
        if arguments.json:
            print(json.dumps(result))
        else:
            print("{pixels} pixels: relMSE {relMSE:.5f}, PSNR {psnr:.2f} dB, mean difference {meanAbsolute:.2f}".format(**result))
            if "detail" in result:
                print("detail kept {kept}, noise {noise}".format(**result["detail"]))
        return 0

    image = load_image(arguments.file, arguments.save)

    if arguments.command == "stats":
        result = region_stats(image, _parse_point(arguments.start, arguments.scale),
                              _parse_point(arguments.end, arguments.scale))
        if arguments.json:
            print(json.dumps(result))
        else:
            print("box {box}, {pixels} pixels".format(**result))
            for name in ("r", "g", "b", "level"):
                print("{:5s}  mean {mean:6.2f}  std {std:5.2f}  min {min:6.1f}  max {max:6.1f}".format(name, **result[name]))
        return 0

    if arguments.command == "sample":
        points = [_parse_point(text, arguments.scale) for text in arguments.points]
        results = [{"x": x, "y": y, "rgb": list(image.average(x, y, arguments.radius))} for (x, y) in points]
    elif arguments.command == "line":
        start = _parse_point(arguments.start, arguments.scale)
        end = _parse_point(arguments.end, arguments.scale)
        results = [{"x": x, "y": y, "rgb": list(color)}
                   for (x, y, color) in sample_line(image, start, end, arguments.steps, arguments.radius)]
    else:
        found = find_color(image, arguments.color, arguments.tolerance)
        if arguments.json:
            print(json.dumps(found))
        elif found is None:
            print("no pixel within {} of #{:02X}{:02X}{:02X}".format(arguments.tolerance, *arguments.color))
        else:
            print("{count} pixels, box {box}, centre ({centre[0]:.1f}, {centre[1]:.1f})".format(**found))
        return 0 if found is not None else 1

    if arguments.json:
        for result in results:
            result["level"] = level(result["rgb"])
        print(json.dumps({"width": image.width, "height": image.height, "samples": results}))
    else:
        print("{}x{} pixels".format(image.width, image.height))
        for result in results:
            print("({:5d}, {:5d})  {}".format(result["x"], result["y"], _format_color(result["rgb"])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
