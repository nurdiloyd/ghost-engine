#!/bin/bash
# Fetches what a Mac needs to build the engine's Windows half and export games
# for 64-bit Windows (sands-engine.md E11a): Microsoft's C runtime and Windows
# SDK, laid out by xwin, and the C++ runtime's redistributable DLLs of the same
# version, which a Windows export ships beside its .exe. Once per machine:
# every checkout and a released editor read the same folder.
#
#   ./ghost-engine-source/windows-sdk.sh --accept-license
#
# These are Microsoft's, under the Microsoft Software License Terms for Visual
# Studio (https://go.microsoft.com/fwlink/?LinkId=2086102); --accept-license is
# you accepting them, and nothing is fetched without it. Needs xwin, clang-cl
# and lld-link: `brew install xwin llvm lld`. The SDK goes to
# GHOST_WINDOWS_SDK_DIR, or by default
# ~/Library/Application Support/Ghost Engine/toolchains/windows-sdk. Then
# rebuild the editor with --reconfigure, which finds it and carries a Windows
# player (BUILD.md, "Windows exports from a Mac").

set -e

ACCEPTED=0
for argument in "$@"; do
    case "$argument" in
        --accept-license)
            ACCEPTED=1
            ;;
        *)
            echo "windows-sdk.sh: unknown argument '$argument' (only --accept-license is accepted)"
            exit 1
            ;;
    esac
done
if [ "$ACCEPTED" != 1 ]; then
    echo "windows-sdk.sh fetches Microsoft's C runtime and Windows SDK, which are under the Microsoft"
    echo "Software License Terms for Visual Studio: https://go.microsoft.com/fwlink/?LinkId=2086102"
    echo "Run it again with --accept-license to accept them."
    exit 1
fi

XWIN="$(command -v xwin || true)"
if [ -z "$XWIN" ]; then
    echo "windows-sdk.sh: no xwin. Install it with: brew install xwin llvm lld"
    exit 1
fi

SDK_DIR="${GHOST_WINDOWS_SDK_DIR:-$HOME/Library/Application Support/Ghost Engine/toolchains/windows-sdk}"
CACHE_DIR="$(dirname "$SDK_DIR")/xwin-cache"
mkdir -p "$(dirname "$SDK_DIR")"

echo "Fetching the MSVC C runtime and the Windows SDK for x64 into $SDK_DIR..."
rm -rf "$SDK_DIR"
"$XWIN" --accept-license --cache-dir "$CACHE_DIR" --arch x86_64 --log-level warn splat --output "$SDK_DIR"

# The C runtime xwin laid out is named in its download, and the
# redistributable DLLs are the package of the same version in the same
# manifest, checked against the manifest's SHA-256 before they are used.
echo "Fetching the C++ runtime's redistributable DLLs..."
REDIST_DIR="$CACHE_DIR/redist"
rm -rf "$REDIST_DIR"
mkdir -p "$REDIST_DIR"
python3 - "$CACHE_DIR" "$REDIST_DIR" <<'EOF'
import glob, hashlib, json, os, re, sys, urllib.request

cache_dir, redist_dir = sys.argv[1], sys.argv[2]
downloads = os.listdir(os.path.join(cache_dir, "dl"))
versions = sorted({match.group(1) for name in downloads
                   for match in [re.match(r"Microsoft\.VC\.([0-9.]+)\.CRT\.x64\.Desktop\.base", name)] if match})
if not versions:
    sys.exit("windows-sdk.sh: xwin's download names no C runtime")
version = versions[-1]
manifest = json.load(open(glob.glob(os.path.join(cache_dir, "dl", "pkg_manifest_*.vsman"))[0]))
wanted = "Microsoft.VC.%s.CRT.Redist.X64.base" % version
packages = [package for package in manifest["packages"] if package.get("id") == wanted]
if not packages:
    sys.exit("windows-sdk.sh: the manifest has no %s" % wanted)
payload = packages[0]["payloads"][0]
archive = os.path.join(redist_dir, "redist.vsix")
urllib.request.urlretrieve(payload["url"], archive)
digest = hashlib.sha256(open(archive, "rb").read()).hexdigest()
if digest.lower() != payload["sha256"].lower():
    sys.exit("windows-sdk.sh: %s does not match the manifest's SHA-256" % payload["fileName"])
open(os.path.join(redist_dir, "version.txt"), "w").write(version + "\n")
EOF
unzip -q -o "$REDIST_DIR/redist.vsix" -d "$REDIST_DIR/unpacked"
CRT_DLLS="$(find "$REDIST_DIR/unpacked" -path "*/x64/Microsoft.VC*.CRT/*" -name "*.dll" | grep -v debug_nonredist)"
if [ -z "$CRT_DLLS" ]; then
    echo "windows-sdk.sh: the redistributable package holds no x64 C++ runtime"
    exit 1
fi
mkdir -p "$SDK_DIR/crt/redist/x64"
echo "$CRT_DLLS" | while read -r library; do
    cp "$library" "$SDK_DIR/crt/redist/x64/"
done

# What was fetched, which the editor hashes into every module it builds
# for Windows (DeveloperTools::FindWindowsCross).
SDK_VERSION="$(ls "$CACHE_DIR/dl" | sed -n 's/^Win1[01]SDK_\([0-9.]*\)_headers\.msi$/\1/p' | head -1)"
echo "crt $(cat "$REDIST_DIR/version.txt") sdk $SDK_VERSION" > "$SDK_DIR/versions.txt"

# The downloads are a gigabyte and are not read again.
rm -rf "$CACHE_DIR"
echo "Done: $(cat "$SDK_DIR/versions.txt"). Rebuild the editor with export-debug.sh --reconfigure."
