#!/bin/sh
# shot-nofocus.sh — render a frame without taking the keyboard away from the
# person playing.
#
#   godot/tools/shot-nofocus.sh OUT.png [run.sh arguments...]
#
# For example:
#   godot/tools/shot-nofocus.sh /tmp/fight.png --shot-at 55 --seed 7 --bot swarm
#
# Why this exists. A Godot render has to open a window — `--headless` swaps in
# the dummy rendering driver and `get_viewport().get_texture()` comes back
# empty, so there is no windowless way to get a frame out of this project's
# presentation layer. That window takes focus, and on this machine the game is
# usually running in another window while the work is being done; twice now a
# visual check was deferred for hours because the only way to take it was to
# interrupt a run. Deferring it is worse than it sounds: the artwork was tuned
# against dumped sprites for a whole pass, and the numbers that came out of that
# were wrong for the game — see the light budget note in docs/plan.md.
#
# What it does. Starts the render in the background, and for as long as the
# render lives, keeps handing focus back to the game window after every
# dispatch. The shot window still appears and is still drawn; it simply does not
# keep the keyboard. Total time away from the game is a fraction of a second,
# spread over the second or two the render takes.
#
# If the game is not running there is nothing to hand focus back to, and the
# loop is harmless. HF_REFOCUS_CLASS overrides the window class to refocus.
#
# Exits with the render's own status (see gpu-shot.sh: 2 no render, 3 a bad one).
set -u

if [ $# -lt 1 ]; then
  echo "usage: $0 OUT.png [run.sh arguments...]" >&2
  exit 64
fi

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CLASS=${HF_REFOCUS_CLASS:-Hulkfall}
LOG=${HF_SHOT_LOG:-"$ROOT/.tmp/shot-nofocus.log"}
mkdir -p "$(dirname "$LOG")" 2>/dev/null || true

"$ROOT/godot/tools/gpu-shot.sh" "$@" >"$LOG" 2>&1 &
shot=$!

# Up to a minute of polling: a shot is one to two seconds when it goes directly
# to the GPU and much longer through the queue, and this loop must outlive it.
i=0
while [ "$i" -lt 300 ]; do
  if ! kill -0 "$shot" 2>/dev/null; then
    break
  fi
  hyprctl dispatch "hl.dsp.focus({window=\"class:$CLASS\"})" >/dev/null 2>&1
  sleep 0.2
  i=$((i + 1))
done

wait "$shot"
status=$?
# Once more, because the window is destroyed after the render finishes and the
# compositor may hand focus to whatever is next at that moment.
hyprctl dispatch "hl.dsp.focus({window=\"class:$CLASS\"})" >/dev/null 2>&1

cat "$LOG"
echo "shot-nofocus: render exited $status (focus returned to class:$CLASS)"
exit "$status"
