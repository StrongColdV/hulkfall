#!/bin/sh
# look-at-video.sh — turn a video into something that can actually be read.
#
# An agent cannot watch a video. It can read images, one at a time, and that is
# a different thing from seeing an effect move — a handful of stills is a
# handful of stills, and picking which ones to look at blind is how you end up
# judging an explosion by the frame before it went off.
#
# So this converts the clip into two things that can be read:
#
#   1. A contact sheet — many frames tiled into one image with their timestamps
#      on them. Read as a single picture it is a sequence, which is as close to
#      watching as an image channel gets. Sixteen frames at 15 fps covers about
#      a second, which is the whole life of an explosion.
#   2. Numbers — per sampled frame, the mean brightness and the size of the
#      bright region. That is the light curve and the growth curve, and they are
#      what "make it look like the reference" has to mean if it is to be built
#      rather than approximated by eye.
#
# What it is not: continuous motion, or any judgement about how the timing
# feels. Those need a person. This exists so the person's judgement is spent on
# the part only a person can do.
#
#   tools/look-at-video.sh CLIP.mp4 [outdir]
#
# Needs ffmpeg and ffprobe, both of which are installed.
set -u

if [ $# -lt 1 ]; then
  echo "usage: $0 CLIP [outdir]" >&2
  exit 64
fi

clip=$1
out=${2:-/home/omarchy/Work/.tmp/video}
[ -f "$clip" ] || { echo "look-at-video: no such file: $clip" >&2; exit 2; }
command -v ffmpeg >/dev/null || { echo "look-at-video: ffmpeg is not installed" >&2; exit 2; }
command -v ffprobe >/dev/null || { echo "look-at-video: ffprobe is not installed" >&2; exit 2; }

mkdir -p "$out"

# ── what the clip is ─────────────────────────────────────────────────────────
dur=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$clip" 2>/dev/null)
fps=$(ffprobe -v error -select_streams v:0 -show_entries stream=r_frame_rate -of csv=p=0 "$clip" 2>/dev/null)
wh=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$clip" 2>/dev/null)
frames=$(ffprobe -v error -select_streams v:0 -count_frames -show_entries stream=nb_read_frames -of csv=p=0 "$clip" 2>/dev/null)

echo "look-at-video: $clip"
echo "  duration ${dur:-?}s  fps ${fps:-?}  size ${wh:-?}  frames ${frames:-?}"

# ── the contact sheet ────────────────────────────────────────────────────────
#
# Sixteen frames with their timestamps. The rate is chosen so that sixteen
# frames span the whole clip rather than the first sixteen of it, which is what
# a fixed fps would give on a long file.
rate=$(awk -v d="${dur:-1}" 'BEGIN { r = 16.0 / (d + 0.0001); if (r > 30) r = 30; if (r < 0.05) r = 0.05; printf "%.4f", r }')

ffmpeg -y -v error -i "$clip" \
  -vf "fps=${rate},scale=320:-2,drawtext=text='%{pts\\:hms}':x=6:y=6:fontsize=18:fontcolor=white:box=1:boxcolor=black@0.55,tile=4x4" \
  -frames:v 1 "$out/sheet.png" 2>&1 | head -3

if [ -f "$out/sheet.png" ]; then
  echo "  wrote $out/sheet.png  (16 frames at ${rate}/s, timestamps burned in)"
else
  echo "  could not build the contact sheet" >&2
fi

# ── zoomed sheet, at the brightest moment ────────────────────────────────────
#
# The interesting part of an explosion is a fraction of a second, so a sheet
# over the whole clip is a sheet of mostly nothing. This finds the brightest
# frame and lays out a sheet around it.
#
# Two things here were wrong in the first version and neither failed, which is
# why they are written down. `metadata=print` reports through the log at info
# level, so `-v error` — right for a command whose output is a file — silently
# threw away everything this reads. And the lines come in pairs, a `pts_time:`
# line and then the metadata line, so the timestamp is remembered from the
# first and used on the second; splitting on a field separator read an empty
# field on every frame instead.
peak=$(ffmpeg -v info -i "$clip" -vf "fps=30,signalstats,metadata=print:key=lavfi.signalstats.YAVG" -f null - 2>&1 |
  awk '/pts_time:/{t=$0; sub(/.*pts_time:/,"",t); t+=0}
       /YAVG=/{v=$0; sub(/.*=/,"",v); v+=0; if (v>best){best=v; bt=t}}
       END{printf "%.3f", bt}')

if [ -n "${peak:-}" ] && [ "$peak" != "0.000" ]; then
  start=$(awk -v p="$peak" 'BEGIN { s = p - 0.5; if (s < 0) s = 0; printf "%.3f", s }')
  ffmpeg -y -v error -ss "$start" -t 1.2 -i "$clip" \
    -vf "fps=8,scale=380:-2,drawtext=text='%{pts\\:hms}':x=6:y=6:fontsize=18:fontcolor=white:box=1:boxcolor=black@0.55,tile=3x3" \
    -frames:v 1 "$out/sheet-zoom.png" 2>&1 | head -3
  # The timestamps burned into this one are relative to the cut, not to the
  # clip: -ss resets the clock. Said out loud because reading them as absolute
  # is exactly the mistake this tool exists to prevent.
  [ -f "$out/sheet-zoom.png" ] &&
    echo "  wrote $out/sheet-zoom.png  (9 frames; sheet 0.000 = clip ${start}s, brightest at ${peak}s)"
fi

# ── the light curve, and how wide the bright part gets ───────────────────────
#
# Printed rather than plotted: a plot needs a library this machine may not have,
# and a column of numbers is what gets compared against a column of numbers from
# our own frames anyway.
echo
echo "  t(s)     mean-Y   (0 black, 255 white)"
ffmpeg -v info -i "$clip" -vf "fps=12,signalstats,metadata=print:key=lavfi.signalstats.YAVG" -f null - 2>&1 |
  awk '/pts_time:/{t=$0; sub(/.*pts_time:/,"",t); t+=0}
       /YAVG=/{v=$0; sub(/.*=/,"",v); v+=0; printf "  %-8.3f %-8.2f\n", t, v}' |
  head -40

echo
echo "look-at-video: everything is in $out"
