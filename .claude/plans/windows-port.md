# Windows port

**Status:** done (2026-10-11); Windows exports from a Mac since 2026-10-31.

## Problem

Ghost Engine is a macOS editor. The explicitly Apple code is small — about 800
lines: `Process.cpp`, `GameLoader.cpp`, `DeveloperTools.cpp`, the two `.mm`
files, the `__APPLE__` branches of `Constants.h`, `PlatformService.cpp` and
`GLBridge.cpp` — but three things the engine relies on without naming them do
not exist on Windows:

| macOS fact the engine stands on | Where | Windows |
|---|---|---|
| A dylib exports every symbol; a module links with `-undefined dynamic_lookup` and dyld binds it to the runtime the editor loaded | `ghost-engine-source/CMakeLists.txt:19`, `ProjectBuilder.cpp:553` | A DLL exports nothing unless told; a module must link an import library; data symbols need `dllimport` on the consumer |
| dyld merges same-named weak definitions; a static lib linked into two images is still one copy of its globals | `GhostBehaviour.h:264-268`, bend-gui and glad linked PUBLIC | Each image gets its own copy of a static lib's globals: BendGUI's frame state, glad's GL pointer table, entt's type counter |
| `xcode-select --install` is a one-click compiler; the editor calls `clang++` | `DeveloperTools.cpp`, `ProjectBuilder.cpp:543-555` | No compiler ships with Windows; engine and module must share one C++ ABI and one CRT |
| The `.app` bundle: `Contents/MacOS`, `Frameworks`, `Resources`, `PlugIns`, the ` - Debug` name marker, PlistBuddy, codesign, Trash, `open -R` | `Constants.h`, `PlatformService.cpp`, `bump-version.sh`, `EditorUIExportScene.cpp` | A folder; no signing; Recycle Bin; Explorer |
| A loaded dylib's file can be overwritten and deleted | `GameLoader.cpp:110-122`, `ProjectBuilder.cpp:632,706` | A mapped DLL can be renamed but not overwritten or deleted |
| `path::string()` is UTF-8; `HOME`; `posix_spawn`; `SIGTERM`; SUPER is Command | everywhere | ANSI code page (and `string()` THROWS on `ğ` under an English code page); `LOCALAPPDATA`; `CreateProcessW` with one quoted line; `TerminateJobObject`; CONTROL |

Everything else — GLFW, OpenGL 3.3 core (`#version 330 core` throughout), glad,
miniaudio (WASAPI, runtime-linked), cpp-httplib (winsock), EnTT, glm,
nlohmann_json, stb, `std::filesystem`, `std::thread` — is portable as it is.

## Goal

