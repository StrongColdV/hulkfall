#!/bin/sh
# gpu-shot.sh — ask the render queue for one screenshot, and wait for it.
#
# The queue (host/render-queue.sh) runs outside the sandbox, because the sandbox
# has no /dev/dri and therefore no GPU: an agent's own renders go through
# llvmpipe, which is minutes per frame where the card takes a second. The queue
# is the only GPU path, so every visual check goes through this.
#
#   godot/tools/gpu-shot.sh OUT.png [more arguments for run.sh...]
#
# For example:
#   godot/tools/gpu-shot.sh /tmp/lit.png --shot-at 150 --seed 7
#
# The protocol is two files in .render/, written by host/render-queue.sh: drop
# `request`, wait for `done`. `done` is written last, so a log read after it
# appears is never a half-written one.
#
# Exits 2 if the queue never answered, 3 if the log contains an error the caller
# should see, 0 otherwise. The wait is bounded by HF_SHOT_WAIT seconds.
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
Q="$ROOT/.render"
WAIT=${HF_SHOT_WAIT:-180}

if [ $# -lt 1 ]; then
  echo "usage: $0 OUT.png [run.sh arguments...]" >&2
  exit 64
fi

out=$1
shift

mkdir -p "$Q"

# One caller at a time. The queue identifies a request by a fixed filename, so
# two callers that overlap clobber each other's request and done marker — and
# then one of them is told "exit status 0" about a render that was somebody
# else's, or about no render at all. That happened, and it cost an afternoon of
# believing a change had broken the shot path.
#
# An atomic mkdir is the lock: it either succeeds or it does not. A caller that
# was killed leaves the lock behind, so a lock older than any render could
# plausibly take is broken rather than waited on for ever.
LOCK="$Q/.shot-lock"
held=0
while ! mkdir "$LOCK" 2>/dev/null; do
  if [ -n "$(find "$LOCK" -maxdepth 0 -mmin +2 2>/dev/null)" ]; then
    echo "gpu-shot: breaking a stale queue lock" >&2
    rmdir "$LOCK" 2>/dev/null || true
    continue
  fi
  held=$((held + 1))
  if [ "$held" -ge "$WAIT" ]; then
    echo "gpu-shot: another caller has held the queue for ${WAIT}s" >&2
    exit 2
  fi
  sleep 1
done
trap 'rmdir "$LOCK" 2>/dev/null' EXIT INT TERM

# A `done` left over from an earlier render would be read as this one finishing,
# which is the one way this protocol can lie.
rm -f "$Q/done"

# shellcheck disable=SC2086
printf -- '-- --shot %s %s\n' "$out" "$*" > "$Q/request"

i=0
while [ "$i" -lt "$WAIT" ]; do
  [ -f "$Q/done" ] && break
  sleep 1
  i=$((i + 1))
done

if [ ! -f "$Q/done" ]; then
  echo "gpu-shot: no answer after ${WAIT}s — is ./host/render-queue.sh running?" >&2
  echo "gpu-shot: it has to be started outside the sandbox and left running." >&2
  exit 2
fi

# Godot is loud about real problems and also about things that do not matter, so
# the filter is the same one verify.sh uses: an ERROR: from the game, or a script
# or shader failure.
problems=$(grep -E "SCRIPT ERROR|Parse Error|SHADER ERROR|^ERROR: hulkfall:|^ERROR: Shader|^ERROR: Failed" "$Q/log" || true)
if [ -n "$problems" ]; then
  echo "gpu-shot: the render reported problems:" >&2
  echo "$problems" >&2
  exit 3
fi

if [ ! -f "$out" ]; then
  echo "gpu-shot: the render reported no problem but wrote no $out" >&2
  tail -5 "$Q/log" >&2
  exit 3
fi

grep -E '^hulkfall: wrote|exit status' "$Q/log" || true
echo "gpu-shot: ok — $out"
