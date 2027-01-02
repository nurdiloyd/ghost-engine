#!/usr/bin/env python3
"""The editor's tabs, end to end (.claude/plans/editor-tabs-shell.md). Windows.

Starts one editor of this checkout's newest build on a fresh data folder of
its own (ghost-engine-workspace/editors/tabs-test/). The process it starts is
the window's shell, on the port it was given, and draws Home: a tab on Home
is no process (D10). Through the commands of the shell and of the tabs, and
by input on the shell, it checks:

- the shell's window is the one shown, on Home; a project opened there is a
  tab's process in that tab's place, whose window is never shown, drawn at
  the window's size less the strip;
- new_tab on Home, at once and with no process, asked of the shell or of a
  tab; a project open in another tab refused;
- select_tab back and forth: each answered once the window shows that tab,
  and how long that took;
- what the editor says each tab and the window take of the machine is what
  the system says of those processes, in the shell's answer and in a tab's;
- a tab behind works in full (play, step, a picture of its game) while the
  shell keeps the display's rate; an idle tab behind sleeps (under 5 % of
  a core, where one that does not sleep costs 12 to 16);
- a run no one can see, in a tab behind and in a minimised window, goes on
  at the clock's pace with its picture left out, and a held one sleeps;
- a pointer passing over a stopped game's panels has its last picture shown
  again, and an agent's change has it drawn;
- the strip by input on the shell: a click on a tab, Ctrl+T, Ctrl+Tab,
  Ctrl+1, Ctrl+W, a tab's close, Home at its left end, which ends the tab
  in front and puts a tab on Home in its place (as go_home in a tab does),
  and Settings at its right end, which opens Home's settings popup;
- keys through the shell into the tab in front;
- the window resized: the tab in front and a tab behind follow;
- a second launch on the folder becomes a tab of the window and ends;
- close_tab of the front shows its neighbour;
- the front killed outright: another tab is shown within a second, the shell
  drawing throughout, and the ended tab, selected, opens its project again;
- a hung front tab (suspended): the shell goes on at the display's rate, the
  tab is marked not responding and is ended by force;
- close_window asks while a tab is busy, and with force ends every tab and
  the shell, each with exit code 0.

  python ghost-engine-source/tabs-test.py [--switches 100] [--dialog]

--dialog also opens the system's folder picker from Home, which the shell
shows over its window for a second. It drives only the editors it started,
and closes them at the end. The flash a switch must not show is another
script's: .claude/tools/editor-tabs-flash-measure.py.
"""
import argparse
import ctypes
import ctypes.wintypes
import glob
import json
import os
import shutil
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CHECKOUT = os.path.dirname(HERE)
AGENT = "tabs-test"
FIRST_PORT = 9160
# From the window's top to where a tab's picture begins, at the theme's
# defaults and 100 %: the strip, which is WindowPadding (4), a tab as tall
# as HeightButton (26) and CardPadding (3.5: a panel's gap and the stroke of
# the strip's bottom edge), ended on a whole pixel (CLAUDE.md, "TABS").
STRIP_HEIGHT = 34
# The line the strip's tabs and buttons are centred on.
STRIP_CENTRE = 17

kernel32 = ctypes.windll.kernel32
user32 = ctypes.windll.user32
SYNCHRONIZE = 0x00100000
QUERY_LIMITED = 0x1000
PROCESS_SUSPEND_RESUME = 0x0800
STILL_ACTIVE = 259

failures = []


def newest_build(debug=False):
    """The newest development build of this checkout, "GE <n> - Dev" (since
    2026-12-10 the optimised one), or with `debug` "GE <n> - Dev Debug"."""
    desktop = os.path.join(os.path.expanduser("~"), "Desktop")
    # The checkout's archive/releases since 2026-12-13, its
    # ghost-engine-workspace/export from 2026-12-06, Desktop/project-engine/exports
    # from 2026-12-05, the Desktop itself before.
    folders = (glob.glob(os.path.join(CHECKOUT, "archive", "releases", "GE * - Dev*"))
               + glob.glob(os.path.join(CHECKOUT, "ghost-engine-workspace", "export", "GE * - Dev*"))
               + glob.glob(os.path.join(desktop, "project-engine", "exports", "GE * - Dev*"))
               + glob.glob(os.path.join(desktop, "GE * - Dev*")))
    name = os.path.basename(CHECKOUT)
    marker = " - Dev Debug" if debug else " - Dev"
    suffix = marker if not os.path.dirname(CHECKOUT).endswith("worktrees") else "%s (%s)" % (marker, name)
    candidates = []
    for folder in folders:
        if os.path.basename(folder).endswith(suffix):
            for executable in glob.glob(os.path.join(folder, "*.exe")):
                if "GhostPlayer" not in executable:
                    candidates.append((os.path.getmtime(executable), executable))
    return max(candidates)[1] if candidates else None


