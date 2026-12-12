"""graphics-quality.md M2: what each part of a raster frame costs, by leaving it out.

A player of Sands (a development export, held, past its menu) listens at
--port. For each view, and for each switch of set_raster_debug, the switch is
turned off alone, the frame is timed for --seconds (measure_render), and the
pass named by --pass and the whole span are set beside the frame with
everything on. The frame is timed with everything on before and after, so a
drift of the machine's shows.

    python .claude/plans/graphics-quality-price.py --port <port> [--pass ground]
        [--views dunes-1630,feet-1030] [--seconds 1.5]

Pure Python: nothing to install.
"""
import argparse
import importlib.util
import json
import os
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("views", os.path.join(HERE, "graphics-quality-views.py"))

SWITCHES = [
    "sunShadows", "softShadows", "aerialPerspective", "haze", "clouds", "distanceTint", "meshImages",
    "heightfieldDetail", "heightfieldCubic", "heightfieldSpread", "heightfieldFine", "heightfieldFineMarch",
    "heightfieldPixelNormals", "heightfieldSmoothNormals", "groundMarks", "groundLines", "groundContours",
    "ambientOcclusion", "shadeGrain", "heightfieldsCast", "objectsCast", "instancesCast",
]


def load_views():
    # The views module runs its main() when imported as a script; read its table without running it.
    source = open(os.path.join(HERE, "graphics-quality-views.py"), encoding="utf-8").read()
    source = source.rsplit("\nmain()", 1)[0]
    namespace = {}
    exec(compile(source, "graphics-quality-views.py", "exec"), namespace)
    return namespace


def timed(editor, seconds, pass_name):
    measured = editor.must("measure_render", {"seconds": seconds})
    whole = (measured.get("gpuMs") or {}).get("median", 0.0)
    one = 0.0
    for each in measured.get("passes") or []:
        if each.get("name") == pass_name and each.get("depth") == 0:
            one = (each.get("gpuMs") or {}).get("median", 0.0)
    return whole, one


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--pass", dest="pass_name", default="ground")
    parser.add_argument("--views", default="dunes-1630,feet-1030")
    parser.add_argument("--seconds", type=float, default=1.5)
    parser.add_argument("--out", default="")
    options = parser.parse_args()

    views = load_views()
    editor = views["Editor"](options.port)
    wanted = options.views.split(",")
    results = {}
    for name, x, z, yaw, pitch, hour, weather in views["VIEWS"]:
        if name not in wanted:
            continue
        editor.must("game_time", {"hour": hour})
        editor.must("game_weather", weather)
        editor.must("game_teleport", {"x": x, "z": z, "yawDegrees": yaw, "pitchDegrees": pitch})
        editor.must("step_frames", {"count": 20})
        time.sleep(2.0)
        whole_on, pass_on = timed(editor, options.seconds, options.pass_name)
        print("%s: everything on, whole %.2f ms, %s %.2f ms" % (name, whole_on, options.pass_name, pass_on), flush=True)
        rows = []
        for switch in SWITCHES:
            answer = editor.command("set_raster_debug", {switch: False})
            if not answer.get("ok"):
                print("  %-26s %s" % (switch, str(answer.get("message"))[:60]))
                continue
            time.sleep(0.4)
            whole, one = timed(editor, options.seconds, options.pass_name)
            editor.must("set_raster_debug", {switch: True})
            rows.append((switch, whole_on - whole, pass_on - one))
        time.sleep(0.4)
        whole_again, pass_again = timed(editor, options.seconds, options.pass_name)
        print("  everything on again: whole %.2f ms, %s %.2f ms" % (whole_again, options.pass_name, pass_again))
        for switch, whole_saved, pass_saved in sorted(rows, key=lambda row: -row[2]):
            print("  %-26s off saves %+6.2f ms of the pass, %+6.2f ms of the whole" % (switch, pass_saved, whole_saved))
        results[name] = {"whole": whole_on, "pass": pass_on, "saved": {row[0]: {"pass": row[2], "whole": row[1]} for row in rows}}
    if options.out:
        with open(options.out, "w") as handle:
            json.dump(results, handle, indent=1)
    editor.must("game_time", {"clock": True})
    editor.command("game_weather", {"clock": True})


main()
