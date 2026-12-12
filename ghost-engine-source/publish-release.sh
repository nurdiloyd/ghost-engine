#!/bin/bash
set -e

# Publishes a notarized export as the newest Ghost Engine (auto-update.md M2):
# the zip becomes a release of the public releases repository, and an item for
# it goes at the top of that repository's appcast.xml, which GitHub Pages serves
# as the feed every exported editor reads.
#
#   ./ghost-engine-source/publish-release.sh ["archive/releases/Ghost Engine <n>.zip"]
#
# With no argument it takes the newest zip export.sh left. The zip is refused
# unless the app in it is notarized and stapled, reads the same feed this script
# writes, and carries the public half of the key the zip is signed with — a
# build that could not update itself would strand whoever installs it.
#
# Overridable from the environment:
#   PUBLISH_REPOSITORY   the public repository (default nurdiloyd/ghost-engine-releases)
#   PUBLISH_KEY_ACCOUNT  the keychain account generate_keys saved the key under
#   PUBLISH_NOTES        release notes, shown on the release and in Sparkle's window

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

REPOSITORY="${PUBLISH_REPOSITORY:-nurdiloyd/ghost-engine-releases}"
KEY_ACCOUNT="${PUBLISH_KEY_ACCOUNT:-ghost-engine}"
NOTES="${PUBLISH_NOTES:-}"
OWNER="${REPOSITORY%%/*}"
NAME="${REPOSITORY##*/}"
FEED_URL="https://$OWNER.github.io/$NAME/appcast.xml"
SPARKLE_BIN="ghost-engine-source/cache/ghost-engine/_deps/sparkle-src/bin"
RELEASES_CHECKOUT="ghost-engine-releases"
PLIST_BUDDY="/usr/libexec/PlistBuddy"

ZIP="$1"
if [ -z "$ZIP" ]; then
    ZIP="$(ls -t archive/releases/Ghost\ Engine\ [0-9]*.zip 2>/dev/null | head -1)"
fi
if [ -z "$ZIP" ] || [ ! -f "$ZIP" ]; then
    echo "ERROR: no zip to publish; run export.sh with EXPORT_NOTARY_PROFILE first."
    exit 1
fi
if [ ! -x "$SPARKLE_BIN/sign_update" ]; then
    echo "ERROR: Sparkle's tools are not in $SPARKLE_BIN; build once (export-debug.sh) to fetch them."
    exit 1
fi

# What the zip holds, read from a copy of it rather than from the export folder.
# The app goes out as "Ghost Engine.app", not under the build number export.sh
# names it by: Sparkle keeps the name of the app it updates, so a numbered name
# would outlive its number. A bundle's name is outside its signature and its
# stapled ticket, so the rename keeps both.
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT
ditto -x -k "$ZIP" "$WORK_DIR/extracted"
mkdir -p "$WORK_DIR/app"
mv "$(find "$WORK_DIR/extracted" -maxdepth 1 -name '*.app' | head -1)" "$WORK_DIR/app/Ghost Engine.app"
APP="$WORK_DIR/app/Ghost Engine.app"
PLIST="$APP/Contents/Info.plist"
VERSION="$("$PLIST_BUDDY" -c "Print :CFBundleVersion" "$PLIST")"
SHORT_VERSION="$("$PLIST_BUDDY" -c "Print :CFBundleShortVersionString" "$PLIST")"
MINIMUM_SYSTEM="$("$PLIST_BUDDY" -c "Print :LSMinimumSystemVersion" "$PLIST")"
APP_FEED="$("$PLIST_BUDDY" -c "Print :SUFeedURL" "$PLIST" 2>/dev/null || true)"
APP_KEY="$("$PLIST_BUDDY" -c "Print :SUPublicEDKey" "$PLIST" 2>/dev/null || true)"
echo "Publishing Ghost Engine $VERSION (macOS $MINIMUM_SYSTEM+) from $ZIP"

if ! xcrun stapler validate "$APP" >/dev/null 2>&1 || ! spctl --assess --type execute "$APP" 2>/dev/null; then
    echo "ERROR: the app in the zip is not notarized and stapled."
    exit 1
fi
if [ "$APP_FEED" != "$FEED_URL" ]; then
    echo "ERROR: the app reads \"$APP_FEED\" for updates, not $FEED_URL."
    exit 1
fi

