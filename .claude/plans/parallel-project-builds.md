# Parallel project builds

**Status:** done on macOS (2026-10-12, M1–M3); M4, its Windows run, not recorded.

## Problem

Every project the editor builds (`ProjectBuilder::IsBuiltByEditor`: no `build`
in its manifest, a `src/`) is compiled by ONE compiler invocation over every
`.cpp` under `src/` (`ProjectBuilder::BuildWithEditor`, ProjectBuilder.cpp:556).
The module cache (`module-cache/<hash>/<module>`) makes an unchanged project
reopen at once, but any change to `src/` — every AI turn that writes code, every
Cmd+B after a hand edit — compiles every file again, one after another, on one
core.

Measured on Cities (35 `.cpp`, 37 `.h`, ~8,900 lines; 10 cores; the editor's
own flags, outside the editor; scripts in the session scratchpad):

| How | Wall time |
|---|---|
| Today: one invocation, every file | **18.0 s** (two runs) |
| One `-c` per file, one at a time | 17.9 s, link 0.04 s |
| One `-c` per file, all at once | **3.5 s** |
| A precompiled header (SceneGame.h, json, glm, std), serial | 16.0 s |
| The same, all at once | 4.0 s |
| Slowest single file (`Systems/CityScene.cpp`) | 1.7 s (1.7 s with the PCH) |

The time is the files' own code generation at `-O1 -g`, not the headers: the
SDK's `SceneGame.h` alone costs 0.3 s, `nlohmann/json.hpp` 0.5 s, and a PCH
saves ~10 %. So a PCH is not worth what it costs to keep in step with the SDK,
and is out of this plan.

How Cities changes: 19 of its last 22 commits that touched `src/` touched a
header. But headers are narrow: of its 37, 25 are included by 5 files or fewer,
and the widest by 20 of 35.

## Goal

For every project the editor builds, on both platforms:

1. Each `.cpp` is compiled on its own, as many at once as the machine allows,
   and the objects are linked into the module. A cold Cities build goes from
   18 s to about 4 s.
2. An object is kept and reused while what it was compiled from is unchanged:
   its source, the project headers it included, the SDK, the flags and the
   compiler. One `.cpp` changed means one file compiled and a link; a header
   changed means the files that include it.
3. Nothing a build says changes for the reader: the same `[Build]` log lines
   (with how many files were compiled and reused), the same first error in the
   top bar, the same diagnostics handed to the AI's `build` tool
   (`ProjectTools.cpp`, `BuildNow`), in source order.

A project whose manifest names its own `build` argv is untouched: it builds
however its command builds.

## Decisions

**D1 — What decides that a kept object is still good.**
(a) *Dependency-tracked* (recommended): the compiler lists the headers each file
included (`-MD -MF` from clang, `/sourceDependencies` from cl); the object is
kept with the content hash of every one of them that lives in the project. It is
reused only if all of them still hash the same. The SDK's headers are covered
whole by the SDK hash already in every key. A header change recompiles only its
includers — 5 files or fewer for most of Cities' headers.
(b) *Every project header in every key*: simpler, never wrong, but any header
change recompiles the whole project — for Cities that is 19 changes in 22, at
the parallel 3.5 s.
*Decided 2026-10-12: dependency-tracked (over every header in every key).*

**D2 — How many compilers at once.** (a) The machine's cores less one
(recommended), at least one: the editor's own frame keeps a core while the
build runs. (b) Every core.
*Decided 2026-10-12: the cores less one (over every core).*

**D3 — How long objects are kept.** (a) An object stays while one of the kept
modules (the 8 most recently wanted, `kKeptModules`) was linked from it
(recommended): each module's directory records the objects it was made of, and
`PruneCache` removes the objects none of them names. Cities' objects are ~19 MB
with debug information, so the cache stays within a few hundred MB.
(b) A size cap on the object store, least recently used first.
*Decided 2026-10-12: kept while a kept module names it (over a size cap).*

