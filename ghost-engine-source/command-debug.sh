#!/bin/bash
set -e

# Runs an editor command through the running development build's agent server
# (127.0.0.1, at this checkout's port), and prints its answer
# (editor-commands.md). A command needs no screenshot, no click and no key
# code, and it never takes the lock, so the user's input stays theirs.
#
#   command-debug.sh --list                       every command, its keys and whether it can run now
#   command-debug.sh --state                      what get_state answers
#   command-debug.sh focus_selection              a command without arguments
#   command-debug.sh select_object '{"object":"Teapot Body"}'
#
# Exits 0 when the command did it, 2 when it answered that it could not
# (ok: false), and 1 when the request itself failed (no editor, a bad
# argument, no such command, another agent's lock).

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

# The editor built in this checkout, on the port run-debug.sh gave it;
# GHOST_AGENT_PORT reaches another one.
PORT_FILE="ghost-engine-workspace/work/agent-port"
AGENT_PORT="${GHOST_AGENT_PORT:-$(tr -d '[:space:]' < "$PORT_FILE" 2>/dev/null || true)}"
SERVER="http://127.0.0.1:${AGENT_PORT:-9090}"
# Every request names its agent (AgentServer.h); set GHOST_AGENT to be told
# apart in the log.
AGENT_NAME="${GHOST_AGENT:-command-debug}"

if [ $# -lt 1 ]; then
    sed -n '3,17p' "$0" | sed 's/^# \{0,1\}//'
    exit 1
fi

pretty()
{
    python3 -c 'import json, sys; print(json.dumps(json.load(sys.stdin), indent=2, ensure_ascii=False))'
}

case "$1" in
    --list)
        curl -s --fail-with-body --max-time 10 -H "X-Ghost-Agent: $AGENT_NAME" "$SERVER/commands" |
            python3 -c '
import json, sys
for command in json.load(sys.stdin)["commands"]:
    arguments = ", ".join(command["inputSchema"].get("properties", {}).keys())
    state = "" if command["available"] else "  (" + command["unavailableReason"] + ")"
    keys = "  [" + command["shortcut"] + "]" if command["shortcut"] else ""
    print(command["name"] + "(" + arguments + ")" + keys + state)'
        exit 0
        ;;
    --state)
        curl -s --fail-with-body --max-time 10 -H "X-Ghost-Agent: $AGENT_NAME" "$SERVER/state" | pretty
        exit 0
        ;;
esac

NAME="$1"
ARGUMENTS="${2:-}"
if [ -z "$ARGUMENTS" ]; then
    ARGUMENTS="{}"
fi
BODY="{\"name\":\"$NAME\",\"args\":$ARGUMENTS}"

# A command that takes time answers when it is done, so the timeout is the
# server's (60 s) plus room for the answer to arrive.
RESPONSE_FILE="$(mktemp)"
trap 'rm -f "$RESPONSE_FILE"' EXIT
STATUS="$(curl -s --max-time 70 -o "$RESPONSE_FILE" -w '%{http_code}' -H "X-Ghost-Agent: $AGENT_NAME" \
    -H "Content-Type: application/json" -d "$BODY" "$SERVER/command" || true)"

if [ "$STATUS" = "000" ] || [ -z "$STATUS" ]; then
    echo "No agent server on $SERVER. Is the app running?"
    echo "  ./ghost-engine-source/run-debug.sh"
    exit 1
fi

pretty < "$RESPONSE_FILE"
if [ "$STATUS" != "200" ]; then
    exit 1
fi
if python3 -c 'import json, sys; sys.exit(0 if json.load(open(sys.argv[1]))["ok"] else 2)' "$RESPONSE_FILE"; then
    exit 0
else
    exit 2
fi
