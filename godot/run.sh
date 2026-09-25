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
#   ./run.sh --gpu           render on the machine's 3D driver (see the warning)
#   ./run.sh -- --shot x.png --shot-at 30     everything after -- goes to the game
#
# The default path is the one that matters, and it is no longer a matter of
# remembering a flag. Left alone, Godot uses `forward_plus`, which is Vulkan;
# Vulkan on this host means Venus, whose work runs on the *host's* GPU through
# virtio-gpu. The queue that carries it is the same one the desktop compositor
# draws through, so a render that saturates it stops the desktop repainting —
# and that is not a theory. It has frozen this machine three times, twice in one
# night, the second time with the game itself running under this script with no
# flags at all, which is what made the cause certain: the "safe" default was not
# safe, because `forward_plus` never consults the software-GL variables this
# script sets below.
#
# So the safe path is now the *only* path unless someone says otherwise out
# loud, and saying so is deliberately awkward: HF_ALLOW_VENUS=1, and only then
# --gpu. A renderer that can end the session is not one to reach for by accident,
# and the accident already happened.
here=$(cd "$(dirname "$0")" && pwd)
export XDG_DATA_HOME="$here/.godothome/data"
export XDG_CONFIG_HOME="$here/.godothome/config"
export XDG_CACHE_HOME="$here/.godothome/cache"
export HF_META_PATH="$here/.godothome/hulkfall.save"
# Cards and the experience bar are off while the tempo and the guns are being
# settled: a screen that stops the world to ask a question nobody can answer yet
# is a screen in the way. Levels are still earned; the offer is dropped. Delete
# this line to have the progression back.
export HF_CARDS=0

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

if [ "$use_gpu" = 1 ] && [ "${HF_ALLOW_VENUS:-}" != "1" ]; then
  cat >&2 <<'EOF'
hulkfall: refusing --gpu.

  Vulkan on this host is Venus, and Venus has frozen this desktop three times,
  the last time from this very script with no flags. If you want it anyway:

      HF_ALLOW_VENUS=1 ./run.sh --gpu

  and understand that a frozen machine is the likely outcome. The default path —
  no flags — renders in software and cannot take the session down.
EOF
  exit 2
fi

if [ "$use_gpu" = 1 ]; then
  # ── the machine's 3D, which on this host means OpenGL ──────────────────────
  #
  # Godot's default is `forward_plus`, which is Vulkan. This VM is launched by
  # Try Omarchy with `virtio-gpu-gl,...,venus=on`, and that launcher documents
  # Venus Vulkan as working, so Vulkan is probably reachable too.
  #
  # It is not used, and that is a decision rather than a limitation. Everything
  # Vulkan would add is either 3D-only (SDFGI, VoxelGI) or belongs to rooms
  # rather than to ships in a void (shadows, SSAO, SSR). The one feature this
  # game actually wants, glow, was measured working in the compatibility
  # renderer: two frames of one fight differ in 90.45% of pixels with it and
  # without it. See docs/next.md 9.
  #
  # An earlier version of this comment said the host "advertises virgl but not
  # venus". That came from a probe, was never re-measured, and the QEMU command
  # line says otherwise. The conclusion survived the correction; the claim did
  # not.
  #
  # Measured, not assumed. tools/gpu-probe on this host reports
  #
  #     renderer: virgl (NVIDIA GeForce RTX 4080 SUPER/PCIe/SSE2)
  #
  # and a 1600x900 frame of the running game comes back in about a second.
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
  # Leave the compositor room. llvmpipe takes one thread per core and a 1600x900
  # frame with bloom keeps them all for minutes, and on this machine that is the
  # one thing that has ever frozen the desktop — measured, every freeze of a
  # whole evening lines up with a software render. Two cores fewer than the
  # machine has, and the process at the back of the queue, so a frame takes
  # longer and the desktop keeps drawing while it does. (Plain saturation is not
  # enough to freeze it — eight spinning shells leave the compositor answering
  # in 68ms — so this is not the whole story, but it is the cheapest half of it.)
  if [ -z "${LP_NUM_THREADS:-}" ]; then
    cores=$(nproc 2>/dev/null || echo 4)
    [ "$cores" -gt 2 ] && export LP_NUM_THREADS=$((cores - 2)) || export LP_NUM_THREADS=1
  fi
  HF_NICE="nice -n 15"
  # Point the Vulkan loader at the software ICD and nothing else. Naming the one
  # that is safe is stronger than hoping the loader picks it: with
  # VK_ICD_FILENAMES set, a driver that would hang is not merely deprioritised,
  # it is invisible.
  for icd in /usr/share/vulkan/icd.d/lvp_icd.*.json; do
    [ -f "$icd" ] && export VK_ICD_FILENAMES="$icd"
  done
fi

if [ "${HF_NICE:-}" != "" ] && command -v nice >/dev/null 2>&1; then
  exec $HF_NICE "$here/godot" --path "$here" "$@"
fi
exec "$here/godot" --path "$here" "$@"
