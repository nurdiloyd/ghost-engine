"""path-tracing-city.py SOURCE_SCENE CATALOGUE OUT_SCENE [lighting]: a test
city for path-tracing.md M5, written as Cities' own tools would leave it, for a
COPY of the Cities project (its scene.json is the user's save), written while
that project is closed. SOURCE_SCENE is the copy's scene.json, CATALOGUE its
assets/buildings.json; M5's city was 14 roads and 2,002 buildings. The source
scene's objects (camera, ground, highway, buttons) kept, then a grid of
buildable roads north of the highway and buildings filling each road's
roadside strip (4 m deep, starting 0.5 m off the centreline), placed with
BuildingPlacer's arithmetic (footprints at 95 %, scale from the catalogue's
authored size, yaw atan2(dir.x, dir.z), base at y = 0.02). Deterministic."""
import json
import math
import random
import sys

source, catalogue_path, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
lighting = sys.argv[4] if len(sys.argv) > 4 else None
scene = json.load(open(source))
types = json.load(open(catalogue_path))["buildings"]
random.seed(20261022)

MARGIN = 0.95
HALF_WIDTH = 0.5
DEPTH = 4
CLEAR = 5.0  # metres kept free either side of a crossing

def hex_of(color):
    return "#%02X%02X%02X" % tuple(int(round(max(0.0, min(1.0, channel)) * 255)) for channel in color[:3])

def quaternion_from_yaw(theta):
    return {"x": 0.0, "y": math.sin(theta / 2.0), "z": 0.0, "w": math.cos(theta / 2.0)}

entities = [entity for entity in scene["entities"] if not entity["name"].startswith(("Road ", "Building "))]
roads = []
vertical_x = [-90.0 + 20.0 * column for column in range(10)]
horizontal_z = [20.0, 40.0, 60.0, 80.0]
for road_z in horizontal_z:
    roads.append(((-95.0, road_z), (95.0, road_z)))
for road_x in vertical_x:
    roads.append(((road_x, 10.0), (road_x, 90.0)))

for index, (start, end) in enumerate(roads, 1):
    entities.append({"name": "Road %d" % index, "components": [
        {"type": "Transform", "x": start[0], "y": 0.0, "z": start[1], "scaleX": 1.0, "scaleY": 1.0, "scaleZ": 1.0},
        {"type": "MeshRenderer", "mesh": "generated", "color": "#FFFFFF"},
        {"type": "Behaviour", "name": "Road", "fields": {
            "buildable": True, "points": [[0.0, 0.0, 0.0], [end[0] - start[0], 0.0, end[1] - start[1]]]}}]})

# The strips: each road's stretches between crossings, less CLEAR at each.
strips = []
for road_z in horizontal_z:
    for first_crossing, second_crossing in zip(vertical_x, vertical_x[1:]):
        strips.append(((first_crossing + CLEAR, road_z), (second_crossing - CLEAR, road_z)))
for road_x in vertical_x:
    for first_crossing, second_crossing in zip(horizontal_z, horizontal_z[1:]):
        strips.append(((road_x, first_crossing + CLEAR), (road_x, second_crossing - CLEAR)))

by_along = {}
for number, building_type in enumerate(types):
    by_along.setdefault(building_type["cellsAlong"], []).append(number)
weights = [6, 5, 4, 3, 2, 1, 1]

buildings = []
def place(start, direction, out_direction, along_start, along_cells, out_start, number):
    building_type = types[number]
    out_cells = building_type["cellsOut"]
    centre_along = along_start + along_cells / 2.0
    centre_out = HALF_WIDTH + out_start + out_cells / 2.0
    centre_x = start[0] + direction[0] * centre_along + out_direction[0] * centre_out
    centre_z = start[1] + direction[1] * centre_along + out_direction[1] * centre_out
    authored = building_type["authoredSize"]
    scale_x = out_cells * MARGIN / authored[0]
    scale_z = along_cells * MARGIN / authored[2]
    yaw = math.atan2(direction[0], direction[1])
    buildings.append({"components": [
        {"type": "Transform", "x": centre_x, "y": 0.02, "z": centre_z, "rotation": quaternion_from_yaw(yaw),
         "scaleX": scale_x, "scaleY": (scale_x + scale_z) * 0.5, "scaleZ": scale_z},
        {"type": "MeshRenderer", "mesh": "generated", "color": "#FFFFFF"},
        {"type": "Behaviour", "name": "Building", "fields": {"boxes": [
            {"center": box["center"], "size": box["size"], "color": hex_of(box["color"])}
            for box in building_type["boxes"]]}}]})

for start, end in strips:
    length = math.hypot(end[0] - start[0], end[1] - start[1])
    direction = ((end[0] - start[0]) / length, (end[1] - start[1]) / length)
    left = (-direction[1], direction[0])
    for out_direction in (left, (-left[0], -left[1])):
        along = 0.0
        while True:
            number = random.choices(range(len(types)), weights=weights)[0]
            cells = types[number]["cellsAlong"]
            if along + cells > length:
                fitting = [candidate for candidate in range(len(types)) if types[candidate]["cellsAlong"] <= length - along]
                if not fitting:
                    break
                number = random.choice(fitting)
                cells = types[number]["cellsAlong"]
            out = 0
            first = number
            while True:
                place(start, direction, out_direction, along, cells, out, first)
                out += types[first]["cellsOut"]
                behind = [candidate for candidate in by_along[cells] if types[candidate]["cellsOut"] <= DEPTH - out]
                if not behind:
                    break
                first = random.choice(behind)
            along += cells

for number, building in enumerate(buildings, 1):
    building["name"] = "Building %d" % number
    entities.append({"name": building["name"], "components": building["components"]})

scene["entities"] = entities
scene["version"] = 2
if lighting:
    scene.setdefault("environment", {})["lighting"] = lighting
json.dump(scene, open(out_path, "w"), indent=1)
print("roads", len(roads), "buildings", len(buildings),
      "boxes", sum(len(building["components"][2]["fields"]["boxes"]) for building in buildings))
