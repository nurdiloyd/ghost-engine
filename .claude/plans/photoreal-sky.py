#!/usr/bin/env python3
"""A reference for photoreal.md M2's sky: the radiance of a clear sky seen from
the ground, by brute force, to hold the engine's LUT atmosphere to.

    photoreal-sky.py check [--reference FILE] [--paths N]
        Builds photoreal-sky-check.cpp against the engine's Atmosphere.cpp,
        runs it, and says how far its sky is from this reference (computed
        here, or read from FILE, a --json run's output): per view, the
        luminance's difference and the reference's own standard error.

    photoreal-sky.py [--paths N] [--seed S] [--json]
        For the sun at 5, 30 and 60 degrees above the horizon, the sky's
        radiance at the zenith and at the horizon (looking 2 degrees up, toward
        and away from the sun), in candela per square metre for a sun of
        128,000 lux at the top of the atmosphere, each with its Monte Carlo
        standard error. And the sun's illuminance at the ground through the
        atmosphere.

The atmosphere is Hillaire's ("A Scalable and Production Ready Sky and
Atmosphere Rendering Technique", 2020) and Bruneton's before it, as the engine
uses it: Rayleigh and Mie scattering with exponential profiles, ozone
absorption in a tent around 25 km, a spherical planet with a Lambertian ground.
What it computes is that model's radiance with every order of scattering, by a
volumetric path tracer — not the LUTs' approximations (a multiple-scattering
term isotropic and from an infinite slab), which are what it checks.

Pure Python, no numpy: slow, a few minutes at the default paths.
"""
import argparse
import json
import math
import random

PLANET_RADIUS = 6360e3
ATMOSPHERE_TOP = 6460e3
RAYLEIGH_SCATTERING = (5.802e-6, 13.558e-6, 33.1e-6)
RAYLEIGH_HEIGHT = 8e3
MIE_SCATTERING = 3.996e-6
MIE_ABSORPTION = 4.40e-6
MIE_HEIGHT = 1.2e3
MIE_G = 0.8
OZONE_ABSORPTION = (0.650e-6, 1.881e-6, 0.085e-6)
OZONE_CENTRE = 25e3
OZONE_HALF_WIDTH = 15e3
GROUND_ALBEDO = 0.3
SUN_ILLUMINANCE = 128000.0
EYE_HEIGHT = 200.0


def densities(height):
    rayleigh = math.exp(-height / RAYLEIGH_HEIGHT)
    mie = math.exp(-height / MIE_HEIGHT)
    ozone = max(0.0, 1.0 - abs(height - OZONE_CENTRE) / OZONE_HALF_WIDTH)
    return rayleigh, mie, ozone


def extinction(height):
    rayleigh, mie, ozone = densities(height)
    return tuple(RAYLEIGH_SCATTERING[channel] * rayleigh + (MIE_SCATTERING + MIE_ABSORPTION) * mie
                 + OZONE_ABSORPTION[channel] * ozone for channel in range(3))


def height_of(point):
    return math.sqrt(point[0] ** 2 + point[1] ** 2 + point[2] ** 2) - PLANET_RADIUS


def sphere_exit(origin, direction, radius):
    """Distance along the ray to where it leaves a sphere it is inside, or the
    nearest hit of one it is outside (None for none)."""
    b = origin[0] * direction[0] + origin[1] * direction[1] + origin[2] * direction[2]
    c = origin[0] ** 2 + origin[1] ** 2 + origin[2] ** 2 - radius * radius
    discriminant = b * b - c
    if discriminant < 0.0:
        return None
    root = math.sqrt(discriminant)
    near, far = -b - root, -b + root
    if c > 0.0:
        return near if near > 0.0 else None
    return far


def segment(origin, direction):
    """How far the ray goes in the atmosphere, and whether it ends on the ground."""
    ground = sphere_exit(origin, direction, PLANET_RADIUS)
    top = sphere_exit(origin, direction, ATMOSPHERE_TOP)
    if ground is not None and ground > 0.0:
        return ground, True
    return top if top is not None else 0.0, False


