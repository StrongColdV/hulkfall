#!/bin/bash
# Everything a Windows build needs, into the project, without root: a
# self-contained llvm-mingw toolchain, SDL3's mingw development package, and
# Godot's export templates. Downloads only; see build-win.sh for the build.
#
# Moved here from `.build-win/`, which is not tracked. The working directory is
# still `.build-win/` — it is created below and stays out of git. Relative to
# this file, that is two levels up.
set -u
WORK="$(dirname "$0")/../../.build-win"
mkdir -p "$WORK" || exit 1
cd "$WORK" || exit 1
api=https://api.github.com/repos

echo "== llvm-mingw =="
url=$(curl -sL "$api/mwingw/llvm-mingw/releases" 2>/dev/null | head -1)
url=$(curl -sL "$api/mstorsjo/llvm-mingw/releases/latest" | grep -o 'https://[^"]*ucrt-x86_64\.tar\.xz' | head -1)
[ -n "$url" ] && curl -sL -o llvm-mingw.tar.xz "$url" && echo "llvm-mingw: $(du -h llvm-mingw.tar.xz | cut -f1)" || echo "llvm-mingw: FAILED"

echo "== SDL3 mingw devel =="
url=$(curl -sL "$api/libsdl-org/SDL/releases/latest" | grep -o 'https://[^"]*SDL3-devel-[0-9.]*-mingw\.zip' | head -1)
[ -n "$url" ] && curl -sL -o sdl3-mingw.zip "$url" && echo "sdl3: $(du -h sdl3-mingw.zip | cut -f1)" || echo "sdl3: FAILED"

echo "== Godot 4.7.2 export templates =="
url=https://github.com/godotengine/godot/releases/download/4.7.2-stable/Godot_v4.7.2-stable_export_templates.tpz
curl -sL -o templates.tpz "$url" && echo "templates: $(du -h templates.tpz | cut -f1)" || echo "templates: FAILED"

ls -la
