#!/bin/bash
# Cross-compiles the Windows version (MinGW-w64) and packs the portable zip
# osca_emu-<version>_win64.zip. Run where the toolchain is, e.g.:
#   distrobox enter osca-dev -- tools/make-windows-zip.sh
# Needs (Fedora): mingw64-gcc-c++ mingw64-SDL2 mingw64-winpthreads-static (wine-core to test).
set -euo pipefail
cd "$(dirname "$0")/.."

version=$(sed -n 's/^project(osca_emu VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[ -n "$version" ] || { echo "no version in CMakeLists.txt" >&2; exit 1; }
name="osca_emu-${version}_win64"
mingw=/usr/x86_64-w64-mingw32/sys-root/mingw

cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=/usr/share/mingw/toolchain-mingw64.cmake \
      -DCMAKE_BUILD_TYPE=Release -DOSCA_BUILD_TESTS=OFF >/dev/null
cmake --build build-win

stage="build-win/$name"
rm -rf "$stage" "$name.zip"
mkdir -p "$stage/data" "$stage/licenses"
for exe in osca osca_headless; do
    x86_64-w64-mingw32-strip -o "$stage/$exe.exe" "build-win/$exe.exe"
done
# sdl2-compat: SDL2.dll runs on SDL3.dll.
cp "$mingw/bin/SDL2.dll" "$mingw/bin/SDL3.dll" "$stage/"
cp data/rom_617.bin data/FLOSv614.OSF data/FLOS_variables.symbol data/OSCA_hardware_equates.asm \
   data/README.md "$stage/data/"
cp -r data/commands "$stage/data/"
crlf() { sed 's/$/\r/' "$1" > "$2"; }
sed "s/@VERSION@/$version/" packaging/windows/README.txt | sed 's/$/\r/' > "$stage/README.txt"
crlf LICENSE "$stage/LICENSE.txt"
crlf third_party/imgui/LICENSE.txt "$stage/licenses/imgui.txt"
crlf third_party/nfd/LICENSE "$stage/licenses/nativefiledialog-extended.txt"
sed -n '/zlib\/libpng license/,/^\*\//p' third_party/chips/chips/z80.h | sed '$d' | sed 's/$/\r/' > "$stage/licenses/chips-z80.txt"
crlf /usr/share/licenses/mingw64-sdl2-compat/LICENSE.txt "$stage/licenses/SDL2.txt"
crlf /usr/share/licenses/mingw64-SDL3/LICENSE.txt "$stage/licenses/SDL3.txt"

python3 - "$stage" "$name.zip" <<'PY'
import os, sys, zipfile
stage, out = sys.argv[1], sys.argv[2]
base = os.path.dirname(stage)
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, _, files in os.walk(stage):
        for f in sorted(files):
            p = os.path.join(root, f)
            z.write(p, os.path.relpath(p, base))
PY
echo "$name.zip"
