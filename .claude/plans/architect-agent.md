# The Architect as an agent

**Status:** closed (2026-12-13): the Architect was removed from the editor at the user's word (D7); an agent outside it, through the MCP tools, builds the game.

## Problem

The Architect (`AIService`, `ProjectTools`) edits a project's files in a tool
loop and builds them. It cannot see or try what it made, and the user cannot
see what it is doing:

0. **Nowhere to talk to it.** The chat column is parked
   (`EditorUIProjectScene::isChatPanelVisible = false`, "Flip this back on to
   restore it"): the viewport takes the window and the side panel holds the
   Hierarchy and Inspector. A user can reach the Architect only through
   `ask_architect` (the palette needs no argument, so not there either) or
   `/exec`. Whatever this plan shows of a turn needs a place first (D6).

1. **Blind.** Its tools are list/read/write/edit/delete and `build`. It never
   sees the Game view, never presses Play, never reads `/objects` or the log —
   everything an external agent now does with the MCP tools. A ball that
   falls through the floor or a camera that frames nothing is reported done.
2. **Silent and unstoppable.** No streaming (`curl -s`, the whole response at
   once, `--max-time 600`); the chat shows "* Thinking..." for a turn of up to
   40 requests (`kRequestLimit`); there is no Stop, by button or command.
3. **Fragile.** One 429, 529, 5xx or network error ends the turn
   (`AskArchitect` → `break`), and the files it already wrote are built and
   loaded half done (`pendingBuilds`). `stop_reason` is never read: a
   `max_tokens` cut mid-`tool_use` runs a truncated call, a `refusal` reads as
   an empty answer.
4. **Behind the API.** `claude-opus-4-8` with no `thinking` (so none: 4.8 runs
   without it unless asked), `anthropic-version: 2023-06-01`, `max_tokens`
   16000. The project state (file list, the whole `scene.json`) is in `system`
   (`AIService.cpp`, after `kArchitectSystemPrompt`), so the prefix changes
   with every edit and no turn's first request hits the cache.
5. **Leaks the key.** `ExecuteAIPrompt` pushes the user's text into the chat
   and saves it before it checks for `/apikey`, so a key typed there is
   written to `project_log.txt` and shown in the chat.
6. **No way back.** A turn rewrites files; nothing takes a turn back.

## Goal

A turn the user can watch and stop, that survives a hiccup in the API, on
Claude Opus 5.5, in which the Architect builds, looks at the result, plays a
few steps and reads the log before it says it is done — and that the user can
undo in one click. The same turn through `ask_architect` for agents.

Not a goal: NPC AI or Claude calls from a running game (a plan of its own if
wanted); a new UI for the chat beyond what the turn's steps need.

## Design

### The request (M1)

- `model: "claude-opus-5-5"`, `anthropic-version: 2026-10-21` (nothing in the
  request sends `temperature`/`top_p`/`top_k`, the version's one breaking
  change for this code), `max_tokens: 64000` (thinking counts toward it),
  `thinking: {"type": "adaptive", "display": "updates"}` (beta
  `thinking-display-updates-2026-08-18`: the short notes it writes between
  tool calls come back as text the chat can show, its reasoning stays hidden),
  `output_config.effort` per D1.
- **Refusals.** `stop_reason: "refusal"` is handled before `content` is read,
  and `fallbacks: "default"` (beta `server-side-fallback-2026-07-01`) is sent,
  so a classifier false positive retries on the model Anthropic names instead
  of ending the turn. (Recommended by the API docs for every Opus 5.5 caller;
  say if it should go.)
- **Other stop reasons.** `max_tokens` with a `tool_use` in the last block:
  the call is not run; the turn goes on with a note asking it to split the
  write. `pause_turn`: sent back as it is. Anything else unknown ends the turn
  with what it said.
- **Retries.** 429, 500, 502, 503, 504, 529 and curl's network failures are
  retried with backoff (1, 2, 4, 8, 16 s, `retry-after` when given), five
  times; 400/401/403/404 are not. The chat line says it is retrying.
- **Streaming.** `"stream": true`, curl `-N` through `Process::RunStreaming`,
  which already hands lines over as they come and kills curl when told to
  stop. The SSE events (`content_block_start/delta/stop`, `message_delta`'s
  `stop_reason`, `error`) are put back together into the same `content` array
  the loop uses now, thinking blocks and their signatures untouched.
- **Cache.** `system` is `kArchitectSystemPrompt` alone and `tools` never
  change within a turn, so both are one stable prefix. The project as it
  stands (PROJECT FILES, CURRENT SCENE, PROJECT ASSETS) moves to the turn's own
  user message, ahead of what the user typed. History stays append-only within
  the turn (preserved thinking: the API refuses a replayed thinking block whose
  prefix changed, on accounts made after 2026-08-31). The log gets each
  request's `cache_read_input_tokens` and `output_tokens`.
- **The key.** `/apikey` is checked before anything is pushed or saved; the
  chat shows "API key saved." and never the key. Old project logs are not
  rewritten (none of the current ones holds a key; checked 2026-10-23).

### What the user sees, and Stop (M2)

- A place to talk to it, per D6.
- The chat's "* Thinking..." becomes the turn's live steps, one line each, as
  they happen: the progress notes (`display: "updates"`), "Edited scene.json",
  "Wrote src/behaviours/Spinner.cpp", "Built (0.4 s)" / "Build failed: …",
  "Looked at the Game view", "Played 120 steps", "Retrying (529)…". The
  answer streams in under them. Kept with the reply in the chat (one line per
  step, collapsed to a count once the turn is over).
- **Stop**: the send button turns into Stop while a turn runs; it and
  `stop_architect` end the turn at once (curl killed, no tool started after),
  keep what was written, build it, and say "Stopped after N steps."
- `get_state`'s `editor.architect` gains `steps` (the turn's lines so far) and
  `requests`; `ask_architect` answers with the steps as well as the reply.

