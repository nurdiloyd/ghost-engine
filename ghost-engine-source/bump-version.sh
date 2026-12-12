#!/bin/bash
set -e

# Stamps the number version.txt holds into the bundle that was just built and
# renames the bundle after it, replacing the previously numbered one. It never
# steps the number: next-version.py does, before the build that is to carry it,
# and a build at the same number again replaces the bundle that number named.
# Called as a post-build step. Given a destination
# (the checkout's ghost-engine-workspace/export, for the development bundle),
# the numbered bundle is moved there and the previous one is replaced there.
# Given a former destination (Desktop/project-engine/exports, where development
# bundles went before), the numbered bundles of the same name are swept from it
# too.
#
#   bump-version.sh <path to the .app that was just built> [destination folder] [former destination folder]

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
VERSION_FILE="$SCRIPT_DIR/version.txt"
PLIST_BUDDY="/usr/libexec/PlistBuddy"

BUNDLE_PATH="$1"
DESTINATION_DIR="$2"
FORMER_DESTINATION_DIR="$3"
if [ -z "$BUNDLE_PATH" ]; then
    echo "bump-version.sh: no bundle given"
    exit 1
fi

# The number is the first line (the branch line below it is next-version.py's).
CURRENT_VERSION="$(head -n 1 "$VERSION_FILE" 2>/dev/null | tr -d '[:space:]')"
case "$CURRENT_VERSION" in
    ''|*[!0-9]*)
        echo "bump-version.sh: version.txt does not hold a whole number ('$CURRENT_VERSION')"
        exit 1
        ;;
esac

SetPlistValue()
{
    local plistKey="$1"
    local plistValue="$2"

    "$PLIST_BUDDY" -c "Add :$plistKey string \"$plistValue\"" "$BUNDLE_PATH/Contents/Info.plist" >/dev/null 2>&1 \
        || "$PLIST_BUDDY" -c "Set :$plistKey $plistValue" "$BUNDLE_PATH/Contents/Info.plist"
}

# CMake wrote the number that was current when the build tree was configured, so
# the freshly built bundle is stamped again here.
SetPlistValue CFBundleShortVersionString "$CURRENT_VERSION"
SetPlistValue CFBundleVersion "$CURRENT_VERSION"
SetPlistValue CFBundleLongVersionString "$CURRENT_VERSION"

# And in the resources, where the editor reads it to show in its settings
# (Constants::BuildVersion), as on Windows, which has no Info.plist.
if [ -d "$BUNDLE_PATH/Contents/Resources" ]; then
    printf '%s\n' "$CURRENT_VERSION" > "$BUNDLE_PATH/Contents/Resources/build-version.txt"
fi

# The number is part of the name as well, so the bundle says which build it is
# before it is opened: "GE 7 - Dev.app", "Ghost Engine 6.app". The
# previous one goes; they are output, not history.
DEBUG_MARKER=" - Dev"
BUNDLE_DIR="$(cd "$(dirname "$BUNDLE_PATH")" && pwd -P)"
BUNDLE_BASE="$(basename "$BUNDLE_PATH" .app)"
if [ -n "$DESTINATION_DIR" ]; then
    mkdir -p "$DESTINATION_DIR"
    BUNDLE_DIR="$(cd "$DESTINATION_DIR" && pwd -P)"
fi

case "$BUNDLE_BASE" in
    *"$DEBUG_MARKER"*)
        # The number goes in front of the marker, not after it, and a worktree's
        # name after it stays where it is: "GE 12 - Dev (sands)".
        NAME_PREFIX="${BUNDLE_BASE%%"$DEBUG_MARKER"*} "
        NAME_SUFFIX="$DEBUG_MARKER${BUNDLE_BASE#*"$DEBUG_MARKER"}"
        ;;
    *)
        NAME_PREFIX="$BUNDLE_BASE "
        NAME_SUFFIX=""
        ;;
esac

VERSIONED_PATH="$BUNDLE_DIR/$NAME_PREFIX$CURRENT_VERSION$NAME_SUFFIX.app"

SWEPT_DIRS=("$BUNDLE_DIR")
if [ -n "$FORMER_DESTINATION_DIR" ] && [ -d "$FORMER_DESTINATION_DIR" ]; then
    SWEPT_DIRS+=("$FORMER_DESTINATION_DIR")
fi
for sweptDir in "${SWEPT_DIRS[@]}"; do
    for candidate in "$sweptDir/$NAME_PREFIX"*"$NAME_SUFFIX.app"; do
        if [ ! -d "$candidate" ]; then
            continue
        fi

        # Only "<prefix><number><suffix>.app": the release sweep must not reach
        # "GE 4 - Dev.app", the main checkout's a worktree's, and the
        # other way round.
        candidateNumber="$(basename "$candidate" .app)"
        candidateNumber="${candidateNumber#"$NAME_PREFIX"}"
        candidateNumber="${candidateNumber%"$NAME_SUFFIX"}"
        case "$candidateNumber" in
            ''|*[!0-9]*)
                continue
                ;;
        esac

        rm -rf "$candidate"
    done
done

rm -rf "$VERSIONED_PATH"
mv "$BUNDLE_PATH" "$VERSIONED_PATH"

echo "Build version $CURRENT_VERSION"
