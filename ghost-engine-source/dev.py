#!/usr/bin/env python3
"""The Windows development loop for Ghost Engine (windows-port.md D9).

On macOS the loop is the bash scripts beside this file (export-debug.sh,
run-debug.sh, screenshot-debug.sh); they are not replaced. On Windows it is
this one tool, Python 3.8+ and the standard library only:

    python ghost-engine-source/dev.py doctor                 check the toolchain and the checkout
    python ghost-engine-source/dev.py build [--reconfigure]  export-debug.sh: configure if needed, build
    python ghost-engine-source/dev.py run                    run-debug.sh: open the newest Debug build
    python ghost-engine-source/dev.py stop                   close this checkout's running editor
    python ghost-engine-source/dev.py open [name] [--project <dir>]  another editor window beside it
    python ghost-engine-source/dev.py close [name]           close that window
    python ghost-engine-source/dev.py screenshot [out.png]   screenshot-debug.sh (--overlay: as the window shows it;
                                                             --game: the Game view's picture alone)
    python ghost-engine-source/dev.py command <name> [args]  command-debug.sh (--list, --state)

`build` and `run` stop this checkout's editor first (and only this checkout's,
found by its folder in its own ghost-engine-workspace/export): on
Windows a running editor's files cannot be overwritten or deleted, which the
build's copy into its folder and the rename after it would both have to do.
The windows `open` opened are not among them: each runs a copy of its own.

`open` is for a session whose checkout's editor someone else is driving, a
branch's or a worktree's work above all: the window runs a COPY of the
checkout's newest build, made in its own folder,
ghost-engine-workspace/editors/<name>/editor/ (the user's rule, 2026-12-06:
work on a branch or in a worktree never runs the master editor's program, so
a build of the master editor never closes it), with a data folder of its own,
ghost-engine-workspace/editors/<name>/ (its log, project list, module cache,
trust and Play's saves), and an agent port of its own from 9100, kept there.
`close` deletes the copy once its window has gone.

`doctor` records every toolchain fact the port rests on and exits 0 only when
each holds: the Visual Studio installation vswhere names (or GHOST_VC_INSTALL_DIR),
cl.exe of the toolset that installation defaults to, for this machine's own
architecture, and the banner a bare cl prints with the exit code it was observed
to give (the banner is localized and is never parsed: the version is the
VC\\Tools\\MSVC\\<ver> directory's), the Windows SDK root and version validated
by four files, cmake and ninja from the installation's own CMake component
(they are not on PATH), the System32 curl.exe and its TLS backend, the `python`
that PATH and the vendored-files hook resolve to, LongPathsEnabled, this
checkout's git settings and line endings, the hook refusing a vendored path,
and a two-file Ninja sample (an exe linking a DLL that exports one function)
built with the engine's MSVC flags and the debug DLL runtime.

A developer script may use a shell; the editor never does (CLAUDE.md, Process):
the compiler environment is captured by running VsDevCmd.bat through cmd.exe.
"""

import argparse
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import verified_trees  # noqa: E402 (beside this file)

REPOSITORY_ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

# The hook command .claude/settings.json runs. Anchored on CLAUDE_PROJECT_DIR:
# Claude Code runs a hook in the session's current directory, which a `cd` moves.
HOOK_COMMAND = 'python "$CLAUDE_PROJECT_DIR/.claude/hooks/guard-vendored.py"'
HOOK_SCRIPT = os.path.join(".claude", "hooks", "guard-vendored.py")

VC_TOOLS_COMPONENT = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
# cl.exe needs these beside itself: the front and back ends, the PDB writer, the linker.
CL_NEIGHBOURS = ("c1xx.dll", "c2.dll", "mspdbcore.dll", "link.exe")
# cl and link read these from the environment and add their contents to every command line.
COMPILER_ENVIRONMENT_VARIABLES = ("CL", "_CL_", "LINK", "_LINK_", "LIB")
MINIMUM_CMAKE = (3, 17)
MINIMUM_PYTHON = (3, 8)
SUBPROCESS_TIMEOUT_SECONDS = 600

SAMPLE_CMAKELISTS = """cmake_minimum_required(VERSION 3.17)
project(GhostDoctorSample CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/permissive-;/EHsc;/Zc:__cplusplus>")

add_library(hello SHARED hello.cpp)
add_executable(sample main.cpp)
target_link_libraries(sample PRIVATE hello)
"""

SAMPLE_LIBRARY = """extern "C" __declspec(dllexport) int HelloExport(int value)
{
    return value + 1;
}
"""

SAMPLE_PROGRAM = """#include <cstdio>

extern "C" __declspec(dllimport) int HelloExport(int value);

int main()
{
    const int result = HelloExport(41);
    std::printf("HelloExport(41) = %d\\n", result);
    if (result != 42)
    {
        return 1;
    }
    return 0;
}
"""


