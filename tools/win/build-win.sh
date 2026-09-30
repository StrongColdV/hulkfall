#!/bin/bash
# A Windows build of hulkfall, out of the project's own build tree.
#
# The game's Makefile writes its objects next to the sources, so a cross build
# run in the project would leave every .o a Windows object and break the local
# build. The sources are copied into .build-win/build/ and made there instead.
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
DIST="$ROOT/dist/hulkfall-win"

[ -x "$TC" ] || { echo "no cross compiler at $TC"; exit 1; }
[ -d "$SDL" ] || { echo "no SDL3 for mingw at $SDL"; exit 1; }

# ── 1. Godot's export templates, once ────────────────────────────────────────
# Inside the project, not in the home directory: this sandbox mounts $HOME
# read-only, and Godot finds templates through XDG_DATA_HOME — which run.sh
# already points at .godothome/data for exactly this reason.
TPL="$ROOT/.godothome/data/godot/export_templates/4.7.2.stable"
if [ ! -f "$TPL/windows_release_x86_64.exe" ]; then
  echo "installing export templates..."
  rm -rf /tmp/hf-tpl && mkdir -p /tmp/hf-tpl
  # Not fatal: the standalone build needs no templates, and only the Godot
  # export does. A truncated download has already cost one round here.
  unzip -q -o templates.tpz -d /tmp/hf-tpl || echo "templates: unzip failed (standalone build continues)"
  mkdir -p "$TPL"
  cp /tmp/hf-tpl/templates/* "$TPL/" 2>/dev/null || cp -r /tmp/hf-tpl/templates/. "$TPL/"
  rm -rf /tmp/hf-tpl
fi
ls "$TPL/windows_release_x86_64.exe" >/dev/null 2>&1 && echo "templates: OK" || echo "templates: MISSING"

# ── 2. zlib, static, for the game's PNG writer ───────────────────────────────
if [ ! -f "$ZL/lib/libz.a" ]; then
  echo "building zlib..."
  rm -rf zlib-1.3.1 zlib-install
  tar -xf zlib-1.3.1.tar.gz || exit 1
  ( cd zlib-1.3.1 && CC="$TC" AR="$PWD/../toolchain/bin/x86_64-w64-mingw32-ar" \
      ./configure --static --prefix="$ZL" > ../zlib.log 2>&1 && make -j4 >> ../zlib.log 2>&1 && \
      make install >> ../zlib.log 2>&1 ) || true
  tail -3 zlib.log 2>/dev/null
  ls "$ZL/lib/libz.a" >/dev/null 2>&1 && echo "zlib: OK" || echo "zlib: FAILED"
fi

# ── 3. The game itself, out of tree ──────────────────────────────────────────
echo "building hulkfall.exe..."
rm -rf build && mkdir -p build
cp -r "$ROOT/src" build/ && cp "$ROOT/Makefile" build/
make -C build -j4 \
  CC="$TC" \
  CFLAGS="-std=c11 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -I$SDL/include -I$ZL/include" \
  LDLIBS="-L$SDL/lib -lSDL3 -L$ZL/lib -lz -lm" 2>&1 | tail -5
if [ ! -f build/hulkfall.exe ]; then echo "hulkfall.exe: FAILED"; exit 1; fi
echo "hulkfall.exe: OK ($(du -h build/hulkfall.exe | cut -f1))"

# ── 4. A folder that can be zipped and sent ──────────────────────────────────
rm -rf "$DIST" && mkdir -p "$DIST"
cp build/hulkfall.exe "$DIST/"
cp "$SDL/bin/SDL3.dll" "$DIST/" 2>/dev/null || find "$SDL" -name 'SDL3.dll' -exec cp {} "$DIST/" \;
mkdir -p "$DIST/assets"
for d in ships hulls snd; do
  [ -d "$ROOT/assets/$d" ] && cp -r "$ROOT/assets/$d" "$DIST/assets/$d"
done
echo "--- dist ---"; ls -la "$DIST" | tail -6
