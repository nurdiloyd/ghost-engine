#!/usr/bin/env python3
"""The editor-tabs spike (.claude/plans/editor-tabs.md, M0), Windows only.

Two editors of your own, opened with `dev.py open <name>`, are driven by
their agent ports through the Debug commands set_window_visible and
set_window_frame:

  python ghost-engine-source/tabs-spike.py swap <portA> <portB>
      The handover once: the hidden one is placed at the shown one's frame,
      shown, and then the shown one hidden. Run it again to swap back.
  python ghost-engine-source/tabs-spike.py swap <portA> <portB> --times 20 --every 1.5
      The same, back and forth, to watch.
  python ghost-engine-source/tabs-spike.py rate <port> [--seconds 5]
      Frames a second and CPU of the editor on that port, as it is now.

Nothing here decides anything; it measures. It never drives an editor it was
not pointed at.
"""
import argparse
import ctypes
import ctypes.wintypes
import json
import os
import sys
import time
import urllib.error
import urllib.request

AGENT = os.environ.get("GHOST_AGENT", "tabs-spike")


def call(port, path, body=None, timeout=60):
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data,
                                     headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return response.read()


def command(port, name, args=None, timeout=60):
    answer = json.loads(call(port, "/command", {"name": name, "args": args or {}, "timeoutSeconds": timeout},
                             timeout=timeout + 5))
    return answer


def state(port):
    return json.loads(call(port, "/state"))


def window(port):
    return state(port)["window"]


class FileTime(ctypes.Structure):
    _fields_ = [("low", ctypes.wintypes.DWORD), ("high", ctypes.wintypes.DWORD)]


class MemoryCounters(ctypes.Structure):
    _fields_ = [("cb", ctypes.wintypes.DWORD), ("PageFaultCount", ctypes.wintypes.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t)]


def open_process(pid):
    queryLimited = 0x1000
    synchronize = 0x00100000
    queryInformation = 0x0400
    vmRead = 0x0010
    return ctypes.windll.kernel32.OpenProcess(queryLimited | synchronize | queryInformation | vmRead, False, pid)


def cpu_seconds(handle):
    creation, exited, kernel, user = FileTime(), FileTime(), FileTime(), FileTime()
    ctypes.windll.kernel32.GetProcessTimes(handle, ctypes.byref(creation), ctypes.byref(exited),
                                           ctypes.byref(kernel), ctypes.byref(user))
    return ((kernel.high << 32 | kernel.low) + (user.high << 32 | user.low)) / 1e7


def working_set_megabytes(handle):
    counters = MemoryCounters()
    counters.cb = ctypes.sizeof(MemoryCounters)
    ctypes.windll.psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb)
    return counters.WorkingSetSize / (1024 * 1024)


def pid_of(port):
    return state(port)["agentServer"]["identity"]["pid"]


def rate(port, seconds):
    """Frames a second (swaps over the editor's own clock) and the share of one
    core the process used over `seconds`."""
    handle = open_process(pid_of(port))
    first = window(port)
    firstCpu = cpu_seconds(handle)
    firstWall = time.perf_counter()
    time.sleep(seconds)
    last = window(port)
    lastCpu = cpu_seconds(handle)
    lastWall = time.perf_counter()
    framesPerSecond = (last["swaps"] - first["swaps"]) / (last["clockSeconds"] - first["clockSeconds"])
    corePercent = 100.0 * (lastCpu - firstCpu) / (lastWall - firstWall)
    result = {"visible": last["visible"], "framesPerSecond": round(framesPerSecond, 2),
              "corePercent": round(corePercent, 1), "workingSetMB": round(working_set_megabytes(handle), 1)}
    ctypes.windll.kernel32.CloseHandle(handle)
    return result


def swap_once(portA, portB):
    """The handover: the one shown is the front; the other takes its frame, is
    shown, and only then the front is hidden."""
    windowA = window(portA)
    windowB = window(portB)
    if windowA["visible"] == windowB["visible"]:
        # Not a handover yet: start with A in front and B behind at A's frame.
        command(portB, "set_window_frame", {"frame": windowA["frame"]})
        command(portA, "set_window_visible", {"visible": True})
        command(portB, "set_window_visible", {"visible": False})
        return {"front": portA, "note": "set up: A shown, B hidden at A's frame"}
    front, behind = (portA, portB) if windowA["visible"] else (portB, portA)
    frame = (windowA if front == portA else windowB)["frame"]
    started = time.perf_counter()
    command(behind, "set_window_frame", {"frame": frame})
    command(behind, "set_window_visible", {"visible": True})
    shownAt = time.perf_counter()
    command(front, "set_window_visible", {"visible": False})
    hiddenAt = time.perf_counter()
    after = window(behind)
    return {"front": behind, "frameAndShowMs": round((shownAt - started) * 1000, 1),
            "wholeMs": round((hiddenAt - started) * 1000, 1), "frontIsForeground": after.get("foreground"),
            "frontFrameMatches": after["frame"] == frame}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    swapParser = sub.add_parser("swap")
    swapParser.add_argument("portA", type=int)
    swapParser.add_argument("portB", type=int)
    swapParser.add_argument("--times", type=int, default=1)
    swapParser.add_argument("--every", type=float, default=1.5)
    rateParser = sub.add_parser("rate")
    rateParser.add_argument("port", type=int)
    rateParser.add_argument("--seconds", type=float, default=5.0)
    arguments = parser.parse_args()
    if arguments.mode == "rate":
        print(json.dumps(rate(arguments.port, arguments.seconds)))
        return 0
    for index in range(arguments.times):
        print(json.dumps(swap_once(arguments.portA, arguments.portB)))
        sys.stdout.flush()
        if index + 1 < arguments.times:
            time.sleep(arguments.every)
    return 0


if __name__ == "__main__":
    sys.exit(main())
