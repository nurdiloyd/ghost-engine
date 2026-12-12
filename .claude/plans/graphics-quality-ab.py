"""A switch's cost, measured fairly on a GPU something else may share (graphics-quality.md M2).

    python .claude/plans/graphics-quality-ab.py --port 9094 --switch cullBackFaces [--view camp-1030]
        [--rounds 4] [--seconds 2] [--passes opaque,instanced,cascade 3]
    python .claude/plans/graphics-quality-ab.py --port 9094 --quality samples=1 [...]

Sands must be open in the editor at --port, its Game view on show. The script puts the player at one of
graphics-quality-views.py's views, held, then times the frame (measure_render) with set_raster_debug's switch on
and off by turns, `rounds` times each, so whatever else the GPU does falls on both alike; it prints each pass's
median of medians on and off, and the frame's. The switch is left on. With --quality key=value it turns a
QualitySettings key (set_display's quality) to the value and back to its default by turns instead: "on" is the
default, "off" the value; the default is left.

Pure Python: nothing to install.
"""
import argparse
import importlib.util
import json
import os
import statistics
import time

spec = importlib.util.spec_from_file_location(
    "views", os.path.join(os.path.dirname(os.path.abspath(__file__)), "graphics-quality-views.py"))
views_source = open(spec.origin, encoding="utf-8").read()
# The views table and the editor's client only, not its main().
namespace = {}
exec(views_source.split("\ndef main():")[0], namespace)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--switch", default="")
    parser.add_argument("--quality", default="")
    parser.add_argument("--view", default="camp-1030")
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--seconds", type=float, default=2.0)
    parser.add_argument("--passes", default="")
    options = parser.parse_args()

    editor = namespace["Editor"](options.port)
    view = [entry for entry in namespace["VIEWS"] if entry[0] == options.view][0]
    name, x, z, yaw, pitch, hour, weather = view
    editor.command("stop")
    editor.must("set_view", {"view": "game"})
    editor.must("wait_for_assets")
    editor.must("pause")
    editor.must("play")
    editor.must("step_frames", {"count": 30})
    editor.must("game_time", {"hour": hour})
    editor.must("game_weather", weather)
    editor.must("game_teleport", {"x": x, "z": z, "yawDegrees": yaw, "pitchDegrees": pitch})
    editor.must("step_frames", {"count": 20})
    time.sleep(2.0)

    defaults = {"textureLargestSide": 0, "shadowMapSize": 0, "samples": 4, "ambientOcclusion": True,
                "contactShadows": True, "softShadows": True, "sharpness": 0.25}
    quality_key, quality_value = "", None
    if options.quality:
        quality_key, text = options.quality.split("=", 1)
        quality_value = json.loads(text)

    def apply(state):
        if quality_key:
            value = defaults[quality_key] if state else quality_value
            editor.must("set_display", {"quality": {quality_key: value}})
            # A texture limit loads every texture again.
            editor.must("wait_for_assets")
        else:
            editor.must("set_raster_debug", {options.switch: state})

    results = {True: {}, False: {}}
    for round_index in range(options.rounds):
        for state in (True, False):
            apply(state)
            time.sleep(0.5)
            measured = editor.must("measure_render", {"seconds": options.seconds})
            frame = (measured.get("gpuMs") or {}).get("median", 0.0)
            results[state].setdefault("frame", []).append(frame)
            for each in measured.get("passes") or []:
                results[state].setdefault(each.get("name", "?"), []).append(
                    (each.get("gpuMs") or {}).get("median", 0.0))
    apply(True)

    wanted = [part for part in options.passes.split(",") if part]
    names = ["frame"] + (wanted or sorted(name for name in results[True] if name != "frame"))
    print("%s at %s, %d rounds: on / off (ms, median of medians)" % (options.switch or options.quality, options.view,
                                                                       options.rounds))
    for each in names:
        on = statistics.median(results[True].get(each, [0.0]))
        off = statistics.median(results[False].get(each, [0.0]))
        if on == 0.0 and off == 0.0:
            continue
        print("  %-24s %7.3f  %7.3f  %+7.3f" % (each, on, off, on - off))

    editor.must("game_time", {"clock": True})
    editor.command("game_weather", {"clock": True})
    editor.command("stop")
    editor.command("resume")


main()
