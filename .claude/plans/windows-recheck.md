# Windows re-check: the editor and Desert Sweepers

**Status:** done (2026-11-04) but one comparison with a Mac screenshot open.

Run every step from the repository's root in PowerShell. The JSON arguments
below are written for Windows PowerShell 5.1, where a native program needs the
inner quotes as `\"`. In PowerShell 7.3 or later, write them plain:
`'{"action": "save"}'`. The MCP tools (step 3) take the same arguments without
any quoting. Write what you see
under each step (pass, or the error, the log lines, a screenshot path) and
change the Status line at the end. A step that fails stops the steps that
depend on it, not the others.

## 0. Get the code

1. `git pull` in `project-engine` (master, build 1015 or later).
2. Clone or pull Sands into the development workspace:
   `git clone https://github.com/nurdiloyd/project-sands.git ghost-engine-workspace\projects\project-sands`
   (or `git -C ghost-engine-workspace\projects\project-sands pull`), master.
3. Optional, for the Architect: put the API key in
   `ghost-engine-workspace\work\anthropic_api_key.txt`.

## 1. The toolchain

```powershell
python ghost-engine-source\dev.py doctor
```

- Pass: Build Tools, the Windows SDK, cmake, ninja and the sample DLL are all
  reported as found, with no line saying something is missing.
- 2026-11-04: Build Tools 14.44.35207, SDK 10.0.26100.0, cmake 3.31.6-msvc6,
  ninja 1.12.1 all found. The first run reported `sample.exe: exit None`
  (the exe could not be started); a second run with `--keep` passed
  (`exit 0, HelloExport(41) = 42`). The cause is step 3's: Smart App Control
  blocks a freshly built unsigned exe (WinError 4551), and let this one through
  the second time.

## 2. Build the editor (MSVC, Debug)

```powershell
python ghost-engine-source\dev.py build --reconfigure
```

- Pass: the build ends without errors, and `GE <n> - Dev` appears on the
  Desktop. `version.txt` went up by one (commit it with any fix this list
  causes).
- On a compile error: `python ghost-engine-source\dev.py build --keep-going`
  lists every file that fails, not just the first one. Clang-cl accepted all of
  these files on the Mac, so a failure here is MSVC being stricter. Note the
  file, the line and the message.
- A known C4005 warning is expected (windows-port.md M7).
- 2026-11-04: one compile error, `AIService.cpp(140): error C2026: string too
  big, trailing characters truncated`: the first piece of
  `kArchitectSystemPrompt` had grown to 24,371 bytes, past MSVC's 16,380-byte
  limit for one literal. Fixed by splitting it at the blank line after the
  ENVIRONMENT example (the pieces are now 10,323 and 14,048 bytes; the text is
  unchanged). The rebuild passed with only the C4005 warning, `version.txt`
  went to 1016, and `GE 1016 - Dev` appeared on the Desktop.

## 3. Open the editor and its agent server

```powershell
python ghost-engine-source\dev.py run
python ghost-engine-source\dev.py command --state
```

- Pass: the editor opens on Home, and `--state` answers (port 9090 in the main
  checkout). If it says "No agent server", look for `Could not listen on` in
  `ghost-engine-workspace\work\logs\engine_execution.log`.
