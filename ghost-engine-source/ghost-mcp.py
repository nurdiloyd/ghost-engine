#!/usr/bin/env python3
"""Ghost Engine's MCP server (.claude/plans/editor-commands.md M4).

Hands a Claude Code session (or any MCP client) the running editor's commands
as tools of its own: each command the editor registers — select_object,
focus_selection, set_transform, build, open_project, play, ... — is a
tool with the command's description and argument schema, so an agent drives
the editor with no curl, no X-Ghost-Agent header, no port and no screenshot
hunt for a button. Beside them:

    screenshot        the editor's frame as an image, in window points by default
    list_commands     every command, its keys and whether it can run now
    run_command       a command by name, for one registered after the list was read
    wait_for_command  the answer of a command that was still running (an id)
    press_keys        keys by name ("Space", "Left", "Cmd+B"), held for frames
    click             a click on the Game view (0-1 across and down) or the window
    type_text         characters, as typed
    scroll            wheel notches over a point
    release           give the input lock back
    list_targets      every editor and exported game on this machine whose agent
                      server listens, from their endpoint files
    attach            which of them this session's tools talk to
    list_project_skills, read_project_skill
                      the Claude Code skills of the attached target's project,
                      from its own repository (project-skills.md M1)

The four input tools send /input (agent-tools.md M3, D1 b): they take the agent
lock and keep it, so the user's mouse and keys are ignored until `release` or
120 s without a request of this agent's; each answer says so. The user takes
the app back with a double Escape (agent-input-blocking.md): the lock's holder
is then "user", and input and changing commands are refused until the user
has been idle for 60 s.

It speaks MCP over stdio — JSON-RPC 2.0, one message per line — written out by
hand with the standard library, like pixels-debug.py, so nothing is installed.
The editor it talks to is this checkout's: the one whose endpoint file names
its data folder (%LOCALAPPDATA%\\Ghost Engine Dev[ (<worktree>)] on Windows,
ghost-engine-workspace on a Mac), on whatever port it took (9090 when it was
free; 9090 when none runs), or
GHOST_AGENT_PORT, until `attach` names another target (drive-exports.md M1, D2):
every application whose agent server listens writes <pid>.json into a folder
per user (Constants::AgentEndpointsDir), and an exported game's player, whose
port the system picks, is found there. It names itself to the agent server as
$GHOST_AGENT, or "mcp-<pid>", and says which chat it serves in X-Ghost-Chat
(chat_name below), which the editor writes beside its status dot while that
chat uses it. A command never takes the agent lock, so a session driving the
editor through these tools never shuts another agent out; the user's mouse and
keyboard are ignored only while it drives (input or a command that changes
something in the last 1.5 s, AgentServer::IsDriving); its reads (get_state,
screenshot, a command that only reads, the idle GET /commands) do not count.

When no editor answers, the tools above are listed alone and a call says
how to start one; once an editor answers, the server tells the client its
tools changed (notifications/tools/list_changed) and lists every command.

.mcp.json at the repository's root registers it for every session opened here or
in a folder under it (a project in the workspace): it runs this file from the
session's folder or the nearest folder above it that holds ghost-engine-source/,
under $GHOST_PYTHON (python3 when that is unset; on Windows, where python3 is the
Microsoft Store's stub, `setx GHOST_PYTHON python`).
"""

import base64
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib

SERVER_NAME = "ghost-engine"
SERVER_VERSION = "1.0.0"
# The newest first: the one answered when the client asks for none of these.
PROTOCOL_VERSIONS = ["2025-06-18", "2025-03-26", "2024-11-05"]

def checkout_data_directory(checkout):
    """Where a checkout's development editor keeps its data (dev.py's rule of
    the same name): on Windows %LOCALAPPDATA%\\Ghost Engine Dev, a worktree's
    "Ghost Engine Dev (<name>)", the name less the main checkout's and a dash;
    on a Mac the checkout's ghost-engine-workspace."""
    if sys.platform != "win32":
        return os.path.join(checkout, "ghost-engine-workspace")
    tag = ""
    gitPath = os.path.join(checkout, ".git")
    if not os.path.isdir(gitPath):
        checkoutName = os.path.basename(os.path.realpath(checkout))
        try:
            with open(gitPath, "r", encoding="utf-8") as handle:
                gitdirLine = handle.readline()
        except OSError:
            gitdirLine = ""
        match = re.search(r"([^/\\]+)[/\\]\.git[/\\]worktrees[/\\]", gitdirLine)
        if match:
            prefix = match.group(1) + "-"
            if checkoutName.startswith(prefix) and len(checkoutName) > len(prefix):
                checkoutName = checkoutName[len(prefix):]
        tag = " (" + checkoutName + ")"
    return os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine Dev" + tag)


SCRIPT_DIRECTORY = os.path.dirname(os.path.abspath(__file__))
REPOSITORY_DIRECTORY = os.path.dirname(SCRIPT_DIRECTORY)
WORKSPACE_DATA_DIRECTORY = checkout_data_directory(REPOSITORY_DIRECTORY)
DEFAULT_PORT = 9090

# Where every listening application writes its endpoint file
# (Constants::AgentEndpointsDir): the same folder for every checkout and game.
if sys.platform == "win32":
    ENDPOINTS_DIRECTORY = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Ghost Engine", "agents")
else:
    ENDPOINTS_DIRECTORY = os.path.join(os.path.expanduser("~"), "Library", "Application Support", "Ghost Engine",
                                       "agents")

# How long one HTTP request to /command waits before it answers 202, and how
# long a tool call waits in all before it hands back the id to wait on.
COMMAND_REQUEST_SECONDS = 50
COMMAND_CALL_SECONDS = 15 * 60
# How often the server looks for an editor coming or going, or its commands
# changing, to tell the client its tools changed.
WATCH_SECONDS = 5

