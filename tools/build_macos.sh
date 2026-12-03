#!/bin/bash
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
version="$(cat VERSION)"
out="$root/build/macos"
mkdir -p "$out" "$root/dist"
stage="$(mktemp -d "$out/package.XXXXXXXX")"
trap 'rm -rf "$stage"' EXIT
app="$stage/简键.app"
resources="$app/Contents/Resources"
executable="$app/Contents/MacOS/HanJian"
mkdir -p "$app/Contents/MacOS" "$resources/licenses"

for arch in arm64 x86_64; do
    xcrun --sdk macosx clang -arch "$arch" -mmacosx-version-min=11.0 -Os -std=c11 \
        -c src/macos/engine.c -o "$out/engine-$arch.o"
    xcrun --sdk macosx clang -arch "$arch" -mmacosx-version-min=11.0 -Os -fobjc-arc -fblocks \
        src/macos/host.m "$out/engine-$arch.o" -framework Cocoa -framework AppKit \
        -framework CoreFoundation -framework Carbon -framework ApplicationServices \
        -framework CoreGraphics -framework Foundation -lobjc -o "$out/HanJian-$arch"
done
xcrun lipo -create "$out/HanJian-arm64" "$out/HanJian-x86_64" -output "$executable"
xcrun lipo "$executable" -verify_arch arm64 x86_64
cp src/macos/Info.plist "$app/Contents/Info.plist"
plutil -replace CFBundleShortVersionString -string "$version" "$app/Contents/Info.plist"
plutil -replace CFBundleVersion -string "$version" "$app/Contents/Info.plist"
cp data/HanJian.dat "$resources/"
cp assets/hanjian.icns "$resources/HanJian.icns"
cp LICENSE NOTICE "$resources/"
cp licenses/*.txt "$resources/licenses/"
cp docs/macos.txt "$stage/使用说明.txt"
codesign --force --sign - "$app"
codesign --verify --strict "$app"
"$executable" --self-test
if [[ "${1:-}" == "--test" ]]; then
    xcrun --sdk macosx clang -std=c11 -Os -dynamiclib -Isrc/macos src/macos/engine.c \
        tests/macos/engine_test_bridge.c -o "$out/engine-tests.dylib"
    python3 tests/macos/engine_verify.py "$out/engine-tests.dylib" data/HanJian.dat
elif [[ $# -gt 0 ]]; then
    echo "Usage: bash tools/build_macos.sh [--test]" >&2
    exit 2
fi
archive="$root/dist/HanJian-$version-macOS-Universal.zip"
ditto -c -k "$stage" "$archive"
echo "$archive"
