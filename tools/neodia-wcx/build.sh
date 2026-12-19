#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
out=build/neodia-wcx/package
src=tools/neodia-wcx
mkdir -p "$out" release
clang++ -std=c++17 -O2 -Wall -Wextra -Werror -fvisibility=hidden -dynamiclib \
  -arch arm64 -arch x86_64 -mmacosx-version-min=11.0 \
  -Wl,-install_name,@rpath/neodia.wcx \
  "$src/plugin.cpp" "$src/volume.cpp" "$src/io.cpp" "$src/names.cpp" -o "$out/neodia.wcx"
codesign --force --sign - "$out/neodia.wcx"
cp "$src/pluginst.inf" "$src/README.md" "$out/"
(cd "$out" && /usr/bin/zip -q -X -FS ../../../release/NEODIA-WCX-1.0-macOS.zip neodia.wcx pluginst.inf README.md)
