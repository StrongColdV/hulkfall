#!/bin/sh
# gpu-render.sh — ask the render queue for a frame, and wait for it.
#
# The requesting half of host/render-queue.sh. The agent runs this; the user
# runs the queue. See that script for why the split exists.
#
#   ./host/gpu-render.sh --shot res://shots/check.png --shot-at 30
#
# Prints the render's log and returns the render's exit status, so it reads like
# a slow local command rather than a message to a person.

set -u

if [ "${1:-}" = "--help" ] || [ $# -eq 0 ]; then
  sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
fi

ROOT=$(cd "$(dirname "$0")/.." && pwd)
Q="$ROOT/.render"

if [ ! -d "$Q" ]; then
  cat >&2 <<'EOF'
gpu-render: the render queue is not running.

Ask the user to start it in a terminal on the desktop:

    cd ~/Work/hulkfall && ./host/render-queue.sh

It has to be started by them, not by the agent: it is the half that has
/dev/dri, and the agent's container does not.
EOF
  exit 1
fi

# A stale result read as a fresh one is the obvious failure of a file-based
# protocol, so the marker is removed before the request goes in, not after.
rm -f "$Q/done" "$Q/log"

printf '%s\n' "$*" > "$Q/request"

waited=0
while [ ! -f "$Q/done" ]; do
  sleep 1
  waited=$((waited + 1))
  if [ "$waited" -gt 600 ]; then
    echo "gpu-render: no answer after 10 minutes; is the queue still running?" >&2
    rm -f "$Q/request"
    exit 1
  fi
done

cat "$Q/log"
status=$(sed -n 's/^--- exit status \([0-9]*\),.*/\1/p' "$Q/log" | tail -1)
exit "${status:-0}"
