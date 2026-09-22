# The reference, measured

The user supplied one video and one instruction: *"визуал копируй или адоптируй
прямо с примера, звук тоже, если сможешь услышать… я хочу чтобы hulkfall был
очень похож визуально, даже лучше, с такими же эффектами и звуком, только с
другой скоростью игры."*

Copying a look by eye is not available to me: I cannot see. What is available is
that a frame is a grid of numbers, and so is the reference frame, and the two can
be subtracted. This file is that subtraction. Everything in it is reproducible:

    tools/reference-frames.sh "/mnt/host/STARSECTOR ….mp4" ~/.cache/hf-ref
    tools/look-at-frame.py ~/.cache/hf-ref/r60.png shots/ours.png

The clip: *STARSECTOR — Solo Falcon P vs 3 XIV Onslaughts*, 1920x1080, 60 fps,
355.5 s, h264 + aac. Combat from ~24 s to the end. Capital ships die at 118.5 s,
248.8 s and 343.6 s.

---

## 1. The frame as a whole

Two ordinary combat seconds, taken the same way. `r60`/`r100` are the reference;
`nohud` is `godot/tools/gpu-shot.sh out.png --shot-at 150 --seed 7 --no-hud`.

| | reference r60 | reference r100 | hulkfall nohud |
|---|---|---|---|
| mean luma | **20.3** | 19.2 | **1.6** |
| p50 | 11 | 10 | **0** |
| p90 | 43 | 41 | **0** |
| p99 | 151 | 154 | 30 |
| ≥ 32 | **18.23 %** | 16.56 % | **0.945 %** |
| ≥ 64 | 5.59 % | 5.31 % | 0.524 % |
| ≥ 128 | 1.76 % | 1.89 % | 0.224 % |
| darkest half | rgb(7, 7, 13) | rgb(6, 6, 12) | **rgb(0, 0, 0)** |
| darkest tenth | rgb(4, 3, 8) | rgb(3, 3, 7) | rgb(0, 0, 0) |

**Half of a hulkfall frame is pure black. Half of a reference frame is above 11.**

That is the first and largest difference, and it is not a subtle one. The
reference sky is a blue-grey haze with structure in it — 18 % of the frame sits
between luma 32 and 64 — and ours is a black field with dots on it.

## 2. The colour of what is lit

Same three frames, mean RGB of every pixel falling in each luma band. The
`r/b` column is the whole story: below 1 is cold, above 1 is warm.

| band | reference r60 | r/b | hulkfall nohud | r/b |
|---|---|---|---|---|
| 32–63 | rgb(31, 42, 67) | **0.46** | rgb(45, 43, 46) | 0.98 |
| 64–127 | rgb(81, 95, 79) | 1.03 | rgb(90, 91, 89) | 1.01 |
| 128–199 | rgb(146, 173, 89) | 1.64 | rgb(156, 161, 156) | 1.00 |
| 200–255 | rgb(224, 241, 143) | 1.57 | rgb(215, 246, 232) | 0.93 |

**hulkfall is neutral grey in every band. The reference is blue in the dark and
warm in the light.** The 32–63 band is the clearest: the reference's dimmest lit
pixels are more than twice as blue as they are red, and ours are exactly neutral.

A ship, cropped, tells the same thing harder. Reference `r100` at 400x280+250+270
against our own ship at zoom 4:

| band | reference ship | r/b | our ship | r/b |
|---|---|---|---|---|
| 64–127 | rgb(117, 82, 67) | **1.75** | rgb(60, 105, 130) | 0.46 |
| 128–199 | rgb(199, 145, 103) | **1.93** | rgb(95, 180, 219) | 0.43 |
| 200–255 | rgb(250, 231, 142) | **1.76** | rgb(141, 253, 254) | 0.56 |

The reference lights rust. Ours is lit by a white sun and wrapped in a cyan
shield, and the crop is mostly shield.

