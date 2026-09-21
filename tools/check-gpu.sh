#!/bin/sh
# check-gpu.sh — what this machine actually renders with, and how fast.
#
# Run this in a terminal on the desktop, not through the agent's sandbox. The
# agent runs inside a bubblewrap container whose /dev is a fresh minimal one, so
# it cannot see /dev/dri even though the machine has it — which means every
# performance figure it has ever quoted is a software-rasteriser figure, and it
# cannot check otherwise from where it sits.
#
# This prints one page. Paste it back and the numbers stop being guesses.
#
#   ./tools/check-gpu.sh

cd "$(dirname "$0")/.." || exit 1

line() { printf '\n── %s\n' "$1"; }

line "graphics device"
if [ -d /dev/dri ]; then
  ls -1 /dev/dri | sed 's/^/  /'
else
  echo "  /dev/dri does not exist -- this is a container, or a machine with no GPU"
fi

if command -v lspci >/dev/null 2>&1; then
  lspci 2>/dev/null | grep -iE 'vga|3d|display' | sed 's/^/  /'
fi

line "what OpenGL is actually using"
if command -v glxinfo >/dev/null 2>&1; then
  glxinfo -B 2>/dev/null | grep -iE 'device|renderer|opengl version|accelerated' | sed 's/^/  /'
else
  echo "  glxinfo is not installed (pacman -S mesa-utils) -- skipping"
fi

line "what Vulkan is actually using"
if command -v vulkaninfo >/dev/null 2>&1; then
  vulkaninfo --summary 2>/dev/null | grep -iE 'deviceName|driverName|apiVersion' | head -6 | sed 's/^/  /'
else
  echo "  vulkaninfo is not installed (pacman -S vulkan-tools) -- skipping"
fi

# The one line that matters: llvmpipe means the CPU is drawing every pixel, and
# anything else means the GPU is.
line "verdict"
if command -v glxinfo >/dev/null 2>&1; then
  r=$(glxinfo -B 2>/dev/null | grep -i "OpenGL renderer" | head -1)
  case "$r" in
    *llvmpipe*|*softpipe*|*swrast*) echo "  SOFTWARE: $r" ;;
    "")                             echo "  could not tell — glxinfo gave nothing" ;;
    *)                              echo "  HARDWARE: $r" ;;
  esac
fi

line "the game, at 1600x900, one frame"
if [ -x ./godot/run.sh ]; then
  start=$(date +%s)
  ./godot/run.sh --headless -- --shot res://../tools-check.png --shot-at 45 2>&1 \
    | grep -E "wrote|ERROR" | sed 's/^/  /'
  end=$(date +%s)
  echo "  wall clock: $((end - start))s (includes engine start and shader compile)"
  echo "  frame: tools-check.png"
else
  echo "  ./godot/run.sh not found -- run this from the checkout"
fi

line "the simulation benchmark, on whatever renderer this is"
if [ -x ./hulkfall ]; then
  ./hulkfall --bench --live 2>&1 | tail -10 | sed 's/^/  /'
else
  echo "  ./hulkfall not built (make)"
fi

cat <<'EOF'

Paste all of the above back. The three lines that matter most are the OpenGL
renderer, the frame's wall clock, and the bench's "full frame" figure.
EOF