class Doctor:
    """Runs the checks in order, prints each as it goes, and remembers which failed."""

    def __init__(self, scratchDirectory, keepScratch):
        self.scratchDirectory = scratchDirectory
        self.keepScratch = keepScratch
        self.problems = []
        self.warnings = []
        self.installationPath = None
        self.toolsetVersion = None
        self.toolsetBinDirectory = None
        self.clPath = None
        self.cmakePath = None
        self.ninjaPath = None

    # Output -------------------------------------------------------------

    def section(self, name):
        print("")
        print("== " + name)

    def fact(self, label, value):
        print("  " + label + ": " + value)

    def verbatim(self, label, text):
        print("  " + label + ":")
        lines = text.splitlines() or ["(empty)"]
        for line in lines:
            print("    | " + line)

    def problem(self, message):
        self.problems.append(message)
        print("  PROBLEM: " + message)

    def warning(self, message):
        self.warnings.append(message)
        print("  warning: " + message)

    # Checks -------------------------------------------------------------

    def check_python(self):
        self.section("python")
        self.fact("running", sys.executable + " (" + platform.python_implementation() + " "
                  + platform.python_version() + ")")
        if platform.python_implementation() != "CPython" or sys.version_info[:2] < MINIMUM_PYTHON:
            self.problem("dev.py needs CPython %d.%d or newer" % MINIMUM_PYTHON)
        # The hook and every documented command start `python` through PATH, which on a
        # fresh Windows is the Microsoft Store's alias stub: it runs no code and exits 9009.
        pathPython = shutil.which("python")
        if pathPython is None:
            self.problem("no `python` on PATH; the vendored-files hook could not run")
            return
        self.fact("`python` on PATH", pathPython)
        probe = run_captured([pathPython, "-I", "-c",
                              "import platform, sys; print(platform.python_implementation()); "
                              "print('%d.%d.%d' % sys.version_info[:3]); print(sys.executable)"])
        if probe is None or probe.returncode != 0:
            exitText = "did not start" if probe is None else "exited %d" % probe.returncode
            self.problem("`python` on PATH " + exitText
                         + " (the Microsoft Store alias stub exits 9009); install CPython and turn off "
                         + "the python.exe and python3.exe app execution aliases")
            return
        implementation, version, executable = (probe.stdout.splitlines() + ["", "", ""])[:3]
        self.fact("`python` runs", executable + " (" + implementation + " " + version + ")")
        versionNumbers = tuple(int(part) for part in version.split(".")[:2] if part.isdigit())
        if implementation != "CPython" or versionNumbers < MINIMUM_PYTHON:
            self.problem("`python` on PATH is not CPython %d.%d or newer" % MINIMUM_PYTHON)

    def check_environment(self):
        self.section("compiler environment variables")
        found = [name for name in COMPILER_ENVIRONMENT_VARIABLES if os.environ.get(name)]
        if not found:
            self.fact("none set", ", ".join(COMPILER_ENVIRONMENT_VARIABLES))
            return
        for name in found:
            self.warning(name + " is set (" + os.environ[name] + "); cl and link add it to every "
                         + "command line, so builds here may differ from the editor's")

    def check_visual_studio(self):
        self.section("Visual Studio Build Tools")
        if not os.environ.get("GHOST_VC_INSTALL_DIR"):
            self.fact("vswhere", vswhere_path())
        installationPath, source = visual_studio_installation()
        if installationPath is None:
            self.problem(source)
            return
        self.installationPath = installationPath
        label = "installationPath" if source == "vswhere" else "installationPath (" + source + ")"
        self.fact(label, self.installationPath)

        self.toolsetVersion, binDirectory, reason = default_toolset(self.installationPath)
        if self.toolsetVersion is None:
            self.problem(reason)
            return
        self.fact("toolset version (VC\\Tools\\MSVC\\<ver>)", self.toolsetVersion)
        self.toolsetBinDirectory = binDirectory
        architecture = machine_architecture()
        self.clPath = os.path.join(self.toolsetBinDirectory, "cl.exe")
        self.fact("cl.exe (Host" + architecture + "\\" + architecture + ")", self.clPath)
        missing = [name for name in ("cl.exe",) + CL_NEIGHBOURS
                   if not os.path.isfile(os.path.join(self.toolsetBinDirectory, name))]
        if missing:
            self.problem("missing beside cl.exe: " + ", ".join(missing))
            self.clPath = None
            return
        self.fact("beside it", ", ".join(CL_NEIGHBOURS))

    def check_cl_banner(self):
        self.section("cl.exe banner")
        if self.clPath is None:
            self.problem("skipped: no cl.exe")
            return
        # The environment the editor gives its compiler (D1): PATH is the VC bin
        # directory only, diagnostics in English, INCLUDE and LIB cleared.
        editorEnvironment = dict(os.environ)
        editorEnvironment["PATH"] = self.toolsetBinDirectory
        editorEnvironment["VSLANG"] = "1033"
        editorEnvironment.pop("INCLUDE", None)
        editorEnvironment.pop("LIB", None)
        bare = run_captured([self.clPath], environment=editorEnvironment, decode=False)
        if bare is None:
            self.problem("cl.exe did not start")
            return
        self.fact("environment", "PATH=<cl's directory>, VSLANG=1033, INCLUDE and LIB unset")
        self.verbatim("stderr (banner)", decode_console(bare.stderr))
        self.verbatim("stdout", decode_console(bare.stdout))
        self.fact("exit code of a bare cl", str(bare.returncode))
        if bare.returncode < 0 or bare.returncode >= 0xC0000000:
            self.problem("cl.exe did not exit on its own (exit code %d)" % bare.returncode)

        # VSLANG=1033 asks for English, which cl can give only when the Build Tools
        # carry the en-US language pack (Q9). The diagnostics' "error Cnnnn" and
        # "warning Dnnnn" stay English either way; their messages do not.
        english = "Microsoft (R) C/C++ Optimizing Compiler" in decode_console(bare.stderr)
        self.fact("banner language with VSLANG=1033", "English" if english else "localized")
        if not english:
            self.warning("cl ignores VSLANG=1033: the en-US language pack is not installed, so diagnostic "
                         + "messages are localized (add it with the Visual Studio Installer: Modify, "
                         + "Language packs, English)")
        userEnvironment = dict(os.environ)
        userEnvironment["PATH"] = self.toolsetBinDirectory + os.pathsep + os.environ.get("PATH", "")
        userBanner = run_captured([self.clPath], environment=userEnvironment, decode=False)
        if userBanner is not None:
            if userBanner.stderr == bare.stderr:
                self.fact("banner without VSLANG=1033", "identical")
            else:
                self.verbatim("banner without VSLANG=1033", decode_console(userBanner.stderr))

    def check_windows_sdk(self):
        self.section("Windows SDK")
        candidates = windows_sdk_roots()
        if not candidates:
            self.problem("the registry names no Windows Kits root")
            return
        for source, root in candidates:
            version, reason = validated_sdk_version(root)
            if version is None:
                self.fact("rejected " + source, root + " (" + reason + ")")
                continue
            self.fact("root (" + source + ")", root)
            self.fact("version", version)
            for relativePath in sdk_validation_files(version):
                self.fact("found", os.path.join(root, relativePath))
            return
        self.problem("no Windows Kits root holds windows.h, stdio.h, kernel32.lib and ucrt.lib "
                     + "for one version; install Microsoft.VisualStudio.Component.Windows11SDK.26100")

    def check_cmake_and_ninja(self):
        self.section("cmake and ninja")
        if self.installationPath is None:
            self.problem("skipped: no Visual Studio installation")
            return
        cmakePath, ninjaPath = cmake_component(self.installationPath)
        missing = [path for path in (cmakePath, ninjaPath) if not os.path.isfile(path)]
        if missing:
            for path in missing:
                self.problem("missing " + path + " (Microsoft.VisualStudio.Component.VC.CMake.Project)")
            return

        cmakeAnswer = run_captured([cmakePath, "--version"])
        cmakeLine = first_line(cmakeAnswer)
        match = re.search(r"version (\d+)\.(\d+)", cmakeLine)
        self.fact("cmake", cmakePath)
        self.fact("cmake --version", cmakeLine or "(no answer)")
        if match is None or (int(match.group(1)), int(match.group(2))) < MINIMUM_CMAKE:
            self.problem("cmake %d.%d or newer is needed" % MINIMUM_CMAKE)
        else:
            self.cmakePath = cmakePath

        ninjaAnswer = run_captured([ninjaPath, "--version"])
        ninjaLine = first_line(ninjaAnswer)
        self.fact("ninja", ninjaPath)
        self.fact("ninja --version", ninjaLine or "(no answer)")
        if not ninjaLine:
            self.problem("ninja did not answer --version")
        else:
            self.ninjaPath = ninjaPath

    def check_curl(self):
        self.section("curl.exe")
        curlPath = os.path.join(system_directory(), "curl.exe")
        if not os.path.isfile(curlPath):
            self.problem("no " + curlPath)
            return
        self.fact("System32 copy (the one the editor runs)", curlPath)
        answer = run_captured([curlPath, "-V"])
        versionLine = first_line(answer)
        self.fact("curl.exe -V", versionLine or "(no answer)")
        if answer is None or "Schannel" not in answer.stdout:
            self.problem("the System32 curl.exe does not report Schannel")
        else:
            self.fact("TLS backend", "Schannel")
        pathCurl = shutil.which("curl.exe")
        if pathCurl is not None and os.path.normcase(pathCurl) != os.path.normcase(curlPath):
            self.fact("note", "`curl.exe` on this PATH is " + pathCurl + "; the editor never runs it")

    def check_long_paths(self):
        self.section("long paths")
        value = read_registry_value(r"SYSTEM\CurrentControlSet\Control\FileSystem", "LongPathsEnabled")
        self.fact("LongPathsEnabled", "(absent)" if value is None else str(value))
        if value != 1:
            self.problem("LongPathsEnabled is not 1; run, elevated: reg add "
                         + r"HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled "
                         + "/t REG_DWORD /d 1")

    def check_git(self):
        self.section("git")
        expected = (("core.longpaths", "true"), ("core.autocrlf", "false"))
        for key, wanted in expected:
            answer = run_captured(["git", "config", "--get", key], workingDirectory=REPOSITORY_ROOT)
            value = answer.stdout.strip() if answer is not None else ""
            self.fact(key, value or "(unset)")
            if value.lower() != wanted:
                self.problem(key + " must be " + wanted + " in this checkout")
        answer = run_captured(["git", "ls-files", "--eol", "ghost-engine-source/version.txt"],
                              workingDirectory=REPOSITORY_ROOT)
        endings = " ".join(answer.stdout.split()[:2]) if answer is not None else ""
        self.fact("version.txt line endings", endings or "(not tracked)")
        if endings != "i/lf w/lf":
            self.problem("version.txt is not LF in the index and the working tree; "
                         + "check .gitattributes and re-checkout")

    def check_hook(self):
        self.section("vendored-files hook")
        settingsPath = os.path.join(REPOSITORY_ROOT, ".claude", "settings.json")
        try:
            with open(settingsPath, encoding="utf-8") as handle:
                settings = json.load(handle)
            commands = [hook.get("command", "")
                        for entry in settings.get("hooks", {}).get("PreToolUse", [])
                        for hook in entry.get("hooks", [])]
        except (OSError, ValueError) as error:
            self.problem("cannot read " + settingsPath + ": " + str(error))
            return
        if HOOK_COMMAND not in commands:
            self.problem(".claude/settings.json does not run `" + HOOK_COMMAND + "`")
        else:
            self.fact("settings.json runs", HOOK_COMMAND)
        pathPython = shutil.which("python")
        if pathPython is None:
            self.problem("no `python` on PATH to run the hook")
            return
        probes = (
            (r"C:\x\ghost-engine-source\src\Plugins\glad\src\glad.c", 2),
            (os.path.join(REPOSITORY_ROOT, "ghost-engine-source", "src", "Runtime", "Infrastructure",
                          "Constants.h"), 0),
        )
        for filePath, wantedExit in probes:
            toolCall = json.dumps({"tool_input": {"file_path": filePath}}).encode("utf-8")
            answer = run_captured([pathPython, HOOK_SCRIPT], workingDirectory=REPOSITORY_ROOT,
                                  standardInput=toolCall)
            exitCode = None if answer is None else answer.returncode
            self.fact("exit %s for" % exitCode, filePath)
            if exitCode != wantedExit:
                self.problem("the hook should exit %d for %s" % (wantedExit, filePath))

    def check_sample(self):
        self.section("sample build (exe + DLL, Ninja, MSVC)")
        if None in (self.installationPath, self.clPath, self.cmakePath, self.ninjaPath):
            self.problem("skipped: the toolchain above is incomplete")
            return
        environment, reason = visual_studio_environment(self.installationPath)
        if environment is None:
            self.problem("VsDevCmd.bat gave no environment: " + reason)
            return
        whereCl = shutil.which("cl.exe", path=environment_value(environment, "PATH"))
        self.fact("VsDevCmd's cl.exe", whereCl or "(none)")
        if whereCl is None or os.path.normcase(whereCl) != os.path.normcase(self.clPath):
            self.warning("VsDevCmd puts a different cl.exe first; the sample names "
                         + self.clPath + " explicitly")

        workDirectory = tempfile.mkdtemp(prefix="ghost-doctor-", dir=self.scratchDirectory)
        self.fact("directory", workDirectory)
        sourceDirectory = os.path.join(workDirectory, "source")
        buildDirectory = os.path.join(workDirectory, "build")
        os.makedirs(sourceDirectory)
        for name, text in (("CMakeLists.txt", SAMPLE_CMAKELISTS), ("hello.cpp", SAMPLE_LIBRARY),
                           ("main.cpp", SAMPLE_PROGRAM)):
            with open(os.path.join(sourceDirectory, name), "w", encoding="utf-8", newline="\n") as handle:
                handle.write(text)
        try:
            self.build_and_inspect_sample(environment, sourceDirectory, buildDirectory)
        finally:
            if self.keepScratch:
                self.fact("kept", workDirectory)
            else:
                shutil.rmtree(workDirectory, ignore_errors=True)

    def build_and_inspect_sample(self, environment, sourceDirectory, buildDirectory):
        configure = run_captured([self.cmakePath, "-S", sourceDirectory, "-B", buildDirectory, "-G", "Ninja",
                                  "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
                                  "-DCMAKE_MAKE_PROGRAM=" + self.ninjaPath.replace("\\", "/"),
                                  "-DCMAKE_CXX_COMPILER=" + self.clPath.replace("\\", "/")],
                                 environment=environment)
        if configure is None or configure.returncode != 0:
            self.verbatim("cmake configure", output_of(configure))
            self.problem("the sample did not configure")
            return
        build = run_captured([self.cmakePath, "--build", buildDirectory, "--verbose"], environment=environment)
        if build is None or build.returncode != 0:
            self.verbatim("cmake --build", output_of(build))
            self.problem("the sample did not build")
            return
        compileLines = [line for line in build.stdout.splitlines()
                        if "main.cpp" in line and "cl.exe" in line.lower()]
        if not compileLines:
            self.problem("the verbose build printed no compile line for main.cpp")
        else:
            self.verbatim("compile line", compileLines[0])
            # CMake spells its own flags with a dash (-MDd) and ours as written (/utf-8).
            for flag in ("utf-8", "permissive-", "EHsc", "Zc:__cplusplus", "MDd"):
                if re.search(r"[/-]" + re.escape(flag) + r"(\s|$)", compileLines[0]) is None:
                    self.problem("the sample's compile line lacks /" + flag)

        sampleExe = os.path.join(buildDirectory, "sample.exe")
        helloDll = os.path.join(buildDirectory, "hello.dll")
        ran = run_captured([sampleExe], workingDirectory=buildDirectory)
        self.fact("sample.exe", "exit %s, %s" % (None if ran is None else ran.returncode, first_line(ran)))
        dumpbin = os.path.join(self.toolsetBinDirectory, "dumpbin.exe")
        exports = run_captured([dumpbin, "/nologo", "/exports", helloDll], environment=environment)
        # "ordinal hint RVA name", where a debug build adds "= @ILT+n(name)" after the name.
        exportRows = [re.match(r"^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(\S+)", line)
                      for line in output_of(exports).splitlines()]
        exportedNames = [row.group(1) for row in exportRows if row is not None]
        self.fact("dumpbin /exports hello.dll", ", ".join(exportedNames) or "(nothing)")
        dependents = run_captured([dumpbin, "/nologo", "/dependents", sampleExe], environment=environment)
        imported = [line.strip() for line in output_of(dependents).splitlines()
                    if line.strip().lower().endswith(".dll")]
        self.fact("dumpbin /dependents sample.exe", ", ".join(imported) or "(nothing)")

        ranOk = ran is not None and ran.returncode == 0 and "= 42" in ran.stdout
        exportOk = "HelloExport" in exportedNames
        if not ranOk:
            self.problem("sample.exe did not run and print HelloExport(41) = 42")
        if not exportOk:
            self.problem("dumpbin does not list HelloExport in hello.dll's exports")
        if not any(name.upper() == "VCRUNTIME140D.DLL" for name in imported):
            self.problem("sample.exe does not import VCRUNTIME140D.dll (MultiThreadedDebugDLL)")
        if ranOk and exportOk:
            print("  sample: exe ran, dumpbin lists HelloExport")

    # Driver -------------------------------------------------------------

    def run(self):
        print("Ghost Engine doctor, checkout " + REPOSITORY_ROOT)
        self.check_python()
        self.check_environment()
        self.check_visual_studio()
        self.check_cl_banner()
        self.check_windows_sdk()
        self.check_cmake_and_ninja()
        self.check_curl()
        self.check_long_paths()
        self.check_git()
        self.check_hook()
        self.check_sample()
        print("")
        if self.problems:
            print("doctor: %d problem(s), %d warning(s)" % (len(self.problems), len(self.warnings)))
            for message in self.problems:
                print("  - " + message)
            return 1
        print("doctor: every check passed, %d warning(s)" % len(self.warnings))
        return 0


# Helpers ----------------------------------------------------------------

def run_captured(arguments, environment=None, workingDirectory=None, standardInput=None, decode=True):
    """Runs a program from an argv list and returns the CompletedProcess, or
    None when it could not be started or did not finish in time."""
    try:
        completed = subprocess.run(arguments, input=standardInput, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, env=environment, cwd=workingDirectory,
                                   timeout=SUBPROCESS_TIMEOUT_SECONDS)
    except (OSError, subprocess.TimeoutExpired):
        return None
    if decode:
        completed.stdout = decode_console(completed.stdout)
        completed.stderr = decode_console(completed.stderr)
    return completed


def decode_console(data):
    """Tools write UTF-8 or the OEM code page into a pipe; neither is announced."""
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        return data.decode("oem" if os.name == "nt" else "latin-1", errors="replace")


def output_of(completed):
    if completed is None:
        return "(did not start or timed out)"
    return (completed.stdout + completed.stderr).strip()


def first_line(completed):
    if completed is None:
        return ""
    lines = (completed.stdout or completed.stderr).strip().splitlines()
    return lines[0].strip() if lines else ""


def machine_architecture():
    machine = platform.machine().upper()
    if machine in ("AMD64", "X86_64"):
        return "x64"
    if machine == "ARM64":
        return "arm64"
    return None


