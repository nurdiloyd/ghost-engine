---
name: editor-commands
description: Add, change or verify a Ghost Engine editor command — the named actions in CommandRegistry that the editor's keys, its Cmd+K palette, the agent server (/command) and the ghost-engine MCP tools all run. Use whenever an editor button, key shortcut, popup action or any other user-facing editor action is added or changed (it must be a command first, CLAUDE.md "Conventions"), when a command's arguments, availability or answer change, or when a command misbehaves.
---

# Editor commands

Every editor action is a **command** (`.claude/plans/editor-commands.md`, DONE): a
name, a description, its arguments as a JSON Schema, why it cannot run now, and
its keys. It is registered once, in `CommandRegistry` (runtime), and every front
end reaches it with no code of its own:

| Front end | How it reaches the command | Code per command? |
|---|---|---|
| Keys | a line in `EditorUIProjectScene::BindKeys` | one line |
| Cmd+K palette | automatic, if it needs no argument or one that is a choice | none |
| Agent server | `POST /command`, `GET /commands`, `GET /state` | none |
| MCP (`ghost-mcp.py`) | automatic: a session's tools follow the editor's list | none |
| Button | calls the **same method** the command's handler calls | — |

So a new action done this way is reachable by the user, by every agent and by
every Claude Code session at once. Done any other way — a key read straight from
`Input`, a button whose work is inline in drawing code — it is reachable by a
hand only, and the next agent has to hunt for it in a screenshot.

## Where things live

Grep the symbols; line numbers drift.

- `src/Runtime/Contexts/Services/CommandRegistry.{h,cpp}` — `CommandSpec`,
  `CommandReply`, `Register`, `Execute` (checks arguments against the schema,
  asks availability, logs), state sections, and `get_state` itself.
- `src/Editor/Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectSceneCommands.cpp`
  — `EditorUIProjectScene::RegisterCommands` (every editor command), `BindKeys`,
  `ReadEditorShortcuts`, the `editor` state section, and the waiting machinery
  (`WaitForBuild`, `AnswerIfBuildIsOver`, `UpdatePendingCommands`). Helpers at
  the top: `Schema`, `Property`, `GameListsObject`, `FailNoSuchObject`,
  `ReadVector`, `TransformJson`, `ComponentJson`.
- `src/Runtime/Contexts/Game/GameHostCommands.{h,cpp}` — what any game host
  answers (`list_objects`, the `game` state section); a player has these too.
- `src/Editor/Contexts/Editor/UI/CommandPalette.{h,cpp}` — the palette, owned by
  `EditorUI` and drawn on Home and in a project; it reads the registry, so it
  rarely needs touching. Cmd+K and a click on the status dot in the window's
  bottom-left corner open it.
- `src/Runtime/Contexts/Services/AgentServer.{h,cpp}` — the routes.
- `ghost-engine-source/ghost-mcp.py`, `command-debug.sh`, `dev.py command`.

## Adding a command

1. **Owner.** An editor action → `RegisterCommands`, through its `add` lambda
   (it records the name for the destructor and defaults availability to
   `ProjectUnavailability()`). Something every application with a game host
   should answer, a player included → `RegisterGameHostCommands`. Owned by the
   registry itself → `CommandRegistry::Bind`. A runtime service's own, which a
   player has as well → the service registers it in its `Bind` and unregisters
   it in its `Shutdown` (`RayTracingService::RegisterCommands`). A game's own →
   the game's module, through `IGame::ListCommands`/`RunCommand` (JSON as text);
   `GameHost` registers each as `game_<name>`, category `game`, once the game
   has loaded and drops them before it goes (`RegisterGameCommands` in
   `GameHostCommands.cpp`), so its name has no `game_` of its own.

2. **Spec.**
   - `name`: `^[a-z][a-z0-9_]{0,63}$`, verb first (`set_view`, `focus_selection`).
     It is an MCP tool name and an API: it never changes once it has shipped.
     `game_` is reserved for a game's own commands.
   - `description`: what it does in the user's words, which button or key does
     the same ("as the Inspector's Add Component does"), what it answers, and
     when it does nothing. It is what a model reads to choose the tool.
   - `category`: selection, camera, run, history, authoring, build, project,
     architect, editor, state.
   - `inputSchema`: `Schema({{"object", Property("string", "...")}}, {"object"})`.
     The registry refuses a missing required argument, a wrong JSON type, a value
     outside an `enum` or a number past the property's `minimum` or `maximum`,
     and any argument the schema does not name, before the
     handler runs — so the handler reads its arguments without checking them. A
     choice is an `enum`: the palette then lists one entry per choice. A value
     whose type depends on something (a component field) has no `type`, and the
     handler checks it.
   - `readsOnly = true` for a command that changes nothing: it is served while
     another agent holds the lock, is not logged, gets MCP's `readOnlyHint`, and
     is left out of the palette.

