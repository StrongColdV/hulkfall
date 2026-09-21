// spike.c — see spike.h for what this is for and why it exists.
#include "spike.h"

#include "engine/png.h"
#include "game/damage.h"
#include "game/ship.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// ── reading a render target back ─────────────────────────────────────────────

// The sprite's pixels as a surface the PNG writer can take. The renderer's
// target has to be repointed at the sprite to read it, and put back afterwards:
// leaving it aimed at a sprite would send the next draw somewhere invisible.
static SDL_Surface *sprite_pixels(hf_gfx *g, const hf_sprite *s) {
  if (!s) return NULL;
  SDL_Texture *prev = SDL_GetRenderTarget(g->ren);
  SDL_SetRenderTarget(g->ren, s->tex);
  SDL_Surface *surf = SDL_RenderReadPixels(g->ren, NULL);
  SDL_SetRenderTarget(g->ren, prev);
  return surf;
}

// ── the module map ───────────────────────────────────────────────────────────

// One texel per sprite pixel, holding which module owns it.
//
// This is the piece the whole spike turns on. The C renderer asks
// hf_ship_module_at_pixel() on the CPU whenever it needs to know whether a point
// it is about to scorch is still hull; a shader cannot ask, so the answer has to
// be in a texture. It costs nothing to produce — the grid it comes from already
// exists, and it is baked once per *design*, not once per hit, which is the
// whole distinction the spike is testing.
//
// The index goes in the RED channel, and it is written as a byte rather than as
// a packed uint32 on purpose. The first version did `row[x] = m + 1` into an
// ARGB8888 surface, which on a little-endian machine puts the value in the low
// byte — blue, not red — so the file disagreed with its own documentation and
// every reader had to discover that by experiment. Naming the byte removes the
// question.
SDL_Surface *hf_spike_module_map(const hf_ship_design *d) {
  if (d->n_mods > 255) {
    // The index is stored as index + 1 and 0 means "no module", so 255 is the
    // last index that fits in a byte. Failing loudly beats writing a map that
    // silently aliases every 256th module onto the empty marker.
    fprintf(stderr, "hulkfall: spike: %d modules does not fit in one byte\n", d->n_mods);
    return NULL;
  }
  // ABGR8888 in memory on a little-endian machine is R,G,B,A, which is the order
  // the byte writes below assume and the order the PNG writer reads back.
  SDL_Surface *surf = SDL_CreateSurface(d->sprite_w, d->sprite_h, SDL_PIXELFORMAT_ABGR8888);
  if (!surf) return NULL;

  for (int y = 0; y < d->sprite_h; y++) {
    uint8_t *row = (uint8_t *)surf->pixels + (size_t)y * (size_t)surf->pitch;
    for (int x = 0; x < d->sprite_w; x++) {
      const int m = hf_ship_module_at_pixel(d, x, y);
      row[x * 4 + 0] = (uint8_t)(m < 0 ? 0 : m + 1); // red
      row[x * 4 + 1] = 0;                            // green
      row[x * 4 + 2] = 0;                            // blue
      row[x * 4 + 3] = 0;                            // alpha: unused, but written
    }
  }
  return surf;
}

// ── the baked hash table ─────────────────────────────────────────────────────