INSTRUCTIONS = (
    "These tools drive the running Ghost Engine editor (an AI-powered game editor for macOS and Windows) through "
    "its agent server. Every editor action is a command tool: open a project with list_projects and open_project, read "
    "with get_state, list_objects and get_object, select and frame with select_object and focus_selection, "
    "turn and zoom the Scene camera with look_from_side, set_scene_zoom, focus_object, focus_world_origin and set_editor_camera, "
    "edit with set_transform and the component tools (each one undo step), build with build, play and stop. "
    "A project opens on its map, the project as a flow of three nodes (Modelling, Game, Export) and the "
    "project's own after them, so the first screenshot shows the map, not the Scene; Modelling is a kind of node, "
    "one more for each of modelling.json's nodes (modelling:<id>, made by new_modelling_node), each its own objects, "
    "and every modelling command takes node; the Game holds a map of its "
    "own (open_node game: Assets and Codes into Build, Build into the Scene, whose card opens the viewport, "
    "open_node scene). get_state's "
    "flow reads them (each node's state, word and facts, each edge, the Game's map in flow.gameMap and where the "
    "Game stands in flow.level), show_flow shows the project's map or gives the window back "
    "(M), open_node opens a node and run_project_node uses one of the project's own. A command that "
    "acts on the game or the modelling, run while a map is shown, opens its workspace first, the Game's viewport "
    "for the game; the input tools do not, and while a map is in front they reach the map, so open the viewport "
    "(play, or open_node scene) before press_keys and click. Modelling's workspace is show_modelling_panel "
    "(object, step, stage; object \"\" its objects' map, step opens a step's card beside its node, step \"\" shuts it; graph true shows an object's build graph, its recipe, read only, graphCard a node's card, group with groupOpen a group's inner nodes, enter a set's part, graphZoom its size over the one that fits and graphAt the point of it at the map's middle; move_graph_node puts a node of the graph where it is to stand on that map, as dragging its box does) with the pipeline's run_model_step, approve_model_step and "
    "note_model_step; get_state's editor.modelling.layout says which map it shows (level), whether a step's card is open "
    "(cardOpen) and where its nodes, step map, card and stage are, and the graph's boxes, wires and states (graph). "
    "The editor's own look (colours, appearance, strokes, radii, heights, spacings) is list_theme_* and "
    "set_theme_*, as Home's settings popup sets it. "
    "A command answers ok, a sentence and data to check numerically; ok false is the editor saying it cannot "
    "now, with why. screenshot shows the frame in window points. To play a game: play, then press_keys, click "
    "(on the Game view, 0-1 across and down), type_text and scroll; pause and step_frames hold and step it, and "
    "read_log reads what followed get_state's log.lastLine. The input tools hold the agent lock, which shuts the "
    "user's every input out but a double Escape, which takes the app back (the lock's holder is then user, and "
    "input and changing commands are refused until the user is idle for 60 s): call release when done. If no editor answers, start one with "
    "./ghost-engine-source/run-debug.sh from the repository (python ghost-engine-source/dev.py run on Windows). "
    "An exported game (a player, from a Debug editor's export) answers the same way: list_targets shows every "
    "editor and player running on this machine, and attach points these tools at one (attach editor comes back). "
    "A player has no editor commands and no Play button: its run is already going, and its Game view is the "
    "whole window. The project's own Claude Code skills, kept in its repository's .claude/skills/, are "
    "list_project_skills and read_project_skill: read one whole before doing what it is for, and follow it.")


# The endpoint this session attached to (attach), or None for this checkout's
# editor. Read by every request; written by attach.
attachedTarget = None


def agent_port():
    target = attachedTarget
    if target is not None:
        return int(target["port"])
    port = os.environ.get("GHOST_AGENT_PORT", "").strip()
    if not port:
        port = this_checkout_port()
    return int(port) if port.isdigit() else DEFAULT_PORT


def this_checkout_port():
    """The port of this checkout's editor, the one whose picture its window
    shows (a project's tab, or the shell while a tab on Home is in front), as
    its endpoint file says, else "": an editor takes 9090 when it is free and
    any port when it is not (the user's word, 2026-12-13)."""
    editors = [endpoint for endpoint in read_targets() if endpoint.get("isThisCheckout")]
    front = [endpoint for endpoint in editors
             if (endpoint.get("tab") or endpoint.get("shell") or {}).get("front")]
    chosen = (front or editors)
    return str(chosen[0]["port"]) if chosen else ""


def agent_name():
    return (os.environ.get("GHOST_AGENT") or "mcp-%d" % os.getpid())[:64]


# The title of the chat this server serves, as Claude Code keeps it in
# ~/.claude/sessions/<its pid>.json ("name": what the app shows for the chat),
# sent in X-Ghost-Chat so the editor can write the chat that is using it
# beside its status dot. Claude Code is $CLAUDE_PID when it says so, else
# this server's parent, which started it. Read again whenever the file
# changes, since a chat is renamed; empty when there is none.
CLAUDE_SESSIONS_DIRECTORY = os.path.join(os.path.expanduser("~"), ".claude", "sessions")
chatNameCache = {"path": None, "modified": None, "name": ""}


def chat_name():
    claudeProcessId = os.environ.get("CLAUDE_PID", "").strip()
    if not claudeProcessId.isdigit():
        claudeProcessId = str(os.getppid())
    sessionFile = os.path.join(CLAUDE_SESSIONS_DIRECTORY, claudeProcessId + ".json")
    try:
        modified = os.path.getmtime(sessionFile)
    except OSError:
        return ""
    if chatNameCache["path"] == sessionFile and chatNameCache["modified"] == modified:
        return chatNameCache["name"]
    try:
        with open(sessionFile, "r", encoding="utf-8") as handle:
            name = json.load(handle).get("name") or ""
    except (OSError, ValueError, AttributeError):
        name = ""
    name = str(name).strip()
    chatNameCache.update({"path": sessionFile, "modified": modified, "name": name})
    return name


# What this server says it is in X-Ghost-Client: "mcp", and once the client has
# introduced itself, its name ("mcp claude-code/2.0.14"). The editor counts a
# Claude session as connected while an "mcp" client keeps asking — the watch
# below asks every WATCH_SECONDS — and shows it with its status dot.
clientDescription = "mcp"


def server_address():
    return "http://127.0.0.1:%d" % agent_port()


def editor_request(path, body=None, timeoutSeconds=10):
    """One request to the agent server: (status, bytes). Raises OSError when
    nothing answers. An HTTP error status is returned, not raised."""
    headers = {"X-Ghost-Agent": agent_name(), "X-Ghost-Client": clientDescription}
    # A header is ASCII, and a chat's title need not be: percent-encoded UTF-8.
    chat = chat_name()
    if chat:
        headers["X-Ghost-Chat"] = urllib.parse.quote(chat, safe="")
    # A development export's server answers only the token its endpoint file
    # holds (drive-exports.md M3).
    target = attachedTarget
    if target is not None and target.get("token"):
        headers["X-Ghost-Token"] = target["token"]
    data = None
    if body is not None:
        data = json.dumps(body).encode("utf-8")
        headers["Content-Type"] = "application/json"
    request = urllib.request.Request(server_address() + path, data=data, headers=headers)
    try:
        with urllib.request.urlopen(request, timeout=timeoutSeconds) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as refusal:
        return refusal.code, refusal.read()


def editor_json(path, body=None, timeoutSeconds=10):
    status, payload = editor_request(path, body, timeoutSeconds)
    try:
        return status, json.loads(payload.decode("utf-8") or "{}")
    except ValueError:
        return status, {"error": "the editor answered something that is not JSON", "text": payload[:200].decode(
            "utf-8", "replace")}


def no_editor_text():
    target = attachedTarget
    if target is not None:
        return ("The %s %s (pid %s) this session attached to no longer answers on %s. list_targets shows what "
                "runs now; attach editor goes back to this checkout's editor."
                % (target.get("kind"), json.dumps(target.get("name")), target.get("pid"), server_address()))
    return ("No Ghost Engine editor is answering on %s. Start one from the repository with "
            "./ghost-engine-source/run-debug.sh (python ghost-engine-source/dev.py run on Windows), wait for it to "
            "come up, and call again." % server_address())


# --- PNG, to show the frame at the window's size in points ---

def png_chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def scaled_png(png, targetWidth, targetHeight):
    """The PNG at another size: by sips where macOS has it, otherwise by
    picking the nearest pixel, decoded and encoded here (the agent server's
    screenshots are 8-bit RGB, unfiltered rows aside)."""
    sips = shutil.which("sips")
    if sips:
        with tempfile.TemporaryDirectory() as scratch:
            source = os.path.join(scratch, "frame.png")
            with open(source, "wb") as handle:
                handle.write(png)
            completed = subprocess.run([sips, "-z", str(targetHeight), str(targetWidth), source],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if completed.returncode == 0:
                with open(source, "rb") as handle:
                    return handle.read()

    # pixels-debug.py has the decoder; it is a sibling script, loaded by path.
    import importlib.util
    specification = importlib.util.spec_from_file_location("pixels_debug",
                                                            os.path.join(SCRIPT_DIRECTORY, "pixels-debug.py"))
    pixelsDebug = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(pixelsDebug)
    image = pixelsDebug.decode_png(png)

    sourceColumns = [min(image.width - 1, int(column * image.width / targetWidth)) for column in range(targetWidth)]
    rows = []
    for targetRow in range(targetHeight):
        source = image.rows[min(image.height - 1, int(targetRow * image.height / targetHeight))]
        row = bytearray(b"\x00")
        for sourceColumn in sourceColumns:
            offset = sourceColumn * image.channels
            row += source[offset:offset + 3] if image.channels >= 3 else bytes([source[offset]] * 3)
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", targetWidth, targetHeight, 8, 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header) +
            png_chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) + png_chunk(b"IEND", b""))


