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
# Пропуск — это не успех. Он молчит, поэтому его нельзя спутать с проверкой,
# которая прошла: строка так и говорит, что её не было.
skip() { row "$1" "skip -- $2"; }

echo "hulkfall verification"
echo

# ── the C core ───────────────────────────────────────────────────────────────
we=$(make 2>&1 | grep -cE 'error|warning')
[ "$we" = "0" ] && ok "C build" "0 warnings" || bad "C build" "$we warnings/errors"

if ! make >/dev/null 2>&1; then
  echo "  the C build is broken; stopping here"
  exit 1
fi

# The exit code, not a substring of the summary.
#
# This used to grep the output for `failure(s)` and treat a hit as success — but
# the summary is `hulkfall: N failure(s)` and it says that when N is zero too, so
# the branch that reports a failure was unreachable and the line said "0
# failures" over a suite that was red. It is the same failure the project already
# paid for once: a check that cannot fail is worse than no check, because it is
# believed. The suite runs once here and its code is what is reported.
selftest_out=$(./hulkfall --selftest 2>&1)
selftest_rc=$?
checks=$(printf '%s\n' "$selftest_out" | grep -c '\[ok\]')
if [ "$selftest_rc" -eq 0 ]; then
  ok "C self-tests" "$checks checks, 0 failures"
else
  bad "C self-tests" "$(printf '%s\n' "$selftest_out" | tail -1)"
fi

./hulkfall --shot "$TMP/det1.png" --sim 6 --seed 7 >/dev/null 2>&1
./hulkfall --shot "$TMP/det2.png" --sim 6 --seed 7 >/dev/null 2>&1
if cmp -s "$TMP/det1.png" "$TMP/det2.png"; then
  ok "C determinism" "same seed, byte-identical PNG"
else
  bad "C determinism" "two runs of seed 7 differ"
fi

# Visible damage on a hull that is still alive was checked here, by rendering the
# destruction sandbox twice and diffing the two frames. That asked a question
# about the artwork through a renderer, and needed imagemagick to answer it.
#
# The artwork is where the damage actually lives: scorching is baked into the
# hull's sprite by ship.c, not painted on by whichever renderer draws it. So the
# check is in the self-test now, as test_damage_reaches_artwork — a hull is shot
# up and the test asserts that damage on living modules changes the sprite's
# pixels. Same property, measured where it happens, with no imagemagick and no
# second renderer to keep alive.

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

# ── the shape of an explosion ────────────────────────────────────────────────
#
# The player's report was a shape: "один яркий расширяющийся залитый круг" must
# not happen, and an explosion must be "небольшими вспышками". That is a claim
# about area over time and it can be counted, which matters because this project
# has already paid once for judging an effect by eye and being wrong about
# whether it was visible at all. Staged by the C renderer at four ages, measured
# by tools/check-explosion.py. See that file for why two earlier versions of the
# same check were wrong.
mkdir -p "$TMP/blast"
for age in 0.08 0.20 0.45 0.90; do
  ./hulkfall --shot "$TMP/blast/g-$age.png" --sim 8 --seed 7 --blast "$age" >/dev/null 2>&1
done
if python3 "$ROOT/tools/check-explosion.py" "$TMP"/blast/g-*.png >"$TMP/blast.log" 2>&1; then
  ok "explosion shape" "$(grep -m1 'largest over smallest' "$TMP/blast.log" | sed 's/^ *//')"
else
  bad "explosion shape" "$(grep -m1 FAIL "$TMP/blast.log" | sed 's/^ *//') — see $TMP/blast.log"
fi

# ── the wound the GPU path draws ─────────────────────────────────────────────
#
# Item 0.5's acceptance test, taken without a renderer. The harness dumps, for
# hulls out of a live fight, the three things the shader is given — the pristine
# artwork, the sprite C baked for that hull, and the module grid — and
# tools/check-damage.py replays the shader's damage path over them in Python and
# compares the result against what C drew.
#
# This is the check that decided the design twice. Its first two versions had the
# shader erasing dead modules and restoring wounded ones from the clean copy;
# measured, that removed 537, 171 and 167 pixels C paints and replaced thousands
# more, because C does not erase or restore — it paints over. The number below is
# zero for exactly that reason, and it is the number that has to stay zero.
mkdir -p "$TMP/damage"
rm -f "$TMP"/damage/*
HF_DUMP_DAMAGE="$TMP/damage" "$ROOT/godot/ext/hf_bridge_check" 7 120 >/dev/null 2>&1
if python3 "$ROOT/tools/check-damage.py" "$TMP/damage" >"$TMP/damage.log" 2>&1; then
  ok "gpu damage path" "$(tail -1 "$TMP/damage.log")"
else
  bad "gpu damage path" "$(grep -m1 FAIL "$TMP/damage.log" | sed 's/^ *//') — see $TMP/damage.log"
