#!/usr/bin/env python3
"""The editor's performance test (.claude/plans/editor-performance.md M2).

    python ghost-engine-source/editor-performance.py measure [--debug] [--sands <dir>] [--scenarios S1,S3]
    python ghost-engine-source/editor-performance.py compare <run A.json> <run B.json> [--margin 5]
    python ghost-engine-source/editor-performance.py check [--keep] [--launches 3] [--sands <dir>]

`measure` opens an editor window of its own (`dev.py open <name>`, from the
newest development build, "GE <n> - Dev", optimised since M4; with --debug
the newest "GE <n> - Dev Debug"),
with a data folder of its own, makes the fixtures there while their projects
are closed (generated projects of 0 to 10 000 objects, a Home list of 5 to
200 projects; Desert Sweepers is --sands, a
checkout of Sands at master), sizes the window, and runs the scenarios S1 to
S16 of the plan (S7, the Architect's chat, went with it on 2026-12-13): each
one settled, then measured by `measure_frame` in rounds
(three by default), the round with the median work kept and every round's
median written beside it. Beside the editor's own numbers it reads the
window's processes from outside (CPU time, private bytes; the GPU engine
counters in S14) and the machine's other CPU use, and marks a measurement
taken while the machine was busy, or whose window drew too few frames.

One JSON a run goes to ghost-engine-workspace/editor-performance/ with the
build, the commit, the display and the other editors running; `compare A B`
prints two runs side by side and says which medians differ by more than the
margin (5 %, and never less than 0.05 ms).

`check` is the guard (M5): the editor's main states in a few launches of
the window, each result the lowest launch's (a launch reads slow or not as a
whole), against this machine's kept baseline; it exits 1 when a row is worse
past its margin (CHECK_ROWS), 2 when the display is off or asleep, which
`measure` stops on too.

Windows only, as the plan is (D3). Standard library only, as tabs-test.py is.
"""

import argparse
import ctypes
import ctypes.wintypes
import datetime
import json
import math
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

SOURCE_DIRECTORY = os.path.dirname(os.path.abspath(__file__))
REPOSITORY_ROOT = os.path.dirname(SOURCE_DIRECTORY)
DEV_SCRIPT = os.path.join(SOURCE_DIRECTORY, "dev.py")
WORKSPACE_DIRECTORY = os.path.join(REPOSITORY_ROOT, "ghost-engine-workspace")
WINDOWS_DIRECTORY = os.path.join(WORKSPACE_DIRECTORY, "editors")
RUNS_DIRECTORY = os.path.join(WORKSPACE_DIRECTORY, "editor-performance")
TEMPLATE_SOURCE = os.path.join(SOURCE_DIRECTORY, "templates", "scene-game", "src")
AGENT = "editor-performance"
# The tab strip of a window's shell at 100 % (EditorUIProjectScene::ShellTabStripHeight).
TAB_STRIP_POINTS = 34

OBJECT_COUNTS = [0, 100, 1000, 10000]
HOME_LIST_LENGTHS = [5, 50, 200]
# S7 measured the Architect's chat, removed with it on 2026-12-13.
ALL_SCENARIOS = ["S%d" % number for number in range(1, 17) if number != 7]
SIZED_SCENARIOS = {"S1", "S2", "S3", "S4", "S5", "S6", "S8", "S9"}

# A window drawn on an awake display waits for its refresh (8.3 ms at 120 Hz,
# 16.7 at 60); on a display that is off or asleep Windows paces it at about
# 250 ms (editor-performance.md M5).
AWAKE_INTERVAL_MS = 40.0


class DisplayAsleep(RuntimeError):
    pass


# GLFW key codes.
KEY_ESCAPE = 256


# --- Talking to an editor -------------------------------------------------

def call(port, path, body=None, timeout=60):
    data = None if body is None else json.dumps(body).encode("utf-8")
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data,
                                     headers={"X-Ghost-Agent": AGENT, "Content-Type": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return response.read()


def command(port, name, args=None, timeout=120):
    try:
        return json.loads(call(port, "/command", {"name": name, "args": args or {}, "timeoutSeconds": timeout},
                               timeout + 15))
    except urllib.error.HTTPError as refusal:
        return {"ok": False, "message": "HTTP %d: %s" % (refusal.code, refusal.read().decode("utf-8", "replace"))}
    except OSError as failure:
        return {"ok": False, "message": "no answer: %s" % failure}


def require(answer, what):
    if not answer.get("ok"):
        raise RuntimeError("%s: %s" % (what, answer.get("message")))
    return answer.get("data") or {}


def state(port):
    return json.loads(call(port, "/state", None, 60))


def send_input(port, event):
    call(port, "/input", event, 10)


def release_input(port):
    try:
        call(port, "/release", {}, 10)
    except OSError:
        pass


def press_key(port, key):
    send_input(port, {"type": "key", "key": key, "action": 1})
    state(port)
    send_input(port, {"type": "key", "key": key, "action": 0})
    state(port)


# --- The process from outside (Windows) ----------------------------------

class ProcessMemoryCounters(ctypes.Structure):
    _fields_ = [("cb", ctypes.wintypes.DWORD), ("PageFaultCount", ctypes.wintypes.DWORD),
                ("PeakWorkingSetSize", ctypes.c_size_t), ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t), ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t), ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t), ("PeakPagefileUsage", ctypes.c_size_t),
                ("PrivateUsage", ctypes.c_size_t)]


PROCESS_QUERY_LIMITED_INFORMATION = 0x1000


def process_cpu_seconds(processId):
    """Kernel and user time of a process, in seconds, or None when it is gone."""
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, processId)
    if not handle:
        return None
    try:
        creation = ctypes.c_ulonglong()
        ended = ctypes.c_ulonglong()
        kernelTime = ctypes.c_ulonglong()
        userTime = ctypes.c_ulonglong()
        if not kernel32.GetProcessTimes(handle, ctypes.byref(creation), ctypes.byref(ended),
                                        ctypes.byref(kernelTime), ctypes.byref(userTime)):
            return None
        return (kernelTime.value + userTime.value) / 1e7
    finally:
        kernel32.CloseHandle(handle)


def process_private_bytes(processId):
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, processId)
    if not handle:
        return None
    try:
        counters = ProcessMemoryCounters()
        counters.cb = ctypes.sizeof(ProcessMemoryCounters)
        if not ctypes.windll.psapi.GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb):
            return None
        return counters.PrivateUsage
    finally:
        kernel32.CloseHandle(handle)


def system_busy_seconds():
    """Every core's busy time so far, in seconds (GetSystemTimes)."""
    idle = ctypes.c_ulonglong()
    kernelTime = ctypes.c_ulonglong()
    userTime = ctypes.c_ulonglong()
    ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernelTime), ctypes.byref(userTime))
    return (kernelTime.value - idle.value + userTime.value) / 1e7


def wait_for_exit(processId, milliseconds):
    synchronize = 0x00100000
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.OpenProcess(synchronize, False, processId)
    if not handle:
        return True
    try:
        return kernel32.WaitForSingleObject(handle, milliseconds) == 0
    finally:
        kernel32.CloseHandle(handle)


def top_level_window_of(processId):
    """The visible top-level window a process owns, or None."""
    user32 = ctypes.windll.user32
    found = []
    enumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)

    def visit(window, parameter):
        owner = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == processId and user32.IsWindowVisible(window) and not user32.GetWindow(window, 4):
            found.append(window)
        return True

    user32.EnumWindows(enumProc(visit), 0)
    return found[0] if found else None


# S14's "behind another window": a plain window of another process over the
# shell's, run with `python -c` and formatted with the shell's window (0 when
# it was not found) and the cover's place and size. It stands directly above
# the shell's window in the desktop's order, never above everything: a
# topmost cover hid whatever the user had in front of the editor for its
# twenty seconds a state (2026-12-19). It is made hidden, put in its place
# and only then shown, without being activated, so it never shows above
# those windows on its way and never takes the keyboard. Win32 through ctypes
# rather than tkinter, which shows a window where it was made and activates
# it.
COVER_SCRIPT = """
import ctypes
import ctypes.wintypes as wintypes

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
kernel32 = ctypes.windll.kernel32


class WindowClass(ctypes.Structure):
    _fields_ = [("style", wintypes.UINT), ("windowProcedure", ctypes.c_void_p), ("classExtra", ctypes.c_int),
                ("windowExtra", ctypes.c_int), ("instance", wintypes.HINSTANCE), ("icon", wintypes.HICON),
                ("cursor", wintypes.HANDLE), ("background", wintypes.HBRUSH), ("menuName", wintypes.LPCWSTR),
                ("className", wintypes.LPCWSTR)]


kernel32.GetModuleHandleW.restype = wintypes.HMODULE
gdi32.CreateSolidBrush.restype = wintypes.HBRUSH
user32.CreateWindowExW.restype = wintypes.HWND
user32.CreateWindowExW.argtypes = [wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD, ctypes.c_int,
                                   ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.HWND, wintypes.HMENU,
                                   wintypes.HINSTANCE, wintypes.LPVOID]
user32.GetWindow.restype = wintypes.HWND
user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                wintypes.UINT]
WS_POPUP = 0x80000000
WS_EX_TOPMOST = 0x00000008
WS_EX_TOOLWINDOW = 0x00000080
WS_EX_NOACTIVATE = 0x08000000
GW_HWNDPREV = 3
GWL_EXSTYLE = -20
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOACTIVATE = 0x0010
SWP_SHOWWINDOW = 0x0040

shellWindow = %(shellWindow)d
instance = kernel32.GetModuleHandleW(None)
# DefWindowProcW is the whole window procedure: it paints the class's brush.
windowClass = WindowClass(windowProcedure=ctypes.cast(user32.DefWindowProcW, ctypes.c_void_p).value,
                          instance=instance, background=gdi32.CreateSolidBrush(0x202020),
                          className="GhostEditorPerformanceCover")
user32.RegisterClassW(ctypes.byref(windowClass))
cover = user32.CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "GhostEditorPerformanceCover", "S14 cover",
                               WS_POPUP, %(x)d, %(y)d, %(width)d, %(height)d, None, None, instance, None)
# Under the window just above the shell's, which puts it directly above the
# shell's; at the top of the ordinary windows (HWND_TOP) when the shell's is
# the highest of them, or was not found.
above = user32.GetWindow(shellWindow, GW_HWNDPREV) if shellWindow else None
if not above or above == cover or user32.GetWindowLongW(above, GWL_EXSTYLE) & WS_EX_TOPMOST:
    above = None
user32.SetWindowPos(cover, above, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_SHOWWINDOW)
message = wintypes.MSG()
while user32.GetMessageW(ctypes.byref(message), None, 0, 0) > 0:
    user32.TranslateMessage(ctypes.byref(message))
    user32.DispatchMessageW(ctypes.byref(message))
"""


class OutsideReading:
    """The window's processes' CPU and the machine's other CPU over a span."""

    def __init__(self, processIds):
        self.processIds = [processId for processId in processIds if processId]
        self.startedAt = time.perf_counter()
        self.cpuBefore = {processId: process_cpu_seconds(processId) for processId in self.processIds}
        self.systemBefore = system_busy_seconds()

    def finish(self):
        wallSeconds = time.perf_counter() - self.startedAt
        systemSeconds = system_busy_seconds() - self.systemBefore
        perProcess = {}
        ownSeconds = 0.0
        for processId in self.processIds:
            after = process_cpu_seconds(processId)
            before = self.cpuBefore.get(processId)
            if after is None or before is None:
                continue
            ownSeconds += after - before
            perProcess[str(processId)] = {"cpuShareOfOneCore": round((after - before) / wallSeconds, 4),
                                          "privateBytes": process_private_bytes(processId)}
        othersCores = max(0.0, systemSeconds - ownSeconds) / wallSeconds
        return {"seconds": round(wallSeconds, 3), "processes": perProcess,
                "windowCpuShareOfOneCore": round(ownSeconds / wallSeconds, 4),
                "othersCores": round(othersCores, 3)}


