#!/usr/bin/env python3
"""The physics fixtures of jolt-physics.md: scenes with a number to read.

Each fixture writes a scene.json into a project of your own editor (CLAUDE.md,
"Always an editor of your own"; make it with `new_project`), opens it, plays it
held, steps it with `measure_physics`, reads `/objects`
through `list_objects`, and prints one JSON row: what was measured, and beside
it what physics says it should be. Nothing here judges; the plan's tables do.

    python jolt-physics-fixtures.py <port> <project directory> [fixture ...]

With no fixture named, every one runs but the slow ones (`pile-1000`,
`pile-4000`, `statics-10000`, `tile-churn`), which are named to be run. Pure
Python.

The scenes are written in the scene contract as it stands (version 2: a
Collider is the Transform's box or ball, a Rigidbody has no turn). M1 of the
plan adds the fixtures its new contract makes sayable.

The fixtures from `tile-rest` on are sands-engine.md E94 to E98: what a
game's own C++ asks of the bodies (ground tiles, the hold, a body and the
questions by handle, the touches), run through the commands the fixtures
project's Game.cpp offers (`game_tile_add`, `game_hold`, `game_place`, ...).
"""
import json
import math
import sys
import urllib.request

AGENT = "jolt-physics-fixtures"
GRAVITY = 9.8
STEP = 1.0 / 60.0
# A command is answered by a frame, and a window that is covered or on a
# sleeping display draws one every few seconds: a path is read every so many
# steps, not every one.
READ_EVERY = 10
PORT = 0
PROJECT = ""


def command(name, arguments=None, timeout_seconds=600):
    body = json.dumps({"name": name, "args": arguments or {}, "timeoutSeconds": timeout_seconds}).encode()
    request = urllib.request.Request(
        "http://127.0.0.1:%d/command" % PORT, data=body,
        headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout_seconds + 30) as response:
        return json.loads(response.read().decode())


def transform(x, y, z, half_x=1.0, half_y=1.0, half_z=1.0, degrees_about_z=0.0):
    component = {"type": "Transform", "x": x, "y": y, "z": z, "scaleX": half_x, "scaleY": half_y, "scaleZ": half_z}
    if degrees_about_z != 0.0:
        half_angle = math.radians(degrees_about_z) / 2.0
        component["rotation"] = {"x": 0.0, "y": 0.0, "z": math.sin(half_angle), "w": math.cos(half_angle)}
    return component


def body(name, placed, shape="box", restitution=0.0, mass=None, colour="#C08040"):
    components = [placed,
                  {"type": "MeshRenderer", "mesh": "sphere.obj" if shape == "sphere" else "cube.obj", "color": colour},
                  {"type": "Collider", "shape": shape, "restitution": restitution}]
    if mass is not None:
        components.append({"type": "Rigidbody", "mass": mass})
    return {"name": name, "components": components}


def scene_of(bodies, with_ground=True):
    entities = [{"name": "Main Camera",
                 "components": [{"type": "Transform", "x": 0.0, "y": 6.0, "z": 24.0},
                                {"type": "Camera", "fieldOfView": 50.0}]}]
    if with_ground:
        entities.append(body("Ground", transform(0.0, -0.5, 0.0, 40.0, 0.5, 40.0), colour="#808080"))
    return {"version": 2, "entities": entities + bodies}


def start(scene):
    """The scene written while its project is closed, opened, and played held."""
    command("go_home")
    with open(PROJECT + "/scene.json", "w", newline="\n") as handle:
        json.dump(scene, handle)
    opened = command("open_project", {"path": PROJECT})
    if not opened.get("ok"):
        raise SystemExit("open_project failed: %s" % opened.get("message"))
    command("pause")
    played = command("play")
    if not played.get("ok"):
        raise SystemExit("play failed: %s" % played.get("message"))
    # Play shows the Game view, whose picture is the dearer one, and nothing
    # here looks at it: on a weak GPU a frame of a thousand boxes there is
    # seconds, and every command waits for a frame.
    command("set_view", {"view": "scene"})


def positions():
    objects = command("list_objects").get("data", {}).get("objects", [])
    return {entry["name"]: entry["position"] for entry in objects}


def step(count):
    """`count` substeps at once, in one frame (measure_physics): a covered or
    sleeping window draws a frame every few seconds, and a step a frame then
    takes minutes."""
    return command("measure_physics", {"steps": count})


def measure(steps):
    return command("measure_physics", {"steps": steps}).get("data", {})


def stop():
    command("stop")


def timing_row(data):
    def part(name):
        summary = data.get(name) or {}
        return {key: round(summary.get(key, 0.0), 1) for key in ("median", "p95", "max")}
    return {"stepMicroseconds": part("stepMicroseconds"), "syncMicroseconds": part("syncMicroseconds"),
            "substepMicroseconds": part("substepMicroseconds"),
            "bodies": data.get("bodies"), "hash": data.get("hash")}


def faller():
    """A lone box with nothing under it, against v -= g dt, x += v dt."""
    start(scene_of([body("Faller", transform(0.0, 10.0, 0.0, 0.5, 0.5, 0.5), mass=1.0)], with_ground=False))
    height = 10.0
    speed = 0.0
    # The solver integrates each of its collision steps: two a substep, 1/120 s.
    library = command("get_state").get("data", {}).get("game", {}).get("physics", {}).get("library", {})
    parts = int(library.get("collisionSteps", 1))
    worst = 0.0
    for _ in range(120 // READ_EVERY):
        step(READ_EVERY)
        for _ in range(READ_EVERY):
            for _ in range(parts):
                speed -= GRAVITY * STEP / parts
                height += speed * STEP / parts
        worst = max(worst, abs(positions()["Faller"][1] - height))
    stop()
    return {"substeps": 120, "worstMillimetresFromParabola": round(worst * 1000.0, 4), "expected": "under 0.1"}


def rest():
    """A box dropped half a metre onto the ground: how deep it rests, and whether it is still."""
    start(scene_of([body("Box", transform(0.0, 1.0, 0.0, 0.5, 0.5, 0.5), mass=1.0)]))
    step(240)
    before = positions()["Box"]
    step(60)
    after = positions()["Box"]
    stop()
    return {"millimetresIntoGround": round((0.5 - after[1]) * 1000.0, 3),
            "millimetresMovedInLastSecond": round(math.dist(before, after) * 1000.0, 4),
            "expected": "resting, still"}


def tower():
    """Ten half-metre boxes set one on another: how deep each sits in the one below, and the drift."""
    names = ["Box %d" % index for index in range(10)]
    start(scene_of([body(name, transform(0.0, 0.25 + 0.5 * index, 0.0, 0.25, 0.25, 0.25), mass=1.0)
                    for index, name in enumerate(names)]))
    step(540)
    before = positions()
    step(60)
    after = positions()
    stop()
    overlaps = [0.25 - after[names[0]][1]]
    for lower, upper in zip(names, names[1:]):
        overlaps.append(0.5 - (after[upper][1] - after[lower][1]))
    return {"deepestMillimetres": round(max(overlaps) * 1000.0, 3),
            "sidewaysMillimetres": round(max(math.hypot(after[name][0], after[name][2]) for name in names) * 1000.0, 3),
            "millimetresMovedInLastSecond": round(max(math.dist(before[name], after[name]) for name in names) * 1000.0, 4),
            "expected": "standing, still"}


def heavy():
    """Ten kilograms on one: how deep either sits."""
    start(scene_of([body("Light", transform(0.0, 0.25, 0.0, 0.25, 0.25, 0.25), mass=1.0),
                    body("Heavy", transform(0.0, 0.75, 0.0, 0.25, 0.25, 0.25), mass=10.0)]))
    step(300)
    after = positions()
    stop()
    return {"lightMillimetresIntoGround": round((0.25 - after["Light"][1]) * 1000.0, 3),
            "heavyMillimetresIntoLight": round((0.5 - (after["Heavy"][1] - after["Light"][1])) * 1000.0, 3),
            "expected": "held"}


def quadratic_fit(times, values):
    """The a of values = c + b t + a t^2 / 2 by least squares, through the normal equations."""
    sums = [sum(time ** power for time in times) for power in range(5)]
    right = [sum(value * time ** power for time, value in zip(times, values)) for power in range(3)]
    matrix = [[sums[row + column] for column in range(3)] for row in range(3)]

    def determinant(m):
        return (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]))

    whole = determinant(matrix)
    replaced = [[right[row] if column == 2 else matrix[row][column] for column in range(3)] for row in range(3)]
    return 2.0 * determinant(replaced) / whole


