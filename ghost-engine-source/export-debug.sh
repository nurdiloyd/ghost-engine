#!/bin/bash
set -e

# Builds the development bundle. The Debug tree is configured on first use and
# whenever --reconfigure is passed; after that the script only builds.
#
#   export-debug.sh                 configure if needed, then build
#   export-debug.sh --reconfigure   re-run the configure step first
#
# --reconfigure is what a new .cpp/.mm needs: both modules collect their sources
# with file(GLOB ...), which is evaluated at configure time, so a file added
# after the last configure is invisible to the build until then. It is also the
# fix when the active macOS SDK changed (see macos-sdk.sh).

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

BUILD_DIR="ghost-engine-source/cache/ghost-engine"

# Picking the SDK is subtle enough to keep in a file of its own; see macos-sdk.sh.
source "$SCRIPT_DIR/macos-sdk.sh"

RECONFIGURE=0
for argument in "$@"; do
    case "$argument" in
        --reconfigure)
            RECONFIGURE=1
            ;;
        *)
            echo "export-debug.sh: unknown argument '$argument' (only --reconfigure is accepted)"
            exit 1
            ;;
    esac
done

# BendGUI is in a git submodule: a fresh clone or a new worktree has an empty
# project-gui until it is fetched, at the commit this checkout names.
if [ ! -f project-gui/bend-gui-source/CMakeLists.txt ]; then
    echo "Fetching BendGUI (git submodule update --init)..."
    git submodule update --init --recursive
fi

if [ ! -f "$BUILD_DIR/CMakeCache.txt" ] || [ "$RECONFIGURE" = 1 ]; then
    MACOS_SDK="$(DetectMacosSdk)"
    SDK_ARGS=()
    if [ -n "$MACOS_SDK" ]; then
        echo "Using macOS SDK: $MACOS_SDK"
        SDK_ARGS=(-DCMAKE_OSX_SYSROOT="$MACOS_SDK")
    else
        echo "WARNING: could not detect a macOS SDK, letting CMake pick one"
    fi

    # Neither argument is decoration: CMAKE_OSX_SYSROOT keeps the build off the
    # CommandLineTools SDK, which breaks linking against every system framework;
    # CMAKE_POLICY_VERSION_MINIMUM is what lets glm 0.9.9.8 configure at all.
    echo "Configuring Debug build..."
    cmake -S . -B "$BUILD_DIR" \
        -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        "${SDK_ARGS[@]}"
fi

cmake --build "$BUILD_DIR" -j "$(sysctl -n hw.ncpu)"