# --- The tools ---

FIXED_TOOLS = [
    {
        "name": "screenshot",
        "description": "The editor's current frame as an image. By default it is scaled to the window's size in "
                       "points, so a point in the image is a point the editor's /input and its Hierarchy rows "
                       "are measured in; size \"full\" gives the framebuffer's pixels. path also saves the "
                       "full-size PNG there, for pixels-debug.py --file. overlay true adds what the editor draws "
                       "over the frame for the user — the activity glow, the agent cursor, the MCP status dot — "
                       "as the window shows it; the default is the frame alone, the one to measure. view "
                       "\"game\" (or \"scene\") is the viewport's picture alone, as the game drew it — no "
                       "panels, cards or rounded corners — at the game target's own pixels; it is refused while "
                       "the editor shows the other view (set_view first), and size and overlay do not apply.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "view": {"type": "string", "enum": ["window", "game", "scene"],
                         "description": "\"window\" (the default) for the whole window, \"game\" or \"scene\" "
                                        "for that view's picture alone."},
                "size": {"type": "string", "enum": ["points", "full"],
                         "description": "\"points\" (the default) or \"full\" pixels."},
                "path": {"type": "string", "description": "Also save the full-size PNG at this path."},
                "overlay": {"type": "boolean",
                            "description": "With the editor's overlay (glow, cursor, status dot) on it."},
            },
        },
        "annotations": {"title": "Screenshot", "readOnlyHint": True},
    },
    {
        "name": "list_commands",
        "description": "Every command the running editor offers, with its keys, its arguments and whether it "
                       "can run now (and why not). Each is also a tool of its own.",
        "inputSchema": {"type": "object", "properties": {}},
        "annotations": {"title": "List commands", "readOnlyHint": True},
    },
    {
        "name": "run_command",
        "description": "Run an editor command by its name, with its arguments: for a command registered after "
                       "this session read its tools. Answers as the command's own tool does.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "description": "The command's name, e.g. focus_selection."},
                "args": {"type": "object", "description": "Its arguments, as list_commands gives them."},
            },
            "required": ["name"],
        },
        "annotations": {"title": "Run command"},
    },
    {
        "name": "wait_for_command",
        "description": "Wait for the answer of a command that was still running when its call came back "
                       "(it gave an id): a long build, say.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "id": {"type": "integer", "description": "The id the command's call gave."},
                "timeoutSeconds": {"type": "number", "description": "How long to wait, up to 900 (default 600)."},
            },
            "required": ["id"],
        },
        "annotations": {"title": "Wait for command", "readOnlyHint": True},
    },
    {
        "name": "press_keys",
        "description": "Press keys, one after another, as a hand would: each held for holdFrames frames, then let "
                       "go. A key is a name — Space, Enter, Escape, Tab, Backspace, Delete, Left, Right, Up, Down, "
                       "A to Z, Digit0 to Digit9, F1 to F12, Shift, Control, Alt, Cmd — and a chord joins them "
                       "with + (\"Cmd+B\"; Cmd is Control on Windows). A game hears keys only while it runs and the "
                       "Game view is shown; the answer says whether it did. Takes the input lock and keeps it: "
                       "call release when done.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "keys": {"type": "array", "items": {"type": "string"}, "minItems": 1,
                         "description": "The keys or chords, in order, e.g. [\"Space\"] or [\"Right\", \"Cmd+Z\"]."},
                "holdFrames": {"type": "integer", "minimum": 1, "maximum": 600,
                               "description": "How many of the editor's frames each is held; 1 when left out. "
                                              "Frames come at the display's rate (60 or 120 a second), so the "
                                              "answer gives the game time that passed (gameSeconds)."},
            },
            "required": ["keys"],
        },
        "annotations": {"title": "Press keys"},
    },
    {
        "name": "click",
        "description": "Click at a point: with space \"game\" (the default) x and y are 0 to 1 across and down the "
                       "viewport the game is drawn in — the Game view's frame while it is shown, as a behaviour's "
                       "ghost::Input::PointerX/Y read it — and with \"window\" they are window points, as "
                       "screenshot shows them. The press and the release land in frames of their own. Takes the "
                       "input lock and keeps it: call release when done.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "number", "description": "Across: 0 to 1 of the viewport, or window points."},
                "y": {"type": "number", "description": "Down: 0 to 1 of the viewport, or window points."},
                "space": {"type": "string", "enum": ["game", "window"],
                          "description": "\"game\" (the default) or \"window\"."},
                "button": {"type": "string", "enum": ["left", "middle", "right"],
                           "description": "Which button; left when left out."},
            },
            "required": ["x", "y"],
        },
        "annotations": {"title": "Click"},
    },
    {
        "name": "type_text",
        "description": "Type characters into whatever has the keyboard (a field the editor has focused, say), "
                       "one character a frame. Keys such as Enter or Backspace are press_keys'. Takes the input "
                       "lock and keeps it: call release when done.",
        "inputSchema": {
            "type": "object",
            "properties": {"text": {"type": "string", "description": "What to type."}},
            "required": ["text"],
        },
        "annotations": {"title": "Type text"},
    },
    {
        "name": "scroll",
        "description": "Turn the wheel over a point, as click places one: positive yoffset is up (in the Scene "
                       "view, closer). Takes the input lock and keeps it: call release when done.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "yoffset": {"type": "number", "description": "Notches; positive is up."},
                "x": {"type": "number", "description": "Where: 0 to 1 of the viewport, or window points."},
                "y": {"type": "number", "description": "Where: 0 to 1 of the viewport, or window points."},
                "space": {"type": "string", "enum": ["game", "window"],
                          "description": "\"game\" (the default) or \"window\"."},
            },
            "required": ["yoffset", "x", "y"],
        },
        "annotations": {"title": "Scroll"},
    },
    {
        "name": "look",
        "description": "Move the mouse as a game with mouse look reads it (sands-engine.md E1a): dx and dy in "
                       "window points, right and down positive, handed to the game as one frame's motion while "
                       "it asks for the pointer and is being played in the Game view. Answers whether the game "
                       "had the pointer (get_state game.pointerCaptured). Takes the input lock and keeps it: "
                       "call release when done.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "dx": {"type": "number", "description": "Window points to the right (negative: left)."},
                "dy": {"type": "number", "description": "Window points down (negative: up)."},
            },
            "required": ["dx", "dy"],
        },
        "annotations": {"title": "Look"},
    },
    {
        "name": "gamepad",
        "description": "Hold a gamepad as a game reads one (sands-engine.md E1b): `buttons` names those pressed "
                       "(true) or let go (false) - a, b, x, y, leftBumper, rightBumper, back, start, guide, "
                       "leftThumb, rightThumb, dpadUp, dpadRight, dpadDown, dpadLeft - and `axes` sets leftX, "
                       "leftY, rightX, rightY (-1 to 1, right and down positive) and leftTrigger, rightTrigger "
                       "(0 to 1). What is given stays so until given again; `release` true lets everything go "
                       "first. With `holdFrames`, what this call set is let go again after that many frames: a "
                       "press. The game is handed it only while it is being played in the Game view. Answers "
                       "the pad as the game's last frame had it (get_state game.gamepad). Takes the input lock "
                       "and keeps it; the pad is the agent's only while it has the lock: call release when done.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "buttons": {"type": "object", "additionalProperties": {"type": "boolean"},
                            "description": "Button name to pressed (true) or let go (false)."},
                "axes": {"type": "object", "additionalProperties": {"type": "number"},
                         "description": "Axis name to its value."},
                "release": {"type": "boolean", "description": "Let everything go before this call's changes."},
                "holdFrames": {"type": "integer", "minimum": 1, "maximum": 600,
                               "description": "Let go of what this call set after this many frames."},
            },
        },
        "annotations": {"title": "Gamepad"},
    },
    {
        "name": "release",
        "description": "Give the input lock back, so the user's mouse and keys work again at once and another "
                       "agent may send input. Call it when done with press_keys, click, type_text, scroll, look "
                       "and gamepad.",
        "inputSchema": {"type": "object", "properties": {}},
        "annotations": {"title": "Release input"},
    },
]
FIXED_TOOLS += [
    {
        "name": "list_targets",
        "description": "Every Ghost Engine application on this machine whose agent server listens: editors and "
                       "exported games (players), each with its kind, name, pid, port and data folder, from the "
                       "endpoint files they write; an editor with the project it has open and, as a tab of a "
                       "window, whether it is the tab in front (a tab behind works in full: attach it). Marks the "
                       "one these tools talk to now and this checkout's editor. attach switches.",
        "inputSchema": {"type": "object", "properties": {}},
        "annotations": {"title": "List targets", "readOnlyHint": True},
    },
    {
        "name": "attach",
        "description": "Point every tool of this session at another target from list_targets: by its name (a "
                       "game's title, case aside), the title of the project an editor has open, its pid or its "
                       "port; \"editor\" goes back to this checkout's editor. The tools are listed again from the "
                       "target's own commands. A player has the runtime's and its game's commands, not the "
                       "editor's. A tab an agent opened with new_tab {\"background\": true} is attached by the "
                       "pid it answers.",
        "inputSchema": {"type": "object",
                        "properties": {"target": {"type": ["string", "integer"],
                                                  "description": "A name, a pid, a port, or \"editor\"."}},
                        "required": ["target"]},
        "annotations": {"title": "Attach"},
    },
]
FIXED_TOOLS += [
    {
        "name": "list_project_skills",
        "description": "The skills of the project the attached target runs (project-skills.md): the Claude Code "
                       "skills its own repository keeps in .claude/skills/, those meant for this kind of target "
                       "(an editor's: marked editor or not marked; a development export's: marked player), "
                       "each with its name, description and folder. read_project_skill gives one whole.",
        "inputSchema": {"type": "object", "properties": {}},
        "annotations": {"title": "List project skills", "readOnlyHint": True},
    },
    {
        "name": "read_project_skill",
        "description": "Read one of the project's skills whole (SKILL.md) with the files beside it, and follow it "
                       "as a skill of your own: its paths are relative to its folder, which the answer names.",
        "inputSchema": {"type": "object",
                        "properties": {"name": {"type": "string", "description": "The skill's name."}},
                        "required": ["name"]},
        "annotations": {"title": "Read project skill", "readOnlyHint": True},
    },
]
FIXED_TOOL_NAMES = {tool["name"] for tool in FIXED_TOOLS}


