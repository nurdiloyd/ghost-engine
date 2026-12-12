"""Writes the AO test project's scene.json and manifest. Run from the worktree's root."""
import json
import math

PROJECT = "ghost-engine-workspace/projects/ao-test/"


def rotation(yaw_degrees, pitch_degrees):
    half_yaw = math.radians(yaw_degrees) / 2.0
    half_pitch = math.radians(pitch_degrees) / 2.0
    return {"x": math.cos(half_yaw) * math.sin(half_pitch), "y": math.sin(half_yaw) * math.cos(half_pitch),
            "z": -math.sin(half_yaw) * math.sin(half_pitch), "w": math.cos(half_yaw) * math.cos(half_pitch)}


def transform(x, y, z, scale=(1.0, 1.0, 1.0), turn=None):
    made = {"type": "Transform", "x": x, "y": y, "z": z, "scaleX": scale[0], "scaleY": scale[1], "scaleZ": scale[2]}
    if turn is not None:
        made["rotation"] = turn
    return made


scene = {
    "version": 2,
    "entities": [
        {"name": "Main Camera", "components": [transform(-2.5, 1.5, 2.6, turn=rotation(-74.6, -3.0)),
                                                {"type": "Camera", "fieldOfView": 50.0}]},
        {"name": "Ground", "components": [transform(0.0, -0.1, 0.0, (400.0, 0.1, 400.0)),
                                           {"type": "MeshRenderer", "mesh": "cube.obj", "color": "#E08A48",
                                            "roughness": 1.0}]},
        {"name": "Building", "components": [transform(0.0, 0.0, 0.0),
                                             {"type": "MeshRenderer", "mesh": "models/ao-test.glb",
                                              "color": "#FFFFFF"}]},
        # The crate and the ball in the building's one colour, as its model is made.
        {"name": "Crate", "components": [transform(1.2, 0.35, 2.4, (0.35, 0.35, 0.35)),
                                          {"type": "MeshRenderer", "mesh": "cube.obj", "color": "#C4C4C7",
                                           "roughness": 0.8}]},
        {"name": "Ball", "components": [transform(0.2, 0.3, 2.6, (0.3, 0.3, 0.3)),
                                         {"type": "MeshRenderer", "mesh": "sphere.obj", "color": "#C4C4C7",
                                          "roughness": 0.8}]},
    ],
    "environment": {
        "sunTime": {"hour": 10.5, "latitude": 35.0, "dayOfYear": 320.0},
        "bounceColor": "#B8AA9C",
        "fillStrength": 1.1,
        "ambientOcclusion": {"radius": 0.2, "strength": 0.7, "distance": 120.0},
        "shadowAngularDiameter": 1.5,
        "sky": {"model": "physical"},
        "sunAngularDiameter": 2.5,
        "camera": {"ev100": "auto", "exposureCompensation": 0.8, "toneMapping": "agx", "keepColor": 1.0},
    },
}
json.dump(scene, open(PROJECT + "scene.json", "w"), indent=2)
json.dump({"id": "ao-test", "module": "game", "title": "AO Test"}, open(PROJECT + "project.json", "w"), indent=2)
print("ok")
