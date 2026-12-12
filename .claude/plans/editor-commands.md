# Editor commands

**Status:** done (2026-10-13).

## Problem

Everything the editor does is reachable only the way a hand reaches it: a
button at a place on the screen, or a key. An agent — a Claude Code session
checking its change, or any program talking to the agent server — has to drive
it the same way:

- **Selecting an object** means taking a screenshot, finding the object's row
  in the Hierarchy, turning pixels into points, and clicking with a frame
  between the press and the release. The row moves when the list changes and
  when it scrolls; Home's project rows move every time a project is opened.
- **Pressing F, W or Cmd+Z** means knowing GLFW's key codes (70, 87, 343 then
  90), that a key's release is action 0 where the mouse's is 2, and giving
  every key event frames of its own.
- **Knowing what happened** means reading the log (`[GameHost] Focused: …`)
  or a picture. Nothing answers "what is selected", "which view", "where is the
  Scene camera", "is a build running, and how did the last one end".
- **Some things cannot be done exactly at all**: put the Scene camera at a
  known place for a before/after shot, set a transform without a field's focus
  rules, add a component, answer "Build and run it?" without finding the button.

And nothing ties a new editor action to a way of reaching it. F landed as one
more key read in `EditorUIProjectScene::ReadEditorShortcuts`; the next action will
land however its author thinks of it, and each costs the next agent a new hunt.

## Goal

1. Every editor action is a **command**: a name, a one-line description, the
   arguments it takes as a JSON Schema, whether it can run now (and why not),
   and the shortcut that runs it. Registered once, in one registry.
2. Every front end reaches the same commands, and none of them has code per
   command: the keyboard (a shortcut is a binding to a command), the agent
   server (`/commands`, `/command`, `/state`), an MCP server that hands a
   Claude Code session each command as a tool, and a command palette for the
   user (D3).
3. A command answers: whether it did it, a sentence saying what, and data an
   agent checks with numbers instead of a picture. One that takes time — a
   build, an AI turn, opening a project — answers when it is done (D2).
4. A new action is a command first. CLAUDE.md says so, and the editor refuses
   to boot (Debug) with a key binding that names no registered command.

Not a goal: new editor features. The catalogue below wraps what the editor
already does, plus reads of what it already knows. A new feature — creating,
duplicating or deleting an object, say — brings its command with it.

## Design

### The registry

`Runtime/Contexts/Services/CommandRegistry.{h,cpp}`, an AppContext service
added just before `AgentServer` (`AppContext::AppContext`). In the runtime
rather than the editor because the agent server is there, and so that a player
has one too: empty but for its state — and, should a game ever offer commands
of its own (see "Out of scope"), those.

```cpp
// What a command is, as every front end shows it.
struct CommandSpec
{
    std::string name;            // ^[a-z][a-z0-9_]{0,63}$: valid unchanged as a
                                 // Messages API tool name and an MCP tool name
    std::string description;     // what it does, and when it does nothing
    std::string category;        // selection, camera, run, history, authoring,
                                 // build, project, architect, state
    nlohmann::json inputSchema;  // {"type":"object","properties":{..},"required":[..]}
    bool readsOnly = false;      // reads only: served while another agent drives (D1)
};

// The answer, given once: now, by a handler that finishes in its frame, or on
// a later frame by one that keeps it (a build, an AI turn).
class CommandReply
{
public:
    void Succeed(const std::string& message, nlohmann::json data = {});
    void Fail(const std::string& message, nlohmann::json data = {});
    bool IsDone() const;
    // shared state: a handle may be copied and kept
};

using CommandHandler = std::function<void(const nlohmann::json& args, CommandReply reply)>;
// Empty when the command can run now; otherwise why not ("nothing is selected").
using CommandAvailability = std::function<std::string()>;

void Register(CommandSpec spec, CommandHandler handler, CommandAvailability availability = nullptr);
void Unregister(const std::string& name);
void SetShortcut(const std::string& name, const std::string& label);   // from the key bindings
void AddStateSection(const std::string& name, std::function<nlohmann::json()> read);
CommandReply Run(const std::string& name, const nlohmann::json& args, const std::string& source);
```

