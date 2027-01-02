# Editor scenes and how they flow

The word "scene" means three things in this codebase. This file is about the
first; the other two are named here only so they are not confused with it.

1. **Editor scene** — a full-window UI screen. `EditorScene` enum in
   `src/Editor/Contexts/Editor/UI/EditorUI.h`; one `AEditorUIScene` subclass each.
2. **Viewport mode** — `SceneViewMode` (`Scene` / `Game`), which camera the
   3D viewport inside the Project scene looks through. Not an editor scene.
3. **Game scene** — the entity world the AI authors (its tools write `scene.json`
   → `SceneSpec` → the project's `Game : SceneGame`, whose own
   `SceneService` registry its `SceneRenderer` draws). One per project. Not an
   editor scene either.

## The three editor scenes

| `EditorScene` | Class, folder under `src/Editor/Contexts/Editor/UI/Scenes/` | Shows |
| --- | --- | --- |
| `Home` | `EditorUIHomeScene`, `HomeScene/` | The scene the app boots into. A click on the status dot in its bottom-left corner, and Cmd+K (Ctrl+K on Windows), open the command palette over it (`CommandPalette`, the editor's one), where all but New project is greyed until a project is open. "Ghost Engine" title, New Project and Open Project side by side (the second the system's folder picker), then the projects, newest first, each with a hover-only delete button. A Settings button (`show_home_settings`; in the top-right corner of an editor with a window of its own, and in a tab of a shell's window the tab strip's last button, `show_tab_settings`, Home drawing none) opens Home's settings popup over a dimmed window (`EditorUIHomeScene::DrawSettingsPopup`): first the Appearance, a Dark | Light | System toggle that moves every colour still its palette's to the other palette (`Theme::SetAppearanceSetting`, `set_appearance`; System takes whichever the system is in, asked of the OS every frame by `EditorUI::FollowSystemAppearance` through `BendGUI::IsSystemDark`, so it turns with it; a colour changed by hand stays as set, and the choice is kept in `theme.json` as `"appearance": "light"` or `"system"`), then every colour the editor draws with (`Theme::AllColors()`), its Theme name, then a swatch beside its hex field, under its group, scrolling. A colour is changed by typing its hex (`#RRGGBB` or `#RRGGBBAA`) in its field: drawn so everywhere as it is typed, and written to `theme.json` in the user data directory's `work/` (`Constants::ThemeFile()`, read at boot) when the field lets go. A changed colour's row has Default; `reset_theme_colors` puts every one back and removes the file (`set_theme_color`, `list_theme_colors`). Under the colours, the stroke widths (`Theme::AllStrokes()`: `StrokeRegular`), each a name and a field, changed by typing its width in points (0 to 8) as a colour is, and kept in the same `theme.json` (`set_theme_stroke`, `list_theme_strokes`). Under the strokes, the corner radii buttons are rounded by (`Theme::AllRadii()`: `RadiusButton`, also the Inspector's component cards and the Add Component and Hierarchy menus, `RadiusButtonBig` for Home's New Project and project rows, `RadiusButtonSmall` for the text fields and the colour swatches, and `RadiusPanel` for the viewport's frame, the Hierarchy and Inspector cards and every popup; every box in the side panel, a Hierarchy row, Add Component, a card's fields, switches, choices, gizmo modes and Remove and the menus' items, is `RadiusButtonSmall` at `HeightButtonSmall`), typed in points (0 to 32) the same way (`set_theme_radius`, `list_theme_radii`), and last under them `CornerSmoothing`, how smooth every corner those radii make is (BendGUI's Smooth corner, 0 a plain round one, 1 the softest; 0.7 to start), typed as a number from 0 to 1 and kept in `theme.json` as `"cornerSmoothing"` (`set_theme_corner_smoothing`; `list_theme_radii` answers it too). Under the radii, the button heights (`Theme::AllHeights()`: `HeightButton`, `HeightButtonBig` and `HeightButtonSmall`, the colour swatches' size and the top bar's buttons), typed in points (8 to 96) the same way (`set_theme_height`, `list_theme_heights`). Under the heights, the spacings (`Theme::AllSpacings()`: `PanelGap`, how far apart the top bar's and the side panel's cards stand, `WindowInset`, how much further than `PanelGap` those cards, the Game view's frame and the status dot stand from the window's edges (what a card holds sits `PanelGap` + `StrokeRegular` from its edges, `Theme::CardPadding()`, so it follows both), and `TextInset`, how far text that starts at its box's left edge sits in from it: an input's text, a value, a Hierarchy row's name, a component card's name and labels), typed in points (0 to 16) the same way, and under them the spacings made of others (`Theme::AllDerivedSpacings()`: `WindowPadding()`, `CardPadding(n)`), each with how it is made in grey and its length in a box with nothing to type in (`3n + 0.5` for one that takes a count of gaps) (`set_theme_spacing`, `list_theme_spacings`; `reset_theme` puts back all five kinds and the smoothing). Then Updates: a Check for Updates button in an exported build (`UpdateService::CheckNow`, `check_for_updates`; Sparkle answers in its own window), and "Not in this build" in grey anywhere else. Last, the Credits: Licenses, a "Third-party notices" button that opens `THIRD_PARTY_NOTICES.txt` from the bundle's Resources in the system's text viewer (`EditorUIHomeScene::OpenCredit`, `open_credit {"credit": "icons" | "notices"}`). Apart from those it has no buttons of its own: Escape or a click outside closes it, the drag strip above it included, and a press held or dragged on that strip still moves the window. There is one kind of thing in this list: a project. One whose game module cannot be opened is drawn dimmed and does not respond to a click. |
| `Project` | `EditorUIProjectScene`, `ProjectScene/` | The editor: 3D viewport column on the left, top toolbar. In the Scene view the viewport takes the whole window and a side panel floats over its right edge (`DrawSidePanel`): two rounded cards with the scene around them, whose area the editor hands `GameHost` each frame as covered (`SetViewportCovers`), so a click or a wheel there is the card's and not the scene's. The cards are the Hierarchy (`DrawHierarchy`), every object the game lists — Delete (or Backspace) deletes the selection as one undo step, and undo puts it back where it stood (`CommitDeletion`, the `delete_object` command); a right click on a row selects it and opens a menu at the pointer: Duplicate (as Cmd+D, `duplicate_object`: a copy named "Name (1)" right after it), Delete, which does the same as the key — both grey for an object the game keeps — and Create Empty, Cube, Sphere, Camera, Text and Sprite (`create_object`'s presets), each one undo step that selects what it made, closed by Escape or a press outside it (`DrawObjectMenu`) — and under it the Inspector (`DrawInspector`): the selection's name as its title, which a click edits and Return or a click elsewhere commits as a rename (`DrawObjectName`, one undo step; refused when empty or another object's), then the Transform's card — its Move/Rotate/Scale buttons (W, E, R) on the card's header, right of its name, and its position, rotation (Euler degrees) and scale fields — then a section per component (MeshRenderer, Collider, Rigidbody, Behaviour) with its fields and a Remove button — a Behaviour's own `fields` from the scene among them, a number, a switch or text edited like any field and a list shown as how many it holds — all of it scrolling, with Add Component on the title's row, at its right — it opens its kinds on a card of its own over everything, under the button where the window has room and over it where it has not. The selection is outlined in the Scene view together with its collider, what the physics takes it to be. Cmd+K (Ctrl+K on Windows) opens the command palette over a dimmed window (`CommandPalette`, owned by `EditorUI` and drawn by Home as well): every editor command that needs no argument it is not given, filtered by typing, with its keys, the ones that cannot run now greyed with why; Up and Down choose, Enter or a click runs, Escape, a click outside or Cmd+K again closes. Home, the Scene/Game view toggle, the Gizmos button, the speaker, Adjust and Export are drawn for every project — the two views are the editor's own, and every project can be shipped. At the bar's right end, left of the speaker, the Gizmos button (`DrawGizmosToggle`, the `toggle_gizmos` and `set_gizmos` commands, `get_state`'s `game.gizmos`) shows or hides the game's gizmos in the view shown, lit while they are on: the lines a game draws over its world to show what is not drawn (`IGame::DrawGizmos`), faint where the world stands in front of them, on in the Scene view and off in the Game view until asked. All of them are drawn for every project, and nothing in the bar asks what is running whether it is there. Pause and Step have no buttons: they are the `pause`, `resume` and `step_frames` commands. The game's own HUD is drawn over the viewport in the Game view only: the Scene view is the editor's surface, and nothing of the game's reads input there. In the Game view the game reads input only while Play is on; stopped, its HUD is drawn inert. While an AI is at work — the chat writing a reply, or an agent driving the app through the agent server (it holds the lock, or sent any request in the last 1.5 s but listing the commands, which an idle MCP server does every 5 s) — the whole window glows inwards from its edges, over everything (`EditorUI::DrawActivityGlow`: `BendGUI::DrawInnerGlow` in `Theme::AppSign`). While an agent holds the lock, its pointer is drawn there too, as a white centre with a teal dot trailing it (`EditorUI::DrawAgentCursor`, `icon-cursor-2` over `icon-cursor-2-shadow`). So is the agent status dot in the window's bottom-left corner, on every screen (`EditorUI::DrawAgentStatus`): green while a Claude session is connected through MCP, amber while the agent server listens with none, red when it could not listen, and in words while hovered; a click on it opens the command palette, and another closes it (an unseen button over it, `EditorUI::DrawAgentStatusButton`, which the editor keeps out of the viewport); while a popup is up it is drawn dimmed and shows no label. All three are drawn after `/screenshot` reads the frame, so no screenshot contains them unless it asks for them (`/screenshot?overlay=1`). Play pulses the viewport frame's border instead. |
| `Export` | `EditorUIExportScene`, `ExportScene/` | Making an application of the active project: a bar, the last line of whatever is doing it, and Cancel. A project whose manifest has a `build` runs it; one the engine's scene runs is copied out of the scene player. |

`EditorUI` owns one instance of each and a pointer to the active one;
`EditorUI::SetScene(EditorScene)` swaps the pointer. Scenes are never
constructed or destroyed on a transition, so a scene's members persist across
visits (the Home list scroll offset).

## Transitions

```mermaid
stateDiagram-v2
    [*] --> Home : app start (EditorUI::activeSceneType)

    Home --> Project : New Project clicked\nCreateProject(title); EnterProject()
    Home --> Project : project row clicked\nOpenProject(index); EnterProject()
    Home --> Home : delete button on a hovered row\nDeleteProject(directory), to the Trash

    Project --> Home : Home button\nGoHome(): StopPlayMode(); StashActiveProject(); ApplyActiveProjectScene(); SetScene(Home)
    Project --> Project : the map's Export node\nOpenExportPopup(): which platform, macOS or Windows
    Project --> Export : the popup's macOS or Windows\nStartExport(): SetScene(Export); StartProjectBuild()

    Export --> Project : export finished or Cancel\n(g_isExporting false → SetScene(Project) from DrawScene)
```

The editor asks for no key: it carries no AI of its own since 2026-12-13, and an agent drives it from outside.

### What each transition does to the project and the 3D view

- **`EnterProject()`** (`EditorUIHomeScene`): the one door into the editor.
  `StopPlayMode()`, then `EditorUIProjectScene::OpenProjectGame()`, then
  `SetScene(Project)`. A project the
  editor builds (`ProjectBuilder::IsBuiltByEditor`) gets an `UnbuiltGame` and a
  build, and `CollectProjectBuild` activates the built game when it lands; any
  other is activated now with the game `GameLoader` makes for its module
  (found by `ProjectService::ResolveModulePath`). The
  game loads itself out of the project's directory: `SceneGame::Load` reads
  `scene.json` (an empty spec when there is none) — `CitiesGame::Load` first
  writes one from an older `city.json`, or a new city's, when there is none — and
  `Activate` resets the
  `EditorCamera`. A row click reaches it through
  `OpenProject(index)`, which reads the project again from its directory — the
  list only says which one. The editor keeps no copy of the game's files: the
  game reads them, and writes them back in `Save` (after every authoring edit,
  through `GameHost::SaveActiveGame`).
  A row whose manifest has gone since the list was read opens nothing and drops
  out of the list.
- **`GoHome()`** (`EditorUIProjectScene`): stops Play, then `GameHost::Clear()`,
  which asks the game to `Save` into its project directory before `Unload` (GL
  resources go while the context is current). The same path runs at shutdown, so
  quitting saves as reliably as going Home;
  parks the active project back into `savedProjects` via `StashActiveProject()`,
  then `SetScene(Home)`. Nothing clears the entity store: with no game active
  nothing draws it, and the next `Load()` replaces it.
- **Project Settings**: a popup of the project's screen (`OpenProjectSettings`,
  `DrawProjectSettings` in `EditorUIProjectSceneSettings.cpp`), opened by the gear
  beside the project's name on its map, the Export popup's Project Settings
  button and `show_project_settings`: the game's name, version, company and icon,
  which an export gives the game's executable (BUILD.md, "Export on Windows"), and
  under them, to read, the project's dev and prod exports: the name each gets, by
  the name and version as they are typed, and what the manifest's `"exports"` puts
  into it alone (`ExportSettings::Describe`; BUILD.md, "Dev and prod"), or why
  nothing can be exported by it.
  Save or Enter writes them into `project.json` (`ProjectService::ChangeGameSettings`,
  as `set_project_settings` does) and says why when it cannot; Cancel and Escape
  leave it as it was, and a click beside the popup closes nothing, so nothing
  typed is lost. The icon is chosen in the system's file picker and shown at 64,
  32 and 16 points as it will be worn.
