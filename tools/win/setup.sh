#!/bin/bash
# Unpack what fetch.sh downloaded and put every piece where the build expects
# it. No root: the toolchain lives in the project, the templates in the user's
# own Godot directory.
#
# Moved here from `.build-win/`, which is not tracked. See fetch.sh for why the
# working directory is still `.build-win/`.
set -u
WORK="$(dirname "$0")/../../.build-win"
mkdir -p "$WORK" || exit 1
cd "$WORK" || exit 1

if [ ! -x toolchain/bin/x86_64-w64-mingw32-clang ]; then
  mkdir -p toolchain
  echo "unpacking llvm-mingw..."
  tar -xf llvm-mingw.tar.xz -C toolchain --strip-components=1 || exit 1
fi
echo "clang: $(toolchain/bin/x86_64-w64-mingw32-clang --version 2>/dev/null | head -1)"

if [ ! -d sdl3/SDL3-3.4.16 ]; then
  mkdir -p sdl3
  echo "unpacking SDL3..."
  unzip -q -o sdl3-mingw.zip -d sdl3 || exit 1
fi
ls sdl3/ | head -3

tpl="$HOME/.local/share/godot/export_templates/4.7.2.stable"
if [ ! -f "$tpl/windows_release_x86_64.exe" ]; then
  echo "installing export templates..."
  rm -rf /tmp/hf-tpl && mkdir -p /tmp/hf-tpl && unzip -q -o templates.tpz -d /tmp/hf-tpl || exit 1
  mkdir -p "$tpl"
  cp /tmp/hf-tpl/templates/* "$tpl/" 2>/dev/null || cp -r /tmp/hf-tpl/templates/. "$tpl/"
  rm -rf /tmp/hf-tpl
fi
ls "$tpl" | grep -c . | sed 's/^/templates installed: /'
ls "$tpl/windows_release_x86_64.exe" 2>/dev/null && echo "windows template: OK" || echo "windows template: MISSING"

if [ ! -f zlib-1.3.1.tar.gz ]; then
  echo "fetching zlib (the game's PNG writer needs it)..."
  curl -sL -o zlib-1.3.1.tar.gz https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
fi
ls -la zlib-1.3.1.tar.gz 2>/dev/null
