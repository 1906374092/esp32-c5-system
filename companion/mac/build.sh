#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-"$here/build"}
mkdir -p "$out"
out=$(cd "$out" && pwd)
cd "$here"
app="$out/Qiguang.app"
cache="$out/cache"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources" "$out/AppIcon.iconset" "$cache"
export SDKROOT=$(xcrun --sdk macosx --show-sdk-path)
swiftc=$(xcrun --find swiftc)
"$swiftc" -module-cache-path "$cache" Support/Icon.swift -o "$out/icon"
"$out/icon" "$out/AppIcon.iconset" "$app/Contents/Resources/AppIcon.icns"
plutil -lint Info.plist
cp Info.plist "$app/Contents/Info.plist"
if [[ -d Resources ]]; then ditto Resources "$app/Contents/Resources"; fi
if [[ -f ../codex/README.md && -f ../codex/codex_feed.py ]]; then
    dest="$app/Contents/Resources/Codex"
    mkdir -p "$dest"
    sed '/^## 离线复测/,$d' ../codex/README.md > "$dest/README.md"
    cp ../codex/codex_feed.py "$dest/"
fi
compile() {
    "$swiftc" -module-cache-path "$cache" -target "$1-apple-macos13.0" -O -whole-module-optimization -parse-as-library ./*.swift -o "$out/Qiguang-$1"
}
compile arm64 &
arm=$!
compile x86_64
wait "$arm"
bin="$app/Contents/MacOS/Qiguang"
lipo -create "$out/Qiguang-x86_64" "$out/Qiguang-arm64" -output "$out/Qiguang-new"
lipo "$out/Qiguang-new" -verify_arch x86_64 arm64
mv "$out/Qiguang-new" "$bin"
if [[ -n ${QG_SIGN_IDENTITY:-} ]]; then
  codesign --force --timestamp --options runtime --sign "$QG_SIGN_IDENTITY" "$app"
else
  codesign --force --sign - "$app"
fi
codesign --verify --strict --verbose=2 "$app"
lipo -info "$bin"
ditto -c -k --norsrc --noextattr --keepParent "$app" "$out/Qiguang-Mac-Universal.zip"
printf '%s\n' "$app" "$out/Qiguang-Mac-Universal.zip"
