# Input layers: the editor's base, and the chat that stays the user's

**Status:** closed (2026-12-13): the chat layer went with the Architect (architect-agent.md D7); the editor uses BendGUI's base input source alone.

## Problem

- An agent that drives the editor (agent-tools.md, the lock and
  `AgentServer::IsDriving`) takes the whole window: the user's pointer, keys and
  wheel are parked or dropped everywhere, the chat card included — so the user
  cannot even press the Architect's Stop while an MCP agent works.
- The Architect plays the game (architect-agent.md M5) but cannot touch the
  editor: select, move, inspect, frame, or click a button of it.
- Nothing keeps agents out of the chat card: an agent's `/input` click can land
  on Send, its characters on the chat's field.

## Design

- **Two input sources in BendGUI** (`BendGUI::BeginInputSource`): the base
  source and the chat source, each with its own pointer, button edges and
  wheel; the frame is begun with the base one and the chat's is set beside it
  (`SetInputSourcePointer`). The chat card is drawn under the chat source,
  everything else under the base. A focused field remembers the source it was
  focused from, and `ProcessKey` / `ProcessChar` / `ProcessScroll` take the
  source an event came from: an event reaches a field only of its own source.
- **baseLayer** is everything but the chat card; **chatLayer** is the chat card.
  While an agent drives (today's rule, D3): the base source is the agent's
  pointer (it holds the lock) or parked (it only sent commands), and the
  user's keys reach neither the base fields nor the game; the chat source is
  always the user's real pointer, keys and wheel.
- **The chat is read-only for agents** (D1): an agent's events — `/input` and
  the Architect's — are base-source only, so no agent click lands on the chat
  card and no agent character reaches its field. Commands stay:
  `ask_architect`, `/exec`, `stop_architect`, `undo_architect_turn` and
  `get_state`'s chat are the agents' way to it.
- **The Architect drives the editor** (D2: commands and clicks):
  - `editor_commands` lists the editor's commands it may run, with their
    arguments and whether each can run now; `run_command` runs one. Never
    offered: `trust_code`, `decline_code`, `open_project`, `new_project`,
    `go_home`, `delete_project`, `export_project`, `cancel_export`,
    `ask_architect`, `stop_architect`, `undo_architect_turn`, `toggle_chat`,
    `show_home_settings` and the theme commands.
  - `look` gains `view: "window"`: the whole window as the user sees it, in
    window points, to find what to click.
  - `editor_click` (window points), `editor_keys` (names and chords),
    `editor_type` (text): played through the agent server's own queue and lock
    (`AgentServer::InjectInput`, holder "architect"), which exist in every
    build; released when its turn ends. So the Architect driving the editor
    is an agent driving it: the window glows, its pointer is drawn, another
    agent's input gets 423, and the user keeps the chat.

## Decisions

**D1 — Do agents keep writing to the chat by command?** *Decided: yes*
(`ask_architect`, `/exec` stay; read-only is the chat card's UI).
**D2 — How the Architect drives the editor.** *Decided: commands and clicks.*
**D3 — How long the base layer is held.** *Decided: today's rule* (the lock
until release or 120 s; commands alone, 1.5 s after the last request).

## Milestones

- **M1 — Two sources, chat stays the user's — DONE (build 686).** With a
  Debug test hook for the user's own hand: `/input` with `X-Ghost-As-User: 1`
  (a header — httplib's pre-routing runs before the body is read, which is how
  a first try in the body let the "user" take the lock) goes down the user's
  own key, char, wheel and cursor path. Verified against a slow stub: an agent
  holding the lock clicked the chat's field, typed and pressed Enter — the chat
  did not grow; the user, meanwhile, clicked the field, typed and pressed
  Enter — a turn began, the lock still the agent's; the agent's click on Stop
  left the turn running, the user's stopped it.
- *(as planned:)* BendGUI sources and focus by
  source; `EditorUI` feeds the chat source the user's input always and the
  base source as today; agent events base-only. Verify: an MCP agent holds the
  lock (`/input`) — the user's chat field still types and Send/Stop still click
  (by the chat source's pointer: driven through a test hook, since a script
  cannot press a real key); an agent click on the chat's Send does nothing and
  its characters never reach the chat field.
- **M2 — The Architect drives the editor — DONE (build 687).** The tools
  above; `IsOfferedCommand` in `ProjectTools` also withholds `list_projects`,
  `show_command_palette`, `show_color_picker` and `build` (the Architect's own
  tool knows what the turn may trust), and `run_command` is the one non-strict
  tool (its `args` is a free object). The window look is asked for at a
  frame's start and read at its end, before the overlay
  (`AgentServer::RequestWindowImage`), box-shrunk by `EncodeShrunkPng`, which
  the game look now shares. `InjectInput` takes the lock as `architect`, a
  name `/input` refuses (400), and `end-drive` releases it. Verified against
  a hand-driven stub (`drive_stub.py`): 30 commands offered, `trust_code`
  refused, `select_object` ran; the window look 1280 × 752 at 1 point a pixel;
  a click on the Hierarchy's Blue Cube row selected it; a click on Position Y,
  End, Backspace × 3, "2.5", Enter set y 2.5 in scene.json, and Command+Z put
  1 back; another agent's `/input` and `set_view` got 423 naming `architect`;
  the turn's end released the lock. With the chat shown, the Architect's
  click on the chat field, its typing, Enter and its click on Stop changed
  nothing (field empty, chat unchanged, turn running); the user's (test hook)
  click on Stop, meanwhile, stopped the turn before its next tool ran, the
  lock still the Architect's until then. A real turn, "Select the red ball and
  frame it.", ran `select_object` and `focus_selection` by `run_command` in
  three requests.

## Acceptance

- While any agent drives, the user types in the chat and presses Stop; no
  agent ever types into or clicks the chat card; the Architect selects, moves
  and clicks in the editor, and the user gets the editor back when its turn
  ends.

## Log

### Status until 2026-11-15

> **Status: DONE** (M1 build 686, M2 build 687) — written 2026-10-23 at the user's request ("editörün
> input alabilir kısımları için 2 layer tanımla; biri baseLayer diğeri
> chatLayer … agent editörü drive ederken sadece baseLayer lock edilsin, user
> chatLayer'ına hala input verebilsin. Ayrıca Architect sadece oyunu
> oynamasın, editörü de drive edebilsin. Son olarak chatLayer agent'lar için
> read-only olsun."). D1–D3 decided by the user the same day. Work happens in
> the `ai-chat` worktree. File:line references are snapshots — grep the symbol.

- 2026-12-09: the user's word made every input of the user's refused while an agent drives, the chat layer's included, but a double Escape that takes the app over (agent-input-blocking.md D1, D2).
- 2026-12-13: the Architect removed (architect-agent.md D7), and with it the chat, its layer (BendGUI's `SecondInputSource`) and the Architect's hands on the editor (`AgentServer::InjectInput`, `RequestWindowImage`).