def system_directory():
    import ctypes
    buffer = ctypes.create_unicode_buffer(512)
    length = ctypes.windll.kernel32.GetSystemDirectoryW(buffer, len(buffer))
    if length == 0 or length >= len(buffer):
        return os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "System32")
    return buffer.value


def read_registry_value(subKey, name, view=0):
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, subKey, 0, winreg.KEY_READ | view) as key:
            value, _ = winreg.QueryValueEx(key, name)
            return value
    except OSError:
        return None


def windows_sdk_roots():
    """Candidate roots in the order D1 trusts them: the SDK's own InstallationFolder
    first (KitsRoot10 can name an empty directory), then the Installed Roots value."""
    import winreg
    candidates = []
    sources = (
        ("Microsoft SDKs\\Windows\\v10.0\\InstallationFolder",
         r"SOFTWARE\Microsoft\Microsoft SDKs\Windows\v10.0", "InstallationFolder"),
        ("Windows Kits\\Installed Roots\\KitsRoot10",
         r"SOFTWARE\Microsoft\Windows Kits\Installed Roots", "KitsRoot10"),
    )
    for source, subKey, name in sources:
        value = read_registry_value(subKey, name, winreg.KEY_WOW64_32KEY)
        if value is None:
            value = read_registry_value(subKey, name, winreg.KEY_WOW64_64KEY)
        if value:
            root = os.path.normpath(value)
            if all(os.path.normcase(root) != os.path.normcase(known) for _, known in candidates):
                candidates.append((source, root))
    return candidates


def sdk_validation_files(version):
    return (
        os.path.join("Include", version, "um", "windows.h"),
        os.path.join("Include", version, "ucrt", "stdio.h"),
        os.path.join("Lib", version, "um", "x64", "kernel32.lib"),
        os.path.join("Lib", version, "ucrt", "x64", "ucrt.lib"),
    )


def validated_sdk_version(root):
    """The newest version under root for which all four files exist."""
    includeDirectory = os.path.join(root, "Include")
    if not os.path.isdir(includeDirectory):
        return None, "no Include directory"
    versions = [name for name in os.listdir(includeDirectory) if re.match(r"^\d+(\.\d+)+$", name)]
    if not versions:
        return None, "no versioned Include directory"
    versions.sort(key=lambda name: tuple(int(part) for part in name.split(".")), reverse=True)
    for version in versions:
        if all(os.path.isfile(os.path.join(root, path)) for path in sdk_validation_files(version)):
            return version, ""
    return None, "no version with all four of windows.h, stdio.h, kernel32.lib, ucrt.lib"


def visual_studio_environment(installationPath):
    """The environment VsDevCmd.bat leaves, captured through cmd.exe and `set`
    with the console at UTF-8. Returns (environment, reason)."""
    vsDevCmd = os.path.join(installationPath, "Common7", "Tools", "VsDevCmd.bat")
    if not os.path.isfile(vsDevCmd):
        return None, "no " + vsDevCmd
    architecture = machine_architecture()
    marker = "==ghost-dev-environment=="
    # chcp may fail without a console, so `&` rather than `&&` after it; -host_arch picks
    # the Host<arch>\<arch> compiler the editor uses, not the x86-hosted default.
    commandLine = ('cmd.exe /d /s /c "chcp 65001 >nul 2>&1 & "' + vsDevCmd + '" -arch=' + architecture
                   + " -host_arch=" + architecture + " -no_logo && echo " + marker + ' && set"')
    try:
        completed = subprocess.run(commandLine, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   timeout=SUBPROCESS_TIMEOUT_SECONDS)
    except (OSError, subprocess.TimeoutExpired) as error:
        return None, str(error)
    output = completed.stdout.decode("utf-8", errors="replace")
    if completed.returncode != 0 or marker not in output:
        return None, "exit %d: %s" % (completed.returncode,
                                      (output + completed.stderr.decode("utf-8", errors="replace")).strip())
    environment = {}
    for line in output.split(marker, 1)[1].splitlines():
        name, separator, value = line.partition("=")
        if separator and name:
            environment[name] = value
    if not environment_value(environment, "PATH"):
        return None, "`set` printed no PATH"
    return environment, ""


def environment_value(environment, name):
    """Windows names are case-insensitive: `set` prints Path, os.environ says PATH."""
    for key, value in environment.items():
        if key.upper() == name.upper():
            return value
    return ""


# Toolchain --------------------------------------------------------------

def vswhere_path():
    return os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                        "Microsoft Visual Studio", "Installer", "vswhere.exe")


def visual_studio_installation():
    """The installation the engine builds with, as (path, where it came from),
    or (None, why there is none). GHOST_VC_INSTALL_DIR wins over vswhere, as it
    will in the editor's own discovery (D1)."""
    override = os.environ.get("GHOST_VC_INSTALL_DIR")
    if override:
        return os.path.normpath(override), "GHOST_VC_INSTALL_DIR"
    vswhere = vswhere_path()
    if not os.path.isfile(vswhere):
        return None, ("vswhere.exe is not at " + vswhere + "; install the Build Tools "
                      + "(the winget line in windows-port.md D1)")
    answer = run_captured([vswhere, "-latest", "-products", "*", "-requires", VC_TOOLS_COMPONENT,
                           "-property", "installationPath", "-utf8"])
    installation = answer.stdout.strip().splitlines() if answer is not None else []
    if not installation:
        return None, "vswhere names no installation with " + VC_TOOLS_COMPONENT
    return installation[0].strip(), "vswhere"


def default_toolset(installationPath):
    """(version, Host<arch>\\<arch> bin directory, "") of the toolset the
    installation defaults to, or (None, None, why not)."""
    versionFile = os.path.join(installationPath, "VC", "Auxiliary", "Build",
                               "Microsoft.VCToolsVersion.default.txt")
    if not os.path.isfile(versionFile):
        return None, None, "no " + versionFile
    with open(versionFile, encoding="utf-8-sig") as handle:
        version = handle.read().strip()
    toolsetDirectory = os.path.join(installationPath, "VC", "Tools", "MSVC", version)
    if not os.path.isdir(toolsetDirectory):
        return None, None, "the default toolset directory is missing: " + toolsetDirectory
    architecture = machine_architecture()
    if architecture is None:
        return None, None, "unsupported machine architecture " + platform.machine()
    return version, os.path.join(toolsetDirectory, "bin", "Host" + architecture, architecture), ""


