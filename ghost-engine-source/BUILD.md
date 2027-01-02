# Building and exporting Ghost Engine

Five scripts in this folder cover the day to day, each runnable from any
working directory: `export-debug.sh` builds the development bundle,
`run-debug.sh` opens it, `screenshot-debug.sh` grabs its screen through the
agent server, `pixels-debug.py` reads colours off that screen,
`export.sh` packages a distributable build (Release, pruned, signed). `macos-sdk.sh` is not run on its own — the two scripts that configure
source it for SDK detection.

On Windows the loop is one Python tool, `dev.py` (see "Windows" below):
`dev.py doctor` checks the toolchain, `build`, `run` and `screenshot` do what the
three bash scripts do. The bash scripts are the macOS loop and are not used there.

## Version

A single whole number, counting up: the first line of `version.txt` in this
folder. Both bundles draw from it, so a number identifies one build regardless of
which of the two produced it. Below it is `branch: <name>`, the branch the
checkout was on when that number was taken (`git branch --show-current`; a
detached HEAD is `detached at <commit>`, a checkout git cannot read `unknown`), so
a committed number says where it was counted. Everything that reads the number
reads the first line alone: CMakeLists.txt, both bump scripts and export.sh.

A build carries the number and never steps it. A new number is taken before
the build that is to carry it, by `next-version.py` (`python
ghost-engine-source/next-version.py`, `python3` on a Mac; the
`increase-version` skill): it writes the next number and the branch line, LF
and no BOM. `new-version`, `merge-to-master` and `export.sh` take one that way;
a build without one replaces the bundle its number already named.