# --- The project's skills (project-skills.md M1) ---

def unquoted(value):
    value = value.strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
        return value[1:-1]
    return value


def frontmatter(text):
    """The `key: value` lines between a SKILL.md's opening `---` lines, with a
    list given as [a, b] or as `- a` lines under its key. Values are strings
    or lists of strings; quotes around a value are taken off."""
    lines = text.splitlines()
    if not lines or lines[0].strip() != "---":
        return {}
    fields = {}
    lastKey = None
    for line in lines[1:]:
        if line.strip() == "---":
            break
        stripped = line.strip()
        if stripped.startswith("- ") and lastKey is not None:
            if not isinstance(fields.get(lastKey), list):
                fields[lastKey] = []
            fields[lastKey].append(unquoted(stripped[2:]))
            continue
        if ":" not in line or line[:1].isspace():
            continue
        key, value = line.split(":", 1)
        key = key.strip()
        value = value.strip()
        lastKey = key
        if value.startswith("[") and value.endswith("]"):
            fields[key] = [unquoted(item) for item in value[1:-1].split(",") if item.strip()]
        else:
            fields[key] = unquoted(value)
    return fields


def skill_targets(fields):
    """Which targets a skill is for (D4): its ghost-targets, the editor alone
    when it names none."""
    targets = fields.get("ghost-targets")
    if not targets:
        return ["editor"]
    if isinstance(targets, str):
        targets = [targets]
    return [str(target).strip().lower() for target in targets if str(target).strip()]


def current_endpoint():
    """The endpoint file of what these tools talk to now, read afresh, since an
    editor's open project changes after attach; None when none is found."""
    targets = read_targets()
    target = attachedTarget
    if target is not None:
        for endpoint in targets:
            if endpoint.get("pid") == target.get("pid"):
                return endpoint
        return None
    port = agent_port()
    for endpoint in targets:
        if endpoint.get("port") == port:
            return endpoint
    return None


def skills_place():
    """(folder, kind, why): the skills folder of the attached target's project
    and which kind of target it is, or (None, kind, why not)."""
    endpoint = current_endpoint()
    if endpoint is None:
        return None, None, no_editor_text()
    kind = endpoint.get("kind", "editor")
    if kind == "player":
        folder = (endpoint.get("skills") or {}).get("directory", "")
        if not folder:
            return None, kind, ("The player %s carries no skills: only a dev export with the agent server made by an editor "
                                "that copies them does (project-skills.md M2)." % json.dumps(endpoint.get("name")))
    else:
        projectDirectory = (endpoint.get("project") or {}).get("directory", "")
        if not projectDirectory:
            return None, kind, "The editor has no project open: open one (list_projects, open_project) first."
        folder = os.path.join(projectDirectory, ".claude", "skills")
    folder = os.path.normpath(folder)
    if not os.path.isdir(folder):
        return None, kind, "The project has no skills: %s is not a folder." % folder
    return folder, kind, ""


def project_skills():
    """(skills, folder, why): the skills meant for the attached target's kind,
    each {name, description, targets, folder}, sorted by name."""
    folder, kind, why = skills_place()
    if folder is None:
        return [], None, why
    skills = []
    for entry in sorted(os.listdir(folder)):
        skillFile = os.path.join(folder, entry, "SKILL.md")
        if not os.path.isfile(skillFile):
            continue
        try:
            with open(skillFile, "r", encoding="utf-8") as handle:
                fields = frontmatter(handle.read())
        except OSError:
            continue
        targets = skill_targets(fields)
        if kind not in targets:
            continue
        skills.append({"name": fields.get("name") or entry, "description": fields.get("description", ""),
                       "targets": targets, "folder": os.path.join(folder, entry)})
    return skills, folder, ""


