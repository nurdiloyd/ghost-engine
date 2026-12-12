#!/usr/bin/env python3
"""The test scenes photoreal.md's milestones are measured on, and the runs that
measure them: on this Mac, and on the M4 the user runs them on (D8).

    photoreal-measure.py install [NAME ...] [--projects DIR]
        Writes every scene (or the ones named) as a project into DIR, the
        checkout's ghost-engine-workspace/projects by default. Write
        a scene only while the editor does not have it open.

    photoreal-measure.py measure OUT.json [NAME ...] [--seconds S]
        Against this checkout's running Debug editor: for every scene, its
        frame times in Play at the controller's own choice and at six pinned
        qualities (measure_render over S seconds, 8 by default, and the
        tracer's stage times), then the probe (set_path_tracing_debug: rays of
        three kinds, and the denoisers from 1/2 and 1/3 of the target), with
        what machine it ran on. One JSON, to hand back.

    photoreal-measure.py reference OUT [NAME ...] [--samples N]
        For every scene, OUT/<name>-reference.png, a still picture of N samples
        (4096 by default) at 3 bounces, OUT/<name>-realtime.png, a frame of
        Play at the controller's own quality, and OUT/<name>-compare.json, how
        far the second is from the first (pixels-debug.py compare).

    photoreal-measure.py levers OUT [NAME ...] [--samples N] [--references DIR]
        For every scene, Play at 1/3 and at 1/2 of the target, 2 bounces,
        with photoreal.md M4's frame off (set_path_tracing_debug's
        screenDetail, mirrorImages and specularApart false: the frame as it
        was before M4) and on, each against the scene's reference (taken from
        DIR, OUT/<name>-reference.png otherwise, rendered when missing): its
        relMSE, its detail kept and its median frame time, into
        OUT/levers.json, and each frame as a PNG beside it.

The scenes measured, referenced and compared are MEASURED, unless named:
the four of M0, the materials, the glass and, when its model was
downloaded, MetalRoughSpheres. The others are fixtures for checks of their
own (the furnaces, the glTF files, the sky and the penumbra).

Nothing in a scene has a Collider it does not need: the physics tests every
pair of bodies each step (CLAUDE.md), and 900 buildings with one made the rest
of the frame 64 ms. Every scene is path traced, and has a "Pacer" under its floor that a behaviour
slides during Play: nothing on screen moves, so a frame of Play is the
real-time picture of a still view, which the still reference is a converged
picture of. The window is sized so the Game view's target is 2560x1440 pixels
where the display can hold it; every result says the target it had.

Pure Python, as pixels-debug.py is. Run it with the editor up
(ghost-engine-source/run-debug.sh) and on Home.
"""
import argparse
import importlib.util
import json
import math
import os
import platform
import random
import subprocess
import struct
import sys
import time
import urllib.error
import urllib.request
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCE = os.path.join(ROOT, "ghost-engine-source")
DEFAULT_PROJECTS = os.path.join(ROOT, "ghost-engine-workspace", "projects")
AGENT = os.environ.get("GHOST_AGENT", "photoreal-measure")
TARGET = (2560, 1440)


def load(name, fileName):
    spec = importlib.util.spec_from_file_location(name, fileName)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fixtures = load("fixtures", os.path.join(ROOT, ".claude", "plans", "path-tracing-fixtures.py"))
pixels = load("pixels", os.path.join(SOURCE, "pixels-debug.py"))
box, sphere, camera, transform, mesh, scene = (fixtures.box, fixtures.sphere, fixtures.camera, fixtures.transform,
                                               fixtures.mesh, fixtures.scene)


# ----------------------------------------------------------------- the scenes

def pacer():
    """What keeps Play's frames real-time without moving anything on screen: a
    box under the floor that the Mover behaviour slides and wraps."""
    return {"name": "Pacer", "components": [transform((-6.0, -20.0, 0.0), (0.5, 0.5, 0.5)),
                                            mesh("cube.obj", "#808080"),
                                            {"type": "Behaviour", "name": "Mover"}]}


def traced(environment=None):
    described = {"lighting": "pathTraced"}
    described.update(environment or {})
    return described


def scene_interior():
    """A room lit by the sun through one window and by the sky beyond it, with
    a table, a sofa, shelves, glossy balls and a rug: light bounced off a
    sunlit floor patch is most of what lights it."""
    wall = "#E6E1D8"
    entities = [
        camera((0.0, 1.6, 2.6), (0.0, 1.1, -3.0), 65.0),
        box("Floor", (0.0, -0.1, 0.0), (4.2, 0.1, 3.2), "#8A6A4A", roughness=0.6),
        box("Ceiling", (0.0, 3.1, 0.0), (4.2, 0.1, 3.2), "#F2F2F0"),
        box("Wall East", (4.1, 1.5, 0.0), (0.1, 1.6, 3.2), wall),
        box("Wall West", (-4.1, 1.5, 0.0), (0.1, 1.6, 3.2), wall),
        box("Wall South", (0.0, 1.5, 3.1), (4.2, 1.6, 0.1), wall),
        # The north wall around a window 2.4 m wide and 1.4 m high, its sill at 0.8 m.
        box("Wall North Left", (-2.6, 1.5, -3.1), (1.4, 1.6, 0.1), wall),
        box("Wall North Right", (2.6, 1.5, -3.1), (1.4, 1.6, 0.1), wall),
        box("Wall North Below", (0.0, 0.4, -3.1), (1.2, 0.4, 0.1), wall),
        box("Wall North Above", (0.0, 2.6, -3.1), (1.2, 0.5, 0.1), wall),
        box("Table Top", (0.6, 0.76, -1.2), (0.8, 0.03, 0.45), "#6B4A2E", roughness=0.35),
        box("Sofa", (-2.6, 0.4, 0.6), (0.5, 0.4, 1.2), "#4A5E7A"),
        box("Sofa Back", (-3.0, 0.8, 0.6), (0.12, 0.4, 1.2), "#4A5E7A"),
        box("Shelf", (3.6, 1.0, 0.8), (0.3, 1.0, 0.8), "#D8D2C4"),
        box("Rug", (-0.4, 0.005, 0.4), (1.4, 0.005, 1.0), "#FFFFFF", texture="checker.png", tilingX=4.0,
            tilingY=3.0),
        sphere("Ball Glossy", (0.3, 0.98, -1.2), (0.2, 0.2, 0.2), "#C03028", roughness=0.15),
        sphere("Ball Matte", (1.0, 0.93, -1.1), (0.15, 0.15, 0.15), "#E8E8E8"),
    ]
    for leg, (x, z) in enumerate(((-0.15, -0.8), (1.35, -0.8), (-0.15, -1.6), (1.35, -1.6))):
        entities.append(box("Table Leg %d" % leg, (x, 0.37, z), (0.03, 0.37, 0.03), "#6B4A2E"))
    entities.append(pacer())
    return scene(entities, traced({"sunDirection": {"x": 0.25, "y": 0.55, "z": -0.8}, "skyColor": "#9CC4E8"}))


