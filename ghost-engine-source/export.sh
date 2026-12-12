#!/bin/bash
set -e

# Packages a distributable build of Ghost Engine into archive/releases as a signed
# "Ghost Engine <n>.app" (and its zip, when notarized).
#
# The development build is left alone. The release is configured in its own build
# tree and written to a staging folder (GHOST_ENGINE_OUTPUT_DIR), so the
# "GE <n> - Dev.app" the Debug tree moves to the checkout's ghost-engine-workspace/export is never touched.
#
# Overridable from the environment:
#   EXPORT_VERSION             overrides the build number the build just produced
#   EXPORT_DEPLOYMENT_TARGET   oldest macOS the export runs on
#   EXPORT_ARCHITECTURES       e.g. "arm64;x86_64" for a universal build
#   EXPORT_IDENTIFIER          bundle identifier
#   EXPORT_SIGN_IDENTITY       codesign identity; "-" (the default) signs ad hoc,
#                              "Developer ID Application: <name> (<team>)" signs
#                              with the hardened runtime for distribution
#   EXPORT_NOTARY_PROFILE      a notarytool keychain profile; when set, the signed
#                              app is notarized, stapled and zipped
#   EXPORT_SPARKLE_PUBLIC_KEY  the public half of the key updates are signed with
#                              (Sparkle's generate_keys --account ghost-engine
#                              prints it); by default Ghost Engine's own, and ""
#                              makes an export that never checks for updates
#   EXPORT_FEED_URL            the appcast the export reads (auto-update.md D1)

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

APP_NAME="Ghost Engine"
DEPLOYMENT_TARGET="${EXPORT_DEPLOYMENT_TARGET:-26.0}"
ARCHITECTURES="${EXPORT_ARCHITECTURES:-}"
BUNDLE_IDENTIFIER="${EXPORT_IDENTIFIER:-com.nurdigames.ghostengine}"
SIGN_IDENTITY="${EXPORT_SIGN_IDENTITY:--}"
NOTARY_PROFILE="${EXPORT_NOTARY_PROFILE:-}"
ENTITLEMENTS="$SCRIPT_DIR/export.entitlements"
# The public half of the key publish-release.sh signs every update with; the
# private half is in the developer's keychain (auto-update.md D6).
SPARKLE_PUBLIC_KEY="${EXPORT_SPARKLE_PUBLIC_KEY-WBcNsbaYdc7nTJcdBvQYN8DOy4wWPYAGpbcYarJa4QU=}"
FEED_URL="${EXPORT_FEED_URL:-https://nurdiloyd.github.io/ghost-engine-releases/appcast.xml}"

# Notarization takes only a Developer ID signature, and fails minutes into the
# upload otherwise; refuse before the build instead.
if [ -n "$NOTARY_PROFILE" ] && [[ "$SIGN_IDENTITY" != "Developer ID Application"* ]]; then
    echo "ERROR: EXPORT_NOTARY_PROFILE needs EXPORT_SIGN_IDENTITY to be a \"Developer ID Application\" identity."
    exit 1
fi
if [ "$SIGN_IDENTITY" != "-" ] && ! security find-identity -v -p codesigning | grep -qF "\"$SIGN_IDENTITY\""; then
    echo "ERROR: no valid codesigning identity \"$SIGN_IDENTITY\" in the keychain:"
    security find-identity -v -p codesigning
    exit 1
fi

BUILD_DIR="ghost-engine-source/cache/ghost-engine-release"
STAGE_DIR="$PWD/$BUILD_DIR/stage"
EXPORT_DIR="archive/releases"
DEBUG_DEPS_DIR="$PWD/ghost-engine-source/cache/ghost-engine/_deps"
PLIST_BUDDY="/usr/libexec/PlistBuddy"

# Picking the SDK is subtle enough to keep in a file of its own; see macos-sdk.sh.
source "$SCRIPT_DIR/macos-sdk.sh"

MACOS_SDK="$(DetectMacosSdk)"
SDK_ARGS=()
if [ -n "$MACOS_SDK" ]; then
    echo "Using macOS SDK: $MACOS_SDK"
    SDK_ARGS=(-DCMAKE_OSX_SYSROOT="$MACOS_SDK")
else
    echo "WARNING: could not detect a macOS SDK, letting CMake pick one"
fi

ARCH_ARGS=()
if [ -n "$ARCHITECTURES" ]; then
    ARCH_ARGS=(-DCMAKE_OSX_ARCHITECTURES="$ARCHITECTURES")
fi

