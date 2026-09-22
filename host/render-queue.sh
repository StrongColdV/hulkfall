#!/bin/sh
# render-queue.sh — let the agent render on the GPU without giving it the GPU.
#
# The problem this solves. The agent runs inside a bubblewrap container whose
# /dev is a fresh minimal one, so it cannot open /dev/dri and cannot fix that
# from where it sits. Its own renders therefore go through llvmpipe: minutes per
# frame at 1600x900, where the card takes seconds. Asking the user to run a
# command each time works, and it puts a person in the middle of every visual
# check.
#
# So: run this once, leave it running, and the loop closes without anyone in it.
# The agent drops a plain text file into the checkout describing what it wants;
# this renders it on the GPU and writes the result back where the agent can read
# it.
#
#   ./host/render-queue.sh            watch the checkout, render what is asked
#   ./host/render-queue.sh --once     handle one request and exit
#
# The agent writes   .render/request      one line of arguments for godot/run.sh
# this writes        .render/log          everything the render printed
#                    .render/done         exists when the result is ready
#
# It runs the same run.sh a person would, with --gpu, from the same checkout.
# Nothing else is touched: no installs, no configuration, and the only files it
# writes are inside .render/ and godot/shots/.
#
# Stop it with Ctrl+C. It holds no lock and leaves nothing running.

set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
Q="$ROOT/.render"
ONCE=0
[ "${1:-}" = "--once" ] && ONCE=1

mkdir -p "$Q"

echo "hulkfall: render queue watching $Q"
echo "hulkfall: the agent drops .render/request; results land in .render/log"
echo "hulkfall: Ctrl+C to stop"
echo

# The queue is a directory rather than a socket or a pipe on purpose: both sides
# can be killed at any moment, and a file either exists or it does not. A pipe
# that dies takes the protocol with it and leaves whoever is waiting waiting.

while :; do
  if [ -f "$Q/request" ]; then
    # Take it before doing anything, so a second request arriving mid-render is
    # not swallowed by the one in flight.
    mv "$Q/request" "$Q/running"
    rm -f "$Q/done"

    args=$(cat "$Q/running")
    printf 'hulkfall: rendering: %s\n' "$args"

    start=$(date +%s)
    # Bounded. A render that hangs must not hold the queue for ever, and one did:
    # a script that failed to parse left the game sitting on an empty window with
    # nothing to quit it, so there was no exit to wait for. The queue waited
    # anyway, and every request behind it waited with it.
    # shellcheck disable=SC2086
    ( cd "$ROOT" && timeout "${HF_RENDER_TIMEOUT:-300}" ./godot/run.sh --gpu $args ) > "$Q/log" 2>&1
    status=$?
    end=$(date +%s)

    {
      echo
      echo "--- exit status $status, $((end - start))s wall clock ---"
    } >> "$Q/log"

    rm -f "$Q/running"
    # Written last, and that is the whole protocol: the agent polls for this
    # file and must never read a half-written log.
    : > "$Q/done"

    if [ "$status" -eq 124 ]; then
      printf 'hulkfall: render TIMED OUT after %ss and was killed; see %s/log\n' \
        "${HF_RENDER_TIMEOUT:-300}" "$Q"
    elif [ "$status" -ne 0 ]; then
      printf 'hulkfall: render FAILED (status %d); see %s/log\n' "$status" "$Q"
    else
      printf 'hulkfall: rendered in %ds\n' "$((end - start))"
    fi
  fi

  [ "$ONCE" = 1 ] && exit 0
  sleep 2
done