> Note, added after the shield was made invisible (`docs/plan.md`, wave 1б): the
> bubble no longer covers the hull, so the cyan cast in the "our ship" column is
> a measurement of a drawing the game has stopped making. Re-measure before using
> these r/b figures to judge the sun.

## 3. Explosions

A capital ship dying, reference at 118.6 s and 249.4 s:

| | r118.6 | r249.4 |
|---|---|---|
| mean luma | **112.3** | 66.8 |
| ≥ 32 | **92.21 %** | 65.35 % |
| ≥ 200 | **15.62 %** | 7.43 % |
| largest blob | **1387 x 727 px** | 597 x 498 px |
| its mean colour | rgb(252, 234, 182) | rgb(252, 231, 186) |
| darkest half | rgb(58, 34, 18) | rgb(35, 19, 12) |

The fireball is **72 % of the frame width** and its core is a warm white. The
frame's own shadows go brown: the explosion is a light source, and the sky
around it is lit by it. Read as a sequence of sixteen frames at 8 fps
(`tools/look-at-video.sh` on a 2 s trim) it runs: pink glow, white core, then a
lumpy orange fireball with a hard horizontal lens streak through it and a
vertical spike, holding near-white for about 0.75 s, then contracting to an ember
over another second.

Ours, in the same combat frame the whole table above came from: the largest
non-interface blob is 100 x 100 px and is the shield ring, and the frame's mean
luma is 3.8.

## 4. Rounds

`look-at-frame.py` counts connected bright blobs and calls a round any blob with
a short side of six pixels or less that is either elongated or small — which is
what a projectile in flight is, and what a ship and a star are not.

| threshold | reference r60 | hulkfall nohud |
|---|---|---|
| 140 | 842 blobs, short side p50 **2** max 6, long side p50 **6** max 84 | 80 blobs, short side p50 2 max 6, long side p50 **3** max 8 |
| 96 | 510 blobs, short side p50 **3** max 6, long side p50 **5** max 14 | 150 blobs, short side p50 3 max 6, long side p50 **3** max 8 |

Two readings, and both matter. The reference's rounds are **no wider** than ours
— short side p50 is 2 to 3 in all four rows. They are **longer** (p50 5–6 against
our 3) and there are **five to ten times more of them on screen at once**.

So "make the rounds smaller" cannot be satisfied by width alone, because the
width already matches. What is over-size is the *head*: the drawn glow around a
round is a separate quantity from the round, and in the Godot renderer the white
core of an autocannon round is a blob of `radius * 1.1` world units with a glow
of `radius * 4.0` behind it, which at zoom 1.35 is a 7 px core inside a 27 px
halo. A reference round is 2–3 px of light with almost nothing around it. The
halo is what makes ours read as fat, and the halo is what has to go.

## 5. Sound

Measured over the whole 355 s with `ffmpeg -af astats` in one-second windows:

* **Sample peak is 0.0 dBFS in every single one-second window from t = 60 s to
  the end** — 295 consecutive seconds pinned at full scale.
* Mean RMS across the clip is **−17.9 dB**; median −16.1 dB. The loudest 5-second
  block is −13.5 dB, the quietest combat block −21.9 dB.
* The largest rise above a local median in the entire clip is **+2.1 dB**, and it
  happens at t = 0.26 s, in the intro.

There are no transients in this file. It is a brick-walled mix of music and
sustained fire, and every individual weapon and explosion in it has been
flattened into the same ceiling. **An envelope cannot be recovered from it, so
individual sounds cannot be copied from it.** What can be copied is the target:
combat sits at about −16 dB RMS with a crest factor near 15 dB, which is much
louder and much flatter than a mix of one-shot samples would be by default.

---

## What is not in here

Rhythm, feel, whether the fireball's timing is satisfying, whether a shield looks
right. Those need eyes and ears, and I have neither. The numbers above are the
part of "very similar visually" that can be built and checked; the rest is the
user's call and has to be asked for in pictures.
