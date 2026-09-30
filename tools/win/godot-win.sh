#!/bin/bash
# The Godot build of hulkfall for Windows: the extension as a .dll, the export
# templates, and the project exported into a folder that can be zipped.
#
# Moved here from `.build-win/`, which is not tracked. See fetch.sh for why the
# working directory is still `.build-win/`; from there `..` is still the root.
set -u
WORK="$(dirname "$0")/../../.build-win"
mkdir -p "$WORK" || exit 1
cd "$WORK" || exit 1
ROOT=$(cd .. && pwd)
TC="$PWD/toolchain/bin/x86_64-w64-mingw32-clang"
SDL="$PWD/sdl3/SDL3-3.4.16/x86_64-w64-mingw32"
ZL="$PWD/zlib-install"
XDG="$ROOT/.godothome/data"
TPL="$XDG/godot/export_templates/4.7.2.stable"
OUT="$ROOT/dist/hulkfall-win-godot"

# 1. Templates where Godot looks for them, which run.sh already points inside
#    the project because $HOME is read-only in this sandbox.
if [ ! -f "$TPL/windows_release_x86_64.exe" ]; then
  echo "installing templates into $TPL"
  rm -rf /tmp/hf-tpl && mkdir -p /tmp/hf-tpl
  unzip -q -o templates.tpz -d /tmp/hf-tpl || { echo "templates: unzip failed"; exit 1; }
  mkdir -p "$TPL"
  cp -r /tmp/hf-tpl/templates/. "$TPL/"
  rm -rf /tmp/hf-tpl
fi
ls "$TPL"/windows_release_x86_64.exe >/dev/null 2>&1 && echo "templates: OK" || { echo "templates: MISSING"; exit 1; }

# 2. The extension, out of tree, as a Windows DLL.
echo "building the extension..."
make -C "$ROOT/godot/ext" -j4 \
  CC="$TC" \
  TARGET="$ROOT/godot/ext/libhulkfall_godot.windows.x86_64.dll" \
  BUILD="$PWD/ext-build" \
  CFLAGS="-std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -I$SDL/include -I$ZL/include" \
  PKG_CFLAGS="-I$SDL/include -I$ZL/include" \
  PKG_LIBS="-L$SDL/lib -lSDL3 -L$ZL/lib -lz -lm" 2>&1 | tail -4
DLL="$ROOT/godot/ext/libhulkfall_godot.windows.x86_64.dll"
[ -f "$DLL" ] && echo "extension: OK ($(du -h "$DLL" | cut -f1))" || { echo "extension: FAILED"; exit 1; }

# 3. Export the project.
echo "exporting..."
rm -rf "$OUT"
mkdir -p "$OUT"
XDG_DATA_HOME="$XDG" "$ROOT/godot/godot" --headless --path "$ROOT/godot" \
  --export-release "Windows Desktop" "$OUT/hulkfall.exe" 2>&1 | tail -6
cp "$SDL/bin/SDL3.dll" "$OUT/" 2>/dev/null || find "$SDL" -name 'SDL3.dll' -exec cp {} "$OUT/" \;
for d in ships hulls snd; do
  [ -d "$ROOT/assets/$d" ] && mkdir -p "$OUT/assets" && cp -r "$ROOT/assets/$d" "$OUT/assets/$d"
done
echo "--- dist ---"; ls -la "$OUT" | tail -8