// Every irregularity the damage renderer draws is placed by hf_mod_hash(), and
// that hash is 64-bit — GLSL has no such type, so a shader cannot compute these
// for itself.
//
// Baking them is legitimate rather than a way of dodging the work: the numbers
// depend only on the design seed and the module index, never on the damage
// state, so they are a property of the hull in exactly the way its texture and
// its module map are. What the spike is testing is the cost *per hit*, and
// nothing here changes per hit.
//
// Written as one row per module, four bytes to a texel, so the shader reads a
// value with a single texture fetch. The layout is spelled out in SLOTS below
// and repeated in docs/spike-gpu-damage.md; the two must agree.
void hf_spike_hash_slots(const hf_ship_design *d, int idx, uint8_t out[HF_SPIKE_HASH_SLOTS]) {
  memset(out, 0, HF_SPIKE_HASH_SLOTS);

  // The three independent streams, each with its own constant so a plate's
  // scorch is uncorrelated with the shape of the hole next to it.
  const uint32_t h_bite = hf_mod_hash(d->seed ^ 0x1b873593ULL, idx * 29);
  const uint32_t h_split = hf_mod_hash(d->seed ^ 0x9e3779b9ULL, idx * 13);
  const uint32_t h_scar = hf_mod_hash(d->seed, idx);

  for (int i = 0; i < 11; i++) {
    // bore_geometry hashes idx*31 + i, not a fresh seed, so this one cannot
    // reuse a precomputed base.
    out[HF_SPIKE_SLOT_BORE + i] = (uint8_t)(hf_mod_hash(d->seed ^ 0x51ed2701ULL, idx * 31 + i) % 256u);
  }
  for (int i = 0; i < 9; i++) out[HF_SPIKE_SLOT_BITE + i] = (uint8_t)(hf_mod_hash(h_bite, i * 13 + 5) % 256u);

  const uint32_t s0 = hf_mod_hash(h_split, 7), s1 = hf_mod_hash(h_split, 31 + 7);
  out[HF_SPIKE_SLOT_SPLIT_A] = (uint8_t)(s0 % 256u);
  out[HF_SPIKE_SLOT_SPLIT_B] = (uint8_t)(s1 % 256u);
  out[HF_SPIKE_SLOT_SPLIT_RIB] = (uint8_t)(hf_mod_hash(h_split, 991) % 256u);
  out[HF_SPIKE_SLOT_BEND_A] = (uint8_t)((s0 >> 8) % 200u);
  out[HF_SPIKE_SLOT_BEND_B] = (uint8_t)((s1 >> 8) % 200u);

  for (int i = 0; i < 9; i++) {
    out[HF_SPIKE_SLOT_SOOT + i] = (uint8_t)(hf_mod_hash(0x7a11c0deu ^ h_scar, i * 7 + 3) % 256u);
    out[HF_SPIKE_SLOT_SOOT2 + i] = (uint8_t)(hf_mod_hash(0x7a11c0deu ^ (h_scar ^ 0x5bd1e995u), i * 7 + 3) % 256u);
    out[HF_SPIKE_SLOT_HEAT + i] = (uint8_t)(hf_mod_hash(0x7a11c0deu ^ (h_split ^ 0x2545f491u), i * 7 + 3) % 256u);
  }

  // The raw word, for the two places that use it undiluted.
  out[HF_SPIKE_SLOT_SCAR + 0] = (uint8_t)(h_scar & 0xffu);
  out[HF_SPIKE_SLOT_SCAR + 1] = (uint8_t)((h_scar >> 8) & 0xffu);
  out[HF_SPIKE_SLOT_SCAR + 2] = (uint8_t)((h_scar >> 16) & 0xffu);
  out[HF_SPIKE_SLOT_SCAR + 3] = (uint8_t)((h_scar >> 24) & 0xffu);
}

static SDL_Surface *hash_table(const hf_ship_design *d) {
  enum { ROW_TEXELS = 16 };

  SDL_Surface *surf = SDL_CreateSurface(ROW_TEXELS, d->n_mods, SDL_PIXELFORMAT_ARGB8888);
  if (!surf) return NULL;

  for (int idx = 0; idx < d->n_mods; idx++) {
    uint8_t b[HF_SPIKE_HASH_SLOTS];
    hf_spike_hash_slots(d, idx, b);

    uint32_t *row = (uint32_t *)((uint8_t *)surf->pixels + (size_t)idx * (size_t)surf->pitch);
    for (int t = 0; t < ROW_TEXELS; t++) {
      const int o = t * 4;
      // The row is wider than the table so that a module's slots start on a
      // texel boundary; the tail is padding. Reading it unconditionally is a
      // read past the end of `b`, which gcc caught and which would have been a
      // silent wrong value in a release build.
      uint32_t ch[4] = {0, 0, 0, 0};
      for (int k = 0; k < 4 && o + k < HF_SPIKE_HASH_SLOTS; k++) ch[k] = b[o + k];
      // ARGB8888 in memory is B,G,R,A. The shader reads this back as RGBA, so
      // the packing has to put slot `o` in red.
      row[t] = (ch[3] << 24) | (ch[0] << 16) | (ch[1] << 8) | ch[2];
    }
  }
  return surf;
}