fi

# ── every shader compiles ────────────────────────────────────────────────────
#
# Before the scripts and before anything is launched, because the renderer on
# this machine is the one that has frozen the desktop and a shader that does not
# compile does not stop the game: it stops the *material*, and every hull drawn
# with it comes out unlit or invisible while the run carries on. glslangValidator
# is a real GLSL front end, so the arithmetic is checked here instead of by
# launching the thing that cannot afford to be launched.
if python3 "$ROOT/tools/check-shader.py" >"$TMP/shaders.log" 2>&1; then
  ok "shaders" "$(grep -c 'compiles' "$TMP/shaders.log") compile"
else
  bad "shaders" "$(grep -m1 FAILED "$TMP/shaders.log" | sed 's/^ *//') — see $TMP/shaders.log"
fi

# ── the drawing pipeline reads its own formats ──────────────────────────────
#
# Two rows, and they are the ones that make the art path trustworthy rather than
# merely present. `check-psd.py` writes a PSD from the published layout and reads
# it back — layers, masks, RLE, 8 and 16 bit, RGB/GREY/CMYK, non-ASCII names —
# and it writes that file *without* the reader, so agreement between them means
# something. `check-parts.py` then takes layered documents and flat pairs apart
# and checks the answer against the pixels it built them from.
#
# Both are pure Python and take about a minute together. They are here rather
# than in a separate script because the pipeline is what turns a drawing into a
# ship, and a ship whose parts are off by two pixels is a turret that rotates
# around a point beside itself — which is invisible in a screenshot and obvious
# in the game.
if python3 "$ROOT/tools/check-psd.py" >"$TMP/psd.log" 2>&1; then
  ok "psd" "$(grep -o '[0-9]* checks, 0 failed' "$TMP/psd.log" | tail -1)"
else
  bad "psd" "$(grep -m1 '^  - ' "$TMP/psd.log" | sed 's/^ *- *//') — see $TMP/psd.log"
fi
if python3 "$ROOT/tools/check-parts.py" >"$TMP/parts.log" 2>&1; then
  ok "parts" "$(grep -o '[0-9]* checks, 0 failed' "$TMP/parts.log" | tail -1)"
else
  bad "parts" "$(grep -m1 '^  - ' "$TMP/parts.log" | sed 's/^ *- *//') — see $TMP/parts.log"
fi

# The armour layout is derived from the author's own sheet: zones by colour, plates
# as connected regions between her black seams. The derivation has four chances to
# go quietly wrong — wrong panel, wrong registration, wrong brightness threshold,
# wrong plate seams — and every one of them produces a picture that still looks like
# an armour layout. So the row re-derives the maps and the JSON from the sheet and
# compares them byte for byte against what is committed, and it prints the IoU of
# the panel-to-sprite fit: below 0.75 the seam layout no longer lines up with the
# sprite and the plates mean nothing.
if python3 "$ROOT/tools/filia-plates.py" --check >"$TMP/plates.log" 2>&1; then
  ok "plates" "$(grep -o 'IoU [0-9.]*, [0-9]* плит' "$TMP/plates.log" | tail -1)"
else
  bad "plates" "$(grep -m1 -E '^(совмещение|карта|IoU|нет)' "$TMP/plates.log") — see $TMP/plates.log"
fi

