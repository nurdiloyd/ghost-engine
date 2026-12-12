"""look_study.py OUT variant [variant ...]: Sands' views in each look variant (now, real, toon)."""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import ge

out = sys.argv[1]
variants = sys.argv[2:]
os.makedirs(out, exist_ok=True)

START_X = -17.5
START_Z = -54.0
VIEWS = [
    ("camp-1030", START_X, START_Z, 90.0, -5.0, 10.5),
    ("vehicles-1030", -27.0, -74.0, 63.0, -10.0, 10.5),
    ("dunes-1030", START_X, START_Z, 270.0, -5.0, 10.5),
    ("camp-1700", START_X, START_Z, 90.0, -5.0, 17.0),
    ("vehicles-1700", -27.0, -74.0, 63.0, -10.0, 17.0),
    ("dunes-1700", START_X, START_Z, 270.0, -5.0, 17.0),
]

LOOKS = {
    "now": ({"reset": True}, False),
    # The scene's own look, whatever it is now (realistic-look.md M1 made it realistic).
    "scene": ({"reset": True}, False),
    "real": ({"reset": True, "cel": False, "ink": 0.0, "meshPaint": False, "cloudPaint": 0.0, "lightRamp": False,
              "lightRampAmount": 0.0, "shadeColor": "#8494B8", "shadeAmount": 0.3, "bounceColor": "#D8B48C",
              "occlusionStrength": 1.0, "occlusionRadius": 0.4, "rimStrength": 0.08, "hazeAmount": 0.3,
              "distanceTintAmount": 0.5, "distanceTintColor": "#D8BC98", "hazeColor": "#E6D2B4", "contrast": 1.12, "saturation": 1.0,
              "shadows": "#3A5068", "shadowsAmount": 0.18, "highlights": "#FFE2A8", "highlightsAmount": 0.3,
              "skyReflection": 0.8, "bloom": 0.25}, True),
    "toon": ({"reset": True, "cel": True, "celBands": 2, "celEdge": 0.25, "celWidth": 0.02, "celAmount": 1.0,
              "celShine": 0.3, "ink": 0.9, "inkPixels": 2.0, "inkCrease": 0.8, "meshPaint": True,
              "meshPaintFlatten": 0.8, "meshPaintStrokes": 0.15, "lightRamp": True, "lightRampAmount": 0.55,
              "lightRampShade": "#6A5AA0", "lightRampTurn": "#FF9A70", "lightRampLit": "#FFF4E0",
              "lightRampEdge": 0.25, "lightRampSoftness": 0.15, "cloudPaint": 1.0, "cloudPaintCrisp": 0.6,
              "saturation": 1.15, "contrast": 1.08, "hazeAmount": 0.35, "hazeColor": "#F4D8B0", "distanceTintColor": "#F0B080", "highlights": "#FFE0A0", "highlightsAmount": 0.25, "distanceTintFlatten": 0.6,
              "rimStrength": 0.6, "rimColor": "#FFE8C8", "shadeColor": "#6070D0", "shadeAmount": 0.5}, False),
}


def must(command, args=None):
    answer = ge.command(command, args)
    if not answer.get("ok"):
        print(command, "->", answer.get("message"))
    return answer


must("stop")
must("set_view", {"view": "game"})
must("clear_game_saves")
must("wait_for_assets")
must("pause")
must("play")
must("game_save", {"action": "new"})
must("step_frames", {"count": 30})
# Two vehicles parked on the garage's pads, for the vehicles' view.
must("game_rank", {"deliveredKg": 100000000000})
must("game_money", {"credits": 100000000})
must("game_teleport", {"x": -52.0, "z": -62.0, "yawDegrees": 0.0})
must("step_frames", {"count": 10})
must("game_vehicle", {"action": "ask", "vehicle": "sweeper_truck"})
must("step_frames", {"count": 20})
must("game_vehicle", {"action": "ask", "vehicle": "ride_on_sweeper"})
must("step_frames", {"count": 20})
must("game_weather", {"overcast": 0.0, "drizzle": 0.0, "wetness": 0.0})

for variant in variants:
    look, weathered = LOOKS[variant]
    must("game_look", look)
    for name, x, z, yaw, pitch, hour in VIEWS:
        must("game_time", {"hour": hour})
        must("game_teleport", {"x": x, "z": z, "yawDegrees": yaw, "pitchDegrees": pitch})
        must("step_frames", {"count": 20})
        time.sleep(2.0)
        ge.shot(os.path.join(out, "%s-%s.png" % (name, variant)))
    print(variant, "done", flush=True)

must("game_look", {"reset": True})
must("game_time", {"clock": True})