def call(port, path, body=None, timeout=60, headers=None):
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data,
                                     headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json",
                                              **(headers or {})})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return response.read()


def command(port, name, args=None, timeout=120):
    try:
        return json.loads(call(port, "/command", {"name": name, "args": args or {}, "timeoutSeconds": timeout},
                               timeout + 10))
    except urllib.error.HTTPError as refusal:
        return {"ok": False, "message": "HTTP %d: %s" % (refusal.code, refusal.read().decode("utf-8", "replace"))}
    except OSError as failure:
        return {"ok": False, "message": "no answer: %s" % failure}


def state(port):
    return json.loads(call(port, "/state", None, 30))


def check(what, condition, detail=""):
    print("%s %s%s" % ("ok  " if condition else "FAIL", what, (" (" + str(detail) + ")") if detail != "" else ""))
    if not condition:
        failures.append(what)
    return condition


def open_process(processId):
    return kernel32.OpenProcess(SYNCHRONIZE | QUERY_LIMITED, False, processId)


def exit_code(handle):
    code = ctypes.wintypes.DWORD()
    kernel32.GetExitCodeProcess(handle, ctypes.byref(code))
    return code.value


def is_alive(processId):
    handle = kernel32.OpenProcess(QUERY_LIMITED, False, processId)
    if not handle:
        return False
    alive = exit_code(handle) == STILL_ACTIVE
    kernel32.CloseHandle(handle)
    return alive


def suspend(processId, isSuspended):
    handle = kernel32.OpenProcess(PROCESS_SUSPEND_RESUME, False, processId)
    if isSuspended:
        ctypes.windll.ntdll.NtSuspendProcess(handle)
    else:
        ctypes.windll.ntdll.NtResumeProcess(handle)
    kernel32.CloseHandle(handle)


def process_seconds(processId):
    handle = kernel32.OpenProcess(QUERY_LIMITED, False, processId)
    times = [ctypes.wintypes.FILETIME() for index in range(4)]
    kernel32.GetProcessTimes(handle, *[ctypes.byref(entry) for entry in times])
    kernel32.CloseHandle(handle)
    return sum((entry.dwHighDateTime << 32 | entry.dwLowDateTime) for entry in times[2:]) / 1.0e7


class MemoryCounters(ctypes.Structure):
    """PROCESS_MEMORY_COUNTERS_EX2 (Windows 10 22H2 and after)."""
    _fields_ = [("cb", ctypes.wintypes.DWORD), ("pageFaultCount", ctypes.wintypes.DWORD)] + \
               [(name, ctypes.c_size_t) for name in (
                   "peakWorkingSet", "workingSet", "peakPagedPool", "pagedPool", "peakNonPagedPool", "nonPagedPool",
                   "pagefile", "peakPagefile", "privateUsage", "privateWorkingSet")] + \
               [("sharedCommit", ctypes.c_ulonglong)]


def process_memory(processId):
    """What Task Manager gives as a process's memory, or its private bytes
    where the system does not tell it, as the editor does."""
    counters = MemoryCounters()
    counters.cb = ctypes.sizeof(counters)
    handle = kernel32.OpenProcess(QUERY_LIMITED, False, processId)
    kernel32.K32GetProcessMemoryInfo(ctypes.c_void_p(handle), ctypes.byref(counters), counters.cb)
    kernel32.CloseHandle(handle)
    return counters.privateWorkingSet or counters.privateUsage


def top_level_window_of(processId):
    """The visible top-level window of a process, or 0."""
    found = []

    @ctypes.WINFUNCTYPE(ctypes.wintypes.BOOL, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)
    def look(window, _):
        owner = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == processId and user32.IsWindowVisible(window):
            found.append(window)
        return True

    user32.EnumWindows(look, 0)
    return found[0] if found else 0


