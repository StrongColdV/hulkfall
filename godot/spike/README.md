# GPU damage spike — result

Does a Godot fragment shader reproduce the picture the C renderer draws for a
damaged hull, with no per-hit work on the C side? Measured against the control
the C renderer itself produced, on eleven hulls.

**Yes, byte for byte, on all eleven.** 0 differing pixels against each hull's own
`wreck_c.png`, and 0 against the C oracle at *every* pass. For the shipped
dataset (`spike/data`, seed 4242) the SHA-256 of the decoded 76×156 RGBA is
`62cc73fdeaf04d223e73ff7da4bc8522` for both `shots/spike.png` and
`spike/data/wreck_c.png`.

Both baking gaps are closed: the flesh hull is now exact too (it was 94 px away
before `HF_SPIKE_SLOT_SCAR` existed — see *the slot, measured* below).

## What is here

| file | what it is |
|---|---|
| `spike.tscn` | the scene: a `SubViewport` sized from the dataset, one `ColorRect` carrying the shader |
| `spike.gd` | loads `spike.json`, packs the state texture, drives one frame, saves it |
| `damage.gdshader` | §3–§5 of `docs/spike-gpu-damage.md`, per pixel |
| `data/` | the shipped dataset (`hull.png`, `mods.png`, `hash.png`, `spike.json`, `wreck_c.png`) |
| `tools/` | the verification rig: a C oracle, a Python reference, the comparer, `verify.py` |

## Running it

```sh
cd godot
./run.sh spike/spike.tscn                       # writes shots/spike.png (+ -4x)
```

`--data DIR` uses another export, `--out PATH` / `--out4x PATH` change where the
frames go, and `--passes DIR` additionally dumps the frame after each pass as raw
RGBA for the per-pass comparison. The viewport and the 4× upscale take their size
from `spike.json`, so the same scene renders a 60×92 fighter and a 92×188
cruiser.

## The hulls it was checked on

Eleven exports, covering all six silhouette archetypes the generator rolls, all
five size classes, six factions, both materials, sprites from 60×92 to 92×188,
and 25 to 123 modules:

| dataset | faction / size | rolled archetype | material | sprite | mods/alive | diff vs control |
|---|---|---|---|---|---|---|
| `data` | HEGEMONY DESTROYER | MONO | metal | 76×156 | 61/42 | **0/11856** |
| `tools/flesh` | SWARM DESTROYER | MONO | flesh | 76×156 | 43/26 | **0/11856** |
| `tools/alt777` | HEGEMONY DESTROYER | RAM | metal | 76×156 | 83/42 | **0/11856** |
| `tools/alt31337` | HEGEMONY DESTROYER | DECK | metal | 76×156 | 61/42 | **0/11856** |
| `tools/hulls/tri-capital` | TRI-TACHYON CAPITAL | MONO | metal | 76×236 | 67/52 | **0/17936** |
| `tools/hulls/ludd-cruiser` | LUDD CRUISER | DECK | metal | 92×188 | 123/71 | **0/17296** |
| `tools/hulls/pirate-frigate` | PIRATE FRIGATE | MONO | metal | 76×124 | 39/27 | **0/9424** |
| `tools/hulls/remnant-cruiser` | REMNANT CRUISER | OUTRIGGER | metal | 76×188 | 63/30 | **0/14288** |
| `tools/hulls/hegemony-fighter` | HEGEMONY FIGHTER | TOWER | metal | 60×92 | 25/17 | **0/5520** |
| `tools/hulls/tri-cruiser-spine` | TRI-TACHYON CRUISER | SPINE | metal | 76×188 | 53/31 | **0/14288** |
| `tools/hulls/pirate-cruiser-spine` | PIRATE CRUISER | SPINE | metal | 92×188 | 93/59 | **0/17296** |

Per-pass, the shader against the C oracle: **0 pixels at all five stages on all
eleven** (`hull / scars / charred rims / erases / splits`). Run
`python3 tools/verify.py <name>:<dir> ...` to reproduce the table.