class PdhFormattedValue(ctypes.Structure):
    _fields_ = [("status", ctypes.wintypes.DWORD), ("doubleValue", ctypes.c_double)]


class PdhFormattedItem(ctypes.Structure):
    _fields_ = [("name", ctypes.c_wchar_p), ("value", PdhFormattedValue)]


# The OpenGL drivers' own worker threads, by the module they start in:
# NVIDIA's "threaded optimization" (nvoglv64), AMD's (atio6axx), Intel's.
GL_DRIVER_THREAD_MODULES = ("nvoglv64.dll", "atio6axx.dll", "ig9icd64.dll", "ig12icd64.dll")
# Past this many million cycles a second the driver's worker thread is
# taking the window's calls: NVIDIA's turns itself on or off by its own
# judgement, and a frame's work moved 2.5x with it (editor-performance.md
# M5): about 550 on, under 10 off.
GL_DRIVER_THREADED_MCYCLES = 100.0
# An untouched process past this share of a core is named with the reasons
# it drew its frames for (S14).
UNTOUCHED_AWAKE_SHARE = 0.03


class GlDriverThreadReading:
    """The cycles the GL driver worker threads of the window's tabs spend over a
    span, from outside (QueryThreadCycleTime). The shell's are left out: it
    draws a frame of its own in a process of its own, and its driver chooses
    for itself."""

    def __init__(self, processIds, leftOut=None):
        self.threads = []
        processIds = [processId for processId in processIds if processId != leftOut]
        self.started = time.perf_counter()
        if os.name != "nt":
            return
        kernel32 = ctypes.WinDLL("kernel32")
        kernel32.OpenThread.restype = ctypes.wintypes.HANDLE
        kernel32.OpenProcess.restype = ctypes.wintypes.HANDLE
        psapi = ctypes.WinDLL("psapi")
        ntdll = ctypes.WinDLL("ntdll")
        self.kernel32 = kernel32
        for processId in processIds:
            process = kernel32.OpenProcess(0x0410, False, processId)
            if not process:
                continue
            modules = (ctypes.c_void_p * 1024)()
            needed = ctypes.wintypes.DWORD()
            psapi.EnumProcessModules(process, modules, ctypes.sizeof(modules), ctypes.byref(needed))
            ranges = []
            for index in range(min(needed.value // ctypes.sizeof(ctypes.c_void_p), 1024)):
                name = ctypes.create_unicode_buffer(1024)
                psapi.GetModuleFileNameExW(process, ctypes.c_void_p(modules[index]), name, 1024)
                if os.path.basename(name.value).lower() not in GL_DRIVER_THREAD_MODULES:
                    continue
                information = (ctypes.c_void_p * 3)()
                psapi.GetModuleInformation(process, ctypes.c_void_p(modules[index]), information,
                                           ctypes.sizeof(information))
                size = ctypes.cast(ctypes.byref(information, ctypes.sizeof(ctypes.c_void_p)),
                                   ctypes.POINTER(ctypes.c_uint32)).contents.value
                ranges.append((information[0] or 0, (information[0] or 0) + size))
            kernel32.CloseHandle(process)
            if not ranges:
                continue
            for threadId in threads_of(processId):
                thread = kernel32.OpenThread(0x0040 | 0x0800, False, threadId)
                if not thread:
                    continue
                start = ctypes.c_void_p()
                ntdll.NtQueryInformationThread(thread, 9, ctypes.byref(start), ctypes.sizeof(start), None)
                if any(low <= (start.value or 0) < high for low, high in ranges):
                    self.threads.append([thread, self.cycles(thread)])
                else:
                    kernel32.CloseHandle(thread)

    def cycles(self, thread):
        value = ctypes.c_ulonglong()
        self.kernel32.QueryThreadCycleTime(thread, ctypes.byref(value))
        return value.value

    def finish(self):
        seconds = max(time.perf_counter() - self.started, 1e-6)
        if not self.threads:
            return {"glDriverThreadMcycles": None}
        spent = 0
        for thread, before in self.threads:
            spent += self.cycles(thread) - before
            self.kernel32.CloseHandle(thread)
        return {"glDriverThreadMcycles": round(spent / seconds / 1e6, 1)}


def threads_of(processId):
    """The ids of a process's threads (a Toolhelp snapshot)."""

    class ThreadEntry(ctypes.Structure):
        _fields_ = [("dwSize", ctypes.wintypes.DWORD), ("cntUsage", ctypes.wintypes.DWORD),
                    ("th32ThreadID", ctypes.wintypes.DWORD), ("th32OwnerProcessID", ctypes.wintypes.DWORD),
                    ("tpBasePri", ctypes.c_long), ("tpDeltaPri", ctypes.c_long), ("dwFlags", ctypes.wintypes.DWORD)]

    kernel32 = ctypes.WinDLL("kernel32")
    snapshot = kernel32.CreateToolhelp32Snapshot(0x4, 0)
    entry = ThreadEntry()
    entry.dwSize = ctypes.sizeof(entry)
    found = []
    more = kernel32.Thread32First(snapshot, ctypes.byref(entry))
    while more:
        if entry.th32OwnerProcessID == processId:
            found.append(entry.th32ThreadID)
        more = kernel32.Thread32Next(snapshot, ctypes.byref(entry))
    kernel32.CloseHandle(snapshot)
    return found


class GpuClockReading:
    """The GPU's graphics clock over a span, read through NVIDIA's NVML in a
    thread of this process every 100 ms (no process started while a frame is
    measured): its median and least, in MHz, and the performance state. A
    light frame's time follows the clock the card has dropped to while it
    idles (M2, M3), so every round says what clock it ran at. On a machine
    without NVML it answers None."""

    library = None

    def __init__(self):
        self.samples = []
        self.states = []
        self.device = None
        self.stopping = threading.Event()
        if GpuClockReading.library is None:
            try:
                GpuClockReading.library = ctypes.CDLL(
                    os.path.join(os.environ.get("SystemRoot", "C:\\Windows"), "System32", "nvml.dll"))
                if GpuClockReading.library.nvmlInit_v2() != 0:
                    GpuClockReading.library = False
            except OSError:
                GpuClockReading.library = False
        if not GpuClockReading.library:
            self.thread = None
            return
        device = ctypes.c_void_p()
        if GpuClockReading.library.nvmlDeviceGetHandleByIndex_v2(0, ctypes.byref(device)) != 0:
            self.thread = None
            return
        self.device = device
        self.thread = threading.Thread(target=self.sample)
        self.thread.start()

    def sample(self):
        clockGraphics = 0
        while not self.stopping.is_set():
            clock = ctypes.c_uint()
            state = ctypes.c_int()
            if GpuClockReading.library.nvmlDeviceGetClockInfo(self.device, clockGraphics, ctypes.byref(clock)) == 0:
                self.samples.append(clock.value)
            if GpuClockReading.library.nvmlDeviceGetPerformanceState(self.device, ctypes.byref(state)) == 0:
                self.states.append(state.value)
            self.stopping.wait(0.1)

    def finish(self):
        if self.thread is None:
            return {"gpuClockMhz": None, "gpuClockLeastMhz": None, "gpuPerformanceStates": None}
        self.stopping.set()
        self.thread.join()
        if not self.samples:
            return {"gpuClockMhz": None, "gpuClockLeastMhz": None, "gpuPerformanceStates": None}
        return {"gpuClockMhz": statistics.median(self.samples), "gpuClockLeastMhz": min(self.samples),
                "gpuPerformanceStates": sorted(set("P%d" % state for state in self.states))}


class GpuThreeDReading:
    """Every process's share of the GPU's 3D engine over a span, read through
    PDH in this process (no PowerShell started while a frame is measured):
    the window's own and everyone else's, in percent of the engine."""

    def __init__(self, processIds):
        self.processIds = set(processId for processId in processIds if processId)
        self.pdh = ctypes.windll.pdh
        self.query = ctypes.c_void_p()
        self.counter = ctypes.c_void_p()
        self.open = self.pdh.PdhOpenQueryW(None, 0, ctypes.byref(self.query)) == 0
        if self.open and self.pdh.PdhAddEnglishCounterW(
                self.query, "\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, ctypes.byref(self.counter)) == 0:
            self.pdh.PdhCollectQueryData(self.query)
        elif self.open:
            self.pdh.PdhCloseQuery(self.query)
            self.open = False

    def finish(self):
        if not self.open:
            return {"ownGpu3dPercent": None, "othersGpu3dPercent": None}
        self.pdh.PdhCollectQueryData(self.query)
        formatDouble = 0x200
        formatNoCap = 0x8000
        size = ctypes.wintypes.DWORD(0)
        count = ctypes.wintypes.DWORD(0)
        self.pdh.PdhGetFormattedCounterArrayW(self.counter, formatDouble | formatNoCap, ctypes.byref(size),
                                              ctypes.byref(count), None)
        buffer = (ctypes.c_byte * max(1, size.value))()
        status = self.pdh.PdhGetFormattedCounterArrayW(self.counter, formatDouble | formatNoCap, ctypes.byref(size),
                                                       ctypes.byref(count), buffer)
        self.pdh.PdhCloseQuery(self.query)
        self.open = False
        if status != 0:
            return {"ownGpu3dPercent": None, "othersGpu3dPercent": None}
        items = ctypes.cast(buffer, ctypes.POINTER(PdhFormattedItem))
        own = 0.0
        others = 0.0
        for index in range(count.value):
            match = re.match(r"pid_(\d+)_", items[index].name or "")
            if not match:
                continue
            if int(match.group(1)) in self.processIds:
                own += items[index].value.doubleValue
            else:
                others += items[index].value.doubleValue
        return {"ownGpu3dPercent": round(own, 1), "othersGpu3dPercent": round(others, 1)}


def other_editors():
    """Every GE editor and GhostPlayer running on this machine, with its CPU over a second."""
    query = ("Get-CimInstance Win32_Process -Filter 'ExecutablePath IS NOT NULL' | "
             "Where-Object { $_.Name -like 'GE *' -or $_.Name -like 'GhostPlayer*' } | "
             "Select-Object ProcessId, ExecutablePath | ConvertTo-Json -Compress")
    try:
        answer = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", query],
                                capture_output=True, text=True, timeout=60)
        rows = json.loads(answer.stdout) if answer.stdout.strip() else []
    except (OSError, ValueError, subprocess.TimeoutExpired):
        return []
    if isinstance(rows, dict):
        rows = [rows]
    reading = OutsideReading([row["ProcessId"] for row in rows])
    time.sleep(1.0)
    shares = reading.finish()["processes"]
    return [{"pid": row["ProcessId"], "path": row["ExecutablePath"],
             "cpuShareOfOneCore": shares.get(str(row["ProcessId"]), {}).get("cpuShareOfOneCore")}
            for row in rows]


def gpu_engine_sampler(processIds, seconds):
    """Starts PowerShell sampling the 3D engine's utilisation of the processes
    once a second; `collect` answers the mean of the per-second sums, in percent."""
    paths = ",".join("'\\GPU Engine(pid_%d_*engtype_3D)\\Utilization Percentage'" % processId
                     for processId in processIds)
    script = ("$samples = Get-Counter -Counter @(%s) -SampleInterval 1 -MaxSamples %d -ErrorAction SilentlyContinue; "
              "$samples | ForEach-Object { ($_.CounterSamples | Measure-Object -Property CookedValue -Sum).Sum } "
              "| ConvertTo-Json -Compress" % (paths, max(1, int(seconds))))
    process = subprocess.Popen(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)

    def collect():
        try:
            output, _ = process.communicate(timeout=seconds + 60)
            values = json.loads(output) if output.strip() else []
        except (ValueError, subprocess.TimeoutExpired):
            process.kill()
            return None
        if not isinstance(values, list):
            values = [values]
        values = [value for value in values if isinstance(value, (int, float))]
        return round(statistics.mean(values), 2) if values else None

    return collect


# --- Fixtures ----------------------------------------------------------------

def camera_entity():
    return {"name": "Main Camera", "components": [
        {"type": "Transform", "x": 0.0, "y": 2.0, "z": -6.0,
         "rotation": {"x": -0.18685, "y": 0.15145, "z": 0.02917, "w": 0.97021},
         "scaleX": 1.0, "scaleY": 1.0, "scaleZ": 1.0},
        {"type": "Camera", "fieldOfView": 50.0}]}


def cube_entities(count):
    columns = max(1, int(math.ceil(math.sqrt(count))))
    entities = []
    for index in range(count):
        row, column = divmod(index, columns)
        entities.append({"name": "Cube %d" % index, "components": [
            {"type": "Transform", "x": (column - columns / 2.0) * 1.5, "y": 0.4,
             "z": (row - columns / 2.0) * 1.5, "scaleX": 0.4, "scaleY": 0.4, "scaleZ": 0.4},
            {"type": "MeshRenderer", "mesh": "cube.obj"}]})
    return entities


def write_project(directory, title, entities, sourceNonce=None):
    """A project as New Project makes one (the template's src, a manifest, a
    scene), written whole; only ever while it is not open."""
    if os.path.isdir(directory):
        shutil.rmtree(directory)
    os.makedirs(directory)
    shutil.copytree(TEMPLATE_SOURCE, os.path.join(directory, "src"))
    with open(os.path.join(directory, "project.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump({"id": os.path.basename(directory), "module": "game", "title": title}, handle, indent=2)
    with open(os.path.join(directory, "scene.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump({"version": 3, "entities": entities}, handle, indent=1)


class Fixtures:
    def __init__(self, windowDirectory, sandsDirectory):
        self.root = os.path.join(windowDirectory, "fixtures")
        self.sands = sandsDirectory

    def objects(self, count):
        return os.path.join(self.root, "objects-%d" % count)

    def listed(self, index):
        return os.path.join(self.root, "list", "listed-%03d" % index)

    @property
    def template(self):
        return self.objects(0)

    def make(self):
        print("Writing the fixtures into " + self.root)
        for count in OBJECT_COUNTS:
            write_project(self.objects(count), "Objects %d" % count, [camera_entity()] + cube_entities(count))
        for index in range(max(HOME_LIST_LENGTHS)):
            write_project(self.listed(index), "Listed %03d" % index, [camera_entity()])

    def rewrite_scenes(self):
        """Every run starts from the same scenes: S11's edits are saved."""
        for count in OBJECT_COUNTS:
            with open(os.path.join(self.objects(count), "scene.json"), "w", encoding="utf-8",
                      newline="\n") as handle:
                json.dump({"version": 3, "entities": [camera_entity()] + cube_entities(count)}, handle, indent=1)

    def scenario_projects(self):
        paths = [self.objects(count) for count in OBJECT_COUNTS]
        if self.sands:
            paths.append(self.sands)
        return paths


def write_project_list(windowDirectory, paths):
    """The window's Home list, written while the window is closed, keeping the
    trust each project's code was given."""
    listFile = os.path.join(windowDirectory, "work", "projects.json")
    trusted = {}
    try:
        with open(listFile, encoding="utf-8") as handle:
            for entry in json.load(handle).get("projects", []):
                trusted[os.path.normcase(os.path.normpath(entry["path"]))] = entry.get("trustedCode", [])
    except (OSError, ValueError, KeyError):
        pass
    entries = [{"path": path, "trustedCode": trusted.get(os.path.normcase(os.path.normpath(path)), [])}
               for path in paths]
    os.makedirs(os.path.dirname(listFile), exist_ok=True)
    with open(listFile, "w", encoding="utf-8", newline="\n") as handle:
        json.dump({"projects": entries, "version": 2}, handle, indent=2)


# --- The window ----------------------------------------------------------------

class Window:
    """A window of its own: a shell, which takes the port the launch is given
    and draws Home, and its tabs, each project opened a process of its own
    (editor-tabs-shell.md D10). `port` is the agent port of what the window
    shows: the shell's while it shows Home, the project's tab's once one is
    open (follow), the shell's again once that tab went Home."""

    def __init__(self, name, debug):
        self.name = name
        self.debug = debug
        self.directory = os.path.join(WINDOWS_DIRECTORY, name)
        self.port = None
        self.shellPid = None
        self.shellPort = None
        self.staleEndpoints = 0
        self.openedAt = 0.0

    def launch_environment(self):
        environment = dict(os.environ)
        environment["GHOST_AGENT"] = AGENT
        environment.pop("GHOST_FRAME_TIMING", None)
        return environment

    def sweep_stale_endpoints(self):
        """Deletes the agent endpoint files of this window's tabs whose process
        is gone: each one costs `dev.py open` a refused connection, about two
        seconds on Windows. Answers how many there were."""
        directory = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine", "agents")
        removed = 0
        try:
            names = os.listdir(directory)
        except OSError:
            return 0
        for name in names:
            path = os.path.join(directory, name)
            try:
                with open(path, encoding="utf-8") as handle:
                    endpoint = json.load(handle)
            except (OSError, ValueError):
                continue
            if os.path.normcase(os.path.normpath(str(endpoint.get("dataDirectory", "")))) != \
                    os.path.normcase(os.path.normpath(self.directory)):
                continue
            if process_cpu_seconds(endpoint.get("pid") or 0) is None:
                try:
                    os.remove(path)
                    removed += 1
                except OSError:
                    pass
        self.staleEndpoints += removed
        return removed

    def first_frame_milliseconds(self, since):
        """The '[GLBridge] First frame swapped, N ms after the process was created'
        lines of the logs written since `since` (time.time()): the shell's and
        its first tab's, each process a log of its own, begun anew at launch."""
        directory = os.path.join(self.directory, "work", "logs")
        values = []
        try:
            names = os.listdir(directory)
        except OSError:
            return values
        for name in names:
            path = os.path.join(directory, name)
            if not name.endswith(".log") or os.path.getmtime(path) < since:
                continue
            with open(path, "rb") as handle:
                text = handle.read().decode("utf-8", "replace")
            values += [float(value) for value in
                       re.findall(r"First frame swapped, ([0-9.]+) ms after the process", text)]
        return values

    def open(self):
        """Opens the window; answers the seconds `dev.py open` took to an answering editor."""
        self.sweep_stale_endpoints()
        self.openedAt = time.time()
        arguments = [sys.executable, DEV_SCRIPT, "open", self.name] + (["--debug"] if self.debug else [])
        startedAt = time.perf_counter()
        opened = subprocess.run(arguments, env=self.launch_environment(), capture_output=True, text=True,
                                timeout=600)
        seconds = time.perf_counter() - startedAt
        portMatch = re.search(r"127\.0\.0\.1:(\d+)\.", opened.stdout)
        pidMatch = re.search(r"\(pid (\d+)\)\.", opened.stdout)
        if opened.returncode != 0 or portMatch is None:
            raise RuntimeError("dev.py open failed:\n" + opened.stdout + opened.stderr)
        self.port = int(portMatch.group(1))
        self.shellPid = int(pidMatch.group(1)) if pidMatch else None
        self.read_shell()
        if self.shellPort is None:
            self.shellPort = self.port
        return seconds

    def follow(self, answer):
        """Where an answer sends the window's driving: open_project on the
        shell answers with the project's tab's port, go_home in a tab with
        the shell's (followAgentPort). Answers the port now driven."""
        port = (answer.get("data") or {}).get("followAgentPort")
        if isinstance(port, int) and port > 0:
            self.port = port
        return self.port

    def read_shell(self):
        for attempt in range(40):
            try:
                with open(os.path.join(self.directory, "work", "tabs", "shell.json"), encoding="utf-8") as handle:
                    shell = json.load(handle)
                if shell.get("pid") == self.shellPid or self.shellPid is None:
                    self.shellPid = shell["pid"]
                    self.shellPort = shell["agentPort"]
                    return
            except (OSError, ValueError, KeyError):
                pass
            time.sleep(0.25)
        self.shellPort = None

    def tabs(self):
        port = self.shellPort or self.port
        answer = command(port, "list_tabs")
        return (answer.get("data") or {}).get("tabs", []) if answer.get("ok") else []

    def frames_by_pace(self):
        """Each process's frames counted by why it drew them (get_state's
        tabs.framesByPace, ApplicationContextController::SecondsToWait) and
        its touches by where they came from (window.touches), by pid. Asking
        wakes each one for a frame or a few ("agent read")."""
        ports = {}
        if self.shellPid and self.shellPort:
            ports[self.shellPid] = self.shellPort
        for tab in self.tabs():
            # A tab on Home is no process (D10): its port is the shell's, counted above.
            if not tab.get("ended") and not tab.get("home") and tab.get("agentPort"):
                ports[tab["pid"]] = tab["agentPort"]
        counts = {}
        for processId, port in ports.items():
            try:
                answer = state(port)
                counts[processId] = dict(answer["tabs"].get("framesByPace") or {})
                for touch, count in (answer["window"].get("touches") or {}).items():
                    counts[processId]["touch:" + touch] = count
            except Exception:
                pass
        return counts

    def processes(self):
        processIds = [self.shellPid] if self.shellPid else []
        processIds += [tab["pid"] for tab in self.tabs() if not tab.get("ended") and not tab.get("home")]
        return sorted(set(processIds))

    def close(self):
        """`dev.py close`: the window closed and its copy of the editor deleted (the run's start and end)."""
        subprocess.run([sys.executable, DEV_SCRIPT, "close", self.name], env=self.launch_environment(),
                       capture_output=True, text=True, timeout=300)
        self.port = None

    def quit(self):
        """close_window, as the close button does, keeping the window's copy of
        the editor for the next open; answers the seconds until every process ended."""
        processIds = self.processes()
        startedAt = time.perf_counter()
        command(self.shellPort or self.port, "close_window", {"force": True}, 30)
        for processId in processIds:
            wait_for_exit(processId, 30000)
        self.port = None
        return time.perf_counter() - startedAt

    def shut(self):
        if self.port is not None:
            self.quit()

    def picture_pixels(self):
        """The pixels a project's picture has: the tab's own while one is
        driven; on Home the shell's window less its tab strip, the part a
        tab's picture takes when one opens."""
        if self.port and self.shellPort and self.port != self.shellPort:
            return state(self.port)["window"]["pixels"]
        window = state(self.shellPort or self.port)["window"]
        strip = int(round(TAB_STRIP_POINTS * (window.get("contentScale") or 1.0))) if self.shellPort else 0
        return [window["pixels"][0], window["pixels"][1] - strip]

    def size(self, width, height):
        """Sizes the shell's window so the tab's picture is width x height pixels,
        as near as the desktop and its scale let it; answers the tab's pixels.
        set_window_size takes points, a pixel being the display's scale of one."""
        target = self.shellPort or self.port
        scale = state(target)["window"].get("contentScale") or 1.0
        askedWidth = width / scale
        askedHeight = height / scale + (TAB_STRIP_POINTS if self.shellPort else 0)
        pixels = None
        for attempt in range(4):
            command(target, "set_window_size", {"points": [int(round(askedWidth)), int(round(askedHeight))]})
            time.sleep(0.6)
            pixels = self.picture_pixels()
            if pixels[0] == width and pixels[1] == height:
                break
            askedWidth += (width - pixels[0]) / scale
            askedHeight += (height - pixels[1]) / scale
        return pixels


# --- Measuring ------------------------------------------------------------------

def medians(values):
    """A summary's medians, for a value that is a summary of summaries (measure_frame's gpu)."""
    if not isinstance(values, dict):
        return values
    return {key: (value.get("median") if isinstance(value, dict) else value) for key, value in values.items()}


def summarize(data):
    sections = sorted(data.get("sections") or [], key=lambda section: -(section.get("meanPerFrameMs") or 0))
    counts = {name: values.get("median") for name, values in (data.get("counts") or {}).items()}
    return {
        "frames": data.get("frames"), "seconds": data.get("seconds"), "vsync": data.get("vsync"),
        "window": data.get("window"),
        "workMs": data.get("workMs"), "intervalMs": data.get("intervalMs"), "presentMs": data.get("presentMs"),
        "swapMs": data.get("swapMs"), "outsideSectionsMs": data.get("outsideSectionsMs"),
        "framesOver": {key: value for key, value in data.items() if key.startswith("framesOver")},
        "gpu": medians(data.get("gpu")), "process": data.get("process"), "glCalls": data.get("glCalls"),
        "sections": [{"name": section.get("name"), "depth": section.get("depth"),
                      "meanPerFrameMs": section.get("meanPerFrameMs"),
                      "drawCalls": (section.get("glCalls") or {}).get("drawCalls")} for section in sections[:30]],
        "counts": counts,
        "longestFrames": data.get("longestFrames"), "framesWorkOver50Ms": data.get("framesWorkOver50Ms"),
    }


class Run:
    def __init__(self, arguments, window):
        self.arguments = arguments
        self.window = window
        self.results = {}
        self.notes = []
        self.sizeLabel = None
        # The machine's CPU use with no window of this run open (machine_idle_reading):
        # a measurement is marked busy when the others use busy_cores more than this.
        self.idleCores = 0.0

    def record(self, scenario, variant, value):
        key = variant if self.sizeLabel is None or scenario not in SIZED_SCENARIOS else \
            "%s @ %s" % (variant, self.sizeLabel)
        self.results.setdefault(scenario, {})[key] = value
        line = value.get("line") if isinstance(value, dict) else None
        print("  %s %s: %s" % (scenario, key, line or json.dumps(value)[:200]), flush=True)

    def measure(self, scenario, variant, port=None, beforeRound=None, afterRound=None, seconds=None,
                vsync=True, rounds=None):
        """measure_frame in rounds after the settle; the round with the median work is kept."""
        port = port or self.window.port
        seconds = seconds or self.arguments.seconds
        rounds = rounds or self.arguments.rounds
        time.sleep(self.arguments.settle)
        kept = []
        for roundIndex in range(rounds):
            if beforeRound:
                beforeRound()
            if self.arguments.free_warmup > 0:
                # A short run without the display's wait first: NVIDIA's driver
                # turns its worker thread off after one, and stays so, and a
                # frame's work moved 2.5x with that thread (M5).
                command(port, "measure_frame", {"seconds": self.arguments.free_warmup, "vsync": False},
                        self.arguments.free_warmup + 60)
            processIds = self.window.processes()
            outside = OutsideReading(processIds)
            gpuReading = GpuThreeDReading(processIds)
            clockReading = GpuClockReading()
            driverReading = GlDriverThreadReading(processIds, self.window.shellPid)
            answer = command(port, "measure_frame", {"seconds": seconds, "vsync": vsync}, seconds + 60)
            outsideResult = outside.finish()
            outsideResult.update(gpuReading.finish())
            outsideResult.update(clockReading.finish())
            outsideResult.update(driverReading.finish())
            if afterRound:
                afterRound()
            if not answer.get("ok"):
                self.notes.append("%s %s: measure_frame failed: %s" % (scenario, variant, answer.get("message")))
                continue
            summary = summarize(answer["data"])
            summary["outside"] = outsideResult
            kept.append(summary)
        if not kept:
            self.record(scenario, variant, {"failed": True})
            return None
        kept.sort(key=lambda summary: summary["workMs"]["median"])
        chosen = dict(kept[len(kept) // 2])
        chosen["rounds"] = [{"workMedian": summary["workMs"]["median"], "workP95": summary["workMs"]["p95"],
                             "cpuMsPerFrame": (summary["process"] or {}).get("cpuMsPerFrame"),
                             "gpuFrameMs": (summary["gpu"] or {}).get("frameMs"),
                             "othersCores": summary["outside"]["othersCores"],
                             "othersGpu3dPercent": summary["outside"]["othersGpu3dPercent"],
                             "gpuClockMhz": summary["outside"]["gpuClockMhz"],
                             "glDriverThreadMcycles": summary["outside"]["glDriverThreadMcycles"]}
                            for summary in kept]
        marks = []
        if max(summary["outside"]["othersCores"] for summary in kept) > self.idleCores + self.arguments.busy_cores:
            marks.append("busy")
        othersGpu = [summary["outside"]["othersGpu3dPercent"] for summary in kept
                     if summary["outside"]["othersGpu3dPercent"] is not None]
        if othersGpu and max(othersGpu) > self.arguments.busy_gpu:
            marks.append("gpu shared %.0f%%" % max(othersGpu))
        if chosen["frames"] is not None and chosen["frames"] < seconds * 20:
            marks.append("few frames")
        if (chosen["outside"].get("glDriverThreadMcycles") or 0) > GL_DRIVER_THREADED_MCYCLES:
            marks.append("gl driver threaded")
        chosen["marks"] = marks
        gpu = chosen.get("gpu") or {}
        chosen["line"] = "work %.3f ms (p95 %.3f), interval %.2f, cpu %.2f ms/frame, gpu %s ms at %s MHz, draws %.0f%s" % (
            chosen["workMs"]["median"], chosen["workMs"]["p95"], chosen["intervalMs"]["median"],
            (chosen["process"] or {}).get("cpuMsPerFrame") or 0, gpu.get("frameMs"), chosen["outside"]["gpuClockMhz"],
            (chosen["glCalls"] or {}).get("drawCalls") or 0, (" [" + ", ".join(marks) + "]") if marks else "")
        self.record(scenario, variant, chosen)
        return chosen

    # --- Helpers on the open window ---

    def open_project(self, path, port=None):
        """Opens the project and answers the port that drives it: on the
        shell (the window on Home) it opens in a tab of its own, whose port
        the answer names (followAgentPort); in a project's tab, in that tab.
        Without `port` the window follows it. Code new to the window waits on
        trust: the answer says so (the shell's too, from the tab's record),
        else the tab's state does, and trust_code there builds it."""
        asked = port or self.window.port
        answer = command(asked, "open_project", {"path": path}, 900)
        data = answer.get("data") or {}
        tabPort = data.get("followAgentPort") or asked
        if port is None:
            self.window.port = tabPort
        if not answer.get("ok"):
            if not (data.get("trustPending") or self.trust_pending(tabPort)):
                raise RuntimeError("open_project %s: %s" % (path, answer.get("message")))
            require(command(tabPort, "trust_code", {}, 900), "trust_code " + path)
        command(tabPort, "wait_for_assets", {}, 600)
        return tabPort

    def trust_pending(self, port):
        try:
            return bool(state(port)["editor"]["build"].get("trustPending"))
        except (OSError, ValueError, KeyError, TypeError):
            return False

    def go_home(self, port=None):
        """go_home where the window is driven (or on `port`): a project's tab
        ends and the shell draws Home; answers the port Home is driven from."""
        asked = port or self.window.port
        answer = command(asked, "go_home")
        home = (answer.get("data") or {}).get("followAgentPort") or asked
        if port is None or port == self.window.port:
            self.window.port = home
        return home

    def scene_view(self, port=None):
        port = port or self.window.port
        command(port, "show_flow", {"shown": False})
        command(port, "set_view", {"view": "scene"})

    def project_layout(self):
        points = state(self.window.port)["window"]["points"]
        return points[0], points[1]

    # --- The scenarios ---

    def s1_home_list(self):
        """Home, untouched, with 5, 50 and 200 projects listed: a window a length."""
        for length in HOME_LIST_LENGTHS:
            self.window.shut()
            write_project_list(self.window.directory, [self.fixtures.listed(index) for index in range(length)])
            self.window.open()
            for width, height in self.sizes:
                self.use_size(width, height)
                self.measure("S1", "home, %d projects" % length)
        self.sizeLabel = None
        self.window.shut()

    def s2_map(self):
        port = self.open_project(self.fixtures.template)
        command(port, "show_flow", {"shown": True})
        self.measure("S2", "map")
        command(port, "play")
        time.sleep(self.arguments.play_settle)
        command(port, "show_flow", {"shown": True})
        self.measure("S2", "map with a run's picture")
        command(port, "stop")
        command(port, "show_flow", {"shown": False})

    def s3_to_s5_objects(self):
        for count in OBJECT_COUNTS:
            port = self.open_project(self.fixtures.objects(count))
            width, height = self.project_layout()
            self.scene_view()
            command(port, "select_object", {"object": ""})
            self.measure("S3", "%d objects" % count)
            command(port, "select_object", {"object": "Cube 0" if count else "Main Camera"})
            self.measure("S4", "%d objects" % count)
            command(port, "select_object", {"object": ""})
            # The Hierarchy sits at the window's top right (the side panel).
            for tick in range(15):
                send_input(port, {"type": "mouse", "x": width - 150, "y": 150, "action": 0})
                send_input(port, {"type": "scroll", "xoffset": 0, "yoffset": -1})
                state(port)
            send_input(port, {"type": "mouse", "x": width // 3, "y": height // 2, "action": 0})
            release_input(port)
            self.measure("S5", "%d objects, scrolled" % count)

    def s6_game_view(self):
        projects = [("template", self.fixtures.template)] + ([("Desert Sweepers", self.fixtures.sands)]
                                                             if self.fixtures.sands else [])
        for label, path in projects:
            port = self.open_project(path)
            command(port, "show_flow", {"shown": False})
            command(port, "set_view", {"view": "game"})
            self.measure("S6", "%s, stopped" % label)
            command(port, "play")
            time.sleep(self.arguments.play_settle)
            self.measure("S6", "%s, playing" % label)
            command(port, "stop")
    def s8_modelling(self):
        if not self.fixtures.sands:
            self.notes.append("S8: no --sands, skipped")
            return
        port = self.open_project(self.fixtures.sands)
        require(command(port, "show_modelling_panel", {"show": True, "object": ""}), "show_modelling_panel")
        self.measure("S8", "objects' map")
        models = (command(port, "list_models").get("data") or {}).get("objects") or []
        chosen = None
        for model in models:
            for step in model.get("steps", []):
                if step.get("made"):
                    chosen = (model["name"], step["step"])
                    break
            if chosen:
                break
        if chosen:
            answer = command(port, "show_modelling_panel", {"show": True, "object": chosen[0], "step": chosen[1],
                                                            "stage": "card"})
            if answer.get("ok"):
                self.measure("S8", "a step's card (%s, %s)" % chosen)
            else:
                self.notes.append("S8: the card did not open: %s" % answer.get("message"))
        command(port, "show_modelling_panel", {"show": False})

    def close_popups(self, port, times=2):
        for index in range(times):
            press_key(port, KEY_ESCAPE)
        release_input(port)
        time.sleep(0.3)

    def s9_popups(self):
        port = self.open_project(self.fixtures.template)
        self.scene_view()
        for label, name, args in [("command palette", "show_command_palette", {}),
                                  ("Adjust with the sky's colour picker", "show_sky_color_picker", {}),
                                  ("Export", "show_export_popup", {})]:
            answer = command(port, name, args)
            if answer.get("ok"):
                self.measure("S9", label)
            else:
                self.notes.append("S9 %s: %s" % (label, answer.get("message")))
            self.close_popups(port)
        port = self.go_home()
        for label, name, args in [("Home's settings", "show_home_settings", {}),
                                  ("Home's settings with a colour picker", "show_color_picker",
                                   {"name": "Background"})]:
            answer = command(port, name, args)
            if answer.get("ok"):
                self.measure("S9", label)
            else:
                self.notes.append("S9 %s: %s" % (label, answer.get("message")))
            self.close_popups(port)

    def drive_while_measuring(self, scenario, variant, drive):
        """measure_frame once over `drive`, which sends the hands' events until told to stop."""
        port = self.window.port
        stop = threading.Event()
        driver = threading.Thread(target=drive, args=(stop,), daemon=True)
        time.sleep(self.arguments.settle)
        outside = OutsideReading(self.window.processes())
        driver.start()
        time.sleep(0.3)
        answer = command(port, "measure_frame", {"seconds": self.arguments.seconds}, self.arguments.seconds + 60)
        stop.set()
        driver.join(30)
        release_input(port)
        outsideResult = outside.finish()
        if not answer.get("ok"):
            self.notes.append("%s %s: %s" % (scenario, variant, answer.get("message")))
            return None
        summary = summarize(answer["data"])
        summary["outside"] = outsideResult
        gpu = summary.get("gpu") or {}
        summary["line"] = "work %.3f ms (p95 %.3f, max %.2f), cpu %.2f ms/frame, gpu %s ms" % (
            summary["workMs"]["median"], summary["workMs"]["p95"], summary["workMs"]["max"],
            (summary["process"] or {}).get("cpuMsPerFrame") or 0, gpu.get("frameMs"))
        self.record(scenario, variant, summary)
        return summary

    def s10_hands(self):
        port = self.open_project(self.fixtures.objects(1000))
        self.scene_view()
        width, height = self.project_layout()
        viewport = state(port)["game"]["viewport"]
        viewWidth = int(viewport["width"])
        # focus_selection puts the selected object, and its gizmo, at the view's centre.
        centreX = int(viewport["x"] + viewport["width"] / 2)
        centreY = int(viewport["y"] + viewport["height"] / 2)
        period = 1.0 / 60.0

        def orbit(stop):
            x = viewWidth // 4
            y = int(height * 0.8)
            send_input(port, {"type": "mouse", "x": x, "y": y, "action": 0})
            send_input(port, {"type": "mouse", "x": x, "y": y, "action": 1, "button": 0})
            step = 0
            while not stop.is_set():
                step += 1
                send_input(port, {"type": "mouse", "x": x + int(120 * math.sin(step / 30.0)),
                                  "y": y - int(40 * math.cos(step / 45.0)), "action": 0})
                time.sleep(period)
            send_input(port, {"type": "mouse", "x": x, "y": y, "action": 2, "button": 0})

        command(port, "select_object", {"object": ""})
        self.drive_while_measuring("S10", "orbit, 1000 objects", orbit)

        command(port, "select_object", {"object": "Cube 0"})
        command(port, "focus_selection")
        time.sleep(0.5)
        centreX, centreY = self.find_gizmo(port, centreX, centreY)
        before = (command(port, "get_object", {"object": "Cube 0"}).get("data") or {})

        def gizmo(stop):
            send_input(port, {"type": "mouse", "x": centreX, "y": centreY, "action": 0})
            send_input(port, {"type": "mouse", "x": centreX, "y": centreY, "action": 1, "button": 0})
            step = 0
            while not stop.is_set():
                step += 1
                send_input(port, {"type": "mouse", "x": centreX + int(80 * math.sin(step / 25.0)),
                                  "y": centreY, "action": 0})
                time.sleep(period)
            send_input(port, {"type": "mouse", "x": centreX, "y": centreY, "action": 2, "button": 0})

        summary = self.drive_while_measuring("S10", "a drag from the selected object's centre, 1000 objects", gizmo)
        after = (command(port, "get_object", {"object": "Cube 0"}).get("data") or {})
        if summary is not None:
            summary["moved"] = json.dumps(before.get("transform", before)) != json.dumps(after.get("transform", after))
            summary["gizmoAt"] = [centreX, centreY]
        command(port, "undo")
        command(port, "select_object", {"object": ""})

        def scroll(stop):
            send_input(port, {"type": "mouse", "x": width - 150, "y": 150, "action": 0})
            direction = -1
            step = 0
            while not stop.is_set():
                step += 1
                if step % 40 == 0:
                    direction = -direction
                send_input(port, {"type": "scroll", "xoffset": 0, "yoffset": direction})
                time.sleep(period)

        self.drive_while_measuring("S10", "scrolling the Hierarchy, 1000 objects", scroll)
        state(port)
        release_input(port)

    def find_gizmo(self, port, centreX, centreY):
        """The point a press takes the selected object's gizmo at: focus_selection
        centres it in the part of the view the side panel leaves, so the
        candidates run left from the view's centre; each is tried with a short
        drag, read back with get_object and undone."""
        def position():
            data = command(port, "get_object", {"object": "Cube 0"}).get("data") or {}
            return json.dumps(data.get("transform", data))

        for offset in range(0, 400, 10):
            x = centreX - offset
            before = position()
            send_input(port, {"type": "mouse", "x": x, "y": centreY, "action": 0})
            send_input(port, {"type": "mouse", "x": x, "y": centreY, "action": 1, "button": 0})
            state(port)
            for step in range(1, 6):
                send_input(port, {"type": "mouse", "x": x + step * 8, "y": centreY, "action": 0})
                state(port)
            send_input(port, {"type": "mouse", "x": x + 40, "y": centreY, "action": 2, "button": 0})
            state(port)
            release_input(port)
            moved = position() != before
            if moved:
                command(port, "undo")
            # A press that missed the gizmo orbited the view, or picked another object.
            command(port, "select_object", {"object": "Cube 0"})
            command(port, "focus_selection")
            time.sleep(0.3)
            if moved:
                return x, centreY
        self.notes.append("S10: no press took the gizmo; the drag is measured from the view's centre")
        return centreX, centreY

    def s11_edits(self):
        for count in OBJECT_COUNTS[1:]:
            port = self.open_project(self.fixtures.objects(count))
            self.scene_view()
            timings = {"edit": [], "undo": [], "redo": []}
            savesBefore = state(port)["editor"]["timing"].get("saves") or 0
            saveMs = []
            holder = {}

            def measure_meanwhile():
                holder["answer"] = command(port, "measure_frame", {"seconds": self.arguments.edit_seconds},
                                           self.arguments.edit_seconds + 60)

            measurer = threading.Thread(target=measure_meanwhile, daemon=True)
            measurer.start()
            time.sleep(0.3)
            for kind in ["edit", "undo", "redo"]:
                for index in range(self.arguments.edits):
                    startedAt = time.perf_counter()
                    if kind == "edit":
                        answer = command(port, "set_transform", {"object": "Cube %d" % (index % count),
                                                                 "position": [index * 0.01, 1.0, 0.0]})
                    else:
                        answer = command(port, kind)
                    timings[kind].append((time.perf_counter() - startedAt) * 1000.0)
                    if not answer.get("ok"):
                        self.notes.append("S11 %d objects: %s failed: %s" % (count, kind, answer.get("message")))
                        break
                    lastSave = state(port)["editor"]["timing"].get("saveMs")
                    if lastSave is not None:
                        saveMs.append(lastSave)
            measurer.join(self.arguments.edit_seconds + 90)
            savesAfter = state(port)["editor"]["timing"].get("saves") or 0
            frame = summarize((holder.get("answer") or {}).get("data") or {}) if (holder.get("answer") or {}).get(
                "ok") else None
            value = {kind: {"median": round(statistics.median(values), 3), "max": round(max(values), 3),
                            "count": len(values)} for kind, values in timings.items() if values}
            value["saves"] = savesAfter - savesBefore
            value["saveMs"] = {"median": round(statistics.median(saveMs), 3), "max": round(max(saveMs), 3)} \
                if saveMs else None
            if frame:
                value["frame"] = {"workMs": frame["workMs"], "framesOver": frame["framesOver"],
                                  "frames": frame["frames"]}
            value["line"] = "edit %.2f ms, undo %.2f, redo %.2f (round trip, median); save %s ms median; %d saves" % (
                value.get("edit", {}).get("median", 0), value.get("undo", {}).get("median", 0),
                value.get("redo", {}).get("median", 0), (value["saveMs"] or {}).get("median"), value["saves"])
            self.record("S11", "%d objects" % count, value)

    def s12_durations(self):
        """Launch, open, build (cached), play, stop, go Home, quit: five times each."""
        rows = []
        self.window.shut()
        write_project_list(self.window.directory, self.fixtures.scenario_projects())
        for attempt in range(self.arguments.repeats):
            launch = self.window.open()
            port = self.window.port
            time.sleep(1.0)
            firstFrames = self.window.first_frame_milliseconds(self.window.openedAt)
            openAnswer = command(port, "open_project", {"path": self.fixtures.objects(100)}, 900)
            openData = openAnswer.get("data") or {}
            # The project opens in a tab of its own, driven by its port (D10).
            port = self.window.follow(openAnswer)
            command(port, "wait_for_assets", {}, 300)
            timing = state(port)["editor"]["timing"]
            build = command(port, "build", {}, 900).get("data") or {}
            play = command(port, "play").get("data") or {}
            time.sleep(1.0)
            stop = command(port, "stop").get("data") or {}
            homeAnswer = command(port, "go_home")
            home = homeAnswer.get("data") or {}
            self.window.follow(homeAnswer)
            quit = self.window.quit()
            rows.append({"launchSeconds": round(launch, 3),
                         "firstFrameMs": max(firstFrames) if firstFrames else None, "openToLoadedMs": openData.get("milliseconds"),
                         "openToFirstPictureMs": timing.get("openToFirstPictureMs"),
                         "openToAssetsMs": timing.get("openToAssetsMs"), "buildSeconds": build.get("seconds"),
                         "buildCached": build.get("cached"), "playMs": play.get("milliseconds"),
                         "stopMs": stop.get("milliseconds"), "goHomeMs": home.get("milliseconds"),
                         "quitSeconds": round(quit, 3), "openOk": openAnswer.get("ok")})
            print("    S12 attempt %d: %s" % (attempt + 1, json.dumps(rows[-1])), flush=True)
        summary = {}
        for key in rows[0]:
            values = [row[key] for row in rows if isinstance(row.get(key), (int, float))
                      and not isinstance(row.get(key), bool)]
            if values:
                summary[key] = {"median": round(statistics.median(values), 3), "min": round(min(values), 3),
                                "max": round(max(values), 3)}
        summary["attempts"] = rows
        summary["line"] = ", ".join("%s %s" % (key, value["median"]) for key, value in summary.items()
                                    if isinstance(value, dict))
        self.record("S12", "objects-100, %d times" % len(rows), summary)
        self.window.open()

    def wait_until_calm(self, timeoutSeconds=90.0):
        """Waits until every tab behind the front one uses under a tenth of a
        core (the shell and the front tab draw every frame): a new tab compiles
        and links its programs first (GLProgram's warm-up), for some seconds."""
        endAt = time.perf_counter() + timeoutSeconds
        while time.perf_counter() < endAt:
            frontPid = state(self.window.port)["tabs"].get("front")
            reading = OutsideReading([pid for pid in self.window.processes()
                                      if pid not in (frontPid, self.window.shellPid)])
            time.sleep(1.0)
            shares = [value["cpuShareOfOneCore"] for value in reading.finish()["processes"].values()]
            if not shares or max(shares) < 0.1:
                return True
        self.notes.append("the window's processes did not calm within %d s" % timeoutSeconds)
        return False

    def s13_tabs(self):
        """Tabs (D10, editor-tabs-shell.md): a tab on Home is no process but
        the shell's Home, an id below zero with no port of its own, so the
        tabs behind on Home cost the window nothing; a project's tab is a
        process, made behind by new_tab with its project, and the switch is
        timed between the Home tab in front and that one."""
        port = self.go_home()
        shellPort = self.window.shellPort or port
        frontHome = next((tab["pid"] for tab in self.window.tabs() if tab.get("front")), None)
        self.measure("S13", "1 tab, Home")
        added = []
        for wanted in [2, 4]:
            while len(added) + 1 < wanted:
                data = require(command(shellPort, "new_tab", {"background": True}, 120), "new_tab")
                added.append(data.get("pid"))
            self.wait_until_calm()
            self.measure("S13", "%d tabs, the front one on Home, the rest behind on Home" % wanted)
        # One of the tabs behind becomes a project's: a Home tab behind
        # cannot open one (open_project opens in the tab in front), so it is
        # closed and a project's tab made behind in its place.
        command(shellPort, "close_tab", {"pid": added.pop(0)}, 60)
        answer = command(shellPort, "new_tab", {"project": self.fixtures.template, "background": True}, 900)
        data = answer.get("data") or {}
        behindPid = data.get("pid")
        behindPort = data.get("agentPort")
        if not answer.get("ok") or not behindPort:
            self.notes.append("S13: new_tab with a project gave no tab: %s" % answer.get("message"))
            behindPid = None
        else:
            if self.trust_pending(behindPort):
                require(command(behindPort, "trust_code", {}, 900), "trust_code " + self.fixtures.template)
            command(behindPort, "wait_for_assets", {}, 600)
            command(behindPort, "show_flow", {"shown": False})
            command(behindPort, "set_view", {"view": "game"})
            command(behindPort, "play")
            time.sleep(self.arguments.play_settle)
            self.measure("S13", "4 tabs, one behind playing", port=shellPort)
            command(behindPort, "stop")
            self.wait_until_calm()
            self.measure("S13", "4 tabs, one behind with its project open", port=shellPort)
        switches = []
        if behindPid and frontHome:
            for index in range(self.arguments.switches):
                target = behindPid if index % 2 == 0 else frontHome
                startedAt = time.perf_counter()
                answer = command(shellPort, "select_tab", {"pid": target}, 30)
                switches.append((time.perf_counter() - startedAt) * 1000.0)
                if not answer.get("ok"):
                    self.notes.append("S13 switch: %s" % answer.get("message"))
                    break
                time.sleep(0.4)
            command(shellPort, "select_tab", {"pid": frontHome}, 30)
        elif not frontHome:
            self.notes.append("S13: no tab in front on Home to switch from")
        if switches:
            self.record("S13", "a switch, select_tab's round trip", {
                "median": round(statistics.median(switches), 3), "max": round(max(switches), 3),
                "count": len(switches),
                "line": "median %.1f ms, max %.1f ms over %d" % (statistics.median(switches), max(switches),
                                                                 len(switches))})
        for tabId in ([behindPid] if behindPid else []) + added:
            command(shellPort, "close_tab", {"pid": tabId, "force": True}, 60)
        time.sleep(2.0)

    def untouched(self, variant, seconds, setUp=None, tearDown=None, frontPid=None):
        if setUp:
            setUp()
        # Untouched by an agent too: an editor counts as working for five
        # seconds after an agent's last request, and draws every frame for
        # them (TabService::IsWorking, editor-performance.md M4 (2)), so the
        # processes are asked for (list_tabs) before the wait, not after it.
        processIds = self.window.processes()
        # Why each process drew its frames over the span, so a window that
        # does not sleep says what kept it awake.
        pacesBefore = self.window.frames_by_pace()
        time.sleep(max(self.arguments.settle, self.arguments.untouched_settle))
        sample = gpu_engine_sampler(processIds, seconds)
        outside = OutsideReading(processIds)
        time.sleep(seconds)
        result = outside.finish()
        result["gpu3dPercent"] = sample()
        pacesAfter = self.window.frames_by_pace()
        awake = []
        for processId, after in pacesAfter.items():
            before = pacesBefore.get(processId, {})
            drawn = {reason: count - before.get(reason, 0) for reason, count in after.items()
                     if count != before.get(reason, 0)}
            entry = result["processes"].get(str(processId))
            if entry is not None:
                entry["framesByPace"] = drawn
                if entry["cpuShareOfOneCore"] > UNTOUCHED_AWAKE_SHARE:
                    awake.append("%d %s" % (processId, json.dumps(drawn)))
        if tearDown:
            tearDown()
        result["line"] = "window %.2f %% of a core, gpu 3D %s %%, others %.2f cores" % (
            result["windowCpuShareOfOneCore"] * 100.0, result["gpu3dPercent"], result["othersCores"])
        if awake:
            result["line"] += "; awake, frames by pace: " + ", ".join(awake)
        self.record("S14", variant, result)

    def s14_untouched(self):
        seconds = self.arguments.untouched_seconds
        shellWindow = top_level_window_of(self.window.shellPid) if self.window.shellPid else None
        for where in ["Home", "a project's Scene view"]:
            if where == "Home":
                port = self.go_home()
            else:
                port = self.open_project(self.fixtures.objects(100))
                self.scene_view()
            self.untouched("%s, in front" % where, seconds)
            cover = {}

            def cover_window():
                frame = state(self.window.shellPort or port)["window"]["frame"]
                script = COVER_SCRIPT % {"shellWindow": shellWindow or 0, "x": frame[0] - 20, "y": frame[1] - 20,
                                         "width": frame[2] + 40, "height": frame[3] + 40}
                cover["process"] = subprocess.Popen([sys.executable, "-c", script])
                time.sleep(1.5)

            def uncover():
                cover["process"].kill()
                time.sleep(1.0)

            self.untouched("%s, behind another window" % where, seconds, cover_window, uncover)
            if shellWindow:
                self.untouched("%s, minimised" % where, seconds,
                               lambda: ctypes.windll.user32.ShowWindow(shellWindow, 6),
                               lambda: (ctypes.windll.user32.ShowWindow(shellWindow, 9), time.sleep(1.5)))
            else:
                self.notes.append("S14: the shell's window was not found; minimised not measured")
            added = {}

            def tab_in_front():
                data = require(command(port, "new_tab", {}, 120), "new_tab")
                added["pid"] = data.get("pid")
                self.wait_until_calm()

            def tab_closed():
                command(self.window.shellPort or port, "close_tab", {"pid": added.get("pid"), "force": True}, 60)
                time.sleep(2.0)

            self.untouched("%s, a tab behind another" % where, seconds, tab_in_front, tab_closed)
        self.go_home()

    def s15_soak(self):
        """Open, play, stop and Home over and over: each open is a tab's
        process that Home ends (D10), so what lives through the loop, and
        is sampled, is the shell's."""
        port = self.go_home()
        endAt = time.perf_counter() + self.arguments.soak_seconds
        startedAt = time.perf_counter()
        samples = []
        shellPid = state(port)["tabs"]["self"]
        while time.perf_counter() < endAt:
            tabPort = self.window.follow(command(port, "open_project", {"path": self.fixtures.objects(100)}, 300))
            command(tabPort, "play")
            time.sleep(1.0)
            command(tabPort, "stop")
            port = self.go_home()
            time.sleep(0.5)
            samples.append((time.perf_counter() - startedAt, process_private_bytes(shellPid)))
        megabytes = [value / 1048576.0 for seconds, value in samples if value]
        slope = None
        if len(samples) > 4:
            points = [(seconds / 60.0, value / 1048576.0) for seconds, value in samples[2:] if value]
            meanX = statistics.mean(x for x, y in points)
            meanY = statistics.mean(y for x, y in points)
            denominator = sum((x - meanX) ** 2 for x, y in points)
            slope = sum((x - meanX) * (y - meanY) for x, y in points) / denominator if denominator else None
        value = {"loops": len(samples), "firstMB": round(megabytes[0], 1), "lastMB": round(megabytes[-1], 1),
                 "maxMB": round(max(megabytes), 1), "mbPerMinuteAfterTwo": round(slope, 2) if slope is not None
                 else None, "samples": [[round(seconds, 1), round(value / 1048576.0, 1)] for seconds, value in samples
                                        if value]}
        value["line"] = "%d loops, %.0f MB to %.0f MB (max %.0f), %s MB a minute after the first two" % (
            value["loops"], value["firstMB"], value["lastMB"], value["maxMB"], value["mbPerMinuteAfterTwo"])
        self.record("S15", "open, play, stop, Home for %d s" % self.arguments.soak_seconds, value)

    def longest_frames_while(self, variant, action, seconds):
        holder = {}
        port = self.window.port

        def measure_meanwhile():
            holder["answer"] = command(port, "measure_frame", {"seconds": seconds}, seconds + 60)

        time.sleep(self.arguments.settle)
        measurer = threading.Thread(target=measure_meanwhile, daemon=True)
        measurer.start()
        time.sleep(0.5)
        startedAt = time.perf_counter()
        action()
        actionSeconds = time.perf_counter() - startedAt
        measurer.join(seconds + 90)
        answer = holder.get("answer") or {}
        if not answer.get("ok"):
            self.notes.append("S16 %s: %s" % (variant, answer.get("message")))
            return
        summary = summarize(answer["data"])
        summary["actionSeconds"] = round(actionSeconds, 3)
        longest = (summary.get("longestFrames") or [{}])[0].get("workMs", summary["workMs"]["max"])
        summary["line"] = "longest %.1f ms, p95 %.2f, %s, %s frame(s) of work over 50 ms, the action took %.2f s" % (
            longest, summary["workMs"]["p95"], json.dumps(summary["framesOver"]), summary.get("framesWorkOver50Ms"),
            actionSeconds)
        self.record("S16", variant, summary)

    def s16_hitches(self):
        # A build that compiles: the template's Game.cpp given a new comment
        # while its project is closed, then opened and its code trusted.
        port = self.go_home()
        gameSource = os.path.join(self.fixtures.objects(1000), "src", "Game.cpp")
        with open(gameSource, "a", encoding="utf-8", newline="\n") as handle:
            handle.write("\n// editor-performance S16 %s\n" % datetime.datetime.now().isoformat())
        opened = command(port, "open_project", {"path": self.fixtures.objects(1000)}, 600)
        port = self.window.follow(opened)
        if (opened.get("data") or {}).get("trustPending") or self.trust_pending(port):
            self.scene_view()
            self.longest_frames_while("while a build runs (1000 objects)",
                                      lambda: command(port, "trust_code", {}, 600), self.arguments.hitch_seconds)
        else:
            self.notes.append("S16: the edited code was not asked about: %s" % opened.get("message"))
        if self.fixtures.sands:
            # Opened once first, so its module is built and the window holds
            # the open a user meets every day: the game loading and its
            # assets arriving, not half a minute of compiling.
            self.open_project(self.fixtures.sands)
            self.go_home()
            time.sleep(1.0)
            self.longest_frames_while("while Desert Sweepers opens and its assets arrive",
                                      lambda: self.open_project(self.fixtures.sands), self.arguments.hitch_seconds)

    # --- Order ---

    def use_size(self, width, height):
        pixels = self.window.size(width, height)
        self.sizeLabel = "%dx%d" % (width, height)
        if pixels != [width, height]:
            self.sizeLabel += " (got %dx%d)" % (pixels[0], pixels[1])

    def run(self, fixtures):
        self.fixtures = fixtures
        self.sizes = [tuple(int(part) for part in size.split("x")) for size in self.arguments.sizes.split(",")]
        wanted = set(self.arguments.scenarios.split(",")) if self.arguments.scenarios else set(ALL_SCENARIOS)
        steps = [("S1", self.s1_home_list)]
        sized = [("S2", self.s2_map), ("S3", self.s3_to_s5_objects), ("S6", self.s6_game_view),
                 ("S8", self.s8_modelling), ("S9", self.s9_popups)]
        later = [("S10", self.s10_hands), ("S11", self.s11_edits), ("S16", self.s16_hitches),
                 ("S13", self.s13_tabs), ("S14", self.s14_untouched), ("S15", self.s15_soak),
                 ("S12", self.s12_durations)]
        self.window.shut()
        self.window.open()
        self.require_awake_display()
        if "S1" in wanted:
            print("S1: Home with %s projects listed" % HOME_LIST_LENGTHS, flush=True)
            self.s1_home_list()
        self.window.shut()
        write_project_list(self.window.directory, fixtures.scenario_projects())
        self.window.open()
        self.display = state(self.window.port).get("display", {}).get("screen")
        for width, height in self.sizes:
            self.use_size(width, height)
            for name, step in sized:
                if name in wanted or (name == "S3" and wanted & {"S3", "S4", "S5"}):
                    print("%s at %s" % (name, self.sizeLabel), flush=True)
                    self.guarded(name, step)
        self.sizeLabel = None
        width, height = self.sizes[0]
        self.window.size(width, height)
        for name, step in later:
            if name in wanted:
                print(name, flush=True)
                self.guarded(name, step)

    def require_awake_display(self):
        """Stops the run while the display is off or asleep: Windows then draws a
        window a few times a second on a stand-in screen, and every number of
        the run would be of that (editor-performance.md M5)."""
        answer = command(self.window.port, "measure_frame", {"seconds": 1.0}, 60)
        interval = ((answer.get("data") or {}).get("intervalMs") or {}).get("median")
        if interval is None or interval > AWAKE_INTERVAL_MS:
            raise DisplayAsleep("the window drew a frame every %s ms: the display is off or asleep, and nothing "
                                "measured now would be the editor's" % (round(interval, 1) if interval else "?"))

    def guarded(self, name, step):
        try:
            step()
        except Exception as failure:
            self.notes.append("%s stopped: %s" % (name, failure))
            print("  %s stopped: %s" % (name, failure), flush=True)
            try:
                release_input(self.window.port)
                command(self.window.port, "stop")
                self.go_home()
            except Exception:
                pass


def machine_idle_reading(seconds=5.0):
    """The cores and the share of the GPU's 3D engine the machine keeps busy
    with no window of this run open."""
    reading = OutsideReading([])
    gpuReading = GpuThreeDReading([])
    time.sleep(seconds)
    return reading.finish()["othersCores"], gpuReading.finish()["othersGpu3dPercent"]


def git_output(*arguments):
    try:
        return subprocess.run(["git", "-C", REPOSITORY_ROOT] + list(arguments), capture_output=True, text=True,
                              timeout=30).stdout.strip()
    except OSError:
        return ""


def command_measure(arguments):
    if os.name != "nt":
        print("editor-performance.py runs on Windows only (the plan's D3).")
        return 1
    build = "debug" if arguments.debug else "optimized"
    name = arguments.window or ("perf-" + build)
    window = Window(name, arguments.debug)
    os.makedirs(window.directory, exist_ok=True)
    fixtures = Fixtures(window.directory, os.path.abspath(arguments.sands) if arguments.sands else None)
    window.close()
    if arguments.remake_fixtures or not os.path.isdir(fixtures.objects(OBJECT_COUNTS[-1])):
        fixtures.make()
    else:
        fixtures.rewrite_scenes()
    with open(os.path.join(SOURCE_DIRECTORY, "version.txt"), encoding="utf-8") as handle:
        version = handle.readline().strip()
    startedAt = datetime.datetime.now()
    run = Run(arguments, window)
    record = {"build": build, "version": version, "commit": git_output("rev-parse", "HEAD"),
              "branch": git_output("rev-parse", "--abbrev-ref", "HEAD"),
              "dirty": bool(git_output("status", "--porcelain", "--untracked-files=no")),
              "started": startedAt.isoformat(timespec="seconds"), "window": name,
              "arguments": vars(arguments), "editorsBefore": other_editors()}
    run.idleCores, record["machineIdleGpu3dPercent"] = machine_idle_reading()
    record["machineIdleCores"] = run.idleCores
    print("Measuring the %s editor (build %s, %s) in the window \"%s\"" % (build, version, record["commit"][:8], name),
          flush=True)
    displayAsleep = None
    try:
        run.run(fixtures)
    except DisplayAsleep as failure:
        displayAsleep = str(failure)
        run.notes.append("stopped: " + displayAsleep)
    finally:
        record["display"] = getattr(run, "display", None)
        record["editorsAfter"] = other_editors()
        record["finished"] = datetime.datetime.now().isoformat(timespec="seconds")
        record["notes"] = run.notes
        record["results"] = run.results
        record["staleEndpointsSwept"] = window.staleEndpoints
        if not arguments.keep_open:
            window.close()
        os.makedirs(RUNS_DIRECTORY, exist_ok=True)
        output = arguments.output or os.path.join(RUNS_DIRECTORY, "%s-%s-%s.json" % (
            startedAt.strftime("%Y-%m-%d_%H-%M-%S"), build, version))
        with open(output, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(record, handle, indent=1)
        print("Wrote " + output)
        for note in run.notes:
            print("NOTE " + note)
    return 2 if displayAsleep else 0


# --- compare ------------------------------------------------------------------

# Labels whose medians are shown but not held to the margin: the process's CPU
# a frame, read from outside, counts every thread of it, the GL driver's among
# them, and wandered by up to 2x between two runs a few minutes apart that
# agreed within 4 % on every work median (editor-performance.md M2).
NOISY_LABELS = {"cpu ms/frame"}


def headline(value):
    """The numbers a row compares: (label, number) pairs from one result."""
    if not isinstance(value, dict) or value.get("failed"):
        return []
    pairs = []
    if "workMs" in value:
        pairs.append(("work median ms", value["workMs"].get("median")))
        pairs.append(("work p95 ms", value["workMs"].get("p95")))
        pairs.append(("cpu ms/frame", (value.get("process") or {}).get("cpuMsPerFrame")))
        pairs.append(("gpu frame ms", (value.get("gpu") or {}).get("frameMs")))
        pairs.append(("draw calls", (value.get("glCalls") or {}).get("drawCalls")))
    if "windowCpuShareOfOneCore" in value:
        pairs.append(("% of a core", value["windowCpuShareOfOneCore"] * 100.0))
        pairs.append(("gpu 3D %", value.get("gpu3dPercent")))
    for key in ["edit", "undo", "redo"]:
        if key in value:
            pairs.append((key + " ms", value[key].get("median")))
    if "saveMs" in value and value["saveMs"]:
        pairs.append(("save ms", value["saveMs"].get("median")))
    for key in ["launchSeconds", "firstFrameMs", "openToLoadedMs", "openToFirstPictureMs", "openToAssetsMs", "buildSeconds",
                "playMs", "stopMs", "goHomeMs", "quitSeconds"]:
        if isinstance(value.get(key), dict):
            pairs.append((key, value[key].get("median")))
    if "median" in value and "count" in value:
        pairs.append(("ms", value["median"]))
    if "mbPerMinuteAfterTwo" in value:
        pairs.append(("MB/min", value["mbPerMinuteAfterTwo"]))
        pairs.append(("last MB", value["lastMB"]))
    return pairs


def command_compare(arguments):
    with open(arguments.first, encoding="utf-8") as handle:
        first = json.load(handle)
    with open(arguments.second, encoding="utf-8") as handle:
        second = json.load(handle)
    for letter, run in [("A", first), ("B", second)]:
        print("%s: %s build %s %s %s, the machine idle at %s cores and %s %% of the GPU's 3D engine" % (
            letter, run["build"], run["version"], run["commit"][:8], run["started"], run.get("machineIdleCores"),
            run.get("machineIdleGpu3dPercent")))
    apart = 0
    compared = 0
    for scenario in sorted(set(first["results"]) | set(second["results"]), key=lambda name: int(name[1:])):
        firstVariants = first["results"].get(scenario, {})
        secondVariants = second["results"].get(scenario, {})
        for variant in list(firstVariants) + [name for name in secondVariants if name not in firstVariants]:
            firstValue = firstVariants.get(variant)
            secondValue = secondVariants.get(variant)
            print("%s %s" % (scenario, variant))
            firstPairs = dict(headline(firstValue))
            secondPairs = dict(headline(secondValue))
            marks = (firstValue or {}).get("marks", []) + (secondValue or {}).get("marks", []) \
                if isinstance(firstValue, dict) and isinstance(secondValue, dict) else []
            for label in list(firstPairs) + [name for name in secondPairs if name not in firstPairs]:
                a = firstPairs.get(label)
                b = secondPairs.get(label)
                if not isinstance(a, (int, float)) or not isinstance(b, (int, float)):
                    print("    %-22s %12s %12s" % (label, a, b))
                    continue
                difference = b - a
                percent = (difference / a * 100.0) if a else 0.0
                isMedian = "p95" not in label and "max" not in label
                isNoisy = label in NOISY_LABELS
                isApart = isMedian and not isNoisy and abs(percent) > arguments.margin and                     abs(difference) > arguments.floor
                compared += 1 if isMedian and not isNoisy else 0
                apart += 1 if isApart else 0
                print("    %-22s %12.3f %12.3f %+8.1f %%%s" % (label, a, b, percent,
                                                              "  APART" if isApart else
                                                              ("  (noisy)" if isNoisy else "")))
            if marks:
                print("    marks: " + ", ".join(sorted(set(marks))))
    print("%d of %d medians differ by more than %.1f %% (and %.2f)" % (apart, compared, arguments.margin,
                                                                        arguments.floor))
    return 0


# --- check ----------------------------------------------------------------------

# What a check measures, and how: the editor's main states at one size, each
# measured in launches of its own window, the best launch kept. A launch's
# numbers move together and stay put for its life (M3, "Repeatability"):
# a whole launch reads slow or not, so the lowest of a few launches is the
# editor's and the rest are the launch's.
CHECK_SCENARIOS = "S2,S3,S6,S14"
CHECK_SIZE = "1920x1080"
# The rows a check holds, and what counts as worse in each: more than this
# share of the baseline's value and more than this much in the row's unit.
CHECK_MOST_SHARE_OF_A_CORE = 2.0
CHECK_ROWS = {
    "work median ms": (0.25, 0.25),
    # Held to D8's target instead (CHECK_MOST_SHARE_OF_A_CORE): 20 seconds of
    # an idle window read in 15.6 ms ticks, and a busy machine wakes it.
    "draw calls": (0.10, 2.0),
    "edit ms": (0.25, 2.0),
    "save ms": (0.25, 2.0),
}


def main_checkout():
    """The repository's main checkout (its common git directory's folder),
    this one when that cannot be read."""
    common = git_output("rev-parse", "--path-format=absolute", "--git-common-dir")
    return os.path.dirname(os.path.normpath(common)) if common else REPOSITORY_ROOT


def baseline_path(build):
    """The kept baseline of this machine and build: numbers are a machine's.
    Kept in the main checkout's workspace, which every worktree's check
    reads: a worktree's own goes with it when it is removed, and the next
    branch's check would find none and compare nothing."""
    machine = re.sub(r"[^A-Za-z0-9_-]", "_", os.environ.get("COMPUTERNAME") or "machine")
    return os.path.join(main_checkout(), "ghost-engine-workspace", "editor-performance",
                        "baseline-%s-%s.json" % (machine, build))


def stopped_scenarios(run):
    """The notes of a run's scenarios that stopped before they measured
    (Run.guarded): a check that holds one has not measured the editor."""
    return [note for note in run.get("notes") or [] if re.match(r"S\d+ stopped: ", note)]


def primary(value):
    """The one number a result is ranked by between launches."""
    for label, number in headline(value):
        if label in ("work median ms", "% of a core", "ms", "edit ms") and isinstance(number, (int, float)):
            return number
    return None


def best_of(runs):
    """One run of several launches: each result the launch's that read lowest,
    and every launch's number beside it."""
    best = dict(runs[0])
    best["launches"] = [{"started": run["started"], "notes": run.get("notes")} for run in runs]
    best["results"] = {}
    for run in runs:
        for scenario, variants in run["results"].items():
            for variant, value in variants.items():
                kept = best["results"].setdefault(scenario, {}).get(variant)
                number = primary(value)
                if number is None:
                    if kept is None:
                        best["results"][scenario][variant] = value
                    continue
                keptNumber = primary(kept) if kept is not None else None
                readings = (kept or {}).get("launchReadings", []) + [number]
                if keptNumber is None or number < keptNumber:
                    kept = dict(value)
                kept["launchReadings"] = readings
                best["results"][scenario][variant] = kept
    return best


def check_rows(baseline, current):
    """The rows CHECK_ROWS holds, each (scenario, variant, label, before, after, isWorse)."""
    def plain(variant):
        # A size the desktop did not give is said in the name ("(got 1428x702)").
        return re.sub(r" \(got [^)]*\)", "", variant)

    rows = []
    for scenario, variants in sorted(current["results"].items(), key=lambda item: int(item[0][1:])):
        kept = {plain(name): value for name, value in baseline["results"].get(scenario, {}).items()}
        for variant, value in variants.items():
            before = dict(headline(kept.get(plain(variant))))
            for label, after in headline(value):
                if label == "% of a core" and isinstance(after, (int, float)):
                    rows.append((scenario, variant, label, before.get(label), after,
                                 after > CHECK_MOST_SHARE_OF_A_CORE))
                    continue
                if label not in CHECK_ROWS or not isinstance(after, (int, float)):
                    continue
                old = before.get(label)
                if not isinstance(old, (int, float)):
                    rows.append((scenario, variant, label, None, after, False))
                    continue
                share, floor = CHECK_ROWS[label]
                isWorse = after - old > max(share * old, floor)
                rows.append((scenario, variant, label, old, after, isWorse))
    return rows


def command_check(arguments, measureParser):
    """The guard (editor-performance.md M5): the check's scenarios in a few
    launches, the best of each against this machine's kept baseline; exit 1
    when one is worse past its margin, 2 when the display was asleep."""
    build = "debug" if arguments.debug else "optimized"
    startedAt = datetime.datetime.now()
    stamp = startedAt.strftime("%Y-%m-%d_%H-%M-%S")
    keptPath = arguments.baseline or baseline_path(build)
    if not arguments.sands and not arguments.keep and os.path.isfile(keptPath):
        # The Sands checkout the baseline was measured with, so a check run
        # without one (merge_all.py --verify's) measures the same rows.
        with open(keptPath, encoding="utf-8") as handle:
            keptSands = ((json.load(handle).get("arguments") or {}).get("sands"))
        if keptSands and os.path.isdir(keptSands):
            arguments.sands = keptSands
    runs = []
    for launch in range(arguments.launches):
        output = os.path.join(RUNS_DIRECTORY, "checks", "%s-%s-launch%d.json" % (stamp, build, launch + 1))
        measureArguments = ["--scenarios", arguments.scenarios, "--sizes", arguments.size, "--output", output,
                            "--untouched-seconds", str(arguments.untouched_seconds),
                            "--rounds", str(arguments.rounds), "--seconds", str(arguments.seconds),
                            "--free-warmup", str(arguments.free_warmup)]
        if arguments.debug:
            measureArguments.append("--debug")
        if arguments.sands:
            measureArguments += ["--sands", arguments.sands]
        if arguments.window:
            measureArguments += ["--window", arguments.window]
        print("Launch %d of %d" % (launch + 1, arguments.launches), flush=True)
        os.makedirs(os.path.dirname(output), exist_ok=True)
        answer = command_measure(measureParser.parse_args(measureArguments))
        if answer == 2:
            print("The display is off or asleep: nothing was checked. Wake it and check again.")
            return 2
        with open(output, encoding="utf-8") as handle:
            runs.append(json.load(handle))
        stopped = stopped_scenarios(runs[-1])
        if stopped:
            # Nothing kept, nothing compared: a scenario that stopped measured
            # nothing, and a check that went on would pass on the rest.
            for note in stopped:
                print("STOPPED " + note)
            print("A scenario stopped before it measured (launch %d, %s): nothing was checked." % (launch + 1,
                                                                                                  output))
            return 1
    current = best_of(runs)
    current["check"] = {"launches": arguments.launches, "scenarios": arguments.scenarios, "size": arguments.size}
    output = os.path.join(RUNS_DIRECTORY, "%s-%s-%s-check.json" % (stamp, build, current["version"]))
    with open(output, "w", encoding="utf-8", newline="\n") as handle:
        json.dump(current, handle, indent=1)
    print("Wrote " + output)
    if arguments.keep or not os.path.isfile(keptPath):
        if os.path.isfile(keptPath):
            # --keep over a baseline: say which one it replaced, not that there was none.
            with open(keptPath, encoding="utf-8") as handle:
                replaced = json.load(handle)
            why = "--keep replaced the baseline of build %s, %s, %s" % (
                replaced.get("version"), (replaced.get("commit") or "")[:8], replaced.get("started"))
        else:
            why = "there was no baseline before it"
        os.makedirs(os.path.dirname(keptPath), exist_ok=True)
        shutil.copyfile(output, keptPath)
        print("Kept as the baseline: %s (build %s, %s). Nothing was compared: %s." % (
            keptPath, current["version"], current["commit"][:8], why))
        return 0
    with open(keptPath, encoding="utf-8") as handle:
        baseline = json.load(handle)
    print("Against the baseline %s: build %s, %s, %s" % (keptPath, baseline["version"], baseline["commit"][:8],
                                                         baseline["started"]))
    worse = 0
    for scenario, variant, label, before, after, isWorse in check_rows(baseline, current):
        worse += 1 if isWorse else 0
        readings = (current["results"][scenario][variant].get("launchReadings") or []) \
            if label in ("work median ms", "% of a core") else []
        print("  %-4s %-44s %-16s %10s %10.3f%s   %s" % (
            scenario, variant[:44], label, "%.3f" % before if before is not None else "new", after,
            "  WORSE" if isWorse else "",
            ("launches " + ", ".join("%.3f" % reading for reading in readings)) if readings else ""))
    # A row the baseline holds that this check did not measure is not passed.
    def plain(variant):
        return re.sub(r" \(got [^)]*\)", "", variant)

    for scenario, variants in baseline["results"].items():
        measured = {plain(name): value for name, value in current["results"].get(scenario, {}).items()}
        for variant in variants:
            if headline(measured.get(plain(variant))) or not headline(variants[variant]):
                continue
            if variant.startswith("Desert Sweepers") and not arguments.sands:
                # The Sands checkout the baseline was measured with is gone.
                print("NOTE %s %s: not measured, no Sands checkout (--sands)" % (scenario, variant))
                continue
            worse += 1
            print("  %-4s %-44s not measured  MISSING" % (scenario, variant[:44]))
    for note in current.get("notes") or []:
        print("NOTE " + note)
    if worse:
        print("%d row(s) worse than the baseline past their margins, or not measured." % worse)
        return 1
    print("Nothing worse than the baseline past its margin.")
    return 0


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
    parser = argparse.ArgumentParser(prog="editor-performance.py", description=__doc__.split("\n\n")[0])
    commands = parser.add_subparsers(dest="command")
    measure = commands.add_parser("measure", help="run the scenarios in a window of its own")
    measure.add_argument("--debug", action="store_true", help="the newest Debug build (dev.py build --debug) "
                         "instead of the development one, optimised")
    measure.add_argument("--window", help="the window's name (default perf-debug or perf-optimized)")
    measure.add_argument("--sands", help="Desert Sweepers: a checkout of Sands at master (S6, S8, S16)")
    measure.add_argument("--scenarios", help="which, e.g. S1,S3,S12 (default all; S3 also runs S4 and S5)")
    measure.add_argument("--sizes", default="1920x1080,3840x2160", help="the tab's pixels for S1 to S9")
    measure.add_argument("--seconds", type=float, default=3.0, help="measure_frame's window a round")
    measure.add_argument("--rounds", type=int, default=3, help="rounds a measurement, the median kept")
    measure.add_argument("--settle", type=float, default=1.5, help="seconds before a measurement")
    measure.add_argument("--free-warmup", type=float, default=0.0,
                         help="seconds drawn without the display's wait before each round, which turns NVIDIA's "
                              "GL worker thread off (M5); 0, none")
    measure.add_argument("--busy-cores", type=float, default=1.0,
                         help="the machine's other CPU use, in cores over what it was before the window opened, "
                              "past which a measurement is marked busy")
    measure.add_argument("--busy-gpu", type=float, default=10.0,
                         help="other processes' share of the GPU's 3D engine, in percent, past which a "
                              "measurement is marked as sharing the GPU")
    measure.add_argument("--play-settle", type=float, default=3.0, help="seconds after play before a measurement")
    measure.add_argument("--edits", type=int, default=100, help="S11's edits, undos and redos each")
    measure.add_argument("--edit-seconds", type=float, default=20.0, help="S11's frame window")
    measure.add_argument("--repeats", type=int, default=5, help="S12's launches")
    measure.add_argument("--switches", type=int, default=10, help="S13's tab switches")
    measure.add_argument("--untouched-seconds", type=float, default=60.0, help="S14's span a state")
    measure.add_argument("--untouched-settle", type=float, default=7.0,
                         help="seconds S14 waits after its last request before it measures: past the five an "
                              "editor counts as working after an agent's request")
    measure.add_argument("--soak-seconds", type=float, default=600.0, help="S15's span")
    measure.add_argument("--hitch-seconds", type=float, default=10.0, help="S16's frame window")
    measure.add_argument("--remake-fixtures", action="store_true", help="write the generated projects again")
    measure.add_argument("--keep-open", action="store_true", help="leave the window open at the end")
    measure.add_argument("--output", help="the run's JSON (default ghost-engine-workspace/editor-performance/)")
    compare = commands.add_parser("compare", help="two runs side by side")
    compare.add_argument("first")
    compare.add_argument("second")
    compare.add_argument("--margin", type=float, default=5.0, help="percent apart that counts")
    compare.add_argument("--floor", type=float, default=0.05, help="and never less than this, in the row's unit")
    check = commands.add_parser("check", help="the guard: the editor's main states against this machine's "
                                "kept baseline")
    check.add_argument("--debug", action="store_true", help="check the Debug build")
    check.add_argument("--window", help="the window's name")
    check.add_argument("--sands", help="Desert Sweepers for S6 (a checkout of Sands at master)")
    check.add_argument("--scenarios", default=CHECK_SCENARIOS, help="which (default %s)" % CHECK_SCENARIOS)
    check.add_argument("--size", default=CHECK_SIZE, help="the tab's pixels")
    check.add_argument("--launches", type=int, default=3, help="launches, the best of each result kept")
    check.add_argument("--untouched-seconds", type=float, default=20.0, help="S14's span a state")
    check.add_argument("--rounds", type=int, default=1,
                       help="rounds a measurement: a launch's rounds agree, its launches do not")
    check.add_argument("--seconds", type=float, default=3.0, help="measure_frame's window a round")
    check.add_argument("--free-warmup", type=float, default=2.0,
                       help="seconds drawn without the display's wait before each round (M5)")
    check.add_argument("--baseline", help="the baseline (default this machine's, kept in "
                       "ghost-engine-workspace/editor-performance/)")
    check.add_argument("--keep", action="store_true", help="keep this check as the baseline")
    arguments = parser.parse_args()
    if arguments.command == "measure":
        return command_measure(arguments)
    if arguments.command == "check":
        return command_check(arguments, measure)
    if arguments.command == "compare":
        return command_compare(arguments)
    parser.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main())