def call_list_project_skills():
    skills, folder, why = project_skills()
    if folder is None:
        return text_result(why, isError=True)
    if not skills:
        return text_result("The project's skills folder %s has none for this kind of target." % folder,
                           structured={"skills": [], "folder": folder})
    lines = ["%s: %s" % (skill["name"], skill["description"]) for skill in skills]
    lines.append("read_project_skill gives one whole. They are in %s." % folder)
    return text_result("\n".join(lines), structured={"skills": skills, "folder": folder})


def call_read_project_skill(arguments):
    asked = str(arguments.get("name", "")).strip()
    skills, folder, why = project_skills()
    if folder is None:
        return text_result(why, isError=True)
    matches = [skill for skill in skills if skill["name"] == asked or os.path.basename(skill["folder"]) == asked]
    if not matches:
        return text_result("No skill named %s for this target. Offered: %s." % (
            json.dumps(asked), ", ".join(skill["name"] for skill in skills) or "none"), isError=True)
    skill = matches[0]
    with open(os.path.join(skill["folder"], "SKILL.md"), "r", encoding="utf-8") as handle:
        text = handle.read()
    files = []
    for root, _, names in os.walk(skill["folder"]):
        for name in sorted(names):
            relative = os.path.relpath(os.path.join(root, name), skill["folder"]).replace(os.sep, "/")
            if relative != "SKILL.md":
                files.append(relative)
    note = "The skill %s, in %s" % (skill["name"], skill["folder"])
    note += ("; beside it: " + ", ".join(files)) if files else "; nothing beside it"
    return text_result(note + ".\n\n" + text,
                       structured={"name": skill["name"], "folder": skill["folder"], "files": files})


def skill_signature(skills):
    return sorted((skill["name"], skill["description"]) for skill in skills)


def skill_tool_description(skills):
    """read_project_skill's description with the skills offered now, so the
    model sees them as it sees its own skills' list."""
    base = next(tool for tool in FIXED_TOOLS if tool["name"] == "read_project_skill")["description"]
    if not skills:
        return base
    return base + " The project's skills now:\n" + "\n".join(
        "- %s: %s" % (skill["name"], skill["description"]) for skill in skills)


# --- Targets: the endpoint files (drive-exports.md M1) ---

