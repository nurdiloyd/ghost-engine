# Ghost Engine — Repo map

Part of the agent guide, moved out of [CLAUDE.md](../../CLAUDE.md) word for word
on 2026-11-29; CLAUDE.md's "Repo map" points here. When the code changes
what this file says, change it here, in the same commit.

- `ghost-engine-source/` — the engine (C++17, OpenGL, GLFW, and Metal for path
  tracing on Apple silicon), in two halves.
  `src/Runtime/` builds `ghost-engine-runtime`, a SHARED library: the window,
  clock, platform, log, audio, input, GL, the game host and the world a project's
  game can be (SceneGame, SceneService, SceneRenderer), and `src/Runtime/Text/`,
  the world's text package (namespace `GhostText`: `Font`, `GlyphAtlas`,
  `TextLayout`), which includes nothing of BendGUI's or of
  `Contexts/` and compiles its own static stb_truetype (as `TextureLoader`
  compiles stb_image), and `WindowPainter`, the runtime's
  own 2D painter in window points that draws the player's opening and the
  agent's overlay, never in the SDK, and
  `RayTracingService`, the GPU's ray tracing for a scene that asks to be path
  traced, and `PathTracer`, a game's half of it that `SceneRenderer` owns (Metal
  on macOS, in their `.mm` halves, whose kernels are MSL strings the runtime
  compiles when it starts, so a player carries them; nothing yet on Windows).
  `src/Editor/` builds the app that links it: the AI service, the project store
  and the UI. `src/Player/` builds `ghost-player-main`, the `main()` a shipped
  game links instead of the editor, and `GhostPlayer.app` from it — a player with
  no game linked in, which opens the module in its own `Contents/PlugIns/`, carried
  inside the editor's bundle so that exporting a project the editor builds is a
  copy, the module and a signature rather than a compile of a player. A
  player has no Play button, so it is the thing that presses one: at boot it
  plays its "Ghost Engine" opening (`PlayerSplash`: the logo's thin lines,
  which swell until the person behind them is there, and its name, from
  `assets/splash/`, drawn by the runtime's `WindowPainter`; both made from the
  logo's vectors in `assets/logo/`, as the app icon is; one low sound with it,
  from its first frame on screen), then the studio's card its manifest's
  `"studioSplash"` names (a logo of the project's on a colour, with a sound
  of the project's where it names one, `"soundDelay"` seconds after it, and a
  folder of pictures the logo moves through first, `"frames"`, each named for
  the sixtieth of a second it comes in at), loads the
  game behind its last frame,
  three small dots taking turns on it, which Windows' own compositor turns
  (`LoadingDots`), so they go on while the main thread waits for the driver
  (elsewhere `PlayerSplash::DrawLoading` draws them, between the game's
  loading steps, its modules and its shaders' links included,
  `GLProgram::SetLinkListener`), until the game's first frame replaces it at
  once; the run has begun behind it by then, and the game is told that it is
  not seen yet (`GameFrame::isCovered`) and is not heard, only the splash's
  own bus (`AudioService::SetGameCovered`) — a key or a click skips
  it, and a player started with `GHOST_START_PAUSED=1` or
  `GHOST_SKIP_SPLASH=1` has none; a first start on a machine compiles the
  shaders its export carries behind the opening (`GLProgram::BeginWarmUp`) and
  says so under the dots once that is long, in the manifest's own words,
  `"studioSplash"`'s `"firstStart": {"en", "tr"}` — then it
  triggers the game's runtime itself with `GameHost::StartRun`, and gives its
  game the whole window at whatever aspect it is (`IGame::Shape` is the
  editor's question). The window is the game's: it
  opens borderless over its display, the menu bar and Dock hidden while it
  is in front, or in macOS's own full screen or a framed window, with vsync,
  a frame limit
  and a render scale (the 3D drawn at that share of the window's pixels and
  made larger by an edge-keeping, sharpening upscale, `auto` keeping it to
  1920 × 1080's), and a quality block (`QualitySettings`: the textures'
  largest side, the shadow maps' size, the samples, ambient occlusion,
  contact and soft shadows, the upscale's sharpness), as `display.json` in its data folder says, which a game's settings
  menu sets through `WindowService::ApplyDisplay` and an agent through
  `set_display` (`get_state`'s `display`); in the editor the window's
  settings change nothing and the quality is drawn as set. For a
  scene whose `"camera"` asks for
  `"frameInterpolation"` it shows a frame MetalFX makes between each two the
  game draws (`FrameInterpolation`; `set_frame_interpolation`
  and `capture_frame_interpolation` in the player, `get_state`'s
  `frameInterpolation`). The library is shared so the editor, a
  game module and a player share one copy of its static state. A game module links
  the runtime's exports: left undefined for dyld on macOS
  (`-Wl,-undefined,dynamic_lookup`), resolved against `ghost-engine-runtime.lib` on
  Windows, where a DLL exports only what it is told to (`WINDOWS_EXPORT_ALL_SYMBOLS`
  for functions, `GHOST_API` on `Contexts`, `IGame` and `SceneGame`,
  `Infrastructure/GhostApi.h`), and a module whose toolchain stamp
  (`GhostModuleToolchain`) differs from the runtime's is refused. Vendored:
  `src/Plugins/glad`, `src/Runtime/Plugins/` (httplib, stb_image_write, cgltf).
- `bend-gui/` — a GIT SUBMODULE: the repository `github.com/nurdiloyd/bend-gui`
  (public, MIT; `project-gui` before), which Ghost Todo uses too at the same path. Its
  `bend-gui-source/` is BendGUI, the custom immediate-mode GUI, which the root
  CMakeLists adds. `export-debug.sh` and `dev.py build` fetch it when the folder is
  empty (a fresh clone, a new worktree); a clone takes `--recurse-submodules`.
  There is NO checkout of bend-gui on its own (the clone beside the projects
  was removed on 2026-11-15): a BendGUI change is made INSIDE this submodule, in
  the worktree of the work that needs it (never the main checkout's), on a branch
  from bend-gui's `origin/master` (`git -C bend-gui checkout --no-track -b
  <name> origin/master`, never on the detached HEAD a submodule stands at),
  committed there and pushed to bend-gui's origin, which is how Ghost Todo's
  submodule takes it to be tried there too. Built and tried in BOTH projects, it
  is merged into bend-gui's `master` from this submodule by bend-gui's own
  `merge-to-master` (`bend-gui/.claude/skills/merge-to-master/SKILL.md`, which
  Claude Code lists as `bend-gui:merge-to-master`), and the engine's branch
  records the merge (`git add bend-gui`, a commit).
  No skill moves it on its own (`update-space` asks about what is not
  committed in it); `project-workflow:commit-changes` asks before committing a moved one. Its
  CMakeLists is built here with `BEND_GUI_HOSTED` ON. It never includes engine
  headers, and only the editor links it: neither the runtime
  nor a player carries any of it. Its GLFW calls go to the runtime's GLFW, the
  one copy in the process, which the runtime DLL exports (GLFW's own
  `_GLFW_BUILD_DLL`, set on its target at the top level). Vendored `src/stb/`,
  whose headers the runtime compiles its own static copies from.
- `project-cities/` — **not part of this repository**: its own git checkout, cloned
  when it is wanted beside this repository (`../project-cities`, as Sands is
  `../project-sands`) and opened by path. No copy is kept in
  `ghost-engine-workspace/projects/` since 2026-12-06. It is a game project the editor builds like any
  other: `src/**/*.cpp` against the bundle's SDK into `cities.dylib` / `cities.dll`
  in `work/module-cache/`, its manifest naming no `build`. The engine never names it.
- `ghost-engine-workspace/` — untracked: the checkout's bundles (`export/`),
  `dev.py open`'s windows (`editors/`) and screenshots, and on a Mac the
  development build's data folder. On Windows that data folder is
  `%LOCALAPPDATA%\Ghost Engine Dev`, a worktree's `Ghost Engine Dev (<name>)`
  (the user's word, 2026-12-13; `development-data.txt`). Either way
  (`Constants::UserDataDir()`): `projects/` holds the
  projects New Project made, and `work/` (`Constants::WorkDir()`) what the editor
  keeps for itself: the project list (`projects.json`), the theme,
  logs, the modules it builds out of projects (`module-cache/`), the agent port,
  run_export's folders and screenshots (and Play's saves in an editor that
  keeps them apart, below). An editor that opens a
  workspace from before moves its `debug-data/` up into it
  (`Constants::MoveUpFormerDebugData`, the project list's paths rewritten) and
  what sat at that folder's top into `work/` (`MoveIntoWorkDirectory`); a shipped
  game's folder keeps `logs/` and `saves/` at its top.
- `.claude/tools/` — two tests run by hand: the physics fixtures and the tabs' flash measure.
- `archive/releases/GE <n> - Dev\` (Windows, with its `-symbols\` and `.zip`,
  as the shipping editor's `Ghost Engine <n>\` beside it, since 2026-12-13)
  and `ghost-engine-workspace/export/GE <n> - Dev.app` (Mac) — the development build: linked into
  the build tree, then numbered and moved to the checkout's ghost-engine-workspace/export by `bump-version.sh`,
  replacing the previous one there; a worktree's carries its folder's name,
  `.claude/worktrees/<name>` building `GE <n> - Dev (<name>).app` (a sibling
  `../project-engine-<name>` from before, less the main checkout's name and a
  dash). It finds its workspace
  by `Contents/Resources/development-workspace.txt`. `export.sh`'s release goes
  to `archive/releases/` (untracked).
- `ghost-engine-source/version.txt` — build counter: the number on its first line, and
  `branch: <name>`, the branch the number was taken on, below it. A build carries the
  number and never steps it; `ghost-engine-source/next-version.py` (the `increase-version`
  skill) steps it before a build that is to carry a new one (BUILD.md "Version"); commit it
  with the work that produced it.