def cmake_component(installationPath):
    """cmake.exe and ninja.exe of the installation's CMake component. They are
    not on PATH, and a cmake found there could be any version."""
    component = os.path.join(installationPath, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake")
    return (os.path.join(component, "CMake", "bin", "cmake.exe"),
            os.path.join(component, "Ninja", "ninja.exe"))


def build_tools():
    """What `build` runs, as a dict, or (None, why not)."""
    installationPath, source = visual_studio_installation()
    if installationPath is None:
        return None, source
    version, binDirectory, reason = default_toolset(installationPath)
    if version is None:
        return None, reason
    cmakePath, ninjaPath = cmake_component(installationPath)
    clPath = os.path.join(binDirectory, "cl.exe")
    missing = [path for path in (clPath, cmakePath, ninjaPath) if not os.path.isfile(path)]
    if missing:
        return None, "missing " + ", ".join(missing)
    return {"installation": installationPath, "cl": clPath, "cmake": cmakePath, "ninja": ninjaPath}, ""


# This checkout ----------------------------------------------------------

# The development build's folder is moved to the checkout's own
# ghost-engine-workspace/export (bump-version.cmake; the user's word,
# 2026-12-06), a worktree's with its folder's name after the marker (the
# engine's CMakeLists, GHOST_CHECKOUT_TAG): ".claude/worktrees/sands" builds
# "GE 12 - Dev (sands)", and a sibling from before, "../project-engine-sands",
# the same, less the main checkout's name and a dash before it. Builds went to
# Desktop/project-engine/exports before (2026-12-05 to 06), and to the Desktop
# itself before that: one there is still run and stopped until the checkout's
# next build sweeps it away.
def desktop_directory():
    """Where the Desktop really is. On Windows it is asked of the system, as the
    editor asks it (LocalDataServiceWindows, FOLDERID_Desktop): a Desktop
    redirected elsewhere (OneDrive's, kept after OneDrive is gone) is not
    ~/Desktop, which may not exist at all."""
    if sys.platform == "win32":
        import ctypes
        from ctypes import wintypes
        desktopDirectoryId = 0x0010  # CSIDL_DESKTOPDIRECTORY, the same folder as FOLDERID_Desktop
        buffer = ctypes.create_unicode_buffer(wintypes.MAX_PATH)
        if ctypes.windll.shell32.SHGetFolderPathW(None, desktopDirectoryId, None, 0, buffer) == 0 and buffer.value:
            return buffer.value
    return os.path.join(os.path.expanduser("~"), "Desktop")


DESKTOP_DIRECTORY = desktop_directory()
# A development editor is built into the checkout's archive/releases, beside
# the shipping one, zipped there with its own .pdb beside it (the user's word,
# 2026-12-13); ghost-engine-workspace/export, and before it
# Desktop/project-engine/exports and the Desktop, are where it was.
BUNDLES_DIRECTORY = os.path.join(REPOSITORY_ROOT, "archive", "releases")
SEARCHED_BUNDLES_DIRECTORIES = [BUNDLES_DIRECTORY, os.path.join(REPOSITORY_ROOT, "ghost-engine-workspace", "export"),
                                os.path.join(DESKTOP_DIRECTORY, "project-engine", "exports"), DESKTOP_DIRECTORY]
FORMER_EXPORTS_DIRECTORY = os.path.join(REPOSITORY_ROOT, "ghost-engine-workspace", "exports")


def checkout_tag(checkout=REPOSITORY_ROOT):
    gitPath = os.path.join(checkout, ".git")
    if os.path.isdir(gitPath):
        return ""
    checkoutName = os.path.basename(os.path.realpath(checkout))
    try:
        with open(gitPath, "r", encoding="utf-8") as handle:
            gitdirLine = handle.readline()
    except OSError:
        gitdirLine = ""
    match = re.search(r"([^/\\]+)[/\\]\.git[/\\]worktrees[/\\]", gitdirLine)
    if match:
        prefix = match.group(1) + "-"
        if checkoutName.startswith(prefix) and len(checkoutName) > len(prefix):
            checkoutName = checkoutName[len(prefix):]
    return " (" + checkoutName + ")"


CHECKOUT_TAG = checkout_tag()


def workspace_directory(checkout):
    """A checkout's ghost-engine-workspace: its bundles (export/), its
    windows (editors/), its screenshots, and on a Mac its editor's data."""
    return os.path.join(checkout, "ghost-engine-workspace")


def checkout_data_directory(checkout):
    """Where a checkout's development editor keeps its data, its projects,
    log, settings, key and port, as its build names it (development-data.txt,
    the engine's CMakeLists): on Windows %LOCALAPPDATA%\\Ghost Engine Dev, a
    worktree's "Ghost Engine Dev (<name>)" (the user's word, 2026-12-13); on
    a Mac the workspace."""
    if sys.platform == "win32":
        return os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine Dev" + checkout_tag(checkout))
    return workspace_directory(checkout)


WORKSPACE_DIRECTORY = workspace_directory(REPOSITORY_ROOT)
DATA_DIRECTORY = checkout_data_directory(REPOSITORY_ROOT)
PORT_FILE = os.path.join(DATA_DIRECTORY, "work", "agent-port")
# Where a workspace from before kept the port and the key, relative to it: the
# editor moves them when it opens the workspace (Constants::MoveUpFormerDebugData).
FORMER_PORT_NAMES = [os.path.join("debug-data", "work", "agent-port"), os.path.join("debug-data", "agent-port")]
KEY_FILE_NAME = "anthropic_api_key.txt"
BUILD_DIRECTORY = os.path.join(REPOSITORY_ROOT, "ghost-engine-source", "cache", "ghost-engine")
# The daily development editor's tree (`build`, editor-performance.md M1, M4):
# Release with the agent server, "GE <n> - Dev". The Debug tree above is
# `build --debug`'s, "GE <n> - Dev Debug". Short, since MSVC keeps to 260
# characters a path (BUILD.md "Windows").
OPTIMIZED_BUILD_DIRECTORY = os.path.join(REPOSITORY_ROOT, "ghost-engine-source", "cache", "optimized")
# The shipping editor's tree (`release`, auto-update.md D8): Release with the
# agent server and the test hooks (drive-exports.md D5), carrying the
# server-free Windows player its exports ship, "Ghost Engine <n>", staged in
# the tree and packaged into archive/releases, as export.sh does on a Mac.
RELEASE_BUILD_DIRECTORY = os.path.join(REPOSITORY_ROOT, "ghost-engine-source", "cache", "release")
RELEASE_STAGE_DIRECTORY = os.path.join(RELEASE_BUILD_DIRECTORY, "stage")
RELEASES_DIRECTORY = os.path.join(REPOSITORY_ROOT, "archive", "releases")
RELEASE_APP_NAME = "Ghost Engine"
RELEASE_EXECUTABLE = RELEASE_APP_NAME + ".exe"
# Where the shipping editor keeps its data (Constants::UserDataDir): the
# folder a downloaded one uses, which `run --release` opens it on.
RELEASE_DATA_DIRECTORY = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine")
APP_NAME = "GE"
DEBUG_MARKER = " - Dev"
# What follows the marker in the Debug editor's folder: "GE <n> - Dev Debug".
DEBUG_WORD = " Debug"
DAILY_EXECUTABLE = APP_NAME + DEBUG_MARKER + CHECKOUT_TAG + ".exe"
DEBUG_EXECUTABLE = APP_NAME + DEBUG_MARKER + DEBUG_WORD + CHECKOUT_TAG + ".exe"
MAIN_CHECKOUT_PORT = 9090


def checkout_processes(kinds=("daily", "debug")):
    """(pid, executable) of every process started from this checkout's builds in
    its ghost-engine-workspace/export (or in Desktop/project-engine/exports, on the
    Desktop, or in its exports folder, before them): its editors and any
    GhostPlayer inside them, of the kinds asked (the daily build's folder,
    "GE <n> - Dev", the Debug one's, "GE <n> - Dev Debug", the shipping
    one's in archive/releases, "Ghost Engine <n>"). Other worktrees' are
    left out, and so is a shipping editor installed anywhere else."""
    query = ("Get-CimInstance Win32_Process -Filter 'ExecutablePath IS NOT NULL' | "
             "Select-Object ProcessId, ExecutablePath | ConvertTo-Json -Compress")
    answer = run_captured(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", query])
    if answer is None or answer.returncode != 0 or not answer.stdout.strip():
        return []
    rows = json.loads(answer.stdout)
    if isinstance(rows, dict):
        rows = [rows]
    bundlesPrefixes = [os.path.normcase(os.path.realpath(directory)) + os.sep
                       for directory in SEARCHED_BUNDLES_DIRECTORIES]
    markers = []
    if "daily" in kinds:
        markers.append(re.escape(DEBUG_MARKER + CHECKOUT_TAG))
    if "debug" in kinds:
        markers.append(re.escape(DEBUG_MARKER + DEBUG_WORD + CHECKOUT_TAG))
    bundlePattern = re.compile(re.escape(APP_NAME) + r" \d+(?:" + "|".join(markers) + ")$", re.IGNORECASE)
    if not markers:
        bundlePattern = None
    releasePrefix = os.path.normcase(os.path.realpath(RELEASES_DIRECTORY)) + os.sep
    releasePattern = re.compile("^" + re.escape(RELEASE_APP_NAME) + r" \d+$", re.IGNORECASE)
    formerPrefix = os.path.normcase(os.path.realpath(FORMER_EXPORTS_DIRECTORY)) + os.sep
    processes = []
    for row in rows:
        executable = os.path.normcase(row["ExecutablePath"])
        if "release" in kinds and executable.startswith(releasePrefix):
            if releasePattern.match(executable[len(releasePrefix):].split(os.sep)[0]):
                processes.append((row["ProcessId"], row["ExecutablePath"]))
                continue
        if bundlePattern is None:
            continue
        if executable.startswith(formerPrefix):
            processes.append((row["ProcessId"], row["ExecutablePath"]))
        else:
            for bundlesPrefix in bundlesPrefixes:
                if executable.startswith(bundlesPrefix):
                    bundleName = executable[len(bundlesPrefix):].split(os.sep)[0]
                    if bundlePattern.match(bundleName):
                        processes.append((row["ProcessId"], row["ExecutablePath"]))
                    break
    return processes


def wait_for_exit(processId, milliseconds):
    """True when the process has ended (or never existed) within the time."""
    import ctypes
    synchronize = 0x00100000
    kernel32 = ctypes.windll.kernel32
    handle = kernel32.OpenProcess(synchronize, False, processId)
    if not handle:
        return True
    try:
        waitObject0 = 0
        return kernel32.WaitForSingleObject(handle, milliseconds) == waitObject0
    finally:
        kernel32.CloseHandle(handle)


def stop_checkout_processes(kinds=("daily", "debug")):
    """Closes this checkout's editors the way the window's close button does,
    and ends whatever has not gone in five seconds. A build has to, on Windows:
    the POST_BUILD copy and the folder rename fail on a running editor's files.
    A build stops only the editors of the folder it replaces (`kinds`)."""
    running = checkout_processes(kinds)
    for processId, executable in running:
        print("Stopping " + executable + " (pid %d)" % processId)
        run_captured(["taskkill.exe", "/PID", str(processId)])
    for processId, executable in running:
        if not wait_for_exit(processId, 5000):
            run_captured(["taskkill.exe", "/F", "/PID", str(processId)])
            wait_for_exit(processId, 5000)
    return len(running)


def git_output(*arguments):
    answer = run_captured(["git"] + list(arguments), workingDirectory=REPOSITORY_ROOT)
    if answer is None or answer.returncode != 0:
        return ""
    return answer.stdout.strip()


def same_directory(first, second):
    return os.path.normcase(os.path.realpath(first)) == os.path.normcase(os.path.realpath(second))


def read_port_file(path):
    """The digits of a port file, or "" for a missing or empty one. A BOM is
    tolerated: Windows tools like to write one."""
    try:
        with open(path, encoding="utf-8-sig") as handle:
            return handle.read().strip()
    except OSError:
        return ""


def checkout_editor_port():
    """The agent port of this checkout's editor while one runs, as its
    endpoint file says (the tab in front of its window), else "". A
    development editor takes 9090 when it is free and whatever port the
    system gives when it is not, as the shipping one does (the user's word,
    2026-12-13): no checkout keeps a port of its own."""
    window = running_window(DATA_DIRECTORY)
    return str(window[1]) if window else ""


def forget_checkout_port():
    """Takes away the port a development editor of this checkout was pinned to
    before 2026-12-13 (work/agent-port, which AgentServer::ReadConfiguredPort
    still reads), so it asks for 9090 as the shipping editor does."""
    for portFile in [PORT_FILE] + [os.path.join(DATA_DIRECTORY, name) for name in FORMER_PORT_NAMES]:
        try:
            os.remove(portFile)
        except OSError:
            pass


def worktree_paths():
    lines = git_output("worktree", "list", "--porcelain").splitlines()
    return [os.path.normpath(line[len("worktree "):]) for line in lines if line.startswith("worktree ")]


def copy_api_key_into_worktree():
    """A new data folder's editor has no key: a worktree's is given the main
    checkout's, and the main checkout's the one its workspace kept before its
    data moved out of it (2026-12-13), readable by this user only."""
    # Either may still keep it where a workspace from before did, in debug-data/.
    keyNames = [os.path.join("work", KEY_FILE_NAME), os.path.join("debug-data", "work", KEY_FILE_NAME),
                os.path.join("debug-data", KEY_FILE_NAME)]
    keyFile = os.path.join(DATA_DIRECTORY, keyNames[0])
    checkouts = worktree_paths()
    if not checkouts:
        return
    def has_key(path):
        return os.path.isfile(path) and os.path.getsize(path) > 0
    if any(has_key(os.path.join(DATA_DIRECTORY, name)) for name in keyNames):
        return
    mainCheckout = checkouts[0]
    if same_directory(mainCheckout, REPOSITORY_ROOT):
        sources = [workspace_directory(mainCheckout)]
    else:
        sources = [checkout_data_directory(mainCheckout), workspace_directory(mainCheckout)]
    mainKeys = [os.path.join(source, name) for source in sources for name in keyNames]
    mainKey = next((path for path in mainKeys if has_key(path)), None)
    if mainKey is None:
        return
    os.makedirs(os.path.dirname(keyFile), exist_ok=True)
    shutil.copyfile(mainKey, keyFile)
    # What chmod 600 does on macOS: no inherited access, full access for this user.
    run_captured(["icacls.exe", keyFile, "/inheritance:r", "/grant:r", os.environ.get("USERNAME", "") + ":F"])
    print("Copied the API key from " + mainKey + " into " + keyFile + ".")


def newest_build(debug=False):
    """The executable of the highest-numbered "GE <n> - Dev" folder in the
    checkout's archive/releases (or in its ghost-engine-workspace/export,
    Desktop/project-engine/exports or on the Desktop, from before), or None; with `debug`, of the
    highest-numbered "GE <n> - Dev Debug" folder. By number, which sorting
    the names would get wrong past nine. A "GE <n> - Dev" folder from before
    2026-12-10 holds a Debug build: whichever is newest is opened."""
    marker = DEBUG_MARKER + (DEBUG_WORD if debug else "") + CHECKOUT_TAG
    executableName = DEBUG_EXECUTABLE if debug else DAILY_EXECUTABLE
    pattern = re.compile("^" + re.escape(APP_NAME) + r" (\d+)" + re.escape(marker) + "$")
    newestExecutable = None
    newestNumber = -1
    for directory in SEARCHED_BUNDLES_DIRECTORIES:
        try:
            names = os.listdir(directory)
        except OSError:
            continue
        for name in names:
            match = pattern.match(name)
            executable = os.path.join(directory, name, executableName)
            if match is None or not os.path.isfile(executable):
                continue
            if int(match.group(1)) > newestNumber:
                newestNumber = int(match.group(1))
                newestExecutable = executable
    return newestExecutable


# The master editor's shortcut on the Desktop -----------------------------

# The Desktop holds one shortcut to the master editor, "GE <n> - Dev.lnk", for
# the newest build of master in the main checkout: each such build deletes the
# one before and puts the new one there (the user's word, 2026-12-07). A
# worktree's build, or the main checkout on another branch, leaves it alone.
DESKTOP_SHORTCUT_PATTERN = re.compile("^" + re.escape(APP_NAME) + r" \d+" + re.escape(DEBUG_MARKER) + r"\.lnk$")


def builds_master_editor():
    """Whether this checkout is the main one and stands on master."""
    return CHECKOUT_TAG == "" and git_output("rev-parse", "--abbrev-ref", "HEAD") == "master"


def tell_shell(event, path):
    """Tells Explorer that a file of the Desktop came or went (SHChangeNotify).
    A file a program deletes or makes is not always noticed by the Desktop's
    view, which then goes on showing a shortcut long deleted until it is
    refreshed by hand (the user saw GE 1274 to 1277 still there, 2026-12-13).
    `event` is "create", "delete" or "folder" (the folder's whole contents)."""
    if sys.platform != "win32":
        return
    events = {"create": 0x00000002, "delete": 0x00000004, "folder": 0x00001000}
    pathKind = 0x0005  # SHCNF_PATHW: the item is a wide-character path
    flush = 0x1000  # SHCNF_FLUSH: answered before it returns
    try:
        import ctypes
        ctypes.windll.shell32.SHChangeNotify(events[event], pathKind | flush, ctypes.c_wchar_p(path), None)
    except (OSError, AttributeError):
        pass


def place_desktop_shortcut(executable):
    """Deletes every "GE <n> - Dev.lnk" on the Desktop and makes one for the
    given build, named for its folder. Returns the new shortcut's path, or None
    (with why) when it could not be made."""
    shortcutPath = os.path.join(DESKTOP_DIRECTORY, os.path.basename(os.path.dirname(executable)) + ".lnk")
    try:
        names = os.listdir(DESKTOP_DIRECTORY)
    except OSError:
        names = []
    for name in names:
        if DESKTOP_SHORTCUT_PATTERN.match(name):
            try:
                os.remove(os.path.join(DESKTOP_DIRECTORY, name))
                tell_shell("delete", os.path.join(DESKTOP_DIRECTORY, name))
                print("Removed the Desktop shortcut " + name + ".")
            except OSError as error:
                print("Could not remove the Desktop shortcut " + name + ": " + str(error))
    # The paths go in through the environment, never into the script's text.
    script = ("$shell = New-Object -ComObject WScript.Shell; "
              "$shortcut = $shell.CreateShortcut($env:GHOST_SHORTCUT_PATH); "
              "$shortcut.TargetPath = $env:GHOST_SHORTCUT_TARGET; "
              "$shortcut.WorkingDirectory = $env:GHOST_SHORTCUT_DIRECTORY; "
              "$shortcut.IconLocation = $env:GHOST_SHORTCUT_TARGET + ',0'; "
              "$shortcut.Description = 'Ghost Engine, the master editor'; "
              "$shortcut.Save()")
    environment = dict(os.environ)
    environment["GHOST_SHORTCUT_PATH"] = shortcutPath
    environment["GHOST_SHORTCUT_TARGET"] = executable
    environment["GHOST_SHORTCUT_DIRECTORY"] = os.path.dirname(executable)
    answer = run_captured(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
                          environment=environment)
    shortcutMade = answer is not None and answer.returncode == 0 and os.path.isfile(shortcutPath)
    if shortcutMade:
        tell_shell("create", shortcutPath)
    # And the folder as a whole, so the view drops whatever it still shows of
    # a shortcut deleted before this was told.
    tell_shell("folder", DESKTOP_DIRECTORY)
    if not shortcutMade:
        print("Could not make the Desktop shortcut " + shortcutPath + ": " + output_of(answer))
        return None
    print("Desktop shortcut: " + shortcutPath)
    return shortcutPath


def refresh_desktop_shortcut():
    """After a build: the master editor's newest build gets the Desktop's shortcut."""
    if not builds_master_editor():
        return
    executable = newest_build()
    if executable is None or not same_directory(os.path.dirname(os.path.dirname(executable)), BUNDLES_DIRECTORY):
        return
    place_desktop_shortcut(executable)


# Windows beside this checkout's editor ------------------------------------

# `open` starts another editor from this checkout's newest build, for a session
# whose checkout's editor someone else is driving: a data folder of its own
# (GHOST_DATA_DIR, Constants::ResolveUserDataDirectory), so its log, project
# list, module cache and Play's saves are its own, and an agent port of its own
# (GHOST_AGENT_PORT, AgentServer::ReadConfiguredPort), kept in that folder's
# work/agent-port so the window keeps it. Ports from 9100, clear of 9090
# and the ports a checkout's editor took before 2026-12-13 (9091 up).
WINDOWS_DIRECTORY = os.path.join(WORKSPACE_DIRECTORY, "editors")
FIRST_WINDOW_PORT = 9100
WINDOW_NAME_PATTERN = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_-]{0,63}$")
# Where every application whose agent server listens says so (Constants::AgentEndpointsDir).
AGENT_ENDPOINTS_DIRECTORY = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine", "agents")


def session_chat_name():
    """The title of the Claude Code chat this runs inside, from
    ~/.claude/sessions/<$CLAUDE_PID>.json (ghost-mcp.py's chat_name), or ""."""
    claudeProcessId = os.environ.get("CLAUDE_PID", "").strip()
    if not claudeProcessId.isdigit():
        return ""
    sessionFile = os.path.join(os.path.expanduser("~"), ".claude", "sessions", claudeProcessId + ".json")
    try:
        with open(sessionFile, "r", encoding="utf-8") as handle:
            return str(json.load(handle).get("name") or "").strip()
    except (OSError, ValueError, AttributeError):
        return ""


def agent_headers(defaultAgentName):
    """X-Ghost-Agent, and X-Ghost-Chat when this runs inside a Claude Code chat:
    its title, percent-encoded UTF-8, which the editor writes beside its status
    dot while that chat uses it."""
    import urllib.parse
    headers = {"X-Ghost-Agent": os.environ.get("GHOST_AGENT", defaultAgentName)}
    chat = session_chat_name()
    if chat:
        headers["X-Ghost-Chat"] = urllib.parse.quote(chat, safe="")
    return headers


def agent_request(port, path, body=None, timeoutSeconds=3):
    """The agent server's JSON answer on that port, or None when nothing answers."""
    import urllib.error
    import urllib.request
    headers = agent_headers("dev-open")
    headers["Content-Type"] = "application/json"
    data = json.dumps(body).encode("utf-8") if body is not None else None
    request = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), data=data, headers=headers)
    try:
        with urllib.request.urlopen(request, timeout=timeoutSeconds) as response:
            return json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as refusal:
        try:
            return json.loads(refusal.read().decode("utf-8") or "{}")
        except ValueError:
            return None
    except (OSError, ValueError):
        return None