The archetype is rolled from the design rng, so it cannot be requested on the
command line; `tools/archetype_dump.c` prints what a faction/size/seed rolls
(build it against the game's own objects, see below). All the hulls above are
`mark PLAIN`, but the named-hull *mark* only draws into the baked sprite
(`bake_mark()` takes a `const hf_ship_design *`), and the sprite is an input
texture, so a mark cannot change any geometry the shader computes.

### Numbers for the shipped dataset

Cumulative — the state after pass N compared with the finished control:

| state | differing px | R mean·\|Δ\| | G | B | A |
|---|---|---|---|---|---|
| after the clean hull blit | 1967 (16.591%) | 12.748 | 13.622 | 15.433 | 26.688 |
| + pass 1 soot/scars | 1713 (14.448%) | 12.170 | 12.812 | 14.341 | 26.679 |
| + pass 2 charred rims | 1447 (12.205%) | 5.859 | 5.131 | 4.853 | 26.733 |
| + pass 3 erases | 266 (2.244%) | 2.326 | 1.806 | 1.486 | 2.067 |
| + pass 4 ribs/splits/heat | **0** | 0 | 0 | 0 | 0 |

Incremental — how many pixels each pass writes, i.e. which pass a divergence
belongs to if one ever appears: pass 1 **547**, pass 2 **1659**, pass 3 **1330**,
pass 4 **266**.

### The slot, measured

`HF_SPIKE_SLOT_SCAR` (slot 52, four bytes little-endian) is the raw
`hf_mod_hash(seed, idx)`, used by two places that do not go through a derived
stream. The oracle can be built with that one term removed
(`-DDROP_SCAR_HASH`), which is how its cost was measured rather than guessed:

| on `tools/flesh` | differing px vs control | MAD | worst channel |
|---|---|---|---|
| oracle without slot 52 | 94 (0.793%) | 0.1196 | 75 |
| oracle with slot 52 | **0** | 0 | 0 |
| the shader | **0** | 0 | 0 |

That 94 is the same number measured earlier with the shader before the slot
existed, so the improvement is attributable to the slot and not to the
re-export. It is a real test and not a vacuous one: the flesh hull draws 27
weeping runs, and the jitter term is non-trivial (`% 3 != 1`) in 14 of them, so
a wrong slot, a wrong byte order or a wrong shift would move pixels.

Byte order was checked independently of the shader: `SOOT_K` and `SOOT2_K` are
hashes *of* `h_scar`, so reconstructing it from slot 52 and re-deriving those 18
bytes must reproduce the baked ones. Little-endian: 61/61, 43/43, 67/67,
123/123, 39/39, 63/63, 25/25, 53/53, 93/93 modules across the exports. Big-endian:
0 modules.

## How it was verified, in the order the confidence was built

1. **The dataset is reproducible.** `./hulkfall --spike-export DIR --seed 4242
   [--spike-faction F --spike-size S]` regenerates a hull's textures and state
   deterministically (`video=dummy render=software`).
2. **A C oracle.** `tools/model.c` is `damage.c`'s `rebuild_artwork()` lifted out
   of the game and driven through the same SDL calls. It reproduces every
   control byte-for-byte, so the spec was read correctly and the oracle can be
   trusted to say what each pass does. It dumps the target after every pass.
3. **A Python reference.** `tools/ref.py` re-implements SDL's rasterisation from
   the SDL 3.4.16 sources (fixed-point triangle fill with the top-left rule,
   `ALPHA_BLEND_CHANNEL`, `DRAW_SETPIXEL_BLEND`, Bresenham) plus both material
   branches of `draw_module_scar`. It found the rules before any GLSL was
   written. It is deliberately float64, which is why it is *less* faithful than
   the shader at vertex boundaries (12 px on the metal hull, 54 px on the flesh
   one) — see *limits*.
4. **The shader.** `verify.py` compares the shader's output with the control, and
   the shader's own per-pass frames (`--passes`) with the oracle's: 0 px
   everywhere, eleven hulls.
5. **A rule the flesh hull caught.** SDL_BlendLines decides whether to redraw a
   line's last point by comparing the two *queued integer* points, so a line
   whose endpoints truncate to the same pixel draws nothing at all. An earlier
   version drew that point whenever it landed on the pixel: 3 px on flesh (a
   scar's sheen line is 0.28 px long), 0 on metal. Fixed.

## What could not be reproduced, and why

1. **SDL's line clipping is untested.** `clip_line` transcribes
   `SDL_GetRectAndLineIntersection`, but no split, rib or wound endpoint leaves
   any of the eleven sprites, so the C renderer never takes that path either. It
   cannot cause a divergence here; it is simply unproven.
2. **Float32 at integer boundaries.** Vertex coordinates are snapped with `(int)`
   truncation, so a vertex within ~1e-6 of an integer pixel edge can flip a pixel
   depending on the `sin`/`cos` implementation and on FMA contraction. It is 0 px
   on llvmpipe across all eleven hulls, but that is a measurement on this
   driver, not a guarantee; on other hardware I would expect a few boundary
   pixels to move. The float64 Python reference is the visible version of the
   same sensitivity (12 px metal, 54 px flesh), which is exactly why the shader
   does its arithmetic in float32 the way the C code does.
3. **The state texture's `A = hp` channel is never read.** The C renderer's
   damage drawing derives everything from `alive`, `dmg_vis` and `dmg_marks`
   (the tier lives in `dmg_vis`). It is filled as specified and ignored, exactly
   as `hf_ship`'s `hp` is ignored by `rebuild_artwork`.
4. **The `marks == 0` hit-direction fallback is implemented from the slot but is
   unreachable.** `note_module_hit` is the only writer of `dmg_vis`, and it
   always sets a bit of `dmg_marks` first (`bit = 1u << octant_of(...)`, 0..7),
   so no drawn module can have `marks == 0`. Zero occurrences across the eleven
   exports. The shader now computes `hf_mod_hash(seed, idx) % 628` from slot 52
   like the C code, so if a future damage path ever broke that invariant the two
   would still agree — but nothing tests it today.

## What was hard in GLSL

* **64-bit hashes.** GLSL has no 64-bit integers and the streams are seeded with
  the design seed, so every hash comes from `hash.png`; nothing is recomputed.
  The raw hash needs care even so: `uint` shifts want a `uint` shift amount
  (Godot rejects `uint << int`), and `% 628` must be on the unsigned value.
* **The C renderer is per module; a fragment shader is per pixel.** A pixel can
  only be touched by a module within one cell of it (the largest reach is a dead
  module's charred lip at `pw*0.54/max(|cos a|,|sin a|) + 1.4 ≈ 7.5 px` from the
  cell centre, and the next cell out starts at 12.5 px), so the shader gathers
  the 3×3 cell neighbourhood, insertion-sorts it by module index — blending is
  not commutative *and* the C renderer draws module by module — and then runs the
  four passes in order.
* **SDL's rasteriser is integer arithmetic and has to stay integer.** 1/16-pixel
  fixed point, the top-left rule, a *truncating* barycentric division, and two
  different blend formulas: `ALPHA_BLEND_CHANNEL` for the tmp→dst blit of a
  filled triangle, `DRAW_MUL` + `DRAW_SETPIXEL_BLEND` for lines and points. Each
  fan triangle is a separate blended draw, so they are evaluated in order. Doing
  this in float would lose exactness (`w*c` products reach ~9e8, past float32's
  2^24); int32 is enough because every product is bounded by the sprite size.
* **Godot specifics, all found the hard way.** `TAU` is a built-in constant in
  4.7 (a `const float TAU` is a redefinition error); the shader language has no
  function prototypes, so `draw_line` had to be defined before its first use;
  `uint` shifts need `uint` shift amounts; and a canvas_item shader writing a
  premultiplied-looking image *must* use `render_mode blend_disabled`, otherwise
  the viewport composites `COLOR * COLOR.a` onto the transparent background and
  every semi-transparent pixel is darkened twice. Measured, not assumed: a probe
  that echoes raw texels through a 256×256 SubViewport round-trips all 256 values
  exactly, for RGBA8 and RGBAF samplers, and the only deviation appears when
  blending is left on.
* **float64 does not exist in GLSL** — and that turned out to be the right
  thing: float32 with the C expressions in the C order is what lands the
  boundary cases where the C renderer lands them.

## Reproducing the checks

```sh
cd godot

# the deliverable
./run.sh spike/spike.tscn
python3 spike/tools/compare.py shots/spike.png spike/data/wreck_c.png

# the C oracle for one dataset, plus its per-pass dumps
python3 spike/tools/dump_spike.py spike/data /tmp/w
cc -O2 -I/tmp/w -o /tmp/w/model spike/tools/model.c $(pkg-config --cflags --libs sdl3) -lm
/tmp/w/model /tmp/w /tmp/w                      # add -DDROP_SCAR_HASH to measure that slot's cost
python3 spike/tools/compare.py /tmp/w/pass-04-splits.rgba spike/data/wreck_c.png

# any hull, end to end
./hulkfall --spike-export /tmp/hull --seed 17 --spike-faction PIRATE --spike-size CRUISER
./run.sh spike/spike.tscn -- --data /tmp/hull --out res://shots/hull.png
python3 spike/tools/compare.py shots/hull.png /tmp/hull/wreck_c.png

# all eleven at once (needs the oracle dumps in spike/tools/work/<dir>/)
python3 spike/tools/verify.py spike:spike/data spike-flesh:spike/tools/flesh ...

# which archetype a faction/size/seed rolls
cc -Isrc -o /tmp/arch spike/tools/archetype_dump.c src/engine/*.o src/game/*.o \
   $(ls src/*.o | grep -v main.o) -lSDL3 -lz -lm
/tmp/arch PIRATE CRUISER 1 30
```

The SDL behaviour quoted above was read from SDL 3.4.16 upstream:
`src/render/software/{SDL_triangle.c,SDL_render_sw.c,SDL_draw.h,SDL_blendline.c,SDL_blendpoint.c,SDL_blendfillrect.c}`
and `src/video/SDL_blit.h`. Those files are not vendored here.
