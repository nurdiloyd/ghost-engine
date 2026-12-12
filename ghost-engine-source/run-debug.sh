#!/bin/bash
set -e

# Runs the newest development bundle. The build names each bundle after its build
# number, so there is no fixed path to open; this finds the current one.
#
# Each checkout runs an editor of its own, so several can run side by side: the
# main checkout and every git worktree. This script only ever stops the editor
# built in THIS checkout, and gives the checkout an agent server port of its
# own the first time it runs here (see "Agent port" below).

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

APP_NAME="GE"
DEBUG_MARKER=" - Dev"
BUNDLE_DIR="$(pwd -P)/ghost-engine-workspace/export"
# Where development bundles went before (Desktop/project-engine/exports until
# 2026-12-06): one there is still run until the checkout's next build sweeps it
# away.
FORMER_BUNDLE_DIR="$HOME/Desktop/project-engine/exports"

# Every checkout's development bundle is moved to its own ghost-engine-workspace/export, a worktree's with
# its folder's name after the marker (the engine's CMakeLists, GHOST_CHECKOUT_TAG):
# ".claude/worktrees/sands" builds "GE 12 - Dev (sands).app", and a sibling from
# before, "../project-engine-sands", the same, less the main checkout's name and
# a dash before it.
CHECKOUT_TAG=""
if [ ! -d .git ]; then
    CHECKOUT_NAME="$(basename "$(pwd -P)")"
    # A worktree's .git is a file: "gitdir: <main checkout>/.git/worktrees/<name>".
    MAIN_CHECKOUT_NAME="$(sed -n 's|^gitdir: .*[/\\]\([^/\\]*\)[/\\]\.git[/\\]worktrees[/\\].*|\1|p' .git | head -n 1)"
    if [ -n "$MAIN_CHECKOUT_NAME" ] && [ "${CHECKOUT_NAME#"$MAIN_CHECKOUT_NAME-"}" != "$CHECKOUT_NAME" ] \
        && [ -n "${CHECKOUT_NAME#"$MAIN_CHECKOUT_NAME-"}" ]; then
        CHECKOUT_NAME="${CHECKOUT_NAME#"$MAIN_CHECKOUT_NAME-"}"
    fi
    CHECKOUT_TAG=" ($CHECKOUT_NAME)"
fi
BUNDLE_SUFFIX="$DEBUG_MARKER$CHECKOUT_TAG"

# Bundles are named "GE <number> - Dev.app"; pick the highest number,
# which sorting the names alphabetically would get wrong past nine.
NEWEST_APP=""
NEWEST_VERSION=-1
for candidate in "$BUNDLE_DIR/$APP_NAME "*"$BUNDLE_SUFFIX.app" "$FORMER_BUNDLE_DIR/$APP_NAME "*"$BUNDLE_SUFFIX.app"; do
    if [ ! -d "$candidate" ]; then
        continue
    fi

    candidateVersion="$(basename "$candidate" .app)"
    candidateVersion="${candidateVersion#"$APP_NAME "}"
    candidateVersion="${candidateVersion%"$BUNDLE_SUFFIX"}"
    case "$candidateVersion" in
        ''|*[!0-9]*)
            continue
            ;;
    esac

    if [ "$candidateVersion" -gt "$NEWEST_VERSION" ]; then
        NEWEST_VERSION="$candidateVersion"
        NEWEST_APP="$candidate"
    fi
done

if [ -z "$NEWEST_APP" ]; then
    echo "No development build in $BUNDLE_DIR - build one first:"
    echo "  ./ghost-engine-source/export-debug.sh"
    exit 1
fi

# Every numbered bundle carries the SAME executable name inside it — "GE -
# Dev" — so killing by the bundle's name matched nothing and every
# run left the previous build alive. Two instances then fight over the agent
# server's port, and whichever bound it first is the one a screenshot or an
# /input click actually reaches, which is the worst possible way to verify a
# change. Match the bundle path instead, and take every numbered build with it.
#
# Only this checkout's bundles, by the tag in their name, so the editors other
# worktrees are running are left alone; and the ones from before, which ran
# from this checkout's ghost-engine-workspace/exports. The paths are escaped
# because pkill reads a regular expression, and a path may hold a dot.
EscapeForPattern()
{
    printf '%s' "$1" | sed 's/[][\.*^$(){}?+|]/\\&/g'
}
ESCAPED_BUNDLES="$(EscapeForPattern "$(cd "$BUNDLE_DIR" && pwd -P)/$APP_NAME ")[0-9]+$(EscapeForPattern "$BUNDLE_SUFFIX")"
ESCAPED_FORMER="$(EscapeForPattern "$(pwd -P)/ghost-engine-workspace/exports/")[^/]*"
RUNNING_PATTERN="($ESCAPED_BUNDLES|$ESCAPED_FORMER)\.app/Contents/MacOS/"
pkill -f "$RUNNING_PATTERN" 2>/dev/null || true

