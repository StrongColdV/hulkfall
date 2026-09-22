#!/bin/sh
# look-at-sound.sh — turn a sound into something that can actually be read.
#
# The same problem as video, and the same shape of answer. An agent cannot hear:
# it reads images and numbers. But sound has a standard picture — the
# spectrogram — where time runs across, frequency runs up, and loudness is
# colour. That is not hearing, and it is a great deal more than nothing: it
# shows what a sound is made of, where it starts, how it decays, and whether it
# is a thud or a hiss.
#
#   tools/look-at-sound.sh FILE_OR_DIR [outdir]
#
# For each sound it writes one PNG — waveform over spectrogram, so the envelope
# and the content are in the same frame — and prints:
#
#   dur    length in seconds
#   peak   loudest sample, dBFS (0 is full scale; -inf is silence)
#   rms    average level, dBFS. Peak alone hides a sound that is one click
#          followed by nothing; these two together do not.
#   bands  a coarse spectrum: how much of the energy is low, mid, high. Two
#          weapons that differ only in pitch still differ here, and two that
#          look identical here will not be told apart by ear either.
#
# What it cannot do: decide whether a sound is good, or whether a railgun and
# an explosion are told apart by a person. It can only show that they *can* be —
# different envelope, different bands — which is a necessary condition and not
# a sufficient one. The listening is still yours.
#
# Needs ffmpeg and ffprobe.
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)

# ffprobe prints 0.150000 and printf under a comma-decimal locale refuses it.
# The tool is numeric output end to end, so it runs in the C locale.
LC_ALL=C
export LC_ALL

if [ $# -lt 1 ]; then
  echo "usage: $0 FILE_OR_DIR [FILE...] [--out DIR]" >&2
  exit 64
fi

# Files first, output directory named. The old form was `FILE [outdir]`, which
# reads the second file as the place to put the pictures and fails with
# "cannot create directory explosion_big.wav: File exists" — a message about the
# wrong thing entirely, from a tool whose whole job is comparing several files.
out=""
files=""
while [ $# -gt 0 ]; do
  case $1 in
    --out) out=$2; shift 2 ;;
    *) files="$files $1"; shift ;;
  esac
done
src=$(printf '%s' "$files" | sed 's/^ *//')
out=${out:-$ROOT/.tmp/sound}
command -v ffmpeg >/dev/null || { echo "look-at-sound: ffmpeg is not installed" >&2; exit 2; }

mkdir -p "$out"

# A directory argument expands to the audio files in it; anything else is taken
# as a list of files.
expanded=""
for a in $src; do
  if [ -d "$a" ]; then
    found=$(find "$a" -maxdepth 1 -type f \( -name '*.wav' -o -name '*.ogg' -o -name '*.mp3' -o -name '*.flac' \) | sort)
    expanded="$expanded $found"
  else
    expanded="$expanded $a"
  fi
done
files=$expanded

[ -n "$files" ] || { echo "look-at-sound: nothing to read in $src" >&2; exit 2; }

printf '%-34s %7s %8s %8s   %s\n' NAME DUR PEAK RMS "BANDS low/mid/high"
for f in $files; do
  name=$(basename "$f")
  stem=$(printf '%s' "$name" | tr ' /' '__')
  png="$out/$stem.png"

  dur=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$f" 2>/dev/null)

  # Waveform on top, spectrogram underneath, in one picture: the envelope is
  # what tells a hit from a hum, and the spectrogram is what tells what it is
  # made of, and a reader wants both without cross-referencing two files.
  #
  # The explicit scale on each branch is not tidiness. `showspectrumpic=s=900x360`
  # does not produce 900x360 — it produced 1182x488 — and `vstack` then refuses
  # the pair, with "could not open encoder before EOF" and no mention of size.
  # Both branches are forced to the same width here so the stack cannot fail on
  # something the filter chose for itself.
  ffmpeg -y -v error -i "$f" -filter_complex \
    "[0:a]showwavespic=s=900x200:colors=white,scale=900:200[w];[0:a]showspectrumpic=s=900x360:color=intensity,scale=900:360[s];[w][s]vstack=inputs=2" \
    -frames:v 1 "$png" 2>/dev/null

  # Levels. `astats` reports through the log at info level, so -v error here
  # would throw away everything this reads — the same trap the video tool has,
  # written down in both places because it costs nothing and it is silent.
  stats=$(ffmpeg -v info -i "$f" -af astats=metadata=1:reset=0 -f null - 2>&1)
  peak=$(printf '%s\n' "$stats" | sed -n 's/.*Peak level dB: *\(-\?[0-9.a-z]*\).*/\1/p' | tail -1)
  rms=$(printf '%s\n' "$stats" | sed -n 's/.*RMS level dB: *\(-\?[0-9.a-z]*\).*/\1/p' | tail -1)

  # A crude three-band split. Not a substitute for looking at the picture; it is
  # there so a list of twenty-two sounds can be scanned without opening twenty-two
  # pictures, and so two candidates can be compared as numbers.
  bands=$(ffmpeg -v info -i "$f" -af "lowpass=f=400,astats=metadata=1:reset=0" -f null - 2>&1 |
    sed -n 's/.*RMS level dB: *\(-\?[0-9.a-z]*\).*/\1/p' | tail -1)
  mid=$(ffmpeg -v info -i "$f" -af "highpass=f=400,lowpass=f=3000,astats=metadata=1:reset=0" -f null - 2>&1 |
    sed -n 's/.*RMS level dB: *\(-\?[0-9.a-z]*\).*/\1/p' | tail -1)
  high=$(ffmpeg -v info -i "$f" -af "highpass=f=3000,astats=metadata=1:reset=0" -f null - 2>&1 |
    sed -n 's/.*RMS level dB: *\(-\?[0-9.a-z]*\).*/\1/p' | tail -1)

  printf '%-34s %7.2f %8s %8s   %s/%s/%s\n' "$name" "${dur:-0}" "${peak:--}" "${rms:--}" \
    "${bands:--}" "${mid:--}" "${high:--}"
done

echo
echo "look-at-sound: pictures are in $out"