def transmittance(origin, direction, steps=40):
    length, hitsGround = segment(origin, direction)
    if hitsGround:
        return (0.0, 0.0, 0.0)
    optical = [0.0, 0.0, 0.0]
    step = length / steps
    for index in range(steps):
        t = (index + 0.5) * step
        point = (origin[0] + direction[0] * t, origin[1] + direction[1] * t, origin[2] + direction[2] * t)
        sigma = extinction(height_of(point))
        for channel in range(3):
            optical[channel] += sigma[channel] * step
    return tuple(math.exp(-value) for value in optical)


def rayleigh_phase(cosine):
    return 3.0 / (16.0 * math.pi) * (1.0 + cosine * cosine)


def mie_phase(cosine):
    """Cornette-Shanks, as Hillaire uses."""
    g = MIE_G
    k = 3.0 / (8.0 * math.pi) * (1.0 - g * g) / (2.0 + g * g)
    return k * (1.0 + cosine * cosine) / (1.0 + g * g - 2.0 * g * cosine) ** 1.5


def random_direction(generator):
    z = generator.uniform(-1.0, 1.0)
    angle = generator.uniform(0.0, 2.0 * math.pi)
    across = math.sqrt(max(0.0, 1.0 - z * z))
    return (across * math.cos(angle), across * math.sin(angle), z)


def dot(first, second):
    return first[0] * second[0] + first[1] * second[1] + first[2] * second[2]


def sun_light(point, sun):
    """The sun's illuminance arriving at a point, per channel."""
    through = transmittance(point, sun, 24)
    return tuple(SUN_ILLUMINANCE * value for value in through)


def radiance(origin, direction, sun, generator, bounces=6, steps=48):
    """One path's estimate of the radiance arriving at `origin` from
    `direction`: next-event estimation toward the sun at every scattering
    point, and an unbiased stochastic choice of where to scatter next."""
    total = [0.0, 0.0, 0.0]
    throughput = [1.0, 1.0, 1.0]
    for bounce in range(bounces):
        length, hitsGround = segment(origin, direction)
        if length <= 0.0:
            break
        step = length / steps
        optical = [0.0, 0.0, 0.0]
        # Collect the in-scattered sunlight along the segment (single scattering
        # of this order), and keep each step's weight for choosing where the
        # next order scatters.
        weights = []
        for index in range(steps):
            t = (index + generator.random()) * step
            point = (origin[0] + direction[0] * t, origin[1] + direction[1] * t, origin[2] + direction[2] * t)
            height = height_of(point)
            rayleigh, mie, _ = densities(height)
            sigma = extinction(height)
            here = [math.exp(-(optical[channel] + sigma[channel] * step * 0.5)) for channel in range(3)]
            # The angle the light turns through: it travels along -sun and leaves
            # toward the eye along -direction, so cos = dot(sun, direction), and
            # looking at the sun is forward scattering.
            cosine = dot(direction, sun)
            light = sun_light(point, sun)
            for channel in range(3):
                scattering = (RAYLEIGH_SCATTERING[channel] * rayleigh * rayleigh_phase(cosine)
                              + MIE_SCATTERING * mie * mie_phase(cosine))
                total[channel] += throughput[channel] * here[channel] * scattering * light[channel] * step
            weights.append((t, here, rayleigh, mie))
            for channel in range(3):
                optical[channel] += sigma[channel] * step
        # The next order: a point picked uniformly along the segment, a new
        # direction uniformly on the sphere, weighted by what scatters there.
        if hitsGround and bounce < bounces - 1 and generator.random() < 0.5:
            # The ground: Lambertian, lit by the sun, and a new direction above it.
            end = (origin[0] + direction[0] * length, origin[1] + direction[1] * length,
                   origin[2] + direction[2] * length)
            normal = tuple(value / math.sqrt(dot(end, end)) for value in end)
            groundThrough = [math.exp(-optical[channel]) for channel in range(3)]
            cosineSun = max(0.0, dot(normal, sun))
            light = sun_light(end, sun)
            for channel in range(3):
                total[channel] += (throughput[channel] * groundThrough[channel] * GROUND_ALBEDO / math.pi
                                   * cosineSun * light[channel] * 2.0)
            newDirection = random_direction(generator)
            if dot(newDirection, normal) < 0.0:
                newDirection = tuple(-value for value in newDirection)
            # Cosine-weighted Lambert over a uniform hemisphere pick: albedo/pi *
            # cos / (1 / (2 pi)) = 2 albedo cos; and the 0.5 choice, so 2.
            cosineOut = dot(newDirection, normal)
            for channel in range(3):
                throughput[channel] *= groundThrough[channel] * 2.0 * GROUND_ALBEDO * cosineOut * 2.0
            origin = (end[0] + normal[0] * 1.0, end[1] + normal[1] * 1.0, end[2] + normal[2] * 1.0)
            direction = newDirection
            continue
        index = generator.randrange(steps)
        t, here, rayleigh, mie = weights[index]
        newDirection = random_direction(generator)
        cosine = dot(direction, newDirection)
        groundFactor = 2.0 if hitsGround else 1.0
        for channel in range(3):
            scattering = (RAYLEIGH_SCATTERING[channel] * rayleigh * rayleigh_phase(cosine)
                          + MIE_SCATTERING * mie * mie_phase(cosine))
            # Uniform along the segment (pdf 1/length), uniform on the sphere
            # (pdf 1/(4 pi)).
            throughput[channel] *= here[channel] * scattering * length * 4.0 * math.pi * groundFactor
        origin = (origin[0] + direction[0] * t, origin[1] + direction[1] * t, origin[2] + direction[2] * t)
        direction = newDirection
        if max(throughput) < 1e-6:
            break
    return total