// ── the export ───────────────────────────────────────────────────────────────

// How the hull gets taken apart.
//
// Not a fixed number of hits: forty of them kill a destroyer outright, and a
// hull with nothing left on it is useless for this — there is no picture to
// compare, only a hole where a ship was. So the rake walks the length of the
// hull and stops once enough of it is gone, which lands the ship in the range
// the spike actually needs to look at: a mix of isolated punctures, merged
// cavities, and plates that are visibly chewed but still attached.
//
// The path is a shallow sine down the spine rather than a straight line, so
// hits land on different rows and the neighbourhood term in the bore geometry
// has something to do. A perfectly straight rake kills one row and leaves the
// rest of the hull pristine, which would let a wrong shader look right.
void hf_spike_rake(hf_ship *s, hf_gfx *g, const hf_ship_design *d, hf_rng *rng, float keep) {
  const int want = (int)((float)d->n_mods * keep);
  const int max_hits = 400;
  for (int i = 0; i < max_hits; i++) {
    if (s->n_alive <= want || s->destroyed) break;
    const float f = (float)i / 34.0f;
    const float lx = sinf(f * 12.0f) * d->cell * 1.1f;
    const float ly = fmodf(f, 1.0f) * d->length * 0.9f - d->length * 0.45f;
    hf_hit_result hr = hf_ship_damage(s, g->ren, lx, ly, 18.0f, 0.0f, 1.0f, rng, HF_PEN_LIGHT);
    if (hr.n_chunks > 0) hf_ship_remove_chunks(s, g->ren, &hr);
  }
}