The editor builds, runs, builds a project's module, plays it, exports it and
answers the agent server on Windows, from this machine, with every milestone
landable in order and macOS kept true at each step — even though no Mac can
verify it now. A project directory is the same directory on both platforms. The
Windows editor is a plain Windows application (Ctrl for Cmd, Recycle Bin;
its title bar the editor's own since 2026-11-05, D7). Nothing a release needs
(installer, signing, redistributables, Cities' own Windows build) is in this
plan; it is named under "Out of scope".

Estimate: about 14 working days for one developer (M1–M7 below), the first
Windows editor opening around day 8.

## Decisions

**D1 — Toolchain: MSVC cl.exe from Visual Studio 2022 Build Tools, Ninja, the
dynamic CRT, one family for the engine and every editor-built module.** The
engine is built by cl.exe (v143) through Ninja; `python ghost-engine-source/dev.py
build` obtains the compiler environment by running `VsDevCmd.bat -arch=x64
-host_arch=x64 -no_logo` (corrected in M1: without `-host_arch` it picks the
x86-hosted cross compiler) through cmd.exe and parsing `set` (a developer script may use a shell;
the editor never does) and configures with `-G Ninja -DCMAKE_BUILD_TYPE=Debug
-DCMAKE_POLICY_VERSION_MINIMUM=3.5`. The root CMakeLists sets
`CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"` — never
`/MT`: `std::string`, `std::unique_ptr<IGame>`, vtables and `std::cout` (the log
tee) cross the exe/DLL/module boundary, so there must be one heap and one CRT.
The editor compiles a project's module with the SAME family: `DeveloperTools::Find`
under `_WIN32` consults `GHOST_VC_INSTALL_DIR` first (developer override), else
runs `%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe -latest
-products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property
installationPath -utf8`, reads `VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt`,
takes `VC\Tools\MSVC\<ver>\bin\Host<arch>\<arch>\cl.exe` for the editor's own
arch (`_M_X64`/`_M_ARM64`; the cross directories lack the mspdb DLLs) and checks
that c1xx.dll, c2.dll, mspdbcore.dll and link.exe sit beside it; finds the
Windows Kits root from `HKLM\SOFTWARE\WOW6432Node\Microsoft\Microsoft
SDKs\Windows\v10.0\InstallationFolder` first, then `Installed Roots`, and trusts a
root only when `Include\<ver>\um\windows.h`, `Include\<ver>\ucrt\stdio.h`,
`Lib\<ver>\um\x64\kernel32.lib` and `Lib\<ver>\ucrt\x64\ucrt.lib` all exist
(this machine's `KitsRoot10` names an empty directory). No vcvarsall is ever
spawned by the editor: every include directory goes in as `/I` (`/X` ignores a
stray INCLUDE) and every library directory as `/link /LIBPATH:`. The child's
environment is the editor's with four overrides through the list D5 adds to
`Process::Command`: `PATH=<that VC bin directory>` (so cl finds link.exe and
mspdbsrv.exe by the documented rule, not by the loader's beside-the-exe search),
`VSLANG=1033` (cl's diagnostics are localized through clui.dll; on this
Turkish-language Windows they read `hata C2065`, which `FirstErrorLine`'s "error"
substring search would miss), and `INCLUDE`/`LIB` cleared. The CRT flavour is the running editor's own
(`/MDd /D_DEBUG` when compiled with `_DEBUG`, else `/MD`) plus an explicit
`/D_ITERATOR_DEBUG_LEVEL=<the editor's value>`; flavour, toolset version, SDK
version and arch go into the module hash. When the logical command line would
exceed 16 KB the builder writes `@<build>\args.rsp` and hashes the logical list.
The user-facing install line names the three load-bearing components
explicitly, so a dropped `--includeRecommended` or a changed catalog cannot
silently lose the compiler (verified against the 17.14 catalog: the workload's
REQUIRED set is MSBuild and the UCRT; the toolset and the SDK are only
recommended): `winget install --id Microsoft.VisualStudio.2022.BuildTools
--override "--passive --norestart --wait --add
Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add
Microsoft.VisualStudio.Component.VC.Tools.x86.x64 --add
Microsoft.VisualStudio.Component.Windows11SDK.26100 --add
Microsoft.VisualStudio.Component.VC.CMake.Project"`. cl is probed with NO
arguments (today's `--version` probe makes cl exit 2) and accepted when it
started and exited on its own (`exitCode != -1`; a bare cl's exit code is
undocumented): its banner is localized and goes to stderr, so it is hashed as
`compilerVersion` but never parsed; the toolset version comes from the path.
cmake.exe and ninja.exe arrive with `VC.CMake.Project` under
`<install>\Common7\IDE\CommonExtensions\Microsoft\CMake\{CMake\bin,Ninja}` and
are not on PATH; `dev.py` resolves them from vswhere's installationPath. Diagnostics go to STDOUT as `file(line):
error Cnnnn:` by default; `/diagnostics:column` gives the `(line,col)` form the
Architect's repair turns quote.
*Rejected: a bundled llvm-mingw inside the editor (zero-install for users, but a
GNU-ABI island — the engine itself would have to be built with it — no PDB
debugging, an unsigned compiler Defender flags; see Q1). clang-cl as the
requirement (a second install on top of the Build Tools it still needs; accepted
as a drop-in since it shares the ABI). The Visual Studio generator (per-config
output directories break every POST_BUILD path).*
*Proposed 2026-10-11; Q1 is the user's.*

**D2 — Symbol export: export-all as the function net, explicit macros where data
or vtables cross, BendGUI/glad/glfw compiled into the one runtime image, EnTT
exported, a loader-side toolchain stamp.** `WINDOWS_EXPORT_ALL_SYMBOLS ON` on
`ghost-engine-runtime` exports every function. A new
`Infrastructure/GhostApi.h` defines `GHOST_API` (dllexport under
`GHOST_RUNTIME_EXPORTS`, PRIVATE on the runtime; dllimport otherwise; empty off
Windows) and `GHOST_MODULE_EXPORT` (dllexport on `_WIN32`, `visibility("default")`
elsewhere), with `#pragma warning(disable: 4251 4275)` under `_MSC_VER`. It goes
on exactly: `class GHOST_API Contexts`, `class GHOST_API IGame`, `class GHOST_API
SceneGame` (a module derives from them: one dll-interface base chain, no C4275,
and every member a module reaches — SceneGame's out-of-line ctor, dtor and
overrides, IGame's inline defaults — imported from the one runtime image through
`__imp_` thunks; export-all would also list the vftables since CMake 3.27, but
nothing relies on that, and LNK4197 on these two classes is expected), and
`GhostResolveModuleDirectory`.
`Contexts::Get<T>` stops reading `_APP`/`_GAME` and calls exported out-of-line
accessors `Contexts::App()`/`Game()`; `ServiceLocator` gains exported non-template
`Find(const std::type_info&)`/`Add(...)` that the inline templates call, so a
module never touches the DLL's `unordered_map` layout (verified: `type_index`
keys cross DLLs by decorated name on MSVC). `g_isPlaying` needs nothing: only the
runtime reads it. `glad.c` becomes a runtime source and bend-gui an OBJECT
library, both linked PRIVATE; glfw (a FetchContent STATIC target) is linked
PRIVATE too; their include directories are re-exported PUBLIC and on
`ghost-engine-api` INTERFACE. glad's own switch is used (`GLAD_GLAPI_EXPORT` +
`GLAD_GLAPI_EXPORT_BUILD` PRIVATE on the runtime and the bend-gui objects,
`GLAD_GLAPI_EXPORT` PUBLIC/INTERFACE and in module flags), so the vendored glad is
never edited; the `glad` target is no longer linked by anything (its include
directory only), so `glad.c` is compiled exactly once, and a module that lacks
`GLAD_GLAPI_EXPORT` fails to LINK rather than reading a second, empty table. EnTT stays undecorated, as on macOS: `ENTT_API` sits on the public
`type_index<Type>` template too, so a dllimport consumer fails to LINK for any
component type the runtime never instantiated (every type a `Game.cpp` adds);
the registry keys its pools by `type_hash`, a compile-time hash of `__FUNCSIG__`,
so a module reaching `Scene()`'s registry works as long as one compiler family
builds every image and `ENTT_STANDARD_CPP` is never defined; M5 checks it with a
`Game.cpp` that counts entities through `Scene()` against `/objects`.
`ghost-engine-api` gains `target_link_libraries(... INTERFACE
$<$<PLATFORM_ID:Windows>:ghost-engine-runtime>)` and `GLAD_GLAPI_EXPORT`, so a
CMake-built game (Cities) can link on Windows without a second engine change.
`GHOST_MODULE_EXPORT` goes on BOTH the four `extern "C"` prototypes in
`GameModule.h` and their definitions in `GHOST_GAME_MODULE_MADE_BY` (MSVC rejects
dllexport added only on a redeclaration). A fifth entry point
`GhostModuleToolchain()` returns `GHOST_MODULE_TOOLCHAIN`, a string the
preprocessor assembles from ABI family, `_MSVC_STL_VERSION`, CRT flavour
(`#ifdef _DLL`/`_DEBUG` branches yielding MD/MDd/MT/MTd), `_ITERATOR_DEBUG_LEVEL`
and arch (`_M_X64`/`_M_ARM64`; never the compiler patch version) — assembled
below `GameModule.h`'s `#include <string>`, because the two STL macros exist only
after a standard header, with a two-level stringize macro and an `#error` if
either is still undefined there, so a reordering cannot stamp the literal macro
name; empty off Windows; `GameLoader` compares it before `GhostCreateGame`
when both strings are non-empty and refuses with a line naming both.
`GhostBehaviour.h` replaces its two `__attribute__((visibility("hidden")))` with
`GHOST_BEHAVIOUR_HIDDEN`, defined in that header and keyed on `_WIN32` (empty: a
DLL's unexported symbols are already per-module, and an inline function's static
local is one instance per image). `BendGUI.h` gets `#ifdef DrawText #undef DrawText
#endif` after its includes (windows.h defines it). `GHOST_MODULE_ABI_VERSION` 34 →
35; `GHOST_BEHAVIOUR_ABI_VERSION` stays 4 (the macro is a spelling change, not a
shape change; SdkHash rehashes modules anyway). Fallback, recorded here: if
export-all exceeds 65,535 ordinals or misses OBJECT-library objects in M3, the
answer is an explicit `GHOST_API`/`BENDGUI_API` surface on every class the
inventory lists, never hand-trimming.
*Rejected: annotating every runtime class and BendGUI function now (the right
long-term shape, ~70 touch points on both platforms that cannot be verified on a
Mac today; it is the fallback and the follow-up). Export-all alone (a data or
vftable reference from inline code is LNK2001 — verified).*
*Proposed 2026-10-11.*

**D3 — Layout, data directory, version bump and subsystem: a folder named like
the bundle with `Resources/` and `PlugIns/` inside, `bump-version.cmake` on
Windows only, `%LOCALAPPDATA%` for release data, every exe GUI-subsystem.** On
Windows the editor is `ghost-engine-workspace/exports/Ghost Engine <n> - Debug/`
holding `Ghost Engine - Debug.exe`, `ghost-engine-runtime.dll` (+ `.pdb`),
`Resources/` (bend-gui-source/assets, ghost-engine-source/assets/icons only,
templates/scene-game, sdk/include, sdk/lib/ghost-engine-runtime.lib, GhostPlayer/)
and `PlugIns/`. CMake expresses both layouts with variables set once:
`GHOST_APP_DIR` (`$<TARGET_BUNDLE_DIR:X>` on Apple, `$<TARGET_FILE_DIR:X>` on
Windows — `TARGET_BUNDLE_DIR` is a generate-time error off Apple),
`GHOST_RUNTIME_SUBDIR` (`Contents/Frameworks` | `.`), `GHOST_RESOURCES_SUBDIR`
(`Contents/Resources` | `Resources`), `GHOST_PLAYER_DIR_NAME` (`GhostPlayer.app` |
`GhostPlayer`); every POST_BUILD copy uses them and the Apple values reproduce
today's commands byte for byte. `Constants::BundlePath()` on `_WIN32` is the exe's
parent (through a new `ExecutablePath` helper); `IsDevelopmentBundle` and
`FindWorkspaceDataDirectory` keep their code; `PlatformService` sets the working
directory to `BundlePath()/Resources`, so `BundleModulesDir()`'s
`current_path()/../PlugIns` and every relative asset path stay untouched.
`ApplicationSupportDirectory()` on `_WIN32` is
`SHGetKnownFolderPath(FOLDERID_LocalAppData)/Ghost Engine`. Version bump:
`ghost-engine-source/bump-version.cmake` (`file(READ)`/`math(EXPR)`/`file(WRITE)`
of version.txt with LF, `file(REMOVE_RECURSE)` of the previous numbered folder,
`file(RENAME ... RESULT)` with `FATAL_ERROR` naming the folder) run with
`${CMAKE_COMMAND} -P` as the last POST_BUILD step under `if(WIN32)`; `if(APPLE)`
keeps calling `bump-version.sh` verbatim (a `.sh` cannot be launched by cmd.exe,
and a Ninja POST_BUILD command is CreateProcess'd directly, so the `-P` form
works). All three Windows exes, the Debug editor included, are
`WIN32_EXECUTABLE` with `/ENTRY:mainCRTStartup` (a console window would steal
focus from the agent's screenshots); `LogService::TeeBuffer::overflow` returns the
character whenever the file half accepted it (verified: a GUI process has a null
`STD_OUTPUT_HANDLE`, and today one failed console write would stop the file log
too). `GhostEngine.rc.in` (icon from a committed `GhostEngine.ico`, VERSIONINFO)
is `configure_file`d into both exes under `if(WIN32)`, and `GhostEngine.manifest`
(`activeCodePage` UTF-8, `longPathAware` true and NO `dpiAware` element, because
an exe manifest DPI setting makes GLFW's own per-monitor-v2 call fail) is a
source of both, which CMake hands the linker to merge with its own (corrected in
M2: an `RT_MANIFEST` resource in the `.rc` would collide with the linker's
resource 1). `cmake_minimum_required` 3.17 (the floor `cmake -E rm`
already needs) and `CONFIGURE_DEPENDS` on every `file(GLOB)` (no more
`--reconfigure` for a new `.cpp` on either platform).
*Rejected: `bump-version.cmake` on both platforms (one mechanism, but the one
build step that breaks every Mac build when wrong, untestable now — follow-up). A
fixed folder name plus `build-number.txt` (loses the kill-by-path rule and the
marker-in-name CLAUDE.md states). Flattening Resources beside the exe. A
console-subsystem Debug editor.*
*Proposed 2026-10-11.*

**D4 — Module naming: manifests name a stem, the runtime appends the platform
extension, older manifests convert on read, trust hashes stay byte-identical on
macOS, the manifest `build` may be per-OS.** `Constants::ModuleExtension` is
`.dylib`/`.dll`/`.so`; `ProjectGameModule = "game"`, `FormerSceneModule =
"ghost-scene"`, `ModuleFileName(stem)` is the one place a file name is formed,
used by `ProjectService::ResolveModulePath`, `ModulePlayerGame`, `ProjectBuilder`
(output, `/Fe`, `-install_name`), `EditorUIExportScene`,
`EditorUIHomeScene::CanOpen`; comparisons use stems.
`LocalDataService::ReadManifest` strips a trailing `.dylib`/`.dll`/`.so` (logging
`Converted module name`) and the next save writes the stem, so Cities'
`cities.dylib` converts on open. `ProjectBuilder::SourceTreeHash` folds
`ModuleFileName(stem)` (the platform file name) so macOS hashes are byte-identical
to today's and no re-key code exists; on Windows a project asks for trust once,
correctly (a different compiler, a different binary).
`Constants::IsModuleArtefact(path)` = {.dylib, .dll, .so, .pdb, .lib, .exp, .ilk,
.obj} replaces the two `.dylib` tests (`ProjectTools::ListFiles`, the export
filter). The manifest's `build` stays a flat argv, OR an object keyed
`macos`/`windows`/`linux` from which `ReadManifest` picks the running OS into the
one `SavedProject.build` vector (one branch; keeps Cities valid on macOS); the
per-OS object holds `product` as well (`{"windows": {"build": [...], "product":
"..."}}`), because `product` (Cities: `build/player/Cities.app`) is as
OS-specific as `build` and the export reveals it (Q8).
`IsBuildFile` gains `.bat`/`.cmd`/`.ps1` and `CMakePresets.json` for the trust
hash. On Windows a build argv whose program resolves to `.sh`/`.bat`/`.cmd`/`.ps1`
is refused by `Process` (D5).
*Rejected: keeping `game.dylib` and mapping by stem at load (every listing and new
manifest would carry a macOS name on Windows). Rewriting the manifest per
platform on open (a shared directory would flip-flop). Re-keying trust on
conversion (logic that exists only to survive a rename).*
*Proposed 2026-10-11; Q3 is the user's.*

**D5 — Process on Windows: `CreateProcessW` from the same argv with MSVCRT
quoting, the program resolved first, scripts refused, restricted handle
inheritance, a Job Object per child, the AI request body in files on both
platforms.** `Process.cpp` keeps the public API and the line splitting; the body
moves to `ProcessPosix.cpp` (today's code verbatim) and `ProcessWin32.cpp`,
selected explicitly in CMake. Win32: a bare `arguments[0]` is resolved with `SearchPathW(<the PATH
value>, name, L".exe")` — PATH passed explicitly, because with a null path
`SearchPathW` searches the current directory first (posix_spawnp's semantics; a
missing PATH fails cleanly) — and a relative name WITH a directory part is made
absolute against `workingDirectory` (`.exe` appended when extensionless), since a
relative `lpApplicationName` would resolve against the editor's cwd, not the
child's; the result is passed as `lpApplicationName`; the resolved name, trailing dots and spaces trimmed and case-folded, is refused when it ends in
`.bat`, `.cmd`, `.ps1` or `.sh` ("not started: <name> is a script" — cmd.exe
re-parses `%`, `!` and newlines inside quotes, the BatBadBut class); naming
`cmd.exe` explicitly with its own `/c` argv is passed verbatim, because then the
author asked for a shell and the editor built no shell string. The command line is
built by the MSVCRT rule: argv[0] quoted only (never backslash-escaped), every
other argument bare when non-empty and free of space/tab/newline/quote, else
quoted with 2N+1 backslashes before an inner quote and 2N before the closing
quote, empty as `""`; UTF-8 → UTF-16 into a writable buffer; lines over 32,000
characters refused with a message. Pipes: `CreatePipe` with only the write end
inheritable, `STARTUPINFOEXW` with `STARTF_USESTDHANDLES` (stdout = pipe; stderr =
pipe when `readsStandardError` else NUL; stdin = NUL) and
`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` naming exactly those handles, so a cl spawned
by the builder thread never inherits the curl pipe the reply thread opened (two
threads spawn concurrently today; without this neither reader would see EOF).
Flags `CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT |
CREATE_UNICODE_ENVIRONMENT`, `lpCurrentDirectory` = workingDirectory; the environment is the
editor's, with `Process::Command` gaining an optional list of variable overrides
merged over the inherited block (D1 sets PATH, VSLANG, INCLUDE and LIB with it;
on POSIX the same list feeds `posix_spawnp`'s envp). A Job Object with a
non-inheritable handle and `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` is created, the
child assigned while suspended, then resumed; stop = `TerminateJobObject` (so
cl's link.exe dies and the pipe reaches EOF — `TerminateProcess` alone would hang
`RunStreaming` and `ProjectBuilder::Shutdown`); wait = `WaitForSingleObject` +
`GetExitCodeProcess`, codes ≥ 0xC0000000 map to -1; `ReadFile` until
`ERROR_BROKEN_PIPE`. The mechanics the verdicts pinned: `bInheritHandles` TRUE
with the list; every listed handle created inheritable and listed once (stdout
and stderr share the write end; the NUL handles opened inheritable; an unlisted
std handle leaves the child with an invalid one, a non-inheritable listed handle
makes `CreateProcessW` fail with `ERROR_INVALID_PARAMETER`); the parent closes
its write-end copy and `hThread` right after `CreateProcessW` or `ReadFile` never
sees EOF; the job has no BREAKAWAY flag and its handle lives until after the
wait; when `AssignProcessToJobObject` fails the child is resumed without a job,
stopped with `TerminateProcess`, and one line is logged. curl: on Windows the program is
`<GetSystemDirectoryW()>\curl.exe` explicitly (Git's curl ahead on PATH is never
picked; the System32 copy is Schannel-backed, verified present on this machine).
`AIService` on BOTH platforms writes the request body to
`<UserDataDir>/requests/<pid>-<n>.json` and the headers (with the key) to a curl
`--config` file, passes `--data-binary @<file>`, and deletes both after the call:
the 32,767-character command-line cap binds on the first request (the body is
~45 KB before any project file), and the key leaves argv everywhere.
*Rejected: running `.bat` through cmd.exe with escaping (refusal is the only
complete answer). `TerminateProcess` without a job. Inheriting all handles. A
WinHTTP transport (a second HTTP stack; out of scope).*
*Proposed 2026-10-11. CLAUDE.md's Process decision is reworded, not changed
(D12).*

**D6 — Module loading on Windows: `LoadLibraryExW` behind a three-call shim,
every module opened from a `reloaded/` copy, the `.pdb` beside it, open
directories never pruned, a dead-pid sweep at start.** `GameLoader.cpp` keeps
its stamp, copy and bookkeeping logic and wraps the three platform calls in
`#ifdef _WIN32`/`#else`: `LoadLibraryExW(wide, nullptr,
LOAD_WITH_ALTERED_SEARCH_PATH)` on a path asserted absolute (the flag is
undefined for a relative one; the module's import of `ghost-engine-runtime.dll`
binds by BASE NAME to the copy the exe mapped — which is also why a `/MD` module
in a `/MDd` editor loads a second CRT with no loader error at all, and why the
toolchain stamp of D2, not the loader, is the guard),
`GetProcAddress`, and for `GhostResolveModuleDirectory`
`GetModuleHandleExW(FROM_ADDRESS | UNCHANGED_REFCOUNT, (LPCWSTR)address, &module)`
+ `GetModuleFileNameW` in a growing buffer converted with
`WideCharToMultiByte(CP_UTF8)`; failure text appends
`FormatMessageW(GetLastError())`. On `_WIN32` `holdsPath` is always false, so
EVERY open, the first included, goes through `CopyForLoading` into
`module-cache/reloaded/<stem>-<pid>-<n>.dll` and the asked-for file is never
mapped: a manifest build can relink `cities.dll` in place, Home's delete can move
a listed project, and `ProjectBuilder`'s `remove_all` never meets a mapped file
(verified on this machine: a mapped DLL may be renamed but not overwritten or
deleted, and `std::filesystem::rename` never replaces an existing directory). The
module's `.pdb` is copied beside the reloaded copy and the builder links with
`/PDBALTPATH:%_PDB%` so the DLL names only `game.pdb` (the embedded path would
otherwise point at the `building/` directory the install step renames away).
macOS keeps today's first-open-in-place rule verbatim. `CanonicalPath`
lower-cases the wide path after `weakly_canonical` on Windows. New
`GameLoader::IsOpen(directory)`; `ProjectBuilder::PruneCache` skips those
directories and never counts a failed `remove_all` as pruned; the `remove_all` +
`rename` at install time gets one 100 ms retry on `ERROR_ACCESS_DENIED`
(Defender holds fresh PE files briefly); the sweep of `reloaded/` moves into
`GameLoader` (run once per process before the first copy — an exported player
goes through the same loader and would otherwise leave one DLL per launch under
`%LOCALAPPDATA%` with nothing to delete it) and deletes only copies whose pid
(from the file name) is not alive (`OpenProcess`/`GetExitCodeProcess` on Windows,
`kill(pid, 0)` on POSIX — the POSIX half is a macOS review item); a copy that
still cannot be deleted (`ERROR_ACCESS_DENIED`) is renamed aside, which a mapped
DLL allows. Under always-copy nothing in `module-cache/<hash>/` is ever mapped,
so pruning cannot meet a locked file; `IsOpen` stays as insurance.
*Rejected: always-copy on macOS too (changes `GhostModuleDirectory` of a
first-opened module, untested; natural follow-up). `MOVEFILE_DELAY_UNTIL_REBOOT`
(needs admin).*
*Proposed 2026-10-11.*

**D7 — Chrome, keys, DPI and GL: a decorated dark-captioned window, Ctrl in
place of Cmd through two helpers, points emulated in the bridge, 3.3 core
requested unconditionally and refused below.** Chrome: GLFW's default
decorations; `EditorUI::OperateDrag` returns at once off Apple; new
`bend-gui-source/src/BendGUINative.cpp` (compiled when NOT APPLE; the `#else`
block leaves `BendGUIMacOS.mm`, which is collected by the glob on Windows today
and handed to cl as C++) defines `InitNativeMacOSWindow` (on `_WIN32`:
`DwmSetWindowAttribute` 20 (`DWMWA_USE_IMMERSIVE_DARK_MODE`, Windows 10 20H1+),
35 (`DWMWA_CAPTION_COLOR`) and 34 (`DWMWA_BORDER_COLOR`, both Windows 11 22000+)
= `Theme::BackgroundDark`, each called unconditionally and its HRESULT logged
(an unknown attribute returns `E_INVALIDARG` with no side effect, so no version
read is needed), linking dwmapi, logging `DWM dark caption applied`; the file's
include order is `WIN32_LEAN_AND_MEAN`/`NOMINMAX`, `<windows.h>`, `<dwmapi.h>`,
then `BendGUI.h`, then `GLFW_EXPOSE_NATIVE_WIN32` with the GLFW headers,
because glad.h would otherwise define `APIENTRY` before windows.h redefines it;
the bend-gui OBJECT library compiles with its own PRIVATE `WIN32_LEAN_AND_MEAN
NOMINMAX _CRT_SECURE_NO_WARNINGS`, since the runtime's PUBLIC definitions do not
reach its compilation), `UpdateToolbarItemIcon` (no-op — it
has no non-Apple definition today and is dead on every platform: the toolbar
item list is empty), `StartWindowDrag` (no-op), `GetWindowCornerRadius` (0); the
call in `EditorUI.cpp:40` becomes unconditional; `homeX` (`EditorUIProjectScene.cpp:1858`)
is 16 off Apple. Keys: BendGUI's modifier checks are sixteen `glfwGetKey` polls (nine
SUPER, four ALT, three SHIFT), and a poll never sees an agent-injected key on any
platform (`ProcessKey` records no modifier; GLFW's key array is filled only by
real OS events — so chords in text fields cannot be driven through `/input`
today either); `ProcessKey` therefore records keys 340–347 into
`s_shiftDown`/`s_controlDown`/`s_altDown`/`s_superDown`, `static bool
IsCommandKeyDown()` in `BendGUI.cpp` reads that state (SUPER on Apple, CONTROL
elsewhere) and every poll is replaced, which also removes the null-`s_window`
hazard in the player; CLAUDE.md's `/input` docs state that a chord is sent as
modifier down, letter down and up, modifier up; `Input::Editor::IsCommandKeyDown()` over the latched keys serves
`ReadEditorShortcuts` (so an agent-injected 341 works); Ctrl+Y is accepted as redo
on Windows; Home/End, Ctrl+Arrow, Ctrl+Backspace and `GetDoubleClickTime` are
deferred (Q6). DPI: `GLBridge::Initialize` sets `GLFW_SCALE_TO_MONITOR`; off Apple
`GetWindowSize` returns framebuffer / content scale (rounded) and `GetCursorPos`
cursor / content scale, `IGLBridge` gains `GetContentScale`, so BendGUI's
pixelScale, `DrawGamePanel`'s mapping (with `std::lround`), GameHost's point
tolerances, PlayerMain and the agent server's "window POINTS" contract are
untouched (verified: the engine has no UI scale, only a pixels-per-point ratio,
and GLFW on Windows reports window size equal to framebuffer size at every
scaling); `BendGUI::SetWindowSizeLimits` multiplies by the content scale off
Apple. `/screenshot` stays in pixels, documented as content scale × points. GL: the
version 3.3, core-profile AND forward-compat hints become unconditional (no
deprecated call exists; forward-compat only removes wide lines, which nothing
uses); `glfwSetErrorCallback` is installed before `glfwInit` and routed to
`LogService`; after glad loads, `GLAD_GL_VERSION_3_3 == 0` fails `Initialize` with
a logged reason and a `MessageBoxW` on Windows (a machine without an ICD gives GDI
Generic 1.1, glad reports success, and the first `glGenVertexArrays` is a null
call with no log line), and `GL_VERSION`/`GL_RENDERER`/`GL_VENDOR` are logged
once. `WrapText` casts to `unsigned char` before `std::isspace` (an assertion
dialog under MSVC's debug CRT on any UTF-8 byte ≥ 0x80).
*Rejected: a frameless window with `WM_NCHITTEST`, custom caption buttons and DWM
frame extension (a week of edge cases for a look; Q2). Scaling in
`EditorUI::Render` with the bridge left raw (nine callers would each remember
the scale). Threading GLFW mods through `ProcessKey` (the agent server would have
to synthesise mods; follow-up).*
*Proposed 2026-10-11; Q2 and Q6 are the user's.*
*Chrome superseded 2026-11-05 at the user's request: the editor takes the
system's title bar off (`BendGUI::UseOwnTitleBar`, BendGUINative.cpp). GLFW's
procedure is wrapped: `WM_NCCALCSIZE` keeps the frame's sides and bottom (the
invisible resize edges) and gives the client area the caption, a maximised
window's top brought down by the frame it hangs off the screen by;
`WM_NCHITTEST` answers `HTTOP` along a restored window's top strip and
`HTCAPTION` where `EditorUI::IsWindowCaption` says the bar is empty (the
screen's drag area less every button and field BendGUI drew there last frame,
`BendGUI::IsOverWidget`), so the system drags, snaps, double-click-maximises
and opens the system menu itself and `OperateDrag` stays macOS's. The editor
draws minimise, maximise/restore and close in the system's own design, not the
editor's (`EditorUI::DrawWindowControls`, posted as `WM_SYSCOMMAND`): 46 points
wide, square, flush with the window's top right corner and as tall as the bar's
card reaches, Windows 11's washes and red, and the glyphs of Segoe Fluent Icons
(Segoe MDL2 Assets on Windows 10) drawn by GDI a texel a pixel
(`BendGUI::LoadSystemIconGlyph`); the bar's card ends short of them. Not done: Windows 11's Snap layouts
flyout on the maximise button (it wants `HTMAXBUTTON`), and Windows 10's top
border, which the system no longer draws.*

**D8 — Export, player, Recycle Bin and reveal on Windows: a `GhostPlayer/`
folder carried in Resources, export is a copy with no signing, `SHFileOperationW`
for the Recycle Bin, `SHOpenFolderAndSelectItems` on the build thread.** The
editor carries `Resources/GhostPlayer/` (GhostPlayer.exe, ghost-engine-runtime.dll,
Resources/bend-gui-source/assets, Resources/ghost-engine-source/assets/icons, an
empty PlugIns/); `Constants::PlayerApp` is `GhostPlayer` on Windows. Export writes
`<project>/export/<title>/` (`ExportedPlayerSuffix` `.app` | empty) by the same
recursive copy, then `<dest>/<PlayerModulesSubdir>/<ModuleFileName(stem)>` and
`<dest>/<PlayerResourcesSubdir>/project` through two new Constants tokens
(`Contents/PlugIns` | `PlugIns`, `Contents/Resources` | `Resources`) that
`ModulePlayerGame` reads through as well — today the exporter and the player
agree by two literal strings; the title is sanitised for NTFS (`\ / : * ? " < > |`,
control characters, trailing dots and spaces, reserved device names prefixed with
`_`, fallback `Game`); a failed `remove_all` of a previous export fails with
"Close the running game first". The xattr/codesign/verify block is `#ifdef
__APPLE__` (verified: Windows needs no signature to load; SmartScreen fires only
on files carrying Mark-of-the-Web, so a local export runs unprompted and a
DOWNLOADED copy gets a blocking prompt — the docs say so); on Windows the verify
step is an existence check of GhostPlayer.exe, the DLL, the module and
project.json, plus deleting `GhostPlayer.exe:Zone.Identifier` if present, status
"Exported <title>". Home's delete gets `LocalDataServiceWindows.cpp`: the
directory made fully qualified, refused with a reason when its root is
`DRIVE_REMOTE` (the shell would silently destroy instead of recycle), then
`SHFileOperationW{FO_DELETE, double-NUL path, FOF_ALLOWUNDO | FOF_NOCONFIRMATION |
FOF_SILENT | FOF_NOERRORUI}` with the result and `fAnyOperationsAborted` mapped to
`outReason` (verified: `IFileOperation` needs an STA, and miniaudio's
`ma_context_init` has already put the main thread in the MTA; `SHFileOperationW`
needs no COM). The rule, written beside `MA_COINIT_VALUE` in `MiniaudioConfig.h`:
the main thread is MTA from `AudioService::Bind`; main-thread shell calls use
COM-free APIs; a worker thread that needs COM initialises its own STA. Reveal on Windows runs on the export's build thread:
`CoInitializeEx(APARTMENTTHREADED)` + `ILCreateFromPathW` +
`SHOpenFolderAndSelectItems` + `ILFree` + `CoUninitialize`. CRT: dynamic (D1); a
Debug editor's export carries the Debug CRT and runs only where the Build Tools
are installed, which the Export status line says (Q5); copying the Release
redistributables is release packaging, out of scope.
*Superseded 2026-11-05: an export sent to a PC without the Build Tools failed
with "VCRUNTIME140D.dll was not found" (and MSVCP140D, VCRUNTIME140_1D,
ucrtbased). The Debug editor now carries a Release Windows player built
beside it with the same cl.exe, as the Mac's cross-build does, with the
toolset's redistributable C++ runtime beside it, and an export ships that,
the module built `/MD` for it (BUILD.md "Windows", "What an export ships").
The Debug player is shipped only when that kit is not built
(`GHOST_WINDOWS_PLAYER=OFF`).*
*Rejected: `IFileOperation` (unusable from an MTA thread, which the main thread
is). `explorer.exe /select,` through Process (quotes a comma-joined element whose
accepted spellings vary). Renaming `GhostPlayer.exe` to `<title>.exe` (cosmetic).
signtool with a self-signed certificate.*
*Proposed 2026-10-11; Q5 is the user's.*

**D9 — Scripts and the agent loop: one Python tool for Windows (`dev.py`) with
a doctor, a Python vendored-files hook, the macOS bash scripts untouched.**
`ghost-engine-source/dev.py` (Python 3.8+, stdlib only) carries the Windows loop:
`doctor` (vswhere answers, cl banner, cmake/ninja versions, `curl.exe` is the
System32 copy, `python` is CPython not the Store alias — on this machine today
`python` IS the Store stub — LongPathsEnabled, git `core.longpaths`/`autocrlf`,
the hook blocks a vendored path, and a two-file Ninja sample — an exe linking a
DLL that exports one function — built with the exact root flags and
`MultiThreadedDebugDLL`; from M3 on also the Process quoting round-trip through a
scratch exe), `build [--reconfigure]` (VsDevCmd environment captured per
invocation; stops THIS checkout's editor first by `Win32_Process.ExecutablePath`
prefix of its exports/, because the POST_BUILD copy and the folder rename fail on
mapped files; then configure when needed and `cmake --build --parallel`), `run`
(highest `exports/Ghost Engine (\d+) - Debug/`, the agent-port rule ported 1:1
from `run-debug.sh` with `git rev-parse --git-dir`/`--git-common-dir` normalised
via `os.path.normcase(os.path.realpath())`, other checkouts' ports from `git
worktree list --porcelain`, lowest free from 9091, written as ASCII bytes without
BOM, the API key copied into a worktree, `subprocess.Popen` detached), `stop`,
`screenshot [out.png]` (urllib with `X-Ghost-Agent`, 30 × 1 s, PNG magic and IHDR
size). `pixels-debug.py` is unchanged (port file read with `utf-8-sig`). The bash
scripts, `macos-sdk.sh`, `remove-stub-bundles.sh`, `export.sh` and
`bump-version.sh` are not edited. `.claude/hooks/guard-vendored.sh` is replaced
by `guard-vendored.py` invoked as `python
"$CLAUDE_PROJECT_DIR/.claude/hooks/guard-vendored.py"` (corrected during M3: the
cwd-relative form M1 shipped broke as soon as a `cd` moved the session into a
subdirectory, because a hook runs in the session's current directory; the
variable is expanded on Windows too) (`PureWindowsPath` → posix, lower-cased markers):
the bash hook calls `python3`, which on Windows is the Store alias that exits 9009
with an empty path, so today the guard would silently allow a vendored edit.
`.claude/launch.json` gains `ghost-engine-windows` (`python
ghost-engine-source/dev.py run`, port 9090); `.claude/settings.json` allows
`python ghost-engine-source/dev.py *`, `python ghost-engine-source/pixels-debug.py
*` and the `curl.exe` forms under the tool that runs them — its rules are keyed on
the tool name, and on this machine the PowerShell tool is a separate name from
`Bash(...)` (Q10). `.vscode/tasks.json` (whose default build task runs
`export-debug.sh`) gains a Windows build task through the per-OS `windows`
property; `.vscode/settings.json`'s policy flag stays. `dev.py run` protects a
copied API key the way `chmod 600` does: `icacls <key> /inheritance:r /grant:r
"%USERNAME%:F"`. `.gitattributes` (`* text=auto eol=lf`, `*.sh text
eol=lf`, `*.py text eol=lf`, `ghost-engine-source/version.txt text eol=lf`) and
`.gitignore` (`*.dll *.lib *.exp *.pdb *.ilk *.obj *.exe .vs/ out/ Thumbs.db
desktop.ini`). Agent docs state that key 343 (Cmd) on macOS is 341 (Ctrl) on
Windows.
*Rejected: PowerShell 5.1 twins (a second copy of every rule in a language with
BOM-writing cmdlets, no `&&` and a `curl` alias). `dev.py` on both platforms with
`.sh` shims (changes every macOS entry point CLAUDE.md names, untestable now;
Q4). Keeping the bash hook with a Windows-safe body (rests on the hook runner
being Git Bash).*
*Proposed 2026-10-11; Q4 is the user's.*

**D10 — Encoding, file-system and library semantics: UTF-8 active code page by
manifest plus `/utf-8`, `fs::path` into streams, `GetACP` logged, case-folded
project identity, LF everywhere, 16-hex cache names, httplib and miniaudio
settled.** Both exes embed the manifest from D3 and every target compiles with
`/utf-8 /permissive- /EHsc /Zc:__cplusplus` plus PUBLIC `WIN32_LEAN_AND_MEAN
NOMINMAX _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00` on the runtime (and in
module flags; `_WIN32_WINNT` is never set lower: httplib 0.38.0 `#error`s below
0x0A00). So `path::string()`, narrow `fopen`, `ifstream(std::string)` and argv are
UTF-8 process-wide (verified: without it `path::string()` THROWS on an
unrepresentable character such as `ğ` under an English code page, so
`Constants::UserDataDir()` would crash at startup, and nlohmann 3.11.3's `dump()`
throws on a non-UTF-8 byte). Belt and braces: `std::filesystem::path` to streams
where a one-token change (LogService, GltfLoader/ObjLoader, ProjectService's
ofstreams, the API key file, BendGUI `LoadFont`), `STBI_WINDOWS_UTF8` beside
`STB_IMAGE_IMPLEMENTATION` in `BendGUI.cpp`, `dump()` given
`json::error_handler_t::replace`, and `LogService::Bind` logs `GetACP()` on
Windows so a non-65001 value is visible. `LogService::Error` and every direct
`std::cerr` write (six `Error` sites, the chat reply at `AIService.cpp:585`,
BendGUI's shader and font failures, GLBridge's and WindowService's lines) never
reach `engine_execution.log` today — `Bind` tees `std::cout` only — so on a
GUI-subsystem exe they vanish; the tee covers `std::cerr` too and the raw
`std::cerr` lines become `LogService` calls (Q7: this changes macOS behaviour
as well). `pixels-debug.py`'s docstring and `--scale` help and
`AgentServer.h:30-34` say "twice the window points" and are doc sync points for
the content-scale rule. Case: `LocalDataService::LoadProject` and
`ProjectService::OpenProjectAt` normalise to
`weakly_canonical(dir).lexically_normal()`, list/trust/delete compare through
`SamePath()` (case-insensitive on `_WIN32`), and an existing projects.json row
differing only by case or separator is re-keyed with its trust kept (trust is
keyed by this string today: `c:\p` and `C:/p` would be two projects and lose
trust). CRLF: `ReadChatLog` strips a trailing `\r` and the chat log is written in
binary (a log written on Windows would otherwise lose every message when opened
on a Mac). `localtime_s`/`localtime_r`. `ProjectTools::Resolve` refuses
`has_root_name() || has_root_directory()` (`C:foo`, `\foo`, `//server/share` are
not `is_absolute()` yet escape the project) and reserved device names on writes.
MAX_PATH: module-cache directories are named by the first 16 hex characters of the
hash (`kBuilderVersion` bump), plus the manifest flag, `LongPathsEnabled` and
`core.longpaths` in the bootstrap. httplib: the dead `#include
"Plugins/httplib.h"` in `EditorUI.cpp:2` is deleted (it drags winsock2 and a
`WSAStartup` static into the editor exe); the runtime links `ws2_32` on WIN32
(the `#pragma comment(lib)` is MSVC-only); AgentServer's raw `setsockopt(&enable)`
(a compile error under MSVC: winsock takes `const char*`) becomes
`httplib::detail::set_socket_opt(socket, SOL_SOCKET, option, 1)` with
`SO_EXCLUSIVEADDRUSE` under `_WIN32` (verified: `SO_REUSEADDR` on Windows ALLOWS
a second listener, which would break the one-editor-per-checkout rule). miniaudio:
no link libraries (it `LoadLibrary`s ole32/avrt/dsound/winmm itself),
`MA_NO_RUNTIME_LINKING` never defined on Windows (it would disable every
backend), and the plan records that miniaudio initialises COM (MTA) on the main
thread at Bind (GLFW does not touch COM).
*Rejected: `u8string()`/`u8path` at every boundary (~70 sites and still misses
stb/miniaudio/`LoadLibrary` narrow calls). Keeping `.string()` and accepting ANSI
(a crash on the first non-ASCII user name).*
*Proposed 2026-10-11.*

**D11 — Platform abstraction: no Platform layer; per-file twins only where a
whole file is platform code, one `ExecutablePath` helper shared by both OSes,
explicit platform source lists in CMake.** New files:
`Infrastructure/ExecutablePath.h/.cpp` (`ExecutablePath()` = `_NSGetExecutablePath`
| `GetModuleFileNameW`; `ProcessId()` = `getpid` | `GetCurrentProcessId`;
`IsProcessAlive(pid)`) used by `Constants::BundlePath`, `PlatformService` (which
today duplicates the lookup), `GameLoader` and `ProjectBuilder` — the only macOS
code that moves, with identical results; `Infrastructure/ProcessPosix.cpp` +
`ProcessWin32.cpp`; `Contexts/Editor/Services/LocalDataServiceWindows.cpp` beside
the `.mm`; `bend-gui-source/src/BendGUINative.cpp`. CMake collects `*.cpp` only
(with `CONFIGURE_DEPENDS`), then `if(APPLE)` appends the `.mm` files and
`ProcessPosix.cpp`, `if(WIN32)` appends `ProcessWin32.cpp` and
`LocalDataServiceWindows.cpp`; bend-gui the same (the `*.mm` globs DO match on
Windows and CMake would compile the files as C++; `LocalDataServiceMacOS.mm` has
no `__APPLE__` guard at all). Everything else is `#ifdef _WIN32`/`#ifdef
__APPLE__` in place, and this is the complete list M7's grep checks against:
`Constants.h`, `PlatformService.cpp`, `GLBridge.cpp`, `GameLoader.cpp`,
`AgentServer.cpp`, `LogService.h/.cpp`, `Input.cpp`, `GhostApi.h`,
`ExecutablePath.cpp`, `GameModule.h`, `GhostBehaviour.h`, `Theme.h`,
`TextureLoader.cpp`, `MiniaudioConfig.h`, `BendGUI.h/.cpp`, `EditorUI.cpp`,
`EditorUIProjectScene.cpp` (`homeX`), `EditorUIExportScene.cpp`,
`EditorUIApiKeyScene.cpp`, `DeveloperTools.cpp`, `ProjectBuilder.cpp`,
`LocalDataService.cpp`, `ProjectService.cpp`, `ProjectTools.cpp`,
`AIService.cpp`, `ModulePlayerGame.cpp`. `<windows.h>` is included only
in `.cpp` files, never in a header the SDK ships; `WIN32_LEAN_AND_MEAN`/`NOMINMAX`
are PUBLIC so include order never matters.
*Rejected: `Infrastructure/Platform.h` with `PlatformMacOS.mm`/`PlatformWindows.cpp`
(the right seam for a Linux port, but a refactor of working macOS code the
maintainer cannot test; recorded as the follow-up shape). Ifdefs inside
`Process.cpp` and `GameLoader.cpp` too (Process's Win32 body is ~250 lines and
would bury the POSIX version).*
*Proposed 2026-10-11.*

**D12 — Docs, contracts, reworded decisions and ABI bumps, all in the same
commits; nothing is gated on a Mac and every macOS-touching change is a named
review item.** Per milestone, the commit that changes a fact fixes it in
CLAUDE.md, README.md, BUILD.md and SCENES.md: platform-neutral module wording
("the project's module, `game` — game.dylib on macOS, game.dll on Windows"), the
folder layout and the `Resources/`/`PlugIns/` twins, `dev.py` beside the `.sh`
scripts, the Windows traps (Build Tools install, the editor is stopped before a
build, an Explorer window inside exports/ blocks the rename, Ctrl in place of
Cmd, key 341 for 343), "/screenshot is content scale × window points (2 on
Retina, the display scale on Windows)", "Cmd+B on macOS, Ctrl+B on Windows",
export "signed ad hoc on macOS; an unsigned folder on Windows", "the system's
trash (Trash, Recycle Bin)". Four decided sentences in CLAUDE.md are REWORDED,
not changed: Process → "an argv vector handed to the OS process API —
posix_spawn on macOS, CreateProcessW with the MSVCRT quoting rule on Windows —
never a shell string the editor built; on Windows a .bat/.cmd/.sh/.ps1 program
is refused" (corrected in M3: the refusal is Windows-only, and macOS still runs
Cities' `./build.sh` through Process);
the marker → "a bundle (macOS) or output folder (Windows) whose name contains
` - Debug` is the development build and uses ghost-engine-workspace/debug-data/;
every other copy uses ~/Library/Application Support/Ghost Engine/ or
%LOCALAPPDATA%\Ghost Engine"; the SHARED-library rationale in the repo map → "a
game module links the runtime's exports: left undefined for dyld on macOS
(`-Wl,-undefined,dynamic_lookup`), resolved against ghost-engine-runtime.lib on
Windows"; the Trash sentence → "moves the directory to the system's trash". The
agent-server, floor, behaviour-is-C++, run-belongs-to-GameHost and scene
decisions are untouched. Header comments that are sync points get a sentence
each: `Process.h`, `Constants.h`, `ProjectBuilder.h`, `GameLoader.h`,
`DeveloperTools.h`, `LocalDataService.h`, `EditorUIExportScene.h`,
`EditorUIProjectScene.h`, `GhostBehaviour.h` (dyld and DLL), `GameModule.h`,
bend-gui `ARCHITECTURE.md` (its "cross-platform capable" claim is false for
linking today); `BehaviourSource.h`'s stale `BehaviourCompiler` sentence goes.
`every-project-native.md` and `one-project-shape.md` get a one-line "Changed by
windows-port.md (2026-10-11)" note at the top. The Architect system prompt,
`ProjectTools`' tool descriptions and the scene-game template are unchanged
(audited: no platform fact in any of them; only the two "This Mac has no
compiler" literals in `AIService.cpp:676` and `ProjectTools.cpp:442` take
`DeveloperTools::problem`'s text). ABI: `GHOST_MODULE_ABI_VERSION` 34 → 35 in M3;
`GHOST_BEHAVIOUR_ABI_VERSION` stays 4; `kBuilderVersion` 1 → 2 in M5. This plan's
Status carries the macOS review checklist that the first Mac session runs before
any further work.
*Proposed 2026-10-11.*

**D13 — Out of scope.** See the section at the end.

## Milestones

### M1 — Dev-machine bootstrap and doctor (0.75 d)

The Windows 11 machine can configure and compile C++ with CMake + Ninja + MSVC,
Git checks out LF files unchanged, long paths work, the vendored-files hook is a
Python script proven to block in this session, and `dev.py doctor` records every
toolchain fact the plan rests on. Nothing in the engine's build is touched yet.

- The maintainer runs (it elevates) the D1 winget line (`--norestart`, the
  workload plus `VC.Tools.x86.x64`, `Windows11SDK.26100` and `VC.CMake.Project`
  named explicitly); if cmake/ninja are absent afterwards, `winget install
  Kitware.CMake Ninja-build.Ninja`. Also a real CPython (`winget install
  Python.Python.3.12`): today `python` on this machine is the Store alias stub.
- Print for the maintainer the elevated `reg add
  HKLM\SYSTEM\CurrentControlSet\Control\FileSystem /v LongPathsEnabled /t
  REG_DWORD /d 1`; run `git config --global core.longpaths true` and `git
  config core.autocrlf false` for this checkout.
- `.gitattributes` and the Windows build-product lines in `.gitignore`; `git
  add --renormalize .` and confirm no content changes.
- `ghost-engine-source/dev.py` with `doctor` complete (cmake and ninja resolved
  from vswhere's installationPath, never from PATH; the SDK root printed with the
  four files that validate it; cl's banner printed verbatim with its observed exit
  code; a warning when `CL`, `_CL_`, `LINK`, `_LINK_` or `LIB` are set in the
  environment, which cl and link read) and `build/run/stop/screenshot` as stubs
  that say "lands in M2".
- `.vscode/tasks.json` gains the Windows build task (`python
  ghost-engine-source/dev.py build`) through the per-OS `windows` property, the
  macOS task unchanged.
- `.claude/hooks/guard-vendored.py` replaces the `.sh`; `.claude/settings.json`
  points at it and gains the dev.py/pixels-debug.py/curl.exe allow forms;
  `.claude/launch.json` gains `ghost-engine-windows`.
- This plan's Status → "M1 in progress"; commit `chore(build): bootstrap a
  Windows checkout`.

Files: `.gitattributes`, `.gitignore`, `.claude/settings.json`,
`.claude/launch.json`, `.claude/hooks/guard-vendored.py` (new),
`.claude/hooks/guard-vendored.sh` (deleted), `.vscode/tasks.json`,
`ghost-engine-source/dev.py` (new), `.claude/plans/windows-port.md`.

Acceptance: `python ghost-engine-source/dev.py doctor` exits 0 and prints a
vswhere installationPath, cl's banner verbatim (localized; its version is taken
from the `VC\Tools\MSVC\<ver>` directory, not parsed) with the observed exit code
of a bare cl, the four files that validated the SDK root, cmake 3.17+ and a
ninja version at their `Common7\IDE\CommonExtensions\Microsoft\CMake` paths, `C:\Windows\System32\curl.exe` with `Schannel`
in `curl.exe -V`, a CPython 3.8+ path, `LongPathsEnabled = 1`, and `sample: exe
ran, dumpbin lists HelloExport`. `echo
{"tool_input":{"file_path":"C:\\x\\ghost-engine-source\\src\\Plugins\\glad\\src\\glad.c"}}
| python .claude/hooks/guard-vendored.py` exits 2 and a path under src/Runtime
exits 0; an Edit tool call on `ghost-engine-source/src/Plugins/glad/src/glad.c`
in this session is refused with the hook's message. `git status` is clean after
renormalisation and `git ls-files --eol ghost-engine-source/version.txt` reports
`i/lf w/lf`.

### M2 — The build system configures on Windows and dev.py build/run exist (1.5 d)

`python dev.py build --reconfigure` generates the whole tree with Ninja
(compilation may still fail in source files), the folder layout, the version
bump and the POST_BUILD copies are expressed for both platforms through the D3
variables, the `.mm` files leave the non-Apple source lists, and every Apple-only
line is still present verbatim inside `if(APPLE)`.

- Root CMakeLists: `cmake_minimum_required(VERSION 3.17)`,
  `CMAKE_MSVC_RUNTIME_LIBRARY`, `add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/permissive-;/EHsc;/Zc:__cplusplus>")`
  — quoted (corrected in M1: unquoted, CMake splits the `;`-list before
  evaluating the expression and cl receives `"$<1:/utf-8"`).
- Engine CMakeLists: GLOB `*.cpp` with `CONFIGURE_DEPENDS`, `if(APPLE)` appends
  the `.mm` files and `ProcessPosix.cpp`, `if(WIN32)` appends `ProcessWin32.cpp`
  and `LocalDataServiceWindows.cpp` (empty TUs now, filled in M3/M4); the D3
  layout variables and every POST_BUILD path rewritten through them;
  `elseif(WIN32)` link block (`ws2_32 user32 gdi32 shell32 ole32 dwmapi`;
  GLFW's own target links nothing — its user32/gdi32/shell32 imports are
  satisfied by CMake's default `CMAKE_CXX_STANDARD_LIBRARIES`, which nothing may
  clear — and `opengl32` is never linked: GLFW and glad `LoadLibrary` it and glad
  takes every entry point from `glfwGetProcAddress`) and PUBLIC defines;
  `WINDOWS_EXPORT_ALL_SYMBOLS ON`, `GHOST_RUNTIME_EXPORTS` and
  `GLAD_GLAPI_EXPORT_BUILD` PRIVATE, `GLAD_GLAPI_EXPORT` PUBLIC/INTERFACE, no
  EnTT defines (D2); `glad.c` as a runtime source and the `glad` target unlinked;
  `ghost-engine-api` links the runtime on Windows and carries `GLAD_GLAPI_EXPORT`;
  bend-gui OBJECT and glfw linked PRIVATE with include dirs re-exported;
  `WIN32_EXECUTABLE` + `/ENTRY:mainCRTStartup` on both exes; editor
  `RUNTIME_OUTPUT_DIRECTORY` the named folder and GhostPlayer
  `player/GhostPlayer`; `assets/icons` only (the iconset's `.psd` ships today and
  `export.sh` deletes it afterwards);
  `-DRUNTIME_IMPORT_LIB=$<TARGET_LINKER_FILE:ghost-engine-runtime>` to
  `copy-project-sdk.cmake` on WIN32. Note `cmake -E rm` (3.17) and the glad
  CMakeLists are vendored (the hook blocks it; only its include dir is used).
- bend-gui CMakeLists: OBJECT library (export-all scans a directly linked
  OBJECT library's objects and NOTHING from a STATIC one, so this is what makes
  BendGUI exported at all), `*.cpp` GLOB, `if(APPLE)` `BendGUIMacOS.mm` else
  `BendGUINative.cpp`, dwmapi and PRIVATE `WIN32_LEAN_AND_MEAN NOMINMAX
  _CRT_SECURE_NO_WARNINGS` on WIN32.
- `copy-project-sdk.cmake`: optional `RUNTIME_IMPORT_LIB` copied to `sdk/lib/`.
- `bump-version.cmake` (Windows call site only) proven standalone with `cmake
  -P` in the scratchpad BEFORE wiring: rename, stale sibling removed, LF without
  BOM, `FATAL_ERROR` naming the folder when a file inside is open.
- `assets/GhostEngine.ico` (from the iconset PNGs), `GhostEngine.rc.in`,
  `GhostEngine.manifest` (UTF-8 + longPathAware, no dpiAware), `configure_file`d
  into both exes under `if(WIN32)`.
- `dev.py build` (VsDevCmd capture, stop-editor-first, configure, build), `run`,
  `stop`, `screenshot`; BUILD.md gains the Windows requirements and commands;
  CLAUDE.md "Build and run" names dev.py; commit `build(engine): configure the
  engine on Windows`.

Files: `CMakeLists.txt`, `ghost-engine-source/CMakeLists.txt`,
`bend-gui-source/CMakeLists.txt`, `ghost-engine-source/copy-project-sdk.cmake`,
`ghost-engine-source/bump-version.cmake` (new), `ghost-engine-source/assets/GhostEngine.ico`,
`GhostEngine.rc.in`, `GhostEngine.manifest` (new), `ghost-engine-source/dev.py`,
`ghost-engine-source/BUILD.md`, `CLAUDE.md`.

Acceptance: `python ghost-engine-source/dev.py build --reconfigure` reaches
`-- Generating done` with no CMake error and fails only inside `cmake --build`
(compile/link errors are listed in this plan's Status). `cmake -P
ghost-engine-source/bump-version.cmake` in the scratchpad turns `Ghost Engine -
Debug` into `Ghost Engine 259 - Debug`, deletes a pre-existing `Ghost Engine
258 - Debug`, writes `259\n` (`Format-Hex` shows `32 35 39 0A`), and exits
non-zero naming the folder when a file inside is held open. `git diff` of the
two CMakeLists shows every Apple-only line still present verbatim inside
`if(APPLE)`; `grep -n 'mm' bend-gui-source/CMakeLists.txt
ghost-engine-source/CMakeLists.txt` shows `.mm` only inside `if(APPLE)` blocks.
`python ghost-engine-source/dev.py run` with no built folder prints the same "no
Debug build in exports" error the bash script does and exits 1.

### M3 — The runtime compiles and links as ghost-engine-runtime.dll (3.5 d)

Every runtime translation unit compiles with cl.exe, the DLL links with its
import library and exports the functions plus the data glad needs, the SDK check
compiles `GhostBehaviour.h` alone, Process and the loader shim work in a scratch
exe, and the module contract carries the export decoration and the toolchain
stamp.

- `Infrastructure/GhostApi.h`; `class GHOST_API Contexts`/`IGame`/`SceneGame`;
  exported `Contexts::App()`/`Game()` called by `Get<T>`;
  `ServiceLocator::Find`/`Add` non-template exported, templates calling them;
  `GHOST_API GhostResolveModuleDirectory`; `GHOST_MODULE_EXPORT` on prototypes
  and definitions; `GhostModuleToolchain()`/`GHOST_MODULE_TOOLCHAIN`;
  `GHOST_MODULE_ABI_VERSION` 35; `GHOST_BEHAVIOUR_HIDDEN` inside
  `GhostBehaviour.h` keyed on `_WIN32`, comment reworded (dyld and DLL).
- `Infrastructure/ExecutablePath.h/.cpp`; `Constants.h` loses
  `<mach-o/dyld.h>`, `BundlePath()` on `_WIN32`, `ApplicationSupportDirectory()`
  via `SHGetKnownFolderPath`; `ModuleExtension`, `ProjectGameModule`,
  `FormerSceneModule`, `ModuleFileName()`, `IsModuleArtefact()`, `PlayerApp`,
  `ExportedPlayerSuffix`, `PlayerModulesSubdir`, `PlayerResourcesSubdir`;
  `PlatformService` sets the working directory to `BundlePath()/Resources` on
  `_WIN32`.
- `ProcessPosix.cpp` (today's body) and `ProcessWin32.cpp` per D5; `Process.h`
  comment reworded.
- `GameLoader.cpp`: the three-call shim, always-copy on `_WIN32`, pdb copy
  beside the reloaded copy, `IsOpen(directory)`, case-folded `CanonicalPath`,
  FormatMessage text, `IsProcessAlive` sweep helper.
- `AgentServer.cpp`: `httplib::detail::set_socket_opt` with
  `SO_EXCLUSIVEADDRUSE` under `_WIN32`; `LogService`: TeeBuffer fix, `std::cerr` teed too and the raw
  `std::cerr` lines in BendGUI, GLBridge and WindowService turned into
  `LogService` calls (Q7), `GetACP()` logged,
  `logFile.open(std::filesystem::path)`.
- `GLBridge.cpp`: hints unconditional, `glfwSetErrorCallback`,
  `GLFW_SCALE_TO_MONITOR`, 3.3 refusal + GL_VERSION line, points emulation,
  `GetContentScale` on `IGLBridge`.
- BendGUI: `#undef DrawText`, modifier state recorded in `ProcessKey` and
  `IsCommandKeyDown()` over it (all sixteen polls replaced), `unsigned char` in
  `WrapText`, `STBI_WINDOWS_UTF8`, `SetWindowSizeLimits` scaled,
  `BendGUINative.cpp` with the four functions; `Input::Editor::IsCommandKeyDown()`.
- `TextureLoader`/`GltfLoader`/`ObjLoader`: `fs::path` to streams where a
  one-token change.
- Build `ninja ghost-engine-runtime ghost-behaviour-sdk-check` until clean; a
  scratch exe against the import library runs the Process and loader probes;
  header comments and the reworded CLAUDE.md decision sentences; commit
  `feat(engine): build the runtime as a Windows DLL`.

Files: `src/Runtime/Infrastructure/{GhostApi.h, ExecutablePath.h, ExecutablePath.cpp,
Constants.h, ServiceLocator.h, ServiceLocator.cpp, Process.h, Process.cpp,
ProcessPosix.cpp, ProcessWin32.cpp, Input.h, Input.cpp, Bridges/GLBridge.cpp,
Bridges/IGLBridge.h, TextureLoader.cpp, GltfLoader.cpp}`,
`src/Runtime/Contexts/{Contexts.h, Contexts.cpp, Game/IGame.h, Game/SceneGame.h,
Game/GameModule.h, Game/GameLoader.h, Game/GameLoader.cpp,
Services/PlatformService.cpp, Services/AgentServer.cpp, Services/LogService.h,
Services/LogService.cpp}`, `src/Runtime/Behaviour/GhostBehaviour.h`,
`bend-gui-source/src/{BendGUI.h, BendGUI.cpp, BendGUIMacOS.mm, BendGUINative.cpp}`,
`CLAUDE.md`.

Acceptance: `ninja -C ghost-engine-source/cache/ghost-engine ghost-engine-runtime
ghost-behaviour-sdk-check` exits 0 and `ghost-engine-runtime.dll` and `.lib`
exist. `dumpbin /exports ghost-engine-runtime.dll` lists
`GhostResolveModuleDirectory`, a `?BeginFrame@BendGUI@@` symbol,
`?App@Contexts@@`, `?Find@ServiceLocator@@`, `glad_glClear` (DATA) and
`GLVersion`; `dumpbin /exports | find /c ""` is below 65535; `dumpbin
/dependents` lists `USER32.dll`, `GDI32.dll`, `SHELL32.dll`, `WS2_32.dll`,
`dwmapi.dll`, `VCRUNTIME140D.dll`/`MSVCP140D.dll`, no `OPENGL32.dll` and
nothing static. A scratch exe linked
against the import library: `Process::RunCapture({"build.bat"})` → not started;
`RunCapture({"curl.exe","--version"})` → exit 0 with `curl ` on the first line;
`RunCapture({"cl.exe"})` with readsStandardError → the banner line; the arguments
`a "b" \c\`, an empty string and `C:\dir with space\` round-trip through `python
-c "import sys; print(repr(sys.argv[1:]))"` unchanged; a `curl.exe` planted in the editor's working directory is NOT the
one run (PATH is searched, never the cwd); a `tools\echo.exe` named relative to
a `workingDirectory` other than the editor's cwd runs from there; `RunStreaming`
of a python that spawns a sleeping grandchild, whose callback returns false after 1 s,
ends both processes (`Get-CimInstance Win32_Process` shows neither) and returns
-1. `grep -n '__attribute__' ghost-engine-source/src/Runtime/Behaviour/GhostBehaviour.h`
shows only the macro definition; `GHOST_MODULE_ABI_VERSION 35` and
`GHOST_BEHAVIOUR_ABI_VERSION 4`.

### M4 — The editor and GhostPlayer link, the editor opens to Home and answers the agent server (3 d)

`dev.py run` starts `Ghost Engine <n> - Debug/Ghost Engine - Debug.exe` with a
dark Windows caption, the agent server listens, /screenshot and /objects answer
at 100 % and 150 % scale, New Project writes a stem manifest, Home's delete
recycles, and the chat says what to install. No project builds yet.

- `LocalDataServiceWindows.cpp` (Recycle Bin, D8); `LocalDataService.cpp`: stem
  strip on read, extensionless write, per-OS `build` object, `localtime_s`,
  binary chat log and `\r` strip; `ProjectService`: `ModuleFileName` at every
  reader/writer, stem comparison, `SamePath()` normalisation and re-key;
  `ProjectFiles`/`ProjectBuilder`/`ModulePlayerGame`/`EditorUIHomeScene` use the
  mapped name.
- `EditorUI.cpp`: unconditional `InitNativeMacOSWindow`, `OperateDrag` early
  return off Apple, delete the dead httplib include; `EditorUIProjectScene.cpp`:
  `homeX`, `Input::Editor::IsCommandKeyDown()` + Ctrl+Y in `ReadEditorShortcuts`,
  `std::lround` in `DrawGamePanel`.
- `EditorUIExportScene.cpp`: destination suffix, NTFS sanitising, subdir tokens,
  `#ifdef __APPLE__` around xattr/codesign, Windows verify + Zone.Identifier
  strip, `SHOpenFolderAndSelectItems` reveal, "Close the running game first";
  `IsModuleArtefact` and hidden-attribute skip in the filter.
- `AIService.cpp`: curl body/config files and the System32 curl path (the
  `<pid>-<n>` counter atomic, because `EditorUIApiKeyScene.cpp:51-58` runs
  `ValidateApiKey` on a thread concurrently with the reply worker — that thread
  is detached today, against the threading contract, and becomes a joinable
  member joined in the scene's destructor; the key file at `:23`/`:33` opens by
  `fs::path`), `dump()` error handler, `DeveloperTools::problem` in the
  no-compiler line;
  `ProjectTools.cpp`: `IsModuleArtefact`, root-name/device-name refusals,
  platform-neutral "no compiler" text.
- `DeveloperTools.cpp`: `_WIN32` branch that for now returns the install
  sentence; `ProjectBuilder.cpp`: `ProcessId()`, `IsBuildFile` additions,
  hidden-by-attribute (`Thumbs.db`, `desktop.ini`), script-program refusal for
  manifest builds; the dead-pid sweep of `reloaded/` lives in `GameLoader` (once
  per process, before the first copy), so an exported player sweeps its own cache.
- Build the whole tree, fix link errors, run; take the first screenshot and read
  the GL_VERSION and GetACP lines; repeat the click probe at 150 % display scale.
- Docs: CLAUDE.md "Verify without hands" (content scale, key 341, Recycle Bin),
  README requirements line; commit `feat(engine): open the editor on Windows`.

Files: `src/Editor/Contexts/Editor/Services/{LocalDataServiceWindows.cpp,
LocalDataService.cpp, ProjectService.cpp}`, `src/Editor/Contexts/Editor/Builder/{ProjectFiles.cpp,
ProjectBuilder.cpp, DeveloperTools.cpp}`, `src/Editor/Contexts/Editor/UI/EditorUI.cpp`,
`.../ProjectScene/EditorUIProjectScene.cpp`, `.../HomeScene/EditorUIHomeScene.cpp`,
`.../ExportScene/EditorUIExportScene.cpp`, `.../ApiKeyScene/EditorUIApiKeyScene.cpp`, `src/Editor/Contexts/Editor/AI/{AIService.cpp,
ProjectTools.cpp}`, `src/Player/ModulePlayerGame.cpp`,
`src/Runtime/Contexts/Game/GameLoader.cpp` (the sweep), `CLAUDE.md`, `README.md`.

Acceptance: `python ghost-engine-source/dev.py build` exits 0 and
`ghost-engine-workspace/exports/Ghost Engine <n> - Debug/` holds `Ghost Engine -
Debug.exe`, `ghost-engine-runtime.dll`, `Resources/sdk/include/Behaviour/GhostBehaviour.h`,
`Resources/sdk/lib/ghost-engine-runtime.lib`, `Resources/templates/scene-game/src/Game.cpp`,
`Resources/GhostPlayer/GhostPlayer.exe` beside its own DLL, and `PlugIns/`;
`version.txt` advanced by one and the previous numbered folder is gone; `dumpbin
/symbols "Ghost Engine - Debug.exe"` defines no `?BeginFrame@BendGUI` and
`/dependents` names `ghost-engine-runtime.dll`. `dev.py run` exits 0 and within
10 s `ghost-engine-workspace/debug-data/logs/engine_execution.log` contains `Ghost
Agent Protocol Listening on 127.0.0.1:9090`, a `GL_VERSION` line beginning with
3.3 or higher, `GetACP 65001`, `DWM dark caption applied`, and more than five
lines; no console window exists; in a worktree `debug-data/agent-port` is ASCII
digits without BOM. `curl.exe --max-time 5 -H "X-Ghost-Agent: m4" -o shot.png
http://127.0.0.1:9090/screenshot` writes a PNG whose IHDR width is 1280 × the
content scale; `python ghost-engine-source/pixels-debug.py --file shot.png sample
10,10` is `Theme::BackgroundDark` (40,38,37 ±2); `GET /objects` on Home returns
`{"running":false,"objects":[]}`; a request without `X-Ghost-Agent` gets 400; a
second editor of the same checkout logs `Could not listen on`. At 100 % and again
at 150 % display scale, `/input` down, `/screenshot`, up at the Settings button's
point coordinates from SCENES.md changes the screenshot by more than 1 % of
pixels, and the New Project click creates `debug-data/projects/<date>/project.json`
with `"module": "game"` and `src/Game.cpp`, the log naming the install sentence in
a `[Build]` line. Opening a project whose manifest says `"module": "game.dylib"`
logs `Converted module name` and the manifest reads `"module": "game"` after
Home; a second open by `c:/users/pc/...` adds no row to projects.json; a project
directory named with `ğüş` opens and its path appears in projects.json as UTF-8
bytes. Home's delete on a test project: `(New-Object -ComObject
Shell.Application).NameSpace(10).Items()` lists its name and projects.json no
longer does.

### M5 — The editor builds a project's module with cl.exe and runs it (3 d)

Opening a scene-game project compiles `src/**/*.cpp` into
`module-cache/<16hex>/game.dll` with the discovered MSVC toolset, the module loads
from a `reloaded/` copy with its stamp accepted, Play runs it with physics and
behaviours, Ctrl+B reports Cached, an AI turn's `build` tool succeeds, and a
wrong-flavour module is refused by name.

- `DeveloperTools`: struct gains `includeDirectories`, `libraryDirectories`,
  `defines`, `toolchainIdentity`; `_WIN32` `Find()` per D1 (override, vswhere,
  VCToolsVersion, Kits registry, cl banner — cl has no `--version`; run bare, the
  banner is on stderr, accepted when it exits on its own — `Architecture()`
  x64/arm64, the four neighbours of cl.exe checked); the macOS branch untouched.
- `ProjectBuilder`: the Windows flag list (`/nologo /std:c++17 /EHsc
  /permissive- /utf-8 /O1 /Z7 /X /diagnostics:column` — `/Z7`, not `/Zi`:
  `/Zi` writes `vc143.pdb` into the project directory and leaves mspdbsrv.exe
  alive inside the job holding a file under `building/` open, which the install
  rename would meet — `/MDd /D_DEBUG` or `/MD`,
  `/D_ITERATOR_DEBUG_LEVEL=<editor's>`, `/LD /DNOMINMAX /DWIN32_LEAN_AND_MEAN
  /D_WIN32_WINNT=0x0A00 /D_USE_MATH_DEFINES /DGLAD_GLAPI_EXPORT`,
  `/I<sdk>/include /Isrc` + toolchain includes, `/Fo<build>\
  /Fe<build>\game.dll` — `/Fo` is load-bearing: cl writes `.obj` into the working
  directory otherwise and `FilesUnder(src)` would hash them as code — sources,
  `/link /DLL /DEBUG /LIBPATH:<sdk>/lib ghost-engine-runtime.lib` + toolchain
  libpaths `/INCREMENTAL:NO /PDB:<build>\game.pdb /PDBALTPATH:%_PDB%`, the child
  started with the D1 environment overrides — PATH, `VSLANG=1033`, INCLUDE and
  LIB cleared — and its diagnostics read from stdout, where cl writes them); response file
  above 16 KB; SDK requirement and hash cover `sdk/lib`; `toolchainIdentity` and
  CRT flavour in the hash; 16-hex cache names; `kBuilderVersion` 2; prune skips
  `GameLoader::IsOpen`; rename retry; compiler file name in diagnostics.
- Run: open the New Project from M4, watch the `[Build]` lines, fix flag problems
  until the module loads; then `/exec` one turn with the API key and confirm the
  Architect's `build` tool round-trips; build a module by hand with `/MD` into a
  cache directory and open it to see the stamp refusal.
- BUILD.md "Projects the editor builds" gains the Windows command line and the
  locked-DLL rule; CLAUDE.md's "BUILT BY THE EDITOR" bullet names cl.exe and
  Ctrl+B; commit `feat(ai): build a project's module with MSVC`.

Files: `src/Editor/Contexts/Editor/Builder/{DeveloperTools.h, DeveloperTools.cpp,
ProjectBuilder.h, ProjectBuilder.cpp}`, `ghost-engine-source/BUILD.md`, `CLAUDE.md`.

Acceptance: opening the template project logs `[Build] ...cl.exe` lines ending
in success; `debug-data/module-cache/<16 hex>/game.dll` and `game.pdb` exist;
`debug-data/module-cache/reloaded/game-<pid>-1.dll` and `.pdb` exist; `dumpbin
/exports game.dll` lists `GhostCreateGame`, `GhostModuleAbiVersion`,
`GhostModuleDisplayName`, `GhostModuleDirectory`, `GhostModuleToolchain`;
`dumpbin /imports game.dll` names `ghost-engine-runtime.dll` and no `glad_`
symbol is defined locally. `GET /objects` lists the template scene's objects
(including `Main Camera`) with the positions scene.json states; `/screenshot` at
the viewport centre is not the panel colour. Clicking Play at `(win_w/2, 26)`
with a screenshot between down and up logs `Play button toggled: ON`, `/objects`
reports `"running":true` and a Rigidbody object's y decreases between two reads
1 s apart; Stop restores the positions byte-for-byte; a behaviour's `OnCollision`
log line reaches `engine_execution.log`. Injecting Ctrl+B (keys 341 + 66,
screenshot between) logs `[Build] Cached` for an unchanged tree; editing
`src/Game.cpp` outside the editor shows `Build and run it?` and a build after
`Build it` produces a new `<hash>/` directory while the old one is left (it is
open) with no "could not be moved" line; after a relaunch the dead copies are
gone from `reloaded/`. With the API key, `POST /exec {"cmd":"make a red cube"}`
ends with `[AIService] Tool build` success, `/objects` gains one object, and
`pixels-debug.py sample` at its projected centre reads a red-dominant colour; a
deliberately broken behaviour's `Tool build: The build failed:` line contains
`src/behaviours/<Name>.cpp(<line>,<col>): error C` and the turn repairs it, with
the Windows UI language left as it is (Turkish on this machine), because the
child runs with `VSLANG=1033`; a `Game.cpp` that counts the entities carrying a
`MeshRendererComponent` through `Scene()` logs the same number `/objects` lists
(EnTT undecorated, one compiler family). A
module built by hand with `/MD` into `module-cache/<hash>/game.dll` is refused
with a log line naming both toolchain strings and the editor keeps running; with
`vswhere.exe` renamed, the chat shows "The game needs a compiler to build, and
this PC has none: install the Build Tools for Visual Studio ...". A manifest
whose `build` names `build.sh` logs `build: build.sh is a script; on Windows name
an executable` and spawns nothing; a manifest whose `build` is `{"windows":
["cmake.exe", "--build", "build"], "macos": ["./build.sh"]}` runs cmake.exe.

### M6 — Export and the standalone player on Windows (1.5 d)

Export writes `<project>/export/<title>/` with the player, module and project,
reveals it in Explorer, and the exported `GhostPlayer.exe` runs the game
standing alone and answers the agent server when the editor is closed.

- Verify the carried `Resources/GhostPlayer/` layout and that `PlatformService`
  in the player sets its working directory to its own `Resources`;
  `ModulePlayerGame` resolves `PlugIns/<stem>.dll` through `ModuleFileName` and
  the subdir token.
- Run an export through the Export scene (`/input` on the Export button),
  inspect the folder, close the editor and start `<title>/GhostPlayer.exe` from a
  different working directory.
- Test the title sanitiser with a project titled `Game: Part 2.`, the "Close the
  running game first" path with the exported player left running, and the reveal.
- Docs: CLAUDE.md and SCENES.md export bullets ("signed ad hoc on macOS; an
  unsigned folder on Windows; SmartScreen prompts on a downloaded copy"),
  BUILD.md Export's Windows subsection; commit `feat(engine): export a Windows
  player`.

Files: `.../ExportScene/EditorUIExportScene.cpp`, `src/Player/ModulePlayerGame.cpp`,
`src/Player/PlayerMain.cpp`, `src/Runtime/Infrastructure/Constants.h`, `CLAUDE.md`,
`ghost-engine-source/SCENES.md`, `ghost-engine-source/BUILD.md`.

Acceptance: after Export the log says `Exported <title>` and
`<project>/export/<title>/` contains `GhostPlayer.exe`, `ghost-engine-runtime.dll`,
`PlugIns/game.dll`, `Resources/project/project.json`, `Resources/project/scene.json`,
`Resources/bend-gui-source/assets/fonts/`, and NO `src/`, `project_log.txt`,
`*.pdb` or `*.lib`; `Get-Item <exe> -Stream *` shows no `Zone.Identifier`. With
the editor closed, starting `GhostPlayer.exe` from `%TEMP%` logs `Ghost Agent
Protocol Listening on 127.0.0.1:9090` and `Opened module` in
`%LOCALAPPDATA%\Ghost Engine\logs\engine_execution.log`, `/objects` returns
`"running":true` with the same object names as the editor listed, and
`/screenshot` is not blank at the centre; `dumpbin /dependents GhostPlayer.exe`
names only system DLLs, the runtime DLL and the Debug CRT; a second launch of
the export leaves exactly one live copy under `%LOCALAPPDATA%\Ghost
Engine\module-cache\reloaded\`. A project titled
`Game: Part 2.` exports to `export/Game_ Part 2/` and opens; a second export
while that player runs fails with "Close the running game first" and leaves the
previous folder intact; the log line `Revealed <path>` appears and no `open`
spawn is logged. `grep -rn 'Contents/PlugIns\|Contents/Resources'
ghost-engine-source/src` shows only the two Constants tokens; `git status` clean
after the commit.

### M7 — Contract sweep and plan close (1 d)

Every doc, header comment and plan states the two-platform facts once, the stale
sentences are gone, a full rebuild plus one complete agent loop passes as
regression, and this plan's Status records exactly what the next macOS session
must verify.

- Grep-driven sweep over CLAUDE.md, README.md, BUILD.md, SCENES.md,
  ARCHITECTURE.md, bend-gui ARCHITECTURE.md and the header comments for
  `dylib|PlugIns|\.app|Cmd\+|posix_spawn|xcode|codesign|Trash|Retina|twice the|--scale|run-debug.sh|export-debug.sh|dynamic_lookup`
  (including `pixels-debug.py`'s docstring and `AgentServer.h`) and reword each
  per D12; delete `BehaviourSource.h`'s stale sentence.
- Add the "Changed by windows-port.md" notes to `every-project-native.md` and
  `one-project-shape.md`; write the macOS review checklist and the export-all
  fallback note into this plan's Status.
- Final full rebuild on Windows and one complete agent loop (build, run,
  screenshot, objects, Play/Stop, Ctrl+B, exec, export, delete) as regression;
  commit `docs(engine): state the Windows port` and set Status: DONE pending
  macOS verification.

Files: `CLAUDE.md`, `README.md`, `ghost-engine-source/BUILD.md`,
`ghost-engine-source/SCENES.md`, `ghost-engine-source/ARCHITECTURE.md`,
`bend-gui-source/ARCHITECTURE.md`, `.claude/plans/windows-port.md`,
`.claude/plans/every-project-native.md`, `.claude/plans/one-project-shape.md`,
`src/Runtime/Behaviour/BehaviourSource.h`.

Acceptance: `grep -rn 'game.dylib\|ghost-scene.dylib\|cities.dylib\|dynamic_lookup'
CLAUDE.md README.md ghost-engine-source/*.md` returns only lines that also name
the Windows twin (`.dll`, `ghost-engine-runtime.lib`) in the same sentence. `grep
-n 'Cmd+B' CLAUDE.md` returns only lines that also say `Ctrl+B`; `grep -n 'twice
the window points' CLAUDE.md` returns nothing; `grep -rln 'windows.h' ghost-engine-source/src/Runtime bend-gui-source/src
--include=*.h` is empty (no `<windows.h>` in a header the SDK ships), and `grep
-rln '__APPLE__\|_WIN32\|_MSC_VER' ghost-engine-source/src bend-gui-source/src`
lists only the files D11 enumerates. The
M4–M6 acceptance commands all pass again on the final build and `git status` is
clean with version.txt committed.

## macOS review checklist (for the first Mac session)

Every change below touches code macOS runs, lands without a Mac to verify it,
and keeps the Apple logic textually where it was. The first macOS session runs
this list before any other work:

- The vendored-files hook is now `python .claude/hooks/guard-vendored.py`
  (M1). A Mac with only `python3` on PATH (no Homebrew or python.org `python`)
  runs no guard: the hook fails with 127, which Claude Code reports but does not
  treat as a refusal. Check `echo '{"tool_input":{"file_path":"/x/ghost-engine-source/src/Plugins/glad/src/glad.c"}}'
  | python .claude/hooks/guard-vendored.py; echo $?` prints the refusal and 2;
  if `python` is missing, link it (or a shim) before editing anything.

- `./ghost-engine-source/export-debug.sh --reconfigure` still produces `Ghost
  Engine <n> - Debug.app` (CMake: bend-gui as OBJECT, `glad.c` as a runtime
  source, glfw PRIVATE, include dirs re-exported, `CONFIGURE_DEPENDS`, the D3
  layout variables, `cmake_minimum_required` 3.17, `assets/icons` only).
- `./ghost-engine-source/run-debug.sh` opens Home; a chat turn completes through
  the curl `--config`/`--data-binary @file` path and `requests/` is empty after.
- A project from before opens: `Converted module name game.dylib -> game`, no
  trust prompt (the hash folds the platform file name, so it is unchanged).
- Cmd+B rebuilds; Cmd+Z/Cmd+Shift+Z undo and redo (the command-key helpers).
- Export passes `codesign --verify --deep --strict`; the exported `.app`
  answers `/objects`; Home's delete still moves the directory to the Trash.
- `GhostModuleToolchain()` is empty on macOS and the loader's comparison is
  skipped; `GHOST_MODULE_ABI_VERSION 35` rebuilds every cached module once.
- The `reloaded/` sweep at Bind (`kill(pid, 0)` half) deletes only dead-pid
  copies; `ExecutablePath()` answers the same path `_NSGetExecutablePath` did.
- `Contexts::App()/Game()` and `ServiceLocator::Find` behave as the inline reads
  did (the editor, a module and the player all resolve services).
- Pixel diffs of Home and a Scene view against the build before the port are 0.
- From M2: the POST_BUILD copies are formed from `GHOST_RUNTIME_SUBDIR`
  (`../Frameworks`) and `GHOST_RESOURCES_SUBDIR` (`../Resources`) and must
  expand to exactly the paths they had (`cmake --build ... -- VERBOSE=1`, or the
  generated `build.make`); `bump-version.sh` now sits inside `if(APPLE)`;
  `ProcessPosix.cpp` is compiled on macOS as an empty file until M3 fills it;
  the `glad` target is `EXCLUDE_FROM_ALL` and unlinked (a project that links
  `glad` itself still builds it); the editor's link line no longer names
  `libbend-gui.a`, `libglad.a` or `libglfw3.a` (they are inside the dylib);
  `.app` contents: `Contents/Resources/ghost-engine-source/assets/` holds
  `icons/` only.
- From M3: `Process` is `Process.cpp` (lines, `LastStartFailure`) over
  `ProcessPosix.cpp`, which holds the old body; with no
  `environmentOverrides` the child gets `environ` as before, and a failed
  spawn now records `<program>: <strerror>`. A build of Cities through
  `./build.sh`, a chat turn through curl, and a project build through clang
  still work. BendGUI's Cmd shortcuts (copy, paste, cut, select all,
  line start/end, word jumps with Option) read modifiers latched from key
  events instead of `glfwGetKey`; check each in a text field, and that a Cmd
  held while the window loses focus does not stick. `std::cerr` and
  `LogService::Error` lines now reach `engine_execution.log`, the log stays
  written when the console write fails, and it gains `GL_VERSION`,
  `GL_RENDERER`, `GL_VENDOR` lines and any `[GLFW]` error. The window hints
  are unconditional but were already set on macOS. `BendGUIMacOS.mm` lost its
  dead non-Apple `#else` block. `Contexts::Get` goes through `App()`/`Game()`
  and `ServiceLocator` through `Find`/`Add`. GameLoader's sweep of dead copies
  in `module-cache/reloaded/` runs on macOS too (`kill(pid, 0)`).
- From M4: LogService is registered before the window, so the log now opens
  with GLFW's and GL's lines; `LogService::Log`/`Error` take a lock. Manifests
  are written with stems (`"module": "game"`); trust hashes fold the file name,
  so a trusted project is not asked about again — but `IsBuildFile` now hashes
  `CMakePresets.json`, `.bat`, `.cmd` and `.ps1` beside a manifest `build`, so a
  build-command project holding one (Cities?) is asked once. A per-platform
  `build` object round-trips through a save. Project paths are normalised with
  `weakly_canonical` (symlinks resolved) and compared through `SamePath`. The
  chat log is written in binary and read with `\r` stripped. The export filter
  skips every `IsModuleArtefact` (`.pdb`, `.lib`, ... too). The chat's
  no-compiler sentence is now "The game needs a compiler to build, and " +
  DeveloperTools' problem. `kArchitectSystemPrompt` is split into three
  literals (same bytes). The API key scene's check thread is joined. The
  EditorUI log line reads "Binding the native window...".

### macOS review result (2026-10-11, build 266)

Every item passed; baselines were shot from build 258 before building.

- Hook: this Mac had only `python3`, so the guard did not run. A user-level
  shim (`~/.local/bin/python` → Homebrew's `python@3/libexec/bin/python`)
  fixed it; the probe exits 2 and 0, and a live Edit of glad.c was refused.
- `export-debug.sh --reconfigure` built `Ghost Engine 266 - Debug.app`, with
  13 warnings, none new: missing `override` in EditorUIProjectScene.h and one
  `sprintf`. The generated POST_BUILD recipes match 258's except the
  `assets/icons` copy. GhostPlayer's are identical. The editor and player link
  lines lost `libbend-gui.a`, `libglad.a` and `libglfw3.a`, the runtime links
  `glad.c.o`, `BendGUI.cpp.o` and `BendGUIMacOS.mm.o`, `glad` is outside `all`,
  and the editor defines no BendGUI state (only `NativeToolbarItem` template
  instances). The player carries the same runtime dylib byte for byte.
- Pixel diffs against 258: a Scene view 0 px, the Game view 0 px, Home 0 px
  except the Cities label, which is dimmed until its module is rebuilt for ABI 35.
- Every project logs `Converted module name ... -> <stem>` and opens with no
  trust prompt, Cities included (it holds no CMakePresets/.bat/.cmd/.ps1). The
  manifest is rewritten with the stem on the next save. Cities' tracked
  `project.json` now says `"cities"`, which a build from before the port
  cannot open (it resolves `<dir>/cities` literally).
- ABI 35 rebuilt the editor-built module once (new cache key); a New Project
  reused it. Cities rebuilt through `./build.sh`, and through Cmd+B
  (`./build.sh --player`, by `Process`).
- Cmd+B, Cmd+Z and Cmd+Shift+Z; the text-field chords Cmd+A/C/V/X, Cmd+Right and
  Option+Left, driven through `/input`. A Cmd held across a focus loss was
  checked in code only: GLFW's `_glfwInputWindowFocus` releases every held key
  through the key callback, which reaches `BendGUI::ProcessKey`.
- A chat turn (`/exec`, `edit_file`, `build`, reload) went through the curl
  `--config` and `@file` path. `requests/` held each call's pair only while
  it ran and was empty after. `kArchitectSystemPrompt` matches master's 26,481
  bytes.
- Export: `codesign --verify --deep --strict` passes. The `.app` answers
  `/objects` (running) and draws the scene. Home's delete put the project in
  the Trash.
- A per-platform `build` object (`windows` only) round-trips through a save.
- `ExecutablePath()` equals `_NSGetExecutablePath`, and `IsProcessAlive` is
  true for its own pid and for pid 1 (EPERM) and false for a dead pid. The
  editor never runs the GameLoader sweep against another process's copy:
  `ProjectBuilder::Bind` still empties `reloaded/` at launch, as on master.
  The sweep then runs once, at the editor's first copy, and finds the
  directory empty. A player never copies on macOS.
- The log opens with the GLFW and GL lines (`GL_VERSION 4.1 Metal - 91.7`,
  Apple M2 Pro); no `[GLFW]` error.

## Risks

- **Export-all misses an OBJECT-library object, a vftable or data symbol beyond
  Contexts/IGame/SceneGame/glad, or exceeds 65,535 ordinals.** M3 links a scratch
  exe and M4 the editor before any feature work; any LNK2001 names the symbol and
  gets `GHOST_API`; `dumpbin /exports | find /c` checks the limit; the recorded
  fallback is the explicit surface, never hand-trimming.
- **A CRT or STL flavour mismatch between the runtime DLL and a module crashes
  at the first cross-image free instead of failing to load.** The builder takes
  the flavour from the editor's own macros and hashes it;
  `GhostModuleToolchain()` is compared before `GhostCreateGame` and M5 loads a
  wrong-flavour module on purpose to see the named refusal.
- **BendGUI, glad or glfw end up in two images and the editor draws nothing or
  the top bar stops taking clicks** (the bug `engine-as-platform.md` records).
  bend-gui OBJECT, `glad.c` a runtime source, glfw PRIVATE; M4 checks `dumpbin
  /symbols` of the exe for no BendGUI definition; M5 checks a module imports glad
  from the DLL.
- **Locked files**: a `reloaded/` copy cannot be deleted while mapped
  (`ERROR_ACCESS_DENIED`, 5, not a sharing violation), Defender holds a fresh
  `game.dll` during the rename, a running editor, an Explorer window inside
  exports/, or a developer who double-clicked `Resources/GhostPlayer/GhostPlayer.exe`
  blocks the folder rename at build time. Always-load-from-copy (so nothing in
  `<hash>/` is ever mapped), the dead-pid sweep with rename-aside as its
  fallback, `IsOpen` as insurance, one retry on ACCESS_DENIED, `dev.py` stopping
  the editor before the build, `bump-version.cmake` naming the locked folder;
  BUILD.md lists Explorer previews, debuggers and the carried player.
- **The macOS build regresses from the shared changes and no Mac can show it
  now.** Every shared change is in the review checklist; Apple-only logic stays
  verbatim inside `if(APPLE)`/`#ifdef __APPLE__`; the macOS flag list and
  `bump-version.sh` are untouched.
- **`dev.py`'s VsDevCmd capture misparses an environment** (quotes or non-ASCII
  in PATH) so Ninja cannot find cl while the editor's own discovery works.
  `dev.py` prints the installationPath and the cl.exe it chose, honours
  `GHOST_VC_INSTALL_DIR` like the editor, parses `set` output as UTF-8 after `chcp
  65001`, and M1's doctor proves the sample build before the engine is attempted.
- **GL context**: Remote Desktop, a VM or the basic display adapter gives GL 1.1.
  3.3 core is requested unconditionally and refused with a logged reason and a
  `MessageBoxW`; development happens on the physical console.
- **DPI**: points emulation produces off-by-one rects or the agent's `/input`
  points miss buttons at 150 %. `std::lround` in `DrawGamePanel`,
  `SetWindowSizeLimits` scaled, every `glfw*` size/cursor call grepped during
  M3; M4's click probe runs at 100 % and 150 %.
- **The UTF-8 manifest is ignored** (pre-1903 Windows, an exe started through a
  tool that strips manifests) and a non-ASCII user name throws out of
  `Constants::UserDataDir` at startup. `GetACP()` is logged at Bind, README
  states the 1903 floor, `fs::path` stream opens and the `dump()` error handler
  make the common paths survive, and M4 opens a project under a `ğüş` directory.
- **MSVC compile errors in code the inventory did not read** (min/max macros,
  `ssize_t`, `<unistd.h>` includes, C4996, `/bigobj` on `SceneService.cpp`).
  NOMINMAX and WIN32_LEAN_AND_MEAN are PUBLIC, `_CRT_SECURE_NO_WARNINGS` is set,
  `/WX` is off; M3 and M4 budget a compile-fix pass per file.
- **The `reloaded/` dead-pid sweep deletes a copy a live editor maps, or pid
  reuse makes a stale copy look alive.** A copy is deleted only when
  `OpenProcess` fails or `GetExitCodeProcess` reports exited; a reused pid keeps
  a copy one more start; two editors per checkout are already forbidden.
- **The cl command line approaches the 32 KB cap** with many behaviours and long
  Program Files paths. `@args.rsp` above 16 KB; Process refuses over 32,000
  characters as the backstop.
- **A module reaching `Scene()`'s registry sees wrong pools** because
  `type_hash` strings differ between images, or because someone adds the
  `ENTT_API` macros back (which make a module's own component types fail to
  link). One family (cl.exe) builds every image, `ENTT_STANDARD_CPP` is never
  defined, EnTT stays undecorated as on macOS, and M5's acceptance counts
  entities through `Scene()` against `/objects`.
- **A build-number race between the Mac and the PC on the same commit.** Already
  the case between two worktrees; conflicts resolved by taking the higher.

## What was verified (claims with a verdict)

Confirmed against documentation, the vendored sources, or a test on this
machine: a Windows DLL cannot link with unresolved symbols (no `dynamic_lookup`
twin; `/FORCE:UNRESOLVED` yields a crashing image); export-all leaves DATA and
vftable references needing `dllimport`; `std::type_index` crosses DLLs by
decorated name on MSVC and clang-cl; `extern "C"` entry points need an export
decoration for `GetProcAddress`; `GetModuleHandleExW(FROM_ADDRESS)` +
`GetModuleFileNameW` replaces `dladdr`; a mapped DLL can be RENAMED but not
deleted or overwritten (tested here with a loaded copy of version.dll), and
`LoadLibrary` of the same path returns the same HMODULE; `path::string()` under
MSVC goes through the ANSI code page and THROWS on an unrepresentable character,
the `activeCodePage` manifest fixes it process-wide on Windows 10 1903+; GLFW
3.3.8 declares per-monitor-v2 awareness itself and reports window size equal to
framebuffer size; cpp-httplib 0.38.0 needs `ws2_32`, `#error`s below
`_WIN32_WINNT 0x0A00`, and the raw `setsockopt(int*)` is a compile error;
miniaudio 0.11.21 links nothing and runtime-loads its backends; `curl.exe` 8.21
with Schannel is in System32 on this machine; `CreateProcessW` quoting is the
MSVCRT rule and a `.bat` is run through cmd.exe; `SHFileOperationW` with
`FOF_ALLOWUNDO` recycles without COM while `IFileOperation` needs an STA; an
unsigned local export runs and only a downloaded copy prompts; MSVC and MinGW
ABIs are incompatible for the C++ types crossing `IGame`, and `/MD` vs `/MDd`
must match; vswhere is at its fixed path and clang-cl needs `/vctoolsdir` +
`/winsdkdir` rather than `/winsysroot` on a normal install; 3.3 core hints are
safe on every vendor; `MACOSX_BUNDLE` is ignored off Apple but
`$<TARGET_BUNDLE_DIR>` is a generate-time error and a `.sh` POST_BUILD cannot
run.

Corrections those verdicts forced into the decisions: `g_isPlaying` needs no
export; `GHOST_MODULE_EXPORT` must be on the prototypes too; `GHOST_BEHAVIOUR_ABI_VERSION`
stays 4; `SHFileOperationW` instead of `IFileOperation`; the System32 curl path
explicitly; the request body in a file on both platforms; `SO_EXCLUSIVEADDRUSE`;
the points-emulation is a pixels-per-point question, not a UI-scale one; the
`.mm` files are collected by the glob on Windows today; the Debug editor must be
GUI-subsystem too.

## Assumptions

Precise sentences the plan rests on that were not among the twenty claims. A1–A14
were attacked after the synthesis the same way (a Windows-facts refuter and a
check against this code each); the verdicts and what they changed: A1 partly
(components named explicitly, cmake/ninja off PATH, SDK root validated by four
files), A2 partly (`Host<arch>\<arch>` only, PATH set to the VC bin directory,
the four neighbours checked), A3 partly (localized banner, undocumented exit
code, diagnostics on stdout, `/diagnostics:column`), A4 partly (export-all scans
a directly linked OBJECT library and no STATIC one; vftables are listed from
CMake 3.27 as non-DATA and nothing relies on it), A5 partly (the reason for
`GHOST_API` on IGame/SceneGame reworded), A6 partly (EnTT undecorated), A7 partly
(the stamp's placement and stringizing), A8 confirmed, A9 partly (GLFW links
nothing itself; opengl32 never linked), A10 confirmed with the include order, A11
partly (polls never see injected keys; recorded state instead), A12 partly
(`SearchPathW` searches the cwd unless PATH is passed; relative names resolved
against the working directory), A13 confirmed, A14 confirmed (binding by base
name; the stamp guards the CRT). A15–A30 are unverified; the first milestone
that touches each one verifies it, and `dev.py doctor` records A1–A3 on this
machine. The bullets below keep their original wording except where marked:

- A1 *(verified partly, corrected into D1)* The winget line installs cl.exe,
  link.exe, the Windows 11 SDK 10.0.26100 with `um\windows.h` and `ucrt\`,
  cmake.exe and ninja.exe under `Common7\IDE\CommonExtensions\Microsoft\CMake`,
  and vswhere.exe at its path — only when the toolset, SDK and CMake components
  are named or `--includeRecommended` survives; the workload's required set
  alone carries no compiler.
- A2 The native `Hostx64\x64` cl.exe, invoked by absolute path with `/X` and
  explicit `/I` directories, finds c1xx.dll, c2.dll, mspdbcore.dll and link.exe
  beside itself and links a DLL with `/link /LIBPATH:` with INCLUDE, LIB and
  PATH unset.
- A3 *(verified partly, corrected into D1 and M5)* A bare `cl.exe` writes a
  localized banner to stderr and `usage:` to stdout; its exit code is believed 0
  but undocumented, so `dev.py doctor` records it on this machine; `--version`
  exits 2. Diagnostics go to stdout as `file(line): error Cnnnn:`, and
  `/diagnostics:column` adds the column.
- A4 `WINDOWS_EXPORT_ALL_SYMBOLS` includes the objects of an OBJECT library
  listed among the target's sources, exports vftables as DATA, and the runtime
  stays under 65,535 ordinals.
- A5 A `__declspec(dllexport)` class exports its vftable and out-of-line members
  so a module's inline derived destructor links through the import library.
- A6 *(verified partly, corrected into D2)* EnTT 3.13.0's `entt/core/attribute.h`
  (not `config/macro.h`) defines `ENTT_API` as dllexport under `ENTT_API_EXPORT`
  and dllimport under `ENTT_API_IMPORT`, and `type_info.hpp` applies it to the
  public `type_index<Type>` template as well as to the counter's class — so a
  dllimport consumer fails to link for any type the runtime never instantiated,
  which is why the plan leaves EnTT undecorated. Still assumed: `type_hash`
  strings from `__FUNCSIG__` agree between images built by the same cl.exe
  family. Never define `ENTT_STANDARD_CPP`.
- A7 `_MSVC_STL_VERSION`, `_ITERATOR_DEBUG_LEVEL`, `_DLL`, `_DEBUG` and `_M_X64`
  are defined at compile time in cl.exe and clang-cl, and v143 patch versions
  stay binary-compatible with the same STL major and CRT flavour.
- A8 `glad_gl*` bound through `__declspec(dllimport)` data imports in a module
  compiled by cl.exe resolves against the runtime DLL's exported table.
- A9 GLFW 3.3.8 builds its Win32 backend from FetchContent under cl.exe, links
  user32/gdi32/shell32 itself, and only `opengl32` is linked by the runtime.
- A10 `DwmSetWindowAttribute` 20 (Windows 10 20H1+) and 35/34 (build 22000+)
  recolour the caption of the HWND `glfwGetWin32Window` returns, and
  `GLFW_EXPOSE_NATIVE_WIN32` compiles inside `BendGUINative.cpp` without pulling
  windows.h into a header.
- A11 GLFW key codes 341/345 and 343/347 are the same on every platform, and the
  agent server's `/input` key replay reaches `Input::RecordKey` so an injected 341
  is seen by `Input::Editor::IsKeyDown` and by BendGUI's `glfwGetKey` poll alike.
- A12 `SearchPathW(nullptr, name, L".exe")` resolves a bare name through the
  application directory, System32, System, Windows and PATH, and `CreateProcessW`
  with `lpApplicationName` set runs that file without consulting the CWD.
- A13 `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` restricts inherited handles to exactly
  the listed ones, `AssignProcessToJobObject` succeeds on a suspended child even
  inside another job (nested jobs, Windows 8+), and `TerminateJobObject` ends every
  process in the job.
- A14 `LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)` of a module
  whose import table names `ghost-engine-runtime.dll` binds to the copy the exe
  already mapped and maps no second runtime.
- A15 `/PDBALTPATH:%_PDB%` makes the DLL's CodeView record carry only `game.pdb`.
- A16 `weakly_canonical` on MSVC returns the on-disk spelling with backslashes,
  `last_write_time` on a directory works, and `ifstream`/`ofstream` from a
  `std::filesystem::path` open by the wide name.
- A17 With the `activeCodePage` manifest, narrow `fopen`, `GetCommandLineA`,
  `std::getenv` and `path::string()` all use UTF-8, DLLs inherit it, and
  `longPathAware` plus `LongPathsEnabled=1` lets Win32 file APIs exceed 260
  characters.
- A18 *(corrected in M2: the manifest is an executable source, not an `.rc`
  resource)* CMake embeds a `.manifest` reached through an `.rc` into an MSVC-linked
  exe and merges it with the linker-generated manifest without a default
  `dpiAware` element.
- A19 *(partly verified in M2: `RUNTIME_OUTPUT_DIRECTORY_DEBUG` names the
  folder and `$<TARGET_LINKER_FILE>` the `.lib` in the generated commands; the
  POST_BUILD is run through `cmd.exe /C`, the editor's from a CMake-written
  `post-build.bat`, which `cmake -P` does not mind)* With Ninja and `CMAKE_BUILD_TYPE=Debug`, `OUTPUT_NAME_DEBUG` applies,
  `$<CONFIG:Debug>` evaluates in `RUNTIME_OUTPUT_DIRECTORY`, no per-config
  subdirectory is appended, `$<TARGET_LINKER_FILE>` yields the `.lib`, and a
  single POST_BUILD command is CreateProcess'd by Ninja with no shell.
- A20 *(refuted in M2: the folder renames with a running exe inside it;
  deleting the previous numbered folder is what fails, and the script stops
  there. `file(WRITE)` writes CRLF on Windows; `file(CONFIGURE ...
  NEWLINE_STYLE UNIX)` writes the bytes given)* `file(RENAME)` in a `-P` script fails while a file inside the source
  directory is open, and `file(WRITE)` writes exactly the bytes given.
- A21 Raising `cmake_minimum_required` to 3.17 changes nothing for
  project-cities.
- A22 `SHGetKnownFolderPath(FOLDERID_LocalAppData)` returns the per-user local
  folder for a standard user; `GetDriveTypeW` of a mapped share's root returns
  `DRIVE_REMOTE`.
- A23 `SHOpenFolderAndSelectItems` on a PIDL from `ILCreateFromPathW` works from
  the export's build thread after `CoInitializeEx(APARTMENTTHREADED)`.
- A24 `Get-CimInstance Win32_Process` reports `ExecutablePath` for the editor;
  Python's `Popen` with `DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP` starts a
  GUI exe that outlives `dev.py`.
- A25 `VsDevCmd.bat -arch=x64 -no_logo` followed by `set`, with the console code
  page at 65001, yields PATH, INCLUDE and LIB lines Ninja's cl discovery needs.
- A26 *(refuted during M3: a hook runs in the session's CURRENT directory, so
  the cwd-relative command failed once a Bash `cd` moved it into
  `ghost-engine-source/src` — python could not open the script and exited 2,
  which happened to block every edit. `"$CLAUDE_PROJECT_DIR/..."` is expanded
  on this machine and works from any directory; a settings.json hook change
  took effect in the running session)* Claude Code on this machine runs PreToolUse hook commands with the project
  directory as the working directory and a `python` resolving to CPython 3.
- A27 `std::ifstream >> int` and `int()` in pixels-debug.py parse an agent-port
  file written as ASCII digits with no BOM.
- A28 `DeleteFileW(L"<exe>:Zone.Identifier")` removes the Mark-of-the-Web stream
  and fails harmlessly when absent.
- A29 The scene-game template's `Game.cpp` and a template behaviour compile
  under `/std:c++17 /permissive- /EHsc` with no edits once the macros carry
  `GHOST_MODULE_EXPORT` and `GHOST_BEHAVIOUR_HIDDEN`, and `_USE_MATH_DEFINES`
  covers any `M_PI` use.
- A30 The editor and player sources make no direct `gl*`/`glfw*` call and include
  no entt header (verified for GL/GLFW; assumed for entt).

## Open questions (the user's)

- **Q1 Toolchain** (recommended: Visual Studio Build Tools found by vswhere):
  accept that an end user must install the multi-GB Build Tools before "make a
  red cube" can build, or fund a later bundled-toolchain milestone (llvm-mingw,
  ~200 MB inside the editor, GNU ABI with the engine rebuilt by it, no PDB/VS
  debugging, an unsigned compiler Defender flags) for a zero-install editor?
  *Answered 2026-10-11: MSVC Build Tools found by vswhere (D1 as written). The
  user first picked llvm-mingw, then, told that it would mean building the
  engine itself with it, chose MSVC.*
- **Q2 Chrome** (recommended: the standard Windows title bar, dark-captioned,
  under the editor's own 52-point bar): accept the system caption for the first
  port, or spend about a week on frameless parity with the Mac before shipping?
  *Answered 2026-10-11: the standard Windows title bar (D7 as written).
  Revisited 2026-11-05: the user asked for the editor's own bar; D7's note.*
- **Q3 Module naming** (recommended: manifests name a stem and an older manifest
  is rewritten extensionless on its next save): is rewriting a shared project's
  `project.json` on its next save acceptable, or should the stem be written only
  when the user next changes the project, leaving `cities.dylib` in Cities'
  manifest until its own repository converts it?
  *Recommendation taken 2026-10-11 (not objected to).*
- **Q4 Scripts** (recommended: `dev.py` for Windows now, the macOS `.sh` scripts
  byte-identical): keep two tools per platform until a Mac session can verify a
  move of the macOS loop onto `dev.py`, or accept that move now, blind?
  *Recommendation taken 2026-10-11 (not objected to).*
- **Q5 Debug exports** (recommended: allowed, with the status line saying the
  export carries the Debug CRT and runs only where the Build Tools are
  installed): keep that, or refuse Export from a Debug editor on Windows until
  Release packaging with the redistributables lands?
  *Recommendation taken 2026-10-11 (not objected to).*
  *Superseded 2026-11-05 (D8): exports carry a Release player and the
  redistributables, so they run without the Build Tools.*
- **Q6 Text-field conventions** (recommended: only Ctrl in place of Cmd plus
  Ctrl+Y redo in the first port): accept Mac-style Home/End and word-jump
  behaviour in BendGUI fields on Windows for now, or add the Windows chords in M4
  at the cost of a wider BendGUI test matrix before the port is green?
  *Recommendation taken 2026-10-11 (not objected to).*
- **Q7 Error lines in the log** (recommended: yes): should `LogService::Error`
  and BendGUI's font and shader failure lines start going into
  `engine_execution.log` on both platforms? Today they reach only a terminal that
  `open -n` never shows, so this changes macOS behaviour too.
  *Answered 2026-10-11: yes, on both platforms (M3 as written).*
- **Q8 `product` per OS** (recommended: the per-OS object holds both `build` and
  `product`): or is a manifest-build project declared macOS-only for export on
  Windows?
  *Recommendation taken 2026-10-11 (not objected to).*
- **Q9 Windows UI language**: is it Turkish on this machine? Then cl prints `hata
  C2065`; the plan forces `VSLANG=1033` in the child (recommended) rather than
  installing the Build Tools with `--locale en-US`.
  *Answered 2026-10-11: the user says the UI is English, although
  `Get-UICulture` and `Get-WinSystemLocale` both report `tr-TR` (the region
  and format settings are Turkish). `VSLANG=1033` stays: it costs nothing and
  holds on any machine. `dev.py doctor` records whether a bare cl's banner
  differs without it.*
  *Observed in M1: it does not differ, and both are Turkish ("x64 için
  Microsoft (R) C/C++ İyileştirmeli Derleyicisi"): the Build Tools were
  installed with only the tr-TR language pack, so `VSLANG=1033` has nothing to
  switch to. A diagnostic keeps its English keyword and code (`fatal error
  C1083: kaynak dosyası açılamıyor`, `warning D9002: Bilinmeyen ...`), so
  `FirstErrorLine`'s "error" search still finds it; only the message text
  the Architect reads is Turkish. Before M5: add the English language pack
  (Visual Studio Installer → Modify → Language packs) or install with
  `--addProductLang en-US`; doctor warns until then.*
- **Q10 Which tool runs the Windows commands** in Claude Code here, the Bash tool
  (Git Bash) or the PowerShell tool? The `.claude/settings.json` allow-list is
  keyed on the tool name, so the `dev.py` and `curl.exe` forms go under the right
  prefix, and the hook's working-directory assumption (A26) rests on the same
  answer.
  *Answered 2026-10-11: the Bash tool (Git Bash). The `dev.py`, `pixels-debug.py`
  and `curl.exe` allow forms are `Bash(...)` rules.*
- **Q11 Display**: what scale (100/125/150 %) and resolution is the Windows
  monitor at? With `GLFW_SCALE_TO_MONITOR` a 1280x720-point window at 150 % is
  1920x1080 pixels plus the caption, larger than a 1080p screen; M4's click probes
  run on the display there is.
  *Answered 2026-10-11: one 2560x1440 monitor at 100 % (96 DPI, read from
  `AppliedDPI` and confirmed by the user). The 1280x720 window fits at 150 %
  as well (1920x1080 plus the caption), so M4's 150 % probe changes the scale
  in Settings for the run and puts it back.*
- **Q12 Minimum Windows** (recommended: README floor 1903 for the UTF-8 manifest,
  with the dark caption documented as needing 20H1): or state 20H1 as the floor?
  *Recommendation taken 2026-10-11 (not objected to).*

## Out of scope

- project-cities' own Windows build, which lives in its own repository. It
  landed after this plan, on Cities' `windows-build` branch: `python build.py
  [--player]` loads this engine's `dev.py` for MSVC and builds `cities.dll`
  (and `build/player/Cities.exe`), and its manifest names that under a
  `windows` build key beside the `macos` one.
- Linux (the `.so` branch of `ModuleExtension` and the per-file layout are
  shaped for it; nothing is built or tested).
- An installer (Inno/MSIX), Authenticode/signtool signing of the editor or
  exports, SmartScreen reputation handling, and `export.py`/release packaging
  including copying the Release CRT redistributables
  (`InstallRequiredSystemLibraries`) into GhostPlayer.
- Frameless title-bar parity with macOS and a matching corner curve.
- Font-atlas re-bake per content scale (the 64 px bake is fine to 200 %).
- Windows text-field conventions beyond Ctrl-as-command and Ctrl+Y (Home/End,
  Ctrl+Arrow, Ctrl+Backspace, `GetDoubleClickTime`).
- A WinHTTP transport replacing `curl.exe`.
- Moving the macOS loop onto `dev.py`, running `bump-version.cmake` on macOS,
  and always-load-from-copy on macOS.
- A full explicit `GHOST_API`/`BENDGUI_API` surface and `-fvisibility=hidden` on
  macOS (recorded only as the fallback if export-all fails in M3).
- A `Platform` namespace layer and threading GLFW mods through `ProcessKey`.
- ARM64 Windows (the arch mapping is written, nothing tested), CI for either
  platform.
- `IFileOperation` for the Recycle Bin, renaming `GhostPlayer.exe` to
  `<title>.exe`, percent-decoding of glTF uris.

## Log

### Status until 2026-11-15

> **Status: DONE on Windows and verified on macOS** (2026-10-11, build 266).
> Since (2026-10-31, sands-engine.md E11a): a Mac exports games for Windows
> too, cross-building the Windows half with clang-cl, and an export's player
> is renamed `<title>.exe` (the cosmetic rename deferred below). Sands so
> exported ran on the user's Windows PC; a Windows editor's own export since
> the rename has not been run.
> M1–M7 landed. The macOS review checklist below passed on an M2 Pro (build
> 266 against 258, master's last build): see "macOS review result" under it.
> Still open on Windows, in this order:
> 1. ~~The macOS review checklist~~ (done).
> 2. **M5's AI turns** (`/exec "make a red cube"`, the Architect's `build`
>    tool, a repair turn): this workspace has no API key. With one in
>    `debug-data/anthropic_api_key.txt`, run them as M5's acceptance states.
> 3. **M4's 150 % probe**: switch the display to 150 % (the maintainer's
>    setting), `dev.py run`, and check a Settings click at (80, 26) changes the
>    screenshot and the screenshot is 1920x1080.
> The export-all fallback (D2) was not needed: the runtime exports 16,735
> names, every symbol a module or the editor reached resolved, and no
> `GHOST_API` beyond Contexts, IGame, SceneGame, ServiceLocator's two members
> and GhostResolveModuleDirectory was added.
>
> Cities on Windows (its repository, branch `windows-build`, 4be99be, not in
> this plan's scope): its sources compiled under MSVC unchanged, with
> CMakeLists changes only; 155 of its tests pass; the editor opened its
> `cities.dll` by path, played it (a road drawn joined the highway, and
> traffic ran), and its Ctrl+B ran `python.exe build.py --player`; its
> `Cities.exe` ran on its own and answered the agent server on 9090.
>
> M7: the docs and header comments state both platforms (the module as a stem
> and `.dylib`/`.dll`, Ctrl for Cmd, the system's trash, pixels per point,
> the Windows export, dev.py), BehaviourSource.h's stale sentence is
> rewritten, MiniaudioConfig.h states the COM rule, and every-project-native.md
> and one-project-shape.md say what this plan changed. Acceptance greps: every
> `.dylib`/`dynamic_lookup` line in CLAUDE.md, README.md and the engine's docs
> names the Windows twin in its sentence; `Cmd+B` only beside `Ctrl+B`; no
> "twice the window points"; no `windows.h` in a header the SDK ships; the
> files holding `__APPLE__`/`_WIN32`/`_MSC_VER` are D11's list and the two
> BendGUI twins. A full rebuild from an empty build tree (configure 25.5 s, 80
> steps, one known C4005 warning) and the regression loop through the agent
> server passed: Home's screenshot and objects, the project's module built and
> opened, the scene listed, Play dropping the box and Stop restoring it,
> Ctrl+B cached, Export writing the folder, New Project making a project, and
> Home's delete sending a project to the Recycle Bin (the loop picked the
> older row — Home lists newest first — which was then restored from the bin,
> and the new one was deleted after; the shell finishes the move a moment
> after the list drops it).
>
> M6 (done):
>
> M6: Export of the project retitled `Game: Part 2.` writes
> `export/Game_ Part 2/` (`GhostPlayer.exe`, `ghost-engine-runtime.dll`,
> `PlugIns/game.dll`, `Resources/project/{project.json, scene.json}`,
> `Resources/bend-gui-source/assets/fonts/`), with no `src/`, chat, `.pdb`,
> `.ilk` or `.lib` (the carried player's are now stripped), only `:$DATA` on
> `GhostPlayer.exe`, and logs `Exported Game_ Part 2 ...` and `Revealed ...`
> (Explorer opens on it; no `open` is run). `dumpbin /dependents GhostPlayer.exe`:
> the runtime DLL, the Debug CRT and KERNEL32. Started from `%TEMP%` with the
> editor closed, the export logs to `%LOCALAPPDATA%\Ghost Engine\logs`
> (`GetACP 65001`, `GL_VERSION 3.3.0`, `Listening on 127.0.0.1:9090`,
> `Opened game module: Game (game.dll)`), `/objects` gives the editor's three
> names with `"running":true` and the box already landed, and the screenshot's
> centre is the red cube (195,0,0). A second launch leaves exactly one copy
> in `%LOCALAPPDATA%\Ghost Engine\module-cache\reloaded\` (the first pid's was
> swept). With that player running (on 9191 through a temporary `agent-port`,
> so the editor kept 9090) a second export logs `Close the running game
> first: the previous export of it is still open.` and leaves the folder's 100
> files as they were. Acceptance corrected: `grep 'Contents/PlugIns\|Contents/Resources'
> ghost-engine-source/src` shows the two Constants tokens and also comments
> naming both layouts and PlatformService's macOS branch, which keeps its
> literal `.app/Contents/Resources` (Apple logic stays verbatim).
>
> M5 (done but for its AI turns, no API key here):
>
> M5: opening the template project builds `game.dll` with cl 19.44 in 0.41 s
> into `module-cache/557d09049a40f4c1/` (`game.dll`, `game.pdb`) and opens it
> from `reloaded/game-<pid>-1.dll` beside its `.pdb`; `dumpbin` shows the five
> entry points exported, `ghost-engine-runtime.dll` imported and no `glad_`
> defined. A test scene authored with the project closed (camera, Ground, a
> red Box with a Rigidbody and an `Announcer` behaviour, and a `Game.cpp`
> counting MeshRenderer entities through `Scene()`) asks "Build and run it?";
> Build it compiles two files in 1.27 s and the log says `[Game] entities with
> a MeshRenderer: 2`, as `/objects` lists them (EnTT across the DLL boundary,
> undecorated). Play: `running` true, Box y 3.0 → 2.92 → 1.31 a second later,
> `[Announcer] Box touched Ground` in the log, the Game view drawing the red
> cube and its shadow; Stop: `/objects` byte-for-byte as before Play. Ctrl+B
> (341 + 66): `is built already; nothing to build`. A behaviour using an
> undeclared name fails with `src/behaviours/Broken.cpp(7,31): error C2065:
> 'undeclaredSpeed': undeclared identifier`. A dead pid's reloaded copy was
> gone after the relaunch. A manifest build of `./build.sh` logs `build:
> ./build.sh is a script; on Windows name an executable` and starts nothing; a
> per-platform build ran its `windows` entry (python) and not `./build.sh`.
> With `GHOST_VC_INSTALL_DIR` naming nothing the log says `Not built: this PC
> has none: install the Build Tools for Visual Studio 2022 ...`. Not run: the
> AI turn (`/exec "make a red cube"`, the build tool, a repair turn) — this
> workspace has no API key; the wrong-CRT refusal was shown by M3's probe with
> the same loader rather than with a module put in the cache by hand.
>
> M4 (done but for the 150 % probe):
>
> M4: `dev.py build` links the editor and GhostPlayer and numbers the folder
> (`Ghost Engine 261 - Debug/`: the exe, `ghost-engine-runtime.dll` beside it,
> `Resources/{sdk/include, sdk/lib/ghost-engine-runtime.lib, templates,
> GhostPlayer/GhostPlayer.exe + its DLL, bend-gui and engine icons}`,
> `PlugIns/`); the exe is GUI subsystem entered at `mainCRTStartup`. `dev.py
> run` opens it and the log carries `GetACP 65001`, `GL_VERSION 3.3.0 NVIDIA
> 617.42` (GeForce RTX 5080), the unbroken `Ghost Agent Protocol Listening on
> 127.0.0.1:9090` and `DWM dark caption applied (dark mode ok, caption ok,
> border ok)`. The agent server answers: `/screenshot` 1280x720 at 100 %,
> `/objects` on Home `{"objects":[],"running":false}`, 400 without
> `X-Ghost-Agent`; a second editor of the checkout logs `Could not listen on`
> (SO_EXCLUSIVEADDRUSE). Clicking New Project at (640,192) makes a project
> whose manifest is `"module": "game"` with `src/Game.cpp` and logs `[Build]
> Not built: this PC has none: install the Build Tools for Visual Studio
> 2022 ...`; Settings at (80,26) — Home is at x 16 on Windows — changes 89 %
> of the screenshot. A manifest edited to `game.dylib` logs `Converted module
> name game.dylib -> game` and reads `"module": "game"` after Home; a list row
> rewritten lower-case with `/` opens as the same project and adds no row; a
> `ğüş Deneme` project opens and is stored as UTF-8; Home's delete puts it in
> the Recycle Bin and out of projects.json. `agent-port` is `9090\n`, ASCII.
> Found and fixed on the way: the log lost what the window said at boot (the
> window was bound before the log; LogService is now registered first) and two
> threads' lines interleaved mid-line (`Log`/`Error` are now out of line, one
> lock in the runtime); `kArchitectSystemPrompt` passed MSVC's 16,380-byte
> literal limit and is three adjacent raw literals, byte-for-byte the same
> text; `<windows.h>` after BendGUI.h renamed `BendGUI::DrawText`/`LoadIcon`
> (BendGUI.h undefines both, and Windows headers go first). Acceptance
> corrected: Home's (10,10) is `Theme::BackgroundColor` (45,43,42), not
> BackgroundDark (40,38,37) — Home draws the former; BackgroundDark is the
> caption's. Not yet run: the click probe at 150 % display scale, which needs
> the maintainer to switch the scale (a system setting), then `dev.py run` and
> the same Settings click at (80,26).
>
> M3 (done):
>
> M3: `ghost-engine-runtime.dll` and `.lib` link and `ghost-behaviour-sdk-check`
> compiles (`dev.py build --keep-going`: the build then stops only in the
> editor's `ProjectBuilder.cpp` — `unistd.h` — and `AIService.cpp(127)` —
> C2026, a string literal past MSVC's limit — both M4's files). `dumpbin
> /exports`: 16,735 names (well under 65,535), with `GhostResolveModuleDirectory`,
> `?BeginFrame@BendGUI@@`, `?App@Contexts@@`, `?Find@ServiceLocator@@`,
> `glad_glClear`, `GLVersion`; `/dependents`: WS2_32, USER32, GDI32, SHELL32,
> ole32, dwmapi, KERNEL32 and the Debug CRT (MSVCP140D, VCRUNTIME140D,
> VCRUNTIME140_1D, ucrtbased), no OPENGL32, nothing static. A scratch exe
> linked against the import library passed every probe: `.\build.bat` and a
> `build.bat` on PATH refused as scripts (`LastStartFailure`, new, carries the
> reason), `curl.exe --version` from PATH while a `curl.exe` (whoami) sat in
> the working directory, the System32 curl by path with Schannel, cl's English
> banner, `a "b" \c\`, `""` and `C:\dir with space\` round-tripped through
> Python's argv, `tools\echo` run relative to another working directory, and a
> RunStreaming stopped after 1 s returned -1 with the python and its sleeping
> grandchild both gone (Job Object); GameLoader opened a module from
> `reloaded/<stem>-<pid>-1.dll`, swept a dead pid's copy first, let the
> asked-for DLL be deleted while loaded, answered `IsOpen` for `reloaded/` and
> not the module's directory, and refused a `/MD` module naming both stamps
> (`msvc-stl143-MD-idl0-x64` against `msvc-stl143-MDd-idl2-x64`). Known and
> left: `APIENTRY` redefinition warning (C4005) in `AgentServer.cpp`, where
> glad.h comes before httplib's windows.h; BendGUI's own `std::cerr` lines reach
> the log through the `std::cerr` tee rather than becoming LogService calls,
> since BendGUI includes nothing of the engine. Open for M5: a reloaded copy
> `game-<pid>-1.dll` names `game.pdb` in its debug directory
> (`/PDBALTPATH:%_PDB%`), so a debugger will not find the `game-<pid>-1.pdb`
> beside it by name.
>
> M2 (done):
>
> M2: `python ghost-engine-source/dev.py build --reconfigure` reaches
> `-- Configuring done` / `-- Generating done` with no CMake error and fails
> only inside `cmake --build`. With `--keep-going` (added to `dev.py build` so
> M3 starts from the whole list) Ninja reaches 26 of 48 steps and 8 objects
> fail, all on the four causes the plan names: `GhostBehaviour.h(222,268)`
> `__attribute__((visibility("hidden")))` (C4430/C3861; it fails
> `BehaviourModule.cpp`, `SceneService.cpp`, `SceneGame.cpp`,
> `SceneRenderer.cpp` and `ghost-behaviour-sdk-check`), `Process.cpp(5)` no
> `spawn.h` (C1083), `GameLoader.cpp(8)` no `dlfcn.h` (C1083), and
> `AgentServer.cpp(67)` `setsockopt` given an `int*` (C2664). Everything else
> in the runtime, BendGUI (`BendGUI.cpp` included) and all of GLFW compiles;
> the editor's own sources have not been tried, since Ninja holds them behind
> the runtime's link. `bump-version.cmake` was proven standalone before it was
> wired (scratchpad: `Ghost Engine - Debug` → `Ghost Engine 259 - Debug`, the
> stale `258` removed, `version.txt` = `32 35 39 0A`). Corrections M2 made to
> the plan, each also written where it applies: `file(WRITE)` writes CRLF on
> Windows, so the script uses `file(CONFIGURE ... NEWLINE_STYLE UNIX)` (CMake
> 3.18 for the script); the folder JUST BUILT can be renamed with a file inside
> it open, even a running exe — what fails is deleting the previous numbered
> folder while its editor runs, and that is where the script stops, naming the
> folder and leaving `version.txt` unchanged (A20); a Ninja POST_BUILD on
> Windows is run through `cmd.exe /C`, and the editor's long one is written to
> a `post-build.bat` by CMake — `cmake -P` works either way (A19); the manifest
> is an executable SOURCE, which CMake hands the linker to merge, not an
> `RT_MANIFEST` in the `.rc`, which would collide with the linker's own
> resource 1 (D3, A18); the flags use `COMPILE_LANG_AND_ID` so C files get
> only `/utf-8`. The four platform twins exist as commented empty files
> (`ProcessPosix.cpp`, `ProcessWin32.cpp`, `LocalDataServiceWindows.cpp`,
> `BendGUINative.cpp`), filled in M3/M4. The English language pack has since
> been added: cl's banner is English with and without `VSLANG=1033`.
>
> M1 (done): every acceptance item passed.
> The last one needed a second session: the one that wrote M1 was started
> before CPython was installed, so the hook's `python` was the Store stub
> (exit 49), which Claude Code reports as a hook error and does NOT treat as a
> refusal — its probe edit of `glad.c` went through and was reverted. In a
> session started after the install the same Edit is refused with the hook's
> "Refusing to edit vendored code" message. A `python` that is not CPython
> therefore turns the guard off silently; `dev.py doctor` checks it.
> Q1, Q2, Q7, Q9, Q10 and Q11 are answered (under "Open questions"); the rest
> take the recommendation.
>
> Build facts `dev.py doctor` recorded on this machine (2026-10-11):
> Build Tools 17.14.41 (winget) at `C:\Program Files (x86)\Microsoft Visual
> Studio\2022\BuildTools`; toolset `14.44.35207` (`Hostx64\x64\cl.exe`, cl
> 19.44.35229); a bare cl exits **0**, banner on stderr, `usage:` on stdout;
> the banner was TURKISH with or without `VSLANG=1033` (only the tr-TR language
> pack was installed with the Build Tools, so VSLANG had no English to switch
> to — see Q9; the English pack was added before M2); Windows SDK `10.0.26100.0` under `C:\Program Files
> (x86)\Windows Kits\10`, found through `Microsoft SDKs\Windows\v10.0\InstallationFolder`
> (the `KitsRoot10` root `C:\Program Files\Windows Kits\10` has no `Include`
> and is rejected); cmake `3.31.6-msvc6` and ninja `1.12.1` from the
> `Common7\IDE\CommonExtensions\Microsoft\CMake` component, not on PATH;
> `C:\WINDOWS\system32\curl.exe` 8.21.0 with Schannel (Git's
> `ucrt64\bin\curl.exe` is first on the Bash tool's PATH); CPython 3.12.10;
> the sample exe imports `hello.dll`, `VCRUNTIME140D.dll`, `ucrtbased.dll`,
> `KERNEL32.dll`. Two corrections the sample forced: VsDevCmd needs
> `-host_arch=x64` too (its default host is x86, a cross compiler that is not
> the `Hostx64\x64` cl the editor uses), and `add_compile_options` with a
> `;`-list inside a generator expression must be QUOTED, or CMake splits it
> before evaluating it and cl is handed `"$<1:/utf-8"` (D1 and M2 corrected).
> Written 2026-10-11 at the user's request
> ("bu proje şuanda windows'ta desteklenmiyor ... öncelikle bu işi planlar
> mısın?"), from a Windows 11 machine with no compiler, no CMake and no Mac to
> hand. File:line references are snapshots of 2026-10-11 (build 258) — grep the
> symbol.
>
> How it was made: seven subsystem surveys of the tree, twenty technical claims
> each attacked by a Windows-facts refuter and checked against this code, three
> independent designs (port-first, product-first, platform-layer), three judges
> (risk, product, maintenance), one synthesis. The verified claims are listed
> under "What was verified"; fourteen assumptions the synthesis introduced were
> then attacked the same way, and a completeness critic read the whole plan
> against the tree (18 gaps, 8 wrong statements); their corrections are applied
> below and named where they changed a decision. "Assumptions" lists what is
> verified and what is not.
