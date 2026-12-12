"""PreToolUse hook (Edit|Write|MultiEdit): refuses edits to vendored code.

Claude Code hands the tool call as JSON on stdin; exit code 2 blocks the call
and feeds stderr back to the agent. See CLAUDE.md "Conventions".

It is Python rather than bash so that it runs the same on macOS and Windows
(windows-port.md D9): the path is read as a Windows path, which accepts both
separators, turned into a forward-slash one and lower-cased, because NTFS and
APFS are both case-insensitive. Input that is not JSON is searched as it
stands; JSON without a file path is let through, as the bash hook did.
"""

import json
import sys
from pathlib import PureWindowsPath

VENDORED_MARKERS = (
    "ghost-engine-source/src/plugins/",
    "ghost-engine-source/src/editor/plugins/",
    "project-gui/bend-gui-source/src/stb/",
)


def _file_path(standardInput):
    text = standardInput.decode("utf-8", errors="replace")
    try:
        toolCall = json.loads(text)
    except ValueError:
        # Not JSON (a shell's echo can halve the backslashes of a Windows path):
        # the raw text is searched instead, so a vendored path is still refused.
        return text.strip()
    try:
        return str(toolCall.get("tool_input", {}).get("file_path", "") or "")
    except AttributeError:
        return ""


def main():
    filePath = _file_path(sys.stdin.buffer.read())
    normalisedPath = PureWindowsPath(filePath).as_posix().lower()
    for marker in VENDORED_MARKERS:
        if marker in normalisedPath:
            message = ("Refusing to edit vendored code: " + filePath
                       + " (glad, httplib, stb are never edited in place; see CLAUDE.md)\n")
            sys.stderr.buffer.write(message.encode("utf-8"))
            sys.stderr.flush()
            return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