bool hf_spike_export(hf_gfx *g, const char *dir, uint64_t seed, hf_faction faction, hf_size_class size) {
  hf_rng rng;
  hf_rng_seed(&rng, seed, 0xd1);

  hf_ship_design d;
  if (!hf_ship_generate(&d, g->ren, &rng, faction, size)) {
    fprintf(stderr, "hulkfall: spike: could not generate a %s %s\n", hf_faction_name(faction),
            hf_size_name(size));
    return false;
  }

  hf_ship s;
  hf_ship_attach(&s, &d, 0.0f, 0.0f, 0.0f);
  hf_spike_rake(&s, g, &d, &rng, HF_SPIKE_KEEP);

  bool ok = true;

  // The two pictures. `hull` is what the shader starts from; `wreck_c` is what
  // the C damage renderer made of the very same state, and it is the only
  // honest thing to compare the shader against.
  SDL_Surface *hull = sprite_pixels(g, d.sprite);
  SDL_Surface *wreck = sprite_pixels(g, s.damaged);
  SDL_Surface *map = hf_spike_module_map(&d);
  SDL_Surface *hashes = hash_table(&d);

  char path[1024];
  if (hull) {
    snprintf(path, sizeof path, "%s/hull.png", dir);
    ok = hf_png_save_rgba(path, hull) && ok;
    SDL_DestroySurface(hull);
  } else {
    fprintf(stderr, "hulkfall: spike: no baked hull to read\n");
    ok = false;
  }
  if (wreck) {
    snprintf(path, sizeof path, "%s/wreck_c.png", dir);
    ok = hf_png_save_rgba(path, wreck) && ok;
    SDL_DestroySurface(wreck);
  } else {
    fprintf(stderr, "hulkfall: spike: the hull took no structural damage\n");
    ok = false;
  }
  if (map) {
    snprintf(path, sizeof path, "%s/mods.png", dir);
    ok = hf_png_save_rgba(path, map) && ok;
    SDL_DestroySurface(map);
  } else {
    ok = false;
  }
  if (hashes) {
    snprintf(path, sizeof path, "%s/hash.png", dir);
    ok = hf_png_save_rgba(path, hashes) && ok;
    SDL_DestroySurface(hashes);
  } else {
    ok = false;
  }

  // And the state itself.
  snprintf(path, sizeof path, "%s/spike.json", dir);
  FILE *f = fopen(path, "wb");
  if (!f) {
    fprintf(stderr, "hulkfall: spike: cannot write '%s'\n", path);
    hf_ship_detach(&s);
    hf_ship_design_free(&d);
    return false;
  }

  fprintf(f, "{\n");
  // Named export_seed, not seed. The value is the --seed flag, and the seed the
  // hashes are built from is the design's own, rolled by the generator and
  // deliberately not written here: a field called "seed" that is not the seed
  // invites exactly the recomputation that cannot work.
  fprintf(f, "  \"export_seed\": %llu,\n", (unsigned long long)seed);
  fprintf(f, "  \"sprite_w\": %d, \"sprite_h\": %d,\n", d.sprite_w, d.sprite_h);
  fprintf(f, "  \"grid_w\": %d, \"grid_h\": %d,\n", d.gw, d.gh);
  fprintf(f, "  \"cell\": %.6f, \"length\": %.6f,\n", (double)d.cell, (double)d.length);
  fprintf(f, "  \"px_per_cell\": %d, \"margin\": %d, \"rim_px\": %.3f,\n", HF_PX_PER_CELL, HF_SPRITE_MARGIN,
          (double)HF_BORE_RIM_PX);
  fprintf(f, "  \"material\": %d, \"faction\": \"%s\", \"size\": \"%s\",\n", (int)d.material,
          hf_faction_name(faction), hf_size_name(size));
  // The blit tint, which is not white despite the name it goes by in gfx.h.
  // Exported rather than left for the shader to hardcode because it is the one
  // number in the whole picture that is easy to mistake for 255 and impossible
  // to notice being wrong: a hull darkened by 7% still looks like a hull. The
  // shader had it hardcoded in two places; if HF_WHITE_F ever moves, this file
  // moves with it and nothing else has to be remembered.
  fprintf(f, "  \"hull_tint\": [%d, %d, %d],\n", (int)(HF_WHITE_F.r * 255.0f + 0.5f),
          (int)(HF_WHITE_F.g * 255.0f + 0.5f), (int)(HF_WHITE_F.b * 255.0f + 0.5f));
  fprintf(f, "  \"n_mods\": %d, \"n_alive\": %d, \"rebuilds\": %u,\n", d.n_mods, s.n_alive, s.rebuilds);

  fprintf(f, "  \"mods\": [\n");
  for (int i = 0; i < d.n_mods; i++) {
    const hf_module *m = &d.mods[i];
    fprintf(f, "    {\"px\": %d, \"py\": %d, \"pw\": %d, \"ph\": %d, \"kind\": %d, \"hp_max\": %d,", m->px, m->py,
            m->pw, m->ph, (int)m->kind, m->hp_max);
    fprintf(f, " \"nbr\": [");
    for (int k = 0; k < 8; k++) fprintf(f, "%s%d", k ? ", " : "", m->nbr[k] == HF_MOD_NONE ? -1 : (int)m->nbr[k]);
    fprintf(f, "]}%s\n", i + 1 < d.n_mods ? "," : "");
  }
  fprintf(f, "  ],\n");

  // The final state, which is the entire point: the shader gets this and the
  // two pictures above and nothing else. No RNG, no hit list, no simulation.
  fprintf(f, "  \"alive\": [");
  for (int i = 0; i < d.n_mods; i++) fprintf(f, "%s%d", i ? ", " : "", s.alive[i] ? 1 : 0);
  fprintf(f, "],\n  \"hp\": [");
  for (int i = 0; i < d.n_mods; i++) fprintf(f, "%s%d", i ? ", " : "", (int)s.hp[i]);
  fprintf(f, "],\n  \"dmg_vis\": [");
  for (int i = 0; i < d.n_mods; i++) fprintf(f, "%s%d", i ? ", " : "", (int)s.dmg_vis[i]);
  fprintf(f, "],\n  \"dmg_marks\": [");
  for (int i = 0; i < d.n_mods; i++) fprintf(f, "%s%d", i ? ", " : "", (int)s.dmg_marks[i]);
  fprintf(f, "]\n}\n");

  if (fclose(f) != 0) ok = false;

  printf("hulkfall: spike exported to %s  (%s %s, material %d, %d modules, %d alive, %u rebuilds)\n", dir,
         hf_faction_name(faction), hf_size_name(size), (int)d.material, d.n_mods, s.n_alive, s.rebuilds);

  hf_ship_detach(&s);
  hf_ship_design_free(&d);
  return ok;
}
