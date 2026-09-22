#!/bin/sh
# reference-frames.sh — pull the comparison frames out of a reference clip.
#
# docs/reference.md is a table of numbers measured off six frames of a video the
# user supplied. Those frames are not in the repository — they are somebody
# else's footage and about a megabyte each — so the numbers have to be
# re-derivable from the clip instead of being trusted. This is the derivation.
#
#   tools/reference-frames.sh CLIP [outdir]
#
# Default outdir is .tmp/ref inside the checkout, which .gitignore already covers.
# It is not /tmp: this project is developed inside a sandbox that gives every
# command an empty /tmp, so frames written there are gone by the next one.
#
# Then:
#
#   tools/look-at-frame.py .tmp/ref/r60.png
#
# and compare against the tables in docs/reference.md.
#
# The six are not arbitrary. 60 and 100 are ordinary combat seconds, chosen
# because they are far from any explosion and so measure the sky and the ships
# rather than a flash. 118.6 and 249.4 are the two capital-ship deaths, chosen
# by finding the brightest frames in the clip. 150 and 200 are spares for when
# one of the others turns out to be unrepresentative.
#
# Seeking is done before -i, which is frame-accurate when re-encoding and skips
# the decode of everything in front of the timestamp. Decoding a five-minute
# 1080p60 clip to sample six frames out of it takes minutes; seeking to them
# takes a second.
set -u

if [ $# -lt 1 ]; then
  echo "usage: $0 CLIP [outdir]" >&2
  exit 64
fi

clip=$1
root=$(cd "$(dirname "$0")/.." && pwd)
out=${2:-$root/.tmp/ref}
[ -f "$clip" ] || { echo "reference-frames: no such file: $clip" >&2; exit 2; }
command -v ffmpeg >/dev/null || { echo "reference-frames: ffmpeg is not installed" >&2; exit 2; }

mkdir -p "$out" || exit 2

for t in 60 100 118.6 150 200 249.4; do
  # -v error and a check on the file afterwards, because ffmpeg exits 0 on a
  # seek past the end of some containers and writes nothing.
  ffmpeg -y -v error -ss "$t" -i "$clip" -frames:v 1 "$out/r$t.png" || exit 3
  [ -s "$out/r$t.png" ] || { echo "reference-frames: nothing written for t=$t" >&2; exit 3; }
  echo "wrote $out/r$t.png"
done