def answering_pid(port):
    """The pid of the application whose agent server answers on the port, or None."""
    state = agent_request(port, "/state")
    if not isinstance(state, dict):
        return None
    return state.get("agentServer", {}).get("identity", {}).get("pid")


def running_window(windowDirectory):
    """(pid, port) of an editor running with that data folder, or None: the
    tab in front of its window when one says so (editor-tabs.md), else any of
    its tabs."""
    tabs = running_tabs(windowDirectory)
    if not tabs:
        return None
    front = [tab for tab in tabs if tab[2]]
    return (front or tabs)[0][:2]


def running_tabs(windowDirectory):
    """(pid, port, isFront) of every editor running with that data folder: the
    tabs of its window. Found by their endpoint files and believed only when a
    server answers with its pid, so a file a crash left behind, or a pid used
    again, is never taken for one."""
    tabs = []
    try:
        names = os.listdir(AGENT_ENDPOINTS_DIRECTORY)
    except OSError:
        return tabs
    for name in names:
        if not name.endswith(".json"):
            continue
        try:
            with open(os.path.join(AGENT_ENDPOINTS_DIRECTORY, name), encoding="utf-8") as handle:
                endpoint = json.load(handle)
        except (OSError, ValueError):
            continue
        if endpoint.get("kind") != "editor" or not endpoint.get("dataDirectory"):
            continue
        # The window's shell is no tab: it owns the window and opens no
        # project (editor-tabs-shell.md).
        if endpoint.get("shell"):
            continue
        if not same_directory(endpoint["dataDirectory"], windowDirectory):
            continue
        port = endpoint.get("port")
        if isinstance(port, int) and answering_pid(port) == endpoint.get("pid"):
            tabs.append((endpoint["pid"], port, bool((endpoint.get("tab") or {}).get("front"))))
    return tabs


def port_is_free(port):
    import socket
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        probe.bind(("127.0.0.1", port))
        return True
    except OSError:
        return False
    finally:
        probe.close()


def window_port(windowDirectory):
    """The port the window had, if it is free, else the lowest free one from
    FIRST_WINDOW_PORT that no worktree and no other window keeps."""
    portFile = os.path.join(windowDirectory, "work", "agent-port")
    remembered = read_port_file(portFile)
    if remembered.isdigit() and port_is_free(int(remembered)):
        return int(remembered)
    claimed = {MAIN_CHECKOUT_PORT}
    portFiles = [os.path.join(data, "work", "agent-port") for checkout in worktree_paths()
                 for data in (checkout_data_directory(checkout), workspace_directory(checkout))]
    try:
        portFiles += [os.path.join(WINDOWS_DIRECTORY, other, "work", "agent-port") for other in os.listdir(WINDOWS_DIRECTORY)]
    except OSError:
        pass
    for path in portFiles:
        if not same_directory(os.path.dirname(os.path.dirname(path)), windowDirectory) and read_port_file(path).isdigit():
            claimed.add(int(read_port_file(path)))
    port = FIRST_WINDOW_PORT
    while port in claimed or not port_is_free(port):
        port += 1
    return port


def checkout_api_key():
    """This checkout's API key file, else the main checkout's (its data
    folder, or its workspace from before 2026-12-13), or None."""
    keyNames = [os.path.join("work", KEY_FILE_NAME), os.path.join("debug-data", "work", KEY_FILE_NAME),
                os.path.join("debug-data", KEY_FILE_NAME)]
    sources = [DATA_DIRECTORY]
    checkouts = worktree_paths()
    if checkouts:
        sources += [checkout_data_directory(checkouts[0]), workspace_directory(checkouts[0])]
    for source in sources:
        for name in keyNames:
            path = os.path.join(source, name)
            if os.path.isfile(path) and os.path.getsize(path) > 0:
                return path
    return None


def copy_api_key_into_window(windowDirectory):
    """A window's Architect needs the key (or the shipping data folder's, for
    `run --release`); it is given this checkout's when it has none, readable
    by this user only."""
    target = os.path.join(windowDirectory, "work", KEY_FILE_NAME)
    if os.path.isfile(target) and os.path.getsize(target) > 0:
        return
    source = checkout_api_key()
    if source is None:
        print("No API key in this checkout's data folder or the main checkout's: its Architect will ask for one.")
        return
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copyfile(source, target)
    run_captured(["icacls.exe", target, "/inheritance:r", "/grant:r", os.environ.get("USERNAME", "") + ":F"])
    print("Copied this checkout's API key into " + target + ".")


def open_project_in_window(port, path):
    answer = agent_request(port, "/command", {"name": "open_project", "args": {"path": os.path.abspath(path)},
                                              "timeoutSeconds": 120}, timeoutSeconds=130)
    if not isinstance(answer, dict):
        print("The window did not answer open_project.")
        return 1
    print(answer.get("message", ""))
    if answer.get("data", {}).get("trustPending"):
        print("Its code waits on trust in this window, as in any new workspace: the user's \"Build it\", or")
        print("  GHOST_AGENT_PORT=%d python ghost-engine-source/dev.py command trust_code" % port)
    return 0


# Commands ---------------------------------------------------------------

def require_windows(command):
    if os.name == "nt":
        return True
    print("dev.py " + command + " is the Windows loop; on macOS use export-debug.sh, "
          "run-debug.sh and screenshot-debug.sh.")
    return False


def command_doctor(arguments):
    if not require_windows("doctor"):
        return 1
    scratchDirectory = arguments.scratch or tempfile.gettempdir()
    os.makedirs(scratchDirectory, exist_ok=True)
    return Doctor(scratchDirectory, arguments.keep).run()


