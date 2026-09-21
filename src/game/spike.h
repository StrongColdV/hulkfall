// spike.h — exports one hull's bake and damage state for the GPU-damage spike.
//
// This exists to answer one question honestly: can Godot's renderer produce the
// damaged-hull picture that src/game/damage.c produces today, without the C
// build doing any per-hit pixel work?
//
// The experiment is only worth anything if both renderers are fed the *same*
// state. Driving them from the same seed and the same hit list would not do it:
// the C path rolls ricochets and detonations off its RNG, so the two hulls would
// diverge and any difference in the picture would be ambiguous — is that the
// renderer, or did the shader's hull simply take different damage? So the C
// build applies the hits once and then writes down exactly what happened:
// which modules lived, their hit points, their visible-damage tier, and which
// octants they were struck from. The shader is fed that and nothing else.
//
//   ./hulkfall --spike-export godot/spike/data
//
// writes:
//   hull.png     the clean baked hull, RGBA — the shader's base texture
//   wreck_c.png  the same hull as C's own damage renderer drew it — the control
//   mods.png     module index per pixel: R = index + 1, 0 = no module here
//   spike.json   the module table and the final damage state
#ifndef HF_SPIKE_H
#define HF_SPIKE_H

#include <stdbool.h>
#include <stdint.h>

#include "engine/gfx.h"
#include "game/damage.h"
#include "game/ship.h"

// How many bytes of hash a module needs, and the layout of them. Kept next to
// the exporter rather than buried in it because docs/spike-gpu-damage.md quotes
// the same table and the shader indexes into it: three places that have to
// agree, so at least two of them should be checkable.
#define HF_SPIKE_HASH_SLOTS 56
#define HF_SPIKE_SLOT_BORE 0  // 11: bore_geometry's per-segment radius jitter
#define HF_SPIKE_SLOT_BITE 11 //  9: live_bite's per-segment radius jitter
#define HF_SPIKE_SLOT_SPLIT_A 20
#define HF_SPIKE_SLOT_SPLIT_B 21
#define HF_SPIKE_SLOT_SPLIT_RIB 22
#define HF_SPIKE_SLOT_BEND_A 23
#define HF_SPIKE_SLOT_BEND_B 24
#define HF_SPIKE_SLOT_SOOT 25  //  9: the soot patch's lobe radii
#define HF_SPIKE_SLOT_SOOT2 34 //  9: and the hotter stain's
#define HF_SPIKE_SLOT_HEAT 43  //  9: the glow behind a bite
// Four bytes of the raw hf_mod_hash(seed, idx), little-endian, because two
// places use it directly rather than through a derived stream: the flesh scar's
// weeping runs take `(h >> (k*5)) % 3`, and module_hit_direction's fallback for
// a module that has been hit from nowhere takes `h % 628`. Baking the whole word
// rather than the five small values it yields lets the shader do the same
// integer arithmetic the renderer does, which is both smaller and harder to get
// subtly wrong. Without it the flesh hulls are 94 pixels out.
#define HF_SPIKE_SLOT_SCAR 52

// How much of the hull the rake is asked to leave. In the header rather than in
// either caller because the exporter and the test have to agree on it, and they
// did not: the test was left at an older depth, so it was checking a more badly
// damaged hull than the one being exported and failing for a reason that had
// nothing to do with what it claimed to test.
//
// The value is a floor, not a target — a hit can take several modules at once,
// so the rake stops at the first pass that drops below it. At 0.70 this lands
// around 42 of 61 modules with all four damage tiers represented, which is what
// the comparison needs: cavities for the bore pass and live, chewed plates for
// the soot, bite and split passes.
#define HF_SPIKE_KEEP 0.70f

// One texel per sprite pixel: the module that owns it, as index + 1 in the red
// channel, with 0 for "no module here". Exposed so a test can check which
// channel it lands in — the first version wrote it into blue by accident and
// nothing in the suite would have said so.
SDL_Surface *hf_spike_module_map(const hf_ship_design *d);

// Fills `out` with one module's hash slots. Exposed so a test can check the
// baked table against a fresh hash instead of trusting that the two agree —
// they did not, the first time: the glow behind a bite hashes off its own
// stream and was simply missing from the table, which would have put a
// plausible-looking hole in the shader's picture and no error anywhere.
void hf_spike_hash_slots(const hf_ship_design *d, int idx, uint8_t out[HF_SPIKE_HASH_SLOTS]);

// The rake that takes the hull apart, exposed for the same reason: the whole
// comparison is vacuous if it stops doing damage, and that failure is silent.
void hf_spike_rake(hf_ship *s, hf_gfx *g, const hf_ship_design *d, hf_rng *rng, float keep);

// Generates a hull, takes it apart through the real damage path, and writes the
// four files above into `dir`. Returns false if anything could not be written.
//
// `faction` and `size` are not decoration. The renderer takes a completely
// different branch for a living hull — wounds, a wet sheen, weeping runs, pale
// tissue, a red glow instead of an orange one — and a hull of one faction at one
// size exercises one side of that branch and none of the other. Verifying the
// shader on a single Hegemony destroyer would say nothing about five sixths of
// the game's art.
bool hf_spike_export(hf_gfx *g, const char *dir, uint64_t seed, hf_faction faction, hf_size_class size);

#endif // HF_SPIKE_H