def scene_blocks():
    """A grid of 900 buildings of 6 to 60 m along 12 m streets at four in the
    afternoon, seen from 25 m above an avenue, down its length: long shadows,
    a deep view."""
    generator = random.Random(20261022)
    palette = ["#B8AFA4", "#9C8B7A", "#C9C2B6", "#8E8A86", "#A65E46", "#D6CFC2", "#7F7368"]
    # Buildings stand on 28 m centres from 8 m, at most 8 m from their centre,
    # so x = 22 is the middle of the first avenue.
    entities = [camera((22.0, 25.0, -12.0), (22.0, 4.0, 320.0), 55.0),
                box("Ground", (90.0, -0.1, 90.0), (200.0, 0.1, 200.0), "#5E5E5C")]
    pitch = 28.0
    for row in range(30):
        for column in range(30):
            width = generator.uniform(6.0, 8.0)
            depth = generator.uniform(6.0, 8.0)
            height = generator.choice((6.0, 9.0, 12.0, 18.0, 24.0, 36.0, 60.0)) * generator.uniform(0.8, 1.0)
            entities.append(box("Building %d" % (row * 30 + column),
                                (column * pitch + 8.0, height * 0.5, row * pitch + 8.0),
                                (width, height * 0.5, depth), generator.choice(palette), collider=False))
    entities.append(pacer())
    return scene(entities, traced({"sunDirection": {"x": -0.75, "y": 0.35, "z": 0.55}, "skyColor": "#A8C8E8"}))


def scene_table():
    """A table of glossy balls, a glass pane and a small lamp before a wall:
    highlights, a reflection's blur and see-through at close range."""
    entities = [
        camera((0.0, 1.25, 1.7), (0.0, 0.85, 0.0), 45.0),
        box("Floor", (0.0, -0.1, 0.0), (6.0, 0.1, 6.0), "#3A3632"),
        box("Wall", (0.0, 1.5, -1.2), (3.0, 1.6, 0.1), "#BFB8AE"),
        box("Table", (0.0, 0.7, 0.0), (1.0, 0.04, 0.6), "#2E2A26", roughness=0.25),
        sphere("Mirror Ball", (-0.5, 0.86, 0.0), (0.12, 0.12, 0.12), "#E0E0E0", roughness=0.05),
        sphere("Gold Ball", (-0.15, 0.84, 0.15), (0.1, 0.1, 0.1), "#D4AF37", roughness=0.3),
        sphere("Red Ball", (0.2, 0.83, -0.1), (0.09, 0.09, 0.09), "#B02020", roughness=0.6),
        box("Pane", (0.5, 0.92, 0.05), (0.18, 0.18, 0.01), "#B8D8FF", collider=False, opacity=0.3),
        box("Lamp", (0.75, 0.79, -0.25), (0.05, 0.05, 0.05), "#FFFFFF", emissive="#FFD8A0", emissiveIntensity=8.0),
        pacer(),
    ]
    return scene(entities, traced({"sunDirection": {"x": 0.5, "y": 0.8, "z": 0.4}}))


def scene_night():
    """A street at night, lit by 30 warm lamps on poles and a dark sky:
    many lights, each a small one, and no sun."""
    generator = random.Random(1022)
    entities = [camera((0.0, 2.0, -4.0), (0.0, 2.5, 60.0), 60.0),
                box("Road", (0.0, -0.1, 50.0), (40.0, 0.1, 80.0), "#2A2A2C", roughness=0.7)]
    for index in range(20):
        for side in (-1.0, 1.0):
            height = generator.uniform(8.0, 20.0)
            entities.append(box("Building %d%s" % (index, "L" if side < 0 else "R"),
                                (side * 14.0, height * 0.5, index * 8.0 + 4.0),
                                (5.0, height * 0.5, 3.6), generator.choice(("#6E665E", "#5A5650", "#7A7068")),
                                collider=False))
    for index in range(15):
        for side in (-1.0, 1.0):
            z = index * 10.0 + 2.0
            entities.append(box("Pole %d%s" % (index, "L" if side < 0 else "R"), (side * 6.0, 2.5, z),
                                (0.06, 2.5, 0.06), "#303030", collider=False))
            entities.append(sphere("Lamp %d%s" % (index, "L" if side < 0 else "R"), (side * 6.0, 5.1, z),
                                   (0.18, 0.18, 0.18), "#FFFFFF", emissive="#FFC080", emissiveIntensity=30.0))
    entities.append(pacer())
    return scene(entities, traced({"sunIntensity": 0.0, "ambientColor": "#0A0E18", "skyColor": "#05070C"}))


def scene_sky():
    """Open ground under a physical sky (photoreal.md M2a), the sun 30 degrees
    up and behind the camera's left, at a sunny day's EV100 of 15: a white
    ball, grey and red blocks, and the horizon, to look at the sky, its light
    and its exposure."""
    elevation = math.radians(30.0)
    entities = [
        camera((0.0, 1.7, 8.0), (0.0, 2.2, -20.0), 60.0),
        box("Ground", (0.0, -0.1, 0.0), (200.0, 0.1, 200.0), "#7A7468"),
        sphere("White Ball", (-1.5, 1.0, 0.0), (1.0, 1.0, 1.0), "#E8E8E8"),
        box("Grey Block", (2.5, 1.5, -2.0), (1.5, 1.5, 1.5), "#8C8C8C"),
        box("Red Block", (6.0, 0.75, 1.5), (0.75, 0.75, 0.75), "#A83A2A"),
        box("Far Wall", (-8.0, 4.0, -30.0), (6.0, 4.0, 1.0), "#B8AFA4"),
        pacer(),
    ]
    return scene(entities, traced({"sunDirection": {"x": -0.6 * math.cos(elevation), "y": math.sin(elevation),
                                                    "z": 0.8 * math.cos(elevation)},
                                   "sky": {"model": "physical"}, "camera": {"ev100": 15.0}}))


def scene_sunset():
    """The same ground with the sun four degrees up straight ahead, at EV100
    12: the sun's disk, the reddened light and sky of a sunset, long shadows
    toward the camera (photoreal.md M2a)."""
    elevation = math.radians(4.0)
    described = scene_sky()
    described["environment"]["sunDirection"] = {"x": 0.03 * math.cos(elevation), "y": math.sin(elevation),
                                                "z": -math.cos(elevation)}
    described["environment"]["camera"] = {"ev100": 12.0}
    return described


