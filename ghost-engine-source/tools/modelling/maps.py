"""The editor's maps of the Modelling node: where the user put the boxes of a map, kept as a JSON file beside what it
shows, and an object's step map told as boxes and wires.  Nothing but the map reads a place."""
import json
import math
import os

from core import PipelineError, STEPS

REACH = 100000.0          # a place's numbers lie within this of the map's corner
# What flows out of a step, by its file's key: a picture, a mesh, or values (a text, numbers).
STEP_FILE_KINDS = {"brief": "values", "ideas": "image", "look": "image", "original": "image", "sheet_full": "image", "sheet": "image",
                   "build_stats": "values", "build_model": "mesh", "review": "image",
                   "game_stats": "values", "game_model": "mesh", "game_review": "image", "rigged": "mesh",
                   "assembly": "values", "asset": "mesh"}


def IsPlace(place):
    return isinstance(place, list) and len(place) == 2 and all(
        isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value) and
        abs(value) <= REACH for value in place)


def Read(path):
    """Where the user put the map's boxes: {box: [across, down]}, a box's corner in the map's own units.  A box not
    named stands where the editor lays it out; a file that does not read is no places."""
    try:
        with open(path, encoding="utf-8") as file:
            said = json.load(file)
    except (OSError, ValueError):
        return {}
    places = said.get("at") if isinstance(said, dict) else None
    if not isinstance(places, dict):
        return {}
    return {name: [float(place[0]), float(place[1])] for name, place in places.items() if IsPlace(place)}


def Place(names, name, at):
    """The place asked for of a box, as the map keeps it; what cannot be is said."""
    if name not in names:
        raise PipelineError("no box {0!r} on the map: its boxes are {1}".format(name, ", ".join(names)))
    try:
        place = [float(value) for value in at]
    except (TypeError, ValueError):
        place = None
    if not IsPlace(place):
        raise PipelineError("a place on the map is two numbers within {0:.0f} of its corner, not {1}".format(
            REACH, at if isinstance(at, str) else list(at) if isinstance(at, (list, tuple)) else at))
    return [round(place[0], 1), round(place[1], 1)]


def Move(path, names, places=None, name=None, at=None):
    """Boxes put where they were dragged (places: each box's name and its [across, down], all of them or none), one
    put somewhere or given back to the layout (name, at None), or, with neither, every box given back.  Places of
    boxes no longer on the map are let go as it is written; a map with none kept has no file.  Answers the boxes
    moved and every place kept."""
    kept = {box: place for box, place in Read(path).items() if box in names}
    if places is not None:
        if not isinstance(places, dict) or not places:
            raise PipelineError("places are boxes and where each stands: {\"<box>\": [across, down], ...}")
        asked = {box: Place(names, box, place) for box, place in places.items()}
        kept.update(asked)
        moved = [box for box in names if box in asked]
    elif name is None:
        if at is not None:
            raise PipelineError("a place is a box's: say which box stands there")
        moved, kept = sorted(kept), {}
    elif name not in names:
        raise PipelineError("no box {0!r} on the map: its boxes are {1}".format(name, ", ".join(names)))
    elif at is None:
        moved = [name] if name in kept else []
        kept.pop(name, None)
    else:
        kept[name] = Place(names, name, at)
        moved = [name]
    if kept:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps({"format": 1, "at": {box: kept[box] for box in names if box in kept}}, indent=1) +
                       "\n")
    elif os.path.isfile(path):
        os.remove(path)
    return {"moved": moved, "at": kept}


def Steps(thing):
    """The object's steps as the boxes of its step map: each step's id, what it makes (its outputs in order, each a
    port of its kind) and what it reads that another step makes (each a port wired from that step's output), and
    where the user put its box (steps-map.json)."""
    steps = [step for step in STEPS if step.name in thing.Steps()]
    # A part has no review; a character's game model is rigged there, and placed as rigged.
    makes = {step.name: [key for key in step.outputs if key != "review" or not thing.data.get("parent")] +
             (["rigged"] if step.name == "prepare" and thing.IsRigged() else []) for step in steps}
    maker = {key: step.name for step in steps for key in makes[step.name]}
    places = Read(thing.PathOf("steps_map"))
    rows = []
    for step in steps:
        inputs = list(step.inputs)
        if step.name == "prepare":
            inputs.append("review")          # it waits for the user's yes there
        if step.name == "place" and thing.IsRigged():
            inputs.append("rigged")
        rows.append({"id": step.name,
                     "makes": [{"port": key, "kind": STEP_FILE_KINDS.get(key, "values")} for key in makes[step.name]],
                     "reads": [{"port": key, "from": maker[key], "kind": STEP_FILE_KINDS.get(key, "values")}
                               for key in inputs if key in maker],
                     "at": places.get(step.name)})
    return rows


def MoveSteps(thing, places=None, name=None, at=None):
    """Boxes of the object's step map moved, as Move moves them."""
    return dict(Move(thing.PathOf("steps_map"), [step.name for step in STEPS if step.name in thing.Steps()], places,
                     name, at), object=thing.name, map=thing.FileOf("steps_map"))
