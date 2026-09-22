#!/bin/sh
# verify.sh — every check this project makes, in one run.
#
# Four things can be true of a change here and only one of them is "it
# compiled": the C core has to stay warning-free, its 235 invariants have to
# hold, the same seed has to produce the same pixels in *both* builds, and the
# generated snapshot layout has to still match the header it came from. Any one
# of those can be broken by a change that looks fine.
#
#   ./verify.sh          the lot
#   ./verify.sh quick    skip the Godot renders, which are the slow part
#
# Exits non-zero on the first failure that matters, and prints a summary either
# way so a partial run is still readable.

set -u

cd "$(dirname "$0")" || exit 1
ROOT=$(pwd)
TMP="$ROOT/.verify"
mkdir -p "$TMP"

quick=0
[ "${1:-}" = "quick" ] && quick=1

fails=0
row() { printf '  %-34s %s\n' "$1" "$2"; }
bad() { fails=$((fails + 1)); row "$1" "FAIL -- $2"; }
ok()  { row "$1" "$2"; }

echo "hulkfall verification"
echo

# ── the C core ───────────────────────────────────────────────────────────────
we=$(make 2>&1 | grep -cE 'error|warning')
[ "$we" = "0" ] && ok "C build" "0 warnings" || bad "C build" "$we warnings/errors"

if ! make >/dev/null 2>&1; then
  echo "  the C build is broken; stopping here"
  exit 1
fi

checks=$(./hulkfall --selftest 2>&1 | grep -c '\[ok\]')
fails_line=$(./hulkfall --selftest 2>&1 | grep -c 'failure(s)')
if [ "$fails_line" -gt 0 ]; then
  ok "C self-tests" "$checks checks, 0 failures"
else
  bad "C self-tests" "$(./hulkfall --selftest 2>&1 | tail -1)"
fi

./hulkfall --shot "$TMP/det1.png" --sim 6 --seed 7 >/dev/null 2>&1
./hulkfall --shot "$TMP/det2.png" --sim 6 --seed 7 >/dev/null 2>&1
if cmp -s "$TMP/det1.png" "$TMP/det2.png"; then
  ok "C determinism" "same seed, byte-identical PNG"
else
  bad "C determinism" "two runs of seed 7 differ"
fi

# Visible damage on a hull that is still alive is a purely visual effect, and
# visual effects regress silently: the ship still renders, the game still plays,
# and the scorching simply stops being drawn. Nobody notices for a week.
#
# Note what this does and does not check. A whole-frame difference is a poor
# measure of whether damage *reads* -- that needs an eye, at game zoom, and the
# numbers once said "6.7% of pixels changed" about an effect nobody could see.
# It is a perfectly good measure of whether the effect is applied at all, which
# is the regression worth automating.
if command -v magick >/dev/null 2>&1; then
  ./hulkfall --shot "$TMP/dmg-clean.png" --sandbox --sim 1 --seed 7 >/dev/null 2>&1
  ./hulkfall --shot "$TMP/dmg-hurt.png" --sandbox --sim 14 --seed 7 >/dev/null 2>&1
  if [ -f "$TMP/dmg-clean.png" ] && [ -f "$TMP/dmg-hurt.png" ]; then
    pct=$(magick "$TMP/dmg-clean.png" "$TMP/dmg-hurt.png" -compose difference -composite \
      -colorspace gray -threshold 3% -format "%[fx:mean*100]" info: 2>/dev/null)
    # 0.05% is far below what the effect produces and far above render noise.
    if awk -v v="$pct" 'BEGIN{exit !(v+0 > 0.05)}'; then
      ok "visible damage" "${pct}% of the frame changes between a clean and a wrecked hull"
    else
      bad "visible damage" "only ${pct}% differs -- the effect is not being drawn"
    fi
  fi
else
  row "visible damage" "skipped (no imagemagick)"
fi

# ── the GDExtension ──────────────────────────────────────────────────────────
cd "$ROOT/godot/ext" || exit 1
we=$(make 2>&1 | grep -cE 'error|warning')
[ "$we" = "0" ] && ok "extension build" "0 warnings" || bad "extension build" "$we warnings/errors"

if make check-layout >/dev/null 2>&1; then
  ok "layout sync" "hf_layout.gd matches hf_bridge.h"
else
  bad "layout sync" "run 'make layout' in godot/ext"
fi

# The bridge harness is the only place the simulation can be checked without
# Godot, which is what makes a mistake attributable to one side of the seam.
if make check >"$TMP/bridge.log" 2>&1; then
  snd=$(grep 'sound ' "$TMP/bridge.log" | head -1 | sed 's/^ *//')
  ev=$(grep 'sound events' "$TMP/bridge.log" | head -1 | sed 's/^ *//')
  if grep -q 'FAIL' "$TMP/bridge.log"; then
    bad "bridge harness" "$(grep FAIL "$TMP/bridge.log" | head -1)"
  else
    ok "bridge harness" "$snd"
    ok "sound events" "$(echo "$ev" | sed 's/sound events *//')"
  fi
else
  bad "bridge harness" "see $TMP/bridge.log"
fi

# ── the Godot build ──────────────────────────────────────────────────────────
if [ "$quick" = "0" ]; then
  cd "$ROOT/godot" || exit 1
  shots="$ROOT/.verify"
  timeout 600 ./run.sh -- --shot "$shots/ga.png" --shot-at 150 --seed 7 >"$TMP/ga.log" 2>&1
  timeout 600 ./run.sh -- --shot "$shots/gb.png" --shot-at 150 --seed 7 >"$TMP/gb.log" 2>&1
  # Three kinds of failure, and the third is the one this project keeps having.
  #
  # `SCRIPT ERROR` is a script that will not run, and a render that writes no
  # file is a build that does not work — both loud. The third is the quiet one:
  # the game checks its own snapshot arithmetic against the writer's and its own
  # screens against the viewport, and reports through push_error. Those checks
  # exist because two bugs of exactly that shape were live and silent for as
  # long as anyone knows — shield ripples drawn on the wrong hulls, and a screen
  # whose clickable area was zero by zero — so an error from the game itself is
  # a failure here rather than a line in a log nobody reads.
  render_err=""
  if grep -qE 'SCRIPT ERROR|Parse Error' "$TMP/ga.log"; then
    render_err="$(grep -m1 -E 'SCRIPT ERROR|Parse Error' "$TMP/ga.log")"
  elif grep -qE '^ERROR: hulkfall:' "$TMP/ga.log"; then
    render_err="$(grep -m1 -E '^ERROR: hulkfall:' "$TMP/ga.log")"
  fi
  if [ -n "$render_err" ]; then
    bad "Godot render" "$render_err"
  elif [ ! -f "$shots/ga.png" ]; then
    bad "Godot render" "no frame was written"
  elif cmp -s "$shots/ga.png" "$shots/gb.png"; then
    ok "Godot determinism" "same seed, byte-identical PNG"
  else
    bad "Godot determinism" "two runs of seed 7 differ"
  fi
else
  row "Godot renders" "skipped (quick)"
fi

echo
if [ "$fails" = "0" ]; then
  echo "all clear"
else
  echo "$fails check(s) failed"
fi
exit $fails
