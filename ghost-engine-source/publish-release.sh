#!/bin/bash
set -e

# Publishes a notarized export as the newest Ghost Engine (auto-update.md M2, D7):
# the zip becomes a release of the engine's own public repository, and an item
# for it goes at the top of the appcast.xml on that repository's gh-pages
# branch, which GitHub Pages serves as the feed every exported editor reads.
#
#   ./ghost-engine-source/publish-release.sh ["archive/releases/Ghost Engine <n>.zip"]
#
# With no argument it takes the newest zip export.sh left. The zip is refused
# unless the app in it is notarized and stapled, reads the same feed this script
# writes, and carries the public half of the key the zip is signed with — a
# build that could not update itself would strand whoever installs it.
#
# Until the former releases repository is archived, its feed gets the same item
# too (D7): 843 and 844 read that feed and no other, so the first build they
# update to is one that reads the new feed, and they move over with it.
#
# Overridable from the environment:
#   PUBLISH_REPOSITORY          the public repository (default nurdiloyd/ghost-engine)
#   PUBLISH_FORMER_REPOSITORY   the releases repository of before, whose feed gets
#                               the item too (default nurdiloyd/ghost-engine-releases;
#                               empty, or archived, leaves it alone)
#   PUBLISH_KEY_ACCOUNT         the keychain account generate_keys saved the key under
#   PUBLISH_NOTES               release notes, shown on the release and in Sparkle's window

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd -P)"
cd "$SCRIPT_DIR/.."

REPOSITORY="${PUBLISH_REPOSITORY:-nurdiloyd/ghost-engine}"
FORMER_REPOSITORY="${PUBLISH_FORMER_REPOSITORY-nurdiloyd/ghost-engine-releases}"
KEY_ACCOUNT="${PUBLISH_KEY_ACCOUNT:-ghost-engine}"
NOTES="${PUBLISH_NOTES:-}"
OWNER="${REPOSITORY%%/*}"
NAME="${REPOSITORY##*/}"
FEED_URL="https://$OWNER.github.io/$NAME/appcast.xml"
FEED_BRANCH="gh-pages"
SPARKLE_BIN="ghost-engine-source/cache/ghost-engine/_deps/sparkle-src/bin"
# Checkouts of the feeds, beside ghost-engine-source and ignored by this
# repository: the gh-pages branch alone of this one, and the former repository.
FEED_CHECKOUT="ghost-engine-feed"
FORMER_CHECKOUT="ghost-engine-releases"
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

# The release is tagged at the commit this checkout is on, which GitHub has to
# have: a tag on a commit only this Mac knows could not be pushed with it.
COMMIT="$(git rev-parse HEAD)"
if ! gh api "repos/$REPOSITORY/commits/$COMMIT" --silent >/dev/null 2>&1; then
    echo "ERROR: $REPOSITORY has no commit $COMMIT; push the branch this was exported from first."
    exit 1
fi

# The former feed is written to only while its repository takes pushes.
if [ -n "$FORMER_REPOSITORY" ]; then
    FORMER_ARCHIVED="$(gh repo view "$FORMER_REPOSITORY" --json isArchived --jq .isArchived 2>/dev/null || echo missing)"
    if [ "$FORMER_ARCHIVED" != "false" ]; then
        echo "The former feed of $FORMER_REPOSITORY is left alone ($FORMER_ARCHIVED)."
        FORMER_REPOSITORY=""
    fi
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
echo "Publishing Ghost Engine $VERSION (macOS $MINIMUM_SYSTEM+) from $ZIP, tagged at $COMMIT"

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

TAG="b$VERSION"
if gh release view "$TAG" --repo "$REPOSITORY" >/dev/null 2>&1; then
    echo "ERROR: $REPOSITORY already has a release $TAG."
    exit 1
fi

# Each feed's checkout, up to date, before anything is uploaded.
if [ ! -d "$FEED_CHECKOUT/.git" ]; then
    gh repo clone "$REPOSITORY" "$FEED_CHECKOUT" -- --branch "$FEED_BRANCH" --single-branch
fi
git -C "$FEED_CHECKOUT" pull --quiet --ff-only
FEEDS=("$FEED_CHECKOUT")
if [ -n "$FORMER_REPOSITORY" ]; then
    if [ ! -d "$FORMER_CHECKOUT/.git" ]; then
        gh repo clone "$FORMER_REPOSITORY" "$FORMER_CHECKOUT"
    fi
    git -C "$FORMER_CHECKOUT" pull --quiet --ff-only
    FEEDS+=("$FORMER_CHECKOUT")
fi
for FEED in "${FEEDS[@]}"; do
    if grep -q "<sparkle:version>$VERSION</sparkle:version>" "$FEED/appcast.xml"; then
        echo "ERROR: the appcast in $FEED already lists $VERSION."
        exit 1
    fi
done

# A name without spaces: GitHub turns them into dots in an asset's URL. It
# says macOS, since the repository's releases are the engine's, whatever it
# runs on. Zipped as export.sh zips, from the renamed copy.
ASSET_NAME="GhostEngine-$VERSION-macOS.zip"
ASSET="$WORK_DIR/$ASSET_NAME"
ditto -c -k --sequesterRsrc --keepParent "$APP" "$ASSET"
SIGNATURE_ATTRIBUTES="$("$SPARKLE_BIN/sign_update" --account "$KEY_ACCOUNT" "$ASSET")"
"$SPARKLE_BIN/sign_update" --account "$KEY_ACCOUNT" --verify "$ASSET" \
    "$(echo "$SIGNATURE_ATTRIBUTES" | sed -E 's/.*sparkle:edSignature="([^"]+)".*/\1/')"
DOWNLOAD_URL="https://github.com/$REPOSITORY/releases/download/$TAG/$ASSET_NAME"
RELEASE_PAGE="https://github.com/$REPOSITORY/releases/tag/$TAG"

# The release first, the feeds after: a feed never names a file that is not
# there yet.
echo "Creating release $TAG..."
gh release create "$TAG" "$ASSET" --repo "$REPOSITORY" --target "$COMMIT" --title "Ghost Engine b$VERSION" \
    --notes "${NOTES:-Ghost Engine $VERSION, for macOS $MINIMUM_SYSTEM and later.}"

cat > "$WORK_DIR/add-item.py" <<'EOF'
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

for FEED in "${FEEDS[@]}"; do
    echo "Adding $VERSION to the appcast in $FEED..."
    python3 -I "$WORK_DIR/add-item.py" "$FEED/appcast.xml" "$VERSION" "$SHORT_VERSION" "$MINIMUM_SYSTEM" \
        "$DOWNLOAD_URL" "$SIGNATURE_ATTRIBUTES" "$RELEASE_PAGE" "$NOTES"
    git -C "$FEED" add appcast.xml
    git -C "$FEED" commit --quiet -m "Publish Ghost Engine $VERSION"
    git -C "$FEED" push --quiet
done

echo
echo "Published."
echo "  Release: $RELEASE_PAGE"
echo "  Zip:     $DOWNLOAD_URL"
echo "  Feed:    $FEED_URL (GitHub Pages serves the new item within a minute or two)"
if [ -n "$FORMER_REPOSITORY" ]; then
    echo "  Former:  https://${FORMER_REPOSITORY%%/*}.github.io/${FORMER_REPOSITORY##*/}/appcast.xml, for 843 and 844"
fi
