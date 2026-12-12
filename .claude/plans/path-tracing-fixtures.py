#!/usr/bin/env python3
"""The test scenes path-tracing.md's milestones are accepted on, and the
screenshots and timings each milestone compares.

    path-tracing-fixtures.py install [NAME ...] [--projects DIR]
        Writes every fixture (or the ones named) as a project (project.json, the scene-game
        template's src/, scene.json, its assets and behaviours) into DIR, the
        checkout's ghost-engine-workspace/projects by default. Write
        a fixture only while the editor does not have it open: going Home
        writes back the scene the editor holds (CLAUDE.md).

    path-tracing-fixtures.py shoot OUT [NAME ...]
        For every fixture (or the projects named, by directory name), against
        this checkout's running editor: open it, trust and build its code,
        and keep OUT/<name>-game.png and OUT/<name>-scene.png (the second of
        two frames each), OUT/<name>-state.json (get_state) and
        OUT/<name>-render.json (measure_render over 2 s in the Game view).

A worktree starts with no projects, so `install` is what gives it these.
Fixtures and screenshots live under the checkout's untracked
ghost-engine-workspace/; this script is the part that is kept.

Pure Python, like pixels-debug.py: no PIL, no numpy.
"""
import argparse
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCE = os.path.join(ROOT, "ghost-engine-source")
TEMPLATE = os.path.join(SOURCE, "templates", "scene-game")
DEFAULT_PROJECTS = os.path.join(ROOT, "ghost-engine-workspace", "projects")

# The default sun (SceneSpec.h EnvironmentSpec), a direction pointing at it.
SUN = (0.4, 1.0, 0.6)


# ----------------------------------------------------------------- the maths

def normalize(vector):
    length = math.sqrt(sum(component * component for component in vector))
    return tuple(component / length for component in vector)


def multiply(first, second):
    """Quaternions as (x, y, z, w)."""
    ax, ay, az, aw = first
    bx, by, bz, bw = second
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def look_rotation(eye, target):
    """The rotation of a camera at `eye` looking at `target`, down its own -Z:
    a turn about Y, then a tilt about X, as the race fixture's camera does."""
    dx, dy, dz = (target[0] - eye[0], target[1] - eye[1], target[2] - eye[2])
    heading = math.atan2(-dx, -dz)
    pitch = math.atan2(dy, math.sqrt(dx * dx + dz * dz))
    turn = (0.0, math.sin(heading / 2), 0.0, math.cos(heading / 2))
    tilt = (math.sin(pitch / 2), 0.0, 0.0, math.cos(pitch / 2))
    return multiply(turn, tilt)


def rotation_between(start, end):
    """The shortest rotation taking direction `start` to direction `end`."""
    start, end = normalize(start), normalize(end)
    axis = (start[1] * end[2] - start[2] * end[1],
            start[2] * end[0] - start[0] * end[2],
            start[0] * end[1] - start[1] * end[0])
    angle = math.acos(max(-1.0, min(1.0, sum(a * b for a, b in zip(start, end)))))
    axis = normalize(axis)
    half = math.sin(angle / 2)
    return (axis[0] * half, axis[1] * half, axis[2] * half, math.cos(angle / 2))


# ------------------------------------------------------------ the components

def transform(position, scale, rotation=None):
    component = {"type": "Transform", "x": position[0], "y": position[1], "z": position[2],
                 "scaleX": scale[0], "scaleY": scale[1], "scaleZ": scale[2]}
    if rotation is not None:
        component["rotation"] = {"x": rotation[0], "y": rotation[1], "z": rotation[2], "w": rotation[3]}
    return component


def mesh(name, color, **fields):
    component = {"type": "MeshRenderer", "mesh": name, "color": color}
    component.update(fields)
    return component


def box(name, position, scale, color, rotation=None, collider=True, **fields):
    components = [transform(position, scale, rotation), mesh("cube.obj", color, **fields)]
    if collider:
        components.append({"type": "Collider", "shape": "box"})
    return {"name": name, "components": components}


def sphere(name, position, scale, color, **fields):
    return {"name": name, "components": [transform(position, scale), mesh("sphere.obj", color, **fields)]}


