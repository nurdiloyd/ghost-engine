#!/usr/bin/env python3
"""The editor's tabs, end to end (.claude/plans/editor-tabs-shell.md). Windows.

Starts one editor of this checkout's newest build on a fresh data folder of
its own (ghost-engine-workspace/editors/tabs-test/). The process it starts is
the window's shell; the port it gives it is the first tab's. Through the
commands of the shell and of the tabs, and by input on the shell, it checks:

- the shell's window is the one shown, a tab's never, and a tab draws at the
  window's size less the strip;
- new_tab in front and behind, opening a project; a project open in another
  tab refused;
- select_tab back and forth: each answered once the window shows that tab,
  and how long that took;
- a tab behind works in full (play, step, a picture of its game) while the
  shell keeps the display's rate; an idle tab behind sleeps (under 5 % of
  a core, where one that does not sleep costs 12 to 16);
- the strip by input on the shell: a click on a tab, Ctrl+T, Ctrl+Tab,
  Ctrl+1, Ctrl+W, a tab's close, Home at its left end, which takes the
  tab in front back to Home, and Settings at its right end, which opens
  Home's settings popup in the tab in front;
- input through the shell into the tab in front: a click, a key held, and
  the cursor's shape over a button;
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

--dialog also opens the system's folder picker from a tab, which the shell
shows over its window for a second. It drives only the editors it started,
and closes them at the end. The flash a switch must not show is another
script's: .claude/plans/editor-tabs-flash-measure.py.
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
# defaults and 100 %: the window's top edge (1), then the strip, which is
# WindowPadding (4), a tab as tall as HeightButton (26) and CardPadding
# (3.5: a panel's gap and the stroke of the strip's bottom edge), ended on a
# whole pixel.
STRIP_HEIGHT = 35
# The line the strip's tabs and buttons are centred on.
STRIP_CENTRE = 18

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


def call(port, path, body=None, timeout=60):
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data,
                                     headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json"})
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
    port = FIRST_PORT
    environment = dict(os.environ)
    environment["GHOST_DATA_DIR"] = directory
    environment["GHOST_AGENT_PORT"] = str(port)
    for name in ("GHOST_TABS", "GHOST_OFFSCREEN_FRAME", "GHOST_TAB_CHILD"):
        environment.pop(name, None)
    shellLaunch = subprocess.Popen([executable], cwd=os.path.dirname(executable), env=environment,
                                   stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.time() + 30
    isUp = False
    while time.time() < deadline and not isUp:
        try:
            state(port)
            isUp = True
        except OSError:
            time.sleep(0.3)
    if not check("the first tab answers on the port the launch was given", isUp, port):
        shellLaunch.kill()
        return 1

    def shell_record():
        with open(os.path.join(directory, "work", "tabs", "shell.json"), encoding="utf-8") as handle:
            return json.load(handle)

    time.sleep(1.0)
    shell = shell_record()
    shellPort = shell["agentPort"]
    check("the process started is the shell", shell["pid"] == shellLaunch.pid, shell["pid"])
    handles = {}

    def tabs():
        listed = command(shellPort, "list_tabs")["data"]
        for tab in listed["tabs"]:
            if tab["pid"] not in handles and not tab["ended"]:
                handles[tab["pid"]] = open_process(tab["pid"])
        return listed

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

    # --- The window ---
    first = tabs()
    firstTab = first["tabs"][0]["pid"]
    check("one tab, in front and shown", len(first["tabs"]) == 1 and first["front"] == firstTab and
          first["shown"] == firstTab)
    shellState = state(shellPort)
    tabState = state(port)
    check("the shell's window is shown and the tab's is not",
          shellState["window"]["visible"] and not tabState["window"]["visible"])
    check("the shell's screen is its own and the tab's is Home",
          shellState["editor"]["screen"] == "shell" and tabState["editor"]["screen"] == "home")
    check("the tab draws at the window's size less the strip",
          tabState["window"]["points"] == [shellState["window"]["points"][0],
                                           shellState["window"]["points"][1] - STRIP_HEIGHT],
          "%s in %s" % (tabState["window"]["points"], shellState["window"]["points"]))

    # --- New tabs ---
    answer = command(port, "new_project", {"title": "Tabs Test"})
    check("a project made in the first tab", answer.get("ok"), answer.get("message", ""))
    projectDirectory = command(port, "list_projects")["data"]["projects"][0]["directory"]
    answer = command(shellPort, "new_tab", {})
    second = answer.get("data", {}).get("pid", 0)
    check("new_tab asked of the shell", answer.get("ok") and second != 0, answer.get("message", ""))
    time.sleep(1.5)
    now = tabs()
    check("the new tab is in front and shown", now["front"] == second and now["shown"] == second)
    answer = command(port, "new_tab", {"background": True})
    third = answer.get("data", {}).get("pid", 0)
    thirdPort = answer.get("data", {}).get("agentPort", 0)
    time.sleep(1.2)
    now = tabs()
    check("a tab opened behind, by a tab, leaves the front", now["front"] == second and len(now["tabs"]) == 3)
    answer = command(thirdPort, "open_project", {"path": projectDirectory})
    check("a project open in another tab is refused", not answer.get("ok"), answer.get("message", ""))
    answer = command(shellPort, "new_tab", {"project": projectDirectory, "background": True})
    check("new_tab on a project open in a tab is refused", not answer.get("ok"), answer.get("message", ""))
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

    # --- A tab behind works ---
    command(shellPort, "select_tab", {"pid": second})
    swapsBefore = state(shellPort)["window"]["swaps"]
    clockBefore = state(shellPort)["window"]["clockSeconds"]
    command(port, "pause")
    command(port, "play")
    command(port, "step_frames", {"count": 120}, 60)
    simulated = state(port)["game"].get("simulatedSeconds")
    check("the tab behind stepped 120 frames", abs((simulated or 0) - 2.0) < 0.001, simulated)
    picture = call(port, "/screenshot?view=game", None, 30)
    check("the tab behind gives a picture of its game", len(picture) > 1000, "%d bytes" % len(picture))
    command(port, "stop")
    shellNow = state(shellPort)["window"]
    rate = (shellNow["swaps"] - swapsBefore) / max(shellNow["clockSeconds"] - clockBefore, 0.001)
    check("the shell kept the display's rate meanwhile", rate > 50.0, "%.1f frames a second" % rate)

    # An idle tab behind sleeps between frames. Not asked anything for a while
    # first. What it costs is said, and the bound is only that it sleeps: a tab
    # that does not costs 12 to 16 % of a core (editor-tabs.md M0). Readings
    # here ran from 0.8 to 3.1 %, a wake costing 15 ms of CPU and more, against
    # the 0.4 to 0.6 % of a tab with a window of its own; not yet understood
    # (editor-tabs-shell.md).
    time.sleep(6.5)
    cpuBefore = process_seconds(third)
    time.sleep(10.0)
    idleShare = (process_seconds(third) - cpuBefore) / 10.0 * 100.0
    check("an idle tab behind sleeps", idleShare < 5.0, "%.2f %% of a core" % idleShare)

    # --- The strip, by input on the shell ---
    command(shellPort, "select_tab", {"pid": pids[1]})
    time.sleep(0.3)
    # The strip begins with Home, 40 points wide; the first tab is after it.
    click(110, STRIP_CENTRE)
    check("a click on the strip's first tab selects it", tabs()["front"] == pids[0])
    countBefore = len(tabs()["tabs"])
    chord(84)
    time.sleep(1.8)
    now = tabs()
    check("Ctrl+T opens a tab in front", len(now["tabs"]) == countBefore + 1 and now["front"] not in pids)
    fourth = now["front"]
    ports = {tab["pid"]: tab["agentPort"] for tab in now["tabs"]}
    chord(258)
    check("Ctrl+Tab goes to the next tab", tabs()["front"] != fourth)
    chord(49)
    check("Ctrl+1 goes to the first tab", tabs()["front"] == tabs()["tabs"][0]["pid"])

    # --- Input through the shell into the tab in front ---
    command(shellPort, "select_tab", {"pid": fourth})
    time.sleep(2.0)
    # Home's New Project, in the tab's own points; the shell's are a strip lower.
    windowWidth = state(shellPort)["window"]["points"][0]
    shell_input({"type": "mouse", "x": windowWidth / 2 - 116, "y": STRIP_HEIGHT + 190, "action": 0})
    frame()
    time.sleep(0.3)
    shape = state(shellPort)["tabs"].get("frontCursorShape")
    check("the cursor over a button of the tab's is a hand", shape == 1, shape)

    # --- Settings, in the strip ---
    # It stands at the strip's right end, left of the window's own buttons,
    # and opens Home's settings popup in the tab in front. A tab asked for
    # its state takes no input of the shell's for a second and a half after.
    click(windowWidth - 162, STRIP_CENTRE)
    time.sleep(0.6)
    popup = state(ports[fourth])["editor"].get("popup")
    check("Settings in the strip opens Home's settings in the tab in front", popup == "settings", popup)
    time.sleep(1.8)
    # On the dim outside the popup, which is the tab's: a click the shell hands it.
    click(60, STRIP_HEIGHT + 400)
    time.sleep(0.4)
    popup = state(ports[fourth])["editor"].get("popup")
    check("a click through the shell closes it", popup in (None, "", "none"), popup)
    answer = command(shellPort, "show_tab_settings", {})
    popup = state(ports[fourth])["editor"].get("popup")
    check("show_tab_settings opens it in the tab in front", answer.get("ok") and popup == "settings",
          answer.get("message", ""))
    answer = command(shellPort, "show_tab_settings", {"pid": firstTab})
    check("show_tab_settings is refused for a tab with a project open", not answer.get("ok"), answer.get("message", ""))
    time.sleep(1.8)
    # Held over a few frames, as a hand holds it: the popup reads the key's state a frame.
    shell_input({"type": "key", "key": 256, "action": 1})
    frame()
    time.sleep(0.1)
    shell_input({"type": "key", "key": 256, "action": 0})
    frame()
    time.sleep(0.3)
    popup = state(ports[fourth])["editor"].get("popup")
    check("Escape through the shell closes it", popup in (None, "", "none"), popup)
    call(shellPort, "/release", {})

    # --- Home, in the strip ---
    answer = command(ports[fourth], "new_project", {"title": "Home Test"})
    check("a project made in the tab in front", answer.get("ok"), answer.get("message", ""))
    barPicture = state(ports[fourth])["editor"].get("screen")
    time.sleep(1.8)
    click(24, STRIP_CENTRE)
    time.sleep(1.2)
    screen = state(ports[fourth])["editor"].get("screen")
    front = [tab for tab in tabs()["tabs"] if tab["pid"] == fourth][0]
    check("Home in the strip takes the tab in front Home", barPicture == "project" and screen == "home" and
          front["project"] == "", "%s then %s, project %r" % (barPicture, screen, front["project"]))
    answer = command(shellPort, "send_tab_home", {})
    check("send_tab_home is refused for a tab on Home", not answer.get("ok"), answer.get("message", ""))
    answer = command(shellPort, "send_tab_home", {"pid": firstTab})
    time.sleep(0.5)
    check("send_tab_home takes a tab behind Home", answer.get("ok") and state(port)["editor"].get("screen") == "home",
          answer.get("message", ""))
    answer = command(port, "open_project", {"path": projectDirectory})
    check("and its project opens in it again", answer.get("ok"), answer.get("message", ""))
    call(shellPort, "/release", {})

    # --- The folder picker, which the shell shows for a tab ---
    if arguments.dialog:
        time.sleep(1.8)
        command(ports[fourth], "show_open_project_dialog")
        time.sleep(1.5)
        isAsked = state(ports[fourth])["editor"].get("openProjectDialog")
        shown = dialogs_of(shell["pid"])
        check("a tab's folder picker is shown by the shell", bool(isAsked) and len(shown) >= 1,
              "asked %s, dialogs of the shell %d, of the tab %d" % (isAsked, len(shown), len(dialogs_of(fourth))))
        # Closed as its Cancel closes it: the shell tells the tab so.
        for dialog in shown:
            user32.PostMessageW(dialog, 0x0010, 0, 0)
        time.sleep(1.5)
        isAsked = state(ports[fourth])["editor"].get("openProjectDialog")
        check("the picker cancelled, the tab is told", not isAsked and len(dialogs_of(shell["pid"])) == 0,
              "asked %s, dialogs %d" % (isAsked, len(dialogs_of(shell["pid"]))))

    # --- The window resized ---
    frameBefore = state(shellPort)["window"]["frame"]
    command(shellPort, "set_window_frame", {"frame": [frameBefore[0], frameBefore[1], 1116, 708]})
    time.sleep(1.0)
    shellPoints = state(shellPort)["window"]["points"]
    frontPoints = state(ports[fourth])["window"]["points"]
    behindPoints = state(port)["window"]["points"]
    check("a resized window resizes the tab in front and a tab behind",
          shellPoints != [1280, 751] and frontPoints == [shellPoints[0], shellPoints[1] - STRIP_HEIGHT] and
          behindPoints == frontPoints, "%s, front %s, behind %s" % (shellPoints, frontPoints, behindPoints))
    command(shellPort, "set_window_frame", {"frame": frameBefore})
    time.sleep(0.8)

    # --- A second launch ---
    countBefore = len(tabs()["tabs"])
    launch = subprocess.run([executable], env=environment, cwd=os.path.dirname(executable), timeout=30)
    time.sleep(2.0)
    now = tabs()
    check("a second launch ends with 0 and its tab is in front",
          launch.returncode == 0 and len(now["tabs"]) == countBefore + 1 and now["front"] == now["shown"],
          "exit %s, tabs %d" % (launch.returncode, len(now["tabs"])))
    fifth = now["front"]

    # --- Closing tabs ---
    chord(87)
    time.sleep(1.5)
    now = tabs()
    check("Ctrl+W closes the tab in front, with exit code 0, and its neighbour is shown",
          fifth not in [tab["pid"] for tab in now["tabs"]] and exit_code(handles[fifth]) == 0 and
          now["front"] == now["shown"] and now["front"] != 0, "exit %s" % exit_code(handles[fifth]))
    command(shellPort, "select_tab", {"pid": fourth})
    time.sleep(0.5)
    answer = command(shellPort, "close_tab", {})
    time.sleep(1.5)
    now = tabs()
    check("close_tab asked of the shell closes the tab in front",
          fourth not in [tab["pid"] for tab in now["tabs"]] and exit_code(handles[fourth]) == 0)

    # --- The tab in front killed outright ---
    command(shellPort, "select_tab", {"pid": firstTab})
    time.sleep(0.6)
    swapsBefore = state(shellPort)["window"]["swaps"]
    subprocess.run(["taskkill.exe", "/F", "/PID", str(firstTab)], capture_output=True)
    killedAt = time.perf_counter()
    replaced = None
    while time.perf_counter() - killedAt < 5.0:
        now = tabs()
        if now["front"] != firstTab and now["shown"] == now["front"]:
            replaced = time.perf_counter() - killedAt
            break
        time.sleep(0.02)
    swapsAfter = state(shellPort)["window"]["swaps"]
    check("a killed front tab is replaced within a second", replaced is not None and replaced < 1.0,
          "%.2f s" % (replaced or -1))
    check("the shell drew throughout", swapsAfter - swapsBefore >= int((replaced or 0) * 50),
          "%d swaps" % (swapsAfter - swapsBefore))
    ended = [tab for tab in now["tabs"] if tab["pid"] == firstTab]
    check("the killed tab stays in the strip, marked ended", len(ended) == 1 and ended[0]["ended"])
    answer = command(shellPort, "select_tab", {"pid": firstTab})
    time.sleep(3.0)
    now = tabs()
    reopened = [tab for tab in now["tabs"] if tab["title"] == "Tabs Test" and not tab["ended"]]
    check("the ended tab, selected, opens its project again", len(reopened) == 1 and
          firstTab not in [tab["pid"] for tab in now["tabs"]], [tab["title"] for tab in now["tabs"]])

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
    busy = tabs()["tabs"][0]
    command(busy["agentPort"], "list_tabs")
    time.sleep(1.3)
    answer = command(shellPort, "close_window", {})
    check("close_window asks first while a tab is driven", not answer.get("ok") and
          "closeQuestion" in answer.get("data", {}), answer.get("message", ""))
    if arguments.keep:
        print("FAILURES: %s" % (failures if failures else "none"))
        return 1 if failures else 0
    remaining = [tab["pid"] for tab in tabs()["tabs"] if not tab["ended"]]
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
    sys.exit(main())