def sky(sunElevationDegrees, view, paths, generator):
    elevation = math.radians(sunElevationDegrees)
    sun = (math.cos(elevation), 0.0, math.sin(elevation))
    eye = (0.0, 0.0, PLANET_RADIUS + EYE_HEIGHT)
    sums = [0.0, 0.0, 0.0]
    squares = [0.0, 0.0, 0.0]
    for _ in range(paths):
        value = radiance(eye, view, sun, generator)
        for channel in range(3):
            sums[channel] += value[channel]
            squares[channel] += value[channel] ** 2
    mean = [value / paths for value in sums]
    error = [math.sqrt(max(squares[channel] / paths - mean[channel] ** 2, 0.0) / paths) for channel in range(3)]
    return mean, error


def luminance(color):
    return 0.2126 * color[0] + 0.7152 * color[1] + 0.0722 * color[2]


def check(referenceFile, paths, seed):
    """The engine's sky against this reference, by luminance."""
    import os
    import re
    import subprocess
    import tempfile
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    source = os.path.join(root, "ghost-engine-source")
    glm = None
    deps = os.path.join(source, "cache", "ghost-engine", "_deps")
    for name in sorted(os.listdir(deps)) if os.path.isdir(deps) else []:
        if name == "glm-src":
            glm = os.path.join(deps, name)
    if glm is None:
        print("no glm in", deps, "- build the Debug tree once first")
        return 2
    sdk = subprocess.run(["xcrun", "--sdk", "macosx", "--show-sdk-path"], capture_output=True, text=True).stdout.strip()
    binary = os.path.join(tempfile.mkdtemp(), "photoreal-sky-check")
    subprocess.run(["xcrun", "--sdk", "macosx", "clang++", "-isysroot", sdk, "-std=c++17", "-O2",
                    "-I", os.path.join(source, "src", "Runtime"), "-I", glm,
                    os.path.join(os.path.dirname(os.path.abspath(__file__)), "photoreal-sky-check.cpp"),
                    os.path.join(source, "src", "Runtime", "Contexts", "Game", "Atmosphere.cpp"), "-o", binary],
                   check=True)
    output = subprocess.run([binary], capture_output=True, text=True, check=True).stdout
    ours = {}
    for line in output.split("\n"):
        match = re.match(r"sun\s+(\d+) deg\s+(\S+)\s+rgb\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)", line)
        if match:
            ours[("sun" + match.group(1), match.group(2))] = [float(match.group(index)) for index in (3, 4, 5)]
        elif "sun on ground" in line:
            print(line.strip())
    if referenceFile:
        with open(referenceFile) as handle:
            reference = json.load(handle)
    else:
        reference = compute(paths, seed)
    worst = 0.0
    for sun in ("sun5", "sun30", "sun60"):
        for view in ("zenith", "horizonTowardSun", "horizonAwayFromSun"):
            expected = reference[sun][view]["radiance"]
            error = reference[sun][view]["error"]
            got = ours[(sun, view)]
            difference = luminance(got) / luminance(expected) - 1.0
            standardError = math.sqrt(sum((weight * value) ** 2 for weight, value in
                                          zip((0.2126, 0.7152, 0.0722), error))) / luminance(expected)
            worst = max(worst, abs(difference))
            print("%-6s %-19s engine %7.0f reference %7.0f cd/m2  %+5.1f%%  (reference +- %.1f%%)" % (
                sun, view, luminance(got), luminance(expected), 100.0 * difference, 100.0 * standardError))
    print("largest difference %.1f%%" % (100.0 * worst))
    return 0


