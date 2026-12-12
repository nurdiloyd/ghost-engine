# macOS SDK detection, sourced by export.sh.
#
# `xcrun --show-sdk-path` can return the CommandLineTools SDK even when Xcode is
# selected; if that SDK is newer than Xcode's linker, every system framework
# fails to link with:
#   tapi error: malformed file ... unknown architecture arm64e.x1
# So ask xcodebuild first and only fall back to xcrun.

# Resolve symlinks so two spellings of the same SDK compare equal
# (e.g. MacOSX.sdk vs MacOSX26.0.sdk).
ResolvePath()
{
    if [ -d "$1" ]; then
        (cd "$1" && pwd -P)
    else
        echo "$1"
    fi
}

# Pin the build to the SDK that belongs to the ACTIVE developer dir.
DetectMacosSdk()
{
    local sdkPath
    sdkPath="$(xcodebuild -version -sdk macosx Path 2>/dev/null)" || sdkPath=""
    if [ ! -d "$sdkPath" ]; then
        sdkPath="$(xcrun --show-sdk-path 2>/dev/null)" || sdkPath=""
    fi
    if [ -d "$sdkPath" ]; then
        echo "$sdkPath"
    fi
}
