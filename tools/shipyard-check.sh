#!/bin/sh
# shipyard-check.sh — run the shipyard's own checks in a headless browser.
#
# The editor is one HTML file with no build step, so nothing else in this project
# can catch a regression in it: the C suite never sees it and Godot never loads it.
# The page therefore carries its own checks, in `#selftest` mode, and this runs
# them and fails on a FAIL line.
#
# Chromium prints the DOM after the page's script has run, so the results are read
# out of the dump — no screenshot, no display, no window. The self-test builds its
# own hulls and says so on screen; a browser opened at #selftest by hand shows the
# same list.
#
# Usage: tools/shipyard-check.sh [path-to-chromium]
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)

BROWSER=${1:-}
if [ -z "$BROWSER" ]; then
  for c in chromium chromium-browser google-chrome google-chrome-stable chrome; do
    if command -v "$c" >/dev/null 2>&1; then BROWSER=$(command -v "$c"); break; fi
  done
fi
if [ -z "$BROWSER" ]; then
  echo "shipyard-check: no chromium on this machine — pass one: tools/shipyard-check.sh /path/to/chromium" >&2
  exit 2
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# --user-data-dir keeps this out of the real browser profile, and the throwaway
# profile is also what makes the run repeatable: no autosave from a previous
# visit is waiting in it.
run() {
  "$BROWSER" --headless=new --disable-gpu --no-sandbox --hide-scrollbars \
    --user-data-dir="$TMP/profile" --virtual-time-budget=15000 \
    --dump-dom "file://$ROOT/tools/shipyard.html#selftest" > "$TMP/dom.html" 2> "$TMP/err.log"
}
if ! run; then
  # Older chromium builds know the flag as plain --headless.
  "$BROWSER" --headless --disable-gpu --no-sandbox --hide-scrollbars \
    --user-data-dir="$TMP/profile" --virtual-time-budget=15000 \
    --dump-dom "file://$ROOT/tools/shipyard.html#selftest" > "$TMP/dom.html" 2> "$TMP/err.log" || true
fi

python3 - "$TMP/dom.html" <<'PY'
import html, re, sys
path = sys.argv[1]
try:
    page = open(path, encoding="utf-8", errors="replace").read()
except OSError as err:
    print("shipyard-check: no page dump (%s)" % err)
    sys.exit(2)
m = re.search(r'<pre id="selftest"[^>]*>(.*?)</pre>', page, re.S)
if not m:
    print("shipyard-check: the page produced no self-test output — the script did not run")
    sys.exit(2)
lines = html.unescape(m.group(1)).splitlines()
fails = [l for l in lines if l.startswith("FAIL")]
passes = [l for l in lines if l.startswith("PASS")]
for line in fails:
    print("  " + line)
print("  shipyard: %d checks, %d failed" % (len(passes) + len(fails), len(fails)))
sys.exit(1 if fails else 0)
PY