3. **Handler.** Call the method the button or key calls; never a second copy of
   its work. When that work is still inline in drawing code, move it into a
   method first and have the drawing code call it (as `CommitComponentChange`,
   `CommitTransformChange` and `SetSkyColor` were in M2). Then answer:
   - `reply.Succeed("A sentence.", {{"key", numbers}})` — data an agent can
     check with numbers: the transform that landed, the undo depth, the count.
   - `reply.Fail("Why not.", data)` when the editor cannot do it now or the
     game refused. That is an answer (HTTP 200, `ok: false`), not an error.
   - A name the game does not list: `FailNoSuchObject(reply, name, names)`.

4. **Availability.** Return why it cannot run now, or "". It cannot see the
   arguments, so state that depends on them is the handler's to refuse. It is
   what the palette greys out and `/commands` reports; keep it cheap — it runs
   for every listing.

5. **Edits are steps.** An edit of the scene goes through the inspector's path:
   `CloseOpenEditSessions()` first, then `CommitTransformChange`,
   `CommitComponentChange` or `CommitRename`. That makes it one undo step, saves
   it at once, and — during a run — the world's only, put back by Stop.

6. **Taking time.** Never block the frame. Keep the reply and answer it later:
   `WaitForBuild(reply, "purpose")` for anything that ends in a build, or a
   `PendingCommand` stage checked in `UpdatePendingCommands`. The agent server
   waits up to `timeoutSeconds`, then answers 202 with an id; MCP follows it.
   Count what you wait for from when the command started, not from when you
   notice it ended (M3's "it changed no files" race).

7. **Key.** One `bind(...)` line in `BindKeys`. Bare letters do not fire while
   the chord key is held; chords use `needsChordKey` (Cmd on macOS, Ctrl on
   Windows) and a `Shift` rule. The label shows in `/commands`, the palette and
   the MCP description. A binding to a name nobody registered stops a Debug
   boot.

8. **Button.** Its click calls the same method as the handler.

Adding a command changes no ABI: the registry is the editor's and the runtime's
own. Changing `IGame` to give a command something to call does — bump
`GHOST_MODULE_ABI_VERSION` (CLAUDE.md).

## Changing a command

Agents, scripts and MCP sessions depend on a command by its name and its answer.

- Do not rename a command or an argument, and do not remove one.
- A new argument is optional, so old callers keep working.
- Keep the `data` keys an answer already has; add, do not rename.
- A change to what it does is a change to its description too.

## Verifying

Build and run (`./ghost-engine-source/export-debug.sh`,
`./ghost-engine-source/run-debug.sh`), open a project by command, then check
with numbers, not a look:

```bash
./ghost-engine-source/command-debug.sh --list                       # it is listed, with its keys and availability
./ghost-engine-source/command-debug.sh list_projects
./ghost-engine-source/command-debug.sh open_project '{"path":"<directory>"}'
./ghost-engine-source/command-debug.sh <name> '<args>'              # exit 0 ok, 2 ok:false, 1 refused
./ghost-engine-source/command-debug.sh --state
```

In a Claude Code session the `ghost-engine` MCP tools do the same (the new
command appears as a tool once the editor runs it; `list_commands` if not).

- **The effect, in numbers:** `get_state`, `list_objects`, `get_object`, and
  the project's files on disk for an edit (`scene.json`).
- **Its refusals:** a bad argument (400 naming it), the unavailable case
  (`ok: false` with the reason), a name the game does not list.
- **An edit:** `undo` takes it back in `/objects` and on disk; during `play` the
  file does not change and `stop` restores it. (`play` switches to the Game
  view; `set_view scene` before a Scene-view check.)
- **Its key:** sent through `/input` (chord key down, letter down/up with
  `/objects` frames between, chord up; key release is action 0), and the log's
  `[Command] <name> (key …)` line — `read_log {"sinceLine": …, "contains":
  "[Command]"}` from the `log.lastLine` `get_state` gave before the key.
- **The palette:** `show_command_palette`, then the entry is listed (or greyed
  with its reason).
- Copy a test project's `scene.json` (and `src/` when touching code) before, and
  check it is equal at the end. Open projects by command, not by Home's rows.

## Docs

A command describes itself, so most need no doc change. Update CLAUDE.md,
BUILD.md and README.md only when a route, a script or the convention changes;
SCENES.md when a key or a visible part of the editor does. A command that changes
how a whole area works gets its own plan in `.claude/plans/`.