### Eyes (M4)

The tools run on the reply worker; anything that touches the editor is sent to
the main thread through a queue `AIService::ProcessRequests` drains each frame
(as `pendingBuilds` is), and the worker waits for the answer. It works in a
Release editor: none of it goes through the agent server.

- `build` (existing) becomes **build and load**: the editor's own build
  (`ProjectBuilder::Request` + reload, as Cmd+B), so the game the next tools
  look at is the one just written. Code the turn edits stays trusted mid-turn
  when it was trusted when the turn began (`ProjectService::TrustCode` after
  each write, as the turn's end does now).
- `look` — a screenshot of the Game view (or the Scene view, `view` argument),
  cropped to the viewport and scaled to at most 1280 wide, as an image
  `tool_result`. (Opus 5.5 reads screenshots well at any effort; about 1 300
  input tokens each, so even 40 in a turn fit easily.)
- `play`, `stop`, `step` (`count` 1–600, held: the same steps give the same
  numbers, agent-tools.md M2) — the editor commands, so a run is the editor's
  undoable one and Stop puts the world back.
- `objects` (list_objects), `object` (get_object), `read_log` (since the turn
  began, filtered) — the editor commands, answered as JSON.
- Keys and clicks: under "Hands" (D3 b).
- The prompt's work loop becomes: read, change, **build, look, play a few
  steps and check the numbers**, fix, then answer. The worked examples stay
  (they are what the Architect copies most reliably, memory "UI objects
  plan"), but the rules that stood in for looking ("No camera" warnings, the
  framing arithmetic) are checked against a variant scene, not cut blind.
- Never offered: `trust_code`, `open_project`, `new_project`, `delete_*`,
  `ask_architect`, the theme commands, `export_project`.

### Memory: the whole transcript (M3, D2 b)

- Each project keeps the Architect's conversation as the API saw it:
  `<project>/.architect/transcript.jsonl`, one message a line, each assistant
  message's `content` exactly as it came back (thinking blocks, signatures,
  tool_use, compaction blocks), each user message as sent (the turn's
  project state and prompt, tool results, screenshots). Hidden: not exported,
  not listed to the Architect, not shown in the chat (the chat keeps its own
  `project_log.txt` for the user).