def command_build(arguments):
    """Configures the daily development editor's tree on first use or with
    --reconfigure, then builds it: export-debug.sh's job, with the compiler
    environment VsDevCmd.bat sets. The daily editor is optimised (Release with
    the agent server, GHOST_OPTIMIZED_EDITOR: editor-performance.md M1, M4),
    "GE <n> - Dev"; it is recorded as the checkout's build and, on master in
    the main checkout, gets the Desktop's shortcut. With --debug, the Debug
    tree instead, for the debugger, "GE <n> - Dev Debug": not recorded, the
    shortcut left alone. The configure flag is what lets glm 0.9.9.8
    configure at all."""
    debug = getattr(arguments, "debug", False)
    optimized = not debug
    buildDirectory = OPTIMIZED_BUILD_DIRECTORY if optimized else BUILD_DIRECTORY
    if not require_windows("build"):
        return 1
    tools, reason = build_tools()
    if tools is None:
        print("dev.py build: " + reason)
        print("  python ghost-engine-source/dev.py doctor")
        return 1
    stop_checkout_processes(("debug",) if debug else ("daily",))
    # BendGUI is in a git submodule: a fresh clone or a new worktree has an empty
    # project-gui until it is fetched, at the commit this checkout names.
    if not os.path.isfile(os.path.join(REPOSITORY_ROOT, "project-gui", "bend-gui-source", "CMakeLists.txt")):
        print("Fetching BendGUI (git submodule update --init)...")
        if subprocess.run(["git", "-C", REPOSITORY_ROOT, "submodule", "update", "--init", "--recursive"]).returncode != 0:
            print("dev.py build: could not fetch the project-gui submodule (BendGUI, the URL in .gitmodules)")
            return 1
    environment, reason = visual_studio_environment(tools["installation"])
    if environment is None:
        print("dev.py build: VsDevCmd.bat gave no environment: " + reason)
        return 1
    print("Using " + tools["cl"])

    cacheFile = os.path.join(buildDirectory, "CMakeCache.txt")
    if arguments.reconfigure or not os.path.isfile(cacheFile):
        print("Configuring the development build (optimised)..." if optimized else "Configuring Debug build...")
        configuration = ["-DCMAKE_BUILD_TYPE=Release", "-DGHOST_OPTIMIZED_EDITOR=ON"] if optimized \
            else ["-DCMAKE_BUILD_TYPE=Debug"]
        configure = subprocess.run([tools["cmake"], "-S", REPOSITORY_ROOT, "-B", buildDirectory, "-G", "Ninja"] +
                                   configuration +
                                   ["-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
                                    "-DCMAKE_MAKE_PROGRAM=" + tools["ninja"].replace("\\", "/"),
                                    "-DCMAKE_C_COMPILER=" + tools["cl"].replace("\\", "/"),
                                    "-DCMAKE_CXX_COMPILER=" + tools["cl"].replace("\\", "/")],
                                   env=environment, cwd=REPOSITORY_ROOT)
        if configure.returncode != 0:
            return configure.returncode
    buildArguments = [tools["cmake"], "--build", buildDirectory, "--parallel"]
    if arguments.keep_going:
        # Every failing file at once rather than the first few: what a port needs.
        buildArguments += ["--", "-k", "0"]
    build = subprocess.run(buildArguments, env=environment, cwd=REPOSITORY_ROOT)
    if build.returncode == 0 and optimized:
        # What was built is written down, so a merge that gives the same
        # sources need not build them again (merge-to-master, step 4).
        key = verified_trees.record(REPOSITORY_ROOT, "engine-build")
        if key:
            print("Recorded as built: " + key[:12])
        if not package_development_build():
            return 1
        refresh_desktop_shortcut()
    return build.returncode


