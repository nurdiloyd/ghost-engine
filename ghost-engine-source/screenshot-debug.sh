#!/bin/bash
set -e

# Saves a screenshot of the running development build through its agent server
# (127.0.0.1, at this checkout's port), waiting for the server to come up first so it can follow
# run-debug.sh directly.
#
#   screenshot-debug.sh                 writes ghost-engine-workspace/work/screenshots/<timestamp>.png
#   screenshot-debug.sh <output.png>    writes the given file
#   screenshot-debug.sh --overlay [..]  with what the editor draws over the frame for the
#                                       user (the activity glow, the agent cursor, the status
#                                       dot), as the window shows it; without, the frame alone
#   screenshot-debug.sh --game [..]     the Game view's picture alone, as the game drew it
#                                       (no panels, cards or rounded corners), at the game
#                                       target's pixels; refused while the Scene view is shown
#
# The image is the framebuffer, so on a Retina display it is twice the window
# size in each direction; /input coordinates are in window points, not these
# pixels. The server only exists while the app is running.

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

QUERY=""
if [ "${1:-}" = "--overlay" ]; then
    QUERY="?overlay=1"
    shift
elif [ "${1:-}" = "--game" ]; then
    QUERY="?view=game"
    shift
fi

# The editor built in this checkout, on the port run-debug.sh gave it;
# GHOST_AGENT_PORT reaches another one.
PORT_FILE="ghost-engine-workspace/work/agent-port"
AGENT_PORT="${GHOST_AGENT_PORT:-$(tr -d '[:space:]' < "$PORT_FILE" 2>/dev/null || true)}"
SERVER="http://127.0.0.1:${AGENT_PORT:-9090}"
# Every request names its agent (AgentServer.h). A screenshot only reads, so it
# is served whoever holds the lock; set GHOST_AGENT to be told apart in the log.
AGENT_NAME="${GHOST_AGENT:-screenshot-debug}"
OUTPUT="${1:-ghost-engine-workspace/work/screenshots/$(date +%Y%m%d-%H%M%S).png}"
WAIT_SECONDS=30

mkdir -p "$(dirname "$OUTPUT")"

# /screenshot blocks until the render loop serves it, so every request carries a
# timeout; a window that is not rendering must not hang the caller forever.
for attempt in $(seq 1 "$WAIT_SECONDS"); do
    if curl -s --max-time 3 -H "X-Ghost-Agent: $AGENT_NAME" -o "$OUTPUT" "$SERVER/screenshot$QUERY" && [ -s "$OUTPUT" ]; then
        break
    fi

    if [ "$attempt" -eq "$WAIT_SECONDS" ]; then
        echo "No agent server on $SERVER after $WAIT_SECONDS s. Is the app running?"
        echo "  ./ghost-engine-source/run-debug.sh"
        rm -f "$OUTPUT"
        exit 1
    fi

    sleep 1
done

if [ "$(head -c 8 "$OUTPUT" | xxd -p)" != "89504e470d0a1a0a" ]; then
    echo "The server answered, but not with a PNG: $(head -c 400 "$OUTPUT")"
    rm -f "$OUTPUT"
    exit 1
fi

DIMENSIONS="$(sips -g pixelWidth -g pixelHeight "$OUTPUT" | awk '/pixelWidth/ { width = $2 } /pixelHeight/ { height = $2 } END { print width "x" height }')"
echo "Saved $OUTPUT ($DIMENSIONS pixels)"