def ramp(degrees):
    """A box set flat on a plank tilted about Z, friction 0.5, no bounce: slides at 30, stays at 20."""
    angle = math.radians(degrees)
    along = (math.cos(angle), math.sin(angle))
    normal = (-math.sin(angle), math.cos(angle))
    start_along = 2.0
    lift = 0.1 + 0.4 + 0.002
    x = along[0] * start_along + normal[0] * lift
    y = 3.0 + along[1] * start_along + normal[1] * lift
    start(scene_of([body("Plank", transform(0.0, 3.0, 0.0, 4.0, 0.1, 1.0, degrees), colour="#808080"),
                    body("Slider", transform(x, y, 0.0, 0.4, 0.4, 0.4, degrees), mass=1.0)]))
    step(20)
    times = []
    travelled = []
    for index in range(60 // READ_EVERY):
        step(READ_EVERY)
        placed = positions()["Slider"]
        times.append(index * READ_EVERY * STEP)
        travelled.append(-((placed[0] - x) * along[0] + (placed[1] - y) * along[1]))
    stop()
    expected = GRAVITY * (math.sin(angle) - 0.5 * math.cos(angle))
    return {"degrees": degrees, "metresDownTheSlope": round(travelled[-1], 4),
            "acceleration": round(quadratic_fit(times, travelled), 4),
            "expected": round(expected, 4) if expected > 0.0 else "stays"}


def rotations():
    objects = command("list_objects").get("data", {}).get("objects", [])
    return {entry["name"]: entry["rotation"] for entry in objects}


def roll():
    """A ball on a plank tilted 10 degrees: it rolls, at 5/7 of g sin."""
    degrees = 10.0
    angle = math.radians(degrees)
    along = (math.cos(angle), math.sin(angle))
    normal = (-math.sin(angle), math.cos(angle))
    lift = 0.1 + 0.4 + 0.002
    x = along[0] * 3.0 + normal[0] * lift
    y = 3.0 + along[1] * 3.0 + normal[1] * lift
    start(scene_of([body("Plank", transform(0.0, 3.0, 0.0, 6.0, 0.1, 1.0, degrees), colour="#808080"),
                    body("Ball", transform(x, y, 0.0, 0.4, 0.4, 0.4), shape="sphere", mass=1.0)]))
    step(20)
    times = []
    travelled = []
    for index in range(90 // READ_EVERY):
        step(READ_EVERY)
        placed = positions()["Ball"]
        times.append(index * READ_EVERY * STEP)
        travelled.append(-((placed[0] - x) * along[0] + (placed[1] - y) * along[1]))
    turned = rotations()["Ball"]
    stop()
    return {"metresDownTheSlope": round(travelled[-1], 4), "acceleration": round(quadratic_fit(times, travelled), 4),
            "expected": round(5.0 / 7.0 * GRAVITY * math.sin(angle), 4),
            "degreesTurned": round(math.degrees(2.0 * math.acos(min(1.0, abs(turned["w"])))), 1)}


def tip():
    """A box set with its middle 5 cm past a ledge's edge: it tips over the edge and falls."""
    start(scene_of([body("Ledge", transform(0.0, 1.0, 0.0, 1.0, 1.0, 1.0), colour="#808080"),
                    body("Box", transform(1.05, 2.25, 0.0, 0.25, 0.25, 0.25), mass=1.0)]))
    step(30)
    early = rotations()["Box"]
    step(150)
    placed = positions()["Box"]
    turned = rotations()["Box"]
    stop()
    return {"degreesTurnedAfterHalfASecond": round(math.degrees(2.0 * math.acos(min(1.0, abs(early["w"])))), 1),
            "degreesTurned": round(math.degrees(2.0 * math.acos(min(1.0, abs(turned["w"])))), 1),
            "height": round(placed[1], 3), "expected": "turned, and on the ground at 0.25"}


def platform():
    """A kinematic platform moved 2 m over 2 s by writing its Transform: the box on it arrives with it."""
    scene = scene_of([body("Platform", transform(0.0, 1.0, 0.0, 1.0, 0.1, 1.0), colour="#808080"),
                      body("Rider", transform(0.0, 1.35, 0.0, 0.25, 0.25, 0.25), mass=1.0)])
    for entity in scene["entities"]:
        if entity["name"] == "Platform":
            entity["components"].append({"type": "Rigidbody", "isKinematic": True})
    start(scene)
    step(30)
    for index in range(1, 121):
        x = 1.0 - math.cos(math.pi * index / 120.0)
        command("set_transform", {"object": "Platform", "position": [x, 1.0, 0.0]})
        step(1)
    step(30)
    placed = positions()
    stop()
    return {"platformX": round(placed["Platform"][0], 4), "riderX": round(placed["Rider"][0], 4),
            "riderMillimetresBehind": round((placed["Platform"][0] - placed["Rider"][0]) * 1000.0, 2),
            "riderHeight": round(placed["Rider"][1], 4), "expected": "within 20 mm, at 1.35"}


def with_behaviour(entity, name):
    entity["components"].append({"type": "Behaviour", "name": name})
    return entity


def component_of(name, kind):
    data = command("get_object", {"object": name}).get("data", {})
    for component in data.get("components", []):
        if component.get("type") == kind:
            return {field["name"]: field.get("value") for field in component.get("fields", [])}
    return {}


def events():
    """A ball of restitution 0.6 dropped a metre, with Reporter (the project's src/behaviours): its
    Enters, Stays and Exits, counted into its colour."""
    start(scene_of([with_behaviour(body("Ball", transform(0.0, 1.25, 0.0, 0.25, 0.25, 0.25), shape="sphere",
                                        restitution=0.6, mass=1.0), "Reporter")]))
    step(45)
    early = component_of("Ball", "MeshRenderer").get("color")
    step(555)
    late = component_of("Ball", "MeshRenderer").get("color")
    stop()

    def counts(colour):
        return [int(colour[index:index + 2], 16) for index in (1, 3, 5)] if colour else None
    return {"afterTheFirstLanding": counts(early), "atRest": counts(late),
            "expected": "[enters, stays, exits]: one more Enter than Exit at rest, Stays counting"}


def impulse():
    """Kicker: one impulse of 3 kg m/s a kilogram on a body of 2 kg with no gravity. Thruster: 2 N a
    kilogram for a second."""
    scene = scene_of([with_behaviour(body("Kicked", transform(0.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=2.0), "Kicker"),
                      with_behaviour(body("Thrust", transform(0.0, 8.0, 0.0, 0.25, 0.25, 0.25), mass=4.0),
                                     "Thruster")], with_ground=False)
    for entity in scene["entities"]:
        for component in entity["components"]:
            if component["type"] == "Rigidbody":
                component["useGravity"] = False
    start(scene)
    step(60)
    kicked = component_of("Kicked", "Rigidbody")
    thrust = component_of("Thrust", "Rigidbody")
    stop()
    return {"kickedVelocityX": kicked.get("velocityX"), "expectedKicked": 3.0,
            "thrustVelocityX": thrust.get("velocityX"), "expectedThrust": 2.0}


def mover():
    """Mover: a kinematic platform sent 2 m by MovePosition; the box on it arrives with it."""
    scene = scene_of([with_behaviour(body("Platform", transform(0.0, 1.0, 0.0, 1.0, 0.1, 1.0), colour="#808080"),
                                     "Mover"),
                      body("Rider", transform(0.0, 1.35, 0.0, 0.25, 0.25, 0.25), mass=1.0)])
    for entity in scene["entities"]:
        if entity["name"] == "Platform":
            entity["components"].append({"type": "Rigidbody", "isKinematic": True})
    start(scene)
    step(180)
    placed = positions()
    stop()
    return {"platformX": round(placed["Platform"][0], 4), "riderX": round(placed["Rider"][0], 4),
            "riderMillimetresBehind": round((placed["Platform"][0] - placed["Rider"][0]) * 1000.0, 2),
            "expected": "2.0, within 20 mm"}


def questions():
    """Asker (the project's src/behaviours): a ray, a ball and a box cast straight down from 5 m onto a
    box whose top is at 1.5, a ray onto a plank tilted 30 degrees, a ray past everything onto the
    ground, a ray that asks of an empty layer, and a ball's overlaps: each against the number worked
    out by hand."""
    def asker(name, x, y):
        return {"name": name, "components": [{"type": "Transform", "x": x, "y": y, "z": 0.0},
                                             {"type": "Behaviour", "name": "Asker"}]}
    scene = scene_of([body("Target", transform(0.0, 1.0, 0.0, 0.5, 0.5, 0.5)),
                      body("Plank", transform(10.0, 2.0, 0.0, 3.0, 0.1, 1.0, 30.0)),
                      asker("Ray", 0.0, 5.0), asker("Ball", 0.0, 5.0), asker("Box", 0.0, 5.0),
                      asker("Ray on the plank", 10.0, 5.0), asker("Ray on the ground", 4.0, 5.0),
                      asker("Masked", 0.0, 5.0), asker("Count", 0.0, 1.0)])
    scene["version"] = 3
    scene["physics"] = {"layers": ["Ghosts"]}
    start(scene)
    step(3)
    objects = {entry["name"]: entry for entry in command("list_objects").get("data", {}).get("objects", [])}
    stop()

    def answer(name):
        entry = objects[name]
        return {"distance": round(entry["position"][0], 4), "pointY": round(entry["position"][1], 4),
                "normalY": round(entry["position"][2], 4), "normalX": round(entry["scale"][0], 4)}
    plank_top = 2.0 + 0.1 / math.cos(math.radians(30.0))
    return {"ray": answer("Ray"), "rayExpected": {"distance": 3.5, "pointY": 1.5, "normalY": 1.0},
            "ball": answer("Ball"), "ballExpected": {"distance": 3.25, "pointY": 1.5},
            "box": answer("Box"), "boxExpected": {"distance": 3.25, "pointY": 1.5},
            "plank": answer("Ray on the plank"),
            "plankExpected": {"distance": round(5.0 - plank_top, 4), "pointY": round(plank_top, 4),
                              "normalY": round(math.cos(math.radians(30.0)), 4),
                              "normalX": round(-math.sin(math.radians(30.0)), 4)},
            "ground": answer("Ray on the ground"), "groundExpected": {"distance": 5.0, "pointY": 0.0},
            "masked": answer("Masked")["distance"], "maskedExpected": -1.0,
            "overlaps": objects["Count"]["position"][0], "overlapsExpected": 1.0}


def cylinder():
    """A cylinder lying on a plank tilted 10 degrees rolls at 2/3 of g sin; one standing on the ground stands."""
    degrees = 10.0
    angle = math.radians(degrees)
    along = (math.cos(angle), math.sin(angle))
    normal = (-math.sin(angle), math.cos(angle))
    lift = 0.1 + 0.4 + 0.002
    x = along[0] * 3.0 + normal[0] * lift
    y = 3.0 + along[1] * 3.0 + normal[1] * lift
    lying = body("Roller", transform(x, y, 0.0, 0.4, 0.5, 0.4), shape="cylinder", mass=1.0)
    # Its axis, Y, laid along Z (a quarter turn about X), then tilted with the plank about Z.
    half_tilt = angle / 2.0
    quarter = math.sqrt(0.5)
    lying["components"][0]["rotation"] = {"x": math.cos(half_tilt) * quarter, "y": math.sin(half_tilt) * quarter,
                                          "z": math.sin(half_tilt) * quarter, "w": math.cos(half_tilt) * quarter}
    standing = body("Stander", transform(-6.0, 0.5, 0.0, 0.4, 0.5, 0.4), shape="cylinder", mass=1.0)
    start(scene_of([body("Plank", transform(0.0, 3.0, 0.0, 6.0, 0.1, 1.0, degrees), colour="#808080"), lying, standing]))
    step(20)
    times = []
    travelled = []
    for index in range(90 // READ_EVERY):
        step(READ_EVERY)
        placed = positions()["Roller"]
        times.append(index * READ_EVERY * STEP)
        travelled.append(-((placed[0] - x) * along[0] + (placed[1] - y) * along[1]))
    stander = positions()["Stander"]
    stop()
    return {"acceleration": round(quadratic_fit(times, travelled), 4),
            "expected": round(2.0 / 3.0 * GRAVITY * math.sin(angle), 4),
            "standingHeight": round(stander[1], 4), "standingExpected": 0.5}


def table():
    """A table: a Rigidbody with a top, and four legs that are child objects with Colliders alone. Dropped,
    it lands on its legs; set with two legs past a ledge, it tips and falls as one body."""
    def table_at(name, x, y):
        # An empty object with the Rigidbody, and five children that are its shapes.
        parent = {"name": name, "components": [{"type": "Transform", "x": x, "y": y, "z": 0.0},
                                               {"type": "Rigidbody", "mass": 4.0}]}
        top = body("%s top" % name, transform(0.0, 0.0, 0.0, 0.8, 0.05, 0.5))
        top["components"][0]["parent"] = name
        legs = []
        for index, (leg_x, leg_z) in enumerate(((-0.7, -0.4), (0.7, -0.4), (-0.7, 0.4), (0.7, 0.4))):
            leg = body("%s leg %d" % (name, index), transform(leg_x, -0.45, leg_z, 0.05, 0.4, 0.05))
            leg["components"][0]["parent"] = name
            legs.append(leg)
        return [parent, top] + legs
    scene = scene_of([body("Ledge", transform(-10.0, 1.0, 0.0, 1.0, 1.0, 1.0), colour="#808080")] +
                     table_at("Table", 0.0, 2.0) + table_at("Tipper", -8.4, 2.9))
    start(scene)
    step(300)
    placed = positions()
    turned = rotations()
    state = command("get_state")["data"]["game"]["physics"]["bodies"]
    stop()

    def spread(name):
        top = placed[name]
        return [round(math.dist(top, placed["%s leg %d" % (name, index)]), 4) for index in range(4)]
    leg_distance = round(math.sqrt(0.7 ** 2 + 0.45 ** 2 + 0.4 ** 2), 4)
    return {"landedTopHeight": round(placed["Table"][1], 3), "landedExpected": 0.85,
            "legsFromTop": spread("Table"), "tipperLegsFromTop": spread("Tipper"), "legsExpected": leg_distance,
            "tipperDegreesTurned": round(math.degrees(2.0 * math.acos(min(1.0, abs(turned["Tipper"]["w"])))), 1),
            "tipperHeight": round(placed["Tipper"][1], 3), "bodies": state}


def wedge():
    """wedge.obj (the project's assets): three times its size and still, its triangles the collider, a
    ball rolls down its slope at 5/7 of g sin; at its own size with a Rigidbody, its hull the collider,
    it lands on its base and rests."""
    slope = math.atan2(1.0, 2.0)
    down = (math.cos(slope), -math.sin(slope))
    normal = (math.sin(slope), math.cos(slope))
    x = -2.0 + normal[0] * 0.302
    y = 2.5 + normal[1] * 0.302

    def wedge_object(name, placed, shape, mass=None):
        made = body(name, placed, mass=mass)
        made["components"][1]["mesh"] = "wedge.obj"
        made["components"][2]["shape"] = shape
        return made
    start(scene_of([wedge_object("Slope", transform(0.0, 0.0, 0.0, 3.0, 3.0, 3.0), "mesh"),
                    body("Ball", transform(x, y, 0.0, 0.3, 0.3, 0.3), shape="sphere", mass=1.0),
                    wedge_object("Loose", transform(8.0, 1.0, 0.0, 1.0, 1.0, 1.0), "convexHull", mass=1.0)]))
    step(10)
    times = []
    travelled = []
    for index in range(40 // READ_EVERY):
        step(READ_EVERY)
        placed = positions()["Ball"]
        times.append(index * READ_EVERY * STEP)
        travelled.append((placed[0] - x) * down[0] + (placed[1] - y) * down[1])
    step(250)
    loose = positions()["Loose"]
    turned = rotations()["Loose"]
    stop()
    return {"ballAcceleration": round(quadratic_fit(times, travelled), 4),
            "expected": round(5.0 / 7.0 * GRAVITY * math.sin(slope), 4),
            "looseHeight": round(loose[1], 4), "looseExpected": 0.0,
            "looseDegreesTurned": round(math.degrees(2.0 * math.acos(min(1.0, abs(turned["w"])))), 2)}


def dunes_object(extra=()):
    made = [{"name": "Dunes", "components": [{"type": "Transform"}, {"type": "Collider", "shape": "heightfield"}]}]
    for name in extra:
        made.append({"name": name, "components": [{"type": "Transform"}]})
    return made


def dune_height(x, z, side=129):
    """The ground Game.cpp makes for "Dunes", between its samples as the renderer's HeightAt has it
    (bilinear), from the 16-bit samples themselves."""
    origin = -0.25 * (side - 1)

    def sample(column, row):
        world_x = origin + 0.5 * column
        world_z = origin + 0.5 * row
        return round((3.0 + 1.5 * math.sin(0.35 * world_x) * math.cos(0.3 * world_z)) / 10.0 * 65535.0) / 65535.0 * 10.0
    column = (x - origin) / 0.5
    row = (z - origin) / 0.5
    left = int(math.floor(column))
    top = int(math.floor(row))
    across = column - left
    down = row - top
    return ((sample(left, top) * (1 - across) + sample(left + 1, top) * across) * (1 - down) +
            (sample(left, top + 1) * (1 - across) + sample(left + 1, top + 1) * across) * down)


def dunes():
    """Game.cpp's heightfield as the collider of "Dunes": four balls dropped on it roll into its dips
    and rest on the ground the samples say."""
    balls = []
    for index, (x, z) in enumerate(((2.0, 1.0), (-6.0, 4.0), (9.0, -7.0), (-12.0, -3.0))):
        ball = body("Ball %d" % index, transform(x, 7.0, z, 0.3, 0.3, 0.3), shape="sphere", mass=1.0)
        ball["components"][-1]["linearDamping"] = 0.8
        balls.append(ball)
    start(scene_of(dunes_object() + balls, with_ground=False))
    step(900)
    before = positions()
    step(60)
    after = positions()
    state = command("get_state")["data"]["game"]["physics"]["bodies"]
    stop()
    gaps = [abs(after[b["name"]][1] - 0.3 - dune_height(after[b["name"]][0], after[b["name"]][2])) for b in balls]
    return {"worstMillimetresFromTheSamplesGround": round(max(gaps) * 1000.0, 2),
            "millimetresMovedInLastSecond": round(max(math.dist(before[b["name"]], after[b["name"]]) for b in balls) * 1000.0, 3),
            "heights": [round(after[b["name"]][1], 3) for b in balls], "bodies": state, "expected": "within 10 mm"}


def pit():
    """A box at rest on Game.cpp's level ground at 2 m; at the 120th step the game lowers the ground
    under it by 1.5 m, by its rectangle, and the box falls into it."""
    start(scene_of(dunes_object(("Flat", "Pit")) + [body("Box", transform(0.0, 2.25, 0.0, 0.25, 0.25, 0.25), mass=1.0)],
                   with_ground=False))
    step(100)
    resting = positions()["Box"][1]
    step(200)
    fallen = positions()["Box"][1]
    stop()
    return {"restingHeight": round(resting, 4), "restingExpected": 2.25,
            "heightAfterTheGroundWasLowered": round(fallen, 4), "fallenExpected": 0.75}


def big_ground():
    """A 513 by 513 heightfield (256 m a side) with one ball on it: what a substep costs."""
    ball = body("Ball", transform(1.0, 7.0, 1.0, 0.3, 0.3, 0.3), shape="sphere", mass=1.0)
    start(scene_of(dunes_object(("Big",)) + [ball], with_ground=False))
    step(60)
    row = timing_row(measure(120))
    stop()
    return row


def bullet():
    """A ball 10 cm across at 100 m/s meets a wall 5 cm thick: with "collisionDetection": "continuous" it
    stops at it, without it passes."""
    def shot(name, z, detection):
        made = body(name, transform(-5.0, 2.0, z, 0.05, 0.05, 0.05), shape="sphere", mass=0.1)
        made["components"][-1].update({"velocityX": 100.0, "useGravity": False, "collisionDetection": detection})
        return made
    start(scene_of([body("Wall", transform(0.0, 2.0, 0.0, 0.025, 2.0, 4.0), colour="#808080"),
                    shot("Swept", -1.0, "continuous"), shot("Stepped", 1.0, "discrete")]))
    step(12)
    placed = positions()
    stop()
    return {"continuousX": round(placed["Swept"][0], 3), "continuousExpected": "stopped at the wall, about -0.07",
            "discreteX": round(placed["Stepped"][0], 3), "discreteExpected": "past it, about 15"}


def trigger():
    """A ball falls through a trigger (Gate, the project's src/behaviours) to the ground: the trigger is
    told it entered and left, is never touched, and pushes nothing."""
    zone = with_behaviour(body("Zone", transform(0.0, 3.0, 0.0, 1.0, 0.5, 1.0), colour="#000000"), "Gate")
    zone["components"][2]["isTrigger"] = True
    start(scene_of([zone, body("Ball", transform(0.0, 6.0, 0.0, 0.25, 0.25, 0.25), shape="sphere", mass=1.0)]))
    step(50)
    inside = component_of("Zone", "MeshRenderer").get("color")
    step(200)
    after = component_of("Zone", "MeshRenderer").get("color")
    ball = positions()["Ball"]
    stop()

    def counts(colour):
        return [int(colour[index:index + 2], 16) for index in (1, 3, 5)] if colour else None
    return {"whileInside": counts(inside), "afterwards": counts(after),
            "expected": "[trigger enters, touches, trigger exits]: [1, 0, 0] then [1, 0, 1]",
            "ballHeight": round(ball[1], 3), "ballExpected": 0.25}


def jointed(entity, **fields):
    joint = {"type": "Joint"}
    joint.update(fields)
    entity["components"].append(joint)
    return entity


def joints():
    """A door on a hinge with limits, kicked; a chain of ten links, each hinged to the one above; a wheel
    on a motor; a lift on a slider with a motor and limits; a bob on a distance joint."""
    door = jointed(body("Door", transform(0.5, 1.5, 0.0, 0.5, 1.0, 0.05), mass=5.0),
                   kind="hinge", anchorX=-1.0, hasLimits=True, minimum=-90.0, maximum=90.0)
    door["components"][3]["angularVelocityY"] = 6.0
    links = []
    for index in range(10):
        link = body("Link %d" % index, transform(6.0, 9.75 - 0.5 * index, 0.0, 0.05, 0.25, 0.05), mass=0.5)
        links.append(jointed(link, kind="hinge", anchorY=1.0, axisX=0.0, axisY=0.0, axisZ=1.0,
                             connectedTo="Link %d" % (index - 1) if index > 0 else ""))
    wheel = jointed(body("Wheel", transform(-6.0, 3.0, 0.0, 0.5, 0.1, 0.5), shape="cylinder", mass=2.0),
                    kind="hinge", motorSpeed=90.0, motorForce=1000.0)
    lift = jointed(body("Lift", transform(-10.0, 1.0, 0.0, 0.5, 0.1, 0.5), mass=2.0),
                   kind="slider", hasLimits=True, minimum=0.0, maximum=2.0, motorSpeed=1.0, motorForce=1000.0)
    bob = jointed(body("Bob", transform(13.0, 10.0, 0.0, 0.2, 0.2, 0.2), shape="sphere", mass=1.0),
                  kind="distance", connectedAnchorX=10.0, connectedAnchorY=10.0)
    start(scene_of([door, wheel, lift, bob] + links))
    widest = 0.0
    hinge_drift = 0.0
    bob_drift = 0.0
    for _ in range(30):
        step(10)
        objects = {entry["name"]: entry for entry in command("list_objects")["data"]["objects"]}
        turn = objects["Door"]["rotation"]
        yaw = 2.0 * math.atan2(turn["y"], turn["w"])
        widest = max(widest, abs(math.degrees(yaw)))
        placed = objects["Door"]["position"]
        hinge = (placed[0] - 0.5 * math.cos(yaw), placed[2] + 0.5 * math.sin(yaw))
        hinge_drift = max(hinge_drift, math.hypot(hinge[0], hinge[1]), abs(placed[1] - 1.5))
        rope = math.dist(objects["Bob"]["position"], [10.0, 10.0, 0.0])
        bob_drift = max(bob_drift, abs(rope - 3.0))
    before = positions()
    step(60)
    after = positions()
    wheel_state = component_of("Wheel", "Rigidbody")
    stop()
    names = ["Link %d" % index for index in range(10)]
    return {"doorWidestDegrees": round(widest, 2), "doorLimit": 90.0,
            "doorHingeMillimetresFromItsPlace": round(hinge_drift * 1000.0, 2),
            "chainBottomHeight": round(after["Link 9"][1], 4), "chainBottomExpected": 5.25,
            "chainSidewaysMillimetres": round(max(abs(after[name][0] - 6.0) for name in names) * 1000.0, 2),
            "chainMillimetresMovedInLastSecond": round(max(math.dist(before[name], after[name]) for name in names) * 1000.0, 3),
            "wheelRadiansASecond": wheel_state.get("angularVelocityY"), "wheelExpected": round(math.radians(90.0), 4),
            "liftHeight": round(after["Lift"][1], 4), "liftExpected": 3.0,
            "ropeMillimetresFromThreeMetres": round(bob_drift * 1000.0, 2)}


def walker():
    """CharacterControllers walked along +X at 2 m/s by Walker (the project's src/behaviours), each in a
    lane of its own: up a 30 degree ramp and not a 50 degree one, up a 20 cm step and not a 60 cm one,
    into a 1 kg box, which it pushes; and one that stands, and jumps."""
    def character(name, x, z):
        return {"name": name, "components": [
            {"type": "Transform", "x": x, "y": 0.95, "z": z, "scaleX": 0.3, "scaleY": 0.9, "scaleZ": 0.3},
            {"type": "MeshRenderer", "mesh": "cube.obj", "color": "#FFFFFF"},
            {"type": "CharacterController"}, {"type": "Behaviour", "name": "Walker"}]}

    def ramp_at(name, z, degrees):
        angle = math.radians(degrees)
        return body(name, transform(3.0 * math.cos(angle), 3.0 * math.sin(angle) - 0.1 * math.cos(angle), z,
                                    3.0, 0.1, 1.0, degrees), colour="#808080")
    scene = scene_of([
        ramp_at("Ramp 30", 0.0, 30.0), character("On 30", -1.5, 0.0),
        ramp_at("Ramp 50", 4.0, 50.0), character("On 50", -1.5, 4.0),
        body("Step 20", transform(2.0, 0.1, 8.0, 1.0, 0.1, 1.0), colour="#808080"), character("At 20", -1.5, 8.0),
        body("Step 60", transform(2.0, 0.3, 12.0, 1.0, 0.3, 1.0), colour="#808080"), character("At 60", -1.5, 12.0),
        body("Pushed", transform(0.5, 0.25, 16.0, 0.25, 0.25, 0.25), mass=1.0), character("Pusher", -1.5, 16.0),
        character("Jumper", -1.5, 20.0)])
    scene["version"] = 3
    start(scene)
    step(50)
    standing = positions()["Jumper"][1]
    grounded = component_of("Jumper", "MeshRenderer").get("color")
    step(30)
    jumping = positions()["Jumper"][1]
    airborne = component_of("Jumper", "MeshRenderer").get("color")
    step(70)
    placed = positions()
    step(60)
    landed = positions()["Jumper"][1]
    stop()
    return {"on30Height": round(placed["On 30"][1], 3), "on30Expected": "climbing: over 2.0",
            "on50": [round(placed["On 50"][0], 3), round(placed["On 50"][1], 3)],
            "on50Expected": "stopped at its foot: x under 0.5, height under 1.3",
            "at20": [round(placed["At 20"][0], 3), round(placed["At 20"][1], 3)],
            "at20Expected": "on the step: x over 1.2, height about 1.12",
            "at60": [round(placed["At 60"][0], 3), round(placed["At 60"][1], 3)],
            "at60Expected": "stopped by it: x about 0.68, height about 0.92",
            "pushedBoxX": round(placed["Pushed"][0], 3), "pushedExpected": "pushed on from 0.5",
            "standingHeight": round(standing, 3), "standingExpected": "0.9 and its padding of 0.02",
            "grounded": grounded, "jumpHeightAfterAThirdOfASecond": round(jumping, 3), "airborne": airborne,
            "landedHeight": round(landed, 3)}


def car(name, x, y, z):
    """A chassis 1.8 by 0.6 by 4 m of 1,200 kg with a Vehicle and Driver, and four wheels of radius 0.35
    as its children, the front pair (toward -Z) steering."""
    chassis = body(name, transform(x, y, z, 0.9, 0.3, 2.0), mass=1200.0, colour="#C03030")
    chassis["components"].append({"type": "Vehicle"})
    chassis["components"].append({"type": "Behaviour", "name": "Driver"})
    made = [chassis]
    for index, (side, along) in enumerate(((-1.0, -0.7), (1.0, -0.7), (-1.0, 0.7), (1.0, 0.7))):
        made.append({"name": "%s wheel %d" % (name, index), "components": [
            {"type": "Transform", "parent": name, "x": side, "y": -1.0, "z": along,
             "scaleX": 0.1 / 0.9, "scaleY": 0.35 / 0.3, "scaleZ": 0.35 / 2.0},
            {"type": "MeshRenderer", "mesh": "sphere.obj", "color": "#202020"},
            {"type": "Wheel", "radius": 0.35, "width": 0.2, "steers": along < 0.0}]})
    return made


def drive():
    """A car on full throttle on level ground for 2 s; another braked from then on."""
    scene = scene_of(car("Car", 0.0, 1.0, 30.0) + car("Braker", 8.0, 1.0, 30.0))
    scene["version"] = 3
    start(scene)
    step(120)
    cruising = positions()
    speed = (cruising["Car"][2], )
    step(1)
    after = positions()
    step(179)
    placed = positions()
    step(60)
    later = positions()
    stop()
    wheel_heights = [round(cruising["Car wheel %d" % index][1], 3) for index in range(4)]
    return {"carTravelledAheadAfter2s": round(30.0 - cruising["Car"][2], 2),
            "carMetresASecondThen": round((cruising["Car"][2] - after["Car"][2]) * 60.0, 2),
            "carSidewaysMetres": round(abs(cruising["Car"][0]), 3), "carHeight": round(cruising["Car"][1], 3),
            "wheelCentreHeights": wheel_heights, "wheelExpected": 0.35,
            "brakerTravelledBeforeBraking": round(30.0 - cruising["Braker"][2], 2),
            "brakerTravelledInAll": round(30.0 - placed["Braker"][2], 2),
            "brakerMetresMovedInItsLastSecond": round(math.dist(placed["Braker"], later["Braker"]), 4),
            "expected": "ahead along -Z, straight, wheels on the ground, the braked car stopped"}


def drive_dunes():
    """A car circling at 4 m/s on Game.cpp's dunes for a minute: it stays on them, upright, its wheels'
    centres their radius above the ground the samples say (the centres, not the contacts: on a slope
    the two differ by the slope)."""
    scene = scene_of(dunes_object() + car("Circler", 0.0, 4.2, 0.0), with_ground=False)
    scene["version"] = 3
    start(scene)
    clearances = []
    farthest = 0.0
    worst_wheel = 0.0
    least_upright = 1.0
    travelled = 0.0
    last = None
    for sample in range(60):
        step(60)
        objects = {entry["name"]: entry for entry in command("list_objects")["data"]["objects"]}
        chassis = objects["Circler"]["position"]
        turn = objects["Circler"]["rotation"]
        least_upright = min(least_upright, 1.0 - 2.0 * (turn["x"] ** 2 + turn["z"] ** 2))
        farthest = max(farthest, abs(chassis[0]), abs(chassis[2]))
        if last is not None:
            travelled += math.dist(last, chassis)
        last = chassis
        if sample >= 2:
            clearances.append(chassis[1] - dune_height(chassis[0], chassis[2]))
            for index in range(4):
                wheel = objects["Circler wheel %d" % index]["position"]
                worst_wheel = max(worst_wheel, abs(wheel[1] - 0.35 - dune_height(wheel[0], wheel[2])))
    stop()
    return {"metresDriven": round(travelled, 1), "farthestFromTheMiddle": round(farthest, 1), "fieldReach": 32.0,
            "chassisClearance": [round(min(clearances), 3), round(max(clearances), 3)],
            "leastUpright": round(least_upright, 3),
            "worstWheelCentreMillimetresFromRadiusAboveTheGround": round(worst_wheel * 1000.0, 1),
            "expected": "driving, inside the field, upright, above the ground throughout"}


def bounce():
    """A ball of restitution 0.6 dropped three metres: how high it comes back."""
    start(scene_of([body("Ball", transform(0.0, 3.25, 0.0, 0.25, 0.25, 0.25), shape="sphere", restitution=0.6,
                         mass=1.0)]))
    # It lands near step 47 and is at its highest some 28 steps on: read
    # round the landing in tens, and every step where the top is.
    heights = []
    step(40)
    for _ in range(2):
        step(10)
        heights.append(positions()["Ball"][1] - 0.25)
    for _ in range(40):
        step(1)
        heights.append(positions()["Ball"][1] - 0.25)
    stop()
    rebound = max(heights[1:])
    return {"reboundOverDrop": round(rebound / 3.0, 4), "expected": 0.36}


def pile_scene(count):
    bodies = []
    for index in range(count):
        layer = index // 25
        row = (index // 5) % 5
        column = index % 5
        bodies.append(body("Box %d" % index,
                           transform((column - 2) * 0.62 + 0.03 * (layer % 3), 0.5 + layer * 0.62,
                                     (row - 2) * 0.62 + 0.03 * (layer % 2), 0.25, 0.25, 0.25), mass=1.0))
    return scene_of(bodies)


def pile(count, steps):
    """`count` half-metre boxes dropped in 5 by 5 columns: what a substep costs."""
    start(pile_scene(count))
    row = timing_row(measure(steps))
    stop()
    row["steps"] = steps
    return row


def statics(count, steps):
    """`count` boxes nothing moves, in a grid, and one that falls among them: what walls cost."""
    side = int(math.ceil(math.sqrt(count)))
    bodies = [body("Wall %d" % index, transform((index % side) * 3.0, 0.5, (index // side) * 3.0, 0.5, 0.5, 0.5),
                   colour="#808080") for index in range(count)]
    bodies.append(body("Faller", transform(1.5, 3.0, 1.5, 0.25, 0.25, 0.25), mass=1.0))
    start(scene_of(bodies))
    row = timing_row(measure(steps))
    stop()
    row["steps"] = steps
    return row


def twice():
    """The same 120 steps of 200 boxes, twice over: one hash, or the step is not deterministic."""
    hashes = []
    for _ in range(2):
        start(pile_scene(200))
        hashes.append(measure(120).get("hash"))
        stop()
    return {"hashes": hashes, "equal": hashes[0] == hashes[1], "expected": True}


def game(name, arguments=None):
    """One of the fixtures project's own commands (Game.cpp), its data."""
    answer = command("game_" + name, arguments or {})
    data = answer.get("data", {})
    data["ok"] = answer.get("ok")
    return data


def tile_height(tile, x, z):
    """A tile's ground as Game.cpp's DescribeTile makes it, from its 16-bit samples, between them as the
    renderer's HeightAt has a heightfield's (bilinear)."""
    lowest = tile.get("lowest", 0.0)
    span = tile.get("range", 10.0)
    metres = tile.get("metres", 0.5)

    def sample(column, row):
        world_x = tile.get("originX", 0.0) + metres * column
        world_z = tile.get("originZ", 0.0) + metres * row
        shape = tile.get("shape", "plane")
        height = tile.get("height", 2.0) + tile.get("slopeX", 0.0) * world_x + tile.get("slopeZ", 0.0) * world_z
        if shape == "bowl":
            across_x = world_x - tile.get("centreX", 0.0)
            across_z = world_z - tile.get("centreZ", 0.0)
            height = tile.get("height", 2.0) + 0.5 * tile.get("curvature", 0.05) * (across_x ** 2 + across_z ** 2)
        elif shape == "dunes":
            height = 3.0 + 1.5 * math.sin(0.35 * world_x) * math.cos(0.3 * world_z)
        share = min(max((height - lowest) / span, 0.0), 1.0)
        return lowest + span * math.floor(share * 65535.0 + 0.5) / 65535.0
    column = (x - tile.get("originX", 0.0)) / metres
    row = (z - tile.get("originZ", 0.0)) / metres
    left = int(math.floor(column))
    top = int(math.floor(row))
    across = column - left
    down = row - top
    return ((sample(left, top) * (1 - across) + sample(left + 1, top) * across) * (1 - down) +
            (sample(left, top + 1) * (1 - across) + sample(left + 1, top + 1) * across) * down)


def free(made, **fields):
    """A body's Rigidbody given more fields: no gravity, a velocity."""
    made["components"][-1].update(fields)
    return made


def tile_rest():
    """Ground tiles a game handed over (E94). Four hundred rays straight down meet a bowl of 161 by 161
    samples and dunes of 321 by 321, 10 cm between samples, where their samples say the ground is. And
    on five tiles 8 m a side (level, a bowl and a slope of 1 in 50, at 10 cm and at 50 cm between
    samples) a ball of 30 cm dropped 1.7 m, one set down half a millimetre above the ground and a box
    dropped 1.7 m: how deep in the samples' ground each comes to rest, in millimetres."""
    bowl = {"originX": -8.0, "originZ": -30.0, "samples": 161, "metres": 0.1, "shape": "bowl", "height": 2.0,
            "curvature": 0.05, "centreZ": -22.0}
    dunes = {"originX": 20.0, "originZ": -50.0, "samples": 321, "metres": 0.1, "shape": "dunes"}
    small = {
        "level, 10 cm": {"originX": 0.0, "originZ": -4.0, "samples": 81, "metres": 0.1, "height": 2.0},
        "level, 50 cm": {"originX": 20.0, "originZ": -4.0, "samples": 17, "metres": 0.5, "height": 2.0},
        "bowl, 50 cm": {"originX": 40.0, "originZ": -4.0, "samples": 17, "metres": 0.5, "shape": "bowl", "height": 2.0,
                        "curvature": 0.05, "centreX": 44.0},
        "bowl, 10 cm": {"originX": 60.0, "originZ": -4.0, "samples": 81, "metres": 0.1, "shape": "bowl", "height": 2.0,
                        "curvature": 0.05, "centreX": 64.0},
        "slope, 10 cm": {"originX": 80.0, "originZ": -4.0, "samples": 81, "metres": 0.1, "height": 0.0, "slopeX": 0.02},
    }
    kinds = (("ball dropped", 0.3, 0.3, 1.7), ("ball set down", 0.3, 3.0, 0.0005), ("box dropped", 0.25, 1.5, 1.7))
    bodies = []
    for name, tile in small.items():
        for kind, half, across, drop in kinds:
            x = tile["originX"] + 4.0 + across
            made = body("%s: %s" % (name, kind), transform(x, tile_height(tile, x, 0.4) + half + drop, 0.4, half, half, half),
                        shape="sphere" if kind.startswith("ball") else "box", mass=1.0)
            bodies.append(free(made, linearDamping=0.8))
    start(scene_of(bodies, with_ground=False))
    game("tile_add", bowl)
    game("tile_add", dunes)
    for tile in small.values():
        game("tile_add", tile)

    # The same points every run: a small generator of its own.
    seed = 12345
    worst_ray = 0.0
    for tile in (bowl, dunes):
        reach = tile["metres"] * (tile["samples"] - 1)
        for _ in range(200):
            seed = (seed * 1103515245 + 12345) % (1 << 31)
            x = tile["originX"] + 0.05 + (reach - 0.1) * (seed / float(1 << 31))
            seed = (seed * 1103515245 + 12345) % (1 << 31)
            z = tile["originZ"] + 0.05 + (reach - 0.1) * (seed / float(1 << 31))
            met = game("cast", {"kind": "ray", "origin": [x, 15.0, z], "direction": [0.0, -1.0, 0.0]})
            worst_ray = max(worst_ray, abs(met["point"][1] - tile_height(tile, x, z)) if met.get("tile") else 1000.0)
    step(900)
    before = positions()
    step(60)
    after = positions()
    state = command("get_state")["data"]["game"]["physics"]
    stop()

    depths = {}
    for name, tile in small.items():
        depths[name] = {}
        for kind, half, _, _ in kinds:
            placed = after["%s: %s" % (name, kind)]
            depths[name][kind] = round((tile_height(tile, placed[0], placed[2]) - (placed[1] - half)) * 1000.0, 2)
    return {"raysWorstMillimetresFromTheSamplesGround": round(worst_ray * 1000.0, 3), "rays": 400,
            "millimetresIntoTheGroundAtRest": depths,
            "millimetresMovedInLastSecondOffTheSlope": round(
                max(math.dist(before[name], after[name]) for name in after
                    if name in before and ":" in name and not name.startswith("slope")) * 1000.0, 3),
            "groundTiles": state.get("groundTiles"),
            "expected": "the rays within 1 mm; the bodies at rest (the slope's balls roll on, slowly)"}


def tile_pit():
    """A box at rest on a level tile at 2 m; the rectangle under it lowered by 1.5 m: it falls into it."""
    tile = {"originX": -8.0, "originZ": -8.0, "samples": 33, "metres": 0.5, "height": 2.0}
    start(scene_of([body("Box", transform(0.0, 2.25, 0.0, 0.25, 0.25, 0.25), mass=1.0)], with_ground=False))
    game("tile_add", tile)
    step(100)
    resting = positions()["Box"][1]
    asleep = not game("body", {"object": "Box"}).get("isAwake")
    game("tile_lower", {"tile": 0, "minX": 10, "minZ": 10, "maxX": 22, "maxZ": 22, "metres": 1.5})
    step(200)
    fallen = positions()["Box"][1]
    stop()
    return {"restingHeight": round(resting, 4), "restingExpected": 2.25, "asleepBeforeTheWrite": asleep,
            "heightAfterTheRectangleWasLowered": round(fallen, 4), "fallenExpected": 0.75}


def tile_seam():
    """Two tiles side by side that share the row of samples at x = 0, level and then on one slope of
    1 in 20: a ball rolled across the seam at 3 m/s, and a box slid across it with no friction, each
    read at every step round the crossing. How far each leaves the plane, and what the crossing does
    to its speed, against the same read a metre before the seam."""
    rows = {}
    for label, slope in (("level", 0.0), ("slope", 0.05)):
        left = {"originX": -16.0, "originZ": -8.0, "samples": 161, "metres": 0.1, "height": 3.0, "slopeX": slope,
                "friction": 0.0}
        right = dict(left, originX=0.0)
        cosine = 1.0 / math.sqrt(1.0 + slope * slope)

        def above(placed):
            return (placed[1] - (3.0 + slope * placed[0])) * cosine
        ball = free(body("Ball", transform(-2.5, 3.0 + slope * -2.5 + 0.3 / cosine, -2.0, 0.3, 0.3, 0.3),
                         shape="sphere", mass=1.0), velocityX=3.0, angularVelocityZ=-10.0)
        box = free(body("Box", transform(-2.5, 3.0 + slope * -2.5 + 0.25 / cosine, 2.0, 0.25, 0.25, 0.25,
                                         math.degrees(math.atan(slope))), mass=1.0), velocityX=3.0)
        box["components"][2]["friction"] = 0.0
        ball["components"][2]["friction"] = 0.0
        start(scene_of([ball, box], with_ground=False))
        game("tile_add", left)
        game("tile_add", right)
        step(20)
        readings = {"Ball": [], "Box": []}
        for _ in range(60):
            step(1)
            for name in readings:
                read = game("body", {"object": name})
                readings[name].append((read["position"], read["velocity"]))
        stop()

        def summary(name, half):
            before = [entry for entry in readings[name] if entry[0][0] < -0.6]
            across = [entry for entry in readings[name] if -0.6 <= entry[0][0] <= 0.6]
            def worst(entries):
                return max(abs(above(position) - half) for position, _ in entries) * 1000.0 if entries else None
            def normal_speed(entries):
                return max(abs((velocity[1] - slope * velocity[0]) * cosine) for _, velocity in entries) if entries else None
            return {"stepsRoundTheSeam": len(across), "endsAtX": round(readings[name][-1][0][0], 3),
                    "millimetresOffThePlaneBefore": round(worst(before), 3),
                    "millimetresOffThePlaneAtTheSeam": round(worst(across), 3),
                    "speedOffThePlaneBefore": round(normal_speed(before), 4),
                    "speedOffThePlaneAtTheSeam": round(normal_speed(across), 4)}
        rows[label] = {"ball": summary("Ball", 0.3), "box": summary("Box", 0.25)}
    rows["expected"] = "the seam's numbers no worse than the ones before it"
    return rows


def tile_walk():
    """What is not a rigid body, on tiles: a character walked at 2 m/s (Walker) across the row two level
    tiles share and another over dunes, 10 cm between samples, and a car (Driver) driven across such a
    row at full throttle. The character's speed and height over the ground, step by step; the car's
    height and its speed up and down, round the seam and before it."""
    def character(name, x, y, z):
        return {"name": name, "components": [
            {"type": "Transform", "x": x, "y": y, "z": z, "scaleX": 0.3, "scaleY": 0.9, "scaleZ": 0.3},
            {"type": "MeshRenderer", "mesh": "cube.obj", "color": "#FFFFFF"},
            {"type": "CharacterController"}, {"type": "Behaviour", "name": "Walker"}]}
    level = {"originX": -16.0, "originZ": -8.0, "samples": 161, "metres": 0.1, "height": 0.0}
    dunes = {"originX": 20.0, "originZ": -8.0, "samples": 161, "metres": 0.1, "shape": "dunes"}
    road = {"originX": -8.0, "originZ": 24.0, "samples": 161, "metres": 0.1, "height": 0.0}
    scene = scene_of([character("Crosser", -2.0, 0.92, 0.0), character("Climber", 22.0, tile_height(dunes, 22.0, 0.0) + 0.92, 0.0)] +
                     car("Car", 0.0, 1.0, 46.0), with_ground=False)
    scene["version"] = 3
    start(scene)
    game("tile_add", level)
    game("tile_add", dict(level, originX=0.0))
    game("tile_add", dunes)
    game("tile_add", road)
    game("tile_add", dict(road, originZ=40.0))
    step(20)
    last = positions()
    walked = {"Crosser": [], "Climber": []}
    driven = []
    colours = set()
    for _ in range(160):
        step(1)
        now = positions()
        for name, tile in (("Crosser", level if now["Crosser"][0] < 0.0 else dict(level, originX=0.0)), ("Climber", dunes)):
            walked[name].append((now[name][0], (now[name][0] - last[name][0]) * 60.0,
                                 now[name][1] - tile_height(tile, now[name][0], now[name][2])))
        driven.append((now["Car"][2], now["Car"][1], (now["Car"][1] - last["Car"][1]) * 60.0))
        colours.add(component_of("Crosser", "MeshRenderer").get("color"))
        last = now
    stop()

    def walk(entries):
        return {"metresASecond": [round(min(entry[1] for entry in entries), 3), round(max(entry[1] for entry in entries), 3)],
                "heightOverTheGround": [round(min(entry[2] for entry in entries), 4), round(max(entry[2] for entry in entries), 4)]}
    seam = [entry for entry in walked["Crosser"] if -0.5 <= entry[0] <= 0.5]
    before = [entry for entry in walked["Crosser"] if entry[0] < -0.5]
    car_seam = [entry for entry in driven if 39.0 <= entry[0] <= 41.0]
    car_before = [entry for entry in driven if 41.0 < entry[0] <= 44.0]
    return {"crosserBeforeTheSeam": walk(before), "crosserAtTheSeam": walk(seam), "crosserEndsAtX": round(walked["Crosser"][-1][0], 3),
            "crosserGrounded": sorted(colours), "climberOnTheDunes": walk(walked["Climber"][20:]),
            "carStepsAtTheSeam": len(car_seam), "carEndsAtZ": round(driven[-1][0], 2),
            "carMillimetresUpAndDownBeforeTheSeam": round((max(e[1] for e in car_before) - min(e[1] for e in car_before)) * 1000.0, 2),
            "carMillimetresUpAndDownAtTheSeam": round((max(e[1] for e in car_seam) - min(e[1] for e in car_seam)) * 1000.0, 2),
            "expected": "2 m/s and one height throughout for the walker on the level; the car no rougher at the seam"}


def tile_costs():
    """A tile of 321 by 321 samples 10 cm apart (a Sands chunk): made, written whole, written by a 10 by
    10 rectangle and let go, in microseconds (the median of 20); and what a substep costs with a ball and
    a box come to rest on one, and with forty standing."""
    chunk = {"samples": 321, "metres": 0.1, "shape": "dunes", "originX": -16.0, "originZ": -16.0}
    start(scene_of([free(body("Ball", transform(1.0, 6.0, 1.0, 0.3, 0.3, 0.3), shape="sphere", mass=1.0),
                         linearDamping=0.8),
                    body("Box", transform(-3.0, 6.0, 2.0, 0.25, 0.25, 0.25), mass=1.0)], with_ground=False))
    costs = game("tile_costs", dict(chunk, rounds=20))
    game("tile_add", chunk)
    step(30)
    falling = timing_row(measure(60))
    step(600)
    resting = timing_row(measure(120))
    for index in range(39):
        game("tile_add", dict(chunk, originX=-16.0 + 32.0 * ((index + 1) % 8), originZ=-16.0 + 32.0 * ((index + 1) // 8)))
    game("wake", {"object": "Ball"})
    game("wake", {"object": "Box"})
    game("impulse", {"object": "Ball", "impulse": [1.0, 0.0, 0.5]})
    forty = timing_row(measure(120))
    stop()
    return {"madeMicroseconds": round(costs.get("madeMicroseconds", 0.0), 1),
            "writtenWholeMicroseconds": round(costs.get("writtenWholeMicroseconds", 0.0), 1),
            "writtenTenByTenMicroseconds": round(costs.get("writtenTenByTenMicroseconds", 0.0), 1),
            "letGoMicroseconds": round(costs.get("letGoMicroseconds", 0.0), 1),
            "substepWhileLanding": falling["stepMicroseconds"], "substepAtRest": resting["stepMicroseconds"],
            "substepWithFortyTilesAndTheBallRolling": forty["stepMicroseconds"],
            "syncWithFortyTiles": forty["syncMicroseconds"]}


def tile_churn(rounds=1000):
    """Forty tiles of 321 by 321 made and let go a thousand times: the process's memory before, after the
    first round and after the last."""
    start(scene_of([], with_ground=False))
    told = game("tile_churn", {"samples": 321, "metres": 0.1, "shape": "dunes", "tiles": 40, "rounds": rounds})
    stop()
    return {key: (round(value, 2) if isinstance(value, float) else value) for key, value in told.items() if key != "ok"}


def hold():
    """A ball falling with nothing under it; at its 30th step the game holds the bodies for 60 frames,
    then lets go. Held, its frames go on and nothing is stepped; let go, the next step is the 31st of
    the same fall. Then the same hold with the run going on at the frame rate for two seconds."""
    start(scene_of([body("Faller", transform(0.0, 50.0, 0.0, 0.5, 0.5, 0.5), mass=1.0)], with_ground=False))
    library = command("get_state").get("data", {}).get("game", {}).get("physics", {}).get("library", {})
    parts = int(library.get("collisionSteps", 1))

    def fallen(steps):
        height = 50.0
        speed = 0.0
        for _ in range(steps * parts):
            speed -= GRAVITY * STEP / parts
            height += speed * STEP / parts
        return height
    step(30)
    at_the_hold = game("body", {"object": "Faller"})
    game("hold", {"held": True})
    frames_before = game("touches")["frames"]
    counted_before = command("get_state")["data"]["game"]["physics"]["sinceStart"]["substeps"]
    window = measure(60)
    state = command("get_state")["data"]["game"]["physics"]
    held = game("body", {"object": "Faller"})
    frames_after = game("touches")["frames"]
    game("hold", {"held": False})
    step(1)
    let_go = game("body", {"object": "Faller"})

    # And at the frame rate: held, the run let go on for two seconds of frames.
    import time
    game("hold", {"held": True})
    running_before = command("get_state")["data"]["game"]["physics"]["sinceStart"]
    frames_running_before = game("touches")["frames"]
    command("resume")
    time.sleep(2.0)
    command("pause")
    running_after = command("get_state")["data"]["game"]["physics"]["sinceStart"]
    frames_running_after = game("touches")["frames"]
    still = game("body", {"object": "Faller"})
    game("hold", {"held": False})
    step(1)
    after_the_frames = game("body", {"object": "Faller"})
    stop()
    return {"framesWhileHeld": frames_after - frames_before, "substepsWhileHeld": window.get("substeps"),
            "substepsCountedWhileHeld": state["sinceStart"]["substeps"] - counted_before,
            "saidHeld": state.get("held"),
            "millimetresMovedWhileHeld": round(math.dist(at_the_hold["position"], held["position"]) * 1000.0, 6),
            "drawnMillimetresFromTheBody": round(math.dist(held["drawn"], held["position"]) * 1000.0, 6),
            "millimetresFromThe31stStepOfTheFall": round(abs(let_go["position"][1] - fallen(31)) * 1000.0, 4),
            "atTheFrameRate": {"frames": frames_running_after - frames_running_before,
                               "substeps": running_after["substeps"] - running_before["substeps"],
                               "millimetresMoved": round(math.dist(let_go["position"], still["position"]) * 1000.0, 6),
                               "millimetresFromThe32ndStepOfTheFall":
                                   round(abs(after_the_frames["position"][1] - fallen(32)) * 1000.0, 4)},
            "expected": "60 frames and no substep, not moved, then the next step of the same fall within 0.1 mm"}


def place():
    """A body put somewhere with its velocities (PlaceBody): there and at them before the call returns,
    and going on at them. A kinematic platform placed 2.2 m on, past a box, is put there, not sent
    there: the box standing in between is not touched. A platform sent 30 cm into a box by a Transform
    written (set_transform) strikes it, as a kinematic body's write always did."""
    scene = scene_of([
        free(body("Placed", transform(0.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=2.0), useGravity=False, angularDamping=0.0),
        body("Platform", transform(-1.0, 0.5, 8.0, 0.5, 0.5, 0.5), colour="#808080"),
        body("Bystander", transform(0.0, 0.25, 8.0, 0.25, 0.25, 0.25), mass=1.0),
        body("Sent", transform(-0.8, 0.5, 14.0, 0.5, 0.5, 0.5), colour="#808080"),
        body("Swept", transform(0.0, 0.25, 14.0, 0.25, 0.25, 0.25), mass=1.0)])
    for entity in scene["entities"]:
        if entity["name"] in ("Platform", "Sent"):
            entity["components"].append({"type": "Rigidbody", "isKinematic": True})
    start(scene)
    step(30)
    game("place", {"object": "Placed", "position": [5.0, 3.0, 0.0], "velocity": [2.0, 0.0, 0.5],
                   "angularVelocity": [0.0, 1.5, 0.0]})
    at_once = game("body", {"object": "Placed"})
    game("place", {"object": "Platform", "position": [1.2, 0.5, 8.0]})
    command("set_transform", {"object": "Sent", "position": [-0.5, 0.5, 14.0]})
    step(60)
    later = game("body", {"object": "Placed"})
    placed = positions()
    stop()
    return {"atOnce": {"position": [round(value, 4) for value in at_once["position"]],
                       "velocity": [round(value, 4) for value in at_once["velocity"]],
                       "drawn": [round(value, 4) for value in at_once["drawn"]]},
            "afterASecond": [round(value, 4) for value in later["position"]], "afterASecondExpected": [7.0, 3.0, 0.5],
            "angularVelocityAfterASecond": round(later["angularVelocity"][1], 4), "angularExpected": 1.5,
            "platformX": round(placed["Platform"][0], 4), "bystanderX": round(placed["Bystander"][0], 4),
            "bystanderExpected": "0.0: not pushed",
            "sentX": round(placed["Sent"][0], 4), "sweptX": round(placed["Swept"][0], 4),
            "sweptExpected": "struck by the platform that was sent: far from 0.0"}


def push():
    """An impulse of 6 kg m/s on 2 kg by its handle: 3 m/s. A force of 8 N on 4 kg and a torque of 0.5 N m
    about Y on its box of half a metre, given each frame for a second: 2 m/s and 3 rad/s, and no faster
    after the frames are over."""
    scene = scene_of([body("Kicked", transform(0.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=2.0),
                      body("Thrust", transform(0.0, 8.0, 0.0, 0.25, 0.25, 0.25), mass=4.0)], with_ground=False)
    for entity in scene["entities"]:
        for component in entity["components"]:
            if component["type"] == "Rigidbody":
                component.update({"useGravity": False, "angularDamping": 0.0})
    start(scene)
    step(2)
    game("impulse", {"object": "Kicked", "impulse": [6.0, 0.0, 0.0]})
    game("push", {"object": "Thrust", "force": [8.0, 0.0, 0.0], "torque": [0.0, 0.5, 0.0], "frames": 60})
    step(1)
    kicked = game("body", {"object": "Kicked"})
    step(59)
    thrust = game("body", {"object": "Thrust"})
    step(30)
    later = game("body", {"object": "Thrust"})
    stop()
    inertia = 4.0 * (0.5 ** 2 + 0.5 ** 2) / 12.0
    return {"kickedVelocityX": round(kicked["velocity"][0], 4), "kickedExpected": 3.0,
            "thrustVelocityX": round(thrust["velocity"][0], 4), "thrustExpected": 2.0,
            "thrustAngularVelocityY": round(thrust["angularVelocity"][1], 4), "angularExpected": round(0.5 / inertia, 4),
            "thrustVelocityXHalfASecondLater": round(later["velocity"][0], 4), "laterExpected": 2.0}


def sleeper():
    """A falling box put to sleep by its handle stands in the air; woken, it falls again from rest. A box
    at rest on the ground made kinematic and dynamic again is the same body: its touch with the ground
    is not told a second time. A box in the air made kinematic stands, and falls when made dynamic."""
    start(scene_of([body("Sleeper", transform(0.0, 20.0, 0.0, 0.25, 0.25, 0.25), mass=1.0),
                    body("Rester", transform(4.0, 0.25, 0.0, 0.25, 0.25, 0.25), mass=1.0),
                    body("Hanger", transform(8.0, 20.0, 0.0, 0.25, 0.25, 0.25), mass=1.0)]))
    step(30)
    game("sleep", {"object": "Sleeper"})
    slept = game("body", {"object": "Sleeper"})
    step(30)
    asleep = game("body", {"object": "Sleeper"})
    game("wake", {"object": "Sleeper"})
    step(30)
    woken = game("body", {"object": "Sleeper"})

    told_at_first = [touch for touch in game("touches")["touches"] if "Rester" in (touch["first"], touch["second"])]
    game("kinematic", {"object": "Rester", "kinematic": True})
    game("kinematic", {"object": "Hanger", "kinematic": True})
    step(30)
    hanging = game("body", {"object": "Hanger"})
    kinematic_fields = component_of("Rester", "Rigidbody")
    game("kinematic", {"object": "Rester", "kinematic": False})
    game("kinematic", {"object": "Hanger", "kinematic": False})
    step(30)
    dropped = game("body", {"object": "Hanger"})
    rester = game("body", {"object": "Rester"})
    told_again = [touch for touch in game("touches")["touches"] if "Rester" in (touch["first"], touch["second"])]
    stop()
    return {"sleeperAwakeAfterSleep": slept.get("isAwake"),
            "millimetresMovedAsleepInHalfASecond": round(math.dist(slept["position"], asleep["position"]) * 1000.0, 6),
            "metresFallenInHalfASecondOnceWoken": round(asleep["position"][1] - woken["position"][1], 4),
            "wokenExpected": round(0.5 * GRAVITY * 0.25 + 0.5 * GRAVITY * 0.5 / 120.0, 4),
            "resterTouchesToldAtFirst": len(told_at_first), "resterIsKinematic": kinematic_fields.get("isKinematic"),
            "resterTouchesToldAgainAfterKinematicAndBack": len(told_again), "resterHeight": round(rester["position"][1], 4),
            "hangerMillimetresMovedWhileKinematic": round(
                math.dist(hanging["position"], game_free_fall_start(hanging)) * 1000.0, 6),
            "hangerMetresFallenOnceDynamic": round(hanging["position"][1] - dropped["position"][1], 4),
            "expected": "asleep and still; falling once woken; one touch at first and none again; standing, then falling"}


def game_free_fall_start(reading):
    """Where the Hanger was made kinematic is where it stands while it is: its own reading."""
    return reading["position"]


def casts():
    """The questions answered by handle (E96), against numbers worked out by hand: a ray, a ball and a
    box straight down from 5 m onto a box whose top is at 1.5; the same ray with that box left out,
    onto the ground; a ray that asks of an empty layer; a ray onto a tile sloped 1 in 2; a ball's
    overlaps, and the same with the box left out."""
    scene = scene_of([body("Target", transform(0.0, 1.0, 0.0, 0.5, 0.5, 0.5))])
    scene["version"] = 3
    scene["physics"] = {"layers": ["Ghosts"]}
    start(scene)
    tile = {"originX": 20.0, "originZ": -4.0, "samples": 33, "metres": 0.25, "height": 0.0, "slopeX": 0.5,
            "lowest": 0.0, "range": 20.0}
    game("tile_add", tile)
    step(2)

    def ask(arguments):
        answer = game("cast", arguments)
        if not answer.get("met"):
            return {"met": False}
        return {"object": answer["object"], "tile": answer["tile"], "distance": round(answer["distance"], 4),
                "point": [round(value, 4) for value in answer["point"]],
                "normal": [round(value, 4) for value in answer["normal"]]}
    down = {"origin": [0.0, 5.0, 0.0], "direction": [0.0, -1.0, 0.0]}
    slope_length = math.sqrt(1.0 + 0.25)
    row = {"ray": ask(dict(down, kind="ray")),
           "rayExpected": {"object": "Target", "distance": 3.5, "point": [0.0, 1.5, 0.0], "normal": [0.0, 1.0, 0.0]},
           "ball": ask(dict(down, kind="ball", radius=0.25)), "ballExpected": {"object": "Target", "distance": 3.25},
           "box": ask(dict(down, kind="box", halfExtents=[0.25, 0.25, 0.25])),
           "boxExpected": {"object": "Target", "distance": 3.25},
           "rayLeavingTheTargetOut": ask(dict(down, kind="ray", ignore="Target")),
           "leftOutExpected": {"object": "Ground", "distance": 5.0, "point": [0.0, 0.0, 0.0]},
           "rayOfAnEmptyLayer": ask(dict(down, kind="ray", layer="Ghosts")), "emptyLayerExpected": {"met": False},
           "rayOntoTheTile": ask({"kind": "ray", "origin": [24.1, 20.0, 1.1], "direction": [0.0, -1.0, 0.0]}),
           "tileExpected": {"tile": "tile:0", "distance": round(20.0 - tile_height(tile, 24.1, 1.1), 4),
                            "point": [24.1, round(tile_height(tile, 24.1, 1.1), 4), 1.1],
                            "normal": [round(-0.5 / slope_length, 4), round(1.0 / slope_length, 4), 0.0]},
           "overlaps": game("overlap", {"center": [0.0, 1.0, 0.0], "radius": 0.9})["met"],
           "overlapsExpected": ["Target"],
           "overlapsLeavingTheTargetOut": game("overlap", {"center": [0.0, 1.0, 0.0], "radius": 0.9,
                                                           "ignore": "Target"})["met"],
           "overlapsOnTheTile": game("overlap", {"center": [24.0, 12.0, 0.0], "halfExtents": [0.5, 0.5, 0.5]})["met"],
           "overlapsOnTheTileExpected": ["tile:0"]}
    stop()
    return row


def touches():
    """Two boxes with no gravity sent at each other at 3 and 2 m/s: told to the game once, with the speed
    they met at, the point between them and the direction from the first to the second. And a ball
    dropped 2 m onto a tile: told once, with the tile and the speed it landed at."""
    scene = scene_of([free(body("Left", transform(-2.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=1.0),
                           useGravity=False, velocityX=3.0),
                      free(body("Right", transform(2.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=1.0),
                           useGravity=False, velocityX=-2.0),
                      body("Ball", transform(30.0, 4.3, 0.0, 0.3, 0.3, 0.3), shape="sphere", mass=1.0)],
                     with_ground=False)
    scene["version"] = 3
    start(scene)
    game("tile_add", {"originX": 22.0, "originZ": -8.0, "samples": 33, "metres": 0.5, "height": 2.0})
    game("touches")
    step(120)
    told = game("touches")["touches"]
    step(60)
    later = game("touches")["touches"]
    stop()

    def of(first, second):
        # The first of a pair is the body the world made first, which is not the scene's order: either
        # way round here, the normal turned to run from `first` to `second`.
        found = []
        for touch in told:
            if {touch["first"], touch["second"]} != {first, second}:
                continue
            turn = 1.0 if touch["first"] == first else -1.0
            found.append({"frame": touch["frame"], "speed": round(touch["speed"], 3),
                          "point": [round(value, 3) for value in touch["point"]],
                          "normal": [round(turn * value, 3) + 0.0 for value in touch["normal"]]})
        return found
    # The ball falls 2 m to the tile at 2 m: v^2 = 2 g h, with the scene's own gravity of 9.81.
    return {"boxes": of("Left", "Right"), "boxesExpected": {"speed": 5.0, "normal": [1.0, 0.0, 0.0], "told": "once"},
            "ballOnTheTile": of("Ball", "tile:0"),
            "ballExpected": {"speed": round(math.sqrt(2.0 * 9.81 * 2.0), 3), "normal": [0.0, -1.0, 0.0], "told": "once"},
            "toldInAll": len(told), "toldInTheSecondAfter": len(later)}


def parents(children=3000):
    """Thirty roots, `children` objects parented below them three deep, 26 walls and a box at rest:
    what a substep's follow costs with no body moving (E98), and with one box falling."""
    bodies = [body("Wall %d" % index, transform(index * 3.0 - 40.0, 0.5, -20.0, 0.5, 0.5, 0.5), colour="#808080")
              for index in range(26)]
    bodies.append(body("Rester", transform(0.0, 0.25, 6.0, 0.25, 0.25, 0.25), mass=1.0))
    for root in range(30):
        bodies.append({"name": "Root %d" % root,
                       "components": [{"type": "Transform", "x": root * 2.0 - 30.0, "y": 1.0, "z": 20.0}]})
    for index in range(children):
        root = index % 30
        depth = (index // 30) % 3
        above = "Root %d" % root if depth == 0 else "Child %d" % (index - 30)
        bodies.append({"name": "Child %d" % index,
                       "components": [{"type": "Transform", "parent": above, "x": 0.1, "y": 0.2, "z": 0.0}]})
    start(scene_of(bodies))
    step(120)
    still = measure(120)
    game("place", {"object": "Rester", "position": [0.0, 30.0, 6.0]})
    falling = measure(60)
    stop()

    def part(data, name):
        summary = data.get(name) or {}
        return {key: round(summary.get(key, 0.0), 1) for key in ("median", "p95")}
    return {"children": children, "bodies": still.get("bodies"),
            "followMicrosecondsNothingMoving": part(still, "followMicroseconds"),
            "substepMicrosecondsNothingMoving": part(still, "substepMicroseconds"),
            "followMicrosecondsOneBoxFalling": part(falling, "followMicroseconds"),
            "substepMicrosecondsOneBoxFalling": part(falling, "substepMicroseconds")}


def machine(name, x, y, z, vehicle=None, wheel=None, mass=1200.0, half=(0.9, 0.3, 2.0), wheels_at=(1.0, 0.7),
            wheel_drop=0.3, radius=0.35, width=0.2, front=None, rear=None):
    """A chassis with a Vehicle and four Wheels and NO behaviour: driven by its handle (game_drive). The
    wheels hang `wheels_at` metres to each side and along it from its middle, `wheel_drop` below it, the
    front pair (toward -Z) steering; `vehicle` and `wheel` are more fields of each component, `front`
    and `rear` more of that axle's wheels alone."""
    chassis = body(name, transform(x, y, z, half[0], half[1], half[2]), mass=mass, colour="#C03030")
    made_vehicle = {"type": "Vehicle"}
    made_vehicle.update(vehicle or {})
    chassis["components"].append(made_vehicle)
    made = [chassis]
    for index, (side, along) in enumerate(((-1.0, -1.0), (1.0, -1.0), (-1.0, 1.0), (1.0, 1.0))):
        fields = {"type": "Wheel", "radius": radius, "width": width, "steers": along < 0.0}
        fields.update(wheel or {})
        fields.update((front if along < 0.0 else rear) or {})
        made.append({"name": "%s wheel %d" % (name, index), "components": [
            {"type": "Transform", "parent": name, "x": side * wheels_at[0] / half[0], "y": -wheel_drop / half[1],
             "z": along * wheels_at[1] / half[2],
             "scaleX": 0.5 * width / half[0], "scaleY": radius / half[1], "scaleZ": radius / half[2]},
            {"type": "MeshRenderer", "mesh": "sphere.obj", "color": "#202020"}, fields]})
    return made


def wide_ground(half_x=600.0, half_z=600.0, middle_z=0.0):
    return body("Ground", transform(0.0, -0.5, middle_z, half_x, 0.5, half_z), colour="#808080")


def lean_of(rotation):
    """Degrees between a body's own up and the world's."""
    return math.degrees(math.acos(max(-1.0, min(1.0, 1.0 - 2.0 * (rotation[0] ** 2 + rotation[2] ** 2)))))


def circle():
    """A minute at full throttle and half steering (E99), read each second: when the car first leans past
    60 degrees, the most it leaned, the fewest of its wheels that touched. On level ground, the car of
    `drive` as it is made and with its centre of mass 40 cm lower and a bar across each axle. On dunes
    (a ground tile 512 m a side, the heights of `drive-dunes`), where the car as made rolls over within
    seconds (jolt-physics.md M4 b's first run did at 12 s): as made, lowered and barred, and lowered
    and barred with its lean held to 45 degrees."""
    rows = {}
    dunes = {"originX": -256.0, "originZ": -256.0, "samples": 513, "metres": 1.0, "shape": "dunes"}
    lowered = {"centerOfMassY": -0.4}
    barred = {"antiRoll": 1.0}
    for ground, label, vehicle, wheel in (("level", "asMade", None, None), ("level", "loweredAndBarred", lowered, barred),
                                          ("dunes", "asMade", None, None), ("dunes", "loweredAndBarred", lowered, barred),
                                          ("dunes", "loweredBarredAndHeldTo45", dict(lowered, maxLeanAngle=45.0), barred)):
        height = tile_height(dunes, 0.0, 0.0) + 1.0 if ground == "dunes" else 1.0
        scene = scene_of(([] if ground == "dunes" else [wide_ground()]) +
                         machine("Car", 0.0, height, 0.0, vehicle, wheel), with_ground=False)
        scene["version"] = 3
        start(scene)
        if ground == "dunes":
            game("tile_add", dunes)
        step(60)
        game("vehicle", {"object": "Car", "reset": True})
        game("drive", {"object": "Car", "throttle": 1.0, "steering": 0.5})
        rolled_at = None
        fastest = 0.0
        farthest = 0.0
        for second in range(60):
            step(60)
            read = game("vehicle", {"object": "Car"})
            fastest = max(fastest, abs(read["speedAlong"]))
            farthest = max(farthest, abs(read["position"][0]), abs(read["position"][2]))
            if lean_of(read["rotation"]) > 60.0:
                rolled_at = second + 1
                break
        read = game("vehicle", {"object": "Car"})
        stop()
        rows["%s, %s" % (ground, label)] = {
            "rolledOverAtSeconds": rolled_at, "mostLeanDegrees": round(read["since"]["mostLeanDegrees"], 1),
            "fewestWheelsTouching": read["since"]["fewestWheelsTouching"],
            "metres": round(read["since"]["metres"], 1), "fastest": round(fastest, 2),
            "farthestFromTheMiddle": round(farthest, 1)}
    rows["expected"] = ("on the level, lowered and barred, a minute on four wheels; on the dunes rolled over as "
                        "made, and never past its limit once its lean is held")
    return rows


def grip_scale():
    """A car braked from 12 m/s, and again with every wheel's grip scaled to a half while it runs (E100):
    the stop about twice as long, and the vehicle the world holds the same one throughout."""
    scene = scene_of([wide_ground()] + machine("Car", 0.0, 1.0, 0.0), with_ground=False)
    scene["version"] = 3
    start(scene)
    step(60)
    made_as = game("vehicle", {"object": "Car"})["vehicle"]
    stops = []
    for scale in (1.0, 0.5):
        game("drive", {"object": "Car", "throttle": 1.0})
        for _ in range(2000):
            step(1)
            if abs(game("vehicle", {"object": "Car"})["speedAlong"]) >= 12.0:
                break
        game("grip", {"object": "Car", "along": scale, "across": scale})
        from_speed = abs(game("vehicle", {"object": "Car", "reset": True})["speedAlong"])
        game("drive", {"object": "Car", "throttle": 0.0, "brake": 1.0})
        for _ in range(600):
            step(3)
            if abs(game("vehicle", {"object": "Car"})["speedAlong"]) < 0.02:
                break
        read = game("vehicle", {"object": "Car"})
        stops.append({"scale": scale, "fromSpeed": round(from_speed, 2), "metres": round(read["since"]["metres"], 2),
                      "seconds": round(read["since"]["frames"] / 60.0, 2), "vehicle": read["vehicle"]})
        game("drive", {"object": "Car", "throttle": 0.0, "brake": 0.0})
    stop()
    return {"stops": stops, "longerBy": round(stops[1]["metres"] / stops[0]["metres"], 3), "expected": "about 2",
            "vehicleMadeAs": made_as, "sameVehicle": all(each["vehicle"] == made_as for each in stops)}


def top_speed():
    """A car asked a top speed of 15 m/s (E101), full throttle on the level for a minute: its speed each
    ten seconds from the twentieth; then backing at full for twenty, where a third of it is asked."""
    scene = scene_of([wide_ground(150.0, 700.0, -500.0)] +
                     machine("Car", 0.0, 1.0, 150.0, {"topSpeed": 15.0, "maxEngineTorque": 2000.0}),
                     with_ground=False)
    scene["version"] = 3
    start(scene)
    step(60)
    game("drive", {"object": "Car", "throttle": 1.0})
    speeds = []
    for second in range(0, 60, 10):
        step(600)
        speeds.append(round(game("vehicle", {"object": "Car"})["speedAlong"], 3))
    game("drive", {"object": "Car", "throttle": 0.0, "brake": 1.0})
    step(300)
    game("drive", {"object": "Car", "throttle": -1.0})
    step(1200)
    backing = game("vehicle", {"object": "Car"})["speedAlong"]
    stop()
    held = speeds[1:]
    return {"speedEachTenSeconds": speeds, "asked": 15.0,
            "furthestFromAskedPercent": round(max(abs(speed - 15.0) for speed in held) / 15.0 * 100.0, 2),
            "backing": round(backing, 3), "backingAsked": -4.5, "expected": "within 2 % from the twentieth second"}


def wheel_read():
    """A car's wheels read by handle (E102) against a hand-worked case. At rest: each suspension pressed
    by its share of the weight over its spring, on the ground, the ground's normal up, no slip, not
    turning. Rolling free and straight from 10 m/s (a car with a top speed asked, whose engine is no
    brake): no slip along or across, each wheel turning at the speed over its radius. Steered to its
    lock at a standstill: 30 degrees, right positive."""
    half = (0.9, 0.3, 2.0)
    at = (1.0, 0.7)
    mass = 1200.0
    scene = scene_of([wide_ground()] + machine("Car", 0.0, 1.0, 0.0, {"topSpeed": 20.0, "maxEngineTorque": 2000.0},
                                              half=half, wheels_at=at, mass=mass), with_ground=False)
    scene["version"] = 3
    start(scene)
    step(300)
    rest = game("vehicle", {"object": "Car"})
    # The spring is asked by its frequency, which Jolt turns into a stiffness with the mass the chassis
    # has AT the wheel: 1 / (1/m + z^2/Ixx + x^2/Izz) for a wheel x to the side and z along from the
    # middle of a box. The weight it carries is a quarter of the whole.
    inertia_about_x = mass / 12.0 * ((2.0 * half[1]) ** 2 + (2.0 * half[2]) ** 2)
    inertia_about_z = mass / 12.0 * ((2.0 * half[0]) ** 2 + (2.0 * half[1]) ** 2)
    mass_at_wheel = 1.0 / (1.0 / mass + at[1] ** 2 / inertia_about_x + at[0] ** 2 / inertia_about_z)
    stiffness = mass_at_wheel * (2.0 * math.pi * 1.5) ** 2
    pressed = (mass / 4.0) * 9.81 / stiffness

    game("drive", {"object": "Car", "throttle": 1.0})
    for _ in range(2000):
        step(1)
        if abs(game("vehicle", {"object": "Car"})["speedAlong"]) >= 10.0:
            break
    game("drive", {"object": "Car", "throttle": 0.0})
    step(30)
    rolling = game("vehicle", {"object": "Car"})
    game("drive", {"object": "Car", "brake": 1.0})
    step(300)
    game("drive", {"object": "Car", "steering": 1.0})
    step(120)
    steered = game("vehicle", {"object": "Car"})
    stop()

    def of(read, key, digits=4):
        # In the order the wheels were named: the world's own is not the scene's.
        return [round(wheel[key], digits) + 0.0 for wheel in sorted(read["wheels"], key=lambda each: each["wheel"])]
    return {"atRest": {"rideMetres": of(rest, "ride"), "rideExpected": round(pressed, 4),
                       "touched": sorted(set(wheel["touched"] for wheel in rest["wheels"])),
                       "normalY": sorted(set(round(wheel["normal"][1], 4) for wheel in rest["wheels"])),
                       "slipAlong": of(rest, "slipAlong"), "turnSpeed": of(rest, "turnSpeed", 3)},
            "rollingFree": {"speed": round(rolling["speedAlong"], 3), "slipAlong": of(rolling, "slipAlong"),
                            "slipAcrossDegrees": of(rolling, "slipAcross", 3), "turnSpeed": of(rolling, "turnSpeed", 2),
                            "turnSpeedExpected": round(rolling["speedAlong"] / 0.35, 2)},
            "steered": {"steerAngle": of(steered, "steerAngle", 2), "expected": [30.0, 30.0, 0.0, 0.0]}}


def tile_corners():
    """A car at full throttle along the row two ground tiles share, its left wheels on the seam, over the
    corner where four tiles meet (E94, E102); and the same car 60 m from it, across the one seam
    there. The most its body's height changes in a step, each way, once it has settled; the fewest
    of its wheels that touched; and what its wheels say they stand on ("" is a wheel in the air)."""
    rows = {}
    for label, x in (("overTheCorner", 0.9), ("acrossOneSeamAwayFromIt", 60.0)):
        scene = scene_of(machine("Car", x, 1.0, 40.0), with_ground=False)
        scene["version"] = 3
        start(scene)
        for origin_x in (-128.0, 0.0):
            for origin_z in (-128.0, 0.0):
                game("tile_add", {"originX": origin_x, "originZ": origin_z, "samples": 129, "metres": 1.0, "height": 0.0})
        step(90)
        game("vehicle", {"object": "Car", "reset": True})
        game("drive", {"object": "Car", "throttle": 1.0})
        touched = set()
        for _ in range(48):
            step(5)
            read = game("vehicle", {"object": "Car"})
            touched.update(wheel["touched"] for wheel in read["wheels"])
        read = game("vehicle", {"object": "Car"})
        stop()
        rows[label] = {"endsAtZ": round(read["position"][2], 1), "speed": round(abs(read["speedAlong"]), 2),
                       "mostHeightChangeInAStepMillimetres": round(read["since"]["mostHeightChangeInAStep"] * 1000.0, 3),
                       "fewestWheelsTouching": read["since"]["fewestWheelsTouching"], "wheelsStoodOn": sorted(touched)}
    rows["expected"] = "over the corner no more than away from it"
    return rows


def vehicle_kinematic():
    """A car driven at full throttle, its chassis made kinematic and, two seconds on, dynamic again (E102):
    kinematic it has no vehicle and stands; dynamic again it has a new one and drives."""
    scene = scene_of([wide_ground()] + machine("Car", 0.0, 1.0, 0.0), with_ground=False)
    scene["version"] = 3
    start(scene)
    step(60)
    game("drive", {"object": "Car", "throttle": 1.0})
    step(120)
    driving = game("vehicle", {"object": "Car"})
    game("kinematic", {"object": "Car", "kinematic": True})
    step(1)
    held = game("vehicle", {"object": "Car"})
    step(119)
    still = game("vehicle", {"object": "Car"})
    game("kinematic", {"object": "Car", "kinematic": False})
    step(120)
    again = game("vehicle", {"object": "Car"})
    complaints = [line for line in command("read_log").get("data", {}).get("lines", [])
                  if "ssert" in json.dumps(line) or "[Physics]" in json.dumps(line)]
    stop()
    return {"driving": {"vehicle": driving["vehicle"], "speed": round(abs(driving["speedAlong"]), 2)},
            "kinematic": {"vehicle": held["vehicle"],
                          "metresMovedInTwoSeconds": round(math.dist(held["position"], still["position"]), 4)},
            "dynamicAgain": {"vehicle": again["vehicle"], "speed": round(abs(again["speedAlong"]), 2),
                             "wheelsTouching": sum(1 for wheel in again["wheels"] if wheel["isTouching"])},
            "physicsLinesInTheLog": len(complaints),
            "expected": "no vehicle and no motion while kinematic; another vehicle, driving, after"}


def kick():
    """An impulse at a point and an angular impulse by handle (E102), on a box of 2 kg and half a metre
    with no gravity: 2 kg m/s along X at a point 25 cm along Z from its middle is 1 m/s and 6 rad/s
    about Y; 0.25 N m s about Y on another is 3 rad/s."""
    scene = scene_of([body("Kicked", transform(0.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=2.0),
                      body("Spun", transform(4.0, 5.0, 0.0, 0.25, 0.25, 0.25), mass=2.0)], with_ground=False)
    for entity in scene["entities"]:
        for component in entity["components"]:
            if component["type"] == "Rigidbody":
                component.update({"useGravity": False, "angularDamping": 0.0})
    start(scene)
    step(2)
    game("impulse", {"object": "Kicked", "impulse": [0.0, 0.0, 0.0]})
    game("kick", {"object": "Kicked", "impulse": [2.0, 0.0, 0.0], "point": [0.0, 5.0, 0.25]})
    game("spin", {"object": "Spun", "impulse": [0.0, 0.25, 0.0]})
    at_once = game("body", {"object": "Kicked"})
    step(30)
    kicked = game("body", {"object": "Kicked"})
    spun = game("body", {"object": "Spun"})
    stop()
    inertia = 2.0 * (0.5 ** 2 + 0.5 ** 2) / 12.0
    return {"kickedVelocityXAtOnce": round(at_once["velocity"][0], 4), "kickedVelocityX": round(kicked["velocity"][0], 4),
            "velocityExpected": 1.0, "kickedAngularVelocityY": round(kicked["angularVelocity"][1], 4),
            "angularExpected": round(0.25 * 2.0 / inertia, 4), "spunAngularVelocityY": round(spun["angularVelocity"][1], 4),
            "spunExpected": round(0.25 / inertia, 4)}


# A jeep of Sands' Test Jeep's measures (3.9 m long, 1.9 m wide), 1,500 kg, on a level ground tile of
# friction 1: the numbers that brought the engine's Vehicle nearest the game's own jeep's rows
# (sands-engine.md, the Log's entry for E99 to E102).
JEEP = {
    "mass": 1500.0, "half": (0.95, 0.6, 1.95), "wheels_at": (0.8, 1.28), "wheel_drop": 0.36, "radius": 0.4,
    "width": 0.3,
    "vehicle": {"centerOfMassY": -0.55, "topSpeed": 18.0, "maxEngineTorque": 6900.0, "fullTorqueTo": 0.0,
                "torqueAtTopSpeed": 0.78, "drag": 0.45, "rollingDrag": 0.57, "maxBrakeTorque": 470.0,
                "maxSteerAngle": 33.0},
    "wheel": {"gripAlong": 2.5, "slideAlong": 2.0, "gripAcross": 3.2, "slideAcross": 3.0, "gripAngle": 5.0,
              "slideAngle": 20.0, "antiRoll": 1.0},
    # What the game's own rule of steering by speed turns the front wheels to with the pedal down:
    # 17.4 and 14.6 degrees (its sheet), here 16.5 on both, as a share of the lock.
    "steeringAtSpeed": 0.5,
}
# The game's own jeep (Sands' tools/motion-sheet/core-2026-12-05.json, the test_jeep rows).
JEEP_ASKED = {"topSpeed": 18.0, "speedAt1s": 8.22, "speedAt2s": 12.69, "speedAt3s": 15.06, "speedAt5s": 17.22,
              "secondsToNineTenths": 3.867, "brakeMetres": 18.018, "rollFromSpeed": 14.07, "rollMetres": 24.072,
              "circleDiameter": 17.635, "circleSpeed": 11.28, "circleSlipDegrees": 6.07, "crawlDiameter": 9.002,
              "crawlSpeed": 3.6}


def circle_through(points):
    """The diameter of the circle through three points of the ground (x, z)."""
    (ax, az), (bx, bz), (cx, cz) = points
    cross = 2.0 * (ax * (bz - cz) + bx * (cz - az) + cx * (az - bz))
    if abs(cross) < 1e-9:
        return float("inf")
    ux = ((ax * ax + az * az) * (bz - cz) + (bx * bx + bz * bz) * (cz - az) + (cx * cx + cz * cz) * (az - bz)) / cross
    uz = ((ax * ax + az * az) * (cx - bx) + (bx * bx + bz * bz) * (ax - cx) + (cx * cx + cz * cz) * (bx - ax)) / cross
    return 2.0 * math.hypot(ax - ux, az - uz)


def jeep_rows(jeep):
    """The rows of Sands' motion sheet for a jeep made of `jeep`'s numbers, driven by its handle: the pull
    from rest for five seconds and the brake from what it reached, the roll from two and a half
    seconds' pull, the circle with the pedal down and the one at a crawl at the lock."""
    start_at = [0.0, 1.0, 100.0]
    scene = scene_of(machine("Jeep", start_at[0], start_at[1], start_at[2], jeep["vehicle"], jeep["wheel"],
                             mass=jeep["mass"], half=jeep["half"], wheels_at=jeep["wheels_at"],
                             wheel_drop=jeep["wheel_drop"], radius=jeep["radius"], width=jeep["width"],
                             front=jeep.get("front"), rear=jeep.get("rear")), with_ground=False)
    scene["version"] = 3
    start(scene)
    game("tile_add", {"originX": -128.0, "originZ": -128.0, "samples": 257, "metres": 1.0, "height": 0.0,
                      "friction": jeep.get("groundFriction", 1.0)})
    step(120)
    rest = game("vehicle", {"object": "Jeep"})
    start_at = rest["position"]

    def again():
        game("drive", {"object": "Jeep", "throttle": 0.0, "brake": 1.0})
        game("place", {"object": "Jeep", "position": start_at, "rotation": [0.0, 0.0, 0.0, 1.0]})
        step(60)
        game("drive", {"object": "Jeep", "throttle": 0.0, "brake": 0.0})
        game("vehicle", {"object": "Jeep", "reset": True})

    def until_stopped():
        for _ in range(400):
            step(3)
            if abs(game("vehicle", {"object": "Jeep"})["speedAlong"]) < 0.05:
                break
        return game("vehicle", {"object": "Jeep"})

    rows = {"rideAtRest": [round(wheel["ride"], 3) for wheel in rest["wheels"]]}
    # The pull and the brake.
    again()
    game("drive", {"object": "Jeep", "throttle": 1.0})
    speeds = []
    nine_tenths = None
    for tick in range(100):
        step(3)
        speeds.append(abs(game("vehicle", {"object": "Jeep"})["speedAlong"]))
        if nine_tenths is None and speeds[-1] >= 0.9 * JEEP_ASKED["topSpeed"]:
            nine_tenths = (tick + 1) * 0.05
    read = game("vehicle", {"object": "Jeep", "reset": True})
    rows.update({"speedAt1s": round(speeds[19], 2), "speedAt2s": round(speeds[39], 2), "speedAt3s": round(speeds[59], 2),
                 "speedAt5s": round(speeds[99], 2), "secondsToNineTenths": nine_tenths,
                 "pullLeanDegrees": round(read["since"]["mostLeanDegrees"], 1),
                 "pullFewestWheelsTouching": read["since"]["fewestWheelsTouching"]})
    game("drive", {"object": "Jeep", "throttle": 0.0, "brake": 1.0})
    read = until_stopped()
    rows.update({"brakeFromSpeed": round(speeds[99], 2), "brakeMetres": round(read["since"]["metres"], 2),
                 "brakeSeconds": round(read["since"]["frames"] / 60.0, 2)})
    # The top it holds: the pedal down for twenty seconds on a longer run.
    again()
    game("drive", {"object": "Jeep", "throttle": 1.0})
    step(600)
    rows["speedAt10s"] = round(abs(game("vehicle", {"object": "Jeep"})["speedAlong"]), 2)
    # The roll.
    again()
    game("drive", {"object": "Jeep", "throttle": 1.0})
    step(150)
    read = game("vehicle", {"object": "Jeep", "reset": True})
    rows["rollFromSpeed"] = round(abs(read["speedAlong"]), 2)
    game("drive", {"object": "Jeep", "throttle": 0.0})
    read = until_stopped()
    rows.update({"rollMetres": round(read["since"]["metres"], 2), "rollSeconds": round(read["since"]["frames"] / 60.0, 2)})
    # The circles.
    for label, throttle, steering in (("circle", 1.0, jeep["steeringAtSpeed"]), ("crawl", 0.2, 1.0)):
        again()
        game("drive", {"object": "Jeep", "throttle": throttle, "steering": steering})
        step(540)
        points = []
        for _ in range(7):
            read = game("vehicle", {"object": "Jeep"})
            points.append((read["position"][0], read["position"][2]))
            step(30)
        read = game("vehicle", {"object": "Jeep"})
        rows.update({label + "Diameter": round(circle_through([points[0], points[3], points[6]]), 2),
                     label + "Speed": round(math.hypot(read["speedAlong"], read["speedAcross"]), 2),
                     label + "SlipDegrees": round(math.degrees(math.atan2(abs(read["speedAcross"]), abs(read["speedAlong"]))), 2),
                     label + "LeanDegrees": round(lean_of(read["rotation"]), 1),
                     label + "MostLeanDegrees": round(read["since"]["mostLeanDegrees"], 1),
                     label + "FewestWheelsTouching": read["since"]["fewestWheelsTouching"],
                     label + "FrontWheelsDegrees": sorted(round(abs(wheel["steerAngle"]), 1) for wheel in read["wheels"])[2:]})
        game("vehicle", {"object": "Jeep", "reset": True})
    stop()
    return rows


def jeep():
    """A jeep of the game's Test Jeep's measures, tuned by the Vehicle's and the Wheels' numbers alone
    toward that jeep's rows in Sands' motion sheet: each row beside what was asked, and how far off."""
    rows = jeep_rows(JEEP)
    told = {"numbers": {key: value for key, value in JEEP.items()}}
    for key, asked in JEEP_ASKED.items():
        if key == "topSpeed":
            got = rows["speedAt10s"]
        else:
            got = rows.get(key)
        told[key] = {"got": got, "asked": asked,
                     "offPercent": round((got - asked) / asked * 100.0, 1) if got is not None else None}
    told["more"] = {key: value for key, value in rows.items() if key not in JEEP_ASKED}
    return told


FIXTURES = {
    "faller": faller,
    "rest": rest,
    "tower": tower,
    "heavy": heavy,
    "ramp-30": lambda: ramp(30.0),
    "ramp-20": lambda: ramp(20.0),
    "bounce": bounce,
    "roll": roll,
    "tip": tip,
    "platform": platform,
    "events": events,
    "impulse": impulse,
    "mover": mover,
    "questions": questions,
    "cylinder": cylinder,
    "table": table,
    "wedge": wedge,
    "dunes": dunes,
    "pit": pit,
    "ground-513": big_ground,
    "bullet": bullet,
    "trigger": trigger,
    "joints": joints,
    "walker": walker,
    "drive": drive,
    "drive-dunes": drive_dunes,
    "pile-50": lambda: pile(50, 120),
    "pile-200": lambda: pile(200, 120),
    "pile-400": lambda: pile(400, 60),
    "twice": twice,
    "tile-rest": tile_rest,
    "tile-pit": tile_pit,
    "tile-seam": tile_seam,
    "tile-walk": tile_walk,
    "tile-costs": tile_costs,
    "hold": hold,
    "place": place,
    "push": push,
    "sleeper": sleeper,
    "casts": casts,
    "touches": touches,
    "parents": parents,
    "circle": circle,
    "grip-scale": grip_scale,
    "top-speed": top_speed,
    "wheel-read": wheel_read,
    "tile-corners": tile_corners,
    "vehicle-kinematic": vehicle_kinematic,
    "kick": kick,
    "jeep": jeep,
    "tile-churn": tile_churn,
    "pile-1000": lambda: pile(1000, 10),
    "pile-4000": lambda: pile(4000, 3),
    "statics-10000": lambda: statics(10000, 3),
}
SLOW = ("pile-1000", "pile-4000", "statics-10000", "tile-churn")


def main():
    global PORT, PROJECT
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    PORT = int(sys.argv[1])
    PROJECT = sys.argv[2]
    names = sys.argv[3:] or [name for name in FIXTURES if name not in SLOW]
    for name in names:
        if name not in FIXTURES:
            raise SystemExit("No fixture named %s. There are: %s" % (name, ", ".join(FIXTURES)))
        row = {"fixture": name}
        row.update(FIXTURES[name]())
        print(json.dumps(row), flush=True)
    command("go_home")


if __name__ == "__main__":
    main()