- A turn sends the whole transcript and appends to it: append-only, so the
  cached prefix holds from one turn to the next and replayed thinking blocks
  stay valid (preserved thinking). Its first line is a header: the model, a
  hash of `kArchitectSystemPrompt` and of the tool definitions. An editor whose
  prompt, tools or model differ starts a new session (the old file renamed
  `transcript-<date>.jsonl`), opened with the chat so far as text, so an
  engine update never sends a prefix the API would refuse.
- Growth: server-side compaction (the `compaction` parameter, beta
  `compact-2026-09-04`, which keeps the retained turns' thinking valid), its
  `compaction` blocks kept in `content` as they came; threshold 150K tokens.
  Screenshots count about 1 300 tokens each, so a long session compacts
  rather than fails.
- A turn that ends early is made whole before it is kept: a stream cut off
  mid-message is not appended; a `tool_use` with no result (Stop) gets a
  `tool_result` "Stopped by the user." so the next turn starts from a valid
  history. Undo and the rollback (D5 b) cut the transcript back to before
  the turn — cutting the end keeps every earlier block valid.
- The file is the API's, never edited by hand; one that does not read back
  (a line that is not JSON) starts a new session, the old one kept beside it.

### Hands: keys and clicks (M5, D3 b)

- `press_keys` (names and chords, `holdFrames`) and `click` (0–1 across and
  down the Game view) as the MCP tools have them, sent through the editor's
  own input path — `Input::RecordKey` and the pointer the editor publishes —
  not the agent server, so a Release editor has them.
- While the Architect plays (from its first key or click to the turn's end
  or Stop), the game takes input from it alone: the user's keys, clicks and
  hover over the viewport are dropped, as an agent's lock does, and the
  window glows as it does for a writing chat. The chat card, Stop and the top
  bar stay the user's: Stop always works.
- A key the game ignored (no run, the Scene view, held) is said in the tool's
  result, as the MCP tools say it.

### Undo a turn (M6, D4 a and D5 b)

- Before its first write, a turn copies `scene.json` and `src/` (only files,
  no `build/`) to `<project>/.architect/turn-<n>/` (hidden: never exported,
  never listed to the Architect). "Undo this turn" under the reply (and
  `undo_architect_turn`) puts them back — files the turn added go, files it
  deleted return — trusts the restored tree as it was trusted before, and
  rebuilds. Only the latest turn, and only while no later edit of the user's
  touched those files (the editor's undo stack has the hand edits; a turn's
  undo after a hand edit asks first). Older checkpoints are pruned to the last
  five. Undo also cuts the turn off the transcript, and the chat keeps the
  turn with a line saying it was undone.
- D5 b: a turn the API ends — retries spent, or a refusal no fallback took —
  is rolled back the same way at once, and the chat says what was asked, why
  it stopped, and that nothing of it was kept. Stop is not a failure: what a
  stopped turn wrote is kept, and Undo is one click.

## Decisions

**D1 — Effort.** Opus 5.5's API default is `medium`, and at `medium` it
matched or beat Opus 5 at `high` on multistep coding in Anthropic's testing.
(a) *`medium`, fixed* (recommended): measured to be enough, and the cheapest.
(b) `high`: deeper, slower, about twice the tokens.
(c) A setting in Home's settings popup (low / medium / high), `medium` first.
*Decided 2026-10-23: (a), `medium`, fixed.*

**D2 — What a turn remembers of earlier turns.**
(a) *The chat as text, plus one line per earlier turn of what it changed*
(recommended): "Turn 3 edited scene.json, wrote src/behaviours/Spinner.cpp,
built". Cheap, append-only, nothing to break preserved thinking, and the
project state is given fresh every turn anyway.
(b) The full transcript of every turn (its tool calls, results and thinking)
kept on disk and replayed: the Architect remembers how it got there, at the
cost of a context that grows with every turn and must be compacted, and a file
that must never be edited by hand.
*Decided 2026-10-23: (b), the full transcript (over the chat and a line per
turn). Designed under "Memory" below.*

**D3 — Can the Architect play the game with keys and clicks?**
(a) *Not in this plan* (recommended): it builds, looks, steps and reads
numbers, which checks physics, cameras, layout and a behaviour's state; input
needs the agent lock's equivalent for the user's mouse during its turn.
(b) Yes: `press_keys` and `click` as the MCP tools have them, the user's input
to the game refused while it plays.
*Decided 2026-10-23: (b), it plays with keys and clicks. Designed under
"Hands" below.*

**D4 — Undo a turn.**
(a) *Yes, the latest turn, as designed* (recommended).
(b) Not now: git or the user's own copies.
*Decided 2026-10-23: (a).*

**D5 — A turn the API ends early (after the retries).**
(a) *Keep what it wrote, build it, and say exactly what was left undone*
(recommended), with Undo (D4) one click away.
(b) Roll back to the turn's checkpoint at once (needs D4 a).
*Decided 2026-10-23: (b), a turn the API ends is rolled back.*

**D6 — Where the user talks to it.**
(a) *A chat card in the side panel* (recommended): a third card under the
Inspector, or a tab beside it, holding the conversation, the turn's live
steps and the prompt field, shown and hidden by a top-bar button and a key
(`toggle_chat`, Cmd+L); the viewport stays the whole window, as the parked
column's comment wants.
(b) The old chat column back (`isChatPanelVisible = true`): the code is
there, but it takes a column from the viewport and predates the side panel.
(c) No chat: the Architect is a command (`ask_architect`, the palette with a
text argument) and an MCP tool only.
*Decided 2026-10-23: (a), a chat card in the side panel.* *Changed 2026-10-24 at the user's request: a popup centred over everything, not modal (`EditorUIProjectScene::PlaceChatPopup`, layer `editor.chat`).*

**D7 — The Architect goes.** The user, 2026-12-13: "Architect'i oyundan
kaldırsak?", then "güzel, kaldıralım. ama dış bir agent'ın bağlanabilmesini
bozmayalım." The editor carries no AI of its own: AIService and ProjectTools,
the chat popup and its keys, the API key scene, the map's Architect node, the
commands `ask_architect`, `stop_architect`, `undo_architect_turn` and
`toggle_chat`, the tab's Architect marks, and the agent server's `/exec`,
`InjectInput` and window picture are gone, and BendGUI's second input source
is no longer used. An agent outside the editor (a Claude Code session through
`ghost-mcp.py`) keeps every route and command it had: `/command`, `/commands`,
`/state`, `/screenshot`, `/objects`, `/input`, `/release`, the lock and the
user's double Escape. A project's `project_log.txt` and `.architect/` stay on
disk, unread.

## Milestones

One commit each, verified, reported before the next. Real Claude calls cost a
few cents each; the verification budget is asked for before M1's first.

### M1 — The request: model, streaming, retries, refusals, cache, the key — DONE (build 678)

Built as designed. The stub for the checks is `GHOST_ARCHITECT_URL` (Debug
builds only), read by `MessagesUrl`. A cut-off tool call is told by its input:
a `tool_use` whose JSON does not parse at `content_block_stop` is not run.

Verified offline against a local stub (a scripted Messages API): two 529s
retried after the 1 s their retry-after asked; `list_files` ran; a
`write_file` cut off by `max_tokens` was not run (no file appeared) and its
result said why; an `overloaded_error` event mid-stream was retried; the turn
ended on "Nothing to change: done." The bodies the stub kept: version
2026-10-21, both betas, `claude-opus-5-5`, 64000, adaptive thinking with
`display: "updates"`, effort `medium`, `fallbacks: "default"`; `system` the
prompt alone with its own cache marker, byte-identical in all six requests,
as were the tools; the turn's message the project state, then what was typed;
the thinking block sent back with its signature. `/apikey sk-test-…` through
`/exec`: the chat says "API key saved.", and neither `project_log.txt` nor
the engine log holds the key.

Then two real turns on the test project: "add a small yellow sphere … no
physics" → `edit_file`, `build`, answered, the sphere at (2, 3, 0) with a
MeshRenderer alone; its second request read 18 134 tokens from the cache.
"Make the Sun Ball twice as big" → half-extent 0.6; that turn's FIRST request
read 15 083 tokens from the cache (the system prompt, the tools and the chat),
which no turn's first request did before.

- `AIService.cpp`: `AskArchitect` → a streaming request (`RunStreaming`, an SSE
  reader building `content`), the retry loop, `stop_reason` handling,
  fallbacks, the request fields above; `ExecuteAIPrompt`'s `/apikey` check
  first; the project state moved into the turn's user message;
  `ValidateApiKey` on the new version. Still a fresh conversation per turn
  (M3 makes it a session).
- Verify: a turn that adds a cube builds and lands as before; the log shows
  `cache_read_input_tokens` above 9 000 on the turn's second request; a stub
  answering 529 twice (a `GHOST_ARCHITECT_URL` override, Debug only) is
  retried and the turn finishes; a stubbed `max_tokens` mid-`tool_use` is
  not run; `/apikey sk-test` never reaches `project_log.txt` (grep).

### M2 — The chat card, live steps and Stop — DONE (build 680)

Built as designed, with one choice of place: the card stands left of the side
panel, as tall as it, rather than inside it, so the Hierarchy and the
Inspector keep their room. Steps are the notes the model writes between tool
calls (display "updates"), each tool call in a few words ("Read scene.json",
"Built", "Build failed: …"), the editor's own build check and every retry. A
finished turn's steps fold into "Worked through N steps" above its answer
until the next turn begins; they are not saved.

Verified against a slow stub (each event a beat apart): `get_state` polled
during a turn showed the steps grow 0, 2, 4 ("Looking at the files first.",
"Listed the files", "Reading the scene.", "Read scene.json") and the answer
stream in from 10 to 115 characters; `ask_architect` answered with the reply
and the four steps. `stop_architect` mid-answer ended the turn in 0.2 s, with
no curl left (`pgrep`), the reply the answer so far and "Stopped after 0
steps."; with nothing running it says "The Architect is not writing." By hand
through `/input`: Cmd+L showed the card (`toggle_chat (key Cmd+L)`), a click on
its field, "hello there" typed and Enter started a turn, and a click on Stop
ended it ("Stop asked for."). Screenshots: user lines in bubbles on the right,
answers on the left, steps grey, "Working" in the title, Stop in place of
Send; a long line wraps inside the card.

- The chat as a card of the side panel (D6 a): `toggle_chat` with a top-bar
  button and Cmd+L, the conversation, the prompt field and send; the live
  steps and the answer streaming in; Stop in place of send while a turn runs,
  and `stop_architect`; `editor.architect.steps` in `get_state`;
  `ask_architect` answers with the steps.
- Verify: the card shows and hides by key and command; a turn sent from its
  field and one from `ask_architect` show the same steps; `stop_architect`
  mid-turn → "Stopped", no curl left (`pgrep`), what was written is built.

### M3 — Memory: the transcript — DONE (build 681)

Built as designed, with threshold compaction (beta `compact-2026-01-12`,
`compact_20260112` at 150 000 input tokens) rather than on-demand: it needs no
loop of ours, the response is appended as usual and the API drops what came
before the `compaction` block; nothing is re-inserted after it, so no thinking
block is sent back out of its conversation. Streamed, the block arrives whole
in one `compaction_delta` (`content`). Every message is appended to the file
as it is added, so a turn cut short leaves the session as far as it got.

Verified against a stub: three turns made a header and six messages, each
request began with the one before's messages byte for byte, a `compaction`
block from turn two was sent back in turn three ("compacted 151000 tokens
into 120" in the log), the request carried the beta and
`context_management`; a header with another prompt hash started a new
session opened with the chat as text and kept the old file, turn one's lines
unchanged in it; a line that does not read did the same ("line 10 of the
transcript does not read"). Then two real turns on a new project: "Add a red
cube named Crate … no physics" and "Make it twice as big" — the second knew
which cube, its thinking blocks from turn one were sent back and accepted,
and its first request read 16 334 tokens from the cache: the system prompt
and tools (15 725) and the whole of turn one.

- `.architect/transcript.jsonl` written and read by `AIService`; the header
  and the new session on a changed prompt, tools or model; compaction; making
  a cut-short turn whole.
- Verify: turn 1 "add a red cube", turn 2 "make it twice as big" → the second
  needs no read of scene.json to know which cube (its first request's
  `cache_read_input_tokens` covers turn 1); the file's lines are valid JSON
  and turn 1's lines are byte-identical after turn 2; a changed prompt hash
  starts a new session with the old file kept; a forced compaction
  (threshold set low in Debug) leaves a session that goes on working.

### M4 — Eyes — DONE (build 682)

Built as designed, with what the code showed: the look is read from the game's
own render target after its last Present (`GameRenderTarget::ReadPresented`,
`GameHost::CaptureGameImage`), so it holds the game as drawn — world-space UI
included — and none of the editor's cards over the viewport; box-filtered down
to at most 1280 across. `play` is held from its first step (pause, then play),
so what the Architect measures is repeatable. stb keeps one flip flag for the
process, which /screenshot turns on: the capture turns it off before writing.
A run the Architect leaves going is stopped at the end of its turn. The tool
set changed, so the transcript's tools hash did: sessions start anew once.

Verified against a stub calling every tool on the falling-box project: build
loaded ("Build succeeded, and the editor loaded it."), look game a PNG of
1264×711 (the 16:9 Game view, the Start button in it and no editor card),
play "Running, held", step 60 → 1.0 s of game time, objects and object Box
(y 1.99 after the fall), read_log the turn's four `(architect)` command lines,
stop, look scene 1280×752 with the grid. Real turns on a new project: "a red
ball that drops from a height of 4 onto a green platform and bounces" → wrote,
built, played, stepped 50 and 25, read the objects twice, looked, stopped, and
answered with what it measured ("hit the platform in a little under a second,
then bounced back up past a height of 2"); "add a blue cube at x 200" → built,
read the cube, and said it is far outside the camera's view — reasoned from
the numbers rather than by looking. Not run: a Release editor (nothing of the
path is Debug-only, but it was not tried).

- `ProjectTools`: `look`, `play`, `stop`, `step`, `objects`, `object`,
  `read_log`, and `build` that loads; the main-thread queue in `AIService`
  (`ProcessRequests`); a screenshot cropped to `GameHost::LastViewport` from
  `AgentServer::CaptureScreenshot`'s reader, where Release has it.
- The prompt's work loop and the tool descriptions; the rules that stood in
  for looking re-checked with two variant prompts.
- Verify: "make a ball that bounces on a platform" → build, look, step and
  objects calls in the log, and the answer quotes a height it read; "put the
  cube at x 200" → it looks, sees nothing, and moves the camera or says so; a
  Release editor runs the same turn.

### M5 — Hands — DONE (build 683)

Built with the input split in two rather than through the agent lock, which
hands the whole window's pointer to its holder and would have taken Stop from
the developer: while the Architect plays, `EditorUI::Render` publishes its
pointer to the game (`Input::PublishMouseState`) and BendGUI still gets the
developer's, and the developer's keys reach BendGUI but not `Input`; its own
keys go to `Input::RecordKey` alone, so they never type into a focused field,
and the text-focus gate does not shut the game off from them. Its events are
played frame by frame by `ServeEditorCalls` ("input" calls): a press and its
release a frame apart, and `press_keys`'s hold — on a held run — is that many
steps stepped with the keys down. Every turn ends by letting go of what it
holds ("end-drive"), whatever project is open; a Stop drops the events left.

Verified against a stub on the test project: play, Player at x −2, Right held
60 steps → x 2.9999998 (5 units a second for one second), 1.017 s of game
time (the release step included); a click at (0.1206, 0.1073) on the Start
button → its text "Started"; Right held 600 steps and `stop_architect` after
3 s → the turn ended at once, "The game's input is the developer's again.",
nothing running. A real turn, "a green cube named Hero I can move with the
arrow keys" → wrote HeroController.cpp and the scene, built, played, pressed
Right and Up, read the cube and the objects, looked, stopped, and answered
with what it measured (2 units right, then up to the far edge, where it had
made it stop). Not checked: the developer's physical keys and mouse held off
the game while it plays — the path is the GLFW key callback and the cursor,
which the agent server's /input does not go through, so nothing here could
send them; by reading the code only.

- `press_keys`, `click` in `ProjectTools` through the editor's input path; the
  user's input to the game dropped while the Architect plays; the glow.
- Verify: "a cube I move with the arrow keys" → it plays, presses Right, reads
  x growing and says so; the user's mouse over the viewport does nothing while
  it plays and works again at the turn's end; Stop mid-play hands input back.

### M6 — Undo a turn, and the rollback — DONE (build 684)

Built as designed. The checkpoint is taken when the turn begins, before any
tool runs (copying scene.json and src/ is cheap), and discarded if the turn
wrote nothing; it records the files, the transcript's length, whether the code
was trusted and the prompt, and once sealed a fingerprint of the files the turn
left, which tells an undo whether the developer changed them since. An undo
also clears the editor's own undo history, which is of a world that is gone.

Verified against a stub, on a new project: a turn that wrote
src/behaviours/Spinner.cpp, rewrote scene.json and deleted
src/behaviours/README.md; `undo_architect_turn` → the files equal to the copy
taken before the turn byte for byte (Spinner.cpp gone, README.md back), the
rebuilt game without the cube, the transcript cut back to its header (the
turn had opened the session), "Undid the turn …" in the chat; a second undo →
"No turn of the Architect's is there to undo." The same turn, then
`set_transform` on its cube → undo refused ("The project's files changed since
that turn…"), and with force done, the files again equal to before. A turn
that wrote src/behaviours/Extra.cpp and then met 529 six times → put back at
once: Extra.cpp gone, the files and the transcript as before, the reply ending
"Nothing of this turn was kept: the project is as it was before it.", no
checkpoint left. The chat's "Undo this turn" under the last answer, clicked
through /input, undid a turn the same way.

- The checkpoint before the first write, the restore and its trust,
  `undo_architect_turn` and the button under the reply, the transcript cut,
  and D5 b's rollback.
- Verify: a turn that adds a behaviour file and edits `scene.json`; undo →
  both as before byte for byte (`cmp`), the added file gone, the game rebuilt,
  the transcript back to its earlier length; a hand edit after the turn →
  undo asks first; the 529 stub answering every time → after the retries the
  turn is rolled back and the chat says so.

Docs in the commit that changes them: CLAUDE.md ("Data flow", "Verify without
hands" for `stop_architect`/`undo_architect_turn`, the threading contract for
the main-thread queue), README.md's AI section, and the scene contract's sync
points if the system prompt changes (CLAUDE.md "Conventions").

## Acceptance

- In a new project, "a red ball bounces on a green platform, the camera
  looking at it from the side": the chat shows the steps live, the Architect
  builds, looks, steps the run and reads the ball's height before answering,
  and the result in the Game view is what was asked; a second turn's first
  request reads the system prompt and tools from the cache.
- Stop ends a turn within a second and leaves a project that builds; a 529 in
  the middle of a turn costs a retry, not the turn; Undo puts the project back
  exactly.
- A key typed with `/apikey` is never written anywhere but the key file.

## Log

### Status until 2026-11-15

> **Status: DONE** — written 2026-10-23 at the user's request ("Engine'e
> agent based ai özelliği eklemek istiyorum" → "Architect'i ajana çevirmek"),
> after the review that opened agent-tools.md found the editor's own AI behind
> the tools external agents now have. Decided by the user the same day: D1 (a),
> D2 (b), D3 (b), D4 (a), D5 (b), D6 (a). M1–M6 DONE on 2026-10-23 in the
> `ai-chat` worktree (`../project-engine-ai-chat`, builds 678–684), one commit
> each; not merged or pushed. File:line references are snapshots of
> 2026-10-23 — grep the symbol.

- 2026-12-13: D7, on `claude/architect-removal-discussion-57e18e`: the
  Architect removed (GHOST_MODULE_ABI_VERSION 210, AgentServer's layout
  changed). Verified in the worktree's editor (GE 1285): `/commands` lists 137
  commands and none of the Architect's, `/exec` answers 404, `ask_architect`
  "no such command"; `new_project` built and opened a project whose map has
  three nodes (Modelling, Game, Export); `/input` keys and clicks took the lock,
  `play` and `stop` ran, two Escapes sent as the user gave the lock to `user`
  and an agent's `/input` got 423, `/release` gave it back; the log had no
  error.