**D4 — Progress in the label.** (a) "Building 12/35..." where "Building..." is
drawn today, in the top bar and the viewport (recommended; the count is the
compiles finished of those needed). (b) Leave the label as it is.
*Decided 2026-10-12: "Building 12/35..." (over the label as it is).*

**D5 — The build popup waits for work.** (The user, 2026-12-13: "neden burda
build gözüküyor", of the popup's "Getting the build ready..." over a project
whose module was kept, then "Evet, düzelt".) The popup comes up only once the
build is at its work (`ProjectBuilder::IsWorking`: compiles, the link after
kept objects, or the project's own build command) and has been for 0.3 s; while
it only asks whether its module is kept — finding the compiler, hashing the SDK
and the sources — it stays down, however long that takes, and the top bar's
"Building..." says it. And an editor that opens projects (not a window's shell)
has the worker find the compiler and hash the SDK at start (`WarmUp`), which the
first project's build did first before.

**D6 — No build popup: the build is on the Build and Game cards.** (The user,
2026-12-13: "build gerekiyorsa bu sayfada olsun, build kartında olsun, ve
basılırsa, build kartı ve game kartının üstünde gözüksün", of the popup over
Desert Sweepers' map, then "Kendisi derlesin, kartlarda" for opening a project
whose module is not kept.) The popup is gone. Opening a project still builds
by itself, and Build still builds; a build at its work (D5's
`IsWorking`, and no trust waiting) shows on the cards: the Build card on the
Game's map its word ("compiling 15 of 40", "linking", "building") and a bar
where its Build button stands, and the game's picture on the project map's Game
card and the Game's map's Scene card dimmed under the same word and bar. The
top bar's "Building 15/40..." stays where the bar is drawn. Nothing is modal:
the editor answers while it builds, Home and the map with it. `get_state`'s
`editor.popup` is never `build` now.

Windows is part of the standard, not a later port: the same code drives cl.exe
one file per process (`/c`, `/Fo`, `/Z7` keeps the debug information in each
object), then links. It is written in M1–M2 beside the macOS half and verified
on a Windows machine in M4, because this Mac cannot run it.

## Milestones

### M1 — Each file compiled on its own, in parallel, then linked (D2) — DONE (build 276)

- `ProjectBuilder::BuildWithEditor` splits into a compile step and a link step.
  The flags today's single line carries are divided: compile flags (`-c`, the
  includes, `-std`, `-O1 -g`, `-fPIC`, the target; on Windows `/c` and the
  `/D`, `/I`, `/M*`, `/Z7` set) and link flags (`-dynamiclib`,
  `-Wl,-undefined,dynamic_lookup`, `-install_name`; on Windows `/LD` and the
  `/link` tail). Objects go in the build directory under `module-cache/building/`,
  never under `src/` (the next hash would take them for code).
- A pool of at most D2's count compiles, each a `Process::RunStreaming` on a
  thread of the build's own, every one joined before the build returns (no
  `detach`; `Process::LastStartFailure` is already `thread_local`). Each reads
  `isStopping`, so quitting mid-build stops every compiler. Each file's output
  is kept apart and the diagnostics are put together in source order, so a
  failure reads as it does today. Every file is compiled even after one fails,
  because one clang++ given them all reports every file's errors too.
- The link is one `Process` call. A long object list goes through the existing
  `@args.rsp` path (`kLongestCommandLine`).
- `kBuilderVersion` 2 → 3: every module's hash changes, so every project builds
  once after the upgrade, as after a new SDK.
- The log says `[Build] Compiling 35 file(s) of project-cities into cities.dylib
  (9 at once).` and `[Build] Built project-cities in 3.62 s: ...`.
- Docs in the same commit: the header comment of ProjectBuilder.h, BUILD.md's
  build section ("in one invocation"), CLAUDE.md's "BUILT BY THE EDITOR" bullet.

