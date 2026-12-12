"""graphics-quality.md's baseline views of Sands: the same pictures, taken again.

Sands (Desert Sweepers) must be open in the editor at --port, or be the player
there, with its Game view on show. The script starts a held run on fresh
saves (an editor), or takes the run that is going (a player, --player), then
for each view holds the hour and the weather, puts the player there, lets the
picture settle, saves the Game view's PNG and, with --measure, times the
frame for that many seconds (measure_render) and writes what it answered to
<out>/times.json.

    python .claude/plans/graphics-quality-views.py --port 9094 --out <dir>
        [--measure 2] [--only camp-1030,dunes-2200] [--player]

Pure Python: nothing to install.
"""
import argparse
import json
import os
import time
import urllib.error
import urllib.request

AGENT = "graphics-quality-views"

# name: (x, z, yawDegrees, pitchDegrees, hour, weather)
START_X = -17.5
START_Z = -54.0
DRY = {"overcast": 0.0, "drizzle": 0.0, "wetness": 0.0}
WET = {"overcast": 1.0, "drizzle": 1.0, "wetness": 1.0}
VIEWS = [
    ("camp-1030", START_X, START_Z, 90.0, -5.0, 10.5, DRY),
    ("dunes-1030", START_X, START_Z, 270.0, -5.0, 10.5, DRY),
    ("feet-1030", START_X, START_Z, 270.0, -60.0, 10.5, DRY),
    ("far-1630", START_X, START_Z, 180.0, -2.0, 16.5, DRY),
    ("dunes-1630", START_X, START_Z, 270.0, -5.0, 16.5, DRY),
    ("dunes-1730", START_X, START_Z, 270.0, -5.0, 17.5, DRY),
    ("camp-2200", START_X, START_Z, 90.0, -5.0, 22.0, DRY),
    ("dunes-2200", START_X, START_Z, 270.0, -5.0, 22.0, DRY),
    ("vehicles-1030", -52.0, -56.0, 250.0, -8.0, 10.5, DRY),
    ("camp-drizzle", START_X, START_Z, 90.0, -5.0, 10.5, WET),
]


def endpoint_token(port):
    """A development export's server answers only its own token, which its endpoint file holds."""
    folder = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine", "agents")
    if not os.path.isdir(folder):
        return ""
    for name in os.listdir(folder):
        if not name.endswith(".json"):
            continue
        try:
            with open(os.path.join(folder, name)) as handle:
                endpoint = json.load(handle)
        except (OSError, ValueError):
            continue
        if endpoint.get("port") == port:
            return endpoint.get("token", "")
    return ""


class Editor:
    def __init__(self, port):
        self.base = "http://127.0.0.1:%d" % port
        self.headers = {"Content-Type": "application/json", "X-Ghost-Agent": AGENT}
        token = endpoint_token(port)
        if token:
            self.headers["X-Ghost-Token"] = token

    def command(self, name, arguments=None, timeout_seconds=300):
        body = json.dumps({"name": name, "args": arguments or {}, "timeoutSeconds": timeout_seconds}).encode()
        request = urllib.request.Request(self.base + "/command", data=body, headers=self.headers)
        try:
            with urllib.request.urlopen(request, timeout=timeout_seconds + 20) as response:
                return json.loads(response.read().decode())
        except urllib.error.HTTPError as error:
            raise SystemExit("%s: HTTP %d %s" % (name, error.code, error.read().decode()[:600]))

    def must(self, name, arguments=None):
        answer = self.command(name, arguments)
        if not answer.get("ok"):
            raise SystemExit("%s: %s" % (name, answer.get("message")))
        return answer.get("data") or {}

    def game_picture(self, path):
        request = urllib.request.Request(self.base + "/screenshot?view=game", headers=self.headers)
        with urllib.request.urlopen(request, timeout=120) as response:
            data = response.read()
        with open(path, "wb") as handle:
            handle.write(data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--measure", type=float, default=0.0)
    parser.add_argument("--only", default="")
    parser.add_argument("--player", action="store_true")
    parser.add_argument("--settle", type=float, default=2.0)
    options = parser.parse_args()

    os.makedirs(options.out, exist_ok=True)
    editor = Editor(options.port)
    wanted = [name for name in options.only.split(",") if name]

    if not options.player:
        editor.command("stop")
        editor.must("set_view", {"view": "game"})
        editor.command("clear_game_saves")
        editor.must("wait_for_assets")
        editor.must("pause")
        editor.must("play")
        # The editor's Play opens on the test ground (Sands, 2026-11-28): a
        # new game in its place, the camp's world the views stand in.
        editor.must("game_save", {"action": "new"})
    else:
        editor.must("pause")
    editor.must("step_frames", {"count": 30})

    times = {}
    for name, x, z, yaw, pitch, hour, weather in VIEWS:
        if wanted and name not in wanted:
            continue
        editor.must("game_time", {"hour": hour})
        editor.must("game_weather", weather)
        editor.must("game_teleport", {"x": x, "z": z, "yawDegrees": yaw, "pitchDegrees": pitch})
        editor.must("step_frames", {"count": 20})
        # The clouds' picture is laid into the frames before it, and the sky's
        # tables follow the hour on a thread of their own: drawn frames, not
        # steps, settle both.
        time.sleep(options.settle)
        editor.game_picture(os.path.join(options.out, name + ".png"))
        line = name
        if options.measure > 0.0:
            measured = editor.must("measure_render", {"seconds": options.measure})
            times[name] = measured
            gpu = measured.get("gpuMs") or {}
            target = measured.get("target") or {}
            line += "  %dx%d  gpu median %.2f p95 %.2f ms" % (
                target.get("width", 0), target.get("height", 0), gpu.get("median", 0.0), gpu.get("p95", 0.0))
            for each in measured.get("passes") or []:
                each_gpu = each.get("gpuMs") or {}
                line += "\n    %-22s %6.2f ms  %5d draws  %9d vertices" % (
                    "  " * each.get("depth", 0) + each.get("name", "?"), each_gpu.get("median", 0.0),
                    each.get("drawCalls", 0), each.get("vertices", 0))
        print(line, flush=True)

    if times:
        with open(os.path.join(options.out, "times.json"), "w") as handle:
            json.dump(times, handle, indent=1)

    editor.must("game_time", {"clock": True})
    editor.command("game_weather", {"clock": True})
    if not options.player:
        editor.command("stop")
    editor.command("resume")


main()
