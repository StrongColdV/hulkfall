#!/bin/sh
# balance.sh — how the bots actually fare, across bots and seeds.
#
# Anything that changes enemy behaviour, wave composition or weapon numbers
# moves the balance, and the only honest way to know how is to fly it. The
# bridge harness already runs a bot for a fixed number of seconds and reports
# how long the player lasted, whether the run ended and how many kills it got;
# this just does that across a grid instead of one point, because one number
# from one seed is not a measurement.
#
#   godot/tools/balance.sh [seconds]
#
# It builds the harness itself, so it always measures the current tree.
#
# What to look for. A bot that survives the full time never lost, and a bot
# that dies in a handful of seconds was never in a fight; both are broken in
# different ways. The interesting column is the spread across seeds: an enemy
# force that produces the same result on every seed is a force with one idea.
set -u

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SECS=${1:-120}
BOTS=${HF_BALANCE_BOTS:-"idle swarm duel kite spiral"}
SEEDS=${HF_BALANCE_SEEDS:-"7 11 23 42"}
HARNESS="$ROOT/godot/ext/hf_bridge_check"

make -s -C "$ROOT/godot/ext" hf_bridge_check >/dev/null 2>&1 || {
  echo "balance: could not build the harness" >&2
  exit 1
}

printf '%-8s %-6s %8s %8s %7s\n' BOT SEED "SURVIVED" OUTCOME KILLS
for bot in $BOTS; do
  for seed in $SEEDS; do
    line=$("$HARNESS" "$seed" "$SECS" "$bot" 2>/dev/null |
      grep -m1 '^  run ')
    # "  run           time 20.0s  outcome 0  level 0  kills 2"
    t=$(printf '%s\n' "$line" | sed -n 's/.*time \([0-9.]*\)s.*/\1/p')
    o=$(printf '%s\n' "$line" | sed -n 's/.*outcome \([0-9-]*\).*/\1/p')
    k=$(printf '%s\n' "$line" | sed -n 's/.*kills \([0-9]*\).*/\1/p')
    printf '%-8s %-6s %8s %8s %7s\n' "$bot" "$seed" "${t:--}" "${o:--}" "${k:--}"
  done
done
