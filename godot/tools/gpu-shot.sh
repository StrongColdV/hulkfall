#!/bin/sh
# gpu-shot.sh — render one frame on the GPU, and wait for it.
#
#   godot/tools/gpu-shot.sh OUT.png [more arguments for run.sh...]
#
# For example:
#   godot/tools/gpu-shot.sh /tmp/lit.png --shot-at 150 --seed 7 --zoom 3
#
# Two ways to get a frame, tried in that order.
#
# 1. **Directly**, if this process can open /dev/dri. One to two seconds, and
#    nobody else is involved. This is the one to want.
#
# 2. **Through host/render-queue.sh**, which renders outside the sandbox. That
#    exists because DSH mounts a fresh minimal /dev with no /dev/dri in it, so
#    the agent cannot open the card at all — and the queue needs a person to
#    keep it running, which puts a human in the middle of every visual check.
#
# The fallback stays because the GPU cannot be assumed present: a machine
# without the passthrough should still be able to render, slowly and with
# someone watching, rather than fail with no explanation. But which way it went
# is printed — a silent fallback to the slow path is how an afternoon gets spent
# believing a change made rendering slower.
#
# Exits 2 if no render happened, 3 if one happened badly, 0 otherwise.
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
Q="$ROOT/.render"
WAIT=${HF_SHOT_WAIT:-180}
LIMIT=${HF_SHOT_TIMEOUT:-300}

if [ $# -lt 1 ]; then
  echo "usage: $0 OUT.png [run.sh arguments...]" >&2
  exit 64
fi

out=$1
shift

# The render node is world-writable where the passthrough is set up; card0 is
# not always, so either one counts.
if [ -w /dev/dri/renderD128 ] || [ -w /dev/dri/card0 ]; then
  MODE=direct
else
  MODE=queue
fi

if [ "$MODE" = direct ]; then
  LOG=$(mktemp)
  # shellcheck disable=SC2086
  timeout "$LIMIT" "$ROOT/godot/run.sh" --gpu -- --shot "$out" $* > "$LOG" 2>&1
  status=$?
  if [ "$status" -eq 124 ]; then
    echo "gpu-shot: direct render timed out after ${LIMIT}s; see $LOG" >&2
    exit 3
  fi
else
  echo "gpu-shot: no /dev/dri here, falling back to the render queue" >&2
  mkdir -p "$Q"

  # One caller at a time. The queue identifies a request by a fixed filename,
  # so two callers that overlap clobber each other's request and done marker —
  # and then one of them is told "exit status 0" about a render that was
  # somebody else's, or about no render at all. That happened, and it cost an
  # afternoon of believing a change had broken the shot path.
  #
  # An atomic mkdir is the lock: it either succeeds or it does not. A caller
  # that was killed leaves the lock behind, so a lock older than any render
  # could plausibly take is broken rather than waited on for ever.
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

  # A `done` left over from an earlier render would be read as this one
  # finishing, which is the one way this protocol can lie.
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
  LOG="$Q/log"
fi

# Godot is loud about real problems and also about things that do not matter,
# so the filter is narrow: a script, shader or load failure, or an ERROR the
# game itself printed.
problems=$(grep -E "SCRIPT ERROR|Parse Error|SHADER ERROR|^ERROR: hulkfall:|^ERROR: Shader|^ERROR: Failed" "$LOG" || true)
if [ -n "$problems" ]; then
  echo "gpu-shot: the render reported problems:" >&2
  echo "$problems" >&2
  exit 3
fi

if [ ! -f "$out" ]; then
  echo "gpu-shot: the render reported no problem but wrote no $out" >&2
  tail -5 "$LOG" >&2
  exit 3
fi

grep -E '^hulkfall: wrote|exit status' "$LOG" || true
echo "gpu-shot: ok ($MODE) — $out"