def is_process_alive(processId):
    if processId <= 0:
        return False
    if sys.platform == "win32":
        import ctypes
        kernel = ctypes.windll.kernel32
        handle = kernel.OpenProcess(0x1000, False, processId)  # PROCESS_QUERY_LIMITED_INFORMATION
        if not handle:
            return False
        exitCode = ctypes.c_ulong()
        kernel.GetExitCodeProcess(handle, ctypes.byref(exitCode))
        kernel.CloseHandle(handle)
        return exitCode.value == 259  # STILL_ACTIVE
    try:
        os.kill(processId, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def same_directory(first, second):
    try:
        return os.path.normcase(os.path.realpath(first)) == os.path.normcase(os.path.realpath(second))
    except (OSError, ValueError):
        return False


def read_targets():
    """Every endpoint file whose process is alive, oldest first. A file whose
    process is gone was left by a crash or a kill, and is removed."""
    targets = []
    try:
        names = os.listdir(ENDPOINTS_DIRECTORY)
    except OSError:
        return targets
    for name in names:
        if not name.endswith(".json"):
            continue
        path = os.path.join(ENDPOINTS_DIRECTORY, name)
        try:
            with open(path, "r", encoding="utf-8") as handle:
                endpoint = json.load(handle)
            processId = int(endpoint.get("pid", 0))
            int(endpoint.get("port", 0))
        except (OSError, ValueError, TypeError, AttributeError):
            continue
        if not is_process_alive(processId):
            try:
                os.remove(path)
            except OSError:
                pass
            continue
        # A window's shell owns the window, draws its tabs' strip and Home, and
        # answers on the port the launch was given; a project opened there
        # opens in a tab of its own (editor-tabs-shell.md D10).
        endpoint["isThisCheckout"] = (endpoint.get("kind") == "editor" and
                                      same_directory(endpoint.get("dataDirectory", ""), WORKSPACE_DATA_DIRECTORY))
        targets.append(endpoint)
    targets.sort(key=lambda endpoint: endpoint.get("startedAt", ""))
    return targets


def describe_target(endpoint):
    marks = []
    if attachedTarget is not None and attachedTarget.get("pid") == endpoint.get("pid"):
        marks.append("attached")
    elif attachedTarget is None and endpoint.get("isThisCheckout"):
        marks.append("attached")
    if endpoint.get("isThisCheckout"):
        marks.append("this checkout's editor")
    if endpoint.get("token"):
        marks.append("token")
    tab = endpoint.get("tab") or {}
    if tab:
        marks.append("tab in front" if tab.get("front") else "tab behind")
    if endpoint.get("shell"):
        marks.append("its window's shell: the tab strip, the window and Home%s" %
                     (", Home in front" if endpoint["shell"].get("front") else ""))
    project = (endpoint.get("project") or {}).get("title")
    return "%s %s%s: pid %s, port %s%s" % (endpoint.get("kind"), json.dumps(endpoint.get("name")),
                                            " with %s open" % json.dumps(project) if project and project != "Home" else "",
                                            endpoint.get("pid"), endpoint.get("port"),
                                            " (%s)" % ", ".join(marks) if marks else "")


def call_list_targets():
    targets = read_targets()
    if not targets:
        return text_result("Nothing on this machine has an agent server listening (no endpoint files in %s). "
                           "These tools talk to %s." % (ENDPOINTS_DIRECTORY, server_address()),
                           structured={"targets": [], "address": server_address()})
    lines = [describe_target(endpoint) for endpoint in targets]
    lines.append("These tools talk to %s now." % server_address())
    return text_result("\n".join(lines), structured={"targets": targets, "address": server_address()})


def call_attach(arguments):
    global attachedTarget
    asked = str(arguments.get("target", "")).strip()
    if asked.lower() == "editor":
        attachedTarget = None
        if mcpServer is not None:
            mcpServer.refresh_tools()
        return text_result("Attached to this checkout's editor, on %s." % server_address(),
                           structured={"address": server_address()})
    targets = read_targets()
    matches = [endpoint for endpoint in targets
               if asked.isdigit() and int(asked) in (endpoint.get("pid"), endpoint.get("port"))]
    if not matches:
        matches = [endpoint for endpoint in targets if str(endpoint.get("name", "")).lower() == asked.lower()]
    if not matches:
        matches = [endpoint for endpoint in targets
                   if str((endpoint.get("project") or {}).get("title", "")).lower() == asked.lower()]
    if not matches:
        known = "; ".join(describe_target(endpoint) for endpoint in targets) or "none"
        return text_result("No target is %s. Running now: %s." % (json.dumps(asked), known), isError=True)
    if len(matches) > 1:
        return text_result("%s names %d targets; attach one by its pid: %s." % (
            json.dumps(asked), len(matches), "; ".join(describe_target(endpoint) for endpoint in matches)),
            isError=True)
    attachedTarget = matches[0]
    try:
        status, state = editor_json("/state", timeoutSeconds=15)
    except OSError:
        state, status = {}, 0
    if mcpServer is not None:
        mcpServer.refresh_tools()
    identity = state.get("agentServer", {}).get("identity", {}) if status == 200 else {}
    sentence = "Attached to the %s %s, pid %s, on %s." % (attachedTarget.get("kind"),
                                                          json.dumps(attachedTarget.get("name")),
                                                          attachedTarget.get("pid"), server_address())
    if status != 200:
        sentence += " It did not answer /state yet: " + no_editor_text()
    return text_result(sentence, isError=status != 200,
                       structured={"target": attachedTarget, "identity": identity})


def editor_commands():
    """The editor's commands as /commands lists them, or None when no editor
    answers."""
    try:
        status, answer = editor_json("/commands", timeoutSeconds=5)
    except OSError:
        return None
    if status != 200:
        return None
    return answer.get("commands", [])


def command_tool(command):
    description = command.get("description", "")
    if command.get("shortcut"):
        description += " Keys in the editor: %s." % command["shortcut"]
    annotations = {"title": command["name"].replace("_", " ").capitalize()}
    if command.get("readsOnly"):
        annotations["readOnlyHint"] = True
    return {"name": command["name"], "description": description,
            "inputSchema": command.get("inputSchema") or {"type": "object", "properties": {}},
            "annotations": annotations}


def offered_skills():
    try:
        return project_skills()[0]
    except OSError:
        return []


def tool_list():
    commands = editor_commands()
    skills = offered_skills()
    tools = []
    for tool in FIXED_TOOLS:
        if tool["name"] == "read_project_skill":
            tool = dict(tool, description=skill_tool_description(skills))
        tools.append(tool)
    if commands:
        tools += [command_tool(command) for command in commands if command["name"] not in FIXED_TOOL_NAMES]
    return tools, commands, skills


def text_result(text, isError=False, structured=None):
    result = {"content": [{"type": "text", "text": text}], "isError": isError}
    if structured is not None:
        result["structuredContent"] = structured
    return result


def answer_result(status, answer):
    """A /command answer as a tool's result: the editor's sentence, then its
    data. ok false — the editor saying it cannot now — is an error result, so
    the model reads it as the call not having done what it asked."""
    if status == 202:
        return text_result("Still running as command id %s; wait_for_command with that id gives its answer."
                           % answer.get("id"), structured=answer)
    if status != 200:
        return text_result(json.dumps(answer, indent=1), isError=True, structured=answer)
    text = answer.get("message", "")
    data = answer.get("data")
    if data:
        text += "\n" + json.dumps(data, indent=1)
    return text_result(text, isError=not answer.get("ok", False), structured=answer)


def run_editor_command(name, arguments, totalSeconds=COMMAND_CALL_SECONDS):
    """POST /command, and while it answers 202, GET /command?id= until it is
    done or `totalSeconds` pass."""
    started = time.time()
    status, answer = editor_json("/command", {"name": name, "args": arguments or {},
                                              "timeoutSeconds": COMMAND_REQUEST_SECONDS},
                                 timeoutSeconds=COMMAND_REQUEST_SECONDS + 15)
    return follow_running(status, answer, started, totalSeconds)


def follow_running(status, answer, started, totalSeconds):
    while status == 202 and time.time() - started < totalSeconds:
        waitSeconds = max(1, min(COMMAND_REQUEST_SECONDS, int(totalSeconds - (time.time() - started))))
        query = urllib.parse.urlencode({"id": answer.get("id"), "timeoutSeconds": waitSeconds})
        status, answer = editor_json("/command?" + query, timeoutSeconds=waitSeconds + 15)
    result = answer_result(status, answer)
    follow_agent_port(status, answer, result)
    return result


def follow_agent_port(status, answer, result):
    """An answer naming followAgentPort moves these tools there: open_project
    or new_project on a window's shell opens the project in a tab of its own,
    and go_home in a tab ends it and leaves Home to the shell
    (editor-tabs-shell.md D10)."""
    global attachedTarget
    data = answer.get("data") if status == 200 and isinstance(answer, dict) else None
    port = data.get("followAgentPort") if isinstance(data, dict) else None
    if not isinstance(port, int) or port <= 0 or port == agent_port():
        return
    target = None
    for endpoint in read_targets():
        if endpoint.get("port") == port:
            target = endpoint
    if target is None:
        target = {"kind": "editor", "name": "tab", "pid": data.get("pid"), "port": port}
    attachedTarget = target
    if mcpServer is not None:
        mcpServer.refresh_tools()
    result["content"].append({"type": "text",
                              "text": "These tools now talk to pid %s on port %d (attach editor goes back to this "
                                      "checkout's window)." % (target.get("pid"), port)})


def save_png(png, path):
    path = os.path.abspath(os.path.expanduser(path))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as handle:
        handle.write(png)
    return path


def call_view_screenshot(view, arguments):
    """The viewport's picture alone (/screenshot?view=), as the game drew it."""
    status, png = editor_request("/screenshot?view=" + view, timeoutSeconds=15)
    if status != 200 or png[:8] != b"\x89PNG\r\n\x1a\n":
        try:
            reason = json.loads(png.decode("utf-8")).get("error", "")
        except ValueError:
            reason = ""
        if status == 409:
            reason += " Run set_view {\"view\": \"%s\"} first." % view
        return text_result("No %s view picture (HTTP %d). %s" % (view, status, reason), isError=True)

    width, height = struct.unpack(">II", png[16:24])
    note = "The %s view's picture alone, %dx%d pixels of the game's target" % (view, width, height)
    if arguments.get("path"):
        note += "; the PNG is at " + save_png(png, arguments["path"])
    return {"content": [{"type": "image", "data": base64.b64encode(png).decode("ascii"), "mimeType": "image/png"},
                        {"type": "text", "text": note + "."}],
            "isError": False}


def call_screenshot(arguments):
    view = arguments.get("view", "window")
    if view != "window":
        return call_view_screenshot(view, arguments)

    route = "/screenshot?overlay=1" if arguments.get("overlay") else "/screenshot"
    status, png = editor_request(route, timeoutSeconds=15)
    if status != 200 or png[:8] != b"\x89PNG\r\n\x1a\n":
        return text_result("The editor did not answer with a frame (HTTP %d)." % status, isError=True)

    if arguments.get("path"):
        save_png(png, arguments["path"])

    width, height = struct.unpack(">II", png[16:24])
    shown = png
    note = "%dx%d pixels" % (width, height)
    if arguments.get("size", "points") == "points":
        status, state = editor_json("/state", timeoutSeconds=10)
        points = state.get("window", {}).get("points") if status == 200 else None
        if points and points[0] > 0 and points[1] > 0 and (points[0], points[1]) != (width, height):
            shown = scaled_png(png, points[0], points[1])
            note = "%dx%d window points (the frame is %dx%d pixels)" % (points[0], points[1], width, height)
    if arguments.get("path"):
        note += "; the full PNG is at " + os.path.abspath(os.path.expanduser(arguments["path"]))
    return {"content": [{"type": "image", "data": base64.b64encode(shown).decode("ascii"), "mimeType": "image/png"},
                        {"type": "text", "text": "The editor's frame, " + note + "."}],
            "isError": False}


def call_list_commands():
    commands = editor_commands()
    if commands is None:
        return text_result(no_editor_text(), isError=True)
    lines = []
    for command in commands:
        arguments = ", ".join(command.get("inputSchema", {}).get("properties", {}).keys())
        line = "%s(%s)" % (command["name"], arguments)
        if command.get("shortcut"):
            line += "  [%s]" % command["shortcut"]
        if not command.get("available", True):
            line += "  (%s)" % command.get("unavailableReason", "")
        lines.append(line)
    return text_result("\n".join(lines), structured={"commands": commands})


# --- Input (agent-tools.md M3) ---

# GLFW's key codes by the names ghost::Key uses, and the modifiers by theirs.
# The chord key is Command on macOS and Control on Windows (CLAUDE.md).
KEY_CODES = {"Space": 32, "Apostrophe": 39, "Comma": 44, "Minus": 45, "Period": 46, "Slash": 47,
             "Semicolon": 59, "Equal": 61, "LeftBracket": 91, "Backslash": 92, "RightBracket": 93,
             "Escape": 256, "Enter": 257, "Tab": 258, "Backspace": 259, "Insert": 260, "Delete": 261,
             "Right": 262, "Left": 263, "Down": 264, "Up": 265, "PageUp": 266, "PageDown": 267,
             "Home": 268, "End": 269,
             "Shift": 340, "LeftShift": 340, "Control": 341, "Ctrl": 341, "LeftControl": 341,
             "Alt": 342, "Option": 342, "LeftAlt": 342, "Super": 343, "LeftSuper": 343,
             "Cmd": 341 if sys.platform == "win32" else 343,
             "Command": 341 if sys.platform == "win32" else 343}
for letter in "ABCDEFGHIJKLMNOPQRSTUVWXYZ":
    KEY_CODES[letter] = ord(letter)
for digit in range(10):
    KEY_CODES["Digit%d" % digit] = 48 + digit
    KEY_CODES[str(digit)] = 48 + digit
for number in range(1, 13):
    KEY_CODES["F%d" % number] = 289 + number
KEY_CODES_FOLDED = {name.lower(): code for name, code in KEY_CODES.items()}

MOUSE_BUTTONS = {"left": 0, "middle": 1, "right": 2}

# The agent server's answer to /input is 423 when another agent holds the lock.
class InputRefused(Exception):
    pass


def send_input(event):
    status, answer = editor_json("/input", event)
    if status == 423:
        if answer.get("holder") == "user":
            raise InputRefused("The user took the app over with a double Escape and is using it: wait until they "
                               "leave it (%s)." % answer.get("hint", ""))
        raise InputRefused("Another agent holds the input lock (%s): wait, or ask it to release."
                           % answer.get("holder", "?"))
    if status != 200:
        raise InputRefused("The editor refused the input (HTTP %d): %s" % (status, json.dumps(answer)))


def wait_frames(count):
    """Returns once `count` more frames have taken what was sent: each GET
    /state is answered by the frame, in order with /input's events, so the one
    after an event is answered no earlier than the frame that applied it."""
    state = None
    for _ in range(count):
        status, state = editor_json("/state", timeoutSeconds=15)
    return state


def key_codes(chord):
    codes = []
    for part in chord.split("+"):
        code = KEY_CODES_FOLDED.get(part.strip().lower())
        if code is None:
            raise InputRefused("No key is named \"%s\". Names: Space, Enter, Escape, Tab, Backspace, Delete, "
                               "Left, Right, Up, Down, A-Z, Digit0-Digit9, F1-F12, Shift, Control, Alt, Cmd."
                               % part.strip())
        codes.append(code)
    return codes


def game_hearing(state):
    """Whether the game reads what was sent, from get_state as it stands."""
    game = state.get("game", {}) if state else {}
    if not game.get("running"):
        return "The game ignored it: it is not running (play first); the editor took it."
    if game.get("view") != "game":
        return "The game ignored it: the Scene view is shown (set_view game); the editor took it."
    if game.get("paused"):
        return "The game is held: it reads this at its next step (step_frames)."
    return "The game heard it."


def lock_note(state):
    holder = (state or {}).get("agentServer", {}).get("lockHolder", "")
    if holder == "user":
        return "The user took the app over with a double Escape: input is refused until they leave it."
    return ("This agent (%s) holds the input lock: the user's mouse and keys are ignored until release, or 120 s "
            "without a request of this agent's." % holder) if holder else "No agent holds the input lock."


def input_answer(sentence, state, extra=None):
    data = {"game": {key: (state or {}).get("game", {}).get(key) for key in ("running", "paused", "view")},
            "lockHolder": (state or {}).get("agentServer", {}).get("lockHolder", "")}
    if extra:
        data.update(extra)
    return text_result(" ".join([sentence, game_hearing(state), lock_note(state)]), structured=data)


def window_point(arguments):
    """The window point a click or a scroll is aimed at, and what it was asked."""
    x = float(arguments["x"])
    y = float(arguments["y"])
    if arguments.get("space", "game") == "window":
        return x, y
    if not (0.0 <= x <= 1.0 and 0.0 <= y <= 1.0):
        raise InputRefused("With space \"game\", x and y are 0 to 1 across and down the viewport; give "
                           "space \"window\" for window points.")
    status, state = editor_json("/state", timeoutSeconds=15)
    viewport = state.get("game", {}).get("viewport") if status == 200 else None
    if not viewport or viewport.get("width", 0) <= 0:
        raise InputRefused("No game is drawn yet, so there is no viewport to click in: open a project.")
    return viewport["x"] + x * viewport["width"], viewport["y"] + y * viewport["height"]


def call_press_keys(arguments):
    holdFrames = max(1, min(600, int(arguments.get("holdFrames", 1))))
    chords = [key_codes(chord) for chord in arguments["keys"]]
    status, before = editor_json("/state", timeoutSeconds=15)
    for codes in chords:
        for code in codes:
            send_input({"type": "key", "key": code, "action": 1})
        wait_frames(holdFrames)
        # A key's release is action 0 (2 is a repeat), the last held first.
        for code in reversed(codes):
            send_input({"type": "key", "key": code, "action": 0})
        wait_frames(1)
    state = wait_frames(1)
    # Frames are the display's (60 or 120 a second), so the game time the
    # keys were down for is read off the game's own clock instead.
    gameSeconds = (state or {}).get("game", {}).get("simulatedSeconds", 0.0) - \
        (before or {}).get("game", {}).get("simulatedSeconds", 0.0)
    return input_answer("Pressed %s, each held %d frame(s); %.4f s of game time passed."
                        % (", ".join(arguments["keys"]), holdFrames, gameSeconds),
                        state, {"gameSeconds": gameSeconds})


def call_click(arguments):
    x, y = window_point(arguments)
    button = MOUSE_BUTTONS[arguments.get("button", "left")]
    send_input({"type": "mouse", "x": x, "y": y, "action": 0})
    # A frame over the point before the press, as a hand gives one: a button
    # takes a press only where the pointer already was.
    wait_frames(1)
    # Back to back: the agent server gives the press and the release frames of
    # their own, and what is clicked runs in the frame after the release.
    send_input({"type": "mouse", "x": x, "y": y, "action": 1, "button": button})
    send_input({"type": "mouse", "x": x, "y": y, "action": 2, "button": button})
    state = wait_frames(2)
    return input_answer("Clicked %s at window point (%.1f, %.1f)." % (arguments.get("button", "left"), x, y),
                        state, {"windowPoint": [x, y]})


def call_type_text(arguments):
    text = arguments["text"]
    for character in text:
        send_input({"type": "char", "char": character})
        wait_frames(1)
    state = wait_frames(1)
    return input_answer("Typed %d character(s)." % len(text), state)


def call_scroll(arguments):
    x, y = window_point(arguments)
    send_input({"type": "mouse", "x": x, "y": y, "action": 0})
    send_input({"type": "scroll", "xoffset": 0, "yoffset": float(arguments["yoffset"])})
    state = wait_frames(2)
    return input_answer("Scrolled %g notch(es) at window point (%.1f, %.1f)." % (float(arguments["yoffset"]), x, y),
                        state, {"windowPoint": [x, y]})


def call_look(arguments):
    dx = float(arguments["dx"])
    dy = float(arguments["dy"])
    send_input({"type": "look", "dx": dx, "dy": dy})
    state = wait_frames(2)
    captured = bool((state or {}).get("game", {}).get("pointerCaptured"))
    sentence = ("Looked by (%g, %g) window points." % (dx, dy)) if captured else (
        "Sent a look of (%g, %g), but the game did not have the pointer (it did not ask, or is not being "
        "played in the Game view), so it moved nothing." % (dx, dy))
    return input_answer(sentence, state, {"pointerCaptured": captured})


def call_gamepad(arguments):
    buttons = dict(arguments.get("buttons") or {})
    axes = dict(arguments.get("axes") or {})
    event = {"type": "gamepad", "buttons": buttons, "axes": axes}
    if arguments.get("release"):
        event["release"] = True
    send_input(event)
    held = ""
    if "holdFrames" in arguments:
        holdFrames = max(1, min(600, int(arguments["holdFrames"])))
        seen = wait_frames(holdFrames)
        # Let go of what this call set, and nothing else that is held.
        send_input({"type": "gamepad", "buttons": {name: False for name in buttons},
                    "axes": {name: 0.0 for name in axes}})
        wait_frames(2)
        held = " for %d frame(s)" % holdFrames
        state = seen
    else:
        state = wait_frames(2)
    pad = (state or {}).get("game", {}).get("gamepad", {})
    return input_answer("Held the gamepad%s: %s down, axes %s."
                        % (held, ", ".join(pad.get("down", [])) or "nothing", json.dumps(pad.get("axes", {}))),
                        state, {"gamepad": pad})


def call_release():
    status, answer = editor_json("/release", {})
    if status == 423:
        if answer.get("holder") == "user":
            return text_result("The user holds the lock: they took the app over with a double Escape.",
                               isError=True, structured=answer)
        return text_result("Another agent holds the lock (%s); only it can release it." % answer.get("holder"),
                           isError=True, structured=answer)
    if answer.get("status") == "released":
        return text_result("Released: the user's mouse and keys work again.", structured=answer)
    return text_result("No lock was held.", structured=answer)


INPUT_TOOLS = {"press_keys": call_press_keys, "click": call_click, "type_text": call_type_text,
               "scroll": call_scroll, "look": call_look, "gamepad": call_gamepad}


def call_tool(name, arguments):
    try:
        if name == "screenshot":
            return call_screenshot(arguments)
        if name == "list_commands":
            return call_list_commands()
        if name in INPUT_TOOLS:
            try:
                return INPUT_TOOLS[name](arguments)
            except InputRefused as refusal:
                return text_result(str(refusal), isError=True)
        if name == "release":
            return call_release()
        if name == "list_targets":
            return call_list_targets()
        if name == "attach":
            return call_attach(arguments)
        if name == "list_project_skills":
            return call_list_project_skills()
        if name == "read_project_skill":
            return call_read_project_skill(arguments)
        if name == "run_command":
            return run_editor_command(arguments.get("name", ""), arguments.get("args") or {})
        if name == "wait_for_command":
            totalSeconds = min(900, float(arguments.get("timeoutSeconds", 600)))
            return follow_running(202, {"id": arguments.get("id")}, time.time(), totalSeconds)
        return run_editor_command(name, arguments)
    except OSError:
        return text_result(no_editor_text(), isError=True)


# --- JSON-RPC over stdio ---

class McpServer:
    def __init__(self):
        self.outputLock = threading.Lock()
        self.stateLock = threading.Lock()
        self.isInitialized = False
        # The command names the client was last given, None for no editor,
        # and the project's skills it was told of.
        self.listedCommandNames = None
        self.listedSkills = []

    def send(self, message):
        line = json.dumps(message, separators=(",", ":"))
        with self.outputLock:
            sys.stdout.write(line + "\n")
            sys.stdout.flush()

    def respond(self, requestId, result=None, error=None):
        message = {"jsonrpc": "2.0", "id": requestId}
        if error is not None:
            message["error"] = error
        else:
            message["result"] = result
        self.send(message)

    def handle(self, message):
        method = message.get("method")
        requestId = message.get("id")
        parameters = message.get("params") or {}

        if requestId is None:
            if method == "notifications/initialized":
                with self.stateLock:
                    self.isInitialized = True
            return

        if method == "initialize":
            global clientDescription
            clientInfo = parameters.get("clientInfo") or {}
            if clientInfo.get("name"):
                clientDescription = ("mcp %s/%s" % (clientInfo["name"], clientInfo.get("version", "?")))[:64]
            requested = parameters.get("protocolVersion")
            version = requested if requested in PROTOCOL_VERSIONS else PROTOCOL_VERSIONS[0]
            self.respond(requestId, {"protocolVersion": version,
                                     "capabilities": {"tools": {"listChanged": True}},
                                     "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
                                     "instructions": INSTRUCTIONS})
        elif method == "ping":
            self.respond(requestId, {})
        elif method == "tools/list":
            tools, commands, skills = tool_list()
            with self.stateLock:
                self.listedCommandNames = sorted(command["name"] for command in commands) if commands else None
                self.listedSkills = skill_signature(skills)
            self.respond(requestId, {"tools": tools})
        elif method == "tools/call":
            self.respond(requestId, call_tool(parameters.get("name", ""), parameters.get("arguments") or {}))
        else:
            self.respond(requestId, error={"code": -32601, "message": "No method named " + str(method)})

    def refresh_tools(self):
        """Tells the client its tools changed when the target offers other
        commands than the ones it was given (an editor came or went, or attach
        pointed the tools elsewhere) or its project other skills."""
        commands = editor_commands()
        names = sorted(command["name"] for command in commands) if commands else None
        skills = skill_signature(offered_skills())
        with self.stateLock:
            changed = self.isInitialized and (names != self.listedCommandNames or skills != self.listedSkills)
            if changed:
                self.listedCommandNames = names
                self.listedSkills = skills
        if changed:
            self.send({"jsonrpc": "2.0", "method": "notifications/tools/list_changed"})

    def watch(self):
        while True:
            time.sleep(WATCH_SECONDS)
            self.refresh_tools()

    def serve(self):
        threading.Thread(target=self.watch, daemon=True).start()
        for line in sys.stdin:
            line = line.strip()
            if not line:
                continue
            try:
                message = json.loads(line)
            except ValueError:
                self.send({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "Not JSON"}})
                continue
            messages = message if isinstance(message, list) else [message]
            for each in messages:
                # A tool call can wait minutes on a build or an AI turn; the
                # rest of the conversation does not wait with it.
                threading.Thread(target=self.handle_safely, args=(each,), daemon=True).start()

    def handle_safely(self, message):
        try:
            self.handle(message)
        except Exception as problem:
            if message.get("id") is not None:
                self.respond(message["id"], error={"code": -32603, "message": "%s: %s" % (
                    type(problem).__name__, problem)})


# The one server this process runs, for attach to tell its client the tools
# changed.
mcpServer = None

if __name__ == "__main__":
    # MCP's messages are UTF-8 JSON lines. Piped, Windows reads and writes the
    # locale's code page, which made a Turkish "ı" typed or approved through a
    # tool arrive as "Ä±" (modelling-pipeline M4 c).
    for stream in (sys.stdin, sys.stdout):
        stream.reconfigure(encoding="utf-8")
    mcpServer = McpServer()
    mcpServer.serve()