- **Main thread only**, like everything it reaches (the game's world, the
  editor's history, GL). The agent server's routes are answered by the frame,
  as `/objects` already is.
- **Arguments are checked before a handler sees them**: the required properties
  are there, each property has its JSON type (and its `enum`, when it has one),
  and nothing else was sent — so a typo is refused by name rather than ignored,
  and a handler reads its arguments without checking them.
- **Unavailable is not an error.** `focus_selection` with nothing selected
  answers `ok: false, "Nothing is selected"`; the HTTP status is still 200,
  because the request was good and the editor answered it.
- **Every run is logged once**, with where it came from:
  `[Command] focus_selection (key F): Focused: Teapot Body`,
  `[Command] select_object (agent claude-x): No object is named "Tea"`.

### The editor's commands

- **Key bindings.** `ReadEditorShortcuts` becomes a walk over a table of
  `{key, modifiers, command, args}` — W is `set_gizmo_mode {"mode":"move"}`,
  F is `focus_selection`, Cmd+Shift+Z and (Windows) Ctrl+Y are `redo`. One
  edge per binding, the same refusals as now (a focused field, a popup). The
  table hands each command its label (`SetShortcut`: "F", "Cmd+B", "Ctrl+B"
  on Windows), and a binding to a name nobody registered stops a Debug boot.
- **Where they are registered.** `EditorUIProjectScene::RegisterCommands`, in a
  new `ProjectScene/EditorUIProjectSceneCommands.cpp`: the scene owns what the
  handlers need (the history, the edit sessions, the Play state), and its .cpp
  is already 2,700 lines. Home's (the project lifecycle) beside
  `EditorUIHomeScene`. Each handler calls the method its button or key already
  calls — `PlayClicked`, `StopPlayMode`, `UndoAuthoringEdit`, `RebuildProject`,
  `GameHost::FocusSelection` — and the buttons keep calling those methods: one
  method, two callers, nothing to drift apart. Where an action is still written
  inline in drawing code (Add, Remove and a clicked field in
  `DrawComponentSections`, the colour in `DrawSkyColorSetting`), it moves into
  a method both call (M2).
- **Commands are not clicks.** A popup or a focused field does not stop one.
  One that would land under a field being typed into closes that edit session
  first, as Play does (`PlayClicked`).
- **One meaning for "command".** `AgentServer::SetCommandHandler` is what
  `/exec` hands the AI prompt to; it becomes `SetPromptHandler`.

### The routes

| Route | What it takes and answers |
|---|---|
| `GET /commands` | `{"commands":[{name, description, category, shortcut, readsOnly, available, unavailableReason, inputSchema}]}` — the fields of an MCP tool, plus the editor's |
| `POST /command` | `{"name":"select_object","args":{"object":"Teapot Body"},"timeoutSeconds":60}` → 200 `{"ok":true,"message":"Selected Teapot Body","data":{..}}`; 202 `{"status":"running","id":7}` (D2); 400 a bad argument, named; 404 no such command, with the nearest names; 423 another agent holds the lock (D1); 503 shutting down |
| `GET /command?id=7` | the answer to a 202, waiting again up to `timeoutSeconds` |
| `GET /state` | what `get_state` answers |
| `POST /exec` | unchanged; from M3 it is `ask_architect` under its old name |

A `/command` is queued with `/input`'s events, so a key sent before a command
is applied before the command runs.

### State

`get_state` puts together sections their owners register:

- `game` (GameHost): the module's name, running, view, selection, gizmo mode,
  and the Scene camera — focus, eye, yaw and pitch in degrees, distance.
- `editor` (the editor's UI): the screen (home, main, export), the popup
  (none, settings, build), the project (title, directory, module), the history
  (undo and redo depths), the build (busy, compiled of needed, the last
  failure, trust pending, declined), and whether the Architect is writing.

### The MCP server

`ghost-engine-source/ghost-mcp.py`: pure Python like `pixels-debug.py`, the
MCP stdio protocol written out by hand (JSON-RPC: `initialize`, `tools/list`,
`tools/call`, `notifications/tools/list_changed`) so nothing is installed. Its
tools are the editor's commands as `/commands` lists them, plus `screenshot`
(the PNG as image content) — the one route that is not a command. It names
itself in `X-Ghost-Agent` (`$GHOST_AGENT`, or `mcp-<pid>`) and finds the port
the way the scripts do. With no editor running it lists `screenshot`,
`list_commands` and `run_command`, and a call says how to start one; when an
editor answers it sends `list_changed`. `.mcp.json` at the repository's root
names it, so every Claude Code session opened here has it once trusted.

### The palette

Cmd+K (Ctrl+K on Windows), in the settings popup's frame: a filter field over
every command that needs no argument it is not given (a binding's arguments
count: "Move tool" is `set_gizmo_mode {"mode":"move"}`), with its shortcut, the
unavailable ones grey with why. Enter runs the highlighted one, Escape closes.
The same registry and the same log line, from "palette".

## Decisions

**D1 — Does a command take the lock?**
(a) *No* (recommended). A command is done within its frame and moves no
pointer, so it needs nobody else kept out. While another agent holds the lock
a command that changes anything is refused (423) like that agent's `/input`
would be, and one that only reads is served; but sending one never takes the
lock. An agent that drives the editor only by commands never locks the user's
mouse and keyboard out, and never has to `/release`. The window still glows
while it works (any request in the last 1.5 s).
(b) *Yes, as `/input` does*: the sender holds it until `/release` or 120 s.
*Decided 2026-10-13: (a), a command never takes the lock (over taking it as
`/input` does).*

**D2 — How a command that takes time answers.**
(a) *When it is done* (recommended). The handler keeps its reply and completes
it on a later frame. `/command` waits up to `timeoutSeconds` (default 60,
up to 600); a reply not done by then answers 202 with an id that
`GET /command?id=` waits on again. One call to `build` comes back with the
compiler's errors; one call to `open_project` comes back once its game is in.
(b) *At once, "started"*: the agent polls `get_state` until the build or the
turn is over and reads the outcome there.
*Decided 2026-10-13: (a), answered when done (over "started" and polling).*

**D3 — What goes in this plan beyond the core (M1–M3).** Any of:
the MCP server (M4, recommended: it is what makes the commands a Claude Code
session's own tools, with no curl, no header and no port to know); the palette
(M5: the user's view of the same commands, and what keeps every command
visible to someone); a game's own commands (M6: a module ABI bump, the way to
drive Cities without clicks). Left out, each stays possible: names are already
API-valid, and `game_` is reserved.
*Decided 2026-10-13: the MCP server (M4) and the palette (M5); a game's own
commands are left out of this plan (over taking them as M6).*

**D4 — Can an agent answer "Build and run it?"**
(a) *Yes, as `trust_code` and `decline_code`* (recommended). An agent that
edits `src/` by hand meets the question every time, and today it clicks the
button through `/input`, which this would not stop anyway. A command makes it
explicit and logged under the agent's name (`[Trust] … by agent claude-x`), in
a build that has an agent server at all — Debug only.
(b) *No*: trust stays a click; a command that needs trusted code answers
`ok: false, "the code is waiting on trust"`.
*Decided 2026-10-13: (a), `trust_code` and `decline_code`, logged with the
agent's name (over trust staying a click).*

## The catalogue

| Command | Arguments | Does | Key | M |
|---|---|---|---|---|
| `get_state` | — | the sections above (reads only) | | 1 |
| `list_objects` | — | what `/objects` answers (reads only) | | 1 |
| `select_object` | `object` ("" clears) | `GameHost::SelectObject`; refuses a name the game does not list | | 1 |
| `focus_selection` | `object`? (selected first) | `GameHost::FocusSelection` | F | 1 |
| `set_gizmo_mode` | `mode`: move, rotate, scale | `GameHost::SetGizmoMode` | W, E, R | 1 |
| `set_view` | `view`: scene, game | `GameHost::SetActiveView` | | 1 |
| `play`, `stop` | — | `PlayClicked` / `StopPlayMode`; each a no-op when already so | | 1 |
| `undo`, `redo` | — | `UndoAuthoringEdit` / `RedoAuthoringEdit` | Cmd+Z; Cmd+Shift+Z, Ctrl+Y | 1 |
| `build` | — | `RebuildProject`; answers queued in M1, the outcome from M3 | Cmd+B | 1, 3 |
| `get_object` | `object` | transform (and Euler degrees), bounds, components with their fields, what can be added (reads only) | | 2 |
| `set_transform` | `object`, `position`?, `rotation`? (`{x,y,z,w}`) or `eulerDegrees`?, `scale`? | the inspector's path: one undo step, saved unless running | | 2 |
| `rename_object` | `object`, `name` | `CommitRename` | | 2 |
| `add_component`, `remove_component` | `object`, `type` | the inspector's Add / Remove, one undo step each | | 2 |
| `set_component_field` | `object`, `component`, `field`, `value` | `WriteComponent`, one undo step | | 2 |
| `set_editor_camera` | `focus`?, `yawDegrees`?, `pitchDegrees`?, `distance`? | the Scene camera, exactly: shots that can be taken again | | 2 |
| `set_sky_color` | `color`: "#RRGGBB" or "default" | the settings popup's row | | 2 |
| `list_projects` | — | Home's list: title and path each (reads only) | | 3 |
| `open_project` | `path` | Home's open, the current project left first; answers once its game is in, or why not | | 3 |
| `new_project` | — | Home's New Project; answers once it is built | | 3 |
| `go_home` | — | the Home button | | 3 |
| `trust_code`, `decline_code` | — | the trust question's two answers (D4) | | 3 |
| `ask_architect` | `prompt` | `/exec`: answers once the turn is over and, if it changed files, once the rebuilt game is in | | 3 |
| `delete_object` | `object`? (selected first) | `CommitDeletion`: one undo step, undo puts it back; refused for an object the game keeps | Delete, Backspace | later |
| `look_from_side` | `side`: top, bottom, front, back, right, left | `EditorCamera::LookTopView` and the rest: the Scene camera along an axis, focus and distance kept | | later |
| `set_scene_zoom` | `percentage` (> 0) | `EditorCamera::SetZoom`: 100 is the shot the project opened with, 200 twice as close; held to the wheel's range | | later |
| `focus_object` | `object` | `GameHost::FocusObject`: frames it as F does, the selection left as it is (Scene view) | | later |
| `focus_world_origin` | — | `GameHost::FocusWorldOrigin`: the focus to (0, 0, 0), angles and distance kept, centred as F centres (Scene view) | | later |
| `show_command_palette` | — | opens the palette, on Home and in a project | Cmd+K (Ctrl+K) | later |
| `show_home_settings` | — | opens Home's settings popup (Home only) | | later |
| `delete_project` | `path` | Home's delete card asks; only its Delete button moves the directory to the Trash (Home only) | | later |
| `list_theme_colors`, `set_theme_color` | `name` (enum), `color`: "#RRGGBB", "#RRGGBBAA" or "default" | the settings popup's colour rows; the list also says the appearance and the palette drawn now (reads only) | | later |
| `set_appearance` | `appearance`: dark, light, system | the popup's Appearance toggle | | later |
| `list_theme_strokes`, `set_theme_stroke` | `name` (enum), `width`: 0–8 pt or "default" | the popup's stroke rows | | later |
| `list_theme_radii`, `set_theme_radius` | `name` (enum), `radius`: 0–32 pt or "default" | the popup's radius rows | | later |
| `set_theme_corner_smoothing` | `smoothing`: 0–1 or "default" | the popup's CornerSmoothing row | | later |
| `list_theme_heights`, `set_theme_height` | `name` (enum), `height`: 8–96 pt or "default" | the popup's button-height rows | | later |
| `list_theme_spacings`, `set_theme_spacing` | `name` (enum), `spacing`: 0–16 pt or "default" | the popup's spacing rows; the list's `derived` gives WindowPadding() and CardPadding(n) as the popup shows them | | later |
| `reset_theme_colors`, `reset_theme` | — | the colours only; everything the popup sets, as its Reset all (theme.json removed) | | later |

"later": added after the plan was DONE, each the way the skill
(`.claude/skills/editor-commands/SKILL.md`) says. The theme commands run on
every screen — a colour is the editor's, not a project's — and keep what they
set in theme.json.

Not commands, on purpose: deleting a project outright (it goes to the Trash,
and that is the user's call: `delete_project` only puts up the card that asks), quitting. Export was here too (long, rare, and its own screen) until agent-tools.md M5 made it `export_project` and `cancel_export` (2026-10-23).

## Milestones

### M1 — The registry, the routes, the keys — DONE (build 303)

- `CommandRegistry` as designed above, with the argument check, the
  availability, the log line and the state sections. `CommandReply` already
  completes once and can be kept, so M3 adds no new shape.
- `AgentServer`: `GET /commands`, `POST /command`, `GET /state`, answered by
  the frame (`ProcessEvents`, with the events, in order); D1's lock rule in
  the pre-routing handler; `stopping` releases a waiting command as it does a
  screenshot. `SetCommandHandler` → `SetPromptHandler` (`AIService::Bind`).
- The editor: the key binding table in place of the reads in
  `ReadEditorShortcuts`, and the M1 rows of the catalogue registered in
  `EditorUIProjectSceneCommands.cpp`; `game` and `editor` state sections.
  `EditorCamera` gains the reads the state needs (yaw, pitch).
- `ghost-engine-source/command-debug.sh` (`command-debug.sh focus_selection`,
  `command-debug.sh select_object '{"object":"Teapot Body"}'`, `--list`,
  `--state`), `dev.py command` for Windows, and their line in
  `.claude/settings.json`'s allowlist.
- Docs in the same commit: AgentServer.h's route list, CLAUDE.md's "Verify
  without hands" (commands first, clicks for what has none) and its
  Conventions (a new action is a command), BUILD.md's agent server section,
  README's route list, ARCHITECTURE.md (where commands live, how to add one).

Verify: `/commands` lists the M1 commands with their schemas and shortcuts;
with nothing selected `focus_selection` answers `ok: false`; `select_object`
"Teapot Body" then `focus_selection` answer `ok: true`, and `get_state`'s
selection and camera agree (the gizmo's origin at the uncovered middle,
481 ≈ 482 pt as at b4b9379); `select_object` "Tea" answers no such object,
`{"objekt":..}` is a 400 naming the field, `focus_selecton` a 404 suggesting
`focus_selection`. F, W, E, R, Cmd+Z, Cmd+Shift+Z and Cmd+B sent as `/input`
keys do what they did (their log lines, each with `[Command]` and `key`). D1:
agent A's `/input` takes the lock and agent B's `/command play` gets 423 while
its `get_state` is served; with no lock, B's commands leave `IsLocked` false
(no `Lock taken` line).

Landed as: `CommandRegistry` and `CommandReply` (Runtime/Contexts/Services),
registered in `AppContext` before `AgentServer`, which registers `get_state`
itself; `GameHostCommands.{h,cpp}` (`list_objects`, the `game` state section,
and `DescribeGameObjects`, which `/objects` now answers from too), registered
from a new `GameHost::Bind`; `AgentServer`'s three routes through one
`FrameRequest` queued with the events (`AskFrame`, `AnswerFrameRequest`), and
`ProcessEvents` now drains the queue before applying it, so a command never
holds `/input` up; `EditorUIProjectSceneCommands.cpp` (`RegisterCommands`,
`BindKeys`, `ReadEditorShortcuts`, the `editor` state section, and the
destructor that takes them back out). Where it differs from the bullets above:

- **A command that only reads is not logged.** An agent waiting on a build
  polls `get_state`; a line per poll would bury the rest. Everything else is
  logged once, with where it came from.
- **A bare-letter binding does not fire while the chord key is held.** W, E and
  R used to switch the gizmo with Cmd held too; F already did not.
- **Errors name the unknown argument before a missing one**: `{"objekt":..}`
  says there is no `objekt` (it takes `object`), not that `object` is missing.
- `EditorCamera` gained `YawDegrees`/`PitchDegrees`, and `GameHost`
  `SceneViewCamera()` (`SceneCamera` is already a struct's name).

Verified (build 303, "a small wooden table" open by a click, the only
`/input` of the run): `/commands` lists 11 commands with their schemas and
keys (`build` Cmd+B, `focus_selection` F, `set_gizmo_mode` W, E, R, `undo`
Cmd+Z, `redo` Cmd+Shift+Z), every one but the reads "No project is open." on
Home. `focus_selection` with nothing selected: `ok: false`, "Nothing is
selected."; `select_object` "Tea": no object, with the 11 names; "Teapot Body"
then `focus_selection`: the gizmo's origin at 481 pt, the uncovered middle
482 pt, as at b4b9379; `focus_selecton`: 404 suggesting `focus_selection`;
`set_view` "top": 400 naming the enum. Keys through `/input`: F after a wheel
zoom-out brings the distance 4.31 → 2.27; E, R, W set rotate, scale, move in
`get_state`; Cmd+Z with nothing to undo says so; after typing 1 into Position
X, Cmd+Z, Cmd+Shift+Z, `undo` and `redo` move Teapot Body x 1 → 0 → 1 → 0 → 1
(`/objects`), each logged `[Command] … (key Cmd+Z)` or `(agent …)`, and it was
left at 0; Cmd+B logs the build. `play`, `play`, `stop`, `stop`: Running,
Already running, Stopped, Already stopped, with the button's own log lines.
`focus_selection` in the Game view says to `set_view scene` first. D1: with
agent-a holding the lock through `/input`, agent-b's `play` got 423 naming it
while its `get_state` and `/state` answered 200; agent-a's own command ran;
after agent-a's release agent-b's `set_view` ran, and no command ever logged
`Lock taken`. Not run: the player (it builds, and registers `get_state` and
`list_objects` the same way), and Windows (`dev.py command` was run on macOS
against this editor).

### M2 — Authoring and reading objects — DONE (build 306)

- `get_object`, `set_transform`, `rename_object`, `add_component`,
  `remove_component`, `set_component_field`, `set_editor_camera`,
  `set_sky_color`, each through the inspector's or the popup's own path, which
  first moves out of the drawing code where it is inline. The edit is one undo
  step, saved at once, and during a run the world's only — exactly what the
  same edit made by hand does.

Verify: `set_transform` moves Teapot Body to (0.5, 2, 0) and `/objects` says
so; scene.json on disk has it; `undo` puts it back and `/objects` and the file
agree. The same during Play: the world moves, the file does not, and Stop puts
it back. `add_component Rigidbody` shows in `get_object` and is undone by one
`undo`; a rename is undone by one `undo` and keeps the selection.
`set_editor_camera` twice with the same arguments gives two screenshots
`pixels-debug.py diff` calls identical.

Landed as: the eight commands in `EditorUIProjectSceneCommands.cpp`, and three
paths moved out of the drawing so the inspector and the commands share them:
`CommitComponentChange` (what `DrawComponentSections`' switch, choice, Add and
Remove now call too), `CommitTransformChange` (a transform set at once, one
step unless it moved nothing) and `SetSkyColor` (the settings popup's Default
calls it). `CommitRename` now says whether it renamed, and
`CloseOpenEditSessions` ends a field's edit before a command's lands.
`EditorCamera::Place` and `GameHost::PlaceSceneCamera` hold a placed camera to
the range a drag and the wheel keep it in. Beyond the bullets: `play` answers
which view it left showing, since Play turns to the Game view; and `get_object`
gives the rotation as Euler degrees beside the quaternion, with no "-0".

Verified (build 306, "a small wooden table", its scene.json copied first and
byte-for-byte equal to it again at the end, as JSON): `set_transform` Teapot
Body to (0.5, 2, 0): `/objects` and scene.json both say 0.5; `undo`: both 0.
During Play, Tabletop set to y 1.6: `/objects` 1.6, the file 1.5, the answer
says the run's world only; after `stop` `/objects` 1.5 and the history back
to its depth before Play (2 undo, 1 redo). `eulerDegrees` [0, 45, 0] gives
w 0.924, y 0.383; both rotation forms at once, or a two-number position, are
refused by name. `add_component` Rigidbody: on disk, and a second add refused
with the addable list; `undo` takes it off the file. `set_component_field`
color "#CC2222" and roughness 0.8 land; "high" for roughness is refused as
not a number, "shine" with the field list; two `undo`s give #2E6E8E and 0.3
back. `rename_object` Teapot Lid → Lid keeps the selection on Lid; to
"Tabletop" is refused; `undo` gives the name and the selection back.
`set_sky_color` "#3366AA" writes `environment.skyColor`, "blue" is refused,
"default" removes it from the file. `set_editor_camera` (focus (0, 1.5, 0),
yaw 30, pitch 25, distance 6), then another place, then the first again:
the two shots of the first differ in 0 pixels, the other in 746,653; pitch
120 and distance 0.01 are held to 88 and 1. By hand, the Inspector's Collider
shape button steps box → sphere as one step, and `undo` gives box back.

### M3 — Commands that take time, and projects — DONE (build 308)

- D2 in `/command` (202, ids, `GET /command?id=`); `build` answers with the
  outcome (seconds, cached or compiled, and on failure the first error line and
  the whole diagnostics); `ask_architect` with `/exec` as its alias;
  `list_projects`, `open_project`, `new_project`, `go_home`; `trust_code` and
  `decline_code`, each logged with the agent's name (D4).

Verify: `build` after a whitespace edit answers `ok: true` in the build's own
seconds; a broken `src/` file answers `ok: false` with the line
`[Build] … error:` shows, and the top bar says the same. `open_project` on
"a small wooden table"'s path answers once `/objects` lists its 11 objects;
`go_home` then `get_state` says home. `ask_architect` "make the teapot red"
answers after the reload, and `get_object` Teapot Body has the new colour.
A run longer than `timeoutSeconds` answers 202, and its id answers later.

Landed as: `answerWhenDone` and `GET /command` in AgentServer.cpp (a running
command kept by id, read once, at most 64 kept); in the editor
`PendingCommand`, `WaitForBuild`, `AnswerIfBuildIsOver` and
`UpdatePendingCommands`, which `EditorUI::Render` calls every frame on every
screen; `CollectProjectBuild` now counts the modules it takes and keeps how
the last went; `ProjectBuilder::LastDiagnostics` keeps the whole of a failed
build's output. `EnterOpenedProject` is Home's `EnterProject` for a command.
Where it differs from the bullets:

- **`/exec` is unchanged**, not routed through the registry: it still answers
  "queued" at once and works as before, and `ask_architect` calls the same
  `AIService::ExecuteAIPrompt` and waits. Both are one prompt to one place.
- **`ask_architect` refuses a chat command** ("/apikey …"): a prompt only.
- **A turn's build is counted from when the prompt is sent.** Counted from
  the end of the turn, the turn's own build — cached, because the Architect's
  `build` tool had built it — was sometimes in before the end was noticed,
  and the answer said "it changed no files" over a changed scene (seen once,
  build 307, fixed in 308).
- `open_project` and `new_project` leave the open project first (`GoHome`), so
  either works from Home or from the editor.

Verified (build 308; "a small wooden table" with its src/ and scene.json
copied first and equal again at the end; a "Commands test" project made for
the Architect): `list_projects` lists Home's 7 with their directories;
`open_project` on the table answers in 1.4 s, after its first build (0.38 s),
with 11 objects, which `/objects` agrees with; `go_home` leaves `get_state` on
home with no project; a path holding no project is refused; `build` on Home
says no project is open. A line added to Game.cpp outside the editor: `build`
answers that the code is waiting on trust; `trust_code` answers "Built in
0.41 s" with 11 objects. A line that does not compile, then `build` and
`trust_code`: "Build failed: src/Game.cpp:14:21: error: use of undeclared
identifier 'undefinedThing'", with the compiler's whole output in
`diagnostics`, the same first line `get_state` and the top bar show; Game.cpp
put back, `build` finds the kept module. `decline_code` leaves `declined`
true. `new_project` "Commands test" answers once its game is in (1 object).
`ask_architect` with a 5 s timeout answered 202 with id 1; `GET
/command?id=1` answered with the reply ("I added a grey floor … with a red
cube") once the game held 3 objects, and the id then 404s; a second prompt
during the turn is refused ("already writing"). On 308, "Make the cube blue"
answered after the reload, and `get_object` read #0000FF straight after.
`/exec` itself was not sent again: its handler only changed its name.

### M4 — The MCP server — DONE (build 309)

- `ghost-mcp.py` and `.mcp.json` as designed; BUILD.md and CLAUDE.md say how a
  session gets it.

Verify: a JSON-RPC session over the script's stdin (initialize, tools/list,
tools/call) lists one tool per command plus `screenshot`, runs
`focus_selection`, and returns a screenshot as image content; with the editor
closed it lists the three fixed tools and a call says how to start one; then a
fresh Claude Code session in the repository sees the tools (the user checks
this one: the session that writes the server cannot restart itself).

Landed as: `ghost-engine-source/ghost-mcp.py` and `.mcp.json` (`python3`, the
script by its path from the repository's root). Beyond the bullets:

- **A fourth fixed tool, `wait_for_command`**, for an id a call hands back: a
  tool call itself follows a 202 for up to 15 minutes (50 s requests), so this
  is only met by a turn longer than that.
- **The screenshot is scaled to window points** by default (`sips` on macOS,
  nearest pixel in pure Python elsewhere: 0.1 s and 1.1 s for 2560×1504), so a
  point in the image is a point `/input` takes; `size: "full"` gives pixels and
  `path` also saves the full PNG for `pixels-debug.py --file`. For the scale,
  `get_state` gained a `window` section (points, pixels, contentScale),
  registered by the registry itself, so a player has it too.
- `ok: false` comes back as an error result (`isError`), so a model reads the
  call as not having done what it asked; the editor's sentence says why.
  `readsOnly` commands carry MCP's `readOnlyHint`.
- Not added to `.claude/settings.json`'s allowlist: the tools include
  `trust_code` and `ask_architect`, which a person should see asked.

Verified (build 309), by a client script speaking JSON-RPC over the server's
stdin: with no editor, `initialize` answers protocol 2025-06-18 with
`tools.listChanged`, `tools/list` gives the four fixed tools, `list_commands`
and `focus_selection` answer how to start an editor, `ping` answers, an
unknown method is -32601. The editor started during the session: within the
5 s watch the server sent `notifications/tools/list_changed`, and `tools/list`
gave 30 tools (the 26 commands of M1–M3 and get_state's `window` read). Through
the tools: `open_project` the table (11 objects), `select_object`,
`focus_selection` (the camera numbers of M1), `screenshot` as a 1280×752
image with the 2560×1504 PNG saved, `size` full as 2560×1504, a two-number
position refused by name as an error result, `run_command get_object`, `build`
answering with the kept module, an unknown id refused, `go_home`. `claude mcp
get ghost-engine` in the repository says "Project config (shared via
.mcp.json), ✓ Connected". Not done: a session started fresh using the tools,
which is the user's to try.

### M5 — The palette — DONE (build 312)

- Cmd+K / Ctrl+K opens it over a dimmed window, as the settings popup is;
  everything behind it inert.

Verify: Cmd+K then "foc" leaves `focus_selection` highlighted; Enter runs it
(the log's `[Command] focus_selection (palette)`); with nothing selected it is
grey and says why; Escape closes it.

Landed as: `EditorUIProjectScenePalette.cpp` (`OpenCommandPalette`,
`CloseCommandPalette`, `PaletteEntries`, `DrawCommandPalette`), the
`show_command_palette` command with Cmd+K bound to it, `popup: "palette"` in
`get_state`, and two BendGUI calls, `FocusInput` (the filter takes the keys the
frame it appears) and `ClearInputFocus` (a field that stops being drawn while
it holds focus would otherwise keep every shortcut away for good). Beyond the
bullets:

- **A command whose one required argument is a choice gets an entry per
  choice** ("Set gizmo mode: rotate", "Set view: game"), each with the key bound
  to exactly those arguments; no list of bindings had to be kept for it.
- **Keys are followed while a popup is up** (`ReadEditorShortcuts(false)`),
  without running anything: the Cmd+K that closed the palette was otherwise a
  fresh press the next frame and opened it again.
- `focus_selection` with nothing selected is not grey: its availability cannot
  see the `object` it may be given, so it runs and answers "Nothing is
  selected." in the log. Undo with an empty history is the grey case verified.
- `set_editor_camera` is listed (every argument is optional) and does nothing
  without them; harmless, left in.

Verified (build 312, the table project): Cmd+K opens it (`popup: palette`),
"foc" leaves Focus selection with F beside it, Enter runs it from the palette
and the Scene camera's distance goes 14 → 2.27; with no filter, two Downs
highlight the third row, Escape closes it, and E then sets rotate, so the
filter let go of the keys; "undo" shows Undo grey with "Nothing to undo.", and
Enter on it keeps the palette open; a click outside closes it and keeps the
selection; a click on "Set gizmo mode: scale" runs it (`(palette)` in the log);
Cmd+K a second time closes it and E, R, W work after. The table's scene.json
was unchanged at the end.

Later the same day, at the user's word ("Komut listesi HomeScene'de de
gösterilsin, sol alta da bir button ekle"), the palette moved out of the
editor's scene into `CommandPalette` (Editor/Contexts/Editor/UI), owned by
`EditorUI`: Home draws it too (inert behind it), opens it with Cmd+K and with a
Commands button at its bottom left, and `show_command_palette` runs on Home.
On Home everything but New project is greyed with "No project is open."
Verified (build 315): the button and Cmd+K open it on Home, Escape and Cmd+K
close it, "new" leaves New project; in a project Cmd+K, "giz", two Downs and
Enter set scale (`(palette)`), with W, E, R shown beside the three entries, and
W works after.

## Acceptance

- An agent, with no screenshot to find a button and no key code, can open a
  project by its path, select an object by its name, frame it, put the Scene
  camera somewhere exact, move the object, undo, build and read the build's
  errors, play and stop — each answered with `ok`, a sentence and numbers.
- F, W, E, R, Cmd+Z, Cmd+Shift+Z, Ctrl+Y (Windows) and Cmd+B do what they did,
  through the registry.
- A command never takes the user's input away (D1 a). Superseded 2026-10-18 at
  the user's request: while any agent drives (`AgentServer::IsDriving`, a
  request in the last 1.5 s) the user's input, hover included, is refused;
  commands still never take the lock, so other agents are unaffected.
- CLAUDE.md tells the next session to use commands first, and to add a command
  with every new action.

## Out of scope

- New editor actions (creating, duplicating, deleting objects…): each arrives
  with its command.
- Handing the commands to the Architect as tools. The shapes already match —
  a name, a description and `inputSchema` are what its tools are made of — but
  what an AI turn may do to the user's editor, beyond the project's files, is
  a decision of its own.
- **A game's own commands** (D3). `IGame::ListCommands` and
  `IGame::RunCommand(name, argumentsJson, outResultJson)`, JSON as text across
  the module boundary; `GameHost` registering each as `game_<name>` when a game
  loads and dropping them when it goes (`Activate`, `Reload`, `Clear`);
  `SceneGame` with none; `GHOST_MODULE_ABI_VERSION` 39 → 40. A player would
  answer its game's commands too — the one way to drive a shipped game short of
  clicks — and Cities could offer a road between two points. The registry
  leaves room for it: `game_` is a prefix no editor command takes, and
  `Unregister` exists for a game that goes. **Landed 2026-10-30** with
  `sands-engine.md` E2 (branch `sands`), as described here except for the shape
  of `RunCommand`. It is `(name, argumentsJson, outMessage, outDataJson)`, so
  the answer's sentence and its data arrive apart, as a `CommandReply` takes
  them. Registration happens in `GameHost::LoadGame` and the drop in
  `GameHost::Clear`, which `Activate` and `Reload` both pass through. Module
  ABI 74 → 75.
- Key bindings the user can change.
- Authentication on the agent server: still loopback, still none.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-13 at the user's request ("bunu ve
> bu tarz yöntemleri, ileride AI agent'larının da kolayca kullanabilmesi için
> … güzelce, flexible, planla"), the day after F (frame the selection,
> b4b9379) could only be tested by finding a Hierarchy row in a screenshot and
> sending GLFW key 70. D1–D4 decided by the user the same day: D1, D2 and D4
> as recommended; D3 takes the MCP server and the palette, and leaves a game's
> own commands out (see "Out of scope"). M1 DONE (build 303), M2 DONE
> (build 306), M3 DONE (build 308), M4 DONE (build 309), M5 DONE (build 312),
> all on 2026-10-13. What is left is under "Out of scope".
> File:line references are snapshots of 2026-10-13 — grep the symbol.
