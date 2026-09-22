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

# ── refuse to measure a build that is not the current one ────────────────────
#
# The extension has two build products — the .so Godot loads and the check
# harness — and building one does not build the other. `make check` builds the
# harness; a shot runs the .so. So a change can be written, compiled, verified by
# the check, and then photographed through a library that predates it.
#
# That is not hypothetical and it is not cheap: two frames came back byte for
# byte identical to the frames taken before the fix, which reads as "the change
# did nothing" and is really "the change was never loaded". Comparing mtimes
# costs nothing and settles it before the render starts, so the answer arrives
# before the wait rather than after it.
#
# HF_SHOT_ALLOW_STALE=1 is the way out when a stale frame is genuinely what is
# wanted — measuring the old build against the new one on purpose.
if [ -z "${HF_SHOT_ALLOW_STALE:-}" ]; then
  so="$ROOT/godot/ext/libhulkfall_godot.so"
  if [ ! -f "$so" ]; then
    echo "gpu-shot: no $so; build it with 'make -C godot/ext'" >&2
    exit 4
  fi
  # src/main.c and hf_bridge_check.c are excluded on purpose: main.c owns a
  # command line and the check harness owns a main() of its own, and the
  # extension's makefile filters both out. They are the two sources that cannot
  # change what a frame looks like. Counting them made the guard cry wolf every
  # time either was touched, and a guard that fires on what cannot matter is one
  # people learn to skip.
  stale=$(find "$ROOT/src" "$ROOT/godot/ext" \( -name '*.c' -o -name '*.h' \) \
    ! -path "$ROOT/src/main.c" ! -path "$ROOT/godot/ext/hf_bridge_check.c" -newer "$so" 2>/dev/null | head -5)
  if [ -n "$stale" ]; then
    echo "gpu-shot: the extension predates these sources, so the shot would not contain them:" >&2
    echo "$stale" | sed 's/^/  /' >&2
    echo "gpu-shot: run 'make -C godot/ext', or set HF_SHOT_ALLOW_STALE=1 to measure the old build" >&2
    exit 4
  fi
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