# The private key's public half, as generate_keys prints it, has to be the
# one the app will check the signature against.
KEYCHAIN_KEY="$("$SPARKLE_BIN/generate_keys" --account "$KEY_ACCOUNT" -p)"
if [ "$APP_KEY" != "$KEYCHAIN_KEY" ]; then
    echo "ERROR: the app checks updates against $APP_KEY, but the keychain's \"$KEY_ACCOUNT\" key is $KEYCHAIN_KEY."
    exit 1
fi

TAG="v$VERSION"
if gh release view "$TAG" --repo "$REPOSITORY" >/dev/null 2>&1; then
    echo "ERROR: $REPOSITORY already has a release $TAG."
    exit 1
fi

# The feed's checkout, up to date, before anything is uploaded.
if [ ! -d "$RELEASES_CHECKOUT/.git" ]; then
    gh repo clone "$REPOSITORY" "$RELEASES_CHECKOUT"
fi
git -C "$RELEASES_CHECKOUT" pull --quiet --ff-only
if grep -q "<sparkle:version>$VERSION</sparkle:version>" "$RELEASES_CHECKOUT/appcast.xml"; then
    echo "ERROR: the appcast already lists $VERSION."
    exit 1
fi

# A name without spaces: GitHub turns them into dots in an asset's URL. Zipped
# as export.sh zips, from the renamed copy.
ASSET="$WORK_DIR/GhostEngine-$VERSION.zip"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$ASSET"
SIGNATURE_ATTRIBUTES="$("$SPARKLE_BIN/sign_update" --account "$KEY_ACCOUNT" "$ASSET")"
"$SPARKLE_BIN/sign_update" --account "$KEY_ACCOUNT" --verify "$ASSET" \
    "$(echo "$SIGNATURE_ATTRIBUTES" | sed -E 's/.*sparkle:edSignature="([^"]+)".*/\1/')"
DOWNLOAD_URL="https://github.com/$REPOSITORY/releases/download/$TAG/GhostEngine-$VERSION.zip"

# The release first, the feed after: the feed never names a file that is not
# there yet.
echo "Creating release $TAG..."
gh release create "$TAG" "$ASSET" --repo "$REPOSITORY" --title "Ghost Engine $VERSION" \
    --notes "${NOTES:-Ghost Engine $VERSION, for macOS $MINIMUM_SYSTEM and later.}"

echo "Adding $VERSION to the appcast..."
python3 -I - "$RELEASES_CHECKOUT/appcast.xml" "$VERSION" "$SHORT_VERSION" "$MINIMUM_SYSTEM" \
    "$DOWNLOAD_URL" "$SIGNATURE_ATTRIBUTES" "https://github.com/$REPOSITORY/releases/tag/$TAG" "$NOTES" <<'EOF'
import sys
from email.utils import formatdate
from xml.sax.saxutils import escape

path, version, short_version, minimum_system, url, signature, page, notes = sys.argv[1:9]
description = ""
if notes:
    description = "      <description><![CDATA[%s]]></description>\n" % notes.replace("]]>", "]]&gt;")
item = (
    "    <item>\n"
    "      <title>Ghost Engine %s</title>\n" % escape(short_version)
    + "      <pubDate>%s</pubDate>\n" % formatdate(usegmt=True)
    + "      <link>%s</link>\n" % escape(page)
    + "      <sparkle:version>%s</sparkle:version>\n" % escape(version)
    + "      <sparkle:shortVersionString>%s</sparkle:shortVersionString>\n" % escape(short_version)
    + "      <sparkle:minimumSystemVersion>%s</sparkle:minimumSystemVersion>\n" % escape(minimum_system)
    + description
    + "      <enclosure url=\"%s\" %s type=\"application/octet-stream\"/>\n" % (escape(url), signature.strip())
    + "    </item>\n"
)
text = open(path, encoding="utf-8").read()
anchor = "    <language>en</language>\n"
if text.count(anchor) != 1:
    sys.exit("the appcast has no single <language> line to put the newest item under")
open(path, "w", encoding="utf-8").write(text.replace(anchor, anchor + item))
EOF

git -C "$RELEASES_CHECKOUT" add appcast.xml
git -C "$RELEASES_CHECKOUT" commit --quiet -m "Publish Ghost Engine $VERSION"
git -C "$RELEASES_CHECKOUT" push --quiet

echo
echo "Published."
echo "  Release: https://github.com/$REPOSITORY/releases/tag/$TAG"
echo "  Zip:     $DOWNLOAD_URL"
echo "  Feed:    $FEED_URL (GitHub Pages serves the new item within a minute or two)"