def scene_haze(haze=20.0):
    """Two buildings 500 m away under a physical sky (photoreal.md M6a), to
    hold the aerial perspective to the model: a black one, whose light is
    only what the air scatters in on the way, and a white one, which shows
    the share of its own light that gets through; the sun 30 degrees up
    behind the camera, a hazy day's air (haze 20: 21 km of visibility)."""
    elevation = math.radians(30.0)
    entities = [
        camera((0.0, 1.7, 0.0), (0.0, 30.0, -500.0), 15.0),
        box("Black Building", (-30.0, 40.0, -510.0), (20.0, 40.0, 10.0), "#000000", collider=False),
        box("White Building", (30.0, 40.0, -510.0), (20.0, 40.0, 10.0), "#FFFFFF", collider=False),
        pacer(),
    ]
    return scene(entities, traced({"sunDirection": {"x": 0.3 * math.cos(elevation), "y": math.sin(elevation),
                                                    "z": 0.954 * math.cos(elevation)},
                                   "sky": {"model": "physical", "haze": haze}, "camera": {"ev100": 12.0}}))


PAN_BEHAVIOUR = """// Slides its entity along +x at a constant speed, from far left to far right,
// and back to the start after: a camera that pans, so a frame made between two
// of a game's can be checked for where it put what passes (photoreal.md M7b).
// Written by .claude/plans/photoreal-measure.py.
#include "Behaviour/GhostBehaviour.h"

namespace Pan
{

struct Behaviour : ghost::Behaviour
{
    float speed = 3.0f;
    float start = -60.0f;
    float end = 60.0f;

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

GHOST_BEHAVIOUR_AS(Pan, Pan::Behaviour)
"""


def scene_pan():
    """A camera panning along a row of black and white posts at 3 m/s, its
    scene asking for frame interpolation (photoreal.md M7b): each post's edges
    are where a frame made between two of the game's must put them, halfway."""
    eye = (-60.0, 2.0, 10.0)
    entities = [
        camera(eye, (eye[0], 2.0, 0.0), 50.0),
        box("Ground", (0.0, -0.1, -5.0), (80.0, 0.1, 20.0), "#5A6A50", collider=False),
    ]
    entities[0]["components"].append({"type": "Behaviour", "name": "Pan"})
    for index in range(70):
        x = -70.0 + index * 2.0
        entities.append(box("Post %d" % index, (x, 2.5, 0.0), (0.4, 2.5, 0.4),
                            "#F0F0F0" if index % 2 == 0 else "#202020", collider=False))
    return scene(entities, {"sunDirection": {"x": 0.3, "y": 0.8, "z": 0.5},
                            "camera": {"frameInterpolation": True}})


def scene_penumbra():
    """A shadow's penumbra to measure (photoreal.md M2c): a sun of 5 degrees
    across, 45 degrees up toward +x, a wall 4 m high and thin along x, and the
    camera 20 m straight above where its top edge's shadow falls (x = -4 m),
    looking down with a 30-degree lens. The penumbra there is 2 * d * tan(2.5)
    across the light, d = 4 / sin(45) m from the edge: 0.494 m, 0.699 m on the
    ground."""
    entities = [
        camera((-4.0, 20.0, 0.001), (-4.0, 0.0, 0.0), 30.0),
        box("Ground", (0.0, -0.1, 0.0), (60.0, 0.1, 60.0), "#D8D8D8"),
        box("Wall", (0.0, 2.0, 0.0), (0.05, 2.0, 8.0), "#808080"),
        pacer(),
    ]
    elevation = math.radians(45.0)
    return scene(entities, traced({"sunDirection": {"x": math.cos(elevation), "y": math.sin(elevation), "z": 0.0},
                                   "sky": {"model": "physical"}, "sunAngularDiameter": 5.0,
                                   "camera": {"ev100": 15.0}}))


def scene_furnace():
    """A white furnace (photoreal.md M3a): no sun, no floor, a uniform sky of
    the fill's light all round, and five white metal balls from roughness 0
    to 1 beside a white matte one. Every ball then returns exactly the light
    it is given, so each reads as the matte one does; a lobe that loses its
    multiple scattering reads darker the rougher it is (to 31 % at 1)."""
    entities = [camera((0.0, 0.0, 9.0), (0.0, 0.0, 0.0), 40.0),
                sphere("Matte", (-5.0, 0.0, 0.0), (0.6, 0.6, 0.6), "#FFFFFF")]
    for index in range(5):
        roughness = index / 4.0
        entities.append(sphere("Metal %.2f" % roughness, (-2.5 + 2.0 * index, 0.0, 0.0), (0.6, 0.6, 0.6),
                               "#FFFFFF", metallic=1.0, roughness=roughness))
    entities.append(pacer())
    return scene(entities, traced({"sunIntensity": 0.0, "ambientColor": "#808080", "skyColor": "#808080"}))


def png_rgb(size, texel):
    """A size-by-size RGB PNG, texel(u, v) giving each pixel's bytes, v up
    the image as a mesh's UV is once the loader has flipped it."""
    rows = bytearray()
    for row in range(size):
        rows.append(0)
        for column in range(size):
            rows.extend(texel((column + 0.5) / size, 1.0 - (row + 0.5) / size))

    def chunk(kind, data):
        payload = kind + data
        return struct.pack(">I", len(data)) + payload + struct.pack(">I", zlib.crc32(payload) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
            + chunk(b"IEND", b""))


def domes_normal_png(size=256, cells=4):
    """A tangent-space normal map of a grid of round domes, glTF's way up (+Y
    is up the image): each dome's side that faces +u leans its normal to +u."""
    def texel(u, v):
        x = (u * cells) % 1.0 - 0.5
        y = (v * cells) % 1.0 - 0.5
        radius = 0.4
        distanceSquared = x * x + y * y
        normal = (0.0, 0.0, 1.0)
        if distanceSquared < radius * radius:
            height = math.sqrt(radius * radius - distanceSquared)
            # A hemisphere's normal is its point over its radius; flattened
            # by half so the bumps read as stone, not as balls.
            normal = (x / radius * 0.5, y / radius * 0.5, height / radius)
        length = math.sqrt(sum(component * component for component in normal))
        return bytes(int(round((component / length * 0.5 + 0.5) * 255)) for component in normal)
    return png_rgb(size, texel)


def stripes_metallic_roughness_png(size=256):
    """A glTF metallic-roughness map: four stripes across u, each metal or not
    (blue) at a roughness of its own (green)."""
    def texel(u, v):
        stripe = min(int(u * 4.0), 3)
        roughness = (0.1, 0.1, 0.8, 0.8)[stripe]
        metallic = (1.0, 0.0, 1.0, 0.0)[stripe]
        return bytes((0, int(round(roughness * 255)), int(round(metallic * 255))))
    return png_rgb(size, texel)