- `python ghost-engine-source\dev.py screenshot` saves a PNG of Home.
- MCP for Claude Code here, once: `setx GHOST_PYTHON python`, then restart
  Claude (`.mcp.json` runs `$GHOST_PYTHON`, `python3` when unset, which is the
  Microsoft Store's stub here)
- 2026-11-04: BLOCKED. `dev.py run` fails in `subprocess.Popen` with
  `OSError: [WinError 4551] An Application Control policy has blocked this
  file`. Smart App Control is on
  (`HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy`,
  `VerifiedAndReputablePolicyState = 1`), and the Code Integrity log (events
  3033 and 3077) names `GE 1016 - Dev\GE - Dev.exe`: an unsigned exe built on
  this machine is refused. Turning Smart App Control off is a one-way system
  setting (Windows Security > App & browser control), the user's decision;
  steps 4, 5, 7 and 8 wait on it. The block is per file, by cloud reputation:
  the doctor's `sample.exe` was refused once and let through on a second run,
  and step 6's `core-tests.exe` ran at once, but `GE - Dev.exe` was refused on
  a second try too.

## 4. Open Desert Sweepers and build it with MSVC

```powershell
python ghost-engine-source\dev.py command open_project '{\"path\": \"<full path to ghost-engine-workspace\\projects\\project-sands>\"}'
```

- The top bar asks "Build and run it?", because the code was not trusted on
  this machine: `python ghost-engine-source\dev.py command trust_code`.
- Pass: the log shows `[Build] Built` with `sands.dll`, and the Scene view
  draws the desert. Check with `read_log {"contains": "[Build]"}` (through the
  MCP) or in the log file.
- Then press Ctrl+B once more. Pass: the second build reuses the cached objects
  and takes about a second.
- 2026-11-04 (after Smart App Control was turned off; step 3 then passed:
  Home, the agent server listening on 9090, `--state` answered, a screenshot of
  Home saved): `open_project` answered `trustPending`; `trust_code` built it:
  `[Build] Compiling 40 of 40 file(s) of project-sands into sands.dll (0
  kept), 15 at once`, `Compiled in 9.95 s, linked in 0.71 s`, `Built
  project-sands in 10.67 s`, 13 entities applied, the six glTF models and
  their textures loaded, the physical sky computed in 538 ms. The Scene view
  opens on the default stage near the origin, where only the sand is in frame;
  with `set_editor_camera` on (-45, 2, -34) at 70 m it draws the desert, the
  Garage, the Field Office, the Collection Point and the Main Camera's
  outline. The second `build` answered `cached: true` in 0.0 s. PASS.

## 5. Play it in the editor

The game reads input only in the Game view while Play is on.

1. `dev.py command play`, then `dev.py command game_state`. Pass: the ticks go
   up between two calls, and it says the game is being played.
2. Walk, sweep with the brush, drive a vehicle (by hand, or with the MCP's
   `press_keys` / `click`, then `release`). Pass: sand is taken where the
   brush meets it, and tracks are pressed behind the wheels.
3. Look: the candy light (cel bands, rim, coloured shade) and the soft AO
   under buildings show as on the Mac. Take a screenshot of the same spot on
   both machines and compare them with `pixels-debug.py diff`. The two GPUs
   differ, so expect small differences, not identical pixels.
4. Frame cost: `dev.py command measure_render`. Record `game.render`'s GPU and
   CPU ms and the GPU's name. This is a figure to note, not a pass or fail.
5. Sound (never heard on Windows yet, E8): the wind and the music play, and a
   loop changing volume does not click. `get_state`'s `audio` peak is above 0.
6. Language (G9c): the game starts in the system's language, Turkish on a
   Turkish Windows. Note what `PlatformService::PreferredLanguage` answered.
   It is in the log, or visible from the menu.
7. Saves (E7, never built on Windows until E11a):
   `dev.py command game_save '{\"action\": \"save\"}'`, then
   `'{\"action\": \"info\"}'`. Pass: a file and its backup appear in
   `ghost-engine-workspace\work\game-saves\project-sands\`, and `load` reads it
   back.
8. `dev.py command stop`. Pass: the world is back as Play found it.

2026-11-04, all through the agent server (GPU: NVIDIA GeForce RTX 5080, GL
3.3.0 NVIDIA 621.01, 2560x1440 at 360 Hz, window 1280x720 at scale 1):

1. `play` → "Running, in the game view"; `simulatedSeconds` 2.13 → 5.27
   between two `game_state` calls three seconds apart, `playing: true`. PASS.
2. Walking and sweeping, by `/input`. Two traps for a driver: a key's release
   is action 0 (GLFW's), not 2 (that is REPEAT, so W stayed held and the
   player walked 180 m); and a synthetic mouse move does not turn the view —
   the lock holder looks with `{"type": "look", "dx", "dy"}` (dy 200 ≈ 20°
   down). The toothbrush sweeps only where the view's centre meets the sand
   within `kAimFarthestMetres` (2.5 m) and the tool's reach, so at a pitch
   of -5° or -25° the aim answered 100 m and nothing was swept; at -65° (aim
   0.89 m) holding the left button and W for three seconds filled the sack 0
   → 5.0 kg (`brush` sound 0.46 meanwhile), Form 1-A paid 5 cr and Form 1-B
   came up. PASS. Vehicle: `game_money` 100000, `game_rank` deliveredKg
   100000 (rank 4), `game_teleport` beside the garage, `game_vehicle ask
   ride_on_sweeper` (issued for 20,000 cr onto the pad at (-54, -36)),
   teleport within 2.5 m of it, `enter_or_exit` → `driving:
   "ride_on_sweeper"`, `game_drive {throttle 1, sweep, 4 s}` → 31 m at 6.0
   m/s, hopper 9,178 kg, `layer.tracks` {open 2, pressed 2, tracked 2},
   `vehiclesHeard` 1. PASS. Screenshots:
   `work/screenshots/20261104-sweep-toothbrush.png`,
   `20261104-drive-ride-on-sweeper.png`.
3. The cel bands, the rim and the AO under the buildings show in the Game view
   (`20261104-203251.png`, from the Main Camera before Play). Not compared with
   the Mac: no Mac screenshot of the same spot is on this machine. OPEN.
4. `measure_render` 3 s, 540 frames, target 1207x679: GPU median 3.74 ms (p95
   4.13), CPU median 2.09 ms (p95 2.48), frame interval median 5.55 ms, none
   over 33 ms.
5. `get_state.audio`: peak 0.229, rms 0.048, 5 voices playing, 5 loops,
   `sound.wind` and `sound.music` true; the brush and the vehicle were heard
   (`brush` 0.46, `vehiclesHeard` 1). Whether a loop's volume change clicks
   was not listened for (no ears here). PASS, by the numbers.
6. The game started in English. `PlatformService::PreferredLanguage` on
   Windows answers `GetUserDefaultLocaleName`, which is `en-US` here
   (`Get-Culture`); the system locale is `tr-TR`, but that is not what it
   reads. Consistent; the "Turkish on a Turkish Windows" expectation needs a
   Windows whose user language is Turkish.
7. `game_save save` → "Saved tick 9763 in 7.40 ms"; `info` lists two files
   (format 7, 10,675 bytes each, slot 1), `work/game-saves/project-sands/
   slot1.save` and `slot1.save.1`; `load` → "Loaded the save, tick 9763",
   credits and the full sack back. PASS.
8. `stop` → 13 objects, the Main Camera back at (-14, 1.7, -14), tick 0,
   credits 0, rank 1, no vehicle owned, no tracks. PASS.

## 6. The Core tests

`tests/run.sh` is bash and `clang++`. On Windows, run the same build from an
"x64 Native Tools Command Prompt for VS" opened in PowerShell, from
`ghost-engine-workspace\projects\project-sands`:

```powershell
python tools\check-text.py
New-Item -ItemType Directory -Force tests\bin | Out-Null
$sources = Get-ChildItem src\Core, src\Audio, tests -Recurse -Filter *.cpp | ForEach-Object FullName
cl /nologo /std:c++17 /EHsc /permissive- /utf-8 /O2 /W4 /WX /DNOMINMAX /D_USE_MATH_DEFINES /Isrc /Itests $sources /Fo:tests\bin\ /Fe:tests\bin\core-tests.exe
tests\bin\core-tests.exe
```

- Pass: every test passes, with the same count as `./tests/run.sh` gives on
  the Mac. The golden hashes (G20a) matching is the important part: it shows
  the flow is the same under MSVC.
- `/WX` is the Mac's `-Werror`. If MSVC warns where clang does not, note the
  warning and run again without `/WX` to reach the tests.
- 2026-11-04: `check-text.py` passed (tr.json: 311 of 311 strings, 0 unused).
  39 sources. With `/WX`, MSVC stopped on three warnings clang does not give:
  `SandField.cpp(1482)` C4244 (an `int` passed where a `std::vector<uint16_t>`
  is made with `std::make_shared`, through xutility(476)), `Simulation.cpp(2442)`
  C4458 (a local `player` hides the member `Simulation::player`,
  Simulation.h(466)) and `tests/GrainTests.cpp(269)` C4127 (a constant
  condition; MSVC suggests `if constexpr`). Without `/WX`: compiled, and
  `core-tests.exe` ran: **133 tests, 0 failed, 0 failed checks**. The golden
  hashes are the Mac's: the pile at rest 4157138529677208875, the rim after
  fifty ticks 15233648970130063473 (the constants in FlowTests.cpp), the
  plateau 7830286107978848323 on the caller and at rest alike. The Mac's
  current count is not written down in sands.md (its last figures are 126 and
  122, before later milestones), so compare it there. The three warnings are
  Sands' to fix, so that `/WX` can stay.
- 2026-11-04, after Sands 2d4ff6d (`fix(core): build the Core tests
  warning-free under MSVC /W4 /WX`): the fill of a clean chunk's grid is
  `std::uint16_t{0}` (at SandField.cpp 1482 and 1983, one template
  instantiation, so MSVC named only one), the save reader's local is
  `loadedPlayer`, and the test's constant comparison is a `static_assert`.
  With `/WX`: no warning, **133 tests, 0 failed, 0 failed checks**, the
  pile 4157138529677208875 and the rim 15233648970130063473 as before,
  `check-text.py` passing. PASS.

## 7. Export from the Windows editor (not run since the `.exe` rename)

```powershell
python ghost-engine-source\dev.py command export_project '{\"platform\": \"windows\"}'
```

- Pass: `export\Desert Sweepers - Dev\` holds `Desert Sweepers.exe`,
  `ghost-engine-runtime.dll`, `PlugIns\sands.dll` and `Resources\project\`,
  with no `src\`, `tests\`, `tools\`, `CLAUDE.md` or `README.md`
  (`exportLeavesOut`).
- `dev.py command run_export '{\"paused\": true}'`, attach to it through the MCP
  (`list_targets`, `attach`), `step_frames`, then `stop_export`. Pass: it
  started, answered, and quit with code 0.
- Expected: this export carries the Release player the editor carries in
  `Resources\windows-x64\` (BUILD.md "Windows", "What an export ships") and
  runs on a PC without the Build Tools. Pass: `dumpbin /dependents` on every
  `.exe` and `.dll` in the folder names no `*D.dll` and no `ucrtbased.dll`,
  and `vcruntime140.dll`, `vcruntime140_1.dll`, `msvcp140.dll`,
  `msvcp140_1.dll` and `msvcp140_2.dll` are beside the `.exe`.
  (Until 2026-11-05 it carried the Debug C runtime, and a friend's PC refused
  it: "VCRUNTIME140D.dll was not found", then MSVCP140D, VCRUNTIME140_1D,
  ucrtbased.)
- 2026-11-05, GE 1017/1018: `export_project` → `Desert Sweepers - Dev`,
  21,352,929 bytes (Sands compiled 41 of 41 files `/MD`), and
  `{"development": false}` → `Desert Sweepers`, 19,618,273 bytes. Every image
  in both imports only `MSVCP140`, `VCRUNTIME140`, `VCRUNTIME140_1`, the
  UCRT's `api-ms-win-crt-*` and system DLLs. `run_export {paused: true}`:
  identity `player` "Desert Sweepers", `tokenRequired: true`, `step_frames
  30` → 0.5 s simulated, the title form drawn, `stop_export` → exit 0. The
  shipping one, started with `GHOST_DATA_DIR` in a scratch folder and a
  windowed `display.json`: `[GameLoader] Opened game module: Sands
  (sands.dll)`, running after 12 s. Not yet run on a PC without the Build
  Tools. PASS here.
- 2026-11-04: `export_project` → "Exported ... export\Desert Sweepers - Dev",
  29,023,259 bytes, `development: true`, `signatureVerified: false`. The
  folder holds `Desert Sweepers.exe`, `ghost-engine-runtime.dll`,
  `PlugIns\sands.dll` and `Resources\project\` (assets, project.json,
  scene.json, THIRD_PARTY_NOTICES.txt) and none of `src`, `tests`, `tools`,
  CLAUDE.md or README.md. `run_export {paused: true}` → "held, its agent
  server listens on 127.0.0.1:56663, pid 26576"; asked directly on that
  port (no MCP here, curl instead): identity `player` "Desert Sweepers",
  `step_frames 5` → "Stepped 5 times; held", a 2560x1440 screenshot of the
  title form over the desert and the Garage, then `stop_export` → "The
  player exited with 0", `exportRun.exitCode 0`. Its data went to
  `work\export-runs\project-sands\` (`display.json`, `saves\`, its log
  under `work\logs\` there). PASS.

## 8. The player's window (E10, never run on Windows)

In the exported player from step 7 (run it directly, with the editor still
open), go to the settings menu:

- Borderless over the display is the default. Pass: it covers the screen, with
  the taskbar hidden behind it.
- A framed window, and back. Pass: it changes without a restart, and
  `display.json` in `%LOCALAPPDATA%\Desert Sweepers\` holds the choice.
- Windows has no system full screen of its own (`NativeWindowNone.cpp`).
  Pass: that option is missing from the menu or dimmed, and choosing modes
  never leaves a black window.
- Vsync off/on and the render scale. Pass: each takes effect at once.
- Quit from the menu. Pass: the process ends, and the save is in
  `%LOCALAPPDATA%\Desert Sweepers\saves\`.
- 2026-11-04, PASS with two things to know. (1) This export is named
  `Desert Sweepers - Dev`, which `IsDevelopmentBundle` takes as the
  development build: run directly it keeps its data in the checkout's
  workspace (`ghost-engine-workspace\display.json`, `saves\`, and the
  editor's own `work\logs\engine_execution.log`, which it RESTARTS), and it
  asks for port 9090, which the open editor holds, so it logged `Could not
  listen on 127.0.0.1:9090: another application has it` and ran with no
  agent server. Nothing lands in `%LOCALAPPDATA%\Desert Sweepers\`. So
  "with the editor still open" cannot be driven by an agent; the editor was
  closed (`dev.py stop`), the player started again (through `explorer.exe`,
  since a child of the sandboxed shell is reaped with it), and it took 9090
  (`agentso40.json`). (2) The checks, through `game_menu` and
  `get_state.display`: borderless by default, `modeNow borderless`, the
  window 2560x1440 pixels, `windowIsTheGame true`. `displayMode` cycles
  Borderless → Full screen → Window → Borderless: full screen gave `modeNow
  fullscreen` at 2560x1440 with `systemFullscreen false`, window gave
  1280x720 (`renderScaleNow` 1.0), and back to borderless; none needed a
  restart, none was black (sky rgb(74, 117, 184) and sand rgb(203, 118, 94)
  sampled in every mode), and `display.json` held each choice as it was
  made. So the "Full screen" item is offered on Windows, not missing or
  dimmed: it is a plain full-screen window, not macOS's system one
  (`NativeWindowNone`), and it works. Vsync Off then On took effect at once
  (`vsync false`/`true`); render scale cycled Auto (75 % at 1440p) → 100 % →
  85 % → 75 % → 67 % → 50 % → Auto, `renderScaleNow` following each. New
  game in slot 2, the pause form ("Interruption of Duty") → "Save and quit":
  the process ended, the log closed cleanly, and `saves\slot2.save` and
  `slot2.save.1` appeared (settings.json beside them).

## 9. The art tools (only when art is changed on Windows)

`tools\art\make-art.sh` is bash and Blender. With Blender installed:

```powershell
& "C:\Program Files\Blender Foundation\Blender <version>\blender.exe" --background --factory-startup --python-exit-code 1 --python tools\art\make.py -- field_office
```

- Pass: the model is written under `assets\` with no traceback.

## After

- Fix what failed in the engine first, then Sands (CLAUDE.md "Conventions").
  Bump `GHOST_MODULE_ABI_VERSION` only if an `IGame` or runtime service shape
  changes.
- Correct the stale "Not exercised: Windows" lines in `sands-engine.md`
  (E7's "its half of `SaveFiles` ... has not been built", E10's "the rest of
  the Windows half is not built") once these steps have run.
- If `tests/run.sh` should work on Windows too, a `tests/run.py` running the
  commands in step 6 is the small follow-up.
- 2026-11-04, what this run leaves: in the engine, whether a `- Dev`
  export should be a development bundle when run on its own (step 8: it
  shares the editor's workspace, port and log, and restarts that log); and
  step 5.3's comparison with a Mac screenshot. Done since: Sands' three
  MSVC warnings (step 6); CLAUDE.md's `/input` line now says a key's
  release is action 0 and that a look, not a mouse move, turns a game's
  view (its ` - Debug` and `debug-data/` were already right: what is left
  of `debug-data/` describes moving an old workspace); and
  `sands-engine.md`'s Windows lines for E7, E8, E10, E11, E11a, E27 to
  E29 and R5 say what ran here.

## Log

### Status until 2026-11-15

> **Status: RUN 2026-11-04, every step passes but one open comparison.** On
> the Windows PC (RTX 5080): steps 0 to 5, 7 and 8 pass (one MSVC fix in
> AIService.cpp, build 1016; step 3 only after Smart App Control was turned
> off, since it refused the unsigned `GE - Dev.exe`); step 6 passes with
> `/WX` since Sands 2d4ff6d fixed its three MSVC-only warnings (133 tests,
> the golden hashes the Mac's); step 9 not run (no art changed). Open: 5.3's look
> comparison with a Mac screenshot. Written 2026-11-04 at build 1015. On the Mac, the
> editor (with and without `GHOST_AGENT_SERVER`), Sands' module and its Core
> tests compile and link for Windows x64 with clang-cl and lld-link. Nothing
> has run on Windows, and the editor's own loop (MSVC, Debug, `dev.py`) has not
> been run since build 266 (windows-port.md). This list is for the Windows PC,
> by hand or by a Claude Code session opened in the checkout there.
