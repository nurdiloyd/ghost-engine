#!/usr/bin/env python3
"""Several editors on ONE data folder, all at once (.claude/plans/editor-tabs.md, M1). Windows.

Starts EDITORS editors of this checkout's newest build with the same
GHOST_DATA_DIR (a fresh folder under ghost-engine-workspace/editors/), the
module cache kept to GHOST_KEPT_MODULES=2 so pruning runs all the time, and has
each loop at once: new_project, an edit of src/Game.cpp behind its back, build
(which waits on trust), trust_code, and a theme colour. Then it checks:

- the project list holds every project made, each with its trust recorded;
- every editor still plays and steps the game it has loaded, and every module
  it loaded is still in the cache with its mark;
- each editor has a log file and a port of its own;
- every editor lists every project, those its siblings made included;
- every editor shows the theme colour the file holds;
- every editor closes in order (taskkill without /F, exit code 0).

  python ghost-engine-source/shared-folder-test.py [--editors 4] [--rounds 4]

It drives only the editors it started, and closes them at the end.
"""
import argparse
import ctypes
import ctypes.wintypes
import glob
import json
import os
import random
import shutil
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CHECKOUT = os.path.dirname(HERE)
AGENT = "shared-folder-test"
THEME_COLOR = "Border"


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
        if not os.path.basename(folder).endswith(suffix):
            continue
        for executable in glob.glob(os.path.join(folder, "*.exe")):
            if "GhostPlayer" not in executable:
                candidates.append((os.path.getmtime(executable), executable))
    return max(candidates)[1] if candidates else None


def call(port, path, body=None, timeout=60):
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data,
                                     headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return json.loads(response.read())


def command(port, name, args=None, timeout=300):
    try:
        return call(port, "/command", {"name": name, "args": args or {}, "timeoutSeconds": timeout}, timeout + 10)
    except urllib.error.HTTPError as refusal:
        return {"ok": False, "message": "HTTP %d: %s" % (refusal.code, refusal.read().decode("utf-8", "replace"))}


def endpoints_directory():
    return os.path.join(os.environ["LOCALAPPDATA"], "Ghost Engine", "agents")


def port_of(pid, waitSeconds=60):
    path = os.path.join(endpoints_directory(), "%d.json" % pid)
    deadline = time.time() + waitSeconds
    while time.time() < deadline:
        try:
            with open(path, encoding="utf-8") as handle:
                return json.load(handle)["port"]
        except (OSError, ValueError, KeyError):
            time.sleep(0.25)
    return None