def scene_materials():
    """The material model under a physical sky (photoreal.md M3a): rows of
    balls from roughness 0.05 to 1, silver and gold metal and red plastic, a
    block whose normal map raises domes on it, and one whose metallic-
    roughness map stripes it with metal and paint, glossy and rough."""
    elevation = math.radians(35.0)
    entities = [camera((0.0, 2.2, 8.5), (0.0, 1.3, 0.0), 45.0),
                box("Ground", (0.0, -0.1, 0.0), (40.0, 0.1, 40.0), "#6E6A64", collider=False)]
    rows = (("Silver", "#F2F2F2", 1.0, 2.4), ("Gold", "#FFD27A", 1.0, 1.5), ("Plastic", "#B02020", 0.0, 0.6))
    for label, color, metallic, height in rows:
        for index, roughness in enumerate((0.05, 0.25, 0.5, 0.75, 1.0)):
            entities.append(sphere("%s %.2f" % (label, roughness), (-2.0 + index * 1.0, height, 0.0),
                                   (0.4, 0.4, 0.4), color, metallic=metallic, roughness=roughness))
    entities.append(box("Domes", (-3.8, 1.0, 0.5), (0.9, 0.9, 0.9), "#B8B0A4", collider=False,
                        normalMap="domes-normal.png", roughness=0.6))
    entities.append(box("Stripes", (3.8, 1.0, 0.5), (0.9, 0.9, 0.9), "#C89060", collider=False,
                        metallic=1.0, metallicRoughnessMap="stripes-mr.png"))
    entities.append(pacer())
    return scene(entities, traced({"sunDirection": {"x": 0.6 * math.cos(elevation), "y": math.sin(elevation),
                                                    "z": 0.8 * math.cos(elevation)},
                                   "sky": {"model": "physical"}, "camera": {"ev100": 15.0}}))


DOWNLOADS = os.path.join(ROOT, "ghost-engine-workspace", "work", "downloads")


def downloaded(relative):
    """A test model the user approved downloading (photoreal.md M3), kept in
    the checkout's workspace and never in the repository; None when it is not
    there, and the scene that wants it is not written."""
    path = os.path.join(DOWNLOADS, relative)
    if not os.path.exists(path):
        return None
    with open(path, "rb") as handle:
        return handle.read()


def scene_spheres():
    """Khronos's MetalRoughSpheres (CC BY 4.0, (c) 2017 Analytical Graphics,
    Inc., Ed Mackey) under a physical sky (photoreal.md M3b): a wall of balls,
    metal one way and rough the other, by its base colour and metallic-
    roughness textures, both embedded in the .glb."""
    elevation = math.radians(40.0)
    entities = [camera((0.0, 2.6, 11.0), (0.0, 2.6, 0.0), 45.0),
                box("Ground", (0.0, -0.1, 0.0), (40.0, 0.1, 40.0), "#6E6A64", collider=False),
                {"name": "Spheres", "components": [transform((0.0, 3.0, 0.0), (1.0, 1.0, 1.0)),
                                                   mesh("MetalRoughSpheres.glb", "#FFFFFF")]},
                pacer()]
    return scene(entities, traced({"sunDirection": {"x": 0.5 * math.cos(elevation), "y": math.sin(elevation),
                                                    "z": 0.85 * math.cos(elevation)},
                                   "sky": {"model": "physical"}, "camera": {"ev100": 15.0}}))