- **Export**: the project map's Export node (no button of the top bar's since 2026-12-13) opens the Export popup first (`OpenExportPopup`,
  `DrawExportPopup`, the `show_export_popup` command): over a dimmed window, in a
  layer of its own as the Adjust popup is, the project's title, the platform
  (macOS or Windows, this machine's as it opens), Dev and Prod side by side, Project
  Settings and Cancel; what each of the two makes and holds is the Project Settings
  popup's to say. An export this editor cannot make, or a manifest it does
  not understand, dims Dev or Prod with why under it (`KindUnavailability`). A platform this editor cannot export for is dimmed, takes no click and
  says why under the two (`EditorUIExportScene::PlatformUnavailability`, read as the
  popup opens): Windows from a Mac that carries no Windows player or has no
  clang-cl, lld-link and Windows SDK (BUILD.md, "Windows exports from a Mac"), or
  for a project built by its own command; macOS on Windows. Cancel, Escape or a
  click outside closes it without exporting. Dev or Prod closes it and calls
  `StartExport()` with that kind and the platform's target, as `export_project` does, and only
  then is the Export screen up. `StartProjectBuild()` takes one of two paths. A project whose
  manifest names a `build` argv has it run in the project's own directory
  (posix_spawn, no shell), its output streamed into the status line and its
  `product` revealed when it exits cleanly. A project the editor builds is
  shipped by `StartModuleExport()`: its module built (or taken from the
  cache), `Constants::PlayerApp` copied out of the editor's own bundle into
  `<project>/export/<title>.app` (`<title>/` on Windows), the module into its
  `Constants::PlayerModulesSubdir` (`Contents/PlugIns/`, `PlugIns/`), and the
  project's manifest and data into its `Constants::PlayerResourcesSubdir` under
  `project/`, which is the first place a player looks for a project. On macOS the
  bundle's extended attributes are then cleared and it is signed ad hoc and
  verified (`codesign --verify --deep --strict`); on Windows the folder is an
  unsigned copy, checked for the files the player opens, and shown in Explorer
  (`SHOpenFolderAndSelectItems`). A project that is neither — no build and no
  `src/` — says so through
  `FailExport()`, on the same screen. Either path runs on a worker and reports
  through the globals `g_isExporting`, `g_exportProgress`, `g_exportStatus`
  (`g_exportMutex`). `EditorUIExportScene::DrawScene` draws the progress UI
  while `g_isExporting` is true and calls `SetScene(Project)` itself the first
  frame it is false, so "finished" and "cancelled" are the same edge.
- **Play** is not a scene change. `PlayClicked()` calls
  `GameHost::StartUndoableRun()` or `StopRun()` and pulses the panel border; the
  host snapshots the game, shows its own view on the way in, and restores it on
  the way out, so a run can be undone. The editor's undo history is put back with
  it, an inspector or gizmo edit made during the run is never saved, and the
  selection survives when the restored world still has that object.
  `GameHost::Clear()` stops the run too,
  which is what makes going Home and quitting the app save the world as it was
  authored rather than as it was played. Scene application is frozen while Play
  is on. Play is also what opens the game's input: `Input::IsGameInputAllowed`
  is true only in the Game view with Play on and no text field focused, and every
  `Input` read answers nothing while it is false. The editor camera reads
  `Input::Editor` instead. A game's screens are objects of its world: drawn stopped too, and as deaf as its tools, since they
  read the same `Input`. The editor draws only "No camera" over the Game
  view, from `GameHost::ActiveGameViewNotice`.

## Per-frame order (`EditorUI::Render`)

```
AgentServer::ProcessEvents()              agent-server events: input, commands, screenshots
Input::PublishTextInputFocus(...)
cursor: remote (agent /input) or real GLFW
OperateDrag()                             the scene's drag area (IsOverWindowDragArea) drags the window unless CanDragWindow() says no
BendGUI::BeginFrame()
activeScene->DrawScene(win_w, win_h)      exactly one editor scene draws per frame
BendGUI::EndFrame()
frameScrollDelta = 0                      then the game phase: GameHost::Update
```

Inside `Project`, `DrawScene` draws in this order: `DrawGamePanel` (viewport,
with the 3D pass at its end), `DrawTopToolbar`, `DrawSeperators`. Only `Project` overrides `CanDragWindow`:
it returns false while a toolbar button is hovered, so clicking Play does not
start a window drag. It overrides `IsOverWindowDragArea` too: the window is
held by the top bar's card alone, not the band around it; every other screen is
held by the strip along its top, `TopPanelHeight()` tall. While a popup is up, a press there waits to tell
what it is: moved 4 pt or held 0.3 s, it drags the window; let go of before
either, it is handed on a frame later as a click (down one frame, up the next),
which the popup's dim takes as a click outside and closes on (`EditorUI::OperateDrag`).

## Driving the flow without hands

Coordinates are window points; the numbers below assume a 1280-wide window
(the default). Take a screenshot with `./ghost-engine-source/screenshot-debug.sh`.

The numbers below are an editor's own points, and so a tab's, whose picture
begins under its window's tab strip: sent to that
tab's agent server they are as written. The strip is the shell's, the
process that owns the window: a tab as tall as a button
(`Theme::HeightButton`), `Theme::WindowPadding()` above it and
`Theme::CardPadding()` below it, ended on a whole pixel: 34 points at the
theme's defaults and 100 % (`EditorUIProjectScene::ShellTabStripHeight`),
its bottom edge a stroke in the border's colour across the window
(`EditorUI::DrawTabStripEdge`), a panel's gap under the tabs. An
`/input` to the shell
counts from the window's top, so everything of the tab's is 34 points lower
there at 100 % (the strip and the window's top edge). In a tab the bar's
card reaches its right edge on Windows too, the window's own buttons being
in the strip, so the Windows x values are the macOS ones; an editor started
with `GHOST_TABS=off` has no strip and keeps the window's buttons beside its
bar. The strip begins with Home, 40 points wide from 4 points in (its centre
at `(24, 18)` of the shell's window), which takes the tab in front back to
Home (`send_tab_home`) and is dimmed while that tab is on Home; its tabs
start 47 points from the left, 3 apart, at most 220 wide, their centres at
y 18, each with its close button centred 13 points in from its right end,
and + after the last (`EditorUI::DrawTabStrip`). The strip ends with
Settings, 40 points wide, left of the window's own buttons on Windows (its
centre at `(win_w − 162, 18)` of the shell's window), which opens Home's settings
popup in the tab in front (`show_tab_settings`) and is dimmed while that tab
has a project open. A tab's bar has no Home of
its own and begins with the way back to the map where Home stood, so what
follows it is 58 points further left in a tab than the numbers below, which
are an editor's with a window of its own; and Home in a tab has
no Settings button of its own.

| Step | Where to click (`POST /input`, action 1 then 2) |
| --- | --- |
| Boot | nothing: a saved key validates on its own, about 2 s, then Home appears |
| Home → Project, first project | `(640, 256)` — first row centre (the list starts below New Project) |
| Home → Project, new project | `(523, 192)` — New Project button centre (the left half of the column; Open Project is the right half) |
| Home → settings popup | `(win_w − 36, 20)` — Settings button (width 40, 16 from the right edge); `(win_w − 165.5, 20)` on Windows, left of the window's own buttons. In a tab of a shell's window Home has none: it is the strip's last button, `(win_w − 162, 18)` in the shell's window, or `show_home_settings` asked of the tab |
| Home → Project, a project by path | `(757, 192)` — Open Project button centre, beside New Project: the system's folder picker (`EditorUIHomeScene::ChooseProjectToOpen`, `show_open_project_dialog`; NSOpenPanel run non-modally on macOS, IFileOpenDialog on a thread of its own owned by the editor's window on Windows), which never stops the frame, so the editor keeps drawing and answering while it is up (`get_state`'s `editor.openProjectDialog`). The folder chosen opens as a row does and is listed from then on; one with no `project.json` is refused on the button ("No project.json there", 4 s). An agent with the path in hand uses `open_project {"path"}`; the panel is the user's. |
| Project → Home | `(110, 20)` — Home button (x = 90, width 40); `(28, 20)` on Windows, where the window controls are at the bar's right end and the button starts at x = 7.5 (`PanelGap` + `WindowInset` + `PanelGap` + `StrokeRegular`). In a tab of a shell's window there is none in the bar: Home is the strip's first button, `(24, 18)` in the shell's window, or `go_home` asked of the tab |
| The bar by workspace | The bar is the workspace's. It is its card alone on every screen, with no band: what shows around it is the screen under it, drawn to the window's top, the window's grey where nothing else is. Over the project's map the bar has no band and no right end, and its card floats on the map's dots, which go on under it (the user, 2026-12-13: "bu sayfada da diğerlerindeki gibi topBand olsun", taking back the tab's map with no bar of 2026-12-09, "o halde band'ı da kaldırabiliriz"): it holds the map's glyph and the project's title, where the path starts, and the code's question. Home is the shell's strip's, Export the map's own node, the code's trust question the Build node's (no bar asks it), and Cmd+Shift+M still mutes. An editor with a window of its own (`GHOST_TABS=off`) keeps it over the map, holding Home and the code's question and nothing at its right end: no title (the map's heading has it, and renames it on a click), no Play, no view toggle. In the Game and Modelling workspaces it begins with the way back, then the workspace's name. On the Game's own map (D16) it holds that crumb alone, Curve Test / Game, with no view toggle, no Play and nothing at its right end: the code's question is its Build node's. In the Game's viewport the name, Game, is a button back to the Game's map (`flow.bar.buttons.game`). The viewport's right end keeps the gizmos, Mute, Adjust and Export; Modelling's has none of them (2026-12-08, the user: "model'ing sayfasında bu butonlar olmasın"), nor the code's trust question and its Build it and Not now (2026-12-09, the user: "bu görünümde, sağ üstteki tuşlar olmasın"; since project-flow.md D23 no bar asks it: the viewport's middle and the Game map's Build card do, and `trust_code`), only a build under way or a failure, after the workspace's name; the small flow of the nodes' dots that stood at its right end was taken out on 2026-12-08. `get_state`'s `flow.bar` gives its name and every button's rectangle in window points (`buttons.map`, `buttons.set`, and in Modelling with an object chosen `buttons.modelling`, back to the objects' map, since project-flow.md M6 a), which is where to click |
| Project → map | the way back, `flow.bar.buttons.map`: the flow's mark and the project's title, at x = 7.5 in a tab (`(57, 18)` for "Curve Test"); as M and `show_flow` |
| A node from a workspace | `open_node`, or its card on the map (`flow.bar.buttons.map`, M; Assets, Codes and Build on the Game's map, `flow.bar.buttons.game` from the viewport); the bar's small flow of dots and the keys 1 to 6 were taken out on 2026-12-08, and a node's card opens under the bar's middle |
| A small node's card | Build, Export and Assets open a card of their own, 300 wide, and Codes since D17: on the map beside the node's card (Build's, Assets' and Codes' on the Game's map since D16, never over its heading; `open_node` of any of them from the project's map opens the Game's map first) (the first side of right, below, left and above where it covers no other card, 240 wide when only that frees it), in a workspace under the node's dot in the bar. A click on the node, its dot, its key or `open_node` opens it; a second click on the node, Escape, a press anywhere else or `open_node {"open": false}` closes it. Its one action is bottom right, at `flow.card.actionRect`: Build (`build`), Stop while one runs (`stop_build`, the project kept open and its game in), Trust and build while its code waits (`trust_code`); Export... (today's popup, the card given up for it), Stop while one runs (`cancel_export`); Show the folder (`show_assets_folder`, since M4 b); Codes' Show the folder (`show_code_folder`, since D17). While Build's card is open a build's popup is not shown. `flow.card` gives the node, `rect`, `action` and `actionRect` in window points |
| The Game's map | Since 2026-12-09 (the user: "Assets ve Build node'larını Game node'unun içine alalım. Game node'una girdiğimizde orda da bir node görünümü olsun") the project's map has three nodes (four until 2026-12-13, when the Architect went), the Game into Export (the Modelling nodes wired to nothing since project-flow.md D24), and the Game holds a map of its own: a click on its card (`open_node {"node": "game"}`) grows it into the Game's map, on the project's map's ground since project-flow.md D25 (no card around it, the viewport's colour and the dots 22 points apart from the window's top, under the bar's card too; the bar's path ends `/ Game`), its heading only the line N wait for you / failed / nothing waits, with its dot, where the project's map has its own, three columns (D17, 2026-12-09, the user: "buraya yeni bir node koysak, codes diye. Assets ve Codes, Build node'una bağlansa, ve Build node'u da tek başına game node'una bağlansa?"): Assets over Codes at the left, flowing into Build ("assets", "code") level with the Scene's middle, and Build alone into the Scene ("module"), which stands at the right as large as the window lets it (300 to 960 wide), its picture of the game (taken again when the card changes size), Open and Play, and the last run under it. Codes counts the project's `src/` with the assets every 10 s: on its node its kinds ("2 sources · 1 other") and "N behaviours · M lines"; its card the files and lines large, each kind with its count and lines, the behaviours in `src/behaviours/`, the file written last and when, and Show the folder (`show_code_folder`); its facts `counted`, `folder`, `files`, `lines`, `bytes`, `size`, `behaviours`, `kinds` (each `kind`, `one`, `count`, `lines`, `bytes`, `size`) and `newest` (`file`, `at`, `ago`). The Game card on the project's map sums the three up: Build's state and word while Build is not ready ("Build: code to trust" under its picture), else the Scene's (playing, paused, stopped); its Scene and Play go straight to the viewport. The Scene card's click, Open or `open_node {"node": "scene"}` grow the viewport out of it (with the game's picture), the bar's Game (`flow.bar.buttons.game`) shrinks it back, and Escape on the Game's map (no card open) goes back to the project's; Escape is the game's in the viewport. `show_flow {"shown": false}` gives back the Game as it stood, its map or its viewport, and a command that acts on the game (D9) opens the viewport. `get_state`'s `flow.level` is map or view, `flow.inFront` is scene in the viewport, each inner node and edge has `"in": "game"`, the Game node's facts `build`, `assets` and `stateOf`, and `flow.gameMap` gives `shown`, `drawn`, `summary`, `waiting`, `failed`, `rect`, `cards`, `rings`, `edges`, `shortenedTexts` and `framesDrawn`; `flow.transition.map` (project or game) and `picture` say which map a transition grows from |
| A workspace opening | A workspace opened from the map grows out of its node's card to the whole window, and `show_flow` (M, the way back) shrinks it back into it: 0.2 s on an ease out (`Theme::WorkspaceOpeningSeconds`, `Theme::WorkspaceOpeningEase`), the map drawn under it and treated as shown until it ends, so a click or a read of the workspace's bar waits for `flow.transition.running` to turn false. Each frame it drew is in `flow.transition.frames`. A command that gives the map way to the Game (D9) does so at once |
| The map alive | the map (`show_flow`) with something waiting, working or failed: each ringed card's state in `flow.layout.rings`, each drawn edge's colour (`working`, `waiting`, `failed`, `border`), dashes and dash phase in `flow.layout.edges`; a running edge's phase moves from frame to frame. A failed build names its file and line (`flow.nodes`' Build facts `failedFile`, `failedLine`, `failedSaid`; its word `failed in <file>`); the heading's line counts what waits (`flow.summary`, `flow.waiting`) |
| Past exports | a project exported twice, then changed: the Export node (`flow.nodes`' export: word "#2 is current" or "changed since #2", facts `history` newest first, `exports`, `changed`, `changedFile`) and its card (`open_node {"node": "export"}`) with the last three; the lines in `<project>/export/history.json` |
| The assets counted | A project with files in `assets/`: the Assets node (`flow.nodes`' assets: word "216 files", facts `counted`, `folder`, `files`, `bytes`, `size`, and `kinds`, each `kind`, `count`, `bytes`, `size`, in the order models, textures, fonts, sounds, others) and on the map its first two kinds, then the rest and the total size when they fit; its card (`open_node {"node": "assets"}`) with the count large, a line a kind, what the modelling pipeline placed, and Show the folder (`show_assets_folder`); counted on a worker every 10 s |
| The last run | A project played and stopped: the Game card's line under its picture "the last run 6 s, 120 fps" ("playing 3 s, 118 fps" while it runs, "held at 3 s" while held); `flow.nodes`' game facts `run` (this one so far) and `lastRun` (`seconds`, `playedSeconds`, `frames`, `fps`, `slowestMs`, `length`, `ago`), kept per project in the editor's `work/runs.json` |
| A project's own nodes | A project whose `project.json` has `"nodes"` (`{"id", "name", "run": [argv] | "open": path or http(s) address}`, at most six): their narrow cards in a row under the six (`flow.layout.cards` by id), each a run node's last result ("passed just now, in 12 s", "failed ..., exit code 3", "running for 4 s", "not run: its code is not trusted") over its command, or an open node's file or host over "opens with the system" / "opens in the browser"; their dots on a workspace's bar after the six, unlinked; a card of their own (`open_node`) with the command, its last result, its last lines in a well and Run, Stop or Open (`run_project_node {"node", "stop"}`); `flow.ownProblems` names the entries left out; results kept in the editor's `work/node-runs.json` |
| Modelling nodes | Since 2026-12-09 (the user: "Modelling bir node türü olsa, ve istediğimiz zaman yenisini oluşturabilsek, ve o da game'e bağlansa ... kendi klasör yapısını açar sadece ordaki modelleri gösterir") the project's map has a Modelling node for the project's first modelling (`modelling`) and one for each entry of its `modelling.json`'s `"nodes"` (`modelling:<id>`), one over another at the left, wired to nothing since project-flow.md D24 (D18 gave each an edge "models" into the Game), and + Modelling under them: a click shows a field for the new node's name, Enter makes it (`new_modelling_node {"name"}`: its objects, images, drafts and concepts in `modelling/<id>/`, the id from the name, Turkish letters by their plain ones), Escape lets it go. While the column has room each shows its objects under way, then its count alone, then its title row alone. A node's click or `open_node {"node": "modelling:<id>"}` opens its workspace, which reads, shows and changes its own objects alone (the bar and the heading name it); every pipeline command takes `node`, the node the workspace shows when left out, and `show_modelling_panel {"node"}` changes it. Every node's models go to the project's models folder. Each Modelling node's facts carry `node`, `folders` and `shown`; `flow.newModelling` gives `rect`, `naming`, `making`, `field`, `name` and `problem`, and `editor.modelling.node` the node shown |
| Modelling's workspace | Modelling (`open_node {"node": "modelling"}`, `show_modelling_panel`) with no object chosen is the objects' map across the window: its heading (Modelling, then N wait for you, working, failed, under way and placed in the game, each with its dot), "under way" a row of large nodes (look, title, word in its state's colour, step dots; ringed when waiting, failed or working) and the dashed + New node (a new object's form in a card beside it), "placed in the game" rows of small nodes, a set one node drawn as a stack with "N parts" (under way while a part is, saying that part's word), and an Assets node at the right (a click opens its card), the placed flowing into it and the work under way dashed "on your yes"; it scrolls with the wheel. A node's click is `show_modelling_panel {"object"}`; `{"object": ""}`, the bar's Modelling and Escape go back to it (Escape: an open picture, then a stage laid over the map, then a form or a step's card, then a part to its set, an object to the objects' map, the objects' map to the project's). The list and its chips are gone (`filter` is refused as an argument the command no longer has). `editor.modelling.layout` gives `level` (objects, object or graph) and `objects` (`rect`, `nodes` each with `name`, `rect`, `group`, `state`, `word`, `parts`, `look`, `lookShown`; `new`, `assets`, `edges`, `summary`, `shortened`, `contentHeight`, `scroll`). Since M5 a (D13), an object chosen: the chosen object's step map (its title, its name, branch and word, a card a step the object has (one model seven, a character eight), in two rows, the second back under the first, linked in the colour of the step they lead into, the waiting card ringed); since M6 b across the window, its cards grown to it (up to 300 points wide). Since M6 c a card's click is `show_modelling_panel {"step"}`, which opens that step's card beside its node (right of it, else left, else at the window's right; never over its node, as the project map's Build card), the map not narrowed and the node marked: its head the step's dot and name, the object's title dim and Esc, then the step's detail (its line, state, the user's word, pictures and numbers), its log folded behind "The log, N entries"; a card taller than the window is held to it and scrolls with the wheel, and the nodes under it take no pointer, as the project map's do. A click on its node again or on bare map, Esc, Escape or `{"step": ""}` shut it (`layout.cardOpen`), and a new object's or another object's map opens with it shut. + New's form and a part's (`new_model_part`, a box over the look) open in a card beside their node; Esc and Escape cancel a form, even from its fields. Since M5 b each card shows its step's picture (`layout.cards`' `picture`, `pictureShown`, `pictureRect`); Escape shuts a picture opened over the middle. Since M5 c a step with a model (build, assemble, review, game, place) shows it, while its card is open, on the model stage at the card's top under its head, the Scene view drawn only there (a drag turns it, a scroll comes closer); its "Over the map" button, or `show_modelling_panel {"stage": "map"}`, lays it over the window's left, the card at the window's right at full height (since combined-modelling.md D66 over the whole page, with no card beside it, and since D67 with no Back), and Escape or `{"stage": "card"}` puts it back (`"drawer"` is refused since M6 c). Since combined-modelling.md S4 a set's map is the two rows every object has (the lanes M5 d put between them are gone): its heading counts its parts, its assembling's node says how many are built ("3 of 4 parts built") and opens its graph, where each part is a box, and its assembling's card lists each part's steps as a row of dots with the step it is at; a part's heading says "part of" its set (a link), the bar reads Modelling / the set / the part (`flow.bar.buttons.set`). The look's card shows the ideas, each with Pick this (`approve_model_step {"step": "look", "choice": "idea-NN"}`), and once one is picked the look, where a box dragged over it makes a part (the part's form). `editor.modelling.layout` gives the step map's and the step card's rectangles (`card`, its `cardHead` and `cardDetail` (no Esc since combined-modelling.md D50), `cardOf` the node it is beside, `cardScroll`, `cardContent`, `logShown`, and `picture`, where an opened picture lies), each card's `rect`, `state` and `word`, each link's `color` and `dashed`, `shortened`, `partOf`, `stage`, `stageButton`, `laidOver` and `cardShown` (the card's buttons and the picture a box is dragged over, with their rectangles); `game.viewport` is the stage's rectangle. A set's parts are boxes on a map of their own: a double click on its assemble step's box (`opensParts`, `show_modelling_panel {"parts": true}`) shows them in the step map's place, a click on one enters it (`{"enter": "<part>"}`), and Escape or `{"leave": true}` comes back to that map as it was zoomed and moved; the bar's path is `<set> / parts / <part>`, set and parts buttons (`flow.bar.buttons.set`, `setParts`). Every map: the wheel zooms it about the pointer, as the `-`, percent and `+` at its bottom right and `{"graphZoom"}` do (1 the size that fits, 0.4 to 4), a drag of the right or the middle button moves it (`{"graphAt": [across, down]}`), a box dragged stands on the grid's point nearest where it is let go (`move_graph_node {"graphNode", "at"}`; `tidy` gives every box back), and a drag of the left button begun outside the boxes draws a rectangle that chooses the boxes it touches (Shift adds, a Shift click on a box puts it in or out, a click on the map or Escape chooses none; `{"graphSelected": [names]}`), which a drag of one moves together (`places`); `layout.level` is `objects`, `parts` or `object`, and `layout.graph` gives the boxes, wires, `shortened` and `overlaps` (ghost-engine-source/tools/modelling/README.md). Since combined-modelling.md D45 the objects' map is drawn on the project map's ground with no card around it (D46: the viewport's colour edge to edge under the bar, the project map's dots 22 points apart; D47, D49: they go on under the bar, with no band, around its card, which floats on them solid), its heading, counts, rows and scroll gone: an object that is no set's part a box (title, "object" or "set of N parts" and its word, its steps as dots, its model or look), + New object a box whose click opens the form beside it (no Assets box, no wires and no `model` output since D65: Modelling only makes models), every box whole cells of the dots, 22 points (`MapGrid`), 8 of them wide in every such map (D68, a longer title or word cut with an ellipsis), its corner on one; an object's click opens its map; zoomed, moved, chosen and tidied as the graph is (`layout.graph` while `layout.level` is `objects`, and `layout.objects`' `nodes`, `new` and `assets` from its boxes), a box dragged kept in `objects-map.json` in the node's objects folder (`move_graph_node` with `objects`, which the objects' map shown implies). Since combined-modelling.md D43 the step map is drawn as the objects' map is (D53: on its ground, with no card, its dots and its 22-point cell, under the bar too), its two rows and cards gone: each step a box 10 cells wide in every object (D69) with its picture, what it reads at its left and what it makes at its right, wired by those files in their kind's colour, zoomed, moved, chosen and tidied as the graph is (`layout.graph` while `layout.level` is `object`), a box dragged kept in the object's `steps-map.json` (`move_graph_node`); a box's click is still `{"step"}`, its card beside it (`layout.cards`, `cardOf`). |
| The map elsewhere | a project with something waiting or failed, open in one tab, and Home in another: the tab's dot in the map's colours (`list_tabs`' `flow` of that tab: ring, summary, counts) and Home's row of it with the ring's dot and the map's line (`get_state`'s `editor.home.rows`, each row's `flow` with the tab's `pid`) |
| View toggle | Game's bar only, 14 right of the workspace's name: Scene and Game in a pill of their own, the live one lit (`set_view`) |
| Gizmos | left of Mute, 4 apart, in the workspaces (not over the map). Shows or hides the game's gizmos in the view shown (`toggle_gizmos`). The modelling panel's cube that stood left of it is gone: Modelling is a node (`open_node {"node": "modelling"}`, `show_modelling_panel`) |
| Untextured | left of Gizmos, 4 apart, wherever Gizmos is, in the Scene and the Game view, running or not; a shaded ball, filled while it is on. Draws the project's world with no paint on it (`set_untextured`; `GameHost::SetUntextured`): every mesh, the ground and the dust one matte light grey in the game's own light, to judge shapes and light apart from colours. Cmd+Shift+U does the same (Ctrl+Shift+U on Windows), in a run too, whose pointer the button, like the rest of the bar, does not get while the game holds it. It starts as shapes alone; `set_untextured {"relief": true}` keeps the normal maps, the baked creases and the ground's ripples and grains, and the button then turns that on and off. Kept while the editor runs, never saved (`get_state`'s `game.untextured`). The bodies' button (`toggle_physics_debug`, the Scene view's alone) is left of it. The model stage has its own, `Textures` at its foot |
| Adjust popup | `(win_w − 72, 20)` — Adjust button (width 40), left of Export, 4 apart; `(win_w − 209.5, 20)` on Windows. The popup opens the frame after the click, below the top bar, and makes everything behind it inert, the viewport included, though a press held or dragged on the top bar's card still drags the window (the band around the card does not), and a click there closes it; it has no buttons of its own, and Escape (GLFW 256) or a click outside it dismisses it. It holds the scene's Lighting, Sky and Sky color (`IGame::ReadEnvironment`/`WriteEnvironment`): Lighting a button that steps between Raster and Path traced (`set_lighting`'s method, saved at once) with a line under it saying whether this machine traces it, in which views, and why not (`DrawLightingSetting`); Sky a button that steps between Color and Physical (`set_sky`'s method) with a line saying what that is and the EV100 a physical one is seen at (`DrawSkyModelSetting`); Sky color, drawn only for a colour sky, a swatch whose picker card holds its hex (`show_sky_color_picker`), and, while a sky is set, Default, which clears it back to the scene background (`Theme::SceneBackground`, a colour of Home's settings popup) |
| Play / Stop | `(win_w / 2, 20)`, in Game's bar only; the log prints `Play button toggled: ON|OFF` |
| Mute | `(win_w − 116, 20)`, the speaker left of Adjust (`(win_w − 253.5, 20)` on Windows), filled and crossed while muted, as the editor opens (`AudioService::SetMuted`, `set_audio_muted`, Cmd+Shift+M); the log prints `Mute button toggled: ON|OFF`. Like Play, it takes no click while the game holds the pointer (`game.pointerCaptured`): Escape gives it back |
| Window controls (Windows) | `(win_w − 115, 17)` minimise, `(win_w − 69, 17)` maximise or restore, `(win_w − 23, 17)` close — the system's own design, drawn by `EditorUI::DrawWindowControls` on every screen over any popup: 46 wide, square, flush with the window's top and right edges, 34 tall (to the bar's card's bottom), Windows' own glyphs (Segoe Fluent Icons through GDI, `BendGUI::LoadSystemIconGlyph`), a 6 % wash under the pointer and the close button #C42B1C. The system's title bar is gone (`BendGUI::UseOwnTitleBar`): the bar's empty part, and the band around its card, answer the window's hit test as its caption, so a press there is the system's drag (and never reaches the editor), and the strip along the window's top, the frame's width (8 points at 100 %), resizes it while it is not maximised |
| Project → Export | The project map's Export node, or `show_export_popup` (the top bar's Export button, at `(win_w - 28, 20)`, is gone since 2026-12-13, Adjust standing at the bar's right end in its place). It opens the Export popup the frame after the click, 540 points wide and centred in the window, as tall as why one of its buttons cannot be pressed needs: the two platforms in a row, then Dev and Prod, each 240 × 40, side by side 12 apart, Cancel at its bottom right. In a 1280 × 716 window on Windows that is `(494, 337)` macOS, `(582, 337)` Windows, `(514, 408)` Dev, `(766, 408)` Prod and `(850, 465)` Cancel (`get_state`'s `editor.popup` is `"export"`; `editor.exportPlatforms` and `editor.exportKinds` say which can be chosen). Escape (GLFW 256) or a click outside closes it, a dimmed one ignores the click, and Dev and Prod really export |
| Project → Project Settings | The gear beside the project's name on its map, `flow.bar.buttons.settings`, or `show_project_settings`; its fields and buttons are in `get_state`'s `editor.projectSettings.areas`, by name, as x, y, width and height |

Apply a scene (opening a project) only while Play is off, and expect
the screenshot to trail an apply by one frame.

Send the move as its own `/input` and let a frame pass before the press. Hover
flags are written while the scene draws, and `OperateDrag` reads them a frame
later: a move and a press in the same frame make the top bar start a window drag
instead of clicking the button under the cursor.

## Adding a scene

1. Create `Scenes/<Name>Scene/EditorUI<Name>Scene.{h,cpp}` deriving from
   `AEditorUIScene`; implement `DrawScene`, override `CanDragWindow` if the
   scene has controls in the top strip, and `IsOverWindowDragArea` if it draws
   a bar of its own to be held instead.
2. Add the enum value, the member, the `friend class` line and the `SetScene`
   case in `EditorUI.h`; add the member to the `EditorUI()` initializer list.
3. New files are picked up by the next build: the source globs are
   `CONFIGURE_DEPENDS`, so no reconfigure is needed.
4. Update the diagram above and the CLAUDE.md frame-order line.