def editor_loop(index, port, folder, rounds, report):
    made = []
    problems = []
    for round in range(rounds):
        title = "E%d R%d" % (index, round)
        answer = command(port, "new_project", {"title": title})
        if not answer.get("ok"):
            problems.append("%s new_project: %s" % (title, answer.get("message")))
            continue
        directory = answer["data"]["project"]["directory"]
        made.append(directory)
        with open(os.path.join(directory, "src", "Game.cpp"), "a", encoding="utf-8", newline="\n") as source:
            source.write("\n// shared-folder-test %d %d %f\n" % (index, round, random.random()))
        built = command(port, "build")
        trusted = command(port, "trust_code")
        if not trusted.get("ok"):
            problems.append("%s trust_code: %s (build said: %s)" % (title, trusted.get("message"), built.get("message")))
            lines = command(port, "read_log", {"contains": "[GameLoader]", "lines": 6}).get("data", {}).get("lines", [])
            problems += ["    " + str(line.get("text", line)) for line in lines]
        color = "#%02x%02x%02x" % (random.randrange(256), random.randrange(256), random.randrange(256))
        themed = command(port, "set_theme_color", {"name": THEME_COLOR, "color": color})
        if not themed.get("ok"):
            problems.append("%s set_theme_color: %s" % (title, themed.get("message")))
    report[index] = {"made": made, "problems": problems}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editors", type=int, default=4)
    parser.add_argument("--rounds", type=int, default=4)
    parser.add_argument("--keep", action="store_true", help="leave the editors open")
    parser.add_argument("--debug", action="store_true", help="the newest Debug build (dev.py build --debug)")
    arguments = parser.parse_args()

    executable = newest_build(arguments.debug)
    if executable is None:
        print("No development build of this checkout in ghost-engine-workspace/export: python ghost-engine-source/dev.py build")
        return 1
    folder = os.path.join(CHECKOUT, "ghost-engine-workspace", "editors", "shared-folder-test")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(os.path.join(folder, "work"))
    with open(os.path.join(folder, "work", "agent-port"), "w") as handle:
        handle.write("9150\n")

    environment = dict(os.environ)
    environment["GHOST_DATA_DIR"] = folder
    environment.pop("GHOST_AGENT_PORT", None)
    environment["GHOST_KEPT_MODULES"] = "2"
    # Editors that share the folder each in a window of its own, not as tabs
    # of one window, which a second launch on a folder would otherwise become
    # (editor-tabs.md D9).
    environment["GHOST_TABS"] = "off"
    processes = []
    for index in range(arguments.editors):
        processes.append(subprocess.Popen([executable], cwd=os.path.dirname(executable), env=environment,
                                          stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                          stderr=subprocess.DEVNULL, creationflags=0x00000008 | 0x00000200))
    ports = [port_of(process.pid) for process in processes]
    print("editors (pid, port):", [(process.pid, port) for process, port in zip(processes, ports)])
    if None in ports:
        print("An editor did not say where it listens.")
        return 1

    report = {}
    started = time.time()
    threads = [threading.Thread(target=editor_loop, args=(index, ports[index], folder, arguments.rounds, report))
               for index in range(arguments.editors)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    print("loops took %.1f s" % (time.time() - started))

    failures = []
    made = []
    for index in range(arguments.editors):
        made += report[index]["made"]
        failures += report[index]["problems"]

    # The list: every project made is there, with what was trusted for it.
    with open(os.path.join(folder, "work", "projects.json"), encoding="utf-8") as handle:
        listed = json.load(handle)["projects"]
    listedPaths = {os.path.normcase(os.path.normpath(entry["path"])): entry for entry in listed}
    for directory in made:
        entry = listedPaths.get(os.path.normcase(os.path.normpath(directory)))
        if entry is None:
            failures.append("not in the list: " + directory)
        elif len(entry["trustedCode"]) < 2:
            failures.append("trust lost: %s has %d trusted" % (directory, len(entry["trustedCode"])))
    print("projects made %d, listed %d" % (len(made), len(listed)))

    # Each editor: its own log and port, and the game it has still plays.
    logFiles = set()
    cache = os.path.join(folder, "work", "module-cache")
    for process, port in zip(processes, ports):
        state = call(port, "/state")
        logFiles.add(state["log"]["file"])
        played = command(port, "play")
        stepped = command(port, "step_frames", {"count": 30})
        command(port, "stop")
        if not played.get("ok") or not stepped.get("ok"):
            failures.append("pid %d could not play: %s / %s" % (process.pid, played.get("message"), stepped.get("message")))
        marks = glob.glob(os.path.join(cache, "*", "loaded-%d" % process.pid))
        for mark in marks:
            if not glob.glob(os.path.join(os.path.dirname(mark), "game.*")):
                failures.append("pid %d's loaded module is gone from %s" % (process.pid, os.path.dirname(mark)))
        if not marks:
            failures.append("pid %d marked no loaded module" % process.pid)
    if len(logFiles) != len(processes):
        failures.append("log files shared: %s" % sorted(logFiles))
    if len(set(ports)) != len(ports):
        failures.append("ports shared: %s" % ports)
    print("log files:", sorted(os.path.basename(path) for path in logFiles))
    print("module-cache directories:", len([name for name in os.listdir(cache) if len(name) > 12]))

    # Home's list: every editor lists every project, its siblings' included,
    # once it has looked at the list again.
    time.sleep(2.5)
    for port in ports:
        listedHere = command(port, "list_projects").get("data", {}).get("projects", [])
        if len(listedHere) != len(made):
            failures.append("port %d lists %d projects of %d" % (port, len(listedHere), len(made)))

    # The theme: every editor shows what the file says, once it has looked.
    with open(os.path.join(folder, "work", "theme.json"), encoding="utf-8") as handle:
        fileColor = json.load(handle).get("colors", {}).get(THEME_COLOR)
    for port in ports:
        colors = command(port, "list_theme_colors")["data"]
        shown = [entry["color"] for entry in colors["colors"] if entry["name"] == THEME_COLOR]
        if not shown or fileColor is None or shown[0].lower()[:7] != fileColor.lower()[:7]:
            failures.append("port %d shows %s, the file says %s" % (port, shown, fileColor))
    print("theme colour in the file:", fileColor)

    if not arguments.keep:
        for process in processes:
            subprocess.run(["taskkill.exe", "/PID", str(process.pid)], capture_output=True)
        for process in processes:
            try:
                code = process.wait(30)
            except subprocess.TimeoutExpired:
                code = None
                process.kill()
            if code != 0:
                failures.append("pid %d ended with %s" % (process.pid, code))
        print("closed, exit codes:", [process.returncode for process in processes])

    print("FAILURES (%d):" % len(failures))
    for failure in failures:
        print("  " + failure)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
