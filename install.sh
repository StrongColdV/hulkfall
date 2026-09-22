#!/usr/bin/env bash
# install.sh — put hulkfall on this machine's application menu.
#
# Writes only into the user's own directories: never /usr, never the system
# Omarchy install. Everything it does is reversible with --uninstall.
#
#   ./install.sh              build and install the Godot build, which is the game
#   ./install.sh --c          install the SDL build instead, which is the harness
#   ./install.sh --uninstall  remove the launcher and icon
#
# The Godot build is the default because it is the product. Everything visual
# happens there now; the SDL build still exists and still builds, but its job is
# to run the 349 simulation tests and write deterministic PNGs for them, and no
# new drawing goes into it.
#
# The two are installed differently and the difference is not cosmetic. The SDL
# build is one file and can be copied anywhere. The Godot build is a *project*:
# the engine, the extension and the scripts have to stay together, so its
# launcher points at run.sh inside the checkout rather than at a copy. Moving
# the checkout breaks the launcher, which is the honest outcome — a launcher
# that silently ran a stale copy of half a project would be worse.
set -euo pipefail

cd "$(dirname "$0")"

BIN_DIR="${HOME}/.local/bin"
APP_DIR="${HOME}/.local/share/applications"
ICON_DIR="${HOME}/.local/share/icons/hicolor/512x512/apps"
DESKTOP="${APP_DIR}/hulkfall.desktop"
ICON="${ICON_DIR}/hulkfall.png"
TARGET="${BIN_DIR}/hulkfall"
# The recorded sounds live beside the data, not beside the binary: ~/.local/bin
# is for executables, and mixing assets into it is how a PATH directory turns
# into a junk drawer.
SND_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/hulkfall/assets/snd"

if [ "${1:-}" = "--uninstall" ]; then
  rm -f "$TARGET" "$DESKTOP" "$ICON"
  rm -rf "${XDG_DATA_HOME:-$HOME/.local/share}/hulkfall/assets"
  command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" 2>/dev/null || true
  echo "hulkfall: removed the binary, launcher, icon and sound assets"
  echo "hulkfall: your progress in \${XDG_DATA_HOME:-~/.local/share}/hulkfall was left alone"
  exit 0
fi

mode=godot
[ "${1:-}" = "--c" ] && mode=c

# Absolute, because both the wrapper in ~/.local/bin and the Exec line in the
# desktop entry are read from a context where the checkout is not the working
# directory. Defined here rather than next to its uses: the first version
# defined it below the wrapper that needed it, and the wrapper was written with
# an empty path.
# --gpu for the Godot build, because without it the launcher starts the game on
# the CPU: Godot defaults to Vulkan, this machine has no hardware Vulkan, and
# the card is reachable only through OpenGL. The flag is what run.sh turns into
# the renderer arguments. See godot/run.sh and docs/host.md.
# The path and the flag are separate variables, and the wrapper below quotes
# them separately. Quoting the pair as one string — which is what this did —
# makes `--gpu` part of the filename, and the installed launcher fails with
# "run.sh --gpu: no such file or directory" while the checkout's own run.sh
# works fine. That is the worst shape for this bug: the thing the developer
# tests is not the thing the user clicks.
RUNNER="$(pwd)/godot/run.sh"
RUNNER_ARGS="--gpu"
[ "$mode" = godot ] || { RUNNER="$TARGET"; RUNNER_ARGS=""; }

echo "hulkfall: building"
if [ "$mode" = godot ]; then
  # The extension is the simulation; the scripts are the game. Both have to be
  # current or the launcher starts something that is not what was built.
  make -s -C godot/ext
else
  make -s
fi

mkdir -p "$BIN_DIR" "$APP_DIR" "$ICON_DIR" "$SND_DIR"

# The icon is rendered by the game itself, from the same hull generator that
# draws the ships, so it cannot drift away from what the game looks like.
echo "hulkfall: rendering the icon"
./hulkfall --icon "$ICON" --size 512x512 >/dev/null

if [ "$mode" = godot ]; then
  # A wrapper rather than a copy, so that `hulkfall` typed in a terminal and
  # `hulkfall` clicked in the menu are the same game. Copying the SDL binary
  # here and pointing the launcher at run.sh left the two disagreeing, which is
  # the worst of both: whichever one you happened to use was "the game".
  cat > "$TARGET" <<WRAP
#!/bin/sh
# Installed by hulkfall/install.sh. Runs the Godot build from the checkout.
exec "${RUNNER}" ${RUNNER_ARGS} "\$@"
WRAP
  chmod +x "$TARGET"
else
  cp -f hulkfall "$TARGET"
  chmod +x "$TARGET"

  # The CC0 recordings. The game looks for them here by absolute path from its
  # own location, so it finds them however it was launched.
  if [ -d assets/snd ]; then
    cp -f assets/snd/*.wav assets/snd/ATTRIBUTION.md "$SND_DIR/" 2>/dev/null || true
    echo "hulkfall: installed $(ls -1 assets/snd/*.wav 2>/dev/null | wc -l) recorded sounds"
  fi
fi

cat > "$DESKTOP" <<EOF
[Desktop Entry]
Type=Application
Name=hulkfall
Comment=Top-down roguelite: tear enemy ships apart, section by section
Exec=${RUNNER}
Icon=hulkfall
Terminal=false
Categories=Game;ArcadeGame;ActionGame;
Keywords=game;roguelite;shooter;space;
StartupNotify=false
EOF

command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APP_DIR" 2>/dev/null || true

echo "hulkfall: installed the $mode build"
if [ "$mode" = godot ]; then
  echo "  runs from $RUNNER"
  echo "  the checkout has to stay where it is; this installs a launcher, not a copy"
else
  echo "  binary   $TARGET"
fi
echo "  launcher $DESKTOP"
echo "  icon     $ICON"
echo
echo "Run it: hulkfall        (or find it in the launcher)"