# The debug tree has already downloaded every FetchContent dependency; point the
# release tree at those sources so an export does not re-clone them. Only the
# sources are shared, each build tree still compiles its own objects.
DEPS_ARGS=()
for dependency in entt:ENTT json:JSON glm:GLM glfw:GLFW sparkle:SPARKLE; do
    dependencyDir="$DEBUG_DEPS_DIR/${dependency%%:*}-src"
    if [ -d "$dependencyDir" ]; then
        DEPS_ARGS+=(-DFETCHCONTENT_SOURCE_DIR_${dependency##*:}="$dependencyDir")
    fi
done

echo "Configuring release build (deployment target $DEPLOYMENT_TARGET)..."
cmake -S . -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$DEPLOYMENT_TARGET" \
    -DGHOST_ENGINE_OUTPUT_DIR="$STAGE_DIR" \
    "${SDK_ARGS[@]}" "${ARCH_ARGS[@]}" "${DEPS_ARGS[@]}"

# Build from scratch every time: the staged bundle is reused between runs, and a
# stale file left in Contents/Resources would ship with the export.
rm -rf "$STAGE_DIR"
# A release is a new number: stepped here, before the build that carries it
# (a build never steps it).
python3 ghost-engine-source/next-version.py
cmake --build "$BUILD_DIR" -j "$(sysctl -n hw.ncpu)"

# The build stamped the staged bundle with the number version.txt holds and named
# it after it; the export carries that same number.
BUILD_VERSION="$(head -n 1 ghost-engine-source/version.txt | tr -d '[:space:]')"
VERSION="${EXPORT_VERSION:-$BUILD_VERSION}"
STAGED_APP="$STAGE_DIR/$APP_NAME $BUILD_VERSION.app"
EXPORTED_APP="$EXPORT_DIR/$APP_NAME $VERSION.app"

echo "Staging bundle..."
mkdir -p "$EXPORT_DIR"

# Only one export is kept: the previous number is superseded output, and the
# pattern reaches only "Ghost Engine <number>.app".
for previousExport in "$EXPORT_DIR/$APP_NAME "*.app; do
    if [ ! -d "$previousExport" ]; then
        continue
    fi

    previousSuffix="$(basename "$previousExport" .app)"
    previousSuffix="${previousSuffix#"$APP_NAME "}"
    case "$previousSuffix" in
        ''|*[!0-9]*)
            continue
            ;;
    esac

    rm -rf "$previousExport"
done

# The exports from before the name carried a number.
rm -rf "$EXPORT_DIR/$APP_NAME.app"

ditto "$STAGED_APP" "$EXPORTED_APP"

# The build copies the whole assets directory into the bundle, which drags in the
# icon sources (a .psd and the python venv that generated the iconset). None of it
# is read at runtime and it is three quarters of the download.
rm -rf "$EXPORTED_APP/Contents/Resources/ghost-engine-source/assets/MyIcon.iconset"
find "$EXPORTED_APP" -name '.DS_Store' -delete

# Nothing that identifies this machine may ship. The editor now keeps the API key
# in the user data directory, but fail loudly if one ever ends up in the bundle.
if grep -rIlq "sk-ant" "$EXPORTED_APP" 2>/dev/null; then
    echo "ERROR: an API key was found inside the bundle, refusing to package it."
    exit 1
fi

echo "Writing bundle metadata..."
PLIST="$EXPORTED_APP/Contents/Info.plist"

SetPlistValue()
{
    local plistKey="$1"
    local plistType="$2"
    local plistValue="$3"

    "$PLIST_BUDDY" -c "Add :$plistKey $plistType \"$plistValue\"" "$PLIST" >/dev/null 2>&1 \
        || "$PLIST_BUDDY" -c "Set :$plistKey $plistValue" "$PLIST"
}

# CMake leaves the identifier and the version strings empty, and codesign refuses a
# bundle without an identifier.
SetPlistValue CFBundleIdentifier string "$BUNDLE_IDENTIFIER"
SetPlistValue CFBundleShortVersionString string "$VERSION"
SetPlistValue CFBundleVersion string "$VERSION"
SetPlistValue CFBundleLongVersionString string "$VERSION"
SetPlistValue LSMinimumSystemVersion string "$DEPLOYMENT_TARGET"
SetPlistValue LSApplicationCategoryType string "public.app-category.developer-tools"
SetPlistValue NSHighResolutionCapable bool true

# The number the editor's settings show (Constants::BuildVersion): the export's,
# which EXPORT_VERSION may have changed from the one the build wrote.
printf '%s\n' "$VERSION" > "$EXPORTED_APP/Contents/Resources/build-version.txt"

# The feed and the key together, or neither: the editor starts its updater only
# when both are there (UpdateService, auto-update.md D2).
if [ -n "$SPARKLE_PUBLIC_KEY" ]; then
    SetPlistValue SUFeedURL string "$FEED_URL"
    SetPlistValue SUPublicEDKey string "$SPARKLE_PUBLIC_KEY"
    UPDATES_LABEL="from $FEED_URL"
else
    UPDATES_LABEL="none (EXPORT_SPARKLE_PUBLIC_KEY is empty)"
fi

# Extended attributes copied along with the assets make codesign fail with
# "resource fork, Finder information, or similar detritus not allowed".
xattr -cr "$EXPORTED_APP"

SignForDistribution()
{
    local codePath="$1"

    codesign --force --timestamp --options runtime --entitlements "$ENTITLEMENTS" \
        --sign "$SIGN_IDENTITY" "$codePath"
}

# Sparkle's own pieces, inside out, as its documentation signs them: the
# helpers, then the framework. Without the editor's entitlements, which are the
# editor's exception and none of Sparkle's (auto-update.md D3).
SignSparkleForDistribution()
{
    local framework="$1"

    for sparklePiece in "$framework/Versions/B/Autoupdate" "$framework/Versions/B/Updater.app" "$framework"; do
        codesign --force --timestamp --options runtime --sign "$SIGN_IDENTITY" "$sparklePiece"
    done
}

if [ "$SIGN_IDENTITY" = "-" ]; then
    echo "Signing (ad-hoc)..."
    codesign --force --deep --sign - "$EXPORTED_APP"
else
    # Inside out, every piece of code on its own: a bundle's seal covers the
    # signatures of what it holds, and --deep would sign the nested player
    # without the hardened runtime and the timestamp notarization checks for.
    # GhostPlayer.app sits in Resources, so the bundles are found by name rather
    # than by codesign's own nested-code walk.
    echo "Signing with \"$SIGN_IDENTITY\" (hardened runtime)..."
    while IFS= read -r -d '' framework; do
        SignSparkleForDistribution "$framework"
    done < <(find "$EXPORTED_APP/Contents/Frameworks" -maxdepth 1 -type d -name 'Sparkle.framework' -print0)

    while IFS= read -r -d '' dynamicLibrary; do
        SignForDistribution "$dynamicLibrary"
    done < <(find "$EXPORTED_APP" -type f -name '*.dylib' -not -path '*.framework/*' -print0)

    # Sparkle's Updater.app is the framework's, signed above.
    while IFS= read -r -d '' nestedApp; do
        SignForDistribution "$nestedApp"
    done < <(find "$EXPORTED_APP/Contents" -depth -type d -name '*.app' -not -path '*.framework/*' -print0)

    SignForDistribution "$EXPORTED_APP"
fi
codesign --verify --deep --strict "$EXPORTED_APP"

ARCH_LABEL="$(lipo -archs "$EXPORTED_APP/Contents/MacOS/$APP_NAME" | tr ' ' '-')"
EXPORTED_ZIP=""

if [ -n "$NOTARY_PROFILE" ]; then
    # notarytool takes an archive, not a bundle. The ticket is stapled to the app
    # itself and the zip made again, so the copy that ships opens offline too.
    EXPORTED_ZIP="$EXPORT_DIR/$APP_NAME $VERSION.zip"
    rm -f "$EXPORT_DIR/$APP_NAME "*.zip

    echo "Notarizing (this waits for Apple, usually a few minutes)..."
    ditto -c -k --sequesterRsrc --keepParent "$EXPORTED_APP" "$EXPORTED_ZIP"
    xcrun notarytool submit "$EXPORTED_ZIP" --keychain-profile "$NOTARY_PROFILE" --wait \
        --output-format plist > "$BUILD_DIR/notarization.plist"
    NOTARY_STATUS="$("$PLIST_BUDDY" -c "Print :status" "$BUILD_DIR/notarization.plist")"
    if [ "$NOTARY_STATUS" != "Accepted" ]; then
        NOTARY_ID="$("$PLIST_BUDDY" -c "Print :id" "$BUILD_DIR/notarization.plist")"
        echo "ERROR: notarization ended \"$NOTARY_STATUS\". Apple's log:"
        xcrun notarytool log "$NOTARY_ID" --keychain-profile "$NOTARY_PROFILE"
        exit 1
    fi

    xcrun stapler staple "$EXPORTED_APP"
    rm -f "$EXPORTED_ZIP"
    ditto -c -k --sequesterRsrc --keepParent "$EXPORTED_APP" "$EXPORTED_ZIP"
    spctl --assess --type execute --verbose "$EXPORTED_APP"
fi

echo
echo "Export complete."
echo "  App:     $EXPORTED_APP ($(du -sh "$EXPORTED_APP" | cut -f 1))"
if [ -n "$EXPORTED_ZIP" ]; then
    echo "  Zip:     $EXPORTED_ZIP ($(du -sh "$EXPORTED_ZIP" | cut -f 1))"
fi
echo "  Version: $VERSION"
echo "  Updates: $UPDATES_LABEL"
echo "  Runs on: macOS $DEPLOYMENT_TARGET+ ($ARCH_LABEL)"
echo
if [ -n "$NOTARY_PROFILE" ]; then
    echo "Signed with \"$SIGN_IDENTITY\", notarized and stapled: it opens on any Mac"
    echo "running macOS $DEPLOYMENT_TARGET or later."
elif [ "$SIGN_IDENTITY" != "-" ]; then
    echo "Signed with \"$SIGN_IDENTITY\" but not notarized: another Mac's Gatekeeper"
    echo "still refuses it until EXPORT_NOTARY_PROFILE is set."
else
    echo "The signature is ad-hoc, not notarized: whoever receives the app has to open"
    echo "it from the context menu once, or run"
    echo "  xattr -dr com.apple.quarantine \"$APP_NAME.app\""
fi
