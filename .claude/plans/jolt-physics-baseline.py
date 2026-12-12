#!/usr/bin/env python3
"""A crude price of the engine's rigid-body step, with the commands that exist.

jolt-physics.md's baseline (its "What was measured" table): N boxes of half a
metre dropped in 5 by 5 columns on a ground, a held run stepped one 1/60 s
substep a frame (`pause`, `play`, `step_frames`), the wall time of a stepped
frame against the same scene's frame while nothing steps (`measure_render`),
then the run let go and its frame interval measured.

It prices a substep only in whole frames: an editor's window keeps the
display's vsync, so a substep that fits in what a frame has left beside its
drawing does not show. M0 of the plan replaces it with a counter round the step
itself.

    python jolt-physics-baseline.py <port> <project directory> <count> [<count> ...]

The project is one of your own editor's (CLAUDE.md, "Always an editor of your
own"), made with `new_project`; its scene.json is written over while it is
closed. Pure Python, nothing to install.
"""
import json
import sys
import time
import urllib.request

AGENT = "jolt-physics-baseline"
COLUMNS_A_SIDE = 5
SPACING_METRES = 0.62
BOX_HALF_EXTENT = 0.25
STEPS_A_WINDOW = 60
WINDOWS = 4


def command(port, name, arguments=None, timeout_seconds=300):
    body = json.dumps({"name": name, "args": arguments or {}, "timeoutSeconds": timeout_seconds}).encode()
    request = urllib.request.Request(
        "http://127.0.0.1:%d/command" % port, data=body,
        headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout_seconds + 30) as response:
        return json.loads(response.read().decode())


def scene_of(count):
    entities = [
        {"name": "Main Camera",
         "components": [{"type": "Transform", "x": 0.0, "y": 6.0, "z": 22.0},
                        {"type": "Camera", "fieldOfView": 50.0}]},
        {"name": "Ground",
         "components": [{"type": "Transform", "x": 0.0, "y": -0.5, "z": 0.0,
                         "scaleX": 12.0, "scaleY": 0.5, "scaleZ": 12.0},
                        {"type": "MeshRenderer", "mesh": "cube.obj", "color": "#808080"},
                        {"type": "Collider", "shape": "box", "restitution": 0.0}]}]
    for index in range(count):
        layer = index // (COLUMNS_A_SIDE * COLUMNS_A_SIDE)
        row = (index // COLUMNS_A_SIDE) % COLUMNS_A_SIDE
        column = index % COLUMNS_A_SIDE
        entities.append({
            "name": "Box %d" % index,
            "components": [
                {"type": "Transform",
                 "x": (column - 2) * SPACING_METRES + 0.03 * (layer % 3),
                 "y": 0.5 + layer * SPACING_METRES,
                 "z": (row - 2) * SPACING_METRES + 0.03 * (layer % 2),
                 "scaleX": BOX_HALF_EXTENT, "scaleY": BOX_HALF_EXTENT, "scaleZ": BOX_HALF_EXTENT},
                {"type": "MeshRenderer", "mesh": "cube.obj", "color": "#C08040"},
                {"type": "Collider", "shape": "box", "restitution": 0.0},
                {"type": "Rigidbody", "mass": 1.0}]})
    return {"version": 2, "entities": entities}


def frame_milliseconds(port, seconds):
    data = command(port, "measure_render", {"seconds": seconds, "gpu": False}).get("data", {})
    return data.get("frameMs", {})


def measure(port, project, count):
    command(port, "go_home")
    with open(project + "/scene.json", "w", newline="\n") as handle:
        json.dump(scene_of(count), handle)
    opened = command(port, "open_project", {"path": project})
    if not opened.get("ok"):
        raise SystemExit("open_project failed: %s" % opened.get("message"))
    command(port, "set_view", {"view": "game"})

    row = {"bodies": count, "stoppedFrameMs": frame_milliseconds(port, 2).get("median")}
    command(port, "pause")
    command(port, "play")
    row["heldStepFrameMs"] = []
    for _ in range(WINDOWS):
        started = time.perf_counter()
        command(port, "step_frames", {"count": STEPS_A_WINDOW})
        row["heldStepFrameMs"].append(round((time.perf_counter() - started) * 1000.0 / STEPS_A_WINDOW, 3))
    command(port, "resume")
    running = frame_milliseconds(port, 2)
    row["runningFrameMs"] = {"median": running.get("median"), "p95": running.get("p95"),
                             "samples": running.get("samples")}
    objects = command(port, "list_objects").get("data", {}).get("objects", [])
    heights = [entry["position"][1] for entry in objects if entry["name"].startswith("Box ")]
    row["lowestBox"] = min(heights) if heights else None
    row["highestBox"] = max(heights) if heights else None
    command(port, "stop")
    return row


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    port = int(sys.argv[1])
    project = sys.argv[2]
    for count in sys.argv[3:]:
        print(json.dumps(measure(port, project, int(count))))
    command(port, "go_home")


if __name__ == "__main__":
    main()