def camera(eye, target, fieldOfView=50.0):
    return {"name": "Main Camera",
            "components": [transform(eye, (1.0, 1.0, 1.0), look_rotation(eye, target)),
                           {"type": "Camera", "fieldOfView": fieldOfView}]}


def ground(color, halfSize=10.0):
    """A floor whose top is at y = 0, as the Architect's GROUND rule makes one."""
    return box("Ground", (0.0, -0.1, 0.0), (halfSize, 0.1, halfSize), color)


def scene(entities, environment=None):
    described = {"version": 2, "entities": entities}
    if environment:
        described["environment"] = environment
    return described


# ---------------------------------------------------------------- the files

def checker_png(size=256, cells=4, first=(224, 192, 128), second=(64, 80, 96)):
    """A low-frequency checkerboard: four cells a side, so each cell is big on
    screen and a texel is compared where it is magnified, not minified."""
    rows = bytearray()
    cell = size // cells
    for y in range(size):
        rows.append(0)
        for x in range(size):
            color = first if ((x // cell) + (y // cell)) % 2 == 0 else second
            rows.extend(color)

    def chunk(kind, data):
        payload = kind + data
        return struct.pack(">I", len(data)) + payload + struct.pack(">I", zlib.crc32(payload) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
            + chunk(b"IEND", b""))


MOVER_BEHAVIOUR = """// Slides its entity along +x at a constant speed and wraps it back to the
// start, so a frame of a moving object can be checked for the trail it leaves
// (path-tracing.md M4). Written by .claude/plans/path-tracing-fixtures.py.
#include "Behaviour/GhostBehaviour.h"

namespace Mover
{

struct Behaviour : ghost::Behaviour
{
    float speed = 8.0f;
    float start = -6.0f;
    float end = 6.0f;

    void Update(ghost::Entity& entity, float deltaTime) override
    {
        entity.transform.x += speed * deltaTime;
        if (entity.transform.x > end)
        {
            entity.transform.x = start;
        }
    }
};
}

GHOST_BEHAVIOUR_AS(Mover, Mover::Behaviour)
"""


# -------------------------------------------------------------- the fixtures

def fixture_white():
    """A matte white cube with its top face turned to the default sun (raster
    reads 247 there at exposure 1: the tone curve rolls 1.0 off), a black cube
    that glows #404040 (64 at emissiveIntensity 1, 125 at 4), a plane scaled
    to nothing on one axis, and a sky colour."""
    return scene([
        camera((0.5, 4.0, 7.0), (0.5, 0.8, 0.0)),
        ground("#808080"),
        box("White Cube", (0.0, 1.0, 0.0), (0.8, 0.8, 0.8), "#FFFFFF",
            rotation=rotation_between((0.0, 1.0, 0.0), SUN)),
        box("Glow Cube", (2.2, 0.6, 0.5), (0.6, 0.6, 0.6), "#000000", emissive="#404040"),
        box("Flat Mat", (-2.2, 0.002, 1.0), (0.8, 0.0, 0.8), "#C04040", collider=False),
    ], {"skyColor": "#87CEEB"})


def fixture_room():
    """A white floor beside a sunlit red wall (light bounced off the wall onto
    the floor next to it), and a grey box whose shaded sides meet the floor (the
    corner the sky cannot fully reach), seen from the shaded side."""
    return scene([
        camera((0.0, 3.0, -6.0), (-0.5, 0.5, 0.5)),
        ground("#E0E0E0", 8.0),
        box("Red Wall", (-2.1, 1.5, 0.0), (0.1, 1.5, 3.0), "#C02020"),
        box("Grey Box", (1.0, 0.5, 0.5), (0.5, 0.5, 0.5), "#A0A0A0"),
    ])


def fixture_lamp():
    """A closed room the camera stands inside, lit by nothing but a glowing
    sphere of emissiveIntensity 20: the sun cannot get in, so raster shows the
    fill alone and the lamp at its colour's full brightness, its hue kept; a
    path tracer lights the walls with it."""
    wall = "#D0D0D0"
    return scene([
        camera((0.0, 1.6, 1.8), (0.0, 1.0, -2.0), 70.0),
        box("Floor", (0.0, -0.1, 0.0), (2.2, 0.1, 2.2), "#B0B0B0"),
        box("Ceiling", (0.0, 3.1, 0.0), (2.2, 0.1, 2.2), wall),
        box("Wall East", (2.1, 1.5, 0.0), (0.1, 1.6, 2.2), wall),
        box("Wall West", (-2.1, 1.5, 0.0), (0.1, 1.6, 2.2), wall),
        box("Wall North", (0.0, 1.5, -2.1), (2.2, 1.6, 0.1), wall),
        box("Wall South", (0.0, 1.5, 2.1), (2.2, 1.6, 0.1), wall),
        sphere("Lamp", (0.0, 1.5, 0.0), (0.25, 0.25, 0.25), "#FFFFFF", emissive="#FFE0A0", emissiveIntensity=20.0),
    ])


def fixture_texture():
    """One picture laid three ways: once, repeated three times, and repeated
    with its repeats hidden."""
    return scene([
        camera((0.0, 2.6, 6.0), (0.0, 0.8, 0.0)),
        ground("#808080"),
        box("Plain", (-2.0, 0.8, 0.0), (0.8, 0.8, 0.8), "#FFFFFF", texture="checker.png"),
        box("Tiled", (0.0, 0.8, 0.0), (0.8, 0.8, 0.8), "#FFFFFF", texture="checker.png",
            tilingX=3.0, tilingY=3.0),
        box("Stochastic", (2.0, 0.8, 0.0), (0.8, 0.8, 0.8), "#FFFFFF", texture="checker.png",
            tilingX=3.0, tilingY=3.0, stochastic=True),
    ])


def fixture_glass():
    """A see-through pane over a floor (raster: one layer, and no shadow), an
    opaque post and a sprite behind it."""
    return scene([
        camera((0.0, 1.4, 4.0), (0.0, 0.9, 0.0)),
        ground("#E0E0E0"),
        box("Pane", (0.0, 1.0, 0.0), (1.2, 0.8, 0.05), "#4080FF", collider=False, opacity=0.5),
        box("Post", (0.0, 0.6, -1.0), (0.3, 0.6, 0.3), "#FFB020"),
        {"name": "Tag", "components": [transform((0.6, 1.2, -0.6), (0.25, 0.25, 0.25)),
                                       {"type": "SpriteRenderer", "sprite": "square", "color": "#20C040"}]},
    ])


def fixture_mover():
    """A light cube that a behaviour slides at 8 m/s across a dark wall, during
    Play."""
    return scene([
        camera((0.0, 2.5, 7.0), (0.0, 0.8, -0.5)),
        ground("#808080", 12.0),
        box("Backdrop", (0.0, 1.5, -2.0), (8.0, 1.5, 0.1), "#202020"),
        {"name": "Mover", "components": [transform((-6.0, 0.5, 0.0), (0.5, 0.5, 0.5)),
                                         mesh("cube.obj", "#F0F0F0"),
                                         {"type": "Behaviour", "name": "Mover"}]},
    ])


def fixture_far():
    """Posts down a long floor, out to 35 m, with the camera facing the default
    sun so every shadow falls towards it, in front of its post: raster's sun
    shadow covers 12 m around a point 11 m ahead of the camera and stops, a
    traced one does not."""
    posts = []
    for row, depth in enumerate((5.0, 15.0, 25.0, 35.0)):
        for side in (-1.5, 1.5):
            posts.append(box("Post %d%s" % (row, "L" if side < 0 else "R"), (side, 1.5, depth), (0.5, 1.5, 0.5),
                             "#C0C0C0"))
    return scene([camera((0.0, 4.0, -12.0), (0.0, 0.0, 20.0)), ground("#808080", 45.0)] + posts)


FIXTURES = {
    "pt-white": (fixture_white, {}, {}),
    "pt-room": (fixture_room, {}, {}),
    "pt-lamp": (fixture_lamp, {}, {}),
    "pt-texture": (fixture_texture, {"checker.png": checker_png()}, {}),
    "pt-glass": (fixture_glass, {}, {}),
    "pt-mover": (fixture_mover, {}, {"Mover.cpp": MOVER_BEHAVIOUR}),
    "pt-far": (fixture_far, {}, {}),
}


def install(projectsDirectory, names):
    unknown = [name for name in names if name not in FIXTURES]
    if unknown:
        print("no fixture is called", ", ".join(unknown) + "; the fixtures are", ", ".join(sorted(FIXTURES)),
              file=sys.stderr)
        return 2
    os.makedirs(projectsDirectory, exist_ok=True)
    for name, (build, assets, behaviours) in FIXTURES.items():
        if names and name not in names:
            continue
        directory = os.path.join(projectsDirectory, name)
        os.makedirs(directory, exist_ok=True)
        with open(os.path.join(directory, "project.json"), "w") as manifest:
            json.dump({"id": name, "module": "game", "title": name}, manifest, indent=2)
            manifest.write("\n")
        source = os.path.join(directory, "src")
        if not os.path.isdir(source):
            shutil.copytree(os.path.join(TEMPLATE, "src"), source)
        for fileName, text in behaviours.items():
            with open(os.path.join(source, "behaviours", fileName), "w") as behaviour:
                behaviour.write(text)
        if assets:
            os.makedirs(os.path.join(directory, "assets"), exist_ok=True)
            for fileName, data in assets.items():
                # A name may be in a folder of the assets.
                os.makedirs(os.path.dirname(os.path.join(directory, "assets", fileName)), exist_ok=True)
                with open(os.path.join(directory, "assets", fileName), "wb") as asset:
                    asset.write(data)
        with open(os.path.join(directory, "scene.json"), "w") as sceneFile:
            json.dump(build(), sceneFile, indent=2)
            sceneFile.write("\n")
        print("wrote", directory)
    return 0


# ------------------------------------------------------------------ shooting

def command(name, arguments=None):
    """Runs one editor command through command-debug.sh; its JSON answer."""
    argv = [os.path.join(SOURCE, "command-debug.sh"), name]
    if arguments is not None:
        argv.append(json.dumps(arguments))
    completed = subprocess.run(argv, cwd=ROOT, capture_output=True, text=True)
    try:
        return json.loads(completed.stdout)
    except ValueError:
        return {"ok": False, "message": completed.stdout + completed.stderr}


def screenshot(path):
    subprocess.run([os.path.join(SOURCE, "screenshot-debug.sh"), path], cwd=ROOT, capture_output=True)


def shoot(outDirectory, names, projectsDirectory):
    os.makedirs(outDirectory, exist_ok=True)
    os.environ.setdefault("GHOST_AGENT", "path-tracing")
    for name in names:
        opened = command("open_project", {"path": os.path.join(projectsDirectory, name)})
        if opened.get("data", {}).get("trustPending"):
            opened = command("trust_code")
        if not opened.get("ok"):
            print(name, "did not open:", opened.get("message"))
            continue
        for view in ("game", "scene"):
            command("set_view", {"view": view})
            warm = os.path.join(outDirectory, name + "-" + view + "-warm.png")
            screenshot(warm)
            screenshot(os.path.join(outDirectory, name + "-" + view + ".png"))
            os.remove(warm)
        command("set_view", {"view": "game"})
        measured = command("measure_render", {"seconds": 2})
        with open(os.path.join(outDirectory, name + "-render.json"), "w") as renderFile:
            json.dump(measured, renderFile, indent=2)
        with open(os.path.join(outDirectory, name + "-state.json"), "w") as stateFile:
            json.dump(command("get_state"), stateFile, indent=2)
        command("go_home")
        data = measured.get("data", {})
        gpu = (data.get("gpuMs") or {}).get("median")
        frame = (data.get("frameMs") or {}).get("median")
        print(name, "GPU median", gpu, "ms, frame median", frame, "ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    installCommand = commands.add_parser("install", help="write the fixtures as projects")
    installCommand.add_argument("names", nargs="*")
    installCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    shootCommand = commands.add_parser("shoot", help="screenshot and time projects in the running editor")
    shootCommand.add_argument("out")
    shootCommand.add_argument("names", nargs="*")
    shootCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    arguments = parser.parse_args()

    if arguments.command == "install":
        return install(arguments.projects, arguments.names)
    else:
        shoot(arguments.out, arguments.names or list(FIXTURES), arguments.projects)
    return 0


if __name__ == "__main__":
    sys.exit(main())
