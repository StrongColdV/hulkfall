#!/bin/sh
# fetch-engine.sh — the Godot editor this project is built and run against.
#
# `godot/godot` is 140 MB, downloaded rather than built and identical for every
# checkout. `.gitignore` keeps it out for the same reason as everything else
# there: a repository that carries somebody else's engine binary in every commit
# does not undo a bad edit any better while taking a minute to clone.
#
# That rule has a consequence, and until now nothing in the repository recorded
# the answer to it. A fresh clone has no engine, and the only note of *which*
# engine — 4.7.2-stable, and the URL — lived in `.build-win/fetch.sh`, which is
# not tracked either. This is that note, in the repository.
#
#   tools/fetch-engine.sh           fetch it if it is missing
#   tools/fetch-engine.sh --force   fetch it again
#
# Both the archive and the unpacked binary are checked. The archive check
# catches a truncated or substituted download. The binary check is the one that
# matters, because the binary is what runs: an archive that unpacks to something
# else is refused whatever its own checksum says.
#
# The pins are not copied from a release page. They were taken by downloading
# the official 4.7.2-stable archive and hashing what came out of it, and the
# binary it produced is byte-identical to the one this checkout has been
# developed and verified against.

set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
VERSION=4.7.2-stable
ASSET="Godot_v${VERSION}_linux.x86_64"
URL="https://github.com/godotengine/godot/releases/download/${VERSION}/${ASSET}.zip"
ZIP_SHA256=cadd3204e728a35d3f13adb7fd0d7902636b79f6b95c40c265eb73b6c35329e4
BIN_SHA256=8d106cbe6144c2dc7e881d61d2429c1a8a76e6b22ef48bd5e48dcf934953f71e
DEST="$ROOT/godot/godot"

force=0
[ "${1:-}" = "--force" ] && force=1

# An engine that is already here is checked, not assumed. Re-downloading 75 MB
# because the file exists would be the other way to be wrong.
if [ "$force" -eq 0 ] && [ -x "$DEST" ]; then
  have=$(sha256sum "$DEST" | cut -d' ' -f1)
  if [ "$have" = "$BIN_SHA256" ]; then
    echo "godot: present and pinned ($VERSION)"
    exit 0
  fi
  echo "godot: present, but not the pinned build" >&2
  echo "  expected $BIN_SHA256" >&2
  echo "  found    $have" >&2
  echo "  run with --force to replace it" >&2
  exit 1
fi

tmp="$ROOT/.verify/fetch-engine"
rm -rf "$tmp"
mkdir -p "$tmp"

echo "godot: downloading $VERSION"
if ! curl -fL --progress-bar -o "$tmp/$ASSET.zip" "$URL"; then
  echo "godot: the download failed; nothing was changed" >&2
  rm -rf "$tmp"
  exit 1
fi

echo "godot: checking the archive"
have=$(sha256sum "$tmp/$ASSET.zip" | cut -d' ' -f1)
if [ "$have" != "$ZIP_SHA256" ]; then
  echo "godot: the archive is not the pinned one" >&2
  echo "  expected $ZIP_SHA256" >&2
  echo "  found    $have" >&2
  rm -rf "$tmp"
  exit 1
fi

echo "godot: unpacking"
unzip -q -o "$tmp/$ASSET.zip" -d "$tmp"

echo "godot: checking the binary"
have=$(sha256sum "$tmp/$ASSET" | cut -d' ' -f1)
if [ "$have" != "$BIN_SHA256" ]; then
  echo "godot: the archive unpacked to something else" >&2
  echo "  expected $BIN_SHA256" >&2
  echo "  found    $have" >&2
  rm -rf "$tmp"
  exit 1
fi

# Moved only after both checks pass, so a failed run leaves the tree as it was.
mkdir -p "$(dirname "$DEST")"
mv "$tmp/$ASSET" "$DEST"
chmod +x "$DEST"
rm -rf "$tmp"

echo "godot: $DEST ($(du -h "$DEST" | cut -f1))"