# LaunchServices still knows about the dying process for a moment; opening the
# bundle in that window fails with error -600, so wait for it to go away first.
for waitAttempt in 1 2 3 4 5 6 7 8 9 10; do
    if pgrep -f "$RUNNING_PATTERN" > /dev/null; then
        sleep 0.5
    else
        break
    fi
done

# Agent port. The editor's agent server listens on the port its workspace names
# in work/agent-port (Constants::AgentPortFile), 9090 when it names none.
# The main checkout takes 9090; a worktree takes the lowest port from 9091 that
# no other checkout of this repository has claimed, once, and keeps it.
DATA_DIR="ghost-engine-workspace"
PORT_FILE="$DATA_DIR/work/agent-port"
# Where a workspace from before kept it: the editor moves the rest when it
# opens the workspace (Constants::MoveUpFormerDebugData), but this script
# reads the port first.
FORMER_PORT_FILES=("$DATA_DIR/debug-data/work/agent-port" "$DATA_DIR/debug-data/agent-port")
mkdir -p "$DATA_DIR/work"
for formerPortFile in "${FORMER_PORT_FILES[@]}"; do
    if [ ! -s "$PORT_FILE" ] && [ -s "$formerPortFile" ]; then
        mv "$formerPortFile" "$PORT_FILE"
    fi
done
GIT_DIR_PATH="$(cd "$(git rev-parse --git-dir)" && pwd -P)"
GIT_COMMON_PATH="$(cd "$(git rev-parse --git-common-dir)" && pwd -P)"
MAIN_CHECKOUT="$(git worktree list --porcelain | sed -n 's/^worktree //p' | head -n 1)"
if [ ! -s "$PORT_FILE" ]; then
    if [ "$GIT_DIR_PATH" = "$GIT_COMMON_PATH" ]; then
        echo 9090 > "$PORT_FILE"
    else
        CLAIMED_PORTS=" 9090 "
        while IFS= read -r otherCheckout; do
            otherPortFile="$otherCheckout/$PORT_FILE"
            for formerPortFile in "${FORMER_PORT_FILES[@]}"; do
                if [ ! -s "$otherPortFile" ]; then
                    otherPortFile="$otherCheckout/$formerPortFile"
                fi
            done
            if [ "$otherCheckout" != "$(pwd -P)" ] && [ -s "$otherPortFile" ]; then
                CLAIMED_PORTS="$CLAIMED_PORTS$(tr -d '[:space:]' < "$otherPortFile") "
            fi
        done < <(git worktree list --porcelain | sed -n 's/^worktree //p')
        candidatePort=9091
        while [[ "$CLAIMED_PORTS" == *" $candidatePort "* ]]; do
            candidatePort=$((candidatePort + 1))
        done
        echo "$candidatePort" > "$PORT_FILE"
        echo "This worktree's agent server port is $candidatePort ($PORT_FILE)."
    fi
fi
AGENT_PORT="$(tr -d '[:space:]' < "$PORT_FILE")"

# A new worktree has an empty workspace, so its editor has no API key and its
# chat, /exec included, cannot reach Claude. Its key is the main checkout's, so
# a worktree without one of its own is given a copy.
# Either may still keep it where a workspace from before did, in debug-data/.
KEY_FILE="$DATA_DIR/work/anthropic_api_key.txt"
KEY_FILES=("$KEY_FILE" "$DATA_DIR/debug-data/work/anthropic_api_key.txt" "$DATA_DIR/debug-data/anthropic_api_key.txt")
HAS_KEY=0
MAIN_KEY_FILE=""
for candidateKeyFile in "${KEY_FILES[@]}"; do
    if [ -s "$candidateKeyFile" ]; then
        HAS_KEY=1
    fi
    if [ -z "$MAIN_KEY_FILE" ] && [ -s "$MAIN_CHECKOUT/$candidateKeyFile" ]; then
        MAIN_KEY_FILE="$MAIN_CHECKOUT/$candidateKeyFile"
    fi
done
if [ "$GIT_DIR_PATH" != "$GIT_COMMON_PATH" ] && [ "$HAS_KEY" = 0 ] && [ -n "$MAIN_KEY_FILE" ]; then
    cp "$MAIN_KEY_FILE" "$KEY_FILE"
    chmod 600 "$KEY_FILE"
    echo "Copied the API key from the main checkout into $KEY_FILE."
fi

# -n: another checkout's editor is the same application to LaunchServices, and
# a plain open would bring that one to the front instead of starting this one.
echo "Opening $NEWEST_APP (agent server on 127.0.0.1:$AGENT_PORT)"
open -n "$NEWEST_APP"