`bump-version.sh` runs as the build's last step: it reads `version.txt`,
stamps the number into the bundle that was just produced
(`CFBundleShortVersionString` and `CFBundleVersion`, which is what Finder's Get
Info shows) and into `Resources/build-version.txt`, which the editor shows as
Version in Home's settings and `get_state` answers as `editor.version`
(`Constants::BuildVersion`; `export.sh` writes the export's own there), and renames the bundle after it — `GE 7 - Dev.app`,
`Ghost Engine 6.app` — replacing the previously numbered one. The development
bundle is linked inside the build tree (`cache/ghost-engine/bundles/`) and
moved to the checkout's ghost-engine-workspace/export as it is renamed, and a worktree's carries the worktree's
folder name after the marker: `.claude/worktrees/sands` builds `GE 7 - Dev
(sands).app`, and a sibling from before, `../project-engine-sands`, the same,
less the main checkout's name and a dash, so checkouts never replace each
other's. From 2026-12-05 to 06 it went to Desktop/project-engine/exports, and to the Desktop itself before: a checkout's next
build sweeps its numbered bundles from there too, and `dev.py` and
`run-debug.sh` still run one there until then. The name is also what tells the app
which build it is: a bundle carrying ` - Dev` uses the repository workspace
named by its `Resources/development-workspace.txt`. Beside it the Debug build
writes `Resources/build-branch.txt` (`write-build-branch.cmake`, before the
rename): the git branch the checkout was on, or `detached at <commit>`, which
the editor shows to the right of its status dot.

On Windows the same step is `bump-version.cmake`, run with `cmake -P` (a Ninja
POST_BUILD there has no shell that could run a `.sh`): the application is a
folder rather than a bundle, `GE 7 - Dev/` holding `GE -
Dev.exe`, so it renames the folder (into the checkout's `archive/releases`,
beside the shipping editor, since 2026-12-13; `ghost-engine-workspace/export`
before, as on macOS), and there is no Info.plist to stamp: the number goes
into `Resources/build-version.txt` alone. It
leaves `version.txt` as it found it. A previous
numbered folder that cannot be deleted — its editor is still running — fails the
build naming that folder; the folder just built can be renamed even with a file
inside it open.

Because the rename takes the linker's output away, every build relinks.
Nothing keeps a fixed path, so
`ghost-engine-source/run-debug.sh` opens whichever development bundle is current
(and `.claude/launch.json` runs that script).

Because the counter is a tracked file, a number taken leaves it modified —
commit it with the work that produced it. `EXPORT_VERSION` overrides the stamped
number for a one-off export without touching the counter.

## Requirements

- macOS with **Xcode** installed and selected (`xcode-select -p` must point into
  `Xcode.app`, not `CommandLineTools`).
- CMake 3.20+ (Jolt Physics' own CMake asks for it).

On Windows: 64-bit Windows 10 1903 or newer, a GPU with OpenGL 4.6, the Visual
Studio 2022 Build Tools with the C++ toolset, the Windows 11 SDK and the CMake component (which brings cmake and ninja), a
CPython 3.8+ as `python`, and long paths enabled. "Windows" below has the
commands. The runtime is built for AVX2 and FMA, as Jolt Physics is, so the editor and every game it exports need a processor
that has them (Intel since 2013, AMD since 2015): one started on an older
processor says so in a box and ends (`Infrastructure/CpuCheck.h`;
`GHOST_PRETEND_OLD_CPU=1` shows the box on any machine).

Running the editor has a requirement of its own: a scene's behaviours are C++
the editor compiles as it runs (see "Behaviours" below), so the machine that
runs it needs clang++ and a macOS SDK — Xcode, or just the Command Line Tools.
Without them a scene still loads and draws, with its behaviours off.

Nothing else is installed by hand: EnTT, nlohmann_json, glm, glfw and miniaudio
are pulled by CMake's FetchContent on the first configure.

## Build files

| File | Defines |
| --- | --- |
| `CMakeLists.txt` (root) | The project, the fetched dependencies, the MSVC runtime and flags, and the modules below. |
| `ghost-engine-source/src/Plugins/glad/CMakeLists.txt` | `glad`, the vendored GL loader. Linked by nothing: its directory is the include path, and `glad.c` is compiled into the runtime. |
| `bend-gui/bend-gui-source/CMakeLists.txt` | `bend-gui`, from the bend-gui submodule (github.com/nurdiloyd/bend-gui): with `BEND_GUI_HOSTED` ON, which the root sets, an OBJECT library the editor alone links — its sources, the headers it exposes, its fonts, and where its vendored stb headers are. |
| `ghost-engine-source/CMakeLists.txt` | The runtime, `ghost-engine-api`, `ghost-player-main`, `GhostPlayer` and `GhostEngine`, the application bundle. |
| `ghost-engine-source/copy-project-sdk.cmake` | The POST_BUILD step that copies the SDK a project's module is compiled against. |
| `ghost-engine-source/bump-version.sh`, `bump-version.cmake` | The build's last step, naming the bundle for the number, on macOS and on Windows (see "Version"). |
| `ghost-engine-source/next-version.py` | Steps the number before a build that is to carry a new one (see "Version"). |
| `ghost-engine-source/GhostEngine.rc.in`, `GhostEngine.manifest`, `assets/GhostEngine.ico` | Windows only: the icon and version block, and the UTF-8, long-path manifest of each executable. |
| `ghost-engine-source/export-debug.sh` | Configures (first use or `--reconfigure`) and builds the Debug tree. |
| `ghost-engine-source/dev.py` | Windows only: `doctor`, `build`, `run`, `stop`, `open`, `close`, `screenshot`, `command`. |
| `ghost-behaviour-sdk-check` (in `ghost-engine-source/CMakeLists.txt`) | Compiles `src/Runtime/Behaviour/GhostBehaviour.h` alone, with no include directory but its own, so the header behaviours are compiled against cannot grow an engine include. The editor depends on it. |

`ghost-engine-source/CMakeLists.txt` builds two targets: `ghost-engine-runtime`,
a SHARED library from `src/Runtime/`, and the editor bundle from `src/Editor/`
which links it. The library is shared so that the editor, a game module and a
player all share one copy of its static state; the dylib is copied into
`Contents/Frameworks` and found through an `@executable_path/../Frameworks` rpath
(on Windows the DLL sits beside the executable, which is where the loader looks).
`glad.c` and GLFW are compiled or linked into the runtime and nowhere else, and
their include directories are passed on PUBLIC: anything that links the engine
links **the runtime**, never the runtime's own dependencies — a second GLFW
knows nothing of the window the runtime made, and a second glad is a GL table
nobody loaded. GLFW is built with its own DLL switch on Windows
(`_GLFW_BUILD_DLL`, the top level's CMakeLists), so the runtime DLL exports its
functions, as a dylib does on macOS. BendGUI's objects are compiled into the
editor and nowhere else: its GLFW calls go to the runtime's
copy (`GLFW_DLL` on Windows, the import side) and its GL calls to the runtime's
glad table. The runtime compiles its own stb_truetype and stb_image, static to
`Font.cpp` and `TextureLoader.cpp`, from BendGUI's vendored headers
(`BEND_GUI_STB_DIR`), so the two copies never meet. Sources are collected with
`file(GLOB ... CONFIGURE_DEPENDS)`; a file that is one platform's half of
something (`ProcessPosix.cpp`/`ProcessWin32.cpp`, the `.mm` files and their
Windows twins) is taken out of the glob and added back for its platform.
The path tracer's halves are chosen by
`GHOST_RAY_TRACING_BACKEND`: `metal` on macOS (`RayTracingServiceMacOS.mm`,
`PathTracerMetal.mm` and `FrameInterpolationMetal.mm`, compiled with `-fobjc-arc
-Werror=unguarded-availability-new`, and the runtime links
MetalPerformanceShaders, MetalFX and IOSurface), `none` elsewhere
(`RayTracingServiceNone.cpp`, `PathTracerNone.cpp`, `FrameInterpolationNone.cpp`). The Metal kernels are
source strings compiled when the app starts (MSL 3.0), so no Metal toolchain
is needed to build.

Every Mac build runs on macOS 26 and later, and on nothing earlier: the root CMakeLists sets `CMAKE_OSX_DEPLOYMENT_TARGET` to
26.0 when nothing else does, `export.sh` passes 26.0, and the editor builds
every project's module with `-mmacosx-version-min=26.0`
(`DeveloperTools::DeploymentTarget`). So an API of macOS 26 is called without
an `@available` guard, and the `.mm` files' `-Werror=unguarded-availability-new`
stops anything newer at build time.

Every macOS build makes the runtime twice:
`ghost-engine-runtime`, which the editor runs, and
`ghost-engine-runtime-development`, the same sources with the agent server
and its token (`GHOST_AGENT_SERVER`, `GHOST_AGENT_TOKEN`), under the same file
name in `development-runtime/`. In a Debug build the editor's runs at `-O0`
and the development one at `-O2` with the asserts kept, and `GhostPlayer.app`
carries the development one, so a game a Debug editor exports runs an
optimised engine and can be measured through its agent server. In a Release build `GhostPlayer.app` carries the editor's own, the
shipping runtime with no server code, and the development one is carried
beside it in `Resources/development-runtime/`, swapped in by a development
export. The Windows cross-build makes both DLLs in its one Release tree; the
development one lands in `Resources/windows-x64/development-runtime/`. The
test hooks (`X-Ghost-As-User`, `set_path_tracing_debug`) are
`GHOST_DEBUG_HOOKS`, in every editor with the agent server and in no export. Five runtime files are optimised in every
build: `Atmosphere.cpp`, the physical sky's tables, which a scene builds
whenever its sun changes (943 ms at -O0, 70 at -O2; 80 since the aerial
perspective's table), `SpecularAlbedo.cpp`,
the table the tracer's kernels are compiled with (167 ms at -O0, 20 at -O2),
`GroundLayerMarkPairs.cpp`, a ground layer's marks paired for the GPU a chunk
at a time (13 ms of a frame at -O0),
`GroundLayerStraight.cpp`, its texels straightened for its round edge (E57),
and `HeightfieldFine.cpp`, a heightfield's fine window baked for the GPU
(E58). That list (`set_source_files_properties` in the engine's CMakeLists)
is for every compiler CMake does not call MSVC. Of the two it does, clang-cl
builds the Windows half on a Mac, a Release tree that is `/O2` throughout, and
cl.exe refuses `/O2` beside a Debug tree's `/RTC1` (D8016): so in a Windows
Debug tree a file that must not run unoptimised turns the run-time checks off
and the optimiser on for its own functions, with two pragmas round them, as
`GroundLayerStraight.cpp` does (2.5 ms a chunk of texels
without them, 1.6 with, 0.56 at `/O2`) and `HeightfieldFine.cpp` (23.1 ns a
texel baked without them, 5.4 with, 5.3 at `/O2`, in a window written whole),
and the other three run there as that tree compiles them. Configuring a Mac with
`-DGHOST_RAY_TRACING_BACKEND=none` builds the half Windows builds, which is how
a Mac checks that it still compiles.

`ghost-player-main` is the other half of that: a static library holding the
`main()` a shipped game links, which boots the runtime, activates the one game it
was linked with and runs the loop. A game project builds an application out of its
own sources plus this; `Cities.app` is one. `GhostPlayer` is the other: the
engine links that same `main()` with a `GhostCreateGame` that opens whatever
module the project inside its bundle names, from its own `Contents/PlugIns/`
(`src/Player/ModulePlayerGame.cpp`), and the editor's build copies the bundle it
produces into its own `Contents/Resources`, which is what an exported project is
a copy of. That copy is only linker-signed, so an export signs the finished
bundle itself.

A game is a MODULE, not a library the editor links, and it is not built here: the
editor builds a project's module itself (below), against the SDK in its bundle —
or a project whose manifest names a `build` of its own adds this directory to
that build with `GHOST_ENGINE_BUILD_EDITOR` off and compiles against
`ghost-engine-api`. Either way the module links with `-undefined dynamic_lookup`
on macOS, or against `ghost-engine-runtime.lib` on Windows. Its engine symbols bind to the runtime the
editor has already loaded, which is what keeps one copy of the runtime's statics
in the process. The editor opens the module a project's manifest names, and
nothing else: there is no folder of games to scan and no catalog to be in. On
Windows a DLL cannot leave symbols undefined, so `ghost-engine-api` links the
runtime's import library there instead.

The dependency runs one way: the application links the runtime and bend-gui's
objects, the runtime holds glad and GLFW, bend-gui includes glad, GLFW and glm
and calls the runtime's copies, and nothing in bend-gui knows the engine
exists. A player links the runtime alone.
The game module is the one exception in the other direction: it compiles against
engine headers, and the engine names it in exactly one place. Each module owns its own
include directories and assets, so adding a file or an asset to one of them is an
edit in that module's CMakeLists, not in the root one.

## Development build

Both build trees live under `ghost-engine-source/cache/`, which is ignored by git
and safe to delete at any time.

```bash
./ghost-engine-source/export-debug.sh
```

The script configures the Debug tree on first use and builds; `--reconfigure`
re-runs the configure step, which a changed macOS SDK needs. What it runs, for when you want the pieces by hand:

```bash
cmake -S . -B ghost-engine-source/cache/ghost-engine -DCMAKE_BUILD_TYPE=Debug -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_OSX_SYSROOT="$(xcodebuild -version -sdk macosx Path)"
```

Neither argument is decoration. `CMAKE_OSX_SYSROOT` keeps the build off the
CommandLineTools SDK that `xcrun --show-sdk-path` can hand back even while Xcode
is selected, which breaks linking against every system framework (see
Troubleshooting); `CMAKE_POLICY_VERSION_MINIMUM` is what lets glm 0.9.9.8, whose
CMakeLists still asks for CMake 3.2, configure at all. Then build:

```bash
cmake --build ghost-engine-source/cache/ghost-engine -j 10
```

That writes `ghost-engine-workspace/export/GE <n> - Dev.app`. VS Code's default build task runs
`export-debug.sh`. To run the app:

```bash
./ghost-engine-source/run-debug.sh
```

It opens the newest numbered bundle and quits a running instance first —
LaunchServices fails with `error -600` if the app is still dying.

**A new source file needs no reconfigure.** Both modules collect their sources
with `file(GLOB ... CONFIGURE_DEPENDS)`, so the build checks the globbed
directories first (`Re-checking globbed directories...`) and regenerates when a
file came or went. `--reconfigure` is still the fix for a changed macOS SDK.

## Windows

The editor builds, opens, builds a project's game with MSVC, plays it, answers
the agent server and exports it as a standalone player; what is the Mac's alone
is path tracing, frame interpolation, updating itself and an export for a Mac.
The toolchain is MSVC from the Visual Studio 2022 Build Tools, with Ninja; nothing is on PATH, `dev.py` finds it all
through `vswhere.exe` (or `GHOST_VC_INSTALL_DIR`). Installing it, elevated:

```powershell
winget install --id Microsoft.VisualStudio.2022.BuildTools --override "--passive --norestart --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add Microsoft.VisualStudio.Component.VC.Tools.x86.x64 --add Microsoft.VisualStudio.Component.Windows11SDK.26100 --add Microsoft.VisualStudio.Component.VC.CMake.Project"
reg add HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t REG_DWORD /d 1 /f
```

The three components are named because the workload alone carries no compiler.
Add the English language pack in the Visual Studio Installer, or cl's messages
follow the system's language.

`LongPathsEnabled` is not enough for cl.exe, which still keeps to 260
characters a path: a deeper object fails with `C1083: Cannot open compiler
generated file: '': Invalid argument`. The build tree's longest path is about
185 characters below the checkout's folder (an object of the `windows-x64`
sub-build), so keep the repository near the drive's root (`C:\Dev\ghost-engine`)
and a worktree's name short: `.claude/worktrees/<name>` there leaves a name about
35 characters. Then, from any directory:

```bash
python ghost-engine-source/dev.py doctor                 # every toolchain fact, and a sample DLL build
python ghost-engine-source/dev.py build [--reconfigure]  # configure if needed, then build (optimised)
python ghost-engine-source/dev.py run                    # open the newest "GE <n> - Dev" folder
python ghost-engine-source/dev.py screenshot [out.png]   # the agent server's /screenshot
python ghost-engine-source/dev.py command <name> [args]  # an editor command (--list, --state)
python ghost-engine-source/dev.py stop                   # close this checkout's editor
python ghost-engine-source/dev.py open <name> [--project <dir>]  # another window, its own data and port
python ghost-engine-source/dev.py close <name>           # close that window
python ghost-engine-source/dev.py build --debug          # the Debug tree, for the debugger (below)
python ghost-engine-source/dev.py release                # the shipping editor, zipped ("Windows release")
python ghost-engine-source/dev.py run --debug            # open it; `open <name> --debug` a window of it
python ghost-engine-source/dev.py run --release          # open the shipping editor (below); `--release` on open, stop, command, screenshot
```

`open` runs the same build as a second process with
`GHOST_DATA_DIR=ghost-engine-workspace/editors/<name>/` and `GHOST_AGENT_PORT`
from 9100 (kept in that folder's `work/agent-port`), and waits until it answers:
a window with its own log, project list, module cache, trust and Play saves,
for every session that needs an editor, since one already open is never driven
(CLAUDE.md, "ALWAYS AN EDITOR OF YOUR OWN"). It is always a
new window, never one already open: a name whose window is open is refused,
and with no name the default's next free one is used (`<name>-2` and on). `build`, `run`
and `stop` close the windows too, since they run the same build.

A `build` that succeeds in the main checkout on `master` keeps the Desktop's
shortcut to the master editor: every `GE <n> - Dev.lnk` there is deleted and
one is made for the new folder (`refresh_desktop_shortcut`). A worktree's build,
or the main checkout on another branch, leaves it alone.

On Windows the development editor `build` makes is OPTIMISED
(the user's choice of 2026-12-10: the Debug
build cost 2 to 27 times its work a frame): a tree of its own,
`ghost-engine-source/cache/optimized`, configured `-DCMAKE_BUILD_TYPE=Release
-DGHOST_OPTIMIZED_EDITOR=ON`, so the shipping editor's compiler options with
the agent server and the Debug build's test hooks compiled in, into
`archive\releases\GE <n> - Dev (<name>)\`, at the number
`version.txt` holds, laid out as `release` lays the shipping editor out
(the user's word, 2026-12-13): `build` moves its own `.pdb` out into
`GE <n> - Dev (<name>)-symbols\` beside it and zips the folder as
`GE <n> - Dev (<name>).zip` (about 70 MB, 8 s), taking the previous build's
three away. Like the shipping folder it keeps the `.pdb` under
`Resources\`, which every export it makes lays beside the game
(which Sands' symbols bucket keeps); nothing of it is
published. Every command, MCP tool and test drives it. What it
builds a project's module with follows from it: `/MD` at iterator-debug level
0, its own C runtime (`ProjectBuilder`), so a module a Debug editor built is
built again in it. It carries the Windows player and its Windows exports ship
that one, never its own runtime, whose server asks for no token; configuring
it without that player is an error. A `build` is recorded as the checkout's
build (`verified_trees.py`) and, on master in the main checkout, keeps the
Desktop's shortcut. Its first build is a full one, the carried player's
Release sub-build included. `assert` and the Debug C runtime's checks are not
in it, and a debugger sees optimised code: for that, `build --debug`.

`build --debug` builds the Debug tree, `ghost-engine-source/cache/ghost-engine`,
configured `-DCMAKE_BUILD_TYPE=Debug`, into
`archive\releases\GE <n> - Dev Debug (<name>)\` beside it, neither zipped nor
without its symbols: the
same development editor, unoptimised, with checked iterators and the Debug
C runtime. It stops only a Debug editor of the checkout, is not recorded and
leaves the shortcut alone; `run --debug` and `open <name> --debug` run it.
A Mac's development build is still Debug (`export-debug.sh`).

`build` takes the compiler environment from `VsDevCmd.bat` each time and
configures its tree with `-G Ninja -DCMAKE_POLICY_VERSION_MINIMUM=3.5` and
cl.exe named explicitly. `--keep-going` builds past failures, to list every
one. The output is `archive\releases\GE <n> - Dev\`: the executable,
`ghost-engine-runtime.dll` beside it, `Resources/` (what `Contents/Resources`
holds on macOS, with `GhostPlayer/` in place of `GhostPlayer.app` and the
runtime's import library in `sdk/lib/`) and `PlugIns/`. Every executable is a
GUI one, so no console window opens.

Every Windows editor that is not Debug, the optimised development one and
the shipping one (`release`) alike, has the toolset's redistributable C++
runtime (`vcruntime140.dll`, `vcruntime140_1.dll`, `msvcp140.dll`,
`msvcp140_1.dll`, `msvcp140_2.dll`) beside its executable and beside its own
`Resources/GhostPlayer/`: each loads the DLLs it was
linked against, not whatever `System32` holds, so what is tried in the
development editor is what a release runs. The configure step finds them as
it finds the Windows player's (VsDevCmd's `VCToolsRedistDir`, else the newest
beside cl.exe, else `-DGHOST_WINDOWS_REDIST_DIR=`), says "Carrying the C++
runtime beside the editor", and warns when they are not there. The Debug
editor has none: it imports the Debug runtime, which comes only with the
Build Tools.

Windows traps:

- **Stop the editor before building.** A running program's files cannot be
  overwritten or deleted, so the POST_BUILD copy into its folder and the
  removal of the previous numbered folder fail while it runs. `build` and `run`
  stop this checkout's editor first (found by its folder in the checkout's archive/releases, other
  worktrees' left alone). An Explorer window or a debugger inside that folder,
  or a `GhostPlayer.exe` started by hand from `Resources/`, holds it the same way.
- **The player's runtime follows the runtime, not the player.** The runtime
  DLL is copied into `player/GhostPlayer/` by its own link step as well as by
  the player's. `GhostPlayer.exe` links the import library, which the linker
  leaves alone when the exports have not changed, so a build that changed
  only the runtime's insides did not link the player again and its folder
  kept the old DLL. An export then carried a runtime older than its module,
  and a game whose module was built for a newer `GHOST_MODULE_ABI_VERSION`
  stayed on its splash (its log: "Module was built against engine ABI").
  Compare the two files' hashes when an export behaves like an older engine.
- **One C runtime.** Every image uses the dynamic CRT
  (`CMAKE_MSVC_RUNTIME_LIBRARY`, `/MDd` in Debug), because strings, smart
  pointers and vtables cross between the editor, the runtime and a module.
- **An export's images.** An export encodes every image its project's
  mesh files embed into `texture-cache` beside the bundled project, which its player reads before it encodes
  anything itself: a first start waits for none. The folder is as large
  as the images are once block compressed (Sands: 720 MB); a project's
  manifest says `"exportEncodesTextures": false` to leave them out. A
  colour map is encoded BC7 where BC1 shows and the player's driver
  takes it (every Windows player). The exported
  models then carry, in place of each image the folder holds, its key
  alone (32 bytes, E118 b): Sands' models went from 461 MB to 72 MB, its
  export from 696 MB to 304 MB zipped. `"exportKeepsModelImages": true`
  keeps the images in them, for a game that reads them itself.
- **An export's programs.** An export carries the shader programs the
  editor drew the game with, a file each in `gl-programs` beside the bundled
  project (Sands: 32 or so, 1.3 MB; `GLProgram::FilesOfProgramsInUse`), and
  its player compiles them from its first second, behind its splash, several
  at a time: on a machine that has never run the game a driver has all of
  them to compile, and without them each was compiled where it was first
  drawn, with the window held ("Verifying"'s driver paragraph, below). The
  game is drawn under the export's screen until its picture has settled, a
  minute at most, so an editor that has just opened a project ships them all;
  one that is minimised draws nothing and ships what it has. The log says how
  many (`[Build] The export carries N of the game's programs`), and whether
  the ground's own is among them. A Windows export from a Mac carries none.
- **What an export ships.** The Debug CRT (`VCRUNTIME140D.dll`,
  `MSVCP140D.dll`, `ucrtbased.dll`) is installed only by the Build Tools and
  may not be redistributed, so a PC without them cannot start the Debug
  editor's own player. The Debug build therefore builds the engine's Windows
  half again, Release (`/MD`), with the same cl.exe, in
  `cache/ghost-engine/windows-x64/` (an ExternalProject, as the Mac's
  cross-build below; the first build compiles the runtime twice more, the
  shipping one and the development one, and every later build asks it to
  build), and carries it in `Resources/windows-x64/`: `GhostPlayer/` with the
  toolset's redistributable `vcruntime140.dll`, `vcruntime140_1.dll`,
  `msvcp140.dll`, `msvcp140_1.dll` and `msvcp140_2.dll` beside it (from
  VsDevCmd's `VCToolsRedistDir`, else the newest `VC/Redist/MSVC/<version>/`
  beside cl.exe, else `-DGHOST_WINDOWS_REDIST_DIR=`), `sdk/lib/` with that
  runtime's import library, `development-runtime/`, and
  `development-tools/ghost-agent.exe`, the MCP server an export with the
  agent server carries in its `.claude/` (a console program linking no runtime, with the
  C++ runtime static). An export builds the
  module for it (`ProjectBuilder::Target::WindowsX64`: `/MD`,
  `_ITERATOR_DEBUG_LEVEL=0`) and copies that player, so its folder runs on any
  64-bit Windows 10 or later, the UCRT being Windows' own. One whose
  project asks for the agent server ("Dev and prod", below) swaps in the
  development runtime. `GHOST_WINDOWS_PLAYER=OFF` builds none, and
  an export then falls back to the Debug player, which runs only where the
  Build Tools are (the Export status line says so). Check an export with
  `dumpbin /dependents`: no name in it ends in `D.dll`. The Release kit is
  built with debug information (`/Z7`, `/DEBUG /OPT:REF /OPT:ICF`), and an
  export lays the `.pdb` files of the player, its runtime and the module in
  `<export>-symbols/` beside itself, never inside: keep that folder with every
  version handed out. A game that crashes leaves `crashes/crash-*.dmp` and
  `.txt` in its data folder (`CrashReports`), the `.txt` with the machine in it
  (`CrashReports::NoteFact`: the build, Windows, the processor, the GPU and its
  driver, the memory) and a C++ exception's own words; the next start keeps
  the log of the run that crashed beside them as `crash-*.log.txt`, and a game
  may say so on its title (`CrashReports::ReportOfLastRun`,
  `SystemDialog::OpenFolder`). `GHOST_CRASH_TEST=300` makes one on purpose
  after 300 frames, `"300 throw"` by an exception nothing catches. A game that
  draws no frame for fifteen seconds, and whose window answers nobody, leaves
  the same two files as `hang-*` while it stands (`CrashReports::WatchFrames`;
  `"300 hang"` stands still for thirty), named `-went-on` when it comes out of
  it and ends as it should. `python
  ghost-engine-source/crash-address.py <image> <export>-symbols <offset>`
  turns the `.txt`'s module and offset into a function and a line.
  What a player must say with no window or no game, it says in Windows' own
  dialog (`SystemDialog`: no OpenGL 4.6 core, a module that is missing or of
  another build, a save that could not be written), under the game's name,
  and nothing once the session is ending. The box about OpenGL names the
  computer's graphics cards and their drivers (`GraphicsCards`), and the log
  their hardware ids too, since such a start leaves no crash report;
  `GHOST_PRETEND_OLD_GL=1` shows it on any machine.
- **A shipped game's failures sent to its makers** (`ReportSender`), where the
  manifest names an address: `"crashReportsTo": "https://<key>@<host>/<project>"`,
  a Sentry project's DSN, which is no secret. Without one nothing is ever
  sent. A crash or a hang goes as its minidump with the `.txt` and the log
  beside it; a start the game itself refuses (no OpenGL of the version it
  needs, its files not opened) as an event with the log, while its box is up,
  since such a game has no next start to send from. A dev export sends
  unasked, at its next start, before the window is made, every report that has
  not arrived. A prod one asks: in the box of a refused start, in one before
  anything else where the last run died before its first picture (the report's
  `Stage: starting`), and for any other crash on the game's own title
  (`CrashReports::ReportOfLastRun`, `ReportSender::Send`). The home folder's
  path, which has the user's name in it, is taken out of the words and the
  log, and the name written over with stars in the dump that goes. A report that arrived has an empty `.sent` beside it. A run with
  `GHOST_DATA_DIR` set sends nothing, being somebody's test;
  `GHOST_CRASH_REPORTS_TO=http://key@127.0.0.1:<port>/1` sends any run's to an
  address of one's own, and `GHOST_CRASH_REPORTS_ASK=1` has a dev export ask as
  a prod one does. What is sent is read with the build's symbols, so
  the `.pdb` files of a version handed out, and its `.exe` and `.dll` files,
  are given to the same service.
- **A shipped player on its machine** (`src/Player/PlayerSystem`) asks
  a laptop with two GPUs for the fast one (`NvOptimusEnablement`,
  `AmdPowerXpressRequestHighPerformance`, exported by its `.exe`, as the
  editor's own `.exe` exports them from `src/Editor/main.cpp`), keeps the
  display awake while its window is in front, draws thirty frames a second at
  most while it is minimised, and, when Windows ends the session, has its
  game saved (`GameHost::SaveActiveGame`) first. For trying one:
  `GHOST_MUTED=1` plays nothing aloud, `GHOST_SLOW_LINKS_MS=<n>` makes
  every shader's link so much slower, as on a machine that has none of them
  cached, and `GHOST_SOUND_DEVICE=late` starts it with no sound device and has
  one come, `=lost` has the one it plays to stop (`get_state`'s
  `audio.heard`).
- **Flags.** `/utf-8 /permissive- /EHsc /Zc:__cplusplus` on every C++ file,
  for cl.exe and for the clang-cl a Mac builds the Windows half with (both set
  `MSVC`); the list sits in a quoted generator expression, since unquoted CMake
  splits it before evaluating it.

## Windows exports from a Mac

A Mac editor exports a game for 64-bit Windows too: the
editor's build cross-builds the engine's Windows half — the runtime DLL, its
import library and `GhostPlayer.exe` — with clang-cl and lld-link, and carries
it in `Contents/Resources/windows-x64/`; an export builds the game's module
with the same tools. Nothing runs it on the Mac: try the export on a Windows PC.
Once per machine:

```bash
brew install llvm lld xwin
./ghost-engine-source/windows-sdk.sh --accept-license   # Microsoft's C runtime and Windows SDK (~630 MB)
./ghost-engine-source/export-debug.sh --reconfigure      # "Carrying a Windows player" in its output
```

`windows-sdk.sh` fetches Microsoft's files with xwin into
`~/Library/Application Support/Ghost Engine/toolchains/windows-sdk`
(`GHOST_WINDOWS_SDK_DIR` for elsewhere), with the C++ runtime's redistributable
DLLs of the same version in `crt/redist/x64/`; `--accept-license` is you
accepting the Microsoft Software License Terms for Visual Studio, and nothing is
fetched without it. The build then configures
`ghost-engine-source/cache/ghost-engine/windows-x64/` with
`windows-cross-toolchain.cmake` (Release, the fetched sources shared with the
Mac tree) and builds its `GhostPlayer` target on every editor build, a second
or two when nothing changed; `GHOST_WINDOWS_PLAYER` (`AUTO`, `ON`, `OFF`)
decides whether, and `GHOST_LLVM_DIR`, `GHOST_LLD_DIR` name other tools than
Homebrew's.

The Export popup (the project map's Export node) offers Windows beside macOS as the platform once the editor carries
the Windows player and finds those tools; until then Windows is dimmed there,
with what is missing under it. Its Windows choice, or
`export_project {"platform": "windows"}` (the palette lists it), exports
`<project>/export/<title>/` — `<title>.exe`, `ghost-engine-runtime.dll`,
`vcruntime140.dll`, `vcruntime140_1.dll`, `msvcp140.dll`, `msvcp140_1.dll`,
`msvcp140_2.dll`, the module in `PlugIns/` and the project in
`Resources/project/`, as an export made on Windows is laid out — and zips it
beside it as `<title>.zip`, to carry to a PC. It is unsigned:
SmartScreen asks before a downloaded copy runs. The module is compiled as
`ProjectBuilder` compiles any (`Target::WindowsX64`): clang-cl with `/MD`, an
iterator-debug level of 0 and `-fms-compatibility-version=19.44`, as the
carried runtime was, so the toolchain stamps agree; it is kept in the same
module cache under a hash of its own. To check one without Windows, read it
with `llvm-readobj --coff-imports` and `--coff-exports`: every name the
module and `<title>.exe` import from the folder's DLLs is one they export.

## Dev and prod

A project has two exports, **dev** and **prod**: the two buttons of the Export
popup, and `export_project {"kind": "dev"}` or `"prod"` (the default, but for a
Mac's Debug editor's own Mac exports, which are all dev ones; `"development":
true` and `false` are the former spelling and still work). The engine makes no
difference between them of its own. A project that says nothing gets the same
files and the same module twice, the developers' code in neither, told apart by
four things alone:

- the dev one's name ends in ` - Dev`, so both stand side by side in `export/`,
  and its window, the taskbar and the Task Manager call it `<title> Dev`;
- the dev one keeps its data in a folder ending in `-dev`
  (`%LOCALAPPDATA%\desert-sweepers-dev`), so it never touches a player's saves;
- the dev one's `Resources/project/project.json` has a line more,
  `"exportKind": "dev"`, which its player names that folder and its window by;
- the dev one's icon has a red DEV ribbon across its lower right corner, which
  the engine lays over the game's icon, or over its own for a game that names
  none (`Builder/DevRibbon`, its drawing `assets/export/dev-ribbon.png`). It is
  the same on every game. A project that gives its dev export an `icon` of its
  own has that one as it was drawn. `add_dev_ribbon {"picture", "out"}` lays the
  same ribbon over any other picture, a store's icon or a cover. On Windows
  alone, as a game's icon is.

What one of them has of its own the project says in its manifest, every key
optional (`Builder/ExportSettings`):

```json
"icon": "art/game.ico",
"steamAppId": 4835480,
"exportLeavesOut": ["tests", "docs"],
"exports": {
  "dev": {
    "developerCode": true,
    "agentServer": true,
    "steamAppId": 5973530
  },
  "prod": {
    "leavesOut": ["assets/text/development"]
  }
}
```

| Key | What it does |
| --- | --- |
| `icon`, `steamAppId`, `exportLeavesOut` | Outside `exports`: both exports' |
| `developerCode` | The module is compiled with `GHOST_DEVELOPMENT_GAME` defined, so what stands between `#ifdef GHOST_DEVELOPMENT_GAME` and its `#endif` is in it. The editor's Play always has it; an export that does not ask has none of it, and is linked with nothing uncalled |
| `agentServer` | The player runs the development runtime, which an agent drives with the token in its endpoint file, and which connects to Steam without being started by it; on Windows the folder also carries the agent's kit (`.claude/`, `.mcp.json`, `CLAUDE.md`). `run_export` needs it. **Dev alone**: `true` under `prod` stops the export, since a player's game must never listen |
| `steamAppId`, `icon` | In place of the manifest's own; `null` for none, which for an icon is the engine's. A dev export's own icon is worn without the DEV ribbon |
| `leavesOut` | Paths left out beside `exportLeavesOut`'s |

A key nobody knows stops the export and says so, and so does
`"shippingLeavesOut"`, which `exports.prod.leavesOut` took the place of on
2026-12-26: one passed over would hand a developer's file to players with
nothing said. A path in `leavesOut` that the project does not have is said in
the log. The exported manifest has this export's own `icon` and `steamAppId`
and no `exports`, so nothing of the dev one is written in the prod one. A
project built by its own command (`build`) exports what that makes, the same
for both. A Mac's Debug editor has only the player with the agent server in it:
its Mac exports are dev ones and carry it whether the project asks or not.

## Steam

A game on Steam names its app in its manifest, `"steamAppId": <id>`, and
another for one of its two exports in that one's own ("Dev and prod", above).
Its player then opens Steam's own library,
`steam_api64.dll`, from beside its `.exe` (`src/Player/SteamPlatform`): a
player started outside Steam asks Steam to start it and ends, but one with the
agent server tells Steam its app by the environment and connects to the
Steam client running on the machine. Without the library, or without Steam
running, the game runs as before and its log says why (`[Steam]` lines).
The language the user chose for the game in Steam comes before the system's in
`PlatformService::PreferredLanguage`, which a game's first start and the
splash's first words follow.

A game gives its achievements by name (`StoreAchievements::Give`, from the
main thread, as often as it likes); the player hands them on to Steam once a
frame, each set where the user has it not. The name is the achievement's id
in Steamworks, and it must be published there: one that is not is named in
the log once, and nothing else happens.

A game opens a room to its player's friends by `StoreRooms`
(`Infrastructure/StoreRooms.h`) and knows no Steam: the player makes a lobby
of friends, shows Steam's own list to ask some of them in, and carries what
the machines say over the line Steam finds between them, its relays for the
most part (`src/Player/SteamRooms`), whole and in order. Who says yes to an invitation is told to the game, or starts it
(`+connect_lobby`). To try a room with no Steam, on one machine:

```bash
python ghost-engine-source/tools/steam-stand-in/build.py
```

compares the player's shapes of Steam (`src/Player/SteamShapes.h`) with the
SDK's headers and builds a stand-in for `steam_api64.dll`, which
`steam_stand_in.cpp` says how to use. It is for trying: a room between two
Steam accounts is still to be tried by hand. Run the check again when the SDK
is a newer one.

The library is the Steamworks SDK's, which may not go into the repository.
On Windows the build copies `redistributable_bin/win64/steam_api64.dll` beside
the player from the SDK's `sdk/` folder that `-DGHOST_STEAMWORKS_SDK=<dir>`
names, else the environment's `STEAMWORKS_SDK`, else the newest
`C:/tools/steamworks_sdk_*/sdk`; configure says which (`Carrying Steam's
library beside the player`), and the carried player's own build is given the
same one. Named and empty (`-DGHOST_STEAMWORKS_SDK=`), none is looked for: so
`dev.py release` builds the shipping editor, which never has it ("Windows
release"). An export keeps it only for a project whose
manifest names a Steam app, and refuses to export such a project from an
editor built without it: a game for Steam is exported from the development
editor (`dev.py build`). `GHOST_STEAM_RESTART=0` keeps a shipping player
from asking Steam to restart it, to try one outside Steam.

## Export

```bash
./ghost-engine-source/export.sh
```

Produces `archive/releases/Ghost Engine <n>.app` (~24 MB, untracked),
replacing whatever was exported before and leaving the Debug bundle in
the checkout's ghost-engine-workspace/export alone. Overridable:

| Variable | Default | Notes |
| --- | --- | --- |
| `EXPORT_VERSION` | the `project()` version | Overrides the shared version for this export only. |
| `EXPORT_DEPLOYMENT_TARGET` | `26.0` | Oldest macOS the export runs on (none earlier). |
| `EXPORT_ARCHITECTURES` | native | `arm64;x86_64` for a universal build. |
| `EXPORT_IDENTIFIER` | `com.nurdigames.ghostengine` | Bundle identifier. |
| `EXPORT_SIGN_IDENTITY` | `-` (ad hoc) | A codesigning identity from the keychain; anything but `-` signs with the hardened runtime. |
| `EXPORT_NOTARY_PROFILE` | none | A `notarytool` keychain profile: notarize, staple and zip. Needs a `Developer ID Application` identity. |
| `EXPORT_SPARKLE_PUBLIC_KEY` | Ghost Engine's own | The public half of the update key (`generate_keys --account ghost-engine -p`). Empty (`EXPORT_SPARKLE_PUBLIC_KEY=`) makes an export that never checks for updates. |
| `EXPORT_FEED_URL` | `https://nurdiloyd.github.io/ghost-engine/appcast.xml` | The appcast the export reads. |

```bash
EXPORT_VERSION=1.1 EXPORT_ARCHITECTURES="arm64;x86_64" ./ghost-engine-source/export.sh
```

### Signing for distribution

By default the signature is **ad-hoc**, not notarized, so Gatekeeper rejects a copy that
arrives over the network until it is opened once from the context menu (or
`xattr -dr com.apple.quarantine "Ghost Engine <n>.app"`). A copy that opens on
any Mac needs a paid Apple Developer account, its `Developer ID Application`
certificate in the keychain, and, once, an app-specific password stored for
`notarytool`:

```bash
xcrun notarytool store-credentials ghost-notary --apple-id <apple id> --team-id <team id>
```

```bash
EXPORT_SIGN_IDENTITY="Developer ID Application: <name> (<team id>)" EXPORT_NOTARY_PROFILE=ghost-notary ./ghost-engine-source/export.sh
```

That signs every piece of code inside out with `--options runtime --timestamp`
— Sparkle's `Autoupdate`, `Updater.app` and framework (without the editor's
entitlements), each `.dylib`, then the carried `GhostPlayer.app`, then the editor (no
`--deep`, which would sign the player without either) — submits the app,
waits for Apple's answer (printing its log if it is not `Accepted`), staples
the ticket and leaves `Ghost Engine <n>.zip` beside the app, zipped after the
staple so it opens offline. `spctl --assess` is its last check.

The hardened runtime's one exception is in `export.entitlements`:
`com.apple.security.cs.disable-library-validation`. The editor dlopens the
module it just built out of a project, which the linker signed ad hoc on the
user's own Mac; with library validation on, dlopen refuses it with "mapping
process and mapped file (non-platform) have different Team IDs". Nothing else
is needed: the compiler, curl and codesign the editor starts are Apple's
programs, not bound by its runtime, nothing is generated in memory, and no
`DYLD_` variable is read. A game the editor exports is still signed ad hoc by
the editor, as before, so it is not notarized.

Any other identity — an `Apple Development` one — signs the same way but
cannot be notarized, so `EXPORT_NOTARY_PROFILE` is refused with it before the
build starts; it is how the hardened-runtime build is tried locally without a
Developer ID. Compress the bundle
yourself if you need to send it somewhere: `ditto -c -k --sequesterRsrc
--keepParent "Ghost Engine <n>.app" GhostEngine.zip`.

### Updates

The editor updates itself with Sparkle 2, fetched by the root
CMakeLists from its release archive, pinned by hash, linked into the editor only
and copied by `ditto` into `Contents/Frameworks` without its XPC services (the
editor is not sandboxed). `UpdateService` starts it only when Info.plist carries
`SUFeedURL` and `SUPublicEDKey`, which `export.sh` writes when
`EXPORT_SPARKLE_PUBLIC_KEY` is set: a Debug bundle never updates itself.
Check for Updates under Updates in Home's settings, and the `check_for_updates`
command, check at once; Sparkle asks on the second launch whether to check by
itself. The tools that make the key and sign an update are in the fetched
release's `bin/` (`cache/ghost-engine/_deps/sparkle-src/bin`); the private key
is in the developer's login keychain under the account `ghost-engine`, and its
public half is `export.sh`'s default.

A notarized export is published with

```bash
./ghost-engine-source/publish-release.sh
```

which takes the newest `Ghost Engine <n>.zip`, refuses it unless the app in it
is stapled, reads the feed and carries the keychain key's public half, and
refuses it too while GitHub lacks the commit the checkout is on; then it signs
it with `sign_update`, makes it release `b<n>` of `nurdiloyd/ghost-engine` itself, tagged at that
commit (asset `GhostEngine-<n>-macOS.zip`), and then puts its item at the top
of the `appcast.xml` on that repository's `gh-pages` branch and pushes it;
GitHub Pages serves that branch as the feed,
`https://nurdiloyd.github.io/ghost-engine/appcast.xml`. Its checkout is
`ghost-engine-feed`, that branch alone, beside `ghost-engine-source` and
ignored by this repository (cloned by the script when it is missing).

The releases were a repository of their own, `nurdiloyd/ghost-engine-releases`,
while the engine was private; 843 and 844 went out there and read its feed,
`https://nurdiloyd.github.io/ghost-engine-releases/appcast.xml`, which no
build can be told to leave. Until that repository is archived the script puts
the same item in its feed too (its checkout `ghost-engine-releases`, ignored
as well), so they update to a build that reads the new one;
`PUBLISH_FORMER_REPOSITORY=` leaves it out, and once it is archived the script
leaves it out by itself.

`PUBLISH_NOTES` adds release notes, shown on the release and in Sparkle's window.

### Windows release

```bash
python ghost-engine-source/next-version.py    # a release carries a number of its own
python ghost-engine-source/dev.py release     # build, check and zip it
python ghost-engine-source/dev.py run --release   # open it as a downloaded one runs
```

`run --release` opens the newest `Ghost Engine <n>` of this checkout's
`archive/releases` as a downloaded one runs, on the shipping data folder,
`%LOCALAPPDATA%\Ghost Engine` (the user's choice, 2026-12-13), taking 9090
when it is free; it stops this checkout's shipping editor first, and
refuses while any other editor is open on that folder, an installed one of the
user's, since a second launch there would become a tab of its window. `open
<name> --release` opens a window from a copy of it with its own data folder,
as a development window is; `stop --release`, `command --release` and
`screenshot --release` reach it, and `stop` closes it with the development
editors. `release` stops it before replacing its folder.

`release` is `export.sh`'s Windows half: the shipping
editor, Release (`GHOST_OPTIMIZED_EDITOR` off) with the agent server and
the test hooks, as the development editor has them
(`GHOST_SHIPPING_AGENT_SERVER`, on by default). So,
like the development editor, it carries the Windows player its exports
ship, built in `windows-x64/` with no server, and the development runtime a
dev export with the agent server swaps in; a prod export stays its default. It is
configured on first use or with
`--reconfigure` in `ghost-engine-source/cache/release` and staged in its
`stage/`, so no development folder is touched. Its folder is `Ghost Engine
<n>`, with no ` - Dev`, so it keeps its data in `%LOCALAPPDATA%\Ghost
Engine` (or `GHOST_DATA_DIR`). The command refuses a build without the C++
runtime beside the editor and its player (laid there by the build, above;
a game the release exports copies its player's folder, and so runs where
the Build Tools are not) or in which any image names the Debug C runtime
(`dumpbin /dependents`), or whose editor's runtime has no agent server or
no test hooks, or whose carried player's has either (`X-Ghost-Agent`,
`X-Ghost-As-User` in the DLL), or that holds Steam's library, copies the folder to
`archive/releases/Ghost Engine <n>` with the editor's own `.pdb` files
moved beside it into `Ghost Engine <n>-symbols` (kept with every version
handed out, for `crash-address.py`) and those under `Resources\` kept, which
every export it makes lays beside the game as the development editor's do
(the user's word, 2026-12-13), and zips it as `archive/releases/GhostEngine-<n>-Windows.zip`,
which unzips to `Ghost Engine\Ghost Engine.exe`. Like a Mac export, it
needs what a project's build needs on the user's PC: the Build Tools
("Windows" above).

It goes out without Steam's library, whatever SDK the PC that builds it has:
`steam_api64.dll` is Valve's, and `THIRD_PARTY_NOTICES.txt` (16) covers it in
a game exported for Steam only, not in an editor anyone may download.
So a downloaded editor refuses to export a project whose manifest names a
Steam app, which its release notes say.

It is unsigned, so SmartScreen asks before a downloaded copy runs, and it
does not update itself (Sparkle is the Mac's). It is published by hand as release `b<n>` of `nurdiloyd/ghost-engine`,
tagged at the commit it was built from, which GitHub must have:

```bash
gh release create b<n> "archive/releases/GhostEngine-<n>-Windows.zip" --repo nurdiloyd/ghost-engine --target <commit> --title "Ghost Engine b<n>" --notes "..."
```

### Third-party notices

`THIRD_PARTY_NOTICES.txt` (beside this file) holds the license of every library,
font and icon that ships: EnTT, nlohmann/json, GLM, GLFW, miniaudio, Jolt Physics, cpp-httplib,
stb, glad with khrplatform.h, the Gabarito, Google Sans Flex and Roboto fonts,
with the full texts of the SIL Open Font License and the Apache License. The
editor's icons are its own and carry no license of anyone else's. Credits at
the foot of Home's settings popup (`open_credit`) opens this file. The
post-build copies it into `Contents/Resources` of the editor and of
`GhostPlayer.app`, so a game the editor exports carries it too. It is written by
hand, from each dependency's own license file or header and from each font's
`name` table. When a library, font or icon set is added, removed or upgraded,
its entry changes in the same commit.

Each step of the script exists because of a trap that is easy to walk back into:

- **Deployment target.** Without `-DCMAKE_OSX_DEPLOYMENT_TARGET` the binary's
  `minos` becomes the *host* macOS version, and the export launches on no other
  machine. Check with `otool -l <binary> | grep -A3 LC_BUILD_VERSION` (or
  `vtool -show-build <binary>`) on all four: `Contents/MacOS/Ghost Engine`,
  `Contents/Frameworks/libghost-engine-runtime.dylib`, and inside
  `Contents/Resources/GhostPlayer.app` its executable and its own copy of the
  runtime. Every build is at 26.0 (see "Build files"), so a Debug build's
  `minos` is 26.0 as well, and its `.mm` files' `-Werror=unguarded-availability-new`
  fails an API newer than that in either.
- **The player inside.** `GhostPlayer.app` in `Contents/Resources` is signed by
  the linker alone and does not verify on its own (`code has no resources but
  signature indicates they must be present`), though the editor's bundle
  verifies with it inside; exporting a project signs the copy it makes, which
  verifies. A prod export's player has no agent server: drive a dev export
  (`export_project {"kind": "dev"}`) of a project that gives it one ("Dev and
  prod", above), whose server wants the token in its endpoint file.
- **Staging.** The bundle path is the `GHOST_ENGINE_OUTPUT_DIR` variable (a plain
  one, deliberately not cached: a cached path survives reconfigures and keeps
  writing to the old location) so the export can build into
  `ghost-engine-release/stage` and leave the app the Debug tree produces alone. It also starts from an empty staging folder, because
  the post-build step copies *into* the bundle and never deletes: a file left
  over from an earlier build would otherwise ship.
- **Pruning.** The post-build copies only `assets/icons`, the engine assets the
  app reads; `MyIcon.iconset` (the icon's PNGs, made from
  `assets/logo/ghost-engine-icon.svg`, and the `.psd` of the ghost that was the
  icon before it) used to ride along and was three quarters of the download. The
  script still removes it, which now finds nothing.
- **Info.plist.** CMake gives the editor `com.nurdigames.ghostengine.dev`
  (AppKit makes no open panel, Home's Open Project, for an app with no
  identifier), and the script writes `EXPORT_IDENTIFIER` over it and the
  version strings; `codesign` refuses a bundle without an identifier.
- **`xattr -cr` before signing**, otherwise codesign fails with `resource fork,
  Finder information, or similar detritus not allowed` (extended attributes ride
  along with the copied assets).
- The script aborts if anything matching `sk-ant` ends up inside the bundle.

## Where the app keeps its data

`Constants::UserDataDir()` (`src/Infrastructure/Constants.h`) resolves this from
the running executable, so no path is ever compiled in:

- **Development build** — the bundle's name carries ` - Dev`. On Windows it
  keeps its data in the folder its build names in
  `Resources/development-data.txt`: `%LOCALAPPDATA%\Ghost Engine Dev`, a
  worktree's `Ghost Engine Dev (<name>)` (the user's word, 2026-12-13), out
  of the checkout. On a Mac it reads the `ghost-engine-workspace` it was
  built for from `Contents/Resources/development-workspace.txt` (or, failing
  that, walks up to one above the bundle) and keeps its data there. Either
  way the data is `projects/`, and in
  `work/` what the editor makes and keeps for itself (`projects.json`,
  `theme.json`, `logs/` (`engine_execution.log`, and
  `engine_execution-<pid>.log` for each other editor sharing the folder), `module-cache/`, `agent-port`, `tabs/`
  (the window's tabs: one record each, the shell's `shell.json` and `window.json`), `game-saves/`
  (its Play's saves, a folder a project), `export-runs/`, `requests/`, `screenshots/`; `Constants::WorkDir()`). The first
  editor that opens a workspace from before moves its `debug-data/` up into it
  and rewrites the project list's paths that named it. The name decides, not the location: a release
  bundle may sit anywhere.
- **Any other copy** (the export, a bundle dragged to `/Applications`, another
  Mac) — `~/Library/Application Support/Ghost Engine/`.
- **A shipped game's player** — a folder named for the game's title in lower
  case with dashes for spaces, `~/Library/Application Support/desert-sweepers/`
  (`%LOCALAPPDATA%\desert-sweepers`), holding its `saves/` and `logs/`; a dev export's has `-dev` after it,
  `desert-sweepers-dev`. The saves of a game that names a Steam app are one
  folder further in, the account's that plays (`saves/<AccountID>`), and the
  editor's Play keeps the project's in its own `work/game-saves/<project id>/`,
  which no export shares. A player never uses the workspace, even one named ` - Dev` that sits in it.

Two consequences worth remembering: an export starts with an empty project list,
and nothing is written inside the bundle — a signed bundle is read only,
and writing into it invalidates the signature.

## Behaviours

A behaviour is a C++ file of a project's own, under `src/behaviours/`: a struct deriving from `ghost::Behaviour`
(`#include "Behaviour/GhostBehaviour.h"`), registered with
`GHOST_BEHAVIOUR(Name)`, compiled into the project's module with the rest of its
game (see "Projects the editor builds" below), and run by every object whose
Behaviour component names it: `{"type": "Behaviour", "name": "Name"}`.

- **Finding them.** `GHOST_SCENE_GAME_MODULE` hands the game the module's
  registrations as it makes it (`ghost::ModuleBehaviours`); its `SceneService`
  makes an instance per entity by name (`BehaviourModule`), runs `Update` in each
  physics substep while Play is on, and `OnCollisionEnter`, `OnCollisionStay` and
  `OnCollisionExit` as a touch begins, stands and ends. One
  that throws is logged by name and turned off, alone. A name the module does not
  have is logged (`named and not in the game's module`) and runs nothing.
- **The header.** `GhostBehaviour.h` includes only the standard library
  (`ghost-behaviour-sdk-check` compiles it alone); the engine's functions reach a
  behaviour through a table of function pointers the engine hands the module.
  The registry and that table are hidden symbols, so a rebuilt module loaded
  beside the old one keeps its own.
- **The agent.** An agent outside the editor writes behaviour files and runs
  the `build` command, which compiles the whole project and checks
  `scene.json`, including that every behaviour a scene names is registered by a
  file, and answers with what is wrong.
- **Export.** A behaviour is code in the module, so an exported player carries
  it in `Contents/PlugIns/<module>` and needs no compiler (see "Projects the
  editor builds").

## Projects the editor builds

A project is C++ in its own directory. One whose
manifest names a `build` argv is built by running it, in its directory, through
`Process` (Cities did, with CMake, until it became a project the editor builds). Any other
project whose module the engine does not carry, and that has a `src/`, is built
by the editor itself — `ProjectBuilder`, on a worker thread — with nothing
installed but the developer tools behaviours already need.

- **The SDK.** A POST_BUILD step (`copy-project-sdk.cmake`) copies the headers
  `ghost-engine-api` names — `src/Runtime`, glad, EnTT, nlohmann_json, glm,
  miniaudio, and not BendGUI, the editor's GUI, nor the
  application's chrome, `WindowPainter.h` and `AgentOverlay.h` (M5) — into the
  bundle's `Resources/sdk/include/`
  (about 11 MB). clang is handed that and the project's `src/`, never the
  engine's source tree.
- **The build.** Every `.cpp`/`.cc`/`.cxx` under `src/` is compiled on its own
  (`-c`), the machine's cores less one at a time and the largest files first,
  each run in the project's directory (so errors read `src/Game.cpp:7:9`, and
  are put together in the order of the sources, as one compiler given them all
  would say them); then one more clang++ links the objects, `-dynamiclib
  -Wl,-undefined,dynamic_lookup`: engine symbols bind to the runtime the editor
  already has loaded, as Cities' module's do (a Windows module links
  `ghost-engine-runtime.lib` instead, below). `dsymutil` gathers the debug
  information beside the module, and the objects are deleted. The log gives the
  three times: `[Build] Compiled in 4.03 s, linked in 0.04 s, debug information
  in 0.26 s.` (Cities, 35 files, 9 at once; 18.9 s as one invocation). A build of the open project at its work
  (compiling, linking or running the project's own build; never while it only
  finds the compiler and hashes to learn its module is kept, which an editor
  also does once at start, `ProjectBuilder::WarmUp`, D5) has no popup
  (D6): the Build card on the Game's map says `compiling 12 of 35`, then
  `linking`, with a bar where its Build button stands, and the game's picture
  on the Game and Scene cards is dimmed under the same; the top bar counts it,
  `Building 12/35...` (`Building...` while it hashes, links or runs a
  project's own `build`; M3). Home, or `stop_build`, stops it
  (`ProjectBuilder::ForgetProject`: no more compiles start, a compiler that
  prints is ended, one that does not finishes its file, and the objects
  already compiled stay in the store; the log says `Stopped building`). A failed build keeps its good
  objects too.
- **The build on Windows.** The same shape with cl.exe, one `/c` per file and
  then one cl call with `/LD` and the objects, of the toolset vswhere's
  installation defaults to (`GHOST_VC_INSTALL_DIR` overrides it), for the
  editor's own architecture: `/nologo /std:c++17 /EHsc /permissive- /utf-8
  /Zc:__cplusplus /O1 /Z7 /X /diagnostics:column`, the editor's own C runtime
  (`/MDd /D_DEBUG` or `/MD`) and `_ITERATOR_DEBUG_LEVEL`, `/DNOMINMAX
  /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00 /D_USE_MATH_DEFINES
  /DGLAD_GLAPI_EXPORT`, `/DGHOST_DEVELOPMENT_GAME` for the editor's own and
  an export's that asks for it ("Export." below), `/I` the SDK, `src` and every toolset and Windows SDK
  include directory, `/Fo` into the build directory; the link names the C runtime
  again with `/LD`, the objects, `/Fe` into the build directory, then
  `/link /DLL /DEBUG /INCREMENTAL:NO /LIBPATH:<sdk>/lib ghost-engine-runtime.lib`
  and the toolset's and SDK's library directories, `/PDB:<build>\game.pdb
  /PDBALTPATH:%_PDB%`. It runs with PATH set to cl's own directory,
  `VSLANG=1033`, and INCLUDE, LIB, CL, `_CL_`, LINK and `_LINK_` unset, so nothing
  the machine has set reaches it; errors read `src/Game.cpp(7,9): error C2065:`.
  `/Z7`, not `/Zi`, so no mspdbsrv outlives the build holding a file in the
  directory about to be moved. A command line over 16 KB goes as `@args.rsp`.
  The hash adds the toolset, SDK and architecture (`DeveloperTools::toolchainIdentity`),
  the C runtime and the import library. A module the editor loads is always a
  copy in `module-cache/reloaded/` (a mapped DLL cannot be replaced or deleted),
  and GameLoader refuses one whose `GhostModuleToolchain()` stamp — STL version,
  C runtime, iterator-debug level, architecture — is not the editor's.
- **The cache.** `<user data>/work/module-cache/<hash>/<module>`, debug symbols beside
  it. The hash covers the project's code, the SDK's text, the flags, the
  compiler and `GHOST_MODULE_ABI_VERSION`; an unchanged project reopens without
  building. The 8 most recently wanted are kept, beside those this run has open.
- **The object store.** `<user data>/work/module-cache/objects/<key>/<headers>/`, one
  object each. `<key>` hashes the source's path
  and text, the project's directory, the SDK, the compile flags and the
  compiler; `<headers>` the project headers the compile read, which the compiler
  lists (`-MD -MF`, `/sourceDependencies`) and `headers.txt` records with their
  hashes. A build reuses an object whose recorded headers all hash as they did,
  so editing one `.cpp` compiles one file and editing a header compiles the
  files that read it; the log says `Compiling 1 of 35 file(s) ... (34 kept)`. An
  entry is never changed once written. Each module's `objects.txt` names the
  entries it was linked from, and an entry no kept module names is deleted once
  it has gone unused for 10 minutes. The module's debug information names these
  objects, so `dsymutil` still gathers it into the `.dSYM`.
- **Rebuilding.** Cmd+B (Ctrl+B on Windows) builds the open project again and the game is swapped
  in place (`GameHost::Reload`: saved, unloaded, the new one loaded, the camera,
  view and selection kept). A module rebuilt at a path already opened — one a
  project's own `build` writes beside its manifest — is opened from a copy in `module-cache/reloaded/` (on Windows
  every module is, `game.dll` included, the first time too), because
  `dlopen` hands back the old library for the old path; the copy's
  `GhostModuleDirectory()` still answers the original directory, so its assets
  are found.
- **Trust.** Nothing is built or run until the project's code — the files under
  `src/`, the manifest's `module` and `build`, and for a `build` project the
  build files beside the manifest — hashes to a value recorded in
  `projects.json`'s `trustedCode` for that path. Otherwise the empty viewport
  says "This project has code. Build it to see it." with a "Build it" button in
  its middle, in either view (`DrawUnbuiltNotice`), and the Game's map's Build
  card has Build it too; the top bar asks nothing. A file edited outside the editor
  changes the hash and is asked about again; a project's data (`scene.json`, a
  city's save) is not code and never asks.
- **Export.** `EditorUIExportScene::StartModuleExport`: the code must be
  trusted; the module is built (`ProjectBuilder::BuildNow`, a cache hit when
  nothing changed), as the editor plays it, with `GHOST_DEVELOPMENT_GAME`
  defined, where the project asks for that (`developerCode`, "Dev and prod"
  above), and everywhere else compiled apart without it and linked with nothing
  uncalled (`ProjectBuilder::Kind`), so what a game keeps for its developers
  between `#ifdef GHOST_DEVELOPMENT_GAME` and its `#endif` is not in what
  players are handed (a project built by its own command has the one module
  that makes); `GhostPlayer.app` is copied to
  `<project>/export/<title>.app` (`<title> <version>.app` when the manifest
  has a `"version"`, a whole number from 1; `- Dev` after either for a
  dev export), the module into its `Contents/PlugIns/`, and
  the project's manifest and data — every top-level entry but `src/`,
  `export/`, `build/`, `cache/`, `project_log.txt`, hidden files and `*.dylib`,
  less the paths the manifest's `"exportLeavesOut"` names (a project's tests,
  tools and notes, relative to it, at any depth) and those this export's own
  `leavesOut` names, its manifest written for this export alone —
  into `Contents/Resources/project/`; then `xattr -cr`, `codesign --force --deep
  --sign -` (no hardened runtime, so library validation does not refuse the ad
  hoc module) and `codesign --verify --deep --strict`. The player opens the
  module with GameLoader, its `GhostModuleDirectory()` answering the bundled
  project, so a game finds its files beside its manifest as it does in the
  editor. The module is built for the editor's own architecture.
- **Export on Windows.** The same steps into `<project>/export/<title>/`: the
  editor's `Resources/GhostPlayer/` folder copied without its `.pdb`/`.ilk`, the
  module in `PlugIns/`, the project in `Resources/project/` (every module
  artefact and hidden-by-attribute file left out). The title becomes a legal
  NTFS name (`\ / : * ? " < > |` and control characters replaced, trailing dots
  and spaces dropped, a device name such as `CON` prefixed with `_`).
  `<title>.exe` is given the game's title and the project's `"version"` in place
  of the player's (`Builder/ExecutableResources`), which is what the Task Manager
  and the taskbar's menu call it, and its `"company"`, none when it has none. The
  editor changes all four in its Project Settings popup (`show_project_settings`,
  `set_project_settings`). A game whose manifest names
  an icon of its own, `"icon": "<path>.ico"` in the project, wears it in place of
  the engine's in Explorer, its window and the taskbar: every size the file holds
  goes in as it was drawn, and an icon that is named and cannot be used stops the
  export. An export made on a Mac, for either system, has neither. Nothing
  is signed — Windows loads an unsigned program, and SmartScreen asks only about
  a copy that arrived by download (one carrying `Zone.Identifier`, which the
  export removes from its own `GhostPlayer.exe`) — so the check is that
  `GhostPlayer.exe`, `ghost-engine-runtime.dll`, the module and `project.json`
  are there. A previous export whose player is still running cannot be
  replaced on Windows and is left whole: "Close the running game first". The
  folder is then shown in Explorer. It carries the
  release C++ runtime beside its player, so it runs where the Build Tools are
  not ("What an export ships", under "Windows" above).

## Verifying a build without clicking

The editor runs an agent HTTP server on `127.0.0.1` (loopback only). On
Windows every editor takes 9090 when it is free and whatever port the system
gives when it is not, the development one as the shipping one (the user's
word, 2026-12-13), and says which in its endpoint file
(`%LOCALAPPDATA%\Ghost Engine\agents\<pid>.json`), where `dev.py` and the MCP
tools find this checkout's by its data folder. On a Mac it is the port the
workspace names in `work/agent-port`: 9090 in the main checkout, and a port of
its own in each git worktree, which `run-debug.sh` chooses the first time it
runs there. That is what lets several worktrees each run
an editor at once, for parallel work; `run-debug.sh` only stops its own
checkout's. The usual loop is build, open, look:

```bash
./ghost-engine-source/export-debug.sh && ./ghost-engine-source/run-debug.sh && ./ghost-engine-source/screenshot-debug.sh
```

`screenshot-debug.sh` waits up to 30 s for the server, saves the PNG under
`ghost-engine-workspace/work/screenshots/` (or to the path you pass) and
prints its pixel size. It is the application's frame alone; `--overlay`
(`/screenshot?overlay=1`) adds what the editor draws over it for the user — the
activity glow, the agent's cursor, the status dot, what the editor takes of
the machine — as the window shows it.
`--game` (`/screenshot?view=game`) is the Game view's picture alone, as the
game drew it, without the editor's panels, at the game target's pixels; it
is refused (409) while the editor shows the Scene view. By hand it is one request:

```bash
curl -s --max-time 3 -H "X-Ghost-Agent: me" -o /tmp/shot.png http://127.0.0.1:9090/screenshot
```

Every request names its agent in an `X-Ghost-Agent` header, or is refused. The
agent that sends `/input` locks the app to itself until it sends
`POST /release` or goes 120 s without a request. Meanwhile other agents may
only read, and the user's own input is ignored (AgentServer.h has the rules).

What the editor can do is reached by COMMANDS before clicks: each has a name, a description and its
arguments as a JSON Schema, and answers whether it did it, a sentence and data
to check. A command never takes the lock, so driving the editor by commands
shuts no other agent out; one that changes anything is refused (423) while
another agent holds the lock. The user is shut out all the same while an agent
drives (`AgentServer::IsDriving`: the lock, or an `/input` or a
command that changes something in the last 1.5 s; a read is not driving):
their keys, wheel, clicks and hover are ignored.

```bash
./ghost-engine-source/command-debug.sh --list                                  # every command, its keys, whether it can run now
./ghost-engine-source/command-debug.sh --state                                 # selection, view, Scene camera, build, history
./ghost-engine-source/command-debug.sh select_object '{"object":"Teapot Body"}'
./ghost-engine-source/command-debug.sh focus_selection
```

By hand: `GET /commands`, `GET /state`, and `POST /command` with
`{"name":"focus_selection","args":{}}`, which answers
`{"ok":true,"message":"Focused: Teapot Body.","data":{..}}` once it is done
(`ok: false` when it cannot now, which is an answer, not an error). A command
that takes time — a build, opening a project, an AI turn — answers when it is
over; past its `timeoutSeconds` it answers 202 with an id that
`GET /command?id=` waits on again.

The same commands are a Claude Code session's own tools: `.mcp.json` at the
repository's root registers `ghost-engine-source/ghost-mcp.py`, an MCP server
written with the standard library alone, which lists the running editor's
commands as tools beside `screenshot`, `list_commands`, `run_command` and
`wait_for_command`, and follows the editor coming and going. It runs the
`ghost-engine-source/ghost-mcp.py` in the session's folder or the nearest folder
above it, so a session opened in a project of the workspace has it too, under
`$GHOST_PYTHON` (`python3` when that is unset; on Windows, where `python3` is the
Microsoft Store's stub, `setx GHOST_PYTHON python` once, then restart Claude). Its
`list_targets` and `attach` reach any other editor or exported game running on
the machine: each writes `<pid>.json` with its port into
`~/Library/Application Support/Ghost Engine/agents/` while its server listens
(`%LOCALAPPDATA%\Ghost Engine\agents\` on Windows), and a player's port is
whatever the system gave it. `run_export` starts the open project's export
beside the editor for one, with its own data folder and, if asked, held;
`stop_export` ends it. Claude Code asks
once to trust a project's MCP server; `claude mcp get ghost-engine` says
whether it is connected, and `/mcp` in a session lists it with its tools. The
editor sees the same from its side: the status dot in its bottom-left corner is
green while an MCP server keeps asking (every 5 s; `X-Ghost-Client` says it is
one) or any agent is using the editor (curl, a script: `AgentServer::ActiveAgent`),
amber while neither, red when the agent server could not listen, and
`get_state`'s `agentServer` section lists every agent heard from in the last
minute, and names the one using it now (`activeAgent`, `activeChat`).

```bash
./ghost-engine-source/command-debug.sh list_projects
./ghost-engine-source/command-debug.sh open_project '{"path":"/path/to/project"}'   # once its game is in
./ghost-engine-source/command-debug.sh build                                          # with the compiler's errors
```

A rendering change is checked by numbers rather than by eye. `pixels-debug.py`
fetches the same screenshot (or reads a saved one with `--file`) and reports
colours at points given in screenshot pixels, top-left origin:

```bash
./ghost-engine-source/pixels-debug.py sample 640,300 640,420     # colour and level at each point
./ghost-engine-source/pixels-debug.py line 640,250 640,450       # a profile along a segment
./ghost-engine-source/pixels-debug.py find FF0000                # where a colour is on screen
./ghost-engine-source/pixels-debug.py diff before.png after.png  # what changed between two
./ghost-engine-source/pixels-debug.py diff a.png b.png --crop 16,74,2528,1422 --threshold 0  # inside the game only
./ghost-engine-source/pixels-debug.py stats 600,500 700,600      # mean, deviation, least, most in a box
./ghost-engine-source/pixels-debug.py compare ref.png frame.png --sharpness 720,1160,360,80  # relMSE, PSNR, detail kept
```

`get_state`'s `game.render.target` is the rectangle the game is drawn into, in
the same pixels, so a diff cropped to it ignores the editor's own chrome. What
the picture costs is measured, not guessed: `game.render` has the last second's
GPU and CPU milliseconds (from the target's clear to its resolve) and frame
interval, the GPU's of one frame in 32, and `measure_render '{"seconds":2}'`
measures a window of its own and answers with medians, p95s, maxima and the
frames over 33 and 83 ms (`"finish":true` waits for the GPU around each frame,
which checks the GPU number against the wall clock). Timing a frame on the GPU
costs it: ending the query makes Apple's GL submit and wait for room in its
queue, about 2 ms of a busy frame, so `measure_render` times every frame by
default and `"gpu":false` measures the frames as a player has them, untimed. Beside the milliseconds `game.render` counts what the
last frame drew, and a count is the same at the same held frame where two
sets of milliseconds are a few tenths apart: `objects`, `particles`,
`groundLines`, and `heightfield`, the nodes and triangles of a heightfield's
ground in the picture (`nodes`, `triangles`) and in each of the sun's cascades
(`castNodes`, `castTriangles`), and under `fine` its fine
window's: the fine nodes among those (`nodes`, `castNodes`), the texels of the
window's first level baked and sent in that frame (`texels`, in `squares`
rectangles, each inside one square of the window; `bakeMicroseconds`,
`sendMicroseconds`), the detail samples that have a share (`present`, counted
while the window is read: 0 with `heightfieldFine` or `heightfieldDetail` off
or its texture refused, whatever the window holds) and how far from the eye
the fine nodes reach (`reachMetres`). And
`game.render.failedPrograms` names every program `GLProgram` links, and every
stage it compiles, that the driver refused, empty while it took them all; a
name leaves when `LinkProgram` makes its program again and it is whole. A
stage compiled alone and linked elsewhere, as `SkinningPass`'s are, stays
named until the process ends once the driver has refused it, and a failed
link of `SkinningPass`'s own program is said in the log alone, under its own
name. The driver's whole reasons are in the log (`[GLProgram]`), and
the limits it gave at start-up are five lines at the log's head (`[GLBridge]
GL_MAX_TEXTURE_IMAGE_UNITS` and the four after it): `read_log` keeps the last
4,000 lines and a large game's load writes some 450, so after a few loads
both are read in the log's file (`get_state`'s `log.file`). An empty list
does not say that a stage is within those limits: NVIDIA's driver links a
stage that reads 33 textures against its limit of 32. So
`game.render.samplers` counts the textures each program `GLProgram` linked
reads, by its label: its active uniforms of a sampler type, an array by its
size, both stages' together, which bounds each. The bar is what the driver
gives a stage, `game.render.samplerLimit` (`GLProgram::SamplerLimit`): on
Windows the context is OpenGL 4.6 core, whose
drivers give 32 or more, and an editor or a player refuses to start on one
that gives less or has no 4.6; anywhere else it is 3.3 core and the sixteen
the specification promises, or what the driver adds. So a program that reads
more than that, its two stages together, is logged as an error when it
links (`[GLProgram] ... reads 33 textures`) and is not among the failed.
The log's head also says, on Windows, whether the driver lists each
extension the frame's later work leans on (`[GLBridge] GL_ARB_compute_shader
yes`, and storage buffers, image load and store, clip control, indirect
draws, BC7 and `KHR_debug` after it): the vendored glad is OpenGL 3.3's with
every extension, so what 4.x added is reached through these.
`GHOST_GL_DEBUG=1` in the environment asks for a debug context and writes
the driver's own messages to the log (`[GL] ...`), each once: for finding a
wrong call, never beside a measurement.
A driver compiles a program it has not seen before in seconds, and to
NVIDIA's cache a new editor build is a new program: the first scene's
links held the main thread 15 to 20 s, the editor drew nothing, and a
window resized meanwhile was laid out only after. So every program
`GLProgram` links is remembered, a file each, in the data folder's
`work/gl-programs/` (a player's in its own folder's `gl-programs/`), and
the next editor or player compiles them as it starts on a thread of its
own with a hidden OpenGL context of its own (`GLProgram::BeginWarmUp`,
`IGLBridge::CreateBackgroundContext`); the renderer draws no world until it
is done, and then links from the driver's cache. Measured 2026-12-06 with a
new copy of the build: 21 programs warmed in 14 to 15 s behind Home and the
build, and no frame held more than 2.7 s (the driver's lock while it
compiles the largest, which the swap waits on; four threads held frames
longer and saved 3 s), where without them one frame was held 15 s.
`game.render.programWarmUp` says it: `available` (a context was made),
`programs` read, `pending`, `refused` (a remembered program this engine no
longer compiles, linked anew where it is used), `fromBinaries` (below) and
`seconds` it took, or has so far; the log says `[GLProgram] N of N program(s)
warmed in ... ms`. A viewport that waits for it says "Preparing the shaders, 5
of 21" once that has taken 0.7 s. A program new
since the last run is still compiled where it is linked, and a file not
linked for 30 days is removed. A shell (a window's tab strip) warms nothing.
The driver's cache does not reach from one process to another beside it:
NVIDIA's gives each process of a program that runs beside others a file of its
own (`%LOCALAPPDATA%\NVIDIA\GLCache`), written whole only as the process ends,
and leaves a new one empty once all of them together stand at the cache's limit
(Shader Cache Size in the NVIDIA Control Panel; 1 GB where this was found, and
full). So a window's second tab compiled all its first had, and the main thread
most of it again: 15 to 34 s with an empty scene. The editor therefore keeps
each program as the driver made it as well (`glGetProgramBinary`, a
`.glbinary` beside its `.glprogram`), for every process of the data folder, and
makes it from that; one that is another driver's, not whole or refused is
compiled from its sources and written anew. What a binary does not hold is what
the driver does at a program's first draws, 4 s of the object program's, which
the driver's cache keeps where it can. That is done under the driver's lock,
so the worker takes the small programs first and lets the main thread draw a
few frames after each long draw: the longest it is held is the object
program's first, 2.6 s, as before. Measured 2026-12-27 (RTX 5080, the cache
at its limit, a program name the driver had not seen): the second tab's scene
drawn after 11.0 s where it took 22.4, the third's after 7.9 where it took
30.5, and after a restart 1.3 to 2.9 s, 7.6 in a tab whose file had been left
empty. The first tab of all still compiles from the sources, 16 to 18 s. The
picture is the same to the pixel. `GHOST_GL_BINARIES=off` in the environment keeps and
reads none, to compare; a player keeps none. To time it, count the scene as
drawn only with nothing `pending`: the notice is a picture too.
To NVIDIA's driver a program's vertex stage is another one for each set of
attributes its draws leave out, compiled where the first such draw is made
(`GHOST_GL_DEBUG=1` says "recompiled based on GL state"), so the warm-up
draws nothing once from each layout a scene is drawn from (`GLProgram.cpp`'s
`kMeshLayout` and those after it), and `GLStateShadow` puts the program in
use aside for a clear with no vertex array bound, which asked for one more.
A player warms the programs its export carries as well (`gl-programs`, "An
export's programs" above), on up to three threads, the longest first, and
holds its splash until they are in. Sands' first start on a machine, to its
first picture (RTX 5080, 2026-12-24): 28 to 29 s before, its window silent
for 13.5 of them in a row, and 13 after, silent for 3.8 at most (a GL call of
the game's load that waits for the driver's lock), where a later one takes
7.6, 4.7 of them the opening (3.8 since 2026-12-25). One closed meanwhile is gone from the screen at
once, its process once each compiler has ended the program it is on. What a
player linked under another
export's set is forgotten as it starts (`shipped-set.txt` beside it). Its log
says `[Player] The opening played in ... ms, the longest frame of what moves in it ... ms` and
`[Player] The game's first picture is in, ... ms after the opening; the longest
the window did not answer ... ms, at ...`. A player's window is shown only once
its next step is the splash's first frame: it was shown first until 2026-12-31,
and on a busy machine stood black for thirty seconds while the warm-up's
contexts were made, which a click turned into Windows' "Not Responding". Since a
single GL call behind the splash may still wait longer than Windows' five
seconds, a player also asks Windows never to cover its window with that notice
(`PlayerSystem::KeepWindowUncovered`), for its whole run: a game that hangs for
good is closed from the taskbar or the Task Manager. To time a first start
again, start a copy of the export from another folder under another program
name, with an empty `GHOST_DATA_DIR`, since the driver keeps its cache by the
program.
The ground's own program (`GroundProgram.h`) is made only once a scene is
drawn, since its switches are the scene's, so it is compiled then, on a thread
with the context the warm-up leaves (`GLProgram::BeginCompileAhead`), while
the object program draws the same picture: 4 to 6.5 s the first time on this
machine (2026-12-23), in which one frame waits about a quarter of a second for
the driver's lock, and under 0.1 s from the driver's cache after. A player
holds its splash for it. The log says `[GLProgram] SceneRenderer/ground
compiled ahead in ... ms` and, when it is linked, `[GroundProgram] The ground
has a program of its own`, with the switches that asked for one more variant;
`game.render.groundProgram` counts the ground's draws, those by a program of
its own, and the variants, and says whether one is being compiled.
`game.render.passes` and `measure_render`'s `passes` give the frame pass by
pass: each pass's draw calls and vertices, and its GPU time between two
`GL_TIMESTAMP`s. With vsync on in a window, the wait for the display is
inside the last pass, "resolve and present", and so inside the whole span's
GPU time (7.5 ms at 120 Hz whatever was drawn, measured 2026-11-29): the
picture's cost is the passes before it, or the whole with vsync off.
Frame intervals mean nothing while the screen
is locked: vsync does not hold, and the swap waits on the window server, so a
locked machine shows both faster frames than its display and 26–31 ms spikes
with the GPU idle. `capture_frames '{"count":30,"directory":"/abs/dir"}'`
writes the next frames' target pixels as `frame-0000.png` and on while the
game steps exactly 1/60 s a frame, so two captures of a moving game are the
same frames, whatever each frame took.

A path-traced scene is checked the same way. `get_state`'s `rayTracing` says
whether this machine traces (`available`, and `reason` when it does not), the
kernels' state, what is pinned, and the tracer's own numbers (`tracer`: the
samples, the traced size, each stage's GPU milliseconds, `backend.memoryMB`).
`render_frames '{"count":256,"seed":1}'` holds the still picture at exactly
that many samples and answers once the GPU has added them, so two pictures of
one scene at one target size and seed are the same pixels, an editor's and an
exported player's alike; `capture_frames` then writes it without the editor's
chrome. `set_path_tracing_quality` pins the budget, the traced size and the
bounces (`{"bounces":0}` lights every hit as raster does), `set_window_size
'{"points":[w,h]}'` sizes the window (in a player, a framed one for the
session), which with the display's content scale and, in a player, its render
scale (`set_display`) sizes the target; the Scene view traces as the Game view does. `GHOST_RAY_TRACING=off` in an app's environment draws every
scene raster; `set_path_tracing_debug` (Debug builds only) holds the levers the
plan's milestones were verified with.

It needs nothing but Python 3: the PNG is decoded with `zlib`, since there is no
PIL or numpy on this machine. `--json` prints machine-readable output, and a
verification script can import its functions (`decode_png`, `fetch_screenshot`,
`Image.average`) by path.

The PNG is the framebuffer (Retina pixels). `POST /input` injects mouse and
keyboard events in window points, and
`GET /objects` lists every object's name, position, rotation and scale as JSON
(the `list_objects` command's data); CLAUDE.md lists the JSON bodies. `.claude/launch.json` has a `ghost-engine` configuration pointing at the
development bundle.

## Directory map

| Path | Contents | Tracked? |
| --- | --- | --- |
| `ghost-engine-source/cache/ghost-engine/` | Debug CMake tree (~530 MB, holds the FetchContent downloads); on Windows `dev.py build --debug`'s. | ignored |
| `ghost-engine-source/cache/optimized/` | Windows: the development editor's Release tree, `dev.py build`'s. | ignored |
| `ghost-engine-source/cache/ghost-engine-release/` | Release CMake tree + the staged bundle (~90 MB, only needed while exporting). | ignored |
| `ghost-engine-source/cache/ghost-engine/windows-x64/` | The Windows half cross-built for a Mac's Windows exports, when the tools are there. | ignored |
| `ghost-engine-workspace/` | Nothing tracked: both bundles plus the development build's own data. | ignored |
| `ghost-engine-workspace/export/` | `GE <n> - Dev.app` from the Debug tree, numbered and moved there by `bump-version.sh` (since 2026-12-06; Desktop/project-engine/exports before). | ignored |
| `archive/releases/` | `Ghost Engine <n>.app` (and its `.zip`) from `export.sh`; on Windows the shipping editor's `Ghost Engine <n>\` from `dev.py release` and the development one's `GE <n> - Dev\` from `dev.py build`, each with its `-symbols\` and its zip. | ignored |
| `ghost-engine-workspace/projects/`, `ghost-engine-workspace/work/` (project list, theme, logs, module cache, agent port, saves) | Runtime data of the Mac's development build; on Windows it is in `%LOCALAPPDATA%\Ghost Engine Dev[ (<worktree>)]`, and the workspace keeps `export/`, `editors/` and `work/screenshots/`. | ignored |

The release tree reuses the dependency *sources* already downloaded by the Debug
tree when it finds them, so an export does not re-clone anything.

## Troubleshooting

- **`tapi error: malformed file ... unknown architecture arm64e.x1`** — the build
  tree was configured against the CommandLineTools SDK instead of Xcode's. Check
  `xcode-select -p`, then reconfigure with the `CMAKE_OSX_SYSROOT` line above
  (`macos-sdk.sh` is where export.sh gets the same answer from).
- **Undefined symbols for something you just added** — the globs are
  re-checked on every build, so a file that is there is compiled; look for a
  platform list in `ghost-engine-source/CMakeLists.txt` that leaves it out.
- **`_LSOpenURLsWithCompletionHandler() failed with error -600`** — LaunchServices
  still knows about the instance that was just killed; wait for `pgrep -x "Ghost
  Engine"` to come up empty and open the bundle again.
