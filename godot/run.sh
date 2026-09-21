#!/bin/sh
# Runs the Godot build with its user data kept inside the project.
#
# Godot writes settings, logs and shader caches to $XDG_DATA_HOME/godot. On a
# sandboxed checkout that directory is not writable, and the failure surfaces as
# "Could not create directory" followed by a scene that mysteriously will not
# load. Pointing the XDG dirs at a folder beside the project keeps the whole
# thing self-contained and disposable.
#
#   ./run.sh                 software rendering; cannot take the session down
#   ./run.sh --gpu           render on the machine's 3D driver
#   ./run.sh -- --shot x.png --shot-at 30     everything after -- goes to the game
here=$(cd "$(dirname "$0")" && pwd)
export XDG_DATA_HOME="$here/.godothome/data"
export XDG_CONFIG_HOME="$here/.godothome/config"
export XDG_CACHE_HOME="$here/.godothome/cache"
export HF_META_PATH="$here/.godothome/hulkfall.save"

use_gpu=0
args=""
for arg in "$@"; do
  if [ "$arg" = "--gpu" ]; then
    use_gpu=1
  else
    args="$args $arg"
  fi
done
# shellcheck disable=SC2086
set -- $args

if [ "$use_gpu" = 1 ]; then
  # ── the machine's 3D, which on this host means OpenGL ──────────────────────
  #
  # Godot's default here is `forward_plus`, which is Vulkan. This host advertises
  # virgl but not venus, so Vulkan has no hardware device to land on and falls
  # back to llvmpipe — which is why the game ran on the CPU even with an RTX
  # 4080 in the machine. The card is reachable, but only through OpenGL, so
  # asking for it means asking for the GL compatibility renderer as well.
  #
  # Measured, not assumed. tools/gpu-probe on this host reports
  #
  #     renderer: virgl (NVIDIA GeForce RTX 4080 SUPER/PCIe/SSE2)
  #
  # and a 1600x900 frame of the running game then came back in seconds.
  #
  # This is still the path that killed a desktop session once, before the probe
  # existed. It has since rendered a full frame without incident, but the
  # default stays software: a renderer that can end the session is not one to
  # reach for by accident.
  set -- --rendering-method gl_compatibility --rendering-driver opengl3 "$@"
  echo "hulkfall: --gpu: OpenGL through virgl" >&2
else
  # ── software, and that is not timidity ────────────────────────────────────
  export LIBGL_ALWAYS_SOFTWARE=1
  export GALLIUM_DRIVER=llvmpipe
  # Point the Vulkan loader at the software ICD and nothing else. Naming the one
  # that is safe is stronger than hoping the loader picks it: with
  # VK_ICD_FILENAMES set, a driver that would hang is not merely deprioritised,
  # it is invisible.
  for icd in /usr/share/vulkan/icd.d/lvp_icd.*.json; do
    [ -f "$icd" ] && export VK_ICD_FILENAMES="$icd"
  done
fi

exec "$here/godot" --path "$here" "$@"
