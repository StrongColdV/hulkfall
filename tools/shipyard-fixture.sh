#!/bin/sh
# shipyard-fixture.sh — write the shipyard's own fixture ship out as game files.
#
# The editor draws a small ship deterministically in `#fixture` mode and prints
# it as one JSON blob: the artwork, the section map, the description, and a
# digest of the two. This unpacks that into the three files the game reads. The
# C self-test then loads the committed copy and checks the anatomy that came out
# of it, and verify.sh regenerates the fixture and compares the digest — so a
# change in the editor's export that the loader cannot read fails a build here
# rather than in somebody's battle three weeks later.
#
# The digest covers the pixels and the description, not the PNG bytes: a browser
# that encodes PNGs differently from the last one must not fail a build.
#
#   tools/shipyard-fixture.sh [outdir]     default: assets/ships/yard
#
# The default is deliberately *not* assets/ships/pirate: the game loads every
# hull in that directory into the enemy roster, and a fixture ship in there would
# be a test blob flying in real battles.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/assets/ships/yard}

BROWSER=${BROWSER:-}
if [ -z "$BROWSER" ]; then
  for c in chromium chromium-browser google-chrome google-chrome-stable chrome; do
    if command -v "$c" >/dev/null 2>&1; then BROWSER=$(command -v "$c"); break; fi
  done
fi
if [ -z "$BROWSER" ]; then
  echo "shipyard-fixture: no chromium on this machine — set BROWSER=/path/to/chromium" >&2
  exit 2
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

run() {
  "$BROWSER" --headless=new --disable-gpu --no-sandbox --hide-scrollbars \
    --user-data-dir="$TMP/profile" --virtual-time-budget=20000 \
    --dump-dom "file://$ROOT/tools/shipyard.html#fixture" > "$TMP/dom.html" 2> "$TMP/err.log"
}
if ! run; then
  "$BROWSER" --headless --disable-gpu --no-sandbox --hide-scrollbars \
    --user-data-dir="$TMP/profile" --virtual-time-budget=20000 \
    --dump-dom "file://$ROOT/tools/shipyard.html#fixture" > "$TMP/dom.html" 2> "$TMP/err.log" || true
fi

mkdir -p "$OUT"
python3 - "$TMP/dom.html" "$OUT" <<'PY'
import base64, html, json, os, re, sys

page = open(sys.argv[1], encoding="utf-8", errors="replace").read()
out = sys.argv[2]
m = re.search(r'<pre id="fixture"[^>]*>(.*?)</pre>', page, re.S)
if not m:
    print("shipyard-fixture: the page printed no fixture — the script did not run", file=sys.stderr)
    sys.exit(2)
blob = json.loads(html.unescape(m.group(1)))
ship, digest = blob["ship"], blob["digest"]
name = re.sub(r"[^A-Za-z0-9_.-]", "_", ship.get("name") or "FIXTURE").upper()

for key, suffix in (("hull", ".png"), ("sections", ".sections.png")):
    url = blob[key]
    head, _, payload = url.partition(",")
    if not head.startswith("data:image/png;base64"):
        print("shipyard-fixture: %s is not a PNG data URL" % key, file=sys.stderr)
        sys.exit(2)
    with open(os.path.join(out, name + suffix), "wb") as f:
        f.write(base64.b64decode(payload))

described = dict(ship)
described["fixture_digest"] = digest
with open(os.path.join(out, name + ".json"), "w", encoding="utf-8") as f:
    json.dump(described, f, ensure_ascii=False, indent=2)
    f.write("\n")

print("  fixture %s: %s" % (name, digest))
PY
