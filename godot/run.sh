#!/bin/sh
# Runs the Godot build with its user data kept inside the project.
#
# Godot writes settings, logs and shader caches to $XDG_DATA_HOME/godot. On a
# sandboxed checkout that directory is not writable, and the failure surfaces as
# "Could not create directory" followed by a scene that mysteriously will not
# load. Pointing the XDG dirs at a folder beside the project keeps the whole
# thing self-contained and disposable.
#
#   ./run.sh              safe: software rendering, cannot take the session down
#   ./run.sh --gpu        try the machine's 3D, which on this VM is not safe
#   ./run.sh -- --shot x.png --shot-at 30      arguments after -- go to the game
here=$(cd "$(dirname "$0")" && pwd)
export XDG_DATA_HOME="$here/.godothome/data"
export XDG_CONFIG_HOME="$here/.godothome/config"
export XDG_CACHE_HOME="$here/.godothome/cache"
export HF_META_PATH="$here/.godothome/hulkfall.save"

# ── software rendering is the default, and that is not timidity ──────────────
#
# The virtual machine this was developed in advertises virtio-gpu 3D: the kernel
# reports `[drm] features: +virgl +edid +resource_blob +host_visible`, and the
# device negotiates virgl. Using it took the entire graphical session down --
# sddm died and every process on the desktop was killed about twenty seconds
# after the game opened a window.
#
# Whether virgl is *broken* here or merely *unfinished* does not matter for a
# default. A renderer that can end the session is not one to reach for by
# accident, and the cost of avoiding it is speed, which is recoverable, rather
# than an unsaved desktop, which is not.
#
# So: llvmpipe for OpenGL, llvmpipe for Vulkan, and nothing touches /dev/dri.
# `--gpu` opts out and uses whatever the machine has -- do that on real hardware,
# not in a VM whose 3D you have not tested.
use_gpu=0
for arg in "$@"; do
  [ "$arg" = "--gpu" ] && use_gpu=1
done

if [ "$use_gpu" = 0 ]; then
  export LIBGL_ALWAYS_SOFTWARE=1
  export GALLIUM_DRIVER=llvmpipe
  # Point the Vulkan loader at the software ICD and nothing else. Naming the one
  # that is safe is stronger than hoping the loader picks it: with VK_ICD_FILENAMES
  # set, a driver that would hang is not merely deprioritised, it is invisible.
  for icd in /usr/share/vulkan/icd.d/lvp_icd.*.json; do
    [ -f "$icd" ] && export VK_ICD_FILENAMES="$icd"
  done
  # And take the flag itself back out before it reaches Godot, which would treat
  # an unknown argument as a scene to open.
  rest=""
  for arg in "$@"; do
    [ "$arg" = "--gpu" ] || rest="$rest $arg"
  done
  # shellcheck disable=SC2086
  set -- $rest
else
  # Left set so the reason is visible in the log rather than inferred from the
  # absence of an effect.
  echo "hulkfall: --gpu: using the machine's 3D driver" >&2
fi

exec "$here/godot" --path "$here" "$@"