def cube_gltf(material, imageUri=None):
    """A .gltf of a unit cube, its buffer a data URI: with no material (the
    MeshRenderer's is used), or one whose base colour texture is imageUri,
    a file beside it."""
    import base64
    faces = [((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (-1, 0, 0), (0, 1, 0)),
             ((1, 0, 0), (0, 0, -1), (0, 1, 0)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
             ((0, 1, 0), (1, 0, 0), (0, 0, -1)), ((0, -1, 0), (1, 0, 0), (0, 0, 1))]
    positions, normals, uvs, indices = [], [], [], []
    for normal, across, up in faces:
        base = len(positions)
        for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
            positions.append(tuple(normal[k] + (2 * u - 1) * across[k] + (2 * v - 1) * up[k] for k in range(3)))
            normals.append(normal)
            uvs.append((u, 1 - v))
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    blob = b"".join(struct.pack("<3f", *p) for p in positions) + b"".join(struct.pack("<3f", *n) for n in normals)
    blob += b"".join(struct.pack("<2f", *t) for t in uvs) + b"".join(struct.pack("<H", i) for i in indices)
    count = len(positions)
    views = [{"buffer": 0, "byteOffset": 0, "byteLength": 12 * count},
             {"buffer": 0, "byteOffset": 12 * count, "byteLength": 12 * count},
             {"buffer": 0, "byteOffset": 24 * count, "byteLength": 8 * count},
             {"buffer": 0, "byteOffset": 32 * count, "byteLength": 2 * len(indices)}]
    accessors = [{"bufferView": 0, "componentType": 5126, "count": count, "type": "VEC3",
                  "min": [-1, -1, -1], "max": [1, 1, 1]},
                 {"bufferView": 1, "componentType": 5126, "count": count, "type": "VEC3"},
                 {"bufferView": 2, "componentType": 5126, "count": count, "type": "VEC2"},
                 {"bufferView": 3, "componentType": 5123, "count": len(indices), "type": "SCALAR"}]
    primitive = {"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3}
    document = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
                "meshes": [{"primitives": [primitive]}], "accessors": accessors, "bufferViews": views,
                "buffers": [{"byteLength": len(blob),
                             "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode()}]}
    if material:
        primitive["material"] = 0
        pbr = {"baseColorFactor": [1.0, 0.8, 0.6, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.4}
        if imageUri:
            pbr["baseColorTexture"] = {"index": 0}
            document["textures"] = [{"source": 0}]
            document["images"] = [{"uri": imageUri}]
        document["materials"] = [{"pbrMetallicRoughness": pbr}]
    return json.dumps(document).encode()


def scene_gltf_files():
    """Two glTF cubes beside a library cube (photoreal.md M3b): one with no
    material, drawn in its MeshRenderer's red as the library cube is, and one
    whose material's texture is a file beside it (a checkerboard, tinted
    warm by its base colour), in a folder of the assets."""
    entities = [camera((0.0, 2.0, 9.0), (0.0, 1.0, 0.0), 40.0),
                box("Ground", (0.0, -0.1, 0.0), (20.0, 0.1, 20.0), "#808080", collider=False),
                box("Library Cube", (-3.0, 1.0, 0.0), (0.9, 0.9, 0.9), "#C03030", collider=False),
                {"name": "Plain glTF", "components": [transform((0.0, 1.0, 0.0), (0.9, 0.9, 0.9)),
                                                      mesh("plain/cube.gltf", "#C03030")]},
                {"name": "Textured glTF", "components": [transform((3.0, 1.0, 0.0), (0.9, 0.9, 0.9)),
                                                         mesh("textured/cube.gltf", "#FFFFFF")]},
                pacer()]
    return scene(entities, traced({"sunDirection": {"x": 0.4, "y": 0.8, "z": 0.45}}))


def scene_glass_furnace():
    """Glass in a white furnace (photoreal.md M3c): no sun, no floor, a
    uniform sky all round, clear balls of glass at roughness 0, 0.3 and 0.6
    and one of water (an index of 1.33) beside a white matte one. Glass
    absorbs nothing, so a smooth ball returns the sky exactly; a rough one
    loses what one scattering off its microfacets leaves out."""
    entities = [camera((0.0, 0.0, 9.0), (0.0, 0.0, 0.0), 40.0),
                sphere("Matte", (-5.0, 0.0, 0.0), (0.6, 0.6, 0.6), "#FFFFFF")]
    for index, (roughness, ior) in enumerate(((0.0, 1.5), (0.3, 1.5), (0.6, 1.5), (0.0, 1.33))):
        entities.append(sphere("Glass %.1f %.2f" % (roughness, ior), (-2.5 + 2.5 * index, 0.0, 0.0),
                               (0.6, 0.6, 0.6), "#FFFFFF", transmission=1.0, roughness=roughness, ior=ior))
    entities.append(pacer())
    return scene(entities, traced({"sunIntensity": 0.0, "ambientColor": "#808080", "skyColor": "#808080"}))


def scene_glass_objects():
    """Glass on a checkerboard under the physical sky (photoreal.md M3c): a
    clear ball, which turns the board behind it over; a frosted one; a green
    block, whose shadow is green; and a pane, which moves what is behind it
    sideways and bends nothing."""
    elevation = math.radians(40.0)
    entities = [camera((0.0, 2.4, 8.0), (0.0, 0.9, 0.0), 45.0),
                box("Board", (0.0, -0.1, 0.0), (20.0, 0.1, 20.0), "#FFFFFF", collider=False,
                    texture="checker.png", tilingX=20.0, tilingY=20.0),
                sphere("Clear Ball", (-2.4, 0.9, 0.0), (0.9, 0.9, 0.9), "#FFFFFF", transmission=1.0,
                       roughness=0.0),
                sphere("Frosted Ball", (0.0, 0.9, -1.0), (0.9, 0.9, 0.9), "#FFFFFF", transmission=1.0,
                       roughness=0.35),
                box("Green Block", (2.4, 0.7, 0.0), (0.7, 0.7, 0.7), "#60D080", collider=False, transmission=1.0,
                    roughness=0.0),
                box("Pane", (0.4, 0.9, 2.0), (0.9, 0.9, 0.03), "#FFFFFF", collider=False, transmission=1.0,
                    roughness=0.0),
                pacer()]
    return scene(entities, traced({"sunDirection": {"x": 0.55 * math.cos(elevation), "y": math.sin(elevation),
                                                    "z": -0.8 * math.cos(elevation)},
                                   "sky": {"model": "physical"}, "camera": {"ev100": 15.0}}))


def scene_moving_lamp():
    """A lamp that moves (photoreal.md M5b): at night, a lamp 2.5 m up sliding
    along +x at 8 m/s (the Mover behaviour), a post 1.5 m high in front of
    it, and the camera straight above. The post's shadow on the ground, 1.75 m
    from the lamp's line, is at -0.75 times the lamp's x: a frame's lag in the
    glows' reservoirs would leave it 0.1 m behind where it is."""
    entities = [camera((0.0, 9.0, 1.7501), (0.0, 0.0, 1.75), 50.0),
                box("Ground", (0.0, -0.1, 0.0), (20.0, 0.1, 20.0), "#FFFFFF", collider=False),
                box("Post", (0.0, 0.75, 1.0), (0.15, 0.75, 0.15), "#808080", collider=False),
                {"name": "Lamp", "components": [transform((-6.0, 2.5, 0.0), (0.15, 0.15, 0.15)),
                                                mesh("sphere.obj", "#FFFFFF", emissive="#FFFFFF",
                                                     emissiveIntensity=200.0),
                                                {"type": "Behaviour", "name": "Mover"}]}]
    return scene(entities, traced({"sunIntensity": 0.0, "ambientColor": "#000000", "skyColor": "#000000"}))


SCENES = {
    "pr-moving-lamp": (scene_moving_lamp, {}),
    "pr-glass-furnace": (scene_glass_furnace, {}),
    "pr-glass-objects": (scene_glass_objects, {"checker.png": fixtures.checker_png()}),
    "pr-gltf-files": (scene_gltf_files, {"plain/cube.gltf": cube_gltf(False),
                                         "textured/cube.gltf": cube_gltf(True, "images/checker%20board.png"),
                                         "textured/images/checker board.png": fixtures.checker_png()}),
    "pr-spheres": (scene_spheres, {"MetalRoughSpheres.glb": downloaded("MetalRoughSpheres/MetalRoughSpheres.glb")}),
    "pr-furnace": (scene_furnace, {}),
    "pr-materials": (scene_materials, {"domes-normal.png": domes_normal_png(),
                                       "stripes-mr.png": stripes_metallic_roughness_png()}),
    "pr-sky": (scene_sky, {}),
    "pr-penumbra": (scene_penumbra, {}),
    "pr-sunset": (scene_sunset, {}),
    "pr-haze": (scene_haze, {}),
    "pr-pan": (scene_pan, {}),
    "pr-haze-clear": (lambda: scene_haze(1.0), {}),
    "pr-interior": (scene_interior, {"checker.png": fixtures.checker_png()}),
    "pr-blocks": (scene_blocks, {}),
    "pr-table": (scene_table, {}),
    "pr-night": (scene_night, {}),
}

# Where each scene's fine detail is, in the 2560x1440 target's pixels: the
# sunlit rug's squares, the far buildings' edges, the lamps down the street,
# the balls and their highlights.
DETAIL_BOXES = {
    "pr-materials": (144, 608, 432, 432),
    "pr-spheres": (800, 400, 960, 640),
    "pr-glass-objects": (1120, 528, 544, 528),
    "pr-interior": (720, 1160, 360, 80),
    "pr-blocks": (1000, 300, 560, 400),
    "pr-night": (1050, 650, 460, 160),
    "pr-table": (650, 650, 1100, 300),
}


MEASURED = ["pr-interior", "pr-blocks", "pr-table", "pr-night", "pr-materials", "pr-glass-objects", "pr-spheres"]


def measured_names():
    """MEASURED, less a scene whose downloaded model is not here."""
    return [name for name in MEASURED if all(content is not None for content in SCENES[name][1].values())]


def install(projectsDirectory, names):
    unknown = [name for name in names if name not in SCENES]
    if unknown:
        print("no scene is called", ", ".join(unknown) + "; the scenes are", ", ".join(sorted(SCENES)),
              file=sys.stderr)
        return 2
    # The fixtures' writer, given these scenes, writes them as it writes its own.
    saved = dict(fixtures.FIXTURES)
    fixtures.FIXTURES.clear()
    for name, (build, assets) in SCENES.items():
        if not names or name in names:
            if any(content is None for content in assets.values()):
                print("not writing", name + ": a test model it uses is not in", DOWNLOADS)
                continue
            behaviours = {"Mover.cpp": fixtures.MOVER_BEHAVIOUR}
            if name == "pr-pan":
                behaviours["Pan.cpp"] = PAN_BEHAVIOUR
            fixtures.FIXTURES[name] = (build, assets, behaviours)
    try:
        return fixtures.install(projectsDirectory, [])
    finally:
        fixtures.FIXTURES.clear()
        fixtures.FIXTURES.update(saved)


# --------------------------------------------------------------- the city

# The city of photoreal.md M6b: a copy of a Cities project (its scene.json is
# its owner's save), filled by path-tracing-city.py with 14 roads and 2,002
# buildings, its roads' asphalt in a material of the game's (Cities' change
# for it is photoreal-city.patch until Cities has it; without it the config's
# "Asphalt" is not read and the roads are their flat colour), under the
# physical sky at 4 pm in June at 41 degrees north, its air ten times as deep
# as the city is wide (its road is 1 m wide, a tenth of a real one).
CITY = "pr-city"
CITY_SOURCE = os.path.join(os.path.dirname(ROOT), "project-engine", "ghost-engine-workspace",
                           "projects", "project-cities")
CITY_CAMERA = ((-96.0, 9.0, -40.0), (20.0, 2.0, 70.0), 55.0)
# Poly Haven's asphalt_02 (CC0), 1k: its colour, OpenGL normal and roughness.
ASPHALT_URL = "https://dl.polyhaven.org/file/ph-assets/Textures/jpg/1k/asphalt_02/asphalt_02_%s_1k.jpg"
ASPHALT_MAPS = ("diff", "nor_gl", "rough")


def city(source, projectsDirectory):
    import shutil
    import subprocess
    if not os.path.isfile(os.path.join(source, "project.json")):
        print("no Cities project at", source, "- name one: photoreal-measure.py city SOURCE", file=sys.stderr)
        return 2
    out = os.path.join(projectsDirectory, CITY)
    if os.path.isdir(out):
        shutil.rmtree(out)
    shutil.copytree(source, out, ignore=shutil.ignore_patterns(".*", "export", "build", "*.dylib", "*.dll",
                                                                "project_log.txt"))
    patch = os.path.join(ROOT, ".claude", "plans", "photoreal-city.patch")
    # patch(1), not git apply: inside a repository git applies paths from its
    # top and skips what lies outside the directory, without a word.
    patched = subprocess.run(["patch", "-p1", "--forward", "--batch", "-i", patch], cwd=out, capture_output=True,
                             text=True)
    if patched.returncode != 0:
        print("  the asphalt's material is not in this Cities (photoreal-city.patch did not apply):",
              (patched.stdout + patched.stderr).strip())
    textures = os.path.join(out, "assets", "textures", "asphalt_02")
    os.makedirs(textures, exist_ok=True)
    for kind in ASPHALT_MAPS:
        target = os.path.join(textures, "asphalt_02_%s_1k.jpg" % kind)
        # One fetched before, by an earlier run or into the source, is used again.
        earlier = [os.path.join(directory, "assets", "textures", "asphalt_02", os.path.basename(target))
                   for directory in (os.path.join(projectsDirectory, "cities-copy"), source)]
        earlier = [path for path in earlier if os.path.isfile(path)]
        if not os.path.isfile(target) and earlier:
            shutil.copyfile(earlier[0], target)
        if not os.path.isfile(target):
            with urllib.request.urlopen(ASPHALT_URL % kind, timeout=120) as response, open(target, "wb") as handle:
                handle.write(response.read())
    scenePath = os.path.join(out, "scene.json")
    subprocess.run([sys.executable, os.path.join(ROOT, ".claude", "plans", "path-tracing-city.py"), scenePath,
                    os.path.join(out, "assets", "buildings.json"), scenePath, "pathTraced"], check=True)
    described = json.load(open(scenePath))
    described["environment"] = {"sunTime": {"hour": 16.0, "latitude": 41.0}, "lighting": "pathTraced",
                                "sky": {"model": "physical", "haze": 2.0, "distanceScale": 10.0},
                                "camera": {"ev100": "auto", "toneMapping": "agx", "bloom": 0.02}}
    eye, target, fieldOfView = CITY_CAMERA
    for entity in described["entities"]:
        name = entity["name"]
        for component in entity["components"]:
            if component["type"] == "MeshRenderer" and (name.startswith("Road ") or name == "Highway"):
                # Two repeats across a half-carriageway's UVs, four along a
                # metre's: a 25 cm square of asphalt, 2.5 m at the city's scale.
                component.update({"tilingX": 2.0, "tilingY": 4.0, "stochastic": True})
            elif component["type"] == "MeshRenderer" and name.startswith("Building "):
                component["roughness"] = 0.8
            elif component["type"] == "Transform" and name == "Main Camera":
                component.update(transform(eye, (1.0, 1.0, 1.0), fixtures.look_rotation(eye, target)))
            elif component["type"] == "Camera" and name == "Main Camera":
                component["fieldOfView"] = fieldOfView
    with open(scenePath, "w") as handle:
        json.dump(described, handle, indent=1)
    manifest = json.load(open(os.path.join(out, "project.json")))
    manifest.update({"id": CITY, "title": CITY})
    with open(os.path.join(out, "project.json"), "w") as handle:
        json.dump(manifest, handle, indent=2)
    print("wrote", out)
    return 0


# ------------------------------------------------------------- the commands

def port():
    if os.environ.get("GHOST_AGENT_PORT"):
        return os.environ["GHOST_AGENT_PORT"]
    try:
        with open(os.path.join(ROOT, "ghost-engine-workspace", "work", "agent-port")) as handle:
            return handle.read().strip() or "9090"
    except OSError:
        return "9090"


SERVER = "http://127.0.0.1:" + port()


def request(path, body=None, timeoutSeconds=30):
    data = None if body is None else json.dumps(body).encode()
    call = urllib.request.Request(SERVER + path, data=data, headers={"X-Ghost-Agent": AGENT,
                                                                     "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(call, timeout=timeoutSeconds) as response:
            return response.status, json.loads(response.read() or b"{}")
    except urllib.error.HTTPError as error:
        return error.code, json.loads(error.read() or b"{}")


def command(name, arguments=None, timeoutSeconds=60):
    """One command's answer, waited for however long it takes: past a minute
    the server answers 202 with an id, which is asked again until it is done,
    for up to `timeoutSeconds` in all."""
    status, answer = request("/command", {"name": name, "args": arguments or {}, "timeoutSeconds": 60}, 90)
    deadline = time.time() + max(timeoutSeconds, 60)
    while status == 202 and time.time() < deadline:
        status, answer = request("/command?id=%s&timeoutSeconds=60" % answer["id"], None, 90)
    if status != 200:
        raise RuntimeError("%s answered %d: %s" % (name, status, answer))
    return answer


def state():
    return command("get_state")["data"]


def open_scene(projectsDirectory, name):
    opened = command("open_project", {"path": os.path.join(projectsDirectory, name)}, 300)
    if not opened["ok"] and opened.get("data", {}).get("trustPending"):
        opened = command("trust_code", {}, 300)
    if not opened["ok"]:
        raise RuntimeError("%s did not open: %s" % (name, opened["message"]))
    command("stop")
    command("set_view", {"view": "game"})
    size_window()


def size_window():
    """The window sized until the Game view's target is TARGET pixels, or as
    near as the display lets it be: the target's rectangle depends on the
    window's chrome (the chat column, the bar), so it is read back and the
    window grown by what is missing."""
    window = state()["window"]
    scale = window["contentScale"]
    points = [TARGET[0] / scale + 16.0, TARGET[1] / scale + 41.0]
    for _ in range(4):
        command("set_window_size", {"points": [round(points[0]), round(points[1])]})
        time.sleep(1.0)
        target = state()["game"]["render"]["target"]
        if (target["width"], target["height"]) == TARGET:
            return target
        points[0] += (TARGET[0] - target["width"]) / scale
        points[1] += (TARGET[1] - target["height"]) / scale
    return state()["game"]["render"]["target"]


def machine():
    def run(argv):
        try:
            return subprocess.run(argv, capture_output=True, text=True, timeout=10).stdout.strip()
        except (OSError, subprocess.SubprocessError):
            return ""
    rayTracing = state().get("rayTracing", {})
    version = ""
    try:
        with open(os.path.join(SOURCE, "version.txt")) as handle:
            version = handle.readline().strip()
    except OSError:
        pass
    return {"chip": run(["sysctl", "-n", "machdep.cpu.brand_string"]), "model": run(["sysctl", "-n", "hw.model"]),
            "memoryBytes": run(["sysctl", "-n", "hw.memsize"]), "macOS": platform.mac_ver()[0],
            "build": version, "commit": run(["git", "-C", ROOT, "rev-parse", "--short", "HEAD"]),
            "rayTracing": {key: rayTracing.get(key) for key in rayTracing if key not in ("tracer", "renderRequest")}}


# ------------------------------------------------------------- measuring

QUALITIES = [
    ("auto", {"resolutionScale": 0, "bounces": -1}),
    ("third-1", {"resolutionScale": 1.0 / 3.0, "bounces": 1}),
    ("third-2", {"resolutionScale": 1.0 / 3.0, "bounces": 2}),
    ("half-1", {"resolutionScale": 0.5, "bounces": 1}),
    ("half-2", {"resolutionScale": 0.5, "bounces": 2}),
    ("full-1", {"resolutionScale": 1.0, "bounces": 1}),
    ("full-2", {"resolutionScale": 1.0, "bounces": 2}),
]
STAGES = ("structuresMs", "primaryMs", "traceMs", "denoiseMs", "recombineMs", "scalerMs", "resolveMs", "totalMs")


def median(values):
    ordered = sorted(values)
    return ordered[len(ordered) // 2] if ordered else None


def measure_scene(projectsDirectory, name, seconds):
    open_scene(projectsDirectory, name)
    result = {"target": state()["game"]["render"]["target"], "qualities": {}}
    command("play")
    time.sleep(3.0)
    for label, quality in QUALITIES:
        command("set_path_tracing_quality", quality)
        # A new traced size's upscaler is made, and its first frames are slow.
        time.sleep(5.0)
        timing = command("measure_render", {"seconds": seconds}, int(seconds) + 60)["data"]
        stages = {stage: [] for stage in STAGES}
        controller = None
        for _ in range(8):
            tracer = state()["rayTracing"].get("tracer", {})
            controller = tracer.get("controller", controller)
            sampled = tracer.get("backend", {}).get("stages", {})
            if sampled.get("realTime"):
                for stage in STAGES:
                    stages[stage].append(sampled.get(stage, 0.0))
            time.sleep(0.25)
        result["qualities"][label] = {
            "frameMs": timing.get("frameMs"), "gpuMs": timing.get("gpuMs"), "cpuMs": timing.get("cpuMs"),
            "framesOver33Ms": timing.get("framesOver33Ms"), "framesOver83Ms": timing.get("framesOver83Ms"),
            "stagesMedianMs": {stage: median(values) for stage, values in stages.items()},
            "controller": controller}
        frame = timing.get("frameMs") or {}
        print("  %-8s frame median %s p95 %s" % (label, frame.get("median"), frame.get("p95")), flush=True)
    command("stop")
    command("set_path_tracing_quality", {"resolutionScale": 0, "bounces": -1})
    time.sleep(1.0)
    result["probe"] = probe()
    command("go_home")
    return result


def probe():
    """The probe's numbers once its runs are done (set_path_tracing_debug). It
    runs on a frame that traces, and a converged still picture traces nothing,
    so the picture is let gather far more samples while it runs."""
    command("set_path_tracing_quality", {"samplesWhenStill": 16384})
    try:
        return probe_once()
    finally:
        command("set_path_tracing_quality", {"samplesWhenStill": 256})


def probe_once():
    before = state()["rayTracing"].get("tracer", {}).get("backend", {}).get("probe", {}).get("runs", 0)
    for attempt in range(3):
        command("set_path_tracing_debug", {"probe": True})
        deadline = time.time() + 60.0
        while time.time() < deadline:
            time.sleep(1.0)
            probed = state()["rayTracing"].get("tracer", {}).get("backend", {}).get("probe", {})
            if probed.get("runs", 0) > before and probed.get("pending", 1) == 0:
                return probed
    return {"error": "the probe did not finish"}


def measure(out, names, seconds, projectsDirectory):
    report = {"machine": machine(), "seconds": seconds, "scenes": {}}
    for name in names or measured_names():
        print(name, flush=True)
        try:
            report["scenes"][name] = measure_scene(projectsDirectory, name, seconds)
        except (RuntimeError, OSError, KeyError) as error:
            report["scenes"][name] = {"error": str(error)}
            print("  failed:", error, flush=True)
        with open(out, "w") as handle:
            json.dump(report, handle, indent=1)
    print("wrote", out)
    return 0


def capture(directory):
    """One frame of the target (capture_frames), its file's path."""
    directory = os.path.abspath(directory)
    os.makedirs(directory, exist_ok=True)
    for entry in os.listdir(directory):
        if entry.startswith("frame-"):
            os.remove(os.path.join(directory, entry))
    answer = command("capture_frames", {"count": 1, "directory": directory}, 120)
    if not answer["ok"]:
        raise RuntimeError(answer["message"])
    return os.path.join(directory, "frame-0000.png")


def reference(out, names, samples, projectsDirectory):
    os.makedirs(out, exist_ok=True)
    for name in names or measured_names():
        print(name, flush=True)
        open_scene(projectsDirectory, name)
        # A still picture gathers a band of rows a frame, within the frame's
        # budget: a large budget gathers it faster, and nothing is timed here.
        command("set_path_tracing_quality", {"bounces": 3, "resolutionScale": 0, "budgetMs": 200})
        rendered = command("render_frames", {"count": samples, "seed": 1}, 4 * 3600)
        print("  ", rendered["message"], flush=True)
        os.replace(capture(os.path.join(out, "capture")), os.path.join(out, name + "-reference.png"))
        command("set_path_tracing_quality", {"bounces": -1, "resolutionScale": 0, "budgetMs": 0})
        command("play")
        time.sleep(4.0)
        os.replace(capture(os.path.join(out, "capture")), os.path.join(out, name + "-realtime.png"))
        controller = state()["rayTracing"].get("tracer", {}).get("controller")
        command("stop")
        command("go_home")
        first = pixels.load_image(os.path.join(out, name + "-reference.png"))
        second = pixels.load_image(os.path.join(out, name + "-realtime.png"))
        compared = compare(name, first, second)
        compared["controller"] = controller
        compared["samples"] = samples
        with open(os.path.join(out, name + "-compare.json"), "w") as handle:
            json.dump(compared, handle, indent=1)
        print("   relMSE %.5f, PSNR %.2f dB, detail kept %s" % (compared["relMSE"], compared["psnr"],
                                                                 compared["detail"]["kept"]), flush=True)
    return 0


def levers(out, names, samples, references, projectsDirectory):
    """M4's frame off and on, at two pinned light sizes, against the reference."""
    os.makedirs(out, exist_ok=True)
    report = {"machine": machine(), "scenes": {}}
    off = {"screenDetail": False, "mirrorImages": False, "specularApart": False}
    on = {"screenDetail": True, "mirrorImages": True, "specularApart": True}
    for name in names or measured_names():
        print(name, flush=True)
        open_scene(projectsDirectory, name)
        time.sleep(1.0)
        path = os.path.join(references or out, name + "-reference.png")
        if not os.path.exists(path):
            command("set_path_tracing_quality", {"bounces": 3, "resolutionScale": 0, "budgetMs": 200})
            rendered = command("render_frames", {"count": samples, "seed": 1}, 4 * 3600)
            if not rendered["ok"]:
                print("  no reference:", rendered["message"], flush=True)
                command("go_home")
                continue
            os.replace(capture(os.path.join(out, "capture")), path)
        first = pixels.load_image(path)
        results = {}
        for scale, size in ((1.0 / 3.0, "third"), (0.5, "half")):
            for levers, label in ((off, "before"), (on, "m4")):
                command("set_path_tracing_debug", levers)
                command("set_path_tracing_quality", {"bounces": 2, "resolutionScale": scale, "budgetMs": 0})
                command("play")
                time.sleep(4.0)
                timing = command("measure_render", {"seconds": 4}, 70)["data"]
                frame = os.path.join(out, "%s-%s-%s.png" % (name, size, label))
                os.replace(capture(os.path.join(out, "capture")), frame)
                command("stop")
                compared = compare(name, first, pixels.load_image(frame))
                results["%s-%s" % (size, label)] = {"relMSE": compared["relMSE"], "psnr": compared["psnr"],
                                                    "detailKept": compared["detail"]["kept"],
                                                    "frameMs": (timing.get("frameMs") or {}).get("median")}
                print("   %-6s %-6s relMSE %.5f  detail kept %.3f  frame %s ms" % (
                    size, label, compared["relMSE"], compared["detail"]["kept"],
                    results["%s-%s" % (size, label)]["frameMs"]), flush=True)
        command("set_path_tracing_debug", on)
        command("set_path_tracing_quality", {"bounces": -1, "resolutionScale": 0, "budgetMs": 0})
        command("go_home")
        report["scenes"][name] = results
        with open(os.path.join(out, "levers.json"), "w") as handle:
            json.dump(report, handle, indent=1)
    return 0


def compare(name, reference, test):
    """How far a frame is from its scene's reference, and how much of its
    detail it keeps, in the scene's detail box scaled to the target's size."""
    box = DETAIL_BOXES.get(name, (TARGET[0] // 2 - 128, TARGET[1] // 2 - 128, 256, 256))
    scale = reference.width / float(TARGET[0])
    box = tuple(int(round(value * scale)) for value in box)
    return pixels.compare_images(reference, test, None, box, 2)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)
    installCommand = commands.add_parser("install", help="write the scenes as projects")
    installCommand.add_argument("names", nargs="*")
    installCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    measureCommand = commands.add_parser("measure", help="time every scene, and probe this GPU")
    measureCommand.add_argument("out")
    measureCommand.add_argument("names", nargs="*")
    measureCommand.add_argument("--seconds", type=float, default=8.0)
    measureCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    referenceCommand = commands.add_parser("reference", help="converged pictures, and how far real time is from them")
    referenceCommand.add_argument("out")
    referenceCommand.add_argument("names", nargs="*")
    referenceCommand.add_argument("--samples", type=int, default=4096)
    referenceCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    cityCommand = commands.add_parser("city", help="write pr-city, M6b's city, from a Cities project")
    cityCommand.add_argument("source", nargs="?", default=CITY_SOURCE)
    cityCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    leversCommand = commands.add_parser("levers", help="M4's frame off and on against the references")
    leversCommand.add_argument("out")
    leversCommand.add_argument("names", nargs="*")
    leversCommand.add_argument("--samples", type=int, default=4096)
    leversCommand.add_argument("--references", default=None)
    leversCommand.add_argument("--projects", default=DEFAULT_PROJECTS)
    arguments = parser.parse_args()
    if arguments.command == "levers":
        return levers(arguments.out, arguments.names, arguments.samples, arguments.references, arguments.projects)
    if arguments.command == "city":
        return city(arguments.source, arguments.projects)
    if arguments.command == "install":
        return install(arguments.projects, arguments.names)
    if arguments.command == "measure":
        return measure(arguments.out, arguments.names, arguments.seconds, arguments.projects)
    return reference(arguments.out, arguments.names, arguments.samples, arguments.projects)


if __name__ == "__main__":
    sys.exit(main())
