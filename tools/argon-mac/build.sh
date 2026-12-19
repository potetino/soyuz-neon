#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
src=tools/argon-mac
build=build/argon-mac
name=АРГОН
extra=(-O)
if [ "${1:-}" = test ]; then
    name=Test
    extra=(-D SNAPSHOT "$src/Smoke.swift")
fi
app="$build/$name.app/Contents"
mkdir -p "$app/MacOS" "$app/Resources" "$build/AppIcon.iconset"
cp "$src/Info.plist" "$app/"
if [ "$name" = Test ]; then
    plutil -replace CFBundleIdentifier -string local.soyuzneon.argontransfer.test "$app/Info.plist"
fi
args=(-swift-version 5 -target arm64-apple-macos13.0 -module-cache-path "$build/module-cache")
# CLT 27 can ship without SwiftUIMacros. Its bundled SDK 26 uses
# the SwiftUI State property wrapper and targets macOS 13 as before.
sdk="$(xcode-select -p)/SDKs/MacOSX26.sdk"
if [[ -d "$sdk" ]]; then args+=(-sdk "$sdk"); fi
if [[ ! -f "$build/AppIcon.icns" || "$src/Icon.swift" -nt "$build/AppIcon.icns" ]]; then
swiftc "${args[@]}" "$src/Icon.swift" -o "$build/icon"
"$build/icon" "$build/AppIcon.iconset"
iconutil -c icns "$build/AppIcon.iconset" -o "$build/AppIcon.icns"
fi
cp "$build/AppIcon.icns" "$app/Resources/"
PYTHONPATH=tools python3 -B - "$app/Resources/Catalog.json" "${ARGON_IMAGE:-build/ossn-v1/OSSNv1.img}" <<'PYTHON'
from pathlib import Path
import sys,dnfs2,json
# Offline reference only. Network snapshots stay in memory and never fall back silently.
files=dnfs2.contents(Path(sys.argv[2]))[1]
data=[dict(path="/"+k,size=len(v)) for k,v in sorted(files.items()) if v is not None]
assert data
Path(sys.argv[1]).write_text(json.dumps(data,ensure_ascii=False))
PYTHON
swiftc "${args[@]}" "$src"/{Transfer,Catalog,Model,Window,Sheets,App}.swift "${extra[@]}" -o "$app/MacOS/ArgonTransfer"
codesign --force --sign - "$build/$name.app"
codesign --verify --strict "$build/$name.app"