# ── the drawing survives the move to 3D ──────────────────────────────────────
#
# This row draws the player hull through a real Godot viewport — orthographic
# camera, one art pixel to one world unit — and compares the result with the PNG
# the pipeline assembled. It is here because moving the client to 3D is only safe
# if the drawing comes out of the move unchanged, and "unchanged" is exactly the
# kind of claim that a screenshot appears to confirm and a diff does not.
#
# The check runs both ways a ship can reach a 3D scene (Sprite3D, and a textured
# QuadMesh). They measured identical, which is why both are run: an agreement that
# is only remembered is not an agreement.
#
# It launches Godot, so it needs a display and about two seconds; it is skipped
# where there is none rather than reported as a failure.
if [ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
  skip "3d parity" "нет дисплея"
elif python3 "$ROOT/tools/check-3d-parity.py" >"$TMP/parity3d.log" 2>&1; then
  ok "3d parity" "$(awk -F'[ :]+' '/проверок, 0 отказов/{n+=$3; k++} END{printf "%d checks, %d kinds", n, k}' "$TMP/parity3d.log")"
else
  bad "3d parity" "$(grep -m1 '^  - \|FAIL' "$TMP/parity3d.log" | sed 's/^ *//') — see $TMP/parity3d.log"
fi

# ── every GDScript parses ────────────────────────────────────────────────────
#
# A parse error in one file does not stop the game the way it sounds like it
# should: it stops *that file*, the node comes up as a bare Node2D, and the run
# carries on printing one error per frame. That is how a broken draw_layer.gd
# shipped a build with no world drawn at all — the ships were simulated, the
# snapshot was correct, and the screen was empty — and it hid for an hour because
# the pictures I was taking to check the *plumes* were taken through the same
# broken file and looked merely wrong rather than absent.
#
# `--check-only` compiles a script without running anything, headless, in about a
# second. Every script, every time: the cost of this check is one second times
# the number of files, and the cost of not having it was an evening.
#
# One import first, and it is not optional. A `class_name` reaches other scripts
# through the project's global class cache in `.godot/`, which is a build
# artifact and is not in the repository — so a *new* class_name parses as
# `Identifier "X" not declared in the current scope` in every file that mentions
# it until something imports the project. That looks exactly like a typo and is
# not one; it would have made this check fail on a fresh clone for a reason that
# has nothing to do with the change being checked.
gd_files=$(ls "$ROOT"/godot/scripts/*.gd 2>/dev/null | wc -l)
(cd "$ROOT/godot" && XDG_DATA_HOME="$ROOT/godot/.godothome/data" \
  XDG_CONFIG_HOME="$ROOT/godot/.godothome/config" XDG_CACHE_HOME="$ROOT/godot/.godothome/cache" \
  timeout 300 ./godot --headless --path . --import >/dev/null 2>&1)
gd_bad=0
gd_first=""
for gd in "$ROOT"/godot/scripts/*.gd; do
  [ -f "$gd" ] || continue
  gd_out=$(cd "$ROOT/godot" && XDG_DATA_HOME="$ROOT/godot/.godothome/data" \
    XDG_CONFIG_HOME="$ROOT/godot/.godothome/config" XDG_CACHE_HOME="$ROOT/godot/.godothome/cache" \
    timeout 120 ./godot --headless --path . --check-only --script "res://scripts/$(basename "$gd")" 2>&1 |
    grep -m1 -E "SCRIPT ERROR|Parse Error|Failed to load script")
  if [ -n "$gd_out" ]; then
    gd_bad=$((gd_bad + 1))
    [ -z "$gd_first" ] && gd_first="$(basename "$gd"): $gd_out"
  fi
done
if [ "$gd_bad" = "0" ]; then
  ok "GDScript parse" "$gd_files scripts, all parse"
else
  bad "GDScript parse" "$gd_bad of $gd_files fail — $gd_first"
fi

# ── the shipyard editor ──────────────────────────────────────────────────────
#
# One HTML file with no build step, so nothing above can see it: the C suite does
# not load it and Godot never runs it. It carries its own checks in `#selftest`
# mode and tools/shipyard-check.sh runs them in a headless browser — the editor is
# where the ships are drawn, and the arithmetic it does (mirroring, the cell grid,
# the nearest-colour read) is the arithmetic the game then acts on. No chromium
# on the machine means a skipped row, not a red one: no browser is needed to
# build this game.
if command -v chromium >/dev/null 2>&1 || command -v chromium-browser >/dev/null 2>&1 ||
   command -v google-chrome >/dev/null 2>&1 || command -v google-chrome-stable >/dev/null 2>&1; then
  if shipyard_out=$("$ROOT/tools/shipyard-check.sh" 2>&1); then
    ok "shipyard editor" "$(printf '%s\n' "$shipyard_out" | sed 's/^ *shipyard: //')"
  else
    bad "shipyard editor" "$(printf '%s\n' "$shipyard_out" | tr '\n' ' ' | sed 's/  */ /g')"
  fi

  # And the fixture the loader is tested against is drawn by that same editor, so
  # it can go stale: the export changes, the committed fixture does not, and the
  # C test keeps passing over the ship the editor used to draw. Regenerating it
  # and comparing the digest is what closes that loop. The digest covers pixels
  # and fields rather than PNG bytes, so a browser that encodes files differently
  # from the last one is not a failure.
  if fix_out=$("$ROOT/tools/shipyard-fixture.sh" "$ROOT/.verify/yard" 2>&1); then
    fix_got=$(printf '%s\n' "$fix_out" | sed 's/.*: //')
    fix_want=$(python3 -c "import json;print(json.load(open('$ROOT/assets/ships/yard/TEST_YARD.json'))['fixture_digest'])" 2>/dev/null)
    if [ -n "$fix_want" ] && [ "$fix_want" = "$fix_got" ]; then
      ok "shipyard fixture" "the committed ship is what the editor draws now"
    else
      bad "shipyard fixture" "the editor draws a different ship now — run tools/shipyard-fixture.sh"
    fi
  else
    bad "shipyard fixture" "$(printf '%s\n' "$fix_out" | tr '\n' ' ')"
  fi
else
  row "shipyard editor" "skipped (no chromium)"
  row "shipyard fixture" "skipped (no chromium)"
fi

# ── the Godot build ──────────────────────────────────────────────────────────
if [ "$quick" = "0" ]; then
  cd "$ROOT/godot" || exit 1
  shots="$ROOT/.verify"
  # Software, always, and never through the card.
  #
  # This used to render on the GPU whenever /dev/dri was writable, which is what
  # froze this desktop three times: Vulkan here is Venus, its work runs on the
  # host's GPU through virtio-gpu, and the queue it uses is the compositor's. The
  # frames below are for the eye and for byte-identity, and the arithmetic they
  # would check is checked above by the harness from the snapshot both builds
  # write from — so a verification loop that can take the desktop with it buys
  # nothing. Four threads and a low priority keep the desktop drawing.
  export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=4
  export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
  render_gpu=1
  timeout 900 nice -n 15 ./godot --path . --rendering-method gl_compatibility \
    --rendering-driver opengl3 -- --shot "$shots/ga.png" --shot-at 150 --seed 7 >"$TMP/ga.log" 2>&1
  timeout 900 nice -n 15 ./godot --path . --rendering-method gl_compatibility \
    --rendering-driver opengl3 -- --shot "$shots/gb.png" --shot-at 150 --seed 7 >"$TMP/gb.log" 2>&1
  # And the same frame at the other quality, which is the claim the profile makes:
  # it decides what is drawn, never what happens. The simulation half of that is
  # already proven by the C suite; this is the picture half.
  HF_QUALITY=high timeout 900 nice -n 15 ./godot --path . --rendering-method gl_compatibility \
    --rendering-driver opengl3 -- --shot "$shots/gc.png" --shot-at 150 --seed 7 >"$TMP/gc.log" 2>&1
  unset HF_QUALITY
  # And the same frame again with the 3D world built.
  #
  # The client is moving onto the 3D renderer, and this is the row that has to
  # hold every step of that move until the step itself is the thing being
  # compared: a live 3D camera under an empty 3D world must leave the 2D frame
  # byte-identical. Without this, a difference in the frame could always be the
  # new branch rather than whatever moved into it, and the parity the probe
  # measured would stop meaning anything the moment it got interesting.
  timeout 900 nice -n 15 ./godot --path . --rendering-method gl_compatibility \
    --rendering-driver opengl3 -- --shot "$shots/gd.png" --shot-at 150 --seed 7 --3d >"$TMP/gd.log" 2>&1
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
  if [ "$render_gpu" = "0" ]; then
    : # nothing was rendered, and the row above already said so
  elif grep -qE 'SCRIPT ERROR|Parse Error' "$TMP/ga.log"; then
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
  if [ -f "$shots/gd.png" ]; then
    if ! cmp -s "$shots/ga.png" "$shots/gd.png"; then
      bad "3d camera" "the frame changed when the 3D world was built"
    elif grep -qE 'SCRIPT ERROR|Parse Error|^ERROR: hulkfall:' "$TMP/gd.log"; then
      bad "3d camera" "$(grep -m1 -E 'SCRIPT ERROR|Parse Error|^ERROR: hulkfall:' "$TMP/gd.log")"
    else
      ok "3d camera" "built and drawing nothing: the frame is byte-identical"
    fi
  fi
  if [ -f "$shots/gc.png" ]; then
    if python3 "$ROOT/tools/check-profiles.py" "$shots/ga.png" "$shots/gc.png" >"$TMP/profiles.log" 2>&1; then
      ok "quality profiles" "$(grep -m1 'mean channel delta' "$TMP/profiles.log" | sed 's/^ *//')"
    else
      bad "quality profiles" "$(grep -m1 FAIL "$TMP/profiles.log" | sed 's/^ *//') — see $TMP/profiles.log"
    fi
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