def package_development_build():
    """Lays the development editor just built out as the shipping one is
    (the user's word, 2026-12-13): in archive/releases, its own .pdb moved
    out into "<folder>-symbols" beside it and the folder zipped as
    "<folder>.zip", the previous build's three taken away. Only the editor's
    own symbols go: those under Resources stay, since every export it makes
    carries the runtime's and the player's beside it (sands-engine.md E11).
    Nothing is published. False, with why, when it could not."""
    import time
    import zipfile
    executable = newest_build()
    if executable is None or not same_directory(os.path.dirname(os.path.dirname(executable)), BUNDLES_DIRECTORY):
        return True
    startTime = time.time()
    folder = os.path.dirname(executable)
    folderName = os.path.basename(folder)
    symbolsFolder = folder + "-symbols"
    zipPath = folder + ".zip"
    sibling = re.compile("^" + re.escape(APP_NAME) + r" \d+" + re.escape(DEBUG_MARKER + CHECKOUT_TAG) +
                         r"(-symbols|\.zip)$")
    try:
        for name in os.listdir(BUNDLES_DIRECTORY):
            path = os.path.join(BUNDLES_DIRECTORY, name)
            if not sibling.match(name):
                continue
            if os.path.isdir(path):
                shutil.rmtree(path)
            else:
                os.remove(path)
        symbolCount = 0
        for name in os.listdir(folder):
            if name.lower().endswith(".pdb"):
                os.makedirs(symbolsFolder, exist_ok=True)
                shutil.move(os.path.join(folder, name), os.path.join(symbolsFolder, name))
                symbolCount += 1
        # Unzipped, it is "GE - Dev\GE - Dev.exe", as the shipping zip is
        # "Ghost Engine\": the number is in the zip's name and in
        # Resources\build-version.txt.
        rootName = APP_NAME + DEBUG_MARKER + CHECKOUT_TAG
        with zipfile.ZipFile(zipPath, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
            for directory, _, fileNames in os.walk(folder):
                for fileName in sorted(fileNames):
                    path = os.path.join(directory, fileName)
                    archive.write(path, os.path.join(rootName, os.path.relpath(path, folder)))
    except OSError as error:
        print("dev.py build: could not lay out " + folder + ": " + str(error))
        return False
    print("Development editor " + folderName + ":")
    print("  Folder:  " + folder)
    print("  Symbols: " + symbolsFolder + " (" + str(symbolCount) + " .pdb)")
    print("  Zip:     %s (%d MB, %.0f s)" % (zipPath, os.path.getsize(zipPath) // (1024 * 1024),
                                         time.time() - startTime))
    return True


def read_build_version():
    """The number on version.txt's first line, which a build carries."""
    with open(os.path.join(REPOSITORY_ROOT, "ghost-engine-source", "version.txt"), "r", encoding="utf-8") as handle:
        return handle.readline().strip()


DEBUG_RUNTIME_NAME = r"^(vcruntime\d+d|vcruntime\d+_\d+d|msvcp\d+d(_\d+)?|ucrtbased|concrt\d+d|vccorlib\d+d)\.dll$"


def debug_runtime_dependents(environment, folder):
    """Every image in the folder that names a Debug C runtime (a name ending
    in D.dll: VCRUNTIME140D, MSVCP140D, ucrtbased), which only the Build
    Tools install and nobody may hand out, as "image: names"."""
    found = []
    for directory, _, fileNames in os.walk(folder):
        for fileName in fileNames:
            if not fileName.lower().endswith((".exe", ".dll")):
                continue
            path = os.path.join(directory, fileName)
            completed = run_captured(["dumpbin", "/nologo", "/dependents", path], environment)
            names = re.findall(r"^\s+(\S+\.dll)\s*$", output_of(completed), re.MULTILINE | re.IGNORECASE)
            debugNames = [name for name in names if re.match(DEBUG_RUNTIME_NAME, name, re.IGNORECASE)]
            if debugNames:
                found.append(os.path.relpath(path, folder) + ": " + ", ".join(debugNames))
    return found


# The redistributable C++ runtime the build lays beside the editor and its
# player (the engine's CMakeLists, GHOST_WINDOWS_REDIST_FILES).
RELEASE_REDIST_FILES = ["vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll", "msvcp140_2.dll"]
# What only a runtime with the agent server holds: the header every request
# names its agent in (AgentServer.cpp).
AGENT_SERVER_MARKER = b"X-Ghost-Agent"
# And what only one with the test hooks holds (GHOST_DEBUG_HOOKS).
TEST_HOOKS_MARKER = b"X-Ghost-As-User"


def has_agent_server(runtimeFile, marker=AGENT_SERVER_MARKER):
    """Whether that runtime DLL was built with the agent server, or with
    whatever else the marker names."""
    with open(runtimeFile, "rb") as runtime:
        return marker in runtime.read()


def command_release(arguments):
    """Builds the shipping editor for Windows and packages it (auto-update.md
    D8): Release with the agent server and the test hooks (drive-exports.md D5),
    carrying the Windows player its exports ship, which has neither, configured
    on first use or with --reconfigure in a tree of its own, its folder
    "Ghost Engine <n>" (no " - Dev", so it keeps its data in
    %LOCALAPPDATA%\\Ghost Engine). The folder goes to archive/releases with
    the editor's own .pdb files moved out beside it, "Ghost Engine
    <n>-symbols" (those under Resources stay, for its exports), and is
    zipped there as GhostEngine-<n>-Windows.zip, unzipping to "Ghost Engine".
    The number is version.txt's: step it first (next-version.py). Nothing is
    published: `gh release create` does that (BUILD.md "Windows release")."""
    if not require_windows("release"):
        return 1
    tools, reason = build_tools()
    if tools is None:
        print("dev.py release: " + reason)
        print("  python ghost-engine-source/dev.py doctor")
        return 1
    if not os.path.isfile(os.path.join(REPOSITORY_ROOT, "project-gui", "bend-gui-source", "CMakeLists.txt")):
        print("Fetching BendGUI (git submodule update --init)...")
        if subprocess.run(["git", "-C", REPOSITORY_ROOT, "submodule", "update", "--init", "--recursive"]).returncode != 0:
            print("dev.py release: could not fetch the project-gui submodule (BendGUI, the URL in .gitmodules)")
            return 1
    environment, reason = visual_studio_environment(tools["installation"])
    if environment is None:
        print("dev.py release: VsDevCmd.bat gave no environment: " + reason)
        return 1
    version = read_build_version()
    print("Building Ghost Engine " + version + " for Windows with " + tools["cl"])

    cacheFile = os.path.join(RELEASE_BUILD_DIRECTORY, "CMakeCache.txt")
    if arguments.reconfigure or not os.path.isfile(cacheFile):
        print("Configuring the release build...")
        configure = subprocess.run([tools["cmake"], "-S", REPOSITORY_ROOT, "-B", RELEASE_BUILD_DIRECTORY, "-G", "Ninja",
                                    "-DCMAKE_BUILD_TYPE=Release",
                                    "-DGHOST_OPTIMIZED_EDITOR=OFF",
                                    "-DGHOST_ENGINE_OUTPUT_DIR=" + RELEASE_STAGE_DIRECTORY.replace("\\", "/"),
                                    "-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
                                    "-DCMAKE_MAKE_PROGRAM=" + tools["ninja"].replace("\\", "/"),
                                    "-DCMAKE_C_COMPILER=" + tools["cl"].replace("\\", "/"),
                                    "-DCMAKE_CXX_COMPILER=" + tools["cl"].replace("\\", "/")],
                                   env=environment, cwd=REPOSITORY_ROOT)
        if configure.returncode != 0:
            return configure.returncode
    buildArguments = [tools["cmake"], "--build", RELEASE_BUILD_DIRECTORY, "--parallel"]
    if arguments.keep_going:
        buildArguments += ["--", "-k", "0"]
    build = subprocess.run(buildArguments, env=environment, cwd=REPOSITORY_ROOT)
    if build.returncode != 0:
        return build.returncode

    stagedFolder = os.path.join(RELEASE_STAGE_DIRECTORY, RELEASE_APP_NAME + " " + version)
    if not os.path.isfile(os.path.join(stagedFolder, RELEASE_APP_NAME + ".exe")):
        print("dev.py release: the build left no " + os.path.join(stagedFolder, RELEASE_APP_NAME + ".exe"))
        return 1
    # The build laid the C++ runtime beside the editor and its player (the
    # engine's CMakeLists, auto-update.md D9): without it a game the release
    # exports would not start where the Build Tools are not.
    carriedPlayer = os.path.join(stagedFolder, "Resources", "windows-x64", "GhostPlayer")
    missingRuntime = [os.path.join(folder, library)
                      for folder in (stagedFolder, os.path.join(stagedFolder, "Resources", "GhostPlayer"), carriedPlayer)
                      for library in RELEASE_REDIST_FILES if not os.path.isfile(os.path.join(folder, library))]
    if missingRuntime:
        print("dev.py release: the build laid no C++ runtime here (its configure step warned why):")
        for path in missingRuntime:
            print("  " + path)
        return 1
    # The editor answers agents as the development one does, and the player
    # every game it exports ships answers nobody (drive-exports.md D1, D5).
    editorRuntime = os.path.join(stagedFolder, "ghost-engine-runtime.dll")
    shippedRuntime = os.path.join(carriedPlayer, "ghost-engine-runtime.dll")
    for runtimeFile in (editorRuntime, shippedRuntime):
        if not os.path.isfile(runtimeFile):
            print("dev.py release: the build left no " + runtimeFile)
            return 1
    if not has_agent_server(editorRuntime):
        print("dev.py release: the editor's runtime has no agent server: " + editorRuntime)
        print("  configure again with --reconfigure (GHOST_SHIPPING_AGENT_SERVER)")
        return 1
    if not has_agent_server(editorRuntime, TEST_HOOKS_MARKER):
        print("dev.py release: the editor's runtime has no test hooks: " + editorRuntime)
        print("  configure again with --reconfigure (GHOST_SHIPPING_AGENT_SERVER)")
        return 1
    if has_agent_server(shippedRuntime) or has_agent_server(shippedRuntime, TEST_HOOKS_MARKER):
        print("dev.py release: the player its exports ship has the agent server or its hooks: " + shippedRuntime)
        return 1
    debugDependents = debug_runtime_dependents(environment, stagedFolder)
    if debugDependents:
        print("dev.py release: these need the Debug C runtime, which no other PC has:")
        for line in debugDependents:
            print("  " + line)
        return 1

    # The editor's own .pdb go beside the folder handed out, kept with every
    # version handed out, as a game's export keeps its own (BUILD.md "Windows").
    # Those under Resources stay, as the development editor's do (the user's
    # word, 2026-12-13): every export it makes lays the runtime's and the
    # player's beside the game (sands-engine.md E11).
    os.makedirs(RELEASES_DIRECTORY, exist_ok=True)
    # A shipping editor `run --release` opened holds the folder replaced below.
    stop_checkout_processes(("release",))
    releaseFolder = os.path.join(RELEASES_DIRECTORY, RELEASE_APP_NAME + " " + version)
    symbolsFolder = releaseFolder + "-symbols"
    zipPath = os.path.join(RELEASES_DIRECTORY, "GhostEngine-" + version + "-Windows.zip")
    for oldPath in (releaseFolder, symbolsFolder):
        if os.path.isdir(oldPath):
            shutil.rmtree(oldPath)
    if os.path.isfile(zipPath):
        os.remove(zipPath)
    shutil.copytree(stagedFolder, releaseFolder)
    symbolCount = 0
    for fileName in os.listdir(releaseFolder):
        if fileName.lower().endswith(".pdb"):
            os.makedirs(symbolsFolder, exist_ok=True)
            shutil.move(os.path.join(releaseFolder, fileName), os.path.join(symbolsFolder, fileName))
            symbolCount += 1

    # Unzipped, it is "Ghost Engine\Ghost Engine.exe": the number is in the
    # zip's name and in Resources\build-version.txt, not in a folder a user
    # keeps from one version to the next.
    import zipfile
    with zipfile.ZipFile(zipPath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for directory, _, fileNames in os.walk(releaseFolder):
            for fileName in sorted(fileNames):
                path = os.path.join(directory, fileName)
                archive.write(path, os.path.join(RELEASE_APP_NAME, os.path.relpath(path, releaseFolder)))
    print()
    print("Ghost Engine " + version + " for Windows:")
    print("  Folder:  " + releaseFolder)
    print("  Symbols: " + symbolsFolder + " (" + str(symbolCount) + " .pdb, keep it)")
    print("  Zip:     " + zipPath + " (" + str(os.path.getsize(zipPath) // (1024 * 1024)) + " MB)")
    return 0


def command_verified(arguments):
    """Says whether a check passed on the sources a revision (or the working
    tree) holds, or writes down that it did: verified_trees.py."""
    repository = arguments.repo or REPOSITORY_ROOT
    if arguments.action == "key":
        key = verified_trees.content_key(repository, arguments.rev, arguments.kind)
        print(key or "")
        return 0 if key else 1
    if arguments.action == "record":
        key = verified_trees.record(repository, arguments.kind,
                                    verified_trees.content_key(repository, arguments.rev, arguments.kind))
        print(key or "not recorded: a submodule has changes no commit holds")
        return 0 if key else 1
    key = verified_trees.content_key(repository, arguments.rev, arguments.kind)
    verified = verified_trees.is_verified(repository, arguments.kind, key)
    print(("verified " if verified else "not verified ") + (key or ""))
    return 0 if verified else 1


def command_run(arguments):
    """Opens the newest development build, "GE <n> - Dev" (with --debug the
    newest "GE <n> - Dev Debug"): run-debug.sh's job. Stops this checkout's
    running editor first, so two never fight over the agent port."""
    if not require_windows("run"):
        return 1
    if getattr(arguments, "release", False):
        return run_release()
    debug = getattr(arguments, "debug", False)
    executable = newest_build(debug)
    if executable is None:
        print("No %s build in %s - build one first:" % ("Debug" if debug else "development", BUNDLES_DIRECTORY))
        print("  python ghost-engine-source/dev.py build" + (" --debug" if debug else ""))
        return 1
    stop_checkout_processes()
    forget_checkout_port()
    copy_api_key_into_worktree()
    print("Opening " + os.path.dirname(executable))
    detachedProcess = 0x00000008
    newProcessGroup = 0x00000200
    environment = dict(os.environ)
    environment.pop("GHOST_AGENT_PORT", None)
    subprocess.Popen([executable], cwd=os.path.dirname(executable), close_fds=True, env=environment,
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     creationflags=detachedProcess | newProcessGroup)
    # It takes 9090 when it is free and any port when it is not, and says
    # which in its endpoint file.
    import time
    for attempt in range(60):
        port = checkout_editor_port()
        if port:
            print("Its agent server: 127.0.0.1:%s (GHOST_AGENT_PORT=%s reaches it; dev.py command finds it alone)."
                  % (port, port))
            return 0
        time.sleep(0.5)
    print("It did not answer within 30 s: its log is in " + os.path.join(DATA_DIRECTORY, "work", "logs"))
    return 0


def newest_release():
    """The executable of the highest-numbered "Ghost Engine <n>" folder in the
    checkout's archive/releases (dev.py release), or None."""
    pattern = re.compile("^" + re.escape(RELEASE_APP_NAME) + r" (\d+)$")
    newestExecutable = None
    newestNumber = -1
    try:
        names = os.listdir(RELEASES_DIRECTORY)
    except OSError:
        return None
    for name in names:
        match = pattern.match(name)
        executable = os.path.join(RELEASES_DIRECTORY, name, RELEASE_EXECUTABLE)
        if match is not None and os.path.isfile(executable) and int(match.group(1)) > newestNumber:
            newestNumber = int(match.group(1))
            newestExecutable = executable
    return newestExecutable


def release_editor_port():
    """The agent port of this checkout's shipping editor while one runs on
    the shipping data folder (the tab in front of its window), else "": the
    shell and tabs of a process started from this checkout's archive/releases,
    never a shipping editor installed elsewhere."""
    ours = set(processId for processId, executable in checkout_processes(("release",)))
    tabs = [tab for tab in running_tabs(RELEASE_DATA_DIRECTORY) if tab[0] in ours]
    front = [tab for tab in tabs if tab[2]]
    chosen = front or tabs
    return str(chosen[0][1]) if chosen else ""


def run_release():
    """`run --release`: opens the newest shipping editor of this checkout,
    "Ghost Engine <n>" in archive/releases, as a downloaded one runs: on the
    shipping data folder, %LOCALAPPDATA%\\Ghost Engine (the user's choice,
    2026-12-13), taking 9090 when it is free. Stops this checkout's shipping
    editor first, and refuses while another editor is open on that folder (a
    shipping one installed elsewhere, the user's), since a second launch would
    become a tab of its window. Gives the folder this checkout's API key when
    it has none."""
    import time
    executable = newest_release()
    if executable is None:
        print("No shipping editor in " + RELEASES_DIRECTORY + " - build one first:")
        print("  python ghost-engine-source/dev.py release")
        return 1
    stop_checkout_processes(("release",))
    others = running_tabs(RELEASE_DATA_DIRECTORY)
    if others:
        print("An editor is open on %s (pid %d, port %d), and a launch on that folder would become a tab of "
              "its window: close it first." % (RELEASE_DATA_DIRECTORY, others[0][0], others[0][1]))
        return 1
    copy_api_key_into_window(RELEASE_DATA_DIRECTORY)
    print("Opening " + os.path.dirname(executable) + " on " + RELEASE_DATA_DIRECTORY)
    detachedProcess = 0x00000008
    newProcessGroup = 0x00000200
    environment = dict(os.environ)
    for name in ("GHOST_AGENT_PORT", "GHOST_DATA_DIR"):
        environment.pop(name, None)
    subprocess.Popen([executable], cwd=os.path.dirname(executable), close_fds=True, env=environment,
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     creationflags=detachedProcess | newProcessGroup)
    for attempt in range(60):
        port = release_editor_port()
        if port:
            print("Its agent server: 127.0.0.1:%s (GHOST_AGENT_PORT=%s reaches it; dev.py command --release "
                  "finds it alone)." % (port, port))
            return 0
        time.sleep(0.5)
    print("It did not answer within 30 s: its log is in " + os.path.join(RELEASE_DATA_DIRECTORY, "work", "logs"))
    return 0


def command_stop(arguments):
    if not require_windows("stop"):
        return 1
    kinds = ("release",) if arguments.release else ("daily", "debug", "release")
    if stop_checkout_processes(kinds) == 0:
        print("No editor of this checkout is running.")
    return 0


def window_directory_from(arguments):
    """The named window's data folder, or None (with why) for a name that is not one."""
    name = arguments.name or re.sub(r"[^A-Za-z0-9_-]", "-", os.environ.get("GHOST_AGENT", "")).strip("-") or "beside"
    if not WINDOW_NAME_PATTERN.match(name):
        print("A window's name is letters, digits, - and _ (up to 64): " + name)
        return None, name
    return os.path.join(WINDOWS_DIRECTORY, name), name


def window_editor_copy(windowDirectory, executable):
    """The executable of the window's own copy of the build `executable` is
    in: ghost-engine-workspace/editors/<name>/editor/<the build's folder>,
    copied once and kept while it is that build (a marker beside it names
    the build and its executable's time), made again when the build is newer.
    A build of the checkout replaces its own folder and never this one, so the
    window lives through it."""
    source = os.path.dirname(executable)
    editorDirectory = os.path.join(windowDirectory, "editor")
    target = os.path.join(editorDirectory, os.path.basename(source))
    marker = os.path.join(editorDirectory, "copied-from.txt")
    stamp = "%s\n%d\n" % (source, int(os.path.getmtime(executable)))
    copied = os.path.join(target, os.path.basename(executable))
    try:
        with open(marker, "r", encoding="utf-8") as handle:
            if handle.read() == stamp and os.path.isfile(copied):
                return copied
    except OSError:
        pass
    shutil.rmtree(editorDirectory, ignore_errors=True)
    if os.path.exists(editorDirectory):
        print("Could not remove the window's old copy of the editor: " + editorDirectory)
        return None
    print("Copying " + source + " into the window's folder...")
    shutil.copytree(source, target)
    with open(marker, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(stamp)
    return copied


def command_open(arguments):
    """Opens another editor beside this checkout's, from its own copy of the
    checkout's newest build (window_editor_copy), with a data folder and an
    agent port of its own, and waits until it listens. A
    window is always opened new, never taken over: a name whose window is open
    is refused, and with no name given the default's next free one is used
    (`<name>-2` and on)."""
    import time
    if not require_windows("open"):
        return 1
    windowDirectory, name = window_directory_from(arguments)
    if windowDirectory is None:
        return 1
    running = running_window(windowDirectory)
    if running is not None and not arguments.name:
        # The default name's window is open: a new one takes the next name free.
        defaultName = name
        number = 2
        while running is not None:
            name = "%s-%d" % (defaultName, number)
            windowDirectory = os.path.join(WINDOWS_DIRECTORY, name)
            running = running_window(windowDirectory)
            number += 1
    if running is not None:
        processId, port = running
        print("The window \"%s\" is already open (pid %d, port %d): a new window needs a name no open window has."
              % (name, processId, port))
        return 1
    debug = getattr(arguments, "debug", False)
    if getattr(arguments, "release", False):
        executable = newest_release()
        if executable is None:
            print("No shipping editor in " + RELEASES_DIRECTORY + " - build one first:")
            print("  python ghost-engine-source/dev.py release")
            return 1
    else:
        executable = newest_build(debug)
        if executable is None:
            print("No %s build in %s - build one first:" % ("Debug" if debug else "development", BUNDLES_DIRECTORY))
            print("  python ghost-engine-source/dev.py build" + (" --debug" if debug else ""))
            return 1

    executable = window_editor_copy(windowDirectory, executable)
    if executable is None:
        return 1

    port = window_port(windowDirectory)
    os.makedirs(os.path.join(windowDirectory, "work"), exist_ok=True)
    with open(os.path.join(windowDirectory, "work", "agent-port"), "wb") as handle:
        handle.write(("%d\n" % port).encode("ascii"))
    copy_api_key_into_window(windowDirectory)
    environment = dict(os.environ)
    environment["GHOST_DATA_DIR"] = windowDirectory
    environment["GHOST_AGENT_PORT"] = str(port)
    detachedProcess = 0x00000008
    newProcessGroup = 0x00000200
    process = subprocess.Popen([executable], cwd=os.path.dirname(executable), env=environment, close_fds=True,
                               stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                               creationflags=detachedProcess | newProcessGroup)
    waitSeconds = 30
    for attempt in range(waitSeconds * 2):
        # The process started is the window's shell (editor-tabs-shell.md): the
        # port is its first tab's, an editor of the same data folder.
        answering = answering_pid(port)
        if answering is not None and (answering == process.pid or
                                      answering in [tabProcess for tabProcess, tabPort, isFront
                                                    in running_tabs(windowDirectory)]):
            break
        if process.poll() is not None:
            print("The window ended at once (exit code %d); its log: %s" %
                  (process.returncode, os.path.join(windowDirectory, "work", "logs", "engine_execution.log")))
            return 1
        time.sleep(0.5)
    else:
        print("The window (pid %d) did not answer on 127.0.0.1:%d within %d s; its log: %s" %
              (process.pid, port, waitSeconds, os.path.join(windowDirectory, "work", "logs", "engine_execution.log")))
        return 1
    print("Opened the window \"%s\" from %s (pid %d)." % (name, os.path.dirname(executable), process.pid))
    print("Its data: " + windowDirectory)
    print("Its agent server: 127.0.0.1:%d. Reach it with GHOST_AGENT_PORT=%d, or the MCP tools' attach %d." %
          (port, port, process.pid))
    return open_project_in_window(port, arguments.project) if arguments.project else 0


def command_close(arguments):
    """Closes the named window and every tab in it the way its close button
    does (each going Home first writes back what it holds), ends any that
    has not gone in 15 s, and deletes the window's copy of the editor."""
    if not require_windows("close"):
        return 1
    windowDirectory, name = window_directory_from(arguments)
    if windowDirectory is None:
        return 1
    tabs = running_tabs(windowDirectory)
    if not tabs:
        print("No window \"%s\" is open." % name)
        return 0
    print("Closing the window \"%s\": %s." % (name, ", ".join("pid %d, port %d" % (pid, port)
                                                                  for pid, port, isFront in tabs)))
    answer = agent_request(tabs[0][1], "/command", {"name": "close_window", "args": {"force": True}}, 10)
    if not (isinstance(answer, dict) and answer.get("ok")):
        # An editor from before the tabs, or one that runs without them.
        for processId, port, isFront in tabs:
            run_captured(["taskkill.exe", "/PID", str(processId)])
    for processId, port, isFront in tabs:
        if not wait_for_exit(processId, 15000):
            run_captured(["taskkill.exe", "/F", "/PID", str(processId)])
            wait_for_exit(processId, 5000)
    remove_window_editor_copy(windowDirectory)
    return 0


def remove_window_editor_copy(windowDirectory):
    """Deletes the window's copy of the editor (window_editor_copy), about
    600 MB, once nothing runs from it; its data folder stays."""
    editorDirectory = os.path.join(windowDirectory, "editor")
    if not os.path.isdir(editorDirectory):
        return
    for attempt in range(10):
        shutil.rmtree(editorDirectory, ignore_errors=True)
        if not os.path.exists(editorDirectory):
            print("Deleted the window's copy of the editor.")
            return
        import time
        time.sleep(0.5)
    print("Could not delete the window's copy of the editor (something still holds it): " + editorDirectory)


def command_screenshot(arguments):
    """Saves the running editor's framebuffer through its agent server:
    screenshot-debug.sh's job, waiting up to 30 s for the server to come up so it
    can follow `run` directly. The image is in pixels, the display scale times
    the window points /input takes."""
    import time
    import urllib.request
    port = (os.environ.get("GHOST_AGENT_PORT") or (release_editor_port() if arguments.release else
                                                    checkout_editor_port()) or str(MAIN_CHECKOUT_PORT))
    server = "http://127.0.0.1:" + port
    # Every request names its agent (AgentServer.h). A screenshot only reads, so it
    # is served whoever holds the lock; set GHOST_AGENT to be told apart in the log.
    headers = agent_headers("screenshot-debug")
    output = arguments.output or os.path.join(WORKSPACE_DIRECTORY, "work", "screenshots",
                                              time.strftime("%Y%m%d-%H%M%S") + ".png")
    waitSeconds = 30
    image = b""
    import urllib.error
    for attempt in range(waitSeconds):
        path = "/screenshot?overlay=1" if arguments.overlay else "/screenshot"
        if arguments.game:
            path = "/screenshot?view=game"
        request = urllib.request.Request(server + path, headers=headers)
        try:
            # /screenshot blocks until the render loop serves it, so every request has a timeout.
            with urllib.request.urlopen(request, timeout=3) as response:
                image = response.read()
        except urllib.error.HTTPError as refusal:
            # The server is up and said no (?view=game: the Scene view on show, or no game).
            print("The server refused it (HTTP %d): %s" % (refusal.code, refusal.read().decode("utf-8", "replace")))
            return 1
        except OSError:
            image = b""
        if image:
            break
        if attempt + 1 < waitSeconds:
            time.sleep(1)
    if not image:
        print("No agent server on %s after %d s. Is the app running?" % (server, waitSeconds))
        print("  python ghost-engine-source/dev.py run")
        return 1
    outputDirectory = os.path.dirname(os.path.abspath(output))
    os.makedirs(outputDirectory, exist_ok=True)
    with open(output, "wb") as handle:
        handle.write(image)
    if image[:8] != b"\x89PNG\r\n\x1a\n" or len(image) < 24:
        print("The server answered, but not with a PNG: " + output)
        return 1
    width, height = struct.unpack(">II", image[16:24])
    print("Saved %s (%dx%d pixels)" % (output, width, height))
    return 0


def command_command(arguments):
    """Runs an editor command through the running editor's agent server and
    prints its answer: command-debug.sh's job (editor-commands.md). Exits 0 when
    the command did it, 2 when it answered that it could not, 1 when the request
    failed."""
    import urllib.error
    import urllib.request
    port = (os.environ.get("GHOST_AGENT_PORT") or (release_editor_port() if arguments.release else
                                                    checkout_editor_port()) or str(MAIN_CHECKOUT_PORT))
    server = "http://127.0.0.1:" + port
    headers = agent_headers("command-debug")
    headers["Content-Type"] = "application/json"

    if arguments.list:
        path, body = "/commands", None
    elif arguments.state:
        path, body = "/state", None
    elif not arguments.name:
        print("Name a command, or ask for --list or --state.")
        return 1
    else:
        try:
            commandArguments = json.loads(arguments.args) if arguments.args else {}
        except ValueError as problem:
            print("The arguments are not JSON: %s" % problem)
            return 1
        path = "/command"
        body = json.dumps({"name": arguments.name, "args": commandArguments}).encode("utf-8")

    request = urllib.request.Request(server + path, data=body, headers=headers)
    try:
        # A command that takes time answers when it is done: the server waits
        # up to 60 s, so this waits a little longer.
        with urllib.request.urlopen(request, timeout=70) as response:
            status, answer = response.status, json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as refusal:
        status, answer = refusal.code, json.loads(refusal.read().decode("utf-8") or "{}")
    except OSError:
        print("No agent server on %s. Is the app running?" % server)
        print("  python ghost-engine-source/dev.py run")
        return 1

    if arguments.list:
        for command in answer["commands"]:
            names = ", ".join(command["inputSchema"].get("properties", {}).keys())
            keys = "  [" + command["shortcut"] + "]" if command["shortcut"] else ""
            state = "" if command["available"] else "  (" + command["unavailableReason"] + ")"
            print(command["name"] + "(" + names + ")" + keys + state)
        return 0

    print(json.dumps(answer, indent=2, ensure_ascii=False))
    if status != 200:
        return 1
    if path == "/command" and not answer.get("ok", False):
        return 2
    return 0


def main():
    if hasattr(sys.stdout, "reconfigure"):
        # Line-buffered: a line printed before a child process runs is shown before its output.
        sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
    parser = argparse.ArgumentParser(prog="dev.py", description="Ghost Engine's Windows development loop.")
    commands = parser.add_subparsers(dest="command")
    doctor = commands.add_parser("doctor", help="check the toolchain and this checkout")
    doctor.add_argument("--scratch", help="directory for the sample build (default: the system temp)")
    doctor.add_argument("--keep", action="store_true", help="keep the sample build's directory")
    build = commands.add_parser("build", help="configure if needed, then build the development editor "
                                              "(optimised, \"GE <n> - Dev\")")
    build.add_argument("--reconfigure", action="store_true", help="re-run the configure step first")
    build.add_argument("--keep-going", action="store_true", help="build every file that can be, past failures")
    build.add_argument("--debug", action="store_true",
                       help="the Debug tree instead, for the debugger: \"GE <n> - Dev Debug\" "
                            "(editor-performance.md M4)")
    release = commands.add_parser("release", help="build the shipping editor, \"Ghost Engine <n>\", and zip it "
                                                  "into archive/releases")
    release.add_argument("--reconfigure", action="store_true", help="re-run the configure step first")
    release.add_argument("--keep-going", action="store_true", help="build every file that can be, past failures")
    run = commands.add_parser("run", help="open the newest development build")
    run.add_argument("--debug", action="store_true", help="the newest Debug build instead (build --debug)")
    run.add_argument("--release", action="store_true",
                     help="the newest shipping editor in archive/releases (release), on its own data folder")
    stop = commands.add_parser("stop", help="close this checkout's running editors, its windows too")
    stop.add_argument("--release", action="store_true", help="only its shipping editor (run --release)")
    openWindow = commands.add_parser("open", help="open a new editor window beside this checkout's, "
                                                  "with a data folder and an agent port of its own")
    openWindow.add_argument("name", nargs="?", help="the window's name, one no open window has (default: GHOST_AGENT's, "
                                                   "else \"beside\", -2 and on when that one is open)")
    openWindow.add_argument("--project", help="a project directory to open in it")
    openWindow.add_argument("--release", action="store_true",
                            help="from a copy of the newest shipping editor (release) instead")
    openWindow.add_argument("--debug", action="store_true",
                            help="from the newest Debug build (build --debug)")
    closeWindow = commands.add_parser("close", help="close a window `open` opened")
    closeWindow.add_argument("name", nargs="?", help="the window's name (default: as `open`)")
    screenshot = commands.add_parser("screenshot", help="save the running editor's screen")
    screenshot.add_argument("output", nargs="?", help="where to write the PNG")
    screenshot.add_argument("--release", action="store_true", help="of this checkout's shipping editor (run --release)")
    screenshot.add_argument("--overlay", action="store_true",
                            help="with what the editor draws over the frame (glow, agent cursor, status dot)")
    screenshot.add_argument("--game", action="store_true",
                            help="the Game view's picture alone, as the game drew it, at its target's pixels")
    command =commands.add_parser("command", help="run an editor command (--list, --state)")
    command.add_argument("name", nargs="?", help="the command's name")
    command.add_argument("args", nargs="?", help="its arguments as a JSON object")
    command.add_argument("--list", action="store_true", help="every command, its keys and whether it can run now")
    command.add_argument("--state", action="store_true", help="what get_state answers")
    command.add_argument("--release", action="store_true", help="in this checkout's shipping editor (run --release)")
    verified = commands.add_parser("verified", help="whether a check passed on these sources, or record that it did")
    verified.add_argument("action", choices=["check", "record", "key"])
    verified.add_argument("kind", nargs="?", default="engine-build", help="engine-build, sands-tests, sands-module")
    verified.add_argument("--repo", help="the repository (default: this checkout)")
    verified.add_argument("--rev", help="a revision (default: the working tree)")
    arguments = parser.parse_args()
    handlers = {"doctor": command_doctor, "build": command_build, "release": command_release, "run": command_run,
                "stop": command_stop, "open": command_open, "close": command_close,
                "screenshot": command_screenshot, "command": command_command,
                "verified": command_verified}
    if arguments.command not in handlers:
        parser.print_help()
        return 1
    return handlers[arguments.command](arguments)


if __name__ == "__main__":
    sys.exit(main())