def compute(paths, seed):
    generator = random.Random(seed)
    up = 2.0
    views = {"zenith": (0.0, 0.0, 1.0),
             "horizonTowardSun": (math.cos(math.radians(up)), 0.0, math.sin(math.radians(up))),
             "horizonAwayFromSun": (-math.cos(math.radians(up)), 0.0, math.sin(math.radians(up)))}
    results = {}
    for elevation in (5.0, 30.0, 60.0):
        sunRadians = math.radians(elevation)
        sun = (math.cos(sunRadians), 0.0, math.sin(sunRadians))
        ground = sun_light((0.0, 0.0, PLANET_RADIUS + EYE_HEIGHT), sun)
        entry = {"sunAtGroundLux": [value * math.sin(sunRadians) for value in ground],
                 "sunTransmittance": [value / SUN_ILLUMINANCE for value in ground]}
        for name, view in views.items():
            mean, error = sky(elevation, view, paths, generator)
            entry[name] = {"radiance": mean, "error": error}
        results["sun%d" % int(elevation)] = entry
    return results


def main():
    import sys
    if len(sys.argv) > 1 and sys.argv[1] == "check":
        checkParser = argparse.ArgumentParser()
        checkParser.add_argument("command")
        checkParser.add_argument("--reference")
        checkParser.add_argument("--paths", type=int, default=2000)
        checkParser.add_argument("--seed", type=int, default=1)
        checkArguments = checkParser.parse_args()
        return check(checkArguments.reference, checkArguments.paths, checkArguments.seed)
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--paths", type=int, default=400)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--json", action="store_true")
    arguments = parser.parse_args()
    generator = random.Random(arguments.seed)
    up = 2.0
    views = {"zenith": (0.0, 0.0, 1.0),
             "horizonTowardSun": (math.cos(math.radians(up)), 0.0, math.sin(math.radians(up))),
             "horizonAwayFromSun": (-math.cos(math.radians(up)), 0.0, math.sin(math.radians(up)))}
    results = {}
    for elevation in (5.0, 30.0, 60.0):
        sunRadians = math.radians(elevation)
        sun = (math.cos(sunRadians), 0.0, math.sin(sunRadians))
        ground = sun_light((0.0, 0.0, PLANET_RADIUS + EYE_HEIGHT), sun)
        entry = {"sunAtGroundLux": [value * math.sin(sunRadians) for value in ground],
                 "sunTransmittance": [value / SUN_ILLUMINANCE for value in ground]}
        for name, view in views.items():
            mean, error = sky(elevation, view, arguments.paths, generator)
            entry[name] = {"radiance": mean, "error": error}
            if not arguments.json:
                print("sun %4.0f deg  %-19s rgb %9.1f %9.1f %9.1f cd/m2  (+- %.1f %.1f %.1f)" % (
                    elevation, name, mean[0], mean[1], mean[2], error[0], error[1], error[2]), flush=True)
        results["sun%d" % int(elevation)] = entry
    if arguments.json:
        print(json.dumps(results, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