def dialogs_of(processId):
    """The system dialogs (class #32770) that process shows."""
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)
    def visit(window, parameter):
        owner = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(owner))
        name = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(window, name, 64)
        if owner.value == processId and name.value == "#32770" and user32.IsWindowVisible(window):
            found.append(window)
        return True

    user32.EnumWindows(visit, 0)
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--switches", type=int, default=100)
    parser.add_argument("--dialog", action="store_true")
    parser.add_argument("--keep", action="store_true", help="leave the window open at the end")
    parser.add_argument("--debug", action="store_true", help="the newest Debug build (dev.py build --debug)")
    arguments = parser.parse_args()

    executable = newest_build(arguments.debug)
    if executable is None:
        print("No development build in ghost-engine-workspace/export: python ghost-engine-source/dev.py build")
        return 1
    directory = os.path.join(CHECKOUT, "ghost-engine-workspace", "editors", "tabs-test")
    shutil.rmtree(directory, ignore_errors=True)
    os.makedirs(os.path.join(directory, "work"), exist_ok=True)
    shellPort = FIRST_PORT
    environment = dict(os.environ)
    environment["GHOST_DATA_DIR"] = directory
    environment["GHOST_AGENT_PORT"] = str(shellPort)
    for name in ("GHOST_TABS", "GHOST_OFFSCREEN_FRAME", "GHOST_TAB_CHILD"):
        environment.pop(name, None)
    shellLaunch = subprocess.Popen([executable], cwd=os.path.dirname(executable), env=environment,
                                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.time() + 30
    isUp = False
    while time.time() < deadline and not isUp:
        try:
            state(shellPort)
            isUp = True
        except OSError:
            time.sleep(0.3)
    if not check("the shell answers on the port the launch was given", isUp, shellPort):
        shellLaunch.kill()
        return 1

    def shell_record():
        with open(os.path.join(directory, "work", "tabs", "shell.json"), encoding="utf-8") as handle:
            return json.load(handle)

    time.sleep(1.0)
    shell = shell_record()
    check("the process started is the shell, on the launch's port",
          shell["pid"] == shellLaunch.pid and shell["agentPort"] == shellPort, shell)
    handles = {}

    def tabs():
        listed = command(shellPort, "list_tabs")["data"]
        for tab in listed["tabs"]:
            if not tab["home"] and tab["pid"] not in handles and not tab["ended"]:
                handles[tab["pid"]] = open_process(tab["pid"])
        return listed

    def tab_of(listed, processId):
        found = [tab for tab in listed["tabs"] if tab["pid"] == processId]
        return found[0] if found else None

    def shell_input(event):
        call(shellPort, "/input", event)

    def frame():
        state(shellPort)

    def click(x, y):
        shell_input({"type": "mouse", "x": x, "y": y, "action": 0})
        frame()
        shell_input({"type": "mouse", "x": x, "y": y, "action": 1})
        shell_input({"type": "mouse", "x": x, "y": y, "action": 2})
        frame()
        time.sleep(0.25)

    def chord(key):
        # Down in one frame and up in a later one, as a hand does it: the
        # strip reads the keys' state a frame.
        shell_input({"type": "key", "key": 341, "action": 1})
        shell_input({"type": "key", "key": key, "action": 1})
        frame()
        frame()
        shell_input({"type": "key", "key": key, "action": 0})
        shell_input({"type": "key", "key": 341, "action": 0})
        frame()
        time.sleep(0.25)

    def open_from_home(arguments_, name="new_project"):
        """A project opened from the tab on Home in front: (pid, port, ms)."""
        started = time.perf_counter()
        answer = command(shellPort, name, arguments_, 300)
        milliseconds = (time.perf_counter() - started) * 1000.0
        data = answer.get("data", {})
        return answer, data.get("pid", 0), data.get("agentPort", 0), milliseconds

    # --- The window: Home is the shell's ---
    first = tabs()
    home = first["tabs"][0]["pid"] if first["tabs"] else 0
    check("one tab, on Home, no process, in front and shown",
          len(first["tabs"]) == 1 and first["tabs"][0]["home"] and home < 0 and first["front"] == home and
          first["shown"] == home, first["tabs"])
    shellState = state(shellPort)
    check("the shell's window is shown and draws Home",
          shellState["window"]["visible"] and shellState["editor"]["screen"] == "home")

    # --- A project opened from Home: a tab's process in its place ---
    answer, tabA, portA, milliseconds = open_from_home({"title": "Tabs Test"})
    check("new_project on the shell opens it in a tab of its own, with its pid and port",
          answer.get("ok") and tabA > 0 and portA > 0 and answer["data"].get("followAgentPort") == portA,
          answer.get("message", ""))
    print("     new_project from Home, to its tab's answer: %.0f ms" % milliseconds)
    now = tabs()
    check("the project's tab took the place of the tab on Home, in front and shown",
          len(now["tabs"]) == 1 and now["front"] == tabA and now["shown"] == tabA, now["tabs"])
    tabState = state(portA)
    shellState = state(shellPort)
    check("the tab's window is not shown, and the shell's screen is its own",
          not tabState["window"]["visible"] and shellState["editor"]["screen"] == "shell" and
          tabState["editor"]["screen"] == "project")
    check("the tab draws at the window's size less the strip",
          tabState["window"]["points"] == [shellState["window"]["points"][0],
                                           shellState["window"]["points"][1] - STRIP_HEIGHT],
          "%s in %s" % (tabState["window"]["points"], shellState["window"]["points"]))
    projectDirectory = tabState.get("project", {}).get("directory") or \
        [project for project in command(shellPort, "list_projects")["data"]["projects"]
         if project["title"] == "Tabs Test"][0]["directory"]

    # --- New tabs on Home: no process, at once ---
    homeTimes = []
    for index in range(10):
        started = time.perf_counter()
        answer = command(shellPort, "new_tab", {})
        homeTimes.append((time.perf_counter() - started) * 1000.0)
        made = answer.get("data", {}).get("pid", 0)
        if index < 9:
            command(shellPort, "close_tab", {"pid": made})
    homeB = made
    now = tabs()
    check("new_tab asked of the shell is a tab on Home, in front and shown at once",
          answer.get("ok") and homeB < 0 and now["front"] == homeB and now["shown"] == homeB and
          len(now["tabs"]) == 2, answer.get("message", ""))
    homeTimes.sort()
    print("     new_tab on Home, from the command to its answer: median %.1f ms, most %.1f ms" %
          (statistics.median(homeTimes), homeTimes[-1]))
    answer, other, otherPort, milliseconds = open_from_home({"path": projectDirectory}, "open_project")
    check("a project open in another tab is refused from Home", not answer.get("ok"), answer.get("message", ""))
    answer = command(shellPort, "new_tab", {"project": projectDirectory, "background": True})
    check("new_tab on a project open in a tab is refused", not answer.get("ok"), answer.get("message", ""))
    answer, tabB, portB, milliseconds = open_from_home({"title": "Second"})
    check("a second project opened from Home", answer.get("ok") and tabB > 0, answer.get("message", ""))
    print("     new_project from Home, to its tab's answer: %.0f ms" % milliseconds)
    answer = command(portA, "new_tab", {"background": True})
    homeC = answer.get("data", {}).get("pid", 0)
    time.sleep(0.6)
    now = tabs()
    check("a tab on Home asked of a tab, behind, is the shell's",
          answer.get("ok") and homeC < 0 and now["front"] == tabB and len(now["tabs"]) == 3, answer.get("message", ""))
    pids = [tab["pid"] for tab in now["tabs"]]

    # --- Switches ---
    times = []
    wrong = 0
    for index in range(arguments.switches):
        target = pids[index % len(pids)]
        started = time.perf_counter()
        answer = command(shellPort, "select_tab", {"pid": target})
        times.append((time.perf_counter() - started) * 1000.0)
        data = answer.get("data", {})
        if not answer.get("ok") or data.get("shown") != target or data.get("front") != target:
            wrong += 1
    times.sort()
    check("%d switches, each shown by the window" % arguments.switches, wrong == 0, "wrong %d" % wrong)
    print("     a switch, from the command to its answer: median %.1f ms, p95 %.1f ms, most %.1f ms" %
          (statistics.median(times), times[max(int(len(times) * 0.95) - 1, 0)], times[-1]))

    # --- What it takes of the machine ---
    # Said once a second of the second before, so it is read each second and
    # its mean held against the system's own count over the same stretch.
    command(portA, "play")
    time.sleep(3.0)
    processIds = [shell["pid"], tabA, tabB]
    secondsBefore = {processId: process_seconds(processId) for processId in processIds}
    measuredFrom = time.perf_counter()
    said = []
    for index in range(8):
        time.sleep(1.0)
        said.append(state(shellPort)["tabs"])
    measuredFor = time.perf_counter() - measuredFrom
    share = {processId: (process_seconds(processId) - secondsBefore[processId]) / measuredFor / os.cpu_count() * 100.0
             for processId in processIds}
    memory = {processId: process_memory(processId) for processId in processIds}
    for name, processId in (("the tab that plays", tabA), ("the tab that stands", tabB)):
        usages = [tab_of(one, processId)["usage"] for one in said]
        known = all(usages)
        cpuSaid = statistics.mean(usage["cpuPercent"] for usage in usages) if known else -1.0
        memorySaid = usages[-1]["memoryBytes"] if known else 0
        check("the processor %s takes is what the system says" % name,
              abs(cpuSaid - share[processId]) < max(0.5, share[processId] * 0.25),
              "%.2f %%, the system %.2f %%" % (cpuSaid, share[processId]))
        check("and its memory", abs(memorySaid - memory[processId]) < memory[processId] * 0.1,
              "%.0f MB, the system %.0f MB" % (memorySaid / 1048576.0, memory[processId] / 1048576.0))
    usages = [one["usage"] for one in said]
    cpuSaid = statistics.mean(usage["cpuPercent"] for usage in usages) if all(usages) else -1.0
    memorySaid = usages[-1]["memoryBytes"] if all(usages) else 0
    check("the window's processor is all of its processes'", abs(cpuSaid - sum(share.values())) < max(0.8, sum(share.values()) * 0.25),
          "%.2f %%, the system %.2f %%" % (cpuSaid, sum(share.values())))
    check("and its memory", abs(memorySaid - sum(memory.values())) < sum(memory.values()) * 0.1,
          "%.0f MB, the system %.0f MB" % (memorySaid / 1048576.0, sum(memory.values()) / 1048576.0))
    usageOfTab = state(portB)["tabs"]
    check("a tab says the same of the window", usageOfTab["usage"] is not None and
          abs(usageOfTab["usage"]["memoryBytes"] - sum(memory.values())) < sum(memory.values()) * 0.1, usageOfTab["usage"])
    command(portA, "stop")

    # --- A tab behind works ---
    command(shellPort, "select_tab", {"pid": tabB})
    swapsBefore = state(shellPort)["window"]["swaps"]
    clockBefore = state(shellPort)["window"]["clockSeconds"]
    command(portA, "pause")
    command(portA, "play")
    command(portA, "step_frames", {"count": 120}, 60)
    simulated = state(portA)["game"].get("simulatedSeconds")
    check("the tab behind stepped 120 frames", abs((simulated or 0) - 2.0) < 0.001, simulated)
    picture = call(portA, "/screenshot?view=game", None, 30)
    check("the tab behind gives a picture of its game", len(picture) > 1000, "%d bytes" % len(picture))
    command(portA, "stop")
    shellNow = state(shellPort)["window"]
    rate = (shellNow["swaps"] - swapsBefore) / max(shellNow["clockSeconds"] - clockBefore, 0.001)
    check("the shell kept the display's rate meanwhile", rate > 50.0, "%.1f frames a second" % rate)

    # An idle tab behind sleeps between frames. Not asked anything for a while
    # first. What it costs is said, and the bound is only that it sleeps: a tab
    # that does not costs 12 to 16 % of a core (editor-tabs.md M0).
    time.sleep(6.5)
    cpuBefore = process_seconds(tabA)
    time.sleep(10.0)
    idleShare = (process_seconds(tabA) - cpuBefore) / 10.0 * 100.0
    check("an idle tab behind sleeps", idleShare < 5.0, "%.2f %% of a core" % idleShare)

    # A run no one can see is stepped and not drawn: the tab behind's, and the
    # front's once the window is minimised. An agent's change keeps an editor
    # drawing for five seconds, so nothing is asked of them for longer first.
    def paces(port):
        read = state(port)
        return read["tabs"]["framesByPace"], read["game"].get("simulatedSeconds") or 0.0

    def frames_since(before, after):
        return {why: after[why] - before.get(why, 0) for why in after if after[why] != before.get(why, 0)}

    shellWindow = top_level_window_of(shell["pid"])
    command(portA, "resume")
    command(portA, "play")
    command(portB, "play")
    user32.ShowWindow(shellWindow, 6)
    time.sleep(6.0)
    before = [paces(portA), paces(portB)]
    time.sleep(3.0)
    after = [paces(portA), paces(portB)]
    user32.ShowWindow(shellWindow, 9)
    for place, then, now in (("in a tab behind", before[0], after[0]), ("in a minimised window", before[1], after[1])):
        frames = frames_since(then[0], now[0])
        check("a run %s goes on at the clock's pace" % place, 2.5 < now[1] - then[1] < 4.0,
              "%.2f s of game in 3 s" % (now[1] - then[1]))
        check("and its picture is left out", frames.get("run unseen", 0) > 100 and frames.get("run", 0) == 0, frames)
    command(portA, "pause")
    command(portB, "pause")
    time.sleep(6.0)
    before = [paces(portA), paces(portB)]
    time.sleep(3.0)
    after = [paces(portA), paces(portB)]
    for place, then, now in (("behind", before[0], after[0]), ("in front", before[1], after[1])):
        frames = frames_since(then[0], now[0])
        # A hand on the window wakes it for a second, whatever the run does.
        ownFrames = sum(count for why, count in frames.items() if why != "touch")
        check("a held run %s sleeps" % place, ownFrames < 40 and now[1] == then[1], frames)
    command(portA, "stop")
    command(portB, "stop")

    # The pointer over the panels: the interface is drawn with every frame,
    # the world that stands still under it four times a second.
    def pictures_while_wandering(seconds):
        counted = state(portB)["editor"]["gamePicture"]
        endAt = time.time() + seconds
        step = 0
        while time.time() < endAt:
            call(portB, "/input", {"type": "mouse", "x": 1200 - step % 40, "y": 300 + step % 90, "action": 0},
                 headers={"X-Ghost-As-User": "1"})
            step += 1
            time.sleep(0.01)
        now = state(portB)["editor"]["gamePicture"]
        return now["drawn"] - counted["drawn"], now["shownAgain"] - counted["shownAgain"]

    command(portB, "show_flow", {"shown": False})
    command(portB, "set_view", {"view": "scene"})
    command(shellPort, "select_tab", {"pid": tabB})
    pictures_while_wandering(1.5)
    drawn, shownAgain = pictures_while_wandering(2.0)
    check("a pointer over the panels shows a still picture again", shownAgain > 100 and drawn < 0.2 * shownAgain,
          "%d drawn, %d shown again" % (drawn, shownAgain))
    command(portB, "set_scene_zoom", {"percentage": 150})
    drawn, shownAgain = pictures_while_wandering(0.5)
    check("and a change of an agent's has it drawn with every frame", drawn > 20 and shownAgain == 0,
          "%d drawn, %d shown again" % (drawn, shownAgain))

    # --- The strip, by input on the shell ---
    command(shellPort, "select_tab", {"pid": pids[1]})
    time.sleep(0.3)
    # The strip begins with Home, 40 points wide; the first tab is after it.
    click(110, STRIP_CENTRE)
    check("a click on the strip's first tab selects it", tabs()["front"] == pids[0])
    countBefore = len(tabs()["tabs"])
    started = time.perf_counter()
    chord(84)
    now = tabs()
    check("Ctrl+T opens a tab on Home in front, shown at once",
          len(now["tabs"]) == countBefore + 1 and now["front"] < 0 and now["front"] not in pids and
          now["shown"] == now["front"], "%.0f ms" % ((time.perf_counter() - started) * 1000.0))
    homeD = now["front"]
    chord(258)
    check("Ctrl+Tab goes to the next tab", tabs()["front"] != homeD)
    chord(49)
    check("Ctrl+1 goes to the first tab", tabs()["front"] == tabs()["tabs"][0]["pid"])

    # --- Input through the shell into the tab in front ---
    command(shellPort, "select_tab", {"pid": tabB})
    time.sleep(2.0)
    chord(75)
    time.sleep(0.4)
    popup = state(portB)["editor"].get("popup")
    check("Ctrl+K through the shell opens the palette in the tab in front", popup == "palette", popup)
    time.sleep(1.8)
    shell_input({"type": "key", "key": 256, "action": 1})
    frame()
    time.sleep(0.1)
    shell_input({"type": "key", "key": 256, "action": 0})
    frame()
    time.sleep(0.4)
    popup = state(portB)["editor"].get("popup")
    check("Escape through the shell closes it", popup in (None, "", "none"), popup)

    # --- Settings, in the strip: Home's, the shell's ---
    windowWidth = state(shellPort)["window"]["points"][0]
    command(shellPort, "select_tab", {"pid": homeD})
    time.sleep(0.3)
    click(windowWidth - 162, STRIP_CENTRE)
    time.sleep(0.4)
    popup = state(shellPort)["editor"].get("popup")
    check("Settings in the strip opens Home's settings in the shell", popup == "settings", popup)
    # On the dim outside the popup.
    click(60, STRIP_HEIGHT + 400)
    time.sleep(0.4)
    popup = state(shellPort)["editor"].get("popup")
    check("a click outside closes it", popup in (None, "", "none"), popup)
    answer = command(shellPort, "show_tab_settings", {})
    popup = state(shellPort)["editor"].get("popup")
    check("show_tab_settings opens it on the tab on Home in front", answer.get("ok") and popup == "settings",
          answer.get("message", ""))
    answer = command(shellPort, "show_tab_settings", {"pid": tabA})
    check("show_tab_settings is refused for a tab with a project open", not answer.get("ok"), answer.get("message", ""))
    shell_input({"type": "key", "key": 256, "action": 1})
    frame()
    time.sleep(0.1)
    shell_input({"type": "key", "key": 256, "action": 0})
    frame()
    time.sleep(0.3)
    popup = state(shellPort)["editor"].get("popup")
    check("Escape closes it", popup in (None, "", "none"), popup)
    call(shellPort, "/release", {})

    # --- Home, in the strip: the tab's process ends, a tab on Home in its place ---
    command(shellPort, "select_tab", {"pid": tabB})
    time.sleep(1.8)
    indexB = [tab["pid"] for tab in tabs()["tabs"]].index(tabB)
    click(24, STRIP_CENTRE)
    deadline = time.time() + 10
    while time.time() < deadline and is_alive(tabB):
        time.sleep(0.1)
    now = tabs()
    placed = now["tabs"][indexB] if indexB < len(now["tabs"]) else {}
    check("Home in the strip ends the tab in front with exit code 0, a tab on Home in its place, shown",
          not is_alive(tabB) and exit_code(handles[tabB]) == 0 and placed.get("home") and
          now["front"] == placed.get("pid") and now["shown"] == now["front"] and
          state(shellPort)["editor"]["screen"] == "home", now["tabs"])
    answer = command(shellPort, "send_tab_home", {})
    check("send_tab_home is refused for a tab on Home", not answer.get("ok"), answer.get("message", ""))
    answer, tabB, portB, milliseconds = open_from_home({"path": [project for project in
                                                                 command(shellPort, "list_projects")["data"]["projects"]
                                                                 if project["title"] == "Second"][0]["directory"]},
                                                       "open_project")
    check("open_project on the shell opens it again in that tab's place", answer.get("ok") and tabB > 0 and
          tabs()["tabs"][indexB]["pid"] == tabB, answer.get("message", ""))
    print("     open_project from Home, to its tab's answer: %.0f ms" % milliseconds)
    answer = command(portB, "go_home")
    deadline = time.time() + 10
    while time.time() < deadline and is_alive(tabB):
        time.sleep(0.1)
    now = tabs()
    check("go_home in a tab ends it, a tab on Home in its place, and names the shell's port",
          answer.get("ok") and answer["data"].get("followAgentPort") == shellPort and not is_alive(tabB) and
          now["tabs"][indexB]["home"], answer.get("message", ""))
    command(shellPort, "select_tab", {"pid": now["tabs"][indexB]["pid"]})
    answer, tabB, portB, milliseconds = open_from_home({"path": [project for project in
                                                                 command(shellPort, "list_projects")["data"]["projects"]
                                                                 if project["title"] == "Second"][0]["directory"]},
                                                       "open_project")
    check("and it opens there again", answer.get("ok"), answer.get("message", ""))
    call(shellPort, "/release", {})

    # --- The folder picker, which the shell shows for Home ---
    if arguments.dialog:
        command(shellPort, "select_tab", {"pid": homeD})
        time.sleep(1.8)
        command(shellPort, "show_open_project_dialog")
        time.sleep(1.5)
        isAsked = state(shellPort)["editor"].get("openProjectDialog")
        shown = dialogs_of(shell["pid"])
        check("Home's folder picker is shown by the shell", bool(isAsked) and len(shown) >= 1,
              "asked %s, dialogs of the shell %d" % (isAsked, len(shown)))
        for dialog in shown:
            user32.PostMessageW(dialog, 0x0010, 0, 0)
        time.sleep(1.5)
        isAsked = state(shellPort)["editor"].get("openProjectDialog")
        check("the picker cancelled", not isAsked and len(dialogs_of(shell["pid"])) == 0,
              "asked %s, dialogs %d" % (isAsked, len(dialogs_of(shell["pid"]))))

    # --- The window resized ---
    command(shellPort, "select_tab", {"pid": tabB})
    time.sleep(0.6)
    frameBefore = state(shellPort)["window"]["frame"]
    command(shellPort, "set_window_frame", {"frame": [frameBefore[0], frameBefore[1], 1116, 708]})
    time.sleep(1.0)
    shellPoints = state(shellPort)["window"]["points"]
    frontPoints = state(portB)["window"]["points"]
    behindPoints = state(portA)["window"]["points"]
    check("a resized window resizes the tab in front and a tab behind",
          shellPoints != [1280, 751] and frontPoints == [shellPoints[0], shellPoints[1] - STRIP_HEIGHT] and
          behindPoints == frontPoints, "%s, front %s, behind %s" % (shellPoints, frontPoints, behindPoints))
    command(shellPort, "set_window_frame", {"frame": frameBefore})
    time.sleep(0.8)

    # --- A second launch ---
    countBefore = len(tabs()["tabs"])
    launch = subprocess.run([executable], env=environment, cwd=os.path.dirname(executable), timeout=30)
    time.sleep(0.5)
    now = tabs()
    check("a second launch ends with 0 and its tab on Home is in front",
          launch.returncode == 0 and len(now["tabs"]) == countBefore + 1 and now["front"] < 0 and
          now["front"] == now["shown"], "exit %s, tabs %d" % (launch.returncode, len(now["tabs"])))
    fifth = now["front"]

    # --- Closing tabs ---
    chord(87)
    time.sleep(0.5)
    now = tabs()
    check("Ctrl+W closes the tab on Home in front, and its neighbour is shown",
          fifth not in [tab["pid"] for tab in now["tabs"]] and now["front"] == now["shown"] and now["front"] != 0)
    command(shellPort, "select_tab", {"pid": homeC})
    time.sleep(0.3)
    command(shellPort, "close_tab", {})
    time.sleep(0.5)
    now = tabs()
    check("close_tab asked of the shell closes the tab in front", homeC not in [tab["pid"] for tab in now["tabs"]])

    # --- The tab in front killed outright ---
    command(shellPort, "select_tab", {"pid": tabA})
    time.sleep(0.6)
    swapsBefore = state(shellPort)["window"]["swaps"]
    subprocess.run(["taskkill.exe", "/F", "/PID", str(tabA)], capture_output=True)
    killedAt = time.perf_counter()
    replaced = None
    while time.perf_counter() - killedAt < 5.0:
        now = tabs()
        if now["front"] != tabA and now["shown"] == now["front"]:
            replaced = time.perf_counter() - killedAt
            break
        time.sleep(0.02)
    swapsAfter = state(shellPort)["window"]["swaps"]
    check("a killed front tab is replaced within a second", replaced is not None and replaced < 1.0,
          "%.2f s" % (replaced or -1))
    check("the shell drew throughout", swapsAfter - swapsBefore >= int((replaced or 0) * 50),
          "%d swaps" % (swapsAfter - swapsBefore))
    ended = [tab for tab in now["tabs"] if tab["pid"] == tabA]
    check("the killed tab stays in the strip, marked ended", len(ended) == 1 and ended[0]["ended"])
    answer = command(shellPort, "select_tab", {"pid": tabA})
    # As long as it needs, within reason: killed outright, it left the driver
    # nothing of what it had compiled, and opens as slowly as a first one.
    reopenBy = time.perf_counter() + 20.0
    while True:
        now = tabs()
        reopened = [tab for tab in now["tabs"] if tab["title"] == "Tabs Test" and not tab["ended"]]
        if len(reopened) == 1 or time.perf_counter() > reopenBy:
            break
        time.sleep(0.2)
    check("the ended tab, selected, opens its project again", len(reopened) == 1 and
          tabA not in [tab["pid"] for tab in now["tabs"]], [tab["title"] for tab in now["tabs"]])

    # --- The tab in front hung ---
    now = tabs()
    hung = now["front"]
    time.sleep(1.2)
    suspend(hung, True)
    swapsBefore = state(shellPort)["window"]["swaps"]
    time.sleep(7.0)
    shellState = state(shellPort)
    marked = [tab for tab in shellState["tabs"]["tabs"] if tab["pid"] == hung]
    rate = (shellState["window"]["swaps"] - swapsBefore) / 7.0
    check("under a hung front tab the shell draws at the display's rate", rate > 50.0, "%.1f frames a second" % rate)
    check("the hung tab is marked not responding", len(marked) == 1 and marked[0]["notResponding"])
    command(shellPort, "close_tab", {"pid": hung, "force": True})
    time.sleep(1.0)
    suspend(hung, False)
    now = tabs()
    check("End tab ends it and another is shown", not is_alive(hung) and now["front"] == now["shown"] and
          now["front"] != hung)

    # --- The window's close ---
    # A tab an agent asked a moment ago is driven by it, which its record
    # says within a second.
    busy = [tab for tab in tabs()["tabs"] if not tab["home"] and not tab["ended"]][0]
    command(busy["agentPort"], "list_tabs")
    time.sleep(1.3)
    answer = command(shellPort, "close_window", {})
    check("close_window asks first while a tab is driven", not answer.get("ok") and
          "closeQuestion" in answer.get("data", {}), answer.get("message", ""))
    if arguments.keep:
        print("FAILURES: %s" % (failures if failures else "none"))
        return 1 if failures else 0
    remaining = [tab["pid"] for tab in tabs()["tabs"] if not tab["ended"] and not tab["home"]]
    command(shellPort, "close_window", {"force": True})
    deadline = time.time() + 15
    while time.time() < deadline and (shellLaunch.poll() is None or any(is_alive(tab) for tab in remaining)):
        time.sleep(0.2)
    codes = [exit_code(handles[tab]) for tab in remaining if tab in handles]
    check("close_window with force ends the shell and every tab with exit code 0",
          shellLaunch.poll() == 0 and all(code == 0 for code in codes), "shell %s, tabs %s" % (shellLaunch.poll(), codes))
    if shellLaunch.poll() is None:
        shellLaunch.kill()
    for tab in remaining:
        if is_alive(tab):
            subprocess.run(["taskkill.exe", "/F", "/PID", str(tab)], capture_output=True)
    print("FAILURES: %s" % (failures if failures else "none"))
    return 1 if failures else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception:
        # A test that broke leaves no window of its own behind.
        command(FIRST_PORT, "close_window", {"force": True}, 10)
        raise
