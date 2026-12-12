"""Samples the screen over an editor window while its tabs switch, and counts
frames brighter than either steady state (a white flash). Windows only.

  python editor-tabs-flash-measure.py <agent port of one of its tabs>
      [--switches 20] [--new-tabs 3] [--close-new]

The port is a tab of an editor window of your own (editor-tabs-shell.md): it
opens new tabs in that window and switches between them, so the window must
stay uncovered while it runs. The window's place is asked of its shell, which
is found from the tab (list_tabs' `shell`, and that process's endpoint file).

Written by the session that built the tabs as a process a window, which
measured 12 of 16 switches and both new tabs white with it on 2026-11-23, and
turned to the shell's window on 2026-11-24. It is the acceptance of
editor-tabs-shell.md.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import sys
import threading
import time
import urllib.request

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
                ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


def request(port, path, body=None, timeout=70):
    data = json.dumps(body).encode() if body is not None else None
    headers = {"X-Ghost-Agent": "flash-measure"}
    if data is not None:
        headers["Content-Type"] = "application/json"
    asked = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data, headers=headers)
    with urllib.request.urlopen(asked, timeout=timeout) as response:
        return json.loads(response.read())


def call(port, name, args=None, timeout=60):
    return request(port, "/command", {"name": name, "args": args or {}, "timeoutSeconds": timeout}, timeout + 10)


def shell_port(tabPort):
    """The agent port of the window's shell, from the tab's word of which process it is."""
    shellProcess = call(tabPort, "list_tabs")["data"].get("shell", 0)
    endpoints = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine", "agents")
    with open(os.path.join(endpoints, "%d.json" % shellProcess), encoding="utf-8") as handle:
        return json.load(handle)["port"]


class Sampler(threading.Thread):
    def __init__(self, region):
        super().__init__(daemon=True)
        self.region = region
        self.samples = []
        self.running = True

    def run(self):
        x, y, width, height = self.region
        screen = user32.GetDC(0)
        memory = gdi32.CreateCompatibleDC(screen)
        bitmap = gdi32.CreateCompatibleBitmap(screen, width, height)
        gdi32.SelectObject(memory, bitmap)
        header = BITMAPINFOHEADER()
        header.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        header.biWidth = width
        header.biHeight = -height
        header.biPlanes = 1
        header.biBitCount = 32
        buffer = ctypes.create_string_buffer(width * height * 4)
        while self.running:
            gdi32.BitBlt(memory, 0, 0, width, height, screen, x, y, 0x00CC0020)
            gdi32.GetDIBits(memory, bitmap, 0, height, buffer, ctypes.byref(header), 0)
            data = buffer.raw
            mean = sum(data) / len(data)
            self.samples.append((time.perf_counter(), mean))
        gdi32.DeleteObject(bitmap)
        gdi32.DeleteDC(memory)
        user32.ReleaseDC(0, screen)


def flashes(samples, start, end, steadyBefore, steadyAfter):
    window = [mean for when, mean in samples if start <= when <= end]
    ceiling = max(steadyBefore, steadyAfter) + 30
    return sum(1 for mean in window if mean > ceiling), max(window) if window else 0, len(window)


def steady(samples, start, end):
    window = [mean for when, mean in samples if start <= when <= end]
    return sum(window) / len(window) if window else 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port", type=int)
    parser.add_argument("--switches", type=int, default=20)
    parser.add_argument("--new-tabs", type=int, default=3)
    parser.add_argument("--close-new", action="store_true", help="close the tabs it opened when it is done")
    arguments = parser.parse_args()
    port = arguments.port

    shell = shell_port(port)
    window = request(shell, "/state")["window"]
    scale = window.get("contentScale", 1.0)
    frameX, frameY, frameWidth, frameHeight = [int(round(value * scale)) for value in window["frame"]]
    # The middle of the window, below the strip and the bar: a small patch, so
    # the sampler keeps up with the display (one sample a composed frame).
    width = 96
    height = 96
    region = (frameX + frameWidth // 2 - width // 2, frameY + frameHeight // 2 - height // 2, width, height)
    sampler = Sampler(region)
    sampler.start()
    time.sleep(0.5)

    # Asked of the shell throughout: a tab an agent asks is one it drives.
    events = []
    opened = []
    for index in range(arguments.new_tabs):
        before = time.perf_counter()
        answer = call(shell, "new_tab", {})
        time.sleep(2.0)
        events.append(("new_tab", before, time.perf_counter()))
        if not answer.get("ok"):
            print("new_tab:", answer.get("message"))
        else:
            opened.append(answer["data"]["pid"])

    tabs = call(shell, "list_tabs")["data"]["tabs"]
    pids = [tab["pid"] for tab in tabs]
    print("tabs:", pids, "region:", region)
    answers = []
    for index in range(arguments.switches):
        target = pids[index % len(pids)]
        time.sleep(0.4)
        before = time.perf_counter()
        call(shell, "select_tab", {"pid": target})
        answers.append((time.perf_counter() - before) * 1000.0)
        time.sleep(0.4)
        events.append(("select_tab", before, time.perf_counter()))
    time.sleep(0.3)
    sampler.running = False
    sampler.join()
    if arguments.close_new:
        for processId in opened:
            call(shell, "close_tab", {"pid": processId})

    samples = sampler.samples
    duration = samples[-1][0] - samples[0][0]
    print("samples %d over %.1f s (%.0f a second)" % (len(samples), duration, len(samples) / duration))
    total = {"new_tab": [0, 0], "select_tab": [0, 0]}
    for kind, start, end in events:
        steadyBefore = steady(samples, start - 0.3, start - 0.02)
        steadyAfter = steady(samples, end - 0.2, end)
        count, peak, seen = flashes(samples, start, end, steadyBefore, steadyAfter)
        total[kind][0] += 1
        total[kind][1] += 1 if count else 0
        print("%-10s steady %.0f -> %.0f, peak %.0f, bright samples %d of %d" %
              (kind, steadyBefore, steadyAfter, peak, count, seen))
    result = {kind: {"events": value[0], "withFlash": value[1]} for kind, value in total.items()}
    if answers:
        answers.sort()
        result["selectAnswerMs"] = {"median": round(answers[len(answers) // 2], 1),
                                    "p95": round(answers[max(int(len(answers) * 0.95) - 1, 0)], 1),
                                    "max": round(answers[-1], 1)}
    print("RESULT", json.dumps(result))


if __name__ == "__main__":
    sys.exit(main())