Landed as: `ProjectBuilder::BuildWithEditor` (compile flags, link flags and,
on Windows, the linker's own `/link` tail held apart and all hashed),
`ProjectBuilder::RunCompiles` (the pool) and `WithResponseFile`, `ParallelCompiles`
and `ObjectName` beside them. Three things the plan did not foresee:

- **Largest first.** The pool takes the sources by size, largest first, so the
  longest compile does not start last and run alone: Cities outside the editor,
  9 at once, 4.0 s against 4.7–5.0 s in name order.
- **`dsymutil` is run by the builder.** One clang++ that compiles and links runs
  it itself; a link of objects does not. 0.26 s for Cities. A `dsymutil` that
  fails is logged and the module is kept.
- **`Process` on POSIX spawns with `POSIX_SPAWN_CLOEXEC_DEFAULT`** (stdin from
  `/dev/null`). Without it a child inherited every descriptor the editor had
  open, among them the write end of a sibling compile's pipe, so a pipe reached
  its end only when the sibling also exited and each worker waited on programs
  it never started: in the editor Cities compiled in 4.5–5.2 s, against 4.0 s
  from a shell. With it, 4.0 s. (Windows already passed a handle list.)

The log adds one line per build: `[Build] Compiled in 4.03 s, linked in 0.04 s,
debug information in 0.26 s.`

Verified (build 276, M2 Pro, 6 performance and 4 efficiency cores):
- Cities cold, Cmd+B with its module removed from the cache: 4.39, 4.27, 4.33,
  4.29 s (build 272, one invocation: 18.86 s). `/objects` lists the same 10
  objects as on 272, byte for byte.
- New Project builds in 0.37 s (1 file), opens, and plays.
- Two files with an error each: the log's diagnostics are byte for byte what
  the old one-invocation command prints for the same files, both files'
  errors in source order, and the top bar says `Build failed:
  src/BrokenA.cpp:3:12: error: use of undeclared identifier 'undefinedA'`.
- The AI's `build` tool: `/exec` asking for a spinning red cube built through
  `BuildNow` (2 files, 0.35 s compile), the editor's own request then found it
  cached, and in Play the cube turns (rotation y 0.267 → 0.519 in a second).
- The API key check at boot still runs curl through `Process` and passes.
- Quitting during a cold Cities build: the editor is gone in 1.63 s and no
  compiler is left running (a quit from Home takes 0.25–0.28 s). NOT the
  "within a second" asked: `isStopping` is read when a compiler prints a line,
  and a compiler that prints nothing runs to the end of its file, so a quit
  waits for the files in flight (≤ 1.7 s for Cities). One invocation printed
  nothing for the whole project, so before this it waited for all of it, up to
  18 s. Stopping a silent program needs `Process` to check outside its output;
  left for later, not in this plan.

Verify (as planned): Cities built cold by the editor (Cmd+B after a whitespace edit) in
≤ 4.5 s by its own `[Build] Built` line, against 18 s at build 272; it opens and
`/objects` lists the same objects as before the change; a new project from New
Project builds and plays; a deliberate error in one file of Cities puts the same
first error line in the top bar, and `/exec` asking for a broken behaviour shows
the AI the compiler's message (log `Tool build: The build failed:`); quitting
the editor during a Cities build exits within a second.

### M2 — Objects kept and reused (D1, D3) — DONE (build 277)

- An object store, `module-cache/objects/<key>/`, beside the modules. The key
  hashes what the object is made of: the builder version, the module ABI, the
  compiler and toolchain identity, the compile flags (the SDK's path written as
  `<sdk>`, as the module hash does now), the SDK hash, and the source's path and
  content. With D1 (a), the entry also records the project headers the compiler
  named and their content hashes; a lookup reuses the object only if every one
  still matches, and otherwise compiles and replaces it.
- Written to the build directory and renamed into the store whole, so the
  worker's build and `BuildNow`'s can race over the same object and neither
  ever reads half of one; on Windows a rename over a file in use fails and the
  one already there is kept.
- The module cache is still asked first: an unchanged project reopened compiles
  and links nothing, as now.
- Each module's directory records the keys it was linked from; `PruneCache`
  removes store entries no kept module names (D3 a).
- The log adds what was reused: `[Build] Compiling 1 of 35 file(s) of
  project-cities (34 kept) into cities.dylib.`

Landed as: `FindKeptObject`, `KeepObject`, `ProjectHeaders` (with
`MakeRuleWords` for clang's make rule and nlohmann for cl's JSON) and
`InsideProject` in ProjectBuilder.cpp; the lookup and the move into the store
in `BuildWithEditor`; the store's half of `PruneCache`. Where it differs from
the bullets above:

- **An entry is never replaced.** The store is `objects/<key>/<headers>/`,
  `<headers>` hashing the header list and its hashes, so a header changed and
  changed back finds its old object, and two builds racing over one source
  never move a file the other is reading. The plan's "compiles and replaces it"
  is gone.
- **The project's directory is in the key**, because an object's debug
  information names it: two projects with the template's `Game.cpp` do not
  share an object.
- **A 10-minute grace period** (`kObjectGracePeriod`): an entry no kept module
  names is deleted only once it has gone that long unused, because a build
  beside the pruning one may have taken it and not yet linked.
- **Modules this run has open are not pruned and not counted among the 8**
  (`GameLoader::IsOpen`, unchanged from before): with six open, the cache held
  11 modules until a restart.
- `dsymutil` stays: it reads the stored objects, 0.26 s for Cities.

Verified (build 277), each by the log's counts and times:
- Empty store, Cities cold: `Compiling 35 of 35 ... (0 kept), 9 at once`,
  4.30 s; 35 entries, 20 MB; the module's `objects.txt` names all 35.
- The module deleted, the objects kept: `Linking the 35 kept file(s)`, 0.30 s.
- `Systems/CityScene.cpp` edited (the largest file): `Compiling 1 of 35 (34
  kept)`, 2.17 s. Restored: `is built already`.
- `Core/JunctionGeometry.h` edited, which three sources read (`RoadGraph.cpp`,
  `JunctionGeometry.cpp`, `RoadNetworkRenderer.cpp`): `Compiling 3 of 35 (32
  kept)`, 1.05 s.
- The case a wrong cache would miss: the cube project's spin speed moved into
  `behaviours/SpinSpeed.h` and only the header changed, 30 → 180:
  `Compiling 1 of 2 (1 kept)`, and in Play the cube turns at 181.0°/s, against
  29.5°/s before.
- The SDK changed (a comment appended to the bundle's `GhostBehaviour.h`, the
  editor restarted): both projects compiled whole, 2 of 2 and 35 of 35. Put
  back: Cities `is built already`.
- Pruning: every entry aged past the grace period, the editor restarted, one
  build: the two oldest modules went, and with them exactly the 4 entries only
  they named (the edited `CityScene.cpp` and the three `JunctionGeometry.h`
  readers); 83 → 79 entries, every entry a kept module names still there, none
  left that none names.
- Cities' repository is left as it was (`git status` clean).

Verify (as planned): an edit to one Cities `.cpp`
compiles 1 file and builds in ≤ 2.5 s; an edit to a header included by N files
compiles N; a header edit that changes behaviour is in the game that loads (a
constant moved, checked through `/objects`) — the case a wrong cache would
miss; a new SDK (an editor build that changes a runtime header) compiles every
file; after nine projects built, the store holds only what the 8 kept modules
name.

### M3 — Progress in the label (D4) — DONE (build 279)

- `ProjectBuilder` publishes, under its mutex, the compiles finished and needed
  of the build the main thread waits on; `DrawCodeStatus` and the unbuilt notice
  (`EditorUIProjectScene.cpp`, both "Building..." sites) draw "Building 12/35...".
  A build that only links says "Building...".

Verify: screenshots during a cold Cities build show the count rising.

Landed as: `ProjectBuilder::CompileProgress`, fed by `RunCompiles` under the
builder's mutex for a Request's build only (BuildNow's, generation 0, counts
nothing; a superseded build's count is not shown), and `BuildingLabel` in
EditorUIProjectScene.cpp for both sites. The count is of the files compiled, kept
objects left out: one edited file reads "Building 0/1...".

Verified (build 279): Cities opened with its module and objects removed, seven
screenshots during the 5.2 s build; the top bar and the unbuilt notice both read
"Building 0/35...", "14/35", "21/35", "31/35" as it went, and the game loaded
after (10 objects).

Later (build 281, at the user's request): the count moved into a build popup
in the settings popup's frame (`EditorUIProjectScene::DrawBuildPopup`) — the
project, "Compiling 8 of 35 files" and a bar, then "Linking..." — up once a
build has run 0.3 s by the wall clock (the frame clock counts a long frame as
0.016 s, and under screenshots never got there) and gone when it ends. Hide,
Escape or a click outside puts it away for that build, and the top bar's
"Building 17/35..." says it instead. `CompileProgress` now answers through the
link, finished equal to needed. Verified by screenshots of a cold open and a
Cmd+B rebuild: the popup counting, "Linking...", Escape handing over to the top
bar, and after the build no popup and no dim (the pixel under its title back to
the ground's green, 95 against 51).

Later still (build 283, at the user's request): the popup's button is Cancel,
and it goes Home. `ForgetProject` now gives the build up as well as its
result: a queued job is dropped, `IsAbandoned` stops new compiles and ends a
compiler as it prints (one that prints nothing finishes its file, as with a
quit), and the build returns `Outcome::Cancelled` (`[Build] Stopped building
... the project was left.`). Objects that compiled are kept in the store
whatever happens to the rest, after a failure too. Verified: Cancel 1.2 s into
a cold Cities rebuild went Home, the build stopped at 3.28 s, and the 14
objects done were in the store. Reopening to see them reused was overtaken by
another session's editor (build 284, other SDK headers) on the same port.

### M4 — Windows

- On a Windows machine: `python ghost-engine-source/dev.py build`, open Cities
  and a new project, build cold and after a one-file edit, read the `[Build]`
  lines; an export of a project still runs.

## Acceptance

- Cities cold, in the editor: ≤ 4.5 s (18.0 s at build 272). Met in M1: 4.27–4.39 s.
- Cities after one `.cpp` edit: ≤ 2.5 s. Met in M2: 2.17 s for the largest
  file, 1.05 s for a header three files read.
- An unchanged project reopened: `is built already; nothing to build`, as today.
- Every project in the list builds and opens; the AI's build tool and the top
  bar say what they said for the same error.
- Windows: M4's numbers recorded here.

## Out of scope

- A precompiled header (measured above: ~10 %).
- Projects that name their own `build` argv.
- Distributed or shared caches between machines or checkouts.

## Log

### Status until 2026-11-15

> **Status: M1 DONE (build 276), M2 DONE (build 277), M3 DONE (build 279)**;
> M4 (Windows) is left, and needs a Windows machine — written 2026-10-12 at the
> user's request ("bunu editör standartı olarak planla, tüm projelerde böyle
> olsun"), after measuring Cities' build. D1–D4 decided by the user the same
> day, each as recommended. M4 (Windows) has not been run. File:line references are snapshots of
> 2026-10-12 — grep the symbol.

- 2026-12-13: D5, on `claude/build-popup-compiles`. Measured on Windows (1274): the warm-up
  takes 309 ms at start (`[Build] Found the compiler and hashed the SDK ahead of the first build`),
  more than the popup's 0.3 s by itself. Watched by `get_state` every 50 ms: a kept module
  opened with `build.working` false and no popup; a changed `src/Game.cpp` trusted and built
  (1 file, 0.55 s compile, 1.6 s link) was busy and not working for 0.1 s, working from then,
  the popup up at 0.40 s and down with the build at 0.57 s of watching.
- 2026-12-13: D6, on `claude/build-on-its-cards`. Verified in the worktree's editor (1275) on a
  test project with 40 sources of `<regex>` added: opening it (trusted) pictured the project map's
  Game card dimmed under "compiling 0 of 41" and its bar, no popup (`editor.popup` none every
  sample); on the Game's map a rebuild of the 40 pictured the Build card's "compiling 15 of 40"
  and bar where Build stands, and the Scene card's picture under the same; built in 5.6 s.
